---
id: D12-TEST-REG
title: 回归步骤
paths:
  - tools/board/d12-regress.ps1
  - tools/board/d12-regress-groups.psd1
  - tools/board/d12-regress-files.psd1
  - tools/d12/gen-d12-regress-files.ps1
  - tools/vkd3d/run-vkd3d-tests.ps1
  - mesa/tests/d3d12probe/d3d12probe.c
  - mesa/tests/d3d12probe/d3d12probe_priv.h
  - mesa/tests/d3d12probe/d3d12probe_core.c
  - mesa/tests/d3d12probe/d3d12probe_device.c
  - mesa/tests/d3d12probe/d3d12probe_usage.c
  - mesa/tests/d3d12probe/gen-pso-dxil.ps1
  - tools/run-stage2-t4b.ps1
  - tools/board/d12-apps.ps1
  - tools/lib/kernel-faults.ps1
---
# 回归步骤

D3D12 的回归一步：按模块或改动选出要运行的探针组与测试集组，在开发板上逐组运行，最后读内核日志这一次新写的一段。本文件写选组、探针组、文件表与整套回归的接法；电脑上的单测、开发板判据与验证记录见 [testing.md](testing.md)。

- 代码位置：`tools/board/d12-regress.ps1`（脚本）、`tools/board/d12-regress-groups.psd1`（组表）、`tools/board/d12-regress-files.psd1`（文件表，生成）、`tools/d12/gen-d12-regress-files.ps1`（文件表的生成器）。

## 职责与边界

- 负责：选组、探针组的运行与判定、测试集一步、内核日志新段里的 `E` 行与复位行、`-Plan` 与 `-DryRun` 的计划、`-Baseline` 的对照。
- 不负责：测试集的构建与运行器本身，归[外部测试集](../suites/README.md)（`D12-TEST-SUITE`）；探针的子命令、输出行与画面，归[探针：能力与计算](../probe-compute/README.md)（`D12-TEST-PCS`）与[探针：图形](../probe-graphics/README.md)（`D12-TEST-PGFX`）；驱动包与安装，归[安装与发布](../../../install/README.md)（`INS`）。

## 运行方法

在驱动包的目录里用管理员 pwsh 7 运行：

```
pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\d12-regress.ps1 -Modules D12-QRY -Suite C:\rock5t\tests\vkd3d-proton\arm64
```

结果：

- 每组一行 `  [PASS|FAIL|INFO] <组名> — <说明>`，运行期间逐行打印，结束时再按汇总表列一遍。
- 汇总表的列是 `#`、`group`、`res`、`sec`、`notes`。
- 末行 `RESULT: PASS (0 failed group(s))`、`RESULT: FAIL (<n> failed group(s))` 或 `RESULT: STOPPED (<原因>)`。
- 退出码 = 失败组数。前置检查失败或异常中止也各记一步失败并计入；除它之外没有别的失败组时末行写 `STOPPED`。

不加任何选择参数时全选。只想看选组时加 `-Plan`：只打印 `PLAN` 行、每个改动路径的 `PATH` 行与末行，不运行任何程序、不建目录，退出码 0。

## 选组接口

| 参数 | 作用 |
|---|---|
| `-Modules <文档号,…>` | 大、中、小模块的号都收，小模块号取前两段（`D12-TEX-SAMP` 按 `D12-TEX`）。逗号分隔或数组 |
| `-Changed <路径,…>` | 改动的路径，逗号分隔或数组；`git diff --name-only` 的输出可直接用作 `-ChangedFile` |
| `-ChangedFile <文本文件>` | 每行一个路径 |
| `-Groups <组名,…>` | 直接点名探针组或测试集组，逗号分隔或数组 |
| `-All` | 全选 |
| `-Plan` | 只打印选出的组与理由，不运行 |
| `-Suite <目录>` | 测试集的产物目录（含 `d3d12.exe`、`vkd3d-tests.txt`、`vkd3d-groups.csv` 与 `run-vkd3d-tests.ps1`）；不给时不选测试集的组 |
| `-SuiteJobs` | 测试集一步的并行进程数，缺省 4，传给 `run-vkd3d-tests.ps1` 的 `-Jobs` |
| `-Session1` | 运行要会话 1 的组（`present`、`dflip`） |
| `-Fault` | 运行要整卡复位的组（`hang`）。整卡复位会让屏幕短暂黑屏，随后恢复 |
| `-Baseline <目录>` | 上一次回归的日志目录；给出时最后与它逐份比同名输出的 `TEST` 行 |
| `-TimeoutSec` | 一次外部调用的超时秒数，10～3600，缺省 300；到时结束进程树，该组记 FAIL |
| `-DryRun` | 打印假定的运行计划（选出的组、环境、会话、命令、内核日志与对照），不运行、不建目录、不写文件 |
| `-Package` | 驱动包目录，缺省脚本所在目录 |
| `-GpuRoot` | 板上工作目录，缺省 `C:\rock5t\gpu`；工具的备用位置 `<GpuRoot>\tools\`、内核日志与日志目录的父目录 |
| `-LogDir` | 本次的日志目录，缺省 `<GpuRoot>\logs\d12-regress-<yyyyMMdd-HHmmss>` |

## 选组的判定次序

从上到下第一条命中即定：

1. 给了 `-Groups`：只运行这些组。有不认识的组名时退出码 1，只写出不认识的名字。
2. 给了 `-All`，或 `-Modules`、`-Changed`、`-ChangedFile` 都没给：全选。
3. 否则把每个改动的路径换成模块（反斜杠先换成 `/`），每个路径按下面的次序第一条命中即定：
   1. 含 `src/panfrost/d3d12/tests/`：电脑上的单测，不选组，理由 `host unit test only`。
   2. 含 `src/panfrost/d3d12/`：取文件表里这个文件的中模块；结果只有 `VID` 时不选组，理由 `video: vid-regress.ps1 -D3d12Video`；文件不在表里时全选，理由 `not in the map`。
   3. 以 `src/panfrost/vulkan/`、`src/panfrost/lib/`、`src/panfrost/compiler/`、`src/compiler/`、`subprojects/dxil-spirv`、`subprojects/dxbc-spirv`、`driver/` 开头（或路径中间含 `/` 加这些前缀）：全选，理由 `shared code`。
   4. 是 `mesa/tests/d3d12probe/` 下的 `d3d12probe*.c`（主程序 `d3d12probe.c` 与拆出的各 `.c`，例如 `d3d12probe_core.c`）、`d3d12probe*_priv.h`（私有头）、`d3d12probe.h` 或 `gen-pso-dxil.ps1`：选全部探针组，理由 `probe main`。
   5. 是 `mesa/tests/d3d12probe/d3d12probe_<名>[_<后缀>…].h`（含 `_dxil.h`、`_dxbc.h`，以及 `d3d12probe_draw_ops.h` 这类拆出的组头）：只选探针组 `<名>`（`d3d12probe_` 后的第一段），理由 `probe <名>`；组表里没有 `<名>` 时全选，理由 `not in the map`（新加的探针组不能静默漏测）。
   6. 其余（文档、别的 API、工具）：不选组，理由 `outside D3D12`。
4. 模块集合与每个组的模块集合有交集即选；`-Suite` 没给时不选测试集的组。
5. 要 `-Session1` 的组（`present`、`dflip`）、要 `-Fault` 的组（`hang`）、要包里有 x64 与 x86 两份探针的组（`arch`）在条件不满足时不选，计划里写 `skipped: needs -Session1`、`skipped: needs -Fault` 或 `skipped: no probe-x64 and probe-x86 in the package`。
6. 选出来是空集时不运行任何程序，末行 `RESULT: PASS (nothing selected)`，退出码 0。

输出行：

- `PLAN <组> <命令> (<理由>)`：选上的组，以及条件不满足而跳过的组。
- `PATH <路径> -> <模块|ALL|probe:<名>|probe:*|none> (<理由>)`：每个改动的路径一行，按给出的次序。
- 全选时理由写全选的起因：给了 `-All` 写 `-All`，三个选择参数都没给写 `no selection given: all groups`，由改动路径引起时写那条路径的理由（`shared code`、`not in the map`）。
- 文件名引起的选组写 `map: <文件>` 的 `PATH` 行；选上的组写 `modules <命中的模块号>`。
- 测试集的组在点名而没给 `-Suite` 时进计划并写 `skipped: needs -Suite`。

## 探针组

参数取自探针自己的命令行。`条件` 一列写"缺省"时总是运行。

| 组 | 命令 | 中模块 | 条件 |
|---|---|---|---|
| `off` | 不设 `RK_D3D12` 运行 `-caps` | `D12-LOAD` | 缺省 |
| `caps` | `-caps` | `D12-LOAD`、`D12-PVK` | 缺省 |
| `device` | `-device` | `D12-LOAD`、`D12-PVK`、`D12-BIND` | 缺省 |
| `devloop` | `-devloop 50` | `D12-LOAD`、`D12-MEM` | 缺省 |
| `mem` | `-mem` | `D12-MEM` | 缺省 |
| `queue` | `-queue` | `D12-QUE` | 缺省 |
| `bind` | `-bind` | `D12-BIND` | 缺省 |
| `pso` | `-pso` | `D12-DXIL`、`D12-BIND`、`D12-SM6` | 缺省 |
| `cmd` | `-cmd` | `D12-CMD`、`D12-QUE` | 缺省 |
| `compute` | `-compute` | `D12-CMD`、`D12-DXIL`、`D12-BIND` | 缺省 |
| `tex` | `-tex` | `D12-TEX` | 缺省 |
| `gfx` | `-gfx` | `D12-PSO`、`D12-GSH`、`D12-DRAW` | 缺省 |
| `draw` | `-draw` | `D12-DRAW`、`D12-RT`、`D12-PSO` | 缺省 |
| `qry` | `-qry` | `D12-QRY` | 缺省 |
| `pred` | `-pred` | `D12-QRY` | 缺省 |
| `indir` | `-indir` | `D12-QRY`、`D12-CMD` | 缺省 |
| `gts` | `-gts` | `D12-GTS` | 缺省 |
| `gsh` | `-gsh` | `D12-GSH`、`D12-TEX` | 缺省 |
| `input` | `-input` | `D12-GSH` | 缺省 |
| `istat` | `-istat` | `D12-X12` | 缺省 |
| `x12` | `-x12` | `D12-X12` | 缺省 |
| `ebar` | `-ebar` | `D12-X12` | 缺省 |
| `sm6` | `-sm6` | `D12-SM6`、`D12-DXIL` | 缺省 |
| `cache` | `-cache` | `D12-CACH` | 缺省 |
| `share` | `-share`，再 `-sharefence` | `D12-SHR` | 缺省 |
| `arch` | `probe-x64\d3d12probe.exe` 与 `probe-x86\d3d12probe.exe` 各 `-device`、`-cmd`、`-compute` | `D12-INTG`、`D12-LOAD` | 包里有这两份探针时 |
| `present` | `-present` | `D12-PRES` | 要 `-Session1` |
| `dflip` | `-dflip` | `D12-PRES` | 要 `-Session1` |
| `hang` | `-hang` | `D12-INTG` | 要 `-Fault` |

- 表里的一行是"一次运行的参数"；`share` 有两个元素，依次运行 `-share` 与 `-sharefence`；`arch` 对两份探针各运行三个参数，共六次，说明里带程序名与参数。
- 除 `off` 外每组给子进程设 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`。脚本只给子进程设环境变量，不建、不删开关文件。
- 探针组的判定只看探针自己的 `RESULT` 行：`pass` 大于 0、`fail=0`、`exit=0` 为通过；`pass=0 fail=0` 不算通过（那时什么都没执行）。`SKIP` 只写进说明，不判失败。没有 `RESULT` 行时判失败，说明写 `no RESULT line`。
- 每组的输出写 `<LogDir>\<组>.txt`；一组多次运行（`share`、`arch`）的输出写进同一个文件。
- 探针在包根；x64 与 x86 的探针在 `probe-x64\` 与 `probe-x86\`，找不到时也试 `<GpuRoot>\tools\`。一行也找不到时这一组判失败，写出找过的两个目录。
- 开窗口的只有 `present` 与 `dflip`：三次建立不呈现，窗口在整组运行期间是 RGB(64,64,64) 的底色；六次呈现每帧整清同一底色，再在 y=112 画一个 32×32 的绿方块，每帧右移 4 像素。`dflip` 铺满主显示器，同样的底色，在屏幕中线上画一个 48×48 的绿方块，每帧右移 4 像素。两者都是长时间不变的底色加一个小方块，符合测试画面不闪烁的规则，直接运行即可。画面对照[探针：图形 › 探针的画面](../probe-graphics/README.md#探针的画面)。会话 1 的每次调用由计划任务起 `cmd.exe`，把探针的输出重定向进文件，桌面上出现一个控制台窗口，探针结束时消失。
- 没给 `-Session1` 时 `present` 与 `dflip` 不选；给了而机器上没有控制台用户时这两组记 INFO `skipped: no console user`。
- `hang` 会让整卡复位，只有 `-Fault` 时运行。它自己那一段时间里的 `E` 行与复位行不计：组的起止各取内核日志末行的时间戳，按行首时间戳定归属，续行沿用上一行；时间戳取不到时说明写出来，那些行仍然计入。
- 一组超时（`-TimeoutSec`）时记 FAIL，说明写 `hung: killed after <n> s (<程序> <参数>)`。

### `off` 组的判据

`off` 组判"缺省关时不影响其他接口"。子进程的环境里删去 `RK_D3D12`，并先确认 `C:\rock5t\rk_d3d12_on.txt` 不存在；存在时这一组记 INFO `skipped: switch file present: <路径>` 并写出路径，不删文件。

`d3d12probe -caps` 的输出要同时满足三项：

1. 本 GPU 那一行建设备失败。本 GPU 按 LUID 认：取 `D12P-DXCORE attr=d3d12_graphics` 一行里不是软件适配器的那个 LUID，在 `D12P-ADAPTER a<k> luid=<LUID>` 行换成序号，再看 `D12P-CREATE a<k>` 行的 `hr` 全部不是 0。不按名称、厂商与设备号或 DXGI 序号 0 认：DXGI 0 号是与本 GPU 同名同 ID 的虚拟显示器，也能建设备。
2. WARP 那一行建设备成功：`D12P-ADAPTER` 里 `software=1` 的适配器至少有一条 `hr=0x00000000` 的 `D12P-CREATE` 行。
3. 本进程的用户态日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 有 `d3d12 off` 行。

说明行写 `GPU a<k> luid=<LUID>: <n> create line(s): <n> built, <n> failed; WARP a<k>: built a device; log: <d3d12 off 行原文>`；不通过时逐项写缺的那一条。

## 测试集一步

- 只有给了 `-Suite` 且选出了测试集组时运行。
- 命令是 `<Suite>\run-vkd3d-tests.ps1 -PkgDir <Suite> -Groups <选出的组> -Jobs <SuiteJobs> -WorkDir <LogDir>\vkd3d`。
- 探针组用的 `d3d12probe.exe`（在包根，找不到时在 `<GpuRoot>\tools\`）找到时，命令另加 `-Probe <该探针>`。运行器按缺省的 `-Adapter auto` 先运行一次探针的 `-caps` 选出本 GPU 的 DXGI 序号；给了 `-Probe` 时只用这一份，不再按它自己的候选次序（正在用的驱动包目录、`<Suite>`）去找，测试集目录里不必另放探针。没有找到探针时不加 `-Probe`，由运行器自己找；它也找不到时报 `probe not found, tried: …`，这一行进本步的输出与说明。
- 外层超时是 `-TimeoutSec` 乘以选出的组数：每条用例自己的超时由运行器的缺省 120 秒与并行数管，这一步只是外层的保险。
- 判定读运行器的末行 `VKD3D-RUN: done`：`fail`、`crash`、`timeout` 都为 0 且 `pass` 大于 0 为通过；有 `VKD3D-RUN: stopped:` 一行（例如适配器不符）或没有末行为失败。`skip` 只写进说明，不判失败。
- 说明写退出码与末行原文，并写出不满足的那几项。
- `results.csv` 与 `logs\` 在 `<LogDir>\vkd3d\` 下；比对时 `-Results` 指那份 `results.csv`。

## 内核日志

- 开始前记一次整份日志的长度与整份文件里的 `E` 行种类（去掉十六进制与十进制数字，同一类错误不因地址或计数不同算成新种类）。
- 全部组运行结束后等 15 秒让日志落盘，只读开始之后新写的一段；运行期间日志轮转时，先读 `.log.1` 从起点到那时的长度，再读当前文件从 0 起。
- 两项各记一行：新出现的 `E` 行种类（`e-kinds.txt` 存这一段里全部的种类），有新的判 FAIL；复位与超时恢复行（`tdr:` 的 `ResetFromTimeout`、`RestartFromTimeout`、`ResetEngine`，`reset:` 与 `sched: pre-reset`、`sched: post-reset`），有判 FAIL。
- 读不到这一段（文件不在、被截断或轮转了两次）时只记 INFO 并写出原因；文件整个不在时判 FAIL。

## 对照上一次

`-Baseline <目录>` 给出上一次的日志目录时，最后把两边都有的同名输出逐份比 `TEST` 行：取"测试名 状态"的有序表逐项比（探针各组不输出校验值）。全部相同记 PASS 并写行数，不同时写出前三处不同并判 FAIL。只有一边有的文件记 INFO，不判。

## 文件表

`d12-regress-files.psd1` 是 mesa 的 `src/panfrost/d3d12/` 下每个非测试文件对应的中模块号，共 273 个文件。两个键：`Files`（相对该目录的路径 → 中模块号，升序）与 `Source`（生成时用的 mesa 引用与提交）。

一个文件的模块取两处的并集：

1. 文件名前缀规则：一张"前缀正则 → 中模块"的表，规则按模块分组排列，逐条匹配、命中的全部取并集，不是第一条命中即停。它认得多数的源文件与头文件。
2. 模块文档"代码位置"表里写到它的那些文档号，取前两段（`D12-GTS-SO` 取 `D12-GTS`）。

只用规则覆盖不全（有的源文件只写在共享资源一份文档里），只用文档也覆盖不全（构建文件与一批头文件文档没有写到），因此两者取并集。两边都没有的文件不进表；回归按"不在表里"处理（全选），以免漏测。只有 `VID` 的文件归硬件视频的回归（`vid-regress.ps1 -D3d12Video`），D3D12 回归不选组。

生成：

```
pwsh -NoProfile -File tools\d12\gen-d12-regress-files.ps1 -GpuWin . -MesaRepo mesa\src\mesa-26.0.8 -MesaRef rk3588gpu
```

结果：末行 `GEN-D12-REGRESS-FILES: OK files=<n> of=<n> rules=<n> docs=<n> docsRead=<n> source='<引用> <提交>' out=<路径>`。生成命令原样记在文件头，键与值按序数排序，同一输入两次生成逐字相同。文件表随 mesa 的提交与模块文档变化，改动后重新运行，不手改生成的文件。

## 与整套回归的接法

整套回归脚本 `tools\run-stage2-t4b.ps1` 带 `-D3d12` 在视频轮之后、该轮的日志窗口之外运行一轮：

```
pwsh -NoProfile -File <Package>\d12-regress.ps1 -Package <Package> -GpuRoot <GpuRoot> -LogDir <-base 目录>\d12-regress -All
```

- `-D3d12Modules <号,…>` 时把 `-All` 换成 `-Modules <号,…>`；`-D3d12Suite <目录>` 时另加 `-Suite <目录>`。这两个参数只能与 `-D3d12` 同给，单独给出时脚本按参数错误停下。
- 超时 3600 秒。汇总表里只记一行，步骤号按被测模块的文档号记为 `D12-TEST-REG`。
- 判定是退出码 0、没有超时、标准输出末个非空行以 `RESULT: PASS` 开头。各组的明细、每组的输出与测试集的 `results.csv` 在 `-base` 目录的 `d12-regress\` 下，子进程的标准输出另存 `d12-regress-run.txt`。
- 判法的完整一表见[回归 › D3D12 轮的判据（D12-TEST-REG）](../../../testing/board/regression/testing.md#D3D12%20轮的判据（D12-TEST-REG）)。

生成驱动包时 `tools\build.ps1` 把 `d12-regress.ps1`、两张表与 `d12-apps.ps1` 拷进包根，`d12-godot\` 整个目录拷进 `<包>\d12-godot\`，`d12-apps.ps1` 要的内核日志判法库 `tools\lib\kernel-faults.ps1` 拷成 `<包>\lib\kernel-faults.ps1`。缺这些文件时构建日志列出 `(missing)` 的项。

## 运行环境

- 开发板：管理员 pwsh 7、驱动包、设备 `ACPI\RKCP3005\0` 在、内核日志 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`。
- 测试集一步另要 `-Suite` 指向的产物目录。
- `-Session1` 要会话 1 有控制台用户；`-Fault` 要接受整卡复位带来的短暂黑屏。

## 本目录的文件

- `README.md`：本文件。
- `testing.md`：电脑上的单测、开发板判据与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
