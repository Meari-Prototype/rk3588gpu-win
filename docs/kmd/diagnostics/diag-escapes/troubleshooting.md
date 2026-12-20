# 诊断类 Escape 的排障

本文件按“现象 → 原因 → 怎么查 → 处理”写常见失败。“现象”一列按原样写日志行或错误码原文。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `STATUS_REVISION_MISMATCH`（0xC0000059） | 信封 ABI 与驱动不符，工具与驱动不是同一批包 | 比对驱动版本与工具所在包的 `DriverVer`；`gpudiag selftest -Header` 对码表 | 换用与驱动同包的 `gpudiag.ps1` 或 `kmtprobe` |
| 通道级 `STATUS_INVALID_PARAMETER`（0xC000000D），缓冲不回写 | 长度、8 字节对齐、魔数、`total_size`、入参 `args_size` 或出参容量与码表不符 | 用 `gpudiag -Raw` 看请求十六进制；对照共享头的码表行 | 用同包工具；自写工具按码表填 `args_size` 与出参容量 |
| `escape: unknown code 0x<码>` 加 `STATUS_INVALID_DEVICE_REQUEST` | 码不在驱动码表里（工具比驱动新） | 看这行日志；对驱动的编译期 `C_ASSERT` 行数 | 换用与驱动同包的工具，或先升驱动 |
| 信封 `STATUS_ACCESS_DENIED`（0xC0000022） | 管理级码不是从 elevated 管理员发的，或没带 `hDevice` | 看是否伴随 `escape <码> refused: device <指针> not created by an elevated administrator` | 用管理员权限运行；工具必须建 `D3DKMT` 设备 |
| `gpudiag` 第一行是 `note: get_state: driver status 0xC0000022 (STATUS_ACCESS_DENIED, EACCES): this process is not an elevated administrator, …`，其后的管理级码报 `ERROR: <命令>: driver status 0xC0000022` | `gpudiag` 不是从 elevated 管理员进程运行：开头的 0x800 被拒，工具跳过 ABI 核对与驱动日志增量，照常发本命令的码，管理级码随后同样被拒 | 内核日志有 `escape GET_STATE (0x800) refused at admin rights: device <指针> was not created by an elevated administrator` 与本命令的码的同一种拒绝行，各只写第一次 | 管理级命令从提升的 pwsh 运行；`state`、`powercycle`、`bringup` 要用开头的读数，非管理员运行时停在 `ERROR: get_state` |
| 0xE03 的出参只有 200 字节，`ScanPa` 两项都是 0；日志有 `W escape 0xE03: the caller (pid <p>) passed no device created by an elevated administrator …` | 调用进程不是 elevated 管理员，也没有带管理员进程创建的 `hDevice`：扫描地址与追加块只给管理员 | 看这行日志的 `pid` 是不是发查询的进程；这一行只写第一次 | 从提升的 pwsh 运行诊断工具。虚拟显示器驱动只读连接状态，不受影响 |
| 信封 `STATUS_INVALID_PARAMETER` 出现在 Level 2 码上 | 调用没置 `Flags.HardwareAccess` | 信封的 `esc_flags` 里有没有 `HW_ACCESS` 位（0xE01 尾部） | 自写工具置 `Flags.HardwareAccess = 1` |
| 信封 `STATUS_NOT_SUPPORTED`（0xC00000BB） | 发出的是退役码：电源、复位、L2、固件四个生命周期动作 | 码表里该码带退役属性 | 上电与固件装载由设备启动与电源管理做，见[启动与停止](../../lifecycle/start-stop/README.md) |
| `STATUS_DEVICE_NOT_READY`（0xC00000A3） | 0x802、0x803、0x80E 时 GPU 不是由驱动上电；0x80F 时硬件状态不到 `FW_LOADED` | `gpudiag state` 看 `HwState` 与 `Flags` | 等设备启动完成；或按[启动与停止](../../lifecycle/start-stop/README.md)查启动失败点 |
| `stage 0 write_reg refused: render engine is running (ENGINE_CTL STOP first)` 加 `STATUS_INVALID_DEVICE_STATE` | 渲染引擎在运行，写 MMIO 会打断引擎 | `gpudiag engine info` 看引擎状态 | 先停引擎再写，或改用不访问寄存器的码 |
| `op ping -> status 0xc0000184 step 1` | 引擎在运行，PING 被操作类闸门拦下 | `stage 0 operation refused: render engine is running` 那行日志 | 先停引擎 |
| `STATUS_DEVICE_BUSY`（0x80000011）出现在 0x80E、0x80F | 2 s 内无法获得操作锁，有复位或别的操作类在运行 | 看同一时间的 `op ... begin` 行与复位日志 | 等复位完成后重试 |
| `irqtest <路>: no ISR within <毫秒> ms, rawstat <值>` 加 `STATUS_IO_TIMEOUT`、步码 7 | 触发后中断没到 ISR | 三路依次测；看 0xE01 的 `isr_not_ours`、`isr_while_off` | 按[硬件访问 › 中断](../../hw-access/interrupts/README.md)查屏蔽与连接 |
| `ping: ... TIMEOUT` 加 `STATUS_IO_TIMEOUT`、步码 14 | MCU 没在规定时间内 ack | 看同一时刻的现场 dump 与 MCU 状态 | 按[固件与 MCU › MCU 启动](../../firmware/mcu-boot/README.md)查 MCU |
| `acpi <名>: no dxgkrnl interface yet (before StartDevice)` | 设备未启动完，ACPI 回调不存在 | 看启动日志是否完成 | 等启动完成后重试 |
| `acpi <名> -> status 0xc0000034` | ACPI 方法不存在 | 核对方法名大小写与字符集（1～4 个 `[A-Z0-9_]`） | 用板上 SSDT 里存在的方法名 |
| 0x811、0x812 返回 `STATUS_ACCESS_DENIED` | 地址不在 PMU1 或 CRU 的常开窗口内，或整段跨出窗口 | 核对地址与长度：PMU1 `0xFD8D8000` 起 0x400，CRU `0xFD7C0000` 起 0x1000 | 只在这两个窗口里读写；VOP2 只读窗口只对 0x811 开放 |
| 0x80F 返回 `STATUS_INVALID_ADDRESS` | 范围内有页面没映射 | 用 0x80E 带 `Flags` bit0 走一遍同一地址 | 换已映射的地址范围 |
| `escape pt_walk: ... flags ... 0x20`（读失败位） | 某一级表的物理地址不可读：不在物理内存表里、未 8 对齐，或超过 2^40 | 看同一行的 `table_pa`、`desc` 与分页日志 | 与[显存管理](../../memory/README.md)对照页表项单位 |
| 0xE01 读到的 `magic` 不是 `0x44474B52`，或 `size` 不是 1048 或 1064 | 结构与驱动版本不符（共享头改过） | 核对信封 ABI 与 `gpudiag selftest` | 换同包工具；ABI 4 的工具读 1048 字节是正常的 |
| `GET_LOG` 文本很短但 `Dropped` 一直增长 | 日志环被覆盖，读得太慢 | 看 `Dropped` 增量 | 缩短读取间隔，或用 0x801 的“只回结尾”模式 |
| `escape disp_link: no display context ...` 且两口全 0 | `GpuDisplay` 与 `Vop2Irq` 都为 0，或显示上下文分配失败、VOP2 窗口没映射上 | 看同一时段有没有 `disp: cannot allocate the display context`、`disp: cannot map VOP2` | 置 `GpuDisplay = 1` 后重启 GPU 设备；按显示模块的排障查后两条 |
| `escape disp_hdcp: ... reporting result not-ready` | 没有显示上下文 | 同上 | 同上 |
