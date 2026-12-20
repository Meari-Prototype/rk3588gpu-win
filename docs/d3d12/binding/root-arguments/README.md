---
id: D12-BIND-RARG
title: 根参数（计算）
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_root.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_root_test.c
---
# 根参数（计算）

计算命令列表上的描述符堆与根参数状态。设置函数把根常量与根描述符写入推常量，把描述符表的 GPU 句柄原样留下。上传再把句柄换成堆内偏移，绑定外部描述符集，并把推常量交给后端。

## 职责

- 负责：保存当前的 CBV/SRV/UAV 堆与采样器堆，以及每换一次堆加一的代数。
- 负责：按根签名的三段布局写入根常量与三种根描述符。
- 负责：为每张描述符表保存原始 GPU 句柄，并记下脏标记。
- 负责：上传时按堆代数绑定四套外部描述符集，并把推常量写入命令缓冲。
- 负责：参数不合法时写出对象、字段与取值。设置类入口然后忽略这次调用。上传在没有根签名时返回 `E_INVALIDARG`。
- 不负责：填写命令列表表。命令列表用下面两份状态替换命令列表句柄，再调用设置函数。派发前调用计算的上传，绘制前调用图形的上传。
- 不负责：图形绑定点的入口与上传。设置与上传的实现按两个绑定点共用写成通用版，图形一侧的入口、推常量归属与图形上传见[图形根参数](../../gfx-pipelines/gfx-root-args/README.md)。
- 不负责：建立根签名与描述符堆。根签名见[根签名](../root-signature/README.md)。堆见[描述符堆](../descriptor-heaps/README.md)。

语义见 [design.md](design.md)。入口与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_root.c`、`.h` | 两份状态（堆状态带推常量归属），带入口名的通用设置函数与计算薄包装、清除、重置、作废，以及计算与图形两个上传 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_root_test.c` | 单测（`D12-BIND-RARG`） |

命令列表对象内嵌一份 `struct d3d12_root_heaps` 与计算、图形各一份 `struct d3d12_root_state`。设置函数不读命令列表句柄。

## 本目录的文件

- [design.md](design.md)：两份状态的字段，设置、清除、重置、作废、上传与拒绝。
- [reference.md](reference.md)：函数与 DDI 原型的对应、上传的参数、日志行。
- [testing.md](testing.md)：状态与上传的单测。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
<!-- docs-tree:deps:end -->
