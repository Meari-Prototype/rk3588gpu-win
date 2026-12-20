---
id: D9-TEST-APPS
title: 回归与实际程序
paths:
  - tools/run-stage2-t4b.ps1
  - tools/board/d9-apps.ps1
  - tools/build.ps1
---
# 回归与实际程序

D3D9 用户态驱动的开发板回归步骤与实际程序的验证。回归框架、会话机制与其他步骤见[回归测试脚本](../../../testing/board/regression/README.md)（`TST-BRD-REG`），本模块只写其中 D3D9 特有的三步与判据；实际程序的程序清单、安装、运行方式、画面说明与判据见[实际程序的测试](testing.md)。

## 职责

- 负责：回归中对 D3D9 的三步（会话 1 运行 `d3d9probe -clear`、`-states`、`-query`，判定函数与判据）；实际程序的上板脚本与判据（脚本 `tools/board/d9-apps.ps1` 的安装、运行、列表三阶段，判定纯函数，程序清单与画面说明）。
- 不负责：探针的子命令与读回判据，归[d3d9probe](../d3d9probe/README.md)（`D9-TEST-PROBE`）；回归脚本其余步骤与会话机制，归[回归测试脚本](../../../testing/board/regression/README.md)（`TST-BRD-REG`）。

## 回归的三步：D3D9 清屏、状态与查询

`tools/run-stage2-t4b.ps1` 加 `-Session1` 时，回归在会话 1 依次经三个一次性计划任务运行三步，输出分别存 `d3d9probe-clear-V16-s1.txt`、`d3d9probe-states-V17-s1.txt`、`d3d9probe-query-V18-s1.txt`。三步都要交互桌面：探针建 256×256 可见窗口，清屏或逐相读回后隐藏退出。

| 步骤 | 命令 | 判据 |
|---|---|---|
| V16 | `d3d9probe -clear` | 退出码 0；末行 `RESULT` 行 `fail=0`（含 `clear_window`、`clear_present`）；`TEST clear_red PASS`（读回逐像素全红） |
| V17 | `d3d9probe -states` | 退出码 0；末行 `RESULT` 行 `fail=0` |
| V18 | `d3d9probe -query` | 退出码 0；末行 `RESULT` 行 `fail=0` |

- V16 的判定链是 Clear→Present→`GetRenderTargetData`：可见 256×256 红色窗口清成全红、交帧一次，再把帧拷到系统内存表面逐像素比对。失败时探针在 `clear_red:` 行输出首个坏像素的坐标与取值，判定函数把原文摘进 note。
- V17 的十七相与 V18 的六项查询由探针自己判：每相 `TEST st_readN`、每项 `TEST q_*` 的读回比对都在探针内完成。回归只判退出码与末行 `RESULT fail=0`，不重复逐相解析。`-states` 在 D24S8 无法创建时某相打 SKIP，`pass=` 计数会少，判据不看 `pass=`。
- `RESULT` 行的 `mode=` 只记录不判。
- 判定写成纯函数：V16 用 `Get-D3d9ClearVerdict`，V17 / V18 共用 `Get-D3d9FailZeroVerdict`。不通过时 note 写 `missing: …` 与 `got: …`，原文摘自 `RESULT` 行、第一个 FAIL 的 `TEST` 行与 `clear_red:` 读回行。
- 命令是 `<Package>\d3d9probe.exe -clear`、`-states`、`-query`（也认 `<GpuRoot>\tools\d3d9probe.exe`）。驱动包带三架构的探针：ARM64 版在包根，x64 / x86 版在 `probe-x64\` / `probe-x86\`。包里与 `<GpuRoot>\tools\` 都没有 `d3d9probe.exe`，或变体不是 Display 类适配器（D3D9 的 HAL 设备要 Display 类适配器）时，三步都记 INFO 跳过，不拦其余步骤。
- 探针进程由计划任务 cmd 行上的 `set RK_UMD_ALLOW=d3d9probe.exe` 放行。进程门现行是缺省放行＋拒绝名单（`UmdPolicy.h` 的 `EvaluateDeny`），旧允许名单里的放行条目不再起作用，探针按缺省放行通过；脚本保留这一设置，使同一命令行在旧驱动包上仍能放行。
- `-states` 十七相各保持约 1.1 秒，加建对象与读回约 20 秒，留在计划任务的 90 秒上限内；`-query` 约 2 秒，`-clear` 约 2 秒。
- 旧驱动包（D3D9 用户态驱动不导出 `OpenAdapter`）上这三步判失败：`Direct3DCreate9Ex` 给不出对象，`TEST runtime FAIL`、后面的项打 SKIP、`RESULT` 行 `fail=1`。这是判据的设计行为，与回归其他渲染步骤在旧包上判失败同一口径。
- 开发板上 V17 是 `RESULT pass=40 fail=0`，V18 是 `RESULT pass=10 fail=0`；电脑上 `-warp -states` 是 `RESULT pass=42 fail=0`，`-warp -query` 是 `RESULT pass=11 fail=0`（频率查询在 WARP 下 SKIP）。

## WPF 渲染层级

WPF 程序按渲染层级（`RenderCapability.Tier`）选渲染路，层级 0 是软件渲染。`d3d9probe -wpftier` 经 Windows PowerShell 读层级值，输出 `tier_raw` 与 `tier`，判据只看 PowerShell 退出码与能否解析出层级，层级值本身是记录项。开发板实测：装驱动前层级为 0；装了提供 `OpenAdapter` 的驱动后变 2，说明 WPF 进程使用硬件 D3D9。两次记录见[d3d9probe](../d3d9probe/README.md)的验证记录。WPF 实际程序（ILSpy）的判据不用这个读法，见[实际程序的测试](testing.md)。

## 实际程序

实际程序（DirectX SDK 的 DXUT 示例、Unigine 两个基准、TrackMania Nations Forever、ILSpy）由 `tools/board/d9-apps.ps1` 上板：`prepare` 安装或解包、`run` 在会话 1 经一次性计划任务运行一个程序并收集证据、`adapter` 查询本会话 D3D9 的适配器（`run` 用它先在会话 1 里选好 DXUT 示例的 `-adapter` 序号）、`list` 列程序。每个程序用哪些命令行参数、查到的依据与查不清的处理，见[实际程序的测试](testing.md)。

判据的判定是纯函数：适配器打开行（用户态驱动日志 `OpenAdapter: ACCEPT`）、建设备行（`panfrost screen ok`）、运行到自动退出或时限、呈现次数达到程序清单的下限（until-kill 程序）、无崩溃事件、内核日志无超时恢复与页错误。运行到时限包含两种结束方式：到时限被结束，与进程 CPU 时间连续 30 秒不前进被结束（结论行写 `stalled`，与到时限的结束分开；看门狗只对 DXUT 示例运行，判为挂住后先写该进程的完整用户态转储再结束进程；until-kill 程序不判 stalled，挂住仍靠时限暴露）。被 `run` 拦截的程序（Unigine 两个基准与 TrackMania）不带 `-Reserved` 时拒绝运行。收集的证据是退出码、结束方式（含挂住时写出的转储）、被测进程的启动与退出时刻、适配器序号的查询输出、用户态驱动日志本进程段落、应用程序事件日志 1000/1001（1001 带 WER 的事件名与 P1～P4）、内核日志错误行与程序自己写的引擎日志；取证时另可加 `-DumpAtSec` 在运行中写一次完整用户态转储、加 `-WinListAtSec` 到点列出会话 1 的可见顶层窗口，用法见[实际程序的测试](testing.md)的"脚本"一节。

## 测试

回归的判定纯函数与实际程序的判定纯函数（`Get-D3d9ClearVerdict`、`Get-D3d9FailZeroVerdict` 与 `Get-D3d9AppVerdict` 等）按开发板与电脑 `-warp` 的原文日志格式离线覆盖通过、崩溃、超时、挂住、没打开本项目适配器、建设备失败六种形态，以及预约拦截、呈现下限、内核日志轮转拼接、定时转储、窗口采样与事件行字段。

回归本身在开发板上按 `-Session1` 运行：V16、V17、V18 都已上板通过（V16 三架构建成 HAL 设备、`clear_red` 读回全红）。旧驱动包（不导出 `OpenAdapter`）上三步判失败，是判据的设计行为。实际程序在开发板上的运行结果记入[实际程序的测试](testing.md)的验证记录表。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/run-stage2-t4b.ps1` | V16～V18 三步：`Get-D3d9ClearVerdict` 与 `Get-D3d9FailZeroVerdict` 两个判定纯函数、`-D3d9probe` 参数、会话 1 计划任务里的探针命令与非 Display 变体的跳过 |
| `tools/board/d9-apps.ps1` | 实际程序的上板脚本：prepare / run / adapter / list 四个命令、程序清单数据、判定纯函数（`Get-D3d9AppVerdict` 等） |
| `tools/build.ps1` | 三架构 `d3d9probe.exe` 进包（ARM64 包根、x64 / x86 的 `probe-x64\` / `probe-x86\`）与 PE 机器类型核对 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D9-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：实际程序的程序清单、安装、运行方式、画面说明、判据与验证记录。
