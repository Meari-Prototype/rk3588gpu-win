# 诊断类 Escape 的设计

本文件写信封校验、码表、权限、分发、加锁与有界等待，以及这些做法的理由。每个码的输入输出见 [reference.md](reference.md)。

## 概述

四个号段共用一层入口：`RkgDxgkEscape` 校验信封、查码表、核权限，然后把请求交给诊断段（0x800～0x817）、渲染段（0xC00～0xCC0）或 WDDM 段（0xE00～0xE11）各自的处理函数。码、属性、入参字节数与最小出参字节数只在共享头的 `RKGPU_ESC_TABLE` 里写一次，内核分发表与工具打包表都由这张 X 宏投影出来。

## KMD-DIAG-DESC-ENV 信封、权限与分发

### 信封与校验顺序

缓冲区前 32 字节是信封，之后是参数区。校验按固定顺序进行，先失败的一步决定返回值。

| 顺序 | 查什么 | 不通过时 |
|---|---|---|
| 1 | 适配器、`pEscape`、`pPrivateDriverData` 非空 | DDI 返回 `STATUS_INVALID_PARAMETER` |
| 2 | 已知 Escape（`Flags.DriverKnownEscape` = 1）：私有数据开头的类型为 2；其余已知类型 | 类型 2 交给 CPU 事件的收口，输入、判定与回码见 [CPU 事件 › 已知 Escape](../../uapi/cpu-event/reference.md)；其余类型由 `RkgEscSecureKnownEscape` 分类，本驱动一种都不实现，返回 `STATUS_NOT_SUPPORTED`（宿主与非安全虚拟机回 `FALSE`，照旧按第 3 步校验信封） |
| 3 | 长度 32 字节到 1 MiB，且为 8 的倍数 | DDI 返回 `STATUS_INVALID_PARAMETER` |
| 4 | 魔数 `RKGPU_ESC_MAGIC` | DDI 返回 `STATUS_INVALID_PARAMETER` |
| 5 | 信封 ABI 是 5 或 4（`RkgpuEscAbiVerdict`） | DDI 返回 `STATUS_REVISION_MISMATCH` |
| 6 | `total_size` 等于缓冲长度，入参 `status` 为 0 | DDI 返回 `STATUS_INVALID_PARAMETER` |
| 7 | 码在表里（`RkgEscFind`） | DDI 返回 `STATUS_INVALID_DEVICE_REQUEST` |
| 8 | 码不是退役码 | 信封 `status` = `STATUS_NOT_SUPPORTED`，DDI 返回成功 |
| 9 | 入参 `args_size` 等于码表值、参数区不越界、出参容量不小于码表最小值 | DDI 返回 `STATUS_INVALID_PARAMETER` |
| 10 | `0xE00` 的载荷长度不超过缓冲 | DDI 返回 `STATUS_INVALID_PARAMETER` |
| 11 | 权限见下节 | 信封 `status` = `STATUS_ACCESS_DENIED` 或 `STATUS_INVALID_PARAMETER`，DDI 返回成功 |
| 12 | 虚拟机进程只能发码表里带来宾属性 `RKGPU_ESCF_GUEST` 的码 | 信封 `status` = `STATUS_ACCESS_DENIED`，DDI 返回成功 |
| 13 | 需要引擎的码（`RkgEscNeedsEngine`：0x815、0xC00、0xC0A、0xC0B、0xC0C、0xC80、0xCC0）有引擎上下文 | 信封 `status` = `STATUS_INVALID_DEVICE_STATE`，DDI 返回成功 |
| 14 | 非 INPLACE 的码把入参拷进栈上的定长副本 `Req->In`，再分发到处理函数 | 处理函数的返回值进信封 `status` |

第 1～10 步失败时 DDI 直接返回错误，缓冲不保证回写。第 8、11～14 步失败时 DDI 返回 `STATUS_SUCCESS`，结果只写在信封 `status` 里。当信封或通道坏掉时，调用方获得 DDI 的错误码；当码执行失败时，DDI 仍然成功，调用方读信封 `status`。两种情形因此分得开。系统侧的这条规则见 [外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape)。

出参字节数：非 INPLACE 的码在成功时把实际写出的字节数写进出参 `args_size`，失败写 0；INPLACE 的码不改 `args_size`；分发前被拒的码也不改。

信封复用的后果（0xE06 由开发板实测查明）：`args_size` 被回写成出参字节数后，下一次调用若复用同一块缓冲而不重填，第 9 步的"入参 `args_size` 等于码表值"不再成立，被拒成 `STATUS_INVALID_PARAMETER`。出参还盖写入参（第 0 段风格），入参内容同样失效。因此工具侧复用缓冲时每次发送前必须重填信封 `args_size`、`status` 与入参（0xE06 由共享头 §19 的 `rkgpu_esc_gpu_clock_refill` 统一做）。

### 拒绝原因的记录

分发层与各处理函数的每个拒绝出口都经同一个函数 `RkgEscRefuse` 写原因。去重的键是（步骤，码表下标）：码表外的码与读不出码的信封拒绝共用一格。每一格第一次写一行 `W`，写出码与码名、步骤、设备、进程号以及该关口的字段与取值；之后只计数。

| 步骤 | 关口 |
|---|---|
| `buffer size` | 第 3 步：长度、对齐、上限 |
| `magic`、`abi`、`header total_size/status` | 第 4～6 步 |
| `code table` | 第 7 步：码表外的码 |
| `args/out size` | 第 9、10 步：`args_size`、出参容量、回环载荷 |
| `no hDevice`、`admin rights`、`admin rights (calling thread)`、`admin rights (VM process)`、`Level 2`、`no adapter synchronization`、`diag phys access` | 第 11 步的权限：设备位、设备的管理员位、调用线程的有效令牌、虚拟机进程、`Level 2`、适配器同步、0x811 与 0x812 的开关 |
| `no engine` | 第 13 步 |
| `handler`（四格） | 处理函数内部的拒绝，按原因分格：第 0 格是暂时做不了（2 秒内取不到 `CtlLock`、GPU 没由驱动上电、没有显示上下文），第 1 格是渲染引擎的状态不允许（不是 `READY`，或要求先停引擎），第 2 格是入参的字段越界或不合法，第 3 格是分发层最后补写的一行 |

- 处理函数内部的拒绝经 `RkgEscReqRefuse` 写：行里是该码的对象、字段与取值，以及合法的范围，例如 `Count 0 (1..1024), Offset 0x0`、`render engine state 2 (… needs 1 READY)`、`hContext … bad magic (magic … want …)`。它同时把请求标成"已写过原因"。
- 最后补写的一行 `handler returned 0x<状态> without a reason line`（第 3 格）只在处理函数返回失败、又没有经 `RkgEscReqRefuse` 写过原因时由分发层写出；它表示该出口还缺原因行。
- 只是出参容量不够、入参长度对的请求，DDI 的返回值由 escape.c 的属性函数 `RkgEscOutShortStatus` 按码给出：0xE0A 回 `STATUS_BUFFER_TOO_SMALL`，其余码回 `STATUS_INVALID_PARAMETER`。

- 一个非管理员进程循环发管理级码只写一行，不会刷满日志环；同一个码在不同关口被拒各写一次。物理地址读写开关关着时，0x811、0x812 各写一行，写出值名 `DiagPhysAccess`、读到的取值与这三种状态之一（没有这个值、类型不对、取值不是 1）。
- 虚拟机进程的两种拒绝（不带来宾属性的码、安全虚拟机不带 `DriverKnownEscape`）同样经 `RkgEscRefuse` 写，步骤是 `VM guest` 与 `secure VM`。

### 两种参数风格

| 风格 | 码 | 布局 |
|---|---|---|
| 第 0 段风格 | 0x800～0x817、0xE01～0xE09 | 入参从偏移 32 起，出参也从偏移 32 起，出参容量 = 缓冲长度 − 32。分发层先把入参拷进定长副本，处理函数只读副本、只向缓冲写出参 |
| 第 1 段风格（INPLACE） | 0xC00～0xCC0、0xE00 | 参数结构入出同一块，`args_size` 等于结构大小；嵌套数据放在参数之后，结构里的偏移相对缓冲起点 |

第 0 段风格的两个助手：`GpuGetIn` 只取入参副本 `Req->In`，因为码表层已经核过 `args_size` 相等；`GpuGetOut` 核容量不小于要求。入参副本的上限 256 字节，码表里每个码的入参大小由编译期断言核对。

### 权限

| 级别 | 属性位 | 要求 | 不满足时 |
|---|---|---|---|
| 公开级 | 不带 `RKGPU_ESCF_ADMIN` 与 `RKGPU_ESCF_DEVICE` | 无 | 无。0xE00 与 0xE03 是公开级；0xE03 的扫描地址与追加块只给管理员，见下 |
| 渲染级 | `RKGPU_ESCF_DEVICE` | 带 `hDevice`，且它是本适配器的设备 | `STATUS_ACCESS_DENIED`。0xE01 是渲染级 |
| 管理级 | `RKGPU_ESCF_ADMIN` | 带 `hDevice`；该设备由 elevated 管理员进程创建；调用线程的有效令牌是 elevated 管理员；调用方不是虚拟机进程；0x811 与 0x812 另要开关 `DiagPhysAccess` 为 `REG_DWORD` 1 | `STATUS_ACCESS_DENIED`，每个码在每一步骤第一次记一行警告 |
| Level 2 | `RKGPU_ESCF_LEVEL2` | `Flags.HardwareAccess = 1`，且 `Flags.NoAdapterSynchronization = 0` | `STATUS_INVALID_PARAMETER` |

- 分发层用 `RkgDeviceLookup` 在本适配器的 `DevList` 里按句柄指针认一次设备，不解引用调用方给的句柄；认出的设备放进 `RKG_REQ.Device` 交给处理函数，处理函数不再另核句柄。
- 管理员位在 `CreateDevice` 时查一次调用进程的主令牌并缓存在设备上（`RKG_DEVICE.IsAdmin`），分发层读认出的设备上的这一位。
- 管理级码另在 Escape 现场复核一次：设备上的管理员位成立时，分发层取调用线程的有效令牌（有模拟时是模拟令牌，`SeQuerySubjectContextToken` 的语义），按与建设备时相同的判法（`SeTokenIsAdmin` 且 `TokenElevation`）判它是不是已提升的管理员；不是就以 `admin rights (calling thread)` 拒绝。管理员设备上的虚拟机进程调用另以 `admin rights (VM process)` 拒绝。判定与次序写在 `driver/escape_calc.h` 的 `RkgEscAdmit`（纯函数，主机单测同一份）：设备位 → 设备的管理员位 → 调用线程的有效令牌 → 虚拟机进程 → 物理地址读写开关。虚拟机进程的设备管理员位恒为 0，所以它的拒绝原因仍是 `admin rights`，与加这一条之前相同。
- 0x811 `READ_PHYS` 与 0x812 `WRITE_PHYS` 是唯一加开关的管理级码：启动设备时读一次作初始值，此后每一笔 0x811、0x812 在判定之前重读 `Parameters\DiagPhysAccess`（`driver/core_state.c` 的 `GpuDiagPhysAccessRefresh`，读法与其他开关相同），只有读到 `REG_DWORD` 1 才受理；没有这个值、类型不对、取值不是 1 都拒绝，返回 `STATUS_ACCESS_DENIED`。改值不必重启 GPU 设备，下一次调用即按新值；读到的结果存进适配器（`GPU_DEVICE.DiagPhysAccess`）并写进这一笔的拒绝行。理由：这两个码能按物理地址读、写任意常开窗口的寄存器，普通的管理级复核只证明调用者是管理员；关掉它们不影响其余诊断码，发行版的两份 INF 不写这个值。
- 0xE03 对所有进程开放，因为虚拟显示器驱动要读连接状态，而它不建设备。它的出参按调用方分两级：扫描地址与末尾的追加块只给管理员，其余调用方读到扫描地址 0、只得到 200 字节的固定头。扫描地址在开机接管与停机交回期间是固件帧缓冲的物理地址；追加块要读 VOP2 寄存器，低权限进程不能借它反复读硬件。诊断工具发 0xE03 也不带 `hDevice`，只看设备上的管理员位会把它判成非管理员；没有带管理员设备时，处理函数在 Escape 现场查调用进程的主令牌（`RkgCallerIsElevatedAdmin`）。Escape 在调用者进程的上下文、`PASSIVE_LEVEL` 执行，见 [外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape)。
- Level 2 码都访问硬件。带 `NoAdapterSynchronization` 的 Escape 是否与 `DxgkDdiSetPowerState` 互斥，文档没有写：微软文档只写它用来不把设备从 D3 唤醒 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:72]。这时适配器可能不在 D0。Level 2 码带这一位一律拒绝（步骤 `no adapter synchronization`，原因行写出码与 `Flags` 取值）；公开级的 0xE03 带这一位时仍然回答，但不读 SYS_GRF 的 HPD 电平，末尾各块也不读 VOP2 寄存器，第一次写一行 `W`；同样不读的还有适配器不在 D0 的查询（判据 `RkgEscDispHwReadable`，VOP2 另要求窗口已映射，`RkgEscDispRegsReadable`）。本项目的用户态程序都不置这一位。dxgkrnl 10.0.26100.9444 的 `DxgkEscape`：驱动私有 Escape 不带 `HardwareAccess` 时取 `COREADAPTERACCESS` 的共享访问；带 `NoAdapterSynchronization` 且适配器报的 DDI 版本不低于 WDDM 2.0 时跳过它，只取 `DXGADAPTERSTOPRESETLOCKSHARED` 并核适配器状态。停止复位锁与 `SetPowerState` 的关系没有核到，互斥关系仍未查清，拒绝保留。
- 同一个码可以同时是管理级与 Level 2（0x802、0x803、0x808、0x80D～0x817、0xE04、0xE05、0xE06）：两项要求分别核，先核管理级。
- 退役码在第 8 步就返回，不看参数也不看权限。
- 虚拟机进程只能发码表里带来宾属性 `RKGPU_ESCF_GUEST` 的码（用户态驱动实际要发的七个），其余码返回 `STATUS_ACCESS_DENIED`（`RkgEscVmAllowed`）；安全虚拟机再先过 `RkgEscSecureKnownEscape`。已知 Escape 的类型 2 例外：它在第 2 步就交给 CPU 事件的收口，安全虚拟机发来的也照收。
- Level 2 的系统侧语义（请求串行、要求 GPU 空闲）见 [外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape)。

### 诊断段的分发与引擎拦截

诊断段的 16 个存活码在 `RkgEscDiag` 的 `switch` 里，按码的特征分成六种写法。

| 写法 | 码 | 做法 |
|---|---|---|
| 直接查询 | 0x800、0x801、0x802、0x803、0x811、0x812 | 取入参、取出参、调查询函数、报出参字节数 |
| 拿操作锁的查询 | 0x80E、0x80F | 页表与段内存可能被并发释放，先拿 `CtlLock`（最多 2 s），无法获得时返回 `STATUS_DEVICE_BUSY` |
| 操作类 | 0x808、0x80D、0x810 | 经过 `GPU_OPERATION` 宏：拿锁、记日志、按需拦截、执行、放锁，结果显示在出参开头的 `rkgpu_esc_result` |
| 电源循环 | 0x813 | 自己取 `CtlLock`、判开关与状态、调 `RkgPowerCycleTest`；不套操作类的引擎运行拦截，因为它本身要让引擎停下 |
| 显示接管 | 0x814 | 不拿 `CtlLock`、按显示电源的规则持 `Disp->Lock`，调 `RkgDispResumeSim`；开关与接管记录在执行体里判，入参无 |
| 计数器采样 | 0x815 | 先判入参 `flags` 与开关 `HwCounters`，再获取 `CtlLock`（最多 2 s）并共享获取 `HwGate`，调 `GpuHwcSample`；成败写在出参 `result` 与 `reason`，信封 `status` 恒为成功 |

`GPU_OPERATION` 的步骤固定：取入参 → 拷到栈上 → 按需钳位超时 → 取出参 → 拿 `CtlLock` → 清出参 → 判引擎是否在运行 → 调处理函数 → 放锁 → 出参 `args_size` 置结构大小。操作类的信封 `status` 恒为成功，只要信封合法；操作本身的成败在 `Result.Status`，停在哪一步在 `Result.Step`。

写寄存器和会改 MCU 状态的操作在渲染引擎运行时会打断引擎，因此被拒。

| 码 | 引擎在运行时 |
|---|---|
| 0x803 WRITE_REG、0x812 WRITE_PHYS | 拒，信封 `status` = `STATUS_INVALID_DEVICE_STATE`，并记一行警告（`GpuStage0WriteBlocked`） |
| 0x80D PING、0x810 ACPI_EVAL | 拒，`Result.Step` = `STEP_STATE`，什么都没做（`GpuStage0Blocked`） |
| 0x808 IRQ_TEST | 不拒；改按引擎在运行时的位与锁来测 |
| 0x813 POWER_CYCLE | 不拒：入口先挂起引擎，再断电与上电 |
| 0x814 DISP_RESUME | 不拒：只动显示寄存器，不访问引擎与 MCU |
| 0x815 HWC_SAMPLE | 不拒：采样只翻转 `GLB_REQ` 的一位，不改中断屏蔽，不停止引擎 |
| 0x800～0x802、0x80E、0x80F、0x811 | 不拒（只读） |

“引擎在运行”判定为 `RkgEngineIsOff` 返回假。IRQ_TEST 不用这条闸门：GPU 路在同一次持 `Dev->FlushLock` 里打开 `CLEAN_CACHES_COMPLETED` 屏蔽位、清一次缓存（`GpuDevFlushCachesLocked`，与 `GpuDevFlushCaches` 同一份序列）、恢复屏蔽。别的线程的清缓存与软复位持同一把锁，并按进锁时的屏蔽选择等中断还是轮询原始状态；在锁外改屏蔽或清位，会让中断处理先清掉对方在轮询的完成位，对方判超时并请求一次多余的复位。判据是 GPU 路的中断计数增量，放锁之后判；MMU 路在引擎不在 `OFF` 时拒绝并写原因，因为 `MMU_INT` 的每一位都是页错误或总线错误，会被调度线程当成真实故障（`GpuOpIrqTest`）。

### 并发、IRQL 与有界等待

整个 DDI 在 `PASSIVE_LEVEL` 运行，`RkgEscDiag` 与 `RkgEscRender` 也标了 `PASSIVE`。只有取 ISR 计数那一步进 `DIRQL`：经 `DxgkCbSynchronizeExecution` 在中断锁里只拷数字。

| 锁 | 谁拿 | 覆盖范围 |
|---|---|---|
| `Dev->CtlLock` | 操作类（`GpuOpBegin`）、0x80E、0x80F、0x815、0x813，都最多等 2 s | 同一设备上的操作类与页表、MCU 读、电源循环、计数器采样互斥。操作类取不到锁时不执行，`Result` 回 `STATUS_DEVICE_BUSY` 与 `STEP_STATE`，原因写一次 |
| `HwGate`（共享获取） | 0x815，在 `CtlLock` 之后获取 | 与 TDR 复位互斥：TDR 复位不持 `CtlLock`，持 `HwGate` 独占 |
| `Eng->McuWinLock` | 0x80E（带 `RK3588GPU_AS_F_WALK` 走表时）、0x80F 的整段读取，在 `CtlLock` 之后获取 | 与 AS0 页表的运行期改动（MCU 内核窗口的映射与撤销）互斥，表项、物理地址与读到的字节来自同一次改动；引擎上下文不存在时不取 |
| `Dev->HwRundown` | 0x802、0x803（GPU MMIO）；0x80E 内部也拿 | GPU 已由驱动上电；未上电一律 `STATUS_DEVICE_NOT_READY` |
| `Eng->Rundown` | 渲染段要求引擎的码 | 调用期间引擎不被拆 |
| `Dev->ReqLock` | 0x80D、0x815 改全局输入 | 与 MCU 侧读同一块共享内存 |

有界等待：Level 0 的码不许等，诊断类的等有上限，上限由内核钳位，入参 0 或超过上限都按上限算（`RkgEscClampMs`）。

| 码 | 上限 |
|---|---|
| 0x808 IRQ_TEST | 500 ms（`RKGPU_ESC_IRQ_TEST_MAX_MS`） |
| 0x80D PING | 100 ms（`RKGPU_ESC_PING_MAX_MS`） |
| 0x80E、0x80F、0x815 的锁 | 2 s（`GPU_QUERY_LOCK_TIMEOUT_MS`） |
| 0x815 HWC_SAMPLE 等采样应答 | 100 ms（`RKGPU_ESC_HWC_MAX_MS`） |

钳位发生在拷到栈上之后、调处理函数之前，处理函数里“超时超过 10000 就拒”的分支在 Escape 路径上走不到。

## KMD-DIAG-DESC-CORE 诊断段的核心查询与测试

0x800～0x80F 的 8 个存活码：读状态与日志环、读写寄存器、触发中断测试、PING、AS 走查与 MCU 读。

- 0x800 取 `RK3588GPU_STATE`：硬件状态、PMU 观测、三路中断、内存与固件、最近操作、日志累计字节数。处理函数恒成功，只有出参容量不足时失败（`GpuQueryState`）。
- 0x801 从日志环按字节位置读，回下一次要传的位置 `Next` 与未读就被覆盖的字节数 `Dropped`；单次文本最多 64 KiB（`GPU_LOG_READ_MAX`）。环的内容与写入规则见[内核日志](../kernel-log/README.md)。
- 0x802、0x803 读写 GPU 寄存器。0x802 要 `Offset` 4 对齐、`Count` 在 1～1024、地址范围落在 MMIO 长度内；0x803 只接受 `Flags` 的 bit0（写前写后都不回读），`Value` 原样写进寄存器。两者都要拿 `HwRundown`，GPU 未上电返回 `STATUS_DEVICE_NOT_READY`（`GpuQueryReadReg`、`GpuQueryWriteReg`）。
- 0x808 触发一路中断并按 `isr_claimed` 的增量判结果；`Which` 为 0、1、2 分别对应 JOB、MMU、GPU（`GpuOpIrqTest`）。
- 0x80D 翻转全局输入并等 MCU 应答，`Flags` 的 bit0 表示只轮询（JOB 屏蔽置 0）（`GpuOpPing`）。
- 0x80E 读一个地址空间的 MMU 寄存器组，`Flags` 的 bit0 表示在 CPU 侧走一遍驱动自己的页表（`GpuQueryAsDump`）。
- 0x80F 按 MCU 虚拟地址读内存，长度 4 的倍数、不超过 64 KiB（`GpuQueryMcuRead`）。

0x80E 走表与 0x80F 的整段读取持 `Eng->McuWinLock`：这两条路径读的是 AS0 的表页与表页指向的段，运行期的映射与撤销在同一把锁下改它们。持锁期间只读内存，不取 `HwGate`、`SchedLock`、`AsLock`，不写日志。

0x808、0x80D 经 `GPU_OPERATION` 宏；0x80E、0x80F 合用一个分支，自己拿 `CtlLock`；其余码直接取入参、取出参。

## KMD-DIAG-DESC-PHYS 物理地址读写

0x811、0x812 的 2 个存活码：按物理地址读常开窗口、VOP2 只读窗口与两个 HDMI 控制器的 14 字只读窗口，写 PMU/CRU 常开窗口。两个码不走 `GPU_OPERATION`，分支自己取入参、取出参；0x812 在执行前按引擎状态拦一次。

- `GpuPhysWindow` 定两个常开窗口：PMU1 的 `0xFD8D8000` 起 0x400 与 CRU 的 `0xFD7C0000` 起 0x1000。地址要 4 对齐、整段不跨出窗口；不满足时按对齐与否报 `STATUS_INVALID_PARAMETER` 或 `STATUS_ACCESS_DENIED`。
- `GpuQueryReadPhysVop2` 是 0x811 的第三个只读窗口：VOP2 主窗前 0x2000 字节，经显示上下文已有的映射读（`Disp->Vop2`），不另映射；显示上下文不在或映射不到这一段时返回 `STATUS_DEVICE_NOT_READY`，原因只写第一次日志，之后只计数。0x812 不经过这里：VOP2 的写由显示模块自己的路径做。
- `GpuQueryReadPhysHdmi` 是 0x811 的第四个只读窗口：两个 HDMI 控制器各一页（`RkgDispPortHw[Port].HdmiPa` 起 `RKG_DISP_HDMIQP_HDMI_LEN`），只许读 14 个信息帧寄存器（`PKTSCHED_PKT_EN`、AVI 五个字、DRM 八个字），整段须落在同一连续段内。读取入口是 `dispout_hdmiqp.c` 的 `RkgDispHdmiQpPktRead`：适配器 D0（`GpuQueryReadPhysHdmi`）、显示上下文、端口点亮与开关先判，本笔映射控制器窗（`PAGE_READONLY | PAGE_NOCACHE`），映射内先读 `CMU_STATUS` 过时钟守卫，再按 `dispout_calc.c` 的 `RkgDispCalcHdmiDiagWindow` 许可表读，所有返回路径先解映射。这个窗口不建常驻映射，与 DDC、控制器配置、音频三处同一口径（用时映射、用完解映射，不填 `RKG_DISP` 的 `Hdmi[]`/`Phy[]`）。0x812 不接受这两个窗口。
- `GpuQueryReadPhys` 先试两个常开窗口，窗口不匹配时再交 VOP2 只读窗口，最后交 HDMI 只读窗口，命中则直接返回它的结果。
- `GpuQueryWritePhys` 只写常开窗口；Rockchip 的高位写使能寄存器按原值写。写之前先把日志落盘，因为 PMU/CRU 写可能让 GPU 侧出事。

## KMD-DIAG-DESC-MGMT 管理类：ACPI 求值、电源循环、显示恢复模拟与计数器采样

0x810、0x813、0x814、0x815 的 4 个存活码：ACPI 求值、电源循环、显示恢复模拟与取一个硬件计数器样本。同号段的 0x811、0x812 归上一节的物理地址读写。

- 0x810 评估 `\_SB.GPU0` 下的一个 ACPI 方法，参数与返回值的编码见 [platform.md](platform.md)（`GpuOpAcpiEval`）。
- 0x813 走一次断电与上电：只在 `Parameters\PowerCycleTest` 为 1 时受理，执行体在 `RkgPowerCycleTest`，步骤见[休眠与恢复 › 电源循环测试](../../hibernate/power-cycle-test/README.md)。
- 0x814 模拟固件接管显示：把第一个口写回接管时记下的固件帧缓冲与时序、让第二个口待机、停 1 s，再接管回来（`RkgDispResumeSim`）。开关同为 `PowerCycleTest`。
- 0x815 请求固件采一个 Mali 硬件性能计数器样本，等应答，再把环形缓冲里的新样本原样复制到出参：只在 `Parameters\HwCounters` 为 1 时取到样本，执行体在 `GpuHwcSample`，步骤与样本布局见[Mali 硬件性能计数器](../hw-counters/design.md)。

## KMD-DIAG-DESC-WDDM 回环、计数快照、页表走查、显示状态与时钟切换

WDDM 段共 18 个码（0xE00～0xE11），本节写其中 5 个的取数方式。其余码的归属：0xE04、0xE05 见下一节，0xE07 归 `VID-PLAT-DIAG`（见 [README.md](README.md) 的微模块表），0xE08～0xE11 按码名分归各模块（0xE09 与 0xE0D～0xE10 归显示，0xE08、0xE0A～0xE0C 与 0xE11 归视频），接口与出参见 [reference.md](reference.md) 与各模块文档。

| 码 | 数据从哪来 |
|---|---|
| 0xE00 回环 | 载荷在同一块缓冲里原样返回。内核只核“36 + 载荷长度不超过缓冲”，不解析载荷；成功时 dxgkrnl 整块拷回，工具逐字节比对 |
| 0xE01 计数快照 | 逐项拷 `RKG_DIAG`；分页与分配两块由 `RkgEscFillPaging`、`RkgEscFillPagingExt`、`RkgEscFillAlloc` 填；尾部填本次调用的进程号、线程号、IRQL 与五个形态位 |
| 0xE02 页表走查 | 进程事实（根表物理地址、预留区、KMD 叶表）来自分页侧只读快照；各级表按物理地址用 `MmCopyMemory` 逐级读；只读，不改表 |
| 0xE03 显示状态 | 段信息取 `Dev->ScanSeg`，显示侧取 `Dev->Disp`；64 位量一律用原子读，避免读到半更新；没有显示上下文时相关字段保持 0 |
| 0xE06 GPU 时钟切换 | 只做入口与权限：入参给目标档，出参回结果、实际档、读回的 `CLKSEL_CON158` 与先写哪一半；切换体在 `driver/hw.c` 的 `GpuClockSetRuntime`，选档规则见[调频与调压的设计](../../power/dvfs/design.md#运行中切换频率) |

- 0xE01 的 ABI 5 出参 1064 字节，ABI 4 请求返回 1048 字节；最小出参按调用方版本核对（`RkgpuEscOutMin`、`RkgpuEscDiagCountersOutSize`）。
- 0xE02 走表前先核对每一级的物理地址落在 Windows 管的物理内存里（`driver/vm.c` 的 `RkgVmPaIsRam`），再读 `RkgVmReadPhys64`；PTE 单位判错时表描述符里的地址可能落在 MMIO 或固件保留区，读这些地址会外部中止。走的是创建该 `hDevice` 的进程的地址空间。
- 0xE03 前 200 字节的字段与顺序固定；出参容量允许时按顺序追加 `RKG_DISP_MPO_STATE`（240 字节）、`RKG_DISP_DESK_STATE`（96 字节）、`RKG_DISP_MPO_DDI_STATE`（104 字节）。前 200 字节与没有追加块时逐字节相同。字段与取值来源见[显示输出](../../../display/README.md)。

## KMD-DIAG-DESC-DISP 显示链路与 HDCP

0xE04 按端口返回 HDMI 2.0 链路状态，0xE05 按端口返回显示器 HDCP 接收端能力。两者同为管理级 + Level 2、只读，都不拿 `CtlLock`：查询期间只取显示侧自己的锁，且 0xE04 在放掉 `Disp->Lock` 之后才发一笔显示器 SCDC 读事务。

- 0xE04 最小出参 272 字节，除块头外每口一列 `u32[2]`。链路参数、SCDC 读数的缓存与新鲜度、错误计数的现场读门判都归[HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/reference.md)；这里只保证字段偏移、块头大小与版本，以及在驱动写回字节数不足 272 时返回 `STATUS_BUFFER_TOO_SMALL`。
- 0xE04 按出参容量分两版：容量不小于 392 字节时回第 2 版，第 1 版的 272 字节原样在前，其后三个目标各一段 40 字节的显示诊断段（`rkgpu_disp_diag_tgt`），块头写 392 / 2；容量 272～391 时回第 1 版，逐字节与只有第 1 版时相同。选择按容量的理由：分发层只核出参容量不小于码表登记的最小值，不因容量更大而拒绝或截断，因此旧调用方按 272 请求时得到的仍是原来的回答，新工具按 392 请求时多得到诊断段。诊断段的取值与系统查询的显示诊断接口同源，规则归[显示诊断 › design.md](../display-diag/design.md)。
- 0xE04 没有显示上下文时仍返回成功：块头按原样写，`GpuDisplay` 之后两口全 0，并写一行 `W`，同一个原因只写第一次。这一行不断言造成它的来源。
- 0xE05 入参 8 字节（端口号与保留），出参 64 字节。端口号先于显示上下文判：不是 0 或 1 时返回 `STATUS_INVALID_PARAMETER` 并写原因，不写结果行。没有显示上下文时返回成功，`port` 回显入参的端口号，`result` 填 `not-ready`。读与解码归[受保护内容 › 接收端 HDCP 能力探测](../../../display/protected/hdcp-sink-probe/reference.md)。
- 两个码都是按需查询，不进中断路径，也不在查询里写显示寄存器。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 码表由一份 X 宏投影出内核分发表与工具打包表 | 码、属性、入出参大小只有一处；驱动与工具不同包时自检就能发现 | 内核与工具各写一份常量 | 代码 |
| 信封坏时 DDI 失败，信封合法时 DDI 成功、结果在 `status` | 调用方分得清通道故障与操作失败 | 所有错误都用 DDI 返回值 | 维护者决定 |
| 退役码留号段返回 `STATUS_NOT_SUPPORTED`，不删码 | 旧工具仍能发同一码并获得明确答复；号段不复用 | 删码后返回 `STATUS_INVALID_DEVICE_REQUEST` | 代码 |
| 渲染段的引擎检查不等复位 | Escape 不许在 Level 0 上等 | 沿用第 1 段“复位中最多等 10 s” | 代码 |
| 超时由内核钳位 | 有界等待的上限由驱动定，不信调用方 | 把调用方给的值当上限 | 代码 |
| 0xE02 每级先核对物理地址在 Windows 物理内存表内再读 | PTE 单位判错时表描述符里的地址是错的，可能落在 MMIO 或固件保留区，读会外部中止 | 直接按物理地址读 | 代码 |
| 0xE01 逐项拷而不是整块 `memcpy` | 在快照结构尾部追加字段不影响共享布局 | `memcpy` 整个 `RKG_DIAG` | 代码 |
| 0xE03 的 64 位量用原子读 | DIRQL 侧用 `Interlocked*` 写，直接读会读到半更新的值 | 直接读字段 | 代码 |
| 0xE00 只核载荷长度，不解析载荷 | 载荷在同一块缓冲里，dxgkrnl 成功时整块拷回用户态 | 内核逐字节比对 | 代码 |
