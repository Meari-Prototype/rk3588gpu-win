---
id: D12-CMD-UCLR
title: 缓冲 UAV 清除
paths:
  - mesa:src/panfrost/d3d12/d3d12_uav_clear_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_clear.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_uav_clear_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_clear_test.c
---
# 缓冲 UAV 清除

缓冲区 UAV 的整数与浮点清除：由描述符的视图参数与矩形计算一段字节区间和一个元素的图案，经填充命令或内部计算着色器写进缓冲。

## 职责

- 负责：两个清除入口的参数规则——由 CPU 句柄取回视图参数、四个值到一个元素的图案、矩形到字节区间、资源与视图的相符核对，以及一段区间走 `cmd_fill_buffer`（PanVK 经 `vk_meta` 的 32 位填充信息）还是内部计算着色器的 `clear_buffer`。
- 负责：命令列表表两项的录制、拒绝的日志行与后端失败的回报。
- 不负责：命令列表表的填表与录制态的核对，归[命令列表](../command-lists/README.md)（`D12-CMD-LIST`）；本模块的两个表项在 `d3d12_cmd_area.c` 里各写一行。
- 不负责：纹理视图的 UAV 清除，归[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）；本模块只收缓冲视图。
- 不负责：内部计算着色器自身的编译与派发助手，归[派发](../dispatch/README.md)（`D12-CMD-DISP`）的微模块 `D12-CMD-DISP-ISH`。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_uav_clear_rules.h` | 判定规则：视图参数的核对、整数与浮点图案、矩形到字节区间、填充与内部计算着色器的计划（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_clear.c`、`.h` | 两个命令列表表项：取视图参数、核对资源、按计划录填充或内部计算着色器 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` | `d3d12_ddi_area_command_lists` 写命令列表表的下标 5、6 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_uav_clear_rules_test.c` | 单测 `D12-CMD-UCLR (rules)` |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_clear_test.c` | 单测 `D12-CMD-UCLR (command)` |

## 本目录的文件

- [design.md](design.md)：两个清除入口的判定规则、命令一侧的处理次序与设计选择。
- [reference.md](reference.md)：入口、原型、表项下标与日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
