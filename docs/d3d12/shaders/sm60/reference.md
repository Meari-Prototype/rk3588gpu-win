# SM 6.0 能力的参考

上级：[SM 6.0 能力](README.md)。设计见 [design.md](design.md)。

## 1004 的六版结构与字段位移

| 结构 | 字节数 | 本模块写到的字段（位移） |
|---|---|---|
| `D3D12DDI_SHADER_CAPS_0003` | 20 | 最低精度（0）、类型化 UAV 的附加格式（12） |
| `D3D12DDI_SHADER_CAPS_0012` | 36 | 同上，另有 `WaveOps`（20）、波宽下限（24）、波宽上限（28）、总通道数（32） |
| `D3D12DDI_SHADER_CAPS_0015` | 40 | 同上，另有 `Int64Ops`（36） |
| `D3D12DDI_SHADER_CAPS_0042` | 44 | 同上 |
| `D3D12DDI_SHADER_CAPS_0082` | 60 | 同上 |
| `D3D12DDI_SHADER_CAPS_0084` | 64 | 同上 |

位移与结构大小的依据是 SDK 头 [SDK: um/d3d12umddi.h:2907-2914、:3515-3526、:4036-4048、:6843-6856、:10442-10459、:10516-10534]。`d3d12_caps.c` 用编译期断言核对 `Int64Ops` 在 `_0015` 起的四版里同位移；`tests/d3d12_layout_assert.h` 另核对了 `WaveOps` 20、`WaveLaneCountMin` 24、`TotalLaneCount` 32 与六版的大小。

## 两项的取值

| 字段 | 取值 | 写进哪几版 | 依据 |
|---|---|---|---|
| `WaveOps` | 真 | `_0012` 起的五版 | 子组宽 16、子组操作覆盖计算与像素两个阶段，翻译时子组大小固定为 16 |
| `Int64Ops` | 真 | `_0015` 起的四版 | PanVK 报告 `shaderInt64`，64 位整数有编译路径 |

波宽下限、波宽上限与总通道数不随这两项变化：16、16、64。

回答函数的关键行与详细行格式属于 1004 的日志行，见[能力回答的参考](../../loading/caps/reference.md)。64 字节（`_0084` 版）查询的摘要原文：

```
pfnGetCaps: Type=1004 DataSize=64 answer=MinPrecision=16_BIT TypedUAVLoad=TRUE WaveOps=TRUE Int64Ops=TRUE wave_min=16 wave_max=16 lanes=64
```

36 字节（`_0012` 版）结构的摘要没有 `Int64Ops=TRUE` 一段，因为这一版没有 64 位整数一项。

## 常量

| 常量 | 值 | 位置 | 用途 |
|---|---|---|---|
| `D3D12_CAPS_SHADER_WAVE_LANES` | 16 | `d3d12_caps.c` | 1004 的波宽下限与上限 |
| `D3D12_CAPS_SHADER_TOTAL_LANES` | 64 | `d3d12_caps.c` | 1004 的总通道数（4 个着色器核乘 16） |
| `D3D12_SHADER_DXIL_SUBGROUP_SIZE` | 16 | `d3d12_shader_dxil.h` | 翻译库 `SUBGROUP_PROPERTIES` 的上下限 |

三个常量都是 16，含义不同：前两个是回答给运行时的数，第三个是翻译时告诉翻译库的波宽。

## 翻译库的子组选项

翻译入口在四个重映射回调之前加这一个选项：

| 字段 | 取值 |
|---|---|
| `base.type` | `DXIL_SPV_OPTION_SUBGROUP_PROPERTIES` |
| `minimum_size` | 16 |
| `maximum_size` | 16 |

选项结构是 `dxil_spv_option_subgroup_properties` [参考: ext-src/dxil-spirv/dxil_spirv_c.h:765-770]。加选项走 `add_option`：翻译库不支持这个选项时失败行写 `option SUBGROUP_PROPERTIES (34) is not supported`，被拒绝时写 `was rejected`，然后按转换阶段失败收尾。

## 单测

| 单测名 | 可执行文件 | 核对 |
|---|---|---|
| `D12-LOAD-CAPS` | `d3d12_caps_test` | 1004 六版结构各输入一次，`WaveOps` 为真，`_0015` 及以后 `Int64Ops` 为真；开发板实测的 64 字节查询按原样输入 |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test` | `cs_wave`（5,248 字节、8×8×1）与 `cs_int64`（512 字节、1×1×1）编成 Mali 二进制 |

`D12-LOAD-CAPS` 与 `d3d12` 套件的全部单测一起运行；`D12-DXIL-LOWER` 的运行方式见[计算管线的测试](../compute-pso/testing.md)与[编译接入的测试](../compile-hook/testing.md)。

## 术语

术语见 [README.md](README.md) 的术语表。
