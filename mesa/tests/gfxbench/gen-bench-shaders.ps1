# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 文档：TST-BRD-PERF

<#
.SYNOPSIS
  把 gfxbench 的一组着色器编成头文件：hlsl\bench.hlsl 用 fxc 编成 DXBC（bench_dxbc.h）、
  用 dxc 编成 DXIL（bench_dxil.h）；glsl\*.vert 与 *.frag 用 glslc 编成 SPIR-V（*.spv），
  再由 ..\tools\spv2h.py 生成 *_spv.h。

.DESCRIPTION
  手工运行，不进入构建：生成结果提交入库，四个基准程序直接包含这些头文件。编出来的
  容器与 SPIR-V 不变时，重新运行生成同样的字节，两次运行之间 git diff 为空。
  HLSL 的八个入口与 GLSL 的八个文件一一对应（vs_full / vs_geom / vs_quad / ps_const /
  ps_tex / ps_alu / ps_green / ps_color），算法逐行相同。

  fxc 与 dxc 的 -Fo 都写出容器全文，程序把它整段交给 D3D；这里不取出里面的程序部分、
  不按程序头截断。SPIR-V 由 spv2h.py 转成 uint32 数组，头里记下 .spv 的 sha256，
  build-tests.ps1 编译前核对它与磁盘上的 .spv 一致。

  各输出文件：
    bench_dxbc.h   八个 fxc -T <vs|ps>_5_0 容器（D3D11）
    bench_dxil.h   八个 dxc -T <vs|ps>_6_0 容器（D3D12）
    *.spv 与 *_spv.h  三个顶点与五个像素着色器（Vulkan）

  中间文件写在系统临时目录，结束时删除。写出的头文件为 UTF-8 无 BOM，spv2h.py 写 LF，
  容器头文件同样写 LF。

.EXAMPLE
  pwsh -NoProfile -File gen-bench-shaders.ps1 -Fxc 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe' -Dxc 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe' -Glslc 'C:\VulkanSDK\1.4.363.0\Bin\glslc.exe'
#>
param(
  [Parameter(Mandatory = $true)] [string] $Fxc,
  [Parameter(Mandatory = $true)] [string] $Dxc,
  [Parameter(Mandatory = $true)] [string] $Glslc,
  # spv2h.py 用的解释器；python 不在 PATH 上时给完整路径
  [string] $Python = 'python'
)

$ErrorActionPreference = 'Stop'
if (Get-Variable -Name PSNativeCommandUseErrorActionPreference -Scope Global -ErrorAction SilentlyContinue) {
  $PSNativeCommandUseErrorActionPreference = $false
}
$Dir = $PSScriptRoot
$HlslDir = Join-Path $Dir 'hlsl'
$GlslDir = Join-Path $Dir 'glsl'
$Spv2h = Join-Path $Dir '..\tools\spv2h.py'

function Die([string] $Msg) {
  [Console]::Error.WriteLine("gen-bench-shaders.ps1: $Msg")
  exit 1
}

function Add-Line([System.Text.StringBuilder] $Sb, [string] $Line) {
  [void]$Sb.Append($Line)
  [void]$Sb.Append("`n")
}

# 工具与输入一律换成绝对路径：编译器的相对路径按当前目录解析，不按脚本目录
function Get-ToolPath([string] $Path, [string] $What) {
  if (-not [System.IO.Path]::IsPathRooted($Path)) { $Path = Join-Path (Get-Location).Path $Path }
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { Die "$What not found: $Path" }
  return [System.IO.Path]::GetFullPath($Path)
}

$Fxc = Get-ToolPath $Fxc 'fxc.exe'
$Dxc = Get-ToolPath $Dxc 'dxc.exe'
$Glslc = Get-ToolPath $Glslc 'glslc.exe'
$Hlsl = Get-ToolPath (Join-Path $HlslDir 'bench.hlsl') 'HLSL source'
if (-not (Test-Path -LiteralPath $Spv2h -PathType Leaf)) { Die "spv2h.py not found: $Spv2h" }
$pythonCmd = Get-Command $Python -ErrorAction SilentlyContinue
if ($null -eq $pythonCmd) { Die "python interpreter not found: $Python (give -Python <path>)" }
$PythonExe = $pythonCmd.Source

# HLSL 的八个入口与阶段：fxc 按 vs_5_0 / ps_5_0 编 DXBC，dxc 按 vs_6_0 / ps_6_0 编 DXIL
$Entries = @(
  @{ Name = 'vs_full';  Stage = 'vs' },
  @{ Name = 'vs_geom';  Stage = 'vs' },
  @{ Name = 'vs_quad';  Stage = 'vs' },
  @{ Name = 'ps_const'; Stage = 'ps' },
  @{ Name = 'ps_tex';   Stage = 'ps' },
  @{ Name = 'ps_alu';   Stage = 'ps' },
  @{ Name = 'ps_green'; Stage = 'ps' },
  @{ Name = 'ps_color'; Stage = 'ps' }
)

# GLSL 的八个文件：源文件、写出的 .spv、spv2h.py 的数组名
$Spvs = @(
  @{ Src = 'full.vert';  Spv = 'full_vert.spv';  Array = 'bench_full_vert_spv' },
  @{ Src = 'geom.vert';  Spv = 'geom_vert.spv';  Array = 'bench_geom_vert_spv' },
  @{ Src = 'quad.vert';  Spv = 'quad_vert.spv';  Array = 'bench_quad_vert_spv' },
  @{ Src = 'const.frag'; Spv = 'const_frag.spv'; Array = 'bench_const_frag_spv' },
  @{ Src = 'tex.frag';   Spv = 'tex_frag.spv';   Array = 'bench_tex_frag_spv' },
  @{ Src = 'alu.frag';   Spv = 'alu_frag.spv';   Array = 'bench_alu_frag_spv' },
  @{ Src = 'green.frag'; Spv = 'green_frag.spv'; Array = 'bench_green_frag_spv' },
  @{ Src = 'color.frag'; Spv = 'color_frag.spv'; Array = 'bench_color_frag_spv' }
)

$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('bench-shaders-' + [guid]::NewGuid().ToString('n'))
New-Item -ItemType Directory -Path $Tmp | Out-Null

$Utf8 = New-Object System.Text.UTF8Encoding $false

# 编译一份 HLSL 入口，返回容器全文。诊断收进临时文件，失败时连同退出码与末尾 400 字
# 一起写出，便于判断是源码错还是工具不对
function Compile-Hlsl([string] $Exe, [string] $Profile, [string] $EntryName) {
  $dxo = Join-Path $Tmp ("$Profile-$EntryName.dxo")
  $err = Join-Path $Tmp ("$Profile-$EntryName.err")
  & $Exe -T $Profile -E $EntryName -Fo $dxo $Hlsl 2>&1 | Out-File -FilePath $err -Encoding utf8
  $code = $LASTEXITCODE
  if ($code -ne 0 -or -not (Test-Path -LiteralPath $dxo -PathType Leaf)) {
    $detail = ''
    if (Test-Path -LiteralPath $err) { $detail = ([System.IO.File]::ReadAllText($err)).Trim() }
    if ($detail.Length -gt 400) { $detail = $detail.Substring(0, 400) }
    Die ("entry={0} profile={1} compiler={2} exit={3} {4}" -f $EntryName, $Profile, (Split-Path $Exe -Leaf), $code, $detail)
  }
  $bytes = [System.IO.File]::ReadAllBytes($dxo)
  if ($bytes.Length -lt 32 -or $bytes[0] -ne 0x44 -or $bytes[1] -ne 0x58 -or
      $bytes[2] -ne 0x42 -or $bytes[3] -ne 0x43) {
    Die ("entry={0} profile={1} bytes={2} magic is not DXBC" -f $EntryName, $Profile, $bytes.Length)
  }
  return ,$bytes
}

# 写一个容器头文件：说明、include、八段字节数组、入口表
function Write-ContainerHeader([hashtable] $Spec) {
  $sb = New-Object System.Text.StringBuilder
  Add-Line $sb '/*'
  Add-Line $sb (" * gpu-win/mesa/tests/gfxbench/{0}：{1}" -f $Spec.OutName, $Spec.Title)
  Add-Line $sb ' * 由 gen-bench-shaders.ps1 生成，勿手改：改 hlsl\bench.hlsl 后重新运行该脚本。'
  Add-Line $sb ' *'
  Add-Line $sb ' * SPDX-License-Identifier: MIT'
  Add-Line $sb ' * Copyright (c) 2026 Meari'
  Add-Line $sb ' *'
  Add-Line $sb (" * 每一项是 {0} 写出的容器全文（八个入口见表），程序把它整段交给 D3D，" -f $Spec.CompilerText)
  Add-Line $sb ' * 不取出里面的程序部分、不按程序头截断。'
  Add-Line $sb ' * 重新生成：pwsh -NoProfile -File gen-bench-shaders.ps1 -Fxc <fxc.exe> -Dxc <dxc.exe> -Glslc <glslc.exe>'
  Add-Line $sb ' */'
  Add-Line $sb ("#ifndef {0}" -f $Spec.Guard)
  Add-Line $sb ("#define {0}" -f $Spec.Guard)
  Add-Line $sb ''
  Add-Line $sb '#include "bench_common.h" /* struct bench_shader_entry */'
  Add-Line $sb ''
  foreach ($b in $Spec.Built) {
    $sym = "$($Spec.Prefix)$($b.Name)"
    Add-Line $sb ("/* {0}: {1} 字节，DXBC 容器 */" -f $b.Name, $b.Bytes.Length)
    Add-Line $sb ("static const unsigned char {0}[] = {{" -f $sym)
    for ($i = 0; $i -lt $b.Bytes.Length; $i++) {
      if (($i % 16) -eq 0) { [void]$sb.Append('  ') }
      [void]$sb.AppendFormat('0x{0:x2},', $b.Bytes[$i])
      if (($i % 16) -eq 15 -or $i -eq ($b.Bytes.Length - 1)) { [void]$sb.Append("`n") }
      else { [void]$sb.Append(' ') }
    }
    Add-Line $sb '};'
    Add-Line $sb ''
  }
  Add-Line $sb ("static const struct bench_shader_entry {0}[] = {{" -f $Spec.Table)
  foreach ($b in $Spec.Built) {
    Add-Line $sb ("   {{ `"{0}`", {1}{0}, sizeof({1}{0}) }}," -f $b.Name, $Spec.Prefix)
  }
  Add-Line $sb '};'
  Add-Line $sb ("#define {0} {1}u" -f $Spec.CountMacro, $Spec.Built.Count)
  Add-Line $sb ''
  Add-Line $sb ("#endif /* {0} */" -f $Spec.Guard)
  [System.IO.File]::WriteAllText((Join-Path $Dir $Spec.OutName), $sb.ToString(), $Utf8)
}

try {
  # ---- 1. DXBC（D3D11）与 DXIL（D3D12） ---------------------------------------------------------------
  $dxbc = New-Object System.Collections.Generic.List[hashtable]
  $dxil = New-Object System.Collections.Generic.List[hashtable]
  foreach ($e in $Entries) {
    $dxbc.Add(@{ Name = $e.Name; Bytes = (Compile-Hlsl $Fxc "$($e.Stage)_5_0" $e.Name) })
    $dxil.Add(@{ Name = $e.Name; Bytes = (Compile-Hlsl $Dxc "$($e.Stage)_6_0" $e.Name) })
  }
  Write-ContainerHeader @{
    OutName = 'bench_dxbc.h'; Guard = 'BENCH_DXBC_H'; Title = 'D3D11 的八个着色器容器（DXBC）'
    CompilerText = 'fxc -T <vs|ps>_5_0 -E <入口> -Fo'; Built = $dxbc.ToArray()
    Prefix = 'bench_dxbc_'; Table = 'bench_dxbc_shaders'; CountMacro = 'BENCH_DXBC_SHADER_COUNT'
  }
  Write-ContainerHeader @{
    OutName = 'bench_dxil.h'; Guard = 'BENCH_DXIL_H'; Title = 'D3D12 的八个着色器容器（DXIL）'
    CompilerText = 'dxc -T <vs|ps>_6_0 -E <入口> -Fo'; Built = $dxil.ToArray()
    Prefix = 'bench_dxil_'; Table = 'bench_dxil_shaders'; CountMacro = 'BENCH_DXIL_SHADER_COUNT'
  }

  # ---- 2. SPIR-V（Vulkan）与它的头文件 -----------------------------------------------------------------
  foreach ($s in $Spvs) {
    $src = Join-Path $GlslDir $s.Src
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { Die "GLSL source not found: $src" }
    $spvTmp = Join-Path $Tmp $s.Spv
    $err = Join-Path $Tmp ($s.Spv + '.err')
    & $Glslc --target-env=vulkan1.1 -O $src -o $spvTmp 2>&1 | Out-File -FilePath $err -Encoding utf8
    $code = $LASTEXITCODE
    if ($code -ne 0 -or -not (Test-Path -LiteralPath $spvTmp -PathType Leaf)) {
      $detail = ''
      if (Test-Path -LiteralPath $err) { $detail = ([System.IO.File]::ReadAllText($err)).Trim() }
      if ($detail.Length -gt 400) { $detail = $detail.Substring(0, 400) }
      Die ("source={0} compiler=glslc exit={1} {2}" -f $s.Src, $code, $detail)
    }
    $bytes = [System.IO.File]::ReadAllBytes($spvTmp)
    if ($bytes.Length -lt 20 -or $bytes[0] -ne 0x03 -or $bytes[1] -ne 0x02 -or
        $bytes[2] -ne 0x23 -or $bytes[3] -ne 0x07) {
      Die ("source={0} bytes={1} magic is not little-endian SPIR-V" -f $s.Src, $bytes.Length)
    }
    $spvOut = Join-Path $Dir $s.Spv
    $hdrOut = Join-Path $Dir ($s.Spv -replace '\.spv$', '_spv.h')
    Copy-Item -LiteralPath $spvTmp -Destination $spvOut -Force
    & $PythonExe -I $Spv2h $spvOut $hdrOut $s.Array
    if ($LASTEXITCODE -ne 0) { Die ("spv2h.py failed for {0} (exit {1})" -f $s.Spv, $LASTEXITCODE) }
  }
}
finally {
  Remove-Item -LiteralPath $Tmp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output ("gen-bench-shaders ok: dxbc={0} dxil={1} spv={2} -> {3}" -f $dxbc.Count, $dxil.Count, $Spvs.Count, $Dir)
exit 0
