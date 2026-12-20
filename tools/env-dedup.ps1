# env-dedup.ps1：导入 vcvars 前，把本进程里大小写不同的同名环境变量合并成一份。
# 为什么：有的会话给子进程三份 Path/PATH/path，vcvars 只改其中一份，
# 后写回的两份把它冲掉，cl.exe 就找不到了。
# 用法：脚本 dot-source 本文件，再调 Merge-DuplicateEnvironment。
# 没有重名变量时什么都不做；有重名时整块重写本进程环境（SetEnvironmentStringsW），打一行提示。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
Set-StrictMode -Version 3.0

function Initialize-EnvDedup {
  if ('GpuWinEnvDedup.Native' -as [type]) { return }
  Add-Type -Namespace GpuWinEnvDedup -Name Native -MemberDefinition @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr GetEnvironmentStringsW();

[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool SetEnvironmentStringsW(IntPtr newEnvironment);

[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool FreeEnvironmentStringsW(IntPtr lpszEnvironmentBlock);
'@
}

# 原始环境块：GetEnvironmentVariable 会把重名项并成一份，这里直接读块，保留每一份。
function Get-EnvDedupBlock {
  Initialize-EnvDedup
  $ptr = [GpuWinEnvDedup.Native]::GetEnvironmentStringsW()
  if ($ptr -eq [IntPtr]::Zero) { throw "GetEnvironmentStringsW failed (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))" }
  try {
    $list = [Collections.Generic.List[string]]::new()
    $offset = 0
    while ($true) {
      $s = [Runtime.InteropServices.Marshal]::PtrToStringUni([IntPtr]::Add($ptr, $offset * 2))
      if ([string]::IsNullOrEmpty($s)) { break }
      $list.Add($s)
      $offset += $s.Length + 1
    }
    return $list.ToArray()
  } finally {
    [void][GpuWinEnvDedup.Native]::FreeEnvironmentStringsW($ptr)
  }
}

# "=C:=C:\dir" 的名字是 "=C:"，普通项的名字是第一个 "=" 之前的部分。
function Get-EnvDedupName([string]$Entry) {
  $start = 0
  if ($Entry.StartsWith('=')) { $start = 1 }
  $i = $Entry.IndexOf('=', $start)
  if ($i -lt 0) { return $Entry }
  return $Entry.Substring(0, $i)
}

function Get-EnvDedupValue([string]$Entry) {
  $start = 0
  if ($Entry.StartsWith('=')) { $start = 1 }
  $i = $Entry.IndexOf('=', $start)
  if ($i -lt 0) { return '' }
  return $Entry.Substring($i + 1)
}

function Merge-DuplicateEnvironment {
  $entries = Get-EnvDedupBlock
  $groups = [hashtable]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($entry in $entries) {
    $name = Get-EnvDedupName $entry
    if (-not $groups.ContainsKey($name)) { $groups[$name] = [Collections.Generic.List[string]]::new() }
    $groups[$name].Add($entry)
  }
  $dups = @($groups.Keys | Where-Object { $groups[$_].Count -gt 1 } | Sort-Object)
  if ($dups.Count -eq 0) { return }

  # PATH 的几份各含不同目录，都留着：按出现顺序拼接，去掉重复目录和空项。
  $mergedPath = ''
  if ($groups.ContainsKey('PATH')) {
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $parts = [Collections.Generic.List[string]]::new()
    foreach ($entry in $groups['PATH']) {
      foreach ($dir in (Get-EnvDedupValue $entry).Split(';')) {
        if ($dir -and $seen.Add($dir)) { $parts.Add($dir) }
      }
    }
    $mergedPath = $parts -join ';'
  }

  # 其余重名变量留第一份；隐藏项（=C: 等）原样保留。
  $kept = [Collections.Generic.List[string]]::new()
  $done = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  foreach ($entry in $entries) {
    $name = Get-EnvDedupName $entry
    if (-not $done.Add($name)) { continue }
    if ($name -ieq 'PATH') { $kept.Add("Path=$mergedPath") } else { $kept.Add($entry) }
  }

  # 整块重写；按名字排序，隐藏项排最前。
  $sortKeys = @(
    @{ Expression = { if ($_.StartsWith('=')) { 0 } else { 1 } } },
    @{ Expression = { (Get-EnvDedupName $_).ToUpperInvariant() } }
  )
  $sorted = @($kept | Sort-Object $sortKeys)
  $block = ($sorted -join "`0") + "`0`0"
  $ptr = [Runtime.InteropServices.Marshal]::StringToHGlobalUni($block)
  try {
    if (-not [GpuWinEnvDedup.Native]::SetEnvironmentStringsW($ptr)) {
      throw "SetEnvironmentStringsW failed (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
    }
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($ptr)
  }

  $desc = ($dups | ForEach-Object { "$_ x$($groups[$_].Count)" }) -join ', '
  Write-Host "env dedup: merged duplicates: $desc"
}

# ---- 导入 vcvars64.bat 的环境 ----
# 主机自测（test\run*.ps1）都先导入 vcvars64.bat 再直接调 cl.exe。vcvars64.bat 本身要查注册表、启动多个
# 子进程，空闲时约 5～10 秒，电脑满载时实测 70 秒以上；test\run.ps1 又调 run-core.ps1、run-disp.ps1，每个脚本各导入
# 一次时同一次自测要导入三次。Import-VcVars64 按下列次序取环境，结果与每次运行 vcvars64.bat 相同：
#   1. 本进程已有 x64 的 vcvars 环境（父进程导入过，子进程继承）且 cl.exe 在其中：不再导入。
#   2. 缓存命中：键是 vcvars64.bat 的路径与修改时刻、缺省工具集版本文件的内容、Windows SDK 的 Include 子目录
#      列表，以及导入前本进程的全部环境变量。同一键下 vcvars64.bat 输出相同，按缓存的 set 输出逐行设置。
#      设置后核对 cl.exe 存在，不存在时按第 3 步重新导入。
#   3. 运行 vcvars64.bat，按它的 set 输出逐行设置，并写入缓存。
# -CacheDir 为空时不用缓存。返回取环境的方式：inherited、cache 或 vcvars，调用方不必打印。
function Get-VcVarsCacheKey([string]$VcVars) {
  $parts = [Collections.Generic.List[string]]::new()
  $parts.Add($VcVars)
  $parts.Add([string](Get-Item -LiteralPath $VcVars).LastWriteTimeUtc.Ticks)
  $dir = Split-Path $VcVars -Parent
  $ver = Join-Path $dir 'Microsoft.VCToolsVersion.default.txt'
  if (Test-Path -LiteralPath $ver) { $parts.Add([IO.File]::ReadAllText($ver).Trim()) }
  $kits = 'C:\Program Files (x86)\Windows Kits\10\Include'
  if (Test-Path -LiteralPath $kits) {
    $parts.Add((@([IO.Directory]::GetDirectories($kits) | ForEach-Object { [IO.Path]::GetFileName($_) } | Sort-Object) -join ','))
  }
  # 环境变量按名字的序数排序，名字与取值都参与：PATH 等的任何差别都会让键不同。
  $envList = @([Environment]::GetEnvironmentVariables().GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" })
  [Array]::Sort($envList, [StringComparer]::Ordinal)
  $parts.AddRange([string[]]$envList)
  $bytes = [Text.Encoding]::UTF8.GetBytes(($parts -join "`n"))
  [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}

function Test-VcVarsCl {
  if (-not $env:VCToolsInstallDir) { return $false }
  Test-Path -LiteralPath (Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\cl.exe')
}

function Set-VcVarsLines([string[]]$Lines) {
  foreach ($line in $Lines) {
    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
  }
}

# 找 vcvars64.bat，按次序取第一个存在的：
#   1. 环境变量 GPUWIN_VCVARS64 给出的路径。给了而文件不存在时抛出异常，不退到后面两步。
#   2. Visual Studio 2022 生成工具的缺省安装位置。
#   3. vswhere 报告的、带 x64 C++ 工具集的最新一份 Visual Studio（任何版本类别）。
# 都找不到时返回空串。
function Find-VcVars64 {
  if ($env:GPUWIN_VCVARS64) {
    if (-not (Test-Path -LiteralPath $env:GPUWIN_VCVARS64)) { throw "vcvars64.bat not found: $($env:GPUWIN_VCVARS64) (from GPUWIN_VCVARS64)" }
    return $env:GPUWIN_VCVARS64
  }
  $default = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
  if (Test-Path -LiteralPath $default) { return $default }
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  if (Test-Path -LiteralPath $vswhere) {
    $inst = @(& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null) |
      Where-Object { $_ } | Select-Object -First 1
    if ($inst) {
      $cand = Join-Path "$inst".Trim() 'VC\Auxiliary\Build\vcvars64.bat'
      if (Test-Path -LiteralPath $cand) { return $cand }
    }
  }
  ''
}

function Import-VcVars64 {
  param(
    [string]$VcVars = '',
    [string]$CacheDir = ''
  )
  if (-not $VcVars) {
    $VcVars = Find-VcVars64
    if (-not $VcVars) { throw 'vcvars64.bat not found: no GPUWIN_VCVARS64, no Visual Studio 2022 Build Tools at the default location, and vswhere reports no installation with the x64 C++ tools' }
  }
  if (-not (Test-Path -LiteralPath $VcVars)) { throw "vcvars64.bat not found: $VcVars" }
  if ($env:VSCMD_ARG_HOST_ARCH -eq 'x64' -and $env:VSCMD_ARG_TGT_ARCH -eq 'x64' -and (Test-VcVarsCl)) {
    $cl = Get-Command cl.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cl -and $cl.Source.StartsWith($env:VCToolsInstallDir, [StringComparison]::OrdinalIgnoreCase)) { return 'inherited' }
  }
  $cache = ''
  if ($CacheDir) {
    $cache = Join-Path $CacheDir ((Get-VcVarsCacheKey $VcVars) + '.txt')
    if (Test-Path -LiteralPath $cache) {
      # 缓存命中但设置后找不到 cl.exe（工具集被删、缓存损坏）时，下面重新运行 vcvars64.bat 覆盖。
      $saved = [Environment]::GetEnvironmentVariables()
      Set-VcVarsLines ([IO.File]::ReadAllLines($cache))
      if (Test-VcVarsCl) { return 'cache' }
      # 撤回缓存设置的变量，回到导入前的环境，再按原样运行 vcvars64.bat。
      foreach ($k in @([Environment]::GetEnvironmentVariables().Keys)) {
        if (-not $saved.Contains($k)) { [Environment]::SetEnvironmentVariable($k, $null, 'Process') }
      }
      foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k], 'Process') }
    }
  }
  $lines = @(& cmd.exe /c "`"$VcVars`" >nul 2>&1 && set")
  Set-VcVarsLines $lines
  if ($cache -and (Test-VcVarsCl)) {
    New-Item -ItemType Directory -Force $CacheDir | Out-Null
    # 先写临时文件再改名：两个进程同时写同一个键时，读到的总是完整的一份。
    $tmp = "$cache.$PID.tmp"
    [IO.File]::WriteAllLines($tmp, [string[]]$lines)
    Move-Item -LiteralPath $tmp -Destination $cache -Force
  }
  'vcvars'
}
