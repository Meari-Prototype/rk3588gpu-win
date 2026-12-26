---
id: DSP-CLR-LUT
title: Gamma 查找表
paths:
  - acpi/gpu0-ssdt.asl
  - driver/dispout_regs.h
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/dispout_diagout.h
  - driver/dispout_calc.c
  - driver/dispout_color.c
  - driver/dispout_mode.c
  - driver/dispout_core.c
  - driver/device.c
  - driver/escape.c
  - driver/dispout_diag.c
  - tools/gpudiag.ps1
  - test/hosttest_disp.c
  - tools/build-ssdt.ps1
---
# Gamma 查找表

每个视频端口有一张 1024 项、每通道 10 位的 Gamma 查找表。本模块把表的写窗口映射进显示上下文，判定窗口来自 ACPI 资源还是固定地址，按端口装表、关表、等提交与读回核对；换模式、显示器电源恢复、复制模式进出与停止设备时，由本模块决定重装、关表、不动还是延后。按四套机制分成四个微模块。

## 职责

- 从 GPU0 的 `_CRS` 取第 7 块内存 `0xFDD95000`/`0x1000` 作 Gamma 查找表窗口；表没有这一块时按固定地址自映射。
- 映射失败时只关闭颜色功能：Gamma 指针保持空，显示窗口、翻页与中断仍然可用。
- 按端口装表、开关表、不关表换表、等 `CFG_DONE`、读回核对。
- 按（事件，端口，端口状态）给出重装、关表、不动或延后四种处置，并接到点亮、换模式、显示器电源、复制模式与停止设备的入口。
- 在 `gpudiag disp` 的 `color` 行与停止设备的颜色计数行中给出装表状态。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 窗口与资源 | `DSP-CLR-LUT-WIN` | 解析 `_CRS`，决定 Gamma 窗口取自资源还是固定地址，映射进显示上下文 | `driver/dispout_regs.h` 的 `RkgDispCalcWinFromRes`；`driver/device.c` 的 `GpuParseResources`；`driver/dispout_core.c` 的 `RkgDispSetWinResources`、`RkgDispCreate` |
| 装表与关表 | `DSP-CLR-LUT-INST` | 排装表计划，按主线序列写 1024 项，等提交、读回核对；关表只清开表位 | `driver/dispout_color.c` 的 `RkgDispColorInstall`、`RkgDispColorDisable`；`driver/dispout_calc.c` 的 `RkgDispCalcGammaPack`、`RkgDispCalcGammaPlan`、`RkgDispCalcGammaSel`；`driver/dispout_regs.h` 的 `RkgDispCalcGammaDspCheck` |
| 重装与关表时机 | `DSP-CLR-LUT-EVT` | 按事件与端口状态决定重装、关表、不动或延后，执行并记住延后的请求 | `driver/dispout_calc.c` 的 `RkgDispCalcGammaEvent`；`driver/dispout_color.c` 的 `RkgDispColorEvent`、`RkgDispColorStop` |
| 诊断 | `DSP-CLR-LUT-DIAG` | 报告结果码、装表次数与现场读回的寄存器位 | `driver/dispout_calc.c` 的 `RkgDispCalcGammaResultName`；`driver/dispout_diag.c` 的 `RkgDispGammaStateFill`（0xE03 `DISP_STATE` 末尾的 Gamma 块，`driver/escape.c` 的块表转调）；`tools/gpudiag.ps1` 的 `color` 行 |

## 边界

- Gamma 斜坡的换算（`RGB256x3x16`、`DXGI_1`、有限范围压缩）归 [Gamma 斜坡接口](../gamma-ramp/README.md)（`DSP-CLR-RAMP`）。
- 有限范围的判断、AVI 的量化范围位与 EDID 视频能力块归 [量化范围与 AVI 颜色字段](../quant-range/README.md)（`DSP-CLR-QUANT`）。本模块只按上下文的 `QuantCompress` 标志在写表时压缩。
- VOP2 主窗口、图层与 VP 时序的映射归 [第一个口接管](../../scanout/port0-takeover/README.md)（`DSP-SCAN-PORT0`）与 [视频端口与图层](../../hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）。
- 显示器的连接状态与 EDID 归 [显示器管理](../../monitors/README.md)（`DSP-MON`）。
- 输出位深的判定与 `DSP_CTRL` 的抖动位归 [输出位深与抖动](../deep-color/README.md)（`DSP-CLR-DEEP`）。抖动位在设模式时按线路格式写，本模块的装表与关表只动 bit28 与 bit22。
- `DSP_CTRL` 的位定义见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `acpi/gpu0-ssdt.asl` | GPU0 的资源顺序与第 7 块 Gamma 窗口 |
| `driver/dispout_regs.h` | Gamma 窗口、项布局、`LUT_PORT_SEL`、`DSP_CTRL` 两位的常量；提交后核对 `RkgDispCalcGammaDspCheck` 与失败日志格式；装表计划的 `RKG_DISP_GAMMA_PLAN` 与结果码；时机的事件、处置、原因与状态结构；停止设备的关表步号；资源判定 `RkgDispCalcWinFromRes` |
| `driver/dispout.h` | 显示上下文的 `Gamma` 指针、`GammaLen`；`GammaLut` 开关名与缺省；`disp.color:` 前缀 |
| `driver/dispout_state.h` | `RKG_DISP` 的 `Color` 子结构：装表状态（含失败原因位图与计数）、重装缓存 `GammaCur` 与延后请求；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mode_k.h` | 执行层原型（`RkgDispColorInstall`、`RkgDispColorEvent`、`RkgDispColorStop` 等，`dispout_color.c` 一节）；只经 `driver/dispout.h` 包含；纯函数原型在 `driver/dispout_calc_decls.h`（由 `driver/dispout_calc.h` 包含），时机判定的原因位图在 `driver/dispout_regs.h` |
| `driver/dispout_diagout.h` | 0xE03 的 Gamma 块 `RKG_DISP_GAMMA_DIAG` 与填充 `RkgDispGammaStateFill` 的原型；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.c` | 打包 `RkgDispCalcGammaPack`、计划 `RkgDispCalcGammaPlan`、选端口 `RkgDispCalcGammaSel`、结果名 `RkgDispCalcGammaResultName`；时机判定 `RkgDispCalcGammaEvent` 与三个名字函数；停止设备的步骤表 `RkgDispCalcStopNext`（含关表那一步） |
| `driver/dispout_color.c` | 装表 `RkgDispColorInstall`（成功后把表记进缓存）、关表 `RkgDispColorDisable`、第一次装表的三项读回、失败原因位图与计数；时机执行层 `RkgDispColorEvent` 与停止设备的 `RkgDispColorStop` |
| `driver/dispout_mode.c` | 接到各入口：第二个口点亮、换模式成功（两个口）、复制模式进出、第二个口关输出、整组写回的换模式失败、10 秒重写回与显示器电源恢复 |
| `driver/dispout_core.c` | `RkgDispSetWinResources` 收下 Gamma 块；`RkgDispCreate` 映射窗口、读 `GammaLut`、预置两个口的装表状态并记来源；`RkgDispStop` 的关表步（交回固件之前）；`RkgDispDestroy` 解映射 |
| `driver/device.c` | `GpuParseResources` 把资源表交给纯判定，按 `GammaFromRes` 记来源日志 |
| `driver/escape.c` | 0xE03 块表里 Gamma 块的薄包装：判定这次查询能不能读 VOP2，转调 `RkgDispGammaStateFill` |
| `driver/dispout_diag.c` | Gamma 块的填充 `RkgDispGammaStateFill`：填装表状态，适配器在 D0 时现场读 VOP2 |
| `tools/gpudiag.ps1` | `disp` 命令的 `color` 行与结果码名 |
| `test/hosttest_disp.c` | `D49` 资源窗口、`D50` Gamma 窗口、`D51` 打包与计划、`DSP-CLR-LUT` 装表时机、`DSP-CLR-LUT` 提交后核对 |
| `tools/build-ssdt.ps1` | 七块 `Memory32Fixed` 的个数与取值断言 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[线路格式与 HDR](../../hdr/README.md)（`DSP-HDR`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

现象一列按日志原文写。日志行的完整含义见 [reference.md](reference.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `disp: cannot map the gamma LUT at ...: color features disabled` | `MmMapIoSpaceEx` 失败：地址被别的设备占用，或资源表提供了不可访问的窗口 | 看同一行的地址与来源；对照 `_CRS` 的 Gamma 块 | 显示其余部分不受影响；修正资源表或释放占用后重启设备 |
| `start device: resource 7 type 3 length 0x800: ...` | 新表第 7 块长度不足 `0x1000` | 看日志的资源序号与长度；运行 `build-ssdt.ps1` 看反汇编 | 把 Gamma 块长度改成 `0x1000` 或更大 |
| `start device: gamma LUT window self-mapped at fixed address ... (6 memory resources: ...)` | 表还是 6 块的形态 | 数 `_CRS` 的 `Memory32Fixed` | 正常，Gamma 用固定地址；换 7 块表后变成资源映射 |
| 没有 `disp: gamma LUT window mapped ...` 行 | 显示上下文没建：`GpuDisplay` 与 `Vop2Irq` 都为 0，或 VOP2 映射先失败 | 看前面的 `disp: context created` 与 `disp: cannot map VOP2` | 按显示开关与 VOP2 映射排障 |
| 装表后画面没变化 | `GammaLut` 为 0、窗口没映射、目标口待机，或装表失败 | 看装表结果行；`color` 行看 bit28、`table` 与 `last` | 先排除开关、窗口与待机；bit28 为 0 时不能判装表成功 |
| `gamma enable readback failed` | 第二笔写入冲掉第一笔的 bit28，或有别的写入者改了 `DSP_CTRL` | 核对行内写前、第二笔写入与读回三个值 | 按警告继续查同口提交与其它写入者，不能按 `installed` 通过 |
| `gamma LUT readback ... readback differs` | AHB 读返回的语义未确认；不一致不等于整表未写入 | 开发板实测：VP2 两项是写入值清每通道低 2 位；VP1 两项清固定位，但第 0 项读出 `0x00300801`，不符合同一掩码 | 不用三项采样判真实表内容；看提交后 bit28 与静态灰板的实际颜色。可靠读序列与第 0 项异常未确认 |
| 换模式、开关显示器或停止设备之后表掉了 | 重装被拒、口在待机（延后），或第一次装表就失败了（缓存是空的） | 看 `disp.color: event ...` 行的处置与原因；`color` 行的 `installs` 为 0 表示从没装上过，重装没有内容 | 先查装表失败原因；`pending 1` 表示记着请求，口点亮时会再装 |
| `gpudiag disp` 的 `color` 行 `last 10` | 提交后其它位变化，或 bit28 未留下 | 看 `DSP_CTRL readback mismatch` 或 `gamma enable readback failed`；前者写出变化位，后者写出三个 `DSP_CTRL` 值 | 其它位变化时已恢复并关表；bit28 丢失时不记成功。按对应警告继续查 |
| `color` 行 `last 9` | 写完表后 `CFG_DONE` 没在 100 ms 内自清 | 看 `CFG_DONE ... did not self clear` 行的端口与轮询次数 | 待机或端口没在运行时会出现；驱动已清 bit28、表记为关着；点亮后应重装 |

## 本目录的文件

- [design.md](design.md)：四个微模块的触发条件、流程、并发规则与设计选择。
- [reference.md](reference.md)：寄存器、开关、日志行与诊断字段。
- [testing.md](testing.md)：主机单测、ACPI 表检查与验证记录。
