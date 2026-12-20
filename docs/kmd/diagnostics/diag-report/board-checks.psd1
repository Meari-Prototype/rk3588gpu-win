# 诊断报告的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”与“判据”两节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-DIAG-DREP'
  Title   = 'Diagnostic report: each trace session opened on the two providers is one Query with empty sets, and the stop device count line agrees'
  Minutes = 2
  # 只开关跟踪会话、重启 GPU 设备，不建窗口；两次设备重启桌面各黑一次（P0 允许）。
  Visible = 'none'
  Slices  = @(
    # testing.md“开发板测试”第 2～5 步：
    #   fresh：先重启一次 GPU 设备，计数从这次设备启动算起（同一批里别的切片开过会话时也不混进来）。
    #   sessions：两个诊断 provider（Notifications 与 Progressions）各用 logman 开一次跟踪会话、停 10 s 后关掉；
    #     DIAGREP opened <n> 写成功打开的会话数，作计数行 query 的期望值。
    #   stop：再重启一次 GPU 设备，停止设备时写 diag report counts 一行（被调过才写）。
    # 判据：两个类别各有一行 query，出参都是 0；没有 control 与 rejected 行；计数行的 query 等于打开的会话数，
    # control、两个 enabled_* 与三个 rejected_* 都是 0。
    @{
      Name    = 'counts'
      Seconds = 90
      Why     = 'diagnostic: the count line is written only when the device stops, so the slice restarts the GPU device before the sessions (to start the count from zero) and after them (to write the line), about 20 s each; two logman sessions of 10 s each; budget 90 s.'
      Steps   = @(
        @{ Name = 'fresh'; Action = 'restart-gpu' }
        @{ Name = 'sessions'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
           Capture = @{ Name = 'opened'; Pattern = '^DIAGREP opened (?<value>\d+)$' }
           Args = @('-NoProfile', '-Command', @'
$n = 0
foreach ($g in '{8d8551e7-55df-4f9e-b8cc-c6ee1653f004}', '{8d8551e8-55df-4f9e-b8cc-c6ee1653f004}') {
  $o = & logman start diagrep -p $g -o C:\rock5t\tmp\diagrep.etl -ets 2>&1; $c = $LASTEXITCODE
  'DIAGREP start ' + $g + ' exit=' + $c + ' ' + (($o | ForEach-Object { "$_".Trim() } | Where-Object { $_ }) -join ' / ')
  if ($c -eq 0) { $n++; Start-Sleep -Seconds 10 }
  $o = & logman stop diagrep -ets 2>&1
  'DIAGREP stop ' + $g + ' exit=' + $LASTEXITCODE
}
'DIAGREP opened ' + $n
'@) }
        @{ Name = 'stop'; Action = 'restart-gpu' }
      )
      Extract = @(
        @{ Name = 'counts'; From = 'stop:klog'
           Pattern = 'diag: [^:]+: diag report counts: query=(?<q>\d+) control=(?<c>\d+) enabled_notifications=(?<en>\d+) enabled_progressions=(?<ep>\d+) rejected_pointer=(?<rp>\d+) rejected_category=(?<rc>\d+) rejected_subset=(?<rs>\d+)' }
      )
      Checks  = @(
        @{ Id = 'opened'; Kind = 'value'; Value = '{opened}'; Equals = 2
           Source = 'testing.md steps 2 and 4: one trace session on each of the two diagnostic providers (Notifications and Progressions)' }
        @{ Id = 'query1'; From = 'sessions:klog'; Kind = 'match'; Pattern = 'I diag report: query category 0x1 -> noninvasive 0x0 invasive 0x0' }
        @{ Id = 'query2'; From = 'sessions:klog'; Kind = 'match'; Pattern = 'I diag report: query category 0x2 -> noninvasive 0x0 invasive 0x0' }
        @{ Id = 'nocontrol'; From = 'sessions:klog'; Kind = 'absent'; Pattern = 'diag report: control' }
        @{ Id = 'norejected'; From = 'sessions:klog'; Kind = 'absent'; Pattern = 'diag report: (query|control) rejected' }
        @{ Id = 'count.query'; ForEach = 'counts'; Kind = 'value'; Value = '{q}'; Equals = '{opened}' }
        @{ Id = 'count.control'; ForEach = 'counts'; Kind = 'value'; Value = '{c}+{en}+{ep}'; Equals = 0 }
        @{ Id = 'count.rejected'; ForEach = 'counts'; Kind = 'value'; Value = '{rp}+{rc}+{rs}'; Equals = 0 }
        @{ Id = 'sessions'; From = 'sessions'; Kind = 'info'; Pattern = '^DIAGREP (start|stop) ' }
      )
    }
  )
}
