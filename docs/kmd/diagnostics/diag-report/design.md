# 诊断报告的设计

本文件写三个决定：报哪些类型、受理与拒绝哪种请求、拒绝时写什么。两个 DDI 的输入输出与日志行见 [reference.md](reference.md)，系统侧的调用规则见 [platform.md](platform.md)。

## 为什么两类都报 0 种类型

支持表由 `RkgDiagRepSupport` 按三个开关位给出，取值集中在 `driver/diagrep.c` 的 `RkgDiagRepCaps` 一处。三位在本驱动恒为 0，原因如下。

| 位 | 类型 | 为什么是 0 |
|---|---|---|
| `PsrSw` | `Notifications` 的面板自刷新（软件方式） | 面板自刷新只对内置面板（eDP）的接收端有定义。本驱动没有内置面板：开发板是两个 HDMI 口与一个 USB-C 交替模式的 DP 口，都不带 eDP 接收端 |
| `PsrHw` | `Notifications` 的面板自刷新（硬件方式） | 同上。硬件方式只是上报的来源不同，仍然是面板一侧的状态 |
| `SyncLock` | `Progressions` 的同步锁 `EnableSync` | 同步锁要 VOP2 的两个视频口按同一时序同步出图。`driver/dispout_mode.c` 的 `SetTimingsFromVidPn` 没有实现它，`driver/dispout_*` 里没有同步锁的代码 |

外接 DP 的 PSR 同样只对 eDP 接收端有定义 `[推断]`：显示端口规范把 PSR 定义在 eDP 链路上；本机没有该项的规范原文，依据是 SDK 说明页对这两种类型的描述（"面板自刷新"）与本驱动没有 eDP 口这一硬件事实。

报 0 的代价是 0。系统把"请求的类型"与"支持的类型"相与，支持集合为空时交集恒为空，`DxgkDdiControlDiagnosticReporting` 不会被调；每次查询只有一次空回答，见 [platform.md](platform.md)。

## 只计算变体不挂这两个 DDI

两个 DDI 只在普通变体挂进初始化表。只计算变体（`RKG_MCDM=1`）两个都不挂：微软的 MCDM 实现指南把 `DxgkDdiControlDiagnosticReporting` 列为只计算驱动不得提供的 DDI，把 `DxgkDdiQueryDiagnosticTypesSupport` 列为只给 WDDM 1.x 驱动用的 DDI [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-implementation-guidelines.md:216-286]。

两个槽位必须同挂或同不挂，只挂一个时系统的适配器初始化失败。都不挂时系统填自带的缺省项，两个都不调，结果与报 0 种类型相同。系统侧的规则见[外部组件 › dxgkrnl › 诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)。

## 支持表

| 类别 | 非侵入支持的类型 | 侵入支持的类型 | 依据 |
|---|---|---|---|
| `Notifications`（0x1） | `PsrSw` 为 1 时报 `PanelSelfRefreshSoftware`（0x1），`PsrHw` 为 1 时报 `PanelSelfRefreshHardware`（0x2） | 0 | 说明页把软件方式归非侵入（"light-weight diagnostic, so reported in the NoninvasiveTypes"） |
| `Progressions`（0x2） | `SyncLock` 为 1 时报 `SyncLockEnableSync`（0x1） | 0 | 同步锁的上报不改变显示状态 `[推断]` |

两类诊断都是驱动在事件发生时主动上报，不改变显示状态；侵入的定义是"有显著开销或对系统有显著影响"，这两种上报都不属于。因此侵入一组恒为 0。

## 判定次序

`DxgkDdiQueryDiagnosticTypesSupport`：

1. 入参指针为空，回 `STATUS_INVALID_PARAMETER`。
2. 类别不是恰好一个已知位（0x0、0x3、Reserved 位），回 `STATUS_INVALID_PARAMETER` 并写出类别原值。`Progressions` 从 WDDM 2.5 起才有，本驱动最低 2.7 档，不另判接口级别。
3. 按支持表写两组出参，回 `STATUS_SUCCESS`。

`DxgkDdiControlDiagnosticReporting`：

1. 入参指针为空，回 `STATUS_INVALID_PARAMETER`。
2. 类别不是恰好一个已知位，回 `STATUS_INVALID_PARAMETER` 并写出类别原值。
3. 请求集合不是"非侵入 ∪ 侵入"的子集，回 `STATUS_INVALID_PARAMETER`，写出类别、请求与支持集合三个原值。Reserved 位不在支持集合里，落到这一条。
4. 把请求集合记进 `Dev->DiagRep.Enabled[类别下标]`，回 `STATUS_SUCCESS`。

请求为 0 是"关闭全部上报"，一定成功：0 是任何集合的子集。

## 集合的语义

`Control` 收到的集合是"要打开的"，集合以外的一律关。驱动因此整份覆盖保存，不做"只置位"：上一次打开的位这一次没出现，就是关。这个字段现在只用于诊断与日志，没有消费者：本驱动不报任何类型，打开与关闭都不改变行为。

## 以后谁加上报函数

实现面板自刷新或同步锁的模块实现之后：

1. 改 `RkgDiagRepCaps` 的对应位，让支持表报出该类型。
2. 在本模块加上报函数：填一个 `DXGK_DIAGNOSTIC_HEADER`（`Category` 与 `Type` 恰好一位，`Size` 是含头的整个结构字节数，`SequenceNumber` 在适配器内每次加 1，`TargetId` 按事件填），再调 `DxgkCbReportDiagnostic`。
3. 在事件发生处调用上报函数，只在对应的集合位已打开时调用（以 `Dev->DiagRep.Enabled` 为准）。

现在没有可上报的类型，写了没有调用者，因此不写空的上报函数。

## 日志与计数

- 每次调用一行 `I`，写类别与结果；`Control` 另写请求集合与回码。
- 拒绝的详情只写第一次，之后只计数：同一个原因（指针为空、类别非法、请求不是子集）的重复拒绝不再占日志。
- 两个 DDI 的调用次数与拒绝次数存在 `Dev->DiagRep`，停止设备时写成 `diag: stop device: diag report counts` 一行。它们不进 0xE01 的计数块：`diag[]` 是 0xE01 对用户态的接口，长度锁在 64 项，加项会改 ABI。

## 并发与 IRQL

| 入口 | IRQL | 保护 |
|---|---|---|
| `DxgkDdiQueryDiagnosticTypesSupport` | `PASSIVE_LEVEL` | 只读上下文，计数用 `InterlockedIncrement` |
| `DxgkDdiControlDiagnosticReporting` | `PASSIVE_LEVEL` | 集合用 `InterlockedExchange` 整份覆盖，拒绝计数用原子操作 |

两个入口都是 `PASSIVE_LEVEL`，可以分页。它们不访问硬件，也不等锁：系统可能在同一时刻从不同的跟踪会话上下文调进来，用原子操作即可，不需要额外的互斥。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个槽都挂，报 0 种类型 | 按正常驱动的架构写全；系统识别缺省桩虽然也不调，但驱动的能力声明会留一处缺口 | 不挂这两个槽 | [dxgkrnl 反汇编结论](../../../external/dxgkrnl/other.md#诊断与性能数据) |
| 三位取值集中在一处 | 将来实现 PSR 或同步锁时只改一处，读代码即可看到为什么现在都是 0 | 在支持表里按字段散着判断 | 代码 |
| 类别合法只认恰好一位 | 头文件把类别定义成位域，一次查询只针对一个类别 | 接受多个位并按位或回答 | [SDK: km/dispmprt.h] |
| 侵入一组恒为 0 | 两类上报都不改变显示状态，没有显著开销 | 把同步锁归侵入 | SDK 说明页对侵入的定义 |
| 拒绝写三个原值 | 上板时一轮日志就能看出系统请求了什么 | 只写结论 | 日志规则 |
| 计数不进 0xE01 | `diag[]` 的长度是对用户态的接口，加项会改 ABI | 在 `RKG_DIAG.Ddi[]` 表尾加两项 | 0xE01 的布局 |
