# 屏幕旋转的设计

- 文档号：`DSP-TOP-ROT`。

本文件写旋转在四个环节上的处理：报告支持、枚举模式、提交、Present；并说明为什么扫描不旋转，以及路径字段的接受口径。

## 概述

旋转由 dwm 合成时完成：dwm 按目标方向把桌面画进主表面，驱动把这块表面当普通主表面扫描出去。驱动侧只做四件事：报告四种角度与 `Offset0`，枚举时让源模式与目标模式同尺寸，提交时核对尺寸，Present 带 `Rotate` 位时拒绝。扫描地址、VOP2 寄存器与翻页路径都不动。

## 四个环节

| 环节 | 做什么 |
|---|---|
| 报告支持 | 路径变换支持报告 Identity 与 Rotate90/180/270，`Offset0` = 1，`Offset90/180/270` = 0 |
| 枚举 | 源模式（主表面）的宽高与目标模式相同，不随角度对换；桌面尺寸（系统按内容旋转对换）只写进日志 |
| 提交 | 按每条路径的旋转把源宽高与那条路径的目标有效区核对，四种角度都要求相等；对不上就拒 |
| 呈现 | Present 带 `Rotate` 位时返回 `STATUS_NOT_SUPPORTED` 并计 `RotateReject` |

## 为什么扫描不旋转

VOP2 的扫描只看提交的扫描地址与提交模式的行距几何，没有旋转这一步。旋转由 dwm 完成：它按目标方向把桌面画进主表面，驱动把这块表面当普通主表面扫描出去。因此：

- 翻页的桌面写点（`RkgDispIssueDeskTable`、`RkgDispIssueBaseLayout` 与慢路径的 `RkgDispSwitchDesk`）的输入不因旋转改变。
- 第一个口的寄存器（ESMART2 的 MST、VP2 时序）保持原样，画面方向由主表面的内容决定。
- `Src[].Mode.Rotation` 只用于日志与诊断，扫描路径不读它。

`Offset0` = 1 是这条结论的前提：这个位表示这条路径不加旋转偏移，系统在主路径上按它把内容提前转好 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]。没有它，系统会要求驱动在扫描或位块拷贝里自己转。

## 三个尺寸

转 90°/270° 时同时有三个宽高，只有一个跟驱动有关：

| 名称 | 1080p 面板转 90° 时 | 谁定 |
|---|---|---|
| 目标有效区 | 1920x1080 | 目标模式（面板时序） |
| 源模式 `PrimSurfSize`（主表面） | 1920x1080 | 驱动报告，系统核 |
| 桌面 | 1080x1920 | 系统按内容旋转对换 |

系统用不旋转的宽高建共享主表面，桌面尺寸才是对换后的值。因此源模式必须等于目标有效区，四个角度都一样；只有 pin 到 `Offset90`/`Offset270` 的路径才要求对换。完整规则见 [dxgkrnl 的旋转模式设置](../../../external/dxgkrnl/rotation.md)。

## 纯函数

五个纯函数是唯一的换算处：

| 函数 | 输入 | 输出 |
|---|---|---|
| `RkgDispCalcPathRotation` | 路径的 `ContentTransformation.Rotation` 原值 | 1 = 支持，`*Degrees` = 0/90/180/270 |
| `RkgDispCalcRotationPinned` | 同上 | 1 = 已 pin 成 0/90/180/270 之一 |
| `RkgDispCalcRotateSize` | 宽、高、角度 | 1 = 支持，`*OutWidth` 与 `*OutHeight` 对换后的值（桌面尺寸，不用于主表面） |
| `RkgDispCalcRotationCheck` | 旋转值、源宽高、目标有效区 | `RKG_DISP_ROT_*`：0 = 合格 |
| `RkgDispCalcPathFieldCheck` | Gamma、缩放、旋转、颜色基准 | `RKG_DISP_PATH_FIELD_*`：0 = 合格 |

接受的角度只有 0/90/180/270。`D3DKMDT_VPPR_UNINITIALIZED`（0）、`D3DKMDT_VPPR_UNPINNED`（254）、`D3DKMDT_VPPR_NOTSPECIFIED`（255）三个都表示未定，按 0 度算，不当成拒绝的理由。5 到 16 是 Windows 8.1 Update 的 12 个偏移组合，本驱动只报告 `Offset0`，这些值不会出现，出现就拒 [SDK: d3dkmdt.h:906-966]。

## 路径字段的接受口径

三个 VidPn DDI（`IsSupportedVidPn`、`CommitVidPn`、`UpdateActiveVidPnPresentPath`）共用一处判断，规则在纯函数 `RkgDispCalcPathFieldCheck`，DDI 只把拒因换成返回码并写日志。

| 字段 | 接受 | 拒绝 |
|---|---|---|
| `ContentTransformation.Rotation` | 0、1、2、3、4、254、255 | 5 到 16 的偏移组合，其它取值 |
| `ContentTransformation.Scaling` | 0、1（Identity）、2（Centered）、3（Stretched）、4（AspectRatioCenteredMax）、254、255 | 5（Custom）、253、其它取值 |
| `GammaRamp.Type` | 0（未初始化）、1（Default）、2（`RGB256x3x16`）、3（`DXGI_1`） | 4 起（矩阵类型与不认识的取值） |
| `VidPnTargetColorBasis` | 0（未初始化）、3（ScRGB） | 1、2、4、5 |

Gamma 的 2、3 由 `SetTargetGamma` 在提交成功后装表（`RkgDispTargetGamma`）。

判断的理由是“未定”与“明确不支持”的区别：

- 系统在 pin 之前提出的 VidPn 里，旋转与缩放是 254 或 255，`GammaRamp.Type` 可能是 0。这些字段未定，驱动此刻拒掉就等于拒绝整条路径，系统随后不会再来 pin 角度。开发板实测：新路径上开机时 13 次 `is supported` 全被这一条判成不支持。
- 偏移组合与 Custom（5）、253 是明确的取值：驱动没报告过对应的能力位，系统也不会 pin 它们，出现就是不该出现，按不支持拒。缩放 1～4 当前已接受；是否可行由提交与拓扑校验按缩放计划判，字段校验只认取值。

同一个原因只写第一次日志，之后只计数，次数挂在 `is supported` 的结束行上。

`EnumVidPnCofuncModality` 不做这项判断：它只重建模式集与路径变换支持，没有拒绝路径的出口。

## 枚举时的源模式

`RkgDispAddSourceModes` 按目标模式表建源模式：`PrimSurfSize`、`VisibleRegionSize`、`Stride` 都取目标模式的值，四种角度都一样。这样报告的依据是系统用不旋转的宽高建共享主表面，源模式对不上就会在 VidPn 校验里被摘掉。

日志里另写桌面尺寸：目标有效区按角度对换，即用户看到的分辨率。转 90° 时源模式 1920x1080、桌面 1080x1920，一行里两个都写，上板可分清系统要的是哪一个。

路径旋转还是 `UNPINNED` 时按 0 度报告。系统随后 pin 角度会再调一次 `EnumVidPnCofuncModality`，那一次的日志里带 pin 后的角度。

## 提交时的核对

Commit 分两段：

1. 逐条路径取 `ContentTransformation.Rotation`，校验通过后连同目标有效区（pinned 目标模式的 `ActiveSize`）按路径记下来；目标模式没 pin 时宽高记 0。
2. 取到 pinned 源模式后，按每条路径的旋转把源宽高与那条路径的目标有效区比较（四种角度都要求相等）；任何一条不符就返回 `STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE_MODE`，现有记账一份都不改。

目标模式没 pin 的路径跳过核对：没有有效区可比。旋转未 pin（未初始化、没 pin、未指定）的路径也跳过：没有角度可依，系统未定方向。

复制模式下两条路径各有自己的角度。驱动按每条路径分别核对，任一不符就拒：同一块主表面不能同时满足两个方向不同的旋转。

### 复制时两条路径角度不同：与参考不符

- 参考的做法：复制时内容按主目标的方向合成，次目标的方向不同时由驱动把次目标转过来 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]`。
- 本驱动的现状：不提供次目标旋转。协同模式枚举只给另一条路径报同一个角度（`RkgDispCalcCloneRotSupport`），`RkgDispIsSupportedVidPn` 拒绝两条路径角度不同的复制拓扑。这是功能缺口，不是设计选择。
- 补齐的途径（未实现）：RK3588 的 Cluster 窗口只在 AFBC 格式下支持 90° 与 270° 旋转，线性格式与 Esmart 窗口不支持 `[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6037-6046 的 Cluster0-win0 supported_rotations；ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7813-7819]`。次目标旋转要么让次目标经 Cluster 扫描 AFBC 主表面，要么由 GPU 按次目标的方向旋转拷贝一份；两条都要另行设计与实现。

## DescribeAllocation 的旋转

`RkgDispDescribeRotation` 返回 -1（`0xFFFFFFFF`），表示不报告旋转。理由有两条：

- 主表面在内存里从不旋转，旋转是路径的属性；分配本身没有角度可报告。
- 驱动在描述分配这一刻只有分配句柄，没有 VidPn，无法获得这次请求的角度。返回一个猜的角度会与显示模式记的旋转不等，系统记 triage `0x1BD6`、返回 `0xC01E0005`，这次模式设置失败。

系统对 -1 的处理是跳过这项比较。宽的核对仍在：`DescribeAllocation` 返回的宽高要与显示模式一致，那是分配的真实值。

## 并发与 IRQL

| 项 | 规则 |
|---|---|
| IRQL | 四个 VidPn DDI 与 Present 都在 PASSIVE；纯函数不访问内存、不拿锁 |
| 锁 | 本模块不拿 `Disp->Lock`；Commit 的写入仍由 `RkgDispCommitVidPn` 在 Apply 段持锁完成 |
| 计数 | `RotateReject` 用 `InterlockedIncrement`，Present 在 PASSIVE，读侧也在 PASSIVE |
| 拒因计数 | 日志用的两个计数器用 `InterlockedIncrement`，读侧用 `InterlockedCompareExchange` 取快照 |
| 寄存器 | 一处都不写：`UpdateActiveVidPnPresentPath` 与 Commit 都只记账 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 报告 Identity 与 Rotate90/180/270，`Offset0` = 1 | 系统据此把内容提前转好，驱动只扫描一块表面；`Offset0` 是主路径的要求 | 只报告 `Offset0`、不报告角度：系统会认为这条路径不能竖屏 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver] |
| 扫描不旋转 | VOP2 的扫描没有旋转；自己转要动第一个口的寄存器和每帧的翻转路径，风险远大于收益 | 在翻页路径里转，或写 VOP2 的旋转位 | [推断] |
| 源模式宽高恒等于目标有效区，不对换 | 系统用不旋转的宽高建共享主表面，桌面才是对换后的尺寸（反汇编 `DMMVIDPNPRESENTPATH::DoSourceTargetResolutionsMatch`）；对换过的源模式会让系统在 VidPn 校验里摘掉这条路径 | 按角度对换源模式：开发板上转 90°/270° 时 GPU 显示器从桌面消失 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]；[推断] |
| `DescribeAllocation` 的 `Rotation` 返回 -1 | 驱动那一刻没有 VidPn，报告不准就会让这次模式设置失败（反汇编 `DXGDEVICE::SetDisplayMode`）；主表面本来也不旋转 | 按最近一次提交的角度返回：转 90°/270° 的第一次尝试必然不等，主表面被丢一次 | [推断] |
| Commit 核对尺寸，不符就拒 | 记账的模式与目标对不上时，扫描出来是错的画面；拒比默默记账好。带缩放的路径按目标矩形核对，只有 Identity 要求源与目标尺寸相等 | 只记日志、仍然记账；所有路径都要求尺寸相等 | `driver/dispout_vidpn.c` 的 `RkgDispCommitPlanSource`、`driver/dispout_calc.c` 的 `RkgDispCalcPathScale` |
| Present 带 `Rotate` 返回 `NOT_SUPPORTED` | 驱动不做位块旋转；这个位只在自己转的驱动上出现。返回非 0 时系统只记一条 triage，然后按成功继续 | 忽略这个位、返回成功：画面会是错的 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub`；[dxgkrnl 的翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md#三类%20triage%20的出处) |
| 旋转、缩放的“未定”值仍然接受 | 0、254、255 表示系统未 pin；拒掉等于拒掉整条路径，系统随后不会再来 pin 角度 | 只认 Identity 与四种角度：开发板上 13 次 `is supported` 全被判成不支持 | `driver/dispout_calc.c` 的 `RkgDispCalcPathFieldCheck` |
| 偏移组合与 Custom（5）、253 按不支持拒 | 驱动没报告过这些能力位，系统不会 pin 它们；出现就是明确写了驱动不支持的值。缩放 1～4 的可行性另由缩放计划判 | 一律放过：记下的角度与目标有效区会对不上 | `driver/dispout_calc.c` 的 `RkgDispCalcPathFieldCheck` |
| 拒因只写第一次，之后只计数 | 启动路径上同一张 VidPn 会被问十几次，逐条写会刷屏，计数放在结束行上仍可判断 | 每次都写：13 行同样的日志 | `driver/dispout_vidpn.c` 的 `RkgDispLogReject`、`RkgDispRejectTotals` |

## 开发板实测

开发板实测：新路径上四种角度都提交成功（`rot 1` 到 `rot 4`），桌面转成竖屏或倒置，采集卡画面方向正确、不错位。

- 转 90°/270° 时 CDD 主表面按 1920×1080、行距 7680 扫描，画面正确。反汇编里那两条行距分支哪条生效仍没查，但结果与取宽的 4 倍一致。
- 系统接受“未定”值之后会随即 pin 角度：`enum` 行从 `rot 254` 变成 `rot 2`。
- 改了源模式尺寸与 `DescribeAllocation` 的旋转之后，0° 与 180° 不变。
