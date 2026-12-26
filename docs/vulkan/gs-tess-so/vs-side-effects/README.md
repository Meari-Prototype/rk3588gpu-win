---
id: VK-GTS-VSSE
title: 有副作用的顶点阶段
paths:
  - mesa:src/panfrost/vulkan/panvk_vs_sidefx.h
  - mesa:src/panfrost/vulkan/panvk_view_index.h
  - mesa:src/panfrost/vulkan/panvk_tess.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/tests/panvk_vs_sidefx_test.c
---
# 有副作用的顶点阶段

v10 的硬件顶点着色会为无效索引投机执行。顶点着色器或域着色器写存储缓冲、做原子或写存储图像时，副作用因此多执行：写多、计数偏大、图像落在错误的像素。

同一问题也出现在子组运算上：顶点着色器或域着色器用了结果取决于通道组成的子组运算时，投机执行的调用也占通道，IDVS 的位置段与 varying 段两次执行的通道组成也可以不同，子组运算的结果没有保证。

本模块把这两种着色器改为在计算上执行。管线编译时多编一份软件变体。绘制时绑一个不带流输出的内部直通几何着色器，派发链的第一步执行这份变体。顶点着色器与域着色器用同一套判断与选路：域着色器的硬件变体也是 IDVS 的顶点着色器，软件变体由细分链之后的几何链第一步派发。

## 职责

- 判断一个顶点着色器或域着色器要不要多编一份软件变体：写内存一项与子组一项取"或"（`panvk_vs_compute_route_needed`）。
- 绘制时两条路的选路：硬件阶段、直通几何着色器。多视图渲染通道里同样选路，绑上以后每个视图发一遍。
- 顶点着色器与域着色器"写内存"与"子组运算"（`uses_lane_ops`）两位的保存，以及它们随管道缓存序列化。
- 不负责：哪些子组运算算作结果取决于通道组成、`subgroupSupportedStages` 的取值与降级日志，归[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/README.md)（`UMC-CC-SM6`）。
- 不负责：内部直通几何着色器的生成、键、缓存、绑定槽与派发链，归[几何着色器模拟](../geometry/design.md)（`VK-GTS-GEOM`）。
- 不负责：软件顶点着色器与域着色器软件变体的 NIR 改写（输出进顶点输出缓冲、按索引缓冲取顶点号），归[几何着色器模拟](../geometry/design.md)（`VK-GTS-GEOM-SWVS`）与[细分模拟](../tessellation/design.md)（`VK-GTS-TESS`）。
- 不负责：几何着色器自身的内存副作用，归[几何着色器模拟的设计](../geometry/design.md#副作用的执行条件)。
- 不负责：能力位 `vertexPipelineStoresAndAtomics` 的报出，见本文的"开关与能力"。

## 代码位置

路径相对 Mesa 源码根目录。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_vs_sidefx.h` | 纯判断：写内存一项（`panvk_vs_sidefx_sw_variant_needed`）、子组一项（`panvk_vs_lane_ops_sw_variant_needed`）与两者取"或"的 `panvk_vs_compute_route_needed`；子组运算的 NIR 判断 `panvk_nir_uses_lane_dependent_subgroup_ops`。编译与绘制、两个阶段共用 |
| `src/panfrost/vulkan/panvk_view_index.h` | 多视图渲染通道里的几个纯函数：绘制拆成哪几遍、每一遍的视图掩码与视图号、哪个变体做按视图的循环；软件变体的 `gl_ViewIndex` 换成读 sysval |
| `src/panfrost/vulkan/panvk_tess.h` | `panvk_tes_sw_variant_needed`：域着色器多编软件变体的四个理由 |
| `src/panfrost/vulkan/panvk_vX_shader_variants.c` | `writes_memory` 与 `uses_lane_ops` 的收集与保存（`compile_variants_vs`、`compile_variants_tes`）；软件变体的编译条件；多视图降低只对硬件变体做，以及它的断言的条件 |
| `src/panfrost/vulkan/panvk_shader.h` | 着色器上的 `writes_memory` 与 `uses_lane_ops` 两位 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c` | 选路 `cmd_gs_bind_passthrough`（顶点与域两个分支） |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | `draw_per_view`：多视图渲染通道里绑了几何着色器的绘制每个视图发一遍 |
| `src/panfrost/vulkan/tests/panvk_vs_sidefx_test.c` | 离线单测，见 [testing.md](testing.md) |

`writes_memory` 与 `uses_lane_ops` 跟着顶点着色器与域着色器一起序列化。管道缓存命中后读回的着色器同样要能选路。

## 开关与能力

| 项 | 现状 |
|---|---|
| 能力位 `vertexPipelineStoresAndAtomics` | v10 且 `RK_VK_GS` 打开时报 `true`。v13 及以上仍按 driconf 的 `pan_enable_vertex_pipeline_stores_atomics` 报；调试开关 `pan_force_enable_shader_atomics` 可以在任何架构上强制报 |
| 应用没打开能力时 | 本模块整段不生效：不多编变体、不改路、不写日志 |
| `RK_VK_GS=0` | 本模块没有自己的开关。v10 的能力位随这条线一起关，报原值（v13 以下为 false），行为与没打开能力相同 |

子组一项不看能力位 `vertexPipelineStoresAndAtomics`，看物理设备报告的 `subgroupSupportedStages` 是否含该阶段：仅在几何链可用时（v10 且 `RK_VK_GS` 不为 0）含顶点与域阶段。阶段位不含时着色器仍按硬件顶点阶段编，不改路，PanVK 写一行降级原因。

写内存一项的选路只看能力位，不看架构。v13 上用 driconf 的 `pan_enable_vertex_pipeline_stores_atomics` 或调试开关打开这个能力时，写内存的顶点着色器同样经过这条路。功能正确，但对不需要这套机制的架构是一次多余的派发。

## 域着色器

域着色器写内存时按与顶点着色器相同的规则处理，条件也只有两个：应用打开了 `vertexPipelineStoresAndAtomics`，域着色器写内存。域着色器用了结果取决于通道组成的子组运算、且阶段位含细分求值阶段时，同样按下表选路。

| 情形 | 走哪条路 |
|---|---|
| 下一阶段有应用的几何着色器 | 几何链的第一步本来就是域着色器的软件变体，副作用在计算上执行，不需要额外绑直通几何着色器 |
| 域着色器带流输出 | 已有的直通几何着色器路径，输入图元取细分输出图元 |
| 只有写内存 | 绑不带流输出的直通几何着色器，输入图元取细分输出图元（点、线或三角形），输出位取域着色器软件变体的输出位 |
| 多视图渲染通道 | 设备不报 `multiviewTessellationShader`，应用无法创建这样的管线。选路与单视图相同，没有验证 |
| 间接绘制 | 间接细分接几何着色器的限制同样适用：这类绘制被丢弃并限次写原因日志（见[细分模拟的限制](../tessellation/README.md#间接细分接几何着色器)） |

应用顶点着色器自己写内存、管线里又有细分时，仍由细分链的软件顶点着色器执行：外壳着色器的输入是它写的控制点，副作用已经在计算路径上。这一情形不按顶点着色器的 `writes_memory` 另绑直通几何着色器，否则会把细分分支绕开。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[几何、细分与流输出接线](../../../d3d12/gs-tess-so/README.md)（`D12-GTS`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panvk_vs_sidefx` | 顶点阶段写内存与副作用的单测 | `meson test -C <构建目录> panvk_vs_sidefx` |
| L1 | `vkgeom -sidefx` | 五个用例的离屏画布读数 | `mesa\tests\out\x64\vkgeom.exe -sidefx --validate -d <设备号> -t 10000` |

## 本目录的文件

- [design.md](design.md)：为什么改走计算路径、编译条件、绘制选路、子组运算一项、多视图渲染通道里的做法与设计选择。
- [testing.md](testing.md)：测试程序 `vkgeom` 的 `-sidefx` 组、离线单测、开发板判据与验证记录。
