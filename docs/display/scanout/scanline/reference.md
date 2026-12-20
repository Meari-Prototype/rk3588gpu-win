# 扫描行查询的参考

本文件写 DDI 的返回值、日志行与系统要的行号范围。

## 系统要的行号范围

- `ScanLine` 报的是有效区内的行号，范围 0 到有效高减一。
- 行号的 0 是第一个有效行，不是帧首：行计数（`dsp_vcnt`）的 0 是场同步起点，换算时减掉有效区起始行（`DSP_VACT_ST_END` 高半字）。1080p60 的起始行是 41，所以帧首之后的第 41 个计数才报第 0 行。
- 扫描位置在消隐区时，`InVerticalBlank` 置真，行号报最后一个有效行。
- 目标号认已向系统报告的目标：0（VP2）、1（VP1）与开关 `DpPort` = 1 时的 2（VP0）；其它值返回 `STATUS_INVALID_PARAMETER`。

## 返回值

| 情况 | 返回值 |
|---|---|
| 成功 | `STATUS_SUCCESS`，两个字段都已填 |
| 句柄或参数为空 | `STATUS_INVALID_PARAMETER` |
| 没有显示上下文 | `STATUS_NOT_IMPLEMENTED` |
| 目标号不小于 3，或不是已报告的目标 | `STATUS_INVALID_PARAMETER` |
| 目标 0 而第一个口没接管；目标 1 而第二个口没点亮；目标 2 而 VP0 没有生效的模式 | `STATUS_DEVICE_NOT_READY` |
| 没有同步或帧长不可用 | `STATUS_DEVICE_NOT_READY` |

- 没有开关单独控制这个 DDI，它的开关是 `GpuDisplay`。
- 它与垂直同步中断成组：`ControlInterrupt` 与 `GetScanLine` 要么都不实现，要么都实现。见
  [组 DDI 的成组约束](../../../external/dxgkrnl/vidpn-modes.md#组%20DDI%20的成组约束)。

## 日志行

前缀 `disp.flip:`，与翻页共用。

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.flip: scanline rejected (#1): target 3 is not a reported target (reported target mask 0x7)` | W | 目标号不小于 3，或不是已报告的目标；同一行写出已报告的目标位图 |
| `disp.flip: scanline not available (#1): target 2, the dp target is not lit (vp0 has no applied mode)` | W | 目标 2 的 VP0 没有生效的模式 |
| `disp.flip: scanline not available (#1): target 0, the first port was not taken over (firmware scan address not usable)` | W | 没有 VOP2 映射，或读回的固件扫描地址不可用 |
| `disp.flip: scanline not available (#1): target 1, the second port is not lit` | W | 第二个口没有点亮 |
| `disp.flip: scanline not available (#1): target 1 vp 1 vsync … period … total lines … active lines …` | W | 数据不足，同一行给出目标、VP 与四个输入 |
| `disp.flip: scanline not available (#1): target 0 vp 2 interlaced vcnt … total lines … active lines … field1 start … field lines …` | W | 隔行的行计数或两场的行数自相矛盾（含 `DSP_VACT_ST_END_F1` 还是旧值），同一行给出五个输入 |
| `disp.flip: scanline: target 0 vp 2 line 500 of 1080 active (total 1125, vsync period 166667 qpc, vblank 0, phase 41 vcnt 541)` | I | 本目标每 2 秒最多一行（目标 2 写 `vp 0`）。`phase` 是有效区起始行，`vcnt` 是记这一行时读的 `dsp_vcnt`，两者之差应等于 `line`（差几行是这次读比估算晚了一点） |

- 成功按时间限频：每个目标每 2 秒最多一行（`RKG_DISP_SCAN_LOG_GAP_MS` = 2000），因为这条路径随时可被调，逐条记会灌满日志；不按调用进程，这个 DDI 不在调用方的进程上下文里进来，Pid 换不动。
- `#N` 是失败的累计次数（所有目标合计）。失败前 4 次逐条记 'W'，之后降 'D'。
- 日志里的 `total` 与 `active` 就是换算用的总行数与有效行数。

## 计数器

本模块没有计数器，0xE03 里也没有扫描行的字段。
