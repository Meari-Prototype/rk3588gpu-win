---
id: D12-BIND-RSIG
title: 根签名
paths:
  - mesa:src/panfrost/d3d12/d3d12_root_signature.c
  - mesa:src/panfrost/d3d12/d3d12_root_signature.h
  - mesa:src/panfrost/d3d12/tests/d3d12_root_signature_test.c
---
# 根签名

1.0～1.2 版根签名与布局，64 双字上限。

## 职责

- 负责：`pfnCalcPrivateRootSignatureSize`、`pfnCreateRootSignature`、`pfnDestroyRootSignature` 三个设备核心表项。
- 负责：把每个根参数换算成推常量里的位置（根描述符、根常量、描述符表三段），校验取值，计算交给运行时的私有内存大小。
- 负责：拒绝时写一行原因，写出对象（哪个根参数、哪个范围）、字段与取值。
- 负责：根签名带静态采样器时建立第 3 套外部描述符集合（内嵌 GPU 内存、逐个编码、经后端表建集合），销毁按相反次序拆掉；查询函数交出集合的不透明指针。
- 不负责：把根参数写进推常量、上传与脏标记，归[根参数（计算）](../root-arguments/README.md)（`D12-BIND-RARG`）。
- 不负责：让 PanVK 把外部管理的描述符数组当资源表绑定、换根签名之后把第 3 套重新绑定，归[硬件资源表接入](../heap-tables/README.md)（`D12-BIND-HTAB`）。
- 不负责：描述符堆、描述符拷贝与缓冲视图，归同一中模块的其它小模块。
- 不负责：根签名在管线状态里的使用与着色器侧的访问降低，归[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）。

## 三个表项

| 表项 | 做什么 | 私有内存 |
|---|---|---|
| `pfnCalcPrivateRootSignatureSize` | 校验入参，按根参数计算布局，报告字节数 | 只报告，不分配 |
| `pfnCreateRootSignature` | 用同一份布局规划把对象构造在运行时给的私有内存里；带静态采样器时另建第 3 套集合与内嵌 GPU 内存 | 由运行时按上一项的返回值分配 |
| `pfnDestroyRootSignature` | 带集合时先拆集合再销毁内嵌 GPU 内存，然后存活计数减一，写一行关键行 | 由运行时释放 |

- 布局的换算规则、私有内存的分段、校验项与设计选择见 [design.md](design.md)。
- 三个表项的入参出参、上限常量与日志行见 [reference.md](reference.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_root_signature.c` | 三个表项的实现、布局规划、校验与日志、按区填表的根签名区、布局查询函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_root_signature.h` | 三个表项与查询函数的声明、布局结构、上限常量与版本取值 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_areas_stub.c` | 八个区的填表函数：内存、描述符、管线、命令列表、队列、查询、间接、呈现；函数体不写任何项，对应的表保持桩 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_root_signature_test.c` | 单测（`D12-BIND-RSIG`） |

## 本目录的文件

- [design.md](design.md)：版本与参数结构、布局的换算、私有内存的分段、静态采样器集合、校验、创建与销毁、设计选择。
- [reference.md](reference.md)：三个表项与查询函数、上限常量、日志行与拒绝原因。
- [testing.md](testing.md)：单测的用例表、电脑上的检查命令与开发板上要看的日志行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
<!-- docs-tree:deps:end -->
