---
id: D12-BIND-BVIEW
title: 缓冲视图
paths:
  - mesa:src/panfrost/d3d12/d3d12_vX_views.c
  - mesa:src/panfrost/d3d12/d3d12_arch.h
  - mesa:src/panfrost/d3d12/d3d12_vX_arch.c
  - mesa:src/panfrost/d3d12/d3d12_buffer_view.c
  - mesa:src/panfrost/d3d12/d3d12_descriptor_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_vX_views_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_buffer_view_test.c
---
# 缓冲视图

CBV，原始、结构化、类型化缓冲的 SRV 与 UAV，计数器与空描述符。

## 职责

- 负责：把一条缓冲描述符编成 32 字节的硬件描述符。三个架构各有一份，经函数表调用。
- 负责：`pfnCreateConstantBufferView`、`pfnCreateShaderResourceView`、`pfnCreateUnorderedAccessView`。三个入口没有返回值。
- 负责：按维度分派。纹理维度交给[纹理视图](../../textures/texture-views/README.md)的缓存写入；加速结构写成空描述符并写出原因。缓冲维度上的 CBV、原始缓冲、结构化缓冲、类型化缓冲、UAV 计数器与空视图写入堆。
- 负责：类型化缓冲按元素字节数把基址对齐到 64 字节，并用 `pack_texel_buffer` 编出硬件描述符。元素偏移与元素个数写入辅助数组的 8～15 字节。
- 负责：UAV 计数器地址写入辅助数组的 16～23 字节。偏移不是 4096 的倍数，或加 4 越过计数器资源时，整条写入空描述符并写出原因。
- 不负责：把编好的 32 字节直接写进 GPU 内存。记录的写入归[描述符堆](../descriptor-heaps/README.md)（`D12-BIND-DHEAP`）。

编码与取值见 [design.md](design.md)。入口与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_vX_views.c` | 按 `-DPAN_ARCH=10`、`12`、`13` 各编一份的四项编码 |
| mesa 的 `src/panfrost/d3d12/d3d12_arch.h` | 函数表 `struct d3d12_arch_funcs` 的四项 |
| mesa 的 `src/panfrost/d3d12/d3d12_vX_arch.c` | 把四项填进该架构的函数表 |
| mesa 的 `src/panfrost/d3d12/d3d12_buffer_view.c`、`.h` | 三个视图入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_area.c` | descriptors 区填这三个入口 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_vX_views_test.c` | 编码单测（`D12-BIND-BVIEW (encode v10)`、`v12`、`v13`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_buffer_view_test.c` | 视图单测（`D12-BIND-BVIEW (views)`） |

调用方经 `d3d12_arch_get()` 取表，不引用带架构后缀的名字。

## 本目录的文件

- [design.md](design.md)：硬件描述符怎样按架构编出，以及 CBV、原始缓冲、结构化缓冲、类型化缓冲、计数器、空视图与拒绝怎样取值。
- [reference.md](reference.md)：三个入口的参数与日志行。
- [testing.md](testing.md)：单测覆盖的取值。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
<!-- docs-tree:deps:end -->
