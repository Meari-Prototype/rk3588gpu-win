---
id: TST-HLP-DIAG
title: 诊断工具
paths:
  - tools/gpudiag.ps1
  - tools/regpeek.ps1
  - tools/build-regpeek.ps1
  - tools/install-regpeek.ps1
  - tools/uninstall-regpeek.ps1
  - tools/fetch-logs.ps1
---
# 诊断工具

本模块是开发板与电脑两端的诊断脚本。`gpudiag.ps1` 在开发板上读 GPU 内核驱动的状态、计数与日志，`fetch-logs.ps1` 在电脑上把开发板日志取回。`regpeek.ps1` 在开发板上经一个独立的只读驱动读物理地址上的 32 位寄存器，GPU 驱动停用时仍可用。

## 职责

- `gpudiag.ps1` 经 Escape（WDDM 驱动）或 IOCTL（KMDF 驱动包）读驱动的状态、计数、寄存器、内存与日志。
- `gpudiag.ps1` 启停渲染引擎、复位引擎、注入引擎故障，并做 Escape 回环与结构自测。
- `gpudiag.ps1` 把命令行、每个请求与返回、驱动日志的新增部分写进当天日志。
- `regpeek.ps1` 经只读的根设备驱动 `rk3588regpeek.sys` 读 CRU、PMU1、两个 HDMI 控制器、两个 I2S 控制器与 USB-DP PHY0 的 PMA 窗口里的寄存器；读 HDMI 控制器之前先拒绝已知读了会挂住总线、复位整机或触发软复位的偏移，再核对电源、时钟与复位七项，读 `0xB0` 以上的偏移另要控制器内部的时钟开着；读 I2S 控制器之前核对 `PD_VO1`、VO1 的时钟门与本控制器的 HCLK 门和复位；读 USB-DP PHY0 的 PMA 之前核对 PHY0 的两个时钟门与两个 APB 复位。
- `fetch-logs.ps1` 经 ssh 与 scp 取回开发板日志与系统状态，核对 SHA256SUMS 后放到 `logs\board\<时间戳>\`。

诊断数据本身的含义在 [GPU 内核驱动 › 诊断与日志](../../../kmd/diagnostics/README.md)。本模块只写工具的用法、输出与放置位置。

## 边界

- `gpudiag.ps1` 只解码驱动回的字段，并与脚本里写死的期望值核对。功能是否正确由对应测试判：Vulkan 与 OpenGL 看图形测试程序，显示看 Linkr 截图与内核日志。
- `gpudiag.ps1` 不改驱动的持久设置，也不安装驱动。装包、恢复与开关用 `install-*.ps1`、`resident-recover.ps1`。
- `regpeek.ps1` 只能读：驱动没有写入口，设备只许 SYSTEM 与 Administrators 打开；窗口外的地址、HDMI 控制器里不读的偏移与判定不满足的 HDMI、I2S 控制器一律拒绝，拒绝行写出原因与判定用到的寄存器值。
- `regpeek.ps1` 与 GPU 驱动无关：GPU 设备停用或驱动未加载时仍然可以读 CRU 与 PMU1。它不改系统设置，也不安装驱动；装包用 `install-regpeek.ps1`。
- `fetch-logs.ps1` 只读开发板：快照脚本按共享读方式复制驱动正开着的文件，不改系统。
- `fetch-logs.ps1` 不收集 D3D 用户态驱动日志和虚拟显示器驱动日志。前者的位置是 `C:\rock5t\tmp\`，后者是 `C:\rock5t\idd\logs\`。

## 代码位置

| 脚本 | 运行位置 | 做什么 |
|---|---|---|
| `tools/gpudiag.ps1` | 开发板 | 读状态、计数、寄存器与日志；控制渲染引擎；回环与结构自测 |
| `tools/regpeek.ps1` | 开发板 | 读 CRU、PMU1、两个 HDMI 控制器与两个 I2S 控制器窗口里的 32 位寄存器；拒绝时写出原因 |
| `tools/build-regpeek.ps1` | 电脑 | 编 `regpeek/rk3588regpeek.sys`、签名并生成工具包 |
| `tools/install-regpeek.ps1` | 开发板 | 建根设备 `Root\RK3588REGPEEK` 并绑定驱动 |
| `tools/uninstall-regpeek.ps1` | 开发板 | 删设备与驱动包 |
| `tools/fetch-logs.ps1` | 电脑 | 取回开发板日志与系统状态，核对哈希 |

各脚本的用法见[参考](reference.md)。

## 依赖与被依赖

- 依赖：开发板上的 PowerShell 7 与管理员的 SSH 会话。
- 依赖：管理级码要求提升的管理员。渲染级码要求 D3DKMT 设备，脚本按码表属性自己建。
- 依赖：`gpudiag.ps1` 要有正在运行的驱动。设备不在时 `help`、`selftest`、`log -Saved`、`log -Kernel` 可用，其余命令需要驱动设备。
- 依赖：`regpeek.ps1` 要有已安装的 `rk3588regpeek` 设备（`Root\RK3588REGPEEK`，管理员打开），不需要 GPU 驱动。诊断用的切换、读出与排障写法见[参考](reference.md)的“只读寄存器读取”。
- 被依赖：安装脚本切换驱动前用 `gpudiag state`、`power off` 核对旧驱动。
- 被依赖：回归测试用 `gpudiag engine fault` 注入引擎故障，再用 `gpudiag engine info` 核对复位计数。
- 被依赖：[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/reference.md) 的“哪个工具用哪个码”表用 `gpudiag` 的命令举例。

## 测试

电脑上可直接运行下列不依赖开发板的核对命令：

| 测什么 | 命令 | 判据 |
|---|---|---|
| 结构布局、常量与 IOCTL 码与 `driver/rk3588gpu_ioctl.h` 一致（写成别名的结构与常量跟到 `driver/rk3588gpu_wddm.h` 的定义对照）；虚拟显示器驱动 `idd/idd_vmon_policy.h` 手抄的 0xE03 常量（码、信封魔数与 abi、信封长度、出参长度、两个版本号）与共享头一致 | `pwsh -NoProfile -File tools\check-abi.ps1` | 文本对照与两份 MSVC 编译（x64、ARM64）都过，退出码 0 |
| 结构自测单独运行 | `pwsh -NoProfile -File tools\gpudiag.ps1 selftest -Header driver\rk3588gpu_ioctl.h` | 末行 `selftest: OK` |
| `regpeek` 的窗口检查、判定表与接口布局 | `pwsh -NoProfile -File test\run-regpeek.ps1` | `compile: ok (0 warnings)`、`hosttest_regpeek: <n> ok, 0 FAIL`、末行 `SELFTEST-REGPEEK: PASS`，退出码 0 |
| `regpeek` 驱动与工具包的构建 | `pwsh -NoProfile -File tools\build-regpeek.ps1` | `build: ok (0 errors, 0 warnings)`，`.cat` 生成，末行 `output: <包目录>` |

- `tools\build-regpeek.ps1` 每次生成驱动包时给包内 INF 盖 `DriverVer`（前一天的日期与版本号 `0.<时>.<分>.<秒>`），并把同一版本号写进生成的头 `regpeek\regpeekversion.h`：`.rc` 的版本资源与包内 INF 取同一份值，仓库里的 INF 不改。
- `video probe` 与 `hrxdiag` 的 probe/power 均按头文件偏移核对请求字节，证据与结论见[参考](reference.md)的“排障”。
- `vop2` 在电脑上无法直接读 VOP2 寄存器，需在开发板上运行。
- `link`、`hdcp`、`disp` 的板上读数写在 [HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/testing.md) 与 [接收端 HDCP 能力探测](../../../display/protected/hdcp-sink-probe/testing.md) 的验证记录里。
- `fetch-logs.ps1` 经 ssh 与 scp 取文件，需上板核对；取回内容与判据见[参考](reference.md)。
- `regpeek.ps1` 在电脑上只能验到“打不开设备”这一行（`ERROR: cannot open \\.\RK3588REGPEEK (win32 2; …)`）；读数、拒绝行与窗口判定由主机单测与开发板测试判，见[测试](testing.md)。
- `regpeek.ps1` 在窗口内的地址曾被开发板回 `REFUSED outside-window`：脚本与窗口表正确，原因是驱动先清零出参再读入参（METHOD_BUFFERED 的入参与出参共用同一块系统缓冲），已在驱动里改为先读入参；四条实测请求进了主机单测。证据与结论见[参考](reference.md)的“排障：窗口内的地址被回 outside-window”。

## 本目录文件

- 本文件：职责、边界、依赖、测试。
- [reference.md](reference.md)：`gpudiag.ps1` 的子命令、输出与对应驱动接口；`regpeek.ps1` 的接口、窗口表、判定表、输出行与窗口内地址被拒的排障（驱动缓冲次序错误，已修正）；`fetch-logs.ps1` 的参数、取回内容与输出；电脑上的自测；两个板上拒绝的排障结论（拒绝来自驱动，脚本字节正确）。
- [testing.md](testing.md)：`regpeek` 的主机单测与开发板测试步骤、验证记录表。
