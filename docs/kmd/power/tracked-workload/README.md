---
id: KMD-PWR-TWL
title: 工作负载功率等级
paths: []
state: 不实施
---
# 工作负载功率等级

SetTrackedWorkloadPowerLevel：系统已移除这项实现。

- 文档状态：占位。待写：没有可写内容，系统已移除这项实现。

## 职责

- 负责：无。`SetTrackedWorkloadPowerLevel` 的系统实现已被移除，本模块只保留文档号与这条说明。
- 不负责：GPU 的运行时电源与空闲断电，归[运行时电源组件](../runtime-pm/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| — | 没有实现文件：系统已移除这项实现 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[固件与 MCU](../../firmware/README.md)（`KMD-FW`）
被依赖：[休眠与恢复](../../hibernate/README.md)（`KMD-HIB`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
