# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：DSP-MIRA-STACK

<#
.SYNOPSIS
  把旁路探针 castsim 的着色器 hlsl\castsim.hlsl 用 fxc 编成 DXBC，写进头文件 castsim_dxbc.h。

.DESCRIPTION
  手工运行，不进入构建：生成结果提交入库，castsim.c 直接包含它。着色器源码不变时，重新运行写出同样的字节，
  两次运行之间 git diff 为空。

  四个入口按 Shader Model 4.0 编译（功能级别 10_0 起可用）：vs_main（vs_4_0）、gs_main（gs_4_0）、
  ps_y 与 ps_uv（ps_4_0）。fxc 的 -Fo 写出容器全文，程序把它整段交给 D3D11，不取出里面的程序部分。

  中间文件写在系统临时目录，结束时删除。头文件为 UTF-8 无 BOM、LF 换行。

.EXAMPLE
  pwsh -NoProfile -File gen-castsim-shaders.ps1 -Fxc 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe'
#>
param(
  [Parameter(Mandatory = $true)] [string] $Fxc
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
if (Get-Variable -Name PSNativeCommandUseErrorActionPreference -Scope Global -ErrorAction SilentlyContinue) {
  $PSNativeCommandUseErrorActionPreference = $false
}
$Dir = $PSScriptRoot

function Die([string] $Msg) {
  [Console]::Error.WriteLine("gen-castsim-shaders.ps1: $Msg")
  exit 1
}

if (-not [System.IO.Path]::IsPathRooted($Fxc)) { $Fxc = Join-Path (Get-Location).Path $Fxc }
if (-not (Test-Path -LiteralPath $Fxc -PathType Leaf)) { Die "fxc.exe not found: $Fxc" }
$Hlsl = Join-Path $Dir 'hlsl\castsim.hlsl'
if (-not (Test-Path -LiteralPath $Hlsl -PathType Leaf)) { Die "HLSL source not found: $Hlsl" }

$Entries = @(
  @{ Name = 'vs_main'; Profile = 'vs_4_0' },
  @{ Name = 'gs_main'; Profile = 'gs_4_0' },
  @{ Name = 'ps_y';    Profile = 'ps_4_0' },
  @{ Name = 'ps_uv';   Profile = 'ps_4_0' }
)

$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('castsim-shaders-' + [guid]::NewGuid().ToString('n'))
New-Item -ItemType Directory -Path $Tmp | Out-Null
try {
  $sb = New-Object System.Text.StringBuilder
  function Add-Line([string] $Line) { [void]$sb.Append($Line); [void]$sb.Append("`n") }
  Add-Line '/*'
  Add-Line ' * SPDX-License-Identifier: MIT'
  Add-Line ' * Copyright (c) 2026 Meari'
  Add-Line ' * gpu-win/mesa/tests/castsim/castsim_dxbc.h：旁路探针 castsim 的四个着色器容器（DXBC）。'
  Add-Line ' * 由 gen-castsim-shaders.ps1 生成，勿手改：改 hlsl\castsim.hlsl 后重新运行该脚本。'
  Add-Line ' *'
  Add-Line ' * 每一项是 fxc -T <vs|gs|ps>_4_0 -E <入口> -Fo 写出的容器全文，程序把它整段交给 D3D11。'
  Add-Line ' * 重新生成：pwsh -NoProfile -File gen-castsim-shaders.ps1 -Fxc <fxc.exe>'
  Add-Line ' */'
  Add-Line '#ifndef CASTSIM_DXBC_H'
  Add-Line '#define CASTSIM_DXBC_H'
  Add-Line ''
  foreach ($e in $Entries) {
    $dxo = Join-Path $Tmp "$($e.Name).dxo"
    $err = Join-Path $Tmp "$($e.Name).err"
    & $Fxc -nologo -T $e.Profile -E $e.Name -Fo $dxo $Hlsl 2>&1 | Out-File -FilePath $err -Encoding utf8
    $code = $LASTEXITCODE
    if ($code -ne 0 -or -not (Test-Path -LiteralPath $dxo -PathType Leaf)) {
      $detail = ''
      if (Test-Path -LiteralPath $err) { $detail = ([System.IO.File]::ReadAllText($err)).Trim() }
      if ($detail.Length -gt 400) { $detail = $detail.Substring(0, 400) }
      Die ("entry={0} profile={1} exit={2} {3}" -f $e.Name, $e.Profile, $code, $detail)
    }
    $bytes = [System.IO.File]::ReadAllBytes($dxo)
    if ($bytes.Length -lt 32 -or $bytes[0] -ne 0x44 -or $bytes[1] -ne 0x58 -or $bytes[2] -ne 0x42 -or $bytes[3] -ne 0x43) {
      Die ("entry={0} bytes={1} magic is not DXBC" -f $e.Name, $bytes.Length)
    }
    Add-Line ("/* {0}（{1}）：{2} 字节 */" -f $e.Name, $e.Profile, $bytes.Length)
    Add-Line ("static const unsigned char castsim_dxbc_{0}[] = {{" -f $e.Name)
    for ($i = 0; $i -lt $bytes.Length; $i++) {
      if (($i % 16) -eq 0) { [void]$sb.Append('  ') }
      [void]$sb.AppendFormat('0x{0:x2},', $bytes[$i])
      if (($i % 16) -eq 15 -or $i -eq ($bytes.Length - 1)) { [void]$sb.Append("`n") } else { [void]$sb.Append(' ') }
    }
    Add-Line '};'
    Add-Line ''
  }
  Add-Line '#endif /* CASTSIM_DXBC_H */'
  [System.IO.File]::WriteAllText((Join-Path $Dir 'castsim_dxbc.h'), $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
  Write-Host "gen-castsim-shaders.ps1: wrote castsim_dxbc.h ($($Entries.Count) entries)"
} finally {
  Remove-Item -LiteralPath $Tmp -Recurse -Force -ErrorAction SilentlyContinue
}
