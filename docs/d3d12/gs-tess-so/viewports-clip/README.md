---
id: D12-GTS-VPCLP
title: 多视口与裁剪距离
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_draw_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_gfx_caps.h
  - mesa:src/panfrost/vulkan/panvk_clip_cull.h
---
# 多视口与裁剪距离

视口与裁剪框的个数上限、1006 的视口号与层号输出能力位，以及裁剪与剔除距离在模拟路径上的生效方式。

## 职责

- 负责：视口与裁剪框的个数上限。`D3D12_CMD_DRAW_MAX_VIEWPORTS` 为 16，即 SDK 头 `d3d12.h` 的 `D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE`。有效上限由纯函数 `d3d12_draw_viewport_limit` 按图形能力的 `multi_viewport` 与 `max_viewports` 计算：多视口未启用时为 1，启用时为 `max_viewports` 与 16 中较小的一个。命令列表的绘制状态第一次用到上限时向后端取一次图形能力并缓存；取不到时按 1 并写一次原因。
- 负责：个数超过有效上限时的截断与原因。视口与裁剪框两个入口都写一行原因（入口名、个数、上限、实际存下的个数），仅存前上限个；多视口未启用而个数大于 1 时另写一行含 `multiViewport` 的原因。
- 负责：1006 的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation`。按适配器的硬件事实与 PanVK 的几何着色器开关回答：架构号 10 且 `RK_VK_GS` 不为 `"0"` 时为真，判据与 PanVK 报 `shaderOutputViewportIndex`、`shaderOutputLayer` 相同。建设备之后与设备图形能力的同两项核对，不同时写一行原因。
- 负责：裁剪与剔除距离经 PanVK 的几何模拟路径生效（`panvk_clip_cull.h`）。本模块不另写降低；距离的固定槽与片元段的检查由 PanVK 按启用特性排出。
- 不负责：视口与裁剪框的换算、Y 翻转、缺省与刷新、脏位。归[动态状态](../../draw/dynamic-state/README.md)（`D12-DRAW-DYN`）。
- 不负责：几何着色器对象、三段编译与链接。归[几何着色器](../geometry/README.md)（`D12-GTS-GEOM`）。
- 不负责：`pfnGetCaps` 的分派与 1006 结构的其余字段。归[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）；本模块只写这一位的取值规则。
- 不负责：Vulkan 侧的模拟实现。归[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）。

步骤与理由见 [design.md](design.md)。接口、函数与日志行见 [reference.md](reference.md)。测试见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.h` | `D3D12_CMD_DRAW_MAX_VIEWPORTS` 与绘制状态里的 `viewport_limit`、两个定长数组 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c` | 两个设置入口的截断与原因行、有效上限的缓存 |
| mesa 的 `src/panfrost/d3d12/d3d12_draw_rules.h` | 纯函数 `d3d12_draw_viewport_limit` |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c`、`src/panfrost/d3d12/d3d12_caps_options.c` | 开关查询 `d3d12_caps_gs_switch_on`（`d3d12_caps.c`）与 1006 的这一位、三种依据的原因行、摘要串末尾的一项（`d3d12_caps_options.c`） |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_rules.h` | 纯函数 `d3d12_caps_gs_switch_from_text` 与 `d3d12_caps_vp_rt_index_for_adapter` |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 建设备之后的核对 `d3d12_device_check_vp_rt_index` |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_caps.h` | 图形能力的 `multi_viewport`、`max_viewports` 与两项输出位 |
| mesa 的 `src/panfrost/vulkan/panvk_clip_cull.h` | 裁剪与剔除距离的固定槽与片元段检查 |
| mesa 的 `src/panfrost/d3d12/tests/` | 逐项见 [testing.md](testing.md) |

## 本目录的文件

- [design.md](design.md)：有效上限的计算与缓存、1006 能力位的判据、裁剪与剔除距离的生效路径、设计选择。
- [reference.md](reference.md)：三个纯函数、图形能力字段、命令列表两个入口的行为、开关与日志行。
- [testing.md](testing.md)：单测名与覆盖内容、开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）
被依赖：无
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 有效上限 | 视口与裁剪框个数实际收下的上限：多视口未启用时为 1，启用时为 `max_viewports` 与 16 中较小者 |
| 多视口 | Vulkan 的 `multiViewport` 特性。启用后一次绘制可用多个视口，顶点段或几何段可用 `SV_ViewportArrayIndex` 选视口 |
| 视口号输出 | Vulkan 的 `ViewportIndex` 内建输出与能力 `MultiViewport`；输出且阶段不是几何段时另要扩展 `SPV_EXT_shader_viewport_index_layer` 与能力 `ShaderViewportIndexLayerEXT`，要内部设备启用 `shaderOutputViewportIndex` |
| 层号输出 | Vulkan 的 `Layer` 内建输出与能力 `Geometry`；输出且阶段不是几何段时另要扩展 `SPV_EXT_shader_viewport_index_layer` 与能力 `ShaderViewportIndexLayerEXT`，要内部设备启用 `shaderOutputLayer` |
| 裁剪与剔除距离 | `SV_ClipDistance` 与 `SV_CullDistance`。Mali 没有独立的裁剪单元，距离检查在片元段与固定槽上执行 |
