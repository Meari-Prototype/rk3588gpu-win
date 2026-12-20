---
id: DPA-OUT
title: DP 输出
paths: []
---
# DP 输出

本中模块在 GPU 内核驱动里实现 DP0 输出：DP 控制器与链路训练，以及作为第三个显示目标接入现有的显示代码。

- 文档状态：设计。

## 两个小模块怎样配合

| 时机 | [显示目标接入](target/README.md)（`DPA-OUT-TGT`） | [DP 控制器与链路训练](controller/README.md)（`DPA-OUT-CTRL`） |
|---|---|---|
| 连接器报告 HPD 为高 | 唤醒热插拔线程，调控制器读能力与 EDID，建模式表，报告连接 | `PD_VO0`、时钟、复位、PHY 上电；读 DPCD 与 EDID |
| 系统提交含目标 2 的路径 | V0PLL、VP0 时序、接口位、CLUSTER0、提交 VP0 | 链路训练，写视频参数，打开视频流 |
| IRQ_HPD 或每秒一次 | — | 读链路状态，必要时重训 |
| 拔出、子设备 D3、停止设备 | VP0 待机，清 DP0 接口位，报告断开 | 关视频流、DPCD D3、PHY 下电、控制器复位 |

- 状态：显示目标接入持有 `Tgt[2]` 与模式表，DP 控制器持有 `RKG_DP`（链路参数、EDID 字节）。两者都挂在显示上下文上。
- 锁的顺序：`Disp->Lock` 内不发 AUX；DP 控制器的 `Dp->Lock` 先于 `Dp->AuxLock`。
- 组合 PHY 的 DP 侧操作经连接器驱动的接口调用，见 [Type-C 与交替模式](../typec/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [DP 控制器与链路训练](controller/README.md)（`DPA-OUT-CTRL`）：AUX 通道与 DPCD、经 AUX 读 EDID、链路训练、单流视频输出。
- [显示目标接入](target/README.md)（`DPA-OUT-TGT`）：作为 GPU 内核驱动的第三个显示目标：视频端口绑定、按链路带宽过滤模式、热插拔上报。
- [DP 多流](mst/README.md)（`DPA-OUT-MST`）：RK3588 的 DP 控制器不支持多流传输（MST）：TRM 写明 DPTX 不支持 MST，控制器只配一路视频流，VOP2 只能为 DP0 选一个视频端口。
- [DP 音频](audio/README.md)（`DPA-OUT-AUD`）：DP0 的 I2S、SPDIF 音频输入与音频 SDP；ELD 与插拔交给音频驱动。
- [DP 线路格式与 HDR 信令](wire-hdr/README.md)（`DPA-OUT-HDR`）：YCbCr 4:4:4、4:2:2、4:2:0 与 10 位输出，VSC SDP 色度信息与 HDR 静态元数据 SDP。
- [DP AUX 系统接口](aux-interface/README.md)（`DPA-OUT-AUXI`）：实现 DXGK_DP_INTERFACE，系统经它读写 DPCD 与 AUX 上的 I2C。
- [DP 显示流压缩](dsc/README.md)（`DPA-OUT-DSC`）：DP 接口不支持 DSC。
- [USB4 上的 DP](usb4/README.md)（`DPA-OUT-USB4`）：本板没有 USB4，只有 USB 3.0 与 DP 1.4 交替模式。
<!-- docs-tree:end -->
