---
id: D12-BIND-DCOPY
title: 描述符拷贝
paths:
  - mesa:src/panfrost/d3d12/d3d12_descriptor_copy.c
  - mesa:src/panfrost/d3d12/d3d12_descriptor_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_descriptor_copy_test.c
---
# 描述符拷贝

`CopyDescriptors` 与 `CopyDescriptorsSimple` 把描述符从源记录复制到目的记录。

## 职责

- 负责：`pfnCopyDescriptors` 与 `pfnCopyDescriptorsSimple`。
- 负责：按 `DescriptorHeapsType` 核对源堆与目的堆的类型。
- 负责：把源记录的 0～55 字节写到目的。着色器可见的目的堆同时更新 GPU 内存。
- 不负责：建立与销毁描述符堆，归[描述符堆](../descriptor-heaps/README.md)（`D12-BIND-DHEAP`）。
- 不负责：把 CBV、SRV、UAV 编进记录，归[缓冲视图](../buffer-views/README.md)（`D12-BIND-BVIEW`）。
- 不负责：采样器、渲染目标视图与深度模板视图的载荷内容。本模块原样复制已写入的 56 字节。

配对规则、拒绝与 CRC32 见 [design.md](design.md)。入口与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_copy.c`、`.h` | 两个设备核心表项 |
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_area.c` | descriptors 区填这两个表项 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_descriptor_copy_test.c` | 单测（`D12-BIND-DCOPY`） |

复制经 `d3d12_descriptor_write` 写入目的。查找所属堆经 `d3d12_descriptor_heap_from_cpu_handle`。本模块不读堆对象的字段。

## 本目录的文件

- [design.md](design.md)：区间怎样配对、复制哪些字节、拒绝时跳过哪一段、详细行的 CRC32。
- [reference.md](reference.md)：两个入口的参数与日志行。
- [testing.md](testing.md)：单测覆盖的取值与在电脑上的检查命令。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
<!-- docs-tree:deps:end -->
