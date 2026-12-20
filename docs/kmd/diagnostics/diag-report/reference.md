# 诊断报告的接口与日志

本文件写两个 DDI 的输入输出、回码与日志行，以及适配器里保存的计数字段。取值理由见 [design.md](design.md)，系统侧规则见 [platform.md](platform.md)。

## 类别与类型位

| 类别 | 位 | 类型 | 位 |
|---|---|---|---|
| `Notifications` | 0x1 | `PanelSelfRefreshSoftware` | 0x1 |
| `Notifications` | 0x1 | `PanelSelfRefreshHardware` | 0x2 |
| `Progressions` | 0x2 | `SyncLockEnableSync` | 0x1 |

- 两个类别各占一位，其余 30 位是 `Reserved`。`Progressions` 从 WDDM 2.5 起才有，本驱动最低 2.7 档，两位都在 `[SDK: km/dispmprt.h]`。
- 类型与类别共用同一个 32 位并集 `DXGK_DIAGNOSTIC_TYPES`，按类别选择解释哪一组位。查询支持与请求集合时允许 0 位或多位；上报一个事件时必须恰好一位，见[平台事实](platform.md)。

## `DxgkDdiQueryDiagnosticTypesSupport`

```c
NTSTATUS
RkgDxgkQueryDiagnosticTypesSupport(IN_CONST_PVOID MiniportDeviceContext,
                                   INOUT_PDXGKARG_QUERYDIAGNOSTICTYPESSUPPORT pArg);
```

| 输入字段 | 处理 |
|---|---|
| `MiniportDeviceContext` | 适配器上下文；为空时回 `STATUS_INVALID_PARAMETER`，不计数、不写日志（没有对象可写） |
| `pArg` | 为空时回 `STATUS_INVALID_PARAMETER`，第一次写拒绝详情 |
| `DiagnosticCategory` | 必须是 0x1 或 0x2；其余取值回 `STATUS_INVALID_PARAMETER`，写出类别原值 |

| 输出字段 | 取值 |
|---|---|
| `NoninvasiveTypes` | 按支持表给出；本驱动恒为 0 |
| `InvasiveTypes` | 恒为 0 |

| 回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 两组出参已写 |
| `STATUS_INVALID_PARAMETER` | 适配器上下文、入参指针或类别不合法 |

## `DxgkDdiControlDiagnosticReporting`

```c
NTSTATUS
RkgDxgkControlDiagnosticReporting(IN_CONST_PVOID MiniportDeviceContext,
                                  IN_PDXGKARG_CONTROLDIAGNOSTICREPORTING pArg);
```

| 输入字段 | 处理 |
|---|---|
| `MiniportDeviceContext` | 同上 |
| `pArg` | 同上 |
| `DiagnosticCategory` | 同上 |
| `RequestedDiagnostics` | 必须是"非侵入 ∪ 侵入"的子集；超出时回 `STATUS_INVALID_PARAMETER`，写出类别、请求与支持集合的原值。0 一定受理 |

| 回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 请求集合已记进 `Dev->DiagRep.Enabled` |
| `STATUS_INVALID_PARAMETER` | 适配器上下文、入参指针、类别或请求集合不合法 |

集合以外的一律视为关，因此受理时整份覆盖已记下的值。请求为 0 表示关闭全部上报。

## 适配器状态与计数

| 字段 | 含义 |
|---|---|
| `Enabled[0]`、`Enabled[1]` | `Notifications`、`Progressions` 最近一次受理的集合，按类别下标存 |
| `QueryCalls`、`ControlCalls` | 两个 DDI 各被调多少次（含被拒绝的调用） |
| `RejectSeen[3]` | 三个拒绝原因是否已写过详情行 |
| `RejectCount[3]` | 三个拒绝原因各被拒多少次 |

拒绝原因的下标依次是：0 入参指针为空，1 类别非法，2 请求不是子集。这三个计数与两个调用次数只进日志，不进 0xE01 的计数块。

## 日志行

| 日志行 | 级别 | 含义 |
|---|---|---|
| `diag report: query category 0x<类别> -> noninvasive 0x<掩码> invasive 0x<掩码>` | I | 每次查询成功一行 |
| `diag report: query category 0x<类别> -> 0x<回码>` | I | 每次查询被拒一行；原因另见下一行 |
| `diag report: query category n/a -> 0x<回码>` | I | 入参指针为空 |
| `diag report: control category 0x<类别> requested 0x<掩码> -> 0x<回码>` | I | 每次受理或拒绝一行 |
| `diag report: control category n/a requested n/a -> 0x<回码>` | I | 入参指针为空 |
| `diag report: query rejected (pointer null): pArg NULL; further rejections of this reason are counted only` | W | 入参指针为空的第一次 |
| `diag report: query rejected (category not exactly one known bit): category 0x<类别> (one bit per call); …` | W | 类别非法的第一次 |
| `diag report: control rejected (category not exactly one known bit): category 0x<类别> …` | W | 同上 |
| `diag report: control rejected (not a subset of the supported types): category 0x<类别> requested 0x<掩码> supported 0x<掩码>; …` | W | 请求不是子集的第一次，写出三个原值 |
| `diag: stop device: diag report counts: query=<n> control=<n> enabled_notifications=<掩码> enabled_progressions=<掩码> rejected_pointer=<n> rejected_category=<n> rejected_subset=<n>` | I | 停止设备时打出；两个 DDI 都没被调过就没有这一行 |

- 两个拒绝原因的重复拒绝只累加计数，不再写行；停止设备时的 `rejected_*` 一格是累计次数（含写过详情的那一次）。
- `enabled_*` 用十进制写位掩码。本驱动的支持集合为空，只有请求 0 能受理，因此正常为 0。
- 两个 DDI 不套 `RkgLog*` 包装：它们自己写每次调用的行，包装会再写一行 `ddi: <名字> -> …`，两行重复。
