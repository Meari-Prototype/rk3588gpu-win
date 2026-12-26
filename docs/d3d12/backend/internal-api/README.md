---
id: D12-PVK-API
title: 内部接口
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_memory.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_bind.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cmd.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_texture.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_present.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cache.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_sparse.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_rt.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_bind.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_memory.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_queue.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_image.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_view.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_present.c
  - mesa:src/panfrost/d3d12/d3d12_present_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_test.cpp
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_api_coverage.py
  - mesa:src/panfrost/d3d12/tests/meson.build
---
# 内部接口

D3D12 前端可以调用的 PanVK 函数，以及每一节的调用规则与只读约定。

## 职责

- 负责：伞头 `src/panfrost/vulkan/panvk_d3d12.h` 与它包含的 12 个子头 `panvk_d3d12_api_*.h` 的内容与规则。D3D12 前端与 PanVK 在同一份 DLL 里，两侧之间经过这个头文件调用，前端不引用 PanVK 的内部头。
- 负责：把函数分节。一节对应一个模块文档，节内先写这一节的调用规则，再写这一节声明的函数。各模块在自己的节里加函数，不改别人的节。各节与对应的模块文档见 [reference.md](reference.md) 的"节的划分"。
- 负责：两侧共用的结构只在一处定义。`struct panvk_d3d12_gpu_info` 由 PanVK 一侧填写、由 D3D12 前端按字段名取用，两侧包含同一个头文件。
- 负责：后端表的新项与对应的 PanVK 入口同批加入。深度范围测试的两个界限经后端表的 `cmd_set_depth_bounds` 交进命令缓冲，PanVK 一侧由绘制一节的 `panvk_d3d12_internal_cmd_set_depth_bounds` 经 `vk_common_CmdSetDepthBounds` 写动态状态；采样器反馈的转码复用命令一节的推常量与派发入口，不另加接口。
- 负责：声明与实现一致。头文件只声明已经实现的函数；实现文件与调用方都包含它，签名不一致时编译期报错。
- 负责：头文件自成一体。伞头包含 `panvk_d3d12_core.h`、`stdbool.h`、`stddef.h`、`stdint.h`、`vulkan/vulkan_core.h`（取 `VkResult` 与 Vulkan 的句柄、枚举等类型）与 12 个子头，子头不含任何头、只经伞头包含，PanVK 的对象按标记前置声明，因此 C 与 C++ 都能单独包含伞头。
- 不负责：这些函数怎么实现。内部实例、内部物理设备、内部逻辑设备的建立与销毁归[内部设备](../device-mode/README.md)（`D12-PVK-DEV`）；SPIR-V 到 Mali 二进制的编译归[编译接入](../../shaders/compile-hook/README.md)（`D12-DXIL-HOOK`）。
- 不负责：`VkResult` 折算成 `HRESULT`。折算在 D3D12 前端进行，规则见[设备创建与销毁的参考](../../loading/device/reference.md)与 [design.md](design.md) 的"返回码"一节。
- 不负责：Vulkan 程序可用的 PanVK 接口。那是 Vulkan 驱动自己的入口表，与本节无关。

## 代码位置

| 内容 | 位置 |
|---|---|
| 内部接口伞头：分节总表、全局规则、前置声明，按次序包含各节的子头 | mesa 的 `src/panfrost/vulkan/panvk_d3d12.h` |
| 各节的声明：每一节的规则、入口与 GPU 参数结构（一节或相邻几节一个子头，共 12 个） | mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_*.h`，对照见 [reference.md](reference.md) 的"节的划分" |
| PanVK 核心也要用的两块（间接执行补丁表、强制采样数的纯函数），由 `panvk_d3d12.h` 包含 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_core.h` |
| 绑定一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_bind.c` |
| 着色器一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader.c` |
| 图形着色器一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` |
| 设备一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` |
| 内存一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c` |
| 队列一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_queue.c` |
| 命令一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_cmd.c` |
| 命令一节单独编译的入口：绑定计算着色器、记下强制采样数 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_cmd_shader.c` |
| 绘制一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_draw.c` 与 `src/panfrost/vulkan/panvk_d3d12_draw_shader.c` |
| 纹理一节的实现 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_image.c` 与 `src/panfrost/vulkan/panvk_d3d12_view.c` |
| 呈现一节的实现：图像的 blit | mesa 的 `src/panfrost/vulkan/panvk_d3d12_present.c` |
| 呈现一节 blit 的调用方：后端表的换算 | mesa 的 `src/panfrost/d3d12/d3d12_present_panvk.c` |
| 设备一节的调用方：D3D12 设备的四步与它们的逆操作 | mesa 的 `src/panfrost/d3d12/d3d12_device_panvk.c` |
| 头文件单独包含的用例（C 与 C++ 各一个源文件） | mesa 的 `src/panfrost/d3d12/tests/d3d12_panvk_api_test.c`、`src/panfrost/d3d12/tests/d3d12_panvk_api_test.cpp` |
| 两份 `api` 结构的覆盖检查与没有装进 `api` 结构的入口名单 | mesa 的 `src/panfrost/d3d12/tests/d3d12_panvk_api_coverage.py` |
| 上面这些用例的登记 | mesa 的 `src/panfrost/d3d12/tests/meson.build` |

- 表中路径相对 mesa 源码树的根目录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）、[Vulkan 设备与内存](../../../vulkan/device-memory/README.md)（`VK-DEV`）
被依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[队列与同步](../../queues/README.md)（`D12-QUE`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：为什么把两侧的约定收在一个头文件里、分节的规则、绑定一节的规则、队列一节的规则、命令一节的规则、绘制一节的规则、纹理一节的规则、呈现一节的规则、只读约定、返回码与日志的分工、头文件为什么自成一体、一处定义与签名核对的做法，以及当前实现的限制。
- [reference.md](reference.md)：节的划分表、各节接口的调用条件与所有权，GPU 参数结构的字段，返回码折算的规则，以及 blit 的七行日志。
- [testing.md](testing.md)：电脑上的检查、头文件单独包含的两条编译命令，以及验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 内部接口 | 本模块规定的这一组函数：D3D12 前端可以调用，PanVK 一侧实现，两侧共用 `panvk_d3d12.h` 这一份声明。 |
| 节 | 头文件里按模块文档划出的一段：先写这一节的调用规则，再写这一节声明的函数。 |
| 只读使用 | 调用方可以读 PanVK 对象的字段，不改这些字段，也不改 PanVK 现有函数的行为。 |
| 内部入口 | 函数名以 `panvk_d3d12_internal_` 开头的入口，与 Vulkan 的 ICD 入口区分。 |
| GPU 参数结构 | `struct panvk_d3d12_gpu_info`：GPU 号、变体号、计算核心掩码、L2 切片数与 GPU 地址位数，由内核报告的取值填成。 |
