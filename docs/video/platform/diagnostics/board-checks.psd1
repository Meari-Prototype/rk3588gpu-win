# 视频诊断的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-PLAT-DIAG'
  Title   = 'Video diagnostics: the three video ETW events carry the same values as their kernel log lines, and a clean decode emits none'
  Minutes = 3
  # 只开临时 ETW 会话、离屏运行 vdecprobe 与系统自带的 logman、tracerpt，不出画面。
  Visible = 'none'
  # 事件的字段填写与写出（etw.h、etw.c）与三个挂点（vdec.c 的作业失败，vid_reset.c 的页错误与复位完成）。
  Paths   = @('driver/etw.h', 'driver/etw.c', 'driver/vdec.c', 'driver/vid_reset.c')
  Slices  = @(
    # etw-events：从缺省状态验证（不写开关、不重启 GPU 设备）。testing.md"开发板判据"一节的第 1、2 条与第 4 条的内核日志一半。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoEnable 为缺省（absent 或 1）。
    # 两步各开一个临时会话（logman -ets，provider RK3588Gpu.Kmd、关键字只开视频位 0x80、级别 5），运行一次 vdecprobe，
    # 停会话，tracerpt 转成 XML，按字段名认出三个视频事件，每个事件写一行 ETW-EV（十六进制统一成 8 位小写），末行
    # ETW-SUM 写各自的个数：
    #   quiet：vdecprobe -pcm（RESULT fail=0），三个视频事件都是 0 个，这一步的内核日志没有 E 行与故障。
    #   fault：vdecprobe -etwfault（两条真实故障，都过全部入口检查、直达 VDPU381）。A：176x144 I_PCM 的亮度基底
    #     指到一段只有一页驻留、紧邻的下一页没有映射的地址（ColmvGpu 保持原有效地址）；驱动的提交核对只看首地址
    #     那一页，这一笔因此过全部入口检查，单元写完第一页即写穿，IOMMU 报真实写页错 → 一行页错误行、一次
    #     engine reset (page fault)。B：main 段第 0 帧（320x240 单片 CABAC IDR，298 字节）的 slice header 首字节
    #     0x88 改成 0x8B（slice_type 10，非法），reg32 传 1 被驱动抬到 1.0 s 下限（软件预算 1.2 s、TDR 假设 2 s）：
    #     单元看门狗到点置 0x380 的 bit5 → 一行 failed (timeout)、一次 engine reset (decoder error)。
    #     两项之后各重建设备与上下文并解一帧 176x144 I_PCM 判通过。期望值由同一步的
    #     内核日志推出：每一行页错误行（vdec: page fault group … reported after the completion）有一个 VideoMmuFault，
    #     组号、地址、读写、STATUS、提交栅栏号与进程号相同；每一行作业失败行（vdec: job N failed (fail|timeout): …）
    #     有一个 VideoJobFailed，栅栏号、判定名与 0x380 的读数相同，节点是解码节点（事实 video.node.vdec）；每一行复位
    #     完成行（… engine reset (…) done: …, soft S hard H, node N resumes; after: iommu status A/B …）有一个
    #     VideoEngineReset，软硬复位次数、节点与两组 STATUS 相同。三种事件的个数各与日志行数相等，页错误、超时失败与
    #     复位完成各至少一行（探针的两条用例各造出一次）。
    # 会话开不起来（logman 返回非 0）或板上的 tracerpt 解不出字段名时不是被测功能的错，由两步的 Capture 前提判 INVALID。
    @{
      Name      = 'etw-events'
      Seconds   = 120
      Why       = 'Not measured on the board yet. Two temporary logman sessions with a tracerpt conversion each (a few seconds each), vdecprobe -pcm (two sizes, a few seconds) and vdecprobe -etwfault (two real faults: a one-page short output whose second page is unmapped (real write page fault, engine reset for a page fault) and the main segment frame 0 with an illegal slice_type (the unit watchdog at 1.0 s, engine reset for a decoder error); each followed by a device rebuild and one I_PCM frame), plus the kernel log of both steps; estimated 40 to 80 s, budget 120 s.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'quiet'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Capture = @(
            @{ Name = 'quiet_session'; Pattern = '^ETW-SESSION quiet start rc=(?<value>0)$'; Premise = 'logman starts a temporary ETW session for the RK3588Gpu.Kmd provider on the board.' }
          )
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$tag = 'quiet'
$dir = 'C:\rock5t\tmp\vid-etw'
$sess = 'rkvidetw'
$guid = '{396706f7-045a-57af-ac75-04ce12ebcd0e}'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$etl = Join-Path $dir "$tag.etl"
$xml = Join-Path $dir "$tag.xml"
Remove-Item -LiteralPath $etl, $xml -ErrorAction SilentlyContinue
& logman stop $sess -ets 2>&1 | Out-Null
$o = @(& logman start $sess -p $guid 0x80 5 -o $etl -ets 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
$rc = $LASTEXITCODE
"ETW-SESSION $tag start rc=$rc"
if ($rc -ne 0) { $o | Select-Object -First 3; exit 0 }
try {
  $p = @(& '{probe}\vdecprobe.exe' -pcm 2>&1 | ForEach-Object { "$_" })
  $prc = $LASTEXITCODE
  $p
  "PROBE-EXIT $tag rc=$prc"
} finally {
  & logman stop $sess -ets 2>&1 | Out-Null
  "ETW-SESSION $tag stop rc=$LASTEXITCODE"
}
& tracerpt $etl -of XML -o $xml -lr -y 2>&1 | Out-Null
"ETW-TRACERPT $tag rc=$LASTEXITCODE xml=$(if (Test-Path -LiteralPath $xml) { 'ok' } else { 'missing' })"
$n = @{ ev = 0; named = 0; mmu = 0; jobfail = 0; reset = 0; other = 0 }
if (Test-Path -LiteralPath $xml) {
  $doc = New-Object System.Xml.XmlDocument
  try { $doc.Load($xml) } catch { "ETW-XML $tag load failed: $($_.Exception.Message)" }
  foreach ($ev in @($doc.SelectNodes("//*[local-name()='Event']"))) {
    $pv = $ev.SelectSingleNode("*[local-name()='System']/*[local-name()='Provider']")
    if ($null -eq $pv -or $pv.GetAttribute('Guid') -notmatch '396706f7-045a-57af-ac75-04ce12ebcd0e') { continue }
    $n['ev'] += 1
    $f = @{}
    foreach ($d in @($ev.SelectNodes(".//*[local-name()='Data'][@Name]"))) { $f[$d.GetAttribute('Name')] = $d.InnerText.Trim() }
    if ($f.Count) { $n['named'] += 1 }
    if ($f.ContainsKey('Iova') -and $f.ContainsKey('Pid')) { $n['mmu'] += 1; "ETW-EV VideoMmuFault fields=$(@($f.Keys | Sort-Object) -join ',')" }
    elseif ($f.ContainsKey('Reason') -and $f.ContainsKey('Vdec0')) { $n['jobfail'] += 1; "ETW-EV VideoJobFailed fields=$(@($f.Keys | Sort-Object) -join ',')" }
    elseif ($f.ContainsKey('Soft') -and $f.ContainsKey('Hard')) { $n['reset'] += 1; "ETW-EV VideoEngineReset fields=$(@($f.Keys | Sort-Object) -join ',')" }
    else { $n['other'] += 1; "ETW-OTHER fields=$(@($f.Keys | Sort-Object) -join ',')" }
  }
}
"ETW-SUM $tag events=$($n['ev']) named=$($n['named']) mmu=$($n['mmu']) jobfail=$($n['jobfail']) reset=$($n['reset']) other=$($n['other'])"
exit 0
'@) }
        @{ Name = 'fault'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Capture = @(
            @{ Name = 'fault_session'; Pattern = '^ETW-SESSION fault start rc=(?<value>0)$'; Premise = 'logman starts a temporary ETW session for the RK3588Gpu.Kmd provider on the board.' }
            @{ Name = 'fault_decode'; Pattern = '^ETW-DECODE fault (?<value>ok)$'; Premise = 'tracerpt on the board writes the field names of the RK3588Gpu.Kmd TraceLogging events into its XML.' }
          )
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$tag = 'fault'
$dir = 'C:\rock5t\tmp\vid-etw'
$sess = 'rkvidetw'
$guid = '{396706f7-045a-57af-ac75-04ce12ebcd0e}'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$etl = Join-Path $dir "$tag.etl"
$xml = Join-Path $dir "$tag.xml"
Remove-Item -LiteralPath $etl, $xml -ErrorAction SilentlyContinue
& logman stop $sess -ets 2>&1 | Out-Null
$o = @(& logman start $sess -p $guid 0x80 5 -o $etl -ets 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
$rc = $LASTEXITCODE
"ETW-SESSION $tag start rc=$rc"
if ($rc -ne 0) { $o | Select-Object -First 3; exit 0 }
try {
  $p = @(& '{probe}\vdecprobe.exe' -etwfault 2>&1 | ForEach-Object { "$_" })
  $prc = $LASTEXITCODE
  $p
  "PROBE-EXIT $tag rc=$prc"
} finally {
  & logman stop $sess -ets 2>&1 | Out-Null
  "ETW-SESSION $tag stop rc=$LASTEXITCODE"
}
& tracerpt $etl -of XML -o $xml -lr -y 2>&1 | Out-Null
"ETW-TRACERPT $tag rc=$LASTEXITCODE xml=$(if (Test-Path -LiteralPath $xml) { 'ok' } else { 'missing' })"
function Get-Num([string]$v) { $s = "$v".Trim(); if ($s -match '^0[xX]([0-9A-Fa-f]+)$') { return [Convert]::ToUInt64($Matches[1], 16) }; if ($s -match '^[0-9]+$') { return [uint64]$s }; return $null }
function Get-Hex8([string]$v) { $x = Get-Num $v; if ($null -eq $x) { return 'unreadable' }; '{0:x8}' -f $x }
function Get-Pid16([string]$v) { $x = Get-Num $v; if ($null -eq $x) { return 'unreadable' }; '{0:X16}' -f $x }
$why = @('none', 'done', 'fail', 'timeout', 'page fault')
$n = @{ ev = 0; named = 0; mmu = 0; jobfail = 0; reset = 0; other = 0 }
if (Test-Path -LiteralPath $xml) {
  $doc = New-Object System.Xml.XmlDocument
  try { $doc.Load($xml) } catch { "ETW-XML $tag load failed: $($_.Exception.Message)" }
  foreach ($ev in @($doc.SelectNodes("//*[local-name()='Event']"))) {
    $pv = $ev.SelectSingleNode("*[local-name()='System']/*[local-name()='Provider']")
    if ($null -eq $pv -or $pv.GetAttribute('Guid') -notmatch '396706f7-045a-57af-ac75-04ce12ebcd0e') { continue }
    $n['ev'] += 1
    $f = @{}
    foreach ($d in @($ev.SelectNodes(".//*[local-name()='Data'][@Name]"))) { $f[$d.GetAttribute('Name')] = $d.InnerText.Trim() }
    if ($f.Count) { $n['named'] += 1 }
    if ($f.ContainsKey('Group') -and $f.ContainsKey('Iova') -and $f.ContainsKey('Write') -and $f.ContainsKey('Status') -and $f.ContainsKey('Pid') -and $f.ContainsKey('Fence')) {
      $n['mmu'] += 1
      $rw = if ((Get-Num $f['Write']) -ne 0) { 'write' } else { 'read' }
      "ETW-EV VideoMmuFault group=$(Get-Num $f['Group']) iova=0x$(Get-Hex8 $f['Iova']) rw=$rw status=0x$(Get-Hex8 $f['Status']) pid=$(Get-Pid16 $f['Pid']) fence=$(Get-Num $f['Fence'])"
    } elseif ($f.ContainsKey('Node') -and $f.ContainsKey('Fence') -and $f.ContainsKey('Reason') -and $f.ContainsKey('Vdec0')) {
      $n['jobfail'] += 1
      $r = Get-Num $f['Reason']
      $nm = if ($null -ne $r -and $r -lt 5) { $why[[int]$r] } else { 'out of range' }
      "ETW-EV VideoJobFailed node=$(Get-Num $f['Node']) fence=$(Get-Num $f['Fence']) reason=$r ($nm) vdec0=0x$(Get-Hex8 $f['Vdec0'])"
    } elseif ($f.ContainsKey('Node') -and $f.ContainsKey('Soft') -and $f.ContainsKey('Hard') -and $f.ContainsKey('Status0') -and $f.ContainsKey('Status1')) {
      $n['reset'] += 1
      "ETW-EV VideoEngineReset key=soft $(Get-Num $f['Soft']) hard $(Get-Num $f['Hard']), node $(Get-Num $f['Node']) status0=0x$(Get-Hex8 $f['Status0']) status1=0x$(Get-Hex8 $f['Status1'])"
    } else {
      $n['other'] += 1
      $t = $ev.SelectSingleNode(".//*[local-name()='RenderingInfo']/*[local-name()='Task']")
      "ETW-OTHER task=$(if ($t) { $t.InnerText.Trim() } else { 'none' }) fields=$(@($f.Keys | Sort-Object) -join ',')"
    }
  }
}
"ETW-SUM $tag events=$($n['ev']) named=$($n['named']) mmu=$($n['mmu']) jobfail=$($n['jobfail']) reset=$($n['reset']) other=$($n['other'])"
"ETW-DECODE $tag $(if ($n['ev'] -gt 0 -and $n['named'] -eq 0) { 'none: the provider events have no named fields in the tracerpt XML' } else { 'ok' })"
exit 0
'@) }
      )
      Extract   = @(
        # 内核日志一侧：fault 一步的页错误行、作业失败行（只取 vdec0 与 vdec1 的写法：带 0x380 读数）与复位完成行。
        @{ Name = 'kpf'; From = 'fault:klog'
          Pattern = 'vdec: page fault group (?<kgroup>\d+) addr 0x(?<kiova>[0-9a-f]{8}) (?<krw>read|write) \(STATUS 0x(?<kst>[0-9a-f]{8})\): pid (?<kpid>[0-9A-Fa-f]+) ctx \S+ fence (?<fence>\d+), reported after the completion' }
        @{ Name = 'kjf'; From = 'fault:klog'
          Pattern = 'vdec: job (?<fence>\d+) failed \((?<kwhy>fail|timeout)\): pid [0-9A-Fa-f]+, 0x380 = 0x(?<kst>[0-9a-f]{8}), ' }
        # -etwfault 的 A 写穿一页、B 由单元自己的看门狗结束：页错误行与超时失败行各至少一行（kpf、kto 的 Min 取
        # 默认 1）；复位行每次复位一行（页错误一次、超时一次，系统另做单引擎复位时再多一行，事件与行数同步增加）。
        @{ Name = 'kto'; From = 'fault:klog'; Pattern = 'vdec: job (?<fence>\d+) failed \(timeout\): pid ' }
        @{ Name = 'krst'; From = 'fault:klog'
          Pattern = 'engine reset \([a-z ]+\) done: \d+ job\(s\) aborted \(last fence \d+\), (?<key>soft (?<soft>\d+) hard (?<hard>\d+), node (?<node>\d+)) resumes; after: iommu status 0x(?<ks0>[0-9a-f]{8})/0x(?<ks1>[0-9a-f]{8}) ' }
        @{ Name = 'krall'; From = 'fault:klog'; Min = 0; Pattern = 'engine reset \([a-z ]+\) done: \d+ job\(s\) aborted \(last fence \d+\), soft \d+ hard \d+, node \d+ resumes' }
        # 事件一侧：按栅栏号接上作业失败行（节点要与事实比，单列）。
        @{ Name = 'ejf'; From = 'fault'; Join = 'kjf'; On = 'fence'
          Pattern = '^ETW-EV VideoJobFailed node=(?<enode>\d+) fence=(?<fence>\d+) reason=' }
        @{ Name = 'fsum'; From = 'fault'
          Pattern = '^ETW-SUM fault events=(?<fev>\d+) named=\d+ mmu=(?<fmmu>\d+) jobfail=(?<fjf>\d+) reset=(?<frst>\d+) other=\d+$' }
        @{ Name = 'qsum'; From = 'quiet'
          Pattern = '^ETW-SUM quiet events=(?<qev>\d+) named=\d+ mmu=(?<qmmu>\d+) jobfail=(?<qjf>\d+) reset=(?<qrst>\d+) other=\d+$' }
      )
      Checks    = @(
        # quiet：探针通过，三个视频事件都是 0 个，内核日志干净。
        @{ Id = 'quiet.probe'; From = 'quiet'; Kind = 'probe-result' }
        @{ Id = 'quiet.exit'; From = 'quiet'; Kind = 'match'; Pattern = '^PROBE-EXIT quiet rc=0$' }
        @{ Id = 'quiet.mmu'; ForEach = 'qsum'; Kind = 'value'; Value = '{qmmu}'; Equals = 0 }
        @{ Id = 'quiet.jobfail'; ForEach = 'qsum'; Kind = 'value'; Value = '{qjf}'; Equals = 0 }
        @{ Id = 'quiet.reset'; ForEach = 'qsum'; Kind = 'value'; Value = '{qrst}'; Equals = 0 }
        @{ Id = 'quiet.klog'; From = 'quiet:klog'; Kind = 'klog-clean' }
        # fault：探针的两个故障用例都通过（之后各解一帧 I_PCM）。
        @{ Id = 'fault.probe'; From = 'fault'; Kind = 'probe-result' }
        @{ Id = 'fault.exit'; From = 'fault'; Kind = 'match'; Pattern = '^PROBE-EXIT fault rc=0$' }
        # 每一行日志都有同值的事件（字段按日志行的取值代入：地址与 STATUS 两边都是 8 位小写十六进制，进程号两边都是
        # 内核日志 %p 的写法，16 位大写十六进制）。
        @{ Id = 'mmu.f{fence}.fields'; ForEach = 'kpf'; From = 'fault'; Kind = 'match'
          Pattern = '^ETW-EV VideoMmuFault group={kgroup} iova=0x{kiova} rw={krw} status=0x{kst} pid={kpid} fence={fence}$' }
        @{ Id = 'jobfail.f{fence}.fields'; ForEach = 'kjf'; From = 'fault'; Kind = 'match'
          Pattern = '^ETW-EV VideoJobFailed node=[0-9]+ fence={fence} reason=[0-9]+ \({kwhy}\) vdec0=0x{kst}$' }
        @{ Id = 'jobfail.f{fence}.node'; ForEach = 'ejf'; Kind = 'value'; Value = '{enode}'; Equals = '{fact:video.node.vdec}' }
        @{ Id = 'reset.n{node}s{soft}h{hard}.fields'; ForEach = 'krst'; From = 'fault'; Kind = 'match'
          Pattern = '^ETW-EV VideoEngineReset key={key} status0=0x{ks0} status1=0x{ks1}$' }
        # 个数相等：事件不多也不少。
        @{ Id = 'count.mmu'; ForEach = 'fsum'; Kind = 'value'; Value = '{fmmu}'; Equals = '{#kpf}' }
        @{ Id = 'count.jobfail'; ForEach = 'fsum'; Kind = 'value'; Value = '{fjf}'; Equals = '{#kjf}' }
        @{ Id = 'count.reset'; ForEach = 'fsum'; Kind = 'value'; Value = '{frst}'; Equals = '{#krall}' }
        @{ Id = 'info.quiet'; From = 'quiet'; Kind = 'info'; Pattern = '^ETW-(SESSION|TRACERPT|SUM|XML|OTHER|EV) ' }
        @{ Id = 'info.fault'; From = 'fault'; Kind = 'info'; Pattern = '^ETW-(SESSION|TRACERPT|SUM|DECODE|XML|OTHER) ' }
        @{ Id = 'info.events'; From = 'fault'; Kind = 'info'; Pattern = '^ETW-EV ' }
      )
    }
  )
}
