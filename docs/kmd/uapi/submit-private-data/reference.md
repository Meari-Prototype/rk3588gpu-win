# 上下文与提交私有数据的接口

- 文档号：`KMD-UAPI-SPRIV`。

本文件写两份私有数据结构的逐字段、常量、返回码、拒绝原因和日志行。校验顺序与设计理由见 [design.md](design.md)。

## 上下文私有数据 `RKG_CTX_PRIV`

`DxgkDdiCreateContext`、`DxgkDdiCreateContextVirtual` 的 `pPrivateDriverData`，长度至少 104 字节，驱动只读前 104 字节。魔数 `'XKGR'` = `0x584B4752`，版本 1。

各字段表示什么见[上下文与任务组](../../scheduling/contexts/reference.md#上下文私有数据)；本文件只记偏移与本模块的校验。

| 偏移 | 类型 | 字段 | 本模块的校验 |
|---|---|---|---|
| 0 | `uint32` | `Magic` | 必须等于 `RKG_CTX_PRIV_MAGIC` |
| 4 | `uint16` | `Version` | 必须 1 |
| 6 | `uint16` | `Flags` | 必须 0 |
| 8 | `uint8` | `GroupPriority` | 0～2；`REALTIME`（3）拒绝，`HIGH` 另要特权 |
| 9 | `uint8` | `MaxCompute` | 不大于 `ComputeMask` 的置位数 |
| 10 | `uint8` | `MaxFragment` | 不大于 `FragmentMask` 的置位数 |
| 11 | `uint8` | `MaxTiler` | 不大于 `TilerMask` 的置位数 |
| 12 | `uint8` | `QueueCount` | 1～8，且不超过本板 CS 槽数 |
| 13 | `uint8[3]` | `Reserved` | 驱动不读、不校验 |
| 16 | `uint64` | `ComputeMask` | `shader_present` 的子集 |
| 24 | `uint64` | `FragmentMask` | `shader_present` 的子集 |
| 32 | `uint64` | `TilerMask` | `tiler_present` 的子集 |
| 40 | `RKG_CTX_QUEUE_PRIV[8]` | `Queues` | 只用前 `QueueCount` 项 |

每队列项 8 字节，同样只列偏移与校验：

| 偏移 | 类型 | 字段 | 校验 |
|---|---|---|---|
| 0 | `uint8` | `Priority` | 0～15 |
| 1 | `uint8[3]` | `Reserved` | 驱动不读、不校验 |
| 4 | `uint32` | `RingSize` | 4 KiB～64 KiB，2 的幂 |

- 结构大小 104 = 40 + 8 × 8，编译期断言钉住。
- 优先级常量与第 1 段 uapi 同值，便于两条通道共用填充代码。
- `QueueCount` 超出 CS 槽数时由组参数检查拒绝，`RkgCreateUserContext` 只核 1～8。

## 提交私有数据 `RKG_SUB_PRIV`

`DxgkDdiSubmitCommandVirtual` 的 `pDmaBufferPrivateData` 开头，UMD 段长度 = `DmaBufferUmdPrivateDataSize`，结构最多 336 字节。魔数 `'SKGR'` = `0x534B4752`，版本 1。

呈现记录是同一份结构的例外：它由内核在 `DxgkDdiPresent` 时写进 DMA 私有数据的开头，提交时 UMD 段为 0，长度取 `DmaBufferPrivateDataSize`。

| 偏移 | 类型 | 字段 | 取值 |
|---|---|---|---|
| 0 | `uint32` | `Magic` | `RKG_SUB_PRIV_MAGIC` |
| 4 | `uint16` | `Version` | 1 |
| 6 | `uint16` | `Flags` | 用户态提交只认 `RKG_SUB_F_EMPTY_SYNC`（0x1）；呈现记录允许 `RKG_SUB_F_EMPTY_SYNC` 与 `RKG_SUB_F_PRESENT_BLT`（0x2），其余位拒绝 |
| 8 | `uint32` | `QueueCount` | 1～8，且长度段装得下 `16 + 40 × QueueCount` |
| 16 | `RKG_SUB_QUEUE[8]` | `Queues` | 只用前 `QueueCount` 项 |

每条子队列项 40 字节：

| 偏移 | 类型 | 字段 | 取值 |
|---|---|---|---|
| 0 | `uint8` | `QueueIndex` | 小于上下文的 `QueueCount` |
| 1 | `uint8[3]` | `Reserved` | 0 |
| 4 | `uint32` | `LatestFlush` | bit24～bit30 必须 0。0 = 用户态没有取号，内核驱动在收下提交时读 `LATEST_FLUSH` 寄存器代取（读不到时作业开始前无条件清缓存；注册表值 `FlushIdMode = 1` 时恒为无条件清缓存）。非 0 = 原样作为刷新号 |
| 8 | `uint64` | `StreamAddr` | CS 流 GPU VA，64 字节对齐，连同 `StreamSize` 不超出 48 位；与 `StreamSize` 同时为 0 或同时非 0 |
| 16 | `uint32` | `StreamSize` | 字节数，8 的倍数；0 表示空流 |
| 20 | `uint32` | `Reserved2` | 0 |
| 24 | `uint64` | `FenceGpuVa` | 第二版预留；非 0 被忽略并记 `W` |
| 32 | `uint64` | `FenceValue` | 同上 |

- 结构大小 336 = 16 + 8 × 40，编译期断言钉住。
- `ContextInfo.DmaBufferPrivateDataSize` 报 336，也就是 UMD 段的长度上限。
- 一次提交的全部子队列共用一个 `SubmissionFenceId`。

## 提交分类

普通上下文的每次提交先由纯函数 `RkgDispCalcSubmitClass` 分成四类，调用点只按分类结果处理。输入是提交标志的两个布尔量、三个长度与私有数据头 16 字节里的三个字段：

| 输入 | 取自 |
|---|---|
| `ContextSwitch` | `Flags.ContextSwitch` |
| `PresentLike` | `Flags.Present`、`RedirectedPresent`、`Flip`、`FlipWithNoWait` 任一 |
| `DmaSize`、`KmdSize`、`UmdSize` | `DmaBufferSize`、`DmaBufferPrivateDataSize`、`DmaBufferUmdPrivateDataSize` |
| `PrivMagic`、`PrivVersion`、`PrivFlags` | 私有数据偏移 0、4、6 的三个字段；整块不足 16 字节时为 0 |

| 顺序 | 条件 | 分类 |
|---|---|---|
| 1 | `ContextSwitch` 非 0，或 `DmaSize` 与 `UmdSize` 都为 0 | 空包 |
| 2 | 没有 Present 类标志 | 用户态普通提交 |
| 3 | 有 Present 类标志、`DmaSize` 为 0 | 空包 |
| 4 | 有 Present 类标志、`DmaSize` 非 0、`UmdSize` 非 0 | 用户态普通提交 |
| 5 | `KmdSize` 小于 16，或 `PrivMagic` 不是 `'SKGR'` | 空包 |
| 6 | `PrivFlags` 没有 `RKG_SUB_F_PRESENT_BLT` | 空包 |
| 7 | 有 `RKG_SUB_F_PRESENT_BLT` 且带 `RKG_SUB_F_EMPTY_SYNC` | 拒绝，原因 `RKG_SUB_F_EMPTY_SYNC with RKG_SUB_F_PRESENT_BLT` |
| 8 | 有 `RKG_SUB_F_PRESENT_BLT` 且带别的位 | 拒绝，原因 `flags other than RKG_SUB_F_PRESENT_BLT` |
| 9 | `PrivVersion` 不是 1 | 拒绝，原因 `record version` |
| 10 | 其余 | 呈现记录 |

- 第 1、3 类按空操作按序完成，不进私有数据校验。
- 第 5、6 类是有 DMA 的 Present 包，却不是内核写的记录。它们也按空包完成（不执行、不回错），另计 `bad`，前 4 次各写一行原因。
- 呈现记录的长度取 `KmdSize`，用户态普通提交取 `UmdSize`。两类都照下面的校验顺序走，合格后交 `RkgWddmSubmit`。
- 长度来源不同是一条硬约束：记录的 UMD 段是 0，按 UMD 段核会判成“私有数据缺失”。
- 第 7～9 类正常走不到（记录由内核自己写），出现就说明私有数据被改写或双方版本不同。
- dwm 的 Flip 空包与没有新标志的用户态提交都落在第 1～6 类。

## 谁填谁读

两份结构的每个字段都由用户态填，驱动只读。驱动不写回任何字段：对比适配器私有信息的应答，这里没有“驱动回填”这一半。

例外是呈现记录的 `RKG_SUB_PRIV`：它由内核在 `DxgkDdiPresent` 里填（魔数、版本、`Flags` 为 `RKG_SUB_F_PRESENT_BLT`、一条子队列），提交时驱动再按上面的校验顺序读一遍。

| 参与者 | 做什么 |
|---|---|
| D3D 用户态驱动、Vulkan 驱动 | 建上下文时整块填 `RKG_CTX_PRIV`（104 字节）并给出长度；提交时整块填 `RKG_SUB_PRIV` 的前 `16 + 40 × QueueCount` 字节 |
| dxgkrnl | 建上下文时把 `pPrivateDriverData` 原样交给驱动；提交时按 `ContextInfo.DmaBufferPrivateDataSize` 分配整块、把 UMD 段拷到开头。不解释内容，见 [dxgkrnl 的提交入口](../../../external/dxgkrnl/scheduling.md#提交入口) |
| 驱动 | 拷贝到栈上校验，成功后才用；不良数据回状态码并记 `W` |

用户态怎样填 `RKG_CTX_PRIV`（`pan_wddm_kmod_submit.c`）：

- `Magic`、`Version` 取共享头里的常量。
- `GroupPriority` 取组的优先级；`MaxCompute`、`MaxFragment`、`MaxTiler` 与三个掩码、`QueueCount`、每队列的 `Priority` 与 `RingSize` 都取自调用方给的组参数，字段一一对应。
- `Flags` 与 `Reserved` 填 0。

用户态怎样填 `RKG_SUB_PRIV`（`pan_wddm_kmod_submit.c`）：

- 每条子队列项对应一条要提交的流：`QueueIndex`、`StreamAddr`、`StreamSize` 按原样填。
- `LatestFlush` 填 0；`FenceGpuVa` 与 `FenceValue` 填 0，fence 由 dxgkrnl 的监视围栏推进。
- 流为空时置 `RKG_SUB_F_EMPTY_SYNC`；用户态对应 `PAN_WDDM_STREAM_F_EMPTY_SYNC`。
- 一次调用一条提交，`QueueCount` 上限与用户态自己的上限相同（8）。

## 常量

| 名称 | 值 | 含义 |
|---|---|---|
| `RKG_CTX_PRIV_MAGIC` | `0x584B4752`（`'XKGR'`） | 上下文私有数据魔数 |
| `RKG_CTX_PRIV_VERSION` | 1 | 版本 |
| `RKG_CTX_PRIO_LOW`、`MEDIUM`、`HIGH` | 0、1、2 | 组优先级 |
| `RKG_SUB_PRIV_MAGIC` | `0x534B4752`（`'SKGR'`） | 提交私有数据魔数 |
| `RKG_SUB_PRIV_VERSION` | 1 | 版本 |
| `RKG_SUB_F_EMPTY_SYNC` | `0x0001` | 空流同步点 |
| `RKG_SUB_F_PRESENT_BLT` | `0x0002` | 这次提交带内核写的呈现记录 |
| `RKG_MAX_CS_PER_CSG` | 8 | 每上下文队列数上限 |
| `RKGPU_WDDM_ABI_VERSION` | 5 | 共享头的布局版本（Escape 信封用），入口另受理版本 4 |

## 返回码

| 返回 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 私有数据合格，上下文或提交被接受 |
| `STATUS_INVALID_PARAMETER` | 长度、魔数、版本、标志、字段取值任一不合格，或呈现记录的分类即拒绝 |
| `STATUS_NOT_SUPPORTED` | 建上下文时要求硬件队列，而硬件调度没有生效 |
| `STATUS_DEVICE_NOT_READY` | 引擎不是 `READY`、`RESETTING` |
| `STATUS_DEVICE_BUSY` | 已有 64 个组 |
| `STATUS_INSUFFICIENT_RESOURCES` | 进程没有预留区或内核叶表 |
| `STATUS_ACCESS_DENIED` | 组优先级为 `REALTIME`，或没有特权的 `HIGH` |
| `STATUS_NO_MEMORY` | 上下文簿记或作业分配失败 |

## 拒绝原因

提交被拒时，原因串写在 `ddi: submit fence ...: <原因>` 这一行里：

| 原因串 | 含义 |
|---|---|
| `context has no group` | 上下文没有组（空上下文或系统上下文走到了这里） |
| `private data missing / shorter than the RKG_SUB_PRIV header / UMD size above the buffer size` | 私有数据为空、长度段不足 16 字节，或长度段大于整块 |
| `bad magic / version / flags` | 魔数、版本不符，或 `Flags` 带不认识的位 |
| `QueueCount out of range or UMD private data too short for it` | `QueueCount` 不在 1～8，或长度段装不下该数量 |
| `QueueIndex >= the context's QueueCount` | 子队列下标超过上下文的队列数 |
| `LatestFlush bits 24..30 set` | `LatestFlush` 的保留位被置 |
| `StreamAddr / StreamSize: one is 0, the other is not` | 流地址与长度不一致 |
| `StreamAddr not 64-byte aligned or StreamSize not a multiple of 8` | 对齐或长度不合要求 |
| `StreamAddr / StreamSize: the stream does not fit in the 48-bit GPU address space` | 流的地址或末尾超出 48 位 |
| `empty stream without RKG_SUB_F_EMPTY_SYNC` | 空流但没声明空流同步点 |

前十条对呈现记录同样适用，只是长度来源不同：记录用 KMD 段，表里写“UMD”的两条按那次的实际长度读。

呈现记录的分类被拒时，原因串在 `ddi: submit fence ...: present blt record refused: <原因串>` 这一行里：

| 原因串 | 含义 |
|---|---|
| `RKG_SUB_F_EMPTY_SYNC with RKG_SUB_F_PRESENT_BLT` | 记录同时置了空流同步位与新标志：记录的流不会是空的，这是自相矛盾 |
| `flags other than RKG_SUB_F_PRESENT_BLT` | 记录带了其他标志位 |
| `record version` | 记录头的版本不是 1 |
| `missing arguments` | 分类的输入为空（只有单测会构造） |

## 日志

| 日志 | 级别 | 含义 |
|---|---|---|
| `ddi: create context on device %p: private data %p / %u bytes (need %u = RKG_CTX_PRIV)` | `W` | 私有数据为空或长度不足 |
| `ddi: create context on device %p: RKG_CTX_PRIV magic %08x version %u flags %x (want %08x / %u / 0)` | `W` | 魔数、版本、标志不符 |
| `ddi: create context on device %p: QueueCount %u (1..%u) -> STATUS_INVALID_PARAMETER` | `W` | 队列数越界 |
| `sched: wddm group rejected 0x%08x: prio %u queues %u masks c %llx f %llx t %llx max %u/%u/%u ring0 %u qprio0 %u (present shader %llx tiler %llx, cs slots %u)` | `W` | 组参数检查失败，带实际值与硬件能力 |
| `sched: wddm group %u built ...: vm %u prio %u, %u queue(s) ring0 %u @ %llx, ...` | `I` | 组按私有数据建成 |
| `ddi: submit fence %u context %p (group %u, #%ld) flags 0x%x dma va %llx size %u; private %p kmd %u umd %u head %016llx; pid %p` | `I`（前 32 次）或 `D` | 每次提交一行，`kmd` 与 `umd` 是两个长度 |
| `ddi: submit fence %u: %u queue submission(s), q[0] index %u stream %llx+%u flush %x%s (#%ld)` | `I`（每个上下文前 32 次），之后每 1024 次一行 `D`，行尾 `#n` 是这个上下文的累计提交数（与同一提交的 `ddi: submit fence %u context %p (group %u, #n)` 行同一个数；限频见[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”） | 私有数据合格后的内容摘要；后缀为 ` (present blt)`、` (empty sync)` 或空 |
| `ddi: submit fence %u context %p: %s (magic %08x version %u flags %x queues %u; kmd %u umd %u) -> STATUS_INVALID_PARAMETER` | `W` | 私有数据被拒，`%s` 是上面的原因串 |
| `ddi: submit fence %u context %p: present blt record refused: %s (magic %08x version %u flags %x; dma %u kmd %u umd %u) -> STATUS_INVALID_PARAMETER` | `W` | 呈现记录的标志或版本自相矛盾；前 4 次逐条，之后每 256 次一条 |
| `ddi: submit fence %u context %p: present package has dma %u but no present blt record (...): completed as a null package` | `W`（前 4 次，之后每 256 次） | 有 DMA 的 Present 包无法识别记录，按空包完成；只计数、不报错 |
| `ddi: submit fence %u queue %u: FenceGpuVa %llx / FenceValue %llu ignored ...` | `W` | 用户态填了预留的 fence 字段；不影响提交 |
| `ddi: submit fence %u context %p: null submission (...): no-op, retired in order` | `I`（前 32 次）或 `D` | 空包分流，没进私有数据校验；冷丢失的组改为报故障 |
| `ddi: submit fence %u context %p: queueing failed 0x%08x (nothing registered)` | `E` | 私有数据合格但建作业失败 |

停设备时多一行分类计数，只计 Present 类包：

```text
present blt submit counts: record <n> null <n> bad <n> reject <n>
```

- `record`：带新标志的呈现记录成功入队的次数。
- `null`：Present 包没有记录、按空包按序完成的次数（含 dwm 的 Flip 空包）。
- `bad`：Present 包有 DMA 却没识别记录的次数（按空包完成）。
- `reject`：分类即拒绝的次数。

上下文生命周期、`ContextInfo` 全值与销毁相关的日志见[上下文与任务组](../../scheduling/contexts/reference.md#日志)。
