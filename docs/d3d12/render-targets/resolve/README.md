---
id: D12-RT-RSLV
title: 多重采样解析
paths:
  - mesa:src/panfrost/d3d12/d3d12_resolve_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_resolve.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_draw_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
---
# 多重采样解析

把多重采样纹理的一个子资源（或其中一个矩形）按平均、最小或最大合成一个样本，写进单采样纹理；方式为解压（`DECOMPRESS`）时按原地不录或图像拷贝处理；方式为采样器反馈的编码与解码（4、5）时经内部计算着色器把反馈图与 `R8_UINT` 纹理或缓冲互相转码。

## 职责与边界

- 管：命令列表表的 `pfnResourceResolveSubresource`（下标 14）与 `pfnResourceResolveSubresourceRegion`（下标 54）；请求的判定、拒绝与路径的分派（纯函数头 `d3d12_resolve_rules.h`）；方式 4、5 的转码计划与逐趟派发；后端表"绘制"一节的 `cmd_resolve_image` 一项及其换算；PanVK 一侧的入口 `panvk_d3d12_internal_cmd_resolve_image`。
- 不管：命令列表表的 `pfnBlt` 的解析分路（归[呈现的 DXGI DDI](../../present/dxgi-ddi/README.md)：它的判定在 `d3d12_present_rules.h`，与本模块共用后端项 `cmd_resolve_image`）；`DECOMPRESS` 非原地一路录的图像拷贝（经后端表的 `cmd_copy_image`，归[纹理拷贝](../../draw/texture-copy/README.md)）；渲染通道的开与结束（归[渲染通道推断](../pass-inference/README.md)，解析经公共解析录在通道之外）；采样器反馈的编码、写入与格式能力（归[采样器反馈](../../advanced/sampler-feedback/README.md)），本模块只按它的规则派发转码。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_resolve_rules.h` | 请求与计划的结构、判定次序、拒绝原因的短语 |
| `src/panfrost/d3d12/d3d12_cmd_resolve.c`、`.h` | 两个表项：解引用、日志与调后端表 |
| `src/panfrost/d3d12/d3d12_cmd_backend.h`、`d3d12_draw_types.h` | 后端表 cmd 子表的 `cmd_resolve_image`（`d3d12_cmd_backend.h`）与前端结构 `struct d3d12_draw_image_resolve`（`d3d12_draw_types.h`） |
| `src/panfrost/d3d12/d3d12_draw_panvk.c` | 转接 `d3d12_panvk_cmd_resolve_image`：换成 `VkResolveImageInfo2` |
| `src/panfrost/vulkan/panvk_d3d12_draw.c` | PanVK 一侧的 `panvk_d3d12_internal_cmd_resolve_image`：核对参数后经分发表录 `CmdResolveImage2` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_draw.h` | 内部接口的"绘制"一节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_cmd_resolve_image` |

## 本目录的文件

- [design.md](design.md)：分层、方式的分派、判定次序、格式族与 sRGB 两个方向、整数与模板不取平均、设计选择。
- [reference.md](reference.md)：两个表项、后端项与前端结构的字段、PanVK 入口的调用条件、日志行。
- [testing.md](testing.md)：三组单测的覆盖面与命令、上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
<!-- docs-tree:deps:end -->
