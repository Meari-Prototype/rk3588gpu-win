# build.ps1：编出 nvmeobserve.efi 与 nvmequiesce.efi，并运行主机单测。
# 找 VS BuildTools 的 ARM64 交叉编译器、导入 vcvars、PE 头核对的做法照
# tools\build-kmtprobe.ps1；重复环境变量由 tools\env-dedup.ps1 合并。
# 产物、对象文件与自测日志都写到 $out 指向的临时目录，不纳入版本管理。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：KMD-HIB-PLAT
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\board\efi\nvmequiesce\build.ps1

.DESCRIPTION
  1. 导入 vcvarsamd64_arm64.bat，用 cl 编两个 .efi（/SUBSYSTEM:EFI_APPLICATION、
     /ENTRY:efi_main、/NODEFAULTLIB），/W4 /WX，0 警告才算通过。
  2. 用 dumpbin /headers 核对 machine 为 AA64、subsystem 为 EFI Application (10)，
     并直接读 PE 头字节复核这两个字段。
  3. 导入 vcvars64.bat，用 x64 cl 编译并运行主机单测，末行须为 "N checks, 0 FAIL"。
  日志写在 $out 目录下，名为 build.log 与 test.log。退出码 0 = 全部通过。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\..'))
$srcDir = $PSScriptRoot
$out = Join-Path $root 'tmp\nvmequiesce'
New-Item -ItemType Directory -Force $out | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
$vcdir = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build'
$env:VSLANG = '1033'

$log = [Collections.Generic.List[string]]::new()
$testLines = [Collections.Generic.List[string]]::new()

function Write-Log([string]$Text) {
  $log.Add($Text)
  [Console]::WriteLine($Text)
}

# 导入指定的 vcvars 脚本。环境里有三份大小写不同的 path 变量，先合并。
function Import-Vcvars([string]$Bat) {
  if (-not (Test-Path -LiteralPath $Bat)) { throw "vcvars not found: $Bat" }
  . (Join-Path $root 'tools\env-dedup.ps1')
  Merge-DuplicateEnvironment
  foreach ($line in (& cmd.exe /c "`"$Bat`" >nul 2>&1 && set")) {
    if ($line -match '^([^=]+)=(.*)$') {
      [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
    }
  }
}

# 运行一个工具，收集原文与退出码，统计 warning/error 行。
function Invoke-Tool([string]$Exe, [string[]]$ToolArgs, [string]$Label) {
  $oem = $null
  try { $oem = [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage) } catch { }
  $saved = [Console]::OutputEncoding
  if ($oem) { [Console]::OutputEncoding = $oem }
  try {
    $lines = @(& $Exe @ToolArgs 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
  } finally { [Console]::OutputEncoding = $saved }
  Write-Log ("COMMAND {0}: {1} {2}" -f $Label, $Exe, ($ToolArgs -join ' '))
  foreach ($l in $lines) { Write-Log $l }
  Write-Log ("EXIT {0}: {1}" -f $Label, $code)
  $diags = @($lines | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
  return [pscustomobject]@{ Code = $code; Lines = $lines; Diags = $diags }
}

try {
  # ---- 1. 编 ARM64 的两个 .efi ----
  Import-Vcvars (Join-Path $vcdir 'vcvarsamd64_arm64.bat')
  $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
  $link = Get-Command link.exe -ErrorAction SilentlyContinue
  $dumpbin = Get-Command dumpbin.exe -ErrorAction SilentlyContinue
  if (-not $cl -or -not $link -or -not $dumpbin) {
    throw 'cl/link/dumpbin not on PATH after vcvarsamd64_arm64.bat'
  }

  $src = Join-Path $srcDir 'nvmequiesce.c'
  $targets = @(
    @{ Name = 'nvmeobserve'; Mode = 0 },
    @{ Name = 'nvmequiesce'; Mode = 1 }
  )
  $totalDiags = 0
  foreach ($t in $targets) {
    $obj = Join-Path $out "$($t.Name).obj"
    $efi = Join-Path $out "$($t.Name).efi"
    $clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/Od', '/GS-', '/Zl', '/c',
      "/DRK5T_QUIESCE_MODE=$($t.Mode)", "/Fo$obj", $src)
    $r = Invoke-Tool $cl.Source $clArgs "cl $($t.Name)"
    $totalDiags += $r.Diags.Count
    if ($r.Code -ne 0) { throw "cl failed for $($t.Name)" }

    $linkArgs = @('/NOLOGO', '/NODEFAULTLIB', '/SUBSYSTEM:EFI_APPLICATION',
      '/ENTRY:efi_main', "/OUT:$efi", $obj)
    $r = Invoke-Tool $link.Source $linkArgs "link $($t.Name)"
    $totalDiags += $r.Diags.Count
    if ($r.Code -ne 0) { throw "link failed for $($t.Name)" }
    if (-not (Test-Path -LiteralPath $efi)) { throw "efi missing: $efi" }
  }

  # ---- 2. dumpbin 原文与 PE 头字节复核 ----
  foreach ($t in $targets) {
    $efi = Join-Path $out "$($t.Name).efi"
    $r = Invoke-Tool $dumpbin.Source @('/headers', $efi) "dumpbin $($t.Name)"
    $totalDiags += $r.Diags.Count
    if ($r.Code -ne 0) { throw "dumpbin failed for $($t.Name)" }
    $text = $r.Lines -join "`n"
    if ($text -notmatch 'AA64') {
      throw "dumpbin: AA64 machine not found for $($t.Name)"
    }
    if ($text -notmatch '(?i)EFI\s+Application') {
      throw "dumpbin: EFI Application subsystem not found for $($t.Name)"
    }
    $bytes = [IO.File]::ReadAllBytes($efi)
    $pe = [BitConverter]::ToInt32($bytes, 0x3C)
    $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
    $subsystem = [BitConverter]::ToUInt16($bytes, $pe + 24 + 68)
    Write-Log ("PE {0}: machine=0x{1:X4} subsystem={2} size={3}" -f `
        $t.Name, $machine, $subsystem, $bytes.Length)
    if ($machine -ne 0xAA64 -or $subsystem -ne 10) {
      throw "PE header check failed for $($t.Name): machine $machine, subsystem $subsystem"
    }
  }

  # ---- 3. x64 主机单测 ----
  Import-Vcvars (Join-Path $vcdir 'vcvars64.bat')
  $cl64 = Get-Command cl.exe -ErrorAction SilentlyContinue
  if (-not $cl64) { throw 'cl.exe not on PATH after vcvars64.bat' }
  $testSrc = Join-Path $srcDir 'test.c'
  $testExe = Join-Path $out 'quiesce-test.exe'
  $clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2',
    "/Fe$testExe", "/Fo$out\", $testSrc)
  $r = Invoke-Tool $cl64.Source $clArgs 'cl test'
  $totalDiags += $r.Diags.Count
  if ($r.Code -ne 0) { throw 'cl failed for host unit test' }

  $testOut = @(& $testExe 2>&1 | ForEach-Object { "$_" })
  $testCode = $LASTEXITCODE
  Write-Log 'COMMAND host unit test: quiesce-test.exe'
  foreach ($l in $testOut) { Write-Log $l; $testLines.Add($l) }
  Write-Log ("EXIT host unit test: {0}" -f $testCode)
  $last = if ($testLines.Count -gt 0) { $testLines[$testLines.Count - 1] } else { '' }
  if ($testCode -ne 0 -or $last -notmatch '\d+ checks, 0 FAIL') {
    throw "host unit test failed (last line: '$last')"
  }

  if ($totalDiags -ne 0) {
    throw "build produced $totalDiags warning/error lines"
  }
  Write-Log 'BUILD-NVMEQUIESCE: OK'
} finally {
  [IO.File]::WriteAllText((Join-Path $out 'build.log'),
    (($log -join "`n") + "`n"), $utf8)
  [IO.File]::WriteAllText((Join-Path $out 'test.log'),
    (($testLines -join "`n") + "`n"), $utf8)
}

[Console]::WriteLine("logs: $out\build.log, $out\test.log")
exit 0
