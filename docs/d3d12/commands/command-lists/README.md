---
id: D12-CMD-LIST
title: 命令列表
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_list_test.c
---
# 命令列表

命令列表的建立、复位、关闭与错误回报，列表末尾的全屏障与可提交对象。

## 职责

- 负责：命令列表对象（`D3D12DDI_HCOMMANDLIST` 的私有内存对象）的建立与销毁；每次 `pfnResetCommandList` 从录制器当时的目标池取用命令缓冲并开始录制；`pfnCloseCommandList` 录一条全局屏障后结束命令缓冲；录制中的错误经 `pfnSetCommandListErrorCb` 回报；命令列表表中由本模块实现的各项（下标 0、1、23、29、49 与计算根参数九项 30、31、33、35、37、39、41、43、50）。
- 负责：录制入口的状态解析（四个解析函数共用的一份实现），命令列表表其余各项经它核对录制态并取列表、设备与当前命令缓冲。
- 负责：可提交对象（`struct d3d12_queue_submittable`）的维护：`closed` 只在无错关闭后为真，`cmdbufs` 指向当前命令缓冲。
- 负责：对象内嵌的根参数两份状态（[描述符与根签名](../../binding/root-arguments/README.md)的 `struct d3d12_root_heaps` 与计算的 `struct d3d12_root_state`）：九项把命令列表句柄换成这两份状态再调设置函数，复位时重置并作废。
- 不负责：命令池与命令缓冲的回收，归[命令分配器](../allocators/README.md)（`D12-CMD-ALLOC`）；本模块经它声明的取用、结束与解除登记入口使用命令缓冲。派发、拷贝、屏障等录制入口归本中模块的各自模块；图形根参数各项（`SetGraphicsRoot*`）归图形根参数（`D12-PSO-GRARG`）。
- 不负责：提交，归[命令队列](../../queues/command-queues/README.md)与[提交](../../queues/submission/README.md)（`D12-QUE`）；提交入口把列表句柄的 `pDrvPrivate` 直接当作可提交对象读。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list.h` | 对外接口：三个设备核心表项、本模块实现的命令列表表各项、四个解析函数、状态与根参数状态的查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list.c` | 生命周期：建、拆、复位与关闭（四态转换、选表回调、取用与结束命令缓冲、全局屏障），设管线状态、设标记、设受保护资源会话与计算根参数九项的转交；钩子表的实例，建列表时装上 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list_state.c` | 状态层：录制入口的状态解析与 Bundle 的允许清单、错误回报、待建批的冲刷、列表内容的访问器、池销毁时的收尾与视频处理硬件段；对录制模块的调用经钩子表 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list_state.h` | 私有头（只给上面两个文件包含）：列表对象与魔数、钩子表 `struct d3d12_cmd_list_hooks`、两边共用的五个小助手、出错上报两个函数的原型 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_rules.h` | 建立与复位参数校验、四态转换表的纯函数（与 `D12-CMD-ALLOC` 共用） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` | `command_lists` 区的填表：命令池四项、命令录制器四项、命令列表三项与命令列表表的各项 |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | 适配器在填表时记下的命令列表表句柄的只读查询（建列表时选表用） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_list_test.c` | 单测 `D12-CMD-LIST (object)`（假后端与假运行时） |

## 本目录的文件

- [design.md](design.md)：校验规则、状态转换、阶段与访问掩码、对象生命周期、文件划分与钩子表、录制入口的状态解析与错误回报、设计选择。
- [reference.md](reference.md)：设备核心表三项、本模块实现的命令列表表各项、选表回调、日志行与电脑上的检查。
- [platform.md](platform.md)：0040 起分配器与命令列表的 DDI 模型、运行时建列表与录制的调用次序。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
