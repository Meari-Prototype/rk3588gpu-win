---
id: D12-LAYR-PIX
title: PIX
paths:
  - tools/board/pix-capture.ps1
---
# PIX

PIX 抓一帧 `d3d12probe -present`，回放后把渲染目标与抓帧时的截图逐像素比对。

## 职责

- 记录 PIX 的抓帧与回放对 D3D12 驱动的要求，以及每项要求在本驱动上的现状。
- 用 `tools/board/pix-capture.ps1` 在开发板上抓帧、回放、存出渲染目标与截图，并比对中心 32×32 区域。

## 边界

| 不管什么 | 归谁 |
|---|---|
| PIX 自身的实现与 `pixtool` 的命令行 | Microsoft PIX（第三方） |
| 回放要的驱动支持：着色器注释、应用特定驱动状态、按 GPU 地址重建 | [抓帧与回放的支持](../../integration/capture-replay/README.md)（`D12-INTG-TOOL`） |
| 探针的 `-present` 与它的画面 | [图形测试程序](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`） |
| 呈现路径本身 | [flip 呈现](../../present/flip-present/README.md)（`D12-PRES-FLIP`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/board/pix-capture.ps1` | 找 PIX、抓帧、回放、存渲染目标与截图、比对两个 PNG |

本模块不写驱动代码。

## 现状

- 脚本与单测：单测用两张手工生成的 64×64 PNG 核对比对函数，另核命令行拼装、`launch` 选项名的取法与回放选事件的次序，末行 `SELFTEST PASS`（`SELFTEST checks=77 fail=0`）。
- 开发板上装了 PIX 2611.19，`C:\Program Files\Microsoft PIX\2611.19\pixtool.exe`，版本 1.0.2611.19001。子命令的写法按开发板上 `pixtool --help` 的原文（见“pixtool 的命令”一节）；`launch` 传被启动程序参数的选项名在 `--help` 全文里没有写出，脚本运行时读 `pixtool --help launch` 取得。
- 抓帧的对象 `d3d12probe -present` 开一个 256×256 的窗口，因此脚本只在控制台会话（会话 1）里抓帧。脚本从 ssh 的会话 0 启动时，经一次性计划任务把自身转进控制台用户的会话。
- 开发板实测：抓帧一步通过，存出 328517 字节的抓帧文件；截图一步存出 PNG。回放不带选资源的选项时，`pixtool` 从第 7 个事件倒查到第 1 个都没有绑定了渲染目标的事件，报 `PIXTOOL12`，`rt.png` 没有写出。探针 `-present` 每帧在清方块之后以同色在同一矩形画一次方块（一次 `DrawInstanced`，像素不变），脚本先取事件表、按事件号选事件（见“回放选哪个事件”）。这两项在开发板上尚未验证。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-LAYR-PIX` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：PIX 的抓帧与回放对驱动的要求、脚本的判据与设计选择。
- [testing.md](testing.md)：脚本与单测的运行方法、结果行、判据与验证记录。

## 测试脚本

`tools/board/pix-capture.ps1` 在开发板上抓一帧 `d3d12probe -present`，回放抓帧文件，把回放存出的渲染目标与抓帧时记下的截图在中心 32×32 区域逐像素比对。两张图在这个区域完全相同表示回放产生了抓帧时的画面。

### 前提

- PIX 已安装。脚本在 `C:\Program Files\Microsoft PIX\` 下取版本号最大、其中有 `pixtool.exe` 的目录；没有 PIX 时打一行 `RESULT pix skip reason=PIX not installed`，退出码 0。
- `d3d12probe.exe` 在脚本所在目录，或用 `-ProbeDir` 指出它所在的目录。
- 抓帧的对象开一个 256×256 的窗口并逐帧呈现，因此脚本只在控制台会话（会话 1）里抓帧。从 ssh 的会话 0 启动时，脚本经一次性计划任务把自身转进控制台用户的会话，并把输出转回本进程；控制台没有登录用户时记 `skip`，原因写 `no console user for session 1`。
- 脚本给本进程设 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`，`pixtool` 与它启动的探针都继承这两个变量。回放在 `pixtool` 的进程里重建 D3D12 设备，同样要这两个变量：开发板实测，经 ssh 在会话 0 直接运行回放命令、不设这两个变量时，`pixtool` 报 `PIXTOOL7 - Engine request failed` 与 `E_PIX_DEVICE_CREATION_FAILED`，退出码 7，同一时段的内核日志没有新建的上下文。[推断] 原因是没设开关（依据是 `OpenAdapter12` 的判定次序），这一次同时是会话 0，两个条件尚未分开，见 [design.md](design.md) 的“对驱动的要求”。回放命令只经本脚本运行，不单独手写。

### 用法

```powershell
pwsh -NoProfile -File C:\rock5t\tmp\pix-capture.ps1
```

| 参数 | 内容 |
|---|---|
| `-PixRoot` | PIX 的安装根目录，缺省 `C:\Program Files\Microsoft PIX`。 |
| `-ProbeDir` | 探针所在目录，缺省是脚本所在目录。 |
| `-ProbeArgs` | 传给探针的参数，缺省 `-present`；整串作为 `launch` 的一个选项传入（见“pixtool 的命令”）。探针的 `-seconds` 只给 `-dflip` 用，`-present` 带上它按参数错误退出。 |
| `-ProcessName` | 被抓帧的进程名，缺省 `d3d12probe`。 |
| `-WorkDir` | 抓帧文件、两张 PNG 与 `pixtool` 输出的目录，缺省 `C:\rock5t\tmp\pix`。 |
| `-ProbeWaitSec` | 等探针进程出现的秒数，缺省 60。`pixtool` 在探针出现之前退出时不再等。 |
| `-PixtoolTimeoutSec` | 单条 `pixtool` 命令行的超时秒数，缺省 300。 |
| `-ReplayMarker` | 回放时存哪个 PIX 标记之下的渲染目标（`save-resource` 的 `--marker=`），缺省不给。只在抓帧对象写了 PIX 标记时使用；`d3d12probe` 不写标记。 |
| `-NoSession1` | 不把自身转到控制台会话，就在当前会话里抓帧。 |

`-Inner` 与 `-OutFile` 供脚本自己派出的计划任务使用，不在命令行上手写。

抓帧文件、事件表与两张 PNG 写在 `-WorkDir`：`cap.wpix`、`events.csv`、`rt.png`、`shot.png`。每条 `pixtool` 命令行的输出另存 `<步骤>-out.txt` 与 `<步骤>-err.txt`，步骤名是 `help-launch`、`capture`、`help-save-resource`、`event-list`、`replay`、`screenshot`。

### pixtool 的命令

| 步骤 | 命令 |
|---|---|
| 取 `launch` 的选项 | `pixtool.exe --help launch` |
| 启动探针、抓一帧、存抓帧文件 | `pixtool.exe launch <探针路径> --<选项名>=-present take-capture --open save-capture C:\rock5t\tmp\pix\cap.wpix` |
| 取 `save-resource` 的选项 | `pixtool.exe --help save-resource` |
| 存事件表 | `pixtool.exe open-capture C:\rock5t\tmp\pix\cap.wpix save-event-list C:\rock5t\tmp\pix\events.csv` |
| 回放并存渲染目标 | `pixtool.exe open-capture C:\rock5t\tmp\pix\cap.wpix save-resource C:\rock5t\tmp\pix\rt.png [--global-id=<事件号> \| --marker=<标记名>]` |
| 回放并存截图 | `pixtool.exe open-capture C:\rock5t\tmp\pix\cap.wpix save-screenshot C:\rock5t\tmp\pix\shot.png` |

- 开发板上 `pixtool --help`（PIX 2611.19）的原文：用法是 `pixtool [--help [<command>]] [...] <command> [<command>] [...]`，“Any number of commands may be specified on a single command line”；`take-capture [--open] [...]` 抓“the currently launched app”，`save-capture <filename>` 存“the currently open capture”；示例 `pixtool launch d3d12hellotriangle.exe take-capture --open save-capture foo.wpix`。因此启动、抓帧与存抓帧文件写在同一条命令行、同一个 `pixtool` 进程里：分成几个进程时，后一个进程里没有“当前启动的程序”。
- 单个命令的帮助写作 `pixtool --help <command>`；`pixtool launch --help` 不被接受，报 `Invalid command line: Unknown option 'help'`。
- `launch <exe> [...]` 之后的词由 `pixtool` 解析：探针参数直接跟在探针路径后面时，`-present` 被当作 `launch` 的选项，报 `Invalid command line: Unknown option 'present'`。探针参数因此整串作为 `launch` 的一个 `--<选项名>=<参数>` 传入。选项名取自同一台机器上 `pixtool --help launch` 的原文，在全部形如 `--<名>=` 的选项里分两轮取：先取名字恰为 `command-line` 或 `commandline`（不分大小写）的；没有时取名字里有整词 `arg`、`args` 或 `arguments` 的（以 `-` 分词，`program-args` 算，`target`、`argb-format` 不算）。只按子串匹配会把 `--target=` 一类选项误当成参数项。两轮都没有时用 `--command-line=`（推断，未核实）。脚本打一行 `launch option --<名>= taken from pixtool --help launch` 或 `launch option --command-line= inferred (not in pixtool --help launch)`，抓帧失败时这一句接在 `reason` 末尾；帮助原文存在 `help-launch-out.txt`，其中含 `--` 的行另以 `pix-opt:` 转进运行输出。
- `open-capture … save-resource` 的写法取自 PIX 的命令行文档；`save-screenshot <filename>` 取自 `--help` 的命令表（“Saves the capture's screenshot as a PNG file”）；`save-event-list <filename> [...]` 取自 `--help` 的命令表（“Saves the event list in CSV format”）。
- 帮助的退出码在开发板上恒为 -1，标准错误为空；脚本不按退出码判断帮助是否取到，只看输出里有没有要找的选项。

### 回放选哪个事件

开发板上 `pixtool --help save-resource`（PIX 2611.19）的原文：

- 命令说明是“Saves a resource from a given draw call”。
- 资源：缺省 RTV 0（“By default, RTV 0 is selected”），`--rtv=<index>` 选第几个 RTV，`--depth` 存深度缓冲。
- 事件：缺省取“the last event in the capture that has that resource bound”；`--global-id=<Global ID>` 指定事件；`--marker=<name>` 取该 PIX 标记之下“the last child with a bound instance of the resource”。

PIX 的命令行文档有两例：`save-resource out.png`（回放整个抓帧后存 RTV 0）与 `save-resource out.png –marker=Terrain –depth` `[参考: ext-src\ms-pix-docs\pixtool.html]`。

脚本在回放之前先存事件表，再按下面的次序选，第一个成立的条件决定选项：

| 次序 | 条件 | 选项 |
|---|---|---|
| 1 | 给了 `-ReplayMarker`，且帮助里有 `--marker=` | `--marker=<标记名>` |
| 2 | 事件表里有绘制调用（`Draw…`、`ExecuteIndirect`、`DispatchMesh`），且帮助里有 `--global-id=` | Global ID 最大的绘制调用的 `--global-id=<号>` |
| 3 | 没有绘制调用、有 `ClearRenderTargetView`，且帮助里有 `--global-id=` | Global ID 最大的 `ClearRenderTargetView` 的 `--global-id=<号>` |
| 4 | 以上都不成立 | 不带选项，按 `pixtool` 的缺省 |

- 两个选项名在运行时读同一台机器上的 `pixtool --help save-resource` 取得，原文含 `--` 的行以 `pix-opt:` 转进运行输出。
- 不论解析成败，先打一行表头原文 `pix-event-header: <原文>`（找不到表头时是第一行，没有事件表时是 `(none)`），再把事件表的最后 32 项以 `pix-event: <Global ID> <事件名>` 转进运行输出。本机没有 `save-event-list` 的 CSV 样本：脚本取第一行含 `Global ID` 列的行作表头，`Global ID` 与事件名（`Name`、`Event` 或 `Event Name` 列）都按表头里的列位取；解析不了时按第 4 条，原因写进选择说明。
- 事件名可能带不加引号的逗号（例如 `DrawInstanced(6, 1, 0, 0)`），按逗号切开后字段数多于表头。事件名是最后一列时，多出的字段以逗号拼回事件名；不是最后一列时无法判断哪几段属于事件名，跳过该行。字段数少于表头、`Global ID` 不是数字的行同样跳过。有跳过的行时，选择说明末尾接 `event list skipped <n> of <m> row(s) …`，避免被跳过的行里有更晚的绘制调用而静默选错。
- 选好之后打一行选择说明，例如 `replay selection: last clear event Global ID 4 'ClearRenderTargetView' of 7 event(s); the capture has no draw call`。回放失败时这一句接在 `reason` 末尾。
- `d3d12probe -present` 的一帧依次是整张清除、清方块与一次同色重画方块的 `DrawInstanced`，因此按第 2 条选那次绘制调用。第 3 条是抓帧对象没有绘制调用时的退路：帮助只写了绘制调用，清除事件是否算“绑定了渲染目标”没有本机参考。

### 结果

每步一行，`fail` 与 `skip` 另写 `reason`：

```
RESULT pix capture <pass|fail|skip> cap=<文件> bytes=<字节数>
RESULT pix replay <pass|fail|skip> rt=<文件> bytes=<字节数> shot=<文件> bytes=<字节数> event=<marker|draw|clear|default> [global_id=<号>]
RESULT pix compare <pass|fail|skip> region=32x32 at=<x>,<y> same=<相同像素数> diff=<不同像素数> rt=<宽>x<高> shot=<宽>x<高>
```

- 回放失败时 `reason` 是 `pixtool` 输出里的错误行原文。
- 比对失败的 `reason` 写不同像素数、第一个不同像素的坐标与两侧的 RGBA 值。
- 没有 PIX 时只打 `RESULT pix skip reason=PIX not installed`，三个步骤都不运行。
- 探针、抓帧文件或 PNG 缺失时，后续步骤记 `skip`，原因写前一步没有产出。
- 末行 `RESULT pix-capture pass=<n> fail=<n> skip=<n>`；有 `fail` 时退出码 1。

### 判读

- `capture` 的 `fail` 先看 `reason` 里 `pixtool` 的原文与 `capture-out.txt`。原因是 `pixtool exited with code <n> before the probe started` 且原文有 `Unknown option` 时，是 `launch` 的选项名不对：看 `reason` 末尾的参数项来源（`taken from pixtool --help launch` 表示帮助里写着的选项被拒，`inferred` 表示推断的选项名不对），再按运行输出的 `pix-opt:` 各行或 `help-launch-out.txt` 的原文核对。探针没有起来时，查 `RK_D3D12` 有没有传到探针，以及窗口所在的显示器是不是本适配器的输出。
- `replay` 的 `fail` 是回放本身的问题，`reason` 写 `pixtool` 输出的原文；回放要的驱动支持（按 GPU 地址重建等）不在本脚本判定。两类已知的原文另接一句说明：
  - `E_PIX_DEVICE_CREATION_FAILED`：回放进程无法创建 D3D12 设备，说明写出本进程 `RK_D3D12` 与 `RK_D3D12_LEVEL` 的取值（未设时写 `<unset>`）。两个值不是 `1` 与 `11_0` 时，先查调用方式。
  - `PIXTOOL12`：选中的事件没有绑定渲染目标。选的是 `ClearRenderTargetView` 时，说明 PIX 不把清除事件视为绑定，抓帧对象要有绘制调用才能存出渲染目标（`d3d12probe -present` 每帧有一次绘制调用，选到清除事件说明事件表里没有认出它，先看 `events.csv` 的事件名）；这一项归[图形测试程序](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`）的 `-present`。
- `compare` 的 `fail` 分两种。`diff` 大于 0 表示回放产出的画面与抓帧时不同，先看第一处不同的像素与两张 PNG；`PNG decode` 表示存出的 PNG 不是 8 位深、非隔行的颜色类型 0、2、4、6，看 `rt.png` 与 `shot.png` 的文件头。
- 比对通过只表示这一帧的重建一致，不覆盖设备移除、句柄泄漏与探针的其它子命令。

### 画面

抓帧期间屏幕上出现探针的 256×256 窗口：固定的深灰底色与一个 32×32 的绿色方块，方块每帧右移 4 像素。画面内容见[图形测试程序](../../testing/probe-graphics/README.md)的"探针的画面"一节；没有整屏换色与逐帧闪烁，符合测试画面的防闪烁规则。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）
被依赖：无
<!-- docs-tree:deps:end -->
