# GLOn12 与 Dozen 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”一节。
# 切片从驱动包根运行 tools\board\compat-pack.ps1 的 vk 与 gl 两项。这个脚本进包根（tools\build.ps1 的出包脚本
# 名单里有它），自己按包名定位兼容包、找探针、判读并写 RESULT 行；切片只判它写出的行与它带的读数。
# vk 一项运行包根 vulkan\ 的 vkmini 一次，判加载器给出的第一台设备是 PanVK（同适配器的 Dozen 按 LUID 只能排在它之后）；
# rk_d3d12 字段写这一步进程里 RK_D3D12 是否设了。
# 两步的差别只有 RK_D3D12：不设时 D3D12 关闭，兼容包不为 Vulkan 列 Dozen；设为 1 时列出本适配器的 Dozen，
# 判它排在 PanVK 之后。两步都不写注册表开关、不重启设备。
# gl 一项在包根的 vulkan\ 里运行 wgltri（GL 的两个 DLL 在那里按 app-local 解析），取末行 RESULT 的 renderer：
# 含 zink 为通过；含 D3D12 为失败，即兼容包的 GLOn12 盖过了原生 ICD。它建 256×256 的隐藏窗口，屏幕上没有画面。
# -GlInProcess 让 gl 一项在切片这一步自己的控制台会话里直接运行 wgltri，不经会话 1 的 x8-run1.ps1：那一份不在
# 驱动包里，解包的人也不会去拷。所以这一步要控制台会话（Session = 'console'），与 x8-run1.ps1 转过去的会话相同。
# 兼容包没装时三项都记 skip，整片 SKIP 并写明原因：没有它就没有 Dozen 与 GLOn12 可判，不是本项目的驱动出错。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-LAYR-GLVK'
  Title   = 'GLOn12 and Dozen: the Vulkan loader lists PanVK before Dozen, and the WGL renderer is zink rather than GLOn12'
  Minutes = 3
  Visible = 'none'
  Paths   = @(
    'mesa/tests/vkmini/'
    'mesa/tests/wgltri/'
    'tools/board/compat-pack.ps1'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # vk-gl：两步，五项判据。
    #   pack（RK_D3D12 不设）：compat-pack.ps1 -Item vk,gl 的三行结果。
    #     1. vk 一项 pass，且第一台设备的 driverName 是 panvk（order=panvk-first）、rk_d3d12=unset。
    #     2. gl 一项 pass，renderer 含 zink（不含 D3D12），wgltri 自报 pass=5 fail=0 exit=0。
    #     3. 两项都跑了、没有跳过：末行 RESULT summary items=2 pass=2 skip=0 fail=0 exit=0。
    #   packd12（RK_D3D12=1）：compat-pack.ps1 -Item vk 一次。
    #     4. 同样 pass 且 order=panvk-first，rk_d3d12=set。
    #     5. 加载器为这个适配器列了 Dozen（dozen 与 dozen_same_adapter 都不为 0）：加载器按 LUID 排同一适配器上
    #        的各驱动，PanVK 在第一位即 Dozen 只能排在它之后。加载器不列 Dozen 时第 5 条记 SKIP 并写出读到的设备数，
    #        不判 FAIL（testing.md 的“判读”）。
    # 用时按 compat-pack.ps1 跑 vkmini 两次（各数秒）、wgltri 一次（最长 60 秒）与两次 pwsh 启动估，预算 90 秒。
    @{
      Name    = 'vk-gl'
      Seconds = 90
      Why     = 'compat-pack.ps1 runs vkmini twice (a few seconds each) and wgltri once (its own -t 60000 watchdog), and the slice starts pwsh twice; not measured on the board as a whole yet, budget 90 s'
      SkipWhen = @(
        @{ Id = 'nopkg'; From = 'pack'; Present = @('(?m)^RESULT (vk|gl) skip '); Absent = @('(?m)^RESULT (vk|gl) pass ')
          Text = 'the compat package Microsoft.D3DMappingLayers is not installed, so there is no Dozen or GLOn12 layer to judge; install it and run this slice again'
          Quote = '(?m)^COMPAT (vk|gl) package ' }
      )
      Steps   = @(
        @{ Name = 'pack'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\compat-pack.ps1', '-Item', 'vk,gl', '-GlInProcess')
          TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'packd12'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\compat-pack.ps1', '-Item', 'vk')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks  = @(
        # ---- 缺省状态（RK_D3D12 不设）：第一台设备是 PanVK，GL 渲染器是 zink ----
        @{ Id = 'vk.result'; From = 'pack'; Kind = 'match'
          Pattern = '^RESULT vk pass devices=[1-9][0-9]* .*driver=panvk dozen=[0-9]+ dozen_same_adapter=[0-9]+ order=panvk-first rk_d3d12=unset ' }
        @{ Id = 'vk.package'; From = 'pack'; Kind = 'info'; Pattern = '^COMPAT vk (package|vulkan-1\.dll) version=' }
        @{ Id = 'vk.run'; From = 'pack'; Kind = 'info'; Pattern = '^COMPAT vk run args=' }
        @{ Id = 'gl.result'; From = 'pack'; Kind = 'match'; Pattern = '^RESULT gl pass renderer="[^"]*zink' }
        # wgltri.c 文件头：5 项全对为 PASS，末行末段写 renderer="<GL_RENDERER>"。
        @{ Id = 'gl.count'; From = 'pack'; Kind = 'match'; Pattern = '^RESULT gl pass renderer="[^"]*" result="pass=5 fail=0 exit=0"' }
        @{ Id = 'gl.run'; From = 'pack'; Kind = 'info'; Pattern = '^COMPAT gl in-process name=compat-pack-gl exit=' }
        @{ Id = 'summary'; From = 'pack'; Kind = 'match'; Pattern = '^RESULT summary items=2 pass=2 skip=0 fail=0 exit=0$'
          SkipWhen = @{ From = 'pack'; Present = @('(?m)^RESULT (vk|gl) fail ')
            Text = 'one of the two items failed, which the item line itself reports; this line only counts them' } }
        @{ Id = 'klog'; From = 'pack:klog'; Kind = 'klog-clean' }
        # ---- RK_D3D12=1：Dozen 列出本适配器，且排在 PanVK 之后 ----
        @{ Id = 'vkd12.result'; From = 'packd12'; Kind = 'match'
          Pattern = '^RESULT vk pass devices=[1-9][0-9]* .*order=panvk-first rk_d3d12=set' }
        @{ Id = 'vkd12.dozen'; From = 'packd12'; Kind = 'match'
          Pattern = '^RESULT vk pass .* dozen=[1-9][0-9]* dozen_same_adapter=[1-9][0-9]* .*rk_d3d12=set'
          SkipWhen = @{ From = 'packd12'; Present = @('(?m)^RESULT vk pass .* dozen=0 dozen_same_adapter=0 ')
            Text = 'the loader lists no Dozen device for this adapter, so there is no order to judge'
            Quote = '(?m)^COMPAT vk run ' } }
        @{ Id = 'vkd12.devices'; From = 'packd12'; Kind = 'info'; Pattern = '^(COMPAT vk|RESULT vk) ' }
        @{ Id = 'vkd12.summary'; From = 'packd12'; Kind = 'match'; Pattern = '^RESULT summary items=1 pass=1 skip=0 fail=0 exit=0$'
          SkipWhen = @{ From = 'packd12'; Present = @('(?m)^RESULT vk fail ')
            Text = 'the item failed, which its own line reports; this line only counts it' } }
        @{ Id = 'vkd12.klog'; From = 'packd12:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
