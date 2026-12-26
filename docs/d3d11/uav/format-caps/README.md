---
id: D11-UAV-FMT
title: 格式能力位
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
---
# 格式能力位

11_x 设备逐格式报告可读写资源的有类型写入与有类型读取。

## 职责

- 负责：11_x 及以上的设备给 11_0 硬件格式表里的 40 个有类型 UAV 写格式报 `UAV_WRITES`（`0x200`）`[SDK: um/d3d10umddi.h:435]`。40 个是 D3D 表的写集合；本驱动实际报 `UAV_WRITES` 与 `UAV_READS` 的是 39 个，`A8_UNORM` 的 DDI 两位都不报。
- 负责：其中 39 个格式报有类型读 `UAV_READS`（`0x20000`）`[SDK: um/d3d10umddi.h:447]`：15 个成组格式与 24 个可选格式，逐格式列表见"报哪些位"。
- 负责：按 Mali 的图像格式规则排除不能当存储图像的格式。规则写在本文件，不改 panfrost。
- 负责：10_x 与 9_x 设备不报这两位。
- 不负责：其余格式能力位（渲染目标、混合、采样、多重采样、11.1 的缓冲与逻辑运算等），归[格式能力](../../../d3d-umd/resources/formats/README.md)（`D3D-RES-FMT`）。
- 不负责：建 UAV 视图时对维度、格式、标志的拒绝，归[视图对象](../views/README.md)（`D11-UAV-VIEW`）。
- 不负责：附加格式能力位 `TYPED_UAV_LOAD_ADDITIONAL_FORMATS` 的应答，归[有类型 UAV 读的附加格式](../../optional/typed-uav-load/README.md)（`D11-OPT-TUAV`）。
- 依赖：`D3D-RES`（资源与格式）。格式翻译与屏的能力问答在同一处。

## 报哪些位

来源是 Microsoft Learn 的 "Format support for Direct3D Feature Level 11.0 hardware" 表 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/format-support-for-direct3d-11-0-feature-level-hardware]`。取 `UAV Typed Store` 一列为 "Hardware support required" 的有类型光栅格式，共 40 个：

| 位宽 / 分量 | 格式 |
|---|---|
| 128 | `R32G32B32A32_FLOAT`、`R32G32B32A32_UINT`、`R32G32B32A32_SINT` |
| 64 | `R16G16B16A16_FLOAT`、`R16G16B16A16_UNORM`、`R16G16B16A16_UINT`、`R16G16B16A16_SNORM`、`R16G16B16A16_SINT` |
| 64 | `R32G32_FLOAT`、`R32G32_UINT`、`R32G32_SINT` |
| 32 | `R10G10B10A2_UNORM`、`R10G10B10A2_UINT`、`R11G11B10_FLOAT` |
| 32 | `R8G8B8A8_UNORM`、`R8G8B8A8_UINT`、`R8G8B8A8_SNORM`、`R8G8B8A8_SINT` |
| 32 | `R16G16_FLOAT`、`R16G16_UNORM`、`R16G16_UINT`、`R16G16_SNORM`、`R16G16_SINT` |
| 32 | `R32_FLOAT`、`R32_UINT`、`R32_SINT` |
| 16 | `R8G8_UNORM`、`R8G8_UINT`、`R8G8_SNORM`、`R8G8_SINT`、`R16_FLOAT`、`R16_UNORM`、`R16_UINT`、`R16_SNORM`、`R16_SINT` |
| 8 | `R8_UNORM`、`R8_UINT`、`R8_SNORM`、`R8_SINT`、`A8_UNORM` |

- 40 个是 D3D 表的写集合；本驱动实际报 `UAV_WRITES` 与 `UAV_READS` 的是 39 个。`A8_UNORM` 的 DDI 两位都不报（见下）。应用侧看到的 `UAV_TYPED_STORE` 是运行时按 11_0 表算的，不是 DDI 位。
- 有类型读的格式分两组 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/typed-unordered-access-view-loads]`：
  - 15 个成组格式：设备报出 `TYPED_UAV_LOAD_ADDITIONAL_FORMATS` 之后必须可读。它们是 `R32G32B32A32` 与 `R16G16B16A16` 的 `FLOAT`、`UINT`、`SINT`，`R8G8B8A8` 的 `UNORM`、`UINT`、`SINT`，`R16` 的 `FLOAT`、`UINT`、`SINT`，`R8` 的 `UNORM`、`UINT`、`SINT`。
  - 24 个可选格式：除上述 15 个与 `A8_UNORM` 之外的写格式。它们都能当 Mali 的存储图像，读的结果由图像描述符按视图格式转换，因此都报 `UAV_READS`。逐格式是 `R16G16B16A16_UNORM`、`R16G16B16A16_SNORM`、`R32G32_FLOAT`、`R32G32_UINT`、`R32G32_SINT`、`R10G10B10A2_UNORM`、`R10G10B10A2_UINT`、`R11G11B10_FLOAT`、`R8G8B8A8_SNORM`、`R16G16_FLOAT`、`R16G16_UNORM`、`R16G16_UINT`、`R16G16_SNORM`、`R16G16_SINT`、`R32_FLOAT`、`R32_UINT`、`R32_SINT`、`R8G8_UNORM`、`R8G8_UINT`、`R8G8_SNORM`、`R8G8_SINT`、`R16_UNORM`、`R16_SNORM`、`R8_SNORM`。
- `A8_UNORM` 不在 15 个成组格式里，v10 格式表也没有给它的存储图像位（见下一节的规则），因此 DDI 两位都不报。
- TYPELESS 母格式不在列：运行时建 UAV 视图时要求具体格式；运行时仍会逐个查询格式能力，但 TYPELESS 不能建 UAV，且 11_0 表不要求它的写位。
- `R32G32B32_*`、`R8G8B8A8_UNORM_SRGB`、`B8G8R8A8` 族、BC 族与视频格式不在列。视频格式在该表的该列也写 required（它们是解码输出目标），但 D3D11 不允许给视频格式建 UAV，运行时不查询，这里不报。
- 原子位（`D3D11_FORMAT_SUPPORT2` 的 `UAV_ATOMIC_*`）不报：本驱动只报写与有类型读。R32_UINT 上的原子由清除与计数模块按需要另做。

## Mali 的图像格式规则

上报的位要真能用，因此写位要同时满足两个条件：

1. 屏能给这个格式一个硬件格式号。查询方式是对 `PIPE_TEXTURE_2D`、单采样、`PIPE_BIND_SHADER_IMAGE` 调 `CapsFormatSupported`。panfrost 的 `pipe_to_pan_bind_flags` 只映射深度模板、渲染目标、顶点缓冲、采样四种绑定 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c:113-127]`，存储图像绑定映射成 0，因此这一步实际只回答"`hw` 的格式索引非 0"。
2. 前端按 Mali 的图像格式规则判（`UavFormatCaps.h` 的 `MaliImageFormatRule`）：

| 规则 | 依据 |
|---|---|
| 不是 0（翻不出格式） | `FormatTranslate` 回 `PIPE_FORMAT_NONE` |
| 不是压缩格式 | Mali 不能把 BC 族当存储图像写。`pan_format.c` 的 v10 格式表里压缩格式不带存储图像位，这一条来自上游修复，回移见 [rusticl 的回移设计](../../../compute/rusticl-win/backports/design.md) |
| 不是深度 / 模板格式 | v10 表的深度行只带采样与深度模板绑定 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_format.c:564-568]` |
| 不是 `A8_UNORM`、`R10G10B10A2_SINT` / `B10G10R10A2_SINT`、四个 4:4:4:4 打包格式 | 这些行在 v10 表里是 `VTR___`，没有 `PAN_BIND_STORAGE_IMAGE` `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_format.c:328-329、:462-465、:572]` |

- 40 个写格式里只有 `A8_UNORM` 落到最后一条：D3D 的 11_0 表把它列为有类型 UAV 写，Mali 的格式表没有给存储图像位，因此不报。它也因此在读集合之外：读集合的 39 个格式都在这条规则放行的范围内。
- 其余 39 个格式在 v10 表里都带 `PAN_BIND_STORAGE_IMAGE`（`VTR_IB` / `VT__IB`）。PC 单测用 `pan_pipe_format_v10` 的真行逐个核，并核对读集合与这一位逐格式一致。
- 仿真屏（`RK_D3D10_FAKE_SCREEN=pan10`）走同一个 `CapsFormatSupported`，`SimPan10Supported` 把绑定翻成 panfrost 的位并读同一张 v10 表（`Device.cpp`）。因此仿真屏与真表对 39 个格式的答案一致；`A8_UNORM` 两边都因前端规则不报。

## 等级门

`Device::pipeline_level` 是建设备时从 `Flags` 取出的 3D 管线等级（`State.h`）。报不报 UAV 位按枚举判，不按数值大小：

| 等级 | 枚举值 | 报 |
|---|---|---|
| 10_0、10_1 | 0、1 | 不报 |
| 11_0、11_1 | 2、3 | 报 |
| 9_1～9_3 | 4、5、6 | 不报 |
| 12_0、12_1 | 7、8 | 报 |

- 9_x 的枚举值比 11_0 大，按 `level >= 2` 判会把 9_x 也报上，因此逐个列。
- 缺省运行时选中 11_1，按上表报 UAV 位；关闭开关把等级压到 10_1 时这里一位都不加，10.1 设备的应答不出现 UAV 位。

## 日志

`CheckFormatSupport` 的日志行格式不变，值里出现新的位。下面两行是按位推出的值（本次未运行探针，目录下没有对应的 DDI 日志原文）：

```
CheckFormatSupport: fmt=41 DXGI_FORMAT_R32_FLOAT fl101=1 -> caps=0x2471f (first)
CheckFormatSupport: fmt=28 DXGI_FORMAT_R8G8B8A8_UNORM fl101=1 -> caps=0x2c71f (first)
```

- 两行按电脑上 `RK_D3D10_FAKE_SCREEN=pan10`、`RK_UMD_FL11=1` 的位表推出：`0x200` 是写位，`0x20000` 是有类型读位。两个格式都在读集合里，因此都带 `0x20000`。`R32_FLOAT` 在只有三种 R32 可读时就已经带读位，值不变；`R8G8B8A8_UNORM` 的写位之外多出 `0x20000`（只报写位时是 `0xc71f`）。
- 不设仿真屏（软件屏）时同样的两个格式是 `0x24707` / `0x2c707`，差别只在仿真屏多报的两个多重采样位（`0x8`、`0x10`）；`VERTEX_BUFFER` 两边都有；UAV 位两边相同。
- `A8_UNORM` 的读位不出现：Mali 规则判它不能当存储图像，写位也不报。
- 具体的基础位随格式与屏变，见[格式能力](../../../d3d-umd/resources/formats/README.md)（`D3D-RES-FMT`）。
- 等级为 10_x 时（例如电脑上软件屏不设 `RK_UMD_FL11=1`）这两行不出现 UAV 位。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h` | 纯逻辑：40 个写格式、39 个读格式、等级门、Mali 图像格式规则、位合成 |
| `src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps_test.cpp` | 上者的 PC 单测 |
| `src/gallium/frontends/d3d10umd/Device.cpp` | `CheckFormatSupportCaps` 里 11.1 位之后接 UAV 的两位 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` | `TYPED_UAV_LOAD_ADDITIONAL_FORMATS` 与 WDK 宏同判的 `static_assert` |

## 测试

- PC 单测 `d3d10umd_uav_format_caps`（`src/panfrost/lib/kmod/meson.build`，`panfrost` 套件，随 x64 主档的 `meson test` 执行）：40 个写格式逐个核写位；39 个读格式逐个核读位，15 个成组格式另按清单逐个核一遍；读写位组合三档（两位都不报、只报写位、写位加读位）；`UNKNOWN`、`FORCE_UINT`、TYPELESS 母格式、sRGB、BC、`R32G32B32` 三兄弟、视频格式都不报；0～115 的格式号逐个扫描，写集合恰好 40 个、读集合恰好 39 个；九个管线等级枚举值与枚举外的值各输入一遍；前端规则与 `pan_pipe_format_v10` 的 `PAN_BIND_STORAGE_IMAGE` 位逐格式核（40 个写格式、读集合与这一位逐格式一致、`A8_UNORM` 与另外六个无存储图像位的格式、压缩格式、深度格式）。
- 整链 `fl11probe -swdll <x64 DLL> -uav`：`uav_fmt` 子测试打印六个格式的 `D3D11_FORMAT_SUPPORT2`，开关开时 `R32_FLOAT` / `R32_UINT` / `R32_SINT` 出现 `UAV_TYPED_LOAD`，`R8G8B8A8_UNORM` 与 `R16G16B16A16_FLOAT` 出现 `UAV_TYPED_STORE`。这一项只打印、不与 WARP 比。
- 电脑实测：`D3D11_FEATURE_FORMAT_SUPPORT2` 的答案由运行时按 11_0 表给出，不读 DDI 的 `UAV_WRITES` / `UAV_READS` 两位。驱动日志的 `caps` 从 `0xc507` 变为 `0xc707`（多出 `0x200`）时，`uav_fmt` 的打印值逐字相同。这两位仍按 DDI 契约上报（`[SDK: um/d3d10umddi.h:435、:447]`）；判据放在 PC 单测与 DDI 日志的 `CheckFormatSupport … caps=` 行上，不看 `uav_fmt`。附加格式的读位同样不改应用侧的 `uav_fmt` 打印值。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
