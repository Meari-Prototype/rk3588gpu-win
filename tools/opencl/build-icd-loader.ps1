# build-icd-loader.ps1：从 Khronos 的 OpenCL ICD 加载器源码编三个架构的 OpenCL.dll 与导入库。
#   这份加载器只给测试程序链接与电脑自测用，不进驱动包：板上用 Windows 自带的两份（System32 是 ARM64X，
#   SysWOW64 是 x86）。不碰板子、不下载、不安装。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  编三份 Khronos OpenCL ICD 加载器：<OutDir>\arm64、x64、x86 下各一份 OpenCL.dll 与 OpenCL.lib。

.DESCRIPTION
  为什么自己编：驱动包不带加载器。测试程序要一份 OpenCL.lib 才能链接；电脑自测还要一份能放在自己目录里
  的 OpenCL.dll（板上那两份在 System32 与 SysWOW64，电脑上没有）。
  为什么三个架构各编一份、不做成 ARM64X：这份只跑在电脑上。板上原生进程与 x64 模拟进程都用 System32
  的 ARM64X 那份，32 位进程用 SysWOW64 的 x86 那份。
  为什么产物版本比系统那份新：源码标签 v2026.05.29 声明的加载器版本是 3.1.0，板上系统那份是 3.0.6.0，
  多出一个导出。测试程序在板上只能调用两份系统加载器都有的函数，所以脚本把多出来的名字列出来。
  步骤：
    1. 核输入：加载器源码里的源文件、OpenCL.def、OpenCL.rc、头文件目录的 CL 头，一处不缺。
       版本号从加载器 CMakeLists.txt 的编译定义里读，读不到就停（源码改了要跟着改脚本）。
    2. 生成 icd_cmake_config.h：CMake 的 configure_file 在 Windows 上把两个 secure_getenv 宏留空。
    3. 每个架构用 vcvarsall 起一份环境，rc 编版本资源，cl 编 10 个源文件（/MT，不改上游源码），
       link 按加载器自带的 OpenCL.def 出导出表。
    4. 核产物：机器类型；导出名不带修饰、三个架构逐条相同；依赖只有系统 DLL；有版本资源。
       给了 -BoardExportList 时另与本项目开发板上那份系统加载器的导出名单比一次。
    5. -IcdDll 与 -Clprobe 都给了时，在电脑上跑一次加载器：把自己编的 x64 OpenCL.dll 与 x64 的
       clprobe.exe 放进 pctest\，用 OCL_ICD_FILENAMES 指一份 ICD，期望平台列表里有 rusticl、
       末行 fail=0。
  产物：<OutDir>\<架构>\OpenCL.dll、OpenCL.lib、dumpbin 原文；<OutDir>\source.txt；<OutDir>\build-icd-loader.txt。
  OutDir 缺省 out\opencl-loader\<时间>（.gitignore 的 /out/）。

.PARAMETER LoaderSrc
  OpenCL-ICD-Loader 的源码目录，里面有 CMakeLists.txt 与 loader\。
.PARAMETER HeadersSrc
  OpenCL-Headers 的源码目录，里面有 CL\cl.h 与 CL\cl_icd.h。
.PARAMETER Arch
  要编的架构，缺省三个都编。
.PARAMETER OutDir
  产物目录，缺省 out\opencl-loader\<时间>。
.PARAMETER BoardExportList
  开发板上系统加载器的导出名单，一行一个名字。缺省取 test\data\board\20261029-0235-combo\6-opencl-sys32-exports.txt
  （入库的开发板数据），该文件不在时跳过这一项并打印原因。
.PARAMETER IcdDll
  电脑自测用的 ICD（x64 的 rusticl DLL），配合 -Clprobe 使用。
.PARAMETER Clprobe
  电脑自测用的 x64 版 clprobe.exe，配合 -IcdDll 使用。

.EXAMPLE
  pwsh -NoProfile -File tools\opencl\build-icd-loader.ps1 -LoaderSrc ..\tools-dl\opencl-icd-loader\src\OpenCL-ICD-Loader-2026.05.29 -HeadersSrc ..\tools-dl\opencl-icd-loader\src\OpenCL-Headers-2026.05.29

.EXAMPLE
  pwsh -NoProfile -File tools\opencl\build-icd-loader.ps1 -LoaderSrc <加载器源码> -HeadersSrc <头文件源码> -IcdDll mesa\out\20261028-054256-opencl\x64\RusticlOpenCL.dll -Clprobe mesa\tests\out\x64\clprobe.exe
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$LoaderSrc,
  [Parameter(Mandatory)][string]$HeadersSrc,
  [ValidateSet('arm64', 'x64', 'x86')][string[]]$Arch = @('arm64', 'x64', 'x86'),
  [string]$OutDir = '',
  [string]$BoardExportList = '',
  [string]$IcdDll = '',
  [string]$Clprobe = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$utf8 = [Text.UTF8Encoding]::new($false)
$ascii = [Text.Encoding]::ASCII
$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
# dumpbin 按版本号取最新的那份，不写死 MSVC 的小版本
$Dumpbin = Get-ChildItem "$VsRoot\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" -ErrorAction SilentlyContinue |
  Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
$LoaderSrc = [IO.Path]::GetFullPath($LoaderSrc)
$HeadersSrc = [IO.Path]::GetFullPath($HeadersSrc)
if (-not $OutDir) { $OutDir = Join-Path $root ("out\opencl-loader\{0}" -f (Get-Date -Format 'yyyyMMdd-HHmmss')) }
$OutDir = [IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force $OutDir | Out-Null

$console = [Collections.Generic.List[string]]::new()
function Say([string]$s) { $console.Add($s); [Console]::WriteLine($s) }
function Save-Log { [IO.File]::WriteAllLines((Join-Path $OutDir 'build-icd-loader.txt'), [string[]]$console, $utf8) }
function Fail([string]$s) { Say "OPENCL-LOADER: FAILED: $s"; Save-Log; exit 1 }
function Info([string]$s) { Say "  INFO $s" }

foreach ($t in $VcVars, $Dumpbin) { if (-not $t -or -not (Test-Path -LiteralPath $t)) { Fail "tool not found: $t" } }

# ---- 1. 核输入 --------------------------------------------------------------------------------------------------------
# 源文件清单照加载器 CMakeLists.txt 的 Windows 部分（OPENCL_ICD_LOADER_SOURCES）。icd_dispatch_generated.c
# 用源码包里已生成的那份，不调 scripts 重新生成：生成脚本要 python 与 XML，产物与本包内的一致。
$commonSources = @('loader\icd.c', 'loader\icd_dispatch.c', 'loader\icd_dispatch_generated.c', 'loader\icd_trace.c')
$winSources = @('loader\windows\icd_windows.c', 'loader\windows\icd_windows_dxgk.c',
  'loader\windows\icd_windows_library.c', 'loader\windows\icd_windows_envvars.c',
  'loader\windows\icd_windows_hkr.c', 'loader\windows\icd_windows_apppackage.c')
$paths = @{
  cmake    = Join-Path $LoaderSrc 'CMakeLists.txt'
  def      = Join-Path $LoaderSrc 'loader\windows\OpenCL.def'
  rc       = Join-Path $LoaderSrc 'loader\windows\OpenCL.rc'
  version  = Join-Path $LoaderSrc 'loader\icd_version.h'
  loaderHd = Join-Path $LoaderSrc 'loader'
  icd2h    = Join-Path $LoaderSrc 'include\cl_khr_icd2.h'
  clh      = Join-Path $HeadersSrc 'CL\cl.h'
  icdh     = Join-Path $HeadersSrc 'CL\cl_icd.h'
}
foreach ($s in $commonSources + $winSources) { $paths[[IO.Path]::GetFileNameWithoutExtension($s) -replace '[^\w]', '_'] = Join-Path $LoaderSrc $s }
foreach ($k in ($paths.Keys | Sort-Object)) {
  $want = if ($k -eq 'loaderHd') { 'Container' } else { 'Leaf' }
  if (-not (Test-Path -LiteralPath $paths[$k] -PathType $want)) {
    Fail "missing input path: $($paths[$k]) (kind $k, want $want); give -LoaderSrc with CMakeLists.txt and loader\, -HeadersSrc with CL\cl.h"
  }
}
Say "loader source  $LoaderSrc"
Say "headers source $HeadersSrc"

# 版本与 OpenCL 目标版本从加载器自己的编译定义里读：源码升级后脚本不用改，但读不到要停。
$cmakeText = [IO.File]::ReadAllText($paths.cmake)
function Get-CmakeDef([string]$name) {
  if ($cmakeText -match "(?m)^\s*$name=(\d+)\s*$") { return $Matches[1] }
  return $null
}
$verMajor = Get-CmakeDef 'OPENCL_ICD_LOADER_VERSION_MAJOR'
$verMinor = Get-CmakeDef 'OPENCL_ICD_LOADER_VERSION_MINOR'
$verRev = Get-CmakeDef 'OPENCL_ICD_LOADER_VERSION_REV'
$clTarget = Get-CmakeDef 'CL_TARGET_OPENCL_VERSION'
foreach ($pair in @(@('OPENCL_ICD_LOADER_VERSION_MAJOR', $verMajor), @('OPENCL_ICD_LOADER_VERSION_MINOR', $verMinor),
    @('OPENCL_ICD_LOADER_VERSION_REV', $verRev), @('CL_TARGET_OPENCL_VERSION', $clTarget))) {
  if (-not $pair[1]) { Fail "cannot read $($pair[0]) from $($paths.cmake); the loader CMakeLists.txt changed, update this script" }
}
$fileVersion = "$verMajor.$verMinor.$verRev.0"
Say "OPENCL-LOADER version $fileVersion (CL_TARGET_OPENCL_VERSION=$clTarget from CMakeLists.txt)"

# ---- 2. 生成 icd_cmake_config.h ---------------------------------------------------------------------------------------
# CMake 的 configure_file 在 Windows 上查不到 secure_getenv，两个宏都留空；这里生成同样的结果。
$configHeader = Join-Path $OutDir 'icd_cmake_config.h'
[IO.File]::WriteAllText($configHeader,
  "/* 由 tools/opencl/build-icd-loader.ps1 生成：Windows 上没有 secure_getenv 与 __secure_getenv，两个宏都留空。 */`n" +
  "/* #undef HAVE_SECURE_GETENV */`n/* #undef HAVE___SECURE_GETENV */`n", $utf8)

# ---- 3. 编三个架构 ----------------------------------------------------------------------------------------------------
$vcEnv = @{ arm64 = 'x64_arm64'; x64 = 'x64'; x86 = 'x64_x86' }
$machine = @{ arm64 = 'AA64'; x64 = '8664'; x86 = '14C' }
$linkMachine = @{ arm64 = 'arm64'; x64 = 'x64'; x86 = 'x86' }
# 上游照 CMake 的缺省在 /W3 下维护，这里用 /W4：出了警告照样打印，供判断是谁的问题，但不升级成错，
# 免得上游源码与分析器的口味不同就编不出。关掉两类"非标准扩展"说明性警告：SDK 头里的无名称联合与
# 结构（C4201）、GetProcAddress 结果在函数指针与数据指针之间转（C4152），都不是缺陷。
$cflags = '/nologo /utf-8 /c /W4 /wd4201 /wd4152 /MT /D_CRT_SECURE_NO_WARNINGS' +
  " /DCL_TARGET_OPENCL_VERSION=$clTarget /DCL_NO_NON_ICD_DISPATCH_EXTENSION_PROTOTYPES" +
  " /DOPENCL_ICD_LOADER_VERSION_MAJOR=$verMajor /DOPENCL_ICD_LOADER_VERSION_MINOR=$verMinor" +
  " /DOPENCL_ICD_LOADER_VERSION_REV=$verRev" +
  ' /DCL_ENABLE_LAYERS /DCL_ENABLE_LOADER_MANAGED_DISPATCH /DCL_SHARED_BUILD'
$rcflags = "/nologo /d OPENCL_ICD_LOADER_VERSION_MAJOR=$verMajor /d OPENCL_ICD_LOADER_VERSION_MINOR=$verMinor /d OPENCL_ICD_LOADER_VERSION_REV=$verRev"

$built = [ordered]@{}
foreach ($a in $Arch) {
  $archDir = Join-Path $OutDir $a
  New-Item -ItemType Directory -Force $archDir | Out-Null
  $srcList = @($commonSources + $winSources | ForEach-Object { '"' + (Join-Path $LoaderSrc $_) + '"' })
  # 目标文件按源文件的顺序点名，不用 *.obj：通配的顺序由文件系统给，会改变链接顺序与产物哈希。
  $objList = (@($commonSources + $winSources | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension($_) + '.obj' }) -join ' ')
  $body = @('@echo off', 'set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"',
    "call `"$VcVars`" $($vcEnv[$a]) >nul || exit /b 1",
    "cd /d `"$archDir`" || exit /b 1",
    "rc $rcflags /i `"$($paths.loaderHd)`" /fo OpenCL.res `"$($paths.rc)`" || exit /b 1",
    "cl $cflags /I `"$HeadersSrc`" /I `"$(Join-Path $LoaderSrc 'include')`" /I `"$($paths.loaderHd)`" /I `"$OutDir`" $($srcList -join ' ') || exit /b 1",
    # 上游 CMakeLists 只写 cfgmgr32 与 runtimeobject；用 cl 直接链接时注册表（advapi32）与
    # StringFromGUID2（ole32）没人带进来，要显式加。
    "link /nologo /dll /machine:$($linkMachine[$a]) /def:`"$($paths.def)`" /out:OpenCL.dll /implib:OpenCL.lib $objList OpenCL.res cfgmgr32.lib runtimeobject.lib advapi32.lib ole32.lib || exit /b 1",
    'del /q *.obj 2>nul')
  $bat = Join-Path $OutDir "build-$a.cmd"
  [IO.File]::WriteAllLines($bat, [string[]]$body, $ascii)
  Say "=== build $a (vcvarsall $($vcEnv[$a])): $bat"
  $out = @(& cmd.exe /d /c "`"$bat`"" 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  [IO.File]::WriteAllLines((Join-Path $archDir 'build.txt'), [string[]]$out, $utf8)
  foreach ($l in $out) { if ($l.Trim()) { Say "  $l" } }
  if ($code -ne 0) { Fail "$a build failed (exit $code), see $(Join-Path $archDir 'build.txt')" }
  $warn = @($out | Where-Object { $_ -match '\bwarning [A-Z]+\d+' })
  if ($warn.Count) { Say "  WARN ${a}: $($warn.Count) warning(s) from the loader sources (listed above)" }
  $dll = Join-Path $archDir 'OpenCL.dll'
  $lib = Join-Path $archDir 'OpenCL.lib'
  foreach ($p in $dll, $lib) { if (-not (Test-Path -LiteralPath $p)) { Fail "$a produced no $([IO.Path]::GetFileName($p)): $p" } }
  $built[$a] = @{ dll = $dll; lib = $lib; warnings = $warn.Count }
}

# ---- 4. 核产物 --------------------------------------------------------------------------------------------------------
# 依赖白名单：加载器只用 kernel32、cfgmgr32、ole32（DXGI 工厂）、gdi32（D3DKMT）、以及 SDK 的 api-ms-win-*。
# runtimeobject.lib 在 Windows 10 起落在 api-ms-win-core-winrt-* 与 combase 里，一并允许。
$systemDlls = @('kernel32.dll', 'advapi32.dll', 'user32.dll', 'ole32.dll', 'oleaut32.dll', 'cfgmgr32.dll',
  'rpcrt4.dll', 'combase.dll', 'dxgi.dll', 'gdi32.dll', 'msvcrt.dll', 'ucrtbase.dll')
function Invoke-Dumpbin([string]$kind, [string]$file, [string]$outFile) {
  $o = @(& $Dumpbin /nologo "/$kind" $file 2>&1 | ForEach-Object { "$_" })
  [IO.File]::WriteAllLines($outFile, [string[]]$o, $utf8)
  return , @($o)
}

Say '=== verify: machine type / export names (undecorated, same in all three) / imports / version resource'
$exportsByArch = @{}
foreach ($a in $Arch) {
  $archDir = Join-Path $OutDir $a
  $dll = $built[$a].dll
  $h = Invoke-Dumpbin 'headers' $dll (Join-Path $archDir 'dumpbin-headers.txt')
  $e = Invoke-Dumpbin 'exports' $dll (Join-Path $archDir 'dumpbin-exports.txt')
  $d = Invoke-Dumpbin 'dependents' $dll (Join-Path $archDir 'dumpbin-dependents.txt')
  $m = @($h | Where-Object { $_ -match '^\s*([0-9A-Fa-f]{3,4}) machine \(' } | Select-Object -First 1)
  $got = if ($m.Count -and $m[0] -match '^\s*([0-9A-Fa-f]{3,4}) machine \(') { $Matches[1] } else { 'unknown' }
  if ($got -ne $machine[$a]) { Fail "$a machine type is $got, want $($machine[$a]): $dll" }
  $names = @($e | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(\S+)\s*$') { $Matches[1] } })
  if (-not $names.Count) { Fail "$a has no named exports: $dll" }
  $bad = @($names | Where-Object { $_ -match '^[?_@]' -or $_ -match '@\d+$' })
  if ($bad.Count) { Fail "$a exports decorated names (the .def did not match the stdcall symbols): $($bad[0])" }
  $exportsByArch[$a] = $names
  $imports = @($d | ForEach-Object { if ($_ -match '^\s+(\S+\.dll)\s*$') { $Matches[1] } })
  $odd = @($imports | Where-Object { $l = $_.ToLower(); $systemDlls -notcontains $l -and $l -notlike 'api-ms-win-*' })
  if ($odd.Count) { Fail "$a imports non-system DLL(s): $($odd -join ', '): $dll" }
  $fv = [Diagnostics.FileVersionInfo]::GetVersionInfo($dll)
  if ($fv.FileVersion -ne $fileVersion) { Fail "$a FileVersion '$($fv.FileVersion)', want ${fileVersion}: $dll" }
  if ($fv.ProductName -ne 'Khronos OpenCL ICD Loader') { Fail "$a ProductName '$($fv.ProductName)', want 'Khronos OpenCL ICD Loader': $dll" }
  $size = (Get-Item -LiteralPath $dll).Length
  Say ("  {0}: machine {1} FileVersion {2} {3} bytes {4} exports imports {5}" -f
    $a, $got, $fv.FileVersion, $size, $names.Count, ($imports -join ','))
  if ($built[$a].warnings) { Info "$a compiled with $($built[$a].warnings) warning(s), see $(Join-Path $archDir 'build.txt')" }
}
$ref = $Arch[0]
foreach ($a in $Arch) {
  if ($a -eq $ref) { continue }
  if (($exportsByArch[$a] -join ',') -ne ($exportsByArch[$ref] -join ',')) {
    $diff = @(Compare-Object $exportsByArch[$ref] $exportsByArch[$a])
    Fail "export list of $a differs from ${ref}: $(($diff | ForEach-Object { "$($_.InputObject) $($_.SideIndicator)" }) -join '; ')"
  }
}
Say "  export lists of all built architectures are identical ($($exportsByArch[$ref].Count) names)"

# 与开发板上那份系统加载器的导出名单比：多出来的函数测试程序在板上不能调（板上加载器没有它们）。
if (-not $BoardExportList) {
  $BoardExportList = Join-Path $root 'test\data\board\20261029-0235-combo\6-opencl-sys32-exports.txt'
}
if (Test-Path -LiteralPath $BoardExportList -PathType Leaf) {
  $board = @(Get-Content -LiteralPath $BoardExportList | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '^;' })
  Say "OPENCL-LOADER board export list $BoardExportList ($($board.Count) names)"
  foreach ($a in $Arch) {
    $extra = @($exportsByArch[$a] | Where-Object { $board -notcontains $_ })
    $miss = @($board | Where-Object { $exportsByArch[$a] -notcontains $_ })
    $lines = @("# $a has $($exportsByArch[$a].Count) exports, the board system loader has $($board.Count)",
      '', 'not in the board loader (do not call these from test programs that run on the board):') +
      @($extra | ForEach-Object { "  + $_" }) +
      @('', 'in the board loader but not here:') + @($miss | ForEach-Object { "  - $_" })
    [IO.File]::WriteAllLines((Join-Path $OutDir "$a\exports-vs-board.txt"), [string[]]$lines, $utf8)
    Say ("  {0}: {1} export(s) not in the board loader, {2} of the board's not here{3}" -f
      $a, $extra.Count, $miss.Count, $(if ($extra.Count) { ': ' + ($extra -join ' ') } else { '' }))
  }
} else {
  Info "no board export list at $BoardExportList; skipped the comparison with the board system loader (pass -BoardExportList <file>)"
}

# ---- 5. 电脑自测：自己的加载器 + x64 clprobe --------------------------------------------------------------------------
if ($IcdDll -and $Clprobe) {
  $pctest = Join-Path $OutDir 'pctest'
  New-Item -ItemType Directory -Force $pctest | Out-Null
  $icd = [IO.Path]::GetFullPath($IcdDll)
  $probe = [IO.Path]::GetFullPath($Clprobe)
  foreach ($p in $icd, $probe) { if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { Fail "missing self-test input: $p" } }
  if ($Arch -notcontains 'x64') { Fail 'the self-test needs the x64 build; run without -Arch or include x64' }
  Copy-Item -LiteralPath (Join-Path $OutDir 'x64\OpenCL.dll') (Join-Path $pctest 'OpenCL.dll') -Force
  Copy-Item -LiteralPath $probe (Join-Path $pctest ([IO.Path]::GetFileName($probe))) -Force
  Say '=== PC self-test: the freshly built x64 OpenCL.dll next to clprobe.exe, OCL_ICD_FILENAMES points at one ICD'
  $saved = @{ f = $env:OCL_ICD_FILENAMES; r = $env:RUSTICL_ENABLE }
  # 电脑上还装着别的厂的 ICD（加载器会把它们也列出来），个别时候其中一个在列设备时带走进程、没有 RESULT 行。
  # 只在"没有 RESULT 行"时重试一次；fail=0 这种真失败不重试。
  for ($attempt = 1; $attempt -le 2; $attempt++) {
    try {
      $env:OCL_ICD_FILENAMES = $icd
      $env:RUSTICL_ENABLE = 'llvmpipe'
      $o = @(& (Join-Path $pctest ([IO.Path]::GetFileName($probe))) -loader 2>&1 | ForEach-Object { "$_" })
      $code = $LASTEXITCODE
    } finally {
      $env:OCL_ICD_FILENAMES = $saved.f
      $env:RUSTICL_ENABLE = $saved.r
    }
    [IO.File]::WriteAllLines((Join-Path $pctest 'clprobe-loader.txt'), [string[]]$o, $utf8)
    $res = @($o | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
    if ($res.Count) { break }
    if ($attempt -eq 1) { Info "clprobe printed no RESULT line (exit ${code}), retrying once: a third-party ICD on this PC can end the process mid-enumeration" }
  }
  $o | Where-Object { $_ -match '^TEST |^RESULT|^ *FAIL' } | ForEach-Object { Say "  $_" }
  if (-not $res.Count) { Fail "clprobe printed no RESULT line twice, exit ${code}, see $(Join-Path $pctest 'clprobe-loader.txt')" }
  if ($res[0] -notmatch 'fail=0') { Fail "clprobe via the built loader: '$($res[0])', want fail=0; see $(Join-Path $pctest 'clprobe-loader.txt')" }
  if (-not (@($o | Where-Object { $_ -match 'rusticl' }).Count)) {
    Fail "clprobe via the built loader did not list a rusticl platform (OCL_ICD_FILENAMES=$icd); see $(Join-Path $pctest 'clprobe-loader.txt')"
  }
  Say "  OK clprobe -loader via $(Join-Path $pctest 'OpenCL.dll'): $($res[0])"
}

# ---- 6. source.txt 与汇总 ---------------------------------------------------------------------------------------------
# 源码包哈希：名字含 Loader 或 Headers 的 tar.gz 就是它，在源码目录的上一级或再上一级找。
$srcLines = [Collections.Generic.List[string]]::new()
$srcLines.Add("loader $([IO.Path]::GetFileName($LoaderSrc))")
$srcLines.Add("headers $([IO.Path]::GetFileName($HeadersSrc))")
foreach ($dir in $LoaderSrc, $HeadersSrc) {
  $name = [IO.Path]::GetFileName($dir)
  $tag = if ($name -match '-(\d{4}\.\d{2}\.\d{2})$') { "v$($Matches[1])" } else { 'unknown' }
  $srcLines.Add("src $dir tag $tag")
  # 源码包通常与解出的目录同一级，也可能在再上一级（下载目录）；两处都找。
  $wantKind = if ($name -like '*Loader*') { 'ICD-Loader' } else { 'Headers' }
  $dirs = @((Split-Path $dir -Parent), (Split-Path (Split-Path $dir -Parent) -Parent)) |
    Select-Object -Unique | Where-Object { Test-Path -LiteralPath $_ }
  $all = @($dirs | ForEach-Object { Get-ChildItem -LiteralPath $_ -Filter '*.tar.gz' -File -ErrorAction SilentlyContinue } |
    Where-Object { $_.BaseName -like "*$wantKind*" })
  $tar = @($all | Where-Object { $tag -ne 'unknown' -and $_.BaseName -like "*$tag*" })
  if (-not $tar.Count) { $tar = $all }
  if ($tar.Count) {
    $t = $tar | Sort-Object Length -Descending | Select-Object -First 1
    $sha = (Get-FileHash -LiteralPath $t.FullName -Algorithm SHA256).Hash.ToLower()
    $srcLines.Add("tarball $($t.Name) $($t.Length) bytes sha256 $sha")
  } else {
    $srcLines.Add("tarball unknown (no *.tar.gz for $wantKind in $($dirs -join '; '))")
  }
}
$srcLines.Add("built $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss')) by tools/opencl/build-icd-loader.ps1")
$srcLines.Add("loader FileVersion $fileVersion, from CMakeLists.txt OPENCL_ICD_LOADER_VERSION_* and CL_TARGET_OPENCL_VERSION=$clTarget")
[IO.File]::WriteAllLines((Join-Path $OutDir 'source.txt'), [string[]]$srcLines, $utf8)

Say 'OPENCL-LOADER builds:'
foreach ($a in $Arch) {
  Say ("  {0} OpenCL.dll {1} bytes sha256 {2}" -f $a, (Get-Item -LiteralPath $built[$a].dll).Length,
    (Get-FileHash -LiteralPath $built[$a].dll -Algorithm SHA256).Hash.ToLower())
  Say ("  {0} OpenCL.lib {1} bytes (link test programs against this, not the board's loader)" -f
    $a, (Get-Item -LiteralPath $built[$a].lib).Length)
}
Say "OPENCL-LOADER: OK $OutDir"
Save-Log
exit 0
