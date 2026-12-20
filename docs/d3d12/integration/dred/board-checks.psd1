# DRED 与页错误信息的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”一节。
# 切片在设备未移除的时段运行 d3d12probe -hang -dry：-dry 把死循环换成 4096 次的有界循环，设备不进入移除状态，
# 桌面不黑屏；探针只在离屏缓冲上计算，不建窗口、不绘制屏幕内容。不写 Switches、不重启 GPU 设备：
# DRED 的设置由探针在建设备之前经 D3D12GetDebugInterface 打开，与驱动缺省状态无关。
# 进程设 RK_D3D12=1（探针说明 d3d12probe 一节的写法）与 RK_D3D12_VERBOSE=1（详细档对每次成功的立即写入写一行）。
# 页错误时的分配信息（GetPageFaultAllocationOutput 的分配、地址与历史）不由驱动交出（README 的“不负责”），
# 探针的 page_fault 一步也只打印、不计入，本片只记录那一行；要判它得给探针加一项，写在 testing.md 的“没补的项”。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-INTG-DRED'
  Title   = 'DRED in the default state: the settings the probe forces on, no breadcrumb data before the device is removed, and the readings of the three diagnostics'
  Minutes = 1
  Visible = 'none'
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/d3d12/d3d12_cmd_copy.c'
    'src/panfrost/d3d12/d3d12_cmd_area.c'
    'src/panfrost/d3d12/d3d12_cmd_panvk.c'
    'driver/ddi.c'
    'driver/hwq.c'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # dred-dry：默认状态下的 DRED。判四件事：
    #   1. 整组没有 FAIL 行，末行 RESULT 的 fail 与 exit 为 0（两个适配器各九步，末行 pass=18）；
    #   2. dred_settings 一步 PASS，面包屑与页错误都在建设备之前强制打开（探针的 DRED 判据都靠它）；
    #   3. 设备没有移除时 GetAutoBreadcrumbsOutput 回 DXGI_ERROR_NOT_CURRENTLY_AVAILABLE（0x887A0022），
    #      这是运行时的口径（探针 -dry 的判据，d3d12probe_hang.h 的 breadcrumbs 一步）：移除之前没有面包屑数据；
    #   4. 内核日志干净：这一组不派发死循环、不触发页错误，出现 E 级行或页错误与超时恢复事件即不通过。
    # existing_heaps、wbi_support、open_existing_heap、fence_wait、page_fault 五行与详细档驱动日志里的
    # pfnWriteBufferImmediate 行只记录：探针对这三项判 INFO，取值与电脑上的 WARP 读数对照用（testing.md 的“取证”一节）。
    @{
      Name    = 'dred-dry'
      # 未上板实测：两次建设备各九步，有界循环 4096 次，桌面运行的同一条命令在电脑上不到 5 秒。
      Seconds = 45
      Steps   = @(
        @{ Name = 'dry'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-hang', '-dry')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_VERBOSE = '1' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'dry'; Kind = 'probe-result' }
        @{ Id = 'count'; From = 'dry'; Kind = 'match'; Pattern = '^RESULT pass=18 fail=0 exit=0 ' }
        @{ Id = 'nofail'; From = 'dry'; Kind = 'absent'; Pattern = '^D12P-HANG a\d+ step=\S+ FAIL' }
        @{ Id = 'settings'; From = 'dry'; Kind = 'match'
          Pattern = '^D12P-HANG a\d+ step=dred_settings PASS hr=0x00000000 breadcrumbs=forced_on page_fault=forced_on' }
        @{ Id = 'not-removed'; From = 'dry'; Kind = 'match'
          Pattern = '^D12P-HANG a\d+ step=breadcrumbs PASS .*hr=0x887a0022 .*not_removed=1' }
        @{ Id = 'diagnostics'; From = 'dry'; Kind = 'info'
          Pattern = '^D12P-HANG a\d+ step=(existing_heaps|wbi_support|open_existing_heap|fence_wait) ' }
        @{ Id = 'page-fault'; From = 'dry'; Kind = 'info'; Pattern = '^D12P-HANG a\d+ step=page_fault ' }
        # 详细档驱动日志里运行时插入的立即写入行（格式与上一次的读数见 platform.md 的第 3 项：这一次的运行里
        # 一行都没有，运行时为什么没有插入仍没有依据）。有与没有都不判，只记录。
        @{ Id = 'wbi'; From = 'dry:d3d12umd'; Kind = 'info'
          Pattern = 'pfnWriteBufferImmediate: command list .*mode=[12] written' }
        @{ Id = 'klog'; From = 'dry:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
