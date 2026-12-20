# 在开发板上按 MD5 参照解码一组一致性码流。
# 目录里每份码流旁有同名的参照文件，至少一种：<码流>.md5 是逐帧清单，交给探针的 -md5；<码流>.md5all 一行是
# 整段摘要，交给 -md5all。另有 <码流>.frames（一行整数）时，核对探针 CONF 行 frames= 左边的输出帧数等于它。
# 用解码探针逐份解码，原样打印探针的 CONF 行，末行打印这一组的份数与通过数：<Tag> streams=<n> pass=<p> fail=<f>。
# 一份算通过，只认它最后一条 CONF 行的 result=pass。以下情形这一份记失败，并补一条 CONF 行写明原因：
# 两种参照都没有、超时、探针没有打印 CONF 行（崩溃或参数被拒）、探针判 pass 而输出帧数与 .frames 不同。
# 用法：pwsh -NoProfile -File vconf-md5.ps1 -Probe <vdecprobe.exe> -Dir <码流目录> -Codec vp9 -Tag VP9-RESIZE
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param(
  [Parameter(Mandatory)][string]$Probe,
  [Parameter(Mandatory)][string]$Dir,
  [Parameter(Mandatory)][ValidateSet('vp9', 'av1', 'h264', 'hevc')][string]$Codec,
  [Parameter(Mandatory)][string]$Tag,
  # 单份码流的上限。最长的一份是 1920×1080、30 帧，在开发板上解码只要几秒。
  [int]$TimeoutSec = 120
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $Probe)) { "$Tag FAIL no probe $Probe"; exit 2 }
if (-not (Test-Path -LiteralPath $Dir)) { "$Tag FAIL no directory $Dir"; exit 2 }

$exts = @('.webm', '.ivf', '.obu', '.mkv', '.h264', '.264', '.jsv', '.avc', '.bit', '.bin', '.hevc', '.265')
$files = @(Get-ChildItem -LiteralPath $Dir -File | Where-Object { $exts -contains $_.Extension.ToLowerInvariant() } | Sort-Object Name)
# 探针的输出写在码流目录下的 _out 子目录，留在板上供事后查看，不与码流混在一起。
$outDir = Join-Path $Dir '_out'
New-Item -ItemType Directory -Force $outDir | Out-Null

$pass = 0
$fail = 0
foreach ($f in $files) {
  $md5 = $f.FullName + '.md5'
  $md5all = $f.FullName + '.md5all'
  $argv = @("-$Codec", '-file', "`"$($f.FullName)`"")
  if (Test-Path -LiteralPath $md5) { $argv += @('-md5', "`"$md5`"") }
  if (Test-Path -LiteralPath $md5all) { $argv += @('-md5all', (Get-Content -LiteralPath $md5all -TotalCount 1).Trim()) }
  if ($argv.Count -eq 3) {
    "CONF $($f.Name) codec=$Codec result=error reason=no-md5-or-md5all"
    $fail++
    continue
  }
  $out = Join-Path $outDir ($f.Name + '.txt')
  $err = Join-Path $outDir ($f.Name + '.err.txt')
  $p = Start-Process -FilePath $Probe -ArgumentList $argv -NoNewWindow -PassThru `
    -RedirectStandardOutput $out -RedirectStandardError $err
  if (-not $p.WaitForExit($TimeoutSec * 1000)) {
    try { $p.Kill() } catch { }
    "CONF $($f.Name) codec=$Codec result=timeout reason=no-exit-in-${TimeoutSec}s"
    $fail++
    continue
  }
  # 带超时的等待返回后退出码可能还没填好，再无超时地等一次。
  $p.WaitForExit()
  $conf = @(Get-Content -LiteralPath $out | Where-Object { $_ -like 'CONF *' })
  if ($conf.Count -eq 0) {
    $last = @(Get-Content -LiteralPath $out, $err -ErrorAction SilentlyContinue | Where-Object { $_.Trim() } | Select-Object -Last 1)
    "CONF $($f.Name) codec=$Codec result=crash reason=no-conf-line probe-exit=$($p.ExitCode) last=$($last -join '')"
    $fail++
    continue
  }
  $conf | ForEach-Object { $_ }
  # 帧数只在探针判 pass 时再核：探针已判失败的一份，CONF 行里已有帧数与原因。
  $framesFile = $f.FullName + '.frames'
  if (($conf[-1] -match ' result=pass( |$)') -and (Test-Path -LiteralPath $framesFile)) {
    $want = (Get-Content -LiteralPath $framesFile -TotalCount 1).Trim()
    $got = if ($conf[-1] -match ' frames=([0-9]+)/') { $Matches[1] } else { '-' }
    if ($got -ne $want) {
      "CONF $($f.Name) codec=$Codec result=fail reason=frames-$got-expected-$want"
      $fail++
      continue
    }
  }
  if ($conf[-1] -match ' result=pass( |$)') { $pass++ } else { $fail++ }
}
"$Tag streams=$($files.Count) pass=$pass fail=$fail"
