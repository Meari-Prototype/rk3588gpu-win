# 像素着色器系统值的测试

上级：[像素着色器系统值](README.md)。步骤与理由见 [design.md](design.md)，接口见 [reference.md](reference.md)。

本模块的规则分散在四处，单测也分四个套件，都是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test` | 系统值表、三个输出选项、变体键与 SPIR-V 内建变量（`d3d12_shader_dxil.c`） |
| `D12-GSH-COMP` | `d3d12_gfx_shader_compile_test` | 片元段五项摘要（`src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`） |
| `D12-PSO-GPSO` | `d3d12_pipeline_gfx_test` | 两个键项、建成行的片段、能力回答与管线建成的判定（`d3d12_pipeline_gfx.c`） |
| `D12-LOAD-CAPS` | `d3d12_caps_test` | 1004 的 `ShaderSpecifiedStencilRef` 与摘要串（`d3d12_caps.c`） |

四个套件随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时四个可执行文件各有一行 `PASS (0 checks failed)`，退出码非 0 表示失败。条数不比开工基线少。

## 设备与假后端

系统值与翻译选项的用例直接调翻译入口，设备对象在用例里就地构造；翻译库是真实现，语料由 dxc 实编。片元段五项摘要的用例在内部逻辑设备上真编两段着色器，逐项核对 `struct panvk_d3d12_gfx_shader_info` 的五元组，另用一个不带系统值的像素着色器核对五项全假、顶点-only 的管线核对没有片元段时五项全假。

图形管线状态的用例经假后端建设备：`d3d12_fake_backend_install` 装表，`d3d12_device_create` 按五步建出设备对象。假后端的 `gfx_shader_compile` 记下调用与全部参数，编译结果的两段二进制、共享内存与片元段五项由 `d3d12_fake_backend_set_gfx_fragment_summary` 换掉；`d3d12_fake_backend_reset` 恢复五项全假。`d3d12_fake_backend_gfx_shader_call` 按次序取回编译与销毁的记录。翻译、阶段链接、混合与深度模板的翻译、格式校验走真实现，只有编译由假后端代替。日志经 `d3d12_log_set_sink` 换成收集钩子，不写真实日志文件。

能力回答的用例就地构造查询结构，把日志接到同一个收集钩子；`d3d12_caps_set_test_internal_flags` 换掉内部设备的两项状态，负数恢复驱动自己的回答。

## 输入与核对

### 系统值表与三个输出选项

| 输入 | 核对 |
|---|---|
| 十项放行的系统值各一份像素着色器 | 译成功；SPIR-V 里有对应的内建变量、执行模式与能力 |
| `[earlydepthstencil]` | 发 `EarlyFragmentTests` |
| 双源与非双源两个变体 | 双源时 `SV_Target0`、`SV_Target1` 落在位置号 0 的 `Index` 0 与 1；非双源按语义索引定位置号 |
| 23、24、25 三项在像素输入与顶点输出两侧各一次；0～26 中其余取值、`0xffff`、开发板实测的 `SV_Position` 与 `SV_SampleIndex` 条目 | 三项各回原因（条目、取值与名字，与改动前逐字相同）与计数键；其余放行；读渲染目标数组下标与视口数组下标的两份语料仍能译出 |
| 视口号与层号：开发板实测的几何段输出条目（`SystemValue=5`、寄存器 2、掩码 `0x1`）；顶点段输出与像素段输入各一次；逐项置假 `multi_viewport`、`shader_output_viewport_index`、`geometry_shader`、`shader_output_layer`；能力结构为空 | 四项都为真时放行、缺一项时拒绝；原因含译出的能力、要求的字段、为假的字段与四项实际取值；几何段输出不要求 `shaderOutputLayer`、像素段输入不要求 `ShaderViewportIndexLayerEXT`；能力为空时原因含 `graphics capabilities unavailable`；计数键沿用 `sysval viewport array index` 与 `sysval render target array index` |
| 五份语料的翻译：`gfx_gs_viewport`、`gfx_vs_viewport`、`gfx_vs_layer`、`gfx_ps_vai`、`gfx_ps_rtai` | 几何段输出的视口号含 `MultiViewport`、不含 `ShaderViewportIndexLayerEXT`；顶点段写视口号含 `MultiViewport` 与 `ShaderViewportIndexLayerEXT`、写层号含 `Geometry` 与 `ShaderViewportIndexLayerEXT`；像素输入读视口号含 `MultiViewport`、读层号含 `Geometry` |
| 图形管线状态：几何段输出写视口号（`gfx_gs_viewport`）、顶点段直接写视口号（`gfx_vs_viewport`）；把 `multi_viewport` 或 `shader_output_viewport_index` 置假 | 缺省能力建成，日志没有拒绝行；缺一项回 `E_NOTIMPL`、原因含 `multiViewport=0` 或 `shaderOutputViewportIndex=0`，同一条拒绝只写一行 |
| 图形管线状态：像素输入条目 `SystemValue=4`；缺 `geometryShader`；换成 `SystemValue=2`（裁剪距离） | 缺省能力建成；缺 `geometryShader` 时回 `E_NOTIMPL`、不编译；换成裁剪距离后建成 |
| 计算语料的十二份编译用例 | 逐份通过，二进制与改选项之前相同 |

### 片元段五项摘要

| 输入 | 核对 |
|---|---|
| 十一份像素系统值语料 | 五元组逐项与预期相同，写深度只置一位、提前深度只取显式的 `[earlydepthstencil]` |
| 不带系统值的像素着色器 | 五项全为 0 |
| 只有顶点段的编译 | 五项全为 0、`has_fragment` 为假 |

### 能力回答与管线建成

| 输入 | 核对 |
|---|---|
| 1004 六版结构，含开发板实测的 `DataSize=64` | `ShaderSpecifiedStencilRef=TRUE`；摘要串写 `StencilRef=TRUE`；超出 `DataSize` 的字节不动 |
| 1006 十七版结构，含开发板实测的 `DataSize=124` | 见[图形资源访问降低的测试](../gfx-lowering/testing.md)的"绑定层级 2" |
| 写 `SV_Depth` 的像素着色器，`DSVFormat=DXGI_FORMAT_UNKNOWN` | 建成；建成行含 `depth none, samples 1/0` 与 `fragment depth=1 stencil=0 coverage=0 per-sample=0 early-depth=0`；摘要的 `fragment_writes_depth` 为真 |
| 写覆盖、按采样执行各一份 | 摘要与建成行各写对应的一位 |
| 双源与非双源各建一次 | 建成行 `dual=0` 与 `dual=1`；摘要的 `blend.dual_source` 随混合状态变；两份 `pixel_key_digest` 不同 |
| 写 `SV_StencilRef`，1004 报假（`d3d12_caps_set_test_internal_flags(-1, 0)`） | 回 `E_NOTIMPL`；原因写出管线状态地址、像素哈希、`fragment_writes_stencil=1`、`ShaderSpecifiedStencilRef=FALSE` 与返回码；存活管线状态为 0；假后端收到编译与销毁各一笔，两段成对交回 |
| 同一份参数，1004 报真（缺省） | 建成；建成行与摘要写出 `stencil=1` |
| 同一原因连续触发多次 | 原因行只写第一次，此后只计数 |

## 真实输入的出处

- 1004 的 `DataSize=64`（`_0084` 版）取自开发板日志，按原样输入一次，逐字段核对回答内容；1006 的 `DataSize=124` 同理。
- 图形管线状态的用例沿用开发板实测的内部图形管线参数与空根签名（1.2 版、0 个参数、0 个静态采样器、`Flags=0`、`NodeMask=1`），见[图形 PSO 组装的测试](../../gfx-pipelines/graphics-pso/testing.md)的"真实输入的出处"。
- 像素系统值的语料由 `tests/dxil/` 下的 HLSL 经 dxc 实编，生成脚本与语料头按[图形阶段编译的测试](../stage-compile/testing.md)的用语重生成；既有语料逐字节不变。
- 片元段五项由假后端按编译结果注入，取值的依据见 [design.md](design.md) 的"片元段摘要"；开发板上尚未收到带这些系统值的图形着色器，取值按编译链与翻译库的行为核对。

## 对照 DDI

用例按 WDK 头的枚举取值输入：签名条目的系统值编号、可见性 0～7 与表外的 8、分量类型与最小精度的每个取值、混合的双源因子（`SRC1_COLOR` 等四种）、`SampleDesc.Count` 取 0 与 1、`DSVFormat` 取 `DXGI_FORMAT_UNKNOWN`。1004 按六版结构的大小逐个输入，另取一个不是任何一版的大小（8 字节）核对 `E_INVALIDARG`。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。`/WX` 另编受环境限制未做：另编命令无法获得 `INCLUDE`（vcvarsall 的环境由 `mesa\build.ps1` 在自己的进程里建立，另编命令无法获得；自行拼一份 `INCLUDE` 会让 clang-cl 丢掉它自动探测的 SDK 与 CRT 路径，报 `windows.h` 找不到）。下表的结论因此来自构建日志，x64 与 ARM64 各一次完整构建：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_pipeline_gfx.c` | x64、ARM64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |
| `src/panfrost/d3d12/d3d12_caps.c` | x64、ARM64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |
| `src/panfrost/d3d12/d3d12_shader_panvk.c` | x64、ARM64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |
| `tests/d3d12_pipeline_gfx_test.c`、`tests/d3d12_caps_test.c` | x64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |
| `tests/d3d12_fake_backend.c` | x64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。

## 验证记录

| 范围 | 结论 |
|---|---|
| 电脑上的 D3D12 单测 | 四个套件全过；1004、1006、五项摘要与两个键项的用例都通过 |
| 开发板，2026-11-14，驱动包 30.0.1114.2152（两个架构、两个适配器，`RK_D3D12_LEVEL=11_0`） | 探针 `-gsh` 的 `gsh_pssv`：写 `SV_Depth`、写 `SV_DepthGreaterEqual`、输出 `SV_Coverage`、`[earlydepthstencil]`、`discard` 与双源混合六份建成；读 `SV_SampleIndex` 的单采样一份被阶段链接拒绝（`signature element !7 has a non-numeric field`，签名元素的起始寄存器 -1 读不出），图形管线状态返回 `E_NOTIMPL`；写 `SV_StencilRef` 的一份被运行时拒绝（`E_INVALIDARG`，设备不移除，没有调到驱动），原因未确认（[design.md](design.md)的"模板输出"）；1004 的回答是 `DataSize=64`、`StencilRef=TRUE` |
| 开发板，2026-11-14，驱动包 30.0.1114.2348（两个架构、两个适配器，`RK_D3D12_LEVEL=11_0`） | 探针 `-gsh` 的 `gsh_pssv`：能力行 `ps_stencil_ref=0`，`D24_UNORM_S8_UINT` 的 `support1=0x003110b0`（含 `DEPTH_STENCIL`）；写 `SV_StencilRef` 的两份（带与不带 `D24_UNORM_S8_UINT`）都以 `0x80070057` 被运行时拒绝、设备不移除，写 `SV_Depth` 加 `D24_UNORM_S8_UINT` 的一份建成；1004 每次回答 `DataSize=64`、`StencilRef=TRUE`。原因查明：驱动等级为 `11_0` 时运行时不采用 1004 的这一位（[design.md](design.md)的"模板输出"） |
| 电脑上的阶段链接单测，2026-11-14 | 读 `SV_SampleIndex` 的像素着色器（开发板实测的程序与签名条目）链接成功、译出 `SampleId`；四种像素输入系统值各对上元数据（[阶段链接与插值的测试](../linkage/testing.md)） |
