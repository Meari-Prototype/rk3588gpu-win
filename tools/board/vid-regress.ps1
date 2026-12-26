# vid-regress.ps1：硬件视频的完整回归（回归一步）。在开发板上一次运行现有的视频探针：
# vdecprobe 的 D3DKMT、D3D11、D3D9 各组与 x64、x86 两个架构，vencprobe 各组，核作业计数与内核日志，
# 最后做故障注入与收尾核对。探针都不开窗口（D3D9 各组在会话 1 建不显示的窗口化设备）。可见画面只有一种：
# 会话 1 的每次调用（dec-d3d9 与 dec-arch 的两项，共三次）由计划任务起 cmd.exe（探针输出要重定向到文件），
# 控制台用户的桌面上出现一个控制台窗口（深色背景、浅色标题栏，输出都进了文件，窗口里没有文字），探针结束时
# 消失；每次调用出现与消失各一次，相隔为探针的运行时间（数秒以上）。
# 会话 1 的计划任务以 RunLevel Highest 运行（控制台用户的管理员令牌）：探针输出写进日志目录 C:\rock5t\gpu\logs 下，
# 这个目录只给 SYSTEM 与 Administrators（安装脚本 install-gpu.ps1 的 Set-GpuLogDirAcl），受限令牌的 cmd 重定向
# 被拒绝访问，不写出输出文件、以 1 退出。
# 用法、步骤与判据见 docs/video/testing/apps/reference.md 的"回归一步"。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-APPS
<#
.SYNOPSIS
  在开发板上运行硬件视频的完整回归。每步一行 PASS/FAIL/INFO，末行 RESULT: PASS|FAIL|STOPPED，
  退出码 = 失败步数（STOPPED 为 1）。-DryRun 只打印计划。

.DESCRIPTION
  步骤（会话 0 指运行本脚本的 ssh 会话，会话 1 指控制台用户的桌面会话）：
    state      gpudiag state 与适配器类键的四个专利开关、Parameters 的 VideoEnc；video_jobs 没有或 nodes 小于 2 时停止。
    dec-kmt    vdecprobe -reject -empty -pcm -h264 -vp9 -hevc（AV1 有节点时加 -av1），会话 0。
    dec-d3d11  vdecprobe -d3d11caps -d3d11dec -d3d11vp -d3d11e2e -expect-h264 -expect-hevc，会话 0。
    dec-d3d9   vdecprobe -d3d11mf -d3d9caps -d3d9dec -d3d9mf -d3d9vp -dxvahd -expect-h264 -expect-hevc，会话 1
               （-d3d11mf 要系统的 Media Foundation H.264 解码器，它在会话 0 无法创建、在会话 1 可以创建）。
    dec-arch   x64、x86 的 vdecprobe：-d3d11caps -d3d11dec（会话 0）与 -d3d9caps -d3d9dec（会话 1）。
    enc-kmt    vencprobe -reject -h264e -h265e；-h264e -rc all；-h265e -rc all（编码有节点时），会话 0。
    d3d12      可选（-D3d12Video）：子进程环境 RK_D3D12=1、RK_D3D12_LEVEL=11_0，d3d12probe -vcaps -vdec -venc -vproc -vaux
               与 probe-x64\d3d12probe -vcaps -vdec，带五个 -expect-*，会话 0。
    mft        可选（-Hmft）：hmftprobe list -activate；hmftenc -enum 两种编码（ARM64 与 probe-x64\，子进程环境
               RK_D3D12=1）；hmftenc -sinkwriter -manager d3d11 -expect-ours 两种编码（照常判 PASS/FAIL）与
               hmftenc -sinkwriter -manager d3d12 两种编码（只记 INFO，见下），会话 0。八项 hmftenc 只在
               VideoEnc 与对应编码的专利开关读作开时排进计划，关时记 SKIP 并写是哪个开关。
               d3d12 的两项永不判 FAIL：系统的 Sink Writer 向 D3D12 设备管理器取 IDXGIDevice 得到 E_NOINTERFACE，
               就跳过按适配器的 MFTEnum2，激活 MFTEnumEx 排序后的第一项；本项目的 HMFT 没有 merit，第一项总是系统或
               商店的软件编码器（见 docs/video/encode/hmft/platform.md）。这两项只把选中的变换
               （hmftenc 的 SINKWRITER 行）写进说明，平台行为变了一眼能看出。
    jobs      state 与 enc-kmt 之后两次 gpudiag state 的计数增量：各段 fail、timeout、reset、fault 为 0，
               跑过的段 done 增加。跑了带 -vaux 的 d3d12 一步时（-D3d12Video），video_jobs 段（H.264，节点 1）的
               fail、timeout 只记读数：错误帧一段按设计每帧判失败或超时（vaux_decode_stats 要的 Status 2/3 正是它的
               结果），reset、fault 仍要 0，其余各段照旧判。
    klog       等 3 s 让内核日志落盘（落盘线程每秒一次），state 之后新写的一段里没有新的 E 行种类（日志期间轮转时
               接上 .log.1 的尾段）。跑了带 -vaux 的 d3d12 一步时，vdec: job … failed (fail|timeout) 这一种按同一条
               理由放过并写进结果行，其余种类照旧算新的。
    fault      vdecprobe -fault；AV1 有节点时 -av1fault；编码有节点时 vencprobe -fault（-NoFault 跳过）。
               三项都只判探针的 RESULT 行：坏地址是"影子里没有映射"的地址，驱动在提交入口拒绝它（原因码 12
               RKG_VID_REJ_IOVA_MAP，探针判 refused）与更早的驱动让单元读到没有映射的页（页错误 + 引擎复位）
               都算通过；故障类计数在故障步之前判，被拒绝的一笔算 reject，不算 fail。
    after      vdecprobe -pcm 与 kmtsmoke-arm64.exe -Timeout 5000：故障之后解码与 3D 仍然正常。
    baseline   可选（-Baseline <目录>）：与上一次回归的日志目录里同名的输出逐份对照，另比计数增量。
  三个可选步不请求时计划里各有一行 skipped: not requested；请求了而包里没有程序时记 INFO 并写原因。
  mft 一步的八项 hmftenc 按开关判：VideoEnc（Parameters）与对应编码的专利开关（VideoEncodeH264、VideoEncodeHevc）
  读作关时这一项记 SKIP，说明写 skipped: <开关名> off；读作开时 hmftenc 的 d3d12 encoder codec … supported=0 与
  0xC00D6D76（MF_E_UNSUPPORTED_D3D_TYPE）都判 FAIL，不记 INFO（编码能力回退不是放过的理由）。例外只有
  -sinkwriter -manager d3d12 的两项：按平台行为一律记 INFO（超时也是），说明写原因、SINKWRITER 行与 hmftenc 的末行。
  hmftprobe list -activate 是 MFT 注册的核对，不受编码开关影响。
  探针的判定只看探针自己的 RESULT 行：pass 大于 0、fail=0、exit=0；pass=0 fail=0 不算通过。
  两个专利开关都开、AV1 与编码都有节点时，解码各步与编码一步的 SKIP 判失败，只放过运行状态说明得了的几类：
  编码一步的 -decode、-drift 两类（会话 0 无法创建 Media Foundation H.264 解码器，vencprobe 在会话 0 运行）；
  IEP2 没有节点时解码各步的自适应去隔行四项（vp_deint_adaptive、vp_deint_adaptive_order、d9vp_deint_adaptive、
  hd_deint_adaptive：用户态驱动只在有 IEP2 节点时报自适应去隔行）；VEPU121 四核都没有节点时编码一步的 reject-u6-
  各项（它们要 VEPU121 的节点）。另有一类按开发板缺前提放过：dec-d3d9 的 mf_mpeg2、d9_mf_mpeg2 两项原因末尾是
  (hr=0xc004f011)（SL_E_LICENSE_FILE_NOT_INSTALLED，系统没有 MPEG-2 解码许可）时，每项另写一行 [SKIP] 读数（项名、
  返回值与含义、探针的原因）；d9_mf_mpeg2 的原因是 MFT_MESSAGE_SET_D3D_MANAGER 被拒、末尾 (hr=0x80004002)（E_NOINTERFACE，
  系统先找到的商店 MPEG-2 扩展只用 D3D11）时同样放过并写读数；同两项换成别的返回值照旧判失败。其它情况下 SKIP 只列在说明里。
  本脚本不写注册表、不重启 GPU 设备、不改开关：期望按运行状态推（AV1、编码、IEP2、VEPU121 有没有节点取 gpudiag
  state 的 video_jobs_inflight 行，专利开关读适配器类键）。会话 1 的调用是一次性的交互计划任务：principal 是控制台
  用户、LogonType Interactive、RunLevel Highest、不存密码；没有控制台用户时这些调用记 INFO，有控制台用户而调用
  没有输出时记 FAIL。
  以管理员运行。

.PARAMETER Package
  驱动包目录（缺省脚本所在目录）。ARM64 探针在包根，x64、x86 的 vdecprobe 在 probe-x64\ 与 probe-x86\。

.PARAMETER GpuRoot
  板上工作目录（缺省 C:\rock5t\gpu）。工具的备用位置 <GpuRoot>\tools\、内核日志与日志目录的父目录。

.PARAMETER LogDir
  本次回归的日志目录（缺省 <GpuRoot>\logs\vid-regress-<yyyyMMdd-HHmmss>）。

.PARAMETER KernelLog
  内核日志路径（缺省 <GpuRoot>\logs\rk3588gpu-kernel.log）。

.PARAMETER TimeoutSec
  每次外部调用的超时秒数（缺省 300）。到时结束进程，该调用记 FAIL。

.PARAMETER NoFault
  不运行 fault 一步的故障注入。

.PARAMETER NoMultiArch
  不运行 dec-arch 一步（x64、x86 的 vdecprobe）。

.PARAMETER D3d12Video
  运行 d3d12 一步（D3D12 视频各组）。缺省不运行：D3D12 视频上板通过之前这一步会因功能没有而失败。

.PARAMETER Hmft
  运行 mft 一步（驱动包里的硬件编码 MFT）。缺省不运行，理由同上。八项 hmftenc 只在 VideoEnc 与对应编码的专利开关
  读作开时运行；关时这一项记 SKIP 并写开关名，开时没有 D3D12 编码支持（supported=0、0xC00D6D76）判失败；
  -sinkwriter -manager d3d12 的两项只记 INFO（见上面 mft 一步的说明）。

.PARAMETER Baseline
  上一次回归的日志目录；给出时最后与它逐份对照（baseline 一步）。

.PARAMETER Vdecprobe / VdecprobeX64 / VdecprobeX86 / Vencprobe / Kmtsmoke / Gpudiag / D3d12probe / D3d12probeX64 / Hmftprobe / Hmftenc / HmftencX64
  覆盖工具路径；不给时先查包目录，再查 <GpuRoot>\tools\。

.PARAMETER DryRun
  按假定的运行状态（两开关开、AV1 与编码都有节点、IEP2 与 VEPU121 没有节点、有控制台用户）打印计划，不运行任何程序、
  不建目录、不写文件，退出码 0。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\vid-regress.ps1 -DryRun

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\vid-regress.ps1 -NoFault
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Package = $PSScriptRoot,
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$LogDir = '',
  [string]$KernelLog = '',
  [ValidateRange(10, 3600)][int]$TimeoutSec = 300,
  [switch]$NoFault,
  [switch]$NoMultiArch,
  [string]$Vdecprobe = '',
  [string]$VdecprobeX64 = '',
  [string]$VdecprobeX86 = '',
  [string]$Vencprobe = '',
  [string]$Kmtsmoke = '',
  [string]$Gpudiag = '',
  [switch]$D3d12Video,
  [switch]$Hmft,
  [string]$Baseline = '',
  [string]$D3d12probe = '',
  [string]$D3d12probeX64 = '',
  [string]$Hmftprobe = '',
  [string]$Hmftenc = '',
  [string]$HmftencX64 = '',
  [switch]$DryRun
)

# ---------------------------------------------------------------------------------------------
# 纯函数（单测 tools/test/test-vid-regress.ps1 用 AST 取出逐个核对；不读脚本级变量）
# ---------------------------------------------------------------------------------------------

# 探针输出的结论：最后一行 RESULT（行首没有时找拼在别的输出后面的，标准错误与标准输出可能混在一行），
# FAIL 与 SKIP 的 TEST 名；SkipWhy 与 Skips 一一对应，是每行 SKIP 之后的原因原文。没有 RESULT 时 Line 为空串。
function Get-ProbeResult([string[]]$Lines) {
  $res = ''
  foreach ($l in $Lines) { if ($l -match '^RESULT ') { $res = $l } }
  if (-not $res) {
    foreach ($l in $Lines) { $m = [regex]::Match($l, 'RESULT pass=\d+ fail=\d+.*$'); if ($m.Success) { $res = $m.Value } }
  }
  $pass = -1; $fail = -1; $exit = -1
  $m = [regex]::Match($res, 'RESULT pass=(\d+) fail=(\d+)(?: \S+)* exit=(-?\d+)')
  if ($m.Success) { $pass = [int]$m.Groups[1].Value; $fail = [int]$m.Groups[2].Value; $exit = [int]$m.Groups[3].Value }
  $fails = @(); $skips = @(); $skipWhy = @()
  foreach ($l in $Lines) {
    if ($l -match '^TEST\s+(\S+)\s+FAIL\b') { $fails += $Matches[1] }
    elseif ($l -match '^TEST\s+(\S+)\s+SKIP\b\s*(.*)$') { $skips += $Matches[1]; $skipWhy += $Matches[2] }
  }
  [pscustomobject]@{ Line = $res; Pass = $pass; Fail = $fail; Exit = $exit; Fails = $fails; Skips = $skips; SkipWhy = $skipWhy }
}

# 探针一次调用的判定。Strict 时 SKIP 判失败，例外有两种：
#   AllowSkip：允许 SKIP 的 TEST 名的正则，空串表示没有；
#   AllowMissing：开发板缺前提时允许的 SKIP，每项 { Name = TEST 名的正则; Hr = 小写的 0x 加 8 位十六进制; Means = 这个
#   返回值的名字与含义; 可选 Why = 原因原文须匹配的正则 }。SKIP 原因的末尾是 (hr=<Hr>)（探针的写法）且名字符合（给了 Why 时
#   原因也符合）时才放过，同一项换成别的返回值照旧判失败。
# 按缺前提放过的项每项一行读数（项名、返回值、含义与探针的原因原文）放在 Missing，由调用方另起一行写出。
function Get-ProbeVerdict([string[]]$Lines, [bool]$Strict = $false, [string]$AllowSkip = '', [object[]]$AllowMissing = @()) {
  $r = Get-ProbeResult $Lines
  if (-not $r.Line) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line'; Missing = @() } }
  $note = "last RESULT: $($r.Line)"
  if ($r.Pass -lt 0) { return [pscustomobject]@{ Ok = $false; Note = "$note; want RESULT pass=<n> fail=<n> exit=<n>"; Missing = @() } }
  if ($r.Fails.Count) { $note += "; FAIL: $(@($r.Fails | Select-Object -First 3) -join ', ')$(if ($r.Fails.Count -gt 3) { " (+$($r.Fails.Count - 3) more)" })" }
  $ok = ($r.Pass -gt 0) -and ($r.Fail -eq 0) -and ($r.Exit -eq 0)
  if ($r.Pass -eq 0 -and $r.Fail -eq 0) { $note += '; nothing was run (pass=0 fail=0)' }
  elseif (-not $ok) { $note += '; want pass>0 fail=0 exit=0' }
  $missing = @()
  if ($r.Skips.Count) {
    $bad = @(); $short = @()
    for ($i = 0; $i -lt $r.Skips.Count; $i++) {
      $name = $r.Skips[$i]; $why = $r.SkipWhy[$i]
      if ($AllowSkip -and $name -match $AllowSkip) { continue }
      $hr = if ($why -match '\(hr=(0x[0-9a-fA-F]{8})\)\s*$') { $Matches[1].ToLowerInvariant() } else { '' }
      $env = @($AllowMissing | Where-Object { $_ -and $hr -and $name -match $_.Name -and $hr -ceq $_.Hr -and (-not $_.PSObject.Properties['Why'] -or $why -match $_.Why) })
      if (-not $env.Count) { $bad += $name; continue }
      $short += "$name hr=$hr"
      $missing += "${name}: hr=$hr $($env[0].Means); probe: $(($why -replace '\s*\(hr=0x[0-9a-fA-F]{8}\)\s*$', ''))"
    }
    $note += "; SKIP: $($r.Skips -join ', ')"
    if (-not $Strict) { $missing = @() }
    elseif ($short.Count) { $note += "; SKIP allowed, prerequisite missing on the board: $($short -join ', ')" }
    if ($Strict -and $bad.Count) { $ok = $false; $note += "; SKIP not allowed (both patent switches on, AV1 and encoding have nodes): $($bad -join ', ')" }
  }
  [pscustomobject]@{ Ok = [bool]$ok; Note = $note; Missing = $missing }
}

# kmtsmoke 的判定（与整套回归的 kmtsmoke 一步相同）：退出码 0，且有以 RESULT PASS 开头的行。
function Get-KmtsmokeVerdict([string[]]$Lines, [int]$ExitCode) {
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  $line = if ($res.Count) { [string]$res[0] } else { '' }
  $ok = ($ExitCode -eq 0) -and ($line -match '^RESULT PASS')
  $note = "exit $ExitCode; last RESULT: $(if ($line) { $line } else { '(none)' })"
  if (-not $ok) { $note += '; want exit 0 and a line starting with RESULT PASS' }
  [pscustomobject]@{ Ok = [bool]$ok; Note = $note }
}

# gpudiag state 的作业计数行：行名以 video_jobs 开头、不是 video_jobs_inflight、不含 not reported 的每一行
# 解析成"段名 → 字段 → 值"。不认识的段名照收（两核调度可能多出解码核的行）。", last " 之后是状态字，不收。
function Get-VideoJobs([string[]]$Lines) {
  $seg = [ordered]@{}
  foreach ($l in $Lines) {
    $m = [regex]::Match($l, '^\s*(video_jobs\w*)\s+(.*)$')
    if (-not $m.Success) { continue }
    $name = $m.Groups[1].Value; $body = $m.Groups[2].Value
    if ($name -eq 'video_jobs_inflight' -or $body -match 'not reported') { continue }
    $body = ($body -split ', last ')[0]
    $f = [ordered]@{}
    foreach ($kv in [regex]::Matches($body, '(\w+) (\d+)')) { $f[$kv.Groups[1].Value] = [int64]$kv.Groups[2].Value }
    $seg[$name] = $f
  }
  return $seg
}

# 两次计数的增量：After 的每一段每一字段减去 Before 的同名值（Before 没有该段或字段时按 0）。
function Get-VideoJobsDelta($Before, $After) {
  $d = [ordered]@{}
  foreach ($s in $After.Keys) {
    $f = [ordered]@{}
    foreach ($k in $After[$s].Keys) {
      $b = if ($Before.Contains($s) -and $Before[$s].Contains($k)) { $Before[$s][$k] } else { 0 }
      $f[$k] = $After[$s][$k] - $b
    }
    $d[$s] = $f
  }
  return $d
}

# 计数增量的判定。故障类字段 fail、timeout、reset、fault 每段为 0（reject 不算：-reject 各组按设计增加它）；
# 解码段（除 video_jobs_enc、video_jobs_av1 以外的各段）的 done 合计增加；Av1Ran 时 video_jobs_av1 的 done
# 增加；EncRan 时 video_jobs_enc 的 done 增加。计数变小说明期间重启过设备，判失败。
# VauxRan 为真（本批跑了带 -vaux 的 d3d12 一步）时，video_jobs 段（H.264 解码，节点 1）的 fail、timeout 只记读数：
# -vaux 的 vaux_decode_stats 与 vaux_resolve 按设计解一串坏帧（片头截断、片表错、slice 丢弃等），每个坏帧在解码核上
# 判失败或超时是"解码统计要报 Status 2/3"的前提，不是驱动缺陷。reset、fault 仍要 0（引擎复位与页错误不在设计之内）；
# 这一段记录成 note 里的一句，别的段照旧判。
function Get-JobsVerdict($Delta, [bool]$Av1Ran, [bool]$EncRan, [bool]$VauxRan = $false) {
  $bad = @(); $parts = @(); $notes = @()
  foreach ($s in $Delta.Keys) {
    $allowFault = $VauxRan -and $s -ceq 'video_jobs'
    foreach ($k in @('fail', 'timeout', 'reset', 'fault')) {
      if (-not $Delta[$s].Contains($k) -or $Delta[$s][$k] -eq 0) { continue }
      if ($allowFault -and ($k -ceq 'fail' -or $k -ceq 'timeout')) {
        $notes += "$s $k +$($Delta[$s][$k]) (recorded: -vaux decodes corrupted frames on purpose)"
        continue
      }
      $bad += "$s $k +$($Delta[$s][$k]) (want 0)"
    }
    foreach ($k in $Delta[$s].Keys) {
      if ($k -ne 'nodes' -and $Delta[$s][$k] -lt 0) { $bad += "$s $k $($Delta[$s][$k]) (went down: was the device restarted?)" }
    }
    if ($Delta[$s].Contains('done')) { $parts += "$s done +$($Delta[$s]['done'])" }
  }
  $decSegs = @($Delta.Keys | Where-Object { $_ -ne 'video_jobs_enc' -and $_ -ne 'video_jobs_av1' })
  $decDone = 0
  foreach ($s in $decSegs) { if ($Delta[$s].Contains('done')) { $decDone += $Delta[$s]['done'] } }
  if (-not $decSegs.Count) { $bad += 'no decoding counter line (video_jobs)' }
  elseif ($decDone -le 0) { $bad += "decoding done +$decDone over $($decSegs -join ', ') (want > 0)" }
  foreach ($want in @(@('video_jobs_av1', $Av1Ran), @('video_jobs_enc', $EncRan))) {
    if (-not $want[1]) { continue }
    if (-not $Delta.Contains($want[0]) -or -not $Delta[$want[0]].Contains('done')) { $bad += "$($want[0]) line missing (want done > 0)" }
    elseif ($Delta[$want[0]]['done'] -le 0) { $bad += "$($want[0]) done +$($Delta[$want[0]]['done']) (want > 0)" }
  }
  $note = $parts -join ', '
  if ($notes.Count) { $note += "; $($notes -join '; ')" }
  if ($bad.Count) { $note += "; $($bad -join '; ')" }
  elseif ($notes.Count) { $note += '; the other segments fail/timeout/reset/fault deltas all 0' }
  else { $note += '; fail/timeout/reset/fault deltas all 0' }
  [pscustomobject]@{ Ok = ($bad.Count -eq 0); Note = $note }
}

# hmftprobe list -activate 的判定。Names 是期望的友好名。每个期望名：MFTEnumEx flags=0x44 一组里恰好一行、
# vendor=VEN_50434B52（本驱动适配器的厂商号），紧随的 activate 行 hr=0x00000000；MFTEnum2 flags=0x44 至少
# 一个适配器下期望名都在；最后一行以 RESULT: 开头（运行者附加的 exit=<n> 与 VIDREG_EXIT_<n> 行不算）。
function Get-HmftListVerdict([string[]]$Lines, [string[]]$Names) {
  $L = @($Lines)
  $bad = @()
  $hits = @{}
  foreach ($n in $Names) { $hits[$n] = @() }
  $byAdapter = [ordered]@{}
  for ($i = 0; $i -lt $L.Count; $i++) {
    $m = [regex]::Match($L[$i], '^(MFTEnumEx|MFTEnum2) flags=0x44 adapter=(\S+) idx=\d+ name="([^"]*)"')
    if (-not $m.Success) { continue }
    $name = $m.Groups[3].Value
    if ($m.Groups[1].Value -eq 'MFTEnum2') {
      $ad = $m.Groups[2].Value
      if (-not $byAdapter.Contains($ad)) { $byAdapter[$ad] = @() }
      $byAdapter[$ad] += $name
      continue
    }
    if (-not $hits.ContainsKey($name)) { continue }
    $vendor = if ($L[$i] -match '\bvendor=(\S+)') { $Matches[1] } else { '(none)' }
    $next = if ($i + 1 -lt $L.Count) { $L[$i + 1] } else { '' }
    $act = if ($next -match '^\s+activate hr=(0x[0-9A-Fa-f]+)') { $Matches[1] } else { '' }
    $hits[$name] += [pscustomobject]@{ Vendor = $vendor; Activate = $act }
  }
  foreach ($n in $Names) {
    $h = @($hits[$n])
    if (-not $h.Count) { $bad += "`"$n`" not listed by MFTEnumEx flags=0x44"; continue }
    if ($h.Count -ne 1) { $bad += "`"$n`" listed $($h.Count) times by MFTEnumEx flags=0x44 (want 1)" }
    if ($h[0].Vendor -ne 'VEN_50434B52') { $bad += "`"$n`" vendor=$($h[0].Vendor) (want VEN_50434B52)" }
    if (-not $h[0].Activate) { $bad += "`"$n`" has no activate line after it (was list run with -activate?)" }
    elseif ($h[0].Activate -ne '0x00000000') { $bad += "`"$n`" activate hr=$($h[0].Activate) (want 0x00000000)" }
  }
  $full = @($byAdapter.Keys | Where-Object { $ad = $_; @($Names | Where-Object { $byAdapter[$ad] -notcontains $_ }).Count -eq 0 })
  if (-not $full.Count) {
    $seen = @($byAdapter.Keys | ForEach-Object { "$_ [$($byAdapter[$_] -join ', ')]" })
    $bad += "MFTEnum2 flags=0x44: no adapter lists all expected names (adapters: $(if ($seen.Count) { $seen -join '; ' } else { 'none' }))"
  }
  $tail = @($L | Where-Object { $_.Trim() -and $_ -notmatch '^(exit=-?\d+|VIDREG_EXIT_)' } | Select-Object -Last 1)
  $last = if ($tail.Count) { $tail[0].Trim() } else { '(none)' }
  if ($last -notmatch '^RESULT:') { $bad += "last line '$last' does not start with RESULT: (did hmftprobe finish?)" }
  $note = if ($bad.Count) { $bad -join '; ' } else {
    "MFTEnumEx flags=0x44: $($Names.Count) expected name(s) once each, vendor VEN_50434B52, activate hr=0x00000000; MFTEnum2 flags=0x44: all under $($full -join ', '); $last"
  }
  [pscustomobject]@{ Ok = ($bad.Count -eq 0); Note = $note }
}

# hmftenc 一次调用的判定：最后一行 hmftenc: PASS (...) 且退出码 0 为通过。失败的原因有两类是本驱动没有向 D3D12
# 报这种编码（hmftenc 选适配器时打印的 d3d12 encoder codec <codec> supported=0，或 MFT 取设备时返回的
# MF_E_UNSUPPORTED_D3D_TYPE 0xC00D6D76）：这两类是编码能力的回退，判失败，不记 INFO。计划只在 VideoEnc 与对应
# 编码的专利开关读作开时排进这一步；开关读作关的项在计划里已记 SKIP 并写是哪个开关，不会走到这里。
# 结论行写 D3D12CreateDevice failed 与 hr=0x887A0004 时仍判失败：这一步的子进程环境已经设了 RK_D3D12=1，
# 这一行说明开关没有生效或用户态驱动拒绝了这个进程，是真失败；说明里写出到哪里查拒绝的原文。
# InfoWhy 不为空的项（计划里 -sinkwriter -manager d3d12 的两项，见 Get-VidRegressPlan）只记 INFO（Ok 为 $null），
# 无论末行是 PASS 还是 FAIL：说明依次写 info only 与原因、全部 SINKWRITER 行（选中的变换与编码器名）、上面照常
# 判出的说明。
function Get-HmftencVerdict([string[]]$Lines, [int]$ExitCode, [string]$InfoWhy = '') {
  $res = @($Lines | Where-Object { $_ -match '^hmftenc: (PASS|FAIL)\b' } | Select-Object -Last 1)
  $ok = $false
  if (-not $res.Count) {
    $note = "exit $ExitCode; no 'hmftenc: PASS|FAIL' line"
  } else {
    $line = $res[0].Trim()
    $cap = @($Lines | Where-Object { $_ -match '^\s*d3d12 encoder codec \S+ supported=0\b' } | Select-Object -First 1)
    if ($line -match '^hmftenc: PASS') {
      $ok = ($ExitCode -eq 0)
      $note = "exit $ExitCode; $line$(if (-not $ok) { '; want exit 0' })"
    } elseif ($cap.Count) {
      $note = "the driver does not report this encoding to D3D12, a capability regression ($($cap[0].Trim())); $line"
    } elseif ($line -match '(?i)0xC00D6D76') {
      $note = "the MFT found no D3D12 encoding support (0xC00D6D76 MF_E_UNSUPPORTED_D3D_TYPE), a capability regression; $line"
    } else {
      $hint = ''
      if ($line -match 'D3D12CreateDevice failed' -and $line -match '(?i)0x887A0004') {
        $hint = '; the D3D12 user-mode driver did not admit the process (RK_D3D12=1 is set for this step; check the d3d12umd log for "OpenAdapter12: REFUSE")'
      }
      $note = "exit $ExitCode; $line$hint"
    }
  }
  if ($InfoWhy) {
    $sw = @($Lines | Where-Object { $_ -match '^SINKWRITER ' } | ForEach-Object { $_.Trim() })
    return [pscustomobject]@{ Ok = $null; Note = "info only, $InfoWhy; $(if ($sw.Count) { $sw -join '; ' } else { 'no SINKWRITER line' }); $note" }
  }
  [pscustomobject]@{ Ok = $ok; Note = $note }
}

# 两份探针输出的对照（与上一次回归比）：TEST 行取"名 状态"的有序表逐项比；含 crc 或 md5 的行（不分大小写）
# 先做两条换算：luid=0x…:0x… 换成 luid=#（适配器 LUID 每次开机都变）；<n>-><n> 形式的前后读数换成 #->#
# （例如 dec_av1_counters 一行的 Av1Done 59->61 是驱动的累计计数，取决于本次之前设备做过多少作业；增量
# delta、mismatch 保留，计数的增量另由 baseline jobs 一项比较）。换算之后取"用例名—值"比较：整行里含耗时
# （fence 1 in 16 ms 对 in 0 ms）与地址（va=0x…），每次运行都可能不同，判据要核的是输出是否相同。
#   用例名：行首 INFO 之后、第一个冒号之前的一段，正则 ^INFO\s+([^\s:]+):
#   值：行内全部 crc、md5、expected 之后紧跟的一项，依次连成一串；一项是 0x 开头的十六进制、32 位十六进制
#       或原文 (hidden)（不分大小写）。(hidden) 是探针不出值时的写法，照原文比，不当作取不到值。
#   键：两条都取到时为 <用例名>#<k>，k 是同一用例名下取到值的行的序号（从 1 起），因为同一用例名下可以
#       有多行（例如 vp9-conf-lf-deltas-25 的 array frame 25 与 separate frame 25）。
# 用例名或值取不到的行（例如 dec_av1_counters … md5 mismatch=0）仍按换算后的整行比。两张表逐项相同为相同。
# 说明的格式不变：不同时写出本次独有的整行（换算之后），读回归结果的人看到的是原文。
function Compare-ProbeOutput([string[]]$Base, [string[]]$New) {
  $tests = { param($ls) @($ls | Where-Object { $_ -match '^TEST\s+\S+\s+\S+' } | ForEach-Object { $p = -split $_; "$($p[1]) $($p[2])" }) }
  $sums = {
    param($ls)
    $seen = @{}
    foreach ($ln in $ls) {
      if ($ln -notmatch '(?i)crc|md5') { continue }
      $x = $ln -replace 'luid=0x[0-9a-fA-F]+:0x[0-9a-fA-F]+', 'luid=#' -replace '\b\d+->\d+\b', '#->#'
      $item = $x
      if ($x -match '^INFO\s+([^\s:]+):') {
        $name = $Matches[1]
        $vals = @([regex]::Matches($x, '(?i)(?:crc|md5|expected)\s+(0x[0-9a-f]+|[0-9a-f]{32}|\(hidden\))') |
          ForEach-Object { $_.Groups[1].Value })
        if ($vals.Count) {
          $k = $(if ($seen.ContainsKey($name)) { $seen[$name] + 1 } else { 1 })
          $seen[$name] = $k
          $item = "$name#$k=" + ($vals -join ' ')
        }
      }
      [pscustomobject]@{ Item = $item; Line = $x }
    }
  }
  $tb = @(& $tests $Base); $tn = @(& $tests $New)
  $rb = @(& $sums $Base); $rn = @(& $sums $New)
  $cb = @($rb | ForEach-Object Item); $cn = @($rn | ForEach-Object Item)
  $bad = @(); $parts = @()
  if (($tb -join "`n") -ceq ($tn -join "`n")) { $parts += "$($tn.Count) TEST line(s), name and status identical" }
  else {
    $d = @()
    for ($i = 0; $i -lt [math]::Max($tb.Count, $tn.Count) -and $d.Count -lt 3; $i++) {
      $b = if ($i -lt $tb.Count) { $tb[$i] } else { '-' }
      $n = if ($i -lt $tn.Count) { $tn[$i] } else { '-' }
      if ($b -ceq $n) { continue }
      $bn = ($b -split ' ')[0]; $nn = ($n -split ' ')[0]
      $d += if ($bn -eq $nn) { "TEST $nn base $(($b -split ' ')[1]), new $(($n -split ' ')[1])" } else { "TEST #$($i + 1) base [$b], new [$n]" }
    }
    $bad += "TEST lines differ (base $($tb.Count), new $($tn.Count)): $($d -join '; ')"
  }
  if (($cb -join "`n") -ceq ($cn -join "`n")) { $parts += "$($cn.Count) CRC/MD5 line(s) identical" }
  else {
    $only = @($rn | Where-Object { $cb -cnotcontains $_.Item } | Select-Object -First 2 | ForEach-Object Line)
    $bad += "CRC/MD5 lines differ (base $($cb.Count), new $($cn.Count)); first new-only: $(if ($only.Count) { $only -join ' | ' } else { '(none: order or count differs)' })"
  }
  if ($bad.Count) { return [pscustomobject]@{ Ok = $false; Note = (($parts + $bad) -join '; ') } }
  [pscustomobject]@{ Ok = $true; Note = ($parts -join '; ') }
}

# 两次回归的计数增量对照（Get-VideoJobsDelta 的结果）：两边都有 done 的段逐段比 done 增量，全部相同为通过；
# 只有一边有的段写进说明。没有两边都有的段时 Ok 为 $null（INFO）。
function Compare-JobsDelta($Base, $New) {
  $common = @($New.Keys | Where-Object { $Base.Contains($_) -and $Base[$_].Contains('done') -and $New[$_].Contains('done') })
  $oneSide = @(@($Base.Keys | Where-Object { -not $New.Contains($_) } | ForEach-Object { "$_ only in the baseline" }) +
               @($New.Keys | Where-Object { -not $Base.Contains($_) } | ForEach-Object { "$_ only in this run" }))
  $tail = if ($oneSide.Count) { "; $($oneSide -join ', ')" } else { '' }
  if (-not $common.Count) { return [pscustomobject]@{ Ok = $null; Note = "no counter segment with done on both sides$tail" } }
  $diff = @(); $same = @()
  foreach ($s in $common) {
    if ($Base[$s]['done'] -eq $New[$s]['done']) { $same += "$s done +$($New[$s]['done'])" }
    else { $diff += "$s done base +$($Base[$s]['done']), new +$($New[$s]['done'])" }
  }
  if ($diff.Count) { return [pscustomobject]@{ Ok = $false; Note = "done deltas differ: $($diff -join ', ')$(if ($same.Count) { "; same: $($same -join ', ')" })$tail" } }
  [pscustomobject]@{ Ok = $true; Note = "done deltas identical: $($same -join ', ')$tail" }
}

# 运行状态：video_jobs 行的 nodes 与 video_jobs_inflight 行的各引擎节点序（0 表示没有节点）。
# Ok 为假时 Reason 写停止的原因。inflight 行没有或 not reported（旧驱动）时 AV1、编码、IEP2、VEPU121 按没有节点处理。
# gpudiag 只在 IEP2、VEPU121 某核有节点时才在 inflight 行写 iep2、vepu121-<n> 一项（没有节点时整项不写，不写 no node），
# 所以行里没有这一项就是没有节点。vepu121 记有节点的核数（0～4），四核各有自己的节点序。
function Get-VidRunState([string[]]$Lines) {
  $st = [pscustomobject]@{ Ok = $false; Reason = ''; Nodes = 0; vdec0 = 0; av1 = 0; enc = 0; iep2 = 0; vepu121 = 0; Note = '' }
  $jl = @($Lines | Where-Object { $_ -match '^\s*video_jobs\s' })
  if (-not $jl.Count) { $st.Reason = 'no video_jobs line in gpudiag state'; return $st }
  if ($jl[0] -match 'not reported') { $st.Reason = "video_jobs $(($jl[0] -replace '^\s*video_jobs\s+', ''))"; return $st }
  if ($jl[0] -notmatch '\bnodes (\d+)') { $st.Reason = "video_jobs line has no nodes field: $($jl[0].Trim())"; return $st }
  $st.Nodes = [int]$Matches[1]
  $il = @($Lines | Where-Object { $_ -match '^\s*video_jobs_inflight\s' })
  if (-not $il.Count -or $il[0] -match 'not reported') {
    $st.Note = 'video_jobs_inflight not reported: AV1, encoding, IEP2 and VEPU121 treated as having no node'
  } else {
    foreach ($m in [regex]::Matches($il[0], '([\w-]+) (?:node (\d+) max \d+|no node)')) {
      $n = if ($m.Groups[2].Success) { [int]$m.Groups[2].Value } else { 0 }
      switch -Regex ($m.Groups[1].Value) {
        '^vdec0$' { $st.vdec0 = $n }
        '^av1$' { $st.av1 = $n }
        '^enc$' { $st.enc = $n }
        '^iep2$' { $st.iep2 = $n }
        '^vepu121-[0-3]$' { if ($n -gt 0) { $st.vepu121++ } }
      }
    }
  }
  if ($st.Nodes -lt 2) { $st.Reason = "video_jobs nodes $($st.Nodes) (want >= 2: is VideoEnable 1 and the video power chain up?)"; return $st }
  $st.Ok = $true
  return $st
}

# 专利开关的读数：值不存在为关；REG_DWORD 的 1 为开；其它值与其它类型都按关（与驱动的读法相同）。
# Kind 是 RegistryValueKind 的名字（'DWord'、'String' 等）；Value 为 $null 表示值不存在。
function Get-SwitchState($Value, [string]$Kind) {
  if ($null -eq $Value) { return 'off' }
  if ($Kind -ne 'DWord') { return 'off' }
  if ([int64]$Value -eq 1) { return 'on' }
  return 'off'
}

# 回归的计划：有序的调用项，-DryRun 与运行用同一份。State 带 av1、enc、iep2 三个节点序与 vepu121 的核数（字段
# 都要有，取自 Get-VidRunState）；Tools 是工具名 → 路径
# （找不到时为空串）。不满足条件的项也在计划里，Skip 写原因，运行时记 INFO。
# Opt 是三个可选步的请求（D3d12Video、Hmft 两个布尔值与 Baseline 目录）；为 $null 时计划里没有这三步，
# 不为 $null 而某步没有请求时这一步占一项、Skip 为 not requested。可选步请求了而程序找不到时也是跳过：
# 这两步的程序随别的工作进包，包里没有不算回归失败。
function Get-VidRegressPlan($State, [string]$H264, [string]$Hevc, [bool]$HasConsoleUser, [bool]$NoFault,
                            [bool]$NoMultiArch, [hashtable]$Tools, [int]$TimeoutSec, $Opt = $null, $Sw = $null) {
  $allOn = ($H264 -eq 'on') -and ($Hevc -eq 'on') -and ($State.av1 -gt 0) -and ($State.enc -gt 0)
  $exp = @('-expect-h264', $H264, '-expect-hevc', $Hevc)
  $noUser = 'no console user (Win32_ComputerSystem.UserName is empty): session 1 cannot be used'
  $noEnc = 'no encoding node (video_jobs_inflight: enc no node)'
  $noAv1 = 'no AV1 node (video_jobs_inflight: av1 no node)'
  # Media Foundation 的 H.264 解码器（CLSID_CMSH264DecoderMFT）在会话 0 无法创建、在会话 1 可以创建（开发板实测：
  # 会话 0 的 vencprobe 写 CoCreateInstance failed，会话 1 的 vdecprobe -d3d11mf 四项 PASS）。-d3d11mf 因此放在会话 1
  # 的 dec-d3d9 一次调用里。vencprobe 在会话 0 运行（它的 0x801、0xE02 是管理级 Escape，要管理员令牌），
  # -decode 与 -drift 两类项按设计记 SKIP，这里放过。
  $encAllow = '^h264e-.+-(decode|drift)$'
  # 自适应去隔行只由 IEP2 做：用户态驱动在 IEP2 没有节点时只报 bob（docs/video/d3d11-video/video-processor/design.md），
  # vdecprobe 的这四项按设计记 SKIP（开发板实测：VideoIep 没有打开时 ProcessorCaps=0x2 PastFrames=0 FutureFrames=0）。
  # IEP2 有节点时它们照旧不许 SKIP。
  $deintAllow = if ($State.iep2 -gt 0) { '' } else { '^(vp_deint_adaptive|vp_deint_adaptive_order|d9vp_deint_adaptive|hd_deint_adaptive)$' }
  # vencprobe -reject 的 reject-u6- 各项要名为 VEPU121-0～VEPU121-3 的节点；四核都没有节点（VideoJpege 没有打开）时
  # 按设计记 SKIP。有任一核的节点时照旧不许 SKIP。
  $rejAllow = (@($encAllow, $(if ($State.vepu121 -gt 0) { '' } else { '^reject-u6-' })) | Where-Object { $_ }) -join '|'
  # 系统的 MPEG-2 解码器要这台机器有 MPEG-2 解码许可：没有时 vdecprobe 的 mf_mpeg2（-d3d11mf）与 d9_mf_mpeg2
  # （-d3d9mf）激活解码器失败、记 SKIP，原因末尾是 (hr=0xc004f011)，即 SL_E_LICENSE_FILE_NOT_INSTALLED
  # （SDK 的 um\slerror.h，说明文字是 the license file is not installed）。开发板实测两项都是
  # ActivateObject of the MPEG-2 decoder MFT failed (…) (hr=0xc004f011)。这是开发板缺前提，不是驱动的错：只按这个返回值
  # 放过这两项并写读数；它们的其它 SKIP（枚举不到解码器等）照旧判失败。两项只在 dec-d3d9 一次调用里。
  # 另一类（SD 卡系统实测）：系统先枚举到的是商店的 MPEG-2 扩展（msmpeg2vdec_store.dll），它不接
  # Direct3D 9 设备管理器，d9_mf_mpeg2 记 SKIP，原因是 MFT_MESSAGE_SET_D3D_MANAGER 被拒、(hr=0x80004002) 即 E_NOINTERFACE；
  # 同一次的 X-T523 读数里本驱动的 DXVA2 一侧（MPEG2_VLD 解码器 712x232 与 1920x1088）都建成。只放过 d9_mf_mpeg2、只认这个
  # 返回值且原因点名 SET_D3D_MANAGER；mf_mpeg2（D3D11 设备管理器）带同样的行照旧判失败。
  $mpeg2Missing = @([pscustomobject]@{ Name = '^(mf_mpeg2|d9_mf_mpeg2)$'; Hr = '0xc004f011'
    Means = 'SL_E_LICENSE_FILE_NOT_INSTALLED (the license file is not installed: the system has no MPEG-2 decode license)' }
    [pscustomobject]@{ Name = '^d9_mf_mpeg2$'; Hr = '0x80004002'; Why = 'MFT_MESSAGE_SET_D3D_MANAGER'
      Means = 'E_NOINTERFACE (the system MPEG-2 decoder MFT does not take a Direct3D 9 device manager: the Store MPEG-2 Video Extension it found first decodes with D3D11 only)' })
  $items = [Collections.Generic.List[object]]::new()
  $add = {
    param($Step, $Kind, $Session, $Arch, $Tool, [string[]]$ArgList, $Save, $Strict, $Allow, $Skip, $EnvVars, $Missing)
    $items.Add([pscustomobject]@{
      Step = $Step; Kind = $Kind; Session = $Session; Arch = $Arch; Tool = $Tool
      Exe = $(if ($Tool) { [string]$Tools[$Tool] } else { '' }); Args = $ArgList; TimeoutSec = $TimeoutSec
      Strict = [bool]$Strict; AllowSkip = $Allow; AllowMissing = @(if ($Missing) { $Missing }); Skip = $Skip; Save = $Save; EnvVars = $EnvVars
    })
  }
  # 可选步的跳过原因：没有请求、程序找不到（Tool 为空表示不需要程序）。
  $optWhy = { param($Asked, $Tool) if (-not $Asked) { 'not requested' } elseif ($Tool -and -not $Tools[$Tool]) { "program not found: $Tool (package root, <GpuRoot>\tools)" } else { '' } }
  # 编码开关：VideoEnc（Parameters）与对应编码的专利开关。$Sw 为 $null 时（单测与 -DryRun）按都开；实际的读数只有 on
  # 才放行，关时 hmftenc 这一项记 SKIP 并写是哪个开关（编码能力回退不再按 INFO 放过）。
  $encPower = if ($Sw) { [string]$Sw.EncPower } else { 'on' }
  $encH264 = if ($Sw) { [string]$Sw.EncH264 } else { 'on' }
  $encHevc = if ($Sw) { [string]$Sw.EncHevc } else { 'on' }
  & $add 'state' 'state' 0 'arm64' 'gpudiag' @('state') 'state-0.txt' $false '' ''
  $kmt = @('-reject', '-empty', '-pcm', '-h264', '-vp9', '-hevc')
  if ($State.av1 -gt 0) { $kmt += '-av1' }
  & $add 'dec-kmt' 'probe' 0 'arm64' 'vdecprobe' $kmt 'dec-kmt-arm64.txt' $allOn '' ''
  & $add 'dec-d3d11' 'probe' 0 'arm64' 'vdecprobe' (@('-d3d11caps', '-d3d11dec', '-d3d11vp', '-d3d11e2e') + $exp) 'dec-d3d11-arm64.txt' $allOn $deintAllow ''
  & $add 'dec-d3d9' 'probe' 1 'arm64' 'vdecprobe' (@('-d3d11mf', '-d3d9caps', '-d3d9dec', '-d3d9mf', '-d3d9vp', '-dxvahd') + $exp) 'dec-d3d9-arm64.txt' $allOn $deintAllow $(if (-not $HasConsoleUser) { $noUser } else { '' }) $null $mpeg2Missing
  foreach ($a in @('x64', 'x86')) {
    $why = if ($NoMultiArch) { '-NoMultiArch is given' } else { '' }
    & $add 'dec-arch' 'probe' 0 $a "vdecprobe-$a" (@('-d3d11caps', '-d3d11dec') + $exp) "dec-arch-$a-d3d11.txt" $allOn '' $why
    if (-not $why -and -not $HasConsoleUser) { $why = $noUser }
    & $add 'dec-arch' 'probe' 1 $a "vdecprobe-$a" (@('-d3d9caps', '-d3d9dec') + $exp) "dec-arch-$a-d3d9.txt" $allOn '' $why
  }
  $encWhy = if ($State.enc -gt 0) { '' } else { $noEnc }
  & $add 'enc-kmt' 'probe' 0 'arm64' 'vencprobe' @('-reject', '-h264e', '-h265e') 'enc-kmt-arm64-reject.txt' $allOn $rejAllow $encWhy
  & $add 'enc-kmt' 'probe' 0 'arm64' 'vencprobe' @('-h264e', '-rc', 'all') 'enc-kmt-arm64-rc-h264.txt' $allOn $encAllow $encWhy
  & $add 'enc-kmt' 'probe' 0 'arm64' 'vencprobe' @('-h265e', '-rc', 'all') 'enc-kmt-arm64-rc-h265.txt' $allOn $encAllow $encWhy
  if ($null -ne $Opt) {
    # d3d12：-expect-h264、-expect-hevc 取专利开关；AV1 没有开关，按有没有 AV1 节点；两个编码开关按有没有编码节点。
    $oo = { param($b) if ($b) { 'on' } else { 'off' } }
    $d12Args = @('-expect-h264', $H264, '-expect-hevc', $Hevc, '-expect-av1', (& $oo ($State.av1 -gt 0)),
                 '-expect-h264e', (& $oo ($State.enc -gt 0)), '-expect-hevce', (& $oo ($State.enc -gt 0)))
    # D3D12 的用户态驱动缺省不放行进程：子进程环境 RK_D3D12=1 才认（docs/d3d12/loading/policy/reference.md）。
    # d3d12probe 另要 RK_D3D12_LEVEL=11_0。
    $d12Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }
    $why = & $optWhy ([bool]$Opt.D3d12Video) 'd3d12probe'
    & $add 'd3d12' 'probe' 0 'arm64' 'd3d12probe' (@('-vcaps', '-vdec', '-venc', '-vproc', '-vaux') + $d12Args) 'd3d12-arm64.txt' $false '' $why $d12Env
    if ($Opt.D3d12Video) {
      if (-not $why) { $why = & $optWhy $true 'd3d12probe-x64' }
      & $add 'd3d12' 'probe' 0 'x64' 'd3d12probe-x64' (@('-vcaps', '-vdec') + $d12Args) 'd3d12-x64.txt' $false '' $why $d12Env
    }
    # mft：hmftprobe 是这一步的前提；hmftenc 各项另要自己的程序与编码节点。
    $why = & $optWhy ([bool]$Opt.Hmft) 'hmftprobe'
    & $add 'mft' 'hmftlist' 0 'arm64' 'hmftprobe' @('list', '-activate') 'mft-arm64-list.txt' $false '' $why
    if ($Opt.Hmft) {
      # hmftenc 是 D3D12 进程，同样要 RK_D3D12=1 才被用户态驱动放行；hmftprobe list 不用 D3D12 设备，不设。
      $mftEnv = @{ RK_D3D12 = '1' }
      # Sink Writer 两组：d3d11 带 -expect-ours 照常判；d3d12 不带 -expect-ours，第五栏是只记 INFO 的原因（文件头
      # mft 一步的说明）。日志名第三栏写 sinkwriter-<manager>，两组的日志名与登记名（Get-PlanItemName）各不相同。
      $sw12Info = 'platform behaviour: the system sink writer gets no IDXGIDevice from a D3D12 device manager (E_NOINTERFACE), skips the per-adapter MFTEnum2 and activates the first MFTEnumEx item, a software encoder (ISS-VID-TEST-APPS-T536, docs/video/encode/hmft/platform.md)'
      $encs = @(
        @('arm64', 'hmftenc', 'enum', @('-enum', '-frames', '60', '-qp', '26'), ''),
        @('x64', 'hmftenc-x64', 'enum', @('-enum', '-frames', '60', '-qp', '26'), ''),
        @('arm64', 'hmftenc', 'sinkwriter-d3d11', @('-sinkwriter', '-manager', 'd3d11', '-expect-ours', '-frames', '60'), ''),
        @('arm64', 'hmftenc', 'sinkwriter-d3d12', @('-sinkwriter', '-manager', 'd3d12', '-frames', '60'), $sw12Info))
      foreach ($e in $encs) {
        foreach ($c in @('h264', 'hevc')) {
          $w = if ($why) { $why } else { & $optWhy $true $e[1] }
          # 开关的前提排在节点之前：VideoEnc 关时编码节点也不会有，先写开关名才是能看出原因的读数。
          if (-not $w -and $encPower -ne 'on') { $w = 'VideoEnc off' }
          if (-not $w -and $c -eq 'h264' -and $encH264 -ne 'on') { $w = 'VideoEncodeH264 off' }
          if (-not $w -and $c -eq 'hevc' -and $encHevc -ne 'on') { $w = 'VideoEncodeHevc off' }
          if (-not $w -and $State.enc -le 0) { $w = $noEnc }
          & $add 'mft' 'hmftenc' 0 $e[0] $e[1] (@('-codec', $c) + $e[3]) "mft-$($e[0])-$($e[2])-$c.txt" $false '' $w $mftEnv
          # 这一项的开关前提写进计划项：调用处把 supported=0 / 0xC00D6D76 记 FAIL 时说明里写是哪些开关读作开。
          $items[$items.Count - 1] | Add-Member -NotePropertyName EncodeSwitches -NotePropertyValue "VideoEnc and $(if ($c -eq 'h264') { 'VideoEncodeH264' } else { 'VideoEncodeHevc' })"
          # 只记 INFO 的原因（空串照常判）：调用处交给 Get-HmftencVerdict，超时也按它记 INFO。
          $items[$items.Count - 1] | Add-Member -NotePropertyName InfoOnly -NotePropertyValue ([string]$e[4])
        }
      }
    }
  }
  & $add 'jobs' 'jobs' 0 'arm64' 'gpudiag' @('state') 'state-1.txt' $false '' ''
  & $add 'klog' 'klog' 0 'arm64' '' @() 'e-kinds-after.txt' $false '' ''
  $fw = if ($NoFault) { '-NoFault is given' } else { '' }
  & $add 'fault' 'probe' 0 'arm64' 'vdecprobe' @('-fault') 'fault-arm64-vdec.txt' $false '' $fw
  & $add 'fault' 'probe' 0 'arm64' 'vdecprobe' @('-av1fault') 'fault-arm64-av1.txt' $false '' $(if ($fw) { $fw } elseif ($State.av1 -le 0) { $noAv1 } else { '' })
  & $add 'fault' 'probe' 0 'arm64' 'vencprobe' @('-fault') 'fault-arm64-venc.txt' $false '' $(if ($fw) { $fw } elseif ($State.enc -le 0) { $noEnc } else { '' })
  & $add 'after' 'probe' 0 'arm64' 'vdecprobe' @('-pcm') 'after-arm64-vdec.txt' $false '' ''
  & $add 'after' 'kmtsmoke' 0 'arm64' 'kmtsmoke' @('-Timeout', '5000') 'after-arm64-kmtsmoke.txt' $false '' ''
  if ($null -ne $Opt) {
    $b = [string]$Opt.Baseline
    & $add 'baseline' 'baseline' '-' '-' '' $(if ($b) { @($b) } else { @() }) '' $false '' (& $optWhy ([bool]$b) '')
  }
  return $items.ToArray()
}

# 计划项的一行说明：步名、会话、架构、程序与参数、判据档或跳过原因。严格档的例外依次写名字的正则与按缺前提
# 放过的"名字正则 with hr=<返回值>"。只记 INFO 的项（InfoOnly 不为空）写 INFO only。
function Format-PlanItem($Item) {
  $prog = switch ($Item.Kind) {
    'klog' { 'kernel log: wait 3 s for the flush, then E line kinds' }
    'jobs' { "gpudiag state -> counter deltas since 'state'" }
    'baseline' { "compare outputs and counter deltas with $(if ($Item.Args) { $Item.Args[0] } else { 'the -Baseline directory' })" }
    default { "$(if ($Item.EnvVars) { (@($Item.EnvVars.Keys | Sort-Object | ForEach-Object { "$_=$($Item.EnvVars[$_])" }) -join ' ') + ' ' })$(if ($Item.Exe) { Split-Path -Leaf $Item.Exe } else { "<$($Item.Tool) not found>" }) $($Item.Args -join ' ')".TrimEnd() }
  }
  $exc = @()
  if ($Item.AllowSkip) { $exc += "/$($Item.AllowSkip)/" }
  foreach ($m in @($Item.AllowMissing)) { if ($m) { $exc += "/$($m.Name)/ with hr=$($m.Hr)$(if ($m.PSObject.Properties['Why']) { " and /$($m.Why)/" })" } }
  $tail = if ($Item.Skip) { "skipped: $($Item.Skip)" } elseif ($Item.PSObject.Properties['InfoOnly'] -and $Item.InfoOnly) { 'INFO only' } elseif ($Item.Kind -eq 'probe') { $(if (-not $Item.Strict) { 'SKIP listed only' } elseif ($exc.Count) { "SKIP not allowed except $($exc -join ' and ')" } else { 'SKIP not allowed' }) } else { '' }
  ('  {0,-9} s{1} {2,-5} {3}{4}' -f $Item.Step, $Item.Session, $Item.Arch, $prog, $(if ($tail) { "  [$tail]" } else { '' }))
}

# 计划项的登记名（结果行里 [PASS] 之后、" - " 之前的一段，判据按它匹配）：<步名> <架构> s<会话> <程序> 与参数的头几个。
# 一般取头 2 个参数；hmftenc 的前两个参数是 -codec <codec>，-enum 一项取 3 个，-sinkwriter 一项取 5 个（带上
# -manager <m>，d3d11 与 d3d12 两组才不同名）。名字带程序名：fault 一步里 vdecprobe 与 vencprobe 的参数相同，
# 只靠程序名区分。baseline 一步就叫 baseline。
function Get-PlanItemName($Item) {
  if ($Item.Kind -eq 'baseline') { return 'baseline' }
  $nArgs = if ($Item.Kind -ne 'hmftenc') { 2 } elseif (@($Item.Args) -contains '-sinkwriter') { 5 } else { 3 }
  "$($Item.Step) $($Item.Arch) s$($Item.Session) $(if ($Item.Tool) { "$($Item.Tool) $((@($Item.Args) | Select-Object -First $nArgs) -join ' ')" })".TrimEnd()
}

# 计划里有没有要跑的带 -vaux 的 d3d12 一步：-D3d12Video、包里有 d3d12probe，且这一项没有被跳过（Skip 为空）。
# jobs 与 klog 两步按它放宽（见两个判定函数的说明）。按整份计划预判，不靠 d3d12 排在 jobs、klog 之前：计划次序
# 变了也成立；被跳过的那一项不算，那时 -vaux 没有跑，两步照严格判（结果行里看得出是哪一种）。
function Get-VauxPlanned($Plan) {
  return [bool](@($Plan | Where-Object { $null -ne $_ -and $_.Step -ceq 'd3d12' -and -not $_.Skip -and (@($_.Args) -contains '-vaux') }))
}

# 会话 1 计划任务动作 cmd.exe 的参数。退出码用 /v:on 与 !ERRORLEVEL! 延迟展开（%ERRORLEVEL% 在一行里解析时
# 就展开，恒为 0），/d 不运行用户的 AutoRun；整串只包一层外层引号，cmd /c 去掉这一对后原样执行。
function Get-Session1CmdArgs([string]$Exe, [string]$ExeArgs, [string]$Out) {
  $inner = "`"$Exe`" $ExeArgs > `"$Out`" 2>&1 & echo VIDREG_EXIT_!ERRORLEVEL! >> `"$Out`""
  return "/d /v:on /c `"$inner`""
}

# 会话 1 计划任务的启动方式：动作（cmd.exe 与它的参数、工作目录）与 principal 的 LogonType、RunLevel。
# RunLevel 取 Highest（以最高权限运行，控制台用户是管理员时即管理员令牌）：输出文件在日志目录 <GpuRoot>\logs 下，
# 这个目录只给 SYSTEM 与 Administrators；不给时任务以最低权限的用户账户（LUA）运行
# [参考: ext-src\ms-docs-taskschd-session\New-ScheduledTaskPrincipal.md:203-206]，cmd 的重定向
# 被拒绝访问，不写出输出文件、以 1 退出（开发板实测：task last result 0x00000001，没有输出文件）。
# 写法与 capture-check.ps1 的 Get-Session1Launch 相同。
function Get-Session1Launch([string]$Exe, [string]$ExeArgs, [string]$Out) {
  return [pscustomobject]@{
    Execute = 'cmd.exe'; Arguments = (Get-Session1CmdArgs $Exe $ExeArgs $Out); WorkingDirectory = [IO.Path]::GetDirectoryName($Exe)
    LogonType = 'Interactive'; RunLevel = 'Highest'
  }
}

# 内核日志的 E 行种类：去掉十六进制与十进制数字，同一类错误不因地址或计数不同算成新种类。
# 先用数组的 -match 一次筛出含 "] E " 的行（筛法与逐行判同一个前缀，结果相同）：开机以来的整份日志有几十万行，
# 逐行在脚本里判要多花数秒。
function Get-EKinds([string[]]$Lines) {
  $set = [Collections.Generic.HashSet[string]]::new()
  foreach ($l in @($Lines -match '\] E ')) {
    if ($l -match '\] E (.*)$') {
      $m = $Matches[1]
      $m = $m -replace '0x[0-9a-fA-F]+', '0x#'
      $m = $m -replace '\b\d+\b', '#'
      [void]$set.Add($m)
    }
  }
  return @($set | Sort-Object)
}

# 内核日志新写的一段里哪些 E 行种类算"新的"：BeforeKinds 是 state 之前已有的种类，SegKinds 是 new 段的种类。
# VauxRan 为真（本批跑了带 -vaux 的 d3d12 一步）时，"vdec: job … failed (fail|timeout)" 这一种按 -vaux 的理由放过：
# 错误帧一段每帧在解码核上判失败或超时，驱动写一行 E，与 jobs 一步记读数的是同一批作业；其余种类照旧算新的。
# 返回 New（要判的种类）与 Allowed（放过并写进 note 的种类）。
function Get-KlogNewKinds([string[]]$SegKinds, [string[]]$BeforeKinds, [bool]$VauxRan = $false) {
  $new = @(); $allowed = @()
  foreach ($k in @($SegKinds)) {
    if (@($BeforeKinds) -contains $k) { continue }
    if ($VauxRan -and $k -match '^vdec: job # failed \((fail|timeout)\): ') { $allowed += $k; continue }
    $new += $k
  }
  [pscustomobject]@{ New = @($new); Allowed = @($allowed) }
}

# 内核日志新写的一段从哪里读。驱动按大小轮转：当前文件改名为 <日志>.1，再新建一个文件从 0 写起。
# BeforeLen 是 state 之后当前文件的长度；CurLen 是此刻当前文件的长度（-1 表示文件不在）；OldLen 是此刻 .1 的长度
# （-1 表示不在）。不变短：当前文件从 BeforeLen 起。变短而 .1 不短于 BeforeLen：轮转过，先读 .1 从 BeforeLen 起，
# 再读当前文件从 0 起。其它情况（.1 不在或更短，即截断或轮转了两次）读不到这一段，Ok 为假，Reason 写原因。
# Parts 每项是 { Old = 是否 .1; From = 起始字节 }。
function Get-KlogReadPlan([long]$BeforeLen, [long]$CurLen, [long]$OldLen) {
  if ($CurLen -lt 0) { return [pscustomobject]@{ Ok = $false; Parts = @(); Note = ''; Reason = 'kernel log not found' } }
  if ($CurLen -ge $BeforeLen) { return [pscustomobject]@{ Ok = $true; Parts = @([pscustomobject]@{ Old = $false; From = $BeforeLen }); Note = "read from offset $BeforeLen"; Reason = '' } }
  if ($OldLen -ge $BeforeLen) {
    return [pscustomobject]@{ Ok = $true; Parts = @([pscustomobject]@{ Old = $true; From = $BeforeLen }, [pscustomobject]@{ Old = $false; From = 0L })
      Note = "rotated: offset $BeforeLen is beyond length $CurLen; read .1 from $BeforeLen, then the log from 0"; Reason = '' }
  }
  $old = if ($OldLen -lt 0) { '.1 not found' } else { ".1 is $OldLen B" }
  [pscustomobject]@{ Ok = $false; Parts = @(); Note = ''; Reason = "log shorter than the offset $BeforeLen (now $CurLen B) and $old`: truncated or rotated twice, the new lines cannot be read" }
}

# 汇总的 RESULT 行与退出码：有失败步时退出码 = 失败步数；没有失败步但没有运行完时 STOPPED、退出码 1
# （调用方按退出码 0 当作通过）。
function Get-RunVerdict([int]$Fails, [string]$StopReason) {
  if ($Fails -gt 0) {
    $l = @("RESULT: FAIL ($Fails failed step(s))")
    if ($StopReason) { $l += "  stopped: $StopReason" }
    return [pscustomobject]@{ Verdict = 'FAIL'; Lines = $l; Exit = $Fails }
  }
  if ($StopReason) { return [pscustomobject]@{ Verdict = 'STOPPED'; Lines = @("RESULT: STOPPED ($StopReason)"); Exit = 1 } }
  [pscustomobject]@{ Verdict = 'PASS'; Lines = @('RESULT: PASS (0 failed step(s))'); Exit = 0 }
}

# ---------------------------------------------------------------------------------------------
# 运行部分
# ---------------------------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$clock = [Diagnostics.Stopwatch]::StartNew()
if (-not $LogDir) { $LogDir = Join-Path $GpuRoot "logs\vid-regress-$stamp" }
if (-not $KernelLog) { $KernelLog = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log' }
$InstanceId = 'ACPI\RKCP3005\0'
# 内核日志的落盘线程每 1 s 醒一次，把环里没落盘的内容全部写进文件（driver/log.c 的 GPU_LOG_TICK_MS 与
# GpuLogPersistThread）。等 3 s：klog 一步开始之前写进环的行至少经过两次定时落盘。
$KlogWaitSec = 3
$script:Results = [Collections.Generic.List[object]]::new()
$script:Fails = 0
$script:StepNo = 0
$script:SummaryPath = $null

function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  if ($script:SummaryPath) { try { [IO.File]::AppendAllText($script:SummaryPath, $s + "`n", $Utf8) } catch { } }
}
# 一步的登记：$Ok 为 $null → INFO；true/false → PASS/FAIL。Sec 是这一调用的耗时。
# 名字与说明之间的分隔符是 ASCII 的 " - "：运行器的步骤脚本按控制台代码页转写子进程的输出，936 一类双字节代码页上
# 破折号（UTF-8 三字节）往返有损（变成 "??" 并吞掉其后的空格），判据按 "<名字> \S " 就匹配不上。
function Record([string]$Name, $Ok, [string]$Note = '', [double]$Sec = 0) {
  $script:StepNo++
  $v = if ($null -eq $Ok) { 'INFO' } elseif ($Ok) { 'PASS' } else { 'FAIL' }
  if ($Ok -eq $false) { $script:Fails++ }
  $script:Results.Add([pscustomobject]@{ No = $script:StepNo; Name = $Name; Result = $v; Sec = $Sec; Note = $Note })
  Say ("  [{0}] {1} - {2}" -f $v, $Name, $Note)
}
# 工具查找：显式路径 → 包目录 → <GpuRoot>\tools\。显式给出而文件不在时返回空串，由 program not found 一支记录。
function Resolve-Tool([string]$Given, [string]$Relative) {
  if ($Given) { if (Test-Path -LiteralPath $Given -PathType Leaf) { return $Given } else { return '' } }
  foreach ($p in @((Join-Path $Package $Relative), (Join-Path (Join-Path $GpuRoot 'tools') $Relative))) {
    if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
  }
  return ''
}
# 会话 0 起一个外部程序：逐行打屏并存档，有超时；到时结束整个进程树。EnvVars 只加在这个子进程的环境里。
function Invoke-Exe([string]$Exe, [string[]]$ArgList, [string]$SaveTo, [int]$Limit, [hashtable]$EnvVars = $null) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  if ($EnvVars) { foreach ($k in $EnvVars.Keys) { $psi.Environment[$k] = [string]$EnvVars[$k] } }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  $out = [Collections.Generic.List[string]]::new()
  $p = [Diagnostics.Process]::Start($psi)
  $errTask = $p.StandardError.ReadToEndAsync()
  $deadline = [DateTime]::UtcNow.AddSeconds($Limit)
  $timedOut = $false
  $exitedAt = $null
  $pending = $p.StandardOutput.ReadLineAsync()
  while ($true) {
    if ($pending.Wait(500)) {
      $l = $pending.Result
      if ($null -eq $l) { break }
      $out.Add($l); Say "    | $l"
      $pending = $p.StandardOutput.ReadLineAsync()
      continue
    }
    if ($p.HasExited) {
      # 进程退了而管道仍被它的子进程占着：再等 5 s 就不等了。
      if ($null -eq $exitedAt) { $exitedAt = [DateTime]::UtcNow } elseif (([DateTime]::UtcNow - $exitedAt).TotalSeconds -ge 5) { break }
    }
    if ([DateTime]::UtcNow -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut) {
    Say "    ! $(Split-Path -Leaf $Exe) $($ArgList -join ' ') still running after $Limit s: terminating it"
    try { $p.Kill($true) } catch { Say "    ! kill failed: $($_.Exception.Message)" }
  }
  [void]$p.WaitForExit(10000)
  $code = if ($p.HasExited) { $p.ExitCode } else { -1 }
  if ($errTask.Wait(1000) -and $errTask.Result) {
    foreach ($l in ($errTask.Result -split "`r?`n")) { if ($l) { $out.Add($l); Say "    ! $l" } }
  }
  if ($SaveTo) { Write-LineFile $SaveTo $out }
  return [pscustomobject]@{ Code = $code; Lines = $out.ToArray(); TimedOut = $timedOut; Err = '' }
}
# 会话 1 运行一次：一次性交互计划任务（控制台用户、RunLevel Highest、不存密码），输出与 VIDREG_EXIT_<n> 写进 SaveTo。
# 输出目录在 C:\rock5t\ 下：运行本脚本的账号的 %TEMP% 控制台用户读不进（cmd 只写一行 Access is denied）。
function Invoke-Session1([string]$Exe, [string[]]$ArgList, [string]$SaveTo, [int]$Limit, [string]$User) {
  $task = "rock5t-vid-regress-$stamp-$script:StepNo"
  $registered = $false; $err = ''; $timedOut = $false; $lines = @(); $code = -1
  try {
    $launch = Get-Session1Launch $Exe ($ArgList -join ' ') $SaveTo
    $action = New-ScheduledTaskAction -Execute $launch.Execute -Argument $launch.Arguments -WorkingDirectory $launch.WorkingDirectory
    $principal = New-ScheduledTaskPrincipal -UserId $User -LogonType $launch.LogonType -RunLevel $launch.RunLevel
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds $Limit)
    Register-ScheduledTask -TaskName $task -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    $registered = $true
    Start-ScheduledTask -TaskName $task
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $st = (Get-ScheduledTask -TaskName $task).State
    while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) { Start-Sleep -Milliseconds 200; $st = (Get-ScheduledTask -TaskName $task).State }
    while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt $Limit) { Start-Sleep -Milliseconds 500; $st = (Get-ScheduledTask -TaskName $task).State }
    if ($st -eq 'Running') {
      $timedOut = $true
      # 结束计划任务只结束 cmd：同一路径的探针进程另外结束。
      Get-Process -ErrorAction SilentlyContinue | Where-Object { try { $_.Path -eq $Exe } catch { $false } } | ForEach-Object { try { $_.Kill($true) } catch { } }
    }
    for ($i = 0; $i -lt 6 -and -not (Test-Path -LiteralPath $SaveTo); $i++) { Start-Sleep -Milliseconds 500 }
    if (Test-Path -LiteralPath $SaveTo) { $lines = @(Get-Content -LiteralPath $SaveTo) }
    foreach ($l in $lines) { Say "    | $l"; if ($l -match '^VIDREG_EXIT_(-?\d+)') { $code = [int]$Matches[1] } }
    if (-not $lines.Count) {
      $last = try { '0x{0:X8}' -f [uint32](Get-ScheduledTaskInfo -TaskName $task).LastTaskResult } catch { 'unknown' }
      $err = "no output file $SaveTo (task last result $last, run level $($launch.RunLevel); can the console user $User write there?)"
    }
  } catch {
    $err = "scheduled task for $User failed: $($_.Exception.Message)"
  } finally {
    if ($registered) {
      try { Stop-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue } catch { }
      try { Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction Stop } catch { $err += "; unregister failed: $($_.Exception.Message)" }
    }
  }
  return [pscustomobject]@{ Code = $code; Lines = $lines; TimedOut = $timedOut; Err = $err }
}
# 视频开关的读数（只读）：适配器类键的四个专利开关（解码 H.264、HEVC 与编码 H.264、HEVC）与 Parameters 的
# VideoEnc。专利开关：值不存在为关，REG_DWORD 的 1 为开，其它值与其它类型都按关，与驱动的读法相同；类键读不到时
# 四个都按关，并写原因。VideoEnc：没写或 REG_DWORD 的 1 按编码核按需上电（切片的 Preflight 用同一条读法），其它值按关；
# Parameters 键读不到时按开并写原因（这一项只决定 mft 一步要不要跑 hmftenc，板上实装的开关值由切片的 Preflight 另核）。
function Read-PatentSwitches {
  $r = [pscustomobject]@{ H264 = 'off'; Hevc = 'off'; EncH264 = 'off'; EncHevc = 'off'; EncPower = 'on'; Note = '' }
  $cls = @(); $par = @(); $drv = ''
  try {
    $drv = (Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName DEVPKEY_Device_Driver -ErrorAction Stop).Data
    $key = if ($drv) { [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey("SYSTEM\CurrentControlSet\Control\Class\$drv") } else { $null }
    if (-not $key) {
      $cls += "key HKLM\SYSTEM\CurrentControlSet\Control\Class\$drv not readable: the four patent switches taken as off"
    } else {
      foreach ($n in @('VideoDecodeH264', 'VideoDecodeHevc', 'VideoEncodeH264', 'VideoEncodeHevc')) {
        $v = $key.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        $k = if ($null -ne $v) { [string]$key.GetValueKind($n) } else { '' }
        $s = Get-SwitchState $v $k
        switch ($n) {
          'VideoDecodeH264' { $r.H264 = $s }
          'VideoDecodeHevc' { $r.Hevc = $s }
          'VideoEncodeH264' { $r.EncH264 = $s }
          'VideoEncodeHevc' { $r.EncHevc = $s }
        }
        $cls += "$n=$(if ($null -eq $v) { 'absent' } else { "$k $v" }) -> $s"
      }
      $key.Dispose()
    }
  } catch {
    $r.H264 = 'off'; $r.Hevc = 'off'; $r.EncH264 = 'off'; $r.EncHevc = 'off'
    $cls += "patent switches not readable ($($_.Exception.Message)): the four taken as off"
  }
  try {
    $pk = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters')
    if (-not $pk) {
      $par += 'key HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters not readable: VideoEnc taken as on'
    } else {
      $v = $pk.GetValue('VideoEnc', $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
      $k = if ($null -ne $v) { [string]$pk.GetValueKind('VideoEnc') } else { '' }
      $r.EncPower = if (($null -eq $v) -or ($k -eq 'DWord' -and [int64]$v -eq 1)) { 'on' } else { 'off' }
      $par += "VideoEnc=$(if ($null -eq $v) { 'absent' } else { "$k $v" }) -> $($r.EncPower)"
      $pk.Dispose()
    }
  } catch {
    $r.EncPower = 'on'
    $par += "VideoEnc not readable ($($_.Exception.Message)): taken as on"
  }
  $r.Note = "class key ...\Class\${drv}: $($cls -join ', '); Parameters\VideoEnc: $($par -join ', ')"
  return $r
}
# 按行写一个无 BOM 的 UTF-8 文件。$Lines 可以是 $null、空数组、单个字符串或字符串列表：@( … ) 把这几种都变成数组，
# $null 与空列表写出 0 字节的文件。$null 先判掉：@($null) 是含一个空元素的数组，会写出一个空行。
# 不用 $( … )：它把空数组展开成 $null，WriteAllLines 拒绝空值。
function Write-LineFile([string]$Path, $Lines) {
  [IO.File]::WriteAllLines($Path, [string[]]@(if ($null -ne $Lines) { $Lines }), $Utf8)
}
# 文件长度（字节），不在为 -1。驱动正在写的文件按共享读写打开。
function Get-FileLength([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return -1L }
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try { return [long]$fs.Length } finally { $fs.Dispose() }
}
# 从 From 字节读到文件末尾，只取整行（驱动按块落盘，末尾可能有半行）。End 是最后一个整行之后的字节偏移
# （日志是 ASCII，字符数即字节数），下一次从这里接着读不会切开一行。行按 CRLF 或 LF 分开、去掉空行；
# 用 String.Split 而不经管道逐行筛：整份日志有几十万行，管道逐行要多花数秒。
function Read-LogFrom([string]$Path, [long]$From) {
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try { [void]$fs.Seek($From, 'Begin'); $txt = [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII).ReadToEnd() } finally { $fs.Dispose() }
  if ($txt.Length -and -not $txt.EndsWith("`n")) { $txt = $txt.Substring(0, $txt.LastIndexOf("`n") + 1) }
  [pscustomobject]@{ Lines = $txt.Split([string[]]@("`r`n", "`n"), [StringSplitOptions]::RemoveEmptyEntries); End = $From + $txt.Length }
}
# 运行前的快照：整行结束处的长度与整份文件里的 E 行种类（整份只在这里读一次）。
function Get-KernelSnapshot {
  if ((Get-FileLength $KernelLog) -lt 0) { return $null }
  $r = Read-LogFrom $KernelLog 0
  [pscustomobject]@{ Length = $r.End; Kinds = @(Get-EKinds $r.Lines) }
}
function Show-Summary([string]$StopReason, [double]$Total) {
  Say ''
  Say ('  {0,3}  {1,-40} {2,-5} {3,7}  {4}' -f '#', 'step', 'res', 'sec', 'notes')
  foreach ($x in $script:Results) { Say ('  {0,3}  {1,-40} {2,-5} {3,7:N1}  {4}' -f $x.No, $x.Name, $x.Result, $x.Sec, $x.Note) }
  Say ('  total {0:N1} s' -f $Total)
  $v = Get-RunVerdict $script:Fails $StopReason
  foreach ($l in $v.Lines) { Say $l }
  exit $v.Exit
}

$tools = @{
  'gpudiag' = Resolve-Tool $Gpudiag 'gpudiag.ps1'
  'vdecprobe' = Resolve-Tool $Vdecprobe 'vdecprobe.exe'
  'vdecprobe-x64' = Resolve-Tool $VdecprobeX64 'probe-x64\vdecprobe.exe'
  'vdecprobe-x86' = Resolve-Tool $VdecprobeX86 'probe-x86\vdecprobe.exe'
  'vencprobe' = Resolve-Tool $Vencprobe 'vencprobe.exe'
  'kmtsmoke' = Resolve-Tool $Kmtsmoke 'kmtsmoke-arm64.exe'
  'd3d12probe' = Resolve-Tool $D3d12probe 'd3d12probe.exe'
  'd3d12probe-x64' = Resolve-Tool $D3d12probeX64 'probe-x64\d3d12probe.exe'
  'hmftprobe' = Resolve-Tool $Hmftprobe 'hmftprobe.exe'
  'hmftenc' = Resolve-Tool $Hmftenc 'hmftenc.exe'
  'hmftenc-x64' = Resolve-Tool $HmftencX64 'probe-x64\hmftenc.exe'
}
$opt = [pscustomobject]@{ D3d12Video = $D3d12Video.IsPresent; Hmft = $Hmft.IsPresent; Baseline = $Baseline }
# 驱动包里两个硬件编码 MFT 的友好名（上游 Media Foundation 编码前端的名字）。
$HmftNames = @('Microsoft AVC DX12 Encoder HMFT', 'Microsoft HEVC DX12 Encoder HMFT')

if ($DryRun) {
  Say 'Video regression (dry run)'
  Say "  package: $Package"
  Say "  gpu root: $GpuRoot"
  Say "  log dir: $LogDir"
  # 假定的状态取开发板的缺省：VideoIep、VideoJpege 没有打开时 IEP2 与 VEPU121 都没有节点。
  Say '  assumed run state (a dry run reads nothing): VideoDecodeH264 on, VideoDecodeHevc on, VideoEncodeH264 on, VideoEncodeHevc on, VideoEnc on, AV1 node 2, encoding node 3, no IEP2 node, no VEPU121 node, console user present'
  $assumed = [pscustomobject]@{ av1 = 2; enc = 3; iep2 = 0; vepu121 = 0 }
  $assumedSw = [pscustomobject]@{ H264 = 'on'; Hevc = 'on'; EncH264 = 'on'; EncHevc = 'on'; EncPower = 'on' }
  foreach ($it in (Get-VidRegressPlan $assumed 'on' 'on' $true $NoFault.IsPresent $NoMultiArch.IsPresent $tools $TimeoutSec $opt $assumedSw)) { Say (Format-PlanItem $it) }
  Say 'RESULT: DRYRUN (nothing was run, nothing was written)'
  exit 0
}

# 意外的异常（程序起不来、日志读写出错）也要有汇总与末行 RESULT：记一步 FAIL 并写异常与位置，再汇总退出。
trap {
  Record 'aborted' $false "$($_.Exception.Message) at $($_.InvocationInfo.PositionMessage -replace '\s*\r?\n\s*', ' ')"
  Show-Summary 'aborted by an unexpected error' $clock.Elapsed.TotalSeconds
}
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$script:SummaryPath = Join-Path $LogDir 'vid-regress.txt'
Say 'Video regression'
Say "  package: $Package"
Say "  gpu root: $GpuRoot"
Say "  log dir: $LogDir"
Say "  kernel log: $KernelLog"

# 前置：管理员（vdecprobe 与 vencprobe 用管理级 Escape）、GPU 设备正常、vdecprobe 与 gpudiag 在。
$pre = @()
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { $pre += 'not running as administrator (the probes use management escapes)' }
$dev = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
if (-not $dev) { $pre += "device $InstanceId not present" } elseif ($dev.Status -ne 'OK') { $pre += "device $InstanceId status $($dev.Status) (want OK)" }
if (-not $tools['vdecprobe']) { $pre += "vdecprobe.exe not found in $Package or $GpuRoot\tools" }
if (-not $tools['gpudiag']) { $pre += "gpudiag.ps1 not found in $Package or $GpuRoot\tools" }
if ($pre.Count) { Record 'precheck' $null ($pre -join '; '); Show-Summary ($pre -join '; ') $clock.Elapsed.TotalSeconds }
Record 'precheck' $true "administrator, $InstanceId OK, tools: $(@($tools.Keys | Sort-Object | ForEach-Object { "$_=$(if ($tools[$_]) { $tools[$_] } else { 'missing' })" }) -join ', ')"

$pwshExe = [Environment]::ProcessPath
Say ''
Say '=== state'
$t0 = $clock.Elapsed.TotalSeconds
$r = Invoke-Exe $pwshExe @('-NoProfile', '-File', $tools['gpudiag'], 'state') (Join-Path $LogDir 'state-0.txt') $TimeoutSec
$state = Get-VidRunState $r.Lines
$sw = Read-PatentSwitches
$consoleUser = $null
try { $consoleUser = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { }
$stateNote = "nodes $($state.Nodes), vdec0 node $($state.vdec0), av1 node $($state.av1), enc node $($state.enc), iep2 node $($state.iep2), vepu121 core(s) with a node $($state.vepu121); decode H.264 $($sw.H264), decode HEVC $($sw.Hevc), encode H.264 $($sw.EncH264), encode HEVC $($sw.EncHevc), Parameters\VideoEnc $($sw.EncPower) ($($sw.Note)); console user $(if ($consoleUser) { $consoleUser } else { 'none' })"
if ($state.Note) { $stateNote += "; $($state.Note)" }
if (-not $state.Ok) {
  Record 'state' $null "$($state.Reason); $stateNote" ($clock.Elapsed.TotalSeconds - $t0)
  Show-Summary "video is not running: $($state.Reason)" $clock.Elapsed.TotalSeconds
}
Record 'state' $null $stateNote ($clock.Elapsed.TotalSeconds - $t0)
$jobs0 = Get-VideoJobs $r.Lines
$kBefore = Get-KernelSnapshot
Write-LineFile (Join-Path $LogDir 'e-kinds-before.txt') @(if ($kBefore) { $kBefore.Kinds })

$plan = Get-VidRegressPlan $state $sw.H264 $sw.Hevc ([bool]$consoleUser) $NoFault.IsPresent $NoMultiArch.IsPresent $tools $TimeoutSec $opt $sw
Say ''
Say '=== plan'
foreach ($it in $plan) { Say (Format-PlanItem $it) }
$encRan = $false
# 本批要不要按 -vaux 放宽 jobs、klog 两步：按整份计划预判（不看步骤次序，也不看是否已经跑过）。
$vauxRan = Get-VauxPlanned $plan

foreach ($it in $plan) {
  if ($it.Kind -eq 'state') { continue }
  $name = Get-PlanItemName $it
  Say ''
  Say "=== $name"
  $t0 = $clock.Elapsed.TotalSeconds
  if ($it.Skip) { Record $name $null "skipped: $($it.Skip)"; continue }
  if ($it.Kind -eq 'baseline') {
    # 与上一次回归的日志目录逐份对照：只比两边都有的输出，一边有的记 INFO，两边都没有的不记。
    $bdir = $it.Args[0]
    if (-not (Test-Path -LiteralPath $bdir -PathType Container)) { Record $name $null "baseline directory not found: $bdir"; continue }
    foreach ($f in @($plan | Where-Object { $_.Save -and $_.Kind -notin @('state', 'jobs', 'klog') } | ForEach-Object Save)) {
      $bp = Join-Path $bdir $f; $np = Join-Path $LogDir $f
      $hb = Test-Path -LiteralPath $bp -PathType Leaf; $hn = Test-Path -LiteralPath $np -PathType Leaf
      if (-not $hb -and -not $hn) { continue }
      if (-not ($hb -and $hn)) { Record "baseline $f" $null "only in $(if ($hb) { "the baseline ($bp)" } else { "this run ($np)" }): not compared"; continue }
      $c = Compare-ProbeOutput @(Get-Content -LiteralPath $bp) @(Get-Content -LiteralPath $np)
      Record "baseline $f" $c.Ok $c.Note
    }
    $sf = @('state-0.txt', 'state-1.txt')
    $miss = @(foreach ($d in @($bdir, $LogDir)) { foreach ($s in $sf) { $p = Join-Path $d $s; if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { $p } } })
    if ($miss.Count) { Record 'baseline jobs' $null "counter files missing: $($miss -join ', ')"; continue }
    $rd = { param($d) Get-VideoJobsDelta (Get-VideoJobs @(Get-Content -LiteralPath (Join-Path $d $sf[0]))) (Get-VideoJobs @(Get-Content -LiteralPath (Join-Path $d $sf[1]))) }
    $c = Compare-JobsDelta (& $rd $bdir) (& $rd $LogDir)
    Record 'baseline jobs' $c.Ok $c.Note ($clock.Elapsed.TotalSeconds - $t0)
    continue
  }
  if ($it.Kind -eq 'jobs') {
    $r = Invoke-Exe $pwshExe @('-NoProfile', '-File', $tools['gpudiag'], 'state') (Join-Path $LogDir $it.Save) $TimeoutSec
    $d = Get-VideoJobsDelta $jobs0 (Get-VideoJobs $r.Lines)
    $v = Get-JobsVerdict $d ($state.av1 -gt 0) $encRan $vauxRan
    Record $name $v.Ok $v.Note ($clock.Elapsed.TotalSeconds - $t0)
    continue
  }
  if ($it.Kind -eq 'klog') {
    # 内核日志先写内存环，由落盘线程每秒写进文件：等 $KlogWaitSec 秒再读（见 $KlogWaitSec 处）。
    Start-Sleep -Seconds $KlogWaitSec
    # 只读 state 之后新写的一段；运行前文件不在时新文件整份都算新写的。
    $bLen = if ($kBefore) { $kBefore.Length } else { 0L }
    $bKinds = @(if ($kBefore) { $kBefore.Kinds })
    $kp = Get-KlogReadPlan $bLen (Get-FileLength $KernelLog) (Get-FileLength "$KernelLog.1")
    if (-not $kp.Ok) {
      Write-LineFile (Join-Path $LogDir $it.Save) @()
      $ok = if ($kp.Reason -eq 'kernel log not found') { $false } else { $null }
      Record $name $ok "$($kp.Reason): $KernelLog; E kinds not compared" ($clock.Elapsed.TotalSeconds - $t0)
      continue
    }
    $seg = @(foreach ($pt in $kp.Parts) { (Read-LogFrom $(if ($pt.Old) { "$KernelLog.1" } else { $KernelLog }) $pt.From).Lines })
    $segKinds = @(Get-EKinds $seg)
    Write-LineFile (Join-Path $LogDir $it.Save) $segKinds
    $kn = Get-KlogNewKinds $segKinds $bKinds $vauxRan
    $new = @($kn.New)
    $allowed = if ($kn.Allowed.Count) { "; let through: $($kn.Allowed -join ' | ') (-vaux decodes corrupted frames on purpose)" } else { '' }
    $note = "$($kp.Note); $($seg.Count) new line(s); E kinds before $($bKinds.Count), in the new lines $($segKinds.Count)$(if ($new.Count) { "; new: $($new -join ' | ')" })$allowed"
    Record $name ($new.Count -eq 0) $note ($clock.Elapsed.TotalSeconds - $t0)
    continue
  }
  if (-not $it.Exe) { Record $name $false "program not found: $($it.Tool) (looked in $Package and $GpuRoot\tools)"; continue }
  $save = Join-Path $LogDir $it.Save
  $r = if ($it.Session -eq 1) { Invoke-Session1 $it.Exe $it.Args $save $it.TimeoutSec $consoleUser } else { Invoke-Exe $it.Exe $it.Args $save $it.TimeoutSec $it.EnvVars }
  $sec = $clock.Elapsed.TotalSeconds - $t0
  if ($it.Step -eq 'enc-kmt') { $encRan = $true }
  # 只记 INFO 的项（-sinkwriter -manager d3d12 的两项）超时也只记 INFO，原因写在说明前面。
  $infoWhy = if ($it.PSObject.Properties['InfoOnly']) { [string]$it.InfoOnly } else { '' }
  if ($r.TimedOut) {
    $hung = "hung: killed after $($it.TimeoutSec) s ($($it.Exe) $($it.Args -join ' '))"
    if ($infoWhy) { Record $name $null "info only, $infoWhy; $hung" $sec } else { Record $name $false $hung $sec }
    continue
  }
  # 没有控制台用户的情况在计划里已经跳过；走到这里时有控制台用户，没有输出说明这一项没有运行，判失败。
  if ($r.Err -and -not $r.Lines.Count) { Record $name $false "session 1 run produced no output: $($r.Err)" $sec; continue }
  $v = switch ($it.Kind) {
    'kmtsmoke' { Get-KmtsmokeVerdict $r.Lines $r.Code }
    'hmftlist' { Get-HmftListVerdict $r.Lines $HmftNames }
    'hmftenc' { Get-HmftencVerdict $r.Lines $r.Code $infoWhy }
    default { Get-ProbeVerdict $r.Lines $it.Strict $it.AllowSkip $it.AllowMissing }
  }
  # 八项 hmftenc 只在 VideoEnc 与对应编码的专利开关读作开时排进计划；走到这里时那两个开关已经读作开，
  # supported=0 与 0xC00D6D76 是编码能力的回退，Get-HmftencVerdict 已直接判失败（只记 INFO 的两项除外）。
  $note = $v.Note
  if ($it.Session -eq 1 -and $note -eq 'no RESULT line') {
    $first = @($r.Lines | Where-Object { $_.Trim() -and $_ -notmatch '^VIDREG_EXIT_' } | Select-Object -First 1)
    $note += "; exit $($r.Code); first line: $(if ($first.Count) { $first[0].Trim() } else { '(none)' })"
  }
  Record $name $v.Ok $note $sec
  # 按开发板缺前提放过的 SKIP 每项另写一行读数（不算一步，不进汇总表的序号）。
  if ($v.PSObject.Properties['Missing']) { foreach ($m in @($v.Missing)) { Say "  [SKIP] $name - $m" } }
}

# 故障与收尾之后的计数只存档，供判读时对照（故障各组按设计增加故障类计数）。
[void](Invoke-Exe $pwshExe @('-NoProfile', '-File', $tools['gpudiag'], 'state') (Join-Path $LogDir 'state-2.txt') $TimeoutSec)
Show-Summary '' $clock.Elapsed.TotalSeconds
