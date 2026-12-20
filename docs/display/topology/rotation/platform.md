# 屏幕旋转的平台规则

- 文档号：`DSP-TOP-ROT`。

本文件写本模块依赖的系统行为结论。dxgkrnl 的完整规则见 [dxgkrnl 的旋转模式设置](../../../external/dxgkrnl/rotation.md)。

## 谁转

Windows 8 起桌面的合成在 dwm 里做，旋转也在那里完成。驱动只报告能力，不在扫描或位块拷贝里转。

| 报告的位 | 谁转 |
|---|---|
| `Rotate90/180/270` 与 `Offset0` = 1 | 系统（dwm）转好再交给扫描 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver] |
| 只报告 `Rotate90/180/270`、偏移位全 0 | 驱动在每次呈现时自己转 |
| 带 `Offset90`/`Offset270`（旋转值 5 到 16） | 硬件或驱动在扫描时转 |

`Offset0` 的定义是“这条路径不加旋转偏移”，Windows 8.1 Update 起才有。主路径必须把它置 1，dwm 按它提前把内容转好 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_d3dkmdt_vidpn_present_path_rotation_support]。

## 三个尺寸

| 名称 | 1080p 面板转 90° 时 | 说明 |
|---|---|---|
| 目标有效区 | 1920x1080 | 面板的物理时序，不变 |
| 源模式 `PrimSurfSize`（主表面） | 1920x1080 | 不随旋转对换；系统用不旋转的宽高建共享主表面 |
| 桌面（`dmPelsWidth`/`dmPelsHeight`） | 1080x1920 | 系统按路径的内容旋转对换 |

只报告 `Offset0` 时源模式要与目标有效区相等，四种角度都一样；只有 pin 到 `Offset90`/`Offset270` 才要求对换。

## 路径旋转值

`D3DKMDT_VIDPN_PRESENT_PATH_TRANSFORMATION.Rotation` 的取值 [SDK: d3dkmdt.h:906-966]：

| 值 | 名称 | 含义 |
|---|---|---|
| 0 | `D3DKMDT_VPPR_UNINITIALIZED` | 没有值 |
| 1 | `D3DKMDT_VPPR_IDENTITY` | 不转 |
| 2 | `D3DKMDT_VPPR_ROTATE90` | 逆时针 90° |
| 3 | `D3DKMDT_VPPR_ROTATE180` | 逆时针 180° |
| 4 | `D3DKMDT_VPPR_ROTATE270` | 逆时针 270° |
| 5 到 16 | `D3DKMDT_VPPR_*_OFFSET*` | 8.1 Update 的偏移组合 |
| 254 | `D3DKMDT_VPPR_UNPINNED` | 没有 pin 角度 |
| 255 | `D3DKMDT_VPPR_NOTSPECIFIED` | 连 Identity 都没指定 |

- 角度都按逆时针算，与 GDI 的定义一致。
- 5 到 16 只在驱动报告了对应的 `Offset*` 时才会被 pin。
- 0、254、255 三者都是“未定”：驱动在 pin 之前会收到它们，判断上按 0 度处理。

## Present 的 Rotate 位

`DXGK_PRESENTFLAGS.Rotate` 是第 8 位（`0x80`）[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_presentflags]。

- 语义是这次呈现的位块拷贝要把内容转到屏幕的当前方向。只有置了这个位，驱动才该转。
- 上报过 `Rotate90/180/270` 的驱动必须能在呈现里做旋转位块拷贝。这句话说的是驱动自己转的那条路；本驱动只把它当能力声明，实际不做旋转位块拷贝，因此收到这个位时返回 `STATUS_NOT_SUPPORTED`。
- `DxgkDdiPresent` 的返回码里没有 `STATUS_NOT_SUPPORTED`。系统对 DDI 返回非 0 的处理是记一条“非法 NTSTATUS”triage，然后按成功继续，不改这次调用的结果。见 [dxgkrnl 的翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md#三类%20triage%20的出处)。

## 模式设置的三项检查

系统在换主表面之前，用 `DxgkDdiDescribeAllocation` 返回的值核三件事：

| 项 | 条件 | 系统的行为 |
|---|---|---|
| 宽高 | 返回的宽高与这条显示模式信息里的宽高不等 | triage `0x1BCC`、返回 `0xC01E0005`，不换主表面 |
| 旋转 | 返回的 `Rotation` 与显示模式信息里的旋转不等，且不是 -1 | triage `0x1BD6`、返回 `0xC01E0005` |
| 刷新率 | 返回的分母为 0 | triage `0x1BF7`、返回 `0xC000000D` |

返回 `Rotation = -1` 时第二项整体跳过。驱动在这一刻手里只有分配句柄，没有 VidPn，因此无法获得这次请求的角度。

## 校验不过时系统摘掉路径

系统在调 `DxgkDdiCommitVidPn` 之前先自己校验 VidPn。校验不过时它回滚这条源：去掉全部路径、把源设成不可见、提交一个 0 条路径的 VidPn，之后不再调驱动的提交与建面 [推断]（依据是反汇编 `VIDPN_MGR::CommitVidPnOnAdapter` 与 `DMMVIDPNPRESENTPATH::DoSourceTargetResolutionsMatch`）。

开发板实测：`ChangeDisplaySettingsEx` 返回 `DISP_CHANGE_SUCCESSFUL`，随后 GPU 显示器从桌面消失，日志里 `visibility: source 0 -> visible 0`、`commit: 0 path(s)`，没有带 `rot 2` 或 `rot 4` 的提交，整次开机没有竖排的分配。
