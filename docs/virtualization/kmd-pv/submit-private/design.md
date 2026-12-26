# 提交与私有数据的设计

- 文档号：`VRT-KPV-SUB`。

本文写虚拟机进程送来的私有数据怎么核对：六个结构逐字段的核对结论、为什么只有两处要记日志、128 KB 上限换算成多少个，以及被否决的做法。日志的原文在 [reference.md](reference.md)；结构的字节布局在共享头 `driver/rk3588gpu_wddm.h`，本文不重复。

## 核对的原则

微软对半虚拟化驱动的要求：私有数据不得含进程相关的指针与句柄；一条 VMBus 消息最多 128 KB `[网页: learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]`。本模块的核对口径：

- 查明会出错的才拒绝，日志写对象、字段、取值。
- 拿不准的只记一行日志，不拒绝。
- 理由：来宾的 D3D11 探针已通过 8 项（开发板实测），本模块的收紧不能让它失败。

## 六个结构的逐字段核对表

"进程相关"指 CPU 指针、内核或用户句柄、进程号这类换一个进程就没有意义的值。`StreamAddr` 一类 GPU 地址是调用进程 GPU 地址空间里的值，内核把它写进同一进程的地址空间，换进程不会失效，不属于进程相关。

### RKG_QAI_PRIV_HDR（20 B，QueryAdapterInfo 的 UMDRIVERPRIVATE）

| 字段 | 取值 | 进程相关 | 来宾进程送来时 |
|---|---|---|---|
| `Magic`、`Version` | 常量 | 否 | 内核拷到栈上核魔数，与宿主同一份代码（`driver/qai.c` 的 `RkgQaiUmdPrivate`） |
| `Type`、`QueryType` | 子类型号 | 否 | 按类型应答；带虚拟机标志的查询先记一行观测（归[能力声明与观测日志](../caps/README.md)） |
| `PayloadSize`、`Reserved` | 长度 | 否 | 内核按出参缓冲的大小写应答，不受来宾影响 |

没有进程相关的值。不需要新的判定或日志。

### RKG_ALLOC_PRIV（32 B）与 RKG_ALLOC_PRIV2（48 B，CreateAllocation 每分配一份）

| 字段 | 取值 | 进程相关 | 来宾进程送来时 |
|---|---|---|---|
| `Magic`、`Version` | 常量（只收 Version 2） | 否 | `RkgAllocParsePriv` 校验，不合格返回 `STATUS_INVALID_PARAMETER`，与宿主相同 |
| `Flags`（`RKG_ALLOC_PRIV_F_*`） | 行为位 0x1～0x20 | 否 | 段选择与优先级按位走，判定与进程无关 |
| `BoFlags` | 第 1 段 BO 标志原值 | 否 | 只进日志，内核不强制（`driver/rk3588gpu_wddm.h`） |
| `ExclusiveVmSeq` | 进程 GPU 地址空间 VM 的代号 | **是** | 来源闭环：用户态经放行的 `0xC04` 查得；分页映入时再核对，不符只输出 `'E'` 行仍然映射（`driver/paging.c` 的页表更新段）。带 `F_EXCLUSIVE` 的虚拟机建分配记第一次观测行（bit1） |
| `Label` | 用户态侧的标签指针值 | **是** | 内核只进日志、一律不解引用（`driver/rk3588gpu_wddm.h` 与 `driver/alloc.c` 的 `RKG_ALLOC.Label` 注释）。非 0 时记第一次观测行（bit0） |
| `Size`、`Alignment`、`Reserved`（Version 2） | 长度 | 否 | 大于 0、取整不溢出、对齐为 2 的幂且不小于 4 KiB、`Reserved` 为 0 的检查与宿主相同（`driver/alloc.c` 的 `RkgAllocParsePriv`） |

微软要求虚拟机的私有数据不得含进程相关的指针与句柄。`Label` 是一个用户地址值，来宾用户态驱动按原样发；布局在共享头里（不改布局），内核不解引用，因此不会出错。落法：记观测日志，不改布局、不拒绝。

### RKG_CTX_PRIV（104 B，CreateContext(Virtual) 一份）

| 字段 | 取值 | 进程相关 | 来宾进程送来时 |
|---|---|---|---|
| `Magic`、`Version`、`Flags` | 常量 | 否 | 与宿主同一套校验 |
| `GroupPriority`、`MaxCompute`、`MaxFragment`、`MaxTiler`、`QueueCount` | 组参数 | 否 | 虚拟机进程跳过按映像名的优先级映射（归[虚拟机进程的权限与优先级](../vm-process/README.md)），组参数仍然核对 |
| `ComputeMask`、`FragmentMask`、`TilerMask` | GPU 能力掩码 | 否 | 内核按适配器的 `shader_present` 等核对，与进程无关 |
| `Queues[].Priority`、`Queues[].RingSize` | 队列参数 | 否 | 同上 |
| `Reserved[3]`、`Queues[].Reserved[3]` | 保留字节 | 否 | 恒 0 的填充，非进程相关，内核不单独核对（`driver/rk3588gpu_wddm.h`） |

没有进程相关的值。不需要新的判定或日志。

### RKG_SUB_PRIV（336 B，SubmitCommandVirtual 一份）

| 字段 | 取值 | 进程相关 | 来宾进程送来时 |
|---|---|---|---|
| `Magic`、`Version`、`Flags` | 常量与行为位 | 否 | `RkgSubmitUser` 校验，与宿主同一份代码（`driver/ddi_submit.c`） |
| `QueueCount`、`Queues[].QueueIndex` | 个数与下标 | 否 | 按上下文的组的队列数核对 |
| `Queues[].LatestFlush` | 缓存冲洗代号 | 否 | 位 24～30 必须为 0，与宿主相同 |
| `Queues[].StreamAddr`、`StreamSize` | CS 流的 GPU VA 与长度 | 否（进程 GPU 地址空间内的值） | 内核把它写进调用进程自己的 GPU 地址空间；来宾进程的地址空间就是它的 VM，与宿主同一处理 |
| `Queues[].FenceGpuVa`、`FenceValue` | GPU VA 与值 | 否（同上） | 忽略，非 0 记 `'W'`，与宿主相同 |
| `Queues[].Reserved[3]`、`Queues[].Reserved2` | 保留字节 | 否 | 恒 0 的填充，非进程相关，内核不单独核对（`driver/rk3588gpu_wddm.h`） |

带 `VirtualMachineData`（提交 flags 位 0x100 `[SDK: shared/d3dkmddi.h:4305-4336]`；开发板实测的虚拟机提交原值是 0x100）的提交与宿主提交进同一个 `RkgSubmitUser`：长度、魔数、`QueueCount` 与每个子队列项的检查在这条路上同样生效。没有只对宿主成立的假设（见下一节）。

### RKG_SURF_PRIV（56 B，CreateAllocation 的资源级私有数据）

| 字段 | 取值 | 进程相关 | 来宾进程送来时 |
|---|---|---|---|
| `Magic`、`Version`、`Flags`、`Reserved` | 常量 | 否 | `RkgSurfValidate` 按不可信输入校验 |
| `Width`、`Height`、`Pitch`、`Modifier` | 表面布局 | 否 | 恒线性、单 mip、单 array 元素、Pitch 256 B 对齐，Pitch × Height 不超过分配尺寸 |
| `Format`、`BindFlags`、`MiscFlags` | 格式与绑定原值 | 否 | 打开方要按不可信输入核对；内核只记表面描述 |
| `MipLevels`、`ArraySize`、`SampleCount` | 恒 1 | 否 | 大于 1 时创建方不走共享分流 |

没有进程相关的值。校验不合格时"不拒绝创建、只是不描述"是既有口径（防止破坏现有路径，`driver/alloc.c` 的 `RkgAllocNoteSurf`），对来宾同样合适。

## 没有只对宿主成立的假设

逐条查过的两处疑似：

1. 交帧登记（Escape `0xC41`）：登记副本存在上下文对象上（`RKG_CONTEXT.PBltReg`），按上下文取，不按进程查找（`driver/render.h` 与 `driver/escape.c` 的 `RkgEscPresentBltReg`）。来宾上下文一样有这个对象。
2. 呈现记录的执行：提交路径执行呈现记录时用记录里 Present 时刻调用进程的 `hKmdProcess` 查页表（`driver/dispout_blt.c` 的 `RkgDispBltExecute`）。来宾进程对象同样是本驱动 `CreateProcess` 建的，查询路径相同。

结论：没有只对宿主进程成立的假设，提交路径不需要为虚拟机加检查。

## 128 KB 上限的换算

一条 VMBus 消息的私有数据最多 128 KB = 131072 字节。换算是纯函数 `RkgPvPrivMsgMaxCount`（向下取整，`driver/vmpolicy.h`）：

| 用途 | 结构 | 大小 | 一条消息最多 |
|---|---|---|---|
| 一次建分配带几个分配 | `RKG_ALLOC_PRIV2` | 48 B | **2730**（来宾用户态的打包上限，用户态的来宾适配 `VRT-GST` 取这个数） |
| 同上，标准分配 | `RKG_STD_ALLOC_PRIV` | 88 B | 1489 |
| 一次提交的 UMD 私有数据 | `RKG_SUB_PRIV` | 336 B | 390（`QueueCount` 上限是 8，用不满） |
| 其余四个结构 | `RKG_ALLOC_PRIV` / `RKG_QAI_PRIV_HDR` / `RKG_CTX_PRIV` / `RKG_SURF_PRIV` | 32 / 20 / 104 / 56 B | 4096 / 6553 / 1260 / 2340 |

这个上限由系统在来宾一侧强制，宿主收不到超限的消息 `[推断]`，内核不为它加拒绝。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `Label` 与 `ExclusiveVmSeq` 各记第一次观测行，不拒绝 | 两个值都不会出错：`Label` 不解引用，`ExclusiveVmSeq` 有分页路径的核对；拒绝会拒掉来宾用户态驱动的正常建分配 | 对带 `Label` 的虚拟机建分配返回 `STATUS_INVALID_PARAMETER`；按微软要求把这两个字段清 0（要改共享头布局，本模块不改布局） | 本文"核对的原则"；[caps/README.md](../caps/README.md) 的"只收紧" |
| 提交路径不加新检查 | 现有检查已覆盖虚拟机提交（同一份代码）；没有查明的事实支撑再加"虚拟机专属"检查 | 把 `RkgSubmitUser` 的校验改成对虚拟机更严 | 本文"没有只对宿主成立的假设" |
| 128 KB 上限只做换算，不做内核判定 | 上限在来宾一侧由系统强制，宿主收不到超限消息 | 在 `CreateAllocation` 里按分配个数拒绝 | 上一节 |
| 观测判定写成纯函数（`RkgPvSubmitFlagsVirtual`、`RkgPvAllocPrivNote`、`RkgPvPrivMsgMaxCount`） | 内核与主机单测编同一份，判定能在电脑上测 | 判定散在 `.c` 里 | [中模块 README](../README.md) 的"共用的规则" |
