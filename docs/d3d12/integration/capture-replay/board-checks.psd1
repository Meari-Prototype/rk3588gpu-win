# 抓帧与回放的驱动支持（工具接口）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“上板时要核对的项”一节的“工具接口、应用特定驱动状态与按 GPU 地址重建”与“工具接口（系统运行时）”。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-INTG-TOOL:tools'。系统运行时的一次作对照，另成 'tools-sys' 一片，
# 只在同一批的 tools 一片判 FAIL 或 INVALID 时运行。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 按这个个数核对每个适配器一行的读数。测试的条数不写死：以探针自己的 RESULT 行为准。
# 运行时的版本号与选的档不写死：版本号取包里 D3D12\D3D12Core.dll 的文件版本（1.<SDK 版本>.<…>，打包时
# tools\build.ps1 按同一写法核对），选的档按驱动报告的生效上限判。
# 不设任何环境变量：D3D12 缺省打开、功能级缺省 11_0。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-INTG-TOOL'
  Title   = 'd3d12probe -tools (application specific driver state, recreate tier) on the Agility runtime and on the system runtime'
  Minutes = 2
  # 离屏渲染，不出画面。
  Visible = 'none'
  Slices  = @(
    # d3d12probe-agility -tools 在 Agility 运行时上运行一次。
    @{
      Name    = 'tools'
      Minutes = 2
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 61.7 秒。corever 一步 10.4 秒（一次调用加起
      # powershell.exe），tools-agl 一步 49.4 秒：探针 20.4 秒、取回用户态驱动日志 22.6 秒、内核日志 6.4 秒。
      # 驱动日志取回了 7 个文件：探针的 3 个进程各一个，另 4 个是开发板上常驻、在详细日志打开期间写过日志的其他进程
      # （glbench.exe 三个、dxgiadaptercache.exe 一个）。corever 带 Capture，要单独一次调用。预算取实测加约一成。
      Seconds = 70
      Why     = 'measured on the board: 61.7 s in all; corever 10.4 s, tools-agl 49.4 s (probe 20.4 s, driver logs 22.6 s for 7 files of which 4 come from other resident processes, kernel log 6.4 s)'
      Steps   = @(
        # 包里 Agility 运行时的文件版本：一行 D3D12CORE file=<路径> version=<文件版本>，取出 SDK 版本号。
        @{ Name = 'corever'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$f = ''{pkg}\D3D12\D3D12Core.dll''; $v = (Get-Item -LiteralPath $f).VersionInfo; "D3D12CORE file=$f version=$($v.FileVersion)"')
          Capture = @{ Name = 'sdk'; Pattern = '^D3D12CORE .* version=1\.(?<value>\d+)\.' } }
        # d3d12probe-agility.exe 装载包里 D3D12\ 目录的运行时，它会查询新的工具能力。只有 ARM64 的一份。
        # 超时上限 230 秒。
        @{ Name = 'tools-agl'; Session = 'service'; Exe = '{pkg}\d3d12probe-agility.exe'; Args = @('-tools')
          TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'tools-agl'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        # 驱动报告的版本表（K 级，docs\d3d12\loading\versions\reference.md）：项数、生效上限（十进制构建号）与接口号。
        @{ Name = 'versions'; From = 'tools-agl-umd12'
          Pattern = 'pfnGetSupportedVersions: supported (?<n>\d+) DDI versions \(max (?<max>\d+), source \w+\): (?<iface>0x000c0050)' }
        # 运行时为每台设备选的接口号与构建号（K 级建成行）；按接口号并入版本表的生效上限。
        @{ Name = 'chosen'; From = 'tools-agl-umd12'; Join = 'versions'; On = 'iface'
          Pattern = 'pfnCreateDevice: device (?<dev>\S+) created, hRTDevice=\S+, Interface=(?<iface>0x000c0050) Version=(?<ver>0x[0-9a-f]{4})0000' }
      )
      Checks  = @(
        @{ Id = 'agl.result'; From = 'tools-agl'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'agl.nofail'; From = 'tools-agl'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 装载的是探针目录 D3D12\ 下的运行时，不是系统的那一份；sdk= 是探针导出的版本号，等于包里运行时的版本号。
        @{ Id = 'agl.loader'; From = 'tools-agl'; Kind = 'match'; Pattern = '^D12P loader core=.*\\D3D12\\D3D12Core\.dll sdk={sdk}( |$)' }
        # 运行时为每台设备选的档等于驱动报告的生效上限：Agility 运行时认得本驱动报告的全部构建号。
        @{ Id = 'agl.table.{dev}'; ForEach = 'chosen'; Kind = 'value'; Value = '{ver}'; Equals = '{max}' }
        # 来源是用户态驱动日志：能力 1094（应用特定驱动状态）被查询，回答真。
        @{ Id = 'agl.caps1094'; From = 'tools-agl-umd12'; Kind = 'match'; Pattern = 'pfnGetCaps.*Type=1094.*Supported=TRUE' }
        # 来源是用户态驱动日志：能力 1087（按 GPU 地址重建）被查询，回答层级 1。
        @{ Id = 'agl.caps1087'; From = 'tools-agl-umd12'; Kind = 'match'; Pattern = 'pfnGetCaps.*Type=1087.*RecreateAtTier=1' }
        # 每个适配器一行：按 GPU 地址重建的层级 1，应用特定驱动状态支持。
        @{ Id = 'agl.toolscaps'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-TOOLS a[0-9]+ test=tools_caps opt20_hr=0x00000000 recreate_at_tier=1 asds_hr=0x00000000 asds_supported=1( |$)' }
        # 每个适配器一行：取出 48 字节的数据块，头是本驱动的 GUID 与格式版本 1，没有交回过时状态 4，匹配标识兼容。
        @{ Id = 'agl.asds'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-TOOLS a[0-9]+ test=tools_asds device_tools1_hr=0x00000000 state_hr=0x00000000 blob_bytes=48 head=9119b4417beee1578277a3836beba7be01000000000000000000000000000000 blob_status=4 device5_hr=0x00000000 match=0 supported=1( |$)' }
        @{ Id = 'agl.asds.pass'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST tools_asds +PASS' }
        # 在子进程里交回：同一块采用（状态 2，新设备取出的与交回的相同），GUID 不同的忽略（3），不交为 4。
        @{ Id = 'agl.asds.same'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-TOOLS a[0-9]+ test=tools_asds_set mode=same tools_hr=0x00000000 set_hr=0x00000000 device_hr=0x00000000 status=2 want=2 readback=1( |$)' }
        @{ Id = 'agl.asds.other'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-TOOLS a[0-9]+ test=tools_asds_set mode=other tools_hr=0x00000000 set_hr=0x00000000 device_hr=0x00000000 status=3 want=3 ' }
        @{ Id = 'agl.asds.none'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-TOOLS a[0-9]+ test=tools_asds_set mode=none tools_hr=0x00000000 set_hr=0x00000000 device_hr=0x00000000 status=4 want=4 ' }
        @{ Id = 'agl.asds.setpass'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST tools_asds_set +PASS' }
        # 三个按地址重建的子测试：每个适配器各一行 PASS。
        @{ Id = 'agl.recreate'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST tools_recreate +PASS' }
        @{ Id = 'agl.recreate_heap'; From = 'tools-agl'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST tools_recreate_heap +PASS' }
        # 只放纹理的堆那一项只记录：行数与 same、removed 不进判定。
        @{ Id = 'agl.texheap'; From = 'tools-agl'; Kind = 'info'; Pattern = 'test=tools_recreate_texheap ' }
        # 来源是用户态驱动日志：第二台设备建设备时预留了一条合并后的范围。
        @{ Id = 'agl.reserve'; From = 'tools-agl-umd12'; Kind = 'match'
          Pattern = 'reserve ranges: 1 requested, 1 after merging, 1 reserved' }
        @{ Id = 'agl.removed'; From = 'tools-agl'; Kind = 'absent'; Pattern = 'device removed' }
        @{ Id = 'agl.klog'; From = 'tools-agl:klog'; Kind = 'klog-clean' }
        # 来源是用户态驱动日志：取状态与建设备时取交回的数据块，行数与原文只记录（子进程的日志是否并入取决于日志的采集范围）。
        @{ Id = 'agl.entries'; From = 'tools-agl-umd12'; Kind = 'info'; Pattern = 'pfnGetApplicationSpecificDriver|QueryAdapterInfoCb2 \(APPLICATIONSPECIFICDRIVERBLOB\)' }
        @{ Id = 'agl.versions'; From = 'tools-agl-umd12'; Kind = 'info'; Pattern = 'pfnGetSupportedVersions: supported ' }
        @{ Id = 'agl.corever'; From = 'corever'; Kind = 'info'; Pattern = '^D3D12CORE ' }
        @{ Id = 'agl.count'; From = 'tools-agl'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # 对照：系统运行时上的同一组。取证用，只在 tools 一片判 FAIL 或 INVALID 时运行，用来分开是驱动的问题还是
    # Agility 运行时的问题。
    @{
      Name       = 'tools-sys'
      Minutes    = 1
      OnlyIfFail = 'tools'
      Why        = 'evidence only: the same -tools run on the system runtime, run when the tools slice fails, to tell a driver fault from an Agility runtime fault'
      # 开发板实测整片 15.1 秒（不取用户态驱动日志）。预算不按实测写：运行器按预算从短到长排切片、预算相同时保持
      # 文件里的次序，本片的预算不能小于 tools 一片，才排在它之后、能读到它的结论，因此与 tools 一片相同。
      Seconds    = 70
      Steps      = @(
        # 只运行 ARM64 的一份。超时上限 230 秒。
        @{ Name = 'tools-sys'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-tools')
          TimeoutSec = 230; KernelLog = $true }
      )
      Checks     = @(
        @{ Id = 'sys.result'; From = 'tools-sys'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'sys.nofail'; From = 'tools-sys'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'sys.klog'; From = 'tools-sys:klog'; Kind = 'klog-clean' }
        @{ Id = 'sys.toolscaps'; From = 'tools-sys'; Kind = 'info'; Pattern = 'test=tools_caps ' }
        @{ Id = 'sys.asds'; From = 'tools-sys'; Kind = 'info'; Pattern = '^TEST tools_asds' }
        # 系统运行时选的档低于 DDI 0111：三个按地址重建的子测试只记录（预计 SKIP reason=recreate_at_tier_0）。
        @{ Id = 'sys.recreate'; From = 'tools-sys'; Kind = 'info'; Pattern = '^TEST tools_recreate' }
      )
    }
  )
}
