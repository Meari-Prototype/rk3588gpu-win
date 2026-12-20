# capture-check.ps1：按场景启动一个已登记的测试程序，再在另一个进程里用 capprobe 截屏，汇总每个截法一行结论。
# 用途：截屏与录屏要在各种翻页状态下截到画面（桌面上没有测试程序、直接翻转、多平面叠加、YUV 叠加、
#   独占全屏、解码交换链）。同一个场景换几种截法各跑一次，脚本把场景程序与 capprobe 组合起来，收集
#   两者的输出、驱动日志与内核日志增量，给出场景 × 截法的结论。
# 为什么要在会话 1 跑两次：可见画面与截屏都只属于控制台会话，ssh 落在会话 0。做法照 screen-grab.ps1
#   的 Invoke-InSession1：建一次性交互计划任务，把本脚本以 -Session1 再跑一遍，子进程把每行输出追加进
#   -OutFile 指定的文件，结束时补一行 CAPCHECK_EXIT_<n>，父进程读这个文件并原样打印。
#   子进程带 -WindowStyle Hidden，计划任务若开出控制台窗口，截图上会多一个黑框。
#   计划任务以 RunLevel Highest 运行（控制台用户的管理员令牌）：子进程每个截法都读内核日志增量，而内核日志目录
#   C:\rock5t\gpu\logs 只给 SYSTEM 与 Administrators（安装脚本 install-gpu.ps1 的 Set-GpuLogDirAcl），受限令牌连
#   Test-Path 都被拒绝访问。开发板的其它控制台步骤同样以 RunLevel Highest 的计划任务运行。
# 补救：脚本里任何没有被就地处理的终止错误都由文件靠前的 trap 接住，写出错误文本、出错位置与调用链（ERROR 行）和
#   RESULT … exit=2；-Session1 那次另补 CAPCHECK_EXIT_2。原因：子进程的标准错误只进计划任务的隐藏窗口，不写进
#   -OutFile 就看不到。会话 0 一侧仍拿不到退出码时（子进程崩溃、在脚本开始之前失败或被停掉），写一行原因：输出文件
#   在哪、任务最后的状态与任务计划程序记下的结果码。
# 本脚本只启动已登记的场景程序（docs/testing/board/graphics-probes/README.md 的可见模式），自己不建窗口、
#   不画任何东西，因此不涉及防闪烁规则。
# 场景与截法同一次只开一个：两种截法同时打开会互相干扰桌面复制与 Windows.Graphics.Capture 的帧。
# 桌面上没有测试程序时（desktop 场景）不启动任何程序，只截桌面。
# 判读规则由 capprobe 给出（mesa/tests/capprobe/ 的 cap_judge.h）；本脚本解析它的汇总行。
# 一处加严：fsfront 的画面是整屏底色（26,26,31，与其它场景的底色相同）、没有方块，capprobe 用 -expect none
#   只判帧数与黑帧，截到别的画面也判通过。本脚本另读每帧 CAPFRAME 行的 bg（底色像素占区域的百分比），
#   每一帧都不低于 90 才算截到场景；90 取 capprobe 判 app 帧的底色占比门槛（区域减去方块外接框的 90%，
#   整屏无方块时就是整个区域）。
# 一处放宽：desktop 场景用 dda 或 wgc 截法、capprobe 判失败且原因是帧数不足（too few frames，含 0 帧）时，
#   判 SKIP、reason=no desktop update，不算失败。
#   理由：桌面复制与 Windows.Graphics.Capture 都只在桌面画面更新时产生新帧，静止桌面上帧数不足是正常现象；
#   desktop 场景本来就不判颜色，只判帧数与黑帧。gdi 不放宽：BitBlt 每次调用都得到一帧，0 帧说明截屏本身有问题。
#   其它场景帧数不足仍按失败处理，因为场景程序在动，帧数不足说明截屏没截到。
#   放宽只认帧数不足这一个原因，黑帧不在放宽之列：desktop 场景用 dda 截到黑帧仍判 FAIL。capprobe 的判定次序
#   是先帧数后黑帧，帧数不足且含黑帧的输出只有 too few frames，按上面的放宽判 SKIP、黑帧不再上报；
#   该情形只作对照，不能当作桌面黑帧的判据。
#   接口不可用（会话不可见、桌面复制不可用等）时 capprobe 自己给出 SKIP 并以 2 退出，不受这条放宽影响。
# 一处环境判定：每个场景 × 截法启动场景程序之前取一次前台窗口（GetForegroundWindow），写一行 CAPFG
#   （句柄、进程号、进程名、类名、标题）。前台窗口分四类：none 没有前台窗口；shell 桌面与任务栏；
#   self 属于本脚本进程或它的祖先进程（运行本脚本的终端）；other 其余的顶层窗口。
#   整屏场景（dflip、fsfront，场景表的 NeedsForeground）遇到 other 时不启动场景程序、不截屏，判
#   SKIP reason=foreground window blocks the scene (<前台窗口>)。
#   理由：开发板实测，桌面上开着系统的设置窗口与任务栏快捷面板时，fsfront 的 SetFullscreenState(TRUE) 返回
#   0x887a0022（DXGI_ERROR_NOT_CURRENTLY_AVAILABLE）、请求没有到驱动，dflip 的窗口被盖住、dda 截到的帧全是
#   other；清空桌面后两个场景都通过。这是运行环境不符，与驱动无关，照 desktop 场景帧数不足的做法判 SKIP 并写出
#   是哪个窗口，不记成失败。计划任务启动的场景程序自己拿不到前台，不能靠它把别的窗口挤开。
#   self 不拦：按 SetForegroundWindow 的文档，前台进程启动的进程可以把自己的窗口设为前台 [网页:
#   https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setforegroundwindow]；终端窗口的进程
#   不在本脚本的祖先链上时（例如终端由系统代为托管）归 other [推断]。
#   mpo、mpoyuv、dswap 三个场景的窗口是置顶的 960×540 小窗，没有实测到被前台窗口妨碍，只写 CAPFG 行，不拦。
#   场景程序在截屏之前退出时，原因行带上退出码、场景输出里最后一条 ERROR 行与启动之前的前台窗口。
# 截法八种，可以一起写在 -Method 里：dda、wgc、gdi 是三种截屏；wb 是画面回读（capprobe 经 Escape 0xE10 从
#   VOP2 的写回通道取一帧判画面，不建窗口、不画东西）；rec-sw-cpu、rec-sw-gpu、rec-hw、rec-hw-gpu 是四种录屏
#   （capprobe 用 Windows.Graphics.Capture 取帧、Sink Writer 编 H.264 写 MP4、Source Reader 读回，判首末帧与逐帧
#   计数）。四种录屏组合的编码器、输入与设备管理器不同，见 mesa\tests\capprobe\cap_rec.c 的文件头。
# 新截法的 capprobe 参数：
#   wb       -method wb -display <选中显示器的序号> -expect <场景的期望>，判读区域与三种截屏相同（场景表的
#            Region 是 center 时加 -region 给正中 960×540）。mpoyuv 场景另加
#            -expect motion -count 12 -every 1000 -center（连拍 12 帧、每 1000 毫秒一帧，判"先动后停"并要求
#            方块在判读区域正中）；hdr10 场景加 -expect hdr10 -count 3 -every 1000。其它场景是 -expect scene。
#   rec-*    -method rec -seconds 10，加各自的 -encoder、-manager、-input（见 $RecSpecs），都加 -enum -apprec，
#            即录 10 秒、录后列出系统枚举到的 H.264 编码器并读一次系统录制状态（两行只记录，不改汇总结论）。
# -NonPrimary：选"不是主屏的那一台"显示器，恰好一台时才运行，否则以 4 退出并写出 CAPMON 显示器表。
#   hdr10、mpoyuv 配 wb 时它与 -Display N 二选一：Pixio 是另一台，主屏是 Linkr，切片不假定接法。
# 新截法的结论同样一行 CAPCHECK，判读取 capprobe 的 TEST 行（wb 是 TEST cap_wb，录屏是 TEST cap_rec_<组合>）；
#   rec-hw 的 SKIP 原样记为 SKIP。CAPCHECK 行之外，capprobe 的 capprobe wb …、REC …、REC-ENUM …、REC-APPREC …
#   行原样转出并加前缀 CAPOUT，供切片判据取（例如 capprobe wb display 行的 target/port、REC encoder 行的友好名）。
# -SelfTest 用的 capprobe 输出段与一段 -dswap 的 marker 行写在本文件末尾的 here-string 里，
#   不另外建夹具文件；它不启动任何程序，在电脑上直接运行。
# 程序的路径：探针目录（-ProbeDir，缺省为脚本所在目录）按板上布局放探针，ARM64 的直接在目录根，
#   x64 的在 probe-x64\ 下，因此场景程序是 <ProbeDir>\d3d11probe.exe，
#   capprobe 按 -Arch 取 <ProbeDir>\capprobe.exe 或 <ProbeDir>\probe-x64\capprobe.exe。
# 板上摆放：驱动包根带着本脚本、d3d11probe.exe、capprobe.exe、probe-x64\capprobe.exe 与 lib\kernel-faults.ps1
#   （tools\build.ps1），从包根运行时按缺省全部找得到，截屏与录屏模块的三个截屏切片就这样调用。把脚本单独
#   复制到别处时，把包根的 d3d11probe.exe、capprobe.exe 与 probe-x64\ 一并复制到脚本所在目录（或把 -ProbeDir 指向
#   包根）；只复制脚本时按缺省找不到探针，以 4 退出并报 capprobe not found。
#   内核日志的判法库 kernel-faults.ps1 放在脚本所在目录的 lib\ 下（从包根的 lib\ 或仓库的 tools\lib\ 复制），
#   -SelfTest 同样要它；缺了以 4 退出并报 kernel-faults.ps1 not found。
# 用法（板上，管理员 pwsh 7：会话 0 要它建计划任务，在会话 1 的终端里直接运行时要它读内核日志，不是管理员时
#   以 2 退出；经 ssh 也能跑；下面的例子把脚本放在板上 C:\rock5t\tmp\ 下，从驱动包根运行同样可以）：
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene mpo -Method dda,wgc,gdi
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene desktop -Method wgc -Arch x64
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene dflip -Method dda -SceneEnv RK_UMD_AFBC_PRIMARY=0 -Dump
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene hdr10 -Method wb -NonPrimary
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene mpoyuv -Method wb -NonPrimary
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene dflip -Method rec-sw-cpu,rec-sw-gpu,rec-hw
#   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -SelfTest
# 两个对照用的选项：
#   -SceneEnv NAME=VALUE[,NAME=VALUE...]：只给场景程序设环境变量（例如用户态驱动的开关），capprobe 不带。
#     脚本在启动场景程序前设进自身的环境，场景程序继承后立即恢复原值。值里不能有逗号；值为空等于删除该变量。
#   -Dump：给 capprobe 加 -dump <Out>\cap-<截法>，每种判读结果的第一帧存成 PNG，用来看截到的是什么画面。
#     录屏（rec-*）不加：capprobe 的 rec 方式不收 -dump。
# 输出（全英文）：每个截法一行 CAPCHECK，另有 CAPMON（显示器）、CAPFG（启动场景之前的前台窗口）、CAPRUN（两个进程的退出码）、
#   CAPSLICE（dswap 的方块位置比对）、CAPLOG（日志增量计数；scene_umd_lines 是截屏期间场景进程写的用户态日志
#   行数，整段存进 -Out 目录的 umd-<截法>-scene-d3d10umd-<进程号>.txt）、CAPOUT（wb 与 rec-* 时转出的 capprobe
#   行）；末行 RESULT。
# 退出码：0 = 全部通过或跳过；1 = 有失败；2 = 会话 1 不可用（控制台没人登录、计划任务建不起来、缺管理员）
#   或脚本因未处理的错误停下（ERROR 行写出原因）；4 = 用法错误（含程序文件不存在）。
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
    [ValidateSet('desktop', 'dflip', 'mpo', 'mpoyuv', 'hdr10', 'fsfront', 'dswap')]
    [string]$Scene = 'desktop',
    [string]$Method = 'dda,wgc,gdi',
    [ValidateSet('arm64', 'x64')]
    [string]$Arch = 'arm64',
    [ValidateRange(0, 16)]
    [int]$Display = 0,
    [switch]$NonPrimary,
    [string]$Out = '',
    [string]$ProbeDir = $PSScriptRoot,
    [string[]]$SceneEnv = @(),
    [switch]$Dump,
    [switch]$SelfTest,
    [switch]$Session1,
    [string]$OutFile = ''
)
$ErrorActionPreference = 'Stop'
# 修绿规则要求 PowerShell 保持严格模式：读没有赋过值的变量、取不存在的属性与越界的下标都报错，而不是悄悄得到 $null。
# 只在开发板上走到的几处按它改过：任务状态经 Get-TaskState 取（任务不在时得 $null，不对 $null 取 .State），
# 内核问题的三个总数逐项累加（没有日志增量时 Measure-Object 不输出对象，取 .Sum 会报错）。
Set-StrictMode -Version 3.0
# 选中的显示器与场景程序的显示器序号：正常运行时由选显示器一步赋值；自测（Invoke-SelfTest）先存旧值再临时改写，
# 严格模式下读没赋过值的变量会报错，所以在这里先给初值。
$script:Mon = $null
$script:SceneDisplay = 0
# 系统与 PowerShell 的错误文本、出错位置按英文资源取：这些文字会写进输出，经 ssh 传回的中文会成为乱码。
# 只改界面语言，数字与日期的格式仍按当前区域。
[Globalization.CultureInfo]::CurrentUICulture = [Globalization.CultureInfo]::GetCultureInfo('en-US')
$BoardKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$TempDir = 'C:\rock5t\tmp'
# 两个内核日志都取增量：GPU 日志里有页错误与超时恢复，显示日志里有送帧与核对行。
$KernelLogs = @(
    'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
    'C:\rock5t\gpu\logs\rk3588disp-kernel.log'
)
# 用户态驱动日志的位置，见 docs/d3d-umd/loading/README.md：每个进程一份 d3d10umd-<进程号>.log。
$UmdPattern = 'd3d10umd-*.log'
# 收集用户态日志时保留的行。场景程序与 capprobe 的日志里，拒绝与失败的上下文都在这些行上。
$UmdLinePattern = 'FAILED|REJECT|skipped|OpenResource #|not selected|QueryScanoutCaps|PrepareScanoutTransformation|PresentMultiplaneOverlay #'
# dswap 的方块横坐标与画面里的方块位置比对的容差（像素）。
$SliceTol = 4
$Utf8 = [Text.UTF8Encoding]::new($false)
$script:LogFile = $OutFile

# ---- 场景表 -----------------------------------------------------------------------------------------------------------
# 每个场景写六项：场景程序的参数（不含 -display）、判读区域（whole = 整个显示器，center = 正中 960×540）、
# capprobe 的 -expect 与 -minframes、截取秒数与取帧间隔、等场景就绪的方式。
# 区域与画面见 docs/testing/board/graphics-probes/README.md 的可见模式各节与 -dswap 一节。
# 等场景就绪：Line 等某一行出现（那一行之后的画面才是要截的段），Delay 固定等若干秒让窗口起来。
#   Line 只在场景程序还在运行时算数（Wait-SceneLine）；截屏结束时场景程序已经退出的，这一行改判
#   FAIL reason=scene exited during the capture（Resolve-SceneAlive）。两条都是为了不把场景退出之后截到的
#   桌面当成场景的截屏结果。"截屏结束"是 capprobe 的取帧循环结束（Wait-CaptureEnd、Resolve-SceneGone）：
#   三种截屏看 `capprobe capture ends` 一行，录屏（rec-*）看 `REC stage=capture|write` 一行；之后的拆会话、释放、
#   Finalize、读回 MP4 与判首末帧都不看屏幕。wb 与没有打出这一行的 capprobe（旧版或取帧之前已失败）按它退出时判。
# 秒数的来由：
#   dflip   第 2 段在正中盖一个小窗，小窗段的帧不判，截屏要整段落在第 1 段之内。第 1 段用 -seconds 加长到
#           12 秒，截 6 秒、每 100 ms 取一帧，与 mpo 相同（开发板实测 mpo 的 dda 这样截到 23 帧）；余下
#           6 秒留给 capprobe 启动、建设备与建截屏会话（开发板实测超过 1 秒）。capprobe 的 -seconds 从取
#           第一帧之前起算，不含这段准备时间。缺省的 2 秒第 1 段在开发板上不够：建会话就用掉 1 秒以上，
#           余下的时间 dda、gdi 每帧 0.1～0.25 秒，取不满 10 帧。
#   fsfront 整屏静止纯色，画面里没有方块，capprobe 用 -expect none 只判帧数与黑帧，本脚本再按 MinBg
#           判每帧的底色占比（见文件头的加严说明）。场景程序带 -hold 12：交第一帧之后在独占全屏里保持
#           12 秒，每 100 ms 交一帧同色画面；等保持段的行出现后截 6 秒、每 100 ms 取一帧、至少 10 帧，
#           与 dflip 相同，余下 6 秒留给 capprobe 的准备时间。截屏只落在保持段里：保持段之后程序退出全屏、
#           换一条 FLIP_DISCARD 交换链再进全屏，这些过渡期间桌面复制按文档返回 DXGI_ERROR_ACCESS_LOST，
#           屏幕 DC 可能取到过渡中的画面（开发板实测：不保持时 gdi 在截屏开始后约 0.2 秒取到一帧全黑，
#           时刻与程序退出全屏、换交换链的那一步相合，其余帧都是底色）。
#           要 d3d11probe 1.54 或更高；更早的版本不认 -fsfront -hold，报用法错退出，
#           这一行判 FAIL reason=scene exited before the capture。
#   NeedsForeground 整屏场景：前台是别的顶层窗口时不运行，判 SKIP（见文件头的环境判定）。
#   mpo、mpoyuv、dswap 各 12 秒（mpo、mpoyuv 移动 6 秒加静止 6 秒，dswap 交 12 秒），等 2 秒后截 6 秒。
#   desktop 没有场景程序，截 3 秒；静止桌面上 dda 与 wgc 都可能一帧都取不到（见文件头的放宽说明）。
# 画面（P0 见 docs/testing/display-safety.md，都不闪烁）：
#   dflip   盖住主屏的无边框深灰窗口，一个 48×48 青绿方块水平平移；第 2 段在正中盖一个 320×200 深灰小窗
#           2 秒后撤掉。画面程序的参数见 Args；配录屏时改 RecArgs，移动段加长到 20 秒。
#   hdr10   盖满所选显示器的无边框 HDR 窗口：深灰底（约 10 cd/m2）上一排四个 200×200 灰块（约
#           100、200、400、600 cd/m2，按 ST2084 编码），静止 20 秒，无移动、无换色。
#   mpoyuv  Pixio 正中 960×540 的深灰窗口，一个 48×48 青绿方块平移后静止。配画面回读（wb）时场景程序的
#           参数改 WbArgs：显式写 -fmt nv12 -cs 8，平移 4 秒、静止 40 秒（秒数的来由见 Test-WbMotionPlan）。
# 每个场景另有两项按截法选的场景程序参数：
#   WbArgs   截法是 wb 时用的参数（缺省用 Args）。
#   RecArgs  截法是 rec-* 时用的参数（缺省用 Args）。
# wb 截法的判读期望：WbExpect 是 -expect 的取值（缺省 scene），WbExtra 是另加的 capprobe 参数。
$SceneTable = @{
    desktop = @{ Args = @(); Region = 'whole'; Expect = 'none'; MinFrames = 10; Seconds = 3; Every = 100; Wait = 'none'; WaitSec = 0 }
    dflip   = @{ Args = @('-dflip', '-seconds', '12'); Region = 'whole'; Expect = 'scene'; MinFrames = 10; Seconds = 6; Every = 100
        Wait = 'line'; Pattern = 'dflip: seg1 app window only'; WaitSec = 20; NeedsForeground = $true
        RecArgs = @('-dflip', '-seconds', '20') }
    mpo     = @{ Args = @('-mpo', '-seconds', '6', '-hold', '6'); Region = 'center'; Expect = 'scene'; MinFrames = 10
        Seconds = 6; Every = 100; Wait = 'delay'; WaitSec = 2 }
    mpoyuv  = @{ Args = @('-mpoyuv', '-seconds', '6', '-hold', '6'); Region = 'center'; Expect = 'scene'; MinFrames = 10
        Seconds = 6; Every = 100; Wait = 'delay'; WaitSec = 2
        WbArgs = @('-mpoyuv', '-fmt', 'nv12', '-cs', '8', '-seconds', '4', '-hold', '40')
        WbExpect = 'motion'; WbExtra = @('-count', '12', '-every', '1000', '-center') }
    hdr10   = @{ Args = @('-hdr10', '-hold', '20'); Region = 'whole'; Expect = 'none'; MinFrames = 10; Seconds = 6
        Every = 100; Wait = 'line'; Pattern = 'hdr10: static picture'; WaitSec = 20
        WbExpect = 'hdr10'; WbExtra = @('-count', '3', '-every', '1000') }
    fsfront = @{ Args = @('-fsfront', '-hold', '12'); Region = 'whole'; Expect = 'none'; MinFrames = 10; Seconds = 6
        Every = 100; Wait = 'line'; Pattern = 'fsfront: hold in fullscreen'; WaitSec = 20; MinBg = 90
        NeedsForeground = $true }
    dswap   = @{ Args = @('-dswap', '-seconds', '12'); Region = 'center'; Expect = 'scene'; MinFrames = 10
        Seconds = 6; Every = 100; Wait = 'delay'; WaitSec = 2 }
}
# 这两个场景的程序只开在主显示器上，给 -display 会用法错。
$PrimaryOnlyScenes = @('dflip', 'fsfront')
# 这四个场景的程序认 -display；capprobe 也认（rec-* 不传 -display，只录主屏）。
$DisplayScenes = @('mpo', 'mpoyuv', 'hdr10', 'dswap')
# 七种截法与各自的 capprobe 参数。rec-* 的三项：编码器、设备管理器、输入。
$MethodNames = @('dda', 'wgc', 'gdi', 'wb', 'rec-sw-cpu', 'rec-sw-gpu', 'rec-hw', 'rec-hw-gpu')
$RecSpecs = @{
    'rec-sw-cpu' = @{ Encoder = 'sw'; Manager = 'none'; Input = 'cpu' }   # 系统软件编码器，系统内存的 NV12
    'rec-sw-gpu' = @{ Encoder = 'sw'; Manager = 'd3d11'; Input = 'gpu' }  # WGC 纹理作 RGB32 输入，Sink Writer 插入的视频处理器换色
    'rec-hw'     = @{ Encoder = 'hw'; Manager = 'd3d12'; Input = 'cpu' }  # 本项目的 Microsoft AVC DX12 Encoder HMFT
    # 硬件变换开关 + D3D11 设备管理器 + RGB32 的 GPU 输入：Sink Writer 插入视频处理器、选本项目的 HMFT，走 HMFT 的 D3D11 输入路径
    'rec-hw-gpu' = @{ Encoder = 'hw'; Manager = 'd3d11'; Input = 'gpu' }
}

# ---- 输出与用法 -------------------------------------------------------------------------------------------------------
# 走宿主输出，不进管道：本脚本的函数要返回结论对象与退出码，日志行混进返回值会把判断搞乱（照 screen-grab.ps1）。
# -Session1 那次同时追加进 -Out 文件：计划任务收不到 stdout，文件是唯一的通道。
function Say([string]$s) {
    Write-Host $s
    if ($script:LogFile) { [IO.File]::AppendAllText($script:LogFile, "$s`r`n", $Utf8) }
}
# -Session1 那次的结束行：会话 0 按 -OutFile 里的 CAPCHECK_EXIT_<n> 取退出码，见不到这一行就只能报 exit ?。
# 正常结束、用法错误与未处理的错误三种出口都写它；不是 -Session1 时不写。
function Write-ExitLine([int]$Code) {
    if ($Session1 -and $script:LogFile) { [IO.File]::AppendAllText($script:LogFile, "CAPCHECK_EXIT_$Code`r`n", $Utf8) }
}
# 用法错误也打 RESULT：其它出口都有这一行，缺了它时看日志的人分不清是"没跑起来"还是"参数给错"。
function Fail-Usage([string]$Why) {
    Say "ERROR: $Why"
    Say "RESULT pass=0 fail=0 skip=0 exit=4"
    Write-ExitLine 4
    exit 4
}
# 一段错误文字写成一行：换行并成空格，非 ASCII 字符换成 ?（经 ssh 传回会成乱码）。
function ConvertTo-AsciiLine([string]$Text) {
    return (($Text -replace '\s*\r?\n\s*', ' ') -replace '[^\x20-\x7E]', '?').Trim()
}
# 补救：没有被就地处理的终止错误写成几行 ERROR，再写 RESULT … exit=2，返回 2。第一行是异常类型与错误文本，
# 其后是出错的脚本位置（InvocationInfo.PositionMessage，三行：文件与行列、那一行代码、标出的范围）与调用链
# （ScriptStackTrace，每层一段，最多 8 层），看日志的人不用复现就知道停在哪个函数的哪一步。
function Write-StopReport($ErrorRecord) {
    $ex = $ErrorRecord.Exception
    Say ("ERROR: capture-check stopped on an unhandled error ({0}): {1}" -f $ex.GetType().FullName, (ConvertTo-AsciiLine $ex.Message))
    foreach ($l in ("$($ErrorRecord.InvocationInfo.PositionMessage)" -split "`r?`n")) {
        if ($l.Trim()) { Say ("ERROR:   {0}" -f (ConvertTo-AsciiLine $l)) }
    }
    $stack = @(("$($ErrorRecord.ScriptStackTrace)" -split "`r?`n") | Where-Object { $_.Trim() } | Select-Object -First 8)
    if ($stack.Count) { Say ("ERROR:   stack: {0}" -f (ConvertTo-AsciiLine ($stack -join ' | '))) }
    Say 'RESULT pass=0 fail=0 skip=0 exit=2'
    return 2
}
# 补救的入口：本脚本任何没有被就地处理的终止错误（含 $ErrorActionPreference = 'Stop' 升级来的错误）都到这里。
# 函数里的 try/catch 先处理，处理不了的才到这一层。-Session1 那次另补 CAPCHECK_EXIT_2，会话 0 据此取到退出码，
# 原样打印上面几行。
trap {
    $rc = Write-StopReport $_
    Write-ExitLine $rc
    exit $rc
}
# 内核日志里页错误与超时恢复的判法与 d9-apps.ps1、d11-apps.ps1、d12-apps.ps1、x8-run.ps1 共用 kernel-faults.ps1：
# 板上在脚本所在目录的 lib\ 下（驱动包里是 <包根>\lib\），仓库里在 tools\lib\。找不到时按用法错误退出。
$KernelFaultsLib = @((Join-Path $PSScriptRoot 'lib\kernel-faults.ps1'), (Join-Path $PSScriptRoot '..\lib\kernel-faults.ps1'))
$KernelFaultsFound = @($KernelFaultsLib | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf })
if (-not $KernelFaultsFound.Count) {
    Fail-Usage ("kernel-faults.ps1 not found, tried: {0} (copy tools\lib\kernel-faults.ps1 to lib\ next to this script)" -f
        ($KernelFaultsLib -join ', '))
}
. $KernelFaultsFound[0]

# ---- 显示器枚举 -------------------------------------------------------------------------------------------------------
# 场景程序与 capprobe 都按 EnumDisplayMonitors 的顺序给显示器编号，区域也要按同一块屏算，因此本脚本用同一个调用。
# EnumDisplayMonitors 与截屏的坐标都按进程的 DPI 感知算：不是按显示器感知时，缩放不是 100% 的屏上读到的是
# 缩放过的坐标，算出来的正中区域与探针判读的区域就对不上。取不到时照常继续，把结果写进 CAPMON 行。
if (-not ('CapCheckNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class CapCheckNative {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    public struct MONITORINFO {
        public int cbSize;
        public RECT rcMonitor;
        public RECT rcWork;
        public uint dwFlags;
    }

    public delegate bool MonitorEnumProc(IntPtr hMonitor, IntPtr hdc, ref RECT lprc, IntPtr data);

    [DllImport("user32.dll")]
    public static extern bool EnumDisplayMonitors(IntPtr hdc, IntPtr lprc, MonitorEnumProc cb, IntPtr data);

    [DllImport("user32.dll")]
    public static extern bool GetMonitorInfo(IntPtr hMonitor, ref MONITORINFO mi);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    public static extern IntPtr GetShellWindow();

    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr hwnd, System.Text.StringBuilder text, int max);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr hwnd, System.Text.StringBuilder text, int max);

    // 前台窗口的 { 句柄, 进程号, 是否系统外壳的桌面窗口, 类名, 标题 }；没有前台窗口时句柄为 0，其余为空。
    public static object[] GetForeground() {
        IntPtr h = GetForegroundWindow();
        if (h == IntPtr.Zero) return new object[] { 0L, 0, false, "", "" };
        uint pid = 0;
        GetWindowThreadProcessId(h, out pid);
        var cls = new System.Text.StringBuilder(256);
        GetClassNameW(h, cls, cls.Capacity);
        var title = new System.Text.StringBuilder(256);
        GetWindowTextW(h, title, title.Capacity);
        return new object[] { h.ToInt64(), (int)pid, h == GetShellWindow(), cls.ToString(), title.ToString() };
    }

    // 返回每一项 { left, top, right, bottom, primary }，顺序与 EnumDisplayMonitors 的回调顺序相同。
    public static int[][] GetMonitors() {
        var list = new System.Collections.Generic.List<int[]>();
        MonitorEnumProc cb = delegate(IntPtr hMonitor, IntPtr hdc, ref RECT rc, IntPtr data) {
            MONITORINFO mi = new MONITORINFO();
            mi.cbSize = Marshal.SizeOf(typeof(MONITORINFO));
            if (GetMonitorInfo(hMonitor, ref mi)) {
                int primary = ((mi.dwFlags & 1) != 0) ? 1 : 0;
                list.Add(new int[] { mi.rcMonitor.Left, mi.rcMonitor.Top, mi.rcMonitor.Right, mi.rcMonitor.Bottom, primary });
            }
            return true;
        };
        EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, cb, IntPtr.Zero);
        return list.ToArray();
    }
}
'@
}
$script:DpiText = 'n/a'
try {
    if ([CapCheckNative]::SetProcessDpiAwarenessContext([IntPtr](-4))) {
        $script:DpiText = 'per-monitor-v2'
    } else {
        $script:DpiText = "unchanged (error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
    }
} catch {
    $script:DpiText = 'n/a'
}

function Get-Monitors {
    $list = @()
    $i = 0
    foreach ($a in [CapCheckNative]::GetMonitors()) {
        $i++
        $list += [pscustomobject]@{
            Index = $i; Left = $a[0]; Top = $a[1]; Right = $a[2]; Bottom = $a[3]
            Width = $a[2] - $a[0]; Height = $a[3] - $a[1]; Primary = ($a[4] -ne 0)
        }
    }
    return , $list
}
# -Display 为 0 时取主显示器，与两个程序的缺省相同；序号按 EnumDisplayMonitors 的顺序，从 1 数。
function Select-Monitor($Monitors, [int]$Index) {
    if ($Index -ge 1) {
        if ($Index -gt $Monitors.Count) { return $null }
        return $Monitors[$Index - 1]
    }
    foreach ($m in $Monitors) { if ($m.Primary) { return $m } }
    return $Monitors[0]
}
# 正中 960×540：窗口客户区是 960×540，开在显示器正中，所以判读区域也从正中算。两个方向都整除取整，
# 区域落在窗口内（窗口与区域差 0 像素时也成立）。
function Get-CenterRegion($Mon) {
    $w = [Math]::Min(960, $Mon.Width)
    $h = [Math]::Min(540, $Mon.Height)
    [pscustomobject]@{
        X = $Mon.Left + [int][Math]::Floor(($Mon.Width - $w) / 2)
        Y = $Mon.Top + [int][Math]::Floor(($Mon.Height - $h) / 2)
        W = $w
        H = $h
    }
}

# ---- 前台窗口 ---------------------------------------------------------------------------------------------------------
# 外壳的桌面与任务栏的窗口类名。前台落在 explorer 的这些窗口上时桌面是空的，不妨碍场景。
$ShellClasses = @('Progman', 'WorkerW', 'Shell_TrayWnd', 'Shell_SecondaryTrayWnd')
# 日志行经 ssh 传回，非 ASCII 字符会成乱码：换成 ?，并限长。双引号换成单引号，标题两侧的引号才不会被打断。
function ConvertTo-LogText([string]$Text, [int]$Max) {
    $t = ($Text -replace '[^\x20-\x7E]', '?') -replace '"', "'"
    if ($t.Length -gt $Max) { $t = $t.Substring(0, $Max) + '...' }
    return $t
}
# 异常的 HRESULT 写成 hr=0x<8 位十六进制>。HResult 是有符号 32 位整数，失败码都是负数：直接按 8 位十六进制格式化即得
# 补码的十六进制；先转 [uint32] 会对负数抛出，catch 块里的这一抛会把已经接住的错误变成未处理的终止错误。
function Format-HResult($Exception) {
    return ('hr=0x{0:X8}' -f [int]$Exception.HResult)
}
# 取当前的前台窗口。取不到（调用抛出）时 Error 写 HRESULT，由调用处按 unknown 记录，不拦场景。
function Get-ForegroundInfo {
    $info = [pscustomobject]@{ Hwnd = [long]0; ProcessId = 0; Process = ''; Class = ''; Title = ''; IsShell = $false; Error = '' }
    try {
        $a = [CapCheckNative]::GetForeground()
        $info.Hwnd = [long]$a[0]
        $info.ProcessId = [int]$a[1]
        $info.IsShell = [bool]$a[2]
        $info.Class = [string]$a[3]
        $info.Title = [string]$a[4]
    } catch {
        $info.Error = Format-HResult $_.Exception
        return $info
    }
    # 进程可能在两次调用之间退出，或属于本进程无权查询的会话：进程名留空，进程号照写。
    if ($info.ProcessId) {
        try { $info.Process = (Get-Process -Id $info.ProcessId -ErrorAction Stop).ProcessName } catch { }
    }
    return $info
}
# 本脚本进程与它的祖先进程的进程号，用来认出"前台窗口是运行本脚本的终端"。向上最多走 16 层；
# 遇到 explorer 即停、不计入：从开始菜单或桌面启动的终端以 explorer 为祖先，而 explorer 的普通窗口
# （文件资源管理器）照样会盖住场景。父进程已退出、进程号被别的进程重用时会多认一个进程，这种情形不处理。
function Get-SelfPids {
    $ids = @([int]$PID)
    try {
        $parent = @{}
        $name = @{}
        foreach ($p in Get-CimInstance -ClassName Win32_Process -Property ProcessId, ParentProcessId, Name `
                -OperationTimeoutSec 10 -ErrorAction Stop) {
            $parent[[int]$p.ProcessId] = [int]$p.ParentProcessId
            $name[[int]$p.ProcessId] = [string]$p.Name
        }
        $cur = [int]$PID
        for ($i = 0; $i -lt 16; $i++) {
            if (-not $parent.ContainsKey($cur)) { break }
            $cur = $parent[$cur]
            if ($cur -le 4 -or $ids -contains $cur -or -not $name.ContainsKey($cur)) { break }
            if ($name[$cur] -ieq 'explorer.exe') { break }
            $ids += $cur
        }
    } catch { }
    return , $ids
}
# 前台窗口归类，判定次序：取不到 unknown；没有前台窗口 none；外壳的桌面与任务栏 shell；本脚本或祖先进程的
# 窗口 self；其余 other。只有 other 妨碍整屏场景，理由见文件头的环境判定。
function Resolve-ForegroundKind($Info, [int[]]$SelfPids) {
    if ($Info.Error) { return 'unknown' }
    if ($Info.Hwnd -eq 0) { return 'none' }
    if ($Info.IsShell -or ($Info.Process -ieq 'explorer' -and $ShellClasses -contains $Info.Class)) { return 'shell' }
    if ($SelfPids -contains $Info.ProcessId) { return 'self' }
    return 'other'
}
# 前台窗口写成一段文字，CAPFG 行与原因行共用。
function Format-Foreground($Info, [string]$Kind) {
    if ($Kind -eq 'unknown') { return "kind=unknown ($($Info.Error))" }
    if ($Kind -eq 'none') { return 'kind=none' }
    $proc = if ($Info.Process) { ConvertTo-LogText $Info.Process 40 } else { '?' }
    return ('kind={0} hwnd=0x{1:X} pid={2} process={3} class={4} title="{5}"' -f $Kind, $Info.Hwnd, $Info.ProcessId, $proc,
        (ConvertTo-LogText $Info.Class 60), (ConvertTo-LogText $Info.Title 60))
}
# 场景输出里最后一条 ERROR 行（d3d11probe 失败退出前写的那一句）；没有时返回空串。
function Get-SceneErrorLine([string]$Text) {
    $all = [regex]::Matches("$Text", '(?m)^ERROR:\s*([^\r\n]*)')
    if (-not $all.Count) { return '' }
    return (ConvertTo-LogText $all[$all.Count - 1].Groups[1].Value.Trim() 200)
}
# 场景程序在截屏之前退出时的原因：退出码、场景自己报的错与启动之前的前台窗口。
function Get-EarlyExitReason($SceneExit, [string]$ErrorLine, [string]$ForegroundText) {
    $parts = @("exit $SceneExit")
    if ($ErrorLine) { $parts += "scene error: $ErrorLine" }
    if ($ForegroundText) { $parts += "foreground before the scene: $ForegroundText" }
    return ('scene exited before the capture ({0})' -f ($parts -join '; '))
}

# ---- 解析 -------------------------------------------------------------------------------------------------------------
# 读 capprobe 的汇总行。三种截屏是 `TEST cap_<截法> PASS|FAIL|SKIP frames=<n> app=<n> black=<n> stale=<n>
#   other=<n> timeouts=<n> lost=<n> reason=<文本>`；画面回读是 `TEST cap_wb … frames=<n> judged=<n> reason=…`；
#   录屏是 `TEST cap_rec_<组合> … written=<n> readback=<n> [judged=<n> app=<n> black=<n> stale=<n> other=<n>] …`
#   （方括号里的四个计数是 capprobe 判读跑过之后写的，与它的 `REC frames` 行同源同值）。字段按名字取，
#   缺的记 0，reason 取到行尾。没有 TEST 行时按失败处理并写出原因——那时通常是探针没跑起来或提前退出。
# 计数到 CAPCHECK 行上的映射：截屏的 app/black/stale/other 照原样；wb 的 frames 是取帧数、app 是判过的帧数
#   （capprobe 的 judged）；录屏的 frames 是判过的读回帧数、app 是其中探针画面的帧数，black/stale/other
#   照原样——与截屏、画面回读同一个口径，录屏那一行不再拿读回样本数当 app（包 30.26.1215 以前录屏的
#   app 取的是 readback，于是 `REC frames app=116 … other=15` 与 `CAPCHECK app=131 … other=0` 同一件事
#   两个数，判读只看得见帧数、看不见画面）。录屏的 TEST 行没有那几个计数（探针在判读之前退出，例如
#   stage timeout）时退回写进 MP4 的帧数（written）与读回样本数（readback），那时没有判读结论可报。
function Read-CapResult([string]$Text) {
    $r = [pscustomobject]@{
        Name = ''; Verdict = 'FAIL'; Frames = 0; App = 0; Black = 0; Stale = 0; Other = 0
        Timeouts = 0; Lost = 0; Judged = 0; Written = 0; Readback = 0; Reason = 'no TEST line'
    }
    $m = [regex]::Match($Text, '(?m)^TEST cap_([^\s]+)\s+(PASS|FAIL|SKIP)\s+([^\r\n]*)')
    if ($m.Success) {
        $r.Name = $m.Groups[1].Value
        $r.Verdict = $m.Groups[2].Value
        $fields = $m.Groups[3].Value
        $propOf = @{ frames = 'Frames'; app = 'App'; black = 'Black'; stale = 'Stale'; other = 'Other'
            timeouts = 'Timeouts'; lost = 'Lost'; judged = 'Judged'; written = 'Written'; readback = 'Readback' }
        foreach ($k in $propOf.Keys) {
            $mm = [regex]::Match($fields, ('\b{0}=(\d+)' -f $k))
            if ($mm.Success) {
                $prop = $propOf[$k]
                $r.$prop = [int]$mm.Groups[1].Value
            }
        }
        $rm = [regex]::Match($fields, 'reason=(.*)')
        if ($rm.Success) { $r.Reason = $rm.Groups[1].Value.Trim() }
        if ($r.Name -eq 'wb') {
            $r.App = $r.Judged
        } elseif ($r.Name -like 'rec_*') {
            if ([regex]::IsMatch($fields, '\bjudged=\d+')) {
                $r.Frames = $r.Judged
            } else {
                $r.Frames = $r.Written; $r.App = $r.Readback
            }
        }
    }
    return $r
}
# capprobe 里要原样转出的行：画面回读的 `capprobe wb …`（display、calibrate、capture、map、frame、motion、hdr10、
#   read、escape）与录屏的 `REC …`（stage、encoder、transform、written）、`REC-ENUM …`、`REC-APPREC …`、
#   `REC-HWTRY …`（rec-hw 没选中本项目 HMFT 时探针自己逐步试它的结果）。
#   切片判据按 CAPOUT 行取端口号、编码器友好名与系统状态，脚本不再另造格式。
function Get-CapOutLines([string]$Text) {
    $out = @()
    foreach ($line in ($Text -split "`r?`n")) {
        if ($line -cmatch '^(capprobe wb |REC |REC-ENUM |REC-APPREC |REC-HWTRY )') { $out += $line.TrimEnd() }
    }
    return , $out
}
# 场景程序这一次用的参数：wb 用 WbArgs、rec-* 用 RecArgs，表里没有这两项时用 Args。
function Get-SceneArgs($Spec, [string]$MethodName) {
    if ($MethodName -eq 'wb' -and $Spec.ContainsKey('WbArgs')) { return , @($Spec.WbArgs) }
    if ($MethodName -like 'rec-*' -and $Spec.ContainsKey('RecArgs')) { return , @($Spec.RecArgs) }
    return , @($Spec.Args)
}
# 场景程序的整条参数：Get-SceneArgs 的参数，认 -display 的场景在选了显示器时再加 -display <序号>。
#   Get-SceneArgs 以 return , @(…) 交回数组本身，这里直接赋值；外面再套 @() 会多一层，-join 之后整条参数成了
#   'System.Object[] -display 2'，d3d11probe 按不认识的参数以用法错（64）退出（开发板 12-07 wb-nv12 实测）。
function Get-SceneCommandLine($Spec, [string]$SceneName, [string]$MethodName) {
    $a = Get-SceneArgs $Spec $MethodName
    if ($DisplayScenes -contains $SceneName -and $script:SceneDisplay -ge 1) {
        $a += @('-display', "$($script:SceneDisplay)")
    }
    return ($a -join ' ')
}
# 一个截法给 capprobe 预留的取帧秒数，用于等它退出的上限与整次运行的预算：
#   wb 每一帧一次 Escape 取帧加分块读回，本脚本的场景最多连拍 12 次，按下面的实测每次最多约 3 秒，60 秒覆盖
#   启动、校准与 12 次取帧；rec-* 录 10 秒；三种截屏用场景表的 Seconds（截屏秒数，capprobe 从取第一帧起算）。
function Get-MethodCaptureSeconds($Spec, [string]$MethodName) {
    if ($MethodName -eq 'wb') { return 60 }
    if ($MethodName -like 'rec-*') { return 10 }
    return [int]$Spec.Seconds
}
# 画面回读（wb）连拍的时间模型，取开发板实测的内核日志时间戳（disp.mpo: flip3 与 disp.wb: capture 行）：
#   mpoyuv 第一次取帧在场景第一次翻页之后 2.95 秒，即等场景的 WaitSec（2 秒）再加 0.95 秒的 capprobe 启动与校准；
#   wb-hdr1080、wb-hdr4k 两片相邻两次取帧相隔 1.98～2.72 秒，扣掉 -every 1000 的睡眠，每次取帧、读回 8 MiB 与
#   判读要 0.98～1.72 秒，模型取 0.9～2.0 秒。
$WbStartSec = 0.95
$WbShotMinSec = 0.9
$WbShotMaxSec = 2.0
# d3d11probe -mpoyuv 的方块（d3d11probe.c 的 MPO_BLOCK_MAX、MPO_SPEED_PX_S 与 mpo_block_x）：960 宽的窗口里
#   48 像素的方块从左端按 220 像素/秒右移，(960 - 48) / 220 = 4.15 秒到右端折返；静止段停在正中。
$MpoSweepSec = (960 - 48) / 220.0
# 场景配 wb、期望 motion 时，场景时长与连拍能否得出"先动后停"（capprobe 的 cap_wb_motion_verdict：有相邻两帧的
#   方块横坐标不同，所有变化沿同一方向，最后两帧相同且居中）。按上面的时间模型核五条，返回不成立的各条（空 = 成立）：
#   1. 移动段不到折返点：移动段里方块只往右走。
#   2. 第一次取帧落在移动段里，离移动段末尾至少 0.5 秒：否则全部取帧都在静止段，判 the block never moved。
#      移动段 3 秒时第一次取帧在 2.95 秒，只差 0.05 秒。
#   3. 第二次取帧落在静止段里，离移动段末尾至少 0.5 秒：移动段只取到一帧。取到两帧时后一帧在正中右侧，
#      再跳回正中是反向，判 the block changed direction。
#   4. 最后一次取帧（再加一次取帧的耗时）在场景退出之前：否则后几帧取到的是桌面，并判 scene exited during the
#      capture。场景共 18 秒时，按上面的间隔第 6～8 帧时就已退出。
#   5. 连拍在 Get-MethodCaptureSeconds 给 wb 预留的秒数之内。
function Test-WbMotionPlan($Spec) {
    $pick = {
        param($List, [string]$Name)
        $l = @($List)
        $i = [Array]::IndexOf([object[]]$l, $Name)
        if ($i -lt 0 -or $i + 1 -ge $l.Count) { return $null }
        return [double]$l[$i + 1]
    }
    $moving = & $pick $Spec.WbArgs '-seconds'
    $hold = & $pick $Spec.WbArgs '-hold'
    $count = & $pick $Spec.WbExtra '-count'
    $every = & $pick $Spec.WbExtra '-every'
    if ($null -eq $moving -or $null -eq $hold -or $null -eq $count -or $null -eq $every) {
        return , @('WbArgs needs -seconds and -hold, WbExtra needs -count and -every')
    }
    $first = [double]$Spec.WaitSec + $WbStartSec
    $gapMin = $every / 1000.0 + $WbShotMinSec
    $gapMax = $every / 1000.0 + $WbShotMaxSec
    $last = $first + ($count - 1) * $gapMax + $WbShotMaxSec
    # 原因串按固定区域格式写小数点（板上的系统区域可能用逗号）
    $say = { param([string]$Format) [string]::Format([Globalization.CultureInfo]::InvariantCulture, $Format, [object[]]$args) }
    $why = @()
    if ($moving -gt $MpoSweepSec) {
        $why += & $say 'moving {0} s passes the turn at {1:0.00} s' $moving $MpoSweepSec
    }
    if ($first + 0.5 -gt $moving) {
        $why += & $say 'first shot at {0:0.00} s is not 0.5 s inside the {1} s moving segment' $first $moving
    }
    if ($first + $gapMin -lt $moving + 0.5) {
        $why += & $say 'second shot at {0:0.00} s is not 0.5 s inside the still segment from {1} s' ($first + $gapMin) $moving
    }
    if ($last -gt $moving + $hold) {
        $why += & $say 'last shot ends at {0:0.00} s after the scene ends at {1} s' $last ($moving + $hold)
    }
    if ($last - [double]$Spec.WaitSec -gt (Get-MethodCaptureSeconds $Spec 'wb')) {
        $why += & $say 'the burst takes {0:0.00} s, over the {1} s kept for wb' ($last - [double]$Spec.WaitSec) `
            (Get-MethodCaptureSeconds $Spec 'wb')
    }
    return , $why
}
# 一个截法给 capprobe 的参数。三种截屏照场景表的时间、区域与期望；wb 换成 -method wb 与场景表的 WbExpect、
#   WbExtra（不传 -seconds 与 -minframes：写回方式按 -count 连拍）；rec-* 是 -seconds 10 加 $RecSpecs 的三项与
#   -enum -apprec。判读区域 wb 与三种截屏相同：Region 是 center 时加 -region 给正中 960×540，capprobe 的 wb 方式
#   先减显示器原点再换到写回坐标。wb 不传 -region 而按整个显示器判时，开发板实测的 mpoyuv
#   取到的帧里窗口只占 25%，底色占比 24.9%，够不上 cap_judge_frame 的 90%，判 not the probe picture。
#   wb 的 -display 用选中显示器的序号，写回方式按这个序号经 QueryDisplayConfig 找到该显示器的目标号（即端口号）。
#   -Dump 只给 wb 与三种截屏加：capprobe 的 rec 方式不收 -dump。
function Get-CapProbeArgs($Spec, [string]$MethodName, [string]$DumpPrefix) {
    if ($MethodName -eq 'wb') {
        $expect = if ($Spec.ContainsKey('WbExpect')) { [string]$Spec.WbExpect } else { 'scene' }
        $a = @('-method', 'wb', '-display', "$($script:Mon.Index)", '-expect', $expect)
        if ($Spec.Region -eq 'center') {
            $reg = Get-CenterRegion $script:Mon
            $a += @('-region', "$($reg.X),$($reg.Y),$($reg.W),$($reg.H)")
        }
        if ($Spec.ContainsKey('WbExtra')) { $a += @($Spec.WbExtra) }
        if ($DumpPrefix) { $a += @('-dump', ('"{0}"' -f $DumpPrefix)) }
        return , $a
    }
    if ($MethodName -like 'rec-*') {
        $r = $RecSpecs[$MethodName]
        return , @('-method', 'rec', '-seconds', '10', '-encoder', $r.Encoder, '-manager', $r.Manager,
            '-input', $r.Input, '-enum', '-apprec')
    }
    $a = @('-method', $MethodName, '-seconds', "$($Spec.Seconds)", '-every', "$($Spec.Every)", '-expect', $Spec.Expect,
        '-minframes', "$($Spec.MinFrames)")
    if ($Spec.Region -eq 'center') {
        $reg = Get-CenterRegion $script:Mon
        $a += @('-region', "$($reg.X),$($reg.Y),$($reg.W),$($reg.H)")
    }
    if ($script:SceneDisplay -ge 1) { $a += @('-display', "$($script:SceneDisplay)") }
    if ($DumpPrefix) { $a += @('-dump', ('"{0}"' -f $DumpPrefix)) }
    return , $a
}
# 读 -dswap 打出的各层方块在屏上的横坐标，按层号顺序。
function Get-SliceMarkers([string]$Text) {
    $xs = @()
    foreach ($m in [regex]::Matches($Text, '(?m)^\s*dswap slice \d+ marker x=(-?\d+)')) {
        $xs += [int]$m.Groups[1].Value
    }
    return , $xs
}
# 逐帧把截到的方块横坐标与各层标记位置比对。CAPFRAME 的 block 是帧内坐标，帧的 (0,0) 是所选显示器的左上角，
# 标记位置是屏上坐标，因此比对前加上显示器原点。落在任何一层位置的容差之内就算匹配。
function Measure-SliceMatch([string]$Text, [int[]]$SliceXs, [int]$OriginX) {
    $matched = 0
    $unmatched = 0
    foreach ($m in [regex]::Matches($Text, '(?m)^CAPFRAME .* block=(-?\d+),(-?\d+),(\d+),(\d+)')) {
        $x = [int]$m.Groups[1].Value + $OriginX
        $ok = $false
        foreach ($sx in $SliceXs) {
            if ([Math]::Abs($x - $sx) -le $SliceTol) { $ok = $true; break }
        }
        if ($ok) { $matched++ } else { $unmatched++ }
    }
    [pscustomobject]@{ Matched = $matched; Unmatched = $unmatched }
}
# 整屏底色场景（fsfront）的逐帧判读：capprobe 用 -expect none 时每一帧都打 CAPFRAME 行（只有 app 帧
# 才每 10 帧打一行），读出每帧的 bg，数出低于门槛的帧。每一行 CAPFRAME 都算一帧：没有 bg= 或取值读不出
# （行被截断）的帧按未达门槛计，另计 NoBg；不跳过，否则截断的行会让帧数变少而照样判通过。
function Measure-SceneFill([string]$Text, [double]$MinBg) {
    $frames = 0
    $low = 0
    $noBg = 0
    $minSeen = $null
    foreach ($line in ($Text -split "`r?`n")) {
        if ($line -cnotmatch '^CAPFRAME ') { continue }
        $frames++
        $m = [regex]::Match($line, '\sbg=([0-9]+(?:\.[0-9]+)?)(?=\s|$)')
        if (-not $m.Success) { $low++; $noBg++; continue }
        $bg = [double]::Parse($m.Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture)
        if ($bg -lt $MinBg) { $low++ }
        if ($null -eq $minSeen -or $bg -lt $minSeen) { $minSeen = $bg }
    }
    [pscustomobject]@{ Frames = $frames; Low = $low; NoBg = $noBg; MinBg = $minSeen }
}
# Measure-SceneFill 的结果换成失败原因；没有帧行或有帧低于门槛时返回原因，全部达到门槛时返回空串。
function Resolve-FillVerdict($Fill, [double]$MinBg) {
    if ($Fill.Frames -eq 0) { return 'no CAPFRAME line to judge the scene colour' }
    if ($Fill.Low -gt 0) {
        $lowest = if ($null -eq $Fill.MinBg) { 'none' } else { '{0:0.0}' -f $Fill.MinBg }
        $why = "scene colour below {0}% in {1} of {2} frame(s) (lowest bg={3})" -f $MinBg, $Fill.Low, $Fill.Frames, $lowest
        if ($Fill.NoBg -gt 0) { $why += " ($($Fill.NoBg) CAPFRAME line(s) without a bg= value)" }
        return $why
    }
    return ''
}
# 汇总一行。帧的结论与内核日志增量各自算，合成到同一行的 verdict 上：
# 内核增量里有页错误、超时恢复或 E 级行时这一行判失败并写出是哪一类，帧数照实打印。截屏本身也判了失败时，
# 它的原因接在内核原因之后（"; capture: <原因>"）：以前内核原因整句盖掉它，开发板 12-07 wb-nv12 的
# the writeback FIFO was full 因此只剩 kernel page fault。
function New-CapRow {
    param(
        [string]$SceneName, [string]$MethodName, [string]$ArchName,
        [int]$Frames, [int]$App, [int]$Black, [int]$Stale, [int]$Other,
        [string]$FrameVerdict, [string]$Reason,
        [string]$KernelReason = ''
    )
    $verdict = $FrameVerdict
    $why = $Reason
    if ($KernelReason) {
        $why = if ($FrameVerdict -eq 'FAIL' -and $Reason) { "$KernelReason; capture: $Reason" } else { $KernelReason }
        $verdict = 'FAIL'
    }
    if (-not $why) { $why = 'none' }
    $line = "CAPCHECK scene={0} method={1} arch={2} frames={3} app={4} black={5} stale={6} other={7} verdict={8} reason={9}" -f
        $SceneName, $MethodName, $ArchName, $Frames, $App, $Black, $Stale, $Other, $verdict, $why
    [pscustomobject]@{ Line = $line; Verdict = $verdict }
}

# capprobe 的汇总行换算成本行用的帧结论与原因，含一处放宽：desktop 场景用 dda 或 wgc 截法、帧数不足
# （reason=too few frames，含 0 帧）时判 SKIP 而不是失败。理由见文件头。gdi 不放宽：BitBlt 每次调用都
# 得到一帧，0 帧说明截屏本身有问题。capprobe 自己判 SKIP（接口不可用）时原样带出它的结论与原因。
function Resolve-FrameVerdict([string]$SceneName, [string]$MethodName, $Result) {
    $stillDesktop = ($MethodName -eq 'dda' -or $MethodName -eq 'wgc')
    # 帧数不足时 capprobe 先判这一项（cap_run_verdict），0 帧也归在这里。
    $tooFew = ($Result.Reason -eq 'too few frames')
    if ($Result.Verdict -eq 'FAIL' -and $SceneName -eq 'desktop' -and $stillDesktop -and $tooFew) {
        return [pscustomobject]@{ Verdict = 'SKIP'; Reason = 'no desktop update' }
    }
    $why = $Result.Reason
    if (-not $why) { $why = 'capprobe reported no reason' }
    return [pscustomobject]@{ Verdict = $Result.Verdict; Reason = $why }
}

# ---- 日志增量 ---------------------------------------------------------------------------------------------------------
# 记住文件当前的字节长度与时刻；跑完从那个偏移读到末尾，得到这一段的增量。
# 从中间切开的最后一行会在下一次追加时才完成，因此每次读到的都是完整的行。
# 读时用 FileShare ReadWrite：驱动一直在写这些文件。
function Get-FileMark([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    $fi = Get-Item -LiteralPath $Path
    return [pscustomobject]@{ Path = $Path; Length = [long]$fi.Length }
}
function Get-FileTail($Mark) {
    # 没有标记（快照时文件还不存在，Get-FileMark 返回 $null，例如首次运行或驱动未装）与文件在两次读之间
    # 被删掉时（例如进程退出时清理日志），都没有增量可取，返回空数组，由调用处照常往下走。
    if (-not $Mark -or -not (Test-Path -LiteralPath $Mark.Path)) { return , @() }
    $fs = [IO.File]::Open($Mark.Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        $len = $fs.Length
        $from = $Mark.Length
        if ($from -gt $len) { $from = 0 }
        if ($from -gt 0) {
            # 偏移落在行中间时跳过这一行剩下的部分，避免留下半行。
            $fs.Position = $from - 1
            if ($fs.ReadByte() -ne 10) {
                $fs.Position = $from
                while (($b = $fs.ReadByte()) -ge 0 -and $b -ne 10) { }
            } else {
                $fs.Position = $from
            }
        } else {
            $fs.Position = 0
        }
        $start = [int]$fs.Position
        $count = [int]($len - $start)
        if ($count -le 0) { return , @() }
        $buf = [byte[]]::new($count)
        $read = 0
        while ($read -lt $count) {
            $n = $fs.Read($buf, $read, $count - $read)
            if ($n -le 0) { break }
            $read += $n
        }
    } finally {
        $fs.Dispose()
    }
    $text = [Text.Encoding]::UTF8.GetString($buf, 0, $read)
    return , @($text -split "`r?`n" | Where-Object { $_ -ne '' })
}
# 内核增量的三类问题，三类都要为 0 才算这一行通过。内核日志每行的格式是 "[<秒>] <级别> <消息>"，
# 级别 D、I、W、E（driver/log.c 的 GpuLogWrite）。
#   - E 级行：级别标记为 E 的行，统计行（sched counts）除外。
#   - 页错误与超时恢复：按 kernel-faults.ps1 的 Get-KernelEventKind 逐行判（只认 W 与 E 两级、消息以驱动报
#     这两类事件时的前缀开头的行，前缀清单见该文件头）。I 级的换出钩子说明行、W 级的同一句与 hwq 的计数行都不算。
#   页错误的原因写出来源（故障行消息的前缀，如 vopmmu、vm、mmu、video），按首次出现的次序：显示 IOMMU 的页错误
#   不在 GPU 调度器的 sched counts 里，只写 kernel page fault 时容易被当成误判（开发板 12-07 wb-nv12 的
#   vopmmu: grp0 fault）。
function Get-KernelProblems([string[]]$Lines) {
    $e = @($Lines | Where-Object { $_ -cmatch '^(?:\[\s*[0-9.]+\]\s+)?E\s' -and $_ -notmatch 'sched counts' }).Count
    $fault = 0
    $tdr = 0
    $src = [Collections.Generic.List[string]]::new()
    foreach ($l in $Lines) {
        $kind = Get-KernelEventKind $l
        if ($kind -eq 'fault') {
            $fault++
            $m = [regex]::Match("$l", '^(?:\[\s*[0-9.]+\]\s+)?[WE]\s+([A-Za-z0-9_]+):')
            if ($m.Success -and -not $src.Contains($m.Groups[1].Value)) { $src.Add($m.Groups[1].Value) }
        } elseif ($kind -eq 'tdr') {
            $tdr++
        }
    }
    $why = ''
    if ($fault -gt 0) { $why = if ($src.Count) { 'kernel page fault ({0})' -f ($src -join ', ') } else { 'kernel page fault' } }
    if ($tdr -gt 0) { $why = if ($why) { "$why, kernel timeout recovery" } else { 'kernel timeout recovery' } }
    if ($e -gt 0) { $why = if ($why) { "$why, kernel E level line" } else { 'kernel E level line' } }
    [pscustomobject]@{ E = $e; Fault = $fault; Tdr = $tdr; Reason = $why }
}
# 用户态日志的增量：本次运行新建的日志（场景程序与 capprobe 各一份，文件名带各自的进程号）不在快照里，
# 按长度 0 处理，整份取回；dwm 的那一份是追加的，从快照记下的偏移读增量。只保留种子行，最多 2000 行。
function Get-UmdSnapshot {
    $d = @{}
    foreach ($f in Get-ChildItem -Path $TempDir -Filter $UmdPattern -ErrorAction SilentlyContinue) {
        $d[$f.Name] = [pscustomobject]@{ Path = $f.FullName; Length = [long]$f.Length }
    }
    return $d
}
function Save-UmdDelta($Snapshot, [string]$OutDir, [string]$MethodName) {
    $files = 0
    foreach ($f in Get-ChildItem -Path $TempDir -Filter $UmdPattern -ErrorAction SilentlyContinue) {
        # 快照里没有这一份：本次运行才建的日志，从头整份读。
        $mark = if ($Snapshot.ContainsKey($f.Name)) {
            $Snapshot[$f.Name]
        } else {
            [pscustomobject]@{ Path = $f.FullName; Length = [long]0 }
        }
        $lines = Get-FileTail $mark
        if (-not $lines.Count) { continue }
        $hit = @($lines | Where-Object { $_ -match $UmdLinePattern })
        if (-not $hit.Count) { continue }
        if ($hit.Count -gt 2000) { $hit = @($hit[0..1999]) + 'TRUNCATED: first 2000 matching lines only' }
        $name = [IO.Path]::GetFileNameWithoutExtension($f.Name)
        $dst = Join-Path $OutDir "umd-$MethodName-$name.txt"
        [IO.File]::WriteAllLines($dst, [string[]]$hit, $Utf8)
        $files++
    }
    return $files
}
# 场景进程在截屏期间写的用户态日志。上一段按种子行过滤，"只记关键行"档的场景日志里没有这些行，整份被滤掉；
# 截屏期间场景进程交帧、翻页与呈现方式的行要整段看。capprobe 启动前按场景进程号记下 d3d10umd-<进程号>.log 的
# 长度（日志还没建时记 0，之后建的整份都算截屏期间），capprobe 退出后取这段增量，不过滤，写进
# umd-<截法>-scene-d3d10umd-<进程号>.txt，最多 2000 行。
function Get-SceneUmdMark([int]$ScenePid) {
    $path = Join-Path $TempDir ('d3d10umd-{0}.log' -f $ScenePid)
    $mark = Get-FileMark $path
    if (-not $mark) { $mark = [pscustomobject]@{ Path = $path; Length = [long]0 } }
    return $mark
}
function Save-SceneUmdCapture($Mark, [string]$OutDir, [string]$MethodName) {
    if (-not $Mark) { return 0 }
    $lines = Get-FileTail $Mark
    $n = $lines.Count
    if (-not $n) { return 0 }
    if ($n -gt 2000) { $lines = @($lines[0..1999]) + "TRUNCATED: first 2000 of $n line(s) only" }
    $name = [IO.Path]::GetFileNameWithoutExtension($Mark.Path)
    [IO.File]::WriteAllLines((Join-Path $OutDir "umd-$MethodName-scene-$name.txt"), [string[]]$lines, $Utf8)
    return $n
}

# ---- 录屏失败时的现场（CAPDIAG） ----------------------------------------------------------------------------------------
# 录屏的 capprobe 带 RK_UMD_VERBOSE=1 运行：用户态驱动的详细档（d3d10umd 的 Debug.cpp 头注），每个 DDI 入口写一行
#   函数名。Finalize 一类卡住时运行时的设备锁不放，别的线程进不了驱动，日志末尾那几个入口就是卡住的那次调用；缺省档
#   只有关键行，看不出停在哪个入口（开发板 12-07 rec-sw-gpu 两次 finalize 看门狗超时都没有可查的现场）。其余截法不设。
function Get-CapProbeEnv([string]$MethodName) {
    if ($MethodName -like 'rec-*') { return , @('RK_UMD_VERBOSE=1') }
    return , @()
}
# capprobe 自己的用户态日志 d3d10umd-<进程号>.log：本次运行才建（进程号被复用时驱动截断重写），整份读，不按种子行
#   过滤（Save-UmdDelta 只留种子行，视频处理的 video: 行与详细档的入口行都会被滤掉），写进
#   umd-<截法>-cap-d3d10umd-<进程号>.txt，最多 Keep 行，超出时留最后的那些（卡住的位置在末尾）。
#   返回 Name（日志文件名）与 Lines（读到的全部行；没有日志时为空）。Prefix 换成 d3d12umd 时取 D3D12 用户态驱动的
#   同名日志（rec-hw、rec-hw-gpu：探针自己建的 D3D12 设备与 Sink Writer 或探针激活的 HMFT 都写在这一份里）。
$CapUmdKeep = 20000
function Save-CapUmdLog([int]$CapPid, [string]$OutDir, [string]$MethodName, [string]$LogDir = $TempDir, [int]$Keep = $CapUmdKeep,
    [string]$Prefix = 'd3d10umd') {
    $name = '{0}-{1}.log' -f $Prefix, $CapPid
    $lines = Get-FileTail ([pscustomobject]@{ Path = (Join-Path $LogDir $name); Length = [long]0 })
    $n = $lines.Count
    if ($n) {
        $kept = if ($n -gt $Keep) { @("TRUNCATED: last $Keep of $n line(s) only") + @($lines[($n - $Keep)..($n - 1)]) } else { $lines }
        $dst = Join-Path $OutDir ('umd-{0}-cap-{1}.txt' -f $MethodName, [IO.Path]::GetFileNameWithoutExtension($name))
        [IO.File]::WriteAllLines($dst, [string[]]$kept, $Utf8)
    }
    return [pscustomobject]@{ Name = $name; Lines = $lines }
}
# 录屏判 FAIL 时才转出现场：板上 -Out 目录里的文件不随切片取回，切片的证据只有本脚本的输出。capprobe 没有运行
#   （前台被拦、场景没起来）时没有现场可转。
function Test-RecDiagWanted([string]$MethodName, [bool]$CapRan, [string]$Verdict) {
    return ($MethodName -like 'rec-*' -and $CapRan -and $Verdict -eq 'FAIL')
}
# 录屏每个截法都打一行用户态入口计数：`CAPUMD scene=<场景> method=<截法> umd_lines=<行数> vpblt=<次数>`。capprobe 带
#   详细档运行，每个 DDI 入口一行函数名；vpblt 数的是 VideoVpBlt 入口（本驱动的 D3D11 视频处理），带参数的关键行
#   不算。只记录：rec-sw-gpu 配软件编码器时视频处理器经拷贝与映射读回、不调它（开发板实测 0 次），
#   后接本项目 HMFT（硬件编码配 D3D11 设备管理器）时才调；capprobe 没有运行或没有日志时 umd_lines=0 vpblt=0。
function Format-RecUmdLine([string]$SceneName, [string]$MethodName, [string[]]$Lines) {
    $vp = @($Lines | Where-Object { $_.Trim() -ceq 'VideoVpBlt' }).Count
    return ('CAPUMD scene={0} method={1} umd_lines={2} vpblt={3}' -f $SceneName, $MethodName, $Lines.Count, $vp)
}
# 转出的行数上限：capprobe 的输出整段（录屏只有几十行）；用户态日志在不超过 视频行上限 + 末尾行数 时整份转出，否则
#   转出末尾行数之前的部分里匹配 $CapDiagUmdPattern 的前若干行（第一次交 RGA3 或交回 GPU 的原因、拒绝与失败行都在
#   前面）与末尾那些行；每份内核增量转出匹配 'video: ' 的最后若干行（视频单元的作业起止，RGA3 是 video: rga<n>）与
#   整份的最后若干行。D3D12 用户态驱动的拒绝行写成 '<入口>: invalid argument: <字段>=<值> …'（视频编码的 enc_reject），
#   也算在匹配里。
$CapDiagCapMax = 200
$CapDiagUmdVideo = 200
$CapDiagUmdTail = 400
$CapDiagUmdPattern = '(?i)video:|rga3|cpu wait|fail|reject|invalid argument'
$CapDiagKmdVideo = 200
$CapDiagKmdTail = 40
# 一行转出的原文：非 ASCII 字符换成 ?（经 ssh 传回会成乱码），制表符照留。
function ConvertTo-DiagText([string]$Line) {
    return ($Line -replace '[^\x20-\x7E\t]', '?')
}
# 用户态日志里转出哪些行。返回 Lines 与 How（怎么挑的，写在段头）。
function Select-CapDiagUmd([string[]]$Lines) {
    $n = $Lines.Count
    if ($n -le $CapDiagUmdVideo + $CapDiagUmdTail) { return [pscustomobject]@{ Lines = $Lines; How = 'all' } }
    $cut = $n - $CapDiagUmdTail
    $hits = @($Lines[0..($cut - 1)] | Where-Object { $_ -match $CapDiagUmdPattern } | Select-Object -First $CapDiagUmdVideo)
    $out = @($hits) + @("... line(s) 1-$cut above: only the first $CapDiagUmdVideo matching /$CapDiagUmdPattern/ are shown ...") +
        @($Lines[$cut..($n - 1)])
    return [pscustomobject]@{ Lines = $out; How = ('{0} matching line(s) of the first {1}, then the last {2}' -f $hits.Count, $cut, $CapDiagUmdTail) }
}
# 一份内核增量里转出哪些行：匹配 'video: ' 的最后若干行与整份的最后若干行。
function Select-CapDiagKmd([string[]]$Lines) {
    $video = @($Lines | Where-Object { $_ -match '\bvideo: ' })
    $vshow = @($video | Select-Object -Last $CapDiagKmdVideo)
    $tail = @($Lines | Select-Object -Last $CapDiagKmdTail)
    $out = $vshow + @("... the last $CapDiagKmdTail line(s) of the delta ...") + $tail
    return [pscustomobject]@{ Lines = $out
        How = ('the last {0} of {1} line(s) matching /video: /, then the last {2}' -f $vshow.Count, $video.Count, $tail.Count) }
}
# 一个录屏截法的现场段：capprobe 的输出（cap）、capprobe 自己的用户态日志（umd）、各份内核增量（kmd<序号>）。
#   每段先一行 `CAPDIAG <截法> <段> == <文件> <行数> line(s); shown: <挑法>`，其后每行 `CAPDIAG <截法> <段> | <原文>`。
#   段名与行首固定，不含 CAPCHECK、CAPOUT 与行首的 RESULT，切片判据与分拣的摘录（含 FAIL 的前 3 行）不会取到这里；
#   调用者在所有 CAPCHECK 行之后、RESULT 行之前打印。Kmd 是 Name 与 Lines 两项的对象数组。Umd12 是 capprobe 的
#   D3D12 用户态日志（Name 与 Lines，Save-CapUmdLog -Prefix d3d12umd 的结果），只有 rec-hw 给；给了时在 umd 之后
#   多一段 umd12，挑法同 umd。
function Get-RecDiagBlock([string]$MethodName, [string]$CapName, [string]$CapText, [string]$UmdName, [string[]]$UmdLines, $Kmd,
    $Umd12 = $null) {
    $out = [Collections.Generic.List[string]]::new()
    $part = {
        param([string]$Tag, [string]$File, [int]$Total, $Sel)
        $out.Add(('CAPDIAG {0} {1} == {2} {3} line(s); shown: {4}' -f $MethodName, $Tag, $File, $Total, $Sel.How))
        foreach ($l in @($Sel.Lines)) { $out.Add(('CAPDIAG {0} {1} | {2}' -f $MethodName, $Tag, (ConvertTo-DiagText $l))) }
    }
    $capLines = @(($CapText -split "`r?`n") | Where-Object { $_ -ne '' })
    $capShow = @($capLines | Select-Object -First $CapDiagCapMax)
    & $part 'cap' $CapName $capLines.Count ([pscustomobject]@{ Lines = $capShow
            How = $(if ($capShow.Count -lt $capLines.Count) { "the first $CapDiagCapMax" } else { 'all' }) })
    $umd = @($UmdLines | Where-Object { $null -ne $_ })
    if ($umd.Count) {
        & $part 'umd' $UmdName $umd.Count (Select-CapDiagUmd ([string[]]$umd))
    } else {
        $out.Add(('CAPDIAG {0} umd == {1} 0 line(s); shown: none (no log of the capprobe process in {2})' -f $MethodName, $UmdName, $TempDir))
    }
    if ($null -ne $Umd12) {
        $u12 = @(@($Umd12.Lines) | Where-Object { $null -ne $_ })
        if ($u12.Count) {
            & $part 'umd12' $Umd12.Name $u12.Count (Select-CapDiagUmd ([string[]]$u12))
        } else {
            $out.Add(('CAPDIAG {0} umd12 == {1} 0 line(s); shown: none (no log of the capprobe process in {2})' -f $MethodName,
                    $Umd12.Name, $TempDir))
        }
    }
    $k = 0
    foreach ($d in @($Kmd)) {
        $k++
        & $part "kmd$k" $d.Name @($d.Lines).Count (Select-CapDiagKmd ([string[]]@($d.Lines)))
    }
    return , $out.ToArray()
}

# ---- 运行一个场景 × 截法 ----------------------------------------------------------------------------------------------
# 探针的位置按板上的布局：ARM64 探针在 -ProbeDir 根下，x64 与 x86 的探针在 probe-x64\ 与 probe-x86\ 下。
# 本脚本只用 ARM64 的场景程序，capprobe 按 -Arch 取 arm64 或 x64 的那一份。
function Get-ProbePath([string]$Name, [string]$ProbeArch) {
    $sub = switch ($ProbeArch) { 'x64' { 'probe-x64' } 'x86' { 'probe-x86' } default { '' } }
    if (-not $sub) { return (Join-Path $ProbeDir $Name) }
    return (Join-Path (Join-Path $ProbeDir $sub) $Name)
}
# 在场景的输出文件里等某一行出现，返回"这一行已出现，并且场景程序还在运行"。
# 场景程序把 stdout 重定向到文件；d3d11probe 每一步开始时把分步行写出（step_begin 里的 fflush），
# 所以这一行出现时那一步的画面正在屏上。
# 场景程序已经退出时一律返回 false，读到了这一行也一样：程序退出时运行库把缓冲里剩下的输出一次写出，
# 这时文件里有这一行，画面却已经不在屏上，截到的只会是桌面。由调用者按"截屏之前场景已退出"记失败。
function Wait-SceneLine($Proc, [string]$Path, [string]$Pattern, [int]$TimeoutSec) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
        # 先取进程状态再读文件：读到这一行时进程在读之前还活着，才算这一步的画面在屏上
        $exited = [bool]($Proc -and $Proc.HasExited)
        if ($exited) { return $false }
        if (Test-Path -LiteralPath $Path) {
            $t = Get-Content -LiteralPath $Path -Raw -ErrorAction SilentlyContinue
            if ($t -and ($t -match $Pattern)) { return $true }
        }
        Start-Sleep -Milliseconds 100
    }
    return $false
}
# 截屏结束时场景程序是否还在运行，决定这一行的结论：capprobe 给出 PASS 或 FAIL 而场景已经退出时，
# 截屏的后一段（或全部）截到的不是场景，改判 FAIL 并写出原因；capprobe 自判 SKIP（接口不可用）时不改。
# capprobe 自己已判 FAIL 时把它的原因接在后面（"; capture: <原因>"，与内核原因的接法相同）：场景退出不一定
# 是失败的全部原因，开发板实测的 rec-sw-gpu finalize 看门狗超时就曾被这一句整个盖掉。
# 返回 Verdict 与 Reason 两项。
function Resolve-SceneAlive([string]$Verdict, [string]$Reason, [bool]$SceneExited, $SceneExit) {
    if ($SceneExited -and $Verdict -ne 'SKIP') {
        $why = "scene exited during the capture (exit $SceneExit)"
        if ($Verdict -eq 'FAIL' -and $Reason) { $why = "$why; capture: $Reason" }
        return [pscustomobject]@{ Verdict = 'FAIL'; Reason = $why }
    }
    return [pscustomobject]@{ Verdict = $Verdict; Reason = $Reason }
}
# 录屏（rec-*）取帧循环结束时 capprobe 打出的行：正常结束是 `REC stage=capture ok` 与 `REC stage=write ok`，
#   取帧、写样本失败或这两个阶段的看门狗超时是 `REC stage=capture|write FAIL …`（cap_rec.c 的 cap_rec_run 与
#   rec_watchdog）。capprobe 的 stdout 不缓冲（capprobe.c 的 setvbuf _IONBF），这一行一写出就在输出文件里。
$RecCaptureEndPattern = '(?m)^REC stage=(capture|write) '
# 三种截屏（dda、wgc、gdi）取帧循环结束时 capprobe 打出的行（capprobe.c 的 cap_clock_end，行首 4 个空格），
#   在拆会话、释放设备与汇总之前。
$ShotCaptureEndPattern = '(?m)^\s*capprobe capture ends '
# 一个截法的"取帧循环结束"行；wb 没有这样一行（逐帧 Escape 取画面，取完即退出），返回 $null，按 capprobe 退出时判。
function Get-CaptureEndPattern([string]$MethodName) {
    if ($MethodName -like 'rec-*') { return $RecCaptureEndPattern }
    if (@('dda', 'wgc', 'gdi') -contains $MethodName) { return $ShotCaptureEndPattern }
    return $null
}
# 边等 capprobe 边看它的输出，取帧循环一结束就记下场景程序是否已经退出。返回 $true / $false；
#   capprobe 没打出那一行就退出了（取帧之前已失败，或是没有这一行的旧版 capprobe）或等到上限仍没有那一行时返回
#   $null，由调用者按 capprobe 退出时的状态判。取帧之后的几步不看屏幕：录屏还要 Finalize、读回 MP4 与判首末帧，
#   三种截屏还要拆会话、释放设备与汇总。按 capprobe 退出时判会把这几步的耗时也算成"截屏期间场景退出"：
#   开发板实测：rec-sw-gpu 取帧约 16 秒时结束、finalize 看门狗超时，原因被写成"截屏期间场景退出"；
#   mpo 场景的 wgc 36 帧全是 app，场景（共 12 秒）在 capprobe 拆会话期间按时长正常退出，判了 FAIL。
#   先取 capprobe 的状态再读文件：读之前它已退出而文件里没有那一行，这一行就不会再出现。看到那一行之后再取
#   场景的状态：那时还在运行，取帧结束时一定还在运行；已退出时可能晚于取帧结束一个轮询间隔，按退出算（偏严）。
function Wait-CaptureEnd($CapProc, [string]$CapOut, $SceneProc, [int]$TimeoutSec, [string]$Pattern) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
        $capDone = [bool]$CapProc.HasExited
        if (Test-Path -LiteralPath $CapOut) {
            $t = Get-Content -LiteralPath $CapOut -Raw -ErrorAction SilentlyContinue
            if ($t -and ($t -match $Pattern)) { return [bool]($SceneProc -and $SceneProc.HasExited) }
        }
        if ($capDone) { return $null }
        Start-Sleep -Milliseconds 100
    }
    return $null
}
# 判"截屏期间场景退出"用哪一刻的场景状态：看到了取帧结束的行时用那一刻（Wait-CaptureEnd 的结果），
#   wb 与没有看到那一行的 capprobe 用它退出时的状态。
function Resolve-SceneGone([string]$MethodName, $GoneAtCaptureEnd, [bool]$GoneAtExit) {
    if ($null -ne (Get-CaptureEndPattern $MethodName) -and $null -ne $GoneAtCaptureEnd) { return [bool]$GoneAtCaptureEnd }
    return $GoneAtExit
}
# 启动一个程序，把它的 stdout/stderr 写进文件。启动失败时不抛出（例如把别的架构的映像放进了目录）：
# 由调用者按失败记录并在这一行写出原因，日志里仍留得下现场。
function Start-Checked([string]$Exe, [string]$Arguments, [string]$OutPath, [string]$ErrPath) {
    Remove-Item -LiteralPath $OutPath, $ErrPath -Force -ErrorAction SilentlyContinue
    try {
        $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -NoNewWindow -PassThru `
            -RedirectStandardOutput $OutPath -RedirectStandardError $ErrPath
        return [pscustomobject]@{ Proc = $p; Error = '' }
    } catch {
        # 系统给的说明随系统语言变化，日志里只留 HRESULT；失败的现场写进 .err.txt 文件。
        return [pscustomobject]@{ Proc = $null; Error = ('start failed, {0}' -f (Format-HResult $_.Exception)) }
    }
}
# -SceneEnv 的各项设进本进程的环境，返回原值，供场景程序启动后恢复。
function Set-SceneEnv([string[]]$Pairs) {
    $saved = @()
    foreach ($p in $Pairs) {
        $i = $p.IndexOf('=')
        $name = $p.Substring(0, $i)
        $saved += [pscustomobject]@{ Name = $name; Value = [Environment]::GetEnvironmentVariable($name) }
        Set-ProcessEnv $name $p.Substring($i + 1)
    }
    return , $saved
}
function Restore-SceneEnv($Saved) {
    foreach ($s in $Saved) { Set-ProcessEnv $s.Name $s.Value }
}
# 设或删本进程的一个环境变量。PowerShell 把 $null 实参转成空串传给 .NET，空串不会删掉变量，
#   所以空值与 $null 一律走 Remove-Item。
function Set-ProcessEnv([string]$Name, $Value) {
    if ([string]::IsNullOrEmpty($Value)) {
        Remove-Item -LiteralPath "Env:$Name" -ErrorAction SilentlyContinue
    } else {
        [Environment]::SetEnvironmentVariable($Name, [string]$Value)
    }
}
# 先记日志位置，再启动场景程序，等它进入要截的那一段，然后跑 capprobe，最后等场景程序退出并收集日志。
function Invoke-MethodRun {
    param([string]$MethodName)
    $spec = $SceneTable[$Scene]
    $sceneExe = Get-ProbePath 'd3d11probe.exe' 'arm64'
    $capExe = Get-ProbePath 'capprobe.exe' $Arch
    $sceneOut = Join-Path $Out "scene-$MethodName.txt"
    $sceneErr = Join-Path $Out "scene-$MethodName.err.txt"
    $capOut = Join-Path $Out "cap-$MethodName.txt"
    $capErr = Join-Path $Out "cap-$MethodName.err.txt"

    $kmdMarks = @()
    # 日志文件不存在时（首次运行、驱动未装）Get-FileMark 返回 $null，下面的循环按空标记跳过这一份。
    foreach ($p in $KernelLogs) { $kmdMarks += Get-FileMark $p }
    $umdMark = Get-UmdSnapshot

    # 启动场景之前的前台窗口：每次都写一行；整屏场景遇到别的顶层窗口时不运行（见文件头的环境判定）。
    $fg = Get-ForegroundInfo
    $fgKind = Resolve-ForegroundKind $fg $script:SelfPids
    $fgText = Format-Foreground $fg $fgKind
    Say ("CAPFG scene={0} method={1} {2}" -f $Scene, $MethodName, $fgText)
    $blocked = [bool]($spec.ContainsKey('NeedsForeground') -and $spec.NeedsForeground -and $fgKind -eq 'other')

    # 场景程序。desktop 场景没有程序，桌面本身就是被截的画面。
    $proc = $null
    $sceneError = ''
    if ($Scene -ne 'desktop' -and -not $blocked) {
        $sargs = Get-SceneCommandLine $spec $Scene $MethodName
        $savedEnv = Set-SceneEnv $script:SceneEnvPairs
        try {
            $start = Start-Checked $sceneExe $sargs $sceneOut $sceneErr
        } finally {
            Restore-SceneEnv $savedEnv
        }
        $proc = $start.Proc
        $sceneError = $start.Error
    }

    # 等要截的那一段。Line 等探针打出那一段开始的行；Delay 固定等若干秒让对方建好窗口、交出前几帧。
    $ready = $true
    if ($proc) {
        if ($spec.Wait -eq 'line') {
            $ready = Wait-SceneLine $proc $sceneOut $spec.Pattern $spec.WaitSec
        } else {
            Start-Sleep -Seconds $spec.WaitSec
            # 程序在等这段时间里就结束了（适配器不合、窗口建不起来等）：不再截屏，按提前退出记录。
            if ($proc.HasExited) { $ready = $false }
        }
    }

    $sceneExit = $null
    $capExit = $null
    $capRan = $false
    $capText = ''
    $frames = 0
    $app = 0
    $black = 0
    $stale = 0
    $other = 0
    $frameVerdict = 'FAIL'
    $reason = ''
    $sliceText = ''
    $sceneText = ''
    $sceneUmdLines = 0
    $capOutLines = @()
    $capUmd = [pscustomobject]@{ Name = 'd3d10umd-<capprobe pid>.log'; Lines = @() }
    # rec-hw、rec-hw-gpu 另取 capprobe 的 D3D12 用户态日志（Sink Writer 或探针激活的 HMFT 建编码器、查编码能力、
    #   打开 D3D11 交来的共享 NV12 与编码的输入拷贝都写在这一份），
    #   转出现场时多一段 umd12；其余截法为 $null，不转这一段。
    $capUmd12 = $null
    $kmdDeltas = @()

    if ($blocked) {
        # 运行环境不符：场景程序没有启动，也不截屏。
        $frameVerdict = 'SKIP'
        $reason = "foreground window blocks the scene ($fgText)"
    } elseif ($sceneError) {
        $reason = "scene could not start ($sceneError)"
    } elseif ($proc -and -not $ready -and $proc.HasExited) {
        # 场景程序在截屏之前就结束了（建窗口失败、参数被拒、进不了独占全屏等）。不截屏，这一行判失败，
        # 写出退出码、场景自己报的错与启动之前的前台窗口。
        $sceneExit = $proc.ExitCode
        $earlyText = if (Test-Path -LiteralPath $sceneOut) { Get-Content -LiteralPath $sceneOut -Raw } else { '' }
        $reason = Get-EarlyExitReason $sceneExit (Get-SceneErrorLine $earlyText) $fgText
    } elseif ($proc -and -not $ready) {
        # 场景程序还在运行，要截的那一段却没有等到。不截屏：截到的不会是那一段的画面。
        $reason = "scene did not reach '$($spec.Pattern)' in $($spec.WaitSec) s"
    } else {
        $dumpPrefix = if ($Dump -and $MethodName -notlike 'rec-*') { Join-Path $Out "cap-$MethodName" } else { '' }
        $capArgs = Get-CapProbeArgs $spec $MethodName $dumpPrefix
        $capSeconds = Get-MethodCaptureSeconds $spec $MethodName
        # 截屏期间场景进程的用户态日志从这里起算（desktop 场景没有场景进程）。
        $sceneUmdMark = if ($proc) { Get-SceneUmdMark $proc.Id } else { $null }
        # capprobe 自己的环境变量（录屏打开用户态驱动的详细档，Get-CapProbeEnv）：启动之后立即恢复，场景程序已经起来了。
        $savedCapEnv = Set-SceneEnv (Get-CapProbeEnv $MethodName)
        try {
            $start = Start-Checked $capExe ($capArgs -join ' ') $capOut $capErr
        } finally {
            Restore-SceneEnv $savedCapEnv
        }
        $capProc = $start.Proc
        if (-not $capProc) {
            $reason = "capprobe could not start ($($start.Error))"
        } else {
            # 截取秒数加启动与读回的时间；超时即杀掉，按失败记录。这段等待计入 Get-RunBudget。
            # 在这段上限之内边等边看 capprobe 的输出，取帧循环一结束就记下场景程序是否还在运行（wb 不看）。
            $capWatch = [Diagnostics.Stopwatch]::StartNew()
            $goneAtCaptureEnd = $null
            $endPattern = Get-CaptureEndPattern $MethodName
            if ($endPattern) {
                $goneAtCaptureEnd = Wait-CaptureEnd $capProc $capOut $proc ($capSeconds + 60) $endPattern
            }
            $leftMs = [int][Math]::Max(0, ($capSeconds + 60) * 1000 - $capWatch.ElapsedMilliseconds)
            if (-not $capProc.WaitForExit($leftMs)) {
                $capProc.Kill()
                $capProc.WaitForExit()
            }
            $capExit = $capProc.ExitCode
            $capRan = $true
            # 截屏一结束就记下场景程序是否还在运行，之后的读文件与判读不计入这段时间（录屏取取帧结束时的状态）。
            $sceneGone = Resolve-SceneGone $MethodName $goneAtCaptureEnd ([bool]($proc -and $proc.HasExited))
            $sceneUmdLines = Save-SceneUmdCapture $sceneUmdMark $Out $MethodName
            if ($MethodName -like 'rec-*') { $capUmd = Save-CapUmdLog $capProc.Id $Out $MethodName }
            if ($MethodName -in @('rec-hw', 'rec-hw-gpu')) { $capUmd12 = Save-CapUmdLog $capProc.Id $Out $MethodName -Prefix 'd3d12umd' }
            $capText = if (Test-Path -LiteralPath $capOut) { Get-Content -LiteralPath $capOut -Raw } else { '' }
            $capOutLines = Get-CapOutLines $capText
            $res = Read-CapResult $capText
            $frames = $res.Frames
            $app = $res.App
            $black = $res.Black
            $stale = $res.Stale
            $other = $res.Other
            $frame = Resolve-FrameVerdict $Scene $MethodName $res
            $frameVerdict = $frame.Verdict
            $reason = $frame.Reason
            if ($frameVerdict -eq 'FAIL' -and -not $res.Reason) { $reason = "capprobe exit $capExit" }
            # 整屏底色的场景另判每帧的底色占比；capprobe 判失败或 SKIP 时保留它的结论与原因。
            if ($spec.ContainsKey('MinBg') -and $frameVerdict -eq 'PASS') {
                $fillWhy = Resolve-FillVerdict (Measure-SceneFill $capText $spec.MinBg) $spec.MinBg
                if ($fillWhy) { $frameVerdict = 'FAIL'; $reason = $fillWhy }
            }
            # 场景程序在截屏结束之前就退出了：截到的帧不全是场景，不按帧的结论算通过。
            if ($sceneGone) {
                $alive = Resolve-SceneAlive $frameVerdict $reason $true $proc.ExitCode
                $frameVerdict = $alive.Verdict
                $reason = $alive.Reason
            }
        }
    }

    # 等场景程序退出。它自己要收尾（释放交换链、退全屏），给足时间；超时就杀掉，退出码记为 -1。
    # 这段等待计入 Get-RunBudget。
    if ($proc) {
        if (-not $proc.HasExited) {
            if (-not $proc.WaitForExit(60000)) {
                $proc.Kill()
                $proc.WaitForExit()
                $sceneExit = -1
            }
        }
        if ($null -eq $sceneExit) { $sceneExit = $proc.ExitCode }
    }
    $sceneText = if ($proc -and (Test-Path -LiteralPath $sceneOut)) { Get-Content -LiteralPath $sceneOut -Raw } else { $sceneText }

    # dswap 另比对方块位置：各层标记的屏上横坐标由场景程序 d3d11probe 打出（dswap slice k marker x=），
    # capprobe 的输出里没有这些行，因此从场景输出取标记。场景程序已退出，读到的都是完整的行。
    # capprobe 自判 SKIP（接口不可用、退出 2）时不比对：那一段本来就没有可判的帧，比下去会把本应记为 SKIP 的结果算成 FAIL。
    if ($capRan -and $Scene -eq 'dswap' -and $frameVerdict -ne 'SKIP') {
        $markers = Get-SliceMarkers $sceneText
        if (-not $markers.Count) {
            $frameVerdict = 'FAIL'
            $reason = 'no slice marker in the scene output'
        } else {
            $ms = Measure-SliceMatch $capText $markers $script:Mon.Left
            $sliceText = "CAPSLICE matched=$($ms.Matched) unmatched=$($ms.Unmatched)"
            if ($ms.Unmatched -gt 0) {
                $frameVerdict = 'FAIL'
                $reason = "slice marker mismatch (unmatched=$($ms.Unmatched))"
            }
        }
    }

    # 一个场景 × 截法最后一次读场景输出的一部分行写进日志：翻页状态、模式计数与结果行。
    $keep = @(($sceneText -split "`r?`n") | Where-Object { $_ -match 'TEST |RESULT |mode |dswap present|slice |frames |fullscreen|seg[123]' })

    # 内核日志增量与用户态日志增量，写进 -Out 目录，作为证据取回。
    $kmdLines = @()
    $kmdProblems = @()
    $kidx = 0
    foreach ($mark in $kmdMarks) {
        $kidx++
        # 这一份内核日志在记快照时还不存在：没有增量可取，跳过；序号仍按 $KernelLogs 的顺序。
        if (-not $mark) { continue }
        $delta = Get-FileTail $mark
        $kmdLines += $delta
        $kmdProblems += Get-KernelProblems $delta
        $name = [IO.Path]::GetFileNameWithoutExtension($mark.Path)
        $dst = Join-Path $Out "kernel-$MethodName-$kidx-$name.txt"
        [IO.File]::WriteAllLines($dst, [string[]]$delta, $Utf8)
        $kmdDeltas += [pscustomobject]@{ Name = (Split-Path -Leaf $dst); Lines = $delta }
    }
    $kernelReason = ($kmdProblems | Where-Object { $_.Reason } | ForEach-Object { $_.Reason }) -join ', '
    # 逐项累加：两份内核日志都不在时 $kmdProblems 为空，Measure-Object 不输出对象，严格模式下取 .Sum 报错。
    $eSum = 0
    $faultSum = 0
    $tdrSum = 0
    foreach ($kp in $kmdProblems) { $eSum += $kp.E; $faultSum += $kp.Fault; $tdrSum += $kp.Tdr }
    $umdFiles = Save-UmdDelta $umdMark $Out $MethodName

    # 内核的问题改这一行的 verdict 与原因；帧数照实打印，方便与截图对照。
    $row = New-CapRow -SceneName $Scene -MethodName $MethodName -ArchName $Arch -Frames $frames -App $app `
        -Black $black -Stale $stale -Other $other -FrameVerdict $frameVerdict -Reason $reason -KernelReason $kernelReason
    # 录屏判 FAIL 时的现场段，由 Invoke-CapCheck 在所有 CAPCHECK 行之后打印。每一行结果都带 Diag（严格模式下不能取
    # 不存在的属性），不要现场时为空。
    $diag = @()
    if (Test-RecDiagWanted $MethodName $capRan $row.Verdict) {
        $diag = Get-RecDiagBlock $MethodName (Split-Path -Leaf $capOut) $capText $capUmd.Name ([string[]]@($capUmd.Lines)) $kmdDeltas $capUmd12
    }
    $row | Add-Member -NotePropertyName Diag -NotePropertyValue $diag
    if ($keep.Count) { [IO.File]::WriteAllLines((Join-Path $Out "scene-$MethodName-lines.txt"), [string[]]$keep, $Utf8) }

    Say ("CAPRUN scene={0} method={1} scene_exit={2} cap_exit={3}" -f $Scene, $MethodName,
        $(if ($null -eq $sceneExit) { 'none' } else { $sceneExit }), $(if ($null -eq $capExit) { 'none' } else { $capExit }))
    if ($sliceText) { Say $sliceText }
    Say ("CAPLOG scene={0} method={1} kmd_lines={2} kmd_e={3} kmd_fault={4} kmd_tdr={5} umd_files={6} scene_umd_lines={7}" -f
        $Scene, $MethodName, $kmdLines.Count, [int]$eSum, [int]$faultSum, [int]$tdrSum, $umdFiles, $sceneUmdLines)
    if ($MethodName -like 'rec-*') { Say (Format-RecUmdLine $Scene $MethodName ([string[]]@($capUmd.Lines))) }
    # wb 与 rec-* 时把 capprobe 的判读行原样转出，切片判据按 CAPOUT 行取端口号、编码器与系统状态。
    foreach ($l in $capOutLines) { Say ("CAPOUT {0}" -f $l) }
    return $row
}

# ---- 整个运行 ---------------------------------------------------------------------------------------------------------
function Invoke-CapCheck {
    $methods = Split-Methods $Method
    if (-not (Test-Path -LiteralPath $Out)) { New-Item -ItemType Directory -Force $Out | Out-Null }
    Say ("CAPINFO scene={0} arch={1} methods={2} out={3}" -f $Scene, $Arch, ($methods -join ','), $Out)
    if ($script:SceneEnvPairs.Count) { Say ("CAPINFO scene_env={0}" -f ($script:SceneEnvPairs -join ',')) }
    if ($Dump) { Say ("CAPINFO dump={0}" -f (Join-Path $Out 'cap-<method>-<verdict>.png')) }
    $mons = Get-Monitors
    if (-not $mons.Count) {
        Say 'ERROR: EnumDisplayMonitors found no monitor in session 1 (no interactive desktop?)'
        Say 'RESULT pass=0 fail=0 skip=0 exit=2'
        return 2
    }
    foreach ($m in $mons) {
        Say ("CAPMON monitor[{0}] {1}x{2} at ({3},{4}) primary={5}" -f $m.Index, $m.Width, $m.Height, $m.Left, $m.Top, [int]$m.Primary)
    }
    Say ("CAPMON dpi={0}" -f $script:DpiText)
    if ($NonPrimary) {
        # 不是主屏的那一台：开发板拓扑是主屏 Linkr 加另一台 Pixio，切片按能力认 Pixio，不假定接法。
        # 恰好一台时才运行；两台都不是主屏（没有主屏）或有两台以上（第三台）时写出 CAPMON 表并以 4 退出。
        $others = @($mons | Where-Object { -not $_.Primary })
        if ($others.Count -ne 1) {
            Say ("ERROR: -NonPrimary needs exactly one monitor that is not the primary: {0} found (see CAPMON lines above)" -f
                $others.Count)
            Say 'RESULT pass=0 fail=0 skip=0 exit=4'
            return 4
        }
        $script:Mon = $others[0]
    } else {
        $script:Mon = Select-Monitor $mons $Display
        if (-not $script:Mon) {
            Say ("ERROR: -display {0} is out of range: {1} monitor(s) found" -f $Display, $mons.Count)
            Say 'RESULT pass=0 fail=0 skip=0 exit=4'
            return 4
        }
    }
    # 场景程序与三种截屏的 -display 用同一个序号；-NonPrimary 选中另一台时序号跟着换。
    $script:SceneDisplay = if ($NonPrimary) { [int]$script:Mon.Index } elseif ($Display -ge 1) { $Display } else { 0 }
    Say ("CAPMON selected monitor[{0}] {1}x{2} at ({3},{4})" -f $script:Mon.Index, $script:Mon.Width, $script:Mon.Height,
        $script:Mon.Left, $script:Mon.Top)
    $script:SelfPids = Get-SelfPids

    $pass = 0
    $fail = 0
    $skip = 0
    $rows = @()
    foreach ($m in $methods) {
        $row = Invoke-MethodRun -MethodName $m
        $rows += $row
        Say $row.Line
        switch ($row.Verdict) {
            'PASS' { $pass++ }
            'SKIP' { $skip++ }
            default { $fail++ }
        }
    }
    foreach ($row in $rows) {
        [IO.File]::AppendAllText((Join-Path $Out 'summary.txt'), "$($row.Line)`r`n", $Utf8)
    }
    # 录屏失败的现场段放在全部 CAPCHECK 行之后、RESULT 行之前（Get-RecDiagBlock）：分拣的摘录取每个文件里含 FAIL 的
    # 前 3 行，现场段在后面就挤不掉结论行。
    foreach ($row in $rows) {
        foreach ($l in @($row.Diag)) { Say $l }
    }
    Say ("RESULT pass={0} fail={1} skip={2}" -f $pass, $fail, $skip)
    if ($fail -gt 0) { return 1 }
    return 0
}

# 截法列表：逗号分隔，去空白、转小写，去重保序。
function Split-Methods([string]$Text) {
    $out = @()
    foreach ($p in $Text.Split(',')) {
        $v = $p.Trim().ToLowerInvariant()
        if ($v -and -not ($out -contains $v)) { $out += $v }
    }
    return , $out
}

# ---- 自测 -------------------------------------------------------------------------------------------------------------
# 四段录好的 capprobe 输出（一段通过、一段含黑帧、一段 0 帧、一段帧数不足）与一段 -dswap 的 marker 行。
# 用它核汇总行、放宽的判定与 CAPSLICE 行的计算，不截屏、不启动任何程序。
# 门槛与格式取自 mesa/tests/capprobe/capprobe.c 与 docs/testing/board/graphics-probes/README.md。
$SelfTestPassText = @'
CAPFRAME method=dda n=1 t_ms=112 verdict=app bg=99.4 block=544,516,48,48 black=0.0
CAPFRAME method=dda n=11 t_ms=1114 verdict=app bg=99.2 block=560,516,48,48 black=0.0
TEST cap_dda PASS frames=12 app=12 black=0 stale=0 other=0 timeouts=0 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
$SelfTestBlackText = @'
CAPFRAME method=wgc n=1 t_ms=120 verdict=black bg=0.0 block=none black=100.0
CAPFRAME method=wgc n=2 t_ms=220 verdict=black bg=0.0 block=none black=100.0
TEST cap_wgc FAIL frames=2 app=0 black=2 stale=0 other=0 timeouts=8 lost=0 reason=black frames present
RESULT pass=0 fail=1 skip=0 exit=1
'@
$SelfTestEmptyText = @'
TEST cap_wgc FAIL frames=0 app=0 black=0 stale=0 other=0 timeouts=25 lost=0 reason=too few frames
RESULT pass=0 fail=1 skip=0 exit=1
'@
# 静止桌面上 dda 也能截到几帧，但不足 -minframes（缺省 10），帧数不为 0，原因同样是 too few frames。
$SelfTestFewText = @'
TEST cap_dda FAIL frames=4 app=4 black=0 stale=0 other=0 timeouts=21 lost=0 reason=too few frames
RESULT pass=0 fail=1 skip=0 exit=1
'@
$SelfTestSceneText = @'
    dswap slice 0 marker x=544 y=516 size=48 hr=0x00000000
    dswap slice 1 marker x=736 y=516 size=48 hr=0x00000000
    dswap slice 2 marker x=928 y=516 size=48 hr=0x00000000
    dswap slice 3 marker x=1120 y=516 size=48 hr=0x00000000 ok      0.025 ms
'@
# 三帧落在标记位置上（736 差 3、1120 正好），一帧偏 12 像素不算匹配。
$SelfTestCapText = @'
CAPFRAME method=dda n=1 t_ms=112 verdict=app bg=99.0 block=544,516,48,48 black=0.0
CAPFRAME method=dda n=11 t_ms=612 verdict=app bg=99.0 block=739,516,48,48 black=0.0
CAPFRAME method=dda n=21 t_ms=1112 verdict=app bg=99.0 block=940,516,48,48 black=0.0
CAPFRAME method=dda n=31 t_ms=1612 verdict=app bg=99.0 block=1120,516,48,48 black=0.0
TEST cap_dda PASS frames=32 app=32 black=0 stale=0 other=0 timeouts=0 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
# fsfront 的两段 capprobe 输出（-expect none）：开发板实测各帧 bg=0.0、capprobe 判 PASS；对照段每帧 bg=99.0。
$SelfTestFillLowText = @'
CAPFRAME method=wgc n=1 t_ms=110 verdict=other bg=0.0 block=none black=0.0
CAPFRAME method=wgc n=2 t_ms=160 verdict=other bg=0.0 block=none black=0.0
TEST cap_wgc PASS frames=2 app=0 black=0 stale=0 other=2 timeouts=0 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
$SelfTestFillOkText = @'
CAPFRAME method=dda n=1 t_ms=110 verdict=other bg=99.0 block=none black=0.0
CAPFRAME method=dda n=2 t_ms=160 verdict=other bg=99.0 block=none black=0.0
TEST cap_dda PASS frames=2 app=0 black=0 stale=0 other=2 timeouts=0 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
# 内核行。换出钩子的 I 级说明行是开发板实测的那一句（本地址、进程号与计数按 driver/paging.c 的格式补全），
# vm 与 mmu 两行是开发板实测的一次页错误；W 级说明行、上报行与 hwq 计数行按驱动源文件的格式构造。
$SelfTestEvictLineI = '[  512.125000] I pg resv evict hook: process FFFFB00C1D2E4080 (pid 0000000000001A2C) vm 25 AS6 ' +
    'active 1: reservation about to be unlinked with group(s) on CSG slots: 1 idle group(s) suspended off their slots ' +
    'before the entry is written (not a fault; they bind again once the reservation is relinked), 0 kept with jobs in ' +
    'flight (an MMU fault on the reservation goes to the page-fault path), 0 kept for other reasons'
$SelfTestEvictLineW = $SelfTestEvictLineI.Replace('] I pg', '] W pg').Replace(', 0 kept with jobs', ', 1 kept with jobs')
$SelfTestHwqCountLine = '[  600.000001] W hwq: resume hw engine node 0: reset window closed: held 1 completion report(s) ' +
    '(DMA_COMPLETED or DMA_PAGE_FAULTED 1, max fence 77; DMA_PREEMPTED 0, fence 0; fence signaled 0, max progress value 0), ' +
    'dropped 0 engine timeout(s); replayed: DMA_COMPLETED yes, DMA_PREEMPTED no (last completed 76), MONITORED_FENCE_SIGNALED no'
$SelfTestVmFaultLine = '[  700.000100] E vm: unhandled page fault in AS6 (vm 25) at va 0000010464000000'
$SelfTestMmuFaultLine = '[  700.000050] E mmu: AS6 fault status=206002c0 (exception 0xc0, access 2, slave, source 0x2060) ' +
    'addr=0000010464000000 extra=0000000000000000'
$SelfTestReportLine = '[  700.000300] W pagefault: DMA_PAGE_FAULTED fence 5168 va 10464000000 flags 0x0 level 0 ' +
    'process FFFFB00C1D2E4080 (reported in retire order)'
$SelfTestVopFaultLine = '[  812.000001] W vopmmu: grp0 fault: 3 page fault(s) and 0 bus error(s) since the last vertical sync; ' +
    'last iova 0x1a2b3000'
$SelfTestVopStormLine = '[  812.016700] W vopmmu: page fault storm: grp1 passed 64 page faults since the last vertical sync, ' +
    'last iova 0x1a2b3000; the fault interrupt is masked until it clears'
$SelfTestVencNoJobLine = '[  901.000001] W video: venc page fault group 0 addr 0x20000000 with no job in flight: counted, ' +
    'not reported (there is no fence)'
# 单引擎复位的两行是开发板实测的同一次复位。
$SelfTestResetEngineSnapLine = '[  172.965615] I tdr: ResetEngine node 0: fences last completed 5426, last submitted 5427, ' +
    'last aborted 5427, engine reset count 1'
$SelfTestResetEngineLine = '[  172.965618] W tdr: ResetEngine node 0: done in 34 us: 1 group(s) terminated, last aborted ' +
    'fence 5427 (completed 5426), firmware kept running'
# fsfront 的一段：第 2 行没有 bg=，第 3 行截断在 bg= 处（按 capprobe 的 CAPFRAME 格式构造）。
$SelfTestFillCutText = @'
CAPFRAME method=dda n=1 t_ms=110 verdict=other bg=99.0 block=none black=0.0
CAPFRAME method=dda n=2 t_ms=160 verdict=other block=none black=0.0
CAPFRAME method=dda n=3 t_ms=210 verdict=other bg=
TEST cap_dda PASS frames=3 app=0 black=0 stale=0 other=3 timeouts=0 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
# 画面回读（wb）的三段 capprobe 输出，按 cap_wb.c 的输出格式构造（开发板尚未运行）：
#   通过的一段取 3 帧、判过 3 帧；开关 DiagPhysAccess 为 0 时校准被拒、capprobe 判 SKIP；
#   尾部被写（tail_dirty=1024）时第一帧就判失败，TEST 行的 frames=0、原因是驱动回的固定英文名。
$SelfTestWbPassText = @'
capprobe wb display 2 gdi=\\.\DISPLAY2 luid=00000000:0000abcd target=1 port=1
capprobe wb calibrate port=1 vp=1 polarity=vendor reason=ok
capprobe wb capture n=1 port=1 vp=1 src=3840x2160 out=1920x1080 scale_x=1 ythrow=1 polarity=vendor fs_waited=1 us=812 wb_raw=0x0/0x20 vp_raw=0x0/0x0 tail_dirty=0 reason=ok
capprobe wb map desktop=1920x1080 out=1920x1080 region=0,0,1920,1080
capprobe wb capture n=2 port=1 vp=1 src=3840x2160 out=1920x1080 scale_x=1 ythrow=1 polarity=vendor fs_waited=1 us=790 wb_raw=0x0/0x20 vp_raw=0x0/0x0 tail_dirty=0 reason=ok
capprobe wb capture n=3 port=1 vp=1 src=3840x2160 out=1920x1080 scale_x=1 ythrow=1 polarity=vendor fs_waited=1 us=805 wb_raw=0x0/0x20 vp_raw=0x0/0x0 tail_dirty=0 reason=ok
TEST cap_wb PASS frames=3 judged=3 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
$SelfTestWbSkipText = @'
capprobe wb display 1 gdi=\\.\DISPLAY1 luid=00000000:0000abcd target=0 port=0
capprobe wb calibrate port=0 vp=2 polarity=unknown reason=DiagPhysAccess is not 1
TEST cap_wb SKIP frames=0 reason=DiagPhysAccess is not 1
RESULT pass=0 fail=0 skip=1 exit=2
'@
$SelfTestWbFailText = @'
capprobe wb display 2 gdi=\\.\DISPLAY2 luid=00000000:0000abcd target=1 port=1
capprobe wb calibrate port=1 vp=1 polarity=vendor reason=ok
capprobe wb capture n=1 port=1 vp=1 src=3840x2160 out=1920x1080 scale_x=1 ythrow=1 polarity=vendor fs_waited=2 us=1610 wb_raw=0x0/0x20 vp_raw=0x0/0x0 tail_dirty=1024 reason=the buffer tail was written past the expected size
TEST cap_wb FAIL frames=0 reason=the buffer tail was written past the expected size
RESULT pass=0 fail=1 skip=0 exit=1
'@
# 录屏（rec）的两段 capprobe 输出，按 cap_rec.c 与 hmftenc 的输出行构造（开发板尚未运行）：
#   sw-cpu 通过的一段写入 311 帧、读回 311 帧；缺省开关下 rec-hw 找不到硬件编码器，判 SKIP。
$SelfTestRecPassText = @'
REC stage=setup ok ms=64
REC stage=capture ok ms=10032
REC encoder="Microsoft H264 Video Encoder MFT" hardware_url=- manager=none
REC transform[0] category=MFT_CATEGORY_VIDEO_ENCODER name="Microsoft H264 Video Encoder MFT" hardware_url=-
REC-ENUM hardware count=1 hr=0x00000000
REC-ENUM hardware item=0 name="Microsoft AVC DX12 Encoder HMFT"
REC-APPREC hr=0x00000000 can_record=1 can_record_timespan=1
REC stage=write ok ms=9980
REC written=311 readback=311 first=app last=app dx=0 dy=0
TEST cap_rec_sw-cpu PASS written=311 readback=311 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@
$SelfTestRecSkipText = @'
REC stage=setup ok ms=61
REC-ENUM hardware count=0 hr=0x00000000
REC-ENUM hardware item=0 name="Microsoft AVC DX12 Encoder HMFT"
TEST cap_rec_hw SKIP written=0 readback=0 reason=no hardware H.264 encoder accepts NV12 (the HMFT reports the D3D12 video encode switches are off)
RESULT pass=0 fail=0 skip=1 exit=2
'@
# 开发板实测的 rec-sw-gpu capprobe 输出：REC 各行取自转出的 CAPOUT 行（去掉前缀），TEST 与
#   RESULT 两行按 cap_rec.c 的 rec_watchdog 写法补上。取帧约 16 秒时结束（场景第 1 段 20 秒），Finalize 卡到
#   看门狗的 30 秒，场景在这期间按自己的时长退出。
$SelfTestRecFinalizeTimeoutText = @'
REC-ENUM hardware count=1 hr=0x00000000
REC-ENUM hardware item=0 name="Microsoft AVC DX12 Encoder HMFT"
REC-ENUM software count=1 hr=0x00000000
REC-ENUM software item=0 name="H264 Encoder MFT"
REC-APPREC hr=0x80070490 call=IAppRecordingManager::GetStatus
REC stage=setup ok ms=344
REC file="C:\Users\<user>\AppData\Local\Temp\capprobe-rec-8716.mp4"
REC encoder="-" hardware_url=- manager=d3d11
REC transform[0] category=video-processor name="-" hardware_url=-
REC transform[1] category=video-encoder name="-" hardware_url=-
REC stage=encoder-create ok ms=2046
REC stage=capture ok ms=2001
REC stage=write ok ms=8875
REC stage=finalize FAIL call=watchdog hr=0x800705B4
TEST cap_rec_sw-gpu FAIL written=15 reason=stage timeout
RESULT pass=0 fail=1 skip=0 exit=1
'@

# 三种截屏的 capprobe 输出（mpo 场景的 wgc）：带取帧开始与结束两行，结束行之后是拆会话与汇总。帧数取自开发板 12-07
#   window-capture 的 CAPCHECK 行（36 帧全是 app）；板上的 cap-wgc.txt 没有取回，其余数字是写法示例。
$SelfTestWgcCaptureEndText = @'
    capprobe mode method=wgc monitor[1] 1920x1080 region=480,270,960,540 expect=scene minframes=10
    capprobe wgc item 1920x1080 hr=0x00000000
    capprobe wgc session hr=0x00000000
    capprobe capture starts, setup took 2310 ms
    capprobe capture ends after 6004 ms
    capprobe wgc session Close hr=0x00000000
    capprobe wgc frame pool Close hr=0x00000000
    capprobe timing frames=36 copy_to_staging_and_map_ms=1420 copy_out_ms=310 judge_ms=650 (totals over the run)
TEST cap_wgc PASS frames=36 app=36 black=0 stale=0 other=0 timeouts=24 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
'@

# rec-hw 没选中本项目 HMFT 时的输出（写法按 cap_rec.c：REC-ENUM approved 一组、选中的变换链、REC-HWTRY 逐步与结论）。
#   前半段取自开发板 record-hwenc 的 cap-rec-hw.txt，REC-ENUM approved 与 REC-HWTRY 是写法示例。
$SelfTestRecHwTryText = @'
REC-ENUM hardware count=1 hr=0x00000000
REC-ENUM hardware item=0 name="Microsoft AVC DX12 Encoder HMFT"
REC-ENUM software count=1 hr=0x00000000
REC-ENUM software item=0 name="H264 Encoder MFT"
REC-ENUM approved count=0 hr=0x00000000
REC stage=setup ok ms=469
REC file="C:\Users\<user>\AppData\Local\Temp\capprobe-rec-11148.mp4"
REC encoder="-" hardware_url=- manager=d3d12
REC transform[0] category=video-encoder name="-" hardware_url=-
REC-HWTRY step=MFTEnumEx hr=0x00000000 count=1
REC-HWTRY step=IMFActivate::ActivateObject hr=0x00000000
REC-HWTRY step=MF_TRANSFORM_ASYNC_UNLOCK hr=0x00000000
REC-HWTRY step=MFT_MESSAGE_SET_D3D_MANAGER hr=0x00000000
REC-HWTRY step=IMFTransform::SetOutputType hr=0x00000000
REC-HWTRY step=IMFTransform::SetInputType hr=0x00000000
REC-HWTRY result=accepted
REC stage=encoder-create FAIL call=IMFSinkWriterEx::GetTransformForStream hr=0x80004005
TEST cap_rec_hw FAIL written=0 readback=0 reason=the selected encoder is not "Microsoft AVC DX12 Encoder HMFT"
RESULT pass=0 fail=1 skip=0 exit=1
'@

function Test-Case([string]$Name, [bool]$Ok, [string]$Detail) {
    Say ("SELFTEST {0} {1} {2}" -f $Name, $(if ($Ok) { 'PASS' } else { 'FAIL' }), $Detail)
    if ($Ok) { $script:StPass++ } else { $script:StFail++ }
    return $Ok
}
function Invoke-SelfTest {
    $script:StPass = 0
    $script:StFail = 0
    $ok = $true

    # 1. 通过的一段：汇总行照 capprobe 的字段解析，生成的 CAPCHECK 行带同样的计数。
    $r = Read-CapResult $SelfTestPassText
    $frame = Resolve-FrameVerdict 'dflip' 'dda' $r
    $row = New-CapRow -SceneName 'dflip' -MethodName 'dda' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $good = ($r.Verdict -eq 'PASS' -and $r.Frames -eq 12 -and $r.App -eq 12 -and $r.Black -eq 0 -and
        $row.Verdict -eq 'PASS' -and $row.Line -match 'frames=12 app=12 black=0 ' -and $row.Line -match 'verdict=PASS reason=none')
    $ok = (Test-Case 'summary-pass' $good $row.Line) -and $ok

    # 2. 含黑帧的一段：判失败，黑帧数与前缀都照实带出来。
    $r = Read-CapResult $SelfTestBlackText
    $frame = Resolve-FrameVerdict 'dflip' 'wgc' $r
    $row = New-CapRow -SceneName 'dflip' -MethodName 'wgc' -ArchName 'x64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $good = ($r.Verdict -eq 'FAIL' -and $r.Black -eq 2 -and $row.Verdict -eq 'FAIL' -and
        $row.Line -match 'black=2 ' -and $row.Line -match 'reason=black frames present')
    $ok = (Test-Case 'summary-black' $good $row.Line) -and $ok

    # 3. 放宽的范围：desktop 场景用 dda 或 wgc 时，帧数不足（0 帧与不足 -minframes）都判 SKIP、reason=no desktop update；
    #    同样的输出在 gdi（BitBlt 必有帧）与别的场景（场景程序在动）仍判失败。
    $r = Read-CapResult $SelfTestEmptyText
    $zeroWgc = Resolve-FrameVerdict 'desktop' 'wgc' $r
    $r = Read-CapResult $SelfTestFewText
    $fewDda = Resolve-FrameVerdict 'desktop' 'dda' $r
    $fewWgc = Resolve-FrameVerdict 'desktop' 'wgc' $r
    $fewGdi = Resolve-FrameVerdict 'desktop' 'gdi' $r
    $fewScene = Resolve-FrameVerdict 'dflip' 'dda' $r
    $fewRow = New-CapRow -SceneName 'desktop' -MethodName 'dda' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $fewDda.Verdict -Reason $fewDda.Reason
    $good = ($zeroWgc.Verdict -eq 'SKIP' -and $zeroWgc.Reason -eq 'no desktop update' -and
        $fewDda.Verdict -eq 'SKIP' -and $fewDda.Reason -eq 'no desktop update' -and
        $fewWgc.Verdict -eq 'SKIP' -and $fewWgc.Reason -eq 'no desktop update' -and
        $fewRow.Line -match 'verdict=SKIP reason=no desktop update' -and
        $fewGdi.Verdict -eq 'FAIL' -and $fewGdi.Reason -eq 'too few frames' -and
        $fewScene.Verdict -eq 'FAIL' -and $fewScene.Reason -eq 'too few frames')
    $ok = (Test-Case 'desktop-skip' $good ("{0} | gdi={1}/{2} dflip={3}/{4}" -f $fewRow.Line,
        $fewGdi.Verdict, $fewGdi.Reason, $fewScene.Verdict, $fewScene.Reason)) -and $ok

    #    黑帧不在放宽之列：desktop 场景用 dda，capprobe 因黑帧判失败时仍判 FAIL，原因照带（对照另一种原因）。
    $r = Read-CapResult $SelfTestBlackText
    $blackDda = Resolve-FrameVerdict 'desktop' 'dda' $r
    $blackRow = New-CapRow -SceneName 'desktop' -MethodName 'dda' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $blackDda.Verdict -Reason $blackDda.Reason
    $good = ($blackDda.Verdict -eq 'FAIL' -and $blackDda.Reason -eq 'black frames present' -and
        $blackRow.Line -match 'verdict=FAIL reason=black frames present')
    $ok = (Test-Case 'desktop-black' $good $blackRow.Line) -and $ok

    # 4. 正中区域：1920×1080 在 (0,0) 时是 480,270,960,540；第二个口在 (1920,0) 时横坐标跟着平移。
    $mon = [pscustomobject]@{ Left = 0; Top = 0; Width = 1920; Height = 1080 }
    $reg1 = Get-CenterRegion $mon
    $mon2 = [pscustomobject]@{ Left = 1920; Top = 0; Width = 1920; Height = 1080 }
    $reg2 = Get-CenterRegion $mon2
    $good = ($reg1.X -eq 480 -and $reg1.Y -eq 270 -and $reg1.W -eq 960 -and $reg1.H -eq 540 -and $reg2.X -eq 2400)
    $ok = (Test-Case 'center-region' $good ("{0},{1},{2},{3} | {4},{5}" -f $reg1.X, $reg1.Y, $reg1.W, $reg1.H, $reg2.X, $reg2.Y)) -and $ok

    # 5. 方块位置比对：标记从场景程序的输出取（capprobe 的输出里没有），屏上坐标相差 3 像素的一帧算匹配
    #    （容差 4），差 12 像素的一帧算不匹配。
    $markers = Get-SliceMarkers $SelfTestSceneText
    $noMarkers = Get-SliceMarkers $SelfTestCapText
    $ms = Measure-SliceMatch $SelfTestCapText $markers 0
    $good = ($markers.Count -eq 4 -and $markers[1] -eq 736 -and $noMarkers.Count -eq 0 -and
        $ms.Matched -eq 3 -and $ms.Unmatched -eq 1)
    $ok = (Test-Case 'slice-match' $good ("markers={0} from-cap-output={1} matched={2} unmatched={3}" -f
        $markers.Count, $noMarkers.Count, $ms.Matched, $ms.Unmatched)) -and $ok

    # 6. 内核增量：页错误与超时恢复各自判失败，统计行（sched counts）不算。
    $clean = Get-KernelProblems @('[  12.3] I sched counts jobs=3', '[  12.4] W something slow')
    $dirty = Get-KernelProblems @($SelfTestVmFaultLine,
        '[  13.2] E tdr: ResetFromTimeout: engine 0, HwState READY, fence submitted 9 completed 8')
    $good = (-not $clean.Reason -and $dirty.Reason -match 'kernel page fault' -and $dirty.Reason -match 'kernel timeout recovery')
    $ok = (Test-Case 'kernel-problems' $good "$($clean.Reason) | $($dirty.Reason)") -and $ok

    #    不是故障的说明行与计数行都不算：换出钩子的 I 级说明行（开发板实测，旧判法据此把两个架构的
    #    desktop/gdi、mpo/wgc、mpoyuv/wgc 共 6 行判成 kernel page fault，各行 kmd_e=0），有在途作业时同一句的
    #    W 级写法，hwq 的计数行，DDI 返回行。
    $notes = Get-KernelProblems @($SelfTestEvictLineI, $SelfTestEvictLineW, $SelfTestHwqCountLine,
        '[  14.1] I ddi: ResetFromTimeout -> STATUS_SUCCESS')
    $good = ($notes.Fault -eq 0 -and $notes.Tdr -eq 0 -and $notes.E -eq 0 -and -not $notes.Reason)
    $ok = (Test-Case 'kernel-notes-not-faults' $good ("fault={0} tdr={1} e={2}" -f $notes.Fault, $notes.Tdr, $notes.E)) -and $ok

    #    真实的页错误行逐条判中：开发板实测的 vm 与 mmu 两行，上报给系统的 DMA_PAGE_FAULTED 行，显示 vop_mmu 的
    #    两行（W 级，不进 E 计数）与视频引擎的 W 级行（按 driver/vopmmu.c、vdec.c 的格式构造）。
    $each = @($SelfTestVmFaultLine, $SelfTestMmuFaultLine, $SelfTestReportLine, $SelfTestVopFaultLine, $SelfTestVopStormLine,
        $SelfTestVencNoJobLine) | ForEach-Object { (Get-KernelProblems @($_)).Fault }
    $good = (($each -join ',') -eq '1,1,1,1,1,1')
    $ok = (Test-Case 'kernel-fault-lines' $good ($each -join ',')) -and $ok

    #    单引擎复位按超时恢复判（系统 TDR 的第一步），开发板实测的成功行；同一次复位的 I 级快照行不算。
    $er = Get-KernelProblems @($SelfTestResetEngineLine, $SelfTestResetEngineSnapLine)
    $good = ($er.Tdr -eq 1 -and $er.Fault -eq 0 -and $er.Reason -eq 'kernel timeout recovery')
    $ok = (Test-Case 'kernel-reset-engine' $good ("tdr={0} fault={1} reason={2}" -f $er.Tdr, $er.Fault, $er.Reason)) -and $ok

    #    fsfront 的逐帧底色：各帧 bg=0.0 判失败（开发板实测，三种截法相同），bg=99.0 判通过，没有帧行判失败。
    $fillLow = Resolve-FillVerdict (Measure-SceneFill $SelfTestFillLowText 90) 90
    $fillOk = Resolve-FillVerdict (Measure-SceneFill $SelfTestFillOkText 90) 90
    $fillNone = Resolve-FillVerdict (Measure-SceneFill $SelfTestEmptyText 90) 90
    $good = ($fillLow -eq 'scene colour below 90% in 2 of 2 frame(s) (lowest bg=0.0)' -and $fillOk -eq '' -and
        $fillNone -eq 'no CAPFRAME line to judge the scene colour')
    $ok = (Test-Case 'fsfront-fill' $good "$fillLow | ok='$fillOk' | $fillNone") -and $ok

    #    缺 bg= 的帧行（一行没有 bg=、一行截断在 bg= 处）照样算帧、按未达门槛计，不被跳过。
    $fillCut = Resolve-FillVerdict (Measure-SceneFill $SelfTestFillCutText 90) 90
    $good = ($fillCut -eq 'scene colour below 90% in 2 of 3 frame(s) (lowest bg=99.0) (2 CAPFRAME line(s) without a bg= value)')
    $ok = (Test-Case 'fsfront-fill-no-bg' $good $fillCut) -and $ok

    # 7. 截法列表：去空白、转小写、去重保序。
    $list = Split-Methods ' dda, WGC ,gdi,dda'
    $good = ($list.Count -eq 3 -and $list[0] -eq 'dda' -and $list[1] -eq 'wgc' -and $list[2] -eq 'gdi')
    $ok = (Test-Case 'method-list' $good ($list -join ',')) -and $ok

    # 8. 日志增量：从行边界取到的是之后新写的行；偏移落在行中间时丢掉那一行残缺的部分，不留半行。
    $tmp = [IO.Path]::GetTempFileName()
    try {
        [IO.File]::WriteAllText($tmp, "one`ntwo`n", $Utf8)
        $mark = Get-FileMark $tmp
        [IO.File]::AppendAllText($tmp, "three`nfour`n", $Utf8)
        $tail = Get-FileTail $mark
        [IO.File]::WriteAllText($tmp, "one`ntw", $Utf8)
        $mark = Get-FileMark $tmp
        [IO.File]::AppendAllText($tmp, "o`nthree`n", $Utf8)
        $tail2 = Get-FileTail $mark
        # 记快照时文件还不存在的标记是 $null：返回空数组，不抛异常，调用处照常跳过。
        $tailNull = Get-FileTail $null
    } finally {
        Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue
    }
    $good = ($tail.Count -eq 2 -and $tail[0] -eq 'three' -and $tail[1] -eq 'four' -and
        $tail2.Count -eq 1 -and $tail2[0] -eq 'three' -and $tailNull.Count -eq 0)
    $ok = (Test-Case 'log-tail' $good ("[{0}] [{1}] null={2}" -f ($tail -join ','), ($tail2 -join ','),
        $tailNull.Count)) -and $ok

    # 9. 用户态日志增量：本次运行新建的日志（场景程序与 capprobe 各一份，文件名带进程号）不在快照里，
    #    按长度 0 整份取回；快照里已有的（dwm 那份）只取新写的行。用真实的文件命名与日志行。
    $dir = Join-Path ([IO.Path]::GetTempPath()) ('capcheck-selftest-' + [Guid]::NewGuid().ToString('N'))
    $oldTemp = $script:TempDir
    $newText = ''
    $oldText = ''
    $n = 0
    try {
        New-Item -ItemType Directory -Force $dir | Out-Null
        $script:TempDir = $dir
        [IO.File]::WriteAllText((Join-Path $dir 'd3d10umd-100.log'),
            "[10:00:00.000] FAILED old present hr=0x80004005`n", $Utf8)
        $snap = Get-UmdSnapshot
        [IO.File]::WriteAllText((Join-Path $dir 'd3d10umd-4242.log'),
            "[10:00:01.000] FAILED OpenResource #7 hr=0x80070005`n[10:00:01.100] INFO present ok`n" +
            "[10:00:01.200] REJECT PrepareScanoutTransformation hr=0x887a0001`n", $Utf8)
        [IO.File]::AppendAllText((Join-Path $dir 'd3d10umd-100.log'),
            "[10:00:01.300] REJECT new present hr=0x8007000e`n", $Utf8)
        $n = Save-UmdDelta $snap $dir 'dda'
        $newF = Join-Path $dir 'umd-dda-d3d10umd-4242.txt'
        $oldF = Join-Path $dir 'umd-dda-d3d10umd-100.txt'
        if (Test-Path -LiteralPath $newF) { $newText = (Get-Content -LiteralPath $newF -Raw).Trim() }
        if (Test-Path -LiteralPath $oldF) { $oldText = (Get-Content -LiteralPath $oldF -Raw).Trim() }
    } finally {
        $script:TempDir = $oldTemp
        Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    }
    $newLines = @($newText -split "`r?`n" | Where-Object { $_ })
    $good = ($n -eq 2 -and $newLines.Count -eq 2 -and $newText -match 'OpenResource #7' -and
        $newText -match 'PrepareScanoutTransformation' -and $newText -notmatch 'INFO present' -and
        $oldText -match 'REJECT new present' -and $oldText -notmatch 'FAILED old present')
    $ok = (Test-Case 'umd-delta-new' $good ("files={0} new={1} line(s) [{2}] | old=[{3}]" -f
        $n, $newLines.Count, ($newLines -join ' / '), $oldText)) -and $ok

    #    场景进程截屏期间的日志：按进程号记下长度后写的行整段取回、不过滤，记号之前的行不取；
    #    记号时日志还没建的进程，之后建的整份都取。行取自开发板实测的场景日志写法。
    $dir = Join-Path ([IO.Path]::GetTempPath()) ('capcheck-selftest-' + [Guid]::NewGuid().ToString('N'))
    $oldTemp = $script:TempDir
    $sceneText = ''
    $lateText = ''
    $nScene = -1
    $nLate = -1
    $nNone = -1
    try {
        New-Item -ItemType Directory -Force $dir | Out-Null
        $script:TempDir = $dir
        $sceneLog = Join-Path $dir 'd3d10umd-2212.log'
        [IO.File]::WriteAllText($sceneLog,
            "CreateSharedResource #1: AFBC primary 1920x1080 dxgi fmt 87 modifier 0x800000000000051 pitch 7680`n", $Utf8)
        $markScene = Get-SceneUmdMark 2212
        $markLate = Get-SceneUmdMark 2213
        [IO.File]::AppendAllText($sceneLog, "_Present1`nRotate identities slots=3 rtv=1 dsv=0 srv=0 uav=0`n", $Utf8)
        [IO.File]::WriteAllText((Join-Path $dir 'd3d10umd-2213.log'),
            "afbc primary: on (env RK_UMD_AFBC_PRIMARY=(unset)): eligible displayable 2D resources are created as AFBC`n", $Utf8)
        $nScene = Save-SceneUmdCapture $markScene $dir 'dda'
        $nLate = Save-SceneUmdCapture $markLate $dir 'gdi'
        $nNone = Save-SceneUmdCapture $null $dir 'wgc'
        $f1 = Join-Path $dir 'umd-dda-scene-d3d10umd-2212.txt'
        $f2 = Join-Path $dir 'umd-gdi-scene-d3d10umd-2213.txt'
        if (Test-Path -LiteralPath $f1) { $sceneText = (Get-Content -LiteralPath $f1 -Raw).Trim() }
        if (Test-Path -LiteralPath $f2) { $lateText = (Get-Content -LiteralPath $f2 -Raw).Trim() }
    } finally {
        $script:TempDir = $oldTemp
        Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    }
    $good = ($nScene -eq 2 -and $sceneText -match '^_Present1' -and $sceneText -match 'Rotate identities slots=3' -and
        $sceneText -notmatch 'CreateSharedResource' -and $nLate -eq 1 -and $lateText -match '^afbc primary: on ' -and
        $nNone -eq 0)
    $ok = (Test-Case 'scene-umd-capture' $good ("scene={0} [{1}] | late={2} [{3}] | none={4}" -f $nScene,
        ($sceneText -replace "`r?`n", ' / '), $nLate, $lateText, $nNone)) -and $ok

    # 10. 会话 1 的超时预算覆盖最坏路径：每个截法含等场景就绪、截屏超时（截取秒数加 60 秒）
    #     与等场景退出的 60 秒。
    $spec = $SceneTable['dswap']
    $one = Get-RunBudget 'dswap' 'dda'
    $two = Get-RunBudget 'dswap' 'dda,wgc'
    $needOne = [int]$spec.WaitSec + [int]$spec.Seconds + 60 + 60
    $good = ($one -ge $needOne -and ($two - $one) -ge $needOne)
    $ok = (Test-Case 'run-budget' $good ("one={0} two={1} need>={2}" -f $one, $two, $needOne)) -and $ok

    # 11. -SceneEnv 设进本进程后恢复：设之前不存在的变量恢复后仍不存在，存在的恢复成设之前的值。
    $nameNew = 'CAPCHECK_SELFTEST_NEW'
    $nameOld = 'CAPCHECK_SELFTEST_OLD'
    Set-ProcessEnv $nameNew $null
    Set-ProcessEnv $nameOld 'before'
    $saved = Set-SceneEnv @("$nameNew=1", "$nameOld=a=b")
    $during = '{0}|{1}' -f [Environment]::GetEnvironmentVariable($nameNew), [Environment]::GetEnvironmentVariable($nameOld)
    Restore-SceneEnv $saved
    $after = '{0}|{1}' -f [Environment]::GetEnvironmentVariable($nameNew), [Environment]::GetEnvironmentVariable($nameOld)
    $good = ($during -eq '1|a=b' -and $after -eq '|before' -and
        $null -eq [Environment]::GetEnvironmentVariable($nameNew))
    Set-ProcessEnv $nameOld $null
    $ok = (Test-Case 'scene-env' $good ("during={0} after={1}" -f $during, $after)) -and $ok

    # 12. 等场景的分段行：这一行在文件里、场景程序还在运行才算就绪。开发板实测的情形是场景程序退出之后
    #     文件里才有这一行（行取自开发板上 -dflip 的输出），这时不算就绪；行没有出现时等到超时，也不算。
    $lineFile = [IO.Path]::GetTempFileName()
    try {
        [IO.File]::WriteAllText($lineFile, "[   839.175 ms] dflip: seg1 app window only        ok   2069.042 ms`r`n")
        $pat = $SceneTable['dflip'].Pattern
        $gone = Wait-SceneLine ([pscustomobject]@{ HasExited = $true }) $lineFile $pat 1
        $live = Wait-SceneLine ([pscustomobject]@{ HasExited = $false }) $lineFile $pat 1
        [IO.File]::WriteAllText($lineFile, "[   516.787 ms] dflip: adapter caps and factory`r`n")
        $none = Wait-SceneLine ([pscustomobject]@{ HasExited = $false }) $lineFile $pat 1
    } finally {
        Remove-Item -LiteralPath $lineFile -Force -ErrorAction SilentlyContinue
    }
    $good = (-not $gone -and $live -and -not $none)
    $ok = (Test-Case 'scene-line' $good ("exited={0} running={1} missing={2}" -f $gone, $live, $none)) -and $ok

    # 13. 截屏结束时场景程序已经退出：capprobe 的 PASS 与 FAIL 都改判 FAIL 并写出退出码，FAIL 另接上 capprobe
    #     自己的原因；SKIP 不改；场景程序还在运行时原样带出。
    $a1 = Resolve-SceneAlive 'PASS' '' $true 0
    $a2 = Resolve-SceneAlive 'FAIL' 'too few frames' $true 0
    $a3 = Resolve-SceneAlive 'SKIP' 'no desktop update' $true 0
    $a4 = Resolve-SceneAlive 'PASS' '' $false $null
    $good = ($a1.Verdict -eq 'FAIL' -and $a1.Reason -eq 'scene exited during the capture (exit 0)' -and
        $a2.Verdict -eq 'FAIL' -and $a2.Reason -eq 'scene exited during the capture (exit 0); capture: too few frames' -and
        $a3.Verdict -eq 'SKIP' -and $a3.Reason -eq 'no desktop update' -and
        $a4.Verdict -eq 'PASS' -and $a4.Reason -eq '')
    $ok = (Test-Case 'scene-alive' $good ("pass={0}/{1} fail={2} skip={3} alive={4}" -f $a1.Verdict, $a1.Reason, $a2.Verdict,
            $a3.Verdict, $a4.Verdict)) -and $ok

    # 14. 前台窗口归类。设置窗口一项按系统设置窗口的写法构造（标题是中文，日志里换成 ?）；类名与外壳相同
    #     而进程不是 explorer 的窗口归 other；只有 dflip、fsfront 两个整屏场景按 other 拦。
    $mk = {
        param($h, $p, $proc, $cls, $title, $shell, $err)
        [pscustomobject]@{ Hwnd = [long]$h; ProcessId = [int]$p; Process = $proc; Class = $cls; Title = $title
            IsShell = [bool]$shell; Error = $err }
    }
    $self = @(4242, 1200)
    $settings = & $mk 0x30A12 6120 'ApplicationFrameHost' 'ApplicationFrameWindow' "$([char]0x8BBE)$([char]0x7F6E)" $false ''
    $kinds = @(
        (Resolve-ForegroundKind (& $mk 0 0 '' '' '' $false 'hr=0x80131501') $self),
        (Resolve-ForegroundKind (& $mk 0 0 '' '' '' $false '') $self),
        (Resolve-ForegroundKind (& $mk 0x10010 900 'explorer' 'Progman' 'Program Manager' $true '') $self),
        (Resolve-ForegroundKind (& $mk 0x10020 900 'explorer' 'Shell_TrayWnd' '' $false '') $self),
        (Resolve-ForegroundKind (& $mk 0x10030 901 'someapp' 'WorkerW' '' $false '') $self),
        (Resolve-ForegroundKind (& $mk 0x10040 1200 'WindowsTerminal' 'CASCADIA_HOSTING_WINDOW_CLASS' 'pwsh' $false '') $self),
        (Resolve-ForegroundKind $settings $self)
    ) -join ','
    $fgText = Format-Foreground $settings 'other'
    $needs = @($SceneTable.Keys | Where-Object { $SceneTable[$_].ContainsKey('NeedsForeground') -and $SceneTable[$_].NeedsForeground } |
            Sort-Object) -join ','
    $good = ($kinds -eq 'unknown,none,shell,shell,other,self,other' -and
        $fgText -eq 'kind=other hwnd=0x30A12 pid=6120 process=ApplicationFrameHost class=ApplicationFrameWindow title="??"' -and
        (Format-Foreground (& $mk 0 0 '' '' '' $false '') 'none') -eq 'kind=none' -and $needs -eq 'dflip,fsfront')
    $ok = (Test-Case 'foreground-kind' $good ("{0} | {1} | scenes={2}" -f $kinds, $fgText, $needs)) -and $ok

    # 15. 场景在截屏之前退出的原因行：带退出码、场景输出里最后一条 ERROR 行（开发板实测的 -fsfront 一句）
    #     与启动之前的前台窗口；场景没有写 ERROR 行时只带退出码与前台窗口。
    $sceneFail = "[  1784.045 ms] fsfront: SetFullscreenState(TRUE)  FAILED`r`n" +
        "ERROR: SetFullscreenState(TRUE, primary output) failed, hr=0x887a0022 (exclusive fullscreen unavailable)`r`n"
    $errLine = Get-SceneErrorLine $sceneFail
    $why1 = Get-EarlyExitReason 1 $errLine 'kind=none'
    $why2 = Get-EarlyExitReason 4 (Get-SceneErrorLine 'usage: d3d11probe ...') 'kind=shell hwnd=0x10010 pid=900 process=explorer class=Progman title="Program Manager"'
    $good = ($why1 -eq ('scene exited before the capture (exit 1; scene error: SetFullscreenState(TRUE, primary output) failed, ' +
            'hr=0x887a0022 (exclusive fullscreen unavailable); foreground before the scene: kind=none)') -and
        $why2 -eq ('scene exited before the capture (exit 4; foreground before the scene: kind=shell hwnd=0x10010 pid=900 ' +
            'process=explorer class=Progman title="Program Manager")'))
    $ok = (Test-Case 'early-exit-reason' $good "$why1 | $why2") -and $ok

    # 16. 在本机取一次前台窗口：调用不抛出，归类是五类之一；祖先进程表含本进程。结果随机器而变，
    #     只打印归类与祖先进程数，不打印本机窗口的标题。
    $live = Get-ForegroundInfo
    $selfPids = Get-SelfPids
    $liveKind = Resolve-ForegroundKind $live $selfPids
    $good = (@('unknown', 'none', 'shell', 'self', 'other') -contains $liveKind -and $selfPids -contains [int]$PID)
    $ok = (Test-Case 'foreground-read' $good ("kind={0} self pids={1}" -f $liveKind, $selfPids.Count)) -and $ok

    # 17. 会话 1 一支的终止错误：另起一个 pwsh，以 -Session1 运行本脚本，-Out 给一个建不出来的目录（名字里有 |），
    #     Invoke-CapCheck 建输出目录时以终止错误退出。不截屏、不启动程序：探针目录里只放一个空的 capprobe.exe 占位
    #     （用法核对只看文件在不在），desktop 场景不要场景程序。期望 -OutFile 里有 ERROR 行（异常类型与错误文本、
    #     出错位置、调用链），倒数第二行 RESULT … exit=2，末行 CAPCHECK_EXIT_2，进程以 2 退出。没有 trap 时错误只进
    #     子进程的标准错误，-OutFile 里没有这几行，会话 0 只能报 exit ?（开发板上三片都是这样）。
    $dir = Join-Path ([IO.Path]::GetTempPath()) ('capcheck-selftest-' + [Guid]::NewGuid().ToString('N'))
    $s1Lines = @()
    $s1Exit = $null
    try {
        New-Item -ItemType Directory -Force $dir | Out-Null
        [IO.File]::WriteAllBytes((Join-Path $dir 'capprobe.exe'), [byte[]]@())
        $s1File = Join-Path $dir 'session1.txt'
        $s1Args = @('-NoProfile', '-File', (ConvertTo-ArgText $PSCommandPath), '-Session1', '-Scene', 'desktop', '-Method', 'gdi',
            '-ProbeDir', (ConvertTo-ArgText $dir), '-Out', (ConvertTo-ArgText (Join-Path $dir 'bad|name')),
            '-OutFile', (ConvertTo-ArgText $s1File))
        $p = Start-Process -FilePath (Get-PwshExe) -ArgumentList ($s1Args -join ' ') -NoNewWindow -PassThru `
            -RedirectStandardOutput (Join-Path $dir 'stdout.txt') -RedirectStandardError (Join-Path $dir 'stderr.txt')
        # 先取一次句柄：不取时进程退出后 ExitCode 可能读不到。
        $null = $p.Handle
        if (-not $p.WaitForExit(120000)) { $p.Kill(); $p.WaitForExit() }
        $s1Exit = $p.ExitCode
        if (Test-Path -LiteralPath $s1File) { $s1Lines = @(Get-Content -LiteralPath $s1File | Where-Object { $_ }) }
    } finally {
        Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    }
    $s1Err = @($s1Lines | Where-Object { $_ -match '^ERROR: capture-check stopped on an unhandled error \(System\.[\w.]+\): \S' })
    $s1Pos = @($s1Lines | Where-Object { $_ -match '^ERROR:   At .*capture-check\.ps1:\d+ char:\d+$' })
    $s1Stack = @($s1Lines | Where-Object { $_ -match '^ERROR:   stack: at Invoke-CapCheck, ' })
    $good = ($s1Exit -eq 2 -and $s1Err.Count -eq 1 -and $s1Pos.Count -eq 1 -and $s1Stack.Count -eq 1 -and $s1Lines.Count -ge 2 -and
        $s1Lines[-2] -eq 'RESULT pass=0 fail=0 skip=0 exit=2' -and $s1Lines[-1] -eq 'CAPCHECK_EXIT_2')
    $ok = (Test-Case 'session1-error' $good ("exit={0} lines={1} last=[{2}] error=[{3}]" -f $s1Exit, $s1Lines.Count,
            $(if ($s1Lines.Count) { $s1Lines[-1] } else { '' }), $(if ($s1Err.Count) { $s1Err[0] } else { '' }))) -and $ok

    # 18. 会话 1 计划任务的启动方式。输入取开发板实测（驱动包根运行的 dflip 一片）：脚本
    #     C:\rock5t\drivers\rk3588gpu\30.0.1205.1303\capture-check.ps1，-Out C:\rock5t\tmp\capcheck\132748-dflip，
    #     -Scene dflip，-Method dda,wgc,gdi，-Arch arm64，-Display 0（板上两台 1920x1080，选主显示器），-ProbeDir 为包根，
    #     -OutFile C:\rock5t\tmp\capcheck-132748.txt；参数串与开发板打出的 command 一行逐字相同，说明包根路径没有弄坏
    #     命令行。RunLevel 必须是 Highest：受限令牌读不了只许管理员读的内核日志目录，子进程在第一个截法记内核日志位置时
    #     （Get-FileMark 的 Test-Path）以拒绝访问退出，开发板上三片都停在 CAPMON selected 之后。
    #     另以末尾带反斜杠的包根路径（设想值）核对：末尾的反斜杠加倍，其后的 -OutFile 仍是单独的参数。
    $boardRoot = 'C:\rock5t\drivers\rk3588gpu\30.0.1205.1303'
    $boardFile = 'C:\rock5t\tmp\capcheck-132748.txt'
    $launch = Get-Session1Launch -ScriptPath "$boardRoot\capture-check.ps1" -OutDir 'C:\rock5t\tmp\capcheck\132748-dflip' `
        -SceneName 'dflip' -MethodList 'dda,wgc,gdi' -ArchName 'arm64' -DisplayIndex 0 -ProbeRoot $boardRoot -OutputFile $boardFile
    $boardCmd = '-NoProfile -WindowStyle Hidden -File "C:\rock5t\drivers\rk3588gpu\30.0.1205.1303\capture-check.ps1" -Session1 ' +
        '-Out "C:\rock5t\tmp\capcheck\132748-dflip" -Scene dflip -Method "dda,wgc,gdi" -Arch arm64 -Display 0 ' +
        '-ProbeDir "C:\rock5t\drivers\rk3588gpu\30.0.1205.1303" -OutFile "C:\rock5t\tmp\capcheck-132748.txt"'
    $slash = Get-Session1Launch -ScriptPath "$boardRoot\capture-check.ps1" -OutDir 'C:\rock5t\tmp\capcheck\132748-dflip' `
        -SceneName 'dflip' -MethodList 'dda' -ArchName 'arm64' -DisplayIndex 0 -ProbeRoot "$boardRoot\" -OutputFile $boardFile `
        -EnvPairs @('RK_UMD_AFBC_PRIMARY=0') -DumpFrames $true
    # -NonPrimary 是开关，要经计划任务转发给会话 1 那次的脚本；不给时不写进命令行（上面逐字的命令串不带它）。
    $np = Get-Session1Launch -ScriptPath "$boardRoot\capture-check.ps1" -OutDir 'C:\rock5t\tmp\capcheck\132748-dflip' `
        -SceneName 'hdr10' -MethodList 'wb' -ArchName 'arm64' -DisplayIndex 0 -ProbeRoot $boardRoot -OutputFile $boardFile `
        -NonPrimarySel $true
    $good = ($launch.Arguments -ceq $boardCmd -and $launch.RunLevel -eq 'Highest' -and $launch.LogonType -eq 'Interactive' -and
        $slash.Arguments.EndsWith('-ProbeDir "C:\rock5t\drivers\rk3588gpu\30.0.1205.1303\\" -OutFile "C:\rock5t\tmp\capcheck-132748.txt" ' +
            '-SceneEnv "RK_UMD_AFBC_PRIMARY=0" -Dump') -and $np.Arguments.EndsWith('-OutFile "C:\rock5t\tmp\capcheck-132748.txt" -NonPrimary'))
    $ok = (Test-Case 'session1-task' $good ("run level {0}, logon {1}, board command {2}" -f $launch.RunLevel, $launch.LogonType,
            $(if ($launch.Arguments -ceq $boardCmd) { 'same' } else { "differs: $($launch.Arguments)" }))) -and $ok

    # 19. catch 块里写 HRESULT：失败码是负数，按 8 位十六进制直接写出补码（先转 [uint32] 会对负数抛出，把接住的错误变成未处理的
    #     终止错误）。再以不存在的程序走一遍 Start-Checked 的 catch：返回启动失败的原因，不抛出。
    $hrText = Format-HResult ([InvalidOperationException]::new('selftest'))
    $dir = Join-Path ([IO.Path]::GetTempPath()) ('capcheck-selftest-' + [Guid]::NewGuid().ToString('N'))
    $sc = $null
    try {
        New-Item -ItemType Directory -Force $dir | Out-Null
        $sc = Start-Checked (Join-Path $dir 'missing.exe') '-x' (Join-Path $dir 'o.txt') (Join-Path $dir 'e.txt')
    } finally {
        Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue
    }
    $good = ($hrText -eq 'hr=0x80131509' -and $null -ne $sc -and $null -eq $sc.Proc -and $sc.Error -cmatch '^start failed, hr=0x[0-9A-F]{8}$')
    $ok = (Test-Case 'hresult-text' $good ("{0} | {1}" -f $hrText, $(if ($sc) { $sc.Error } else { 'no result' }))) -and $ok

    # 20. 会话 0 拿不到退出码时的原因行。输出文件与行数取开发板实测（C:\rock5t\tmp\capcheck-132748.txt，停在
    #     CAPMON selected 的 5 行）；状态、用时与结果码是设想值：任务已结束、pwsh 以 1 退出；任务仍在运行
    #     （SCHED_S_TASK_RUNNING 0x00041301）；访问冲突崩溃（0xC0000005，按 uint32 与 int 两种取值各一次）；结果码取不到。
    $r1 = Format-NoExitReason $boardFile 5 'Ready' 33 1
    $r2 = Format-NoExitReason $boardFile 5 'Running' 618 0x41301
    $r3 = Format-NoExitReason $boardFile 5 'Ready' 20 ([uint32]3221225477)
    $r4 = Format-NoExitReason $boardFile 5 'Ready' 20 (-1073741819)
    $r5 = Format-NoExitReason $boardFile 0 'unknown' 12 $null
    $good = ($r1.Count -eq 2 -and
        $r1[0] -ceq ('ERROR: the session 1 run wrote no CAPCHECK_EXIT_ line, so its exit code is unknown: it stopped before the end ' +
            'of the script (crashed, failed before the script started, or was stopped)') -and
        $r1[1] -ceq 'ERROR:   output file C:\rock5t\tmp\capcheck-132748.txt (5 line(s)); task state Ready after 33 s; last task result 0x00000001' -and
        $r2[1].EndsWith('task state Running after 618 s; last task result 0x00041301') -and
        $r3[1].EndsWith('last task result 0xC0000005') -and $r4[1].EndsWith('last task result 0xC0000005') -and
        $r5[1] -ceq 'ERROR:   output file C:\rock5t\tmp\capcheck-132748.txt (nothing written); task state unknown after 12 s; last task result n/a')
    $ok = (Test-Case 'no-exit-reason' $good $r1[1]) -and $ok

    # 21. 画面回读通过的一段：TEST cap_wb 的 frames 记成 frames、judged 记成 app；capprobe 的 wb 行原样转出并
    #     加 CAPOUT 前缀，切片按其中的 display/capture 行取端口号与取帧读数。
    $r = Read-CapResult $SelfTestWbPassText
    $frame = Resolve-FrameVerdict 'mpoyuv' 'wb' $r
    $row = New-CapRow -SceneName 'mpoyuv' -MethodName 'wb' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $outLines = Get-CapOutLines $SelfTestWbPassText
    $capLines = @($outLines | Where-Object { $_ -cmatch '^capprobe wb capture n=' })
    $good = ($r.Verdict -eq 'PASS' -and $r.Frames -eq 3 -and $r.App -eq 3 -and
        $row.Verdict -eq 'PASS' -and $row.Line -match 'frames=3 app=3 black=0 ' -and
        $row.Line -match 'verdict=PASS reason=none' -and
        $outLines.Count -eq 6 -and $outLines[0] -ceq 'capprobe wb display 2 gdi=\\.\DISPLAY2 luid=00000000:0000abcd target=1 port=1' -and
        $capLines.Count -eq 3 -and ($outLines -join '|') -match 'tail_dirty=0')
    $ok = (Test-Case 'wb-pass' $good ("frames={0} app={1} capout={2} captures={3}" -f $r.Frames, $r.App, $outLines.Count,
            $capLines.Count)) -and $ok

    # 22. 开关 DiagPhysAccess 为 0：驱动回固定英文名，capprobe 判 SKIP，这一行不记成失败。
    $r = Read-CapResult $SelfTestWbSkipText
    $frame = Resolve-FrameVerdict 'hdr10' 'wb' $r
    $row = New-CapRow -SceneName 'hdr10' -MethodName 'wb' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $good = ($r.Verdict -eq 'SKIP' -and $frame.Verdict -eq 'SKIP' -and $frame.Reason -eq 'DiagPhysAccess is not 1' -and
        $row.Line -match 'verdict=SKIP reason=DiagPhysAccess is not 1')
    $ok = (Test-Case 'wb-skip' $good $row.Line) -and $ok

    # 23. 尾部被写（取帧缓冲的期望字节数之后还有数据）：判失败，原因取驱动回的英文名。
    $r = Read-CapResult $SelfTestWbFailText
    $frame = Resolve-FrameVerdict 'hdr10' 'wb' $r
    $row = New-CapRow -SceneName 'hdr10' -MethodName 'wb' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $good = ($r.Verdict -eq 'FAIL' -and $frame.Verdict -eq 'FAIL' -and
        $frame.Reason -eq 'the buffer tail was written past the expected size' -and
        $row.Line -match 'verdict=FAIL reason=the buffer tail was written past the expected size')
    $ok = (Test-Case 'wb-fail' $good $row.Line) -and $ok

    # 24. 录屏通过的一段：录屏的 TEST 行带 written 与 readback，分别记成 frames 与 app；REC 行、REC-ENUM 行与
    #     REC-APPREC 行都转出。
    $r = Read-CapResult $SelfTestRecPassText
    $frame = Resolve-FrameVerdict 'dflip' 'rec-sw-cpu' $r
    $row = New-CapRow -SceneName 'dflip' -MethodName 'rec-sw-cpu' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $outLines = Get-CapOutLines $SelfTestRecPassText
    $good = ($r.Verdict -eq 'PASS' -and $r.Name -eq 'rec_sw-cpu' -and $r.Written -eq 311 -and $r.Readback -eq 311 -and
        $r.Frames -eq 311 -and $r.App -eq 311 -and $row.Line -match 'frames=311 app=311 black=0 ' -and
        $row.Line -match 'verdict=PASS reason=none' -and
        $outLines.Count -eq 9 -and ($outLines -join '|') -match '^REC stage=setup ok' -and
        ($outLines -join '|') -match 'REC-ENUM hardware count=1' -and
        ($outLines -join '|') -match 'REC-APPREC hr=0x00000000 can_record=1')
    $ok = (Test-Case 'rec-pass' $good ("name={0} written={1} readback={2} capout={3}" -f $r.Name, $r.Written, $r.Readback,
            $outLines.Count)) -and $ok

    # 24b. 录屏的 TEST 行带逐帧判读计数（capprobe 判读跑过之后写的 judged/app/black/stale/other，与它的
    #      `REC frames` 行同源同值）：CAPCHECK 的 frames 取判过的读回帧数、app 取其中探针画面帧数，
    #      other 照原样——包 30.26.1214.2325 以前录屏的 app 取的是 readback，于是 `REC frames app=116 … other=15`
    #      与 `CAPCHECK app=131 … other=0` 同一件事两个数，判读只看得见帧数、看不见画面。
    $recFramesText = "REC frames judged=131 app=116 black=0 stale=0 other=15 first_bad=2:other last_bad=19:other " +
        "warm=16 warm_app=5 tail=111 tail_app=111 skip=20`r`n" +
        "TEST cap_rec_hw-gpu PASS written=131 readback=131 judged=131 app=116 black=0 stale=0 other=15 reason=none`r`n"
    $r = Read-CapResult $recFramesText
    $frame = Resolve-FrameVerdict 'dflip' 'rec-hw-gpu' $r
    $row = New-CapRow -SceneName 'dflip' -MethodName 'rec-hw-gpu' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $good = ($r.Name -eq 'rec_hw-gpu' -and $r.Written -eq 131 -and $r.Readback -eq 131 -and $r.Judged -eq 131 -and
        $r.Frames -eq 131 -and $r.App -eq 116 -and $r.Other -eq 15 -and
        $row.Line -ceq 'CAPCHECK scene=dflip method=rec-hw-gpu arch=arm64 frames=131 app=116 black=0 stale=0 other=15 verdict=PASS reason=none')
    $ok = (Test-Case 'rec-counts-same-source' $good $row.Line) -and $ok

    # 25. 缺省开关下 rec-hw 找不到硬件编码器：SKIP 原样记为 SKIP，原因照带。
    $r = Read-CapResult $SelfTestRecSkipText
    $frame = Resolve-FrameVerdict 'dflip' 'rec-hw' $r
    $row = New-CapRow -SceneName 'dflip' -MethodName 'rec-hw' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $frame.Verdict -Reason $frame.Reason
    $good = ($r.Verdict -eq 'SKIP' -and $r.Name -eq 'rec_hw' -and $frame.Verdict -eq 'SKIP' -and
        $frame.Reason -match 'no hardware H.264 encoder accepts NV12' -and
        $row.Line -match 'verdict=SKIP reason=no hardware H.264 encoder accepts NV12')
    $ok = (Test-Case 'rec-skip' $good $row.Line) -and $ok

    # 26. 新截法给 capprobe 与场景程序的参数：wb 用选中显示器的序号与场景表的 WbExpect、WbExtra（mpoyuv 连拍
    #     12 帧、每 1000 毫秒一帧、要求方块居中；hdr10 连拍 3 帧）；rec-* 是 -seconds 10 加三项开关与 -enum -apprec；
    #     场景程序按截法换参数（mpoyuv 配 wb 用 4 秒移动加 40 秒静止，dflip 配录屏把第 1 段加长到 20 秒）。
    #     判读区域 wb 与 dda 相同：显示器取开发板 12-07 的接法（Pixio 是第 2 台，1920x1080，在 (1920,0)），
    #     mpoyuv 是正中 960×540（2400,270,960,540），hdr10 是整个显示器、不加 -region。
    $oldMon = $script:Mon
    $oldDisp = $script:SceneDisplay
    try {
        $script:Mon = [pscustomobject]@{ Index = 2; Left = 1920; Top = 0; Width = 1920; Height = 1080 }
        $script:SceneDisplay = 0
        $wbMpo = Get-CapProbeArgs $SceneTable['mpoyuv'] 'wb' ''
        $ddaMpo = Get-CapProbeArgs $SceneTable['mpoyuv'] 'dda' ''
        $wbHdr = Get-CapProbeArgs $SceneTable['hdr10'] 'wb' ''
        $wbDump = Get-CapProbeArgs $SceneTable['mpoyuv'] 'wb' 'C:\x\cap-wb'
        $recHw = Get-CapProbeArgs $SceneTable['dflip'] 'rec-hw' ''
        $recHwGpu = Get-CapProbeArgs $SceneTable['dflip'] 'rec-hw-gpu' ''
        $sceneMpo = Get-SceneArgs $SceneTable['mpoyuv'] 'wb'
        $sceneDflip = Get-SceneArgs $SceneTable['dflip'] 'rec-hw'
        $sceneDda = Get-SceneArgs $SceneTable['dflip'] 'dda'
        $secWb = Get-MethodCaptureSeconds $SceneTable['hdr10'] 'wb'
        $secRec = Get-MethodCaptureSeconds $SceneTable['dflip'] 'rec-sw-gpu'
        $secDda = Get-MethodCaptureSeconds $SceneTable['dflip'] 'dda'
    } finally {
        $script:Mon = $oldMon
        $script:SceneDisplay = $oldDisp
    }
    $ddaReg = @($ddaMpo)[[Array]::IndexOf([object[]]@($ddaMpo), '-region') + 1]
    $good = (($wbMpo -join ' ') -ceq '-method wb -display 2 -expect motion -region 2400,270,960,540 -count 12 -every 1000 -center' -and
        $ddaReg -ceq '2400,270,960,540' -and
        ($wbHdr -join ' ') -ceq '-method wb -display 2 -expect hdr10 -count 3 -every 1000' -and
        ($wbDump -join ' ') -ceq '-method wb -display 2 -expect motion -region 2400,270,960,540 -count 12 -every 1000 -center -dump "C:\x\cap-wb"' -and
        ($recHw -join ' ') -ceq '-method rec -seconds 10 -encoder hw -manager d3d12 -input cpu -enum -apprec' -and
        ($recHwGpu -join ' ') -ceq '-method rec -seconds 10 -encoder hw -manager d3d11 -input gpu -enum -apprec' -and
        ($sceneMpo -join ' ') -ceq '-mpoyuv -fmt nv12 -cs 8 -seconds 4 -hold 40' -and
        ($sceneDflip -join ' ') -ceq '-dflip -seconds 20' -and
        ($sceneDda -join ' ') -ceq '-dflip -seconds 12' -and
        $secWb -eq 60 -and $secRec -eq 10 -and $secDda -eq 6)
    $ok = (Test-Case 'method-args' $good ("wb=[{0}] dda-region={1} hdr=[{2}] rec=[{3}] rec-hw-gpu=[{4}] scene-wb=[{5}] scene-rec=[{6}] sec={7}/{8}/{9}" -f
            ($wbMpo -join ' '), $ddaReg, ($wbHdr -join ' '), ($recHw -join ' '), ($recHwGpu -join ' '), ($sceneMpo -join ' '),
            ($sceneDflip -join ' '), $secWb, $secRec, $secDda)) -and $ok

    # 27. 场景程序启动时的整条参数（Invoke-MethodRun 用的同一个函数）：认 -display 的场景选了显示器时接在场景参数
    #     之后，不选时不加；只开在主屏的场景不加。单个参数与空参数也不多套一层（12-07 wb-nv12 实测整条参数
    #     成了 'System.Object[] -display 2'，场景程序以用法错 64 退出）。
    $oldDisp = $script:SceneDisplay
    try {
        $script:SceneDisplay = 2
        $cmdWb = Get-SceneCommandLine $SceneTable['mpoyuv'] 'mpoyuv' 'wb'
        $cmdMpo = Get-SceneCommandLine $SceneTable['mpo'] 'mpo' 'dda'
        $cmdFs = Get-SceneCommandLine $SceneTable['fsfront'] 'fsfront' 'gdi'
        $cmdOne = Get-SceneCommandLine @{ Args = @('-dflip') } 'dflip' 'dda'
        $cmdNone = Get-SceneCommandLine @{ Args = @() } 'mpo' 'dda'
        $script:SceneDisplay = 0
        $cmdPrim = Get-SceneCommandLine $SceneTable['mpoyuv'] 'mpoyuv' 'wb'
    } finally {
        $script:SceneDisplay = $oldDisp
    }
    $good = ($cmdWb -ceq '-mpoyuv -fmt nv12 -cs 8 -seconds 4 -hold 40 -display 2' -and
        $cmdMpo -ceq '-mpo -seconds 6 -hold 6 -display 2' -and $cmdFs -ceq '-fsfront -hold 12' -and
        $cmdOne -ceq '-dflip' -and $cmdNone -ceq '-display 2' -and
        $cmdPrim -ceq '-mpoyuv -fmt nv12 -cs 8 -seconds 4 -hold 40')
    $ok = (Test-Case 'scene-cmdline' $good ("wb=[{0}] mpo=[{1}] fsfront=[{2}] one=[{3}] none=[{4}] primary=[{5}]" -f
            $cmdWb, $cmdMpo, $cmdFs, $cmdOne, $cmdNone, $cmdPrim)) -and $ok

    # 28. 内核原因写出页错误的来源，并保留截屏本身的失败原因（开发板 12-07 wb-nv12：显示 IOMMU 的一次写缺页与
    #     写回 FIFO 满同时出现，旧写法只剩 kernel page fault）。截屏通过时只写内核原因；两种来源按首次出现的次序。
    $vopLine = '[ 3224.730657] W vopmmu: grp0 fault: 1 page fault(s) and 0 bus error(s) since the last vertical sync; ' +
        'last iova 0x00000000 (write access), inside the driver-managed range'
    $kVop = Get-KernelProblems @($vopLine)
    $kTwo = Get-KernelProblems @($SelfTestVopFaultLine, $SelfTestVmFaultLine, $vopLine)
    $rowFail = New-CapRow -SceneName 'mpoyuv' -MethodName 'wb' -ArchName 'arm64' -Frames 0 -App 0 -Black 0 -Stale 0 -Other 0 `
        -FrameVerdict 'FAIL' -Reason 'the writeback FIFO was full' -KernelReason $kVop.Reason
    $rowPass = New-CapRow -SceneName 'mpo' -MethodName 'dda' -ArchName 'arm64' -Frames 30 -App 30 -Black 0 -Stale 0 -Other 0 `
        -FrameVerdict 'PASS' -Reason '' -KernelReason $kVop.Reason
    $good = ($kVop.Reason -ceq 'kernel page fault (vopmmu)' -and
        $kTwo.Reason -ceq 'kernel page fault (vopmmu, vm), kernel E level line' -and
        $rowFail.Verdict -eq 'FAIL' -and
        $rowFail.Line.EndsWith('verdict=FAIL reason=kernel page fault (vopmmu); capture: the writeback FIFO was full') -and
        $rowPass.Verdict -eq 'FAIL' -and $rowPass.Line.EndsWith('verdict=FAIL reason=kernel page fault (vopmmu)'))
    $ok = (Test-Case 'kernel-reason-source' $good ("one=[{0}] two=[{1}] fail=[{2}] pass=[{3}]" -f $kVop.Reason, $kTwo.Reason,
            ($rowFail.Line -replace '^.* reason=', ''), ($rowPass.Line -replace '^.* reason=', ''))) -and $ok

    # 29. 录屏按取帧循环结束的时刻判场景是否还在运行（开发板实测：rec-sw-gpu 取帧结束时场景还在，
    #     Finalize 卡到看门狗后 capprobe 才退出，那时场景已按时长退出，旧写法把原因写成 scene exited during the
    #     capture，盖掉了 stage timeout）。输出文件写到 `REC stage=capture ok` 为止、两个进程都在运行时判"还在"，
    #     场景已退出时判"已退出"；capprobe 已退出而文件里没有那一行时交回 $null，改按 capprobe 退出时判。
    #     整行保留 capprobe 的 FAIL 与 stage timeout。三种截屏没有看到取帧结束行（旧版 capprobe）时、wb 一律
    #     按 capprobe 退出时的状态判（三种截屏看到那一行的情形见第 31 例）。
    $running = [pscustomobject]@{ HasExited = $false }
    $exited = [pscustomobject]@{ HasExited = $true }
    $recLines = @($SelfTestRecFinalizeTimeoutText -split "`r?`n")
    $endAt = [Array]::IndexOf($recLines, 'REC stage=capture ok ms=2001')
    $recFile = [IO.Path]::GetTempFileName()
    try {
        [IO.File]::WriteAllText($recFile, (($recLines[0..$endAt] -join "`r`n") + "`r`n"))
        $endAlive = Wait-CaptureEnd $running $recFile $running 2 (Get-CaptureEndPattern 'rec-sw-gpu')
        $endGone = Wait-CaptureEnd $running $recFile $exited 2 (Get-CaptureEndPattern 'rec-sw-gpu')
        [IO.File]::WriteAllText($recFile, (($recLines[0..($endAt - 1)] -join "`r`n") + "`r`n"))
        $noLineWatch = [Diagnostics.Stopwatch]::StartNew()
        $endNone = Wait-CaptureEnd $exited $recFile $running 5 (Get-CaptureEndPattern 'rec-sw-gpu')
        $noLineMs = $noLineWatch.ElapsedMilliseconds
    } finally {
        Remove-Item -LiteralPath $recFile -Force -ErrorAction SilentlyContinue
    }
    $r = Read-CapResult $SelfTestRecFinalizeTimeoutText
    $frame = Resolve-FrameVerdict 'dflip' 'rec-sw-gpu' $r
    # 开发板的情形：capprobe 退出时场景已经退出（第三个参数 $true）
    $goneRec = Resolve-SceneGone 'rec-sw-gpu' $endAlive $true
    $goneRecNoLine = Resolve-SceneGone 'rec-sw-gpu' $endNone $true
    $goneDda = Resolve-SceneGone 'dda' $null $true
    $goneWb = Resolve-SceneGone 'wb' $false $true
    $alive = Resolve-SceneAlive $frame.Verdict $frame.Reason $goneRec 0
    $row = New-CapRow -SceneName 'dflip' -MethodName 'rec-sw-gpu' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $alive.Verdict -Reason $alive.Reason
    $good = ($endAt -gt 0 -and $null -ne $endAlive -and -not $endAlive -and $endGone -eq $true -and
        $null -eq $endNone -and $noLineMs -lt 2000 -and
        $goneRec -eq $false -and $goneRecNoLine -eq $true -and $goneDda -eq $true -and $goneWb -eq $true -and
        $null -eq (Get-CaptureEndPattern 'wb') -and
        $r.Name -eq 'rec_sw-gpu' -and $r.Written -eq 15 -and $row.Verdict -eq 'FAIL' -and
        $row.Line -ceq 'CAPCHECK scene=dflip method=rec-sw-gpu arch=arm64 frames=15 app=0 black=0 stale=0 other=0 verdict=FAIL reason=stage timeout')
    $ok = (Test-Case 'rec-scene-at-capture-end' $good ("end=[{0}/{1}/{2}] gone=[rec {3} no-line {4} dda {5} wb {6}] {7}" -f
            $endAlive, $endGone, $(if ($null -eq $endNone) { 'null' } else { $endNone }), $goneRec, $goneRecNoLine, $goneDda,
            $goneWb, $row.Line)) -and $ok

    # 30. 录屏失败的现场（开发板实测：rec-sw-gpu 第二次 finalize 看门狗超时，证据目录里只有 rec.txt）：
    #     录屏的 capprobe 带 RK_UMD_VERBOSE=1，其余截法不带；只在录屏、capprobe 跑过且判 FAIL 时转出；capprobe 自己的
    #     用户态日志整份存进 -Out（超出上限留最后的行）；现场段的三部分（capprobe 输出、用户态日志、内核增量）按上限挑行，
    #     每行以 CAPDIAG <截法> 开头，不会被判据与分拣当成 CAPCHECK、CAPOUT 或 RESULT 行。
    # 两个函数以 return , @(…) 交回数组本身，直接赋值；外面再套 @() 会多一层
    $envRec = Get-CapProbeEnv 'rec-sw-gpu'
    $envDda = Get-CapProbeEnv 'dda'
    $envWb = Get-CapProbeEnv 'wb'
    $want = @(
        (Test-RecDiagWanted 'rec-sw-gpu' $true 'FAIL'), (Test-RecDiagWanted 'rec-sw-cpu' $true 'PASS'),
        (Test-RecDiagWanted 'dda' $true 'FAIL'), (Test-RecDiagWanted 'rec-hw' $false 'FAIL'),
        (Test-RecDiagWanted 'rec-hw' $true 'SKIP')) -join ','
    $logDir = Join-Path ([IO.Path]::GetTempPath()) ('capcheck-st-' + [Guid]::NewGuid().ToString('N'))
    $outDir = Join-Path $logDir 'out'
    New-Item -ItemType Directory -Force $outDir | Out-Null
    try {
        [IO.File]::WriteAllLines((Join-Path $logDir 'd3d10umd-4242.log'), [string[]]@(1..10 | ForEach-Object { "line $_" }), $Utf8)
        $saved = Save-CapUmdLog 4242 $outDir 'rec-sw-gpu' $logDir 4
        $savedFile = Join-Path $outDir 'umd-rec-sw-gpu-cap-d3d10umd-4242.txt'
        $savedText = if (Test-Path -LiteralPath $savedFile) { @([IO.File]::ReadAllLines($savedFile)) -join '|' } else { '' }
        $missing = Save-CapUmdLog 4343 $outDir 'rec-sw-gpu' $logDir 4
        $missingFile = Test-Path -LiteralPath (Join-Path $outDir 'umd-rec-sw-gpu-cap-d3d10umd-4343.txt')
    } finally {
        Remove-Item -LiteralPath $logDir -Recurse -Force -ErrorAction SilentlyContinue
    }
    # 用户态日志 1000 行：第 50 行是交回 GPU 的原因（这一类行在前面），第 700 行有一个非 ASCII 字符，末行是卡住的入口
    $umd = [string[]]@(1..1000 | ForEach-Object {
            if ($_ -eq 50) { 'video: rga3 route stream=0 reason=in-surface field=layout value=1' }
            elseif ($_ -eq 700) { "ResourceMap $([char]0x00E9)" }
            elseif ($_ -eq 1000) { 'ResourceCopyRegion' }
            else { 'ResourceMap' } })
    # 内核增量 500 行：每 5 行一条 video: rga0 作业行
    $kmd = @([pscustomobject]@{ Name = 'kernel-rec-sw-gpu-1-rk3588gpu-kernel.txt'
            Lines = [string[]]@(1..500 | ForEach-Object {
                    if ($_ % 5 -eq 0) { "[ 12.$_] D video: rga0 job $_ start: pid 0x1" } else { "[ 12.$_] D hwq: tick $_" } }) })
    $block = Get-RecDiagBlock 'rec-sw-gpu' 'cap-rec-sw-gpu.txt' $SelfTestRecFinalizeTimeoutText 'd3d10umd-4242.log' $umd $kmd
    $blockNoUmd = Get-RecDiagBlock 'rec-sw-gpu' 'cap-rec-sw-gpu.txt' $SelfTestRecFinalizeTimeoutText 'd3d10umd-4242.log' ([string[]]@()) @()
    $umdBody = @($block | Where-Object { $_ -clike 'CAPDIAG rec-sw-gpu umd | *' })
    $kmdBody = @($block | Where-Object { $_ -clike 'CAPDIAG rec-sw-gpu kmd1 | *' })
    $good = (($envRec -join ',') -ceq 'RK_UMD_VERBOSE=1' -and $envDda.Count -eq 0 -and $envWb.Count -eq 0 -and
        $want -ceq 'True,False,False,False,False' -and
        @($saved.Lines).Count -eq 10 -and $saved.Name -ceq 'd3d10umd-4242.log' -and
        $savedText -ceq 'TRUNCATED: last 4 of 10 line(s) only|line 7|line 8|line 9|line 10' -and
        @($missing.Lines).Count -eq 0 -and -not $missingFile -and
        $block[0] -ceq 'CAPDIAG rec-sw-gpu cap == cap-rec-sw-gpu.txt 16 line(s); shown: all' -and
        $block -contains 'CAPDIAG rec-sw-gpu cap | REC stage=finalize FAIL call=watchdog hr=0x800705B4' -and
        $block -contains 'CAPDIAG rec-sw-gpu umd == d3d10umd-4242.log 1000 line(s); shown: 1 matching line(s) of the first 600, then the last 400' -and
        $umdBody.Count -eq 402 -and $umdBody[0] -ceq 'CAPDIAG rec-sw-gpu umd | video: rga3 route stream=0 reason=in-surface field=layout value=1' -and
        $umdBody[-1] -ceq 'CAPDIAG rec-sw-gpu umd | ResourceCopyRegion' -and
        $block -contains 'CAPDIAG rec-sw-gpu umd | ResourceMap ?' -and
        $block -contains 'CAPDIAG rec-sw-gpu kmd1 == kernel-rec-sw-gpu-1-rk3588gpu-kernel.txt 500 line(s); shown: the last 100 of 100 line(s) matching /video: /, then the last 40' -and
        $kmdBody.Count -eq 141 -and $kmdBody[0] -ceq 'CAPDIAG rec-sw-gpu kmd1 | [ 12.5] D video: rga0 job 5 start: pid 0x1' -and
        $kmdBody[-1] -ceq 'CAPDIAG rec-sw-gpu kmd1 | [ 12.500] D video: rga0 job 500 start: pid 0x1' -and
        @($block | Where-Object { $_ -notlike 'CAPDIAG rec-sw-gpu *' }).Count -eq 0 -and
        $blockNoUmd -contains 'CAPDIAG rec-sw-gpu umd == d3d10umd-4242.log 0 line(s); shown: none (no log of the capprobe process in C:\rock5t\tmp)')
    $ok = (Test-Case 'rec-diag' $good ("env={0}/{1}/{2} want={3} saved={4}/[{5}] block={6} umd={7} kmd={8} first=[{9}]" -f ($envRec -join ','),
            $envDda.Count, $envWb.Count, $want, @($saved.Lines).Count, $savedText, $block.Count, $umdBody.Count, $kmdBody.Count,
            $(if ($block.Count) { $block[0] } else { '' }))) -and $ok

    # 31. 三种截屏按 capprobe 的取帧结束行判场景是否还在（开发板实测：window-capture 的 mpo 场景 wgc
    #     36 帧全是 app，场景在 capprobe 拆会话期间按 12 秒的时长正常退出，按 capprobe 退出时判成了 FAIL reason=scene
    #     exited during the capture (exit 0)）。输出写到 `capprobe capture ends` 为止、两个进程都在运行时判"还在"；之后两个
    #     进程都已退出，整行仍是 PASS。输出里没有这一行（旧版 capprobe）时交回 $null，按 capprobe 退出时判，仍是 FAIL。
    #     dda、gdi 与 wgc 同一行，开始行不算结束。
    $shotLines = @($SelfTestWgcCaptureEndText -split "`r?`n")
    $shotEndAt = [Array]::IndexOf($shotLines, '    capprobe capture ends after 6004 ms')
    $shotFile = [IO.Path]::GetTempFileName()
    try {
        [IO.File]::WriteAllText($shotFile, (($shotLines[0..$shotEndAt] -join "`r`n") + "`r`n"))
        $shotAlive = Wait-CaptureEnd $running $shotFile $running 2 (Get-CaptureEndPattern 'wgc')
        $oldText = @($shotLines | Where-Object { $_ -notlike '*capprobe capture ends*' }) -join "`r`n"
        [IO.File]::WriteAllText($shotFile, $oldText)
        $shotOld = Wait-CaptureEnd $exited $shotFile $running 5 (Get-CaptureEndPattern 'wgc')
    } finally {
        Remove-Item -LiteralPath $shotFile -Force -ErrorAction SilentlyContinue
    }
    $r = Read-CapResult $SelfTestWgcCaptureEndText
    $frame = Resolve-FrameVerdict 'mpo' 'wgc' $r
    # 开发板的情形：capprobe 退出时场景已经退出（第三个参数 $true）
    $shotGone = Resolve-SceneGone 'wgc' $shotAlive $true
    $shotGoneOld = Resolve-SceneGone 'wgc' $shotOld $true
    $alive = if ($shotGone) { Resolve-SceneAlive $frame.Verdict $frame.Reason $true 0 } else { $frame }
    $aliveOld = Resolve-SceneAlive $frame.Verdict $frame.Reason $shotGoneOld 0
    $row = New-CapRow -SceneName 'mpo' -MethodName 'wgc' -ArchName 'arm64' -Frames $r.Frames -App $r.App `
        -Black $r.Black -Stale $r.Stale -Other $r.Other -FrameVerdict $alive.Verdict -Reason $alive.Reason
    $good = ($shotEndAt -gt 0 -and $null -ne $shotAlive -and -not $shotAlive -and $null -eq $shotOld -and
        $shotGone -eq $false -and $shotGoneOld -eq $true -and
        (Get-CaptureEndPattern 'dda') -ceq $ShotCaptureEndPattern -and (Get-CaptureEndPattern 'gdi') -ceq $ShotCaptureEndPattern -and
        '    capprobe capture starts, setup took 2310 ms' -notmatch $ShotCaptureEndPattern -and
        $row.Line -ceq 'CAPCHECK scene=mpo method=wgc arch=arm64 frames=36 app=36 black=0 stale=0 other=0 verdict=PASS reason=none' -and
        $aliveOld.Verdict -eq 'FAIL' -and $aliveOld.Reason -ceq 'scene exited during the capture (exit 0)')
    $ok = (Test-Case 'shot-scene-at-capture-end' $good ("end=[{0}/{1}] gone=[{2}/{3}] old=[{4}] {5}" -f $shotAlive,
            $(if ($null -eq $shotOld) { 'null' } else { $shotOld }), $shotGone, $shotGoneOld, $aliveOld.Reason, $row.Line)) -and $ok

    # 32. rec-hw 的诊断：REC-ENUM approved 与 REC-HWTRY 各行原样转出成 CAPOUT；现场段多一段 umd12（capprobe 的
    #     d3d12umd-<进程号>.log，Save-CapUmdLog -Prefix d3d12umd 读同一目录），驱动的拒绝行 "<入口>: invalid argument: …"
    #     算在挑行里；没有这份日志时写一行 none。看门狗的汇总行带 readback（读回到点时已读出的样本数），录屏的 app 取它。
    # Get-CapOutLines 以 return , $out 交回数组本身，直接赋值（外面再套 @() 会多一层）
    $hwOut = Get-CapOutLines $SelfTestRecHwTryText
    $hwTry = @($hwOut | Where-Object { $_ -clike 'REC-HWTRY *' })
    $logDir12 = Join-Path ([IO.Path]::GetTempPath()) ('capcheck-st12-' + [Guid]::NewGuid().ToString('N'))
    $outDir12 = Join-Path $logDir12 'out'
    New-Item -ItemType Directory -Force $outDir12 | Out-Null
    try {
        [IO.File]::WriteAllLines((Join-Path $logDir12 'd3d12umd-4242.log'), [string[]]@(
                'video: caps verdict device 0x1: decode=1 process=0 encode=1',
                'CreateVideoEncoder: invalid argument: EncodeProfile=4 (0x4): the profile is not supported, return E_INVALIDARG (0x80070057)',
                'DestroyDevice'), $Utf8)
        $u12 = Save-CapUmdLog 4242 $outDir12 'rec-hw' $logDir12 20000 -Prefix 'd3d12umd'
        $u12File = Test-Path -LiteralPath (Join-Path $outDir12 'umd-rec-hw-cap-d3d12umd-4242.txt')
        $u12None = Save-CapUmdLog 4343 $outDir12 'rec-hw' $logDir12 20000 -Prefix 'd3d12umd'
    } finally {
        Remove-Item -LiteralPath $logDir12 -Recurse -Force -ErrorAction SilentlyContinue
    }
    $block12 = Get-RecDiagBlock 'rec-hw' 'cap-rec-hw.txt' $SelfTestRecHwTryText 'd3d10umd-4242.log' ([string[]]@('CreateDevice')) @() $u12
    $block12None = Get-RecDiagBlock 'rec-hw' 'cap-rec-hw.txt' $SelfTestRecHwTryText 'd3d10umd-4242.log' ([string[]]@()) @() $u12None
    $blockNo12 = Get-RecDiagBlock 'rec-sw-gpu' 'cap-rec-sw-gpu.txt' $SelfTestRecFinalizeTimeoutText 'd3d10umd-4242.log' ([string[]]@()) @()
    $wd = Read-CapResult "REC stage=readback FAIL call=watchdog hr=0x800705B4`r`nTEST cap_rec_sw-gpu FAIL written=14 readback=212 reason=stage timeout`r`n"
    $good = ($hwTry.Count -eq 7 -and $hwTry[-1] -ceq 'REC-HWTRY result=accepted' -and
        $hwOut -contains 'REC-ENUM approved count=0 hr=0x00000000' -and
        $hwOut -contains 'REC transform[0] category=video-encoder name="-" hardware_url=-' -and
        $u12.Name -ceq 'd3d12umd-4242.log' -and @($u12.Lines).Count -eq 3 -and $u12File -and @($u12None.Lines).Count -eq 0 -and
        $block12 -contains 'CAPDIAG rec-hw umd12 == d3d12umd-4242.log 3 line(s); shown: all' -and
        $block12 -contains 'CAPDIAG rec-hw umd12 | CreateVideoEncoder: invalid argument: EncodeProfile=4 (0x4): the profile is not supported, return E_INVALIDARG (0x80070057)' -and
        $block12None -contains 'CAPDIAG rec-hw umd12 == d3d12umd-4343.log 0 line(s); shown: none (no log of the capprobe process in C:\rock5t\tmp)' -and
        @($blockNo12 | Where-Object { $_ -clike '* umd12 *' }).Count -eq 0 -and
        '... invalid argument: x' -match $CapDiagUmdPattern -and
        $wd.Name -eq 'rec_sw-gpu' -and $wd.Frames -eq 14 -and $wd.App -eq 212 -and $wd.Reason -ceq 'stage timeout')
    $ok = (Test-Case 'rec-hw-diag' $good ("hwtry={0} last=[{1}] u12={2}/{3} block12={4} wd={5}/{6}/{7}" -f $hwTry.Count,
            $(if ($hwTry.Count) { $hwTry[-1] } else { '' }), @($u12.Lines).Count, $u12File, $block12.Count, $wd.Frames, $wd.App,
            $wd.Reason)) -and $ok

    # 录屏的用户态入口计数（Format-RecUmdLine）：只数整行是 VideoVpBlt 的入口行（行尾空白不算差别），带参数的关键行
    # 与别的入口不算；没有日志时两项都是 0。
    $umdVp = Format-RecUmdLine 'dflip' 'rec-sw-gpu' ([string[]]@('CreateDevice', 'VideoVpBlt', 'ResourceMap', 'VideoVpBlt ', 'VideoVpBlt #2: x'))
    $umdNone = Format-RecUmdLine 'dflip' 'rec-sw-gpu' ([string[]]@())
    $good = ($umdVp -ceq 'CAPUMD scene=dflip method=rec-sw-gpu umd_lines=5 vpblt=2' -and
        $umdNone -ceq 'CAPUMD scene=dflip method=rec-sw-gpu umd_lines=0 vpblt=0')
    $ok = (Test-Case 'rec-umd-count' $good ('[{0}] [{1}]' -f $umdVp, $umdNone)) -and $ok

    # 33. mpoyuv 配 wb 的场景时长与连拍（Test-WbMotionPlan，时间模型取开发板实测的读数）：
    #     场景表的 4 秒移动加 40 秒静止五条全部成立；那次上板用的 3 秒加 15 秒不成立两条（第一次取帧离移动段末尾
    #     只有 0.05 秒；场景 18 秒就退出，12 次取帧要到约 38 秒）；移动段 6 秒越过折返点，第二次取帧也还在移动段里。
    # Test-WbMotionPlan 以 return , $why 交回数组本身，直接赋值（外面再套 @() 会多一层）
    $planNow = Test-WbMotionPlan $SceneTable['mpoyuv']
    $old = $SceneTable['mpoyuv'].Clone()
    $old.WbArgs = @('-mpoyuv', '-fmt', 'nv12', '-cs', '8', '-seconds', '3', '-hold', '15')
    $planOld = Test-WbMotionPlan $old
    $long = $SceneTable['mpoyuv'].Clone()
    $long.WbArgs = @('-mpoyuv', '-fmt', 'nv12', '-cs', '8', '-seconds', '6', '-hold', '40')
    $planLong = Test-WbMotionPlan $long
    $good = ($planNow.Count -eq 0 -and
        $planOld.Count -eq 2 -and $planOld[0] -clike 'first shot at 2.95 s *' -and
        $planOld[1] -ceq 'last shot ends at 37.95 s after the scene ends at 18 s' -and
        $planLong.Count -eq 2 -and $planLong[0] -clike 'moving 6 s passes the turn at 4.15 s' -and
        $planLong[1] -clike 'second shot at 4.85 s *')
    $ok = (Test-Case 'wb-motion-plan' $good ("now=[{0}] old=[{1}] long=[{2}]" -f ($planNow -join '; '),
            ($planOld -join '; '), ($planLong -join '; '))) -and $ok

    Say ("RESULT pass={0} fail={1} skip=0" -f $script:StPass, $script:StFail)
    return $(if ($ok) { 0 } else { 1 })
}

# ---- 会话 1（计划任务） -----------------------------------------------------------------------------------------------
# 做法照 screen-grab.ps1 的 Invoke-InSession1：建一次性交互计划任务，把本脚本以 -Session1 再运行一遍，
# 读它写的输出文件并原样打印。与 display-mode.ps1 的差别只在参数转发与超时：一次运行要跑好几个场景。
function Get-ConsoleUser {
    try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}
function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}
function Get-PwshExe {
    try { $p = [Environment]::ProcessPath; if ($p -and (Test-Path -LiteralPath $p)) { return $p } } catch { }
    foreach ($n in @('pwsh.exe', 'powershell.exe')) { $c = Join-Path $PSHOME $n; if (Test-Path -LiteralPath $c) { return $c } }
    return 'pwsh.exe'
}
# 计划任务当前的状态（Ready、Running 等）；任务不在或查不到时返回 $null。严格模式下不能对 $null 取 .State。
function Get-TaskState([string]$Name) {
    $t = Get-ScheduledTask -TaskName $Name -ErrorAction SilentlyContinue
    if ($null -eq $t) { return $null }
    return "$($t.State)"
}
# 一次运行要跑多久：每个截法一次等场景就绪（WaitSec）、一次截屏超时（截取秒数加 60 秒）、一次等场景
# 程序退出（60 秒），再加两个进程启动与日志收集的余量 30 秒；整体另加 90 秒给会话 1 的脚本启动、
# 计划任务注册与取回输出。三项等待与 Invoke-MethodRun 里的超时一一对应：少算时最坏路径会被外层
# 按超时停掉，拿不到结果。
function Get-RunBudget([string]$SceneName, [string]$MethodList) {
    $methods = Split-Methods $MethodList
    $spec = $SceneTable[$SceneName]
    $sec = 0
    foreach ($m in $methods) { $sec += Get-MethodCaptureSeconds $spec $m }
    return ($methods.Count * ([int]$spec.WaitSec + 150) + $sec) + 90
}
# 命令行里的一个参数加双引号。末尾的反斜杠加倍：命令行按 CommandLineToArgvW 的规则把 \" 读成字面的引号，
# 以反斜杠结尾的路径（例如 -ProbeDir C:\rock5t\tmp\）不加倍时，这个参数会把其后的参数全部并进来。
function ConvertTo-ArgText([string]$Text) {
    return '"' + ($Text -replace '(\\+)$', '$1$1') + '"'
}
# 会话 1 计划任务的启动方式：本脚本以 -Session1 再运行一遍，带上本次的全部选项。返回 Arguments（pwsh 的参数）、
# LogonType 与 RunLevel。RunLevel 取 Highest 的理由见文件头：子进程要读只许管理员读的内核日志。
function Get-Session1Launch {
    param([string]$ScriptPath, [string]$OutDir, [string]$SceneName, [string]$MethodList, [string]$ArchName,
        [int]$DisplayIndex, [string]$ProbeRoot, [string]$OutputFile, [string[]]$EnvPairs = @(), [bool]$DumpFrames = $false,
        [bool]$NonPrimarySel = $false)
    $inner = @('-NoProfile', '-WindowStyle', 'Hidden', '-File', (ConvertTo-ArgText $ScriptPath), '-Session1',
        '-Out', (ConvertTo-ArgText $OutDir), '-Scene', $SceneName, '-Method', (ConvertTo-ArgText $MethodList), '-Arch', $ArchName,
        '-Display', "$DisplayIndex", '-ProbeDir', (ConvertTo-ArgText $ProbeRoot), '-OutFile', (ConvertTo-ArgText $OutputFile))
    if ($EnvPairs -and $EnvPairs.Count) { $inner += @('-SceneEnv', (ConvertTo-ArgText ($EnvPairs -join ','))) }
    if ($DumpFrames) { $inner += '-Dump' }
    if ($NonPrimarySel) { $inner += '-NonPrimary' }
    return [pscustomobject]@{ Arguments = ($inner -join ' '); LogonType = 'Interactive'; RunLevel = 'Highest' }
}
# 会话 0 拿不到退出码时的原因（两行）：子进程没有写 CAPCHECK_EXIT_ 行，说明它停在脚本结束之前，而且没有经过
# 本脚本的 trap（崩溃、参数错误在脚本开始之前、被停掉）。写出输出文件的位置与行数、任务最后的状态与用时、
# 任务计划程序记下的结果码：子进程的退出码，或任务计划程序自己的状态码（例如 0x00041301 仍在运行、0x00041306
# 被停掉）。$LastResult 取不到时为 $null。任务计划程序给的是 uint32，崩溃码（例如 0xC0000005）超出 int 的范围，
# 按 64 位取低 32 位写出，uint32 与 int 两种取值写出同一串。
function Format-NoExitReason([string]$File, [int]$Lines, [string]$State, [int]$Seconds, $LastResult) {
    $result = if ($null -eq $LastResult) { 'n/a' } else { '0x{0:X8}' -f ([long]$LastResult -band 0xFFFFFFFFL) }
    $written = if ($Lines -gt 0) { "$Lines line(s)" } else { 'nothing written' }
    return @(
        'ERROR: the session 1 run wrote no CAPCHECK_EXIT_ line, so its exit code is unknown: it stopped before the end of the script (crashed, failed before the script started, or was stopped)',
        ("ERROR:   output file {0} ({1}); task state {2} after {3} s; last task result {4}" -f $File, $written, $State, $Seconds, $result)
    )
}
function Invoke-InSession1 {
    $user = Get-ConsoleUser
    if (-not $user) {
        Say 'ERROR: no console user: session 1 needs a user logged on at the board console (Linkr/RDP counts only as a console session)'
        Say '       log in at the board console, then re-run'
        Say 'RESULT pass=0 fail=0 skip=0 exit=2'
        return 2
    }
    $scriptPath = $PSCommandPath
    if (-not $scriptPath) { $scriptPath = $MyInvocation.MyCommand.Path }
    $exe = Get-PwshExe
    if (-not (Test-Path -LiteralPath $TempDir)) { New-Item -ItemType Directory -Force $TempDir | Out-Null }
    $stamp = Get-Date -Format 'HHmmss'
    $file = Join-Path $TempDir "capcheck-$stamp.txt"
    $taskName = "rock5t-capcheck-$stamp"
    $launch = Get-Session1Launch -ScriptPath $scriptPath -OutDir $Out -SceneName $Scene -MethodList $Method -ArchName $Arch `
        -DisplayIndex $Display -ProbeRoot $ProbeDir -OutputFile $file -EnvPairs $script:SceneEnvPairs -DumpFrames ([bool]$Dump) `
        -NonPrimarySel ([bool]$NonPrimary)
    $innerText = $launch.Arguments
    $budget = Get-RunBudget $Scene $Method
    Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue
    Say ("  console user {0}: task {1} runs the script once in session 1, run level {2} (up to {3} s)" -f $user, $taskName,
        $launch.RunLevel, $budget)
    Say ("  command: {0} {1}" -f $exe, $innerText)

    $code = '?'
    $registered = $false
    # 拿不到退出码时写原因要用的三项：任务最后的状态、从启动起的秒数、任务计划程序记下的结果码。
    $lastState = 'not started'
    $elapsed = 0
    $lastResult = $null
    try {
        $action = New-ScheduledTaskAction -Execute $exe -Argument $innerText
        $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType $launch.LogonType -RunLevel $launch.RunLevel
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
            -ExecutionTimeLimit (New-TimeSpan -Seconds ($budget + 60))
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName
        # 先等它进 Running（不然刚注册时读到 Ready 就直接判成功），再等它跑完。
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $st = Get-TaskState $taskName
        while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) {
            Start-Sleep -Milliseconds 200
            $st = Get-TaskState $taskName
        }
        while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt $budget) {
            Start-Sleep -Milliseconds 500
            $st = Get-TaskState $taskName
        }
        if ($st -eq 'Running') {
            Say ("ERROR: the session 1 task is still running after {0} s: stopped it, no result" -f $budget)
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
        }
        # 退出码行是子进程的最后一句：见到它才算跑完。刚注册的那次任务可能尚未启动，多等一会儿文件。
        $waitFile = [Diagnostics.Stopwatch]::StartNew()
        while ($waitFile.Elapsed.TotalSeconds -lt 15) {
            if (Test-Path -LiteralPath $file) {
                if ((Get-Content -LiteralPath $file -Raw -ErrorAction SilentlyContinue) -match 'CAPCHECK_EXIT_') { break }
            }
            Start-Sleep -Milliseconds 250
        }
        # 状态取不到（Get-ScheduledTask 没有返回）时记 unknown；结果码在注销任务之前取。
        $lastState = if ($null -eq $st) { 'unknown' } else { "$st" }
        $elapsed = [int]$sw.Elapsed.TotalSeconds
        try { $lastResult = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
    } catch {
        Say ("ERROR: the session 1 task could not run: {0}" -f $_.Exception.Message)
        Say '       run this from an elevated pwsh 7 as the board console user'
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { Say "WARNING: could not delete the task $taskName" }
        }
    }

    $lines = @()
    if (Test-Path -LiteralPath $file) { $lines = @(Get-Content -LiteralPath $file) }
    foreach ($l in $lines) { if ($l -match '^CAPCHECK_EXIT_') { $code = ($l -replace '^CAPCHECK_EXIT_', '').Trim() } }
    # 收尾两行排在子进程输出之前：末行留给子进程打的 RESULT，判据按末行读。
    Say ("  session 1 exit {0}" -f $code)
    # 输出文件留着：上板判据要把它当证据，与 -Out 目录一起取回电脑。
    if (Test-Path -LiteralPath $file) { Say ("  output kept: {0}" -f $file) }
    Say '-- session 1 output --'
    # 原样打印，不加缩进：CAPCHECK、CAPLOG、RESULT 各行在会话 0 与会话 1 两种运行方式下行首相同，
    # 判读脚本按行首（^CAPCHECK、^CAPLOG）取行。
    foreach ($l in $lines) {
        if (-not "$l".Trim()) { continue }
        if ("$l" -match '^CAPCHECK_EXIT_') { continue }
        Say (("$l").TrimEnd())
    }
    if ($code -eq '?') {
        $written = @($lines | Where-Object { "$_".Trim() }).Count
        foreach ($l in (Format-NoExitReason $file $written $lastState $elapsed $lastResult)) { Say $l }
        Say 'RESULT pass=0 fail=0 skip=0 exit=2'
        return 2
    }
    return [int]$code
}

# ---- 主流程 -----------------------------------------------------------------------------------------------------------
# 参数核对在映射到会话 1 之前做：用法错误不该等到会话 1 里才发现。-SelfTest 不启动任何程序，任何机器上都直接跑。
if ($SelfTest) { exit (Invoke-SelfTest) }

# -SceneEnv 经 -File 转发时是一个逗号分隔的字符串，这里统一拆成 NAME=VALUE 的列表。
$script:SceneEnvPairs = @($SceneEnv | ForEach-Object { $_.Split(',') } | Where-Object { $_ })
foreach ($p in $script:SceneEnvPairs) {
    if ($p -notmatch '^[A-Za-z_][A-Za-z0-9_]*=') { Fail-Usage ("-SceneEnv '{0}' is not NAME=VALUE" -f $p) }
}
if ($script:SceneEnvPairs.Count -and $Scene -eq 'desktop') { Fail-Usage '-SceneEnv needs a scene program: desktop has none' }

$methods = Split-Methods $Method
if (-not $methods.Count) { Fail-Usage ("-Method needs at least one of {0}" -f ($MethodNames -join ', ')) }
foreach ($m in $methods) {
    if ($MethodNames -notcontains $m) { Fail-Usage ("-Method '{0}' is not one of {1}" -f $m, ($MethodNames -join ', ')) }
}
if (($PrimaryOnlyScenes -contains $Scene) -and ($Display -ge 1 -or $NonPrimary)) {
    Fail-Usage ("-Scene {0} runs on the primary monitor only: drop -Display and -NonPrimary" -f $Scene)
}
# 选显示器只有三种写法：缺省的主显示器、-Display N、-NonPrimary。两种一起给时说不清选哪一台。
if ($NonPrimary -and $Display -ge 1) { Fail-Usage '-Display N and -NonPrimary pick different monitors: give one of them' }
if (-not $Out) { $Out = Join-Path (Join-Path $TempDir 'capcheck') ((Get-Date -Format 'HHmmss') + '-' + $Scene) }
$capExe = Get-ProbePath 'capprobe.exe' $Arch
if (-not (Test-Path -LiteralPath $capExe)) { Fail-Usage ("capprobe not found: {0} (set -ProbeDir)" -f $capExe) }
$sceneExe = Get-ProbePath 'd3d11probe.exe' 'arm64'
if ($Scene -ne 'desktop' -and -not (Test-Path -LiteralPath $sceneExe)) {
    Fail-Usage ("scene program not found: {0} (set -ProbeDir)" -f $sceneExe)
}

# -Session1 那次不再绕计划任务，直接在会话 1 里跑；结束时补一行退出码，外层按它取回结果。
# Invoke-CapCheck 以终止错误退出时由文件靠前的 trap 写出错误、RESULT … exit=2 与 CAPCHECK_EXIT_2。
if ($Session1) {
    $rc = Invoke-CapCheck
    Write-ExitLine $rc
    exit $rc
}

$psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
$board = Test-Path -LiteralPath $BoardKey
# 板上任何一条路都要管理员：会话 0 要建计划任务，会话 1 里直接运行要读只许管理员读的内核日志（见文件头）。
if ($board -and -not (Test-Admin)) {
    Say 'ERROR: run capture-check.ps1 from an elevated pwsh 7 on the board: the session 1 task needs it, and the kernel logs under C:\rock5t\gpu\logs are readable by SYSTEM and Administrators only'
    Say 'RESULT pass=0 fail=0 skip=0 exit=2'
    exit 2
}
if (-not $board) {
    # 电脑上没有 rk3588gpu 服务：本机桌面就是唯一能读的桌面，会话 0 下截不到可见画面，照常跑并记录结果。
    Say ("NOTE: {0} is not the board (no rk3588gpu service): the local desktop is the only one to read" -f $env:COMPUTERNAME)
} elseif ($psid -ne 0) {
    Say ("NOTE: already in session {0}: no scheduled task needed" -f $psid)
} else {
    Say 'capture-check: mapping the call into session 1 (this shell is in session 0)'
    exit (Invoke-InSession1)
}
exit (Invoke-CapCheck)
