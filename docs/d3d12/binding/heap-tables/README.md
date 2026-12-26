---
id: D12-BIND-HTAB
title: 硬件资源表接入
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_bind.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_bind.h
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/d3d12_bind_panvk_cases.c
  - mesa:src/panfrost/d3d12/tests/d3d12_panvk_device_test.c
  - mesa:src/panfrost/d3d12/d3d12_bind_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_panvk_layouts.h
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_descriptor_heap.c
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 硬件资源表接入

让 PanVK 把外部管理的描述符数组当作资源表绑定。

## 职责

- 负责：在描述符池之外建立 `struct panvk_descriptor_set`，指向调用方给出的 GPU 地址与 CPU 映射。
- 负责：把四套集合一次绑进 PanVK 命令缓冲的计算阶段或全部图形阶段，并把根参数写入推常量区。
- 负责：参数不合法时写明对象、字段与取值，返回 `VK_ERROR_INITIALIZATION_FAILED`。
- 负责：描述符堆映射完成之后，按 [design.md](design.md) 的四套对应关系建立第 0、1、2 套集合，并在解除映射之前拆掉。
- 不负责：描述符堆的 GPU 内存与 CPU 映射。那两块由[描述符堆](../descriptor-heaps/README.md)分配，本模块只保存指针。
- 不负责：把视图写进堆内的硬件描述符与辅助数组。那是[缓冲视图](../buffer-views/README.md)与[描述符拷贝](../descriptor-copy/README.md)的工作。尾部那一条存储缓冲描述符由描述符堆在建立第 2 套之前写好，见 [design.md](design.md)。
- 不负责：按根签名排出推常量。那是[根参数](../root-arguments/README.md)的工作，本模块只接收已经排好的字节。
- 不负责：派发时生成资源表。命令缓冲沿用 PanVK 现有的路径，按集合的 GPU 地址与个数生成。

字段、拒绝条件与命令缓冲读哪些字段见 [design.md](design.md)。入口与日志行见 [reference.md](reference.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 外部描述符集的建立、销毁、绑定、推常量与单测读回 | mesa 的 `src/panfrost/vulkan/panvk_d3d12_bind.c` |
| 声明与调用规则 | mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_bind.h`）的绑定一节 |
| 编进带 `-DPAN_ARCH=10` 的静态库 `d3d12_panvk_dev_shader` | mesa 的 `src/panfrost/d3d12/meson.build` |
| 内部逻辑设备上的用例 | mesa 的 `src/panfrost/d3d12/tests/d3d12_bind_panvk_cases.c`，由 `d3d12_panvk_device_test.c` 调用 |
| 设备后端表的绑定四项 | mesa 的 `src/panfrost/d3d12/d3d12_bind_panvk.c` |
| 四套布局的查找 | mesa 的 `src/panfrost/d3d12/d3d12_panvk_layouts.h`，实现在 `d3d12_shader_panvk.c` |
| 描述符堆上的建拆 | mesa 的 `src/panfrost/d3d12/d3d12_descriptor_heap.c` |
| 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `binding_layouts_create` | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` |

- 路径相对 mesa 源码树的根目录。
- 本文件不进入 Vulkan 驱动那一档。`src/panfrost/vulkan/meson.build` 不列出它。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：外部描述符集的字段、参数、绑定与推常量、命令缓冲读哪些字段、为何只按 v10 编译一份。
- [reference.md](reference.md)：七个入口的调用条件与所有权、取值、日志行。
- [testing.md](testing.md)：电脑上核对外部描述符集，以及经后端表建拆并绑定的用例。

## 术语

| 术语 | 定义 |
|---|---|
| 外部描述符集 | 不从描述符池分配的 `struct panvk_descriptor_set`。`pool` 为空，GPU 地址与 CPU 映射由调用方提供。 |
| 四套布局 | 内部逻辑设备上的四套描述符集布局。第 0 套是 CBV/SRV/UAV 堆，第 1 套是采样器堆，第 2 套是一个存储缓冲，第 3 套是当前根签名的静态采样器集合。第 2 套的 GPU 地址是辅助数组尾部的那一条描述符。取值见[资源访问降低](../../shaders/resource-lowering/design.md)与 [design.md](design.md)。 |
| 资源表 | 命令缓冲在派发时按已绑定的集合生成的硬件资源表。每一项的地址与字节数来自集合的 GPU 地址和描述符个数。 |
