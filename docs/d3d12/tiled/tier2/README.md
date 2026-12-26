---
id: D12-TILE-TIER2
title: 层级 2 语义
paths:
  - mesa:src/panfrost/d3d12/d3d12_tile_residency.c
  - mesa:src/panfrost/d3d12/d3d12_nir_lower_tiled.c
  - mesa:src/panfrost/d3d12/d3d12_bind_layout.h
  - mesa:src/panfrost/d3d12/d3d12_buffer_view.c
  - mesa:src/panfrost/d3d12/d3d12_tile_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_reserved.c
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
---
# 层级 2 语义

平铺资源层级 2 要求 NULL 块读 0、着色器能查询一次访问是否全部映射（`CheckAccessFullyMapped`）并按采样逐个钳制最小 LOD。Mali 的纹理单元两者都不提供。

本模块用每份保留资源的零页与驻留表，加上着色器降级在着色器里模拟，并判定设备回答的 `TiledResourcesTier`。回答不超过 2：层级 3 的三维平铺见[三维平铺资源](../../advanced/tiled-3d/README.md)。

## 本目录的文件

- [design.md](design.md)：零页与每次提交后的清零、驻留表、辅助数组的两种编码、着色器降级的算法与保守性、层级判定、已知限制、限度。
- [reference.md](reference.md)：对外函数、驻留表表头的字段与偏移、辅助数组的位段与宏、降级的常量、判定的输入与原因串、开关、日志行。
- [platform.md](platform.md)：规范对层级 2 的要求、翻译库对带反馈读的限制、PanVK 的稀疏特性、vkd3d-proton 的判法、运行时在 11_0 设备上把层级 2 改为 1（开发板实测）。
- [testing.md](testing.md)：四个单测的相关分组与末行、探针 `-tile -tier2`、开发板验证记录。

## 职责

- 负责：驻留表的表头格式与块字节位置、表的建拆与把期望字节录进命令缓冲（`d3d12_tile_residency.c`）。
- 负责：SRV、UAV 辅助数组里的驻留表取值：纹理视图与缓冲视图两种编码、三类视图各自的 8 字节位置、上界与拒建。
- 负责：着色器降级 `d3d12_nir_lower_tiled`：带状态返回的读改写为普通读加上由驻留表计算出的状态，逐采样钳制改写为偏置或显式 LOD。
- 负责：`TiledResourcesTier` 的判定纯函数 `d3d12_tile_tier_verdict` 与适配器一侧的输入 `d3d12_caps_tiled_tier_inputs`。
- 负责：层级 2 下零页清零的条件与限度。
- 不负责：零页与驻留表随保留资源的建立与销毁、写表与清零在哪个队列入口执行，归[保留资源与平铺布局](../reserved/README.md)（`D12-TILE-RSVD`）。
- 不负责：映射表的改写与"表待写"的标记时机，归[块映射](../tile-mappings/README.md)（`D12-TILE-MAP`）。
- 不负责：1006 的回答结构与原因行的写出位置，归[加载与设备的能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）。
- 不负责：编译接入的能力核对本身，归[编译接入](../../shaders/compile-hook/README.md)（`D12-DXIL-HOOK`）；辅助数组的其余字节归[资源访问降低](../../shaders/resource-lowering/README.md)（`D12-DXIL-LOWER`）。
- 边界：归约过滤（最小值与最大值采样器）由 PanVK 的 `filterMinmaxSingleComponentFormats` 直接提供，本模块只把它作为判定的一项输入。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`，PanVK 一侧相对 `src/panfrost/vulkan/`。

| 文件 | 内容 |
|---|---|
| `d3d12_tile_residency.c`、`.h` | 驻留表：表头的结构与偏移常量、辅助数组两种编码的打包与拆包函数、纯函数、表的建拆、录进命令缓冲 |
| `d3d12_nir_lower_tiled.c`、`.h` | 着色器降级与足迹算法的 CPU 版纯函数；做法、保守性与限度写在头文件的文件头 |
| `d3d12_bind_layout.h` | 三类视图的驻留表取值在辅助数组里的字节位置（`D3D12_DXIL_BINDING_AUX_*_RESIDENCY`） |
| `d3d12_buffer_view.c` | 视图建立时写辅助数组的驻留表取值（`d3d12_bview_texture_aux`、`d3d12_bview_buffer_residency`） |
| `d3d12_tile_rules.h` | 层级判定的纯函数 `d3d12_tile_tier_verdict`、mip 尾规则表、开关的解析 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 适配器一侧的判定输入 `d3d12_caps_tiled_tier_inputs` 与 1006 的回答 `caps_tiled_resources_tier` |
| `d3d12_reserved.c` | 设备一侧的层级 `d3d12_reserved_tiled_tier`、零页清零 `d3d12_reserved_zero_pages_clear` |
| `d3d12_shader_panvk.c` | 建设备时为内部逻辑设备登记降级回调，拆布局时撤销 |
| `panvk_d3d12_shader.c` | 降级回调的登记表、能力核对放行 `SparseResidency` 与 `MinLod`、在 `vk_spirv_to_nir` 之后调用回调 |
| `tests/d3d12_tile_residency_test.c` | 驻留表、辅助数组与零页清零的单测（`D12-TILE-TIER2 (residency)`） |
| `tests/d3d12_nir_lower_tiled_test.c` | 着色器降级的单测（`D12-TILE-TIER2 (shader lowering)`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_shader.h` | 内部接口的"着色器""图形着色器"与"管线"三节（子头，只经伞头 `panvk_d3d12.h` 包含） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：无
<!-- docs-tree:deps:end -->
