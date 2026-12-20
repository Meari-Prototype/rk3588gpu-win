---
id: DPA-OUT-CTRL
title: DP 控制器与链路训练
paths:
  - driver/dispout_dptgt.c
  - driver/dispout_core.c
  - driver/dispout_dp.h
  - driver/dispout_dp.c
  - test/hosttest_dp.c
  - test/run-dp.ps1
---
# DP 控制器与链路训练

AUX 通道与 DPCD、经 AUX 读 EDID、链路训练与降速重试、单流视频输出。多流（MST）不做。

- 文档状态：已实现，开发板上点亮通过：4 通道 5.4 Gbit/s 链路训练，3840×2160@60、2560×1440 与 1920×1080 出图（开发板实测）。

## 职责

- 负责：DP0 控制器的寄存器窗口识别、`PD_VO0` 电源域、VO0 与 DP0 的时钟、AUX 时钟分频与复位。
- 负责：AUX 通道（原生与 I2C-over-AUX）、DPCD 读写、经 AUX 读 EDID 的字节。
- 负责：链路参数的选择、完整链路训练、降速重试；训练中经连接器驱动的接口调组合 PHY 设速率与摆幅。
- 负责：单流视频的 MSA 与视频参数、视频流的开关；关输出与控制器复位。
- 负责：IRQ_HPD 的处理与每秒一次的链路守护。
- 不负责：VOP2 的视频端口、时钟、接口位与图层，归[显示目标接入](../target/README.md)（`DPA-OUT-TGT`）。
- 不负责：EDID 的解析与模式表，归 [EDID 读取与解析](../../../display/monitors/edid/README.md)（`DSP-MON-EDID`）与显示目标接入。
- 不负责：组合 PHY 的寄存器，归 [USB 与 DP 组合 PHY](../../typec/usbdp-phy/README.md)（`DPA-TC-PHY`）。
- 不负责：HPD 与引脚分配的来源，归 [Type-C 连接器驱动](../../typec/connector/README.md)（`DPA-TC-CONN`）。
- 不负责：DP 音频、HDCP 与多流。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 资源与上电 | `DPA-OUT-CTRL-RES` | 电源域、时钟、复位、控制器初始化；寄存器窗口由调用方映射后交入 | `driver/dispout_dp.c` |
| AUX 通道 | `DPA-OUT-CTRL-AUX` | AUX 传输、DPCD、EDID 字节 | `driver/dispout_dp.c`、`driver/dispout_dp.h` |
| 链路训练 | `DPA-OUT-CTRL-LINK` | 读能力、定上限、训练、降速 | `driver/dispout_dp.c`、`driver/dispout_dp.h` |
| 单流视频输出 | `DPA-OUT-CTRL-VIDEO` | MSA、视频参数、TU 计算、视频流开关 | `driver/dispout_dp.c`、`driver/dispout_dp.h` |
| IRQ_HPD 与链路守护 | `DPA-OUT-CTRL-WATCH` | 读链路状态、服务中断、重训 | `driver/dispout_dp.c` |
| 关输出 | `DPA-OUT-CTRL-OFF` | 关视频流、DPCD D3、关发送、复位 | `driver/dispout_dp.c` |

## 代码位置

本模块的代码已写成并编进 GPU 内核驱动。调用方是显示目标接入一侧（`driver/dispout_dptgt.c`、`driver/dispout_core.c`）：启动设备时映射并交入 DP0 的寄存器窗口，热插拔、换模式与关输出时调用本模块的入口。本模块在电脑上编译并通过主机单测，没有在开发板上运行过。

| 文件 | 内容 |
|---|---|
| `driver/dispout_dp.h` | DP0 的寄存器偏移与位；纯函数：AUX 请求的编码与应答的判读、DPCD 能力的解析、带宽判定与降速、训练的状态判读与调整、时序的核对、视频参数、EDID 块的核对（主机单测与驱动共用）；`RKG_DP` 状态与执行入口的原型 |
| `driver/dispout_dp.c` | DP0 控制器：上电与下电、AUX 传输、DPCD 读写、读能力、读 EDID、完整训练与降速、视频流开关、关输出、链路守护 |
| `test/hosttest_dp.c`、`test/run-dp.ps1` | 主机单测与运行脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Type-C 与交替模式](../../typec/README.md)（`DPA-TC`）、[HDMI 输出通路](../../../display/hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../../display/monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：状态、资源与上电、AUX、链路训练、视频输出、链路守护、关输出、并发、设计选择。
- [platform.md](platform.md)：本板用的 DP 控制器、热插拔输入、Windows 下的前提、固件交给系统时的状态、资源。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
