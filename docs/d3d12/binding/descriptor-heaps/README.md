---
id: D12-BIND-DHEAP
title: 描述符堆
paths:
  - mesa:src/panfrost/d3d12/d3d12_bind_layout.h
  - mesa:src/panfrost/d3d12/d3d12_descriptor_heap_rules.h
  - mesa:src/panfrost/d3d12/d3d12_descriptor_heap.c
  - mesa:src/panfrost/d3d12/d3d12_descriptor_area.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_bindings.h
  - mesa:src/panfrost/d3d12/tests/d3d12_descriptor_heap_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_descriptor_heap_test.c
---
# 描述符堆

四类描述符堆的 CPU 侧记录、CPU 句柄与 GPU 句柄，以及着色器可见堆的 GPU 内存布局。

## 职责

- 负责：每条描述符在 CPU 侧占多少字节、记录里各段的位置、四类堆的增量。
- 负责：由 CPU 句柄或 GPU 句柄计算出堆内下标，并判断句柄是否越界。
- 负责：着色器可见的 CBV/SRV/UAV 堆与采样器堆要分配多少 GPU 内存、三段各从哪一字节开始。
- 负责：建堆参数不合法时给出原因与 `HRESULT`。求私有内存大小时，不合法或放不进 `SIZE_T` 则结果为 0。
- 负责：建立与销毁四类堆。着色器可见的 CBV/SRV/UAV 堆与采样器堆内嵌一块内存堆，映射保持到销毁。
- 负责：把 56 字节写入一条记录，并把着色器可见堆的硬件描述符与辅助数组写到 GPU 内存。
- 不负责：把描述符从一块堆拷到另一块堆，归[描述符拷贝](../descriptor-copy/README.md)（`D12-BIND-DCOPY`）。
- 不负责：把 CBV、SRV、UAV 写进记录，归[缓冲视图](../buffer-views/README.md)（`D12-BIND-BVIEW`）：缓冲维度由它自己的编码写，纹理维度经[纹理视图](../../textures/texture-views/README.md)的缓存写。
- 不负责：描述符堆的驻留与逐出，归[驻留](../../memory/residency/README.md)（`D12-MEM-RES`）。
- 不负责：把堆交给 PanVK 的描述符集，归[硬件资源表接入](../heap-tables/README.md)（`D12-BIND-HTAB`）。

布局、校验次序与设计选择见 [design.md](design.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_bind_layout.h` | 四套描述符集的套号、两个着色器可见堆的上限、硬件描述符字节数、辅助数组每个下标的字节位置 |
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_heap_rules.h` | 记录布局、句柄换算、GPU 分配布局、建堆参数的校验。不分配内存，不写日志 |
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_heap.c`、`.h` | 堆对象、六个设备核心表项、写入与查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_area.c` | descriptors 区填描述符堆的六项、两个拷贝入口，以及常量缓冲视图、着色器资源视图、无序访问视图、渲染目标视图、深度模板视图与采样器 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_bindings.h` | 包含 `d3d12_bind_layout.h`。资源绑定仍用 `D3D12_DXIL_BINDING_AUX_*` 这些宏名 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_descriptor_heap_rules_test.c` | 单测（`D12-BIND-DHEAP (rules)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_descriptor_heap_test.c` | 单测（`D12-BIND-DHEAP (object)`） |

`d3d12_descriptor_heap_rules.h` 与 `d3d12_bind_layout.h` 里的函数不分配内存，也不写日志。调用方用返回的字节数与原因决定建堆还是拒绝。堆对象的建立、销毁与写入在 `d3d12_descriptor_heap.c`。

## 本目录的文件

- [design.md](design.md)：记录的三段、两种句柄、着色器可见堆的分配、校验与 64 位溢出、堆对象、写入、日志、设计选择。
- [reference.md](reference.md)：设备核心表项、查询、写入与日志行。
- [testing.md](testing.md)：单测覆盖的取值与在电脑上的检查命令。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
<!-- docs-tree:deps:end -->
