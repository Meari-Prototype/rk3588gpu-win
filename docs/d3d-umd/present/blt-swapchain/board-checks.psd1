# blit 交换链的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据：10 位源走转换模板”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# rgb10-conv 判 10 位源走拷贝程序的第三个变体（转换模板）：d3d11probe -window 300 1 -10bit 的 BitBlt 模型一项用
# R10G10B10A2_UNORM 后备缓冲交 300 帧，目的是 8 位的重定向表面，内核按（源，目的）两个格式选转换模板
# （driver/dispout_pblt.c 的 RkgDispCalcPBltSwap 与 RkgDispCalcPBltConvReady）。
# 内核的逐帧行 "disp.pblt: copy #<N> ok … (10-bit conversion) …" 只在开机以来第 1～8 帧与每第 256 帧写
# （RKG_DISP_PBLT_LOG_FIRST、RKG_DISP_PBLT_LOG_EVERY），所以这一项交 300 帧：任何 300 个相连的序号里都有一个是 256 的
# 倍数，不重启 GPU 设备也一定取到一行。flip 两项仍是 8 位，不走拷贝程序。
# 用户态一侧按探针进程号取 C:\rock5t\tmp\d3d10umd-<进程号>.log：第 2 版登记行的 conv=<地址>/<长度> 长度不为 0，
# 逐帧的 Present 行是 path=gpu_copy_present_cb。
# disp-blt 判另一条路：空上下文（GDI）的 Blt/填充呈现由 CPU 按物理地址读源、经系统内存一侧的映射写目的
# （driver/dispout_blt.c 的 RkgDispBltExecute）。这条路只在系统把主表面交给 win32k 的那一段走：负载是整板
# 重启一次，判那次开机里系统自己送出的位块/填充呈现（第 3 版；第 2 版的 300 次桌面 DC 填充一次也没进这条路，
# 见下面 disp-blt 一节的注释）。
# 画面：256x256 置顶窗口在 (64,64)，背景与三角形各自慢速渐变（每帧最多走色程的 1/29），三项各保持 1 秒，不闪烁，按 slow 记。
@{
  Schema  = 2
  Module  = 'D3D-PRES-BLT'
  Title   = 'Blit swap chain: a 10-bit BitBlt-model backbuffer goes through the GPU copy with the conversion template'
  Minutes = 2
  Visible = 'slow'
  Screen  = 'A 256x256 topmost window at (64,64) whose background and triangle colours change slowly; three such windows one after another, each held for one second.'
  Paths   = @(
    'mesa/tests/d3d11probe/'
    'driver/dispout_blt.c'
    'driver/dispout_pblt.c'
    'src/gallium/frontends/d3d10umd/DxgiFns.cpp'
    'src/gallium/frontends/d3d10umd/common/PresentKit.cpp'
    'src/panfrost/present_kit/pan_present_kit.c'
    'src/panfrost/present_kit/pan_present_kit_nir.h'
    'src/panfrost/present_kit/pan_present_kit_cs.h'
  )
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the probe opens its windows there)' }
  )
  Slices  = @(
    @{
      Name    = 'rgb10-conv'
      # 三项各 300 帧（约 5 s）加保持 1 s，加建设备与控制台步骤的投递取回（约 25～33 s）。
      Seconds = 90
      Why     = 'estimated, not yet measured on the board: three probe items of 300 frames each (about 5 s at 60 Hz) plus a 1 s hold each, device creation, and the console step round trip (25 to 33 s measured for other console steps)'
      Steps   = @(
        @{ Name = 'window'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$o = ''C:\rock5t\tmp\blt10''; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $p = Start-Process -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList ''-window'', ''300'', ''1'', ''-10bit'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err"; Get-Content -LiteralPath "$o.out" -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }; Get-Content -LiteralPath "$o.err" -ErrorAction SilentlyContinue | ForEach-Object { ''PROBEERR '' + $_ }; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Select-String -LiteralPath $l -Pattern ''present kit:|Present #[0-9]+: |PresentGpu totals'' | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD-MISSING '' + $l }') }
      )
      Checks  = @(
        # 探针：三项都过，10 位一项的屏上取点经 10 位缩 8 位的换算核对（±4）。
        @{ Id = 'result'; From = 'window'; Kind = 'match'; Pattern = '^PROBE RESULT pass=[1-9][0-9]* fail=0 exit=0 ' }
        @{ Id = 'exit'; From = 'window'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'frames'; From = 'window'; Kind = 'match'; Pattern = '^PROBE TEST window_frames +PASS' }
        # 用户态：拷贝程序三个变体建好，第 2 版登记带转换流的长度；BitBlt 模型的帧选 GPU 交帧。
        @{ Id = 'umd.log'; From = 'window'; Kind = 'absent'; Pattern = '^UMD-MISSING ' }
        @{ Id = 'umd.ready'; From = 'window'; Kind = 'match'; Pattern = '^UMD .*present kit: ready .* variants=3 ' }
        @{ Id = 'umd.registered'; From = 'window'; Kind = 'match'; Pattern = '^UMD .*present kit: registered with context=\S+ device=\S+ version=2 .* conv=[0-9a-f]+/[1-9][0-9]* ' }
        @{ Id = 'umd.route'; From = 'window'; Kind = 'match'; Pattern = '^UMD .*Present #[0-9]+: .* path=gpu_copy_present_cb ' }
        # 内核：10 位源配 8 位目的走转换模板，没有拒绝行。
        @{ Id = 'conv'; From = 'window:klog'; Kind = 'match'; Pattern = 'disp\.pblt: copy #[0-9]+ ok .* \(10-bit conversion\) ' }
        @{ Id = 'noreject'; From = 'window:klog'; Kind = 'absent'; Pattern = 'disp.pblt: reject ' }
        @{ Id = 'totals'; From = 'window'; Kind = 'info'; Pattern = '^UMD .*PresentGpu totals ' }
        @{ Id = 'klog'; From = 'window:klog'; Kind = 'klog-clean' }
      )
    }
    # disp.blt 判空上下文（GDI）的 Blt/填充呈现走 CPU 拷贝：Present 上布局、段与矩形合格后把 'DBLT' 记录写进私有数据，
    # 像素由随后的空提交按序用 CPU 写完（RkgDispBltExecute：源按物理地址读、目的经系统内存一侧的映射写）。GPU 拷贝那一支
    # （rgb10-conv）要求应用在自己的队列上登记过拷贝模板，GDI 没有队列，两条路不在一片里。
    # 这一片第 3 版：负载换成"一次设备加载"，不再对桌面 DC 填充。第 2 版交 300 次整屏填充，内核日志里
    # 一行 blt/fill 都没有（包 30.26.1213.1544 的证据 D3D-PRES-BLT/disp-blt/fill-klog.txt 里没有 ddi: Present、
    # 没有 (null)、没有 disp.blt: exec，只有 alloc/describe 一类）。原因：合成器在位时窗口与桌面的 GDI 绘制
    # 落进 win32k 的重定向位图，再由 dwm 自己用 GPU 交帧，系统不为它发置了 Flags.Blt / Flags.ColorFill 的
    # Present（本模块的入口是 driver/ddi_disp.c 的 RkgDxgkPresentStub 上这两位置位）。空（GDI）上下文的位块/填充
    # 呈现只在系统把主表面交给 win32k 的那一段出现：每次设备加载建一次空上下文并重建桌面，开机与重启 GPU
    # 设备各一次（开发板实测：开机 3 笔 blt、0 笔 fill，见 blt-present/testing.md 的 2026-10-21 记录；
    # 开机与重启设备各有一整段
    # 'ddi: Present (blt/fill) … (null) -> STATUS_SUCCESS (copy in the null submission)' 与 'disp.blt: exec #1'）。
    # 所以这一片的负载就是整板重启一次，判的是这次开机的那一段。
    # 判 ①～④ 与"记录执行"：① 'qai: segments:'（这一次不加内存段，仍是一条光圈段）；② 'pg own: driver-managed
    # block … mapped once, cached'（第一笔执行时把自留区建一次）；③ 'disp.blt: the destination …'（走的哪条
    # 支路：这一次的目的表面仍归 VidMm，应走回退那一支并写出原因）；④ 'disp.blt: exec … -> STATUS_SUCCESS' 且目的
    # 抽样非零（回退支路照旧出像素）。整屏全黑的开机画面实测过 0/64，所以目的抽样只要求至少一个非零点，
    # 不按 64/64 判。
    # 这些行都按开机以来限频：exec 只写第 1～8 次与每第 256 次（RKG_DISP_BLT_LOG_FIRST / _LOG_EVERY），
    # 'pg own'、'the destination'、'the source of the system memory side' 三行每次驱动加载只写一次 ——
    # 只有一次新的设备加载才把它们全部写出来，所以不能靠"再跑一遍填充"取到。
    # 判据一律写 After = 'KLOGR boot: '：只判这次开机的那一段，重启之前留下的行不算（开机边界不在窗口里
    # 时判 FAIL，正好说明这次没有真的重启）。
    @{
      Name    = 'disp-blt'
      # 整板重启到 Windows 回来约 180 s（含 reboot-wait 与 60 s 服务等待，同 clone-oversize 的实测），
      # 另加一次这次开机的内核日志取回（约 76 s）。
      Seconds = 300
      Why     = 'platform constraint: the CPU blt/fill presents of this driver only happen while the system rebuilds the desktop on a device load (while the compositor owns the primary every GDI fill is composed by it), so the slice reboots the board once and judges that boot; about 180 s with reboot-wait and the 60 s service wait (as measured for clone-oversize) plus one kernel log fetch (about 76 s for 48 MB); budget 300 s'
      Steps   = @(
        @{ Name = 'boot'; Action = 'reboot' }
      )
      Checks  = @(
        # ① 段：这一次没加内存段，仍是一条光圈段（每次设备启动一行）
        @{ Id = 'segs'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'qai: segments: vop_mmu ready, one aperture segment base 0x[0-9a-f]+ ' }
        # 进到这条路：空上下文上的 Blt/ColorFill 被接受（不是被拒，也不是 GPU 拷贝那一支）
        @{ Id = 'enter'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'ddi: Present #\d+ \(blt/fill\) context \S+ \(null\) flags 0x[0-9a-f]+ .*-> STATUS_SUCCESS \(copy in the null submission\)' }
        # 私有数据里的位块/填充记录被执行（既不是被拒，也不是没执行）。认执行函数（dispout_blt.c）自己写的那一行：空上下文
        # 提交与硬件队列两条路都经它，成功写 '-> STATUS_SUCCESS'、失败写 '-> 0x<状态> (<原因>)'。空上下文提交那一行
        # 'ddi: null submit … retired in order' 只在 HwSch 0 的路上有且按次抽样，缺省 HwSch 1 时没有。
        @{ Id = 'record'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'disp\.blt: exec #\d+ fence \d+ kind (blt|fill) .* -> STATUS_SUCCESS$' }
        # ② 驱动自留区建起来一次
        @{ Id = 'own'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'pg own: driver-managed block of \d+ bytes \(\d+ page\(s\)\) mapped once, cached' }
        # ③ 这一笔走的哪条支路：'是自留区' 或 '不是自留区、退回自建 MDL' 两种之一
        @{ Id = 'branch'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'disp\.blt: the destination (is not in the driver-managed block|of the system memory side is written in the driver-managed block )' }
        # ④ CPU 拷贝/填充执行成功，且写了像素
        @{ Id = 'exec'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'disp\.blt: exec #\d+ fence \d+ kind (blt|fill) .* bytes [1-9][0-9]* .* -> STATUS_SUCCESS' }
        # ④ 目的抽样：至少一个非零点
        @{ Id = 'pixels'; From = 'boot:klog'; Kind = 'match'; After = 'KLOGR boot: '
          Pattern = 'disp\.blt: exec #\d+ .* sample src \d+/64 dst [1-9][0-9]*/64 ' }
        # 目的侧借 MDL_PAGES_LOCKED 的残余风险说明（每次驱动加载一行），本片已知风险，只记不判
        @{ Id = 'risk'; From = 'boot:klog'; Kind = 'info'; After = 'KLOGR boot: '
          Pattern = 'disp\.blt: the source of the system memory side is read by physical address' }
        # 被拒的位块/填充呈现只记录（'enter' 已经要求一笔成功）
        @{ Id = 'reject'; From = 'boot:klog'; Kind = 'info'; After = 'KLOGR boot: '
          Pattern = 'ddi: Present #\d+ \(blt/fill\) context \S+ \(null\) .*-> 0x' }
        @{ Id = 'notdr'; From = 'boot:klog'; Kind = 'absent'; After = 'KLOGR boot: '
          Pattern = 'tdr: ResetFromTimeout' }
      )
    }
  )
}
