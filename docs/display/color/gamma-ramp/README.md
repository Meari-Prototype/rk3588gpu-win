---
id: DSP-CLR-RAMP
title: Gamma 斜坡接口
paths:
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - tools/gen-disp-calc-decls.py
  - driver/dispout_color.c
  - driver/qai.c
  - driver/dispout_vidpn.c
  - driver/ddi.c
  - test/hosttest_disp.c
---
# Gamma 斜坡接口

系统和应用经 DXGI 的 Gamma 接口改显示器的曲线。D3D 用户态驱动向系统报告它接受哪种曲线，系统再按这份能力换算。本模块写用户态报告的能力、内核侧的斜坡换算与 `SetTargetGamma` 的按目标处置。查找表、装表层与重装时机归 [Gamma 查找表](../gamma-lut/README.md)（`DSP-CLR-LUT`）。按三套机制分成三个微模块。

## 职责

- 报告 D3D 用户态驱动的 DXGI Gamma 能力：`DXGI_1` 斜坡、1025 个控制点、范围 0.0～1.0。
- 把系统的两种斜坡表 `RGB256x3x16` 与 `DXGI_1` 换算成 1024 项 10 位查找表。
- 判断换算结果是不是恒等表；恒等表不改变像素，查找表可以关掉。
- 应答 `DxgkDdiSetTargetGamma`：按目标与端口状态决定立刻装表、只存不装还是关表。
- 报告驱动的 Gamma 能力位，并在 VidPn 路径提交成功后按路径的斜坡类型装表。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 斜坡换算 | `DSP-CLR-RAMP-CONV` | 判类型与 `DataSize`，把两种斜坡换算成 1024 项，判恒等，做有限范围压缩 | `driver/dispout_calc.c` 的 `RkgDispCalcGammaRampCheck`、`RkgDispRampRgb256Entry`、`RkgDispRampFloatToQ16`、`RkgDispRampFromRgb256`、`RkgDispRampFromDxgi1`、`RkgDispCalcGammaRampToLut`、`RkgDispCalcGammaRampIsIdentity`、`RkgDispCalcGammaRampCompress10`、`RkgDispCalcGammaRampCompress` |
| 按目标处置 | `DSP-CLR-RAMP-TGT` | 按目标、复制模式、连接状态、待机与端口可用性决定装表、只存或关表，并执行与记日志 | `driver/dispout_calc.c` 的 `RkgDispCalcTgtGammaPlan`；`driver/dispout_color.c` 的 `RkgDispTargetGamma`、`RkgDispSetTargetGamma`、`RkgDispColorTargetRamp`、`RkgDispColorApply` |
| 能力与 VidPn 路径 | `DSP-CLR-RAMP-CAPS` | 报告 DXGI 控制点能力与驱动 Gamma 能力位；VidPn 路径接受两种斜坡类型（开关 `ColorTransform` 为 1（缺省）时另接受类型 4），提交成功后装表 | `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/GammaCaps.h`、上一级目录的 `DxgiFns.cpp`；`driver/qai.c` 的 Gamma 能力位；`driver/dispout_vidpn.c` 的路径字段核对与提交后装表 |

## 边界

- 装表、关表、等提交、读回核对与重装时机归 [Gamma 查找表](../gamma-lut/README.md)（`DSP-CLR-LUT`）。本模块只把换算结果交给它。
- 有限范围压缩的触发条件与 AVI 的量化范围位归 [量化范围与 AVI 颜色字段](../quant-range/README.md)（`DSP-CLR-QUANT`）。本模块提供压缩函数与“有限范围时缺省斜坡也开表”的处理。
- 路径的其余字段与拓扑校验归 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）与 [模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）。
- 颜色矩阵类型（`MATRIX_3x4` 在开关 `ColorTransform` 为 1（缺省）时接受，`MATRIX_V2` 本批不支持）的换算与装表归 [色彩变换矩阵](../../hdr/color-transform/README.md)（`DSP-HDR-CTM`）；本模块只把类型 4 交给它的按目标入口。
- 显示器能力与 EDID 归 [显示器管理](../../monitors/README.md)（`DSP-MON`）。

## 代码位置

| 位置 | 与 Gamma 斜坡接口有关的部分 |
|---|---|
| `driver/dispout_calc.c` | 斜坡的类型判据、两种表的换算、恒等判定与有限范围压缩；按目标处置 `RkgDispCalcTgtGammaPlan` |
| `driver/dispout_state.h` | 按目标缓存（`RKG_DISP_TGT_GAMMA`，`RKG_DISP` 的 `Color.TgtGamma`）；只经 `driver/dispout.h` 包含；类型码与结果码在 `driver/dispout_calc.h` |
| `driver/dispout_mode_k.h` | `RkgDispTargetGamma`、`RkgDispSetTargetGamma` 的原型；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc_decls.h` | 上述纯函数的原型（由 `tools/gen-disp-calc-decls.py` 按定义生成，经 `driver/dispout_calc.h` 包含） |
| `driver/dispout_color.c` | `SetTargetGamma` 的 DDI 入口与按目标装表 `RkgDispSetTargetGamma` / `RkgDispTargetGamma`；停止设备的颜色计数行 |
| `driver/qai.c` | `DRIVERCAPS` 的 `GammaRampCaps` 两位（显示开、窗口已映射、开关不为 0） |
| `driver/dispout_vidpn.c` | 路径字段核对接受类型 0～3；提交成功后按路径装表 |
| `driver/ddi.c` | 显示 DDI 段第 20 项挂 `DxgkDdiSetTargetGamma`；第 21、22 项是多平面叠加，启动日志写 `27 entries`（`SetTimings` 写 0 时 `24 entries`） |
| `test/hosttest_disp.c` | `DSP-CLR-RAMP` 斜坡换算与 `DSP-CLR-RAMP` 按目标处置 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/GammaCaps.h` | 报告给 DXGI 的点数 1025、范围 0.0～1.0、位置 i/1024，以及填位置表的函数 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/DxgiFns.cpp` | `_GetGammaCaps` 把能力抄进 DXGI 结构 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/GammaCaps_test.cpp` | 纯逻辑头的单测 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[线路格式与 HDR](../../hdr/README.md)（`DSP-HDR`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：换算规则、按目标处置与能力报告的流程、并发规则与设计选择。
- [reference.md](reference.md)：类型判据、日志行、能力位与 VidPn 路径。
- [testing.md](testing.md)：主机单测、用户态单测与验证记录。
