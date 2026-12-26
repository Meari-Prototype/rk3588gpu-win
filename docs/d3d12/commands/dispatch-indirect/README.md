---
id: D12-CMD-DINDR
title: 间接派发
paths:
  - mesa:src/panfrost/d3d12/d3d12_indirect_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_signature.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_indirect.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rays.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_istat.c
  - mesa:src/panfrost/d3d12/d3d12_indirect_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_indirect_test.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
---
# 间接派发

只含派发或光线追踪派发参数的命令签名，带计数缓冲的间接执行逐条展开。

## 职责

- 负责：建命令签名的参数规则——`DRAW`、`DRAW_INDEXED`、`DISPATCH`、`DISPATCH_RAYS` 与 `DISPATCH_MESH` 五种动作参数，恰好一个且排在最后（光线追踪派发与网格派发按各自的类收下）；根常量、三种根视图、顶点与索引缓冲视图、递增常量按签名带的根签名核对之后收下；步长不小于一条命令的字节数且是 4 的倍数，节点掩码 0 与 1，根签名可以不带（改根参数时必须带）。
- 负责：签名对象就地构造在运行时给的私有内存里，记步长、根签名、种类（图形、计算或光追派发）、动作参数与整张参数表；建成行、销毁行与拒绝的日志行。
- 负责：indirect 区的按区填表，写设备核心表的下标 71～73 与命令列表表的下标 16。
- 负责：`pfnExecuteIndirect` 的参数缓冲与计数缓冲的越界核对；派发签名逐条展开，有计数缓冲时经内部计算着色器把计数之内的参数改写进命令池的临时缓冲、屏障之后从临时缓冲展开，参数缓冲里的 0 条命令什么也不做。
- 负责：光线追踪派发签名的核对与展开——当前管线状态须是光追管线状态对象，有计数缓冲时经内部计算着色器 `indirect_rays_count` 把整份 104 字节的命令改写进临时缓冲，随后重做光追准备（上传计算根参数、绑管线、设栈大小）再逐条录后端表的 `cmd_trace_rays_indirect2`；交给后端的参数地址只要求 4 字节对齐。
- 负责：展开之前上传根参数并绑定管线状态的编译结果（与[派发](../dispatch/README.md)同一套做法）；有计数缓冲时这一步在内部着色器之后。
- 不负责：图形签名的执行（绘制前的刷新与一次 `cmd_draw_indirect`），归[间接绘制](../../queries-indirect/draw-indirect/README.md)（`D12-QRY-INDIR`）。
- 不负责：根签名的布局与根参数下标，归[描述符与根签名](../../binding/README.md)（`D12-BIND`）；改列表状态的签名怎样算补丁表、怎样写进推常量块与驱动集，归[间接执行的状态参数](../../cmd-12x/indirect-state/README.md)（`D12-X12-ISTAT`）。
- 不负责：光线追踪派发的执行与光追管线，归[光线追踪](../../advanced/raytracing/README.md)（`D12-ADV-RT`）；网格派发的执行归[网格与放大着色器](../../advanced/mesh-shaders/design.md)（`D12-ADV-MESH`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_indirect_rules.h` | 建命令签名参数的校验与参数排布（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_signature.c`、`.h` | 签名对象的建拆、参数表、日志、种类与只读查询、`pfnExecuteIndirect` |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_indirect.c` | 参数缓冲与计数缓冲的核对与区间、派发签名的逐条展开、内部着色器改写与屏障、改状态签名的分派 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_rays.c` | 光追派发一支共用的准备：核对当前光追管线状态、上传计算根参数到光追绑定点、绑管线、设栈大小 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_istat.c`、`.h` | 改列表状态的计算签名与光追派发签名：补丁表、后端调用与执行之后的置脏 |
| mesa 的 `src/panfrost/d3d12/d3d12_indirect_area.c` | `d3d12_ddi_area_indirect` 写设备核心表的下标 71～73 与命令列表表的下标 16 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_indirect_test.c` | 单测 `D12-CMD-DINDR`（五种动作签名、三支执行与改列表状态的补丁表都在这个用例里） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h` | 设备后端表的 cmd 子表 `struct d3d12_cmd_backend`：本模块的 `cmd_dispatch_indirect`、`cmd_dispatch_indirect_state`、`cmd_draw_indirect`、`cmd_draw_indirect_state` |

## 本目录的文件

- [design.md](design.md)：签名描述什么、收哪些签名、拒绝的次序与日志、签名对象与参数表、执行一侧的三支与区间、按区填表、1088 的取值。
- [reference.md](reference.md)：四个表项的原型、两个缓冲的放置、建签名与执行的拒绝表、日志行。
- [testing.md](testing.md)：电脑上的检查、单测的分组与输入说明、上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
