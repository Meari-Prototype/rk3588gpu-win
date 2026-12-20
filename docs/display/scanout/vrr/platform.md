# 可变刷新率的硬件与系统事实

本文件写系统对可变刷新率与不撕裂立即翻页的规则、VOP2 的总行数与当前行寄存器，以及两台 HDMI 显示器的判读。

VOP2 的寄存器偏移、影子寄存器与 `CFG_DONE` 的写读语义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，这里不重复。

## 系统的规则

| 规则 | 原文或头文件 | 出处 |
|---|---|---|
| 链路能力位 | `DXGK_MONITORLINKINFO_CAPABILITIES` 的 `VariableRefresh`，值 `0x800`，WDDM 2.6 起 | `[SDK: shared/d3dkmdt.h:2414-2416]` |
| 上报的 DDI | `DxgkDdiUpdateMonitorLinkInfo`，在 PASSIVE 调用 | `[SDK: shared/d3dkmddi.h:8893-8952]` |
| 不撕裂立即翻页的适用面 | "Drivers that support Variable Refresh Rate can support this flag." | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_plane_specific_input_flags]` |
| 在消隐内翻转 | "When FlipImmediateNoTearing is set, the driver should flip as soon as possible, but only within the blank period to avoid tearing." | 同上 |
| 已在消隐内时结束消隐 | "If the monitor is already in the blank period at the time of the flip request, the driver should immediately end the blank period and start the next frame immediately." | 同上 |
| 在有效区内时等有效区结束 | "If the monitor is in the active period, the flip needs to wait until the active period ends." | 同上 |
| 平面标志的位值 | `DXGK_PLANE_SPECIFIC_INPUT_FLAGS.FlipImmediateNoTearing`，值 `0x20` | `[SDK: shared/d3dkmddi.h:6297]` |
| 应用一侧 | `DXGI_PRESENT_ALLOW_TEARING`："Allowing tearing is a requirement of variable refresh rate displays."，同步间隔须为 0 | `[参考: ext-src/ms-dxgi-swapchain/dxgi-present.md:27]` |

- 系统只对报过 `VariableRefresh` 的驱动机发这一位。第 1 版与两个多平面叠加版本的入口结构里没有它，见[翻页的系统事实](../flip/platform.md#调用时机)。
- 不撕裂立即翻页的平面标志只出现在第 3 版的 `ppPlanes[i]->InputFlags`。第 1 版与多平面叠加版的入口不带这一位。

## VOP2 的事实

| 事实 | 字段与含义 | 位置 |
|---|---|---|
| 一帧的总行数 | `dsp_vtotal` `[28:16]`：面板显示扫描的垂直周期，即一帧的总行数 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330]` |
| 立即生效位 | `sw_dsp_vtotal_imd` bit15：总行数立即生效的使能，0 = 帧开始后生效，1 = 立即生效 | 同上 |
| 场同步结束行 | `dsp_vs_end` `[12:0]` | 同上 |
| 当前行 | `SYS_CTRL_STATUS0`～`3` 的 `[28:16]`：`dsp_vcnt0`～`3`，视频输出口的垂直计数器读数 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6063-6182]` |

- 当前行计的是整帧，帧首为 0，范围 0～总行数减一。
- TRM 没有写立即生效位为 1 时、写入值小于当前行会怎样。本模块用"写入值不小于当前行加保护行数"避开这一情形。
- TRM 没有写帧开始（场）中断在一帧的第几行触发，见[周期帧通知的硬件事实](../periodic-frame/platform.md#帧开始中断所在的行)。
- 瑞芯微内核在可变刷新率时把立即生效位置 1："config vtotal valid immediately except HDMI QMS-VRR" `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12707-12718]`。
- 瑞芯微内核按请求的固定刷新率改总行数，前肩随总行数一起变（`new_vfp = vfp + new_vtotal - vtotal`）`[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14907-14931、14937-14990]`。它没有"翻页时结束消隐"的实现，本模块的写入规则由系统的三条行为推出。
- 瑞芯微内核读当前行时连读两次、差不超过 1 才认，10 次不成立时取最后一次并报告 `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1935-1956]`。

## 两台 HDMI 显示器的判读

两台显示器的 EDID 都写在 `test/edid_test.c` 的 `g_EdidPixio`、`g_EdidBoardLinkr` 与 `g_EdidLinkr`；开发板上读回的前 128 字节与它们逐字节相同。

| 显示器 | 版本 | 特征字节 | 范围描述符 | 范围 | HF-VSDB 的 VRRmin、VRRmax | 结论 |
|---|---|---|---|---|---|---|
| Pixio PX27U Wave（HDMI） | 1.3 | `0x2A`，连续频率位 0 | 标志 `0x00`（GTF），偏移 `0x00` | 48～160 Hz | 0、0（有论坛块） | 不支持，原因 `hdmi vrr not implemented` |
| Linkr 1080P60（HDMI） | 1.3 | `0x0A`，连续频率位 0 | 标志 `0x00`，偏移 `0x00` | 30～75 Hz | 没有论坛块 | 不支持，原因 `hdmi vrr not implemented` |

- 两台都是 EDID 1.3，特征字节的连续频率位为 0，范围描述符是 GTF 而不是"只给范围"。即使链路是 DP，它们也会停在 `edid below 1.4`。
- 两个目标的结果因此与开关无关：`Parameters\Vrr` 为 1 时写能力行，能力位为 0；不设或为 0 时能力位同样为 0，也不写能力行。
- 显示器菜单里的 Adaptive-Sync 开关不改变 EDID 的这三项，因此不改变本驱动的结论；它的开与关没有作为判据。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 当前行可读 | `gpudiag rphys 0xFDD90060 4` 连读 20 次，`+0x64`（VP1，Linkr，1080p60）的 `[28:16]` 在 49～1097 之间变化，相邻两次不全相同 |
| 第二个口的当前行 | 取证时第二个口没有出图，`+0x68`（VP2）20 次都是 0，不能判读 |
| 1080p60 的名义总行数 | `vtotal_vs_end 0x04650005`，总行数 1125，场同步结束行 5 |
| Pixio 的首选时序（2160p60） | 像素时钟 594 000 kHz、htotal 4400、总行数 2250 |

- 连读的两格用 `0x01B5`（437）与 `0x01C8`（456）：两次之间隔 19 行，连读不成立，引擎要重读（开发板实测）。
- 未验证：拉长前肩之后显示器是否跟随、保护行数取 8 是否足够，判据见 [testing.md](testing.md#开发板测试)。
