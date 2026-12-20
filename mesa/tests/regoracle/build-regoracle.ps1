# 构建 regoracle：用 VS 自带的 clang-cl 编译 MPP 的解码栈（MPP 源码不改、不打补丁），
# 产物写在仓库的 mesa\tests\out\regoracle-x64 下。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-ORCL
#
# 不写 MPP 树：产物目录落在 MPP 树里时停止；不在 MPP 里运行任何程序或脚本，
# 只用两条只读的 git 查询（rev-parse HEAD 与 status --short）。
# MPP 的版本钉在 $PinnedCommit；-MppCommit 只在换了要对照的 MPP 版本时给出。
#
# 用法：pwsh -NoProfile -File mesa\tests\regoracle\build-regoracle.ps1 -Mpp <MPP 根>
#         [-OutDir <产物目录>] [-MppCommit <提交>] [-CompileOnly] [-Clean]
param(
  [Parameter(Mandatory)] [string] $Mpp,
  [string] $OutDir,
  [string] $MppCommit,
  [switch] $CompileOnly,
  [switch] $Clean
)

$ErrorActionPreference = 'Stop'

# 已知差异表与寄存器库的对照结果随 MPP 版本变，所以版本不符时停止。
$PinnedCommit = '7916c3cc000fefc0bdf96636b7d54fe174724f44'
$ScriptPath = $PSCommandPath
$ScriptDir = $PSScriptRoot
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir '..\..\..')).Path
$ListFile = Join-Path $ScriptDir 'mpp-sources.txt'
$ShimDir = Join-Path $ScriptDir 'mppwin'

# 本程序自身的源文件：路径相对脚本目录，每个翻译单元一个目标文件。
# Gnu 为真：文件包含 MPP 的头，用 GNU C 模式（MPP 的头里有语句表达式与 typeof）
# 并把 MPP 的头目录按系统包含目录给出，头里的告警不计入本程序的警告数。
# 本程序自己的文件一律 /W4 /WX，0 警告是判据。
$OwnSources = @(
  @{ Path = 'mppwin\mppwin.c';       Gnu = $false },
  @{ Path = 'mppwin\os_layer.c';     Gnu = $true },
  @{ Path = 'rofake_plat.c';         Gnu = $true },
  @{ Path = 'rofake_dev.c';          Gnu = $true },
  @{ Path = 'regoracle_mpp.c';       Gnu = $true },
  @{ Path = 'regoracle_streams.c';   Gnu = $false },
  @{ Path = 'regoracle_cmp.c';       Gnu = $false },
  @{ Path = 'regoracle.c';           Gnu = $false }
)

# 本项目的文件还包含本目录以外的头：解码探针的向量头与生成头、驱动的用户态可包含
# 头（video_wtab.h 与 rk3588gpu_wddm.h）。目标文件不跟踪头依赖，这些头改了要重编，
# 这些头的时间也计入增量判据。
$ExtraHeaderDirs = @(
  (Join-Path $RepoRoot 'mesa\tests\vdecprobe'),
  (Join-Path $RepoRoot 'driver')
)

function Stop-Build {
  param([string] $Object, [string] $Reason)
  [Console]::Out.WriteLine("BUILD-REGORACLE FAIL ${Object}: $Reason")
  exit 1
}

# ---- 1. 输入核对 ----------------------------------------------------------------------------------------------------
if (-not (Test-Path -LiteralPath $Mpp -PathType Container)) { Stop-Build 'mpp root' "not a directory: $Mpp" }
$MppRoot = (Resolve-Path -LiteralPath $Mpp).Path.TrimEnd('\')
if (-not (Test-Path -LiteralPath (Join-Path $MppRoot 'mpp\mpp.c'))) {
  Stop-Build 'mpp root' "not an MPP source tree (mpp\mpp.c is missing): $MppRoot"
}
if (-not (Test-Path -LiteralPath $ListFile)) { Stop-Build 'source list' "missing file: $ListFile" }
if (-not (Test-Path -LiteralPath $ShimDir -PathType Container)) { Stop-Build 'shim headers' "missing directory: $ShimDir" }

if (-not $OutDir) { $OutDir = Join-Path $RepoRoot 'mesa\tests\out\regoracle-x64' }
$OutFull = [IO.Path]::GetFullPath($OutDir).TrimEnd('\')

# 产物目录在 MPP 树里时停止：MPP 与 ext-src 下不写任何文件。
if ($OutFull.Equals($MppRoot, [StringComparison]::OrdinalIgnoreCase) -or
    $OutFull.StartsWith($MppRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
  Stop-Build 'out dir' "inside the MPP tree: $OutFull"
}

$ExpectedCommit = if ($MppCommit) { $MppCommit } else { $PinnedCommit }
$ActualCommit = & git -C $MppRoot rev-parse HEAD
$GitExit = $LASTEXITCODE
if ($GitExit -ne 0 -or -not $ActualCommit) { Stop-Build 'mpp commit' "git rev-parse HEAD failed in $MppRoot" }
$ActualCommit = @($ActualCommit)[0].Trim()
if ($ActualCommit -ne $ExpectedCommit) {
  Stop-Build 'mpp commit' "expected $ExpectedCommit, actual $ActualCommit"
}
$StatusLines = @(& git -C $MppRoot status --short)

# ---- 2. 源码清单与工具链 --------------------------------------------------------------------------------------------
$Sources = @(Get-Content -LiteralPath $ListFile | ForEach-Object { $_.Trim() } |
  Where-Object { $_ -and -not $_.StartsWith('#') })
if ($Sources.Count -eq 0) { Stop-Build 'source list' "no source file listed in $ListFile" }

$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$LlvmDir = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
$ClangCl = Join-Path $LlvmDir 'clang-cl.exe'
$LldLink = Join-Path $LlvmDir 'lld-link.exe'
if (-not (Test-Path -LiteralPath $ClangCl)) { Stop-Build 'toolchain' "clang-cl not found: $ClangCl" }
if (-not (Test-Path -LiteralPath $LldLink)) { Stop-Build 'toolchain' "lld-link not found: $LldLink" }

$envLines = & cmd.exe /d /c "`"$VcVars`" x64 >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Stop-Build 'toolchain' "vcvarsall x64 failed: $VcVars" }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}

$GenDir = Join-Path $OutFull 'gen'
$ObjDir = Join-Path $OutFull 'obj'
$InfoFile = Join-Path $OutFull 'build-info.txt'

if ($Clean) {
  if (Test-Path -LiteralPath $OutFull) { Remove-Item -LiteralPath $OutFull -Recurse -Force }
}
New-Item -ItemType Directory -Force $GenDir, $ObjDir | Out-Null

# ---- 3. version.h 与编译参数 ---------------------------------------------------------------------------------------
# MPP 的 CMake 把 mpp\version.h 写进它的源码树；这里按同一组宏名写在产物目录，
# 内容是本项目自写的文本。
$VersionText = (@(
    '/* 由 regoracle 的构建脚本生成：MPP 的版本与历史条目。 */',
    '#ifndef VERSION_H',
    '#define VERSION_H',
    '',
    "#define MPP_VERSION             `"$($ActualCommit.Substring(0, 12))`"",
    '#define MPP_VER_HIST_CNT        0',
    '#define MPP_VER_HIST_0          ""',
    '#define MPP_VER_HIST_1          ""',
    '#define MPP_VER_HIST_2          ""',
    '#define MPP_VER_HIST_3          ""',
    '#define MPP_VER_HIST_4          ""',
    '#define MPP_VER_HIST_5          ""',
    '#define MPP_VER_HIST_6          ""',
    '#define MPP_VER_HIST_7          ""',
    '#define MPP_VER_HIST_8          ""',
    '#define MPP_VER_HIST_9          ""',
    '',
    '#endif /* VERSION_H */'
  ) -join "`r`n") + "`r`n"
$VersionFile = Join-Path $GenDir 'version.h'
$VersionOld = if (Test-Path -LiteralPath $VersionFile) { [IO.File]::ReadAllText($VersionFile) } else { '' }
if ($VersionOld -ne $VersionText) { [IO.File]::WriteAllText($VersionFile, $VersionText) }

$MppIncludeDirs = @(
  (Join-Path $MppRoot 'inc'),
  (Join-Path $MppRoot 'osal'),
  (Join-Path $MppRoot 'osal\inc'),
  (Join-Path $MppRoot 'osal\allocator'),
  (Join-Path $MppRoot 'osal\driver\inc'),
  (Join-Path $MppRoot 'mpp'),
  (Join-Path $MppRoot 'mpp\inc'),
  (Join-Path $MppRoot 'mpp\base\inc'),
  (Join-Path $MppRoot 'mpp\common'),
  (Join-Path $MppRoot 'mpp\codec\inc'),
  (Join-Path $MppRoot 'mpp\codec\dec\common'),
  (Join-Path $MppRoot 'mpp\codec\rc'),
  (Join-Path $MppRoot 'mpp\codec\inc\rc'),
  (Join-Path $MppRoot 'mpp\codec\enc\h264'),
  (Join-Path $MppRoot 'mpp\codec\enc\h265'),
  (Join-Path $MppRoot 'mpp\hal\inc'),
  (Join-Path $MppRoot 'mpp\hal\common'),
  (Join-Path $MppRoot 'mpp\hal\common\av1'),
  (Join-Path $MppRoot 'mpp\hal\common\h264'),
  (Join-Path $MppRoot 'mpp\hal\common\h265'),
  (Join-Path $MppRoot 'mpp\hal\common\jpeg'),
  (Join-Path $MppRoot 'mpp\hal\worker\inc'),
  (Join-Path $MppRoot 'mpp\hal\rkenc\common'),
  (Join-Path $MppRoot 'mpp\hal\rkdec\inc'),
  (Join-Path $MppRoot 'mpp\hal\rkdec\av1d'),
  (Join-Path $MppRoot 'mpp\hal\vpu\common'),
  (Join-Path $MppRoot 'mpp\vproc\inc'),
  (Join-Path $MppRoot 'kmpp\inc'),
  (Join-Path $MppRoot 'kmpp\base\inc'),
  # MPP 的 ROI 工具库在 utils 下：编码驱动要包含 mpp_enc_roi_utils.h。
  (Join-Path $MppRoot 'utils')
)
# 替身头与生成的头排在最前面：MPP 的 #include <unistd.h> 一类要落到替身头。
$IncludeDirs = @($ShimDir, $GenDir) + $MppIncludeDirs

# 解码器与编码器的缺省宏取自 mpp\codecs.cmake 的 HAVE_* 一组；GNU C 模式与
# 强制包含头见 design.md。MPEG-1 与 MPEG-2 是同一个宏 HAVE_MPEG2D。
# HAVE_H264E、HAVE_H265E 与 HAVE_JPEGE 同时决定 enc_impl.c 的编码器表（开三项）
# 与 mpp\mpi.c 的支持表。三个宏各由 mpp\codecs.cmake 里同名的 ENABLE_* 选项定义
# （JPEG 一项在第 118～124 行）；HAVE_VEPU2 是 CMake 的构建变量，这里不定义
# （C 里同名的宏是能力位 `(1 << VPU_CLIENT_VEPU2)`）。
$MppMacros = @('_GNU_SOURCE', '_CRT_SECURE_NO_WARNINGS', 'HAVE_H264D', 'HAVE_H265D', 'HAVE_VP9D', 'HAVE_AV1D',
  'HAVE_MPEG2D', 'HAVE_MPEG4D', 'HAVE_VP8D', 'HAVE_JPEGD', 'HAVE_H264E', 'HAVE_H265E', 'HAVE_JPEGE')
$MppCFlags = @('--target=x86_64-pc-windows-msvc', '/nologo', '/c', '/utf-8',
  '/clang:-std=gnu11', '/FI', 'mppwin_prelude.h', '-w', '/O1', '/Zi', '/MT')
$MppDefArgs = @(); foreach ($d in $MppMacros) { $MppDefArgs += "/D$d" }
$MppIncArgs = @(); foreach ($i in $IncludeDirs) { $MppIncArgs += @('/I', $i) }

# 本项目的文件：与 build-tests.ps1 的程序表同一组参数。
$OwnCFlags = @('--target=x86_64-pc-windows-msvc', '/nologo', '/c', '/W4', '/WX', '/O2', '/Zi', '/MT', '/utf-8',
  '-D_CRT_SECURE_NO_WARNINGS')
$OwnIncArgs = @('/I', $ScriptDir, '/I', $ShimDir, '/I', $GenDir)
foreach ($i in $MppIncludeDirs) { $OwnIncArgs += @('/imsvc', $i) }
# 链接参数同 build-tests.ps1：只依赖系统 DLL，不静态依赖 VC 运行库。
$LFlags = @('/nologo', '/WX', '/DEBUG', '/SUBSYSTEM:CONSOLE', '/MACHINE:X64',
  '/OPT:REF', '/OPT:NOICF', '/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', 'kernel32.lib')
# 依赖的 DLL 白名单取自 build-tests.ps1 的 $SystemDlls。
$SystemDlls = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'cfgmgr32.dll', 'ucrtbase.dll', 'ntdll.dll',
  'ws2_32.dll', 'ole32.dll', 'shell32.dll', 'bcrypt.dll', 'setupapi.dll', 'version.dll', 'dxgi.dll', 'd3d12.dll',
  'bcryptprimitives.dll', 'userenv.dll', 'oleaut32.dll')

# 参数摘要：编译参数或清单变了就全量重编，否则按时间戳增量。
$ParamsText = @(
  "mpp commit $ActualCommit",
  "cflags $($MppCFlags -join ' ')",
  "defines $($MppDefArgs -join ' ')",
  "includes $($MppIncArgs -join ' ')",
  "own cflags $($OwnCFlags -join ' ')",
  "own includes $($OwnIncArgs -join ' ')",
  "ldflags $($LFlags -join ' ')",
  "own sources $($OwnSources | ForEach-Object { '{0} gnu={1}' -f $_.Path, $_.Gnu })",
  "source list $((Get-FileHash -LiteralPath $ListFile -Algorithm SHA256).Hash)",
  "script $((Get-FileHash -LiteralPath $ScriptPath -Algorithm SHA256).Hash)"
) -join "`r`n"
$ParamsFile = Join-Path $ObjDir 'params.txt'
$ParamsOld = if (Test-Path -LiteralPath $ParamsFile) { [IO.File]::ReadAllText($ParamsFile) } else { '' }
$ParamsChanged = $ParamsOld -ne $ParamsText
if ($ParamsChanged) { [IO.File]::WriteAllText($ParamsFile, $ParamsText) }

# 替身头的改动也要求重编：目标文件只依赖编译参数，不依赖头文件的依赖表。
$ShimTime = [datetime]::MinValue
foreach ($h in @(Get-ChildItem -LiteralPath $ShimDir -Recurse -File -Filter '*.h')) {
  if ($h.LastWriteTimeUtc -gt $ShimTime) { $ShimTime = $h.LastWriteTimeUtc }
}
# 本目录下的头也计入：目标文件不跟踪头依赖，头改了必须重编。
# MPP 的头不在这里：MPP 的提交核对只能发现版本变化，工作区脏时按 build-info 记录。
$OwnHeaderTime = [datetime]::MinValue
foreach ($dir in @($ScriptDir) + $ExtraHeaderDirs) {
  if (-not (Test-Path -LiteralPath $dir -PathType Container)) { continue }
  foreach ($h in @(Get-ChildItem -LiteralPath $dir -Recurse -File -Filter '*.h')) {
    if ($h.LastWriteTimeUtc -gt $OwnHeaderTime) { $OwnHeaderTime = $h.LastWriteTimeUtc }
  }
}
$RefTime = @(
  (Get-Item -LiteralPath $ListFile).LastWriteTimeUtc,
  (Get-Item -LiteralPath $ScriptPath).LastWriteTimeUtc,
  $ShimTime
) | Measure-Object -Maximum | ForEach-Object Maximum
# 本项目的目标文件还要看本目录的头：改 regoracle.h 一类只重编本项目的文件。
$OwnRefTime = @(
  (Get-Item -LiteralPath $ListFile).LastWriteTimeUtc,
  (Get-Item -LiteralPath $ScriptPath).LastWriteTimeUtc,
  $ShimTime,
  $OwnHeaderTime
) | Measure-Object -Maximum | ForEach-Object Maximum

Write-Host "== regoracle (x64) mpp $($ActualCommit.Substring(0, 12))"

# ---- 4. 编译 -------------------------------------------------------------------------------------------------------
$Compiled = 0
$Skipped = 0
$Warnings = 0
$MppObjs = @()
$InfoSources = [System.Collections.Generic.List[string]]::new()
$FirstFailure = $null

foreach ($rel in $Sources) {
  $src = Join-Path $MppRoot $rel
  if (-not (Test-Path -LiteralPath $src)) { Stop-Build $rel 'listed source file is missing' }
  $objName = ($rel -replace '[\\/]', '_') -replace '\.c$', '.obj'
  $obj = Join-Path $ObjDir $objName
  # 跳过的目标文件也要进链接：增量的判据只看时间，不改变链接输入。
  $MppObjs += $obj
  $InfoSources.Add(("  source        {0}  sha256 {1}" -f $rel, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash))

  # 目标文件要比参数摘要、清单、脚本、本目录的头与源文件自身都新才跳过。
  # 源文件的时间必须单独比较：MPP 的工作区可能是脏的，脚本不因此停下，
  # 源文件被改过时只能靠时间戳发现，否则会一直用旧的目标文件。
  $ObjTime = if (Test-Path -LiteralPath $obj) {
    (Get-Item -LiteralPath $obj).LastWriteTimeUtc
  } else {
    [datetime]::MinValue
  }
  $SrcTime = (Get-Item -LiteralPath $src).LastWriteTimeUtc
  if (-not $ParamsChanged -and $ObjTime -ge $RefTime -and $ObjTime -ge $SrcTime) {
    $Skipped++
    continue
  }

  # MPP 的 .c 用同目录的私有头，所以每个文件自己的目录也进包含路径。
  $dirArg = @('/I', (Split-Path -Parent $src))
  $out = & $ClangCl @MppCFlags @MppDefArgs @MppIncArgs @dirArg "/Fo$obj" $src 2>&1 | Out-String
  if ($LASTEXITCODE -ne 0) {
    $lines = @($out -split "`n")
    $first = $lines | Where-Object { $_ -match ': (error|fatal error): ' } | Select-Object -First 1
    if (-not $first) { $first = $lines | Where-Object { $_.Trim() } | Select-Object -Last 1 }
    $FirstFailure = "$rel -> $($first.Trim())"
    break
  }
  $Warnings += @($out -split "`n" | Where-Object { $_ -match ': warning: ' }).Count
  $Compiled++
  Write-Host "   compile $rel"
}

if ($FirstFailure) { Stop-Build 'mpp source' $FirstFailure }

# ---- 5. 本项目的文件：编译与链接 ----------------------------------------------------------------------------------
$ExeFile = Join-Path $OutFull 'regoracle.exe'
$PdbFile = Join-Path $OutFull 'regoracle.pdb'
$OwnCompiled = 0
$OwnSkipped = 0
$OwnObjs = @()
$OwnInfo = [System.Collections.Generic.List[string]]::new()
$ExeInfo = [System.Collections.Generic.List[string]]::new()

if (-not $CompileOnly) {
  # 本项目的文件按同一判据增量：目标文件比源文件、脚本、清单与参数摘要都新才跳过。
  foreach ($entry in $OwnSources) {
    $src = Join-Path $ScriptDir $entry.Path
    if (-not (Test-Path -LiteralPath $src)) { Stop-Build 'own source' "listed source file is missing: $($entry.Path)" }
    $obj = Join-Path $ObjDir ("own_{0}.obj" -f ([IO.Path]::GetFileNameWithoutExtension($entry.Path)))
    $OwnObjs += $obj
    $OwnInfo.Add(("  own source    {0}  sha256 {1}" -f $entry.Path, (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash))

    $ObjTime = if (Test-Path -LiteralPath $obj) { (Get-Item -LiteralPath $obj).LastWriteTimeUtc } else { [datetime]::MinValue }
    $SrcTime = (Get-Item -LiteralPath $src).LastWriteTimeUtc
    if (-not $ParamsChanged -and $ObjTime -ge $OwnRefTime -and $ObjTime -ge $SrcTime) {
      $OwnSkipped++
      continue
    }

    $gnuFlags = @()
    if ($entry.Gnu) { $gnuFlags = @('/clang:-std=gnu11') }
    $out = & $ClangCl @OwnCFlags @OwnIncArgs @gnuFlags "/Fo$obj" $src 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) {
      $lines = @($out -split "`n")
      $first = $lines | Where-Object { $_ -match ': (error|fatal error): ' } | Select-Object -First 1
      if (-not $first) { $first = $lines | Where-Object { $_.Trim() } | Select-Object -Last 1 }
      Stop-Build 'own source' "$($entry.Path) -> $($first.Trim())"
    }
    $OwnWarnings = @($out -split "`n" | Where-Object { $_ -match ': warning: ' }).Count
    $Warnings += $OwnWarnings
    $OwnCompiled++
    Write-Host "   compile $($entry.Path)"
  }

  & $LldLink @LFlags "/OUT:$ExeFile" "/PDB:$PdbFile" @OwnObjs @MppObjs
  if ($LASTEXITCODE -ne 0) { Stop-Build 'link' "lld-link failed for $ExeFile" }
  if (-not (Test-Path -LiteralPath $ExeFile)) { Stop-Build 'link' "linker did not write $ExeFile" }

  # PE 核对：只编 x64，只依赖系统 DLL。
  $hdr = & dumpbin /nologo /headers $ExeFile
  if ($LASTEXITCODE -ne 0) { Stop-Build 'pe headers' "dumpbin /headers failed for $ExeFile" }
  $MachineLine = ($hdr | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1).Trim()
  if ($MachineLine -ne '8664 machine (x64)') {
    Stop-Build 'pe machine' "expected '8664 machine (x64)', actual '$MachineLine'"
  }
  $dep = & dumpbin /nologo /dependents $ExeFile
  if ($LASTEXITCODE -ne 0) { Stop-Build 'pe dependents' "dumpbin /dependents failed for $ExeFile" }
  $Deps = @($dep | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '\.dll$' -and $_ -notmatch '^Dump of file ' })
  $BadDeps = @($Deps | Where-Object {
      $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
  if ($BadDeps) { Stop-Build 'pe dependents' "non-system DLL: $($BadDeps -join ', ')" }
  $VcDeps = @($Deps | Where-Object { $_ -match '^vcruntime|^msvcp' })
  if ($VcDeps) { Stop-Build 'pe dependents' "static dependency on the VC runtime: $($VcDeps -join ', ')" }

  $ExeInfo.Add(("  executable    {0}  {1} bytes  sha256 {2}" -f $ExeFile, (Get-Item -LiteralPath $ExeFile).Length,
    (Get-FileHash -LiteralPath $ExeFile -Algorithm SHA256).Hash))
  $ExeInfo.Add(("  pdb           {0}" -f $PdbFile))
  $ExeInfo.Add(("  machine       {0}" -f $MachineLine))
  $ExeInfo.Add(("  dependents    {0}" -f ($Deps -join ' ')))
}

# ---- 6. 构建记录与末行 ----------------------------------------------------------------------------------------------
$info = [System.Collections.Generic.List[string]]::new()
$info.Add("regoracle build-regoracle.ps1  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')")
$info.Add("  mpp root      $MppRoot")
$info.Add("  mpp commit    $ActualCommit (expected $ExpectedCommit)")
$info.Add("  mpp status    $($StatusLines.Count) line(s)")
$info.Add("  out dir       $OutFull")
$info.Add("  clang-cl      $((& $ClangCl --version | Select-Object -First 1).Trim())  --target=x86_64-pc-windows-msvc")
$info.Add("  msvc          $env:VCToolsVersion (vcvarsall x64), SDK $($env:WindowsSDKVersion.TrimEnd('\'))")
$info.Add("  cflags        $($MppCFlags -join ' ')")
$info.Add("  defines       $($MppDefArgs -join ' ')")
$info.Add("  includes      $($IncludeDirs -join ' ; ')")
$info.Add("  own cflags    $($OwnCFlags -join ' ')")
$info.Add("  own includes  $($OwnIncArgs -join ' ; ')")
$info.Add("  ldflags       $($LFlags -join ' ')")
$info.Add("  source list   $ListFile  sha256 $((Get-FileHash -LiteralPath $ListFile -Algorithm SHA256).Hash)")
$info.Add("  version.h     $((Get-FileHash -LiteralPath $VersionFile -Algorithm SHA256).Hash)")
foreach ($l in $InfoSources) { $info.Add($l) }
foreach ($l in $OwnInfo) { $info.Add($l) }
foreach ($l in $ExeInfo) { $info.Add($l) }


if ($CompileOnly) {
  $Last = "BUILD-REGORACLE PASS compile-only mpp=$($ActualCommit.Substring(0, 12)) mpp_files=$($Sources.Count) warnings=$Warnings"
} else {
  $Last = "BUILD-REGORACLE PASS mpp=$($ActualCommit.Substring(0, 12)) mpp_files=$($Sources.Count) own_files=$($OwnSources.Count) warnings=$Warnings machine=X64"
}
$info.Add("")
$info.Add("  compiled      $Compiled MPP file(s), $OwnCompiled own file(s)")
$info.Add("  up to date    $Skipped MPP file(s), $OwnSkipped own file(s)")
$info.Add("  warnings      $Warnings")
$info.Add("  result        $Last")
[IO.File]::WriteAllLines($InfoFile, $info)

[Console]::Out.WriteLine($Last)
exit 0
