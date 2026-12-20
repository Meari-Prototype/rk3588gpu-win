# tools/board/d11-apps.ps1：在开发板上安装、运行 D3D11 实际程序并判定结果。
# 程序清单、安装方式、运行方式、画面说明与判据见 docs/d3d11/validation/samples-apps/testing.md。
# 三个命令：prepare 安装或解包（每项一行 PREP）；run 在会话 1 经一次性计划任务运行一个程序，
# 收集退出码、结束方式（到时限被结束；DXUT 示例与控制台程序另有进程 CPU 时间连续 30 秒不前进的
# 停止响应判定）、用户态驱动日志、应用事件日志与内核日志；list 打印程序名、架构、要不要预约与时限。
# 判定是纯函数（Get-D3d11AppVerdict）：适配器打开走 D3D11 的 OpenAdapter10/OpenAdapter10_2 入口，
# 等级行必须是 11_0 或 11_1，全部程序都必须自动退出且退出码 0。Unigine 的自动退出参数查不到时，
# 运行到时限被结束判失败，原因里写出时限是估算值。
# 判定与清单是纯函数：tools/test/test-d11-apps.ps1 用 AST 取出后按板上日志行格式离线回放。
# 只用 PowerShell 7 自带的功能。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在开发板上安装、运行 D3D11 实际程序（DirectX SDK 的 D3D11 示例、Unigine 基准）并判定。
.DESCRIPTION
  命令（第一个位置参数）：
    prepare [名字]  安装或解包各程序；给名字时只处理一项。每项一行 "PREP <名字> ok|skip|fail <原因>"。
    run <名字>      在会话 1 经一次性计划任务运行一个程序。DXUT 示例与控制台示例用 -Arch 选 x86/x64
                    的 exe，其余程序架构固定。缺省给程序进程设 RK_UMD_FL11=1 与 RK_UMD_ALLOW=<主程序名>；
                    加 -NoFl11Env 时不设 RK_UMD_FL11（按缺省档运行，缺省最高档是 11_1）。加 -Trace 才设
                    RK_UMD_VERBOSE=1 收详细日志（缺省关：详细日志会拖慢程序，时限按不开日志的读数定）。
                    程序表中"要预约"的程序只在加 -Reserved 时运行，不加时拒绝并以退出码 1 结束。
                    运行时收集：退出码、结束方式（到时被结束；DXUT 示例与控制台程序另有 CPU 时间连续
                    30 秒不前进被结束）、本进程的适配器打开行与等级行、控制台程序输出里的失败行、
                    应用程序事件日志 1000/1001 的崩溃事件、运行期间的内核日志错误行（按字节偏移取，
                    运行期间日志轮转成 .log.1 时两段拼起来）。末行 "APP <名字> RESULT pass|fail|info <原因>"。
                    Edge 的 WebGPU 兼容模式不在 run 里运行：用 tools/board/r-edge-webgpu.sh。
    list            打印全部名字、架构、要不要预约、时限与画面摘要（与 testing.md 的程序清单一致）。
  程序与参数表见 docs/d3d11/validation/samples-apps/testing.md。判定与准备用的规则写成纯函数：
  Get-D3d11AppVerdict（输入收集到的文本，输出结论与原因）、Read-AppOutput（按行流式读程序输出，
  取行数、首尾若干行、退出码与失败行的行数和第一个错误码）、Get-UmdSectionLines（按进程名与起始
  tick 取本进程的日志段落）、Get-D3d11PipelineLevel（取等级行）、Get-AppCrashEventLines（按进程名
  取崩溃事件行）、Select-KernelFaultLines（取这次运行期间新发生的超时恢复与页错误，在公共库 kernel-faults.ps1 里）、
  Select-PresentRejectLines（取被拒绝的呈现行）、Get-PresentCopyNote（有呈现行却没有呈现拷贝成功行
  时的说明）、Get-KernelLogSegment（按字节偏移
  取运行期间的内核日志，按驱动写的轮转记号认轮转，轮转时把 .log.1 的尾部与新文件拼起来；与
  Get-KernelLogRotateMarker 一起在公共库 kernel-log-segment.ps1 里）、Get-StallDecision（CPU
  时间连续多少秒不前进判停止响应）、Get-D3d11AppCatalog（程序清单数据）、Get-DxsdkSampleDirs
  （要解出的示例目录）、Get-Dxsdk11MovePairs（解出物到目标布局的移动对）、Get-D11PrepSourcePath
  （下载件的位置）、Get-RunCmdString（会话 1 的 cmd 行）、Get-Dxut11AppArgs 与 Get-D3d11AppArgs
  （按程序给运行参数）、Copy-DxsdkX86Runtime（把 x86 运行库拷进 Bin\x86）、Get-MsiWatchDecision
  （Unigine 的 MSI 安装何时结束）、Get-ReservationDecision（要预约的程序是否放行）、Get-ExitCodeNote
  （退出码的含义）、Format-AppCrashEvent（崩溃事件的一行摘要）、Get-Vc10RuntimeSpec 与
  Get-HiddenCabOrder（从 DXSDK_Jun10.exe 取 VC++ 2010 运行库的成员名与 cab 顺序）、
  Get-DxutRuntimeMissing（示例缺的运行库）、Get-DxsdkSharedFileCopies（示例共用文件的拷贝对）、
  Get-UnigineExeCandidates 与 Get-ShortcutAppRoot（Unigine 主程序的候选位置）。
  单测在 tools/test/test-d11-apps.ps1。
  下载件复制在 -AppsDir 下（子目录名与 tools-dl\d3d11-apps 一致），安装或解包的目标在
  <AppsDir>\dxsdk\ 与 <AppsDir>\install\ 下。本脚本只写输出目录，不改下载件。
.EXAMPLE
  pwsh -NoProfile -File tools\board\d11-apps.ps1 list
  pwsh -NoProfile -File tools\board\d11-apps.ps1 prepare
  pwsh -NoProfile -File tools\board\d11-apps.ps1 run dxut11-BasicHLSL11 -Arch x86
  pwsh -NoProfile -File tools\board\d11-apps.ps1 run dxut11-BasicHLSL11 -Arch x64 -Trace
  pwsh -NoProfile -File tools\board\d11-apps.ps1 run unigine-heaven -Reserved
#>
# 文档：D11-VAL-APPS
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)][string]$Command = 'list',   # prepare | run | list
    [Parameter(Position = 1)][string]$Name = '',
    [string]$AppsDir = 'C:\rock5t\apps\d3d11',            # 下载件的复制位置与安装目标的上层目录
    [string]$OutDir = 'C:\rock5t\tmp\d3d11apps',          # run 的证据输出目录
    [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
    [string]$UmdLogDir = 'C:\rock5t\tmp',                 # 用户态驱动日志 d3d10umd-<pid>.log 的目录
    [ValidateSet('x86', 'x64')][string]$Arch = 'x86',     # DXUT 示例与控制台示例选 x86 或 x64 的 exe
    [int]$Adapter = 0,                                    # 传给 DXUT11 的 -adapter: 序号；DXGI 的 0 号是本项目的适配器
    [switch]$Trace,                                       # 设 RK_UMD_VERBOSE=1 收详细日志；缺省关，时限按不开日志的读数定
    [switch]$NoFl11Env,                                   # 不给程序进程设 RK_UMD_FL11：按缺省档运行（缺省最高档 11_1），不设测试开关
    [int]$TimeoutSec = 0,                                 # 覆盖程序表里的缺省时限
    [switch]$Reserved,                                    # 放行程序表中"要预约"的程序；不带时 run 拒绝这些程序（见 Get-ReservationDecision）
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

# ---- 程序清单（纯函数）：名字、架构、运行形态、要不要预约、缺省时限与画面摘要 ----

# Kind 的三种取值：
#   dxut         DXUT 示例，-quitafterframe 自动退出；到时被结束判失败。CPU 看门狗运行。
#   console     控制台示例（BasicCompute11、ComputeShaderSort11），自己退出；输出里的失败行判失败。
#               CPU 看门狗也运行：ComputeShaderSort11 在没有计算着色器时会弹参考设备的对话框。
#   until-kill  Unigine 基准：查不到自动退出的参数，运行到时限被结束判失败；时限是估算值，
#               原因里写出这一点。
# AutoExit 的三种取值：yes（必须自己退出，退出码 0）、unknown（自动退出参数查不到，到时被结束判失败）、
#   n/a（Edge 的兼容模式不归 run 管）。
# Reserve 取自 testing.md 的"可见画面"一节：画面查不清或含片头动画、场景切换、持续运动的程序要预约。
# HavePicture 为假表示程序没有窗口（两个控制台示例）。
# OutputFailPattern 是控制台程序自己报的失败行正则（BasicCompute11 的 "failure"、
#   ComputeShaderSort11 的 "Comparison FAILED"）；空表示不判。
# TimeoutSec 每个程序单独定，取值依据与"未实测"的注记见 testing.md：
#   DXUT 示例没有开发板读数，SimpleSample11 只画 HUD、取 300 秒，其余取 600 秒（按 D3D9 同类 300 秒
#   的两倍留余量）；BasicCompute11 取 120 秒（1024 个元素的加法）；ComputeShaderSort11 取 600 秒
#   （512×512 个元素的位排序，CPU 侧也要排序）；Unigine 取 600 秒（含世界加载）；Edge 取 150 秒。
function Get-D3d11AppCatalog {
    $dxut = @('SimpleSample11', 'BasicHLSL11', 'BasicCompute11', 'ComputeShaderSort11', 'NBodyGravityCS11',
        'HDRToneMappingCS11', 'OIT11', 'SimpleBezier11', 'SubD11', 'PNTriangles11', 'DetailTessellation11',
        'DynamicShaderLinkage11', 'MultithreadedRendering11', 'CascadedShadowMaps11')
    # 画面含持续运动的三项要预约；其余 DXUT 示例是静止场景，用户不动鼠标画面不变。
    $moving = @('NBodyGravityCS11', 'SubD11', 'MultithreadedRendering11')
    $pictures = @{
        'SimpleSample11'            = 'static: blue clear colour and HUD text, no 3D object is drawn'
        'BasicHLSL11'               = 'static textured model; the user can rotate it'
        'BasicCompute11'            = 'no window (console program)'
        'ComputeShaderSort11'       = 'no window (console program)'
        'NBodyGravityCS11'          = 'animated: 10000 particles under gravity, updated every frame'
        'HDRToneMappingCS11'        = 'static HDR scene with tone mapping'
        'OIT11'                     = 'static: three large translucent quads (red, green and blue)'
        'SimpleBezier11'            = 'static Bezier (Mobius) strip'
        'SubD11'                    = 'animated sub-D model and movie camera'
        'PNTriangles11'             = 'static PN-triangle meshes (tiny and tiger)'
        'DetailTessellation11'      = 'static displaced surface; the rotating camera option is off by default'
        'DynamicShaderLinkage11'    = 'static model; the user can rotate it'
        'MultithreadedRendering11'  = 'animated: three overhead lights swing slowly'
        'CascadedShadowMaps11'      = 'static scene with cascaded shadow maps'
    }
    $items = [Collections.Generic.List[object]]::new()
    foreach ($s in $dxut) {
        $kind = $(if ($s -in @('BasicCompute11', 'ComputeShaderSort11')) { 'console' } else { 'dxut' })
        $timeout = $(if ($s -eq 'SimpleSample11') { 300 }
            elseif ($s -eq 'BasicCompute11') { 120 }
            elseif ($s -eq 'ComputeShaderSort11') { 600 }
            else { 600 })
        $failPattern = $(if ($s -eq 'BasicCompute11') { '^failure$' }
            elseif ($s -eq 'ComputeShaderSort11') { '^Comparison FAILED' }
            else { '' })
        $items.Add([pscustomobject]@{
            Name = "dxut11-$s"; Exe = "dxsdk\Bin\{arch}\$s.exe"; Archs = 'x86,x64'; Kind = $kind
            Reserve = ($s -in $moving); HavePicture = ($kind -ne 'console'); TimeoutSec = $timeout
            AutoExit = 'yes'; Args = ''; ExeLeaf = "$s.exe"; OutputFailPattern = $failPattern
            Picture = $pictures[$s]
        })
    }
    # Unigine 五项：Heaven、Valley、Superposition 是 Inno Setup 安装包，Tropics 与 Sanctuary 是 MSI。
    # 五项的画面都查不清（加载过程、场景与镜头运动），都要预约。
    # InstallRel 是引擎主程序相对安装根的路径，工作目录取它所在的目录（-data_path 相对它）。
    # DefaultDir 是安装程序的缺省目录（Program Files 下），Shortcut 是安装程序建在公共桌面上的
    # 快捷方式；两者用来在 prepare 指定的目录之外找安装根（Get-UnigineExeCandidates）。
    # D3d9Reuse 为真表示可以直接用 d9-apps.ps1 装好的同一份（D3D9 与 D3D11 只差 -video_app）。
    # 前三项的目录布局、主程序与参数取自安装包 setup-0 段的文件表与快捷方式表、setup-1 段里的启动器
    # 文件（Inno Setup 6.0.0 / 5.5.7 的 LZMA 数据，只读解出）：
    #   - Heaven 与 Valley：缺省目录 {pf}\Unigine\Heaven Benchmark 4.0 与 ...\Valley Benchmark 1.0，
    #     桌面快捷方式指向 {app}\heaven.bat 与 {app}\valley.bat（内容
    #     "start browser_x86.exe -config ../data/launcher/launcher.xml"），引擎是 {app}\bin\Heaven.exe 与
    #     {app}\bin\Valley.exe（bin 下的 DLL 都是 _x86）。参数照 data\launcher\launcher.xml 引的界面脚本里的
    #     SimpleCommandLine 与 SimpleExternDefine 写：-project_name、-data_path ../、-engine_config、
    #     -system_script、-sound_app openal、-extern_define RELEASE；不加载 GPUMonitor 插件（它读显卡厂商的
    #     监控接口），窗口参数与 Tropics 相同。
    #   - Superposition：缺省目录 {pf}\Unigine\Superposition Benchmark，桌面快捷方式指向
    #     {app}\bin\launcher.exe（Qt 启动器），顶层的 {app}\Superposition.exe 不是引擎（开发板上它 16 秒后
    #     以退出码 0 结束，用户态驱动日志里没有它的段落）。引擎是 {app}\bin\superposition.exe（bin 下的
    #     DLL 都是 _x64），参数照 bin\superposition_cli.exe 拼命令行的格式串写：-project_name
    #     "Superposition"、-console_command "world_load superposition/superposition"、-video_app direct3d11、
    #     -video_mode -1、-video_width/-video_height、-video_fullscreen、-sound、-shaders_quality、
    #     -textures_quality、-dof、-motion_blur；画质取最低档。
    # Tropics 与 Sanctuary 的安装包里有 launchers\d3d11_windowed_1024x768.bat，Args 照它写。
    $items.Add([pscustomobject]@{
        Name = 'unigine-heaven'; Exe = 'install\unigine-heaven\bin\Heaven.exe'; Archs = 'x86'
        Kind = 'until-kill'; Reserve = $true; HavePicture = $true; TimeoutSec = 600; AutoExit = 'unknown'
        Args = '-project_name Heaven -data_path ../ -engine_config ../data/heaven_4.0.cfg -system_script heaven/unigine.cpp -sound_app openal -extern_define RELEASE -video_app direct3d11 -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768'
        ExeLeaf = 'Heaven.exe'; OutputFailPattern = ''
        InstallRel = 'bin\Heaven.exe'; DefaultDir = 'Unigine\Heaven Benchmark 4.0'; Shortcut = 'Heaven Benchmark 4.0.lnk'; D3d9Reuse = $false
        Picture = 'not verified: engine scene with loading and camera motion'
    })
    $items.Add([pscustomobject]@{
        Name = 'unigine-valley'; Exe = 'install\unigine-valley\bin\Valley.exe'; Archs = 'x86'
        Kind = 'until-kill'; Reserve = $true; HavePicture = $true; TimeoutSec = 600; AutoExit = 'unknown'
        Args = '-project_name Valley -data_path ../ -engine_config ../data/valley_1.0.cfg -system_script valley/unigine.cpp -sound_app openal -extern_define RELEASE -video_app direct3d11 -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768'
        ExeLeaf = 'Valley.exe'; OutputFailPattern = ''
        InstallRel = 'bin\Valley.exe'; DefaultDir = 'Unigine\Valley Benchmark 1.0'; Shortcut = 'Valley Benchmark 1.0.lnk'; D3d9Reuse = $false
        Picture = 'not verified: engine scene with loading and camera motion'
    })
    $items.Add([pscustomobject]@{
        Name = 'unigine-superposition'; Exe = 'install\unigine-superposition\bin\superposition.exe'; Archs = 'x64'
        Kind = 'until-kill'; Reserve = $true; HavePicture = $true; TimeoutSec = 600; AutoExit = 'unknown'
        Args = '-project_name Superposition -console_command "world_load superposition/superposition" -video_app direct3d11 -video_mode -1 -video_width 1024 -video_height 768 -video_fullscreen 0 -sound 0 -shaders_quality 0 -textures_quality 0 -dof 0 -motion_blur 0'
        ExeLeaf = 'superposition.exe'; OutputFailPattern = ''
        InstallRel = 'bin\superposition.exe'; DefaultDir = 'Unigine\Superposition Benchmark'; Shortcut = 'Superposition Benchmark.lnk'; D3d9Reuse = $false
        Picture = 'not verified: engine scene with loading and camera motion; the vendor asks for 2 GB of video memory'
    })
    $items.Add([pscustomobject]@{
        Name = 'unigine-tropics'; Exe = 'install\unigine-tropics\Tropics.exe'; Archs = 'x86'
        Kind = 'until-kill'; Reserve = $true; HavePicture = $true; TimeoutSec = 600; AutoExit = 'unknown'
        Args = '-video_app direct3d11 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script tropics/unigine.cpp -extern_define RELEASE'
        ExeLeaf = 'Tropics.exe'; OutputFailPattern = ''
        InstallRel = 'Tropics.exe'; DefaultDir = ''; Shortcut = ''; D3d9Reuse = $true
        Picture = 'not verified: engine scene with loading and camera motion'
    })
    $items.Add([pscustomobject]@{
        Name = 'unigine-sanctuary'; Exe = 'install\unigine-sanctuary\Sanctuary.exe'; Archs = 'x86'
        Kind = 'until-kill'; Reserve = $true; HavePicture = $true; TimeoutSec = 600; AutoExit = 'unknown'
        Args = '-video_app direct3d11 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script sanctuary/unigine.cpp'
        ExeLeaf = 'Sanctuary.exe'; OutputFailPattern = ''
        InstallRel = 'Sanctuary.exe'; DefaultDir = ''; Shortcut = ''; D3d9Reuse = $true
        Picture = 'not verified: engine scene with loading and camera motion'
    })
    # Edge 只出现在 list 里；run 收到这个名字时提示用 r-edge-webgpu.sh。画面是一帧静止的三角形。
    $items.Add([pscustomobject]@{
        Name = 'edge-webgpu-compat'; Exe = ''; Archs = 'any'; Kind = 'edge'
        Reserve = $false; HavePicture = $true; TimeoutSec = 150; AutoExit = 'n/a'; Args = ''
        ExeLeaf = 'msedge.exe'; OutputFailPattern = ''
        Picture = 'one static triangle on a dark grey background, light blue, never updated'
    })
    $items.ToArray()
}

# 要解出的示例目录名（DXSDK\Samples\C++\Direct3D11\<示例>\ 下的 .hlsl、.fx 等文件）：
# 取自程序清单里的 14 个示例，清单改名时这里跟着变。prepare 把每个目录解到 dxsdk\<示例>\，
# 示例从 exe 目录逐级向上找 .fx/.hlsl 时命中。
function Get-DxsdkSampleDirs {
    @(Get-D3d11AppCatalog | Where-Object { $_.Name -like 'dxut11-*' } |
        ForEach-Object { $_.Name -replace '^dxut11-', '' })
}

# 预约拦截（纯函数）：程序表中"要预约"的程序（画面含持续运动、场景切换或查不清，判读要
# 维护者知情并以 Linkr 截图为准），run 不带 -Reserved 时拒绝运行，退出码非 0。拒绝行写明程序名、
# 防闪烁规则文档的位置与放行开关；带 -Reserved 时照常运行。
function Get-ReservationDecision {
    param([string]$Name, [bool]$Reserve, [bool]$Reserved)
    if (-not $Reserve -or $Reserved) {
        return [pscustomobject]@{ Refused = $false; Lines = [string[]]@() }
    }
    [pscustomobject]@{
        Refused = $true
        Lines = [string[]]@(
            "run '$Name' refused: this program is on the reservation list (see the picture table in docs/d3d11/validation/samples-apps/testing.md)."
            "Run it only with the maintainer informed: d11-apps.ps1 run $Name -Reserved, and judge the picture from Linkr screenshots."
            "Display-safety rules: docs/testing/display-safety.md"
        )
    }
}

# ---- 判定与证据抽取：判定是纯函数，只吃文本；Read-AppOutput 只按行读程序输出文件，不载入全文 ----

# 按行流式读程序输出（app-out.txt），只保留计数与首尾若干行，不把整个文件读进内存。
#   $OutputFailPattern  控制台程序自报的失败行正则（清单的 OutputFailPattern），空表示不判。
#   $HeadLines/$TailLines 保留的首尾行数，只用于 run 输出的摘录，不参与判定。
# 返回：
#   TotalLines          行数（StreamReader 的每个 ReadLine 结果计一行）；
#   Head/Tail           首 $HeadLines 行与末 $TailLines 行（不含 cmd 写的 APP_EXIT_ 行）；
#   ExitCode            输出末尾 APP_EXIT_<n> 行的 n，没有时为 '-1'；
#   FailCount           匹配失败行正则的行数；
#   FailFirstLine       第一条匹配行；FailCode 从中取出的第一个 0x... 错误码。
function Read-AppOutput {
    param([string]$Path, [string]$OutputFailPattern = '', [int]$HeadLines = 8, [int]$TailLines = 8)
    $head = [Collections.Generic.List[string]]::new()
    $tail = [Collections.Generic.Queue[string]]::new()
    $total = 0
    $exitCode = '-1'
    $failCount = 0
    $failFirst = ''
    $re = $(if ($OutputFailPattern) { [regex]::new($OutputFailPattern, [Text.RegularExpressions.RegexOptions]::IgnoreCase) } else { $null })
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
        ExitCode = $exitCode; FailCount = $failCount; FailFirstLine = $failFirst; FailCode = $failCode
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

# 从本进程的用户态驱动日志段落取功能等级。每次 CreateDevice 都写一行等级行（Device.cpp 的
# CreateDevice），缺省档例如
# "CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)"；
# 设测试开关 RK_UMD_FL11=1 时来源写 "env RK_UMD_FL11=1 (test switch)"。只认 11_0 与 11_1，
# 取第一行；没有等级行或取值不是 11_0、11_1 时返回空串，由判定写原因。
function Get-D3d11PipelineLevel {
    param([string[]]$UmdLines)
    foreach ($l in $UmdLines) {
        if ($l -match 'device pipeline level (11_0|11_1)\b') { return $Matches[1] }
    }
    ''
}

# 应用程序事件的单行渲染（纯函数）。1000（Application Error）按事件属性写，不用消息文本：
# 消息按系统语言本地化，经 ssh 传回的中文成为乱码（开发板实测 "????????: DetailTessellation11.exe"），
# 而且消息前两行没有出错模块与偏移。属性顺序是 Application Error 事件的模板：0 程序名、1 程序版本、
# 2 程序时间戳、3 模块名、4 模块版本、5 模块时间戳、6 异常码、7 出错偏移、8 进程号、
# 9 进程创建时间、10 程序路径、11 模块路径 [推断：按 Windows 的 Application Error 事件模板]。
# 属性不足 8 个（模板不同）时与 1001 一样取消息的前两行。
function Format-AppCrashEvent {
    param([int]$Id, [string]$Time, [string]$Message, [string[]]$Properties)
    if ($Id -eq 1000 -and $Properties.Count -ge 8) {
        $line = "id=1000 time=$Time Faulting application name: $($Properties[0]), faulting module: $($Properties[3]) $($Properties[4]), exception code: $($Properties[6]), fault offset: $($Properties[7])"
        if ($Properties.Count -ge 12) { $line += ", module path: $($Properties[11])" }
        return $line
    }
    $msg = ($Message -split "`r?`n" | Where-Object { $_ -ne '' } | Select-Object -First 2) -join ' '
    if ($msg.Length -gt 300) { $msg = $msg.Substring(0, 300) }
    "id=$Id time=$Time $msg"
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

# 内核日志段里被拒绝的呈现行。内核驱动的 Present DDI（driver/ddi.c）按采样写
# "ddi: Present #<n> ... -> <结果>"：成功写 "-> STATUS_SUCCESS (...)"，blt/fill 被拒绝写
# "-> 0x<NTSTATUS> (<原因>)"（开发板实测：R8G8B8A8 后备缓冲的呈现拷贝全部回
# "-> 0xc00000bb (surface or rectangle check)"，程序窗口整段是黑的，退出码仍是 0）。
# 只认 "-> 0x" 后跟非 0 的八位十六进制；旋转与非 blt/fill 的 "-> STATUS_NOT_SUPPORTED"
# 是按设计交给系统合成的，不算。
function Select-PresentRejectLines {
    param([string[]]$KernelLines)
    @($KernelLines | Where-Object {
            $_ -match 'ddi: Present #\d+\b.*-> 0x([0-9a-fA-F]{8})\b' -and [Convert]::ToUInt32($Matches[1], 16) -ne 0
        })
}

# 有呈现行却没有呈现拷贝成功行时的一行说明（只说明，不判失败）。拷贝成功时内核驱动按采样写
# "disp.pblt: copy #<n> ok ..."（driver/dispout_pblt.c）；采样间隔约 256 帧，短程序可能一行都
# 没有。段里没有呈现行、或已有拷贝成功行时返回空串。
function Get-PresentCopyNote {
    param([string[]]$KernelLines)
    $present = @($KernelLines | Where-Object { $_ -match 'ddi: Present #\d+' }).Count
    if (-not $present) { return '' }
    if (@($KernelLines | Where-Object { $_ -match 'disp\.pblt: copy #\d+ ok\b' }).Count) { return '' }
    "$present Present line(s) in the kernel log but no 'disp.pblt: copy #N ok' line (both are sampled about every 256 frames, so a short run may have none)"
}

# 取运行期间新增的内核日志行、认驱动自己写的轮转记号：Get-KernelLogRotateMarker 与 Get-KernelLogSegment 在公共库
# tools\lib\kernel-log-segment.ps1 里（与 d9-apps.ps1、d12-apps.ps1 共用；记号的样子、.log.1 与记号里的字节数怎么对齐、
# Lost 怎么判见该文件头）。run 一支 dot-source 它。三个输入是运行前、运行后与 .log.1 三份文件的字节（文件不存在时传
# 空数组），输出 { Lines; Rotated; Lost }。按字节偏移取段：运行期间文件轮转成 .log.1（64 MiB）后按行号取会得到 0 行。

# CPU 看门狗的判定（纯函数）：进程活着时，CPU 时间连续 $StallSec 秒没有前进判为 stalled
# （断言弹窗、参考设备对话框或挂住：等用户输入的对话框期间进程不消耗 CPU）。CPU 前进了返回
# advance，由调用处更新基线；没前进又没到时限返回 wait。时限取 30 秒：D3D9 的读数里一个 DXUT
# 示例的断言弹窗期间进程 CPU 时间连续 30 秒不变。控制台示例同样运行看门狗：ComputeShaderSort11
# 在没有计算着色器时会弹参考设备的对话框。
function Get-StallDecision {
    param([double]$CpuNow, [double]$CpuLast, [datetime]$LastChange, [datetime]$Now, [int]$StallSec = 30)
    if ($CpuNow -ne $CpuLast) { return 'advance' }
    if (($Now - $LastChange).TotalSeconds -ge $StallSec) { return 'stalled' }
    'wait'
}

# 退出码的含义（纯函数），拼进结论行，免得每次回头查表。
#   DXUT 示例：DXUTDisplayErrorMessage 按错误种类给退出码 [参考: DXSDK_Jun10.exe 包内
#   DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:4439-4463]，8 是设备建成回调（各示例的 OnD3D11CreateDevice）
#   返回失败，多半是建着色器或资源失败。控制台示例自己定退出码，不按这张表解释。
#   NTSTATUS：进程加载失败或崩溃时的退出码（0xC0000135 缺 DLL、0xC0000005 访问违例、
#   0xC0000409 栈缓冲区溢出或快速失败）。
function Get-ExitCodeNote {
    param([string]$Kind, [string]$ExitCode)
    $dxut = @{
        '2' = 'DXUT: no Direct3D'; '3' = 'DXUT: no compatible devices'; '4' = 'DXUT: media not found'
        '5' = 'DXUT: non-zero reference count at exit'; '6' = 'DXUT: creating the device failed'
        '7' = 'DXUT: resetting the device failed'
        '8' = 'DXUT: the device-created callback failed, usually a shader or resource creation'
        '9' = 'DXUT: the swap-chain-resized callback failed'; '11' = 'DXUT: device removed'
    }
    $nt = @{
        '-1073741515' = '0xC0000135 STATUS_DLL_NOT_FOUND: an imported DLL is missing, the process never reached the driver'
        '-1073741819' = '0xC0000005 access violation'
        '-1073740791' = '0xC0000409 stack buffer overrun or fail-fast'
    }
    if ($nt.ContainsKey($ExitCode)) { return $nt[$ExitCode] }
    if ($Kind -eq 'dxut' -and $dxut.ContainsKey($ExitCode)) { return $dxut[$ExitCode] }
    ''
}

# 判定（纯函数）：输入 run 阶段收集到的文本，输出结论与原因。
#   $Kind          'dxut'、'console' 或 'until-kill'。
#   $AutoExit      清单的期望：'yes' 必须自己退出且退出码 0；'unknown' 自动退出参数查不到，
#                  到时限被结束判失败（时限是估算值），提前以 0 退出算通过。
#   $UmdLines      本进程的用户态驱动日志段落（Get-UmdSectionLines 的输出）。
#   $EventLines    运行期间应用程序事件日志 1000/1001 的渲染行（全系统，按进程名过滤）。
#   $KernelLines   运行期间的内核日志段落行。
#   $LevelLine     本进程的等级（Get-D3d11PipelineLevel 的输出），必须是 11_0 或 11_1。
#   $ExitCode      程序退出码（到时被结束时无意义，取值 '-1'）。
#   $TimedOut      是否到时被结束。$Stalled 是否因 CPU 时间连续 30 秒不前进被结束。
#   $FailCount/$FailFirstLine 程序输出里匹配 OutputFailPattern 的行数与第一行。
# 判据（testing.md 的"判据"一节）：
#   1 适配器：日志有 D3D11 入口的 "OpenAdapter10: " 或 "OpenAdapter10_2: " 的 Interface= 行，
#     并且同名前缀有 ACCEPT 行。只经 D3D9 的 "OpenAdapter: " 打开时判失败（程序没走 D3D11 入口）。
#   2 等级：等级行是 11_0 或 11_1。没有等级行、或是 10_1/10_0，判失败。
#   3 退出：到时被结束、CPU 停顿被结束、退出码非 0 都判失败；AutoExit='unknown'（自动退出参数
#     查不到）同样到时被结束判失败，原因里写出时限是估算值；提前以 0 退出算通过。
#   4 没有本进程的崩溃事件（应用程序事件日志 1000、1001）。
#   5 内核日志没有这次运行期间新发生的超时恢复与页错误（累计计数行不算，见 Select-KernelFaultLines）。
#   6 内核日志没有被拒绝的呈现行（"ddi: Present #<n> ... -> 0x<非 0>"，见 Select-PresentRejectLines）。
#     有呈现行却没有 "disp.pblt: copy #<n> ok" 行时只在原因末尾写一行说明，不判失败。
#   另：控制台程序的输出里有失败行（BasicCompute11 的 "failure"、ComputeShaderSort11 的
#   "Comparison FAILED"）判失败——这两个程序在结果不对时仍以退出码 0 结束（源码里 return 0）。
# 检查按 4→5→6→1→2→3→输出失败 的顺序写原因（先写出崩溃与内核错误这类硬事实，再写证据缺口）。
# 命中多条时全部列进 Reason。Result 取 pass 或 fail。
function Get-D3d11AppVerdict {
    param(
        [ValidateSet('dxut', 'console', 'until-kill')][string]$Kind,
        [ValidateSet('yes', 'unknown')][string]$AutoExit,
        [string[]]$UmdLines,
        [string[]]$EventLines,
        [string[]]$KernelLines,
        [string]$ProcessName,
        [string]$LevelLine,
        [string]$ExitCode,
        [bool]$TimedOut,
        [bool]$Stalled = $false,
        [int]$FailCount = 0,
        [string]$FailFirstLine = '',
        [int]$ElapsedSec = 0
    )
    $miss = [Collections.Generic.List[string]]::new()
    # 4 崩溃事件
    $crash = @(Get-AppCrashEventLines $EventLines $ProcessName)
    if ($crash.Count) { $miss.Add("crash event in the Application log: " + $crash[0].Substring(0, [Math]::Min(300, $crash[0].Length))) }
    # 5 内核错误
    $faults = @(Select-KernelFaultLines $KernelLines)
    if ($faults.Count) { $miss.Add("kernel log has timeout-recovery/page-fault lines: " + $faults.Count) }
    # 6 呈现被拒：内核把呈现拷贝拒掉时窗口是黑的，退出码照样是 0。
    $presentRejects = @(Select-PresentRejectLines $KernelLines)
    if ($presentRejects.Count) {
        $miss.Add("kernel log has rejected Present lines: $($presentRejects.Count), first: " + $presentRejects[0].Substring(0, [Math]::Min(300, $presentRejects[0].Length)))
    }
    $presentNote = Get-PresentCopyNote $KernelLines
    # 1 适配器打开：D3D11 的两个入口。Interface= 行与 ACCEPT 行都要有。
    $ifLines = @($UmdLines | Where-Object { $_ -match '^OpenAdapter10(?:_2)?: Interface=0x[0-9a-fA-F]+' })
    $acceptLines = @($UmdLines | Where-Object { $_ -match '^OpenAdapter10(?:_2)?: ACCEPT' })
    if (-not $ifLines.Count) {
        $d3d9 = @($UmdLines | Where-Object { $_ -match '^OpenAdapter: ACCEPT' } | Select-Object -First 1)
        $reject = @($UmdLines | Where-Object { $_ -match '^OpenAdapter10(?:_2)?: REJECT' } | Select-Object -First 1)
        $why = if ($reject.Count) { 'adapter rejected: ' + $reject[0].Substring(0, [Math]::Min(140, $reject[0].Length)) }
            elseif ($d3d9.Count) { 'the adapter was opened through the D3D9 entry, so the program did not use D3D11: ' + $d3d9[0].Substring(0, [Math]::Min(140, $d3d9[0].Length)) }
            else { 'no OpenAdapter10/OpenAdapter10_2 Interface= line in the UMD log' }
        $miss.Add("adapter not opened through the D3D11 entry ($why)")
    }
    elseif (-not $acceptLines.Count) {
        $reject = @($UmdLines | Where-Object { $_ -match '^OpenAdapter10(?:_2)?: REJECT' } | Select-Object -First 1)
        $why = if ($reject.Count) { 'adapter rejected: ' + $reject[0].Substring(0, [Math]::Min(140, $reject[0].Length)) } else { 'no OpenAdapter10/OpenAdapter10_2 ACCEPT line in the UMD log' }
        $miss.Add("adapter not accepted ($why)")
    }
    # 2 等级
    if ($LevelLine -notin @('11_0', '11_1')) {
        $why = if ($LevelLine) { "pipeline level $LevelLine, want 11_0 or 11_1" } else { 'no pipeline level line in the UMD log (want 11_0 or 11_1)' }
        $miss.Add("$why")
    }
    # 设备建成：运行时接受设备并建出第一份状态对象/资源。
    $devOk = @($UmdLines | Where-Object { $_ -match 'runtime accepted the (D3D11\.1 DDI|FL 10_1) device' -or $_ -match 'panfrost screen ok' })
    if (-not $devOk.Count) {
        $bad = @($UmdLines | Where-Object {
                $_ -match 'panfrost screen failed|CreateDevice: REJECT |CreateDevice: device alloc failed|CreateDevice: d3d10_create_device_screen failed|CreateDevice: context_create failed'
            } | Select-Object -First 1)
        $why = if ($bad.Count) { 'device creation failed: ' + $bad[0].Substring(0, [Math]::Min(140, $bad[0].Length)) } else { 'no runtime-accepted or panfrost screen ok line in the UMD log' }
        $miss.Add("no device created ($why)")
    }
    # 3 退出
    $exitNote = Get-ExitCodeNote $Kind $ExitCode
    $exitNote = $(if ($exitNote) { " ($exitNote)" } else { '' })
    if ($AutoExit -eq 'yes') {
        if ($Stalled) { $miss.Add("stalled: the process CPU time was unchanged for 30 s (assertion or reference-device dialog); killed before the time limit") }
        elseif ($TimedOut) { $miss.Add("killed at the time limit; this program should exit by itself") }
        elseif ($ExitCode -ne '0') { $miss.Add("exit=$ExitCode$exitNote, want 0") }
    }
    else {
        # 自动退出参数查不到：到时限被结束同样判失败（时限是估算值）；提前以非 0 退出也判失败。
        if ($TimedOut) {
            $miss.Add("killed at the time limit (${ElapsedSec}s; the time limit is an estimate and no auto-exit argument is documented, see testing.md)")
        }
        elseif ($ExitCode -ne '0') { $miss.Add("exit=$ExitCode$exitNote before the time limit, want 0") }
    }
    # 控制台程序的输出失败行
    if ($FailCount -gt 0) {
        $first = if ($FailFirstLine) { $FailFirstLine.Substring(0, [Math]::Min(160, $FailFirstLine.Length)) } else { 'no first line' }
        $miss.Add("program reported a failed result: $FailCount line(s), first: $first")
    }
    $summary = "adapter Interface= x$($ifLines.Count), ACCEPT x$($acceptLines.Count), level=$(if ($LevelLine) { $LevelLine } else { 'none' }), device ok x$($devOk.Count), program fail lines $FailCount, crash events $($crash.Count), kernel fault lines $($faults.Count), rejected Present lines $($presentRejects.Count)"
    if ($presentNote) { $summary += "; note: $presentNote" }
    $result = if ($miss.Count) { 'fail' } else { 'pass' }
    $reason = if ($miss.Count) { ($miss -join '; ') + " [$summary]" } else { $summary }
    [pscustomobject]@{ Result = $result; Reason = $reason }
}

# ---- 输出辅助 ----

# PREP 行的打印。程序输出英文：经 ssh 传回的中文会成为乱码。
function Write-PrepLine {
    param([string]$Item, [string]$Status, [string]$Why)
    "PREP $Item $Status $Why"
}

# ---- prepare：安装或解包 ----

# 下载件里各项的源位置（子目录名与 tools-dl\d3d11-apps 一致）。
function Get-D11PrepSourcePath {
    param([string]$AppsDir, [string]$Item)
    switch ($Item) {
        'dxsdk-samples'          { Join-Path $AppsDir 'dxsdk-jun10\DXSDK_Jun10.exe' }
        'dxsdk-redist'           { Join-Path $AppsDir 'dxsdk\Redist\DXSETUP.exe' }
        'unigine-heaven'         { Join-Path $AppsDir 'unigine-heaven\Unigine_Heaven-4.0.exe' }
        'unigine-valley'         { Join-Path $AppsDir 'unigine-valley\Unigine_Valley-1.0.exe' }
        'unigine-superposition'  { Join-Path $AppsDir 'unigine-superposition\Unigine_Superposition-1.1.exe' }
        'unigine-tropics'        { Join-Path $AppsDir 'unigine-tropics\Unigine_Tropics-1.3.msi' }
        'unigine-sanctuary'      { Join-Path $AppsDir 'unigine-sanctuary\Unigine_Sanctuary-2.3.msi' }
        default                  { '' }
    }
}

function Find-SevenZip {
    param([string[]]$Candidates)
    foreach ($p in $Candidates) { if (Test-Path -LiteralPath $p) { return $p } }
    return $null
}

# DXSDK 解出物到目标布局的移动对：每项是 @(源, 目标)，前四项是 Bin\x86、Bin\x64、Media、Redist，
# 之后按 $Samples 追加示例目录（解出的 DXSDK\Samples\C++\Direct3D11\<示例>\ 移到 dxsdk\<示例>\）。
# 第一项写成 @(($SrcBin + '\x86'), $BinX86)：逗号优先于加号，少一层括号会把两个路径拼成一个字符串。
function Get-Dxsdk11MovePairs {
    param([string]$SrcBin, [string]$BinX86, [string]$BinX64, [string]$SrcMedia, [string]$Media,
        [string]$SrcRedist, [string]$RedistDir, [string]$SrcD3d11, [string]$AppsDir, [string[]]$Samples)
    $pairs = @(@(($SrcBin + '\x86'), $BinX86), @(($SrcBin + '\x64'), $BinX64), @($SrcMedia, $Media),
        @($SrcRedist, $RedistDir))
    foreach ($s in $Samples) { $pairs += , @((Join-Path $SrcD3d11 $s), (Join-Path $AppsDir "dxsdk\$s")) }
    $pairs
}

# 示例共用、包里却只放在别的示例目录下的文件（纯函数）：每项是包内路径 Member 与目标 To。
# PNTriangles11.hlsl 第 11 行与 DetailTessellation11.hlsl 第 9 行都 #include "AdaptiveTessellation.hlsl"，
# 7-Zip 列出的 DXSDK_Jun10.exe 包内这个文件只有 DecalTessellation11\ 下的一份（安装程序装到各示例
# 目录时复制），按示例目录解出时两个示例都缺它：fxc 报 "X1507: failed to open source file:
# 'AdaptiveTessellation.hlsl'"，PNTriangles11 以 DXUT 退出码 8 结束，DetailTessellation11 拿空的着色器
# 字节码继续执行而崩溃（0xC0000005）。D3DX11CompileFromFile 的 include 参数是 NULL，按主 .hlsl 所在
# 目录解析 #include，所以拷进两个示例目录。
# 同一类还有 DetailTessellation11 建设备时载入的五张底图：DetailTessellation11.cpp:125-134 的纹理表要
# Textures\rocks.jpg、stones.bmp、wall.jpg、wood.jpg、concrete.bmp，OnD3D11CreateDevice 逐张调
# D3DX11CreateShaderResourceViewFromFile，失败即返回 [参考: DXSDK_Jun10.exe 包内
# DXSDK/Samples/C++/Direct3D11/DetailTessellation11/DetailTessellation11.cpp:1171-1178]。包里这五个文件只在
# ParallaxOcclusionMapping\Media\ 下，安装程序按内嵌安装器 cab 里 manifest.csv 的 copy 行复制到
# Samples\Media\Textures\（manifest.csv 第 4194、4198、4201、4203、4205 行）；7-Zip 解包没有这一步，
# 示例找不到底图，以 DXUT 退出码 8 结束（设备建成回调失败）。
function Get-DxsdkSharedFileCopies {
    param([string]$AppsDir)
    $member = 'DXSDK\Samples\C++\Direct3D11\DecalTessellation11\AdaptiveTessellation.hlsl'
    foreach ($s in @('PNTriangles11', 'DetailTessellation11')) {
        [pscustomobject]@{ Member = $member; To = (Join-Path $AppsDir "dxsdk\$s\AdaptiveTessellation.hlsl") }
    }
    $pom = 'DXSDK\Samples\C++\Direct3D\ParallaxOcclusionMapping\Media'
    foreach ($f in @('rocks.jpg', 'stones.bmp', 'wall.jpg', 'wood.jpg', 'concrete.bmp')) {
        [pscustomobject]@{ Member = "$pom\$f"; To = (Join-Path $AppsDir "dxsdk\Media\Textures\$f") }
    }
}

# DXSDK 的 D3D11 示例：目标布局 <AppsDir>\dxsdk\{Bin\x86,Bin\x64,Media,Redist} 加 14 个示例目录
# <AppsDir>\dxsdk\<示例>\。示例的 .fx/.hlsl 在 Samples\C++\Direct3D11\<示例>\ 下，只解 Bin/Media
# 时示例以退出码 4 报找不到媒体文件（D3D9 的同类读数）。另把 Get-DxsdkSharedFileCopies 列出的共用
# 文件拷进示例目录与 Media\Textures\。已就位则 skip；缺时用 7-Zip 从 DXSDK_Jun10.exe 解出这些子目录，再移到位；
# 只缺共用文件时只解那几个文件。下载件缺省放在 <AppsDir>\dxsdk-jun10\；那里没有时
# 用 D3D9 已经在板上的一份 C:\rock5t\apps\d3d9\dxsdk-jun10\DXSDK_Jun10.exe。
function Invoke-PrepDxsdkSamples {
    param([string]$AppsDir, [string[]]$SevenZipPath)
    $binX86 = Join-Path $AppsDir 'dxsdk\Bin\x86'
    $binX64 = Join-Path $AppsDir 'dxsdk\Bin\x64'
    $media = Join-Path $AppsDir 'dxsdk\Media'
    $redist = Join-Path $AppsDir 'dxsdk\Redist'
    $samples = @(Get-DxsdkSampleDirs)
    $sampleDirs = @($samples | ForEach-Object { Join-Path $AppsDir "dxsdk\$_" })
    $missingSamples = @($sampleDirs | Where-Object { -not (Test-Path -LiteralPath $_) })
    $copies = @(Get-DxsdkSharedFileCopies -AppsDir $AppsDir)
    $missingCopies = @($copies | Where-Object { -not (Test-Path -LiteralPath $_.To) })
    $baseReady = (Test-Path -LiteralPath $binX86) -and (Test-Path -LiteralPath $binX64) -and
        (Test-Path -LiteralPath $media) -and (Test-Path -LiteralPath $redist) -and -not $missingSamples.Count
    if ($baseReady -and -not $missingCopies.Count) {
        Write-PrepLine 'dxsdk-samples' 'skip' "(already in place: $binX86, $binX64, $media, $redist, $($samples.Count) sample dirs, $($copies.Count) shared files)"
        return
    }
    $exe = Get-D11PrepSourcePath $AppsDir 'dxsdk-samples'
    $fromOther = ''
    if (-not (Test-Path -LiteralPath $exe)) {
        $alt = Join-Path 'C:\rock5t\apps\d3d9\dxsdk-jun10' 'DXSDK_Jun10.exe'
        if (Test-Path -LiteralPath $alt) { $exe = $alt; $fromOther = " (taken from $alt)" }
    }
    if (-not (Test-Path -LiteralPath $exe)) {
        Write-PrepLine 'dxsdk-samples' 'fail' "($exe not found; copy the downloaded file there)"
        return
    }
    $sz = Find-SevenZip $SevenZipPath
    if (-not $sz) {
        Write-PrepLine 'dxsdk-samples' 'fail' "(no 7-Zip found; extract DXSDK Samples\C++\Direct3D11 Bin, Samples\Media, Redist and the sample dirs on the PC and copy dxsdk\ over)"
        return
    }
    $tmp = Join-Path $AppsDir 'tmp-dxsdk11-extract'
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
    New-Item -ItemType Directory -Force (Join-Path $AppsDir 'dxsdk') | Out-Null
    $patterns = @($copies | ForEach-Object { $_.Member } | Select-Object -Unique)
    if (-not $baseReady) {
        $patterns = @('DXSDK\Samples\C++\Direct3D11\Bin\*', 'DXSDK\Samples\Media\*', 'DXSDK\Redist\*') +
            @($samples | ForEach-Object { "DXSDK\Samples\C++\Direct3D11\$_\*" }) + $patterns
    }
    & $sz x $exe "-o$tmp" -y @patterns | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-PrepLine 'dxsdk-samples' 'fail' "(7z exit $LASTEXITCODE extracting DXSDK_Jun10.exe$fromOther)"
        return
    }
    $done = @()
    if (-not $baseReady) {
        $srcBin = Join-Path $tmp 'DXSDK\Samples\C++\Direct3D11\Bin'
        $srcD3d11 = Join-Path $tmp 'DXSDK\Samples\C++\Direct3D11'
        $srcMedia = Join-Path $tmp 'DXSDK\Samples\Media'
        $srcRedist = Join-Path $tmp 'DXSDK\Redist'
        $pairs = @(Get-Dxsdk11MovePairs -SrcBin $srcBin -BinX86 $binX86 -BinX64 $binX64 -SrcMedia $srcMedia -Media $media `
            -SrcRedist $srcRedist -RedistDir $redist -SrcD3d11 $srcD3d11 -AppsDir $AppsDir -Samples $samples)
        foreach ($pair in $pairs) {
            $from = $pair[0]; $to = $pair[1]
            if (-not (Test-Path -LiteralPath $from)) { Write-PrepLine 'dxsdk-samples' 'fail' "($from missing after extraction)"; return }
            if (-not (Test-Path -LiteralPath $to)) {
                New-Item -ItemType Directory -Force (Split-Path -Parent $to) | Out-Null
                Move-Item -LiteralPath $from -Destination $to
            }
        }
        $nx = @(Get-ChildItem $binX86 -Filter '*.exe' -ErrorAction SilentlyContinue).Count
        $n6 = @(Get-ChildItem $binX64 -Filter '*.exe' -ErrorAction SilentlyContinue).Count
        $done += "$nx exe in Bin\x86, $n6 in Bin\x64, Media, Redist and $($samples.Count) sample dirs in place"
    }
    foreach ($c in $copies) {
        if (Test-Path -LiteralPath $c.To) { continue }
        $from = Join-Path $tmp $c.Member
        if (-not (Test-Path -LiteralPath $from)) { Write-PrepLine 'dxsdk-samples' 'fail' "($($c.Member) missing after extraction)"; return }
        New-Item -ItemType Directory -Force (Split-Path -Parent $c.To) | Out-Null
        Copy-Item -LiteralPath $from -Destination $c.To
        $done += "$(Split-Path -Leaf $c.To) copied to $(Split-Path -Parent $c.To)"
    }
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
    Write-PrepLine 'dxsdk-samples' 'ok' "(extracted with 7-Zip${fromOther}: $($done -join '; '))"
}

# x86 DXUT11 示例链接 VC++ 2010 运行库：14 个 exe 都导入 MSVCR100.dll，ComputeShaderSort11 另导入
# MSVCP100.dll（按 DXSDK_Jun10.exe 包内 Samples\C++\Direct3D11\Bin\x86\*.exe 的导入表核对）。
# 先从系统的 SysWOW64（x86 份）拷到 <AppsDir>\dxsdk\Bin\x86；源缺失时只注记，由调用处改从
# DXSDK 包里取（Expand-DxsdkVc10Runtime）。返回一段注记（以 "; " 开头），拼进 PREP 行的原因里。
function Copy-DxsdkX86Runtime {
    param([string]$BinX86, [string]$SourceDir)
    if (-not (Test-Path -LiteralPath $BinX86)) { return '; dxsdk\Bin\x86 missing, VC++ 2010 runtime not copied' }
    $copied = [Collections.Generic.List[string]]::new()
    $missing = [Collections.Generic.List[string]]::new()
    foreach ($dll in @('msvcr100.dll', 'msvcp100.dll')) {
        $to = Join-Path $BinX86 $dll
        if (Test-Path -LiteralPath $to) { continue }
        $from = Join-Path $SourceDir $dll
        if (Test-Path -LiteralPath $from) { Copy-Item -LiteralPath $from -Destination $to -Force; $copied.Add($dll) }
        else { $missing.Add($dll) }
    }
    $note = ''
    if ($copied.Count) { $note += '; copied to Bin\x86 from SysWOW64: ' + ($copied -join ', ') }
    if ($missing.Count) { $note += '; not in SysWOW64: ' + ($missing -join ', ') }
    $note
}

# VC++ 2010 运行库在 DXSDK_Jun10.exe 里的位置（纯函数，按架构给数据）。DXSDK_Jun10.exe 是带两个
# 内嵌 cab 的 PE：7-Zip 缺省只打开大的那个（DXSDK\ 下 3914 个文件，没有运行库），小的那个
# （7-Zip 用 -t# 列出的 3.cab，86207903 字节）放安装器文件，其中有 vc10redist_x86.exe 与
# vc10redist_x64.exe（VC++ 2010 Redistributable 10.0.30319.1，自解压 cab）。安装包里的
# vc_red.cab 带 F_CENTRAL_msvcr100_<架构> 与 F_CENTRAL_msvcp100_<架构>，改名即是两个 DLL。
# 以上成员名与大小按电脑上的同一份下载件用 7-Zip 列出核对。
function Get-Vc10RuntimeSpec {
    param([ValidateSet('x86', 'x64')][string]$Arch)
    [pscustomobject]@{
        Arch      = $Arch
        SystemDir = $(if ($Arch -eq 'x86') { 'SysWOW64' } else { 'System32' })
        RedistExe = "vc10redist_$Arch.exe"
        Members   = [ordered]@{ "F_CENTRAL_msvcr100_$Arch" = 'msvcr100.dll'; "F_CENTRAL_msvcp100_$Arch" = 'msvcp100.dll' }
    }
}

# 7-Zip "l -t# -slt" 的输出里取内嵌的 cab 名（纯函数），按大小从小到大排：放安装器文件的
# cab 比放 SDK 本体的小得多，先试小的，命中即停，少解几百 MB。
function Get-HiddenCabOrder {
    param([string[]]$SltLines)
    $items = [Collections.Generic.List[object]]::new()
    $cur = $null
    foreach ($l in $SltLines) {
        if ($l -match '^Path = (.+)$') { $cur = [pscustomobject]@{ Path = $Matches[1].Trim(); Size = -1L; Type = '' }; $items.Add($cur); continue }
        if ($null -eq $cur) { continue }
        if ($l -match '^Size = (\d+)$') { $cur.Size = [long]$Matches[1] }
        elseif ($l -match '^Type = (.*)$') { $cur.Type = $Matches[1].Trim() }
    }
    @($items | Where-Object { $_.Type -eq 'Cab' -or $_.Path -like '*.cab' } | Sort-Object Size | ForEach-Object { $_.Path })
}

# 从 DXSDK_Jun10.exe 取出 VC++ 2010 运行库的两个 DLL 放进 $BinDir（只解包，不运行安装包）：
# 内嵌 cab → vc10redist_<架构>.exe → vc_red.cab → F_CENTRAL_* 改名。中间文件放 $TmpDir，结束时删除。
# 返回 Ok（两个 DLL 都在 $BinDir）、Copied（这次放进去的 DLL）与 Why（失败原因，英文）。
function Expand-DxsdkVc10Runtime {
    param([string]$SevenZip, [string]$DxsdkExe, [string]$Arch, [string]$BinDir, [string]$TmpDir)
    $spec = Get-Vc10RuntimeSpec $Arch
    $copied = [Collections.Generic.List[string]]::new()
    $need = @($spec.Members.Values | Where-Object { -not (Test-Path -LiteralPath (Join-Path $BinDir $_)) })
    if (-not $need.Count) { return [pscustomobject]@{ Ok = $true; Copied = [string[]]@(); Why = '' } }
    if (Test-Path -LiteralPath $TmpDir) { Remove-Item -LiteralPath $TmpDir -Recurse -Force }
    New-Item -ItemType Directory -Force $TmpDir | Out-Null
    try {
        $redist = Join-Path $TmpDir $spec.RedistExe
        $slt = @(& $SevenZip l -t# -slt $DxsdkExe 2>&1 | ForEach-Object { "$_" })
        foreach ($cab in @(Get-HiddenCabOrder $slt)) {
            $cabDir = Join-Path $TmpDir 'cab'
            & $SevenZip e -t# $DxsdkExe "-o$cabDir" $cab -y | Out-Null
            $cabPath = Join-Path $cabDir $cab
            if (Test-Path -LiteralPath $cabPath) {
                & $SevenZip e $cabPath "-o$TmpDir" $spec.RedistExe -y | Out-Null
                Remove-Item -LiteralPath $cabDir -Recurse -Force -ErrorAction SilentlyContinue
            }
            if (Test-Path -LiteralPath $redist) { break }
        }
        if (-not (Test-Path -LiteralPath $redist)) {
            return [pscustomobject]@{ Ok = $false; Copied = [string[]]@(); Why = "$($spec.RedistExe) not found in the embedded cabs of $DxsdkExe" }
        }
        $vcDir = Join-Path $TmpDir 'vc'
        & $SevenZip e $redist "-o$vcDir" 'vc_red.cab' -r -y | Out-Null
        $vcCab = Join-Path $vcDir 'vc_red.cab'
        if (-not (Test-Path -LiteralPath $vcCab)) {
            return [pscustomobject]@{ Ok = $false; Copied = [string[]]@(); Why = "vc_red.cab not found in $($spec.RedistExe)" }
        }
        & $SevenZip e $vcCab "-o$vcDir" @($spec.Members.Keys) -y | Out-Null
        New-Item -ItemType Directory -Force $BinDir | Out-Null
        foreach ($m in $spec.Members.Keys) {
            $dll = $spec.Members[$m]
            $to = Join-Path $BinDir $dll
            if (Test-Path -LiteralPath $to) { continue }
            $from = Join-Path $vcDir $m
            if (-not (Test-Path -LiteralPath $from)) {
                return [pscustomobject]@{ Ok = $false; Copied = [string[]]$copied.ToArray(); Why = "$m not found in vc_red.cab of $($spec.RedistExe)" }
            }
            Copy-Item -LiteralPath $from -Destination $to -Force
            $copied.Add($dll)
        }
    } finally {
        Remove-Item -LiteralPath $TmpDir -Recurse -Force -ErrorAction SilentlyContinue
    }
    [pscustomobject]@{ Ok = $true; Copied = [string[]]$copied.ToArray(); Why = '' }
}

# DXUT11 示例运行前要有的 DLL（run 的前置检查用）。返回缺失项的说明，空数组表示齐全。
#   D3DX 与编译器运行库：d3dx11_43.dll、d3dx9_43.dll、d3dcompiler_43.dll（导入表都有），在系统目录。
#   VC++ 2010 运行库：msvcr100.dll、msvcp100.dll，在 exe 目录（prepare 放进 Bin\<架构>）或系统目录。
# x86 程序的系统目录是 SysWOW64，x64 程序是 System32。缺 VC++ 运行库时程序在加载阶段以
# 0xC0000135（STATUS_DLL_NOT_FOUND）退出，用户态驱动日志里没有它的段落，原因要在这里写清。
function Get-DxutRuntimeMissing {
    param([string]$Arch, [string]$BinDir, [string]$WinDir)
    $sys = $(if ($Arch -eq 'x86') { 'SysWOW64' } else { 'System32' })
    $missing = [Collections.Generic.List[string]]::new()
    foreach ($d in @('d3dx11_43.dll', 'd3dx9_43.dll', 'd3dcompiler_43.dll')) {
        if (-not (Test-Path -LiteralPath (Join-Path $WinDir "$sys\$d"))) { $missing.Add("$sys\$d") }
    }
    foreach ($d in @('msvcr100.dll', 'msvcp100.dll')) {
        if (-not (Test-Path -LiteralPath (Join-Path $BinDir $d)) -and -not (Test-Path -LiteralPath (Join-Path $WinDir "$sys\$d"))) {
            $missing.Add("$d (neither in Bin\$Arch nor in $sys)")
        }
    }
    [string[]]$missing.ToArray()
}

# DXSDK_Jun10.exe 的位置：本目录的下载件，没有时用 D3D9 测试放在开发板上的那一份。
function Find-DxsdkJun10Exe {
    param([string]$AppsDir)
    $exe = Get-D11PrepSourcePath $AppsDir 'dxsdk-samples'
    if (Test-Path -LiteralPath $exe) { return $exe }
    $alt = Join-Path 'C:\rock5t\apps\d3d9\dxsdk-jun10' 'DXSDK_Jun10.exe'
    if (Test-Path -LiteralPath $alt) { return $alt }
    ''
}

# x86 示例的 VC++ 2010 运行库就位：先从 SysWOW64 拷，SysWOW64 没有时从 DXSDK_Jun10.exe 解出。
# 返回 Note（拼进 PREP 行）与 Missing（仍缺的 DLL；不空时 dxsdk-redist 判 fail）。
function Install-DxsdkX86Runtime {
    param([string]$AppsDir, [string[]]$SevenZipPath)
    $binX86 = Join-Path $AppsDir 'dxsdk\Bin\x86'
    $note = Copy-DxsdkX86Runtime $binX86 (Join-Path $env:windir 'SysWOW64')
    $dlls = @('msvcr100.dll', 'msvcp100.dll')
    $missing = @($dlls | Where-Object { -not (Test-Path -LiteralPath (Join-Path $binX86 $_)) })
    if ((Test-Path -LiteralPath $binX86) -and $missing.Count) {
        $sz = Find-SevenZip $SevenZipPath
        $dx = Find-DxsdkJun10Exe $AppsDir
        if (-not $sz) { $note += '; no 7-Zip to take the VC++ 2010 x86 runtime out of DXSDK_Jun10.exe' }
        elseif (-not $dx) { $note += '; DXSDK_Jun10.exe not found, VC++ 2010 x86 runtime not extracted' }
        else {
            $r = Expand-DxsdkVc10Runtime -SevenZip $sz -DxsdkExe $dx -Arch 'x86' -BinDir $binX86 -TmpDir (Join-Path $AppsDir 'tmp-vc10-x86')
            if ($r.Copied.Count) { $note += '; extracted from DXSDK_Jun10.exe (vc10redist_x86.exe) to Bin\x86: ' + ($r.Copied -join ', ') }
            if (-not $r.Ok) { $note += "; VC++ 2010 x86 runtime extraction failed: $($r.Why)" }
        }
        $missing = @($dlls | Where-Object { -not (Test-Path -LiteralPath (Join-Path $binX86 $_)) })
    }
    [pscustomobject]@{ Note = $note; Missing = [string[]]$missing }
}

# D3DX 与 D3D 编译器的运行库（DXUT11 示例与全部示例的着色器编译要用）：
# d3dx11_43.dll、d3dx9_43.dll 与 d3dcompiler_43.dll。D3D9 的 dxsdk-redist 一项已经把 DXSETUP
# 装过一遍 [推断]；这里再查一次，缺时运行 dxsdk\Redist\DXSETUP.exe /silent，并补 x86 示例的
# VC++ 2010 运行库（Install-DxsdkX86Runtime）。跳过条件：System32 与 SysWOW64 两份都有。
# x86 运行库补不齐时本项判 fail：x86 示例会以 0xC0000135 退出。
function Invoke-PrepDxsdkRedist {
    param([string]$AppsDir, [string[]]$SevenZipPath)
    $x86 = Install-DxsdkX86Runtime -AppsDir $AppsDir -SevenZipPath $SevenZipPath
    $x86Note = $x86.Note
    # x86 示例缺 VC++ 2010 运行库时在加载阶段以 0xC0000135 退出：这一项判 fail，原因写缺的 DLL。
    if ($x86.Missing.Count) { $x86Note += '; x86 samples cannot start, missing in Bin\x86: ' + ($x86.Missing -join ', ') }
    $dlls = @('d3dx11_43.dll', 'd3dx9_43.dll', 'd3dcompiler_43.dll')
    $missing = [Collections.Generic.List[string]]::new()
    foreach ($d in $dlls) {
        foreach ($dir in @('System32', 'SysWOW64')) {
            $p = Join-Path $env:windir "$dir\$d"
            if (-not (Test-Path -LiteralPath $p)) { $missing.Add("$dir\$d") }
        }
    }
    $rtStatus = $(if ($x86.Missing.Count) { 'fail' } else { 'skip' })
    if (-not $missing.Count) { Write-PrepLine 'dxsdk-redist' $rtStatus "(d3dx11_43.dll, d3dx9_43.dll and d3dcompiler_43.dll already present in System32 and SysWOW64)$x86Note"; return }
    $setup = Get-D11PrepSourcePath $AppsDir 'dxsdk-redist'
    if (-not (Test-Path -LiteralPath $setup)) {
        Write-PrepLine 'dxsdk-redist' 'fail' "($setup not found; run prepare dxsdk-samples first; missing: $($missing -join ', '))$x86Note"
        return
    }
    $p = Start-Process -FilePath $setup -ArgumentList '/silent' -Wait -PassThru
    if ($p.ExitCode -ne 0) { Write-PrepLine 'dxsdk-redist' 'fail' "(DXSETUP /silent exit $($p.ExitCode))$x86Note"; return }
    $still = [Collections.Generic.List[string]]::new()
    foreach ($d in $dlls) {
        foreach ($dir in @('System32', 'SysWOW64')) {
            $q = Join-Path $env:windir "$dir\$d"
            if (-not (Test-Path -LiteralPath $q)) { $still.Add("$dir\$d") }
        }
    }
    if ($still.Count) { Write-PrepLine 'dxsdk-redist' 'fail' "(DXSETUP exit 0 but still missing: $($still -join ', '))$x86Note"; return }
    $note = $x86Note
    if (-not (Test-Path -LiteralPath (Join-Path $env:windir 'System32\msvcr100.dll'))) {
        $note += ' (note: System32\msvcr100.dll missing, x64 DXUT11 samples need the VC++ 2010 runtime)'
    }
    $okStatus = $(if ($x86.Missing.Count) { 'fail' } else { 'ok' })
    Write-PrepLine 'dxsdk-redist' $okStatus "(DXSETUP /silent installed d3dx11_43, d3dx9_43 and d3dcompiler_43)$note"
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
        if (Test-Path -LiteralPath $DestDir) { $count = @(Get-ChildItem -LiteralPath $DestDir -Recurse -File -ErrorAction SilentlyContinue).Count }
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

# Unigine 主程序的候选位置（纯函数），按顺序排列，取第一个存在的：
#   1. <AppsDir>\install\<名字>\<InstallRel>：prepare 用 /DIR 或 INSTALLDIR 指定的目录；
#   2. $ShortcutRoots 下的 <InstallRel>：安装程序建的桌面快捷方式指向的安装根（Get-ShortcutAppRoot）；
#   3. $ProgramDirs 下的 <DefaultDir>\<InstallRel>：安装程序的缺省目录（Program Files 与
#      Program Files (x86) 都列，32 位安装程序在 64 位系统上装到后者）；
#   4. D3d9Reuse 为真时 <D3d9AppsDir>\install\<名字>\<InstallRel>：d9-apps.ps1 装好的同一份。
#      同一个 MSI 产品已经装过时，再次 msiexec /i 只进入维护模式，不往新的 INSTALLDIR 装文件
#      （开发板上 D3D11 的 Tropics 安装 900 秒后被看门狗结束，目标目录里没有 Tropics.exe）。
function Get-UnigineExeCandidates {
    param([object]$App, [string]$AppsDir, [string[]]$ShortcutRoots = @(), [string[]]$ProgramDirs = @(),
        [string]$D3d9AppsDir = '')
    $out = [Collections.Generic.List[string]]::new()
    $out.Add((Join-Path $AppsDir "install\$($App.Name)\$($App.InstallRel)"))
    foreach ($r in $ShortcutRoots) { if ($r) { $out.Add((Join-Path $r $App.InstallRel)) } }
    if ($App.DefaultDir) {
        foreach ($p in $ProgramDirs) { if ($p) { $out.Add((Join-Path $p "$($App.DefaultDir)\$($App.InstallRel)")) } }
    }
    if ($App.D3d9Reuse -and $D3d9AppsDir) { $out.Add((Join-Path $D3d9AppsDir "install\$($App.Name)\$($App.InstallRel)")) }
    @($out | Select-Object -Unique)
}

# 快捷方式目标到安装根（纯函数）：Heaven 与 Valley 的快捷方式指向安装根下的 .bat，Superposition 的
# 指向 bin\launcher.exe；目标在 bin 目录里时取上两级，否则取上一级。
function Get-ShortcutAppRoot {
    param([string]$Target)
    if (-not $Target) { return '' }
    $dir = Split-Path -Parent $Target
    if ((Split-Path -Leaf $dir) -ieq 'bin') { return (Split-Path -Parent $dir) }
    $dir
}

# 读公共桌面与各用户桌面上名为 $Shortcut 的快捷方式，返回各自的安装根（读不到时返回空数组）。
function Get-UnigineShortcutRoots {
    param([string]$Shortcut)
    if (-not $Shortcut) { return @() }
    $dirs = @([Environment]::GetFolderPath('CommonDesktopDirectory')) +
        @(Get-ChildItem -Path 'C:\Users\*\Desktop' -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
    $roots = @()
    try { $shell = New-Object -ComObject WScript.Shell } catch { return @() }
    foreach ($d in $dirs) {
        $lnk = Join-Path $d $Shortcut
        if (-not (Test-Path -LiteralPath $lnk)) { continue }
        try { $roots += Get-ShortcutAppRoot ($shell.CreateShortcut($lnk).TargetPath) } catch { }
    }
    @($roots | Where-Object { $_ } | Select-Object -Unique)
}

# Unigine 主程序：按 Get-UnigineExeCandidates 的顺序取第一个存在的。Found 为空时 Candidates 是查过的位置。
function Find-UnigineExe {
    param([object]$App, [string]$AppsDir)
    $pd = @($env:ProgramFiles, ${env:ProgramFiles(x86)})
    $d9 = Join-Path (Split-Path -Parent $AppsDir) 'd3d9'
    $cand = @(Get-UnigineExeCandidates -App $App -AppsDir $AppsDir -ShortcutRoots (Get-UnigineShortcutRoots $App.Shortcut) `
        -ProgramDirs $pd -D3d9AppsDir $d9)
    $found = @($cand | Where-Object { Test-Path -LiteralPath $_ }) | Select-Object -First 1
    [pscustomobject]@{ Found = [string]$found; Candidates = $cand }
}

# Unigine 的 MSI（Tropics、Sanctuary）：msiexec 指定 INSTALLDIR 安装到 <AppsDir>\install\<名字>。
# 主程序已在任一候选位置（含 D3D9 装好的一份）则 skip；msiexec 退出码 0 与 3010（重启请求）都算装好；
# 看门狗结束时只要主程序到位也算装好。
function Invoke-PrepUnigineMsi {
    param([string]$AppsDir, [string]$Item)
    $msi = Get-D11PrepSourcePath $AppsDir $Item
    $app = Get-D3d11AppCatalog | Where-Object { $_.Name -eq $Item } | Select-Object -First 1
    $dest = Join-Path $AppsDir "install\$Item"
    $destExe = Join-Path $dest $app.InstallRel
    $have = Find-UnigineExe $app $AppsDir
    if ($have.Found) { Write-PrepLine $Item 'skip' "($($have.Found) already installed; run uses it)"; return }
    if (-not (Test-Path -LiteralPath $msi)) { Write-PrepLine $Item 'fail' "not downloaded"; return }
    New-Item -ItemType Directory -Force $dest | Out-Null
    $p = Start-Process -FilePath 'msiexec.exe' -ArgumentList "/i `"$msi`" INSTALLDIR=`"$dest`" /qn /norestart" -PassThru
    $w = Wait-MsiInstall -Process $p -MainExe $destExe -DestDir $dest
    $why = switch ($w.Kind) {
        'exited'  { "msiexec exit $($w.ExitCode)" }
        'stop'    { 'stopped alredist.exe and msiexec after the main program appeared and the file count settled; msiserver stopped' }
        'timeout' { 'stopped at the 900 s limit (alredist.exe and msiexec killed, msiserver stopped)' }
    }
    if (-not (Test-Path -LiteralPath $destExe)) { Write-PrepLine $Item 'fail' "($why, but $destExe missing)"; return }
    if ($w.Kind -eq 'exited' -and $w.ExitCode -ne 0 -and $w.ExitCode -ne 3010) { Write-PrepLine $Item 'fail' "($why)"; return }
    Write-PrepLine $Item 'ok' "($why; $destExe in place)"
}

# Unigine 的 Inno Setup 安装包（Heaven、Valley、Superposition）：/VERYSILENT /SUPPRESSMSGBOXES
# /NORESTART /DIR=<目标目录>，等安装器自己退出。安装器二进制带 Inno Setup 的版本信息
# （7-Zip 读到 "This installation was built with Inno Setup."），三个开关是 Inno Setup 的常规
# 静默参数。主程序已在任一候选位置（Get-UnigineExeCandidates）则 skip。装完仍找不到时，原因里
# 列出查过的位置与目标目录顶层的文件，便于按实际布局改程序表。
# 下载件不在时写 "PREP <名字> fail not downloaded"，不阻塞其它项。
function Invoke-PrepInno {
    param([string]$AppsDir, [string]$Item)
    $src = Get-D11PrepSourcePath $AppsDir $Item
    $app = Get-D3d11AppCatalog | Where-Object { $_.Name -eq $Item } | Select-Object -First 1
    $dest = Join-Path $AppsDir "install\$Item"
    $have = Find-UnigineExe $app $AppsDir
    if ($have.Found) { Write-PrepLine $Item 'skip' "($($have.Found) already installed; run uses it)"; return }
    if (-not (Test-Path -LiteralPath $src)) { Write-PrepLine $Item 'fail' "not downloaded"; return }
    New-Item -ItemType Directory -Force $dest | Out-Null
    $p = Start-Process -FilePath $src -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/DIR=`"$dest`"" -Wait -PassThru
    $have = Find-UnigineExe $app $AppsDir
    if (-not $have.Found) {
        $top = @(Get-ChildItem -LiteralPath $dest -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }) -join ', '
        Write-PrepLine $Item 'fail' "(installer exit $($p.ExitCode), but $($app.InstallRel) not found in: $($have.Candidates -join '; '); top level of ${dest}: $top)"
        return
    }
    Write-PrepLine $Item 'ok' "(installer exit $($p.ExitCode); $($have.Found) in place)"
}

function Invoke-BoardPrepare {
    param([string]$AppsDir, [string]$Name, [string[]]$SevenZipPath)
    $all = @('dxsdk-samples', 'dxsdk-redist', 'unigine-heaven', 'unigine-valley', 'unigine-superposition',
        'unigine-tropics', 'unigine-sanctuary')
    $items = if ($Name) { @($Name) } else { $all }
    foreach ($it in $items) {
        if ($all -notcontains $it) { throw "unknown prepare item '$it'; valid: $($all -join ', ')" }
        switch ($it) {
            'dxsdk-samples'          { Invoke-PrepDxsdkSamples $AppsDir $SevenZipPath }
            'dxsdk-redist'           { Invoke-PrepDxsdkRedist $AppsDir $SevenZipPath }
            'unigine-heaven'         { Invoke-PrepInno $AppsDir $it }
            'unigine-valley'         { Invoke-PrepInno $AppsDir $it }
            'unigine-superposition'  { Invoke-PrepInno $AppsDir $it }
            'unigine-tropics'        { Invoke-PrepUnigineMsi $AppsDir $it }
            'unigine-sanctuary'      { Invoke-PrepUnigineMsi $AppsDir $it }
        }
    }
}

# ---- run：会话 1 经一次性计划任务运行一个程序并收集证据 ----

# 计划任务动作 cmd.exe 的参数（写法与 tools/run-stage2-t4b.ps1 的 Get-Session1CmdArgs 相同）：
# /d 不执行用户的 AutoRun；/v:on + !ERRORLEVEL! 延迟展开，退出码一并写进输出文件。
# set 与 exe 在同一个 cmd 行里：先设放行变量（RK_UMD_ALLOW）再运行程序；不给 -NoFl11Env 时
# 再设 RK_UMD_FL11=1；-Trace 时设 RK_UMD_VERBOSE=1。变量之间不留空格：cmd 把 "&" 前的空格
# 算进取值，`set RK_UMD_FL11=1 & set ...` 取到的是 "1 "，驱动按非 1 处理。
function Get-RunCmdString {
    param([string]$Exe, [string]$ExeArgs, [string]$OutFile, [string]$LeafName, [bool]$Trace = $false,
        [bool]$NoFl11Env = $false)
    $pre = ''
    if ($Trace) { $pre += 'set RK_UMD_VERBOSE=1& ' }
    if (-not $NoFl11Env) { $pre += 'set RK_UMD_FL11=1& ' }
    $pre += "set RK_UMD_ALLOW=$LeafName& "
    $inner = "$pre`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo APP_EXIT_!ERRORLEVEL! >> `"$OutFile`""
    return "/d /v:on /c `"$inner`""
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

function Get-KernelLogLineCount {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes -or -not $Bytes.Length) { return 0 }
    $t = [Text.Encoding]::UTF8.GetString($Bytes)
    @($t -split "`r?`n" | Where-Object { $_ -ne '' }).Count
}

function Get-BoardConsoleUser {
    try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}

# 按程序名解析 exe 路径与架构。DXUT11 与控制台示例的 {arch} 换成 -Arch 的值；
# Unigine 的架构固定，按 Find-UnigineExe 的候选顺序取第一个存在的（都不存在时取第一个候选，
# 由调用处报找不到），工作目录是主程序所在目录（-data_path 相对它）。
function Resolve-D3d11AppExe {
    param([object]$App, [string]$AppsDir, [string]$Arch)
    if ($App.Name -like 'dxut11-*') {
        $rel = $App.Exe -replace '\{arch\}', $Arch
        return (Join-Path $AppsDir $rel)
    }
    if ($App.Name -like 'unigine-*') {
        $u = Find-UnigineExe $App $AppsDir
        if ($u.Found) { return $u.Found }
        return $u.Candidates[0]
    }
    return (Join-Path $AppsDir $App.Exe)
}

# DXUT11 示例的命令行（参数含义与出处见 testing.md，按 DXUT11 的 DXUT.cpp 核对）：
# -windowed 窗口模式，-forcevsync:0 关垂直同步，-width/-height 窗口 640x480，
# -quitafterframe:900 渲染满 900 帧后自动退出，-noerrormsgboxes 不弹错误对话框，
# -adapter:<n> 指定 DXGI 适配器序号，-forcefeaturelevel:D3D_FEATURE_LEVEL_11_0 要求 11_0
# （运行时按 11_0 建设备；缺省最高档 11_1 已含 11_0，不依赖测试开关）。D3D11 不用 -forcehal（那是 D3D9 的参数）。
function Get-Dxut11AppArgs {
    param([int]$Adapter)
    return "-windowed -forcevsync:0 -width:640 -height:480 -quitafterframe:900 -noerrormsgboxes -adapter:$Adapter -forcefeaturelevel:D3D_FEATURE_LEVEL_11_0"
}

# 程序的运行参数：DXUT11 示例由 Get-Dxut11AppArgs 按适配器序号生成；其余程序用清单里的 Args
# （Unigine 的 -video_app direct3d11 等在这里生效；两个控制台示例不带参数）。
function Get-D3d11AppArgs {
    param([object]$App, [int]$Adapter)
    if ($App.Kind -eq 'dxut') { return (Get-Dxut11AppArgs $Adapter) }
    return [string]$App.Args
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
function Invoke-BoardRun {
    param([string]$AppsDir, [string]$Name, [string]$Arch, [int]$Adapter, [int]$TimeoutSec, [bool]$Trace,
        [bool]$NoFl11Env, [string]$OutDir, [string]$KernelLog, [string]$UmdLogDir)
    $apps = Get-D3d11AppCatalog
    $app = $apps | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1
    if ($null -eq $app) { throw "unknown program '$Name'; valid names: $($apps.Name -join ', ')" }
    if ($app.Kind -eq 'edge') {
        "APP $($app.Name) RESULT info this program is started by tools/board/r-edge-webgpu.sh, not by run (see testing.md)"
        return
    }
    $archUsed = $(if ($app.Name -like 'dxut11-*') { $Arch } else { $app.Archs })
    $timeout = $(if ($TimeoutSec -gt 0) { $TimeoutSec } else { $app.TimeoutSec })
    $leaf = $app.ExeLeaf
    $consoleUser = Get-BoardConsoleUser
    if (-not $consoleUser) {
        "APP $($app.Name) RESULT info no console user (Win32_ComputerSystem.UserName empty): the interactive session 1 needs a user logged on at the board console"
        return
    }
    $exe = Resolve-D3d11AppExe $app $AppsDir $Arch
    if (-not (Test-Path -LiteralPath $exe)) {
        $where = $exe
        if ($app.Name -like 'unigine-*') { $where = "$($app.InstallRel) (searched: $((Find-UnigineExe $app $AppsDir).Candidates -join '; '))" }
        "APP $($app.Name) RESULT info $where not found; run the prepare items for this program first (see testing.md)"
        return
    }
    # DXUT11 示例与控制台示例要 D3DX 与 D3D 编译器的运行库和 VC++ 2010 运行库（prepare dxsdk-redist
    # 安装）。缺时记 fail 并写出缺的文件名，不运行：缺 VC++ 运行库的程序在加载阶段以 0xC0000135 退出，
    # 用户态驱动日志里没有它的段落，结论行只能写成"没走 D3D11 入口"，看不出原因。
    if ($app.Name -like 'dxut11-*') {
        $rtMissing = @(Get-DxutRuntimeMissing -Arch $archUsed -BinDir (Split-Path -Parent $exe) -WinDir $env:windir)
        if ($rtMissing.Count) {
            "APP $($app.Name) RESULT fail missing $($rtMissing -join ', ') (run prepare dxsdk-redist first; see testing.md)"
            return
        }
    }
    $stamp = Get-Date -Format 'HHmmss'
    $runDir = Join-Path $OutDir "$($app.Name)-$stamp"
    New-Item -ItemType Directory -Force $runDir | Out-Null
    "=== $($app.Name) ($archUsed) : kind=$($app.Kind) timeout=${timeout}s adapter=$Adapter trace=$Trace fl11env=$(-not $NoFl11Env)"
    "picture: $($app.Picture)"
    if ($app.Reserve) { "NOTE: this program is on the reservation list (see testing.md); run only with the maintainer ready and judge from Linkr screenshots" }
    if ($app.Name -eq 'unigine-superposition') { "NOTE: the vendor asks for 2 GB of video memory; if the board cannot fit it, record the result as info with the read value (see testing.md)" }
    $exeArgs = Get-D3d11AppArgs $app $Adapter
    $outFile = Join-Path $runDir 'app-out.txt'
    $taskName = "rock5t-d11apps-$stamp"

    $kmdBeforeBytes = Read-KernelLogBytes $KernelLog
    $from = Get-KernelLogLineCount $kmdBeforeBytes
    $t0 = Get-Date
    $startTick = [Environment]::TickCount64
    "start $(Get-Date -Format HH:mm:ss.fff) kmd_line $from out_dir $runDir"
    "cmd: `"$exe`" $exeArgs"

    $procName = [IO.Path]::GetFileNameWithoutExtension($leaf)
    $watchPid = 0
    $lastCpu = -1.0
    $lastCpuChange = Get-Date
    $registered = $false
    $timedOut = $false
    $stalled = $false
    $runErr = ''
    $lastTaskResult = $null
    try {
        $workingDir = Split-Path -Parent $exe
        $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument (Get-RunCmdString $exe $exeArgs $outFile $leaf $Trace $NoFl11Env) -WorkingDirectory $workingDir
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
                }
            } elseif ($app.Kind -ne 'until-kill') {
                # DXUT 示例与控制台示例都看：断言弹窗或参考设备对话框期间进程 CPU 时间冻结。
                $p = Get-Process -Id $watchPid -ErrorAction SilentlyContinue
                if ($p) {
                    $d = Get-StallDecision -CpuNow $p.CPU -CpuLast $lastCpu -LastChange $lastCpuChange -Now (Get-Date)
                    if ($d -eq 'advance') { $lastCpu = $p.CPU; $lastCpuChange = Get-Date }
                    elseif ($d -eq 'stalled') {
                        $stalled = $true
                        "proc watch: STALLED pid $watchPid cpu=$($p.CPU) unchanged for 30 s (assertion or reference-device dialog); stopping"
                        break
                    }
                }
            }
            if ($sw.Elapsed.TotalSeconds -ge $timeout) { break }
            Start-Sleep -Milliseconds 500
        }
        if ($stalled) { "CPU STALL -> stopping the task and the process" }
        elseif ($st -eq 'Running') { $timedOut = $true; "TIME LIMIT ${timeout}s -> stopping the task" }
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

    # 退出码从输出文件的 APP_EXIT_ 行取。程序输出按行流式读，控制台示例的失败行同时计数。
    $appReadSw = [Diagnostics.Stopwatch]::StartNew()
    $appSummary = [pscustomobject]@{
        TotalLines = 0; Head = [string[]]@(); Tail = [string[]]@(); ExitCode = '-1'
        FailCount = 0; FailFirstLine = ''; FailCode = ''
    }
    if (Test-Path -LiteralPath $outFile) {
        $appSummary = Read-AppOutput -Path $outFile -OutputFailPattern $app.OutputFailPattern -TailLines 4
    }
    $appReadSw.Stop()
    $exitCode = $appSummary.ExitCode
    $elapsed = [int]((Get-Date) - $t0).TotalSeconds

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

    # 应用程序事件日志：运行窗口里的 1000/1001，渲染成单行文本再交判定。
    $eventLines = @()
    try {
        $ev = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000, 1001; StartTime = $t0.AddSeconds(-5) } -ErrorAction SilentlyContinue)
        foreach ($e in $ev) {
            $props = @($e.Properties | ForEach-Object { "$($_.Value)" })
            $eventLines += Format-AppCrashEvent -Id $e.Id -Time $e.TimeCreated.ToString('HH:mm:ss') -Message $e.Message -Properties $props
        }
    } catch { }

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

    "app: $($appSummary.TotalLines) lines, fail lines $($appSummary.FailCount), read in $([math]::Round($appReadSw.Elapsed.TotalSeconds, 1))s"
    foreach ($l in $appSummary.Head) { "  app: $l" }
    foreach ($l in $appSummary.Tail) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  app tail: $l"
    }
    if ($appSummary.FailCount -gt 0) {
        $fl = $appSummary.FailFirstLine
        if ($fl.Length -gt 220) { $fl = $fl.Substring(0, 220) }
        "  app fail first: $fl"
    }
    "umd: files with a section for this process: $umdFiles, sections: $umdSections"
    $umdKey = @($umdLines | Where-Object { $_ -match 'OpenAdapter10|CreateDevice|DestroyDevice|runtime accepted|panfrost screen|device pipeline level' } | Select-Object -First 14)
    foreach ($l in $umdKey) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  umd: $l"
    }
    if (-not $umdKey.Count) { '  umd: no OpenAdapter/CreateDevice/runtime accepted lines for this process' }
    foreach ($l in @($eventLines | Select-Object -First 5)) {
        if ($l.Length -gt 400) { $l = $l.Substring(0, 400) }
        "  event: $l"
    }
    if (-not $eventLines.Count) { '  event: none (no 1000/1001 in the Application log during the run window)' }
    $eLines = @($seg | Where-Object { $_ -match '\] E ' })
    $fLines = @(Select-KernelFaultLines $seg)
    $pLines = @(Select-PresentRejectLines $seg)
    "kmd: segment $($seg.Count) lines, E=$($eLines.Count), faults/tdr=$($fLines.Count), rejected Present=$($pLines.Count)"
    foreach ($l in @($fLines | Select-Object -First 5)) {
        if ($l.Length -gt 220) { $l = $l.Substring(0, 220) }
        "  kmd: $l"
    }
    foreach ($l in @($pLines | Select-Object -First 3)) {
        if ($l.Length -gt 400) { $l = $l.Substring(0, 400) }
        "  kmd present: $l"
    }
    $pNote = Get-PresentCopyNote $seg
    if ($pNote) { "  kmd note: $pNote" }
    if ($runErr) { "task error: $runErr" }
    if ($null -ne $lastTaskResult) { ('task last result 0x{0:X8}' -f [uint32]$lastTaskResult) }

    $level = Get-D3d11PipelineLevel $umdLines
    $v = Get-D3d11AppVerdict -Kind $app.Kind -AutoExit $app.AutoExit -UmdLines $umdLines -EventLines $eventLines `
        -KernelLines $seg -ProcessName $leaf -LevelLine $level -ExitCode $exitCode -TimedOut $timedOut `
        -Stalled $stalled -FailCount $appSummary.FailCount -FailFirstLine $appSummary.FailFirstLine -ElapsedSec $elapsed
    "exit $exitCode timedout=$timedOut stalled=$stalled elapsed=${elapsed}s kind=$($app.Kind) level=$(if ($level) { $level } else { 'none' })"
    "APP $($app.Name) RESULT $($v.Result) $($v.Reason)"
}

# ---- list ----

function Show-BoardList {
    $apps = Get-D3d11AppCatalog
    "D3D11 app catalog (run/prepare names; picture rules and criteria in docs/d3d11/validation/samples-apps/testing.md)"
    "name                              arch     reserve  timeout  auto-exit  picture"
    foreach ($a in $apps) {
        '{0,-33} {1,-8} {2,-8} {3,-8} {4,-10} {5}' -f $a.Name, $a.Archs, $(if ($a.Reserve) { 'yes' } else { 'no' }), "$($a.TimeoutSec)s", $a.AutoExit, $a.Picture
    }
    "prepare-only items: dxsdk-samples, dxsdk-redist"
    "edge-webgpu-compat is started by tools/board/r-edge-webgpu.sh, not by run"
}

# ---- 主流程 ----

switch ($Command) {
    'list'    { Show-BoardList }
    'prepare' { Invoke-BoardPrepare -AppsDir $AppsDir -Name $Name -SevenZipPath $SevenZipPath }
    'run'     {
        if (-not $Name) { throw 'run needs a program name; see the list from: d11-apps.ps1 list' }
        # 要预约的程序先过拦截：不带 -Reserved 时打印拒绝行并以退出码 1 结束，不做任何准备。
        $gateApp = @(Get-D3d11AppCatalog | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1)
        if ($gateApp.Count) {
            $gate = Get-ReservationDecision -Name $gateApp[0].Name -Reserve $gateApp[0].Reserve -Reserved:$Reserved
            foreach ($l in $gate.Lines) { $l }
            if ($gate.Refused) { exit 1 }
        }
        . (Find-KernelFaultsLib)
        . (Find-KernelLogSegmentLib)
        Invoke-BoardRun -AppsDir $AppsDir -Name $Name -Arch $Arch -Adapter $Adapter -TimeoutSec $TimeoutSec `
            -Trace:$Trace -NoFl11Env:$NoFl11Env -OutDir $OutDir -KernelLog $KernelLog -UmdLogDir $UmdLogDir
    }
    default   { throw "unknown command '$Command'; use list, prepare or run" }
}
