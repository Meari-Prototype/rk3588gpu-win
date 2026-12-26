# 显示诊断的设计

本文件写显示诊断的状态从哪里取、两种读法的每个输出字段怎样计算。系统一侧的接口 `DXGK_DISPLAY_DIAGNOSTICS_INTERFACE` 与两个读法的入参、出参见 WDK 头 `km/dispmprt.h` 与说明页 `nc-dispmprt-dxgkddi_getdisplaystatenonintrusive.md`、`nc-dispmprt-dxgkddi_getdisplaystateintrusive.md`；头文件里的位置是 `[SDK: km/dispmprt.h:4417-4617]`。本驱动没有可参照的实现，每个字段的取法与理由写在下面。

## 两层：取快照与算字段

| 层 | 文件 | 做什么 |
|---|---|---|
| 取快照 | `driver/dispout_diag.c` 的 `RkgDispDiagCollect` | 只读本驱动已有的状态，填进 `RKG_DISP_DIAG_SNAP`；不做判定，不发事务，不写寄存器 |
| 算字段 | `driver/dispout_diag_calc.c` | 四个纯函数：`RkgDispDiagMapNonIntrusive`、`RkgDispDiagMapIntrusive`、`RkgDispDiagSampleGamma`、`RkgDispDiagUnitFloatBits` |
| 交出 | `driver/ddi_misc.c` 的 `RkgDxgkQueryInterface` 与 `driver/dispout_diag.c` 的两个读法 | 填接口，逐目标取快照、调映射函数、把结果写回系统给的元素 |

分两层的原因：判定只剩整数与位运算之后，全部可以在电脑上按真实读数逐项核对；非侵入读法、侵入读法与 Escape 0xE04 的第 2 版诊断段调同一组映射函数，三处的口径不会各自漂移。

快照只装原始量：连接态与 EDID 是否有效、链路种类与训练结果、DP 的 DPCD 能力与链路状态、模式设置的两个字段、口是否关停、出图判据的两个原始量、使能的图层数、`INT_RAW` 读数、链路上限与它的来源、伽马 LUT 的 1024 项、颜色变换矩阵。出图判据不能只装一个字段：`VpLit` 是端口 0、1 的视频口出图状态（与 0xE04 的 `Lit` 同一判据，`RkgDispVpLit` 只接受这两个端口），`DpStreamOn` 是目标 2 的 DP 视频流是否打开；取快照时两个字段都按原值填，映射按目标选用其中一个，两个不互相替代。任何"换算成枚举值"的步骤都在纯函数里。

两个读法的输出结构在本驱动自己的头 `driver/dispdiag.h` 里按镜像写（`RKG_DISP_DIAG_NONINTR` 28 字节、`RKG_DISP_DIAG_INTR` 264 字节），不包含 `dispmprt.h`。原因：纯函数文件与主机单测都不依赖 Windows 头。内核侧在内核头生效时用 `C_ASSERT` 把镜像与系统的结构逐字段对齐，大小与偏移同时与 `DXGK_DISPLAYSTATE_NONINTRUSIVE`、`DXGK_DISPLAYSTATE_INTRUSIVE` 一致。

系统的字段是 `float`，本驱动内核不做浮点：采样伽马与颜色矩阵按 IEEE 754 单精度位型存成 `uint32_t`，写法同 `driver/dispout_mpo.h` 的两个倍率常量。

## 每个字段怎样得出

判定次序就是表内行的次序：目标号越界 → 连接态 → 没接就停 → 其余各行。

| 输出字段 | 规则（先写的条件先判） | 依据 |
|---|---|---|
| `VidPnTargetId` 越界（≥ 3） | 该项 `ReturnSubStatus` = `VIDPNTARGETID_NOT_FOUND`（0x40），其余字段不写 | 子状态枚举 |
| `DisplayConnectivity` | 目标不在本驱动的端口掩码里，或 `Tgt[t].Connected` 为 0 → `NOT_CONNECTED`（1）；否则 `CONNECTED`（2） | 热插拔去抖后的连接态即报告给系统的连接态（`dispout_state.h` 的 `RKG_DISP_TARGET.Connected` 注释） |
| 没接显示器时 | 只写连接态，其余字段保持系统给的值，`ReturnSubStatus` 写 0 | 说明页原文（"just fill in DXGK_DIAG_DISPLAY_CONNECTIVITY"） |
| `DisplayLidState` | 恒 `NOTAPPLICABLE`（1） | 开发板没有盖子与内置面板 |
| `DisplayTopology` | 目标 0、1（HDMI）→ `CONNECTED_DIRECTLY`（1）；目标 2（DP）：DPCD 能力有效且 `DOWNSTREAMPORT_PRESENT`（DPCD 0x005 位 0）为 1 → `CONNECTED_INDIRECTLY_CONVERTOR`（2），为 0 → `CONNECTED_DIRECTLY`（1），能力无效 → `CONNECTED_UNKNOWN`（5）。本驱动不支持 DP MST，不报 `HUB` | HDMI 是点对点；DP 的转换器由 DPCD 0x005 声明 [推断]（VESA DP 1.4 DPCD 0x005 的定义，本机没有 VESA 原文，取 `driver/dispout_dp.h` 已有的 DPCD 能力字节） |
| `DisplayLinkState` | 目标 2：`Trained` 为 1 且最近一次链路状态的 CR、EQ、符号锁定与通道对齐全部为 1 → `STABLE`（2）；`Trained` 为 1 而状态不全 → `FAILED`（3）；`Trained` 为 0 → `FAILED`（3）。目标 0、1：走 FRL（HDMI 2.1）时按 FRL 训练结果报 `STABLE` 或 `FAILED`；走 TMDS 时 `NOTAPPLICABLE`（1） | TMDS 没有链路训练，DP 与 FRL 有（`docs/display/hdmi/frl/`、`driver/dispout_dp.h` 的 `Trained`、`LinkStatus`） |
| `DisplayModeSet` | `SetTimingValid` 与 `SetTimingActive` 都为 1 → `YES`（2）；否则 `NO`（1） | `RKG_DISP_TARGET` 的两个字段记的是最近一次被收下并生效的 `SetTimingsFromVidPn` 路径 |
| `MonitorState`（侵入） | 没接 → 子状态 `MONITOR_NOT_CONNECTED`（4），其余字段不写；目标 2：现读 DPCD 0x600（`SET_POWER`）为 D0（1）→ `READY`（1），其它值 → `NOT_READY`（2），读失败 → `NOT_READY` 并在子状态加 `ERROR_HARDWARE`（0x10）；0xE04 第 2 版块那一趟不发 AUX，按 DP 视频流是否打开推算：已开记为 D0 → `READY`，未开记为 D3 → `NOT_READY`，不置硬件错误；目标 0、1：EDID 有效 → `READY`（1），无效 → `NOT_READY`（2） | HDMI 接收端没有可读的电源状态；DP 有（`RKG_DP_DPCD_SET_POWER`）。不发 AUX 的那一趟没有读失败可言，只报由流状态推出来的结论 |
| `DisplayScanoutState`（侵入） | 本口已关停（`PortPowerOff`）或没有出图（目标 2 取 `DpStreamOn`，目标 0、1 取 `VpLit`，与 0xE04 `Lit` 同一判据）→ `DISABLED`（1）；出图但这个口上没有任何使能的图层（只有背景色）→ `ACTIVE_BLACK`（3）；否则 `ACTIVE`（2） | 0xE04 的 `Lit` 判据；图层使能位见 `docs/display/hdmi/vp-layers/` |
| `DisplaySampledGamma`（侵入） | 三个通道各 16 个采样：下标 `i` 取 LUT 第 `(i × (N − 1) + 7) / 15` 项（整数除法，`N` = 1024），值 = 项 / 1023 的 `float` 位型（就近舍入、偶数优先）；目标没有设过伽马（`TgtGammaCount[t]` 为 0）时按恒等 LUT（第 `k` 项 = `k`）；`ColorMatrix` 取该源生效的 3×3 颜色变换，没有时为单位矩阵（对角 `0x3F800000`，其余 0） | 期望值见 `calc_expect.out` 第 B 节；LUT 宽度见 `driver/dispout_regs.h` 的 `RKG_DISP_GAMMA_LUT_ENTRIES` |
| `DisplayBufferContent`（侵入） | `ScanoutBufferCrc` 恒 `UNKNOWN`（4）；`MinPixelValue`、`MaxPixelValue` 恒 0 | 本驱动不读 VOP2 的帧校验；读扫描缓冲算直方图要映射整帧，超出"不改变状态、5 秒内完成"的范围 |
| `DisplayErrorState`（侵入） | 本口 `INT_RAW` 的 `POST_BUF_EMPTY`（位 4）为 1 → `SCANOUT_UNDERFLOW`（2）；否则 `NONE`（1） | 0xE04 的 `IntRaw` 同一读数；锁存位不清（理由见下节） |
| `DisplayBandwidth`（侵入） | 目标 0、1：当拍模式的字符率（kHz）不大于 `LinkMaxKhz` → `SUFFICIENT`（1），大于 → `LINK_BANDWIDTH_LIMITED`（2），上限来源是 `NO_CAP`（没有有效 EDID 能力块）→ `UNKNOWN`（5）；目标 2：当前时序要的码率不大于 `Lanes × Rate` 的有效载荷 → `SUFFICIENT`，大于 → `LINK_BANDWIDTH_LIMITED`，未训练 → `UNKNOWN` | 0xE04 的 `CharRateKhz`、`LinkMaxKhz`、`LinkWhy`；DP 的 `Lanes`、`Rate` |
| `ReturnSubStatus` | 上面各行加的位按位或；正常为 `SUCCESS`（0）。读法不发生可见副作用，从不置 `CAUSED_GLITCH`、`CHANGED_DISPLAY_STATE` | 子状态枚举 |

补充四点：

- 链路上限的来源是 `NO_CAP` 时，`LinkMaxKhz` 是缺省的 340 000 kHz，不是这台显示器声明的值。按它算"够不够"会把结论说成确定值；上限来源为 `NO_CAP` 时带宽报 `UNKNOWN`。
- DP 的通道数为 0、每通道速率为 0 或未训练时，带宽没有可比的容量，同样报 `UNKNOWN`。
- 目标 2 没有对应的物理 HDMI 口，"视频口在出图"取 DP 的视频流已打开（`DpStreamOn`）：`RkgDispVpLit` 只接受端口 0、1，目标 2 不能填 `VpLit`。目标 0、1 直接取 `RkgDispLinkQuery` 的 `Lit[口]`，与 0xE04 是同一个值：端口掩码含这一位且这一口没有按显示器电源关停，端口 1 另要求 `RkgDispVpLit` 为真，端口 0 由固件的点亮记录决定、不看 `VpLit`。
- `INT_RAW` 是锁存的事件位，不是这一瞬间的电平；读它不算"改变状态"，清它才算。`INT_CLR` 是中断服务例程的清除源，诊断抢先清一位可能抹掉未处理的锁存事件；两个读法与 0xE04 都只读不清。代价是这一位只能说明"这段时间里出现过欠载"，数次数要看中断计数。

## 采样伽马与 float 位型

- 下标：第 `i` 个采样取 LUT 的第 `(i × 1023 + 7) / 15` 项，`i` = 0～15，整数除法。15 个间隔覆盖 0～1023，每格宽 68.2 项，加 7 是半个格宽的就近取整，取到每格的格心。下标序列为 0、68、136、205、273、341、409、477、546、614、682、750、818、887、955、1023。
- 三个通道用同一条下标，但各自从这一项自己的位段取值：本驱动的 LUT 是一个三通道合一的 1024 项表，每项 `R[9:0]`、`G[19:10]`、`B[29:20]`，三个通道分别取位、分别换算，采样点上三项可以不同。
- 目标没有设过伽马时按恒等 LUT 取值（第 `k` 项 = `k`），也就是一条直线。
- `float` 位型：`0` 写 `0x00000000`，满量程写 `0x3F800000`，其余按有理数 `值 / 量程` 求指数与 24 位有效数，余数与半个单位比较，就近舍入、正好半个单位时留偶数。期望值按这条规则计算之后存成表（`calc_expect.out` 第 B 节），单测逐个核对并检查 0～1023 全量单调不减。
- 颜色矩阵：本驱动的生效矩阵是 S15.16 定点（`RKG_DISP_CTM_Q16`），诊断只要左上 3×3，第四列的常量偏移不参与。`65536` 换算成 `0x3F800000`，`0` 是 `0`，负数只改符号位。没有生效的颜色变换时写单位矩阵。

## 持锁与 IRQL

快照由 `driver/dispout_diag.c` 的 `RkgDispDiagCollect` 取，全程在 PASSIVE 运行：`Disp->Lock` 是 `KMUTEX`，侵入读法的 AUX 读用 `KeStallExecutionProcessor` 轮询。系统也在 PASSIVE 调两个读法（头文件的原型带 `_IRQL_requires_(PASSIVE_LEVEL)`）。

取数分三段，段落就是锁的边界：

| 段 | 在 `Disp->Lock` 里 | 做什么 |
|---|---|---|
| 1 | 是 | 一次拷完软件状态：这个目标的端口掩码位、连接态、EDID 是否有效、模式设置的两个字段、口是否关停、DP 的视频流状态、DP 的缓存字段与链路状态六字节、伽马表的 1024 项（只侵入）、颜色矩阵 |
| 2 | 否 | 调 `RkgDispLinkQuery(Disp, &Link, FALSE)` 取 0xE04 的链路记录（出图判据 `Lit`、字符率、链路上限与它的来源）：`Regs = FALSE` 时它只算软件记录，不读寄存器、不发 SCDC 事务 |
| 3 | 否 | 侵入读法读本口 VP 的 `INT_RAW`、数本口使能的图层；目标 2 已接时现读 DPCD 0x600。0xE04 第 2 版块那一趟传 `NoAux = TRUE`：不现读，按 DP 视频流推算电源态 |

锁里只做内存拷贝：不读寄存器、不发 DDC/AUX、不调可能阻塞的函数。原因：`Disp->Lock` 同时护着提交、换模式与显示器电源，持锁时间一长，这些路径都要等。

放锁之后的读数：

- `INT_RAW` 与使能的图层数只在侵入读法读，`RegsRead` 记这一次读到没有（VOP2 窗口没映射时为 0，映射函数把寄存器项按 0 处理）。
- 使能的图层数按 `OVL_PORT_SEL` 里归属本口 VP 的窗口逐个读使能位（Esmart 在 `REGION0_CTRL`、Cluster 在 `WIN_CTRL0` 的 bit0），只读。
- 目标 2 的 DPCD 0x600（`SET_POWER`）用 DP 模块的 `RkgDpDpcdRead` 现读：它自己拿 `Dp->AuxLock`，要求 DP 控制器与组合 PHY 的 DP 侧已上电，失败不重试。失败的原因由 DP 模块的 AUX 失败行按地址与结果码写一次；读不到时 `DpcdSetPowerValid` 为 0，侵入读法报 `NOT_READY` 并在子状态加 `ERROR_HARDWARE`。
- 目标 2 的另一趟不发 AUX（`RkgDispDiagCollect` 的 `NoAux = TRUE`，只有 0xE04 第 2 版块用）：驱动器没有缓存过 DPCD 0x600，快照里的电源态只能由流状态给出——把 `DpcdSetPowerValid` 置 1、`DpcdSetPower` 按 DP 视频流是否打开写成 D0（1）或 D3（3）。映射函数不变，按 D0 判 `READY`、其余判 `NOT_READY`；这一趟没有读失败，子状态里没有 `ERROR_HARDWARE`。这一路回答了"显示器在不在工作状态"，但它是从流状态推出来的结论，不是显示器自己报的电源态。
- 锁序：放锁之后才拿 `Dp->AuxLock`，与 DP 模块"先 `Dp->Lock` 后 `AuxLock`"的次序不交叉。本模块不拿 DDC 锁，非侵入读法一笔 DDC/AUX 都不发。

适配器不在 D0 时不读寄存器：判据与 0xE03、0xE04 相同（`Dev->PowerState == PowerDeviceD0`，在调用方判）。不在 D0 时调用方不调 `RkgDispDiagCollect`，两个读法整体回 `STATUS_DEVICE_POWERED_OFF`，0xE04 第 2 版块的诊断段里寄存器与 AUX 来的项写 `UNINITIALIZED`（0）。快照函数没有 `PGPU_DEVICE`，这个判据因此落在调用方，与另外两个 Escape 的做法一致。

全程只读：不写任何显示寄存器、不清 `INT_RAW` 的锁存位、不发 DDC 事务，两个读法从不置 `CAUSED_GLITCH` 与 `CHANGED_DISPLAY_STATE`。

费用：非侵入读法只拷约一百字节的软件状态，加一次 0xE04 的软件记录计算，没有寄存器与事务；侵入读法另拷 4 KiB 伽马表、读约十个寄存器、发一笔 1 字节的 AUX 读（DPCD 设备回 DEFER 时由 DP 模块重发，最多 7 次）。

## 不报什么

- 帧内容（`ScanoutBufferCrc` 与直方图）：VOP2 的帧校验本驱动没有读，读整帧算直方图要映射整帧，超出侵入读法"不改变状态、约 5 秒内完成"的范围。
- 面板自刷新与多显示器同步锁：本驱动没有内置面板（eDP），同步锁没有实现，两者都不在本接口里报（它们属于诊断报告的两类，与显示诊断无关）。
- 可见副作用位（`CAUSED_GLITCH`、`CHANGED_DISPLAY_STATE`）：两个读法都不改显示状态，这两个位恒为 0。

## 与 0xE04 的关系

0xE04（`DISP_LINK`）的查询体 `RkgDispLinkQuery` 已经按口报告链路记录、生效模式、`CharRateKhz`、`LinkMaxKhz`、`LinkWhy` 与 `INT_RAW`。显示诊断的这几个字段就是同一批判据按目标重排：目标 0、1 与两个 HDMI 口一一对应，目标 2 是 DP。0xE04 的第 2 版出参在原有 272 字节之后按目标附三个 40 字节的诊断段：前四项取非侵入读法的映射，后五项取侵入读法的映射，子状态取两个映射结果的按位或。因此两条通道读到的诊断结论一致，不会出现"`gpudiag link` 说够、系统说不够"的情况。

第 2 版走"不发 AUX"的一路（见"持锁与 IRQL"）：Escape 查询里一笔 AUX 事务都不发，目标 2 的显示器就绪由 DP 视频流推算。适配器不在 D0 或 VOP2 窗口没映射时，第 2 版只填前四项与子状态，后五项为 0（未初始化）。分段布局与出参容量的选择见 `docs/kmd/diagnostics/diag-escapes/reference.md`。
