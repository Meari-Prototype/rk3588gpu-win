# 诊断类 Escape 的接口与日志

本文件写每个码的输入输出、要求的权限、失败返回值、哪些工具用哪个码，以及这个模块写的日志行。分发与加锁见 [design.md](design.md)。

## 码表

属性列沿用共享头的写法：管理级 = 必须带 `hDevice` 且创建者必须是 elevated 管理员；渲染级 = 必须带 `hDevice`；Level 2 = 必须置 `Flags.HardwareAccess`；公开级 = 不带前两种属性；来宾可发 = 码表带 `RKGPU_ESCF_GUEST`，虚拟机进程只能发带这一属性的码。

| 码 | 名字 | 权限 | 入参字节 | 最小出参字节 |
|---|---|---|---|---|
| 0x800 | `GET_STATE` | 管理级 | 0 | 328 |
| 0x801 | `GET_LOG` | 管理级 | 8 | 17 |
| 0x802 | `READ_REG` | 管理级 + Level 2 | 8 | 4 |
| 0x803 | `WRITE_REG` | 管理级 + Level 2 | 16 | 8 |
| 0x804～0x807、0x809～0x80C | `POWER_ON`、`POWER_OFF`、`RESET`、`L2_POWER`、`FW_LOAD`、`FW_START`、`FW_STOP`、`FW_UNLOAD` | 退役，恒返回 `STATUS_NOT_SUPPORTED`，不看参数与权限 | 0 | 0 |
| 0x808 | `IRQ_TEST` | 管理级 + Level 2 | 8 | 32 |
| 0x80D | `PING` | 管理级 + Level 2 | 8 | 32 |
| 0x80E | `AS_DUMP` | 管理级 + Level 2 | 16 | 120 |
| 0x80F | `MCU_READ` | 管理级 + Level 2 | 16 | 4 |
| 0x810 | `ACPI_EVAL` | 管理级 + Level 2 | 48 | 88 |
| 0x811 | `READ_PHYS` | 管理级 + Level 2 | 16 | 4 |
| 0x812 | `WRITE_PHYS` | 管理级 + Level 2 | 16 | 8 |
| 0x813 | `POWER_CYCLE` | 管理级 + Level 2 | 8 | 80 |
| 0x814 | `DISP_RESUME` | 管理级 + Level 2 | 0 | 96 |
| 0x815 | `HWC_SAMPLE` | 管理级 + Level 2 | 8 | 96 |
| 0x816 | `BSTOR_PEEK` | 管理级 + Level 2 | 32 | 24 |
| 0x817 | `CPUEV_FIRE` | 管理级 + Level 2 | 8 | 4 |
| 0xE00 | `LOOPBACK` | 公开级 | 4 | 4 |
| 0xE01 | `DIAG_COUNTERS` | 渲染级 | 0 | ABI 5 为 1064；ABI 4 为 1048 |
| 0xE02 | `PT_WALK` | 管理级 | 16 | 144 |
| 0xE03 | `DISP_STATE` | 公开级 | 0 | 200 |
| 0xE04 | `DISP_LINK` | 管理级 + Level 2 | 0 | 272；容量够时 392（第 2 版，码表的最小值仍是 272） |
| 0xE05 | `DISP_HDCP` | 管理级 + Level 2 | 8 | 64 |
| 0xE06 | `GPU_CLOCK` | 管理级 + Level 2 | 8 | 32 |
| 0xE07 | `VIDEO_PROBE` | 管理级 + Level 2 | 8 | 640 |
| 0xE08 | `VIDEO_STATE` | 公开级，来宾可发 | 0 | 144 |
| 0xE09 | `DISP_CTM` | 管理级 + Level 2 | 8 | 40 |
| 0xE0A | `VIDEO_ENC_RESULT` | 公开级，来宾可发（必须带 `hContext`） | 16 | 64 |
| 0xE0B | `VIDEO_DEC_RESULT` | 公开级，来宾可发（必须传入 `hContext`） | 16 | 56 |
| 0xE0C | `VIDEO_IEP_RESULT` | 公开级，来宾可发（必须传入 `hContext`） | 16 | 264 |
| 0xE0D | `DISP_RESET` | 管理级 + Level 2 | 0 | 160 |
| 0xE0E | `DISP_PORTS` | 公开级 | 0 | 304 |
| 0xE0F | `DISP_FLIP_REJECT` | 管理级 | 8 | 16 |
| 0xE10 | `DISP_WB` | 管理级 + Level 2 | 16 | 96（读出时其后接数据） |
| 0xE11 | `VIDEO_UNITS` | 公开级 | 0 | 3744 |
| 0xE12 | `BO_CPU_SYNC` | 渲染级 | 16 | 16 |

渲染段 0xC00～0xCC0 的码归[用户态接口 › 渲染类 Escape](../../uapi/render-escapes/README.md)。码表共 53 行（诊断段 24 个、渲染段 10 个、WDDM 段 19 个），诊断与 WDDM 相关的有 43 行（24 诊断 + 19 WDDM；`RKGPU_ESC_TABLE` 里的 `RKGPU_ESC_LIST` 与 `RKGPU_ESC_ATTR_LIST`）。

## 信封级的失败返回

这些返回不看具体是哪个码，DDI 直接失败，缓冲不保证回写。

| 返回 | 条件 |
|---|---|
| `STATUS_INVALID_PARAMETER` | 缓冲长度小于 32、大于 1 MiB 或不是 8 的倍数；魔数不符；`total_size` 与长度不符；入参 `status` 非 0；入参 `args_size` 与码表不符；出参容量小于码表最小值（0xE0A、0xE0B、0xE0C 例外：返回 `STATUS_BUFFER_TOO_SMALL`，见各自小节）；0xE00 的载荷长度超出缓冲 |
| `STATUS_REVISION_MISMATCH` | 信封 ABI 既不是 5 也不是 4；4 的请求全部受理，见下节 |
| `STATUS_INVALID_DEVICE_REQUEST` | 码不在表里 |
| `STATUS_NOT_SUPPORTED` | 安全虚拟机带 `DriverKnownEscape` 的请求（本驱动一种都不实现） |

信封 `status` 里的失败（DDI 返回成功）：

| 信封 `status` | 条件 |
|---|---|
| `STATUS_NOT_SUPPORTED` | 退役码 |
| `STATUS_ACCESS_DENIED` | 管理级或渲染级码没带 `hDevice`；管理级码的设备不是由 elevated 管理员进程创建；虚拟机进程发了不带来宾属性 `RKGPU_ESCF_GUEST` 的码 |
| `STATUS_INVALID_PARAMETER` | Level 2 码没置 `Flags.HardwareAccess`；各码自己的参数检查 |

调用方只看信封 `status`；`D3DKMTEscape` 的返回值非 0 表示请求没到驱动，见 [外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape)。

## 接口版本与新旧调用方的兼容规则

信封头偏移 4 的 `abi` 由调用方填 `RKGPU_WDDM_ABI_VERSION`：当前 5，兼容版 4。

谁会发 4：

| 调用方 | 为什么发 4 |
|---|---|
| 板上的 D3D 用户态驱动（mesa 的 `pan_wddm`） | 用户态驱动不随驱动包重编。它把编译时共享头里的常量写死进二进制（`pan_wddm_kmod_esc_send` 填 `h->abi = RKGPU_WDDM_ABI_VERSION`），换了新驱动之后板上这一份仍发 4。建 D3D 设备后发的第一个私有调用是 0xC00 `PANTHOR_DEV_QUERY`，参数 16 字节、缓冲 64 字节 |
| 旧驱动包里的 `gpudiag.ps1`、`kmtprobe.exe` | 同理由旧共享头编出 |

驱动怎么处理：

- 入口只拒“既不是 5 也不是 4”的信封，返回 `STATUS_REVISION_MISMATCH`。更老的（3 及以下）与比当前版新的（6 及以上）都算未知版本，不静默放行。
- ABI 4 的请求与 ABI 5 经过同一条路：查码表、核权限、分发、回 `status` 全一样。ABI 5 只在 0xE01 尾部追加了 `process_alloc`，其它码的结构、入参、最小出参一个没动，因此结果与升版前逐字节相同。
- 版本号只用在一处：0xE01 的出参长度。4 返回 1048 字节旧短块（不写 `process_alloc`），5 返回 1064 字节；块内 `abi` 与 `size` 也按调用方版本填。最小出参的核对同样按版本（4 核 1048、5 核 1064）。
- 三个判定函数 `RkgpuEscAbiVerdict`、`RkgpuEscOutMin`、`RkgpuEscDiagCountersOutSize` 在共享头里，驱动入口与主机测试 `test\hosttest_core.c` 的 H17 走同一份规则。

组合起来的结果：

| 驱动 | 调用方 | 结果 |
|---|---|---|
| 新（5） | 旧 UMD 或旧工具（4） | 正常。0xE01 回 1048 字节，其它码与旧驱动逐字节相同 |
| 新（5） | 新工具（5） | 正常。0xE01 回 1064 字节 |
| 旧（4） | 新工具（5） | 返回 `STATUS_REVISION_MISMATCH`。旧驱动只认 4，这时换用与驱动同包的工具 |

## 0x800 GET_STATE

输入：无，`args_size` 必须为 0。

输出 328 字节 `rkgpu_esc_state`，按组看：

| 组 | 字段 | 含义 |
|---|---|---|
| 版本 | `Size`、`AbiVersion`、`DriverVersion[32]` | 第 0 段 ABI 版本固定为 1，驱动版本串以 NUL 结尾 |
| 硬件状态 | `HwState`、`Flags`、`MmioPhys`、`MmioLength`、`GpuId` | `HwState` 取 `RKGPU_ESC_HW_*`；`Flags` 是池、实时日志、ACPI 上电、泄漏、写合并、驱动侧上电六位 |
| PMU 观测 | `PmuRepair`、`PmuIdle`、`PmuIdleAck`、`PmuPwrGate` | 现场读的四个常开域寄存器；没有映射时保持 0 |
| 中断 | `Irq[3]` | 每路的中断号、向量、IRQL、标志、屏蔽、最近状态、认领次数、最近时间、不认领次数、关电期间次数 |
| 内存 | `PoolCpuVa`、`PoolPhys`、`PoolSize`、`PoolUsed`、`PtRootPhys`、`SharedPhys` | 连续池与 AS0 页表根、共享区物理地址。`PoolCpuVa` 恒为 0：池的内核虚拟地址不交给用户态，对照转储时从内核日志的 `mem: pool cpu=…` 一行取 |
| 固件 | `FwSize`、`FwVersionHash`、`McuStatus`、`GlbVersion` | 没装载时为 0 |
| 最近操作 | `LastStatus`、`LastIoctl` | 最近一次操作类的状态与码；码是功能号低 12 位 |
| 日志 | `LogTotal` | 累计写进日志环的字节数 |
| 运行时电源 | `GpuRtpmMode`（偏移 296） | 整个 GPU 运行时电源的模式，取 `RKGPU_ESC_GPU_RTPM_*`：0 关闭、1 由系统下发 F 状态、2 驱动按空闲自行断电；启动设备时定下，读它不唤醒 GPU。没有这一字段的旧驱动在此处填 0 |
| 保留 | `Reserved0`、`Reserved[3]`（偏移 300、304） | 0 |

失败返回：处理函数恒成功，只有出参容量不足（信封级 `STATUS_INVALID_PARAMETER`）。

## 0x801 GET_LOG

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `From` | 日志流字节位置；0 = 从最老保留处，`UINT64_MAX` = 只回结尾 |
| 出 | `Next` | 下次当 `From` 传 |
| 出 | `Dropped` | 未读就被覆盖的字节数 |
| 出 | 文本 | 紧跟 16 字节头，不以 NUL 结尾；长度 = `min(出参 args_size − 16, 64 KiB)` |

- 出参容量必须至少 17 字节；单次文本最多取 `min(容量 − 16, 64 KiB)`（`GPU_LOG_READ_MAX`），调用者按出参 `Next` 循环续读直到取完。
- 日志行格式与内容见[内核日志](../kernel-log/README.md)。
- 失败返回：只有出参容量不足（信封级）。

## 0x802 READ_REG 与 0x803 WRITE_REG

| 码 | 入 | 出 |
|---|---|---|
| 0x802 | `Offset`（4 对齐，`Offset + 4*Count` 不超过 MMIO 长度）、`Count`（1～1024） | `uint32_t[Count]` |
| 0x803 | `Offset`、`Value`、`Flags`（bit0 = 写前写后都不回读）、`Reserved` | `Before`、`After` |

| 返回 | 出现在 |
|---|---|
| `STATUS_INVALID_PARAMETER` | 0x802：`Offset` 未 4 对齐；`Count` 为 0 或超过 1024；地址范围超出 MMIO 长度。0x803：`Offset` 未 4 对齐；`Offset` 不小于 MMIO 长度；`Flags` 有别的位 |
| `STATUS_BUFFER_TOO_SMALL` | 出参容量小于 `Count * 4`（0x802） |
| `STATUS_DEVICE_NOT_READY` | GPU 不是由驱动上电（无法获得硬件 rundown） |
| `STATUS_INVALID_DEVICE_STATE` | 0x803 且渲染引擎在运行 |

- `Reserved` 不核对。
- 0x803 的 `Value` 原样写进寄存器。

## 0x808 IRQ_TEST

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `Which` | 0 = JOB、1 = MMU、2 = GPU |
| 入 | `TimeoutMs` | 0 或超过 500 都按 500；GPU 路不用这一项，等待上限是清缓存的 100 ms |
| 出 | `Result` | 操作状态与步码 |
| 出 | `Fired` | 1 = 该路 ISR 认领了本次触发 |
| 出 | `RawStatAfter` | 结束时的本块原始状态 |
| 出 | `LatencyUs` | 触发写入到 ISR 的耗时 |

| `Result.Status` | 步码 | 条件 |
|---|---|---|
| `STATUS_INVALID_DEVICE_STATE` | `STEP_STATE` | 硬件状态不是 `ON`、`FW_LOADED`、`FW_RUNNING` |
| `STATUS_INVALID_PARAMETER` | `STEP_STATE` | `Which` 不小于 3 |
| `STATUS_DEVICE_NOT_READY` | `STEP_IRQ` | 中断没连上 |
| `STATUS_IO_TIMEOUT` | `STEP_IRQ` | 超时内没有 ISR 认领 |

- 这个码不受“引擎运行时拦”限制，引擎在运行也能测。
- 判据是前后各读一次 0xE01 的 `isr_claimed[Which]` 增量（`GpuOpIrqTest`）。

## 0x80D PING

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `TimeoutMs` | 0 或超过 100 都按 100 |
| 入 | `Flags` | bit0 = 只轮询（JOB 屏蔽置 0） |
| 出 | `Result`、`ReqBefore`、`ReqAfter`、`Ack`、`ByIrq` | 状态、翻转前后的全局输入、结束时的 ack、是否由中断通知 |

| `Result.Status` | 步码 | 条件 |
|---|---|---|
| `STATUS_INVALID_DEVICE_STATE` | `STEP_STATE` | 硬件状态不是 `FW_RUNNING`，或全局接口没就绪；引擎在运行时也采用这一条 |
| `STATUS_INVALID_PARAMETER` | `STEP_STATE` | `Flags` 有 bit0 以外的位 |
| `STATUS_IO_TIMEOUT` | `STEP_PING` | 超时内没有 ack，同时打印现场 |

## 0x80E AS_DUMP

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `As` | 地址空间号 0～7 |
| 入 | `Flags` | bit0 = 在 CPU 侧走一遍驱动自己的页表 |
| 出 | 7 个 64 位寄存器组 + 4 个 32 位状态字 | `TRANSTAB`、`MEMATTR`、`LOCKADDR`、`FAULTADDRESS`、`TRANSCFG`、`FAULTEXTRA`、`FAULTSTATUS`、`STATUS`、MMU 与 GPU 故障状态、故障地址 |
| 出 | `WalkPte[4]`、`WalkPhys`、`WalkLevels` | 走查各级描述符、翻译结果、走了几级；只在 `Flags` bit0 且页表已建时有值 |

| 返回 | 条件 |
|---|---|
| `STATUS_INVALID_PARAMETER` | `As` 不小于 8，或 `Flags` 有别的位 |
| `STATUS_DEVICE_NOT_READY` | GPU 不是由驱动上电 |
| `STATUS_DEVICE_BUSY` | 2 s 内无法获得 `CtlLock`（有复位或引擎操作在运行） |

## 0x80F MCU_READ

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `McuVa` | MCU 虚拟地址，4 对齐 |
| 入 | `Length` | 4 的倍数，4～65536；`McuVa + Length` 不超过 4 GiB |
| 出 | `Length` 字节 | 按 32 位字读出的内存 |

| 返回 | 条件 |
|---|---|
| `STATUS_INVALID_PARAMETER` | `Length` 为 0、超过 65536、不是 4 的倍数；`McuVa` 未 4 对齐；`McuVa` 不在 4 GiB 之内，或 `McuVa + Length` 超过 4 GiB（`McuVa` 按 64 位核对，相加回绕的入参同样拒绝；判定是 `driver/mcupt.c` 的 `McuPtReadRangeOk`） |
| `STATUS_DEVICE_NOT_READY` | 硬件状态不是 `FW_LOADED` 或 `FW_RUNNING` |
| `STATUS_INVALID_ADDRESS` | 范围里有页面没映射 |
| `STATUS_DEVICE_BUSY` | 2 s 内无法获得 `CtlLock` |

## 0x810 ACPI_EVAL

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `Name[8]` | `\_SB.GPU0` 下的方法名，1～4 字符 `[A-Z0-9_]`，首字符不是数字也不是 `_`，其余 NUL 补齐 |
| 入 | `ArgCount`、`Args[4]` | 最多 4 个整数参数，按低 32 位传给 ACPI |
| 出 | `Result`、`Type`、`Count`、`Value[8]` | 状态、返回对象类型、整数个数、最多 8 个返回值 |

| `Result.Status` | 步码 | 条件 |
|---|---|---|
| `STATUS_INVALID_PARAMETER` | `STEP_STATE` | 名字不合规，或参数个数超过 4 |
| `STATUS_INVALID_DEVICE_STATE` | `STEP_STATE` | 渲染引擎在运行（分发层的闸门） |
| `STATUS_DEVICE_NOT_READY` | `STEP_ACPI` | 未获得 dxgkrnl 的 ACPI 回调 |
| ACPI 请求自己的 `NTSTATUS` | `STEP_ACPI` | 方法不存在、参数不符等 |

- `Type` 取 `RKGPU_ESC_ACPI_TYPE_NONE` 表示方法没有返回值；否则是 `ACPI_METHOD_ARGUMENT_*` 的值。
- 输出缓冲不够时驱动按方法报的长度重分配重发一次，上限 64 KiB。
- 传输层的入参格式与回调限制见 [platform.md](platform.md)。

## 0x811 READ_PHYS 与 0x812 WRITE_PHYS

| 码 | 入 | 出 |
|---|---|---|
| 0x811 | `Phys`（4 对齐）、`Count`（1～1024） | `uint32_t[Count]` |
| 0x812 | `Phys`、`Value`、`Flags`（bit0 = 不回读） | `Before`、`After` |

- 两个码都要过管理级的现场复核（设备的管理员位、调用线程的有效令牌、不是虚拟机进程）。
- 另要开关 `Parameters\DiagPhysAccess`（`REG_DWORD`，缺省 0）：启动设备时读一次作初始值，此后每一笔 0x811、0x812 在判定之前重读（`driver/core_state.c` 的 `GpuDiagPhysAccessRefresh`），改后不必重启 GPU 设备，下一次调用即按新值。只有读到 1 才受理；没有这个值、类型不对、取值不是 1 都返回 `STATUS_ACCESS_DENIED`，日志写一行拒绝行，写出码、步骤 `diag phys access`、值名 `DiagPhysAccess` 与三种状态之一（`is absent`、`is not a REG_DWORD`、`0x<取值> (want REG_DWORD 1, read again for this escape)`）。值或状态变化时另写一行 `escape diag phys access: … -> …`。发行版的两份 INF 不写这个值；开发板的安装脚本在设备启动之前写 1。开关只管这两个码。
- 只允许两个常开窗口：PMU1 `0xFD8D8000` 起 0x400、CRU `0xFD7C0000` 起 0x1000。
- 0x811 另有第三个只读窗口：VOP2 主窗前 0x2000 字节（`0xFDD90000`～`0xFDD92000`）。这个窗口经显示上下文已有的 VOP2 映射读，不另映射；适配器不在 D0（与 0xE03、0xE04 同一判据），或显示上下文不在、映射不到 0x2000 时返回 `STATUS_DEVICE_NOT_READY`。驱动日志写第一次原因，内容是显示上下文（在或不在）、字段 `Vop2` 与 `Vop2Len`、读到或需要的长度，之后只计数。
- 0x811 另有第四个只读窗口：两个 HDMI 控制器各一页（`RkgDispPortHw[Port].HdmiPa` 起 `RKG_DISP_HDMIQP_HDMI_LEN` = 0x1000 字节；端口 0 是 `0xFDE80000` 的 `hdmi0`，端口 1 是 `0xFDEA0000` 的 `hdmi1`）。两个口只许读同样 14 个字：`PKTSCHED_PKT_EN`（`0xAA8`）、`PKT_AVI_CONTENTS0～4`（`0xBE0`～`0xBF0`，5 个字）、`PKT_DRMI_CONTENTS0～7`（`0xC60`～`0xC7C`，8 个字）；整段请求必须落在其中一个连续段内（`Count` ≤ 8），跨段与整段跨出控制器页的请求同样拒绝。判定次序：适配器在 D0、显示上下文在、端口点亮（与 HDR 开关同一个门判：端口 0 看 `Port0AppliedValid`、端口 1 看 `RkgDispVpLit`，`PortPowerOff` 非 0 是"显示器关着"）、开关 `DiagPhysAccess` 为 1（分发层先判）→ 本笔映射本口控制器窗（`PAGE_READONLY | PAGE_NOCACHE`，同 `RkgDispHdmiQpCmuPeek`）→ 映射内先读 `CMU_STATUS`（`0xB0`）过时钟守卫（三路时钟没全开就解映射、不读许可表）→ 按许可表读；所有返回路径先解映射。这个窗口不建常驻映射：与 DDC、控制器配置、音频三处同一口径，用时映射、用完解映射，不填 `RKG_DISP` 的 `Hdmi[]`/`Phy[]`。适配器不在 D0、显示上下文不在、端口没点亮、显示器关着、映射失败或时钟守卫不过回 `STATUS_DEVICE_NOT_READY`；偏移不在许可表、跨段与整段跨出控制器页回 `STATUS_ACCESS_DENIED`。第一次拒绝写全原因（物理地址、字数、端口、控制器基址、读到的 `CMU_STATUS` 与时钟关闭位、哪一条不满足），之后只计数。
- 0x812 不接受 VOP2 窗口与两个 HDMI 窗口：它们都只读（VOP2 的写由显示模块自己的路径做）。
- Rockchip 的高位写使能寄存器按原值写。
- 0x812 写之前先把日志落盘，因为 PMU/CRU 写可能让 GPU 侧出事。

| 返回 | 条件 |
|---|---|
| `STATUS_INVALID_PARAMETER` | `Phys` 未 4 对齐；`Count` 为 0 或超过 1024；`Flags` 有别的位 |
| `STATUS_ACCESS_DENIED` | 开关 `DiagPhysAccess` 不是 `REG_DWORD` 1；地址不在两个常开窗口内，或整段跨出窗口；0x811 落在 HDMI 只读窗口内但偏移不在 14 字许可表、跨段或整段跨出控制器页 |
| `STATUS_DEVICE_NOT_READY` | 0x811 的地址落在 VOP2 只读窗口内，但适配器不在 D0，或显示上下文、它的 VOP2 映射不在；0x811 的地址落在 HDMI 只读窗口内，但适配器不在 D0、显示上下文不在、端口没点亮、显示器关着、控制器窗映射失败或 `CMU_STATUS` 的三路时钟没全开 |
| `STATUS_BUFFER_TOO_SMALL` | 0x811 的出参容量小于 `Count * 4` |
| `STATUS_INVALID_DEVICE_STATE` | 0x812 且渲染引擎在运行 |

这两个码不要求 GPU 由驱动上电，也不拿硬件 rundown。

## 0x813 POWER_CYCLE

- 管理级 + Level 2，权限与 0x810～0x812 相同。
- 入参 `RK3588GPU_POWER_CYCLE_IN`（8 字节）：`OffMs` 断电停留毫秒数，0～500；`Mode` 0 = 温（温断电后温重启），1 = 冷（冷拆除后冷启动）。
- 回参 `RK3588GPU_POWER_CYCLE_OUT`（80 字节）：`Result`（整体状态与停在哪一段）、`SuspendUs`/`OffUs`/`ResumeUs`（三段用时，微秒）、`SuspendStatus`/`SuspendStep`、`ResumeStatus`/`ResumeStep`、`GroupsSuspended`/`GroupsTerminated`、两端的 `HwState` 与 `Mode`。
- 只在服务键 `Parameters` 下 `PowerCycleTest` 为 1 时受理，缺省 0 拒绝。
- 拒绝原因：开关不是 1、`OffMs` 超过 500、`Mode` 不是 0 或 1、`HwState` 不是 `FW_RUNNING`、引擎不是 `READY`；取不到 `CtlLock` 也拒绝。同一个原因只写第一次日志，之后只计数。
- 信封 `status` 恒为成功；循环本身的成败、三段用时与组数在回参里。
- 执行体在 `RkgPowerCycleTest`，持 `CtlLock`、在 PASSIVE；挂起期间到达的提交仍然入队。步骤、日志与上板用法见[休眠与恢复 › 电源循环测试](../../hibernate/power-cycle-test/README.md)。

## 0x814 DISP_RESUME

- 管理级 + Level 2，权限与 0x810～0x813 相同。
- 入参无（`args_size` = 0）。回参 `RK3588GPU_DISP_RESUME_OUT`（96 字节）：`Result`、`PrepareUs`/`HoldUs`/`PowerUpUs`（写回、停留、接管三段用时）、`ClassBefore`/`ClassAfter`/`ClassUp`（模拟前、模拟后、接管后的判定）、`PortsLit` 与 `Port0Wanted`/`Port1Wanted`（两个口应当出图与实际点亮）、`FwScanPa` 与四个时序寄存器原文。
- 只在服务键 `Parameters` 下 `PowerCycleTest` 为 1 时受理，缺省 0 拒绝。它把第一个口写回接管时记下的固件帧缓冲与时序、让第二个口待机、停 1 s（固定，无参数），再调 `RkgDispAdapterPowerUp` 接管回来。
- 拒绝原因：`PowerCycleTest` 不是 1、没有显示上下文、接管时没有可用的固件帧缓冲、`Timing.Valid` 为 0、`FirstPortModeset` 为 0、`PortPowerOff[0]` 非 0。都写对象、字段与取值，同一原因只写第一次日志，之后只计数。
- 回参 `Result.Step`：0 完成、1 拒绝、2 写返回失败或模拟后判定仍是“未变”、3 接管没有把应当出图的口恢复。信封 `status` 恒为成功。
- 画面：桌面切到开机画面约 1 s 再回桌面，整段只切换一次；不做循环、没有参数、没有红绿交替。
- 工具：`kmtprobe dispresume`（也接受 `-dispresume`），每步一行 `DISPRESUME`，用法见[内核测试工具](../../../testing/board/kmt-tools/README.md)。

## 0x815 HWC_SAMPLE

取一个 Mali 硬件性能计数器样本：驱动请求固件采样并等应答，再把环形缓冲里尚未取走的样本按产生的先后原样复制到出参。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x810～0x814 相同）、入参 8 字节 `rkgpu_esc_hwc_in`、出参至少 96 字节 `rkgpu_esc_hwc_out`；分发点是 `RkgEscDiag` 的 0x815 分支，执行体是 `GpuHwcSample`（`driver/iface.c`）。环形缓冲、采样步骤、样本布局与出参逐字段的含义归[Mali 硬件性能计数器 › design.md](../hw-counters/design.md)。

- 只在服务键 `Parameters` 下 `HwCounters` 为 1 时取到样本，缺省 0 拒绝。
- 入参：`timeout_ms` 是等采样应答的毫秒数，0 或大于 100 都按 100（`RKGPU_ESC_HWC_MAX_MS`）；`flags` 必须为 0。
- 出参：96 字节的结果头之后接 `sample_count` 个样本，每个 `sample_bytes` 字节；出参 `args_size` = 96 + `sample_count` × `sample_bytes`。
- 结果头写出 `result`、`reason`、`refusals`，环的读取与写入位置，采样后的 `GLB_REQ` 与 `GLB_ACK`，等应答的微秒数，以及 L2 切片数、`shader_present` 与使能掩码。
- 出参容量放不下的样本不复制，计入 `dropped`。容量只有 96 字节时，`sample_count` 为 0。
- 先获取 `CtlLock`（最多 2 s），再共享获取 `HwGate`，因此与启动、复位、电源切换和 TDR 复位都互斥。
- 引擎运行时仍然受理：采样只翻转 `GLB_REQ` 的一位，不改中断屏蔽，不停止引擎。
- 信封 `status` 恒为成功；采样的成败在出参 `result` 与 `reason`。
- 同一个原因只写第一次日志，之后只计数；出参 `refusals` 是本原因的累计次数。

| `reason` | `result` | 条件 | 第一次的日志行 |
|---|---|---|---|
| 1 `switch-off` | `STATUS_NOT_SUPPORTED` | `HwCounters` 不是 1 | `W escape HWC_SAMPLE refused: HwCounters <值> (service key Parameters\HwCounters; …)` |
| 2 `bad-args` | `STATUS_INVALID_PARAMETER` | 入参 `flags` 不是 0 | `W escape HWC_SAMPLE refused: rkgpu_esc_hwc_in.flags <值> (must be 0); …` |
| 3 `busy` | `STATUS_DEVICE_BUSY` | 2 s 内无法获得 `CtlLock`：启动、复位或电源切换正在进行 | `W escape HWC_SAMPLE refused: CtlLock not acquired within 2000 ms …` |
| 4 `not-ready` | `STATUS_DEVICE_NOT_READY` | GPU 不是由驱动上电，`HwState` 不是 `FW_RUNNING`，或全局接口未就绪 | `W escape HWC_SAMPLE refused: HwOn <值>, HwState <名字>, IfaceReady <值> …` |
| 5 `not-active` | `STATUS_INVALID_DEVICE_STATE` | 开关为 1，但最近一次固件启动没有打开计数器；原因在那次启动的 `hwc:` 日志行 | `W escape HWC_SAMPLE refused: HwCounters 1 but the counters are off: HwcActive <值>, ring <指针>, GLB_ACK <值> …` |
| 6 `timeout` | `STATUS_IO_TIMEOUT` | 采样请求在 `timeout_ms` 内没有应答 | `E escape HWC_SAMPLE: GLB_REQ.PERFCNT_SAMPLE not acked within <毫秒> ms: req <值> ack <值> perfcnt_extract <值> perfcnt_insert <值> -> <值> perfcnt_status <值>; …` |

- 入参 `args_size` 不是 8，或出参容量小于 96：信封级 `STATUS_INVALID_PARAMETER`，分发前就拒绝。
- 工具：`kmtprobe hwcnt`，按间隔取若干个样本，打印块头与非零计数器；参数与输出格式见[Mali 硬件性能计数器 › design.md](../hw-counters/design.md)。

## 0x816 BSTOR_PEEK

按私有数据里的 `Label` 找一块共享后备存储的分配（`DXGK_FEATURE_SHARE_BACKING_STORE_WITH_KMD`），读它的 16 字节；入参 `Flags` 的 bit0 置位时先写 16 字节再读回。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x815 相同）、入参 32 字节 `rkgpu_esc_bstor_in`、出参 24 字节 `rkgpu_esc_bstor_out`；分发点是 `RkgEscBstorPeek`（`driver/escape.c`），取用与释放走 `driver/bstor.c` 的 `RkgBstorAcquire` / `RkgBstorRelease`。判定、链与访问规则归[共享后备存储 › design.md](../../memory/shared-backing-store/design.md)，工具与上板步骤归[文档号 `KMD-MEM-BSTOR` › testing.md](../../memory/shared-backing-store/testing.md)。

- 入参：`Label` 是用户态放在 `RKG_ALLOC_PRIV.Label` 里的值（只按值比较，不解引用）；`Offset` 是后备存储里的字节偏移；`Flags` 只认 bit0（`RKGPU_ESC_BSTOR_F_WRITE` = 1），其余位非 0 一律回 `STATUS_INVALID_PARAMETER`，原因行写出 `Flags` 原值与 `Label`、`Offset`。
- 归属进程：分发层已把 `hDevice` 识别为 `RKG_REQ.Device`（`PRKG_DEVICE`），有设备时内核按 `RkgProcessFromHandle(Req.Device->hKmdProcess)` 取归属进程，与 `alloc.c` 的 `RkgAllocCallerProcess` 同一口径（分配归属就是它）；没有 `hDevice` 时按 `Label` 找，日志行写明 `no hDevice, matched by label only`。本码是管理级，分发层已要求 `hDevice`，后一路只是防御。
- 出参：`Found` = 0 表示没有找到匹配的分配（信封 `status` 仍为 `STATUS_SUCCESS`，`Size` 与 `Read` 为 0）；`Found` = 1 时 `Size` 是分配尺寸（4 KiB 取整后），`Read[16]` 是 `Offset` 处的 16 字节。
- `Offset` + 16 大于分配尺寸时回 `STATUS_INVALID_PARAMETER`（原因行写出 `Offset`、分配尺寸、`Label` 与归属进程），分配引用随即放掉。
- `Flags` 的 bit0 置位时先写 `Write[16]`、再从同一处读回；返回的 `Read` 是写完之后的值。
- 访问只在 PASSIVE（`RkgBstorAcquire` 的约束）；视图（地址、大小、分配引用）只在本次调用内用完，返回值以前放掉引用。分配被销毁之后再按同一个 `Label` 找，`Found` 为 0。
- 读写经 `RkgBstorViewRead` / `RkgBstorViewWrite`（读用 `MmCopyMemory`，写之前先核对读）：系统让出并丢弃提交时会解除视图而不通知驱动。视图读不到时信封 `status` 是 `MmCopyMemory` 的失败码（或 `STATUS_PARTIAL_COPY`），出参全 0，一个字节也不写，原因行写出视图地址、`Label`、归属进程、尺寸、偏移、哪一步、`MmCopyMemory` 的返回值与拷贝的字节数。调用方在调用期间保持这块分配的 `Lock2` 映射，规则见[共享后备存储 › 访问规则](../../memory/shared-backing-store/design.md#访问规则)。
- 信封 `status` 在其余情形为成功（参数与 Offset 越界回 `STATUS_INVALID_PARAMETER`，视图读不到回上一条的失败码），找不到不是失败。
- 工具：`kmtprobe bstor`，步骤与判据见[内核测试工具](../../../testing/board/kmt-tools/README.md#bstor共享后备存储的-16-字节往返)。

## 0x817 CPUEV_FIRE

对调用者的设备置位一次调试用的 CPU 事件（`RKG_CPUEV_KIND_DEBUG`），用来在没有真实事件源时核对内核态 CPU 事件的置位路径（`DXGK_FEATURE_KMD_SIGNAL_CPU_EVENT`）。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x815、0x816 相同）、入参 8 字节 `rkgpu_esc_cpuev_fire_in`、出参 4 字节 `rkgpu_esc_cpuev_fire_out`；分发点是 `RkgEscCpuEvFire`（`driver/escape.c`）。对象与置位路径归[内核态 CPU 事件 › design.md](../../uapi/cpu-event/design.md)，入参、判定与回码归[reference.md](../../uapi/cpu-event/reference.md#cpuev_fire0x817)。

- 入参：`Kind` 只接受 `RKG_CPUEV_KIND_DEBUG`（0x8），`Reserved` 必须为 0；其余取值回 `STATUS_INVALID_PARAMETER`，原因行写出两个字段的取值与 `hDevice`。没有 `hDevice` 也拒绝（本码是管理级，分发层已经要求，这一路只作防御）。
- 出参：`Matched` 恒写 0。它不是"匹配到几个对象"的统计：置位由工作项在 `PASSIVE` 之后做，调用方以自己等的事件是否被置位为准。
- 系统没有打开特性（`CpuEv.OsEnabled` 为 0，2.7、2.9 档恒 0）时没有对象：信封成功、`Matched` = 0，事件不会被置位。
- 工具：本版没有发它的命令；`gpudiag` 只在码表里登记它，大小与属性参与启动时的自检。

## 0xE00 LOOPBACK

- 公开级：不带 `hDevice` 也能发。
- 入参 4 字节：`size` = 载荷字节数；载荷从偏移 36 起，必须在 8 对齐补齐后的范围内。
- 内核只核对“36 + 载荷长度不超过缓冲”，不解析载荷；成功时整块缓冲被 dxgkrnl 拷回，工具逐字节比对。
- 失败返回：载荷长度越界返回 `STATUS_INVALID_PARAMETER`；入参 `args_size` 不是 4 也是信封级 `STATUS_INVALID_PARAMETER`。

## 0xE01 DIAG_COUNTERS

- 渲染级：必须带 `hDevice`，不要求管理员。
- 入参无（`args_size` = 0）。ABI 5 出参 1064 字节，ABI 4 兼容请求出参 1048 字节，均从偏移 32 起写。块内 `abi` 与 `size` 使用本次请求的版本和实际返回大小。
- 出参开头是魔数、ABI、大小、槽数，然后按 QAI 类型、DDI、三路 ISR、分页、分配、本次调用上下文分组。计数项的含义与来源见[诊断计数与故障注入](../counters-fault-injection/reference.md)。
- 尾部五个形态位告诉调用方本次调用带没带设备、上下文、内核进程句柄，是不是 Level 2，设备是不是管理员建的。
- 偏移 888 的 `reserved[4]` 恒 0。显示侧的诊断（多平面翻页计数、Gamma 查找表状态）在 0xE03 的追加块里。

ABI 5 在偏移 1048 追加 16 字节 `process_alloc`，已有字段偏移不变。

| 字段 | 含义 | 记到哪个进程 |
|---|---|---|
| `created` | `CreateAllocation` 建成的对象数 | 建这个分配的进程 |
| `destroyed` | `DestroyAllocation` 认得的句柄数，含创建失败回滚 | 建这个分配的进程，不按销毁调用时的当前进程 |
| `opened` | `OpenAllocation` 建成的设备侧引用数 | 本次 `hDevice` 的进程 |
| `closed` | `CloseAllocation` 放掉的设备侧引用数，含打开失败回滚 | 本次 `hDevice` 的进程 |

`alloc` 仍是适配器全局计数，`process_alloc` 取自 `hKmdProcessHandle` 对应的 `RKG_PROCESS`。

建和毁为什么不按当前进程：开发板上销毁分配时，按当前进程号找不到发起这个分配的进程。同一次 `kmtprobe alloc` 里适配器计数与 DDI 调用次数都是平的（4/4），本进程却是 `proc_created=4`、`proc_destroyed=0`（开发板实测）。因此驱动在 `CreateAllocation` 成功时把归属进程记进分配对象，`DestroyAllocation` 计到它头上。

归属进程比分配先没了（系统先 `DestroyProcess`，再统一销毁分配）时，销毁不计：进程对象已没有 `RKG_PROCESS_MAGIC`，没有可记的对象。驱动为每个分配持一份归属进程 VM 的引用，进程对象在分配释放前不会被真正释放，因此这个判定不会访问已释放的内存。这时 `proc_destroyed` 小于 `proc_created` 是预期。

销毁时没能记到进程（归属进程已退出，或建分配时没定位到进程），驱动写一行 `W` 级日志 `alloc <分配> (#<序号>): destroy not counted to a process: <原因> (owner <指针>, owner pid <进程号>, current pid <进程号>; skipped <次数>)`，原因取 `no owner recorded at create` 或 `owner process already destroyed`。前 16 次逐条，之后每 256 次一条。

共享分配由另一个进程打开或关闭时，开与关计数记在实际发起调用的进程，不记到创建者。本进程没有 `freed`：共享对象的最后释放可能发生在另一个进程中。

失败返回：ABI 5 出参容量小于 1064，或 ABI 4 出参容量小于 1048 时是信封级 `STATUS_INVALID_PARAMETER`；快照指针为空或太小返回 `STATUS_INTERNAL_ERROR`。

## 0xE02 PT_WALK

| 方向 | 字段 | 含义 |
|---|---|---|
| 入 | `va` | 要走的 GPU 虚拟地址，必须小于 2^48 |
| 入 | `flags`、`reserved` | 必须为 0 |
| 出 | `root_pa`、`root_entries` | 根表物理地址与项数；`root_pa` = 0 表示不知道根表，不走表 |
| 出 | `table_pa[4]`、`desc[4]`、`levels` | 每级读的表地址、描述符原值、实际读了几级 |
| 出 | `resv_start`、`resv_size`、`kmd_leaf_pa`、`kmd_leaf_pte`、`linked_mask` | 本进程预留区范围、管这段的 KMD 叶表地址、叶表里该页的描述符、链接位图 |
| 出 | `out_pa` | 叶描述符有效时的输出物理地址 |
| 出 | `flags` | 见下表 |
| 出 | `as_id`、`as_active_cnt` | VM 占的 AS 号（`0xFFFFFFFF` = 不占）、在 CSG 槽上的组数 |

| `flags` 位 | 含义 |
|---|---|
| `0x001` | 有根表可走 |
| `0x002` | `va` 落在本进程预留区 |
| `0x004` | 走到的叶表 = 本进程管这段的 KMD 叶表 |
| `0x008` | 进程“已链接”状态位 |
| `0x010` | 该 VM 当前占 AS |
| `0x020` | 某一级表读失败，之后的项无效 |
| `0x040` | 叶描述符有效，`out_pa` 有效 |
| `0x080` | 根表地址是观察值，不是 `SetRootPageTable` 给的 |
| `0x100` | 第 2 步的项指向本进程自管的 KMD level-1 表 |

- 只读：不改页表，也不拿引擎。
- 走的是“创建该 `hDevice` 的进程”的地址空间。
- 失败返回：参数不合法或设备句柄对不上返回 `STATUS_INVALID_PARAMETER`；分页侧快照失败时把它的状态码原样返回。

## 0xE03 DISP_STATE

- 公开级、只读、入参无。
- 出参至少 200 字节：光圈基址与大小、已映射字节数、映射/解除映射/越界计数、测试分配的段号与地址、扫描地址、垂直同步与中断计数、翻页计数与被拒数、每个源的模式；偏移 168 的 `Reserved[8]` 恒 0。其余显示诊断在末尾的追加块里。
- 出参按调用方分两级：

| 调用方 | 偏移 88 的 `ScanPa[2]` | 末尾的追加块 |
|---|---|---|
| 管理员：带 elevated 管理员进程创建的 `hDevice`，或调用进程的主令牌是 elevated 管理员 | 当前的扫描地址 | 缓冲容得下哪一块就写哪一块 |
| 其余调用方 | 0 | 不写，出参 `args_size` 是 200 |

- 这个码不要求带 `hDevice`，没有带管理员设备时驱动在 Escape 现场查调用进程的主令牌（`RkgCallerIsElevatedAdmin`，与 `CreateDevice` 时同一套判定）。
- 扫描地址在光圈内时是 IOVA，开机接管与停机交回期间是固件帧缓冲的物理地址。追加块要读 VOP2 寄存器。两者都只给管理员。
- 其余字段两级相同：虚拟显示器驱动读的 `ConnectedMask` 与 `ConnectedSeq`、`kmtprobe` 读的光圈与测试分配字段都不受调用方级别影响。
- 非管理员调用方给了放得下追加块的缓冲（不小于 440 字节）时，第一次写一行 `W escape 0xE03: the caller (pid <p>) passed no device created by an elevated administrator and its process token is not an elevated administrator: the reply is the 200-byte head only …`，之后只计数。
- 偏移 4 的 `Version` 是 2（`RKGPU_DISP_STATE_VERSION`）。第 1 版（`RKGPU_DISP_STATE_VERSION_1`）大小与偏移 0～167 的字段相同，只是 `Reserved[8]` 装 Present 计数：相对偏移 168，`[0..1]` 调用总数（u64）、`[2..5]` flip、blt、fill、other 各一个 u32、`[6..7]` 被拒数（u64）。只读前缀字段的调用方（虚拟显示器驱动、`kmtprobe`）两版都认；`gpudiag disp` 对第 1 版从 `Reserved[8]` 取 Present 计数，对第 2 版读追加块。
- 显示侧字段的填法归显示输出大模块：[显示输出](../../../display/README.md)。虚拟显示器驱动读同一份布局。
- 连接态的两个字段：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 16 | `ConnectedMask` | 位 n 为 1 表示目标 n 接着显示器，位与 `PortMask` 相同：bit0、bit1 两个 HDMI 口，bit2 Type-C 的 DP 输出。与它在不在拓扑里、有没有出图无关 |
| 20 | `ConnectedSeq` | 报出的 `ConnectedMask` 变化的次数，十进制计数。重启 GPU 设备后从 0 重新计 |

- `ConnectedMask` 的端口 0 位在每次查询时读一次 hdmi0 的 HPD 电平（SYS_GRF `+0x384` bit16），只读；适配器不在 D0 或这次 Escape 带 `Flags.NoAdapterSynchronization` 时不读：热插拔线程在采端口 0 时这一位取它去抖后的连接态，否则 `ConnectedMask` 与 `ConnectedSeq` 回上一次报出的值；端口 1 位取热插拔线程维护的连接态；bit2 取 DP 目标的连接态（读完 EDID、有可用模式时为 1）。`PortMask` 外的目标报 0；注册表开关 `HpdForceMask` 置位的口也报 0，只用于测试（`RkgDispHpdQueryConn`）。
- 两个进程同时查到同一个变化时，`ConnectedSeq` 只加一次：掩码与序号放在一个 64 位量里，用比较交换更新（`RkgDispCalcConnStep`）。
- 没有显示上下文（`GpuDisplay` 与 `Vop2Irq` 都为 0）时两个字段都是 0。
- 合成规则、开关与日志写在[热插拔](../../../display/monitors/hotplug/design.md)。
- 失败返回：出参容量小于 200 是信封级 `STATUS_INVALID_PARAMETER`。

### 0xE03 末尾追加的九块

调用方是管理员时，出参在 `rkgpu_disp_state`（200 字节）之后按顺序追加九块，缓冲容得下哪一块就写哪一块，前面的字节一个都不动。调用方不是管理员时一块都不写，下表不适用。每块以 `Size`、`Version` 开头，计数用完整宽度的字段。块的顺序、大小与填充函数是 `driver/escape.c` 里的一张表（`RkgEscDispTail`），新块只加在表尾；写几块由 `driver/escape_calc.h` 的 `RkgEscTailPlan` 判，与主机单测同一份。结构都在 `driver/dispout_diagout.h`（wire 块在 `driver/dispout_state.h`），不进共享头。

| 出参缓冲（减 32 字节信封） | 驱动写什么 | 出参 `args_size` |
|---|---|---|
| 小于 200 | 信封级 `STATUS_INVALID_PARAMETER`，一个字段都不写 | — |
| 200 到 439 | 只写前 200 字节 | 200 |
| 440 到 535 | 前 200 字节 + `RKG_DISP_MPO_STATE`（240 字节） | 440 |
| 536 到 887 | 再加 `RKG_DISP_DESK_STATE`（96 字节） | 536 |
| 888 到 951 | 再加 `RKG_DISP_MPO_DDI_STATE`（352 字节） | 888 |
| 952 到 999 | 再加 `RKG_DISP_WIRE_STATE`（64 字节） | 952 |
| 1000 到 1031 | 再加 `RKG_DISP_PRESENT_STATE`（48 字节） | 1000 |
| 1032 到 1095 | 再加 `RKG_DISP_MPO_COUNT_STATE`（32 字节） | 1032 |
| 1096 到 1119 | 再加 `RKG_DISP_GAMMA_DIAG`（64 字节） | 1096 |
| 1120 到 1275 | 再加 `RKG_DISP_IRQ_STATE`（24 字节） | 1120 |
| 1276 及以上 | 再加 `RKG_DISP_DP_STATE`（156 字节） | 1276 |

- 版本：追加块不改 `rkgpu_disp_state` 的 `Version`（仍是 2，它只说明 `Reserved[8]` 的含义），每块各有自己的 `Size`、`Version`。只给 200 字节的读者（虚拟显示器驱动、kmtprobe）、只给 1096 字节的旧版 `gpudiag` 与只给 1120 字节的上一版 `gpudiag` 收到的字节与加这一块之前逐字相同；按 1276 字节请求的读者遇到旧驱动时按出参的 `args_size`（1120 或更短）判这一块没写。
- 按源定长的数组（`RejSrc`、`CheckCalls`、`CheckPass`、`CheckReject`、`CapsCalls`、`CapsLast`、`Vsync`）固定为 2 项（`RKG_DISP_DIAG_SRCS`），只报源 0、1；按口号定长的数组同样固定为两个口。显示源与目标增加到 3 个之后这些块的长度不变，旧读者收到的字节不变。

`RKG_DISP_MPO_STATE` 报每口的池、两个平面的翻页与拒绝计数、最近一次拒绝的平面与原因：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 240 |
| 4 | `Version` | 1（`RKG_DISP_MPO_STATE_VERSION`） |
| 8 | `Mpo` | 开关 `Mpo` 的原值 |
| 12 | `MpoCapsOn` | 适配器报告了 `SupportMultiPlaneOverlay` |
| 16 | `FlipCount` | 两个平面的写清单真的排出来的次数 |
| 20 | `RejTotal` | 两个源加起来被拒的次数 |
| 24 | `LastSrc` | 最近一次拒绝的源号；`0xFF` = 一次都没拒过 |
| 28 | `LastPlane`、`LastLayer`、`LastPort` | 最近一次拒绝的平面序号、层号、端口号 |
| 40 | `LastWhy`、`LastField`、`LastValue` | 最近一次拒绝的原因码、字段码与取值 |
| 52 | `Reserved0` | 保留，0 |
| 56 | `LastText[64]` | 原因名的原文（`RkgDispCalcMpoFlipName`），零结尾 |
| 120 | `RejSrc[2]` | 每源被拒的次数 |
| 128 | `Port[2]` | 每口 56 字节：`WinPa`、`ScanPa`、`ScanId`、`Port`、`Feed`（`0xFF` = 没有）、`Planes`、`OverlayOn`、`OverlayWin`、`WinEn`、`DesktopWin`、保留 |

`RKG_DISP_DESK_STATE` 报两个口的桌面窗口记录与第一个口换窗的次数：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 96 |
| 4 | `Version` | 1（`RKG_DISP_DESK_STATE_VERSION`） |
| 8 | `DeskCluster` | 开关 `DeskCluster` 的原值 |
| 12 | `Port0Win`、`Port1Win` | 每口当前的桌面窗口记录 |
| 20 | `FwdTries`、`FwdOk`、`BackTries`、`BackOk` | 换到 CLUSTER2 与换回 ESMART2 的尝试与成功次数 |
| 36 | `LastDir`、`LastResult` | 最近一次的方向（`0xFF` = 没换过）与结果码 |
| 44 | `Reserved` | 保留，0 |
| 48 | `LastWhy[48]` | 最近一次的原因名（`RkgDispCalcDeskSwName`），零结尾 |

`RKG_DISP_MPO_DDI_STATE` 报两个多平面 DDI 的计数：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 352 |
| 4 | `Version` | 2（`RKG_DISP_MPO_DDI_STATE_VERSION`） |
| 8 | `CheckCalls[2]`、`CheckPass[2]` | 每源核对的调用次数与其中放行的次数 |
| 24 | `CheckReject[2]` | 每源被拒的次数 |
| 32 | `CheckEmpty`、`CheckNoSource` | 平面数为 0 的调用数、平面数非 0 却没有合法源的调用数 |
| 40 | `CapsCalls[2]`、`CapsBadSource` | 每源能力查询的调用次数、源号越界的次数 |
| 52 | `Reserved` | 保留，0 |
| 56 | `CapsLast[2][6]` | 每源最近一次报的六个字段 |
| 104 | `Now` | 填这一块的时刻（100 ns） |
| 112 | `Vsync[2]` | 每源 120 字节：最近一次完成上报的层编号、时刻与类型（`RKG_DISP_MPO_VSYNC_REC`） |

`RKG_DISP_WIRE_STATE` 报每口的线路编码与内容类型：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 64 |
| 4 | `Version` | 1（`RKG_DISP_WIRE_STATE_VERSION`） |
| 8 | `SetTimings`、`FirstPortModeset` | 两个开关的生效取值（0 或 1） |
| 16 | `Port[2]` | 每口 24 字节：`Valid`、`Encoding`、`Bits`、`ColorSpace`（`0xFFFFFFFF` = 未定）、`ContentType`、`ContentItc`、`ContentCn` |

`RKG_DISP_PRESENT_STATE` 报 Present 的计数（`ddi_disp.c` 累加）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 48 |
| 4 | `Version` | 1（`RKG_DISP_PRESENT_STATE_VERSION`） |
| 8 | `Calls` | 调用总数（64 位） |
| 16 | `Reject` | 回 `STATUS_NOT_SUPPORTED` 的次数（64 位） |
| 24 | `Kinds[4]` | 按类型：flip、blt、fill、other |
| 40 | `Reserved[2]` | 保留，0 |

`RKG_DISP_MPO_COUNT_STATE` 报两版多平面翻页 DDI 的计数：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 32 |
| 4 | `Version` | 1（`RKG_DISP_MPO_COUNT_STATE_VERSION`） |
| 8 | `V1Count`、`V1Off`、`V1Reject` | 第 1 版收下、关平面、被拒的次数 |
| 20 | `V3Count`、`V3Off`、`V3Reject` | 第 3 版收下、关平面、被拒的次数；`V3Reject` 就是源 1 每帧翻页被拒的次数 |

`RKG_DISP_GAMMA_DIAG` 报 Gamma 查找表的状态，字段表见[Gamma 查找表 › reference.md](../../../display/color/gamma-lut/reference.md)。`LUT_PORT_SEL` 与每口 `DSP_CTRL` 的两位现场读 VOP2，只在适配器处于 D0、VOP2 窗口已映射、这次 Escape 没带 `Flags.NoAdapterSynchronization` 时读（带这一位时另有一行 `W escape 0xE03: D3DKMT_ESCAPE.Flags 0x<x> has NoAdapterSynchronization 1: …`，只写第一次）；不读时 `RegsValid` 为 0、寄存器字段为 0，第一次写一行 `W escape 0xE03: gamma block: VOP2 registers not read (adapter power D<n>, VOP2 window ...)`，之后只在 `RegsSkipped` 里计数。

- 能不能读 VOP2 每次查询只判一次（`driver/escape.c` 的 `RkgEscDispRegsReadable`），多平面叠加块与 Gamma 块都按这一次的结果：不能读时多平面叠加块每口的池（平面数、桌面窗口、叠加窗口）与叠加窗口的 `WinEn`、`WinPa` 为 0，计数、拒绝记录与已确认的扫描地址仍然报，原因看同一次出参里 Gamma 块的 `RegsValid`。
- 判 D0 读的 `PowerState` 不加锁：`DxgkDdiSetPowerState` 在第三级同步下调用，执行期间驱动里只有这一个线程（例外只有 `DxgkDdiQueryAdapterInfo`），Escape 不会与它并发 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-15、32、40]`。Escape 看到的只能是 SetPowerState 之前或返回之后的值。

`RKG_DISP_IRQ_STATE` 报 VOP2 系统中断（只开了总线错误位 `BUS_ERRPR`）的计数：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 24 |
| 4 | `Version` | 1（`RKG_DISP_IRQ_STATE_VERSION`） |
| 8 | `BusErr[2]` | SYS0、SYS1 两组 `BUS_ERRPR` 的次数，每次设备启动以来（显示上下文在启动设备时新建，停止设备时释放） |
| 16 | `BusErrStatus[2]` | 两组最近一次读到的非 0 `INT_STATUS`；0 = 没有过 |

这一块由 `driver/dispout_irq.c` 的 `RkgDispIrqStateFill` 填：只搬 ISR 记下的计数与状态，不读寄存器，因此不受"能不能读 VOP2"的判定影响。没有显示上下文时只写 `Size`、`Version`。第一次计数非 0 时 DPC 写一行 `W disp.irq: vop2 bus error (BUS_ERRPR): SYS0 <n> time(s) status 0x<s>, SYS1 <n> time(s) status 0x<s>; …`，之后只计数。

`RKG_DISP_DP_STATE` 报目标 2（DP）的状态：开关、窗口与连接器绑定、连接器驱动的状态快照、DP0 控制器与链路、目标 2 的连接态与时序、计数与最近一次失败。字段表见[显示目标接入 › reference.md](../../../usbc-dp/output/target/reference.md#0xe03%20末尾的%20dp%20块)。

- 这一块由 `driver/dispout_diag.c` 的 `RkgDispDpStateFill` 填：只搬 `RKG_DP`、`RKG_DPCONN` 与 `Tgt[2]` 的记录，不读寄存器、不发 AUX、不等待，因此不看适配器在不在 D0、也不看这次 Escape 的 `Flags`。没有显示上下文时只写 `Size`、`Version` 与几个"未读取"的哨兵。
- 读不到的字段写 `0xFFFFFFFF`：连接器驱动的状态快照（`Available`、`DpConfigured`、`PinAssignment`、`DpLanes`、`HpdHigh`、`HpdSeq`、`IrqHpdSeq`、`PhyFailed`）与目标 2 的接上、断开次数由热插拔处置记录，还没有记录时是这个值，不是 0。

- 多平面叠加、桌面窗口与多平面 DDI 三块的填充函数在 `driver/dispout_mpo.c` 与 `driver/dispout_vop2.c`；中断块的填充函数在 `driver/dispout_irq.c`；wire、Present、多平面计数、Gamma 与 DP 五块的填充函数在 `driver/dispout_diag.c`（`RkgDispWireStateFill`、`RkgDispPresentStateFill`、`RkgDispMpoCountStateFill`、`RkgDispGammaStateFill`、`RkgDispDpStateFill`），从显示上下文的记录直接搬；`driver/escape.c` 只留块表与九个一行的薄包装。都在 PASSIVE、只读寄存器或只搬计数，不写寄存器、不拿锁、不分配；除 Gamma 块的那一行 `W` 外不写日志。没读成的地方留 0；没有显示上下文时各块只写 `Size`、`Version`，wire 块的内容类型写"没有请求"。
- 原因名与原因码、字段码的对照见[多平面翻页 › design.md](../../../display/mpo/plane-flip/design.md)与[图层池](../../../display/mpo/layer-pool/README.md)；同一个原因只写第一次日志、之后只计数的规矩不变，这几块只是把“最近一次”也报出来。
- 工具侧：`gpudiag disp` 要 1276 字节，打 `present`、`mpo`、`desk`、`wire`、`mpo` 计数、`color`、`vop2 irq` 与 `dp` 各行；驱动没写某一块时打一行 `not reported`，最后一块（DP）没写时整段不打。

## 0xE04 DISP_LINK

每口的 HDMI 2.0 链路状态。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x814 同一套）、入参 0 字节、最小出参 272 字节 `sizeof(rkgpu_disp_link)`、只读；分发点是 `RkgEscDispLink`，查询体是 `RkgDispLinkQuery`（第 1 版）与 `RkgDispLinkQuery2`（第 2 版），两者都在 `driver/dispout_mode.c`。字段口径与取值来源归[HDMI 2.0 高码率 › reference.md](../../../display/hdmi/hdmi20-tmds/reference.md)。

- 按出参容量选版本：容量不小于 392 字节时回第 2 版 `rkgpu_disp_link2`——第 1 版的 272 字节原样在前，其后三个目标各一段 40 字节的显示诊断段，块头 `Size` = 392、`Version` = 2（`RKGPU_DISP_LINK_VERSION_2`）；容量在 272～391 字节之间时回第 1 版，逐字节与只有第 1 版时相同。码表的最小出参仍是 272，旧调用方不受影响；`gpudiag link` 按 392 字节请求，按回来的 `Version` 分开打印。
- 块头：第 1 版 `Size` = 272、`Version` = 1（`RKGPU_DISP_LINK_VERSION`）。除块头以外每口一列 `u32[2]`，下标 = 端口号：0 = 第一个口（hdmi0 / VP2）、1 = 第二个口（hdmi1 / VP1）。
- 出参逐字段（偏移相对块首；打印名是 `gpudiag link` 那一行的键名）：

| 偏移 | 字段 | 打印名 | 含义 |
|---|---|---|---|
| 0 | `Size` | （核对用） | 第 1 版写 272、第 2 版写 392 |
| 4 | `Version` | （核对用） | `RKGPU_DISP_LINK_VERSION`（1）或 `RKGPU_DISP_LINK_VERSION_2`（2） |
| 8 | `GpuDisplay` | `gpu_display` | 注册表 `GpuDisplay` 原值 |
| 12 | `PortMask` | `port_mask` | 本驱动的端口掩码，bit0 第一个口、bit1 第二个口、bit2 目标 2（DP） |
| 16 | `Lit[2]` | `lit` | 现算：`PortMask` 接这个口且 `PortPowerOff[Port]` 为 0 时报 `on` |
| 24 | `PixelKhz[2]` | `pixel_khz` | 当拍生效模式的像素时钟 |
| 32 | `CharRateKhz[2]` | `char_khz` | 现算：8 位 RGB 时等于像素时钟 |
| 40 | `TmdsRateKhz[2]` | `tmds_khz` | 现算：字符率乘 10 |
| 48 | `Lane140[2]` | `lane` | 时钟比档：码率高于 3400000 走 1/40 |
| 56 | `LnTop804[2]` | `ln_top804` | 软件记录：1/10 档写 0x07、1/40 档写 0x00；这个偏移不读回 |
| 64 | `ScrambleState[2]` | `scrambler` | 0 关、1 开、2 未知 |
| 72 | `ScrambLast[2]` | `scramb_last` | 最后写进 `SCRAMB_CONFIG0` 的值；`0xFFFFFFFF` = 没写过 |
| 80 | `ClkSrc109[2]` | `clk_src109` | 端口 1 读 CRU 的 `CLKSEL_CON112` 的 bit10 与 bit9 两位（2 = PHY1 像素时钟）；端口 0 或没映射上 = `0xFFFFFFFF` |
| 88 | `ScdcPresent[2]` | `scdc_present` | 这台显示器的 EDID 是否声明 SCDC |
| 96 | `SinkVer[2]` | `sink_ver` | 显示器 SCDC `0x01` 的最后缓存读数；0 = 没读到 |
| 104 | `Scdc20[2]` | `scdc20` | SCDC `0x20` 的最后缓存读数 |
| 112 | `Scdc21[2]` | `scdc21` | SCDC `0x21` 的最后缓存读数 |
| 120 | `Scdc40[2]` | `scdc40` | SCDC `0x40` 的最后缓存读数 |
| 128 | `RegAgeMs[2]` | `reg_age_ms` | 上面三项读数距今的毫秒数；`0xFFFFFFFF` = 未守护过 |
| 136 | `WriteCount[2]` | `writes` | 本口对显示器 SCDC 的写次数（含守护重写） |
| 144 | `FailCount[2]` | `fails` | 本口链路设置的失败次数 |
| 152 | `RestoreCount[2]` | `restores` | 守护重写 `0x20` 的次数 |
| 160 | `LastWhy[2]` | `last_why` | 最后一次失败的原因码；0 = 没失败过 |
| 168 | `LinkMaxKhz[2]` | `link_max_khz` | 这台 EDID 计算的链路上限（kHz）；没有有效 EDID 时回缺省 340000 |
| 176 | `LinkWhy[2]` | `link_why` | 上面那个上限的来源；没有能力块时 `NO_CAP` |
| 184 | `ModeWidth[2]` | `mode` | 生效模式宽（端口 0 没换过模式时留 0） |
| 192 | `ModeHeight[2]` | `mode` | 生效模式高 |
| 200 | `VpHTotal[2]` | `vp_total` | VOP2 时序寄存器换算的总列数 |
| 208 | `VpVTotal[2]` | `vp_total` | 总行数 |
| 216 | `VpHActive[2]` | `vp_active` | 有效宽 |
| 224 | `VpVActive[2]` | `vp_active` | 有效高 |
| 232 | `IntRaw[2]` | `int_raw` | 读 VP 的 `INT_RAW`（bit4 = `POST_BUF_EMPTY`）；只读不清 |
| 240 | `ScdcErrLane0` | `err_lanes` 的第一格 | 第二个口：现场读显示器 SCDC `0x50`/`0x51` 的通道 0 字符错误计数；`0xFFFFFFFF` = 没读到或这条通道无效 |
| 244 | `ScdcErrLane1` | 第二格 | 第二个口，同上，`0x52`/`0x53` 的通道 1 |
| 248 | `ScdcErrLane2` | 第三格 | 第二个口，同上，`0x54`/`0x55` 的通道 2 |
| 252 | `ScdcErrAgeMs` | `err_age_ms` | 上面三项那次现场读距今的毫秒数：0 = 本次查询读到的；`0xFFFFFFFF` = 加载以来一次都没读成 |
| 256 | `DeepPack[2]` | `gpudiag disp` 的 `color` 行 | 位深诊断，每口一包：VO1 GRF 颜色字段与位深、PHY 的 `0x218`、抖动位、10 位标志、读到标志（位段见共享头的 `RKGPU_DISP_LINK_DEEP_*`）；0 = 没读到 |
| 264 | `DeepTmdsKhz[2]` | 同上 | 每口的 PHY 码率 kHz，按读回的位深折算；没读到回 `0xFFFFFFFF` |

- `IntRaw` 是锁存的事件位，不是这一瞬间的电平：按位写 `INT_CLR` 清得掉。查询不写它，因为 `INT_CLR` 是中断服务例程清源的寄存器，诊断抢先清一位可能抹掉未处理的锁存事件。
- 第一个口不参与现场读 SCDC 那一段：查询在端口 0 不发 DDC 事务、不访问 hdmi0 控制器窗，因此出参里没有端口 0 的错误计数四格；端口 0 的 VP2 四个时序、`DSP_CTRL` 与 `INT_RAW` 仍然读。
- 错误计数的门判与新鲜度、等待预算、SCDC 读事务的字节数见 HDMI 2.0 那一节；查询在放掉 `Disp->Lock` 之后才拿 `Disp->Ddc.DdcLock[1]`，不影响出图。

第 2 版的诊断段：`rkgpu_disp_link2.Tgt[3]`，目标号即下标（0、1 是 HDMI 口，2 是 DP），每段 40 字节 = 10 个 `u32`，次序即偏移。三个目标的段首依次是 272、312、352。

| 段内偏移 | 字段 | 打印名 | 含义 |
|---|---|---|---|
| 0 | `Connectivity` | `connectivity` | `DXGK_DIAG_DISPLAY_CONNECTIVITY`：0 未初始化、1 没接、2 接了 |
| 4 | `Topology` | `topology` | `DXGK_DIAG_BASIC_DISPLAY_TOPOLOGY`：1 点对点、2 经转换器、5 不知道 |
| 8 | `LinkState` | `link` | `DXGK_DIAG_DISPLAY_LINK_STATE`：1 不适用（TMDS）、2 稳定、3 失败 |
| 12 | `ModeSet` | `modeset` | `DXGK_DIAG_DISPLAY_MODE_SET`：1 没有、2 已生效 |
| 16 | `MonitorState` | `monitor` | `DXGK_DIAG_MONITOR_STATE`：1 就绪、2 没就绪 |
| 20 | `ScanoutState` | `scanout` | `DXGK_DIAG_DISPLAY_SCANOUT_STATE`：1 关停、2 出图、3 只出背景色 |
| 24 | `ErrorState` | `error` | `DXGK_DIAG_DISPLAY_HARDWARE_ERROR_STATE`：1 无错误、2 扫描欠载 |
| 28 | `Bandwidth` | `bandwidth` | `DXGK_DIAG_DISPLAY_HARDWARE_BANDWIDTH`：1 足够、2 受链路限制、5 不知道 |
| 32 | `BufferCrc` | `crc` | `DXGK_DIAG_DISPLAY_SCANOUT_BUFFER_CRC`：本驱动恒 4（不知道） |
| 36 | `SubStatus` | `substatus` | `DXGK_DIAG_GETDISPLAYSTATE_SUBSTATUS_FLAGS` 各位的按位或，十六进制打印；0 = 没有错误 |

- 段的取值与系统查询的显示诊断接口同源：前四项取非侵入读法的映射结果，后五项取侵入读法的映射结果，子状态取两个映射结果的按位或（没接显示器时非侵入读法报 0、侵入读法报 `MONITOR_NOT_CONNECTED` 0x4，段里报 0x4）。字段的取法与依据归[显示诊断 › design.md](../display-diag/design.md)。
- 这一路不发 AUX：目标 2 的显示器电源按 DP 视频流是否打开推算（流已开记为 D0、未开记为 D3），因此 `gpudiag link` 一次查询最多只有第 1 版那一笔 SCDC 读事务，没有 AUX 事务。系统查询的那一路仍现读 DPCD 0x600。
- 适配器不在 D0 或 VOP2 窗口没映射时寄存器不读：段里只填前四项与子状态，后五项为 0（未初始化），与第 1 版里寄存器项留 0 同一口径。
- 没有显示上下文时第 1 版整块与三个诊断段全 0（只有块头），仍返回成功。
- 失败返回与不匹配的行为：

| 情形 | 结果 |
|---|---|
| 出参容量小于 272 | 信封 `status` = `STATUS_BUFFER_TOO_SMALL`，一个字段都不写；驱动写一行 `W`，写出请求的字节数与 272（同一个原因只写第一次） |
| 出参容量 272～391 | 回第 1 版：`Size` = 272、`Version` = 1，内容逐字节与只有第 1 版时相同 |
| 出参容量不小于 392 | 回第 2 版：`Size` = 392、`Version` = 2，第 1 版整块之后接三个目标的诊断段 |
| 入参 `args_size` 不是 0 | 分发前的信封级 `STATUS_INVALID_PARAMETER` |
| 没带 `hDevice`、设备不是管理员进程建的、没置 `HardwareAccess` | 前两种信封 `status` = `STATUS_ACCESS_DENIED`；没置 `HardwareAccess` 是 `STATUS_INVALID_PARAMETER` |
| 没有显示上下文（`Dev->Disp` 为 NULL） | 仍返回 `STATUS_SUCCESS`：块头按原样写，`GpuDisplay` 之后两口与三个诊断段全 0；写一行 `W`，同一个原因只写第一次，不断言造成它的来源 |
| 工具侧：驱动写回的字节数小于 272 | `gpudiag link` 打一行 `ERROR: link: the driver wrote <N> bytes ...`，退出码 2，不打印任何一行 |
| 工具侧：驱动只回第 1 版（`Size` 272、`Version` 1） | 按第 1 版打印，末尾加一行 `note: driver returned version 1 (no display diagnostics section)`（工具按 392 字节请求，这一行说明驱动比工具旧） |
| 工具侧：块头既不是 272 / 1 也不是 392 / 2 | `ERROR: link: block size <S> version <V>, want 272 / 1 or 392 / 2`，退出码 2，不打印任何一行 |
| 脚本装载期：布局与登记的偏移不符 | 装载就报错，退出码 2 |

## 0xE05 DISP_HDCP

按需只读一个口的显示器 HDCP（高带宽数字内容保护）接收端能力。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x814、0xE04 同一套）、入参 8 字节 `rkgpu_esc_hdcp_in`、出参 64 字节 `rkgpu_disp_hdcp`；分发点是 `RkgEscDispHdcp`。读与解码归[受保护内容 › 接收端 HDCP 能力探测 › reference.md](../../../display/protected/hdcp-sink-probe/reference.md)。

- 入参：`port`（0 = 第一个口、1 = 第二个口）与 `reserved`（调用方填 0，驱动不核对）。
- 出参逐字段（偏移相对块首）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `port` | 回显请求的端口号 |
| 4 | `result` | 结果码（`ok`、`no-hdcp-port`、`partial`、`ddc-timeout`、`hpd-low`、`port-refused`、`bad-port`、`not-ready`），取值见探测模块的参考 |
| 8 | `read_mask` | 这一趟实际读到的字节：bit0 = Bcaps、bit1 = Bksv、bit2 = HDCP2Version |
| 12 | `ksv_ones` | Bksv 40 位里 1 的个数；Bksv 没读全时 0。Bksv 原值不进日志、不进出参、不保存 |
| 16 | `bcaps` | `0x40` 的原值；没读到时 0 |
| 20 | `hdcp2_version` | `0x50` 的原值；没读到时 0 |
| 24 | `hdcp14` | 支持 HDCP 1.x（Bksv 恰好 20 个 1）：0 否、1 是 |
| 28 | `repeater` | Bcaps bit6 中继器：0 否、1 是 |
| 32 | `hdcp22` | 支持 HDCP 2.2（`0x50` bit2）：0 否、1 是、2 未知 |
| 36 | `nacks`、40 `timeouts` | 这一趟的 NACK 与超时次数 |
| 44 | `elapsed_ms` | 这一趟用时（毫秒） |
| 48 | `reserved[4]` | 恒 0 |

| 情形 | 结果 |
|---|---|
| `port` 不是 0 或 1 | 信封 `status` = `STATUS_INVALID_PARAMETER`；驱动写一行 `E` 说明端口号与取值，不写结果 `I` 行——端口号非法时没有探测可言，这是入口拒绝里唯一不写结果行的例外 |
| 没有显示上下文（`Dev->Disp` 为 NULL） | 仍返回 `STATUS_SUCCESS`：出参除回显的端口号外全 0，`result` = `not-ready`；写一行 `W`，同一个原因只写第一次 |
| 出参容量小于 64 | 信封 `status` = `STATUS_BUFFER_TOO_SMALL`，一个字段都不写；写一行 `W`（同一个原因只写第一次） |
| 端口合法、有显示上下文 | 信封 `status` 恒为 `STATUS_SUCCESS`；显示器没有 HDCP 端口、读不全、被开关拒绝等都在 `result` 里，每次读在内核日志写一行 `I` 结果 |

## 0xE06 GPU_CLOCK

运行中把 GPU 频率切到指定档。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x814、0xE04、0xE05 同一套）、入参 8 字节 `rkgpu_esc_gpu_clock_in`、出参 32 字节 `rkgpu_esc_gpu_clock_out`；分发点是 `RkgEscGpuClock`，切换体是 `driver/hw.c` 的 `GpuClockSetRuntime`，规则归[运行频率 › design.md](../../power/clock-rate/design.md)与[调频与调压 › design.md](../../power/dvfs/design.md#运行中切换频率)。

- 入参：`Mhz`（198、297、396、594、750 之一，或 0 = 清除工具设定：清掉 0xE06 设过的档、恢复按负载选档，不换档、不重启）与 `Reserved`（必须为 0）。`Reserved` 非 0、目标不在表内与 CRU 未映射三类拒绝都写一行 `W` 带对象、字段与取值，同一原因只写第一次，之后每 1000 次写一行 `D` 计数。
- 分发层的公共校验拒绝 0xE06（以及其它任何码）时都写原因行（`escape.c` 的 `RkgEscRefuse`，每个（步骤，码）只写第一次 `W`，之后只计数）：信封 `total_size`/`status` 不对；信封 `args_size` 与码表入参不符或出参容量不足（写 `args_size`、码表入参、缓冲体与出参下限四个取值）；管理级码没带 `hDevice`；Level 2 没置 `Flags.HardwareAccess`。
- 信封复用（开发板实测查明的教训）：入参与出参同在偏移 32，出参 32 字节盖写入参 8 字节，成功后分发层还把信封 `args_size` 回写成 32。工具复用同一块缓冲连续调用时，必须每次发送前重填信封 `args_size`、`status` 与入参（共享头 §19 的 `rkgpu_esc_gpu_clock_refill`，`kmtprobe` 的 `clock` 循环与主机单测 H54 调同一份函数）；不重填时第二次调用被信封校验拒成 `STATUS_INVALID_PARAMETER`，板上只剩通道级的通用拒绝行。
- 出参逐字段（偏移相对块首）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Result.Status` | 切换的 NTSTATUS：0 成功；`STATUS_DEVICE_BUSY` 锁被占；`STATUS_INVALID_DEVICE_STATE` 状态不允许；`STATUS_INVALID_PARAMETER` 目标不在表内；`STATUS_DEVICE_NOT_READY` 读回不一致后本次加载已停止调档 |
| 4 | `Result.Step` | 0 = 成功（`RKGPU_ESC_STEP_DONE`），1 = 状态或参数不允许（`RKGPU_ESC_STEP_STATE`） |
| 8 | `Result.ElapsedUs` | 这次切换的用时 |
| 16 | `AppliedMhz` | 切换后的档位；750 档的 CPLL 核对不过时是 594 |
| 20 | `SelAfter` | 读回的 `CLKSEL_CON158` 原值（不是 `& 0x40FF` 之后的值） |
| 24 | `DivFirst` | 1 = 先写分频，0 = 先写源 |
| 28 | `Reserved` | 恒 0 |

| 情形 | 结果 |
|---|---|
| 操作类码 | 信封 `status` 恒为 `STATUS_SUCCESS`，切换的成败在 `Result` 里；不分发到 `GpuOpBegin`（它取 `CtlLock` 最多等 2 s），锁与状态由 `GpuClockSetRuntime` 自己判 |
| `CtlLock` 被占 | `Result.Status` = `STATUS_DEVICE_BUSY`，本次不调档，只计数；第一次写一行 `D` |
| `HwState` 不是 `ON`、`FW_LOADED` 或 `FW_RUNNING` | `Result.Status` = `STATUS_INVALID_DEVICE_STATE`，写一行 `W` 带状态名，之后只计数 |
| 750 档的 CPLL 核对不过 | 改用 594 继续切换，`Result.Status` = 0、`AppliedMhz` = 594，写一行 `W`（同一原因只写第一次） |
| 读回不一致 | 写回改前的值，`Result.Status` = `STATUS_DEVICE_NOT_READY`，写一行 `E`，本次加载不再调档 |
| 不关门控 | 三次写 `CLKSEL_CON158`（先按判据写分频或源，再写另一半，最后一笔 `bit14` = 0），`GATE_CON66` 保持打开 |

## 0xE07 VIDEO_PROBE

按需为视频单元上电、读快照、下电。单元 0 是 vdec0、单元 2 是 AV1；模式 0 上电后立即下电，模式 1 在上电与下电之间读寄存器，模式 2 再加复位与分页的关闭、打开。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x814、0xE04 同一套）、入参 8 字节 `rkgpu_esc_video_probe_in`、出参 564 字节 `rkgpu_esc_video_probe_out`；分发点是 `RkgEscVideoProbe`，探测的全程（校验、持 `CtlLock`、落盘点）在 `RkgVidProbe`（`driver/video_hw.c`）。

- 单元不是 0 与 2、模式不是 0～2：信封 `status` = `STATUS_INVALID_PARAMETER`，不出参；同一原因只写第一次 `W` 行，之后计数。
- 其余一律信封 `status` = `STATUS_SUCCESS`：探测已执行，成败都在出参 `Result` 里，出参按已执行到的步骤填写（三份快照、失败阶段、耗时）。
- 入参、出参逐字段、`Result` 的取值与日志行归[视频单元平台 › 诊断 › reference.md](../../../video/platform/diagnostics/reference.md)；上电与下电的步骤表归[电源域与时钟](../../../video/platform/power-clock/design.md)。

## 0xE08 VIDEO_STATE

只读。公开级（不带 `hDevice`、不置 `HardwareAccess`），带来宾属性 `RKGPU_ESCF_GUEST`。入参 0 字节，出参 1400 字节 `rkgpu_video_state`，版本 10；出参容量只有 1352 字节（按版本 9 的头编的调用方）时回版本 9 的 1352 字节前缀，只有 1240 字节（按版本 8 的头编的调用方）时回版本 8 的 1240 字节前缀，只有 1048 字节（按版本 7 的头编的调用方）时回版本 7 的 1048 字节前缀，只有 392 字节（按版本 6 的头编的调用方）时回版本 6 的 392 字节前缀，只有 264 字节时回版本 5 的前缀，只有 168 字节时回版本 4 的前缀，只有 144 字节（按版本 3 的头编的调用方）时回版本 3 的 144 字节前缀。分发点是 `driver/escape.c` 的 `RkgEscVideoState`。

不读写任何视频寄存器。视频关闭、上电链没有走过、窗口没有映射时都可以调用，出参照样填写。

版本 2 在版本 1 的 64 字节之后追加 AV1 段（引擎 1、节点 2、VDPU981），版本 3 在 104 字节之后追加编码段（引擎 2、编码核 0、VEPU580），版本 4 在 144 字节之后追加在途作业段，版本 5 在 168 字节之后追加 VDPU121 段与 rkjpegd 段，版本 6 在 264 字节之后追加 vdec1 段、编码核 1 段与两个节点的两核调度段，版本 7 在 392 字节之后追加运行时电源的四项与 16 段（每段 40 字节），版本 8 在 1048 字节之后追加 VEPU121（JPEG 编码）四个核的四段（每段 12 个字段，段号按核号），版本 9 在 1240 字节之后追加 RGA3（二维加速）两核的两段（每段 12 个字段，段号按核号）与 "RGA3" 节点的两核调度段（4 个字段），版本 10 在 1352 字节之后追加 IEP2（去隔行）段（12 个字段）。已有字段的偏移不变，按 64、104、144、168、264、392、1048、1240 或 1352 字节读前缀的旧调用方得到的值不变。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 驱动写出的字节数：1400；出参容量只够版本 9 时 1352，只够版本 8 时 1240，只够版本 7 时 1048，只够版本 6 时 392，只够版本 5 时 264，只够版本 4 时 168，只够版本 3 时 144 |
| 4 | `Version` | 10；出参容量只够版本 9 时 9，只够版本 8 时 8，只够版本 7 时 7，只够版本 6 时 6，只够版本 5 时 5，只够版本 4 时 4，只够版本 3 时 3 |
| 8 | `Nodes` | 节点数，与 `DRIVERCAPS`、`PHYSICALADAPTERCAPS` 同一个来源（`RkgVidNodes`）。启动设备之前为 1 |
| 12 | `VideoEnable` | 生效值：1 表示这一次要上电，0 表示不上电（`GPU_VIDEO.Enable`） |
| 16 | `Running` | 1 表示视频在运行 |
| 20 | `Submit` | 进入提交的次数 |
| 24 | `Ok` | 通过校验并进入队列的次数 |
| 28 | `Start` | 启动作业的次数 |
| 32 | `Done` | 上报完成的次数 |
| 36 | `Fail` | 有错误位或硬件超时的次数 |
| 40 | `Timeout` | 超时的作业数 |
| 44 | `Reject` | 校验拒绝的合计 |
| 48 | `Nostart` | 拒绝启动的合计 |
| 52 | `Queued` | 队列里的作业数 |
| 56 | `Preempt` | 应答抢占的次数 |
| 60 | `Last` | 最近一次判过的 `0x380` 读数 |

AV1 段（偏移 64 起），字段与上面 vdec0 段同义，计数取自 `GPU_VIDEO.Eng[RKG_VID_ENGINE_AV1]`：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 64 | `Av1Submit` | 进入引擎 1 的提交数 |
| 68 | `Av1Ok` | 通过校验并进入队列的次数 |
| 72 | `Av1Start` | 启动作业的次数 |
| 76 | `Av1Done` | 上报完成的次数 |
| 80 | `Av1Fail` | 有错误位或硬件超时的次数 |
| 84 | `Av1Timeout` | 超时的作业数 |
| 88 | `Av1Reset` | 引擎 1 开始过的复位次数 |
| 92 | `Av1Reject` | 校验拒绝的合计 |
| 96 | `Av1Fault` | 页错误上报的次数 |
| 100 | `Av1Last` | 最近一次判过的作业所依据的 `swreg1` 读数（含认领位与错误位，不清零） |

编码段（偏移 104 起），字段与上面两段同义，计数取自 `GPU_VIDEO.Eng[RKG_VID_ENGINE_VENC0]`：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 104 | `EncSubmit` | 进入引擎 2 的提交数 |
| 108 | `EncOk` | 通过校验并进入队列的次数 |
| 112 | `EncStart` | 启动作业的次数 |
| 116 | `EncDone` | 上报完成的次数 |
| 120 | `EncFail` | 有错误位或硬件超时的次数 |
| 124 | `EncTimeout` | 超时的作业数（每作业软件预算 1.2 秒，严格早于 TDR 假设 2 s） |
| 128 | `EncReset` | 引擎 2 开始过的复位次数 |
| 132 | `EncReject` | 校验拒绝的合计（按原因的计数按 64 位求和，超过 32 位时写 `0xFFFFFFFF`） |
| 136 | `EncFault` | 页错误上报的次数 |
| 140 | `EncLast` | 最近一次判过的作业所依据的 `0x02C` 读数（原值） |

在途作业段（偏移 144 起，版本 4）。每个视频引擎一对字段：节点序取启动设备时算好的节点表，0 表示这次启动设备没有为该引擎报节点；最大值是该引擎"已受理而未完成"的作业数（`GPU_VIDEO.Eng[].VidQueueDepth`：提交入队时加一，完成、失败或被清队列时减一，正在执行的那一个也算在内）出现过的最大值，在入队时于队列锁内更新，启动设备时清零（`RkgVidInflightReset`），此后只增不减。用途是取证：系统一次交给一个视频节点几个作业。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 144 | `VdecNode` | 引擎 0（vdec0）的节点序 |
| 148 | `VdecInflightMax` | 引擎 0 在途作业数的最大值 |
| 152 | `Av1Node` | 引擎 1（AV1）的节点序 |
| 156 | `Av1InflightMax` | 引擎 1 在途作业数的最大值 |
| 160 | `EncNode` | 引擎 2（编码核 0）的节点序 |
| 164 | `EncInflightMax` | 引擎 2 在途作业数的最大值 |

VDPU121 段与 rkjpegd 段（偏移 168 起，版本 5）各 12 个字段，与编码段同义（十项计数加节点序与在途最大值）；VDPU121 段从 `LegSubmit`（168）到 `LegInflightMax`（212），rkjpegd 段从 `JpgSubmit`（216）到 `JpgInflightMax`（260）。引擎没有运行过时整段为 0，上电而没有作业时只有 `LegNode`、`JpgNode` 非 0。字段来源见[视频单元平台 › 诊断 › reference.md](../../../video/platform/diagnostics/reference.md)。

两个第二引擎段与两个节点段（偏移 264 起，版本 6）：vdec1 段从 `Vd1Submit`（264）到 `Vd1InflightMax`（308），编码核 1 段从 `Ve1Submit`（312）到 `Ve1InflightMax`（356），各 12 个字段，口径与编码段相同；第二引擎不在它主引擎那一节点的引擎集合里时整段为 0。节点 1 的两核调度段从 `DecMcNodeInflightMax`（360）到 `DecMcOrderHeldMax`（372），编码节点的同一组从 376 到 388，四项都取节点的诊断计数，单引擎节点为 0。

运行时电源段（偏移 392 起，版本 7）：四项开关与组件数，其后 16 段，每段 10 个 `uint32`（40 字节），段序等于组件序，没有的组件整段为 0；开关为 0 时四项与全部段都为 0。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 392 | `RtpmMode` | 开关 `Parameters\VideoRtpm` 的取值：0 不做、1 WDDM 电源组件、2 驱动自管 |
| 396 | `RtpmComps` | 建出的组件数（含组件 0）；开关为 0 时 0 |
| 400 | `RtpmPmState` | 控制请求记下的电源管理状态：0 未收到、1 准备启动、2 已启动、3 已停止 |
| 404 | `RtpmIdleMs` | 驱动自管的空闲时长：开关为 2 时 100，否则 0 |
| 408 + 40k | `RtpmSeg[k]` | 组件 k 的一段：`Node`（节点序，段内 0）、`FState`（4，0 = F0、1 = F1）、`ToF1`（8）、`ToF0`（12）、`Refused`（16）、`ArrivedInF1`（20）、`Fail`（24）、`LastDownUs`（28）、`LastUpUs`（32）、`MaxUpUs`（36） |

VEPU121 的四段（偏移 1048 起，版本 8）各 12 个字段，与 VDPU121、rkjpegd 两段同义（十项计数加节点序与在途最大值）：核 0 段从 `Jpe0Submit`（1048）到 `Jpe0InflightMax`（1092），核 1、2、3 段依次从 1096、1144、1192 起，到 `Jpe3InflightMax`（1236）止。段号按核号、不按节点序：`Jpe0` ～ `Jpe3` 对应核 0 ～ 3，核的节点序写在 `Jpe<n>Node` 里。某核没有运行过时整段为 0，上电而没有作业时只有 `Jpe<n>Node` 非 0。字段来源见[视频单元平台 › 诊断 › reference.md](../../../video/platform/diagnostics/reference.md)。

RGA3 的两段与节点段（偏移 1240 起，版本 9）：核 0 段从 `Rg0Submit`（1240）到 `Rg0InflightMax`（1284），核 1 段从 1288 到 `Rg1InflightMax`（1332），各 12 个字段，与 VEPU121 的四段同义（十项计数加节点序与在途最大值，`Last` 是最近一次判过的 `INT_RAW` 读数原值）；段号按核号、不按节点序，`Rg0`、`Rg1` 对应核 0、1，核的节点序写在 `Rg<n>Node` 里。核 0 没有运行过时整段为 0，上电而没有作业时只有 `Rg0Node` 非 0；核 1 是 "RGA3" 节点的第二引擎，不在节点的引擎集合里（`VideoRgaCores` 只选核 0，或启动设备建表时它没有在运行）时整段为 0。"RGA3" 节点的两核调度段从 `RgMcNodeInflightMax`（1336）到 `RgMcOrderHeldMax`（1348），四项取节点的诊断计数（`GPU_VIDEO.McNode[节点序].Cnt`），节点不是两引擎节点（核 1 不在集合里）时四项全为 0。字段来源见[视频单元平台 › 诊断 › reference.md](../../../video/platform/diagnostics/reference.md)。

IEP2 段（偏移 1352 起，版本 10）：`IepSubmit`（1352）到 `IepInflightMax`（1396），12 个字段，与 VDPU121、rkjpegd 两段同义（十项计数加节点序与在途最大值，`Last` 是最近一次判过的状态读数原值）。IEP2 是 `"IEP2"` 视频处理节点的主引擎（引擎号 `RKG_VID_ENGINE_IEP2`），没有第二引擎；它没有运行过时整段为 0，上电而没有作业时只有 `IepNode` 非 0。字段来源见[视频单元平台 › 诊断 › reference.md](../../../video/platform/diagnostics/reference.md)。

计数字段的名字与日志行 `vdec: jobs:` 的词相同。计数从驱动加载起累计，本码不清零。`gpudiag state` 的 `video_jobs` 读这一份的 vdec0 段、`video_jobs_av1` 读 AV1 段、`video_jobs_enc` 读编码段、`video_jobs_inflight` 读在途作业段与各引擎段（在行末加 vdpu121、rkjpegd、vepu121-0 ～ vepu121-3、rga3-0、rga3-1、iep2 各项）、`video_mcore` 读节点段（`Rg1Node` 非 0 时加 rga3 node 一段）、`video_rtpm` 读运行时电源段，不再读日志环。那两行日志（`vdec: nodes`、`vdec: jobs:`）仍由驱动写下，留给事后查日志。运行时电源段的取数在 `driver/video_rtpm.c` 的 `RkgVidRtpmStateFill` 里于运行时电源的自旋锁下取一份，含义见[运行时电源的参考](../../../video/platform/runtime-power/reference.md)。

编码的上电链在本次加载期间一次也没有完成时（`GPU_VIDEO.EncUpCount` 为 0），编码段的十个字段全写 0，连 `VidLastStatus` 里的上一次读数也不给；上电链完成过、此后已下电时照实给累计计数。换算与饱和是共享头的内联函数 `RkgpuVidStateEncFill`（`driver/rk3588gpu_wddm.h` 第 16e.1 节），主机单测按同一份实现。

写出几字节、报哪个版本由共享头的内联函数 `RkgpuVidStateOutBytes`（`driver/rk3588gpu_wddm.h` 第 16e.2 节）按出参容量定：容量不小于 1400 字节时写 1400 字节、版本 10；容量在 1352 到 1399 字节之间时只写 1352 字节的前缀、版本 9；在 1240 到 1351 字节之间时只写 1240 字节的前缀、版本 8；在 1048 到 1239 字节之间时只写 1048 字节的前缀、版本 7；在 392 到 1047 字节之间时只写 392 字节的前缀、版本 6；在 264 到 391 之间写 264 字节、版本 5；在 168 到 263 之间写 168 字节、版本 4；在 144 到 167 之间只写 144 字节、版本 3，不写到调用方缓冲之外。出参容量小于 144 字节时信封级返回 `STATUS_INVALID_PARAMETER`，一个字段都不写，驱动写一行 `W`（同一个原因只写第一次）。只按版本 1 或版本 2 的长度发请求的调用方同样被拒绝：分发层按码表的最小出参（144 字节，版本 3 的长度）核。

虚拟机进程的调用方只收到头五项（偏移 0～19 的 `Size`、`Version`、`Nodes`、`VideoEnable`、`Running`）：驱动填完全部字段之后按分发层写进 `RKG_REQ.CallerIsVm` 的来宾位调共享头的内联函数 `RkgpuVidStateGuestScrub`（`driver/rk3588gpu_wddm.h` 第 16e.3 节），从偏移 20 清到本次写出的字节数，不清到那之外。`LegNode` 与各段计数一起清 0：来宾的 kmod 按它判断有没有 VDPU121 的快照，只清计数而留着它会让来宾每一帧都判成待补提。理由、代价与来宾策略见[来宾的 Escape 策略 › 来宾只收到头五项](../../../virtualization/kmd-pv/escape-policy/README.md#来宾只收到头五项)。第一次遇到虚拟机进程的调用写一行 `I`，见下面的日志行表。

码不在表里时 DDI 回 `STATUS_INVALID_DEVICE_REQUEST`（见上面的信封级失败）。`gpudiag` 遇到这个返回打一行 `not reported`，不把 `state` 判失败。

## 0xE09 DISP_CTM

按预设造一份 3×4 色彩变换矩阵，经类型 4 的按目标入口装进 VOP2 的 3D 查找表，并读回控制寄存器。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，属性与 0x814、0xE04 同一套）。入参 8 字节 `rkgpu_esc_disp_ctm_in`，出参 40 字节 `rkgpu_esc_disp_ctm_out`。分发点是 `driver/escape.c` 的 `RkgEscDispCtm`。

- 开关 `ColorTransform` 不为 1：信封 `status` = `STATUS_NOT_SUPPORTED`，写一行 `W`（开关值、目标号、预设号），不出参。同一原因只写第一次，之后只计数。
- 目标号不是 0、1 或预设号不是 0～3：信封 `status` = `STATUS_INVALID_PARAMETER`，写一行 `W`，不出参。同一原因只写第一次，之后只计数。
- 其余一律信封 `status` = `STATUS_SUCCESS`：装表已执行，成败在出参 `status` 与 `ctm_result` 里。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `target` | 目标号：0 = 第一个口（VP2），1 = 第二个口（VP1） |
| 4 | `preset` | 预设号：0 = 恒等并关表，1 = 通道轮换（R←G、G←B、B←R），2 = 全通道 × 0.5，3 = 通道轮换 + 1D 表每通道 x、x²、x³（先后次序的判据，见[色彩变换矩阵的设计](../../../display/hdr/color-transform/design.md)） |

出参：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `size` | `sizeof(rkgpu_esc_disp_ctm_out)`，40 |
| 4 | `target` | 入参目标号 |
| 8 | `preset` | 入参预设号 |
| 12 | `port` | 实际处理的端口号（等于 `target`） |
| 16 | `vp` | 端口对应的 VP：第一个口 2，第二个口 1 |
| 20 | `status` | 类型 4 按目标入口的 `NTSTATUS` |
| 24 | `ctm_result` | 3D 表执行层最后一次结果码（`RKG_DISP_CTM_*`） |
| 28 | `ctrl` | 3D 表控制寄存器的读回值 |
| 32 | `table_on` | 1 = `cubic_lut_en` 位为 1 |
| 36 | `readback` | 1 = 表状态与预设相符（预设 0 关，1、2、3 开） |

四个预设的矩阵与板上期望主色见 [色彩变换矩阵的设计](../../../display/hdr/color-transform/design.md) 的“诊断 Escape”一节。工具入口是 `kmtprobe ctm <目标> <预设>`，输出一行 `CTM target=... preset=... status=... port=... vp=... ctm=0x... ctrl=0x... table_on=... readback=ok|mismatch`。内核日志的装表与关表行由 `driver/dispout_color.c` 与 `driver/dispout_ctm.c` 写出，前缀 `disp.color:` 与 `disp.ctm:`；本码自身的两类拒绝行由 `driver/escape.c` 的 `RkgEscDispCtm` 写出，前缀 `escape disp_ctm:`。

## 0xE0A VIDEO_ENC_RESULT

按用户序号取编码上下文（单元 3 的节点 `VEPU580`，或单元 6 的四个节点 `VEPU121-0`～`3`——两个编码单元同一入口）一个作业的结果。用户序号是用户态在提交时写在 `RKG_VID_SUB_ENC_PRIV.UserSeq` 的 64 位数（[提交私有数据的格式](../../../video/engine/submit-format/reference.md)）；系统给的提交栅栏号用户态无法取得，因此不作为查找的键。公开级（不要求 `hDevice`、不置 `HardwareAccess`），带来宾属性 `RKGPU_ESCF_GUEST`（编码库在虚拟机里同样要取结果），**必须带 `hContext`**；入参 16 字节 `rkgpu_esc_video_enc_result_in`（偏移 0 是 `uint64` 的 `seq`，偏移 8 是填 0 的 `reserved`）。出参按容量写：容量不小于 96 字节时写 96 字节、版本 3 的 `rkgpu_video_enc_result`；64～95 字节时只写版本 2 的 64 字节（`Size` 64、`Version` 2），按 64 字节取结果的调用方得到与版本 2 相同的字段与取值。只发 8 字节入参的调用方由分发层按入参长度拒绝（步骤 `args`）。分发点是 `driver/escape.c` 的 `RkgEscVideoEncResult`；结果由 DPC 在作业判定之后、上报之前写好（[作业结果的读回](../../../video/encode/kernel/reference.md)第 5、6 节，单元 6 的字段语义在第 6.3 节）。

不读写任何视频寄存器：只查该上下文的结果环。每个环 16 项、满了覆盖最旧的一项，随上下文销毁释放。多帧在途时，用户态在 16 帧之内按各自的序号取走结果；同一个序号用了两次时给最近完成的那一项。

定位链按这个次序判，遇到第一个不通过就停（判定是共享头的纯函数 `RkgpuVencResultEscWhy`，与主机单测同一份）：

| 次序 | 判据 | 失败时 |
|---|---|---|
| 1 | 带了 `hDevice` 时，它必须是分发层在这个适配器的设备表里认出的设备 | `STATUS_INVALID_PARAMETER`，原因 `hDevice is not a device of this adapter` |
| 2 | `hContext` 非 NULL、魔数对、属于这个适配器的设备（带了 `hDevice` 时还要与它同一台设备） | `STATUS_INVALID_PARAMETER`，原因 `no hContext, bad handle, or the context belongs to another device` |
| 3 | 它是视频上下文 | `STATUS_INVALID_PARAMETER`，原因 `not a video context` |
| 4 | 由它的节点序查节点表得到的单元号是 3 或 6（两个编码单元） | `STATUS_INVALID_PARAMETER`，原因 `not an encode (unit 3/6) context` |
| 5 | 入参用户序号不为 0（0 表示提交时不取结果） | `STATUS_INVALID_PARAMETER`，原因 `user sequence 0` |

定位链的五个原因各写一行 `W`（对象、句柄、用户序号、节点序、单元号与返回码），同一个原因只写第一次，之后只计数。只回调用者自己上下文里的项：句柄由 dxgkrnl 按进程换算，别的进程的上下文在这里无法获得。

环里没有这一项时信封 `status` = `STATUS_NOT_FOUND`，出参一个字节都不写（`args_size` 回 0），写一行 `W`：

```
escape video_enc_result (0xe0a): seq <用户序号> is not in the result ring of context <指针> (unit <单元号>, node <节点序>): the ring holds only the last 16 encoded jobs of that context -> 0xc0000225; the same reason is only counted after this
```

同一原因只写第一次。没找到有四种常见来由：作业没有结束（结果在判定之后才写）、作业在 16 个作业之前、序号不属于这个上下文、提交的私有数据不到 16408 字节（驱动读不到序号，这一项记为序号 0）。

出参（偏移 0～52 与 64～92 是 `uint32`，56 是 `uint64`）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | `sizeof(rkgpu_video_enc_result)`：版本 3 为 96，版本 2 的 64 字节路径为 64 |
| 4 | `Version` | 3（出参容量 64～95 字节时是 2） |
| 8 | `Fence` | 作业的提交栅栏号（系统给的，只为与日志对照） |
| 12 | `Verdict` | 1 完成、2 失败（错误位、码流溢出、复位中止）、3 超时（硬件看门狗、软件 2 秒）、4 页错误；与驱动的判定同一个数 |
| 16 | `Status` | `0x02C` 的原值 |
| 20 | `BsBytes` | `0x4000` 本次写出的码流字节数（不含软件写在开头的参数集） |
| 24 | `BsHigh` | `0x4004` 的原值（`[7:0]` 字节数高 8 位、`[31:16]` SSE 低 16 位） |
| 28 | `SseLow` | `0x4008` 的原值（SSE 高 32 位） |
| 32 | `QpSum` | `0x400C` 的原值（QP 和） |
| 36 | `EncState` | `0x4020` 的原值（编码状态） |
| 40 | `BsPtr` | `0x402C` 的原值（码流写指针，bit0 溢出、`[30:3]` 地址） |
| 44 | `BusStatus` | `0x4030` 的原值（总线状态） |
| 48 | `Slices` | `0x4034` 的原值（片数） |
| 52 | `ReadOk` | 1 = 上面的读数都读到了；0 = 没有读（当时编码没有上电或编码核窗口没有映射，九个状态读数与八个计数都是 0） |
| 56 | `UserSeq` | 提交时的用户序号 |
| 64 | `PnumP64` | `0x4100` 的原值（帧间 64×64 编码单元数，有效位 `[16:0]`） |
| 68 | `PnumP32` | `0x4104` 的原值（帧间 32×32，有效位 `[18:0]`） |
| 72 | `PnumP16` | `0x4108` 的原值（帧间 16×16，有效位 `[20:0]`） |
| 76 | `PnumP8` | `0x410C` 的原值（帧间 8×8，有效位 `[22:0]`） |
| 80 | `PnumI32` | `0x4110` 的原值（帧内 32×32，有效位 `[18:0]`） |
| 84 | `PnumI16` | `0x4114` 的原值（帧内 16×16，有效位 `[20:0]`） |
| 88 | `PnumI8` | `0x4118` 的原值（帧内 8×8，有效位 `[22:0]`） |
| 92 | `PnumI4` | `0x411C` 的原值（以 4×4 划分的 8×8，有效位 `[22:0]`） |

前 64 字节与版本 2 的版面逐字节相同，版本 3 只在 64 字节之后追加八个分块计数。读数的解释（码流长度、平均 QP、溢出判定、帧内与帧间块数的换算）由读它的库做，内核只原样记录；八个计数的掩码按各字段的有效位取。上表按单元 3（VEPU580）写；单元 6（VEPU121）的上下文回同一份出参，`Status`、`BsBytes`、`BsPtr`、`EncState`、恒为 0 的五个字段与恒为 0 的八个计数按单元 6 的寄存器解释，见[编码单元（内核）的接口](../../../video/encode/kernel/reference.md)第 6.3 节。

出参容量小于 64 字节时信封级返回 `STATUS_BUFFER_TOO_SMALL`，一个字段都不写（最小出参是版本 2 的 64 字节）；原因行是分发层的公共拒绝行（步骤 `args`，写 `args_size`、码表入参、缓冲体与出参下限），同一个（步骤，码）只写第一次。

## 0xE0B VIDEO_DEC_RESULT

按用户序号查询解码上下文（单元 1 `VDPU381`、单元 2 `VDPU981`、单元 4 `VDPU121`、单元 5 `RKJPEGD`）一个作业的结果。用户序号由用户态在 3096 字节提交私有数据 `RKG_VID_SUB_DEC_PRIV.UserSeq` 中传入（[视频提交格式的接口](../../../video/engine/submit-format/reference.md)）。公开级（不要求 `hDevice`、不置 `HardwareAccess`），具有来宾属性 `RKGPU_ESCF_GUEST`，必须传入 `hContext`；入参 16 字节 `rkgpu_esc_video_dec_result_in`（与 `0xE0A` 同形：偏移 0 为 `uint64` 的 `seq`，偏移 8 为 `reserved`），出参 56 字节 `rkgpu_video_dec_result`。分发点为 `driver/escape.c` 的 `RkgEscVideoDecResult`，与 `0xE0A` 共用定位辅助函数 `RkgEscVideoResLocate` 与结果环仓库。

本码不读写任何视频寄存器，仅查询所属解码上下文的 16 项结果环。定位链次序与 `0xE0A` 相同（共享头纯函数 `RkgpuVdecResultEscWhy`），第 4 步核对上下文所属单元为解码单元（单元 1、2、4、5），RGA3（单元 7）、IEP2（单元 8）及编码单元（单元 3、6）均按单元不符返回 `STATUS_INVALID_PARAMETER`。

环中未找到对应序号时，信封 `status` 返回 `STATUS_NOT_FOUND`（`Out->Found` 为 0），首次出现时输出一行 `W` 日志，此后仅计数。出参容量小于 56 字节时信封级返回 `STATUS_BUFFER_TOO_SMALL`。

出参（偏移 0～28 与 40～52 为 `uint32`，偏移 32 为 `uint64`）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | `sizeof(rkgpu_video_dec_result)`，56 |
| 4 | `Version` | 2（`RKGPU_VIDEO_DEC_RESULT_VERSION`） |
| 8 | `Found` | 1 = 在本上下文的结果环中找到该序号；0 = 未找到 |
| 12 | `Fence` | 作业的提交栅栏号 |
| 16 | `Verdict` | 1 完成、2 失败、3 超时、4 页错误（与 `RKG_VID_JOB_*` 同值） |
| 20 | `Status` | 判定所用的单元状态读数（VDPU381 `0x380`、VDPU981 `swreg1`、VDPU121 `0x4DC`、rkjpegd `0x004`） |
| 24 | `MmuStatus` | 判定所用的 IOMMU 状态读数（RK IOMMU `INT_STATUS`、VDPU981 VSI `0x384`） |
| 28 | `ReadOk` | 1 = `Status` 与 `MmuStatus` 来自硬件中断判定；0 = 无硬件读数（软件 2 秒超时、复位中止或未执行） |
| 32 | `UserSeq` | 提交时的用户序号 |
| 40 | `ErrRead` | 1 = `StreamErr` 与 `ErrMbs` 来自解码核的出错状态字（只有 VDPU381，判定为完成、失败或超时且有硬件读数时）；0 = 没有这组读数，两个字段为 0 |
| 44 | `StreamErr` | 解码核报告的码流错误（`RKGPU_VDEC_SERR_*`）：`0x01` 整帧出错（reg225 bit0）、`0x02` 码流解析检测到错误（reg225 bit1）、`0x04` 码流解析出错状态非 0（reg226）、`0x08` colmv 参考出错（reg227）、`0x10` 缓冲空（`0x380` bit6）、`0x20` 出错宏块数非 0（reg231） |
| 48 | `ErrMbs` | 解码核报告的这一帧出错宏块数（reg231，`0x39C`） |
| 52 | `Reserved` | 0 |

## 0xE0C VIDEO_IEP_RESULT

按用户序号查询 IEP2 上下文（单元 8）一个作业的检测结果。用户序号由用户态在 16408 字节提交私有数据 `RKG_VID_SUB_ENC_PRIV.UserSeq` 中传入（与编码共用一份，偏移 16400；[视频提交格式的接口](../../../video/engine/submit-format/reference.md)）。公开级（不要求 `hDevice`、不置 `HardwareAccess`），具有来宾属性 `RKGPU_ESCF_GUEST`，必须传入 `hContext`；入参 16 字节，复用 `rkgpu_esc_video_enc_result_in`（偏移 0 为 `uint64` 的 `seq`，偏移 8 为 `reserved`），出参 264 字节 `rkgpu_video_iep_result`。分发点为 `driver/escape.c` 的 `RkgEscVideoIepResult`，与 `0xE0A`、`0xE0B` 共用定位辅助函数 `RkgEscVideoResLocate` 与结果环仓库。

本码不读写任何视频寄存器，仅查询所属 IEP2 上下文的 16 项结果环；寄存器是判定之后由 `driver/video_iep2_hw.c` 的 `RkgVidIepResultSnap` 读回的（[作业的接口](../../../video/engine/jobs/reference.md)）。定位链次序与 `0xE0A` 相同（共享头纯函数 `RkgpuViepResultEscWhy`），第 4 步核对上下文所属单元为 IEP2（单元 8），其余单元（1～7、编码单元 3、6）均按单元不符返回 `STATUS_INVALID_PARAMETER`；`seq` 为 0 时按用户序号不符拒绝。

环中未找到对应序号时，信封 `status` 返回 `STATUS_NOT_FOUND`，首次出现时输出一行 `W` 日志，此后仅计数。出参容量小于 264 字节时信封级返回 `STATUS_BUFFER_TOO_SMALL`。

出参（偏移 0～20 与三个数组为 `uint32`，偏移 24 为 `uint64`）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | `sizeof(rkgpu_video_iep_result)`，264 |
| 4 | `Version` | 1（`RKGPU_VIDEO_IEP_RESULT_VERSION`） |
| 8 | `Fence` | 作业的提交栅栏号 |
| 12 | `Verdict` | 1 完成、2 失败、3 超时、4 页错误（与 `RKG_VID_JOB_*` 同值） |
| 16 | `Status` | ISR 认领中断时存下的 `INT_STS`（`0x028`）原值；`ReadOk` 为 0 时是 0 |
| 20 | `ReadOk` | 1 = 三个数组都读到了；0 = 一笔寄存器都没有读（IEP2 没有上电、窗口没有映射，或作业没有执行） |
| 24 | `UserSeq` | 提交时的用户序号 |
| 32 | `Dect[14]` | `0x400`～`0x434` 的原值；`Dect[10]` 是 `0x428` 的 OSD 区数 |
| 88 | `Osd[16]` | 区 i 的 `0x440 + 8i`（`Osd[2i]`）与 `0x444 + 8i`（`Osd[2i+1]`）原值；区数 0、8、9 时读到 0、16、16 个字，`i` 不小于 `min(区数, 8)` 的项为 0 |
| 152 | `MvHist[28]` | `0x480`～`0x4EC` 的原值（每个字两个 16 位箱：低半偶数箱、高半奇数箱） |

## 0xE0D DISP_RESET

做一次显示引擎复位：停两个口与目标 2 的输出、按停机交回的次序停 VOP2 的 IOMMU、复位 VOP2 的 AXI 主口、按接管的次序重新接上 IOMMU、按软件状态重新点亮。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，与 0x814 同一套）、入参无、出参 160 字节 `rkgpu_esc_disp_reset_out`；分发点是 `driver/escape.c` 的 `RkgEscDispReset`，执行体是 `driver/dispout_resume.c` 的 `RkgDispEngineReset`（与 3.2 档的 `DxgkDdiResetDisplayEngine` 同一个本体）。判定、步骤与写入归[显示引擎复位](../../../display/topology/display-reset/design.md)（`DSP-TOP-RST`）。

- 只在服务键 `Parameters` 下 `PowerCycleTest` 为 1 时受理，缺省 0 拒绝；原因写开关取值与受理条件，之后只计数。
- 判定拒绝的四种原因与 F1 的分支见[显示引擎复位的设计](../../../display/topology/display-reset/design.md#DSP-TOP-RST-PLAN%20判定与步骤)：没有显示上下文、蓝屏之后、超时恢复中、另一次复位中拒绝；显示组件在 F1 时不访问硬件，只清多平面待生效并回完成。
- 出参：`Result`（`Status`、`Step`、`ElapsedUs`）、`Version`、`Code`、`Seq`、`StepsRun`、`FailedStep`、`LitBefore`、`LitAfter`、`RegChangedMask`、`RegBefore[5]`、`RegAfter[5]`、`StepUs[9]`。`Result.Step` 取 0 完成、1 拒绝、2 某步失败；`Code` 是判定结论码，开关拒绝时为 `0xFFFFFFFF`。字段与常量见[显示引擎复位的参考](../../../display/topology/display-reset/reference.md#Escape%200xE0D)。
- 信封 `status` 恒为成功；复位的成败在 `Result` 与 `Code` 里。出参容量小于 160 时按通用规则返回 `STATUS_INVALID_PARAMETER`。
- 画面：两个口黑约 1～3 s 再回桌面，整段只切换一次；不循环、没有参数、不做颜色交替。
- 工具：`tools/gpudiag.ps1 disp-reset`。

## 0xE0E DISP_PORTS

只读：每个显示口最近一次的结论与硬件翻转队列的合计。公开级、入参无、出参 304 字节 `rkgpu_disp_ports_out`（共享头 §16g）；分发点是 `driver/escape.c` 的 `RkgEscDispPorts`，填充是 `driver/dispout_vidpn.c` 的 `RkgDispPortsStateFill`。结论行的格式、写点与判定见[热插拔的参考](../../../display/monitors/hotplug/reference.md#结论行)，合计的口径见[硬件翻转队列的参考](../../../display/scanout/hw-flip-queue/reference.md#计数器)。

- 字段全部取自驱动的记录与计数，不读寄存器，因此设备在任何电源状态下都能查询；没有显示上下文时只回块头（两个口的 `AgeMs` 为 `0xFFFFFFFF`、合计为 0）。
- 每口的记录带一个序号：写侧持 `Disp->Lock` 把序号递增到奇数、整份写下结论、再递增到偶数；读侧在同一把锁下先读序号、整份拷贝、再读一次，两次相同才采用。因此读回的一行不会混两条结论的字段。
- 每口：`Flags`（bit0 有结论、bit1 就绪、bit2 扫描正常、bit3 连着显示器、bit4 有 EDID）、`ElapsedMs`（事件到结论的用时）、`AgeMs`（结论距查询时刻的毫秒数，`0xFFFFFFFF` = 还没有结论）、`PreferredW/H/Hz`、`CommittedW/H/Hz`、`Step`（0 没有、1 接上与读 EDID、2 提交与换模式、3 绑图层与扫描地址）、`Receiver[16]`、`Reason[64]`。
- 合计：`hwfq_queued`、`hwfq_shown`、`hwfq_late`、`hwfq_cancelled`、`hwfq_flushed`、`hwfq_os_late`（系统交来晚的笔数）、`hwfq_layers`（有任一计数非 0 的层数）。未声明硬件翻转队列或从没用过时为 0。
- 出参容量小于 304 时由分发层按 `RkgEscOutShortStatus`（`driver/escape.c`）返回 `STATUS_INVALID_PARAMETER`；只有 0xE0A、0xE0B、0xE0C 返回 `STATUS_BUFFER_TOO_SMALL`。
- 工具：`tools/gpudiag.ps1 ports`，每口一行，末尾一行 `hwfq`；判据读这两类行，不为读结论或合计重启设备。

## 0xE0F DISP_FLIP_REJECT

运行中设定拒绝注入开关 `FlipRejectOnce`：把值直接写进显示上下文，下一笔翻页立即按新值，不必重启 GPU 设备，也不等热插拔线程每 1 s 的注册表重读。管理级（`RKGPU_ESCF_DIAG0`，与 0x800 同一套；不置 Level 2，因为只写内存标志、不读寄存器）、入参 8 字节 `rkgpu_esc_disp_flip_reject_in`、出参 16 字节 `rkgpu_esc_disp_flip_reject_out`（共享头 §16h）；分发点是 `driver/escape.c` 的 `RkgEscDispFlipReject`，写入是 `driver/dispout_core.c` 的 `RkgDispFlipRejectOnceSet`。开关的含义与三支注入的行为见[注册表参数的参考](../registry/reference.md)的 `FlipRejectOnce` 一行。

- 入参 `Value` 与注册表相同：0 = 关掉注入；1（或其它不是 2、3 的非 0 值）= 下一笔翻转在入口按"段号不是 2"拒绝一次；2 = 下一笔每帧翻页在写点之前按"写点拒绝"一次；3 = 下一笔慢路径翻页在写点写入并读回之后按超时一次。只注入一次：命中一笔之后要再注入必须重新设定（同一个值再设一次也算重新设定）。
- 值与"已命中一次"的记录在显示上下文里是同一个 32 位字，本码整字换成新值，与翻页侧"命中一笔"的比较交换竞争时先写的一方作废、后写的一方生效：不会丢掉新设的值，也不会注入两次。
- 热插拔线程每 1 s 重读注册表作后备，只在注册表里的值变过时换掉上下文里的字，因此本码设的值不会被注册表里的旧值盖掉；管理员改了注册表仍然在下一次重读时生效。
- 入参 `Reserved` 非 0 时返回 `STATUS_INVALID_PARAMETER`，原因写出字段与取值；没有显示上下文时返回 `STATUS_DEVICE_NOT_READY`，原因写出对象（`Dev->Disp` 为 NULL）与取值。两种拒绝都只写第一次，之后只计数。
- 出参：`size`、`version`（1）、`applied`（驱动存下的值，只保留低 24 位；实际取值 0～3）、`done`（1 = 这个值已经被一笔翻页用掉）。出参容量小于 16 时按通用规则返回 `STATUS_INVALID_PARAMETER`。
- 工具：`tools/gpudiag.ps1 flipreject <值>`，打印存下的值与是否还没有被翻页用掉。

## 0xE10 DISP_WB

VOP2 写回通道的校准、取帧、读出与释放：把一个显示口混合后的画面写进 8 MiB 缓冲，交给用户态取帧工具判读。管理级 + Level 2（`RKGPU_ESCF_DIAG2`，与 0xE04、0xE09、0xE0D 同一套），另要 `Parameters\DiagPhysAccess` = 1（每一笔判定之前重读，读法与拒绝行同 0x811）；入参 16 字节 `rkgpu_esc_disp_wb_in`、出参 96 字节固定部分 `rkgpu_esc_disp_wb_out`（共享头 §16i），读出时其后接数据。分发点是 `driver/escape.c` 的 `RkgEscDispWb`，执行体与序列在 `driver/dispout_wb.c`。设计、寄存器位与厂商做法见[画面回读的设计](../../../display/scanout/writeback/design.md)与[它的寄存器事实](../../../display/scanout/writeback/platform.md)。

- 入参：`Op`（1 = 校准、2 = 取帧、3 = 读出、4 = 释放）、`Port`（显示口 0～1；0 是第一个口 VP2，1 是第二个口 VP1）、`Offset` 与 `Bytes`（读出用，按 4 字节对齐）。`Op` 不在 1～4 回 `BAD_OP`，`Port` 越出端口表回 `BAD_PORT`。
- 校准（`Op` 1）：同一次设备启动里已有结论时直接返回结论、不碰硬件；否则优先入参的口、其次另一个口，挑一个在出帧、有打开的图层且有效宽不超过 1920 的口，按厂商读法写 bit7 = 1、输出宽取源宽的一半。尾段 `[输出宽 × 输出高 × 4, 源宽 × 输出高 × 4)` 全是哨兵为厂商读法、全部被写为 TRM 读法、其余为"两种都不是"，结论存进显示上下文直到设备重启。1920×1080 的口校准一次核 1,036,800 个字（半宽帧 4,147,200 字节，整帧末尾 8,294,400 字节）。
- 取帧（`Op` 2）：前提依次核对适配器在 D0、显示上下文在、端口在出帧（`RkgDispVpScanning`）、该口至少一个图层打开（桌面窗口或任一叠加窗口的 `WIN_EN`）、`vop_mmu` 分页就绪、极性已定；任一项不成立按对应原因码拒绝。持 `Disp->Lock`：整段填哨兵 `0x5A5A5A5A`，再跑寄存器序列 `RkgDispCalcWbRun`（`driver/dispout_wb_calc.c`，执行层只接钩子）：读下 `LUT_PORT_SEL`、`VAR_FREQ_CTRL`、`AUTO_GATING_CTRL`（0x008）、系统中断 0 与该口 `INT_RAW` → `AUTO_GATING_CTRL` 清 bit31 `auto_gating_en` 与 bit11 `wb_aclk_gating_en`（`RkgDispCalcWbAutoGating`）→ 预装填（`RkgDispCalcWbArmWrites`，`Enable` = 0，次序照厂商 `vop2_wb_commit`）：`LUT_PORT_SEL`（只动 `[9:8]`）、`WB_YRGB_MST`（缓冲 IOVA）、`WB_CBR_MST`（缓冲 IOVA + 8,294,400，CbCr 停放处）、`WB_XSPD_FACTOR`、不带 bit0 的 `WB_CTRL0`、`VAR_FREQ_CTRL`（原值），最后是提交值 bit14 加本口提交位（`RkgDispCalcWbCommit` 的 `PORT`，VP2 是 0x4004C004），整表在中断同步里写 → 每个帧开始之后核对两个地址、因子与 `WB_CTRL0` 的 `[9:1]`（`RkgDispCalcWbLatched`），最多等两个；装不上就不写打开表、按 `NOT_LATCHED` 拒绝（备用写法 `PORT_SYS`，VP2 是 0x4044C044，不是厂商写法，只在 `Parameters\DiagWbCommitSys` 为 `REG_DWORD` 1 时才试）→ 用 `INTR_CLR0` 的写掩码只清写回三位、读基线 → 同一张表带 bit0 与 `VAR_FREQ_CTRL` bit3、用装上的那种提交值再写一遍 → 每个帧开始之后核对 `WB_CTRL0` 的生效 bit0，最多等两个，没生效按 `NOT_LATCHED` 关闭并拒绝 → 关闭写表（`RkgDispCalcWbOffWrites`：`WB_CTRL0` 清 bit0、`VAR_FREQ_CTRL` bit3 换回、只有 bit14 的 `0x4000C000`）→ 等帧开始直到 `WB_CTRL0` 的生效 bit0 读回 0，最多两个 → 写回关上才把 `LUT_PORT_SEL` 写回原值（关不上时留在写回所选的口：`vp_id` 立即生效，改走会让写回转去别的口），`VAR_FREQ_CTRL` 只换回 bit3、`AUTO_GATING_CTRL` 只换回两位 → 判定（`RkgDispCalcWbJudge`）：帧区全是哨兵按 `NO_WRITE` 拒绝、不记极性，其后依次是新置起位、校准读法与尾段 → 放锁。超时同样写关闭表，再用失败收尾的预算等它关上，`Step` 写明停在哪一步。
- 帧开始的来源是硬件的行计数 `dsp_vcnt`（`SYS_CTRL_STATUS<VP>` 的 `[28:16]`）：它由扫描产生，与中断使能无关（`dispout_irq.c` 的每口计数只在 `FS_FIELD` 使能时递增，`ControlInterrupt` 关掉垂直同步上报后就停）。看到计数回绕即一个帧开始；全部等待共享一个总预算 `RkgDispCalcWbBudget` = 2 × 最多等待次数 × (帧长 + 睡眠粒度)：最多等待次数缺省 6、开了 `DiagWbCommitSys` 是 8，帧长取 `PortPeriod100ns`（没有实测值时按 60 Hz 的 16.7 ms），睡眠粒度取 `KeQueryTimeIncrement`（1 ms 的睡眠按时钟中断取整，缺省 15.625 ms）。失败收尾的关闭另有两次等待的预算，超过按 `FS_TIMEOUT` 拒绝。不改中断服务例程。
- 读出（`Op` 3）：只拷缓冲、不碰硬件；没有成功的取帧回 `READ_NONE`，`Offset` 或 `Bytes` 越出 8 MiB 缓冲、非 4 对齐或为 0 回 `READ_RANGE`，超过信封余量（1 MiB 减信封头与固定部分）回 `READ_SIZE`。出参固定部分之后的字节数就是 `Bytes`。
- 释放（`Op` 4）：放 8 MiB 缓冲；没有显示上下文时也算成功。缓冲另在停机、设备移除与进休眠时释放，下一次校准或取帧重新取。
- 出参：`Version`（1）、`Status`（这一笔的 `NTSTATUS`）、`Reason`（原因码，0 = 成功）、`Port`、`Vp`、`SrcW`/`SrcH`、`OutW`/`OutH`、`Stride`、`Format`（0 = ARGB888）、`ScaleX`、`YThrow`、`Polarity`（0 厂商读法、1 TRM 读法、2 还没有结论）、`Seq`（成功取帧的序号）、`FsWaited`（这一次等到的帧开始次数）、`ElapsedUs`、`TailDirty`（期望字节数之后、CbCr 停放处之前不是哨兵的字节数；校准恒 0，尾段是测量区）、`RawBefore`/`RawAfter`（系统中断 0 的写回三位：bit5 是正常完成位，只记录；bit4、bit3 参与"新置起"的判定）、`VpRawBefore`/`VpRawAfter`（该口 `INT_RAW` 的 `POST_BUF_EMPTY` 位）、`Step`（失败时停在的步骤，复原不覆盖它）。信封 `status` 恒为成功，每一笔的成败在 `Status` 与 `Reason`；出参容量小于 96 时按通用规则返回 `STATUS_INVALID_PARAMETER`。
- 原因码与固定英文名在 `driver/dispout_wb.h` 与 `RkgDispCalcWbWhyName`：`BAD_ARG`、`BAD_PORT`、`POLARITY`、`CALIB_WIDE`、`SIZE`、`PORT_OFF`、`NO_LAYER`、`NOT_D0`、`MMU_NOT_READY`、`PHYS_ACCESS_OFF`、`FS_TIMEOUT`、`FIFO_FULL`、`TAIL_DIRTY`、`NO_CONTEXT`、`CALIB_BAD`、`BAD_OP`、`READ_RANGE`、`READ_NONE`、`READ_SIZE`、`ALLOC`、`NOT_LATCHED`、`NO_WRITE`。取帧期间写回 FIFO 满位或该口 `POST_BUF_EMPTY` 新置位时按 `FIFO_FULL` 拒绝（出图欠载即画面撕裂，任何一次都不允许）。
- 工具：本版没有 `gpudiag` 命令发它（码表一行供自检与 `C_ASSERT`）；用户态取帧工具按本节的入出参自己发（见[画面回读的测试](../../../display/scanout/writeback/testing.md)）。

## 0xE11 VIDEO_UNITS

只读：每个视频单元的上电结论与电源状态。公开级（不带 `hDevice`、不置 `Flags.HardwareAccess`）、入参无、出参 3744 字节 `rkgpu_video_units_out`（14 个视频单元，每份 264 字节，共享头 §16j）；分发点是 `driver/escape.c` 的 `RkgEscVideoUnits`。字段全部取自驱动的记录，不读寄存器，按需上电；字段逐项与取值来源归[视频单元平台 › 诊断 › reference.md](../../../video/platform/diagnostics/reference.md)。

- 出参容量小于 3744 时按通用规则返回 `STATUS_INVALID_PARAMETER`。
- 工具：`tools/gpudiag.ps1 video units`。

## 0xE12 BO_CPU_SYNC

用户在映射边界请内核按地址做一次缓存维护。渲染级（要带 `hDevice`，不置 `Flags.HardwareAccess`、不要求管理员）、入参出参都是 16 字节 `RKG_BO_CPU_SYNC`（共享头 rk3588gpu_uapi.h 的 7.2 节）、第 1 段风格；分发点是 `driver/escape.c` 的 `RkgEscBoCpuSync`，入参判定与取整在 `driver/escape_calc.h` 的 `RkgEscBoSyncPlan`（主机单测同一份）。

为什么要它：光圈段上按 `RKG_ALLOC_PRIV_F_CPU_CACHED` 建的分配报 `DXGK_ALLOCATIONINFOFLAGS.Cached`，后备存储因此是写回内存、`D3DKMTLock2` 给的 CPU 映射可缓存。这块内存与 GPU 不一致（`qai.c` 报 `CacheCoherentMemorySupported = 0`），CPU 写的脏行必须在 GPU 读之前写回内存。WDK 只写缓存分配在非一致段上由 VidMm“在适当的时候”清处理器缓存，没有写那些时机；光圈段的映射是常驻的，于是开发板上视频解码首帧就读到旧内容。`DXGK_SEGMENTFLAGS.CacheCoherent` 也不帮忙：本平台报 0，VidMm 从不置 `MapApertureSegment.Flags.CacheCoherent`，按 `DxgkDdiBuildPagingBuffer` 的 MAP_APERTURE_SEGMENT 一节也就从不要求驱动在映射时保证一致性。所以由用户态在映射边界请内核做，位置与 Linux 上 panthor 把 `DRM_IOCTL_PANTHOR_BO_SYNC` 交给内核同一处。

- 入参：`Va` 是这一段在调用者进程里的用户态地址（不要求页对齐），`Bytes` 是 1～4 MiB（`RKGPU_BO_CPU_SYNC_MAX_BYTES`，更长的一段由用户态分段发），`Op` 只有 0（clean）与 1（clean + invalidate）两种。
- 判定与取整：`RkgEscBoSyncPlan` 核三件事——`Op` 只能是 0 或 1、`Bytes` 在 1～4 MiB、`Va` 非 0 且 `Va + Bytes` 不越过调用者的用户态上限（`MmUserProbeAddress`）。取整到页：起点向下、长度向上。任一项不合就回 `STATUS_INVALID_PARAMETER`，处理函数写一行原因（同一个码只写第一次）。
- 做法：`IoAllocateMdl` + `MmProbeAndLockPages(UserMode, IoWriteAccess)`（try/except 兜住无效地址、只读页与换不进来的页）→ `MmGetSystemAddressForMdlSafe` → `KeInvalidateRangeAllCaches`（文档写明返回前每个处理器的这一段都已清完并置无效，正好是两个方向都要的那一步）→ `MmUnlockPages` + `IoFreeMdl`。按 VA 的维护不看内存类型、对同一物理位置的全部别名可见（Arm ARM D7.5.9.14、D8.18.1），所以经系统映射做与经用户的映射做效果相同。
- 为什么按写访问锁：Windows ARM64 的用户态不能执行 `DC CIVAC`，这条 Escape 是用户态唯一的按地址清缓存入口。按读锁时任何可读页都能清，包括各进程共享的映像页（DLL 的代码与只读数据），等于给开了本设备的进程一个跨进程的 Flush+Reload 原语；按写锁时只读页直接拒、写时复制页先复制成本进程的私有页，共享的物理页碰不到。PanVK 的 `Lock2` 映射恒为读写（`D3DKMT_LOCK2.Flags` 全 0），正常用法不受影响。仍不核这段地址属于哪个分配：本调用者可写的私有内存清一次缓存只影响它自己。
- 页锁定失败或系统映射分不到时回该状态（`STATUS_ACCESS_VIOLATION`、`STATUS_INSUFFICIENT_RESOURCES` 一类），第一次写一行全原因，之后只计数。
- 来宾不发：不带 `RKGPU_ESCF_GUEST`。载荷是调用者进程的用户态地址，只有宿主进程的地址能在本机内核里核对；0xC40 `VERSION` 同样不带这一位，来宾读不到 `RKGPU_CAP_BO_WB_MMAP` 与 `RKGPU_CAP_BO_CPU_SYNC`，因此来宾的用户态也不会报可缓存映射（两份结论一致）。
- 成功时前 8 次写一行 `I`（地址、字节数、操作码、页数），之后降 `D`；不进引擎、不碰 GPU 寄存器，IRQL 是 Escape 的 PASSIVE。
- 用户态：mesa 的 WDDM 后端在 `wddm_flush_bo_map_syncs` 里按排队的 BO 同步逐段发（`RKG_BO_CPU_SYNC` 的操作码按 flush / flush+invalidate 选），前提是内核把 `RKGPU_CAP_BO_WB_MMAP` 与 `RKGPU_CAP_BO_CPU_SYNC` 两位都报出。

## 哪个工具用哪个码

`gpudiag` 有两条通道：WDDM 驱动下发 Escape，第 0、1 段 KMDF 包下发 IOCTL，码值相同。下表按 Escape 通道写。

| 码 | `tools/gpudiag.ps1` | `tools/kmtprobe.c` | `tools/kmtsmoke.c` |
|---|---|---|---|
| 0x800 | `state`，以及每条命令开头核对 ABI 与硬件状态；调用方不是 elevated 管理员时这一笔被拒，除 `state`、`powercycle`、`bringup` 外的命令打一行 `note: get_state: …`、跳过开头的核对与结尾的驱动日志增量，照常发本命令的码 | 无 | 无 |
| 0x801 | `log`，以及每条命令结束时打印新增日志 | 无 | 无 |
| 0x802 | `read`、`regs` | 无 | 无 |
| 0x803 | `write` | 无 | 无 |
| 0x808 | `irqtest` | `irqtest` | 无 |
| 0x80D | `ping` | 无 | 无 |
| 0x80E | `as0` | 无 | 无 |
| 0x80F | `mcu` | 无 | 无 |
| 0x810 | `acpi` | 无 | 无 |
| 0x811 | `pmu`、`rphys`（别名 `peek`） | 无 | 无 |
| 0x812 | `wphys`（别名 `poke`） | 无 | 无 |
| 0x813 | 无（`kmtsmoke -powercycle` 调它） | 无 | `-powercycle` |
| 0x814 | 无（`kmtprobe dispresume` 或 `kmtprobe -dispresume` 调它） | `dispresume` | 无 |
| 0x815 | 只放在码表里供自检与生成 `C_ASSERT`，没有发送它的命令 | `hwcnt` | 无 |
| 0x816 | 只放在码表里供自检与生成 `C_ASSERT`，没有发送它的命令 | `bstor` | 无 |
| 0x817 | 只放在码表里供自检与生成 `C_ASSERT`，没有发送它的命令 | 无 | 无 |
| 0x804～0x807、0x809～0x80C | `power`、`reset`、`l2`、`fw`；WDDM 驱动下这些命令返回退役码 | 无 | 无 |
| 0xE00 | `loopback` | `loopback <size>` | 无 |
| 0xE01 | `counters`、`escctx` | `counters`、`escctx`，以及 `irqtest`、`alloc`、`heap` 的前后快照 | 多处取前后快照判回归 |
| 0xE02 | 只放在码表里供自检与生成 `C_ASSERT`，没有发送它的命令 | `walk`、`heap` | 无 |
| 0xE03 | `disp` | `kmtprobe scanseg` 光圈段探针 | 无 |
| 0xE04 | `link` | 无 | 无 |
| 0xE05 | `hdcp` | 无 | 无 |
| 0xE06 | 无 | `clock` | 无 |
| 0xE07 | `video probe` | 无 | 无 |
| 0xE08 | `state` 的 `video_jobs`、`video_jobs_av1`、`video_jobs_enc`、`video_jobs_inflight`、`video_mcore` 与 `video_rtpm` | 无 | 无 |
| 0xE09 | 无 | `ctm <目标> <预设>` | 无 |
| 0xE0A | 只放在码表里供自检与生成 `C_ASSERT`，没有发送它的命令 | 无 | 无 |
| 0xE0B | 仅置于码表中供自检与生成 `C_ASSERT`，无发送命令 | 无 | 无 |
| 0xE0C | 仅置于码表中供自检与生成 `C_ASSERT`，无发送命令 | 无 | 无 |
| 0xE0D | `disp-reset` | 无 | 无 |
| 0xE0E | `ports` | 无 | 无 |
| 0xE0F | `flipreject` | 无 | 无 |
| 0xE10 | 只放在码表里供自检与生成 `C_ASSERT`，没有发送它的命令（用户态取帧工具自己发） | 无 | 无 |
| 0xE11 | `video units` | 无 | 无 |

## 日志行

格式见 [内核日志](../kernel-log/reference.md)：`[秒.微秒] 级别 文本`。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `escape: unknown code 0x<码>` | D | 码不在表里 |
| `escape <码名> (0x<码>) refused at admin rights: device <指针> was not created by an elevated administrator; …` | W | 管理级码的设备不是管理员建的（虚拟机进程的设备也是这一位为 0） |
| `escape <码名> (0x<码>) refused at admin rights (calling thread): device <指针> was created by an elevated administrator, but the calling thread's effective token (an impersonation token when one is set) is not an elevated administrator; …` | W | 管理级码的现场复核没过：设备是管理员建的，而调用线程的有效令牌不是 elevated 管理员 |
| `escape <码名> (0x<码>) refused at admin rights (VM process): device <指针> was created by an elevated administrator, but the caller is a VM process (VM processes get no admin rights); …` | W | 管理员设备上的虚拟机进程调用（虚拟机进程建的设备在这一位就是 0，走上一行） |
| `escape READ_PHYS (0x811) refused at diag phys access: Parameters\DiagPhysAccess 0x<取值> (want REG_DWORD 1, read again for this escape); …` | W | 0x811 的开关不是 `REG_DWORD` 1：这一行写出这一次读到的取值，另两种状态写成 `Parameters\DiagPhysAccess is not a REG_DWORD (want 1, read again for this escape)` 与 `Parameters\DiagPhysAccess is absent (want REG_DWORD 1, read again for this escape)`；0x812 同形 |
| `escape <码名> -> 0x<状态>` | D | 信封 `status` 非成功，退役码不记 |
| `op <名> begin (in[0] 0x<值>, HwState <状态>)` | I | 操作类开始，此时已持 `CtlLock` |
| `op <名> -> status 0x<状态> step <步码> (<微秒> us), HwState <状态>` | I 或 E | 操作类结束并落盘 |
| `stage 0 operation refused: render engine is running (ENGINE_CTL STOP first)` | W | 操作类被引擎闸门拦 |
| `stage 0 write_reg refused: ...`、`stage 0 write_phys refused: ...` | W | 两个写码被引擎闸门拦 |
| `write_reg <偏移> <- <值> (before <值> after <值>[, no read])` | I | 每次写 MMIO |
| `write_phys <物理地址> <- <值> (before <值>)`、`write_phys <物理地址> after <值>` | I | 写常开窗口，分两行，中间已落盘 |
| `read_phys <物理地址> (<字数> words) refused: display context ...` | W | 0x811 落在 VOP2 只读窗口但没有可用映射；同一原因只写第一次 |
| `escape READ_PHYS (0x811) refused at handler: phys <物理地址> (<字数> words): port <端口> controller <基址> offset <偏移>: <原因> (...)` | W | 0x811 落在 HDMI 只读窗口而被拒：正文依次写物理地址、字数、端口、控制器基址、偏移、原因名（`port not lit`、`display powered off`、`cannot map the controller window`、`controller clocks off`、`offset not in the 14-word table`、`the request crosses the permitted segment` 等）；时钟守卫那一路另写 `cmu_status 0x<值>` 与 `clocks off 0x<值>`，其它路写显示上下文、`PortPowerOff` 与 `Port0AppliedValid`。同一码同一格只写第一次，之后只计数 |
| `start device: diag phys access <on\|off> (Parameters\DiagPhysAccess <is absent\|is not a REG_DWORD\|is 0x<取值>, want REG_DWORD 1\|is REG_DWORD 1>; 1 = accept escapes 0x811 and 0x812, any other state refuses both; initial value, 0x811 and 0x812 read the switch again for each escape)` | I | 启动设备时读一次开关的结果（初始值）；此后每一笔 0x811、0x812 都在判定之前重读 |
| `escape diag phys access: <旧状态> -> <新状态> (0x<旧取值> -> 0x<新取值>); 0x811 and 0x812 read the switch again for each escape, no GPU device restart needed` | I | 运行时重读到的开关状态或取值变了（只写变化的那一次） |
| `irqtest <路>: mask <旧> -> <新>, trigger bit <位> (isr_count <次>, engine <running\|off>)` | I | 触发前 |
| `irqtest <路>: no ISR within <毫秒> ms, rawstat <值>` | E | 超时没等到 ISR |
| `irqtest <路>: fired=<0\|1> latency=<微秒> us rawstat_after=<值> isr_count=<次>` | I 或 E | 结果摘要 |
| `ping: req <值> -> <值>, ack <值>, <acked\|TIMEOUT> after <微秒> us (by <irq\|poll>)` | I 或 E | PING 结果 |
| `acpi <名> begin (<个数> args, arg0 0x<值>)` | I | ACPI 评估开始并落盘 |
| `acpi <名> -> status 0x<状态> type <类型> count <个数> value0 0x<值> (<毫秒> ms)` | I 或 E | ACPI 评估结果 |
| `acpi <名>: no dxgkrnl interface yet (before StartDevice)` | E | 未获得 ACPI 回调 |
| `escape pt_walk: device <指针> va <地址> root <物理地址>[ (observed)] levels <级数> flags <位> ...` | D | 每次 0xE02 |
| `escape pt_walk: device <指针> kmd process <指针>: query failed 0x<状态>` | D | 0xE02 取进程事实失败 |
| `escape HWC_SAMPLE refused: <对象、字段与取值>; … later refusals are counted` | W | 0x815 被拒，五种原因见 0x815 一节；同一个原因只写第一次 |
| `escape BSTOR_PEEK: label 0x<值> not found (owner <指针>), found=0` | I | 0x816 按 `Label` 没找到分配；`Found` 回 0、信封成功 |
| `escape BSTOR_PEEK: label 0x<值> owner <指针> acquire -> 0x<状态>, reported found=0` | W | 匹配到的分配已销毁或取引用失败（回 `found=0`，便于与"没这个 Label"分开） |
| `escape BSTOR_PEEK: label 0x<值> owner <指针> found, size 0x<值> offset 0x<值> flags 0x<值>` | I | 0x816 读到并写出了 16 字节 |
| `escape BSTOR_PEEK (0x816) refused at …: rkgpu_esc_bstor_in.Flags <值> …` / `Offset <值> + 16 exceeds allocation size <值> …` | W | 0x816 的参数拒绝；同一个码在同一步只写第一次 |
| `escape BSTOR_PEEK (0x816) refused at …: backing store view <地址> (label 0x<值> owner <指针> size 0x<值> offset 0x<值>): <read via MmCopyMemory\|write (check read via MmCopyMemory, then MmProbeAndLockPages)> -> 0x<状态>, <n>/16 bytes: unmapped (offered and discarded), unreadable or not lockable; <nothing written\|the 16 bytes were written before the read failed>` | W | 0x816 的视图读不到或锁不住页（系统已解除视图、页不可读、页锁不住）；写已完成而随后的读失败时末段写 `the 16 bytes were written before the read failed`；同一个码在同一步只写第一次 |
| `escape CPUEV_FIRE (0x817) refused at …: hDevice <指针> …` / `rkgpu_esc_cpuev_fire_in.Kind <值> …` / `.Reserved <值> …` | W | 0x817 的参数拒绝（没有 `hDevice`、种类不是 `DEBUG`、`Reserved` 非 0）；同一个码在同一步只写第一次 |
| `escape HWC_SAMPLE: GLB_REQ.PERFCNT_SAMPLE not acked within <毫秒> ms: …` | E | 0x815 的采样请求没有应答；只写第一次，之后只计数 |
| `hwc: sample: extract <位置>, insert <位置> -> <位置>, <个数> copied, <个数> dropped, ack after <微秒> us (by <irq\|poll>)` | D | 每次 0x815 取样成功 |
| `escape disp_link: no display context (Dev->Disp is NULL), reporting zeroed ports` | W | 0xE04 读到的 `Dev->Disp` 是 NULL，两口按 0 报；同一个原因只写第一次 |
| `escape DISP_HDCP (0xe05) refused at handler: port <端口号> is not 0 or 1; …` | W | 0xE05 的端口号不合法，返回 `STATUS_INVALID_PARAMETER`；端口号先于显示上下文判；同一个原因只写第一次 |
| `escape disp_hdcp: no display context (Dev->Disp is NULL), reporting result not-ready` | W | 0xE05 读到的 `Dev->Disp` 是 NULL，结果按 `not-ready` 报；同一个原因只写第一次 |
| `escape VIDEO_STATE (0xe08) from a VM process: the five head fields only (size <字节数>, version <版本>); <个数> bytes zeroed from offset 20; process <指针>, pid <进程号>` | I | 虚拟机进程读 0xE08：只写头五项，偏移 20 起清零（见 0xE08 一节）；第一次遇到时写一行，之后只计数 |
| `escape VIDEO_STATE (0xe08) from a VM process: the five head fields only (size <字节数>, version <版本>); nothing zeroed, the head fields are the whole output; process <指针>, pid <进程号>` | I | 同上，但出参不超过头五项（`Bytes` 不大于 20）时没有可清的字段，不清零也不写清零字节数；码表的最小出参是 144，分发层先拒绝容量更小的调用，这一行走不到 |
| `escape <码名> (0x<码>) refused at args/out size: hdr args_size <值> (code table in-size <值>), buffer body <值> (out minimum <值> …)` | W | 任何码的入参长度或出参容量与码表不符（0xE04、0xE05、0xE07、0xE08 的出参容量不够都是这一行）；同一个码在同一步只写第一次 |
| `escape <码名> (0x<码>) refused at handler: <对象、字段与取值>; device <指针>, pid <进程号>; …` | W | 处理函数内部的拒绝，四个原因格见 [design.md](design.md) 的"拒绝原因的记录"；同一个码同一格只写第一次 |
| `escape video_enc_result (0xe0a) refused: reason <原因>; context <指针> device <指针>, hContext <句柄>, seq <用户序号>, node <节点序>, unit <单元号> -> 0x<状态>` | W | 0xE0A 的定位链拒绝，五种原因与次序见 0xE0A 一节；同一个原因只写第一次 |
| `escape video_enc_result (0xe0a): seq <用户序号> is not in the result ring of context <指针> (unit 3, node <节点序>): the ring holds only the last 16 encoded jobs of that context -> 0xc0000225; the same reason is only counted after this` | W | 0xE0A 的用户序号不在环里（回 `STATUS_NOT_FOUND`）；同一个原因只写第一次 |
| `escape video_dec_result (0xe0b) refused: reason <原因>; context <指针> device <指针>, hContext <句柄>, seq <用户序号>, node <节点序>, unit <单元号> -> 0x<状态>` | W | 0xE0B 的定位链拒绝，五种原因与次序见 0xE0B 一节；同一原因仅首次输出 |
| `escape video_dec_result (0xe0b): seq <用户序号> is not in the result ring of context <指针> (unit <单元号>, node <节点序>): the ring holds only the last 16 decoded jobs with user sequences of that context -> 0xc0000225; the same reason is only counted after this` | W | 0xE0B 的用户序号不在环中（返回 `STATUS_NOT_FOUND`）；同一原因仅首次输出 |
| `escape video_iep_result (0xe0c) refused: reason <原因>; context <指针> device <指针>, hContext <句柄>, seq <用户序号>, node <节点序>, unit <单元号> -> 0x<状态>` | W | 0xE0C 的定位链拒绝，五种原因与次序见 0xE0C 一节；同一原因仅首次输出 |
| `escape video_iep_result (0xe0c): seq <用户序号> is not in the result ring of context <指针> (unit <单元号>, node <节点序>): the ring holds only the last 16 IEP2 jobs with user sequences of that context -> 0xc0000225; the same reason is only counted after this` | W | 0xE0C 的用户序号不在环中（返回 `STATUS_NOT_FOUND`）；同一原因仅首次输出 |
| `disp.wb: calibration port=<端口> vp=<VP> src=<宽>x<高> out=<宽>x<高> verdict=<vendor\|trm\|neither> tail_dirty=0 tail_words=<字数> tail_written=<字数> fs_waited=<次数> us=<微秒> raw=0x<前>/0x<后> vp_raw=0x<前>/0x<后> uv_guard_written=<字节数>` | I | 0xE10 的校准结论；`verdict` 是厂商读法、TRM 读法或两种都不是；`uv_guard_written` 是 CbCr 停放处被写的字节数 |
| `disp.wb: capture port=<端口> vp=<VP> src=<宽>x<高> out=<宽>x<高> scale_x=<0\|1> ythrow=<0\|1> polarity=<vendor\|trm\|unknown> fs_waited=<次数> us=<微秒> raw=0x<前>/0x<后> vp_raw=0x<前>/0x<后> tail_dirty=0 uv_guard_written=<字节数>` | I | 0xE10 取帧成功的一行（端口、几何、极性、等到的帧开始次数、用时、前后三位、尾段与 CbCr 停放处） |
| `disp.wb: port <端口> vp <VP>: the CbCr channel wrote <字节数> of the <字节数> bytes parked at iova 0x00fe9000 (WB_CBR_MST) during an ARGB888 <calibration\|capture>; ARGB888 should leave them untouched, the frame is judged as usual` | W | 写回关闭之后 CbCr 停放处不全是哨兵；每次出现都写 |
| `disp.wb: trace port=<端口> vp=<VP> <calibration\|capture> regs (WB_CTRL0/YRGB_MST/CBR_MST/LUT_PORT_SEL): start <c>/<y>/<u>/<l> prime … fs1 … arm … fs2 … off … fs3 …; AUTO_GATING_CTRL 0x<原值> -> 0x<清两位后读回> -> 0x<复原后读回> (before/held/restored)` | I / W | 每次校准与取帧（成败都写）在七个点回读的四个写回寄存器（十六进制）。七个点依次是：写寄存器之前、预装填写完、第一个帧开始、打开写完、第二个帧开始、关闭写完、第三个帧开始；没走到的点写 `-`。读回的是生效值（开发板：`WB_CTRL0` 读回 `0x68600000` 的 `wb_yrgb_id` 0xC 与 iova 0 写缺页的 `bus_id 0x0c` 相同），所以看得出预装填与打开各在哪个帧开始生效。行尾是 `AUTO_GATING_CTRL` 的三次读数，没走到写 `-`。级别同下一行 |
| `disp.wb: trace port=<端口> vp=<VP> <calibration\|capture> events (vcnt/wb_raw/vp_raw/grp0 faults): start <行>/<位>/<位>/+<次> … fs3 …; grp0 +<次> grp1 +<次>, grp0 last iova 0x<地址> <read\|write> STATUS 0x<值> bus_id 0x<主设备号>; tail_dirty=<字节数> uv_guard_written=<字节数> yrgb_head_written=<字节数> new_bits=0x<位> sequence=<原因名>` | I / W | 同七个点的 `dsp_vcnt`、写回三位（`INTR_RAW_STATUS0` 的 bit5、bit4、bit3）、`POST_BUF_EMPTY`，以及显示 IOMMU 组 0 页错误累计相对开头的增量：FIFO 满的位和缺页各在哪两个点之间出现，就是哪一段写的。后半是两组页错误的增量、组 0 最近一次页错误的 IOVA、方向、`STATUS` 原值与它的 bit10～bit6 `page_fault_bus_id`（写回的两个 AXI id 在 `WB_CTRL0` 里，复位值 YRGB 0xD、CbCr 0xE）。末尾三个字节数依次是尾段（校准时是被测量的那一段）、CbCr 停放处与缓冲开头一页被写的量；`yrgb_head_written` 为 0 说明 YRGB 没有写到 `WB_YRGB_MST` 指的地方。有缺页、新置起的位、停放处被写或序列失败时为 `W`，否则为 `I`。这两行在拒绝行之前写，FIFO 满或尾段被写而拒绝时也有 |
| `disp.wb: latch port=<端口> vp=<VP> <calibration\|capture> try <i>/<n> commit 0x<提交值>: CFG_DONE 0x<写前> before, 0x<写后> after the write (vcnt <行>); fs#1 vcnt <行> CFG_DONE 0x<值> reads <WB_CTRL0>/<XSPD_FACTOR>/<YRGB_MST>/<CBR_MST>; … wrote <四个写入值> (WB_CTRL0/XSPD_FACTOR/YRGB_MST/CBR_MST); <latched at fs#<k>\|not latched after frame starts: <k>>` | I / W | 预装填每种提交写法一行：写之前与写完立刻（中断同步里）的 `CFG_DONE`、每个帧开始之后的 `dsp_vcnt`、`CFG_DONE` 与四个写回寄存器的生效值。看提交位写上之后有没有自清、bit15 是否为 1、哪一种写法装上、是不是晚一帧才装上。全部一次通过（第一种写法与打开都在第一个帧开始生效、写回关上）时这几行为 `I`，否则为 `W` |
| `disp.wb: latch port=<端口> vp=<VP> <calibration\|capture> enable commit 0x<提交值>: CFG_DONE 0x<写前> before, 0x<写后> after the write (vcnt <行>); fs#1 vcnt <行> CFG_DONE 0x<值> reads <WB_CTRL0>/<XSPD_FACTOR>/<YRGB_MST>/<CBR_MST>; … wrote WB_CTRL0 <写入值>; <enabled at fs#<k>\|not enabled after frame starts: <k>>` | I / W | 写过打开表时一行：每个帧开始之后的四个写回寄存器的生效值，看 `WB_CTRL0` 的 bit0 在第几个帧开始生效 |
| `disp.wb: latch port=<端口> vp=<VP> <calibration\|capture> close: off table <written\|not needed (never enabled)>, <k> frame start(s) after it, writeback <off (WB_CTRL0 bit0 reads 0)\|still enabled (WB_CTRL0 bit0 reads 1)>, LUT_PORT_SEL <restored\|left at the writeback port (vp_id is not switched while it may run)>; <n> frame start(s) in all, result <固定英文原因名> at step <步号>` | I / W | 关闭与复原一行：写回仍开着时 `LUT_PORT_SEL` 不写回原值 |
| `disp.wb: latch port=<端口> vp=<VP> <calibration\|capture> context: AUTO_GATING_CTRL 0x<原值> -> 0x<清两位后>, POWER_CTRL 0x<值>, VAR_FREQ_CTRL 0x<原值>, LUT_PORT_SEL 0x<原值>, SYS_CTRL_STATUS<VP> 0x<值>, PMU SUBMEM_PWR_GATE_SFTCON2 0x<值> (vopwb_mem_dwn_sftena <0\|1>), STS 0x<值> (vopwb_mem_dwn_stat <0\|1>), PORT_SYS fallback <on (Parameters\DiagWbCommitSys is 1)\|off>` | I / W | 同一次取帧的上下文，级别同上几行。PMU 一段是写回存储器电源：`vopwb_mem_dwn_stat` 为 1 说明写回 FIFO 的存储器已断电；PMU 窗口没映射时写 `PMU not mapped`。末尾是备用写法的诊断开关 |
| `disp.wb: port <端口> step <步号> refused: <固定英文原因名>; <对象与取值> (later refusals of this reason are only counted)` | W | 0xE10 的拒绝；同一个原因只写第一次，之后只计数 |
