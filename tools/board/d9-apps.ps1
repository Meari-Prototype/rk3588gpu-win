# tools/board/d9-apps.ps1：在开发板上安装、运行 D3D9 实际程序并判定结果。
# 程序清单、安装方式、运行方式、画面说明与判据见 docs/d3d9/testing/apps/testing.md。
# 四个命令：prepare 安装或解包（每项一行 PREP）；run 在会话 1 经一次性计划任务运行一个程序
# （画面表中"要预约"的程序不带 -Reserved 时拒绝运行、退出码非 0，见 Get-ReservationDecision），
# 收集退出码、结束方式（到时限被结束；DXUT 示例另有进程 CPU 时间连续 30 秒不前进的停止响应，
# 结束进程之前先写完整用户态转储）、用户态驱动日志、
# 应用事件日志与内核日志，判定是纯函数（Get-D3d9AppVerdict）；until-kill 程序的结论行写出呈现次数
# （0 次判 no-present、低于程序表呈现下限列判 few-presents，到时限前自己退出判 early-exit）；程序表可给每个程序配置
# 呈现失败行正则（Unigine 两项配置引擎自报的 can't present 行），输出命中时结论行写出行数与第一个错误码并判失败；
# 程序输出按行流式读（Read-AppOutput），只保留计数与首尾若干行，几十万行的输出也在时限内出结论行。
# adapter 查询本会话 D3D9 的适配器标识并打一行，run 用它先在会话 1 里选好适配器序号再运行示例；
# list 打印程序名、架构与要不要预约。
# 只用 PowerShell 7 自带的功能。
# 判定与清单是纯函数：tools/test/test-d9-apps.ps1 用 AST 取出后按板上日志行格式构造输入离线回放。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在开发板上安装、运行 D3D9 实际程序（DirectX SDK 示例、Unigine 基准、TrackMania、ILSpy）并判定。
.DESCRIPTION
  命令（第一个位置参数）：
    prepare [名字]  安装或解包各程序；给名字时只处理一项。每项一行 "PREP <名字> ok|skip|fail <原因>"。
    run <名字>      在会话 1 经一次性计划任务运行一个程序。要预约的程序不带 -Reserved 时拒绝运行
                    （退出码非 0，拒绝行写明程序名与 docs/testing/display-safety.md 的位置）。
                    DXUT 示例用 -Arch 选 x86/x64 的 exe，
                    其余程序架构固定。适配器序号缺省 -1 时先在会话 1 里查询并按驱动名选（adapter 命令；
                    查询没有产出 adapter 行时回退 0 号，并把查询输出的错误行打进 run 输出）；
                    加 -Trace 才设 RK_UMD_VERBOSE=1 与 D3D10UMD_D3D9_TRACE=1 收逐调用日志（缺省关：
                    逐调用日志把 x86 示例拖慢到时限内无法运行完，时限按不开日志的读数定），
                    加 -Env NAME=VALUE（可多次）在运行程序的同一个 cmd 行里设环境变量（值里有
                    cmd 的特殊字符 & | < > ^ % " ! 时报错退出、不运行；判据见 Get-RunEnvSetArgs），
                    运行参数按程序给（DXUT 示例是 -windowed 那一组，两个 Unigine 基准是安装包 D3D9 窗口
                    启动脚本的整行参数）。
                    加 -DumpAtSec <n> 时，找到被测进程后运行到第 n 秒给它写一次完整用户态转储
                    （<进程名>-<pid>-at<n>s.dmp，写在输出目录，不结束进程）；结束后复制程序目录与其
                    data 子目录下运行期间写过的 *.html、*.log（引擎日志），文件名前加 engine-。
                    加 -WinListAtSec 5,10,15 时，在运行程序的同一个 cmd 行里先以 start /b 启动一个
                    winlist 采样进程（同一个控制台，不开新窗口，不抢前台），到运行开始后的这几秒各列一次
                    会话 1 的可见顶层窗口（Z 序、前台标记、所属进程、矩形、类名、标题；非 ASCII 字符写成
                    \uXXXX），全文写进输出目录的 winlist.txt，run 输出摘出未隐藏、非零尺寸的窗口行。
                    秒数要在时限之内，非法取值时报错退出、不运行（见 ConvertTo-WinListSeconds）。
                    程序自己弹出、会挡住整个运行窗口的对话框（表见 Get-D3d9AppDialogs，例如 TrackMania 进游戏
                    之前的"网络检验"）缺省自动确认：同一个 cmd 行里再以 start /b 启动一个 dismiss 进程，
                    按类名与标题认那个窗口（窗口类 '#32770'、标题含"网络检验"），先用 UI Automation 找按钮调它的
                    InvokePattern 点下去，UIA 取不到时退回按类名 'Button' 的子窗口发 BM_CLICK——两种都不按坐标点。
                    只点确定/重试一类的按钮，取消/关闭（点了程序直接退出）一律不点（规则见 Select-DialogButton）；
                    每点一次写一行 dismiss 进输出目录的 dismiss.txt 并摘进 run 输出。表里没有的程序不开，
                    -NoAutoConfirm 关掉。
                    加 -SnapAtSec <n> 再启动一个 snap 进程：到第 n 秒用包根 capprobe.exe 截一帧
                    （-SnapMethod 选 dda|gdi|wgc，缺省 dda），PNG 落在输出目录（snap-<秒>-<判定>.png），
                    capprobe 的 TEST 行与 PNG 路径写成 snap 行摘进 run 输出——第一帧的画面本身留一份。
                    找到被测进程后持有它的句柄，结束后写出它的启动与退出时刻（相对运行开始的秒数）；
                    early-exit 的秒数按退出时刻计，不含脚本轮询的延迟。
                    到时或自动退出后收集：退出码、结束方式（到时被结束；DXUT 示例另有进程 CPU 时间
                    连续 30 秒不前进被结束——断言弹窗或挂住，结束前先写完整用户态转储，结论行写
                    stalled 与转储路径；until-kill 程序不判 stalled，挂住仍靠时限暴露）、本进程的适配器打开行与建设备行、
                    建设备时 GetCaps 的应答（D3D9 的 caps/caps2/dev/dev2/vs/ps 六个数，摘录里单独留一行）、
                    设备销毁那一刻写出的呈现计数最终值与退出追踪行（后者行首是设备状态 state=ok|lost|removed）
                    与失败码记录行（reason=entry-failed；摘录规则在 Select-UmdExcerptLines）、
                    until-kill 程序的呈现次数（用户态驱动日志里的 D3D9Present count 行）、
                    应用程序事件日志 1000/1001 的崩溃事件、运行期间的内核日志错误行
                    （按字节偏移取，运行期间日志轮转成 .log.1 时两段拼起来）。
                    末行 "APP <名字> RESULT pass|fail|info <原因>"（方括号里另记对话框点过几次与那一帧的判定）。
    dismiss         run 内部用：按 -DismissProc/-DismissClass/-DismissTitle 认对话框、点它的按钮，写进 -DismissOut。
    snap            run 内部用：到 -SnapAtSec 秒用 capprobe 截一帧，写进 -SnapOut。
    winlist         run 内部用：按 -WinListAtSec、-WinListT0 到点列出本会话的可见顶层窗口，写进 -WinListOut。
    adapter         查询本会话 D3D9 的适配器标识，打一行 "adapter <序号> reason=<原因> adapters=<清单>"。
                    要在运行程序的交互会话里执行（run 经一次性计划任务把它放进会话 1）；ssh 所在的
                    会话 0 里 D3D9 运行时返回 D3DERR_NOTAVAILABLE，查不到任何适配器。
    list            打印全部名字、架构、要不要预约与时限（与 testing.md 的程序清单一致）。
  程序与参数表见 docs/d3d9/testing/apps/testing.md。判定与准备用的规则写成纯函数：Get-D3d9AppVerdict
  （输入收集到的文本，输出结论与原因）、Read-AppOutput（按行流式读程序输出，取行数、首尾若干行、退出码
  与呈现失败行的行数和第一个错误码）、Get-UmdSectionLines（按进程名与起始 tick 取本进程的日志段落）、
  Select-UmdExcerptLines（摘进 run 输出的用户态驱动日志行：设备的行在前，设备销毁时的
  呈现计数最终值、退出追踪与失败码记录行接在后）、
  Get-AppCrashEventLines（按进程名取崩溃事件行）、Select-KernelFaultLines（取超时恢复与页错误行，在公共库 kernel-faults.ps1 里）、
  Get-D3d9PresentCount（取本进程的呈现次数）、Get-KernelLogSegment（按字节偏移取运行期间的内核日志，
  按驱动写的轮转记号认轮转，只有真的轮转了才把 .log.1 的尾部与新文件拼起来；与 Get-KernelLogRotateMarker
  一起在公共库 kernel-log-segment.ps1 里）、
  Get-StallDecision（CPU 时间连续多少秒不前进判停止响应；看门狗只对 DXUT 示例运行）、
  Write-StallDump（卡住进程结束前的完整用户态转储，-DumpAtSec 的定时转储也用它）、
  Get-TimedDumpDecision（-DumpAtSec 何时写定时转储）、Get-D3d9AppCatalog（程序清单数据）、
  Get-ReservationDecision（要预约的程序不带 -Reserved 的拦截）、
  Get-DxsdkSampleDirs（要解出的示例目录）、Get-D3d9AppArgs（按程序给
  运行参数）、Get-RunEnvSetArgs（校验 -Env 的 NAME=VALUE 并生成 cmd 的 set 片段）、Get-RunCmdArgs（会话 1 的 cmd 行）、Select-D3d9AdapterIndex（按驱动名选适配器序号）、
  Get-SessionAdapterPick（adapter 行的解析，并带回查询输出里的其他行）、Get-MsiWatchDecision（Unigine 安装何时结束）、
  Get-TmnfKnownPaths（TrackMania 的已知安装路径）、ConvertTo-WinListSeconds（-WinListAtSec 的解析与校验）、
  Get-WinListStartCmd（cmd 行里启动 winlist 采样进程的片段）、Format-WinListSample（一次窗口快照的输出行）、
  Select-WinListOutputLines（winlist.txt 里摘进 run 输出的行）、ConvertTo-AsciiText（非 ASCII 字符写成
  \uXXXX，经 ssh 不变成问号）、Format-AppEventLine（事件行；1001 另写 WER 的事件名与 P1～P4）。
  单测在 tools/test/test-d9-apps.ps1。
  下载件复制在 -AppsDir 下（子目录名与 tools-dl\d3d9-apps 一致），安装或解包的目标在
  <AppsDir>\dxsdk\ 与 <AppsDir>\install\ 下。本脚本只写输出目录，不改下载件。
.EXAMPLE
  pwsh -NoProfile -File tools\board\d9-apps.ps1 list
  pwsh -NoProfile -File tools\board\d9-apps.ps1 prepare
  pwsh -NoProfile -File tools\board\d9-apps.ps1 run dxut-BasicHLSL -Arch x86
  pwsh -NoProfile -File tools\board\d9-apps.ps1 run dxut-BasicHLSL -Arch x64 -Trace
  pwsh -NoProfile -File tools\board\d9-apps.ps1 run dxut-Text3D -Arch x64 -Env RK_UMD_TESTABORT=2
  pwsh -NoProfile -File tools\board\d9-apps.ps1 run unigine-tropics
  pwsh -NoProfile -File tools\board\d9-apps.ps1 run unigine-tropics -Reserved -Trace -TimeoutSec 150 -DumpAtSec 100
  pwsh -NoProfile -File tools\board\d9-apps.ps1 run trackmania -Reserved -Trace -TimeoutSec 240 -WinListAtSec 5,10,15
#>
# 文档：D9-TEST-APPS
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)][string]$Command = 'list',   # prepare | run | adapter | list | winlist（run 内部用）
    [Parameter(Position = 1)][string]$Name = '',
    [string]$AppsDir = 'C:\rock5t\apps\d3d9',             # 下载件的复制位置与安装目标的上层目录
    [string]$OutDir = 'C:\rock5t\tmp\d3d9apps',           # run 的证据输出目录
    [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
    [string]$UmdLogDir = 'C:\rock5t\tmp',                 # 用户态驱动日志 d3d10umd-<pid>.log 的目录
    [ValidateSet('x86', 'x64')][string]$Arch = 'x86',     # DXUT 示例选 x86 或 x64 的 exe
    [int]$Adapter = -1,                                   # 传给 DXUT 的 -adapter: 序号；-1 时先在会话 1 里查询再按驱动名选（见 Select-D3d9AdapterIndex）
    [switch]$Trace,                                       # 设 RK_UMD_VERBOSE=1 与 D3D10UMD_D3D9_TRACE=1 收逐调用日志；缺省关，时限按不开日志的读数定
    [string[]]$Env = @(),                                 # 运行示例的同一个 cmd 行里设的环境变量 NAME=VALUE，可给多个；值里有 cmd 特殊字符时报错退出（见 Get-RunEnvSetArgs）
    [int]$TimeoutSec = 0,                                 # 覆盖程序表里的缺省时限
    [switch]$Reserved,                                    # 放行画面表中"要预约"的程序；不带时 run 拒绝这些程序（见 Get-ReservationDecision）
    [int]$DumpAtSec = 0,                                  # 运行到第 n 秒给被测进程写一次完整用户态转储、不结束进程；0 不写（见 Get-TimedDumpDecision）
    [string]$WinListAtSec = '',                           # 运行开始后第几秒在会话 1 列出可见顶层窗口，如 5,10,15；空表示不列（见 ConvertTo-WinListSeconds）
    [string]$WinListOut = '',                             # winlist 命令的输出文件（run 生成，不要手工给）
    [long]$WinListT0 = 0,                                 # winlist 命令的计时起点，UTC 刻度（run 生成，不要手工给）
    [switch]$NoAutoConfirm,                               # 不自动确认程序自己弹出的对话框（表见 Get-D3d9AppDialogs）
    [string]$DismissProc = '',                            # dismiss 命令：要认哪个进程的窗口（进程名，run 生成）
    [string]$DismissClass = '',                           # dismiss 命令：窗口类名（精确比对）
    [string]$DismissTitle = '',                           # dismiss 命令：标题正则（大小写不敏感）
    [string]$DismissButton = '',                          # dismiss 命令：按钮名的偏好正则
    [string]$DismissAvoid = '',                           # dismiss 命令：不许点的按钮名正则（取消/关闭一类）
    [string]$DismissOut = '',                             # dismiss 命令的输出文件（run 生成，不要手工给）
    [long]$DismissT0 = 0,                                 # dismiss 命令的计时起点，UTC 刻度（run 生成）
    [int]$DismissMaxSec = 0,                              # dismiss 命令最多看多少秒（run 生成）
    [int]$SnapAtSec = 0,                                  # 运行开始后第几秒截一帧（0 表示不截，见 -SnapMethod）
    [ValidateSet('dda', 'gdi', 'wgc')][string]$SnapMethod = 'dda',  # 截法，传给 capprobe -method
    [string]$SnapProbe = '',                              # capprobe.exe 的位置；空表示脚本同目录（驱动包根）
    [string]$SnapOut = '',                                # snap 命令的输出文件（run 生成，不要手工给）
    [long]$SnapT0 = 0,                                    # snap 命令的计时起点，UTC 刻度（run 生成）
    [string[]]$SevenZipPath = @('C:\Program Files\7-Zip\7z.exe', 'C:\Program Files (x86)\7-Zip\7z.exe')
)
$ErrorActionPreference = 'Stop'
# 内核日志里页错误与超时恢复的判法（Get-KernelEventKind、Select-KernelFaultLines）与其它板上脚本共用
# kernel-faults.ps1：板上在脚本所在目录的 lib\ 下（驱动包里是 <包根>\lib\），仓库里在 tools\lib\。
# 内核日志段与轮转记号（Get-KernelLogRotateMarker、Get-KernelLogSegment）同样在 tools\lib\ 的
# kernel-log-segment.ps1 里，摆放位置与它相同。
# 只有 run 要读内核日志：主流程在 run 一支里 dot-source 这两个函数返回的路径（switch 的分支不另开作用域，
# 函数载入脚本作用域）。list、prepare 等不需要判法，库缺失时照常运行；run 缺库时在做任何准备之前停下。
function Find-KernelFaultsLib {
    $tried = @((Join-Path $PSScriptRoot 'lib\kernel-faults.ps1'), (Join-Path $PSScriptRoot '..\lib\kernel-faults.ps1'))
    $found = @($tried | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf })
    if (-not $found.Count) {
        throw ("kernel-faults.ps1 not found, tried: {0} (copy tools\lib\kernel-faults.ps1 to lib\ next to this script)" -f
            ($tried -join ', '))
    }
    $found[0]
}

# 内核日志段与轮转记号的公共库（见文件头注释），查找次序与 kernel-faults.ps1 相同。
function Find-KernelLogSegmentLib {
    $tried = @((Join-Path $PSScriptRoot 'lib\kernel-log-segment.ps1'), (Join-Path $PSScriptRoot '..\lib\kernel-log-segment.ps1'))
    $found = @($tried | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf })
    if (-not $found.Count) {
        throw ("kernel-log-segment.ps1 not found, tried: {0} (copy tools\lib\kernel-log-segment.ps1 to lib\ next to this script)" -f
            ($tried -join ', '))
    }
    $found[0]
}

# ---- 程序清单（纯函数）：名字、架构、运行形态、要不要预约、缺省时限 ----

# Kind 的两种取值：
#   dxut        DXUT 示例，-quitafterframe 自动退出；到时被结束判失败。CPU 看门狗只对这类程序
#               运行（断言弹窗或挂住要提前检出，见 Get-StallDecision）。
#   until-kill  查不到自动退出的参数，运行到时限被结束；到时结束是预期路径，提前退出判失败。
#               不判 stalled：ILSpy 这类程序加载后是静止的 WPF 界面，空闲时 CPU 时间可能 30 秒
#               不变，挂住仍靠时限暴露。
# Reserve 取自 testing.md 的画面说明表：画面查不清或含片头动画、场景切换的程序要预约。
#   run 不带 -Reserved 时拒绝这些程序（Get-ReservationDecision），防止在没有维护者看画面的
#   情况下跑出无法判读的画面（开发板实测：曾有三个程序在未预约时被跑过）。
# MinPresents 是 until-kill 程序的呈现次数下限（判据 3a，Get-D3d9AppVerdict 用它判 few-presents）：
#   DXUT 示例、Unigine、TrackMania 为 10；两个 ILSpy 为 1——ILSpy 是 WPF 程序，按事件重绘，
#   界面静止时不交帧（开发板实测一次 60 秒的运行只呈现 5 次），画面另按 Linkr 截图判定
#   （testing.md 的画面说明与判据 6）。DXUT 示例按自动退出判，不用这一列，取值只入表。
# TimeoutSec 是每个程序自己的时限（列表按它打印，run 按它结束进程），按程序取值，不共用一个数：
#   DXUT 示例 300 秒——关了垂直同步的 900 帧在 x64 上 19～47 秒跑完，x86 经模拟层的提交速率
#   约为 x64 的 1/12（Text3D：869 行、74 行内核日志每秒），900 帧要 200 秒以上；
#   HDRLighting 与 HDRPipeline 600 秒——这两项的帧率没有实测下限：HDRLighting 两个架构都到
#   时限，x64 在 131 秒里写了 122181 行内核日志仍未满 900 帧（帧率不超过 6.9 fps），x86 的提交
#   速率与 x64 基本相同（909 行对 933 行每秒），12 倍比值对它不成立；HDRPipeline 的 x86 段落
#   被内核日志轮转清零、x64 那次在运行时崩溃，没有可用的帧率读数；
#   其余程序沿用各自的值（Unigine 600、TrackMania 600、ILSpy 60），不随 DXUT 一起放宽。
#   Unigine 取 600 秒：180 秒内两张截图都是全黑，分不清世界没加载完还是没画出来，没有实测的
#   加载时间可依；600 秒与 TrackMania 的时限相同。
#   时限按不开逐调用日志的读数定：逐调用日志缺省关（-Trace 才设上），同一个 AntiAlias 打开日志后
#   300 秒未运行完、关闭时 57 秒退出（开发板实测），打开日志的读数不能作为时限的依据。
# Args 是运行参数（DXUT 示例由 Get-DxutAppArgs 生成，不用这一项）。两个 Unigine 基准取安装包
#   launchers/d3d9_windowed_1024x768.bat 的整行参数（与 d11-apps.ps1 取 d3d11 那份脚本的做法相同）：
#   - -video_app direct3d9：不给时引擎走 D3D10/11，绕开 D3D9 路径。开发板实测的本进程段落有 CreateDevice: D3D11.1 DDI device 与 panfrost screen ok；
#     D3D10/11 入口的 "OpenAdapter10_2: ACCEPT process …" 那一行按 Adapter.cpp 的 DebugPrintf 格式
#     构造（板上摘录原本只留 D3D9 前缀的行，摘录里看不到它）。
#   - -data_path ./、-engine_config data/unigine.cfg、-system_script <基准>/unigine.cpp：只给
#     -video_app 时引擎在安装根找 unigine.cfg，开发板实测输出
#     Xml::load(): can't open "C:/rock5t/apps/d3d9/install/unigine-tropics/unigine.cfg" file，随后
#     "clear video settings" 按缺省窗口（1280x720）运行，不加载基准的系统脚本与世界，窗口里只有
#     引擎标志与光标两笔绘制。
#   - Tropics 多一项 -extern_define RELEASE，两份启动脚本的差异照原样保留。
# AdapterEntry 是判据 1 认哪个入口的适配器打开行：d3d9 = 只认 D3D9 的 "OpenAdapter: ACCEPT "，
#   any = 也认 "OpenAdapter10:" 与 "OpenAdapter10_2:" 两个前缀。只有两个 Unigine 基准取 any，
#   其余程序取 d3d9——D3D9 程序若只经 D3D10/11 入口打开适配器，判定要写成没走 D3D9 路径。
# PresentFailPattern 是程序自己报的呈现失败行正则，缺省空（不判）。两个 Unigine 基准配置引擎的
#   "D3D9AppWindow::do_swap(): can't present device 0x..."：开发板实测两个基准从第一帧起每帧写一行
#   （Tropics 720,039 行、Sanctuary 691,579 行），而驱动的 Present 一次都没收到；这类行说明程序
#   没有画出来，命中时结论行写出行数与第一个错误码并判失败，不能因为设备建成、运行到时限就判 pass。
function Get-D3d9AppCatalog {
    $dxut = @('BasicHLSL', 'AntiAlias', 'HDRPipeline', 'HDRLighting', 'Instancing', 'ShadowMap',
        'ParallaxOcclusionMapping', 'SkinnedMesh', 'PostProcess', 'Text3D', 'CustomUI')
    # 帧率没有实测下限的两项单独取更大的值（理由见上一段注释）。
    $slowSamples = @{ 'HDRLighting' = 600; 'HDRPipeline' = 600 }
    $items = [Collections.Generic.List[object]]::new()
    foreach ($s in $dxut) {
        $timeout = $(if ($slowSamples.ContainsKey($s)) { $slowSamples[$s] } else { 300 })
        $items.Add([pscustomobject]@{
            Name = "dxut-$s"; Exe = "dxsdk\Bin\{arch}\$s.exe"; Archs = 'x86,x64'; Kind = 'dxut'
            Reserve = $false; TimeoutSec = $timeout; Manual = $false; Args = ''
            AdapterEntry = 'd3d9'; ExeLeaf = "$s.exe"; PresentFailPattern = ''; MinPresents = 10
        })
    }
    $items.Add([pscustomobject]@{
        Name = 'unigine-tropics'; Exe = 'install\unigine-tropics\Tropics.exe'; Archs = 'x86'; Kind = 'until-kill'
        Reserve = $true; TimeoutSec = 600; Manual = $false
        Args = '-video_app direct3d9 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script tropics/unigine.cpp -extern_define RELEASE'
        AdapterEntry = 'any'; ExeLeaf = 'Tropics.exe'
        PresentFailPattern = "D3D9AppWindow::do_swap\(\): can't present device 0x[0-9a-fA-F]+"; MinPresents = 10
    })
    $items.Add([pscustomobject]@{
        Name = 'unigine-sanctuary'; Exe = 'install\unigine-sanctuary\Sanctuary.exe'; Archs = 'x86'; Kind = 'until-kill'
        Reserve = $true; TimeoutSec = 600; Manual = $false
        Args = '-video_app direct3d9 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script sanctuary/unigine.cpp'
        AdapterEntry = 'any'; ExeLeaf = 'Sanctuary.exe'
        PresentFailPattern = "D3D9AppWindow::do_swap\(\): can't present device 0x[0-9a-fA-F]+"; MinPresents = 10
    })
    $items.Add([pscustomobject]@{
        Name = 'trackmania'; Exe = 'TmForever.exe'; Archs = 'x86'; Kind = 'until-kill'
        Reserve = $true; TimeoutSec = 600; Manual = $true; Args = ''
        AdapterEntry = 'd3d9'; ExeLeaf = 'TmForever.exe'; PresentFailPattern = ''; MinPresents = 10
    })
    $items.Add([pscustomobject]@{
        Name = 'ilspy-arm64'; Exe = 'install\ilspy-arm64\ILSpy.exe'; Archs = 'ARM64'; Kind = 'until-kill'
        Reserve = $false; TimeoutSec = 60; Manual = $false; Args = ''
        AdapterEntry = 'd3d9'; ExeLeaf = 'ILSpy.exe'; PresentFailPattern = ''; MinPresents = 1
    })
    $items.Add([pscustomobject]@{
        Name = 'ilspy-x64'; Exe = 'install\ilspy-x64\ILSpy.exe'; Archs = 'x64'; Kind = 'until-kill'
        Reserve = $false; TimeoutSec = 60; Manual = $false; Args = ''
        AdapterEntry = 'd3d9'; ExeLeaf = 'ILSpy.exe'; PresentFailPattern = ''; MinPresents = 1
    })
    $items.ToArray()
}

# 要解出的示例目录名（DXSDK\Samples\C++\Direct3D\<示例>\ 下的 .fx 等文件）：取自程序清单里的 DXUT 示例，
# 清单改名时这里跟着变。prepare 把每个目录解到 dxsdk\<示例>\，示例从 exe 目录逐级向上找 .fx 时命中。
function Get-DxsdkSampleDirs {
    @(Get-D3d9AppCatalog | Where-Object { $_.Kind -eq 'dxut' } | ForEach-Object { $_.Name -replace '^dxut-', '' })
}

# 预约拦截（纯函数）：画面表中"要预约"的程序（画面查不清或含片头动画、场景切换，判读要维护者
# 在场看 Linkr 截图），run 不带 -Reserved 时拒绝运行，退出码非 0。拒绝行写明程序名、防闪烁规则
# 文档的位置（docs/testing/display-safety.md）与放行开关；带 -Reserved 时照常运行。
# 曾有三个要预约的程序在没有预约的情况下被运行（开发板实测），拦截因此改为脚本负责。
function Get-ReservationDecision {
    param([string]$Name, [bool]$Reserve, [bool]$Reserved)
    if (-not $Reserve -or $Reserved) {
        return [pscustomobject]@{ Refused = $false; Lines = [string[]]@() }
    }
    [pscustomobject]@{
        Refused = $true
        Lines = [string[]]@(
            "run '$Name' refused: this program is on the reservation list (its picture could not be verified; see the picture table in docs/d3d9/testing/apps/testing.md)."
            "Run it only with the maintainer ready: d9-apps.ps1 run $Name -Reserved, and judge the picture from Linkr screenshots."
            "Display-safety rules: docs/testing/display-safety.md"
        )
    }
}

# ---- 判定与证据抽取：判定是纯函数，只吃文本；Read-AppOutput 只按行读程序输出文件，不载入全文 ----

# 按行流式读程序输出（app-out.txt），只保留计数与首尾若干行，不把整个文件读进内存。
# 程序输出可能几十万行、几十 MB：Unigine 两个基准每帧写一行 "can't present device"，
# 开发板实测 Tropics 720,118 行、42,488,946 字节，Sanctuary 同样量级。逐行 ReadLine 读入，
# 每行只做计数、首尾缓冲与一次呈现失败正则匹配；内存占用与行数无关。
#   $PresentFailPattern  程序自报的呈现失败行正则（清单的 PresentFailPattern），空表示不判。
#   $HeadLines/$TailLines 保留的首尾行数，只用于 run 输出的摘录，不参与判定。
# 返回：
#   TotalLines          非空行之外也算的行数（StreamReader 的每个 ReadLine 结果计一行）；
#   Head/Tail           首 $HeadLines 行与末 $TailLines 行（不含 cmd 写的 APP_EXIT_ 行）；
#   ExitCode            输出末尾 APP_EXIT_<n> 行的 n，没有时为 '-1'；
#   PresentFailCount    匹配呈现失败正则的行数；
#   PresentFailFirstLine 第一条匹配行；PresentFailCode 从中取出的第一个 0x... 错误码。
function Read-AppOutput {
    param([string]$Path, [string]$PresentFailPattern = '', [int]$HeadLines = 8, [int]$TailLines = 8)
    $head = [Collections.Generic.List[string]]::new()
    $tail = [Collections.Generic.Queue[string]]::new()
    $total = 0
    $exitCode = '-1'
    $failCount = 0
    $failFirst = ''
    $re = $(if ($PresentFailPattern) { [regex]::new($PresentFailPattern, [Text.RegularExpressions.RegexOptions]::IgnoreCase) } else { $null })
    $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    $sr = $null
    try {
        $sr = [IO.StreamReader]::new($fs, [Text.UTF8Encoding]::new($false), $true)
        while ($null -ne ($line = $sr.ReadLine())) {
            if ($line.StartsWith('APP_EXIT_')) { $exitCode = $line.Substring(9).Trim(); continue }
            $total++
            if ($head.Count -lt $HeadLines) { $head.Add($line) }
            if ($TailLines -gt 0) {
                $tail.Enqueue($line)
                while ($tail.Count -gt $TailLines) { $null = $tail.Dequeue() }
            }
            if ($null -ne $re -and $re.IsMatch($line)) {
                $failCount++
                if ($failCount -eq 1) { $failFirst = $line }
            }
        }
    } finally {
        if ($sr) { $sr.Dispose() } else { $fs.Dispose() }
    }
    $failCode = ''
    if ($failFirst) {
        $m = [regex]::Match($failFirst, '0x[0-9a-fA-F]+')
        if ($m.Success) { $failCode = $m.Value }
    }
    [pscustomobject]@{
        TotalLines = $total; Head = [string[]]$head.ToArray(); Tail = [string[]]$tail.ToArray()
        ExitCode = $exitCode; PresentFailCount = $failCount; PresentFailFirstLine = $failFirst
        PresentFailCode = $failCode
    }
}

# 取一段用户态驱动日志里本进程的段落。输入是一份 d3d10umd-<pid>.log 的全部行：
# 段落头形如 "=== d3d10umd <版本> log, pid <n>, process <exe 路径>"，紧随的
# "=== log start: <时间> local, tick <n>" 写的是写这段时的 GetTickCount64（日志里是 32 位值）。
# 只取段头 process 含 $ProcessName、且 tick 不小于 $StartTick 的段落（同一 pid 复用时旧进程的段落
# 留在文件上面，不能混进来）。tick 按回绕比较；段头没有 tick 的旧格式段落不取。
# 返回 Lines（入选段落全部行）、Count（入选段落数）、Sections（文件里的段落总数）。
function Get-UmdSectionLines {
    param([string[]]$LogLines, [long]$StartTick, [string]$ProcessName)
    $secs = [Collections.Generic.List[object]]::new()
    $cur = $null
    foreach ($l in $LogLines) {
        if ($l -match '^=== d3d10umd \S+ log, pid \d+, process ') {
            $cur = @{ Header = $l; Tick = $null; Lines = [Collections.Generic.List[string]]::new() }
            $secs.Add($cur)
        }
        if ($null -eq $cur) { continue }
        $cur.Lines.Add($l)
        if ($null -eq $cur.Tick -and $l -match '^=== log start: \d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} local, tick (\d+)') {
            $cur.Tick = [long]$Matches[1]
        }
    }
    $sel = [Collections.Generic.List[string]]::new()
    $count = 0
    foreach ($s in $secs) {
        if ($s.Header -notmatch [regex]::Escape($ProcessName)) { continue }
        if ($null -eq $s.Tick) { continue }
        # tick 在日志里截成 32 位，按回绕比较；差超过半个回绕周期视为在起点之前。
        $d = ($s.Tick -band 0xFFFFFFFFL) - ($StartTick -band 0xFFFFFFFFL)
        if ($d -lt -2147483648L) { $d += 4294967296L }
        if ($d -lt 0 -or $d -gt 2147483647L) { continue }
        $count++
        foreach ($l in $s.Lines) { $sel.Add($l) }
    }
    [pscustomobject]@{ Lines = [string[]]$sel.ToArray(); Count = $count; Sections = $secs.Count }
}

# 从本进程的用户态驱动日志段落取呈现次数。驱动在每次调用呈现回调
# （pfnPresentCb）返回后无条件累加，不论回调成败；前 10 次各写一行、之后每 256 次一行
# "D3D9Present count #<n>"，设备销毁时再写一行 "D3D9Present count final #<n>"
# （D3D9Resource.cpp 的 D3D9PresentToRuntime 与 D3D9State.cpp 的 D3D9DestroyDevice）。
# 取这些行里最大的 n。没有走到回调的帧（路径判定拒绝：没有 pfnPresentCb、没有源分配、
# MSAA 源未解析、没有运行时上下文）不计入。
# 没有这类行时退回旧的限频行 "D3D9PresentCb ok|FAILED #<n>"：那是每个结果各自的
# 采样计数，只在第 1～3 次与之后每 1024 次（详细日志每 60 次）写一行，给出的是下界；
# 驱动包不带新计数行时靠它至少分得出 0 次与有呈现。
function Get-D3d9PresentCount {
    param([string[]]$UmdLines)
    $max = 0
    foreach ($l in $UmdLines) {
        if ($l -match 'D3D9Present count (?:final )?#(\d+)' -or $l -match 'D3D9PresentCb (?:ok|FAILED) #(\d+)') {
            $n = [int]$Matches[1]
            if ($n -gt $max) { $max = $n }
        }
    }
    $max
}

# 摘进 run 输出的用户态驱动日志行（纯函数）：先是认得这台设备的行（适配器放行、建屏、
# 建设备与拆设备），最多 $Max 行；再接设备销毁那一刻写的两类行——"D3D9Present count final"
# 与 "d3d9 exit trace:"（后者行首是销毁时刻的设备状态 state=），以及失败码记录行
# （"reason=entry-failed"）。两类后者的上限是 $MaxTrace 行、与前者去重。
#
# 后一类单独摘是因为它们在进程末尾写：上面那批行在前 12 行里常把设备销毁前的最后几步挤掉，
# 而判据第 1、2 条（docs\d3d9\device\README.md 的"TrackMania 第一帧后退出"）就靠这两类行回答
# "哪个入口把失败码交给了运行时、程序停在哪一步、设备当时是不是已被置成丢失或移除"。只改摘录，
# 不改判定：判据与呈现计数仍按各自来源算。
function Select-UmdExcerptLines {
    param([string[]]$UmdLines, [string]$OpenPattern = 'OpenAdapter: ', [int]$Max = 12, [int]$MaxTrace = 8)
    # 退出追踪行里也带 "DestroyDevice"（那是它记的最后一个入口），所以先按 $lateRx 把它们
    # 从第一批排掉，两批各按来源次序取、去重后接在一起：摘出的次序总是"设备的行在前、
    # 设备销毁那一刻的三类行在后"。
    $lateRx = 'D3D9Present count final |d3d9 exit trace: |reason=entry-failed'
    # 建设备时 GetCaps 的应答单独留一行：它给的是游戏据以判断硬件的那几个数（caps/caps2/dev/dev2/vs/ps），
    # 第一帧之后退出要看的就是这一行，而它的次序在 CreateDevice 之前，按前 12 行取会被设备的行挤掉。
    # 取最后一次应答（本次运行里运行时可能问几次，读数是同一份）。
    $capsRx = 'GetCaps D3D9 caps='
    $out = [Collections.Generic.List[string]]::new()
    $seen = [Collections.Generic.HashSet[string]]::new()
    foreach ($l in @($UmdLines | Where-Object {
                $_ -notmatch $lateRx -and $_ -notmatch $capsRx -and
                $_ -match ($OpenPattern + '|panfrost screen|CreateDevice|DestroyDevice')
            } | Select-Object -First $Max)) { if ($seen.Add($l)) { $out.Add($l) } }
    foreach ($l in @($UmdLines | Where-Object { $_ -match $capsRx } | Select-Object -Last 1)) {
        if ($seen.Add($l)) { $out.Add($l) }
    }
    foreach ($l in @($UmdLines | Where-Object { $_ -match $lateRx })) {
        if ($out.Count -ge ($Max + $MaxTrace)) { break }
        if ($seen.Add($l)) { $out.Add($l) }
    }
    [string[]]$out.ToArray()
}

# 从应用程序事件日志的行里取本进程的崩溃事件。$EventLines 的每行由 run 阶段渲染：
# "id=<1000|1001> time=<HH:mm:ss> <消息前两行>"，1000 的消息以 "Faulting application name: <exe>," 开头，
# 1001 的消息里 "P1: <exe>"。行内含进程名才认（别的进程的崩溃不拦）。
function Get-AppCrashEventLines {
    param([string[]]$EventLines, [string]$ProcessName)
    @($EventLines | Where-Object { $_ -match '^id=100[01]\b' -and $_ -match [regex]::Escape($ProcessName) })
}

# 超时恢复与页错误的事件行由 Select-KernelFaultLines 取（tools\lib\kernel-faults.ps1，与 capture-check.ps1、
# d9-apps.ps1、d11-apps.ps1、d12-apps.ps1、x8-run.ps1 共用；前缀清单、不算的说明行与按累计计数补记的规则见该文件头）。

# 取运行期间新增的内核日志行、认驱动自己写的轮转记号：Get-KernelLogRotateMarker 与 Get-KernelLogSegment 在公共库
# tools\lib\kernel-log-segment.ps1 里（与 d11-apps.ps1、d12-apps.ps1 共用；记号的样子、.log.1 与记号里的字节数怎么对齐、
# Lost 怎么判见该文件头）。run 一支 dot-source 它。三个输入是运行前、运行后与 .log.1 三份文件的字节（文件不存在时传
# 空数组），输出 { Lines; Rotated; Lost }。按字节偏移取段：运行期间文件轮转成 .log.1（64 MiB）后按行号取会得到 0 行。

# CPU 看门狗的判定（纯函数）：进程活着时，CPU 时间连续 $StallSec 秒没有前进判为 stalled
# （断言弹窗或挂住：等用户输入的对话框期间进程不消耗 CPU）。CPU 前进了返回 advance，
# 由调用处更新基线；没前进又没到时限返回 wait。时限取 30 秒：开发板实测一个 DXUT 示例的
# 断言弹窗期间进程 CPU 时间连续 30 秒不变，按本判定检出并结束进程。
# 本判定只用于 Kind='dxut' 的程序：until-kill 程序的既定通过路径是运行到时限被结束，
# 不判 stalled，挂住仍靠时限暴露。
function Get-StallDecision {
    param([double]$CpuNow, [double]$CpuLast, [datetime]$LastChange, [datetime]$Now, [int]$StallSec = 30)
    if ($CpuNow -ne $CpuLast) { return 'advance' }
    if (($Now - $LastChange).TotalSeconds -ge $StallSec) { return 'stalled' }
    'wait'
}

# 定时转储的判定（纯函数）：-DumpAtSec 大于 0、已找到被测进程、尚未写过、运行时间到达
# DumpAtSec 时返回 $true。用途是在程序正常运行中取一份完整内存（D3D9 运行时内部的错误记录、
# 设备对象与程序自己的状态），供事后离线解析；写完不结束进程，时限与判定照旧。
function Get-TimedDumpDecision {
    param([int]$DumpAtSec, [int]$WatchPid, [bool]$Done, [double]$ElapsedSec)
    return ($DumpAtSec -gt 0 -and $WatchPid -ne 0 -and -not $Done -and $ElapsedSec -ge $DumpAtSec)
}

# 卡住进程的完整用户态转储：判为 stalled 后、结束进程之前调用，把该进程的内存与线程栈
# 写进本次输出目录，供事后用调试器看各线程停在哪里（dxut-BasicHLSL x86 开堆检查时一次
# 判为 stalled，进程被结束前没有留下转储，各线程停在哪里无法知道，开发板实测）。
# 用 dbghelp.dll 的 MiniDumpWriteDump、DumpType 取 MiniDumpWithFullMemory（2）：
# 完整内存转储，异常参数与回调都不传。Add-Type 是 PowerShell 自带功能，dbghelp.dll 随 Windows 附带。
# 写失败（进程已退出、建不了文件、MiniDumpWriteDump 返回失败）时返回失败与原因，调用处
# 写出原因后照常结束进程，不因转储失败改变结束流程。
function Write-StallDump {
    param([object]$Process, [string]$DumpPath)
    try {
        if (-not ('RkMiniDump' -as [type])) {
            Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class RkMiniDump
{
    [DllImport("dbghelp.dll", SetLastError = true)]
    public static extern bool MiniDumpWriteDump(IntPtr hProcess, uint processId, IntPtr hFile, uint dumpType, IntPtr exceptionParam, IntPtr userStreamParam, IntPtr callbackParam);
}
'@
        }
        $fs = [IO.File]::Create($DumpPath)
        try {
            $ok = [RkMiniDump]::MiniDumpWriteDump($Process.Handle, [uint32]$Process.Id,
                $fs.SafeFileHandle.DangerousGetHandle(), 2, [IntPtr]::Zero, [IntPtr]::Zero, [IntPtr]::Zero)
            if (-not $ok) {
                $err = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
                return [pscustomobject]@{ Written = $false; Path = ''; Error = "MiniDumpWriteDump failed, Win32 error $err" }
            }
            return [pscustomobject]@{ Written = $true; Path = $DumpPath; Error = '' }
        } finally { $fs.Dispose() }
    } catch {
        return [pscustomobject]@{ Written = $false; Path = ''; Error = $_.Exception.Message }
    }
}

# 判定（纯函数）：输入 run 阶段收集到的文本，输出结论与原因。
#   $Kind          'dxut'（要自动退出）或 'until-kill'（运行到时限被结束）。
#   $UmdLines      本进程的用户态驱动日志段落（Get-UmdSectionLines 的输出）。
#   $EventLines    运行期间应用程序事件日志 1000/1001 的渲染行（全系统，按进程名过滤）。
#   $KernelLines   运行期间的内核日志段落行。
#   $ExitCode      程序退出码（到时被结束时无意义，取值 '-1'）。
#   $TimedOut      是否到时被结束。
#   $Stalled       是否因进程 CPU 时间连续 30 秒不前进（断言弹窗或挂住）被结束。仅 dxut 使用：
#                  CPU 看门狗只对 DXUT 示例运行，until-kill 程序不判 stalled（挂住仍靠时限暴露）。
#   $StallDumpPath 判 stalled 时结束进程前写的完整用户态转储路径（Write-StallDump 的输出，
#                  没写成时为空）。非空时拼进 stalled 原因，结论行带出转储路径。
#   $AdapterEntry  判据 1 认哪个入口的接受行（清单的 AdapterEntry）：
#                  'd3d9'（缺省）只认 D3D9 的 "OpenAdapter: ACCEPT "；
#                  'any' 也认 "OpenAdapter10: ACCEPT " 与 "OpenAdapter10_2: ACCEPT "。
#                  只给清单里取 any 的程序用，别处不放宽。
#   $PresentCount  本进程交给内核呈现回调的帧数（Get-D3d9PresentCount 的输出）。只对
#                  until-kill 判：0 次判 no-present，低于 $MinPresents 判 few-presents。
#   $MinPresents   呈现次数下限（程序表的 MinPresents 列）：DXUT 示例、Unigine、TrackMania
#                  为 10，两个 ILSpy 为 1（WPF 程序按事件重绘，界面静止时不交帧，开发板实测
#                  一次 60 秒的运行只呈现 5 次，画面另按 Linkr 截图判定）。
#   $PresentFailPattern 程序输出里程序自报的呈现失败行正则（清单的 PresentFailPattern）；空表示不判。
#   $PresentFailCount   程序输出里匹配这个正则的行数（Read-AppOutput 的输出）。
#   $PresentFailCode    第一条匹配行里的错误码。命中时判失败，原因写行数与错误码——
#                  程序自报呈现失败说明画面没有出来，设备建成、运行到时限都不足以判 pass。
#   $ElapsedSec    进程运行了多少秒（early-exit 的原因里写它）。
# 判据（docs/d3d9/testing/apps/testing.md 的"判据"一节）：
#   1 适配器打开：日志有 "OpenAdapter: ACCEPT "（适配器打开行；$AdapterEntry 为 any 时
#     也认 D3D10/11 两个入口的同形行）；
#   2 建成 HAL 设备（D3D9Ex 或 D3D9）：日志有 "panfrost screen ok"；
#     "panfrost screen failed"、"CreateDevice: REJECT"、"CreateDevice: device alloc failed"、
#     "CreateDevice: d3d10_create_device_screen failed"、"CreateDevice: context_create failed"
#     任一行出现都判建设备失败；
#   3 运行到自动退出或时限：dxut 到时被结束、CPU 时间连续 30 秒不前进被结束（stalled，断言弹窗
#     或挂住）都判失败，stalled 的原因带结束前写出的转储路径（见 $StallDumpPath）；
#     until-kill 在时限前自己退出判失败（early-exit，退出码 0 也一样），
#     到时被结束仍算达到。看门狗只对 dxut 运行，until-kill 不判 stalled，挂住仍靠时限暴露；
#   3a until-kill 另按呈现次数判：0 次判 no-present（一帧也没交给内核，画面不可能更新），
#     低于程序表的下限（$MinPresents）判 few-presents。0 次时原因写明进程活到了时限；
#   3b 程序自报的呈现失败（配置了 PresentFailPattern 的程序）：输出里有这类行判失败，原因写
#     行数与第一个错误码。它说明程序自己的画面没有出来，不能被设备建成掩盖；
#   4 没有本进程的崩溃事件（应用程序事件日志 1000、1001）；
#   5 内核日志没有超时恢复与页错误。
# 检查按 5→4→1→2→3 的顺序写原因（先写出崩溃与内核错误这类硬事实，再写证据缺口），
# 命中多条时全部列进 Reason。Result 取 pass、fail。
function Get-D3d9AppVerdict {
    param(
        [string]$Kind,
        [string[]]$UmdLines,
        [string[]]$EventLines,
        [string[]]$KernelLines,
        [string]$ProcessName,
        [string]$ExitCode,
        [bool]$TimedOut,
        [bool]$Stalled = $false,
        [string]$StallDumpPath = '',
        [ValidateSet('d3d9', 'any')][string]$AdapterEntry = 'd3d9',
        [int]$MinPresents = 10,
        [int]$PresentCount = 0,
        [string]$PresentFailPattern = '',
        [int]$PresentFailCount = 0,
        [string]$PresentFailCode = '',
        [int]$ElapsedSec = 0
    )
    $miss = [Collections.Generic.List[string]]::new()
    $crash = @(Get-AppCrashEventLines $EventLines $ProcessName)
    if ($crash.Count) { $miss.Add("crash event in the Application log: " + $crash[0].Substring(0, [Math]::Min(160, $crash[0].Length))) }
    $faults = @(Select-KernelFaultLines $KernelLines)
    if ($faults.Count) { $miss.Add("kernel log has timeout-recovery/page-fault lines: " + $faults.Count) }
    # 三个适配器打开入口的接受行只有前缀不同：D3D9 是 "OpenAdapter: "，D3D10/11 是
    # "OpenAdapter10: " 与 "OpenAdapter10_2: "（D3D9Adapter.cpp 与 Adapter.cpp 的 __func__）。
    $openPattern = $(if ($AdapterEntry -eq 'any') { 'OpenAdapter(10_2|10)?: ACCEPT ' } else { 'OpenAdapter: ACCEPT ' })
    $open = @($UmdLines | Where-Object { $_ -match $openPattern })
    if (-not $open.Count) {
        $refuse = @($UmdLines | Where-Object { $_ -match 'OpenAdapter(10_2|10)?: REFUSE |OpenAdapter(10_2|10)?: REJECT ' } | Select-Object -First 1)
        $d3d10 = @($UmdLines | Where-Object { $_ -match 'OpenAdapter(10_2|10): ACCEPT ' } | Select-Object -First 1)
        $why = if ($refuse.Count) { 'adapter open refused: ' + $refuse[0].Substring(0, [Math]::Min(140, $refuse[0].Length)) }
        elseif ($d3d10.Count) { 'the adapter was opened through the D3D10/11 entry, so the program did not use D3D9: ' + $d3d10[0].Substring(0, [Math]::Min(140, $d3d10[0].Length)) }
        else { 'no OpenAdapter ACCEPT line in the UMD log' }
        $miss.Add("adapter not opened on this driver ($why)")
    }
    $ok = @($UmdLines | Where-Object { $_ -match 'panfrost screen ok' })
    if (-not $ok.Count) {
        $bad = @($UmdLines | Where-Object {
                $_ -match 'panfrost screen failed|CreateDevice: REJECT |CreateDevice: device alloc failed|CreateDevice: d3d10_create_device_screen failed|CreateDevice: context_create failed'
            } | Select-Object -First 1)
        $why = if ($bad.Count) { 'device creation failed: ' + $bad[0].Substring(0, [Math]::Min(140, $bad[0].Length)) } else { 'no panfrost screen ok line in the UMD log' }
        $miss.Add("no HAL device created ($why)")
    }
    if ($Kind -eq 'dxut') {
        # stalled 只在 dxut 分支判：CPU 看门狗只对 DXUT 示例运行，断言弹窗或挂住提前结束。
        # 结束进程前写的完整用户态转储路径拼进原因（Write-StallDump，没写成时为空）。
        if ($Stalled) {
            $why = "stalled: the process CPU time was unchanged for 30 s (assertion dialog or hang); killed before the time limit"
            if ($StallDumpPath) { $why += "; full user-mode dump: $StallDumpPath" }
            $miss.Add($why)
        }
        elseif ($TimedOut) { $miss.Add("killed at the time limit; this sample should exit by itself after the frame count") }
        elseif ($ExitCode -ne '0') { $miss.Add("exit=$ExitCode, want 0") }
    }
    else {
        # until-kill 不判 stalled：既定通过路径是运行到时限被结束，挂住仍靠时限暴露。
        # 呈现次数先判：0 次说明一帧也没交给内核，画面不可能更新（开发板实测两个 Unigine
        # 基准与 TrackMania 都出现过），这时写明进程活到了时限，不停在"设备建成"上判通过。
        # 下限取程序表的 MinPresents 列：多数程序 10，两个 ILSpy 1（WPF 程序按事件重绘）。
        if ($PresentCount -le 0) {
            $life = if ($TimedOut) { "the process ran to the time limit (${ElapsedSec}s)" } else { "the process exited before the time limit (${ElapsedSec}s)" }
            $miss.Add("no-present: no frame reached the kernel present callback; $life")
        }
        elseif ($PresentCount -lt $MinPresents) {
            $miss.Add("few-presents: only $PresentCount frame(s) reached the kernel present callback (want $MinPresents or more)")
        }
        # 到时限之前自己退出：退出码 0 也不判通过（TrackMania 呈现 1 帧后 26 秒退出码 0，开发板实测）。
        if (-not $TimedOut) {
            $miss.Add("early-exit: the program exited by itself with exit=$ExitCode after ${ElapsedSec}s, before the time limit")
        }
    }
    # 程序自报的呈现失败（清单里配置了 PresentFailPattern 的程序）：从第一帧起每帧一行说明画面
    # 没有出来，设备建成与运行到时限都不能判 pass。原因写行数与第一个错误码。
    if ($PresentFailCount -gt 0) {
        $code = $(if ($PresentFailCode) { $PresentFailCode } else { 'unknown' })
        $miss.Add("present-fail: $PresentFailCount line(s) in the program output report a failed present; first error code $code")
    }
    $summary = "OpenAdapter ACCEPT x$($open.Count), panfrost screen ok x$($ok.Count), crash events $($crash.Count), kernel fault lines $($faults.Count)"
    # until-kill 的结论行写出呈现次数（判据 3a）。
    if ($Kind -ne 'dxut') {
        $summary = "OpenAdapter ACCEPT x$($open.Count), panfrost screen ok x$($ok.Count), presents $PresentCount, crash events $($crash.Count), kernel fault lines $($faults.Count)"
    }
    # 配置了呈现失败正则的程序另写程序自报的失败行数。
    if ($PresentFailPattern) { $summary += ", program present-fail lines $PresentFailCount" }
    $result = $(if ($miss.Count) { 'fail' } else { 'pass' })
    $reason = if ($miss.Count) { ($miss -join '; ') + " [$summary]" } else { $summary }
    [pscustomobject]@{ Result = $result; Reason = $reason }
}

# 选 D3D9 适配器序号，规则与 mesa\tests\d3d9probe\d3d9probe.c 的 pick_adapter 相同：
#   1. 驱动名含 rk3588gpu_umd 的第一个（本 GPU）；
#   2. 没有时取厂商号不是 0x1414（微软的软件适配器 Microsoft Basic Render Driver）的第一个；
#   3. 都没有才用 0 号。
# 输入是 Get-D3d9AdapterList 的输出（每项有 Index、Driver、VendorId），也可以是同形状的对象。
# 开发板实测 0 号是 d3d10warp.dll（厂商 0x1414），1 号是本驱动 rk3588gpu_umd.dll（厂商 0x50434b52），
# 按本规则选到 1 号。
function Select-D3d9AdapterIndex {
    param([object[]]$Adapters)
    $list = @($Adapters | Where-Object { $null -ne $_ })
    if ($list.Count -eq 0) { return [pscustomobject]@{ Index = 0; Reason = 'no-adapter' } }
    if ($list.Count -eq 1) { return [pscustomobject]@{ Index = [int]$list[0].Index; Reason = 'only-adapter' } }
    $umd = @($list | Where-Object { $_.Driver -match 'rk3588gpu_umd' } | Select-Object -First 1)
    if ($umd.Count) { return [pscustomobject]@{ Index = [int]$umd[0].Index; Reason = 'driver-rk3588gpu_umd' } }
    $hw = @($list | Where-Object { [uint32]$_.VendorId -ne 0x1414 } | Select-Object -First 1)
    if ($hw.Count) { return [pscustomobject]@{ Index = [int]$hw[0].Index; Reason = 'first-non-microsoft-vendor' } }
    [pscustomobject]@{ Index = 0; Reason = 'no-hardware-adapter-adapter-0' }
}

# 解析 adapter 命令输出的一行："adapter <序号> reason=<原因> adapters=<清单>"。多行时取最后一行
# （输出里可能混有 pwsh 的提示行或重试的输出）。没有这一行（查询任务没能运行、D3D9 查询没有
# 输出）时回退 0 号，原因写 session1-query-failed，由调用处打印。
# Other 是输出里除命中的 adapter 行之外的行（查询任务注册或运行出错时的错误行、提示行），原样
# 带回：回退路径的 adapter-s1.txt 未必存在，调用处把这些行打进 run 输出，失败原因不丢。
function Get-SessionAdapterPick {
    param([string[]]$Lines)
    $all = @($Lines)
    $idx = -1; $reason = ''; $line = ''
    for ($i = $all.Count - 1; $i -ge 0; $i--) {
        if ("$($all[$i])" -match '^adapter (\d+) reason=(\S+)') {
            $idx = [int]$Matches[1]; $reason = $Matches[2]; $line = "$($all[$i])"
            break
        }
    }
    $other = [Collections.Generic.List[string]]::new()
    foreach ($l in $all) { if ("$l" -cne $line) { $other.Add("$l") } }
    if ($idx -ge 0) {
        return [pscustomobject]@{ Index = $idx; Reason = $reason; Line = $line; Other = [string[]]$other.ToArray() }
    }
    [pscustomobject]@{ Index = 0; Reason = 'session1-query-failed'; Line = ''; Other = [string[]]$other.ToArray() }
}

# ---- 输出辅助 ----

# PREP / APP 行的打印。程序输出英文：经 ssh 传回的中文会成为乱码。
function Write-PrepLine {
    param([string]$Item, [string]$Status, [string]$Why)
    "PREP $Item $Status $Why"
}

# ---- prepare：安装或解包 ----

# 下载件里各项的源位置（子目录名与 tools-dl\d3d9-apps 一致）。
function Get-PrepSourcePath {
    param([string]$AppsDir, [string]$Item)
    switch ($Item) {
        'dxsdk-samples'    { Join-Path $AppsDir 'dxsdk-jun10\DXSDK_Jun10.exe' }
        'dxsdk-redist'     { Join-Path $AppsDir 'dxsdk\Redist\DXSETUP.exe' }
        'unigine-tropics'  { Join-Path $AppsDir 'unigine-tropics\Unigine_Tropics-1.3.msi' }
        'unigine-sanctuary'{ Join-Path $AppsDir 'unigine-sanctuary\Unigine_Sanctuary-2.3.msi' }
        'tmnf'             { Join-Path $AppsDir 'tmnf\tmnationsforever_setup.exe' }
        'ilspy-arm64'      { Join-Path $AppsDir 'ilspy10\ILSpy_binaries_10.0.0.8330-arm64.zip' }
        'ilspy-x64'        { Join-Path $AppsDir 'ilspy10\ILSpy_selfcontained_10.0.0.8330-x64.zip' }
        'dotnet10-runtime' { Join-Path $AppsDir 'dotnet10-desktop\windowsdesktop-runtime-10.0.14-win-arm64.exe' }
        default            { '' }
    }
}

function Find-SevenZip {
    param([string[]]$Candidates)
    foreach ($p in $Candidates) { if (Test-Path -LiteralPath $p) { return $p } }
    return $null
}

# DXSDK 解出物到目标布局的移动对：每项是 @(源, 目标)，前四项是 Bin\x86、Bin\x64、Media、Redist，
# 第五项把解出的 HDRCubeMap\room.x 单个文件移到 Media\room.x，之后按 $Samples 追加示例目录
# （解出的 DXSDK\Samples\C++\Direct3D\<示例>\ 移到 dxsdk\<示例>\）。
# 第一项写成 @(($SrcBin + '\x86'), $BinX86)：逗号优先于加号，少一层括号会把两个路径拼成一个字符串
# （板上报 "…\Bin\x86 C:\rock5t\apps\d3d9\dxsdk\Bin\x86 missing after extraction"）。
# room.x 那一项补 ShadowMap 缺的共享网格：ShadowMap 的对象网格表（shadowmap.cpp 的 g_aszMeshFile）首项
# room.x 在下载件里不在 ShadowMap 目录（那里只有 ring.x、spotlight.x 与 .fx），也不在 Samples\Media 的
# 任何一层（Media 根没有散文件，room.x 只在 HDRCubeMap 目录与 Media\ChairScene 下），DXUT 的媒体查找
# （exe 目录上两级与 exe 同名目录、逐级向上的原名与 media\ 前缀，SDKmisc.cpp 的 DXUTFindDXSDKMediaFileCch）
# 到不了这两处，示例建设备后加载第一个网格就以退出码 4 退出（板上实测）。移到 Media 根后，从 exe 目录
# 逐级向上的 media\room.x 在 dxsdk\Media 命中；room.x 内嵌的纹理路径 misc\env2.bmp 等按 mesh 所在目录
# 解析（SDKmesh.cpp 的 CreateMaterials 先试 mesh 目录），落进已解出的 Media\misc\。
function Get-DxsdkMovePairs {
    param([string]$SrcBin, [string]$BinX86, [string]$BinX64, [string]$SrcMedia, [string]$Media,
        [string]$SrcRedist, [string]$RedistDir, [string]$SrcD3d, [string]$AppsDir, [string[]]$Samples)
    $pairs = @(@(($SrcBin + '\x86'), $BinX86), @(($SrcBin + '\x64'), $BinX64), @($SrcMedia, $Media),
        @($SrcRedist, $RedistDir), @((Join-Path (Join-Path $SrcD3d 'HDRCubeMap') 'room.x'), (Join-Path $Media 'room.x')))
    foreach ($s in $Samples) { $pairs += , @((Join-Path $SrcD3d $s), (Join-Path $AppsDir "dxsdk\$s")) }
    $pairs
}

# DXSDK 示例：目标布局 <AppsDir>\dxsdk\{Bin\x86,Bin\x64,Media,Redist} 加 11 个示例目录 <AppsDir>\dxsdk\<示例>\，
# 另把 HDRCubeMap\room.x 单个文件移到 Media\room.x（ShadowMap 缺的共享网格，缘由见 Get-DxsdkMovePairs 注释）。
# 示例的 .fx 在 Samples\C++\Direct3D\<示例>\ 下，只解 Bin/Media/Redist 时示例以退出码 4 报找不到媒体文件。
# 已就位（含 Media\room.x 与每个示例目录）则 skip；缺时用 7-Zip 从 DXSDK_Jun10.exe 解出这些子目录，再移到位。
function Invoke-PrepDxsdkSamples {
    param([string]$AppsDir, [string[]]$SevenZipPath)
    $binX86 = Join-Path $AppsDir 'dxsdk\Bin\x86'
    $binX64 = Join-Path $AppsDir 'dxsdk\Bin\x64'
    $media = Join-Path $AppsDir 'dxsdk\Media'
    $mediaRoomX = Join-Path $media 'room.x'
    $samples = @(Get-DxsdkSampleDirs)
    $sampleDirs = @($samples | ForEach-Object { Join-Path $AppsDir "dxsdk\$_" })
    $missingSamples = @($sampleDirs | Where-Object { -not (Test-Path -LiteralPath $_) })
    if ((Test-Path -LiteralPath $binX86) -and (Test-Path -LiteralPath $binX64) -and (Test-Path -LiteralPath $media) -and
        (Test-Path -LiteralPath $mediaRoomX) -and -not $missingSamples.Count) {
        Write-PrepLine 'dxsdk-samples' 'skip' "(already in place: $binX86, $binX64, $media, Media\room.x, $($samples.Count) sample dirs)"
        return
    }
    $exe = Get-PrepSourcePath $AppsDir 'dxsdk-samples'
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-PrepLine 'dxsdk-samples' 'fail' "($exe not found; copy the downloaded file there)"
        return
    }
    $sz = Find-SevenZip $SevenZipPath
    if (-not $sz) {
        Write-PrepLine 'dxsdk-samples' 'fail' "(no 7-Zip found; extract DXSDK Samples Bin/Media/Redist, Media\room.x and the sample dirs on the PC and copy dxsdk\ over)"
        return
    }
    $tmp = Join-Path $AppsDir 'tmp-dxsdk-extract'
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
    New-Item -ItemType Directory -Force (Join-Path $AppsDir 'dxsdk') | Out-Null
    $patterns = @('DXSDK\Samples\C++\Direct3D\Bin\*', 'DXSDK\Samples\Media\*', 'DXSDK\Redist\*',
        'DXSDK\Samples\C++\Direct3D\HDRCubeMap\room.x') +
        @($samples | ForEach-Object { "DXSDK\Samples\C++\Direct3D\$_\*" })
    & $sz x $exe "-o$tmp" -y @patterns | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-PrepLine 'dxsdk-samples' 'fail' "(7z exit $LASTEXITCODE extracting DXSDK_Jun10.exe)"
        return
    }
    $srcBin = Join-Path $tmp 'DXSDK\Samples\C++\Direct3D\Bin'
    $srcD3d = Join-Path $tmp 'DXSDK\Samples\C++\Direct3D'
    $srcMedia = Join-Path $tmp 'DXSDK\Samples\Media'
    $srcRedist = Join-Path $tmp 'DXSDK\Redist'
    $pairs = @(Get-DxsdkMovePairs -SrcBin $srcBin -BinX86 $binX86 -BinX64 $binX64 -SrcMedia $srcMedia -Media $media `
        -SrcRedist $srcRedist -RedistDir (Join-Path $AppsDir 'dxsdk\Redist') -SrcD3d $srcD3d -AppsDir $AppsDir -Samples $samples)
    foreach ($pair in $pairs) {
        $from = $pair[0]; $to = $pair[1]
        if (-not (Test-Path -LiteralPath $from)) { Write-PrepLine 'dxsdk-samples' 'fail' "($from missing after extraction)"; return }
        if (-not (Test-Path -LiteralPath $to)) {
            New-Item -ItemType Directory -Force (Split-Path -Parent $to) | Out-Null
            Move-Item -LiteralPath $from -Destination $to
        }
    }
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
    $nx = @(Get-ChildItem $binX86 -Filter '*.exe' -ErrorAction SilentlyContinue).Count
    $n6 = @(Get-ChildItem $binX64 -Filter '*.exe' -ErrorAction SilentlyContinue).Count
    Write-PrepLine 'dxsdk-samples' 'ok' "(extracted with 7-Zip: $nx exe in Bin\x86, $n6 in Bin\x64, Media, Media\room.x, Redist and $($samples.Count) sample dirs in place)"
}

# x86 DXUT 示例链接 VC++ 2010 运行库（msvcr100.dll、msvcp100.dll），下载件里没有这两份。
# 从系统的 SysWOW64（x86 份）拷到 <AppsDir>\dxsdk\Bin\x86；源缺失时只注记，不判失败。
# 返回一段注记（以 "; " 开头），拼进 PREP 行的原因里。
function Copy-DxsdkX86Runtime {
    param([string]$BinX86, [string]$SourceDir)
    if (-not (Test-Path -LiteralPath $BinX86)) { return '; dxsdk\Bin\x86 missing, VC++ 2010 runtime not copied' }
    $copied = [Collections.Generic.List[string]]::new()
    $missing = [Collections.Generic.List[string]]::new()
    foreach ($dll in @('msvcr100.dll', 'msvcp100.dll')) {
        $to = Join-Path $BinX86 $dll
        if (Test-Path -LiteralPath $to) { continue }
        $from = Join-Path $SourceDir $dll
        if (Test-Path -LiteralPath $from) {
            Copy-Item -LiteralPath $from -Destination $to -Force
            $copied.Add($dll)
        }
        else { $missing.Add($dll) }
    }
    $note = ''
    if ($copied.Count) { $note += '; copied to Bin\x86 from SysWOW64: ' + ($copied -join ', ') }
    if ($missing.Count) { $note += '; not in SysWOW64: ' + ($missing -join ', ') }
    $note
}

# D3DX9 运行库：DXSETUP.exe /silent（二进制含 /silent 开关字符串，见 testing.md）。
# 跳过条件：SysWOW64（x86 份）与 System32（x64 份，ARM64 上是 ARM64X 映像）都有 d3dx9_43.dll。
# 每次先补 x86 示例的 VC++ 2010 运行库（Copy-DxsdkX86Runtime），跳过时也补。
function Invoke-PrepDxsdkRedist {
    param([string]$AppsDir)
    $x86Note = Copy-DxsdkX86Runtime (Join-Path $AppsDir 'dxsdk\Bin\x86') (Join-Path $env:windir 'SysWOW64')
    $x86 = Join-Path $env:windir 'SysWOW64\d3dx9_43.dll'
    $x64 = Join-Path $env:windir 'System32\d3dx9_43.dll'
    $have = (Test-Path -LiteralPath $x86) -and (Test-Path -LiteralPath $x64)
    if ($have) { Write-PrepLine 'dxsdk-redist' 'skip' "(d3dx9_43.dll already present in System32 and SysWOW64)$x86Note"; return }
    $setup = Get-PrepSourcePath $AppsDir 'dxsdk-redist'
    if (-not (Test-Path -LiteralPath $setup)) {
        Write-PrepLine 'dxsdk-redist' 'fail' "($setup not found; prepare dxsdk-samples first)$x86Note"
        return
    }
    $p = Start-Process -FilePath $setup -ArgumentList '/silent' -Wait -PassThru
    if ($p.ExitCode -ne 0) { Write-PrepLine 'dxsdk-redist' 'fail' "(DXSETUP /silent exit $($p.ExitCode))$x86Note"; return }
    if (-not ((Test-Path -LiteralPath $x86) -and (Test-Path -LiteralPath $x64))) {
        Write-PrepLine 'dxsdk-redist' 'fail' "(DXSETUP exit 0 but d3dx9_43.dll still missing: $x86 / $x64)$x86Note"
        return
    }
    $note = $x86Note
    if (-not (Test-Path -LiteralPath (Join-Path $env:windir 'System32\msvcr100.dll'))) {
        $note += ' (note: System32\msvcr100.dll missing, x64 DXUT samples need the VC++ 2010 runtime)'
    }
    Write-PrepLine 'dxsdk-redist' 'ok' "(DXSETUP /silent installed d3dx9_43)$note"
}

# Unigine 的 MSI 会带出 OpenAL 安装器 alredist.exe。它在没有界面的会话里不退出，msiexec 一直不结束，
# 后面的安装报 1618（另一个安装正在进行）。因此不等待 msiexec 自己退出：主程序到位且目标目录的文件数
# 连续 $SettleRounds 次不变时，结束 alredist.exe 与 msiexec，并停止 msiserver 服务。
# 返回值：exited（msiexec 自己退出）、stop（看门狗结束）、timeout（到 $LimitSec 仍未稳定）。
function Get-MsiWatchDecision {
    param([bool]$Exited, [bool]$MainExe, [int]$StableRounds, [int]$ElapsedSec, [int]$LimitSec,
        [int]$SettleRounds = 5)
    if ($Exited) { return 'exited' }
    if ($ElapsedSec -ge $LimitSec) { return 'timeout' }
    if ($MainExe -and $StableRounds -ge $SettleRounds) { return 'stop' }
    'wait'
}

# 等 msiexec：每 $PollSec 秒看一次主程序与目标目录的文件数，按 Get-MsiWatchDecision 决定。
# 结束安装时先杀 alredist.exe（可能多个），再杀本次 msiexec，最后停 msiserver。
function Wait-MsiInstall {
    param([Diagnostics.Process]$Process, [string]$MainExe, [string]$DestDir, [int]$LimitSec = 900, [int]$PollSec = 2)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $last = -1
    $stable = 0
    while ($true) {
        $Process.Refresh()
        $exited = $Process.HasExited
        $count = 0
        if (Test-Path -LiteralPath $DestDir) {
            $count = @(Get-ChildItem -LiteralPath $DestDir -Recurse -File -ErrorAction SilentlyContinue).Count
        }
        if ($count -eq $last) { $stable++ } else { $stable = 0; $last = $count }
        $d = Get-MsiWatchDecision -Exited $exited -MainExe (Test-Path -LiteralPath $MainExe) -StableRounds $stable `
            -ElapsedSec ([int]$sw.Elapsed.TotalSeconds) -LimitSec $LimitSec
        if ($d -eq 'exited') { return [pscustomobject]@{ Kind = 'exited'; ExitCode = $Process.ExitCode } }
        if ($d -eq 'wait') { Start-Sleep -Seconds $PollSec; continue }
        Stop-Process -Name 'alredist' -Force -ErrorAction SilentlyContinue
        Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue
        Stop-Service -Name 'msiserver' -Force -ErrorAction SilentlyContinue
        return [pscustomobject]@{ Kind = $d; ExitCode = $null }
    }
}

# Unigine 两个基准：msiexec 指定 INSTALLDIR 安装到 <AppsDir>\install\unigine-<名字>。
# 已装（目标有主程序 exe）则 skip；msiexec 退出码 0 与 3010（重启请求）都算装好；
# 看门狗结束时只要主程序到位也算装好。
function Invoke-PrepUnigine {
    param([string]$AppsDir, [string]$Item)
    $msi = Get-PrepSourcePath $AppsDir $Item
    $exeName = $(if ($Item -eq 'unigine-tropics') { 'Tropics.exe' } else { 'Sanctuary.exe' })
    $dest = Join-Path $AppsDir "install\$Item"
    $destExe = Join-Path $dest $exeName
    if (Test-Path -LiteralPath $destExe) { Write-PrepLine $Item 'skip' "($destExe already installed)"; return }
    if (-not (Test-Path -LiteralPath $msi)) { Write-PrepLine $Item 'fail' "($msi not found; copy the downloaded file there)"; return }
    New-Item -ItemType Directory -Force $dest | Out-Null
    # INSTALLDIR 是公开属性，命令行可指定；/qn 静默。源 MSI 不放在目标目录里，安装根目录内容干净。
    $p = Start-Process -FilePath 'msiexec.exe' -ArgumentList "/i `"$msi`" INSTALLDIR=`"$dest`" /qn /norestart" -PassThru
    $w = Wait-MsiInstall -Process $p -MainExe $destExe -DestDir $dest
    $why = switch ($w.Kind) {
        'exited'  { "msiexec exit $($w.ExitCode)" }
        'stop'    { 'stopped alredist.exe and msiexec after the main program appeared and the file count settled; msiserver stopped' }
        'timeout' { 'stopped at the 900 s limit (alredist.exe and msiexec killed, msiserver stopped)' }
    }
    if (-not (Test-Path -LiteralPath $destExe)) { Write-PrepLine $Item 'fail' "($why, but $destExe missing)"; return }
    if ($w.Kind -eq 'exited' -and $w.ExitCode -ne 0 -and $w.ExitCode -ne 3010) {
        Write-PrepLine $Item 'fail' "($why)"
        return
    }
    Write-PrepLine $Item 'ok' "($why; $destExe in place)"
}

# TrackMania 的已知安装路径。安装器内定目录，脚本不做全盘搜索；板上实测装在
# C:\Program Files (x86)\TmNationsForever\（开发板实测），另两个是 Inno Setup 的缺省位置。
function Get-TmnfKnownPaths {
    @(
        (Join-Path ${env:ProgramFiles(x86)} 'TmNationsForever\TmForever.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'TMM\TrackMania Nations Forever\TmForever.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'TrackMania Nations Forever\TmForever.exe')
    )
}

# TrackMania：Inno Setup 静默安装（/VERYSILENT /SUPPRESSMSGBOXES /NORESTART），装完在已知路径找主程序。
# 已找到主程序则 skip。安装目录是安装器内定的，脚本不做全盘搜索；找不到时失败并写明原因。
function Invoke-PrepTmnf {
    param([string]$AppsDir)
    $known = @(Get-TmnfKnownPaths)
    $found = $known | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if ($found) { Write-PrepLine 'tmnf' 'skip' "(already installed: $found)"; return }
    $setup = Get-PrepSourcePath $AppsDir 'tmnf'
    if (-not (Test-Path -LiteralPath $setup)) { Write-PrepLine 'tmnf' 'fail' "($setup not found; copy the downloaded file there)"; return }
    $p = Start-Process -FilePath $setup -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART' -Wait -PassThru
    $found = $known | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if ($found) { Write-PrepLine 'tmnf' 'ok' "(installer exit $($p.ExitCode), main exe: $found)"; return }
    Write-PrepLine 'tmnf' 'fail' "(installer exit $($p.ExitCode); TmForever.exe not in the known paths - locate the install dir on the board)"
}

# ILSpy 两个版本：解 zip 到 <AppsDir>\install\ilspy-<架构>。已解（目标有 ILSpy.exe）则 skip。
function Invoke-PrepIlspy {
    param([string]$AppsDir, [string]$Item)
    $zip = Get-PrepSourcePath $AppsDir $Item
    $dest = Join-Path $AppsDir "install\$Item"
    $destExe = Join-Path $dest 'ILSpy.exe'
    if (Test-Path -LiteralPath $destExe) { Write-PrepLine $Item 'skip' "($destExe already in place)"; return }
    if (-not (Test-Path -LiteralPath $zip)) { Write-PrepLine $Item 'fail' "($zip not found; copy the downloaded file there)"; return }
    New-Item -ItemType Directory -Force $dest | Out-Null
    Expand-Archive -LiteralPath $zip -DestinationPath $dest -Force
    if (-not (Test-Path -LiteralPath $destExe)) { Write-PrepLine $Item 'fail' "(expanded but $destExe missing)"; return }
    Write-PrepLine $Item 'ok' "(expanded to $dest)"
}

# .NET 10 桌面运行时（ARM64 版 ILSpy 的前置）：/install /quiet /norestart。
# 跳过条件：dotnet --list-runtimes 已列出 Microsoft.WindowsDesktop.App 10.x。
# 退出码 0 成功；3010 成功但要重启；1638 已装过。
function Invoke-PrepDotnet {
    param([string]$AppsDir)
    $dotnet = Join-Path $env:ProgramFiles 'dotnet\dotnet.exe'
    if (Test-Path -LiteralPath $dotnet) {
        $list = & $dotnet --list-runtimes 2>$null
        if (@($list | Where-Object { $_ -match 'Microsoft\.WindowsDesktop\.App 10\.' }).Count) {
            Write-PrepLine 'dotnet10-runtime' 'skip' "(dotnet --list-runtimes already lists Microsoft.WindowsDesktop.App 10.x)"
            return
        }
    }
    $exe = Get-PrepSourcePath $AppsDir 'dotnet10-runtime'
    if (-not (Test-Path -LiteralPath $exe)) { Write-PrepLine 'dotnet10-runtime' 'fail' "($exe not found; copy the downloaded file there)"; return }
    $p = Start-Process -FilePath $exe -ArgumentList '/install', '/quiet', '/norestart' -Wait -PassThru
    switch ($p.ExitCode) {
        0      { Write-PrepLine 'dotnet10-runtime' 'ok' '(installer exit 0)' }
        3010   { Write-PrepLine 'dotnet10-runtime' 'ok' '(installer exit 3010, reboot requested)' }
        1638   { Write-PrepLine 'dotnet10-runtime' 'ok' '(installer exit 1638, another version already installed)' }
        default { Write-PrepLine 'dotnet10-runtime' 'fail' "(installer exit $($p.ExitCode))" }
    }
}

function Invoke-BoardPrepare {
    param([string]$AppsDir, [string]$Name, [string[]]$SevenZipPath)
    $all = @('dxsdk-samples', 'dxsdk-redist', 'unigine-tropics', 'unigine-sanctuary', 'tmnf', 'ilspy-arm64', 'ilspy-x64', 'dotnet10-runtime')
    $items = if ($Name) { @($Name) } else { $all }
    foreach ($it in $items) {
        if ($all -notcontains $it) { throw "unknown prepare item '$it'; valid: $($all -join ', ')" }
        switch ($it) {
            'dxsdk-samples'     { Invoke-PrepDxsdkSamples $AppsDir $SevenZipPath }
            'dxsdk-redist'      { Invoke-PrepDxsdkRedist $AppsDir }
            'unigine-tropics'   { Invoke-PrepUnigine $AppsDir $it }
            'unigine-sanctuary' { Invoke-PrepUnigine $AppsDir $it }
            'tmnf'              { Invoke-PrepTmnf $AppsDir }
            'ilspy-arm64'       { Invoke-PrepIlspy $AppsDir $it }
            'ilspy-x64'         { Invoke-PrepIlspy $AppsDir $it }
            'dotnet10-runtime'  { Invoke-PrepDotnet $AppsDir }
        }
    }
}

# ---- run：会话 1 经一次性计划任务运行一个程序并收集证据 ----

# 计划任务动作 cmd.exe 的参数（写法与 tools/run-stage2-t4b.ps1 的 Get-Session1CmdArgs 相同）：
# /d 不执行用户的 AutoRun；/v:on + !ERRORLEVEL! 延迟展开，退出码一并写进输出文件。
# set 与 exe 在同一个 cmd 行里：先设放行变量再运行程序；$Trace 为真时再设两个逐调用日志开关
# （RK_UMD_VERBOSE=1 与 D3D10UMD_D3D9_TRACE=1）。日志开关缺省不设：逐调用日志把 x86 示例拖慢到
# 时限内无法运行完，时限按不开日志的读数定（见 testing.md）。
# $EnvSets 是 Get-RunEnvSetArgs 校验过的 `set "NAME=VALUE"` 片段（run -Env 的输入，可多个），
# 拼在同一个 cmd 行、同一个 set 串里。
# 变量之间不留空格：cmd 把 "&" 前的空格算进取值，`set RK_UMD_VERBOSE=1 & set ...` 取到的是 "1 "，
# 驱动按非 1 处理，日志里显示 trace=0 verbose=0（开发板实测）。
#
# -Env 的校验（纯函数）：每个 NAME=VALUE 变成一个 `set "<NAME>=<VALUE>"` 片段。拒绝的情况：
#   - 没有 '=' 或 '=' 前为空：不知道变量名；
#   - 名字不是 [A-Za-z0-9_]：cmd 的 set 语法或分隔符会把它截开；
#   - 值里有 cmd 的特殊字符 & | < > ^ % " ! 或换行/回车：它们会被 cmd 解释（命令分隔、管道、
#     重定向、转义、变量展开、/v:on 的延迟展开、引号截断），不会原样传给程序。
# 值里的空格、=、分号、逗号原样保留（`set "NAME=VALUE"` 的引号形式不改写它们）。
# 拒绝时 throw，run 在注册计划任务之前就退出，不运行示例；throw 的消息里带原始参数与判据。
function Get-RunEnvSetArgs {
    param([string[]]$Env)
    $sets = [Collections.Generic.List[string]]::new()
    foreach ($item in @($Env)) {
        $s = "$item"
        $eq = $s.IndexOf('=')
        if ($eq -lt 1) {
            throw "run -Env '$s': want NAME=VALUE with a non-empty variable name"
        }
        $name = $s.Substring(0, $eq)
        $value = $s.Substring($eq + 1)
        if ($name -notmatch '^[A-Za-z0-9_]+$') {
            throw "run -Env '$s': the variable name '$name' may only use letters, digits and _; refusing to run (cmd's set syntax would split it)"
        }
        if ($value -match '[&|<>\^%\"!\r\n]') {
            throw "run -Env '$s': the value contains a cmd metacharacter (& | < > ^ % `" ! or a line break); refusing to run: cmd would parse it instead of passing it to the program"
        }
        $sets.Add("set `"$name=$value`"")
    }
    $sets.ToArray()
}

# $SideCmd 是在程序之前启动的附带命令（winlist 采样的 start /b 片段，见 Get-WinListStartCmd），
# 放在最前面：它不继承后面 set 的驱动开关，start /b 立即返回，程序照常在同一个 cmd 里同步运行。
function Get-RunCmdArgs {
    param([string]$Exe, [string]$ExeArgs, [string]$OutFile, [string]$LeafName, [bool]$Trace = $false,
        [string[]]$EnvSets = @(), [string]$SideCmd = '')
    $pre = "set RK_UMD_ALLOW=$LeafName& "
    if ($Trace) { $pre = "set RK_UMD_VERBOSE=1& set D3D10UMD_D3D9_TRACE=1& " + $pre }
    if ($EnvSets.Count) { $pre = (($EnvSets -join '& ') + '& ') + $pre }
    if ($SideCmd) { $pre = "$SideCmd& " + $pre }
    $inner = "$pre`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo APP_EXIT_!ERRORLEVEL! >> `"$OutFile`""
    return "/d /v:on /c `"$inner`""
}

# -WinListAtSec 的解析与校验（纯函数）：逗号或空白分隔的整数秒，每个不小于 1；给了时限
# （$TimeoutSec 大于 0）时每个都要小于时限——到时限时脚本结束计划任务，之后的采样不一定还在。
# 去重后升序，至多 20 个。返回 Seconds（int 数组，空串时为空）与 Error（非空时 run 报错退出、
# 不运行程序）。从 ssh 以 pwsh -File 调用时 "5,10,15" 整个是一个字符串，因此参数是字符串、在这里拆。
function ConvertTo-WinListSeconds {
    param([string]$Spec, [int]$TimeoutSec = 0)
    $s = "$Spec".Trim()
    if (-not $s) { return [pscustomobject]@{ Seconds = [int[]]@(); Error = '' } }
    $vals = [Collections.Generic.List[int]]::new()
    foreach ($t in @($s -split '[,\s]+' | Where-Object { $_ -ne '' })) {
        if ($t -notmatch '^\d{1,6}$') {
            return [pscustomobject]@{ Seconds = [int[]]@(); Error = "-WinListAtSec '$Spec': '$t' is not a whole number of seconds; refusing to run" }
        }
        $v = [int]$t
        if ($v -lt 1) {
            return [pscustomobject]@{ Seconds = [int[]]@(); Error = "-WinListAtSec '$Spec': $v is below 1 s; refusing to run" }
        }
        if ($TimeoutSec -gt 0 -and $v -ge $TimeoutSec) {
            return [pscustomobject]@{ Seconds = [int[]]@(); Error = "-WinListAtSec '$Spec': $v s is not before the time limit ${TimeoutSec}s; refusing to run" }
        }
        if (-not $vals.Contains($v)) { $vals.Add($v) }
    }
    if ($vals.Count -gt 20) {
        return [pscustomobject]@{ Seconds = [int[]]@(); Error = "-WinListAtSec '$Spec': $($vals.Count) sample times, at most 20; refusing to run" }
    }
    $vals.Sort()
    [pscustomobject]@{ Seconds = [int[]]$vals.ToArray(); Error = '' }
}

# 程序自己弹出、会挡住整个运行窗口的对话框（纯函数）。run 在自动确认打开时按这张表起 dismiss 进程
# （Get-DismissStartCmd）。TrackMania 首启在进游戏之前弹自己的"网络检验"：顶层窗口类 '#32770'、
# 标题 'TmForever 网络检验'（开发板实测：21:26:54 的前台窗口 hwnd 0x40138 class '#32770'
# title 'TmForever \u7f51\u7edc\u68c0\u9a8c'，到 37 秒进程退出时一直是它，一次画面都没交）。
# 这个框按取消游戏直接退出，所以 Avoid 里列了取消/关闭一类；Class 精确比对，Title 是大小写不敏感的
# 正则（中英文两种界面都认），Button 是偏好正则，命不中就按 Select-DialogButton 取第一个不在 Avoid 里的。
function Get-D3d9AppDialogs {
    param([string]$Name)
    if ($Name -ieq 'trackmania') {
        return @([pscustomobject]@{
                Class = '#32770'
                Title = '网络检验|Network\s*check'
                Button = '重试|Retry|确定|OK|继续|Continue'
                Avoid = '取消|Cancel|关闭|Close|退出|Exit|Quit'
            })
    }
    @()
}

# 一个对话框里该点哪个按钮（纯函数）：先按 $Button 正则取第一个命中的，都命不中时取第一个不在
# $Avoid 里的；剩下的全是 Avoid 里的按钮时返回 -1（不点，宁可让运行到时限也不要按掉程序）。
# 空文本的按钮（分隔符一类）不参与。
function Select-DialogButton {
    param([string[]]$Texts, [string]$Button = '', [string]$Avoid = '')
    $t = @($Texts | Where-Object { "$_".Trim() -ne '' })
    if (-not $t.Count) { return -1 }
    if ($Button) {
        for ($i = 0; $i -lt $t.Count; $i++) { if ($t[$i] -imatch $Button) { return $i } }
    }
    for ($i = 0; $i -lt $t.Count; $i++) {
        if (-not $Avoid -or $t[$i] -inotmatch $Avoid) { return $i }
    }
    -1
}

# cmd 行里启动对话框确认进程的片段（纯函数）。与 Get-WinListStartCmd 同一写法：start /b 用同一个
# 控制台、不开新窗口、不抢前台，cmd 的 start 立即返回，被测程序随即启动。
function Get-DismissStartCmd {
    param([string]$Pwsh, [string]$Script, [string]$Proc, [string]$Class, [string]$Title,
        [string]$Button = '', [string]$Avoid = '', [string]$OutFile, [long]$T0Ticks, [int]$MaxSec = 300)
    "start `"`" /b `"$Pwsh`" -NoProfile -NonInteractive -File `"$Script`" dismiss -DismissProc `"$Proc`" -DismissClass `"$Class`" -DismissTitle `"$Title`" -DismissButton `"$Button`" -DismissAvoid `"$Avoid`" -DismissOut `"$OutFile`" -DismissT0 $T0Ticks -DismissMaxSec $MaxSec"
}

# cmd 行里启动截帧进程的片段（纯函数）：到 -SnapAtSec 秒用 capprobe 截一帧，写法同上。
function Get-SnapStartCmd {
    param([string]$Pwsh, [string]$Script, [int]$AtSec, [string]$Method, [string]$OutFile, [long]$T0Ticks)
    "start `"`" /b `"$Pwsh`" -NoProfile -NonInteractive -File `"$Script`" snap -SnapAtSec $AtSec -SnapMethod `"$Method`" -SnapOut `"$OutFile`" -SnapT0 $T0Ticks"
}

# 确认进程与截帧进程的输出里摘进 run 输出的行（纯函数）：两个进程各写自己的前缀，原文照搬。
function Select-DialogOutputLines {
    param([string[]]$Lines)
    @($Lines | Where-Object { $_ -match '^(dismiss|snap)[: ]' })
}

# cmd 行里启动 winlist 采样进程的片段（纯函数）。start /b 让采样进程用同一个控制台、不开新窗口，
# 不抢被测程序的前台；cmd 的 start 立即返回。秒数清单加引号传：逗号在 cmd 的引号外可能被当成
# 分隔符。$T0Ticks 是 run 的计时起点（UTC 刻度），采样进程按它对齐到点，与 run 输出的
# start 行同一个起点。
function Get-WinListStartCmd {
    param([string]$Pwsh, [string]$Script, [int[]]$Seconds, [string]$OutFile, [long]$T0Ticks)
    $spec = ($Seconds -join ',')
    "start `"`" /b `"$Pwsh`" -NoProfile -NonInteractive -File `"$Script`" winlist -WinListAtSec `"$spec`" -WinListOut `"$OutFile`" -WinListT0 $T0Ticks"
}

# 非 ASCII 与控制字符写成 \uXXXX（纯函数）。窗口标题与事件消息常含中文，经 ssh 传回会变成
# 问号（开发板实测事件行 "????? ,?? 0 ????: LiveKernelEvent"），转义后原文可还原。
function ConvertTo-AsciiText {
    param([string]$Text)
    $sb = [Text.StringBuilder]::new()
    foreach ($ch in "$Text".ToCharArray()) {
        $c = [int]$ch
        if ($c -ge 0x20 -and $c -le 0x7e) { [void]$sb.Append($ch) }
        else { [void]$sb.AppendFormat('\u{0:x4}', $c) }
    }
    $sb.ToString()
}

# 一次窗口快照的输出行（纯函数）。$Windows 是按 Z 序（最上层在前）的可见顶层窗口，每项有
# Hwnd、Pid、L、T、R、B、ExStyle、Iconic、Cloaked、Owner、Class、Title（Get-TopLevelWindowList
# 的输出或同形状的对象）；$Foreground 是前台窗口（同形状，没有前台窗口时为 $null）；$ProcNames
# 是进程号到进程名的表。第一行是采样头（实际秒数、要求的秒数、时刻、窗口数与前台窗口），其后每个
# 窗口一行。标志：fg（前台）、topmost（WS_EX_TOPMOST，0x8）、minimized、cloaked（DWM 不显示）、
# owner=<所有者句柄>。标题至多 120 个字符，非 ASCII 写成 \uXXXX。
function Format-WinListSample {
    param([object[]]$Windows, [object]$Foreground, [hashtable]$ProcNames, [int]$AskedSec, [double]$AtSec, [string]$Clock)
    $name = {
        param($procId)
        if ($ProcNames -and $ProcNames.ContainsKey([int]$procId)) { "$($ProcNames[[int]$procId])" } else { '?' }
    }
    $title = {
        param($w)
        $t = ConvertTo-AsciiText "$($w.Title)"
        if ($t.Length -gt 120) { $t = $t.Substring(0, 120) + '...' }
        $t
    }
    $wins = @($Windows | Where-Object { $null -ne $_ })
    $fgText = 'none'
    $fgHwnd = [long]0
    if ($null -ne $Foreground -and [long]$Foreground.Hwnd -ne 0) {
        $fgHwnd = [long]$Foreground.Hwnd
        $fgText = ("hwnd 0x{0:x} pid {1} {2} class '{3}' title '{4}'" -f $fgHwnd, $Foreground.Pid, (& $name $Foreground.Pid),
            (ConvertTo-AsciiText "$($Foreground.Class)"), (& $title $Foreground))
    }
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add(("winlist sample +{0:0.0}s (asked {1}s) at {2}: {3} visible top-level window(s); foreground {4}" -f
            $AtSec, $AskedSec, $Clock, $wins.Count, $fgText))
    $i = 0
    foreach ($w in $wins) {
        $i++
        $flags = [Collections.Generic.List[string]]::new()
        if ([long]$w.Hwnd -eq $fgHwnd -and $fgHwnd -ne 0) { $flags.Add('fg') }
        if (([long]$w.ExStyle -band 0x8) -ne 0) { $flags.Add('topmost') }
        if ($w.Iconic) { $flags.Add('minimized') }
        if ([long]$w.Cloaked -ne 0) { $flags.Add('cloaked') }
        if ([long]$w.Owner -ne 0) { $flags.Add(('owner=0x{0:x}' -f [long]$w.Owner)) }
        $lines.Add(("winlist   #{0} hwnd 0x{1:x} pid {2} {3} rect {4},{5},{6},{7} ({8}x{9}) [{10}] class '{11}' title '{12}'" -f
                $i, [long]$w.Hwnd, $w.Pid, (& $name $w.Pid), $w.L, $w.T, $w.R, $w.B, ($w.R - $w.L), ($w.B - $w.T),
                ($flags -join ' '), (ConvertTo-AsciiText "$($w.Class)"), (& $title $w)))
    }
    $lines.ToArray()
}

# winlist.txt 里摘进 run 输出的行（纯函数）：采样头、未隐藏（没有 cloaked 标志）且非零尺寸的
# 窗口行、结束行与错误行原样保留；隐藏或零尺寸的窗口行只计数，全文留在 winlist.txt。
# Windows 11 上有一批可见但被 DWM 隐藏的顶层窗口（系统界面的宿主窗口），全部打出来会淹没
# 真正在屏上的窗口。没有结束行（winlist done 或 winlist error）时补一行说明采样没有做完。
function Select-WinListOutputLines {
    param([string[]]$Lines)
    $out = [Collections.Generic.List[string]]::new()
    $omitted = 0
    $finished = $false
    foreach ($l in @($Lines | Where-Object { $_ -ne '' -and $null -ne $_ })) {
        if ($l -match '^winlist (done|error)') { $finished = $true }
        if ($l -match "^winlist   #\d+ hwnd \S+ pid \d+ \S+ rect \S+ \((-?\d+)x(-?\d+)\) \[([^\]]*)\] class '") {
            $zero = ([int]$Matches[1] -le 0) -or ([int]$Matches[2] -le 0)
            $cloaked = (" $($Matches[3]) ") -match ' cloaked '
            if ($zero -or $cloaked) { $omitted++; continue }
        }
        $out.Add($l)
    }
    if ($omitted) { $out.Add("winlist: $omitted cloaked or zero-size window line(s) not shown here; all lines are in winlist.txt") }
    if (-not $finished) { $out.Add("winlist: the sampler wrote no 'winlist done' line; the samples above are partial or missing") }
    $out.ToArray()
}

# 应用程序事件日志的一行（纯函数）："id=<Id> time=<HH:mm:ss> [wer ...] <消息前两行>"。
# 1001（Windows Error Reporting）另写 WER 的事件名与 P1～P4：事件数据的第 2 项是事件名，
# 第 5～8 项是 P1～P4（LiveKernelEvent 的 P1 是停止码，APPCRASH 的 P1 是程序名）。本地化的消息
# 经 ssh 只剩问号（开发板实测 "????? ,?? 0 ????: LiveKernelEvent"），事件数据是语言无关的取值。
# 消息与取值的非 ASCII 字符写成 \uXXXX，消息至多 300 个字符。Get-AppCrashEventLines 按行首
# "id=100x" 与行内的进程名认崩溃事件，APPCRASH 的 p1= 照样带出进程名。
function Format-AppEventLine {
    param([int]$Id, [datetime]$Time, [string]$Message, [object[]]$Properties = @())
    $head = (@("$Message" -split "`r?`n" | Where-Object { $_ -ne '' } | Select-Object -First 2) -join ' ')
    $head = ConvertTo-AsciiText $head
    if ($head.Length -gt 300) { $head = $head.Substring(0, 300) }
    $wer = ''
    $props = @($Properties)
    if ($Id -eq 1001 -and $props.Count -ge 9) {
        $v = @(foreach ($i in 2, 5, 6, 7, 8) { ConvertTo-AsciiText ("$($props[$i])".Trim()) })
        $wer = "wer event=$($v[0]) p1=$($v[1]) p2=$($v[2]) p3=$($v[3]) p4=$($v[4]); "
    }
    "id=$Id time=$($Time.ToString('HH:mm:ss')) $wer$head"
}

# 会话 1 的可见顶层窗口（不是纯函数，读本会话的桌面）：EnumWindows 按 Z 序（最上层在前）给出
# 顶层窗口，只留 IsWindowVisible 的；每项取窗口句柄、进程号、GetWindowRect 的矩形、扩展样式、
# 是否最小化、DWM 的隐藏状态（DWMWA_CLOAKED = 14）、所有者窗口、类名与标题。Foreground 是
# GetForegroundWindow 的那一个（不一定可见）。只能在交互会话里得到有意义的结果：ssh 所在的
# 会话 0 没有用户桌面上的窗口。Add-Type 是 PowerShell 自带功能。
function Get-TopLevelWindowList {
    param()
    if (-not ('RkWinList' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class RkWinList
{
    public class Item
    {
        public long Hwnd; public uint Pid; public int L; public int T; public int R; public int B;
        public long ExStyle; public bool Iconic; public int Cloaked; public long Owner;
        public string Class; public string Title;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    private delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);

    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetWindowTextW(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll")] private static extern int GetWindowLongW(IntPtr hwnd, int index);
    [DllImport("user32.dll")] private static extern IntPtr GetWindow(IntPtr hwnd, uint cmd);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("dwmapi.dll")] private static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out int value, int size);

    public static Item Describe(IntPtr h)
    {
        Item it = new Item();
        it.Hwnd = h.ToInt64();
        uint pid;
        GetWindowThreadProcessId(h, out pid);
        it.Pid = pid;
        RECT r;
        if (GetWindowRect(h, out r)) { it.L = r.Left; it.T = r.Top; it.R = r.Right; it.B = r.Bottom; }
        it.ExStyle = (uint)GetWindowLongW(h, -20);
        it.Iconic = IsIconic(h);
        int cloaked = 0;
        if (DwmGetWindowAttribute(h, 14, out cloaked, 4) != 0) cloaked = 0;
        it.Cloaked = cloaked;
        it.Owner = GetWindow(h, 4).ToInt64();
        StringBuilder sb = new StringBuilder(512);
        GetClassNameW(h, sb, sb.Capacity);
        it.Class = sb.ToString();
        sb.Clear();
        GetWindowTextW(h, sb, sb.Capacity);
        it.Title = sb.ToString();
        return it;
    }

    public static Item[] Snapshot()
    {
        List<Item> list = new List<Item>();
        EnumWindows(delegate (IntPtr h, IntPtr l) {
            if (IsWindowVisible(h)) list.Add(Describe(h));
            return true;
        }, IntPtr.Zero);
        return list.ToArray();
    }

    public static Item Foreground()
    {
        IntPtr h = GetForegroundWindow();
        return h == IntPtr.Zero ? null : Describe(h);
    }
}
'@
    }
    [pscustomobject]@{ Windows = @([RkWinList]::Snapshot()); Foreground = [RkWinList]::Foreground() }
}

# winlist 命令：run 以 start /b 在会话 1 启动它（Get-WinListStartCmd）。按 $T0Ticks（run 的计时起点，
# UTC 刻度）到点列出可见顶层窗口，每次采样后立即追加进 $OutFile（采样进程被结束时已写的不丢），
# 最后写 "winlist done"；出错写 "winlist error: <原因>"。到点之前先做一次快照，把 Add-Type 的
# 编译放在第一个采样点之前；到点时已经过了就立即采，采样头写实际秒数。
function Invoke-WinListSampler {
    param([string]$Spec, [string]$OutFile, [long]$T0Ticks)
    $append = { param([string[]]$L) [IO.File]::AppendAllLines($OutFile, [string[]]$L, [Text.UTF8Encoding]::new($false)) }
    try {
        $parsed = ConvertTo-WinListSeconds -Spec $Spec
        if ($parsed.Error) { throw $parsed.Error }
        $t0 = if ($T0Ticks -gt 0) { [datetime]::new($T0Ticks, [DateTimeKind]::Utc) } else { [datetime]::UtcNow }
        $null = Get-TopLevelWindowList
        & $append @(("winlist sampler pid {0} ready at +{1:0.0}s, samples at {2} s" -f $PID, ([datetime]::UtcNow - $t0).TotalSeconds, ($parsed.Seconds -join ',')))
        foreach ($s in $parsed.Seconds) {
            $wait = ($t0.AddSeconds($s) - [datetime]::UtcNow).TotalMilliseconds
            if ($wait -gt 0) { Start-Sleep -Milliseconds ([int][Math]::Ceiling($wait)) }
            $snap = Get-TopLevelWindowList
            $names = @{}
            foreach ($p in @(Get-Process -ErrorAction SilentlyContinue)) { $names[[int]$p.Id] = $p.ProcessName }
            $at = ([datetime]::UtcNow - $t0).TotalSeconds
            & $append (Format-WinListSample -Windows $snap.Windows -Foreground $snap.Foreground -ProcNames $names `
                    -AskedSec $s -AtSec $at -Clock (Get-Date -Format 'HH:mm:ss.fff'))
        }
        & $append @("winlist done: $($parsed.Seconds.Count) sample(s)")
    } catch {
        try { & $append @("winlist error: $(ConvertTo-AsciiText $_.Exception.Message)") } catch { }
    }
}

# 对话框的子窗口与点击（不是纯函数，只在会话 1 里有意义）：EnumChildWindows 列出子窗口的类名、文本与
# 控件号；Click 给那个按钮发 BM_CLICK（0x00F5），等价于用户按下它——按窗口与控件找，不按坐标点，
# 也不改焦点。Enable/Visible 读按钮此刻能不能按。
function Get-DialogControlList {
    param([long]$Hwnd)
    if (-not ('RkDlgCtl' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class RkDlgCtl
{
    public class Item { public long Hwnd; public int Id; public string Class; public string Text; public bool Visible; public bool Enabled; }

    private delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);

    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr parent, EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetWindowTextW(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr hwnd, StringBuilder text, int count);
    [DllImport("user32.dll")] private static extern int GetDlgCtrlID(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern IntPtr SendMessageW(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);

    public static Item[] Children(IntPtr parent)
    {
        List<Item> list = new List<Item>();
        EnumChildWindows(parent, delegate (IntPtr h, IntPtr l) {
            Item it = new Item();
            it.Hwnd = h.ToInt64();
            it.Id = GetDlgCtrlID(h);
            StringBuilder sb = new StringBuilder(256);
            GetClassNameW(h, sb, sb.Capacity);
            it.Class = sb.ToString();
            sb = new StringBuilder(1024);
            GetWindowTextW(h, sb, sb.Capacity);
            it.Text = sb.ToString();
            it.Visible = IsWindowVisible(h);
            it.Enabled = IsWindowEnabled(h);
            list.Add(it);
            return true;
        }, IntPtr.Zero);
        return list.ToArray();
    }

    public static void Click(IntPtr h) { SendMessageW(h, 0x00F5, IntPtr.Zero, IntPtr.Zero); }
}
'@
    }
    @([RkDlgCtl]::Children([IntPtr]$Hwnd) | ForEach-Object {
            [pscustomobject]@{ Hwnd = $_.Hwnd; Id = $_.Id; Class = $_.Class; Text = $_.Text; Visible = $_.Visible; Enabled = $_.Enabled }
        })
}

# 用 UI Automation 点对话框里的按钮（不是纯函数）：成功时返回点到的按钮名，取不到时返回空串，由调用处
# 退回 BM_CLICK。UIA 的托管程序集不一定随 PowerShell 装上（只有系统的 UIAutomationCore.dll 时加载失败），
# 这时按没有处理——不按坐标点，也不猜控件位置。按钮的挑选与 BM_CLICK 一路同一规则（Select-DialogButton）。
function Invoke-DialogButtonUia {
    param([long]$Hwnd, [string]$Button = '', [string]$Avoid = '')
    try { Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes -ErrorAction Stop } catch { return '' }
    try {
        $root = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$Hwnd)
        if ($null -eq $root) { return '' }
        $cond = [System.Windows.Automation.PropertyCondition]::new(
            [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
            [System.Windows.Automation.ControlType]::Button)
        $found = @($root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond))
        if (-not $found.Count) { return '' }
        $texts = @($found | ForEach-Object { "$($_.Current.Name)" })
        $idx = Select-DialogButton -Texts $texts -Button $Button -Avoid $Avoid
        if ($idx -lt 0) { return '' }
        $pat = $found[$idx].GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)
        $pat.Invoke()
        "$($texts[$idx])"
    } catch { return '' }
}

# dismiss 命令：run 以 start /b 在会话 1 启动它（Get-DismissStartCmd）。每 $EveryMs 看一次被测进程的顶层
# 窗口，类名等于 $Class、标题匹配 $Title 的那个出现时取它可见且启用的按钮，按 Select-DialogButton 选一个
# 点下去（先 UIA 的 InvokePattern，取不到退回 BM_CLICK）；同一个窗口的同一个按钮只点一次，点完还留着时
# 写一行说明、不重复点。每次动作一行 dismiss（窗口原文、按钮文本、所用方法，非 ASCII 写成 \uXXXX），
# 第一次见到一个对话框时另写一行它的按钮清单；结束写 "dismiss done: clicked=<n> dialogs=<n>"，
# 出错写 "dismiss error: <原因>"。被测进程退出后立即结束，最多看到 $MaxSec 秒。
function Invoke-DialogDismisser {
    param([string]$Proc, [string]$Class, [string]$Title, [string]$Button = '', [string]$Avoid = '',
        [string]$OutFile, [long]$T0Ticks, [int]$MaxSec = 300, [int]$EveryMs = 400)
    $append = { param([string[]]$L) [IO.File]::AppendAllLines($OutFile, [string[]]$L, [Text.UTF8Encoding]::new($false)) }
    try {
        if (-not $Proc -or -not $Class -or -not $Title) { throw 'dismiss needs -DismissProc, -DismissClass and -DismissTitle' }
        if (-not $OutFile) { throw 'dismiss needs -DismissOut; it is started by run' }
        $procName = [IO.Path]::GetFileNameWithoutExtension($Proc)
        $t0 = if ($T0Ticks -gt 0) { [datetime]::new($T0Ticks, [DateTimeKind]::Utc) } else { [datetime]::UtcNow }
        $null = Get-TopLevelWindowList
        & $append @(("dismiss watcher pid {0} ready at +{1:0.0}s, watching {2} class '{3}' title /{4}/" -f
                $PID, ([datetime]::UtcNow - $t0).TotalSeconds, $procName, (ConvertTo-AsciiText $Class), (ConvertTo-AsciiText $Title)))
        $clicked = 0
        $dialogs = 0
        $done = @{}
        $listed = @{}
        $goneAt = 0.0
        while ($true) {
            $el = ([datetime]::UtcNow - $t0).TotalSeconds
            if ($el -ge $MaxSec) { break }
            $pids = @{}
            foreach ($p in @(Get-Process -Name $procName -ErrorAction SilentlyContinue)) { $pids[[int]$p.Id] = $true }
            if (-not $pids.Count) {
                if ($goneAt -le 0) { $goneAt = $el }
                elseif ($el - $goneAt -ge 2) { break }
                Start-Sleep -Milliseconds $EveryMs
                continue
            }
            $snap = Get-TopLevelWindowList
            $hit = @($snap.Windows | Where-Object { $pids.ContainsKey([int]$_.Pid) -and $_.Class -ceq $Class -and $_.Title -imatch $Title })
            foreach ($w in $hit) {
                if (-not $listed.ContainsKey("$($w.Hwnd)")) {
                    $listed["$($w.Hwnd)"] = $true
                    $dialogs++
                    $ctor = @(Get-DialogControlList -Hwnd $w.Hwnd)
                    $desc = @($ctor | Select-Object -First 12 | ForEach-Object {
                            "class '$(ConvertTo-AsciiText $_.Class)' id $($_.Id) text '$(ConvertTo-AsciiText $_.Text)' visible=$($_.Visible) enabled=$($_.Enabled)"
                        }) -join '; '
                    & $append @(("dismiss: +{0:0.0}s dialog hwnd 0x{1:x} pid {2} class '{3}' title '{4}' controls {5}: {6}" -f
                            $el, $w.Hwnd, $w.Pid, (ConvertTo-AsciiText $w.Class), (ConvertTo-AsciiText $w.Title), $ctor.Count, $desc))
                }
                $ctor = @(Get-DialogControlList -Hwnd $w.Hwnd)
                $btns = @($ctor | Where-Object { $_.Class -ieq 'Button' -and $_.Visible -and $_.Enabled })
                $texts = @($btns | ForEach-Object { $_.Text })
                $idx = Select-DialogButton -Texts $texts -Button $Button -Avoid $Avoid
                if ($idx -lt 0) {
                    if (-not $done.ContainsKey("$($w.Hwnd)|none")) {
                        $done["$($w.Hwnd)|none"] = $true
                        & $append @(("dismiss: +{0:0.0}s dialog hwnd 0x{1:x} title '{2}' has no button to press (buttons: {3})" -f
                                $el, $w.Hwnd, (ConvertTo-AsciiText $w.Title), (@($texts | ForEach-Object { (ConvertTo-AsciiText $_) }) -join '|')))
                    }
                    continue
                }
                $text = $texts[$idx]
                $key = "$($w.Hwnd)|$text"
                if ($done.ContainsKey($key)) { continue }
                $done[$key] = $true
                $method = 'bm-click'
                $viaUia = Invoke-DialogButtonUia -Hwnd $w.Hwnd -Button $Button -Avoid $Avoid
                if ($viaUia) {
                    $method = 'uia-invoke'
                    $text = $viaUia
                } else {
                    [RkDlgCtl]::Click([IntPtr]$btns[$idx].Hwnd)
                }
                $clicked++
                & $append @(("dismiss: +{0:0.0}s dialog hwnd 0x{1:x} pid {2} class '{3}' title '{4}' -> '{5}' ({6})" -f
                        $el, $w.Hwnd, $w.Pid, (ConvertTo-AsciiText $w.Class), (ConvertTo-AsciiText $w.Title), (ConvertTo-AsciiText $text), $method))
            }
            Start-Sleep -Milliseconds $EveryMs
        }
        & $append @(("dismiss done: clicked={0} dialogs={1} after {2:0.0}s" -f $clicked, $dialogs, ([datetime]::UtcNow - $t0).TotalSeconds))
    } catch {
        try { & $append @(("dismiss error: " + (ConvertTo-AsciiText $_.Exception.Message))) } catch { }
    }
}

# snap 命令：run 以 start /b 在会话 1 启动它（Get-SnapStartCmd）。到 -SnapAtSec 秒用包根的 capprobe.exe
# 截一帧（-SnapMethod dda|gdi|wgc），把 capprobe 的 TEST 行与 PNG 路径写成一行 snap：画面本身留在
# 输出目录，下一轮按它判第一帧画出来的是什么。截不到时写明原因（capprobe 的 SKIP/FAIL 原文照搬）。
function Invoke-SnapWorker {
    param([int]$AtSec, [string]$Method, [string]$OutFile, [long]$T0Ticks, [string]$Probe = '')
    $append = { param([string[]]$L) [IO.File]::AppendAllLines($OutFile, [string[]]$L, [Text.UTF8Encoding]::new($false)) }
    try {
        if ($AtSec -le 0) { throw 'snap needs -SnapAtSec; it is started by run -SnapAtSec' }
        if (-not $OutFile) { throw 'snap needs -SnapOut; it is started by run' }
        if (-not $Probe) { $Probe = Join-Path (Split-Path -Parent $PSCommandPath) 'capprobe.exe' }
        $t0 = if ($T0Ticks -gt 0) { [datetime]::new($T0Ticks, [DateTimeKind]::Utc) } else { [datetime]::UtcNow }
        $wait = ($t0.AddSeconds($AtSec) - [datetime]::UtcNow).TotalMilliseconds
        if ($wait -gt 0) { Start-Sleep -Milliseconds ([int][Math]::Ceiling($wait)) }
        if (-not (Test-Path -LiteralPath $Probe)) {
            & $append @(("snap: at {0}s capprobe not found: {1}" -f $AtSec, (ConvertTo-AsciiText $Probe)))
            return
        }
        $prefix = Join-Path (Split-Path -Parent $OutFile) ("snap-$AtSec")
        $lines = @(& $Probe -method $Method -seconds 1 -expect none -dump $prefix 2>&1 | ForEach-Object { "$_" })
        $code = $LASTEXITCODE
        $test = @($lines | Where-Object { $_ -match '^TEST cap_\S+ ' }) | Select-Object -Last 1
        if (-not $test) { $test = @($lines | Where-Object { $_.Trim() }) | Select-Object -Last 1 }
        $png = @(Get-ChildItem -LiteralPath (Split-Path -Parent $OutFile) -Filter "snap-$AtSec-*.png" -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
        & $append @(("snap: at {0}s method={1} exit={2} {3} png={4}" -f $AtSec, $Method, $code, (ConvertTo-AsciiText "$test"), ($png -join ',')))
    } catch {
        try { & $append @(("snap error: " + (ConvertTo-AsciiText $_.Exception.Message))) } catch { }
    }
}

# 共享读内核日志（x8-run.ps1 同一做法）：允许别的进程同时在写。
# 返回文件的全部字节。按字节偏移截段：驱动在运行期间把文件轮转成 .log.1（64 MiB），
# 按行号截段会取到 0 行（见 Get-KernelLogSegment）。
function Read-KernelLogBytes {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return , ([byte[]]@()) }
    $fs = [System.IO.File]::Open($Path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    try {
        $ms = [System.IO.MemoryStream]::new()
        $fs.CopyTo($ms)
        , $ms.ToArray()
    } finally { $fs.Close() }
}

# 内核日志的行数，只用于 run 输出的 kmd_line 行。
function Get-KernelLogLineCount {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes -or -not $Bytes.Length) { return 0 }
    $t = [Text.Encoding]::UTF8.GetString($Bytes)
    @($t -split "`r?`n" | Where-Object { $_ -ne '' }).Count
}

function Get-BoardConsoleUser {
    try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}

# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
# 会话 1 里的适配器查询：经一次性计划任务运行本脚本的 adapter 命令（与运行示例同一个交互会话、
# 同一个用户令牌，Principal 与 run 的计划任务相同），stdout 重定向进 $OutFile。每 0.5 秒看一次
# 输出文件里有没有 adapter 行、任务是否结束，$WaitSec 秒内没出现就返回已读到的行（可能为空），
# 由调用处按 Get-SessionAdapterPick 解析并回退。重定向经 cmd（计划任务动作本身不收 stdout），
# 写法与 Get-RunCmdArgs 相同。
function Invoke-Session1AdapterQuery {
    param([string]$ScriptPath, [string]$ConsoleUser, [string]$OutFile, [int]$WaitSec = 30)
    $taskName = "rock5t-d9apps-adapter-$(Get-Date -Format 'HHmmss')"
    $registered = $false
    try {
        $inner = "pwsh -NoProfile -File `"$ScriptPath`" adapter > `"$OutFile`" 2>&1"
        $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument "/d /c `"$inner`""
        $principal = New-Session1Principal -UserId $ConsoleUser -Limited -Reason 'same token as the app run (Invoke-BoardRun): the adapter list must be the one the app sees'
        # ExecutionTimeLimit 比 $WaitSec 多 60 秒：查询通常几秒结束，超时由脚本先放弃。
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($WaitSec + 60))
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName
        $sw = [Diagnostics.Stopwatch]::StartNew()
        while ($sw.Elapsed.TotalSeconds -lt $WaitSec) {
            $hit = $false
            try {
                if (Test-Path -LiteralPath $OutFile) {
                    # cmd 还握着输出文件的写句柄时读取会触发共享冲突，下一轮再读。
                    $hit = @((Get-Content -LiteralPath $OutFile -ErrorAction Stop) -match '^adapter \d+ reason=').Count -gt 0
                }
            } catch { }
            if ($hit) { break }
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
            if ($st -ne 'Running' -and $st -ne 'Queued') { break }
            Start-Sleep -Milliseconds 500
        }
    } catch {
        "adapter query task error: $($_.Exception.Message)"
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { }
        }
    }
    if (Test-Path -LiteralPath $OutFile) { return @(Get-Content -LiteralPath $OutFile -ErrorAction SilentlyContinue) }
    return @()
}

# 按程序名解析 exe 路径与参数。trackmania 的安装目录由安装器内定，prepare 已在已知路径找到主程序，
# 这里按同样几个路径找。
function Resolve-AppExe {
    param([object]$App, [string]$AppsDir, [string]$Arch)
    if ($App.Name -like 'dxut-*') {
        $rel = $App.Exe -replace '\{arch\}', $Arch
        return (Join-Path $AppsDir $rel)
    }
    if ($App.Name -eq 'trackmania') {
        $known = @(Get-TmnfKnownPaths)
        $found = $known | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
        if (-not $found) { throw "TmForever.exe not found; run 'prepare tmnf' first" }
        return $found
    }
    return (Join-Path $AppsDir $App.Exe)
}

# DXUT 示例的命令行（参数含义与出处见 testing.md）：
# -windowed 窗口模式，-forcehal 指定 HAL 设备，-forcevsync:0 关垂直同步，
# -width/-height 窗口 640x480，-quitafterframe:900 渲染满 900 帧后自动退出，
# -noerrormsgboxes 不弹错误对话框，-adapter:<n> 指定适配器序号。
function Get-DxutAppArgs {
    param([int]$Adapter)
    return "-windowed -forcehal -forcevsync:0 -width:640 -height:480 -quitafterframe:900 -noerrormsgboxes -adapter:$Adapter"
}

# 程序的运行参数：DXUT 示例由 Get-DxutAppArgs 按适配器序号生成；其余程序用清单里的 Args
# （两个 Unigine 基准的启动脚本整行参数在这里生效）。
function Get-D3d9AppArgs {
    param([object]$App, [int]$Adapter)
    if ($App.Name -like 'dxut-*') { return (Get-DxutAppArgs $Adapter) }
    return [string]$App.Args
}

# 在板上查询 D3D9 的适配器标识（IDirect3D9::GetAdapterIdentifier），与 d3d9probe 取的是同一份数据：
# 每项有 Index、Driver（驱动 DLL 名）与 VendorId。查询要在运行程序的交互会话里做（adapter 命令）：
# ssh 所在的会话 0 里 D3D9 运行时返回 D3DERR_NOTAVAILABLE（0x8876086a），查不到任何适配器，返回
# 空数组。Add-Type 是 PowerShell 自带功能。
function Get-D3d9AdapterList {
    param()
    if (-not ('RkD9Adapters' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class RkD9Adapters
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct Identifier
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 512)] public string Driver;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 512)] public string Description;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        public long DriverVersion;
        public uint VendorId;
        public uint DeviceId;
        public uint SubSysId;
        public uint Revision;
        public Guid DeviceIdentifier;
        public uint WHQLLevel;
    }

    [ComImport, Guid("81BDCBCA-64D4-426d-AE8D-AD0147F4275C"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IDirect3D9
    {
        [PreserveSig] int RegisterSoftwareDevice(IntPtr p);
        [PreserveSig] int GetAdapterCount();
        [PreserveSig] int GetAdapterIdentifier(int adapter, int flags, out Identifier id);
    }

    [DllImport("d3d9.dll")]
    private static extern IntPtr Direct3DCreate9(int sdkVersion);

    public static string[] Query()
    {
        IntPtr p = Direct3DCreate9(32);
        if (p == IntPtr.Zero) return new string[0];
        object o = Marshal.GetTypedObjectForIUnknown(p, typeof(IDirect3D9));
        IDirect3D9 d9 = (IDirect3D9)o;
        int n = d9.GetAdapterCount();
        string[] lines = new string[n];
        for (int i = 0; i < n; i++)
        {
            Identifier id;
            int hr = d9.GetAdapterIdentifier(i, 0, out id);
            lines[i] = hr == 0 ? i + "|" + id.Driver + "|" + id.VendorId : i + "||0";
        }
        Marshal.ReleaseComObject(o);
        Marshal.Release(p);
        return lines;
    }
}
'@
    }
    $out = [Collections.Generic.List[object]]::new()
    foreach ($l in [RkD9Adapters]::Query()) {
        $f = $l -split '\|', 3
        $out.Add([pscustomobject]@{ Index = [int]$f[0]; Driver = $f[1]; VendorId = [uint32]$f[2] })
    }
    $out.ToArray()
}

function Invoke-BoardRun {
    param([string]$AppsDir, [string]$Name, [string]$Arch, [int]$Adapter, [int]$TimeoutSec, [bool]$Trace,
        [string]$OutDir, [string]$KernelLog, [string]$UmdLogDir, [string[]]$EnvSets = @(), [int]$DumpAtSec = 0,
        [string]$WinListAtSec = '', [bool]$AutoConfirm = $true, [int]$SnapAtSec = 0, [string]$SnapMethod = 'dda',
        [string]$SnapProbe = '')
    $apps = Get-D3d9AppCatalog
    $app = $apps | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1
    if ($null -eq $app) {
        throw "unknown program '$Name'; valid names: $($apps.Name -join ', ')"
    }
    $archUsed = $(if ($app.Name -like 'dxut-*') { $Arch } else { $app.Archs })
    $timeout = $(if ($TimeoutSec -gt 0) { $TimeoutSec } else { $app.TimeoutSec })
    # 窗口采样的秒数在任何准备之前校验：非法取值或不在时限之内时报错退出，不运行程序。
    $winList = ConvertTo-WinListSeconds -Spec $WinListAtSec -TimeoutSec $timeout
    if ($winList.Error) { throw $winList.Error }
    $leaf = $app.ExeLeaf
    $consoleUser = Get-BoardConsoleUser
    if (-not $consoleUser) {
        "APP $($app.Name) RESULT info no console user (Win32_ComputerSystem.UserName empty): the interactive session 1 needs a user logged on at the board console"
        return
    }
    $exe = Resolve-AppExe $app $AppsDir $Arch
    if (-not (Test-Path -LiteralPath $exe)) {
        "APP $($app.Name) RESULT info $exe not found; run the prepare items for this program first (see testing.md)"
        return
    }
    $stamp = Get-Date -Format 'HHmmss'
    $runDir = Join-Path $OutDir "$($app.Name)-$stamp"
    New-Item -ItemType Directory -Force $runDir | Out-Null

    # 适配器序号：缺省 -1 时先在会话 1 里查询，再按驱动名选（与 d3d9probe 的 pick_adapter 同一规则）。
    # ssh 在会话 0，那里的 D3D9 运行时返回 D3DERR_NOTAVAILABLE（0x8876086a），查询必失败，因此查询
    # 经一次性计划任务放进会话 1：先运行本脚本的 adapter 命令，读它写的行再选序号，查询的全文
    # 存进输出目录。查询没有产出 adapter 行时回退 0 号，原因写 session1-query-failed。
    $adapterUsed = $Adapter
    if ($app.Name -like 'dxut-*' -and $adapterUsed -lt 0) {
        $qLines = @(Invoke-Session1AdapterQuery -ScriptPath $PSCommandPath -ConsoleUser $consoleUser -OutFile (Join-Path $runDir 'adapter-s1.txt'))
        $pick = Get-SessionAdapterPick $qLines
        $adapterUsed = $pick.Index
        if ($pick.Line) {
            "adapter: session-1 query: $($pick.Line)"
            "adapter: -> $($pick.Index) (reason=$($pick.Reason))"
        } else {
            "adapter: session-1 query wrote no adapter line -> $($pick.Index) (reason=$($pick.Reason))"
            # 查询任务注册或运行出错时 adapter-s1.txt 未必存在，失败原因只在查询输出里：
            # 非 adapter 行（错误行）原样打进 run 输出，摘前 8 行、每行至多 220 字符。
            foreach ($l in @($pick.Other | Select-Object -First 8)) {
                if ("$l".Length -gt 220) { $l = "$l".Substring(0, 220) }
                "adapter: session-1 query output: $l"
            }
        }
    }
    # 非 DXUT 程序不接受 -adapter 参数；这一行沿用改动前的取值（缺省 1），不随 DXUT 的自动选择变成 -1。
    $adapterShown = if ($app.Name -like 'dxut-*') { $adapterUsed } elseif ($Adapter -ge 0) { $Adapter } else { 1 }
    $envShown = if ($EnvSets.Count) { ($EnvSets -join ' ') } else { 'none' }
    $winListShown = if ($winList.Seconds.Count) { ($winList.Seconds -join ',') + 's' } else { 'off' }
    "=== $($app.Name) ($archUsed) : kind=$($app.Kind) timeout=${timeout}s adapter=$adapterShown trace=$Trace env=$envShown dump_at=$(if ($DumpAtSec -gt 0) { "${DumpAtSec}s" } else { 'off' }) winlist=$winListShown dialog=$dialogShown snap=$snapShown"
    if ($app.Reserve) {
        "NOTE: this program is on the reservation list (see testing.md picture table); run only with the maintainer ready and judge from Linkr screenshots"
    }
    if ($app.Manual) {
        "NOTE: manual steps are required during the run window (profile setup etc., see testing.md)"
    }
    $exeArgs = Get-D3d9AppArgs $app $adapterUsed
    $outFile = Join-Path $runDir 'app-out.txt'
    $taskName = "rock5t-d9apps-$stamp"

    $kmdBeforeBytes = Read-KernelLogBytes $KernelLog
    $from = Get-KernelLogLineCount $kmdBeforeBytes
    $t0 = Get-Date
    $startTick = [Environment]::TickCount64
    "start $(Get-Date -Format HH:mm:ss.fff) kmd_line $from out_dir $runDir"
    "cmd: `"$exe`" $exeArgs"

    # CPU 看门狗只对 DXUT 示例判 stalled：进程的 CPU 时间连续 30 秒不前进判为断言弹窗或挂住并
    # 结束，不再等到时限（判定见 Get-StallDecision）。until-kill 程序不判 stalled，只等时限，
    # 挂住仍靠时限暴露。按名字找进程时排除同名的旧实例：优先取本次运行窗口里启动的。
    $procName = [IO.Path]::GetFileNameWithoutExtension($leaf)
    $watchPid = 0
    $lastCpu = -1.0
    $lastCpuChange = Get-Date
    $registered = $false
    $timedOut = $false
    $stalled = $false
    $stallDumpPath = ''
    $timedDumpDone = $false
    $runErr = ''
    $lastTaskResult = $null
    $watchProc = $null
    # 窗口采样：同一个 cmd 行里先以 start /b 启动 winlist 采样进程（Get-WinListStartCmd），计时起点是
    # 上面的 $t0，与 start 行一致。
    $winListFile = Join-Path $runDir 'winlist.txt'
    $sideCmd = ''
    if ($winList.Seconds.Count) {
        $sideCmd = Get-WinListStartCmd -Pwsh ([Environment]::ProcessPath) -Script $PSCommandPath -Seconds $winList.Seconds `
            -OutFile $winListFile -T0Ticks $t0.ToUniversalTime().Ticks
    }
    # 对话框自动确认与截帧也走同一个 cmd 行的 start /b（Get-DismissStartCmd、Get-SnapStartCmd）：
    # 确认进程与程序同一个控制台、同时起，程序弹出对话框时它已经在看窗口。表里没有对话框的程序不起这一路。
    $dialogFile = Join-Path $runDir 'dismiss.txt'
    $snapFile = Join-Path $runDir 'snap.txt'
    $dialogSpec = @(Get-D3d9AppDialogs $app.Name) | Select-Object -First 1
    $dialogShown = 'off'
    if ($AutoConfirm -and $null -ne $dialogSpec) {
        $dCmd = Get-DismissStartCmd -Pwsh ([Environment]::ProcessPath) -Script $PSCommandPath -Proc $leaf `
            -Class $dialogSpec.Class -Title $dialogSpec.Title -Button $dialogSpec.Button -Avoid $dialogSpec.Avoid `
            -OutFile $dialogFile -T0Ticks $t0.ToUniversalTime().Ticks -MaxSec ($timeout + 15)
        $sideCmd = if ($sideCmd) { "$sideCmd& $dCmd" } else { $dCmd }
        $dialogShown = "$($dialogSpec.Class) /$($dialogSpec.Title)/"
    }
    $snapShown = 'off'
    if ($SnapAtSec -gt 0) {
        $sCmd = Get-SnapStartCmd -Pwsh ([Environment]::ProcessPath) -Script $PSCommandPath -AtSec $SnapAtSec `
            -Method $SnapMethod -OutFile $snapFile -T0Ticks $t0.ToUniversalTime().Ticks
        $sideCmd = if ($sideCmd) { "$sideCmd& $sCmd" } else { $sCmd }
        $snapShown = "$($SnapAtSec)s $SnapMethod"
    }
    try {
        $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument (Get-RunCmdArgs $exe $exeArgs $outFile $leaf $Trace $EnvSets $sideCmd) -WorkingDirectory (Split-Path -Parent $exe)
        $principal = New-Session1Principal -UserId $consoleUser -Limited -Reason 'third-party app: runs unelevated the way the console user starts it; the child writes only under C:\rock5t\tmp, the kernel log is read by the session 0 parent'
        # ExecutionTimeLimit 比我们的时限多 60 秒：到时先由脚本结束；脚本结束时，计划任务自身的超时限制随后终止进程。
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($timeout + 60))
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) { Start-Sleep -Milliseconds 200; $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State }
        while ($sw.Elapsed.TotalSeconds -lt $timeout) {
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
            if ($st -ne 'Running') { break }
            if ($watchPid -eq 0) {
                # 尚未找到本进程：按名字找，优先取本次运行窗口里启动的（同名的旧实例不算）。
                $seen = @(Get-Process -Name $procName -ErrorAction SilentlyContinue)
                $fresh = @($seen | Where-Object { try { $_.StartTime -ge $t0.AddSeconds(-5) } catch { $false } })
                $picked = $null
                if ($fresh.Count) { $picked = $fresh[0] } elseif ($seen.Count) { $picked = $seen[0] }
                if ($picked) {
                    $watchPid = $picked.Id
                    $lastCpuChange = Get-Date
                    "proc watch: $procName pid $($picked.Id) seen after $([int]$sw.Elapsed.TotalSeconds) s"
                    # 现在就打开进程句柄：进程退出后才打开就取不到退出时刻。取不到时只少一行退出时刻。
                    $watchProc = $picked
                    try { $null = $watchProc.Handle } catch { $watchProc = $null }
                }
            } elseif ($app.Kind -eq 'dxut') {
                # stalled 只对 DXUT 示例判；until-kill 程序找到进程后只等时限。
                $p = Get-Process -Id $watchPid -ErrorAction SilentlyContinue
                if ($p) {
                    $d = Get-StallDecision -CpuNow $p.CPU -CpuLast $lastCpu -LastChange $lastCpuChange -Now (Get-Date)
                    if ($d -eq 'advance') { $lastCpu = $p.CPU; $lastCpuChange = Get-Date }
                    elseif ($d -eq 'stalled') {
                        $stalled = $true
                        "proc watch: STALLED pid $watchPid cpu=$($p.CPU) unchanged for 30 s (assertion dialog or hang); stopping"
                        break
                    }
                }
            }
            if (Get-TimedDumpDecision -DumpAtSec $DumpAtSec -WatchPid $watchPid -Done $timedDumpDone -ElapsedSec $sw.Elapsed.TotalSeconds) {
                # 定时转储只写一次；写失败写明原因，运行照旧到时限。
                $timedDumpDone = $true
                $tdFile = Join-Path $runDir "$procName-$watchPid-at${DumpAtSec}s.dmp"
                $tdProc = Get-Process -Id $watchPid -ErrorAction SilentlyContinue
                $td = if ($tdProc) { Write-StallDump -Process $tdProc -DumpPath $tdFile }
                else { [pscustomobject]@{ Written = $false; Path = ''; Error = "process $watchPid already exited" } }
                if ($td.Written) {
                    "timed dump: full user-mode dump written to $($td.Path) at $([int]$sw.Elapsed.TotalSeconds) s (process keeps running)"
                } else {
                    "timed dump: not written ($($td.Error)); continuing"
                }
            }
            if ($sw.Elapsed.TotalSeconds -ge $timeout) { break }
            Start-Sleep -Milliseconds 500
        }
        if ($stalled) {
            "CPU STALL -> writing the full user-mode dump, then stopping the task and the process"
            # 结束进程之前先写完整用户态转储（Write-StallDump），各线程停在哪里事后可查；
            # 写失败写明原因后照常结束进程，不因转储失败改变结束流程。
            $dumpFile = Join-Path $runDir "$procName-$watchPid.dmp"
            $dumpProc = Get-Process -Id $watchPid -ErrorAction SilentlyContinue
            $dump = if ($dumpProc) { Write-StallDump -Process $dumpProc -DumpPath $dumpFile }
            else { [pscustomobject]@{ Written = $false; Path = ''; Error = "process $watchPid already exited" } }
            if ($dump.Written) {
                $stallDumpPath = $dump.Path
                "stall dump: full user-mode dump written to $($dump.Path)"
            } else {
                "stall dump: not written ($($dump.Error)); continuing"
            }
        } elseif ($st -eq 'Running') {
            $timedOut = $true
            "TIME LIMIT ${timeout}s -> stopping the task"
        }
        if ($stalled -or $timedOut) {
            Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 3
            if (Get-Process -Name $procName -ErrorAction SilentlyContinue) {
                Stop-Process -Name $procName -Force -ErrorAction SilentlyContinue
                "still running after Stop-ScheduledTask -> Stop-Process -Force $procName"
            }
        }
        try { $lastTaskResult = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
    } catch {
        $runErr = $_.Exception.Message
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { }
        }
    }

    # 被测进程的启动与退出时刻（相对 $t0）。轮询一轮要几秒（开发板实测进程启动后 9 s 才被看到），
    # 按任务结束算的 elapsed 比进程实际退出晚；early-exit 的秒数改按句柄上的退出时刻计。
    $exitAtSec = -1.0
    if ($watchProc) {
        try {
            if ($watchProc.HasExited) {
                $exitAtSec = ($watchProc.ExitTime - $t0).TotalSeconds
                "proc watch: $procName pid $watchPid started at $($watchProc.StartTime.ToString('HH:mm:ss.fff')) (+$([math]::Round(($watchProc.StartTime - $t0).TotalSeconds, 1)) s), exited at $($watchProc.ExitTime.ToString('HH:mm:ss.fff')) (+$([math]::Round($exitAtSec, 1)) s)"
            } else {
                "proc watch: $procName pid $watchPid still running after the task ended"
            }
        } catch {
            "proc watch: exit time of pid $watchPid unavailable ($(ConvertTo-AsciiText $_.Exception.Message))"
        }
    }

    # 退出码从输出文件的 APP_EXIT_ 行取（计划任务不给进程号，cmd 的延迟展开把它写进文件）。
    # 程序输出按行流式读：几十万行的输出（两个 Unigine 基准每帧一行呈现失败）不整体载入内存，
    # 只保留行数、首尾若干行与呈现失败行的计数，读取用时打进输出（Read-AppOutput）。
    $appReadSw = [Diagnostics.Stopwatch]::StartNew()
    $appSummary = [pscustomobject]@{
        TotalLines = 0; Head = [string[]]@(); Tail = [string[]]@(); ExitCode = '-1'
        PresentFailCount = 0; PresentFailFirstLine = ''; PresentFailCode = ''
    }
    if (Test-Path -LiteralPath $outFile) {
        $appSummary = Read-AppOutput -Path $outFile -PresentFailPattern $app.PresentFailPattern -TailLines 4
    }
    $appReadSw.Stop()
    $exitCode = $appSummary.ExitCode
    $elapsed = [int]((Get-Date) - $t0).TotalSeconds

    # 引擎日志：程序目录与其 data 子目录下运行期间写过的 *.html、*.log 复制进输出目录（文件名前加
    # engine-）。程序被结束时标准输出的缓冲没有写出（输出文件里只剩驱动的 MESA 行，开发板实测），
    # 引擎自己写的日志文件是另一份来源；找不到时写一行说明。
    $exeDir = Split-Path -Parent $exe
    $engineLogs = @(foreach ($d in @($exeDir, (Join-Path $exeDir 'data'))) {
            Get-ChildItem -LiteralPath $d -File -ErrorAction SilentlyContinue |
                Where-Object { $_.Extension -in @('.html', '.log') -and $_.LastWriteTime -ge $t0.AddSeconds(-5) }
        })
    foreach ($f in $engineLogs) {
        Copy-Item -LiteralPath $f.FullName (Join-Path $runDir ("engine-" + $f.Name)) -Force
        "engine log: copied $($f.FullName) ($($f.Length) bytes)"
    }
    if (-not $engineLogs.Count) { "engine log: no *.html or *.log written under $exeDir or its data directory during the run" }

    # 窗口采样：程序可能早于最后一个采样点退出，采样进程仍按点采完。等到结束行出现，或到
    # 最后一个采样点之后 30 秒（pwsh 启动与 Add-Type 编译在开发板上要几秒）为止，再摘进输出。
    if ($winList.Seconds.Count) {
        $wlDeadline = $t0.AddSeconds($winList.Seconds[-1] + 30)
        $wlLines = @()
        while ($true) {
            try { $wlLines = @(Get-Content -LiteralPath $winListFile -ErrorAction Stop) } catch { $wlLines = @() }
            if (@($wlLines -match '^winlist (done|error)').Count -or (Get-Date) -ge $wlDeadline) { break }
            Start-Sleep -Milliseconds 500
        }
        if (-not $wlLines.Count) { "winlist: no output from the session-1 sampler ($winListFile missing or empty)" }
        foreach ($l in @(Select-WinListOutputLines $wlLines)) {
            if ($l.Length -gt 260) { $l = $l.Substring(0, 260) }
            $l
        }
    }

    # 对话框确认与截帧两个进程：等到它们写出结束行（确认进程在被测进程退出后两秒内结束，截帧进程在
    # 采样点之后几秒内结束），最多等 20 秒；把它们的行摘进输出（Select-DialogOutputLines）。点过几次
    # 对话框由 dismiss 的行数得出，写进结论行。
    $dialogLines = @()
    $dialogClicked = 0
    if ($dialogShown -ne 'off' -or $snapShown -ne 'off') {
        $dlDeadline = (Get-Date).AddSeconds(20)
        while ($true) {
            $dNow = @()
            foreach ($f in @($dialogFile, $snapFile)) {
                if (Test-Path -LiteralPath $f) { $dNow += @(Get-Content -LiteralPath $f -ErrorAction SilentlyContinue) }
            }
            $doneD = @($dNow -match '^dismiss (done|error):').Count
            $doneS = @($dNow -match '^(snap:|snap error:)').Count
            if ($doneD -ge $(if ($dialogShown -ne 'off') { 1 } else { 0 }) -and
                $doneS -ge $(if ($snapShown -ne 'off') { 1 } else { 0 })) { break }
            if ((Get-Date) -ge $dlDeadline) { break }
            Start-Sleep -Milliseconds 500
        }
        foreach ($f in @($dialogFile, $snapFile)) {
            if (Test-Path -LiteralPath $f) { $dialogLines += @(Get-Content -LiteralPath $f -ErrorAction SilentlyContinue) }
        }
        $dialogClicked = @($dialogLines -match '^dismiss: .* -> ').Count
        foreach ($l in @(Select-DialogOutputLines $dialogLines)) {
            if ($l.Length -gt 260) { $l = $l.Substring(0, 260) }
            $l
        }
        if ($dialogShown -ne 'off' -and -not @($dialogLines -match '^dismiss ').Count) {
            "dismiss: no output from the session-1 watcher ($dialogFile missing or empty)"
        }
        if ($snapShown -ne 'off' -and -not @($dialogLines -match '^snap ').Count) {
            "snap: no output from the session-1 worker ($snapFile missing or empty)"
        }
    }

    # 用户态驱动日志：按进程名与起始 tick 取本进程的段落，命中的文件复制进输出目录。
    $umdLines = @()
    $umdFiles = 0
    $umdSections = 0
    $cand = @(Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d10umd-*.log' -File -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-5) } |
        Sort-Object LastWriteTime -Descending)
    foreach ($c in $cand) {
        $all = @(Get-Content -LiteralPath $c.FullName -ErrorAction SilentlyContinue | ForEach-Object { "$_" })
        $sec = Get-UmdSectionLines $all $startTick $leaf
        if (-not $sec.Count) { continue }
        $umdFiles++
        $umdSections += $sec.Count
        $umdLines += $sec.Lines
        Copy-Item -LiteralPath $c.FullName (Join-Path $runDir ($c.Name)) -Force
    }

    # 应用程序事件日志：运行窗口里的 1000/1001，渲染成单行文本再交判定（Format-AppEventLine：
    # 1001 带 WER 的事件名与 P1～P4，非 ASCII 写成 \uXXXX）。
    $eventLines = @()
    try {
        $ev = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000, 1001; StartTime = $t0.AddSeconds(-5) } -ErrorAction SilentlyContinue)
        foreach ($e in $ev) {
            $eventLines += Format-AppEventLine -Id $e.Id -Time $e.TimeCreated -Message $e.Message `
                -Properties @($e.Properties | ForEach-Object { $_.Value })
        }
    } catch { }

    # 内核日志：运行期间新增的段落。按字节偏移取：运行期间文件可能轮转成 .log.1
    # （64 MiB），按行号取会得到 0 行（Get-KernelLogSegment）。
    Start-Sleep -Seconds 5
    $kmdAfterBytes = Read-KernelLogBytes $KernelLog
    $kmdOldBytes = Read-KernelLogBytes ($KernelLog + '.1')
    $kmdSeg = Get-KernelLogSegment -Before $kmdBeforeBytes -After $kmdAfterBytes -Old $kmdOldBytes
    $seg = $kmdSeg.Lines
    $seg | Set-Content (Join-Path $runDir 'kmd-segment.txt') -Encoding utf8
    if ($kmdSeg.Rotated) {
        "kmd: the kernel log rotated during the run; the segment joins the tail of rk3588gpu-kernel.log.1 and the new file"
        if ($kmdSeg.Lost) { "kmd: the pre-rotation part is not available (rk3588gpu-kernel.log.1 does not match the pre-run log); the segment starts at the rotation" }
    }

    # 证据摘录（全文已存 runDir）。程序输出只打印首尾各几行与呈现失败的计数，几十万行时
    # 不把全文打进控制台（Read-AppOutput 只保留首尾缓冲）。
    "app: $($appSummary.TotalLines) lines, present-fail lines $($appSummary.PresentFailCount), read in $([math]::Round($appReadSw.Elapsed.TotalSeconds, 1))s"
    foreach ($l in $appSummary.Head) { "  app: $l" }
    foreach ($l in $appSummary.Tail) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  app tail: $l"
    }
    if ($appSummary.PresentFailCount -gt 0) {
        $fl = $appSummary.PresentFailFirstLine
        if ($fl.Length -gt 220) { $fl = $fl.Substring(0, 220) }
        "  app present-fail first: $fl"
    }
    "umd: files with a section for this process: $umdFiles, sections: $umdSections"
    # 适配器打开行按 AdapterEntry 取前缀：只有认 D3D10/11 入口的程序（两个 Unigine 基准）连那两个
    # 前缀一起摘，其余程序仍只摘 D3D9 的行——摘录上限 12 行，不能为了别的程序多认前缀把
    # CreateDevice / DestroyDevice 行挤掉。
    $openKey = $(if ($app.AdapterEntry -eq 'any') { 'OpenAdapter(10_2|10)?: ' } else { 'OpenAdapter: ' })
    # 摘录的规则在 Select-UmdExcerptLines：认得这台设备的行在前，设备销毁那一刻写的
    # 两行（呈现计数最终值与退出追踪，后者行首带设备状态）与失败码记录行接在后面。
    $umdKey = @(Select-UmdExcerptLines -UmdLines $umdLines -OpenPattern $openKey)
    foreach ($l in $umdKey) {
        if ($l.Length -gt 400) { $l = $l.Substring(0, 400) + '...' }
        "  umd: $l"
    }
    if (-not $umdKey.Count) { '  umd: no OpenAdapter/panfrost/CreateDevice lines for this process' }
    foreach ($l in @($eventLines | Select-Object -First 5)) { "  event: $l" }
    if (-not $eventLines.Count) { '  event: none (no 1000/1001 in the Application log during the run window)' }
    $eLines = @($seg | Where-Object { $_ -match '\] E ' })
    $fLines = @(Select-KernelFaultLines $seg)
    "kmd: segment $($seg.Count) lines, E=$($eLines.Count), faults/tdr=$($fLines.Count)"
    foreach ($l in @($fLines | Select-Object -First 5)) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  kmd: $l"
    }
    if ($runErr) { "task error: $runErr" }
    if ($null -ne $lastTaskResult) { ('task last result 0x{0:X8}' -f [uint32]$lastTaskResult) }

    $presentCount = Get-D3d9PresentCount $umdLines
    # 判定里的秒数取进程自己的退出时刻（有句柄时），没有时退回脚本的计时。
    $lifeSec = if ($exitAtSec -ge 0) { [int][math]::Round($exitAtSec) } else { $elapsed }
    $v = Get-D3d9AppVerdict -Kind $app.Kind -UmdLines $umdLines -EventLines $eventLines -KernelLines $seg `
        -ProcessName $leaf -ExitCode $exitCode -TimedOut $timedOut -Stalled $stalled -StallDumpPath $stallDumpPath `
        -AdapterEntry $app.AdapterEntry -MinPresents $app.MinPresents `
        -PresentCount $presentCount -PresentFailPattern $app.PresentFailPattern `
        -PresentFailCount $appSummary.PresentFailCount -PresentFailCode $appSummary.PresentFailCode `
        -ElapsedSec $lifeSec
    "exit $exitCode timedout=$timedOut stalled=$stalled elapsed=${elapsed}s kind=$($app.Kind)"
    # 方括号里另记两项读数：对话框点过几次（0 说明程序没弹框或确认进程没认出它来），那一帧的判定
    # （snap 行里的 capprobe TEST 结果；没截时写 off）。
    $snapTest = @($dialogLines | Where-Object { $_ -match '^snap: ' } | Select-Object -Last 1)
    $snapTag = if ($snapShown -eq 'off') { 'off' } elseif ($snapTest.Count -and $snapTest[0] -match 'TEST (cap_\S+) (PASS|FAIL|SKIP)') { "$($Matches[1])=$($Matches[2])" } else { 'none' }
    "APP $($app.Name) RESULT $($v.Result) $($v.Reason) [dialogs $dialogClicked, snap $snapTag]"
    if ($dialogLines.Count) { [IO.File]::WriteAllLines((Join-Path $runDir 'dialogs.txt'), [string[]]@($dialogLines)) }
}

# ---- list ----

function Show-BoardList {
    $apps = Get-D3d9AppCatalog
    "D3D9 app catalog (run/prepare names; picture rules and criteria in docs/d3d9/testing/apps/testing.md)"
    "name                              arch     reserve  timeout  notes"
    foreach ($a in $apps) {
        $note = switch -Regex ($a.Name) {
            '^dxut-'        { 'DXUT sample, exits by itself after 900 frames' }
            'unigine-'      { 'Unigine benchmark, killed at the time limit; on the reservation list' }
            'trackmania'    { 'manual profile setup via Linkr; intro movie unverified; on the reservation list' }
            'ilspy-'        { 'WPF app, killed at the time limit' }
            default         { '' }
        }
        '{0,-33} {1,-8} {2,-8} {3,-8} {4}' -f $a.Name, $a.Archs, $(if ($a.Reserve) { 'yes' } else { 'no' }), "$($a.TimeoutSec)s", $note
    }
    "prepare-only items: dxsdk-samples, dxsdk-redist, dotnet10-runtime"
}

# ---- 主流程 ----

switch ($Command) {
    'list'    { Show-BoardList }
    'prepare' { Invoke-BoardPrepare -AppsDir $AppsDir -Name $Name -SevenZipPath $SevenZipPath }
    'adapter' {
        # 查询本会话的 D3D9 适配器并打一行。run 把它经一次性计划任务放进会话 1（见 Invoke-Session1AdapterQuery）；
        # ssh 所在的会话 0 里 D3D9 查询必失败，不要在会话 0 里用它的结果选适配器序号。
        $adapters = @(Get-D3d9AdapterList)
        $pick = Select-D3d9AdapterIndex $adapters
        $list = if ($adapters.Count) { ($adapters | ForEach-Object { "[$($_.Index)]=$($_.Driver)(0x{0:x})" -f $_.VendorId }) -join ', ' } else { 'none' }
        "adapter $($pick.Index) reason=$($pick.Reason) adapters=$list"
    }
    'run'     {
        if (-not $Name) { throw 'run needs a program name; see the list from: d9-apps.ps1 list' }
        # 预约拦截先于一切准备：画面表中"要预约"的程序不带 -Reserved 不运行，退出码非 0
        # （拒绝行见 Get-ReservationDecision；画面表与判读要求在 docs/d3d9/testing/apps/testing.md）。
        $gateApp = @(Get-D3d9AppCatalog | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1)
        if ($gateApp.Count) {
            $gate = Get-ReservationDecision -Name $gateApp[0].Name -Reserve $gateApp[0].Reserve -Reserved:$Reserved
            foreach ($l in $gate.Lines) { $l }
            if ($gate.Refused) { exit 1 }
        }
        . (Find-KernelFaultsLib)
        . (Find-KernelLogSegmentLib)
        # -Env 的校验放在这里：计划任务注册之前的任何准备都不做，非法值直接退出、不运行示例。
        $envSets = @(Get-RunEnvSetArgs $Env)
        Invoke-BoardRun -AppsDir $AppsDir -Name $Name -Arch $Arch -Adapter $Adapter -TimeoutSec $TimeoutSec -Trace:$Trace `
            -EnvSets $envSets -OutDir $OutDir -KernelLog $KernelLog -UmdLogDir $UmdLogDir -DumpAtSec $DumpAtSec `
            -WinListAtSec $WinListAtSec -AutoConfirm:(-not $NoAutoConfirm) -SnapAtSec $SnapAtSec -SnapMethod $SnapMethod `
            -SnapProbe $SnapProbe
    }
    'winlist' {
        # run 以 start /b 在会话 1 启动这个命令（Get-WinListStartCmd），不单独使用。
        if (-not $WinListOut) { throw 'winlist needs -WinListOut; it is started by run -WinListAtSec' }
        Invoke-WinListSampler -Spec $WinListAtSec -OutFile $WinListOut -T0Ticks $WinListT0
    }
    'dismiss' {
        # run 以 start /b 在会话 1 启动这个命令（Get-DismissStartCmd），不单独使用。
        if (-not $DismissOut) { throw 'dismiss needs -DismissOut; it is started by run for a program with dialogs' }
        Invoke-DialogDismisser -Proc $DismissProc -Class $DismissClass -Title $DismissTitle -Button $DismissButton `
            -Avoid $DismissAvoid -OutFile $DismissOut -T0Ticks $DismissT0 -MaxSec $(if ($DismissMaxSec -gt 0) { $DismissMaxSec } else { 300 })
    }
    'snap' {
        # run 以 start /b 在会话 1 启动这个命令（Get-SnapStartCmd），不单独使用。
        if (-not $SnapOut) { throw 'snap needs -SnapOut; it is started by run -SnapAtSec' }
        Invoke-SnapWorker -AtSec $SnapAtSec -Method $SnapMethod -OutFile $SnapOut -T0Ticks $SnapT0 -Probe $SnapProbe
    }
    default   { throw "unknown command '$Command'; use list, prepare, run, adapter, winlist, dismiss or snap" }
}
