---
id: TST-BRD
title: 开发板测试
paths: []
---
# 开发板测试

本文件写一个驱动包装上开发板之后的测试过程：装包、运行回归、单独运行模块判据、按需运行专项测试、取回证据、恢复开发板。测试命令在电脑上经 ssh 发到开发板，取回与判读在电脑上做。每一步判什么，见各小模块的文档。

- 判据的写法（缺省状态、期望值由读数推出、门槛写出处、有人在场的操作）：[即插即用判据的写法](criteria.md)。

## 测试夹具

- Linkr：接在开发板 HDMI 输出口上的 HDMI 采集卡，用来截屏判读（判据的 `linkr-snap` 步骤，像素统计用 `tools/board/linkr-pix.py`）。
- Pixio PX27U Wave：测试用的外接显示器。
- 各切片按开发板的实际接线取读数，目标号、口号与显示器从读数推出，不绑定这两个型号；换成别的采集卡或显示器时判据照样适用。

## 可见画面的安全规则

这是 P0 安全规则。闪烁画面会诱发光敏性癫痫，直接威胁人身安全，严重程度高于损坏设备和泄露凭据。测试程序和脚本画在屏幕上的内容都要符合下面四条。可量化的界限、允许的画面、检查清单、运行规则与事故记录见[测试画面的防闪烁规则](../display-safety.md)。

依据是 WCAG 2.3.1（任何 1 秒内闪烁不超过 3 次，或低于一般闪烁与红色闪烁阈值）和 ITU-R BT.1702（降低电视画面诱发光敏性癫痫的指南）。本项目取更严的做法：

1. 不做大面积的颜色或亮度交替。背景每帧相同，或者变化慢到任何 1 秒内都不超过 3 次明显的亮暗或颜色变化。慢速渐变符合这一条，例如 `d3d11probe -window` 的品红渐变。
2. 需要"每帧画面不同"来证明呈现正在运行时，只用小标记：边长不超过 64 像素的方块，平滑移动或低对比度变化。不做红色与其它颜色的交替。
3. 不做整屏或大块区域的高对比条纹、棋盘格滚动。
4. 判据需要按帧区分画面时（例如屏幕取色核对帧序），只在小标记区域里换色，取色点也改到标记上。

- 闪烁画面不保留成可选参数或环境变量开关。缺省值和任何参数组合都要符合规则，因为其他开发者也会运行这些程序。
- 新加或改动的可见画面，要在模块文档里写明画什么。验收发现闪烁画面一律判不通过。
- 本项目不编写闪烁画面。本项目的测试程序与脚本直接运行，不用预约，画面见下表与[图形测试程序 › 可见模式的画面](graphics-probes/README.md#可见模式的画面)；重启 GPU 设备、显示引擎复位、显示器关闭与唤醒、整机重启、叠加平面等系统动作同样直接运行。
- 运行外部测试之前，先查明它画什么：查其文档或说明。仅确定会闪烁、即不符合上面四条的外部测试须预约：运行前遮住或关闭显示器，并与可能看到屏幕的人约定时间，只用 Linkr 截图判读；步骤见[测试画面的防闪烁规则 › 运行规则](../display-safety.md#运行规则)。

### 现有的可见画面

| 程序或脚本 | 画面 |
|---|---|
| `vkswap` 运行模式带 `-show` | 背景固定 404040；一个 48×48 的 909090 灰块在窗口半高处按时间往返，约 240 像素/秒 |
| `vkswap` 其余用法 | 窗口隐藏，不出画面 |
| `d3d11probe -window` | 三个窗口依次各做一次慢速渐变（背景由绿变品红，左上四分之一的三角由品红变绿青），缺省 120 帧约 4 秒；每帧最多走满幅的 1/29；每个窗口至少显示 1 秒，先隐藏再释放交换链 |
| `d3d11probe -dcomp` | 三个 256×256 窗口，背景与左上 128×128 色块做同样的慢速渐变，缺省 30 帧约 1 秒；步长上限与窗口时长同 `-window` |
| `tools/board/paint-screen.ps1` 不带 `-Color` | 全屏背景 404040；32×32 的 909090 方块每 96 像素一个，排成一列，整列约 480 像素/秒往返 |
| `tools/board/paint-screen.ps1 -Color RRGGBB` | 全屏一种颜色，整段时间不变 |
| WebGL 页面 | 64×64 画布放大到 256×256，脚本一次画完后静止 |
| 测试页 `vid-play.html`（`tools/board/r-vid-apps.sh`，浏览器带 `--force-dark-mode`，计划任务直接启动浏览器、没有控制台窗口；浏览器新窗口的第一帧是否深色未核实，`r-vid-apps.sh firstframe` 核实为深色之前，运行四张测试页按不符合规则处理；切片 `VID-TEST-APPS:apps` 的 `vid-apps.ps1 run` 缺省把每项放在盖板下运行，不需要预约，只有 `r-vid-apps.sh` 的截图路径（`-NoCover`）仍须预约） | 深灰页面（202020）上 640×360 的视频：静止的灰阶渐变（亮度 32～240，无颜色）上一个 32×32 的浅灰方块（EBEBEB），1280×720 短片里每帧右移 8 像素（30 帧每秒，约 240 像素/秒，缩小显示约 120 像素/秒），10 秒循环；窗口约 25 秒 |
| 测试页 `vid-mse.html` | 同一深灰页面：左上角 320×180 的画布画同一图样（640×360，方块每帧右移 4 像素，缩小显示约 60 像素/秒）录 10 秒后停住，再在 640×360 的视频里播放录下的内容约 10 秒；窗口约 30 秒 |
| 测试页 `vid-rtc.html` | 同一深灰页面：左边 640×360 的画布（1280×720 图样缩小显示，方块约 120 像素/秒），右边同样大小的视频显示它的 WebRTC 回环副本；窗口约 30 秒 |
| 测试页 `vid-rec.html` | 同一深灰页面：640×360 的画布（同 `vid-rtc.html` 左半），录 10 秒；`src=screen` 时浏览器另显示自己的"正在共享"提示条；窗口约 15～25 秒 |
| 应用验证的盖板项（`vid-apps.ps1 run edge-av1web-*`，开发板切片 `VID-REG-AV1:edge-av1web`） | 每项先出现盖板脚本的控制台窗口（深色背景，几行屏幕列表），随后主屏整块盖上静止的深灰（202020）全屏置顶窗口，第一次显示就是深灰；Edge 整项开在盖板下面，屏上看不到浏览器与视频。浏览器结束后盖板与控制台窗口一起消失。每项约 30～50 秒，相邻两项之间桌面停 3 秒以上。盖板下放的片源是缓慢平移的深灰渐变（亮度 40～96，无颜色）上一个 48×48 的灰色方块（亮度 180，水平每帧 4 像素往返），见[应用验证的设计](../../video/testing/apps/design.md)"AV1 网页片源"与"盖板"。不需要预约 |
| Windows Media Player（`vid-apps.ps1 run wmp-play-h264`） | 播放器窗口放 1280×720 的 H.264 短片一遍（同 `vid-play.html` 的图样：渐变上的 32×32 浅灰方块每帧右移 8 像素，10 秒）；窗口 25 秒。播放器的窗口框架、媒体库视图、放完之后的视图与第一次启动的向导未核实，按不符合规则处理：切片 `VID-TEST-APPS:apps` 缺省在盖板下运行，屏上看不到播放器，不需要预约；`r-vid-apps.sh` 的截图路径（`-NoCover`）只单独运行，并按上面的做法预约 |
| Vulkan CTS 交换链组 `dEQP-VK.wsi.win32.swapchain.*`（开发板切片 `VK-WSI-HWP:cts-wsi`） | 整组运行前主屏盖上 `paint-screen.ps1 -Color 202020` 的静止深灰全屏置顶窗口，第一次显示就是深灰；整组结束后撤去，出现与撤去相隔一分钟以上。用例窗口按 CTS 源码始终隐藏，且都在盖板下面，屏上看不到。步骤退回计划任务运行时，盖板之前另有一个深色、没有文字的控制台窗口，撤盖板 2 秒后消失。见[硬件呈现的测试](../../vulkan/wsi/hw-present/testing.md)“开发板判据”。不需要预约 |
| 视频回归一步 `vid-regress.ps1` 的会话 1 调用（`dec-d3d9` 与 `dec-arch` 的两项） | 每次调用一个控制台窗口（深色背景、浅色标题栏，输出都进文件，窗口里没有文字），探针结束时消失；三次调用各出现、消失一次，相隔数秒以上 |
| 其余测试程序 | 不建窗口或只建隐藏窗口 |

- 显示设备重启、超时恢复、改显示模式、关显示器（`startfail.ps1`、回归的设备重启步、`d3d11probe -hang`、`display-mode.ps1`、`display-topo.ps1`、`monitor-power.ps1`）会让屏幕黑一下再恢复。每次动作只黑一次，不是周期性的画面 [推断]。

### 查撕裂

1. 在会话 1 运行 `paint-screen.ps1`，不带 `-Color`。
2. 用 Linkr 连拍 20 张。
3. 对每张运行 `linkr-pix.py <截图> solid`。结果：最常见颜色约为 (64,64,64)，占比不低于 99%。方块约占 1920×1080 画面的 0.54%。
4. 看每张里那一列方块。结果：所有方块的左边缘在同一个 x 上。上下两段左右错开就是撕裂。

`vkswap -show` 的 Linkr 判据：深灰（404040）窗口，半高处有一个 48×48 的灰块（909090）；隔一段时间的两张截图只有灰块位置不同。`d3d11probe -window` 与 `-dcomp` 的取色判据不变：最后一帧的颜色没变。

## 开发板地址

电脑一侧连开发板的脚本不内置开发板的主机名，从下面两个环境变量取，值是 ssh 主机名或 `~/.ssh/config` 里的别名。命令行参数优先于环境变量：`tools\ci\board-run.ps1` 的 `-BoardHost`，`tools\fetch-logs.ps1` 的 `-WinHost` 与 `-ArmbianHost`，`tools/board/` 下各 `.sh` 的 `--board-host`（`reboot-wait.sh` 另有 `--linux-host`）。要连的那一侧两者都没有时，脚本写一行原因退出。

| 环境变量 | 内容 |
|---|---|
| `RK3588GPU_BOARD_HOST` | 开发板 Windows 一侧的主机名，连开发板就要设。`board-run.ps1` 也认旧名 `RK3588GPU_BOARD` |
| `RK3588GPU_BOARD_LINUX_HOST` | 同一块开发板 Linux（Armbian）一侧的主机名，可不设。`reboot-wait.sh wait` 经它探测开发板是否落进了 Armbian，运行器经它把下次启动改回 Windows，`fetch-logs.ps1 -FromArmbian` 经它取日志；不设时不探测 Armbian |

```powershell
$env:RK3588GPU_BOARD_HOST = '<开发板 ssh 别名或主机名>'
$env:RK3588GPU_BOARD_LINUX_HOST = '<开发板 Armbian 一侧的 ssh 别名或主机名>'
```

下文命令里的 `<开发板>` 指 `RK3588GPU_BOARD_HOST` 的值。

## 一次上板的全过程

1. 把驱动包复制到开发板的 `C:\rock5t\drivers\rk3588gpu\<版本>\`。版本号取包里 `build-info.txt` 的 `version` 行。

2. 装包。安装入口是包根的 `install-resident.ps1`，只有长期 GPU 显示一种装法。

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1"
   ```

   结果：`kmd` 行含 `installed <版本>`，`umd` 行为 `ok`，末行 `RESULT: OK`。包里的 ACPI 表与系统里的不同时，脚本先备份旧表再换新表，以 3010 结束并打 `ACPI table replaced: reboot to apply`；这时必须重启才生效。

3. 重启开发板。安装后必须重启：重启前 dwm 仍用旧版 D3D 用户态驱动，换过的 ACPI 表也在重启后才生效。

   ```
   bash tools/board/reboot-wait.sh reboot
   bash tools/board/reboot-wait.sh wait 600
   ```

   结果：最后一行 `WINDOWS UP: boot <时刻>`。

   > 注意：换上新表后 HDMI 显示设备 `ACPI\RKCP3006\1` 不存在；旧表上它存在但已停用。回归的 `T4b-S2` 与 `T4b-S8` 两种板况都判，设备不存在不是错误。

4. 运行回归。它一条命令运行完成全过程：安装、接口探针、提交、故障注入、计数核对、Vulkan 轮与显示设备轮。

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident"
   ```

   结果：末行 `RESULT: PASS (0 failed step(s))`，退出码 0。`T4b-1` 用包根的 `install-resident.ps1 -Display gpu` 装一次，同包组件自动跳过；不带 `-Resident` 时才用 `install-gpu.ps1`。装完仍判设备 OK、类与版本。

5. 按被改的模块运行专项测试。回归已覆盖的命令不必重复。

6. 取回证据，做法见下一节。

7. 测完重启一次，清掉 `-Broken` 每个注入点占用的连续内存。

   ```
   bash tools/board/reboot-wait.sh reboot
   ```

## 单独运行判据

各模块文档目录下的 `board-checks.psd1` 声明了该模块的常设上板判据（第 2 版按切片组织）。在电脑上直接运行 `tools\ci\board-run.ps1` 即可执行指定模块或切片的判据，结果写进证据目录与汇总。

### 前提

- **开发板环境**：开发板已安装并启用 OpenSSH Server 与 PowerShell 7（`pwsh`），电脑可经免密 ssh 登录。涉及控制台会话（`Session = 'console'`）的切片要求开发板控制台（会话 1）已有用户登录。开发板上应已安装待测驱动包。
- **电脑环境**：电脑安装 PowerShell 7（`pwsh`）与 OpenSSH 客户端（`ssh`、`scp`）；包含整板重启步骤的切片另外需要 Git for Windows 的 `bash.exe`。
- **开发板地址**：设好环境变量 `RK3588GPU_BOARD_HOST`（见[开发板地址](#开发板地址)）；命令行参数 `-BoardHost <主机或别名>` 优先于它，两者都没有时运行器写一行原因退出，退出码 3。

- **上传探针或数据文件**：需要从电脑上传探针或数据文件的切片，默认从 `mesa\tests\out` 查找文件（传入 `-PackageDir <工作树>\out\<时间>` 且对应工作树存在 `mesa\tests\out` 时取该目录），也可通过 `-ProbeRoot <目录>` 显式指定。

### 按模块与切片运行

在仓库根目录下用 PowerShell 7 运行：

1. 查看计划（不连开发板）：

   ```powershell
   pwsh -NoProfile -File tools\ci\board-run.ps1 -List
   pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Module <文档号>
   pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Module <文档号>:<切片名>
   pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Changed driver\dispout_flip.c
   ```

2. 只读探测（核对 ssh 连通、板上驱动包版本、内核日志、显示拓扑与探针架构，不修改板子状态）：

   ```powershell
   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -ProbeOnly
   ```

3. 运行指定模块、切片或改动路径命中的判据（多项用逗号分隔）：

   ```powershell
   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>
   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>:<切片名>
   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号1>:<切片1>,<文档号2>:<切片2> -PackageDir out\<时间>
   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Changed driver\dispout_flip.c
   ```

   - `-PackageDir <目录>` 或 `-PackageVersion <版本>` 用于核对板上已装驱动包版本是否与期望一致；不传时不校验期望版本。
   - `-BoardHost <主机或别名>` 可在单次命令中覆盖 `RK3588GPU_BOARD_HOST`。
   - `-Evidence <目录>` 可指定证据与汇总的输出目录。
   - 已有批量计划文件时，也可传入 `-Plan <batch-plan.json>` 运行计划中的切片。
   - 对已有证据目录离线重判（不连开发板）：

     ```powershell
     pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> [-Module <文档号>[:<切片名>]]
     ```

### 结果在哪

- 默认写入仓库根目录（多工作树时为主工作树）下的 `logs\board\<yyyyMMdd-HHmm>-board-run\`；传入 `-Evidence <目录>` 时写入指定目录。运行结束前控制台会打印 `evidence: <目录>`。
- 证据目录内容：
  - `facts.json`：开批探测到的开发板事实表（驱动包版本、包部分、显示拓扑、探针架构等）。
  - `probe\`：探测与收尾核对的原始输出（`agent-probe.txt`、`topo-query.txt`、`events.txt` 等）。
  - `preflight\`：前提步骤的原始输出（有前提时生成）。
  - `<文档号>\`（第 1 版判据）或 `<文档号>\<切片名>\`（第 2 版判据）：各步骤的程序输出 `<步骤>.txt`、内核日志 `<步骤>-klog.txt` 等。
  - `summary.txt`：全部结果行与末行汇总。
  - `summary.json`：结构化判定汇总（UTF-8，无 BOM）。

### 怎么读汇总

控制台末行与 `summary.txt` 末行格式一致：

```
BOARD-RUN: <PASS|FAIL|INVALID> (pass=N fail=N skip=N invalid=N)
```

| 退出码 | 含义 |
|---|---|
| `0` | 全部通过或没有选中切片 |
| `1` | 存在 `FAIL`（至少一条判据不成立） |
| `2` | 没有 `FAIL` 但存在 `INVALID`（如连接失败、驱动包版本或部分不符、前提不满足或取证文件无效） |
| `3` | 参数、判据文件或计划文件有错，或运行器内部出错（`run.error`） |
| `4` | 运行被中断（`run.interrupted`） |

- 单行结果的五种标签：`PASS` 表示判据成立；`FAIL` 表示来源有效但判据不成立；`SKIP` 表示所需条件不满足而未运行；`INVALID` 表示取证失效或环境前提不满足而判不出；`INFO` 为辅助记录（如超时长预算的 `OVER-BUDGET`），不计入成败。
- `summary.json` 的主要字段：
  - 顶层：`verdict`（整体判定）、`pkg`（板上包版本）、`counts`（四类计数）、`evidence`（证据目录）、`run`（整次运行状态行，如 `run.probe`、`run.events`、`run.device`）。
  - `slices` 数组：每片含 `module`、`slice`、`verdict`（`PASS`、`FAIL` 或 `INVALID`）、`skipped`、`reason`（非 `PASS` 时的依据行）、`seconds`（实测秒数）、`budget`（预算秒数）、`evidence`（该片相对目录）与 `lines`（归属该片的所有结果行）；判为 `FAIL` 的切片另含 `excerpt`，摘录程序输出里的失败行、末行 `RESULT` 与内核日志错误行。
- 判据格式、分组规则与完整选项见[回归测试脚本 › 参考](regression/reference.md)。

## 专项测试

| 要查什么 | 小模块 | 入口 |
|---|---|---|
| 某个模块的常设上板判据（按切片、模块号或改动的路径选） | [回归测试脚本](regression/reference.md) | 电脑上的 `tools\ci\board-run.ps1 -Run -Module <文档号>[:<切片名>]`；先用 `-List` 看计划 |
| 内核接口、显存、提交链的单项 | [内核测试工具](kmt-tools/README.md) | `kmtprobe-arm64.exe`、`kmtsmoke-arm64.exe`；回归的 `T4b-2`、`T4b-3` 运行主要子命令。`kmtprobe` 的末行是 `RESULT pass=<n> fail=<n> skip=<n> exit=<code>` |
| D3D11、Vulkan、OpenGL 与 WebGL 的功能 | [图形测试程序](graphics-probes/README.md) | `d3d11probe.exe`、`vkswap.exe` 与 WebGL 页面 |
| 截屏与录屏在各种翻页状态下的画面 | [图形测试程序](graphics-probes/README.md) | `tools\board\capture-check.ps1`：按场景启动 `d3d11probe`、在另一个进程里用 `capprobe` 截屏；`-Scene desktop\|dflip\|mpo\|mpoyuv\|hdr10\|fsfront\|dswap`、`-Method dda,wgc,gdi,wb,rec-sw-cpu,rec-sw-gpu,rec-hw`（`wb` 是画面回读，`rec-*` 是三种录屏组合）、`-Arch arm64\|x64`、`-Display N`、`-NonPrimary`（选不是主屏的那一台，与 `-Display N` 二选一）、`-Out <目录>`、`-ProbeDir <目录>`（缺省脚本所在目录；ARM64 的 `d3d11probe.exe` 与 `capprobe.exe` 直接放在该目录下，x64 的 `capprobe.exe` 放在该目录的 `probe-x64\` 下）、`-SelfTest`；每个截法一行 `CAPCHECK`，`wb` 与 `rec-*` 另把 `capprobe` 的 `capprobe wb …`、`REC …`、`REC-ENUM …`、`REC-APPREC …` 行加前缀 `CAPOUT` 转出，末行 `RESULT pass=<n> fail=<n> skip=<n>`，退出码 0 通过或跳过、1 有失败、2 会话 1 不可用或脚本因未处理的错误停下（`ERROR` 行写出错误文本、位置与调用链）、4 用法错误；板上要管理员 pwsh 7 |
| 长时间稳定性 | [压力与故障注入](stress/README.md) | `tools\board\stress.ps1` |
| 兼容包 `Microsoft.D3DMappingLayers` 装了之后本项目驱动是否仍被优先选中 | [图形测试程序](graphics-probes/README.md)、[GLOn12 与 Dozen](../../d3d12/system-layers/gl-vk-on12/testing.md)、[OpenCLOn12](../../d3d12/system-layers/opencl-on12/testing.md) | `tools\board\compat-pack.ps1`（进包根）：`-Item cl,vk,gl`（缺省 `cl`）、`-ProbeDir <目录>`（`clprobe.exe` 或按 `-Arch` 的 `clprobe-<架构>.exe`；`vkmini.exe` 与 `wgltri.exe` 取它的 `vulkan\`）、`-DeviceName <子串>`（缺省 `RK3588`）、`-ExpectLuid`、`-GlInProcess`（不经会话 1 的 `x8-run1.ps1`、在本进程里运行 `wgltri`）、`-OutDir`、`-SelfTest`；每项一行 `RESULT <项> <pass\|fail\|skip> …`，末行 `RESULT summary items=<n> pass=<n> skip=<n> fail=<n> exit=<n>`，有一项 `fail` 时退出码 1 |
| 启动失败的撤销与恢复 | 同上 | `tools\board\startfail.ps1` |
| Driver Verifier 下的内核合规 | [Driver Verifier 运行](../conformance/verifier/README.md) | 设置 Verifier 后运行 `kmtprobe` 与 `kmtsmoke` |

- `capture-check.ps1` 按板上布局取探针：把包根的 `d3d11probe.exe`、`capprobe.exe` 与 `probe-x64\` 一并复制到脚本所在目录，或者把 `-ProbeDir` 指向包根。只复制脚本时按缺省找不到探针，以 4 退出并报 `capprobe not found`。内核日志的判法库 `kernel-faults.ps1` 放在脚本所在目录的 `lib\` 下（从包根的 `lib\` 或仓库的 `tools\lib\` 复制），`-SelfTest` 同样要它；缺了以 4 退出并报 `kernel-faults.ps1 not found`。
- 压力循环与注入脚本不装包，只运行包里已有的程序。
- 图形测试程序多数在会话 0 运行，`-window`、`-dcomp` 与合成交换链要会话 1；两个会话的差别见[诊断与开发板辅助 › 会话 0 与会话 1](../helpers/README.md#会话%200%20与会话%201)。

## 取回证据

回归汇总、驱动日志与系统状态由 `fetch-logs.ps1` 取回；探针输出与截图在开发板的 `C:\rock5t\tmp\` 下，用 scp 拷回。判据运行器 `board-run.ps1 -Run` 在运行中自己取回证据，写在电脑上的 `logs\board\` 下，不用这一节的做法。各证据放在哪、每次上板的记录目录见[诊断与开发板辅助 › 证据放哪](../helpers/README.md#证据放哪)。

1. 在电脑上运行：

   ```
   pwsh -NoProfile -File tools\fetch-logs.ps1
   ```

   结果：日志目录有 `gpu-logs\`、`board-state.txt`、`gpudiag-state.txt` 与 `SHA256SUMS`，末行 `logs: <目标目录>`。

2. 用 scp 取回 `C:\rock5t\tmp\` 下的文件。

3. 截取屏幕。Linkr 截图用 `python -I tools/board/linkr-pix.py <截图>` 统计像素；浏览器测试用 `r-edge.sh`、`r-chrome.sh` 自己截图。

## 下级模块

<!-- docs-tree:begin -->
- [回归测试脚本](regression/README.md)（`TST-BRD-REG`）：一条命令完成安装、接口探针、提交、故障注入和计数核对。
- [内核测试工具](kmt-tools/README.md)（`TST-BRD-KMT`）：kmtprobe 测接口与显存，kmtsmoke 测完整提交链。
- [图形测试程序](graphics-probes/README.md)（`TST-BRD-PROBE`）：D3D11、Vulkan、OpenGL、格式能力和 WebGL 的测试程序。
- [压力与故障注入](stress/README.md)（`TST-BRD-STRES`）：长时间压力循环；逐个触发启动失败出口。
- [图形性能基准](perf/README.md)（`TST-BRD-PERF`）：固定一组 D3D11、D3D12、Vulkan、OpenGL 基准，每个驱动包记录并与上一包比较。
<!-- docs-tree:end -->
