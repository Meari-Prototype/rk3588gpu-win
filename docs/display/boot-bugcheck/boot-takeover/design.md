# 接管开机画面的设计

本文件写开机画面信息的取法、回执与读回的分工、回退取值与设计选择。

## 时机与顺序

`RkgDispStart` 在完成开关与端口检查后按固定顺序执行（`driver/dispout_core.c`）：

0. 在这之前，建立显示上下文（`RkgDispCreate`）读完开关、映射好 VOP2 之后清掉固件留在 DP0 上的接口位：`DSP_IF_EN` 的 bit0 为 1 时清它，并提交 bit13:12 指的那个视频端口（接口位随该口的 `CFG_DONE` 生效）。固件把 DP0 接在 VP2 上时，DP0 会复制第一个口的画面；`DpPort` 为 0 时同样清。启动日志写一行清位前后的取值与提交值（`RkgDispCalcFwDpIfClear`，`driver/dispout_calc.c`）。
1. 调 `RkgDispPostAcquire` 取回执。
2. 读 ESMART2 的 MST、VP2 的 `DSP_CTRL` 与四个时序寄存器。
3. 判 MST 是否可用。不可用时只跳过第一个口的几步（下面第 4～6 步：记扫描地址、换窗、初始模式、光标），源 0 没有扫描地址，`RkgDispStart` 回 `STATUS_UNSUCCESSFUL`（调用方不据此让设备启动失败）。
4. 把 MST 记进 `FwScanPa` 与源 0 的扫描地址。
4a. 打开 `vop_mmu` 的分页并置就绪（`RkgDispIommuTakeover`，见下节"vop_mmu 的分页在接管时打开"）。失败只降级：分页关着，画面仍是固件画面。
4b. `DeskCluster` bit0 为 1 时把第一个口的桌面换到 CLUSTER2（`RkgDispPort0DeskSwitchTo`，MST 仍写 `FwScanPa`）。第 4a 步没有恒等窗口（桌面窗口被关掉）时跳过：换窗会按 `FwScanPa` 打开新窗口，那个地址没有表项。
5. 调 `RkgDispPostTakeoverMode` 选源 0 的初始模式。
6. 叠光标图层（`RkgDispCursorStart`）。
7. 第二个口在 `PortMask` 里且接着显示器时调接上入口（只读 EDID、记连接态，系统的第一次提交点亮它）；起热插拔线程；给音频驱动发一次第二个口的状态。这一步不看第 3 步的结果：`RkgDispCounts` 在 `PortMask` 含第二个口时照报 2 个源，目标 1 要能接上；`PortMask` 不含第二个口且接管失败时不报源。

系统只在 StartDevice 或 D0 电源状态允许驱动调用该回调 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkcb_acquire_post_display_ownership]。在其他状态下调用时，返回值没有约定。因此，取回执放在 StartDevice 里。选模式放在读回之后，回退才有读回值可用。

## vop_mmu 的分页在接管时打开

次序由纯函数 `RkgVopMmuCalcTakeoverOrder` 给出（`driver/vopmmu_calc.c`），驱动入口是 `RkgDispIommuTakeover`（`driver/dispout_core.c`）：

1. 建表（`RkgVopMmuTableBuild`）：固件窗口取快照里 `esmart2` 的几何（行距 × 高），取不到时取回执的几何；都取不到就没有恒等窗口。
2. 没有恒等窗口时先关第一个口的桌面窗口：那一笔之后 VOP2 只出背景色，不读任何缓冲。第一个口在出帧时等提交自清，关不上时一笔分页都不打开；不出帧（`RkgDispPort0NotScanning`，判定见[第一个口接管](../../scanout/port0-takeover/design.md)"接管时 VP2 是否出帧"）时提交位不会自清，只写影子寄存器、不等，VOP2 此时也不读缓冲。
3. 按两组读回的 `STATUS` 与 `DTE_ADDR` 决定发不发强制复位（`RkgVopMmuCalcForceReset`），再打开两组分页（先组 0 后组 1）。
4. 置认领标志，再把两组 `INT_MASK` 写 3（打开分页的表已把它们写成 0；标志先于中断）。
5. 置就绪。就绪只在这里置起：显示变体、`GpuDisplay` = 1 且接管成功三条同时成立。

开发板实测的读数：Windows 下固件交来两组 `DTE_ADDR` 0、`STATUS` `0x18`（分页关、空闲、重放缓冲空）、`INT_MASK` 0、`AUTO_GATING` `0x00000003`，因此不发强制复位；Armbian 下是 `0x19` 与 `0x30B`、`DTE_ADDR` `0xDE406000`，打开分页时出过一次页错误（`Page fault at 0x00000000e69d0800`），要靠恒等窗口避免。

打开分页的那一刻 VOP2 读到的每个地址都在表里：光圈的全部表项指向驱动哑页，驱动自管区（光标、3D 表、蓝屏缓冲）按各自第一次使用时映射，固件帧缓冲按 IOVA = 物理地址填表项。光标缓冲不在这里取：第 6 步的 `RkgDispCursorStart` 取 16 页并映射，失败只降级为软件光标、就绪保持 1；3D 表缓冲由 `RkgDispCtmCreate` 早先分配，在各自第一次装表时映射。

任何一步失败时已打开的组倒序关掉、已取的页全部还掉、就绪为 0，写一行 `E`；翻页与分配回到未就绪口径：缓冲留在系统内存光圈段、不经 `vop_mmu` 映射，与没有 `vop_mmu` 时相同。回退关闭也失败时不还表：那一组可能还按它读，表与缓冲按泄漏保留，同一设备不再建表直到重启。

## 回执与读回的分工

| 量 | 来源 | 用途 |
|---|---|---|
| 源 0 初始模式（宽、高、行距、格式） | 回执成功且宽度非 0 时取回执；否则取回退 | `Src[0].Mode` 与 `AcquireInfo`，供 VidPn 填第一个口的模式表 |
| 源 0 的扫描地址 | 接管读回的 ESMART2 MST | `Src[0].ScanPa`，翻页从它开始 |
| 停机交回的目标 | 接管读回的 ESMART2 MST | `FwScanPa`，交还时写回 |
| 目标号与 ACPI 号 | 回执原样 | 停机交回时报告给系统 |

当回执的物理地址与读回不一致时，两者不混用：模式取回执，扫描地址与停机交回仍取读回。日志写一行说明用了哪一份（`RkgDispPostTakeoverMode`，`driver/dispout_post.c`）。原因：VOP2 正在扫描的是读回的地址；按回执改写扫描地址，启动时就多一次模式切换。

`DisableAutoAcpiPostDeivce` 为 1 时本设备不是 POST 设备，回调返回宽度 0。长期 GPU 显示配置下开机时这个值为 0，`install-resident.ps1` 每次装包后把它写回 0。宽度 0 的回执对应装包换映像的那一次启动：`pnputil /add-driver /install` 期间值还是 1，dxgkrnl 的 `DpiAddDevice` 读它时本设备没被记成 POST 设备，`DpiAcquirePostDisplayOwnership` 走全 0 分支（判定见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#装包换映像那一次为什么不撤销)）。回退路径与回执路径一样是正常路径，不是错误路径。

## 回退取值

- 物理地址取 `FwScanPa`，即接管读回的 ESMART2 MST。
- 宽高取 VP2 的四个时序寄存器的读回，经 `RkgDispCalcSignalFromTiming` 换算（`driver/dispout_calc.c`）。
- 读回不合理（全 0 或有效区为 0）时，同一个函数返回 CEA-861 1920x1080。
- 行距等于宽 × 4，格式 `A8R8G8B8`，旋转 Identity。
- 日志的括号写清宽高来自 VP2 读回还是 CEA-861。

固定值 1920x1080 不可靠：固件可能按接着的显示器选择了别的分辨率。读回的是实际正在扫描的模式；读回不可用时才退到 CEA-861 值。

回退这条退路在宽度 0 时的适用性与局限：

- 适用：本驱动的源 0 初始模式、停机交回报告出去的几何、蓝屏与开机画面用的扫描地址都成立。开发板实测那次宽度 0 的启动里，回退给的是 `fb 0x00000000e74d0000 1920x1080 pitch 7680 A8R8G8B8 (VP2 readback timing)`，随后的 `commit: source 0 #1 1920x1080 stride 7680` 与桌面都正常。
- 局限：回退只解决"驱动自己知道该扫哪块缓冲"，不解决"系统把哪台适配器摆在 (0,0)"。宽度 0 那一次系统同时留着基本显示适配器（`ROOT\BASICDISPLAY\0000`，适配器 `00000000:0000BB01`）在 (0,0) 当主屏，本驱动的第一个口排在 (1920,0)。撤销它是 dxgkrnl 在适配器启动线程里按自己的 POST 设备记录做的事，驱动调不到（`DpiFdoStartAdapterThreadImpl`，见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#撤销回退的门)）。
- 不因此重试回调：回调的返回码在两种情况下都是 `STATUS_SUCCESS`，第二次调用得到的仍是同一份记录，且换映像那一次的记录要到设备重启时才会重记。开发板实测 `pnputil /restart-device "ACPI\RKCP3005\0"` 一次之后，`acquire` 行是 `w 1920 h 1080 pitch 7680 fmt 22 target 0`。

## 并发、IRQL 与加锁

- 两个函数只在 `RkgDispStart` 里调；`RkgDispStart` 只在 StartDevice 的 PASSIVE 上下文运行。
- 不获取 `Disp->Lock`。此刻 dxgkrnl 不会并发调显示 DDI，调用者已持 GPU 的锁。
- 回调本身在 PASSIVE 运行。`RkgDispPostTakeoverMode` 只写 `AcquireInfo`、`Src[0].Mode` 与日志；这些字段此时没有别的读者。
- 本模块不在 DIRQL 运行，不涉及非分页内存与自旋锁。

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Post.AcquireStatus` | 回调的返回码 | `RkgDispPostAcquire` 写；`RkgDispPostTakeoverMode` 与停机交回读 |
| `Disp->Post.AcquireInfo` | 回执原样；回退时改写为回退值 | 两个函数写；VidPn 与停机交回读 |
| `Disp->Src[0].Mode` | 源 0 的初始模式 | 本模块写；`CommitVidPn` 之后改写 |
| `Disp->Post.FwScanPa` | 接管读回的扫描地址 | 接管写；本模块只读 |
| `Disp->Post.Timing` | VP2 时序寄存器原文 | 接管写；本模块只读 |

## 前置条件与被依赖

- StartDevice 已经建好 `RKG_DISP` 并映射 VOP2；回调与设备句柄已经填进 `Dev->Iface` 与 `Dev->DxgkDeviceHandle`。
- 接管已经读回 `FwScanPa` 与 `Timing`，回退才有值可用。
- 系统允许在 StartDevice 或 D0 电源状态调用 acquire 回调 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkcb_acquire_post_display_ownership]。
- 被依赖：[VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）用 `AcquireInfo` 给第一个口填模式表；[停机交回](../stop-handback/README.md)（`DSP-BOOT-HAND`）用回执里的目标号、ACPI 号与固件帧缓冲信息报告给系统。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 回执失败只降级，不让 StartDevice 失败 | 当显示子功能失败时，GPU 渲染路径仍可用。因此按接管失败的同一口径降级，设备继续启动 | 回调失败就返回错误、设备启动失败 | 维护者决定 |
| 回执只决定模式，扫描地址取读回 | 当 VOP2 正在扫描读回的地址时，按回执改写扫描地址会在启动时多一次模式切换。因此扫描地址与停机交回都取读回 | 用回执的物理地址覆盖 `FwScanPa` | 代码：`RkgDispPostTakeoverMode`（`driver/dispout_post.c`） |
| 回退宽高取 VP2 读回，不写成固定值 | 固件可能按接着的显示器选择了别的分辨率。读回的是实际正在扫描的模式 | 固定 1920x1080、行距 7680 | 维护者决定 |
| 回执原文与选中的来源都记日志 | 当 `DisableAutoAcpiPostDeivce` 为 1 时，回执经常不可用，需要从日志判断用了回退还是回执 | 只记一行最终模式 | 代码：`RkgDispPostTakeoverMode`（`driver/dispout_post.c`） |
