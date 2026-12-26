---
id: D12-X12-ISTAT
title: 间接执行的状态参数
paths:
  - mesa:src/panfrost/d3d12/d3d12_indirect_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_signature.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_indirect.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_istat.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_rt_backend.h
  - mesa:src/panfrost/d3d12/d3d12_draw_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_panvk_backend.h
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_cmd.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_cmd.h
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cmd.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_rt.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_istat.c
  - mesa:src/panfrost/vulkan/csf/panvk_istat.h
  - mesa:src/panfrost/vulkan/csf/panvk_cond_render.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_push_constant.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/libpan/draw_helper.cl
  - mesa:src/panfrost/libpan/draw_helper.h
  - mesa:src/panfrost/d3d12/tests/d3d12_indirect_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_istat_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_cs_eval.h
---
# 间接执行的状态参数

改根参数、顶点缓冲、索引缓冲或递增常量的命令签名：在 CPU 上逐条展开，命令流补丁把每条命令的取值写进刚打包的块。

## 职责

- 负责：命令签名收根常量、三种根视图、顶点缓冲视图、索引缓冲视图与递增常量，与绘制、带索引绘制、派发、光线追踪派发、网格派发五种动作参数组合；按签名带的根签名核对根参数的下标、类型、个数与目的偏移。
- 负责：签名对象的四个只读查询——是否改列表状态、改写了哪些顶点槽、是否带索引缓冲、是否带递增常量。查询按参数表扫描，对象不加字段。
- 负责：`pfnExecuteIndirect` 对改状态的签名分派。图形签名按列表的图形根签名换算补丁表，经带覆盖参数的绘制前准备之后交后端；计算签名与光线追踪派发签名按列表的计算根签名换算补丁表，分别在计算准备与计数改写之后、光追准备之后交后端。三种动作都不在 GPU 上循环，逐条录一次单条命令的间接绘制、间接派发或间接光追派发。
- 负责：PanVK 一侧的逐条展开。每条命令录制时仍然按 CPU 状态打包推常量块、顶点缓冲的驱动集与索引缓冲的参数，打包处的钩子随后在同一条子队列上录补丁，把本条命令的参数写进刚打包的那一份。
- 负责：计数与索引格式的守卫。两者并进条件渲染包装，与谓词依次嵌套；都不开时一条指令也不录。
- 负责：空视图。命令里的顶点缓冲地址为 0 时绑设备级全零缓冲并改用取零格式；索引缓冲地址为 0 时写 PanVK 的空索引缓冲。
- 负责：执行之后的置脏。签名改过的顶点缓冲、索引缓冲、拓扑与两个绑定点的推常量在下一次绘制或派发时重刷。

## 不管什么

- 命令签名的建立参数、参数表与私有内存的算法归[间接绘制](../../queries-indirect/draw-indirect/README.md)（`D12-QRY-INDIR`）与[间接派发](../../commands/dispatch-indirect/README.md)（`D12-CMD-DINDR`）。
- 不改状态的签名（参数表里只有动作参数）仍走 PanVK 的间接绘制与间接派发入口，条数在 GPU 上循环；见[间接绘制](../../queries-indirect/draw-indirect/design.md)。
- 根签名的布局、推常量的绝对起点与根参数的绑定状态归[描述符与根签名](../../binding/README.md)（`D12-BIND`）。
- 条件渲染包装本身、它的暂存寄存器与包住哪些发作业的位置归[CSF 条件与循环辅助](../../queries-indirect/csf-helpers/README.md)（`D12-QRY-CSF`）。
- 光线追踪派发的执行归[光线追踪](../../advanced/raytracing/README.md)（`D12-ADV-RT`）；网格派发的间接参数归[网格与放大着色器](../../advanced/mesh-shaders/design.md)（`D12-ADV-MESH`）。
- Bundle 的规则与参数缓冲、计数缓冲的区间归[间接绘制](../../queries-indirect/draw-indirect/README.md)与[间接派发](../../commands/dispatch-indirect/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_indirect_rules.h` | 状态参数的校验（纯函数），与只读的根签名视图 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_signature.c`、`.h` | 建立签名时抄根签名布局、四个只读查询、建成行里的状态参数个数 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_indirect.c` | `pfnExecuteIndirect` 的两支分派、计算一支的派发参数来源与动作偏移 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_istat.c`、`.h` | 前端按签名算补丁表、图形与计算两支的次序、执行之后的置脏 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`、`.h` | 绘制前准备的覆盖参数：签名改写的顶点槽按已绑定、签名带索引缓冲时不要求列表已绑 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h`、`d3d12_device.h`、`d3d12_draw_panvk.c`、`d3d12_cmd_panvk.c` | 后端表 cmd 子表的两项、前端补丁描述的结构（设备头）与两项的转接 |
| mesa 的 `src/panfrost/d3d12/d3d12_panvk_backend.h` | 补丁描述的换算函数 `d3d12_panvk_istat_desc`，与补丁项布局、描述结构的编译期断言 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_backend_cmd.c`、`d3d12_fake_backend_cmd.h`（经总头 `d3d12_fake_backend.h` 包含） | 两项的调用记录、空视图与失败注入 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_cmd.h`、`panvk_d3d12_api_draw.h`、`panvk_d3d12_api_rt.h`） | 两个入口的声明 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_core.h` | 补丁表与描述的结构（由 `panvk_d3d12.h` 包含，PanVK 核心的 `csf/panvk_istat.h` 也包含它） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_istat.c` | 逐条展开、每条命令的命令流状态、计数与格式守卫的设置、执行之后复原 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_istat.h` | 推常量、顶点缓冲、索引缓冲的补丁帮助函数，右移模拟，起始实例修正的参数 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_cond_render.h` | 条件渲染状态里的守卫，谓词→计数→格式的嵌套 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_cmd_push_constant.c` | 推常量块打包之后的补丁钩子 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`、`panvk_vX_cmd_gs.c`、`panvk_vX_cmd_precomp.c` | 两份驱动集的补丁、索引缓冲的读取处、预编译内核参数的补丁、起始实例修正内核的派发点 |
| mesa 的 `src/panfrost/libpan/draw_helper.cl`、`draw_helper.h` | 预编译内核 `panlib_istat_instance_offsets` 与它的参数结构 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_indirect_test.c` | 单测 `D12-CMD-DINDR`：签名、补丁表与两支执行 |
| mesa 的 `src/panfrost/vulkan/tests/panvk_istat_test.c`、`panvk_cs_eval.h` | 单测 `panvk_istat_test`：主机上的命令流求值器、守卫、三处补丁 |
| mesa 的 `src/panfrost/d3d12/d3d12_rt_backend.h` | 设备后端表的 rt 子表 `struct d3d12_rt_backend`：本模块的 `cmd_trace_rays_indirect_state` |

## 本目录的文件

- [design.md](design.md)：总体做法与代价、三个微模块（签名与校验、执行与补丁表、命令流补丁与守卫）、与 vkd3d-proton 的不同、设计选择。
- [reference.md](reference.md)：签名校验的次序与原因短语、补丁表的四种项、两个后端项与两个 PanVK 入口的原型、拒绝与日志行。
- [testing.md](testing.md)：两组单测的覆盖、探针 `-istat` 的十一项、开发板判据与判读、验证记录。
- [troubleshooting.md](troubleshooting.md)：出过的问题，按现象、原因、怎么查与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
