---
id: D12-CMD-HOOK
title: 命令缓冲接入
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cmd.h
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_panvk_cases.c
---
# 命令缓冲接入

命令缓冲接入：一个 D3D12 命令分配器对应的 PanVK 命令池、命令缓冲的取用与结束，以及录进命令缓冲的全局屏障、缓冲拷贝、缓冲更新与缓冲填充。

## 职责

- 负责：一个 D3D12 命令分配器对应的 PanVK 命令池的建立、复位与销毁；命令缓冲从池里取用（含复用句柄）与结束。命令缓冲属于池，池的复位与销毁是命令缓冲仅有的两个回收点。
- 负责：录进命令缓冲的十一个入口：全局屏障（一条 `VkMemoryBarrier2`）、缓冲拷贝、缓冲更新、缓冲填充、"复位一个查询再写时间戳"、查询的开始与结束、查询结果复制（按调用方给的步长、64 位、等待）、计算着色器绑定、直接派发与间接派发；另负责查询池的建立、主机复位与销毁（三种查询类型，规则见[内部接口的参考](../../backend/internal-api/reference.md)）。接口声明与分节规则归[内部接口](../../backend/internal-api/README.md)（`D12-PVK-API`），实现见本目录 [design.md](design.md)。
- 不负责：D3D12 的命令池、录制器与命令列表对象本身，归[命令分配器](../allocators/README.md)（`D12-CMD-ALLOC`）与[命令列表](../command-lists/README.md)（`D12-CMD-LIST`）。
- 不负责：把命令缓冲交给 GPU 执行，归[提交](../../queues/submission/README.md)（`D12-QUE-SUB`）。
- 不负责：D3D12 资源屏障到阶段与访问掩码的换算与合成，归[缓冲与全局屏障](../buffer-barriers/README.md)（`D12-CMD-BBAR`）；拷贝与立即写入的越界判定与取值规则，归[缓冲拷贝与立即写入](../buffer-copy/README.md)（`D12-CMD-BCOPY`）。
- 不负责：D3D12 查询堆对象与它的建立参数校验、时间戳的 `EndQuery`/`ResolveQueryData` 命令入口，归[时间戳查询](../timestamp-queries/README.md)（`D12-CMD-TSQ`）；派发的管线状态核对与根参数上传，归[派发](../dispatch/README.md)（`D12-CMD-DISP`）。
- 不负责：PanVK 命令池、命令缓冲、查询池与着色器自身的实现（`libpanvk` 的源文件与 Vulkan 公共运行时）。本模块全部经内部逻辑设备的分发表调用它们，不读写 PanVK 对象的字段。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_cmd.c` | PanVK 一侧的命令池、命令缓冲与查询池：建立与销毁池、命令池的复位、查询池的主机复位；取用与结束命令缓冲；录制屏障、拷贝、更新、填充、时间戳、查询的开始与结束与查询结果复制；直接派发与间接派发 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_cmd_shader.c` | PanVK 一侧的绑定计算着色器入口：经设备的 `shader_ops` 把着色器记进命令缓冲的计算状态；要读 `struct panvk_shader` 的布局，与 `panvk_d3d12_shader.c` 同一份按 `PAN_ARCH` 编译的静态库 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_cmd.h`） | "命令"一节的声明与调用规则（`D12-PVK-API`） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h`、`d3d12_device_backend.h` | 设备后端表的"命令"十九项：录制各项在 cmd 子表，查询池三项与本节总说明在主表（前端只经这张表调用） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_panvk.c` | 后端表十九项的实现：只做类型转换与返回码折算，随后调上面十九个入口；阶段与访问常量对 Vulkan 位的编译期断言在这里 |
| mesa 的 `src/panfrost/d3d12/d3d12_device_panvk.c` | 后端表十九项的原型与表项 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | `panvk_d3d12_cmd.c` 与 `d3d12_cmd_panvk.c` 编进 `libd3d12_panvk_dev` 静态库、`panvk_d3d12_cmd_shader.c` 编进 `-DPAN_ARCH=10` 的 `d3d12_panvk_dev_shader`（父级）；命令用例编进 `D12-PVK-DEV` 用例（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_panvk_cases.c` | 内部逻辑设备上的命令池、命令缓冲、查询池与派发用例，与经后端表（真的 PanVK 表与假后端）的十九项用例（`D12-PVK-DEV`） |

## 本目录的文件

- [design.md](design.md)：命令池与命令缓冲的归属模型、池的建立参数、句柄与掩码的传递、时间戳与查询池、绑定计算着色器与派发、取值约束与拒绝、与队列一节的分工、设计选择。
- [reference.md](reference.md)：PanVK 一侧二十个入口、设备后端表的命令十九项、阶段与访问常量、拒绝与日志行。
- [testing.md](testing.md)：电脑上的单测（`D12-PVK-DEV` 的用例）与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
