# build-kmtprobe.ps1：电脑上用 MSVC 编用户态接口探针 tools\kmtprobe.c → out\kmtprobe\。
# 接口头：tools\kmtprobe_abi.h = driver\rk3588gpu_wddm.h（共享契约头）+ driver\rk3588gpu_uapi.h（rkgpu_version），
# 都按相对路径包含（tools\ → ..\driver\），不需要额外 /I；两个头一改，产物跟着变（看 SHA256SUMS）。
# 两个目标：ARM64（上板，交叉编）与 x64（本机自测）；经 VS BuildTools 的 vcvars 脚本找 cl.exe。
# 链 gdi32.lib（D3DKMT* 的导出库）+ advapi32.lib（OpenProcessToken：管理级 Escape 前查本进程是否 elevated，
# 管理级 Escape 要求 elevated）+ user32.lib（QueryDisplayConfig：按系统拓扑取目标所接的源）；/W4 /WX，0 警告才算过。不接触开发板、不下载、不运行 msbuild。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-KMT
<#
.SYNOPSIS
  pwsh -NoProfile -File <仓库根>\tools\build-kmtprobe.ps1 [-Arch arm64,x64,all]

.DESCRIPTION
  1. 依次导入 vcvarsamd64_arm64.bat（ARM64 目标）与 vcvars64.bat（x64 目标）的环境。
  2. cl /nologo /W4 /WX /utf-8 /O2 /MT /GS /guard:cf /I tools，链 gdi32.lib + advapi32.lib + kernel32.lib + user32.lib（静态 CRT：
     板上不必装 VC 运行库）。
  3. 核对产物 PE 头 Machine（ARM64 = 0xAA64，x64 = 0x8664），写 SHA256。
  产物：out\kmtprobe\kmtprobe-arm64.exe、out\kmtprobe\kmtprobe-x64.exe、out\kmtprobe\cl-<arch>.log、out\kmtprobe\SHA256SUMS。退出码 0 = 成功。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('arm64', 'x64', 'all')][string]$Arch = 'all',
  [switch]$Force
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $root 'out\kmtprobe'
$obj = Join-Path $out 'obj'
New-Item -ItemType Directory -Force $out, $obj | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
$vcdir = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build'
$env:VSLANG = '1033'

# 目标定义：vcvars 脚本 → 产物名 → PE Machine（编完核对产物的 PE Machine）
$targets = @(
  @{ Arch = 'arm64'; Vcvars = "$vcdir\vcvarsamd64_arm64.bat"; Exe = 'kmtprobe-arm64.exe'; Machine = 0xAA64 },
  @{ Arch = 'x64';   Vcvars = "$vcdir\vcvars64.bat";          Exe = 'kmtprobe-x64.exe';   Machine = 0x8664 }
)
if ($Arch -ne 'all') { $targets = @($targets | Where-Object Arch -eq $Arch) }

# 收集源文件及其直接/间接本地头与脚本的最后修改时刻：产物存在、PE Machine 正确且不旧于任一输入时跳过重编。
function Get-MaxInputTick([string[]]$Seeds) {
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $q = [Collections.Generic.Queue[string]]::new()
  foreach ($s in $Seeds) { if ($s -and (Test-Path -LiteralPath $s -PathType Leaf)) { $full = [IO.Path]::GetFullPath($s); if ($seen.Add($full)) { $q.Enqueue($full) } } }
  $max = [DateTime]::MinValue
  while ($q.Count -gt 0) {
    $cur = $q.Dequeue()
    $t = [IO.File]::GetLastWriteTimeUtc($cur)
    if ($t -gt $max) { $max = $t }
    if ($cur -match '\.(c|h)$') {
      $dir = Split-Path $cur -Parent
      foreach ($m in [regex]::Matches([IO.File]::ReadAllText($cur), '(?m)^\s*#\s*include\s+"([^"]+)"')) {
        $inc = $m.Groups[1].Value.Replace('/', '\')
        foreach ($cand in (Join-Path $dir $inc), (Join-Path "$root\tools" $inc)) {
          if (Test-Path -LiteralPath $cand -PathType Leaf) {
            $cf = [IO.Path]::GetFullPath($cand)
            if ($seen.Add($cf)) { $q.Enqueue($cf) }
            break
          }
        }
      }
    }
  }
  $max
}
$maxIn = Get-MaxInputTick @((Join-Path $root 'tools\kmtprobe.c'), $PSCommandPath)

$sums = @()
foreach ($t in $targets) {
  $src = Join-Path $root 'tools\kmtprobe.c'
  $exe = Join-Path $out $t.Exe
  if (-not $Force -and (Test-Path -LiteralPath $exe -PathType Leaf) -and [IO.File]::GetLastWriteTimeUtc($exe) -ge $maxIn) {
    $bytes = [IO.File]::ReadAllBytes($exe)
    $pe = if ($bytes.Length -gt 0x40) { [BitConverter]::ToInt32($bytes, 0x3C) } else { -1 }
    if ($pe -gt 0 -and ($pe + 6) -le $bytes.Length -and [BitConverter]::ToUInt32($bytes, $pe) -eq 0x00004550 -and [BitConverter]::ToUInt16($bytes, $pe + 4) -eq $t.Machine) {
      $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $exe).Hash.ToLowerInvariant()
      $sums += "$hash  $($t.Exe)"
      [Console]::WriteLine("compile: up to date ($($t.Arch)), $exe")
      [Console]::WriteLine(('PE machine 0x{0:X4}, {1} bytes, sha256 {2}' -f $t.Machine, $bytes.Length, $hash))
      continue
    }
  }
  if (-not (Test-Path -LiteralPath $t.Vcvars)) { throw "vcvars not found: $($t.Vcvars)" }
  . (Join-Path $PSScriptRoot 'env-dedup.ps1')
  Merge-DuplicateEnvironment
  foreach ($line in (& cmd.exe /c "`"$($t.Vcvars)`" >nul 2>&1 && set")) {
    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
  }
  $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
  if (-not $cl) { throw "cl.exe not on PATH after $($t.Vcvars)" }

  $objDir = Join-Path $obj $t.Arch
  New-Item -ItemType Directory -Force $objDir | Out-Null
  $clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/MT', '/GS', '/guard:cf',
    "/I$root\tools", "/Fe$exe", "/Fo$objDir\", $src, '/link', '/guard:cf', 'gdi32.lib', 'advapi32.lib', 'kernel32.lib', 'user32.lib')
  # cl 按 OEM 代码页输出诊断：按它解码，日志不乱码（只匹配 "warning/error Cnnnn"，与语言无关）
  $oem = $null
  try { $oem = [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage) } catch { }
  $saved = [Console]::OutputEncoding
  if ($oem) { [Console]::OutputEncoding = $oem }
  try { $clOut = & $cl.Source @clArgs 2>&1 | ForEach-Object { "$_" }; $clExit = $LASTEXITCODE } finally { [Console]::OutputEncoding = $saved }
  [IO.File]::WriteAllText((Join-Path $out "cl-$($t.Arch).log"), ((@("$($cl.Source) $($clArgs -join ' ')", "exit $clExit") + $clOut) -join "`n") + "`n", $utf8)
  $diag = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
  if ($clExit -ne 0 -or $diag.Count -ne 0 -or -not (Test-Path -LiteralPath $exe)) {
    $clOut | ForEach-Object { [Console]::WriteLine($_) }
    [Console]::WriteLine("BUILD-KMTPROBE: FAIL ($($t.Arch): exit $clExit, $($diag.Count) warning/error lines; log $out\cl-$($t.Arch).log)")
    exit 1
  }

  $bytes = [IO.File]::ReadAllBytes($exe)
  $pe = [BitConverter]::ToInt32($bytes, 0x3C)
  $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
  if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x00004550 -or $machine -ne $t.Machine) {
    [Console]::WriteLine(('BUILD-KMTPROBE: FAIL ({0}: PE machine 0x{1:X4}, want 0x{2:X4})' -f $t.Arch, $machine, $t.Machine))
    exit 1
  }
  $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $exe).Hash.ToLowerInvariant()
  $sums += "$hash  $($t.Exe)"
  [Console]::WriteLine("compile: ok ($($t.Arch), 0 warnings), $exe")
  [Console]::WriteLine(('PE machine 0x{0:X4}, {1} bytes, sha256 {2}' -f $machine, $bytes.Length, $hash))
}

[IO.File]::WriteAllText((Join-Path $out 'SHA256SUMS'), ($sums -join "`n") + "`n", $utf8)
[Console]::WriteLine('BUILD-KMTPROBE: OK')
exit 0
