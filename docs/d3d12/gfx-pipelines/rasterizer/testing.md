# 光栅化的测试

上级：[光栅化](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-PSO-RAST` | `d3d12_rasterizer_vk_test` | `d3d12_rasterizer_vk.c` 的纯函数 |

用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行是：

```
d3d12_rasterizer_vk_test: PASS (0 checks failed)
```

退出码非 0 表示失败。

## 输入

开发板上一轮实测里三种状态对象都是桩，光栅化描述的实收取值没有记下（六个建状态对象的入口都落在桩上）。缺省描述按 D3D12 的缺省值与 DDI 的 0102 字段写进用例，属设想值，开发板上待核对：`FillMode=3`、`CullMode=3`、`FrontCounterClockwise=0`、三个深度偏移项为 0、`DepthClipEnable=1`、`ScissorEnable=0`、`LineRasterizationMode=0`、`ForcedSampleCount=0`、`ConservativeRasterizationMode=0`。其中 `ScissorEnable` 只在 DDI 0102（及旧 DDI）里有，公开 API 的 `D3D12_RASTERIZER_DESC`、`DESC1` 与 `DESC2` 都没有，取 0 是设想值，开发板待核对；`LineRasterizationMode` 只在 DDI 0102 与 `D3D12_RASTERIZER_DESC2` 里有，公开 API 的旧结构用它提升前的 `MultisampleEnable` 与 `AntialiasedLineEnable` 两位。

表外取值按 DDI 的枚举输入 0 与上限加一：填充 0、1、4，剔除 0、4，线光栅化方式 4，保守光栅化 2，强制采样数 2、3、5、32。BOOL 字段另输入 1 与 2，核对非 0 即真。DSV 格式输入四个深度格式、带模板的浮点格式、无深度与一个非深度格式。

## 用例

| 用例 | 输入 | 核对 |
|---|---|---|
| 缺省描述 | 上面的缺省值，DSV 格式 `UNKNOWN` | 返回 NULL；填充 FILL、剔除 BACK、正面 Clockwise、`depth_clamp_enable` 真、`depth_clip_enable` 真、`rasterizer_discard_enable` 假、`depth_bias_enable` 假、三个偏移项 0、单位 0、线宽 1、线方式 DEFAULT、不挂线状态、保守光栅化 NONE、强制采样数 0、剪刀假；摘要八项等于输入；描述为空与输出为空各返回对应的原因 |
| 缺省描述带深度 | 同上，DSV 格式 `D32_FLOAT` | 返回 NULL；偏移仍不开，单位 0 |
| 线框 | `FillMode=2`；`FillMode` 取 0、1、4 | 2 映射为 LINE 且摘要写 2；0、1、4 各返回 NULL、映射为 FILL、`note` 写出原值、摘要写原值 |
| 剔除 | `CullMode` 取 1、2、3；再取 0、4 | 1、2、3 分别映射为 NONE、FRONT_BIT、BACK_BIT；0 与 4 返回 NULL、映射为 NONE、`note` 写出原值 |
| 正面朝向 | `FrontCounterClockwise` 取 0、1、2 | 依次为 Clockwise、CounterClockwise、CounterClockwise；摘要的前者为假、真、真 |
| 偏移开启规则 | 只设 `DepthBias=1`；只设 `SlopeScaledDepthBias=-2.5`；只设 `DepthBiasClamp=3.25`；三项各非零 | 前两个 `depth_bias_enable` 真、对应字段等于原值；限幅单独的为假、限幅值照原样；三项齐全时都等于原值 |
| 深度格式的换算 | `DepthBias=2`、`DepthBiasClamp=1.5`、`SlopeScaledDepthBias=3.75`，DSV 格式取 `UNKNOWN`、`D16_UNORM`、`D24_UNORM_S8_UINT`、`D32_FLOAT`、`D32_FLOAT_S8X24_UINT`、`R16_TYPELESS`、`R16_UNORM`、`R24G8_TYPELESS`、`R32_TYPELESS`、`R32_FLOAT`、`R32G8X24_TYPELESS`（单位经 `d3d12_format_dsv` 换算后传入） | 都返回 NULL；三个偏移项原样；单位依次 0、1/65535、1/16777215、0、0、1/65535、1/65535、1/16777215、0、0、0 |
| 不能作深度目标的格式 | DSV 格式 `R8G8B8A8_UNORM` | 返回 NULL，单位 0 |
| 深度裁剪 | `DepthClipEnable` 取 1、0、2 | 钳制三次都真；1 与 2 为裁剪真，0 为裁剪假 |
| 线光栅化 | `LineRasterizationMode` 取 0、2、3；再取 1、4 | 0 为 DEFAULT、线宽 1；2 为 RECTANGULAR、线宽 1.4；3 为 RECTANGULAR、线宽 1；线状态标志都为假；1 返回 NULL、DEFAULT、线宽 1、`note` 写出平滑线；4 返回 NULL、DEFAULT、线宽 1、`note` 写出原值、摘要写 4 |
| 缺能力 | 依次去掉 `fillModeNonSolid`、`depthClipEnable`、`depthClamp`、`rectangularLines`、`wideLines`；能力为空 | 线框返回原因串且 `unsupported` 真、实心照建；缺裁剪扩展时不挂裁剪结构、钳制取 `DepthClipEnable` 的反；缺钳制时不钳制；矩形线退回 DEFAULT；宽线退回 1.0；后四种都记 `note`；能力为空返回原因串 |
| 强制采样数 | 0、1、4、8、16；再取 2、3、5、32 | 前五个原样交出、摘要相同；其余返回 NULL、交出 0、`note` 写出原值、摘要写原值 |
| 保守光栅化 | 取 0、1、2 | 0 为 NONE；1 返回原因串且 `unsupported` 真；2 返回原因串；另核对三个镜像取值 DISABLED=0、OVERESTIMATE=1、UNDERESTIMATE=2 与哨兵 NONE=-1 |
| 剪刀 | `ScissorEnable` 取 0、1、2 | 依次为假、真、真 |

## 期望映射表

填充、剔除、正面、线光栅化与深度偏移的期望值见 [reference.md](reference.md) 的"映射表"一节。深度偏移的单位按 D3D12 的算式：UNORM 格式的 r 是最小正的可表示值，`D16_UNORM` 为 1/65535、`D24_UNORM_S8_UINT` 为 1/16777215；浮点格式随图元深度变化，记 0。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_rasterizer_vk.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_rasterizer_vk_test.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。命令与输出对象留在自测的临时目录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 光栅化描述翻 Vulkan 光栅化状态的纯函数接入：缺省、线框、三种剔除、两种正面、深度偏移三项的开启规则、四档深度格式的换算、深度裁剪、线光栅化三种可接受方式与平滑线的拒绝、强制采样数五个取值、保守光栅化的拒绝与剪刀各有用例。x64 单测 207 OK、0 fail、1 skip，`d3d12` 套件 58 条（此前 57 条），新增 `D12-PSO-RAST` 一条，`d3d12_rasterizer_vk_test: PASS (0 checks failed)`。ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,653,120 字节（与混合模块时相同：本模块的函数还没有调用方，链接器没有把目标文件拉进 DLL），仍只导出 `OpenAdapter12`。`-device`、`-pso`、`-compute` 三组 WARP 探针的 `RESULT` 与改动前相同（`pass=1`、`pass=8`、`pass=8`，`fail=0`），逐行比较除 pid、耗时、句柄数、私有内存与 GPU 地址外无差异。改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、`warning:` 0 行。子项目检查末行 `subprojects ok`，退出码 0。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
