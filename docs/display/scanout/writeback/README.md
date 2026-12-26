---
id: DSP-SCAN-WB
title: 画面回读
paths:
  - driver/dispout_regs.h
  - driver/dispout_wb.h
  - driver/dispout_wb_calc.c
  - driver/dispout_wb.c
  - driver/escape.c
  - driver/dispout_core.c
  - driver/dispout_pwr.c
  - driver/vopmmu.h
  - driver/vopmmu.c
  - driver/vopmmu_calc.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_disp.h
---
# 画面回读

用 VOP2 的写回通道把一个视频端口混合后的画面写进内存，经诊断 Escape 交给板上取帧工具判读；开发板判据据此代替看屏。

## 职责

- 按源时序与缓冲算出写回输出的宽度、高度、行距与字节数：宽度取 `min(源宽, 1920)` 并向下取 16 的倍数，源高超过 1080 时隔行丢一半。
- 算出 x 方向双线性缩小的因子、写回 FIFO 的阈值，以及 `WB_CTRL0`、`WB_XSPD_FACTOR` 与 `LUT_PORT_SEL` 的 `[9:8]` 写值。
- 查出 x 缩放位（`WB_CTRL0` bit7）的极性：厂商内核与 TRM 的写法相反，第一次取帧之前用一次校准请求判出是哪一种。
- 取帧：整段缓冲先填哨兵，按寄存器与帧开始的次序写出，再把缓冲读回，核对"期望字节数之后"仍是哨兵。
- 把结果经管理级、Level 2 的诊断 Escape 0xE10 交给用户态；是否允许访问由 `Parameters\DiagPhysAccess` = 1 控制。

## 边界

- 不改扫描时序、图层、颜色与后处理。写回是叠加输出的旁路，取帧前后的出图状态只记录、不改写。
- 写回看到的是叠加之后、后处理之前的 8 位数据，证明不了线上的位深、抖动、输出转换与信息帧；那几项读寄存器判，归 [颜色与 Gamma](../../color/README.md) 与 [HDR 信号](../../hdr/hdr10-signaling/README.md)。
- 取帧缓冲的地址与页表归[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）的 vop_mmu 自管区；本模块只用那一段 IOVA。
- 诊断 Escape 的信封、码表与权限归[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)（`KMD-DIAG`）；本模块只提供 0xE10 的请求格式与结果。
- 把画面判成场景色、HDR10 灰块或 NV12 方块的是板上工具 `capprobe`，归[测试与诊断工具](../../../testing/README.md)；本模块只给原值与几何。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_regs.h` | 写回寄存器偏移与位：`WB_CTRL0`、`WB_XSPD_FACTOR`、`WB_YRGB_MST`、`WB_CBR_MST`、`LUT_PORT_SEL` 的 `[9:8]`、`CFG_DONE` 的写回提交位、`VAR_FREQ_CTRL` 与系统中断 0 的三位 |
| `driver/dispout_wb.h` | 纯函数原型、计划与尾段结构、极性码、校准结论码、拒绝原因码 |
| `driver/dispout_wb_calc.c` | 纯函数实现：`RkgDispCalcWbPlan`、`RkgDispCalcWbLutPortSel`、`RkgDispCalcWbCalibVerdict`、`RkgDispCalcWbTailCheck`、`RkgDispCalcWbWhyName`、`RkgDispCalcWbArg`、`RkgDispCalcWbGate`、`RkgDispCalcWbReadRange` |
| `driver/dispout_wb.c` | 执行层与 Escape 0xE10：取 8 MiB 缓冲、校准、取帧、读出、释放；停设备与进休眠时释放缓冲 |
| `driver/escape.c` | WDDM 段的分发：`RkgEscDispWb` 一项 |
| `driver/dispout_core.c` | 停设备的路径在关分页之前释放取帧缓冲 |
| `driver/dispout_pwr.c` | 适配器进 D3（休眠）时释放取帧缓冲 |
| `driver/vopmmu.h` | 取帧缓冲的固定 IOVA `RKG_VOPMMU_WB_BASE` / `RKG_VOPMMU_WB_SIZE` 与区间编号 `RKG_VOPMMU_SELF_WB` |
| `driver/vopmmu.c` | 自管缓冲的槽位数（3：光标、蓝屏与取帧缓冲） |
| `driver/vopmmu_calc.c` | `RkgVopMmuCalcSelfInterval` 认出取帧缓冲这一段 |
| `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_wddm_disp.h` | 0xE10 的码表一行与 §16i 的入出参 |

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `Parameters\DiagPhysAccess` | 1 = 允许诊断 Escape 用物理地址与大块缓冲；0 = 拒绝 | 不写（发行版 INF 不写） | 每笔 Escape 0xE10 判定之前重读 |

开发板安装脚本写 1；发行版安装没有这个值，所以画面回读在发行版上按"开关不是 1"拒绝，原因写进日志。开关在运行时改值不必重启 GPU 设备。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：两个微模块（计划与执行）的流程、数据归属、并发与设计选择。
- [platform.md](platform.md)：写回寄存器的位、厂商内核的取帧次序、x 缩放位两种写法的原文。
- [testing.md](testing.md)：主机单测表、开发板判据与验证记录。
