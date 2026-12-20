# 旋转的模式设置

- 文档号：`EXT-DXG-ROT`。

本文件写 Windows 设置屏幕旋转时对三个尺寸的要求、VidPn 校验怎么做、模式设置失败时系统做什么。每条写条件、系统的行为、对驱动的要求和依据。本文件的事实除标注外来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。本驱动的取值见[屏幕旋转的平台规则](../../display/topology/rotation/platform.md)。

## 三个尺寸

显示旋转 90° 时同时存在三个宽高，互相不等：

| 名称 | 1080p 面板转 90° 时的值 | 谁定 | 依据 |
|---|---|---|---|
| 目标有效区（`VideoSignalInfo.ActiveSize`） | 1920x1080 | 目标模式，等于面板的物理时序 | `[SDK: d3dkmdt.h 的 D3DKMDT_VIDEO_SIGNAL_INFO]` |
| 源模式 `PrimSurfSize`（主表面） | 1920x1080，不对换 | 驱动在源模式集里报告，系统校验 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]` |
| 桌面（`DEVMODEW.dmPelsWidth`/`dmPelsHeight`） | 1080x1920 | 系统按路径的内容旋转计算 | `—` |

- 共享主表面的尺寸不随旋转对换："The Microsoft DirectX graphics kernel subsystem uses non-rotated surface dimensions to create the shared primary surface" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]`。
- 桌面尺寸对换：dxgkrnl 的 `VIDPN_MGR::PopulatePublicGdiDisplayModeInfo` 取路径的内容旋转，内容旋转为 90（2）与 270（4）时把宽高对换后写进 `dmPelsWidth`/`dmPelsHeight`，0 与 180 原样写。
- 因此桌面 1080x1920 对应主表面 1920x1080。主表面报告成 1080x1920 时，系统计算出的桌面是 1920x1080，与用户要求的 1080x1920 对不上。

## VidPn 校验里的尺寸核对

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 路径带偏移旋转（`Offset90`/`Offset270`，旋转值 5～16） | `DMMVIDPNPRESENTPATH::DoSourceTargetResolutionsMatch` 把源模式 `PrimSurfSize` 与目标 `ActiveSize` **对换**后比较，不等返回 0 | 只报告这些偏移位时才需要对换 | `—` |
| 其余旋转（四种角度，`Offset0` = 1） | 同一函数在两边**相等**时才返回 1 | 源模式恒等于目标有效区 | `—` |

- 偏移档由旋转值计算：`offset = ((rotation - 1) / 4) + 1`，`content = (content + offset) % 4` `[SDK: d3dkmdt.h:976、:1000]`。旋转值 1～4 的偏移档是 `Offset0`。
- 四个角度值与偏移位的配合：`IsContentRotationTransformationSupported` 测内容位、`IsOffsetRotationTransformationSupported` 测偏移位，两者都过才能 pin（`DMMVIDPNPRESENTPATH::PinContentRotation`）。
- 只报告 `Identity` + `Rotate90/180/270` + `Offset0` 的驱动：四种角度都落在"相等"这一侧，系统认为内容已由桌面合成（DWM）转好，驱动不在 `Present` 里转 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]`。

## 主表面怎么建

| 项 | 内容 |
|---|---|
| 条件 | 提交 VidPn 之后要建 CDD 的共享主表面 |
| 系统的行为 | dxgkrnl 的 `ADAPTER_DISPLAY::CreateCddAllocations` 用显示模式信息里的宽高（= 源模式 `PrimSurfSize`）与格式 0x15 填标准分配参数，再调驱动的 `DescribeAllocation` 核对这三个值，之后建分配。模式信息由 `DMMVIDPNPRESENTPATH::GetDisplayModeFromPath` 从路径取 |
| 对驱动的要求 | `DescribeAllocation` 返回的宽高、格式要与分配的实际情况一致；系统用这组值建面，不用驱动自报值 |
| 依据 | `—` |

- 建面在 VidPn 提交内部与 `DXGDEVICE::SetDisplayMode` 开头都会走到 `DescribeAllocation`，那两次手里都没有 VidPn 句柄。
- 未确认：旋转 90/270 时 CDD 主表面的行距。`CreateCddAllocations` 里有两个分支，一个取宽的 4 倍（1080p 时 7680），另一个取高的 4 倍（4320）；判据是适配器标志字的位 4 与"DWM 复制可用"标志（见[虚拟模式能力的使用者](virtual-mode.md#虚拟模式能力的使用者)），哪一条用于本适配器没有查到。本驱动在板上转 90°/270° 时画面不错位，与取宽的 4 倍一致（开发板实测）。

## DescribeAllocation 的 Rotation

| 项 | 内容 |
|---|---|
| 条件 | `DXGDEVICE::SetDisplayMode` 描述主表面之后 |
| 系统的行为 | 把 `DXGKARG_DESCRIBEALLOCATION.Rotation` 与该显示模式信息里记的旋转逐值比较：不等记 triage `0x1BD6`、返回 `STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE`（`0xC01E0005`），在换主表面之前退出；返回 `0xFFFFFFFF`（-1）时整段比较跳过。模式信息里的旋转来自 `GetDisplayModeFromPath` 写入的内容旋转（1～4）。同一次调用的宽高也核：宽高不等记 triage `0x1BCC`、回同一个码 |
| 对驱动的要求 | 报告这个角度就要与这次显示模式的旋转相同，否则这次模式设置失败；不报（-1）时系统不核 |
| 依据 | `—` |

- 该字段在微软文档里是 reserved `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_describeallocation]`；-1 是 dxgkrnl 填的初值，表示驱动不报告。

## 提交还是摘掉

系统在调 `DxgkDdiCommitVidPn` 之前先自己校验 VidPn（含上面那条尺寸核对）。校验不过时：

1. `VIDPN_MGR::CommitVidPnOnAdapter` 回滚：`RemoveAllPathsFromSource` 去掉这条源的路径。
2. 随后对这条源调 `DxgkDdiSetVidPnSourceVisibility`（`Visible = FALSE`），再 `DxgkDdiCommitVidPn` 提交一个 0 条路径的 VidPn。
3. 驱动再没被调用：没有 `DxgkDdiCommitVidPn` 的正常提交、没有建主表面、没有换扫描地址。显示器从桌面上消失。

`[推断]`

- 板上对上这段的证据：6 轮 `is supported` 全返回 `supported 1`、`enum cofunc` 全成功，7 ms 后出现 `visibility: source 0 -> visible 0` 与 `commit: 0 path(s)`，之后整次开机没有一块 1080x1920 的分配，驱动日志里再没有其它调用（开发板实测）。
- `DXGDEVICE::SetDisplayMode` 自己失败（旋转或宽高不等）时只记 triage、缓存这次失败请求，**不**关可见性、不丢主表面；关可见性与丢主表面发生在 VidPn 侧。

## 开发板上的表现

| 现象 | 含义 | 证据 |
|---|---|---|
| `DISP_CHANGE_SUCCESSFUL` 之后 GPU 显示器从桌面消失，只剩 Microsoft Basic Display | 模式设置请求进了系统，VidPn 校验没过，路径被摘掉 | 开发板实测 |
| 日志里 `commit: 0 path(s)`、没有包含 `rot 2`/`rot 4` 的 `commit` | 同上；本驱动的 `CommitVidPn` 只被调到"清空拓扑"那一次 | 开发板实测 |
| 整次开机没有 1080x1920 的分配，`CddStandardAllocation` 只有 993x519、1920x48、1920x1080 等 | 系统在建模主表面之前就放弃了这条路径 | 开发板实测 |
| 转 180° 正常，转 90°/270° 失败 | 180° 的源模式与目标同尺寸，核对通过；90°/270° 的源模式被对换成竖排，核对不过 | 开发板实测 |
| 源模式改成与目标同尺寸、`DescribeAllocation` 返回 -1 之后：转 90°/270° 提交 `rot 2`/`rot 4`，源模式仍是 1920x1080，桌面是 1080x1920，画面方向正确 | 上面三个尺寸与 VidPn 核对的规则成立 | 开发板实测 |
