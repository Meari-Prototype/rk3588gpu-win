# 三维平铺资源的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-ADV-TIL3D:all'（arm64）或 'D12-ADV-TIL3D:all-arch'（x64 与 x86）。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 按这个个数核对每个适配器一行的能力读数。测试的条数不写死：以探针自己的 RESULT 行为准。
# 探针的能力行每个字段一行（test=adv_caps … field=<名> … value=<值>）。
# 期望的层级由驱动日志推出：1006 的回答行 'TiledResourcesTier=<回答> (judged <判定>, RK_D3D12_TILED_TIER=unset)'
# 是 K 级、每组取值写第一次（docs\d3d12\loading\caps\reference.md），判据从那一行取判定值，核对探针读到的层级与它相等。
# 不设任何环境变量：D3D12 缺省打开、功能级缺省 11_0。RK_D3D12_TILED_TIER=3（开关只向下截断）那一次不再上板，由主机
# 单测覆盖：d3d12_caps_test 的开关 "3" 回 1、d3d12_reserved_test 的开关 "3" 时三维保留资源仍拒绝（同目录 testing.md）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-ADV-TIL3D'
  Title   = 'd3d12probe -adv: the tiled resources tier equals the tier the driver judged'
  Minutes = 2
  # 离屏渲染，不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'all'
      Minutes = 1
      # 没有本切片的实测：按 20261205-1103 里同样在两个适配器上各建一台设备、取驱动日志的 arm64 一步（-rtp 在层级 0
      # 下只跑能力项）21 秒估计，-adv 多几项建资源。
      Seconds = 40
      Steps   = @(
        # 超时沿用改前的 230 秒：这一步还没有上板实测的用时。
        @{ Name = 'adv'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'; Args = @('-adv')
          TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'adv-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        @{ Name = 'judged'; From = 'adv-{arch}-umd12'
          Pattern = 'pfnGetCaps: Type=1006 TiledResourcesTier=(?<answer>\d+) \(judged (?<judged>\d+), RK_D3D12_TILED_TIER=unset\)' }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 探针读到的平铺层级等于驱动的判定值：每个适配器各一行。
        @{ Id = '{arch}.tier'; ForEach = 'judged'; From = 'adv-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=adv_caps .*field=TiledResourcesTier .*value={judged}( |$)' }
        # 驱动的回答等于它的判定（开关没有设，不截断）。
        @{ Id = '{arch}.answer'; ForEach = 'judged'; Kind = 'value'; Value = '{answer}'; Equals = '{judged}' }
        # 判定不低于 1：d3d12_caps_test 以开发板实测的 Mali-G610 硬件事实判定为 1（同目录 testing.md 的单测表）。
        @{ Id = '{arch}.judged'; ForEach = 'judged'; Kind = 'value'; Value = '{judged}'; Min = 1 }
        # 三维平铺为假：层级 3 才有三维平铺，本驱动不报层级 3。
        @{ Id = '{arch}.til3d'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=adv_caps .*field=SRVOnlyTiledResourceTier3 .*value=0( |$)' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'adv-{arch}:klog'; Kind = 'klog-clean' }
        # 三维保留资源的建立只记录：运行时在层级小于 3 时通常先拒。
        @{ Id = '{arch}.reserved3d'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'info'; Pattern = 'adv_til3d_reserved' }
        # 来源是用户态驱动日志：能力 1006 的回答行，只记录。
        @{ Id = '{arch}.caps1006'; ForEach = 'arch'; From = 'adv-{arch}-umd12'; Kind = 'info'; Pattern = 'pfnGetCaps: Type=1006 ' }
        @{ Id = '{arch}.count'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # x64 与 x86：两个仿真架构各装自己那一份用户态驱动，判据与 all 相同。
    @{
      Name    = 'all-arch'
      Minutes = 1
      # 没有本切片的实测：按 20261205-1103 里 x64、x86 的同类一步（-rtp 在层级 0 下只跑能力项）23、24 秒估计。
      Seconds = 60
      Steps   = @(
        # 超时沿用改前的 230 秒：这一步还没有上板实测的用时。
        @{ Name = 'adv'; Session = 'service'; PerArch = $true; Arches = @('x64', 'x86'); Exe = '{probe}\d3d12probe.exe'; Args = @('-adv')
          TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'adv-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        @{ Name = 'judged'; From = 'adv-{arch}-umd12'
          Pattern = 'pfnGetCaps: Type=1006 TiledResourcesTier=(?<answer>\d+) \(judged (?<judged>\d+), RK_D3D12_TILED_TIER=unset\)' }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.tier'; ForEach = 'judged'; From = 'adv-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=adv_caps .*field=TiledResourcesTier .*value={judged}( |$)' }
        @{ Id = '{arch}.answer'; ForEach = 'judged'; Kind = 'value'; Value = '{answer}'; Equals = '{judged}' }
        @{ Id = '{arch}.judged'; ForEach = 'judged'; Kind = 'value'; Value = '{judged}'; Min = 1 }
        @{ Id = '{arch}.til3d'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=adv_caps .*field=SRVOnlyTiledResourceTier3 .*value=0( |$)' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'adv-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.reserved3d'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'info'; Pattern = 'adv_til3d_reserved' }
        @{ Id = '{arch}.caps1006'; ForEach = 'arch'; From = 'adv-{arch}-umd12'; Kind = 'info'; Pattern = 'pfnGetCaps: Type=1006 ' }
        @{ Id = '{arch}.count'; ForEach = 'arch'; From = 'adv-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
