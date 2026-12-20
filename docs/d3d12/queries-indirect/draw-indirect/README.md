---
id: D12-QRY-INDIR
title: 间接绘制
paths:
  - mesa:src/panfrost/d3d12/d3d12_indirect_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_signature.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_indirect.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/tests/d3d12_indirect_test.c
---
# 间接绘制

绘制与带索引绘制的命令签名，间接执行在 GPU 上按条数与计数循环。

## 职责

- 负责：建命令签名的参数规则——`DRAW`、`DRAW_INDEXED`、`DISPATCH` 与 `DISPATCH_MESH` 四种动作参数各收恰好一个且排在最后；根常量、三种根视图、顶点与索引缓冲视图、递增常量作为改列表状态的参数收下，按签名带的根签名核对下标、类型与范围；步长不小于一条命令的字节数且是 4 的倍数；`NodeMask` 只收 0 与 1；根签名可以不带（改根参数的签名必须带）。
- 负责：签名对象存整张参数表（每个参数的类型、在一条命令里的偏移与字节数、槽号或根参数下标、目的偏移与个数），另记种类、动作参数的类型与偏移、一条命令的字节数；私有内存按参数个数算；四个只读查询回答是否改列表状态、改写了哪些顶点槽、是否带索引缓冲、是否带递增常量。
- 负责：`pfnExecuteIndirect` 按签名的种类分派。图形签名经 `d3d12_cmd_draw_prepare` 刷新绘制前的状态，再经后端表的 `cmd_draw_indirect` 把条数与计数交给 PanVK 的间接绘制入口，条数在 GPU 上循环，不经内部着色器改写、不逐条展开；动作参数是 `DISPATCH_MESH` 时后端换成网格的两项间接入口；签名改列表状态时这一支交[间接执行的状态参数](../../cmd-12x/indirect-state/README.md)。
- 负责：两个缓冲的核对与区间。参数缓冲要 `(MaxCommandCount - 1) × 步长 + 一条命令的字节数`，计数缓冲要 4 字节；两个偏移按 4 字节对齐，按 64 位算、核回绕。
- 不负责：只含派发参数的签名怎样逐条展开、带计数缓冲时经内部着色器改写进临时缓冲。那一条归[间接派发](../../commands/dispatch-indirect/README.md)（`D12-CMD-DINDR`）。
- 不负责：改列表状态的签名怎样按补丁表逐条展开、命令流怎样把每条命令的取值写进推常量块与驱动集、计数与索引格式的守卫。归[间接执行的状态参数](../../cmd-12x/indirect-state/README.md)（`D12-X12-ISTAT`）。
- 不负责：光线追踪派发，归[高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）。网格派发的签名分类与录制在本模块；网格管线状态、组数与阶段判定归[网格与放大着色器](../../advanced/mesh-shaders/README.md)（`D12-ADV-MESH`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_indirect_rules.h` | 参数大小、排布、动作参数判定与建签名的校验（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_signature.c`、`.h` | 签名对象的建拆、参数表、种类与只读查询、`pfnExecuteIndirect` |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_indirect.c` | 两个缓冲的核对与区间、图形一支与派发一支的录命令 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`、`.h` | `d3d12_cmd_draw_prepare`：绘制前的核对与刷新，两类绘制与间接绘制共用 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_indirect_test.c` | 单测 `D12-CMD-DINDR`（签名与两种执行都在这个用例里） |

## 本目录的文件

- [design.md](design.md)：签名收哪些参数与校验次序、参数表与私有内存、四个只读查询、改列表状态的签名怎样交给另一支、图形一支的次序、区间公式与样例、计数与上限、资源状态、Bundle。
- [reference.md](reference.md)：四个表项的原型、两个缓冲的放置、只读查询、拒绝表、日志行、后端表与 PanVK 一侧的入口。
- [testing.md](testing.md)：电脑上的单测分组、探针 `-indir` 的七项、开发板判据与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->
