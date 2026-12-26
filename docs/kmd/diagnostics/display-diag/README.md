---
id: KMD-DIAG-DDIAG
title: 显示诊断接口
paths:
  - driver/dispdiag.h
  - driver/dispout_diag_calc.c
  - driver/dispout_diag.c
  - driver/dispout.h
  - driver/dispout_diagout.h
  - driver/ddi.c
  - driver/ddi_misc.c
  - driver/rk3588gpu.h
  - driver/qiname.h
  - test/hosttest_core.c
  - test/hosttest_disp.c
---
# 显示诊断接口

本模块交出 Windows 的显示诊断接口 `DXGK_DISPLAY_DIAGNOSTICS_INTERFACE` 第 1 版：系统按目标查询显示器与链路的现状，驱动按本驱动已有的状态如实回答。两个读法（非侵入、侵入）与诊断类 Escape 0xE04 的第 2 版诊断段用同一个快照函数与同一组映射函数，两处结论一致。

## 职责

- 负责：在 `DxgkDdiQueryInterface` 收到 `{962639F3-E9DC-42AB-94EB-06516DECA126}` 时交出版本 1、48 字节的接口，含适配器上下文、两个引用函数与两个读法。
- 负责：非侵入读法按目标报告连接态、盖子、拓扑、链路状态与模式设置；侵入读法报告显示器就绪、扫描状态、采样伽马与颜色矩阵、扫描缓冲内容、硬件错误与带宽。每个字段的取法与理由见 [design.md](design.md)。
- 负责：两个读法的入参判定、拒绝原因、调用计数与日志。
- 不负责：诊断报告的两个 DDI（面板自刷新与同步锁的类型），归[诊断报告](../diag-report/README.md)。
- 不负责：0xE04 的第 1 版布局与权限，归[诊断类 Escape](../diag-escapes/README.md)；本模块的映射结果只作为它的第 2 版诊断段。

## 组成

本模块不划分微模块，按"交出接口"与"两个读法"分节，详见 [design.md](design.md)。取快照与算字段分成两层：`driver/dispout_diag.c` 只取原始量，`driver/dispout_diag_calc.c` 的纯函数按原始量计算要回的值。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 系统什么时候查询接口、什么时候调两个读法 | [dxgkrnl 的其它规则](../../../external/dxgkrnl/other.md#诊断与性能数据)与本目录 [platform.md](platform.md) |
| 采样伽马与颜色变换本身（LUT 与 3D 表怎么写） | [显示输出的颜色](../../../display/color/README.md) |
| 链路训练与 DPCD 读数 | [显示输出的链路](../../../display/hdmi/frl/README.md)与 DP 模块 |
| 两个读法的调用计数与拒绝计数 | 本模块记在适配器上下文里，停止设备时写成一行日志。它们不进 0xE01 的计数块 |
| 0xE04 第 2 版的出参容量选择与工具打印 | [诊断类 Escape](../diag-escapes/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispdiag.h` | 快照 `RKG_DISP_DIAG_SNAP`、两个读法的镜像结构、四个映射函数与接口判定 `RkgDispDiagIfaceVerdict`；纯头，不包含 `ntddk.h` |
| `driver/dispout_diag_calc.c` | 四个纯函数：两个映射、伽马采样、`float` 位型换算 |
| `driver/dispout_diag.c` | 取快照 `RkgDispDiagCollect`、接口的交出 `RkgDispDiagProvideInterface`、两个引用函数与两个读法；另填 0xE03 的线路、Present、多平面翻页计数、Gamma 与 DP 五块（`driver/escape.c` 的块表转调） |
| `driver/dispout_diagout.h` | `RkgDispDiagCollect` 与 `RkgDispDiagProvideInterface` 的原型，与五个 `RkgDisp*StateFill` 的原型（只由 `driver/dispout.h` 包含） |
| `driver/ddi.c`、`driver/ddi_misc.c` | `RkgDxgkQueryInterface` 的 GUID 分支（`ddi_misc.c`）；停止设备时打出计数行（`ddi.c`） |
| `driver/rk3588gpu.h` | 设备上下文末尾的 `RKG_DISP_DIAG_DEV DispDiag` 与原因枚举 |
| `driver/qiname.h` | 接口名表里 `display diagnostics` 一行（交出时不写原因） |
| `test/hosttest_core.c` | 接口判定的单测（节名 `KMD-DIAG-DDIAG interface`）与名表一行 |
| `test/hosttest_disp.c` | 快照映射、伽马采样与 `float` 位型的单测（节名 `KMD-DIAG-DDIAG`） |

## 依赖

- 依赖系统在每次启动适配器时查询一次接口，并把 `Context` 原样交回两个读法。系统怎样核对接线见 [platform.md](platform.md)。
- 依赖显示上下文（`Dev->Disp`）：只渲染档与 MCDM 档没有显示上下文，接口不交出，系统当作本驱动不提供。
- 依赖 DP 模块的 `RkgDpDpcdRead` 读 DPCD 0x600，依赖 `RkgDispLinkQuery` 取 0xE04 的链路记录；两者都只读。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [reference.md](reference.md) | 接口的交出、两个读法的入参出参、回码、日志行与计数字段；快照每一栏的来源 |
| [design.md](design.md) | 每个输出字段怎样得出、为什么这样取、持锁与 IRQL、与 0xE04 的关系 |
| [platform.md](platform.md) | 系统一侧的规则：GUID、版本与大小、查询与调用时机、元素与目标数的上限、IRQL 与锁 |
| [testing.md](testing.md) | 电脑上的单测、开发板上的触发与判读、判据与验证记录 |
