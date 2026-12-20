---
id: TST-HLP
title: 诊断与开发板辅助
paths: []
---
# 诊断与开发板辅助

本模块的脚本不判功能对错。它们把开发板调到能测的状态、在开发板上运行探针，并把状态、截图与日志取回电脑；另有常设判据运行器的板上代理（见[开发板辅助脚本](board-scripts/README.md)）。本文件写两个小模块在一次排查里怎么衔接，以及共用的规则。

## 一次排查的证据链

1. 复现前读一次状态。`gpudiag.ps1 state` 打印通道、驱动版本、HwState、开关位、池与页表、三路中断与日志字节数。

2. 把要测的程序放进目标会话。会话 0 用 `x8-run.ps1`，桌面程序用 `x8-run1.ps1`。后者同时收回 UMD 日志与内核日志段。

3. 看画面与显示状态。模式用 `display-mode.ps1 -Query`，拓扑用 `display-topo.ps1 -Mode query`；画面用 Linkr 截图，`linkr-pix.py` 统计像素。

4. 取回证据。`fetch-logs.ps1` 取驱动日志与系统状态；`C:\rock5t\tmp\` 下的探针输出与截图用 scp 拷回。

5. 判读。日志与计数的含义在[诊断与日志](../../kmd/diagnostics/README.md)。本模块只取数，不下功能结论。

## 与回归和专项测试的关系

- 回归开头与结尾各取一次显示状态（直接读注册表与设备状态），比 `GpuDisplay`、`DisableAutoAcpiPostDeivce`、GPU 显示设备状态、HDMI 显示设备在不在四项，确认测试没有改掉显示状态。
- 回归用 `gpudiag.ps1 engine fault` 注入引擎故障，再用 `engine info` 核对整卡复位次数。
- 压力与注入的输出在 `C:\rock5t\tmp\`；回归的汇总在 `C:\rock5t\gpu\logs\t4b-<时间>.txt`，各步原始输出在同目录的 `t4b-<时间>-base\` 下，`fetch-logs.ps1` 随 `gpu-logs\` 一起取回。
- 各模块的常设上板判据由[回归测试脚本](../board/regression/reference.md)的判据运行器 `board-run.ps1 -Run` 运行。它在开发板上的一侧是本模块的 `board-agent.ps1`；驱动包的安装是包根的 `install-resident.ps1`。

## 会话 0 与会话 1

| 会话 | 怎么进 | 本模块里谁在这里运行 |
|---|---|---|
| 会话 0 | ssh 登录 | `gpudiag.ps1`、`fetch-logs.ps1` 的板上部分、`x8-run.ps1`、`board-agent.ps1` |
| 会话 1 | 控制台用户登录的桌面 | `x8-run1.ps1`；`display-mode.ps1` 与 `display-topo.ps1`；`board-agent.ps1 task-start` 以一次性计划任务转过来的步骤脚本 |

- ssh 落在会话 0。模式和光标只作用于调用进程的窗口站，因此在会话 0 改模式看不见。
- 在开发板上从会话 0 运行时，显示模式与拓扑脚本用一次性交互计划任务在会话 1 再运行一次，输出原样打印。
- 控制台没人登录时会话 1 不可用，脚本以退出码 2 结束。
- 图形测试程序多数在会话 0 运行；`-window`、`-dcomp` 与合成交换链要会话 1。

## 证据放哪

| 证据 | 位置 | 谁产生 |
|---|---|---|
| 驱动日志、System 事件、Minidump、设备状态 | 电脑上的 `logs\board\<时间戳>\` | `fetch-logs.ps1` |
| `gpudiag state` 的输出 | 同上，文件名 `gpudiag-state.txt` | `fetch-logs.ps1` |
| 探针输出、D3D 用户态驱动日志、拓扑输出 | 开发板的 `C:\rock5t\tmp\` 与 `C:\rock5t\tmp\x8\out\` | `x8-run*.ps1`、`display-topo.ps1` |
| 常设判据的证据：事实表、每个步骤的输出与内核日志段、`summary.txt`、`summary.json` | 电脑上仓库根目录的 `logs\board\<时刻>-board-run\` | `board-run.ps1 -Run`（板上工作目录 `C:\rock5t\tmp\board-run\`） |

- `fetch-logs.ps1` 只收 `C:\rock5t\gpu\logs\` 与系统状态，不收 `C:\rock5t\tmp\`，也不收 D3D 用户态驱动与虚拟显示器驱动的日志。
- `board-run.ps1` 在运行中自己取回证据，不需要再运行 `fetch-logs.ps1`。
- 每次上板取回的日志都放在电脑上的同一个证据根目录下，按时间戳分子目录。

## 共同规则

- 脚本复制到开发板的 `C:\rock5t\tmp\` 运行，`x8-run1.ps1` 在 `C:\rock5t\tmp\x8\`，`board-agent.ps1` 在 `C:\rock5t\tmp\board-run\`。
- 同一时间只有一方操作开发板。
- 开发板上的脚本要管理员 pwsh 7，ssh 登录的会话已是管理员。
- 脚本只改测试用的设备、开关、计划任务与临时文件，不改驱动源码。
- 显示路径开关 `GpuDisplay` 由 `install-resident.ps1` 写（长期 GPU 显示写 1）；旧显示路径已退役。`gpudiag.ps1` 不改驱动的持久设置，也不装驱动。

## 下级模块

<!-- docs-tree:begin -->
- [诊断工具](diag-tools/README.md)（`TST-HLP-DIAG`）：读取 GPU 状态和日志，把开发板日志取回电脑；`gpudiag link` 读每个口的链路状态与三个目标的显示诊断段。
- [开发板辅助脚本](board-scripts/README.md)（`TST-HLP-SCRPT`）：会话 1 运行器、开关设置、Linkr 截图判读、会话 1 的显示模式与旋转脚本等；会话 1 的截屏、模式列举、按设备名画纯色在做。
<!-- docs-tree:end -->
