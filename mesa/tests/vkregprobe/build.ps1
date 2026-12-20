# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  用 MSVC 构建 x64 与 ARM64 的 vkregprobe，产物放进 mesa\tests\out 的既有架构目录。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('x64', 'arm64', 'all')][string]$Arch = 'all'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$tests = Split-Path $PSScriptRoot -Parent
$vcvarsall = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat'
$utf8 = [Text.UTF8Encoding]::new($false)
$env:VSLANG = '1033'
$targets = @(
  @{ Arch = 'x64'; Vcvars = 'x64'; Exe = 'vkregprobe.exe'; Machine = 0x8664 },
  @{ Arch = 'arm64'; Vcvars = 'x64_arm64'; Exe = 'vkregprobe.exe'; Machine = 0xAA64 }
)
if ($Arch -ne 'all') { $targets = @($targets | Where-Object Arch -eq $Arch) }

foreach ($target in $targets) {
  if (-not (Test-Path -LiteralPath $vcvarsall)) { throw "vcvarsall not found: $vcvarsall" }
  foreach ($line in (& cmd.exe /c "`"$vcvarsall`" $($target.Vcvars) >nul 2>&1 && set")) {
    if ($line -match '^([^=]+)=(.*)$') {
      [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
    }
  }
  $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
  if (-not $cl) { throw "cl.exe not on PATH after vcvars $($target.Vcvars)" }

  $out = Join-Path $tests "out\$($target.Arch)"
  $obj = Join-Path $out 'obj\vkregprobe'
  New-Item -ItemType Directory -Force $out, $obj | Out-Null
  $source = Join-Path $PSScriptRoot 'vkregprobe.c'
  $exe = Join-Path $out $target.Exe
  $arguments = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/MT', '/GS', '/guard:cf',
    "/Fe$exe", "/Fo$obj\", $source, '/link', '/guard:cf', 'kernel32.lib')
  $oem = [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage)
  $saved = [Console]::OutputEncoding
  [Console]::OutputEncoding = $oem
  try {
    $compilerOutput = & $cl.Source @arguments 2>&1 | ForEach-Object { "$_" }
    $compilerExit = $LASTEXITCODE
  } finally {
    [Console]::OutputEncoding = $saved
  }
  $log = Join-Path $out 'build-vkregprobe.log'
  [IO.File]::WriteAllText($log, ((@("$($cl.Source) $($arguments -join ' ')", "exit $compilerExit") + $compilerOutput) -join "`n") + "`n", $utf8)
  $diagnostics = @($compilerOutput | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
  if ($compilerExit -ne 0 -or $diagnostics.Count -ne 0 -or -not (Test-Path -LiteralPath $exe)) {
    $compilerOutput | ForEach-Object { [Console]::WriteLine($_) }
    throw "build failed for $($target.Arch): exit $compilerExit, diagnostics $($diagnostics.Count), log $log"
  }

  $bytes = [IO.File]::ReadAllBytes($exe)
  $pe = [BitConverter]::ToInt32($bytes, 0x3C)
  $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
  if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x00004550 -or $machine -ne $target.Machine) {
    throw ('PE machine mismatch for {0}: 0x{1:X4}, want 0x{2:X4}' -f $target.Arch, $machine, $target.Machine)
  }
  $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $exe).Hash.ToLowerInvariant()
  [IO.File]::WriteAllText((Join-Path $out 'vkregprobe.sha256'), "$hash  $($target.Exe)`n", $utf8)
  [Console]::WriteLine("compile: ok ($($target.Arch), 0 warnings), $exe")
  [Console]::WriteLine(('PE machine 0x{0:X4}, {1} bytes, sha256 {2}' -f $machine, $bytes.Length, $hash))
}
[Console]::WriteLine('BUILD-VKREGPROBE: OK')
exit 0
