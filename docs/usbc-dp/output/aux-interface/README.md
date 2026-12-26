---
id: DPA-OUT-AUXI
title: DP AUX 系统接口
paths:
  - driver/dispout_dpaux.c
  - driver/dispout_dp.h
  - driver/dispout_dp.c
  - driver/ddi_misc.c
  - test/hosttest_dp.c
  - test/run-dp.ps1
---
# DP AUX 系统接口

实现 DXGK_DP_INTERFACE，系统经它读写 DPCD 与 AUX 上的 I2C。

- 文档状态：现状。

## 职责

- 负责：在 `DxgkDdiQueryInterface` 交出 `GUID_DXGK_DP_INTERFACE`：一个 DP 根端口（DP0）、DP 1.4。
- 负责：系统读 DPCD（只放行读，一笔最多 16 字节）与经 AUX 读写 I2C（写只放行 MCCS 的 `0x6E`）。
- 负责：报目标 2 的 DP 相对地址（根端口 0、直连、`NumLinks` 为 0）。
- 负责：两处缓存回答：DPCD 的 `0x000`～`0x00F` 与 E-DDC 的 EDID 读。
- 不负责：驱动自己的 DPCD 读写、读 EDID 与链路训练，归[DP 控制器与链路训练](../controller/README.md)（`DPA-OUT-CTRL`）。两条路径共用同一个 AUX 通道与同一个 `Dp->AuxLock`。
- 不负责：EDID 的解析与模式表，归 [EDID 读取与解析](../../../display/monitors/edid/README.md)（`DSP-MON-EDID`）与[显示目标接入](../target/README.md)（`DPA-OUT-TGT`）。
- 不负责：边带消息。系统的边带请求只用于转接头与转接头后面的设备，本芯片的 DP0 只支持单流，一律返回 `STATUS_NOT_SUPPORTED`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_dpaux.c` | 五个 DDI：`RkgDpAuxiQueryDPCaps`、`RkgDpAuxiGetDPAddress`、`RkgDpAuxiAuxIoTransmission`、`RkgDpAuxiI2cIoTransmission`、`RkgDpAuxiSbmTransmission`；入口的共同核对、缓存回答与拒绝日志 |
| `driver/dispout_dp.h` | 入参核对与请求序列的纯函数（`RkgDpCalcAuxIoCheck`、`RkgDpCalcI2cIoCheck`、`RkgDpCalcI2cIoPlan`）、原因码与名字、`RKG_DP` 的 `AuxiCalls`、`AuxiReasonSeen`、`AuxiReasonCount` 三个计数（主机单测与驱动共用） |
| `driver/dispout_dp.c` | 两个通用入口 `RkgDpAuxRead`、`RkgDpI2cTransfer`，整段持 `AuxLock` |
| `driver/ddi_misc.c` | `RkgDxgkQueryInterface` 的一支：核对版本、大小、空指针与 `PortMask`，填表 |
| `test/hosttest_dp.c`、`test/run-dp.ps1` | 主机单测（`DPA-OUT-AUXI` 组）与运行脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Type-C 与交替模式](../../typec/README.md)（`DPA-TC`）、[HDMI 输出通路](../../../display/hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../../display/monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：五个 DDI 的分工、入参的判定次序、I2C-over-AUX 的请求序列、缓存、锁与 IRQL、设计选择。
- [reference.md](reference.md)：五个 DDI 的入参、返回值与日志行，计数器，开关，限制。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
