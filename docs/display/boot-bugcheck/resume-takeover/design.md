# 休眠恢复后重新接管显示的设计

本文件写三类判定的依据、接管步骤与顺序、并发规则和设计选择。

## 时机

系统从休眠恢复时用 `DxgkDdiSetPowerState(D0)` 启动适配器，不经过 `StartDevice`。驱动在这个调用里可以取固件帧缓冲的信息 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/seamless-state-transitions-in-wddm-1-2-and-later]。

`RkgDxgkSetPowerState` 的 D0 分支按以下顺序执行（`driver/device.c`）：

1. 置“D0 期间不新开日志文件”。
2. 持 `CtlLock` 执行 GPU 的温重启或冷 bringup。
3. 放 `CtlLock`。
4. 调 `RkgDispAdapterPowerUp`。放在这里的原因：它要获取 `Disp->Lock`，而锁序禁止持 `CtlLock` 之后再获取它（锁序写在 `dispout.h` 的文件头）。
5. 清“不新开日志文件”，落盘。当 GPU 部分的调用返回成功时，记 GPU 频率（`GpuClockLogActual`）。

第 4 步与第 2 步是否成功无关：GPU 温重启失败时，显示仍然要恢复。

D3 分支先关目标 2（DP）的输出并给 DP0 控制器下电（`RkgDispDpOutputStop`，不写 DPCD D3、不发 AUX），再记一行 `power D3: adapter went through D3, ...`；两个 HDMI 口不访问显示寄存器，也不关它们的电源：适配器 D3 只给 GPU 断电（PD_GPU 温断电或冷拆除，`driver/device.c`），GPU0 的 ACPI 设备不定义 `_PS0`/`_PS3`（`acpi/gpu0-ssdt.asl`），系统给适配器发 D3 时不经 ACPI 关 PD_VOP，VOP2 的寄存器保持。回到 D0 不重新点亮目标 2，等下一次含它的提交。整机断电（休眠 S4 唤醒、冷启动）时寄存器全部丢失，固件 GOP 重新初始化 VOP2：第一个口被重编、扫描地址改成固件帧缓冲，固件没有改写的寄存器（第二个口、层序、光标与叠加窗口、Gamma）回到复位值。

### 两条回到 D0 的路径

显示恢复的实现 `RkgDispAdapterPowerUpBody` 挂在适配器的 D0 上。走到它的调用点有两个，判定与恢复的动作相同，日志的来由都是 `power D0`；区别只在是否先把全部源置为不可见（参数 `Hide`）：

| 路径 | 调用点 | 触发 |
|---|---|---|
| 系统休眠恢复 | `RkgDxgkSetPowerState` 的 D0 分支，GPU 部分之后，调 `RkgDispAdapterPowerUp`（`Hide` = TRUE）（`driver/device.c`） | 系统从睡眠或休眠唤醒 |
| 电源循环测试 | `RkgPowerCycleTest` 放掉 `CtlLock` 之后，调 `RkgDispAdapterPowerUpBody`，`Hide` = FALSE（`driver/device.c`） | 诊断类 Escape `0x813`（温冷两种模式），`PowerCycleTest` 为 1 |

- 第二条路径的来由：测试入口只调 GPU 的温断电 `GpuPowerSuspendLocked` 与温重启 `GpuWarmResumeLocked`，不经过 `RkgDxgkSetPowerState`，显示侧的扫描地址与时序在整轮里没有人核对。测试入口模拟的正是 D3 → D0 这一段，回到 D0 之后经过同一个入口，`disp.resume: power D0: scan …` 一行就是路径经过的证据。
- 入口按读回判定：硬件没被改写时判 `unchanged`，不写扫描地址与时序寄存器，只重设垂直同步中断与热插拔检测；重设中断那一步写 VP0～VP3 的 `INT_EN` 并清 `INT_CLR`（`RkgDispIrqRearm`，`driver/dispout_irq.c`），地址与时序寄存器原值不动。温循环的那一行日志回答的是"路径经过"，不是"硬件被改写"。
- 第二条路径不置隐藏：系统不知道发生过恢复，之后不会调 `SetVidPnSourceVisibility(TRUE)`，置隐藏会让桌面一直黑屏；置为不可见要靠系统随后置回可见 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/plug-and-play--pnp--start-and-stop-cases.md:61]。
- 两个调用点都在放 `CtlLock` 之后。入口要取 `Disp->Lock`，锁序禁止持 `CtlLock` 再取它（见"并发、IRQL 与加锁"）。
- 与 GPU 部分是否成功无关，与 D0 分支的同一条规则一致。温冷两种模式都经过这条路径。

## 判定的输入

| 输入 | 来源 | 用途 |
|---|---|---|
| 第一个口的扫描地址 | `RkgDispReadBase` 读第一个口当前桌面窗口（ESMART2 或 CLUSTER2，按桌面记录）的扫描地址寄存器 | 与 `FwScanPa`、当前主表面地址比较 |
| 四个 VP2 时序寄存器 | 直接读 VOP2 主窗 | 与已应用模式的期望值比较；没有换过模式时与开机读回的 `Timing` 比较 |
| VP2 的 `DSP_CTRL` standby 位 | 直接读 VOP2 主窗 | 第一个口被固件停了也算改写 |
| 第二个口的使能 | VP1（复制时 VP2）的 standby 位 | 判断第二个口有没有关 |
| 当前主表面地址 | 传入目标 0 的源最近一次翻页记下的主表面（`RKG_DISP.Flip.MainBuf`，`RkgDispMainBufPa`；与恢复写进窗口的是同一块） | 扫描地址读回不是它时判改写 |
| 接管时的固件帧缓冲 | `Disp->Post.FwScanPa` | 判“固件把第一个口改回自己的缓冲” |
| 回执 | `DxgkCbAcquirePostDisplayOwnership`，在取 `Disp->Lock` 之前调（本模块持这把锁时不调 dxgkrnl 的回调） | 只写日志。状态失败或宽度为 0 时写回退 |

判定是纯函数 `RkgDispCalcResumeClass`（`driver/dispout_calc.c`），返回位图：

| 位 | 条件 |
|---|---|
| `RKG_DISP_RESUME_PORT0` | 第一个口按开关应当出图（驱动管它、子设备没有关、目标 0 有源），且满足三条之一：有主表面而扫描地址读回不是它（固件帧缓冲、0 或别的地址，`RkgDispCalcResumeScanState`）；时序与已应用模式不同；VP2 在待机 |
| `RKG_DISP_RESUME_PORT1` | 第二个口按连接态与生效模式应当出图，而硬件没有使能 |

位图可以同时有两位。位图全 0 是“未变”，此时只重设中断与热插拔，不动扫描地址与时序寄存器。

还没有主表面（这个源没有翻页记过）时不按扫描地址判：没有可写的目标。

## 接管步骤

入口先做三件事（都在 `Disp->Lock` 里）：

1. 按 WDK 把全部源置为不可见：回到 D0 时驱动要把活动目标的源可见性置为 FALSE，口仍然输出时序、只出黑色，系统渲染出第一帧之后调 `SetVidPnSourceVisibility(TRUE)` 打开 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/plug-and-play--pnp--start-and-stop-cases.md:61]。记录在重放之前改（`RkgDispSourcesHideRecord`），重放按隐藏写窗口表的使能位；放锁之后关每个源接着的口的平面（`RkgDispSourcesHideApply`）。两个测试入口（电源循环测试 Escape `0x813` 与模拟入口 Escape `0x814`）不做这一步：那两次系统不知道发生过恢复，不会再调可见性。
2. 丢掉 VOP2 访问层的软件寄存器缓存（`RkgDispVop2CacheDrop`）：整机断电时固件重编过寄存器，缓存里的值已不是硬件的值，此后的读改写从硬件重新取。参考在停用与转储寄存器之前同样整段丢弃缓存 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:943、:2217]。只经过适配器 D3 时寄存器保持，重新取到的值与缓存原值相同。
3. 读回、判定，再按下面各口的步骤写。

第一个口：

1. 时序不同或 VP2 在待机，且 `Port0AppliedValid` 非 0：把 `PortPowerOff[0]` 记成 1，调 `RkgDispPortPowerOn`。端口 0 的恢复表是“核对 → 换模式六步 → 重写桌面窗口”，六步失败时表自己按快照写回（`driver/dispout_mode.c`）。六步的第 6 步只关窗口、记待写描述，最后一步按描述与最近一次翻页的主表面重写桌面窗口（`RkgDispPowerScan` → `RkgDispDeskRewrite`，与下面第 2 条同一个函数），不等下一次翻页。整次没有恢复回来时把 `PortPowerOff[0]` 记回 1 并置 `PortResumeRetry[0]`，见“与子设备 D0 的幂等关系”。经过六步的原因有两种：固件换了时序；固件把 VP2 停进待机。六步里的 program 一步清 `DSP_CTRL` 的 standby 位，只换扫描地址清不掉。
2. 时序相同且 VP2 不在待机：桌面窗口按软件状态重写（`RkgDispResumeDeskTable` → `RkgDispDeskRewrite`，`driver/dispout_flip.c`）。缓冲取传入这个口的源最近一次翻页记下的主表面（`RKG_DISP.Flip.MainBuf`：地址、所属提交号与分配记录的宽高、行距、整面长度、布局与格式），写法与翻页同一个判定（`RkgDispCalcDeskFlipPlan`）：
   - 配得上待写描述（`Port0Win`）时写整张表（格式、AFBC、几何、使能与地址），与翻页、换模式同一个写表函数，与地址同一笔 `CFG_DONE`，再轮询读回确认（`RkgDispSwitchDesk` → `RkgDispVop2Settle`）。随后按“上电”事件重装 Gamma 与 3D 表（`RkgDispColorEvent`）。
   - 窗口归固件（`FirstPortModeset` 为 0）时只写地址；读回已等于主表面时不写。
   - 配不上描述（缓冲属于更早的提交、宽高不等、长度不够、AFBC 落在 Esmart 窗口上）时与翻页一样不写本口，原因写进日志，不改为扫描固件帧缓冲。
   参考在恢复时丢掉寄存器缓存，再经一次完整提交重写每个平面的整份状态 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:943、:2217、:1247-1490]：固件可能复位了窗口而保留时序，只写地址打不开被关掉的窗口，也恢复不了格式与 AFBC 设置。日志一行 `disp.resume: <tag>: port 0 timing unchanged, desktop window <rewritten and settled|NOT rewritten>: main 0x… -> target 0x… (scan 0x…): <结论或原因>`，`scan` 取写完之后的读回。
3. 时序不同或 VP2 在待机，但 `Port0AppliedValid` 为 0：没有可重编的目标模式，一笔不写，留给下一次 Commit。

时序相同时只重写窗口一层，不重放视频端口一层（`DSP_CTRL` 的输出模式、抖动与 R2Y 位，`DSP_BG`、`POST_*`、`BG_MIX`）与层序（`OVL_LAYER_SEL`、`OVL_PORT_SEL`、`OVL_CTRL`）：只经过适配器 D3 时它们保持；整机断电后固件按同一时序重编时哪些格不同，要由开发板对照决定。多平面叠加的层序（桌面在叠加窗口之上，见[图层池](../../mpo/layer-pool/design.md#层序计划)）也不在这里重放：层序回到固件值而桌面记录仍是 Cluster 窗口时，图层池按层序现值判出叠加窗口不在桌面之下，本口少报叠加平面，不会把叠加窗口放到桌面之上。

第二个口：

1. 扰码状态按初值重置：回退开关 `HdmiMaxPixelKhz` 放得出 340 000 kHz 以上时记“未知”，否则记“关”（纯函数 `RkgDispCalcPort1LinkStateInit`，与设备启动同一份初值）。固件动过这一口，源端的 `SCRAMB_CONFIG0` 读不回来，显示器的 SCDC 也可能留着上一次的配置（`RkgDispAdapterPowerUp`，`driver/dispout_resume.c`）。
2. 把 `PortPowerOff[1]` 记成 1，调 `RkgDispPortPowerOn`。本驱动的 VP1 点亮记录还在（`RkgDispVpLit(1)` 为真），恢复表带 `RKG_DISP_PWR_F_LIT`：先执行端口 1 关停的五步（关链路、关图层、撤回 VP1、PHY1 复位、恢复 TX_ON），再核对、按 `Port1Applied` 重做点亮（失败按 1080p60 再试一次）、绑图层、写扫描地址（`RkgDispCalcPowerSteps`、`driver/dispout_mode.c` 的 `RkgDispPortPower`）。

- 先执行关停的原因：撤回 VP1 才把 `DSP_IF_EN` 的 hdmi1 位写回进入前值。不撤回时，完整前提核对把本驱动自己置的这一位读成“固件在用 hdmi1”；换模式那一路识别这一位（VP1 由本驱动点着时不判 `hdmi1_free`），恢复这一路不识别。开发板实测：扩展模式下第二个口为 4K60 时模拟恢复点不亮，核对行报 `hdmi1_free 0x00060028 miss`，最后一行报 `ports lit=0x1 wanted=0x3`。另一项开发板实测为 1080p60 的模拟恢复通过，判定只有“第一个口被改写”（`after=0x1`），第二个口没有经过这一路；当时开发板常驻复制模式，模拟入口在复制模式下跳过第二个口的待机 [推断]。
- 关停五步里的关链路此时多半遇到本口时钟已关（开发板实测 `cmu_status 0x25a`）：扰码状态已是“未知”，一笔不写、不写 E 行，留给接着的点亮按“未知”写源端与显示器（4K60 写开扰码的全套，1080p60 关源端扰码并清显示器 `0x20`）。
- 恢复途中热插拔线程的守护那一拍也会遇到本口时钟关着，它跳过这一拍、不写 E 行，见[热插拔 › 守护第二个口的 SCDC](../../monitors/hotplug/design.md#DSP-MON-HPD-WATCH%20SCDC%20守护)（`DSP-MON-HPD`）。

第二个口没有被判为丢失、仍在出帧且桌面已绑时，它的桌面窗口同样按软件状态重写（`RkgDispDeskRewrite`，描述取 `Port1Win`），并重装 Gamma 与 3D 表、重放叠加池与光标图层：缓存已丢，窗口寄存器可能已被固件改过。

第一个口的寄存器被重写过、且这一口没有记成关着时，叠加池与光标图层按软件状态重放（`RkgDispResumeLayers`）：本口的叠加窗口按复位同一口径关掉，翻页记录与池启用记录清掉（`RkgDispMpoPortReset`，经中断同步），本驱动启用过的叠加格再按池启用一次（一次性写，窗口仍关着，下一次多平面翻页写整张表打开）；光标图层绑着时先撤回再绑（`RkgDispCursorLayerUnbind`、`RkgDispCursorLayerBind`），再按当前形状与位置写窗口（`RkgDispCursorPortRefresh`）。每口写一行 `disp.resume: <tag>: port <p> layers replayed: overlay pool …, cursor layer …`。然后放 `Disp->Lock`，调 `RkgDispIrqRearm` 重设垂直同步中断，调 `RkgDispHpdStart` 确保热插拔轮询在运行。

重设垂直同步中断：

- 条件：与设备启动时的中断初始化用同一个判定。`RkgDispIrqInit` 与 `RkgDispIrqRearm` 都按纯函数 `RkgDispCalcIrqSetup`（`driver/dispout_calc.c`）决定写不写：有显示上下文且 VOP2 已映射就写；没有上下文时不访问寄存器、不记日志；有上下文而没有映射时不写，记一行原因。判定不看 `GpuDisplay` 与 `Vop2Irq` 各自的取值。
- `GpuDisplay` 为 0 而 `Vop2Irq` 非 0 时，入口不做接管与热插拔（见“前置条件与被依赖”），但仍做这一步：这种配置下设备启动同样打开了 `FS_FIELD`。
- 原因：翻页确认依赖 `FS_FIELD` 中断，设备启动时只要有显示上下文就打开它；固件在电源循环中改过 `INT_EN` 而恢复时不重设，翻页就等不到确认，只设 `Vop2Irq` 时中断计数停止增长。
- 做法：先屏蔽 VP0～VP3 的已知中断位并清 pending，SYS0/SYS1 两组系统中断（总线错误等，与 VP 中断共用一根中断线）的全部位同样屏蔽并清（`RkgDispIrqMaskAll`），屏蔽前的读数写进 `disp.irq: re-arm: …` 一行；再按 `IrqEnable` 镜像写回。镜像有 `FS_FIELD`（系统经 `ControlInterrupt` 开着垂直同步中断）时开 VP2；另有第二个口的位时再开 VP1；镜像没有 `FS_FIELD` 时两个口都保持屏蔽。要开哪几个口由纯函数 `RkgDispCalcIrqRearmPorts` 决定（`driver/dispout_calc.c`）。
- 镜像不改。原因：系统恢复后不重发 `ControlInterrupt`，镜像记的就是系统上一次设下的状态。设备启动用的 `RkgDispIrqInit` 把镜像强置为开，用在这里时，系统关着垂直同步中断驱动仍会上报。
- 细节见[垂直同步中断的设计](../../scanout/vsync/design.md)（`DSP-SCAN-VSYNC`）。

## vop_mmu 分页的恢复

判定之后、写第一个口的窗口之前，入口调 `RkgDispResumeIommu`（`driver/dispout_resume.c`）：先恢复分页，再按上面的分类重写桌面。理由：分页没开而桌面窗口还按光圈 IOVA 写的中间态不能出现；打开分页的那一刻 VOP2 读到的每个地址都要在表里。

页表在非分页内存里，随休眠映像回来；两组可能仍开着（只经过适配器 D3 时电源域不掉电），也可能被固件复位。`RkgVopMmuRestorePlan` 读两组 `STATUS` 与 `DTE_ADDR`，`RkgVopMmuCalcResume` 逐组分类，`RkgVopMmuRestoreRun` 按 `RkgVopMmuCalcResumeOrder` 的步骤执行：

1. 逐组：分页位为 0 打开这一组；分页已开且 `DTE_ADDR` 与本驱动目录地址按 `[31:4]` 一致就保持；否则换这一组的目录。不先关再开：分页已开时窗口可能正扫光圈里的 IOVA。
2. 打开任何一组之前安排第一个口此刻读的地址：已在恒等窗口里不动；不在、也不与光圈或自管区重叠且在 4 GiB 以内，就把这一段补进表里（`RkgVopMmuIdentityAddBody`）；与光圈或自管区重叠、或越过 4 GiB，就先关第一个口的桌面窗口再打开。窗口长度取 `Port0Win` 的行距 × 高，取不到时取回执的几何；两个都取不到时按“先关桌面窗口”处理：补一页等于没补，剩下的部分照样没有表项。
3. 两组都保持时不关桌面窗口：那个地址在光圈或自管区的已映射表项里，关窗口只会多黑一段。
4. 补表项或关窗口失败时不打开任何组，写一行 `W`；下一次适配器 D0 重做同一套判定。某一组打开或换目录失败时，它之前的组保持新状态，写 `E`。
5. 逐组写完之后按上面的分类重写桌面（地址是主表面的光圈 IOVA）。若分页恢复时关过第一个口的桌面窗口、而显示判定是"未变"（`RkgDispCalcResumeClass` 为 0），上面的分类不会写桌面，恢复函数据它的返回值补一次桌面重写（按最近一次翻页的主表面）：不补则屏上停在背景色，要等到下一次翻页。

`INT_MASK`：保持的组不动；有组被打开或换目录时，打开表的第 6 步已把两组写成 0，`RkgVopMmuRestoreRun` 在写完一组之后把两组写回 3。认领标志在开机接管时置起、交回时才清，恢复时它仍是 1；"标志先于写 3"的次序照旧成立。不写 3 的话页错误不再上报，画面停在故障态也没有风暴保护。

## 与子设备 D0 的幂等关系

系统在适配器 D0 之后还会给每个子设备发 D0。`RkgDispChildPower` 的 D0 分支有两条：

- 第一个口：子设备 D0 在调端口恢复表之前先过门槛 `RkgDispCalcPowerPort0Gate`（注册表开关 `Port0PowerOff` 与 `FirstPortModeset` 都非 0 时为 1；两个开关缺省都是 1）。门槛为 1 时调 `RkgDispPortPowerOn`，`RkgDispCalcPowerSteps` 见到 `PortPowerOff[0]` 为 0 时返回空表，只记 `disp.power: port 0 already on (PortPowerOff 0), no register written`。门槛为 0（任一开关写 0）时一笔寄存器都不写，只记一行 `disp.child: power: uid 0 -> D0 recorded, no hardware action (Port0PowerOff …, FirstPortModeset …: …)`（`driver/dispout_child.c`、`driver/dispout_calc.c`）。
- 第二个口：没有门槛，照旧调 `RkgDispPortPowerOn`。`RkgDispCalcPowerSteps` 见到 `PortPowerOff[1]` 为 0 时返回空表，只记 `disp.power: port 1 already on (PortPowerOff 0), no register written`（`driver/dispout_mode.c`、`driver/dispout_calc.c`）。

因此本入口点亮后，随后到达的子设备 D0 不再重复点亮。本入口只在“判定为丢失”时把 `PortPowerOff` 记成 1；恢复成功由端口恢复表清 0。

恢复失败时的重试：

- 本入口把 `PortPowerOff[口]` 记回 1，并置 `PortResumeRetry[口]`。记回 1 使翻页、Commit 与光标在这一口上只记不写；`PortResumeRetry` 说明这个“关着”是待重试，不是显示器关闭。日志在 `port 0 re-takeover … FAILED: …` 一行末尾写明这一口等哪个请求重试。
- 下一次子设备 D0 重做一次唤醒步骤。门槛为 1 时就是正常的唤醒。门槛为 0（`Port0PowerOff` 或 `FirstPortModeset` 写 0）时子设备 D0 本来只记录；`RkgDispCalcChildPowerAction` 对“D0 且 `PortResumeRetry` 非 0”返回重做，`RkgDispChildPower` 写一行 W 之后调端口恢复表。门槛为 0 的其余请求仍只记录。
- 唤醒步骤走过一遍之后，端口恢复表把 `PortPowerOff` 与 `PortResumeRetry` 都清 0，不论成败。仍然失败时这一口按显示器唤醒失败处理：记成开着，排一次 10 秒重写回，等下一次 Commit。
- 第二个口没有门槛：它自己的子设备 D0，或第一个口唤醒成功之后的补唤醒，重做一次。
- 待重试还在时再来一次适配器 D0：本入口见到 `PortPowerOff[0]` 非 0，不判定也不写第一个口，仍等子设备 D0。模拟入口（Escape `0x814`）这时拒绝，原因行写出 `PortResumeRetry[0]`。
- 细节见[显示器电源的设计 › 恢复接管留下的待重试](../../monitors/monitor-power/design.md#恢复接管留下的待重试)（`DSP-MON-MPWR`）。

系统关显示器时子设备已把第一个口关停（缺省配置，`PortPowerOff[0]` 为 1）的情况：本入口不判定也不写第一个口，随后到达的子设备 D0 按显示器电源的恢复表重做换模式六步。

## 并发、IRQL 与加锁

- 入口在 PASSIVE 运行（`SetPowerState` 的约定）。
- 不获取 `CtlLock`。调用点已在放锁之后；持 `CtlLock` 再获取 `Disp->Lock` 违反显示模块的锁序。
- 读回、判定与两个口的写入在同一把 `Disp->Lock` 里，中间不让 Commit、热插拔线程或 10 秒重写回插入。
- 持锁调 `RkgDispPortPowerOn` 与 `RkgDispPort0SetMode` 是显示器唤醒的既有例外：KMUTEX 可重入；换模式入口先停止重写回线程，线程等锁前先看取消事件，因此持锁停止它不会阻塞（`driver/dispout_mode.c`）。
- `RkgDispIrqRearm` 自己获取 `Disp->Lock`，`RkgDispHpdStart` 会创建线程，两者都在放锁之后调。
- 判定的纯函数不读寄存器、不获取锁，可任意 IRQL 调；入口本身只在 PASSIVE 调。

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Post.FwScanPa` | 接管时读到的固件帧缓冲 | 开机接管写；本模块只读 |
| `Disp->Post.Timing` | 开机读回的 VP2 时序 | 开机接管写；本模块只读 |
| `Disp->Port0.Port0Applied` / `Port0AppliedValid` | 第一个口已生效的模式 | Commit 与换模式写；本模块只读 |
| `Disp->Port1.Port1Applied` / `Port1AppliedValid` | 第二个口的生效模式 | Commit 与点亮写；本模块只读 |
| `Disp->Mon.PortPowerOff[2]` | 本口是否记着关 | 端口恢复表与子设备电源写；本模块在判定为丢失时置 1，重做失败时记回 1 |
| `Disp->Mon.PortResumeRetry[2]` | `PortPowerOff` 的 1 是不是本模块重做失败后记回的 | 本模块在重做失败时置 1；端口恢复表在唤醒步骤走过一遍之后清 0；子设备电源只读 |
| `Disp->Link[1].State` | 第二个口的扰码状态 | 链路设置与关输出写；本模块在第二个口判定为丢失时重置成初值 |
| `Disp->Mon.PowerFails[2]` | 恢复失败次数 | 端口恢复表写；本模块只读并写进日志 |
| `Disp->Post.AcquireInfo` / `AcquireStatus` | 开机回执 | 开机接管写；本模块不覆盖 |
| `Disp->Irq.IrqEnable` | `INT_EN` 已使能位的镜像：`FS_FIELD` 与第二个口的位 | 中断初始化、`ControlInterrupt` 与第二个口的点亮、待机写；本模块只读，按它重设硬件 |
| `Disp->PortMask` / `HpdThread` | 端口开关与线程状态 | 建上下文时写；本模块只读 |

## 前置条件与被依赖

- 接管的前提：`RKG_DISP` 已经建好，`GpuDisplay` 非 0，`Disp->Vop2` 已经映射。按两个开关分三种情况（`driver/dispout_core.c`、`driver/dispout_resume.c`、`driver/dispout_irq.c`）：
  - `GpuDisplay` 与 `Vop2Irq` 都为 0：没有显示上下文（`Dev->Disp` 为 NULL）。入口直接返回，不访问硬件，一行都不记。设备启动时同样没有开中断。
  - `GpuDisplay` 为 0 而 `Vop2Irq` 非 0：有显示上下文，没有显示源，两个口都归固件。入口记一行 `no display takeover …`，不读回、不判定、不换模式、不重写光标、不重设热插拔，只重设垂直同步中断。原因：设备启动时这种配置也打开了 `FS_FIELD`（ISR 只计数）。
  - `GpuDisplay` 非 0：做全部步骤。
- 有显示上下文而 VOP2 没有映射时，入口同样记 `no display takeover …`，重设中断那一步不写寄存器，记 `disp.irq: re-arm: VOP2 not mapped` 与 `FAILED` 两行。
- 接管时的 `FwScanPa`、`Disp->Post.Timing`、`Port0Applied`、`Port1Applied` 与两个口的连接态。它们是“驱动记下的软件状态”。
- acquire 回调只在 StartDevice 或 D0 调 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkcb_acquire_post_display_ownership]。本入口在 D0 里调，满足要求。
- 被依赖：[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）的并发规则。子设备 D0 到达时靠本模块已清掉 `PortPowerOff` 判“已点亮”，靠 `PortResumeRetry` 判要不要在门槛为 0 时重做。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 回执只记日志，不覆盖 `AcquireInfo` | 停机交回要用开机回执的宽高与 ACPI 号；D0 的回执可能宽度为 0 | 直接调 `RkgDispPostAcquire` 覆盖回执 | 代码：`RkgDispAdapterPowerUp`（`driver/dispout_resume.c`） |
| 判定取读回，不取回执 | 回执不描述扫描地址；固件改写要看硬件 | 只按回执的宽高判定 | 代码：`RkgDispCalcResumeClass`（`driver/dispout_calc.c`） |
| 第一个口复用端口恢复表 | 换模式六步、失败写回与扫描地址的选择都在开发板上验证过 | 在本模块另写一组寄存器序列 | 代码：`RkgDispPortPowerOn`（`driver/dispout_mode.c`） |
| 时序相同且 VP2 不在待机时不重编时序，桌面窗口按软件状态重写，写法与翻页同一个判定 | 重编时序会多一次可见切换；固件可能复位了窗口而保留时序，只写地址打不开被关掉的窗口，参考在恢复时重写每个平面的整份状态；同一块缓冲在翻页与恢复里得出同一个结论 | 一律经过换模式六步；只写扫描地址；缓冲配不上窗口时改为扫描固件帧缓冲 | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:943、:2217、:1247-1490]；代码：`RkgDispDeskRewrite`（`driver/dispout_flip.c`） |
| "已在扫目标"按扫描寄存器的读回判 | 软件记录的主表面地址不代表硬件如今在扫什么；固件把这一口改回自己的帧缓冲时，两者仍然相同 | 比较软件记录的 `main` 与目标 | 开发板实测：扫描地址读回 `0xe74d0000`（固件帧缓冲），主表面与目标都是 `0xd919d000` |
| 日志的 `scan` 取写完之后的读回 | 写点那一步内部已经把读回轮询到目标才返回成功、超时返回失败；写完之后再取一次读回，日志就与硬件实际在扫的地址一致 | 只看写点的返回状态 | 代码：`RkgDispAdapterPowerUp`（`driver/dispout_resume.c`）、`RkgDispVop2Settle`（`driver/dispout_vop2.c`） |
| 电源循环测试也经过显示恢复，且不置隐藏 | 测试入口模拟的是 D3 → D0 这一段，不经过它，热循环就测不到恢复接管这一路；系统不知道发生过恢复，不会再把源置回可见 | 在测试入口另写一段显示恢复；与系统唤醒一样先置隐藏（桌面一直黑屏） | 代码：`RkgPowerCycleTest`（`driver/device.c`） |
| 判定为丢失时把 `PortPowerOff` 记成 1 | 端口恢复表按它决定采用哪张表；硬件确实已不是驱动最近写的状态 | 不改软件状态，直接写寄存器 | 代码：`RkgDispPortPowerOn`（`driver/dispout_mode.c`） |
| 重做失败时另置 `PortResumeRetry`，子设备 D0 凭它在门槛为 0 时也重做 | 门槛为 0 时子设备 D0 只记录，没有这个标志第一个口会一直停在记着关的状态；用单独的标志，门槛为 0 的其余行为不变 | 让门槛为 0 的子设备 D0 一律调端口恢复表；或失败后把这一口记成开着 | 代码：`RkgDispCalcChildPowerAction`（`driver/dispout_calc.c`）、`RkgDispChildPower`（`driver/dispout_child.c`） |
| 第二个口的恢复先执行关停五步（`F_LIT`），在端口恢复表里做 | 恢复表的核对与点亮都假定 VP1 已撤回；放在恢复表里，凡是只记 `PortPowerOff` 的调用方都正确 | 恢复入口先单独调一次关停；或核对时放过 `hdmi1_free`（点亮仍会因 VP1 已点亮被拒） | 开发板实测 |
| 第二个口的扰码状态重置成初值 | 固件可能动过源端扰码与显示器 SCDC，`SCRAMB_CONFIG0` 读不回来 | 沿用恢复前的状态（“开”时关停那一步时钟已关、写不了，会写 E 行；之后按“开”判定，低码率点亮可能不清显示器） | 代码：`RkgDispAdapterPowerUp`（`driver/dispout_resume.c`） |
| 先点亮再等子设备 D0 | 恢复后的画面要尽早回来；子设备 D0 靠 `PortPowerOff` 判已点亮 | 把恢复完全交给子设备 D0 | 代码：`driver/dispout_child.c` 的 `RkgDispChildPower` |
| 中断与热插拔在放锁之后重设 | `RkgDispIrqRearm` 自己获取锁；`RkgDispHpdStart` 创建线程 | 持锁调 | 代码：`driver/dispout_irq.c`、`driver/dispout_hpd.c` |
| 分页按逐组分类恢复，不先关再开 | 分页已开时窗口可能正扫光圈里的 IOVA，关掉的那一刻 VOP2 按物理地址读；保持的组一笔不写 | 恢复时先关两组再打开 | 代码：`RkgVopMmuCalcResume`（`driver/vopmmu_calc.c`）、`RkgVopMmuRestoreRun`（`driver/vopmmu.c`） |
| 恢复前按第一个口此刻的 MST 补恒等窗口或先关窗口 | 固件可能把画面换到别的物理地址；补表项会盖掉光圈的表项，重叠时只能先关窗口 | 只在开机接管时的 `FwScanPa` 上建恒等窗口 | 代码：`RkgVopMmuCalcResume`（`driver/vopmmu_calc.c`） |
| 垂直同步中断按镜像重设，写不写与设备启动用同一个判定 | 设备启动时有显示上下文就开中断，恢复要用同一条件；系统设下的开关状态要保留 | 只在 `Vop2Irq` 非 0 时重设（缺省配置下不重设）；只在 `GpuDisplay` 非 0 时重设（只设 `Vop2Irq` 时不重设）；照设备启动调 `RkgDispIrqInit`（把镜像强置为开） | 代码：`RkgDispCalcIrqSetup`（`driver/dispout_calc.c`）、`RkgDispIrqRearm`（`driver/dispout_irq.c`） |

## 模拟入口的设计

系统休眠在开发板恢复不了，验收不能等它。Escape `0x814` 的入口按接管时记下的状态造出“固件刚接管过”的硬件状态，再经过同一个接管入口，验证的是同一段代码（`RkgDispResumeSim`，`driver/dispout_resume.c`）。

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 时序与帧缓冲只取 `Disp->Post.Timing` 与 `Disp->Post.FwScanPa` | 这两个值就是接管时读回的固件状态；自行编一组时序会让判定与恢复不经过真实路径 | 用固定的 1080p60 常量 | 代码：`RkgDispResumeSim`（`driver/dispout_resume.c`） |
| 模拟同时清第一个口桌面窗口与光标窗口的使能位 | 覆盖“固件复位了窗口”的情形：接管要按软件状态把两个窗口重新打开；使能笔与时序一起进影子寄存器，由换扫描地址那一笔提交，停顿的 1 s 里屏上是背景色（黑），只切换一次 | 只改时序与扫描地址（覆盖不到窗口被复位） | 代码：`RkgDispResumeSim`（`driver/dispout_resume.c`） |
| 四个时序寄存器先写，再由换扫描地址那一笔提交 | 影子寄存器随 `CFG_DONE` 一起生效，模拟只提交一帧，画面只切换一次 | 写完时序单独发一次 `CFG_DONE`，再写地址（多一次可见切换） | 代码：`driver/dispout_vop2.c`、`driver/dispout_resume.c` |
| 停 1 s 固定，不做参数 | 画面只切换一次，时长固定才不会有人做成循环或闪烁 | 加 `HoldMs` 入参、允许循环 | 维护者决定 |
| 停顿期间持 `Disp->Lock` | Commit 与热插拔线程会把扫描地址改回主表面，那一刻屏幕就不是固件画面 | 放锁睡 1 s，接管前再写一次地址（第二次切换） | 代码：`RkgDispResumeSim`（`driver/dispout_resume.c`） |
| 不获取 `CtlLock` | 与 `RkgDispAdapterPowerUp` 同一条锁序：显示侧不在 `CtlLock` 之下获取 `Disp->Lock` | 持 `CtlLock` 防止设备被拆走 | 代码：`dispout.h` 文件头的锁序 |
| 第一个口的判定在模拟前、模拟后、接管后各算一次 | 回参要回答“模拟是否生效”与“接管是否恢复”，只看最后状态分不出这两件事 | 只算最后一次 | 代码：`RkgDispResumeSim`（`driver/dispout_resume.c`） |
| 复制模式跳过第二个口的待机 | 复制时 hdmi1 的像素由 VP2 提供，停 VP2 会连第一个口一起停 | 复制时也停第二个口 | 代码：`RkgDispResumeSim`（`driver/dispout_resume.c`） |
| 拒绝时写对象、字段与取值，同一原因只写第一次 | 串行上板时一轮日志就要能查到原因，又不刷屏 | 只返回状态码 | 维护者决定 |
