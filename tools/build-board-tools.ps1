# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  把板上工具脚本的内嵌 C# 预编译成带版本号的 .NET 程序集。
.DESCRIPTION
  通过 PowerShell 语法树直接从各板上工具脚本取出内嵌 C# 源码（唯一来源，不复制两份 C#），
  按源码内容计算 4 段 AssemblyVersion（1.0.<u16>.<u16>）并与脚本内 $NativeDllVer 核对，
  再用 Add-Type -OutputAssembly 编出平台无关的 AnyCPU IL 程序集（<工具名>.native.dll），
  供 x64 主机与 ARM64 开发板 pwsh 7 共同加载。

  用法：
    pwsh -NoProfile -File tools\build-board-tools.ps1
    pwsh -NoProfile -File tools\build-board-tools.ps1 -OutDir out\board-tools -Tools gpudiag,display-mode
    pwsh -NoProfile -File tools\build-board-tools.ps1 -CheckOnly
    pwsh -NoProfile -File tools\build-board-tools.ps1 -PrintVersions
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$OutDir = '',
  [string[]]$Tools = @(),
  [switch]$Force,
  [switch]$CheckOnly,
  [switch]$PrintVersions
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$repoRoot = Split-Path $PSScriptRoot -Parent
if (-not $OutDir) { $OutDir = Join-Path $repoRoot 'out\board-tools' }

$ToolSpecs = @(
  [pscustomobject]@{
    Name    = 'gpudiag'
    RelPath = 'tools\gpudiag.ps1'
    DllName = 'gpudiag.native.dll'
    Kind    = 'TypeDefinition'
    Markers = @('namespace Rk3588GpuW')
  }
  [pscustomobject]@{
    Name    = 'display-mode'
    RelPath = 'tools\board\display-mode.ps1'
    DllName = 'display-mode.native.dll'
    Kind    = 'TypeDefinition'
    Markers = @('class DispMode')
  }
  [pscustomobject]@{
    Name    = 'display-topo'
    RelPath = 'tools\board\display-topo.ps1'
    DllName = 'display-topo.native.dll'
    Kind    = 'TypeDefinition'
    Markers = @('class RkTopoNative')
  }
  [pscustomobject]@{
    Name    = 'advcolor'
    RelPath = 'tools\board\advcolor.ps1'
    DllName = 'advcolor.native.dll'
    Kind    = 'TypeDefinition'
    Markers = @('class RkAdvColorNative')
  }
  [pscustomobject]@{
    Name      = 'hrxdiag'
    RelPath   = 'tools\hrxdiag.ps1'
    DllName   = 'hrxdiag.native.dll'
    Kind      = 'TypeDefinitionAndVar'
    Markers   = @('namespace HrxDiag')
    ExtraVars = @('$script:HrxConvSource')
  }
  [pscustomobject]@{
    Name      = 'usbcdiag'
    RelPath   = 'tools\usbcdiag.ps1'
    DllName   = 'usbcdiag.native.dll'
    Kind      = 'MemberDefinition'
    ClassName = 'UsbcDiagNative'
    Markers   = @('SetupDiGetClassDevsW')
  }
)

function Get-ScriptAst([string]$Path) {
  $tok = $null
  $err = $null
  $ast = [System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$tok, [ref]$err)
  if ($err.Count -gt 0) {
    $msg = ($err | ForEach-Object { "$($_.Extent.StartLineNumber): $($_.Message)" }) -join '; '
    throw "parse error in ${Path}: $msg"
  }
  return $ast
}

function Get-DeclaredNativeVersion($Ast) {
  $hits = @($Ast.FindAll({
    param($nd)
    $nd -is [System.Management.Automation.Language.AssignmentStatementAst] -and
    ($nd.Left.Extent.Text -eq '$NativeDllVer' -or $nd.Left.Extent.Text -eq '$script:NativeDllVer')
  }, $false))
  if ($hits.Count -ne 1) { return $null }
  $rhs = $hits[0].Right
  if ($rhs -is [System.Management.Automation.Language.CommandExpressionAst] -and
      $rhs.Expression -is [System.Management.Automation.Language.StringConstantExpressionAst]) {
    return $rhs.Expression.Value
  }
  return $null
}

function Get-ToolCSharpBlocks($Spec, $Ast) {
  $blocks = [Collections.Generic.List[string]]::new()
  $adds = @($Ast.FindAll({
    param($nd)
    $nd -is [System.Management.Automation.Language.CommandAst] -and $nd.GetCommandName() -eq 'Add-Type'
  }, $true))

  foreach ($marker in $Spec.Markers) {
    $found = $null
    foreach ($cmd in $adds) {
      foreach ($el in $cmd.CommandElements) {
        if ($el -is [System.Management.Automation.Language.StringConstantExpressionAst] -and $el.Value.Contains($marker)) {
          $found = $el.Value
          break
        }
      }
      if ($null -ne $found) { break }
    }
    if ($null -eq $found) {
      throw "$($Spec.Name): Add-Type literal containing '$marker' not found in $($Spec.RelPath)"
    }
    if ($Spec.Kind -eq 'MemberDefinition') {
      $wrapped = @(
        'using System;'
        'using System.Runtime.InteropServices;'
        "public static class $($Spec.ClassName) {"
        $found
        '}'
      ) -join "`n"
      $blocks.Add($wrapped)
    } else {
      $blocks.Add($found)
    }
  }

  if ($Spec.PSObject.Properties.Match('ExtraVars').Count -gt 0) {
    foreach ($varName in $Spec.ExtraVars) {
      $hits = @($Ast.FindAll({
        param($nd)
        $nd -is [System.Management.Automation.Language.AssignmentStatementAst] -and $nd.Left.Extent.Text -eq $varName
      }, $true))
      if ($hits.Count -ne 1) {
        throw "$($Spec.Name): assignment to $varName found $($hits.Count) time(s) in $($Spec.RelPath) (want 1)"
      }
      $rhs = $hits[0].Right
      if (-not ($rhs -is [System.Management.Automation.Language.CommandExpressionAst] -and
                $rhs.Expression -is [System.Management.Automation.Language.StringConstantExpressionAst])) {
        throw "$($Spec.Name): $varName in $($Spec.RelPath) is not a literal string"
      }
      $blocks.Add($rhs.Expression.Value)
    }
  }

  return $blocks.ToArray()
}

function Merge-CSharpBlocks([string[]]$Blocks, [string]$AssemblyVersion) {
  $pragmas = [Collections.Generic.List[string]]::new()
  $usings = [Collections.Generic.List[string]]::new()
  $bodies = [Collections.Generic.List[string]]::new()
  $seenPragma = @{}
  $seenUsing = @{}

  foreach ($blk in $Blocks) {
    $lines = ($blk -replace "`r`n", "`n") -split "`n"
    $bodyLines = [Collections.Generic.List[string]]::new()
    $inHeader = $true
    foreach ($line in $lines) {
      $trim = $line.Trim()
      if ($inHeader) {
        if ($trim -eq '' -or $trim.StartsWith('//')) { continue }
        if ($trim.StartsWith('#pragma ')) {
          if (-not $seenPragma.ContainsKey($trim)) { $seenPragma[$trim] = $true; $pragmas.Add($trim) }
          continue
        }
        if ($trim -match '^using\s+[A-Za-z0-9_.]+\s*;$') {
          if (-not $seenUsing.ContainsKey($trim)) { $seenUsing[$trim] = $true; $usings.Add($trim) }
          continue
        }
        $inHeader = $false
      }
      $bodyLines.Add($line)
    }
    $bodies.Add(($bodyLines -join "`n").Trim())
  }

  $canonical = @()
  if ($pragmas.Count -gt 0) { $canonical += $pragmas.ToArray() }
  if ($usings.Count -gt 0) { $canonical += $usings.ToArray() }
  $canonical += ''
  $canonical += ($bodies -join "`n`n")
  $canonicalText = (($canonical -join "`n").Trim()) + "`n"

  $hash = [Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($canonicalText))
  $b0 = [int]([BitConverter]::ToUInt16($hash, 0) % 65535)
  $b1 = [int]([BitConverter]::ToUInt16($hash, 2) % 65535)
  $computedVer = "1.0.$b0.$b1"
  $ver = if ($AssemblyVersion) { $AssemblyVersion } else { $computedVer }

  $emit = @()
  if ($pragmas.Count -gt 0) { $emit += $pragmas.ToArray() }
  if ($usings.Count -gt 0) { $emit += $usings.ToArray() }
  $emit += "[assembly: System.Reflection.AssemblyVersion(`"$ver`")]"
  $emit += "[assembly: System.Reflection.AssemblyFileVersion(`"$ver`")]"
  $emit += ''
  $emit += ($bodies -join "`n`n")
  return [pscustomobject]@{
    ComputedVersion = $computedVer
    Source          = ($emit -join "`n") + "`n"
  }
}

$selected = @()
if ($Tools.Count -gt 0) {
  $wanted = @($Tools | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' })
  $byName = @{}
  foreach ($s in $ToolSpecs) { $byName[$s.Name] = $s }
  foreach ($w in $wanted) {
    if (-not $byName.ContainsKey($w)) { throw "unknown board tool '$w' (known: $(($ToolSpecs.Name) -join ', '))" }
    $selected += $byName[$w]
  }
} else {
  $selected = @($ToolSpecs)
}

if (-not $CheckOnly -and -not $PrintVersions) {
  New-Item -ItemType Directory -Force $OutDir | Out-Null
}

$mismatches = [Collections.Generic.List[string]]::new()
$built = 0
$cached = 0

foreach ($spec in $selected) {
  $srcPath = Join-Path $repoRoot $spec.RelPath
  if (-not (Test-Path -LiteralPath $srcPath -PathType Leaf)) {
    throw "missing source script: $srcPath"
  }
  $ast = Get-ScriptAst $srcPath
  $blocks = Get-ToolCSharpBlocks $spec $ast
  $merged = Merge-CSharpBlocks $blocks ''
  $wantVer = $merged.ComputedVersion
  $declVer = Get-DeclaredNativeVersion $ast

  if ($PrintVersions) {
    [Console]::WriteLine(('{0,-14} want={1,-16} declared={2}' -f $spec.Name, $wantVer, $(if ($declVer) { $declVer } else { '(none)' })))
    continue
  }

  if ($declVer -ne $wantVer) {
    $mismatches.Add("$($spec.RelPath): `$NativeDllVer is '$(if ($declVer) { $declVer } else { '(missing)' })', computed '$wantVer'")
    continue
  }

  if ($CheckOnly) {
    [Console]::WriteLine(('ok    {0,-14} version={1}' -f $spec.Name, $wantVer))
    continue
  }

  $dstPath = Join-Path $OutDir $spec.DllName
  $upToDate = $false
  if (-not $Force -and (Test-Path -LiteralPath $dstPath -PathType Leaf)) {
    try {
      $gotVer = [System.Reflection.AssemblyName]::GetAssemblyName($dstPath).Version.ToString()
      if ($gotVer -eq $wantVer) { $upToDate = $true }
    } catch { }
  }

  if ($upToDate) {
    $len = (Get-Item -LiteralPath $dstPath).Length
    [Console]::WriteLine(('cached {0,-24} version={1,-14} {2} B' -f $spec.DllName, $wantVer, $len))
    $cached++
    continue
  }

  $tmpDll = Join-Path $OutDir ("$($spec.DllName).tmp-$PID.dll")
  Remove-Item -LiteralPath $tmpDll -Force -ErrorAction SilentlyContinue
  try {
    Add-Type -TypeDefinition $merged.Source -OutputAssembly $tmpDll -IgnoreWarnings
    $checkVer = [System.Reflection.AssemblyName]::GetAssemblyName($tmpDll).Version.ToString()
    if ($checkVer -ne $wantVer) {
      throw "$($spec.DllName): compiled AssemblyVersion '$checkVer' differs from expected '$wantVer'"
    }
    Move-Item -LiteralPath $tmpDll -Destination $dstPath -Force
    $len = (Get-Item -LiteralPath $dstPath).Length
    [Console]::WriteLine(('built  {0,-24} version={1,-14} {2} B' -f $spec.DllName, $wantVer, $len))
    $built++
  } finally {
    Remove-Item -LiteralPath $tmpDll -Force -ErrorAction SilentlyContinue
  }
}

if ($mismatches.Count -gt 0) {
  foreach ($m in $mismatches) { [Console]::Error.WriteLine("ERROR: $m") }
  exit 1
}

if (-not $PrintVersions) {
  if ($CheckOnly) {
    [Console]::WriteLine("board-tools check: OK ($($selected.Count) tool(s))")
  } else {
    [Console]::WriteLine("board-tools build: OK ($built built, $cached cached) -> $OutDir")
  }
}
exit 0
