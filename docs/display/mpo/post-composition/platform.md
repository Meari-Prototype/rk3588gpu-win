# 合成后缩放的平台事实

本文件写合成后参数与虚拟模式的系统规则，以及 RK3588 VOP2 的视频端口后处理缩放与窗口缩放能力，逐条标出处。
本驱动的取舍见 [design.md](design.md)。

- 本驱动的第一个口用视频端口 VP2，第二个口用 VP1；窗口归属见[多平面叠加](../README.md#每口能叠几层)。
- 参考源码：厂商内核 `ext-src/rockchip-kernel-vop2/`（`rockchip_drm_vop2.c`、`rockchip_vop2_reg.c`）与主线内核 `ext-src/linux-mainline-vop2/`（同名两个文件）。
- RK3588 的技术参考手册（TRM）：未确认。查过 Radxa 板级资料与[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，搜索词为 `TRM`、`手册`、`Technical Reference`、`POST_SCL`。

## SDK 的结构与字段

| 项 | 内容 | 依据 |
|---|---|---|
| 合成后参数的翻转位 | `VerticalFlip` 为 bit0，`HorizontalFlip` 为 bit1，其余 30 位保留 | [SDK: d3dkmddi.h:6514-6526] |
| 合成后参数 | `Flags`、`SrcRect`、`DstRect`、`Rotation` 四项；没有拉伸质量一类的滤波字段 | [SDK: d3dkmddi.h:6528-6534] |
| 第 3 版设扫描地址 | 每次调用一个源，带一项 `pPostComposition`，可以为空 | [SDK: d3dkmddi.h:6542-6557] |
| 第 3 版核对 | `PostCompositionCount` 项，每项自带 `VidPnSourceId` | [SDK: d3dkmddi.h:6789-6803] |
| 合成后能力查询 | `DXGKARG_GETPOSTCOMPOSITIONCAPS` 入参源号，出参 `MaxStretchFactor`、`MaxShrinkFactor` 两个 float；PASSIVE 级调用 | [SDK: d3dkmddi.h:6720-6739] |
| 平面 0 仅用于虚拟模式 | `Plane0ForVirtualModeOnly`："Stretching plane 0 will also stretch the HW cursor and should only be used for virtual mode support" | [SDK: d3dkmddi.h:6688] |
| 虚拟模式能力位 | `DXGK_DISPLAY_DRIVERCAPS_EXTENSION.VirtualModeSupport`，bit1（`0x2`） | [SDK: d3dkmddi.h:2792-2828] |
| 用户态的合成后参数 | `D3DKMT_MULTIPLANE_OVERLAY_POST_COMPOSITION` 与带源号的一版，字段与内核一侧相同 | [SDK: shared/d3dkmthk.h:1196-1222] |
| 用户态的核对与呈现 | `D3DKMT_CHECKMULTIPLANEOVERLAYSUPPORT3.ppPostComposition`；`D3DKMT_PRESENT_MULTIPLANE_OVERLAY3.pPostComposition` | [SDK: shared/d3dkmthk.h:1224-1237、:1308-1330] |
| 用户态的合成后能力 | `D3DKMT_GET_POST_COMPOSITION_CAPS` | [SDK: shared/d3dkmthk.h:1370-1376] |
| 两个用户态能力 | `D3DKMT_WDDM_1_3_CAPS.SupportVirtualModes`（查询类型 22）；`D3DKMT_DRIVERCAPS_EXT.VirtualModeSupport`（查询类型 32） | [SDK: shared/d3dkmdt.h:1933-1949、:2357-2369][SDK: shared/d3dkmthk.h:2381、:2395] |
| 源属主的虚拟模式开关 | `D3DKMT_VIDPNSOURCEOWNER_FLAGS.DisableDWMVirtualMode` | [SDK: shared/d3dkmthk.h:4173] |

## 微软文档

| 规则 | 内容 | 依据 |
|---|---|---|
| 平面没有覆盖的区域扫黑 | 硬件可以假定最底层有一层整屏的黑色平面 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:14、:64] |
| 缩放的滤波 | 支持缩放的平面必须支持双线性与高于双线性的滤波 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:23] |
| 单平面的处理顺序 | 按源矩形裁剪，先水平翻转再垂直翻转，再按目标矩形缩放与裁剪，最后与其它层混合 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:31-35] |
| 复制时的多平面 | 多个输出同时工作时，所有输出都支持才报告多平面 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:18] |
| 支持虚拟模式的路径 | `DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE` 置位时，路径的源一侧改用 `cloneGroupId` 与 `sourceModeInfoIdx`，目标一侧改用 `desktopModeInfoIdx` 与 `targetModeInfoIdx` | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/relationship-of-mode-information-to-path-information.md:15-25] |
| 虚拟模式与复制 | 两条路径对虚拟模式的支持不同时不能组成复制；支持时按复制组号组成虚拟复制 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/ccd-example-code.md:131-160] |
| 静态核对不带合成后参数 | 带 `StaticCheck` 标志的第 3 版核对恰好一个平面，不含合成后参数 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/supporting-caso.md:83-88] |
| 多平面的 DDI 清单 | 多平面支持页的 DDI 表列出能力查询与核对，不列 `DXGKDDI_GETPOSTCOMPOSITIONCAPS` | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-support.md:75-80] |

- `DXGKDDI_GETPOSTCOMPOSITIONCAPS` 与 `VirtualModeSupport` 的 DDI 参考页：未确认。本机的 `windows-driver-docs` 不含 DDI 参考页；搜索词为 `PostComposition`、`post composition`、`VirtualModeSupport`、`virtual mode`。

## 系统行为

完整的反汇编事实（函数与条件）在 [dxgkrnl 的虚拟模式与合成后参数](../../../external/dxgkrnl/virtual-mode.md)。本模块用到的结论：

| 结论 | 依据（dxgkrnl 的函数） |
|---|---|
| 驱动声明 `VirtualModeSupport` 后，内核置"DWM 复制可用"与"虚拟拓扑可用"两项；注册表 `GraphicsDrivers\ForceEnableDWMClone` 可以覆盖 | `ADAPTER_DISPLAY::Initialize` |
| 声明 `VirtualModeSupport` 要求每个视频输出子设备的 `ChildUid` 高 8 位为 0，否则适配器初始化失败，返回 `0xC0000059`。本驱动的 `ChildUid` 是 0 与 1，满足 | `DxgkDWCloneCheckTargetID`、`DpiFdoEnumChildDevices`、`DpiGetAdapterInfo`、`ADAPTER_DISPLAY::Initialize` |
| 这一位经查询类型 22、32 交给用户态 | `DXGADAPTER::QueryWDDM1_3Caps`、`QueryDriverCapsExt` |
| DWM 复制可用时，缺省缩放直接取 `ASPECTRATIOCENTEREDMAX`，不再执行按驱动模型改缩放的策略，每条路径带"支持虚拟模式"标志，复制可改用 DWM 复制 | `DxgkGetAdapterDefaultScaling`、`EnforceDriverModelScalingPolicy`、`DxgkQueryMonitorTypeLockHeld`、`BTL_TOPOLOGY_CONSTRUCTOR::_ConstructClone` |
| 虚拟模式是"会话视图的模式与源模式不同" | `ADAPTER_DISPLAY::IsInVirtualMode`、`ADAPTER_DISPLAY::IsIdenticalMode` |
| 呈现里的合成后参数：翻转位必须为 0，旋转必须是恒等，目标矩形在源模式之内；源矩形称为"虚拟模式矩形"，各平面的裁剪矩形必须在它之内 | `DXGCONTEXT::PresentMultiPlaneOverlay3` |
| 呈现里源矩形不等于整幅模式时，内核记下"合成后缩放生效"与源宽高，并重画光标 | `UpdatePostComposition`、`DxgkRedrawCursorForPostCompositon` |
| 核对里的合成后参数原样交给驱动，可以带翻转与旋转；项数不超过 16 | `DxgkCheckMultiPlaneOverlaySupport3`、`CallCheckMultiPlaneOverlaySupport3DDI` |
| 内核自己为独立翻页生成合成后参数的前提：多平面拉伸不可用，且驱动的合成后放大倍率大于 1.0 | `ADAPTER_DISPLAY::DetermineScalingCapabilities`、`PrepareIndependentFlipToken` |
| 合成后缩放生效时，内核按源矩形的坐标给光标形状与位置，不替驱动缩放 `[推断]` | `SetPointerShapeForDisplaySource`、`SetPointerPositionForDisplaySource` |

## VOP2 视频端口的后处理缩放

| 事实 | 依据 |
|---|---|
| 后处理的输出宽高 = 有效区宽高 × （左右边距之和）÷ 200，边距是百分数，100 表示不留边；输出宽度向下取偶 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11174-11175、:11190] |
| 输出区的起点 = 有效区起点 + 有效区宽高 ×（100 − 左边距或上边距）÷ 200，写 `POST_DSP_HACT_INFO`、`POST_DSP_VACT_INFO` | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11191-11200] |
| 缩放因子由有效区宽高与输出宽高计算，写 `POST_SCL_FACTOR_YRGB`；`POST_SCL_CTRL` 只有横向缩小（bit0）与竖向缩小（bit1）两个使能位 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11201-11209] |
| 输入是整个混合器的输出（有效区宽高），没有输入矩形的寄存器：后处理只能把整幅画面缩小到有效区内的一块，不能取其中一块，也不能放大 | 同上 `[推断]` |
| 1:1 的写法：两个区间字等于时序有效区，`POST_SCL_FACTOR_YRGB` 写 `0x10001000`，`POST_SCL_CTRL` 写 0 | [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md) 的"视频端口时序与 DSP_CTRL"一节 |
| 厂商内核的 RK3588 四个视频端口的寄存器表不含 `hpost_st_end`、`vpost_st_end`、`post_scl_factor`、`post_scl_ctrl` 四项（仅有隔行的 `vpost_st_end_f1`）；RK3568 VP0 的表含这四项 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2708-2814、:2815-2908、:2909-2973、:2974-3033][参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1797-1801] |
| 掩码为 0 的寄存器项写入时直接返回，因此厂商内核在 RK3588 上不写后处理缩放 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:108-109、:1331] |
| 主线内核对所有视频端口按边距 100 写 1:1 的后处理，不提供边距属性 | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1700-1730] |
| RK3588 的后处理缩放是否生效：未确认。本项目与 EDK2 都按 1:1 写这四个寄存器，没有写过缩小的取值 | — |
| 视频端口另有整幅水平镜像位 `DSP_CTRL` bit13（`dsp_x_mir_en`），厂商内核仅按设备树属性 `xmirror-enable` 静态打开；没有整幅垂直镜像与旋转 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2826、:2920][参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12701-12702、:19884] |
| RK3588 的 VP1、VP2 输出上限 4096×2304，VP0 为 7680×4320 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3046、:3061、:3077] |

## VOP2 窗口的缩放、镜像与旋转

| 项 | Cluster 窗口（win0） | Esmart 窗口 | 依据 |
|---|---|---|---|
| 放大上限 | 4 倍 | 8 倍 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6059-6060、:6300-6301][参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1135-1136、:1211-1212] |
| 缩小上限 | 4 倍 | 8 倍 | 同上 |
| 原子检查的总范围 | 1/8～8 | 1/8～8 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7654-7655][参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1080-1081] |
| 滤波 | 横向放大双三次，竖向放大双线性，缩小双线性 | 同左 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050、:6284-6287] |
| 竖向 2 倍、4 倍及以上的缩小 | 先隔 1 行或隔 3 行取，再按剩余倍率缩放 | 同左 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3655-3661][参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:566-572] |
| 缩小时的宽度 | 没有奇偶要求 | 源宽不能是奇数；横向缩小时目标宽补成偶数 | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1143-1151、:590-598] |
| 源与目标的最小尺寸 | 4×4 | 4×4 | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1118-1122] |
| 输入上限 | 4096×4320 | 4096×4320 | [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2566] |
| AFBC 平面能否缩放 | 能：缩放在 AFBC 设置之后对所有窗口一样写 | 没有 AFBC | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8558-8616、:8736] |
| AFBC 平面能否裁源矩形 | 能：`pic_offset` 写源矩形的起点，超块数按裁剪后的宽度与起点算 | — | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8568-8569、:8603-8606] |
| 镜像与旋转 | 90°/270° 与水平、垂直镜像，仅 AFBC 平面；线性平面不能水平镜像与旋转 | 仅垂直镜像 | [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6045-6046、:6283][参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7812-7818] |
| AFBC 水平镜像与旋转的行距 | 行距须按 64 像素对齐 | — | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1160-1167] |

- 本驱动当前的核对口径：放大按 Cluster 4 倍、Esmart 8 倍判，缩小报 1.0、一律拒；AFBC 平面只在 Cluster 窗口上扫，源矩形可以裁到分配之内（见[能力与配置核对](../caps-check/design.md)与[Cluster 窗口与 AFBC](../cluster-afbc/design.md)）。
- 缩放因子的算式与寄存器位见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)的"位置、尺寸与缩放"一节。

## 读带宽

- 厂商内核按每行读带宽估算系统带宽：源宽 × 每像素字节 × （源宽 ÷ 目标宽）×（源高 ÷ 目标高）；线性平面竖向隔 1 行、隔 3 行取时再除以 2、4
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:10617-10645]。
- 因此放大降低每行读带宽，缩小提高读带宽。这个估算用于调节系统带宽，不是拒绝条件 `[推断]`。
