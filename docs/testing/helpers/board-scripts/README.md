---
id: TST-HLP-SCRPT
title: 开发板辅助脚本
paths:
  - tools/board/display-mode.ps1
  - tools/board/paint-screen.ps1
  - tools/board/screen-grab.ps1
  - tools/board/display-topo.ps1
  - tools/board/display-route.ps1
  - tools/board/advcolor.ps1
  - tools/board/ddcci.ps1
  - tools/x8-run1.ps1
  - tools/board/linkr-pix.py
  - tools/board/hiber-diag.ps1
  - tools/board/hot-update-check.ps1
  - tools/board/reboot-wait.sh
  - tools/board/board-agent.ps1
  - tools/board/lc/lc-agent.ps1
  - tools/board/lc/lc-agent-run.ps1
---
# 开发板辅助脚本

本模块是开发和验证用的脚本，在电脑上运行，或经 ssh 在开发板上运行。脚本切换显示路径、查询和设置显示模式与显示拓扑，在指定屏幕上画纯色或标记，截指定屏幕的画面，把程序放进会话 1，取回日志，判读 Linkr 截图，以及作为常设判据运行器的板上一侧执行判据步骤。

## 职责

- 查询和设置显示模式：`display-mode.ps1` 打印当前模式或列出全部模式，改分辨率、旋转或光标位置。
- 画屏：`paint-screen.ps1` 在指定屏幕上开全屏窗口，画一种固定颜色，或画平移的小方块列。
- 截一块屏：`screen-grab.ps1` 在会话 1 按设备名或显示器名截一块屏，存 PNG，报主色与占比。
- 查询和设置显示拓扑：`display-topo.ps1` 列出所有显示路径，把 GPU 内核驱动的两个目标设成扩展、复制或单台，或把活动拓扑存成 JSON 再按文件恢复；`-Mode detect` 照显示设置的"检测"按钮要系统重新检测显示器，核对拓扑与模式没变。
- 读出接法：`display-route.ps1` 只读列出两个 HDMI 目标各接哪台显示器，以及驱动这个目标的源、口、视频端口、桌面窗口与寄存器地址，供判据从读数认 Pixio。
- 读与设高级颜色状态：`advcolor.ps1` 默认只读列出每个显示目标的高级颜色（HDR / WCG）状态；给 `-Set` 或 `-Wcg` 时按目标打开或关闭 HDR 或广色域。
- 查询 DDC/CI：`ddcci.ps1` 对每台显示器只读查询一次能力串与 VCP 0x10，不设任何 VCP，不建窗口。
- 在会话 1 运行程序：`x8-run1.ps1` 用一次性交互计划任务把探针窗口放进控制台用户的会话。
- 判读截图：`linkr-pix.py` 统计 Linkr 截图的像素，按单色门槛给出结论。
- 休眠诊断：`hiber-diag.ps1` 只读收集本板休眠相关的电源、启动与事件日志事实，给出判读。
- 热更新核对：`hot-update-check.ps1` 核对升级后的设备状态、版本与 `oem*.inf`，前一态从 resident 安装日志取，检查本次升级标记到尾部各段的交回与泄漏行，核对 dwm 里本包 D3D 用户态驱动实体及 `present calls` 增长；别的目录的同名实体只记一行 `dwm.pinned`。`-Loop` 循环重启设备并记非分页池用量。
- 常设判据运行器的板上一侧：`board-agent.ps1` 由 `tools/ci/board-run.ps1 -Run` 传到板上，经 ssh 按动作调用：只读探测、读内核日志（含轮转与开机边界）、等内核日志出现某一行、读写注册表开关、重启或停用再启用设备、读设备状态与驱动版本、打开与复位 Driver Verifier、读系统事件、在当前会话或控制台会话运行步骤脚本。动作与输出行见 [reference.md](reference.md#板上代理%20board-agent.ps1)。
- 步骤的时限在板上执行，不在电脑上按 `ssh` 判：`run-step` 用 `Start-Process -PassThru` 起这一步的进程（进程号写进工作目录下的 `step.pid`），`WaitForExit(<时限>)` 到点未退出时用 `taskkill /T /F` 结束整棵进程树，输出一行 `STEP-TIMEOUT pid=<进程号> killed=<结束的子进程数> ended=<yes|no>` 再返回。会话 1 的步骤先走常驻代理（`lc-agent-run.ps1 -Wrap` 到点用 `Process.Kill($true)` 结束整棵进程树，写一行 `BG-TIMEOUT`）；代理不在、退回计划任务（`task-start`）时由包装脚本经 `run-step` 起，同样在板上按时限结束进程树。合成一次调用的几步（`run-steps`）到点用 `PowerShell.Stop()` 停下那一步，不经 `taskkill`，也没有下面的 `step-kill` 兜底，见[步骤的合成](reference.md#步骤的合成)。电脑一侧的 `ssh` 时限只是兜底（板上时限加 60 秒）：真超时时另开一次 `ssh` 用 `step-kill` 按记下的进程号结束这一棵树，结束不了时这一步判 `INVALID`、写明开发板上的进程可能仍在运行，这一组的后续步骤不再运行。
- 会话 1 常驻代理：`lc-agent.ps1` 在开发板会话 1 常驻执行步骤脚本，`lc-agent-run.ps1` 负责起停与投递；判据运行器的会话 1 步骤先经它运行，见下文“会话 1 常驻代理”。

## 边界

- 脚本只动开发板上的设备、注册表开关、计划任务与临时文件，不改驱动源码。
- 脚本不判断功能对错：旋转是否生效看 Linkr 截图与内核日志里的 `disp.vidpn:`，由测试者判。
- 显示路径的开关 `GpuDisplay` 由安装脚本设为 1；`display-mode.ps1` 不读也不写它。旧显示路径已退役。
- 光标由驱动显示时，光标位置由系统的指针调用决定；`display-mode.ps1` 只挪光标，不修改驱动。
- `display-topo.ps1` 只交 GPU 内核驱动的路径和模式。驱动有没有提交两个目标，看内核日志里的提交行，由测试者判。
- `screen-grab.ps1` 只读屏幕：不画东西、不改模式、不移动光标。截到的主色对不对，由测试者与画屏脚本、`linkr-pix.py` 的结果对照着判。
- `board-agent.ps1` 不判定：它只执行运行器发来的动作、按固定前缀输出读数，判定在电脑上做。整板重启不在板上做，由电脑经 `reboot-wait.sh` 完成。它改过的开关与设备由运行器还原。步骤的时限例外地在板上执行：`run-step` 到点由它结束这一步的整棵进程树，判据仍由电脑一侧按输出判（`STEP-TIMEOUT` 一行说明板上到点与结束的结果）；`run-steps` 到点只停下那一步（`CRIT-STEP <名> exit=timeout`）。
- `advcolor.ps1` 不给 `-Set` 与 `-Wcg` 时只读：只调 `QueryDisplayConfig` 与 `DisplayConfigGetDeviceInfo`，不改任何显示设置。给这两个参数时调 `DisplayConfigSetDeviceInfo` 改系统显示设置，只在开发板上用；不调 `SetDisplayConfig`、不写注册表。读到的高级颜色位对不对，由测试者与驱动日志对照着判。

## 代码位置

| 脚本 | 做什么 |
|---|---|
| `tools/board/display-mode.ps1` | 查询当前模式或列出全部模式；改分辨率、旋转与光标位置 |
| `tools/board/paint-screen.ps1` | 在指定屏幕上画静止纯色，或画固定深灰背景上一列平移的小方块 |
| `tools/board/screen-grab.ps1` | 截一块屏：`-List` 列屏，按设备名或显示器名截屏并报主色与占比，`-SelfTest` 只核算法 |
| `tools/board/display-topo.ps1` | 查询所有显示路径；把 GPU 内核驱动的两个目标设成扩展、复制或单台；保存与恢复活动拓扑；照"检测"按钮重新检测显示器并核对拓扑没变 |
| `tools/board/display-route.ps1` | 只读：每个 HDMI 目标一行 `ROUTE`（显示器、源、口、视频端口、GDI 设备名、显示器序号、坐标、桌面窗口与寄存器地址），另列 advcolor 的读数与内核日志的 `link info` 行 |
| `tools/board/advcolor.ps1` | 列出每个显示目标的高级颜色状态：类型 9 的四个能力位、编码与位深，Windows 11 另读类型 15 的 HDR 与 WCG 位、当前颜色模式；`-Set`/`-Wcg` 另调类型 16/10/17 改设置 |
| `tools/board/ddcci.ps1` | 对每台显示器只读查询一次 DDC/CI 能力串与 VCP 0x10，不设 VCP，不建窗口 |
| `tools/x8-run1.ps1` | 会话 1 运行器：运行探针，收回 UMD 日志与内核日志段 |
| `tools/board/linkr-pix.py` | Linkr 截图判读 |
| `tools/board/hiber-diag.ps1` | 休眠诊断：只读收集电源状态与系统事件，输出 `HIBER` 行与判读 |
| `tools/board/hot-update-check.ps1` | 热更新后核对设备、版本、`oem*.inf`、安装标记后的日志窗口、dwm 里本包用户态驱动实体与呈现计数；`-Loop` 循环重启设备并记非分页池 |
| `tools/board/reboot-wait.sh` | 整板重启并等开机；`mark` 只记下当前开机时间，供之后的 `wait` 判断开发板是否重启过 |
| `tools/board/board-agent.ps1` | 常设判据运行器在开发板上的一侧：探测、读内核日志、等日志行、开关、设备、Driver Verifier、系统事件、运行步骤脚本（时限在板上执行，超时结束整棵进程树） |
| `tools/board/lc/lc-agent.ps1` | 会话 1 常驻代理：执行投递来的步骤脚本 |
| `tools/board/lc/lc-agent-run.ps1` | 代理的起停与投递：`-Action status` 读 `alive.txt`，`-Action ensure` 起代理（起不来时一行原因），`-Action run` 投递一步并等它结束（不加 `-Wrap` 时输出文件由步骤脚本自己写，代理截获的非空输出追加在后，不覆盖它）；判据运行器的会话 1 步骤用它 |
| 其余脚本 | 单项操作（设备、日志、计数、重启、压测等），用途见各文件第一行注释 |

板上脚本从 `C:\rock5t\tmp\` 运行（`x8-run1.ps1` 在 `C:\rock5t\tmp\x8\`，`board-agent.ps1` 在 `C:\rock5t\tmp\board-run\`，常驻代理在 `C:\rock5t\tmp\lc\`）。

## 会话 1 计划任务的令牌

`tools/board/` 下的脚本从会话 0（ssh）进会话 1 时，建一次性计划任务，principal 是交互登录的控制台用户（`LogonType Interactive`）。令牌由 `RunLevel` 定：不写时任务以最低权限的用户账户运行 `[参考: ext-src/ms-docs-taskschd-session/New-ScheduledTaskPrincipal.md:200-206]`，子进程不带 Administrators 组。内核日志目录 `C:\rock5t\gpu\logs` 只许 SYSTEM 与 Administrators 访问，`gpudiag.ps1` 的管理员级 Escape 在普通令牌下回 `0xC0000022`；开发板实测 `capture-check.ps1` 的子进程读日志时被拒绝访问，会话 0 只看到 `session 1 exit ?`。

- 写法只有一处：`tools/lib/session1.ps1` 的 `New-Session1Principal -UserId <用户>` 缺省给 `RunLevel Highest`；要受限令牌时写 `-Limited -Reason '<为何>'`，不给原因时函数抛出。板上脚本各自单独复制上板，不点源这份文件：每份脚本在 `# >>> session1-principal` 与 `# <<< session1-principal` 两行之间嵌一份原文。
- 缺省取 `Highest` 的另一条理由：会话 1 常驻代理（`lc-agent-run.ps1 -Action ensure`）也以 `Highest` 注册，同一份脚本经代理或经计划任务进会话 1 时权限相同。`capture-check.ps1` 与 `vid-regress.ps1` 用自己的 `Get-Session1Launch` 写明 `Highest`，`board-agent.ps1 task-start` 的会话 1 任务同样写明 `Highest`。
- 核对：离线回归核对每份嵌入的副本与 `tools/lib/session1.ps1` 逐字相同，`tools/board/` 下每个 `New-ScheduledTaskPrincipal` 都写了 `-RunLevel`，每个 `-Limited` 都带非空的 `-Reason`。

各脚本的令牌与依据：

| 脚本 | 令牌 | 依据（会话 1 子进程读写的位置） |
|---|---|---|
| `d12-regress.ps1` | `Highest` | 子进程的输出写进 `<GpuRoot>\logs\d12-regress-<时刻>\`，继承日志目录只许管理员写的权限 |
| `display-mode.ps1`、`display-topo.ps1`、`screen-grab.ps1`、`ddcci.ps1`、`monitor-power.ps1`、`hot-update-check.ps1`、`pix-capture.ps1`、`shell-redraw-capture.ps1` | `Highest` | 子进程只调用户态显示与窗口接口、写 `C:\rock5t\tmp\` 下的文件，不必提升；取 `Highest` 是为与常驻代理一致 |
| `d9-apps.ps1`、`d11-apps.ps1`、`d12-apps.ps1`（应用与 Godot） | `Limited` | 第三方应用按控制台用户平常的样子不提升运行；子进程只写 `C:\rock5t\tmp\` 下的目录，内核日志、事件日志由会话 0 的父进程读 |
| `d9-apps.ps1`（适配器查询） | `Limited` | 与应用那次同一种令牌：查到的适配器列表要与应用看到的一致 |
| `vid-apps.ps1`（浏览器与 Windows Media Player；盖板） | `Limited` | 浏览器与播放器按控制台用户平常的样子不提升运行，结果取自应用目录下的 `--log-file` 与 CDP，`gpudiag` 由会话 0 的父进程运行；盖板与它盖住的浏览器同一种令牌 |

## display-mode.ps1 的用法

五种形态互斥，一次只给一种。另有两个参数可与任一形态同时给。

| 形态 | 作用 |
|---|---|
| `-Query` | 打印接在桌面上的每个适配器、它的当前模式和光标位置 |
| `-ListModes` | 列出选定适配器的全部模式，只读，不改模式 |
| `-Width -Height [-Hz] [-Native [-Interlaced]] [-Target <宽>x<高>@<刷新率> [-Scaling <名字>]] [-Save]` | 改桌面分辨率（源模式）；不给 `-Hz` 时由系统按该分辨率选缺省刷新率。加 `-Native` 时输出时序也换成同一分辨率与刷新率，见下面的“输出时序随桌面一起换”。加 `-Interlaced` 时按场频换、目标模式的扫描顺序写 2，只与 `-Native` 合用，见下面的“隔行”。加 `-Target` 时另给目标模式，见下面的“分别指定源模式与目标模式”。加 `-Save` 时模式同时保存，见下面的“保存与不保存” |
| `-Rotate <0\|90\|180\|270>` | 改屏幕旋转 |
| `-CursorTo x,y` | 把光标移到屏幕坐标 |

| 参数 | 作用 |
|---|---|
| `-Display <名称>` | 指定适配器，例如 `\\.\DISPLAY2`；缺省用接在桌面上的主适配器 |
| `-Target <宽>x<高>@<刷新率>` | 另给目标模式，与 `-Width -Height` 合用；与 `-Native`、`-Desktop`、`-Interlaced`、`-Save` 互斥 |
| `-Scaling <名字>` | `-Target` 的路径缩放：`identity`、`centered`、`stretched`、`aspect`（缺省） |
| `-WaitSec <秒>` | 等会话 1 那次运行完的上限，缺省 30 s |

改模式与改旋转时，脚本先输出 `-- display before --`，再输出 `ChangeDisplaySettingsEx` 的返回码，最后输出 `-- display after --`。每种出口都输出一行 `RESULT`。成功与 `-Query` 的 `RESULT` 带 `changed`、`failed`、`reboot_required` 三个字段；动作失败只写 `changed=no failed=yes`，原因在前一行 `ERROR`；用法错误的 `RESULT` 是 `RESULT: FAILED (...)`，原因在括号里。会话 1 那次，`RESULT` 在 `-- session 1 output --` 段里，其后还有 `session 1 exit` 与 `output kept` 两行。

`-ListModes` 只读，不看当前模式，因此不输出 before 段与 after 段。脚本从 `EnumDisplaySettings` 的编号 0 起逐个取，取到系统返回失败为止。同一分辨率与刷新率在 16 位色与 32 位色下各有一条，脚本只留 32 位色的，再按宽、高、刷新率去重。顺序按系统给的顺序，脚本不重排。输出是每项一行 `MODE <宽>x<高>[i]@<刷新率>`，隔行的模式在刷新率前加 `i`（例如 `1920x1080i@30`；隔行的刷新率是帧频，见下面的“隔行”），然后一行 `MODES count=<n> display=<设备名>` 和一行 `RESULT action=listmodes session=<会话> display=<设备名> modes=<n> changed=no reboot_required=no failed=no`。`-ListModes` 一个模式也读不到时输出 `ERROR` 与 `failed=yes` 的 `RESULT`，退出码 1。

命令（板上，管理员 pwsh 7；经 ssh 也能运行）：

```
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Query
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -ListModes -Display \\.\DISPLAY5
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60 -Native
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 3840 -Height 2160 -Save
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Rotate 90
pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -CursorTo 960,540
```

结果：`-Query` 打印 `-- display now --` 一行一个适配器，例如 `\\.\DISPLAY1: primary ..., 1920x1080 @60Hz orient=0 (0 deg) bpp=32 pos=0,0`；其后一行 `saved mode of <设备名> (ENUM_REGISTRY_SETTINGS): ...` 是所选适配器保存的模式，见下面的“保存与不保存”。

结果：`-ListModes -Display \\.\DISPLAY5` 在只有一台 1920×1080 虚拟屏时输出 28 行 `MODE`，末两行是 `MODES count=28 display=\\.\DISPLAY5` 与 `RESULT action=listmodes ... modes=28 changed=no reboot_required=no failed=no`。`-Display` 写错或该屏没有接在当前会话时，脚本输出 `ERROR: display <名称> is not attached to the desktop` 与 `RESULT: FAILED (no attached display in this session)`，退出码 1。

会话 1：

- 模式和光标只作用于调用进程所在会话的窗口站。ssh 落在会话 0，那里改模式看不见。
- 进程在会话 0 且是开发板时，脚本用一次性交互计划任务（principal = 控制台用户、`LogonType Interactive`、`RunLevel Highest`、不存密码，见“会话 1 计划任务的令牌”）把本脚本以 `-Session1` 再运行一次。任务把输出写进文件，回来后原样打印。退出码从 `DISPLAYMODE_EXIT_<n>` 行取回。做法同 `x8-run1.ps1`。
- 控制台没人登录时返回退出码 2，并提示先在开发板控制台登录。
- 电脑上没有 `rk3588gpu` 服务，只允许 `-Query` 与 `-ListModes`（两者都只读）：改模式改的是别人的桌面，不是判据对象。
- `-Session1` 是内部开关，用来在会话 1 的控制台窗口里直接运行同一段代码。

旋转取值用 Windows 的 `DEVMODE.dmDisplayOrientation`，该成员放序号不放角度：0 = `DMDO_DEFAULT`，1 = `DMDO_90`，2 = `DMDO_180`，3 = `DMDO_270` `[网页: https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-devmodew]`。脚本的命令行收角度，写进 DEVMODE 前除以 90。写角度本身时系统返回 `DISP_CHANGE_BADMODE`。Windows 没有别的角度值，45° 一类没有对应常量，因此脚本只收这四个角度。
旋转还要包含宽高：转 90/270 时桌面（用户看到的分辨率）是竖的，横屏的 1920×1080 变成 1080×1920。目标方向与当前方向一横一竖时脚本对换宽高，并把宽高写进 `dmFields`；只改方向不提供尺寸时系统返回 `DISP_CHANGE_BADMODE`，驱动的日志里没有新的 `commit` 行（开发板实测：只给方向时没有新的 `commit` 行）。`request:` 一行因此写出请求的宽高，例如 `request: rotation 90 deg (dmDisplayOrientation 1) 1080x1920`。目标方向与当前方向同属一横或同属一竖（0 与 180、90 与 270）时尺寸不动。
- 请求的宽高是桌面尺寸，不是主表面尺寸：系统建的共享主表面恒为目标方向的宽高（1920×1080），桌面由系统按旋转对换。两者的关系见 [dxgkrnl 的旋转模式设置](../../../external/dxgkrnl/rotation.md)。

保存与不保存：

- 缺省不保存：`ChangeDisplaySettingsEx` 的标志传 0，模式只在当次生效。重启开发板后回到保存的模式。旋转一律不保存：保存的竖屏会让下次开机直接是竖屏。
- `-Save`（只与 `-Width -Height` 合用）：标志传 `CDS_UPDATEREGISTRY`（值 1），模式动态生效并存进当前用户的配置 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexw]`。与 `-Native` 合用时，`SetDisplayConfig` 的 APPLY 另带 `SDC_SAVE_TO_DATABASE`（`0x200`），源模式与目标模式一起存进显示配置数据库 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setdisplayconfig]`。
- 开关 HDR 之前换的分辨率要加 `-Save`。系统重新套用显示配置时（例如打开或关闭 HDR）取保存的桌面分辨率，不取当前生效的；不保存的分辨率此时退回保存的那一个（开发板实测：以不保存的方式换成 3840×2160 后打开 HDR，桌面回到 1920×1080）。加 `-Save` 之后桌面保持所换的分辨率 `[推断，待开发板验证]`。
- 当前模式已经是请求的值时，`-Save` 仍然调用 `ChangeDisplaySettingsEx`；与 `-Native` 合用时，把查询到的配置原样提交一次并带 `SDC_SAVE_TO_DATABASE`。两者都是为了把只在当次生效的模式存下来。
- `saved mode of <设备名> (ENUM_REGISTRY_SETTINGS): <保存的模式>; current <当前模式>; same=<yes|no|unknown>` 一行在 `-Query` 与 `-Width -Height` 的 before 段、after 段之后各输出一次。保存的模式由 `EnumDisplaySettings` 以 `ENUM_REGISTRY_SETTINGS` 读回。`same=no` 表示当前模式没有保存。
- `-Width -Height` 的 `RESULT` 行含 `saved=yes|no`，位置在 `target=` 之后。`yes` 的条件有三项：给了 `-Save`；保存的调用返回成功；读回的保存模式是请求的宽高，给了 `-Hz` 时刷新率也相同。保存的调用成功而读回的值不符时，输出一行 `WARNING: save: ...` 并写 `saved=no`，退出码不变：模式本身已经换好。
- `ChangeDisplaySettingsEx` 一行写出所用的标志，例如 `ChangeDisplaySettingsEx \\.\DISPLAY2 (flags=0x1 CDS_UPDATEREGISTRY): DISP_CHANGE_SUCCESSFUL (0)`；不保存时是 `(flags=0x0)`。
- 只加 `-Save` 后打开 HDR 仍退回原分辨率时，改用 `-Native -Save`：它经 `SetDisplayConfig` 直接写显示配置数据库。

输出时序随桌面一起换（`-Native`，只与 `-Width -Height` 合用）：

- 用途：`ChangeDisplaySettingsEx` 只指定源模式，即桌面分辨率；目标模式，即送给显示器的时序，由系统选。驱动能缩放时系统保留显示器的首选时序（开发板实测：桌面 1920×1080 时第二个口的目标模式仍是 3840×2160，桌面是放大后输出的）。要让显示器真的收到 1920×1080@60 的时序，加 `-Native`。
- `-Width -Height` 的 `RESULT` 行含 `target=<宽>x<高>@<刷新率>`，位置在 `after=` 之后，取值是 `QueryDisplayConfig` 读回的目标模式；不加 `-Native` 时也有这个字段。复制模式下一个源接多个目标，各目标的值以逗号隔开。读不到时写 `unreadable(rc=<返回码>)`；读法抛出异常时写 `unreadable(<异常类型>: <消息>)`（消息压成一行），据此看得出是哪一步失败。所选显示器没有活动路径时写 `none`。旋转与移动光标的 `RESULT` 行没有这个字段，也没有 `saved=`。
- 步骤：
  1. 预检。请求的宽高与刷新率不在 `EnumDisplaySettings` 列出的模式表里时，脚本不做任何修改（桌面分辨率也不改），输出 `ERROR: native: ... is not in the mode list` 与 `failed=yes`。
  2. 调用 `ChangeDisplaySettingsEx` 改桌面分辨率，与不加 `-Native` 时相同。
  3. 用 `QueryDisplayConfig`（`QDC_ONLY_ACTIVE_PATHS`）取当前活动路径，每条输出一行 `native before:`，含目标模式的有效区、总尺寸、刷新率、行频、像素时钟。
  4. 在取回的字节上只改所选显示器的路径：源模式宽高、目标模式的时序、路径的 `scaling`（写 1，即 identity）与 `refreshRate`。其余路径与模式原样交回。要交的时序输出在 `native supply:` 行。
  5. 用 `SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_VALIDATE`（`0x60`）验证。返回非 0 时加上 `SDC_ALLOW_CHANGES` 再验证一次（`0x460`）。两次都返回非 0 时不调用 APPLY，输出两个返回码。
  6. 用通过验证的那组标志加 `SDC_APPLY` 应用（`0xA0` 或 `0x4A0`）。缺省不带 `SDC_SAVE_TO_DATABASE`，重启后回到数据库里的配置；加 `-Save` 时带上（`0x2A0` 或 `0x6A0`），输出行写 `SetDisplayConfig(APPLY|SAVE_TO_DATABASE flags=...)`。
  7. APPLY 返回后 1.5 s 与 6 s 各读回一次，每条路径输出一行 `native after (<毫秒> ms):`。源模式宽高、目标有效区与请求的值相等、刷新率相差不超过 1 Hz 时通过，输出 `native: target mode read back as ...`；否则每处不符输出一行 `ERROR: native: read-back ...`，`RESULT` 行写 `failed=yes`，退出码 1。
- 目标模式必须显式提交：路径的缩放值只是意向，系统在源模式与目标模式尺寸不同时才用它，它不能让系统换时序；不提交目标模式时系统按最佳模式选，结果仍是首选时序 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/scaling-the-desktop-image]`。不带 `SDC_ALLOW_CHANGES` 时系统不修改提交的任何字段，无解时返回 `ERROR_BAD_CONFIGURATION`（1610）`[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setdisplayconfig]`。
- 要交的时序：用户态没有接口能列出一个目标的全部时序。脚本内有一张 CTA-861 与 VESA DMT 的标准时序表（640×480@60 到 3840×2160@60，共 21 条），表里有的分辨率与刷新率取表值；表里没有的按当前目标模式的消隐比例估算，`native supply:` 行写明是哪一种。刷新率与行频的分母写 1，行频取像素时钟除以总列数后四舍五入，与 GPU 内核驱动报告目标模式的写法相同。估算的时序一般只有带 `SDC_ALLOW_CHANGES` 才能通过验证 `[推断]`。
- 带 `SDC_ALLOW_CHANGES` 时系统可以修改提交的模式，因此只按读回的结果判断成功与否。读回的目标模式仍是原来的时序时，说明系统没有采用提交的时序：比较 `native before:` 与 `native supply:` 两行的总尺寸、行频与像素时钟，找出不一致的字段。
- 没给 `-Hz` 时，目标的刷新率取 `ChangeDisplaySettingsEx` 之后当前模式的刷新率；读到 0 或 1（硬件缺省）时输出 `ERROR: native: no refresh rate to request` 并失败，改为给出 `-Hz`。
- `ChangeDisplaySettingsEx` 拒绝只换桌面分辨率时（例如目标时序是 1920×1080 而请求的桌面是 3840×2160），带 `-Native` 的运行仍执行第 3 步以后的步骤：源模式与目标模式在同一次 `SetDisplayConfig` 里提交。此时输出一行 `NOTE: native: ChangeDisplaySettingsEx refused the desktop size alone`。
- 桌面旋转 90° 或 270° 时，目标有效区取请求宽高的对换值：桌面是竖的，送给显示器的时序仍是横的。
- 换回首选时序同样加 `-Native`，例如 `-Width 3840 -Height 2160 -Native`。
- 换时序时屏幕按系统切换模式黑一次到两次（改桌面分辨率一次，换目标模式一次），不是脚本绘制的画面。

隔行（`-Interlaced`，只与 `-Native` 合用）：

- `-Hz` 是场频：1080i60 的 60 是每场 60 次。提交的目标模式 `vSyncFreq` 写场频（`60/1`）、`scanLineOrdering` 写 2（隔行上场优先），读回按同一口径核对。
- 预检的 `EnumDisplaySettings` 模式键里刷新率是帧频：系统把隔行模式的 `dmDisplayFrequency` 写成帧频（开发板实测 1080i60 列成 `1920x1080i@30`），所以预检先把场频换算成帧频再找键。场频是偶数整数时帧频为场频的一半；其余场频取最接近的整数 `[推断]`（开发板只见过 1080i60 这一种场频）。1080i50 的键是 `1920x1080i@25`。
- 预检找不到时 `ERROR` 行写出请求的刷新率口径与同宽高的全部键，例如 `ERROR: native: 1920x1080@60 Hz (field rate; the GDI key is @30) is not in the mode list of \\.\DISPLAY10 (... modes with this size: 1920x1080i@30)`。

分别指定源模式与目标模式（`-Target`，与 `-Width -Height` 合用）：

- 用途：`-Native` 的目标模式宽高取自桌面，与源模式必然相同。要把不在协同枚举里的时序显式提交到接 Linkr 的口（源 1280×720、目标 1360×768，读回的刷新率 60.015），用 `-Target <宽>x<高>@<刷新率>`：源模式由 `-Width -Height` 给，目标模式由 `-Target` 给。
- 互斥：`-Target` 与 `-Native`、`-Desktop`、`-Interlaced`、`-Save` 互斥，`-Scaling` 只与 `-Target` 合用；组合不对时退出码 4，`ERROR` 行写出原因。
- 目标时序：请求的宽高与刷新率在标准时序表里时取表值（`1360x768@60` 是 VESA DMT：总尺寸 1792×795、像素时钟 85 500 000），没有时按当前目标模式的消隐比例估算，并写一行 `NOTE`。刷新率的两个分量写像素时钟与总像素数（`1360×768` 是 `85500000/1424640`，即 60.01516 Hz），与驱动报告目标模式的写法一致。
- 路径缩放由 `-Scaling` 给：`identity`（1）、`centered`（2）、`stretched`（3）、`aspect`（4，缺省）。缺省 `aspect` 保持宽高比、画面完整，源与目标尺寸不同时也合法；`identity` 要求两侧尺寸相等（尺寸不等时系统按尺寸不配拒绝），`stretched` 在宽高比不同时使画面变形。
- 步骤与 `-Native` 相同：预检源模式（目标时序可以不在模式表里）、`ChangeDisplaySettingsEx` 改桌面、`QueryDisplayConfig` 取活动路径、在字节上改源模式宽高与目标模式时序、`SDC_VALIDATE`（先不带、再带 `SDC_ALLOW_CHANGES`）、`APPLY`、1.5 s 与 6 s 各读回一次。读回核对源模式宽高、目标有效区、刷新率（相差不超过 1 Hz）、逐行扫描顺序与路径缩放。
- 命令：`pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1280 -Height 720 -Target 1360x768@60`。`target supply:` 一行写出 `sourceMode=1280x720 targetMode=1360x768 total=1792x795 vsync=85500000/1424640 ... scanline=1 scaling=4`；`RESULT` 行的 `after=` 是读回的源模式，`target=` 是读回的目标模式，例如 `target=1360x768@60.015`。

退出码：

| 退出码 | 含义 |
|---|---|
| 0 | 成功。`DISP_CHANGE_RESTART` 也算成功，RESULT 行写 `reboot_required=yes`；`-ListModes` 列出模式也算成功 |
| 1 | 系统拒绝改模式（例如 `DISP_CHANGE_BADMODE`），或这个会话里读不到接在桌面上的适配器，或读不到当前模式（输出 `mode not readable`），或 `-ListModes` 一个模式也读不到，或 `-Native` 的步骤失败（预检不通过、找不到路径、`SetDisplayConfig` 返回非 0、读回的目标模式不是请求的值），或 `-Target` 的步骤失败（源模式预检不通过、找不到路径、`SetDisplayConfig` 返回非 0、读回的源模式、目标模式或缩放不对） |
| 2 | 会话 1 不可用（控制台没人登录、计划任务无法创建、缺管理员），或这台机器不是开发板却要改模式 |
| 3 | `SetCursorPos` 失败 |
| 4 | 用法错误：两种以上形态同时给、`-Width` 与 `-Height` 没成对、`-Rotate` 不是那四个角度、`-Native` 或 `-Save` 没有与 `-Width -Height` 合用、`-Target` 没有与 `-Width -Height` 合用或与 `-Native`/`-Desktop`/`-Interlaced`/`-Save` 合用、`-Scaling` 没有与 `-Target` 合用或不是那四个名字；这类出口也输出 `RESULT` |

## paint-screen.ps1 的用法

在选定的屏幕上开一个无边框、置顶、全屏的窗口，画面只有两种。默认是标记模式，给 `-Color` 时是静止纯色。

| 参数 | 作用 |
|---|---|
| `-Screen <名称>` | 选屏：`primary`、`secondary` 或 `\\.\DISPLAYn`，缺省 `primary`。`secondary` 只在恰好一块非主屏时可用 |
| `-Color RRGGBB` | 整段时间一种颜色，画面不动 |
| `-IntervalMs <毫秒>` | 标记模式的重画周期，缺省 16，下限 10 |
| `-Seconds <秒>` | 总时长，缺省 30 |
| `-ReadyFile <路径>` | 窗口已经以背景色显示在屏上之后写这个文件，内容是 `shown …` 一行；缺省不写 |

- `-Screen` 收三种写法：`primary` 是主屏；`secondary` 是唯一的非主屏，非主屏多于一块时报 `AMBIGUOUS SECONDARY SCREEN` 并退出，避免画错屏；`\\.\DISPLAYn` 按设备名选屏，多台虚拟屏时只有这个写法能选准。
- 设备名不在场、写法无法识别、没有主屏、没有非主屏时，脚本只打印屏幕列表并退出 4，不开窗口。
- 开头一行一块屏：`screen <设备名> primary=<True|False> bounds=(x,y) <宽>x<高>`；选定后输出 `paint screen=<设备名> ...`。
- 标记模式：背景固定 `404040`，边长 32 像素的 `909090` 方块每 96 像素一个排成一列，整列以约 480 像素/秒在屏内往返平移；方块边长只有 32 像素，背景不变，符合[测试画面的防闪烁规则](../../display-safety.md)。
- 窗口第一次显示时就是背景色：句柄建好就 cloak（`DWMWA_CLOAK`），画完第一帧并 `DwmFlush` 后再取消，避免整屏白闪。
- 给 `-ReadyFile` 时，取消 cloak 之后再 `DwmFlush` 一次，屏上已是这块窗口时才写文件。别的进程以它为"盖板已在屏上"的信号：应用验证运行器 `vid-apps.ps1` 的盖板项等到这个文件才启动浏览器，见[应用验证的设计](../../../video/testing/apps/design.md)"盖板"一节。文件写不成时打印 `ready file not written: …`，窗口照常显示。
- 退出码：0 正常；4 选不到屏或 `-Screen` 写法无法识别；5 非主屏多于一块；6 `-Color` 不是 `RRGGBB`。
- 要在控制台用户的会话里运行：窗口画在该会话的窗口站上，从 ssh（会话 0）运行看不见。脚本自己不绕计划任务。

命令（板上，会话 1）：

```
pwsh -NoProfile -File C:\rock5t\tmp\paint-screen.ps1 -Screen primary -Color 808080 -Seconds 40
pwsh -NoProfile -File C:\rock5t\tmp\paint-screen.ps1 -Screen \\.\DISPLAY5 -Color 808080 -Seconds 40
pwsh -NoProfile -File C:\rock5t\tmp\paint-screen.ps1 -Screen \\.\DISPLAY5
```

结果：给 `-Color` 时整块屏是该颜色，`-Seconds` 到了自动关窗；不给 `-Color` 时是深灰背景加一列平移的方块。开头那段里一行一块屏，设备名就是 `-Screen` 的取值；多台虚拟屏时先看这一段再选。

## screen-grab.ps1 的用法

在会话 1 截一块显示器的画面，存成 PNG，报主色与两个占比。脚本只读屏幕：不开窗口、不改模式、不移动光标，不往屏幕上画任何东西。四种形态互斥，一次只给一种。

| 形态 | 作用 |
|---|---|
| `-List` | 列出接在桌面上的每块屏：设备名、位置、大小、显示器名 |
| `-Display <\\.\DISPLAYn>` | 按设备名截这块屏 |
| `-Monitor <名字片段>` | 按显示器名截屏，名字不分大小写 |
| `-SelfTest` | 在内存里造 64×64 位图核对主色与占比，不截屏 |

| 参数 | 作用 |
|---|---|
| `-Name <文件名>` | 文件名，存到 `C:\rock5t\tmp\grab\<文件名>.png`；缺省 `grab-<时分秒>`，同名覆盖 |
| `-Session1`、`-Out <路径>` | 内部开关：计划任务那次用，见下面的“会话 1” |

`-Display` 与 `-Monitor` 是同一件事的两种选法，只能给一个。`-Monitor` 命中 0 块或多块屏都算失败，脚本不猜；`ERROR` 行写出命中了哪几块。

命令（板上，管理员 pwsh 7；经 ssh 也能运行）：

```
pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -List
pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -Display \\.\DISPLAY9 -Name vmon-gray
pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -Monitor "RK3588 VMon 2" -Name vmon2
pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -SelfTest
```

结果：`-List` 每块屏输出两行。第一行例如 `SCREEN \\.\DISPLAY1 primary=1 bounds=(0,0) 1920x1080 monitor='Generic PnP Monitor'`，第二行例如 `CHECK \\.\DISPLAY1 bounds=(0,0) 1920x1080 (from screen) mode=1920x1080@240 orient=0 match=yes`。截屏先输出一行 `INFO session=<会话> dpi=<per-monitor-v2 或 unchanged ...>`，再输出一行 `GRAB`，例如 `GRAB \\.\DISPLAY5 1920x1080 file=C:\rock5t\tmp\grab\vmon-gray.png top=(128,128,128) share=0.9987 near24=1.0000`，末行 `RESULT: OK`。`-List` 与 `-SelfTest` 的末行同样是 `RESULT: OK`，`-SelfTest` 另输出三行 `SELFTEST`。会话 0 经计划任务那次另在 `-- session 1 output --` 之前输出 `session 1 exit <n>` 与 `output kept: <路径>`，末行仍是 `RESULT`。

主色与两个占比的算法与 `linkr-pix.py` 的 `solid` 一致：

- 每通道除以 32，量化成 8 级；三个量化值拼成桶号。
- 取像素最多的桶。像素数相同时取最先出现的桶，与 `Counter.most_common` 的顺序一致。
- 报这个桶里像素逐通道的中位数。像素个数为偶数时取中间两个的平均值，再截断成整数，同 `numpy.median` 加 `int` 的取法。
- `share` 是这个桶的像素占比，`near24` 是与主色每通道相差都不超过 24 的像素占比。两者都是 0～1 的小数，乘 100 就是 `linkr-pix.py` 印的百分比。

虚拟屏的判据写法：在会话 1 运行 `paint-screen.ps1 -Screen <虚拟屏> -Color 808080 -Seconds 40`，期间截同一块屏。`top` 应在 (128,128,128) 附近，`share` 不小于 0.95。PNG 取回电脑后用 `python -I tools\board\linkr-pix.py <PNG> solid` 复核，两边的主色应当一致。

DPI：进程在第一次用 Windows Forms 之前调 `SetProcessDpiAwarenessContext(-4)`，即按显示器感知 v2。这个设置决定 `Screen.Bounds` 与截出来的区域按物理像素算还是按缩放后的坐标算。缩放不是 100% 时，不设它截出的区域是错的。

`CHECK` 行与截屏失败：`CHECK` 把 WinForms 的屏幕边界与 `EnumDisplaySettings` 的当前模式放在一起比，旋转 90/270 时按宽高对换比。`match=no` 说明这次读到的坐标不是物理像素，或者系统正在改拓扑。截屏时 `match=no` 不截，输出 `RESULT: FAILED (screen bounds do not match the display mode)`，退出码 1。`-List` 只报告，不算失败。

会话 1：

- 合成后的桌面只属于控制台会话。ssh 落在会话 0，那里截不到桌面内容。
- 进程在会话 0 且是开发板时，脚本用一次性交互计划任务（principal = 控制台用户、`LogonType Interactive`、不存密码）把本脚本以 `-Session1` 再运行一次。做法同 `display-mode.ps1`。
- 与 `display-mode.ps1` 的一处不同：计划任务直接运行 pwsh，不套一层命令解释器的重定向。子进程用 `-Out` 把每行输出追加进 `C:\rock5t\tmp\screen-grab-<时刻>.txt`，末行补 `SCREENGRAB_EXIT_<n>`。父进程读这个文件，先输出 `session 1 exit <n>` 与 `output kept: <路径>`，再跳过退出码行把子进程的输出原样打印。收尾两行排在子进程输出之前，日志的末行因此是 `RESULT`，判据按末行读。文件留着当证据。
- 子进程带 `-WindowStyle Hidden`。计划任务如果开出一个控制台窗口，那块窗口会出现在截图上。
- 控制台没人登录时输出 `RESULT: FAILED (no console user: ...)`，退出码 2。
- 电脑上没有 `rk3588gpu` 服务时按本机桌面处理；已经在非 0 会话时不再绕计划任务。电脑上只运行 `-List` 与 `-SelfTest`，不截开发电脑的屏幕。

存盘与取回：图片存到板上的 `C:\rock5t\tmp\grab\`，同名文件直接覆盖。取回电脑后与内核日志放在一起，作为上板证据。

退出码：

| 退出码 | 含义 |
|---|---|
| 0 | `-List` 列出成功；截屏并写出 PNG；`-SelfTest` 三个用例都符合 |
| 1 | 找不到或不唯一的目标屏、屏幕边界与模式对不上、截屏或存盘失败、`-SelfTest` 核对不符 |
| 2 | 会话 1 不可用（控制台没人登录、计划任务无法创建、缺管理员） |
| 4 | 用法错误：形态不是恰好一个、`-Display` 与 `-Monitor` 同时给、`-Name` 与 `-List` 或 `-SelfTest` 合用、`-Display` 不是 `\\.\DISPLAYn`、`-Name` 含路径分隔符；这类出口也输出 `RESULT` |

## display-topo.ps1 的用法

`display-topo.ps1` 直接调 `SetDisplayConfig`，只交 GPU 内核驱动的路径。`DisplaySwitch.exe /extend`、`/clone` 不能代替它：它们只套 CCD 数据库里这组显示器已有的记录。开发板实测：这组的“扩展”记录是“目标 1 + 基本显示驱动”，驱动的显示配置接口没被调到，目标 0 也没被选进来。

`-Mode save` 把本驱动当前的活动路径写成 JSON，`-Mode restore` 按这份文件重建路径与模式。适配器按设备路径重新匹配，因此文件可以在重启后使用：LUID 会变，设备路径不变。

脚本按适配器设备路径识别 GPU 内核驱动，缺省匹配 `RKCP3005`（开发板实测：`adapterPath=` 含 `RKCP3005`）。目标号与源号是驱动报告给系统的 id：目标 0 是第一个口，目标 1 是第二个口（开发板实测显示器名 `PX27U Wave`）。驱动报两个源。

打开虚拟模式支持（`PostComp=1`）之后，系统给复制的目标另编号：开发板实测目标 0 在 `QueryDisplayConfig` 里的号是 285212672（0x11000000），它的显示器设备路径仍带 `UID0#`；目标 1 的号不变。脚本按号找不到目标时，再认"号的低 24 位等于目标号、高 8 位不为 0、显示器设备路径带 `UID<目标号>#`"的路径，`rk target` 行尾加 `child=<目标号>`。高 8 位的含义没有查到公开文档，这条规则只以开发板实测为依据 [推断]。

| 模式 | 作用 |
|---|---|
| `-Mode query` | 只读：列出 `QDC_ALL_PATHS` 的路径、驱动每个目标的摘要、数据库当前拓扑与它的路径 |
| `-Mode extend` | 目标 1 接源 0，在 (0,0) 当主屏；目标 0 接源 1，在 (`Width`,0) |
| `-Mode extend -Swap` | 只换源号：目标 1 接源 1，目标 0 接源 0；位置与主屏不变 |
| `-Mode clone` | 源 0 同时接目标 1 与目标 0，都在 (0,0)；两条路径的源模式都是 `-Width`×`-Height`，目标模式按下面的规则交 |
| `-Mode single -Target <0\|1>` | 只交那一个目标，接源 0，在 (0,0) |
| `-Mode save -File <路径>` | 只读：把 `QDC_ONLY_ACTIVE_PATHS` 里本驱动的活动路径按目标写成 JSON |
| `-Mode restore -File <路径>` | 按文件重建路径与模式，`VALIDATE` → `APPLY \| SAVE_TO_DATABASE`，再按文件逐条核对 |
| `-Mode detect` | 照显示设置的"检测"按钮调一次 `D3DKMTPollDisplayChildren`（`hAdapter` 0，标志 `0x1A`：`SynchronousPolling`、`PollAllAdapters`、`PollInterruptible`；依据见[连接变化的测试](../../../display/monitors/connector-change/testing.md#显示设置里的检测按钮)），前后各读一次 `QDC_ONLY_ACTIVE_PATHS`，6 s 后逐条比：每条活动路径的源、位置、模式、旋转与缩放不变，路径不多不少。不交配置 |

| 参数 | 作用 |
|---|---|
| `-Width`、`-Height` | 源模式的宽高，缺省 1920×1080；`extend`、`clone` 与 `single` 都用 |
| `-KeepTargetModes` | 用于 `-Mode clone` 与 `-Mode extend`：每条路径保留当前在用的目标模式，不要求宽高等于 `-Width`×`-Height`；宽高不等时路径缩放写 `-Scaling` 选的那一档。`extend` 不带它时，目标模式不是 `-Width`×`-Height` 的目标交给系统按源模式挑时序，3840×2160 的显示器因此落到 1920×1080。`extend` 带它的效果还没有在开发板上验证 |
| `-Scaling <identity\|centered\|stretched\|aspect>` | 用于 `-Mode clone` 与带 `-KeepTargetModes` 的 `-Mode extend`，缺省 `aspect`（`DISPLAYCONFIG_SCALING_ASPECTRATIOCENTEREDMAX`）；宽高相等的路径仍写 identity（系统对同尺寸只接受它） |
| `-File <路径>` | `save` 与 `restore` 用的 JSON 文件；两者都必须给 |
| `-DryRun` | 只调 VALIDATE，输出要交的配置，不调 APPLY；`save` 时只打印 JSON，不写文件；`detect` 时只读一次活动路径，不调检测 |
| `-Match <正则>` | 识别驱动适配器的正则，对适配器设备路径，缺省 `RKCP3005` |
| `-WaitSec <秒>` | 等会话 1 那次运行完的上限，缺省 60 s |
| `-h` | 打印用法后退出 0 |

命令（板上，管理员 pwsh 7；经 ssh 也能运行）：

```
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode query
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode extend
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode extend -Swap
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode clone
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode clone -Width 1920 -Height 1080 -KeepTargetModes
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode clone -Width 1920 -Height 1080 -KeepTargetModes -Scaling centered
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode single -Target 1
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode save -File C:\rock5t\tmp\topo.json
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode restore -File C:\rock5t\tmp\topo.json
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode detect
pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -h
```

结果：交配置的模式成功时输出 `VERIFY ok`，末行是 `RESULT mode=extend validate=0 apply=0 verify=ok` 一类。`save` 成功时末行是 `RESULT mode=save validate=none apply=none verify=ok`，`restore` 成功时是 `RESULT mode=restore validate=0 apply=0 verify=ok`。`detect` 的末行另带检测调用的返回值，成功时是 `RESULT mode=detect validate=none apply=none verify=ok poll=0x00000000`；电脑上不给 `-DryRun` 时拒绝（退出码 2），不让电脑上的适配器重新检测。

脚本不建窗口，没有可见画面。交配置与恢复时屏幕按系统切换拓扑黑一次，不是脚本绘制的画面。

> 注意：APPLY 带 `SDC_SAVE_TO_DATABASE`，拓扑写进 CCD 数据库。同一组显示器下次出现时，系统按这份记录点亮 `[推断]`。回到只用第二台，运行 `-Mode single -Target 1`。

交配置的规则：

- 只交表里那几条路径。别的适配器（例如基本显示驱动）因此不在活动路径里。
- 路径与模式取自 `QDC_ALL_PATHS`。同一对源与目标有多条路径时，取排在最前的一条。
- 每个源交一份源模式，宽高为 `-Width`×`-Height`，位置为表里的位置。
  - 源正在用（路径带着源模式下标）：改它现有的那份，留下像素格式。
  - 源没在用：新建一份 32 bpp（`DISPLAYCONFIG_PIXELFORMAT_32BPP` `[SDK: um/wingdi.h:2906]`）。输出里这份标 `new: source <n> is not in use`。
- 路径带着目标模式下标（这个目标正在用）：有效大小等于请求的宽高才原样交，否则标 `DISPLAYCONFIG_PATH_MODE_IDX_INVALID` `[SDK: um/wingdi.h:2944]`，由系统按源模式挑。目标正在用时，它的不活动路径也带着这个目标的模式下标（电脑上 `-Mode query -Match VEN_10DE` 的 `path[209]`）。
  - `-Mode clone -KeepTargetModes`：不比宽高，当前目标模式原样交；宽高不等时按 `-Scaling` 填路径的 `scaling` 字段（偏移 44，值 1/2/3/4 = identity/centered/stretched/aspect）`[SDK: um/wingdi.h:2834-2855]`。宽高相等的路径仍交 identity，系统对同尺寸只接受 identity 与 custom。
  - 不带 `-KeepTargetModes` 时与上面相同：宽高不等的目标模式标 INVALID，路径缩放交 identity，由系统按源模式挑。
- 每条路径都含源模式：系统不接受“含目标模式、不含源模式”的路径，VALIDATE 返回 87（`ERROR_INVALID_PARAMETER`）`[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setdisplayconfig]` 的 Remarks。
  - 复制切扩展时，源 1 → 目标 0 就是这种路径：目标 0 在用，源 1 没在用（开发板实测：扩展模式下该路径的 VALIDATE 返回 87）。
  - 电脑上对同形路径只调 VALIDATE：不含源模式时返回 87，含新建的源模式时返回 0（电脑上 VALIDATE 探针，`path[209]`）。
- 复制的两条路径同源，指向同一份源模式：一个源的模式在数组里只能出现一次（同上 learn 页的 Remarks）。
- 起点是扩展、复制还是单台，交法都按上面几条。起点只决定源模式是改现成的还是新建、目标模式交不交。
- 先用 `SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_VALIDATE`（`0x460`）验证，再用 `SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_APPLY | SDC_SAVE_TO_DATABASE`（`0x6A0`）应用 `[SDK: um/wingdi.h:3348-3353]`。这两组标志交单条路径时开发板实测返回 0。
- VALIDATE 返回非 0：退一步再验一次。路径不变，源与目标模式全标 INVALID，不交模式数组，模式与位置由系统按最佳模式补（同上 learn 页 `SDC_TOPOLOGY_SUPPLIED` 一段）。
  - 先输出 `RETRY:` 一行。其后的 `supply` 段是第二次交的配置，末尾有 `supply NOTE: retry: ...`。
  - 第二次仍返回非 0：输出返回码，再输出一遍第二次交的配置，不调 APPLY，也不换别的拓扑。

保存与恢复：

- `save` 读 `QDC_ONLY_ACTIVE_PATHS`，只取本驱动适配器的活动路径，每个目标一项。JSON 记：适配器设备路径、源号、目标号、位置、源模式的宽高与像素格式、目标模式（有效大小、总大小、刷新率、扫描线顺序）、两份 64 字节模式记录的十六进制原文，以及路径的旋转与缩放（`rotation`、`scaling`；没有这两项的旧文件照样能恢复）。`saved`、`computer`、`match` 与 `adapters` 只作记录，`restore` 不依赖它们。
- `save -DryRun` 只打印 JSON，不写文件。写文件时先建父目录，写出后读回逐字段核对，末行的 `verify` 为 `ok` 或 `mismatch`。
- `restore` 按每一项的适配器设备路径找到当前的适配器 LUID，再按源号与目标号找到当前的一条路径作模板（几条时先取源也在这块适配器上的）。文件里记的 LUID 一概不用：重启开发板或重启 GPU 设备之后 LUID 会变。源模式与目标模式以文件里的 64 字节为模板，补上当前 LUID 与文件里的可读字段；文件没有模式字节时取当前路径的同一条模式作模板。模式字节长度是 128 但不是十六进制时拒绝，写出文件、字段与取值。
- 模板路径是现状的，它的旋转、缩放、刷新率与扫描次序不一定配得上文件里的模式（开发板实测 12-24：切片与 GPU 设备重启之后源 1 的 1920x1080 拉伸到目标 0 的 3840x2160，文件要的两条路径在现状里都不活动，原样交 VALIDATE 回 87）。所以旋转取文件的（没有时取现值，现值无效时取不转）；交了目标模式时缩放这样定：源与目标有效区同尺寸（旋转 90/270 时宽高对调再比）交 identity，不同尺寸取文件里不是 identity 的值，没有就取现值里不是 identity 的值，再没有就交 aspect；路径的刷新率与扫描次序填 0，系统用目标模式里的（learn: `DISPLAYCONFIG_PATH_TARGET_INFO`）。`supply path` 行写出模板的原值与交出的值。
- 一个源在模式数组里只能有一份源模式。复制模式的两条路径同源，`restore` 只放一份；文件里同一个源的两项位置或宽高不同时拒绝，不猜。
- `restore` 先输出一遍交之前的活动路径，再用 `VALIDATE` 与 `APPLY | SAVE_TO_DATABASE`。VALIDATE 不过时只退一步再验一次：源模式与位置仍照文件，目标模式全标 INVALID、模式数组只留源模式，目标时序由系统按源模式挑；先输出 `RETRY:` 一行，`supply NOTE: retry: …` 写明。不像扩展、复制那样连源模式与位置都放掉：批末还原要的是桌面布局。APPLY 至多一次。
- `restore` 后在 APPLY 返回 1.5 s 与 6 s 时各重查一次活动路径，按文件逐条核对：目标在不在、接哪个源、位置、源模式宽高与像素格式、目标模式的有效大小、总大小、刷新率与扫描线顺序、同一目标有没有多条活动路径、有没有多出来的路径。一致时输出 `VERIFY ok`，否则输出 `VERIFY mismatch` 与每个问题。
- 文件不存在、不是 JSON、`version` 不是 1、找不到适配器或路径、模式字节不是十六进制时，`restore` 输出原因并以 2 退出，不调 `SetDisplayConfig`。

核对：

- APPLY 返回 0 后 1.5 s 重查活动路径，与表逐条比：目标在不在、接哪个源、位置、交了源模式的宽高、有没有多出来的路径。一致时输出 `VERIFY early ok (1500 ms after APPLY)`，到 APPLY 返回 6 s 时再比一次（`$SettleMs`）：第二台显示器从无信号收到信号约 1.6 s 后可能自己拉低 HPD，被报成断开时系统在 1.5 s 那次核对之后才把它移出拓扑。
- `restore` 另核源模式的像素格式、目标模式的有效大小、总大小、刷新率与扫描线顺序、同一目标的活动路径条数。
- 两次都一致时输出 `VERIFY ok: … 6000 ms after APPLY …`。任一次不一致时输出 `VERIFY mismatch: <n> problem(s)`（6 s 那次另写 `the 1500 ms check was ok: a path left later`），每个问题一行 `VERIFY mismatch: ...`。
- 位置一律按表核。退一步那次没交源模式，宽高由系统挑，不核；`restore` 退一步那次没交目标模式，目标模式不核。

输出（全英文）：

- 调 `SetDisplayConfig` 的行与 VERIFY 行带时刻 `[HH:mm:ss.fff]`，用来对内核日志里的提交行。
- `-Mode query`：`adapter` 行一个适配器一行，带适配器设备路径。`path[i]` 行写源、目标、是否活动、目标是否可用、输出类型、位置、模式，下一行写显示器设备路径。`rk=yes` 标出驱动的路径。`dbTopology=` 与 `db path[i]` 是数据库当前拓扑。`rk target <n>:` 每个目标一行摘要。
- 驱动的路径全列。别的适配器只列活动的或目标可用的路径，其余按适配器记一行 `not listed`：虚拟显示器一类的适配器每个源配每个目标都有一条路径，电脑上一个适配器有 100 条。
- 交配置的模式：`plan:` 行写计划；`-- active paths before --` 段是改之前的活动路径；`supply path[i]`、`supply mode[i]` 是要交的路径与模式；之后是 VALIDATE 与 APPLY 的返回码（退一步时中间多一行 `RETRY:`、一段 `supply` 与第二次 VALIDATE）、`-- active paths after --` 段、数据库当前拓扑与 VERIFY 行。
- `save`：`save: <n> active path(s) on adapter <LUID> (<设备路径>)`，每个目标一行 `save path: source ... -> target ...`，之后是 `wrote <文件> (<字节数>, <n> path(s))` 与 `VERIFY ok`。`-DryRun` 时打印 `DRYRUN: the file was not written; the JSON follows` 与 JSON。
- `restore`：`restore: file <文件>`、每个目标一行 `restore path: ...`、`supply` 段、两次 `SetDisplayConfig` 的返回码、`-- active paths after --` 段、数据库当前拓扑与 `VERIFY` 行。
- 末行是 `RESULT mode=<模式> validate=<返回码> apply=<返回码> verify=<ok|mismatch|skipped>`。没调到的返回码写 `none`。退一步再验过时，`validate` 写两次的返回码，逗号隔开，例如 `validate=87,0`。`mode` 取 `query`、`extend`、`extend-swap`、`clone`、`single-target0`、`single-target1`、`save`、`restore`。

会话 1：

- `SetDisplayConfig` 只接受控制台会话，从 ssh（会话 0）调用返回 5（`ERROR_ACCESS_DENIED`）。
- 做法同 `display-mode.ps1`：开发板上从会话 0 运行时，脚本建一次性交互计划任务，以 `-Session1` 再运行一次。退出码从 `DISPLAYTOPO_EXIT_<n>` 行取回，最后再输出一遍里面那次的 `RESULT` 行。查询、保存与恢复也经过这条路：显示配置按会话各自一份。
- 输出文件留在 `C:\rock5t\tmp\display-topo-<时刻>.txt`，与内核日志一起取回当证据。
- 电脑上没有 `rk3588gpu` 服务，只允许 `-Mode query`、`-Mode save` 与 `-DryRun`：APPLY 与 `restore` 会改掉电脑正在用的拓扑。电脑上找不到驱动的适配器时，`query` 与 `save` 输出 `NOTE: no RKCP3005 adapter ...` 并以 0 退出（两者只读）；`save` 写一份路径为空的 JSON。`extend`、`clone`、`single` 与不带 `-DryRun` 的 `restore` 以 2 退出。

退出码：

| 退出码 | 含义 |
|---|---|
| 0 | `-Mode query` 或 `-Mode save` 成功；`VERIFY ok`；或 `-DryRun` 的 VALIDATE 返回 0 |
| 1 | `QueryDisplayConfig` 或 `SetDisplayConfig` 返回非 0；或脚本异常，输出 `ERROR: ... (line N)` |
| 2 | 找不到驱动的适配器或要交的路径；会话 1 不可用；`-File` 不存在、不是 JSON 或版本不对；电脑上要 APPLY 或 `restore` |
| 3 | `VERIFY mismatch` |
| 4 | 用法错误：模式无法识别、`single` 没给 `-Target`、`-Target` 或 `-Swap` 用在别的模式、`save`/`restore` 没给 `-File`、`-File` 用在别的模式、`save`/`restore` 给了 `-Width`/`-Height`、宽高越界；这类出口也输出 `RESULT` |

## display-route.ps1 的用法

两个 HDMI 口各接哪台显示器不固定。开发板判据不写死接法：先运行本脚本，从读数认出 Pixio（报 HDR 的那台），再推出后面步骤与判据要用的目标号、口号、源号、GDI 设备名、显示器序号与寄存器地址。脚本只读，在控制台会话里运行（advcolor、`QueryDisplayConfig` 与 `EnumDisplayMonitors` 读的是交互桌面），只支持 pwsh 7。驱动包把它复制到包根，判据里写 `{pkg}\display-route.ps1`。

```powershell
pwsh -NoProfile -File C:\rock5t\tmp\display-route.ps1
```

读数来源，都以子进程运行同目录的脚本：

| 读数 | 来源 |
|---|---|
| 每个目标的显示器名与 `color2` 一行（`hdrSupported` 等） | `advcolor.ps1` |
| 每条活动路径的 GDI 设备名与目标号 | `display-mode.ps1 -Query` |
| 驱动的每口记录（源与桌面窗口） | `gpudiag.ps1 disp` |
| 有活动路径的每个目标最后一条 `link info` 行 | 内核日志，先读轮转出的 `.log.1`，再读当前文件 |
| 显示器序号（从 1 数，与 `d3d11probe -display` 同一次序）与左上角坐标 | `EnumDisplayMonitors` |

- `link info` 行只取现在有活动路径的目标。原因：显示器关掉或拔掉之后，日志里仍留着它早先那一行（例如 `hdr yes`），不能拿来认现在接着的显示器。
- 固定的对应：HDMI 目标号就是口号；口 0 用视频端口 VP2，口 1 用 VP1；VP 的 `DSP_CTRL` 在 `0xFDD90C00 + 0x100 × VP`；CLUSTER0～3 的窗口块在 `0xFDD91000 + 0x200 × n`，`WIN_CTRL0` 在块首，`AFBCD_CTRL` 在块内 `0x6C`。依据是驱动 `dispout_regs.h` 的 `RKG_DISP_VRR_TARGET_VP`、`RKG_DISP_VOP2_VP_BASE` 与 `dispout_calc.c` 的 `RkgDispLayerWin` 一表。

输出（英文，一行一条）：

| 行 | 内容 |
|---|---|
| `ADV target <T>: …` | advcolor 的目标行，加前缀 |
| `ADV <T> color2: …` | 该目标的 `color2` 行 |
| `KLOG <行>` | 有活动路径的每个目标最后一条 `link info` 行，从 `disp.vidpn:` 起 |
| `ROUTE target=<T> port=<P> source=<S> vp=<V> gdi=<G> display=<I> pos=<X>,<Y> desktop=<窗口> dsp_ctrl=<地址> win_ctrl0=<地址> afbcd_ctrl=<地址> monitor="<名>"` | 每个 HDMI 目标一行；取不到的字段写 `n/a` |
| `ROUTE-NOTE <说明>` | 某一项读数取不到的原因 |

退出码：0 表示至少写出一行 `ROUTE`；1 表示一行也没有。

判据的认法：Pixio 是 `ADV <T> color2:` 行里 `hdrSupported=1` 的目标，或 `KLOG` 行里 `hdr yes` 的目标。两种读数都有而不一致时判 INVALID，并引出两种读数的原文；一种也没有（Pixio 关着或没接）时，依赖 Pixio 的切片在前提一步判 INVALID 或 SKIP，写出读到了什么、缺了什么，不判 FAIL。写法见[即插即用判据的写法](../../board/criteria.md)。开发板实测的一组输出：

```
ROUTE target=0 port=0 source=1 vp=2 gdi=\\.\DISPLAY143 display=2 pos=1920,0 desktop=CLUSTER2 dsp_ctrl=0xFDD90E00 win_ctrl0=0xFDD91400 afbcd_ctrl=0xFDD9146C monitor="PX27U Wave"
ROUTE target=1 port=1 source=0 vp=1 gdi=\\.\DISPLAY142 display=1 pos=0,0 desktop=CLUSTER1 dsp_ctrl=0xFDD90D00 win_ctrl0=0xFDD91200 afbcd_ctrl=0xFDD9126C monitor="Linkr 1080P60"
```

## advcolor.ps1 的用法

列出每个显示目标的高级颜色状态；给 `-Set` 或 `-Wcg` 时按 `-Target` 指定的目标打开或关闭 HDR 或广色域。不给这两个参数时只读：只调 `QueryDisplayConfig` 与 `DisplayConfigGetDeviceInfo`，不调 `DisplayConfigSetDeviceInfo`、不调 `SetDisplayConfig`、不写注册表，输出与加设置参数之前逐字相同。给 `-Set` 或 `-Wcg` 时调 `DisplayConfigSetDeviceInfo` 改系统显示设置，会改变屏幕显示，只在开发板上用。`-h` 写明参数、互斥关系与这条告诫。

| 参数 | 作用 |
|---|---|
| `-Set on\|off` | 打开或关闭该目标的 HDR。Windows 11 先发 `SET_HDR_STATE`（类型 16）；系统回"不支持"的几个 Win32 码时改发 `SET_ADVANCED_COLOR_STATE`（类型 10） |
| `-Wcg on\|off` | 打开或关闭该目标的广色域，发 `SET_WCG_STATE`（类型 17） |
| `-Target N` | 目标号，来自 `QueryDisplayConfig` 列出的目标；用 `-Set` 或 `-Wcg` 时必给 |

`-Set` 与 `-Wcg` 互斥，同时给是用法错误；只给 `-Target` 不给两者时仍是只读。三种设置结构都是 `DISPLAYCONFIG_DEVICE_INFO_HEADER` 20 字节加一个 `UINT32`，`bit0` 是开关值，分别对应 `DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE`、`DISPLAYCONFIG_SET_HDR_STATE` 与 `DISPLAYCONFIG_SET_WCG_STATE` `[SDK: um/wingdi.h:3188-3201、:3243-3271]`。类型 16 的回退码是 `ERROR_INVALID_FUNCTION`（1）、`ERROR_NOT_SUPPORTED`（50）与 `ERROR_INVALID_PARAMETER`（87）`[SDK: um/winerror.h]`；别的非 0 返回码是真实失败，不回退，照实打印。

命令（板上，管理员 pwsh 7）：

```
pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1
pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -h
pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -Set on -Target 1
pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -Set off -Target 1
pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -Wcg on -Target 1
```

只读时每个目标读两份结构，字段照 SDK 的 `wingdi.h`：

| 类型 | 结构 | 读什么 |
|---|---|---|
| 9 | `DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO`（32 字节） | `advancedColorSupported`、`advancedColorEnabled`、`wideColorEnforced`、`advancedColorForceDisabled`、`colorEncoding`、`bitsPerColorChannel` |
| 15 | `DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2`（36 字节，Windows 11） | `advancedColorSupported`、`advancedColorActive`、`advancedColorLimitedByPolicy`、`highDynamicRangeSupported`、`highDynamicRangeUserEnabled`、`wideColorSupported`、`wideColorUserEnabled`、`colorEncoding`、`bitsPerColorChannel`、`activeColorMode` |

输出全英文，一行一个字段。只读样例（电脑上的读数，不是开发板）：

```
advcolor: read-only; no SET_ADVANCED_COLOR_STATE, no SetDisplayConfig, no registry write
session 1 windows_11=yes
target 4352: adapter=00000000:000140FE active=yes available=yes monitor="AK269"
  color1: size 32 supported=1 enabled=0 wideColorEnforced=0 forceDisabled=0 colorEncoding=RGB(0) bitsPerColorChannel=8
  color2: size 36 supported=1 active=0 limitedByPolicy=0 hdrSupported=1 hdrUserEnabled=0 wideColorSupported=1 wideColorUserEnabled=0 colorEncoding=RGB(0) bitsPerColorChannel=8 activeColorMode=SDR(0)
RESULT targets=1 color1_ok=1 color2_ok=1 failed=0
```

给 `-Set` 或 `-Wcg` 时，先打每笔设置的一行英文（`SET type=<类型> target=<目标号> rc=<返回码>`），类型 16 回退时多打一行类型 10；之后再读一遍该目标并打与只读同格式的读数行，末行 `RESULT`。`-Set` 与 `-Wcg` 的输出行走同一个格式，口径相同。设置的读数看 `activeColorMode`（0 = SDR、1 = WCG、2 = HDR）与 `wideColorUserEnabled`、`highDynamicRangeUserEnabled`：`-Set on` 后 `activeColorMode` 应为 2，`-Wcg on` 后应为 1 且 `wideColorUserEnabled` 为 1；关掉后回到 SDR `[推断]`。

- 目标来自 `QDC_ALL_PATHS`：只列可用（路径的 `targetAvailable`）或活动（`DISPLAYCONFIG_PATH_ACTIVE`）的目标，同一目标的多条路径去重。不可用的目标不读，避免对不存在输出打印一串 `rc=31`。
- `-Target` 的目标号不在列出的目标里时是用法错误，不发设置请求。
- `monitor` 是目标名的友好名，按 UTF-16 从结构偏移 36 解出 64 个 WCHAR，在第一个 NUL 处截断，读不到写 `-`。`colorEncoding` 按 `DISPLAYCONFIG_COLOR_ENCODING` 打名（`RGB`、`YCBCR444`、`YCBCR422`、`YCBCR420`、`INTENSITY`），`activeColorMode` 按 `DISPLAYCONFIG_ADVANCED_COLOR_MODE` 打名（`SDR`、`WCG`、`HDR`）；不认识的取值打 `UNKNOWN(0x…)`，括号里是原值。
- 只读时 `ssh`（会话 0）也能运行。会话 0 没有可见的显示目标时输出 `ERROR: no display target is listed in this session …` 并退 2，改在控制台会话运行。
- 电脑上没有 `rk3588gpu` 服务时仍然读本机的显示器；`windows_11` 按操作系统版本（`Build` 不小于 22000）判，Windows 11 才读类型 15。
- 驱动在开关 `HdrCaps` 为 1（缺省）时报的 `HdrARGB10ScanoutSupport` 与 `Hdr10MetadataSupport` 是声明；系统是否接受、`highDynamicRangeSupported` 是否为 1，由本脚本的读数回答。判读与上板步骤见 [HDR10 信令](../../../display/hdr/hdr10-signaling/README.md)。

退出码：

| 退出码 | 含义 |
|---|---|
| 0 | 所有目标的两份结构都读到（Windows 10 只有类型 9），或设置成功且指定目标重读成功 |
| 1 | `GetDisplayConfigBufferSizes` 或 `QueryDisplayConfig` 返回非 0 |
| 2 | 这个会话里没有可用或活动的显示目标 |
| 3 | 有目标的 `DisplayConfigGetDeviceInfo` 读失败，返回码写在那一行 |
| 4 | 用法错误：`-Set` 与 `-Wcg` 同时给、开关值不是 `on`/`off`、用设置参数却没给 `-Target`、目标号不在拓扑里 |
| 5 | `DisplayConfigSetDeviceInfo` 最终返回非 0（类型 16 回退后按最后一笔判） |

## ddcci.ps1 的用法

对每台显示器只读查询一次 DDC/CI 能力串与 VCP 0x10（亮度），不设任何 VCP，不建窗口，没有可见画面。经 dxva2 的显示器配置接口：`GetNumberOfPhysicalMonitorsFromHMONITOR`、`GetPhysicalMonitorsFromHMONITOR`、`GetCapabilitiesStringLength`、`CapabilitiesRequestAndCapabilitiesReply`、`GetVCPFeatureAndVCPFeatureReply`、`DestroyPhysicalMonitors`；HMONITOR 由 user32 的 `EnumDisplayMonitors` 取得。只读：不调 `SetVCPFeature`、不改显示模式、不写注册表。

| 参数 | 作用 |
|---|---|
| `-h` | 打印帮助后退出 0，不调用显示器配置接口 |
| `-WaitSec <秒>` | 等会话 1 那次运行完的上限，缺省 30 s |

```
pwsh -NoProfile -File C:\rock5t\tmp\ddcci.ps1
pwsh -NoProfile -File C:\rock5t\tmp\ddcci.ps1 -h
```

每台显示器一行英文：显示器名、能力串长度与前 60 个字符（读失败时写 Win32 错误码）、VCP 0x10 的当前值与最大值（读失败时写 Win32 错误码）；末行 `RESULT`。能力串以 `(` 开头表示该显示器支持 DDC/CI。样例：

```
session 1 hmonitors=2
monitor "Pixio PX277": caps_len=214 caps="(prot(monitor)type(lcd)model(...)" vcp10_current=50 vcp10_max=100
monitor "DELL U2415": caps_error=31 vcp10_error=31
RESULT monitors=2 caps_ok=1 vcp_ok=1 failed=2
```

- 能力串长度是 `GetCapabilitiesStringLength` 给的字符数（含结尾 NUL）；`caps` 去掉结尾 NUL 后取前 60 个字符，换行、制表与控制字符换成空格，双引号换成单引号，保证一台显示器只占一行。
- 会话 1：`GetPhysicalMonitorsFromHMONITOR` 只对调用进程所在会话的显示器有效。进程在会话 0 且是开发板时，脚本按 `display-mode.ps1` 的做法建一次性交互计划任务（principal = 控制台用户、`LogonType Interactive`、不存密码），把本脚本以 `-Session1` 再运行一次，输出写文件后原样打印，退出码从 `DDCCI_EXIT_<n>` 行取回。控制台没人登录时退 2。
- 电脑上没有 `rk3588gpu` 服务时直接读本机会话的显示器。
- 脚本不在 `tools\build.ps1` 的板脚本打包清单里，上板前手工复制到 `C:\rock5t\tmp\`。
- 判读与上板步骤见 [DDC/CI 的测试](../../../display/monitors/ddc-ci/testing.md)。

退出码：

| 退出码 | 含义 |
|---|---|
| 0 | 每台显示器的能力串与 VCP 0x10 都读到 |
| 1 | `EnumDisplayMonitors` 失败 |
| 2 | 这个会话里没有显示器，或会话 1 不可用（控制台没人登录、计划任务建不起来、缺管理员） |
| 3 | 有显示器的能力串或 VCP 0x10 读失败（错误码写在那一行） |
| 4 | 用法错误（`-WaitSec` 小于 1） |

## hiber-diag.ps1 的用法

只读收集本板休眠相关的事实，用来分清“休眠映像没写完”与“恢复被拒”。收集项：`powercfg /a`、`HibernateEnabled` 与 `HiberbootEnabled`、`Kernel-Boot` 16/20/27/29、`Kernel-Power` 40/41/42/107/109、`Power-Troubleshooter` 1、`volmgr` 46、`bcdedit /enum {current}` 的恢复对象。

```
pwsh -NoProfile -File C:\rock5t\tmp\hiber-diag.ps1
pwsh -NoProfile -File C:\rock5t\tmp\hiber-diag.ps1 -Since "<时刻>"
```

| 参数 | 作用 |
|---|---|
| `-Since <时刻>` | 只过滤事件日志；`powercfg`、注册表与 BCD 仍读当前状态。时刻按本机区域格式解析 |

- 每项一行 `HIBER <key>=<value>`，全英文，末行是 `HIBER verdict=...`。
- 判读四种：`image-not-written`、`resume-failed status=…`、`resumed`、`unknown`。规则见[休眠平台前提的测试文档](../../../kmd/hibernate/platform/testing.md)。
- `Kernel-Power` 41 单独给出 `sleep_in_progress` 与 `checkpoint`：5 表示掉电时在去 S4 的转换中 `[SDK: km/wdm.h:11062][推断]`。
- 只调用只读命令：`powercfg /a`、注册表读、`Get-WinEvent`、`bcdedit /enum`。不调用开休眠、改启动项或写注册表的命令。
- 退出码：0 正常；2 是 `-Since` 解析失败，只输出 `HIBER error=bad-since ...`。
- 非管理员运行时 `bcd_status=unavailable`，三个 BCD 字段写 `unavailable`；板上用管理员运行。
- 驱动包根带这份脚本（出包时从 `tools/board/` 复制），休眠模块的开发板切片从包根运行它。
- 上板步骤见[休眠平台前提的测试文档](../../../kmd/hibernate/platform/testing.md)。

## hot-update-check.ps1 的用法

一次不重启系统的驱动包升级之后，核对设备状态与版本（前一态从 resident 安装日志取）、`oem*.inf`、驱动日志的交回与泄漏行、dwm 进程里的本包 D3D 用户态驱动实体，以及 DWM 是否有帧呈现。每项一行英文 `HOTUPD <key>=<value>`，末行 `RESULT pass=<n> fail=<n>`。

脚本随驱动包进包根，`install-resident.ps1` 第 7 步把它拷到 `C:\rock5t\gpu\tools\`。

```
pwsh -NoProfile -File C:\rock5t\gpu\tools\hot-update-check.ps1 -InstallLog C:\rock5t\gpu\logs\resident-<时间>.log -Package C:\rock5t\drivers\rk3588gpu\<版本>
pwsh -NoProfile -File C:\rock5t\gpu\tools\hot-update-check.ps1 -InstallLog C:\rock5t\gpu\logs\resident-<时间>.log -Loop 10
pwsh -NoProfile -File C:\rock5t\gpu\tools\hot-update-check.ps1 -DryRun
```

| 参数 | 作用 |
|---|---|
| `-Package <目录>` | 给生成驱动包目录时，升级后的版本要与包 INF 的 `DriverVer` 相等；不给时版本不判。包根没有 INF 时读 `wddm\rk3588gpu.inf`，其次按路径顺序读任意 `*.inf` |
| `-InstallLog <文件>` | 这次升级的 resident 日志。`before.state`、`before.version`、`before.inf` 取它里面装之前的那一条设备状态行；没给时自动取最新的 `resident-*.log`；给其它安装日志或取不到时写 `unknown` 和原因 |
| `-Since <分钟>` | 没有可用安装标记时，日志窗口按时间取：从最后一行往前这么多分钟。缺省回到最后一段停止与启动，见下 |
| `-Loop <N>` | 每 20 s 重启一次设备，共 N 轮，每轮记 `\Memory\Pool Nonpaged Bytes` |
| `-InstanceId <设备>` | 缺省 `ACPI\RKCP3005\0`；mcdm 变体换成它的设备实例 |
| `-LogWaitSec <秒>` | 等驱动落盘的上限，缺省 8 s |
| `-LoopGapSec <秒>` | 轮间隔，缺省 20 s；比 20 小也按 20 s 运行，防闪烁的下限 |
| `-DryRun` | 只列出要读什么、判什么，不读设备也不读日志 |

- 判据：`after.state` 是 `OK` 且问题码 0、`after.inf` 是 `oem<n>.inf`、`kernel.handback` 有正常交回或按设计的双口拒绝、四类失败行为 0、`kernel.stop-summary` 的扫描块与显示上下文两个计数为 0、`kernel.start-device` 至少一条、`dwm.umd` 里本包 `DriverStore` 目录的 `rk3588gpu_umd_arm64.dll` 已在。各项的含义见[热更新流程与检查](../../../install/hot-update/procedure/README.md)。
- `install-resident.ps1` 在 add-driver 前记下内核日志长度与 NTFS File ID，并在 resident 日志写 `klog mark <字节长度> <File ID>`。给 `-InstallLog` 后，检查脚本从该标记读到日志尾，覆盖其间每一段停止与启动；交回行出现在任何一段都可判。当前日志 ID 与标记相同时从该长度读；`.log.1` ID 匹配时先读其标记长度以后的部分，再接当前日志全文。两个 ID 都不匹配表示轮转超过一次，标记不可用。
- 标记读不到或已不匹配时退回旧窗口，并把具体原因写在 `kernel.window`。旧窗口缺省从尾部回溯到最后一段停止与启动；起点是最后一次 `stop device:` 之前那条 `start device: OK (` 的下一行。给 `-Since <分钟>` 时仅在没有可用标记时按日志行首秒数取。
- `kernel.standby-not-confirmed` 只接受 `port 1 standby still NOT confirmed after the second close`。这一行表示两次都没读到待机回执。
- 复制模式下第二个口本来就在待机，驱动写的 `port 1 was already in standby before the close` 不算失败。
- 第一次关没回执、再关一次读到时驱动写 `port 1 standby was not confirmed by the close`，只记个数。
- `kernel.stop-summary` 的第三个计数 `port 1 standby unconfirmed` 只记录。第一次关没回执就加一，再关一次读到仍然释放，不是泄漏。
- 某一轮两个非分页池计数器都读不到时，`loop.<轮>` 写 `n/a`。该轮不参与走势判断。一轮都没读到时不判。
- 目录判据按本包目录：本包 `DriverStore` 目录的 `rk3588gpu_umd_arm64.dll` 在 dwm 里即通过。别的目录的同名实体每目录一行 `dwm.pinned`，只记录、不判：实体把自己钉在进程里，重启 dwm 才换掉（开发板实测：两个目录的副本同时加载时，旧目录那一份保持钉住）。
- 包目录由 `DEVPKEY_Device_DriverInfPath` 的 `oem<n>.inf` 到 `Get-WindowsDriver -Online` 里查。读不到时只判形状（`DriverStore\FileRepository\rk3588gpu(-mcdm).inf_arm64_<哈希>`），值里写明。
- 正常交回行的格式是 `disp.post: stop+release: target <入参> -> keep port <保留口> (<规则>)`。两个口都连接且驱动写 `keep port none (both ports are lit;...)` 时按设计拒绝，判通过并写明 `StopDevice` 清理两个口；其它 `keep port none (` 与旧串 `is not the POST display` 判失败。没有拒绝行且没有交回调用计数时记 `INFO`；回调已调用但没有正常交回或设计拒绝时判失败。
- `dwm.presents`：会话 0 的检查脚本先用 `gpudiag disp` 读 `present calls`，再通过一次性交互计划任务在会话 1 开一个置顶窗口；客户区 256×256，屏幕坐标 (64,64)，纯 `0x404040`，无文字、图形与动画，保持 3 秒后关闭。窗口关闭并等 1 秒后再读；读数增长大于 0 通过。gpudiag 读不到或会话 1 任务无法启动时写 `n/a` 与原因，不判失败。计划任务用控制台用户与 `LogonType Interactive`，运行后注销。
- 判据写成纯函数（包括 `Get-HotUpdPresentCalls`、`Get-HotUpdInstallMark`、`Get-HotUpdMarkReadPlan`、`Get-HotUpdKernelChecks` 等），电脑上的单测用开发板实测原文输入给它们。
- 退出码：0 = fail 为 0；1 = 有失败项；2 = `-Loop` 或 `-Since` 给负数。
- 每轮重启让设备停一次起一次，画面黑约 2 s。轮间隔 20 s 保证 1 s 内的亮暗变化不超三次。

## 会话 1 常驻代理

`lc-agent.ps1` 是开发板会话 1 的常驻代理，由 `lc-agent-run.ps1 -Action ensure` 以控制台用户、`Highest` 令牌注册的计划任务启动。判据运行器的会话 1 步骤先经 `lc-agent-run.ps1 -Action run` 投递给它（一步约一秒），代理不在时退回一次性计划任务（一步约 48 秒），并写一行 `s1: agent not running (<原因>), fell back to a scheduled task`。

- 代理启动后第一件事是写 `C:\rock5t\tmp\lc\alive.txt`，其中 `phase` 写走到哪一步（`start`、`ready`、`step`、`stop`）。代理的日志在 `C:\rock5t\tmp\lc\agent.log`（启动、每步的 rc 与毫秒、退出；超过 1 MB 滚成 `agent.log.1`）。
- 代理不在时查原因：`pwsh -NoProfile -File C:\rock5t\tmp\lc\lc-agent-run.ps1 -Action ensure` 的输出一行写全任务状态、`LastTaskResult` 与 `alive.txt` 的读数。
- `lc-agent-run.ps1` 在投递前删掉上一次的输出文件；代理截获的输出不是空白时追加在文件末尾，空白时不动文件。

## 依赖与被依赖

- 依赖：板上 pwsh 7 与管理员的会话；会话 1 要有控制台用户登录。
- 依赖：改模式要有显示路径。`GpuDisplay` 打开时第一个口由 GPU 内核驱动扫描。
- 依赖：旋转能不能生效取决于显示路径报的旋转支持位，见[屏幕旋转](../../../display/topology/rotation/README.md)。
- 被依赖：[屏幕旋转](../../../display/topology/rotation/testing.md)的上板步骤运行 `-Rotate` 与 `-Query`。
- 被依赖：[硬件光标](../../../display/scanout/cursor/README.md)的判据用 `-CursorTo` 把光标移到四角。
- 依赖：`display-topo.ps1` 要 GPU 内核驱动报出两个目标；没接第二个口时源 1 没有路径。
- 被依赖：第二个口的上板判据“两个目标扩展”“一个源接两个目标复制”运行 `display-topo.ps1 -Mode extend`、`-Mode clone`。复制的进入条件见[复制模式](../../../display/hdmi/clone-mode/README.md)。
- 依赖：`display-route.ps1` 运行同目录的 `advcolor.ps1`、`display-mode.ps1` 与 `gpudiag.ps1`，读内核日志。
- 被依赖：[HDR10 信令](../../../display/hdr/hdr10-signaling/README.md)、[输出位深与抖动](../../../display/color/deep-color/README.md)与 [YUV 平面](../../../display/mpo/yuv-planes/README.md)的切片先运行 `display-route.ps1` 认出 Pixio。
- 被依赖：[HDR10 信令](../../../display/hdr/hdr10-signaling/README.md)的能力探测判据运行 `advcolor.ps1`，读系统如何识别驱动报的 HDR 能力位；打开与关闭 HDR、广色域的步骤用 `-Set` 与 `-Wcg`，再按读数判。
- 被依赖：[DDC/CI 与 I2C 接口](../../../display/monitors/ddc-ci/README.md)的开发板判据第 8 步运行 `ddcci.ps1`，读每台显示器的能力串与 VCP 0x10。
- 被依赖：[回归测试脚本](../../board/regression/reference.md)的判据运行器 `board-run.ps1 -Run` 经 `board-agent.ps1` 操作开发板。

## 验证记录

开发板上的验证记录见 [testing.md](testing.md)。

## 本目录文件

- `README.md`：本文件，写职责、边界、各脚本的用法与依赖。
- `reference.md`：`board-agent.ps1` 的动作、输出行与步骤的合成。
- `testing.md`：电脑上的自测覆盖与开发板上的验证记录。板上脚本在 `tools/board/`，会话 1 运行器在 `tools/x8-run1.ps1`。
