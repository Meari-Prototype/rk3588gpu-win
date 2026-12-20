# 系统睡眠与休眠的平台规则

本文件写本板固件与 Windows 在睡眠这件事上的行为。固件事实来自固件源码与开发板读数，系统事实来自开发板上的 `powercfg` 与事件日志。

- 文档号：`KMD-HIB-PLAT`。

## 固件

| 事实 | 值 | 依据 |
|---|---|---|
| FADT 标志 | `0x00100021`，即 WBINVD、SLP_BUTTON、HW_REDUCED_ACPI；没有置 S0 低电量待机位 | 开发板实测；`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Fadt.aslc:63]` |
| 睡眠控制与状态寄存器 | 地址为 0，是空 GAS | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Fadt.aslc:79-80]` |
| `_S1`～`_S5` 对象 | DSDT 里一个都没有 | 开发板实测 |
| CPU 的低功耗状态 | 没有 `_LPI` | 开发板实测 |
| BL31 的系统挂起 | 主线 TF-A 有，会关 GPU 电源域；板上是闭源 rkbin，是否支持未查到 | `[参考: tfa/rk3588/pmu.c:1352]` |

- 硬件精简 ACPI 平台进 S1 到 S3 需要睡眠控制寄存器与 `_Sx` 包。两样都没有，睡眠进不去。
- 固件侧的需求与 GPU 驱动无关，改在固件，不在本项目。

## PSCI 关机

| 事实 | 值 | 依据 |
|---|---|---|
| 板上的 BL31 | 闭源 rkbin v1.56 | `[参考: tfa/rk3588/SOURCE.txt:1]` |
| 主线 TF-A 的 RK3588 关机 | 把 `pmic_sleep`（GPIO0_A2）拉高再进 WFI；是否真断电取决于 PMIC 的配置 | `[参考: tfa/rk3588/pmu.c:1352-1372]` |
| 本板的 UEFI 固件 | 开机时把 RK806 的 `PWRCTRL1` 脚配成关机功能（高电平有效），BL31 拉高这个脚时 PMIC 断电 | 开发板实测 |
| 关机与休眠结束 | Windows 关机、Armbian 关机、休眠结束都断电，按电源键开机 | 开发板实测 |
| 断电后的样子 | 蓝绿灯闪烁后转为绿灯常亮；风扇缺省全速，不停转 | 开发板实测 |

- 换这份固件之前，关机后 PMIC 不断电：显示没信号、风扇全速，要按电源键。风扇全速在断电后同样出现，不能用来判断有没有断电。

## 休眠写盘

休眠映像与蓝屏转储使用同一组转储写盘驱动：`crashdmp` 加上带前缀的端口驱动与小端口副本。本板上蓝屏转储能写完；真休眠以后系统恢复不了，下次进 Windows 记 `volmgr` 161。

| 事实 | 值 | 依据 |
|---|---|---|
| 蓝屏转储 | 写成功，下次开机系统记 `volmgr` 162 | 开发板实测 |
| 休眠以后的开机 | 系统记 `volmgr` 161（转储写的过程中出错），`BugCheckProgress` 每次都是 `0x00040049` | 开发板实测 |
| 休眠文件头 | 签名是 `WAKE`，不是表示可恢复的 `HIBR`；头里的时刻是当次休眠的时刻 | 开发板实测，在 Armbian 下用 `ntfscat` 只读取 |
| 文件头的校验和 | 偏移 `0x08` 存的校验和是 `0x24C6`。把签名换成 `HIBR`、校验和字段清零后，对前 `0x4F0` 字节求和正好得 `0x24C6`；按 `WAKE` 求和得 `0x0FDE` | 开发板实测（一次失败休眠的文件头整页）；求和方法取自 `nt!PopWriteImageHeader` 调用的求和函数 `[推断]` |
| 内核写的签名 | `nt!PopWriteImageHeader` 先写 `HIBR` 再求校验和，然后写出文件头。`ntoskrnl.exe` 里 `WAKE` 只作比较用的常数，出现在 `nt!PopReadResumeContext`；`crashdmp.sys`、`dumpstorport.sys`、`stornvme.sys` 里没有 `WAKE` | 反汇编开发板的 `ntoskrnl.exe` 10.0.26100.9457 与这三个驱动 |
| 与断电方式的关系 | 无关：关机不断电的固件与断电的固件，结果相同 | 开发板实测 |
| 与硬盘写缓存的关系 | 无关：关掉系统盘的易失性写缓存后，结果相同 | 开发板实测 |
| 硬盘的计数 | 一次休眠比一次正常关机多一次上电、多一次非正常断电、多两条管理命令错误 | 开发板实测，`smartctl` 读 `Power Cycles`、`Unsafe Shutdowns` 与错误日志 |

- 内核写完了整份映像和 `HIBR` 文件头，映像本身有效 `[推断]`。签名之后被改写成 `WAKE`，校验和没有重算，改签名的不是内核。
- Windows 的恢复程序 `winresume` 开始恢复时把签名改成 `WAKE` `[网页: https://msuiche.com/posts/windows-11-arm64-hibernation/]`。按这一点，断电后按电源键时，板子先按一次性启动项进了 Windows 启动管理器并尝试恢复，恢复失败后重启，再按启动顺序进 Armbian `[推断]`。这一次恢复尝试没有人看到，也没有日志。
- 每进一次 Armbian，硬盘的非正常断电计数也加一，这与休眠无关；比较计数时要扣掉。

### 进度字与“操作码 2”

| 事实 | 值 | 依据 |
|---|---|---|
| 161 事件的二进制数据 | 按 `IO_ERROR_LOG_PACKET` 拆：`ErrorCode` 为 `0xC00400A1`，`UniqueErrorValue` 为 `0x00040049`，`FinalStatus` 为 `0xC0000001`（`STATUS_UNSUCCESSFUL`） | 开发板实测；`[SDK: km/wdm.h:8308-8322]` |
| 162 事件的 `FinalStatus` | `0` | 开发板实测 |
| `BugCheckProgress` 的格式 | 32 位：低 9 位是步骤号，高位是标志；第 17、18、23 位任一位置上后，步骤号不再更新 | `[推断]`，按公开符号反汇编 ARM64 `ntkrnlmp.exe` 10.0.26100.9457 的 `IoSaveBugCheckProgress` 与 `IoSetBugCheckProgressFlag` |
| 内核自己写的步骤号 | `0x01`～`0x05`、`0x60`、`0x63` 在 `KeBugCheck2`；`0x20`～`0x2B` 在 `IoWriteCrashDump` 与部分内核转储取页；`0x80`～`0x86` 在蓝屏显示。`0x40`～`0x5F` 段内核不写 | `[推断]`，同上反汇编 |
| 步骤 `0x49` 的来处 | `crashdmp.sys`（10.0.26100.8521）里启动转储栈的函数：经转储栈上下文里的控制入口指针依次做操作码 2、3、4、5、6，第一个参数也取自这个上下文。操作码 2 失败、被调方又没填步骤号时，写步骤 `0x49`、置第 18 位，结果状态置为 `0xC0000001`；操作码 2 成功时写步骤 `0x4B` | 开发板 `crashdmp.sys` 的反汇编；开发板内核转储里同一模块的代码段与文件一致 |
| 这一步发生在什么时候 | 调用上一行函数的是 `crashdmp` 初始化转储栈的入口，成功后写日志行“`Dump stack initialized`”或“`Hiber stack initialized`”。这个入口是 `nt!CrashdmpCallTable` 的第 3 项，由 `nt!IoInitializeDumpStack` 调用。操作码 2 在转储栈开始写盘之前做，是启动转储栈的第一步 | 开发板内核转储（`nt!CrashdmpCallTable` 各项）；`crashdmp.sys` 的反汇编 |
| 指针指向哪里 | 蓝屏转储栈上下文里的控制入口指针指向 `dump_dumpstorport` 的控制入口（下一行）；上下文记的用途是 3（转储文件） | 开发板内核转储（蓝屏转储写成功的那一次） |
| `dumpstorport` 的控制入口 | 转储端口驱动的控制入口，认操作码 1～10。操作码 2：端口尚未初始化时，分配崩溃转储用的 DMA 映射寄存器，再以参数串 `dump=1;` 调小端口的 `HwFindAdapter`，然后用 `PoSetHiberRange` 标出自己的缓冲区 | 开发板 `dumpstorport.sys` 10.0.26100.9278 的反汇编 |
| 操作码 2 的请求类别 | 找适配器并初始化控制器。不是刷写缓存、关机通知或电源请求 | 同上 |
| 操作码 2 失败的情况 | 小端口 `HwFindAdapter` 不返回 `SP_RETURN_FOUND`、总线类型或访问范围个数与正常模式不符时返回 `0xC000000E`；初始化数据大小不认识时返回 `0xC0000059`；分配内存失败时返回 `0xC000009A`。分配 DMA 映射寄存器失败时直接蓝屏（`0x2C`） | 同上 |
| 休眠用的转储栈 | 休眠另载一套 `hiber_` 前缀的栈：`nt!PopAllocateHiberContext` 以用途 2（休眠）调 `crashdmp` 的载入函数，载入时置一个“休眠”标志。标志置位期间，`crashdmp` 里所有写 `BugCheckProgress` 的地方都跳过 | `crashdmp.sys` 的反汇编 |
| 写进度的条件 | 进度 `0x00040049` 只能在“休眠”标志清零时写出：载入的休眠栈被释放以后，或蓝屏转储开始时（蓝屏转储的入口先清这个标志）。休眠写映像的过程中不会写出这个值 | 同上 |
| 固件变量的写法 | `crashdmp` 经运行时取得的函数指针自己写 `BugCheckProgress` 变量，写前只检查 HAL 私有分派表里的一项；内核在蓝屏时写 `BugCheckCode`、`BugCheckParameter1` 与初始进度，还要求其余处理器都已冻结（`nt!IopBugCheckProgressEfiVariableServicesAvailable`） | `crashdmp.sys` 的反汇编；`nt!IoSaveInitialBugCheckProgress` |
| 休眠前后的固件变量 | `BugCheckProgress` 由 0 变成 `0x00040049`；`BugCheckCode` 与 `BugCheckParameter1` 逐字节不变 | 开发板实测 |

- 推论 `[推断]`：步骤 `0x49` 是某个转储栈启动时 `HwFindAdapter` 失败，不是写完映像以后的收尾。写出它时“休眠”标志已清零，说明它不是休眠写映像那一次的初始化；内核没有更新 `BugCheckCode`，符合“蓝屏发生在其余处理器停在恢复流程里、不能被冻结的时候”。
- 内核里有 `IoUpdateBugCheckProgressEnvVariable`、`BugCheckProgressEfiSafeToCall` 等名字；下次开机时 `volmgr` 读回固件变量里的进度再记 161 `[推断]`。

### 补丁小端口只能做一次转储模式初始化

| 事实 | 值 | 依据 |
|---|---|---|
| 本板的转储栈 | `crashdmp`、`dump_dumpstorport`、`dump_rk3588nvme`、`dump_dumpfve`。NVMe 小端口是 `rk3588nvme.sys`，即改名的补丁版 `stornvme.sys`（10.0.22621.30001，补丁作者自编），补丁绕开 RK3588 PCIe DMA 不做缓存一致的问题 | 开发板实测（内核转储的模块表）；`[参考: rk3588nvme/README-zh.md:5-10]`；`[参考: edk2-rock5t/win/downloads/storage_fix/readme.md:3-14]` |
| 补丁对转储模式的说明 | 转储模式下提交队列、完成队列与命令号上下文原本从非缓存扩展里切出；补丁改为第一次需要时使用一个静态全局变量，转储模式下得到可缓存内存 | `[参考: edk2-rock5t/win/downloads/storage_fix/readme.md:110-134]` |
| 静态缓冲区的占用 | 转储模式下分配管理队列内存时，补丁驱动 `.data` 段里的一个全局标志字节为 0 才使用同一段里的静态缓冲区，并把该标志置 1；标志为 1 时分配失败 | 开发板 `rk3588nvme.sys`（与 `stornvme.sys` 哈希相同）的反汇编 |
| 分配失败的后果 | `HwFindAdapter` 记“Admin Queue Initialize failed”并返回 `SP_RETURN_ERROR`；`dumpstorport` 的操作码 2 随之返回 `0xC000000E` | `rk3588nvme.sys` 的反汇编 |
| 静态缓冲区的释放 | 只在 `HwAdapterControl` 的 `ScsiStopAdapter` 路径清零这个标志。`dumpstorport` 只用控制码 `0x18`、`0x19` 调 `HwAdapterControl`，转储模式下不会清零 | 反汇编两个驱动 |
| 实测 | 蓝屏转储写成功后，转储里补丁驱动副本 `dump_rk3588nvme` 的这个全局标志为 1；该模块的代码与板上文件逐字相同 | 开发板内核转储 |
| 推论 | 同一个已载入的小端口副本，只有第一次转储模式初始化能成功，第二次在操作码 2 处失败 `[推断]` | 以上各行 |

休眠与恢复按下面的顺序用到两套转储栈 `[推断]`：

1. 休眠时，`nt!PopSaveHiberContext` 在转储栈“可恢复”时先调 `IoNotifyDump(1)`，`crashdmp` 借此预先初始化蓝屏转储栈（`dump_` 副本，第一次）；接着 `nt!IoInitializeDumpStack` 初始化 `hiber_` 栈（第一次）。两次都成功，映像与 `HIBR` 文件头写完，板子断电。依据：`nt!PopSaveHiberContext` 的反汇编；开发板内核转储里蓝屏转储栈上下文的“可恢复”标志为 1；文件头 `PO_HIBER_PERF` 的 `NoMultiStageResumeReason` 为 0。
2. 按电源键后，一次性启动项把板子带进 Windows 启动管理器，`winresume` 把签名改成 `WAKE` 并恢复内存。
3. 恢复后的内核在 `nt!PopRestoreHiberContext` 里再次初始化 `hiber_` 栈，读入其余页面。这个副本的静态缓冲区标志随映像恢复为 1，初始化失败；内核随即在同一函数里以 `INTERNAL_POWER_ERROR`（`0xA0`，参数 1 为 `0xC`）蓝屏。
4. 蓝屏转储用 `dump_` 栈。它在第 1 步已初始化过一次，这次同样在操作码 2 失败：`crashdmp` 写步骤 `0x49` 与第 18 位，状态 `0xC0000001`。转储没写成，系统重启；一次性启动项已用掉，板子按启动顺序进 Armbian。
5. 下次进 Windows，`volmgr` 按固件变量里的进度记 161；没有转储文件，`Kernel-Power` 41 的 `BugcheckCode` 为 0。

- 这条推论与以下实测都相符：文件头校验和对应 `HIBR`；进度只在“休眠”标志清零后写出；`BugCheckCode` 不变；161 的 `FinalStatus` 是 `0xC0000001`；`DumpStack.log` 不记录这一次（日志经同一个转储栈写，栈没起来）。
- 第 2 至第 4 步没有直接证据，分辨实验见 [testing.md](testing.md) 的“休眠恢复的分辨实验”。

### 转储模式初始化对控制器做的事

`dumpstorport` 的操作码 2 调用小端口 `HwFindAdapter`。转储模式由 `PORT_CONFIGURATION_INFORMATION` 的 `DumpMode` 字段给出：1 是蓝屏转储，2 是休眠，4 是从休眠恢复 `[SDK: km/storport.h:8912-8916]`。

| 步骤 | 做法 | 依据 |
|---|---|---|
| 取设备 | PCI 标识与寄存器基址取自正常模式留下的转储数据，不读 PCI 配置空间；映射寄存器失败时返回 `SP_RETURN_BAD_CONFIG` | `rk3588nvme.sys` 的反汇编 |
| 复位 | `CC.EN` 为 1 而 `CSTS.RDY` 为 0 时先等 `RDY` 变 1；再写 `CC.EN` 为 0，不先写 `CC.SHN`；每 10 ms 读一次 `CSTS`，等 `RDY` 变 0，最长 `CAP.TO`×500 ms；读到全 1 按设备已拔出处理。失败时返回 `SP_RETURN_ERROR` | 同上 |
| 管理队列 | 转储模式下最多 64 项（64 项时 `AQA` 为 `0x003F003F`），写 `ASQ`、`ACQ`；`CC` 的 `IOSQES` 为 6、`IOCQES` 为 4，`CSS` 与 `AMS` 按 `CAP` 取；停 5 ms 后写 `CC.EN` 为 1 并等 `RDY` | 同上 |
| 管理命令 | 同步提交、轮询完成：Identify `CNS 01h`（控制器）；Identify `CNS 06h`（`CSI` 0，`NSID` `0xFFFFFFFF`）；逐个命名空间的 Identify；Identify `CNS 03h`（命名空间标识描述符）。`HwFindAdapter` 不检查这些命令的完成状态 | 同上 |
| 正常模式多出的命令 | Identify `CNS 04h`；Identify `CNS 05h`、`CSI` 2（分区命名空间）。转储模式跳过这两条 | 同上 |
| 之后 | `dumpstorport` 的操作码 4 调 `HwInitialize`，再发 SCSI `START STOP UNIT`；I/O 队列的创建等命令未逐条解出 | `dumpstorport.sys` 的反汇编 |
| 关机通知 | 初始化不写 `CC.SHN`。小端口的关机函数写 `CC.SHN` 为 01b，每 10 ms 读一次 `CSTS`，等 `SHST` 为 10b，次数按 `RTD3E` 算，`RTD3E` 为 0 时 500 次；转储模式下收到 `SRB_FUNCTION_SHUTDOWN` 时调用它，正常模式下由 `ScsiAdapterPower` 调用 | `rk3588nvme.sys` 的反汇编 |

- 完成队列的 DMA 一致性与这次失败无关 `[推断]`：第二次初始化在分配管理队列内存时就失败了，还没有提交任何命令。
- 补丁在转储路径上是否对命令缓冲区做缓存维护，未查到。

### 硬盘计数的对照

| 过程 | 上电次数 | 非正常断电 | 错误日志条数 | 最新一条 |
|---|---|---|---|---|
| 休眠一轮（Armbian 读数 → 进 Windows → 休眠断电 → 按电源键 → Armbian 读数） | +4 | +2 | +4 | `SQId` 0，`CmdId` `0x0004`，状态 `0x4004` |
| 普通关机一轮（同样结构，换成正常关机） | +3 | +1 | +2 | `SQId` 0，`CmdId` `0x5005`，状态 `0x4004` |

- 以上为开发板实测。这块盘（Kingston SNV2S500G，固件 CRTP3011，NVMe 1.4）的错误日志只保留最新一条有效条目，`smartctl -x` 只打印这一条；`PELoc` 为空，盘不报出错字段的位置。
- `0x5005`、`0x5011` 一类命令号高 4 位是 Linux 驱动的复用计数、低位是标记，来自 Linux 一侧 `[推断]`；`0x0004` 不是这种格式。
- 计数的一种自洽解释 `[推断]`：Windows 每次初始化控制器（正常模式或转储模式）留一条“Invalid Field in Command”；每次 `smartctl -x` 在读完错误日志之后留一条。普通关机一轮是正常初始化 1 条加 `smartctl` 1 条；休眠一轮另有休眠时的两次转储模式初始化（蓝屏转储栈的预先初始化与 `hiber_` 栈的初始化）各 1 条，最新的 `0x0004` 来自后一次。恢复时失败的两次初始化不提交命令，不留条目。
- 最可能被拒的命令是 Identify `CNS 06h` `[推断]`：每次初始化都发；`CNS 06h` 到 NVMe 2.0 才定义，这块盘报 NVMe 1.4，对保留值应返回“Invalid Field in Command”。未核实。
- 每次初始化都在不写 `CC.SHN` 的情况下把 `CC.EN` 由 1 写成 0。普通关机一轮里正常初始化同样这样做，却没有多出计数，可见这块盘不按 `CC.EN` 复位计上电与非正常断电 `[推断]`。
- 多出的一次上电与一次非正常断电，与断电后那次没人看到的恢复尝试相符 `[推断]`：固件为它多做一次 PCIe 复位与控制器初始化，恢复失败后的重启前没有关机通知。
- 这些计数是转储模式初始化与恢复尝试的副作用，不是休眠失败的原因 `[推断]`：映像与文件头有效，被拒的命令在普通开机里也有。

### 休眠写盘与蓝屏转储的差别

| 方面 | 蓝屏转储 | 休眠 | 依据 |
|---|---|---|---|
| 设备电源 | 不发电源 IRP，设备停在运行时的状态 | 先给设备发 S4 的电源 IRP；休眠路径上的设备不许断电 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfdevice/ne-wdfdevice-_wdf_power_device_state]`；`[网页: https://community.osr.com/t/pnp-power-request-flow-in-hibernation-and-crash-dump-case/51570]` |
| NVMe 控制器 | 由转储栈直接接管 | `stornvme` 在关机与休眠时把 `CC.SHN` 置 1，等 `CSTS.SHST` 变成 2；本板的 `rk3588nvme` 是同一个二进制，做法相同 `[推断]` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/design\/component-guidelines/power-management-for-storage-hardware-devices-nvme]` |
| 写盘驱动 | `dump_` 前缀的端口与小端口副本 | 同一组二进制，`hiber_` 前缀，休眠时现载入 | 开发板实测（`dump_` 前缀）；`nt!PopAllocateHiberContext` 的反汇编 |
| 转储模式初始化次数 | 每次开机最多一次，在蓝屏时 | 休眠时两次（蓝屏转储栈预先初始化一次，`hiber_` 栈一次）；恢复时 `hiber_` 栈再一次 `[推断]` | 本节“补丁小端口只能做一次转储模式初始化” |
| 写完以后 | 重启 | 写文件头、关机 | `[网页: https://msuiche.com/posts/windows-11-arm64-hibernation/]` |

### nvmedisk 的角色

- `nvmedisk.sys`（10.0.26100.8521）是系统自带的 NVMe 磁盘类驱动：字符串有 `NVMe Disk` 与 `\Registry\Machine\System\NVMEDISK`，自己创建 `\Device\Harddisk%d`，不导入 `storport`。
- 开发板内核转储里它已载入，驱动对象下没有设备；系统盘由 `disk.sys` 管，`\Driver\disk` 下有一个设备，设备实例是 `SCSI\DISK&VEN_NVME&PROD_KINGSTON_SNV2S50…`。服务状态显示 Running 只说明驱动已载入。
- 转储栈的模块里没有它，它不参与休眠写盘（开发板实测，内核转储的模块表与 `!drvobj`）。

### 固件的 PCIe 电源对象与关机路径

| 事实 | 值 | 依据 |
|---|---|---|
| PCIe 的 ACPI 对象 | 只有 5 个根复合体 `PCI0`～`PCI4`，各带 `_PRT`、`_CRS`、`_OSC` 与两个资源设备；没有根口与插槽的子设备 | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Pcie.asl:11-145]`；`[参考: edk2-rock5t/port/ROCK5T/AcpiTables/Dsdt.asl:32]` |
| 电源资源与方法 | 没有 `_PR0`、`_PR3`、`_PS0`、`_PS3`、`_ON`、`_OFF`、`_S0W`，也没有带 `StorageD3Enable` 的 `_DSD` | 同上 |
| `_OSC` | 交给系统 PME、AER 与 PCIe 能力结构；热插拔、SHPC 与 LTR 不交 | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Pcie.asl:96-132]` |
| 固件的关机 | `ResetSystem` 的关机分支只发 PSCI `SYSTEM_OFF` | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Library/ResetSystemLib/ResetSystemLib.c:110-117]` |

- 系统没有 ACPI 手段在休眠时给硬盘断电，硬盘到不了 D3cold `[推断]`。多出来的那次上电与非正常断电不是 ACPI 断电造成的。
- Windows 关机时调 UEFI `ResetSystem` 还是直接调 PSCI，未查到；两条路都落到 BL31 的 `SYSTEM_OFF`。
- 提前断电解释不了现象 `[推断]`：关机不断电的固件下结果相同；文件头完整且校验和对应 `HIBR`。

### 修法

- 本项目范围内可做的规避：在 `HKLM\SYSTEM\CurrentControlSet\Control\CrashControl` 下新建 `REG_DWORD` 值 `ResumeCapable` = 0。`crashdmp` 载入休眠栈时读这个值（缺省 -1 按驱动能力判断，1 强制可恢复，0 强制不可恢复）；不可恢复时 `nt!PopSaveHiberContext` 不调 `IoNotifyDump(1)`，并记下不做多阶段恢复的原因，恢复改为由 `winresume` 读入整份映像，内核不再在恢复中初始化 `hiber_` 栈。依据：`crashdmp.sys` 与 `nt!PopSaveHiberContext` 的反汇编。
- 改动位置：系统注册表一个值，可由安装脚本写入；改回时删除该值。本文件不改任何设置。实验 3 验证过：这个值绕过了 `0x00040049`，但恢复随后止于“恢复止于 NVMe 控制器的中断风暴”一节的问题，单靠它不能开休眠。
- 风险：恢复由 `winresume` 读入全部页面，恢复变慢；休眠时不再预先初始化蓝屏转储栈，恢复后第一次蓝屏转储自行初始化（第一次，可以成功）。补丁小端口的缺陷仍在：同一次开机里第二次转储模式初始化（例如转储失败后系统改写小转储重试）仍会失败。
- 根本的修法在补丁小端口：每次转储模式 `HwFindAdapter` 都重新占用静态缓冲区，或在转储模式下释放它。小端口是第三方二进制，不在本项目范围。

### 恢复止于 NVMe 控制器的中断风暴

`ResumeCapable` = 0 之后，恢复不再以 `0x00040049` 失败，内核能够恢复运行，但设备唤醒走不完。开发板读到的事实如下：

| 读取项 | 读到的 | 结论 |
|---|---|---|
| Linkr 截屏 | 固件画面上的加载动画约 30 秒，画面变暗约 2 分钟，然后蓝屏 `DPC_WATCHDOG_VIOLATION (0x133)` | 内核已恢复运行，蓝屏能够显示并写转储 |
| `!poaction` | 动作是休眠，设备状态 `Waking: TRUE`，`Non-Paged, PnP` 一级 38/40 | 停在唤醒设备的广播里 |
| `!irp` | D0 请求停在 `\Driver\rk3588nvme`，设备 `PCI\VEN_2646&DEV_501D&SUBSYS_501D2646&REV_00` | 没有完成的是 NVMe 控制器 |
| `!thread` | 电源工作线程在 `nt!PopWakeDevice` 等了 2 分 0 秒 | 与看门狗周期相同 |
| `!intstats /w` | `IRQ(GSIV) 0x11f`，ISR 在 `storport` 里，CPU 0 上 ISR 115955295 次，DPC 1 次 | 中断持续触发，每秒约 96 万次 |

- 补丁小端口的说明写过同一种形态：RK3588 上控制器不断发中断，驱动认为没有可处理的项，什么也不做，无限循环；补丁在连续 10 次这样的中断之后排一个 DPC 去写门铃寄存器 `[参考: edk2-rock5t/win/downloads/storage_fix/readme.md]`。这次 DPC 只有 1 次，中断没有停，这个补救没有解决恢复时的情况。
- 本板的 NVMe 走传统 PCIe 中断，电平一直有效就会一直进中断 `[参考: edk2-rock5t/win/downloads/storage_fix/readme.md]`。
- 已排除：固件把控制器留在启用状态、未处理的完成项让中断一直有效。开发板实测，退出固件时控制器是启用且就绪的（`CC.EN` = 1，`CSTS.RDY` = 1，`INTMS` = 0）；退出固件前按 NVMe 规范把它关掉（先落缓存，再清 `CC.EN`，两步都到位，之后 `CC` 与 `CSTS` 都是 0），恢复照样以 `0x133` 失败，形态不变：

  | 读取项 | 读到的 |
  |---|---|
  | Linkr 截屏 | 画面变暗约 2 分钟，然后蓝屏 `DPC_WATCHDOG_VIOLATION (0x133)` |
  | `!irp` | D0 请求仍停在 `\Driver\rk3588nvme`，电源工作线程等了 1 分 59 秒 |
  | `!intstats /w` | `IRQ(GSIV) 0x11f`，`storport!RaidpAdapterInterruptRoutine`，CPU 0 上 ISR 87352202 次，DPC 970 次 |

  因此中断风暴不来自固件留下的控制器状态，起点在恢复以后：小端口的 D0 处理重新启用控制器之后，或者与控制器状态无关的中断线电平。区分这两种要在恢复过程中读控制器寄存器与中断控制器的状态，需要内核调试器。
- GPU 驱动排在后面一级，还没有等到 D0，因此这条路径上没有验证过 GPU 的恢复。
- 小端口没有公开源码：`worproject/Rockchip-Windows-Drivers` 的 `drivers/storage_fix` 只有 `stornvme.sys`、`storahci.sys`、说明与注册表文件，`drivers/` 下没有存储小端口的源码 `[网页: https://github.com/worproject/Rockchip-Windows-Drivers/tree/master/drivers/storage_fix]`。它是微软 `stornvme.sys` 的改版，作者 Doug Cook。
- 上面"已排除"一条的做法写在 [testing.md](testing.md) 的"退出固件前静默 NVMe 控制器的实验"：用一次性启动项在退出固件前读或关闭 NVMe 控制器，再做一次真休眠恢复。

### 假设与上板分辨实验

按可能性从高到低排。实验写在 [testing.md](testing.md) 的“休眠恢复的分辨实验”，按代价从低到高编号。

1. 断电后先进了一次 Windows 恢复，恢复时第二次初始化 `hiber_` 小端口副本失败，蓝屏转储又因 `dump_` 副本已初始化过一次而失败。实验 2 证实了前半：恢复之前文件头是 `HIBR`、进度是 0，恢复之后才变成 `WAKE` 与 `0x00040049`。这次恢复没有显示蓝屏，直接复位。实验 3 证实了规避：`ResumeCapable` = 0 时不再出现 `0x00040049`。
2. 被拒的管理命令是 Identify `CNS 06h` `[实测]`。实验 1 在 Armbian 里直接发这条命令：`CNS 01h` 成功；`CNS 06h` 不论 `NSID` 为 `0xFFFFFFFF` 还是 0，都返回状态 `0x2002`（Invalid Field in Command，带不重试位），硬盘错误日志各多一条，状态与休眠一轮多出的两条相同。这条命令每次初始化控制器都发，休眠多出的两条来自两次转储模式初始化。它只解释错误计数，与恢复失败无关。
3. 已排除：问题在休眠这一次内部。实验 2 在恢复之前读到的是 `HIBR` 与 0。
4. 已排除：ACPI 让系统在休眠时给硬盘断电（固件没有对应对象）；写盘中途被提前断电（文件头完整）；硬盘写缓存丢数据（关掉写缓存后结果相同）；写固件变量失败（失败那一刻 `BugCheckProgress` 仍然写出）；收尾时盘不可用或补丁的 DMA 一致性问题读到旧完成项（失败的是转储栈启动的第一步，不在写完以后）。

一次真休眠与一次普通关机的对照已做过，两轮都是“Armbian 读计数 → 进 Windows → 断电 → 按电源键 → Armbian 读计数”，只换断电方式：

| 读取项 | 读到的 | 结论 |
|---|---|---|
| 硬盘错误日志 | 休眠一轮多两条管理队列的 `Invalid Field in Command`，最新一条 `CmdId` 为 `0x0004` | 计数的解释见“硬盘计数的对照” |
| `DumpStack.log` 与 `DumpStack.log.tmp` | 休眠后 `DumpStack.log` 仍是上一次蓝屏转储的记录，`DumpStack.log.tmp` 不是转储记录 | 失败那一次没有写成日志 |
| 固件变量 | `BugCheckProgress` 休眠后为 `0x00040049`，普通关机后回到 0 | 失败那一刻写固件变量正常 |

## 系统的规则

| 规则 | 条件 | 系统的行为 | 依据 |
|---|---|---|---|
| 睡眠状态被禁的原因有码 | `powercfg /a` | 只报原因码与受影响的状态位，公开头文件里没有“图形”这一条的判定条件 | 开发板实测 |
| 休眠要开才有 | `HibernateEnabled` 为 0 | 写“尚未启用休眠”，不给其它原因 | 开发板实测 |
| 休眠文件占内存的比例 | 开启休眠 | 约内存的 40% | 开发板实测 |
| 快速启动跟着休眠走 | 开启休眠 | 缺省同时打开快速启动，普通关机变成混合休眠 | 开发板实测；`[推断]` |
| 休眠恢复是一次普通开机 | 从休眠恢复 | 按 `BootOrder` 启动；不设一次性启动项就进 Armbian | 开发板实测 |
| 休眠断电后最终进 Armbian | 设了一次性从 Windows 启动后休眠断电 | 按电源键后最终进 Armbian。一次性启动项可能是被一次失败的恢复用掉，不是断电时丢失 | 开发板实测；原因 `[推断]` |

## 本板相关的事实

| 事实 | 值 | 依据 |
|---|---|---|
| 启动盘 | NVMe，`IsBoot` 与 `IsSystem` 都为真 | 开发板实测 |
| 系统盘剩余空间 | 约 185 GB，够放休眠文件 | 开发板实测 |
| 快速启动 | `HiberbootEnabled = 0` | 开发板实测 |
| 可见内存 | 约 12 GiB；休眠文件按内存 40% 估约 5 GB，未实测 | 开发板实测；`[推断]` |

## 未核实的事项

- Windows ARM64 是否支持 S3。
- `ResumeCapable` = 0 时文件头 `0x288` 仍读到 0，`0x284` 读到 2，哪一个是不做多阶段恢复的原因。
- NVMe 控制器恢复时中断一直触发的原因：在小端口、固件留下的控制器状态还是中断的配置。
- 这块盘拒绝的是哪一条管理命令；Windows 一侧的命令号怎样编排，`0x0004` 对应哪一条。
- 转储模式下的 I/O 队列创建等命令；休眠写完以后是否发 `SRB_FUNCTION_SHUTDOWN` 让小端口写 `CC.SHN`。
- 内核在休眠时为什么把休眠文件扩到 12844314624 字节。
- `BugCheckCode` 变量后 4 字节的含义。
- Windows 关机走 UEFI `ResetSystem` 还是直接调 PSCI。
