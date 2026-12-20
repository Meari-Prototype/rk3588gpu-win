# 诊断工具的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明与判据汇总表在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'TST-HLP-DIAG'
  Title   = 'gpudiag disp prints its full output after a flip was refused, with the reject count up by one'
  Minutes = 2
  # 切片不建窗口、不画画面：console 一步只让任务栏按原样重画一次，被拒的那一笔翻转让屏幕多停留在上一帧一次。
  Visible = 'none'
  Paths   = @('tools/gpudiag.ps1')
  Slices  = @(
    # 翻转拒绝时 gpudiag disp 的完整输出（testing.md 验证记录里还没有验证的一项）。
    #   arm：先读一次 gpudiag disp（行数与各 scan 行的 reject 计数之和），再用 gpudiag flipreject 1 经 Escape 0xE0F 设定拒绝注入：
    #     下一笔翻转在入口按"段号不是 2"拒绝一次（不必重启 GPU 设备，只注入一次）。
    #   nudge：会话 1 里对任务栏窗口按原样重画几次（RedrawWindow），让桌面合成器交出翻转；内容不变，屏幕上看不出差别。
    #   read：每 2 s 读一次 gpudiag disp，直到 reject 计数大于 arm 读到的值或到 70 s（任务栏时钟每分钟也会交一次翻转），
    #     再原样打印这一次的完整输出与它的行数。
    #   clear（切片结束时必跑）：gpudiag flipreject 0，注入没有被用掉时关掉它。
    # 判据：注入设上了；reject 计数恰好多 1（只注入一次）；拒绝之后的完整输出与拒绝之前行数相同、有 disp: OK、没有
    # ERROR 行、退出码 0；内核日志有设定注入的一行，没有超时恢复。期望的行数由同一次运行在拒绝之前的读数推出。
    @{
      Name    = 'flip-reject-disp'
      Seconds = 120
      Why     = 'fault injection: gpudiag flipreject 1 arms the FlipRejectOnce test switch through escape 0xE0F (no GPU device restart); the read step polls gpudiag disp every 2 s for at most 70 s until the refused flip is counted (each gpudiag call starts a pwsh child, about 1 s); about 30 s when the shell redraw produces a flip at once, budget 120 s.'
      Steps   = @(
        @{ Name = 'arm'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60; KernelLog = $true
           Capture = @(
             @{ Name = 'before_lines'; Pattern = '^FLIPREJ before lines=(?<value>\d+) ' }
             @{ Name = 'before_reject'; Pattern = '^FLIPREJ before lines=\d+ reject=(?<value>\d+) ' }
           )
           Args = @('-NoProfile', '-Command', @'
$pw = 'C:\Program Files\PowerShell\7\pwsh.exe'
$o = @(& $pw -NoProfile -File '{pkg}\gpudiag.ps1' disp); $c = $LASTEXITCODE
$v = @($o | ForEach-Object { if ($_ -match '^\s+scan\s+addr form .* flip \d+ / reject (\d+)') { [uint64]$Matches[1] } })
$r = if ($v.Count) { ($v | Measure-Object -Sum).Sum } else { 'none' }
$k = 0; foreach ($l in $o) { if ("$l".StartsWith('--- driver log')) { break }; $k++ }
'FLIPREJ before lines=' + $k + ' reject=' + $r + ' exit=' + $c
& $pw -NoProfile -File '{pkg}\gpudiag.ps1' flipreject 1
'@) }
        @{ Name = 'nudge'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command', @'
Add-Type -Namespace Rk -Name U -MemberDefinition @"
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string n);
[DllImport("user32.dll")] public static extern bool RedrawWindow(IntPtr h, IntPtr r, IntPtr g, uint f);
"@
$h = [Rk.U]::FindWindow('Shell_TrayWnd', $null)
$n = 0
for ($i = 0; $i -lt 6; $i++) { if ($h -ne [IntPtr]::Zero -and [Rk.U]::RedrawWindow($h, [IntPtr]::Zero, [IntPtr]::Zero, 0x0585)) { $n++ }; Start-Sleep -Seconds 1 }
'NUDGE tray=0x{0:X} redraws={1}' -f $h.ToInt64(), $n
'@) }
        @{ Name = 'read'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150; KernelLog = $true
           Capture = @(
             @{ Name = 'after_lines'; Pattern = '^FLIPREJ after lines=(?<value>\d+) ' }
             @{ Name = 'after_reject'; Pattern = '^FLIPREJ after lines=\d+ reject=(?<value>\d+) ' }
           )
           Args = @('-NoProfile', '-Command', @'
$pw = 'C:\Program Files\PowerShell\7\pwsh.exe'
$t0 = [Diagnostics.Stopwatch]::StartNew(); $r = 'none'
do {
  $o = @(& $pw -NoProfile -File '{pkg}\gpudiag.ps1' disp); $c = $LASTEXITCODE
  $v = @($o | ForEach-Object { if ($_ -match '^\s+scan\s+addr form .* flip \d+ / reject (\d+)') { [uint64]$Matches[1] } })
  $r = if ($v.Count) { [uint64]($v | Measure-Object -Sum).Sum } else { 'none' }
  if ($r -ne 'none' -and $r -gt [uint64]'{before_reject}') { break }
  Start-Sleep -Seconds 2
} while ($t0.ElapsedMilliseconds -lt 70000)
$o
$k = 0; foreach ($l in $o) { if ("$l".StartsWith('--- driver log')) { break }; $k++ }
'FLIPREJ after lines=' + $k + ' reject=' + $r + ' exit=' + $c + ' waited_ms=' + $t0.ElapsedMilliseconds
'@) }
        @{ Name = 'clear'; Finally = $true; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'flipreject', '0') }
      )
      Checks  = @(
        @{ Id = 'before'; From = 'arm'; Kind = 'match'; Pattern = '^FLIPREJ before lines=\d+ reject=\d+ exit=0$' }
        @{ Id = 'armed'; From = 'arm'; Kind = 'match'; Pattern = '^flipreject: set 1, applied 1; armed, the next flip is injected' }
        @{ Id = 'refused'; Kind = 'value'; Value = '{after_reject}-{before_reject}'; Equals = 1 }
        @{ Id = 'after'; From = 'read'; Kind = 'match'; Pattern = '^FLIPREJ after lines=\d+ reject=\d+ exit=0 ' }
        @{ Id = 'complete'; Kind = 'value'; Value = '{after_lines}'; Equals = '{before_lines}' }
        @{ Id = 'dispok'; From = 'read'; Kind = 'match'; Pattern = '^disp: OK' }
        @{ Id = 'noerror'; From = 'read'; Kind = 'absent'; Pattern = '^ERROR: ' }
        @{ Id = 'scan'; From = 'read'; Kind = 'info'; Pattern = '^\s+scan\s+addr form ' }
        @{ Id = 'nudge'; From = 'nudge'; Kind = 'info'; Pattern = '^NUDGE ' }
        @{ Id = 'setlog'; From = 'arm:klog'; Kind = 'match'; Pattern = 'disp: FlipRejectOnce \d+ -> 1 \(set by escape 0xE0F' }
        @{ Id = 'notdr'; From = 'read:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
      )
    }
  )
}
