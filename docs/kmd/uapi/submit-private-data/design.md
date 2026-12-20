# 上下文与提交私有数据的设计

- 文档号：`KMD-UAPI-SPRIV`。

本文件写两份结构的归属与布局、校验顺序、空包的例外、空流与重提交的语义、版本纪律与设计选择。字段逐项见 [reference.md](reference.md)。

## 两条通道

| 通道 | 缓冲从哪来 | 结构 | 谁分配长度 |
|---|---|---|---|
| 建上下文 | `DXGKARG_CREATECONTEXT.pPrivateDriverData` | `RKG_CTX_PRIV`，至少 104 字节，多余部分忽略 | 用户态自己分配，长度写 `PrivateDriverDataSize` |
| 提交命令 | `DXGKARG_SUBMITCOMMANDVIRTUAL.pDmaBufferPrivateData` 的开头 | `RKG_SUB_PRIV`，最多 336 字节 | dxgkrnl 按 `ContextInfo.DmaBufferPrivateDataSize` 分配 |

- 提交私有数据分两段：开头是 UMD 段，长度 `DmaBufferUmdPrivateDataSize`；其后是 KMD 段。系统按 `ContextInfo.DmaBufferPrivateDataSize` 分配整块，UMD 段不能超过它 `[SDK: d3dkmddi.h:5223-5225]`。
- 驱动把 `DmaBufferPrivateDataSize` 报成 `sizeof(RKG_SUB_PRIV)`，即 336；这个数是 UMD 段的实际上限，不是 KMD 要用的空间。
- 驱动的 `ContextInfo.DmaBufferSegmentSet` 为 `0x1`（段 1），`DmaBufferSize` 为 64 KiB；它们在[上下文与任务组](../../scheduling/contexts/reference.md#ContextInfo%20回填)里写，本模块只依赖 `DmaBufferPrivateDataSize`。

## 组参数怎样来

`RKG_CTX_PRIV` 是第 1 段 `rkgpu_panthor_group_create` 加 `queue_create` 的等价物，去掉 `vm_id` 与句柄（WDDM 下进程地址空间由 `hDevice` 决定）。

| 私有数据字段 | 组参数 | 校验位置 |
|---|---|---|
| `GroupPriority` | `Prio` | 大于 `REALTIME` 拒；`REALTIME` 或没有特权的 `HIGH` 回访问拒绝（`RkgGroupCheckParams`） |
| `MaxCompute`、`MaxFragment`、`MaxTiler` | 同名上限 | 不得大于对应掩码的置位数 |
| `ComputeMask`、`FragmentMask` | 同名掩码 | 必须是 `shader_present` 的子集 |
| `TilerMask` | 同名掩码 | 必须是 `tiler_present` 的子集 |
| `QueueCount` | `QueueCount` | 1～8，且不超过本板 CS 槽数 |
| `Queues[i].Priority` | `QPrio[i]` | 0～15 |
| `Queues[i].RingSize` | `QRingSize[i]` | 4 KiB～64 KiB 且是 2 的幂（`JsRingSizeValid`） |

- 掩码与上限对照的是启动设备时读到的硬件参数（`shader_present`、`tiler_present`），不是常量。
- 队列数还受 CS 槽数限制：`csg_slot_prog` 按队列下标取 CS 接口。
- 映像名命中允许列表时，驱动自己把优先级提到 `HIGH`，不过特权门（`RkgImagePrioMap`）。虚拟机进程跳过这条映射，因为来宾进程的映像名在宿主上对不上（`RkgPvSkipImagePrioMap`）。

## 提交内容怎样用

`RKG_SUB_PRIV` 的 `Queues[0..QueueCount)` 每项对应一个作业，字段顺序与第 1 段 `rkgpu_panthor_queue_submit` 不同（那一版的 `syncs` 数组在这里换成两个预留的 fence 字段）。

- `QueueIndex` 选出组里的哪个队列，作业进该队列的待发表。
- `StreamAddr`、`StreamSize` 直接进作业指令（`CsStart`、`CsSize`）。
- `LatestFlush` 进同一条作业指令。0 表示用户态没有取号：内核驱动在收下提交时读 `LATEST_FLUSH` 寄存器代取，同一次提交的各子队列作业用同一个值；读不到寄存器（GPU 断电）时保持 0，作业开始前无条件清缓存。非 0 的值原样使用。取号规则与开关见[命令环的设计](../../scheduling/rings/design.md)的"缓存刷新号"一节。
- `FenceGpuVa`、`FenceValue` 是第二版方案的预留：非 0 时驱动只记一行 `W` 并忽略，fence 由 dxgkrnl 的监视围栏推进。
- 一次提交的全部子队列共用一个 `SubmissionFenceId`，全部完成才算该 fence 完成。
- `Flags` 的 bit1（`RKG_SUB_F_PRESENT_BLT`）表示这次提交的队列流是内核在 `DxgkDdiPresent` 时写的呈现记录。记录的 UMD 段为 0、结构在私有数据缓冲开头，提交时长度取 `DmaBufferPrivateDataSize`，与用户态提交走同一套校验后交 `RkgWddmSubmit`。

## 校验顺序

建上下文（`RkgCreateUserContext`）：

| 顺序 | 条件 | 返回 |
|---|---|---|
| 1 | `pPrivateDriverData` 为空或长度小于 104 | `STATUS_INVALID_PARAMETER` |
| 2 | 私有数据读不出来（用户态地址无效） | `STATUS_INVALID_PARAMETER` |
| 3 | 魔数、版本不符，或 `Flags` 非 0 | `STATUS_INVALID_PARAMETER` |
| 4 | `QueueCount` 为 0 或大于 8 | `STATUS_INVALID_PARAMETER` |
| 5 | `NodeOrdinal` 非 0 | `STATUS_INVALID_PARAMETER` |
| 6 | `Flags.HwQueueSupported` 且硬件调度没有生效 | `STATUS_NOT_SUPPORTED` |
| 7 | 引擎不是 `READY`、`RESETTING` | `STATUS_DEVICE_NOT_READY` |
| 8 | 已有 64 个组 | `STATUS_DEVICE_BUSY` |
| 9 | 进程没有预留区或内核叶表 | `STATUS_INSUFFICIENT_RESOURCES` |
| 10 | 组参数（优先级、掩码、队列数、环长）不合格 | `STATUS_INVALID_PARAMETER` 或 `STATUS_ACCESS_DENIED` |

- 顺序 6 的例外：硬件调度真正生效（开关为 1、系统允许、相关 DDI 已挂表）时接受 `HwQueueSupported`，这个上下文可以挂硬件队列（`RkgHwqAcceptHwQueueSupported`）。拒绝行写出开关状态与系统的状态。
- `Flags.VirtualAddressing` 为 0 时只记一行 `W`，不拒绝。
- 顺序 8 的 64 是失控泄漏的护栏，不是并发上限。

提交命令（`RkgSubmitUser`）：

| 顺序 | 条件 | 返回 |
|---|---|---|
| 0 | 先分类：空包按空操作按序完成；呈现记录把长度换成 KMD 段、允许位换成 `RKG_SUB_F_EMPTY_SYNC` 与 `RKG_SUB_F_PRESENT_BLT`；分类即拒绝直接回错 | — |
| 1 | 上下文没有组 | `STATUS_INVALID_PARAMETER` |
| 2 | 私有数据为空、长度段不足 16 字节，或长度段大于整块 | `STATUS_INVALID_PARAMETER` |
| 3 | 魔数、版本不符，或带该类不认识的标志位 | `STATUS_INVALID_PARAMETER` |
| 4 | `QueueCount` 为 0、大于 8，或长度段装不下 `16 + 40 × QueueCount` | `STATUS_INVALID_PARAMETER` |
| 5 | 任一项的 `QueueIndex` 不小于上下文的队列数 | `STATUS_INVALID_PARAMETER` |
| 6 | `LatestFlush` 的 bit24～bit30 非 0 | `STATUS_INVALID_PARAMETER` |
| 7 | `StreamAddr` 与 `StreamSize` 只有一个为 0 | `STATUS_INVALID_PARAMETER` |
| 8 | `StreamAddr` 未 64 字节对齐，或 `StreamSize` 不是 8 的倍数 | `STATUS_INVALID_PARAMETER` |
| 9 | 流的范围 `[StreamAddr, StreamAddr + StreamSize)` 没有整个落在 48 位 GPU 地址空间里 | `STATUS_INVALID_PARAMETER` |
| 10 | `StreamSize` 为 0 但没带 `RKG_SUB_F_EMPTY_SYNC` | `STATUS_INVALID_PARAMETER` |

- 顺序 9 的原因：`StreamAddr` 放进环里 `MOV48` 指令的 48 位立即数，更高的 16 位是这条指令的寄存器号与操作码（`driver/jobseq.c` 的 `JsPrepare`）。判定是纯函数 `JsStreamRangeOk`；`JsPrepare` 另把地址截到 48 位。panthor 的提交核对只查对齐 `[参考: linux/panthor/panthor_sched.c:3983-3991]`，这一条是本驱动加的。
- 顺序 2 的“长度段”对用户态提交是 `DmaBufferUmdPrivateDataSize`，对呈现记录是 `DmaBufferPrivateDataSize`。
- 顺序 2 的两个长度都要核：长度段短于 16 字节连头都读不全，长于整块说明 `ContextInfo` 与实际不符。
- 驱动只拷贝 `min(长度段, sizeof(RKG_SUB_PRIV))` 到栈上，之后不再引用用户缓冲。
- 拒绝时把原因串、实际的头字段与两个长度一起写进日志，便于对照 [reference.md](reference.md#拒绝原因)。

## 空包与呈现记录在校验之前分流

下面的包不进私有数据校验，直接按空操作按序完成：

- `Flags.ContextSwitch` 为 1。
- `DmaBufferSize` 为 0 且 `DmaBufferUmdPrivateDataSize` 为 0。
- 带 Present 类标志（`Present`、`RedirectedPresent`、`Flip`、`FlipWithNoWait`），且 `DmaBufferSize` 为 0 或 UMD 段为 0；例外是“内核写的呈现记录”。

呈现记录是这几条的唯一例外：带 Present 类标志、有 DMA、UMD 段为 0、私有数据的头是 `RKG_SUB_PRIV` 且带 `RKG_SUB_F_PRESENT_BLT` 时，包交 `RkgWddmSubmit` 在环上执行（`RkgDispCalcSubmitClass`）。

原因是这类包没有可执行内容，而 dxgkrnl 一定会提交它们；落进校验会回 `STATUS_INVALID_PARAMETER`，fence 不退役，随后触发 TDR。

分类的顺序与每一类的条件见 [reference.md 的提交分类](reference.md#提交分类)。除呈现记录以外，没登记的上下文与有登记的上下文经过同一条空包或用户态提交分支。

## 空流与重提交

- `StreamSize` 为 0 且带 `RKG_SUB_F_EMPTY_SYNC` 时，作业不写环，只取当前 seqno 作为自己的完成点：本队列此前的作业全部完成时它就完成。
- 中途抢占会保留未完成的提交。VidSch 带 `Flags.Resubmission` 重提交时，驱动用 FNV-1a 散列比对私有数据内容（各子队列的 `QueueIndex`、`StreamAddr`、`StreamSize`、`LatestFlush`，再加 `QueueCount`），对上就认领原提交，不建新作业、不重写环（`RkgSubSig`、`RkgWddmReclaim`）。
- 因此用户态重提交时必须给出与首次相同的内容；改字段会被当成新包，保留的原提交被放弃。冷丢失的组不认领，一律按新提交处理。

## 版本与布局纪律

- 两份结构各有一个版本常量，值都是 1；驱动要求请求里的版本与它相等，不等即拒。
- 两份结构的字段全是定宽整数，按 8 字节对齐打包，32 位与 64 位进程下的布局相同。
- 共享头只允许追加：改动已有结构的布局要把 `RKGPU_WDDM_ABI_VERSION` 加 1，Escape 信封的 abi 校验拒绝更老的用户态。
- 结构大小用编译期断言钉住：`RKG_CTX_QUEUE_PRIV` 8、`RKG_CTX_PRIV` 104、`RKG_SUB_QUEUE` 40、`RKG_SUB_PRIV` 336。
- 336 = 16 字节头 + 8 × 40 字节。
- 头与项里的 `Reserved` 字段驱动不读、不校验，用户态写 0。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 固定 8 项数组，不跟随实际队列数 | 大小在编译期定成 336，`ContextInfo` 能预先报出 UMD 段上限 | 变长数组或指针 | 代码 |
| UMD 段放在私有数据开头 | dxgkrnl 只把 UMD 段拷进缓冲开头，KMD 段在其后 | 把 UMD 段放在 KMD 段之后 | 维护者决定 |
| 空流用标志位显式声明 | “没有内容”与“忘了填”要能区分 | 只用 `StreamSize` 为 0 隐含 | 代码 |
| 版本必须相等 | 双方用同一份共享头编译，版本不同就是配错了 | 版本向下兼容 | 代码 |
| 重提交按内容散列认领 | 重提交的 fence 号变了，只能靠内容判断是同一个包 | 按提交顺序号配对 | 代码 |
| 系统上下文与 GDI 空上下文不用私有数据 | dxgkrnl 建这两类上下文时不填 UMD 私有数据 | 一律要求私有数据 | 代码 |
| 呈现记录只在“Present 类标志 + 有 DMA + UMD 段为 0 + 头是 `RKG_SUB_PRIV` + 带新标志”时认 | 这个形状只有内核自己写得出；其余包落在旧分支，没登记的上下文返回码不变 | 只看 `Flags` 里的 `RKG_SUB_F_PRESENT_BLT`，或只看 UMD 段为 0 | 代码 |
| 记录的校验长度取 KMD 段 | Present 时内核写在私有数据缓冲开头，提交时 UMD 段为 0 | 记录也按 UMD 段核 | 代码 |
| 记录标志或版本自相矛盾时回 `STATUS_INVALID_PARAMETER` | 记录由内核自己写，出现矛盾说明私有数据被改写或双方版本不同，不能静默执行 | 按空包完成、只记日志 | 代码 |
| `HwQueueSupported` 在硬件调度生效时接受 | 系统给 GDI 上下文与来宾上下文都带这一位；不生效时接受会建出无法使用的队列 | 一律返回不支持 | 代码 |
