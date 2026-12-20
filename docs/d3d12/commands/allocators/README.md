---
id: D12-CMD-ALLOC
title: 命令分配器
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_pool.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_pool.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_pool_test.c
---
# 命令分配器

命令分配器（0040 起的命令池与命令录制器）的对象生命周期、命令缓冲的归属与建立参数的校验，CSF 流块复用，以及命令录制期间用的临时缓冲。

## 职责

- 负责：命令池（`D3D12DDI_HCOMMANDPOOL_0040`）与命令录制器（`D3D12DDI_HCOMMANDRECORDER_0040`）的建立、复位与销毁；命令缓冲从池里取用、复用与回收的两条链表；一个池同一时间只供一张正在录制的列表。
- 负责：录制器的目标池登记（`pfnCommandRecorderSetCommandPoolAsTarget`）。
- 负责：命令池持有的临时缓冲块——驱动自建的堆分块、块上的缓冲、线性分配、池复位与池销毁时的回收。
- 负责：命令池持有的两组虚拟查询池（遮挡与变换反馈），供按段录制的遮挡与流输出统计查询取槽；池复位时整池主机复位，池销毁时拆掉。
- 不负责：命令列表对象的建立、复位、关闭与错误回报，归[命令列表](../command-lists/README.md)（`D12-CMD-LIST`）。
- 不负责：PanVK 命令池与命令缓冲自身的实现，归[命令缓冲接入](../cmdbuf-hook/README.md)（`D12-CMD-HOOK`）；本模块经设备后端表的命令九项调用它们。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_pool.h` | 对外接口：八个设备核心表项、命令列表一方用的取用、结束与解除登记入口、临时缓冲的一段分配与两条查询、查询函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_pool.c` | 池与录制器对象：建拆与复位、两条链表、正在录制的列表登记；临时缓冲的块与线性分配 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_rules.h` | 建立与复位参数校验的纯函数（`D12-CMD-ALLOC` 与 `D12-CMD-LIST` 共用） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` | `command_lists` 区的填表：命令池四项与命令录制器四项（命令列表的表项在命令列表模块的参考里写） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_pool_test.c` | 单测 `D12-CMD-ALLOC (object)`（假后端） |

## 本目录的文件

- [design.md](design.md)：校验规则、对象生命周期、命令缓冲的归属与设计选择。
- [reference.md](reference.md)：设备核心表八项、命令列表一方用的入口、日志行与电脑上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
