# build-wasrec.ps1：编译 WASAPI 录音工具。ARM64 用于开发板，x64 仅用于主机 WAV 文件头自检。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param([ValidateSet('arm64', 'x64')][string]$Arch = 'arm64')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$out = Join-Path $root 'out\wasrec'
$obj = Join-Path $out "obj\$Arch"
New-Item -ItemType Directory -Force -Path $out, $obj | Out-Null
$vcdir = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build'
$vcvars = Join-Path $vcdir $(if ($Arch -eq 'arm64') { 'vcvarsamd64_arm64.bat' } else { 'vcvars64.bat' })
if (-not (Test-Path -LiteralPath $vcvars)) { throw "vcvars not found: $vcvars" }
. (Join-Path $PSScriptRoot '..\env-dedup.ps1')
Merge-DuplicateEnvironment
$env:VSLANG = '1033'
foreach ($line in (& cmd.exe /c "`"$vcvars`" >nul 2>&1 && set")) {
    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
$cl = (Get-Command cl.exe -ErrorAction Stop).Source
$exe = Join-Path $out "wasrec-$Arch.exe"
$clArgs = @('/nologo', '/std:c11', '/W4', '/WX', '/utf-8', '/O2', '/MT', '/GS', '/guard:cf',
    "/Fe$exe", "/Fo$obj\", (Join-Path $PSScriptRoot 'wasrec.c'), '/link', '/guard:cf', 'ole32.lib', 'uuid.lib')
$saved = [Console]::OutputEncoding
try {
    [Console]::OutputEncoding = [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage)
    $clOut = @(& $cl @clArgs 2>&1 | ForEach-Object { "$_" })
    $clExit = $LASTEXITCODE
} finally { [Console]::OutputEncoding = $saved }
$log = Join-Path $out "cl-$Arch.log"
[IO.File]::WriteAllText($log, (($clOut + "exit $clExit") -join "`n") + "`n", [Text.UTF8Encoding]::new($false))
$diag = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $diag.Count -ne 0 -or -not (Test-Path -LiteralPath $exe)) {
    $clOut | ForEach-Object { [Console]::WriteLine($_) }
    throw "BUILD-WASREC: FAIL ($Arch, exit $clExit, $($diag.Count) warning/error lines; log $log)"
}
$peBytes = [IO.File]::ReadAllBytes($exe)
$peOffset = [BitConverter]::ToInt32($peBytes, 0x3C)
$machine = [BitConverter]::ToUInt16($peBytes, $peOffset + 4)
$expected = if ($Arch -eq 'arm64') { 0xAA64 } else { 0x8664 }
if ([BitConverter]::ToUInt32($peBytes, $peOffset) -ne 0x00004550 -or $machine -ne $expected) {
    throw ('BUILD-WASREC: FAIL ({0}, PE machine 0x{1:X4}, expected 0x{2:X4})' -f $Arch, $machine, $expected)
}
$hash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText((Join-Path $out "SHA256-$Arch.txt"), "$hash  wasrec-$Arch.exe`n", [Text.UTF8Encoding]::new($false))
[Console]::WriteLine(('BUILD-WASREC: PASS ({0}, 0 warnings, PE machine 0x{1:X4}; {2})' -f $Arch, $machine, $exe))
