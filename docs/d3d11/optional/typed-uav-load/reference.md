# 接口

对外接口有三处：能力类型 129 的一位、逐格式能力位的读位、DDI 日志行。

## 能力类型 129

`D3D11DDICAPS_SHADER`（129）的回答是一个 32 位字，结构 `D3D11DDI_SHADER_CAPS` 只有 `Caps` 一项 `[SDK: um/d3d10umddi.h:7276-7278]`。本驱动报的位：

| 位 | 名称 | 取值 | 报的条件 |
|---|---|---|---|
| `0x2` | `D3D11DDICAPS_SHADER_COMPUTE_PLUS_RAW_AND_STRUCTURED_BUFFERS_IN_SHADER_4_X` | 计算支持 | 最高档不低于 11_0（缺省） |
| `0x10` | `D3D11DDICAPS_SHADER_SPECIFIED_STENCIL_REF` | 像素着色器写模板参考值 | 最高档不低于 11_0（缺省） |
| `0x20` | `D3D11DDICAPS_SHADER_TYPED_UAV_LOAD_ADDITIONAL_FORMATS` | 附加格式的有类型读 | 最高档不低于 11_0（缺省） |

- 最高档只到 10_x 时回答 0，与只有 D3D11.1 接口时逐项相同。
- 应用侧对应 `D3D11_FEATURE_DATA_D3D11_OPTIONS2` 的 `TypedUAVLoadAdditionalFormats`。运行时在管线等级不低于 11_0、接口序号不小于 7、这一位置位三项都成立时置 1 `[SDK: um/d3d11.h:7680]`；接口 11.1 上不读这一位，字段为 0。
- `DataSize` 小于 4 字节时不写，`GetCaps` 回 `S_OK`。

## 逐格式能力位

`CheckFormatSupport` 的 `D3D11_FORMAT_SUPPORT2` 里，有类型读的位是 `D3DWDDM2_0DDI_FORMAT_SUPPORT_UAV_READS`（`0x20000`）`[SDK: um/d3d10umddi.h:447]`。

- 报的格式：39 个（15 个成组加 24 个可选），逐格式列表见[格式能力位](../../uav/format-caps/README.md)（`D11-UAV-FMT`）。
- 报的条件：管线等级是 11_0、11_1、12_0、12_1 之一，且屏能给这个格式一个硬件格式号、前端规则判它能当存储图像。
- 应用侧对应 `D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD`（`0x40`）`[SDK: um/d3d11.h:6289]`。运行时不读驱动报的 `UAV_READS` 位，按 11_0 硬件格式表与能力位自己算这个字段；驱动仍按 DDI 契约上报。

## 日志行

能力应答（`GetCaps`，`Adapter.cpp`）：

```
GetCaps: D3D11.1 caps type=129 words=1 w0=0x32 w1=0x0
```

`0x32` 是计算位 `0x2`、模板参考值位 `0x10`、附加格式位 `0x20` 的并。最高档只到 10_x 时同一行是 `w0=0x0`。

格式能力（`CheckFormatSupport`，`Device.cpp`）：

```
CheckFormatSupport: fmt=28 DXGI_FORMAT_R8G8B8A8_UNORM fl101=1 -> caps=0x2c71f (first)
```

`0x200` 是写位，`0x20000` 是读位。行样与其余位见[格式能力位](../../uav/format-caps/README.md)的"日志"一节。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `RK_UMD_FL11` | 恰好 `1` 是测试开关；恰好 `0` 是关闭开关，退到 10_1 | 不设 | `GetCaps` 每次现读 |

- 最高档只到 10_x 时能力位与格式位都不报，应用看到的 `TypedUAVLoadAdditionalFormats` 为 0。
- 开关的完整读法与关闭文件见[功能等级上报](../../feature-level/reporting/README.md#档位缺省关闭开关与测试开关)。
