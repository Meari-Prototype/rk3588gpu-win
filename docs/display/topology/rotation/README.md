---
id: DSP-TOP-ROT
title: 屏幕旋转
paths:
  - driver/dispout_vidpn.c
  - driver/alloc.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/ddi_disp.c
  - test/hosttest_disp.c
---
# 屏幕旋转

本模块让显示路径支持 0°、90°、180°、270° 四种旋转。旋转由 dwm 合成时完成，扫描本身不旋转：驱动报告四种角度与 `Offset0`，主表面（源模式）的宽高恒等于目标有效区，翻页与 VOP2 一个寄存器都不动。

## 职责

- 负责：在 VidPn 路径变换支持里报告 Identity 与 Rotate90/180/270，`Offset0` = 1，其余偏移位为 0。
- 负责：接受路径字段的旋转与缩放取值。旋转与缩放的“未定”值（0、254、255）与四种已定角度都接受，只拒偏移组合与明确写了驱动不支持的值；三个 VidPn DDI 共用这一处。
- 负责：枚举 CoFunctional 模式时，源模式的宽高与目标模式相同，行距沿用目标模式的；桌面尺寸（系统按角度对换）写进日志。
- 负责：Commit 时把源宽高与那条路径的目标有效区核对，四种角度都要求相等；不符就拒整个源。旋转未 pin 的路径不核。
- 负责：`DescribeAllocation` 的旋转返回 -1（不报告），系统据此跳过“与显示模式的旋转比较”。
- 负责：Present 带 `DXGK_PRESENTFLAGS.Rotate` 时返回 `STATUS_NOT_SUPPORTED` 并计数，因为驱动不做逐帧旋转。
- 不负责：不改变扫描地址、不写 VOP2 寄存器。写第一个口的两条路径是[翻页](../../scanout/flip/README.md)与[第一个口接管](../../scanout/port0-takeover/README.md)。
- 不负责：不做缩放、不做旋转偏移；`ScalingSupport` 只报告 Identity，四个 `Offset*` 只报告 `Offset0`。
- 不负责：Present 的其它能力；`flags.Blt` 与 `ColorFill` 的位块呈现归[blt 与颜色填充类 Present](../../present/blt-present/README.md)。
- 不负责：建源模式集与目标模式集本身，那是 [VidPn 与模式枚举](../vidpn/README.md) 的框架；本模块只决定源模式报告什么尺寸。
- 不负责：把提交的模式写到硬件，归[模式设置](../mode-set/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 路径字段与旋转校验、`UpdateActiveVidPnPresentPath` | `driver/dispout_vidpn.c` 的 `RkgDispVidpnPathFieldsValid`、`RkgDispUpdateActiveVidPnPresentPath` |
| `IsSupportedVidPn` 的路径字段判定与每路径日志 | `driver/dispout_vidpn.c` 的 `RkgDispIsSupportedVidPn`、`RkgDispPinnedSourceSize` |
| 旋转支持位与每路径枚举日志 | `driver/dispout_vidpn.c` 的 `RkgDispEnumOnePathModality` |
| 源模式的宽高（不随角度对换） | `driver/dispout_vidpn.c` 的 `RkgDispAddSourceModes` |
| `DescribeAllocation` 的旋转 | `driver/dispout_vidpn.c` 的 `RkgDispDescribeRotation`、`driver/alloc.c` 的 `RkgDxgkDescribeAllocation`（经 `RKG_CORE_HOOKS.DispRotation` 调） |
| Commit 的目标有效区与尺寸核对 | `driver/dispout_vidpn.c` 的 `RkgDispCommitTargetActiveSize`、`RkgDispCommitPlanSource` |
| 纯函数 | `driver/dispout_calc.c` 的 `RkgDispCalcPathRotation`、`RkgDispCalcRotationPinned`、`RkgDispCalcRotateSize`、`RkgDispCalcRotationCheck`、`RkgDispCalcPathFieldCheck` |
| 原型与计数 | `driver/dispout_state.h` 的 `RKG_DISP.Present.RotateReject`；`RKG_DISP_PATH_FIELD_*` 在 `driver/dispout_calc.h`，五个原型在生成的 `driver/dispout_calc_decls.h` |
| Present 的 `Rotate` 位处理 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 主机单测 | `test/hosttest_disp.c` 的 `DSP-TOP-ROT rotation`、`DSP-TOP-ROT path fields` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四个环节怎么配合、三个尺寸、为什么扫描不旋转、并发与设计选择。
- [platform.md](platform.md)：系统的旋转规则与依据。
- [reference.md](reference.md)：返回码、日志行、计数、开关、纯函数。
- [testing.md](testing.md)：`DSP-TOP-ROT rotation` 与 `DSP-TOP-ROT path fields` 覆盖、构建与单测命令、上板判据与验证记录。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `DSP-TOP-ROT rotation`、`DSP-TOP-ROT path fields` | 见 [testing.md](testing.md) | `pwsh -NoProfile -File test\run-disp.ps1` |
