# 命令环与门铃的接口

本模块没有 DDI 或 Escape 入口。对外是 `jobseq.h` 的纯逻辑库、队列上的推入函数，以及日志与计数器。

## `jobseq.h`

| 接口 | 输入 | 输出 | 说明 |
|---|---|---|---|
| `JsCsFeaturesWorkRegs` | CS0 `features` 的低 8 位 | 工作寄存器数 | 低 8 位加 1 |
| `JsCsFeaturesScoreboards` | CS0 `features` 的 15:8 位 | scoreboard 数 | 本板 8 |
| `JsParamsFromCsif` | 寄存器数、非保留寄存器数、scoreboard 数 | `JS_PARAMS` | 非保留寄存器少于 4、scoreboard 为 0 或大于 16 返回 `JS_E_INVAL` |
| `JsPrepare` | `JS_PARAMS` | 16 条指令 | 总是返回 16；后 5 条为 0 |
| `JsRingSizeValid` | 环大小 | 0 或 1 | 4 KiB～64 KiB 且是 2 的幂 |
| `JsRingSpace` | 环大小、insert、extract | 剩余字节数 | extract 超过 insert 或已用超过环大小返回 0。写环判定不用它，用 `RkgHwqRingPlan`（见 [design.md](design.md)） |
| `JsRingWrite` | 环指针、环大小、insert、指令、条数 | 新 insert | 按 8 字节写，到环尾回绕 |
| `JsJobCoversExtract` | 作业区间起止、extract | 0 或 1 | `RingStart ≤ Extract < RingEnd` |
| `JsHeapChunkEncode` 等 5 个 | 堆参数 | 编码或判定 | 归[内核缓冲与 tiler 堆](../../memory/kernel-buffers/reference.md)，文件同在 `jobseq.c` |

返回码是 `JS_OK`、`JS_E_INVAL`、`JS_E_NOMEM`；后者只在堆的增长判定里出现。

## 常量

| 名字 | 值 | 含义 |
|---|---|---|
| `JS_INSTRS_PER_JOB` | 16 | 每个作业占的指令条数 |
| `JS_INSTRS_USED` | 11 | 有效指令条数 |
| `JS_JOB_BYTES` | 128 | 每个作业占的环空间 |
| `JS_RING_MIN_SIZE` | 0x1000 | 环下限 4 KiB |
| `JS_RING_MAX_SIZE` | 0x10000 | 环上限 64 KiB |
| `JS_SYNCOBJ_STRIDE` | 16 | 每队列同步对象的间隔 |

## 环大小的来源

环大小不是注册表开关。它来自创建上下文的私有数据 `RKG_CTX_PRIV.Queues[i].RingSize`，取值范围 4 KiB～64 KiB，必须是 2 的幂。用户态驱动的取值见[上下文与提交私有数据](../../uapi/submit-private-data/README.md)。

## 队列上的相关入口

| 函数 | 归属 | 说明 |
|---|---|---|
| `RkgQueuePushLocked` | 本模块 | 静态函数；调用者持 `SchedLock` 与硬件可用 |
| `RkgQueueCheckCompletionLocked` | 完成上报 | 完成判定与退役见[完成上报与栅栏](../fences/README.md) |
| `RkgQueueFaultLocked` | [故障检测](../../recovery/fault-detection/README.md) | CS 故障时给覆盖 extract 的作业标错 |
| `RkgQueueFailJobsLocked` | 组终止 | 未完成作业带错完成，待发作业作废 |

## 日志行

| 日志 | 级别 | 含义 |
|---|---|---|
| `sched: fence %u -> group %u CSG %ld CS %u: seqno %llu ring [%llx, %llx) stream %llx+%u sync %llx doorbell %u (push #%ld)` | 前 32 次 `I`，之后每 1024 次一行 `D`，行尾 `#n` 是累计数（限频见[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”） | 一次写环：fence 号、槽、队列、seqno、环区间、指令流地址与长度、同步地址、门铃号 |
| `sched: fence %u -> group %u CSG %ld CS %u: empty-stream marker at seqno %llu` | `I` | 空流标记进未完成表，没有写环 |
| `submit: fence %u on wddm group %u queued on CSG %ld (pushed in place) (queued submit #%ld)` | 首次与每 1024 次一行 `D`，行尾 `(queued submit #n)` 是两种入队行合计的累计数 | 提交 DDI 当场推入了 |
| `submit: fence %u on wddm group %u queued on CSG %ld (push left to the scheduler) (queued submit #%ld)` | 首次与每 1024 次一行 `D`，行尾 `(queued submit #n)` 是两种入队行合计的累计数 | 提交只入队，等调度线程推 |
| `submit: fence %u on wddm group %u queued (not bound yet; ...) (queued submit #%ld)` | 首次与每 1024 次一行 `D`，行尾 `(queued submit #n)` 是两种入队行合计的累计数 | 组未绑槽，作业留在待发表 |
| `sched: wddm group %u bound: CSG %ld AS%ld fw prio %u, root %llx from %s, ring0 %llx syncobjs %llx (reservation linked)` | `I` | 绑槽后的环基址与同步对象地址；`sync` 可直接对照，`ring` 是相对 `ring0` 的偏移 |
| `preempt: resubmission fence %u on wddm group %u takes over held fence %u (...); %lu still held, no new job, ring not rewritten` | `I` | 重提交认领了保留的包，没有重写环 |

## 计数器

| 计数器 | 含义 |
|---|---|
| `Eng->WStat.Pushed` | 写进环的作业数，含空流标记 |
| `Eng->WStat.Jobs` | 普通提交建立的作业数 |
| `Eng->JobsSubmitted` | 交给队列的作业总数 |

汇总行 `sched counts (...)` 里的 `jobs` 对应 `WStat.Jobs`，`pushed` 对应 `WStat.Pushed`；`JobsSubmitted` 不进汇总行。计数只进日志，不进 Escape 的结构。
