---
id: D11-OPT-TUAV
title: 有类型 UAV 读的附加格式
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c
---
# 有类型 UAV 读的附加格式

报告附加格式的有类型可读写资源读：能力类型 129 的 `TYPED_UAV_LOAD_ADDITIONAL_FORMATS` 位，以及逐格式的 `UAV_READS` 位。

## 职责

- 负责：11_x 设备在能力类型 129（`D3D11DDICAPS_SHADER`）的回答里报 `TYPED_UAV_LOAD_ADDITIONAL_FORMATS`（`0x20`）`[SDK: um/d3d10umddi.h:7288]`。运行时的判据见 [WDDM 2.x 接口表 › 设计](../ddi-2-x/design.md)的"运行时判据"表。
- 负责：定有类型读的格式集合：15 个成组格式必须可读，其余可选格式按能当 Mali 存储图像的范围报。逐格式的位由 [格式能力位](../../uav/format-caps/README.md)（`D11-UAV-FMT`）合成，本模块只定集合。
- 负责：翻译有类型读时给 TGSI 内存指令带的格式（`ShaderTGSI_uav.h` 的 `uav_typed_format`）。
- 不负责：能力类型 129 的其余位（计算、模板参考值）与接口表，归 [WDDM 2.x 接口表](../ddi-2-x/README.md)（`D11-OPT-DDI2X`）与[着色器写模板参考值](../stencil-ref/README.md)（`D11-OPT-SREF`）。
- 不负责：探针子测试 `opt_tuav_set`、`opt_tuav_opt` 的负载与比对口径，归[功能等级探针](../../validation/probe-fl/README.md)（`D11-VAL-PFL`）。
- 依赖：`D11-UAV-FMT`（格式能力位）。附加格式加在它的逐格式能力位上。

## 怎么接

- 能力位：`UmdPolicy.h` 的 `D3D11CapsAnswer` 在报告的最高档不低于 11_0 时（缺省）把 `0x20` 与计算位、模板参考值位一起报。接口 11.1 上运行时不读这一位，应用看到的 `TypedUAVLoadAdditionalFormats` 仍为 0；接口 2.0 起为 1，缺省接口 2.6。
- 格式位：`UavFormatCaps.h` 的 `TypedUavLoadFormat` 列出 39 个可读格式（15 个成组加 24 个可选），`UavFormatSupportBits` 把它们与写位、Mali 图像格式规则合成。40 个是 D3D 表的写集合；本驱动实际报 `UAV_WRITES` 与 `UAV_READS` 的是 39 个，`A8_UNORM` 的 DDI 两位都不报。应用侧看到的 `UAV_TYPED_STORE` 是运行时按表算的，不是 DDI 位。
- 翻译：浮点与归一化格式的读带 `PIPE_FORMAT_NONE`，读的结果由图像描述符按视图格式转换；整数两种带 `R32_UINT`、`R32_SINT`，因为图像指令的数据类型按格式取，`NONE` 的类型是 `float`。规则与原因见[可读写资源 › 有类型 UAV 的格式](../../uav/design.md)。
- 开关：缺省报；关闭开关把最高档压到 10_x 时能力位与格式位都不报（开关见[功能等级上报](../../feature-level/reporting/README.md#档位缺省关闭开关与测试开关)）。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | `D3D11CapsAnswer` 里类型 129 的回答与 `CAPS_SHADER_TYPED_UAV_LOAD_ADDITIONAL_FORMATS` |
| `src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h` | 有类型读的格式集合（`TypedUavLoadFormat`）与位合成 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` | 与 WDK 宏同判的 `static_assert` |
| `src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.h` | `uav_typed_format`：读的格式 |
| `src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c` | 声明、`ld_uav_typed` 的翻译 |

## 测试

单测、探针与电脑上的运行见 [测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
