---
id: D12-ADV-RT
title: 光线追踪
paths:
  - mesa:src/panfrost/d3d12/d3d12_rt_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_rtas.c
  - mesa:src/panfrost/d3d12/d3d12_query_area.c
  - mesa:src/panfrost/d3d12/d3d12_rt_state_object.c
  - mesa:src/panfrost/d3d12/d3d12_rtso_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_rays.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_rt_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_buffer_view.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_rt.c
  - mesa:src/panfrost/vulkan/panvk_vX_acceleration_structure.c
  - mesa:src/panfrost/vulkan/panvk_acceleration_structure.h
  - mesa:src/panfrost/vulkan/panvk_nir_rt.c
  - mesa:src/panfrost/vulkan/panvk_vX_rt_pipeline.c
  - mesa:src/panfrost/vulkan/panvk_rt_pipeline.h
  - mesa:src/panfrost/vulkan/panvk_rt_groups.h
  - mesa:src/panfrost/vulkan/panvk_rt_stack.h
  - mesa:src/panfrost/vulkan/panvk_nir_rt_pipeline.c
  - mesa:src/panfrost/vulkan/panvk_rt_sbt.h
  - mesa:src/panfrost/vulkan/panvk_nir_rt_calls.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_trace_rays.c
  - mesa:src/panfrost/vulkan/panvk_rt_launch.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_ray_queries.c
  - mesa:src/panfrost/vulkan/panvk_rt_tuning.h
  - mesa:src/panfrost/d3d12/d3d12_rt_batch.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/d3d12/tests/d3d12_rt_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_rtas_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_buffer_view_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_rtso_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_rt_state_object_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_rtp_probe_lib.h
  - mesa:src/panfrost/d3d12/tests/gen_rtp_probe_lib.py
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_rays_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_descriptor_heap_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_as_layout_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_rt_switch_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_rt_dispatch_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_rt_groups_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_rt_sbt_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_rt_launch_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_rt_stack_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_rt_pipeline_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_rt_calls_test.c
  - mesa/tests/d3d12probe/d3d12probe_rtas.h
  - mesa/tests/d3d12probe/d3d12probe_rq.h
  - mesa/tests/d3d12probe/d3d12probe_rtp.h
  - mesa/tests/d3d12probe/d3d12probe_rtp_dxil.h
  - tools/board/d12-apps.ps1
  - tools/d12apps/build-d12-samples.ps1
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_rt.h
  - mesa:src/panfrost/d3d12/d3d12_rt_backend.h
---
# 光线追踪

D3D12 的加速结构、内联光线查询与光线追踪管线，以及 PanVK 一侧的光线追踪管线。Mali-G610 没有光线追踪单元，BVH 的构建、遍历、光线查询与光追管线都由计算着色器里的软件代码完成，性能低于带专用硬件的显卡。

- 文档状态：层级 1.0、1.1 与 1.2 的内容都已实现；`RaytracingTier` 在后端报光追管线时回答 1.2，没有测试开关。加速结构一侧的内容是：三个命令列表入口与两项设备级查询、加速结构的 SRV、传统与增强屏障里的加速结构同步与访问位。光追管线一侧的内容是：状态对象（类型 3 的光追管线与类型 0 的集合）、七个设备核心表入口（含取标识、取着色器栈大小与读写管线栈大小四个属性入口）、`SetPipelineState1` 与 `DispatchRays` 两个命令列表入口、逐导出的 DXIL 到 SPIR-V 翻译、局部根签名、标识与栈大小。内联光线查询在 `cs_6_5`／`ps_6_5`／`vs_6_5` 里执行。PanVK 一侧的内容是：加速结构与光线查询、软件 BVH 与遍历，以及光追管线（管线对象、着色器组与着色器表、三种 `vkCmdTraceRays*` 派发、递归与可调用着色器、管线库）。`AddToStateObject` 的追加（设备核心表 115、116 两个入口）、经 `ExecuteIndirect` 的 `DispatchRays`（带计数缓冲与改根参数两种签名）、`GeometryIndex()`（`lib_6_5` 的库）、两个跳过图元的光线标志与管线配置 1。工具可视化也已实现：构建后信息 `TOOLS_VISUALIZATION` 报解码大小，拷贝模式 `VISUALIZATION_DECODE_FOR_TOOLS` 按规范的格式解码本驱动的 BVH。层级 1.2 的两项经 PanVK 的两个 Vulkan 扩展实现：不透明度微图（OMM 数组的预建、构建、拷贝、序列化与遍历时按微三角形分类）与着色器执行重排（命中对象的遍历、记录、读取与执行，重排为空操作）。

## 本目录的文件

- [design.md](design.md)：分层、BVH 格式与布局、构建的几遍、工具可视化的解码、遍历与栈、光线查询状态机、不透明度微图、命中对象、D3D12 到 Vulkan 的换算、描述符、屏障、能力与开关、Vulkan 一侧的加速结构与光线查询、D3D12 的状态对象与派发（含追加与间接派发）、PanVK 一侧的光追管线、尚未实现的功能、设计选择。
- [reference.md](reference.md)：DDI 接口、后端表与 PanVK 一侧的入口、结构字段、换算表、开关、日志行与已知限制。
- [platform.md](platform.md)：DXR 的规范条文、D3D12 运行时在开发板上的实测行为，以及 Vulkan 一侧所依据的规范条文。
- [testing.md](testing.md)：探针 `-rtas`、`-rq`、`-rtp`、`vkray` 与两个 DXR 样例的子测试、判据与记录。

## 职责

- 负责：加速结构的预建信息、构建、构建后信息、拷贝与更新；工具可视化的解码；内联光线查询在计算、像素、顶点三个阶段的执行；不透明度微图的驱动格式、链接、遍历分类与序列化；命中对象的 NIR 降低与两条调度路径；加速结构 SRV；传统与增强屏障里的加速结构位；`RaytracingTier` 的回答；D3D12 一侧的光追管线：状态对象的子对象整理与关联、逐导出的翻译、局部根签名与静态采样器、标识与栈大小四个属性入口、`AddToStateObject` 的两个入口、`SetPipelineState1`、`DispatchRays` 与经 `ExecuteIndirect` 的 `DispatchRays` 的录制；PanVK 一侧的四个扩展、BVH 格式、构建接线与软件遍历；PanVK 一侧的光追管线：管线对象、着色器组与着色器表、三种派发、递归与可调用着色器、栈大小、管线库。
- 不负责：`box16` 压缩结点、RRA 导出与真正的重排；去向见 [design.md](design.md) 的"尚未实现的功能"。
- 不负责：能力查询的分派、回答摘要与日志格式，归[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）。
- 不负责：命令列表表的装表与桩的行为，归[设备接口表](../../loading/ddi-tables/README.md)（`D12-LOAD-DDI`）。
- 不负责：描述符堆的记录格式与翻译库绑定，归[缓冲视图](../../binding/buffer-views/README.md)（`D12-BIND-BVIEW`）与[资源访问降低](../../shaders/resource-lowering/README.md)（`D12-DXIL-LOWER`）。
- 不负责：传统屏障与增强屏障的通用换算表，归[缓冲屏障](../../commands/buffer-barriers/README.md)（`D12-CMD-BBAR`）与[增强屏障](../../cmd-12x/enhanced-barriers/README.md)（`D12-X12-EBAR`）。
- 不负责：前端调用 PanVK 的约定、后端表与内部逻辑设备的启用，归[内部接口](../../backend/internal-api/README.md)（`D12-PVK-API`）与[内部设备](../../backend/device-mode/README.md)（`D12-PVK-DEV`）。
- 不负责：三角形与实例的输入数据在 Vulkan 一侧的采样，归公共 BVH 构建代码（mesa 的 `src/vulkan/runtime/bvh/leaf.comp`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_rt_rules.h` | 构建输入的核对与换算、顶点与索引格式、拷贝模式、构建后信息的目标字节数、序列化头与驱动匹配标识（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_rtas.c` | 三个命令列表入口：构建、构建后信息、拷贝 |
| mesa 的 `src/panfrost/d3d12/d3d12_query_area.c` | 预建信息与驱动匹配标识两项设备级查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_rt_state_object.c`、`.h` | 状态对象的建立、销毁与四个属性入口：整理子对象、按摘要求关联、逐导出翻译、建管线或管线库、标识与栈大小 |
| mesa 的 `src/panfrost/d3d12/d3d12_rtso_rules.h` | 建立输入的中立化、关联核对、名字拆分、缺省管线栈大小的公式（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_rays.c`、`.h` | `pfnSetPipelineState1` 与 `pfnDispatchRays` 的录制 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_rt_pipeline.c` | 后端表光追管线一节：建管线或管线库、取组句柄、取组栈大小、绑管线、设栈大小、录 `TraceRays` |
| mesa 的 `src/panfrost/d3d12/d3d12_buffer_view.c` | 加速结构 SRV |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c`、`src/panfrost/d3d12/d3d12_caps.c` | 1006 的 `RaytracingTier` 回答与原因行（`d3d12_caps_options.c`）；1095 `caps_options_0118`（`d3d12_caps.c`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_rt.c` | 后端表"光线追踪"一节的 PanVK 一侧 |
| mesa 的 `src/panfrost/vulkan/bvh/` | BVH 格式头与几何表、构建推常量的接口与编码、头部、拷贝、更新与可视化解码五份计算着色器 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_acceleration_structure.c`、`panvk_acceleration_structure.h` | 接公共构建：布局函数、构建操作表、四个命令钩子、四个拷贝入口与两个查询 |
| mesa 的 `src/panfrost/vulkan/panvk_nir_rt.c`、`.h` | 软件遍历：包围盒求交、三角形的水密求交、实例进入、遍历循环与栈 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_rt_pipeline.c`、`panvk_rt_pipeline.h`、`panvk_rt_groups.h`、`panvk_rt_stack.h` | 光追管线的对象、着色器组与句柄、路径选择、整管线编译、管线库、栈大小与每线程 TLS |
| mesa 的 `src/panfrost/vulkan/panvk_nir_rt_pipeline.c`、`panvk_rt_sbt.h` | 单体路径的 NIR 生成、着色器表的寻址 |
| mesa 的 `src/panfrost/vulkan/panvk_nir_rt_calls.c`、`.h` | 循环调度路径的切分、段号与栈 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_trace_rays.c`、`panvk_rt_launch.h` | 三种派发、间接派发的换算着色器与屏障、动态栈大小 |
| mesa 的 `src/panfrost/vulkan/panvk_nir_lower_ray_queries.c` | 光线查询状态机的降低与 `RK_VK_RT` 开关的判定 |
| mesa 的 `src/panfrost/vulkan/panvk_rt_tuning.h` | 四个 PanVK 调优旋钮的解析、缺省值与依据、构建取法（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_rt_batch.h` | 批量合并的待建批：能否追加的判定与 `RK_D3D12_RT_BATCH` 的解析（纯函数） |
| mesa 的 `src/panfrost/vulkan/panvk_vX_physical_device.c` | 四个扩展、特性与属性的回答 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_rt_rules_test.c`、`d3d12_cmd_rtas_test.c`、`d3d12_buffer_view_test.c`、`d3d12_rtso_rules_test.c`、`d3d12_rt_state_object_test.c`（探针光追库的容器全文在 `d3d12_rtp_probe_lib.h`，由 `gen_rtp_probe_lib.py` 生成）、`d3d12_cmd_rays_test.c`、`d3d12_shader_dxil_test.c`、`d3d12_descriptor_heap_test.c`、`src/panfrost/vulkan/tests/panvk_as_layout_test.c`、`panvk_rt_switch_test.c`、`panvk_rt_dispatch_test.c`、`panvk_rt_groups_test.c`、`panvk_rt_sbt_test.c`、`panvk_rt_launch_test.c`、`panvk_rt_stack_test.c`、`panvk_nir_rt_pipeline_test.c`、`panvk_nir_rt_calls_test.c` | 单测 |
| `mesa/tests/d3d12probe/d3d12probe_rtas.h`、`d3d12probe_rq.h`、`d3d12probe_rtp.h`、`d3d12probe_rtp_dxil.h`、`hlsl/rtp_lib.hlsl` | 探针 `-rtas`、`-rq` 与 `-rtp` |
| `tools/board/d12-apps.ps1`、`tools/d12apps/build-d12-samples.ps1` | 两个 DXR 样例 `dxr-hello-world` 与 `dxr-simple-lighting` 的构建与在开发板上运行 |
| `mesa/tests/vkray/` | 探针 `vkray`（Vulkan 一侧的独立程序） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_rt.h` | 内部接口的"光线追踪"与"光追管线"两节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_rt_build_sizes`、`panvk_d3d12_internal_rt_omm_build_sizes` |
| mesa 的 `src/panfrost/d3d12/d3d12_rt_backend.h` | 设备后端表的 rt 子表 `struct d3d12_rt_backend`：本模块的 `cmd_bind_rt_pipeline`、`cmd_rt_build`、`cmd_rt_copy`、`cmd_rt_omm_build`、`cmd_rt_postbuild_info`、`cmd_set_rt_stack_size`等 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
