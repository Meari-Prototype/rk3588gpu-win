---
id: D12-GSH-LOWER
title: 图形资源访问降低与绑定层级 2
paths:
  - mesa:src/panfrost/d3d12/d3d12_dxil_bindings.h
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_bindings_test.c
  - mesa:src/panfrost/d3d12/d3d12_bind_layout.h
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
---
# 图形资源访问降低与绑定层级 2

纹理、采样器与类型化 UAV 的降低；层级 2 的越界与空描述符。

图形各阶段的着色器经翻译库声明资源，本模块把每一项资源映射到根签名的绑定：缓冲类照计算管线的映射表，纹理与表内采样器进描述符堆，静态采样器进第 3 套描述符集。映射规则是计算与图形共用的一个纯函数，写在 mesa 的 `src/panfrost/d3d12/d3d12_dxil_bindings.h`，单测在 `src/panfrost/d3d12/tests/d3d12_dxil_bindings_test.c`。

## 职责

- 负责：`d3d12_dxil_bindings_map` 收全部阶段，按根参数与静态采样器的 `ShaderVisibility` 匹配各图形阶段；计算阶段不看可见性（见 [design.md](design.md) 的"可见性与阶段"）。
- 负责：纹理（含反馈纹理）只经描述符表映射到第 0 套 0 号绑定的堆；表内采样器映射到第 1 套 0 号绑定的堆；静态采样器先于描述符表匹配，映射到第 3 套，绑定号是它在根签名里的序号（见 [design.md](design.md) 的"资源到绑定"）。
- 不负责：计算阶段的缓冲类映射与四套绑定布局。归[资源访问降低（计算）](../../shaders/resource-lowering/README.md)（`D12-DXIL-LOWER`）。
- 不负责：第 3 套布局在 PanVK 一侧的建立、静态采样器集合的编码与建立。归[根签名](../../binding/root-signature/design.md)的"静态采样器集合"与 PanVK 一侧的布局建立。
- 不负责：反馈纹理的 64 位图像原子与转码。映射只把反馈纹理当 UAV 纹理送进堆，写入的降低归[采样器反馈](../../advanced/sampler-feedback/README.md)（`D12-ADV-SFB`）。

## 本目录的文件

- [design.md](design.md)：可见性与阶段的匹配、资源到绑定的映射、拒绝、翻译回调的接线、最小 LOD、绑定层级 2、设计选择。
- [reference.md](reference.md)：对照 DDI、映射函数、绑定层级 2 的规则、空描述符与内部启用特性表、日志行、单测钩子。
- [testing.md](testing.md)：映射规则与绑定层级 2 两个套件的设备、输入与核对、真实输入出处、改动编译单元的 0 警告与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 静态采样器 | 根签名里直接给出的采样器（`D3D12DDI_STATIC_SAMPLER_0100`），不占描述符堆 |
| 表内采样器 | 描述符表的 `SAMPLER` 范围给出的采样器，从采样器堆按下标取 |

其余术语见[资源访问降低（计算）](../../shaders/resource-lowering/README.md)的术语表。
