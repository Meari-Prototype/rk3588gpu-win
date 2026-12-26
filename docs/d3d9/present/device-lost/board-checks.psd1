# 设备丢失与移除的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”与“没补的项”两节。
# 切片跑 d3d9probe -fs：全屏独占端到端，其中 fs_reset 与 fs_rebuild 是本模块的两条判据——失去焦点之后
# TestCooperativeLevel 回到可重建状态、ResetEx 成功，重建后的 Present 与读回都对，即运行时 Reset 重建主表面时
# 清掉可恢复的丢失（README 的“全屏失去焦点与运行时 Reset”与“状态机”）。
# -fs 会切整屏模式、最小化再还原，屏上出画面，所以要有人在场看屏并写 Screen；它不改注册表、不重启设备，
# 不写 Switches。
# 设备移除的一段（-removed 的 rm_removed、rm_calls）写成切片 removed-reset：在会话 1 后台起探针，随后运行器重启 GPU 设备，
# 再由 join 取回输出——移除由切片自己触发，不用在外部手动触发（理由与没走挂起注入的原因见 testing.md）。
# 探针在会话 1（console）跑：D3D9 的硬件设备在会话 0 里建不出（TEST runtime FAIL hr=0x8876086a，见 testing.md 的“会话”一节）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D9-PRES-LOST'
  Title   = 'D3D9 lost device and Reset: after the fullscreen device loses focus the runtime Reset rebuilds the primary surface and the lost state clears'
  Minutes = 2
  Visible = 'static'
  Screen  = 'The first display goes full screen and shows a solid mid grey 0x808080; it blanks once on each mode switch, on the minimize and on Reset, then comes back to the desktop at the original mode.'
  Paths   = @(
    'mesa/tests/d3d9probe/'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Lost.h'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp'
  )
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the fullscreen device and the mode switches happen there)' }
    @{ Fact = 'display.paths'; Min = 1; Text = 'the desktop is on a display, so the fullscreen device can take the screen over' }
  )
  # 前提：GPU 设备在位且没有问题。整批开始时先跑一次，不满足时本模块的切片不运行、判 INVALID，
  # 不提前叫人到场（-fs 要在场，前提没有全过之前不能开始）。
  Preflight = @{
    Steps  = @(
      @{ Name = 'device'; Action = 'pnp-check' }
    )
    Checks = @(
      @{ Id = 'device-ok'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
    )
  }
  Slices  = @(
    # lost-reset：一次 -fs 运行判四件事。
    #   1. 没有 FAIL 也没有 SKIP 项，末行 RESULT 的 fail 与 exit 为 0、mode=default：-fs 是缺省模式的一组，
    #      mode 一栏写出它（d3d9probe.c 的 g_mode_name）。
    #   2. fs_window PASS：WS_POPUP 全屏窗口与 CreateDeviceEx(HAL, fullscreen) 建成（没有窗口就没有后面的 Reset）。
    #   3. fs_reset PASS：最小化之后 TestCooperativeLevel 回到可重建状态、ResetEx 成功。这一项就是可恢复丢失的恢复路径。
    #   4. fs_rebuild PASS：重建后的 Present、尺寸与读回都对，丢失确实清掉了。
    # 两次整屏变化之间探针自己等 3 秒（d3d9probe.c 的 FS_SWITCH_MS，含最小化与还原、Reset 前后），一共六处
    # 等 3 秒，加上建设备与四次换模式，预计 30 秒；预算 60 秒。
    @{
      Name    = 'lost-reset'
      Seconds = 60
      Steps   = @(
        @{ Name = 'fs'; Session = 'console'; Exe = '{pkg}\d3d9probe.exe'; Args = @('-fs'); TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        # d3d9probe 的结果行是 RESULT pass=<p> fail=<f> exit=<码> mode=<名> adapters=<n>，没有 skip= 字段，
        # probe-result 判法不适用，按行判。
        @{ Id = 'result'; From = 'fs'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 exit=0 mode=default adapters=[1-9]' }
        @{ Id = 'nofail'; From = 'fs'; Kind = 'absent'; Pattern = '^TEST \S+ +FAIL' }
        @{ Id = 'noskip'; From = 'fs'; Kind = 'absent'; Pattern = '^TEST \S+ +SKIP' }
        @{ Id = 'window'; From = 'fs'; Kind = 'match'; Pattern = '^TEST fs_window +PASS' }
        @{ Id = 'reset'; From = 'fs'; Kind = 'match'; Pattern = '^TEST fs_reset +PASS' }
        @{ Id = 'rebuild'; From = 'fs'; Kind = 'match'; Pattern = '^TEST fs_rebuild +PASS' }
        # 失去焦点时观察到的返回码、两次换模式与 Gamma 的读数只记录（判据见 testing.md 的“判”一节的两项）。
        @{ Id = 'readings'; From = 'fs'; Kind = 'info'; Pattern = '^(TEST |\s*fs: )' }
        @{ Id = 'klog'; From = 'fs:klog'; Kind = 'klog-clean' }
      )
    }

    # removed-reset：设备移除一段（d3d9probe -removed）自己触发一次移除，不用在外部手动触发。
    #   步骤：在会话 1 后台起 -removed（隐藏焦点窗口、不显示画面，等 -rmwait 30 秒的移除窗口），随后运行器在会话 0
    #   重启 GPU 设备（pnputil /restart-device，与别的切片的 restart-gpu 步骤同一判法），再 join 后台进程取回它的输出。
    #   会话必须是 console（会话 1）：D3D9 的硬件设备只在已登录的控制台会话里取得到物理适配器，会话 0 里 d3d9probe 的
    #   TEST runtime 直接 FAIL hr=0x8876086a（D3DERR_NOTAVAILABLE），后面每一项都 SKIP，移除那一段根本没跑到
    #   （板上实测，testing.md 的“会话”一节）。所以只有 restart（纯 PnP）留在会话 0。
    #   判据：确实是移除之后被问到的——rm_alive PASS（等移除期间离屏操作与 CheckDeviceState 都正常）、
    #   rm_removed PASS（带 D3DGETDATA_FLUSH 的 GetData 或 CheckDeviceState 回设备已走一类码）、rm_calls PASS
    #   （移除后逐项调设备入口都回移除类码、进程不崩不挂）；末行 RESULT 的 fail 与 exit 为 0。
    #   这个切片不出画面（-removed 不调交到可见窗口的 Present），所以不写 Screen、不标 Attended；挪进会话 1 之后它有
    #   一个隐藏的焦点窗口（最多 -rmwait 那 30 秒），退出了就没了，不等同于 -fs 的整屏切换。
    #   用时按重启设备约 15 秒、探针等移除最多 30 秒与退出估，预算 150 秒。
    @{
      Name    = 'removed-reset'
      Seconds = 150
      Why     = 'diagnostic: the probe waits up to -rmwait 30000 for the removal while the runner restarts the GPU device (pnputil /restart-device, about 15 s), then the probe prints the return code of each entry; not measured on the board as a whole yet, budget 150 s'
      Steps   = @(
        @{ Name = 'probe'; Session = 'console'; Background = $true; Exe = '{pkg}\d3d9probe.exe'
          Args = @('-removed', '-rmwait', '30000'); TimeoutSec = 120 }
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'join'; Action = 'join'; Target = 'probe'; TimeoutSec = 120 }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'probe'; Kind = 'match'; Pattern = '^RESULT pass=[1-9][0-9]* fail=0 exit=0 mode=default adapters=[1-9]' }
        @{ Id = 'alive'; From = 'probe'; Kind = 'match'; Pattern = '^TEST rm_alive +PASS' }
        @{ Id = 'removed'; From = 'probe'; Kind = 'match'; Pattern = '^TEST rm_removed +PASS' }
        @{ Id = 'calls'; From = 'probe'; Kind = 'match'; Pattern = '^TEST rm_calls +PASS' }
        # 移除之后逐个入口的返回码与判读只记录（“判”一节的两项之外都不判）。
        @{ Id = 'readings'; From = 'probe'; Kind = 'info'; Pattern = '^(TEST |\s*removed: )' }
      )
    }
  )
}
