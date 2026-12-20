# etw-capture.ps1：板上采集 D3D 用户态驱动的分配日志（ETW），采集完把 etl 拷到电脑上解。
# 开三种会话，全部是临时会话：logman 的 -ets 不落系统设置、脚本结束就停；WPR 用 -filemode 录到文件，
# 退出前 -cancel 兜底。不装 manifest、不写注册表、不改开机采集，也不 ssh、不下载。
#   1. 分配日志：logman 直接开 {a688ee40-d8d9-4736-b6f9-6b74935ba3b1}（关键字 0x1、级别 5）。
#      系统没装这个 provider 的 manifest，板上只能采，解码在电脑上做（tools\etw-umd-decode.ps1）。
#   2. DxgKrnl 的 DriverEvents（0x400）：只为让驱动收到一遍 ddi: ControlEtwLogging，核对内核日志那两行。
#      内置的 WPR GPU 档不含这个关键字，所以单独开一个 logman 会话。
#   3. 自定义 WPR 档 umdlog.wprp：logman 不发 CAPTURE_STATE，rundown（事件 2）只能靠 WPR 触发。
# 用法（管理员 pwsh 7；ssh 登录的 meari 已是管理员会话）：
#   pwsh -NoProfile -File C:\rock5t\gpu\tools\board\etw-capture.ps1 [-Seconds 20] [-WprSeconds 5]
#       [-Out C:\rock5t\tmp\etw] [-SkipUmd] [-SkipDxgk] [-SkipWpr] [-Profile <wprp 路径>]
# 采集期间脚本停下等待，屏幕上提示之后去跑测试程序（例如 d3d11probe 的一项绘制）；rundown 由脚本随后起 WPR 做。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding()]
param(
    [string]$Out = 'C:\rock5t\tmp\etw',
    # logman 会话开着的时间：这段时间里跑测试程序，事件才采得到
    [int]$Seconds = 20,
    # WPR 只采 rundown 那一批事件 2，几秒够
    [int]$WprSeconds = 5,
    [string]$Profile = (Join-Path $PSScriptRoot 'umdlog.wprp'),
    [switch]$SkipUmd,
    [switch]$SkipDxgk,
    [switch]$SkipWpr
)
$ErrorActionPreference = 'Stop'

$UmdGuid = 'a688ee40-d8d9-4736-b6f9-6b74935ba3b1'
$UmdSession = 'rks12umd'
$DxgkSession = 'rks12dxgk'

# 用法错误写到 stderr、退出码 2：Write-Error 在 Stop 下会抛终止错误，退出码就变成 1 了
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { [Console]::Error.WriteLine('run from an elevated pwsh 7: logman -ets and wpr need administrator'); exit 2 }
if ($Seconds -lt 1 -or $WprSeconds -lt 1) { [Console]::Error.WriteLine("-Seconds and -WprSeconds must be >= 1 (got $Seconds, $WprSeconds)"); exit 2 }
foreach ($t in @('logman.exe', 'wpr.exe')) {
    if (-not (Get-Command $t -ErrorAction SilentlyContinue)) { [Console]::Error.WriteLine("$t not found: this script needs the in-box ETW tools"); exit 2 }
}
if (-not $SkipWpr -and -not (Test-Path -LiteralPath $Profile)) { [Console]::Error.WriteLine("WPR profile not found: $Profile"); exit 2 }

New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Summary = Join-Path $Out ('etw-capture-{0}.txt' -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
$Fail = 0
function Say([string]$s) { $s; Add-Content -LiteralPath $Summary -Value $s -Encoding utf8NoBOM }
# 外部工具的结果：退出码与一行合并的输出。logman/wpr 的失败只在退出码和提示文字里，不抛异常
function Invoke-Exe([string]$Exe, [string[]]$ArgList) {
    $o = & $Exe @ArgList 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ }
    [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($o -join ' | ') }
}
# 会话名按名字停：上一轮被强行中断时会话还开着，logman start 会直接报"已存在"
function Stop-Session([string]$Name) { [void](Invoke-Exe 'logman' @('stop', $Name, '-ets')) }
function Get-EtlLine([string]$Path) {
    if (Test-Path -LiteralPath $Path) {
        "{0} ({1} bytes)" -f (Split-Path $Path -Leaf), (Get-Item -LiteralPath $Path).Length
    } else { "{0} (missing)" -f (Split-Path $Path -Leaf) }
}

Say "etw-capture start $(Get-Date -Format s)"
Say "  out $Out, logman window $Seconds s, wpr window $WprSeconds s"
Say "  provider $UmdGuid Microsoft-Windows-D3DUmdLogging, keyword 0x1, level 5"
Say "  sessions $UmdSession (umd), $DxgkSession (dxgkrnl 0x400), wpr profile $Profile"

Stop-Session $UmdSession
Stop-Session $DxgkSession
[void](Invoke-Exe 'wpr' @('-cancel'))

$Etls = [Collections.Generic.List[string]]::new()
$Started = [Collections.Generic.List[string]]::new()
try {
    # ---- 1. 分配日志 ----
    if (-not $SkipUmd) {
        $etl = Join-Path $Out 'umd.etl'
        Remove-Item -LiteralPath $etl -ErrorAction SilentlyContinue
        $r = Invoke-Exe 'logman' @('start', $UmdSession, '-p', "{$UmdGuid}", '0x1', '5', '-o', $etl, '-ets')
        if ($r.Code -ne 0) { $Fail++; Say "FAIL: logman start $UmdSession exit $($r.Code) $($r.Text)" }
        else { $Started.Add($UmdSession); Say "  $UmdSession started ($(Split-Path $etl -Leaf))" }
    }

    # ---- 2. DxgKrnl 的 DriverEvents ----
    if (-not $SkipDxgk) {
        $etl = Join-Path $Out 'dxgk.etl'
        Remove-Item -LiteralPath $etl -ErrorAction SilentlyContinue
        $r = Invoke-Exe 'logman' @('start', $DxgkSession, '-p', 'Microsoft-Windows-DxgKrnl', '0x400', '4', '-o', $etl, '-ets')
        if ($r.Code -ne 0) { $Fail++; Say "FAIL: logman start $DxgkSession exit $($r.Code) $($r.Text)" }
        else { $Started.Add($DxgkSession); Say "  $DxgkSession started ($(Split-Path $etl -Leaf))" }
    }

    # 两个 logman 会话同时在跑，共用一个等待窗口
    if ($Started.Count -gt 0) {
        Say "  now run the test program (for example d3d11probe with one draw), $Seconds s window"
        Start-Sleep -Seconds $Seconds
        foreach ($n in $Started) {
            $r = Invoke-Exe 'logman' @('stop', $n, '-ets')
            if ($r.Code -ne 0) { $Fail++; Say "FAIL: logman stop $n exit $($r.Code) $($r.Text)" } else { Say "  $n stopped" }
        }
        $Started.Clear()
        foreach ($n in @('umd.etl', 'dxgk.etl')) {
            $p = Join-Path $Out $n
            if (Test-Path -LiteralPath $p) { $Etls.Add($p) }
            Say "  $(Get-EtlLine $p)"
        }
    }

    # ---- 3. 自定义 WPR 档的 rundown ----
    # 放在 logman 之后：rundown 报的是"此刻还活着的映射"，先停掉会话才能让两段 trace 分开对账。
    # 这时测试程序多半已退出，它的映射不进 rundown；判据看全部进程，常驻进程（dwm 等）的映射在里面。
    if (-not $SkipWpr) {
        $etl = Join-Path $Out 'umdrundown.etl'
        Remove-Item -LiteralPath $etl -ErrorAction SilentlyContinue
        $r = Invoke-Exe 'wpr' @('-start', $Profile, '-filemode')
        if ($r.Code -ne 0) { $Fail++; Say "FAIL: wpr -start exit $($r.Code) $($r.Text)" }
        else {
            Say "  wpr started with $(Split-Path $Profile -Leaf); CAPTURE_STATE goes out at start (rundown)"
            Start-Sleep -Seconds $WprSeconds
            $r = Invoke-Exe 'wpr' @('-stop', $etl)
            if ($r.Code -ne 0) { $Fail++; Say "FAIL: wpr -stop exit $($r.Code) $($r.Text)" }
            else { Say "  wpr stopped" }
            if (Test-Path -LiteralPath $etl) { $Etls.Add($etl) }
            Say "  $(Get-EtlLine $etl)"
        }
    }
} finally {
    # 出错或 Ctrl+C 时也要把会话停掉：留着临时会话会让下一次 start 失败，也会一直写盘
    foreach ($n in @($UmdSession, $DxgkSession)) { Stop-Session $n }
    [void](Invoke-Exe 'wpr' @('-cancel'))
}

Say '--- collected files'
foreach ($p in $Etls) { Say "  $($p) $((Get-Item -LiteralPath $p).Length) bytes" }
if ($Etls.Count -eq 0) { Say '  none' }
Say '--- next: copy the .etl files to the PC and decode'
Say '  pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umd.etl -Report umd.txt'
Say '  pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umdrundown.etl -Report umdrundown.txt'
Say "RESULT: fail=$Fail files=$($Etls.Count) summary=$Summary"
if ($Fail -gt 0) { exit 1 }
exit 0
