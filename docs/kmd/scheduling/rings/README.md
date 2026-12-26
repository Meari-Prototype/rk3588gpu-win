---
id: KMD-SCH-RING
title: 命令环与门铃
paths:
  - driver/submit.c
  - driver/jobseq.c
  - driver/jobseq.h
  - driver/group.c
  - driver/iface.c
  - driver/csffw.h
  - driver/render.h
---
# 命令环与门铃

每个队列有一条命令环。驱动把作业的调用指令写进环，改接口页的 insert，再写该队列的门铃寄存器。固件读完环把 extract 前移，并在作业末尾用同步对象报出序号。

## 职责

- 接收提交入口：提交 DDI 在 `driver/ddi_submit.c` 调 `RkgWddmSubmit`，由本模块把作业登记进待发表。
- 管每队列的命令环、接口页和同步对象。环 4～64 KiB，接口页 8 KiB，同步对象每队列 16 B。三者都常驻，环与同步对象在用户进程的内核对象预留区，接口页在 MCU 窗口。
- 生成作业指令：11 条有效指令，补齐到 16 条，共 128 B（`driver/jobseq.c` 的 `JsPrepare`）。
- 推入作业：写入这个作业后，“插入点 − 取出点所在作业的起点”严格小于环长时写环；判定与环满的写法见[记账与流控](design.md#记账与流控)。一批写完后一次屏障、抄 extract、写 insert、写队列门铃寄存器（`RkgQueuePushLocked`）。
- 维护每队列的 seqno、insert、待发表与未完成表。
- 分配并使用队列门铃号：门铃号 = 槽号 + 1，绑槽时写入，解绑时清 0（`RkgGroupBindLocked`、`RkgGroupUnbindLocked`）。
- 处理空流：不写环，以推入时的当前 seqno 放进未完成表，占一个完成点。完成判定见[完成上报与栅栏](../fences/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 命令环与推入 | `KMD-SCH-RING-PUSH` | 环空间判断、写环、流控、写 insert 与门铃寄存器、空流标记 | `driver/submit.c` 的 `RkgQueuePushLocked`、`RkgSchedPushAllLocked`；`driver/hwq_calc.c` 的 `RkgHwqRingPlan`（写环判定，与硬件队列共用）；`driver/jobseq.c` 的 `JsRingWrite`、`JsJobCoversExtract`；`driver/iface.c` 的 `GpuRingDoorbell` |
| 作业指令序列 | `KMD-SCH-RING-JSEQ` | 16 条指令的生成、CSIF 寄存器参数、环大小校验、门铃号写入 CS 配置 | `driver/jobseq.c` 的 `JsCsFeaturesWorkRegs`、`JsCsFeaturesScoreboards`、`JsParamsFromCsif`、`JsPrepare`、`JsRingSizeValid`；`driver/group.c` 的门铃号分配与 `RkgCsgSlotProgLocked` |

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 组的创建、CSG 绑槽与 START | [上下文与任务组](../contexts/README.md) |
| CSG/CS 事件应答 | [故障检测](../../recovery/fault-detection/README.md) |
| CSG/CS 状态切换 | [上下文与任务组](../contexts/README.md)、[槽位调度与优先级](../slot-scheduling/README.md) |
| 槽位分配、换入换出与时间片轮转 | [槽位调度与优先级](../slot-scheduling/README.md) |
| 作业完成扫描、fence 顺序上报与退役表 | [完成上报与栅栏](../fences/README.md) |
| 作业超时、CSG 状态检查、看门狗与复位 | [故障检测](../../recovery/fault-detection/README.md)、[TDR 复位与重启](../../recovery/tdr/README.md) |
| 抢占请求的处理、挂起与重提交认领 | [抢占](../preemption/README.md) |
| 命令流的内容：D3D 用户态驱动写的 CS 指令 | [上下文与提交私有数据](../../uapi/submit-private-data/README.md) |
| 环、接口页、同步对象的内存与 GPU 地址 | [内核缓冲与 tiler 堆](../../memory/kernel-buffers/README.md)、[进程地址空间](../../memory/process-vm/README.md) |
| `jobseq.c` 里的 tiler 堆编码与增长判定 | [内核缓冲与 tiler 堆](../../memory/kernel-buffers/README.md) |

本模块的代码位置表列出整个 `jobseq.c`。`jobseq.c` 的堆部分是 tiler 堆的纯逻辑，归显存管理（`docs/kmd/memory/kernel-buffers/README.md`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/submit.c` | 提交入口 `RkgWddmSubmit`、推入、环空间判断、空流标记、门铃寄存器；另有完成扫描与超时检查 |
| `driver/jobseq.c`、`driver/jobseq.h` | 指令序列、环写入与空间、作业覆盖 extract 的判定；纯逻辑，主机自测也编 |
| `driver/group.c` | 环、接口页、同步对象的分配与绑定；门铃号的分配与清零；CS 槽的 ringbuf 参数 |
| `driver/iface.c` | 门铃寄存器的写入（`GpuRingDoorbell`） |
| `driver/csffw.h` | 环的 input/output 结构与偏移、CS 配置里的门铃域 |
| `driver/render.h` | `RKG_QUEUE`、`RKG_JOB` 与队列相关原型 |

## 依赖

- 依赖组先绑槽：没有槽就没有门铃号，`RkgQueuePushLocked` 直接返回。
- 依赖内核缓冲与进程地址空间：环、接口页、同步对象都是常驻内核 BO。
- 被提交路径与调度线程调用：提交 DDI 就地推入，调度线程每轮补推（`RkgSchedPushAllLocked`）。
- 被抢占路径跳过：被保留的作业不上环。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 环与接口页的布局、一次推入的步骤、指令序列、流控、门铃、锁与设计选择。 |
| [reference.md](reference.md) | `jobseq.h` 的接口、常量、日志行、计数器。 |
| [platform.md](platform.md) | 本模块的用法与开发板实测值；环、指令编码、同步对象、门铃的硬件事实见外部文档；dxgkrnl 与 VidSch 的提交规则。 |
| [testing.md](testing.md) | 主机自测与开发板判据、验证记录、未覆盖项。 |
| [troubleshooting.md](troubleshooting.md) | 不推入、完成不前进、`SYNC_WAIT` 续期、作业超时、同步地址异常、重提交重复执行、屏障顺序等现象的查法。 |

## 术语

| 术语 | 指代 |
|---|---|
| 命令环 | 每个队列一条的环缓冲，固件从这里取作业指令 |
| 接口页 | 每队列 8 KiB 的内核 BO：低 4 KiB 是 input，高 4 KiB 是 output |
| 队列门铃寄存器 | 写 1 到 `CSF_DOORBELL(槽号 + 1)`，通知固件有活 |
| 推入 | 把一个作业的指令写进环、更新 insert、写门铃寄存器的整个过程 |
| seqno | 每队列单调递增的作业序号，由环尾的 `SYNC_ADD64` 写进同步对象 |
| 同步对象 | 组的 `Syncobjs` BO 里每队列 16 B 的 `{seqno, status, pad}` |
| 空流 | `stream_size = 0` 的作业：没有 CS 指令，只占一个完成点 |
| 槽 | CSG 槽，0～7；队列门铃号由它决定 |
