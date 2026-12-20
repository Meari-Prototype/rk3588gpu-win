# 立体 3D 的平台事实

本文件只写外部接口与本项目的对应关系。HDMI 1.4b 规范原文不是公开文档，本项目没有可引用的条文页；凡涉及帧封装与厂商信息帧，均以 Linux 现行实现、公开 WDDM/SDK 头与公开 DDI 文档为依据，不把二手描述写成规范原文。

## WDDM / DXGI 原文与位值

### 能力枚举与源模式类型

`windows-driver-docs/windows-driver-docs-pr/display/stereoscopic-3d.md:21` 原文：

> "The KMD enumerates stereo capabilities only when it recognizes that such a display is connected to the system."

本项目对应：`Stereo3d` 只由 HDMI EDID 的 3D 字段与至少一条可用帧封装模式推出；DP 目标不准备立体源，两个 HDMI 口也只在目标能力成立时报 `MonitorLinkInfo.Capabilities.Stereo`。

公开 SDK 头 `d3dkmdt.h` [SDK: shared/d3dkmdt.h:159-164]：

- `D3DKMDT_RMT_GRAPHICS = 1`
- `D3DKMDT_RMT_GRAPHICS_STEREO = 3`
- `D3DKMDT_RMT_GRAPHICS_STEREO_ADVANCED_SCAN = 4`

`d3dkmdt.h` [SDK: if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/shared/d3dkmdt.h:2390-2432] 的 `DXGK_MONITORLINKINFO_CAPABILITIES`：`Stereo` 是 bit0，注释值 `0x00000001`。本项目只收/报 `GRAPHICS_STEREO`，不收 `ADVANCED_SCAN`。

### 呈现与翻页标志

公开 WDK 头 `d3dkmddi.h` [SDK: shared/d3dkmddi.h:182-185] 给 `DXGK_PRESENTFLAGS`：

| 位 | 头文件注释原文 | 本项目解释 |
|---|---|---|
| `FlipStereo` / `0x00000100` | 无额外注释 | 立体分配左右两图一起翻 |
| `FlipStereoTemporaryMono` / `0x00000200` | `Use the left image only when making a stereo frame` | 左右两部分都用左图像 |
| `FlipStereoPreferRight` / `0x00000400` | `Used when a stereo primary is cloned to a mono monitor. Cannot be used with FlipStereoTemporaryMono` | 克隆到非立体监视器时可用右图像 |
| `BltStereoUseRight` / `0x00000800` | `Used when presenting from a stereo back buffer to a mono surface. The right image must be used.` | 立体到单目的 Blt 用右图 |

公开 DDI 页 `windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_presentflags.md` 写得更完整：

- 第 109 行："Specifies whether the driver should flip both left and right images of a stereo allocation."
- 第 125 行：TemporaryMono "should scan out only from the left image to produce both images of a stereo frame"。
- 第 127 行：只有当前显示模式类型报成 `D3DKMDT_RMT_GRAPHICS_STEREO_ADVANCED_SCAN` 时才应设置 TemporaryMono。
- 第 139-143 行：PreferRight 是“clones a stereo primary allocation to a mono monitor”时用右图像，且不能与 TemporaryMono 同置。

本项目不报 `ADVANCED_SCAN`；按这条规则，系统不应送 TemporaryMono；驱动把它当异常输入作最后处理，两窗同扫左图并写警告，不把它当正常非立体源上的立体内容。

`DXGK_SETVIDPNSOURCEADDRESS_FLAGS` 的 DDI 页 `ns-d3dkmddi-_dxgk_setvidpnsourceaddress_flags.md:155-160` 原文要求：任一立体翻页位置位时，`hAllocation` 指向带 Stereo 标志建立的分配，`PrimarySegment/PrimaryAddress` 指向“the starting physical address of the allocation”。因此内核看到的是整个两视图分配的起点；右视图偏移是分配私有布局，不由这个地址字段携带。

`d3dkmddi.h` 中多平面输入标志另有一组位：第 1 版多平面输入 `FlipStereo = 0x00000008`、第 3 版多平面输入 `FlipStereo = 0x00000001`；对应 TemporaryMono/PreferRight 分别见 `d3dkmddi.h` [SDK: if_re/packages/Microsoft.Windows.WDK.ARM64.10.0.26100.6584/c/Include/10.0.26100.0/shared/d3dkmddi.h:6224-6226、6254-6256]。注意 `6226` 行 PreferRight 的十六进制注释与位序及 DDI 页不一致，本项目按位序与 DDI 页，不照搬该注释。

### UMD 与分配标志

公开 SDK 头位值：

| 项 | 值 | 出处 |
|---|---:|---|
| `D3DDDI_ALLOCATIONINFO.Flags.Primary` | `0x00000001` | `d3dukmdt.h` [SDK: if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/shared/d3dukmdt.h:398-407] |
| `D3DDDI_ALLOCATIONINFO.Flags.Stereo` | `0x00000002` | 同上 |
| `DXGI_DDI_PRIMARY_STEREO` | `0x4` | `dxgiddi.h` [SDK: if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/um/dxgiddi.h:208] |
| `DXGI_DDI_PRESENT_FLAGS.Blt` / `Flip` | `0x1` / `0x2` | `dxgiddi.h` [SDK: if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/um/dxgiddi.h:68-71] |
| `DXGI_DDI_PRESENT_FLAGS.PreferRight` / `TemporaryMono` | `0x4` / `0x8` | `dxgiddi.h` [SDK: if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/um/dxgiddi.h:72-73] |

`windows-driver-docs-pr/display/stereoscopic-3d.md` 还说立体设计对操作系统隐藏具体显示技术，KMD 直接面对显示器并理解 EDID。项目对应：UMD 只表达两个全尺寸视图与一个立体分配，HDMI 帧封装的行加倍、有效空白与 VSI 全由内核完成。

## 系统开放立体模式的条件

应用经 `IDXGIOutput1::GetDisplayModeList1` 看到立体模式，要过三层：驱动的 VidPN 源模式集、dxgkrnl 的显示模式表、DXGI 的立体开关。下面三小节分别写每一层的规则。依据为反汇编的条目写二进制与函数名：dxgkrnl 是开发板映像 10.0.26100.9444（ARM64，见 [dxgkrnl 与 dxgmms2](../../../external/dxgkrnl/README.md#映像版本)）；dxgi 是本机 x64 的 `C:\Windows\System32\dxgi.dll` 10.0.26100.9818，本机没有与它匹配的符号，按导入函数、字符串与 WNF 状态名定位。本机符号缓存里另有一份 ARM64 dxgi 的符号文件（带 ARM64EC 的 `$$h` 名字，对应的映像本机没有，版本号未查明），只用其中的公共符号名确认 `StereoModuleData::IsStereoEnabledInternal`、`GetStereoConfigDefaultValue`、`CDXGIFactory::SetStereoEnabled` 等函数存在，没有用它定位代码。开发板上 ARM64 的 dxgi 没有反汇编，按同一版本系列推断规则相同 [推断]。

### dxgkrnl：显示模式表里的 `Stereo` 位

- 模式表由 `OBTAIN_MODES_ON_SOURCE` 生成：逐条取路径源模式集里的源模式，只收 `Type` 为 `GRAPHICS`、`GRAPHICS_STEREO`、`GRAPHICS_STEREO_ADVANCED_SCAN` 且 `PrimSurfSize` 等于 `VisibleRegionSize` 的；pin 上这条源模式后再逐条取目标模式。
- 源模式的 `Type` 是 `GRAPHICS_STEREO` 或 `ADVANCED_SCAN` 时，这一项置 `Stereo`（`ADVANCED_SCAN` 另置 `AdvancedScanCapable`），并直接置 `ValidatedAgainstMonitorCaps`，不再按监视器源模式集核对。`Stereo` 位只来自源模式的类型，与 EDID、链路能力无关。
- `D3DKMTGetDisplayModeList`（dxgkrnl 的 `DxgkGetDisplayModeList`）返回前调 `ADAPTER_DISPLAY::IsStereoModeDisabledOnVidPnSource`：这个源当前显示模式记录里的 HDR 像素格式（由 `ADAPTER_DISPLAY::DetermineHdrPixelFormatFromColorSpace` 按输出色彩空间计算）不为 0 时，把带 `Stereo` 的项全部去掉。即源处于 HDR 时系统不列立体模式。
- `DxgkpAdapterCheckStereoMode`（系统查询某个源能否进立体）先看上一条；再看当前模式是否带 `Stereo`；都不是时用 `MonitorGetLinkInfoFromTarget` 读这个源第一个目标的 `MonitorLinkInfo`，`Capabilities.Stereo`（位 0）为 0 就判不能立体，为 1 才在模式表里找带 `Stereo` 的项。
- 模式表记录 `D3DKMT_DISPLAYMODE` 的 `Flags` 是两个 32 位字：`ValidatedAgainstMonitorCaps`、`RoundedFakeMode` 之后有一个 `UINT : 0` 零宽位域 [SDK: shared/d3dkmthk.h:309]，`Stereo` 是第二个字的位 4（结构内偏移 0x28，掩码 0x10），反汇编里的判读与此一致。说明页写的"eighth bit … (0x00000080)"[参考: ext-src/ms-sdk-api-dxgi-stereo/ns-d3dkmthk-_d3dkmdt_displaymode_flags.md:93] 与头文件布局不符，按头文件与二进制。

### DXGI：系统立体开关

- 开关的值存在 WNF 状态 `WNF_DX_STEREO_CONFIG` 里（dxgkrnl 与 dxgi 都带这个状态名，取值相同）。dxgi 用 `RtlQueryWnfStateData` 读它，并订阅变化；状态数据为 4 字节时取这个值，没有数据时取缺省值。
- 缺省值由 `RtlGetDeviceFamilyInfoEnum` 决定：设备族为 `DEVICEFAMILYINFOENUM_XBOX`（5）或 `DEVICEFAMILYINFOENUM_XBOXSRA`（0xB）[SDK: um/winnt.h:24668、24674] 时为 1，其余（含桌面）为 0。开发板是 Windows 11 IoT 企业版 LTSC，设备族按桌面算 [推断]，缺省为 0。
- dxgkrnl 里写这个状态的只有 `DxgkSetStereoEnabled`（用户态入口 `D3DKMTSetStereoEnabled(BOOL)`，[SDK: shared/d3dkmthk.h:5739]）：调用进程要有 DXGI 进程对象并通过一项调用方核对，之后按参数发布 1 或 0。核对的内容没有查明。dxgi 里的 `CDXGIFactory::SetStereoEnabled` 按名字取这个入口。
- `GetDisplayModeList1`：`Flags` 带 `DXGI_ENUM_MODES_STEREO` 且开关为 1，或带 `DXGI_ENUM_MODES_DISABLED_STEREO` [SDK: shared/dxgi1_2.h:1232、1234] 时保留立体项；否则逐项去掉 `Stereo` 不为 0 的项。开关为 0 时，只带 `STEREO` 的调用无法获得立体模式，加 `DISABLED_STEREO` 的调用才列出立体模式。说明页只写"does not enumerate stereo modes unless you specify the DXGI_ENUM_MODES_STEREO flag"[参考: ext-src/ms-sdk-api-dxgi-stereo/nf-dxgi1_2-idxgioutput1-getdisplaymodelist1.md:85]，没有写开关这一条件。
- `IsWindowedStereoEnabled` 返回开关值与另一项 DWM 立体合成状态（另一个 WNF 状态）的与。说明页的条件是"All adapters … capable of stereo"与"system policy and hardware are configured so that the Desktop Window Manager (DWM) performs stereo composition"[参考: ext-src/ms-sdk-api-dxgi-stereo/nf-dxgi1_2-idxgifactory2-iswindowedstereoenabled.md:66-67]。
- dxgi 建内部模式缓存时，`ValidatedAgainstMonitorCaps` 为 0 的立体项不收；dxgkrnl 对立体源已直接置这一位，本驱动报告的立体模式不受这一条影响。
- 开关在"设置"里的位置：本机参考查不到，本系统版本上是否还有界面未查明。

### 驱动要声明的

- 内核：HDMI 目标的 `MonitorLinkInfo.Capabilities.Stereo`；源模式集里 `Type = D3DKMDT_RMT_GRAPHICS_STEREO`、`PrimSurfSize = VisibleRegionSize` 的源模式，且系统列模式时 pin 上它后目标模式集里有可配对的帧封装模式。
- 用户态：上面两层的判定里没有用到 D3D 用户态驱动的能力回答。`IsWindowedStereoEnabled` 说明页的"capable of stereo"只指驱动按 WDDM 1.2 实现 [参考: ext-src/ms-sdk-api-dxgi-stereo/nf-dxgi1_2-idxgifactory2-iswindowedstereoenabled.md:66]。

### 对开发板读数的判定

开发板实测（注入带 3D 的 EDID 后）：`windowed_enabled value=0`；两个输出口 `GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO)` 都是 `count=33 stereo=0`；驱动写过 `source 0 stereo source modes 2 for target 1` 与 `stereo yes (stereo3d 1)`。

- 已判定：`windowed_enabled value=0` 与系统立体开关为缺省 0 相符；开关为 0 时 DXGI 按上节规则去掉立体项，`stereo=0` 不需要驱动一侧出错也会出现。
- 可能的原因（按下一项证据区分）：
  1. 系统立体开关为 0，dxgkrnl 的表里有立体模式：`kmt` 行 `stereo` 不为 0，`modes_disabled` 行 `stereo` 不为 0。
  2. 源处于 HDR，dxgkrnl 去掉了立体模式：`kmt` 行 `hdr=1`、`stereo=0`。
  3. 系统列模式时驱动没有报立体源模式（例如那时目标已 pin 在非帧封装模式）：内核日志 `stereo source modes 0 (target pinned …)` 一类 D 行，`kmt` 行 `stereo=0`、`hdr=0`。
- 本机参考查不到：系统立体开关的界面位置；`DxgkSetStereoEnabled` 的调用方核对内容。

## HDMI / CTA / Linux 事实

### 3D 结构与模式标志不是同一套数

Linux `hdmi.h` [参考: ext-src/linux-drm-modes/hdmi.h:374-382] 的 infoframe 结构值：

- `HDMI_3D_STRUCTURE_FRAME_PACKING = 0`
- `HDMI_3D_STRUCTURE_TOP_AND_BOTTOM = 6`
- `HDMI_3D_STRUCTURE_SIDE_BY_SIDE_HALF = 8`

Linux `drm_mode.h` [参考: ext-src/linux-drm-modes/drm_mode.h:75-84] 的 mode flag 编码：

- `DRM_MODE_FLAG_3D_MASK = 0x1f << 14`
- `DRM_MODE_FLAG_3D_FRAME_PACKING = 1 << 14`
- `DRM_MODE_FLAG_3D_TOP_AND_BOTTOM = 7 << 14`
- `DRM_MODE_FLAG_3D_SIDE_BY_SIDE_HALF = 8 << 14`

二者不能混用：infoframe 里的 frame packing 结构值是 0，而 DRM mode flag 里的 frame packing 编码是 1。

### Linux 必备立体模式表

`drm_edid.c` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4709-4720] 的 `stereo_mandatory_modes[]`：

| 尺寸/刷新率 | 3D 结构 |
|---|---|
| 1920×1080@24 | top-and-bottom、frame packing |
| 1920×1080@50 隔行 | side-by-side half |
| 1920×1080@60 隔行 | side-by-side half |
| 1280×720@50 | top-and-bottom、frame packing |
| 1280×720@60 | top-and-bottom、frame packing |

本项目只实施其中三条 frame packing 逐行格式：1920×1080@24、1280×720@50、1280×720@60。隔行的 side-by-side half 与上下格式不实施。

### HDMI VSDB 字段与派生规则

Linux `do_hdmi_vsdb_modes`[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4840-4965]的边界与字段顺序：

1. VSDB 载荷不足 8 字节、字节 8 的 `HDMI_Video_Present` 为 0，或延迟字节后装不下两个视频能力字节，都不读 3D 字段。
2. `3D_Present` 是延迟字节后下一字节的 bit7；`3D_Multi_present` 是同字节 bits6:5。
3. 下一字节 bits7:5 是 HDMI VIC 列表长度，bits4:0 是 `HDMI_3D_LEN`。
4. `3D_Multi_present = 1` 时只有 `3D_Structure_ALL`；为 2 时另有 `3D_MASK`。`3D_Structure_ALL` 是 16 位结构位图：bit0 = frame packing、bit6 = top-and-bottom、bit8 = side-by-side-half；`3D_MASK` 的 bit0～bit15 选择这些结构适用视频数据块里的哪几个 SVD（没有 `3D_MASK` 时 Linux 按 0xFFFF）。Linux `add_3d_struct_modes` 正是按 `1 << 0`、`1 << 6`、`1 << 8` 三笔判定 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4775-4818]。
5. 只有余下的逐条项才把低 4 位当 4 位结构值 `3D_Structure_X`：frame packing 是 0，top-and-bottom 是 6；高 4 位是 `2D_VIC_order_X`。side-by-side-half 是 8 且还要 `3D_Detail_X` 高 4 位为 1；若 detail 字节越出最后一条就停止。

本项目沿用这些边界与原因码，但有一个有意差异：Linux 会把必备模式作为新模式加进显示器模式表；本项目只在 EDID 已收下的 2D 模式上派生 `Fp3d`，不凭空新增显示器没列的 1080p24/720p50。链路上限过滤也是项目规则：`2 × 像素时钟` 必须不超过显示器链路上限和源端 600 MHz。

### 帧封装时序

Linux `drm_mode_set_crtcinfo` 在 `CRTC_STEREO_DOUBLE` 下对 frame packing 的处理[参考: ext-src/linux-drm-modes/drm_modes.c:1391-1399]逐字是：

```c
p->crtc_clock *= 2;
p->crtc_vdisplay += p->crtc_vtotal;
p->crtc_vsync_start += p->crtc_vtotal;
p->crtc_vsync_end += p->crtc_vtotal;
p->crtc_vtotal += p->crtc_vtotal;
```

在加之前 `crtc_vtotal` 已复制为二维 `vtotal`；右视图有效区起点因此就是二维 `VTotal`。两个视图之间的有效空白行数是 `VTotal - VDisplay`。Linux 代码没有写“这段空白应填什么颜色”的规范条文；本项目的黑场行为是工程实现选择，不写成 HDMI 1.4b 原文。

### 厂商信息帧字节与写序

Linux `hdmi_vendor_infoframe_pack_only`[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:598-655]的字节格式：

- 头三字节是 type/version/length，第 4 字节为校验和，先写 0 后统一计算；
- payload 前三个字节固定为 HDMI OUI `03 0c 00`；
- 带 3D 时第 8 字节（数组下标 7）写 `0x2 << 5`，下一字节写 `(s3d_struct & 0xf) << 4`；
- HDMI VIC 与 3D 结构互斥，`vic != 0` 且 `s3d_struct != INVALID` 是 `-EINVAL`。

本项目实际三/二维尾随帧：

| 用途 | 打包后的 9 字节 | 三个小端内容字 |
|---|---|---|
| frame packing 3D（长度 5） | `81 01 05 2A 03 0C 00 40 00` | `0x00050181`、`0x000C032A`、`0x00000040` |
| 2D 尾随（长度 4） | `81 01 04 6B 03 0C 00 00` | `0x00040181`、`0x000C036B`、`0x00000000` |

Linux HDMI-QP 写序[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:856-861、936-951]：先清 `PKTSCHED_VSI_TX_EN`，写 `PKT_VSI_CONTENTS0` 起的信息帧内容，清 `PKTSCHED_VSI_FIELDRATE`，再置 `PKTSCHED_VSI_TX_EN`。本项目沿用这个顺序并额外读回内容与使能位。

Linux 还解释为什么离开 3D 后仍发 2D 尾随帧。`drm_hdmi_vendor_infoframe_from_display_mode` 的注释[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7604-7611]原文：

> "Even if it's not absolutely necessary to send the infoframe (ie.vic==0 and s3d_struct==0) we will still send it if we know that the sink can handle it. This is based on a suggestion in HDMI 2.0 Appendix F. Apparently some sinks have trouble realizing that they should switch from 3D to 2D mode if the source simply stops sending the infoframe when it wants to switch from 3D to 2D."

本项目的对应规则更窄：从未进过 3D 的 HDMI 口不多写 VSI；一旦进过 3D，回到非立体时补 2D 尾随帧。HDMI VIC 厂商帧是另一种 video format，本模块不因实现 3D VSI 而开始发 HDMI VIC 1～4。

## 项目行为对照

| 外部规则 | 项目行为 |
|---|---|
| 只在识别到支持显示器时枚举立体能力 | `Stereo3d` 由 EDID 与可用帧封装模式共同决定，DP 排除 |
| `GRAPHICS_STEREO` 两图一起扫 | 桌面窗扫左图、借来的叠加窗扫右图，同一写组生效 |
| `ADVANCED_SCAN` 才应收 TemporaryMono | 项目不报该类型；收到时防御性两窗扫左图并警告 |
| 立体翻页地址是整个分配起点 | 内核按 `RKG_SURF_PRIV.RightOffset` 自己定位右图 |
| frame packing 时序纵向翻倍 | 输出时钟、VP、PHY、链路计划与音频都用加倍后的真实时钟 |
| 进出 3D 的 VSI 要读回确认 | 未确认记 `unknown`，不假装硬件已停 |
| HDMI VIC 厂商帧与 3D 结构互斥 | 本模块只发 3D/2D 尾随；HDMI VIC 1～4 仍不实施 |
