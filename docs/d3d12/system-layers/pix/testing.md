# PIX 的测试

本文件写抓帧脚本与它的单测的运行方法、结果行、判据与验证记录。要求与设计见 [design.md](design.md)，参数与 `pixtool` 命令见 [README.md](README.md)。

## 单测覆盖项

脚本 `tools\board\pix-capture.ps1` 的纯函数由内部工具测试集离线核对：

- 单测用两张手工生成的 64×64 PNG：一张与基准相同，一张中心差一个像素。它核对比对函数与命令行构造，不运行 PIX 与探针。
- 命令行构造：抓帧是一条 `launch <探针> --command-line=-present take-capture --open save-capture <文件>`，探针参数不作为单独的词出现；多个探针参数合成一个词；没有探针参数时不带该选项。
- `launch` 选项名的取法：输入开发板上 `pixtool --help` 原文里带选项的各行（`launch` 一行没有选项），判“没找到”、取 `command-line`；设想的帮助原文写出 `--command-line=` 或 `--arguments=` 时取原文的名字；只写出 `--working-directory=` 一类其他选项时不取。
- 回放选事件：输入开发板上 `pixtool --help save-resource` 原文，取到 `global-id` 与 `marker`；`--help` 全文里两项都没有。事件表用设想的 CSV（`Global ID`、`Name` 两列，按 `-present` 一帧的命令排列：两次 `ClearRenderTargetView`，没有绘制调用），期望选 Global ID 4 的 `ClearRenderTargetView`，回放命令为 `open-capture <抓帧> save-resource <png> --global-id=4`；另核有绘制调用时取最后一个绘制调用、给了标记名时用 `--marker=`、帮助里没有选项或事件表解析不了时不带选项。
- 事件表的逗号：事件名带不加引号的逗号（`DrawInstanced(6, 1, 0, 0)`）、事件名在最后一列时拼回事件名并选中这次绘制调用；事件名不在最后一列时跳过该行，`Skipped` 与原因里的计数为 2；带引号的逗号不切开；解析不了时表头原文仍给出。
- 回放失败的说明：输入开发板上两次回放的输出原文（一份与 `replay-out.txt` 逐行相同，含第 7 到第 1 个事件共 7 行）。会话 0、未设开关的一次（`E_PIX_DEVICE_CREATION_FAILED`）期望说明里写 `RK_D3D12=<unset> RK_D3D12_LEVEL=<unset>`；不带选项、倒查 7 个事件的一次（`PIXTOOL12`）期望说明所选事件没有绑定渲染目标。
- 结果：末行 `SELFTEST PASS`；前一行 `SELFTEST checks=<n> fail=0`。

## 抓帧脚本

```
pwsh -NoProfile -File C:\rock5t\tmp\pix-capture.ps1
```

- 脚本给本进程设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`，`pixtool`（抓帧与回放）与它启动的探针都继承这两个变量。回放命令不单独手写运行：不带这两个变量时回放无法创建设备。
- 脚本在 `C:\Program Files\Microsoft PIX\` 下取版本号最大、其中有 `pixtool.exe` 的目录。没有 PIX 时打一行 `RESULT pix skip reason=PIX not installed`，退出码 0。
- 抓帧文件、事件表与两张 PNG 写在 `-WorkDir`：`cap.wpix`、`events.csv`、`rt.png`、`shot.png`。每条 `pixtool` 命令行的输出另存 `<步骤>-out.txt` 与 `<步骤>-err.txt`（`help-launch`、`capture`、`help-save-resource`、`event-list`、`replay`、`screenshot`）。
- 回放之前打出事件表的表头原文（`  pix-event-header: <原文>`）、最后 32 项（`  pix-event: <Global ID> <事件名>`）与一行选择说明（`replay selection: …`），选法见 [README.md](README.md) 的“回放选哪个事件”。
- 每条 `pixtool` 命令行的输出只转前 10 行（`  pix: <原文>`）；读 `pixtool --help launch` 时另把全部含 `--` 的行转出（`  pix-opt: <原文>`），选参数项所依据的原文都在运行输出里。
- 抓帧之前打一行参数项及其来源：`launch option --<名>= taken from pixtool --help launch`，或 `launch option --command-line= inferred (not in pixtool --help launch)`。抓帧失败时同一句接在 `capture` 的 `reason` 末尾。

结果行：

```
RESULT pix capture <pass|fail|skip> cap=<文件> bytes=<字节数>
RESULT pix replay <pass|fail|skip> rt=<文件> bytes=<字节数> shot=<文件> bytes=<字节数> event=<marker|draw|clear|default> [global_id=<号>]
RESULT pix compare <pass|fail|skip> region=32x32 at=<x>,<y> same=<相同像素数> diff=<不同像素数> rt=<宽>x<高> shot=<宽>x<高>
```

- 末行 `RESULT pix-capture pass=<n> fail=<n> skip=<n>`；有 `fail` 时退出码 1。
- 探针、抓帧文件或 PNG 缺失时，后续步骤记 `skip`，原因写前一步没有产出。
- `compare` 的 `fail` 分两种：`diff` 大于 0 表示回放产出的画面与抓帧时不同；`PNG decode` 表示存出的 PNG 不是 8 位深、非隔行的颜色类型 0、2、4、6。

## 判据

- 三步都 `pass`。
- `capture` 的 `bytes` 大于 0。
- `compare` 的 `same=1024`、`diff=0`（中心 32×32 区域共 1024 个像素）。
- 回放存出 PNG，`compare` 一行有结果（`pass`，或带 `diff` 的 `fail`）。
- 回放失败时 `reason` 是 `pixtool` 输出的错误行原文，其后接已知失败的说明与选事件的说明。`E_PIX_DEVICE_CREATION_FAILED` 先核两个开关的取值；所选 `ClearRenderTargetView` 仍报 `PIXTOOL12` 时，归抓帧对象缺少绘制调用（[图形测试程序](../../testing/probe-graphics/README.md)，`D12-TEST-PGFX`）；其余回放失败归 `D12-INTG-TOOL`，不判本模块失败。
- 抓帧期间屏幕上是探针的 256×256 窗口：固定的深灰底色与一个 32×32 的绿色方块，方块每帧右移 4 像素。画面符合测试画面的防闪烁规则。

## 验证记录

| 日期 | 驱动包 | 运行 | 现象 | 结论 |
|---|---|---|---|---|
| 2026-11-26 | 未取 | `test-pix-capture.ps1`，电脑 | `SELFTEST checks=32 fail=0`，末行 `SELFTEST PASS` | 通过。比对函数对相同与差一个像素的两张图给出预期的结论 |
| 2026-11-27 | 30.0.1127.1549 | 开发板，`pix-capture.ps1` | `pixtool launch …\d3d12probe.exe -present`；`RESULT pix capture fail reason="probe did not start within 60s; Invalid command line: Unknown option 'present' …"`，回放与比对 `skip` | 不通过。探针参数被当成 `launch` 的选项；启动、抓帧、存文件分成三个 `pixtool` 进程也与 `--help` 不符。已按开发板上的 `pixtool --help` 原文改为一条命令行、探针参数作为 `launch` 的一个选项 |
| 2026-11-28 | 未取 | `test-pix-capture.ps1`，电脑 | `SELFTEST checks=39 fail=0`，末行 `SELFTEST PASS` | 通过。含命令行拼装与 `launch` 选项名取法的新用例 |
| 2026-11-28 | 30.0.1128.908 | 开发板，`pix-capture.ps1`（会话 1） | `RESULT pix capture pass … bytes=328517`；回放不带选项，`Requesting active resources for global event 7` 到 `1` 之后 `PIXTOOL12 - Requested resource with specified Global ID does not exist`，`Requested resource with specified Global ID 4294967295 not found`；截图存出 950 字节；比对 `skip` | 抓帧通过。缺省选择在 7 个事件里找不到绑定了渲染目标的事件 |
| 2026-11-28 | 30.0.1128.1854 | 开发板，经 ssh 在会话 0 直接运行 `open-capture <上一行的抓帧> save-resource <png>`，未设 `RK_D3D12` 与 `RK_D3D12_LEVEL` | 退出码 7；`PIXTOOL7 - Engine request failed`，`PIX was unable to create a D3D12 device and/or command queue on the selected GPU`，`(E_PIX_DEVICE_CREATION_FAILED)`；`rt.png` 没有写出；内核日志同一时段的上下文计数不变。三段帮助的退出码都是 -1、输出完整 | [推断] 回放进程没有 D3D12 开关，无法创建设备；与选资源无关。依据是 `OpenAdapter12` 的判定次序（D3D12 开关未打开时在第 2 条拒绝）；这一次同时是会话 0，能把“会话 0”与“没设开关”两个条件分开的下一项读数：在会话 0 里设上 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`，再回放同一份抓帧一次。脚本内的回放带这两个开关 |
| 2026-11-28 | 未取 | `test-pix-capture.ps1`，电脑 | `SELFTEST checks=69 fail=0`，末行 `SELFTEST PASS` | 通过。含回放选事件、`save-resource` 选项名与两类回放失败说明的新用例 |
| 2026-11-28 | 未取 | `d3d12probe -present -warp`，电脑 | 每帧多一次同色重画方块的 `DrawInstanced`；16 行屏幕取样与改前逐行相同，末行 `RESULT pass=8 fail=0 exit=0` | 抓帧对象有了绘制调用，画面像素不变 |
| 2026-11-28 | 未取 | `test-pix-capture.ps1`，电脑 | `SELFTEST checks=77 fail=0`，末行 `SELFTEST PASS` | 通过。事件表按列位解析、带逗号的事件名与开发板回放输出的逐行核对 |
| 2026-11-29 | 30.0.1129.255 | 开发板，`pix-capture.ps1`（会话 1） | `RESULT pix capture pass … bytes=328517`；`RESULT pix replay pass rt=…\rt.png bytes=950 … event=draw global_id=4`；`RESULT pix compare pass region=32x32 at=112,112 same=1024 diff=0`；`RESULT pix-capture pass=3 fail=0 skip=0` | 通过 |
