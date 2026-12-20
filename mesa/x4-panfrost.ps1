# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  gpu-win 的 Gallium panfrost 在 Windows arm64 上的试编——meson setup + ninja -k 0，
  原始报错存档、按类别统计（文件数 / 报错数 / 类别）。

.DESCRIPTION
  - 源码：-Src 指定，缺省 mesa\src\mesa-26.0.8（主源码树）。要试编另一份 worktree 就用 -Src 指过去。
    主工作区 mesa\src\mesa-26.0.8 与 gpu-win 分支不改动（可能有别的工作正在使用）。
  - 构建目录缺省 mesa\build\x4-panfrost-arm64；-BuildDir 可改（并行的工作各用自己的目录），不碰 PanVK / GL / d3d10umd 档的构建目录与 mesa\out\。
  - meson 档 = PanVK 主档原样（cross\aarch64-clangcl.txt + build-x64-clangcl.txt、winshim、pregen、
    panthor-win=enabled、--wrap-mode=nodownload），只换 -Dgallium-drivers=panfrost（vulkan-drivers 保留
    panfrost：with_panthor_win 在根 meson.build 要求 with_panfrost_vk，空着 winshim include、WDDM
    kmod 后端、HAVE_LIBDRM 三样全丢，gallium 侧报错会失真）。配置阶段不做任何 meson 改动；需要绕挡时
    只在 x4-panfrost 分支上改源码，脚本不改源码。
  - ninja -k 0：一路编到底拿全量报错；原始输出原样存
    mesa\build\x4-panfrost-arm64\x4-build.log（UTF-8 无 BOM），控制台同步滚动。
  - 编完按报错归类打印统计：类别 / 文件数 / 报错数 + 每类文件清单 + panfrost 两目录的
    .c 覆盖核对（"出了 .obj"还是"有自己报错"还是"没被编到"）。类别归并顺序：sync → libdrm →
    renderonly/dmabuf/winsys → pan_kmod fd 入口 → POSIX → 编译器方言 → 其它（一条报错只进第一类）。
  - -Clean：meson setup --wipe（会清空整个构建目录，连同 x4-build.log 与手存在里面的其它日志，要留证先拷走）。不传 -Clean 且已有 build.ninja 则只重跑 ninja（增量，垫片轮询用）。
  - -ConfigureOnly：只 setup 不编。脚本退出码 = ninja 退出码（报错是预期产出，-k 0 不中断）。
  - -D3d10umd：panfrost 主档 + d3d10umd 前端出 rk3588gpu_umd.dll。gallium-drivers 换 panfrost,softpipe
    （根 meson.build 要求配 swrast；softpipe 兼作 RK_D3D10_SW=1 的软件对照屏）+ -Dgallium-d3d10umd=true +
    build-tests=false（照 build.ps1 先例）；WDK 头 INCLUDE 前插照 build.ps1 的做法；缺省目录换 x4-d3d10-arm64；
    ninja 退出码 0 时产物两份拷 mesa\out\<时间戳>-x4umd\arm64\。不带时行为一字不变。
  - -Arch x64（只配 -D3d10umd）：同一份源码编 x64 的 WDDM 版 UMD（panfrost + WDDM kmod 后端 + d3d10umd，
    板上给 x64 仿真进程用，经 ARM64X 转发 DLL umdfwd\ 装进去；不是 PC 测试用的软件档——meson 参数与 arm64 档逐字相同，
    RK_D3D10_SW=1 才走 softpipe）。环境 vcvarsall x64；按"x64 → x64 交叉"配（交叉文件由本脚本生成在构建目录旁
    <构建目录>.x86_64-cross.txt，编译参数 / 混合 CRT 链接参数照 cross\aarch64-clangcl.txt 只换 target 与 cpu）：
    meson.is_cross_build() 为真，d3d10umd 的版本资源（targets\d3d10umd\meson.build）照编，与 arm64 那份同版本；
    needs_exe_wrapper = false（主机能跑 x64，can_run_host_binaries 与原生档相同）。缺省目录 x4-d3d10-x64；产物
    mesa\out\<时间戳>-x4umd\x64\rk3588gpu_umd_x64.dll + libgallium_d3d10.dll。两档产物目录都另写 source.txt
    （源码 HEAD 与是否有未提交改动），tools\build.ps1 据此核两份 UMD 是否出自同一提交。
  - -Arch x86（只配 -D3d10umd）：照 x64 档编 32 位 x86 的 WDDM 版 UMD，板上给 WoW64 下的 32 位进程用
    （INF 的 UserModeDriverNameWow 直接指向它，不经转发 DLL）。meson 参数与 arm64 档逐字相同；环境 vcvarsall x64_x86
    （x64 主机工具、x86 目标，LIB = MSVC / SDK 的 x86 库）；交叉文件生成在构建目录旁 <构建目录>.i686-cross.txt，
    只换 --target=i686-pc-windows-msvc 与 [host_machine]（cpu_family x86）；needs_exe_wrapper = false。
    缺省目录 x4-d3d10-x86；产物 mesa\out\<时间戳>-x4umd\x86\rk3588gpu_umd_x86.dll + libgallium_d3d10.dll + source.txt。
  - -DriverDir：共享契约头（rk3588gpu_wddm.h、rk3588gpu_uapi.h）所在的 driver\ 目录，传给 mesa 的
    -Drk3588gpu-driver-dir，用于按另一棵工作树的内核头编译；做法与 mesa\build.ps1 的同名参数相同：不给时不传，
    构建目录已配置且存的值不同时运行一次 meson configure，只改这一项。
  - -Release：出包档的 D3D10/11 用户态驱动：meson 改用 --buildtype=release 与 -Db_ndebug=true，编译时定义
    NDEBUG（同时关掉 assert 与 NIR 每个 pass 之后的校验）；开发档（不给本开关）仍 --buildtype=debugoptimized。
    已配置的目录按 meson-info\intro-buildoptions.json 里存的 buildtype 与 b_ndebug 判断，不同时先运行一次
    meson configure 只改这两项（同 mesa\build.ps1 的写法）。
.EXAMPLE
  pwsh -File mesa\x4-panfrost.ps1
  pwsh -File mesa\x4-panfrost.ps1 -Clean
  pwsh -File mesa\x4-panfrost.ps1 -Src mesa\src\mesa-pf2 -BuildDir mesa\build\x4-pf2-arm64
  pwsh -File mesa\x4-panfrost.ps1 -D3d10umd -Src mesa\src\mesa-pf -BuildDir mesa\build\x4-d3d10-arm64
  pwsh -File mesa\x4-panfrost.ps1 -D3d10umd -Arch x64 -Src mesa\src\mesa-pf3 -BuildDir mesa\build\s850-d3d10-x64
  pwsh -File mesa\x4-panfrost.ps1 -D3d10umd -Arch x86 -Src mesa\src\mesa-pf4 -BuildDir mesa\build\s106-d3d10-x86
#>
# 文档：D3D-GAL-PANF
param(
  [string] $Src = '',
  [string] $BuildDir = '',
  [switch] $Clean,
  [switch] $ConfigureOnly,
  [switch] $D3d10umd,
  [ValidateSet('arm64', 'x64', 'x86')] [string] $Arch = 'arm64',
  [string] $DriverDir = '',
  [switch] $V10Only,
  # 出包档：release + b_ndebug=true（关断言与 NIR 逐 pass 校验）；缺省关，开发档保持 debugoptimized。
  [switch] $Release
)

$ErrorActionPreference = 'Stop'
$MesaRoot = $PSScriptRoot
$Src      = if ($Src -ne '') { $Src } else { Join-Path $MesaRoot 'src\mesa-26.0.8' }
$BuildDir = if ($BuildDir -ne '') { $BuildDir } elseif ($D3d10umd) { Join-Path $MesaRoot "build\x4-d3d10-$Arch" } else { Join-Path $MesaRoot 'build\x4-panfrost-arm64' }
$Pregen   = Join-Path $MesaRoot 'pregen'
$WinshimDir = Join-Path $MesaRoot 'winshim'
$VsRoot   = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars   = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$LogPath  = Join-Path $BuildDir 'x4-build.log'

function Fail([string] $Msg) {
  Write-Host "x4-panfrost.ps1: $Msg" -ForegroundColor Red
  exit 1
}

if ($Arch -ne 'arm64' -and -not $D3d10umd) { Fail "-Arch $Arch 只配 -D3d10umd（x64 与 x86 档出 UMD；panfrost 试编与报错归类只做 arm64）" }
if (-not (Test-Path (Join-Path $Src 'meson.build'))) { Fail "缺源码目录 $Src：用 -Src 指到 mesa 源码树（缺省 mesa\src\mesa-26.0.8；另建一份用 git -C mesa\src\mesa-26.0.8 worktree add ../<名> -b <分支>）" }
if (-not (Test-Path (Join-Path $Src 'subprojects\DirectX-Headers-1.0'))) {
  Fail "缺 $Src\subprojects\DirectX-Headers-1.0（git worktree 不带未跟踪的子项目检出，nodownload 也不会拉；从主工作区 mesa-26.0.8\subprojects\ 本地拷贝一份，不联网）"
}

# ---- 1. 环境：同 build.ps1 的 arm64 交叉搭法（不改它，按原样复制）；x64 档换 vcvarsall x64（LIB = x64 库）；
#         x86 档换 vcvarsall x64_x86（x64 主机工具、LIB = x86 库） ----------------------------------------------------
if (-not (Test-Path $VcVars)) { Fail "找不到 $VcVars" }
$VcArch = switch ($Arch) { 'x64' { 'x64' } 'x86' { 'x64_x86' } default { 'x64_arm64' } }
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$envLines = & cmd.exe /d /c "`"$VcVars`" $VcArch >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail "vcvarsall $VcArch 失败" }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}
$PyScripts = (& python -c "import sysconfig; print(sysconfig.get_path('scripts', 'nt_user'))").Trim()
if (-not (Test-Path (Join-Path $PyScripts 'meson.exe'))) { Fail "在 $PyScripts 找不到 meson.exe（pip install --user meson）" }
if (-not (Test-Path (Join-Path $PyScripts 'ninja.exe'))) { Fail "在 $PyScripts 找不到 ninja.exe（ninja -k 0 需要）" }
$env:PATH = "$PyScripts;$env:PATH"
# with_gallium（任一 gallium 驱动）触发 needs_flex_bison（mesa meson.build），同 GL / d3d10umd 档补 PATH
if (-not (Test-Path 'C:\winflexbison\win_flex.exe')) { Fail '需要 win_flex / win_bison（C:\winflexbison），未找到' }
$env:Path += ';C:\winflexbison'

# ---- 1b. d3d10umd 档：WDK 头进 INCLUDE（照 build.ps1 的做法） --------------------------------------------
# <d3d10umddi.h>（连带 d3dumddi.h、d3dkmddi.h）普通 SDK 没有，WDK 才有；不拷进 mesa 树，把 NuGet 包根
# 的 WDK 10.0.26100.6584 NuGet 包 um\ 与 shared\ 前插进 INCLUDE（两架构头逐字节相同、SDK 无同名，不遮蔽）。
# NuGet 包根与 build.ps1 同一取法：优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages。
if ($D3d10umd) {
  $NugetRoot = if ($env:RK3588GPU_NUGET_ROOT) { [System.IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { Join-Path (Split-Path (Split-Path $MesaRoot -Parent) -Parent) 'if_re\packages' }
  $WdkInc = Join-Path $NugetRoot 'Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0'
  foreach ($d in @("$WdkInc\um", "$WdkInc\shared")) { if (-not (Test-Path $d)) { Fail "缺 WDK 头目录 $d" } }
  $env:INCLUDE = "$WdkInc\um;$WdkInc\shared;$env:INCLUDE"
  Write-Host "== INCLUDE 前插 WDK 头：$WdkInc\um ; $WdkInc\shared"
}

# ---- 2. meson setup：PanVK 主档 + gallium-drivers=panfrost，其余一字不改 ---------------------------------------------
$CrossFile = Join-Path $MesaRoot 'cross\aarch64-clangcl.txt'
if ($Arch -ne 'arm64') {
  # x64 → x64 交叉文件（生成在构建目录旁，不放进构建目录：meson setup --wipe 会清空构建目录）。
  # 与 cross\aarch64-clangcl.txt 逐项对应：编译参数、b_vscrt=mt + 混合 CRT（只依赖 api-ms-win-crt-*，不带
  # VCRUNTIME140.dll，板上不装 VC 运行库）、/OPT:REF /OPT:NOICF、windres = llvm-rc；只换 --target 与 [host_machine]，
  # needs_exe_wrapper = false。x86 档同一模板，target / cpu 换 i686（x64 主机能跑 x86）。
  # x64 档生成的文本每次都相同（$CrossTag 值不变），已有构建目录不会因此重配。
  $Triple, $CpuFamily, $Cpu, $CrossSuffix, $CrossTag, $HostNote = if ($Arch -eq 'x86') {
    'i686-pc-windows-msvc', 'x86', 'i686', '.i686-cross.txt', 'x86 档', 'x64 主机能跑 x86'
  } else {
    'x86_64-pc-windows-msvc', 'x86_64', 'x86_64', '.x86_64-cross.txt', 'x64 档', 'x64 主机能跑 x64'
  }
  $CrossFile = (Join-Path (Split-Path $BuildDir -Parent) ((Split-Path $BuildDir -Leaf) + $CrossSuffix))
  New-Item -ItemType Directory -Force (Split-Path $CrossFile -Parent) | Out-Null
  $crossText = @'
# 由 mesa\x4-panfrost.ps1 -D3d10umd -Arch @ARCH@ 生成（@TAG@），手改会被下次运行覆盖。对应 cross\aarch64-clangcl.txt，
# 只换 --target=@TRIPLE@ 与 [host_machine]；needs_exe_wrapper = false（@HOSTNOTE@）。
[constants]
llvm = 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/Llvm/x64/bin'

[binaries]
c       = [llvm / 'clang-cl.exe', '--target=@TRIPLE@']
cpp     = [llvm / 'clang-cl.exe', '--target=@TRIPLE@']
c_ld    = llvm / 'lld-link.exe'
cpp_ld  = llvm / 'lld-link.exe'
ar      = llvm / 'llvm-lib.exe'
windres = llvm / 'llvm-rc.exe'

[built-in options]
c_args   = ['/volatile:ms', '-Wno-pointer-arith', '-Wno-gnu-statement-expression', '-Wno-microsoft-anon-tag']
cpp_args = ['/volatile:ms']
b_vscrt       = 'mt'
c_link_args   = ['/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', '/OPT:REF', '/OPT:NOICF']
cpp_link_args = ['/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', '/OPT:REF', '/OPT:NOICF']

[properties]
needs_exe_wrapper = false

[host_machine]
system     = 'windows'
cpu_family = '@CPUFAMILY@'
cpu        = '@CPU@'
endian     = 'little'
'@
  $crossText = $crossText.Replace('@ARCH@', $Arch).Replace('@TAG@', $CrossTag).Replace('@TRIPLE@', $Triple).Replace(
    '@HOSTNOTE@', $HostNote).Replace('@CPUFAMILY@', $CpuFamily).Replace('@CPU@', $Cpu)
  # 内容没变就不重写：交叉文件的时间戳一变，增量 ninja 就会先整个重跑 meson 配置
  $crossText = $crossText.Replace("`r`n", "`n")
  if (-not (Test-Path -LiteralPath $CrossFile) -or [System.IO.File]::ReadAllText($CrossFile) -ne $crossText) {
    [System.IO.File]::WriteAllText($CrossFile, $crossText, (New-Object System.Text.UTF8Encoding($false)))
  }
  Write-Host "== 交叉文件（x64 → $Arch，$CrossTag）：$CrossFile"
}
# 编译缓存：优先 RK_SCCACHE；否则未设 GPUWIN_SCCACHE=0 时自动使用工作区 tools-ext 下的 ccache（GPUWIN_CCACHE=1）或 sccache。
$CacheExe = $env:RK_SCCACHE
if (-not $CacheExe -and $env:GPUWIN_CCACHE -eq '1') {
  $wsRoot = [System.IO.Path]::GetFullPath((Join-Path $MesaRoot '..\..'))
  $found = Get-ChildItem -LiteralPath (Join-Path $wsRoot 'tools-ext\ccache') -Filter 'ccache.exe' -File -Recurse -Depth 3 -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($found) {
    $CacheExe = $found.FullName
    if (-not $env:CCACHE_DIR) { $env:CCACHE_DIR = Join-Path $wsRoot 'cache\ccache' }
    if (-not $env:CCACHE_MAXSIZE) { $env:CCACHE_MAXSIZE = '50G' }
  }
}
if (-not $CacheExe -and $env:GPUWIN_SCCACHE -ne '0') {
  $wsRoot = [System.IO.Path]::GetFullPath((Join-Path $MesaRoot '..\..'))
  $found = Get-ChildItem -LiteralPath (Join-Path $wsRoot 'tools-ext\sccache\0.20.1') -Filter 'sccache.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($found) {
    $CacheExe = $found.FullName
    if (-not $env:SCCACHE_DIR) { $env:SCCACHE_DIR = Join-Path $wsRoot 'cache\sccache' }
    if (-not $env:SCCACHE_CACHE_SIZE) { $env:SCCACHE_CACHE_SIZE = '50G' }
  }
}
$CrossFileUse = $CrossFile
if ($CacheExe -and (Test-Path -LiteralPath $CacheExe)) {
  $mpDir = Join-Path $BuildDir 'meson-private'
  New-Item -ItemType Directory -Force $mpDir | Out-Null
  $wrapExe = "'" + $CacheExe.Replace('\', '/') + "'"
  $cfLines = [System.IO.File]::ReadAllText($CrossFile) -split "`r?`n"
  $sec = ''; $wr = 0
  for ($ci = 0; $ci -lt $cfLines.Count; $ci++) {
    if ($cfLines[$ci] -match '^\s*\[([^\]]+)\]\s*$') { $sec = $Matches[1].Trim(); continue }
    if ($sec -eq 'binaries' -and $cfLines[$ci] -match '^(\s*(?:c|cpp)\s*=\s*)(\S.*?)\s*$') {
      $hd = $Matches[1]; $vl = $Matches[2]
      if (-not $vl.Contains('#') -and (-not $vl.StartsWith('[') -or $vl.EndsWith(']'))) {
        $cfLines[$ci] = $hd + $(if ($vl.StartsWith('[')) { "[$wrapExe, " + $vl.Substring(1) } else { "[$wrapExe, $vl]" })
        $wr++
      }
    }
  }
  if ($wr -gt 0) {
    $CrossFileUse = Join-Path $mpDir ('sccache-' + (Split-Path $CrossFile -Leaf) + '.ini')
    $cfText = ($cfLines -join "`n")
    if (-not (Test-Path -LiteralPath $CrossFileUse) -or [System.IO.File]::ReadAllText($CrossFileUse) -cne $cfText) {
      [System.IO.File]::WriteAllText($CrossFileUse, $cfText, (New-Object System.Text.UTF8Encoding($false)))
    }
    Write-Host "== 编译缓存（新配置生效；旧目录加 -Clean 切换）：$CacheExe"
  }
}
$MachineArgs = @(
  '--cross-file', $CrossFileUse,
  '--native-file', (Join-Path $MesaRoot 'cross\build-x64-clangcl.txt')
)
foreach ($f in @($MachineArgs[1], $MachineArgs[3])) { if (-not (Test-Path $f)) { Fail "缺 $f" } }
# 出包档（-Release）：release + b_ndebug=true（NDEBUG 关断言与 NIR 逐 pass 校验）；缺省开发档保持 debugoptimized。
$BuildTypeWanted = if ($Release) { 'release' } else { 'debugoptimized' }
$NdebugWanted    = if ($Release) { 'true' } else { 'if-release' }
$BuildTypeArgs   = @("--buildtype=$BuildTypeWanted")
if ($NdebugWanted -eq 'true') { $BuildTypeArgs += '-Db_ndebug=true' }
$BuildTypeArgs  += '--wrap-mode=nodownload'
$SetupArgs = @(
  'setup', $BuildDir, $Src
  $MachineArgs
  $BuildTypeArgs
  '-Dplatforms=windows', '-Dvulkan-drivers=panfrost', '-Dgallium-drivers=panfrost'
  '-Dopengl=false', '-Dgles1=disabled', '-Dgles2=disabled', '-Degl=disabled', '-Dgbm=disabled', '-Dglx=disabled'
  '-Dllvm=disabled', '-Dmesa-clc=system', '-Dprecomp-compiler=system'
  '-Dshader-cache=enabled', '-Dzlib=enabled', '-Dzstd=disabled', '-Dexpat=disabled', '-Dxmlconfig=disabled'
  '-Dvalgrind=disabled', '-Dlibunwind=disabled', '-Dperfetto=false', '-Dbuild-tests=true'
  '-Dvulkan-layers=', '-Dtools=', '-Dvideo-codecs=', '-Dgallium-va=disabled'
  '-Dmicrosoft-clc=disabled', '-Dspirv-to-dxil=false', '-Dspirv-tools=disabled'
  '-Dpanthor-win=enabled', "-Dpan-precomp-dir=$Pregen", "-Dpanthor-win-shim-dir=$WinshimDir"
)
if ($D3d10umd) {
  # gallium 加 softpipe（根 meson.build 要求 d3d10umd 配 swrast）+ 开 d3d10umd 前端；
  # build-tests=false 照 build.ps1 先例。其余参数与主档共享。
  $gd = [array]::IndexOf($SetupArgs, '-Dgallium-drivers=panfrost')
  if ($gd -lt 0) { Fail '内部错误：主档参数里找不到 -Dgallium-drivers=panfrost' }
  $SetupArgs[$gd] = '-Dgallium-drivers=panfrost,softpipe'
  $bt = [array]::IndexOf($SetupArgs, '-Dbuild-tests=true')
  if ($bt -ge 0) { $SetupArgs[$bt] = '-Dbuild-tests=false' }
  $SetupArgs += '-Dgallium-d3d10umd=true'
}
# -DriverDir：新建目录时随 SetupArgs 传入；已配置的目录读存的值，不同（或目录早于本选项、没存过）时
# 下面 meson configure 只改这一项（照 mesa\build.ps1 读已配置目录选项的做法，那里写了不用 --reconfigure 的原因）。
$DrvArgs = @()
$DrvFlip = $false
if ($DriverDir -ne '') {
  $DriverDir = [System.IO.Path]::GetFullPath($DriverDir, (Get-Location).Path)
  if (-not (Test-Path (Join-Path $DriverDir 'rk3588gpu_wddm.h'))) { Fail "-DriverDir $DriverDir 里没有 rk3588gpu_wddm.h" }
  $DrvArgs = @("-Drk3588gpu-driver-dir=$DriverDir")
  $SetupArgs += $DrvArgs
  $DrvStored = $null
  $DrvIntro = Join-Path $BuildDir 'meson-info\intro-buildoptions.json'
  if (Test-Path $DrvIntro) {
    try {
      $DrvStored = (Get-Content -LiteralPath $DrvIntro -Raw | ConvertFrom-Json |
        Where-Object { $_.name -eq 'rk3588gpu-driver-dir' }).value
    } catch { $DrvStored = $null }
  }
  $DrvFlip = ($DrvStored -ne $DriverDir)
}
# shader-cache 与 zlib：主参数表把两项写成 enabled（Windows 上的磁盘着色器缓存要求一个压缩库）。
# 已配置的目录不再 setup，读目录里存的值，任一不是 enabled（或目录早于这两项、没存过）时在下面
# 运行一次 meson configure 只改这两项，其余存的选项不动（照 mesa\build.ps1 读已配置目录选项的做法）。
$ShaderCacheStored = $null
$ZlibStored = $null
$BuildTypeStored = $null
$NdebugStored = $null
$CompressionFlip = $false
$CompressionIntro = Join-Path $BuildDir 'meson-info\intro-buildoptions.json'
if (Test-Path $CompressionIntro) {
  try {
    $CompressionOptions = Get-Content -LiteralPath $CompressionIntro -Raw | ConvertFrom-Json
    $ShaderCacheStored = ($CompressionOptions | Where-Object { $_.name -eq 'shader-cache' }).value
    $ZlibStored = ($CompressionOptions | Where-Object { $_.name -eq 'zlib' }).value
    $BuildTypeStored = ([string](($CompressionOptions | Where-Object { $_.name -eq 'buildtype' }).value)).ToLowerInvariant()
    $NdebugStored = ([string](($CompressionOptions | Where-Object { $_.name -eq 'b_ndebug' }).value)).ToLowerInvariant()
  } catch {
    $ShaderCacheStored = $null
    $ZlibStored = $null
    $BuildTypeStored = $null
    $NdebugStored = $null
  }
}
$CompressionFlip = ($ShaderCacheStored -ne 'enabled' -or $ZlibStored -ne 'enabled')
$CompressionArgs = @('-Dshader-cache=enabled', '-Dzlib=enabled')
# -Release 与开发档的 buildtype/b_ndebug：已配置的目录只认目录里存的值，与本次不同时下面 meson configure 改写。
$ModeFlip = $false
if (Test-Path $CompressionIntro) {
  $ModeFlip = (($BuildTypeStored -ne $BuildTypeWanted) -or ($NdebugStored -ne $NdebugWanted))
}
# panfrost-v10-only：源码树支持时在 -D3d10umd / -V10Only 下缺省开启（GPUWIN_V10_ONLY=0 可关闭）。
$V10Flip = $false
$V10Wanted = $null
$V10Stored = $null
$mesonOptsPath = Join-Path $Src 'meson.options'
$srcHasV10Opt = (Test-Path -LiteralPath $mesonOptsPath -PathType Leaf) -and ([IO.File]::ReadAllText($mesonOptsPath).Contains("'panfrost-v10-only'"))
if ($srcHasV10Opt) {
  if ($V10Only -or $env:GPUWIN_V10_ONLY -eq '1' -or ($D3d10umd -and $env:GPUWIN_V10_ONLY -ne '0')) {
    $V10Wanted = 'true'
  } elseif ($env:GPUWIN_V10_ONLY -eq '0') {
    $V10Wanted = 'false'
  }
  if ($null -ne $V10Wanted) {
    $SetupArgs += "-Dpanfrost-v10-only=$V10Wanted"
    if (Test-Path $CompressionIntro) {
      try {
        $V10Stored = ([string]((Get-Content -LiteralPath $CompressionIntro -Raw | ConvertFrom-Json | Where-Object { $_.name -eq 'panfrost-v10-only' }).value)).ToLowerInvariant()
      } catch { $V10Stored = $null }
      $V10Flip = ($V10Stored -ne $V10Wanted)
    }
  }
}
# zlib 源码包要在 meson setup 之前放进源码树的 subprojects\packagecache（--wrap-mode=nodownload
# 下由 wrap 与这两个文件解出）。与 mesa\build.ps1 共用同一个核对脚本，-Check 只核对不复制。
& pwsh -NoProfile -File (Join-Path $MesaRoot 'tools\zlib-packagecache.ps1') -Src $Src
if ($LASTEXITCODE -ne 0) { Fail "zlib 源码包核对失败（见上一行起，目录 $Src\subprojects\packagecache）" }
$configured = Test-Path (Join-Path $BuildDir 'build.ninja')
if ($Clean -and $configured) { $SetupArgs += '--wipe' }
if ($configured -and -not $Clean -and $CompressionFlip) {
  Write-Host ("== meson configure (x4 panfrost $Arch)：目录里 shader-cache 存 {0}、zlib 存 {1}，本次要求 enabled" -f
    $(if ($null -eq $ShaderCacheStored) { '<没存过>' } else { "'$ShaderCacheStored'" }),
    $(if ($null -eq $ZlibStored) { '<没存过>' } else { "'$ZlibStored'" }))
  & meson configure $BuildDir @CompressionArgs
  if ($LASTEXITCODE -ne 0) { Fail "meson configure 失败（原文在 $BuildDir\meson-logs\meson-log.txt）" }
}
if ($configured -and -not $Clean -and $V10Flip) {
  Write-Host "== meson configure (x4 panfrost $Arch): panfrost-v10-only stored '$V10Stored', requested '$V10Wanted'"
  & meson configure $BuildDir "-Dpanfrost-v10-only=$V10Wanted"
  if ($LASTEXITCODE -ne 0) { Fail "meson configure 失败（原文在 $BuildDir\meson-logs\meson-log.txt）" }
}
if ($configured -and -not $Clean -and $ModeFlip) {
  Write-Host ("== meson configure (x4 panfrost {0}): buildtype stored {1}, b_ndebug stored {2}, requested '{3}' / '{4}'" -f
    $Arch,
    $(if ($BuildTypeStored -eq '') { '<没存过>' } else { "'$BuildTypeStored'" }),
    $(if ($NdebugStored -eq '') { '<没存过>' } else { "'$NdebugStored'" }),
    $BuildTypeWanted, $NdebugWanted)
  & meson configure $BuildDir "-Dbuildtype=$BuildTypeWanted" "-Db_ndebug=$NdebugWanted"
  if ($LASTEXITCODE -ne 0) { Fail "meson configure 失败（原文在 $BuildDir\meson-logs\meson-log.txt）" }
}
$cpuHelper = Join-Path $PSScriptRoot '..\tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper }
if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' }
if ($Clean -or -not $configured) {
  Write-Host "== meson setup (x4 panfrost $Arch)"
  & meson @SetupArgs
  if ($LASTEXITCODE -ne 0) { Fail "meson setup 失败（配置被挡 = X4 的第一手证据，原文在 $BuildDir\meson-logs\meson-log.txt）" }
} elseif ($DrvFlip) {
  Write-Host ("== meson configure (x4 panfrost $Arch)：目录里 rk3588gpu-driver-dir 存 {0}，本次要求 {1}" -f
    $(if ($null -eq $DrvStored) { '<没存过>' } else { "'$DrvStored'" }), $DriverDir)
  & meson configure $BuildDir @DrvArgs
  if ($LASTEXITCODE -ne 0) { Fail "meson configure 失败（原文在 $BuildDir\meson-logs\meson-log.txt）" }
}
if ($ConfigureOnly) { exit 0 }

# ---- 3. ninja -k 0：控制台滚动 + 全量存档（UTF-8 无 BOM） --------------------------------------------------------------
# arm64/x64 的 -D3d10umd 只取 libgallium_d3d10.dll（Vulkan 实体由独立的 pkg-merge-<arch> 编出）；
# 显式指定目标即可在已配置目录上直接跳过无用的 libpanvk_v10/v12/v13、vulkan_panfrost.dll 与 galsmoke.exe。
# x86 的 Vulkan 实体由本目录编出，因此 x86 保留默认全目标。
$NinjaTargets = @()
if ($D3d10umd -and $Arch -ne 'x86') {
  $NinjaTargets = @('src/gallium/targets/d3d10umd/libgallium_d3d10.dll')
}
$NinjaJobArgs = @()
if ($env:GPUWIN_NINJA_JOBS -match '^\d+$' -and [int]$env:GPUWIN_NINJA_JOBS -ge 1) {
  $NinjaJobArgs = @('-j', $env:GPUWIN_NINJA_JOBS)
}
if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' }
Write-Host "== ninja -k 0 (x4 panfrost $Arch$(if ($NinjaTargets.Count) { ', target libgallium_d3d10.dll' })$(if ($NinjaJobArgs.Count) { ", -j $($NinjaJobArgs[1])" }))，日志：$LogPath"
$lines = New-Object System.Collections.Generic.List[string]
& ninja -k 0 -C $BuildDir @NinjaJobArgs @NinjaTargets 2>&1 | ForEach-Object {
  $line = $_.ToString()
  $lines.Add($line)
  Write-Host $line
}
$rc = $LASTEXITCODE
$utf8 = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllLines($LogPath, $lines, $utf8)
Write-Host "== ninja 退出码 $rc；原始日志 $($lines.Count) 行 → $LogPath"

# ---- 4. 报错归类统计（clang-cl MSVC 风格 file(l,c): error / GNU 风格 file:l:c: error / lld-link） ------------------------
$rxMsvc = '^\s*(?<file>[^(]+)\((?<line>\d+),(?<col>\d+)\):\s+(?:fatal\s+)?error(?<code>\s+C\d+)?:\s*(?<text>.*)$'
$rxGnu  = '^\s*(?<file>[^:]+\.(?:c|h|cpp|hpp|rs|py)):(?<line>\d+):(?<col>\d+):\s+(?:fatal\s+)?error:\s*(?<text>.*)$'
$rxLink = '^lld-link:\s*error:\s*(?<text>.*)$'

$errors = New-Object System.Collections.Generic.List[object]
foreach ($line in $lines) {
  if ($line -match $rxMsvc) {
    $errors.Add([pscustomobject]@{ File = $Matches['file'].Trim(); Loc = "($($Matches['line']),$($Matches['col']))"; Text = $Matches['text'] })
  } elseif ($line -match $rxGnu) {
    $errors.Add([pscustomobject]@{ File = $Matches['file'].Trim(); Loc = "($($Matches['line']),$($Matches['col']))"; Text = $Matches['text'] })
  } elseif ($line -match $rxLink) {
    $errors.Add([pscustomobject]@{ File = '<link>'; Loc = ''; Text = $Matches['text'] })
  }
}

# 类别关键词（小写匹配 file+text）。顺序即优先级：一条报错只进第一类。
$categories = [ordered]@{
  '同步（drmSyncobj*/sync_file/vm_sync）'    = @('drmsyncobj', 'syncobj', 'sync_file', 'syncfile', 'vm_sync', 'panthor_kmod_bo_attach_sync_point')
  'libdrm / xf86drm.h（非同步）'             = @('xf86drm', 'drmioctl', 'drmgetversion', 'drmfreeversion', 'drmgetcap', 'drmprime', 'drmdevices', 'drmclosebufferhandle', 'drmfreedevice', 'drmopen', 'drmclose', 'libdrm', 'drm-uapi')
  # "'handle' (aka" 兜 pan_resource.c 的 HANDLE↔int 报错（_WIN32 下 winsys_handle.handle 是 HANDLE）
  'renderonly / dmabuf / winsys_handle'      = @('renderonly', 'dmabuf', 'winsys_handle', 'winsyshandle', "'handle' (aka")
  'pan_kmod fd 入口'                          = @('pan_kmod_dev_create')
  # pthread / clock_gettime / asprintf / random：R1 实测 430 条 pthread 报错原先落进"方言"（unknown type name）
  # 与"其它"（undeclared function），归类失真；POSIX 排在方言之前，补关键词即可
  'POSIX 头与函数'                            = @('pthread', 'clock_gettime', 'clock_monotonic', "'asprintf'", "'random'", 'unistd.h', 'sys/mman.h', 'sys/ioctl.h', 'sys/ioccom.h', 'fcntl.h', 'poll.h', 'sched.h', 'sys/types.h', "'mmap'", "'munmap'", "'madvise'", "'msync'", "'mprotect'", "'getpagesize'", "'posix_memalign'", "'pread'", "'pwrite'", "'fcntl'", "'usleep'", "'gettid'", "'fsync'", "'ftruncate'", "'close'", "'read'", "'write'", "'open'", "'pipe'")
  '编译器方言 / MSVC 兼容'                    = @('extension', 'keyword', '-werror', 'treated as an error', 'gnu ', 'cannot mangle', 'does not support this kind of pragma', 'static_assert', 'designated', 'unknown type name')
}
$norm = { param($e) ($e.File + ' ' + $e.Text).ToLowerInvariant() }
$classified = New-Object System.Collections.Generic.List[object]
$other = New-Object System.Collections.Generic.List[object]
foreach ($e in $errors) {
  $hay = & $norm $e
  $hit = $null
  foreach ($k in $categories.Keys) {
    foreach ($kw in $categories[$k]) {
      if ($hay.Contains($kw)) { $hit = $k; break }
    }
    if ($hit) { break }
  }
  if ($hit) { $classified.Add([pscustomobject]@{ Cat = $hit; Err = $e }) }
  else { $other.Add($e) }
}

Write-Host ''
Write-Host '==================== X4 报错统计 ===================='
if ($errors.Count -eq 0) {
  Write-Host '没有解析到 error 行（全绿或日志格式超出解析器口径，看原始日志）'
} else {
  Write-Host ("报错总数：{0}（编译器/链接行解析；原始日志行数 {1}）" -f $errors.Count, $lines.Count)
  $rows = foreach ($k in $categories.Keys) {
    $g = @($classified | Where-Object Cat -eq $k)
    if ($g.Count) {
      [pscustomobject]@{ 类别 = $k; 文件数 = @($g | ForEach-Object { $_.Err.File } | Sort-Object -Unique).Count; 报错数 = $g.Count }
    }
  }
  if ($other.Count) {
    $rows += [pscustomobject]@{ 类别 = '其它'; 文件数 = @($other | ForEach-Object { $_.File } | Sort-Object -Unique).Count; 报错数 = $other.Count }
  }
  $rows | Format-Table -AutoSize | Out-Host
  Write-Host '---- 每类文件清单（相对 src 的路径，去重） ----'
  foreach ($k in $categories.Keys) {
    $g = @($classified | Where-Object Cat -eq $k)
    if ($g.Count) {
      Write-Host "[$k]"
      $g | ForEach-Object { $_.Err.File } | Sort-Object -Unique | ForEach-Object { "  $_" } | Write-Host
    }
  }
  if ($other.Count) {
    Write-Host '[其它] 样例（最多 15 条原文）：'
    $other | Select-Object -First 15 | ForEach-Object { "  $($_.File)$($_.Loc): $($_.Text)" } | Write-Host
  }
}
# FAILED 行总账：解析器只认编译/链接诊断格式，生成器、自定义命令等失败可能一条 error 也解析不到，
# 用 ninja 的 FAILED 行兜底，免得"没有解析到 error 行"被误读成全绿
$failedAll = @($lines | Where-Object { $_ -like 'FAILED: *' })
$failedPf  = @($failedAll | Where-Object { $_ -match 'src/gallium/(?:drivers|winsys)/panfrost/' })
Write-Host ("FAILED 行：共 {0}（panfrost 两目录 {1}，其余 {2}）" -f $failedAll.Count, $failedPf.Count, ($failedAll.Count - $failedPf.Count))
if ($failedAll.Count -gt $failedPf.Count) {
  $failedAll | Where-Object { $_ -notmatch 'src/gallium/(?:drivers|winsys)/panfrost/' } | Select-Object -First 10 | ForEach-Object { "  $_" } | Write-Host
}
if ($failedAll.Count -and -not $errors.Count) { Write-Host '  注意：有 FAILED 但没解析到 error 行，看原始日志' -ForegroundColor Yellow }

# ---- 5. 覆盖核对：drivers/panfrost 与 winsys/panfrost 的每个 .c，出 .obj / 编译失败 / 没被编到 ---------------------------
# 判定用 ninja 的 FAILED 行（obj 路径直指 TU），不用诊断行里的文件名——TU 因包含的
# 头文件报错而死时，诊断行里只有头名，按文件名匹配会把 FAILED 的 .c 误判成"没编到"。
Write-Host ''
Write-Host '---- 覆盖核对（最低要求：两目录每个 .c 要么出 .obj 要么有自己的真实报错） ----'
$srcDirs = @((Join-Path $Src 'src\gallium\drivers\panfrost'), (Join-Path $Src 'src\gallium\winsys\panfrost\drm'))
$failedTUs = @($lines | ForEach-Object {
  if ($_ -match '^FAILED: \[code=\d+\] (src/gallium/(?:drivers|winsys)/panfrost/[^ ]+\.c)\.obj') { $Matches[1] }
} | Sort-Object -Unique)
foreach ($d in $srcDirs) {
  # Join-Path 把 $d 里的分隔符统一成反斜杠，$Src 可能是正斜杠写法，按字符串去前缀会失配；
  # 改用 GetRelativePath 按路径求相对部分，两种写法与相对路径都成立。
  $relPrefix = [IO.Path]::GetRelativePath($Src, $d).Replace('\', '/')
  $cFiles = @(Get-ChildItem -LiteralPath $d -Filter *.c -File | ForEach-Object { $_.Name })
  $built = @(Get-ChildItem -Path (Join-Path $BuildDir $relPrefix) -Recurse -Include *.obj -File -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
  $ok = 0; $bad = 0; $skip = 0
  foreach ($c in $cFiles) {
    $objName = $c + '.obj'
    if ($built -contains $objName) { $ok++ }
    elseif ($failedTUs | Where-Object { $_.EndsWith('/' + $c) }) { $bad++ }
    else { $skip++; Write-Host ("  没编到（无 .obj 也无 FAILED）：{0}\{1}" -f $relPrefix, $c) }
  }
  Write-Host ("  {0}: .c 共 {1} → 出 .obj {2}，编译失败 {3}，没编到 {4}" -f $relPrefix, $cFiles.Count, $ok, $bad, $skip)
}

# ---- 6. d3d10umd 档产物：ninja 成功时两份拷进 mesa\out\<ts>-x4umd\<arch>\ ---------------------------
# 同 build.ps1 d3d10umd 档口径：原名 + 改名（arm64 = rk3588gpu_umd.dll，tools\build.ps1 打包时改名 rk3588gpu_umd_arm64.dll；
# x64 = rk3588gpu_umd_x64.dll，ARM64X 转发 DLL 的 x64 视图转到它；都不进 package.ps1 的包）。
# source.txt：源码 HEAD + 未提交改动的文件数，tools\build.ps1 比对两份 UMD 是否同一提交。
if ($D3d10umd -and $rc -eq 0) {
  $Dll = Join-Path $BuildDir 'src\gallium\targets\d3d10umd\libgallium_d3d10.dll'
  if (-not (Test-Path $Dll)) { Fail "没有产出 $Dll" }
  $OutDir = Join-Path $MesaRoot ("out\{0}-x4umd\{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $Arch)
  # x86 = rk3588gpu_umd_x86.dll：INF 的 UserModeDriverNameWow 直接指向它（32 位进程不经转发 DLL）。
  $UmdName = switch ($Arch) { 'x64' { 'rk3588gpu_umd_x64.dll' } 'x86' { 'rk3588gpu_umd_x86.dll' } default { 'rk3588gpu_umd.dll' } }
  New-Item -ItemType Directory -Force $OutDir | Out-Null
  Copy-Item -LiteralPath $Dll -Destination (Join-Path $OutDir 'libgallium_d3d10.dll') -Force
  Copy-Item -LiteralPath $Dll -Destination (Join-Path $OutDir $UmdName) -Force
  $head = (& git -C $Src rev-parse HEAD 2>$null | Select-Object -First 1)
  $dirty = @(& git -C $Src status --porcelain --untracked-files=no 2>$null).Count
  $srcInfo = @(
    "src      $([IO.Path]::GetFullPath($Src))"
    "head     $(if ($head) { $head.Trim() } else { 'unknown' })"
    "dirty    $dirty tracked file(s) modified"
    "arch     $Arch"
    "builddir $([IO.Path]::GetFullPath($BuildDir))"
  )
  [System.IO.File]::WriteAllLines((Join-Path $OutDir 'source.txt'), [string[]]$srcInfo, (New-Object System.Text.UTF8Encoding($false)))
  Write-Host "产物：$OutDir\$UmdName + libgallium_d3d10.dll（同一文件两份名，$((Get-Item -LiteralPath $Dll).Length) 字节）；source.txt：$($srcInfo[1])，$($srcInfo[2])"
}

exit $rc
