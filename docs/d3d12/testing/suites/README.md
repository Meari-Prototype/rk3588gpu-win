---
id: D12-TEST-SUITE
title: 外部测试集
paths:
  - tools/vkd3d/build-vkd3d-tests.ps1
  - tools/vkd3d/run-vkd3d-tests.ps1
  - tools/vkd3d/compare-vkd3d.ps1
  - tools/vkd3d/expect.txt
  - tools/vkd3d/test/run-tests.ps1
  - mesa/tests/build-tests.ps1
  - tools/deploy-gpu.ps1
  - tools/cts/run-deqp-vk.ps1
---
# 外部测试集

vkd3d-proton 的 D3D12 测试集作测试工具（LGPL，不进驱动包）：在电脑上只编测试程序，在开发板上按组运行，再与上一次结果、WARP 参照和已知失败清单比对。本文件写构建、运行与比对的要求；电脑上的单测与验证记录见 [testing.md](testing.md)。

- 代码位置：`tools/vkd3d/build-vkd3d-tests.ps1`（构建）、`tools/vkd3d/run-vkd3d-tests.ps1`（采用板上运行器）、`tools/vkd3d/compare-vkd3d.ps1` 与 `tools/vkd3d/expect.txt`（比对与已知失败清单）、`tools/vkd3d/test/run-tests.ps1`（电脑上的单测）。

## 职责与边界

- 负责：测试程序的构建与产物整理、板上按组运行与结果表、与上一次结果和 WARP 参照的比对、已知失败清单。
- 不负责：被测驱动的行为，归各功能模块；驱动的构建与安装，归[安装与发布](../../../install/README.md)（`INS`）；探针的结果，归[探针：能力与计算](../probe-compute/README.md)（`D12-TEST-PCS`）与[探针：图形](../probe-graphics/README.md)（`D12-TEST-PGFX`）。

## 构建

### 前提

| 项 | 要求 |
|---|---|
| 源码副本 | `tools-dl\vkd3d-proton\src` 是完整的源码树（含 `meson.build`、`tests\`、`libs\vkd3d-common\`、`include\`、`COPYING`），另有一份 `COMMIT.txt` 写上上游提交号 |
| widl | 经 WSL 调用 `x86_64-w64-mingw32-widl`，缺省写法 `wsl -d Ubuntu-24.04 -- x86_64-w64-mingw32-widl`，用 `-Widl` 改 |
| 编译器 | VS 2022 BuildTools 自带的 clang-cl、lld-link 与 dumpbin（`vcvarsall` 的 `x64` 或 `x64_arm64` 档） |
| Vulkan 头 | `khronos\Vulkan-Headers\include`；源码副本里没有这份子模块时用本机最新一版 Vulkan SDK 的 `Include`（只读，只作 `-I`），日志写一行用的哪份 |

- `COMMIT.txt` 的内容须是 8 位以上十六进制；构建取前 8 位，填进 `vkd3d_build.h` 与 `vkd3d_version.h` 的版本串。
- widl 的命令不存在或无法启动时，构建在生成头之前失败并写出原因。
- 不需要 meson、ninja、Vulkan 驱动、dxil-spirv 与 glslang。

不用 vkd3d-proton 自己的 meson 工程构建，原因有两项。其一，meson 会同时编出它的 D3D12 翻译层 `d3d12.dll`；测试程序在 Windows 上经 `LoadLibraryA("d3d12.dll")` 装载系统运行时，同目录的那份 `d3d12.dll` 会按 DLL 搜索次序顶替系统运行时，测的就不是本驱动。其二，翻译层还要 Vulkan 头、dxil-spirv 子项目与 glslang，测试程序都用不到。因此用本项目 clang-cl 工具链只编测试程序，源文件、宏与链接库照 `tests\meson.build`、`libs\vkd3d-common\meson.build` 与根 `meson.build` 的 Windows 分支（`dxgi`、`version`、`pathcch`）。

### 命令

先编 x64，再编 ARM64：ARM64 档在电脑上运行不了，它的用例清单与分组表从邻居目录 `pkg-x64` 取。

```
pwsh -NoProfile -File tools\vkd3d\build-vkd3d-tests.ps1 -Arch x64
```

```
pwsh -NoProfile -File tools\vkd3d\build-vkd3d-tests.ps1 -Arch arm64
```

结果：末行 `BUILD-VKD3D-TESTS: OK arch=<arch> tests=590 groups=33 pkg=<目录>`。失败时末行 `BUILD-VKD3D-TESTS: FAIL <哪一步> <原因>`，退出码 1。

| 选项 | 作用 |
|---|---|
| `-Src` | 源码副本的根，只读。缺省 `tools-dl\vkd3d-proton\src` |
| `-Arch` | `x64` 或 `arm64`。缺省 `arm64` |
| `-BuildDir` | 构建目录。缺省 `<源码副本上一级>\build-<arch>` |
| `-PkgDir` | 产物目录。缺省 `<源码副本上一级>\pkg-<arch>` |
| `-Widl` | widl 的调用方式 |
| `-Clean` | 先删构建目录，从头生成头并全量重编 |

构建依次做六件事：

1. 导入 `vcvarsall`，取 clang-cl、lld-link 与 dumpbin。
2. widl 按 `include\meson.build` 的 `vkd3d_idl` 表逐份 IDL 生成头到 `<BuildDir>\include\`，再按 `vkd3d_build.h.in` 与 `vkd3d_version.h.in` 生成两个版本头。
3. 编译：源文件清单从 `tests\meson.build` 的 `d3d12_test_src` 与 `libs\vkd3d-common\meson.build` 的 `vkd3d_common_src` 读出，另加 `tests\d3d12_test_utils.c`，不在脚本里另抄一份。参数照 `mesa\tests\build-tests.ps1`：`/MT` 与 `/NODEFAULTLIB:libucrt.lib ucrt.lib` 的混合 CRT，只依赖系统 DLL；第三方源码不加 `/WX`，警告只进日志。
4. 生成转发源并编译：上游在 Windows 上链 `d3d12.lib` 直接调四个 `d3d12.dll` 入口（`D3D12CreateDevice`、`D3D12SerializeRootSignature`、`D3D12CreateRootSignatureDeserializer`、`D3D12SerializeVersionedRootSignature`）。产物要求导入表里不出现 `d3d12.dll`，因此构建目录生成一份转发源，运行时 `LoadLibraryA` 取入口再转发。上游源码不改。
5. 链接与核对：`lld-link` 链 `kernel32`、`user32`、`dxgi`、`version`、`pathcch`；核对 PE 机器类型（x64 `0x8664`、ARM64 `0xAA64`）与导入表，出现 `d3d12.dll` 或其他非系统 DLL 即失败。
6. 用例清单与分组：运行一次 x64 产物的 `--list-tests`（只打印名字，不建设备），与 `tests\d3d12_tests.h` 的 `decl_test` 逐名同序核对，不一致时写出两边独有的名字后失败。名字按定义所在的源文件分组，组名是文件名去掉 `d3d12_` 与 `.c`（`d3d12_query.c` 的组名 `query`）；认 `void test_x(void)`、`void test_x()`（空括号）与 `static void test_x(bool use_dxil)` 三种定义写法；找不到定义时去掉名字末尾的 `_dxbc` 或 `_dxil` 再找；仍找不到时按名字出现在哪个源文件里认组，一个文件都识别不出或出现在多个文件里时构建失败并列出名字，不归进"杂项"组。

ARM64 档另生成一份补头并用 `/FI` 带上：clang 19 的 `intrin.h` 没有声明 Windows SDK 的 `winnt.h` 在 ARM64 上引用的有序 `Interlocked` 内建函数与 `__rdtsc`。补头只含这些声明与一个 `__rdtsc` 的定义，不含 `windows.h`。

### 产物

`tools-dl\vkd3d-proton\pkg-<arch>\`，共 5 个文件：

| 文件 | 内容 |
|---|---|
| `d3d12.exe` | 测试程序，按 `-Arch` 编出的 PE |
| `vkd3d-tests.txt` | 590 个用例名，每行一个，次序同 `--list-tests` |
| `vkd3d-groups.csv` | 表头 `name,group,file`，每个用例一行，`file` 是定义所在的源文件 |
| `COPYING` | 上游的 LGPL 2.1 原文 |
| `SOURCE.txt` | 上游 URL、提交号、架构、本项目构建脚本的路径与脚本提交号，以及一句说明本目录没有翻译层 |

- 590 条、33 组。条数不写死在脚本里：清单与 `d3d12_tests.h` 逐名同序核对，不符即构建失败。
- 产物目录里不得有 `d3d12.dll`、`d3d12core.dll`、`dxgi.dll`；构建脚本核对，有这几份时失败。
- 构建目录与产物目录都在源码副本之外，不纳入版本管理。
- 构建目录留着可增量重编；`-Clean` 从头编。

### 许可

测试程序是 LGPL 2.1：只在电脑上构建，产物不进驱动包，只复制到开发板的 `C:\rock5t\tests\vkd3d-proton\<arch>\`。产物目录附 `COPYING` 与 `SOURCE.txt`，写明随附源码的取得方式（上游 URL 与提交号，另加本项目构建脚本的路径与提交号）。

## 板上运行

### 布局

- `C:\rock5t\tests\vkd3d-proton\<arch>\` 放产物目录的 5 个文件与 `run-vkd3d-tests.ps1`。
- 探针 `d3d12probe.exe` 用于 `-Adapter auto` 选适配器。它随驱动包放在包根：驱动包在 `C:\rock5t\drivers\rk3588gpu\<版本>\`（`tools\deploy-gpu.ps1` 按包的 `DriverVer` 建这个目录），`tools\install-gpu.ps1` 安装时不把探针复制到别处。运行器取 GPU 设备 `ACPI\RKCP3005\0` 的 `DEVPKEY_Device_DriverVersion` 作为版本，到这个包目录找探针；`install-gpu.ps1` 装完核对过这个值等于包版本。
- 包目录里没有时找运行器所在目录（`-PkgDir`）；两处都没有时给 `-Probe`。找不到时的报错列出全部候选，取不到驱动版本时另写原因。

### 选适配器

测试程序的 `--adapter` 是 DXGI 序号。开发板上 DXGI 0 号是与本 GPU 同名同 ID 的虚拟显示器，也能建 D3D12 设备，按名称或 ID 核对分不出两者。因此 `-Adapter auto`（缺省）在排用例之前运行一次 `d3d12probe -caps`（子进程设 `RK_D3D12=1`），取 `D12P-DXCORE attr=d3d12_graphics` 一行 `luids=` 里不是软件适配器的那个 LUID，再在 `D12P-ADAPTER a<k> luid=<该 LUID>` 行得到 DXGI 序号 k-1。DXCore 只列有渲染能力的适配器，不列虚拟显示器。

- 开头打印一行 `VKD3D-RUN: adapter index=<n> luid=<LUID> via=<auto|luid|index>`；`-Warp` 时为 `index=- luid=- via=warp`。
- `-AdapterLuid` 给 LUID 时按它找序号；`-Adapter` 给纯数字时直接用作序号，不运行探针。
- 找不到或找到不止一个时退出码 1，并写出 `-caps` 的适配器各行。

### 每条用例一个进程

- 子进程的环境 = 当前环境加 `VKD3D_TEST_MATCH=<名字>`，删去 `VKD3D_TEST_FILTER`（两个变量不能同给）；不给 `-Warp` 时另设 `RK_D3D12=1`。
- 参数：`--feature-level <级>`（缺省 `11_0`），`-Warp` 时加 `--warp`，否则 `--adapter <序号>`。
- 标准输出与标准错误写进 `<WorkDir>\logs\<名字>.txt`，第二次运行写 `<名字>.attempt2.txt`，不覆盖第一次的。

### 选用例

- 读 `<PkgDir>\vkd3d-tests.txt` 与 `vkd3d-groups.csv`。给 `-Tests` 时只取这些名字，否则给 `-Groups` 时取这些组，都不给时全部。
- 不给 `-IncludeStress` 时去掉名字含 `stress` 的用例（12 条，单条耗时数分钟到数十分钟）。
- `dxvk_interop_device` 组用 vkd3d-proton 自己的 D3D12 接口，系统运行时没有这些接口，缺省不运行；只有 `-Groups` 点名该组时才运行。用 `-Tests` 点名该组的用例时退出码 1 并写出用例名与原因。
- 不认识的组名或用例名退出码 1 并写出名字。

### 参数

| 参数 | 作用 |
|---|---|
| `-PkgDir` | 产物目录，含 `d3d12.exe`、`vkd3d-tests.txt`、`vkd3d-groups.csv`。缺省脚本所在目录 |
| `-Groups` | 组名，逗号分隔或数组 |
| `-Tests` | 用例名，逗号分隔或数组 |
| `-Jobs` | 并行进程数，1～64，缺省 4 |
| `-TestTimeoutSec` | 单条用例的超时秒数，缺省 120；到时杀掉进程树，记 `Timeout` |
| `-WorkDir` | 工作目录，放 `results.csv` 与 `logs\`。缺省 `<PkgDir>\run-<时间>`；继续运行给同一个目录 |
| `-Warp` | 用 WARP（`--warp`，子进程不设 `RK_D3D12`） |
| `-Adapter` | DXGI 序号，缺省 `auto` |
| `-AdapterLuid` | 适配器的 LUID，写法同 `D12P-ADAPTER` 行 |
| `-Probe` | 探针路径。缺省依次找 `C:\rock5t\drivers\rk3588gpu\<GPU 设备的 DriverVersion>\d3d12probe.exe`、`<PkgDir>\d3d12probe.exe` |
| `-ExpectAdapter` | `Adapter:` 行要匹配的正则，大小写不敏感。缺省本 GPU 的厂商号与设备号 `50434b52:35303033`（不看设备名）；`-Warp` 时缺省 `1414:008c` |
| `-FeatureLevel` | `--feature-level` 的取值，缺省 `11_0` |
| `-IncludeStress` | 连名字含 `stress` 的用例一起运行 |
| `-KernelLog` | 内核日志的路径，缺省 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` |
| `-UmdLogDir` | 用户态日志的目录，缺省 `C:\rock5t\tmp` |
| `-ExeOverride` | 用指定的程序代替 `d3d12.exe`，只在单测里用 |
| `-WhatIf` | 只打印选出的用例数与参数，不建目录、不运行程序 |

并行数缺省 4，不按 CPU 数：与 Vulkan CTS 的运行脚本 `run-deqp-vk.ps1` 的缺省相同；开发板上 8 个核都按 CPU 数会让单条用例的超时判不准。

### 一条用例的判定

| 情形 | 状态 | 原因列 |
|---|---|---|
| 超时被杀 | `Timeout` | `timed out` |
| 没有末行 `d3d12: <n> tests executed (…)` | `Crash` | 退出码的十六进制写法 |
| 失败数大于 0 | `Fail` | 第一条 `Test failed:` 行（截到 200 字符） |
| 执行数为 0 | `Skip` | 第一条 `Test skipped:` 行（截到 200 字符） |
| 其余 | `Pass` | `successful todo` 大于 0 时写 `todo succeeded <n>` |

末行 `VKD3D-RUN: done tests=<n> pass=<n> fail=<n> skip=<n> crash=<n> timeout=<n> rerun=<n> workdir=<目录>`。退出码 0 = 运行结束（用例失败不算脚本失败）；1 = 脚本或输入出错、适配器不符。

### 适配器核对

- 每条用例（含再次运行）在自己的输出里找 `Adapter: ` 行，与 `-ExpectAdapter` 不符时停止排新用例，仍在运行的用例收尾后退出码 1，停止行写出读到的那一行。
- 一条 `Adapter:` 行都没读到时不中途停止：全部运行结束（含再次运行）仍一条都没有时退出码 1，停止行写 `cannot verify the adapter`。原因：首条用例超时、再次运行才打出这一行时，中途停止会把整轮误判为停止。

### 重叠用例的再次运行

一条用例记 `Crash`、`Timeout`，或它运行期间的用户态日志出现设备移除行、内核日志出现复位或超时恢复行时，与它运行时间有重叠的其它用例在全部运行结束后再逐条单独运行一次（视为并行 1），以第二次的结果为准，`attempt` 列记 2。命中条件的这条用例自身不再次运行，保留第一次的结果。

原因：开发板只有一块 GPU，一个进程让 GPU 复位会让同时在运行的进程一起失败，重叠的用例会连带记 `Crash`。

- 内核日志在开始时与结束时各记一次长度；全部运行结束后等 15 秒让日志落盘，再逐条用例读它那一段。运行期间日志轮转时，把 `.log.1` 的尾部与当前文件拼起来；轮转两次或文件被截断时读不到，只记一次警告。
- 第一次的行在再次运行时移到 `results-attempt1.csv`，`results.csv` 每个用例只留最终的一行。

### 结果表与继续运行

`results.csv` 的列：`name,group,status,executed,failures,skipped,todo,todo_succeeded,bugs,exit,seconds,attempt,reason`。

- 继续运行给同一个 `-WorkDir`：`results.csv` 里已有结果的用例跳过，不管结果是 `Pass` 还是 `Crash`。
- 一行结果一次写入；写到一半出错时退回到追加之前的位置，不留半行。文件被别的进程占着时每秒重试一次，最多 20 次（合计约 19 秒）。
- 脚本自己的每一行同时追加到 `<WorkDir>\run-vkd3d-tests.log`，每次运行开头写一行 `==== <时刻> run-vkd3d-tests: <参数>`。经 ssh 运行又用 `*>` 重定向时，`[Console]::WriteLine` 写的行留不下来，进度看这个文件。

运行目录：

| 路径 | 内容 |
|---|---|
| `results.csv` | 第一行是表头，下面每个用例一行，只留最终结果 |
| `results-attempt1.csv` | 再次运行过的用例的第一次结果 |
| `run-vkd3d-tests.log` | 进度、每条用例的 `start` 与 `done` 行、汇总行 |
| `logs\<名字>.txt` | 用例的标准输出与标准错误 |
| `logs\<名字>.attempt2.txt` | 再次运行的第二次输出 |
| `caps.txt` | `-Adapter auto` 或 `-AdapterLuid` 时探针 `-caps` 的输出 |

同一 `WorkDir` 里还有驱动的用户态日志与内核日志证据时，一并取回；比对只读 `results.csv`。

## 比对

```
pwsh -NoProfile -File tools\vkd3d\compare-vkd3d.ps1 -Results <results.csv> [-Previous <上一次的 results.csv>] [-Reference <WARP 的 results.csv>] [-Expect <清单>] [-OutFile <报告>]
```

比对在电脑上运行。失败 = `Fail`、`Crash`、`Timeout`；`Skip` 单独计数。

### 四类与清单过期

每条失败的用例按下面的次序取第一条命中的：先查 `expect.txt`（④），再比上一次结果（①），再比 WARP 参照（②、③）。

| 类 | 条件 | 含义 |
|---|---|---|
| ④ 已知 | 命中 `expect.txt` 的条目 | 已查明原因、不打算修的失败 |
| ① 回退 | 上一次结果里通过 | 这次改动让它失败，先查改动 |
| ② 驱动 | WARP 参照里通过，或参照里没有这条（没给参照、参照里跳过的也算这一类） | 系统运行时的软件光栅器能过而本驱动不能，按驱动的问题计 |
| ③ 双方 | WARP 参照里也失败 | 测试或系统运行时一侧的原因，不算本驱动的问题 |

- ⑤ 清单过期不在这条次序里，单独判：本次通过而 `expect.txt` 写 `Fail` 的用例，说明清单与实际不符，应删掉或改正那一行。
- ② 在 ③ 之前：参照里既没通过也没失败（`Skip`）时按没有参照处理，不按"参照也失败"计。

### 报告

- 开头五行写四份输入的路径（每行一份，没给参照时写 `-`）与一行 `rows: total=<n> pass=<n> failed=<n> skip=<n>`。
- 五段各一行标题与若干明细行，明细行格式 `  <用例名>,<组>,<状态>,<分类依据>; <原因>`。
- 末行 `COMPARE-VKD3D: regress=<n> driver=<n> both=<n> known=<n> stale=<n> skip=<n>`。
- `-OutFile` 把同一份报告另写一份到文件。

### 退出码

| 退出码 | 含义 |
|---|---|
| 0 | 没有 ①② 两类 |
| 2 | 有 ①② 两类中的任一条 |
| 1 | 输入有错：文件不存在、表头不是运行器写的那一份、列数不是 13、状态不认识、清单格式不对。末行 `COMPARE-VKD3D: FAIL (<原因>)` |

### 已知失败清单

`tools\vkd3d\expect.txt`，`-Expect` 可改路径。每行四列，以空白分隔：

```
<用例名或带 * 的通配> <Fail|Skip> <中模块号> <原因>
```

- 原因可以含空格，取到行末。`#` 开头的行与空行忽略。
- 第二列是这条用例应有的状态：`Fail` = 预期失败，`Skip` = 预期跳过。本次通过而这里写 `Fail` 的记⑤；写 `Skip` 的条目不在⑤的范围内。条目写 `Skip` 而本次失败时归④，依据里注 `(expects Skip, got Fail)`。
- 第三列是中模块号；与本驱动的模块对不上的条目写 `-`。
- 带 `*` 的条目按通配符匹配整个用例名（`*` 匹配任意个字符），其余按整名相同，都区分大小写。同一用例命中多条时先查精确表，再按文件里的次序试通配条目。
- 格式不对的行让比对以退出码 1 停下并写出行号。
- 初始只有 `dxvk_interop_device` 组的两条（`test_vkd3d_dxvk_cmdbuf_interop`、`test_vkd3d_out_of_band_interop`，都是 `Skip`）。只放已查明原因、不打算修的条目；修好之后删掉对应的行。

## 组与中模块的对照

组名是定义所在的源文件名去掉 `d3d12_` 与 `.c`。右列是该组的用例数，合计 590，以产物目录的 `vkd3d-groups.csv` 为准。

| 组 | 中模块 | 条数 |
|---|---|---|
| `shaders` | `D12-DXIL`、`D12-GSH` | 65 |
| `descriptors` | `D12-BIND` | 60 |
| `sm_advanced` | `D12-SM6` | 52 |
| `command` | `D12-CMD`、`D12-DRAW`、`D12-QUE` | 40 |
| `copy` | `D12-DRAW`、`D12-CMD`、`D12-TEX` | 38 |
| `resource` | `D12-MEM`、`D12-TEX` | 34 |
| `pso` | `D12-PSO`、`D12-CACH` | 29 |
| `device` | `D12-LOAD` | 26 |
| `raytracing` | `D12-ADV` | 26 |
| `sync` | `D12-QUE` | 23 |
| `tessellation` | `D12-GTS` | 20 |
| `render_target` | `D12-RT` | 19 |
| `bindless` | `D12-SM6`、`D12-BIND` | 16 |
| `robustness` | `D12-BIND`、`D12-MEM` | 16 |
| `depth_stencil` | `D12-RT`、`D12-PSO` | 13 |
| `sampler_feedback` | `D12-ADV` | 13 |
| `sparse` | `D12-TILE` | 13 |
| `query` | `D12-QRY` | 11 |
| `clear` | `D12-RT`、`D12-CMD` | 10 |
| `enhanced_barriers` | `D12-X12` | 10 |
| `workgraphs` | `D12-ADV` | 10 |
| `root_signature` | `D12-BIND` | 8 |
| `vrs` | `D12-ADV` | 7 |
| `geometry_shader` | `D12-GTS` | 6 |
| `mesh_shader` | `D12-ADV` | 6 |
| `clip_cull_distance` | `D12-GTS`、`D12-GSH` | 4 |
| `streamout` | `D12-GTS` | 4 |
| `win32_exclusive` | `D12-MEM`、`D12-QUE` | 3 |
| `dxvk_interop_device` | 无（vkd3d 专有接口，缺省不运行） | 2 |
| `pso_blob` | `D12-CACH` | 2 |
| `rov` | `D12-ADV` | 2 |
| `dstorage` | `D12-ADV` | 1 |
| `va` | `D12-MEM` | 1 |

- 8 条用例（`test_immediate_constant_buffer_dxbc` 一类的 `_dxbc`、`_dxil` 成对用例）写成 `void test_x()`（空括号），按定义所在的文件归组：`d3d12_shaders.c` 6 条（`shaders` 组）、`d3d12_descriptors.c` 2 条（`descriptors` 组）。上表已计入。
- `dxvk_interop_device` 的 `Modules` 为空，按模块与 `-All` 都不选它，只有 `-Groups` 点名时才运行。
- 测试集里没有建窗口的用例，全部离屏；`-present`、`-dflip` 一类的可见画面只在探针里。

## 运行环境

- 电脑：VS 2022 BuildTools、WSL 里的 widl、源码副本。
- 开发板：管理员 pwsh 7、驱动包、探针 `d3d12probe.exe`（`-Adapter auto` 时）。`-Warp` 时不需要本驱动。
- 构建、运行与比对都不需要网络。

## 本目录的文件

- `README.md`：本文件。
- `testing.md`：电脑上的单测、开发板判据与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
