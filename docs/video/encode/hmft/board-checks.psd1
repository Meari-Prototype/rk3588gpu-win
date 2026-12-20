# 硬件 MFT 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 写法规则见 docs/testing/board/criteria.md：缺省状态验证、期望值由读数推出、门槛写出处、需要有人在场的窗口。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENC-HMFT'
  Title   = 'Hardware encoder MFT: Chromium picks our H.264 encoder first and its capability query succeeds'
  Minutes = 2
  # 两个探针都离屏运行，不开窗口、不绘制。
  Visible = 'none'
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
    )
  }
  Slices  = @(
    # 缺省状态（不写开关、不重启），照 Chromium 的 MediaFoundationVideoEncodeAccelerator 取 H.264 硬件编码器的两步：
    # 1. enum（只读）：hmftprobe chromium 按适配器次序各做一次 MFTEnum2（0x44，输入 NV12、输出 H.264），Chromium 选
    #    接起来的第一个 [参考: ext-src\chromium-mf-encode\mf_video_encoder_util.cc:306-390]；再激活它、
    #    不解锁也不给设备管理器，以 Chromium 查编码能力的输出类型调 SetOutputType
    #    [参考: ext-src\chromium-mf-encode\mf_video_encoder_shared_state.cc:172-193]。这一步失败时
    #    Chromium 的 H.264 支持档为空，WebRTC 与 MediaRecorder 用 OpenH264（网页报
    #    encimpl=OpenH264）。电脑上的读数：NVIDIA 的 H.264 编码器在这一步回 0x00000000、max_mb_per_sec=983040；
    #    上游前端的 MFT 在设备管理器之前回 MF_E_DXGI_DEVICE_NOT_INITIALIZED（0x80041000，SDK 的 mfapi.h）。
    #    ARM64 与 x64 两种进程各跑一次：x64 进程经垫片的 ARM64EC 视图装 _x64 实体。
    # 2. order：hmftenc -order chromium 按 Chromium Initialize 的次序（码率、输出类型、输入类型，最后才
    #    SET_D3D_MANAGER）经系统枚举激活本驱动的 MFT，编 60 帧并核对码流
    #    [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:530-541,659-710]。
    #    缺省次序（upstream）的同一编码见 testing.md“开发板判据：驱动包中的 MFT”第 3 步。
    # 两个探针都从电脑上传（mesa\tests\out\<架构>\），不取包里的旧版本：包里的 hmftprobe 没有 chromium 子命令。
    @{
      Name     = 'chromium'
      Seconds  = 60
      Steps    = @(
        @{ Name = 'enum'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64'); Upload = '{arch}/hmftprobe.exe'
          Exe = '{stage}\{arch}\hmftprobe.exe'; Args = @('chromium', '-codec', 'h264'); TimeoutSec = 60 }
        @{ Name = 'order'; Session = 'service'; Upload = 'arm64/hmftenc.exe'; Exe = '{stage}\arm64\hmftenc.exe'
          Args = @('-codec', 'h264', '-enum', '-order', 'chromium', '-frames', '60', '-qp', '26'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks   = @(
        # 第一个 H.264 硬件编码器是本驱动的 MFT（开发板上没有别的硬件编码 MFT，testing.md 验证记录 2026-11-17）。
        @{ Id = 'first'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^CHROMIUM first adapter=\d+ luid=\S+ name="Microsoft AVC DX12 Encoder HMFT" clsid=\{8994DB7C-288A-4C62-A136-A3C3C2A208A8\} ours=1$'; Count = 1 }
        # 注册值照 VID-ENC-REG：厂商号是本驱动适配器的 VendorId、没有优先级、标志只有硬件。
        @{ Id = 'registered'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^CHROMIUM enum .* name="Microsoft AVC DX12 Encoder HMFT" .* vendor=VEN_50434B52 merit=absent tflags=0x4 ours=1$'; Min = 1 }
        @{ Id = 'activate'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^CHROMIUM profiles activate hr=0x00000000 async=1 dynfmt=1$'; Count = 1 }
        # 根因一项：设备管理器之前的 SetOutputType 要成功。
        @{ Id = 'profiles'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^CHROMIUM profiles setoutputtype hr=0x00000000 '; Count = 1 }
        @{ Id = 'result'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^RESULT: chromium codec=h264 encoders=[1-9]\d* first=ours profiles=ok hr=0x00000000$'; Count = 1 }
        @{ Id = 'maxmb'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'info'; Pattern = '^CHROMIUM profiles max_mb_per_sec=' }
        @{ Id = 'order'; From = 'order'; Kind = 'match'; Pattern = '^ORDER chromium: '; Count = 1 }
        @{ Id = 'encode'; From = 'order'; Kind = 'match'; Pattern = '^hmftenc: PASS \(codec=h264 frames=60 activation=enum adapter=0x50434B52\)'; Count = 1 }
        @{ Id = 'klog'; From = 'order:klog'; Kind = 'klog-clean' }
      )
    }
    # 缺省状态（不写开关、不重启），HMFT 的 D3D11 输入路径：设备管理器装 D3D11 设备，每帧交一张 NV12 纹理，逐帧
    # 解码与写入的图样 A 对照（hmftenc 的 FRAME、FRAMES 两行，判法见 testing.md 与 hmftenc.c 的文件头）。普通应用
    # 经 Sink Writer 开硬件变换、交 D3D11 设备管理器时选中的就是这条路径（开发板实测选中本项目 HMFT）。
    #   gpu        纹理只带 RENDER_TARGET、不可共享，与 Sink Writer 插入的视频处理器的输出相同：前端另建可共享的
    #              NV12（只带 SHADER_RESOURCE）拷进去，再在 D3D12 一侧打开，经共享栅栏同步；
    #   gpu-1080   同一路径用 1920x1080（行距 2048、3317760 字节，与录屏时前端建的拷贝面同一形状），30 帧；
    #   gpu-shared 纹理带 SHARED_NTHANDLE，前端直接在 D3D12 一侧打开；
    #   sinkwriter Sink Writer 交 D3D11 设备管理器与同样的纹理，要它选中本项目 HMFT（-expect-ours），再用
    #              Source Reader 解回逐帧对照。
    # 期望由读数推出：每帧与本帧图样最近（match）；previous、sentinel、zero、other 各说明一种读错（上一帧的内容、
    # 读在 D3D11 拷贝完成之前、读到全 0、哪一个都不像），出现一帧即 FAIL。PSNR 下限照 order 一步只在本驱动的适配器上判。
    # 前提由 Preflight 核对：HMFT 已注册（需要 tools\build.ps1 -WithHmft 的驱动包），没注册时判 INVALID。
    @{
      Name      = 'd3d11-input'
      Seconds   = 90
      Why       = 'runs from the default state with no switches or GPU device restart (requires a -WithHmft package, checked by Preflight): four offscreen hmftenc runs through the HMFT D3D11 input path (60 frames at 320x240 for gpu and gpu-shared, 30 frames at 1920x1080 for gpu, 60 frames through the sink writer with a D3D11 device manager), each with a software decode of every frame; estimated from the order step of the chromium slice at about 15 s per run plus 10 s of Preflight, not yet measured as a whole'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'hmft'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              '$hm = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8'') -ErrorAction SilentlyContinue } else { $null };',
              '''HMFT avc='' + $(if (-not $c) { ''nokey'' } elseif ($null -eq $hm) { ''absent'' } else { [string]$hm.''(default)'' })') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'hmft.read'; From = 'hmft'; Kind = 'match'; Pattern = '^HMFT avc=' }
          @{ Id = 'hmft.registered'; From = 'hmft'; Kind = 'absent'; Pattern = '^HMFT avc=(?!Microsoft AVC DX12 Encoder HMFT$)' }
        )
      }
      Steps     = @(
        @{ Name = 'gpu'; Session = 'service'; Upload = 'arm64/hmftenc.exe'; Exe = '{stage}\arm64\hmftenc.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-codec', 'h264', '-enum', '-input', 'gpu', '-frames', '60', '-qp', '26') }
        @{ Name = 'gpu-1080'; Session = 'service'; Upload = 'arm64/hmftenc.exe'; Exe = '{stage}\arm64\hmftenc.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-codec', 'h264', '-enum', '-input', 'gpu', '-frames', '30', '-qp', '26', '-width', '1920', '-height', '1080') }
        @{ Name = 'gpu-shared'; Session = 'service'; Upload = 'arm64/hmftenc.exe'; Exe = '{stage}\arm64\hmftenc.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-codec', 'h264', '-enum', '-input', 'gpu-shared', '-frames', '60', '-qp', '26') }
        @{ Name = 'sinkwriter'; Session = 'service'; Upload = 'arm64/hmftenc.exe'; Exe = '{stage}\arm64\hmftenc.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-codec', 'h264', '-sinkwriter', '-manager', 'd3d11', '-input', 'gpu', '-expect-ours', '-frames', '60') }
      )
      Checks    = @(
        @{ Id = 'gpu.input'; From = 'gpu'; Kind = 'match'; Count = 1; Pattern = '^INPUT kind=gpu format=nv12 bind=0x20 misc=0x0 ' }
        @{ Id = 'gpu.frames'; From = 'gpu'; Kind = 'match'; Count = 1; Pattern = '^FRAMES input=gpu judged=60 match=60 previous=0 sentinel=0 zero=0 other=0 ' }
        @{ Id = 'gpu.pass'; From = 'gpu'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=h264 frames=60 activation=enum adapter=0x50434B52\)' }
        @{ Id = 'gpu-1080.frames'; From = 'gpu-1080'; Kind = 'match'; Count = 1; Pattern = '^FRAMES input=gpu judged=30 match=30 previous=0 sentinel=0 zero=0 other=0 ' }
        @{ Id = 'gpu-1080.pass'; From = 'gpu-1080'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=h264 frames=30 activation=enum adapter=0x50434B52\)' }
        @{ Id = 'gpu-shared.input'; From = 'gpu-shared'; Kind = 'match'; Count = 1; Pattern = '^INPUT kind=gpu-shared format=nv12 bind=0x8 misc=0x802 ' }
        @{ Id = 'gpu-shared.frames'; From = 'gpu-shared'; Kind = 'match'; Count = 1; Pattern = '^FRAMES input=gpu-shared judged=60 match=60 previous=0 sentinel=0 zero=0 other=0 ' }
        @{ Id = 'gpu-shared.pass'; From = 'gpu-shared'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=h264 frames=60 activation=enum adapter=0x50434B52\)' }
        @{ Id = 'sinkwriter.ours'; From = 'sinkwriter'; Kind = 'match'; Count = 1; Pattern = '^SINKWRITER manager=d3d11 encoder="Microsoft AVC DX12 Encoder HMFT" ' }
        @{ Id = 'sinkwriter.frames'; From = 'sinkwriter'; Kind = 'match'; Count = 1; Pattern = '^FRAMES input=gpu judged=60 match=60 previous=0 sentinel=0 zero=0 other=0 ' }
        @{ Id = 'sinkwriter.pass'; From = 'sinkwriter'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=h264 frames=60 activation=sinkwriter manager=d3d11 encoder="Microsoft AVC DX12 Encoder HMFT"\)' }
        # 只记录：首末帧与每类读错第一次出现的一帧（三个平面的 PSNR、解码帧与图样的均值），以及 PSNR 一行。
        @{ Id = 'frame'; From = 'gpu-1080'; Kind = 'info'; Pattern = '^FRAME index=' }
        @{ Id = 'verify'; From = 'gpu-1080'; Kind = 'info'; Pattern = '^VERIFY ' }
        @{ Id = 'gpu.klog'; From = 'gpu:klog'; Kind = 'klog-clean' }
        @{ Id = 'gpu-1080.klog'; From = 'gpu-1080:klog'; Kind = 'klog-clean' }
        @{ Id = 'gpu-shared.klog'; From = 'gpu-shared:klog'; Kind = 'klog-clean' }
        @{ Id = 'sinkwriter.klog'; From = 'sinkwriter:klog'; Kind = 'klog-clean' }
      )
    }
    # hevc-x86：x86（32 位进程）的 HEVC 逐帧期望。hmftenc 的 HEVC 逐帧片头期望现在整体写 VPC_H265_NOCARE；修之前
    # x86 上核对器把栈上的残值当期望值，报 slice.nal_unit_type is 19, expected <残值>，而 ARM64 同一码流通过
    # （docs/video/encode/mft-x86/testing.md“验证记录”里的那次读数）。
    # 这一片在板上重跑那次失败的运行：同一个 x86 探针编 HEVC 60 帧，另跑一次 H.264 作对照（同一个 32 位进程与
    # _x86 实体，编码本身坏了就不是逐帧期望的错），再在 ARM64 上跑同一段 HEVC 作跨架构对照（2026-11-28 的读数：
    # 两种架构 HEVC 都 PASS，所以 HEVC 在这一步只可能是 x86 逐帧期望的错）。
    # 开关段：D3D12 视频编码缺省关，四项同时满足才报编码（Parameters 下 VideoEnable = 1、VideoEnc = 1、HwSch = 0，
    # 适配器键下 VideoEncodeH264、VideoEncodeHevc = 1），出处 docs/video/d3d12-video/encoder/testing.md:59 与
    # docs/video/encode/mft-x86/testing.md“开发板判据”第 3 步的开关表。HwSch 的缺省是 1（INF 写 1），驱动只在
    # 设备启动时读它，所以由开关段写 0：运行器在组首重启一次 GPU 设备、组末还原原值并再重启一次。
    # 前提（Preflight）：HEVC 的变换键已注册（要 -WithHmft 的驱动包），_x86 实体随包装好（32 位进程按
    # Classes\WOW6432Node\CLSID 下的 InprocServer32 直接装载它）。两个探针都从电脑上传（mesa\tests\out\），
    # 不取包里的旧版本：本片要验的正是修过的 hmftenc。
    @{
      Name      = 'hevc-x86'
      Seconds   = 150
      Why       = 'platform constraint: the D3D12 video encoder needs the switch state of docs/video/d3d12-video/encoder/testing.md:59 (VideoEnable = 1, VideoEnc = 1, HwSch = 0 under Parameters and VideoEncodeH264, VideoEncodeHevc = 1 on the adapter key); HwSch defaults to 1 (the INF writes 1) and the driver reads it only while the GPU device starts, so the one HwSch = 0 switch costs a GPU device restart at the group start and another at its restore, about 20 s each (docs/video/engine/nodes/board-checks.psd1). Three hmftenc runs of 60 frames take about 15 s each (the order step of the chromium slice): budget 150 s, not yet measured as a whole.'
      Switches  = @(
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device'; Default = 1 }
        @{ Name = 'VideoEnable'; Value = 1; Scope = 'Parameters'; Default = 1 }
        @{ Name = 'VideoEnc'; Value = 1; Scope = 'Parameters'; Default = 1 }
        @{ Name = 'VideoEncodeH264'; Value = 1; Scope = 'ClassKey'; Default = 0 }
        @{ Name = 'VideoEncodeHevc'; Value = 1; Scope = 'ClassKey'; Default = 0 }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'hmft'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              '$t = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''MediaFoundation\Transforms\e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5'') -ErrorAction SilentlyContinue } else { $null };',
              '''HMFTH265 transform='' + $(if (-not $c) { ''nokey'' } elseif ($null -eq $t) { ''absent'' } else { [string]$t.''(default)'' });',
              '$s = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''Classes\WOW6432Node\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}\InprocServer32'') -ErrorAction SilentlyContinue } else { $null };',
              '''HMFTH265 x86='' + $(if ($null -eq $s) { ''absent'' } else { [string]$s.''(default)'' + '' exists='' + [int](Test-Path -LiteralPath ([string]$s.''(default)'') -PathType Leaf) })') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'hmft.transform'; From = 'hmft'; Kind = 'match'; Pattern = '^HMFTH265 transform=Microsoft HEVC DX12 Encoder HMFT$' }
          @{ Id = 'hmft.x86'; From = 'hmft'; Kind = 'match'; Pattern = '^HMFTH265 x86=.*hevc_x86\.dll exists=1$' }
        )
      }
      Steps     = @(
        @{ Name = 'hevc-x86'; Session = 'service'; Upload = 'x86/hmftenc.exe'; Exe = '{stage}\x86\hmftenc.exe'
          Args = @('-codec', 'hevc', '-enum', '-frames', '60', '-qp', '26'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'h264-x86'; Session = 'service'; Upload = 'x86/hmftenc.exe'; Exe = '{stage}\x86\hmftenc.exe'
          Args = @('-codec', 'h264', '-enum', '-frames', '60', '-qp', '26'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'hevc-arm64'; Session = 'service'; Upload = 'arm64/hmftenc.exe'; Exe = '{stage}\arm64\hmftenc.exe'
          Args = @('-codec', 'hevc', '-enum', '-frames', '60', '-qp', '26'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks    = @(
        # 32 位进程：60 帧全出、首帧清洁点，逐帧语法（尺寸、IDR、每帧一片、帧数）通过。修之前这里报的是
        # “HEVC frames 0..19: slice.nal_unit_type is 19, expected <残值>”，末行 FAIL。
        @{ Id = 'hevc-x86.encode'; From = 'hevc-x86'; Kind = 'match'; Count = 1; Pattern = '^ENCODE codec=hevc frames_in=60 frames_out=60 bytes=[1-9]\d* first_clean_point=1$' }
        @{ Id = 'hevc-x86.pass'; From = 'hevc-x86'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=hevc frames=60 activation=enum adapter=0x50434B52\)$' }
        # 只记录：探针的说明行与建立阶段的逐步行（哪一项不满足时从这里读出）。
        @{ Id = 'hevc-x86.lines'; From = 'hevc-x86'; Kind = 'info'; Pattern = '^(INFO|SETUP) ' }
        # 对照：同一个 32 位进程与 _x86 实体编 H.264（2026-11-27 的读数里这一步是 PASS），以及 ARM64 上同一段 HEVC。
        @{ Id = 'h264-x86.pass'; From = 'h264-x86'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=h264 frames=60 activation=enum adapter=0x50434B52\)$' }
        @{ Id = 'h264-x86.psnr'; From = 'h264-x86'; Kind = 'info'; Pattern = '^VERIFY ' }
        @{ Id = 'hevc-arm64.pass'; From = 'hevc-arm64'; Kind = 'match'; Count = 1; Pattern = '^hmftenc: PASS \(codec=hevc frames=60 activation=enum adapter=0x50434B52\)$' }
        @{ Id = 'hevc-x86.klog'; From = 'hevc-x86:klog'; Kind = 'klog-clean' }
        @{ Id = 'h264-x86.klog'; From = 'h264-x86:klog'; Kind = 'klog-clean' }
        @{ Id = 'hevc-arm64.klog'; From = 'hevc-arm64:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
