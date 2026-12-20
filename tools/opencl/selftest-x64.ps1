# selftest-x64.ps1：在本机（x64）用 rusticl 的 x64 档 DLL 跑一遍 clprobe，核对整条链能列设备、能编内核、能算对结果。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  设 RUSTICL_ENABLE=llvmpipe，用 clprobe -icd 载入 x64 档的 RusticlOpenCL.dll，按末行 RESULT 判通过或失败；
  再用 -loader 模式跑一次，结果只记录。

.DESCRIPTION
  判据只看 clprobe 的末行 RESULT pass=<n> fail=<n> exit=<n>：fail=0 且 exit=0 才算通过。
  clprobe 偶尔不打印任何输出、退出码仍是 0，所以没有 RESULT 行时重跑，最多 6 次。
  -loader 模式走系统的 OpenCL.dll：它是不是 Khronos 加载器、认不认 OCL_ICD_FILENAMES 未确认，
  可能列不出 rusticl，所以它的结果只打印、不参与判据。
  末行固定为 OPENCL-SELFTEST: PASS 或 OPENCL-SELFTEST: FAIL，退出码 0 或 1。
  只在本进程内设 RUSTICL_ENABLE，不改用户 PATH 与系统设置，不写注册表。

.PARAMETER Dll
  x64 档的 ICD 动态库，缺省 <仓库>\mesa\build\s14cl-x64\src\gallium\targets\rusticl\RusticlOpenCL.dll。
.PARAMETER Probe
  clprobe.exe，缺省 <仓库>\mesa\tests\out\x64\clprobe.exe。
.PARAMETER SkipLoader
  跳过 -loader 模式那一次运行。

.EXAMPLE
  pwsh -NoProfile -File tools\opencl\selftest-x64.ps1
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Dll,
  [string]$Probe,
  [switch]$SkipLoader
)
$ErrorActionPreference = 'Stop'

$Repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))

# 相对路径按仓库根解析，命令行里写 mesa\build\... 这种短路径即可
function Resolve-Given([string]$Path, [string]$Default) {
  if (-not $Path) { return [IO.Path]::GetFullPath($Default) }
  if ([IO.Path]::IsPathRooted($Path)) { return [IO.Path]::GetFullPath($Path) }
  return [IO.Path]::GetFullPath((Join-Path $Repo $Path))
}

$DllPath = Resolve-Given $Dll (Join-Path $Repo 'mesa\build\s14cl-x64\src\gallium\targets\rusticl\RusticlOpenCL.dll')
$ProbePath = Resolve-Given $Probe (Join-Path $Repo 'mesa\tests\out\x64\clprobe.exe')

Write-Host 'OpenCL rusticl self-test on this computer (x64)'
Write-Host ('  dll    {0}' -f $DllPath)
Write-Host ('  probe  {0}' -f $ProbePath)

# 两个输入缺任何一个都不跑：先给出现成的补齐命令，省得去翻文档
$Bad = [Collections.Generic.List[string]]::new()
if (-not (Test-Path -LiteralPath $DllPath)) {
  $Bad.Add("x64 RusticlOpenCL.dll not found: $DllPath")
  $Bad.Add('  build it first: pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64')
}
if (-not (Test-Path -LiteralPath $ProbePath)) {
  $Bad.Add("clprobe.exe not found: $ProbePath")
  $Bad.Add('  build it first: pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64')
}
if ($Bad.Count -gt 0) {
  foreach ($b in $Bad) { Write-Host $b }
  Write-Host 'OPENCL-SELFTEST: FAIL'
  exit 1
}

$DllSize = (Get-Item -LiteralPath $DllPath).Length
Write-Host ('  size   {0} bytes' -f $DllSize)

# 只在本进程内设；run 函数结束时还原，调用方的环境不变
$SavedEnable = $env:RUSTICL_ENABLE
$env:RUSTICL_ENABLE = 'llvmpipe'

# 跑一次 clprobe：输出原样打印并收集行，连进程退出码一起返回
function Invoke-Probe([string[]]$ProbeArgs) {
  # 先整段收下来再打印，免得管道的缓冲把输出的先后顺序弄乱；两处都靠这一个列表
  # 本函数内放宽错误处理：native 程序的 stderr 经 2>&1 会变成错误记录，脚本级的 Stop 会把它当成终止错误
  $ErrorActionPreference = 'Continue'
  $out = & $ProbePath @ProbeArgs 2>&1
  $code = $LASTEXITCODE
  $lines = [Collections.Generic.List[string]]::new()
  # 程序什么都不打印时 $out 是 $null，foreach 语句对 $null 的行为随版本不同，显式挡掉
  if ($null -ne $out) {
    foreach ($item in $out) {
      $s = "$item"
      Write-Host $s
      $lines.Add($s)
    }
  }
  return [pscustomobject]@{ ExitCode = $code; Lines = $lines }
}

# 取最后一行非空输出里的 RESULT 字段；找不到返回 $null
function Get-Result([Collections.Generic.List[string]]$Lines) {
  for ($i = $Lines.Count - 1; $i -ge 0; $i--) {
    $line = $Lines[$i].Trim()
    if (-not $line) { continue }
    if ($line -match '^RESULT pass=(\d+) fail=(\d+) exit=(\d+)$') {
      return [pscustomobject]@{
        Line  = $line
        Pass  = [int]$Matches[1]
        Fail  = [int]$Matches[2]
        Exit  = [int]$Matches[3]
      }
    }
    # 末尾是别的行：说明 clprobe 没走到末行 RESULT，不再往上找
    return $null
  }
  return $null
}

# clprobe 在本机会偶尔一个字节都不打印、退出码仍是 0：实测 60 次里有 17 次，两批各 30 次分别是 10 次与 7 次，
# 成簇出现，最长连续 3 次，与 LP_NUM_THREADS 无关。那些次数是在 clprobe 还用 CRT 缺省全缓冲时测的：
# 进程被别的模块以 ExitProcess/TerminateProcess 结束时缓冲里的行全部丢失，看不出停在哪一步。
# clprobe 现在关掉了标准输出的缓冲，没打出 RESULT 的那次会留下它走到的最后一行，这里一并打印。
# 判据只看末行 RESULT，所以没打出 RESULT 的那次重跑；六次都打不出才算失败，失败时把每次的退出码一起打印。
$MaxAttempts = 6
$Attempts = 0
$AttemptExits = [Collections.Generic.List[int]]::new()
$Verdict = 'FAIL'
$Why = 'not run'
$R = $null
try {
  Write-Host ''
  Write-Host '== icd mode (criterion): RUSTICL_ENABLE=llvmpipe, clprobe -icd <dll>'
  Write-Host ('   $env:RUSTICL_ENABLE={0}' -f $env:RUSTICL_ENABLE)
  while (-not $R -and $Attempts -lt $MaxAttempts) {
    $Attempts++
    if ($Attempts -gt 1) {
      Write-Host ('   attempt {0}/{1}: previous attempt printed no RESULT line' -f $Attempts, $MaxAttempts)
    }
    $IcdRun = Invoke-Probe @('-icd', $DllPath)
    $AttemptExits.Add($IcdRun.ExitCode)
    $R = Get-Result $IcdRun.Lines
    if (-not $R) {
      $Note = if ($IcdRun.Lines.Count -eq 0) { 'no output at all' } else { 'last line is not RESULT: ' + $IcdRun.Lines[$IcdRun.Lines.Count - 1] }
      Write-Host ('   no RESULT line: {0}, clprobe exit={1}' -f $Note, $IcdRun.ExitCode)
    }
  }

  if (-not $R) {
    $Why = ('no RESULT line in {0} attempts' -f $Attempts)
    Write-Host ('   attempt exit codes: {0}' -f ($AttemptExits -join ', '))
    Write-Host ('   check: {0}' -f $Why)
  }
  else {
    Write-Host ('   RESULT line: {0}' -f $R.Line)
    Write-Host ('   check: fail={0} exit={1} clprobe exit={2}, attempt {3}/{4}' -f $R.Fail, $R.Exit, $IcdRun.ExitCode, $Attempts, $MaxAttempts)
    if ($R.Fail -eq 0 -and $R.Exit -eq 0) {
      $Verdict = 'PASS'
      $Why = 'fail=0 exit=0'
    }
    else {
      $Why = ('fail={0} exit={1}' -f $R.Fail, $R.Exit)
    }
  }

  # -loader 只记录：系统 OpenCL.dll 是否认 OCL_ICD_FILENAMES 未确认，可能列不出 rusticl
  if (-not $SkipLoader) {
    Write-Host ''
    Write-Host '== loader mode (record only, not a criterion): clprobe -loader'
    $LoaderRun = Invoke-Probe @('-loader')
    $LR = Get-Result $LoaderRun.Lines
    if ($LR) {
      Write-Host ('   RESULT line: {0} (clprobe exit={1})' -f $LR.Line, $LoaderRun.ExitCode)
    }
    elseif ($LoaderRun.Lines.Count -eq 0) {
      Write-Host ("   no output at all (clprobe exit={0})" -f $LoaderRun.ExitCode)
    }
    else {
      Write-Host ("   no RESULT line in loader output (clprobe exit={0})" -f $LoaderRun.ExitCode)
    }
  }
}
finally {
  $env:RUSTICL_ENABLE = $SavedEnable
}

Write-Host ''
# 末行必须是判定行，所以 reason 行放在判定行之前
if ($Verdict -ne 'PASS') { Write-Host ('   reason: {0}' -f $Why) }
Write-Host ('OPENCL-SELFTEST: {0}' -f $Verdict)
if ($Verdict -ne 'PASS') { exit 1 }
exit 0
