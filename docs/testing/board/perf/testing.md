# 图形性能基准的测试

- 文档号：`TST-BRD-PERF`。

本文件写运行参数、输出行与退出码、打包与上板步骤、判据、电脑上的单测与验证记录。程序的计时与核对原理见[设计](design.md)。

## 前提

- 开发板：管理员权限的 pwsh 7；五个 ARM64 程序在套件目录里；D3D11、Vulkan 与 OpenGL 的驱动已安装；D3D12 由组表给子进程设 `RK_D3D12=1`。
- 开发板：内核日志在 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`，或由 `-KernelLog` 给出实际路径。
- 开发板：有 `C:\rock5t\tests\perf`，套件复制到这个目录下。
- 电脑：pwsh 7、`git`（打包时取套件版本）、`mesa/tests/out/arm64/` 下的五个程序。
- 全部离屏：四个程序都不出可见画面，运行时不需要人在场。

## 运行参数

### 四个基准程序

| 参数 | 含义 | 缺省 |
|---|---|---|
| `-s <场景,…>` | 运行哪些场景，逗号或加号分隔 | 全部五个 |
| `-T <毫秒>` | 单次提交的目标时间，1 至 1000 | 200 |
| `-r <次数>` | 正式测量的次数，1 至 64 | 5 |
| `-h`、`--help` | 输出用法，以退出码 0 结束 | — |
| `-a <序号>` | D3D 两个程序：DXGI 适配器序号 | 按适配器规则选 |
| `-luid <高>:<低>` | D3D 两个程序：按 LUID 指定适配器 | — |
| `-warp` | D3D 两个程序：用 WARP，只在电脑上核对时用 | — |
| `-d <序号>` | `vkbench`：Vulkan 设备序号 | 按设备规则选 |
| `-t <毫秒>` | `vkbench`：等栅栏的上限 | 10000 |
| `--validate` | `vkbench`：启用 `VK_LAYER_KHRONOS_validation` | 不启用 |

`-luid` 的两段先按十进制或 `0x` 前缀解析，不成的按十六进制解析。`-a` 给出的是 DXGI 序号，不是 LUID。

四个程序共用参数解析，`-a`、`-luid`、`-warp`、`-d` 在其中都会被接受；只有各程序 `-h` 列出的参数生效，其余程序忽略这些开关。`-t` 与 `--validate` 只有 `vkbench` 认识，别的程序收到时按用法错误处理。

`mesa/tests/build-tests.ps1 -Validate` 只对 x64 有意义，对 `vkbench` 追加 `--validate -t 10000` 并按末行 `VALIDATION errors=<n> warnings=<n> perf=<k>` 判：`errors` 不为 0 或退出码非 0 即失败。

### 板上运行器

| 参数 | 含义 | 缺省 |
|---|---|---|
| `-Kit` | 套件目录 | 脚本所在目录 |
| `-WorkDir` | 工作目录 | `<Kit>\runs\<驱动版本>-<yyyyMMdd-HHmmss>` |
| `-Modules <文档号,…>` | 按文档号选组 | — |
| `-Changed <路径,…>` | 按改动的路径选组 | — |
| `-ChangedFile <文本文件>` | 每行一个路径，与 `-Changed` 合并 | — |
| `-Groups <组名,…>` | 只运行这些组 | — |
| `-All` | 运行全部组 | — |
| `-Plan` | 只打印选组结果与理由，不运行、不写文件 | — |
| `-WarmupSec <秒>` | 预热时长，0 至 600 | 10 |
| `-TimeoutSec <秒>` | 每组每次运行的上限，10 至 3600 | 120 |
| `-KernelLog <路径>` | 内核日志 | `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` |
| `-DryRun` | 打印选组理由与每组命令，不运行、不写文件 | — |
| `-NoStablePower` | 不打开稳定功耗状态，读数在驱动按负载调档的状态下取 | 不给时打开 |

选组的判定次序见[设计 › 选组](design.md#选组)。一个选组参数都不给时运行全部组。`-Plan` 的退出码取选组库给出的值：正常为 0，组名写错为 1。`-DryRun` 的退出码为 0。

`-TimeoutSec` 到时结束整个进程树，该组记失败。`-WarmupSec 0` 关闭预热。

### 比对

| 参数 | 含义 |
|---|---|
| `-New <目录>` | 这一次的工作目录 |
| `-Old <目录>` | 上一包的工作目录 |
| `-Groups <组表>` | 组表路径，取每组的 `Threshold`、`MaxSpread`（可选，缺省 0.15）与命令；缺省是本仓库的 `tools/board/perf-bench-groups.psd1` |
| `-OutFile <文件>` | 同时把输出写一份到这个文件 |

### 打包

| 参数 | 含义 | 缺省 |
|---|---|---|
| `-Out <目录>` | 套件目录；已存在时必须为空或其中有 `KIT.txt` | 必须有 |
| `-Tests <目录>` | 五个程序的产物目录 | `<仓库>\mesa\tests\out\arm64` |
| `-Root <目录>` | 仓库根 | 脚本的上两级目录 |
| `-BenchCommon <文件>` | `bench_common.h` 的路径 | `<仓库>\mesa\tests\gfxbench\bench_common.h` |

## 输出行与退出码

### 基准程序

| 行 | 格式 | 何时输出 |
|---|---|---|
| `BENCH-INFO` | `BENCH-INFO api=<api> version=<版本> device="<名>" vendor=0x<4 位> device_id=0x<4 位> timer=<gpu\|cpu>` | 开头一行 |
| `BENCH-ADAPTER` | `BENCH-ADAPTER index=<n> luid=<高>:<低> via=<pick\|luid\|index\|warp>` | D3D 两个程序各一行；`-warp` 时 `index` 写 -1 |
| `BENCH-DEVICE` | `BENCH-DEVICE index=<n> name="<名>" driver="<驱动名>" type=<类型> luid=<高>:<低> via=<pick\|index>` | `vkbench` 一行 |
| `BENCH` | `BENCH api=<api> scene=<场景> value=<读数> unit=<单位> gpu_ms=<中位数> cpu_ms=<中位数> k=<K> reps=<次数> spread=<4 位小数> check=pass` | 每个场景一行 |
| `BENCH`，核对不符 | 同一行以 `check=fail at=<x>,<y> got=<r>,<g>,<b>,<a> want=<r>,<g>,<b>,<a>` 结尾 | 第一个不符的点 |
| `BENCH`，调用失败 | `BENCH api=<api> scene=<场景> FAILED <调用名> hr=0x<8 位>`，Vulkan 写 `VkResult=<名>`，OpenGL 写 `glGetError=0x<4 位>` | 该场景计失败 |
| `NOTE` | `NOTE api=<api> scene=<场景> timer=cpu reason=<原因>` | 该场景退回 CPU 计时；程序级的退回不带 `scene=` |
| `RESULT summary` | `RESULT summary pass=<p> fail=<f> api=<api> device="<名>"` | 末行 |
| `ERROR` | `ERROR api=<api> …` | 建设备、上下文或资源失败；`vkbench` 另含 `--validate` 缺层或缺 `VK_EXT_debug_utils` |

`vkbench --validate` 另逐条输出 `VALIDATION` 行，结束输出 `VALIDATION errors=<n> warnings=<n> perf=<k>`。

| 退出码 | 含义 |
|---|---|
| 0 | 全部场景通过 |
| 1 | 有场景失败：核对不符、`FAILED`、`--validate` 报 error |
| 2 | 建设备、上下文或资源失败；`vkbench` 另含验证层或 `VK_EXT_debug_utils` 缺失 |
| 6 | 没有合适的适配器或设备；`glbench` 不返回这个码 |
| 64 | 用法错误：不认识的参数、缺值、数值越界、`-s` 一个场景都没选上 |

### 板上运行器

- 预热之前一行 `  stable power: enabled (luid <LUID>, AllowDevelopmentWithoutDevLicense=<值>); node 0 at <f> of <max> MHz after <n> ms`；打不开或打开后 2 s 内没有到最大频率时改为 `  note: stable power: …`，写出 NTSTATUS 与开发者模式的取值。全部组运行完后一行 `  stable power: disabled`。
- 每组之前一行 `=== <组> (<命令>, <次数> run(s))`，之后一行 `  [PASS] <组> - <读数项>=<读数> <单位> spread=<离散度> check=pass, freq=<开始>-><结束> MHz`（组名之后的分隔符是 ASCII 的 ` - `：运行器的步骤脚本按控制台代码页转写输出，破折号在 OEM 代码页上读成 `ΓÇö`，在 936 一类双字节代码页上变成 `??` 并吞掉空格）；组前、组后的频率不都等于最大频率时，`MHz` 之后再写 `, freq not at max (<较低的一次> of <max> MHz)`。失败时为 `  [FAIL] <组> - … (<原因>)`，原因写全部命中的项。
- 程序的输出逐行加 `    | ` 前缀，标准错误加 `    ! ` 前缀。
- 取样失败与其它只出现一次的原因写 `  note: <原因>`；重复出现的原因在末尾的 `=== notes` 段按次数汇总。
- 内核日志段以 `=== kernel log` 开头，通过时一行 `  [PASS] klog - …`，失败时每项一行 `  [FAIL] klog …`。
- 末行 `PERF-BENCH: done groups=<n> pass=<n> fail=<n> workdir=<目录>`。

| 退出码 | 含义 |
|---|---|
| 0 | 全部组通过，内核日志没有新增故障 |
| 1 | 有组失败，或内核日志出现故障；组名写错也返回 1（取自选组库） |
| 2 | 输入有错：组表或选组库读不到、`-ChangedFile` 指定的文件读不到 |

### 比对

- 每个组每个读数项一行：`<组> <读数项> <旧> -> <新> <单位> r=<比值> thr=<阈值> <结论> (<原因>)`。结论取 `slower`、`broken`、`faster`、`same`、`unstable`、`incomparable`、`missing`。
- 末段一行 `COMPARE-PERF: slower=<n> broken=<n> faster=<n> same=<n> unstable=<n> incomparable=<n> missing=<n>`。
- 退出码：0 = 没有 `slower` 与 `broken`；2 = 有；1 = 输入有错，末行 `COMPARE-PERF: FAIL (<原因>)`。

### 打包

- 逐行输出套件目录、版本与 `BENCH_VERSION`、40 位散列，再逐行输出 9 个文件的相对路径。`KIT.txt` 是第 10 个文件，单独写出，不列在路径行中。末行 `PACK-PERF-KIT: OK files=10 kit=<目录>`，退出码 0。
- 拒绝时末行 `PACK-PERF-KIT: FAIL (<原因>)`，退出码 1；原因写出对象与取值。

## 打包与上板步骤

1. 在仓库根编译 ARM64 的测试程序：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64
   ```

   结果：末行 `BUILD-TESTS PASS arch=arm64 programs=<n> warnings=0 machine=…`。

2. 在电脑上打包：

   ```
   pwsh -NoProfile -File tools\perf\pack-perf-kit.ps1 -Out out\perf-kit\<套件目录>
   ```

   结果：末行 `PACK-PERF-KIT: OK files=10 kit=<套件目录>`。套件版本写在 `KIT.txt` 的 `KIT_VERSION` 行，形如 `<yyyyMMdd>-<短散列>`。

3. 按 `KIT.txt` 的 `KIT_VERSION` 把套件目录改名为 `kit-<套件版本>`。开发板上的路径与记录里的版本因此一一对应。

4. 把整个套件目录复制到开发板：

   ```
   scp -r out\perf-kit\kit-<套件版本> <开发板>:C:/rock5t/tests/perf/
   ```

   结果：开发板上的 `C:\rock5t\tests\perf\kit-<套件版本>\` 里是程序、组表、运行器、`lib\test-select.ps1` 与 `lib\kernel-faults.ps1`。整个目录都要复制：运行器从套件目录里找这些文件。

5. 先看计划，不运行程序：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tests\perf\kit-<套件版本>\perf-bench.ps1 -Plan -Changed src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c"
   ```

   结果：一行 `PATH … -> … (Vulkan driver (also under OpenGL and D3D12))`，随后 18 行 `PLAN`（`d3d12.*` 5 组、`vk.*` 8 组、`gl.*` 5 组），退出码 0。改动的路径是 mesa 源码树里的相对路径，`git diff --name-only` 的输出原样可用。也可以把路径存成文本文件，用 `-ChangedFile` 给出。

6. 按组运行。四个 API 各一组时：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tests\perf\kit-<套件版本>\perf-bench.ps1 -Groups d3d11.fill,d3d12.fill,vk.fill,gl.fill"
   ```

   不带选组参数时运行全部 23 组。结果：每组的 `[PASS]` 行有读数与 `check=pass`，末行 `PERF-BENCH: done groups=4 pass=4 fail=0 workdir=<目录>`。

7. 取回工作目录：

   ```
   scp -r <开发板>:C:/rock5t/tests/perf/kit-<套件版本>/runs/<目录> .
   ```

8. 在电脑上与上一包的目录比对：

   ```
   pwsh -NoProfile -File tools\perf\compare-perf.ps1 -New <这一次的工作目录> -Old <上一包的工作目录>
   ```

   结果：每个读数项一行结论，末段一行 `COMPARE-PERF: …`；没有 `slower` 与 `broken` 时退出码 0。

## 判据

每条判据一个开发板切片（`board-checks.psd1`，文档号 `TST-BRD-PERF`）：判据 1～6 依次是
`TST-BRD-PERF:plan`、`:apis`、`:compare`、`:clock`、`:spread`、`:power-kill`。判据 6 的两半只有后一半能进切片：
切片的步骤经 ssh 运行、没有可发信号的交互控制台，前一半（对运行器的 `pwsh` 发 Ctrl+C）仍按本节在开发板上手工做。
每片自带一次 staging 步骤：`pack-perf-kit.ps1` 打出的套件与同一目录的 `compare-perf.ps1` 由步骤的 `Upload` 传到开发板
`C:\rock5t\tests\perf\kit-slice\`，`Make` 一行写的是电脑上的打包命令。

1. 计划：第 5 步的 `-Changed` 路径选出 18 组，`PLAN` 行与组表一致，退出码 0。
2. 四个 API 各运行一组（切片的 `bench` 一步）：第 6 步的四个组各有读数与 `check=pass`，频率与温度格子有值（驱动不报温度时温度格为空），末行 `PERF-BENCH: done groups=4 pass=4 fail=0 …`，内核日志段没有超时恢复与页错误行。任一组 `check=fail` 或 `[FAIL]` 时，取回该组的输出文件与用户态驱动日志，提交问题并附原文。
3. 比对能出结果：同一次开机再运行一次第 6 步，取回两个工作目录，按第 8 步比对（切片里两次运行的 `workdir=` 由 `Capture` 取出，比对照样在开发板上跑，`-Groups` 指套件里的组表）。四组都有结论行，末段 `COMPARE-PERF:` 存在，四组都应为 `same`。不是 `same` 时记下比值与离散度；同一次开机、同一份套件下的 `slower` 说明读数的噪声超过阈值。
4. 固定时钟（切片的 `bench` 一步读运行输出的两行与内核日志的两行，同源，不必取回 `run-info.txt`）：两遍的 `run-info.txt` 都有 `stable power: enabled … node 0 at 594 of 594 MHz` 与 `stable power: disabled`；各组 `freq_start_mhz`、`freq_end_mhz` 都等于最大频率，结果行没有 `freq not at max`；内核日志有 `ddi: SetStablePowerState: enabled` 与 `disabled` 各一行。出现 `note: stable power: not enabled` 时记下 NTSTATUS 与开发者模式的取值，读数仍然比对。
5. 离散度标定：同一次开机连运行三遍，记下各组的离散度，作为离散度上限（组表 `MaxSpread`，缺省 0.15）的标定读数。
6. 中断时关闭稳定功耗状态：运行器打开稳定功耗状态到关闭之间包在 `try`/`finally` 里（`trap` 只接异常，接不到 Ctrl+C 与停止管道）。上板时在第一组运行期间按下面两种方式各中断一次运行器，每次随后读内核日志 `ddi: SetStablePowerState: enabled` 之后的行：
   - 对运行器的 `pwsh` 发 Ctrl+C（或停止它所在的管道）：`finally` 执行，运行输出末尾有 `stable power: disabled`，内核日志有 `disabled` 一行。没有时提交问题，附运行输出与内核日志原文。
   - 强制结束进程（`Stop-Process -Force`、结束计划任务；切片 `TST-BRD-PERF:power-kill` 判的是这一半：后台步骤跑第一组，40 秒后 `join` 的 `Kill` 强制结束整棵进程树，随后读内核日志）：进程被直接终止，脚本里的 `finally` 与 `trap` 都不执行。内核日志里有没有 `disabled` 一行取决于系统在进程退出时是否撤销该进程打开的稳定功耗状态，只记下原文，作为是否需要在运行器之外另做关闭的依据。

## `gl.fill` 偶发 GPU 页错误的取证读数

`glbench -s fill` 偶发 `check=fail at=0,0 got=0,0,0,0 want=63,127,191,255`，同时内核报 GPU 页错误。本节写一次专门复现的读数与判读，现象与处理见[排障](troubleshooting.md)。

运行方式：稳定功耗状态固定 594 MHz，缺省与 `PANVK_DEBUG=sync` 各运行 50 次 `glbench.exe -s fill`，每次记 `BENCH` 行与这一次的内核日志段。一条 ssh 最多运行 240 秒，未完成的次数按进度文件续接。

### 复现率

| 模式 | 开机 | 记录的次数 | 复现次数（页错误） | 其中读回不符 | 其中超时 |
|---|---|---|---|---|---|
| 缺省 | 第 1 次开机 | 18（第 1～18 次） | 1（在第 5～18 次那一段里，该段的逐次输出随重启丢失，不能对到具体一次） | 不明 | 不明 |
| 缺省 | 第 2 次开机 | 32（第 19～50 次） | 5（第 23、35、43、47、50 次） | 5 | 2（第 23、43 次） |
| `sync` | 第 2 次开机 | 44（6 次没有取到） | 12 个次数、15 个页错误 | 10 | 2（第 31、36 次） |

- 缺省模式的第 5～18 次那一段里开发板被计划重启（不是蓝屏），两次开机分开统计。第 19 次记录的页错误时间戳 `6302.571415` 属第 1 次开机，第 19 次本身没有页错误、读回通过。
- `sync` 模式有三段在 240 秒内没有结束，续接时前一段在开发板上的运行没有停下 [推断]：第 16～24 次、第 36 次、第 41～47 次的内核日志段里有两个以上 GL 进程同时建上下文、同时提交。`BENCH` 读数减半（约 1.75 Gpix/s，正常约 3.51）的各次都落在这些段里，`gpu_ms` 约为正常的两倍而 `k` 不变：读数减半的原因是两个基准进程分用 GPU，不是 `sync` 本身。
- 只取单进程的段：缺省第 2 次开机 5/32，`sync` 8/27（第 6、8、9、11、25、26、31、50 次）。`sync` 下复现率约高一倍，但两组次数都少，不足以判定与提交之间的同步有关。

### 每次页错误的读数

四类行每次都有：`E mmu: AS<n> fault status=… addr=…`、`E vm: unhandled page fault in AS<n> (vm <k>) at va …`、`W sched: CS_FATAL group <g> CSG <s> CS 2: exception 0x48 data 0x0 info 0xbfde010`、`W pagefault: DMA_PAGE_FAULTED fence <f> va …`。下表按出现次序列出 21 个页错误的取值（开发板实测）。

| 模式 | 次数 | 内核时间 | AS、vm | status | 异常 | 地址 | 组、CSG | fence | 计算子队列的两条流 |
|---|---|---|---|---|---|---|---|---|---|
| 缺省 | 第 1 次开机 | 6302.571415 | AS6、27 | `006002c0` | `0xc0` | `0x10463000000` | 4127、6 | 16963 | 甲 |
| 缺省 | 23 | 78.789609 | AS7、85 | `006002c0` | `0xc0` | `0x10463000000` | 4117、3 | 6763 | 甲 |
| 缺省 | 35 | 298.402917 | AS2、98 | `006002c0` | `0xc0` | `0x1ce98041780` | 4130、3 | 14028 | 乙 |
| 缺省 | 43 | 337.593462 | AS2、106 | `206002c0` | `0xc0` | `0x10463000000` | 4138、3 | 18679 | 甲 |
| 缺省 | 47 | 476.576359 | AS2、110 | `006002c0` | `0xc0` | `0x10464000000` | 4142、3 | 20999 | 乙 |
| 缺省 | 50 | 490.872926 | AS2、113 | `006002c0` | `0xc0` | `0x10460400000` | 4145、3 | 22728 | 乙 |
| `sync` | 6 | 564.331001 | AS2、119 | `046002c0` | `0xc0` | `0x10460400000` | 4151、3 | 26232 | 乙 |
| `sync` | 8 | 574.460966 | AS2、121 | `006002c0` | `0xc0` | `0x10464000000` | 4153、3 | 27374 | 乙 |
| `sync` | 9 | 579.129721 | AS2、122 | `006002c0` | `0xc0` | `0x10464000000` | 4154、3 | 27929 | 乙 |
| `sync` | 11 | 588.627198 | AS2、124 | `006002c0` | `0xc0` | `0x10464000000` | 4156、3 | 29078 | 乙 |
| `sync` | 16 | 612.492245 | AS2、129 | `206002c0` | `0xc0` | `0x10463000000` | 4161、3 | 31967 | 甲 |
| `sync` | 16 | 817.560243 | AS7、131 | `046002c1` | `0xc1` | `0x5498031200` | 4163、3 | 33244 | 乙 |
| `sync` | 25 | 877.515634 | AS2、149 | `006002c0` | `0xc0` | `0x1ce98041780` | 4181、3 | 45643 | 乙 |
| `sync` | 26 | 882.192370 | AS2、150 | `006002c0` | `0xc0` | `0x1ce98041780` | 4182、3 | 46196 | 乙 |
| `sync` | 31 | 929.178511 | AS2、155 | `006002c0` | `0xc0` | `0x10463000000` | 4187、3 | 49087 | 甲 |
| `sync` | 36 | 1159.370155 | AS2、162 | `246002c0` | `0xc0` | `0x1ce98024b00` | 4194、3 | 53158 | 甲 |
| `sync` | 36 | 1162.842716 | AS7、163 | `046002c0` | `0xc0` | `0x1ce98024b00` | 4195、3 | 53591 | 甲 |
| `sync` | 41 | 1377.558450 | AS2、167 | `206002c0` | `0xc0` | `0x1ce98024b00` | 4199、3 | 56035 | 甲 |
| `sync` | 41 | 1430.565296 | AS2、171 | `246002c0` | `0xc0` | `0x10460400000` | 4203、3 | 58643 | 乙 |
| `sync` | 45 | 1460.961750 | AS2、186 | `006002c0` | `0xc0` | `0x10463000000` | 4218、3 | 67645 | 甲 |
| `sync` | 50 | 1513.237123 | AS2、196 | `246002c0` | `0xc0` | `0x1ce98041780` | 4228、3 | 72684 | 乙 |

"计算子队列的两条流"指出错的那次提交推给 CS 2 的两条流：甲 = `1e4080000+544` 与 `1e4060000+2416`，乙 = `1e4010000+544` 与 `1e3ff0000+2416`。

### 判读

已判定（依据为上表读数与源码）：

- 出错的是 CS 2 的命令流前端自身的读，不是着色器：`CS_FATAL` 异常 `0x48` 是 `CS_BUS_FAULT` [参考: linux/panthor/panthor_device.h:439]；`status` 低字节 `0xc0`、`0xc1` 是第 0、1 级翻译错 [参考: linux/panthor/panthor_device.h:457-458]；access 2 是读（`AS_FAULTSTATUS_ACCESS_TYPE_READ`，第 8～9 位）[参考: linux/panthor/panthor_mmu_regs.h:42-45]，取指另有 `EXECUTE`（access 1）。命令流前端取指是否按读上报，本机参考里查不到 [推断]，按读上报；"跳转到错地址取指"因此不能完全排除。
- CS 2 是 PanVK 的计算子队列：`panvk_queue.h` 的 `enum panvk_subqueue_id` 依次为顶点与 tiler、片元、计算；`panvk_vX_gpu_queue.c` 建组时队列数取 `PANVK_SUBQUEUE_COUNT`，每条流的 `queue_index` 就是子队列号；内核 `group.c` 的 `RkgCsProcessIrqLocked` 报的 CS 号是组内队列号。PanVK 的时间戳查询收尾（`PANVK_QUERY_TS_INFO_SUBQUEUE` 是计算子队列）与 `glReadPixels` 的拷贝都在这条子队列上。
- 地址不固定：六个取值 `0x10463000000`（6 次）、`0x10464000000`（4 次）、`0x10460400000`（3 次）、`0x1ce98041780`（4 次）、`0x1ce98024b00`（3 次）、`0x5498031200`（1 次）。都在进程 GPU 虚拟地址窗口 `[0x100000000, 0x200000000)` 之外，都是 64 字节的整数倍。第 0 级错的五个地址在第 0 级表的第 2、3 项（窗口只用第 0 项），`0x5498031200` 在第 0 项之下第 1 级表的 `0x152` 项（窗口是第 1 级的第 4～7 项）。这与分别报第 0、1 级错相符：GPU 页表里没有这些地址，地址本身不合法。
- 前一次开机的 21 次里，两组流得到的地址集合互不重叠：流甲 9 次，得到 `0x10463000000`（6 次）、`0x1ce98024b00`（3 次）；流乙 12 次，得到 `0x10464000000`（4 次）、`0x1ce98041780`（4 次）、`0x10460400000`（3 次）、`0x5498031200`（1 次）。每个进程的地址布局相同，这些地址在不同进程、两次开机里重复出现。另一次开机的 17 个页错误（"`-r 3` 对照"一节）多数仍落在这些取值上，只有一次例外：流乙得到了 `0x10463000000`。同一位置的流只得到少数几个取值，说明错地址是本进程确定性写下的数据被当成了地址，不是另一个进程留下的旧页内容；两条流的取值集合并不严格分开。
- 出错时 CS 2 的环位置 21 次都在 `0xf80`～`0x1180`：流甲是 seqno 32、33，环 `[f80, 1000)` 与 `[1000, 1080)`；流乙是 seqno 34、35，环 `[1080, 1100)` 与 `[1100, 1180)`。提交计数为 128、153 的两次（并发进程的段）也是这两组 seqno。也就是 CS 2 的环第一次越过偏移 `0x1000`、进入第二个 4 KiB 页之后的前 4 个作业。`fill` 测量期间只有 CS 2 走到 `0x1000`（同一次提交里 CS 0 在 `[800, 900)`、CS 1 相近），出错的也只有 CS 2。没有出错的进程在同样的 seqno 与环位置上正常完成，之后 seqno 36 起（`[1180, …)`）21 次都没有出错。环位置本身不是原因：`-r 3` 下 CS 2 同样走过 `0x1000`，一直推到 seqno 47，没有出错（"`-r 3` 对照"一节）。
- 别的进程的环跨页正常：桌面合成器的组 4103 在 CS 0 上 seqno 到 9440 以上，环位置单调到 `0x127000` 以上，越过 4 KiB 页界（例如 `[126f80, 127000)` 接 `[127000, 127080)`）与 64 KiB 环长都没有页错误。
- 出错的总是 `fill` 正式测量的第 4 或第 5 次提交：单进程时该上下文的第 24 次提交是试测（判断计时查询能否使用），第 25～29 次是 5 次正式测量。出错那次提交的 DMA 缓冲 21 次都是 `1e40a0000`（第 4 次，流甲）或 `1e4030000`（第 5 次，流乙）；上下文的提交计数多为 28、29，有重提交或并发进程时为 30、128、153。没有出错的进程（例如缺省第 36 次）第 28、29 次推的是同一对地址的流。每次测量的命令缓冲都用新建的 64 KiB 分配，提交前约 2 ms 才映射到新的虚拟地址。
- 推给 CS 2 的流地址本身合法（在窗口内、64 字节对齐），页错误在推入后约 0.5 ms 出现。21 次中 17 次出错的组上槽后只绑定一次、没有挂起；4 次在出错前有挂起与恢复：组 4151 挂起 1 次（`563.579083`）、组 4163 挂起 98 次（最后一次 `817.304306`）、组 4203 挂起 1 次（`1429.810651`）、组 4218 挂起 123 次（最后一次挂起 `1460.906523`、恢复 `1460.923070`，出错 `1460.961750`）。这些挂起都在出错那次提交推入之前（推入时刻分别为 `564.330`、`817.559`、`1430.564`、`1460.961`）。
- 出错后整组被杀，读回为 0，得到 `check=fail`。第 41、45 次读回通过而内核日志段里有页错误：这两段有并发的基准进程，页错误可能出在另一个进程 [推断]。缺省第 23、43 次与 `sync` 第 31、36 次的进程没有自行退出，到运行器的超时才结束。
- `CS_FATAL` 的 `info` 21 次都是 `0xbfde010`；这一字段对 `CS_BUS_FAULT` 的含义在本机参考里查不到（panthor 只原样打印 [参考: linux/panthor/panthor_sched.c:1489、1512]）。

另一次开机的缺省与 `-r 3` 对照（"`-r 3` 对照"一节）另外判定了下面几条：

- 错地址不属于任何分配，也从来没有映射过：出错进程的全部映射与提交流都在 `0x1e3000000`～`0x1fffff000` 附近（内核日志的 `pg update`、`pg upd#` 与推入行），异常码 `0xc0` 是第 0 级页表就没有表项。不是"释放之后 GPU 仍在用"。
- 内核一侧没有"释放早于 GPU 完成"的路径：一次提交的 6 个子队列作业记在同一退役项上，`Remaining` 减到 0 才报 `DMA_COMPLETED`（`driver/submit.c` 的 `RkgTrackAlloc`、`RkgTrackJobDone`、`RkgQueueCheckCompletionLocked`）；完成判定读各队列同步对象的 seqno，与 panthor 的 `queue_check_job_completion` 相同 [参考: linux/panthor/panthor_sched.c:3057]。解除映射之后的 TLB 失效经 `driver/vm.c` 的 `RkgAsUnlockRegion`，先清 L2 与 LSC（clean + invalidate）再 `UNLOCK`，与 panthor 的 `panthor_vm_unlock_region` 相同 [参考: linux/panthor/panthor_mmu.c:1831]。
- 环没有回绕：环长 64 KiB（`0x10000`），每个作业 `0x80` 字节（16 条指令，`driver/jobseq.c` 的 `JsPrepare`）；`extract`、`insert` 是单调递增的字节偏移，写环时按 `insert & (环长 − 1)` 取模（`JsRingWrite`），与 panthor 的 `copy_instrs_to_ringbuf` 相同 [参考: linux/panthor/panthor_sched.c:3148]。`extract` 不小于 `0x1000` 只表示 CS 2 走到了第 33 个作业。每个组的三个环在进程内核预留区里依次排列（开发板实测 vm 85：堆上下文 `0x200000`、同步对象 `0x202000`、三个环 `0x203000`、`0x213000`、`0x223000`，各 64 KiB），CS 2 的环在 `0x223000`。
- 出错时命令流前端在执行被调用的用户流：`ring extract 1028` 是 seqno 33 那个作业（`[1000, 1080)`）的第 5 条指令（0 起算，`0x28 / 8`），`1128` 是 seqno 35 那个作业的第 5 条；`JsPrepare` 的第 5 条是 `CALL`，调用 `+2416` 的用户流。错误出在这条用户流（或它再调用、跳转到的块）里。
- `status snapshot cmd_ptr` 不是出错时的位置：17 个 `CS_FATAL` 里 14 个是 `224980`，即 CS 2 环内偏移 `0x1980`，大于本组 CS 2 的 `insert`（`1080` 或 `1180`），是同一 CSG 槽上一个组留下的快照（每个进程的布局相同）；另 2 个是 `2230b0`（环内偏移 `0xb0`，早于出错的作业），1 个是 `0x1e4170518`（不在出错那次提交的两条流里）。这组字段只在组挂起与 CSG `STATUS_UPDATE` 确认时刷新（`driver/group.c` 的 `RkgCsEvtSnapRead` 上方的注释）。
- 与命令之间的同步无关：`PANVK_DEBUG=sync` 下照样复现（"复现率"一节）。

结论：出错的是 PanVK 计算子队列（CS 2）在第 4、5 次正式测量里录的用户命令流，命令流前端从内存取到一个本进程确定性写下、但不是地址的值，并拿它去读。依据：`-r` 是正式测量的次数，缺省 5 次；`run_scene` 先试运行 1 次定绘制次数，再由 `measure_reps` 测 `reps` 次；`submit_once` 每次都是 `glBeginQuery(GL_TIME_ELAPSED)`、若干次绘制、`glEndQuery`、`glFinish`、`glGetQueryObjectui64v`，查询对象全程复用（`mesa/tests/gfxbench/glbench.c`）。`-r 3` 与缺省因此只差第 4、5 次正式测量的那两次提交是否发生，提交节奏、同步方式与每次提交的内容都相同；`-r 3` 50 次没有页错误，缺省 50 次有 12 次。

已排除：内核环的第二页（新建环第一次跨入第二个 4 KiB 页时取到的不是主机写的指令）。`-r 3` 下 CS 2 走过 `0x1000` 以后的环位置都正常完成。

可能的原因（未判定）：

1. [推断] PanVK 时间戳查询的节点链上留下了已回收的节点。`GL_TIME_ELAPSED` 在 Zink 里走时间戳查询；CS 2 也是 PanVK 的时间戳信息子队列（`PANVK_QUERY_TS_INFO_SUBQUEUE`），在命令流里顺着子队列上下文里的单链表 `render.ts_chain`、`render.ts_done_chain` 逐个节点读 `next`、`avail`、`reports`（`src/panfrost/vulkan/csf/panvk_vX_cmd_query.c` 的 `panvk_add_finished_query`、`panvk_cs_defer_timestamp`；`panvk_vX_cmd_draw.c` 的 `handle_deferred_queries`；`panvk_vX_cmd_buffer.c` 的 `finish_queries`；`src/panfrost/genxml/cs_builder.h` 的 `cs_single_link_list_add_tail`）。链头、链尾留在跨提交常驻的子队列上下文里，节点却分配在命令缓冲的描述符池里、随命令缓冲重置而回收；链上若留下一个已回收的节点，下一次遍历会把回收后写进去的数据当作 `next`。这一段与上游 mesa 相同 `[参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:196-238]`，在 Windows 的命令缓冲回收方式下是否成立，要看转储。
2. [推断] 命令流本身或它引用的数据在 GPU 看来与 CPU 写的不同：每次测量的命令缓冲是新建的 64 KiB 分配，提交前约 2 ms 才映射；这类分配的 CPU 映射是写合并（`driver/alloc.c` 的 `RkgDxgkCreateAllocation` 填 `FlagsWddm2.Cached` 的一处）。
3. [推断] 命令流前端跳转到错地址取指（见上面访问类型一条，可能性较小）。

区分这三条的证据是出错那一刻 GPU 看到的用户流内容，以及流里每个 `MOVE48` 立即数指向的内存。内核在 CS 致命错误时转储这两样（`pfdump` 行），在页错误时写出出错地址在进程页表中的现状与最近一次映射变更（`vm: fault va` 行），格式见[页错误处理 › reference.md](../../../kmd/recovery/page-faults/reference.md)。先定出错的流：`CS_FATAL` 行的 `ring extract` 与同一 fence 的推入行对照，落在哪个区间，出错的就是哪条流：

```
sched: CS_FATAL group <g> CSG <s> CS 2: exception 0x48 data 0x0 info 0xbfde010; ring extract <e> insert <i>; status snapshot cmd_ptr <p> blocked_reason <r> status_wait <w> scoreboards <b>
sched: fence <f> -> group <g> CSG <s> CS 2: seqno … ring [<起>, <止>) stream <地址>+<字节数> …
```

再按转储判读：

1. 用户流解码正常，错地址来自某条 `LOAD` 读回的节点 `next` 字段：第 1 条。
2. 用户流本身不是一串合法指令，或与同一位置不出错时的流不同：第 2 条。
3. 错地址出现在跳转或调用的目标寄存器的来源上：第 3 条。

出错时的真实指令位置（`STATUS_UPDATE` 刷新后的 `cmd_ptr`）要在杀组之前发请求、等确认，须改杀组的次序；转储不足以定归属时才做。

### 待改的代码

按上面的下一项证据定归属之后改，改法的依据写在各条：

| 条件 | 模块 | 文件与函数 | 改什么，依据 |
|---|---|---|---|
| 转储解码正常，错地址来自某条 `LOAD` 读回的节点 `next` 字段（第 1 条） | Vulkan 命令执行（PanVK CSF 计算子队列） | `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` 的 `finish_queries`、`panvk_vX_cmd_draw.c` 的 `handle_deferred_queries`、`panvk_vX_cmd_query.c` 的 `panvk_add_finished_query`、`panvk_cs_defer_timestamp` | 查链上留下已回收节点的路径：子队列上下文里的链头、链尾跨提交常驻，节点随命令缓冲重置回收。按转储里读出错地址的那条 `LOAD` 与它读的节点定 |
| 转储里的用户流不是合法指令，或与同一位置不出错时的流不同（第 2 条） | 显存分配与映射（GPU 内核驱动） | `driver/alloc.c` 的 `RkgDxgkCreateAllocation`（CPU 映射属性）；`driver/vm.c` 的映射与 TLB 失效 | 按 GPU 看到的内容与 CPU 写入的内容的差异定；释放次序与 TLB 失效已与 panthor 对照相同（"判读"一节） |
| 转储不足以定归属，需要出错时的指令位置（`cmd_ptr` 是旧快照） | 页错误处理（GPU 内核驱动） | `driver/group.c` 的 `RkgCsProcessIrqLocked`、`RkgGroupKillLocked` | `CS_FATAL` 之后、终止该 CSG 之前发一次 CSG `STATUS_UPDATE`，确认后再读 CS 的状态字段写进 `CS_FATAL` 行。依据：这组字段在 `STATUS_UPDATE` 确认时刷新 [参考: linux/panthor/panthor_sched.c:1271]；panthor 出错时不读这组字段，本条是本驱动为取证另加的一步，要改杀组次序，属中断与杀组路径 |

### `-r 3` 对照

另一次开机，稳定功耗状态固定 594 MHz，缺省与 `-r 3` 各运行 50 次 `glbench.exe -s fill`，每次记 `BENCH` 行与这一次的内核日志段（开发板实测）：

| 模式 | 次数 | 复现（有页错误） | 读回不符 | 超时 | 读数（Gpix/s） |
|---|---|---|---|---|---|
| `-r 3` | 50 | 0 | 0 | 0 | 3.5066～3.5666 |
| 缺省 | 50 | 12（17 个页错误） | 9 | 6 | 正常约 3.51；第 19、25、34、38～45 次降到 1.37～1.85 |

- 两种模式的前提都成立：推入行里 seqno 31 在 `[f00, f80)` 结束。
- `-r 3` 下 50 个组的 CS 2 都推到 seqno 47（`[1700, 1780)`），走过 `0x1000` 以后的环位置全部正常完成，内核日志没有页错误与 `CS_FATAL` 行。环位置因此不是原因。
- 缺省的 17 个 `CS_FATAL` 都是 CS 2、异常 `0x48`、`info 0xbfde010`；`ring extract` 11 个是 `1028`（seqno 33，流甲的 `1e4060000+2416`），6 个是 `1128`（seqno 35，流乙的 `1e3ff0000+2416`），即仍是第 4、5 次正式测量的提交。推给 CS 2 的流地址与前一次开机的流甲、流乙相同。
- 缺省的 17 个错地址：`0x10463000000`（6 次，其中 5 次在流甲、1 次在流乙）、`0x1ce98024b00`（5 次，流甲）、`0x10464000000`（3 次，流乙）、`0x10460400000`（1 次，流乙）、`0xf298038c00`（1 次，流乙）、`0x1ce9803d080`（1 次，流甲）。都在进程窗口之外、64 字节对齐，`status` 低字节都是 `0xc0`、access 2。`0x1ce98024b00` 出现在 vm 213、222、245、263、295 五个进程里。
- 6 次超时都伴随页错误：组被杀之后进程不退出，到运行器的 120 秒超时才结束。另有 3 次有页错误而读回通过（第 19、34、37 次），其中第 19、34 次读数减半。
- 读数减半的第 38～45 次本身没有页错误；可能与前一次超时进程的残留或并发进程有关 [推断]。

## 电脑上的单测

选组库与基准运行器、比对、打包脚本均覆盖离线单测（不连开发板）：

1. 选组库：用 AST 从 `tools/lib/test-select.ps1` 取出九个纯函数，按判定次序逐项核对；内嵌一份 23 组的组表，`-Modules`、`-Changed`、`-Groups` 的每一行结果与期望逐字相同。另核库不写文件、只读 `-ChangedFile` 给出的那一个文件。

2. 运行器、比对与打包：用 AST 取出运行器的十一个纯函数，按 `BENCH`、`NOTE`、`BENCH-INFO` 的实际行格式核对读数、核对失败、`FAILED`、`vkperf` 的两种类型名、提交与派发的每秒次数、多次读数的中位数与离散度、子进程超时、性能数据的换算；预热的“到达最大频率并保持”（开发板实测档位 198、297、594 MHz 的取样序列，取样为空不算到达）与各组的时钟说明；取出比对的五个纯函数，核对判定次序的第 1 至 5 步与阈值例子，以及离散度上限的缺省值与组表 `MaxSpread`（开发板实测 `d3d12.fill` 两遍：缺省判 `unstable`，`MaxSpread` 0.5 判 `same`，r=1.0001、thr=0.9630；`MaxSpread` 0 按输入有错退出 1）；用两个临时工作目录运行一次比对，核对逐行输出、汇总行与退出码 0、2、1；读仓库里真实的组表与选组库重新运行既有单测表，防止两份表走样；按 AST 核对运行器里打开稳定功耗状态的调用位于一个 `try` 块中、该 `try` 的 `finally` 调关闭；取出运行器的 `Find-KlogFaults`，与公共库 `tools\lib\kernel-faults.ps1` 一起核对内核日志段的判法（说明行与 I 级行不算，开发板实测的单引擎复位结论行与页错误行各取第一行）；对 ARM64 产物核对 PE 机器类型 `0xAA64`。

## 验证记录

| 日期 | 驱动包 | 套件版本 | 选的组 | `COMPARE-PERF` 汇总行 | 结论 |
|---|---|---|---|---|---|
| 2026-11-27 | 30.0.1127.1827 | 改动之前的套件 | `d3d11.fill`、`d3d12.fill`、`gl.fill`、`vk.fill` | `COMPARE-PERF: slower=0 broken=0 faster=0 same=0 unstable=3 incomparable=1 missing=0` | 不通过。各组组内离散度 0.20～0.65，两遍读数相差约 0.1%；组前、组后取样都是 198 MHz。原因是每个基准程序从空闲起进程，前一两次正式测量落在最低档（见设计“为什么要固定时钟”）；运行器已改为测量期间打开稳定功耗状态 |
| 2026-11-28 | 30.0.1128.1854 | `20261128-6e74214bf` | `gl.fill` 单独运行，缺省 50 次、`PANVK_DEBUG=sync` 44 次 | 不比对 | 页错误取证，不判通过。缺省第 2 次开机 5/32 次复现，`sync` 单进程段 8/27 次；21 个页错误都是 CS 2 的 `CS_BUS_FAULT`，地址不固定，读数与判读见"`gl.fill` 偶发 GPU 页错误的取证读数" |
| 2026-11-29 | 30.0.1129.255 | 未记录 | `gl.fill` 单独运行，缺省与 `-r 3` 各 50 次 | 不比对 | 页错误取证，不判通过。`-r 3` 0/50 次复现，读数 3.5066～3.5666；缺省 12/50 次复现（17 个页错误，读回不符 9 次，超时 6 次）。排除内核环第二页，出错的是第 4、5 次正式测量里 CS 2 的用户流，见"`-r 3` 对照" |
