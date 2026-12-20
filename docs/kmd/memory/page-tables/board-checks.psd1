# GPU 页表与分页操作的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-MEM-PT'
  Title   = 'Page tables: the CohFlushOnMap diagnostic switch flushes the driver-owned pages each leaf update maps, counts the rest, and the Zink fill workload runs under it'
  Minutes = 6
  # glbench -s fill 是离屏负载：窗口从不显示，屏幕上不画任何内容。
  Visible = 'none'
  # 本模块自己的代码：分页操作与页表写入，诊断开关 CohFlushOnMap 的选页判定与开关的读取。
  Paths   = @('driver/paging.c', 'driver/pgcoh.h', 'driver/vm.c')
  Slices  = @(
    # 诊断开关 CohFlushOnMap = 1（design.md "诊断开关 CohFlushOnMap"一节）：写叶级页表项之前选出这些项指向的页；
    # 页在驱动自留区里（页归本驱动，有锁住的 MDL 与内核地址）时做缓存维护，其余的页（VidMm 的页，只有物理地址，
    # 锁不住也映射不了）只计数（残余风险与依据见那一节）。
    # 负载与对照：开关之外另设 glbench -s fill 的阳性对照模式 O（FlushIdMode = 1、JobFlushCleanMask = 0，见页错误的
    # testing.md 2.4 节），运行满 40 次。三个开关都是诊断开关，组首写入并重启 GPU 设备，组末运行器恢复原值。
    # 判据：开关在这次加载里生效（FlushIdMode 与掩码的启动行，CohFlushOnMap on 一行），40 次都运行完，没有超时恢复。
    # VidMm 的页只计数、不做缓存维护，判别不了这些页上的旧脏行：出错次数与 requester 6 (plr) 行只记录，与同一批
    # KMD-RCV-PF:zink-fill-qclean 的 O 段（同一负载、不开本开关）不再构成清理前后的对照，读法见 testing.md。
    @{
      Name     = 'cohflush'
      Minutes  = 6
      Seconds  = 360
      Why      = 'diagnostic: CohFlushOnMap, FlushIdMode and JobFlushCleanMask are diagnostic switches read at device start, so the group restarts the GPU device to set them and again to restore them (about 50 s each, as measured for zink-fill in page-faults); 40 runs of glbench -s fill at about 3.7 s each (about 150 s, the run count of page-faults testing.md 2.4) and one kernel log fetch (about 76 s for 48 MB); budget 360 s.'
      Switches = @(
        @{ Name = 'CohFlushOnMap'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'FlushIdMode'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'JobFlushCleanMask'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 开关的启动行与第一次选页计数：先跑一次 kmtsmoke（建分配、映射，开关打开时把这些页选出来计数），再从本次驱动加载行起
        # 取 start device 的两行（FlushIdMode 与 JobFlushCleanMask）与 pg: CohFlushOnMap 各行。
        @{ Name = 'start'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
           Capture = @{ Name = 'mode_o'; Pattern = '^PTLOG .*start device: JobFlushCleanMask (?<value>0x0) \(default '
             Premise = 'The switches reached this driver load: after the last driver load line the kernel log says "start device: JobFlushCleanMask 0x0 (default".' }
           Args = @('-NoProfile', '-Command', @'
& '{pkg}\kmtsmoke-arm64.exe' -Timeout 10000 | Out-Null
$f = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
if (-not (Test-Path -LiteralPath $f)) { 'PTLOG none: no kernel log file at ' + $f + '; set Parameters\LiveLog = 1 and restart the GPU device'; return }
# 最后一次驱动加载行及其后的各行：驱动写穿内核日志约 300 KB/s（开发板实测：GPU 设备重启后 132 秒长到 48 MB），
# 文件缺省 64 MiB 一份、保留 4 份，几十秒就写满并轮转，只读当前文件末尾 N MB 找加载行时它早已在窗口之外（同一片的
# restart-on-klog 里那行就在当前文件里）。按代（当前文件、.log.1 … .log.16）从尾向前按 1 MiB 块找，合计最多扫 256 MiB；
# 找到后从加载行（Before 大于 0 时从它之前约那么多字节）起取其后 2 MiB：加载行之后一秒内的 start device 各行都在其中。
function Read-FromLoad([string]$p, [long]$Before = 0) {
  $pat = [regex]'(?m)^\[[^\]\r\n]*\] I rk3588gpu [0-9.]+ loaded \('
  [long]$scanned = 0
  foreach ($g in @('') + @(1..16 | ForEach-Object { '.' + $_ })) {
    $q = $p + $g
    if (-not (Test-Path -LiteralPath $q -PathType Leaf)) { continue }
    $f = [IO.File]::Open($q, 'Open', 'Read', 'ReadWrite, Delete')
    try {
      [long]$len = $f.Length; [long]$back = 0
      while ($back -lt $len -and $scanned -lt 256MB) {
        [long]$n = [Math]::Min(1MB, $len - $back); [long]$at = $len - $back - $n; [void]$f.Seek($at, 'Begin')
        $b = [byte[]]::new([int]$n); $r = 0
        while ($r -lt $n) { $x = $f.Read($b, $r, [int]($n - $r)); if ($x -le 0) { break }; $r += $x }
        $scanned += $n
        if (-not $pat.IsMatch([Text.Encoding]::UTF8.GetString($b, 0, $r))) { $back += $n; continue }
        [long]$a0 = [Math]::Max([long]0, $at - $Before); [long]$a1 = [Math]::Min($len, $at + $n + 2MB); [void]$f.Seek($a0, 'Begin')
        $fb = [byte[]]::new([int]($a1 - $a0)); $fr = 0
        while ($fr -lt ($a1 - $a0)) { $x = $f.Read($fb, $fr, [int]($a1 - $a0 - $fr)); if ($x -le 0) { break }; $fr += $x }
        $txt = [Text.Encoding]::UTF8.GetString($fb, 0, $fr); $mm = $pat.Matches($txt)
        return $txt.Substring([Math]::Max(0, $mm[$mm.Count - 1].Index - [int]$Before)) -split '\r?\n'
      }
    } finally { $f.Dispose() }
  }
  return @()
}
$t = @(Read-FromLoad $f)
if ($t.Count -eq 0) { 'PTLOG none: no driver load line in the newest 256 MiB of ' + $f + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
@($t | Where-Object { $_ -match 'start device: (FlushIdMode|JobFlushCleanMask) |pg: CohFlushOnMap' }) | ForEach-Object { 'PTLOG ' + $_ }
'@) }
        @{ Name = 'fill'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
           Args = @('-NoProfile', '-Command',
             '$ok = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; if ($c -eq 0) { $ok++ };',
             '''ZFILL run i='' + $i + '' exit='' + $c }; ''ZFILL done runs=40 ok='' + $ok') }
      )
      Checks   = @(
        @{ Id = 'flushid'; From = 'start'; Kind = 'match'; Pattern = '^PTLOG .*start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 ' }
        # 开关打开后第一次选页写一行（每次驱动加载一次；说明自留区的页做缓存维护、其余的页只计数），在 start 一步的
        # kmtsmoke 结束之前出现。
        @{ Id = 'on'; From = 'start'; Kind = 'match'; Pattern = '^PTLOG .*I pg: CohFlushOnMap on: the pages each leaf update maps are flushed when they belong to the driver ' }
        @{ Id = 'runs'; From = 'fill'; Kind = 'match'; Pattern = '^ZFILL done runs=40 ok=\d+$' }
        @{ Id = 'notdr'; From = 'fill:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'onstart'; From = 'start'; Kind = 'info'; Pattern = '^PTLOG .*pg: CohFlushOnMap' }
        @{ Id = 'counts'; From = 'fill:klog'; Kind = 'info'; Pattern = 'pg: CohFlushOnMap: ' }
        @{ Id = 'fails'; From = 'fill'; Kind = 'info'; Pattern = '^ZFILL (run i=\d+ exit=[^0]|done )' }
        @{ Id = 'plr'; From = 'fill:klog'; Kind = 'info'; Pattern = 'requester 6 \(plr\)' }
      )
    }
  )
}
