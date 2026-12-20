# 平铺资源层级 2 语义的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节：`-tile -tier2` 的 `tier2_*` 全 `SKIP` 或全 `PASS`、1006 回答行、内核日志无页错误与超时恢复。
# 改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 层级 2 各项的条数不写死：凡是名字以 tier2_ 开头的 TEST 行按驱动的判定值判，至少一行。
# 期望由驱动日志推出：1006 的回答行 'TiledResourcesTier=<回答> (judged <判定>, RK_D3D12_TILED_TIER=unset)' 是 K 级、
# 每组取值写第一次（docs\d3d12\loading\caps\reference.md）。判定小于 2 时 tier2_* 全部 SKIP reason=tier；不小于 2 时
# 全部 PASS。两支各由一个 Extract 选出（Min = 0，只有一支有项），依赖它的判据只在那一支上判。
# 不设任何环境变量：D3D12 缺省打开、功能级缺省 11_0。只运行 arm64：层级的判定按硬件事实做，与架构无关；仿真架构
# 的用户态驱动由 D12-ADV-TIL3D:all-arch 核对同一行 1006 的回答。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 1
  Module  = 'D12-TILE-TIER2'
  Title   = 'd3d12probe -tile -tier2: the tier 2 items follow the tier the driver judged'
  Minutes = 1
  # 离屏渲染，不出画面。
  Visible = 'none'
  # 开发板实测（两个 RK3588 适配器，判定为 1，按输出文件的写入时刻分步）：整片 42.4 秒，探针 22.7 秒、取回用户态
  # 驱动日志 8.9 秒、内核日志 9.7 秒。只有一步，没有可合并的调用；预算取实测加约一成。
  Seconds = 50
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Steps   = @(
    # -t 90000 是探针自己的看门狗（毫秒），取开发板实测探针用时 22.7 秒的约四倍；它比运行器的时限短，超时时探针
    # 先写出末行。TimeoutSec 140 比看门狗多留 50 秒给建设备与写日志。
    @{ Name = 'tier2'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
      Args = @('-tile', '-tier2', '-t', '90000'); TimeoutSec = 140; KernelLog = $true }
  )
  Extract = @(
    @{ Name = 'below2'; From = 'tier2-{arch}-umd12'; Min = 0
      Pattern = 'pfnGetCaps: Type=1006 TiledResourcesTier=\d+ \(judged (?<judged>[01]), RK_D3D12_TILED_TIER=unset\)' }
    @{ Name = 'atleast2'; From = 'tier2-{arch}-umd12'; Min = 0
      Pattern = 'pfnGetCaps: Type=1006 TiledResourcesTier=\d+ \(judged (?<judged>[2-9]), RK_D3D12_TILED_TIER=unset\)' }
  )
  Checks  = @(
    @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'tier2-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
    @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'tier2-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
    # 判定小于 2：层级 2 的各项全部跳过，原因是层级。
    @{ Id = '{arch}.skip.some'; ForEach = 'below2'; From = 'tier2-{arch}'; Kind = 'match'; Pattern = '^TEST tier2_[a-z0-9_]+ +SKIP .*reason=tier' }
    @{ Id = '{arch}.skip.all'; ForEach = 'below2'; From = 'tier2-{arch}'; Kind = 'absent'; Pattern = '^TEST tier2_[a-z0-9_]+ +(?! |SKIP .*reason=tier)' }
    # 判定不小于 2：层级 2 的各项全部通过。
    @{ Id = '{arch}.pass.some'; ForEach = 'atleast2'; From = 'tier2-{arch}'; Kind = 'match'; Pattern = '^TEST tier2_[a-z0-9_]+ +PASS' }
    @{ Id = '{arch}.pass.all'; ForEach = 'atleast2'; From = 'tier2-{arch}'; Kind = 'absent'; Pattern = '^TEST tier2_[a-z0-9_]+ +(?! |PASS\b)' }
    # 来源是用户态驱动日志：能力 1006 的回答行写出判定值、开关没有设、层级 1 满足，以及层级 2 没有满足的各项。
    @{ Id = '{arch}.judged'; ForEach = 'arch'; From = 'tier2-{arch}-umd12'; Kind = 'match'
      Pattern = 'pfnGetCaps: Type=1006 TiledResourcesTier=\d+ \(judged \d+, RK_D3D12_TILED_TIER=unset\): tier 1: met; tier 2: ' }
    @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'tier2-{arch}:klog'; Kind = 'klog-clean' }
    @{ Id = '{arch}.caps'; ForEach = 'arch'; From = 'tier2-{arch}'; Kind = 'info'; Pattern = 'test=tile_caps ' }
    @{ Id = '{arch}.count'; ForEach = 'arch'; From = 'tier2-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
  )
}
