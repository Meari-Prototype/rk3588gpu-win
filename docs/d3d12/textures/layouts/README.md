---
id: D12-TEX-LAYT
title: 纹理布局
paths:
  - mesa:src/panfrost/d3d12/d3d12_texture_rules.h
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_texture.h
---
# 纹理布局

建图像参数、允许的布局类别、对齐与分配信息的合成、子资源下标。

## 职责

- 负责：把纹理描述换算成建图像参数（类型、pipe 格式、宽高、深或层、mip、采样数、用途位、建立标志位、可转换格式表），交给 PanVK 建图像。
- 负责：按放置方式与堆的 CPU 属性挑允许的布局类别（线性、u-interleaved、AFBC 的掩码）。
- 负责：按运行时的 `AlignmentRestriction` 与 mip 0 的字节数回答分配对齐，并把各放置方式查询出的最大图像大小按对齐取整、合成分配信息。
- 负责：子资源下标的合成与分解（mip、层、平面三个维度）。
- 不负责：修饰符、平面数与各子资源偏移的算法。这些由 PanVK 决定，本模块只交出参数、读回结果。
- 不负责：图像查询与建立的入口、五个资源查询的接线，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）。
- 不负责：行主序描述的行距与片距约束、CPU 可见堆上线性纹理的规则，归[CPU 访问纹理](../texture-cpu-access/README.md)（`D12-TEX-TCPU`）。
- 不负责：多重采样的采样数与质量档、放置与别名、AFBC 头部区间，归本中模块的其余小模块。

规则见 [design.md](design.md)，接口与常量见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。本模块是一组纯函数，全部在头文件里（header-only，`static inline`）：不分配内存、不写日志、不加锁，只依赖 DDI 头与 `d3d12_format.h`、`d3d12_texture_rules.h` 的回答，x64 档在电脑上单测。

| 文件 | 内容 |
|---|---|
| `d3d12_layout_rules.h` | `struct d3d12_image_params` 与四组常量；`d3d12_layout_rules_image_params`、`_layout_mask`、`_alloc_masks`、`_alignment`、`_alloc_info`、`_subresource_index`、`_subresource_split` |
| `tests/d3d12_layout_rules_test.c` | 纯函数的单测（`D12-TEX-LAYT (rules)`） |
| `tests/d3d12_texture_test.c` | 分配信息查询的用例（三种放置方式的掩码、对齐的五档、子资源下标），`D12-TEX-TRES (object)` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_texture.h` | 内部接口的"纹理"一节（子头，只经伞头 `panvk_d3d12.h` 包含） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-LAYT` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：建图像参数、布局类别、对齐与分配信息、子资源下标的规则与设计选择。
- [reference.md](reference.md)：纯函数的接口、常量与调用方。
- [testing.md](testing.md)：单测的输入、用例与开发板上要看的行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
