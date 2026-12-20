# build-umdfwd.ps1：编用户态 API 的 ARM64X DLL 并核对两个视图，再在电脑上演练 x64 加载。
#   D3D（-Arm64Umd/-X64Umd）与通用接口（-Arm64Dll/-X64Dll...）都编带代码的垫片：D3D 用 d3dshim.c，
#   Vulkan / OpenGL / OpenCL 用 vkshim.c / wglshim.c / clshim.c，
#   D3D12 用 d3d12shim.c，硬件编码 MFT 用 mftshim.c。
#   不访问开发板、不下载、不安装。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D3D-LOAD-FWD
<#
.SYNOPSIS
  生成用户态 API 的 ARM64X 垫片 DLL：D3D、Vulkan、OpenGL、OpenCL、D3D12、硬件编码 MFT 六套都按视图装载同目录实体。
.DESCRIPTION
  为什么：x64 模拟进程只装得进 x64 / ARM64EC / ARM64X 映像，纯 ARM64 DLL 报 193，所以要 ARM64X 双视图。
  垫片（shimcore.h + d3dshim.c / vkshim.c / wglshim.c / clshim.c / d3d12shim.c / mftshim.c）每个导出是原型完整的函数：第一次调用时
  InitOnceExecuteOnce 里取自身路径、换成同目录实体名（原生视图 *_arm64.dll、EC 视图 *_x64.dll）、
  LoadLibraryExW(全路径, LOAD_WITH_ALTERED_SEARCH_PATH) 装载、GetProcAddress 后转调；ARM64EC 视图调 x64
  实体由编译器按原型生成出口转换。失败按各接口失败值返回，OutputDebugStringA 写一行含实体全路径与
  GetLastError 的诊断。
  为什么 D3D 也不再纯转发：转发串只写"模块.名字"，目标按模块名解析，进程里已有同基名的旧件时
  加载器复用它（同名模块复用规则，见 docs/d3d-umd/loading/forwarder/platform.md），驱动包原地升级后 dwm 仍用旧驱动库目录的实体
  （开发板实测的驱动安装日志写出 pinned 警告）。垫片按全路径装，全路径不同就另装一份，设备重建
  时用上新目录的实体。Vulkan / OpenGL 另有一个原因：系统加载器用标志 0 装载，纯转发的目标按进程缺省
  搜索路径找不到（驱动库目录 %13% 不在其中，GetLastError 127；开发板实测 flags 0x8 / 0x1100 才解析得到）。
  步骤：
    1. 核输入：-Arm64Dll 是纯 ARM64（无 CHPE）、-X64Dll 是纯 x64（不是 ARM64EC），两份导出名逐条相同（顺序也同）、
       都不是转发。版本号：给了 -FileVersion 就用它（tools\build.ps1 传包版本，与 INF 的 DriverVer 相同），
       不给时取 ARM64 实体的 FileVersion（两份不同只警告）。
    2. 生成两个视图的 .def（shim_arm64.def / shim_x64.def：只有导出名，没有转发串）与版本资源。
    3. vcvarsall x64_arm64：同一份垫片源码 cl /Zl /GS- 编两份（ARM64 / ARM64EC）→ link /DLL /NOENTRY
       /MACHINE:ARM64X /BREPRO /DEFARM64NATIVE /DEF + 两个视图各自的 kernel32.lib（EC 视图的导入要用
       SDK 的 x64 库；__os_arm64x_dispatch_* 由 x64 kernel32.lib 提供）→ <OutputName>；cl /MT 编 shimcheck-arm64.exe。
       vcvarsall x64：纯 x64 垫片（PC 演练用，实体取 *_x64）+ shimcheck-x64.exe。
    4. 核产物四项：两个视图 machine 对（peview）；导出名与实体逐个相同；导出全部本模块实现（不再转发）；
       两个视图的导入只有 kernel32.dll（peview 读 EC 视图导入目录——dumpbin /imports 只读原生视图）。
       dumpbin /headers 显示 "(ARM64X)"、/imports 原生视图只有 KERNEL32.dll、FileVersion 对；原文存工作目录。
    5. PC 演练（x64 主机演 x64 那一侧）：<工作目录>\pctest\ 放纯 x64 垫片 + x64 实体，shimcheck-x64.exe 用
       flags 0（系统加载器的方式）装载、调一个已知安全的导出（vk 协商接口版本 / wgl DrvValidateVersion /
       d3d D3DKMTCloseAdapter 传无效句柄 / cl clGetExtensionFunctionAddress 取 clIcdGetPlatformIDsKHR）、
       核对同目录实体已装载（不过就停）；再把实体挪走运行一次负例：
       调用回失败值、不崩、DBWIN 捕到那行 RKSHIM 诊断（含实体全路径与 GetLastError），运行完放回。
       D3D 另用 fwdcheck-x64.exe -shim 按运行时的标志核"导出全在本模块、没有转发项"。
    6. -OutDir 给了：三件拷进去（垫片、两份实体用固定名），复核哈希；打 UMDFWD 行（tools\build.ps1 抄进 build-info）。
  工作目录缺省 out\umdfwd\<时间>（.gitignore 的 /out/），日志 build-umdfwd.txt。
.PARAMETER FileVersion
  垫片版本资源用的 a.b.c.d。缺省取 ARM64 实体的 FileVersion。tools\build.ps1 传驱动包的版本号：HLK 的
  "Verify run from driver store support and file versioning" 要求 INF 注册的用户态驱动 DLL 的文件版本等于
  INF 的 DriverVer，而实体的版本由 mesa 定，与包版本无关。
.EXAMPLE
  pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Umd <mesa 产物目录>\arm64\rk3588gpu_umd.dll -X64Umd <mesa 产物目录>\x64\rk3588gpu_umd_x64.dll
.EXAMPLE
  pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll vulkan-arm64.dll -X64Dll vulkan-x64.dll -OutputName vulkan_panfrost.dll -Arm64Target vulkan_panfrost_arm64.dll -X64Target vulkan_panfrost_x64.dll -ShimSource umdfwd\vkshim.c -Kind vk
.EXAMPLE
  pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <mesa 的 D3D12 产物目录>\arm64\rk3588gpu_umd12.dll -X64Dll <mesa 的 D3D12 产物目录>\x64\rk3588gpu_umd12.dll -OutputName rk3588gpu_umd12.dll -Arm64Target rk3588gpu_umd12_arm64.dll -X64Target rk3588gpu_umd12_x64.dll -ShimSource umdfwd\d3d12shim.c -Kind d3d12 -RequiredExport OpenAdapter12
.EXAMPLE
  pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <MFT 产物目录>\arm64\msh264enchmft.dll -X64Dll <MFT 产物目录>\x64\msh264enchmft.dll -OutputName rk3588gpu_hmft_h264.dll -Arm64Target rk3588gpu_hmft_h264_arm64.dll -X64Target rk3588gpu_hmft_h264_x64.dll -ShimSource umdfwd\mftshim.c -Kind mft -RequiredExport DllGetClassObject,DllCanUnloadNow
#>
[CmdletBinding(PositionalBinding = $false, DefaultParameterSetName = 'D3d')]
param(
  [Parameter(Mandatory, ParameterSetName = 'D3d')][string]$Arm64Umd,
  [Parameter(Mandatory, ParameterSetName = 'D3d')][string]$X64Umd,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][string]$Arm64Dll,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][string]$X64Dll,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][string]$OutputName,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][string]$Arm64Target,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][string]$X64Target,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][ValidateSet('vk', 'wgl', 'd3d', 'cl', 'd3d12', 'mft')][string]$Kind,
  [Parameter(Mandatory, ParameterSetName = 'Generic')][string]$ShimSource,
  [Parameter(ParameterSetName = 'Generic')][string[]]$RequiredExport = @(),
  [string]$FileVersion = '',
  [string]$OutDir = '',
  [string]$WorkDir = '',
  [switch]$NoCache,
  # 仅开发/队列包使用：编入 RKG_DEV_UMD_REDIRECT=1（读取管理员 ACL 键 Parameters\DevUmdDir），release 包绝不开启。
  [switch]$DevRedirect
)
$IsD3d = $PSCmdlet.ParameterSetName -eq 'D3d'
if ($IsD3d) {
  # 保留 D3D 构建接口与固定文件名，原有组包脚本（tools\build.ps1）不需要改；D3D 也编垫片。
  $Arm64Dll = $Arm64Umd
  $X64Dll = $X64Umd
  $OutputName = 'rk3588gpu_umd.dll'
  $Arm64Target = 'rk3588gpu_umd_arm64.dll'
  $X64Target = 'rk3588gpu_umd_x64.dll'
  $ShimSource = 'd3dshim.c'
  $Kind = 'd3d'
  # D3D9 尚未合入所有 mesa 分支，OpenAdapter 不能作为必需导出（d3dshim.c 里有它的定义，
  # 实体导出它时 .def 才列它，见第 2 步）。
  $RequiredExport = @('OpenAdapter10', 'OpenAdapter10_2')
}
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# pwsh -File 把 -RequiredExport a,b 整个当作一个字符串传入（与 build-tests.ps1 的 -Only 同一情况），
# 按逗号拆开；写成数组时每个元素原样保留。
$RequiredExport = @($RequiredExport | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

$here = $PSScriptRoot
$root = [IO.Path]::GetFullPath((Join-Path $here '..'))
$utf8 = [Text.UTF8Encoding]::new($false)
$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$Dumpbin = Join-Path $VsRoot 'VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\dumpbin.exe'
if (-not $WorkDir) {
  $suffix = if ($IsD3d) { '' } else { "-$([IO.Path]::GetFileNameWithoutExtension($OutputName))" }
  $WorkDir = Join-Path $root ("out\umdfwd\{0}$suffix" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
}
$WorkDir = [IO.Path]::GetFullPath($WorkDir)
New-Item -ItemType Directory -Force $WorkDir, (Join-Path $WorkDir 'pctest') | Out-Null
$console = [Collections.Generic.List[string]]::new()
function Say([string]$s) { $console.Add($s); [Console]::WriteLine($s) }
function Save-Log { [IO.File]::WriteAllLines((Join-Path $WorkDir 'build-umdfwd.txt'), [string[]]$console, $utf8) }
function Fail([string]$s) { Say "UMDFWD FAILED: $s"; Save-Log; exit 1 }
foreach ($t in $VcVars, $Dumpbin) { if (-not (Test-Path -LiteralPath $t)) { Fail "tool not found: $t" } }
if (-not (Test-Path -LiteralPath (Join-Path $here $ShimSource) -PathType Leaf)) {
  Fail "shim source not found: $here\$ShimSource (expected d3dshim.c / vkshim.c / wglshim.c / clshim.c / d3d12shim.c / mftshim.c)"
}
. (Join-Path $here 'peview.ps1')   # 只定义 Get-PeViews（不带 -Path 不输出）

# 两个视图的目标只能含同目录的模块名，不能接受路径或覆盖另一个视图的目标。
foreach ($n in $OutputName, $Arm64Target, $X64Target) {
  if ([IO.Path]::GetFileName($n) -cne $n -or [IO.Path]::GetExtension($n) -ine '.dll') { Fail "target is not a DLL file name: $n" }
}
if ($Arm64Target -ieq $X64Target -or $OutputName -ieq $Arm64Target -or $OutputName -ieq $X64Target) {
  Fail "output and target names must differ: $OutputName, $Arm64Target, $X64Target"
}
$OutputBase = [IO.Path]::GetFileNameWithoutExtension($OutputName)
$Arm64Base = [IO.Path]::GetFileNameWithoutExtension($Arm64Target)
$X64Base = [IO.Path]::GetFileNameWithoutExtension($X64Target)

# ---- 1. 输入 ----------------------------------------------------------------------------------------------------------
$a = [IO.Path]::GetFullPath($Arm64Dll)
$x = [IO.Path]::GetFullPath($X64Dll)
foreach ($f in $a, $x) { if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { Fail "no such file: $f" } }
$va = Get-PeViews $a
$vx = Get-PeViews $x
if ($va.Arm64X -or $va.Views[0].Machine -ne 'arm64' -or $va.Views[0].Chpe) { Fail "$a is not a plain ARM64 image (machine $($va.Views[0].Machine), arm64x $($va.Arm64X), chpe $($va.Views[0].Chpe)); give the mesa ARM64 entity, not the shim" }
if ($vx.Views[0].Machine -ne 'x64' -or $vx.Views[0].Chpe) { Fail "$x is not a plain x64 image (machine $($vx.Views[0].Machine), chpe $($vx.Views[0].Chpe))" }
$na = @($va.Views[0].Exports | ForEach-Object { $_.Name })
$nx = @($vx.Views[0].Exports | ForEach-Object { $_.Name })
if (@($va.Views[0].Exports | Where-Object { $_.Forward }).Count -or @($vx.Views[0].Exports | Where-Object { $_.Forward }).Count) { Fail 'an input DLL already has forwarded exports' }
if ($IsD3d) {
  # 在完整名单比较前报出单边缺少 D3D9 入口的实体。
  $oaA = $na -contains 'OpenAdapter'
  $oaX = $nx -contains 'OpenAdapter'
  if ($oaA -ne $oaX) {
    $missing = if ($oaA) { "x64 UMD $x" } else { "ARM64 UMD $a" }
    Fail "OpenAdapter export mismatch: $missing does not export OpenAdapter"
  }
}
if (($na -join ',') -ne ($nx -join ',')) { Fail "export names differ: arm64 $($na.Count) [$($na -join ',')] vs x64 $($nx.Count) [$($nx -join ',')] (build both from the same mesa commit)" }
if (-not $na.Count) { Fail "$a has no named exports" }
foreach ($must in $RequiredExport) { if ($na -notcontains $must) { Fail "$a does not export $must" } }
if ($IsD3d -and -not ($na -contains 'OpenAdapter')) {
  Say 'OpenAdapter not exported by the UMD: D3D9 entry not shimmed'
}
$fvA = [Diagnostics.FileVersionInfo]::GetVersionInfo($a)
$fvX = [Diagnostics.FileVersionInfo]::GetVersionInfo($x)
$verEnt = @($fvA.FileMajorPart, $fvA.FileMinorPart, $fvA.FileBuildPart, $fvA.FilePrivatePart)
$verEntStr = $verEnt -join '.'
$verX = @($fvX.FileMajorPart, $fvX.FileMinorPart, $fvX.FileBuildPart, $fvX.FilePrivatePart) -join '.'
if ($FileVersion) {
  # 生成驱动包时用包版本：垫片的版本资源与 INF 的 DriverVer 相同（HLK 的 store/versioning 项按文件版本核对）。
  # 实体的版本由 mesa 定，与本包的版本无关，只记一行：x64 实体常常没有版本资源，那样报 WARNING 会让人
  # 去找一个不影响产物的差异。
  $ver = $FileVersion.Split('.')
  if ($ver.Count -ne 4 -or ($ver | Where-Object { $_ -notmatch '^\d+$' -or [int64]$_ -gt 65535 })) {
    Fail "bad -FileVersion '$FileVersion' (a.b.c.d, each <= 65535)"
  }
  $verStr = $FileVersion
  Say "UMDFWD version -FileVersion $verStr (the package version); the two entities carry arm64 $verEntStr, x64 $verX"
} else {
  $ver = $verEnt
  $verStr = $verEntStr
  if ($verX -ne $verEntStr) { Say "WARNING: x64 DLL FileVersion $verX differs from the ARM64 one $verEntStr" }
  if ($verStr -eq '0.0.0.0') {
    $versionNote = if ($IsD3d) { ' (UMDVersion in the DXGI cache stays 0)' } else { '' }
    Say "WARNING: $a has no FileVersion: the DLL gets 0.0.0.0$versionNote"
  }
}
# source.txt（mesa\x4-panfrost.ps1 写在产物旁）：两份是否出自同一提交
function Get-SourceHead([string]$dll) {
  $st = Join-Path (Split-Path -Parent $dll) 'source.txt'
  if (-not (Test-Path -LiteralPath $st)) { return 'unknown (no source.txt beside it)' }
  $h = @(Get-Content -LiteralPath $st | Where-Object { $_ -match '^head\s+' } | ForEach-Object { ($_ -replace '^head\s+', '').Trim() })
  $d = @(Get-Content -LiteralPath $st | Where-Object { $_ -match '^dirty\s+' } | ForEach-Object { ($_ -replace '^dirty\s+', '').Trim() })
  if (-not $h.Count) { return 'unknown (source.txt has no head line)' }
  return "$($h[0])$(if ($d.Count) { " ($($d[0]))" })"
}
$srcA = Get-SourceHead $a
$srcX = Get-SourceHead $x
Say "UMDFWD input arm64 $a ($((Get-Item -LiteralPath $a).Length) bytes, FileVersion $verEntStr, $($na.Count) exports, source $srcA)"
Say "UMDFWD input x64   $x ($((Get-Item -LiteralPath $x).Length) bytes, FileVersion $verX, $($nx.Count) exports, source $srcX)"
if ($srcA -notlike 'unknown*' -and $srcX -notlike 'unknown*' -and ($srcA -split ' ')[0] -ne ($srcX -split ' ')[0]) {
  Say "WARNING: the two inputs come from different mesa commits (arm64 $srcA, x64 $srcX)"
}

# ---- 2. .def 定义 ----------------------------------------------------------------------------------------------------
function Write-Def([string]$name, [string[]]$lines) { [IO.File]::WriteAllLines((Join-Path $WorkDir $name), [string[]]$lines, [Text.Encoding]::ASCII) }
# 垫片：两个视图同名导出，全部由垫片实现（没有转发串）。链接器按名找符号，实体少一个导出就 LNK2001。
# 导出表面只由这两份 .def 决定：垫片源码里多写的定义（D3D9 的 OpenAdapter）不列进来就不导出。
# COM 服务器（-Kind mft）的四个导出名（DllCanUnloadNow、DllGetClassObject、DllRegisterServer、
# DllUnregisterServer）也是系统 DLL 的入口名，不标 PRIVATE 时链接器对每个名字报 LNK4104
# （"应为 PRIVATE"）；标上之后导出的名字不变，只是不写进垫片的导入库——这里的 .lib 没有使用方。
$defSuffix = if ($Kind -eq 'mft') { ' PRIVATE' } else { '' }
Write-Def 'shim_arm64.def' (@('EXPORTS') + @($na | ForEach-Object { "    $_$defSuffix" }))
Write-Def 'shim_x64.def' (@('EXPORTS') + @($na | ForEach-Object { "    $_$defSuffix" }))

# ---- 3. 编 ------------------------------------------------------------------------------------------------------------
function Invoke-Vc([string]$arch, [string]$tag, [string[]]$cmds) {
  $bat = Join-Path $WorkDir "build-$tag.cmd"
  $body = @('@echo off', 'set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"',
    "call `"$VcVars`" $arch >nul || exit /b 1", "cd /d `"$WorkDir`"") + @($cmds | ForEach-Object { "$_ || exit /b 1" })
  [IO.File]::WriteAllLines($bat, [string[]]$body, [Text.Encoding]::ASCII)
  Say "=== $tag (vcvarsall $arch): $bat"
  $o = @(& cmd.exe /d /c "`"$bat`"" 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($l in $o) { if ($l.Trim()) { Say "  $l" } }
  if ($code -ne 0) { Fail "$tag failed (exit $code), see $bat" }
}
$fc = Join-Path $here 'fwdcheck.c'
$sc = Join-Path $here 'shimcheck.c'
if ($IsD3d) {
  # D3D 沿用原有版本资源（描述与文件名保持既有写法），其余接口用通用那份。
  $rcf = Join-Path $here 'rk3588gpu_umd.rc'
  $resName = 'rk3588gpu_umd.res'
  $rcNameArg = ''
} else {
  $rcf = Join-Path $here 'forwarder.rc'
  $resName = "$OutputBase.res"
  $rcNameArg = "/d FWD_BASENAME=$OutputBase"
}
# /utf-8：源文件是 UTF-8（无 BOM）中文注释，中文系统缺省代码页 936 下 C4819 被 /WX 升级成错
$cf = '/nologo /utf-8 /O2 /W4 /WX /MT /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS'
$ce = '/nologo /utf-8 /c /Zl /W4 /WX'
# 垫片：/Zl（不引 CRT 库）+ /GS-（不引栈保护，它要 CRT 的 GS handler）+ /NOENTRY：没有 DllMain，
# 导入只剩 kernel32。RK_FWD_* 三个基名传给 shimcore.h 决定各视图烧死的实体名。
$shim = Join-Path $here $ShimSource
$cs = "$ce /GS- /DRK_FWD_SELF=$OutputBase /DRK_FWD_ARM64=$Arm64Base /DRK_FWD_X64=$X64Base"
if ($DevRedirect) { $cs += ' /DRKG_DEV_UMD_REDIRECT=1' }
# EC 视图的导入解析用 SDK 的 x64 库（ARM64EC 与 x64 同 ABI；__os_arm64x_dispatch_* 在 x64 kernel32.lib 里），
# 原生视图用 arm64 库——vcvarsall x64_arm64 的 LIB 只有 arm64，x64 那份要写全路径。
$k32x64 = '"%WindowsSdkDir%Lib\%WindowsSDKVersion%um\x64\kernel32.lib"'
# 垫片缓存：源码、导出列表与编译参数不变时复用 ARM64X/x64 垫片及核对工具，
# 再用 rcedit-x64.exe 原地改写版本资源，仍完整执行第 4、5 步核对与 PC 演练。
$sha = {
  param([string]$p)
  $fs = [IO.File]::OpenRead($p)
  try {
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($fs)).ToLowerInvariant()
  } finally {
    $fs.Dispose()
  }
}
$rcedit = Join-Path (Split-Path -Parent $root) 'tools-ext\rcedit\rcedit-x64.exe'
$useCache = (-not $NoCache) -and ($env:GPUWIN_UMDFWD_NOCACHE -ne '1') -and ($env:RK_UMDFWD_NOCACHE -ne '1')
$cacheRoot = if ($env:GPUWIN_UMDFWD_CACHE) { [IO.Path]::GetFullPath($env:GPUWIN_UMDFWD_CACHE) } else { Join-Path $root 'out\umdfwd\cache' }
$cacheItems = @(
  @{ Cache = $OutputName;           Work = $OutputName }
  @{ Cache = "pctest-$OutputName";  Work = "pctest\$OutputName" }
  @{ Cache = 'shimcheck-arm64.exe'; Work = 'shimcheck-arm64.exe' }
  @{ Cache = 'shimcheck-x64.exe';   Work = 'shimcheck-x64.exe' }
  @{ Cache = 'fwdcheck-arm64.exe';  Work = 'fwdcheck-arm64.exe' }
  @{ Cache = 'fwdcheck-x64.exe';    Work = 'fwdcheck-x64.exe' }
)
$cacheInputFiles = @(
  $shim, $fc, $sc, $rcf, (Join-Path $here 'build-umdfwd.ps1')
) + @(Get-ChildItem -LiteralPath $here -Filter '*.h' -File | Sort-Object Name | ForEach-Object { $_.FullName })
$cacheKeyLines = @(
  'schema=1'
  "kind=$Kind"
  "isd3d=$IsD3d"
  "out=$OutputName"
  "arm64=$Arm64Target"
  "x64=$X64Target"
  "defsuffix=$defSuffix"
  "rcname=$rcNameArg"
  "vcvars=$VcVars"
  "dumpbin=$Dumpbin"
  "cf=$cf"
  "cs=$cs"
  "exports=$($na -join ',')"
) + @($cacheInputFiles | Select-Object -Unique | Sort-Object | ForEach-Object {
  "file $([IO.Path]::GetFileName($_)) $(& $sha $_)"
})
$cacheKeyText = ($cacheKeyLines -join "`n") + "`n"
$cacheHash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($utf8.GetBytes($cacheKeyText))).ToLowerInvariant().Substring(0, 16)
$cacheDir = Join-Path $cacheRoot "$Kind-$cacheHash"
$cacheMeta = Join-Path $cacheDir 'cache-meta.txt'
$cacheHit = $false

if ($useCache -and (Test-Path -LiteralPath $cacheMeta -PathType Leaf)) {
  $metaOk = ([IO.File]::ReadAllText($cacheMeta, $utf8) -eq $cacheKeyText)
  $filesOk = $metaOk -and (@($cacheItems | Where-Object { -not (Test-Path -LiteralPath (Join-Path $cacheDir $_.Cache) -PathType Leaf) }).Count -eq 0)
  if ($filesOk) {
    $cachedShim = Join-Path $cacheDir $OutputName
    $cachedVer = [Diagnostics.FileVersionInfo]::GetVersionInfo($cachedShim).FileVersion
    if ($cachedVer -eq $verStr -or (Test-Path -LiteralPath $rcedit -PathType Leaf)) {
      foreach ($it in $cacheItems) {
        Copy-Item -LiteralPath (Join-Path $cacheDir $it.Cache) -Destination (Join-Path $WorkDir $it.Work) -Force
      }
      $fwdTry = Join-Path $WorkDir $OutputName
      if ($cachedVer -eq $verStr) {
        $cacheHit = $true
        Say "UMDFWD cache hit: $cacheDir (FileVersion $verStr unchanged)"
      } else {
        $rcOut = @(& $rcedit $fwdTry --set-file-version $verStr --set-product-version $verStr --set-version-string 'FileVersion' $verStr --set-version-string 'ProductVersion' $verStr 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -eq 0 -and ([Diagnostics.FileVersionInfo]::GetVersionInfo($fwdTry).FileVersion -eq $verStr)) {
          $cacheHit = $true
          Say "UMDFWD cache hit: $cacheDir (FileVersion stamped $cachedVer -> $verStr via rcedit)"
        } else {
          Say "WARNING: rcedit failed on cached $OutputName (exit ${LASTEXITCODE}: $($rcOut -join ' ')); falling back to full build"
        }
      }
    }
  }
}

if (-not $cacheHit) {
  # 全机构建名额（tools\lib\build-queue.ps1）只在两次编译期间持有；Fail 退出时由 finally 释放。
  # 由 tools\build.ps1 调用时沿用它已取得的名额（环境变量 RK_BUILD_QUEUE_HELD=1）。
  . (Join-Path $root 'tools\lib\build-queue.ps1')
  $queue = Enter-BuildQueue "umdfwd\build-umdfwd.ps1 -Kind $Kind"
  try {
    Invoke-Vc 'x64_arm64' 'arm64x' @(
      "rc /nologo $rcNameArg /d VER_MAJOR=$($ver[0]) /d VER_MINOR=$($ver[1]) /d VER_PATCH=$($ver[2]) /d VER_BUILD=$($ver[3]) /fo $resName `"$rcf`""
      "cl $cs /Fo:shim_arm64.obj `"$shim`""
      "cl $cs /arm64EC /Fo:shim_arm64ec.obj `"$shim`""
      "link /nologo /dll /noentry /machine:arm64x /brepro /defArm64Native:shim_arm64.def /def:shim_x64.def shim_arm64.obj shim_arm64ec.obj $resName kernel32.lib $k32x64 /out:$OutputName"
      "cl $cf /Fo:shimcheck-arm64.obj /Fe:shimcheck-arm64.exe `"$sc`""
      "cl $cf /Fo:fwdcheck-arm64.obj /Fe:fwdcheck-arm64.exe `"$fc`""
    )
    Invoke-Vc 'x64' 'x64' @(
      "cl $cs /Fo:shim_x64.obj `"$shim`""
      "link /nologo /dll /noentry /machine:x64 /brepro /def:shim_x64.def shim_x64.obj kernel32.lib /out:pctest\$OutputName"
      "cl $cf /Fo:shimcheck-x64.obj /Fe:shimcheck-x64.exe `"$sc`""
      "cl $cf /Fo:fwdcheck-x64.obj /Fe:fwdcheck-x64.exe `"$fc`""
    )
  } finally {
    Exit-BuildQueue $queue
  }
}
$fwd = Join-Path $WorkDir $OutputName

# ---- 4. 核产物 --------------------------------------------------------------------------------------------------------
Say '=== verify the shim (4 checks: view machines / export names vs entities / no forwarded exports / imports are system DLLs)'
foreach ($k in 'headers', 'exports', 'imports', 'loadconfig') {
  $o = @(& $Dumpbin /nologo "/$k" $fwd 2>&1 | ForEach-Object { "$_" })
  [IO.File]::WriteAllLines((Join-Path $WorkDir "dumpbin-$k.txt"), [string[]]$o, $utf8)
  Set-Variable -Name "db_$k" -Value $o
}
$mline = @($db_headers | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1)
Say "  dumpbin /headers: $(if ($mline.Count) { $mline[0].Trim() } else { '(no machine line)' })"
if (-not $mline.Count -or $mline[0] -notmatch '\(ARM64X\)') { Fail 'dumpbin /headers does not show (ARM64X)' }
$impDlls = @($db_imports | Where-Object { $_ -match '^\s+\S+\.(dll|DLL)\s*$' })
Say "  dumpbin /imports (native view): $($impDlls.Count) imported DLL(s)"
$vf = Get-PeViews $fwd
if (-not $vf.Arm64X -or $vf.Views.Count -ne 2) { Fail "peview: $fwd is not ARM64X (views $($vf.Views.Count))" }
# 垫片四项核对。导入白名单：kernel32（垫片只用它）；api-ms-win-* 不该出现（/Zl 直连 kernel32）。
foreach ($pair in @(@('native', 'arm64', $va), @('ec', 'x64', $vx))) {
  $v = @($vf.Views | Where-Object View -eq $pair[0])[0]
  $bad = @()
  if ($v.Machine -ne $pair[1]) { $bad += "machine $($v.Machine), want $($pair[1])" }
  $names = @($v.Exports | ForEach-Object { $_.Name })
  if (($names -join ',') -ne ($na -join ',')) { $bad += "export names differ from the entity ($($names.Count) vs $($na.Count))" }
  $fw = @($v.Exports | Where-Object Forward)
  if ($fw.Count) { $bad += "$($fw.Count) exports still forwarded (first: $($fw[0].Name) -> $($fw[0].Forward))" }
  $badImp = @($v.Imports | Where-Object { $_.ToLower() -ne 'kernel32.dll' -and $_.ToLower() -notlike 'api-ms-win-*' })
  if ($badImp.Count) { $bad += "imports $($badImp -join ', ') (want kernel32.dll only)" }
  Say ("  peview {0}: machine={1} exports={2} implemented_here={3} imports={4}: {5}" -f $pair[0], $v.Machine, $v.Exports.Count, $($v.Exports.Count - $fw.Count), $($v.Imports -join ','), $(if ($bad.Count) { 'NO' } else { 'yes' }))
  if ($bad.Count) { Fail "peview $($pair[0]) view: $($bad -join '; ')" }
}
if ($impDlls.Count -and (@($impDlls | Where-Object { $_.Trim().ToLower() -ne 'kernel32.dll' }).Count)) {
  Fail "the shim imports non-system DLLs (dumpbin native view): $($impDlls -join ', ')"
}
$fvF = [Diagnostics.FileVersionInfo]::GetVersionInfo($fwd)
Say "  FileVersion $($fvF.FileVersion) (want $verStr), $((Get-Item -LiteralPath $fwd).Length) bytes, ARM64X fixups $($vf.Relocs) (+$($vf.Deltas) delta)"
if ($fvF.FileVersion -ne $verStr) { Fail "DLL FileVersion '$($fvF.FileVersion)', want $verStr" }
# 第 4 步核对通过后再写入缓存（先落临时目录并最后写 cache-meta.txt，避免并发半写污染）。
if ($useCache -and -not $cacheHit) {
  try {
    New-Item -ItemType Directory -Force $cacheDir | Out-Null
    $tmpSuffix = ".tmp.$PID.$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
    foreach ($it in $cacheItems) {
      $dstFile = Join-Path $cacheDir $it.Cache
      $tmpFile = "$dstFile$tmpSuffix"
      Copy-Item -LiteralPath (Join-Path $WorkDir $it.Work) -Destination $tmpFile -Force
      Move-Item -LiteralPath $tmpFile -Destination $dstFile -Force
    }
    $tmpMeta = "$cacheMeta$tmpSuffix"
    [IO.File]::WriteAllText($tmpMeta, $cacheKeyText, $utf8)
    Move-Item -LiteralPath $tmpMeta -Destination $cacheMeta -Force
    Say "UMDFWD cache saved: $cacheDir"
  } catch {
    Say "WARNING: failed to save umdfwd cache ($($_.Exception.Message))"
  }
}

# ---- 5. PC 演练 ------------------------------------------------------------------------------------------------------
Say '=== PC loader drill (x64 host: plain x64 shim + the x64 entity in pctest\; shimcheck loads with flags 0 like the system loaders)'
$entInPcInit = Join-Path $WorkDir "pctest\$X64Target"
if (Test-Path -LiteralPath $entInPcInit) { Remove-Item -LiteralPath $entInPcInit -Force }
$linkedPc = $false
if ($env:GPUWIN_NO_HARDLINK -ne '1') {
  try {
    [void](New-Item -ItemType HardLink -Path $entInPcInit -Target $x -ErrorAction Stop)
    $linkedPc = $true
  } catch { $linkedPc = $false }
}
if (-not $linkedPc) { Copy-Item -LiteralPath $x $entInPcInit -Force }
$scx = Join-Path $WorkDir 'shimcheck-x64.exe'
$fcx = Join-Path $WorkDir 'fwdcheck-x64.exe'
$pcf = Join-Path $WorkDir "pctest\$OutputName"
$o1 = @(& $scx $pcf "-$Kind" 2>&1 | ForEach-Object { "$_" }); $c1 = $LASTEXITCODE
[IO.File]::WriteAllLines((Join-Path $WorkDir 'shimcheck-pc.txt'), [string[]]$o1, $utf8)
$o1 | Where-Object { $_ -match '^SHIMCHECK-|^RESULT' } | ForEach-Object { Say "  $_" }
if ($c1 -ne 0) { Fail "shimcheck-x64 exit ${c1}: the shim did not load the entity from its own directory (see shimcheck-pc.txt)" }
if ($IsD3d) {
  # D3D 运行时用标志 8 装注册名，另核一次：全部导出在本模块里实现（没有转发项）。
  $o3 = @(& $fcx $pcf -shim 2>&1 | ForEach-Object { "$_" }); $c3 = $LASTEXITCODE
  [IO.File]::WriteAllLines((Join-Path $WorkDir 'fwdcheck-pc.txt'), [string[]]$o3, $utf8)
  $o3 | Where-Object { $_ -match '^FWDCHECK-(LOAD|SHIM|TARGET|SUMMARY)|^RESULT' } | ForEach-Object { Say "  fwdcheck: $_" }
  if ($c3 -ne 0) { Fail "fwdcheck-x64 -shim exit ${c3}: the shim still forwards exports or they do not resolve in it (see fwdcheck-pc.txt)" }
}
# 负例：实体挪走。期望：调用回失败值、RESULT fail（退出 1）、进程不崩、DBWIN 捕到 RKSHIM 诊断
#（含实体全路径与 GetLastError 126）。运行完放回并复核哈希。
$entInPc = Join-Path $WorkDir "pctest\$X64Target"
$entOff = "$entInPc.off"
Rename-Item -LiteralPath $entInPc -NewName ([IO.Path]::GetFileName($entOff)) -Force
try {
  $o2 = @(& $scx $pcf "-$Kind" 2>&1 | ForEach-Object { "$_" }); $c2 = $LASTEXITCODE
  [IO.File]::WriteAllLines((Join-Path $WorkDir 'shimcheck-pc-noentity.txt'), [string[]]$o2, $utf8)
  $o2 | Where-Object { $_ -match '^SHIMCHECK-|^RESULT' } | ForEach-Object { Say "  -noentity: $_" }
  $dbg = @($o2 | Where-Object { $_ -match '^SHIMCHECK-DBG ' })
  if ($c2 -eq 0) { Fail 'shimcheck-x64 still passed with the entity removed (want RESULT fail)' }
  if (-not $dbg.Count) { Fail 'shimcheck-x64 -noentity: no RKSHIM diagnostic captured (want one line with the entity path and GetLastError)' }
  if ($dbg[0] -notmatch [Regex]::Escape($X64Target) -or $dbg[0] -notmatch 'GetLastError 126') {
    Fail "shimcheck-x64 -noentity: diagnostic line lacks the entity path or err 126: $($dbg[0])"
  }
} finally {
  if (Test-Path -LiteralPath $entOff) { Rename-Item -LiteralPath $entOff -NewName ([IO.Path]::GetFileName($entInPc)) -Force }
}
$hEnt = & $sha $x
if ((& $sha $entInPc) -ne $hEnt) { Fail "$entInPc differs from the input entity after the negative drill" }

# ---- 6. 三件进 -OutDir ------------------------------------------------------------------------------------------------
$hF = & $sha $fwd; $hA = & $sha $a; $hX = $hEnt
if ($OutDir) {
  $od = [IO.Path]::GetFullPath($OutDir)
  New-Item -ItemType Directory -Force $od | Out-Null
  Copy-Item -LiteralPath $fwd (Join-Path $od $OutputName) -Force
  foreach ($entPair in @(@($a, $Arm64Target, $hA), @($x, $X64Target, $hX))) {
    $dstEnt = Join-Path $od $entPair[1]
    if (Test-Path -LiteralPath $dstEnt) { Remove-Item -LiteralPath $dstEnt -Force }
    $linkedEnt = $false
    if ($env:GPUWIN_NO_HARDLINK -ne '1') {
      try {
        [void](New-Item -ItemType HardLink -Path $dstEnt -Target $entPair[0] -ErrorAction Stop)
        $linkedEnt = $true
      } catch { $linkedEnt = $false }
    }
    if (-not $linkedEnt) { Copy-Item -LiteralPath $entPair[0] $dstEnt -Force }
  }
  foreach ($p in @(@($OutputName, $hF), @($Arm64Target, $hA), @($X64Target, $hX))) {
    if ((& $sha (Join-Path $od $p[0])) -ne $p[1]) { Fail "$od\$($p[0]) differs from its source after the copy" }
  }
  Say "  copied into $od"
}
Say "UMDFWD shim $OutputName sha256 $hF version $verStr (ARM64X code shim from ${ShimSource}: native -> $Arm64Base, ec -> $X64Base; $($na.Count) exports implemented here; lazy LoadLibraryExW(0x8) on first call$(if ($DevRedirect) { '; dev-redirect=1' }))"
Say "UMDFWD arm64 $Arm64Target sha256 $hA from $a (source $srcA)"
Say "UMDFWD x64 $X64Target sha256 $hX from $x (source $srcX)"
Say "UMDFWD tools $(Join-Path $WorkDir 'shimcheck-arm64.exe') sha256 $(& $sha (Join-Path $WorkDir 'shimcheck-arm64.exe')); $scx sha256 $(& $sha $scx); $(Join-Path $WorkDir 'fwdcheck-arm64.exe') sha256 $(& $sha (Join-Path $WorkDir 'fwdcheck-arm64.exe')); $fcx sha256 $(& $sha $fcx)"
Say "UMDFWD workdir $WorkDir"
Save-Log
exit 0
