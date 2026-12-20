---
id: KMD-DIAG-DREP
title: 诊断报告
paths:
  - driver/diagrep.h
  - driver/diagrep.c
  - driver/ddi.c
  - driver/rk3588gpu.h
---
# 诊断报告

本模块实现 WDDM 2.4 的诊断报告接口。系统按诊断类别查询驱动支持哪些类型，再按跟踪会话的请求打开其中的子集。本驱动没有可报告的类型，两类诊断都如实报 0。

## 职责

- 负责：回答 `DxgkDdiQueryDiagnosticTypesSupport`，按类别给出非侵入与侵入两组支持的类型；受理 `DxgkDdiControlDiagnosticReporting`，记下每个类别已打开的集合；拒绝时写出类别、请求与支持集合的原值。
- 负责说明：两类诊断各有哪些类型、本驱动为什么一个都不支持、将来实现面板自刷新或同步锁的模块在哪里加上报函数。
- 不负责：诊断数据的采集与上报。本驱动没有可上报的类型，也没有上报函数。
- 不负责：ETW 事件与启动失败的诊断数据，归[ETW 事件与诊断报告](../etw/README.md)；诊断计数与诊断类 Escape，归[诊断计数与故障注入](../counters-fault-injection/README.md)与[诊断类 Escape](../diag-escapes/README.md)。

## 组成

本模块不划分微模块，按两个 DDI 分节，详见 [design.md](design.md)。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 系统侧谁开会话、什么时候来调 | [dxgkrnl 的其它规则](../../../external/dxgkrnl/other.md#诊断与性能数据) |
| ETW 事件与启动失败的诊断数据（`DxgkDdiCollectDiagnosticInfo`） | [ETW 事件与诊断报告](../etw/README.md) |
| 面板自刷新本身 | [显示输出](../../../display/README.md)下的面板与省电模块 |
| 同步锁本身 | [显示输出](../../../display/README.md)下的时序与多显示器模块 |

两个 DDI 的调用计数与拒绝计数归本模块：记在适配器上下文里，停止设备时写成一行日志。它们不进 0xE01 的计数块。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/diagrep.h` | 类别位与类型位、支持表 `RkgDiagRepSupport`、Control 的判定 `RkgDiagRepControlVerdict`、适配器状态 `RKG_DIAG_REP`；纯函数，不包含 `ntddk.h` |
| `driver/diagrep.c` | 两个 DDI 本体、支持表的取值 `RkgDiagRepCaps`、日志与拒绝计数 |
| `driver/ddi.c` | `DriverEntry` 挂两个槽；停止设备时打出计数行 |
| `driver/rk3588gpu.h` | 设备上下文末尾的 `RKG_DIAG_REP DiagRep` |

## 依赖

- 依赖系统在跟踪会话打开诊断 provider 时才来调。没有会话时两个 DDI 都不会被调，见 [platform.md](platform.md)。
- 依赖系统按初始化表的 WDDM2_4 段分发这两个入口。本驱动最低 2.7 档，槽位都在。
- 不依赖硬件：两个 DDI 只读写适配器上下文里的集合与计数。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [reference.md](reference.md) | 两个 DDI 的输入输出、回码、日志行与计数字段 |
| [design.md](design.md) | 为什么报 0 种类型、判定次序、以后谁加上报函数、并发与 IRQL、设计选择 |
| [platform.md](platform.md) | 两类诊断与系统调用规则：类别位、类型位、会话触发、缺省桩与上报回调 |
| [testing.md](testing.md) | 电脑上的单测、开发板上的触发与判读、验证记录 |
