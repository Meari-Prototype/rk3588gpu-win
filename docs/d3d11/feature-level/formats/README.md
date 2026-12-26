---
id: D11-FL-FMT
title: 新格式
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/FormatCaps.h
  - mesa:src/gallium/frontends/d3d10umd/Format.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/FormatCaps_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/PanFormatBridge.h
  - mesa:src/gallium/frontends/d3d10umd/common/PanFormatBridge.c
  - mesa:src/gallium/frontends/d3d10umd/common/PanFormatBridgeNone.c
  - mesa:src/gallium/frontends/d3d10umd/common/PanFormatBridge_test.c
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 新格式

把 BC6H、BC7 与 16 位格式 B4G4R4A4 加进格式翻译与能力问答，按屏的真实能力回答；三种 16 位格式按功能等级去掉要求表标 No 的能力。

## 职责

- 负责：DXGI 的六个 BC6H、BC7 格式翻成 `PIPE_FORMAT_BPTC_*`，含两个 TYPELESS 母格式。
- 负责：16 位格式 `B4G4R4A4_UNORM`（115）翻成 `PIPE_FORMAT_B4G4R4A4_UNORM`。
- 负责：这些格式的 `CheckFormatSupport` 答案来自屏的能力，不在前端写死。
- 负责：电脑上的仿真屏（`RK_D3D10_FAKE_SCREEN=pan10`）补 BC6H、BC7 两族的纹理特性位，并按同一口径回答 `B4G4R4A4`。
- 不负责：其余格式的翻译与采样档（含 `B5G6R5`、`B5G5R5A1`），归[格式能力](../../../d3d-umd/resources/formats/README.md)（`D3D-RES-FMT`）。
- 不负责：可读写资源的格式位（`UAV_WRITES`），归[可读写资源的格式能力](../../uav/format-caps/README.md)（`D11-UAV-FMT`）。

## 翻译

七个格式映到五个 pipe 格式。TYPELESS 映到同宽度的有类型格式，因为 gallium 没有无类型格式，BC1～BC3 的 TYPELESS 同口径。

| DXGI 格式 | pipe 格式 |
|---|---|
| `BC6H_TYPELESS`、`BC6H_UF16` | `PIPE_FORMAT_BPTC_RGB_UFLOAT` |
| `BC6H_SF16` | `PIPE_FORMAT_BPTC_RGB_FLOAT` |
| `BC7_TYPELESS`、`BC7_UNORM` | `PIPE_FORMAT_BPTC_RGBA_UNORM` |
| `BC7_UNORM_SRGB` | `PIPE_FORMAT_BPTC_SRGBA` |
| `B4G4R4A4_UNORM`（115） | `PIPE_FORMAT_B4G4R4A4_UNORM` |

- 映射只在 `FormatCaps.h` 两处判：`BptcPipeFormat` 管六个 BC 格式，`B4G4R4A4PipeFormat` 管 115；`FormatTranslate` 的对应分支都调它。
- 七个格式号（94～99、115）写在 `FormatCaps.h` 里，`Format.cpp` 用 `static_assert` 与 `dxgiformat.h` 同判 `[SDK: shared/dxgiformat.h:106-111]`、`[SDK: shared/dxgiformat.h:128]`。
- `BC6H_TYPELESS` 按 UF16 映，与参考实现的 `Format.cpp` 中 `FormatTranslate` 的 BC6H / BC7 分支接法相同（移植 12 行，同 MIT 许可头）`[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Format.cpp:244-256]`。
- `B4G4R4A4` 映到同布局的 `PIPE_FORMAT_B4G4R4A4_UNORM`：panfrost 的 v10 格式表有这一行（格式索引非 0），Mali 的通道顺序由格式表的 swizzle 处理 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_format.c:463]`。

## 能力问答

`CheckFormatSupport` 不按 D3D 的规格表硬写，逐位查询屏的 `is_format_supported`。panfrost 的格式表里 BC6H、BC7 两族能当采样视图与存储图像，不能当渲染目标 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_format.c:230-233]`。因此基础 D3D10 位只有 `SHADER_SAMPLE`（`0x1`）：不报 `RENDERTARGET`、`BLENDABLE`、两个多重采样位。

D3D11 接口的设备（`pDevice->d3d11`）在这个基础上再加 11.1 位（`Device.cpp` 的 `CheckFormatSupportCaps`）：有类型缓冲视图能当采样视图，因此加 `BUFFER`（`0x400`）；`SHADER_GATHER` 跟 `SHADER_SAMPLE` 同报，加 `0x4000`。默认配置（D3D11 接口开）下完整 caps 是 `0x4401`。软件屏的格式表还给顶点缓冲绑定，多 `VERTEX_BUFFER`（`0x100`），合计 `0x4501`；pan10 仿真屏按 panfrost 的 v10 表回答，没有这一位，仍是 `0x4401`。

10_1 设备若被查询同样按屏回答，运行时在 10_1 设备上不查这六个格式。

- 编译后的格式能不能采样，还看 GPU 的纹理特性位：BC6H UF16、BC6H SF16、BC7 UNORM 是第 14、15、16 位 `[参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:107-109]`。开发板实测这三位为 1（纹理特性寄存器 0xc1ffff9e）。
- 这两个族不在 `FormatFamily` 的可互转格式族里，运行时的族内匹配不查询它们，采样档按格式自己回答。
- 这六个格式按屏报位，其余格式的答案不变。开关不设时 10_1 设备的路径与其余格式逐位相同。

### B4G4R4A4

`B4G4R4A4_UNORM`（115）与 `B5G6R5_UNORM`（85）、`B5G5R5A1_UNORM`（86）是 Windows 8 起要求支持的三种 16 位格式。三种格式从 9_x 起都回答，各功能等级上要求表标 No 的能力不报，Required 与 Optional 的能力照屏的真实能力报 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/directx-feature-improvements-in-windows-8.md 的 "Pixel formats (5551, 565, 4444)"]`：

| 等级 | 不报的格式位 | 依据（要求表） |
|---|---|---|
| 9_1～9_3 | `BUFFER`、`VERTEX_BUFFER`、`MULTISAMPLE_LOAD`、`SHADER_GATHER`、`UAV_WRITES`、`UAV_READS`；4444 与 5551 另不报 `RENDERTARGET`、`BLENDABLE`、`MULTISAMPLE_RENDERTARGET` | 有类型缓冲、顶点缓冲、`ld`、gather4、UAV 为 No；4444 与 5551 的渲染目标与混合为 No，565 的为 Required |
| 10_0、10_1 | `SHADER_GATHER`、`UAV_WRITES`、`UAV_READS` | gather4 与 UAV 为 No；4444 与 5551 的渲染目标与混合为 Optional |
| 11_0 起 | 无 | 没有 No 的能力 |

- 等级取 `Device::pipeline_level`，判据在 `FormatCaps.h` 的 `Bpp16ExcludedBits`。9_x 的枚举值比 11_0 大，不能按数值大小判；枚举外的等级一位都不报。
- `CheckMultisampleQualityLevels` 同口径（`Bpp16MultisampleAnswered`）：9_x 上 4444 与 5551 的 2～32 采样回 0（不能当渲染目标），565 与 10_x 起的三种格式照屏回答；采样数 1 按 DDI 契约恒回 1。
- 屏的回答：panfrost 的 v10 格式表（`pan_format.c` 的 `GENX(pan_pipe_format)`）这一行现为 `_TR___`：仅支持采样视图与渲染目标，不含顶点缓冲与存储图像（Valhall 硬件 `RGBA4_UNORM` 无顶点属性取数单元，开发板实测顶点取数返回全 0）。11.1 接口的 11_x 设备报告 `0x441f`：`SHADER_SAMPLE`、`RENDERTARGET`、`BLENDABLE`、`MULTISAMPLE_RENDERTARGET`、`MULTISAMPLE_LOAD`（4x 可作为渲染目标与采样视图）、`BUFFER`、`SHADER_GATHER`（不含 `VERTEX_BUFFER`）。11.1 接口的 10_x 设备去掉 gather4，报告 `0x41f`；10.x 接口的设备不报告 11.1 的位，报告 `0x1f`；9_x 设备仅报告 `0x1`。
- 这个格式不能当存储图像，`UAV_WRITES` 不报（判据见 `D11-UAV-FMT`）。

## 电脑上的仿真屏

`RK_D3D10_FAKE_SCREEN=pan10` 时，格式问答不查询软件屏，按 DLL 里链入的 panfrost v10 格式表回答（`Device.cpp` 的 `CheckFormatSupportCaps` 与 `SimPan10Supported`）。电脑上不知道 GPU 的纹理特性位，因此只认开发板上确认过的第 14、15、16 位（`Pan10KnownTexFeatMask`）：

| 格式 | 仿真屏的答案 | 原因 |
|---|---|---|
| BC6H、BC7 两族 | 基础 D3D10 位 `0x1`；D3D11 接口设备的完整 caps `0x4401` | 三位在掩码里，与开发板一致 |
| `B4G4R4A4`（11.1 接口的 11_x 设备） | `0x441f`（采样、渲染目标、混合、4x 多重采样、有类型缓冲、gather4） | v10 表这一行是 `_TR___`（不含 `VERTEX_BUFFER`），不是压缩格式，不看特性位 |
| BC1～BC5 与其余压缩格式 | `0x0` | 特性位电脑上不知道，不报 |

- 三种 16 位格式按等级不报的位在查询屏之后统一去掉，仿真屏与真屏同口径。
- 判定收在 `FormatCaps.h` 的 `PanFormatRowSupported`，与 `panfrost_is_format_supported` 同规则：采样数上限、v10 不收 2 采样、压缩格式看纹理特性位、`hw` 的格式索引与绑定。
- 仿真屏与真表不是两套行：`SimPan10Supported` 经 C 桥 `d3d10umd_pan10_format_row`（`PanFormatBridge.c`，直接包含 `pan_format.h`，按真结构读表）取 `pan_pipe_format_v10` 的行，只换纹理特性位掩码；前端不抄 `struct pan_format` 的布局，绑定位 `D3D10UMD_PAN_BIND_*` 与 `PAN_BIND_*` 的数值由桥文件的 `static_assert` 锁住。

## 日志

| 日志行（原文） | 变化 |
|---|---|
| `CheckFormatSupport: fmt=94 DXGI_FORMAT_BC6H_TYPELESS fl101=1 -> caps=0x4401 (first)` | 这六个格式回屏的答案；默认配置（D3D11 接口开）下是 `0x4401` |
| `CheckFormatSupport: fmt=115 DXGI_FORMAT_B4G4R4A4_UNORM fl101=1 -> caps=0x441f (first)` | 11.1 接口的 11_x 设备上该格式返回屏的答案；10_1 设备为同一行的 `caps=0x41f`（11.1 接口）或 `caps=0x1f`（10.1 接口） |
| `CheckMultisampleQualityLevels: fmt=115 DXGI_FORMAT_B4G4R4A4_UNORM samples=4 fl101=1 -> 1 (first)` | 10_1 起的设备上 4x 有 1 个质量档 |
| `FormatTranslate: unsupported DXGI format …` | 这七个格式不再产生这一行 |

格式问答的限频与其余日志见[格式能力](../../../d3d-umd/resources/formats/README.md)（`D3D-RES-FMT`）。

## 测试

单元测试 `d3d10umd_format_caps` 在 `mesa` 的 `panfrost` 套件里，随 x64 主档的 `meson test` 运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d3d10-x64
```

判据五条，都用真实输入：

1. 六个 DXGI 格式各映射一遍，核到上表的四个 pipe 格式；`DXGI_FORMAT_UNKNOWN` 与 BC1 回 `PIPE_FORMAT_NONE`。
2. 仿真屏表：输入 panfrost 真表的行与 `Pan10KnownTexFeatMask`，六个格式的基础 D3D10 位都返回 `0x1`（D3D11 接口设备的完整 caps 再按上文加 11.1 位）；BC1 仍返回 `0x0`。
3. panfrost 真表：同一行、纹理特性位换成开发板实测值 `0xc1ffff9e`，六个格式的位数与仿真屏一致。
4. `B4G4R4A4`（115）的映射与边界：115 映到 `PIPE_FORMAT_B4G4R4A4_UNORM`；相邻的 114（A8P8）、116（枚举里没有）、85（`B5G6R5`）与 `UNKNOWN` 回 `PIPE_FORMAT_NONE`。三种 16 位格式在等级 0～9 上逐个核不报的位与多重采样档回不回，期望值逐格照上面的要求表写；别的格式在任何等级上都不去掉位。
5. 11_x 设备的应答位：输入 v10 真表这一行与开发板实测的纹理特性位 `0xc1ffff9e`，`B4G4R4A4` 报告 `0x441f`；`Pan10KnownTexFeatMask` 下同样（这一行不是压缩格式，掩码不参与判定）。

上板判据（`-fmt`）：`fl11probe -fmt -fl 11_1` 的 `fmt_16bpp` 一项。11_1 设备上 `B4G4R4A4` 的采样位由屏回答、与 WARP 逐位相同（11.1 格式表要求这一位）；渲染目标位也在场，渲染与解析一项仍然运行，逐字节差 ≤ 1。10_0、10_1 设备上 `B4G4R4A4` 的采样、Mipmap 与 CPU Lockable 三项为支持。整项判 `RESULT … fail=0`。

整链验证：`fl11probe -swdll <x64 的 libgallium_d3d10.dll> -cs`，加 `RK_UMD_FL11=1` 与 `RK_D3D10_FAKE_SCREEN=pan10`，判 `TEST device_created PASS` 与末行 `fl=11_0`。加 `d3d11probe -fl101 -swdll` 判 10_1 设备仍建成（`TEST device_created PASS`、`TEST fl101_dev_101 PASS`）。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 其余格式的翻译、能力位与采样档 | [格式能力](../../../d3d-umd/resources/formats/README.md)（`D3D-RES-FMT`） |
| 可读写资源的格式位 | [可读写资源的格式能力](../../uav/format-caps/README.md)（`D11-UAV-FMT`） |
| 报哪个功能等级 | [功能等级上报](../reporting/README.md)（`D11-FL-REP`） |

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 内容 | 文件与函数 |
|---|---|
| 六个格式的映射与仿真屏判定 | `src/gallium/frontends/d3d10umd/d3d11/FormatCaps.h` 的 `BptcPipeFormat`、`PanFormatRowSupported`、`Pan10KnownTexFeatMask` |
| `B4G4R4A4` 的映射与三种 16 位格式按等级不报的位 | `src/gallium/frontends/d3d10umd/d3d11/FormatCaps.h` 的 `B4G4R4A4PipeFormat`、`Bpp16ExcludedBits`、`Bpp16MultisampleAnswered` |
| 翻译入口 | `src/gallium/frontends/d3d10umd/Format.cpp` 的 `FormatTranslate` |
| 能力问答与仿真屏 | `src/gallium/frontends/d3d10umd/Device.cpp` 的 `CheckFormatSupportCaps`、`CheckMultisampleQualityLevelsAnswer`、`SimPan10Supported` |
| 读 v10 格式表的 C 桥 | `src/gallium/frontends/d3d10umd/common/PanFormatBridge.h`、`PanFormatBridge.c` 的 `d3d10umd_pan10_format_row`（没有 panfrost 的档编 `PanFormatBridgeNone.c`，恒返回 false；`meson.build` 按 `with_gallium_panfrost and with_panthor_win` 二选一，并在同一条件下定义 `D3D10UMD_HAVE_PANFROST`） |
| 单元测试 | `src/gallium/frontends/d3d10umd/d3d11/FormatCaps_test.cpp`、桥的逐格式对照 `PanFormatBridge_test.c`，注册在 `src/panfrost/lib/kmod/meson.build` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[绘制与管线扩展](../../pipeline/README.md)（`D11-PIPE`）
被依赖：[功能等级 11_1](../../fl11-1/README.md)（`D11-F111`）、[可选能力](../../optional/README.md)（`D11-OPT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本文。职责、翻译、能力问答、仿真屏、日志、测试与边界。
