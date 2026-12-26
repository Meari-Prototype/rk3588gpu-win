# Vulkan 视频编码的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板步骤"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 探针 vkvenc（mesa\tests\vkvenc）取电脑上探针产物目录的一份传到板上运行，经系统的 Vulkan 装载器找到驱动。
# 全部步骤离屏：探针在 CPU 上生成源画面、编码、读回码流；FFmpeg 只解码与算峰值信噪比；屏幕上没有画面。
# 视频开关按驱动与 INF 缺省都是开的（Parameters\VideoEnable、VideoEnc 没写即上电；包 INF 把适配器类键的
# VideoEncodeH264、VideoEncodeHevc 写成 1），各切片不写开关、不重启 GPU 设备；模块顶层的 Preflight 读这四项，
# 有一项不是缺省时本文件的切片判 INVALID，不判 FAIL。类键的两项只有读到 1 才算开，所以只认 1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-VKV-ENC'
  Title   = 'Vulkan video encode on the board: capabilities, parameter overrides, rate control, error streams, synchronization, written streams decoded back by FFmpeg, the x64 ICD and RK_VK_VIDEO=0'
  Minutes = 25
  Visible = 'none'
  Paths   = @('src/panfrost/vulkan/panvk_video_enc.h', 'src/panfrost/vulkan/panvk_video_enc_rules.h',
              'src/panfrost/vulkan/panvk_video_enc_session.c', 'src/panfrost/vulkan/panvk_video_enc_params.c',
              'src/panfrost/vulkan/panvk_video_enc_cmd.c', 'src/panfrost/vulkan/panvk_video_enc_rc.c',
              'src/panfrost/vulkan/panvk_video_enc_exec.c', 'src/panfrost/vulkan/panvk_video_enc_h264.c',
              'src/panfrost/vulkan/panvk_video_enc_h265.c', 'src/panfrost/vulkan/panvk_video_physical.c',
              'src/panfrost/vulkan/panvk_video_facts.cpp', 'src/panfrost/vulkan/panvk_video_rules.h',
              'src/panfrost/vulkan/panvk_video_queue.c', 'src/panfrost/vulkan/panvk_video_queue.h',
              'src/rockchip/vcore/vcore_encode.h', 'src/rockchip/vcore/vcore_encode.c',
              'mesa/tests/vkvenc/vkvenc.c')
  # 前提（Preflight）：GPU 设备正常；VideoEnable、VideoEnc 为缺省（absent 或 1），VideoEncodeH264、VideoEncodeHevc 为 1。
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
      @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
        Args = @('-NoProfile', '-Command',
          '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc''); ''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264''); ''SWITCH VideoEncodeHevc='' + (Read-Sw $c ''VideoEncodeHevc'')') }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      @{ Id = 'vdec.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
      @{ Id = 'vdec.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
      @{ Id = 'venc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
      @{ Id = 'venc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
      @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
      @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!1$)' }
      @{ Id = 'hevc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeHevc=' }
      @{ Id = 'hevc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeHevc=(?!1$)' }
    )
  }
  Slices  = @(
    # probe："开发板步骤"第 1、2、5～8 步与第 9 步的内核日志。ARM64 的 vkvenc 依次运行 -caps、-params、-rc、-sync、-bad，
    # 每组的判法在探针里（testing.md 的"探针 vkvenc"一表）：-caps 九项各与能力表逐项比，-params 两组比覆盖表，
    # -rc 四组按编码库的门槛判码率，-sync 比两份码流，-bad 三项比查询状态并核设备仍可用。这里逐项点名 PASS，
    # 两种格式按缺省都开（前提），所以各组都不该 SKIP：末行 skip=0。
    # gpudiag state 在 -params 之前与 -sync 之后各读一次编码核 0 的计数（video_jobs_enc，见 docs\testing\helpers\
    # diag-tools\reference.md）：期望值由两次读数推出，submit 增量不为 0、done 增量等于 submit 增量（提交的作业都做完，
    # 码率的重编也是一次提交一次完成），fail、timeout、reset、reject、fault 的增量都是 0。-bad 有意让作业溢出与被拒，
    # 放在第二次读数之后，它的内核日志只记录。
    @{
      Name    = 'probe'
      Minutes = 6
      Seconds = 300
      Why     = 'Not measured on the board yet: -rc encodes 1350 noisy 1080p frames (four groups of 270 frames, one of 540) with CPU-generated sources, -sync 100 frames, -params, -caps and -bad a few frames each, plus two gpudiag state reads (about 9 s each on the board, per VID-PLAT-RTPM); estimated 150 to 250 s, budget 300 s.'
      Steps   = @(
        @{ Name = 'caps'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-caps'); TimeoutSec = 60 }
        @{ Name = 'state-before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'state'); TimeoutSec = 60
          Capture = @(
            @{ Name = 'enc_submit_0'; Pattern = '^\s*video_jobs_enc\s+submit (?<value>\d+),' }
            @{ Name = 'enc_done_0'; Pattern = '^\s*video_jobs_enc\s.*\bdone (?<value>\d+),' }
            @{ Name = 'enc_fail_0'; Pattern = '^\s*video_jobs_enc\s.*\bfail (?<value>\d+),' }
            @{ Name = 'enc_timeout_0'; Pattern = '^\s*video_jobs_enc\s.*\btimeout (?<value>\d+),' }
            @{ Name = 'enc_reset_0'; Pattern = '^\s*video_jobs_enc\s.*\breset (?<value>\d+),' }
            @{ Name = 'enc_reject_0'; Pattern = '^\s*video_jobs_enc\s.*\breject (?<value>\d+),' }
            @{ Name = 'enc_fault_0'; Pattern = '^\s*video_jobs_enc\s.*\bfault (?<value>\d+),' }
          ) }
        @{ Name = 'params'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-params'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'rc'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-rc'); TimeoutSec = 600; KernelLog = $true }
        @{ Name = 'sync'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-sync'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'state-after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'state'); TimeoutSec = 60
          Capture = @(
            @{ Name = 'enc_submit_1'; Pattern = '^\s*video_jobs_enc\s+submit (?<value>\d+),' }
            @{ Name = 'enc_done_1'; Pattern = '^\s*video_jobs_enc\s.*\bdone (?<value>\d+),' }
            @{ Name = 'enc_fail_1'; Pattern = '^\s*video_jobs_enc\s.*\bfail (?<value>\d+),' }
            @{ Name = 'enc_timeout_1'; Pattern = '^\s*video_jobs_enc\s.*\btimeout (?<value>\d+),' }
            @{ Name = 'enc_reset_1'; Pattern = '^\s*video_jobs_enc\s.*\breset (?<value>\d+),' }
            @{ Name = 'enc_reject_1'; Pattern = '^\s*video_jobs_enc\s.*\breject (?<value>\d+),' }
            @{ Name = 'enc_fault_1'; Pattern = '^\s*video_jobs_enc\s.*\bfault (?<value>\d+),' }
          ) }
        @{ Name = 'bad'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-bad'); TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'caps.result'; From = 'caps'; Kind = 'probe-result' }
        @{ Id = 'caps.noskip'; From = 'caps'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'caps.device'; From = 'caps'; Kind = 'match'; Pattern = '^info: selected device: ".*(Mali|RK3588)' }
        @{ Id = 'caps.extensions'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-extensions PASS ' }
        @{ Id = 'caps.queue'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-encode-queue PASS queue family [0-9]+ reports VIDEO_ENCODE with H\.264=1 H\.265=1 ' }
        @{ Id = 'caps.h264'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h264 PASS ' }
        @{ Id = 'caps.h265'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h265 PASS ' }
        @{ Id = 'caps.h264-formats'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h264-formats PASS' }
        @{ Id = 'caps.h265-formats'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h265-formats PASS' }
        @{ Id = 'caps.dpb-two-profiles'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-dpb-two-profiles PASS' }
        @{ Id = 'caps.quality-h264'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-quality-h264 PASS' }
        @{ Id = 'caps.quality-h265'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-quality-h265 PASS' }
        @{ Id = 'params.result'; From = 'params'; Kind = 'probe-result' }
        @{ Id = 'params.noskip'; From = 'params'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'params.poc0'; From = 'params'; Kind = 'match'; Pattern = '^TEST params-poc0 PASS' }
        @{ Id = 'params.poc2'; From = 'params'; Kind = 'match'; Pattern = '^TEST params-poc2 PASS' }
        @{ Id = 'params.klog'; From = 'params:klog'; Kind = 'klog-clean' }
        @{ Id = 'rc.result'; From = 'rc'; Kind = 'probe-result' }
        @{ Id = 'rc.noskip'; From = 'rc'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'rc.cbr-h264'; From = 'rc'; Kind = 'match'; Pattern = '^TEST rc-cbr-h264 PASS' }
        @{ Id = 'rc.cbr-h265'; From = 'rc'; Kind = 'match'; Pattern = '^TEST rc-cbr-h265 PASS' }
        @{ Id = 'rc.vbr-h264'; From = 'rc'; Kind = 'match'; Pattern = '^TEST rc-vbr-h264 PASS' }
        @{ Id = 'rc.change-h264'; From = 'rc'; Kind = 'match'; Pattern = '^TEST rc-change-h264 PASS' }
        @{ Id = 'rc.klog'; From = 'rc:klog'; Kind = 'klog-clean' }
        @{ Id = 'sync.result'; From = 'sync'; Kind = 'probe-result' }
        @{ Id = 'sync.pass'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync PASS' }
        @{ Id = 'sync.klog'; From = 'sync:klog'; Kind = 'klog-clean' }
        @{ Id = 'jobs.submit'; Kind = 'value'; Value = '{enc_submit_1}-{enc_submit_0}'; Min = 1 }
        @{ Id = 'jobs.done'; Kind = 'value'; Value = '{enc_done_1}-{enc_done_0}'; Equals = '{enc_submit_1}-{enc_submit_0}' }
        @{ Id = 'jobs.fail'; Kind = 'value'; Value = '{enc_fail_1}-{enc_fail_0}'; Equals = 0 }
        @{ Id = 'jobs.timeout'; Kind = 'value'; Value = '{enc_timeout_1}-{enc_timeout_0}'; Equals = 0 }
        @{ Id = 'jobs.reset'; Kind = 'value'; Value = '{enc_reset_1}-{enc_reset_0}'; Equals = 0 }
        @{ Id = 'jobs.reject'; Kind = 'value'; Value = '{enc_reject_1}-{enc_reject_0}'; Equals = 0 }
        @{ Id = 'jobs.fault'; Kind = 'value'; Value = '{enc_fault_1}-{enc_fault_0}'; Equals = 0 }
        @{ Id = 'bad.result'; From = 'bad'; Kind = 'probe-result' }
        @{ Id = 'bad.range'; From = 'bad'; Kind = 'match'; Pattern = '^TEST bad-range PASS' }
        @{ Id = 'bad.stale-reference'; From = 'bad'; Kind = 'match'; Pattern = '^TEST bad-stale-reference PASS' }
        @{ Id = 'bad.non-idr-i'; From = 'bad'; Kind = 'match'; Pattern = '^TEST bad-non-idr-i PASS' }
        @{ Id = 'info.rc'; From = 'rc'; Kind = 'info'; Pattern = '^TEST rc-' }
        @{ Id = 'info.jobs'; From = 'state-after'; Kind = 'info'; Pattern = '^\s*video_jobs_enc\s' }
        @{ Id = 'info.bad-klog'; From = 'bad:klog'; Kind = 'info'; Pattern = '\] [WE] ' }
      )
    }
    # streams："开发板步骤"第 3、4、10 步。先清空 C:\rock5t\tmp\vkvenc，ARM64 的 vkvenc -h264 与 -hevc 把每组的码流
    # （.h264、.hevc）与源画面（.nv12）写进去；两个参考计划组 hevc-ref-c、hevc-ref-f 只核查询状态、不写文件。
    # 然后 ffcheck 一步用开发板上的 FFmpeg（C:\rock5t\tools\ffmpeg.exe，或 PATH 上的 ffmpeg.exe）逐个码流判读：
    #   - 软件解码（-v error，输出 framecrc）：错误行数为 0、退出码 0，解出的帧数等于源画面的帧数（源文件字节数按
    #     文件名里的宽高折成 NV12 帧数）；
    #   - 与源画面比峰值信噪比（psnr 滤镜）：平均 Y 不低于 35 dB（testing.md 第 3 步）；
    #   - FFmpeg 有 h264_vulkan、hevc_vulkan 编码器时（第 10 步），各用同一份源画面（最小的一组 -layered 的 .nv12）以
    #     CQP 26（与探针各组相同）编一遍，产物按同样三条判；没有编码器时写一行 FFENC <编码器> none，只记录。
    # 每个码流一行 FFCHK name=<组名> errlines=<n> rc=<n> src_frames=<n> dec_frames=<n> psnr_y=<dB>。期望的行数由探针的
    # 读数推出：-h264、-hevc 判 PASS 的写文件的组各一行。开发板上没有 FFmpeg 时 ffcheck 只写一行 FFCHK-ENV ffmpeg=none，
    # 依赖 FFmpeg 的判据记 SKIP，探针一侧照判。
    @{
      Name    = 'streams'
      Minutes = 5
      Seconds = 240
      Why     = 'Not measured on the board yet: -h264 and -hevc encode eleven 60-frame groups (two of them 1080p) plus two reference-plan groups; FFmpeg then decodes every stream twice (framecrc and psnr) and, when present, encodes and checks two more streams with h264_vulkan and hevc_vulkan; estimated 120 to 200 s, budget 240 s.'
      Steps   = @(
        @{ Name = 'clean'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\vkvenc''; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; ''CLEAN '' + $d + '' files='' + @(Get-ChildItem -LiteralPath $d -File).Count') }
        @{ Name = 'h264'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-h264', '-out', 'C:\rock5t\tmp\vkvenc'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'hevc'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-hevc', '-out', 'C:\rock5t\tmp\vkvenc'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'ffcheck'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\vkvenc'
$cand = @('C:\rock5t\tools\ffmpeg.exe')
$g = Get-Command ffmpeg.exe -ErrorAction SilentlyContinue
if ($g) { $cand += $g.Source }
$ff = $cand | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $ff) { 'FFCHK-ENV ffmpeg=none (C:\rock5t\tools\ffmpeg.exe is not on the board and ffmpeg.exe is not on PATH)'; exit 0 }
'FFCHK-ENV ffmpeg=' + $ff + ' ' + "$(@(& $ff -hide_banner -version 2>&1)[0])"
function Test-Stream([string]$name, [string]$file, [string]$src, [int]$w, [int]$h) {
  $o = @(& $ff -hide_banner -nostdin -v error -i $file -f framecrc - 2>&1 | ForEach-Object { "$_" })
  $rc = $LASTEXITCODE
  $frames = @($o | Where-Object { $_ -match '^\s*0,' }).Count
  $err = @($o | Where-Object { $_ -notmatch '^\s*(#|0,)' -and "$_".Trim() })
  foreach ($e in @($err | Select-Object -First 3)) { 'FFCHK-ERR ' + $name + ' ' + $e }
  $sf = [int64][Math]::Floor((Get-Item -LiteralPath $src).Length / ($w * $h * 1.5))
  $size = "$w" + 'x' + "$h"
  $p = @(& $ff -hide_banner -nostdin -i $file -s $size -pix_fmt nv12 -f rawvideo -i $src -lavfi psnr -f null - 2>&1 | ForEach-Object { "$_" })
  $pl = @($p | Where-Object { $_ -match 'PSNR y:' }) | Select-Object -Last 1
  $y = '0'
  if ("$pl" -match 'PSNR y:(inf|[0-9.]+)') { $y = if ($Matches[1] -eq 'inf') { '99' } else { $Matches[1] } }
  if ($pl) { 'FFCHK-PSNR ' + $name + ' ' + "$pl".Trim() }
  'FFCHK name=' + $name + ' errlines=' + $err.Count + ' rc=' + $rc + ' src_frames=' + $sf + ' dec_frames=' + $frames + ' psnr_y=' + $y
}
foreach ($f in @(Get-ChildItem -LiteralPath $d -File | Where-Object { $_.Extension -in '.h264', '.hevc' } | Sort-Object Name)) {
  $n = $f.BaseName
  if ($n -notmatch '-(\d+)x(\d+)-') { 'FFCHK-NOTE ' + $n + ': no <w>x<h> in the name, not checked'; continue }
  $w = [int]$Matches[1]
  $h = [int]$Matches[2]
  $src = [IO.Path]::ChangeExtension($f.FullName, '.nv12')
  if (-not (Test-Path -LiteralPath $src)) { 'FFCHK name=' + $n + ' errlines=0 rc=-1 src_frames=0 dec_frames=0 psnr_y=0'; continue }
  Test-Stream $n $f.FullName $src $w $h
}
$encs = @(& $ff -hide_banner -encoders 2>&1 | ForEach-Object { "$_" })
$srcf = @(Get-ChildItem -LiteralPath $d -File -Filter '*-layered.nv12' | Sort-Object Length) | Select-Object -First 1
foreach ($c in 'h264_vulkan', 'hevc_vulkan') {
  if (-not ($encs | Where-Object { $_ -match ('^\s*V\S*\s+' + $c + '\s') })) { 'FFENC ' + $c + ' none (this FFmpeg build lists no such encoder)'; continue }
  if (-not $srcf -or $srcf.BaseName -notmatch '-(\d+)x(\d+)-') { 'FFENC ' + $c + ' nosource (no *-layered.nv12 written by the probe)'; continue }
  $w = [int]$Matches[1]
  $h = [int]$Matches[2]
  $size = "$w" + 'x' + "$h"
  $ext = if ($c -eq 'h264_vulkan') { '.h264' } else { '.hevc' }
  $out = Join-Path $d ('ffenc-' + $c + $ext)
  $o = @(& $ff -hide_banner -nostdin -v error -y -init_hw_device 'vulkan=vk:Mali' -filter_hw_device vk -f rawvideo -pix_fmt nv12 -s $size -r 30 -i $srcf.FullName -vf 'format=nv12,hwupload' -c:v $c -rc_mode cqp -qp 26 $out 2>&1 | ForEach-Object { "$_" })
  'FFENC ' + $c + ' rc=' + $LASTEXITCODE + ' source=' + $srcf.Name + ' bytes=' + $(if (Test-Path -LiteralPath $out) { (Get-Item -LiteralPath $out).Length } else { 0 })
  foreach ($e in @($o | Where-Object { "$_".Trim() } | Select-Object -First 3)) { 'FFENC-ERR ' + $c + ' ' + $e }
  Test-Stream ('ffenc-' + $c) $out $srcf.FullName $w $h
}
'FFCHK-DONE'
'@) }
      )
      Extract = @(
        @{ Name = 'g264'; From = 'h264'; Pattern = '^TEST (?<name>h264-[0-9]+x[0-9]+-[a-z]+) PASS' }
        @{ Name = 'g265'; From = 'hevc'; Pattern = '^TEST (?<name>hevc-[0-9]+x[0-9]+-[a-z]+) PASS' }
        @{ Name = 'ff'; From = 'ffcheck'
          Pattern = '^FFCHK name=(?<name>\S+) errlines=(?<err>\d+) rc=(?<rc>-?\d+) src_frames=(?<sf>\d+) dec_frames=(?<df>\d+) psnr_y=(?<y>[0-9.]+)$'
          SkipWhen = @{ From = 'ffcheck'; Present = @('(?m)^FFCHK-ENV ffmpeg=none'); Text = 'no FFmpeg on the board (C:\rock5t\tools\ffmpeg.exe or ffmpeg.exe on PATH); the written streams were not decoded back' } }
      )
      Checks  = @(
        @{ Id = 'clean'; From = 'clean'; Kind = 'match'; Pattern = '^CLEAN \S+ files=0$' }
        @{ Id = 'h264.result'; From = 'h264'; Kind = 'probe-result' }
        @{ Id = 'h264.noskip'; From = 'h264'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'h264.klog'; From = 'h264:klog'; Kind = 'klog-clean' }
        @{ Id = 'hevc.result'; From = 'hevc'; Kind = 'probe-result' }
        @{ Id = 'hevc.noskip'; From = 'hevc'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'hevc.ref-c'; From = 'hevc'; Kind = 'match'; Pattern = '^TEST hevc-ref-c PASS' }
        @{ Id = 'hevc.ref-f'; From = 'hevc'; Kind = 'match'; Pattern = '^TEST hevc-ref-f PASS' }
        @{ Id = 'hevc.klog'; From = 'hevc:klog'; Kind = 'klog-clean' }
        @{ Id = 'ff.h264.rows'; From = 'ffcheck'; Kind = 'match'; Count = '{#g264}'; Pattern = '^FFCHK name=h264-'
          SkipWhen = @{ From = 'ffcheck'; Present = @('(?m)^FFCHK-ENV ffmpeg=none'); Text = 'no FFmpeg on the board; the written streams were not decoded back' } }
        @{ Id = 'ff.hevc.rows'; From = 'ffcheck'; Kind = 'match'; Count = '{#g265}'; Pattern = '^FFCHK name=hevc-'
          SkipWhen = @{ From = 'ffcheck'; Present = @('(?m)^FFCHK-ENV ffmpeg=none'); Text = 'no FFmpeg on the board; the written streams were not decoded back' } }
        @{ Id = 'ff.{name}.errors'; ForEach = 'ff'; Kind = 'value'; Value = '{err}'; Equals = 0 }
        @{ Id = 'ff.{name}.rc'; ForEach = 'ff'; Kind = 'value'; Value = '{rc}'; Equals = 0 }
        @{ Id = 'ff.{name}.frames'; ForEach = 'ff'; Kind = 'value'; Value = '{df}'; Equals = '{sf}' }
        @{ Id = 'ff.{name}.nonempty'; ForEach = 'ff'; Kind = 'value'; Value = '{sf}'; Min = 1 }
        @{ Id = 'ff.{name}.psnr'; ForEach = 'ff'; Kind = 'value'; Value = '{y}'; Min = 35
          Source = 'docs/video/vulkan-video/encode/testing.md board step 3: the average Y PSNR of a written stream decoded by FFmpeg against its source is at least 35 dB (the probe groups encode at CQP 26)' }
        @{ Id = 'ff.done'; From = 'ffcheck'; Kind = 'match'; Pattern = '^(FFCHK-DONE|FFCHK-ENV ffmpeg=none)' }
        @{ Id = 'info.ffcheck'; From = 'ffcheck'; Kind = 'info'; Pattern = '^(FFCHK|FFENC)' }
      )
    }
    # all-x64："开发板步骤"第 11 步。x64 的 vkvenc -all 在开发板上经仿真运行，装载器给 x64 进程装 vulkan_panfrost_x64.dll；
    # 给 -out（C:\rock5t\tmp\vkvenc-x64）让 -h264、-hevc 的写文件各组也运行。判据同第 1～7 步：各组的判法在探针里，
    # 末行 fail=0、退出码 0；两种格式按缺省都开（前提），所以末行 skip=0；另核选中的是本驱动。步骤写成 PerArch 只取
    # x64，运行器按它编 x64 的探针；这一包的探针架构里没有 x64 时这一步与依赖它的判据记 SKIP。
    @{
      Name    = 'all-x64'
      Minutes = 12
      Seconds = 720
      Why     = 'Not measured on the board yet: vkvenc -all runs every group of the probe and streams slices in one process (estimated 300 to 450 s on ARM64), and the x64 build runs under emulation on the ARM64 board with CPU-generated sources, so budget 720 s.'
      Steps   = @(
        @{ Name = 'all'; Session = 'service'; PerArch = $true; Arches = @('x64'); Upload = '{arch}/vkvenc.exe'; Exe = '{stage}\{arch}\vkvenc.exe'; Args = @('-all', '-out', 'C:\rock5t\tmp\vkvenc-x64'); TimeoutSec = 1200; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.noskip'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = '{arch}.device'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'match'; Pattern = '^info: selected device: ".*(Mali|RK3588)' }
        @{ Id = '{arch}.queue'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'match'; Pattern = '^TEST caps-encode-queue PASS ' }
        @{ Id = '{arch}.fails'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'info'; Pattern = '^TEST \S+ FAIL' }
        @{ Id = '{arch}.info.klog'; ForEach = 'arch'; From = 'all-{arch}:klog'; Kind = 'info'; Pattern = '\] [WE] ' }
      )
    }
    # novideo："开发板步骤"第 12 步的前半：环境变量 RK_VK_VIDEO=0 关闭全部视频能力，只对这一个进程设，不改注册表、
    # 不重启。vkvenc -caps 仍选中本驱动（设备名含 Mali 或 RK3588），编码扩展与编码族两项 SKIP，其余各项也只能 SKIP：
    # 末行 pass=0 fail=0、skip 不为 0，退出码 0。后半（编码族加进来之后解码族的族号不变，vkvdec -caps 与解码的上板
    # 结果相同）由 VID-VKV-DEC:caps 判：那一片在编码缺省开着的开发板上运行同一个 -caps。
    @{
      Name    = 'novideo'
      Seconds = 30
      Steps   = @(
        @{ Name = 'caps'; Session = 'service'; Upload = 'arm64/vkvenc.exe'; Exe = '{stage}\arm64\vkvenc.exe'; Args = @('-caps'); Env = @{ RK_VK_VIDEO = '0' }; TimeoutSec = 60 }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'caps'; Kind = 'probe-result'; AllowZeroPass = $true }
        @{ Id = 'allskip'; From = 'caps'; Kind = 'match'; Pattern = '^RESULT pass=0 fail=0 skip=[1-9][0-9]*$' }
        @{ Id = 'device'; From = 'caps'; Kind = 'match'; Pattern = '^info: selected device: ".*(Mali|RK3588)' }
        @{ Id = 'noext'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-extensions SKIP the device does not expose VK_KHR_video_encode_queue$' }
        @{ Id = 'noqueue'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-encode-queue SKIP no queue family reports VK_QUEUE_VIDEO_ENCODE_BIT_KHR$' }
        @{ Id = 'info.caps'; From = 'caps'; Kind = 'info'; Pattern = '^TEST ' }
      )
    }
    # cts-encode：板上 CTS 包的 dEQP-VK.video.encode 全组（11738 条）。输入的 YUV 由 CTS 自带的
    # fetch_video_encode_samples.py 与 fetch_optional_video_encode_samples.py 下载，放在 CTS 包的 vulkan\video\yuv\ 下。
    # 驱动不报的档次与格式直接 NotSupported；其余跑完、无失败类结果才通过。
    # 本片最后一步 crash 会**故意**让 deqp-vk.exe 崩：四条已知的 query_with_status 用例每条一个进程，
    # 每崩一次整卡复位一次（4 次）。那是这一步要带回来的证据，不是意外，也不影响前面 cts 一步的判定。
    @{
      Name    = 'cts-encode'
      Minutes = 125
      Seconds = 7200
      # 不出画面（Visible 只认 none/static/slow/fast，说明写在 Why 与上面的注释里）。
      Visible = 'none'
      Why     = 'not yet measured on the board with the sample inputs in place: the 11738 dEQP-VK.video.encode cases of the board CTS package (the YUV inputs under vulkan\video\yuv), run by run-deqp-vk.ps1 with 4 processes and batches of 50; most profiles the driver does not report end as NotSupported at once. The last step (crash) deliberately crashes deqp-vk.exe once per known query_with_status case (4 crashes) and each crash resets the whole GPU engine: those resets are the evidence this step collects, not an accident, and the cts step above is judged before them'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 9000; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\video.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.video\.encode\.'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CASELIST cases=0 note=no dEQP-VK.video.encode case in ' + $f; exit 4 }
$wd = Join-Path $env:TEMP ('cts-encode-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
foreach ($c in $cases) { 'CASE ' + $c }
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|attempt|done|empty|warn|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$odd = @($rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') })
$odd | Select-Object -First 300
$rows | Where-Object { ($_ -split ',')[1] -eq 'NotSupported' } | Select-Object -First ([Math]::Max(0, 300 - $odd.Count))
# 未支持的原因只在 qpa 里：按原因计数，只打前 20 种（results.csv 只有状态）
$why = @{}
foreach ($q in @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter 'b*.qpa' -ErrorAction SilentlyContinue)) {
  foreach ($m in [regex]::Matches([IO.File]::ReadAllText($q.FullName), '<Result\s+StatusCode="NotSupported"[^>]*>([^<]*)</Result>')) {
    $k = ($m.Groups[1].Value -replace '\s+', ' ').Trim(); $why[$k] = 1 + [int]$why[$k]
  }
}
$why.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 20 | ForEach-Object { 'NOTSUP-REASON ' + $_.Value + ' ' + $_.Key }
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
        @{ Name = 'crash'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\video.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.video\.encode\.(h264|h265)\.query_with_status_.+$'
$cases = @()
foreach ($l in [IO.File]::ReadAllLines($f)) { $t = $l.Trim(); if ($t.Length -gt 0 -and $re.IsMatch($t) -and $cases -notcontains $t) { $cases += $t } }
'CRASH-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CRASH-MISSING no query_with_status case in ' + $f; exit 4 }
foreach ($c in $cases) { 'CRASH-CASE ' + $c }
$wd = Join-Path $env:TEMP ('cts-crash-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
# 一条用例一个进程、不并行：崩在哪一条、退出码是多少都分开（运行器在 "attempt ... exit <码>" 行里写出来）
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 1 -BatchSize 1 -TestTimeoutSec 120 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|attempt|done|empty|warn|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CRASH-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
$rows | Select-Object -First 20
# 每条用例的 stderr 尾巴：驱动自己的 panvk: 原因行（mesa_logw / mesa_loge）写在这里
foreach ($e in @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter 'b*.err' -ErrorAction SilentlyContinue)) {
  foreach ($t in @(Get-Content -LiteralPath $e.FullName -ErrorAction SilentlyContinue | Select-Object -Last 20)) { 'CRASH-STDERR ' + $e.BaseName + ': ' + $t }
}
foreach ($o in @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter 'b*.out' -ErrorAction SilentlyContinue)) {
  foreach ($t in @(Get-Content -LiteralPath $o.FullName -ErrorAction SilentlyContinue | Select-Object -Last 10)) { 'CRASH-STDOUT ' + $o.BaseName + ': ' + $t }
}
'@) }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES [1-9]\d*$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-SUMMARY rows=[1-9]\d* .*Pass=[1-9]\d*' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'summary'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-SUMMARY ' }
        @{ Id = 'list'; From = 'cts'; Kind = 'info'; Pattern = '^CASE ' }
        @{ Id = 'other'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,(NotSupported|QualityWarning|CompatibilityWarning),' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
        @{ Id = 'notsup'; From = 'cts'; Kind = 'info'; Pattern = '^NOTSUP-REASON ' }
        @{ Id = 'pkg'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-PKG ' }
        @{ Id = 'crash.cases'; From = 'crash'; Kind = 'match'; Pattern = '^CRASH-CASES 8$' }
        @{ Id = 'crash.exit'; From = 'crash'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'crash.gone'; From = 'crash'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'crash.list'; From = 'crash'; Kind = 'info'; Pattern = '^CRASH-CASE ' }
        @{ Id = 'crash.runner'; From = 'crash'; Kind = 'info'; Pattern = '^(attempt|done|empty|warn) ' }
        @{ Id = 'crash.summary'; From = 'crash'; Kind = 'info'; Pattern = '^CRASH-SUMMARY ' }
        @{ Id = 'crash.stderr'; From = 'crash'; Kind = 'info'; Pattern = '^CRASH-STDERR ' }
        @{ Id = 'crash.stdout'; From = 'crash'; Kind = 'info'; Pattern = '^CRASH-STDOUT ' }
        @{ Id = 'crash.rows'; From = 'crash'; Kind = 'info'; Pattern = '^dEQP-VK\.' }
      )
    }
  )
}
