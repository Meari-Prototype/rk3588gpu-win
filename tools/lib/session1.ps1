# session1.ps1：板上脚本经一次性 Interactive 计划任务在会话 1 运行时用的令牌（计划任务的 principal）。
#   tools\board\ 下的脚本各自单独复制上开发板（包根、C:\rock5t\tmp\ 下的工作目录），找不到本文件时也要能运行，
#   所以不点源本文件：每份脚本在 "# >>> session1-principal" 与 "# <<< session1-principal" 两行之间嵌一份下面那段的
#   原文。tools\test\cases\tools\11-session1-t490.ps1 的 "session 1 principal" 几项核对各份副本与本文件逐字相同，并报出
#   tools\board\ 下不经 New-Session1Principal、又没写 -RunLevel 的计划任务 principal。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT
#
#   用法：
#     $principal = New-Session1Principal -UserId $user
#     $principal = New-Session1Principal -UserId $user -Limited -Reason '<为何要受限令牌>'
#
#   改这一段时同时改所有副本：tools\board\ 下含 "# >>> session1-principal" 的脚本。

# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
