# Gamma 斜坡接口的参考

本文件写斜坡的类型判据、`SetTargetGamma` 的返回与日志、能力位与 VidPn 路径。

## 类型与尺寸

| 类型值 | 名称 | 判据 | 结果 |
|---|---|---|---|
| 0 | `UNINITIALIZED` | 不看数据 | 缺省斜坡，不视为表 |
| 1 | `DEFAULT` | 不看数据 | 缺省斜坡，不视为表 |
| 2 | `RGB256x3x16` | `DataSize` = 1536、数据指针非空 | 可用 |
| 3 | `DXGI_1` | `DataSize` = 12324、数据指针非空 | 可用 |
| 4 | `MATRIX_3x4` | `DataSize` = 49 204、数据指针非空；开关 `ColorTransform` = 1（缺省） | 可用：交给 [色彩变换矩阵](../../hdr/color-transform/README.md) 的按目标入口 |
| 5 | `MATRIX_V2` | — | 拒绝：本批不支持第 2 版矩阵 |
| 其他 | — | — | 拒绝：不认识的类型 |

`DataSize` 的期望值是 SDK 结构的字节数：1536 = 3 × 256 × 2，12324 = (2 + 1025) × 3 × 4。检查顺序是类型、数据指针、`DataSize`；空指针与大小不符各有独立的结果码。

## 浮点边界

`float` 按 IEEE 754 位型解成 Q16 定点，1.0 = 65536。

| 输入 | 结果 |
|---|---|
| NaN | 0 |
| 正无穷 | 1.0（夹到上限） |
| 大于 1 的数 | 1.0（夹到上限） |
| 负无穷、负数、负 0 | 0（夹到下限） |
| 非规格化数 | 0 |
| 缩放偏移之后越界 | 夹到 [0, 1] |

## 返回码与日志

`SetTargetGamma` 的拒因只有一份定义（`RkgDispCalcGammaRampCheck`），入口按它写日志；计数按原因分开（`RKG_DISP_TGT_GAMMA_FAIL_*`），含目标号越界、类型不支持、`DataSize` 不符、数据指针为空与目标 2（下标 7）。

| 输入 | 返回 | 日志（级别 W，同一原因只写第一次） |
|---|---|---|
| 类型 5、开关 `ColorTransform` 为 0 时的类型 4、或其它值 | `STATUS_NOT_SUPPORTED` | `disp.color: SetTargetGamma target <n> type <t> DataSize <n>: <原因>; only RGB256x3x16 (2) and DXGI_1 (3) are supported in this batch, nothing written` |
| `DataSize` 不符 | `STATUS_INVALID_PARAMETER` | `disp.color: SetTargetGamma target <n> type <t> DataSize <n>: DataSize does not match the gamma ramp type; nothing written` |
| 数据指针为空 | `STATUS_INVALID_PARAMETER` | `disp.color: SetTargetGamma target <n> type <t> DataSize <n>: gamma ramp data pointer is null; nothing written` |
| 目标号不小于 3，或不是已报告的目标 | `STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET` | `disp.color: SetTargetGamma target <n> is out of range (PortMask 0x<位图>); nothing written` |
| 目标 2（DP，开关 `DpPort` = 1 时报告） | `STATUS_NOT_SUPPORTED` | `disp.color: SetTargetGamma target 2 type <t> DataSize <n>: the dp target (vp0) has no gamma or color transform table in this driver; STATUS_NOT_SUPPORTED, nothing written (reason logged once, later ones counted)` |
| 显示关着 | `STATUS_SUCCESS` | `disp.color: SetTargetGamma target <n> ignored: display is off` |
| 换算失败（防御路径） | `STATUS_UNSUCCESSFUL` | `disp.color: SetTargetGamma target <n> type <t>: conversion failed (<原因>); nothing written` |
| 没有处置计划 | `STATUS_INVALID_PARAMETER` | `disp.color: SetTargetGamma target <n>: no plan (0x<结果码>); nothing written` |

每次成功的调用各写一行；多数行带目标号、类型值与 `DataSize`：

- 每次请求一行：`disp.color: SetTargetGamma target <n> type <t> DataSize <字节> on port <p> (vp<v>): 1D table <期望状态>, <处置> (<结果>), 3D LUT <3D 表结果>`。期望状态是 `the system ramp`、`the identity ramp for range compression` 或 `table off`；处置是 `install`、`table off` 或 `store only`；只存不装时结果写 `pending`
- 只存不装：`...: <原因句子>; the ramp is stored and pending on port <p> (vp<v>)`。原因句子是 `clone mode: vp2 scans both targets, the target 1 ramp is stored until vp1 lights again`、`the target is not connected, the ramp is stored until it connects`、`the target port is in standby, the ramp is stored until the port lights` 或 `the port is not in the port mask or the gamma window is not mapped`
- 装表超时或读回不一致：`disp.color: SetTargetGamma target <n> type <t>: 1D table on port <p> failed (<结果名>); the ramp stays pending`，返回 `STATUS_UNSUCCESSFUL`

停止设备的颜色计数行见 [Gamma 查找表](../gamma-lut/reference.md) 的“日志行”一节；其中的 `target ramps`、`stored`、`rejected` 三项由本模块计数。

## 能力位

`DXGK_DRIVERCAPS` 的 `GammaRampCaps` 与 `ColorTransformCaps` 是同一个联合。显示开着、Gamma 窗口已映射、开关 `GammaLut` 不为 0 时置 `Gamma_Rgb256x3x16` 与 `Gamma_Dxgi1` 两位，值为 `0x3`；开关 `ColorTransform` 为 1 且至少一个口有 3D 表缓冲时再加 `Transform_3x4Matrix`（`0x4`），值为 `0x7`。任一条件不满足时保持 0。

日志行是 `qai: DRIVERCAPS preemption granularity ... , gamma ramp caps 0x00000003`；`ColorTransform` 为 1（缺省）时末项是 `0x00000007`，开关为 0 或窗口没映射时是 `0x00000000`。

## 用户态能力

| 字段 | 报告的值 | 理由 |
|---|---|---|
| `ScaleAndOffsetSupported` | `true` | `DXGI_1` 斜坡包含 `Scale` 与 `Offset`，内核换算时先把它们作用在输入上，再查曲线 |
| `MinConvertedValue`、`MaxConvertedValue` | `0.0`、`1.0` | 10 位表项的满量程对应 [0, 1] |
| `NumGammaControlPoints` | `1025` | 1025 个点把 [0, 1] 分成 1024 段，末点正好等于 1.0 |
| `ControlPointPositions[i]` | i / 1024，i 取 0～1024 | 与查找表的 1024 项一一对应 |

`DXGI_1` 的曲线是 1025 个点，`DXGI_GAMMA_CONTROL_CAPABILITIES.ControlPointPositions` 的数组就是 1025 项。

## VidPn 路径

路径的 `GammaRamp.Type` 接受 0～3：0、1 是缺省斜坡，2、3 是本批支持的两种表；开关 `ColorTransform` 为 1 时另接受 4（3×4 矩阵）。字段核对在 `RkgDispCalcPathFieldCheck` 里统一做，5 与其它值、开关为 0 时的 4 拒绝并写拒因日志（`gamma ramp type = <值>`）。`CommitVidPn` 提交成功后，对类型 2、3 的路径调用同一个按目标入口装表，开关为 1 时类型 4 也调用同一个入口；类型 0、1 不动，缺省斜坡由 `SetTargetGamma` 单独送。装表失败不回滚提交。
