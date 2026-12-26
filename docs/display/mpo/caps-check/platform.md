# 能力与配置核对的平台事实

本文件写能力接口的字段、平面属性的枚举取值、VOP2 的限制里本模块用到的事实，以及系统用叠加平面之前判的条件。
VOP2 的通用规则在[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

## 能力接口

- 接口 2.2 起的驱动要做多平面叠加，必须实现 `GetMultiPlaneOverlayCaps`；2.1 起必须实现
  `CheckMultiPlaneOverlaySupport3`。系统从这个能力接口取能力，不再查询用户态驱动。本驱动按接口 3.0 编，
  `DRIVERCAPS.WDDMVersion` 报 `0x3000`。两个 DDI 都挂在显示 DDI 段，由开关 `Mpo` 控制行为
  （`tools/build.ps1` 的 `-DdiLevel` 缺省 30；`RkgDdiLevelWddmVersion`，`driver/ddilevel.h`；`driver/ddi.c`）。
- 两个 DDI 的 `VidPnSourceId` 不是端口号：按 `Tgt[].Feed` 找源所在的口。开发板上两台扩展时第一个口（端口 0）
  由源 1 提供，复制时取第一个口；`Feed` 都不匹配时用 `Src[源].TargetMask` 的第一个目标。求不到端口时
  能力查询返回 0 个平面，开关非 0 时核对照样拒绝；`Mpo` 为 0 的核对按源号当端口，保持单平面的旧路径。
  两种拒绝都写源、字段与取值（`RkgDispGetMultiPlaneOverlayCaps`、`RkgDispCheckMultiPlaneOverlaySupport3`，
  `driver/dispout_mpo.c`；`RkgDispCalcMpoSourcePort`，`driver/dispout_mpo_calc.c`）。
- 核对的入参没有顶层源号：`DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2` 每个平面自带 `VidPnSourceId`，
  一次调用可以跨源 [SDK: d3dkmddi.h:6497-6512]。开发板实测（`Mpo` = 1、`DeskCluster` = 3、扩展模式）系统一次给了
  两个平面：平面 0 源 0、平面 1 源 1，两个都是层 0。两个源各在自己的口上：源 0 在端口 1（桌面 CLUSTER1），
  源 1 在端口 0（桌面 CLUSTER2），同一包的能力日志 `port 0 pool … desktop CLUSTER2`、
  `port 1 pool … desktop CLUSTER1` 给出这两个口的池。
- 能力的出参六个字段：`MaxPlanes`、`MaxRGBPlanes`、`MaxYUVPlanes` 是平面数，`OverlayCaps` 是能力位，
  `MaxStretchFactor`、`MaxShrinkFactor` 是两个 float 倍率 [SDK: d3dkmddi.h:6695-6704]。
  `MaxPlanes` 与 `MaxRGBPlanes` 都把桌面那一层计入去。
- `MaxStretchFactor` 在有叠加平面时报 8.0，是 Esmart 缩放器的硬件上限；平面数为 1 时按本口桌面窗口的类别报 Cluster 4.0 或 Esmart 8.0，求不到端口时报 1.0（层 0 可以放大）。
  `MaxShrinkFactor` 报 1.0 是能力的限制，不是硬件上限：Esmart 硬件能缩到 1/8
  [参考: docs/external/vop2-hdmi/README.md:388]，核对按 1.0 拒降采样。

## 能力位

`DXGK_MULTIPLANEOVERLAYCAPS` 是 32 位位型，低 11 位有名字 [SDK: d3dkmddi.h:6672-6693]。
本驱动报五位（平面数 2～3），合计 `0x00D4`；平面数 1 时报其中三位，`0x00D0`：

| 位 | 值 | 名字 | 报不报 | 依据 |
|---|---|---|---|---|
| 0 | `0x0001` | 任意旋转 | 不报 | 线性窗口没有旋转位；旋转位在 Cluster 的 AFBC 解码寄存器里 `[推断]` |
| 1 | `0x0002` | 不带独立翻转的旋转 | 不报 | SDK 的 `RotationWithoutIndependentFlip`：能转 90°/180°/270°，但旋转时不能用独立翻转。线性窗口没有旋转位，位 0 与位 1 都不报 `[推断]` |
| 2 | `0x0004` | 垂直翻转 | 有叠加平面时报，只有层 0 时不报 | Esmart 的 `CTRL1` bit31 是 YMIRROR；层 0 不翻转 |
| 3 | `0x0008` | 水平翻转 | 不报 | 水平翻转位同样仅在 AFBC 解码寄存器里 `[推断]` |
| 4 | `0x0010` | 拉伸 RGB | 有叠加平面时报，只有层 0 时不报 | 硬件放大上限 8 倍（滤波按平面的拉伸质量选，取舍见[叠加平面的滤波](../filter/design.md)）；缩小倍率报 1.0，核对拒降采样 |
| 5 | `0x0020` | 拉伸 YUV | 平面数 2～3 且池里有 Esmart 叠加窗口时报 | Esmart 缩放器的色度一组能放大，线性 YUV 只在 Esmart 窗口上扫（[YUV 平面](../yuv-planes/README.md)） |
| 6 | `0x0040` | 双线性滤波 | 报 | Esmart 与 Cluster 两种窗口都能按双线性扫（[叠加平面的滤波](../filter/README.md)） |
| 7 | `0x0080` | 高于双线性的滤波 | 报（凡报双线性的分支都报） | Esmart 的横向放大有双三次一档、Cluster 的横向放大由硬件固定双三次；能缩放的平面两种滤波都要支持，依据见[叠加平面的滤波 › platform.md](../filter/platform.md)与 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:23]、[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplaneoverlaycaps.md:83-89] |
| 8 | `0x0100` | 跨源共享 | 不报 | SDK 的 `Shared`：叠加资源在所有 VidPn 源之间共享。本驱动每源各用一对窗口，资源按源专用 [SDK: d3dkmddi.h:6672-6693] |
| 9 | `0x0200` | 立即翻页 | 不报 | SDK 的 `Immediate`：硬件支持叠加平面的立即翻页。本驱动仅做垂直同步翻页，没有立即翻页的提交路径 `[推断]` |
| 10 | `0x0400` | 平面 0 仅用于虚拟模式 | 不报 | SDK 的 `Plane0ForVirtualModeOnly`：平面 0 的倍率仅用于虚拟模式的桌面。本驱动的平面 0 是桌面扫描平面，不按这个口径缩放 `[推断]` |

## 平面属性的枚举

系统在 `DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3` 里给平面属性 [SDK: d3dkmddi.h:6326-6344]，平面本身在
`DXGK_MULTIPLANE_OVERLAY_PLANE3` 里 [SDK: d3dkmddi.h:6497-6512]。核对用的取值：

| 字段 | 类型 | 放行的取值 | 其它取值 |
|---|---|---|---|
| `LayerIndex` | `UINT` | 0 到平面数−1 | 越界拒 |
| `Format` | `D3DDDIFORMAT` | 21 `A8R8G8B8`、22 `X8R8G8B8`、32 `A8B8G8R8` [SDK: shared/d3dukmdt.h:802-813]；31 `A2B10G10R10` 只在 Cluster 窗口且 AFBC 时放行；NV12（`0x3231564E`）与 YUY2（`0x32595559`）只在叠加层上放行 | 别的格式要先 blit 换，拒；线性 31 与 35 `A2R10G10B10` 也拒（10 位线性扫不了）；NV12、YUY2 给层 0 时拒（桌面窗口只按 32 位 RGB 填）；P010 拒并写原因 |
| `Rotation` | `D3DDDI_ROTATION` | 1 `IDENTITY` [SDK: shared/d3dukmdt.h:1276-1282] | 0 是未定，2～4 是 90°/180°/270°，都拒 |
| `Flags` | `DXGK_MULTIPLANE_OVERLAY_FLAGS` | 0 或 1（`VerticalFlip`） [SDK: d3dkmddi.h:295-312] | 位 1 `HorizontalFlip` 与保留位都拒 |
| `Blend` | `DXGK_MULTIPLANE_OVERLAY_BLEND` | 0 不透明、1 预乘 Alpha [SDK: d3dkmddi.h:314-325] | 其它位型拒 |
| `ColorSpaceType` | `D3DDDI_COLOR_SPACE_TYPE` | RGB 平面：等于本源的输出色彩空间（输出 0 `RGB_FULL_G22_NONE_P709` 时收 0，输出 12 `RGB_FULL_G2084_NONE_P2020` 时收 12）；YUV 平面：输出 0 收 5、6、7、8，输出 12 收 13、16（矩阵见表） | RGB 平面与输出色彩空间不同的值都拒（含 YCbCr 的各种编码、4 `RESERVED`、14、`CUSTOM`）：硬件没有色调映射，不做混用。YUV 平面：HLG、G24、全幅 BT.709、BT.2020 原色的 SDR 平面、SDR 平面在 HDR 输出上、线路矩阵不同，各有原因（[YUV 平面 › 矩阵选择](../yuv-planes/design.md#DSP-MPO-YUV-CSC%20矩阵选择)） |
| `StretchQuality` | `DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY` | 不缩放时 0、1、2 都放行；缩放时收 1（双线性）与 2（`HIGH`，硬件支持的最高档）[SDK: d3dkmddi.h:368-372] | 缩放时 0 是未定，拒；3 起不在枚举里，拒。2 在 Esmart 窗口的横向放大上写双三次，竖向与缩小仍是双线性（[叠加平面的滤波](../filter/README.md)） |
| `SDRWhiteLevel` | `UINT` | 0 或 1000 [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.SDRWhiteLevel] | 其它值拒：硬件调不了亮度 |
| `pPostComposition` | 指针 | 空，或每一项都是恒等（不翻转、不旋转、源矩形等于目标矩形且是整幅模式）[SDK: d3dkmddi.h:6795-6803] | 不恒等的一项按折算判（见 [design.md](design.md#合成后参数)）；翻页不写折算后的平面，各条都通过时仍整次拒绝 |

- `SDRWhiteLevel` 的 0 是缺省取值，不是非法值。SDK 对该成员的说明是 "For SDR content, a value of 0 indicates
  that the driver should map sRGB 1.0 to the default value, which is 80 nits"；HDR 内容的这一项总是 0；
  不在 HDR 模式时这一项被忽略 [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.SDRWhiteLevel]。
  本驱动还放行 1000，因为用户态驱动一直填这个值（设计见 `docs/d3d-umd/present/mpo-present/design.md`）。
  本驱动没有调 SDR 白的硬件路径，两个取值都不做亮度调整；别的取值表示要把 SDR 白提到那个亮度，拒。
- `SDRWhiteLevel` 是接口 2.3 起才有的字段，本驱动按 2.9 以上编，字段在工作区里编得出来。
- 合成后参数 `GetPostCompositionCaps` 与 `pPostComposition` 都是 2.2 起的东西。`GetPostCompositionCaps` 仅在开关
  `PostComp` 的有效值为 1 时安装（`driver/ddi.c` 的显示 DDI 段）；不装时内核替驱动返回 1.0/1.0。
  开关与倍率见[合成后缩放](../post-composition/README.md)。

## 10 位主表面

- 格式 31（`D3DDDIFMT_A2B10G10R10`）来自 DXGI 的 `R10G10B10A2_UNORM`，由 `RkgSurfDxgiToD3dddi`
  换算（`driver/surfdesc.h`）。格式 35（`A2R10G10B10`）只会来自内核自建的线性标准分配。
- VOP2 的 AFBC 解码器只在 Cluster 窗口里，Esmart 窗口没有这一级；10 位 AFBC 的 `WIN_CTRL0` 格式码是
  XRGB101010、`AFBCD_CTRL` 的 AFBC 格式码是 ARGB2101010，红蓝交换按格式 31 置 1
  （`RkgDispCalcMpoClusterAfbcWrites`，`driver/dispout_mpo_calc.c`）。
- AFBC 平面只在 Cluster 窗口上扫；源矩形只要求在分配之内，起点不必是 (0,0)，越出分配才拒。核对的判据与叠加窗口写表、桌面布局切换计划同一口径；详见[10 位主表面扫描](../../hdr/argb10-scanout/design.md)。
- 提交模式仍是 8 位格式 21、22：系统在 HDR 下按源模式集提交，10 位格式由第 3 版平面属性携带，
  不由源模式集决定（依据见[dxgkrnl 的高级颜色](../../../external/dxgkrnl/advanced-color.md)与
  [HDR10 信号的平台事实](../../hdr/hdr10-signaling/platform.md)）。

## VOP2 的限制

- 缩放倍率在 1/8 到 8 之间；Esmart 窗口降采样时源宽不能是奇数。输入的尺寸上限是 4096×4320
  [参考: docs/external/vop2-hdmi/README.md:384-388、:401-402]。
- 两种窗口的旋转与翻转仅有垂直：Esmart 的 `CTRL1` bit31 是 YMIRROR；90°/270° 与水平翻转的位在
  Cluster 的 AFBC 解码寄存器里，主线仅在 AFBC 分支写。
- 直接翻转的提交模式仅认 `A8R8G8B8` 与 `X8R8G8B8` 两档；`A8B8G8R8` 同样是 32 位格式、每像素 4 字节。
  10 位分配格式 31 加 AFBC 可以与 21、22 的提交模式并存，但只在 Cluster 窗口上扫
  （`driver/dispout_calc.c` 的直接翻转核对；`driver/alloc.c` 的分配记录）。

## 系统用叠加平面的条件

本节写系统一侧在查询驱动之前判的条件，以及应用侧两个查询的取值来源。依据是开发板同版本 dxgkrnl.sys 的反汇编
（10.0.26100.9444 ARM64，函数名取自它的符号）。dxgi.dll 只有电脑上 x64 的
26100.9711 版，没有符号，函数按虚表的项序认，与开发板的 ARM64 版没有逐条对过，标"反汇编（dxgi）"。
更完整的依据见[dxgkrnl 的外部事实](../../../external/dxgkrnl/README.md)。

### 内核在适配器初始化时定的四项

`DXGADAPTER::ReadConfig` 在适配器初始化时按驱动能力与安装了哪些 DDI 定下面四项，之后的查询仅读这四项
（dxgkrnl `DXGADAPTER::ReadConfig`）：

| 项（`DXGADAPTER` 里的标志） | 条件 | 本驱动 |
|---|---|---|
| 支持多平面 | `DRIVERCAPS.SupportMultiPlaneOverlay`；下一项是 0、第 1 与第 2 版设扫描地址也都没挂时清 0 | 1：`Mpo` 非 0 且池有两个平面时报 1；接口 3.2 档不论开关都报 1 |
| 第 3 版 DDI 可用 | 安装 `SetVidPnSourceAddressWithMultiPlaneOverlay3`，且 `WDDMVersion` ≥ `0x2200`（`0x2100`～`0x21FF` 另有条件） | 1：第 3 版两个 DDI 都挂，`WDDMVersion` 是 `0x3000` |
| 内核能力可用 | 上一项为 1、`WDDMVersion` ≥ `0x2200`，且安装 `GetMultiPlaneOverlayCaps` **或** `GetPostCompositionCaps` | 1：安装前者 |
| 非主显示器可用 | 第 3 版 DDI 可用且支持多平面 | 1 |

- 内核查询驱动之前都先看第二项：`SupportCheckMultiPlaneOverlaySupport3`、`SupportGetMultiPlaneOverlayCaps`、
  `SupportGetPostCompositionCaps` 各判"对应的 DDI 已安装且第 3 版 DDI 可用"。
- DDI 槽的认法：`SupportGetMultiPlaneOverlayCaps`、`SupportGetPostCompositionCaps`、`SupportCheckMultiPlaneOverlaySupport3`
  各读对应 DDI 的槽。`DXGADAPTER::Initialize` 按第 1～3 版多平面记功能使用时读三个槽；其中第 3 版那一槽是设扫描地址
  第 3 版，依据是它与核对第 3 版的槽相邻 `[推断]`。
- 支持多平面一项另有一条仅对高通（厂商号 `QCOM`）的例外，与本驱动无关。

### GetPostCompositionCaps 不是必须的

结论：系统提叠加平面不要求挂 `GetPostCompositionCaps`，本驱动不挂。依据：

- 内核能力可用一项是"两个能力 DDI 挂一个即可"。
- 查询类型 45（`KMTQAITYPE_MPOKERNELCAPS_SUPPORT`）返回"支持多平面，且两个能力 DDI 安装了一个"。
- 用户态的 `D3DKMTGetPostCompositionCaps` 进 `ADAPTER_DISPLAY::GetPostCompositionCaps`：先把两个倍率写成 1.0、
  返回成功，只有安装了这个 DDI 且源在用时才查询驱动。因此没挂时用户态取得的是 1.0/1.0，就是"不支持整面缩放"的
  最小值，挂上再报同样的值没有区别。
- 出参仅有两个倍率 [SDK: d3dkmddi.h:6720-6725]，两个能力 DDI 在 DDI 表里相邻、同属 2.2 段
  [SDK: km/dispmprt.h:2934-2935]。
- Microsoft 文档对这个 DDI 是否"必须"的原文：未确认。本机没有文档页。

### SupportsOverlays 与 CheckOverlaySupport 的取值来源

两者都不是本模块的判据：NVIDIA 机器上 `SupportsOverlays` 同样是 0（开发板外实测，未核实其版本）。

- 下面"主显示器"是 dxgi 里输出对象的一个标志字节，枚举时仅给桌面矩形左上角在 (0,0) 的输出置 1
  （反汇编（dxgi））；把它读作主显示器是推断 `[推断]`。
- `IDXGIOutput2::SupportsOverlays`（`IDXGIOutput` 虚表第 23 项）仅对主显示器发查询类型 23
  （`KMTQAITYPE_MULTIPLANEOVERLAY_HUD_SUPPORT`，`Update` = 0），返回其中的 `HudSupported`；其它输出直接返回 FALSE。
- 内核对类型 23：`Update` = 0 时 `KernelSupported` 返回"支持多平面"，`HudSupported` 返回 `ADAPTER_RENDER` 里记下的一个值。
  这个值由 `Update` = 1 的调用写进来，写之前内核核对调用进程的一个标志位，不带这一位的进程被拒
  [SDK: shared/d3dkmthk.h:2049-2055]。这个进程按理是 dwm `[推断]`。因此 `SupportsOverlays` 报的是系统合成一侧
  写给内核的结论，驱动报的能力改不了它。
- `IDXGIOutput3::CheckOverlaySupport`（第 24 项）的顺序（反汇编（dxgi））：
  1. 主显示器放行；其它输出发查询类型 38（`MULTIPLANEOVERLAY_SECONDARY_SUPPORT`，内核返回非主显示器可用一项）。
  2. 查询类型 45 为真时调 `D3DKMTGetMultiPlaneOverlayCaps` 与 `D3DKMTGetPostCompositionCaps`，任一失败时 flags 为 0。
     类型 45 为假时改为查询设备的私有接口，dxgi 自己的实现返回 `E_NOTIMPL`，flags 为 0。
  3. RGB 格式要求 `MaxRGBPlanes` ≥ 1。
  4. 要求设备的 `CheckFeatureSupport(FORMAT_SUPPORT2)` 带 `0x4000`（`MULTIPLANE_OVERLAY`），这一位由用户态驱动报。
  5. `StretchRGB` 置位且 `MaxRGBPlanes` 大于 1 时 flags 为 2（`SCALING`），否则为 1（`DIRECT`）。
- 内核对 `D3DKMTGetMultiPlaneOverlayCaps` 先填缺省值：`MaxPlanes` 1，其余 0，倍率 1.0。支持多平面、
  `SupportGetMultiPlaneOverlayCaps` 为真且源在用（`IsVidPnSourceActive`）时才查询驱动；驱动返回 `MaxPlanes` 0 时仍用缺省值。
  驱动给出取值时 `OverlayCaps` 取驱动的低 11 位，再置 bit11 `Version3DDISupport`
  （dxgkrnl `ADAPTER_DISPLAY::GetMultiPlaneOverlayCaps`；[SDK: shared/d3dkmthk.h:1334-1356]）。
- 本驱动报 3 个平面、RGB 3 个、能力位 `0x00D4`（含 `StretchRGB` 与高于双线性的滤波），按上面的顺序得 flags 2。开发板实测在板上都是 `flags=0x2`。得 0 时，要么在查询驱动之前停了（主显示器一闸、类型 45、源不在用），要么驱动返回了
  0 个平面，要么格式位缺。

### 驱动能报而没报的

结论：内核一侧没有查到本驱动能报而没报的能力位、平面数或 DDI。

- 上面四项本驱动都是 1。`CheckOverlaySupport` 仅看 `MaxRGBPlanes`、`MaxYUVPlanes` 与 `StretchRGB`、`StretchYUV`
  两位，其它能力位不影响它。
- 格式：B8G8R8A8 在 `CheckOverlaySupport` 里看的是用户态驱动的 `MULTIPLANE_OVERLAY` 格式位；用户态驱动对
  B8G8R8A8、B8G8R8X8、R8G8B8A8 三族报告了这一位（`docs/d3d-umd/present/mpo-present/design.md`）。
- dwm 选不选窗口型 RGB 交换链上叠加平面，判断在 dwm 自己的代码里。本机没有它的反汇编：未确认。
- 用户态驱动仅收 DXGI 1.2 的表，没有 1.3 起的 `pfnPresentMultiplaneOverlay1` 与
  `pfnCheckMultiplaneOverlayColorSpaceSupport`（`docs/d3d-umd/present/mpo-present/`）。dwm 是否因此不提叠加平面：
  未确认。

## 开发板实测的读数

- 两台扩展时，系统把每帧翻页交给第 3 版：源 1 的那一次平面数为 1、图层 0、开着、上下文 1，
  段 2 地址 `0xdf409000`。
- 同一次翻页的模式是 1920×1080、格式 21（`A8R8G8B8`）、旋转 1（恒等）。主机单测按这四个字段构造单平面请求。
- 开发板实测（`DeskCluster` = 3、`Mpo` = 1、扩展模式）：两个口各运行 `d3d11probe -mpo`，两个口的结果都是
  `composed=25 overlay=0`。`gpudiag disp` 打出
  `mpo check: size 352 version 2; source 0 calls 2 pass 0 reject 2, source 1 calls 2 pass 0 reject 2; plane off 0, no source 0`
  与 `mpo caps: source 0 calls 16, last MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 0 OverlayCaps 0x000000D4
  MaxStretchFactor 8.000 (0x41000000) MaxShrinkFactor 1.000 (0x3f800000); source 1 calls 16`，两个源的能力相同。
  内核日志每个原因仅打一行：`W disp.mpo: check source 0 rejected (Mpo 1): plane 0 layer 0 window CLUSTER1,
  field SDRWhiteLevel, value 0 (0x00000000)`，以及一行能力查询
  `I disp.mpo: caps source 0 call 5 (Mpo 1, port 1)` 后接六个能力取值。
- 平面属性里仅有被拒字段有完整读数：`SDRWhiteLevel` 取值 0 是普通 SDR 桌面平面（层 0，窗口 CLUSTER1），
  按 SDK 是缺省 80 尼特，放宽后放行。通过行的颜色空间等其余字段没有板上读数，
  因此仍按 SDK 把每个枚举的未定与未指定取值都输入单测（`TestMpoCheck`，`test/disp/mpo_check.c`）。
- 开发板实测另一组：两个口的探针 `CheckOverlaySupport` 都是 `flags=0x0`。
  GPU 设备重启之后到探针结束，日志里没有一行 `disp.mpo: caps`，也没有核对的拒绝行；当时能力查询每源前 8 次逐次写，
  因此这段时间驱动没收到能力查询。
- 按"SupportsOverlays 与 CheckOverlaySupport 的取值来源"一节，驱动没收到能力查询而 flags 为 0，是在查询驱动之前停了：主显示器一闸、查询类型 45 或源不在用。是哪一闸：未确认。上板时 `gpudiag disp` 的 `mpo caps` 一行 calls 为 0
  即属于这一类；calls 非 0 而 flags 仍为 0，要看能力行里报的 `MaxRGBPlanes`。
