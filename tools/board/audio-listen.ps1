# audio-listen.ps1：HDMI 音频听测的板上脚本，两个动作：
#   -Action modes   选一个输出时序并提交给显示器，再等驱动把这一次换模式写下的音频结论行与核对行读出来；
#   -Action play    在当前会话的缺省输出端点上放 -Seconds 秒：会话用户桌面上有音频文件（mp3、wav、wma、m4a、flac，取
#                   最新的一个）时放它，那是维护者备好的曲子，人耳听杂音比听单音准；-Music 指定文件，-Music none、桌面上
#                   没有或转不成 WAV 时生成 1 kHz 的 48 kHz、16 位、2 声道 PCM 测试音。加 -ReadAudio 时先把日志末尾每个口
#                   最近一次音频结论行与核对行读出来（整板重启之后看开机那一次配置，开机时每个亮着的口各配置一次）。
# 为什么需要它：驱动只在换模式、提交结果或整板重启之后写音频结论行（`disp.audio: port N config: …`），
#   判 N 与 CTS 要先把那两档字符率做出来；1 kHz 测试音随包生成，桌面上没有音频文件时也能放。
# 两个时序不写死分辨率：hi 取模式表里刷新率不超过 -MaxHz（缺省 60）的像素数最多的一条，lo 取像素数不超过它四分之一的
#   一条里像素数最多的那条（4K60 与 1080p60 的字符率 594 000 与 148 500 kHz 正是这样一对，见
#   docs/display/audio/platform.md 的推荐表）。4K60 的四分之一是 1080p60，4096×2160 的四分之一落在 2560×1440 与
#   1920×1080 之间时取 1920×1080；模式表里没有这一档时写 SELECT lo none 并以 5 退出。刷新率要设上限：120 Hz 的显示器上
#   不设时选到的是 4K120 与 1080p120，4K120 要 HDMI 2.1 的 FRL，字符率不在推荐表里，判的也就不是这两档了。
# 内核日志有几十 MB，整读一遍要几十秒，换模式前后各整读一遍就过了步骤的时限：换模式之前记下文件长度，之后只读新写的
#   字节；开机那一次配置只读文件末尾一段。
# 播放走 Windows PowerShell 5.1 的 System.Media.SoundPlayer：整段 PCM WAV 送到当前会话的缺省输出端点，不建窗口、
#   不画屏，防光敏性癫痫规则（docs/testing/display-safety.md）不受影响。音频文件先由板上的 ffmpeg（-Ffmpeg，缺省
#   C:\rock5t\tools\ffmpeg.exe）把开头 -Seconds 秒（短于这么长时循环）转成 Rate、16 位、2 声道的 WAV，再交给同一个
#   播放器：WPF 的 MediaPlayer 在这一步的会话 1 子进程里能打开文件、报进度，却不出声（开发板实测三段都听不到）。
#   声音的判读由维护者听完说，脚本只放音。
# 放音的端点：缺省输出端点不一定是被测的那个口（开发板实测重启、换包之后缺省端点落到 I2S 的“数字输出”，放了也听不到）。
#   HDMI 端点名就是显示器名（EDID），按 display-topo 第一个 HDMI 口的 monitor= 找名字相同、状态为活动的渲染端点，放音期间
#   经 IPolicyConfig 把它设成三个角色的缺省端点，放完设回放音之前的缺省端点；找不到时照旧放在缺省端点上（TONE-ROUTE 一行说明）。
# 换模式用包根的 display-mode.ps1：它在会话 1 里再跑一遍，-Native 连目标时序一起换（文件头“-Native”一段）。
# 用法（板上，会话 1）：pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\audio-listen.ps1 -Action modes -Which lo
# 输出行：SELECT / MODE1 / AUD-CFG / AUD-CHK / AUD-NONE / TONE-SOURCE / MUSIC-FALLBACK / TONE-FILE / TONE-ENDPOINT /
#   TONE-ROUTE / TONE-PLAY / TONE-DONE。
# 退出码：0 正常；4 包根缺 display-topo.ps1、display-mode.ps1 或选不到屏幕；5 模式表里没有请求的那一档时序；
#   6 播放器失败；7 测试音参数不合法；8 本脚本要在会话 1 里运行（会话 0 没有音频端点，也没有桌面窗口站）。
# 文档：DSP-AUD-PKT、TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory = $true)][ValidateSet('modes', 'play')][string]$Action,
  [ValidateSet('hi', 'lo')][string]$Which = 'hi',
  [int]$Seconds = 60,
  [int]$Hz = 1000,
  [int]$Rate = 48000,
  [double]$Volume = 0.5,
  [string]$Dir = 'C:\rock5t\tmp\audio-listen',
  [string]$Log = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
  [switch]$ReadAudio,
  [int]$WaitSec = 40,
  [int]$MaxHz = 60,
  [string]$Music = '',
  [string]$Ffmpeg = 'C:\rock5t\tools\ffmpeg.exe'
)
$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$pkg = $PSScriptRoot
$session = [Diagnostics.Process]::GetCurrentProcess().SessionId

# ---- 读日志 -----------------------------------------------------------------------------------------------------------------
# 换模式之前记下文件长度，之后只读这个位置以后新写的字节（换模式之前的那一行不是这一次的结论）；-Tail 只读末尾那么多
# 字节，第一行可能读到半截，丢掉。文件比记下的长度短（被截短或换了新文件）时从头读。
function Get-LogLength {
  try { return [long](Get-Item -LiteralPath $Log -ErrorAction Stop).Length } catch { return 0L }
}

function Get-LogLines([long]$From = 0, [long]$Tail = 0) {
  if (-not (Test-Path -LiteralPath $Log)) { return @() }
  try {
    $fs = [IO.File]::Open($Log, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
    try {
      $len = $fs.Length
      if ($Tail -gt 0) { $From = [Math]::Max(0L, $len - $Tail) }
      if ($From -gt $len) { $From = 0 }
      $null = $fs.Seek($From, [IO.SeekOrigin]::Begin)
      $buf = New-Object byte[] ([int]($len - $From))
      $got = 0
      while ($got -lt $buf.Length) {
        $n = $fs.Read($buf, $got, $buf.Length - $got)
        if ($n -le 0) { break }
        $got += $n
      }
    } finally { $fs.Dispose() }
    $lines = @([Text.Encoding]::UTF8.GetString($buf, 0, $got) -split "`r?`n")
    if ($Tail -gt 0 -and $From -gt 0 -and $lines.Count) { $lines = @($lines | Select-Object -Skip 1) }
    return @($lines | Where-Object { $_ -ne '' })
  } catch { return @() }
}

$AudioCf = 'disp\.audio: port (?<port>[0-9]+) config: audio packets on at (?<khz>[0-9]+) khz \(fs (?<fs>[0-9]+) hz, n (?<n>[0-9]+), cts (?<cts>[0-9]+) (?<how>[a-z ]+), (?<basis>[^;]+); char rate x n / \(128 x fs\) = (?<calc>[0-9]+) remainder (?<rem>[0-9]+)\), (?<writes>[0-9]+) register write\(s\)'
$AudioChk = 'disp\.audio: port (?<port>[0-9]+) config: readback audpkt_acr_control0 0x(?<r0>[0-9a-f]{8}) \(n (?<n>[0-9]+)\), audpkt_acr_control1 0x(?<r1>[0-9a-f]{8}) \(cts (?<cts>[0-9]+), override (?<ovr>[0-9]+)\); i2s(?<i2s>[0-9]+) mclk clksel 0x[0-9a-f]{8} 0x[0-9a-f]{8} 0x[0-9a-f]{8}: (?<mclk>.+)$'

# 一对结论行与核对行（从 Start 起的第一条结论行与它之后同一个口的第一条核对行），写成 AUD-CFG 与 AUD-CHK 两行。
function Show-AudioPair([string[]]$Lines, [int]$Start = 0) {
  $cf = $null
  $chk = $null
  for ($i = $Start; $i -lt $Lines.Count; $i++) {
    $l = $Lines[$i]
    if (-not $cf -and $l -match $AudioCf) { $cf = $Matches.Clone(); continue }
    if ($cf -and -not $chk -and $l -match $AudioChk -and $Matches['port'] -eq $cf['port']) { $chk = $Matches.Clone(); break }
  }
  if (-not $cf) { 'AUD-NONE no audio config line in the log lines read'; return }
  'AUD-CFG port={0} khz={1} fs={2} n={3} cts={4} how={5} calc={6} rem={7} writes={8}' -f
    $cf['port'], $cf['khz'], $cf['fs'], $cf['n'], $cf['cts'], $cf['how'].Trim(), $cf['calc'], $cf['rem'], $cf['writes']
  if (-not $chk) { 'AUD-CHK none: the config line has no readback line after it'; return }
  'AUD-CHK port={0} khz={1} n={2} cts={3} override={4} mclk={5}' -f $chk['port'], $cf['khz'], $chk['n'], $chk['cts'], $chk['ovr'], $chk['mclk'].Trim()
}

# 每个口最后一条结论行与它的核对行，按口号排：开机时每个亮着的口各配置一次，日志末尾最后一条不一定是桌面那个口。
function Show-LastAudioPerPort([string[]]$Lines) {
  $last = @{}
  for ($i = 0; $i -lt $Lines.Count; $i++) { if ($Lines[$i] -match $AudioCf) { $last[[int]$Matches['port']] = $i } }
  if (-not $last.Count) { 'AUD-NONE no audio config line in the log lines read'; return }
  foreach ($port in @($last.Keys | Sort-Object)) { Show-AudioPair $Lines $last[$port] }
}

# ---- 选时序 -----------------------------------------------------------------------------------------------------------------
# 桌面上的第一个 HDMI 口（display-topo -Mode query 的 rk target 行取最小目标号，活动路径给出 GDI 名）。
function Get-FirstGdi {
  $topo = Join-Path $pkg 'display-topo.ps1'
  if (-not (Test-Path -LiteralPath $topo)) { 'SELECT none: display-topo.ps1 is not next to this script'; return '' }
  $q = @(& $topo -Mode query *>&1 | ForEach-Object { "$_" })
  $t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
  if ($null -eq $t0) { 'SELECT none: display-topo -Mode query lists no HDMI target of this driver'; return '' }
  $rx = '^path\[\d+\] rk=yes .* target=' + $t0 + ' active=True .* gdi=(?<g>\S+)'
  foreach ($l in $q) { if ($l -match $rx) { return $Matches['g'] } }
  'SELECT none: target {0} has no active path, the first HDMI port does not show the desktop' -f $t0
  return ''
}

# 第一个 HDMI 口（rk target 行取最小目标号）的显示器名：那一行 monitor="…" 的引号里；那个口没有活动路径时为空。
function Get-FirstMonitor {
  $topo = Join-Path $pkg 'display-topo.ps1'
  if (-not (Test-Path -LiteralPath $topo)) { return '' }
  $q = @(& $topo -Mode query *>&1 | ForEach-Object { "$_" })
  $t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
  if ($null -eq $t0) { return '' }
  foreach ($l in $q) {
    if ($l -match ('^rk target ' + $t0 + ': available=\S+ active=True .* monitor="(?<m>[^"]*)"')) { return $Matches['m'].Trim() }
  }
  return ''
}

# 名字等于 Name、状态为活动（DeviceState 1）的渲染端点的 ID（{0.0.0.00000000}.{…}），读 MMDevices 注册表。
function Get-RenderEndpoint([string]$Name) {
  $root = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render'
  $hit = @()
  foreach ($k in @(Get-ChildItem -LiteralPath $root -ErrorAction SilentlyContinue)) {
    if ((Get-ItemProperty -LiteralPath $k.PSPath -ErrorAction SilentlyContinue).DeviceState -ne 1) { continue }
    $n = (Get-ItemProperty -LiteralPath (Join-Path $k.PSPath 'Properties') -ErrorAction SilentlyContinue).'{a45c254e-df1c-4efd-8020-67d146a850e0},2'
    if ($Name -and "$n".Trim() -ieq $Name) { $hit += '{0.0.0.00000000}.' + $k.PSChildName }
  }
  return $hit
}

# 模式表：display-mode.ps1 -ListModes 的 MODE 行，键是 <宽>x<高>@<刷新率>；隔行的键带 i，这里不要隔行。
function Get-ModeList([string]$Gdi) {
  $dm = Join-Path $pkg 'display-mode.ps1'
  if (-not (Test-Path -LiteralPath $dm)) { return @() }
  $out = @(& $dm -ListModes -Display $Gdi *>&1 | ForEach-Object { "$_" })
  $list = @()
  foreach ($l in $out) {
    if ($l -match '^ *MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+) *$') {
      if ($Matches[3] -eq 'i') { continue }
      $list += [pscustomobject]@{ W = [int]$Matches[1]; H = [int]$Matches[2]; Hz = [int]$Matches[4] }
    }
  }
  , $list
}

# 只在刷新率不超过 MaxHz 的模式里选。hi：像素数最多的一条（像素数相同取刷新率高的一条）；lo：像素数不超过 hi 四分之一的
# 一条里像素数最多的那条（像素数相同取刷新率高的一条）。
function Select-Mode($List, [string]$Kind) {
  $List = @($List | Where-Object { $_.Hz -le $MaxHz })
  $hi = @($List | Sort-Object -Property @{ Expression = { $_.W * $_.H }; Descending = $true }, @{ Expression = { $_.Hz }; Descending = $true } | Select-Object -First 1)
  if (-not $hi.Count) { return $null }
  $hp = $hi[0].W * $hi[0].H
  if ($Kind -eq 'hi') { return $hi[0] }
  $want = [int]($hp / 4)
  $lo = @($List | Where-Object { ($_.W * $_.H) -le $want } | Sort-Object -Property @{ Expression = { $_.W * $_.H }; Descending = $true }, @{ Expression = { $_.Hz }; Descending = $true } | Select-Object -First 1)
  if ($lo.Count) { return $lo[0] }
  return $null
}

if ($session -eq 0) { 'AUDIO-ERROR session 0 has no audio endpoint and no desktop window station; run this in the console session'; exit 8 }

if ($Action -eq 'modes') {
  $g = Get-FirstGdi
  if (-not $g) { exit 4 }
  $list = Get-ModeList $g
  if (-not @($list).Count) { 'SELECT none: display-mode.ps1 -ListModes listed no progressive mode for {0}' -f $g; exit 5 }
  $m = Select-Mode $list $Which
  if (-not $m) { 'SELECT {0} none: the mode list has no {0} timing for {1} ({2} mode(s))' -f $Which, $g, @($list).Count; exit 5 }
  'SELECT which={0} gdi={1} mode={2}x{3}@{4} pixels={5}' -f $Which, $g, $m.W, $m.H, $m.Hz, ($m.W * $m.H)

  # 换模式之前记下日志长度：只认这一次换模式之后写下的结论行。
  $before = Get-LogLength
  $dm = Join-Path $pkg 'display-mode.ps1'
  $out = @(& $dm -Display $g -Width $m.W -Height $m.H -Hz $m.Hz -Native *>&1 | ForEach-Object { "$_" })
  foreach ($l in $out) { if ($l -match '^ *RESULT ') { 'MODE1 ' + $l.Trim() } }
  if (-not @($out | Where-Object { $_ -match '^ *RESULT .*failed=no' }).Count) {
    'SELECT failed: display-mode.ps1 did not report failed=no for {0}x{1}@{2}' -f $m.W, $m.H, $m.Hz
    exit 5
  }

  # 等驱动写出这一次换模式之后的音频结论行：每 2 秒看一次日志新增的行，等到或到上限为止。
  $deadline = (Get-Date).AddSeconds($WaitSec)
  $new = @()
  while ($true) {
    $new = @(Get-LogLines -From $before)
    if (@($new | Where-Object { $_ -match $AudioCf }).Count) { break }
    if ((Get-Date) -ge $deadline) { break }
    Start-Sleep -Seconds 2
  }
  if (-not @($new | Where-Object { $_ -match $AudioCf }).Count) {
    'AUD-NONE the driver wrote no audio config line in {0} s after the mode change' -f $WaitSec
    exit 0
  }
  Show-AudioPair $new
  exit 0
}

# ---- 放测试音 --------------------------------------------------------------------------------------------------------------
if (($Rate -le 0) -or ($Hz -le 0) -or (($Rate % $Hz) -ne 0) -or ($Seconds -le 0) -or ($Volume -le 0) -or ($Volume -gt 1)) {
  'TONE-ERROR rate {0} hz, {1} hz, {2} s and volume {3}: want a positive rate divisible by the tone frequency, a positive duration and a volume in (0, 1]' -f $Rate, $Hz, $Seconds, $Volume
  exit 7
}
# 开机那一次配置在日志末尾：只读最后 8 MB，每个口取其中最后一条结论行（开机到这一步之间没有别的换模式）。
if ($ReadAudio) { Show-LastAudioPerPort @(Get-LogLines -Tail 8MB) }

$ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
if (-not (Test-Path -LiteralPath $ps)) { 'TONE-ERROR windows powershell was not found at {0}' -f $ps; exit 6 }

# 会话 1 里能看到的输出端点：维护者据此知道声音从哪台显示器出来。
foreach ($e in @(Get-PnpDevice -Class AudioEndpoint -ErrorAction SilentlyContinue | Where-Object { $_.Status -eq 'OK' })) {
  'TONE-ENDPOINT {0} {1}' -f $e.FriendlyName, $e.InstanceId
}

# ---- 维护者备好的音频文件 ----------------------------------------------------------------------------------------------------
# -Music 指定文件；不指定时取会话用户桌面上最新的 mp3、wav、wma、m4a 或 flac。ffmpeg 把开头 Seconds 秒转成 WAV（文件更短时
# 循环），音量不动；ffmpeg 不在或转不成时改放 1 kHz 测试音，写一行 MUSIC-FALLBACK 说明原因。
$file = ''
if ($Music -and $Music -ne 'none') {
  if (-not (Test-Path -LiteralPath $Music -PathType Leaf)) { 'TONE-ERROR the audio file {0} does not exist' -f $Music; exit 7 }
  $file = (Get-Item -LiteralPath $Music).FullName
} elseif (-not $Music) {
  $desk = [Environment]::GetFolderPath('Desktop')
  if ($desk -and (Test-Path -LiteralPath $desk)) {
    $f = @(Get-ChildItem -LiteralPath $desk -File -ErrorAction SilentlyContinue |
      Where-Object { $_.Extension -in @('.mp3', '.wav', '.wma', '.m4a', '.flac') } | Sort-Object LastWriteTime -Descending) | Select-Object -First 1
    if ($f) { $file = $f.FullName }
  }
}
$null = New-Item -ItemType Directory -Force $Dir
$wav = ''
if ($file) {
  'TONE-SOURCE path={0} bytes={1}' -f $file, (Get-Item -LiteralPath $file).Length
  if (-not (Test-Path -LiteralPath $Ffmpeg -PathType Leaf)) {
    'MUSIC-FALLBACK ffmpeg was not found at {0}: the 1 kHz tone plays instead' -f $Ffmpeg
  } else {
    $out = Join-Path $Dir ('music-{0}hz-{1}s.wav' -f $Rate, $Seconds)
    Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
    $msg = @(& $Ffmpeg -hide_banner -loglevel error -nostdin -y -stream_loop -1 -i $file -t $Seconds -vn -ac 2 -ar $Rate -c:a pcm_s16le $out 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
    if ($code -eq 0 -and (Test-Path -LiteralPath $out) -and (Get-Item -LiteralPath $out).Length -gt 44) {
      $wav = $out
      'TONE-FILE path={0} bytes={1} rate={2} channels=2 bits=16 seconds={3} source=music' -f $wav, (Get-Item -LiteralPath $wav).Length, $Rate, $Seconds
    } else {
      'MUSIC-FALLBACK ffmpeg exited with {0} ({1}): the 1 kHz tone plays instead' -f $code, (@($msg | Where-Object { $_ }) | Select-Object -First 1)
    }
  }
}

# ---- 1 kHz 测试音 -------------------------------------------------------------------------------------------------------------
if (-not $wav) {
  $wav = Join-Path $Dir ('tone-{0}hz-{1}hz-{2}s.wav' -f $Rate, $Hz, $Seconds)

  # 一个周期正好 Rate / Hz 个采样：先算这一个周期，再按周期重复拼出整段。60 秒的声音逐采样算正弦要几分钟，
  # 拼周期不到一秒；1000 Hz 在 48 kHz 下 48 个采样一周期，接缝处相位连续，没有咔哒声。
  $per = [int]($Rate / $Hz)
  $amp = [int][Math]::Round(32767.0 * $Volume)
  $one = New-Object byte[] ($per * 4)
  for ($i = 0; $i -lt $per; $i++) {
    $v = [int16][Math]::Round($amp * [Math]::Sin(2.0 * [Math]::PI * $i / $per))
    $b = [BitConverter]::GetBytes($v)
    [Array]::Copy($b, 0, $one, ($i * 4), 2)
    [Array]::Copy($b, 0, $one, ($i * 4 + 2), 2)
  }
  $periods = $Hz * $Seconds
  $data = New-Object byte[] ($periods * $one.Length)
  for ($k = 0; $k -lt $periods; $k++) { [Array]::Copy($one, 0, $data, ($k * $one.Length), $one.Length) }

  # 44 字节的 PCM WAV 头：RIFF/WAVE、fmt 16、PCM、2 声道、Rate、16 位、data。
  $hdr = New-Object byte[] 44
  [Array]::Copy([Text.Encoding]::ASCII.GetBytes('RIFF'), 0, $hdr, 0, 4)
  [Array]::Copy([BitConverter]::GetBytes([int](36 + $data.Length)), 0, $hdr, 4, 4)
  [Array]::Copy([Text.Encoding]::ASCII.GetBytes('WAVEfmt '), 0, $hdr, 8, 8)
  [Array]::Copy([BitConverter]::GetBytes([int]16), 0, $hdr, 16, 4)
  [Array]::Copy([BitConverter]::GetBytes([int16]1), 0, $hdr, 20, 2)
  [Array]::Copy([BitConverter]::GetBytes([int16]2), 0, $hdr, 22, 2)
  [Array]::Copy([BitConverter]::GetBytes([int]$Rate), 0, $hdr, 24, 4)
  [Array]::Copy([BitConverter]::GetBytes([int]($Rate * 4)), 0, $hdr, 28, 4)
  [Array]::Copy([BitConverter]::GetBytes([int16]4), 0, $hdr, 32, 2)
  [Array]::Copy([BitConverter]::GetBytes([int16]16), 0, $hdr, 34, 2)
  [Array]::Copy([Text.Encoding]::ASCII.GetBytes('data'), 0, $hdr, 36, 4)
  [Array]::Copy([BitConverter]::GetBytes([int]$data.Length), 0, $hdr, 40, 4)

  $fs = [IO.File]::Create($wav)
  try {
    $fs.Write($hdr, 0, $hdr.Length)
    $fs.Write($data, 0, $data.Length)
  } finally { $fs.Dispose() }
  'TONE-FILE path={0} bytes={1} rate={2} hz={3} channels=2 bits=16 seconds={4} amp={5}' -f $wav, (44 + $data.Length), $Rate, $Hz, $Seconds, $amp
}

# 放音的端点：第一个 HDMI 口的显示器名对上的活动端点；对不上或有几个同名时不切，放在缺省端点上。
$route = ''
$mon = Get-FirstMonitor
$eps = @(if ($mon) { Get-RenderEndpoint $mon })
if ($eps.Count -eq 1) {
  $route = $eps[0]
  'TONE-ROUTE endpoint="{0}" id={1}' -f $mon, $route
} else {
  'TONE-ROUTE none: {0} active render endpoint(s) are named "{1}" (the monitor on the first HDMI port); the tone plays on the default endpoint' -f $eps.Count, $mon
}

# 切缺省端点用 Core Audio 的 IMMDeviceEnumerator 取放音之前的缺省端点、IPolicyConfig::SetDefaultEndpoint 设新的（三个角色）。
$cs = @'
using System;
using System.Runtime.InteropServices;
namespace AudioListen {
  [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] public class MMDeviceEnumeratorCo {}
  [Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  public interface IMMDeviceEnumerator {
    [PreserveSig] int EnumAudioEndpoints(int dataFlow, int stateMask, out IntPtr devices);
    [PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice endpoint);
  }
  [Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  public interface IMMDevice {
    [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr p, out IntPtr o);
    [PreserveSig] int OpenPropertyStore(int access, out IntPtr ps);
    [PreserveSig] int GetId([MarshalAs(UnmanagedType.LPWStr)] out string id);
  }
  [ComImport, Guid("870af99c-171d-4f9e-af0d-e63df40c2bc9")] public class PolicyConfigCo {}
  [Guid("f8679f50-850a-41cf-9c72-430f290290c8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  public interface IPolicyConfig {
    [PreserveSig] int GetMixFormat(string id, IntPtr f);
    [PreserveSig] int GetDeviceFormat(string id, int d, IntPtr f);
    [PreserveSig] int ResetDeviceFormat(string id);
    [PreserveSig] int SetDeviceFormat(string id, IntPtr a, IntPtr b);
    [PreserveSig] int GetProcessingPeriod(string id, int d, IntPtr a, IntPtr b);
    [PreserveSig] int SetProcessingPeriod(string id, IntPtr a);
    [PreserveSig] int GetShareMode(string id, IntPtr m);
    [PreserveSig] int SetShareMode(string id, IntPtr m);
    [PreserveSig] int GetPropertyValue(string id, IntPtr k, IntPtr v);
    [PreserveSig] int SetPropertyValue(string id, IntPtr k, IntPtr v);
    [PreserveSig] int SetDefaultEndpoint([MarshalAs(UnmanagedType.LPWStr)] string id, int role);
  }
  public static class Api {
    public static string DefaultId() {
      IMMDevice d;
      if (((IMMDeviceEnumerator)(new MMDeviceEnumeratorCo())).GetDefaultAudioEndpoint(0, 0, out d) != 0) return "";
      string id; d.GetId(out id); return id;
    }
    public static int SetDefault(string id) {
      var p = (IPolicyConfig)(new PolicyConfigCo());
      return p.SetDefaultEndpoint(id, 0) | p.SetDefaultEndpoint(id, 1) | p.SetDefaultEndpoint(id, 2);
    }
  }
}
'@
$csFile = Join-Path $Dir 'audio-route.cs'
[IO.File]::WriteAllText($csFile, $cs, [Text.UTF8Encoding]::new($false))

# 播放器：Windows PowerShell 5.1 的 System.Media.SoundPlayer 把整段 PCM 送到缺省输出端点，同步等到放完；切过缺省端点时
# 放完（放失败也一样）设回放音之前的那个。
'TONE-PLAY seconds={0} session={1} user={2}' -f $Seconds, $session, $env:USERNAME
$code = @'
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$route = '__ROUTE__'
$old = ''
if ($route) {
  Add-Type -TypeDefinition ([IO.File]::ReadAllText('__CS__'))
  $old = [AudioListen.Api]::DefaultId()
  if ($old -ne $route) { 'TONE-ROUTE set {0} (was {1}) hr=0x{2:x8}' -f $route, $old, [AudioListen.Api]::SetDefault($route) }
}
try { (New-Object System.Media.SoundPlayer '__WAV__').PlaySync() }
finally {
  if ($route -and $old -and $old -ne $route) { 'TONE-ROUTE restored {0} hr=0x{1:x8}' -f $old, [AudioListen.Api]::SetDefault($old) }
}
'@
$code = $code.Replace('__ROUTE__', $route).Replace('__CS__', $csFile.Replace("'", "''")).Replace('__WAV__', $wav.Replace("'", "''"))
& $ps -NoProfile -NonInteractive -EncodedCommand ([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($code))) 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { 'TONE-ERROR the player exited with {0}' -f $LASTEXITCODE; exit 6 }
'TONE-DONE seconds={0}' -f $Seconds
exit 0
