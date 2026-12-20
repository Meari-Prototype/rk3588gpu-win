# 输入音频的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'HRX-CAP-AUD'
  Title   = 'HDMI input audio: without a source the endpoint records silence, with a source the driver hears it and records it, and its shutdown line closes the log of each boot.'
  Minutes = 8
  Visible = 'none'
  Slices  = @(
    # 关机通知（默认不重启）：读跨开机追加的日志 C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log。最后一次
    # 'hdmirxaud: driver entry' 是本次开机的第一批行，紧在它前面的一行就是上一次开机落盘的最后一行，打印成
    # PREV-LAST <原文>。前提：本次开机已有 entry（日志最后写入晚于本次开机）；上一次正常关机（前一行是驱动在关机
    # 通知里写的那一行）；上一次开机的 hdmirxaud 版本等于现装版本（现装版本取 rk3588hdmirxaud.sys 的文件版本，日志
    # entry 行没有版本时记 absent）。任一前提不满足就只出 SKIP 并带读数，不重启：需要一次重启或合组重启作为补证。
    # 可选切片 shutdown-reboot（Attended，不进日常批次）在前提不成立时整板重启一次再判同一组行。
    # 每秒行与 Checks 的写法见下；shutdown 一项的 Pattern 是驱动在关机通知里写的那一行的原文（aud_driver.c 的
    # AudEvtWdmIrpPreprocessShutdown）。
    @{
      Name    = 'shutdown-log'
      Title   = 'hdmirxaud: the shutdown notification line is the last line of the previous boot in the log file'
      Minutes = 1
      Seconds = 20
      Steps   = @(
        @{ Name = 'prev'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log''; $d = ''C:\Windows\System32\drivers\rk3588hdmirxaud.sys''; $l = @(Get-Content -LiteralPath $f); $e = @($l | Select-String -SimpleMatch ''hdmirxaud: driver entry''); $i = $(if ($e.Count) { $e[-1].LineNumber } else { 0 }); $j = $(if ($e.Count -ge 2) { $e[-2].LineNumber } else { 0 }); if ($i -ge 1) { ''CURRENT-ENTRY '' + $l[$i - 1] } else { ''CURRENT-ENTRY none'' }; $b = $(try { (Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).LastBootUpTime } catch { [DateTime]::MinValue }); if ($i -ge 1 -and (Get-Item -LiteralPath $f).LastWriteTime -ge $b) { ''CURRENT yes'' } else { ''CURRENT no'' }; if ($i -gt 1) { ''PREV-LAST '' + $l[$i - 2] } else { ''PREV-LAST none'' }; if ($i -gt 1 -and $l[$i - 2] -like ''* hdmirxaud: shutdown notification: the log file is flushed and closed; later lines stay in the memory ring'') { ''PREV-OK yes'' } else { ''PREV-OK no'' }; $pv = ''absent''; if ($j -ge 1 -and $l[$j - 1] -match ''hdmirxaud: driver entry: version ([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)'') { $pv = $Matches[1] }; $ip = $(try { (Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588hdmirxaud'' -ErrorAction Stop).ImagePath } catch { '''' }); if ($ip -like ''\SystemRoot\*'') { $ip = Join-Path $env:SystemRoot $ip.Substring(12) }; if ($ip -and (Test-Path -LiteralPath $ip)) { $d = $ip }; $iv = ''absent''; if (Test-Path -LiteralPath $d) { $iv = (Get-Item -LiteralPath $d).VersionInfo.FileVersion }; ''PREV-VERSION '' + $pv; ''INSTALLED-VERSION '' + $iv; if ($pv -eq ''absent'' -or $iv -eq ''absent'') { ''VERSION absent'' } elseif ($pv -eq $iv) { ''VERSION match'' } else { ''VERSION mismatch prev='' + $pv + '' installed='' + $iv }') }
      )
      SkipWhen = @(
        @{ Id = 'current'; From = 'prev'; Present = @('(?m)^CURRENT no$')
          Text = 'no hdmirxaud entry of this boot is in the log; one reboot (or the group reboot) and run again'; Quote = '(?m)^CURRENT-ENTRY .*' }
        @{ Id = 'previous-boot'; From = 'prev'; Present = @('(?m)^PREV-OK no$')
          Text = 'the line before this boot''s entry is not the shutdown notification; one reboot (or the group reboot) and run again'; Quote = '(?m)^PREV-LAST .*' }
        @{ Id = 'version-absent'; From = 'prev'; Present = @('(?m)^VERSION absent$')
          Text = 'the previous boot''s entry line carries no hdmirxaud version; one reboot (or a group reboot) with a versioned entry line is needed'; Quote = '(?m)^(PREV-VERSION|INSTALLED-VERSION) .*' }
        @{ Id = 'version-mismatch'; From = 'prev'; Present = @('(?m)^VERSION mismatch ')
          Text = 'the previous boot ran another hdmirxaud version than the installed driver; one reboot is needed'; Quote = '(?m)^VERSION mismatch .*' }
      )
      Checks  = @(
        @{ Id = 'shutdown'; From = 'prev'; Kind = 'match'; Pattern = '^PREV-LAST .* hdmirxaud: shutdown notification: the log file is flushed and closed; later lines stay in the memory ring' }
        @{ Id = 'not-status'; From = 'prev'; Kind = 'absent'; Pattern = '^PREV-LAST .*audif: status: generation' }
        @{ Id = 'current'; From = 'prev'; Kind = 'match'; Pattern = '^CURRENT yes$' }
        @{ Id = 'version'; From = 'prev'; Kind = 'match'; Pattern = '^VERSION match$' }
        @{ Id = 'line'; From = 'prev'; Kind = 'info'; Pattern = '^PREV-LAST ' }
      )
    }
    # 可选补证：前提不成立时整板重启一次，再按 shutdown-log 的同一组行判。整板重启要有人在场（至少保持供电与网络），
    # 不进日常批次；声明 RebootShare = 'boot'，与同批其它声明同一合组名、开关组与包相同的切片合用一次整板重启。
    # 实测约 160 秒，预算 180 秒。
    @{
      Name        = 'shutdown-reboot'
      Title       = 'hdmirxaud: after one full board reboot, the shutdown notification line is the last line of the previous boot'
      Minutes     = 3
      Seconds     = 180
      RebootShare = 'boot'
      Why         = 'diagnostic: one full board reboot through tools\board\reboot-wait.sh before the log is read, to check a normal shutdown and the previous boot; measured 159.8 s; shares RebootShare = boot with other rebooting slices in the same batch'
      Attended = 'Keep the board powered and the network up while it reboots once.'
      Preflight = @{
        Steps = @(@{ Name = 'device'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 30
          Args = @('-NoProfile', '-Command', '$d = Get-PnpDevice -InstanceId ''ACPI\RKCP3008\0'' -ErrorAction SilentlyContinue; if ($d -and $d.Status -eq ''OK'') { ''DEVICE OK'' } else { ''DEVICE absent'' }') })
        Checks = @(@{ Id = 'device'; From = 'device'; Kind = 'match'; Pattern = '^DEVICE OK$' })
      }
      Steps   = @(
        @{ Name = 'reboot'; Action = 'reboot' }
        @{ Name = 'prev'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log''; $d = ''C:\Windows\System32\drivers\rk3588hdmirxaud.sys''; $l = @(Get-Content -LiteralPath $f); $e = @($l | Select-String -SimpleMatch ''hdmirxaud: driver entry''); $i = $(if ($e.Count) { $e[-1].LineNumber } else { 0 }); $j = $(if ($e.Count -ge 2) { $e[-2].LineNumber } else { 0 }); if ($i -ge 1) { ''CURRENT-ENTRY '' + $l[$i - 1] } else { ''CURRENT-ENTRY none'' }; $b = $(try { (Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).LastBootUpTime } catch { [DateTime]::MinValue }); if ($i -ge 1 -and (Get-Item -LiteralPath $f).LastWriteTime -ge $b) { ''CURRENT yes'' } else { ''CURRENT no'' }; if ($i -gt 1) { ''PREV-LAST '' + $l[$i - 2] } else { ''PREV-LAST none'' }; if ($i -gt 1 -and $l[$i - 2] -like ''* hdmirxaud: shutdown notification: the log file is flushed and closed; later lines stay in the memory ring'') { ''PREV-OK yes'' } else { ''PREV-OK no'' }; $pv = ''absent''; if ($j -ge 1 -and $l[$j - 1] -match ''hdmirxaud: driver entry: version ([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)'') { $pv = $Matches[1] }; $ip = $(try { (Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588hdmirxaud'' -ErrorAction Stop).ImagePath } catch { '''' }); if ($ip -like ''\SystemRoot\*'') { $ip = Join-Path $env:SystemRoot $ip.Substring(12) }; if ($ip -and (Test-Path -LiteralPath $ip)) { $d = $ip }; $iv = ''absent''; if (Test-Path -LiteralPath $d) { $iv = (Get-Item -LiteralPath $d).VersionInfo.FileVersion }; ''PREV-VERSION '' + $pv; ''INSTALLED-VERSION '' + $iv; if ($pv -eq ''absent'' -or $iv -eq ''absent'') { ''VERSION absent'' } elseif ($pv -eq $iv) { ''VERSION match'' } else { ''VERSION mismatch prev='' + $pv + '' installed='' + $iv }') }
      )
      SkipWhen = @(
        @{ Id = 'current'; From = 'prev'; Present = @('(?m)^CURRENT no$')
          Text = 'no hdmirxaud entry of this boot is in the log; one reboot (or the group reboot) and run again'; Quote = '(?m)^CURRENT-ENTRY .*' }
        @{ Id = 'previous-boot'; From = 'prev'; Present = @('(?m)^PREV-OK no$')
          Text = 'the line before this boot''s entry is not the shutdown notification; one reboot (or the group reboot) and run again'; Quote = '(?m)^PREV-LAST .*' }
        @{ Id = 'version-absent'; From = 'prev'; Present = @('(?m)^VERSION absent$')
          Text = 'the previous boot''s entry line carries no hdmirxaud version; one reboot (or a group reboot) with a versioned entry line is needed'; Quote = '(?m)^(PREV-VERSION|INSTALLED-VERSION) .*' }
        @{ Id = 'version-mismatch'; From = 'prev'; Present = @('(?m)^VERSION mismatch ')
          Text = 'the previous boot ran another hdmirxaud version than the installed driver; one reboot is needed'; Quote = '(?m)^VERSION mismatch .*' }
      )
      Checks  = @(
        @{ Id = 'shutdown'; From = 'prev'; Kind = 'match'; Pattern = '^PREV-LAST .* hdmirxaud: shutdown notification: the log file is flushed and closed; later lines stay in the memory ring' }
        @{ Id = 'not-status'; From = 'prev'; Kind = 'absent'; Pattern = '^PREV-LAST .*audif: status: generation' }
        @{ Id = 'current'; From = 'prev'; Kind = 'match'; Pattern = '^CURRENT yes$' }
        @{ Id = 'version'; From = 'prev'; Kind = 'match'; Pattern = '^VERSION match$' }
        @{ Id = 'line'; From = 'prev'; Kind = 'info'; Pattern = '^PREV-LAST ' }
      )
    }
    # 不接信号源的输入音频：设备 ACPI\RKCP3009\0 为 OK；按设备实例在 MMDevices 里找录音端点（所属设备去掉 "{n}." 前缀后
    # 等于 ACPI\RKCP3009\0），DeviceState 0x1、类型描述 HDMI Input、FormFactor 7；wasrec 按端点 ID 录 1 秒，退出码 0、帧数
    # 等于采样率 × 1；结论的音频一项不是 VALID 时录音全零、输入音频驱动日志在录音期间有 stream: mode: silence clock
    # started；输入音频驱动日志没有 E 行。格式表只记录。没有 INVALID 与 SKIP：接了信号源也照判（音频有效时流可以开 DMA，
    # 录音电平只记录）。依据见 testing.md 的"开发板判据切片"。
    @{
      Name    = 'idle'
      Title   = 'Without a source the HDMI input audio endpoint stays active and records one second of zeros from the silence clock.'
      Minutes = 1
      Seconds = 40
      Steps   = @(
        @{ Name = 'idle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'idle', '-Sec', '1') }
      )
      Checks  = @(
        @{ Id = 'pass'; From = 'idle'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'idle'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'idle'; Kind = 'info'; Pattern = '^HRXCHECK idle ' }
        @{ Id = 'endpoint'; From = 'idle'; Kind = 'info'; Pattern = '^IDLE (device|endpoint|audio) ' }
        @{ Id = 'wasrec'; From = 'idle'; Kind = 'info'; Pattern = '^WASREC ' }
        @{ Id = 'stream'; From = 'idle'; Kind = 'info'; Pattern = '^IDLE (stream|log|format list): ' }
        @{ Id = 'stat'; From = 'idle'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
    # 录音中停用采集设备：无人值守，要求信号源在送音频（原音频代号 VALID 0 或 NOT_PCM 4，否则 SKIP）。hrx-check 起
    # wasrec 录 12 秒，1 秒后读一次音频代号（应仍原值），pnputil /disable-device ACPI\RKCP3008\0，等 400 ms 读代号
    # （应变成非原值，或 readycode 5/6/7 时不可用）与日志（audif: status … valid 0、silence clock），再等 600 ms
    # /enable-device，1 秒后轮询代号回到原值（最多 10 秒）、日志有 valid 1 与 dma started（最多 5 秒）；另判录音不中断
    # （退出码 0、recorded 行在）、帧数等于采样率 × 12（差不超过一个 10 ms 包）、设备恢复为 OK、输入音频驱动没有 E 行。
    # 实测约 25 秒，预算 55 秒（DP-HDMI 源重锁加重绑音频约 7 秒）。
    @{
      Name    = 'audio-disable'
      Title   = 'The recording keeps running while the capture device is disabled and enabled; the audio code and the log show valid 1 -> 0 -> 1.'
      Minutes = 1
      Seconds = 55
      Steps   = @(
        @{ Name = 'disable'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'audio-disable', '-Sec', '12') }
      )
      SkipWhen = @(
        @{ Id = 'disable-invalid'; From = 'disable'; Present = @('(?m)^HRXCHECK audio-disable INVALID ')
          Text = 'audio-disable: a premise is not met (the ENV line gives the readings, for example the source audio changed)' }
        @{ Id = 'disable-skip'; From = 'disable'; Present = @('(?m)^HRXCHECK audio-disable SKIP ')
          Text = 'audio-disable: no valid audio source or the recording endpoint is not available (the SKIP line gives the readings)' }
      )
      Checks  = @(
        @{ Id = 'pass'; From = 'disable'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'disable'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'disable'; Kind = 'info'; Pattern = '^HRXCHECK audio-disable ' }
        @{ Id = 'device'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE device ' }
        @{ Id = 'audio'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE audio ' }
        @{ Id = 'wasrec'; From = 'disable'; Kind = 'info'; Pattern = '^WASREC ' }
        @{ Id = 'stream'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE (stream|log): ' }
        @{ Id = 'stat'; From = 'disable'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
    # 录音中做 EDID 音频变体 v4（SAD 只 44.1 kHz）与 v5（QS 0）：无人值守，要信号源。hrx-check 起 wasrec 录 10 秒，
    # 1 秒后 replug 200 4，约 3 秒读 ready 的 audio、hrxdiag audio 的采样率、hrxdiag signal 的音频 InfoFrame 与
    # audif: status / endpoint: format change；约 4 秒 replug 200 5，约 6 秒 replug 200 0 恢复（三次脉冲都在录音窗口内，
    # 超出记 ERR 与时刻）。驱动或源侧到 44100 判源跟随；源没换判 SKIP source ignored sample_rate；源侧 44100 而驱动仍
    # 48000 判 FAIL。v5 只记录；结束核对回到原采样率；录音帧数/退出码/无 E 行照判。实测约 25 秒，预算 40 秒。
    @{
      Name    = 'audio-edid'
      Title   = 'In the recording, the v4 EDID (44.1 kHz SAD only) makes the source follow and the default EDID restores the rate; v5 is recorded only.'
      Minutes = 1
      Seconds = 40
      Steps   = @(
        @{ Name = 'edid'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'audio-edid', '-Sec', '10') }
      )
      SkipWhen = @(
        @{ Id = 'edid-invalid'; From = 'edid'; Present = @('(?m)^HRXCHECK audio-edid INVALID ')
          Text = 'audio-edid: a premise is not met (the ENV line gives the readings, for example no source or no valid audio)' }
        @{ Id = 'edid-skip'; From = 'edid'; Present = @('(?m)^HRXCHECK audio-edid SKIP ')
          Text = 'audio-edid: the source ignored the sample rate EDID or the recording endpoint is not available (the SKIP line gives the readings)' }
      )
      Checks  = @(
        @{ Id = 'pass'; From = 'edid'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'edid'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'edid'; Kind = 'info'; Pattern = '^HRXCHECK audio-edid ' }
        @{ Id = 'device'; From = 'edid'; Kind = 'info'; Pattern = '^AUDIO-EDID device ' }
        @{ Id = 'replug'; From = 'edid'; Kind = 'info'; Pattern = '^REPLUG ' }
        @{ Id = 'reading'; From = 'edid'; Kind = 'info'; Pattern = '^AUDIO-EDID (v4|v5|restored|log|window): ' }
        @{ Id = 'wasrec'; From = 'edid'; Kind = 'info'; Pattern = '^WASREC ' }
        @{ Id = 'stat'; From = 'edid'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
    # 输入电平：只读驱动自己给出的结论。包根的 hrx-check.ps1 先跑 smoke（设备、开关、驱动结论与日志，不满足即停），
    # 再跑 audio：hrxdiag ready 的音频一项要有采样率（DVI 或信号源不送音频时判 SKIP 并写明）；wasrec 录 1 秒
    # （端点 HDMI Input (ROCK 5T HDMI Input)）；录音之后再读一次结论的电平一项（录音流的报告），缺时取输入音频驱动日志
    # 最后一行 stream: level:。驱动听到声音且录音峰值不是 -inf 时通过；驱动读到数字静音或平样本时判 INVALID，写明
    # 信号源在送静音；驱动听到声音而录音全零时判 FAIL，写明问题在包缓冲之后（ACX 或音频引擎）。信号源要在放声音。
    # 判定按驱动电平报告的数值（样本数、非零样本数、平样本位、交给 ACX 的非零样本数）× 录音峰值，不解析结论的英文：
    # 数字静音、平样本与没有信号源判 INVALID，DVI 与没有标准采样率判 SKIP（切片级 SkipWhen，切片判 INVALID、skipped），
    # 其余不通过判 FAIL。
    # 每个 hrx-check 步骤两条判据：probe-result 读末行 RESULT，absent 核对没有 ERR 行；输出的写法见
    # docs\hdmi-rx\capture\controller\testing.md 的"末行与错误行"。SkipWhen 另认 hrx-check 分四类之前的 smoke 末行
    # "STOP ready: not ready: no source on HDMI IN (no 5V)"：那时没有 5V 也写 STOP，旧证据回放时按 INVALID 判。
    # 实测约 23 秒（smoke 与 audio 各起一次 pwsh）。
    @{
      Name    = 'level'
      Title   = 'The input audio driver hears sound from the source and the audio engine records it.'
      Minutes = 1
      Seconds = 45
      Steps   = @(
        @{ Name = 'smoke'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'smoke') }
        @{ Name = 'audio'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'audio', '-Sec', '1') }
      )
      SkipWhen = @(
        @{ Id = 'smoke-invalid'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke (INVALID |STOP ready: not ready: no source on HDMI IN \(no 5V\))')
          Text = 'smoke: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'smoke-skip'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke SKIP ')
          Text = 'smoke: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
        @{ Id = 'audio-invalid'; From = 'audio'; Present = @('(?m)^HRXCHECK audio INVALID ')
          Text = 'audio: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN or the source sends silence)' }
        @{ Id = 'audio-skip'; From = 'audio'; Present = @('(?m)^HRXCHECK audio SKIP ')
          Text = 'audio: DVI mode or no standard sample rate (the SKIP line gives the readings)' }
      )
      Checks  = @(
        @{ Id = 'smoke'; From = 'smoke'; Kind = 'probe-result' }
        @{ Id = 'smoke-errors'; From = 'smoke'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'smoke-end'; From = 'smoke'; Kind = 'info'; Pattern = '^HRXCHECK smoke ' }
        @{ Id = 'pass'; From = 'audio'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'audio'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'audio'; Kind = 'info'; Pattern = '^HRXCHECK audio ' }
        @{ Id = 'issues'; From = 'audio'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'reading'; From = 'audio'; Kind = 'info'; Pattern = '^AUDIO ' }
        @{ Id = 'wasrec'; From = 'audio'; Kind = 'info'; Pattern = '^WASREC ' }
        @{ Id = 'verdict'; From = 'audio'; Kind = 'info'; Pattern = '^(verdict: |readycode )' }
        @{ Id = 'stat'; From = 'audio'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
  )
}
