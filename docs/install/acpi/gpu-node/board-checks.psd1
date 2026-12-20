# GPU 设备节点（测试 ACPI 表）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'INS-ACPI-GPU'
  Title   = 'GPU device node: the audio table loads with its _DEP entries and the GPU device stays OK'
  Minutes = 1
  Visible = 'none'
  Slices  = @(
    # 音频表的四个节点用方法式 _DEP 依赖固件 DSDT 的 DMA（I2D0 依赖 DMA1，I2H0、I2H1 与 HRXA 依赖 DMA2）：装带音频表的驱动包、
    # 开机加载该表之后，GPU 设备 ACPI\RKCP3005\0、两个 I2S 节点与 HRXA 都应是 OK；输入音频驱动从 \DosDevices\DMA2
    # 取到 pl330dma 的接口，方法式 _DEP 让 pl330dma 先启动。
    # acpi 一步先比对 System32\ACPITABL.DAT 与包根 {pkg}\ACPITABL.DAT 的 SHA-256，并核对它的修改时刻早于本次开机；
    # 两者相同且本次开机前已落盘时，reboot 一步经 SkipIf 跳过，不再整板重启（实测约 25 s，预算 30 s）；不同或开机后刚写入时才重启。
    # HDMI 播放端点的名字按显示器命名，形如 `PX27U Wave (Rockchip HDMI)`（开发板实测，见 docs/display/audio/audio-driver/testing.md
    # 第 1 条）。期望数不写死 2：endpoints 一步枚举挂在 ACPI\RKCP3005\0 下的在场显示器（UID0/1/2 对应 I2H0/I2H1/I2D0），
    # 读各自 EDID 的 CTA-861 扩展块基本音频位（同 driver/dispout_eld.h 的 RKG_DISP_ELD_CTA_BASIC_AUDIO）并核对对应 I2S 节点为 OK，
    # 得出 HDMI-AUDIO-SINKS；count 判 HDMI-ENDPOINTS >= HDMI-AUDIO-SINKS，没有带音频能力的在场显示器时该项判 SKIP 并引读数。
    # 固件各平台都定义 \_SB.DMA2，所以这一轮验证的是 CondRefOf 成立的分支；固件没有该设备时整表仍能载入，只在电脑上
    # 用 acpiexec 判，见同目录 testing.md 的"音频节点的 _DEP"一节。
    # ACPI\RKCP3003\4（I2D0 的 _STA 在 PD_VO0 未上电时返回 0）允许不在；在时必须 OK。
    # devices 一步的参数是 .psd1 的单引号字符串，反斜杠不转义：实例号只写一个反斜杠，写两个时 Get-PnpDevice 查不到。
    # 问题码按数字写出（[int]），Problem 属性直接插值得到的是枚举名 CM_PROB_NONE。
    # audlog 一步读整份 hdmirxaud 内核日志：驱动把 `pl330dma interface ready on \DosDevices\DMA2` 写在本次开机的最前面，
    # 日志按追加写、4 MB 才轮转，只取末尾若干行时本次开机写满之后取不到这一行，会误判 FAIL。
    @{
      Name    = 'audio-dep'
      Minutes = 1
      Seconds = 30
      Why     = 'platform constraint: Windows loads System32\ACPITABL.DAT only at boot; the acpi step checks whether System32\ACPITABL.DAT already matches the package table and predates this boot, skipping the reboot when it does (devices, endpoints and audlog take ~25 s; with a reboot ~186 s on 30.0.1205.1047)'
      Steps   = @(
        @{ Name = 'acpi'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 30
          Args = @('-NoProfile', '-Command', '$sys = Join-Path $env:windir ''System32\ACPITABL.DAT''; $pkg = ''{pkg}\ACPITABL.DAT''; $b = $(try { (Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).LastBootUpTime } catch { [DateTime]::MinValue }); $hs = if (Test-Path -LiteralPath $sys -PathType Leaf) { (Get-FileHash -LiteralPath $sys -Algorithm SHA256).Hash.ToLower() } else { ''absent'' }; $hp = if (Test-Path -LiteralPath $pkg -PathType Leaf) { (Get-FileHash -LiteralPath $pkg -Algorithm SHA256).Hash.ToLower() } else { ''absent'' }; $mt = if ($hs -ne ''absent'') { (Get-Item -LiteralPath $sys).LastWriteTime } else { [DateTime]::MaxValue }; $pre = ($mt -le $b); $same = if ($hs -ne ''absent'' -and $hp -ne ''absent'' -and $hs -eq $hp -and $pre) { 1 } else { 0 }; "ACPI-SYS sha256=$hs mtime=$($mt.ToString(''o''))"; "ACPI-PKG sha256=$hp boot=$($b.ToString(''o''))"; "ACPI-SAME $same"')
          Capture = @(
            @{ Name = 'acpi_same'; Pattern = '^ACPI-SAME (?<value>[01])$' }
          ) }
        @{ Name = 'reboot'; Action = 'reboot'
          SkipIf = @{ Value = '{acpi_same}'; Equals = 1; Text = 'System32\ACPITABL.DAT already matches the package ACPITABL.DAT and predates this boot' } }
        @{ Name = 'devices'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$ids = ''ACPI\RKCP3005\0'', ''ACPI\RKCP3003\5'', ''ACPI\RKCP3003\6'', ''ACPI\RKCP3003\4'', ''ACPI\RKCP3009\0''; foreach ($id in $ids) { $d = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue; if ($null -eq $d) { "PKGDEV $id missing" } else { "PKGDEV $id status=$($d.Status) problem=$([int]$d.Problem)" } }') }
        @{ Name = 'endpoints'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$ep = @(Get-PnpDevice -Class AudioEndpoint -Status OK -ErrorAction SilentlyContinue); $hdmi = @($ep | Where-Object { $_.FriendlyName -like ''*(Rockchip HDMI)*'' }); "HDMI-ENDPOINTS $($hdmi.Count)"; foreach ($e in $ep) { "AUDIOENDPOINT $($e.FriendlyName)" }; $uidMap = @{ 0 = ''ACPI\RKCP3003\5''; 1 = ''ACPI\RKCP3003\6''; 2 = ''ACPI\RKCP3003\4'' }; $sinks = 0; $mons = @(Get-PnpDevice -Class Monitor -PresentOnly -Status OK -ErrorAction SilentlyContinue); foreach ($m in $mons) { $par = (Get-PnpDeviceProperty -InstanceId $m.InstanceId -KeyName DEVPKEY_Device_Parent -ErrorAction SilentlyContinue).Data; if ($par -ne ''ACPI\RKCP3005\0'') { continue }; if ($m.InstanceId -notmatch ''&UID([0-2])$'') { continue }; $u = [int]$Matches[1]; $i2s = $uidMap[$u]; $d = Get-PnpDevice -InstanceId $i2s -ErrorAction SilentlyContinue; $i2sOk = if ($d -and $d.Status -eq ''OK'') { 1 } else { 0 }; $ed = (Get-ItemProperty -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Enum\$($m.InstanceId)\Device Parameters" -Name EDID -ErrorAction SilentlyContinue).EDID; $elen = if ($ed) { $ed.Length } else { 0 }; $ba = 0; if ($elen -ge 256) { for ($o = 128; $o + 128 -le $elen; $o += 128) { if ($ed[$o] -eq 2 -and (($ed[$o + 3] -band 0x40) -ne 0)) { $ba = 1 } } }; if ($i2sOk -eq 1 -and $ba -eq 1) { $sinks++ }; "MONITOR-AUDIO uid=$u id=$($m.InstanceId) i2s=$i2s i2s_ok=$i2sOk edid=$elen basic_audio=$ba" }; "HDMI-AUDIO-SINKS $sinks"')
          Capture = @(
            @{ Name = 'hdmi_endpoints'; Pattern = '^HDMI-ENDPOINTS (?<value>\d+)$' }
            @{ Name = 'audio_sinks'; Pattern = '^HDMI-AUDIO-SINKS (?<value>\d+)$' }
          ) }
        @{ Name = 'audlog'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Get-Content -LiteralPath ''C:\\rock5t\\hdmirx\\logs\\hdmirxaud-kernel.log''') }
      )
      Checks = @(
        @{ Id = 'gpu'; From = 'devices'; Kind = 'match'; Pattern = '^PKGDEV ACPI\\RKCP3005\\0 status=OK problem=0$' }
        @{ Id = 'i2h0'; From = 'devices'; Kind = 'match'; Pattern = '^PKGDEV ACPI\\RKCP3003\\5 status=OK problem=0$' }
        @{ Id = 'i2h1'; From = 'devices'; Kind = 'match'; Pattern = '^PKGDEV ACPI\\RKCP3003\\6 status=OK problem=0$' }
        @{ Id = 'hrxa'; From = 'devices'; Kind = 'match'; Pattern = '^PKGDEV ACPI\\RKCP3009\\0 status=OK problem=0$' }
        @{ Id = 'i2d0'; From = 'devices'; Kind = 'match'; Pattern = '^PKGDEV ACPI\\RKCP3003\\4 (status=OK problem=0|missing)$' }
        @{ Id = 'no-bad-status'; From = 'devices'; Kind = 'absent'; Pattern = 'status=(Error|Unknown)' }
        @{ Id = 'dma'; From = 'audlog'; Kind = 'match'; Pattern = 'pl330dma interface ready on \\DosDevices\\DMA2 \(request 21\)' }
        @{ Id = 'count'; Kind = 'value'; Value = '{hdmi_endpoints}'; Min = '{audio_sinks}'
          SkipWhen = @{ From = 'endpoints'; Present = @('(?m)^HDMI-AUDIO-SINKS 0$'); Text = 'no connected monitor on ACPI\RKCP3005\0 reports CTA basic audio with an OK I2S node'; Quote = '(?m)^(MONITOR-AUDIO|HDMI-AUDIO-SINKS) ' } }
        @{ Id = 'names'; From = 'endpoints'; Kind = 'info'; Pattern = '^AUDIOENDPOINT ' }
        @{ Id = 'sinks'; From = 'endpoints'; Kind = 'info'; Pattern = '^(MONITOR-AUDIO|HDMI-AUDIO-SINKS|HDMI-ENDPOINTS) ' }
        @{ Id = 'acpi'; From = 'acpi'; Kind = 'info'; Pattern = '^ACPI-' }
      )
    }
  )
}
