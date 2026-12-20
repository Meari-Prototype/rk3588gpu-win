# tools/board/d12-apps.ps1：在开发板上运行 D3D12 样例与 Godot 并判定结果。
# 三个命令：
#   list     打印清单：名字、种类、架构、要不要预约、运行秒数、exe、缺的文件与画面说明。
#   prepare  把构建产物目录（<PkgDir>\<名字>\）拷到工作位置（<AppsDir>\<名字>\）并核对；
#            清单里写了 LocalChange 的项（两个光追样例）另核对 <PkgDir>\SOURCE.txt 记着这处改动
#            （Get-D3d12SampleSourceProblem），OK 行带 exe 的 SHA256，可与出包日志比对；
#            Godot 的两项共用一个目录 <AppsDir>\godot\：运行时从 <PkgDir>\godot\ 拷，
#            工程（project.godot、main.tscn、main.gd）从本脚本旁的 d12-godot\ 拷。
#   run      在会话 1 运行一个程序，按判据判定，末行 "APP <名字> RESULT pass|fail|info <原因>"。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-TEST-APPS
#
# 判据（docs/d3d12/testing/apps/README.md）：程序在会话 1 里以 RK_D3D12=1 启动，运行 Seconds 秒
# （缺省 20）后向主窗口发 WM_CLOSE，10 秒内退出且退出码 0 为"正常关闭"。判通过要同时满足：
#   正常关闭；没有本进程的崩溃事件；本进程的用户态日志有放行行 "d3d12 on: <来源>"（default、env、
#   file 都算）、没有拒绝行与设备移除的行；运行期间的内核日志没有新的超时恢复、页错误与 E 行；
#   关窗前一刻的截屏主色不是纯黑、不是桌面背景色。
# 进程在 Seconds 之前自己退出、关窗后不退出、CPU 时间连续 30 秒不前进，都判失败并写原因；
# 进程崩溃时第一条原因写出错模块、异常码与偏移（Format-AppCrashReason）。
#
# Godot 的两项（godot-fwd、godot-mobile）走另一条流程：它不要截屏与关窗，自己按场景脚本的结论
# 退出。会话 1 起进程时把标准输出与标准错误重定向进证据目录，Godot 另写 --log-file；会话 0 取回
# 这三份输出与用户态日志，交纯函数 Get-D3d12GodotVerdict 判定：
#   退出码 0；有 "RKD12-GODOT RESULT pass" 一行；设备横幅行是 D3D12、渲染器名与清单一致、
#   设备名是本 GPU（序号求得出时 Using Device #<n> 也要是那个序号）；用户态日志有放行行
#   "d3d12 on: <来源>"、没有拒绝行（Get-D3d12SwitchState）。
# 调用方按末行 "APP <名字> RESULT pass" 判通过：本脚本打印的其它行（gpu:、banner: 等）只是证据。
# 没有横幅行而 Godot 写出了缺的前提（"No support for"、"CheckFeatureSupport failed"）时记
# "info prerequisite missing: <那一行>"：驱动能力不够不算运行器的失败。
#
# 会话 1 一侧跑同一份脚本的 -Session1Job 模式（计划任务的一次性交互动作），任务文件是 json：
#   启动 exe（子进程继承 RK_D3D12=1，-Trace 时另设 RK_D3D12_VERBOSE=1，-Env 给的 RK_ 变量也在
#   起进程之前设进本会话的环境）、等 Seconds 秒（期间用 Get-StallDecision 看 CPU 时间）、截屏、
#   按进程号取主窗口发 WM_CLOSE、等 10 秒、取退出码，
#   每完成一步往输出文件追加一行 S1_ 开头的行（字段格式见 Read-Session1Result）。
#   等 Seconds 秒期间每秒取一次本进程主窗口的标题，各记一行 S1_TITLE（取不到窗口时不写）；
#   -Env 的每一项另记一行 S1_ENV。会话 0 一侧把 S1_TITLE 汇总成
#   "APP <名字> FRAMES samples=… fps_median=… …" 一行（Get-D3d12FrameStats），这一行只是读数，
#   不参与 APP <名字> RESULT 的判定。
# Godot 的两项用 -Session1Godot 模式：任务文件同样放在会话 1 里跑，但只设环境、起进程（标准输出
# 与标准错误重定向进证据目录）、等它自己退出或到 Timeout，写一行 S1_GODOT（见 Read-Session1Godot）。
# 任务文件带本 GPU 的 LUID 时，起进程之前先在会话 1 里按 Godot 的同一个 DXGI 调用列出适配器，
# 求出本 GPU 的序号加进 --gpu-index，并写一行 S1_GPU（见 Get-DxgiEnumLuids）；求不出时不加
# --gpu-index，由 Godot 按设备类型自己挑，判定只认横幅里的设备名。
# 会话 0 一侧收集用户态驱动日志（C:\rock5t\tmp\d3d12umd-<进程号>.log）、应用程序事件日志 1000/1001
# 与内核日志的运行期间段落（按字节偏移取，运行期间轮转时把 .log.1 的尾部与新文件拼起来），
# 交纯函数 Get-D3d12AppVerdict 判定。
#
# 程序清单与画面说明写在 Get-D3d12AppCatalog。产物目录的布局：每项一个子目录，目录名是清单里的
# 名字，内含 exe、运行时读的 .cso 与模型 .bin、按架构的 d3dcompiler_47.dll，以及 SOURCE.txt 与
# LICENSE；产物目录里不得有 d3d12.dll、d3d12core.dll、dxgi.dll，同目录的那份会按 DLL 搜索次序
# 顶替系统运行时，测的就不是"系统运行时 + 本驱动"。prepare 与 run 都核对这一条。
#
# 判定与清单是纯函数：tools/test/test-d12-apps.ps1 用 AST 取出后按板上的日志行格式离线回放。
# 只用 PowerShell 7 自带的功能。程序输出用英文：经 ssh 传回的中文会成为乱码。
<#
.SYNOPSIS
  在开发板上运行 D3D12 样例（DirectX-Graphics-Samples）与 Godot 并判定结果。
.DESCRIPTION
  命令（第一个位置参数）：
    list             打印全部名字、种类、架构、要不要预约、运行秒数、exe、缺的文件与画面说明。
    prepare [名字]   把 <PkgDir>\<名字>\ 拷到 <AppsDir>\<名字>\ 并核对 exe、运行时文件、
                     d3dcompiler_47.dll 与"没有顶替系统运行时的 DLL"；给名字时只处理一项。
                     两个光追样例另核对 <PkgDir>\SOURCE.txt 的 local changes 记着补初始化，
                     切片从驱动包取它们：-PkgDir <包根>\d12-samples。
                     Godot 的两项拷到同一个 <AppsDir>\godot\，工程文件一并放进去。
                     每项一行 "PREP <名字> ok|skip|fail <原因>"；有 fail 时退出码 1。
    run <名字>       在会话 1 运行一个程序并判定。缺省给子进程设 RK_D3D12=1；加 -Trace 时另设
                     RK_D3D12_VERBOSE=1；-Env <名字>=<值>（可重复）另设 RK_ 开头的变量（名字不以
                     RK_ 开头时拒绝并以退出码 64 结束）。清单里"要预约"的程序只在加 -Reserved 时
                     运行，不加时拒绝并以退出码 1 结束。末行 "APP <名字> RESULT pass|fail|info <原因>"。
                     样例在等 Seconds 秒期间每秒记窗口标题（S1_TITLE），判定之前先打印一行
                     "APP <名字> FRAMES …" 的帧时间读数，这一行不参与 RESULT 的判定。
                     Godot 的两项不等 Seconds 秒、不截屏、不发 WM_CLOSE：场景脚本自己在第 120 帧
                     判定后退出，-Seconds 是超时秒数。
  证据（会话 1 的输出、两张截屏、用户态日志、内核日志段落、任务文件；Godot 另有它的标准输出、
  标准错误与 --log-file）写在 -OutDir 下的 <名字>-<时刻>\。
.EXAMPLE
  pwsh -NoProfile -File tools\board\d12-apps.ps1 list
  pwsh -NoProfile -File tools\board\d12-apps.ps1 prepare
  pwsh -NoProfile -File tools\board\d12-apps.ps1 prepare hello-triangle
  pwsh -NoProfile -File tools\board\d12-apps.ps1 run hello-triangle
  pwsh -NoProfile -File tools\board\d12-apps.ps1 run hello-constbuffers -Reserved
  pwsh -NoProfile -File tools\board\d12-apps.ps1 run bundles -Reserved -Trace
  pwsh -NoProfile -File tools\board\d12-apps.ps1 run godot-fwd
  pwsh -NoProfile -File tools\board\d12-apps.ps1 run godot-mobile -ProbePath C:\rock5t\drivers\rk3588gpu\<DriverVersion>\d3d12probe.exe
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)][string]$Command = 'list',       # list | prepare | run
    [Parameter(Position = 1)][string]$Name = '',
    [string]$AppsDir = 'C:\rock5t\apps\d3d12',                # 工作位置：<AppsDir>\<名字>\<exe>
    [string]$PkgDir = 'C:\rock5t\apps\d3d12\pkg-arm64',       # 构建产物目录：<PkgDir>\<名字>\
    [string]$OutDir = 'C:\rock5t\tmp\d3d12apps',              # run 的证据输出目录
    [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
    [string]$UmdLogDir = 'C:\rock5t\tmp',                     # d3d12umd-<进程号>.log 的目录
    [string]$GrabScript = '',                                 # 缺省 <脚本目录>\screen-grab.ps1
    [int]$Seconds = 0,                                        # 覆盖清单里的运行秒数（Godot：超时秒数）
    [int]$CloseWaitSec = 10,                                  # 关窗后等退出的秒数
    [switch]$Trace,                                           # 设 RK_D3D12_VERBOSE=1 收详细日志
    [string[]]$Env = @(),                                     # 另设进会话 1 的环境变量；"名字=取值"，名字须以 RK_ 开头
    [switch]$Reserved,                                        # 放行清单里"要预约"的程序
    [string]$DriversRoot = 'C:\rock5t\drivers\rk3588gpu',     # 驱动包的根目录：<DriversRoot>\<DriverVersion>\d3d12probe.exe
    [string]$ProbePath = '',                                  # d3d12probe.exe；空时按 Get-D3d12ProbeCandidates 的次序找
    [int]$GpuIndex = -1,                                      # Godot 的 --gpu-index：>=0 时原样使用、不按 LUID 求；-1 时按 LUID 在会话 1 求
    [string]$ExpectDevice = 'RK3588 GPU',           # 横幅里的设备名，与 Godot 报的适配器 Description 比对
    [string]$Session1Job = '',                                # 内部：会话 1 的任务文件（json）
    [string]$Session1Out = '',                                # 内部：会话 1 的输出文件
    [switch]$Session1Godot                                     # 内部：会话 1 按 Godot 的任务文件运行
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

# ---- 程序清单（纯函数）：名字、种类、架构、exe、参数、秒数、画面、要不要预约、缺的文件 ----

# Kind 的取值：sample（DirectX-Graphics-Samples 的 D3D12 样例）、godot（本项目的 Godot 场景）。
# Arch 固定 arm64：开发板是 ARM64，产物取 pkg-arm64。
# Exe 相对 <AppsDir>：<名字>\<exe 名>；exe 名取自各 .vcxproj 的 ProjectName。
# Args 为空：这些样例没有启动参数可给（只认 -warp，用它就不是本 GPU 了）。
# Seconds 一律 20：运行 20 秒后截屏与关窗；加载模型的两项也在 20 秒时截屏与关窗。
# Needs 是样例运行时用 GetAssetFullPath 读的文件（着色器 .cso 与两个模型 .bin），构建把它们拷到
#   exe 旁；每项写成 "<类别> <文件名>"，prepare 与 run 按最后一段的文件名核对。
#   模型的来源：bundles 与 dynamic-indexing 读 occcity.bin，multithreading 读 SquidRoom.bin
#   （各样例的 occcity.h 与 SquidRoom.h）。模型文件没有时构建会跳过该项，prepare 记 skip。
# Reserve 按读到的画面定：持续运动的项为真（与 D3D11 样例的预约口径相同），静与近静的项为假。
# Picture 一句话说明画面：动还是不动、有没有大面积亮暗或颜色变化、有没有红色与其他颜色交替、
#   有没有整屏条纹。读自各样例的 OnUpdate、PopulateCommandList、清除色与着色器。
#   清除色除 multithreading（0,0,0）与 nbody-gravity（0,0,0.1）外都是 0.0/0.2/0.4。
# LocalChange 是构建副本对上游源码的改动，与 build-d12-samples.ps1 写进 SOURCE.txt 的 local changes
#   一行同一写法；不改源码的项为空串。prepare 按它核对产物目录的 SOURCE.txt：没记着这处改动的
#   构建是上游原样，两个光追样例的上游源码在建第一个视图时访问违例，跑它测不到驱动。
function Get-D3d12AppCatalog {
    $items = [Collections.Generic.List[object]]::new()
    # HelloWindow：只有 ClearRenderTargetView，没有着色器。
    $items.Add([pscustomobject]@{
        Name = 'hello-window'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'hello-window\D3D12HelloWindow.exe'; ExeLeaf = 'D3D12HelloWindow.exe'; Args = ''
        Seconds = 20; Reserve = $false; Needs = [string[]]@()
        Picture = 'static: the window is filled only by the 0.0/0.2/0.4 clear colour (0,51,102); nothing is drawn and nothing changes'
    })
    # HelloTriangle：三个顶点各红、绿、蓝，像素着色器直接交顶点色。
    $items.Add([pscustomobject]@{
        Name = 'hello-triangle'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'hello-triangle\D3D12HelloTriangle.exe'; ExeLeaf = 'D3D12HelloTriangle.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'static: a small triangle with red, green and blue corners (about a quarter of the window width) on the 0.0/0.2/0.4 clear colour; no animation'
    })
    # HelloTexture：程序里生成的 256x256 黑白棋盘，贴在一个三角形上。
    $items.Add([pscustomobject]@{
        Name = 'hello-texture'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'hello-texture\D3D12HelloTexture.exe'; ExeLeaf = 'D3D12HelloTexture.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'static: one triangle textured with a black and white checkerboard on the 0.0/0.2/0.4 clear colour; the checkerboard does not move or scroll and keeps the same phase'
    })
    # HelloConstBuffers：offset.x 每帧加 0.005，从 -1.25 走到 1.25，约 8 秒扫过一屏。
    $items.Add([pscustomobject]@{
        Name = 'hello-constbuffers'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'hello-constbuffers\D3D12HelloConstBuffers.exe'; ExeLeaf = 'D3D12HelloConstBuffers.exe'; Args = ''
        Seconds = 20; Reserve = $true
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'moving: one red, green and blue triangle slides horizontally across the 0.0/0.2/0.4 clear colour, a full sweep takes about 8 s; no large-area brightness change and no colour alternation'
    })
    # HelloBundles：与 HelloTriangle 同一个三角形，改由 bundle 记录。
    $items.Add([pscustomobject]@{
        Name = 'hello-bundles'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'hello-bundles\D3D12HelloBundles.exe'; ExeLeaf = 'D3D12HelloBundles.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'static: the same red, green and blue triangle as hello-triangle, drawn from a bundle; nothing changes'
    })
    # HelloFrameBuffering：同一个三角形，三个 frame resource 轮流画。
    $items.Add([pscustomobject]@{
        Name = 'hello-framebuffering'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'hello-framebuffering\D3D12HelloFrameBuffering.exe'; ExeLeaf = 'D3D12HelloFrameBuffering.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'static: the same red, green and blue triangle, drawn from three frame resources in turn; the picture does not change'
    })
    # Bundles：occcity 模型与固定相机；OnUpdate 只换 frame resource，没有相机运动。
    # 窗口标题每 500 帧写一次帧率，属于标题栏的文字变化，不是画面内容。
    $items.Add([pscustomobject]@{
        Name = 'bundles'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'bundles\D3D12Bundles.exe'; ExeLeaf = 'D3D12Bundles.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('asset occcity.bin', 'shader shader_mesh_simple_vert.cso',
            'shader shader_mesh_simple_pixel.cso', 'shader shader_mesh_alt_pixel.cso')
        Picture = 'static: the occcity model with a fixed camera on the 0.0/0.2/0.4 clear colour; only the window title changes (the frame rate is written every 500 frames)'
    })
    # DynamicIndexing：同一个 occcity 模型，纹理按实例号从描述符堆里选；相机固定。
    $items.Add([pscustomobject]@{
        Name = 'dynamic-indexing'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'dynamic-indexing\D3D12DynamicIndexing.exe'; ExeLeaf = 'D3D12DynamicIndexing.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('asset occcity.bin', 'shader shader_mesh_simple_vert.cso',
            'shader shader_mesh_dynamic_indexing_pixel.cso')
        Picture = 'static: the occcity model with a fixed camera, each instance takes its texture from the descriptor heap; no animation'
    })
    # ExecuteIndirect：1024 个三角形按各自的随机速度向右漂移，越过 2.5 后回到 -2.5；
    # 计算着色器只保留横向落在窗口中半部的，屏上同时可见数百个。
    $items.Add([pscustomobject]@{
        Name = 'execute-indirect'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'execute-indirect\D3D12ExecuteIndirect.exe'; ExeLeaf = 'D3D12ExecuteIndirect.exe'; Args = ''
        Seconds = 20; Reserve = $true
        Needs = [string[]]@('shader compute.cso', 'shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'moving: 1024 small triangles (2% to 7% of the window width), each in a random bright colour; start offsets x from -5 to -1.5 and y from -1 to 1, spread over the window height, at depths 1 to 3; each triangle drifts right at its own speed (0.01 to 0.02 per frame) and wraps from x = 2.5 back to -2.5; the compute shader keeps only those in the middle half of the window, so a few hundred are visible at a time on the 0.0/0.2/0.4 clear colour; each keeps its colour and moves slowly, so there is no large-area brightness change and no colour alternation'
    })
    # Multithreading：SquidRoom 室内场景，三盏灯每秒绕 Y 轴转过已过的时间，画面分成三条竖带，
    # 每条带由不同的线程记录命令；窗口标题写 CPU 时间。
    $items.Add([pscustomobject]@{
        Name = 'multithreading'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'multithreading\D3D12Multithreading.exe'; ExeLeaf = 'D3D12Multithreading.exe'; Args = ''
        Seconds = 20; Reserve = $true
        Needs = [string[]]@('asset SquidRoom.bin', 'shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'moving: the SquidRoom interior in three vertical slices lit by three overhead lights that swing slowly, on a black clear colour; no large-area brightness change, no colour alternation'
    })
    # nBodyGravity：计算着色器每帧积分 10000 个粒子，几何着色器把它画成点。
    $items.Add([pscustomobject]@{
        Name = 'nbody-gravity'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'nbody-gravity\D3D12nBodyGravity.exe'; ExeLeaf = 'D3D12nBodyGravity.exe'; Args = ''
        Seconds = 20; Reserve = $true
        Needs = [string[]]@('shader nBodyGravityCS.cso', 'shader ParticleDraw_VS.cso',
            'shader ParticleDraw_GS.cso', 'shader ParticleDraw_PS.cso')
        Picture = 'moving: 10000 particles orbit under gravity, drawn as points on the dark blue (0,0,26) clear colour; density changes slowly, no large-area brightness change'
    })
    # PredicationQueries：近处的四边形每帧横移 0.01，绕回点在 ±1.5，300 帧一轮；它无条件绘制。
    # 远处的白色四边形静止，由上一帧的遮挡查询决定画不画：二值查询只要有一个采样通过深度测试就
    # 返回非零，EQUAL_ZERO 谓词在结果非零时执行、结果为零时跳过，因此远处的四边形只要还有一部分
    # 可见就整块绘制，被近处四边形完全盖住时才整块不画。一轮 5 秒里它被完全盖住约 0.8 秒、可见约
    # 4.2 秒，整块变化 2 次（平均每秒 0.4 次，最坏 1 秒窗口内 2 次，少于每秒 3 次）。
    $items.Add([pscustomobject]@{
        Name = 'predication-queries'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'predication-queries\D3D12PredicationQueries.exe'; ExeLeaf = 'D3D12PredicationQueries.exe'; Args = ''
        Seconds = 20; Reserve = $true
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'moving: a near quad (half the window width and 62% of the height at 1280x720, red at its left edge fading to yellow at its right edge, 65% opaque) slides horizontally at 0.01 per frame over a white far quad (a quarter of the window width) on the 0.0/0.2/0.4 clear colour and wraps from x = 1.5 to -1.5 every 300 frames (about 5 s); the near quad is drawn unconditionally, and the far quad is drawn with D3D12_PREDICATION_OP_EQUAL_ZERO from the binary occlusion query of the previous frame, which is nonzero once at least one sample passes the depth test, so the far quad is drawn as a whole while any part of it is visible and skipped as a whole only while the near quad covers all of it: in each 5 s cycle it is fully covered for about 0.8 s and visible for about 4.2 s, that is 2 whole-quad changes per cycle (0.4 per second on average, at most 2 in any 1 s window), well under 3 changes per second, which does not constitute a flicker'
    })
    # SmallResources：用小尺寸的 placed resource 拼出顶点缓冲，只画一个三角形。
    $items.Add([pscustomobject]@{
        Name = 'small-resources'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'small-resources\D3D12SmallResources.exe'; ExeLeaf = 'D3D12SmallResources.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('shader shaders_VSMain.cso', 'shader shaders_PSMain.cso')
        Picture = 'static: one red, green and blue triangle on the 0.0/0.2/0.4 clear colour, drawn from small placed resources; nothing changes'
    })
    # Fullscreen：一根白竖条（20x720）在 1280x720 的场景里横移，每帧 0.0001，20 秒只走约 2% 屏宽；
    # Alt+Enter 才切全屏，脚本不发这个键。后处理 pass 是原样拷贝。
    $items.Add([pscustomobject]@{
        Name = 'fullscreen'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'fullscreen\D3D12Fullscreen.exe'; ExeLeaf = 'D3D12Fullscreen.exe'; Args = ''
        Seconds = 20; Reserve = $false
        Needs = [string[]]@('shader postShaders_VSMain.cso', 'shader postShaders_PSMain.cso',
            'shader sceneShaders_VSMain.cso', 'shader sceneShaders_PSMain.cso')
        Picture = 'nearly static: one white 20x720 bar over the 0.0/0.2/0.4 clear colour inside a letterboxed 1280x720 scene; it drifts 0.0001 units per frame (under 2% of the width in 20 s); no large-area change'
    })
    # D3D12RaytracingHelloWorld：屏幕空间的一条光线，-1..1 的视口内画三角形，视口外（四边各 10%）
    # 画 DispatchRaysIndex 的 lerp 渐变（横轴红、纵轴绿）；OnUpdate 只走计时器与帧率，画面不动。
    # 未命中着色器写 (0,0,0)，所以三角形周围是黑。光追输出整幅覆盖后台拷到后备缓冲，不读清除色。
    # 着色器库编进 exe（FxCompile 生成头），运行时没有 .cso，Needs 为空。
    $items.Add([pscustomobject]@{
        Name = 'dxr-hello-world'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'dxr-hello-world\D3D12RaytracingHelloWorld.exe'; ExeLeaf = 'D3D12RaytracingHelloWorld.exe'; Args = ''
        Seconds = 20; Reserve = $false; Needs = [string[]]@(); LocalChange = 'm_descriptorsAllocated(0)'
        Picture = 'static: one screen-space ray-traced triangle (70% of the window width and 70% of the height, apex up) shaded red, green and blue from its corner barycentrics, on black inside the viewport; the outer 10% border shows the smooth red-to-green DispatchRaysIndex gradient; nothing moves and there is no colour alternation'
    })
    # D3D12RaytracingSimpleLighting：白色立方体（albedo 1,1,1）受环境光 0.5 与一盏红光（0.5,0,0）照明，
    # 光线方向每 8 秒绕一圈（源码注释叫它第二个光源，场景常量缓冲里只有一个光源位置），相机每 24 秒
    # 绕一圈（.cpp 的 OnUpdate）。两者都慢，红色只落在立方体的面上；背景由未命中着色器给 0.0/0.2/0.4，
    # 不读清除色。着色器库同样编进 exe，Needs 为空。
    $items.Add([pscustomobject]@{
        Name = 'dxr-simple-lighting'; Kind = 'sample'; Arch = 'arm64'
        Exe = 'dxr-simple-lighting\D3D12RaytracingSimpleLighting.exe'; ExeLeaf = 'D3D12RaytracingSimpleLighting.exe'; Args = ''
        Seconds = 20; Reserve = $false; Needs = [string[]]@(); LocalChange = 'm_descriptorsAllocated(0)'
        Picture = 'nearly static: one white cube on the 0.0/0.2/0.4 background, shaded with a grey ambient term plus one red diffuse light whose direction orbits the cube once in 8 s while the camera orbits the cube once in 24 s; both are slow and continuous and the red only tints the cube faces, so there is no large-area brightness change and no colour alternation'
    })
    # Godot 静态场景（本项目的工程，见 tools\board\d12-godot\）：纯黑背景上三个无光照色块，
    # 红在 x=-1.5、绿在 0、白在 1.5，各是 1x1x1 的方块；正交相机 size=4 使视口 640x360 上
    # 每世界单位 90 像素，三个方块各占 90x90 像素。画面完全静止，场景脚本自己在第 120 帧
    # 按取样点比颜色并退出（见 main.gd），所以不用 -Reserved、不等 Seconds 秒、不截屏。
    # 两项只差 --rendering-method：forward_plus（横幅写 Forward+）与 mobile（横幅写 Forward Mobile）；
    # 其余参数与 --path、--log-file、--gpu-index 由 Get-D3d12GodotArgs 拼。
    # Seconds 是超时秒数：场景在第 120 帧退出（60 帧/秒下约 2 秒），--quit-after 300 兜底。
    foreach ($g in @(
            @{ Name = 'godot-fwd'; Method = 'forward_plus'; Renderer = 'Forward+' },
            @{ Name = 'godot-mobile'; Method = 'mobile'; Renderer = 'Forward Mobile' })) {
        $items.Add([pscustomobject]@{
            Name = $g.Name; Kind = 'godot'; Arch = 'arm64'
            Exe = 'godot\Godot_v4.7.2-stable_windows_arm64.exe'
            ExeLeaf = 'Godot_v4.7.2-stable_windows_arm64.exe'
            Args = ''; Method = $g.Method; Renderer = $g.Renderer
            Seconds = 60; Reserve = $false; Needs = [string[]]@()
            Picture = 'static: three 1x1x1 unshaded cubes (red at x=-1.5, green at 0, white at 1.5) of 90x90 pixels each on a pure black background, at 640x360; the scene has no animation and the script quits itself at frame 120'
        })
    }
    # 其余各项补空的 LocalChange：调用处一律按属性读，不逐项判断有没有这个属性。
    foreach ($it in $items) {
        if (-not $it.PSObject.Properties['LocalChange']) { $it | Add-Member -NotePropertyName LocalChange -NotePropertyValue '' }
    }
    $items.ToArray()
}

# 子进程的环境变量（纯函数）：D3D12 缺省打开，RK_D3D12 只有取值恰好是 0 时关闭；运行器仍给子进程设
# RK_D3D12=1，盖掉会话 1 环境里可能留着的 RK_D3D12=0。-Trace 时另设 RK_D3D12_VERBOSE=1（详细行会
# 拖慢程序）。只设环境变量：不建、不删开关文件，开关文件关闭时日志写拒绝行，判定照实判失败。
# 每项写成 "名字=取值"，由会话 1 的模式逐个设进自己的环境，子进程继承。
function Get-D3d12AppEnv {
    param([bool]$Trace = $false)
    $pairs = [Collections.Generic.List[string]]::new()
    $pairs.Add('RK_D3D12=1')
    if ($Trace) { $pairs.Add('RK_D3D12_VERBOSE=1') }
    $pairs.ToArray()
}

# 预约拦截（纯函数）：清单里"要预约"的程序（画面含持续运动，判读要维护者知情并以 Linkr 截图为准），
# run 不带 -Reserved 时拒绝运行，退出码 1。拒绝行写明程序名、画面规则文档的位置与放行开关。
function Get-ReservationDecision {
    param([string]$Name, [bool]$Reserve, [bool]$Reserved)
    if (-not $Reserve -or $Reserved) {
        return [pscustomobject]@{ Refused = $false; Lines = [string[]]@() }
    }
    [pscustomobject]@{
        Refused = $true
        Lines = [string[]]@(
            "run '$Name' refused: this program is on the reservation list (see the picture column of d12-apps.ps1 list)."
            "Run it only with the maintainer informed: d12-apps.ps1 run $Name -Reserved, and judge the picture from Linkr screenshots."
            "Display-safety rules: docs/testing/display-safety.md"
        )
    }
}

# 顶替系统运行时的 DLL（纯函数）：exe 所在目录里不能有这三份。DLL 搜索次序先取 exe 同目录，
# 同目录有一份 d3d12.dll 时装载的是它，测的就不是"系统运行时 + 本驱动"。比较不分大小写。
function Get-ShadowDllNames {
    param([string[]]$FileNames)
    @($FileNames | Where-Object { $_ -in @('d3d12.dll', 'd3d12core.dll', 'dxgi.dll') })
}

# 缺的文件（纯函数）：Needs 的每一项形如 "<类别> <文件名>"，取最后一段在 $Dir 下核对。
# 返回缺的文件名（空数组表示齐全）。
function Get-MissingNames {
    param([string[]]$Needs, [string]$Dir)
    $missing = [Collections.Generic.List[string]]::new()
    foreach ($n in @($Needs)) {
        if (-not "$n".Trim()) { continue }
        $parts = @("$n".Trim() -split '\s+')
        $leaf = $parts[$parts.Count - 1]
        if (-not (Test-Path -LiteralPath (Join-Path $Dir $leaf))) { $missing.Add($leaf) }
    }
    $missing.ToArray()
}

# 退出码的十六进制写法（纯函数）：进程退出码是 32 位值，PowerShell 里取到的负数按无符号写。
function Get-ExitCodeHex {
    param([int]$Code)
    $u = ([int64]$Code) -band 4294967295
    '0x{0:X8}' -f [uint32]$u
}

# ---- 会话 1 的输出解析（纯函数） ----

# 会话 1 的输出文件逐行写成 S1_ 开头的行，字段如下（都在一行内，会话 0 按正则取）：
#   S1_START <时:分:秒.毫秒>                     任务开始
#   S1_DISPLAY \\.\DISPLAYn                     截屏用的显示器（本会话内的主显示器）
#   S1_DESKTOP top=(r,g,b) share=0.xxxx file=<png>   启动前的桌面主色（用于"主色不是桌面背景色"）
#   S1_PID <进程号>                             程序的进程号（用户态日志的文件名由它决定）
#   S1_ENV <名字>=<值>                          -Env 设进会话 1 的环境变量（每项一行）
#   S1_TITLE at=<秒> text=<窗口标题>             等 Seconds 秒期间每秒一次的主窗口标题（取不到窗口时不写）
#   S1_EXITED_BEFORE_CLOSE at=<秒> exit=<hex>   程序在关窗之前自己退出
#   S1_STALLED at=<秒> cpu=<秒>                  CPU 时间连续 30 秒不前进，已结束程序
#   S1_PICTURE top=(r,g,b) share=0.xxxx near24=0.xxxx file=<png>   关窗前一刻的截屏
#   S1_NO_PICTURE <原因>                         截屏失败
#   S1_CLOSE hwnd=<十六进制> title=<窗口标题>     已向这个窗口发 WM_CLOSE
#   S1_NO_WINDOW pid=<进程号>                    取不到该进程的主窗口（MainWindowHandle 为 0 或关闭请求失败）
#   S1_EXITED_AFTER_CLOSE sec=<秒> exit=<hex>    关窗后在 10 秒内退出
#   S1_STILL_RUNNING_AFTER_CLOSE sec=<秒>        关窗后 10 秒仍在，已结束程序
#   S1_KILLED                                    结束了程序（stalled 或关窗后不退出）
#   S1_ERROR <原因>                              会话 1 一侧出错
#   S1_END                                       会话 1 一侧走完
#   S1_ELAPSED run=<秒> close=<秒> total=<秒>   各段的实测秒数（run 是实测运行秒数）
#   S1_EXIT_<n>                                  会话 1 脚本自己的退出码（不参与判定）
# 返回一个对象；没出现的字段取缺省值。Picture 为 $null 表示没有截屏；Ok 为假时 Note 写原因。
function Read-Session1Result {
    param([string[]]$Lines)
    $r = [pscustomobject]@{
        Started = ''; Display = ''; Pid = 0
        DesktopTop = $null; Picture = $null
        ClosedByUs = $false; WindowTitle = ''; NoWindow = $false
        ExitedBeforeClose = $false; RunSeconds = 0
        ExitedAfterClose = $false; ExitAfterCloseSec = -1
        StillRunning = $false; Stalled = $false; Killed = $false
        ExitCode = '0xffffffff'; Error = ''; Ended = $false
        Titles = [string[]]@(); EnvLines = [string[]]@()
    }
    $titles = [Collections.Generic.List[string]]::new()
    $envs = [Collections.Generic.List[string]]::new()
    foreach ($l in @($Lines)) {
        if ($l -match '^S1_START (\S+)') { $r.Started = $Matches[1] }
        elseif ($l -match '^S1_DISPLAY (\S+)') { $r.Display = $Matches[1] }
        elseif ($l -match '^S1_DESKTOP top=\((\d+),(\d+),(\d+)\) share=([\d.]+)') {
            $r.DesktopTop = [pscustomobject]@{ R = [int]$Matches[1]; G = [int]$Matches[2]; B = [int]$Matches[3]; Share = [double]$Matches[4] }
        }
        elseif ($l -match '^S1_PID (\d+)') { $r.Pid = [int]$Matches[1] }
        elseif ($l -match '^S1_TITLE at=') { $titles.Add($l) }
        elseif ($l -match '^S1_ENV ') { $envs.Add($l) }
        elseif ($l -match '^S1_EXITED_BEFORE_CLOSE at=(\d+) exit=(\S+)') {
            $r.ExitedBeforeClose = $true; $r.RunSeconds = [int]$Matches[1]; $r.ExitCode = $Matches[2]
        }
        elseif ($l -match '^S1_STALLED at=(\d+) cpu=([\d.]+)') {
            $r.Stalled = $true; $r.RunSeconds = [int]$Matches[1]
        }
        elseif ($l -match '^S1_PICTURE top=\((\d+),(\d+),(\d+)\) share=([\d.]+) near24=([\d.]+) file=(.+)$') {
            $r.Picture = [pscustomobject]@{
                Ok = $true; R = [int]$Matches[1]; G = [int]$Matches[2]; B = [int]$Matches[3]
                Share = [double]$Matches[4]; Near24 = [double]$Matches[5]; File = $Matches[6].Trim(); Note = ''
            }
        }
        elseif ($l -match '^S1_NO_PICTURE (.*)$') {
            $r.Picture = [pscustomobject]@{ Ok = $false; Note = $Matches[1].Trim() }
        }
        elseif ($l -match '^S1_CLOSE hwnd=(\S+) title=(.*)$') {
            $r.ClosedByUs = $true; $r.WindowTitle = $Matches[2].Trim()
        }
        elseif ($l -match '^S1_NO_WINDOW pid=(\d+)') { $r.NoWindow = $true }
        elseif ($l -match '^S1_EXITED_AFTER_CLOSE sec=(\d+) exit=(\S+)') {
            $r.ExitedAfterClose = $true; $r.ExitAfterCloseSec = [int]$Matches[1]; $r.ExitCode = $Matches[2]
        }
        elseif ($l -match '^S1_STILL_RUNNING_AFTER_CLOSE sec=(\d+)') { $r.StillRunning = $true }
        elseif ($l -match '^S1_ELAPSED run=(\d+) close=(\d+)') { $r.RunSeconds = [int]$Matches[1] }
        elseif ($l -match '^S1_KILLED') { $r.Killed = $true }
        elseif ($l -match '^S1_ERROR (.*)$') { $r.Error = $Matches[1].Trim() }
        elseif ($l -match '^S1_END') { $r.Ended = $true }
    }
    $r.Titles = [string[]]$titles.ToArray()
    $r.EnvLines = [string[]]$envs.ToArray()
    $r
}

# 样例的帧时间读数（纯函数）：输入会话 1 的 S1_TITLE 行与预热秒数，输出 FRAMES 一行（自报帧率与平均帧时间）。
# 行格式 "S1_TITLE at=<秒> text=<窗口标题>"；标题里按正则 'fps: (?<fps>[0-9]+(\.[0-9]+)?)' 取帧率
# （两个 DXR 样例每秒把 "<标题>: fps: <x.xx>     ~Million Primary Rays/s: …" 写进窗口标题）。
# at 小于预热秒数的行不计（建状态对象与首帧在那一段里）；标题里没有 fps: 的行也不计。
# 样本少于 10 个时写 "samples=<n> insufficient"，这一行不改变 APP <名字> RESULT 的判定。
# 帧时间是 1000 / 帧率（毫秒）；中位数取排序后的中间一项（偶数个时取中间两项的平均），保留两位小数。
function Get-D3d12FrameStats {
    param([string[]]$TitleLines, [int]$WarmupSec = 5, [string]$Name = '')
    $samples = [Collections.Generic.List[double]]::new()
    foreach ($l in @($TitleLines)) {
        if ($null -eq $l) { continue }
        $m = [regex]::Match("$l", '^S1_TITLE at=(?<at>[0-9]+(?:\.[0-9]+)?) text=(?<text>.*)$')
        if (-not $m.Success) { continue }
        $at = [double]::Parse($m.Groups['at'].Value, [Globalization.CultureInfo]::InvariantCulture)
        if ($at -lt $WarmupSec) { continue }
        $f = [regex]::Match($m.Groups['text'].Value, 'fps: (?<fps>[0-9]+(\.[0-9]+)?)')
        if (-not $f.Success) { continue }
        $samples.Add([double]::Parse($f.Groups['fps'].Value, [Globalization.CultureInfo]::InvariantCulture))
    }
    $n = $samples.Count
    if ($n -lt 10) { return "APP $Name FRAMES samples=$n insufficient" }
    $sorted = @($samples | Sort-Object)
    $mid = [int][Math]::Floor($n / 2)
    $median = if ($n % 2 -eq 1) { $sorted[$mid] } else { ($sorted[$mid - 1] + $sorted[$mid]) / 2 }
    $fpsMin = $sorted[0]
    $fpsMax = $sorted[$n - 1]
    $inv = [Globalization.CultureInfo]::InvariantCulture
    $frameMs = if ($median -gt 0) { (1000 / $median).ToString('0.00', $inv) } else { 'inf' }
    "APP $Name FRAMES samples=$n fps_median=$($median.ToString('0.00', $inv)) fps_min=$($fpsMin.ToString('0.00', $inv)) fps_max=$($fpsMax.ToString('0.00', $inv)) frame_ms_median=$frameMs warmup_s=$WarmupSec"
}

# ---- 判定用的纯函数：用户态日志、事件日志、内核日志 ----

# 用户态日志里与判定有关的行（纯函数）。日志行是 "<时:分:秒.毫秒> t<线程号> <级别> <正文>"，
# 级别 K、V、E。取：
#   - OpenAdapter12 的放行与拒绝行（"OpenAdapter12: ACCEPT process ... (d3d12 on: default)"、
#     "... REFUSE process ... (d3d12 off: <来源>)" 与 "(deny: <来源>)"，d3d12_policy.cpp 写出，
#     判法见 Get-D3d12SwitchState）；
#   - 设备移除的两行（"device <p> removed: first seen at <地点>, HRESULT 0x.. (..)" 与
#     "pfnDestroyDevice: device <p> was removed (first at <地点>, HRESULT 0x..)"，d3d12_device.c）；
#   - 建设备的行（pfnCreateDevice 开头的行）与 E 级的错误行。
# 只留这些行：详细开关打开后日志可达 64 MiB，判定不需要其余行。
function Test-D3d12UmdLine {
    param([string]$Line)
    if ($null -eq $Line) { return $false }
    if ($Line -match 'OpenAdapter12: ') { return $true }
    if ($Line -match 'pfnCreateDevice') { return $true }
    if ($Line -match 'removed: first seen at') { return $true }
    if ($Line -match 'was removed \(first at') { return $true }
    if ($Line -match '\sE\s') { return $true }
    $false
}

# 内核日志段落里的 E 级行（纯函数），去掉已经按超时恢复与页错误列过的行。段落行的格式是
# "[<秒>] <级别> <消息>"，摘录里去掉时间戳的 "<级别> <消息>" 同样认。是不是事件行按 Get-KernelEventKind 判
# （tools\lib\kernel-faults.ps1），与 Select-KernelFaultLines 同一口径。
function Select-KernelErrorLines {
    param([string[]]$KernelLines)
    @($KernelLines | Where-Object { $_ -match '^(?:\[\s*[0-9.]+\]\s+)?E\s+' -and -not (Get-KernelEventKind $_) })
}

# 超时恢复与页错误的事件行由 Select-KernelFaultLines 取（tools\lib\kernel-faults.ps1，与 capture-check.ps1、
# d9-apps.ps1、d11-apps.ps1、d12-apps.ps1、x8-run.ps1 共用；前缀清单、不算的说明行与按累计计数补记的规则见该文件头）。

# 应用程序事件的单行渲染（纯函数）。1000（Application Error）按事件属性写，不用消息文本：
# 消息按系统语言本地化，经 ssh 传回的中文成为乱码，而且消息前两行没有出错模块与偏移。
# 属性顺序是 Application Error 事件的模板：0 程序名、1 程序版本、2 程序时间戳、3 模块名、
# 4 模块版本、5 模块时间戳、6 异常码、7 出错偏移、8 进程号、9 进程创建时间、10 程序路径、
# 11 模块路径 [推断：按 Windows 的 Application Error 事件模板]。属性不足 8 个时与 1001 一样
# 取消息的前两行。
function Format-AppCrashEvent {
    param([int]$Id, [string]$Time, [string]$Message, [string[]]$Properties)
    if ($Id -eq 1000 -and $Properties.Count -ge 8) {
        $line = "id=1000 time=$Time Faulting application name: $($Properties[0]), faulting module: $($Properties[3]) $($Properties[4]), exception code: $($Properties[6]), fault offset: $($Properties[7])"
        if ($Properties.Count -ge 12) { $line += ", module path: $($Properties[11])" }
        return $line
    }
    $msg = (@("$Message" -split "`r?`n") | Where-Object { $_ -ne '' } | Select-Object -First 2) -join ' '
    if ($msg.Length -gt 300) { $msg = $msg.Substring(0, 300) }
    "id=$Id time=$Time $msg"
}

# 从应用程序事件日志的行里取本进程的崩溃事件（纯函数）。行内含进程名（exe 文件名）才认，
# 别的进程的崩溃不拦。
function Get-AppCrashEventLines {
    param([string[]]$EventLines, [string]$ProcessName)
    @($EventLines | Where-Object { $_ -match '^id=100[01]\b' -and $_ -match [regex]::Escape($ProcessName) })
}

# 崩溃事件写进原因的一句（纯函数），输入是 Get-AppCrashEventLines 取出的行。有 1000（Application Error）
# 时取它：按属性渲染的行（Format-AppCrashEvent）有出错模块与版本、异常码与偏移，偏移可按该模块的
# PDB 对到函数与源码行；只有 1001（WER 报告）或 1000 是按消息文本渲染时，取那一行的前 300 个字符。
# 没有崩溃事件时返回空串。
function Format-AppCrashReason {
    param([string[]]$CrashLines)
    $lines = @($CrashLines | Where-Object { $_ })
    if (-not $lines.Count) { return '' }
    $pick = @($lines | Where-Object { $_ -match '^id=1000\b' } | Select-Object -First 1)
    if (-not $pick.Count) { $pick = @($lines[0]) }
    $l = $pick[0]
    if ($l -match '^id=1000 time=(?<t>\S+) .*faulting module: (?<m>[^,]+), exception code: (?<c>[^,]+), fault offset: (?<o>[^,]+)') {
        return "crashed in $($Matches.m), exception code $($Matches.c), fault offset $($Matches.o) (Application Error event 1000 at $($Matches.t))"
    }
    'crash event in the Application log: ' + $l.Substring(0, [Math]::Min(300, $l.Length))
}

# D3D12 是否对本进程打开（纯函数），按用户态日志里 OpenAdapter12 的放行与拒绝行判
# （d3d12_policy.cpp 写出，行格式见 docs/d3d12/loading/policy/reference.md）：
#   放行行 "OpenAdapter12: ACCEPT process <进程> (d3d12 on: <来源>)"：D3D12 缺省打开，来源写 default；
#     旧驱动要打开开关才放行，来源写 env 或 file。来源是什么都算打开。
#   拒绝行 "OpenAdapter12: REFUSE process <进程> (<原因>)"：原因写 "d3d12 off: <来源>"（D3D12 关闭开关）、
#     "deny: <来源>"（总开关、驱动内名单表与拒绝名单）或读不出进程名；旧驱动的关闭写 "(d3d12 off)"。
# 返回 State（on | refused | none）与命中的那一行 Line。有拒绝行时判 refused、不看放行行：同一进程
# 只要有一次 OpenAdapter12 被拒，那一次就没有用本驱动。
function Get-D3d12SwitchState {
    param([string[]]$UmdLines)
    $umd = @($UmdLines | Where-Object { $_ })
    $refuse = @($umd | Where-Object { $_ -match 'OpenAdapter12: REFUSE\b' -or $_ -match '\(d3d12 off\b' -or $_ -match '\(deny: ' } |
            Select-Object -First 1)
    if ($refuse.Count) { return [pscustomobject]@{ State = 'refused'; Line = $refuse[0] } }
    $accept = @($umd | Where-Object { $_ -match '\(d3d12 on: [^)\s]' } | Select-Object -First 1)
    if ($accept.Count) { return [pscustomobject]@{ State = 'on'; Line = $accept[0] } }
    [pscustomobject]@{ State = 'none'; Line = '' }
}

# 产物目录的 SOURCE.txt 记没记着本项的源码改动（纯函数）。$Change 是清单的 LocalChange，为空时不核对。
# SOURCE.txt 由 build-d12-samples.ps1 写，改过源码时 local changes 一行是
#   "local changes   <改动> added to the constructor of <名字>, <名字> in the build copy"，
# 没改时是 "local changes   none"。这一行的改动等于 $Change、名字表里有 $Name 才算这一项补过；
# SOURCE.txt 不在（$SourceLines 为 $null）、没有这一行或这一行不符时返回英文原因，相符时返回空串。
function Get-D3d12SampleSourceProblem {
    param([string[]]$SourceLines, [string]$Name, [string]$Change)
    if (-not $Change) { return '' }
    $fix = 'rebuild it with tools\d12apps\build-d12-samples.ps1 -Arch arm64 and take it from the driver package (-PkgDir <package>\d12-samples)'
    if ($null -eq $SourceLines) {
        return "SOURCE.txt is not in the package, so nothing shows that $Name was built with '$Change'; $fix"
    }
    $line = @($SourceLines | Where-Object { $_ -match '^local changes\s' } | Select-Object -First 1)
    if (-not $line.Count) {
        return "SOURCE.txt has no 'local changes' line, so nothing shows that $Name was built with '$Change'; $fix"
    }
    $text = ($line[0] -replace '^local changes\s+', '').Trim()
    if ($text -match '^(?<c>.+?) added to the constructor of (?<n>.+?) in the build copy$' -and $Matches.c -eq $Change -and
        @($Matches.n -split ',\s*') -contains $Name) {
        return ''
    }
    "SOURCE.txt says 'local changes $text', want '$Change' for $Name (the catalog's LocalChange; a build without it is the unpatched upstream sample); $fix"
}

# 取运行期间新增的内核日志行、认驱动自己写的轮转记号：Get-KernelLogRotateMarker 与 Get-KernelLogSegment（纯函数）在公共库
# tools\lib\kernel-log-segment.ps1 里（与 d9-apps.ps1、d11-apps.ps1 共用；记号的样子、.log.1 与记号里的字节数怎么对齐、
# Lost 怎么判见该文件头）。run 一支 dot-source 它。三个输入是运行前、运行后与 .log.1 三份文件的字节（文件不存在时传
# 空数组），输出 { Lines; Rotated; Lost }。按字节偏移取段：运行期间文件轮转成 .log.1（64 MiB）后按行号取会得到 0 行。

# CPU 看门狗的判定（纯函数）：进程活着时，CPU 时间连续 $StallSec 秒没有前进判为 stalled
# （断言弹窗、参考设备对话框或挂住：等用户输入的对话框期间进程不消耗 CPU）。CPU 前进了返回
# advance，由调用处更新基线；没前进又没到时限返回 wait。时限取 30 秒：D3D9 的读数里一个 DXUT
# 示例的断言弹窗期间进程 CPU 时间连续 30 秒不变。
function Get-StallDecision {
    param([double]$CpuNow, [double]$CpuLast, [datetime]$LastChange, [datetime]$Now, [int]$StallSec = 30)
    if ($CpuNow -ne $CpuLast) { return 'advance' }
    if (($Now - $LastChange).TotalSeconds -ge $StallSec) { return 'stalled' }
    'wait'
}

# 判定（纯函数）：输入会话 1 的结果（Read-Session1Result 的输出）与三类日志行，输出结论与原因。
#   $Seconds/$RunSeconds   期望与实测的运行秒数（启动到关窗，或到程序自己退出）。
#   $ExitedBeforeClose     程序在关窗之前自己退出。
#   $ClosedByUs            发过 WM_CLOSE（$WindowNote 写找不到窗口时的说明）。
#   $ExitedAfterClose/$ExitAfterCloseSec  关窗后是否在 CloseWaitSec 秒内退出、用了几秒。
#   $Stalled               CPU 时间连续 30 秒不前进，已结束程序。
#   $ExitCode              退出码的十六进制写法（Get-ExitCodeHex），0 是 0x00000000。
#   $Picture               关窗前一刻的截屏主色：@{ Ok=$true; R; G; B; Share; Near24; File }；
#                          没有截屏时传 $null；截屏失败时传 @{ Ok=$false; Note }。
#   $Desktop               启动前桌面的主色：@{ R; G; B; Share }，没有时为 $null。
# 判据见文件头。检查按"崩溃事件 → D3D12 开关 → 设备移除 → 内核故障 → 内核 E 行 → 关闭与退出 →
# 画面"的次序写原因，硬事实在前。主色判失败只认"整屏"的情形：主色是纯黑且占比不小于 0.95，
# 或主色与桌面主色相同且占比不小于 0.95——窗口没画东西时整屏是黑或整屏是桌面，画了东西时
# 主色的占比到不了 0.95（最小的样例三角形约占窗口的 6%）。
function Get-D3d12AppVerdict {
    param(
        [string[]]$UmdLines,
        [string[]]$EventLines,
        [string[]]$KernelLines,
        [string]$ProcessName,
        [int]$Seconds = 20,
        [int]$RunSeconds = 0,
        [bool]$ExitedBeforeClose = $false,
        [bool]$ClosedByUs = $false,
        [string]$WindowNote = '',
        [bool]$ExitedAfterClose = $false,
        [int]$CloseWaitSec = 10,
        [int]$ExitAfterCloseSec = -1,
        [bool]$Stalled = $false,
        [string]$ExitCode = '0xffffffff',
        [object]$Picture = $null,
        [object]$Desktop = $null
    )
    $miss = [Collections.Generic.List[string]]::new()
    $umd = @($UmdLines)
    $ev = @($EventLines)
    $kmd = @($KernelLines)

    # 崩溃事件（应用程序事件日志 1000/1001）写在第一条：崩溃是进程提前退出、没有截屏的起因。
    $crash = @(Get-AppCrashEventLines -EventLines $ev -ProcessName $ProcessName)
    if ($crash.Count) { $miss.Add((Format-AppCrashReason -CrashLines $crash)) }
    # D3D12 开关：放行行 "d3d12 on: <来源>" 算打开，拒绝行算没打开（Get-D3d12SwitchState）。两行都没有
    # 而进程崩溃了，只写日志里没有放行行：进程可能在打开适配器之前就崩溃了，不能断定是开关没打开。
    $d3d12Switch = Get-D3d12SwitchState -UmdLines $umd
    if ($d3d12Switch.State -eq 'refused') {
        $why = $d3d12Switch.Line.Substring(0, [Math]::Min(200, $d3d12Switch.Line.Length))
        $miss.Add("d3d12 not enabled for the process: the UMD log has an OpenAdapter12 REFUSE line ($why)")
    } elseif ($d3d12Switch.State -eq 'none') {
        if ($crash.Count) {
            $miss.Add("no OpenAdapter12 ACCEPT line in the UMD log before the crash")
        } else {
            $miss.Add("d3d12 not enabled for the process: no 'd3d12 on: <source>' line in the UMD log")
        }
    }
    # 设备移除：两行分别写第一次置位的地点与拆设备时的汇总。
    $removed = @($umd | Where-Object { $_ -match 'removed: first seen at' -or $_ -match 'was removed \(first at' })
    if ($removed.Count) {
        $why = $removed[0].Substring(0, [Math]::Min(300, $removed[0].Length))
        $miss.Add("the device was removed: $why")
    }
    # 内核日志：这次运行期间新发生的超时恢复与页错误，以及其余 E 行。
    $faults = @(Select-KernelFaultLines -KernelLines $kmd)
    if ($faults.Count) {
        $why = $faults[0].Substring(0, [Math]::Min(300, $faults[0].Length))
        $miss.Add("kernel log has $($faults.Count) timeout-recovery/page-fault line(s), first: $why")
    }
    $errors = @(Select-KernelErrorLines -KernelLines $kmd)
    if ($errors.Count) {
        $why = $errors[0].Substring(0, [Math]::Min(300, $errors[0].Length))
        $miss.Add("kernel log has $($errors.Count) error line(s) during the run, first: $why")
    }
    # 关闭与退出。
    if ($ExitedBeforeClose) {
        $miss.Add("exited before close at ${RunSeconds}s of ${Seconds}s, exit=$ExitCode")
    } elseif ($Stalled) {
        $miss.Add("the process CPU time was unchanged for 30 s (stalled); it was stopped before the close")
    } elseif (-not $ClosedByUs) {
        $why = if ($WindowNote) { " ($WindowNote)" } else { '' }
        $miss.Add("no main window was found for the process, so WM_CLOSE was not sent$why")
    } elseif ($ExitedAfterClose) {
        if ($ExitCode -ne '0x00000000') {
            $miss.Add("exit=$ExitCode ${ExitAfterCloseSec}s after WM_CLOSE, want 0x00000000")
        }
    } else {
        $miss.Add("did not exit after WM_CLOSE within ${CloseWaitSec}s; it was stopped")
    }
    # 关窗前一刻的画面。
    $picText = 'none'
    if ($null -eq $Picture) {
        $why = if ($WindowNote) { ": $WindowNote" } else { '' }
        $miss.Add("no screenshot of the window before WM_CLOSE$why")
    } elseif (-not $Picture.Ok) {
        $miss.Add("no screenshot of the window before WM_CLOSE: $($Picture.Note)")
    } else {
        $top = "($($Picture.R),$($Picture.G),$($Picture.B))"
        $share = [double]$Picture.Share
        $shareText = $share.ToString('0.00', [Globalization.CultureInfo]::InvariantCulture)
        $picText = "top=$top share=$shareText"
        if ($Picture.R -eq 0 -and $Picture.G -eq 0 -and $Picture.B -eq 0 -and $share -ge 0.95) {
            $miss.Add("the window picture is almost all pure black: top=$top share=$shareText")
        } elseif ($null -ne $Desktop -and $Picture.R -eq $Desktop.R -and $Picture.G -eq $Desktop.G -and
            $Picture.B -eq $Desktop.B -and $share -ge 0.95) {
            $miss.Add("the window picture is almost all the desktop colour: top=$top share=$shareText")
        }
    }
    $summary = "seconds=${RunSeconds}/${Seconds}, close=$ExitedAfterClose after ${ExitAfterCloseSec}s, exit=$ExitCode, umd=$($umd.Count) line(s), kernel=$($kmd.Count) line(s), picture=$picText"
    $result = if ($miss.Count) { 'fail' } else { 'pass' }
    $reason = if ($miss.Count) { ($miss -join '; ') + " [$summary]" } else { $summary }
    [pscustomobject]@{ Result = $result; Reason = $reason }
}

# ---- Godot 的两项：参数、设备横幅、本 GPU 的序号、判定（都是纯函数） ----

# Godot 的命令行（纯函数）。公共参数：
#   --rendering-driver d3d12  固定 D3D12，不试别的驱动；
#   --rendering-method <m>    forward_plus 或 mobile；
#   --verbose                 让 Godot 打印适配器表（"Devices:" 与每个 #<n>），判定用的横幅行与它同一次运行；
#   --path <工程>             <AppsDir>\godot（prepare 把运行时与工程放在一起）；
#   --resolution 640x360      与取样点的 640x360 一致；
#   --position 100,100        左上角固定，不动窗口；
#   --gpu-index <n>           只在 GpuIndex >= 0 时加（-GpuIndex 给定的序号）；按 LUID 求的序号由会话 1
#                             一侧用 Set-D3d12GodotGpuIndexArg 加上；都没有时不加，Godot 按设备类型自己挑；
#   --quit-after 300          兜底：场景脚本没走到第 120 帧时到 300 帧自己退出；
#   --log-file <文件>         Godot 自己的输出与错误日志，证据里与标准输出一起看。
# 路径加引号：Start-Process 把这一整串原样作为命令行交给子进程。
function Get-D3d12GodotArgs {
    param([string]$Method, [string]$ProjectDir, [string]$LogFile, [int]$GpuIndex)
    $a = [Collections.Generic.List[string]]::new()
    $a.Add('--rendering-driver'); $a.Add('d3d12')
    $a.Add('--rendering-method'); $a.Add($Method)
    $a.Add('--verbose')
    $a.Add('--path'); $a.Add("`"$ProjectDir`"")
    $a.Add('--resolution'); $a.Add('640x360')
    $a.Add('--position'); $a.Add('100,100')
    if ($GpuIndex -ge 0) { $a.Add('--gpu-index'); $a.Add("$GpuIndex") }
    $a.Add('--quit-after'); $a.Add('300')
    $a.Add('--log-file'); $a.Add("`"$LogFile`"")
    $a -join ' '
}

# 探针 d3d12probe.exe 的候选位置（纯函数），按次序取第一个存在的。板上布局与 tools/vkd3d/run-vkd3d-tests.ps1 的
# Get-ProbeCandidates 前的说明相同：驱动包放在 <DriversRoot>\<版本>\（tools\deploy-gpu.ps1 按包的 DriverVer 建目录），
# ARM64 的 d3d12probe.exe 在包根；tools\install-gpu.ps1 不把探针复制到别处（C:\rock5t\gpu\ 下没有它）。正在用的包是
# GPU 设备（ACPI\RKCP3005\0）的 DriverVersion 对应的目录。本脚本同样随包放在包根，因此第二个候选是脚本所在目录。
# DriverVersion 为空时没有包目录一项。
# 两个脚本各留一份、不抽进 tools\lib\：run-vkd3d-tests.ps1 在板上单独放在测试集目录（C:\rock5t\tests\vkd3d-proton\
# <架构>\），d12-regress.ps1 只核对那里的四个文件，抽出后测试集目录还要多放一份库，缺了时测试集一步无法运行。
function Get-D3d12ProbeCandidates {
    param([string]$DriversRoot, [string]$DriverVersion, [string]$ScriptDir)
    $cands = [Collections.Generic.List[string]]::new()
    if ($DriverVersion) { $cands.Add([IO.Path]::GetFullPath((Join-Path (Join-Path $DriversRoot $DriverVersion) 'd3d12probe.exe'))) }
    $cands.Add([IO.Path]::GetFullPath((Join-Path $ScriptDir 'd3d12probe.exe')))
    $cands.ToArray()
}

# 正在用的驱动版本，取 GPU 设备的 DEVPKEY_Device_DriverVersion。取不到时 Version 为空，Note 写原因。
function Get-InstalledDriverVersion {
    $id = 'ACPI\RKCP3005\0'
    try {
        $p = Get-PnpDeviceProperty -InstanceId $id -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction Stop
        if ($p -and $p.Data) { return [pscustomobject]@{ Version = [string]$p.Data; Note = '' } }
        return [pscustomobject]@{ Version = ''; Note = "$id has no DEVPKEY_Device_DriverVersion" }
    } catch {
        return [pscustomobject]@{ Version = ''; Note = "DEVPKEY_Device_DriverVersion of $id not readable ($($_.Exception.Message))" }
    }
}

# 本 GPU 的 LUID（纯函数）：从 d3d12probe.exe -caps 的行里求，与 tools/vkd3d/run-vkd3d-tests.ps1 的
# Get-VkdAdapterIndex 的 auto 同一规则——DXCore 的 d3d12_graphics 列表只列能渲染的适配器，其中
# software=1 的那条是 WARP，剩下的那个 LUID 就是本 GPU。
# 不按名称、ID 或"0 号"认：开发板上有一个与本 GPU 同名同 ID 的虚拟显示器适配器（既不是 WARP，
# 也能建设备）。
# 运行器只用返回的 Luid。返回的 Index 是这个 LUID 在探针的 D12P-ADAPTER 行里的次序（a<k> 对应 k-1，
# 即 IDXGIFactory1::EnumAdapters1 的次序），不交给 Godot，也不打印成序号。它不是 Godot 的 --gpu-index，原因有两条：
#   - Godot 的适配器表由 RenderingContextDriverD3D12::_initialize_devices 反复调 create_adapter(i) 填充，
#     create_adapter 用 IDXGIFactory6::EnumAdapterByGpuPreference(i, HIGH_PERFORMANCE)，没有工厂 6 时才用
#     EnumAdapters1(i)（rendering_context_driver_d3d12.cpp:155-175、358-375），两种调用的次序不同；
#   - 探针在调用者的会话里运行（经 ssh 时是会话 0），Godot 在会话 1。开发板实测同一次开机里
#     EnumAdapters1 在会话 0 的次序是虚拟显示器、本 GPU、WARP，在会话 1 是本 GPU、虚拟显示器、WARP。
# 开发板实测：把这个 Index（1）交给 Godot，选到的是 Microsoft Basic Render Driver；Godot 的表里本 GPU
# 是 #0。所以 --gpu-index 由会话 1 一侧按 LUID 另求（Get-DxgiEnumLuids 与 Get-D3d12GodotEnumIndex）。
# Godot 一侧：--gpu-index 与横幅里的 Using Device #<n> 是同一个数（Engine::get_gpu_index() 交给
# RenderingDevice::initialize，rendering_device.cpp:8336 与 8388）。
# 返回 Ok、Index（-1 表示失败）、Luid 与 Error（空串表示成功）。
function Get-D3d12GodotGpuIndex {
    param([string[]]$ProbeLines)
    $table = [Collections.Generic.List[object]]::new()
    foreach ($l in @($ProbeLines)) {
        if ($null -eq $l) { continue }
        $m = [regex]::Match($l, 'D12P-ADAPTER\s+a(?<idx>\d+)\s+luid=(?<luid>\S+).*?software=(?<sw>[01])')
        if ($m.Success) {
            $table.Add([pscustomobject]@{
                    Index = [int]$m.Groups['idx'].Value - 1
                    Luid = $m.Groups['luid'].Value
                    Software = ($m.Groups['sw'].Value -eq '1')
                })
        }
    }
    if (-not $table.Count) {
        return [pscustomobject]@{ Ok = $false; Index = -1; Luid = ''; Error = 'the probe printed no D12P-ADAPTER line' }
    }
    $luids = [Collections.Generic.List[string]]::new()
    foreach ($l in @($ProbeLines)) {
        if ($null -eq $l) { continue }
        $m = [regex]::Match($l, 'D12P-DXCORE\s+attr=d3d12_graphics\b.*?luids=(?<list>\S*)')
        if (-not $m.Success) { continue }
        foreach ($x in ($m.Groups['list'].Value -split ',')) {
            $t = $x.Trim()
            if ($t) { $luids.Add($t) }
        }
    }
    if (-not $luids.Count) {
        return [pscustomobject]@{ Ok = $false; Index = -1; Luid = ''; Error = 'the probe printed no D12P-DXCORE attr=d3d12_graphics line with a luids= list' }
    }
    $cands = @($table | Where-Object { (-not $_.Software) -and ($luids -contains $_.Luid) })
    if ($cands.Count -ne 1) {
        return [pscustomobject]@{
            Ok = $false; Index = -1; Luid = ''
            Error = "expected one hardware adapter in the DXCORE list, found $($cands.Count) of $($luids.Count) LUID(s)"
        }
    }
    [pscustomobject]@{ Ok = $true; Index = $cands[0].Index; Luid = $cands[0].Luid; Error = '' }
}

# 按 Godot 取适配器的同一个调用列出各序号的 LUID。要在 Godot 运行的那个会话里调用：同一个调用在
# 不同会话里的次序可以不同。做法照 create_adapter（rendering_context_driver_d3d12.cpp:358-375）：
# 工厂有 IDXGIFactory6 时用 EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE)，
# 没有时用 EnumAdapters1(i)，从 0 起逐个取到失败为止；不滤掉软件适配器（Godot 的表里也有）。
# 接口按 vtable 槽位调用：QueryInterface 0、Release 2、IDXGIFactory1::EnumAdapters1 12、
# IDXGIFactory6::EnumAdapterByGpuPreference 29、IDXGIAdapter1::GetDesc1 10（槽位按 dxgi.h、dxgi1_2.h～
# dxgi1_6.h 里各接口方法的声明次序数出）。DXGI_ADAPTER_DESC1 里 AdapterLuid 的偏移是 296 字节
# （128 个 WCHAR、4 个 UINT、3 个 SIZE_T 之后；只在 64 位进程里成立，32 位进程不调用）。
# 返回 Via（gpu_preference、adapters1 或空）、Luids（"<高>:<低>" 十六进制，与探针的 luid= 同一写法）
# 与 Error（空串表示成功）。
function Get-DxgiEnumLuids {
    $r = [pscustomobject]@{ Via = ''; Luids = [string[]]@(); Error = '' }
    if ([IntPtr]::Size -ne 8) { $r.Error = 'not a 64-bit process'; return $r }
    try {
        if (-not ('RkDxgiEnum' -as [type])) {
            Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class RkDxgiEnum {
    [DllImport("dxgi.dll")] static extern int CreateDXGIFactory1(ref Guid riid, out IntPtr factory);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int QueryInterfaceFn(IntPtr self, ref Guid riid, out IntPtr obj);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate uint ReleaseFn(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int EnumPrefFn(IntPtr self, uint index, int preference, ref Guid riid, out IntPtr adapter);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int EnumAdapters1Fn(IntPtr self, uint index, out IntPtr adapter);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetDesc1Fn(IntPtr self, IntPtr desc);
    static T Slot<T>(IntPtr obj, int slot) {
        IntPtr vtbl = Marshal.ReadIntPtr(obj);
        return Marshal.GetDelegateForFunctionPointer<T>(Marshal.ReadIntPtr(vtbl, slot * IntPtr.Size));
    }
    static void Release(IntPtr obj) { if (obj != IntPtr.Zero) Slot<ReleaseFn>(obj, 2)(obj); }
    // 第一项是 "gpu_preference" 或 "adapters1"，其后每个适配器一项 "<高>:<低>"；失败时只有一项 "error <原因>"
    public static string[] List() {
        var list = new List<string>();
        Guid iidFactory1 = new Guid("770aae78-f26f-4dba-a829-253c83d1b387");
        Guid iidFactory6 = new Guid("c1b6694f-ff09-44a9-b03c-77900a0a1d17");
        Guid iidAdapter1 = new Guid("29038f61-3839-4626-91fd-086879011a05");
        IntPtr factory, factory6 = IntPtr.Zero;
        int hr = CreateDXGIFactory1(ref iidFactory1, out factory);
        if (hr < 0 || factory == IntPtr.Zero) { return new[] { "error CreateDXGIFactory1 hr=0x" + hr.ToString("x8") }; }
        IntPtr desc = Marshal.AllocHGlobal(312);
        try {
            if (Slot<QueryInterfaceFn>(factory, 0)(factory, ref iidFactory6, out factory6) < 0) { factory6 = IntPtr.Zero; }
            list.Add(factory6 != IntPtr.Zero ? "gpu_preference" : "adapters1");
            for (uint i = 0; i < 64; i++) {
                IntPtr adapter = IntPtr.Zero;
                hr = factory6 != IntPtr.Zero
                    ? Slot<EnumPrefFn>(factory6, 29)(factory6, i, 2, ref iidAdapter1, out adapter)
                    : Slot<EnumAdapters1Fn>(factory, 12)(factory, i, out adapter);
                if (hr < 0 || adapter == IntPtr.Zero) { break; }
                hr = Slot<GetDesc1Fn>(adapter, 10)(adapter, desc);
                list.Add(hr < 0 ? "unreadable" : Marshal.ReadInt32(desc, 300).ToString("x") + ":" + ((uint)Marshal.ReadInt32(desc, 296)).ToString("x"));
                Release(adapter);
            }
        } finally {
            Marshal.FreeHGlobal(desc);
            Release(factory6);
            Release(factory);
        }
        return list.ToArray();
    }
}
'@
        }
        $l = @([RkDxgiEnum]::List())
        if ($l.Count -ge 1 -and $l[0] -like 'error *') { $r.Error = $l[0].Substring(6) }
        elseif ($l.Count -ge 1) {
            $r.Via = $l[0]
            $r.Luids = [string[]]@($l | Select-Object -Skip 1)
        }
    } catch {
        $r.Error = ($_.Exception.Message -replace "`r?`n", ' ')
    }
    $r
}

# 本 GPU 在 Godot 的适配器表里的序号（纯函数）：LUID 在 Get-DxgiEnumLuids 的表里的位置。
# LUID 按十六进制数比较（两边的写法都是 "<高>:<低>"，不依赖有没有前导 0）。不在表里、表为空或
# LUID 写法不对时返回 -1。
function Get-D3d12GodotEnumIndex {
    param([string]$Luid, [string[]]$EnumLuids)
    $want = $null
    if ("$Luid" -match '^([0-9a-fA-F]+):([0-9a-fA-F]+)$') { $want = '{0:x}:{1:x}' -f [Convert]::ToUInt32($Matches[1], 16), [Convert]::ToUInt32($Matches[2], 16) }
    if ($null -eq $want) { return -1 }
    $i = 0
    foreach ($l in @($EnumLuids)) {
        if ("$l" -match '^([0-9a-fA-F]+):([0-9a-fA-F]+)$') {
            $have = '{0:x}:{1:x}' -f [Convert]::ToUInt32($Matches[1], 16), [Convert]::ToUInt32($Matches[2], 16)
            if ($have -eq $want) { return $i }
        }
        $i++
    }
    -1
}

# 把给定的序号写进参数串的 --gpu-index（纯函数）：已有 --gpu-index 时换掉后面的数，没有时加在末尾。
function Set-D3d12GodotGpuIndexArg {
    param([string]$ExeArgs, [int]$Index)
    if ("$ExeArgs" -match '--gpu-index\s+-?\d+') {
        return [regex]::Replace("$ExeArgs", '(--gpu-index\s+)-?\d+', ('${1}' + $Index))
    }
    ("$ExeArgs --gpu-index $Index").Trim()
}

# Godot 的适配器表（纯函数）：--verbose 时 RenderingDevice::initialize 在 "Devices:" 之后逐项写
#   "  #<i>: <厂商> <设备名> - <Supported|Unsupported>, <类型>"
# （rendering_device.cpp:8335-8352）。标准输出与 --log-file 各有一份，按序号去重，返回按序号排好的
# Index、Text（"<厂商> <设备名>"）、Present、Type。没有这类行时返回空数组。
function Get-D3d12GodotDeviceTable {
    param([string[]]$Lines)
    $seen = @{}
    foreach ($l in @($Lines)) {
        if ($null -eq $l) { continue }
        $m = [regex]::Match($l, '^\s*#(?<i>\d+): (?<text>.+?) - (?<present>Supported|Unsupported), (?<type>\S+)\s*$')
        if (-not $m.Success) { continue }
        $i = [int]$m.Groups['i'].Value
        if ($seen.ContainsKey($i)) { continue }
        $seen[$i] = [pscustomobject]@{
            Index = $i; Text = $m.Groups['text'].Value; Present = $m.Groups['present'].Value; Type = $m.Groups['type'].Value
        }
    }
    @($seen.Values | Sort-Object Index)
}

# 设备横幅行（纯函数）：Godot 在设备初始化成功之后写一行
#   <API> <版本> - <渲染器> - Using Device #<n>: <厂商> - <设备名>
# 格式取自 rendering_device.cpp:8388 的 vformat（"%s %s - %s - Using Device #%d: %s - %s"）；
# 版本是 get_api_version() 的 "%d_%d"（drivers/d3d12/rendering_device_driver_d3d12.cpp:5916，
# 例如 11_0、12_0），这里也认点号的写法。渲染器名：forward_plus 写 Forward+，mobile 写 Forward Mobile
# （rendering_device.cpp:8381-8385）。返回第一个匹配的行；没有时返回 $null。
function Get-D3d12GodotBanner {
    param([string[]]$Lines)
    foreach ($l in @($Lines)) {
        if ($null -eq $l) { continue }
        $m = [regex]::Match($l, '^(?<api>[A-Za-z0-9_]+) (?<ver>\d+(?:[._]\d+)+) - (?<renderer>[^-]+?) - ' +
            'Using Device #(?<idx>\d+): (?<vendor>.+?) - (?<device>\S.*?)\s*$')
        if (-not $m.Success) { continue }
        return [pscustomobject]@{
            Text = $l.Trim(); Api = $m.Groups['api'].Value; Version = $m.Groups['ver'].Value
            Renderer = $m.Groups['renderer'].Value.Trim(); Index = [int]$m.Groups['idx'].Value
            Vendor = $m.Groups['vendor'].Value.Trim(); Device = $m.Groups['device'].Value.Trim()
        }
    }
    $null
}

# Godot 的判定（纯函数）。输入：
#   $GodotLines      Godot 的标准输出、标准错误与 --log-file 的行（三份都传进来，任一有横幅行即可）；
#   $UmdLines        本进程的用户态日志里判定要看的行（Test-D3d12UmdLine 过滤后的）；
#   $ExitCode        进程退出码的十六进制写法，0 是 0x00000000；
#   $Killed          到超时被结束；
#   $ExpectMethod    清单项的 Method（forward_plus、mobile）；
#   $ExpectIndex     交给 Godot 的 --gpu-index（会话 1 按 LUID 求出的，或 -GpuIndex 给定的）；
#                    -1 表示没有给 --gpu-index、由 Godot 自己挑，这时不核对横幅里的序号；
#   $ExpectDevice    本 GPU 在 DXGI 里的 Description。
# 横幅的设备名不是 ExpectDevice 时一律判失败：那一次测的不是本 GPU，场景自己写 RESULT pass 也不算。
# 没有给 --gpu-index、而 Godot 的适配器表里有两项以上叫 ExpectDevice 时（开发板上有一个与本 GPU
# 同名的另一个适配器），横幅的设备名分不出是不是本 GPU：其余各项都符合时记 info，不记 pass。
# 判据见文件头。检查次序：超时 → 缺的前提（info）→ 设备横幅 →
# 场景的 RESULT 行 → 退出码 → 用户态日志。缺的前提只在没有横幅行时认：Godot 写出了
# "D3D12CreateDevice failed …"、"No support for …" 或 "CheckFeatureSupport failed" 说明它在
# 建设备或设备能力检查上就停了，那时没有横幅行，也没有场景的 RESULT 行，这是驱动能力不够，
# 不是运行器或场景的问题。不设 RK_D3D12_LEVEL 时驱动按逐项判定报出它能达到的最高等级
# （开发板上是 11_1），RK_D3D12_LEVEL 只作上限；只有上限低于 Godot 请求的 11_0、或缺少
# Godot 另要的能力（例如着色器模型）时，才落到这一条 info。
function Get-D3d12GodotVerdict {
    param(
        [string[]]$GodotLines,
        [string[]]$UmdLines,
        [string]$ExitCode = '0xffffffff',
        [bool]$Killed = $false,
        [int]$TimeoutSec = 60,
        [string]$ExpectMethod = 'forward_plus',
        [int]$ExpectIndex = -1,
        [string]$ExpectDevice = 'RK3588 GPU'
    )
    $lines = @($GodotLines)
    $umd = @($UmdLines)
    $miss = [Collections.Generic.List[string]]::new()
    $banner = Get-D3d12GodotBanner -Lines $lines
    $resultLine = @($lines | Where-Object { $_ -match '^RKD12-GODOT RESULT ' } | Select-Object -Last 1)
    # 设备能力不够的三类行：建不出请求的等级（驱动报出的等级低于 Godot 要的 11_0）、
    # 着色器模型不够（6.0 起）、其余能力检查失败。第一处命中的那一行写进原因。
    $prereq = @($lines | Where-Object {
            $_ -match 'D3D12CreateDevice failed' -or $_ -match 'No support for' -or $_ -match 'CheckFeatureSupport failed'
        } | Select-Object -First 1)
    $expectRenderer = if ($ExpectMethod -eq 'mobile') { 'Forward Mobile' } elseif ($ExpectMethod -eq 'forward_plus') { 'Forward+' } else { $ExpectMethod }
    $bannerText = if ($null -ne $banner) { $banner.Text } else { 'none' }
    $resultText = if ($resultLine.Count) { $resultLine[0].Trim() } else { 'none' }
    $gpuText = if ($ExpectIndex -ge 0) { "#$ExpectIndex" } else { 'auto' }
    $summary = "exit=$ExitCode, banner='$bannerText', result='$resultText', umd=$($umd.Count) line(s), method=$ExpectMethod, gpu=$gpuText"

    # 超时被结束：场景没有自己退出。
    if ($Killed) {
        $miss.Add("timed out after ${TimeoutSec}s: the process was stopped, the scene did not quit by itself")
    }
    # 驱动能力不够：没有横幅行，Godot 自己写出了缺的前提。
    if (-not $Killed -and $null -eq $banner -and $prereq.Count) {
        $why = $prereq[0].Trim()
        if ($why.Length -gt 300) { $why = $why.Substring(0, 300) }
        return [pscustomobject]@{
            Result = 'info'; Reason = "prerequisite missing: $why [$summary]"
            Banner = $banner; ResultLine = $resultText
        }
    }
    # 设备横幅：D3D12、渲染器、序号、设备名。落在 Vulkan 上时要单独说出来：这时画面可能照样对，
    # 但测的已经不是本驱动的 D3D12 后端。
    if ($null -eq $banner) {
        $miss.Add("no device banner line ('<api> <version> - <renderer> - Using Device #<n>: <vendor> - <device>') in the Godot output")
    } elseif ($banner.Api -ne 'D3D12') {
        if ($banner.Api -eq 'Vulkan') {
            $miss.Add("fell back to Vulkan: the banner is '$($banner.Text)'")
        } else {
            $miss.Add("the device API is $($banner.Api), not D3D12: '$($banner.Text)'")
        }
    } else {
        if ($banner.Renderer -ne $expectRenderer) {
            $miss.Add("the banner renderer is '$($banner.Renderer)', want '$expectRenderer' for --rendering-method $ExpectMethod")
        }
        if ($ExpectIndex -ge 0 -and $banner.Index -ne $ExpectIndex) {
            $miss.Add("wrong adapter: the banner says 'Using Device #$($banner.Index)', this GPU is #$ExpectIndex")
        }
        if ($banner.Device -ne $ExpectDevice) {
            $miss.Add("the banner device is '$($banner.Device)', want '$ExpectDevice' (this project's GPU)")
        }
    }
    # 场景的结论：第 120 帧比颜色那一行。
    if (-not $resultLine.Count) {
        $miss.Add("no 'RKD12-GODOT RESULT' line in the Godot output: the scene script did not reach frame 120")
    } elseif ($resultLine[0] -notmatch '^RKD12-GODOT RESULT pass\b') {
        $miss.Add('the scene reported: ' + $resultLine[0].Substring('RKD12-GODOT RESULT '.Length).Trim())
    }
    # 退出码：场景脚本按结论给 0 或 1。
    if ($ExitCode -ne '0x00000000') {
        $miss.Add("exit=$ExitCode, want 0x00000000")
    }
    # 用户态日志：放行行 "d3d12 on: <来源>" 算打开，拒绝行算没打开（与样例同一判法，Get-D3d12SwitchState）。
    $d3d12Switch = Get-D3d12SwitchState -UmdLines $umd
    if ($d3d12Switch.State -eq 'refused') {
        $why = $d3d12Switch.Line.Substring(0, [Math]::Min(200, $d3d12Switch.Line.Length))
        $miss.Add("d3d12 not enabled for the process: the UMD log has an OpenAdapter12 REFUSE line ($why)")
    } elseif ($d3d12Switch.State -eq 'none') {
        $miss.Add("d3d12 not enabled for the process: no 'd3d12 on: <source>' line in the UMD log ($($umd.Count) kept line(s))")
    }

    $result = if ($miss.Count) { 'fail' } else { 'pass' }
    $reason = if ($miss.Count) { ($miss -join '; ') + " [$summary]" } else { $summary }
    # 没给 --gpu-index 时，同名的适配器不止一个就分不出 Godot 挑的是不是本 GPU。
    if ($result -eq 'pass' -and $ExpectIndex -lt 0) {
        $same = @(Get-D3d12GodotDeviceTable -Lines $lines | Where-Object { $_.Text -eq $ExpectDevice -or $_.Text.EndsWith(" $ExpectDevice") })
        if ($same.Count -ge 2) {
            $result = 'info'
            $reason = "cannot tell whether Godot used this GPU: no --gpu-index was given and its device table has $($same.Count) entries named '$ExpectDevice' (#$(($same | ForEach-Object Index) -join ', #')) [$summary]"
        }
    }
    [pscustomobject]@{ Result = $result; Reason = $reason; Banner = $banner; ResultLine = $resultText }
}

# ---- 输出辅助 ----

# PREP 行的打印。程序输出英文：经 ssh 传回的中文会成为乱码。
function Write-PrepLine {
    param([string]$Item, [string]$Status, [string]$Why)
    "PREP $Item $Status $Why"
}

# ---- 共享读内核日志与计划任务（写法与 tools/board/d11-apps.ps1 相同） ----

# 允许别的进程同时在写，返回文件的全部字节；按字节偏移截段（见 Get-KernelLogSegment）。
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

function Get-KernelLogLineCount {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes -or -not $Bytes.Length) { return 0 }
    $t = [Text.Encoding]::UTF8.GetString($Bytes)
    @($t -split "`r?`n" | Where-Object { $_ -ne '' }).Count
}

# 交互会话（会话 1）上登录的用户；没有时返回空串。
function Get-BoardConsoleUser {
    try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}

# 计划任务的动作必须给绝对路径：交互会话里没有调用方的 PATH。
function Get-PwshExe {
    try { $p = [Environment]::ProcessPath; if ($p -and (Test-Path -LiteralPath $p)) { return $p } } catch { }
    foreach ($n in @('pwsh.exe', 'powershell.exe')) { $c = Join-Path $PSHOME $n; if (Test-Path -LiteralPath $c) { return $c } }
    return 'pwsh.exe'
}

# ---- run：会话 1 一侧（同一份脚本的 -Session1Job 模式，经一次性交互计划任务运行） ----

# 会话 1 的一行输出：追加写盘，每次只落这一行（任务被结束时已写的行不丢）。
function Write-Session1Line {
    param([string]$Path, [string]$Text)
    [IO.File]::AppendAllText($Path, "$Text`r`n", [Text.UTF8Encoding]::new($false))
}

# 跑一次 screen-grab.ps1，返回它最后一行 GRAB 的字段（没成功时 Ok 为假，原因写进 Note）。
# -List 用来取本会话的主显示器名，那一次没有 GRAB 行，调用处不取返回值。
# 参数按数组传给子进程，不加引号：PowerShell 6 起会把每个元素原样作为一个参数交给原生程序。
function Invoke-GrabStep {
    param([string]$PwshExe, [string]$GrabScript, [string]$LogFile, [string[]]$GrabArgs)
    $inner = @('-NoProfile', '-WindowStyle', 'Hidden', '-File', $GrabScript) + @($GrabArgs) + @('-OutFile', $LogFile)
    & $PwshExe @inner | Out-Null
    $code = $LASTEXITCODE
    $lines = @()
    if (Test-Path -LiteralPath $LogFile) { $lines = @([IO.File]::ReadAllLines($LogFile)) }
    $grab = @($lines | Where-Object { $_ -match '^GRAB ' } | Select-Object -Last 1)
    if ($code -ne 0 -or -not $grab.Count) {
        $why = @($lines | Where-Object { $_ -match '^(ERROR|RESULT): ' } | Select-Object -Last 1)
        $note = if ($why.Count) { $why[0] } else { "screen-grab exit $code, no GRAB line" }
        return [pscustomobject]@{ Ok = $false; Note = $note; File = ''; R = 0; G = 0; B = 0; Share = 0.0; Near24 = 0.0 }
    }
    $m = [regex]::Match($grab[0], '^GRAB \S+ (\d+)x(\d+) file=(.+) top=\((\d+),(\d+),(\d+)\) share=([\d.]+) near24=([\d.]+)$')
    if (-not $m.Success) {
        return [pscustomobject]@{ Ok = $false; Note = "unparsed GRAB line: $($grab[0])"; File = ''; R = 0; G = 0; B = 0; Share = 0.0; Near24 = 0.0 }
    }
    [pscustomobject]@{
        Ok = $true; Note = ''; File = $m.Groups[3].Value
        R = [int]$m.Groups[4].Value; G = [int]$m.Groups[5].Value; B = [int]$m.Groups[6].Value
        Share = [double]::Parse($m.Groups[7].Value, [Globalization.CultureInfo]::InvariantCulture)
        Near24 = [double]::Parse($m.Groups[8].Value, [Globalization.CultureInfo]::InvariantCulture)
    }
}

# 会话 1 的主流程：读任务文件，启动程序，等 Seconds 秒（看 CPU 时间），截屏，按进程号取主窗口
# 发 WM_CLOSE，等 CloseWaitSec 秒，取退出码，逐行写进输出文件。
# 任务文件（json）的字段：Exe、ExeArgs、WorkDir、Seconds、CloseWaitSec、GrabScript、GrabPrefix、
# RunDir、Env（"名字=取值" 的数组）。截屏文件复制一份进 RunDir，证据随输出文件一起取回。
function Invoke-Session1Job {
    param([string]$JobPath, [string]$OutFile)
    $say = { param([string]$t) Write-Session1Line -Path $OutFile -Text $t }
    if (Test-Path -LiteralPath $OutFile) { Remove-Item -LiteralPath $OutFile -Force }
    $proc = $null
    try {
        $job = Get-Content -LiteralPath $JobPath -Raw -Encoding utf8 | ConvertFrom-Json
        & $say ("S1_START " + (Get-Date -Format 'HH:mm:ss.fff'))
        foreach ($e in @($job.Env)) {
            if (-not "$e") { continue }
            $pair = "$e" -split '=', 2
            Set-Item -Path "env:$($pair[0])" -Value $pair[1]
        }
        # -Env 给的变量同样设进本会话（子进程继承），每一项另记一行 S1_ENV 作为证据。
        foreach ($e in @($job.UserEnv)) {
            if (-not "$e") { continue }
            $pair = "$e" -split '=', 2
            Set-Item -Path "env:$($pair[0])" -Value $pair[1]
            & $say "S1_ENV $($pair[0])=$($pair[1])"
        }
        $pwshExe = Get-PwshExe
        $grabLog = Join-Path $job.RunDir 'grab.txt'
        # 1. 本会话的主显示器：screen-grab 必须给 -Display 或 -Monitor 之一。
        Invoke-GrabStep -PwshExe $pwshExe -GrabScript $job.GrabScript -LogFile $grabLog -GrabArgs @('-List') | Out-Null
        $display = ''
        if (Test-Path -LiteralPath $grabLog) {
            $scr = @([IO.File]::ReadAllLines($grabLog) | Where-Object { $_ -match '^SCREEN ' -and $_ -match ' primary=1 ' } | Select-Object -First 1)
            if ($scr.Count) { $display = ($scr[0] -split ' ')[1] }
        }
        if (-not $display) { & $say 'S1_ERROR no attached display in session 1 (screen-grab -List found no primary screen)' }
        else { & $say "S1_DISPLAY $display" }
        # 2. 启动前的桌面主色：判据"主色不是桌面背景色"要拿它比。
        if ($display) {
            $d = Invoke-GrabStep -PwshExe $pwshExe -GrabScript $job.GrabScript -LogFile $grabLog `
                -GrabArgs @('-Display', $display, '-Name', "$($job.GrabPrefix)-desktop")
            if ($d.Ok) {
                $dst = Join-Path $job.RunDir 'desktop.png'
                Copy-Item -LiteralPath $d.File -Destination $dst -Force
                & $say ("S1_DESKTOP top=({0},{1},{2}) share={3} file={4}" -f $d.R, $d.G, $d.B,
                    $d.Share.ToString('0.0000', [Globalization.CultureInfo]::InvariantCulture), $dst)
            }
        }
        # 3. 启动。程序的输出不重定向：样例是 GUI 程序，没有要留的输出。
        $start = Get-Date
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $argList = @()
        if ($job.ExeArgs) { $argList = @([string]$job.ExeArgs) }
        $proc = Start-Process -FilePath $job.Exe -ArgumentList $argList -WorkingDirectory $job.WorkDir -PassThru
        & $say "S1_PID $($proc.Id)"
        # 4. 等 Seconds 秒。期间每 0.5 秒看一次进程：退出即记"关窗之前自己退出"；CPU 时间连续
        #    30 秒不前进记 stalled（断言弹窗或挂住）。
        $lastCpu = -1.0
        $lastCpuChange = Get-Date
        $exitedBefore = $false
        $stalled = $false
        $stallCpu = 0.0
        $lastTitleSec = -1
        while ($sw.Elapsed.TotalSeconds -lt $job.Seconds) {
            if ($proc.HasExited) { $exitedBefore = $true; break }
            try {
                $p = Get-Process -Id $proc.Id -ErrorAction Stop
                $cpu = [double]$p.CPU
                # 每秒取一次主窗口标题：两个 DXR 样例把每秒的平均帧率写进标题（DXSample.cpp）。
                # 窗口还没建出来、标题为空时不写。
                $sec = [int]$sw.Elapsed.TotalSeconds
                if ($sec -ne $lastTitleSec) {
                    $lastTitleSec = $sec
                    $t = "$($p.MainWindowTitle)"
                    if ($t) { & $say ("S1_TITLE at={0} text={1}" -f $sec, $t) }
                }
                $d2 = Get-StallDecision -CpuNow $cpu -CpuLast $lastCpu -LastChange $lastCpuChange -Now (Get-Date)
                if ($d2 -eq 'advance') { $lastCpu = $cpu; $lastCpuChange = Get-Date }
                elseif ($d2 -eq 'stalled') { $stalled = $true; $stallCpu = $cpu; break }
            } catch { }
            Start-Sleep -Milliseconds 500
        }
        $runSec = [int]$sw.Elapsed.TotalSeconds
        if ($exitedBefore) {
            $code = '0xffffffff'
            try { $code = Get-ExitCodeHex -Code $proc.ExitCode } catch { }
            & $say "S1_EXITED_BEFORE_CLOSE at=$runSec exit=$code"
            & $say 'S1_END'
            Write-Session1Line -Path $OutFile -Text 'S1_EXIT_0'
            return
        }
        if ($stalled) {
            & $say ("S1_STALLED at={0} cpu={1}" -f $runSec, $stallCpu.ToString('0.000', [Globalization.CultureInfo]::InvariantCulture))
            Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
            & $say 'S1_KILLED'
            & $say 'S1_END'
            Write-Session1Line -Path $OutFile -Text 'S1_EXIT_0'
            return
        }
        # 5. 关窗前一刻的截屏（主色算法与判据的出处见 screen-grab.ps1 的文件头）。
        if ($display) {
            $g = Invoke-GrabStep -PwshExe $pwshExe -GrabScript $job.GrabScript -LogFile $grabLog `
                -GrabArgs @('-Display', $display, '-Name', "$($job.GrabPrefix)-picture")
            if ($g.Ok) {
                $dst = Join-Path $job.RunDir 'picture.png'
                Copy-Item -LiteralPath $g.File -Destination $dst -Force
                & $say ("S1_PICTURE top=({0},{1},{2}) share={3} near24={4} file={5}" -f $g.R, $g.G, $g.B,
                    $g.Share.ToString('0.0000', [Globalization.CultureInfo]::InvariantCulture),
                    $g.Near24.ToString('0.0000', [Globalization.CultureInfo]::InvariantCulture), $dst)
            } else {
                & $say "S1_NO_PICTURE $($g.Note)"
            }
        } else {
            & $say 'S1_NO_PICTURE no attached display in session 1'
        }
        # 6. 按进程号取主窗口并发 WM_CLOSE。Process.MainWindowHandle 是进程的可见顶层主窗口，
        #    CloseMainWindow 就是对它发 WM_CLOSE：程序按缺省处理销毁窗口，消息循环收到 WM_QUIT
        #    后以 0 退出。Refresh 之后才读到窗口出现之后的句柄与标题。
        $title = ''
        $hwnd = 0
        $closed = $false
        $p2 = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
        if ($null -ne $p2) {
            $p2.Refresh()
            $hwnd = [int64]$p2.MainWindowHandle
            $title = "$($p2.MainWindowTitle)"
            if ($hwnd -ne 0 -and $p2.CloseMainWindow()) { $closed = $true }
        }
        if ($closed) {
            & $say ("S1_CLOSE hwnd=0x{0:X8} title={1}" -f $hwnd, $title)
        } else {
            & $say "S1_NO_WINDOW pid=$($proc.Id)"
        }
        # 7. 等 CloseWaitSec 秒取退出码。截屏期间就退出的程序按"关窗之前自己退出"记。
        $closeSw = [Diagnostics.Stopwatch]::StartNew()
        while ($closeSw.Elapsed.TotalSeconds -lt $job.CloseWaitSec) {
            if ($proc.HasExited) { break }
            Start-Sleep -Milliseconds 200
        }
        if ($proc.HasExited -and -not $closed) {
            $code = '0xffffffff'
            try { $code = Get-ExitCodeHex -Code $proc.ExitCode } catch { }
            & $say ("S1_EXITED_BEFORE_CLOSE at={0} exit={1}" -f [int]$sw.Elapsed.TotalSeconds, $code)
            & $say 'S1_END'
            Write-Session1Line -Path $OutFile -Text 'S1_EXIT_0'
            return
        }
        if ($proc.HasExited) {
            $code = '0xffffffff'
            try { $code = Get-ExitCodeHex -Code $proc.ExitCode } catch { }
            & $say ("S1_EXITED_AFTER_CLOSE sec={0} exit={1}" -f [int]$closeSw.Elapsed.TotalSeconds, $code)
        } else {
            & $say ("S1_STILL_RUNNING_AFTER_CLOSE sec={0}" -f $job.CloseWaitSec)
            Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
            & $say 'S1_KILLED'
        }
        & $say ("S1_ELAPSED run=$runSec close=$([int]$closeSw.Elapsed.TotalSeconds) total=$([int]((Get-Date) - $start).TotalSeconds)")
        & $say 'S1_END'
        Write-Session1Line -Path $OutFile -Text 'S1_EXIT_0'
    } catch {
        & $say ("S1_ERROR " + ($_.Exception.Message -replace "`r?`n", ' '))
        if ($null -ne $proc) {
            try { if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue; & $say 'S1_KILLED' } } catch { }
        }
        & $say 'S1_END'
        Write-Session1Line -Path $OutFile -Text 'S1_EXIT_1'
    }
}

# ---- run：会话 1 一侧的 Godot 任务（同一份脚本的 -Session1Godot 模式） ----

# 会话 1 的 Godot 任务文件（json）的字段：Exe、ExeArgs、WorkDir、Timeout、StdOut、StdErr、Env、GpuLuid。
# GpuLuid 不为空时，起进程之前按 Godot 的同一个调用列出适配器（Get-DxgiEnumLuids），把本 GPU 的序号
# 写进 ExeArgs 的 --gpu-index，并写一行 S1_GPU；求不出序号时 ExeArgs 不改（不带 --gpu-index，Godot
# 按设备类型自己挑），S1_GPU 行写 index=-1 与原因。
# 与样例不同：Godot 不等 Seconds 秒、不截屏、不发 WM_CLOSE，它按场景脚本的结论自己退出。
# 标准输出与标准错误重定向进证据目录：判定要看场景打的 RKD12-GODOT 行与设备横幅行，
# 这两类行都在标准输出里（--log-file 那份同样写，两处都读）。
# 输出文件逐行写成 S1_ 开头的行，字段见 Read-Session1Godot。
function Invoke-Session1GodotJob {
    param([string]$JobPath, [string]$OutFile)
    $say = { param([string]$t) Write-Session1Line -Path $OutFile -Text $t }
    if (Test-Path -LiteralPath $OutFile) { Remove-Item -LiteralPath $OutFile -Force }
    $proc = $null
    try {
        $job = Get-Content -LiteralPath $JobPath -Raw -Encoding utf8 | ConvertFrom-Json
        & $say ("S1_START " + (Get-Date -Format 'HH:mm:ss.fff'))
        foreach ($e in @($job.Env)) {
            if (-not "$e") { continue }
            $pair = "$e" -split '=', 2
            Set-Item -Path "env:$($pair[0])" -Value $pair[1]
        }
        $exeArgs = [string]$job.ExeArgs
        $gpuLuid = ''
        if ($job.PSObject.Properties['GpuLuid']) { $gpuLuid = [string]$job.GpuLuid }
        if ($gpuLuid) {
            $en = Get-DxgiEnumLuids
            $idx = Get-D3d12GodotEnumIndex -Luid $gpuLuid -EnumLuids $en.Luids
            $why = ''
            if ($en.Error) { $why = " error=$($en.Error)" }
            elseif ($idx -lt 0) { $why = ' error=the LUID is not in the list' }
            & $say ("S1_GPU luid={0} via={1} list={2} index={3}{4}" -f $gpuLuid, $(if ($en.Via) { $en.Via } else { 'none' }),
                $(if ($en.Luids.Count) { $en.Luids -join ',' } else { 'none' }), $idx, $why)
            if ($idx -ge 0) { $exeArgs = Set-D3d12GodotGpuIndexArg -ExeArgs $exeArgs -Index $idx }
        }
        $argList = @()
        if ($exeArgs) { $argList = @($exeArgs) }
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $proc = Start-Process -FilePath $job.Exe -ArgumentList $argList -WorkingDirectory $job.WorkDir `
            -RedirectStandardOutput $job.StdOut -RedirectStandardError $job.StdErr -PassThru
        & $say "S1_PID $($proc.Id)"
        $killed = $false
        while (-not $proc.HasExited) {
            if ($sw.Elapsed.TotalSeconds -ge $job.Timeout) {
                $killed = $true
                Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
                break
            }
            Start-Sleep -Milliseconds 200
        }
        $code = '0xffffffff'
        if (-not $killed) {
            try { $null = $proc.WaitForExit(5000) } catch { }
            try { $proc.Refresh() } catch { }
            try { $code = Get-ExitCodeHex -Code $proc.ExitCode } catch { }
        }
        & $say ("S1_GODOT pid={0} exit={1} waited={2} killed={3} stdout={4} stderr={5}" -f `
            $proc.Id, $code, [int]$sw.Elapsed.TotalSeconds, $(if ($killed) { 1 } else { 0 }), $job.StdOut, $job.StdErr)
        & $say 'S1_END'
        Write-Session1Line -Path $OutFile -Text 'S1_EXIT_0'
    } catch {
        & $say ("S1_ERROR " + ($_.Exception.Message -replace "`r?`n", ' '))
        if ($null -ne $proc) {
            try { if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue; & $say 'S1_KILLED' } } catch { }
        }
        & $say 'S1_END'
        Write-Session1Line -Path $OutFile -Text 'S1_EXIT_1'
    }
}

# 会话 1 的 Godot 输出（纯函数）：S1_START、S1_PID、S1_GODOT、S1_ERROR、S1_END。
# S1_GODOT 一行写完进程号、退出码、等了几秒、是否被结束，以及两份重定向文件的路径。
# 没出现的字段取缺省值；Ended 为假表示会话 1 一侧没走完。
function Read-Session1Godot {
    param([string[]]$Lines)
    $r = [pscustomobject]@{
        Pid = 0; ExitCode = '0xffffffff'; Waited = 0; Killed = $false
        StdOut = ''; StdErr = ''; Error = ''; Ended = $false
        GpuIndex = -1; GpuVia = ''; GpuList = ''; GpuError = ''
    }
    foreach ($l in @($Lines)) {
        if ($null -eq $l) { continue }
        if ($l -match '^S1_GPU luid=\S+ via=(\S+) list=(\S+) index=(-?\d+)(?: error=(.*))?$') {
            $r.GpuVia = $Matches[1]; $r.GpuList = $Matches[2]; $r.GpuIndex = [int]$Matches[3]
            if ($Matches[4]) { $r.GpuError = $Matches[4].Trim() }
            continue
        }
        if ($l -match '^S1_GODOT pid=(\d+) exit=(\S+) waited=(\d+) killed=([01]) stdout=(.*?) stderr=(.*)$') {
            $r.Pid = [int]$Matches[1]; $r.ExitCode = $Matches[2]; $r.Waited = [int]$Matches[3]
            $r.Killed = ($Matches[4] -eq '1'); $r.StdOut = $Matches[5].Trim(); $r.StdErr = $Matches[6].Trim()
        }
        elseif ($l -match '^S1_PID (\d+)') { $r.Pid = [int]$Matches[1] }
        elseif ($l -match '^S1_ERROR (.*)$') { $r.Error = $Matches[1].Trim() }
        elseif ($l -match '^S1_END') { $r.Ended = $true }
    }
    $r
}

# ---- prepare：把产物目录拷到工作位置并核对 ----

# 每个样例一项：<PkgDir>\<名字>\ 是构建产物，<AppsDir>\<名字>\ 是运行位置。核对五件事：
#   - exe 在（路径与清单一致）；
#   - Needs 里的文件在（运行时读的 .cso 与模型 .bin）；
#   - d3dcompiler_47.dll 在（样例链接了 d3dcompiler.lib，按架构带一份可再分发的运行时）；
#   - 目录里没有 d3d12.dll、d3d12core.dll、dxgi.dll（同目录的那份会顶替系统运行时）；
#   - 清单写了 LocalChange 的项，<PkgDir>\SOURCE.txt 的 local changes 一行记着这处改动与本项。
#     两个光追样例由驱动包带上板（<包根>\d12-samples\，tools\d12apps\pack-d12-samples.ps1 拷入），
#     板上另放的产物目录不随出包更新，旧构建在这里被拦下。
# OK 行写 exe 的 SHA256。
# 核对源目录之后才拷，坏包不覆盖工作位置上好的那份。产物目录里没有这一项时记 skip：
# 构建在缺模型文件时跳过该样例，不是准备失败。
# Godot 的两项：运行时同样从 <PkgDir>\godot\ 来，工程从本脚本旁的 d12-godot\ 来，两者放同一个
# <AppsDir>\godot\（--path 指那里）。核对：exe 在；工程三件在；目录里没有顶替系统运行时或
# 自带另一份 D3D12 的 DLL（D3D12Core.dll 会让 Godot 走 Agility，测的就不是系统运行时）。
function Invoke-BoardPrepare {
    param([string]$AppsDir, [string]$PkgDir, [string]$Name)
    $apps = Get-D3d12AppCatalog
    $items = @($apps)
    if ($Name) {
        $items = @($apps | Where-Object { $_.Name -ieq $Name })
        if (-not $items.Count) { throw "unknown program '$Name'; valid names: $($apps.Name -join ', ')" }
    }
    $failed = 0
    $godotPrepared = $false
    if (-not (Test-Path -LiteralPath $PkgDir)) {
        Write-PrepLine 'package' 'fail' "$PkgDir not found; copy the build package there first (each sample in its own subdirectory)"
        exit 1
    }
    if (-not (Test-Path -LiteralPath $AppsDir)) { New-Item -ItemType Directory -Force $AppsDir | Out-Null }
    # 产物目录的 SOURCE.txt：清单写了 LocalChange 的项按它核对构建（Get-D3d12SampleSourceProblem）。
    $sourcePath = Join-Path $PkgDir 'SOURCE.txt'
    $sourceLines = $null
    if (Test-Path -LiteralPath $sourcePath -PathType Leaf) { $sourceLines = [string[]][IO.File]::ReadAllLines($sourcePath) }
    foreach ($a in $items) {
        if ($a.Kind -eq 'godot') {
            $src = Join-Path $PkgDir 'godot'
            $projSrc = Join-Path $PSScriptRoot 'd12-godot'
            if (-not (Test-Path -LiteralPath $src)) {
                Write-PrepLine $a.Name 'skip' "not in the package ($src missing); copy the Godot runtime there first"
                continue
            }
            if (-not $godotPrepared) {
                $exe = Join-Path $src $a.ExeLeaf
                if (-not (Test-Path -LiteralPath $exe)) {
                    Write-PrepLine $a.Name 'fail' "missing $($a.ExeLeaf) in $src (both Godot entries run it with --rendering-method)"
                    $failed++
                    continue
                }
                $lack = @(foreach ($f in 'project.godot', 'main.tscn', 'main.gd') {
                        if (-not (Test-Path -LiteralPath (Join-Path $projSrc $f))) { $f }
                    })
                if ($lack.Count) {
                    Write-PrepLine $a.Name 'fail' "missing $($lack -join ', ') in $projSrc; the board scripts package must ship tools\board\d12-godot\ with this script"
                    $failed++
                    continue
                }
                $shadow = @(Get-ShadowDllNames -FileNames @(Get-ChildItem -LiteralPath $src -File | ForEach-Object { $_.Name }))
                if ($shadow.Count) {
                    Write-PrepLine $a.Name 'fail' "$src contains $($shadow -join ', '): the copy in the program directory would shadow the system runtime; remove them from the package"
                    $failed++
                    continue
                }
                $dst = Join-Path $AppsDir 'godot'
                # 目标已存在时先删：Copy-Item 把目录拷进已存在的目录会多套一层。
                if (Test-Path -LiteralPath $dst) { Remove-Item -LiteralPath $dst -Recurse -Force }
                Copy-Item -LiteralPath $src -Destination $dst -Recurse -Force
                foreach ($f in 'project.godot', 'main.tscn', 'main.gd') {
                    Copy-Item -LiteralPath (Join-Path $projSrc $f) -Destination $dst -Force
                }
                $godotPrepared = $true
                Write-PrepLine $a.Name 'ok' "copied to $dst (the runtime from $src, the project from $projSrc)"
            } else {
                Write-PrepLine $a.Name 'ok' "already in $(Join-Path $AppsDir 'godot') (both Godot entries share it)"
            }
            continue
        }
        $src = Join-Path $PkgDir $a.Name
        if (-not (Test-Path -LiteralPath $src)) {
            Write-PrepLine $a.Name 'skip' "not in the package ($src missing); the build skipped this sample"
            continue
        }
        $exe = Join-Path $src $a.ExeLeaf
        if (-not (Test-Path -LiteralPath $exe)) {
            Write-PrepLine $a.Name 'fail' "missing $($a.ExeLeaf) in $src"
            $failed++
            continue
        }
        $missing = @(Get-MissingNames -Needs $a.Needs -Dir $src)
        if ($missing.Count) {
            Write-PrepLine $a.Name 'fail' "missing $($missing -join ', ') in $src (the build copies what the sample reads at run time)"
            $failed++
            continue
        }
        if (-not (Test-Path -LiteralPath (Join-Path $src 'd3dcompiler_47.dll'))) {
            Write-PrepLine $a.Name 'fail' "missing d3dcompiler_47.dll in $src (the sample links d3dcompiler.lib; the build copies the arch-specific redistributable)"
            $failed++
            continue
        }
        $shadow = @(Get-ShadowDllNames -FileNames @(Get-ChildItem -LiteralPath $src -File | ForEach-Object { $_.Name }))
        if ($shadow.Count) {
            Write-PrepLine $a.Name 'fail' "$src contains $($shadow -join ', '): the copy in the program directory would shadow the system runtime; remove them from the package"
            $failed++
            continue
        }
        $why = Get-D3d12SampleSourceProblem -SourceLines $sourceLines -Name $a.Name -Change $a.LocalChange
        if ($why) {
            Write-PrepLine $a.Name 'fail' "$why [$sourcePath]"
            $failed++
            continue
        }
        $dst = Join-Path $AppsDir $a.Name
        # 目标已存在时先删：Copy-Item 把目录拷进已存在的目录会多套一层。
        if (Test-Path -LiteralPath $dst) { Remove-Item -LiteralPath $dst -Recurse -Force }
        Copy-Item -LiteralPath $src -Destination $dst -Recurse -Force
        # exe 的 SHA256 与出包日志 pack-d12-samples.txt 的 PACK 行比对，可确认板上跑的是哪一次构建。
        $sha = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()
        $built = if ($a.LocalChange) { "; SOURCE.txt records $($a.LocalChange)" } else { '' }
        Write-PrepLine $a.Name 'ok' "copied to $dst ($($a.Needs.Count) run-time file(s) and d3dcompiler_47.dll checked; $($a.ExeLeaf) sha256 $sha$built)"
    }
    # 产物目录的 SOURCE.txt 与 LICENSE 一起放到工作位置：许可证与构建来源随程序目录走。
    foreach ($f in @('SOURCE.txt', 'LICENSE')) {
        $s = Join-Path $PkgDir $f
        if (Test-Path -LiteralPath $s) {
            Copy-Item -LiteralPath $s -Destination (Join-Path $AppsDir $f) -Force
            Write-PrepLine $f 'ok' "copied to $AppsDir"
        } else {
            Write-PrepLine $f 'skip' "not in the package ($s missing)"
        }
    }
    if ($failed) { exit 1 }
}

# ---- run：会话 0 一侧，建计划任务、收证据、判定 ----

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
function Invoke-BoardRun {
    param([string]$AppsDir, [string]$Name, [int]$Seconds, [int]$CloseWaitSec, [bool]$Trace,
        [string[]]$EnvItems = @(), [string]$OutDir, [string]$KernelLog, [string]$UmdLogDir, [string]$GrabScript)
    $apps = Get-D3d12AppCatalog
    $app = $apps | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1
    if ($null -eq $app) { throw "unknown program '$Name'; valid names: $($apps.Name -join ', ')" }
    $runSeconds = if ($Seconds -gt 0) { $Seconds } else { $app.Seconds }
    $appDir = Join-Path $AppsDir $app.Name
    $exe = Join-Path $appDir $app.ExeLeaf
    $consoleUser = Get-BoardConsoleUser
    if (-not $consoleUser) {
        "APP $($app.Name) RESULT info no console user (Win32_ComputerSystem.UserName empty): the interactive session 1 needs a user logged on at the board console"
        return
    }
    if (-not (Test-Path -LiteralPath $exe)) {
        "APP $($app.Name) RESULT info $exe not found; run prepare first (it copies the package into $AppsDir)"
        return
    }
    $missing = @(Get-MissingNames -Needs $app.Needs -Dir $appDir)
    if ($missing.Count) {
        "APP $($app.Name) RESULT info missing $($missing -join ', ') in $appDir; run prepare and check the package"
        return
    }
    $shadow = @(Get-ShadowDllNames -FileNames @(Get-ChildItem -LiteralPath $appDir -File | ForEach-Object { $_.Name }))
    if ($shadow.Count) {
        "APP $($app.Name) RESULT fail $appDir contains $($shadow -join ', '): the copy in the program directory would shadow the system runtime, so the run would not test this driver"
        return
    }
    if ($app.Reserve) { "NOTE: this program is on the reservation list (see the picture from list); judge the picture from Linkr screenshots as well" }
    if (-not (Test-Path -LiteralPath $GrabScript)) {
        "APP $($app.Name) RESULT info $GrabScript not found; the screenshot and the picture check need screen-grab.ps1 next to this script"
        return
    }

    $stamp = Get-Date -Format 'HHmmss'
    $runDir = Join-Path $OutDir "$($app.Name)-$stamp"
    New-Item -ItemType Directory -Force $runDir | Out-Null
    "=== $($app.Name) ($($app.Arch)) : kind=$($app.Kind) seconds=${runSeconds}s close_wait=${CloseWaitSec}s trace=$Trace"
    "picture: $($app.Picture)"
    "exe: $exe"

    $jobFile = Join-Path $runDir 'session1-job.json'
    $s1Out = Join-Path $runDir 'session1.txt'
    $job = [pscustomobject]@{
        Exe = $exe; ExeArgs = [string]$app.Args; WorkDir = $appDir
        Seconds = $runSeconds; CloseWaitSec = $CloseWaitSec
        GrabScript = $GrabScript; GrabPrefix = "$($app.Name)-$stamp"; RunDir = $runDir
        Env = [string[]]@(Get-D3d12AppEnv -Trace $Trace)
        UserEnv = [string[]]$EnvItems
    }
    $job | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $jobFile -Encoding utf8

    $kmdBeforeBytes = Read-KernelLogBytes $KernelLog
    $from = Get-KernelLogLineCount $kmdBeforeBytes
    $t0 = Get-Date
    "start $($t0.ToString('HH:mm:ss.fff')) kmd_line $from out_dir $runDir"
    $argsText = if ($app.Args) { " " + $app.Args } else { '' }
    "cmd: `"$($app.ExeLeaf)`"$argsText with $((Get-D3d12AppEnv -Trace $Trace) -join ' ')"

    $scriptPath = $PSCommandPath
    if (-not $scriptPath) { $scriptPath = $MyInvocation.MyCommand.Path }
    $pwshExe = Get-PwshExe
    $taskName = "rock5t-d12apps-$stamp"
    $inner = @('-NoProfile', '-WindowStyle', 'Hidden', '-File', "`"$scriptPath`"",
        '-Session1Job', "`"$jobFile`"", '-Session1Out', "`"$s1Out`"")
    $innerText = $inner -join ' '
    $runErr = ''
    $lastTaskResult = $null
    $registered = $false
    $startWait = 45
    $waitTotal = $runSeconds + $CloseWaitSec + 150
    $done = $false
    try {
        $action = New-ScheduledTaskAction -Execute $pwshExe -Argument $innerText -WorkingDirectory $runDir
        $principal = New-Session1Principal -UserId $consoleUser -Limited -Reason 'third-party app: runs unelevated the way the console user starts it; the child writes only under C:\rock5t\tmp, the kernel log is read by the session 0 parent'
        # ExecutionTimeLimit 比等的时间多 60 秒：到时先由脚本结束；脚本结束时计划任务自身的
        # 超时限制随后终止进程。
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
            -ExecutionTimeLimit (New-TimeSpan -Seconds ($waitTotal + 60))
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName
        $sw = [Diagnostics.Stopwatch]::StartNew()
        # 先等它进 Running：计划任务从注册到真正起进程可能要十几秒（交互会话的冷启动）。
        $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt $startWait) {
            Start-Sleep -Milliseconds 200
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        }
        if ($st -ne 'Running') {
            "the session 1 task did not start within ${startWait}s (state '$st'); check the task name and the console user"
        } else {
            # 再等它写完 S1_END：会话 1 的每一步都会落盘，末行 S1_END 表示它走完了。
            while ($sw.Elapsed.TotalSeconds -lt $waitTotal) {
                if (Test-Path -LiteralPath $s1Out) {
                    try { $done = (([IO.File]::ReadAllText($s1Out)) -match 'S1_END') } catch { $done = $false }
                }
                if ($done) { break }
                Start-Sleep -Milliseconds 500
            }
            if (-not $done) {
                "TIME LIMIT ${waitTotal}s -> stopping the task"
                Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
                Start-Sleep -Seconds 3
                $leaf = [IO.Path]::GetFileNameWithoutExtension($app.ExeLeaf)
                if (Get-Process -Name $leaf -ErrorAction SilentlyContinue) {
                    Stop-Process -Name $leaf -Force -ErrorAction SilentlyContinue
                    "still running after Stop-ScheduledTask -> Stop-Process -Force $leaf"
                }
            }
        }
        $stNow = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        if ($stNow -ne 'Running') {
            try { $lastTaskResult = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
        }
        "task state $stNow"
    } catch {
        $runErr = $_.Exception.Message
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { }
        }
    }

    # 会话 1 的输出：每个字段一行，见 Read-Session1Result。
    $s1Lines = @()
    if (Test-Path -LiteralPath $s1Out) { $s1Lines = @(Get-Content -LiteralPath $s1Out -Encoding utf8 | ForEach-Object { "$_" }) }
    $s1 = Read-Session1Result -Lines $s1Lines
    foreach ($l in $s1Lines) {
        if ($l -match '^S1_EXIT_') { continue }
        if ($l.Length -gt 300) { $l = $l.Substring(0, 300) }
        "  s1: $l"
    }
    if (-not $s1.Ended) { "  s1: the task wrote no S1_END line (see the session 1 output at $s1Out)" }
    if ($runErr) { "task error: $runErr" }
    if ($null -ne $lastTaskResult) { ('task last result 0x{0:X8}' -f [uint32]$lastTaskResult) }

    # 用户态驱动日志：文件名带进程号，逐行只留判定要看的行（Test-D3d12UmdLine）。
    $umdLines = @()
    $umdTotal = 0
    if ($s1.Pid -gt 0) {
        $umdPath = Join-Path $UmdLogDir "d3d12umd-$($s1.Pid).log"
        if (Test-Path -LiteralPath $umdPath) {
            $kept = [Collections.Generic.List[string]]::new()
            $fs = [IO.File]::Open($umdPath, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
            $sr = $null
            try {
                $sr = [IO.StreamReader]::new($fs, [Text.UTF8Encoding]::new($false), $true)
                while ($null -ne ($line = $sr.ReadLine())) {
                    $umdTotal++
                    if (Test-D3d12UmdLine -Line $line) { $kept.Add($line) }
                }
            } finally {
                if ($sr) { $sr.Dispose() } else { $fs.Dispose() }
            }
            $umdLines = [string[]]$kept.ToArray()
            Copy-Item -LiteralPath $umdPath (Join-Path $runDir (Split-Path -Leaf $umdPath)) -Force
            "umd: $umdPath ($umdTotal lines, $($umdLines.Count) kept for the verdict)"
        } else {
            "umd: $umdPath not found; the process never opened the D3D12 adapter (or the log directory $UmdLogDir does not exist)"
        }
    } else {
        'umd: no process id from session 1, so no UMD log to read'
    }
    foreach ($l in @($umdLines | Select-Object -First 8)) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  umd: $l"
    }

    # 应用程序事件日志：运行窗口里的 1000/1001，渲染成单行文本再交判定。
    $eventLines = @()
    try {
        $ev = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000, 1001; StartTime = $t0.AddSeconds(-5) } -ErrorAction SilentlyContinue)
        foreach ($e in $ev) {
            $props = [string[]]@($e.Properties | ForEach-Object { "$($_.Value)" })
            $eventLines += Format-AppCrashEvent -Id $e.Id -Time $e.TimeCreated.ToString('HH:mm:ss') -Message $e.Message -Properties $props
        }
    } catch { }
    foreach ($l in @($eventLines | Select-Object -First 5)) {
        if ($l.Length -gt 400) { $l = $l.Substring(0, 400) }
        "  event: $l"
    }
    if (-not $eventLines.Count) { '  event: none (no 1000/1001 in the Application log during the run window)' }

    # 内核日志：运行期间新增的段落。按字节偏移取：运行期间文件可能轮转成 .log.1。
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
    $eLines = @(Select-KernelErrorLines -KernelLines $seg)
    $fLines = @(Select-KernelFaultLines -KernelLines $seg)
    "kmd: segment $(@($seg).Count) lines, E=$($eLines.Count), faults/tdr=$($fLines.Count)"
    foreach ($l in @($fLines | Select-Object -First 5)) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  kmd: $l"
    }

    $windowNote = $s1.Error
    if (-not $s1.Ended) {
        $windowNote = (@($windowNote, 'the session 1 task wrote no S1_END line') | Where-Object { $_ }) -join '; '
    }
    $v = Get-D3d12AppVerdict -UmdLines $umdLines -EventLines $eventLines -KernelLines $seg `
        -ProcessName $app.ExeLeaf -Seconds $runSeconds -RunSeconds $s1.RunSeconds `
        -ExitedBeforeClose $s1.ExitedBeforeClose -ClosedByUs $s1.ClosedByUs -WindowNote $windowNote `
        -ExitedAfterClose $s1.ExitedAfterClose -CloseWaitSec $CloseWaitSec -ExitAfterCloseSec $s1.ExitAfterCloseSec `
        -Stalled $s1.Stalled -ExitCode $s1.ExitCode -Picture $s1.Picture -Desktop $s1.DesktopTop
    # 帧时间读数：S1_TITLE 汇总成一行，放在判定行之前；它只是读数，不参与 RESULT 的判定。
    Get-D3d12FrameStats -TitleLines $s1.Titles -WarmupSec 5 -Name $app.Name
    "APP $($app.Name) RESULT $($v.Result) $($v.Reason)"
}

# ---- run：会话 0 一侧的 Godot 一项（求序号、建计划任务、收证据、判定） ----

# 与 Invoke-BoardRun 的差别：不等 Seconds 秒、不截屏、不发 WM_CLOSE，程序按场景脚本的结论自己
# 退出；证据是项目的标准输出、标准错误与 --log-file 三份输出加本进程的用户态日志。计划任务的
# 建法与等法与 Invoke-BoardRun 相同（一次性交互动作、轮询 S1_END、到时限先停任务再结束进程）。
function Invoke-BoardGodotRun {
    param([string]$AppsDir, [string]$Name, [int]$TimeoutSec, [bool]$Trace, [string]$OutDir,
        [string]$UmdLogDir, [int]$GpuIndex, [string]$ProbePath, [string]$DriversRoot, [string]$ExpectDevice)
    $apps = Get-D3d12AppCatalog
    $app = $apps | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1
    if ($null -eq $app) { throw "unknown program '$Name'; valid names: $($apps.Name -join ', ')" }
    $timeout = if ($TimeoutSec -gt 0) { $TimeoutSec } else { $app.Seconds }
    $projectDir = Join-Path $AppsDir 'godot'
    $exe = Join-Path $projectDir $app.ExeLeaf
    $consoleUser = Get-BoardConsoleUser
    if (-not $consoleUser) {
        "APP $($app.Name) RESULT info no console user (Win32_ComputerSystem.UserName empty): the interactive session 1 needs a user logged on at the board console"
        return
    }
    if (-not (Test-Path -LiteralPath $exe)) {
        "APP $($app.Name) RESULT info $exe not found; run prepare first (it copies the Godot runtime and the project into $projectDir)"
        return
    }
    if (-not (Test-Path -LiteralPath (Join-Path $projectDir 'project.godot'))) {
        "APP $($app.Name) RESULT info project.godot is not in $projectDir; run prepare first (it copies the project from tools\board\d12-godot)"
        return
    }
    $shadow = @(Get-ShadowDllNames -FileNames @(Get-ChildItem -LiteralPath $projectDir -File | ForEach-Object { $_.Name }))
    if ($shadow.Count) {
        "APP $($app.Name) RESULT fail $projectDir contains $($shadow -join ', '): the copy next to the program would shadow the system runtime, so the run would not test this driver"
        return
    }

    # 交给 Godot 的 --gpu-index，按次序取：
    #   1. -GpuIndex >= 0：原样使用（via=param），不运行探针；
    #   2. 探针给出本 GPU 的 LUID：会话 1 一侧按 Godot 的同一个 DXGI 调用求序号（via=luid）；
    #   3. 都没有：不给 --gpu-index（via=auto），Godot 按设备类型自己挑，判定只认横幅里的设备名。
    # 不用探针的 D12P-ADAPTER 次序，也不用固定的数：两者都不是 Godot 自己的表里的序号。
    $gpu = [pscustomobject]@{ Ok = $false; Index = -1; Luid = ''; Error = 'no probe found' }
    $via = 'auto'
    if ($GpuIndex -ge 0) {
        $via = 'param'
        $gpu.Error = ''
    } elseif (-not $ProbePath) {
        $ver = Get-InstalledDriverVersion
        $cands = @(Get-D3d12ProbeCandidates -DriversRoot $DriversRoot -DriverVersion $ver.Version -ScriptDir $PSScriptRoot)
        foreach ($c in $cands) {
            if (Test-Path -LiteralPath $c -PathType Leaf) { $ProbePath = $c; break }
        }
        if (-not $ProbePath) {
            $note = if ($ver.Version) { '' } else { "; installed package: $($ver.Note)" }
            "godot: d3d12probe.exe not found, tried: $($cands -join ', ')$note; no --gpu-index (Godot picks the adapter)"
        }
    }
    if ($via -eq 'auto' -and $ProbePath) {
        if (-not (Test-Path -LiteralPath $ProbePath)) {
            "godot: $ProbePath not found; no --gpu-index (Godot picks the adapter)"
        } else {
            # -caps 只需要枚举适配器，但探针的其余动作要 D3D12 打开；因此给子进程设 RK_D3D12=1。
            $old = $env:RK_D3D12
            $env:RK_D3D12 = '1'
            try {
                $probeLines = @(& $ProbePath '-caps' 2>&1 | ForEach-Object { "$_" })
            } catch {
                $probeLines = @()
            } finally {
                if ($null -eq $old) { Remove-Item Env:RK_D3D12 -ErrorAction SilentlyContinue } else { $env:RK_D3D12 = $old }
            }
            $gpu = Get-D3d12GodotGpuIndex -ProbeLines $probeLines
            if ($gpu.Ok) { $via = 'luid' } else { "godot: the probe gave no LUID for this GPU ($($gpu.Error)); no --gpu-index (Godot picks the adapter)" }
        }
    }
    # 运行前只有 -GpuIndex 给定的序号；按 LUID 求的序号在会话 1 里求出后才有。
    $gpuIndex = if ($via -eq 'param') { $GpuIndex } else { -1 }

    $stamp = Get-Date -Format 'HHmmss'
    $runDir = Join-Path $OutDir "$($app.Name)-$stamp"
    New-Item -ItemType Directory -Force $runDir | Out-Null
    $logFile = Join-Path $runDir 'godot.log'
    $stdOut = Join-Path $runDir 'stdout.txt'
    $stdErr = Join-Path $runDir 'stderr.txt'
    $godotArgs = Get-D3d12GodotArgs -Method $app.Method -ProjectDir $projectDir -LogFile $logFile -GpuIndex $gpuIndex
    "=== $($app.Name) ($($app.Arch)) : kind=godot method=$($app.Method) renderer=$($app.Renderer) timeout=${timeout}s trace=$Trace"
    "picture: $($app.Picture)"
    "exe: $exe"
    # 运行前这一行不写探针的次序，免得被当成 Godot 的序号；实际交给 Godot 的序号见运行之后的 gpu: used 行。
    switch ($via) {
        'param' { "gpu: index=$gpuIndex via=param expect=$ExpectDevice (-GpuIndex given)" }
        'luid' { "gpu: index=pending via=luid luid=$($gpu.Luid) expect=$ExpectDevice (resolved in session 1 with Godot's own DXGI enumeration)" }
        default { "gpu: index=auto via=auto expect=$ExpectDevice (no LUID; Godot picks the adapter by device type, the verdict checks the banner device name)" }
    }
    "cmd: `"$($app.ExeLeaf)`" $godotArgs with $((Get-D3d12AppEnv -Trace $Trace) -join ' ')"

    $jobFile = Join-Path $runDir 'session1-godot.json'
    $s1Out = Join-Path $runDir 'session1.txt'
    $job = [pscustomobject]@{
        Exe = $exe; ExeArgs = [string]$godotArgs; WorkDir = $projectDir
        Timeout = $timeout; StdOut = $stdOut; StdErr = $stdErr
        Env = [string[]]@(Get-D3d12AppEnv -Trace $Trace)
        GpuLuid = [string]$(if ($gpu.Ok) { $gpu.Luid } else { '' })
    }
    $job | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $jobFile -Encoding utf8

    $t0 = Get-Date
    "start $($t0.ToString('HH:mm:ss.fff')) out_dir $runDir"
    $scriptPath = $PSCommandPath
    if (-not $scriptPath) { $scriptPath = $MyInvocation.MyCommand.Path }
    $pwshExe = Get-PwshExe
    $taskName = "rock5t-d12godot-$stamp"
    $inner = @('-NoProfile', '-WindowStyle', 'Hidden', '-File', "`"$scriptPath`"",
        '-Session1Godot', '-Session1Job', "`"$jobFile`"", '-Session1Out', "`"$s1Out`"")
    $innerText = $inner -join ' '
    $startWait = 45
    $waitTotal = $timeout + 150
    $registered = $false
    $runErr = ''
    $lastTaskResult = $null
    $done = $false
    try {
        $action = New-ScheduledTaskAction -Execute $pwshExe -Argument $innerText -WorkingDirectory $runDir
        $principal = New-Session1Principal -UserId $consoleUser -Limited -Reason 'third-party app: runs unelevated the way the console user starts it; the child writes only under C:\rock5t\tmp, the kernel log is read by the session 0 parent'
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
            -ExecutionTimeLimit (New-TimeSpan -Seconds ($waitTotal + 60))
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt $startWait) {
            Start-Sleep -Milliseconds 200
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        }
        if ($st -ne 'Running') {
            "the session 1 task did not start within ${startWait}s (state '$st'); check the task name and the console user"
        } else {
            while ($sw.Elapsed.TotalSeconds -lt $waitTotal) {
                if (Test-Path -LiteralPath $s1Out) {
                    try { $done = (([IO.File]::ReadAllText($s1Out)) -match 'S1_END') } catch { $done = $false }
                }
                if ($done) { break }
                Start-Sleep -Milliseconds 500
            }
            if (-not $done) {
                "TIME LIMIT ${waitTotal}s -> stopping the task"
                Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
                Start-Sleep -Seconds 3
                $leaf = [IO.Path]::GetFileNameWithoutExtension($app.ExeLeaf)
                if (Get-Process -Name $leaf -ErrorAction SilentlyContinue) {
                    Stop-Process -Name $leaf -Force -ErrorAction SilentlyContinue
                    "still running after Stop-ScheduledTask -> Stop-Process -Force $leaf"
                }
            }
        }
        $stNow = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        if ($stNow -ne 'Running') {
            try { $lastTaskResult = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
        }
        "task state $stNow"
    } catch {
        $runErr = $_.Exception.Message
    } finally {
        if ($registered) {
            try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { }
        }
    }

    $s1Lines = @()
    if (Test-Path -LiteralPath $s1Out) { $s1Lines = @(Get-Content -LiteralPath $s1Out -Encoding utf8 | ForEach-Object { "$_" }) }
    $s1 = Read-Session1Godot -Lines $s1Lines
    foreach ($l in $s1Lines) {
        if ($l -match '^S1_EXIT_') { continue }
        if ($l.Length -gt 300) { $l = $l.Substring(0, 300) }
        "  s1: $l"
    }
    if ($runErr) { "task error: $runErr" }
    if ($null -ne $lastTaskResult) { ('task last result 0x{0:X8}' -f [uint32]$lastTaskResult) }
    # Godot 实际拿到的序号：会话 1 按 LUID 求出时用它；求不出时没有 --gpu-index（-1）。
    if ($s1.GpuVia) {
        if ($s1.GpuIndex -ge 0) {
            $gpuIndex = $s1.GpuIndex
            "gpu: session 1 index=$gpuIndex via=$($s1.GpuVia) luid=$($gpu.Luid) list=$($s1.GpuList)"
        } else {
            "gpu: session 1 index not resolved ($($s1.GpuError)); via=$($s1.GpuVia) luid=$($gpu.Luid) list=$($s1.GpuList); no --gpu-index (Godot picks the adapter)"
        }
    }
    "gpu: used $(if ($gpuIndex -ge 0) { "--gpu-index $gpuIndex" } else { 'no --gpu-index' })"
    if (-not $s1.Ended -or $s1.StdOut -eq '') {
        $why = if ($s1.Error) { $s1.Error } else { "no S1_GODOT line in the session 1 output ($s1Out)" }
        "APP $($app.Name) RESULT info the session 1 run did not finish: $why"
        return
    }

    # 三份输出都读：标准输出、标准错误、--log-file；判定按行扫，任一有横幅行与 RESULT 行即可。
    $godotLines = [Collections.Generic.List[string]]::new()
    foreach ($f in @($s1.StdOut, $s1.StdErr, $logFile)) {
        if (-not (Test-Path -LiteralPath $f)) { "godot: $f not found" ; continue }
        $n = 0
        foreach ($l in [IO.File]::ReadAllLines($f)) { $godotLines.Add($l); $n++ }
        "godot: $f ($n line(s))"
    }
    # 横幅与场景的结论各打印一行，证据里不用翻整份 verbose 输出。
    $banner = Get-D3d12GodotBanner -Lines $godotLines.ToArray()
    if ($null -ne $banner) { "  banner: $($banner.Text)" } else { '  banner: none' }
    $table = @(Get-D3d12GodotDeviceTable -Lines $godotLines.ToArray())
    if ($table.Count) {
        "  devices: $(($table | ForEach-Object { "#$($_.Index): $($_.Text) - $($_.Present), $($_.Type)" }) -join ' | ')"
    } else { '  devices: none (no "#<n>: ..." line in the verbose output)' }
    foreach ($l in @($godotLines | Where-Object { $_ -match '^RKD12-GODOT ' } | Select-Object -Last 3)) { "  godot: $l" }

    # 用户态驱动日志：文件名带进程号，逐行只留判定要看的行（Test-D3d12UmdLine）。
    $umdLines = @()
    $umdTotal = 0
    $umdPath = Join-Path $UmdLogDir "d3d12umd-$($s1.Pid).log"
    if (Test-Path -LiteralPath $umdPath) {
        $kept = [Collections.Generic.List[string]]::new()
        $fs = [IO.File]::Open($umdPath, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        $sr = $null
        try {
            $sr = [IO.StreamReader]::new($fs, [Text.UTF8Encoding]::new($false), $true)
            while ($null -ne ($line = $sr.ReadLine())) {
                $umdTotal++
                if (Test-D3d12UmdLine -Line $line) { $kept.Add($line) }
            }
        } finally {
            if ($sr) { $sr.Dispose() } else { $fs.Dispose() }
        }
        $umdLines = [string[]]$kept.ToArray()
        Copy-Item -LiteralPath $umdPath (Join-Path $runDir (Split-Path -Leaf $umdPath)) -Force
        "umd: $umdPath ($umdTotal lines, $($umdLines.Count) kept for the verdict)"
    } else {
        "umd: $umdPath not found; the process never opened the D3D12 adapter (or the log directory $UmdLogDir does not exist)"
    }
    foreach ($l in @($umdLines | Select-Object -First 8)) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  umd: $l"
    }

    $v = Get-D3d12GodotVerdict -GodotLines $godotLines.ToArray() -UmdLines $umdLines `
        -ExitCode $s1.ExitCode -Killed $s1.Killed -TimeoutSec $timeout `
        -ExpectMethod $app.Method -ExpectIndex $gpuIndex -ExpectDevice $ExpectDevice
    "APP $($app.Name) RESULT $($v.Result) $($v.Reason)"
}

# ---- list ----

function Show-BoardList {
    param([string]$AppsDir, [string]$PkgDir, [int]$GpuIndex)
    $apps = Get-D3d12AppCatalog
    "D3D12 app catalog (names for prepare and run; layout <AppsDir>\<name>\; pictures and criteria in docs/d3d12/testing/apps/README.md)"
    "name                 kind    arch   reserve  seconds  exe"
    foreach ($a in $apps) {
        '{0,-22} {1,-7} {2,-6} {3,-8} {4,-8} {5}' -f $a.Name, $a.Kind, $a.Arch,
            $(if ($a.Reserve) { 'yes' } else { 'no' }), "$($a.Seconds)s", $a.Exe
        $needs = if ($a.Kind -eq 'godot') {
            "the Godot runtime in $PkgDir\godot\ and the project in tools\board\d12-godot\ (project.godot, main.tscn, main.gd)"
        } elseif ($a.Needs.Count) { $a.Needs -join ', ' } else { 'the package files only (exe and d3dcompiler_47.dll)' }
        "  needs:   $needs"
        if ($a.Kind -eq 'godot') {
            "  args:    --rendering-driver d3d12 --rendering-method $($a.Method) --verbose --path $AppsDir\godot --resolution 640x360 --position 100,100 [--gpu-index <n>] --quit-after 300 --log-file <out dir>\godot.log (banner renderer: $($a.Renderer))"
        }
        "  picture: $($a.Picture)"
    }
    "prepare: $PkgDir\<name>\ -> $AppsDir\<name>\ (checks the exe, the run-time files, d3dcompiler_47.dll, and that d3d12.dll, d3d12core.dll and dxgi.dll are absent)"
    "prepare (godot): $PkgDir\godot\ + tools\board\d12-godot\ -> $AppsDir\godot\ (both Godot entries share it)"
    "run: the child process gets RK_D3D12=1; -Trace adds RK_D3D12_VERBOSE=1; -Env <name>=<value> (repeatable) adds RK_ variables and records them as S1_ENV; a program with reserve=yes needs -Reserved"
    "run (godot): --gpu-index is -GpuIndex when given (now $GpuIndex; -1 means not given), else the position of this GPU's LUID (from d3d12probe.exe -caps) in the adapter list Godot's own DXGI call gives in session 1; without a LUID no --gpu-index is passed and the verdict checks the banner device name"
}

# ---- 主流程 ----

if ($Session1Job) {
    if (-not $Session1Out) { throw 'the session 1 mode needs -Session1Out <file>' }
    if ($Session1Godot) {
        Invoke-Session1GodotJob -JobPath $Session1Job -OutFile $Session1Out
    } else {
        Invoke-Session1Job -JobPath $Session1Job -OutFile $Session1Out
    }
    exit 0
}
# -Env 只收 RK_ 开头的变量：名字不合时拒绝并以退出码 64 结束。
$envItems = @()
foreach ($e in @($Env)) {
    if ("$e" -notmatch '^(?<name>[^=]+)=' -or $Matches['name'] -notlike 'RK_*') {
        "the -Env value must be <name>=<value> with a name starting with RK_: $e"
        exit 64
    }
    $envItems += "$e"
}
if (-not $GrabScript) {
    $GrabScript = Join-Path $PSScriptRoot 'screen-grab.ps1'
}
switch ($Command) {
    'list'    { Show-BoardList -AppsDir $AppsDir -PkgDir $PkgDir -GpuIndex $GpuIndex }
    'prepare' { Invoke-BoardPrepare -AppsDir $AppsDir -PkgDir $PkgDir -Name $Name }
    'run'     {
        if (-not $Name) { throw 'run needs a program name; see the list from: d12-apps.ps1 list' }
        # 要预约的程序先过拦截：不带 -Reserved 时打印拒绝行并以退出码 1 结束，不做任何准备。
        $gateApp = @(Get-D3d12AppCatalog | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1)
        if ($gateApp.Count) {
            $gate = Get-ReservationDecision -Name $gateApp[0].Name -Reserve $gateApp[0].Reserve -Reserved:$Reserved
            foreach ($l in $gate.Lines) { $l }
            if ($gate.Refused) { exit 1 }
        }
        . (Find-KernelFaultsLib)
        . (Find-KernelLogSegmentLib)
        if ($gateApp.Count -and $gateApp[0].Kind -eq 'godot') {
            Invoke-BoardGodotRun -AppsDir $AppsDir -Name $Name -TimeoutSec $Seconds -Trace:$Trace `
                -OutDir $OutDir -UmdLogDir $UmdLogDir -GpuIndex $GpuIndex -ProbePath $ProbePath `
                -DriversRoot $DriversRoot -ExpectDevice $ExpectDevice
        } else {
            Invoke-BoardRun -AppsDir $AppsDir -Name $Name -Seconds $Seconds -CloseWaitSec $CloseWaitSec `
                -Trace:$Trace -EnvItems $envItems -OutDir $OutDir -KernelLog $KernelLog -UmdLogDir $UmdLogDir -GrabScript $GrabScript
        }
    }
    default   { throw "unknown command '$Command'; use list, prepare or run" }
}
