---
id: DSP-TOP-MODE
title: 模式设置
paths:
  - driver/dispout_mode.c
  - driver/dispout_vidpn.c
  - driver/dispout_calc.c
  - driver/dispout_regs.h
  - driver/dispout.h
  - driver/dispout_mode_k.h
---
# 模式设置

本模块按系统提交的 VidPn 设置第二个口的硬件：接上时只读 EDID、不点亮；提交时先只读核对上电前提，按选中的模式点亮或换模式，失败时退回原模式，最后按实际生效的模式绑图层。

## 职责

- 负责：点亮前的上电前提只读核对。读电源域、hdmi1 与 PHY1 的时钟门、PHY1 复位、HPD 与接口位，写一行日志，返回“满足”或“缺哪几项”。
- 负责：接上第二个口。前提满足后只读 EDID 进 `Tgt[1]`、记连接态，不点亮；点亮由系统随后的提交按选中的模式做，点亮时不绑图层，背景黑。
- 负责：换模式与失败回退。按选出的模式重做点亮的硬件序列；失败按 1080p60 重做一次，再失败关输出、报告断开。成功时在锁内把 `Port1Applied` 记成实际生效的模式。
- 负责：关输出。关图层、撤回 VP1、PHY1 复位、恢复 TX_ON，可重复调。
- 负责：换模式后的图层重绑。换模式先解绑 ESMART0，新扫描地址属于最新一次提交后由 `RkgDispPort1Bind` 按实际生效的模式绑定。
- 负责：`CommitVidPn` 里第二个口的硬件动作与图层绑定。按 `Tgt[1].Feed` 找到提供像素的源，比较它本次提交的模式与 `Port1Applied`，不同才换模式。
- 负责：时序提交新接口（`DxgkDdiSetTimingsFromVidPn`，开关 `SetTimings` 非 0 时挂）的换模式。新入口不另做硬件动作：它把整张功能 VidPn 交给 `RkgDispCommitVidPnBody`，第二个口的换模式与图层绑定仍只经上面那一处。
- 不负责：VidPn 的拓扑校验、模式枚举与推荐，归 [VidPn 与模式枚举](../vidpn/README.md)（`DSP-TOP-VIDPN`）。
- 不负责：视频端口时序、图层绑定与撤回的寄存器序列，归[视频端口与图层](../../hdmi/vp-layers/README.md)；本模块只决定什么时候点亮、失败怎么回落。
- 不负责：PHY 的初始化与锁相环参数，归[HDMI PHY 与锁相环](../../hdmi/phy-pll/README.md)。
- 不负责：HDMI 控制器的配置与 AVI 信息帧，归 [HDMI 控制器](../../hdmi/controller/README.md)。
- 不负责：第一个口的时序改写与快照写回，归[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。
- 不负责：目标 2（DP）的换模式与点亮，归[显示目标接入](../../../usbc-dp/output/target/README.md)（`DPA-OUT-TGT-SET`）；本模块的提交本体只调它、不判它失败。
- 不负责：复制模式的硬件进入与退出，归[复制模式](../../hdmi/clone-mode/README.md)。
- 不负责：显示源的报告与 DDI 挂接，归[显示源与 DDI 挂接](../sources-ddi/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 上电前提只读核对 | `DSP-TOP-MODE-PRE` | 按需映射五页寄存器，逐项核对第二个口的上电前提，写一行日志并返回缺哪几项 | `driver/dispout_mode.c` 的 `RkgDispPort1Preflight`、`RkgDispPort1PreflightEx`、`RkgDispModeMapPage`、`RkgDispModeReadPage` |
| 点亮与关输出 | `DSP-TOP-MODE-LIT` | 接上只读 EDID；点亮建立输出、配位深与控制器；关输出按相反顺序撤回 | `driver/dispout_mode.c` 的 `RkgDispPort1Connect`、`RkgDispPort1EdidRead`、`RkgDispPort1Off`、`RkgDispModeProgram`、`RkgDispModeOffLocked` |
| 换模式与失败回退 | `DSP-TOP-MODE-SW` | 校验新模式、重做点亮序列、失败按提交前的模式与 1080p60 依次重做、选出生效模式 | `driver/dispout_mode.c` 的 `RkgDispPort1SetMode`、`RkgDispPort1TryLocked`；`driver/dispout_calc.c` 的 `RkgDispCalcPort1NextTry`、`RkgDispCalcPort1TryResult`、`RkgDispCalcPostRegion`、`RkgDispCalcLineFlag` |
| 提交时的硬件动作与图层绑定 | `DSP-TOP-MODE-CMT` | 按提交的模式换第二个口、按生效模式与最新扫描地址绑 ESMART0、核对提交模式与生效模式 | `driver/dispout_vidpn.c` 的 `RkgDispCommitVidPnBody`、`RkgDispCommitPort1Mode`、`RkgDispPort1Bind`；`driver/dispout_mode.c` 的 `RkgDispPort1OffKeepConnected`；`driver/dispout_calc.c` 的 `RkgDispCalcPort1BindCheckScale` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_mode.c` | 上电前提核对、点亮、换模式与关输出的顺序与判据 |
| `driver/dispout_vidpn.c` | `CommitVidPn` 的本体（`RkgDispCommitVidPnBody`，两个提交入口共用）里第二个口的换模式入口与图层绑定入口 |
| `driver/dispout_calc.c` | 后处理区、`LINE_FLAG`、生效模式选择、绑图层前的核对（纯函数） |
| `driver/dispout_regs.h` | 前提核对用的寄存器偏移与位、绑定核对与生效模式的返回码 |
| `driver/dispout_mode_k.h` | 三个入口与前提核对的原型（`dispout_mode.c` 一节）；只经 `driver/dispout.h` 包含 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 前提核对、点亮、换模式与关输出的顺序与判据、设计选择 |
| [platform.md](platform.md) | 前提核对读的寄存器与来源、开发板实测值 |
| [reference.md](reference.md) | 三个入口的原型、日志行 `disp.mode:` 与返回值的含义 |
| [testing.md](testing.md) | 单元测试、开发板测试与验证记录 |

## 术语

| 术语 | 定义 |
|---|---|
| 前提核对 | 点亮第二个口之前只读检查上电前提；满足才点亮 |
| 上电前提 | 电源域、时钟门、HPD 等由固件或别的驱动预先满足的条件 |
| 点亮 | 提交时按选中的模式建立第二个口的输出（PHY、VP、控制器与 lane） |
| 换模式 | 输出已点亮时按新分辨率重做 PHY、VP、控制器与 lane |
| 关输出 | 撤图层与 VP1、恢复 TX_ON、PHY1 复位 |
| `PD_VO1` | PMU1 的 VO1 电源域 |
| 时钟门 | CRU 的 `GATE_CON*`；GFLAGS 下 bit = 0 是门开 |
