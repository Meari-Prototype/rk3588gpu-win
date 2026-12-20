# build-mft.ps1：用 MSVC 编硬件 MJPEG 解码 MFT 的 DLL 与单测工具 mjpgtool.exe。
#   三个架构同一组参数；产物核对机器类型、五个导出与导入的 DLL；写 source.txt。
#   不碰板子、不下载、不安装，也不写用户的注册表。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-ENC-MJMFT
<#
.SYNOPSIS
  pwsh -NoProfile -File mft\build-mft.ps1 -Arch arm64|x64|x86 [-FileVersion a.b.c.d] [-OutDir <目录>]

.DESCRIPTION
  1. 经 VS BuildTools 的 vcvarsall.bat 取编译器环境（arm64 = x64_arm64，x64 = x64，x86 = x64_x86），
     cl /W4 /WX /utf-8 编两份：rk3588gpu_mjpgdec_<arch>.dll（mjpgdec.c、mjpglog.c、mjpgdev.c、
     mjpgsys.c、mjpgdec.rc、mjpgdec.def）与 mjpgtool.exe（mjpgtool.c 加上 DLL 的四个 .c，定义
     MJD_TOOL 去掉导出与 DllMain；另加包含目录 mesa\tests\vdecprobe：单测拿 vdecprobe 的 JPEG
     内置图作真实输入）。0 警告才算过；/MT 使产物不依赖 VCRUNTIME140.dll。
  2. 用 dumpbin 核对 DLL：机器类型对；导出恰好五个名字；导入只有系统 DLL。原文写进产物目录的
     dumpbin-<arch>.txt。mjpgtool.exe 的机器类型也核对。
  3. 两个产物复制进产物目录，并写 source.txt（五行，与 mesa\build.ps1 的 -D3d12 档同一格式：
     src、head、dirty、arch、builddir）。
  4. 产物目录：-OutDir 给出时用它；否则 out\mft\<yyyyMMdd-HHmmss>\<arch>\。同一个 HEAD 上的多次
     -Arch 调用复用同一个时间目录，三个架构因此落在同一目录的不同 arch 子目录；HEAD 变化时另建
     时间目录，避免上一轮提交的产物与新产物混在一起。中间文件在 out\mft\obj\<arch>\。
  5. 增量：源文件（.c、.h、.def 与 .rc）都比产物旧、且编译与链接参数与本架构上次相同时不重编；源文件
     或参数一变就重编。每次运行都重新核对 PE。链接加 /pdbaltpath:%_PDB%：DLL 与 exe 的调试目录只记 PDB
     文件名，不嵌本机绝对路径。
.EXAMPLE
  pwsh -NoProfile -File mft\build-mft.ps1 -Arch x64
.EXAMPLE
  pwsh -NoProfile -File mft\build-mft.ps1 -Arch arm64 -FileVersion 30.0.1125.1350
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][ValidateSet('arm64', 'x64', 'x86')][string]$Arch,
  [string]$FileVersion = '0.0.0.0',
  [string]$OutDir = '',
  [switch]$NoCache
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$srcDir = Join-Path $PSScriptRoot 'mjpgdec'
$utf8 = [Text.UTF8Encoding]::new($false)
$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$Dumpbin = Join-Path $VsRoot 'VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\dumpbin.exe'

# 三个架构的 vcvarsall 参数、PE Machine 与 dumpbin /headers 的机器行原文、链接器机器名、实体名。
$archInfo = @{
  arm64 = @{ VcVars = 'x64_arm64'; MachineText = 'AA64 machine (ARM64)'; LinkMachine = 'ARM64'; Dll = 'rk3588gpu_mjpgdec_arm64.dll' }
  x64   = @{ VcVars = 'x64';       MachineText = '8664 machine (x64)';   LinkMachine = 'X64';   Dll = 'rk3588gpu_mjpgdec_x64.dll' }
  x86   = @{ VcVars = 'x64_x86';   MachineText = '14C machine (x86)';    LinkMachine = 'X86';   Dll = 'rk3588gpu_mjpgdec_x86.dll' }
}
$info = $archInfo[$Arch]

function Fail([string]$message) {
  Write-Host "MFT-BUILD FAILED: $message"
  exit 1
}

foreach ($tool in $VcVars, $Dumpbin) {
  if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) { Fail "tool not found: $tool" }
}
$ver = $FileVersion.Split('.')
if ($ver.Count -ne 4 -or @($ver | Where-Object { $_ -notmatch '^\d+$' -or [int64]$_ -gt 65535 }).Count -ne 0) {
  Fail "bad -FileVersion '$FileVersion' (a.b.c.d, each <= 65535)"
}
$env:VSLANG = '1033'   # 编译器诊断用英文，便于在日志里检索 warning 与 error 的编号

$dllName = $info.Dll
$objRoot = Join-Path $root 'out\mft\obj'
$objDir = Join-Path $objRoot $Arch
$toolObjDir = Join-Path $objDir 'tool'
New-Item -ItemType Directory -Force $objDir, $toolObjDir | Out-Null
$dllPath = Join-Path $objDir $dllName
$exePath = Join-Path $objDir 'mjpgtool.exe'

# ---- 1. 产物目录 -----------------------------------------------------------------------------------------------------
# 缺省按 HEAD 选时间目录：同一提交上的三个 -Arch 调用写进同一目录，下游按 x64\ 与 x86\ 取同一轮的产物。
function Get-GitValue([string]$arguments) {
  $value = @(& git -C $root $arguments.Split(' ') 2>$null | Select-Object -First 1)
  if ($value.Count -and $value[0].Trim()) { return $value[0].Trim() }
  return 'unknown'
}
$head = Get-GitValue 'rev-parse HEAD'
$stampDir = ''
if ($OutDir -ne '') {
  $stampDir = [IO.Path]::GetFullPath($OutDir, (Get-Location).Path)
} else {
  $sessionFile = Join-Path $objRoot 'session.txt'
  if (Test-Path -LiteralPath $sessionFile -PathType Leaf) {
    $session = @(Get-Content -LiteralPath $sessionFile)
    $sessionHead = @($session | Where-Object { $_ -match '^head\s' } | ForEach-Object { ($_ -replace '^head\s+', '').Trim() })
    $sessionDir = @($session | Where-Object { $_ -match '^dir\s' } | ForEach-Object { ($_ -replace '^dir\s+', '').Trim() })
    if ($sessionHead.Count -and $sessionDir.Count -and $sessionHead[0] -eq $head -and
        (Test-Path -LiteralPath $sessionDir[0] -PathType Container)) {
      $stampDir = $sessionDir[0]
    }
  }
  if (-not $stampDir) {
    $stampDir = [IO.Path]::GetFullPath((Join-Path $root ("out\mft\{0}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))))
    [IO.File]::WriteAllLines($sessionFile, [string[]]@("dir      $stampDir", "head     $head"), $utf8)
  }
}
$archOut = Join-Path $stampDir $Arch
New-Item -ItemType Directory -Force $archOut | Out-Null

# ---- 2. 增量判定 -----------------------------------------------------------------------------------------------------
$cflags = @('/nologo', '/utf-8', '/MP', '/c', '/W4', '/WX', '/O2', '/Zi', '/FS', '/MT', '/GS', '/guard:cf',
  '/DUNICODE', '/D_UNICODE', '/DCOBJMACROS', '/DWIN32_LEAN_AND_MEAN', '/D_CRT_SECURE_NO_WARNINGS')
$libs = @('mfplat.lib', 'mfuuid.lib', 'd3d11.lib', 'dxgi.lib', 'dxguid.lib', 'ole32.lib')
# /pdbaltpath:%_PDB%：调试目录只记 PDB 文件名，不嵌本机绝对路径（实体随驱动包发布，WinDbg 按符号路径与 PDB 的
# GUID 找符号）。命令写进 .cmd 批处理执行，批处理里的 % 要写成 %%，link 收到的才是 %_PDB%。
$linkCommon = "/nologo /debug /pdbaltpath:%%_PDB%% /opt:ref /guard:cf /machine:$($info.LinkMachine)"
$dllSources = @((Join-Path $srcDir 'mjpgdec.c'), (Join-Path $srcDir 'mjpglog.c'), (Join-Path $srcDir 'mjpgdev.c'),
  (Join-Path $srcDir 'mjpgsys.c'))
$toolSources = @((Join-Path $srcDir 'mjpgtool.c')) + $dllSources
# 单测的 JPEG 头解析用例拿 vdecprobe 的内置图与 VpjParse 作真实输入与对照，只给工具的编译加这个
# 包含目录：DLL 不含 mjpgtest_*.h，不需要 vdecprobe。
$toolIncludeDir = (Join-Path $root 'mesa\tests\vdecprobe').Replace('\', '/')
$vdecJpegHdr = Join-Path $root 'mesa\tests\vdecprobe\vdecprobe_jpeg.h'
$sourceFiles = @($dllSources + $toolSources +
  (Join-Path $srcDir 'mjpgdec.def') + (Join-Path $srcDir 'mjpgdec.rc') +
  (Join-Path $PSScriptRoot 'build-mft.ps1') +
  @(Get-ChildItem -LiteralPath $srcDir -Filter '*.h' | ForEach-Object { $_.FullName }) +
  @(if (Test-Path -LiteralPath $vdecJpegHdr -PathType Leaf) { $vdecJpegHdr }))
$outputFiles = @($dllPath, $exePath,
  (Join-Path $objDir 'mjpgdec.obj'), (Join-Path $objDir 'mjpglog.obj'), (Join-Path $objDir 'mjpgdev.obj'),
  (Join-Path $objDir 'mjpgsys.obj'),
  (Join-Path $objDir 'mjpgdec.res'),
  (Join-Path $toolObjDir 'mjpgtool.obj'), (Join-Path $toolObjDir 'mjpgdec.obj'), (Join-Path $toolObjDir 'mjpglog.obj'),
  (Join-Path $toolObjDir 'mjpgdev.obj'), (Join-Path $toolObjDir 'mjpgsys.obj'))
# 将 FileVersion 与源码/参数签名拆开：仅版本号变化时复用缓存 DLL 并用 rcedit-x64.exe 原地改写版本资源，
# 仍完整执行第 4 步 dumpbin 与 FileVersion 校验。
$baseSigText = (@(
  "arch        $Arch"
  "vcvars      $($info.VcVars)"
  "machine     $($info.LinkMachine)"
  "cflags      $($cflags -join ' ')"
  "linkflags   $linkCommon"
  "toolinclude $toolIncludeDir"
  "libs        $($libs -join ' ')"
  "sources     $(@($sourceFiles | Select-Object -Unique | Sort-Object | ForEach-Object { [IO.Path]::GetRelativePath($root, $_) }) -join ',')"
) -join "`n") + "`n"
$sigFile = Join-Path $objDir 'build-flags.txt'
$rcedit = Join-Path (Split-Path -Parent $root) 'tools-ext\rcedit\rcedit-x64.exe'
$useCache = (-not $NoCache) -and ($env:GPUWIN_MFT_NOCACHE -ne '1')
$stageDll = Join-Path $archOut $dllName
$needBuild = $true
$stampedViaRcedit = $false
if ($useCache -and (Test-Path -LiteralPath $sigFile -PathType Leaf)) {
  $oldSig = [IO.File]::ReadAllText($sigFile)
  if ($oldSig -eq $baseSigText -and @($outputFiles | Where-Object { -not (Test-Path -LiteralPath $_ -PathType Leaf) }).Count -eq 0) {
    $oldestOutput = ($outputFiles | ForEach-Object { (Get-Item -LiteralPath $_).LastWriteTimeUtc } | Measure-Object -Minimum).Minimum
    $newestSource = ($sourceFiles | ForEach-Object { (Get-Item -LiteralPath $_).LastWriteTimeUtc } | Measure-Object -Maximum).Maximum
    if ($oldestOutput -gt $newestSource) {
      $cachedVer = [Diagnostics.FileVersionInfo]::GetVersionInfo($dllPath).FileVersion
      if ($cachedVer -eq $FileVersion) {
        $needBuild = $false
      } elseif (Test-Path -LiteralPath $rcedit -PathType Leaf) {
        Copy-Item -LiteralPath $dllPath -Destination $stageDll -Force
        $rcOut = @(& $rcedit $stageDll --set-file-version $FileVersion --set-product-version $FileVersion --set-version-string 'FileVersion' $FileVersion --set-version-string 'ProductVersion' $FileVersion 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -eq 0 -and ([Diagnostics.FileVersionInfo]::GetVersionInfo($stageDll).FileVersion -eq $FileVersion)) {
          $needBuild = $false
          $stampedViaRcedit = $true
        } else {
          Write-Host "WARNING: rcedit failed on cached $dllName (exit ${LASTEXITCODE}: $($rcOut -join ' ')); falling back to rebuild"
        }
      }
    }
  }
}

# ---- 3. 编 -----------------------------------------------------------------------------------------------------------
function Invoke-Vc([string[]]$commands) {
  $bat = Join-Path $objDir "build-$Arch.cmd"
  $body = @('@echo off', 'set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"',
    "call `"$VcVars`" $($info.VcVars) >nul || exit /b 1", "cd /d `"$objDir`"") +
    @($commands | ForEach-Object { "$_ || exit /b 1" })
  [IO.File]::WriteAllLines($bat, [string[]]$body, [Text.Encoding]::ASCII)
  Write-Host "=== build ($Arch, vcvarsall $($info.VcVars)): $bat"
  $output = @(& cmd.exe /d /c "`"$bat`"" 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($line in $output) { if ($line.Trim()) { Write-Host "  $line" } }
  if ($code -ne 0) { Fail "$Arch build failed (exit $code), see $bat" }
  return $output
}

$warnings = 0
if ($needBuild) {
  $rcFlags = "/nologo /d VER_MAJOR=$($ver[0]) /d VER_MINOR=$($ver[1]) /d VER_PATCH=$($ver[2]) /d VER_BUILD=$($ver[3]) /d MJD_BASENAME=rk3588gpu_mjpgdec"
  # /Fo 的目录写成正斜杠加结尾的斜杠：反斜杠加引号会被 cl 的命令行解析当作转义引号，
  # 整个参数与后面的源文件名并成一个，cl 报 D8003（缺少源文件名）。
  $objArg = ($objDir.Replace('\', '/') + '/')
  $toolObjArg = ($toolObjDir.Replace('\', '/') + '/')
  $output = Invoke-Vc @(
    "rc $rcFlags /fo `"$objDir\mjpgdec.res`" `"$srcDir\mjpgdec.rc`""
    "cl $($cflags -join ' ') /Fo`"$objArg`" `"$srcDir\mjpgdec.c`" `"$srcDir\mjpglog.c`" `"$srcDir\mjpgdev.c`" `"$srcDir\mjpgsys.c`""
    "link $linkCommon /dll /def:`"$srcDir\mjpgdec.def`" /out:`"$dllPath`" `"$objDir\mjpgdec.obj`" `"$objDir\mjpglog.obj`" `"$objDir\mjpgdev.obj`" `"$objDir\mjpgsys.obj`" `"$objDir\mjpgdec.res`" $($libs -join ' ')"
    "cl $($cflags -join ' ') /I`"$toolIncludeDir`" /DMJD_TOOL=1 /Fo`"$toolObjArg`" `"$srcDir\mjpgtool.c`" `"$srcDir\mjpgdec.c`" `"$srcDir\mjpglog.c`" `"$srcDir\mjpgdev.c`" `"$srcDir\mjpgsys.c`""
    "link $linkCommon /subsystem:console /out:`"$exePath`" `"$toolObjDir\mjpgtool.obj`" `"$toolObjDir\mjpgdec.obj`" `"$toolObjDir\mjpglog.obj`" `"$toolObjDir\mjpgdev.obj`" `"$toolObjDir\mjpgsys.obj`" $($libs -join ' ')"
  )
  $warnings = @($output | Where-Object { $_ -match '\bwarning [A-Z]+\d+|\bwarning LNK\d+' }).Count
  [IO.File]::WriteAllText($sigFile, $baseSigText, $utf8)
} elseif ($stampedViaRcedit) {
  Write-Host "MFT-BUILD SKIP arch=$Arch (no source or flag change; FileVersion stamped $FileVersion via rcedit)"
} else {
  Write-Host "MFT-BUILD SKIP arch=$Arch (no source or flag change since the last build)"
}
$checkDll = if ($stampedViaRcedit) { $stageDll } else { $dllPath }
foreach ($file in $checkDll, $exePath) {
  if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { Fail "no such output: $file" }
}

# ---- 4. 核产物 -------------------------------------------------------------------------------------------------------
$headers = @(& $Dumpbin /nologo /headers $checkDll 2>&1 | ForEach-Object { "$_" })
$exports = @(& $Dumpbin /nologo /exports $checkDll 2>&1 | ForEach-Object { "$_" })
$dependents = @(& $Dumpbin /nologo /dependents $checkDll 2>&1 | ForEach-Object { "$_" })
$exeHeaders = @(& $Dumpbin /nologo /headers $exePath 2>&1 | ForEach-Object { "$_" })
$dumpText = @('=== dumpbin /headers ' + $dllName) + $headers +
  @('', '=== dumpbin /exports ' + $dllName) + $exports +
  @('', '=== dumpbin /dependents ' + $dllName) + $dependents +
  @('', '=== dumpbin /headers mjpgtool.exe') + $exeHeaders
[IO.File]::WriteAllLines((Join-Path $archOut "dumpbin-$Arch.txt"), [string[]]$dumpText, $utf8)

$machineLine = @($headers | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1)
if (-not $machineLine.Count -or $machineLine[0] -notmatch [regex]::Escape($info.MachineText)) {
  Fail ("dumpbin /headers: machine line is not '$($info.MachineText)': {0}" -f $(if ($machineLine.Count) { $machineLine[0].Trim() } else { '(none)' }))
}
$exeMachineLine = @($exeHeaders | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1)
if (-not $exeMachineLine.Count -or $exeMachineLine[0] -notmatch [regex]::Escape($info.MachineText)) {
  Fail ("dumpbin /headers mjpgtool.exe: machine line is not '$($info.MachineText)'")
}

$expectedExports = @('DllCanUnloadNow', 'DllGetActivationFactory', 'DllGetClassObject', 'DllRegisterServer', 'DllUnregisterServer')
# PRIVATE 导出在 dumpbin 里写成 "名字 = 名字"（导出的名字等于本模块内的定义名），只取第一个名字。
$foundExports = @($exports | Where-Object { $_ -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([A-Za-z_][A-Za-z0-9_]*)( = .*)?\s*$' } | ForEach-Object { $Matches[1] })
if ((($foundExports | Sort-Object) -join ',') -ne (($expectedExports | Sort-Object) -join ',')) {
  Fail ("exports are not the expected five names: {0}" -f (@($foundExports) -join ', '))
}

$dependencies = @()
$inDependencyBlock = $false
foreach ($line in $dependents) {
  if ($line -match 'Image has the following dependencies:') { $inDependencyBlock = $true; continue }
  if ($inDependencyBlock) {
    if ($line -match '^\s+(\S+\.dll)\s*$') { $dependencies += $Matches[1]; continue }
    if ($dependencies.Count) { break }
  }
}
$allowedDependencies = @('kernel32.dll', 'ole32.dll', 'oleaut32.dll', 'mfplat.dll', 'mfuuid.dll',
  'd3d11.dll', 'dxgi.dll', 'advapi32.dll', 'user32.dll', 'gdi32.dll')
$badDependencies = @($dependencies | Where-Object {
    $lower = $_.ToLowerInvariant()
    -not ($allowedDependencies -contains $lower) -and $lower -notlike 'api-ms-win-*'
  })
if (-not $dependencies.Count -or $badDependencies.Count) {
  Fail ("imports are not system DLLs only: [{0}] (want KERNEL32 / ole32 / OLEAUT32 / MFPlat / d3d11 / dxgi / ADVAPI32 / api-ms-win-*; no VCRUNTIME140.dll, no MSVCP140.dll)" -f (@($dependencies) -join ', '))
}
$fileVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($checkDll).FileVersion
if ($fileVersion -ne $FileVersion) { Fail "DLL FileVersion '$fileVersion', want '$FileVersion'" }
Write-Host "  verified: $($machineLine[0].Trim()); exports $($expectedExports.Count); imports $($dependencies -join ', '); FileVersion $fileVersion"

# ---- 5. 产物与 source.txt ---------------------------------------------------------------------------------------------
if (-not $stampedViaRcedit) {
  Copy-Item -LiteralPath $dllPath -Destination $stageDll -Force
}
Copy-Item -LiteralPath $exePath -Destination (Join-Path $archOut 'mjpgtool.exe') -Force
$dirty = @(& git -C $root status --porcelain --untracked-files=no 2>$null).Count
$srcInfo = @(
  "src      $root"
  "head     $head"
  "dirty    $dirty tracked file(s) modified"
  "arch     $Arch"
  "builddir $objDir"
)
[IO.File]::WriteAllLines((Join-Path $archOut 'source.txt'), [string[]]$srcInfo, $utf8)
Write-Host "MFT-BUILD PASS arch=$Arch dll=$dllName tool=mjpgtool.exe warnings=$warnings out=$archOut"
exit 0
