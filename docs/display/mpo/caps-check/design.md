# 能力与配置核对的设计

本文件写每源能力的取值、逐平面核对的判据与检查顺序、按源分组、两个 DDI 的计数与日志、数据结构与设计选择。
硬件与系统事实见 [platform.md](platform.md)。

## 概述

能力查询 DDI 返回每个源能放几个平面与哪些叠加操作；核对 DDI 在系统提交平面之前逐平面判它能不能放行。
两者共用图层池的规划结果与同一份层号归位规则。核对放行之后，翻页那一侧才写窗口寄存器。

## DSP-MPO-CHECK-CAPS 能力与档位

能力结构照 SDK 的 `DXGKARG_GETMULTIPLANEOVERLAYCAPS`，六项内容如下
[SDK: d3dkmddi.h:6695-6704]（`RkgDispCalcMpoCaps`，`driver/dispout_mpo_calc.c`）：

| 出参字段 | 取值 | 理由 |
|---|---|---|
| `MaxPlanes` | 池的 `Planes`（含桌面）；开关 `Mpo` 为 0 时是 1 | 系统按它决定最多提几个平面 |
| `MaxRgbPlanes` | 等于 `MaxPlanes` | 每个平面都计入 RGB 平面数 |
| `MaxYuvPlanes` | 池里叠加窗口中 Esmart 的个数（0～2，不超过平面数减 1）；只有层 0 时是 0 | 线性 YUV 只能进 Esmart（Y2R 与色度平面在它里面），Cluster 窗口只有 AFBC 的 YUV，Windows 没有那种分配（`RkgDispCalcMpoYuvPlanes`） |
| `OverlayCaps` | 平面数 2～3：YUV 平面数为 0 时 `0x00D4`（垂直翻转、拉伸 RGB、双线性滤波、高于双线性的滤波），大于 0 时 `0x00F4`（加拉伸 YUV）；平面数 1：`0x00D0`（拉伸 RGB、两种滤波，不报垂直翻转） | 见 [platform.md](platform.md) 的能力位一节；只有层 0 时不报翻转（桌面窗口不收翻转），拉伸照报；两种滤波为什么一起报见[叠加平面的滤波](../filter/design.md#设计选择) |
| `MaxStretchFactor` | 平面数 2～3：`0x41000000`（float 8.0）；平面数 1：本口桌面窗口的类别——Cluster `0x40800000`（4.0）、Esmart `0x41000000`（8.0）；求不到端口（不知道类别）时 `0x3F800000`（1.0） | Esmart 缩放器放大上限 8 倍、Cluster 4 倍；层 0 的放大按桌面窗口的类别判（见"逐平面的判据"第 10 条） |
| `MaxShrinkFactor` | `0x3F800000`（float 1.0） | 仅放不缩小。写表本身能缩到 1/8（Esmart）与 1/4（Cluster），1.0 是能力的限制，核对按同一个上限拒降采样 |

- 平面数为 0（池不可用）时六项全 0：一个叠加平面都不报，倍率也不报。
- 平面数为 1（开关 `Mpo` 为 0、池只剩桌面）时只有层 0。层 0 是桌面窗口，可以只扫分配中的一块并放大（几何与
  翻页共用 `RkgDispCalcMpoLayer0Geom`，见"逐平面的判据"第 10 条），因此照报拉伸 RGB 与两种滤波、不报垂直翻转；
  放大倍率按本口桌面窗口的类别报。求不到端口时没有类别可按，照旧报 1.0——那一刻的答案可能过时，与能力行的
  `unknown` 同一口径。
- 平面数超过每口上限（3）时回 0 并全 0：调用方传错了池。
- 当源连接两个及以上有效目标（`Src[s].TargetMask` 的低三位为 `0x3`、`0x5`、`0x6` 或 `0x7`，复制模式）时，第二个 HDMI 口
  （`RKG_DISP_PORT1`）的池仅报告桌面一个平面（`Planes` = 1，原因 `RKG_DISP_MPO_R_DUAL_TARGET`），目标 2 的 CLUSTER0
  也仅复制桌面层。能力查询仍按该源首个 HDMI 口的池返回，但核对不能仅在一个输出上启用叠加层：多于 1 个平面或含非 0 层号的
  复制源请求整次拒绝，字段文本为 `clone targets (bit mask)`、取值为 `TargetMask`，补充原因写 `clone: <共享该源的目标列表>`
  （`0x3` 保持 `targets 0 and 1`，`0x5`、`0x6`、`0x7` 分别写 `targets 0 and 2`、`targets 1 and 2`、`targets 0, 1 and 2`，
  纯函数 `RkgDispCalcMpoCloneTargetsName`），由 `dwm` 为各目标统一合成；仅单平面层 0 的请求正常进入后续核对。`clone`
  按（源，有效目标掩码）使用独立计数，同一原因仅首次输出日志，此后仅计数，不与普通池容量拒绝共用去重槽。判定是纯函数
  `RkgDispCalcMpoCloneReject`，入口为 `RkgDispMpoCheck3Body` 与翻页写清单准备 `RkgDispMpoFlipPrepare`。原因是当前多平面
  写清单与完成记录每源仅一份，目标 2 亦无叠加窗口；WDDM 核对按源进行，不能仅在一个目标上启用叠加层 [推断]。DDI 文档未写
  复制模式特例。
- 源处于立体 3D 时能力查询回 0 个平面；离开立体后第一次查询恢复按池报告，见[立体 3D](../../topology/stereo/design.md)。
- 倍率是每源一项出参。池里同时有 Cluster 与 Esmart 叠加窗口时（第一个口 CLUSTER2 桌面的布局）仍报 8.0；
  核对按平面的窗口类别收紧，Cluster 平面放大超过 4 倍拒绝（见"逐平面的判据"）。

两个倍率是 float 出参。内核不用浮点，因此按 IEEE 754 单精度位型写常量，调用方把常量原样写进 float 字段
（`RKG_DISP_MPO_STRETCH_8_BITS`、`RKG_DISP_MPO_SHRINK_1_BITS`，`driver/dispout_mpo.h`）。位型逐段核对：

| 值 | 符号 | 指数 | 尾数 | 读法 |
|---|---|---|---|---|
| `0x41000000` | 0 | `0x82` | 0 | 2^(0x82−127) = 2^3 = 8 |
| `0x3F800000` | 0 | `0x7F` | 0 | 2^(0x7F−127) = 2^0 = 1 |

开关 `Mpo` 在显示上下文建立时读一次，保留原始值（`2` 不归一成 1），改后要重启 GPU 设备
（`RkgDispCreate`，`driver/dispout_core.c`；`RkgDispMpoStartup`，`driver/dispout_mpo.c`）。两个 DDI 挂在显示 DDI 段，
启动日志缺省写 `ddi: display DDIs hooked (GpuDisplay=1, 27 entries; …)`，开关 `SetTimings` 写 0 时写 `24 entries`
（`SetTimingsFromVidPn` 与两个连接变化 DDI 都不挂；`driver/ddi.c`）。三档的行为：

| `Mpo` | 能力查询报的平面数 | 核对放行的平面数 | 适配器能力位 |
|---|---|---|---|
| 0 | 每源 1（仅桌面） | 1 | 接口 3.0 档两项都是 0；接口 3.2 档 `SupportMultiPlaneOverlay` = 1、`MaxOverlayPlanes` = 1 |
| 1（缺省） | 本口池的平面数（0～3，按当时的桌面窗口算） | 本口池的平面数 | 至少一个口的池有两个平面时置 1，`MaxOverlayPlanes` 取两个口的最大值（含桌面）；池都不到两个平面时同 0 |
| 2（探测档） | 本口池的平面数 | 每个源 1 个；一个源一组，一组的平面数超过 1 就拒，原因写 `probe mode` | 同 1 |
| 其它非 0 值 | 同 1 | 同 1 | 同 1 |

适配器能力位由纯函数 `RkgDispCalcMpoDriverCaps`（`driver/dispout_mpo_calc.c`）按接口级别、开关与两个口的池计算，
`driver/qai.c` 按它填 `DXGK_DRIVERCAPS` [SDK: d3dkmddi.h:2442 SupportMultiPlaneOverlay、:2448 MaxOverlayPlanes]：

| 结论 | 条件 | 两项取值 |
|---|---|---|
| 按池报 | 开关非 0，且至少一个口的池有两个平面 | 1；两个口池平面数的较大值，上限 3 |
| 仅报桌面一个平面 | 上一条不成立，接口级别不低于 3.2 | 1；1 |
| 不报 | 其余 | 0；0 |

- 接口 3.2 档必须报 `SupportMultiPlaneOverlay`。当接口为 3.2 时，dwm 经 DDisplay 建输出：先核对单平面，再经第 3 版入口
  翻页。适配器没报这一位时，dxgkrnl 不调驱动的核对、直接返回不支持，dwm 拆掉输出、只送关平面的翻页，桌面全黑
  （开发板实测）。因此 3.2 档在池不够时也报这一位，`MaxOverlayPlanes` 报 1。
- 只报 1 个平面足够：dxgkrnl 的核对要求每个平面的层号小于 `MaxOverlayPlanes`，第 3 版呈现要求平面数不超过它，
  单平面、层 0 两条都满足。核对与翻页仍按开关的档放行。
- 报告 `SupportMultiPlaneOverlay` 时同时置 `MpoCapsOn`，完成上报改报带 `PresentId` 的类型（见[多平面完成上报](../plane-vsync/design.md#报哪种通知)）。
- 日志：`qai: multi-plane overlay support <0|1>, max <n> plane(s) incl. the primary (Mpo <开关>, port 0 pool <n>, port 1 pool <n>)`；
  仅报桌面一个平面时行尾加 `; primary plane only: from WDDM 3.2 the desktop is presented through the multi-plane entry`。
  开关为 0 且不报时没有这一行。
- 另一行逐项写出翻页与多平面相关的其余能力项：`qai: DRIVERCAPS flip/mpo items: WDDMVersion 0x…, SupportMultiPlaneOverlay …, MaxOverlayPlanes …, MaxQueuedFlipOnVSync …, MaxQueuedMultiPlaneOverlayFlipVSync …, SupportMultiPlaneOverlayImmediateFlip …, CursorScaledWithMultiPlaneOverlayPlane0 …, MaxHwQueuedFlips …, SupportContextlessPresent …`。用途：接口 3.2 下 dwm 改走 DDisplay 输出路径，系统按这些项决定翻页走哪个入口、排几笔；对照两档日志可确认报告给系统的取值逐项相同。未赋值的项由清零后照实际值打印，低档结构里没有 `MaxHwQueuedFlips` 时打印 0。

- 能力查询 `RkgDispGetMultiPlaneOverlayCaps` 按 `Tgt[].Feed` 找 `VidPnSourceId` 所在的口，不把源号当端口号用：
  扩展时源 0 与源 1 可能各在相反的口，复制时取第一个口，`Feed` 都不匹配时用 `Src[源].TargetMask` 的第一个目标。
  找到端口后现读 `OVL_LAYER_SEL`、`OVL_PORT_SEL`、本口扫描的那个源的目标位图与光标状态，按[图层池](../layer-pool/README.md)的纯函数
  （`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoSourcePort` 与池函数）算本口的池；池不可用时平面数为 0，
  六项出参全 0。求不到端口时同样返回 0 个平面，并写出源、`Tgt[].Feed` 与 `TargetMask` 的取值：源 2 写
  `source 2 feeds target 2 and has no port of its own`，单独连接目标 2（有效掩码 `0x4`）的源 0、1 写
  `the source feeds target 2 (displayport) only and has no overlay pool`，不在拓扑中的源写
  `the source is not in the topology`。单独驱动目标 2（DP）的源没有 HDMI 叠加池，能力查询返回 0 个平面，
  核对一侧接受其满足整幅 1:1 约束的层 0 单平面请求（见"逐平面核对"）。
- `Tgt[].Feed` 与 `Src[].TargetMask` 只在 `CommitVidPn` 里写（`Src[].TargetMask` 按源、`Tgt[].Feed` 由两个源的目标位图
  重算），设备启动时 `Tgt[].Feed` 先清成"没有路径"、`Src[].TargetMask` 保留上一次提交的值
  （`RkgDispCommitVidPn`，`driver/dispout_vidpn.c`；`RkgDispCreate`，`driver/dispout_core.c`）。因此重启设备之后、
  第一次 `CommitVidPn` 之前，能力查询与核对都不知道新的拓扑：`Feed` 全不匹配，只能按上一次提交留下的位图取一个口。
  这一路的端口在能力行里写 `unknown`（见"日志行"），核对照旧按它取池与窗口：那一刻没有别的来源可查询，系统在
  `CommitVidPn` 之后还会再查询一次。
- 探查档自退出：条件与取值见下表（`RkgDispMpoProbeExitCheck`；判定是 `RkgDispCalcMpoProbeExit`，
  `driver/dispout_calc.c`）。

| 项 | 取值 |
|---|---|
| 条件 | 开关原值是 2；`ResetFromTimeout` 本次加载被调过（DDI 计数非 0）；本次加载未退过 |
| 不退的取值 | 0（本来就关着）；1 与按 1 处理的其它值（有意打开的正式档） |
| 做什么 | 经 `GpuRegWriteStateULong` 把 `Mpo` 写 `REG_DWORD 0` 进持久状态键（`DriverRegKeyPersistentState`）并刷盘，再把日志落盘；参数键里的 2 不改 |
| 不做什么 | 本次加载已报告给系统的能力与开关在内存里的值不变：适配器能力仅在初始化时查询一次，改了也收不回 |
| 在哪里判 | 三个一定在超时恢复之后的 PASSIVE 点：能力查询、核对、模式切换的设扫描地址 |
| 日志 | `disp.mpo: probe mode exit (<调用点>): <次数> timeout recovery(ies) in this load with Mpo 2; Mpo set to 0 in the persistent state (<写值状态>), flushed (<刷盘状态>); …`，写值与刷盘都成功时是 `W`，否则是 `E`。括号里另写打开持久状态键的状态；参数键里的 2 不改 |

- 开发板实测每次 `RestartFromTimeout` 完成之后 0.04～0.11 秒都有一次模式切换，因此第一次超时恢复之后很快就退。
- 超时恢复次数取 `ResetFromTimeout` 的 DDI 计数，每次加载（含 `pnputil /restart-device`）从 0 起。
- 仅在 PASSIVE 写注册表；别的 IRQL 进来时直接返回，留给下一个调用点。两个调用点同时到时用比较交换仅让一个写。

## DSP-MPO-CHECK-PLANE 逐平面核对

核对入参没有顶层源号：第 3 版的每个平面自带 `VidPnSourceId`，一次调用可以跨源
[SDK: d3dkmddi.h:6497-6512]。驱动逐平面取源号，任一个越过 0～2 就整次拒绝（字段 `VidPnSourceId`，日志写源与平面序号），
其余按源分组、逐组核对（见"按源分组"一节）。平面表里仅列要开的平面，因此每个平面都按开着处理
（`RkgDispCheckMultiPlaneOverlaySupport3`，`driver/dispout_mpo.c`；`RkgDispCalcMpoCheck3Groups`，
`driver/dispout_mpo_calc.c`）。

目标 2（DP）没有叠加平面：VP0 仅分到槽 0 的 CLUSTER0 一个窗口用于桌面扫描，其余七个窗口归属两个 HDMI 口。无论是源 2，
还是在单屏 DP 或双屏扩展拓扑下单独连接目标 2（有效目标掩码 `0x4`）的源 0、1（由纯函数 `RkgDispCalcMpoDpOnlySource` 统一识别），
核对均按同一规则处理：多于 1 个平面或层号非 0 时通过 `RkgDispCalcMpoDpTargetReject` 整次拒绝，原因分别写
`target 2 (displayport) has no overlay plane: only the primary plane is accepted` 与
`target 2 (displayport) has no overlay plane: layer 0 is the only layer`；单平面层 0 不进入两个 HDMI 口的分组数组，
而是在读取分配记录后由 `RkgDispCalcMpoDpPrimaryCheck` 核对格式、布局、无旋转、无翻转及 CLUSTER0 整幅 1:1 几何（源同时复制到
目标 2 即掩码 `0x5`、`0x6`、`0x7` 时，层 0 同样须通过该整幅 1:1 核对）。整次调用仅含单接目标 2 的源（`GroupCount` 为 0）且单平面
核对通过时直接放行；源 2 首次放行单平面时写一行 `check source 2 accepted`。非恒等的合成后参数对涉及目标 2 的源同样整次拒绝
（字段 `pPostComposition`），因为目标 2 的窗口仅按 1:1 写入。

- 格式不在核对入参里，按平面的 `hAllocation` 读本驱动的分配记录（`RkgAllocQueryFlip`）；记录读不到时拒，
  原因写 `allocation record not readable` 并附句柄与状态码。
- 核对判目标矩形用的模式宽高按组取 `Src[源].Mode`；没有提交过模式时退回该源所在口已生效的模式。
- 探测档每源前 8 次请求逐平面写一行（层号、格式、源与目标矩形、旋转、翻转、混合、颜色空间、拉伸质量、
  SDR 白点），每行写该平面自己的 `VidPnSourceId`；次数按源分开计，同一个源在一次调用里仅加一次。
  之后仅计数。次数是核对入口记的 `MpoCheckCalls`，三档都计。拒绝原因按（源，字段码）仅写第一次，之后仅计数
  （`RkgDispMpoProbeLog` 与 `RkgDispMpoLogReject`，`driver/dispout_mpo.c`）。
- 探测档按组拒平面数在读分配记录之前判：按源分组、判完组内与总数上限之后紧接着判（一组超过 1 个平面就拒，
  原因 `probe mode`，计入 `MpoProbeRejects`），到读分配记录那一步只会是组内不超过 1 个平面的请求。
  因此探测档下一组超过 1 个平面时，日志先报的是 `probe mode`，不会是 `allocation record not readable`。
- 适配器报告了 `SupportMultiPlaneOverlay` 时，qai.c 同时置 `RKG_DISP.Plane.MpoCapsOn`。系统随后给 dwm 的每帧翻页带多平面标志，
  完成上报据此改报带 `PresentId` 的类型，见[多平面完成上报](../plane-vsync/design.md)。

层号先按一条共用规则归位（核对与第 3 版翻页用同一个函数）：开着的平面层号小于本口放行的平面数，同一个层号
不能出现在两个平面上；平面不必按层号排，也不必有层 0。归位不合格时整次拒绝，字段是 `LayerIndex`（层号越过
放行数）或 `LayerIndex (used by two planes)`（同一个层号出现两次，取值是那个层号）。关着的平面也占它的层：
同一层既开又关，系统的意思说不清，按同层两次拒（`RkgDispCalcMpoLayerSet`，`driver/dispout_mpo_calc.c`）。

归位之后按下面的顺序判一个平面；任一条不成立就停在这个平面，整次调用拒绝，一个窗口都不写（同一组里前面的平面
也不写）（`RkgDispCalcMpoCheck3`）。前 9 条是写表不管的字段，第 10 条是几何：叠加层用翻页的同一张写表试算，
层 0 按桌面窗口的规则判（复合与写表试算也用翻页的同一份纯函数与同一张表）。这样核对与翻页对同一个平面的结论相同 `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1098-1151、1330-1334]`
（主线的 check 与 update 用同一份裁剪后的状态）。

1. 层号与池的窗口对得上：层 0 是池的桌面窗口，层 1、层 2 是池里这一次调用分到的叠加窗口（`RkgDispCalcMpoAssign`，
   规则见[图层池](../layer-pool/design.md#层与叠加窗口的对应按调用分派)）。字段 `window for the layer`，取值是窗口
   编号。第二个口的池没有层 2，提层 2 时按放行的平面数拒。
2. 布局是线性（0）或 AFBC（1）（字段 `allocation layout`，取值布局值）。
3. 格式是 A8R8G8B8（21）、X8R8G8B8（22）或 A8B8G8R8（32）（字段 `Format`）。10 位格式 31 只在
   Cluster 窗口且布局是 AFBC 时放行；线性 31 与格式 35 拒，原因 `10-bit linear cannot be scanned`
   （判据与依据见[10 位主表面扫描](../../hdr/argb10-scanout/design.md)）。NV12（`0x3231564E`）与
   YUY2（`0x32595559`）只放行叠加层：层 0 是桌面窗口，写表只按 32 位 RGB 填，给层 0 时按"格式"一条拒；
   P010（`0x30313050`）拒，原因 `p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only`；
   其它 YUV 四字符码与 AYUV 没有分配描述，按"格式"一条拒（取值是格式原值）。YUV 平面必须线性、必须进 Esmart
   窗口：窗口按第 1 条的分派给（线性 YUV 只要 Esmart）。AFBC 布局的 YUV 分派落到 Cluster 窗口、第 4 条放行，
   最后在 Cluster 的 AFBC 写表试算时按格式拒（`RkgDispMpoClAfbcFormat` 只认 RGB 格式）。
   YUV 平面的分配还必须在光圈段（段 1）：分配快照的结论（`RkgDispCalcMpoAllocScannable`）为 0 时拒，
   字段 `allocation segment`、取值是段集合位图，原因 `a yuv plane must be in a scanout segment`。写表按光圈段的
   IOVA 经 `vop_mmu` 页表换算物理地址，别的段换算不出来，翻页也核不出地址。
4. AFBC 平面的窗口必须是 Cluster（字段 `window for the layer`，原因 `an afbc plane needs a cluster window`）。
   窗口类别按分派分到的窗口算，不依赖池：`Mpo` = 0 时核对没有池，10 位 AFBC 桌面仍要能判。
5. 旋转是恒等（`D3DDDI_ROTATION_IDENTITY` = 1）（字段 `Rotation`）。
6. 翻转按窗口类别：Esmart 窗口仅收垂直一位，水平翻转与保留位都拒；Cluster 窗口一位都不收
   （线性的翻转位在 AFBC 解码寄存器里，线性用不上）（字段 `Flags`，取值是整个位型）。
7. 混合是不透明（0）或预乘 Alpha（1）（字段 `Blend`）。
8. 颜色空间：RGB 平面必须等于本源的输出色彩空间（字段 `ColorSpaceType`，取值是平面给的值）：输出 0
   （`G22_P709`）收 0，输出 12（`G2084_P2020`）收 12；硬件没有色调映射，SDR 与 HDR 平面不做混用，原因
   `the plane color space must equal the output color space`。输出色彩空间由核对入口从 `Tgt[].SetTimingColorSpace`
   取（记录没生效时按 0 算），见 `RkgDispMpoCheck3Body`（`driver/dispout_mpo.c`）。
   YUV 平面交给矩阵选择（`RkgDispCalcMpoYuvCsc`，依据见[YUV 平面的设计](../yuv-planes/design.md#DSP-MPO-YUV-CSC%20矩阵选择)）：
   输出 0 收 5、6、7、8（限幅或全幅的 BT.601 与限幅的 BT.709），输出 12 收 13、16（ST 2084 的 BT.2020）；
   HLG、G24、全幅 BT.709、BT.2020 原色的 SDR 平面各有原因串；线路是 YCbCr 时平面的矩阵必须与线路的 CSC
   相同才直通，不同时原因 `the plane matrix differs from the ycbcr wire matrix`。拒绝的字段按不合的是哪一项取：
   平面的颜色空间不合时是 `ColorSpaceType`、取值是平面的值；本源的输出色彩空间既不是 SDR 也不是 HDR10 时字段
   是 `output color space`、取值是本源的输出色彩空间，原因 `output color space takes no yuv plane`（这句不带数字，
   取值只能靠字段与取值写出来）。线路编码与线路 CSC 由核对入口按本口取，取法与翻页写表相同。
9. SDR 白点是缺省的 0 或 1000（字段 `SDRWhiteLevel`）：0 是系统给普通 SDR 平面的缺省取值，按 SDK 映射到
   80 尼特；1000 是本项目用户态驱动一直填的值，照旧放行。两个取值都不做亮度调整，别的取值拒。
10. 几何：
    - 层 0：可以只扫分配中的一块并放大（虚拟模式下系统就是这样让平面 0 自己把桌面放大到源模式）。
      屏上几何按两步复合（核对与翻页共用同一个纯函数 `RkgDispCalcMpoLayer0Geom`）：先取平面的源矩形与目标
      矩形（源模式坐标），再把目标矩形按本口窗口几何记录的映射换到本口有效区；窗口几何记录是 1:1（或没有
      记录、正赶上改写、记录的源宽高与本源模式不等）时，屏上目标矩形就是平面的目标矩形。倍率与写表都按复合
      之后的矩形判。判据：
      1. 源矩形在分配之内；AFBC 分配另按 `RkgDispMpoAfbcSource` 判（越出分配、或隔行取时源的顶边不合取行步长，
         两条见下文"AFBC 叠加平面"一节；与写表同一个函数）；线性分配不加对齐
         要求以外的限制，但 Esmart 桌面窗口的写表从分配首地址起扫，源矩形的左、上必须是 0。
      2. 目标矩形在本源模式之内，可以不铺满；目标矩形之外由端口背景色填——本口 `DSP_BG` 在点亮时按线路编码写
         黑（RGB 0、YCbCr `0x20010200`）。
      3. 不缩小（源宽或高大于复合后的目标时拒，与第 11 条同）；放大不超过桌面窗口类别的上限（Cluster 4、
         Esmart 8），越界由写表拒（`RkgDispMpoLayer0Table`，与翻页同一张表），原因串取写表的倍率字段。
      4. 不翻转（`Flags` 仍拒）。
      源矩形是整幅分配、目标矩形铺满源模式（整幅 1:1）时等同现行的整幅扫，照旧放行，翻页仍按窗口几何记录写。
      不合时字段取第一个不合的（`SrcRect.left`、`SrcRect.top`、`SrcRect.right`、`SrcRect.bottom`、
      `DstRect.right`、`DstRect.bottom`、`Flags`）；写表拒绝时字段码取最接近的核对字段，原因串取写表的
      字段名（倍率越界按 1/1000 报取值）。
    - 叠加层：先用 `RkgDispCalcMpoOverlayPath` 处理 `ClipRect`，再把 `DstRect` 从源模式坐标换到本口有效区坐标
      （底层共用 `RkgDispCalcMpoPathMap`；几何来源与层 0 相同，但不改层 0 的分支）。`ClipRect` 全 0 表示没有附加裁剪；
      求交为空按 `clip` 拒绝。路径缩放后的矩形再按 AFBC 的源矩形规则判（越出分配与隔行取顶边），用池里这一层的窗口项（读通道号与总线号）、
      本口目标有效区与一个页对齐的占位地址拼出与翻页相同的写表入参（`RkgDispCalcMpoPlaneWinIn`），调翻页的同一个
      写表函数试算（`RkgDispMpoPlaneTable`：Esmart 12 笔、线性 Cluster 13 笔、AFBC Cluster 20 笔）。
      合计倍率超过 1/8～8 时路径函数返回 `scale`，仍由原写表按既有字段拒绝；Cluster 的 1/4～4 上限与“不缩小”规则不变。
      其它表拒同样即核对拒：原因串是写表的字段名（例如 `SrcRect against the allocation record`、
      `the clipped width or height against 4`），字段码取最接近的核对字段，倍率越界时取值按裁剪后的倍率乘 1000。
      地址按占位值试算，段地址能否换成 PA 由翻页核；电源域按开着试算，它是写点读的硬件现值，不是平面的属性。
11. 缩小：源宽或高大于目标时拒（字段 `scale factor (1/1000)`）。能力报的缩小倍率是 1.0，核对按同一个上限判；
    放大上限（Esmart 8、Cluster 4，含裁剪后的取整）由写表判。
12. 拉伸质量按是否缩放判：不缩放（源矩形与目标矩形的宽、高都相等）时 0、1、2 都放行，1:1 时滤波档位不影响像素；
    缩放时收 1 与 2，按档位选滤波：2（`HIGH`）是"硬件支持的最高质量滤波"
    [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_multiplane_overlay_stretch_quality.md:59-61]，
    写表按它让 Esmart 窗口的横向放大走双三次、Cluster 窗口的横向放大本来就是硬件固定双三次，竖向与缩小仍是
    双线性；1 照旧双线性。
    0 不在枚举里，缩放时仍拒。滤波的判定次序见[叠加平面的滤波的设计](../filter/design.md#滤波选择)
    （字段 `StretchQuality`；缩放时被拒的日志在取值后补源与目标的宽高）。

AFBC 叠加平面（分配快照的 `Layout` = 1）的源矩形规则：

1. 源矩形必须在分配内。右或下越出分配时分别报 `SrcRect.right`、`SrcRect.bottom`，取值是越界坐标；
   分配宽或高为 0 时报 `allocation width`、`allocation height`，取值是 0。
2. 隔行取时源的顶边按取行步长对齐：隔 3 行取（`yrgb_vsd_gt4`）时源的 y 偏移是 4 的倍数、隔 1 行取
   （`yrgb_vsd_gt2`）时是 2 的倍数，不合时报 `SrcRect.top`，取值是该偏移
   [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1357-1358]。档位只在竖向缩小 2 倍以上时出现（隔 3 行取是 4 倍、
   隔 1 行取是 2 倍），而第 11 条先拒缩小，因此核对侧没有档位可传，这一条在核对上不会触发。写表侧会传档位的只有桌面
   窗口的 AFBC 表（`RkgDispCalcDeskAfbcGeom` 取几何里的档位），而这份几何由 `RkgDispCalcGeomIdentity`（翻页整幅）、
   `RkgDispCalcMpoLayer0Geom`（层 0 带缩放）或 `RkgDispCalcPort0Geom`（第一个口的路径缩放）造：前两者都写死不隔行取，
   第三者只在源与目标差 2 倍以上时给档位，而它扫的就是整幅分配，源上恒为 0，两条规则仍满足；叠加平面与目标 2 的
   CLUSTER0 表也传 0。两条规则留给将来真带档位的裁剪平面。

左、上不落在 16×16 超块边界、右、下不落在超块边界都不拒：块内偏移写进 `TRANSFORM_OFFSET`，超块列数按源宽算，
头表与行距仍按分配算，寄存器写法见[Cluster 窗口写表](../cluster-afbc/design.md#AFBC%20的写清单)。

这两条由 `RkgDispMpoAfbcSource` 与 AFBC 写表共用。平面入参的 `Layout`、`AllocWidth`、`AllocHeight`、`Pitch` 由核对
入口从 `RkgAllocQueryFlip` 的快照搬入，翻页用同一个搬法（`RkgDispMpoPlaneFromAttr`，`driver/dispout_mpo.c`）。

一次调用先判整次调用的六项，再按源分组、判组内的上限与探测档的按组上限，逐组取端口与池，再判层号归位与
叠加窗口的分派，最后逐平面判。前十项都不读分配记录，读分配记录仅在最后一步逐平面做：

1. 入参为空：返回 `plane table`。
2. 平面数为 0：返回"关平面"，不算失败，`Supported` 为真。
3. 平面表为空或第 0 个平面为空：返回 `plane table`。
4. 逐平面取 `VidPnSourceId`、判空指针：任一源号越过已报告源数（`RkgDispSourceCount`）就整次拒（字段 `VidPnSourceId`，
   取值是那个源号），任一平面为空也整次拒（字段 `plane table`，取值是平面序号）；仅驱动目标 2 的源（源 2 或掩码 `0x4` 的源 0、1）
   多于 1 个平面或层号非 0 时在此整次拒。
5. 系统提供了合成后参数：逐项取出（`RkgDispMpoPostCompTake`）。恒等的一项（`RkgDispCalcMpoPostCompIdentity`）等于没给；
   不恒等的一项若属于涉及目标 2 的源则整次拒，其余按源记下，分组之后交给同一个源的组，由组内核对折算判定。判据见下面"合成后参数"。
6. HDMI 组平面总数超过每口上限 × 源数（3 × 2 = 6）：整次拒（字段 `PlaneCount`，取值是整次的平面数）。
7. 按源分组（仅含非单接目标 2 的源），组内平面数超过每口上限（3）：整次拒（字段 `PlaneCount`，取值是该源的平面数）。
8. 探测档（`Mpo` = 2）：某一组的平面数超过 1 就整次拒（原因 `probe mode`，计入 `MpoProbeRejects`）。
   这一步在读分配记录之前判，因此探测档下不会先报 `allocation record not readable`。
9. 复制源（有效目标掩码 `0x3`、`0x5`、`0x6`、`0x7`）多于 1 个平面或含非 0 层号：整次拒，字段文本 `clone targets (bit mask)`
   取值为 `TargetMask`，原因写 `clone` 与共享该源的目标列表（`RkgDispCalcMpoCloneTargetsName`）；仅单平面层 0 的组不受本条限制。
   这一条在读分配记录之前判，按（源，有效目标掩码）独立计数，同一原因仅写第一次，之后仅计数。
10. 每组取自己的端口、池与模式宽高；开关非 0 而求不到端口：整次拒，写源与拓扑（`Tgt[].Feed`、`TargetMask`）。
11. 每组按上一节的层号规则归位：层号越过本组放行数拒（`LayerIndex`），同一个层号出现两次拒
    （`LayerIndex (used by two planes)`）。
12. 每组按这一次调用的平面表分派层 1、层 2 的叠加窗口（`RkgDispCalcMpoAssignPlanes`，规则见
    [图层池](../layer-pool/design.md#层与叠加窗口的对应按调用分派)），把分到的窗口写进各平面的窗口。分派拒绝时
    在逐平面判之前整组拒：字段 `window for the layer`，取值是那个不合需要的窗口，原因串由分派给出。
    这句原因是现场拼出的（带层号与窗口名），核对结果把它拷进自己的定长缓冲（`RKG_DISP_MPO_CHECK3.WhyText`），
    拒绝行接在行尾，例如 `... field window for the layer, value 2 (0x00000002); an afbc plane needs a cluster window; src ...`。
    不让结果的 `Why` 指针指过去：分派结果是核对函数的局部变量，返回后失效；分组核对又按值拷贝结果。
13. 每组按上一节的顺序逐平面判，关着的平面跳过（系统关叠加平面时给它 `Enabled` = 0）；
    组内平面数超过本组池的平面数：拒（`pool plane count`，取值是池的平面数）。格式要在这一步按 `hAllocation`
    读分配记录，读不到就拒（`allocation record not readable`，附句柄与状态码）。

全部组都合时结果 `RKG_DISP_MPO_CHK_OK`。全部平面都关着时结果 `RKG_DISP_MPO_CHK_OFF`，调用方不写窗口、继续扫上一帧；
两个结果都让 `Supported` 为真。

## DSP-MPO-CHECK-GROUP 源到端口与按源分组

第 3 版的一次调用可以跨源：开发板实测（`Mpo` = 1、`DeskCluster` = 3、扩展模式）系统一次给了两个平面，
平面 0 是源 0、平面 1 是源 1，两个都是层 0。两个平面各属于一个源、各写各的口的桌面窗口，本应都放行。

| 步 | 谁做 | 内容 |
|---|---|---|
| 取源号 | 驱动 | 逐平面读 `VidPnSourceId`，越过已报告源数整次拒；仅驱动目标 2 的源（源 2 或掩码 `0x4` 的源 0、1）按单平面层 0 与 CLUSTER0 1:1 规则核对，不进分组 |
| 分组 | 驱动 | 组序取首次出现的次序；每组的平面在局部数组里连续排，`Global` 记住组内序号对应整次调用的哪个平面 |
| 组级取数 | 驱动 | 每组的端口（`RkgDispMpoSourcePort`，开关 0 时按源号当端口）、池（`RkgDispMpoPoolCalc`，开关 0 也按 1 算）、模式宽高（`Src[源].Mode`，为 0 时退回该口已生效模式） |
| 组内判定 | `RkgDispCalcMpoCheck3` | 一个组的入参就是一份 `RKG_DISP_MPO_CHECK3_IN`，判据与单源时逐条相同 |
| 汇总 | `RkgDispCalcMpoCheck3Groups` | 逐组调用上一行，任一组拒就停；把组内序号经 `Global` 翻成整次调用的序号后返回 |

- 判据没有放宽：一组内的平面数、层号、窗口、格式、矩形、倍率、旋转、翻转、混合、颜色空间、拉伸质量、SDR 白点
  与单源时逐条相同，一组不合格照旧整次拒绝，一个窗口都不写。
- 失败报整次调用的平面序号：`ReturnInfo.FailingPlane` 与拒绝日志里的 `plane` 都是系统这次给的平面表里的下标，
  `RKG_DISP_MPO_CHECK3.Source` 给失败的源号。日志的去重键仍是（源，字段码）。
- 单源单组（原来那种调用）走分组函数的结果与直接调 `RkgDispCalcMpoCheck3` 逐项相同，
  `RkgDispCalcMpoCheck3` 的入参与单源语义没有改（`TestMpoLayers`，`test/disp/mpo_flip.c`）。
- 合成后参数在分组之前逐项取出：恒等的不进组；不恒等的一项交给同一个源的组（`RKG_DISP_MPO_CHECK3_GROUP_IN.Post`），
  所属的源在这次调用里没有平面时整次拒绝。

### 合成后参数

第 3 版核对可以带合成后参数（`ppPostComposition`，每项是 `DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION_WITH_SOURCE`）
[SDK: d3dkmddi.h:6514-6534]。恒等的判据（`RkgDispCalcMpoPostCompIdentity`，`driver/dispout_mpo_calc.c`）：

1. 不翻转：`Flags.Value` 为 0。
2. 不旋转：`Rotation` 是 `D3DDDI_ROTATION_IDENTITY` 或未定的 0。
3. 源矩形等于目标矩形，且从 (0,0) 起、宽高大于 0。
4. 本源已提交过模式时，矩形正好是整幅模式；尚未提交模式时不比尺寸。

恒等的一项等于没给。不恒等的一项按折算判定（算式与各条的理由见[合成后缩放的设计](../post-composition/design.md#折算的可行性)）：

1. 这一项本身能否折算（`RkgDispCalcMpoPostCompJudge`）：不翻转、不旋转、源矩形 S 与目标矩形 T 非空、
   T 在本源的模式之内、不缩小、放大不超过 4.0。不合时整次拒绝，字段 `pPostComposition`，取值是翻转位、旋转、
   越界的那条边或倍率（1/1000），行尾写原因。
2. 每个开着的平面的目标矩形在 S 之内。不合时拒绝这一平面，字段 `DstRect.right` 或 `DstRect.bottom`，
   原因 `the plane destination is outside the post composition source rectangle`。
3. 各平面的目标矩形折算成源模式坐标（`RkgDispCalcMpoPostCompFoldPlane`），其后的判据都按折算后的平面判：
   叠加层照旧用翻页的同一张写表试算，合并倍率因此按窗口类别判（Cluster 4 倍、Esmart 8 倍）；
   层 0 改按"桌面窗口裁剪加缩放"判（`RkgDispMpoLayer0FoldRect`）：源矩形非空且在分配之内（AFBC 另按隔行取的顶边）、
   折算后的目标矩形非空、不翻转、放大不超过桌面窗口的上限。缩小与拉伸质量照公共两条判。
4. 各条都通过时，翻页不按折算后的平面写窗口（`RKG_DISP_MPO_CHECK3_GROUPS_IN.PostFlip` 为 0），仍整次拒绝：
   字段 `pPostComposition`，取值是横向倍率（1/1000），原因
   `post composition folds into the planes, but the flip writes the planes unfolded`。dwm 改为自己合成这一帧。

拒绝的情形与日志：

- 表指针为空：`post composition table pointer is null`，取值是项数。
- 某一项指针为空：`post composition entry pointer is null`，取值是项序号。
- 某一项的源号越过已报告源数：`post composition source out of range`，取值是源号；涉及目标 2 的源给出非恒等项时原因写
  `source 2 feeds target 2: target 2 has no overlay plane, its window is written 1:1`（源 2）或
  `target 2 (displayport) has no overlay plane, its window is written 1:1`（连接目标 2 的源 0、1）。
- 同一个源给了两项不恒等的取值：原因写后一项的全部字段并接 `a second non-identity entry for this source`，
  取值是项序号。
- 不恒等的一项所属的源在这次调用里没有平面：`a non-identity post composition for a source that has no plane in
  this call`，取值是源号。
- 折算判定的拒绝：主行按上面第 1～4 条写字段、取值与原因，行尾另写
  `post composition src <l,t,r,b> dst <l,t,r,b> folded into the planes`；平面矩形（`src … dst …`）是折算后的。
- 第一次放行恒等的一项时写一行 `disp.mpo: check accepts an identity post composition …`，本次加载只写一次。

### 缩放与降采样的奇宽

- 放大的上限由写表判（试算），按裁剪之后的源与目标：Esmart 8 倍、Cluster 4 倍，宽与高各判一次。裁剪时源按比例
  向下取整，因此 8 倍放大的平面一部分在屏外时，裁剪后的倍率可能略超 8 倍而被拒，翻页的写表也同样拒。
- 缩小倍率报 1.0，核对拒一切降采样（第 11 条）。写表本身能缩到 1/8（Esmart，降采样时源宽须为偶数
  见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md) 的缩放一节）与 1/4（Cluster），1.0 是能力的限制。
- 倍率按 1/1000 报，例如 8.01 倍报 8010、四倍缩小报 250。位型常量与浮点都不进日志格式。

## DSP-MPO-CHECK-DDI 两个 DDI 的计数与日志

两个 DDI 每次调用都计数，放行与能力查询都按源限频写一行，拒绝行不变，拒绝时另按源限频写逐平面的取证行
（`RkgDispCheckMultiPlaneOverlaySupport3`、`RkgDispMpoPassLog`、`RkgDispMpoEvidenceLog` 与 `RkgDispMpoCapsLog`，
`driver/dispout_mpo.c`）。

### 计数

| 计数（`RKG_DISP` 的字段） | 什么时候加 |
|---|---|
| `MpoCheckCalls[源]` | 核对每次调用，涉及这个源就加 1（一次调用跨源时两个源各加 1）。三档都计 |
| `MpoCheckPass[源]`、`MpoCheckRejects[源]` | 按整次调用的结论二选一。整次拒绝时涉及的源都记拒绝，因此每源调用数等于放行数加拒绝数 |
| `MpoCheckEmpty` | 平面数为 0 的调用（关平面，放行），不涉及任何源 |
| `MpoCheckNoSource` | 平面数非 0 却没有一个合法源（平面表为空、平面全为空、源号全越界），这种调用一定被拒 |
| `MpoCapsCalls[源]` | 能力查询每次调用，含返回 0 个平面的那几次（求不到端口、池不可用） |
| `MpoCapsBadSource` | 源号越过 0～2 的能力查询 |
| `MpoCapsLast[源][6]` | 每源最近一次报的六个字段 |

- "涉及哪些源"取各平面 `VidPnSourceId` 的位（`RkgDispCalcMpoSourceBit`：0、1 有位；源 2 由入口按
  `RKG_DISP_TGT_BIT_DP` 记上，越界的源号没有）；计数格的归属由纯函数 `RkgDispCalcMpoTally` 定，主机单测按板上的
  三种调用逐格核对（`TestMpoDdiCount`）。`MpoCheckPass`/`MpoCheckRejects` 的格子只有两个 HDMI 源：源 2 的单平面
  放行只写一次 `check source 2 accepted`，不进这两格。
- 计数在核对入口做，判据在本体 `RkgDispMpoCheck3Body`。探测档的逐平面日志用入口记的次数限频。

### 限频

`RkgDispCalcMpoLogDue` 定第几次写：每源前 8 次逐次写，之后每 256 次写一次；结果与该源上一次不同时也写。
"不同"对能力查询是六个字段任一不同（`RkgDispCalcMpoCapsDiffer`）；对放行是本源的平面数与上一次放行时不同
（行里写 `, plane count changed`），或平面数相同而配置键不同（`RkgDispCalcMpoPassKey`：各平面的层号、窗口、格式与
颜色空间，行里写 `, plane config changed`），所以每种新的叠加配置第一次放行必有一行。
这样开机时用掉前 8 次之后，上板那几次的变化仍写得出来（`RkgDispCalcMpoLogDue`，`driver/dispout_mpo_calc.c`）。
前 8 次与"变了"的那一行是 `I` 级，每 256 次的那一行是 `D` 级；日志不按级别过滤，两种都进日志文件。

### 日志行

能力查询，按限频写一行：

```
I disp.mpo: caps source <源> call <第几次> (Mpo <开关>, port <口>)[, changed]: MaxPlanes <n>, MaxRGBPlanes <n>, MaxYUVPlanes <n>, OverlayCaps 0x<位>, MaxStretchFactor <千分之一>/1000 (0x<位型>), MaxShrinkFactor <千分之一>/1000 (0x<位型>)
I disp.mpo: caps source <源> call <第几次> (Mpo <开关>, port unknown, pool by port <口>)[, changed]: MaxPlanes <n>, …
```

- `port` 是这一行按哪个口算的池。源号与端口号不同号：端口由当前 VidPN 的目标由哪个源提供决定，`CommitVidPn` 之后
  才知道。开关 0 时写 `n/a`（不找端口）；求不到端口时写 `none`（另有一行原因，六项出参全 0）；`Tgt[].Feed` 里
  没有这个源、只能按 `Src[].TargetMask` 取一个口时写 `unknown`，并补 `pool by port <口>`——那一刻拓扑记录里
  没有这个源，端口可能已经过时，不能当成当前拓扑的答案报出去。
- 能力取值不受 `unknown` 影响：池按取到的那个口算，与同一刻核对用的池是同一个；开发板上两个口的池都是
  三个平面时，取哪一口报的数一样。

核对放行，按限频写作一行，本源的每个平面占一行内容：

```
I disp.mpo: check source <源> pass <第几次放行> (call <第几次调用>, Mpo <开关>[, plane count changed|, plane config changed]): <n> plane(s) in the call, post composition <个数> (ppPostComposition null|set); plane <序号> layer <层> format <格式>[(NV12)|(YUY2)] layout <布局> window <窗口> allocation <句柄> pid <进程号> kind <种类> src <左>,<上>,<右>,<下> dst <左>,<上>,<右>,<下> rot <旋转> StretchQuality <n> ColorSpaceType <n> SDRWhiteLevel <n> Blend 0x<位> Flags 0x<位>
```

- 倍率按千分之一的整数打（`RkgDispCalcMpoFactorMilli`，向下取整），后面括号里是原位型；日志格式不用浮点。
- 格式、布局、分配句柄、建立这块分配的进程号与分配的种类都按平面的分配句柄读本驱动的快照（核对入参里没有这些项；
  `RkgAllocQueryFlip`、`RkgDispCalcFlipClass`），读不到时写 `0xFFFFFFFF`、`pid 0`、`kind other`；放行的调用不会这样，
  读不到记录的平面已经被拒。格式是 NV12、YUY2 时在数字后面写格式名，日志里不用回头查格式表。
- `kind` 与翻页的分类同一套叫法：`dwm primary surface`（桌面主表面）、`displayable allocation`（应用的可显示缓冲）、
  `other`（其它）。
- `window` 是这一层这次分到的窗口，由纯函数 `RkgDispCalcMpoLayerWindow` 从分派结果取（层 0 是桌面窗口，叠加层是
  `RkgDispCalcMpoAssignPlanes` 分到的那一项）；日志这一遍按同一个分派函数另算一次，算不出来时写 `none`，不影响核对
  已经给出的结论。
- `plane` 是系统这次给的平面表里的下标，与拒绝行的口径相同。
- 源 2 的单平面放行不写上面这一行（它没有池、没有窗口），只在第一次放行时写一行
  `disp.mpo: check source 2 accepted: one plane on layer 0; target 2 (displayport) has no overlay plane, the desktop is scanned on cluster0`；
  多于一个平面或层号不是 0 的请求走拒绝行，原因见"逐平面核对"一节。
- 拒绝行按（源，字段码）仅写第一次。逐平面核对产生的拒绝在行末补写失败平面的完整输入：
  `src <左>,<上>,<右>,<下> dst <左>,<上>,<右>,<下> alloc <宽>x<高> layout <布局>`。
  这些值由 `RKG_DISP_MPO_CHECK3.Attr` 从纯结构原样带回，分组核对换成整次调用的平面序号时不会把它换成别的平面；
  平面表或分配记录读不到等早期拒绝没有这份完整输入，不补空值。去重规则不变，之后同一原因仅计数。

### 拒绝的取证行

拒绝行只写第一个不合格的平面：被拒的平面属于哪个进程（dwm 自己的表面还是应用的可显示缓冲、或是别的分配）、同一次
调用里还有谁的哪个平面，都读不到。"层 1 的 AFBC 平面被拒、应用交换链一直由 dwm 合成"这类现象要靠这几项才能分清
原因，因此拒绝时另按平面写一行取证，与拒绝行各自写、互不覆盖：

```
I disp.mpo: check source <源> rejected plane <序号>: layer <层> window <窗口>, format <格式>[(NV12)|(YUY2)] layout <布局>, allocation <句柄> <宽>x<高>, pid <进程号>, kind <种类>
I disp.mpo: check source <源> rejected plane <序号>: layer <层> window <窗口>, format unknown, layout unknown, allocation <句柄>, pid unknown, kind unknown (allocation record not readable, 0x<状态码>)
```

- 一次拒绝写本源的每个平面一行，`window` 与放行行同一个取法（`RkgDispCalcMpoLayerWindow`）；分派失败时写 `none`，
  真正判过的窗口由拒绝行给出。
- 读分配快照只读，不改变核对的结论；快照读不到时仍写句柄，其余四项写 `unknown` 并带状态码，与拒绝行
  `allocation record not readable` 的原因对得上。
- 限频与放行行同一个函数（`RkgDispCalcMpoLogDue`）：每个源前 8 次拒绝写，之后每 256 次写一次，系统每帧重试同一个
  拒绝时前几次的现场留得下来、之后仍能看到，日志不刷屏。常设日志，不另设开关
  （`RkgDispMpoEvidenceLog` 与 `mMpoEvidenceBlocks`，`driver/dispout_mpo.c`）。

### 拒绝的归属行

一次调用带两个源的平面时，判据按源分组逐组做，任一组不合格整次拒绝，但原因行仅写失败那一组。另一个源在这一
次调用里也记了一次拒绝，日志里却没有它的原因，看日志的人会以为拒绝没有写原因。

按源分组之后的每次拒绝，同一次调用里出现过的其它源各写一行，说明整次调用是哪一个源、哪个平面、哪个字段拒的：

```
W disp.mpo: check source <源> rejected (Mpo <开关>): the call was rejected for source <失败源> (plane <序号> layer <层> window <窗口>, field <字段>, value <取值> (0x<位型>)); no plane of this source was judged
```

- 这一行仅说明归属，不重复失败原因：失败源的完整原因行照旧先写。
- 去重按源（计数格是 `MpoRejectCount[源][32]`）：同一个源的这种行仅写第一次，之后仅计数。字段码 0～31 与这
  32 格一一对应，字段码的最大值由 `RKG_DISP_MPO_F_LAST` 表示（当前 31，含 10 位与 AFBC 平面的分配与隔行取的顶边、
  YUV 平面的段集合、色度起点与本源的输出色彩空间），编译期断言比较 `RKG_DISP_MPO_F_LAST` 与 32 格，新增字段码
  只改这个别名。不按字段码去重的三个原因各用一份按源的计数（`mMpoOtherRejects`、`mMpoNoPortRejects`、
  `mMpoBadSourceSeen`），不占这 32 格：它们与字段码无关，占格会让同一原因的两条日志互相压掉
  （`RKG_DISP_MPO_F_LAST`，`driver/dispout_mpo.h`；`RkgDispMpoRejectOthers` 与
  `rkg_disp_mpo_rej_slots_must_cover_the_fields`，`driver/dispout_mpo.c`）。
- 哪些源要写由纯函数定：这次调用里出现过的源去掉失败源（`RkgDispCalcMpoOtherSources`）。失败源号越界时它没有
  自己的计数格，这次调用里其它源都算"别的源"。
- 归属行仅在按源分组之后出现：平面表可读、每个源号都在范围内。分组之前的拒绝（平面表指针为空、平面指针为空、
  源号越界、合成后参数、平面数超过总上限）仅写主行，主行照旧写；从分组起的拒绝（组内平面数超限、探测档按组
  拒平面数、求不到端口、逐组判据）都采用同一条归属规则。

### 0xE03 末尾的计数块

0xE03 出参在桌面窗口那一块（出参偏移 536）之后追加 `RKG_DISP_MPO_DDI_STATE`（352 字节），调用方的缓冲容得下
888 字节才写，前 536 字节不动（`RkgEscDispState`，`driver/escape.c`；`RKG_DISP_MPO_DDI_STATE`，`driver/dispout_diagout.h`）。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 352 |
| 4 | `Version` | 2 |
| 8 | `CheckCalls[2]` | 每源核对的调用次数 |
| 16 | `CheckPass[2]` | 其中放行的次数 |
| 24 | `CheckReject[2]` | 其中拒绝的次数 |
| 32 | `CheckEmpty` | 平面数为 0 的调用 |
| 36 | `CheckNoSource` | 平面数非 0 却没有合法源的调用 |
| 40 | `CapsCalls[2]` | 每源能力查询的调用次数 |
| 48 | `CapsBadSource` | 源号越界的能力查询 |
| 52 | `Reserved` | 0 |
| 56 | `CapsLast[2][6]` | 每源 24 字节：`MaxPlanes`、`MaxRGBPlanes`、`MaxYUVPlanes`、`OverlayCaps`、两个倍率的位型 |
| 104 | `Now` | 填这一块的时刻（100 ns），工具据此计算"多久以前" |
| 112 | `Vsync[2]` | 每源最近一次完成上报的记录（每源 120 字节，字段见[多平面完成上报的设计](../plane-vsync/design.md#诊断：集合变化行、等待行与%20gpudiag%20记录)） |

填充函数 `RkgDispMpoDdiStateFill` 仅搬计数，不读寄存器、不拿锁。结构大小用编译期断言钉住
（`RkgDispMpoDdiStateFill`，`driver/dispout_mpo.c`）。第 2 版在末尾追加每源的上报记录，前 104 字节的字段一个不动。
`gpudiag disp` 据此打 `mpo check` 与 `mpo caps` 两行，写法见
[诊断工具 › reference.md](../../../testing/helpers/diag-tools/reference.md#disp%20的%20mpo%20check%20与%20mpo%20caps%20行)。

## 数据结构与归属

| 结构 | 谁填 | 谁读 |
|---|---|---|
| `RKG_DISP_MPO_CAPS` | `RkgDispCalcMpoCaps` 整份填好（平面数、桌面窗口的类别、YUV 平面数三项入参） | 能力查询 DDI |
| `RKG_DISP_MPO_PLANE_IN` | 调用方从 `DXGK_MULTIPLANE_OVERLAY_PLANE3` 与 `DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3` 原值搬入；格式、布局、分配宽高、行距、色度起点与段集合从 `RkgAllocQueryFlip` 的快照搬入（YUV 平面的可扫描结论另由 `RkgDispCalcMpoAllocScannable` 给出） | `RkgDispCalcMpoCheck3` 仅读 |
| `RKG_DISP_MPO_CHECK3_IN` | 调用方：一个源的源号、模式宽高、合成后参数（`Post`，空 = 没给）、翻页是否写折算后的平面（`PostFlip`）、本源的输出色彩空间、本口线路编码与线路 CSC、这一组的平面表、本源的池 | 同上 |
| `RKG_DISP_MPO_ASSIGN` | `RkgDispCalcMpoAssign`（或按平面表的 `RkgDispCalcMpoAssignPlanes`）整份填好：两层分到的窗口与池项、要关的窗口、拒绝时的层号、字段、取值与原因 | 核对取窗口与写表入参；翻页取窗口、池项与要关的窗口 |
| `RKG_DISP_MPO_CHECK3_GROUP_IN` | 调用方：一个组的源号、模式宽高、平面数、平面表、`Global`（组内序号 → 整次调用的序号）、本源的池、本源不恒等的合成后参数（`Post`） | `RkgDispCalcMpoCheck3Groups` 仅读 |
| `RKG_DISP_MPO_CHECK3_GROUPS_IN` | 调用方：组数、组数组与 `PostFlip` | 同上 |
| `RKG_DISP_MPO_CHECK3` | 核对函数每次整份填好；拒绝时带源号、平面序号（整次调用里的）、字段码与取值，`Attr` 另存失败平面的完整输入 | 日志与诊断 |
| `RKG_DISP_MPO_TALLY` | `RkgDispCalcMpoTally` 按涉及的源、平面数与结论整份填好 | 核对入口，按它加计数 |

字段码是整数，英文名由 `RkgDispCalcMpoFieldName` 提供。日志按"源 + 平面序号 + 字段名 + 取值"写一行，
同一个原因仅写第一次（键是源与字段码）、之后仅计数，由调用方做。

## 并发与加锁

三个核对函数都是纯函数：入参是值，输出是一份表，不访问硬件、不改驱动状态、不分配内存，可在任意 IRQL 调用。
分组由 DDI 在栈上做，局部数组按"最多 2 个源 × 每源 3 个平面"（6 个平面）留。源数在 `dispout_mpo.h` 里有一份副本
`RKG_DISP_MPO_SRC_COUNT`（那个头不含 `dispout.h`），与 `dispout_calc.h` 的 `RKG_DISP_SRC_COUNT` 现用编译期断言钉住，
数组按下标、循环按计数，两个宏分叉时编不过（`rkg_disp_mpo_src_count_must_match_dispout_h`，`driver/dispout_mpo.c`）。

## 依赖

- 依赖[图层池](../layer-pool/design.md)（`DSP-MPO-POOL`）：能力查询报的平面数与核对放行的窗口都取自池；池不可用时
  能力查询返回 0 个平面，核对按放行数 1 判。
- 被依赖：[多平面翻页](../plane-flip/design.md)（`DSP-MPO-FLIP`）在写窗口之前调本模块的核对；
  [多平面完成上报](../plane-vsync/design.md)（`DSP-MPO-VSYNC`）读本模块置的 `MpoCapsOn` 决定报哪种通知。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一次调用按源分组、逐组核对 | 第 3 版每个平面自带 `VidPnSourceId`，一次调用可以跨源；按第 0 个平面的源当整次调用的源，跨源的系统请求会被整次拒绝，叠加永远开不起来 | 拿第 0 个平面的源当整次调用的源，遇到不同的源整次拒 | `RkgDispCalcMpoCheck3Groups` |
| 叠加层分到哪个窗口按这一次调用算（`RkgDispCalcMpoAssign`），不按层号固定取 | 第一个口的两个叠加窗口一个 Cluster、一个 Esmart，系统只给一个叠加层时多用层 1；固定按层号取时层 1 只能落在 CLUSTER3，第一个口收不下 YUV。下窗口的槽号低于上窗口，单层放到下窗口仍在桌面之下 | 把第一个口的层 1 固定到 ESMART2、层 2 固定到 CLUSTER3：单个 AFBC 叠加层（全屏游戏）会被拒 | `RkgDispCalcMpoAssign` |
| 能力报 YUV 平面数与拉伸 YUV，按池里 Esmart 叠加窗口的个数 | 系统按 `MaxYuvPlanes` 与 `StretchYUV` 决定提不提 YUV 平面；线性 YUV 只能进 Esmart，Cluster 窗口只有 AFBC 的 YUV | 恒报 0：系统从不用 YUV 平面，核对里的 YUV 判据没有调用方 | `RkgDispCalcMpoYuvPlanes`、`RkgDispCalcMpoCaps` |
| YUV 平面的颜色空间由矩阵选择判，输出色彩空间收不下时字段写本源的输出 | Esmart 只有四个矩阵，选择依赖平面的颜色空间、本源的输出与线路的矩阵三处；输出既不是 0 也不是 12 时原因串不带数字，只有把本源的取值写进字段与取值，日志才说得出是哪一种输出 | 沿用"平面等于输出"一条：YUV 平面永远被拒 | `RkgDispCalcMpoYuvCsc`、`RkgDispCalcMpoCheck3` |
| 分组的判定放在纯函数里（`RkgDispCalcMpoCheck3Groups`），驱动仅做取数与分组 | 组内判据与单源完全相同，主机单测能按板上的输入逐条核对；驱动仅剩读源号、算端口与池、写日志 | 在 DDI 里逐组重写一遍判据 | `TestMpoLayers` |
| 能力位报垂直翻转、拉伸 RGB、拉伸 YUV、双线性、高于双线性的滤波 | 线性 Esmart 窗口仅有垂直翻转一位；旋转与水平翻转的位在 Cluster 的 AFBC 解码寄存器里，线性平面用不上；拉伸 YUV 只在池里有 Esmart 叠加窗口时报；高于双线性的滤波与双线性一起报，因为两种窗口的横向放大都有双三次一档 | 把旋转与水平翻转也报上：系统会提硬件做不到的请求 | `RkgDispCalcMpoCaps`、[叠加平面的滤波](../filter/design.md) |
| 倍率与翻转的上限按平面的窗口类别收紧（Cluster 4 倍、不翻转），能力照报 8 倍与垂直翻转 | 能力是每源一项出参，混合类别的池表达不了每层各异的上限；核对收紧之后超出的请求在核对一步拒绝，不会写进窗口 | 池里有 Cluster 叠加时能力也报 4.0、不报翻转：Esmart 叠加平面跟着受不必要的限制 | `RkgDispCalcMpoCheck3` |
| 缩小报 1.0，核对一律拒降采样 | 能力与核对取同一个上限；写表能缩，但缩小时 Esmart 要求源宽为偶数、Cluster 只到 1/4，开放缩小要按窗口类别报不同的倍率，每源一项的出参表达不了 | 报 1/8 或 1/4：池里有两类窗口时总有一类与能力不符 | `RkgDispCalcMpoCaps`、`RkgDispCalcMpoCheck3` |
| 核对用翻页的同一张写表试算几何 | 两套判据曾对不齐（核对放行、翻页按分配宽高或裁剪拒），系统按核对结论交平面，翻页再拒就丢帧 | 核对另写一套矩形、倍率与裁剪判据 | `RkgDispMpoPlaneTable`、`RkgDispCalcMpoPlaneWinIn` |
| 层 0 可以只扫分配中的一块并放大，核对与翻页共用同一个复合纯函数与同一张桌面写表（`RkgDispCalcMpoLayer0Geom`、`RkgDispMpoLayer0Table`） | 虚拟模式下系统让平面 0 自己放大（核对按旧规则拒绝时桌面退由 GPU 合成缩放）；两套判据迟早分叉，核对放行、翻页另判就丢帧 | 核对与翻页各写一套层 0 判据 | `RkgDispCalcMpoLayer0Geom`、`RkgDispMpoLayer0Table`、`RkgDispVop2DeskTableWritesL0` |
| 层 0 不收翻转；Esmart 桌面窗口的层 0 源矩形必须从分配首地址起 | 桌面窗口不收翻转（翻转位在 AFBC 解码寄存器里）；Esmart 桌面写表从分配首地址起扫，表达不了源矩形偏移 | 按 Esmart 的 12 笔叠加表放行带偏移的层 0（翻页的 11 笔桌面表扫不到那一块） | `RkgDispMpoLayer0Rects`（`RkgDispCalcMpoCheck3` 的矩形判据） |
| 层号必须对到池的窗口 | 层 1 写到桌面窗口会让叠加画面占掉桌面那一层；层号与窗口一一对应，上下次序才与系统的层号一致 | 仅按层号取平面表的下标，不看窗口 | `RkgDispCalcMpoCheck3` |
| 任一平面不合就整次拒绝 | 系统按整次成功理解；写一半会让画面停在其中一帧 | 跳过不合的平面，其余按原样写 | `RkgDispCheckMultiPlaneOverlaySupport3` |
| 关着的平面跳过，不算失败 | 系统关一个叠加平面时给 `Enabled` = 0，这是正常请求 | 按平面数不足拒绝，系统关不掉平面 | `RkgDispCalcMpoCheck3` |
| 不恒等的合成后参数按折算判，翻页不写折算后的平面时整次拒绝 | 视频端口的后处理缩放做不到"取 S 再放大"，整幅变换只能并进各平面；判据先于翻页写好，拒绝行写得出折算后哪一个平面、哪一条越界。翻页仍按平面原值写，放行会让画面位置与系统以为的不同 | 非空即拒：拒绝行说不出折算是否可行；忽略全部合成后参数：缩放时画面位置错 | `RkgDispCalcMpoPostCompJudge`、`RkgDispCalcMpoCheck3` |
| 接口 3.2 档不论开关都报 `SupportMultiPlaneOverlay`，池不够时报 1 个平面 | 3.2 档的 DDisplay 输出路径只经第 3 版多平面入口，没报这一位时系统不调核对、桌面全黑 | 仅在开关非 0 且池有两个平面时报：3.2 档开机黑屏 | `RkgDispCalcMpoDriverCaps` |
| `Mpo` 缺省 1，`DeskCluster` 没写时跟着取 3 | 系统只在每口 3 个平面时给窗口程序做叠加；只改 `Mpo` 缺省而桌面留在 Esmart，每口只有 2 个平面，叠加从不发生 | `Mpo` 缺省 0；`DeskCluster` 固定缺省 0：缺省档没有叠加 | 开发板实测；`RkgDispCalcDeskClusterDefault` |
| 倍率按 1/1000 的整数报 | 日志格式不用浮点，位型常量人读不出来 | 日志里打 float 或指数位型 | `RkgDispCalcMpoFactorMilli` |
| 目标矩形按源模式判，左、上允许为负 | 目标坐标是桌面内的像素；窗口可以一部分在屏外，裁剪归写表 | 拒绝负坐标，写表的裁剪永远用不上 | `RkgDispCalcMpoCheck3` |
| 探查档在超时恢复之后的 PASSIVE 点退出，不挂在 `ResetFromTimeout` 里 | 超时恢复之后系统一定会再查询能力并做一次模式切换，这几处都在本模块与翻页模块里 | 在超时恢复的 DDI 里直接写：最早，但要改超时恢复路径的代码 | `RkgDispMpoProbeExitCheck` |
| 退出仅改注册表，不改本次加载的能力与开关 | 适配器能力仅在初始化时查询一次，dwm 的呈现照样带多平面标志；内存里的开关改成 0 仅会让能力查询改报每源 1 个平面，与已报的适配器能力不一致 | 同时把内存里的开关改成 0 | `RkgDispMpoProbeExitCheck` |
| 能力行在端口只能按 `Src[].TargetMask` 取一个口时写 `unknown` | 那一刻拓扑记录里没有这个源，用 `Src[].TargetMask` 的第一个目标代替时，那个位图是上一次提交留下的，报一个端口号等于报一个可能过时的答案；写明池按哪个口算，读日志的人知道能力数是从哪来的 | 照旧写端口号：开发板重启设备后第一次提交之前的能力行会报一个与之后不符的口 | `RkgDispMpoCapsLog` |
| 整次拒绝时给同一次调用里的其它源各写一行归属 | 那些源也记了拒绝，不写这一行，日志里就仅有一个源的原因，另一个源的计数对不上，看上去像拒绝没有写原因 | 仅写失败源那一行，靠计数自己去猜 | `RkgDispMpoRejectOthers` |
| 10 位格式 31 只在 Cluster 加 AFBC 上放行；AFBC 的源矩形只要求在分配之内 | VOP2 的 AFBC 解码器只在 Cluster 窗口里；`PIC_OFFSET`、`PIC_SIZE` 与 `TRANSFORM_OFFSET` 能表达分配内的任意源矩形，头表与行距仍按分配算。参考实现（主线与厂商内核）对 RK3588 没有"右、下落在超块边界"这一条，第 79 包据此把 1080 高的桌面层拒掉。边界检查与写表共用，避免核对放行后翻页另按整幅拒绝 | 线性 31 也放行；AFBC 仍要求源等于整份分配（虚拟模式下会拒绝系统给出的裁剪平面） | `RkgDispCalcMpoCheck3`、`RkgDispMpoAfbcSource` |
| 归属行按源去重，不按（源，失败字段）去重 | `MpoRejectCount` 的第二维是 32 格，字段码已用到 28，槽 30、31 另有用途；给归属行单独留一格的代价最小，代价是同一个源之后的另一种失败不再单写一行 | 把字段码和归属行混在一维里，两种原因共用一个计数格 | `RkgDispMpoRejectOthers` |
