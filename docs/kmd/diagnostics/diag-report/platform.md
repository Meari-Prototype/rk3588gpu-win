# 诊断报告的平台事实

本文件写两类诊断的定义、系统什么时候调两个 DDI、不挂时系统的行为，以及上报回调和 IRQL 的规则。本模块据此报 0 种类型，理由见 [design.md](design.md)。

## 两类与各自的类型

类别是一个 32 位位域，一次查询或控制只针对其中一位 `[SDK: km/dispmprt.h]`。

| 类别 | 位 | 类型 | 位 | 说明页的写法 |
|---|---|---|---|---|
| `Notifications` | 0x1 | `PanelSelfRefreshSoftware` | 0x1 | 驱动预期面板自刷新将要打开或关闭时上报，属于轻量诊断，放在非侵入一组 |
| `Notifications` | 0x1 | `PanelSelfRefreshHardware` | 0x2 | 驱动收到硬件通知、或查询硬件后发现面板自刷新打开或关闭时上报，供详细调查 |
| `Progressions` | 0x2 | `SyncLockEnableSync` | 0x1 | 表示同步锁是否已打开 |

`Progressions` 从 WDDM 2.5 起才有；更早的头里这个类别的位置是 `Reserved`。

类型与类别共用同一个 32 位并集。查询支持与控制时允许 0 位或多位，0 是合法值（例如关闭全部上报）；上报一个事件时必须恰好一位 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/ns-dispmprt-_dxgk_diagnostic_types]`。

## 两个 DDI

| DDI | IRQL | 说明页的要求 |
|---|---|---|
| `DxgkDdiQueryDiagnosticTypesSupport` | `PASSIVE_LEVEL` | 回答某个类别支持哪些类型，分非侵入与侵入两组 `[SDK: km/dispmprt.h]` |
| `DxgkDdiControlDiagnosticReporting` | `PASSIVE_LEVEL` | 打开请求的集合，集合以外的一律关闭；"always called at PASSIVE level so the supporting code should be made pageable" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_controldiagnosticreporting]` |

非侵入的一组是"没有显著开销、不影响系统"的诊断，系统可以主动打开来收集遥测；侵入的一组只在专门调查时打开，可能有功耗或性能代价 `[SDK: km/dispmprt.h]`。

## 系统什么时候调

- 两个槽在初始化表的 WDDM2_4 段，本驱动最低 2.7 档，槽位都在 `[SDK: km/dispmprt.h]`。
- 系统只在有跟踪会话打开诊断 provider 时来调：`Microsoft.Windows.Graphics.DriverDiagnosticsNotifications`（`8d8551e7-55df-4f9e-b8cc-c6ee1653f004`）或 `…Progressions`（`8d8551e8-55df-4f9e-b8cc-c6ee1653f004`）`[推断]`。会话打开时系统记下请求的类型，遍历适配器；先清零输出再调 `Query`，"请求 ∩ 支持"变化时才调 `Control` [dxgkrnl 反汇编结论](../../../external/dxgkrnl/other.md#诊断与性能数据)。
- 启动时只在全局已经有请求的情况下才调一次。没有会话时两个 DDI 都不被调。
- 本驱动报 0 种类型，"请求 ∩ 支持"恒为空，`Control` 不会被调。`Query` 仍会随会话打开而被调，每次一行日志。
- 两个 DDI 的结果不返回给用户态：调用由 ETW 回调发起，`Control` 失败时系统只记 WPP 与 triage。

## 不挂时的行为

系统的 `UpdateDiagnosticReporting` 比较驱动表里的槽位地址：等于缺省桩时既不调 `Query` 也不调 `Control`，只在内部记状态；`Progressions` 在驱动的 WDDM 版本不低于 2.3 时由系统自记为支持 `[推断]`（[dxgkrnl 反汇编结论](../../../external/dxgkrnl/other.md#诊断与性能数据)）。因此不挂也没有副作用。本驱动仍然挂两个槽：能力声明与实现的入口一致，不留缺口。

## 上报回调

上报经 `DxgkCbReportDiagnostic(DeviceHandle, pHeader)`，头结构 `DXGK_DIAGNOSTIC_HEADER` 的字段 `[SDK: km/dispmprt.h]`：

| 字段 | 含义 |
|---|---|
| `Category` | 恰好一位 |
| `Type` | 恰好一位 |
| `Size` | 含头的整个结构字节数；系统按事件类型的期望大小核对 |
| `SequenceNumber` | 适配器内每次上报加 1，32 位回绕 |
| `TargetId` / `SourceId` / `Id` | 事件涉及的组件，按事件类型解释 |

回码表 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkcb_report_diagnostic]`：`STATUS_SUCCESS` 表示系统已记录；`STATUS_INVALID_PARAMETER` 表示适配器句柄不对或事件类型不认识；`STATUS_BUFFER_TOO_SMALL` 表示 `Size` 小于该类型的结构；`STATUS_UNSUCCESSFUL` 表示系统无法处理这个合法事件。

本驱动没有可上报的类型，不写上报函数。

## IRQL 与分页

两个 DDI 都在 `PASSIVE_LEVEL`，代码可以分页。它们不访问硬件、不等锁；本模块的实现只读写适配器上下文，用原子操作累加计数，见 [design.md](design.md) 的"并发与 IRQL"。
