---
id: TST-BRD-REG
title: 回归测试脚本
paths:
  - tools/run-stage2-t4b.ps1
  - tools/board/hot-update-check.ps1
  - tools/ci/board-run.ps1
  - tools/ci/lib/board-checks.ps1
  - tools/ci/lib/board-exec.ps1
  - tools/ci/test/fake-board.ps1
---
# 回归测试脚本

一条命令在开发板上运行完成整回归：装包、接口探针、提交链、故障注入、计数对账、Vulkan 轮、OpenCL 轮、显示设备轮与 D3D12 轮。本模块另有各模块常设上板判据的运行器 `board-run.ps1`，见 [reference.md](reference.md)。

- 运行时机：D3D9、D3D11、D3D12、硬件视频的代码和功能都做完并入之后。平时上板只运行这次改动的判据，已经通过的代码不重测；中模块或大模块全部结束时，运行这个模块对应的完整回归。

## 职责

- 按顺序运行 `T4b-0`～`T4b-7`（含 `T4b-W`）与 V、S 两轮，每步记 PASS、FAIL 或 INFO。
- `T4b-6` 的日志窗口另判一项交回判据。有拒绝交回的行判失败；有交回行判通过。两个口都亮时，驱动按设计拒绝交回，行里两个口都报已连接时判通过。系统这次没调交回入口时只记 INFO。判法见[回归的判据 › 热更新的交回判据](testing.md#热更新的交回判据（T4b-6）)。
- 一步失败不停，继续往下运行。装包返回 3010（要求重启）时停。
- 退出码 = 失败步数。没有失败步、但装包要求重启而停了时，结果是 `STOPPED`，退出码 1。
- 汇总写进 `<LogDir>\t4b-<时间>.txt`，每步的原始输出存在旁边的 `-base` 目录。
- Vulkan 与 OpenGL 的注册按适配器软件键判（GPU 内核驱动适配器的键优先），判法见[回归的判据](testing.md#Vulkan%20与%20OpenGL%20注册的判法)。
- 在 Vulkan 轮之后、`T4b-6` 之前运行一轮 OpenCL，判注册值、系统自带的加载器与三个架构的实体。探针在包根的 `opencl\`，由 `tools/build.ps1` 拷进去。步骤号按被测模块的文档号记，同一个号可以记几行。加 `-NoOpenCl` 时整轮跳过并记 INFO。包根没有 `opencl\` 时整轮记 INFO 跳过。判法与板上要得到的原文见[回归的判据 › 回归的 OpenCL 轮的判据](testing.md#回归的%20OpenCL%20轮的判据)。
- 在 `T4b-6` 之后运行一步 `T4b-W`：内核日志的 `loaded` 行与 `start device:` 行报的接口级别要等于 `-ExpectWddm`（缺省 `3.0`，与生成驱动包脚本、工程文件一致；按级别生成驱动包二分时改成同一档）；再运行两条只读的 `kmtprobe wddmcaps` 与 `kmtprobe features`，输出存 `kmtprobe-wddmcaps.txt`、`kmtprobe-features.txt`。判法与字段见[回归的判据 › 接口级别与特性读数（T4b-W）](testing.md#接口级别与特性读数（T4b-W）)。
- 加 `-HwSch` 时，在 `T4b-6` 重启前查三个硬件调度能力位并运行 `kmtsmoke -hwqueue`，再在同一内核日志窗口核对硬件队列与提交计数都大于 0。`CreateHwContext` 只记录、缺失按 0 记，不判失败：本系统在带 `HwQueueSupported` 的上下文上建队列，系统不调它。系统未打开硬件调度时记 INFO 跳过，不判失败。缺省回归不增加这些步骤。判法见[回归的判据 › 硬件调度（T4b-H）](testing.md#硬件调度（T4b-H）)。
- 加 `-Session1` 时，回归在会话 1 运行 `vkswap` 两次，判 Vulkan 的呈现走的是硬件路径（V11），并核对 `MESA_VK_WSI_DEBUG=sw` 仍能退回软件路径（V11b）。判据看 WSI 写在标准错误的选路行，不看 `d3d11=`、`dcomp=`。判法与板上原文见[回归的判据 › Vulkan 硬件呈现的判据（V11、V11b）](testing.md#Vulkan%20硬件呈现的判据（V11、V11b）)。
- 加 `-Session1` 时，回归还在会话 1 运行 `d3d11probe -window 60 2`（V12），判 BitBlt 模型窗口的屏上取点判据通过，且用户态驱动日志的路线名是 `gpu_copy_present_cb`、没有 `gdi_readback`。探针的日志取 `C:\rock5t\tmp\d3d10umd-<pid>.log` 里本次任务写的那份。判法与板上要得到的原文见[回归的判据 › D3D11 窗口交帧的判据（V12）](testing.md#D3D11%20窗口交帧的判据（V12）)。
- 加 `-Session1` 时，回归还运行一次 `d3d11probe -offer`（V13），判应用的显存让出与收回。判据是退出码 0、`offer2_basic` 与 `offer1_basic` 都返回 `S_OK` 且读回一致、用户态日志有让出资源的汇总行。这一步不需要交互桌面，在会话 0 运行。这一步是只读判据。判法与板上要得到的原文见[回归的判据 › D3D11 应用让出与收回的判据（V13）](testing.md#D3D11%20应用让出与收回的判据（V13）)。
- 加 `-Session1` 时，回归还运行一次 `kmtsmoke -FatalPreempt`（V14），判 CS 致命错误遇到 VidSch 的挂起请求时只终止出错的组、竞争组继续运行，没有单引擎复位也没有整卡复位。KMD 窗口里要有一条 `suspend ended … with a pending fatal error on CS` 行。这一步不需要交互桌面，在会话 0 运行。判法与板上要得到的原文见[回归的判据 › 致命错误遇到挂起的判据（V14）](testing.md#致命错误遇到挂起的判据（V14）)。
- 加 `-Session1` 时，回归还运行一次 `kmtsmoke -powercycle 3`（V15）：把 `Parameters\PowerCycleTest` 设成 1、重启 GPU 设备、运行 3 轮温电源循环，核每轮 `TEST powercycle <i> PASS`、KMD 窗口有 3 行 `warm resume OK`、窗口里没有 `E` 行，结束后删掉开关。判法与板上要得到的原文见[回归的判据 › 电源循环的判据（V15）](testing.md#电源循环的判据（V15）)。
- 加 `-Session1` 时，回归还在会话 1 运行一次 `d3d9probe -clear`（V16），判 D3D9 清屏读回：退出码 0、`RESULT` 行 `fail=0`、`TEST clear_red PASS`（`GetRenderTargetData` 读回逐像素全红）。随后同一会话依次运行 `d3d9probe -states`（V17）与 `-query`（V18），两步都判退出码 0 与 `RESULT` 行 `fail=0`，相内读回由探针自己比对。探针进程由计划任务 cmd 行上的环境变量 `RK_UMD_ALLOW=d3d9probe.exe` 放行；进程门现行是缺省放行＋拒绝名单（`UmdPolicy.h` 的 `EvaluateDeny`），探针按缺省放行。判法与板上要得到的原文见[回归的判据 › D3D9 清屏读回的判据（V16）](testing.md#D3D9%20清屏读回的判据（V16）)与[D3D9 状态与查询的判据（V17、V18）](testing.md#D3D9%20状态与查询的判据（V17、V18）)。
- 加 `-Session1` 时，回归还在干净目录（会话 1 的在 `C:\ProgramData` 下，控制台用户可读可执行）运行 `wgltri`，判系统 `opengl32` 的渲染器含 zink（V9）。同一个目录再运行一次 `wgltri -diag`（V9d）只记录 HDC 适配器类型与 `umopengl` 原文。判法与板上原文见[回归的判据 › 系统 opengl32 的判据（V9、V9d）](testing.md#系统%20opengl32%20的判据（V9、V9d）)。
- 加 `-Video` 时，在显示设备轮之后、汇总之前运行一轮硬件视频：以子进程运行包根的 `vid-regress.ps1`（硬件视频的完整回归），超时 1800 秒，汇总表里只记一行，步骤号按被测模块的文档号记为 `VID-TEST-APPS`。`-VideoD3d12`、`-VideoHmft` 给视频轮另加 D3D12 视频各组与硬件编码 MFT 两步，要同时给 `-Video`。不给 `-Video` 时记一行 INFO `video round not requested (-Video not given)`。各步的明细在 `-base` 目录的 `vid-regress\` 里。视频轮放在 `T4b-6` 的日志窗口之外：它的故障一步会写 `E` 行与复位行。判法见[回归的判据 › 视频轮的判据](testing.md#视频轮的判据（VID-TEST-APPS）)；视频回归本身的步骤见[应用验证 › 参考](../../../video/testing/apps/reference.md)。
- 加 `-D3d12` 时，在视频轮之后、汇总之前运行一轮 D3D12：以子进程运行包根的 `d12-regress.ps1`（D3D12 的回归），缺省 `-All` 全选，给 `-D3d12Modules` 时改给 `-Modules <号,…>`，给 `-D3d12Suite` 时另给 `-Suite <目录>`；超时 3600 秒，汇总表里只记一行，步骤号按被测模块的文档号记为 `D12-TEST-REG`。不给 `-D3d12` 时记一行 INFO `d3d12 round not requested (-D3d12 not given)`。各组的明细与测试集的 `results.csv` 在 `-base` 目录的 `d12-regress\` 里。D3D12 轮放在 `T4b-6` 的日志窗口之外，也与视频轮分开：`hang` 组的整卡复位会让屏幕短暂黑屏。判法见[回归的判据 › D3D12 轮的判据（D12-TEST-REG）](testing.md#D3D12%20轮的判据（D12-TEST-REG）)；D3D12 回归本身的步骤见[回归步骤](../../../d3d12/testing/regression/README.md)。

- 运行模块的常设上板判据：`tools/ci/board-run.ps1` 读各模块文档目录下的 `board-checks.psd1`，按计划、切片、模块号或改动的路径选切片，在开发板上运行步骤与动作、取回证据并判定，写 `summary.json`；也能对已有的证据离线重判。规则见 [reference.md](reference.md)，单独运行命令见[开发板测试 › 单独运行判据](../README.md#单独运行判据)。

## 边界

- 不改驱动与安装脚本：装包、设备操作都经 `install-resident.ps1`、`install-gpu.ps1`、`pnputil` 与 `gpudiag.ps1`。
- 不切显示路径：回归只在长期 GPU 显示上运行，装包走 `install-resident.ps1 -Display gpu`。旧显示路径已退役。
- 不调外部状态脚本：回归前后的显示状态由脚本自己读注册表与设备状态，不改开发板。
- 判驱动日志的细化规则在[内核日志](../../../kmd/diagnostics/kernel-log/README.md)。
- 判据运行器只执行判据文件声明的步骤与动作，判定只按文件里的判据；判据的内容与门槛由各模块写在自己的 `board-checks.psd1` 里。
- 驱动打包与装包不归本模块：分别是 `tools/build.ps1` 与包根的 `install-resident.ps1`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/run-stage2-t4b.ps1` | 全部步骤、判据与汇总 |
| `tools/board/hot-update-check.ps1` | 一次热更新之后的核对（设备、日志窗口、dwm 的用户态驱动目录）；本回归不运行它 |
| `tools/ci/board-run.ps1` | 常设上板判据的运行器：选切片、列计划、在开发板上运行、回放证据、写 `summary.json` |
| `tools/ci/lib/board-checks.ps1` | 判定库：读入与核对判据文件（第 1、2 版）、所需条件、各种判据、分组、切片的判定；文件头写判据文件的全部键 |
| `tools/ci/lib/board-exec.ps1` | 执行层：ssh 后端、前置探测、步骤与动作、开关的设置与还原 |
| `tools/ci/test/fake-board.ps1`、`tools/ci/test/fixture/` | 离线验证用的假开发板与开发板实测的夹具 |

## 按模块与改动选组

运行器按组表选要运行的项目，判定逻辑在公共库 `tools/lib/test-select.ps1`。库只计算计划：不运行任何程序，不写文件；只有 `Read-ChangedFile` 读调用方给出的那一个文本文件。

- 调用方式：运行器读入组表，调用 `Get-SelectPlan`，用 `Format-SelectPlan` 输出计划，按计划里选上的组运行。
- 组表是 `Import-PowerShellDataFile` 读进来的哈希表，库只认四个键：
  - `Groups`：每组的 `Name`、`Modules`（压到的中模块号）、`Needs`（要的开关名）、`Threshold`（比对时允许的比值差）。
  - `ModulesAll`：这些大模块号的改动落在公共层，选中全部组。
  - `PathRules`：`Match`（路径正则）、`Select`（`all`、`none` 或组名通配的列表）、`Reason`。
  - `PathDefault`：一条规则都不命中时的组与理由。
- 组表的其余键由运行器自己使用，库不读。
- 判定次序，从上到下第一条命中即定：
  1. 给了 `-Groups`：只选这些组，理由 `requested`；有不认识的组名时退出码 1，只输出 `RESULT: FAIL (unknown group: <名,…>)`。
  2. 给了 `-All`，或 `-Modules`、`-Changed`、`-ChangedFile` 都没给：全选，理由 `all`。
  3. 每个改动的路径按 `PathRules` 从上到下第一条命中；都不命中时用 `PathDefault`。路径先换成 `/` 并去掉前导 `./`。
  4. 每个文档号：第一段在 `ModulesAll` 里时全选，理由 `shared layer`；只有一段时选模块号第一段与之相同的组，理由 `module prefix <段>-`；其余取前两段成中模块号，选模块集合含它的组，理由 `module <中模块号>`。
  5. 第 3、4 步的结果取并集，同一个组的理由去重后以 `; ` 接起来。
  6. 组的 `Needs` 不为空而没有给出对应开关时不选。
  7. 一个组都没选上时不运行任何程序，末行 `RESULT: PASS (nothing selected)`，退出码 0。
- 输出行：
  - `PATH <路径> -> <组名,…|ALL|none> (<理由>)`：每个改动的路径一行，按给出的次序。
  - `PLAN <组> (<理由>)`：选上的组，按组名排序。
  - `SKIP <组> (skipped: needs <名>)`：要开关而没有给的组。
  - `RESULT: PASS (nothing selected)`：一个组都没选上。
- 组表里指向不存在的组名的通配按错误处理：库抛出异常并写出那个通配，不静默地少测。
- 现在调用它的运行器是 `tools/board/perf-bench.ps1`。组表是 `tools/board/perf-bench-groups.psd1`（23 组），选组参数是 `-Modules`、`-Changed`、`-ChangedFile`、`-Groups`、`-All`，另加只打印计划的 `-Plan`。组的含义与路径规则见[图形性能基准](../perf/design.md#选组)。

## 依赖

- 开发板：管理员 pwsh 7、驱动包目录（`tools/build.ps1` 的输出）、设备 `ACPI\RKCP3005\0` 在。
- 显示状态：开发板要已在长期 GPU 显示上。开头那一行不是 `display path: gpu` 时，回归在前置检查就停，并写出要先装包再重启。
- 显示状态的材料由脚本直接读：`Parameters\GpuDisplay`、`DisableAutoAcpiPostDeivce`、GPU 显示设备与 HDMI 显示设备的状态。
- 判据运行器在开发板上的一侧是 `tools/board/board-agent.ps1`，运行器每次运行开始时把它传到板上，经 ssh 调用它的各个动作；动作见[开发板辅助脚本 › 参考](../../helpers/board-scripts/reference.md#板上代理%20board-agent.ps1)。运行器的整板重启经 `tools/board/reboot-wait.sh`，截图经 Linkr 的 `linkr.py`。

## 显示路径

长期 GPU 显示是唯一支持的形态：GPU 内核驱动接管第一个口，`Parameters\GpuDisplay` 非 0。回归开头判一次，输出一行 `display path: ...`，不占步骤号。

| 情形 | 判据 |
|---|---|
| 长期 GPU 显示 | 本次开机的 `SystemStartOptions` 按词含 `RKGPUDISPLAY`，或 `Parameters\GpuDisplay` 非 0 |
| 其他 | 上面两条都不成立；回归停在前置检查 |

- 判定写在 `Get-DisplayPath`，输入是 `SystemStartOptions` 原文与 `GpuDisplay` 的值。词匹配规则与驱动相同。
- 旧显示路径（HDMI 显示驱动出图）已退役，回归不切回，也不判。
- 每一步判什么，见[回归的判据](testing.md)。

## 运行方法

1. 在包目录里用管理员 pwsh 7 运行：

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident
   ```

2. 看末尾的汇总表与 `RESULT:` 行。结果：`RESULT: PASS (0 failed step(s))`。

要同时运行硬件视频一轮时，在第 1 步的命令末尾加 `-Video`（可再加 `-VideoD3d12`、`-VideoHmft`）：

```
pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident -Video
```

> 回归真正装包：`T4b-1` 运行 `install-resident.ps1 -Display gpu`，即原地升级。GPU 驱动更新后由安装脚本重启设备。HDMI 显示设备应保持停用；虚拟显示器可以启用而未报屏，由前后两次状态核对判断（`Read-DisplayStateSnapshot`、`Get-NewPathStateVerdict`）。
>
> `T4b-R1` 与 `T4b-R9` 按长期 GPU 显示判：`GpuDisplay` 非 0、`DisableAutoAcpiPostDeivce` = 0、GPU 显示设备 OK/Display、HDMI 显示设备不存在或已停用。虚拟显示器不存在、全停用或启用而未报屏都通过；报屏或状态未知则失败。报屏只认当前在场且 ContainerId 属于 RK3588IDD 的 PnP Monitor，不用旧日志或活动路径数代替。`T4b-R9` 另核 GPU 设备版本等于包。核对过程不动设备与 dwm；字段与失败原因列在[显示状态判据](testing.md#新表与旧表上的判据)（`Read-IddDisplayState`、`Get-IddDisplayVerdict`）。
>
> `T4b-S2` 判 HDMI 显示设备：新 ACPI 表没有这个设备时通过；旧表（从旧显示路径升级的开发板）有它时必须已停用（问题码 22，或 32 且它的服务 `Start` = 4）才通过；存在且启用判失败。设备不存在不报错。
>
> `T4b-S8` 直接读注册表与设备状态，比 `GpuDisplay`、`DisableAutoAcpiPostDeivce`、GPU 显示设备状态、HDMI 显示设备在不在四项，前后必须相同。
>
> 适配器源数只记 INFO：开发板上所有适配器都报源数 0，它判不出路径对不对。
>
> 装包返回 3010 时回归停下，结果是 `RESULT: STOPPED (…)`，退出码 1。重启后用同一个包再运行一次。

单独运行模块常设判据时，在电脑上直接运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>[:<切片名>]`，详见[开发板测试 › 单独运行判据](../README.md#单独运行判据)与 [reference.md](reference.md)。

## 本目录的文件

- `README.md`：本文件。
- `reference.md`：判据文件的版本与切片、动作、`probe-result`，以及 `board-run.ps1` 的用法、分组、切片判定与 `summary.json`。
- `testing.md`：新表与旧表的判据、电脑上的单测覆盖、上板判据与验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| 回归 | `run-stage2-t4b.ps1` 的一次完整运行 |
| 长期 GPU 显示 | 唯一支持的形态：`GpuDisplay` = 1、`DisableAutoAcpiPostDeivce` = 0、两个显示设备停用或不存在 |
| 新表 | 装在板上的新 ACPI 表：没有旧显示节点 `DSP0`，HDMI 显示设备 `ACPI\RKCP3006\1` 不存在 |
| 旧表 | 旧显示路径用的 ACPI 表，从旧显示路径升级的开发板上可能仍是它：`DSP0` 在，HDMI 显示设备存在但停用 |
| 原地升级 | 装包后由 `install-resident.ps1` 重启正在出画面的 GPU 设备，两个显示设备装完仍停用 |
| 步骤 | 汇总表的一行，例如 `T4b-2a`、`T4b-S2` |
| 判据文件 | 模块文档目录下的 `board-checks.psd1`：该模块在开发板上要运行的步骤与判据 |
| 切片 | 判据文件里可以单独选取的一组步骤与判据，切片号写 `<文档号>:<切片名>`；第 1 版的判据文件整份是名为 `all` 的一个切片 |
| 上板汇总 | `board-run.ps1 -Run` 写的 `summary.json`：每个切片的判定与证据位置 |
