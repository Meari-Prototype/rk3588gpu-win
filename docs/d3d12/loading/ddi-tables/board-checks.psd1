# 函数表与未实现项的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节。
# 按切片组织：引用写 'D12-LOAD-DDI:fill'。
# 两步都在服务会话里运行 d3d12probe -device（建设备、查能力、建拆循环），不开窗口；运行器给引用 -umd12 的步骤设
# RK_D3D12_VERBOSE=1，取这个进程的用户态驱动日志。device 一步走缺省等级，建拆 50 次（-device 的缺省），桩的计数在
# CloseAdapter 的汇总行里；generic 一步走通用级加只计算，建拆 1 次，运行时在这一路查格式支持并要第 27 号表。
# 运行时调不调某一项、交来的取值是多少只记录，不判失败；判失败的只有拒绝行。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-LOAD-DDI'
  Title   = 'DDI tables on the board: fill order, the node map and format support answers, the rejection lines and the stub counts'
  Minutes = 3
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/d3d12/d3d12_ddi_tables.c'
    'src/panfrost/d3d12/d3d12_ddi_tables.h'
    'src/panfrost/d3d12/d3d12_ddi_stubs.cpp'
    'src/panfrost/d3d12/d3d12_ddi_stubs.h'
    'src/panfrost/d3d12/gen_ddi_members.py'
  )
  Slices  = @(
    # testing.md“开发板上的检查”的节点映射、格式支持、填表、表类型被拒、占位槽位与桩的调用次数几行。
    @{
      Name    = 'fill'
      Seconds = 150
      Why     = 'probe work: two d3d12probe -device runs with the detailed user-mode driver log (fifty create-destroy cycles at the default level, one on the generic compute-only path) and one kernel log read; not yet measured on the board'
      Steps   = @(
        @{ Name = 'device'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-device')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'generic'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-device', '-loop', '1')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = 'generic'; RK_D3D12_COMPUTE_ONLY = '1' }; TimeoutSec = 120 }
      )
      Checks  = @(
        @{ Id = 'device.result'; From = 'device'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'generic.result'; From = 'generic'; Kind = 'info'; Pattern = '^RESULT ' }
        # ---- 填表：运行时按表类型各填一次；表类型、大小与表号都没有被拒 ----
        @{ Id = 'device.filled'; From = 'device-umd12'; Kind = 'match'; Pattern = 'pfnFillDDITable: filled .* table, TableType=\d+ TableSize=\d+ TableNum=\d+' }
        @{ Id = 'generic.filled'; From = 'generic-umd12'; Kind = 'info'; Pattern = 'pfnFillDDITable: (filled extended features 0096 table, TableType=27 |.*unknown table type)' }
        @{ Id = 'device.fillreject'; From = 'device-umd12'; Kind = 'absent'
          Pattern = 'pfnFillDDITable: (invalid size:|invalid argument: pTable is NULL|command list table number out of range:|video command list table number out of range:)' }
        @{ Id = 'generic.fillreject'; From = 'generic-umd12'; Kind = 'absent'
          Pattern = 'pfnFillDDITable: (invalid size:|invalid argument: pTable is NULL|command list table number out of range:|video command list table number out of range:)' }
        # 填表与建设备的先后：开发板实测先建设备再填表；运行时先填表时写这一行，按最低档的布局填，只记录。
        @{ Id = 'device.order'; From = 'device-umd12'; Kind = 'info'; Pattern = 'pfnFillDDITable: fill before device creation' }
        # ---- 节点映射：运行时给的物理适配器个数；个数大于 1 时其余各项写成 HIDE_NODE ----
        @{ Id = 'device.nodemap'; From = 'device-umd12'; Kind = 'info'; Pattern = 'pfnQueryNodeMap: device \S+ NumPhysicalAdapters=\d+, one node' }
        @{ Id = 'device.nodemap.hide'; From = 'device-umd12'; Kind = 'info'; Pattern = 'pfnQueryNodeMap: NumPhysicalAdapters=\d+ exceeds the one node' }
        @{ Id = 'device.nodemap.reject'; From = 'device-umd12'; Kind = 'absent'; Pattern = 'pfnQueryNodeMap: invalid argument' }
        @{ Id = 'generic.nodemap.reject'; From = 'generic-umd12'; Kind = 'absent'; Pattern = 'pfnQueryNodeMap: invalid argument' }
        # ---- 格式支持：通用级一路运行时查询的格式号与回答；设备核心表的桩不再被调用 ----
        @{ Id = 'generic.format'; From = 'generic-umd12'; Kind = 'info'; Pattern = 'pfnCheckFormatSupport: format \d+ -> 0x' }
        @{ Id = 'device.format'; From = 'device-umd12'; Kind = 'info'; Pattern = 'pfnCheckFormatSupport: format \d+ -> 0x' }
        @{ Id = 'device.format.stub'; From = 'device-umd12'; Kind = 'absent'; Pattern = 'ddi stub: device core pfnCheckFormatSupport' }
        @{ Id = 'generic.format.stub'; From = 'generic-umd12'; Kind = 'absent'; Pattern = 'ddi stub: device core pfnCheckFormatSupport' }
        # ---- 桩：建设备期间调用了哪些（每个成员第一次一行），CloseAdapter 的汇总行给出次数 ----
        @{ Id = 'device.stubs'; From = 'device-umd12'; Kind = 'info'; Pattern = 'ddi stub: .*, not implemented' }
        @{ Id = 'device.summary'; From = 'device-umd12'; Kind = 'info'; Pattern = 'summary CloseAdapter( \(continued\))?:.*ddi_stub_log:' }
        @{ Id = 'device.unused'; From = 'device-umd12'; Kind = 'absent'; Pattern = 'pfnUnused2?\b' }
        @{ Id = 'device.klog'; From = 'device:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
