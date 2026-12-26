# 第一个口的模式切换的设计

本文件写第一个口的快照、整组写回、换模式、目标 0 的模式表与缓冲判定的工作原理，以及各微模块之间的分工、锁的用法与设计选择。

## 概述

显示上下文为第一个口保存以下状态：

| 状态 | 含义 |
|---|---|
| `Port0Snap` | 86 个寄存器的值，四块数组（PHY0 12 项、VP2 16 项、HDMI0 11 项、窗口块 43 项）加接口位两个字段与 VO1_GRF 的 2 项，另有每块的有效项数、`Valid` 与 `ClusterValid`。开关 `ColorTransform` 为 1（缺省）时 VP2 多一项 3D 表控制寄存器，共 87 项 |
| `Port0SnapClockKhz`、`Port0RelockKhz`、`Port0SnapPhy`、`Port0SnapPhyWhy` | 取快照时定下的两个时钟量（固件实际在出的、写回重走 PHY0 用的）、结论码与原因串 |
| `Port0PhyTouched` | 自快照以来换模式写过 PHY0 |
| `Port0NoClock` | 因无从写回（重走时钟为 0）拒绝换模式的次数 |
| `Port0Applied`、`Port0AppliedValid`、`Port0AppliedPitch` | 第一个口实际生效的模式与它的行距 |
| `Port0SnapEdid` | 取快照之后第一次观测到的第一个口 EDID 指纹，写回判定拿它与当前指纹比 |
| `Port0Win`、`Port0Geom` | 桌面窗口待写描述的窗口：宽、高、行距打成的 64 位量与完整几何 |
| `Port0WantSeq`、`Port0WantDone`、`Port0WantQpc`、`Port0WantWarn`、`Port0WantWhy` | 待写描述所属的提交号、是否已由翻页写成、记下的时刻、2 秒警告写过没有、最近一笔翻页不写它的原因 |
| `Port0RetryCancel`、`Port0RetryThread`、`Port0RetryArmed` | 10 秒重写回的取消事件、线程与"排过一次"的标志 |
| `Port0EdidTried` | 第一个口的 EDID 是否已经读过一次 |

十一个微模块按调用关系配合：取快照在启动时读一次，快照时判定的时钟决定写回与换模式能不能做；换模式按目标 0 的模式表与缓冲判定写六步；整组写回按项表写回，写回前先过显示器判定；失败后由 10 秒重写回作为最后的处理；hdmi0 的访问守卫与 SCDC 处理镶在各条路径的寄存器访问上；插拔模块提供 EDID 与连接态。寄存器偏移、日志行与取值见 [reference.md](reference.md)。

## DSP-HDMI-P0SW-TAB 项表与写回顺序

### 触发条件

当取快照、写回、换模式第 6 步或光标撤回要按固定顺序访问第一个口的寄存器时，调用项表。

### 流程

1. 项表是 `driver/dispout_calc.c` 的 `RkgDispPort0SnapTable`，按正向顺序（点亮顺序）排：

   | 块 | 项数 | 内容 |
   |---|---|---|
   | PHY0 锁相环 | 12 | 锁相环的 8 个整字与 4 处读改写 |
   | VOP2 接口位 | 2 | `DSP_IF_CTRL` 的 hdmi0 分频字段、`DSP_IF_EN` 的 `hdmi0_en` 与 VP mux 字段 |
   | VP2 | 16 | `DSP_CTRL`、`DSP_CLK_CTRL`、`DSP_BG`、`PRE_SCAN_HTIMING`、四个后处理、四个时序、`LINE_FLAG`、`OVL_LAYER_SEL` 的槽 4～7、`OVL_PORT_SEL` 的 port mux 与两个归属字段、`BG_MIX_CTRL` 的 `bg_dly`。开关 `ColorTransform` 为 1 时再加一项 3D 表控制寄存器（`+0x10`，槽 16） |
   | HDMI0 | 11 | `KEEPOUT_REKEY_CFG`、`HDCP2_BYPASS`、`OPMODE_DVI`、`AVI_FIELDRATE`、包使能、`PKT_CONTROL0`、AVI 的五个字 |
   | 窗口块 | 43 | ESMART2 的 9 项、光标的 6 项、CLUSTER2 与 CLUSTER3 各 10 项、混合器 4 与 5 的 8 个 Alpha |
   | VO1_GRF | 2 | `VO1_CON0` 的 `[6:5]`（第一个口的同步极性）与 `VO1_CON3` 的 `[7:0]`（颜色格式与位深），都是 hiword 写、不是影子寄存器 |

   每块项数由 `driver/dispout_regs.h` 的常量给出，总数是 86；开关 `ColorTransform` 为 1（缺省）时 VP2 多一项，总数 87。开关为 0 时项数与内容与没有这一项时逐项相同（`RkgDispCalcSnapCtmSet` 决定这一项计不计入）。

2. 写回按点亮因果序排列各块（`GRF → VP2 → 接口位 → HDMI0 → 窗口块 → PHY0`），每一块内部保持正向表的严格倒序：先写第一个口的颜色格式与位深、同步极性（立即生效），再从槽 16（开关 `ColorTransform` 为 1 时的 3D 表控制寄存器）往下写 VP2（直至 `DSP_CTRL` 清待机位）与接口位（`DSP_IF_EN` → `DSP_IF_CTRL`），随后写 HDMI0（`0xBF0` → `0x864`），再写窗口块（混合器 5 的最后一个 Alpha、混合器 4、CLUSTER3、CLUSTER2、光标 6 项、ESMART2 的 9 项，先关两个 Cluster 再开 ESMART2）。PHY0 的 12 项走到时跳过，由最前面的重走初始化代替（见 [DSP-HDMI-P0SW-REV](#DSP-HDMI-P0SW-REV%20整组写回与停止顺序)）。
3. 每项的值按 `(现值 & ~掩码) | (快照值 & 掩码)` 合入。掩码为 `0xFFFFFFFF` 的项整字写快照值。3D 表控制项的保存值在取快照之后由 `RkgDispCtmSnapForceOff` 清掉两位使能，因此写回之后 3D 表一定关闭。
4. 提交点由 `RkgDispCalcSnapCommitAfter` 按每段连续 VOP2 影子寄存器的最末一项判定，整次写回共发两笔 `CFG_DONE`：
   - 第 1 个提交点在接口位末尾的 `DSP_IF_CTRL`（写回下标 19，开关 `ColorTransform` 为 1 时是 20）：将 `OVL_CTRL`、VP2 时序/清待机位与接口位一起提交（不写 `FwScanPa`）并等待自清，使 VP2 解除待机并向 `hdmi0` 输出像素流，从而打开控制器的 `IPI` 与 `VIDQP` 两路时钟；
   - 第 2 个提交点在窗口块末尾的 ESMART2 `SCL_FACTOR`（写回下标 73，开关 `ColorTransform` 为 1 时是 74）：将 43 个窗口项与 `FwScanPa` 放进同一笔 `CFG_DONE` 提交并等待自清。
5. 快照时没取到的项不进写回。数组项用"记下的偏移为 0"表示没取到（数组项里没有偏移 0 的项），接口位两项与极性一项用 `IfValid` 的位表示。
6. 跳过的项按原因写一行：块号、槽号、偏移、掩码、取值与本块窗口长度。原因有四类：块号或槽号超出存值的数组、快照时没取到、读现值时偏移超出窗口、写寄存器时偏移超出窗口。同一原因只写第一次，之后只累加计数。

### 窗口块的项

窗口块 43 项的块内顺序：

- ESMART2 的 9 项：`SCL_FACTOR`、`SCL_CTRL` 的 `[7:0]`、`CTRL1` 的 bit31、`REGION0_CTRL` 的格式与 `WIN_EN`（`0x33F`）、`VIR`、`ACT_INFO`、`DSP_INFO`、`DSP_ST`、`CTRL0` 的 `[3:1]`。
- 光标的 6 项：混合器 6 的四个 Alpha（`src_color_ctrl`、`dst_color_ctrl`、`src_alpha_ctrl`、`dst_alpha_ctrl`，`0x6B0`～`0x6BC`，整字）、ESMART3 的 `REGION0_CTRL`（`0x1E10`，掩码 `0x33F`）与 `CTRL0`（`0x1E00`，掩码 `0xE`）。
- CLUSTER2（块基址 `0x1400`）与 CLUSTER3（`0x1600`）各 10 项：`WIN_CTRL0`（格式 `[5:1]` 与使能 bit0、RB 交换 bit14 并成一项，掩码 `0x403F`）、`WIN_CTRL1`（`[15:12]` 缩放模式与 bit28/29 隔行取位，掩码 `0x3000F000`）、`WIN_CTRL2`（读通道号 `[8:5]`/`[3:0]`）、`WIN_VIR`、`WIN_ACT_INFO`、`WIN_DSP_INFO`、`WIN_DSP_ST`、`WIN_SCL_FACTOR_YRGB`、`WIN_TRANSFORM_OFFSET`（整字）与 `CLUSTER_CTRL`（块内 `+0x100`：使能 bit0、AFBC bit1、行缓冲 `[7:4]`、总线 bit13，掩码 `0x20F3`）。
- 混合器 4（`0x690`）与 5（`0x6A0`）各四个 Alpha（整字）。

两个 Cluster 的 `YRGB_MST`（`0x1410`、`0x1610`）不进快照，理由同 ESMART2 的扫描地址：写回把两个 Cluster 关掉，窗口关着时地址不参与扫描。`YRGB_MST`（`0x1C14`）同样不进快照，写回时写成固件帧缓冲。

三组窗口项进快照的理由：

- ESMART2 的窗口几何：换模式第 6 步按新模式重写它。不写回时停止设备，时序与扫描地址回到 1080p，窗口却还是 720p 的尺寸与行距，第一个口的画面错乱；删开关重启 GPU 设备也救不回来。
- 光标的 6 项：硬件光标绑定时改光标混合器的四个 Alpha 与 ESMART3 的窗口，撤回要写回绑定前的值。层序、归属、`bg_dly` 与预扫描已在 VP2 块里，只差这 6 项。
- Cluster 与混合器的 28 项：`DeskCluster` bit0 换窗之后 CLUSTER2、CLUSTER3 与混合器 4、5 的寄存器不再保持开机时的样子，整组写回要能把它们带回固件留下的状态。缺任一项时快照记 `ClusterValid` = 0，bit0 不生效。

### 端口 0 的参数

端口描述表的端口 0 项与第二个口同一格式：一处 VP 与提交值、四项基址、三个复位位。

| 项 | 值 |
|---|---|
| VP 与 MST 偏移 | VP2、`0x1C14` |
| 提交值 `CfgDone` | `0x00048004` |
| HDMI 控制器 / PHY 本体 | `0xFDE80000` / `0xFED60000`（新表时取 `_CRS` 给的资源地址） |
| VO GRF / HDPTXPHY0 GRF | `0xFD5A8000` / `0xFD5E0000` |
| 三个软复位 | `SOFTRST_CON03` `+0xA0C`：init `0x800`、cmn `0x1000`、lane `0x2000` |
| HPD 电平位 | `SYS_GRF` `+0x384` bit16 |

- 每项的取值与来源（EDK2 与 Linux 设备树两处同值）见 [显示控制器 VOP2 与 HDMI › 端口 0 的窗口、复位与 HPD](../../../external/vop2-hdmi/README.md#端口%200%20的窗口、复位与%20HPD)。
- 取值的口径是 EDK2 点亮第一个口的那条路：VP2 + ESMART2 + PHY0，即丝印 HDMI 1。
- 快照与写回要用到的两个基址就从这张表取，不再各写一份。
- 第二个口的表项不变：复位跨 `SOFTRST_CON03` 与 `SOFTRST_CON04` 两个寄存器。

### 并发与加锁

- 项表与相关函数是纯的，不访问寄存器，可在主机单测里逐项核对。
- 写回本体在调用方给的锁下按完整张表执行；取快照只读，调用方持 GPU 的 `CtlLock`。

### 为什么按点亮因果序写回且块内倒着写

点亮第一个口时先给 PHY0 上电与锁相环、再写 VO1_GRF 极性、VP2 时序与 VOP2 接口位并提交 `CFG_DONE`、等像素流拉起控制器时钟后再配 HDMI0、最后写窗口与扫描地址。写回同样遵循这一因果序：最先重走 PHY0 提供像素时钟与链路时钟（`LINKQP`）；接着恢复 VO1_GRF、VP2 与接口位并发第 1 笔 `CFG_DONE`，使 VP2 解除待机出时序，拉起 `hdmi0` 的 `IPI` 与 `VIDQP` 两路时钟；待 `CMU_STATUS` 显示三路时钟全开后再写回 HDMI0 块；最后写回窗口块（块内倒序先关两个 Cluster、再开 ESMART2）并连同 `FwScanPa` 发第 2 笔 `CFG_DONE`。

### 为什么每项都写

PHY0 之外的 74 项（开关 `ColorTransform` 为 1（缺省）时 75 项），现值已经等于快照值时也写一笔，只在日志里另记一个数。停止设备要演练"不改模式、停止时写回同值"：跳过这些项就看不出写路径是否执行过，日志里"没有写入"与"写不进去"也分不开。

### 共享寄存器只覆盖第一个口的字段

`OVL_LAYER_SEL` 的 `[31:16]`、`OVL_PORT_SEL` 的 `[11:8]` 与 `[31:28]`、`DSP_IF_EN` 与 `DSP_IF_CTRL` 里 hdmi0 的位才属于第一个口，第二个口正在用的字段一位不动。开发板实测：`OVL_LAYER_SEL` 为 `0x76543210`、`OVL_PORT_SEL` 为 `0xa5a47738`，第二个口占槽 0～3，第一个口占槽 4～7，VP2 的 port mux 是 7，ESMART2 与 ESMART3 的归属字段都是 2。

## DSP-HDMI-P0SW-SNAP 取快照

### 触发条件

当 `RkgDispStart` 读回 VP2 时序之后，`RkgDispSnapshotPort0` 调用一次。不管开关是什么值都取。

### 流程

1. 先读一次换模式的开关，再清空快照结构体、两个时钟量、结论码、"PHY0 动过"标志与拒绝计数。VOP2 主窗没映射时写一行日志、不读任何寄存器，`Valid` 保持 0。
2. 只读映射 PHY0 一页。映射失败只记日志，PHY0 那 12 项按"没取到"计。映射成功时同时读一次 `0x020`（LCPLL 位），解映射之前读。
3. 只读映射 HDMI0 一页，先读 `CMU_STATUS`。三路时钟任一路关着就解映射、整块跳过，一个偏移都不读。
4. 按项表的正向顺序逐项读。每项存"原值 & 掩码"，并记下块内偏移与块内序号。接口位两项没有数组项，另记 `IfValid` 的两个位。窗口块的 CLUSTER2、CLUSTER3 与混合器项（槽 15～42）另记一个结论：28 项全取到时 `ClusterValid` = 1，缺任一项为 0。开关 `ColorTransform` 为 1 时 VP2 槽 16 的 3D 表控制寄存器也读一项，取完之后 `RkgDispCtmSnapForceOff` 把保存值的两位使能清掉（`RkgDispCtmSnapCtrl`），写回时表一定关闭。
5. 有一项没取到就少存一项并计数，快照仍然有效，其余项照样能写回。`ClusterValid` 为 0 时再写一行 `W`：`DeskCluster` bit0 不生效，第一个口的桌面留在 ESMART2。
6. 解映射，按块写值行：前四块的值一行；ESMART2 的 9 项与窗口几何一行，光标的 6 项接在末尾（`esmart3 6:`）；CLUSTER2、CLUSTER3 与混合器 4/5 的 28 个值再起一行。分行的原因是 `GpuLog` 有单行实参预算，合成一行会被截掉。开关 `ColorTransform` 为 1 时 VP2 的第 17 项（3D 表控制寄存器）不在值行里，计数行的 `vp2` 数为 17。
7. 判一次第一个口的时钟（见 [DSP-HDMI-P0SW-CLK](#DSP-HDMI-P0SW-CLK%20第一个口的时钟)）：按 VP2 时序算的时钟、它的 1000/1001 一档与按 PHY0 寄存器反算的时钟依次与 12 项核对，再判 PHY0 在不在出像素时钟，定下两个量与结论码。判完写一行结论（`EXACT` / `RATE` / `DARK`）、一行 `E`（`NOCLOCK` / `UNREAD`）或一行 `W`（`FOREIGN`）。
8. 写计数行：读到的项数、各块的有效项数、跳过数、固件实际在出的像素时钟、写回用的时钟与 `CLKSEL_CON112` 的 `[12:11]`（`dclk_vop2` 的时钟源，只读一次）；`NOCLOCK` / `UNREAD` 时再加"不重走 PHY0、换模式被拒绝"。

- 快照在读回 VP2 时序之后取，紧跟在同一个函数里，不再多读一遍时序寄存器。
- 快照不看换模式的开关：它只读寄存器，而写回与失败回退要一个基准。
- `Valid` 只在 VOP2 主窗已映射时置 1。没有有效快照时写回一个寄存器都不写。
- 窗口记录 `Port0Win` 从 ESMART2 的 `ACT_INFO` 与 `VIR` 读回得出；两项有一项没取到记 0（不知道）。

### 并发与加锁

- 在 `RkgDispStart` 里调用，PASSIVE，调用方持 GPU 的 `CtlLock`；快照本体不另拿锁。
- 取快照时热插拔与重写回两条线程都没有起，设备也没有对外暴露查询，不涉及并发。

## DSP-HDMI-P0SW-CLK 第一个口的时钟

### 触发条件

当取快照要定下第一个口在用什么时钟、写回要按它重走 PHY0，或换模式第 0 步要看它能不能写回时。

### 两个量

取快照时一次定下两个量，之后只读：

| 字段 | 含义 | 谁用 |
|---|---|---|
| `Port0SnapClockKhz` | 固件实际在第一个口上出的像素时钟（0 = 没在出或不知道） | 固件模式（`RkgDispCalcPort0FwMode`）、"保持固件时序"（`RkgDispCalcPort0KeepFw`）、"固件点亮着"（`RkgDispCalcPort0FwRecord`）、链路扰码的初状态、`dispout_hpd.c` 的"在不在出图" |
| `Port0RelockKhz` | 写回时重走 PHY0 用的像素时钟（0 = 无从写回） | 写回里重走 PHY0 的分支、换模式第 0 步的拒绝、显示器唤醒前的核对、写回前的显示器判定与写回的链路计划 |

另记结论码 `Port0SnapPhy`（`UNREAD`、`EXACT`、`RATE`、`DARK`、`FOREIGN`、`NOCLOCK`）与原因串 `Port0SnapPhyWhy`，日志用；`gpudiag` 的 `pixel_khz` 取 `Port0SnapClockKhz`，换过模式后取生效模式的时钟。

为什么拆开：固件实际在出的时钟与写回重走用的时钟不一定相同。PHY0 没在出 TMDS 像素时钟时，没有"固件的样子"要保，写回按驱动自己的参数把 PHY0 锁到 VP2 时序的时钟，与 VP2 自洽；锁死的后果是这个口永远换不掉。

### 流程

取快照时按下列次序判一次（纯函数 `RkgDispCalcPort0SnapClock`，先命中的为准）：

1. 按 VP2 时序与当时的刷新率算 `K`（刷新率没测到时按 60 Hz；读回不可用、全 0、起点大于终点或刷新率超过 1000 Hz 时为 0），再算它的 1000/1001 一档 `Alt`。
2. 按 PHY0 快照的锁相环寄存器反算 `R`（`RkgDispHdptxRopllRateFromRegs`，照 Linux 的读回算式）：`0x144` 的 mdiv、`0x178` bit6 的 SDM 使能、`0x190` bit3 的符号、`0x194` 的分子、`0x180` 的分母、`0x1A4` `[2:0]` 的 SDC 分频、`0x1B0` 与 `0x1C0` 的 SDC 小数、`0x218` `[7:4]` 的后分频与 `[3:1]` 的位深分频（`PLL_PCG_CLK_SEL`）。先算 TMDS 字符率，再按 `CLK_SEL` 反推的位深（8 + 2 × `CLK_SEL`）乘 8 除以位深换成像素时钟：固件的 8 位不变，驱动配置的 10 位得到真实的像素时钟，而不是 1.25 倍的字符率。9 项有一项没取到、SDC 的分母（`0x1C0` × SDC 分频 − `0x1B0`）不为正、或 `CLK_SEL` 不是 8、10、12、16 位的编码时为 0。
3. 判 PHY0 在不在出 TMDS 像素时钟（`RkgDispCalcPort0PhyLive`）：GRF `CON0` 读到且 `I_PLL_EN` 为 1、PHY `0x020` 的 bit4（LCPLL）为 0、快照 `0x218` 的 bit0（`PLL_PCG_CLK_EN`）为 1、`R` 不为 0。不成立时记下第一条不成立的原因（`grf not read`、`pll_en 0`、`lcpll (frl) mode`、`pcg clk_en 0`、`rate 0`）。`0x020` 与 GRF `CON0` 不进项表：写回不逐项写它们（PHY0 整体重走），两处都只读一次。
4. 按 `K`、`Alt`、`R` 的次序（去掉 0 与重复）逐个用 `RkgDispCalcPort0SnapClockConfirm` 与快照的 12 项核对，第一个对上的 `C` 就是固件在用的那一档：
   - 对上 `K`：`EXACT`，两个量都为 `K`（平常的 1080p60）；
   - 对上 `Alt`：`EXACT`，两个量都为 `Alt`（没给 EDID 时的 640×480@59.94）；
   - 对上 `R`：`EXACT`，两个量都为 `R`（固件设 50 Hz、刷新率没测到之类，按 VP2 时序算错了而 PHY0 自己记着真值）。
5. 都对不上时：PHY0 在出、且按 `R` 有锁相环参数 → `RATE`，两个量都为 `R`（参数与驱动的表或算式不同，重走时按驱动的参数锁到同一频率）；`K` 不为 0、按 `K` 有参数 → `DARK`（PHY0 在出而出的是驱动不实施的方式时是 `FOREIGN`），快照时钟 0、重走时钟 `K`。
6. 其余 → `NOCLOCK`：两个量都为 0，换模式第 0 步拒绝。

### 核对通过的含义

12 项全相同是最强的证据：按这个时钟重走 PHY0 得到的就是快照里的那组值。`RATE` 时参数不同，但 PHY0 在出的频率由它自己的寄存器给出，重走锁到同一频率即可；`DARK` / `FOREIGN` 时 PHY0 没有在出 TMDS，写回按 `K` 重走。

### 开发板实测

- 1080p60：`K` 一档的 12 个期望值与快照 `7b 7b 11 30 4f 00 03 04 05 05 10 31` 逐项相同，`EXACT`（候选 `vp2 timing`）；同一时序按 50 Hz 计算出 123 750 kHz，有 7 项对不上。
- 没接显示器开机：固件把第一个口点成 640×480@59.94，`K` 是 25 200 kHz、`Alt` 是 25 175 kHz；PHY0 的 12 项 `54 54 11 f0 4f 08 10 a8 04 01 01 f1` 反算 25 175 kHz，`EXACT`（候选 `1000/1001`）。按它重走 PHY0 得到的就是快照里的那组值。
- 02:07 开机（Linkr 接在第一个口，固件把另一口的 4K 时序克隆过来）：PHY0 的 12 项 `7d 7d 11 33 4f 08 14 4e 02 13 18 10` 反算 298 858 kHz，`0x218` 的 bit0 是 0，结论 `DARK`：快照时钟 0、重走时钟 594 000 kHz。这个口因此仍可以换到接收端收得下的模式。

### 无从写回时拒绝换模式

只有 `NOCLOCK` 与 `UNREAD` 在第 0 步拒绝：取得 `Disp->Lock` 之后、只读核对一次性准备之前，一笔不写、不写回、不排重写回。第 1 步起任一步失败都要按重走时钟重走 PHY0，没有它就写回不了，第一个口会停在失败的样子。

同一原因只写第一次 `E`（请求的模式、结论码、原因串），之后只计数。计数 `RKG_DISP.Port0.Port0NoClock` 由 `RkgDispCalcPort0NoClock` 增加，取快照时清 0，换模式在 `Disp->Lock` 里改；停止设备那次写回的计数行带出这个数。Commit 侧每次失败仍有自己那一行 `W`，那一行在 VidPn 模块。

### 并发与加锁

- 判定在 `RkgDispSnapshotPort0` 内执行，调用方持 GPU 的 `CtlLock`；只读快照里的值与三个只读的寄存器（PHY `0x020`、GRF `CON0`、CRU `CLKSEL_CON112`），不写。
- 计划缓冲 160 项、2.5 KB：三个候选用同一份，从池里分配一次、用完即放，不压内核栈。

## DSP-HDMI-P0SW-REV 整组写回与停止顺序

### 触发条件

当停止设备（开关非 0）、Commit 换模式第 1～6 步失败，或 10 秒重写回到点时。`Where` 标记来源：`stop`、`commit-fail`、`retry`。显示器上电失败不再写回固件快照，改走 1080p60 回落与关输出报断开，见[显示器电源的设计](../../monitors/monitor-power/design.md)。

### 流程

入口 `RkgDispRestorePort0` 先经 `RkgDispPort0RetryStop` 取消 10 秒重写回并等线程退出，然后才看快照有没有效：快照无效时线程也可能已经排上。没等到线程退出就一笔不写、返回 FALSE。当调用来源为停止设备（`Where` 为 `stop`）、`FirstPortModeset` 非 0、快照有效且当前 `Tgt[0].EdidValid` 为 0（例如此前上电失败关输出已清空 EDID 缓存，由纯函数 `RkgDispCalcRestoreStopReadEdid` 判定）时，入口在调用写回本体前先经统一入口 `RkgDispPort0EdidRead` 补读一次 EDID（关断态下对 PHY0 按 1080p60 8 位临时锁相打开 `LINKQP` 链路时钟读取，读完重新置位 PHY0 三个复位），使随后的写回判定获得真实接收端链路上限与 SCDC 声明。子设备 0 描述符查询与目标 0 模式表重建共用的 `RkgDispPort0EdidReadOnce` 同样经 `RkgDispPort0EdidRead` 读取，不再直接调用 `RkgDispDdcReadEdid`。写回本体 `RkgDispModeRestoreBody`：

1. 没有有效快照时直接返回 TRUE；VOP2 主窗没映射时记日志、返回 FALSE、一笔不写。
2. 先处理 PHY0：`Port0PhyTouched` = 1 时按写回用的时钟（`Port0RelockKhz`）重走一次初始化（`RkgDispHdptxPhyRelock`），并写一行说明这个时钟来自哪一支（`exact`、`phy0 readback`、`vp2 timing (phy0 was not driving a pixel clock)`）；没写过就不访问 PHY0，写一行 `phy0 untouched since the snapshot, not re-initialized`。PHY0 不在这里映射。
3. 开启写回写组（`Port0WbW`）并排入 `OVL_CTRL`（清 VP2 的 YUV 合成位，将 `[31:30]` 写成 VP2、清 bit28，使项表里的两个层序寄存器随 VP2 的帧同步生效；与现值相同时不写），再按写回顺序逐项处理 `VO1_GRF`（2 项，当场写）、`VP2`（16 或 17 项，排入写组，含 `DSP_CTRL` 清待机位）与接口位（`DSP_IF_EN` → `DSP_IF_CTRL`，排入写组）。处理完 `DSP_IF_CTRL`（第 1 个提交点）后，经中断同步发第 1 笔 `CFG_DONE`（`RkgDispModeCommitPort0`，不写 `FwScanPa`）并轮询提交位自清（最多 20 次、每次 5 ms），使 VP2 解除待机、开始向 `hdmi0` 输出像素流。
4. 在第 1 笔 `CFG_DONE` 之后可写映射 HDMI0 并读 `CMU_STATUS`（`0x0B0`）：首次读到 `off` 位非 0 时，按 100 ms 预算、5 ms 步进轮询等待 VP2 像素流将 `IPI`（bit1）与 `VIDQP`（bit3）两路时钟拉起；超时仍关着时整块跳过、写一行 `W` 并解映射，三路全开时按块内倒序当场写回 HDMI0 块的 11 项（`0xBF0` → `0x864`）。
5. 继续按块内倒序处理窗口块 43 项（混合器 5/4 的 Alpha、CLUSTER3、CLUSTER2、光标 6 项、ESMART2 9 项，均排入第 2 批写组）。写回的层序是快照里的状态 A（槽 4～7 依次是 CLUSTER2、CLUSTER3、ESMART2、ESMART3），正是 ESMART2 桌面的多平面布局；`DeskCluster` bit0 换到 CLUSTER2 时由换窗写的层序（CLUSTER2 与 ESMART2 对调）在第 1 笔提交中已换回（见[图层池](../../mpo/layer-pool/design.md#层序计划)）。处理完窗口块最末一项（ESMART2 `SCL_FACTOR`，第 2 个提交点）后，把端口 0 的扫描地址（改成固件帧缓冲 `FwScanPa`，已经是就不写）排入同一批写组，连同端口 0 的第 2 笔 `CFG_DONE` 经中断同步一笔写完（`RkgDispVop2CommitSync`）并轮询自清：两个 Cluster 关闭、ESMART2 打开与扫描地址切回固件帧缓冲由第 2 笔 `CFG_DONE` 同帧生效，与 DIRQL 的翻页串行。其后 PHY0 的 12 项在循环内跳过。读不到现值、写失败、块映射不到都计入跳过，写失败同时把结果记为不完整。
6. 窗口记录 `Port0Win` 改成快照的窗口（快照里 `ACT_INFO` 与 `VIR` 没取到时不改）；桌面记录还指着 CLUSTER2 时把它迁移回 ESMART2（快照的项把 ESMART2 开回、两个 Cluster 关掉，都在第 2 笔 `CFG_DONE` 里）；快照没取到 ESMART2 的几何时两个记录都不动。
7. 解映射，写五行日志：写回的值与 PHY0 的结果、ESMART2 的 9 个值与扫描地址那一笔的结果、CLUSTER2/CLUSTER3 与混合器的 28 个值、计数（正常为 2 笔提交）、提交结果。
8. 把两笔 `CFG_DONE` 是否均已自清交给调用方（没发提交也算没自清），调用方再交给光标一步。

- 提交位只在端口出图时自清。待机时它保持置位，超时只记日志、不算失败。
- 扫描地址与第 2 笔 `CFG_DONE` 由本模块排进窗口块的写组，不经唯一写点 `RkgDispIssueBaseLayout`：那里写扫描地址时总会单独连带一笔 `CFG_DONE`，会把窗口与扫描地址拆成两笔。
- 保持当前模式那一档（当前这台收不下快照的时序）在重新点亮之后同样经中断同步写：写组里只有扫描地址，连同 `CFG_DONE` 一笔写完。这一档项表一项不写，扫描地址只在桌面记录是 ESMART2 时写（停止设备先换回了 ESMART2）；记录是 CLUSTER2 时 ESMART2 关着、不是桌面窗口，这一笔不写、只发 `CFG_DONE`，日志写 `not written: the desktop record is cluster2 …`，CLUSTER2 的记录不动，下一笔翻页照旧按它写。判定是纯函数 `RkgDispCalcRestoreMst`。
- 写回把 `FwScanPa` 与窗口放进同一笔 `CFG_DONE`（第 2 笔）：第 1 笔 `CFG_DONE` 仅恢复 VP2 时序与接口位而不动窗口与扫描地址，第 2 笔 `CFG_DONE` 让窗口回到快照（1080p）与地址回到固件帧缓冲同帧生效，没有一帧按大窗口扫描小缓冲。
- 写回是"写同值"的演练：现值等于快照值时也写，计数行里的 `already equal` 证明写路径执行过。
- 写回之后的音频包：快照里音频包的使能位是关的，写回按快照恢复 `PKTSCHED_PKT_EN` 之后，持 `Disp->Lock` 的两条写回路径（`commit-fail`、`retry`）按写回之后的模式重新配置音频；停止设备的写回不配置，只写一行 `port 0 config after restore (stop): not configured: …`。判据见 [HDMI 音频 › platform.md › 第一个口的执行时机](../../audio/platform.md#第一个口的执行时机)。
- 写回的两笔 `CFG_DONE` 是否自清交给光标一步：自清且光标绑着时，硬件光标在同一把锁里按绑定的同一条路径重绑、另发一笔 `CFG_DONE`；没自清时不重绑，光标记为不可用。停止设备的写回之后不重绑（停止路径先解绑光标）。见 [硬件光标 › 整组写回之后](../../scanout/cursor/design.md#DSP-SCAN-CURS-AFTER%20整组写回之后)。

### PHY0 重走初始化

为什么不逐项写：换模式第 1 步先置 PHY0 的 lane 复位（`SOFTRST_CON03` 的 `0x2000`），第 4 步才放开。这一位不在快照里，逐个写回 12 个锁相环寄存器放不开它；锁相环参数在运行中原地改写，也没按"复位 → `PLL_EN` → 等锁定 → 放复位"的顺序走。第 2～6 步失败后第一个口会一直停在复位里，10 秒重写回也救不回来。

做法：`RkgDispHdptxPhyRelock` 把锁相环相与 lane 相连执行一遍，顺序同 `RkgDispHdptxPhyCmnInit` 与 `RkgDispHdptxPhyLaneInit`：三个复位置位 → 按参数配锁相环 → 等 `PHY_CLK_RDY` → 配 lane → 放 lane 复位 → 等 `PHY_RDY | PLL_LOCK_DONE`。中间不插控制器配置：控制器的字段随后按快照写回。写入序列与参数见 [HDMI PHY 与锁相环](../phy-pll/design.md)。

`Port0PhyTouched` 的变化：取快照时清 0；换模式走到第 1 步、开始写 PHY0 时置 1，换模式成功后也保持 1；按写回用的时钟重走成功后清 0，重走失败或没重走时保持。三条写回路径（`stop`、`commit-fail`、`retry`）都按这个标志决定重不重走；显示器关闭时 PHY0 被置在复位里，那一步也把标志置 1。

重走用的时钟是取快照时定下的 `Port0RelockKhz`：`EXACT` / `RATE` 时是固件在用的频率，`DARK` / `FOREIGN` 时是按 VP2 时序计算出的时钟（PHY0 没在出 TMDS，写回按驱动自己的参数锁到与 VP2 自洽的频率）。

重走排在写回最前面，是"写回顺序与写入相反"的例外：点亮时 PHY0 本来就是第 1 步；换模式第 1 步或第 4 步失败时三个复位又被置上，VP2 没有像素时钟，先重走 PHY0，后面的 VOP2 写入与 `CFG_DONE` 才有像素时钟。但仅重走 PHY0 只会打开 `hdmi0` 的链路时钟（`LINKQP` bit5 = 0）：VP2 还在待机时，开发板实测 `CMU_STATUS` 为 `0x0000025a`，仍有 `off bits 0x0a`（`bit1 = 0x02` IPI 时钟与 `bit3 = 0x08` VIDQP 视频时钟关着）。这两路时钟要等写回先恢复 VP2 时序与接口位、发第 1 笔 `CFG_DONE` 解除待机并开始出时序之后才打开，因此 `CMU_STATUS` 的检查与 `hdmi0` 块 11 项的写回排在第 1 笔 `CFG_DONE` 之后。

重走失败（等锁定或 `PHY_RDY` 超时）：两相自己写 `W` 行并把三个复位重新置位，`RkgDispHdptxPhyRelock` 再写一行 `E`；剩下的各项仍写，写回结果记为不完整，换模式失败那条路仍然排 10 秒重写回。重走时第一个口失去信号的时间以两次轮询的上限计，锁相环最多 1 ms、lane 最多 5 ms `[推断]`。

### 停止设备的先后

`RkgDispStop` 按纯函数 `RkgDispCalcStopNext` 逐步执行：

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 停热插拔线程并等它退出 | `RkgDispHpdStop`，无超时 |
| 2 | 取消 10 秒重写回并等线程退出 | `RkgDispPort0RetryStop`，最多 5 秒 |
| 3 | 光标图层绑着时解绑光标（`RkgDispCursorStop`） | 不看第 2 步等没等到：不关窗口，光圈段撤下映射后 VOP2 还可能在扫光标缓冲；端口 0 处于不出帧态（`RkgDispPort0NotScanning`）时仅写影子寄存器与软件缓存、不等 `CFG_DONE`，随第 5 步写回一并生效 |
| 4 | 先关两个口的叠加窗口并写回两个读通道号（`RkgDispMpoPoolDisableAll`），再关两个口的 Gamma 表（`RkgDispColorStop`） | 叠加窗口排在整组写回之前；Gamma 表排在重写回线程收到取消之后、按快照写回之前 |
| 5 | 桌面在 CLUSTER2 时先换回 ESMART2（`RkgDispPort0DeskSwitchTo`）；开关非 0 且第 2 步等到了线程退出时按快照写回 | `Where` = `stop`；端口 0 处于不出帧态时反向换窗直接以可用的 `FwScanPa` 填入 `ESMART2` 的 `MST`（不写入光圈段内的 `CLUSTER2` 地址），仅写影子寄存器与软件缓存并迁移记录，不等 `CFG_DONE`；写回之前先读一次扫描地址记下来 |
| 6 | 交还扫描地址 | 端口 0 在扫描且地址不等于固件值时写回并等 2 帧；端口 0 仍处于不出帧态时同时检查 `ESMART2` 的 `MST` 活动读回与软件缓存，任一不等于 `FwScanPa` 即写入 `FwScanPa` 影子寄存器与软件缓存并更新源 0 记录，不轮询等待、不置 `Dev->Leaked` |

- 第 3 步排在写回之前：光标是最后绑上的一层，写回按快照把窗口与 Alpha 带回起点，整组写回之后不再重绑。
- 第 4 步的理由：整组写回（第 5 步）要按快照重写窗口块，关叠加窗口必须排在它之前；第一个口没有别的关窗口机会（`HwCursor` = 0 时光标那一步不会执行）。关 Gamma 表排在重写回线程收到取消之后，因为那条线程会按快照重写 `DSP_CTRL`；关表在写回之前，写回按快照写同值，交还扫描地址时没有别的写入方再动两个口的表。
- 第 6 步读到的已是固件值、而第 5 步按快照写回之前记下的不是时，说明地址是写回那一笔换的：照交还的口径清 `PendingPa`、把源 0 的 `ScanPa` 记成固件值、等 2 帧，写一行 `the firmware scan address … went in with the write back's cfg_done`。
- 为什么把交还的地址并进写回那一笔：换到比 1080p 小的模式之后停止设备，旧做法先把窗口提交成 1080p，交还晚 1～2 帧才把扫描地址换回固件帧缓冲，中间按 1080p 的窗口扫描小模式的缓冲，每帧越界读。
- 开关为 0 时也按这个顺序，只少写回那一步。没有重写回线程时第 2 步是空操作。
- 两条线程都改共享寄存器（`OVL_PORT_SEL`、`DSP_IF_EN`、`DSP_IF_CTRL`）并各发一笔 `CFG_DONE`；先停线程，写回与交还才不与它们并行。
- 等线程时不持它们要拿的锁：`RkgDispStop` 不拿 `Disp->Lock`；调用者可能持 GPU 的 `CtlLock`，两条线程都不拿它。
- 第 2 步超时后写一行 `E`，跳过写回：线程可能正在写同一批寄存器，两边读改写会丢位。交还照做，只写扫描地址与 `CFG_DONE`。`RkgDispDestroy` 见 `Port0RetryThread` 非空时关中断、排空 ISR 与 DPC 照做，但解映射、放上下文不做，写一行 `E`。
- 停止设备与 POST 交还（`RkgDispPostStopAndRelease`）都调 `RkgDispStop`，POST 交还之后设备停止时再执行一次。各步都可重复调：两条线程已收时第 1、2 步是空操作，Gamma 表已关时不写，写回写同值，交还只读不写。

### 换模式失败后的处置

哪一步失败做什么由纯函数 `RkgDispCalcPort0FailAction` 定：

| 失败在 | `Port0AppliedValid` | 按快照写回 | 排 10 秒重写回 |
|---|---|---|---|
| 拿锁之前（上一次失败排上的重写回线程没等到退出） | 不动 | 不写 | 不排 |
| 第 0 步（重走时钟为 0、新窗口没有几何，或只读核对没过） | 不动 | 不写 | 不排 |
| 第 1～6 步 | 清 0 | 写（`Where` = `commit-fail`） | 排 |

第 1 步起失败时：先放锁，在锁外经 `RkgDispPort0RetryStop` 等重写回线程退出（线程要拿 `Disp->Lock`）；等到了再拿 `Disp->Lock` 调写回本体，PHY0 的重走初始化也在这把锁里；放锁后才排重写回。没等到线程退出就不写回。

写回放在锁里：热插拔线程持 `Disp->Lock` 改 `OVL_PORT_SEL`、`DSP_IF_EN`、`DSP_IF_CTRL` 这批共享寄存器，写回也读改写它们，不在同一把锁里会丢位。

写回之后、排重写回之前，若端口 0 已在出帧（非 `RKG_DISP_WB_OFF` 且 `RkgDispPort0NotScanning` 为假），在锁外调 `RkgDispPort0ScanToFw` 核对端口 0 在扫描固件帧缓冲：写回那一笔已带上 `FwScanPa`，这次通常只读不写；没到位才换过去并轮询确认。端口 0 仍处于不出帧态时跳过核对（提交位不会自清）。核对失败只写一行 `W`，不另作处理。

换模式入口的出参 `*Result` 告诉 Commit 硬件停在哪里：表里前两行是 `RKG_DISP_MODESET_REFUSED`（一笔没写，硬件仍是提交前的模式）；第三行是 `RKG_DISP_MODESET_LOST`（已按快照写回固件模式）。不论哪一种，这次提交都判失败，`CommitVidPn` 返回失败，源记录退回提交前，见[模式设置 › 提交失败](../../topology/mode-set/design.md#提交失败)。

### 写回快照之后回到提交前的模式

写回的目标是快照，也就是接管时的固件模式，不是上一次提交的模式。系统收到提交失败之后仍以提交前的 VidPn 为准，因此第 1 步起失败、写回快照之后，Commit（`RkgDispCommitPort0Back`）再把第一个口带回提交前的模式。怎么带回由纯函数 `RkgDispCalcPort0Back` 定：

| 提交前 | 写回之后 | 处置 | 结果 |
|---|---|---|---|
| 有生效模式，且就是固件时序（`RkgDispCalcPort0KeepFw`：像素时钟、有效宽高、总宽高相同，`Port0PhyTouched` = 0） | 已是提交前的模式 | 只把提交前的模式记回 `Port0Applied`、`Port0AppliedValid` = 1、行距记回，不再走一次换模式；提交前的窗口有缩放时再按 `Port0Geom` 写一次第 6 步，写回快照已把窗口带回 1:1 | `BACK` |
| 有生效模式，与固件时序不同（或写回时 PHY0 没重走成、重走时钟为 0） | 固件模式 | 按换模式的同一条路径（第 0～6 步）换回提交前的模式，图层几何取提交前的 `Port0Win`（不知道时取模式宽高与系统分配的行距），测试开关不作用于这一次 | 成功 `BACK`；失败 `LOST` |
| 没有生效模式（启动后没有提交记录，或上一次失败之后） | 固件模式，就是提交前的样子 | 不再换 | `BACK` |

- 换回也失败时第一个口留在快照的固件模式，写一行 `W`：硬件停在快照的固件模式，系统记录的是提交前的模式，下一次提交这一模式时第一个口会重新换。若换回在第 1 步之后失败，换模式入口仍再写回一次快照、再排一次重写回。
- 换回之前，换模式入口先收掉第一次失败排上的 10 秒重写回（`Where` = `commit`）；只记录与不再换的两格不收，重写回线程到点看到垂直同步就只记日志。
- 测试开关 `DispTestCommitFail` 的 bit0 置位时，Commit 请求的模式在第 4 步（PHY0 lane）按失败处理：第 1 步已置上 lane 复位，走的是与 lane 真失败同一条写回路径。换回提交前的模式与显示器唤醒不受 bit0 影响（显示器唤醒独立使用 bit4 / bit5，见[模式设置 › 注册表开关](../../topology/mode-set/reference.md#注册表开关)）。

### 显示器唤醒

显示器电源与 Commit 换模式共用内部纯尝试函数 `RkgDispPort0TryModeLocked`（调用方已持 `Disp->Lock`），但失败处置完全解耦，不存在“持 `Disp->Lock` 重入调 `RkgDispPort0SetMode` 或在锁内收重写回线程”的例外：

- 唤醒路径在进入 `Disp->Lock` 之前，由 `RkgDispPortPowerRequest` 先在锁外调 `RkgDispPort0RetryStop` 收掉可能仍在运行的 Commit 失败 10 秒重写回线程。
- 持 `Disp->Lock` 后，`RkgDispPowerProgram` 先经 `RkgDispCalcPowerPort0Geom` 按三级次序求解完整窗口几何（优先使用关停前或关闭期间提交保存的 `Port0Geom`，缺失时回退至传入端口 0 的源提交模式，最后回退至既有 `Port0Win`），再调用 `RkgDispPort0TryModeLocked`（`CheckRelockClock = FALSE`）执行六步点亮。
- `RkgDispPort0TryModeLocked` 绝不调用 `RkgDispModeRestoreBody`，绝不调用 `RkgDispPort0RetryArm`，也不在锁内调用 `RkgDispPort0RetryStop`。上电尝试失败时由 `RkgDispPowerProgram` 经 `RkgDispCalcPort0PowerOnNextTry` 回落 1080p60（保持原桌面窗口并将原源整屏缩放到 1920×1080）；若仍失败（或请求本身就是 1080p60），由 `RkgDispModeOffLocked` 关停输出并清 `Tgt[0].Connected`，放锁后向系统报告断开，见[显示器电源的设计](../../monitors/monitor-power/design.md)。

### 并发与加锁

| 项目 | 规则 |
|---|---|
| IRQL | 快照、写回、换模式与重写回都是 PASSIVE；提交后等自清用 `KeDelayExecutionThread`，一次 5 ms |
| 锁 | 快照与写回本体自己不拿锁，锁由调用方定。快照在 `RkgDispStart` 里调，调用者持 `CtlLock`；停止设备经 `RkgDispRestorePort0` 写回，不拿 `Disp->Lock`；换模式失败与 10 秒重写回持 `Disp->Lock` 调本体 |
| 为什么这样不死锁 | 等两条线程退出时手上没有 `Disp->Lock`，最多有 `CtlLock`；两条线程都不拿 `CtlLock`。重写回线程等锁时也等取消事件，取消后不再要锁 |
| 与别的路径互斥 | 写回必须与换模式的写入、热插拔线程互斥：三者都改 VP2 与接口位。停止时系统已经不再并发调显示 DDI，两条线程也已停 |
| 映射 | 快照与写回各自经 `MmMapIoSpaceEx` 映射 PHY0、HDMI0，用完立即解映射，不缓存到设备扩展；基址从端口描述表取 |
| 分配 | 快照的值存在设备扩展里的定长数组，容量由 `C_ASSERT` 核对；判定时钟时临时从池里分配一份计划缓冲（三个候选共用） |

被否决的做法：写回本体自己拿 `Disp->Lock`。停止路径的调用者可能持 `CtlLock`，再拿 `Disp->Lock` 与计划的锁序相反；停线程不需要并发访问那些寄存器。

## DSP-HDMI-P0SW-WBCHK 写回前的显示器判定

### 触发条件

当写回本体要决定写什么时，三处入口（停止设备、换模式失败、10 秒重写回）都调用同一份判定。判定只有一份纯函数 `RkgDispCalcPort0WriteBack`。

### 流程

1. 判"换过没有"：拿取快照时那台显示器的 EDID 指纹与当前缓存的指纹比。指纹是 EDID 字节的 FNV-1a 加长度（`RkgDispCalcEdidFingerprint`）；两份的指纹不一样就是换过；只有一边没有 EDID 也算换过；两边都没有 EDID（第一个口一直空着）不算换过（纯函数 `RkgDispCalcPort0EdidChanged`，五种组合见[热插拔 › design](../../monitors/hotplug/design.md)）。长度只写进日志、不参与判定（长度折进哈希是异或，不可逆，两份 EDID 长度不同不保证指纹不同）。
2. 判"当前这台收不收得下快照的时序"：像素时钟高于它的链路上限，或快照的时序要扰码而它的 EDID 没声明 SCDC，这两种都算收不下。链路上限与 SCDC 声明取 `RkgDispModeLinkInfo` 同一份读法；当前没有 EDID 时链路上限按缺省 340 000 kHz 算。
3. 按第 2 步给处置：

   | 处置 | 什么时候 | 写什么 |
   |---|---|---|
   | 整组写回 | 当前这台收得下快照的时序（与换没换过无关） | PHY0 重走、项表倒序逐项写、扫描地址与那一笔 `CFG_DONE`、扰码那一拍 |
   | 保持当前生效模式 | 当前这台收不下快照的时序 | 不按写回用的时钟重走 PHY0、不写项表的任何一项；按进写回之前的生效模式重走一次“关 VP → 点亮”（`RkgDispModeVpOff` → `RkgDispModeProgram`，与换模式第 1～5 步同一份序列，自带 PHY0 锁相环、VP2 时序、控制器、链路、lane、清 avmute 与音频），再把扫描地址交回固件帧缓冲并发一笔 `CFG_DONE`；窗口记录与待写描述不动；`CommitOk` 返回 FALSE，调用方不同步 AVI 范围；写回没有写光标图层的寄存器，非停止设备路径在待机启动延后时先补绑一次光标图层再重开光标窗口（停止设备已解绑光标，绝不补绑），Gamma 表按换模式成功的事件重装 |
   | 本口保持关闭 | 当前这台收不下快照的时序，且没有可重走的生效模式（自快照以来 PHY0 被写过）或重走失败 | VP2 进待机，生效模式记为无效（`Port0AppliedValid` = 0、`Port0LeftOff` = 1、`Port0VpStandby` = 1），原本在出图而恢复失败时写一行 `E`、进入写回前已处于关停或关输出态时写一行 `W`（处置、生效模式与失败原因）；不排 10 秒重写回，等下一次提交按换模式重新点亮 |

4. 判为"换过"时写一行 `W`：两份 EDID 的长度、快照与当前的像素时钟、选的处置。

写不写回只由第 2 步的能力判断决定，与"换没换过"无关：没换过但当前这台收不下时也不写回那一份时序。固件按 4K60 开机、接的却是一台没声明 SCDC 的显示器（根本没换线）时，采用"保持当前生效模式"那一档。

### 保持当前模式这一档的边界

- 不给这台显示器写它收不下的时序：快照里的 VP2 时序、窗口、接口位一项都不写，PHY0 不按写回用的时钟重走。
- 硬件实际出的就是进写回之前的生效模式：换模式在点亮中途失败时，PHY0、VP2 与控制器可能已是新模式的一半，重走点亮把三者带回同一组时序，换模式开头置的 avmute 也随点亮序列清掉。
- 没有生效模式、而自快照以来 PHY0 没被写过时（固件点亮之后没换过模式），硬件仍是固件点亮的那一组时序：只清待机、交回扫描地址，不重走。
- 这台显示器的 SCDC 一个偏移都不访问：扰码两格在写回判定里已经收成 0，链路设置那一拍再收一次口。
- 不保证这台显示器当场就有画面：重走的是交还前那一份生效模式，没有按当前显示器的模式表另选一个。按当前显示器的模式表另选要执行一套完整的模式选择，失败点多一个。
- 换完显示器之后，画面能不能出来取决于系统有没有提交一台当前显示器支持的模式（Linkr 是 1080p60）：系统没有提交、链路仍停在旧显示器的 4K60 上时，新显示器在交还之后仍然没有信号，要等下一次模式下发或重启才会换成它收得下的时序 `[推断]`。
- 当前没有 EDID 的那一档（拔线状态下停止设备，或开机 DDC 读失败而固件是 4K60）链路上限按缺省算，写回用的时钟高于它时也跳过快照写回。这一档交还不完整：固件时序不会被恢复，端口按当前生效的那一份重新点亮，扫描地址交回固件帧缓冲。

### "取快照时那台"怎么取

取快照那一刻第一个口的 EDID 没有读过：`RkgDispStart` 先取快照，描述符查询与模式表重建才读 EDID。照字面每次写回都判成"换过"，平常接法也要写那一行 `W`。

本模块的做法：取快照之后第一次观测到第一个口的有效 EDID 时，把它冻结成"取快照时那台"（`RkgDispModePort0EdidNote`，由热插拔线程的每秒守护、换模式与插拔处置调；热插拔那一处在拔线清缓存之前先记）。取快照时清 0（没有 EDID）。写回时参考仍为 0 而当前有 EDID，按"取快照时没有 EDID"算换过；当前也没有 EDID 时不算换过。

边界：开机后第一次观测之前就换掉的显示器（不足一秒），冻结的那一份已经是新那台，第 1 步判不出换过；第 2 步的能力判断作为最后的判断——当前这台显示器的 EDID 说收不下快照的时序，那一份时序仍然不写回。

### 扰码与 SCDC 的硬规矩

当前显示器的 EDID 没声明 SCDC 时，扰码不开、显示器的 SCDC 一个偏移都不访问，任何路径都这样。这一条在两层各收一次口：写回判定给出的扰码两格已经是 0；链路设置那一拍再收一次（上层给的 `Plan->Scramble` 在这一拍还要过这一关）。端口 1 不过这道关口：它的计划里要扰码时，链路上限那一格已经保证这台显示器声明了 SCDC。

SCDC 守护的唯一例外限于 `FirstPortModeset` = 0 且第一个口没有有效 EDID：这一档不读 EDID，没有声明可判，守护仍可能读写显示器的 SCDC。固件把 Pixio 点成 4K60 后，显示器掉配置位而 HPD 没掉时，守护是恢复配置位的唯一手段。`FirstPortModeset` 非 0 时第一个口读 EDID，没有有效 EDID 与 EDID 没声明 SCDC 都整拍跳过，一个 DDC 事务都不发；读到有效 EDID 后按声明恢复守护。判据集中在纯函数 `RkgDispCalcScdcWatchSkip`，第二个口仍只按 SCDC 声明判。

### 并发与加锁

- 判定在写回本体里、`Disp->Lock` 已持有时执行；三处入口的口径因此一致。
- `Port0SnapEdid` 用原子操作读写；写回判定读的是当前缓存与 `Tgt[0].Edid`，缓存由热插拔线程与描述符查询维护。

## DSP-HDMI-P0SW-RETRY 10 秒重写回

### 触发条件

当换模式第 1～6 步失败、按快照写回之后，`RkgDispPort0RetryArm` 排一次 10 秒后看垂直同步的写回。一次失败只排一次。

### 流程

1. `RkgDispPort0RetryArm` 起一条一次性系统线程（`PsCreateSystemThread`）。线程进门前取 `RKG_DISP.Irq.VsyncCount`（第一个口 `FS_FIELD` 的计数，只有量帧的口在加），用 `KeWaitForSingleObject` 的相对超时等 `Port0RetryCancel`，超时后再取一次。
2. 涨了（或等待被取消）：只写一行日志，不读写硬件。没涨：拿 `Disp->Lock` 再写回一次，`Where` = `retry`。
3. 等锁时同时等取消事件（`KeWaitForMultipleObjects` 的 `WaitAny`，事件在下标 0）：取消先到就不拿锁直接退出；取得锁后再读一次事件，已取消就放锁退出。只有两者都没发生才写回。
4. 线程直接调写回的本体 `RkgDispModeRestoreBody`，不经入口：入口要等重写回线程退出，线程里调就是等自己。按快照一档写回、两笔 `CFG_DONE` 都已自清、`DeskCluster` bit0 置位且桌面记录回到了 ESMART2 时，在同一把锁里把记录搬回 CLUSTER2（`RkgDispPort0DeskToClusterLive`）：与提交失败回到提交前模式那一支同一组写（关 ESMART2 与 CLUSTER2、CLUSTER2 桌面的层序），窗口由随后的翻页按主表面整张表打开。不搬时主表面是 AFBC 的翻页在 ESMART2 上一直跳过，到下一次提交之前第一个口只扫描固件帧缓冲。线程与每帧翻页并发，因此写组、`CFG_DONE`、作废层 0 几何记录与改记录在同一个中断同步例程里做，翻页要么整笔在前、要么整笔在后；之后才等提交位自清，没确认也不回滚。
5. 一次失败只排一次：`Port0RetryArmed` 用 `InterlockedCompareExchange` 抢；已经排过、或线程还在执行时只写一行日志，不再起线程。
6. 取消与回收：`RkgDispPort0RetryStop` 置 `Port0RetryCancel`，等线程对象最多 5 秒。等到了才清 `Port0RetryThread`、放引用、返回 TRUE；超时写一行 `E`、引用留着、返回 FALSE。写回入口、`RkgDispStop` 与换模式（拿锁之前，`Where` = `commit`）都经它。
7. 起线程后无法获得线程对象（`ObReferenceObjectByHandle` 失败）时，置取消事件、经句柄无限等线程退出再关句柄：事件已置位，线程第一处等待马上返回、不拿锁，这次等待很快结束。

### 并发与加锁

- 线程是 PASSIVE，用相对超时（`KeWaitForSingleObject`），不在栈上放 `KTIMER`（不用 `KeSetTimer`）：定时器对象放在线程栈上、退出时没取消会蓝屏 `0xA`。
- `Port0RetryThread` 只由排重写回与取消两处改，两处都在 PASSIVE、彼此不并发（Commit 与停止设备不同时进来）；线程自己不改这个指针。线程正常执行完后指针还在，下一次写回入口回收它。
- 取消方等线程退出时不持 `Disp->Lock`；线程等锁时也等取消事件，取消方持着锁时也不会阻塞。

## DSP-HDMI-P0SW-SET 换模式

### 触发条件

当 `CommitVidPn` 经 `RkgDispCommitPort0Mode` 调 `RkgDispPort0SetMode`，且以下三条同时成立：开关为 1、源 0 接目标 0（`Plan->TargetMask` 的 bit0）、这一源有 pinned 的模式（`Plan->HasMode`）。三条都在换模式函数里判，调用点只按 `Tgt[0].Feed` 找那一源的 Plan。复制时目标 0 的路径与扩展一样经过这里，两个口各换自己的模式。

- 模式是记账时在目标 0 报告给系统的模式表里按钉住目标模式的整组时序（有效区、总尺寸、像素时钟、有理数刷新率）精确对上的那一条（`Plan.TgtMode[0]`，与第二个口同一个纯函数 `RkgDispCalcModeMatch`）；源模式的宽高可以与之不同，由本口按路径缩放。对不上时整次提交按不支持拒绝，一笔硬件都不写；目标 0 没有 EDID 模式表或目标模式没 pin 时不动硬件。
- 已有生效模式（`Port0AppliedValid` = 1）时与 `Port0Applied` 比较，同一条时序时再比窗口几何（源宽高、行距、目标矩形与缩放计划）：都相同就一笔都不写；时序相同而窗口不同时只做第 6 步（`RkgDispPort0LayerOnly`，一笔 `CFG_DONE`）；时序不同时做六步。日志写出走的是哪一种。窗口几何记在 `RKG_DISP.Port0.Port0Geom`。
- 没有生效模式（`Port0AppliedValid` = 0：启动后第一次提交，或失败写回之后）时，纯函数 `RkgDispCalcPort0KeepFw` 把要设的模式与固件时序比：像素时钟、有效宽高、总宽高都相同，且 `Port0PhyTouched` = 0，就不写硬件、不置 `Port0PhyTouched`，把这条模式记成 `Port0Applied`，写一行 `port 0 keeps the firmware timing`。只有窗口也是固件的 1:1 窗口（源宽高等于有效区、缩放为 Identity）时才采用这一档；时序相同而窗口有缩放时只做第 6 步。判断与记录在同一次持 `Disp->Lock` 里做。

为什么要这一条：不这样做，每次启动 GPU 设备的第一次提交都按 1080p60 执行一遍六步。PHY0 复位会断一下信号，多一个失败点；`Port0PhyTouched` 变成 1，停止设备时总要重走 PHY0，"不改模式、停止时写回同值"的演练也做不了。开发板固件设的是 1080p60，与 Linkr 模式表的首选相同，因此开机后的第一次提交不重配；要设 720p 时仍然换模式。Pixio 由固件点成 4K60 时，4K60 排在模式表第一条，第一次提交 4K60 同样只记录。

`Port0PhyTouched` = 1（PHY0 重走失败过，硬件已不是固件的样子）、重走时钟为 0、VP2 读回不可用或固件设的是隔行时仍然调换模式；重走时钟为 0 时换模式在第 0 步拒绝。记下的行距取本次提交的行距（目标 0 报告的行距是系统给主表面分配的行距，见[窗口的行距](#设计选择)；1080p 是 7680，与固件窗口相同），只在 `Port0Win` 不知道时用。

- 调用点放在第二个口的动作之后：第二个口先按自己的模式点亮或换模式，再动 VP2 的时序。
- 复制时两个口各用自己的视频端口与时序，改 VP2 的时序只影响目标 0 自己的画面，不影响第二个口。

### 提交之后的音频包

固件不打开第一个口的音频包。每一种提交结果之后，音频包都要按当前字符率开着：

| 提交结果 | 日志 | 音频 |
|---|---|---|
| 换模式（六步） | `port 0 commit: … applied (…)` | 第 6 步之后、放锁之前配置一次，不看记录 |
| 沿用固件时序 | `port 0 keeps the firmware timing: …` | 音频包没打开或字符率变了时配置，否则不写 |
| 只做第 6 步 | `port 0 commit: … layer only` | 同上 |
| 时序与窗口都没变 | `port 0 commit: … no register written` | 同上 |
| 显示器关着，只记模式 | `port 0 commit: … recorded, no register written: the display is off …` | 不配置，唤醒时换模式或写回之后配置 |
| 换模式失败、按快照写回 | `port 0 restore (commit-fail) …` | 写回之后配置，不看记录 |

- 后三种结果的判定与配置都在记下生效模式的同一次持 `Disp->Lock` 里，与换模式那一次配置同一把锁。不改换模式第 1～5 步的寄存器序列与 SCDC 守护；音频的每一笔仍逐笔过访问白名单。
- 开发板上这三种结果覆盖的情形：冷开机的第一次提交（固件 4K60，源 1920×1080 缩放，结果是 `layer only`）、只改源分辨率、显示器重新接上之后系统按保存的配置提交（`no register written`）、重启 GPU 设备之后的第一次提交。
- 字符率按生效模式、实际线路位深与最近一次写进硬件的编码计算，与换模式那一次相同；换模式之后紧跟的 `layer only` 因此判为已打开，不重写。判序、"已打开"的记录与日志见 [HDMI 音频 › platform.md › 第一个口的执行时机](../../audio/platform.md#第一个口的执行时机)。

### 开关为 0 时的行为

开关为 0 时，第一个口与接管时逐项相同：读取路径全部在入口拒绝，写回也不做，子设备 0 返回"没有描述符"、OS 用通用监视器。

| 路径 | 开关为 0 | 开关非 0 |
|---|---|---|
| 启动时的快照 | 照取，只读 | 照取，只读 |
| 停止设备时的写回 | 一个寄存器都不写 | 按快照倒序写回一次，每项都写 |
| 读第一个口的 EDID | 不做，返回 `STATUS_NOT_SUPPORTED` | 经 hdmi0 的 I2CM 读，另过时钟守卫与访问白名单 |
| 子设备 0 的描述符 | 返回 `STATUS_MONITOR_NO_DESCRIPTOR` | 缓存空着、没有读过时先经 hdmi0 读一次 EDID，再按 `Tgt[0].Edid` 缓存返回；读不到返回 `STATUS_MONITOR_NO_DESCRIPTOR` |
| PHY0 的写入 | 一个位都不写，锁相环与 lane 留给固件 | 放行，端口表的三项都齐 |
| hdmi0 的控制器配置 | 一个偏移都不访问 | 换模式第 1 步之前只读核对固件做好的一次性准备，通过后照第二个口的写法配置，每笔过访问白名单 |
| 目标 0 的模式表 | 不建，只有接管模式一条 | EDID ∩ 有锁相环参数，与目标 1 同一条规则，固件模式排第一 |
| 目标 0 报告给系统的时序 | 每条模式都报告 VP2 读回的固件时序 | 每条模式报告它自己的总尺寸、像素时钟与刷新率 |
| 换第一个口的时序 | 不做 | 提交的模式变了就做；没有生效模式时，提交的就是固件时序则不做 |

- 开关的读点在快照入口：`RkgDispModeReadFirstPortModeset` 读一次 `Parameters\FirstPortModeset`，读成功与否都只读一次，之后 Commit 与 Stop 只看字段。
- 读点在快照入口而不是 `RkgDispStart` 的开关那一批：`Start` 必经这条路径，改开关要重启 GPU 设备，读一次就够；`GpuDisplay` = 0 时不读注册表，直接记缺省。
- 开关为 0 时快照照取：写回与失败回退要一个基准，而读寄存器不改硬件。
- 两处写入入口把开关判在端口表检查之前：开关为 0 是最常见的拒绝原因，日志要写得出是哪一项、取值多少。
- 子设备 0 一直报出（`PortMask` 含 bit0），开关只改描述符与 EDID 读，不改子设备是否上报。

### 流程

1. 校验：与第二个口同一个入口 `RkgDispModeUsable`。按这一次的线路编码与位深（与点亮序列同一份，取自 `RkgDispModeDeepPickEx`）查锁相环参数、VP2 时序与链路计划。任一条不通过就一笔硬件都不写，只写一行日志。
2. 校验通过后、拿 `Disp->Lock` 之前，先经 `RkgDispPort0RetryStop(Disp, "commit")` 取消上一次失败排上的 10 秒重写回并等线程退出。等不到（5 秒超时）就拒绝这次换模式：一笔不写、不写回、不排重写回，写一行 `W`。理由：失败后 10 秒内又换模式成功时，旧线程到点没看到垂直同步，会把快照写回到新模式上，而且不清 `Port0AppliedValid`，记录与硬件对不上。
3. 拿 `Disp->Lock`，持到六步做完：

   | 步 | 做什么 | 提交点 |
   |---|---|---|
   | 0 | 写回用的时钟为 0（`NOCLOCK` / `UNREAD`）就拒绝；新窗口没有几何（宽高或行距写不进窗口寄存器）就拒绝；再只读核对固件做好的一次性准备（GRF 复用、HPD 通路、`GRANT_SEL`、TX_ON），一笔不写 | 无 |
   | 1 | 停止出图：VP2 进待机（`DSP_CTRL` 置 standby），等 `DSP_HOLD_VALID`（`RkgDispModeVpOff`；本驱动点亮过的口按撤回序列，固件点亮的口只进待机）。进待机之前先关本口开着的叠加窗口（`RkgDispMpoPortClose`）与光标窗口（`RkgDispCursorPortOff`：只把 `WIN_EN` 写 0、记录 `CursorPort[0].WinOn` 清 0，不撤回图层），两者各在中断同步里一笔、不等，再按[进待机之前关桌面窗口的三种情形](#进待机之前关桌面窗口的三种情形)关当前桌面窗口，停用 CRTC 之前先停用其上的全部平面 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1011-1050]；关不上只写一行 `W`，不中止换模式。叠加窗口等下一次多平面翻页重开 | 一笔端口 0 的 `CFG_DONE`，等待机回执 |
   | 2～5 | 两个口共用的点亮序列 `RkgDispModeProgram`：PHY0 锁相环 → VP2 时序（`RkgDispVpLightUp`：同步极性 `VO1_CON0` `[6:5]`、接口位按参考的取值、五笔时序寄存器、`DSP_CLK_CTRL` 的分频、`DSP_CTRL` 整字一笔且 standby 清 0、背景与 `OVL_CTRL` 本 VP 位、两个后处理、`bg_dly`（`pre_scan_max_dly` 取 VP2 的 52）与 `LINE_FLAG`）→ hdmi0 控制器（AVI 参数在这里按当时的 EDID 算）→ 扰码与显示器 SCDC（见 [HDMI 2.0 高码率 › 开扰码的顺序](../hdmi20-tmds/design.md#开扰码的顺序)）→ PHY0 lane → 清 avmute → 音频包与 DRM 信息帧 | VP2 时序一笔 `CFG_DONE`，等自清；其余不经 VOP2 |
   | 6 | 当前桌面窗口（ESMART2；`DeskCluster` bit0 换到 CLUSTER2 后是 CLUSTER2）：关窗口（`RkgDispDeskClose`，只清使能位）；记录还是 ESMART2（整组写回移回过）且换窗前置满足时把记录移回 CLUSTER2（`RkgDispPort0DeskToClusterClosed`：两个窗口的关窗位与层序一笔 `CFG_DONE`，见[10 位主表面扫描的设计](../../hdr/argb10-scanout/design.md)的"桌面窗口的来源"；接管时 VP2 不出帧的情形记录在接管时已是 CLUSTER2）；把本次提交的窗口几何（源宽高与行距、目标有效区与缩放计划）记成待写描述（`RkgDispPort0DeskWant`）；背景色（目标矩形没铺满有效区时的边框）由点亮序列按编码写好，这一步不写。窗口由后到的翻页按新主表面写整张表，桌面窗口的线路格式转换位按本口在出的编码并在整张表里。这一步成功之后按本口所接的源当前的形状与位置重开光标窗口（`RkgDispCursorPortOn`），屏幕位置按新几何重算 | 关窗口那一笔 `CFG_DONE`，等自清 |

   顺序照 Linux 的停用与启用：先停止出图、再改像素时钟，VP 时序提交之后再写控制器 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1011-1050、1941-1947]。

4. 第 1 步起失败时按 [DSP-HDMI-P0SW-REV](#DSP-HDMI-P0SW-REV%20整组写回与停止顺序) 的处置写回并排重写回，随后由 Commit 带回提交前的模式（[写回快照之后回到提交前的模式](#写回快照之后回到提交前的模式)），`CommitVidPn` 返回失败。

### 第 0 步的核对与拒绝

- 第 0 步先判写回用的时钟（`Port0RelockKhz`）与内核几何，再只读核对一次性准备。任何一项不过时一笔不写：硬件与 `Port0Applied` 都还是换模式之前的样子。
- 重走时钟为 0（`NOCLOCK` / `UNREAD`）时写一行 `E`，写出结论码与原因；它只在 PHY0 的 12 项没取全、或 VP2 时序读回不可用而 PHY0 又没在出像素时钟时成立。
- 核对在第 1 步之前，不通过时一笔不写。日志一行 `port 0 one-time prep check failed … no register written`，原因在 `disp.hdmi:` 那一行（块、偏移、读到的值、期望）。
- 核对必须在第 1 步之前：第 1 步先置 PHY0 的 lane 复位（`SOFTRST_CON03` 的 `0x2000`），这一位不在快照里，核对放在后面再失败时写回放不开它，第一个口会一直黑屏。
- 控制器配置开头那道核对留着，因此核对通过时日志里有两行 `prep check: firmware state ok`：一行在第 0 步，一行在第 3 步。
- 第 0 步只拒"新窗口没有几何"：关图层不需要任何缓冲，只要几何写得进窗口寄存器，第 6 步一定有路可走（写地址或关图层等缓冲）。例外是"没有可用的固件帧缓冲"：那时第 6 步返回失败并写回快照，第 0 步不判它——判它要多带两个参数，而接管失败时换模式根本不会进来。
- 第 1 步起落到 `RkgDispModeProgram` 的点亮序列，第二个口与第一个口同一个函数，CRU 一步按端口取：第一个口把 `dclk_vop2` 切到 PHY0 的像素时钟（`CLKSEL_CON112` 的 `[12:11]` = 1），已经是目标值时一笔不写。

### 进待机之前关桌面窗口的三种情形

第 1 步关桌面窗口之前先读 VP2 的 `DSP_CTRL`（生效读回与软件缓存，`RkgDispCalcVpStandby`：两边都带 bit31 待机位才算在待机，与 `RkgDispVpStandby` 的"已在待机"同一口径），再按 `RkgDispCalcPort0LayerEnWrite` 给出的寄存器与掩码逐笔读回使能位的生效值（全 0 记为窗口已关），由纯函数 `RkgDispCalcPort0CloseWait` 定做法。换模式与唤醒共用这一段：显示器唤醒经本函数按生效模式重做六步，第 1 步同样走到这里。

| 情形 | 条件 | 做法 |
|---|---|---|
| `WAIT` | 不在待机：提交位会自清 | 照旧写关窗口并等提交位自清（关窗口入口的现做法） |
| `SKIP` | 在待机、窗口已关：关显示器第 3 步已关过桌面窗口、第 4 步才进待机，唤醒重做换模式时就是这一格 | 一笔不写、不等，写一行 `I`：`the desktop window N is already closed and vp2 is in standby (dsp_ctrl 0x…): nothing to close, no wait` |
| `NOWAIT` | 在待机、窗口还开着 | 写关窗口的笔、不等：待机的口不取影子寄存器，提交位不会自清，等只会等满轮询预算；待机解除（点亮序列清 standby）时随下一笔提交生效，写一行 `I`：`vp2 is in standby (dsp_ctrl 0x…): desktop window N close written without waiting, it takes effect when the standby is cleared` |

`WAIT` 与 `NOWAIT` 里关窗口入口返回失败仍写 `W`（`the desktop window was not closed before standby`）并继续换模式，与改前相同。开发板实测：VP2 待机读回 `dsp_ctrl 0x8001000f`，出图值 `0x0001000f`、`0x0000000f`；改前唤醒路径的三行是 `cfg_done after closing the desktop window did not self clear` → `the desktop window was not closed before standby` → `port 0 standby: already in standby`，前两行 W 在 `SKIP` 一格不再出现。

### 与第二个口那条路的差别

| 项 | 第二个口 | 第一个口 |
|---|---|---|
| 上电前提与一次性准备 | 核对后自己做（GRF 复用、TX_ON） | 只读核对、不写：固件早就给第一个口做好了，GPIO4 归 Windows 的 GPIO 驱动 |
| 点亮序列 | `RkgDispModeProgram`（端口 1） | 同一个函数（端口 0）；失败时序列里不撤回，由调用方按路径处置（Commit 写回快照，上电回落 1080p60 或关输出） |
| CRU 与 `DSP_IF_*` 接口位 | 按点亮序列写 | 接口位按点亮序列写（取值与固件留下的相同）；CRU 的 dclk 源同样按点亮序列写（`CLKSEL_CON112` 的 `[12:11]` = 1，已是 PHY0 时一笔不写） |
| 失败 | 先换回提交前的模式，再失败按 1080p60 重做，仍失败关输出、上报断开 | Commit 换模式路径：按快照写回固件时序、排 10 秒重写回，提交前的模式不是固件时序时再换回它；显示器上电路径：与第二个口一致，先回落 1080p60 重试（请求的模式已是 1080p60 时不重复试），仍失败按端口 0 关停步骤关输出、`Tgt[0].Connected` = 0、置 `Port0LeftOff` = 1 并放锁上报断开，不在运行中写回固件快照 |
| 同步极性 | 写 `VO1_CON0` 的 `[8:7]` | 写 `VO1_CON0` 的 `[6:5]`（hiword 写，同一个 `RkgDispVpLightUp`），快照有这一项，写回还原固件的值 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1716-1719] |
| 视频端口一层的记录 | 撤回时清 | 固件点亮时没有记录；按快照写回之后由 `RkgDispVpForget` 清掉，下一次换模式从进待机开始 |
| `pre_scan_max_dly` | VP1 的 54 | VP2 的 52（开发板读回固件的 `0x6E8` = `0x34000000`） |

### 并发与加锁

- `RkgDispPort0SetMode` 校验并收掉重写回线程之后拿 `Disp->Lock`，一直持到六步做完，六步硬件动作都在锁内；第 6 步读写 `Port0Win` 用 `InterlockedCompareExchange64` / `InterlockedExchange64`（翻页在 DISPATCH/DIRQL 读它，不拿这把锁）。
- Commit 侧不额外拿锁做硬件动作：`RkgDispCommitPort0Mode` 只在读模式表、比较与记录生效模式时拿一次锁，放锁后才调换模式函数。
- 与停止路径互斥：停止时系统已不再并发调显示 DDI；`RkgDispStop` 先停热插拔线程与重写回线程再写回、交还，因此停止期间没有别的线程改寄存器。

## DSP-HDMI-P0SW-BUF 桌面窗口的待写描述

### 触发条件

换模式第 6 步、时序不变而只换窗口的提交、取快照、按快照写回与显示器关着时的提交。

### 规则

第一个口的桌面窗口只有一份待写描述，翻页是它唯一的写点。参考在一次原子提交里同时换时序与平面，平面更新每次写
整份窗口状态 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490、2014-2028]；WDDM 的提交与新主表面的
翻页分两次到达，因此描述先由提交记下（`RkgDispPort0DeskWant`，PASSIVE、持 `Disp->Lock`），再由后到的翻页按新主表面
写整张窗口表，与地址同一笔 `CFG_DONE`。翻页一侧的规则见
[翻页 › 桌面窗口：一份描述、一个写点](../../scanout/flip/design.md#桌面窗口：一份描述、一个写点)。

| 时机 | 描述 | 硬件 |
|---|---|---|
| 换模式第 6 步 | 新几何，提交号取输出到目标 0 的源当前的提交号 | 关窗口（VOP2 只出背景色），等翻页按新主表面重开 |
| 时序不变、只换窗口（`RkgDispPort0LayerOnly`） | 新几何，提交号同上 | 不写寄存器：窗口仍按旧几何扫旧缓冲，直到翻页送来属于这次提交、宽高等于新几何的缓冲 |
| 取快照、按快照写回 | 读回的固件窗口 1:1，提交号 0（不限），记成已写 | 写回已把窗口、使能位与 `FwScanPa` 写进同一笔 `CFG_DONE`；之后配不上固件窗口的缓冲不写，窗口留在固件帧缓冲上 |
| 显示器关闭期间的提交 | 保留既有待写描述，另将本次提交的完整几何记录进 `Port0Geom`（置 `Port0GeomValid`），不清空 `Port0Win` 也不修改 `Port0WantDone` | 不写寄存器、不发布给翻页；唤醒按记下的模式与 `Port0Geom` 重做换模式 |

- 描述记下 2 秒之后仍没有翻页把它写成时，第一个口的垂直同步上报写一行 `W`（`port 0 window description … not
  written after … ms`），带最近一笔翻页不写它的原因；每份描述只写一次。
- 第 0 步与"只换窗口"只拒几何不成立的新窗口（宽高为 0、装不进窗口寄存器，或行距不是 4 的倍数，
  `RkgDispCalcPort0LayerFits`）：第 6 步只关窗口、记描述，不需要任何缓冲。
- 第一个口只扫描配得上描述的缓冲，越界读因此不会发生：宽高等于描述的源宽高、行距与长度装得下，整张表按缓冲自己
  的行距写 VIR。
- 硬件光标（`HwCursor` = 1 时的 ESMART3）在换模式与关停的第 1 步只关窗口、不撤回图层，`CursorLayer[0].Bound` 不变：换模式失败的整组写回、唤醒、10 秒重写回与停止设备都按 `Bound` 判是否重绑，这几处的判据因此不变。换模式成功后由第 6 步之后的 `RkgDispCursorPortOn` 重开；失败时由整组写回之后的光标一步重绑并重开；关停之后由唤醒补写。`HwCursor` = 0 时 ESMART3 归图层池，作叠加窗口时随第 1 步关掉。
- 翻页之外重写桌面窗口的路径（休眠恢复、显示器唤醒）按最近一次翻页记下的主表面与翻页同一个判定选写法
  （`RkgDispDeskRewrite` → `RkgDispCalcDeskFlipPlan`）：配得上描述写整张表，配不上不写本口，不改为扫描固件帧缓冲。
  停止设备交回写固件帧缓冲之前按 `Port0Win` 判固件帧缓冲装不装得下窗口（`RkgDispCalcPort0FwFit` →
  `RkgDispCalcPort0ScanPick`）。

## DSP-HDMI-P0SW-MTBL 目标 0 的模式表

### 触发条件

当系统枚举目标 0 的模式、或第一个口的 EDID 缓存变化后重建时，`RkgDispPortModeTable`（两个口同一个函数）按纯函数 `RkgDispCalcPort0Table` 一次给出目标 0 的模式表。

### 流程

1. EDID 给出的模式 ∩ 有锁相环参数（`RkgDispHdptxRopllFromPixelClock` 回 1，两个口用同一个函数；换模式第 1 步取参数也是它），规则与第二个口相同：`RkgDispCalcPort0Table` 直接调用目标 1 的过滤 `RkgDispCalcPort1Modes`，不回落 1080p60。模式列表同样取写缓存时按 `RkgDispEdidLimitsFor` 解析好的 `Tgt[0].EdidModes`：像素时钟上限 = min(`HdmiMaxPixelKhz`, 600 000) 再与这台显示器的链路上限取小，宽高不超过 4096×2304。开关低于 594 000 时 3840×2160@60 在解析那一步就没了。
2. 固件点的模式在表里时挪到第一条，其余保持 EDID 解析顺序；不在表里时顺序不变，首选是 EDID 的首选。固件模式由 `RkgDispCalcPort0FwMode` 拼：像素时钟取固件实际在出的那个（`Port0SnapClockKhz`），有效宽高与总宽高取 Start 读回的 VP2 时序；它不为 0（`EXACT` / `RATE`）、读回可用且不是隔行时才有固件模式。`RkgDispCalcPort0KeepFw` 用同一个函数，排第一的那条因此一定判"与固件时序相同"。
3. 报告给系统前按宽高与有理数刷新率去重（`RkgDispCalcPort1ReportModes`），与第二个口相同；固件模式排第一，去重时留下的就是它。
4. 表为空（EDID 没读到，或没有一条有锁相环参数）时目标 0 退回接管模式，与开关为 0 时相同。

模式表的容量与第二个口相同，是 EDID 解析的模式上限（32 条）。表里每一条都按自己的时序报告，换模式六步按任意时序设计：锁相环先查表、再按算式；链路设置按这条模式的链路计划决定扰码与是否访问显示器的 SCDC，没声明 SCDC 的显示器不出高码率模式。

### 表不按固件帧缓冲的长度过滤

换模式第 6 步在两条路都不够长时关图层、等翻页送来够长的缓冲，固件帧缓冲因此不是"能不能切"的前提。当固件点成 1080p 而第一个口接 Pixio 时，表里照样有 3840×2160@60；当没接显示器开机（固件 640×480）之后接上 Linkr 时，Linkr 的模式照样进表，第一个口能换到 1080p60。

下表的条数按开发板实测的两份 EDID 原文计算（主机单测 `D77 port0 edid table`）：

| 第一个口接的显示器与固件点的模式 | 目标 0 的模式表 | 第一次提交 |
|---|---|---|
| Linkr，固件 1080p60（平时的接法） | 11 条、去重后 10 条，与 Linkr 接第二个口时逐条相同，首选 1080p60（固件模式） | 1080p60，只记录、不重配 |
| Pixio，固件 4K60 | 12 条、去重后 10 条，与 Pixio 接第二个口时逐条相同，首选 3840×2160@60（固件模式） | 3840×2160@60，只记录、不重配 |
| Pixio，固件 1080p60（例如换线后接上） | 同上 12 条，1080p60 挪到第一条，3840×2160@60 排第二；切到 4K60 时第一个口先关图层等 4K 缓冲 | 1080p60，只记录、不重配 |
| 没接显示器开机（固件 640×480），之后接上 Linkr | 11 条，首选 1080p60 | 1080p60，执行六步（第一个口从 640×480 换到 1080p） |
| Pixio，`HdmiMaxPixelKhz` = 297 000 | 8 条、去重后 7 条，没有 3840×2160 | 首选 1080p60 |

### 每条模式报告给系统的时序

- 开关非 0 时目标 0 每条模式按它自己的时序报告：总尺寸与像素时钟取模式本身，刷新率是有理数（像素时钟 / 总列 × 总行），行频 = 像素时钟 / 总列数。目标模式、监视器源模式与 DescribeAllocation 的刷新率三处同值：前两处按与模式表对齐的去重列表报告（与第二个口相同），DescribeAllocation 回提交时记下的主路径目标模式的刷新率。同一宽高有几种刷新率时（例如 Linkr 的 1920×1080@60 与 @30），每条各报告自己的时序。
- 共用固件时序时，720p 与 1360×768 报告成总 2200×1125、148.5 MHz；1600×1200@30 装不进 1125 行，改用 CEA 的消隐量后报告成 60 Hz，实际输出是 30 Hz。
- 1080p60 按模式计算出的总 2200×1125、148.5 MHz、60 Hz、行频 67 500 Hz 与按 VP2 读回计算的固件时序完全相同。
- 开关为 0、模式表为空（EDID 没读到）时不带模式表，报告方式与接管时相同。

### 首选怎么到系统

驱动在三个回调里都把目标 0 模式表的第一条报告成首选：`DxgkDdiRecommendMonitorModes` 的监视器源模式集第一条标 `D3DKMDT_MP_PREFERRED`；`DxgkDdiEnumVidPnCofuncModality` 新建的目标模式集第一条标 `D3DKMDT_MP_PREFERRED`；`DxgkDdiRecommendFunctionalVidPn` 把每个目标模式表的第一条 pin 住。三处都经 `RkgDispTargetModeTable` 取 `Tgt[0].Mode`，排一次序三处同时生效。

实际起作用的是前两个回调：开发板实测日志里没有 `disp.vidpn: recommend functional` 行，系统开机时恢复此前为这组显示器保存的拓扑与模式，不调 `RecommendFunctionalVidPn`。保存的若是 1080p60，第一次提交就是一次真的换模式。系统还会按描述符里的 EDID 自己建一批监视器模式，Pixio 的 EDID 首选是 4K60 `[推断]`。

排序只看固件模式，不看当前生效的模式：切到 1080p 之后再枚举，4K60 仍排第一，首选不会跟着当前模式来回变。

### 并发与加锁

- 每次枚举按当前 EDID 缓存重建；重建入口在 `Disp->Lock` 里读缓存与快照字段，纯函数不访问寄存器。

## DSP-HDMI-P0SW-ACC hdmi0 的访问守卫与 SCDC

### 触发条件

当第一个口要访问 hdmi0 的寄存器（控制器配置、EDID 与 SCDC 读取、快照与写回的 HDMI0 块、音频配置）时，先过时钟守卫与访问白名单；I2CM 每次软复位之后先丢弃一笔。

### 时钟守卫

- 先读 `CMU_STATUS`（`0xB0`，它本身可读）：三路时钟（IPI、VIDQP、LINKQP）的 off 位全 0 才放行。取值由 `RkgDispHdmiQpCmuClocksOn` 给出，判定本体是 `dispout_calc.c` 的纯函数 `RkgDispCalcHdmiQpCmuClocksOn`（主机单测 `D95`）。
- 任一路关着时，一个 `0xB0` 以上的偏移都不读不写。读改写会蓝屏 `0x124`（参数 1 = `0x12`）。
- 三路时钟随本口 VP 的像素流开与关，CMU 重新放开有滞后（板上实测 74.25 MHz 的换模式在 VP 提交确认后 13~26 µs 读 `0x24a`，几十 ms 后 `0x255`，见 [HDMI 控制器 › platform.md](../controller/platform.md#CMU_STATUS%20与三路时钟)）。控制器配置这一个调用点因此按 100 ms 预算、5 ms 步进轮询等它开，超时仍关着时判失败——换模式第 3 步按失败写回快照，第二个口的点亮序列按失败撤回；见 [HDMI 控制器 › design.md](../controller/design.md#DSP-HDMI-CTRL-CFG%20控制器配置与%20AVI)。
- 判据在三个调用点共用：控制器配置（等它开，等不到判失败）、第一个口的 DDC 读取、快照与写回的 HDMI0 块（快照只读一次，写回在第 1 笔 `CFG_DONE` 唤醒 VP2 之后按 100 ms / 5 ms 轮询等它开，超时仍关着就整块跳过）。
- 端口 1 的读取不加这道检查：它一直这么读，守卫在点亮序列里做。

### 访问白名单

- `RkgDispCalcHdmi0Access(Off, Write)` 返回一个原因码，`Write` 非 0 表示写。名单是第二个口实际访问过的偏移，加第一个口音频配置用到的偏移（方向按 Linux 的访问方式）。
- 三个偏移读与写都返回"读了会挂住总线"：`0x40`、`0x148`、`0x804`。读它们会挂住总线，只能断电恢复。
- `0xEC` 只写不读：写 1 是 I2CM 软复位，读这一笔等于触发一次复位。

| 偏移 | 读 | 写 | 谁在用 |
|---|---|---|---|
| `0x044` `GLOBAL_SWDISABLE` | 可以 | 可以 | 音频配置：清 bit10 打开音频数据通路 |
| `0x0B0` `CMU_STATUS` | 可以 | 不可以 | 时钟守卫、音频配置的打开条件 |
| `0x0EC` `I2CM_CONTROL0` | 不可以 | 可以 | DDC 的软复位 |
| `0x0F4` `I2CM_INTERFACE_CONTROL0` | 可以 | 可以 | DDC |
| `0x0F8` `I2CM_INTERFACE_CONTROL1` | 可以 | 可以 | DDC |
| `0x0FC` `I2CM_INTERFACE_WRDATA_0_3` | 不可以 | 可以 | DDC 写显示器的 SCDC；EDK2 与 Linux 都只写不读 |
| `0x10C` `I2CM_INTERFACE_RDDATA_0_3` | 可以 | 不可以 | DDC |
| `0x820` `AUDIO_INTERFACE_CONFIG0` | 可以 | 可以 | 音频配置：I2S 输入接口与数据线 |
| `0x82C` `AUDIO_INTERFACE_CONTROL0` | 不可以 | 可以 | 音频配置：清 FIFO；只写，读会复位整机 |
| `0x864` `FRAME_COMPOSER_CONFIG9` | 可以 | 可以 | 控制器配置、快照 |
| `0x8E0` `HDCP2LOGIC_CONFIG0` | 可以 | 可以 | 控制器配置、快照 |
| `0x960` `SCRAMB_CONFIG0` | 不可以 | 可以 | 源端扰码开关；只写不读，扰码状态记在软件里 |
| `0x968` `LINK_CONFIG0` | 可以 | 可以 | 控制器配置、快照 |
| `0xA9C` `PKTSCHED_PKT_CONFIG1` | 可以 | 可以 | 控制器配置、快照 |
| `0xAA8` `PKTSCHED_PKT_EN` | 可以 | 可以 | 控制器配置、快照；信息帧入口起掩码含 bit17 `DRMI_TX_EN` |
| `0xAAC` `PKTSCHED_PKT_CONTROL0` | 可以 | 可以 | 控制器配置、快照 |
| `0xBE0`～`0xBF0` AVI 的五个字 | 可以 | 可以 | 控制器配置、快照 |
| `0xC20`～`0xC28` `PKT_AUDI_CONTENTS0`～`2` | 不可以 | 可以 | 音频配置：音频信息帧；只写 |
| `0xC60`～`0xC7C` `PKT_DRMI_CONTENTS0`～`7` | 可以 | 可以 | DRM 静态元数据信息帧：写完读回比对 |
| `0xE20` `AUDPKT_CONTROL0` | 可以 | 可以 | 音频配置：通道状态与奇偶位 |
| `0xE40` `AUDPKT_ACR_CONTROL0` | 可以 | 可以 | 音频配置：N |
| `0xE44` `AUDPKT_ACR_CONTROL1` | 可以 | 可以 | 音频配置：CTS |
| `0xE60` `AUDPKT_CHSTATUS_OVR0` | 不可以 | 可以 | 音频配置：通道状态字节 0、1；只写 |
| `0xE64` `AUDPKT_CHSTATUS_OVR1` | 不可以 | 可以 | 音频配置：通道状态字节 3～6；只写 |
| `0x3020` `MAINUNIT_1_INT_STATUS` | 可以 | 可以 | DDC |
| `0x3024` `MAINUNIT_1_INT_MASK_N` | 可以 | 可以 | DDC |
| `0x3028` `MAINUNIT_1_INT_CLEAR` | 可以 | 可以 | DDC |

- 名单外的偏移返回 `UNKNOWN`，与"只读寄存器被写"分开：日志因此能分辨"没进名单"与"进了名单但方向不对"。
- 扫描整页 16 KiB，能读 31 个、能写 38 个偏移；`0x4000` 以上一个都没有。`0x040` 不在名单里，仍是读了会挂住总线的偏移。
- 白名单在 DDC 的读写入口上落实（`RkgDispDdcRead`、`RkgDispDdcWrite`），也在第一个口的音频配置上落实（`driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpAudioRead`、`RkgDispHdmiQpAudioWrite`、`RkgDispHdmiQpAudioMod`）：每一笔按方向判定，被拒的那一笔不访问。快照与写回不过这道检查，它们靠项表里那 11 项与名单一致，单测逐项核对。快照项 `PKTSCHED_PKT_EN` 的掩码含 DRM 信息帧使能 bit17 与音频包使能 bit1/2/8/15（`0x0002B10E`）：保存值里 bit17 是 0 时，整组写回把信息帧一并停发。
- 被拒的一笔把整次读取或整次音频配置判失败并写原因（对象为端口 0、偏移、方向与写入值）：偏移写错是代码问题，不能跳过这一笔接着读或接着写。同一原因只写第一次，之后只计数。

### I2CM 软复位之后丢弃一笔

软复位之后的第一笔在数据进 `RDDATA` 之前就报告完成位，读到上一次 DDC 读剩下的字节。开发板实测：Pixio 由固件点成 4K60、系统提交 1080p 时，没有这一步的第一个口链路设置读回 `scdc tmds_config 0x90 (not valid)`，`0x90` 正是 Pixio EDID 的末字节。I2CM 的初始化与事务两层、软复位之后丢弃一笔的规则两个口相同，见 [EDID 读取与解析 › I2CM 传输](../../monitors/edid/design.md#DSP-MON-EDID-XFER%20I2CM%20传输)。

- 第一个口的 I2CM 初始化不写 SCL 计数（`0x0E0` 不在白名单里），沿用固件留下的时序。
- 丢弃那一笔访问的偏移与真正那一笔相同：`0xF4` 读改写、`0x3028` 写、`0x3020` 读，开诊断时另读 `0x10C`。都在白名单里，名单不改。
- 第一个口只在要访问显示器 SCDC 时才有 SCDC 事务：链路设置要开扰码，或要关扰码、清 `0x20`，由 `RkgDispCalcLinkSteps` 判；守护只在状态"开"时读，由 `RkgDispCalcScdcWatchStep` 判。Linkr 在第一个口时状态是"关"，它的链路上限是 340 000 kHz，表里每条模式都不扰码，这两处都是零写入、整拍跳过。
- 测试开关 `HdmiTestMask` 的 bit10（诊断行）与 bit11（不丢弃，只供对照）对两个口的 SCDC 事务都起效。

### 扰码初状态

源端的 `SCRAMB_CONFIG0`（`0x960`）只写不读，第一个口开机时由固件点亮，驱动从没写过这一偏移，读不到现值，因此这一口是不是在扰码只能按固件实际在出的像素时钟推断：8 位 RGB 下字符率等于像素时钟，它高于 340 000 kHz 记"开"，否则记"关"（`Port0SnapClockKhz` 为 0、即 PHY0 没在出或不知道时也记"关"）。EDK2 在字符率高于 340 MHz 时一定开扰码 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:997-1013]`。这一步是纯软件赋值，取快照时热插拔与重写回两条线程都没有起、设备也没有对外暴露查询，与建立显示上下文时给两个口初值"关"同一口径，不加锁。

开发板实测：第一个口的 Linkr 最高 1080p60、快照 148 500 kHz，落在 340 000 之下 → 初状态"关"。这一档决定了守护对第一个口一次 DDC 事务都不发。

### 守护覆盖第一个口：`Port0ScdcWatch`

固件把第一个口点成 4K60 而 `FirstPortModeset` = 0 时，驱动不接管它；用户把这台显示器关了再开，它那一侧的 SCDC 清零、源端还在扰码，第一个口会一直黑到重启。开关 `Port0ScdcWatch`（缺省 1）为这种情况放行第一个口的 SCDC 守护：热插拔线程那一拍复用第二个口那一份 `RkgDispHpdScdcWatch`，判据仍是 `RkgDispCalcScdcWatchStep` 与 `RkgDispCalcLinkSteps`，只在第一个口的扰码状态为"开"时经 I2CM 读写显示器的 SCDC，不写控制器其它偏移、不写源端 `SCRAMB_CONFIG0`，一拍的结构与锁的用法与第二个口一致（读只持 `Disp->Ddc.DdcLock[]`、写在 `Disp->Lock` 里、故障总线上最坏 4 笔 × 2 s）。

- 为此 SCDC 入口对端口 0 加了一个只放行 SCDC 地址（从机 `0x54`）的例外：`FirstPortModeset` = 0 时它不再整口拒绝第一个口的 SCDC，而是看 `Port0ScdcWatch`；读 EDID 对端口 0 的开关检查不变。
- 放行与否只看开关与那一拍的扰码状态（由 `RkgDispCalcScdcWatchStep` 判），不在别处再比一次状态：按扰码状态决定动不动的函数全仓库只有那一个。
- Linkr 下这条守护永不触发：Linkr 没有 HDMI 论坛能力块、第一个口的模式都 ≤ 148.5 MHz，扰码状态是"关"，守护那一拍取完状态就整拍跳过，对第一个口一次 DDC 事务都不发，hdmi0 的寄存器写入序列与没有这条守护时逐笔相同。开关为 0 时更是连状态都不取。
- 这一份守护执行在热插拔线程里。线程在两个口任一要采时起（`Hdmi1Port` 非 0，或第一个口的插拔开关 `Port0Hotplug` = 1）；两者都为 0 时不起线程，第一个口也不守护。第一个口按断开上报的时段不守护。

### 写回的链路设置

整组写回在写完各项之后，再按写回用的像素时钟调一次 `RkgDispHdmiQpLinkSet`：高于 340 000 kHz 时重开源端扰码与显示器 SCDC，否则把状态"开"关掉。这时 lane 已在出图，SCDC 写在出图期间做，与守护重写同一口径。

- `FirstPortModeset` 为 0 时换模式入口在第一行就返回、整组写回本体也不进来，这一路一笔新的 hdmi0 写都没有。开关为 1（驱动缺省值）时两路都进到链路设置；Linkr 在第一个口时扰码状态是"关"，链路步骤判为零写入，在映射控制器窗之前就返回。
- 这一处链路设置不带 `Disp->Lock`：写回入口 `RkgDispRestorePort0` 的前置条件就是"调用方不得持 `Disp->Lock`"（它要先收掉 10 秒重写回线程）。安全的原因是停止设备把两条线程都排在这一步之前收掉：热插拔线程第一、重写回线程第二、写回第三（`RkgDispCalcStopNext` 的不变量），这时这个口没有别的写入方。换模式失败与重写回那两路自己持锁调本体，不经这个入口。
- 写回这一路的链路计划不调 `RkgDispCalcLinkPlan`，因此不经它自己的七格拒绝：这里的做法只有一句"按写回用的时钟调 LinkSet"，判的是写回之后这一口实际出的那一组，模式表与回退开关都不参与它的取舍。计划的四个字段按 8 位与写回用的时钟直填（字符率 = 像素时钟、码率 = 字符率 × 10），扰码与 1/40 两格仍各取纯函数的结论（`RkgDispCalcLinkStateFromSnapClock` 与 `RkgDispHdptxPhyLaneIs1_40`），不留第二套判定。

### 并发与加锁

- 时钟守卫与白名单是纯判定，在 PASSIVE 的 DDC 与控制器配置路径上执行。
- 放在锁里的只有写 SCDC 的那一拍（`Disp->Lock`）；读只持 `Disp->Ddc.DdcLock[]`。

## DSP-HDMI-P0SW-HPD 第一个口的插拔

### 触发条件

当第一个口的插拔检测开着（`Port0Hotplug` = 1，缺省）时，热插拔线程每秒采一次电平，并按边沿调用 `RkgDispPort0Hotplug`。

### 流程

1. 拔掉：先把当前 EDID 冻结成"取快照时那台"（如果没有冻结过），再清 `Tgt[0]` 的 EDID 缓存、清目标 0 的模式表计数、置 `Port0EdidTried`，按断开上报。拔着时描述符查询与模式表重建都不访问 DDC。
2. 接上：自己经 DDC 重读 EDID，再上报连接。因此换了一台显示器，系统查到的描述符与按 EDID 重建的目标 0 模式表都是新那台的。
3. 时钟不在这一步补核：取快照时三个候选（VP2 时序、1000/1001、PHY0 反算）都已核过，快照只取一次，接上这一刻再核得到的结论不会不同。没给 EDID 开机时的 25 175 kHz 因此在开机那一行就定了（见 [DSP-HDMI-P0SW-CLK](#DSP-HDMI-P0SW-CLK%20第一个口的时钟)）。
4. 按断开上报的时段不守护 SCDC；接上之后恢复。

### 并发与加锁

- 在热插拔线程里执行，PASSIVE；改 `Tgt[0]` 的缓存与目标 0 的模式表时持 `Disp->Lock`，DDC 读写自己持 `Disp->Ddc.DdcLock[]`。
- 这一条路径不写时钟量、不读 PHY0 的寄存器。

## 依赖

- 依赖 [显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）：第一个口是 VP2 上的一块显示窗口，快照与写回按 VOP2 主窗的映射读写；目标 0 的提交由 VidPn 侧发起。
- 被 [颜色与 Gamma](../../color/README.md)（`DSP-CLR`）依赖：整组写回会重写 `DSP_CTRL`，Gamma 表的开关状态要与它同一口径。
- 被 [显示器管理](../../monitors/README.md)（`DSP-MON`）依赖：第一个口的插拔、EDID 与显示器电源恢复都经它；唤醒时电源路径在持 `Disp->Lock` 下调用内部纯尝试函数 `RkgDispPort0TryModeLocked`，不再调用快照写回。
- 被 [多平面叠加](../../mpo/README.md)（`DSP-MPO`）依赖：`DeskCluster` bit0 换窗后桌面在 CLUSTER2，本模块的项表与第 6 步要按 CLUSTER2 的写表工作。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 项表放纯函数文件 | 86 项（`ColorTransform` = 1 时 87 项）的偏移与掩码能在电脑上逐项核对，不用上板 | 直接在读写函数里写死偏移，单测只能对着代码看 | 主机单测 `D30 snap` |
| 项表只描述寄存器，值另存设备扩展 | 加一项不用动结构体的赋值逻辑；容量不够编不过 | 项表里存值、每次快照重建表 | `driver/dispout_regs.h`、`driver/dispout_state.h` |
| ESMART2 的窗口几何进快照，扫描地址不进 | 换模式改过窗口，不写回时停止设备后画面错乱；扫描地址写回时一律写成固件帧缓冲，不需要快照值 | 停止时按固件模式重算窗口再写；`YRGB_MST` 按快照值写回 | `RkgDispCalcPort0WinFromRegs`、`RkgDispModeRestoreBody` |
| Cluster 与混合器的 28 项接在光标项后面 | 写回倒序先把两个 Cluster 关掉、再写 ESMART2 的项，同一笔 `CFG_DONE` 生效：停设备与失败写回之后桌面一定回到 ESMART2，没有一帧两个 Cluster 还亮着的中间状态 | 另开一个 Cluster 块（取快照与写回按块号分派数组，多一块只多一次分派，顺序还要另定） | `driver/dispout_calc.c` 的项表、`RkgDispModeRestoreBody` |
| 缺任一 Cluster 项时 `ClusterValid` = 0，bit0 由换窗那条路判它不生效 | 换窗要改这 28 项盖住的寄存器，写回没有基准就会把第一个口留在坏状态 | 缺项时仍然换窗 | `driver/dispout_state.h`、`RkgDispSnapshotPort0` |
| 提交点按每段连续 VOP2 影子寄存器的最末一项判（共两笔 `CFG_DONE`） | `hdmi0` 的 `IPI` 与 `VIDQP` 时钟要等 VP2 解除待机出时序之后才打开（开发板实测待机下 `CMU_STATUS` 为 `0x0000025a`，`off bits 0x0a`），因此先在 `VP2 + 接口位` 末尾发第 1 笔 `CFG_DONE`（不写 `FwScanPa`）唤醒 VP2，再读 `CMU_STATUS` 写 `hdmi0` 块，最后在窗口块末尾连同 `FwScanPa` 发第 2 笔 `CFG_DONE` | 整表倒序先写窗口与 `hdmi0`、末尾只发一笔 `CFG_DONE`（VP2 仍在待机，`hdmi0` 块恒因 `off bits 0x0a` 被跳过） | `RkgDispCalcSnapRestoreItem`、`RkgDispCalcSnapCommitAfter` |
| 快照不看开关 | 只读不改硬件，而写回与回退都要基准 | 只在开关为 1 时取快照 | `RkgDispSnapshotPort0` |
| 3D 表控制项只在 `ColorTransform` = 1 时进项表，保存值清两位使能 | 开关为 0 时不访问 3D 表寄存器，项数与内容与起点逐项相同；写回时表一定关闭 | 无条件加一项，或写回时按现场值合入 | `RkgDispCalcSnapCtmSet`、`RkgDispCtmSnapForceOff` |
| 写回每一项都写 | 上板演练"写同值"要看得出写路径执行过；跳过会让两种结论混在一起 | 现值等于快照值就跳过 | `RkgDispModeRestoreBody` |
| 读改写、只覆盖本项的位 | `OVL_LAYER_SEL`、`OVL_PORT_SEL` 与接口位由两个口共用 | 整字写回 | `RkgDispCalcSnapMerge` |
| 写回的扫描地址与 `CFG_DONE` 直接写，不经唯一写点 | 唯一写点写扫描地址时总连带一笔 `CFG_DONE`，写回就成了两笔，窗口与地址可能分两帧生效 | 复用唯一写点 `RkgDispIssueBaseLayout` | `RkgDispModeRestoreBody` |
| 写回把 `FwScanPa` 与窗口放进同一笔 `CFG_DONE` | 窗口回到快照（1080p）时地址同帧回到固件帧缓冲，没有一帧按大窗口扫描小缓冲 | 窗口在写回提交、地址留给交还 | `RkgDispModeRestoreBody`、`RkgDispStop` |
| 提交判断放在每项之后、不受跳过影响 | 提交点那一项没取到时，旧写法一笔 `CFG_DONE` 都不发，写进去的窗口与时序留在影子寄存器里 | 循环后补发一笔 | `RkgDispModeRestoreBody` |
| 交回固件帧缓冲之前只按长度判它装不装得下窗口，不按行距判 | 越界读只看长度 | 行距不等也不交回 | `RkgDispCalcPort0ScanPick` |
| 源模式报系统给主表面分配的行距（宽 × 4 按 256 字节取整），不报宽 × 4 | 提交回来的行距与分配记录一致，第 6 步与第二个口的绑定按它写窗口；报宽 × 4 时宽不是 64 的倍数的模式整屏斜，每帧翻页还因"行距与提交模式不同"被降级不写 | 报宽 × 4，窗口按宽 × 4 写 | `RkgDispCalcPrimaryPitch` |
| 缺项只计跳过，不放弃整次写回 | 一项读不到不该让其余 74 项都不写 | 有一项失败就整体中止 | `RkgDispModeRestoreBody` |
| 跳过的项按原因写一行 | 上板看到计数要能查出是哪一项，不必再次上板 | 只累加计数 | `RkgDispModeSnapWhyLog` |
| 值行与计数行分开 | 合成一行 514 字节，超过 `GpuLog` 一行 494 字节的实参预算，末尾计数会被截掉 | 一行写完 | `RkgDispSnapshotPort0` |
| HDMI0 时钟关着整块跳过 | 每个偏移属哪一路时钟未查到；跳过只少一次写回，读改写会蓝屏 | 只看链路时钟，或不检查 | `RkgDispHdmiQpCmuClocksOn` |
| 开关为 0 时 hdmi0 与 PHY0 一位都不访问 | 开关为 0 时第一个口与接管时相同，写错一位会改掉固件的输出 | 仍然点亮，失败再回退 | `driver/dispout_ddc.c`、`driver/dispout_hdptx.c`、`driver/dispout_hdmiqp.c` 的入口拒绝 |
| 白名单只收第二个口访问过的偏移与第一个口的音频寄存器 | 这些偏移在第二个口或 Linux 的音频路径上已经验证过；三个挂死偏移与音频复位用的 `0x040` 连名单都不进 | 照 EDK2 的完整点亮序列或照 Linux 的全部音频寄存器访问 | `RkgDispCalcHdmi0Access` |
| 访问检查按方向判、结果分五档 | "没进名单"与"方向不对"在日志里要分得开，排障不必再次上板 | 只返回通过与不通过两档 | `RkgDispCalcHdmi0AccessName` |
| 被拒的一笔判整次读取失败 | 偏移写错是代码问题；跳过这一笔会让缓存里出现来源不明的字节 | 跳过被拒的偏移接着读 | `RkgDispDdcRead` |
| 目标 0 的模式表与目标 1 同一条规则（EDID ∩ 锁相环参数，同一上限与去重） | 换模式六步按任意时序设计：锁相环先查表再按算式，链路设置按模式的链路计划开关扰码，第 6 步关窗口、由翻页按新主表面重开。只报告开发板验过的几种模式时，第一个口接别的显示器就缺它支持的分辨率 | 只报告开发板验过的几种模式（四种旧模式与 3840×2160@60，最多 5 条） | `RkgDispCalcPort0Table`、`RkgDispCalcPort1Modes` |
| 目标 0 复用目标 1 的过滤、去重与认模式的纯函数 | 两个口的规则只写一份，两张表按宽高与刷新率逐条相同 | 给目标 0 另写一份同样的过滤与去重 | `RkgDispCalcPort1Modes`、`RkgDispCalcPort1ReportModes`、`RkgDispCalcModeMatch` |
| 固件模式在表里时排第一 | 系统把第一条当首选，第一次提交就是固件时序、只记录不重配；不在表里时首选是 EDID 的首选，与第二个口相同 | 总按 EDID 首选排，固件模式不挪；或恒把 4K60 排第一 | `RkgDispCalcPort0Table`、`RkgDispCalcPort0FwMode` |
| 换模式第 0 步只拒"新窗口没有几何" | 窗口寄存器写不进去时第 1～5 步白写一遍再写回；其余情形第 6 步都有路可走 | 第 0 步不判；或按缓冲长度拒 | `RkgDispCalcPort0LayerFits` |
| I2CM 只在初始化与出错时软复位，每次软复位之后丢弃一笔，两个口相同 | 与厂商驱动的两层相同；软复位之后的第一笔读到的是上一次 DDC 读的末字节（开发板实测） | 每次事务开头软复位并按端口、从机决定吸不吸收 | `RkgDispCalcDdcStartActs`、`RkgDispCalcDdcByteActs` |
| 换模式按系统 pin 的整组时序精确认模式 | 同一宽高在 EDID 里可能有几种刷新率（Linkr 的 1920×1080 有 60 Hz 与 30 Hz，有的显示器同时声明 60 Hz 与 59.94 Hz）；pin 回来的就是驱动报告的那一组，精确认才不会换成另一种刷新率 | 按宽高加整数刷新率 ±1 Hz 挑（59.94 Hz 与 60 Hz 分不开） | `RkgDispCalcModeMatch` |
| 一条都没有时报空表 | 退回接管时的固件时序，与开关为 0 时相同；第一个口仍由固件点着，报告一条 EDID 没给的模式风险更大 | 像第二个口那样回落 1080p60 一条 | `RkgDispCalcPort0Table` |
| Commit 换模式失败按快照写回，不重做 1080p60（仅管 Commit 路径） | Commit 期间硬件需退回固件安全态再按提交前模式带回，由 `RkgDispCalcPort0FailAction` 与 `RkgDispCommitPort0Back` 维持 | Commit 期间直接关输出 | `RkgDispCalcPort0FailAction`、`RkgDispPort0SetMode` |
| 显示器上电失败改走 1080p60 回落 → 关输出并报断开，不在运行中写回固件快照 | 运行中上电写回开机固件快照会把桌面窗口迁回 ESMART2、把扫描地址切回陈旧固件帧缓冲，并可能在换显示器后输出不兼容时序；从 `RkgDispPort0SetMode` 拆出纯尝试函数 `RkgDispPort0TryModeLocked` 供上电调用，与第二个口统一为 1080p60 回落、关输出、放锁报断开，同时消除持锁收线程例外 | 上电失败仍调 `RkgDispModeRestoreBody` 写回固件快照并排 10 秒重写回 | `RkgDispPort0TryModeLocked`、`RkgDispCalcPort0PowerOnNextTry`、`RkgDispCalcPowerFail` |
| 写回快照之后再换回提交前的模式，由 Commit 再调一次换模式入口 | 提交失败时系统以提交前的 VidPn 为准，硬件要回到提交前的模式；快照是固件模式，不一定是提交前的模式。再调一次入口走的是同一条六步与同一套失败写回；提交前的模式就是固件时序时只记录，不多断一次信号 | 在换模式入口的失败分支里递归换回（入口要多带提交前的模式与窗口几何）；只写回快照、Commit 仍返回成功 | `RkgDispCalcPort0Back`；`driver/dispout_vidpn.c` 的 `RkgDispCommitPort0Back` |
| 写回时 PHY0 按快照时的像素时钟重走初始化，不逐项写 | lane 复位不在快照里，锁相环参数也不能原地改；重走按完整的上锁顺序执行，换模式失败后第一个口才能出图 | 逐个写回 12 个锁相环寄存器；或把 lane 复位的那一位加进快照 | `RkgDispHdptxPhyRelock` |
| 只在换模式写过 PHY0 之后重走 | 没换过模式就停止设备时，第一个口不该每次都断一下信号，也不该多一个失败点 | 每次写回都重走 | `RkgDispCalcPort0PhyTouchedNext` |
| PHY0 的重走排在写回最前面 | 点亮时 PHY0 本来是第 1 步；换模式失败时复位可能已被置上，先重走，后面的写入与 `CFG_DONE` 才有像素时钟 | 按倒序放在最后、`CFG_DONE` 之后 | `RkgDispModeRestoreBody` |
| 重走用的像素时钟取快照时的 VP2 时序，读回不可用就不重走 | 写回的 VP2 时序就是快照里那组，锁相环要与它配套；猜一个时钟写错同样黑屏 | 读不到时按 CEA 的 148.5 MHz 重走 | `RkgDispCalcPort0SnapClockKhz` |
| 用 PHY0 自己的寄存器反算频率 | 寄存器记着 PHY 实际的频率，不依赖刷新率测没测到；这正是 Linux 的读回做法 | 只加 1000/1001、50 Hz 等候选再逐项比（候选永远列不全）；扩表覆盖固件可能用的所有档（固件的参数不归驱动定） |
| 逐项比通过（`EXACT`）排在反算之前 | 平常的 1080p60 行为与日志不变；12 项全同是最强的证据 | 一律按反算（改动面大，平常情形也换了日志） |
| PHY0 没在出像素时钟（`DARK`）时按 VP2 时序的时钟重走，而不是锁死 | 没有"固件的样子"可保；锁死的结果是这个口永远换不掉；按 `K` 重走与 VP2 时序自洽，接收端收不下时现有的写回前判定会保持当前模式 | 写回时把 PHY0 置在复位里；或快照时钟为 0 就拒绝换模式 | `RkgDispCalcPort0PhyLive`、`RkgDispCalcPort0SnapClock` |
| 第一个口换模式时把 dclk 源切到 PHY0 | 固件克隆时 VP2 的 dclk 不来自 PHY0，只配 PHY0 而不切源，接收端收到的 TMDS 与 VP2 的时序不同步 `[推断]`；Linux 同样切；已是 PHY0 时一笔不写 | 沿用"dclk 源由固件设好" | `RkgDispCalcVpPortParam`、`RkgDispVpLightUp` |
| 删掉接上时的补核 | 1000/1001 已在取快照时作为候选；快照只取一次，接上时再核得到的结论不会不同 | 保留补核（死代码） | `RkgDispCalcPort0HpdSteps` |
| 只有无从写回（`NOCLOCK` / `UNREAD`）时在第 0 步拒绝换模式，原因只写第一次 | 第 1 步起失败都要按重走时钟重走 PHY0；重走时钟只在 12 项没取全、或 VP2 时序读回不可用而 PHY0 又没在出时为 0。按错的时钟重走第一个口黑屏，但"对不上就记 0"会把能救的口锁死；每次提交都写一行会刷屏 | 仍然续用"核对对不上就记 0、第 0 步拒绝" | `RkgDispCalcPort0NoClock`、`RkgDispPort0SetMode` |
| 期望值照重走用的写入计划合入得出 | 核对的就是"按这个时钟重走会写成什么"，计划改了核对跟着改，不另抄一份字段到寄存器的对应 | 按 13 个参数逐字段拼出 12 个寄存器值 | `RkgDispCalcPort0SnapClockConfirm` |
| 失败后的处置做成纯函数 | "核对失败不写回、不排重写回"能在电脑上逐步核对 | 在失败路径里按原因串判断 | `RkgDispCalcPort0FailAction` |
| 停止顺序做成步骤表 | 各步的先后与"没等到线程就不写回"能在电脑上逐个组合核对 | 在 `RkgDispStop` 里按顺序直接写各个调用 | `RkgDispCalcStopNext` |
| 重写回线程等锁时也等取消事件 | 取消方等线程退出时线程不会阻塞在锁上；取消方持着锁时也一样 | 取得锁后再看取消标志 | `RkgDispModePort0RetryThread` |
| 等线程超时不当已退出：不写回、不放上下文 | 线程可能还在写寄存器、还在用上下文；放了就是蓝屏 | 超时后仍然写回、仍然释放 | `RkgDispPort0RetryStop`、`RkgDispDestroy` |
| 写回前先判第一个口的显示器换过没有，判定只有一份纯函数 | 三处入口共用写回本体里的这一次判定，口径一致；判定能在电脑上逐格核对 | 三处入口各写一遍判据 | `RkgDispCalcPort0WriteBack` |
| 当前这台收不下快照的时序时，只把扫描地址交回固件帧缓冲 | 交还的是当前这台已经在收的东西；写回快照那份时序会把一台收不下的显示器逼到不认信号 | 照旧整组写回；或按当前显示器的模式表重配一次 | `RkgDispCalcPort0WriteBack`、`RkgDispModeRestoreBody` |
| 当前显示器的 EDID 没声明 SCDC 时扰码不开、显示器的 SCDC 零读写 | 显示器没声明 SCDC 就没有 SCDC 寄存器可写，写进去反而可能把一台不认 SCDC 的显示器带偏 | 用读到的 sink version 代替 EDID 的声明；或只在写回这一条上收口 | `RkgDispCalcPort0WriteBack`、`driver/dispout_hdmiqp.c` 的链路设置关口 |
| "取快照时那台"按取快照之后第一次观测到的 EDID 冻结 | 取快照那一刻第一个口的 EDID 没有读过，照字面比会每次都判成换过，平常接法也写那一行 `W` | 在取快照时读一次 EDID | `RkgDispModePort0EdidNote` |
| 第一个口的桌面窗口只有一份待写描述，由翻页写整张表 | 提交与新主表面的翻页相隔约一帧；先写几何会让窗口按新行距读旧缓冲，整屏斜条纹（开发板实测）。描述等新主表面到了与地址同一笔写，窗口与缓冲始终配套；参考每次平面更新写整份窗口状态 | 提交里先写新几何；换模式第 6 步按正在扫的缓冲挑地址、两条路都不够长时关图层等缓冲；只换窗口时按 100 ms 超时在旧缓冲上套新几何 | `RkgDispPort0DeskWant`、`RkgDispCalcDeskFlipPlan` |
| 进待机前关桌面窗口按 VP2 待机与窗口使能位的读回分三档 | 待机的口提交位不会自清，唤醒换模式时窗口已在关显示器第 3 步关掉，旧做法每回必等满轮询预算再写两行 W；在待机而窗口还开着时写了不等，待机解除随下一笔提交生效 | 关窗口入口自己判（两个口共用，不知道本口 VP 与调用语境）；一律照旧等提交位（唤醒必超时） | `RkgDispCalcVpStandby`、`RkgDispCalcPort0CloseWait`、`RkgDispPort0SetMode` |
