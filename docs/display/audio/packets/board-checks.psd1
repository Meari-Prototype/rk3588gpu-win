# 音频包与时钟再生（N 与 CTS）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板切片”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片要人在场听声音（attended），带 Attended，不进入无人值守批次。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 判的是 4K60（字符率 594 000 kHz）播放测试音有杂音：N 10240 加控制器测量 CTS 的旧做法改掉之后没有人听测，冷开机之后的播放也没有验证。驱动现在按 platform.md 的推荐表固定写入 N 6144 与
# CTS 594 000（148 500 kHz 一档是 6144 与 148 500），结论行是
# `disp.audio: port N config: audio packets on at 594000 khz (fs 48000 hz, n 6144, cts 594000 fixed, hdmi spec table row; …)`，
# 其后一行回读两个寄存器与 I2S 的 MCLK 选择器。杂音本身只有人耳能判，所以切片标 Attended、由人答“清楚/有杂音”；
# 判据只判驱动侧的读数：N 与 CTS 取推荐表里那一行的值、写法是 fixed、回读的 N 与 CTS 与之相同且 override 为 1。
#
# 两个时序不写死分辨率：板上脚本 audio-listen.ps1 用 display-mode.ps1 -ListModes 取模式表，hi 取像素数最多的一条、
# lo 取像素数不超过它四分之一的一条里像素数最多的那条（4K60 与 1080p60 正是这样一对，字符率 594 000 与 148 500 kHz）。
# 换时序之后驱动才写结论行，脚本等这一行并转出 AUD-CFG 与 AUD-CHK 两行；整板重启之后的那一次配置由 play -ReadAudio
# 从日志里读出来（开机后第一次提交就配置，见 testing.md 第 10 条）。
@{
  Schema  = 2
  Module  = 'DSP-AUD-PKT'
  Title   = 'Audio packets: N and CTS from the recommendation table at the 4K60 and the 1080p60 character rate, listened to before and after a cold boot'
  Minutes = 10
  # 换模式让屏幕黑一下再恢复，每次动作只黑一次（不是周期性的画面），声音不画屏：不出画面。
  Visible = 'none'
  # README 没有“代码位置”表，本模块的源文件在这里列出：纯函数与常量在头文件，执行入口在 .c；
  # 判据另用随包带走的板上脚本 audio-listen.ps1 选时序与放测试音（它按包根取 display-topo.ps1 与 display-mode.ps1）。
  Paths   = @('driver/dispout_audio.h', 'driver/dispout_audio.c', 'tools/board/audio-listen.ps1')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'a display on an HDMI port of this driver (the audio packets are written for the port that shows the desktop)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the tone plays on its default output endpoint and the mode changes need it)' }
  )
  # 有人到场之前先核对：GPU 设备在位，且第一个 HDMI 口在扫出桌面（没有显示器时不叫人到场）。
  Preflight = @{
    Steps  = @(
      @{ Name = 'device'; Action = 'pnp-check' }
      @{ Name = 'port0'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
        Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | ForEach-Object { "$_" })
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'PORT0 none: display-topo -Mode query lists no HDMI target of this driver'; return }
$rx = '^path\[\d+\] rk=yes .* target=' + $t0 + ' active=True .* gdi=(?<g>\S+)'
foreach ($l in $q) { if ($l -match $rx) { 'PORT0 ' + $t0 + ' gdi=' + $Matches['g']; return } }
'PORT0 none: the first HDMI port has no active path, it does not show the desktop'
'@) }
    )
    Checks = @(
      @{ Id = 'device'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      @{ Id = 'port0'; From = 'port0'; Kind = 'match'; Pattern = '^PORT0 [0-9]+ gdi=\S+' }
      @{ Id = 'port0.none'; From = 'port0'; Kind = 'absent'; Pattern = '^PORT0 none' }
    )
  }
  Slices  = @(
    # testing.md“开发板切片 › listen”的六步：低时序放 60 秒、高时序放 60 秒、整板重启、开机后再放 60 秒。
    # 每一步换时序之后都读那一次换模式写下的结论行与核对行，重启那一步之后读开机那一次配置。
    @{
      Name     = 'listen'
      Seconds  = 540
      Why      = 'subject under test: the cold boot is what the last tone judges (the driver configures the audio packets on the first commit after boot, testing.md step 10); three 60 s tones are the listening windows the maintainer needs, two mode changes cost a submit and a read-back (25 to 45 s measured for console steps of this module), and the board reboot waits for Windows to come back (about 180 s measured in DSP-HDM-P0SW:clone-oversize)'
      Attended = 'Listen to the desktop HDMI display: the test audio (the desktop audio file, else a 1 kHz tone) plays a minute at the quarter-size mode, the largest mode and after a reboot; answer clear or has noise.'
      Steps    = @(
        # 低时序：四分之一像素数以下的那一档（1080p60 一类，字符率 148 500 kHz）。脚本选、提交，再等驱动的结论行。
        @{ Name = 'mode-lo'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-File', '{pkg}\audio-listen.ps1', '-Action', 'modes', '-Which', 'lo') }
        # 放 60 秒测试音：桌面上放好的音频文件，没有时是 1 kHz 单音。MAINTAINER 一行写在放音之前，据此知道现在是哪一档时序。
        @{ Name = 'tone-lo'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150
          Args = @('-NoProfile', '-Command', @'
'MAINTAINER-TONE-1 the test audio now plays for a minute at the quarter-size mode of the display (char rate 148 500 kHz); say whether it is clear or has noise'
& '{pkg}\audio-listen.ps1' -Action play -Seconds 60
'@) }
        # 高时序：像素数最多的一条（4K60 一类，字符率 594 000 kHz）。
        @{ Name = 'mode-hi'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-File', '{pkg}\audio-listen.ps1', '-Action', 'modes', '-Which', 'hi') }
        @{ Name = 'tone-hi'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150
          Args = @('-NoProfile', '-Command', @'
'MAINTAINER-TONE-2 the test audio now plays for a minute at the largest mode of the display (char rate 594 000 kHz); say whether it is clear or has noise'
& '{pkg}\audio-listen.ps1' -Action play -Seconds 60
'@) }
        # 整板重启：开机之后的那一次配置与播放才是还没有验证过的情形。
        @{ Name = 'reboot'; Action = 'reboot' }
        # 开机之后放一次：先读日志里开机那一次配置的结论行与核对行，再放 60 秒。
        @{ Name = 'tone-cold'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150
          Args = @('-NoProfile', '-Command', @'
'MAINTAINER-TONE-3 the board has just booted; the test audio now plays for a minute as the display came up; say whether it is clear or has noise'
& '{pkg}\audio-listen.ps1' -Action play -Seconds 60 -ReadAudio
'@) }
      )
      Extract  = @(
        # platform.md 的推荐表，48 kHz 那一列，每行“字符率 N CTS”。表里只有 74.25/1.001 MHz 的 32 kHz 一格要控制器测量；
        # 48 kHz 的每一格都是整数 CTS，本驱动的字符率按 10 kHz 的整数倍取值，所以每一档都固定写入。
        @{ Name = 'tab'; Pattern = '^(?<khz>[0-9]+) (?<tn>[0-9]+) (?<tcts>[0-9]+)$'
          Rows = @(
            '25175 6864 28125'
            '25200 6144 25200'
            '27000 6144 27000'
            '27027 6144 27027'
            '54000 6144 54000'
            '54054 6144 54054'
            '74176 11648 140625'
            '74250 6144 74250'
            '148352 5824 140625'
            '148500 6144 148500'
            '296703 5824 281250'
            '297000 5120 247500'
            '593407 5824 562500'
            '594000 6144 594000'
          ) }
        # 三处读数各一对：结论行（N、CTS、写法）与核对行（回读的 N、CTS、override 与 MCLK）。
        # 字符率不在推荐表里时取不到表里那一行，按 Premise 判 INVALID 并写出读到的字符率，不判 FAIL。
        @{ Name = 'acr_lo'; From = 'mode-lo'; Join = 'tab'; On = 'khz'; Min = 1
          Premise = 'The character rate of the quarter-size timing is a row of the HDMI recommendation table (platform.md): the slice sets an HDMI/CTA mode of the display that shows the desktop.'
          Pattern = '^AUD-CFG port=(?<port>[0-9]+) khz=(?<khz>[0-9]+) fs=(?<fs>[0-9]+) n=(?<n>[0-9]+) cts=(?<cts>[0-9]+) how=(?<how>[a-z ]+) calc=(?<calc>[0-9]+) rem=(?<rem>[0-9]+) writes=(?<writes>[0-9]+)$' }
        @{ Name = 'chk_lo'; From = 'mode-lo'; Join = 'acr_lo'; On = 'khz'; Min = 1
          Premise = 'The audio config line and its readback line name one recommendation-table row (platform.md), so both lines are judged against it.'
          Pattern = '^AUD-CHK port=(?<port>[0-9]+) khz=(?<khz>[0-9]+) n=(?<n>[0-9]+) cts=(?<cts>[0-9]+) override=(?<ovr>[0-9]+) mclk=(?<mclk>.+)$' }
        @{ Name = 'acr_hi'; From = 'mode-hi'; Join = 'tab'; On = 'khz'; Min = 1
          Premise = 'The character rate of the largest timing is a row of the HDMI recommendation table (platform.md): the slice sets an HDMI/CTA mode of the display that shows the desktop.'
          Pattern = '^AUD-CFG port=(?<port>[0-9]+) khz=(?<khz>[0-9]+) fs=(?<fs>[0-9]+) n=(?<n>[0-9]+) cts=(?<cts>[0-9]+) how=(?<how>[a-z ]+) calc=(?<calc>[0-9]+) rem=(?<rem>[0-9]+) writes=(?<writes>[0-9]+)$' }
        @{ Name = 'chk_hi'; From = 'mode-hi'; Join = 'acr_hi'; On = 'khz'; Min = 1
          Premise = 'The audio config line and its readback line name one recommendation-table row (platform.md), so both lines are judged against it.'
          Pattern = '^AUD-CHK port=(?<port>[0-9]+) khz=(?<khz>[0-9]+) n=(?<n>[0-9]+) cts=(?<cts>[0-9]+) override=(?<ovr>[0-9]+) mclk=(?<mclk>.+)$' }
        @{ Name = 'acr_cold'; From = 'tone-cold'; Join = 'tab'; On = 'khz'; Min = 1
          Premise = 'The character rate of the timing the display came up with after the reboot is a row of the HDMI recommendation table (platform.md).'
          Pattern = '^AUD-CFG port=(?<port>[0-9]+) khz=(?<khz>[0-9]+) fs=(?<fs>[0-9]+) n=(?<n>[0-9]+) cts=(?<cts>[0-9]+) how=(?<how>[a-z ]+) calc=(?<calc>[0-9]+) rem=(?<rem>[0-9]+) writes=(?<writes>[0-9]+)$' }
        @{ Name = 'chk_cold'; From = 'tone-cold'; Join = 'acr_cold'; On = 'khz'; Min = 1
          Premise = 'The audio config line and its readback line name one recommendation-table row (platform.md), so both lines are judged against it.'
          Pattern = '^AUD-CHK port=(?<port>[0-9]+) khz=(?<khz>[0-9]+) n=(?<n>[0-9]+) cts=(?<cts>[0-9]+) override=(?<ovr>[0-9]+) mclk=(?<mclk>.+)$' }
      )
      Checks   = @(
        # 三处读数：N 与 CTS 取推荐表那一行、余数为 0、CTS 固定写入（不是交给控制器测量），且按标称字符率算出的
        # CTS 就是字符率本身（integral，remainder 0）。控制器的实测值只在表里 CTS 不是整数的一格出现，这个切片里
        # 出现的写法必须是 fixed；出现 measured by the controller 时下面三条都不成立，原文写出驱动报的那一行。
        @{ Id = 'lo.n'; From = 'mode-lo'; Kind = 'match'; ForEach = 'acr_lo'
          Pattern = '^AUD-CFG port={port} khz={khz} fs={fs} n={tn} cts={tcts} how=fixed calc={khz} rem=0 writes=[1-9][0-9]*$' }
        @{ Id = 'lo.readback'; From = 'mode-lo'; Kind = 'match'; ForEach = 'chk_lo'
          Pattern = '^AUD-CHK port={port} khz={khz} n={tn} cts={tcts} override=1 mclk=\S+ ' }
        @{ Id = 'hi.n'; From = 'mode-hi'; Kind = 'match'; ForEach = 'acr_hi'
          Pattern = '^AUD-CFG port={port} khz={khz} fs={fs} n={tn} cts={tcts} how=fixed calc={khz} rem=0 writes=[1-9][0-9]*$' }
        @{ Id = 'hi.readback'; From = 'mode-hi'; Kind = 'match'; ForEach = 'chk_hi'
          Pattern = '^AUD-CHK port={port} khz={khz} n={tn} cts={tcts} override=1 mclk=\S+ ' }
        @{ Id = 'cold.n'; From = 'tone-cold'; Kind = 'match'; ForEach = 'acr_cold'
          Pattern = '^AUD-CFG port={port} khz={khz} fs={fs} n={tn} cts={tcts} how=fixed calc={khz} rem=0 writes=[1-9][0-9]*$' }
        @{ Id = 'cold.readback'; From = 'tone-cold'; Kind = 'match'; ForEach = 'chk_cold'
          Pattern = '^AUD-CHK port={port} khz={khz} n={tn} cts={tcts} override=1 mclk=\S+ ' }
        # 流的采样率：核对行的末句是 12.288 MHz 的链（256 x 48000 hz）时流的采样率就是 48 kHz，N 与 CTS 按 48 kHz
        # 算才对得上；末句是 `the i2s rate is not confirmed` 时先查测试 ACPI 表的 _INI（platform.md“时钟与复位”）。
        @{ Id = 'lo.mclk'; From = 'mode-lo'; Kind = 'match'; ForEach = 'chk_lo'; Pattern = 'mclk=\S.* = 256 x 48000 hz, the i2s stream is 48000 hz$' }
        @{ Id = 'hi.mclk'; From = 'mode-hi'; Kind = 'match'; ForEach = 'chk_hi'; Pattern = 'mclk=\S.* = 256 x 48000 hz, the i2s stream is 48000 hz$' }
        @{ Id = 'cold.mclk'; From = 'tone-cold'; Kind = 'match'; ForEach = 'chk_cold'; Pattern = 'mclk=\S.* = 256 x 48000 hz, the i2s stream is 48000 hz$' }
        # 读不到结论行时说清楚读到了什么：脚本写 AUD-NONE 的第一行。
        @{ Id = 'lo.skip'; From = 'mode-lo'; Kind = 'info'; Pattern = '^AUD-NONE ' }
        @{ Id = 'cold.skip'; From = 'tone-cold'; Kind = 'info'; Pattern = '^AUD-NONE ' }
        # 听到的是哪一段：三段各留一行，原文带这一档的字符率。
        @{ Id = 'tone.1'; From = 'tone-lo'; Kind = 'info'; Pattern = '^MAINTAINER-TONE-1 ' }
        @{ Id = 'tone.2'; From = 'tone-hi'; Kind = 'info'; Pattern = '^MAINTAINER-TONE-2 ' }
        @{ Id = 'tone.3'; From = 'tone-cold'; Kind = 'info'; Pattern = '^MAINTAINER-TONE-3 ' }
        # 三段都真的放完了：脚本末行 TONE-DONE，时长各 60 秒。
        @{ Id = 'played.1'; From = 'tone-lo'; Kind = 'match'; Pattern = '^TONE-DONE seconds=60$' }
        @{ Id = 'played.2'; From = 'tone-hi'; Kind = 'match'; Pattern = '^TONE-DONE seconds=60$' }
        @{ Id = 'played.3'; From = 'tone-cold'; Kind = 'match'; Pattern = '^TONE-DONE seconds=60$' }
      )
    }
  )
}
