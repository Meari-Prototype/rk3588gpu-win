# compile-kernel-one.ps1：用与 rk3588gpu.vcxproj 相同的内核态编译选项（ARM64、/kernel /W4 /WX /utf-8、WDK 头、KMDF 1.15）
# 单独编一个或几个 .c，仅编译、不链接，产物放到 -OutDir（缺省 %TEMP% 下，不进仓库）。不运行 build.ps1 / msbuild 时用它核对
# "同一源文件能过 /kernel 编译"（编译规则）。
# 文档：TST-HOST-KMD
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\vamap.c [driver\vm.c ...] [-OutDir <目录>]

.DESCRIPTION
  选项照 msbuild 实际调用 CL.exe 的命令行（WindowsKernelModeDriver10.0 工具集 + KMDF 1.15），
  不同之处：不用 /GL（链接期代码生成会把部分警告推迟到链接，这里仅编译、不链接）、不出 PDB；头文件路径按 WDK 的
  WindowsDriver.KernelMode.props（km\crt、km、shared）+ KMDF 1.15 + driver\，并用 /X 忽略环境变量 INCLUDE。
  driver\ 排在 WDK 之后：driver\video.h 与 WDK 的 km\video.h 同名，排在前面会让 WDK 头取错文件（见 $inc 处的注释）。
  编译器：VS 2022 BuildTools 的 Hostx64\arm64\cl.exe（msbuild 用 HostX86\arm64，同一版本的同一编译器）。
  每个文件单独调用一次 cl；任何一个出现 warning/error 行或退出码非 0 → 整体失败。日志：<OutDir>\<名字>.log。
  退出码：0 = 全部 0 警告 0 错误；1 = 有失败。

.PARAMETER Sources
  要编的 .c（相对 gpu-win 根目录或绝对路径），可多个。
.PARAMETER OutDir
  .obj 与日志放哪；缺省 %TEMP%\rk3588gpu-kernel-one。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory, Position = 0, ValueFromRemainingArguments)]
  [string[]]$Sources,
  [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) 'rk3588gpu-kernel-one')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages（写法同 tools\build.ps1）。
$pkgs = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path $root '..\if_re\packages')) }
$wdk = Join-Path $pkgs 'Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\Include'
$sdk = Join-Path $pkgs 'Microsoft.Windows.SDK.CPP.10.0.26100.1\c\Include\10.0.26100.0'
$ver = '10.0.26100.0'
$vcRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC'
$vc = Get-ChildItem $vcRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
if (-not $vc) { throw "MSVC BuildTools 2022 not found under $vcRoot" }
$cl = Join-Path $vc.FullName 'bin\Hostx64\arm64\cl.exe'
$hostBin = Join-Path $vc.FullName 'bin\Hostx64\x64'          # 交叉编译器要从这里加载 mspdb 等 DLL
# 头文件次序：WDK 与 SDK 在 driver\ 之前。driver\video.h 与 WDK 的 km\video.h 同名，而 dispmprt.h 用
# <video.h> 这种尖括号写法包含后者；driver\ 排在前面时取到的是驱动自己的 video.h，WDK 的显示小端口声明
# （PVP_DMA_ADAPTER 等）随之缺失，凡包含 dispmprt.h 的源文件都编不过。driver\ 排在最后不影响驱动自己的头：
# 驱动内的包含一律写 "名字.h"，编译器先在源文件所在目录找，driver\ 下的同名头仍按原样取到。
$inc = @(
  "$wdk\$ver\km\crt", "$wdk\$ver\km", "$sdk\shared", "$wdk\$ver\shared",
  "$wdk\wdf\kmdf\1.15",
  (Join-Path $root 'driver')
)
# hdmirxaud\ 下的源文件是 ACX 驱动（KMDF 1.31 + ACX 1.1，见 hdmirxaud\rk3588hdmirxaud.vcxproj 的
# AdditionalIncludeDirectories 与 PreprocessorDefinitions）：WDF 头按 KMDF_VERSION_MINOR 选版本，与上面
# GPU 驱动那一套（KMDF 1.15）不能混用，因此另给一份头文件目录与预处理定义，按源文件所在的目录选。
$incAud = @(
  "$wdk\$ver\km\crt", "$wdk\$ver\km", "$sdk\shared", "$wdk\$ver\shared",
  "$wdk\wdf\kmdf\1.31", "$wdk\$ver\km\acx\km\1.1",
  (Join-Path $root 'driver')
)
foreach ($p in @($cl) + $inc) { if (-not (Test-Path -LiteralPath $p)) { throw "not found: $p" } }
$warningH = Join-Path $sdk 'shared\warning.h'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$env:VSLANG = '1033'                                         # 装了英文语言包时输出英文诊断
# cl 的输出编码随控制台代码页变化（65001 时为 UTF-8，936 或无控制台时为 OEM 代码页）：并行池按字节读回，
# 严格按 UTF-8 试解、失败再退回 OEM，避免把 UTF-8 里的“/analyze-”误解成乱码并吃掉斜杠。
$oem = $null
try { $oem = [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage) } catch { }
$utf8Strict = [Text.UTF8Encoding]::new($false, $true)
function ConvertFrom-ClBytes([byte[]]$Bytes, [Text.Encoding]$Fallback) {
  if (-not $Bytes -or $Bytes.Length -eq 0) { return '' }
  try { return $utf8Strict.GetString($Bytes) } catch {
    return $(if ($Fallback) { $Fallback.GetString($Bytes) } else { [Text.Encoding]::UTF8.GetString($Bytes) })
  }
}
$env:PATH = "$hostBin;$env:PATH"

# 与 build-arm64.log 的 CL.exe 命令行一致的部分（去掉 /GL、/Zi、/Fd）；KMDF 的两项与头文件目录另行拼，
# 因为 hdmirxaud\ 的 ACX 源文件用另一套（KMDF 1.31 + ACX 1.1）
$commonHead = @(
  '/c', '/nologo', '/W4', '/WX', '/diagnostics:column', '/Ox', '/Os', '/Oy-',
  '/D', 'RK3588GPU_VERSION_RAW=0.0.0.0', '/D', '_ARM64_', '/D', 'ARM64', '/D', '_USE_DECLSPECS_FOR_SAL=1', '/D', 'STD_CALL',
  '/D', '_WIN32_WINNT=0x0A00', '/D', 'WINVER=0x0A00', '/D', 'WINNT=1', '/D', 'NTDDI_VERSION=0xA000010',
  '/D', '_ARM64_WINAPI_PARTITION_DESKTOP_SDK_AVAILABLE=1',
  '/GF', '/Gm-', '/Zp8', '/GS', '/guard:cf', '/Gy', '/fp:precise', '/Zc:wchar_t-', '/Zc:forScope', '/Zc:inline', '/GR-',
  '/external:W4', '/wd4064', '/wd4627', '/wd4366', '/wd4603', '/wd4986', '/wd4987',
  "/FI$warningH", '/analyze-', '/FC', '/utf-8', '/kernel', '-cbstring', '/X'
)
$common = $commonHead + @('/D', 'KMDF_VERSION_MAJOR=1', '/D', 'KMDF_VERSION_MINOR=15') +
          ($inc | ForEach-Object { "/I$_" })
$commonAud = $commonHead + @('/D', 'KMDF_VERSION_MAJOR=1', '/D', 'KMDF_VERSION_MINOR=31',
                             '/D', 'ACX_VERSION_MAJOR=1', '/D', 'ACX_VERSION_MINOR=1') +
             ($incAud | ForEach-Object { "/I$_" })

$cpuHelper = Join-Path $root 'tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper }
Write-Host "cl      $cl (MSVC $($vc.Name))"
Write-Host "outdir  $OutDir"
$jobs = if ($env:GPUWIN_HOSTCL_JOBS -match '^\d+$' -and [int]$env:GPUWIN_HOSTCL_JOBS -ge 1) {
  [int]$env:GPUWIN_HOSTCL_JOBS
} elseif (Get-Command Get-GpuWinCompileJobs -ErrorAction SilentlyContinue) {
  [int](Get-GpuWinCompileJobs 1)
} else {
  [Math]::Max(1, [Environment]::ProcessorCount)
}
$items = [Collections.Generic.List[object]]::new()
for ($i = 0; $i -lt $Sources.Count; $i++) {
  $s = $Sources[$i]
  $src = [IO.Path]::GetFullPath($(if ([IO.Path]::IsPathRooted($s)) { $s } else { Join-Path $root $s }))
  $exists = Test-Path -LiteralPath $src
  $name = [IO.Path]::GetFileNameWithoutExtension($src)
  $size = if ($exists) { ([IO.FileInfo]::new($src)).Length } else { 0L }
  # hdmirxaud\ 的源文件用 ACX 那一套选项（见文件头的 $incAud 说明），其余用 GPU 驱动的一套
  $isAud = $src.StartsWith((Join-Path $root 'hdmirxaud') + [IO.Path]::DirectorySeparatorChar,
                           [StringComparison]::OrdinalIgnoreCase)
  if ($isAud) {
    foreach ($p in $incAud) { if (-not (Test-Path -LiteralPath $p)) { throw "not found: $p" } }
  }
  $items.Add([pscustomobject]@{
    Idx = $i; Raw = $s; Src = $src; Exists = $exists; Name = $name; Size = $size
    Args = $(if ($isAud) { $commonAud } else { $common }) + @("/Fo$(Join-Path $OutDir "$name.obj")", $src)
    Log = Join-Path $OutDir "$name.log"
  })
}
$todo = @($items | Where-Object { $_.Exists })
$results = @{}
if ($todo.Count -gt 1 -and $jobs -gt 1) {
  # 多文件编译走全核 HighQoS 并行池（大文件优先 LPT），日志与终端输出按入参原序写出。
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' }
  $q = [Collections.Generic.Queue[object]]::new()
  foreach ($it in ($todo | Sort-Object -Property @{ Expression = 'Size'; Descending = $true }, @{ Expression = 'Idx'; Ascending = $true })) {
    $q.Enqueue($it)
  }
  $running = [Collections.Generic.List[object]]::new()
  $limit = [Math]::Min($jobs, $todo.Count)
  try {
    while ($q.Count -gt 0 -or $running.Count -gt 0) {
      while ($q.Count -gt 0 -and $running.Count -lt $limit) {
        $it = $q.Dequeue()
        $psi = [Diagnostics.ProcessStartInfo]::new($cl)
        foreach ($a in $it.Args) { $psi.ArgumentList.Add($a) }
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = [Diagnostics.Process]::Start($psi)
        if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' $p.Id }
        $msOut = [IO.MemoryStream]::new()
        $msErr = [IO.MemoryStream]::new()
        $running.Add([pscustomobject]@{
          Item = $it; Proc = $p; MsOut = $msOut; MsErr = $msErr
          Out = $p.StandardOutput.BaseStream.CopyToAsync($msOut)
          Err = $p.StandardError.BaseStream.CopyToAsync($msErr)
        })
      }
      $doneAny = $false
      for ($j = $running.Count - 1; $j -ge 0; $j--) {
        $r = $running[$j]
        if (-not $r.Proc.HasExited) { continue }
        $r.Proc.WaitForExit()
        # GetResult() 在 .NET Framework 上返回内部的 VoidTaskResult（PowerShell 会把它当作输出打印一行）：丢掉
        $null = $r.Out.GetAwaiter().GetResult()
        $null = $r.Err.GetAwaiter().GetResult()
        $so = ConvertFrom-ClBytes $r.MsOut.ToArray() $oem
        $se = ConvertFrom-ClBytes $r.MsErr.ToArray() $oem
        $r.MsOut.Dispose()
        $r.MsErr.Dispose()
        $code = $r.Proc.ExitCode
        $r.Proc.Dispose()
        $lines = @()
        if ($so) { $lines += @($so -split "`r?`n") }
        if ($se) { $lines += @($se -split "`r?`n") }
        $results[$r.Item.Idx] = [pscustomobject]@{ Code = $code; Lines = [string[]]@($lines | Where-Object { $_ -ne '' }) }
        $running.RemoveAt($j)
        $doneAny = $true
      }
      if (-not $doneAny -and $running.Count -gt 0) { [Threading.Thread]::Sleep(10) }
    }
  } finally {
    foreach ($r in $running) {
      try { if (-not $r.Proc.HasExited) { $r.Proc.Kill($true) } } catch { }
      try { $r.Proc.Dispose() } catch { }
    }
  }
} else {
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' }
  foreach ($it in $todo) {
    $saved = [Console]::OutputEncoding
    if ($oem) { [Console]::OutputEncoding = $oem }           # 只在调 cl 时切换，脚本自己的输出不受影响
    try { $out = @(& $cl @($it.Args) 2>&1 | ForEach-Object { "$_" }); $code = $LASTEXITCODE } finally { [Console]::OutputEncoding = $saved }
    $results[$it.Idx] = [pscustomobject]@{ Code = $code; Lines = $out }
  }
}
$failed = @()
foreach ($it in $items) {
  if (-not $it.Exists) { Write-Host "FAIL  $($it.Raw) (not found)"; $failed += $it.Raw; continue }
  $res = $results[$it.Idx]
  $out = $res.Lines
  $code = $res.Code
  [IO.File]::WriteAllLines($it.Log, [string[]](@("cl.exe $($it.Args -join ' ')", "exit $code") + $out), [Text.UTF8Encoding]::new($false))
  $diag = @($out | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
  if ($code -ne 0 -or $diag.Count -ne 0) {
    $diag | ForEach-Object { Write-Host "    $_" }
    Write-Host "FAIL  $($it.Raw) (exit $code, $($diag.Count) warning/error lines; log $($it.Log))"
    $failed += $it.Raw
  } else {
    Write-Host "ok    $($it.Raw) (0 warnings)"
  }
}
if ($failed.Count) { Write-Host "RESULT: FAIL ($($failed -join ', '))"; exit 1 }
Write-Host "RESULT: OK ($($Sources.Count) file(s), /kernel ARM64 /W4 /WX)"
exit 0
