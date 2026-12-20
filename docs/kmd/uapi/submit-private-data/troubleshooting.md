# 上下文与提交私有数据的排障

- 文档号：`KMD-UAPI-SPRIV`。

本文件列两份私有数据被拒的现象、原因、检查方法、处理。字段、原因串原文与返回码见 [reference.md](reference.md)，校验顺序见 [design.md](design.md)。

先按下面的模式取内核日志里的相关行：

```
select-string -path <日志> -pattern 'RKG_CTX_PRIV|submit fence|wddm group'
```

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 建上下文回 `0xC000000D`，日志 `ddi: create context on device ...: private data 0000000000000000 / 0 bytes (need 104 = RKG_CTX_PRIV)` | 调用方没给私有数据，或长度小于 104 字节 | 日志末两个数是实际指针与长度 | 整块填 `RKG_CTX_PRIV`，长度给 `sizeof`；系统上下文与空上下文不用它 |
| 日志 `RKG_CTX_PRIV magic 00000000 version 0 flags 0 (want 584b4752 / 1 / 0)` | 魔数或版本不符（用了另一份共享头），或 `Flags` 不是 0 | 日志给出实际三个值与期望值 | 用 `driver/rk3588gpu_wddm.h` 重编用户态；`Flags` 填 0，系统上下文的标识只经 `CreateContext` 的 `Flags.SystemContext` |
| 日志 `QueueCount 0 (1..8) -> STATUS_INVALID_PARAMETER` | `QueueCount` 为 0 或大于 8 | 日志给出实际队列数 | 队列数取 1～8，且不超过本板 CS 槽数 |
| 日志 `sched: wddm group rejected 0x%08x: prio ... masks ... (present shader ... tiler ..., cs slots ...)` | 组参数不合格：掩码不是 present 位图的子集、上限大于对应掩码的置位数、队列数超 CS 槽数、环长不在 4 KiB～64 KiB 或不是 2 的幂、队列优先级大于 15 | 该行给出实际参数与本板 `shader_present`、`tiler_present`、`cs slots`，逐项对照 | 按硬件能力改掩码与上限；环长取 2 的幂且在区间内 |
| 同上，`0x%08x` 是 `0xc0000022`（`STATUS_ACCESS_DENIED`） | 组优先级为 `REALTIME`，或 `HIGH` 但进程没有 `SeIncreaseBasePriorityPrivilege` | 日志里的 `prio` | 改用 `LOW` 或 `MEDIUM`；要 `HIGH` 就提升进程特权。映像名命中允许列表时驱动自己提到 `HIGH`，不用用户态请求 |
| 日志 `sched: wddm group kernel objects failed 0x%08x` | 组参数通过了，但内核对象无法建立：进程没有预留区或内核叶表，或 MCU 窗口放不下 | 同一行的状态码；前一行通常点明进程没有预留区或内核叶表 | 按进程地址空间准备的情况处理，见[上下文与任务组](../../scheduling/contexts/README.md) |
| 日志 `ddi: submit fence %u context %p: <原因串> (...) -> STATUS_INVALID_PARAMETER` | 提交私有数据不合格，`<原因串>` 指出哪一条 | 对照 [reference.md 的拒绝原因表](reference.md#拒绝原因)；同一行括号里是实际头字段与两个长度 | 按原因串改：长度、魔数版本、`QueueCount`、`QueueIndex`、`LatestFlush`、流地址与长度、空流标志 |
| 日志 `ddi: submit fence %u context %p: present blt record refused: %s (...) -> STATUS_INVALID_PARAMETER` | 呈现记录的头自相矛盾：两个标志同时置、带别的位，或版本不是 1 | 同一行的 `magic`、`version`、`flags` 是实际值 | 记录由内核在 `DxgkDdiPresent` 时写，出现这一行说明私有数据被改写或双方版本不同；用同一份 `rk3588gpu_wddm.h` 重编，查谁在写 DMA 私有数据 |
| 日志 `ddi: submit fence %u context %p: present package has dma %u but no present blt record (...): completed as a null package` | 带 Present 标志的包有 DMA，但私有数据开头不是 `'SKGR'` 或没有 `RKG_SUB_F_PRESENT_BLT`，这一帧没有执行 | 同一行的 `magic`、`flags`、`kmd`、`umd`：记录应当是 `'SKGR'`、`flags 0x2`、`kmd 336`、`umd 0` | 包按空包完成、画面不动。查 `DxgkDdiPresent` 的 GPU 拷贝路线是否真写了私有数据、提交时 UMD 段是否为 0 |
| 日志 `present blt submit counts: record 0 ...` 而 Present 已经写出过帧 | 提交路径没识别记录，或记录没进环 | `present blt gpu counts` 的 `frames` 非 0、`present blt submit counts` 的 `record` 为 0，同时看 `bad` | 按上一行查；`bad` 非 0 说明头或标志不对 |
| 日志里 `<原因串>` 是 `context has no group` | 空上下文或系统上下文走到了普通提交路径 | 前面的建上下文日志：`null context` 或 `create system context` 建的上下文没有组 | 提交命令只发到普通上下文；空包不需要私有数据 |
| fence 不退役，约 `TdrDelay` 后 TDR；日志里没有 `null submission (...) no-op, retired in order` 行 | 空包（带 Present 类标志且没有 DMA 或没有 UMD 私有数据、`ContextSwitch`、两者都 0）落进了私有数据校验，回错后 fence 不退役 | 看被拒的那一行：`dma` 大小与 `umd` 长度是否有一个为 0，以及 `flags` 是否带 Present 类标志 | 这类包必须按空操作按序完成，不能校验私有数据；呈现记录是唯一例外，它带新标志、有 DMA、UMD 段为 0 |
| 日志 `ddi: submit fence %u queue %u: FenceGpuVa ... / FenceValue ... ignored ...` | 用户态填了预留的 fence 两字段 | 这是一行 `W`，提交仍然成功 | 两字段填 0，fence 由 dxgkrnl 的监视围栏推进 |
| 中途抢占后，日志 `preempt: resubmission fence %u on wddm group %u does not match held fence %u (signature): queued as a new submission` | 重提交的私有数据与首次不同：散列只看 `QueueIndex`、`StreamAddr`、`StreamSize`、`LatestFlush` 与 `QueueCount` | 对比首次与重提交的这几个字段 | 重提交必须按原样重复首次的内容；改了字段就按新包处理，保留的原提交被放弃 |
| `kmtsmoke` 报 `FAIL step=create_context_virtual ... nt=0x... note=see KMD log ...` | 建上下文被拒，工具只报返回码 | 按本表前面几行查内核日志；`priv_size` 是否为 104 | 先跑 `-DryRun` 只验建上下文 |
| `kmtsmoke` 报 `step=submit_command ... nt=0x... note=refused by dxgkrnl` | 提交在 dxgkrnl 侧就被拒，没到驱动 | 同一次提交的内核日志里没有 `ddi: submit fence` 行 | 查上下文句柄与 `DmaBufferSize`、`SubmissionFenceId` 的填法，见 [dxgkrnl 的提交入口](../../../external/dxgkrnl/scheduling.md#提交入口) |
