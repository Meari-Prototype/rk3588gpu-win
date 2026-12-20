# 硬件翻转队列的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"一节，切片与条目的对应也写在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 前提：除 off 以外的切片在接口级别 3.2 的变体驱动包上运行，切片键 Package = 'wddm32' 声明这一要求；基线包上系统
#   不允许 HWFLIPQUEUE，这些切片没有可判的内容，档位不符时运行器在运行步骤之前判 INVALID，不出 SKIP 行。off 切片在
#   两种驱动包上都可运行，写 Package = 'any'。各切片都留 level 一条：载入行是 WDDM 3.2，作为装对了包的正面读数。
#   档位由 Package 声明，运行前须装入对应档位（-DdiLevel 32）的驱动包。
# 画面：d3d11probe -dflip、-hwfq 与 -mpo 是深灰底（约 26,26,31）加一个 48×48 的青绿方块，方块按时间缓慢平移，不做整屏
#   换色；tdr-flush 与 tdr-order 各整卡复位两次（两个适配器各挂起一次），每次接着的每台显示器（一台或两台，不要求
#   哪个口）整屏黑约 1～2 秒，两次相隔数秒；重启 GPU 设备时黑一下再亮。每次只有一次变黑与一次恢复，不到任意 1 秒内
#   3 次的上限，不闪烁，按 slow 记。插拔 0 次，不需要人在场。
# 控制台会话的一步由运行器经一次性计划任务运行，等到 BG-END 才返回：同一步里要并行的事（-hwfq 运行中引出整卡复位）
#   写在同一个脚本里，不拆成两步。
# 步骤脚本直接读内核日志的写穿文件 C:\rock5t\gpu\logs\rk3588gpu-kernel.log（与 tools\board\board-agent.ps1 的 kread
#   同一份，只读、共享打开），只取文件末尾若干字节：gpudiag.ps1 log 的输出写到控制台而不进管道，取不到变量里。
# 硬件调度的前提：HwSch 缺省为 1（registry 的缺省值），各片不再写这一开关，只写 HwFlipQueue = 1；两个开关在 DriverEntry 读。各片在探针之前有一步 hwsch（queue-late 在
#   before 之后，那一步的 AfterMatch 要从组首重启之前读起）：读内核日志写穿文件末尾 16 MB（不够时连同 .log.1），从最后一次
#   加载的第一行起写出 hwsch 各行，要求本次设备实例有 hwsch: switch 1, os allows 1。没有这一行时开关没进这一次驱动加载
#   （例如持久状态里一次性开关写回的 0 压住了参数键），切片判 INVALID（前提不满足），不判 FAIL。
# 统计行 disp.hwfq: source <S> layer <L>: … 每 10 秒至多写一次；停设备时另写合计行 disp hwfq counts: s<S>l<L> 十三项
#   （次序见 reference.md 的"计数器"一节）。全部源、全部层的合计随时可经 gpudiag ports（Escape 0xE0E）读回，判计数时
#   读这一条，不为读合计重启 GPU 设备；停设备时的合计行只作对照记录。
@{
  Schema  = 2
  Module  = 'DSP-SCAN-HWFQ'
  Title   = 'Hardware flip queue: declaration, on-time replay, cancel, overlay layer and the flush on a full TDR reset'
  Minutes = 18
  Visible = 'slow'
  # 屏幕上画的是什么（一句话英文），有画面的切片必写。
  Screen  = 'A dark grey background (about 26,26,31) with a 48x48 teal square that pans slowly; a full TDR reset blacks the screen for 1 to 2 s.'
  # 改动命中这些路径时选中本模块的切片。列本模块自己的文件：四个 hwfq 文件，加上 driver/dispout_irq.c 的帧开始
  # 中断分支（ISR 里记帧开始的计数与帧长并调 RkgDispHwfqIsr，上报类型 18 时按 RkgDispHwfqNotifyWanted 决定这一次
  # 报不报）；全仓没有别的切片写 driver/dispout_irq.c，改动它只能由本模块的切片覆盖。driver/dispout.h 不列：
  # 它是显示各模块共用的头文件，列进来之后任何无关改动都会选中这套切片；本模块的可见行为由已列出的 hwfq .c 文件
  # 覆盖，头文件只放记录与原型。
  Paths   = @('driver/dispout_hwfq.c', 'driver/dispout_hwfq_calc.c', 'driver/dispout_hwfq.h', 'driver/dispout_hwfq_k.h',
              'driver/dispout_irq.c')
  Needs   = @(@{ Fact = 'display.paths'; Min = 1; Text = 'at least one HDMI port shows the desktop' })
  Slices  = @(
    # 第 1、7 条：开关为 0（与不设等价）时不声明、不挂表、一行 disp.hwfq 都不写，直接翻转照常。
    # 开关 0 是缺省值，写成开关只会多两次 GPU 设备重启；这里不写开关，切片在开发板原有的设置下运行。
    # 能力行仍在驱动加载时写出，读它要一次重启；改由运行时查询的部分等驱动单。
    @{
      Name     = 'off'
      Minutes  = 1
      # 开发板实测（30.0.1207.15）整片 30.5 s：一次 GPU 设备重启、会话 1 里 d3d11probe -dflip 与取内核日志。
      Seconds  = 40
      # 开关不写：HwFlipQueue 的缺省值 0 就是这一片要的取值（第 1 条）。重启只为读驱动加载时写的能力行。
      Why      = 'platform constraint: HwFlipQueue is 0 by default, so the slice needs no switch and runs on the board as it is; the DRIVERCAPS capability line is written only when the driver loads, so reading it takes one GPU device restart (testing.md item 1).'
      Package  = 'any'
      Steps    = @(
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'dflip'; Session = 'console'; Exe = '{probe}\d3d11probe.exe'; Args = @('-dflip'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks   = @(
        @{ Id = 'caps0'; From = 'r:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS flip/mpo items: .*MaxHwQueuedFlips 0\b' }
        @{ Id = 'caps8'; From = 'r:klog'; Kind = 'absent'; Pattern = 'MaxHwQueuedFlips [1-9]' }
        @{ Id = 'silent'; From = 'r:klog'; Kind = 'absent'; Pattern = 'disp\.hwfq: |disp hwfq counts|hardware flip queue DDIs hooked' }
        @{ Id = 'level'; From = 'r:klog'; Kind = 'info'; Pattern = '\] I rk3588gpu \S+ loaded \(WDDM' }
        # d3d11probe 的末行不带 skip 一项（RESULT pass=<N> fail=<M> exit=<E> …），不合 probe-result 的契约，按 match 判。
        @{ Id = 'dflip'; From = 'dflip'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 exit=0' }
        @{ Id = 'klog'; From = 'dflip:klog'; Kind = 'klog-clean' }
      )
    }
    # 第 2 条：HwSch = 1、HwFlipQueue = 1 时，DriverEntry 挂五个 DDI（挂表行），StartDevice 依次写硬件调度的声明行、
    # 特性行（级别 32 经特性接口查询，via iface）与队列的声明行；DRIVERCAPS 报 MaxHwQueuedFlips 8；第 3 版翻页的
    # 原始参数行带非 0 的目标时刻。重启动作在设备回到问题码 0 之后再等约 5 秒才取日志，覆盖载入后第一批桌面翻页。
    # 挂表行写在 DriverEntry，早于另外三行。
    @{
      Name     = 'declare'
      Minutes  = 1
      Why      = 'platform constraint: HwFlipQueue = 1 is read in DriverEntry and the OS reads the declaration only when the device starts, so the switch takes effect only after one GPU device restart (testing.md item 2); the restarted load is what writes the hook, declaration and feature lines this slice judges.'
      Package  = 'wddm32'
      Switches = @(
        @{ Name = 'HwFlipQueue'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：HwSch = 1 进了这一次驱动加载（文件头"硬件调度的前提"），不成立时切片判 INVALID，后面的步骤不运行。
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Checks   = @(
        @{ Id = 'level'; From = 'r:klog'; Kind = 'match'; Pattern = '\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 ' }
        @{ Id = 'hook'; From = 'r:klog'; Kind = 'match'; Pattern = 'ddi: hardware flip queue DDIs hooked \(HwFlipQueue=1' }
        @{ Id = 'hwsch'; From = 'r:klog'; Kind = 'match'; Pattern = 'hwsch: hardware scheduling declared on node 0' }
        @{ Id = 'os'; From = 'r:klog'; Kind = 'match'; Pattern = 'feature: HWFLIPQUEUE os enabled 1 ver 1 known 1 drv 1 cfg 1 via iface' }
        @{ Id = 'decl'; From = 'r:klog'; Kind = 'match'; Pattern = 'disp\.hwfq: hardware flip queue declared: MaxHwQueuedFlips 8 \(HwFlipQueue 1, hardware scheduling 1, os allows 1, mpo caps 1, level 3\.2\)' }
        @{ Id = 'caps'; From = 'r:klog'; Kind = 'match'; Pattern = 'qai: DRIVERCAPS flip/mpo items: .*MaxHwQueuedFlips 8\b' }
        # 原始参数行按设备实例从 #1 编号：只看新实例的前几行，不算停设备前旧实例的关平面一笔。
        @{ Id = 'target'; From = 'r:klog'; Kind = 'match'; Pattern = 'disp\.mpo: flip3 source \d+ raw #[1-6] \(present \(a plane is enabled\).*target flip time [1-9]' }
        @{ Id = 'not-declared'; From = 'r:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: hardware flip queue not declared' }
        @{ Id = 'logbuf'; From = 'r:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: source \d+ layer \d+ log buffer [0-9A-F]+ entries' }
        @{ Id = 'report'; From = 'r:klog'; Kind = 'info'; Pattern = 'reported as CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3' }
      )
    }
    # 第 3 条：-hwfq 一次，判驱动侧没有晚显示的翻页。本片不重启 GPU 设备：组首改开关时已重启一次；计数取探针前后
    # 两次 gpudiag ports（Escape 0xE0E）的 hwfq 一行求增量。这一行是全部源、全部层的合计，不认哪个源、哪个口、哪一层。
    # 第一步先等载入行是 WDDM 3.2（AfterMatch 从组首重启之前读起，行已在日志里，不用等）：装对了包的正面读数，结果行
    # 是 before.after。
    # 判：探针末行 fail=0（段 1、段 2 各自要求间隔相符的帧不少于 90%）；shown 的增量不少于 1（这一段确有翻页显示，
    # 否则 late 为 0 不说明什么）；late（驱动侧晚）的增量为 0。0 的出处：微软硬件翻转队列的文档规定目标时刻落在一帧
    # 中间的翻页在下一次垂直同步显示；驱动侧晚按定义是比"目标之后与写入之后的第一次帧开始中较晚的一次"再晚半帧以上
    # 才显示（reference.md 的"计数器"一节），每一笔都是驱动没做到规定，没有可容许的笔数。
    # os late（系统交来晚）与 queued 的增量只记录：系统何时交来不由驱动决定，开发板实测交来晚的占多数（platform.md
    # 的"开发板实测值"）。Min = 0 只核对计数没有变小（同一设备实例里计数只增不减，变小说明探针期间设备重启过）。
    # 间隔相符的比例、统计行与呈现方式的 hwfq mode 行只记录。
    # 开关：HwFlipQueue 缺省为 0（第 1 条），HwSch 缺省为 1（只写 HwFlipQueue）；系统只在启动设备时读硬件调度与硬件翻转队列的声明，所以写开关、
    # 由组首重启一次 GPU 设备，属平台约束。
    @{
      Name     = 'queue-late'
      Minutes  = 1
      Seconds  = 60
      Why      = 'platform constraint: HwFlipQueue is 0 by default (testing.md item 1) while HwSch already defaults to 1 (registry), and the OS reads the hardware flip queue declaration only when the device starts, so the group sets HwFlipQueue and restarts the GPU device once; the slice itself restarts nothing. 60 s: one wait for the load line already in the log, two gpudiag ports reads and one d3d11probe -hwfq run (about 6 s of presents plus the console session hand-off); not yet measured on the board, the earlier form with its own restart and a nested pwsh took about 105 s'
      Package  = 'wddm32'
      Switches = @(
        @{ Name = 'HwFlipQueue'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'ports'); TimeoutSec = 30
          AfterMatch = @{ Stream = 'klog'; Pattern = '\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 '; TimeoutSec = 30 } }
        # 前提：HwSch = 1 进了这一次驱动加载（文件头"硬件调度的前提"），不成立时切片判 INVALID，后面的步骤不运行。
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'hwfq'; Session = 'console'; Exe = '{probe}\d3d11probe.exe'; Args = @('-hwfq'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'ports'); TimeoutSec = 30 }
      )
      # 前后两次合计；k 是两行共有的键，把 before 的取值并进 after 的一项，增量在判据里按算式求。
      Extract  = @(
        @{ Name = 'pre'; From = 'before'; Pattern = '^\s+(?<k>hwfq)\s+queued (?<queued0>\d+), shown (?<shown0>\d+), late (?<late0>\d+), cancelled \d+, flushed \d+, os late (?<os0>\d+), ' }
        @{ Name = 'post'; From = 'after'; Join = 'pre'; On = 'k'
          Pattern = '^\s+(?<k>hwfq)\s+queued (?<queued1>\d+), shown (?<shown1>\d+), late (?<late1>\d+), cancelled \d+, flushed \d+, os late (?<os1>\d+), ' }
      )
      Checks   = @(
        @{ Id = 'hwfq'; From = 'hwfq'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0' }
        @{ Id = 'spacing'; From = 'hwfq'; Kind = 'info'; Pattern = 'hwfq seg [12] interval [12]: ' }
        # 三段每一帧的呈现方式计数（系统合成、直接上叠加平面、接口取不到或调用失败各多少帧）：读它分清这批帧
        # 有没有进独立翻转的叠加平面。只记录，判读见 testing.md 第 3 条。
        @{ Id = 'mode'; From = 'hwfq'; Kind = 'info'; Pattern = 'hwfq mode composed=' }
        @{ Id = 'klog'; From = 'hwfq:klog'; Kind = 'klog-clean' }
        @{ Id = 'tdr'; From = 'hwfq:klog'; Kind = 'absent'; Pattern = '\] [WE] +tdr: ' }
        @{ Id = 'stats'; From = 'hwfq:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: source \d+ layer \d+: immediate ' }
        @{ Id = 'start'; From = 'before'; Kind = 'info'; Pattern = '^\s+hwfq\s+queued ' }
        @{ Id = 'totals'; From = 'after'; Kind = 'match'; Pattern = '^\s+hwfq\s+queued \d+, shown \d+, late \d+, cancelled \d+, flushed \d+, os late \d+, \d+ layer\(s\) with counters' }
        # 设备启动以来入过队、显示过：after 一步读到的合计是设备启动以来的累计，不是探针这一次的增量。
        @{ Id = 'queued'; From = 'after'; Kind = 'match'; Pattern = '^\s+hwfq\s+queued [1-9]\d*, shown [1-9]\d*, ' }
        @{ Id = 'shown'; ForEach = 'post'; Kind = 'value'; Value = '{shown1}-{shown0}'; Min = 1 }
        @{ Id = 'late'; ForEach = 'post'; Kind = 'value'; Value = '{late1}-{late0}'; Equals = 0 }
        @{ Id = 'os-late'; ForEach = 'post'; Kind = 'value'; Value = '{os1}-{os0}'; Min = 0 }
        @{ Id = 'queued-run'; ForEach = 'post'; Kind = 'value'; Value = '{queued1}-{queued0}'; Min = 0 }
      )
    }
    # 第 4 条：-hwfq 的段 3 以 Present(2,0) 交 6 帧，在交换链里还有未显示的帧时释放交换链并撤窗，之后 10 秒内应有
    # 取消的结果行。段 3 用间隔 2：系统按"上一笔开始显示的那次垂直同步 + 间隔 × 帧长 − 半帧"给目标时刻
    # [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:305-311]，间隔 1 的目标
    # 落在下一次帧开始之前，驱动按规定立即写入、不入队。开发板实测：段 1（间隔 1）入队 0 笔，段 2
    # （间隔 2）的 96 帧入队 95 笔；探针段 3 用间隔 1 时，释放时队列是空的，两个取消 DDI 一次也没被调
    # （取消行与 DPC 写的统计行同在 RkgDispDpc 里写出，撤窗之后 8 s 统计行仍然写出，取消行一行也没有）。
    # 前提三条，不成立时判 SKIP，取消路径无从观察：
    #   idle：gpudiag ports 的合计里 queued 少于 60（不重启设备），队列没有在稳定使用。60 的出处是开发板实测的同步频率
    #     约 60.1 次/秒（platform.md 的"开发板实测"：1080p60 一帧 400000 个计数 = 24 MHz ÷ 60），即该口 1 秒的帧数；
    #     队列稳定使用时这一秒的帧都要经过它，所以这是由读数推出的采样前提，不是判定门槛。dwm 合成时开发板实测一次
    #     -hwfq 只入队 2 笔，这个前提照旧保留。
    #   interval1：探针的段 3 是间隔 1（1.55 及以前），释放时没有入队的项。
    #   shown：探针在释放之前读到 0 帧没有显示（已交的帧数等于已显示的最后一帧），没有可取消的帧。1 帧及以上照常判：
    #     那一帧可能还在驱动队列里（未到目标时刻），也可能已写进影子寄存器，分不开。探针跑成了 -cancel 一段
    #     （TEST hwfq_seg3_cancel PASS）时这一条不适用，照常判。
    # 驱动对交来的复杂翻页（例如撤窗时关层 1 的那一笔）在队列不空时回 STATUS_RETRY 并写一行 arrived while the plane
    # queue holds（drain 一条记录）：系统等队列显示完再交，不调取消。所以有 drain 行而没有取消行时，读法是系统选了
    # 等待而不是取消，不是驱动漏写取消行。
    # logged cancelled 的增量依统计行的写出时刻而定，只记录；同步取消的项按设计不写翻页日志（design.md）。
    # 开发板实测（32.0.1207.1321，探针 1.56）：段 3 释放前 6 帧没显示，层 1 只收到 284 笔内容翻页（探针交了 289 帧），
    # 没显示的帧在系统自己的队列里、由系统丢掉，取消 DDI 一次也没被调。按间隔交的帧系统要等上一笔开始显示才算得出
    # 下一笔的目标时刻，驱动队列里同一时刻至多一笔，撤窗造不出取消。所以探针 1.57 起加 -cancel：段 3 之后另开一个
    # 窗口，用 Presentation API 的呈现管理器把 6 笔排到 400～650 ms 之后（SetTargetTime），150 ms 后
    # CancelPresentsFrom 全部取消；系统已把这几笔交进驱动队列时，取消经 CancelFlips 到达驱动，cancel 一条照旧判
    # 取消行。探针的结果行（cancelseg 一条记录）写出 IsPresentationSupported 与独立翻转的支持、这几笔最后报的呈现
    # 状态与独立翻转统计；接口不支持或某一步失败时探针打 TEST hwfq_seg3_cancel SKIP reason=…，cancel 照常判（没有
    # 取消行即 FAIL），原因由 cancelseg 读出。画面：这一段每块缓冲都是同一深灰底加正中同一方块，静止。
    # 开发板实测（30.0.1207.1901，3.0 档、没有硬件翻页队列，探针 1.57 加实验开关）：呈现缓冲只带
    # SHARED | SHARED_NTHANDLE 时独立翻转统计 0，这些缓冲从没进 MPO 检查，整段由 dwm 合成，CancelPresentsFrom 在合成器里
    # 做完、CancelFlips 不会被调；带上 SHARED_DISPLAYABLE 后独立翻转统计 19，缓冲以 kind displayable allocation 通过
    # MPO 检查，第 3 版翻页把它放上层 1。dwm 只对可显示的缓冲做独立翻转与叠加层，所以探针 1.58 起呈现缓冲带
    # SHARED_DISPLAYABLE；建缓冲之前查 B8G8R8A8_UNORM 的 D3D11_FORMAT_SUPPORT2_DISPLAYABLE，不报时这一段 SKIP（reason
    # 写明），cancel 照常判。presentation 一行的行尾多出缓冲的 MiscFlags 与可显示格式支持，行首不变，cancelseg 照旧记下。
    @{
      Name     = 'cancel'
      Minutes  = 2
      # 实测：20261207-2059 的 PASS 54.5 s；最近五次 47.0～55.6 s。12 s 等的是统计行的 10 秒节拍。
      Seconds  = 60
      Why      = 'platform constraint: HwFlipQueue is 0 by default (testing.md item 1) and the OS reads the hardware flip queue declaration only when the device starts, so the group sets the switch and restarts the GPU device once; the slice restarts nothing itself. The hwfq step waits a fixed 12 s after -hwfq -cancel because the per-source statistics line disp.hwfq: source ... writes at most once every 10 s (reference.md, counters), so 12 s puts at least one statistics line of the -cancel segment in the kernel log before the step returns. 60 s: the last PASS run took 54.5 s (package 32.0.1207.2049) and the slowest of the last five runs 55.6 s; the step timeouts hwsch 60, hwfq 150, counts 90 are caps, not waits.'
      Package  = 'wddm32'
      Switches = @(
        @{ Name = 'HwFlipQueue'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：HwSch = 1 进了这一次驱动加载（文件头"硬件调度的前提"），不成立时切片判 INVALID，后面的步骤不运行。
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'hwfq'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{probe}\d3d11probe.exe'' -hwfq -cancel; ''HWFQ-CANCEL d3d11probe -hwfq -cancel exit {0}'' -f $LASTEXITCODE;',
            'Start-Sleep -Seconds 12; ''HWFQ-CANCEL waited 12 s after segment 3''') }
        @{ Name = 'snap'; Action = 'linkr-snap' }
        # 合计随时可读：不重启设备，直接从 gpudiag ports 的 hwfq 一行取数，判队列有没有在稳定使用。
        @{ Name = 'counts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-Command',
            '$t = (& (Join-Path $PSHOME ''pwsh.exe'') -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | Out-String);',
            '$m = [regex]::Match($t, ''hwfq\s+queued (\d+), shown (\d+), late (\d+), cancelled (\d+), flushed (\d+)'');',
            'if (-not $m.Success) { ''HWFQ-TOTALS none: no hwfq line in the gpudiag ports output''; exit 0 };',
            '''HWFQ-TOTALS queued {0}, shown {1}, late {2}, cancelled {3}, flushed {4}'' -f',
            '$m.Groups[1].Value, $m.Groups[2].Value, $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value') }
      )
      SkipWhen = @(
        @{ Id = 'idle'; From = 'counts'; Present = @('HWFQ-TOTALS queued ([0-9]|[1-5][0-9]), '); Absent = @('HWFQ-TOTALS queued ([6-9][0-9]|[1-9][0-9][0-9]+), ')
          Text = 'the flip queue was not in steady use during -hwfq (fewer than 60 flips queued in total), so no queued flip was left to cancel at segment 3' }
        @{ Id = 'interval1'; From = 'hwfq'; Present = @('hwfq seg 3 interval 1: presents '); Quote = 'hwfq seg 3 interval 1: '
          Text = 'segment 3 of this d3d11probe (1.55 or older) presents at interval 1: the OS targets each such flip before the next frame start, the driver writes it at once and queues nothing, so no queued flip was left to cancel when the swap chain was released' }
        @{ Id = 'shown'; From = 'hwfq'; Present = @('hwfq seg 3 before release: [^\r\n]*, 0 frame\(s\) presented and not yet shown'); Absent = @('(?m)^TEST hwfq_seg3_cancel +PASS'); Quote = 'hwfq seg 3 before release: '
          Text = 'every frame of segment 3 was already shown when the swap chain was released, so no queued flip was left to cancel' }
      )
      Checks   = @(
        @{ Id = 'level'; From = 'r:klog'; Kind = 'match'; Pattern = '\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 ' }
        @{ Id = 'hwfq'; From = 'hwfq'; Kind = 'match'; Pattern = '^RESULT pass=\d+ fail=0' }
        @{ Id = 'cancel'; From = 'hwfq:klog'; Kind = 'match'; Pattern = 'disp\.hwfq: (CancelFlips|CancelQueuedFlips) source \d+ cancel #\d+: ' }
        # 段 3 的间隔与释放之前未显示的帧数（探针 1.56 起）；撤窗时关层的那一笔遇到队列不空而回 STATUS_RETRY 的行。
        @{ Id = 'seg3'; From = 'hwfq'; Kind = 'info'; Pattern = 'hwfq seg 3 (interval \d+|before release): ' }
        # -cancel 一段（探针 1.57 起）：呈现管理器的支持、结果行与 TEST hwfq_seg3_cancel（PASS 或 SKIP reason=…）。
        @{ Id = 'cancelseg'; From = 'hwfq'; Kind = 'info'; Pattern = 'hwfq seg3 cancel(: | presentation: )|^TEST hwfq_seg3_cancel ' }
        @{ Id = 'drain'; From = 'hwfq:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: source \d+ layer \d+: a (complex|simple) flip .* arrived while ' }
        @{ Id = 'removed'; From = 'hwfq:klog'; Kind = 'info'; Pattern = 'cancel #\d+: .* [1-9]\d* item\(s\) removed' }
        @{ Id = 'logged'; From = 'hwfq:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: source \d+ layer 0: .*logged cancelled \d+' }
        @{ Id = 'klog'; From = 'hwfq:klog'; Kind = 'klog-clean' }
        @{ Id = 'tdr'; From = 'hwfq:klog'; Kind = 'absent'; Pattern = '\] [WE] +tdr: ' }
        @{ Id = 'totals'; From = 'counts'; Kind = 'info'; Pattern = '^HWFQ-TOTALS queued ' }
      )
    }
    # 第 5 条：-mpo 一次，层 1（叠加平面）经过第 3 版翻页与本模块。判的是层 1 自己的计数：本次设备实例（第一步重启）
    # 的逐层统计行 disp.hwfq: source <S> layer 1: … 里 shown 大于 0，即层 1 的翻页进了本模块、显示并记进翻页日志。
    # 统计行每 10 秒至多写一次，-mpo 运行 20 秒，层 1 每帧都在翻页，探针这一步的内核日志里至少有一行（开发板实测 3 行）。
    # 不判 queued：-mpo 每帧 Present(1,0)，系统按"上一笔开始显示的那次垂直同步 + 间隔 × 帧长 − 半帧"给目标时刻
    # [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:305-311]，间隔 1 的目标
    # 落在下一次帧开始之前，驱动按规定立即写入（immediate），不入队。开发板实测（32.0.1207.803）层 1 immediate 634、
    # queued 0、shown 634、late 0，gpudiag ports 的合计 queued 0、shown 868；同一批 -hwfq 的间隔 1 一段入队 0 笔、
    # 间隔 2 一段的 96 帧入队 95 笔。入队与晚显示由 queue-late（-hwfq 的间隔 2 一段）判。合计一行（HWFQ-TOTALS）只记录。
    # TEST mpo PASS 只说明探针跑完，不说明用了叠加平面；探针的 mpo mode 行、flips 与叠加核对的拒绝行只记录，供判读原因。
    @{
      Name     = 'mpo-layer1'
      Minutes  = 2
      # 实测：20261207-1340 的 PASS 49.8 s，其中 -mpo 自己跑 20 s。
      Seconds  = 60
      Why      = 'platform constraint: HwFlipQueue = 1 is read in DriverEntry and the OS reads the declaration only when the device starts, so the switch takes effect only after one GPU device restart (testing.md item 5); the slice itself runs no restart. 60 s: the last PASS run took 49.8 s, of which -mpo alone runs 20 s; the step timeouts hwsch 60, mpo 120, disp 120, counts 90 are caps, not waits.'
      Package  = 'wddm32'
      Switches = @(
        @{ Name = 'HwFlipQueue'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：HwSch = 1 进了这一次驱动加载（文件头"硬件调度的前提"），不成立时切片判 INVALID，后面的步骤不运行。
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'mpo'; Session = 'console'; Exe = '{probe}\d3d11probe.exe'; Args = @('-mpo', '-seconds', '20'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'disp'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'disp'); TimeoutSec = 120 }
        @{ Name = 'counts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-Command',
            '$t = (& (Join-Path $PSHOME ''pwsh.exe'') -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | Out-String);',
            '$m = [regex]::Match($t, ''hwfq\s+queued (\d+), shown (\d+), late (\d+), cancelled (\d+), flushed (\d+)'');',
            'if (-not $m.Success) { ''HWFQ-TOTALS none: no hwfq line in the gpudiag ports output''; exit 0 };',
            '''HWFQ-TOTALS queued {0}, shown {1}, late {2}, cancelled {3}, flushed {4}'' -f',
            '$m.Groups[1].Value, $m.Groups[2].Value, $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value') }
      )
      Checks   = @(
        @{ Id = 'level'; From = 'r:klog'; Kind = 'match'; Pattern = '\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 ' }
        @{ Id = 'mpo'; From = 'mpo'; Kind = 'match'; Pattern = '^TEST mpo +PASS' }
        @{ Id = 'layer1'; From = 'mpo:klog'; Kind = 'match'; Pattern = 'disp\.hwfq: source \d+ layer 1: immediate \d+, queued \d+, .*, shown [1-9]\d*, ' }
        @{ Id = 'totals'; From = 'counts'; Kind = 'info'; Pattern = '^HWFQ-TOTALS ' }
        @{ Id = 'klog'; From = 'mpo:klog'; Kind = 'klog-clean' }
        @{ Id = 'tdr'; From = 'mpo:klog'; Kind = 'absent'; Pattern = '\] [WE] +tdr: ' }
        @{ Id = 'mode'; From = 'mpo'; Kind = 'info'; Pattern = 'mpo mode composed=' }
        @{ Id = 'overlays'; From = 'mpo'; Kind = 'info'; Pattern = 'SupportsOverlays=' }
        @{ Id = 'flips'; From = 'disp'; Kind = 'info'; Pattern = 'mpo: size .*flips \d+' }
        # 拒绝行每个源每个字段只写第一次：核对调了几次、放行与拒绝各几次看 gpudiag disp 的这一行。
        @{ Id = 'calls'; From = 'disp'; Kind = 'info'; Pattern = 'mpo check: .*source \d+ calls \d+' }
        @{ Id = 'check'; From = 'mpo:klog'; Kind = 'info'; Pattern = 'disp\.mpo: check source \d+ rejected' }
        # 拒绝的逐平面取证行（层、窗口、格式、布局、分配句柄、进程号与资源种类）：读它分清被拒的层 1 平面属于谁。
        @{ Id = 'planes'; From = 'mpo:klog'; Kind = 'info'; Pattern = 'disp\.mpo: check source \d+ rejected plane \d+: layer ' }
      )
    }
    # 第 6 条：-hwfq 运行中、队列在稳定使用时引出整卡复位，复位的显示一段清掉队列。
    # 造法（docs/kmd/recovery/tdr/testing.md 的"造整卡复位"）：开关 EngineReset = 0（设备启动时读，组首重启 GPU 设备
    # 生效）。ResetHwEngine 进复位核心即按开关回 STATUS_UNSUCCESSFUL（W tdr: ResetEngine node 0 engine 0 ->
    # STATUS_UNSUCCESSFUL (escalate to adapter reset)），系统升级整卡复位，ResetFromTimeout 与 RestartFromTimeout 各一次；
    # 软件调度的 ResetEngine 走同一个复位核心，结论与调度方式无关。开关开时两次单引擎复位之间不设最小间隔，接连的第二次
    # 挂起同样由单引擎复位处理，造不出整卡复位。gpudiag engine fault 1 加一次提交的造法在 HwSch = 1 下不适用：判死原因 1 的引擎由 ResetHwEngine 在 DDI 内
    # 自行复位，不升级整卡复位。
    # d3d12probe -hang 在每个渲染适配器上各挂起一次（开发板上两个），开关为 0 时每次都整卡复位：E tdr: ResetFromTimeout:、
    # ResetFromTimeout done 与 RestartFromTimeout done 各自的行数都等于这次 -hang 里被驱动告知设备已丢的适配器数（Extract
    # lost 的项数），不写死 2：系统复位了几个适配器，应用就有几个被告知。告知的两种现场都算（开发板实测，包 32.26.1215.33
    # 两个适配器各一种）：name=device_reset（系统整卡复位之后置错）与 name=device_hung（驱动的 ResetHwEngine 在失败返回
    # 之前就把它作废、写了进度栅栏哨兵，应用先读到 DXGI_ERROR_DEVICE_HUNG，见 hwq 的 RkgDxgkResetHwEngine）。两种都说明应用
    # 拿到了"设备没了"，都算这一条通过。另一条 removed 要求提交了死循环作业的适配器（Extract hung）个个被告知：开发板实测
    # 有一个适配器的挂死被固件先收掉、驱动没有报超时，系统没有复位它，应用拿到 S_OK（removed_reason FAIL hr=0x00000000
    # name=ok），这时计数照被告知的那一个判，removed 判 FAIL。逐条的码由 removed-codes 一行列出，判据不依赖它，只供回看。
    # 复位那一刻队列按规范是空的：系统只在队列没有未完成的请求时释放翻页日志缓冲 [参考: ext-src/windows-driver-docs/
    # windows-driver-docs-pr/display/hardware-flip-queue.md:217]，开发板实测两次复位之前都先有 disp.hwfq: source <S>
    # layer <L> log buffer released 行（第一次两层、第二次一层，都在 escalate 行与 E tdr: ResetFromTimeout: 之间，
    # 距复位不到 1.3 ms），复位时的清空只是防御路径，用标准接口造不出有条目的情形。所以清空一项按规范推出两条：
    # released：每次复位之前都有释放行。控制台一步在 -hang 之后逐行看内核日志，每遇一行 E tdr: ResetFromTimeout: 写一行
    #   HWFQ-RELEASE，数出它与前一个边界（-hang 开始、上一行 escalate、上一次复位，取最近的）之间的释放行；要求带释放行
    #   的 HWFQ-RELEASE 行数等于被告知设备已丢的适配器数（device_reset 或 device_hung）。
    # flushed：清空丢掉的项都进计数 flushed（dispout_hwfq.c 的 RkgDispHwfqFlushSync），gpudiag ports 的 hwfq 一行是全部
    #   源、全部层的合计。挂起之前（before）与复位之后（after）各读一次，增量等于本次设备实例里各清空行写的 entries
    #   dropped 之和（控制台一步末尾的 HWFQ-FLUSH 一行，取为变量 dropped）；没有清空行时增量须为 0。两者相等的前提：
    #   清空行一处只写一行（每处第一次真正清掉项时写，此后只计数），flushed 按层逐项计、清空行按项计；按规范两者都是 0。
    #   清空行与 tdr restart 一处的清空行只记录。
    # 有条目时清空、一个设备实例一处只写一行、此后只计数，以及复位的显示一段先清队列再关窗口，由 L2 单测证
    # （test/kshim/test_kmd_disp.c 的 hwfq-flush-once 与 tdr-reset-display-order）。
    # 控制台一步里：后台任务接连运行 6 次 -hwfq；每 3 秒读一次本次设备实例的统计行，每个源把各层最新的 queued 相加，
    # 取比开始时多出最多的源，多出 60 以上才运行 -hang，否则写 no hang injected、整个切片判 SKIP：队列只偶尔入队时
    # 复位那一刻多半是空的，清空行本来就不写（0 项不写行）。按源把各层相加，不只看层 0：探针的翻页落在哪一层由系统
    # 定，开发板实测第 2 段入队的 95 笔都在层 1。60 的出处同 cancel 切片：开发板实测同步频率约 60.1 次/秒
    # （platform.md），即 1 秒的帧数；45 秒是每 3 秒轮询一次共 15 次的等待上限，只作采样窗。-hang 之前记下内核日志的
    # 长度，-hang 之后每秒从那里往后读新写的整行（Read-From），等到其中的 RestartFromTimeout done 行数达到拿到
    # device_reset 的适配器数（判据 restart 要的就是这些行），至多 65 秒；释放行核对只看这一段。不按日志末尾的固定字节数
    # 数行：开发板实测第一行 RestartFromTimeout done 之后日志又写了约 4.7 MB，等待时它已不在末尾 4 MB 里，按末尾数永远
    # 差一行，等满 65 秒。Read-From 只取到最后一个换行为止，半行留到下一次读。日志轮转（单份 64 MiB，驱动把当前文件
    # 改名为 .log.1、另开新文件）之后文件比记下的长度短：先读 .log.1 自记下的长度起的余下各行，再从头读新文件，同
    # tools\board\board-agent.ps1 的 kread。开发板实测（32.0.1207.803，tdr-order）两次复位都写在轮转之前，轮转在第二次
    # 复位之后 0.4 s：只从头读新文件时一行复位也数不到，等满 65 秒、released 判 FAIL。Read-Tail（载入行、统计行、清空行
    # 与 HWFQ-ORDER 都经它读）在当前文件不够要的长度时，同样把 .log.1 的末尾接在前面。
    # 切片自己不重启 GPU 设备：运行器在组首写开关之后已重启一次（不论值变没变），本片按 Seconds 排在 tdr-order 之前，
    # 用的就是那一次的设备实例，再重启一次是重复的。level 与 engine-reset 读这一实例的载入行与启动行：控制台一步开头从
    # 内核日志末尾 16 MB 里找最后一行载入行及其后的启动行，原样写出（HWFQ-TDR instance: 两行）。整卡复位一组共四次（本片与
    # tdr-order 各两次），不到 TdrLimitTime 60 s 内第 6 次的上限（docs/kmd/recovery/tdr/testing.md），所以两片之间不另等。
    # EngineReset 与 HwSch、HwFlipQueue 一样由运行器在组末恢复为运行前的取值；开关与其余切片不同，这一片与 tdr-order
    # 自成一组。
    @{
      Name     = 'tdr-flush'
      Minutes  = 3
      Seconds  = 135
      Why      = 'fault injection: EngineReset = 0 turns every d3d12probe -hang into a whole adapter reset (testing.md item 6); the slice uses the GPU device restart the runner does after setting the switches and restarts nothing itself. 135 s from the step times of the last board run, 193.3 s in all: before 15.6 s, scene 150.1 s, after 16.0 s, snap 3.9 s, state 5.1 s, judging 2.7 s. The scene step was 15 s to start the console, 118 s in the console and 17 s to fetch its output and kernel log; 65 s of the console time was a wait that ran to its limit for a second RestartFromTimeout done line that never came (one adapter got S_OK, no reset). The wait now waits for the adapters whose -hang ended in device_reset and reads only the log written after the -hang, so it ends once their resets are done: 193.3 - 65 = 128.3 s, rounded up to 135 s'
      Package  = 'wddm32'
      Screen   = 'Dark grey background with a 48x48 teal square that pans slowly; each of the two hangs (one per adapter) resets the whole GPU and blacks the screen once for 1 to 2 s, a few seconds apart.'
      Switches = @(
        @{ Name = 'HwFlipQueue'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'EngineReset'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：HwSch = 1 进了这一次驱动加载（文件头"硬件调度的前提"），不成立时切片判 INVALID，后面的步骤不运行。
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'ports'); TimeoutSec = 30 }
        @{ Name = 'scene'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Capture = @{ Name = 'dropped'; Pattern = '^HWFQ-FLUSH (?<value>\d+) entries dropped ' }
          Args = @('-NoProfile', '-Command',
            '$klog = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log'';',
            'function Read-Rest([string]$p, [long]$at) { if (-not (Test-Path -LiteralPath $p)) { return @() }; $f = [IO.File]::Open($p, ''Open'', ''Read'', ''ReadWrite, Delete'');',
            'try { $len = $f.Length; if ($at -lt 0) { $at = [Math]::Max(0, $len + $at) }; if ($at -ge $len) { return @() }; [void]$f.Seek($at, ''Begin''); $b = [byte[]]::new($len - $at); $r = 0;',
            'while ($r -lt $b.Length) { $x = $f.Read($b, $r, $b.Length - $r); if ($x -le 0) { break }; $r += $x };',
            '[Text.Encoding]::UTF8.GetString($b, 0, $r) -split ''\r?\n'' } finally { $f.Dispose() } };',
            'function Read-Tail([long]$n) { $len = if (Test-Path -LiteralPath $klog) { (Get-Item -LiteralPath $klog).Length } else { 0 }; $t = @(Read-Rest $klog (-$n));',
            'if ($n -gt $len) { $t = @(Read-Rest ($klog + ''.1'') ($len - $n)) + $t }; $t };',
            'function Get-Instance([long]$n = 64MB) { $t = @(Read-Tail $n); $i = 0; for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match ''\] I rk3588gpu \S+ loaded \(WDDM'') { $i = $j; break } }; $t[$i..($t.Count - 1)] };',
            'function Get-Queued { $l = @{}; foreach ($x in @(Get-Instance)) { if ($x -match ''disp\.hwfq: source (\d+) layer (\d+): immediate \d+, queued (\d+)'') { $l[$Matches[1] + ''/'' + $Matches[2]] = [long]$Matches[3] } };',
            '$q = @{}; foreach ($k in $l.Keys) { $s = $k.Split(''/'')[0]; $q[$s] = [long]$q[$s] + $l[$k] }; $q };',
            'function Get-Grown($a, $b) { $g = @{ S = ''none''; A = 0; B = 0; D = 0 }; foreach ($s in @($b.Keys | Sort-Object)) { $d = [long]$b[$s] - [long]$a[$s]; if ($g.S -eq ''none'' -or $d -gt $g.D) { $g = @{ S = $s; A = [long]$a[$s]; B = [long]$b[$s]; D = $d } } }; $g };',
            'function Read-From([long]$at) { $f = [IO.File]::Open($klog, ''Open'', ''Read'', ''ReadWrite, Delete''); try { $len = $f.Length; if ($at -lt 0) { return @{ At = $len; Lines = @() } };',
            '$old = @(); if ($at -gt $len) { $old = @(Read-Rest ($klog + ''.1'') $at | Where-Object { $_ -ne '''' }); $at = 0 }; [void]$f.Seek($at, ''Begin''); $b = [byte[]]::new($len - $at); $r = 0;',
            'while ($r -lt $b.Length) { $x = $f.Read($b, $r, $b.Length - $r); if ($x -le 0) { break }; $r += $x };',
            '$e = if ($r -gt 0) { [Array]::LastIndexOf($b, [byte]10, $r - 1) } else { -1 }; if ($e -lt 0) { return @{ At = $at; Lines = $old } };',
            '@{ At = $at + $e + 1; Lines = $old + @([Text.Encoding]::UTF8.GetString($b, 0, $e).TrimEnd([char]13) -split ''\r?\n'') } } finally { $f.Dispose() } };',
            'function Get-Stamp($x) { if ([string]$x -match ''^\[\s*(\d+\.\d+)\]'') { [double]$Matches[1] } else { -1.0 } };',
            '$t0 = @(Read-Tail 64MB); $i = -1; for ($j = $t0.Count - 1; $j -ge 0; $j--) { if ($t0[$j] -match ''\] I rk3588gpu \S+ loaded \(WDDM'') { $i = $j; break } };',
            'if ($i -lt 0) { ''HWFQ-TDR instance: no load line in the last 64 MB of the kernel log'' } else { ''HWFQ-TDR instance: '' + $t0[$i];',
            '$sd = @($t0[$i..($t0.Count - 1)] | Where-Object { $_ -match ''start device: engine reset '' } | Select-Object -First 1);',
            'if ($sd.Count) { ''HWFQ-TDR instance: '' + $sd[0] } else { ''HWFQ-TDR instance: no start device: engine reset line after the load line'' } }; $t0 = $null;',
            '$q0 = Get-Queued; ''HWFQ-TDR baseline: queued in this device instance, each source summed over its layers: {0}'' -f $(if ($q0.Count) { @($q0.Keys | Sort-Object | ForEach-Object { ''source {0} {1}'' -f $_, $q0[$_] }) -join '', '' } else { ''none'' });',
            '$job = Start-Job -ScriptBlock { param($p) foreach ($k in 1..6) { & $p -hwfq *> $null } } -ArgumentList ''{probe}\d3d11probe.exe'';',
            '$g = Get-Grown $q0 $q0; $hit = $false; $end = (Get-Date).AddSeconds(45);',
            'while ((Get-Date) -lt $end) { Start-Sleep -Seconds 3; $g = Get-Grown $q0 (Get-Queued); if ($g.D -ge 60) { $hit = $true; break } };',
            'if ($hit) { ''HWFQ-TDR queued {0} -> {1} on source {2} (all layers): the queue is in steady use, d3d12probe -hang follows'' -f $g.A, $g.B, $g.S;',
            '$at = (Read-From -1).At; $after = [Collections.Generic.List[string]]::new();',
            '$env:RK_D3D12 = ''1''; $h = & ''{pkg}\d3d12probe.exe'' -hang 2>&1; ''HWFQ-TDR d3d12probe -hang exit {0}'' -f $LASTEXITCODE;',
            '$h | Where-Object { $_ -match ''^(D12P-HANG \S+ step=(hang_submit|fence_wait|removed_reason) |TEST .* FAIL|RESULT )'' };',
            '$n = @($h | Where-Object { $_ -match ''^D12P-HANG \S+ step=removed_reason PASS .*\bname=device_(?:reset|hung)\b'' }).Count; $w = [Diagnostics.Stopwatch]::StartNew(); $r = 0;',
            'while ($true) { $p = Read-From $at; $at = $p.At; $after.AddRange([string[]]$p.Lines); $r += @($p.Lines | Where-Object { $_ -match ''tdr: RestartFromTimeout done'' }).Count; if ($r -ge $n -or $w.Elapsed.TotalSeconds -ge 65) { break }; Start-Sleep -Seconds 1 };',
            '''HWFQ-TDR {0} RestartFromTimeout done line(s) after the -hang for {1} adapter(s) with device_reset, waited {2:N0} s'' -f $r, $n, $w.Elapsed.TotalSeconds;',
            '$k = 0; $m = 0; $lb = ''the -hang''; foreach ($x in $after) { $s = Get-Stamp $x;',
            'if ($x -match ''tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL \(escalate'') { $m = 0; $lb = ''the escalate line at {0:F6}'' -f $s }',
            'elseif ($x -match ''disp\.hwfq: source \d+ layer \d+ log buffer released'') { $m++ }',
            'elseif ($x -match ''\] E tdr: ResetFromTimeout: '') { $k++; ''HWFQ-RELEASE reset {0} at {1:F6}: {2} log buffer released line(s) after {3}'' -f $k, $s, $m, $lb; $m = 0; $lb = ''the previous reset at {0:F6}'' -f $s } };',
            'if ($k -eq 0) { ''HWFQ-RELEASE no E tdr: ResetFromTimeout line after the -hang'' }; }',
            'else { ''HWFQ-TDR queued {0} -> {1} on source {2} (all layers) within 45 s: no hang injected, the flip queue was not in steady use'' -f $g.A, $g.B, $g.S };',
            'Stop-Job $job -ErrorAction SilentlyContinue; Remove-Job $job -Force -ErrorAction SilentlyContinue;',
            'Get-Process d3d11probe -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue;',
            '$fs = 0; $fw = @(); foreach ($x in @(Get-Instance 16MB)) { if ($x -match ''disp\.hwfq: source (\S+) queue flushed \(([^)]+)\): (\d+) entries dropped'') { $fs += [long]$Matches[3]; $fw += ''{0} on source {1} ({2})'' -f $Matches[3], $Matches[1], $Matches[2] } };',
            '''HWFQ-FLUSH {0} entries dropped by the flush lines of this device instance: {1}'' -f $fs, $(if ($fw.Count) { $fw -join '', '' } else { ''none'' }); ''HWFQ-TDR done''') }
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'ports'); TimeoutSec = 30 }
        @{ Name = 'snap'; Action = 'linkr-snap' }
        @{ Name = 'state'; Action = 'pnp-check' }
      )
      SkipWhen = @(
        @{ Id = 'idle'; From = 'scene'; Present = @('no hang injected')
          Text = 'the flip queue was not in steady use during -hwfq (queued of every source, summed over its layers, grew by less than 60 within 45 s), so no full reset was injected' }
      )
      # 提交了死循环作业的适配器，每个各引出一次整卡复位；三条计数按它的项数判。Min = 0：一个都没有时由 hang 一条判
      # FAIL，计数照常展开成 0，不让占位符缺项。
      Extract  = @(
        @{ Name = 'hung'; From = 'scene'; Pattern = '^D12P-HANG (?<hung>a\d+) step=hang_submit PASS '; Min = 0 }
        @{ Name = 'lost'; From = 'scene'; Pattern = '^D12P-HANG (?<lost>a\d+) step=removed_reason PASS .*\bname=device_(?:reset|hung)\b'; Min = 0 }
        # 挂起之前与复位之后的合计；k 是两行共有的键，把 before 的取值并进 after 的一项（写法同 queue-late）。
        @{ Name = 'pre'; From = 'before'; Pattern = '^\s+(?<k>hwfq)\s+queued \d+, shown \d+, late \d+, cancelled \d+, flushed (?<flushed0>\d+), ' }
        @{ Name = 'post'; From = 'after'; Join = 'pre'; On = 'k'
          Pattern = '^\s+(?<k>hwfq)\s+queued \d+, shown \d+, late \d+, cancelled \d+, flushed (?<flushed1>\d+), ' }
      )
      Checks   = @(
        # 本次设备实例（组首重启）的载入行与启动行，由控制台一步从内核日志原样写出。
        @{ Id = 'level'; From = 'scene'; Kind = 'match'; Pattern = '^HWFQ-TDR instance: .*\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 ' }
        # 开关生效的正面读数：设备启动行写出 engine reset 0。
        @{ Id = 'engine-reset'; From = 'scene'; Kind = 'match'; Pattern = '^HWFQ-TDR instance: .*start device: engine reset 0 \(EngineReset; ' }
        @{ Id = 'hang'; From = 'scene'; Kind = 'match'; Pattern = '^D12P-HANG a\d+ step=hang_submit PASS ' }
        # 每个挂起的适配器都要被告知设备已丢（device_reset 或 device_hung）：拿到 S_OK 说明那一次挂起没有引出复位
        # （驱动没有报超时），复位与重启的计数按被告知的那个数判，这一条判出少了的那些。
        @{ Id = 'removed'; From = 'scene'; Kind = 'match'; Count = '{#hung}'; Pattern = '^D12P-HANG a\d+ step=removed_reason PASS .*\bname=device_(?:reset|hung)\b' }
        # 逐条的移除码（reset 还是 hung），只记录：判据要的是"被告知"，两个码各是哪种现场由回看这一行看。
        @{ Id = 'removed-codes'; From = 'scene'; Kind = 'info'; Pattern = '^D12P-HANG a\d+ step=removed_reason ' }
        # 复位核心按开关回失败、交系统升级的那一行（括号里只有 escalate，没有别的条件）；只记录，系统调几次由系统定。
        @{ Id = 'escalate'; From = 'scene:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL \(escalate to adapter reset\)' }
        @{ Id = 'reset'; From = 'scene:klog'; Kind = 'match'; Count = '{#lost}'; Pattern = 'tdr: ResetFromTimeout done' }
        # 每次挂起恰好一次整卡复位，没有连续超时恢复。
        @{ Id = 'per-hang'; From = 'scene:klog'; Kind = 'match'; Count = '{#lost}'; Pattern = '\] E tdr: ResetFromTimeout: ' }
        # 每次复位之前都有释放行（复位时队列按规范为空），带释放行的 HWFQ-RELEASE 行数等于被告知设备已丢的适配器数。
        @{ Id = 'released'; From = 'scene'; Kind = 'match'; Count = '{#lost}'; Pattern = '^HWFQ-RELEASE reset \d+ at \S+: [1-9]\d* log buffer released line' }
        @{ Id = 'release-lines'; From = 'scene'; Kind = 'info'; Pattern = '^HWFQ-RELEASE ' }
        # flushed 的增量等于清空行写的项数之和；没有清空行时为 0。
        @{ Id = 'flushed'; ForEach = 'post'; Kind = 'value'; Value = '{flushed1}-{flushed0}'; Equals = '{dropped}' }
        @{ Id = 'flush'; From = 'scene:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: source all queue flushed \(tdr reset\)' }
        @{ Id = 'restart'; From = 'scene:klog'; Kind = 'match'; Count = '{#lost}'; Pattern = 'tdr: RestartFromTimeout done' }
        @{ Id = 'flush-restart'; From = 'scene:klog'; Kind = 'info'; Pattern = 'queue flushed \(tdr restart\)' }
        @{ Id = 'scene'; From = 'scene'; Kind = 'info'; Pattern = '^HWFQ-TDR queued ' }
      )
    }
    # 第 8 条：整卡复位的显示一段先清队列，再关叠加窗口与扫描光圈的窗口。不要求哪个口、几台显示器：前提是模块的 Needs，
    # 运行前读到的活动显示路径（事实 display.paths）至少 1 条；读不出时判 INVALID，为 0 时出一行 SKIP、切片判 INVALID，
    # 原文写出读到的值。判定项都不按口计数：每次复位只写一行 scanout stop 的汇总行，列出全部口上开着的窗口与各自的 VP；
    # waited on vp mask 是这次关了窗口、正在出帧的全部 VP，行末 latched 要求其中每一个都已锁存（RkgDispTdrScanStop）；
    # NOT latched、两组 vopmmu 页错误与 overlaps active scanout 对全部口判 absent。所以接一台时判这一台，接两台时两台由
    # 同一行一起判，期望不随口数放宽。not-latched 认驱动写的两种未锁存结论（RkgDispTdrScanStop）：汇总行行末的
    # ', NOT latched' 与 cfg_done pending 一行的 ', NOT latched, the read may miss …'，按原样大小写判（absent 区分大小写）。
    # 开发板实测等到锁存的那一行是 'cfg_done pending on vp mask 0x2 before the window read (a commit not latched yet): 2
    # poll(s) 20 ms, cfg_done 0x00008004, latched, the read sees the state at return'，括号里小写的 not latched 是说明，
    # 不是结论，不算。开发板实测（只接一台，源 0 在端口 1）：第一次复位 1 window(s) closed，open windows
    # 是 CLUSTER1 vp1 … closed，waited on vp mask 0x2，行末 latched；第二次复位 0 window(s) closed、no wait needed（窗口自
    # 第一次复位起关着，等复位之后的第一笔翻页）。
    # 造法、前提、计数与等待同 tdr-flush（EngineReset = 0，两个适配器各挂起一次、各整卡复位一次）。复位那一刻队列按规范
    # 为空（见 tdr-flush），所以先清队列、再关窗口的次序不在板上判，由 L2 单测证（test/kshim/test_kmd_disp.c 的
    # tdr-reset-display-order 真调 ResetFromTimeout 按日志行号比先后；test/hosttest_hwfq.c 的 tdr display order 一节核对
    # 源码里的调用次序）。板上判每次复位之前都有释放行（released，写法同 tdr-flush），先后只记录：控制台一步在等到每个拿到
    # device_reset 的适配器各一行 RestartFromTimeout done 之后读内核日志的末尾，在本次设备实例（最后一行载入行之后）里找清空行，往回找
    # 它所属复位的 E tdr: ResetFromTimeout: 行，再从那一行到下一次复位之前找第一行 disp.tdr: scanout stop (tdr reset)，写出
    # 两者的先后（HWFQ-ORDER 一行；没有清空行时写 flush line missing）。关窗与锁存几条对两次复位都成立。
    # 复位前后各截一张 Linkr、各读一次 gpudiag disp，只记录：connected 一行是接着显示器的口，scan 一行是两个源各自的
    # 扫描地址（没有在出帧的源为 0），读几个口由读数定。最后重启 GPU 设备核对固件启动与问题码 0（这一次重启仍在
    # EngineReset = 0 下）。三个开关由组末恢复为运行前的取值。
    # 第一步的重启不是重复的：运行器在组内按 Seconds 从短到长排，tdr-flush 在前并用掉组首重启的设备实例（它自己不重启），
    # 这一次是两片的整卡复位之间唯一的一次重启：level 与 engine-reset 读它的启动行，HWFQ-ORDER 只在本片的设备实例里找
    # 清空行，不会取到 tdr-flush 那两次复位写的行。
    @{
      Name     = 'tdr-order'
      Minutes  = 5
      Seconds  = 250
      Why      = 'fault injection: the same EngineReset = 0 hangs as tdr-flush (testing.md item 8). The first GPU device restart is not a duplicate: the group runs tdr-flush first (shorter budget) on the device instance of the switch restart, and this restart is the only one between its resets and the ones here, so level and engine-reset read a start of this slice and HWFQ-ORDER looks for the flush line in the device instance of this slice only; the last restart is the test object (firmware boot after the whole adapter resets). 250 s from the step times of the last board run, 304.8 s in all: restart r 49.0 s, pre-snap 4.0 s, pre-disp 17.4 s, compute 30.4 s, scene 132.1 s, post-snap 3.8 s, post-disp 14.0 s, restart stop 49.4 s, judging 4.8 s. The scene step was 7 s to start the console, 109 s in the console and 16 s to fetch its output and kernel log; 65 s of the console time was a wait that ran to its limit counting RestartFromTimeout done lines in the last 4 MB of the kernel log, which by then no longer held the first of the two (the log grew by 4.7 MB after it). The wait now reads only the log written after the -hang: 304.8 - 65 = 239.8 s, rounded up to 250 s'
      Package  = 'wddm32'
      Screen   = 'Dark grey background with a 48x48 teal square that pans slowly; each of the two hangs (one per adapter) resets the whole GPU and blacks every connected screen for 1 to 2 s, a few seconds apart.'
      Switches = @(
        @{ Name = 'HwFlipQueue'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'EngineReset'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：HwSch = 1 进了这一次驱动加载（文件头"硬件调度的前提"），不成立时切片判 INVALID，后面的步骤不运行。
        @{ Name = 'hwsch'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'hwsch_on'; Pattern = '^HWSCH .*hwsch: switch (?<value>1), os allows 1 \(query ok 1\)'
            Premise = 'Hardware scheduling is on for this driver load: after the last load line the kernel log says hwsch: switch 1, os allows 1 (HwSch reached DriverEntry).' }
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
function Find-Load($t) { for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match '\] I rk3588gpu \S+ loaded \(WDDM') { return $j } }; return -1 }
$t = @(Read-FromLoad $L 64KB); $i = Find-Load $t
if ($i -lt 0) { 'HWSCH no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
$s = $i; for ($j = $i; $j -ge [Math]::Max(0, $i - 400); $j--) { if ($t[$j] -match '\] I log: live log file limit ') { $s = $j; break } }
'HWSCH load: ' + $t[$i]
$h = @($t[$s..($t.Count - 1)] | Where-Object { $_ -match 'hwsch: |feature: HWSCH |reg: persistent state HwSch ' })
if ($h.Count -eq 0) { 'HWSCH none: no hwsch line in this driver load, Parameters\HwSch reached DriverEntry as 0 or unset' }
$h | ForEach-Object { 'HWSCH ' + $_ }
'@) }
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'pre-snap'; Action = 'linkr-snap' }
        @{ Name = 'pre-disp'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'disp'); TimeoutSec = 120 }
        @{ Name = 'compute'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-compute'); Env = @{ RK_D3D12 = '1' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'scene'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$klog = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log'';',
            'function Read-Rest([string]$p, [long]$at) { if (-not (Test-Path -LiteralPath $p)) { return @() }; $f = [IO.File]::Open($p, ''Open'', ''Read'', ''ReadWrite, Delete'');',
            'try { $len = $f.Length; if ($at -lt 0) { $at = [Math]::Max(0, $len + $at) }; if ($at -ge $len) { return @() }; [void]$f.Seek($at, ''Begin''); $b = [byte[]]::new($len - $at); $r = 0;',
            'while ($r -lt $b.Length) { $x = $f.Read($b, $r, $b.Length - $r); if ($x -le 0) { break }; $r += $x };',
            '[Text.Encoding]::UTF8.GetString($b, 0, $r) -split ''\r?\n'' } finally { $f.Dispose() } };',
            'function Read-Tail([long]$n) { $len = if (Test-Path -LiteralPath $klog) { (Get-Item -LiteralPath $klog).Length } else { 0 }; $t = @(Read-Rest $klog (-$n));',
            'if ($n -gt $len) { $t = @(Read-Rest ($klog + ''.1'') ($len - $n)) + $t }; $t };',
            'function Get-Instance([long]$n = 64MB) { $t = @(Read-Tail $n); $i = 0; for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -match ''\] I rk3588gpu \S+ loaded \(WDDM'') { $i = $j; break } }; $t[$i..($t.Count - 1)] };',
            'function Get-Queued { $l = @{}; foreach ($x in @(Get-Instance)) { if ($x -match ''disp\.hwfq: source (\d+) layer (\d+): immediate \d+, queued (\d+)'') { $l[$Matches[1] + ''/'' + $Matches[2]] = [long]$Matches[3] } };',
            '$q = @{}; foreach ($k in $l.Keys) { $s = $k.Split(''/'')[0]; $q[$s] = [long]$q[$s] + $l[$k] }; $q };',
            'function Get-Grown($a, $b) { $g = @{ S = ''none''; A = 0; B = 0; D = 0 }; foreach ($s in @($b.Keys | Sort-Object)) { $d = [long]$b[$s] - [long]$a[$s]; if ($g.S -eq ''none'' -or $d -gt $g.D) { $g = @{ S = $s; A = [long]$a[$s]; B = [long]$b[$s]; D = $d } } }; $g };',
            'function Read-From([long]$at) { $f = [IO.File]::Open($klog, ''Open'', ''Read'', ''ReadWrite, Delete''); try { $len = $f.Length; if ($at -lt 0) { return @{ At = $len; Lines = @() } };',
            '$old = @(); if ($at -gt $len) { $old = @(Read-Rest ($klog + ''.1'') $at | Where-Object { $_ -ne '''' }); $at = 0 }; [void]$f.Seek($at, ''Begin''); $b = [byte[]]::new($len - $at); $r = 0;',
            'while ($r -lt $b.Length) { $x = $f.Read($b, $r, $b.Length - $r); if ($x -le 0) { break }; $r += $x };',
            '$e = if ($r -gt 0) { [Array]::LastIndexOf($b, [byte]10, $r - 1) } else { -1 }; if ($e -lt 0) { return @{ At = $at; Lines = $old } };',
            '@{ At = $at + $e + 1; Lines = $old + @([Text.Encoding]::UTF8.GetString($b, 0, $e).TrimEnd([char]13) -split ''\r?\n'') } } finally { $f.Dispose() } };',
            'function Get-Stamp($x) { if ([string]$x -match ''^\[\s*(\d+\.\d+)\]'') { [double]$Matches[1] } else { -1.0 } };',
            '$q0 = Get-Queued; ''HWFQ-TDR baseline: queued in this device instance, each source summed over its layers: {0}'' -f $(if ($q0.Count) { @($q0.Keys | Sort-Object | ForEach-Object { ''source {0} {1}'' -f $_, $q0[$_] }) -join '', '' } else { ''none'' });',
            '$job = Start-Job -ScriptBlock { param($p) foreach ($k in 1..6) { & $p -hwfq *> $null } } -ArgumentList ''{probe}\d3d11probe.exe'';',
            '$g = Get-Grown $q0 $q0; $hit = $false; $end = (Get-Date).AddSeconds(45);',
            'while ((Get-Date) -lt $end) { Start-Sleep -Seconds 3; $g = Get-Grown $q0 (Get-Queued); if ($g.D -ge 60) { $hit = $true; break } };',
            'if ($hit) { ''HWFQ-TDR queued {0} -> {1} on source {2} (all layers): the queue is in steady use, d3d12probe -hang follows'' -f $g.A, $g.B, $g.S;',
            '$at = (Read-From -1).At; $after = [Collections.Generic.List[string]]::new();',
            '$env:RK_D3D12 = ''1''; $h = & ''{pkg}\d3d12probe.exe'' -hang 2>&1; ''HWFQ-TDR d3d12probe -hang exit {0}'' -f $LASTEXITCODE;',
            '$h | Where-Object { $_ -match ''^(D12P-HANG \S+ step=(hang_submit|fence_wait|removed_reason) |TEST .* FAIL|RESULT )'' };',
            '$n = @($h | Where-Object { $_ -match ''^D12P-HANG \S+ step=removed_reason PASS .*\bname=device_(?:reset|hung)\b'' }).Count; $w = [Diagnostics.Stopwatch]::StartNew(); $r = 0;',
            'while ($true) { $p = Read-From $at; $at = $p.At; $after.AddRange([string[]]$p.Lines); $r += @($p.Lines | Where-Object { $_ -match ''tdr: RestartFromTimeout done'' }).Count; if ($r -ge $n -or $w.Elapsed.TotalSeconds -ge 65) { break }; Start-Sleep -Seconds 1 };',
            '''HWFQ-TDR {0} RestartFromTimeout done line(s) after the -hang for {1} adapter(s) with device_reset, waited {2:N0} s'' -f $r, $n, $w.Elapsed.TotalSeconds;',
            '$k = 0; $m = 0; $lb = ''the -hang''; foreach ($x in $after) { $s = Get-Stamp $x;',
            'if ($x -match ''tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL \(escalate'') { $m = 0; $lb = ''the escalate line at {0:F6}'' -f $s }',
            'elseif ($x -match ''disp\.hwfq: source \d+ layer \d+ log buffer released'') { $m++ }',
            'elseif ($x -match ''\] E tdr: ResetFromTimeout: '') { $k++; ''HWFQ-RELEASE reset {0} at {1:F6}: {2} log buffer released line(s) after {3}'' -f $k, $s, $m, $lb; $m = 0; $lb = ''the previous reset at {0:F6}'' -f $s } };',
            'if ($k -eq 0) { ''HWFQ-RELEASE no E tdr: ResetFromTimeout line after the -hang'' };',
            '$t = @(Read-Tail 64MB); $i0 = 0; for ($i = $t.Count - 1; $i -ge 0; $i--) { if ($t[$i] -match ''\] I rk3588gpu \S+ loaded \(WDDM'') { $i0 = $i; break } };',
            '$fl = -1; for ($i = $i0; $i -lt $t.Count; $i++) { if ($t[$i] -match ''disp\.hwfq: source all queue flushed \(tdr reset\)'') { $fl = $i; break } };',
            '$e = -1; if ($fl -ge 0) { for ($i = $fl; $i -ge $i0; $i--) { if ($t[$i] -match ''\] E tdr: ResetFromTimeout: '') { $e = $i; break } } };',
            'if ($fl -lt 0) { ''HWFQ-ORDER no disp.hwfq: source all queue flushed (tdr reset) line in this device instance (last 64 MB of the kernel log): flush line missing'' }',
            'elseif ($e -lt 0) { ''HWFQ-ORDER no E tdr: ResetFromTimeout line before the flush line in this device instance: reset line missing'' }',
            'else { $n = $t.Count; for ($i = $e + 1; $i -lt $t.Count; $i++) { if ($t[$i] -match ''\] E tdr: ResetFromTimeout: '') { $n = $i; break } };',
            '$ss = -1; for ($i = $e; $i -lt $n; $i++) { if ($t[$i] -match ''disp\.tdr: scanout stop \(tdr reset\)'') { $ss = $i; break } };',
            '$w = if ($ss -lt 0) { ''scanout stop line missing'' } elseif ($fl -lt $ss) { ''flush before scanout stop'' } else { ''scanout stop before flush'' };',
            '$so = if ($ss -lt 0) { ''none'' } else { $ss - $e };',
            '''HWFQ-ORDER flush line {0}, first scanout stop line {1} (counted from the ResetFromTimeout line of the reset that flushed the queue, up to the next one): {2}'' -f ($fl - $e), $so, $w } }',
            'else { ''HWFQ-TDR queued {0} -> {1} on source {2} (all layers) within 45 s: no hang injected, the flip queue was not in steady use'' -f $g.A, $g.B, $g.S };',
            'Stop-Job $job -ErrorAction SilentlyContinue; Remove-Job $job -Force -ErrorAction SilentlyContinue;',
            'Get-Process d3d11probe -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue; ''HWFQ-TDR done''') }
        @{ Name = 'post-snap'; Action = 'linkr-snap' }
        @{ Name = 'post-disp'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'disp'); TimeoutSec = 120 }
        @{ Name = 'stop'; Action = 'restart-gpu' }
      )
      SkipWhen = @(
        @{ Id = 'idle'; From = 'scene'; Present = @('no hang injected')
          Text = 'the flip queue was not in steady use during -hwfq (queued of every source, summed over its layers, grew by less than 60 within 45 s), so no full reset was injected' }
      )
      # 计数的来由同 tdr-flush。
      Extract  = @(
        @{ Name = 'hung'; From = 'scene'; Pattern = '^D12P-HANG (?<hung>a\d+) step=hang_submit PASS '; Min = 0 }
        @{ Name = 'lost'; From = 'scene'; Pattern = '^D12P-HANG (?<lost>a\d+) step=removed_reason PASS .*\bname=device_(?:reset|hung)\b'; Min = 0 }
      )
      Checks   = @(
        @{ Id = 'level'; From = 'r:klog'; Kind = 'match'; Pattern = '\] I rk3588gpu 32\.\S+ loaded \(WDDM 3\.2 ' }
        @{ Id = 'engine-reset'; From = 'r:klog'; Kind = 'match'; Pattern = 'start device: engine reset 0 \(EngineReset; ' }
        @{ Id = 'compute'; From = 'compute'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0' }
        @{ Id = 'hang'; From = 'scene'; Kind = 'match'; Pattern = '^D12P-HANG a\d+ step=hang_submit PASS ' }
        # 每个挂起的适配器都要被告知设备已丢（device_reset 或 device_hung）：拿到 S_OK 说明那一次挂起没有引出复位
        # （驱动没有报超时），复位与重启的计数按被告知的那个数判，这一条判出少了的那些。
        @{ Id = 'removed'; From = 'scene'; Kind = 'match'; Count = '{#hung}'; Pattern = '^D12P-HANG a\d+ step=removed_reason PASS .*\bname=device_(?:reset|hung)\b' }
        # 逐条的移除码（reset 还是 hung），只记录：判据要的是"被告知"，两个码各是哪种现场由回看这一行看。
        @{ Id = 'removed-codes'; From = 'scene'; Kind = 'info'; Pattern = '^D12P-HANG a\d+ step=removed_reason ' }
        @{ Id = 'escalate'; From = 'scene:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL \(escalate to adapter reset\)' }
        @{ Id = 'reset'; From = 'scene:klog'; Kind = 'match'; Count = '{#lost}'; Pattern = 'tdr: ResetFromTimeout done' }
        @{ Id = 'per-hang'; From = 'scene:klog'; Kind = 'match'; Count = '{#lost}'; Pattern = '\] E tdr: ResetFromTimeout: ' }
        # 复位时队列按规范为空（同 tdr-flush 的 released）；清空行与先后只记录，先后由 L2 单测证。
        @{ Id = 'released'; From = 'scene'; Kind = 'match'; Count = '{#lost}'; Pattern = '^HWFQ-RELEASE reset \d+ at \S+: [1-9]\d* log buffer released line' }
        @{ Id = 'release-lines'; From = 'scene'; Kind = 'info'; Pattern = '^HWFQ-RELEASE ' }
        @{ Id = 'flush'; From = 'scene:klog'; Kind = 'info'; Pattern = 'disp\.hwfq: source all queue flushed \(tdr reset\)' }
        @{ Id = 'order'; From = 'scene'; Kind = 'info'; Pattern = '^HWFQ-ORDER ' }
        @{ Id = 'latched'; From = 'scene:klog'; Kind = 'match'; Pattern = 'disp\.tdr: scanout stop \(tdr reset\): \d+ window\(s\) closed.*, latched\s*$' }
        @{ Id = 'not-latched'; From = 'scene:klog'; Kind = 'absent'; Pattern = 'disp\.tdr: scanout stop \(tdr reset\): .*, NOT latched(, the read may miss |\s*$)' }
        @{ Id = 'pending'; From = 'scene:klog'; Kind = 'info'; Pattern = 'disp\.tdr: scanout stop \(tdr reset\): cfg_done pending .* before the window read' }
        @{ Id = 'vopmmu'; From = 'scene:klog'; Kind = 'absent'; Pattern = 'vopmmu: grp[01] fault:' }
        @{ Id = 'overlap'; From = 'scene:klog'; Kind = 'absent'; Pattern = 'overlaps active scanout' }
        @{ Id = 'restart'; From = 'scene:klog'; Kind = 'match'; Count = '{#lost}'; Pattern = 'tdr: RestartFromTimeout done' }
        # 复位前后接着显示器的口与两个源的扫描地址，只记录：读到几个口就是几个口，不预设。
        @{ Id = 'ports-before'; From = 'pre-disp'; Kind = 'info'; Pattern = '^\s*connected ' }
        @{ Id = 'ports-after'; From = 'post-disp'; Kind = 'info'; Pattern = '^\s*connected ' }
        @{ Id = 'scan-before'; From = 'pre-disp'; Kind = 'info'; Pattern = '^\s*scan ' }
        @{ Id = 'scan-after'; From = 'post-disp'; Kind = 'info'; Pattern = '^\s*scan ' }
        @{ Id = 'booted'; From = 'stop:klog'; Kind = 'match'; Pattern = 'fw: MCU booted after' }
      )
    }
  )
}
