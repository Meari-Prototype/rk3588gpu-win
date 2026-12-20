---
id: KMD-DIAG
title: 诊断与日志
paths: []
---
# 诊断与日志

本模块是驱动对外的观测面：工具经 Escape 读状态、计数和日志，驱动在运行中累积计数并留住日志行。这里写工具从一次调用到读到计数和日志的全过程，以及各小模块之间怎样配合。各项码与字段见各小模块的文档。

## 一次诊断调用的全过程

诊断工具是 `tools/gpudiag.ps1`、`tools/kmtprobe.c`、`tools/kmtsmoke.c` 三个。码都取自同一张码表（共享头 `RKGPU_ESC_TABLE`），经过同一条链。

| 序 | 谁在运行 | 做什么 |
|---|---|---|
| 1 | 工具 | 枚举适配器，按 `QueryAdapterInfo` 类型 0 的应答魔数认出本驱动的适配器 |
| 2 | 工具 | 命令开始前先发 0x800，核对出参 328 字节与 ABI 版本，记下 `HwState` 与日志环的结尾位置 |
| 3 | 工具 | 开适配器；码表属性要求设备时再建 `D3DKMT` 设备取 `hDevice`；管理级码还要求进程是 elevated 管理员 |
| 4 | 工具 | 按码表填信封：魔数、abi、总长、入参字节数、码；Level 2 码置 `HardwareAccess` |
| 5 | `dxgkrnl` | 收 `D3DKMTEscape`，复制缓冲，在调用者上下文里以 PASSIVE 调 `DxgkDdiEscape`，见 [Escape](../../external/dxgkrnl/other.md#Escape) |
| 6 | 驱动 | 校验信封的长度、魔数、abi、总长与入参 `status`，按码的号段给 `Diag.EscapeBySeg` 加一 |
| 7 | 驱动 | 查码表；退役码返回 `STATUS_NOT_SUPPORTED`；核对入参字节数与出参容量 |
| 8 | 驱动 | 核权限：`hDevice`、设备创建者的管理员位、Level 2 的 `HardwareAccess` |
| 9 | 驱动 | 按号段分发：0x800 段进 `RkgEscDiag`，0xC00 段进 `RkgEscRender`，0xE00～0xE06 逐个判 |
| 10 | 驱动 | 处理函数读驱动状态或硬件，把结果写进参数区；结果进信封 `status`，第 0 段风格的码另把写出字节数写进 `args_size` |
| 11 | `dxgkrnl`、工具 | 整块缓冲拷回用户态；工具按同一个头取出 `status`、`args_size` 与参数区，命令结束再读一次日志环，打出新增的行 |

信封坏（长度、魔数、abi、总长、入参 `status`、大小不符）时 DDI 直接失败，缓冲不保证回写；信封合法时 DDI 一定返回成功，成败只在信封 `status` 里。

## 读到计数

- 计数存在适配器上下文的 `Diag` 里，按 QAI 类型、DDI 入口、三路中断、Escape 号段、分页与分配分组存下标，随适配器一起分配。
- 累加全用原子操作，不占锁，任何 IRQL 都能写：ISR、DPC 与提交线程都往里加。
- 0xE01 一次取回整份快照，ABI 5 为 1064 字节、ABI 4 为 1048 字节：逐项拷 `RKG_DIAG`，尾部附本次调用的进程号、线程号、IRQL 与形态位。
- 工具三种判读：单次值、前后差、两次快照对账。`kmtprobe counters` 打一份；`irqtest` 比 `isr_claimed` 的增量；回归脚本比 `alloc`、`kobj`、`ddi` 三组建销是否平衡。
- 0xC80 另回四个计数：提交数、完成数、复位次数、最近复位原因。
- 停机时 `StopDevice` 把整份计数打成日志行，只读不清零；计数在下一次加设备时随上下文清零。

## 读到日志

- 每行先进 2 MB 的内存环，再落盘到 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`，文件到 64 MiB 时轮转成 `.log.1`；停机时把环尾写进持久状态键的 `SavedLog`（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`，不在 `Parameters` 里）。
- 0x801 从环里按字节位置读，回下一次要传的位置 `Next` 与未读就被覆盖的字节数 `Dropped`；单次文本最多 64 KiB。
- `gpudiag log` 把读到的位置存在 `<LogDir>\.logpos`，缺省只打前一次之后的新行；`-Saved` 读服务键的持久状态键里的 `SavedLog`（`Parameters` 里没有），`-Kernel` 直接读日志文件。
- 回归脚本从日志文件里取行判结果：`E` 行按白名单逐条对数，白名单外任何一条判失败；`W` 行只计数。
- 日志内容与 `SavedLog` 的关系见[内核日志](kernel-log/README.md)；写日志的开关 `LiveLog` 在驱动加载时读一次，改它要重载驱动。

## 小模块的分工

| 小模块 | 在链上的位置 |
|---|---|
| [诊断类 Escape](diag-escapes/README.md) | 调用链的前半：信封、码表、权限、分发，以及每个码的行为 |
| [诊断计数与故障注入](counters-fault-injection/README.md) | 计数的来源：累加点与 0xE01、0xC80 的计数项；复位与注入 |
| [内核日志](kernel-log/README.md) | 日志的写入与出口：内存环、文件、`SavedLog`、0x801 读环 |
| [注册表参数](registry/README.md) | 链的输入：参数值与读取时机；`LiveLog` 决定要不要落盘 |
| [性能数据与时钟校准](perf-data/README.md) | 不在这条链上：系统按秒轮询的性能数据与时钟校准 |
| [ETW 事件与诊断报告](etw/README.md) | 不在这条链上：事件输出与启动失败的诊断数据 |

## 共用的规则

- 信封合法就回 DDI 成功，结果只在信封 `status`；信封坏才让 DDI 失败。调用方据此分清通道故障与操作失败。
- 权限在分发之前一次核完。管理员位在 `CreateDevice` 时查一次调用进程的主令牌并缓存，之后只按句柄指针在设备链里比对。
- 有界等待由驱动钳位：入参 0 或超过上限都按上限算。
- `E` 与 `W` 行有回归含义：`E` 行要能逐条对上白名单，`W` 行只计数。
- 整条链在 PASSIVE。只有 0x800 取三路中断计数那一步进 DIRQL，在中断锁里只拷数字。

## 术语

| 术语 | 指代 |
|---|---|
| 诊断段 | Escape 的 0x800～0x814 号段 |
| WDDM 段 | Escape 的 0xE00～0xEFF 号段，现存 0xE00～0xE06 七个码 |

信封、快照、对账三个词的定义见[诊断类 Escape 的术语](diag-escapes/README.md#术语)与[诊断计数的术语](counters-fault-injection/README.md#术语)。

## 下级模块

<!-- docs-tree:begin -->
- [诊断类 Escape](diag-escapes/README.md)（`KMD-DIAG-DESC`）：读取状态、寄存器、页表，做回环测试，按调用者权限检查；0xE04 查每个口的显示链路状态，并附三个目标的显示诊断段（与显示诊断接口同源）。
- [诊断计数与故障注入](counters-fault-injection/README.md)（`KMD-DIAG-FINJ`）：统计提交、复位等次数；启停引擎、手动复位、注入故障。
- [内核日志](kernel-log/README.md)（`KMD-DIAG-KLOG`）：内存环、日志文件轮转，停机时把日志写入注册表。
- [注册表参数](registry/README.md)（`KMD-DIAG-REG`）：读取超时、时间片、频率、高优先级进程等参数。
- [性能数据与时钟校准](perf-data/README.md)（`KMD-DIAG-PERF`）：回答节点和适配器性能数据，校准 GPU 时钟，格式化历史缓冲。
- [ETW 事件](etw/README.md)（`KMD-DIAG-ETW`）：输出 ETW 事件。诊断报告接口另列一行。
- [Mali 硬件性能计数器](hw-counters/README.md)（`KMD-DIAG-HWC`）：经固件的性能计数器接口采样，由诊断 Escape 与 `kmtprobe hwcnt` 读出；开关 `HwCounters` 缺省关闭。
- [诊断报告](diag-report/README.md)（`KMD-DIAG-DREP`）：回答 QueryDiagnosticTypesSupport 与 ControlDiagnosticReporting：本驱动没有可上报的诊断类型，两类诊断如实报 0 种，Control 只受理支持集合的子集。
- [显示诊断接口](display-diag/README.md)（`KMD-DIAG-DDIAG`）：交出 DXGK_DISPLAY_DIAGNOSTICS_INTERFACE 第 1 版，非侵入与侵入两种读法按目标报告连接、链路与扫描状态；诊断类 Escape 0xE04 的第 2 版与 `gpudiag link` 读同一份快照。
<!-- docs-tree:end -->
