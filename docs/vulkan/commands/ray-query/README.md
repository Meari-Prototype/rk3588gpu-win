---
id: VK-CMD-RAYQ
title: 加速结构与光线查询
paths:
  - mesa:src/panfrost/vulkan/panvk_vX_acceleration_structure.c
  - mesa:src/panfrost/vulkan/panvk_acceleration_structure.h
  - mesa:src/panfrost/vulkan/panvk_nir_rt.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_ray_queries.c
  - mesa:src/panfrost/vulkan/panvk_vX_rt_pipeline.c
  - mesa:src/panfrost/vulkan/panvk_rt_pipeline.h
  - mesa:src/panfrost/vulkan/panvk_rt_groups.h
  - mesa:src/panfrost/vulkan/panvk_rt_stack.h
  - mesa:src/panfrost/vulkan/panvk_nir_rt_pipeline.c
  - mesa:src/panfrost/vulkan/panvk_rt_sbt.h
  - mesa:src/panfrost/vulkan/panvk_nir_rt_calls.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_trace_rays.c
  - mesa:src/panfrost/vulkan/panvk_rt_launch.h
  - mesa:src/panfrost/vulkan/panvk_rt_tuning.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa/tests/vkray/vkray.c
  - mesa/tests/vkray/vkray_perf.h
---
# 加速结构与光线查询

VK_KHR_acceleration_structure 与 VK_KHR_ray_query：在计算着色器里构建 BVH，着色器里软件遍历与求交，D3D12 光线追踪也用它。

- 本文件只写本模块的边界与入口。BVH 格式、遍历、换算、开关与测试的完整内容写在[光线追踪](../../../d3d12/advanced/raytracing/README.md)（`D12-ADV-RT`），下表按主题指向它的小节。

## 职责

- 负责：`VK_KHR_acceleration_structure`：接 mesa 公共 BVH 构建的布局函数、构建操作表、四个命令钩子与拷贝入口；本驱动自己的 BVH 格式头、几何表与五份计算着色器（构建、头部、拷贝、更新、可视化解码）。
- 负责：`VK_KHR_ray_query`：着色器里的软件遍历，即包围盒求交、三角形的水密求交、实例进入、遍历循环与栈；光线查询状态机降到这段环路的做法也在这里。
- 负责：`VK_KHR_ray_tracing_pipeline` 的光追管线：管线对象与着色器组、单体与循环调度两条编译路径、着色器表的寻址、栈大小与容量、直接与间接派发的换算、管线库。
- 负责：这组扩展、特性与属性的回答：架构 10 及以上且 `RK_VK_RT` 打开时才报。
- 不负责：D3D12 一侧的 DDI、状态对象与派发，虽然写在同一份文档里，但它们属 D3D12 光线追踪的 D3D12 各节。
- 不负责：BVH 的公共结点格式与叶结点着色器，归 mesa 的 `src/vulkan/runtime/bvh/`。
- 不负责：NIR 之后的 Mali 着色器编译，归[用户态公共层 › Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）。
- 不负责：设备、内存与描述符，归[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）。

## 代码位置

代码在 mesa 源码树（`rk3588gpu` 分支）的 `src/panfrost/vulkan/`；探针在仓库的 `mesa/tests/vkray/`。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/bvh/` | BVH 的格式头、几何表与五份计算着色器：构建、头部、拷贝、更新、可视化解码 |
| `src/panfrost/vulkan/panvk_vX_acceleration_structure.c`、`panvk_acceleration_structure.h` | 接公共构建：布局函数、构建操作表、四个命令钩子、四个拷贝入口（克隆、压缩、序列化到内存、内存反序列化）与一个只供 D3D12 一侧用的解码入口 `accel_struct_decode` |
| `src/panfrost/vulkan/panvk_nir_rt.c`、`.h` | 软件遍历：包围盒求交、三角形的水密求交、实例进入、遍历循环与栈 |
| `src/panfrost/vulkan/panvk_nir_lower_ray_queries.c` | 光线查询状态机的降低与 `RK_VK_RT` 的判定 |
| `src/panfrost/vulkan/panvk_vX_rt_pipeline.c`、`panvk_rt_pipeline.h`、`panvk_rt_groups.h`、`panvk_rt_stack.h` | 光追管线的对象、着色器组与句柄、两条编译路径、栈大小 |
| `src/panfrost/vulkan/panvk_nir_rt_pipeline.c`、`panvk_rt_sbt.h` | 单体路径的 NIR 生成、着色器表的寻址 |
| `src/panfrost/vulkan/panvk_nir_rt_calls.c`、`.h` | 循环调度路径的切分、段号与栈 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_trace_rays.c`、`panvk_rt_launch.h` | 三种派发与间接派发的换算着色器、屏障与动态栈大小 |
| `src/panfrost/vulkan/panvk_rt_tuning.h` | 四个调优旋钮的解析、缺省值与依据 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 扩展、特性与属性的回答 |
| `mesa/tests/vkray/vkray.c`、`mesa/tests/vkray/vkray_perf.h` 与同目录的着色器 | 探针 `vkray`：能力、布局、构建、光线查询与光追管线 |

- 来源与许可：按 MIT 新写。

## 设计

不在此重复，按主题指向光线追踪文档的对应小节。

| 主题 | 在哪里 |
|---|---|
| BVH 的格式、三类叶结点、结点号与大小的算式 | [光线追踪 › BVH 格式与布局](../../../d3d12/advanced/raytracing/design.md#BVH%20格式与布局) |
| 构建的几遍、更新、拷贝与可视化解码 | [光线追踪 › 构建的几遍](../../../d3d12/advanced/raytracing/design.md#构建的几遍) |
| 遍历、按结点类型分派与栈 | [光线追踪 › 遍历与栈](../../../d3d12/advanced/raytracing/design.md#遍历与栈) |
| 光线查询状态机怎样落到软件环路 | [光线追踪 › 光线查询状态机落到软件代码](../../../d3d12/advanced/raytracing/design.md#光线查询状态机落到软件代码) |
| PanVK 一侧的入口、接公共构建与降低 | [光线追踪 › D12-ADV-RT-PANVK Vulkan 一侧](../../../d3d12/advanced/raytracing/design.md#D12-ADV-RT-PANVK%20Vulkan%20一侧) |
| 光追管线：着色器组、两条编译路径、着色器表与派发 | [光线追踪 › D12-ADV-RT-RTP 光追管线](../../../d3d12/advanced/raytracing/design.md#D12-ADV-RT-RTP%20光追管线) |
| 扩展、特性与属性的取值 | [光线追踪 › Vulkan 一侧的取值](../../../d3d12/advanced/raytracing/reference.md#Vulkan%20一侧的取值) |
| 已知限制与尚未实现的功能 | [光线追踪 › 已知限制](../../../d3d12/advanced/raytracing/reference.md#已知限制)、[光线追踪 › 尚未实现的功能](../../../d3d12/advanced/raytracing/design.md#尚未实现的功能) |

## 接口与开关

| 名称 | 类别 | 取值与缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `RK_VK_RT` | 进程的环境变量 | `0` 关闭整组光追能力；缺省与其余取值打开 | PanVK 建设备与报能力时读取 | 为 `0` 时 `VK_KHR_acceleration_structure`、`VK_KHR_ray_query` 与光追管线都不报，D3D12 一侧的层级同时回答 0 |
| `RK_VK_RT_STACK` | 进程的环境变量 | `<光追管线>,<光线查询>`，各取 `private` 等栈排布 | 编译着色器时读取 | 决定遍历与光追着色器的栈排布 |
| `RK_VK_RT_SWIZZLE`、`RK_VK_RT_BOX16`、`RK_VK_RT_BUILD` | 进程的环境变量 | 见参考的开关一节 | 编译着色器与构建时读取 | 着色器表的小块排布、`box16` 编码与两层构建算法的取法 |

取值与日志行的原文见[光线追踪 › 开关](../../../d3d12/advanced/raytracing/reference.md#开关)。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L3 | `vkray` | 四十项：能力、布局、构建、九遍计算、光线查询、拷贝、序列化、更新 | `vkray.exe -strict` |
| L3 | `vkray -only rtp` | 光追管线二十项：属性、编译、派发与栈 | `vkray.exe -strict -only rtp` |
| L3 | 同一份代码经 D3D12 一侧 | 加速结构、光线查询与光追管线的 D3D12 入口走上述实现 | `d3d12probe.exe -rtas`、`-rq`、`-rtp` |

判据与记录见[光线追踪的测试](../../../d3d12/advanced/raytracing/testing.md)。`RK_VK_RT` 为 `0` 时，`vkray -only rtp` 的四十项记 `SKIP`，末行 `RESULT pass=0 fail=0 skip=40 exit=0 device=""`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责与边界、代码位置、验证入口。详细设计与外部规则在[光线追踪](../../../d3d12/advanced/raytracing/README.md)（`D12-ADV-RT`）。
