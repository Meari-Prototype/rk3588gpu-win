---
id: DSP-CLR-DEEP
title: 输出位深与抖动
paths:
  - driver/dispout_calc.c
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/dispout.h
  - driver/dispout_regs.h
  - driver/dispout_core.c
  - driver/dispout_mode.c
  - driver/dispout_hdptx.h
  - driver/dispout_hdmiqp.h
  - driver/dispout_vidpn.c
  - driver/escape.c
  - tools/gpudiag.ps1
  - test/hosttest_disp.c
---
# 输出位深与抖动

按显示器的深色能力与模式的码率，决定每个视频端口每个模式输出 8 位还是 10 位 RGB：开关 `DeepColor`、显示器 HDMI VSDB 的 `DC_30BIT` 位与模式的像素时钟三个输入定“位深、码率、原因”。复制模式不是输入：复制时两个口各按自己的 EDID 定各自的位深。判定是纯函数，点亮、换模式与显示器电源恢复的路径取同一份结果。按四套机制分成四个微模块。

## 职责

- 读开关 `DeepColor`（`Parameters\DeepColor`，`REG_DWORD`，缺省 1）：没有写这个值时 10 位输出打开，写 0 时关闭，两个口都按 8 位输出；非 0 的值都按 1 处理。启动设备时与其它显示开关一起读一次，改后要重启 GPU 设备。启动日志写一行取值与来源（`default` 或 `registry`），关闭时这一行写明关掉的是 10 位输出，原文见 [design.md](design.md#开关与启动日志)。HDR10 开关 `HdrCaps` 不改变这个开关：注册表写 0 时即使 `HdrCaps` 为 1（缺省）也按 0 算，HDR 输出保持 8 位线路，10 位扫描经抖动降到 8 位，启动日志另写一行 `DeepColor 0 (registry) with HdrCaps 1: …`。
- 位深策略（纯函数 `RkgDispCalcDeepColor`）：输入开关、端口号、显示器的 EDID 能力与模式像素时钟，输出这一口这一模式的线路位深（8 或 10）、码率与原因码。10 位的条件：开关为 1、显示器声明 `DC_30BIT`、10 位字符率（像素时钟 × 10 ÷ 8）不超过 min(EDID 解析给出的链路上限，源端 600 MHz)（没有链路上限时按 340 MHz）。新接口提交时线路位深取系统选定的值，不经这个策略。
- 原因码的英文名（`RkgDispCalcDeepColorWhyName`）：日志与诊断用它，同一个原因只查一种写法。
- 8 位线路的抖动：设模式时按线路格式写本口 `DSP_CTRL` `[20:16]`（RGB 8 位置预降位抖动 bit16，10 位与 YCbCr 线路全 0），与厂商内核相同；查找表的装表与关表不动这几位。
- 抖动支持的上报：`UpdateMonitorLinkInfo` 的 `DitheringSupport` 对 RGB 编码上报 8 bpc 一档，YCbCr 上报 0。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 位深策略 | `DSP-CLR-DEEP-POL` | 读开关，按开关、显示器能力与像素时钟判位深与码率，提供原因名 | `driver/dispout_calc.c` 的 `RkgDispCalcDeepColor`、`RkgDispCalcDeepColorWhyName`；`driver/dispout_core.c` 的 `RkgDispCreate` 读开关 |
| 接线与点亮序列 | `DSP-CLR-DEEP-WIRE` | 在点亮、换模式与电源恢复序列里取策略结果，写 PHY 码率、`0x218` 位深分频与 GRF 位深字段；序列内读 EDID | `driver/dispout_mode.c` 的 `RkgDispModeDeepPick`、`RkgDispModeDeepPickEx`、`RkgDispModeProgram`、`RkgDispPort0SetMode`；`driver/dispout_hdptx.h` 的 `RkgDispHdptxPhyCmnPlan`；`driver/dispout_hdmiqp.h` 的 `RkgDispHdmiQpDepthWrite`；`driver/dispout_edid.c` 的 `RkgDispEdidLightPending` |
| 抖动 | `DSP-CLR-DEEP-DITH` | 设模式时按线路格式写 `DSP_CTRL` 的抖动位；报告抖动支持 | `driver/dispout_mode.c` 的设模式序列；`driver/dispout_vidpn.c` 的 `RkgDispUpdateMonitorLinkInfo` |
| 诊断 | `DSP-CLR-DEEP-DIAG` | 报告每口的 GRF 位深、`0x218`、码率与抖动位读回 | `driver/escape.c` 的 0xE04 出参尾部；`tools/gpudiag.ps1` 的 `color` 行 |

## 边界

- 点亮、换模式与显示器电源恢复序列已按策略取位深：第二个口的三条序列都在 `RkgDispModeProgram`，第一个口只在 `FirstPortModeset` 非 0 的换模式路径（`RkgDispPort0SetMode`）。每次点亮写一行“位深、码率与原因”（`disp.mode` 的 `deep color:` 行）。目标模式集的 RGB 10 位取同一个策略结果；`HdrCaps` 不改策略的开关（见 [HDR10 信令](../../hdr/hdr10-signaling/README.md)）。
- PHY 码率与 `0x218` 分频、GRF 位深字段怎么写，见 [platform.md](platform.md) 的“寄存器落点”一节与对应模块的 platform 页。
- 第一个口的快照按原样写回与诊断入口始终按 8 位（固件时序），不取策略。
- 深色能力位（`DC_30BIT` 等）与最大 TMDS 的解析归 [EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`），本模块只读解析结果。
- 10 位线路不是广色域，也不是自动颜色管理：系统把 10 位整数主表面归入"高色深 SDR"，广色域只认 16 位整数与 FP16 主表面。判定与结论见[自动颜色管理](../../hdr/auto-color/README.md)（`DSP-HDR-ACM`）。
- 锁相环按码率取参数归 [HDMI PHY 与锁相环](../../hdmi/phy-pll/README.md)（`DSP-HDMI-PHY`）；GRF 位深字段归 [HDMI 控制器](../../hdmi/controller/README.md)（`DSP-HDMI-CTRL`）。
- 8 位线路的抖动（`DSP_CTRL` bit16～20）归本模块。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_calc.c` | 策略纯函数 `RkgDispCalcDeepColor` 与原因码名表 |
| `driver/dispout_calc.h`、`driver/dispout_calc_decls.h` | 原因码 `RKG_DISP_DEEP_*`（`dispout_calc.h`）；`RkgDispCalcDeepColor`、`RkgDispCalcDeepColorWhyName` 的原型（生成的 `dispout_calc_decls.h`） |
| `driver/dispout.h` | 开关名 `RKG_DISP_REG_DEEP_COLOR`、上下文的 `DeepColor` 字段 |
| `driver/dispout_regs.h` | 开关的缺省值 `RKG_DISP_DEF_DEEP_COLOR`（文件末尾“显示开关的缺省值”一块；驱动与主机单测引用同一个常量） |
| `driver/dispout_core.c` | 启动设备读开关一次并写一行启动日志 |
| `driver/dispout_mode.c` | 三条序列取策略结果（`RkgDispModeDeepPick`）并写结论行；PHY 与控制器配置收位深与码率 |
| `driver/dispout_hdptx.h`、`.c` | 锁相环相按码率与位深执行（`0x218` 的 `[3:1]` 合并进 sdiv 那次读改写） |
| `driver/dispout_hdmiqp.h`、`.c` | 控制器配置的 GRF `[7:4]` 位深写（`RkgDispHdmiQpDepthWrite`） |
| `driver/dispout_vidpn.c` | `UpdateMonitorLinkInfo` 上报 `DitheringSupport` |
| `driver/escape.c` | 0xE04 出参尾部的位深诊断（GRF、`0x218`、抖动位、码率读回） |
| `tools/gpudiag.ps1` | `disp` 命令的颜色行包含每口的位深、GRF、`0x218`、码率与抖动位读回 |
| `test/hosttest_disp.c` | `D66` 组：策略 16 条 + 接线 7 条；`DSP-CLR-DEEP default` 组：开关的缺省值与写 0、写 1、其它值的读法，缺省值与写 0 各自交给策略的结论；`D11` 组的金标准核对 8 位路径逐笔不变 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[线路格式与 HDR](../../hdr/README.md)（`DSP-HDR`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：位深策略、接线与点亮序列、抖动与诊断，以及设计选择。
- [platform.md](platform.md)：位深与 TMDS 码率的换算、源端与显示器的上限、寄存器落点。
- [testing.md](testing.md)：`D66` 组与 `DSP-CLR-DEEP default` 组的用例与判据、开发板判据、验证记录。
