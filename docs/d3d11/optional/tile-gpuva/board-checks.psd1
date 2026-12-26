# 平铺资源 GPU 地址更新的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板切片”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 两个切片都离屏运行：kmtsmoke 与 fl11probe 只建离屏分配并读回，不建窗口，屏幕上不画任何内容。两片都不写开关、不重启。
# cb-path：回调路。fl11probe -tile 的平铺资源子测试经 D3D 运行时的 UpdateTileMappings / CopyTileMappings 落到用户态
#   驱动，驱动经运行时设备回调 pfnUpdateGpuVirtualAddressCb 更新页表（d3d10umd 用回调传输 pan_wddm_xport_d3dddi.c）。
#   回调成功时不写行；回调为空、回错、被拒时 mesa_loge 写一行原因（探针进程的标准错误，运行器收进程序输出），随后退回
#   立即映射。所以判据是改页表的六项 PASS，且没有页表更新失败、拒绝与退路的行。平铺档为 0 时整组 SKIP，六项缺席即不通过。
# hwsch-mixed：混合路。开关 HwSch 缺省为 1（驱动报告支持、启动时询问系统），是否启用由系统定，所以不写开关、从开发板的
#   当前状态运行：kmtsmoke -UpdateVa 读 WDDM_2_7_CAPS，系统打开了硬件调度时上下文带 HwQueueSupported、建硬件队列，提交与
#   信号仍用 D3DKMTSubmitCommand 与 D3DKMTSignalSynchronizationObjectFromGpu、等待用监视栅栏（testing.md 已知限制的
#   “混合路径”）。前提是 chain_path 行读到 HwSchEnabled=1；读不到（系统没有打开，或板上把 HwSch 写成 0）时整片判 INVALID，
#   不判 FAIL。读到 HwSchEnabled=1 却走 path=software 是真实的不通过。
@{
  Schema  = 2
  Module  = 'D11-OPT-TGVA'
  Title   = 'Tiled resource GPU VA updates: the runtime callback path under fl11probe -tile, and kmtsmoke -UpdateVa on the mixed path when hardware scheduling is on'
  Minutes = 3
  Visible = 'none'
  Paths   = @(
    'tools/kmtsmoke.c'
    'mesa/tests/fl11probe/'
    'src/panfrost/lib/kmod/pan_wddm_kmod.c'
    'src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c'
    'src/panfrost/lib/kmod/pan_wddm_xport_kmt.c'
    'src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'cb-path'
      Seconds = 120
      Why     = 'estimated, not yet measured on the board: fl11probe -tile runs once per staged probe architecture, about 25 to 35 s each with device creation, the WARP reference device and the kernel log'
      Steps   = @(
        @{ Name = 'tile'; Session = 'service'; PerArch = $true; Exe = '{probe}\fl11probe.exe'; Args = @('-tile', '-fl', '11_1')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'tile-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'tile-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 经 UpdateTileMappings / CopyTileMappings 改页表的六项。
        @{ Id = '{arch}.mapping'; ForEach = 'arch'; From = 'tile-{arch}'; Kind = 'match'; Count = 6
          Pattern = '^TEST tile_(map_tex2d|map_buf|copy_tiles|copy_mappings|alias|resize) +PASS' }
        # 回调路没有失败、拒绝与立即映射退路。
        @{ Id = '{arch}.callback'; ForEach = 'arch'; From = 'tile-{arch}'; Kind = 'absent'
          Pattern = '(pan_wddm_kmod: (page table update|immediate GPU VA map in the page table|immediate NoAccess unmap in the page table|D3DKMTMakeResident failed in the page table|transport has no page table update entry)|pan_wddm_xport_d3dddi: page table update refused)' }
        # 其余各项（tile_caps、tile_mips、tile_msaa4x、tile_rt_uav、tile_barrier）的结果只记录。
        @{ Id = '{arch}.items'; ForEach = 'arch'; From = 'tile-{arch}'; Kind = 'info'; Pattern = '^TEST tile_\S+\s+(PASS|SKIP)' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'tile-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    @{
      Name    = 'hwsch-mixed'
      Seconds = 45
      Steps   = @(
        # 前提 hwsch：chain_path 行报 HwSchEnabled=1。板上一批里不变，写 Carry。
        @{ Name = 'kmt'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-UpdateVa'); TimeoutSec = 120; KernelLog = $true
          Capture = @{ Name = 'hwsch'; Pattern = 'step=chain_path path=\S+ caps_ok=1 HwSchSupported=1 HwSchEnabled=(?<value>1) '
            Premise = 'Hardware scheduling is on for this adapter: the WDDM_2_7_CAPS query of kmtsmoke reports HwSchEnabled=1 (Parameters\HwSch is absent or 1 and the system enabled it).'; Carry = $true } }
      )
      Checks  = @(
        # 走到了混合路：上下文带 HwQueueSupported 并建了硬件队列。
        @{ Id = 'path'; From = 'kmt'; Kind = 'match'; Pattern = 'step=chain_path path=hwqueue caps_ok=1 HwSchSupported=1 HwSchEnabled=1 ' }
        @{ Id = 'result'; From = 'kmt'; Kind = 'match'; Pattern = '^RESULT PASS mode=updateva fails=0$' }
        @{ Id = 'items'; From = 'kmt'; Kind = 'match'; Count = 6; Pattern = '^TEST updva_(map|rows|repeat|unmap|copy|fence) PASS ' }
        @{ Id = 'klog'; From = 'kmt:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
