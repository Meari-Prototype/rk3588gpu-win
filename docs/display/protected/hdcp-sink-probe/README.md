---
id: DSP-PROT-SINK
title: 接收端 HDCP 能力探测
paths:
  - driver/dispout_ddc.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_mode_k.h
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_disp.h
  - test/hosttest_disp.c
  - test/run-disp.ps1
---
# 接收端 HDCP 能力探测

显示器是否支持 HDCP，要看它 HDCP 接收端报告的三个状态字节。本模块在诊断需要时经显示器的 DDC 只读这三个字节并解码，判定“支持 HDCP 1.x 与 2.2、是否中继器”，供诊断工具显示。只读，不开始认证。按三套机制分成三个微模块。

## 职责

- 按需读一次：I2C 从机 `0x3A` 的 `0x40` Bcaps、`0x00`～`0x04` Bksv、`0x50` HDCP2Version，按这个顺序逐字节读（`RkgDispDdcHdcpRead`，`driver/dispout_ddc.c`）。
- 解码：Bksv 40 位里恰好 20 个 1 = 支持 HDCP 1.x；Bcaps bit6 = 中继器、bit5 = KSV FIFO 就绪；HDCP2Version bit2 = 支持 HDCP 2.2，没读到记“未知”（`RkgDispCalcHdcp*`，`driver/dispout_calc.c`）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/include/drm/display/drm_hdcp.h]`。
- 只由管理级诊断 Escape `0xE05` 调用，结果经它交给 `gpudiag.ps1 hdcp`；每次读在内核日志写一行结果（结果码、`ksv-ones`、三处读数的原值与两个计数）。Escape 的码与信封规则见 [诊断类 Escape](../../../kmd/diagnostics/diag-escapes/reference.md)；出参逐字段的含义、八个结果码与日志行见 [reference.md](reference.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 逐字节读三个状态字节 | `DSP-PROT-SINK-DDC` | 入口检查、映射、时钟守卫、HPD、DDC 锁、I2CM 按需初始化、软复位之后的吸收传输、按序读三处寄存器、收尾与失败行 | `driver/dispout_ddc.c` 的 `RkgDispDdcHdcpRead`、`RkgDispDdcHdcpWhy`；共用的传输架子 `RkgDispDdcXferStart`、`RkgDispDdcXferStop`、`RkgDispDdcInit`、`RkgDispDdcFlush`、`RkgDispDdcRecover`、`RkgDispDdcReadByte` |
| 解码与结果码 | `DSP-PROT-SINK-DEC` | Bksv 的 1 的个数、HDCP 1.x 与 2.2 判定、中继器位，按读数与失败原因归八个结果码 | `driver/dispout_calc.c` 的 `RkgDispCalcHdcpKsvOnes`、`RkgDispCalcHdcp14`、`RkgDispCalcHdcpRepeater`、`RkgDispCalcHdcpKsvFifoReady`、`RkgDispCalcHdcp22`、`RkgDispCalcHdcpResult`、`RkgDispCalcHdcpResultName`；`driver/dispout_mode_k.h` 的 `RKG_DISP_HDCP_PROBE` 与 `driver/dispout_calc.h` 的 `RKG_DISP_HDCP_*` |
| 诊断 Escape 与出参 | `DSP-PROT-SINK-ESC` | `0xE05` 的入参与出参、查询体、端口号拒绝与没有显示上下文的结果 | `driver/dispout_ddc.c` 的 `RkgDispHdcpQuery`；`driver/escape.c` 的 `RkgEscDispHdcp`；`driver/rk3588gpu_wddm.h` 的 `rkgpu_esc_hdcp_in`、`rkgpu_disp_hdcp` |

## 边界

- 只读、不认证：会开始认证的寄存器（`0x10`、`0x18`、`0x60`、`0x70`、`0x80`）与控制器自带的 HDCP 引擎寄存器一个都不访问，清单见 [platform.md](platform.md) 的“不访问的寄存器”一节。
- 按需、不自动：插拔、启动、换模式与每帧翻页的路径不读取；只有诊断 Escape 触发。
- 不报告给 OPM：本驱动对 OPM 接口返回不支持，能力汇总行写 `HDCP not implemented`，探测结果不改变这一行（见 [OPM 如实回答](../opm/README.md) 的“受保护内容能力汇总行”，`DSP-PROT-OPM`）。
- 应用访问不到这条路径：本驱动不提供 I2C 接口，探测只经管理级诊断 Escape `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_i2c_receive_data_from_display]`。
- Bksv 原值不进日志、不进出参、不保存：它是每台显示器唯一的标识，只计算 1 的个数。
- HDCP 链路加密本身不做，归 [HDCP 加密](../hdcp-encryption/README.md)（`DSP-PROT-HDCP`）；本模块只回答接收端报告什么。

## 代码位置

- 读：`driver/dispout_ddc.c` 的 `RkgDispDdcHdcpRead`，复用同文件按从机地址的传输架子（`RkgDispDdcXferStart`、`RkgDispDdcXferStop`，与读 EDID、SCDC 读写共用）。
- 解码与结果码：`driver/dispout_calc.c` 末尾的 `RkgDispCalcHdcp*` 纯函数；结构在 `driver/dispout_mode_k.h` 的 `RKG_DISP_HDCP_PROBE`（只经 `driver/dispout.h` 包含），码表 `RKG_DISP_HDCP_*` 在 `driver/dispout_calc.h`。
- 查询体与 Escape：`driver/dispout_ddc.c` 的 `RkgDispHdcpQuery`，`driver/escape.c` 的 `RkgEscDispHdcp`；出参与入参在 `driver/rk3588gpu_wddm.h` 的 `rkgpu_disp_hdcp`、`rkgpu_esc_hdcp_in`。
- 主机单测：`test/hosttest_disp.c` 的 HDCP 解码一组（`test/run-disp.ps1`），不用上板；单测覆盖与开发板步骤见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md) 的“依赖”一节。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| `README.md` | 职责、边界、组成、代码位置与依赖（本文件） |
| [design.md](design.md) | 三个微模块的流程、解码判定、加锁规则与设计选择 |
| [platform.md](platform.md) | HDCP 端口的地址、三个寄存器、不访问的寄存器与时间 |
| [reference.md](reference.md) | 诊断 Escape 0xE05 的出参、八个结果码与日志行 |
| [testing.md](testing.md) | 单测覆盖、开发板步骤与验证记录 |
