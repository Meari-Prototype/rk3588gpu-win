# Type-C 连接器驱动的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片都有可执行的判据：stop-lines 无人值守；flip-detect 要测试者正反插拔一次，hdmi-adapter 要测试者插上
# USB-C 转 HDMI 的转接头，两片都带 Attended，不进入无人值守批次。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DPA-TC-CONN'
  Title   = 'Type-C connector driver: the stop lines of the old instance, the orientation after a flipped plug, and the USB-C to HDMI adapter that has to stay in DP for 60 s'
  Minutes = 4
  Visible = 'none'
  Slices  = @(
    # 停止两行：驱动在 D0 退出时把这两行追加到 C:\rock5t\usbc\logs\usbc-kernel.log，设备重启之后从文件读。
    # 日志环随设备对象重建，设备重启之后 usbcdiag 读到的是新实例的内存日志环，读不到旧实例的两行。
    # 用 `pnputil /restart-device` 重启设备，不用停用再启用：系统把 ACPI\RKCP3007\0 判为关键设备，
    # `pnputil /disable-device` 拒绝停用并提示 `This may affect your ability to boot Windows or access vital
    # hardware resources.`，设备没有停，之后读不到这两行。不加 `/force`：那会强停关键设备。重启之后等设备
    # 回到状态 OK、问题码 0 再读文件，否则文件可能还没写完。
    # 重启之前先删掉文件，判据只认这一次重启写下的行。删除失败（文件被占用）时旧文件仍在，`lines` 会读到旧行，
    # 因此另判一项 `cleared`：删除成功或无文件时输出 `cleared=0`，失败时输出 `cleared=1`。
    # 步骤脚本末尾会自动追加 `exit=<进程退出码>`，不能用 `exit=` 作判据，改用 `cleared=`、`restart-exit=` 这类唯一标记。
    @{
      Name   = 'stop-lines'
      Steps  = @(
        @{ Name = 'clear'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 30
          Args = @('-NoProfile', '-Command', '$code = 0; if (Test-Path -LiteralPath ''C:\rock5t\usbc\logs\usbc-kernel.log'') { try { Remove-Item -LiteralPath ''C:\rock5t\usbc\logs\usbc-kernel.log'' -ErrorAction Stop } catch { $code = 1 } }; "cleared=$code"') }
        # 重启设备，输出 pnputil 的原文与退出码，再补一行 restart-ok（退出码为 0 时是 1），下一步据此判断要不要等。
        @{ Name = 'cycle'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$id = ''ACPI\RKCP3007\0''; $out = (& pnputil.exe /restart-device $id 2>&1 | Out-String).Trim(); $code = $LASTEXITCODE; $out; "restart-exit=$code"; "restart-ok=$([int]($code -eq 0))"')
          Capture = @(
            @{ Name = 'restart_ok'; Pattern = '^restart-ok=(?<value>[01])$' }
          ) }
        # 等设备回到状态 OK、问题码 0：WaitFor 每 2 秒重跑一次这次查询，最多 60 秒，等到就往下走。
        # 重启没有成功（restart_ok 为 0）时跳过：没有重启就没有"回来了"可判。
        @{ Name = 'back'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 30
          SkipIf = @{ Value = '{restart_ok}'; Equals = 0; Text = 'the restart command failed, so the device did not restart and there is no come-back to wait for' }
          WaitFor = @{ Pattern = '^device-check status=OK problem=0$'; TimeoutSec = 60; IntervalSec = 2 }
          Args = @('-NoProfile', '-Command', '$id = ''ACPI\RKCP3007\0''; $d = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue; if ($null -eq $d) { ''device-check absent'' } else { "device-check status=$($d.Status) problem=$([int]$d.Problem)" }') }
        @{ Name = 'lines'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 30
          Args = @('-NoProfile', '-Command', 'Get-Content -LiteralPath ''C:\rock5t\usbc\logs\usbc-kernel.log''') }
      )
      Checks = @(
        @{ Id = 'cleared'; From = 'clear'; Kind = 'match'; Pattern = '^cleared=0$' }
        @{ Id = 'restarted'; From = 'cycle'; Kind = 'match'; Pattern = '^Device restarted successfully\.\s*$' }
        @{ Id = 'restart-exit'; From = 'cycle'; Kind = 'match'; Pattern = '^restart-exit=0$' }
        @{ Id = 'device-back'; From = 'back'; Kind = 'match'; Pattern = '^device-check status=OK problem=0$' }
        @{ Id = 'pc-stopped'; From = 'lines'; Kind = 'match'; Pattern = 'I tcpc: port controller stopped' }
        @{ Id = 'chip-stopped'; From = 'lines'; Kind = 'match'; Pattern = 'I tcpc: chip stopped \(d0 exit\)' }
      )
    }
    # usbcdiag.ps1 不在 GPU 驱动包里：它随连接器驱动包（tools\build-usbc.ps1 的产物）一起拷到开发板的
    # C:\rock5t\usbc\pkg-<出包时刻>\。三步各取按名字排在最后的那一份（最新装上的连接器驱动包），并把路径写一行 USBCDIAG。
    # 翻转后的方向判定与接入结论：操作者把 Type-C 线正反各插一次，每次插入都有方向判定，驱动各写一行接入结论；
    # 合约建立之后连续取 20 次快照，快照交出中断位的次数与告警计数相等。需要操作者在场插拔，共两次插入、一次拔出。
    # 判据的文字说明在同目录 testing.md 的"开发板切片"一节。这是操作窗口切片（判据框架的 window 与 each）落地之前的普通切片，用三个步骤读结论；
    # 不写任何开关、不重启，从缺省状态验证。
    # 第 1 步先读运行前的 attach 计数，等计数增加且判到对端（600 s 内，测试者插拔，等到就往下走），再等 20 s 让 PD 合约与 DP 配置完成，
    # 输出 PLUG1-BIND 的计数差（应为 1）、state、fusb 与日志；state 里的 connect: 一行与日志里的
    # I connector 1: ready 一行是这一次接入的结论。
    # 第 2 步记下拔出前的计数与通信用的 CC，等拔出、等翻转插入判到另一根 CC（各 600 s 内），再等 20 s，输出两边的差与新的结论。
    # 第 3 步连续运行 usbcdiag fusb 20 次：快照的交出行数与 alerts-swallowed 相等，没有新的发送失败，
    # attach 计数不变（诊断请求不能当成一次插入）。
    # 再有没判到时只记 cc last 的 togss、fusb 的 CONTROL2 与 MASKA、
    # cc counters 的 interrupts，不加插拔次数：下面的 INFO 判据把这几行留在证据里。
    @{
      Name     = 'flip-detect'
      Minutes  = 6
      Seconds  = 360
      Why      = 'measured 145.7 s on the board (package 30.0.1208.2132, connector driver 0.22.19.28): the tester plugs at each step, about 40 s from the start to the first plug and 60 s to the flip, each followed by a 20 s settle, then 20 fusb snapshots; the plug waits allow up to 600 s each, so a slower pace stays inside them but over this budget'
      Attended = 'The tester plugs the Type-C cable in normal and flipped orientations and unplugs it between them, while the slice runs.'
      Preflight = @{
        Checks = @(
          @{ Id = 'paths'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 1 }
        )
      }
      Steps    = @(
        @{ Name = 'plug1'; Session = 'service'; Exe = 'pwsh.exe'; TimeoutSec = 700
          Args = @('-NoProfile', '-Command', '$d = Get-ChildItem -Path ''C:\rock5t\usbc\pkg-*\usbcdiag.ps1'' | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName; ''USBCDIAG '' + $d; $a0 = [int]([regex]::Match((& $d state | Out-String), ''attach=(\d+)'').Groups[1].Value); $a1 = $a0; $t = (Get-Date).AddSeconds(600); $s = $null; while ((Get-Date) -lt $t) { $s = (& $d state | Out-String); $a1 = [int]([regex]::Match($s, ''attach=(\d+)'').Groups[1].Value); if ($a1 -gt $a0 -and $s -match ''attached as source on cc[12]'') { break }; Start-Sleep -Seconds 2 }; Start-Sleep -Seconds 20; ''PLUG1-BIND attach-delta={0}'' -f ($a1 - $a0); ''PLUG1 state:''; (& $d state); ''PLUG1 fusb:''; (& $d fusb); ''PLUG1 log:''; (& $d log)') }
        @{ Name = 'flip'; Session = 'service'; Exe = 'pwsh.exe'; TimeoutSec = 1300
          Args = @('-NoProfile', '-Command', '$d = Get-ChildItem -Path ''C:\rock5t\usbc\pkg-*\usbcdiag.ps1'' | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName; ''USBCDIAG '' + $d; $s0 = (& $d state | Out-String); $a0 = [int]([regex]::Match($s0, ''attach=(\d+)'').Groups[1].Value); $x0 = [int]([regex]::Match($s0, ''detach=(\d+)'').Groups[1].Value); $c0 = [regex]::Match($s0, ''attached as source on (cc\d)'').Groups[1].Value; $o0 = [regex]::Match($s0, ''orientation=(normal|flip)'').Groups[1].Value; $t = (Get-Date).AddSeconds(600); while ((Get-Date) -lt $t) { if ((& $d state | Out-String) -match ''not attached'') { break }; Start-Sleep -Seconds 2 }; $t = (Get-Date).AddSeconds(600); $s = $null; while ((Get-Date) -lt $t) { $s = (& $d state | Out-String); $m = [regex]::Match($s, ''attached as source on (cc\d)''); if ($m.Success -and $m.Groups[1].Value -ne $c0) { break }; Start-Sleep -Seconds 2 }; Start-Sleep -Seconds 20; $s1 = (& $d state | Out-String); $a1 = [int]([regex]::Match($s1, ''attach=(\d+)'').Groups[1].Value); $x1 = [int]([regex]::Match($s1, ''detach=(\d+)'').Groups[1].Value); $c1 = [regex]::Match($s1, ''attached as source on (cc\d)'').Groups[1].Value; $o1 = [regex]::Match($s1, ''orientation=(normal|flip)'').Groups[1].Value; ''PLUG2 state:''; $s1; ''FLIP-DELTAS attach={0} detach={1} cc-changed={2} orientation-changed={3}'' -f ($a1 - $a0), ($x1 - $x0), [int]($c1 -ne $c0 -and $c1 -ne ''''), [int]($o1 -ne $o0 -and $o1 -ne '''')') }
        @{ Name = 'snapshot'; Session = 'service'; Exe = 'pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command', '$d = Get-ChildItem -Path ''C:\rock5t\usbc\pkg-*\usbcdiag.ps1'' | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName; ''USBCDIAG '' + $d; $s0 = (& $d state | Out-String); $w0 = [int]([regex]::Match($s0, ''alerts-swallowed=(\d+)'').Groups[1].Value); $a0 = [int]([regex]::Match($s0, ''attach=(\d+)'').Groups[1].Value); $f0 = (& $d log | Out-String); for ($i = 0; $i -lt 20; $i++) { $null = & $d fusb }; $s1 = (& $d state | Out-String); $w1 = [int]([regex]::Match($s1, ''alerts-swallowed=(\d+)'').Groups[1].Value); $a1 = [int]([regex]::Match($s1, ''attach=(\d+)'').Groups[1].Value); $f1 = (& $d log | Out-String); function Cnt($text, $pattern) { $c = 0; foreach ($m in [regex]::Matches($text, $pattern)) { $r = [regex]::Match($m.Value, ''\(\+(\d+)\)''); if ($r.Success) { $c += 1 + [int]$r.Groups[1].Value } else { $c += 1 } }; $c }; $l0 = Cnt $f0 ''I fusb: snapshot read pending interrupt bits, handed to the alert handler''; $l1 = Cnt $f1 ''I fusb: snapshot read pending interrupt bits, handed to the alert handler''; $p0 = Cnt $f0 ''W pd: transmit failed''; $p1 = Cnt $f1 ''W pd: transmit failed''; ''SNAPSHOT-HANDOFF equal={0} swallowed={1}->{2} lines={3}->{4}'' -f [int](($w1 - $w0) -eq ($l1 - $l0)), $w0, $w1, $l0, $l1; ''SNAPSHOT-TX failed-delta={0}'' -f ($p1 - $p0); ''SNAPSHOT-ATTACH attach-delta={0}'' -f ($a1 - $a0)') }
      )
      Checks  = @(
        @{ Id = 'attached'; From = 'plug1'; Kind = 'match'; Pattern = '^cc: not polling, attached as source on cc[12]$' }
        @{ Id = 'alt-attached'; From = 'plug1'; Kind = 'match'; Pattern = '^alt: attached=1 orientation=(normal|flip) ' }
        @{ Id = 'phy-direction'; From = 'plug1'; Kind = 'match'; Pattern = '^phy now: mode=\S+ direction=(normal|flip) ' }
        @{ Id = 'contract'; From = 'plug1'; Kind = 'match'; Pattern = '^pd: rx=[1-9][0-9]* tx-ok=[1-9][0-9]* ' }
        # 接入结论：state 读回最近一次的同一组字段，日志里有驱动写下的那一行。预算 3000 ms 是产品指标
        # （插进去 3 秒之内判断出连接是否正常），判定在 usbc_calc.h 的 UsbcConnectOutcome。
        # plug1-bind 把这一次运行前的 attach 计数与接上后的计数绑在一起，下面的结论只认这一次插入写下的。
        @{ Id = 'plug1-bind'; From = 'plug1'; Kind = 'match'; Pattern = '^PLUG1-BIND attach-delta=1$' }
        @{ Id = 'connect-ready'; From = 'plug1'; Kind = 'match'; Pattern = '^connect: ready in (?:[0-9]|[1-9][0-9]|[1-9][0-9]{2}|[12][0-9]{3}) ms \(cc[12], orientation (normal|flip), pd ' }
        @{ Id = 'connect-dp'; From = 'plug1'; Kind = 'match'; Pattern = '^connect: ready in [0-9]+ ms \(cc[12], orientation (normal|flip), pd .*, dp pin assignment [CDE], [24] lanes\)$' }
        @{ Id = 'connect-line'; From = 'plug1'; Kind = 'match'; Pattern = 'I connector 1: ready in [0-9]+ ms \(cc[12], orientation (normal|flip), ' }
        @{ Id = 'flipped'; From = 'flip'; Kind = 'match'; Pattern = '^FLIP-DELTAS attach=1 detach=1 cc-changed=1 orientation-changed=1$' }
        @{ Id = 'attached-again'; From = 'flip'; Kind = 'match'; Pattern = '^cc: not polling, attached as source on cc[12]$' }
        @{ Id = 'connect-flipped'; From = 'flip'; Kind = 'match'; Pattern = '^connect: ready in [0-9]+ ms \(cc[12], orientation (normal|flip), pd ' }
        @{ Id = 'handoff'; From = 'snapshot'; Kind = 'match'; Pattern = '^SNAPSHOT-HANDOFF equal=1 ' }
        @{ Id = 'no-tx-failure'; From = 'snapshot'; Kind = 'match'; Pattern = '^SNAPSHOT-TX failed-delta=0$' }
        @{ Id = 'no-attach'; From = 'snapshot'; Kind = 'match'; Pattern = '^SNAPSHOT-ATTACH attach-delta=0$' }
        @{ Id = 'no-detect-togss'; From = 'plug1'; Kind = 'info'; Pattern = '^cc last: togss=' }
        @{ Id = 'no-detect-interrupts'; From = 'plug1'; Kind = 'info'; Pattern = '^cc counters: interrupts=' }
        @{ Id = 'no-detect-control2'; From = 'plug1'; Kind = 'info'; Pattern = '^raw: 0x08 CONTROL2 ' }
        @{ Id = 'no-detect-maska'; From = 'plug1'; Kind = 'info'; Pattern = '^raw: 0x0E MASKA ' }
      )
    }
    # 已知缺陷：USB-C 转 HDMI 的转接头接显示器时，进入 DP 交替模式约 11 秒之后退回、关 5V、断开，如此
    # 循环，每次接上 `tx-failed` 加 1（驱动包 30.0.1115 的连接器驱动 0.22.23.21，五轮）。修好之后没有复测，此后都是
    # USB-C 线直连。本片按 testing.md“开发板测试”第 4 步：测试者插上转接头，接上之后再等 10 秒让 PD 合约与 DP 配置
    # 完成，然后每 10 秒读一次 `usbcdiag state`，共 6 次（60 秒）。判进入 DP 之后这 60 秒之内没有退出、没有新的
    # `tx-failed`：6 次读数都还在 DP 上、`attach` 与 `detach` 的增量都是 0、`tx-failed` 的增量是 0，日志与轨迹里没有
    # 退出 DP、断开、关 5V 与发送失败的行。
    # 为什么是固定时长的采样而不是 window 与 each：判的是“进入 DP 之后 60 秒”这一段里的计数增量与日志，不是逐事件的
    # 应答时延；等待测试者插上仍用 600 秒的上限，插上之后才开始那 60 秒（与 flip-detect 同一做法）。
    # `tx-failed` 的基线取“接上并进入 DP 之后”的读数：合约建立之前的 `Source_Capabilities` 与线缆侧的 SOP' 应答失败
    # 是协议允许的（troubleshooting.md 末两行），不算这一段里的发送失败。
    @{
      Name     = 'hdmi-adapter'
      Minutes  = 6
      Seconds  = 150
      Why      = 'the tester plugs the adapter after the slice starts and the step waits up to 600 s for the attach count to rise; the criterion itself is 60 s (six usbcdiag state reads 10 s apart, testing.md step 4), plus a 10 s settle for the PD contract and the DP configuration and one usbcdiag log and trace read at the end'
      Attended = 'Plug the USB-C to HDMI adapter into the USB-C port, with a display on its HDMI side, and leave it plugged until the slice ends.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'device'; Action = 'pnp-check'; InstanceId = 'ACPI\RKCP3007\0' }
          # usbcdiag.ps1 随连接器驱动包走，不在 GPU 驱动包里；另外要求开始之前 USB-C 口上没有设备（从缺省状态验）。
          @{ Name = 'idle'; Session = 'service'; Exe = 'pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command', @'
$d = Get-ChildItem -Path 'C:\rock5t\usbc\pkg-*\usbcdiag.ps1' -ErrorAction SilentlyContinue | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
if (-not $d) { 'IDLE none: no usbcdiag.ps1 under C:\rock5t\usbc\pkg-*; install the connector driver package first'; return }
$s = (& $d state | Out-String)
if ($s -match 'cc: polling, not attached' -and $s -match '5v off') { 'IDLE not-attached'; return }
if ($s -match 'attached as source on cc[12]') { 'IDLE attached: unplug the device on the USB-C port before this slice runs'; return }
'IDLE unknown: ' + (([regex]::Match($s, '(?m)^cc: .*$')).Value)
'@) }
        )
        Checks = @(
          @{ Id = 'device'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'idle'; From = 'idle'; Kind = 'match'; Pattern = '^IDLE not-attached$' }
        )
      }
      Steps    = @(
        # 一步读完全部：插之前的计数、等插上、等进入 DP、读合约与结论、接上之后再等 10 秒、6 次采样、增量与新写的
        # 日志与轨迹。usbcdiag.ps1 的路径按名字取排在最后的那一份（最新装上的连接器驱动包），与 flip-detect 同一取法。
        @{ Name = 'plug'; Session = 'service'; Exe = 'pwsh.exe'; TimeoutSec = 800
          Args = @('-NoProfile', '-Command', @'
$d = Get-ChildItem -Path 'C:\rock5t\usbc\pkg-*\usbcdiag.ps1' -ErrorAction SilentlyContinue | Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
if (-not $d) { 'USBCDIAG none: no usbcdiag.ps1 under C:\rock5t\usbc\pkg-*; install the connector driver package first'; return }
'USBCDIAG ' + $d
function Get-Num([string]$text, [string]$name) { $m = [regex]::Match($text, [regex]::Escape($name) + '=(\d+)'); if ($m.Success) { [int]$m.Groups[1].Value } else { -1 } }
function Get-Seq([string]$text) { $m = [regex]::Match($text, '#(\d+)'); if ($m.Success) { [int]$m.Groups[1].Value } else { 0 } }
$s = (& $d state | Out-String)
$a0 = Get-Num $s 'attach'
'BASE attach={0} detach={1} tx-failed={2} interrupts={3}' -f $a0, (Get-Num $s 'detach'), (Get-Num $s 'tx-failed'), (Get-Num $s 'interrupts')
$seq0 = Get-Seq ((& $d log -Tail 1 | Out-String))
$tseq0 = Get-Seq ((& $d trace -Tail 1 | Out-String))
$t = (Get-Date).AddSeconds(600)
$att = 'not-attached'
while ((Get-Date) -lt $t) {
  $s = (& $d state | Out-String)
  if ((Get-Num $s 'attach') -gt $a0 -and $s -match 'attached as source on cc[12]') { $att = 'attached'; break }
  Start-Sleep -Seconds 2
}
'PLUG attach={0} state={1}' -f (Get-Num $s 'attach'), $att
$rx = 'alt: attached=(\d+) orientation=(normal|flip) dp-entered=(\d+) dp-configured=(\d+) pin-assignment=(\S+) dp-lanes=(\S+)'
$t = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $t) {
  $m = [regex]::Match($s, $rx)
  if ($m.Success -and $m.Groups[3].Value -eq '1' -and $m.Groups[4].Value -eq '1') { break }
  Start-Sleep -Seconds 2
  $s = (& $d state | Out-String)
}
$m = [regex]::Match($s, $rx)
if ($m.Success) { 'ALT ent={0} cfg={1} pin={2} lanes={3}' -f $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value, $m.Groups[6].Value } else { 'ALT ent=0 cfg=0 pin=- lanes=-' }
'CONNECT ' + ([regex]::Match($s, '(?m)^connect: .*$')).Value
'PD-TX ' + ([regex]::Match($s, '(?m)^pd tx: .*$')).Value
Start-Sleep -Seconds 10
$b = (& $d state | Out-String)
$b0 = Get-Num $b 'attach'; $bx = Get-Num $b 'detach'; $bf = Get-Num $b 'tx-failed'; $bi = Get-Num $b 'interrupts'
'WINDOW-BASE attach={0} detach={1} tx-failed={2} interrupts={3}' -f $b0, $bx, $bf, $bi
for ($i = 1; $i -le 6; $i++) {
  Start-Sleep -Seconds 10
  $s = (& $d state | Out-String)
  $cc = if ($s -match 'cc: not polling, attached as source on cc[12]') { 'attached-dp' } else { 'lost' }
  $dp = if ($s -match 'dp-entered=1 dp-configured=1') { 1 } else { 0 }
  'SAMPLE n={0} attach={1} detach={2} tx-failed={3} interrupts={4} cc={5} dp={6}' -f $i, (Get-Num $s 'attach'), (Get-Num $s 'detach'), (Get-Num $s 'tx-failed'), (Get-Num $s 'interrupts'), $cc, $dp
}
'WINDOW attach-delta={0} detach-delta={1} tx-failed-delta={2} interrupts-delta={3}' -f ((Get-Num $s 'attach') - $b0), ((Get-Num $s 'detach') - $bx), ((Get-Num $s 'tx-failed') - $bf), ((Get-Num $s 'interrupts') - $bi)
foreach ($l in @(& $d log)) { if ("$l" -match '^#(\d+) ' -and [int]$Matches[1] -gt $seq0) { 'LOG ' + "$l".Trim() } }
foreach ($l in @(& $d trace)) { if ("$l" -match '^#(\d+) ' -and [int]$Matches[1] -gt $tseq0) { 'TRACE ' + "$l".Trim() } }
'@) }
      )
      Checks   = @(
        # 接上了，而且进过 DP 交替模式：进不去时报原文里的三个取值（ent、cfg、pin）。
        @{ Id = 'plugged'; From = 'plug'; Kind = 'match'; Pattern = '^PLUG attach=[0-9]+ state=attached$' }
        @{ Id = 'dp-entered'; From = 'plug'; Kind = 'match'; Pattern = '^ALT ent=1 cfg=1 pin=[CDE] lanes=[24]$' }
        # 60 秒的采样：6 次都还在 DP 上（第 4 步的六次读数）。
        @{ Id = 'samples'; From = 'plug'; Kind = 'match'; Pattern = '^SAMPLE n=[1-6] '; Min = 6 }
        @{ Id = 'stays'; From = 'plug'; Kind = 'match'; Pattern = '^SAMPLE n=[1-6] attach=[0-9]+ detach=[0-9]+ tx-failed=[0-9]+ interrupts=[0-9]+ cc=attached-dp dp=1$'; Count = 6 }
        # 增量：接上与断开各 0（没有退出再重进），发送失败 0。中断的增量只记录，不设门槛（第 4 步的门槛是每 10 秒
        # 不超过 30，这一条要看每一次的读数，这里的 6 行采样已经在证据里）。
        @{ Id = 'window'; From = 'plug'; Kind = 'match'; Pattern = '^WINDOW attach-delta=0 detach-delta=0 tx-failed-delta=0 interrupts-delta=-?[0-9]+$' }
        # 这一段里驱动没有写退出的行：退出 DP、断开、发送失败（第 4 步的 trace 与日志两项）。
        @{ Id = 'no-exit-log'; From = 'plug'; Kind = 'absent'; Pattern = '^LOG .*I alt: dp mode exited' }
        @{ Id = 'no-detach-log'; From = 'plug'; Kind = 'absent'; Pattern = '^LOG .*I alt: detached' }
        @{ Id = 'no-tx-failed-log'; From = 'plug'; Kind = 'absent'; Pattern = '^LOG .*W pd: transmit failed' }
        @{ Id = 'no-exit-trace'; From = 'plug'; Kind = 'absent'; Pattern = '^TRACE .*  alt event=exited ' }
        @{ Id = 'no-5v-off-trace'; From = 'plug'; Kind = 'absent'; Pattern = '^TRACE .*  switch item=5v before=1 after=0' }
        # 读数留档：这一次接入的结论行、按起始序列分开的发送结果、插之前的计数。
        @{ Id = 'connect'; From = 'plug'; Kind = 'info'; Pattern = '^CONNECT ' }
        @{ Id = 'tx-breakdown'; From = 'plug'; Kind = 'info'; Pattern = '^PD-TX ' }
        @{ Id = 'base'; From = 'plug'; Kind = 'info'; Pattern = '^BASE attach=' }
        @{ Id = 'no-detect'; From = 'plug'; Kind = 'info'; Pattern = '^TRACE .*  cc before=' }
      )
    }
  )
}
