# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  编 32 位 x86 版 d3d11probe（板上 WoW64 下跑，验证 32 位进程经 UserModeDriverNameWow 装 x86 版 UMD）。
  输出 mesa\tests\out\x86\d3d11probe.exe（+ .pdb、build-info.txt）。

.DESCRIPTION
  照 mesa\tests\build-tests.ps1 的 d3d11probe 一项（那个脚本只有 x64 / arm64 两档）：
    * 环境 vcvarsall x64_x86（x64 主机工具，LIB = MSVC / SDK 的 x86 库）；VS 自带 clang-cl --target=i686-pc-windows-msvc，
      lld-link /MACHINE:X86。
    * 编译参数同 build-tests.ps1：/W4 /WX /O2 /Zi /MT /utf-8 -D_CRT_SECURE_NO_WARNINGS；WDK 10.0.26100.6584 的 Include\um 与
      Include\shared（d3d10umddi.h 等；d3dkmthk.h 来自 SDK，其 D3DKMT 函数在 gdi32 导出）。
    * 链接同 build-tests.ps1 的"混合 CRT"：/MT + /NODEFAULTLIB:libucrt.lib ucrt.lib，/OPT:REF /OPT:NOICF；链 dxgi、d3d11、
      user32、gdi32、winmm、dbghelp 导入库（winmm 给 -presentcaps 的 timeBeginPeriod，dbghelp 给崩溃小转储；
      advapi32 由源码 #pragma comment 带上）。另加 /LARGEADDRESSAWARE（WoW64 下 4 GiB 用户地址空间，与常见 32 位应用如 Chrome 相同）。
    * exe 名保持 d3d11probe.exe：UMD 的内置放行只认这个名字（UmdPolicy.h 的 d3d11probe.exe），改名会被拒。
  编完用 dumpbin 核：machine = 14C (x86)；/dependents 只能是系统 DLL（与 build-tests.ps1 同一白名单 + api-ms-win-*）。
  任何一项不对退出码 1。tools\build.ps1 把产物打进驱动包的 probe-x86\。

.EXAMPLE
  pwsh -NoProfile -File mesa\tests\d3d11probe\build-x86.ps1
#>
# 文档：TST-BRD-PROBE
# 文档：TST-BRD-PROBE
param()

$ErrorActionPreference = 'Stop'
$ProbeDir  = $PSScriptRoot
$TestsRoot = Split-Path $ProbeDir -Parent
$MesaRoot  = Split-Path $TestsRoot -Parent
$OutDir    = Join-Path $TestsRoot 'out\x86'
$ObjDir    = Join-Path $OutDir 'obj'
$VsRoot    = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars    = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$Llvm      = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
$ClangCl   = Join-Path $Llvm 'clang-cl.exe'
$LldLink   = Join-Path $Llvm 'lld-link.exe'
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages（写法同 build-tests.ps1）。
$NugetRoot = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path (Split-Path (Split-Path $MesaRoot -Parent) -Parent) 'if_re\packages')) }
$WdkInc    = Join-Path $NugetRoot 'Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0'
# 与 build-tests.ps1 相同的系统 DLL 白名单（小写）+ api-ms-win-*；d3d11probe 另放行 dxgi.dll / d3d11.dll / winmm.dll / dbghelp.dll
$SystemDlls = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'cfgmgr32.dll', 'ucrtbase.dll', 'ntdll.dll',
  'ws2_32.dll', 'ole32.dll', 'shell32.dll', 'bcrypt.dll', 'setupapi.dll', 'version.dll', 'dxgi.dll', 'd3d12.dll', 'd3d11.dll',
  'winmm.dll', 'dbghelp.dll')
$WantMachine = '14C machine (x86)'

function Fail([string] $Msg) {
  Write-Host "build-x86.ps1: $Msg" -ForegroundColor Red
  exit 1
}
function Sha([string] $Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower() }

$src = Join-Path $ProbeDir 'd3d11probe.c'
foreach ($f in @($VcVars, $ClangCl, $LldLink, $src, (Join-Path $WdkInc 'um\d3d10umddi.h'), (Join-Path $WdkInc 'shared\d3dkmddi.h'))) {
  if (-not (Test-Path -LiteralPath $f)) { Fail "缺 $f" }
}

# ---- VS 环境（x86 目标：LIB 指向 MSVC / SDK 的 x86 库；缺了就停，不下载） ----------------------------------------------
. (Join-Path $PSScriptRoot '..\..\..\tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$envLines = & cmd.exe /d /c "`"$VcVars`" x64_x86 >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail 'vcvarsall x64_x86 失败（缺 VS 的 x86 工具集？）' }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}
foreach ($lib in 'libcmt.lib', 'libvcruntime.lib', 'ucrt.lib', 'kernel32.lib', 'dxgi.lib', 'd3d11.lib', 'winmm.lib') {
  if (-not @($env:LIB -split ';' | Where-Object { $_ -and (Test-Path -LiteralPath (Join-Path $_ $lib)) }).Count) { Fail "LIB 里找不到 x86 的 $lib（vcvarsall x64_x86 的 LIB = $env:LIB）" }
}
New-Item -ItemType Directory -Force $ObjDir | Out-Null

$CFlags = @('--target=i686-pc-windows-msvc', '/nologo', '/c', '/W4', '/WX', '/O2', '/Zi', '/MT', '/utf-8',
  '-D_CRT_SECURE_NO_WARNINGS', '/I', (Join-Path $WdkInc 'um'), '/I', (Join-Path $WdkInc 'shared'), '/I', $ProbeDir,
  '/I', (Join-Path (Split-Path -Parent $ProbeDir) 'common'))   # probe_umd_id.h 等各探针共用的头
# /PDBALTPATH:%_PDB%：调试目录只记 PDB 文件名，不嵌本机绝对路径（同 build-tests.ps1；本探针随驱动包发布）。
$LFlags = @('/nologo', '/DEBUG', '/PDBALTPATH:%_PDB%', '/SUBSYSTEM:CONSOLE', '/MACHINE:X86', '/LARGEADDRESSAWARE', '/OPT:REF', '/OPT:NOICF',
  '/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', 'kernel32.lib')
$Libs = @('dxgi.lib', 'd3d11.lib', 'user32.lib', 'gdi32.lib', 'winmm.lib', 'dbghelp.lib')

$obj = Join-Path $ObjDir 'd3d11probe.obj'
$exe = Join-Path $OutDir 'd3d11probe.exe'
$pdb = Join-Path $OutDir 'd3d11probe.pdb'
Write-Host '== d3d11probe (x86)'
& $ClangCl @CFlags "/Fo$obj" $src
if ($LASTEXITCODE -ne 0) { Fail "编译 $src 失败" }
& $LldLink @LFlags "/OUT:$exe" "/PDB:$pdb" $obj @Libs
if ($LASTEXITCODE -ne 0) { Fail "链接 $exe 失败" }

$hdr = & dumpbin /nologo /headers $exe
if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /headers 失败' }
$mline = ($hdr | Where-Object { $_ -match 'machine \(' } | Select-Object -First 1).Trim()
if ($mline -ne $WantMachine) { Fail "$exe 的 machine 是 '$mline'，应为 '$WantMachine'" }
$laa = [bool]($hdr | Where-Object { $_ -match 'Application can handle large \(>2GB\) addresses' })
if (-not $laa) { Fail "$exe 没有 LARGEADDRESSAWARE 标志" }
$dep = & dumpbin /nologo /dependents $exe
if ($LASTEXITCODE -ne 0) { Fail 'dumpbin /dependents 失败' }
$deps = @($dep | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '\.dll$' })
$bad = @($deps | Where-Object { $_.ToLower() -notmatch '^api-ms-win-[a-z0-9-]+\.dll$' -and $SystemDlls -notcontains $_.ToLower() })
if ($bad) { Fail "$exe 依赖了非系统 DLL：$($bad -join ', ')" }
if (@($deps | Where-Object { $_ -match '^vcruntime|^msvcp' })) { Fail "$exe 不该依赖 VC 运行库" }
$ver = ([regex]::Match((Get-Content -LiteralPath $src -Raw), '#define PROBE_VERSION "([^"]+)"')).Groups[1].Value
Write-Host "   $mline；LARGEADDRESSAWARE；依赖 $($deps.Count) 个：$($deps -join ' ')"

$info = @(
  "mesa\tests\d3d11probe\build-x86.ps1  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
  "clang-cl        $((& $ClangCl --version | Select-Object -First 1).Trim())  --target=i686-pc-windows-msvc"
  "lld-link        $((& $LldLink --version | Select-Object -First 1).Trim())"
  "msvc            $env:VCToolsVersion（vcvarsall x64_x86），SDK $($env:WindowsSDKVersion.TrimEnd('\'))"
  "cflags          $($CFlags -join ' ')"
  "ldflags         $($LFlags -join ' ') $($Libs -join ' ')"
  ''
  "[d3d11probe.exe]  $((Get-Item -LiteralPath $exe).Length) 字节  sha256 $(Sha $exe)"
  "  version       $ver"
  "  source        $src  sha256 $(Sha $src)"
  "  machine       $mline（LARGEADDRESSAWARE）"
  "  dependents    $($deps -join ' ')"
)
[IO.File]::WriteAllLines((Join-Path $OutDir 'build-info.txt'), [string[]]$info, [Text.UTF8Encoding]::new($false))
Write-Host "产物：$exe（probe $ver，sha256 $(Sha $exe)）+ d3d11probe.pdb + build-info.txt"
exit 0
