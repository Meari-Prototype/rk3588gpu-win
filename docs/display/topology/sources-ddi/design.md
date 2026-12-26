# 显示源与 DDI 挂接的设计

- 文档号：`DSP-TOP-SRC`。

本文件写显示上下文的建立与销毁、启动接管与停止交还的顺序、显示 DDI 的挂接与开关。

## 概述

`RKG_DISP` 是显示功能的上下文。`RkgDispCreate` 在 `StartDevice` 解析完 ACPI 资源之后建立它：读显示开关，分配并清零上下文，映射 VOP2 与 Gamma 窗口，初始化两把锁与链路记录，写 `PortMask`，再调 `RkgDispStart`。`RkgDispDestroy` 在 `StopDevice` 与 `RemoveDevice` 时按相反顺序释放。

`PortMask` 是源数与子设备数的唯一依据：`GpuDisplay` = 1 时含第一个口，`Hdmi1Port` = 1 时再含第二个口。`Src[0].ScanPa` 由接管写入固件扫描地址；`RkgDispCounts` 只在扫描地址可用时报告源 0。

## DSP-TOP-SRC-CTX 显示上下文与窗口映射

### 触发条件

当 `GpuDisplay` 或 `Vop2Irq` 任一非 0 时，`StartDevice` 在映射 GPU 寄存器之后调 `RkgDispCreate`。两个开关都为 0 时不建立上下文：不分配、不映射、不记日志，`Dev->Disp` 保持 `NULL`。

### 流程

1. 分配 `RKG_DISP`，写入 `GpuDisplay`、`Vop2Irq`。
2. 读开关：`Hdmi1Port`、`HwCursor`、`Port0PowerOff`、`GammaLut`、`HdmiMaxPixelKhz`、`Port0ScdcWatch`、`ScdcGraceMs`、`DeepColor`、`Mpo`、`DeskCluster`。每个开关写一行启动日志，写明取值与来源（`default` 或 `registry`）。
3. 写 `PortMask`：`GpuDisplay` = 1 时置第一个口的位；`Hdmi1Port` = 1 时再置第二个口的位。
4. 初始化 `Disp->Lock` 与每口的 `DdcLock`，写链路记录初值，初始化热插拔线程的停止事件。
5. 取窗口地址：`device.c` 解析 ACPI 资源后调 `RkgDispSetWinResources`，`RkgDispCalcWinFromRes` 决定是否采用。6 块或 7 块内存描述符时，VOP2、HDMI0/1、PHY0/1 取自资源，第 7 块是 Gamma 窗口；资源不合格时全部按固定地址。
6. 映射 VOP2；失败时释放上下文并返回错误。Gamma 窗口映射失败只关颜色功能，其余显示仍然工作。
7. 写 `Dev->Disp`，按 `FlipTrace` 决定是否分配翻页诊断的两份记录，最后调 `RkgDispStart`。

`RkgDispDestroy` 的顺序：

1. 停热插拔线程并等它退出。
2. 第二个口点亮过、复制开着或图层绑着时，记下关之前的待机状态，调 `RkgDispPort1Off`，再按 `RkgDispPort1StandbySettle` 处理待机回执。
3. 调 `RkgDispStop` 交还第一个口。
4. 关 VOP2 中断，清 `Dev->Disp`，排空已进入的 ISR，排空已排队的 DPC。
5. 再等一次第一个口的重写回线程；没退出时保留上下文并记泄漏。
6. 解映射 VOP2、Gamma、两个口的 HDMI 与 PHY 窗口、GRF、CRU，释放诊断记录与上下文。

### 并发与加锁

- IRQL：`RkgDispCreate`、`RkgDispDestroy` 在 PASSIVE。
- 持有的锁：建立与销毁时不持 `Disp->Lock`。销毁等线程退出时也不持，免得与线程要拿的锁反序。

## DSP-TOP-SRC-BOOT 启动接管与停止交还

### 触发条件

`RkgDispCreate` 映射好 VOP2 之后调 `RkgDispStart`。`StopDevice` 与 `RemoveDevice` 经 `RkgDispDestroy` 调 `RkgDispStop`。

### 流程

启动：

1. 不管 `Hdmi1Port` 都先调 `RkgDispPort1Preflight` 只读核对第二个口的上电前提；结果只影响第二个口。
2. 向系统查询开机画面信息，失败也继续接管。
3. 读 ESMART2 的 MST 与 VP2 的 `DSP_CTRL`，读 VP2 的四个时序寄存器，存进 `Disp->Post.Timing`。
4. 取第一个口的只读快照，作为停止时写回的基准。
5. 扫描地址不可用（0、大于等于 4 GiB、非页对齐）时不接管，记一行 `W`，`RkgDispCounts` 随后不报告源。
6. 记 `FwScanPa` 与 `Src[0].ScanPa`，按 `DeskCluster` 决定是否把第一个口的桌面窗口换到 CLUSTER2。
7. 按开机回执或回退设置源 0 的初始模式，叠硬件光标图层。
8. `PortMask` 含第二个口时，前提满足就调接上入口读 EDID、记连接态（不点亮，系统的第一次提交点亮）；不满足时留给热插拔线程。接管第一个口失败不影响这一步。
9. 起热插拔线程：`Hdmi1Port` = 1 或 `Port0Hotplug` = 1 时都起。

停止：

1. 停热插拔线程并等它退出。
2. 取消第一个口的重写回线程，最多等 5 秒。
3. 光标图层绑着时解绑，按快照写回它改过的项。
4. 关两个口的叠加窗口与 Gamma 表。
5. `FirstPortModeset` 非 0 时按快照写回第一个口的时序与窗口。
6. 按扫描地址交还：地址不是固件帧缓冲时写回并等 40 ms；写回没确认时置 `Dev->Leaked` 并保留可扫描内存段。

### 并发与加锁

- IRQL：PASSIVE。
- 持有的锁：不持 `Disp->Lock`。第 4 步关 Gamma 表时借一次 `Disp->Lock`，此时两条线程都已退出。
- 顺序：两条线程都会改共享寄存器并各发 `CFG_DONE`，因此必须先停它们，再写回与交还。

## DSP-TOP-SRC-HOOK 显示 DDI 挂接与开关

### 触发条件

`DriverEntry` 在调 `DxgkInitialize` 之前调 `RkgDispWantedAtLoad`。DDI 表在这一刻固定，之后改注册表要重载驱动。

### 流程

1. 读 `Parameters\GpuDisplay`，读不到时按 1。
2. 读 `SystemStartOptions`：带启动标记 `RKGPUDISPLAY` 时按 1，只管这一次开机。
3. 结果存进 `RkgDispLoadGpuDisplay`，`StartDevice` 经 `RkgDispGpuDisplayAtLoad` 取同一份值。
4. 读 `Parameters` 时同时取 `FlipTrace`。
5. `GpuDisplay` = 1 时挂 27 项显示 DDI（24 个无条件项，缺省再加 `SetTimingsFromVidPn` 与两个连接变化 DDI；`PostComp`、`PeriodicFrame` 缺省关，对应的三个条件项不挂。`SetTimings` 写 0 时 `SetTimingsFromVidPn` 与两个连接变化 DDI 都不挂，共 24 项），并写一行 `ddi: display DDIs hooked`。`GpuDisplay` = 0 时表与改动前逐项相同。
6. `RkgDispCounts` 在 `StartDevice` 报告源数与子设备数：扫描地址可用时报告源 0，`PortMask` 含第二个口时报告 2 个源；子设备数由 `RkgDispCalcChildTable` 按 `PortMask` 算，与子设备查询同一口径。

`dispout_core.c` 里读 `Parameters` 下的值都经 `RkgDispReadParam`（打开键、按 `REG_DWORD` 查询、关键）。`StartDevice` 读的显示开关经 `RkgDispReadSwitchKind`，按种类换算（纯函数 `RkgDispCalcSwitchValue`）：

| 种类 | 换算 | 开关 |
|---|---|---|
| 开与关 | 非 0 记 1 | `Hdmi1Port`、`HwCursor`、`Port0PowerOff`、`GammaLut`、`ColorTransform`、`Port0ScdcWatch`、`DeepColor`、`Displayable` |
| 原值 | 原样取 | `ScdcGraceMs`、`WireFormat`、`HdrCaps`、`Mpo`、`DeskCluster`、`FlipRejectOnce` |
| 像素时钟 | 0 取缺省，其余夹到 [25000, 600000] kHz | `HdmiMaxPixelKhz` |

- 值没写时取缺省，不写日志。
- 读失败（键打不开、类型不是 `REG_DWORD`）时取缺省，并写一行 `disp: Parameters\<名字> read failed (0x<状态码>; want a REG_DWORD): using the default <值>`。

### 并发与加锁

- IRQL：PASSIVE。
- 持有的锁：不持锁。`RkgDispLoadGpuDisplay` 只在 `DriverEntry` 写一次，之后只读。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 显示初始化失败只降级 | 当显示初始化失败时，渲染路径仍要能工作。因此记一行 `W`，`Dev->Disp` 保持 `NULL`，`StartDevice` 不返回错误。 | 让 `StartDevice` 因显示失败而失败 | `driver/dispout_core.c` 的 `RkgDispCreate` |
| `GpuDisplay` 在 `DriverEntry` 决定 | DDI 表在 `DxgkInitialize` 之前固定。`StartDevice` 再读一次注册表会与表的口径不同，出现挂接了 DDI 却没有上下文的状态。因此只读一次并记进 `RkgDispLoadGpuDisplay`。 | 在 `StartDevice` 再读 `Parameters\GpuDisplay` | `driver/ddi.c` 的 `DriverEntry`；`driver/dispout_core.c` 的 `RkgDispWantedAtLoad` |
| 两个开关都为 0 时不建上下文 | 当只做渲染时，显示侧不应访问寄存器或占内存。因此直接返回，不分配、不映射、不记日志。 | 建一个空上下文，各入口再判开关 | `driver/dispout_core.c` 的 `RkgDispCreate` |
| 显示窗口优先取 ACPI 资源，不合格时回固定地址 | 当固件给出的窗口地址与固定地址不同时，按固定地址访问会读到别的块。因此用 `_CRS` 的资源；资源个数、类型或长度不合格时记一行 `W` 并回到固定地址。 | 只用固定地址 | `driver/device.c` 的 `GpuParseResources`；`driver/dispout_regs.h` 的 `RkgDispCalcWinFromRes` |
| 第一个口只读接管 | 固件已经点好第一个口，驱动只需记下扫描地址与时序。写回只走 `RkgDispSwitchScanBase` 一个写点。 | 接管时重写第一个口的时序 | `driver/dispout_core.c` 的 `RkgDispStart` |
| 扫描地址不可用时不报告源 | 当 MST 为 0、超出 4 GiB 或非页对齐时，系统获得的源没有可扫描的地址，提交会失败。因此按未接管处理，源数报告 0。 | 仍然报告源，让第一次提交失败 | `driver/dispout_core.c` 的 `RkgDispCounts` |
| 先接管第一个口，再动第二个口 | 当第二个口点亮失败时，第一个口必须正常工作。因此第二个口的失败只记一行 `W`。 | 两个口一起点亮，任一失败就整体失败 | `driver/dispout_core.c` 的 `RkgDispStart` |
| 停止时先停两条线程 | 热插拔线程与重写回线程都改共享寄存器并各发 `CFG_DONE`。写回与交还的 `CFG_DONE` 与它们并行会让两个写入方交错。因此先停线程并等退出。 | 直接写回，靠锁互斥 | `driver/dispout_core.c` 的 `RkgDispStop` |
| 写回没确认时保留光圈映射与池 | 当写回没有确认时，VOP2 可能还在扫光圈段里的缓冲。释放后这块会分给别的分配。因此置 `Dev->Leaked`，保留光圈映射与池，重启才恢复。 | 仍然释放，让系统复用这块内存 | `driver/dispout_core.c` 的 `RkgDispStopHandover` |
| 第二个口待机没确认时再关一次 | 当关输出没等到待机回执时，VP1 可能还在取扫描缓冲。再关一次能救回多数情况；仍没确认才保留光圈段映射。关之前已在待机的那一类没有帧结束可等，不算泄漏。 | 第一次没确认就保留光圈段映射 | `driver/dispout_core.c` 的 `RkgDispPort1StandbySettle`；`driver/dispout_calc.c` 的 `RkgDispCalcPort1HoldAction` |
| 交还后等 40 ms | 影子语义下 VOP2 可能还在扫旧地址。等两帧再让调用者释放块，避免扫描已释放的内存。 | 写回确认后立即释放 | `driver/dispout_core.c` 的 `RkgDispStopHandover` |
