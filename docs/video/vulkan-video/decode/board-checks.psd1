# Vulkan 视频解码的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板步骤"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 探针 vkvdec 归 VID-TEST-VKV（mesa\tests\vkvdec），取电脑上探针产物目录的一份传到板上运行，经系统的 Vulkan 装载器
# 找到驱动；-all、-p010、-bad 三步的 ARM64 一份由 VID-TEST-VKV:probe-fixes 判，本文件判其余几步。
# 全部步骤离屏：探针与 FFmpeg 只解码、读回、算摘要，不建窗口，屏幕上没有画面。
# 视频开关按驱动与 INF 缺省都是开的（Parameters\VideoEnable、VideoAv1 没写即上电；包 INF 把适配器类键的
# VideoDecodeH264、VideoDecodeHevc 写成 1），各切片不写开关、不重启 GPU 设备；模块顶层的 Preflight 读这四项，
# 有一项不是缺省时本文件的切片判 INVALID，不判 FAIL。类键的两项只有读到 1 才算开（用户态按 REG_DWORD 读，
# 没写算关），所以只认 1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-VKV-DEC'
  Title   = 'Vulkan video decode on the board: capabilities, queue synchronization, the x64 ICD, RK_VK_VIDEO=0 and an FFmpeg cross-check'
  Minutes = 15
  Visible = 'none'
  Paths   = @('src/panfrost/vulkan/panvk_video.h', 'src/panfrost/vulkan/panvk_video_facts.cpp',
              'src/panfrost/vulkan/panvk_video_rules.h', 'src/panfrost/vulkan/panvk_video_physical.c',
              'src/panfrost/vulkan/panvk_video_image.c', 'src/panfrost/vulkan/panvk_video_device.c',
              'src/panfrost/vulkan/panvk_video_queue.c', 'src/panfrost/vulkan/panvk_video_queue.h',
              'src/panfrost/vulkan/panvk_video_gpu.c', 'src/panfrost/vulkan/panvk_video_gpu.h',
              'src/panfrost/vulkan/panvk_video_cmd.c', 'src/panfrost/vulkan/panvk_video_cmd.h',
              'src/panfrost/vulkan/panvk_video_layer.c', 'src/panfrost/vulkan/panvk_video_session.c',
              'src/panfrost/vulkan/panvk_video_dec.h', 'src/panfrost/vulkan/panvk_video_core.cpp',
              'src/panfrost/vulkan/panvk_video_decode.c', 'src/panfrost/vulkan/panvk_video_h264.c',
              'src/panfrost/vulkan/panvk_video_h265.c', 'src/panfrost/vulkan/panvk_video_vp9.c',
              'src/panfrost/vulkan/panvk_video_b10.c', 'src/panfrost/vulkan/panvk_video_av1.c',
              'mesa/tests/vkvdec/vkvdec.c')
  # 前提（Preflight）：GPU 设备正常；VideoEnable、VideoAv1 为缺省（absent 或 1），VideoDecodeH264、VideoDecodeHevc 为 1。
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
      @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
        Args = @('-NoProfile', '-Command',
          '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1''); ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264''); ''SWITCH VideoDecodeHevc='' + (Read-Sw $c ''VideoDecodeHevc'')') }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      @{ Id = 'vdec.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
      @{ Id = 'vdec.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
      @{ Id = 'av1.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
      @{ Id = 'av1.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
      @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
      @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
      @{ Id = 'hevc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
      @{ Id = 'hevc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!1$)' }
    )
  }
  Slices  = @(
    # caps："开发板步骤"第 1 步。ARM64 的 vkvdec -caps：扩展、视频解码队列族、四种编码各一行能力与 H.264 的视频格式。
    # -caps 一组不自己核数值（驱动不报某项时记 SKIP），数值在这里核：期望值取同目录 reference.md 的能力表，
    # maxDpbSlots 与 maxActiveReferencePictures 四种编码各一对，级别按 StdVideo 的枚举值（H.265 6.1 为 11、VP9 6.1 为 12、
    # AV1 5.1 为 13），H.264 三个 profile 的说明行另核最小编码尺寸 64、两个码流对齐 1 与访问粒度 16。四种编码按缺省都开
    # （前提），所以没有 SKIP：末行 skip=0。读数限定为本驱动（选中的设备名含 Mali 或 RK3588）。
    @{
      Name    = 'caps'
      Seconds = 30
      Steps   = @(
        @{ Name = 'caps'; Session = 'service'; Upload = 'arm64/vkvdec.exe'; Exe = '{stage}\arm64\vkvdec.exe'; Args = @('-caps'); TimeoutSec = 60 }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'caps'; Kind = 'probe-result' }
        @{ Id = 'noskip'; From = 'caps'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'device'; From = 'caps'; Kind = 'match'; Pattern = '^info: selected device: ".*(Mali|RK3588)' }
        @{ Id = 'extensions'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-extensions PASS video_decode_queue and video_decode_h264 are present ' }
        @{ Id = 'queue'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-video-queue PASS queue family [0-9]+ reports VIDEO_DECODE and the H\.264 decode operation$' }
        @{ Id = 'h264'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h264 PASS profiles=baseline,main,high maxDpbSlots=17 maxActiveReferences=16 ' }
        @{ Id = 'h264.profiles'; From = 'caps'; Kind = 'match'; Count = 3
          Pattern = '^info: H\.264 (baseline|main|high): maxDpbSlots 17, maxActiveReferencePictures 16, maxCodedExtent [0-9]+x[0-9]+, minCodedExtent 64x64, minBitstreamAlignment 1/1, pictureAccessGranularity 16x16$' }
        @{ Id = 'h265'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h265 PASS maxDpbSlots=17 maxActiveReferences=15 maxLevelIdc=11$' }
        @{ Id = 'vp9'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-vp9 PASS maxDpbSlots=9 maxActiveReferences=3 maxLevel=12$' }
        @{ Id = 'av1'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-av1 PASS maxDpbSlots=9 maxActiveReferences=7 maxLevel=13$' }
        @{ Id = 'formats'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-h264-formats PASS format=NV12 ' }
        @{ Id = 'info.queues'; From = 'caps'; Kind = 'info'; Pattern = '^info: (queue family|H\.264) ' }
      )
    }
    # sync："开发板步骤"第 3 步。ARM64 的 vkvdec -sync：时间线的先提交等待、后信号与二值信号量在 3D 与视频队列之间
    # 各 100 轮（探针的 VKV_SYNC_ROUNDS），队列与设备等待、空提交、事件，以及查询状态的两项（正常帧 COMPLETE、
    # 片偏移越界 ERROR）。逐项点名 PASS：某项记 SKIP（例如没有视频族）时这里判不通过。
    @{
      Name    = 'sync'
      Seconds = 60
      Steps   = @(
        @{ Name = 'sync'; Session = 'service'; Upload = 'arm64/vkvdec.exe'; Exe = '{stage}\arm64\vkvdec.exe'; Args = @('-sync'); TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'sync'; Kind = 'probe-result' }
        @{ Id = 'noskip'; From = 'sync'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = 'timeline'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-timeline PASS wait-before-signal over 100 rounds$' }
        @{ Id = 'binary'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-binary PASS binary semaphores over 100 rounds$' }
        @{ Id = 'empty'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-empty PASS ' }
        @{ Id = 'waitidle'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-waitidle PASS vkQueueWaitIdle and vkDeviceWaitIdle$' }
        @{ Id = 'events'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-events PASS ' }
        @{ Id = 'query-good'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-query-good PASS a valid frame reports COMPLETE$' }
        @{ Id = 'query-bad'; From = 'sync'; Kind = 'match'; Pattern = '^TEST sync-query-bad PASS a slice offset beyond the buffer range reports ERROR$' }
        @{ Id = 'assert'; From = 'sync'; Kind = 'absent'; Pattern = 'Assertion failed' }
        @{ Id = 'info.klog'; From = 'sync:klog'; Kind = 'info'; Pattern = '\] [WE] ' }
      )
    }
    # all-x64："开发板步骤"第 5 步。x64 的 vkvdec -all 在开发板上经仿真运行，装载器给 x64 进程装 vulkan_panfrost_x64.dll；
    # 判据同 VID-TEST-VKV:probe-fixes 的 ARM64 -all（fail=0、退出码 0、没有 Assertion failed），另核选中的是本驱动、
    # 视频族报出，四种编码按缺省都开（前提），所以各组都运行、末行 skip=0。没有本切片的实测：ARM64 的 -all 一次约
    # 数分钟（probe-fixes 三步按 12 分钟计），x64 经仿真更慢，预算 8 分钟。步骤写成 PerArch 只取 x64，运行器按它编
    # x64 的探针；这一包的探针架构里没有 x64 时这一步与依赖它的判据记 SKIP。
    @{
      Name    = 'all-x64'
      Minutes = 8
      Seconds = 480
      Why     = 'Not measured on the board yet: vkvdec -all decodes the built-in H.264, H.265, VP9 and AV1 vectors plus the sync, 10-bit, bad-stream and two-session groups; the ARM64 run sits in VID-TEST-VKV:probe-fixes (three runs budgeted at 12 minutes), and the x64 build runs under emulation on the ARM64 board, so budget 480 s.'
      Steps   = @(
        @{ Name = 'all'; Session = 'service'; PerArch = $true; Arches = @('x64'); Upload = '{arch}/vkvdec.exe'; Exe = '{stage}\{arch}\vkvdec.exe'; Args = @('-all'); TimeoutSec = 900; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.noskip'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 skip=0$' }
        @{ Id = '{arch}.device'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'match'; Pattern = '^info: selected device: ".*(Mali|RK3588)' }
        @{ Id = '{arch}.queue'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'match'; Pattern = '^TEST caps-video-queue PASS ' }
        @{ Id = '{arch}.assert'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'absent'; Pattern = 'Assertion failed' }
        @{ Id = '{arch}.bad.fail'; ForEach = 'arch'; From = 'all-{arch}'; Kind = 'info'; Pattern = '^TEST \S+ FAIL' }
        @{ Id = '{arch}.info.klog'; ForEach = 'arch'; From = 'all-{arch}:klog'; Kind = 'info'; Pattern = '\] [WE] ' }
      )
    }
    # novideo："开发板步骤"第 7 步。环境变量 RK_VK_VIDEO=0 关闭全部视频能力（reference.md 的"环境变量"一表：不报视频
    # 扩展、不报视频解码队列族）。只对这几个进程设，不改注册表、不重启。
    # 1. vkvdec -caps：仍选中本驱动（设备名含 Mali 或 RK3588，排除"找不到设备"的 SKIP），扩展与视频族两项 SKIP，
    #    其余各项也只能 SKIP：末行 pass=0 fail=0、skip 不为 0，退出码 0。
    # 2. vkmini -v（驱动包 vulkan\ 下的 ARM64 一份）、vkgfx 与 vkcompute（不带参数，取电脑上探针产物目录的 ARM64 一份）
    #    各运行一次：加载与队列枚举没有因关掉视频而变坏。vkmini 末行 RESULT devices=<n> mali=<k> exit=0；vkgfx 与
    #    vkcompute 末行 fail=0、没有 FAIL 行，内核日志没有页错误（判法同 VK-CMD-GFX 与 VK-CMD-COMP）。两者都离屏。
    @{
      Name    = 'novideo'
      Minutes = 3
      Seconds = 150
      Why     = 'Not measured on the board yet: vkvdec -caps and vkmini -v take a few seconds each; vkgfx and vkcompute with no arguments run their default groups (VK-CMD-GFX measured 76.3 s for d3d12probe -rplayers plus vkgfx on each probe architecture), so budget 150 s for one ARM64 run of each.'
      Steps   = @(
        @{ Name = 'caps'; Session = 'service'; Upload = 'arm64/vkvdec.exe'; Exe = '{stage}\arm64\vkvdec.exe'; Args = @('-caps'); Env = @{ RK_VK_VIDEO = '0' }; TimeoutSec = 60 }
        @{ Name = 'vkmini'; Session = 'service'; Exe = '{pkg}\vulkan\vkmini.exe'; Args = @('-v'); Env = @{ RK_VK_VIDEO = '0' }; TimeoutSec = 60 }
        @{ Name = 'vkgfx'; Session = 'service'; Upload = 'arm64/vkgfx.exe'; Exe = '{stage}\arm64\vkgfx.exe'; Env = @{ RK_VK_VIDEO = '0' }; TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'vkcompute'; Session = 'service'; Upload = 'arm64/vkcompute.exe'; Exe = '{stage}\arm64\vkcompute.exe'; Env = @{ RK_VK_VIDEO = '0' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'caps.result'; From = 'caps'; Kind = 'probe-result'; AllowZeroPass = $true }
        @{ Id = 'caps.allskip'; From = 'caps'; Kind = 'match'; Pattern = '^RESULT pass=0 fail=0 skip=[1-9][0-9]*$' }
        @{ Id = 'caps.device'; From = 'caps'; Kind = 'match'; Pattern = '^info: selected device: ".*(Mali|RK3588)' }
        @{ Id = 'caps.noext'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-extensions SKIP the device does not expose VK_KHR_video_decode_queue' }
        @{ Id = 'caps.noqueue'; From = 'caps'; Kind = 'match'; Pattern = '^TEST caps-video-queue SKIP no queue family reports VK_QUEUE_VIDEO_DECODE_BIT_KHR$' }
        @{ Id = 'vkmini.result'; From = 'vkmini'; Kind = 'match'; Pattern = '^RESULT devices=[1-9][0-9]* mali=[1-9][0-9]* exit=0$' }
        @{ Id = 'vkgfx.result'; From = 'vkgfx'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0( |$)' }
        @{ Id = 'vkgfx.nofail'; From = 'vkgfx'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'vkgfx.pf'; From = 'vkgfx:klog'; Kind = 'absent'; Pattern = 'unhandled page fault|CS_FATAL' }
        @{ Id = 'vkcompute.result'; From = 'vkcompute'; Kind = 'probe-result' }
        @{ Id = 'vkcompute.nofail'; From = 'vkcompute'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'vkcompute.klog'; From = 'vkcompute:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.caps'; From = 'caps'; Kind = 'info'; Pattern = '^(TEST|info: queue family) ' }
      )
    }
    # ffmpeg："开发板步骤"第 6 步，第二套判据：同一码流由 FFmpeg 的 Vulkan 硬件解码（本驱动）与 FFmpeg 的软件解码各解
    # 一遍，按同一像素格式逐帧比 MD5（framemd5）。码流取一致性短判据的套件包 vconf\vconf-smoke.zip（与
    # VID-TEST-CONF:d3d11-smoke 同一件，电脑上生成，命令见 stage 的 Make），四种编码各取直通方式判 pass 的两段：
    # H.264 FRExt1_Panasonic_D 与 MR1_BT_A，H.265 WPP_A_ericsson_MAIN_2 与 WPP_A_ericsson_MAIN10_2，VP9
    # vp90-2-02-size-66x66 与 vp92-2-20-10bit-yuv420，AV1 av1-1-b8-01-size-226x226 与 av1-1-b8-02-allintra；
    # 10 位两段按 p010le、其余按 nv12 比。
    # 前提：开发板上有 FFmpeg（C:\rock5t\tools\ffmpeg.exe，或 PATH 上的 ffmpeg.exe），且 -hwaccels 列出 vulkan；不满足时
    # 切片判 INVALID（premise），不判 FAIL。FFmpeg 的 Vulkan 设备按设备名取含 Mali 的一台（同 vkvdec 的选法）；
    # 硬件一路用 -hwaccel_output_format vulkan 加 hwdownload：硬件解码没有建成而退回软件解码时 hwdownload 收不到硬件帧、
    # 一帧也出不来，按 hwfail 判，不会把软件解码当成硬件的结果。某种编码的 FFmpeg 解码器不支持 Vulkan（-h decoder=<编码>
    # 的 Supported hardware devices 一行没有 vulkan）时这种编码的判据记 SKIP，写出那一行。
    # 每段一行 FFX <编码> <段名> result=<same|diff|hwfail|noref|nohw|nostream> sw=<帧数> hw=<帧数> ...：same 要两边帧数相同、
    # 逐帧 MD5 都相同；noref 是软件解码一帧也没有出来（FFmpeg 自身的问题，只记录）。判据：没有 diff 与 hwfail，
    # 支持 Vulkan 的每种编码两段都是 same。
    @{
      Name    = 'ffmpeg'
      Minutes = 18
      Seconds = 1080
      Why     = 'Staging the vconf-smoke package (same upload as VID-TEST-CONF:d3d11-smoke), then eight short conformance streams each decoded twice by FFmpeg (Vulkan hardware decode and software decode, framemd5); each FFmpeg start plus decode is up to 10 s, plus up to 120 s per clip that stalls. A stalled clip now only skips the rest of its own codec, so all four codecs (h264/hevc/vp9/av1) are reached in one board run: worst case about 850 s, budget 1080 s.'
      Steps   = @(
        @{ Name = 'ffmpeg'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$cand = @('C:\rock5t\tools\ffmpeg.exe')
$g = Get-Command ffmpeg.exe -ErrorAction SilentlyContinue
if ($g) { $cand += $g.Source }
$ff = $cand | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $ff) { 'FFMPEG none: C:\rock5t\tools\ffmpeg.exe is not on the board and ffmpeg.exe is not on PATH'; exit 0 }
'FFMPEG path=' + $ff
'FFMPEG-VERSION ' + "$(@(& $ff -hide_banner -version 2>&1)[0])"
$h = @(& $ff -hide_banner -hwaccels 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
'FFMPEG-HWACCELS ' + ($h -join ' ')
if ($h -contains 'vulkan') { 'FFMPEG-VULKAN path=' + $ff } else { 'FFMPEG-VULKAN none: -hwaccels does not list vulkan' }
'@)
          Capture = @(
            @{ Name = 'ffexe'; Pattern = '^FFMPEG-VULKAN path=(?<value>.+)$'; Premise = 'FFmpeg with the vulkan hwaccel is on the board (C:\rock5t\tools\ffmpeg.exe or ffmpeg.exe on PATH).' }
          ) }
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vconf-smoke.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke.txt -PackTo tmp/vconf/vconf-smoke, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-smoke --out mesa/tests/out/vconf/vconf-smoke.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-smoke.zip''; $d = ''C:\rock5t\tmp\vkv-ffmpeg''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        # 硬件那一遍每段带 120 秒上限、两路输出分开收：卡住时（用户态等一个不会来的栅栏值）先写一行 FFX-LOG
        # 记下被结束的那一段与行数，再把驱动"只写一次"的行（MESA: info: panvk: video / MESA: info:
        # vk_wddm_sync / MESA: (error|warning)，按原次序、上限 400 行）与其余 stderr 的末 20 行一起留下，末尾
        # 一行 kept=/dropped= 记有没有被截断——末尾 20 行一份会把每 10 秒一条的 "still waiting" 之外的逐次行
        # 全丢掉。随后只跳过这一种编码剩下的段（别的编码照跑），不让每段各卡满 120 秒；判据一个字都不变。
        @{ Name = 'cross'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ff = '{ffexe}'
$root = 'C:\rock5t\tmp\vkv-ffmpeg\suite'
$tsv = Join-Path $root 'suite.tsv'
if (-not (Test-Path -LiteralPath $tsv)) { 'FFX-DONE ran=0 skipped=0 (no ' + $tsv + ')'; exit 0 }
$rows = @(Import-Csv -LiteralPath $tsv -Delimiter "`t")
$vk = @{}
foreach ($c in 'h264', 'hevc', 'vp9', 'av1') {
  $hl = @(& $ff -hide_banner -h ('decoder=' + $c) 2>&1 | ForEach-Object { "$_" })
  $l = "$(@($hl | Where-Object { $_ -match 'Supported hardware devices:' }) | Select-Object -First 1)".Trim()
  $vk[$c] = ($l -match '\bvulkan\b')
  'FFX-DEC ' + $c + ' vulkan=' + [int]$vk[$c] + ' (' + $l + ')'
}
function Get-Md5List([object[]]$lines) {
  @($lines | ForEach-Object { if ("$_" -match '^\s*\d+,\s*-?\d+,\s*-?\d+,\s*-?\d+,\s*\d+,\s*([0-9a-f]{32})\s*$') { $Matches[1] } })
}
$pick = @(
  'JVT-FR-EXT|FRExt1_Panasonic_D|h264|nv12',
  'JVT-AVC_V1|MR1_BT_A|h264|nv12',
  'JCT-VC-HEVC_V1|WPP_A_ericsson_MAIN_2|hevc|nv12',
  'JCT-VC-HEVC_V1|WPP_A_ericsson_MAIN10_2|hevc|p010le',
  'VP9-TEST-VECTORS|vp90-2-02-size-66x66.webm|vp9|nv12',
  'VP9-TEST-VECTORS-HIGH|vp92-2-20-10bit-yuv420.webm|vp9|p010le',
  'AV1-TEST-VECTORS|av1-1-b8-01-size-226x226|av1|nv12',
  'AV1-TEST-VECTORS|av1-1-b8-02-allintra|av1|nv12')
$ran = 0
$skipped = 0
# 一种编码的一段被 120 秒上限结束之后，这一种编码剩下的段不再跑（它们多半一样卡满 120 秒），
# 但换下一种编码继续：一次上板同时拿 h264/hevc/vp9/av1 的读数，不再因为第二段卡住就丢掉整条编码轴。
$dead = @()
foreach ($p in $pick) {
  $s, $n, $c, $fmt = $p -split '\|'
  if ($dead -contains $c) { 'FFX ' + $c + ' ' + $n + ' result=skipped (an earlier clip of this codec was killed at the 120 s cap)'; $skipped++; continue }
  $r = $rows | Where-Object { $_.suite -eq $s -and $_.name -eq $n } | Select-Object -First 1
  if (-not $r) { 'FFX ' + $c + ' ' + $n + ' result=nostream (no row ' + $s + '/' + $n + ' in suite.tsv)'; $skipped++; continue }
  if (-not $vk[$c]) { 'FFX ' + $c + ' ' + $n + ' result=nohw (this FFmpeg has no vulkan hwaccel for ' + $c + ')'; $skipped++; continue }
  $file = Join-Path $root $r.file
  $sw = @(& $ff -hide_banner -nostdin -v error -i $file -vf ('format=' + $fmt) -f framemd5 - 2>&1 | ForEach-Object { "$_" })
  $swm = Get-Md5List $sw
  # 硬件那一遍单独收两路输出、带每段 120 秒的上限：卡住时（用户态等一个不会来的栅栏值）结束这一步
  # 之前先把它写过的行留下来。MESA 的日志与 FFmpeg 的原因都走 stderr，stdout 只有 framemd5 数据。
  $hwOut = @()
  $hwErr = @()
  $hwrc = -1
  $hwkilled = 0
  $hwargs = @('-hide_banner', '-nostdin', '-v', 'error', '-init_hw_device', 'vulkan=vk:Mali', '-hwaccel', 'vulkan',
              '-hwaccel_device', 'vk', '-hwaccel_output_format', 'vulkan', '-c:v', $c, '-i', $file,
              '-vf', ('hwdownload,format=' + $fmt), '-f', 'framemd5', '-')
  $psi = [System.Diagnostics.ProcessStartInfo]::new($ff)
  foreach ($a in $hwargs) { $psi.ArgumentList.Add($a) }
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.UseShellExecute = $false
  $proc = [System.Diagnostics.Process]::new()
  $proc.StartInfo = $psi
  $null = $proc.Start()
  $outTask = $proc.StandardOutput.ReadToEndAsync()
  $errTask = $proc.StandardError.ReadToEndAsync()
  if (-not $proc.WaitForExit(120000)) { $hwkilled = 1; try { $proc.Kill($true) } catch { } }
  try { $hwOut = @($outTask.GetAwaiter().GetResult() -split "`r?`n" | Where-Object { $_ -ne '' }) } catch { }
  try { $hwErr = @($errTask.GetAwaiter().GetResult() -split "`r?`n" | Where-Object { $_ -ne '' }) } catch { }
  if ($hwkilled -eq 0) { $hwrc = $proc.ExitCode } else { $hwrc = -2 }
  $hwm = Get-Md5List $hwOut
  $hw = $hwOut + $hwErr
  if ($hwkilled -ne 0) {
    # 卡住：不再只留 stderr 的末 20 行。驱动"只写一次"的行（每一笔排上时的一行、送到内核的一行、等满上限
    # 时写的原因行）会被每 10 秒一条的 "still waiting" 挤出末尾，只留末 20 行会把它们整段丢掉；因此把匹配
    # MESA: info: panvk: video / MESA: info: vk_wddm_sync / MESA: (error|warning) 的行按原次序全留（上限 400
    # 行），其余 stderr 仍留末 20 行、stdout 仍留末 5 行，最后一行写 kept= 与 dropped=，读数被截断时一眼看
    # 得出来（dropped_driver= 是被 400 行上限丢掉的那些）。
    'FFX-LOG ' + $n + ' killed=1 ' + $c + ' ' + $fmt + ' stdout=' + $hwOut.Count + ' stderr=' + $hwErr.Count
    $keepRe = 'MESA: info: panvk: video|MESA: info: vk_wddm_sync|MESA: (error|warning)'
    $keep = @($hwErr | Where-Object { $_ -match $keepRe })
    $rest = @($hwErr | Where-Object { $_ -notmatch $keepRe })
    $cap = 400
    $kept = 0
    foreach ($l in @($keep | Select-Object -First $cap)) { 'FFX-LOG ' + $n + ' | ' + $l; $kept++ }
    $dropKeep = [Math]::Max(0, $keep.Count - $cap)
    foreach ($l in @($rest | Select-Object -Last 20)) { 'FFX-LOG ' + $n + ' | ' + $l; $kept++ }
    $dropRest = [Math]::Max(0, $rest.Count - 20)
    foreach ($l in @($hwOut | Select-Object -Last 5)) { 'FFX-LOG ' + $n + ' | ' + $l; $kept++ }
    $dropOut = [Math]::Max(0, $hwOut.Count - 5)
    'FFX-LOG ' + $n + ' kept=' + $kept + ' dropped=' + ($dropKeep + $dropRest + $dropOut) + ' dropped_driver=' + $dropKeep
  }
  $same = 0
  $diff = 0
  $first = -1
  $m = [Math]::Min($swm.Count, $hwm.Count)
  for ($i = 0; $i -lt $m; $i++) { if ($swm[$i] -eq $hwm[$i]) { $same++ } else { $diff++; if ($first -lt 0) { $first = $i } } }
  if ($swm.Count -eq 0) { $res = 'noref' }
  elseif ($hwm.Count -eq 0 -or $hwrc -ne 0) { $res = 'hwfail' }
  elseif ($diff -gt 0 -or $hwm.Count -ne $swm.Count) { $res = 'diff' }
  else { $res = 'same' }
  'FFX ' + $c + ' ' + $n + ' result=' + $res + ' sw=' + $swm.Count + ' hw=' + $hwm.Count + ' same=' + $same + ' diff=' + $diff + ' first_diff=' + $first + ' hwrc=' + $hwrc
  if ($res -ne 'same') {
    foreach ($e in @(($sw + $hw) | Where-Object { $_ -notmatch '^\s*(#|\d+,)' -and "$_".Trim() } | Select-Object -First 4)) { 'FFX-ERR ' + $n + ' ' + $e }
  }
  if ($res -eq 'noref') { $skipped++ } else { $ran++ }
  # 一段卡住就跳过这一种编码剩下的段（见循环开头的 $dead），别的编码照跑。
  if ($hwkilled -ne 0) { 'FFX-LOG ' + $n + ' skipped the rest of this codec after the 120 s cap; the other codecs still run'; $dead += $c }
}
'FFX-DONE ran=' + $ran + ' skipped=' + $skipped + ' dead_codecs=' + (@($dead) -join ',')
'@) }
      )
      Checks  = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'done'; From = 'cross'; Kind = 'match'; Pattern = '^FFX-DONE ran=[1-9][0-9]* ' }
        @{ Id = 'nodiff'; From = 'cross'; Kind = 'absent'; Pattern = '^FFX \S+ \S+ result=(diff|hwfail) ' }
        @{ Id = 'h264'; From = 'cross'; Kind = 'match'; Count = 2; Pattern = '^FFX h264 \S+ result=same '
          SkipWhen = @{ From = 'cross'; Present = @('(?m)^FFX-DEC h264 vulkan=0'); Text = 'the FFmpeg H.264 decoder on the board lists no vulkan hardware device'; Quote = '^FFX-DEC h264 ' } }
        @{ Id = 'hevc'; From = 'cross'; Kind = 'match'; Count = 2; Pattern = '^FFX hevc \S+ result=same '
          SkipWhen = @{ From = 'cross'; Present = @('(?m)^FFX-DEC hevc vulkan=0'); Text = 'the FFmpeg HEVC decoder on the board lists no vulkan hardware device'; Quote = '^FFX-DEC hevc ' } }
        @{ Id = 'vp9'; From = 'cross'; Kind = 'match'; Count = 2; Pattern = '^FFX vp9 \S+ result=same '
          SkipWhen = @{ From = 'cross'; Present = @('(?m)^FFX-DEC vp9 vulkan=0'); Text = 'the FFmpeg VP9 decoder on the board lists no vulkan hardware device'; Quote = '^FFX-DEC vp9 ' } }
        @{ Id = 'av1'; From = 'cross'; Kind = 'match'; Count = 2; Pattern = '^FFX av1 \S+ result=same '
          SkipWhen = @{ From = 'cross'; Present = @('(?m)^FFX-DEC av1 vulkan=0'); Text = 'the FFmpeg AV1 decoder on the board lists no vulkan hardware device'; Quote = '^FFX-DEC av1 ' } }
        @{ Id = 'info.ffmpeg'; From = 'ffmpeg'; Kind = 'info'; Pattern = '^FFMPEG' }
        @{ Id = 'info.rows'; From = 'cross'; Kind = 'info'; Pattern = '^FFX(-DEC|-ERR|-LOG)? ' }
        @{ Id = 'info.klog'; From = 'cross:klog'; Kind = 'info'; Pattern = '\] [WE] ' }
      )
    }
    # cts-video：板上 CTS 包的 dEQP-VK.video 里除编码以外的全部用例（2283 条：解码 284 条读 CTS 的样例片源，
    # 另有格式、能力与同步各组）。片源由 CTS 自带的 fetch_video_decode_samples.py 下载，放在 CTS 包的 vulkan\video\ 下。
    # 片源在位之后，ResourceError（打不开片源）也判失败，不再单列。
    @{
      Name    = 'cts-video'
      Minutes = 40
      Seconds = 2400
      Why     = 'not yet measured on the board with the sample clips in place: the 2283 dEQP-VK.video cases other than encode (284 decode cases that read the CTS sample clips under vulkan\video, plus the formats, capabilities and synchronization groups) of the board CTS package, run by run-deqp-vk.ps1 with 4 processes and batches of 50'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\video.txt'
if (-not (Test-Path -LiteralPath $f)) { 'CTS-MISSING ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.video\.(?!encode\.)'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count
if ($cases.Count -lt 1) { 'CASELIST cases=0 note=no dEQP-VK.video case other than encode in ' + $f; exit 4 }
$wd = Join-Path $env:TEMP ('cts-video-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
foreach ($c in $cases) { 'CASE ' + $c }
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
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
      )
    }
  )
}
