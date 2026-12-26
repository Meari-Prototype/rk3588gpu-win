---
id: DSP-SCAN-PFN
title: 周期帧通知
paths:
  - driver/dispout_pfn.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_vrr.h
  - driver/dispout_vrr_calc.c
  - driver/dispout_irq.c
  - driver/dispout_calc.c
  - driver/dispout_vop2.c
  - driver/dispout_core.c
  - driver/ddi.c
  - driver/ddi_disp.c
  - driver/rk3588gpu.vcxproj
---
# 周期帧通知

本模块实现两个周期帧通知的 DDI：系统按目标与"垂直同步之前多少时间"登记一项通知，驱动在每帧的对应扫描行由行标志中断上报一次，系统据此唤醒等待的呈现。

## 职责

- 开关 `Parameters\PeriodicFrame` 为 1（缺省）时，在显示变体挂 `DxgkDdiCreatePeriodicFrameNotification` 与 `DxgkDdiDestroyPeriodicFrameNotification`；写 0 可关闭。
- 把系统给的 `Time`（100 ns，垂直同步之前的偏移）换算成扫描行，写进本口 `LINE_FLAG` 的比较行 1（`NUM1`），并打开行标志 1 中断。
- 每个目标最多 4 项通知，共 12 项的表在上下文里预分配；同一目标的各项共用一条比较行。
- 帧开始（场）中断里读一次当前行记作帧开始行，比较行从这一行往前推。
- 行标志 1 中断在 ISR 里只计数与置位，DPC 里按类型 14 对每个通知各上报一次。
- 停设备时撤掉行标志 1 的使能、清表并写计数。

## 边界

- 每口的 `LINE_FLAG` 只有 `NUM0`（场有效结束行）与 `NUM1` 两条比较值，本模块只用 `NUM1`；`NUM0` 归[视频端口与图层](../../hdmi/vp-layers/README.md)的时序写组。
- 帧开始（场）中断、中断镜像与 `ControlInterrupt` 归[垂直同步中断](../vsync/README.md)；本模块只增加行标志 1 这一位与两个 ISR 分支。
- 名义时序与帧长归[可变刷新率](../vrr/README.md)；本模块只读它记下的像素时钟、`htotal` 与总行数。
- 系统侧的栅栏对象由系统创建与分配，本模块只按通知上报一次类型 14，不读栅栏值 `[推断]`。
- 探针 `kmtprobe pfn` 归[测试与诊断工具](../../../testing/board/kmt-tools/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 建与毁 | `DSP-SCAN-PFN-OBJ` | 开关与挂表、参数检查、同目标行号一致、4 项上限、12 项表、句柄编码、计数与日志 | `driver/ddi_disp.c` 的 `RkgPfnReadSwitch`、`RkgPfnSwitchOn` 与 `driver/ddi.c` 的挂表处；`driver/dispout_pfn.c` 的 `RkgDispCreatePeriodicFrameNotification`、`RkgDispDestroyPeriodicFrameNotification`、`RkgDispPfnInit`、`RkgDispPfnDestroy`、`RkgDispPfnMask`；`driver/dispout_vrr.h` 的 `RkgPfnCalcHandle`、`RkgPfnCalcHandleIndex` |
| 行号与行标志 | `DSP-SCAN-PFN-LINE` | `Time` 换算成行、帧开始行、`NUM1` 的写组、换模式与恢复接管时重算 | `driver/dispout_vrr.h` 的 `RkgPfnCalcLine`；`driver/dispout_pfn.c` 的 `RkgDispPfnLineForTarget`、`RkgDispPfnRearmLines`、`RkgDispPfnRecomputeLocked`；`driver/dispout_vop2.c` 的 `RkgDispPfnWriteLine` 与时序写组；`driver/dispout_dp.c` 的点亮 |
| 中断与上报 | `DSP-SCAN-PFN-IRQ` | `LINE_FLAG1` 的认领、帧开始行、DPC 的日志与类型 14、镜像与 `INT_EN` | `driver/dispout_pfn.c` 的 `RkgDispIsrPfnLine1`、`RkgDispIsrPfnFrameStart`、`RkgDispPfnDpc`、`RkgDispPfnArm`、`RkgDispPfnDisarm`；`driver/dispout_irq.c` 的两个 ISR 分支与 `RkgDispIrqApply`；`driver/dispout_calc.c` 的 `RkgDispCalcIrqRearmPorts` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_pfn.c` | 两个 DDI 的本体、行标志的写入口、重算比较行的工作项、两个 ISR 分支与 DPC |
| `driver/dispout.h` | 成员 `RKG_DISP.Pfn` 与原型（"周期帧通知"一节） |
| `driver/dispout_state.h` | 类型 `RKG_DISP_PFN`（12 项表、每目标项数、帧开始行、四个待办位、计数与拒绝去重）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_vrr.h` | `RKG_PFN_*` 常量、`RkgPfnCalcLine`、`RkgPfnCalcHandle`、`RkgPfnCalcHandleIndex`、镜像的行标志位 |
| `driver/dispout_vrr_calc.c` | 行号与句柄编码的纯函数 |
| `driver/dispout_irq.c` | 两个 ISR 的 `LINE_FLAG1` 分支与帧开始行；DPC 的调用；`RkgDispIrqApply` 按镜像写 `INT_EN` |
| `driver/dispout_calc.c` | `RkgDispCalcIrqRearmPorts` 把行标志位当作打开条件 |
| `driver/dispout_vop2.c` | 时序写组里的 `NUM1`；`RkgDispPfnWriteLine`；目标 2 点亮后的重写 |
| `driver/dispout_core.c` | 建上下文初始化、停设备的两步 |
| `driver/ddi.c`、`driver/ddi_disp.c` | 开关读取与 `RkgPfnSwitchOn`（`ddi_disp.c`）；挂表（`ddi.c`） |
| `driver/rk3588gpu.vcxproj` | 源文件的编译项 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：三个微模块的触发条件、流程、并发与设计选择。
- [platform.md](platform.md)：系统对 `Time` 的规则、VOP2 的行标志与帧开始中断、两台 HDMI 显示器的判读。
- [reference.md](reference.md)：开关、日志行原文、`Time` 与句柄的编码、计数器与常量。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
