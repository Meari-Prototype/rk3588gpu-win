# DXGI 函数表的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：引用写 'D12-PRES-DXGI:entries'。
# 本模块的入口只由运行时调用，探针不能直接调：切片在控制台会话里运行一次 d3d12probe -present（建交换链、呈现、
# 改尺寸、建拆循环），取这个进程的用户态驱动日志（运行器给引用 -umd12 的步骤设 RK_D3D12_VERBOSE=1），按 design.md
# “日志”一节的行核对运行时调了哪几项、交来什么取值。运行时不调用的项日志里没有那一行，只记录，不判失败；判失败的只有
# 回调失败行与取值越界行。-present 的子测试判定归图形探针（D12-TEST-PGFX）：开着详细日志时 present_interval 的帧间隔
# 会超出判据，这里只要求探针运行到末行。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-PRES-DXGI'
  Title   = 'DXGI function table on the board: which entries the D3D12 runtime calls during swap chain presents, and the values it passes'
  Minutes = 3
  # -present 的窗口：固定底色，每帧整清同一底色，在固定的一行画一个移动的方块；不闪烁（见 D12-TEST-PGFX 的探针画面）。
  Visible = 'slow'
  Screen  = 'A 256x256 dark grey window at (64,64) with a 32x32 green square moving along one row; the swap chain is rebuilt in four formats, resized and rebuilt fifty times, the colours stay the same.'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/d3d12/d3d12_present_area.c'
    'src/panfrost/d3d12/d3d12_dxgi.c'
    'src/panfrost/d3d12/d3d12_dxgi.h'
    'src/panfrost/d3d12/d3d12_present_rules.h'
  )
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (d3d12probe -present opens its window there)' }
  )
  Slices  = @(
    # testing.md“开发板判据”第 1～4 条。
    @{
      Name    = 'entries'
      Seconds = 240
      Why     = 'probe work: one d3d12probe -present run in the console session with the detailed user-mode driver log (nine subtests, about 400 presented frames and fifty swap chain create-destroy cycles; the detailed log slows each frame), plus the kernel log and the user-mode log read; not yet measured on the board'
      Steps   = @(
        # 本驱动的 D3D12 缺省报到 11_1；-present 要 11_0 以上才建交换链，等级截到 11_0 与图形探针的判据一致。
        @{ Name = 'present'; Session = 'console'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-present')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 220; KernelLog = $true }
      )
      Checks  = @(
        # ---- 第 1 条：探针运行到末行，建过交换链 ----
        @{ Id = 'present.result'; From = 'present'; Kind = 'match'; Pattern = '^RESULT pass=\d+ fail=\d+ exit=\d+' }
        @{ Id = 'present.create'; From = 'present'; Kind = 'match'; Pattern = '^TEST present_create +PASS' }
        @{ Id = 'present.tests'; From = 'present'; Kind = 'info'; Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        # ---- 第 2 条：十三项与八个不经过的入口，运行时调了哪几项（只记录） ----
        @{ Id = 'gamma'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnGetGammaCaps: ScaleAndOffsetSupported=' }
        @{ Id = 'duration'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnCheckPresentDurationSupport #\d+: VidPnSourceId=' }
        @{ Id = 'trim'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnTrimResidencySet: accepted, .*TrimFlags=0x' }
        @{ Id = 'mode'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnSetDisplayMode: resource \S+ is set for scanning: ' }
        @{ Id = 'priority'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnSetResourcePriority: resource \S+: hAllocation=0x[0-9a-fA-F]+ Priority=\d+' }
        @{ Id = 'residency'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnQueryResourceResidency: \d+ resource\(s\) queried: ' }
        @{ Id = 'offer'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnOfferResources1?: ' }
        # 收回：同步回调之前的一行与成功行都出现，才说明 pfnReclaimAllocationsCb 被调用且受理。
        @{ Id = 'reclaim.sync'; From = 'present-umd12'; Kind = 'info'
          Pattern = 'pfnReclaimResources1?: \d+ objects map to \d+ allocations, reclaimed synchronously through pfnReclaimAllocationsCb' }
        @{ Id = 'reclaim.done'; From = 'present-umd12'; Kind = 'info'
          Pattern = 'pfnReclaimResources1?: \d+ resource\(s\) reclaimed as their heaps through pfnReclaimAllocationsCb' }
        @{ Id = 'unrouted'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfn\w+: unsupported: hDevice=\S+, D3D12 presents through the command list pfnPresent' }
        @{ Id = 'mpo.caps'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnGetMultiplaneOverlayCaps: kernel max_planes=\d+ ' }
        @{ Id = 'mpo.zero'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnGetMultiplaneOverlay(Group)?Caps: reporting 0 planes: ' }
        @{ Id = 'mpo.group'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnGetMultiplaneOverlayGroupCaps: kernel overlay_caps=0x' }
        @{ Id = 'mpo.colorspace'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnCheckMultiplaneOverlayColorSpaceSupport: unsupported: ' }
        @{ Id = 'blt'; From = 'present-umd12'; Kind = 'info'; Pattern = 'pfnBlt: command list \S+: ' }
        # ---- 第 3 条：调用了的项，回调都受理、取值都在约定之内 ----
        @{ Id = 'mode.cb'; From = 'present-umd12'; Kind = 'absent'; Pattern = 'pfnSetDisplayMode: pfnSetDisplayModeCb failed: ' }
        @{ Id = 'priority.cb'; From = 'present-umd12'; Kind = 'absent'; Pattern = 'pfnSetResourcePriority: (pfnSetPriorityCb failed: |the runtime provides no pfnSetPriorityCb)' }
        @{ Id = 'residency.cb'; From = 'present-umd12'; Kind = 'absent'; Pattern = 'pfnQueryResourceResidency: pfnQueryResidencyCb failed on resource ' }
        @{ Id = 'residency.value'; From = 'present-umd12'; Kind = 'absent'; Pattern = 'which is not one of the three values' }
        @{ Id = 'offer.cb'; From = 'present-umd12'; Kind = 'absent'; Pattern = 'pfnOfferResources1?: pfnOfferAllocationsCb failed for ' }
        # WDDM 2.x 的 dxgkrnl 是否受理同步收回：回调表缺这一项、或回调失败，都是这一处的反证。
        @{ Id = 'reclaim.cb'; From = 'present-umd12'; Kind = 'absent'
          Pattern = 'pfnReclaimResources1?: (pfnReclaimAllocationsCb failed for |the runtime device callbacks \(pKTCallbacks\) have no pfnReclaimAllocationsCb)' }
        @{ Id = 'blt.backend'; From = 'present-umd12'; Kind = 'absent'; Pattern = 'pfnBlt: command list \S+: backend \S+ returned HRESULT' }
        # ---- 第 4 条：内核日志 ----
        @{ Id = 'present.klog'; From = 'present:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
