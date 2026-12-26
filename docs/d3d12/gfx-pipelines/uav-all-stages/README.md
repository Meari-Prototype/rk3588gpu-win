---
id: D12-PSO-UAVS
title: 所有阶段的 UAV
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.h
  - mesa:src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_pipeline_gfx_test.c
  - mesa:src/panfrost/d3d12/tests/dxil/gfx_vs_uav.hlsl
  - mesa:src/panfrost/d3d12/tests/dxil/gen_dxil_corpus.py
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_corpus.h
---
# 所有阶段的 UAV

D3D12 允许顶点与像素着色器读写 UAV（`RWByteAddressBuffer`、`InterlockedAdd`、`RWTexture2D` 等）。本模块管两个阶段写内存时编译期要做的事：顶点段多编一份软件变体、编译摘要里的三位，以及内部设备没有启用 `vertexPipelineStoresAndAtomics` 时管线状态怎么拒绝。

- 代码在 mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`（摘要的填写）与 `panvk_d3d12.h` 的子头 `panvk_d3d12_api_shader.h`（`struct panvk_d3d12_gfx_shader_info`），前端的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`（拒绝判定与建成行）。

写内存的顶点着色器在 Mali v10 上不能按硬件顶点着色执行：硬件顶点着色会为无效索引投机执行，副作用因此会多执行一次。PanVK 的做法是给这种着色器多编一份软件变体，绘制时绑一个不带流输出的内部直通几何着色器，让派发链的第一步执行软件变体。这条路径由 PanVK 在绘制时按顶点着色器的 `writes_memory` 与设备的启用特性自动选择，本模块只负责编译期把事实交出来，并在特性缺失时拒绝（[设计](design.md)）。

像素着色器写内存不需要改路：片元段本来就按硬件执行，写内存只影响提前深度的安排。

## 职责

- 负责：编译期识别两个阶段是否写内存。顶点段与片元段各一位，取自编译结果的 `pan_shader_info.writes_global`，与设备的启用特性无关。
- 负责：顶点段是否多编了软件变体一位。写内存、下一阶段是几何或外壳着色器、带流输出、填充模式是线框（设备启用了 `fillModeNonSolid`）时 PanVK 都编软件变体；本模块报出实际编没编。
- 负责：编译所用设备的 `vertexPipelineStoresAndAtomics` 一位随摘要交回，供管线状态判定。
- 负责：顶点段写内存而内部设备没有启用 `vertexPipelineStoresAndAtomics` 时，图形管线状态回 `E_NOTIMPL`，原因写出对象、特性名、报告值与返回码，两段编译结果成对交回。像素段写内存照建。
- 负责：三位写进图形管线状态的建成行（[接口](reference.md)的"建成行"）。
- 不负责：绘制时绑直通几何着色器与选择软件变体。归 Vulkan 驱动的"有副作用的顶点着色器"，绘制经过 PanVK 的绘制路径时自动生效（`src/panfrost/vulkan/panvk_vs_sidefx.h` 与 `csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_bind_passthrough`）。
- 不负责：UAV 到描述符的映射与堆的绑定。归[图形资源访问降低](../../gfx-shaders/gfx-lowering/README.md)（`D12-GSH-LOWER`）。
- 不负责：设备启用特性表的建立。归[内部设备](../../backend/device-mode/README.md)（`D12-PVK-DEV`），本模块只读表里的这一项。
- 不负责：几何、外壳、域、网格与放大阶段的 UAV 写内存。本段的映射规则按全部阶段写好，但写内存的判断只在顶点与像素两段生效。
- 限制：`writes_memory` 由编译末尾的 `nir_shader_gather_info` 收集，覆盖存储缓冲写、原子、图像写与"结果没用到的原子"。着色器没有写内存、但设备启用了这项特性时，软件变体一位为假，说明这一份不需要改路。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 图形两段的编译入口：三位摘要的填写（`vertex_writes_memory`、`vertex_software_variant`、`fragment_writes_memory`）与设备特性一位 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） | `struct panvk_d3d12_gfx_shader_info` 的同名字段与含义 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.h` | `struct d3d12_device_gfx_shader_info` 的同名字段 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_panvk.c` | 后端表入口 `d3d12_panvk_gfx_shader_compile`：把 PanVK 一侧的摘要复制到后端结构 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c` | 特性未启用时的拒绝、三位写进对象摘要与建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.h` | `struct d3d12_pipeline_gfx_info` 的同名字段 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c` | 真编译的摘要用例（套件 `d3d12`，名称 `D12-GSH-COMP`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_pipeline_gfx_test.c` | 建成与拒绝的用例（套件 `d3d12`，名称 `D12-PSO-GPSO`） |
| mesa 的 `src/panfrost/d3d12/tests/dxil/gfx_vs_uav.hlsl` | 写内存的顶点着色器语料（`RWByteAddressBuffer` 与一次原子加），由 `gen_dxil_corpus.py` 编进 `d3d12_dxil_corpus.h` |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_backend.h` | 设备后端表的 shader 子表 `struct d3d12_shader_backend`：本模块的 `gfx_shader_destroy` |

## 本目录的文件

- [design.md](design.md)：支持范围、写内存的顶点段为什么走计算路径、软件变体的编译判据、摘要三位的来源、特性未启用时的拒绝、绘制一侧的分工、提前深度的规则。
- [reference.md](reference.md)：四个结构里的同名字段、拒绝行与建成行的原文、单测钩子、语料。
- [testing.md](testing.md)：两个套件的用例、真实输入出处、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）
被依赖：[缓存与管线库](../../cache/README.md)（`D12-CACH`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
