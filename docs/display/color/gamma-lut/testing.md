# Gamma 查找表的测试

本文件写 Gamma 查找表的主机单测、ACPI 表检查与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c` 与 `driver/dispout_regs.h`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

- `D49` 覆盖 6 块表、过多内存、个数不足、类型不符、窗口过短与空表。
- `D50` 按开发板实测值覆盖 6 块表、7 块表、第 7 块不足 `0x1000` 与旧表 1 块，逐项核对 `GammaFromRes`、`BadIndex`、`BadType`、`BadLen` 与窗口值。
- `D51` 覆盖一项的打包（全 0、全 `0x3FF`、三通道不同值、超过 10 位截掉）与装表计划（端口 0、端口 1、复制模式、越界端口、端口不可用、空输出）。选端口直接调 `RkgDispCalcGammaSel`，核对 `LUT_PORT_SEL` 读改写后其它位不变；输出指针为空时原值不变。
- `DSP-CLR-LUT` 覆盖装表与关表的时机：九种事件 × 两个端口 × 端口状态。逐项核对点亮、换模式成功、显示器电源恢复、复制模式进出的处置；三种整组写回（换模式失败、10 秒重写回、停止设备）各输入表开着与表关着；10 秒重写回没提交输入表开着、只有请求、在待机、表不用、没缓存与端口 1 六格；停止设备与第二个口关输出各输入两个口、待机与不可用。另按九个事件 × 两个端口 × 32 种状态的组合表核对不变式（端口不可用一律不动、重装要求表在用且不在待机、关表要求表开着、延后只出现在待机与写回没提交），并核对名字函数。
- `DSP-CLR-LUT` 按开发板实测值覆盖提交后 bit28 留下与丢失，并覆盖 bit22 自清、其它位变化及失败日志的三个 `DSP_CTRL` 值。
- `DSP-CLR-LUT` 另覆盖提交之后的处置（`RkgDispCalcGammaCommit`）：首次装表（写前 `0x0000000f`）提交超时、读回仍是旧值时走超时分支而不是"bit28 没留下"，回滚值取写前的影子值清 bit28/bit22（`0x0000000f`），把读回换成别的值回滚值不变；换表时写前 bit28 为 1 的超时同样回滚到表关着；已提交时的成功、bit28 丢失与其它位变化。期望状态（`RkgDispCalcGammaWant`）：有系统斜坡时装它，没有斜坡而按有限范围输出时装恒等表，否则关表。
- 开发板判据：换模式与显示器电源恢复之后 Gamma 表与系统期望一致，`advcolor.ps1` 的读数不变。

结果：`hosttest_disp` 1,386 条全过（`DSP-CLR-LUT` 5 条），`edid_test` 652 条全过。

## ACPI 表

```
pwsh -NoProfile -File tools\build-ssdt.ps1
```

结果：末行 `RESULT: OK`，`iasl` 0 错误 0 警告，反汇编里有 `0xFDD95000` 一块。

启动时看 `start device: gamma LUT window ...` 与 `disp: gamma LUT window mapped ...` 两行。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-CLR-LUT[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列装表与关表的执行层 `driver/dispout_color.c`。纯函数所在的 `driver/dispout_calc.c`、常量所在的 `driver/dispout_regs.h` 与 `driver/dispout.h`、接入各事件的 `driver/dispout_mode.c` 同时属于别的显示模块，写进 `源码` 行会让别的模块的改动把本模块的读数判旧，所以不写进本表。

`shadow` 判“主机单测”末条的开发板判据，也就是装表以软件缓存里 `DSP_CTRL` 的写前值为底这一处在开发板上的结果。切片在控制台会话里取第一台接在本驱动目标 0 或 1 上的显示器，口号按目标号取；用 `gammaprobe -ramp -display <序号> -blue 0.85 -seconds 3 -hold 1 -keep` 下发一份斜坡并留着；接着把这台显示器换到另一个时序、再换回开始时的时序（`display-mode.ps1 -Native`，不保存；模式表里同一刷新率、更窄的候选按宽高从大到小最多试 3 个，取第一个能原生换过去的，因为模式表列的是桌面模式，显示器未必都收得下）；换模式之后系统把斜坡复位成恒等，所以电源一步先按同样的参数重设一次斜坡、读一次装表次数，再用 `monitor-power.ps1` 关、开显示器一次。每一步判三件事：

- 内核日志有本口的 `gamma table installed on port <口> …` 行，读回的 `dsp_ctrl` bit28 置上。
- `gpudiag disp` 的 `color` 一行里这个口 `dsp_ctrl bit28 1`、`table on`、最近一次结果 `installed`；装表次数在换模式一步至少加 2，在电源一步（从重设斜坡之后算）至少加 1。
- 内核日志没有装表失败的三种 `W` 行。

收尾用 `gammaprobe -reset` 慢慢回到恒等斜坡。某一步之后系统读回的斜坡已是恒等（`gammaprobe -list` 的 `identity=yes`）时，表按设计关掉，那一步的“表开着”一项判 `SKIP`。事件行按（口，原因）只写第一次，只记录，不判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_color.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `shadow` | 切片 | `DSP-CLR-LUT:shadow` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.1516 | 两个口在复制、扩展两种模式下第一次装表就 `dsp_ctrl 0x0000000f -> 0x1000000f`，表开着期间一直保持；`gammaprobe` 把第一个口蓝通道降到 0.85 时 Linkr 读到 `(127, 130, 111)` |
| 2026-10-27 | 无（未上板，仅主机单测） | 软件影子修复未上板验证；`hosttest_disp` 全过，`build-ssdt.ps1` 结果 `OK` |
