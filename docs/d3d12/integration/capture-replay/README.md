---
id: D12-INTG-TOOL
title: 抓帧与回放的驱动支持
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_comment.c
  - mesa:src/panfrost/d3d12/d3d12_shader_comment.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/panfrost/d3d12/d3d12_resource.c
  - mesa:src/panfrost/d3d12/d3d12_heap_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_va_replay.h
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_memory_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_app_state.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_core_ver.c
  - mesa:src/panfrost/d3d12/d3d12_query_area.c
  - mesa/tests/d3d12probe/d3d12probe_tools.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_comment_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_heap_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_device_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_rtas_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_va_replay_test.c
---
# 抓帧与回放的驱动支持

PIX 一类工具在抓帧与回放时向驱动要的三项支持：着色器注释、按 GPU 地址重建资源、应用特定驱动状态。驱动报 DDI 0110～0118 九档，0113 档起的核心表带应用特定驱动状态的三项入口。三项均已实现。

## 职责

- 负责：设备核心表第 83 项的着色器注释入口 `pfnRetrieveShaderComment`。按两次调用约定交出管线状态各段的散列、PanVK 可执行文件的统计与（打开开关时的）反汇编；文本格式与拒绝的返回值见 [reference.md](reference.md)。
- 负责：着色器注释的反汇编开关 `RK_D3D12_SHADER_ASM`。`OpenAdapter12` 读一次，建管线状态时由桥读快照、经 PanVK 编译入口的 `capture_ir` 参数决定要不要捕获内部表示；未打开时建管线的标志与之前相同。
- 负责：按 GPU 地址重建资源的回答。能力 1087 的 `RecreateAtTier` 报 1（`TIER_1`）；建设备时把运行时的 `pReserveRanges` 按 64 KiB 取整、按地址堆裁剪并合并，再交给 PanVK 的地址分配器移进预留池；资源描述的 `CreateAtVirtualAddress` 非 0 时，堆与缓冲建在这个地址上，放置缓冲核对"堆的地址加偏移"，纹理写原因并回 `E_INVALIDARG`。
- 负责：应用特定驱动状态。能力 1094 报 `Supported=TRUE`；0113 档核心表第 125～127 项交出 48 字节的固定数据块（驱动匹配标识头加不透明部分）与建设备时定下的状态；建设备时经适配器回调 `pfnQueryAdapterInfoCb2` 取回放工具交回的数据块，判定"采用""忽略"或"没有交来"；`pfnCheckDriverMatchingIdentifier` 对数据类型 1 按本驱动数据块的匹配标识回答。
- 不负责：管线状态本身的建立、各段的编译与缓存，归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)与[计算管线](../../shaders/compute-pso/README.md)。
- 不负责：GPU 地址分配器的容纳判定、预留范围的取整、裁剪与合并，归[GPU 地址](../../memory/gpu-va/README.md)与[内部设备](../../backend/device-mode/README.md)。本模块只把运行时的要求交下去。
- 不负责：DDI 版本的选择与各档核心表的转换，归[版本协商](../../loading/versions/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 着色器注释入口、两次调用约定、文本拼装与拒绝 | mesa 的 `src/panfrost/d3d12/d3d12_shader_comment.c`、`d3d12_shader_comment.h` |
| 第 83 项装表 | mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` |
| 后端表的 `pipeline_describe` 与转接（前端段表换算成 PanVK 的同形结构） | mesa 的 `src/panfrost/d3d12/d3d12_device_panvk.c`、`d3d12_shader_backend.h` |
| 读反汇编快照、经 `capture_ir` 传给 PanVK 的两个编译入口 | mesa 的 `src/panfrost/d3d12/d3d12_shader_panvk.c` |
| 逐段取可执行文件统计与反汇编；按 `capture_ir` 带捕获标志 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader.c`、`panvk_d3d12_gfx_shader.c`、`panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） |
| 反汇编开关的读取与进程内快照 | mesa 的 `src/panfrost/d3d12/d3d12_shader_comment.c` 与 `d3d12_adapter.c` |
| 按给定地址建堆与放置缓冲的判定次序、非缓冲资源的拒绝 | mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c`、`d3d12_heap.c`（`d3d12_heap_create_at_check` 的调用与按地址导入）、`d3d12_resource.c`（放置缓冲的地址核对）、`d3d12_heap_rules.h` |
| 能力 1087 的 `RecreateAtTier=1` | mesa 的 `src/panfrost/d3d12/d3d12_caps.c` |
| 建设备时预留范围的取整、裁剪与合并 | mesa 的 `src/panfrost/d3d12/d3d12_resource_rules.h`（`d3d12_resource_merge_reserved_ranges`）与 `d3d12_device.c` |
| 预留范围移进 PanVK 的预留池、按给定地址取址 | mesa 的 `src/panfrost/vulkan/panvk_va_replay.h`、`panvk_device.h`、`panvk_d3d12_device.c` |
| 后端表的 `memory_import_at` 与转接 | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`（主表）、`d3d12_memory_panvk.c`、`d3d12_device_panvk.c` |
| 应用特定驱动状态的数据块、状态判定与匹配标识判定（纯函数） | mesa 的 `src/panfrost/d3d12/d3d12_app_state.h` |
| 0113 档的三项入口 | mesa 的 `src/panfrost/d3d12/d3d12_ddi_core_ver.c` |
| 建设备时取回放工具交回的数据块 | mesa 的 `src/panfrost/d3d12/d3d12_device.c`（`d3d12_device_fetch_app_state`），由 `d3d12_device_panvk.c` 建 kmod 设备那一步调用 |
| 能力 1094 | mesa 的 `src/panfrost/d3d12/d3d12_caps.c` |
| 数据类型 1 的驱动匹配标识 | mesa 的 `src/panfrost/d3d12/d3d12_query_area.c` |
| 探针的 `-tools` 组 | mesa 的 `tests/d3d12probe/d3d12probe_tools.h` |
| 单测 | mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_comment_test.c`、`d3d12_ddi_tables_test.c`、`d3d12_caps_test.c`、`d3d12_resource_test.c`、`d3d12_resource_rules_test.c`、`d3d12_heap_test.c`、`d3d12_device_test.c`、`d3d12_cmd_rtas_test.c`，以及 PanVK 的 `src/panfrost/vulkan/tests/panvk_va_replay_test.c` |

## 本目录的文件

- [design.md](design.md)：着色器注释的两次调用约定、文本内容与开关；应用特定驱动状态的数据块与状态判定；按 GPU 地址重建的两本账、预留范围的处理与按给定地址的建立路径；设计选择。
- [reference.md](reference.md)：入口的签名与返回值、文本格式、开关的取值、后端表一项、数据块的字节、能力与状态码、日志行。
- [platform.md](platform.md)：外部规则：着色器注释在 DDI 表里的位置与用途、按 GPU 地址重建的 DDI 版本门槛与地址预留要求、应用特定驱动状态的 DDI 0113 入口与 1094。
- [testing.md](testing.md)：单测的组名、电脑上的探针结果（WARP）、上板时要核对的项与命令、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->
