---
id: DSP-TOP-CHILD
title: 子设备与连接状态
paths:
  - driver/dispout_child.c
  - driver/dispout_calc.c
  - driver/dispout_hpd.c
  - driver/dispout_regs.h
  - driver/device.c
---
# 子设备与连接状态

本模块回答系统的三个子设备查询：有哪些子设备、某个子设备是否接着显示器、显示器的描述符（EDID）。子设备 UID 与显示目标同号：UID 0 是第一个口，UID 1 是第二个口，UID 2 是 DP。三个 UID 都是 HDMI 之外的独立子设备，前两个经 HDMI、第三个经 DP。

## 职责

- 负责：报告子设备表。UID 0 总是报告；UID 1 只在 `PortMask` 含第二个口时报告，UID 2 只在 `PortMask` 含 bit2 时报告，`PortMask` 由 `GpuDisplay`、`Hdmi1Port` 与 `DpPort` 在显示上下文建立时定（`RkgDispCalcChildTable`、`RkgDispCalcChildUidValid`）。前两个是 HDMI 口，接口类型报 `D3DKMDT_VOT_HDMI` [SDK: shared/d3dkmdt.h:396]；UID 2 的接口类型报 `D3DKMDT_VOT_DISPLAYPORT_EXTERNAL` [SDK: shared/d3dkmdt.h:400]，热插拔感知三个都报 `HpdAwarenessInterruptible`。
- 负责：报告连接态。UID 1 取 `Tgt[1].Connected`：接上入口读完 EDID（成败不论）后置 1，关输出与换模式彻底失败时清 0。UID 2 取 `Tgt[2].Connected`：只在 DP 已配置、HPD 为高、DPCD 与 EDID 读完、模式表非空之后置 1，在此之前恒为 0。UID 0 经 `RkgDispPort0Connected` 取去抖后的 `Tgt[0].Connected`：`Port0Hotplug` = 1（缺省）且热插拔线程在采第一个口时才取实际值，开关为 0 或线程没起来时总是报告连接。
- 负责：报告显示器的描述符。UID 1 与 UID 2 从各自的 `Tgt[].Edid` 缓存按偏移拷出；缓存为空时返回 `STATUS_MONITOR_NO_DESCRIPTOR`，系统退回通用监视器。判有效与拷贝都在 `Disp->Lock` 里；系统按块查询，偏移 0 那一块记下缓存序号 `Tgt[].EdidSeq`，后续块的序号变了（两块之间换过缓存）就不拷、返回 `STATUS_UNSUCCESSFUL` 并写一行 W，让系统从偏移 0 重新查询（`RkgDispCalcConnDescSeq`）。系统对这个返回值的处置没有查到文档 [推断]：缓存换过时热插拔线程随后会报一次断开与接上，系统据此重新查询。`FirstPortModeset` 非 0 时 UID 0 在缓存为空、没读过时读一次 EDID；`FirstPortModeset` 为 0 时 UID 0 返回同一个状态。
- 负责：容器 ID 返回 `STATUS_SUCCESS`，沿用系统按 EDID 生成的缺省 ID；子设备电源请求记到 `Tgt[].PowerState`，再交给[显示器电源](../../monitors/monitor-power/README.md)按端口停输出与恢复。`RkgDxgkSetPowerState` 把非适配器 UID 的请求转给 `RkgDispChildPower`，D3 关这个口的输出，D0 唤醒。UID 2 的请求只记 `Tgt[2].PowerState`，不动硬件、不排等待：DP 一侧的关输出与重新训练还没有对应的入口。
- 负责：唤醒失败时向系统报告断开（`DxgkCbIndicateChildStatus`），与热插拔线程同一个入口 `RkgDispHpdIndicate`。
- 不负责：拓扑允许哪些源与目标、报告哪些模式，归 [VidPn 与模式枚举](../vidpn/README.md)。
- 不负责：EDID 怎么读进来、校验与解析，归 [EDID 读取与解析](../../monitors/edid/README.md)；本模块只读缓存。
- 不负责：连接态何时变化。热插拔线程去抖后写 `Tgt[1].Connected` 与 `Tgt[0].Connected`，DP 的接上处置写 `Tgt[2].Connected`，归[热插拔](../../monitors/hotplug/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 三个子设备 DDI、容器 ID、子设备电源记录与电源分派 | `driver/dispout_child.c` 的 `RkgDispQueryChildRelations`、`RkgDispQueryChildStatus`、`RkgDispQueryDeviceDescriptor`、`RkgDispGetChildContainerId`、`RkgDispChildPower`、`RkgDispChildReportConnection` |
| 子设备表、UID 校验与描述符序号的纯函数 | `driver/dispout_calc.c` 的 `RkgDispCalcChildTable`、`RkgDispCalcChildUidValid`、`RkgDispCalcConnDescSeq` |
| 三个目标的接口类型与子设备名 | `driver/dispout_child.c` 的 `RkgDispQueryChildRelations`；`driver/dispout_calc.c` 的 `RkgDispCalcChildTable`（UID 与 `RKG_DISP_TGT_DP`） |
| 报连接态 | `driver/dispout_hpd.c` 的 `RkgDispHpdIndicate` |
| UID 的描述表 | `driver/dispout_regs.h` 的 `RKG_DISP_CHILD_DESC` |
| 子设备电源请求的分派 | `driver/device.c` 的 `RkgDxgkSetPowerState` |
| 第一个口的连接态 | `driver/dispout_hpd.c` 的 `RkgDispPort0Connected`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0Reported` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
