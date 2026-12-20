# fake-vdecprobe.ps1：自测用的假 vdecprobe。run-vconf.ps1 的 -Exe 给 .ps1 时用 pwsh -NoProfile -File 启动它。
# 它按 -file 的文件名里的记号行动：正常的 CONF 与 CONF-SCAN 行、多行、段名不符、不写结果行就退出、
# 以崩溃码退出、睡过超时。行形照 docs/video/testing/conformance/reference.md 的「CONF 行」「CONF-SCAN 行」两节与开发板实测，
# reason 一栏用来核对"原因含空格、逗号与等号"时原样写进结果文件。
# 收到的参数写在第一行（ARGS: …，含空格的参数加双引号）：运行脚本拼参数的方式可以逐字核对。
# 三个正常行（ok、parser、unsup）与 bad 一行是探针的原文；其余几种真程序造不出来。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-CONF
$argv = @($args | ForEach-Object { [string]$_ })
function Write-Std([string]$Text) { [Console]::Out.WriteLine($Text); [Console]::Out.Flush() }
function Quote-Arg([string]$Value) {
  if ($Value -match '\s') { return '"' + $Value + '"' }
  return $Value
}
Write-Std ("ARGS: " + (($argv | ForEach-Object { Quote-Arg $_ }) -join ' '))

# 两种方式：带 -scan 的是扫描，读 CONF-SCAN 行；不带的是解码，读 CONF 行。
$scan = $argv -ccontains '-scan'
$file = ''
for ($i = 0; $i -lt $argv.Count - 1; $i++) {
  if ($argv[$i] -ceq '-file') { $file = $argv[$i + 1] }
}
if (-not $file) {
  [Console]::Error.WriteLine("fake-vdecprobe: no -file argument, got: $($argv -join ' ')")
  Write-Std 'RESULT pass=0 fail=0 exit=64'
  exit 64
}
$fileName = [IO.Path]::GetFileName($file)
$segment = [IO.Path]::GetFileNameWithoutExtension($file)
$mark = ''
foreach ($m in @('othername', 'noline', 'parser', 'unsup', 'crash', 'twice', 'hang', 'bad', 'ok')) {
  if ($fileName.IndexOf($m, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $mark = $m; break }
}
if (-not $mark) {
  [Console]::Error.WriteLine("fake-vdecprobe: no mark in file name '$fileName', expected one of ok, bad, parser, unsup, crash, noline, hang, twice, othername")
  Write-Std 'RESULT pass=0 fail=0 exit=64'
  exit 64
}

# 两段固定的摘要，用来核对失败行的 md5 一栏与 reason 的原文（含逗号）。
$md5Got = 'a6b7c8d9e0f1a2b3c4d5e6f7a8b9c0d1'
$md5Want = 'b7c8d9e0f1a2b3c4d5e6f7a8b9c0d1e2'
$parserReason = 'slice_header=4338 at decode index 0 (parser code 5)'
$unsupReason = 'layout refused height=8440 (SIZE_MAX)'

switch ($mark) {
  'ok' {
    if ($scan) {
      Write-Std "CONF-SCAN $segment codec=hevc result=ok size=416x240 bitdepth=8 segments=1 decode=48 output=48 reason=-"
      Write-Std 'RESULT pass=1 fail=0 exit=0'
    } else {
      Write-Std "CONF $segment codec=hevc result=pass frames=48/48 first_bad=- md5=cd7e815eb47e8138fec2185d4de84304/cd7e815eb47e8138fec2185d4de84304 reason=-"
    }
    exit 0
  }
  'bad' {
    Write-Std "CONF $segment codec=h264 result=fail frames=10/10 first_bad=3 md5=$md5Got/$md5Want reason=frame 3: md5 mismatch, got $md5Got want $md5Want"
    exit 1
  }
  'parser' {
    if ($scan) {
      Write-Std "CONF-SCAN $segment codec=h264 result=parser size=- bitdepth=- segments=0 decode=0 output=0 reason=$parserReason"
    } else {
      Write-Std "CONF $segment codec=h264 result=parser frames=0/- first_bad=- md5=-/6ea31a214aadd8bdc8e7d37195d91c81 reason=$parserReason"
    }
    exit 0
  }
  'unsup' {
    if ($scan) {
      Write-Std "CONF-SCAN $segment codec=hevc result=unsupported size=1056x8440 bitdepth=8 segments=1 decode=0 output=10 reason=$unsupReason"
    } else {
      Write-Std "CONF $segment codec=hevc result=unsupported frames=0/- first_bad=- md5=-/- reason=$unsupReason"
    }
    exit 0
  }
  'crash' {
    # 访问冲突：真程序在建设备或提交作业时崩掉的退出码，一行结果都写不出。
    Write-Std "vdecprobe: $file"
    Write-Std "TEST $segment-init OK"
    exit 0xC0000005
  }
  'noline' {
    Write-Std 'Usage: vdecprobe <-h264|-hevc|-vp9|-av1> -file <file> [-md5 <list>] [-md5all <digest>]'
    Write-Std 'RESULT pass=0 fail=0 exit=64'
    exit 64
  }
  'hang' {
    # 假程序不比真程序快：睡过去，由运行脚本的超时回收。
    Start-Sleep -Seconds 60
    exit 0
  }
  'twice' {
    if ($scan) {
      Write-Std "CONF-SCAN $segment codec=vp9 result=parser size=- bitdepth=- segments=0 decode=0 output=0 reason=first line"
      Write-Std "CONF-SCAN $segment codec=vp9 result=ok size=320x240 bitdepth=8 segments=1 decode=4 output=4 reason=second line"
    } else {
      Write-Std "CONF $segment codec=hevc result=fail frames=48/48 first_bad=7 md5=$md5Got/$md5Want reason=first line"
      Write-Std "CONF $segment codec=hevc result=pass frames=48/48 first_bad=- md5=$md5Want/$md5Want reason=second line"
    }
    exit 0
  }
  'othername' {
    # 段名与文件名不符：这一行不属于这一次运行，运行脚本不取它。
    if ($scan) {
      Write-Std 'CONF-SCAN other-segment codec=hevc result=ok size=416x240 bitdepth=8 segments=1 decode=48 output=48 reason=-'
    } else {
      Write-Std "CONF other-segment codec=hevc result=pass frames=48/48 first_bad=- md5=-/- reason=-"
    }
    exit 0
  }
}
