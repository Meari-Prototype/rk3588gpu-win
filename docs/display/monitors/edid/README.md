---
id: DSP-MON-EDID
title: EDID 读取与解析
paths:
  - driver/dispout_edid.c
  - driver/dispout_edid.h
  - driver/dispout_ddc.c
  - driver/dispout_calc.c
  - driver/dispout_child.c
  - test/edid_test.c
  - test/hosttest_disp.c
---
# EDID 读取与解析

本模块经 DDC 把显示器的 EDID 读进目标的缓存，校验后解析成时间参数表与能力信息；同一台 I2CM 主机也用来读写显示器上的 SCDC。

## 职责

- 负责：逐块读 EDID 并校验，写到 `Tgt[].Edid`、`EdidLen`、`EdidValid`；校验头、块数与逐块校验和；解析基础块与 CTA-861 扩展块里的 DTD、SVD 与能力块；计算显示器的链路上限；按调用方给的上限过滤、去重、排序模式；按端口读写显示器的 SCDC。
- 不负责：什么时候读、读哪个口，归[子设备与连接状态](../../topology/child-devices/README.md)（`DSP-TOP-CHILD`）、[热插拔](../hotplug/README.md)（`DSP-MON-HPD`）与 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）；打开端口、点灯与锁相环参数归 HDMI 输出通路的各小模块；上报到系统的模式表归 VidPn。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 校验与基础块 | `DSP-MON-EDID-CHK` | 头、块数、逐块校验和；基础块的厂商、名称与范围限制 | `driver/dispout_edid.c` 的 `RkgDispEdidBlockOk`、`RkgDispEdidValidate`、`RkgDispEdidParseBaseBlock`、`RkgDispEdidParseDisplayDescriptor` |
| 模式收集与排序 | `DSP-MON-EDID-MODE` | DTD 与 SVD 转模式、VIC 表、过滤、去重、首选模式与排序 | `driver/dispout_edid.c` 的 `RkgDispEdidDtdToMode`、`RkgDispEdidCollect`、`RkgDispEdidSortModes`、`RkgDispEdidModeFromVic` |
| 能力块与链路上限 | `DSP-MON-EDID-CAP` | HDMI VSDB、HDMI 论坛能力块、Y420VDB、Y420CMDB 与链路上限的来源 | `driver/dispout_edid.c` 的 `RkgDispEdidScanCtaCaps`、`RkgDispEdidCalcLinkMax`、`RkgDispEdidFinishY420`、`RkgDispEdidParseCtaBlock` |
| I2CM 传输 | `DSP-MON-EDID-XFER` | I2CM 初始化、逐字节读写、完成与 NACK 判定、端口 0 的访问白名单 | `driver/dispout_ddc.c` 的 `RkgDispDdcReadByte`、`RkgDispDdcWriteByte`、`RkgDispDdcAccess`、`RkgDispDdcWaitDone` |
| 读 EDID 与缓存 | `DSP-MON-EDID-READ` | 逐块读与重读、按缓存截断、写目标缓存、读取日志 | `driver/dispout_ddc.c` 的 `RkgDispDdcReadEdid`、`RkgDispDdcReadBlock`；`driver/dispout_edid.h` 的 `RkgDispEdidClampExtCount`（与目标 2 的接上处置共用） |
| 显示器的 SCDC | `DSP-MON-EDID-SCDC` | 按寄存器号读写显示器上 I2C 从机 `0x54` 的 SCDC，失败按原因去重 | `driver/dispout_ddc.c` 的 `RkgDispDdcScdcReadEx`、`RkgDispDdcScdcWrite` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_edid.c` | 校验、基础块与 CTA 块解析、能力块与链路上限、模式收集与排序、VIC 表、结果码名 |
| `driver/dispout_edid.h` | 结果码、`RKG_DISP_EDID_INFO`、`RKG_DISP_EDID_MODE`、`RKG_DISP_EDID_LIMITS`、规模与时钟常量 |
| `driver/dispout_ddc.c` | I2CM 传输、读 EDID、写目标缓存、读写 SCDC、读取日志 |
| `driver/dispout_calc.c` | `RkgDispCalcDdcIctrl0`：把 `0xF4` 的三段合进读到的原值 |
| `driver/dispout_child.c` | `RkgDispPort0EdidReadOnce`：第一个口每次接上只读一次 EDID |
| `test/edid_test.c` | 主机单测：真实 EDID 样本、能力块与链路上限、负例、确定性模糊 |
| `test/hosttest_disp.c` | D57 组：`RkgDispCalcDdcIctrl0` 的三段取值 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[受保护内容](../../protected/README.md)（`DSP-PROT`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）
<!-- docs-tree:deps:end -->

## 使用方式

- 解析部分是纯函数，不访问硬件：`RkgDispEdidValidate` 只校验，`RkgDispEdidParseEx` 收模式。它收 `RKG_DISP_EDID_LIMITS`（时钟、有效宽高、是否与链路上限取小、是否收只支持 4:2:0 的模式），驱动的各调用方按自己的上限传。
- VidPn 的两个模式表经新入口：时钟上限取回退开关 `HdmiMaxPixelKhz` 与 PHY 像素上限的小者，再按 `UseLinkMax` 与显示器的链路上限取小；开关 `SetTimings` 为 1 时另收 Y420VDB 里只支持 4:2:0 的模式。
- 读 EDID 写缓存时用 `RkgDispEdidLimitsFor` 的上限解析一次，能力存进 `Tgt[].EdidInfo`（DDC 的读取日志与 `EdidTestPort1` 的替换同一口径）。模式设置里只取能力的几处（`RkgDispModeLinkInfo`、`RkgDispModeEdidRange`、深色位策略与链路查询）还经旧入口：旧入口的能力字段与新入口相同，只收模式的上限不同。

## 本目录的文件

- [design.md](design.md)：六个微模块的工作原理、锁与并发、设计选择。
- [reference.md](reference.md)：接口、结果码、常量、日志行与计数器。
- [platform.md](platform.md)：I2CM 寄存器、E-EDID 寻址、时间约束与开发板实测值。
- [testing.md](testing.md)：主机单测的用例组、数据来源与判据。
