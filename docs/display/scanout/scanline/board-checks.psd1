# 扫描行查询的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节。
# 期望值不写死显示器的个数与分辨率：探针对本适配器的每条活动路径各写一行
# “scanline: target <t> source <s> active <M> total <T> …(QueryDisplayConfig)”，对实际取样的每个目标另写一行
# “scanline: target <t> source <s> samples <n> span …”。判据只对取样的目标展开，从它的 QueryDisplayConfig 行取 M 与 T。
# 复制拓扑时两个目标共用一个源，查询只带源号，探针对一个源只取样一次并写明读数判给哪个目标：
# 只有这个目标有取样行与 TEST 行，另一个目标不出判据。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema   = 1
  Module   = 'DSP-SCAN-SLINE'
  Title    = 'GetScanLine on every sampled display target'
  Minutes  = 1
  # 探针不创建窗口，不改画面。
  Visible  = 'none'
  Needs    = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'at least one active display path on this adapter (a sink on any port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (QueryDisplayConfig sees the desktop paths only there)' }
  )
  Why      = 'platform constraint: the driver logs the scanline line once per target every 2 s (time based, not once per calling process any more); this step samples 12000 times, about 3 s per target, so the line always lands in this step kernel log window'
  Steps    = @(
    # 取样 12000 次、两次之间自旋 250 µs，每个目标约 3 秒（探针的 -Samples 缺省 400 次只有 0.1 秒）。这一步要比驱动每口
    # 2 秒的日志限频间隔长（driver\dispout_flip.c 的 RKG_DISP_SCAN_LOG_GAP_MS = 2000），本步窗口的内核日志里才必有一行。
    # 不再先重启一次 GPU 设备：时间限频不看"加载后第一次"，重启省下约 20 秒（12-13 ba8f 批重启后窗口仍是 0 字节）。
    @{ Name = 'scanline'; Session = 'console'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('scanline', '-Samples', '12000'); TimeoutSec = 60; KernelLog = $true }
  )
  SkipWhen = @(
    # 旧探针在复制拓扑下对同一个源取样两遍，把第二遍的读数按另一个目标的时序判，结果是误判。认法：同一个源号出现在
    # 两条 QueryDisplayConfig 行，而全文没有“feeds targets”行。单目标与扩展拓扑下新旧探针的输出相同，不在此列。
    @{ Id = 'old-probe'; From = 'scanline'
      Present = @('(?m)^scanline: target \d+ source (\d+) active [^\n]*\(QueryDisplayConfig\)$.*^scanline: target \d+ source \1 active [^\n]*\(QueryDisplayConfig\)$')
      Absent = @('feeds targets')
      Text = 'the output is from an old kmtprobe without the clone topology fix: two paths share one source and there is no "feeds targets" line, so these checks do not apply; run it again with a kmtprobe that has the fix' }
  )
  Extract  = @(
    @{ Name = 'path'; From = 'scanline'
      Pattern = '^scanline: target (?<target>\d+) source \d+ active (?<active>\d+) total (?<total>\d+) refresh \S+ \(QueryDisplayConfig\)' }
    # 实际取样的目标，并入它的 QueryDisplayConfig 行的 active 与 total。
    @{ Name = 'sampled'; From = 'scanline'; Join = 'path'; On = 'target'
      Pattern = '^scanline: target (?<target>\d+) source \d+ samples \d+ span ' }
  )
  Checks   = @(
    @{ Id = 't{target}.calls'; ForEach = 'sampled'; From = 'scanline'; Kind = 'match'; Count = 1
      Pattern = '^TEST scanline\.t{target}\.calls PASS ' }
    # 行号的上限是有效高减一：探针写出的 active 要等于系统报告的有效高。
    @{ Id = 't{target}.range'; ForEach = 'sampled'; From = 'scanline'; Kind = 'match'; Count = 1
      Pattern = '^TEST scanline\.t{target}\.range PASS min=\d+ max=\d+ active={active}$' }
    @{ Id = 't{target}.vblank'; ForEach = 'sampled'; From = 'scanline'; Kind = 'match'; Count = 1
      Pattern = '^TEST scanline\.t{target}\.vblank PASS ' }
    @{ Id = 't{target}.monotonic'; ForEach = 'sampled'; From = 'scanline'; Kind = 'match'; Count = 1
      Pattern = '^TEST scanline\.t{target}\.monotonic PASS ' }
    @{ Id = 't{target}.wraps'; ForEach = 'sampled'; From = 'scanline'; Kind = 'match'; Count = 1
      Pattern = '^TEST scanline\.t{target}\.wraps PASS ' }
    # 探针末行 RESULT pass=<N> fail=<M> skip=<K> exit=<E>：要求 fail 与 exit 为 0，pass 不少于 1。
    # 不加 AllowZeroPass：Needs 已要求至少一条活动路径与控制台会话，此时探针至少判一个目标；
    # pass 为 0 说明一个目标都没有判（全部跳过），不能视为通过。
    @{ Id = 'result'; From = 'scanline'; Kind = 'probe-result' }
    # 取样次数与时长：12000 次、两次之间自旋 250 µs，约 3 秒，比驱动每口 2 秒的日志限频间隔长，下面的 t{target}.klog 才
    # 保证有行。次数也判（不只看有那一行）：改到 8000 次及以下（约 2 秒及以下）时先在这里 FAIL，不必等内核日志那一条。
    @{ Id = 't{target}.dwell'; ForEach = 'sampled'; From = 'scanline'; Kind = 'match'; Count = 1
      Pattern = '^scanline: target {target} source \d+ samples 12000 span ' }
    # 驱动为每个目标记的一行（driver\dispout_flip.c 的 RkgDispGetScanLine）：有效高与总行数要等于系统报告的值。
    # 驱动按时间限频——同一目标每 2 秒最多一行（RKG_DISP_SCAN_LOG_GAP_MS = 2000），不按调用进程：这个 DDI 不在探针的
    # 进程上下文里进来，按进程记时换进程、重启设备都换不出一行（12-13 ba8f 批窗口 0 字节，探针 10 项全过）。
    # 总行数与有效行数这两个数的出处是探针自己的 QueryDisplayConfig 行（Extract path 的 active 与 total），内核这一行只
    # 用来核探针给不出的那一项：同一行末尾的 phase 是有效区起始行、vcnt 是记这一行时读的行计数，两者与 line 的对应关系
    # 只能从内核日志判（相位关系按 testing.md 开发板测试的第 5 步人工看）。
    @{ Id = 't{target}.klog'; ForEach = 'sampled'; From = 'scanline:klog'; Kind = 'match'
      Pattern = 'disp\.flip: scanline: target {target} vp \d+ line \d+ of {active} active \(total {total}, vsync period \d+ qpc, vblank [01], phase \d+ vcnt \d+\)' }
    @{ Id = 'klog.na'; From = 'scanline:klog'; Kind = 'absent'; Pattern = 'scanline not available' }
    @{ Id = 'rate'; From = 'scanline'; Kind = 'info'; Pattern = '^scanline: target \d+ rate ' }
    @{ Id = 'clone'; From = 'scanline'; Kind = 'info'; Pattern = '^scanline: (source \d+ feeds targets|target \d+ shares source) ' }
  )
}
