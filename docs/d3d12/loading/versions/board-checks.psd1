# 接口版本的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上要看”一节：系统运行时与 Agility SDK 运行时各建一次设备，核对驱动报告的
# 版本表与运行时选的档。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 不设任何环境变量：D3D12 缺省打开、功能级缺省 11_0。Agility 运行时的版本号不写死：取包里 D3D12\D3D12Core.dll 的
# 文件版本（1.<SDK 版本>.<…>，打包时 tools\build.ps1 按同一写法核对）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-LOAD-VER'
  Title   = 'DDI version table and the version chosen by the system and the Agility SDK runtimes'
  Minutes = 3
  # 离屏运行，不开窗口，屏幕上不绘制。
  Visible = 'none'
  Paths   = @('mesa/tests/d3d12probe/')
  Slices  = @(
    # agility：系统运行时的 d3d12probe 与 Agility 版的 d3d12probe-agility 各运行 -device，Agility 版另运行 -draw。
    # Agility 版装载包根 D3D12\ 目录的运行时（只有 ARM64 的一份），D12P loader 一行的路径落在这个目录、sdk= 等于
    # 包里运行时的版本号；系统版的路径是 System32、sdk=none。各组末行都是 fail=0。
    # 驱动日志的版本表一行：9 项、生效上限 118、来源 default（testing.md 的期望值）。
    @{
      Name    = 'agility'
      Minutes = 3
      # 按 20261205-0158 的实测：本切片 156.8 秒，其中两次 -device 各 60 秒（50 次建拆循环在两个适配器上建 212 台
      # 设备，详细日志 31 MB、取回 7 秒）、-draw 28 秒。读版本表的两次改为建拆循环 1 次，50 次的循环只在系统运行时上
      # 运行一次、不取用户态驱动日志，估计约 110 秒。
      Seconds = 120
      Why     = 'measured 156.8 s in 20261205-0158: two -device runs of 60 s each (50 create/destroy loops on two adapters, a 31 MB verbose driver log) and a 28 s -draw; the version table now comes from one-loop runs and the 50-loop run fetches no driver log, about 110 s'
      Steps   = @(
        # 包里 Agility 运行时的文件版本：一行 D3D12CORE file=<路径> version=<文件版本>，取出 SDK 版本号。
        @{ Name = 'corever'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$f = ''{pkg}\D3D12\D3D12Core.dll''; $v = (Get-Item -LiteralPath $f).VersionInfo; "D3D12CORE file=$f version=$($v.FileVersion)"')
          Capture = @{ Name = 'sdk'; Pattern = '^D3D12CORE .* version=1\.(?<value>\d+)\.' } }
        # 系统运行时：50 次建拆循环（-device 的缺省）。不取用户态驱动日志，运行器不打开详细日志。
        @{ Name = 'sys'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-device')
          TimeoutSec = 120; KernelLog = $true }
        # 系统运行时：建拆循环 1 次，只为读驱动日志里的版本表与选的档。
        @{ Name = 'sysver'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-device', '-loop', '1')
          TimeoutSec = 120 }
        # Agility 运行时：建拆循环 1 次，读装载的运行时、版本表与选的档。
        @{ Name = 'agility'; Session = 'service'; Exe = '{pkg}\d3d12probe-agility.exe'; Args = @('-device', '-loop', '1')
          TimeoutSec = 120 }
        @{ Name = 'draw'; Session = 'service'; Exe = '{pkg}\d3d12probe-agility.exe'; Args = @('-draw')
          TimeoutSec = 230; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'sys.result'; From = 'sys'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'sys.loader'; From = 'sys'; Kind = 'match'; Pattern = '(?i)^D12P loader core=C:\\Windows\\System32\\D3D12Core\.dll sdk=none' }
        @{ Id = 'agility.result'; From = 'agility'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'agility.loader'; From = 'agility'; Kind = 'match'; Pattern = '(?i)^D12P loader core=\S*\\D3D12\\D3D12Core\.dll sdk={sdk}( |$)' }
        @{ Id = 'draw.result'; From = 'draw'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'draw.nofail'; From = 'draw'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'sys.versions'; From = 'sysver-umd12'; Kind = 'match'; Pattern = 'pfnGetSupportedVersions: supported 9 DDI versions \(max 118, source default\)' }
        @{ Id = 'agility.versions'; From = 'agility-umd12'; Kind = 'match'; Pattern = 'pfnGetSupportedVersions: supported 9 DDI versions \(max 118, source default\)' }
        # 两种运行时各选了哪一档只记录：现装运行时的最高构建号未确认（testing.md 的末条）。
        @{ Id = 'sys.chosen'; From = 'sysver-umd12'; Kind = 'info'; Pattern = 'pfnCreateDevice: device \S+ created, hRTDevice=\S+, Interface=' }
        @{ Id = 'agility.chosen'; From = 'agility-umd12'; Kind = 'info'; Pattern = 'pfnCreateDevice: device \S+ created, hRTDevice=\S+, Interface=' }
        @{ Id = 'sys.klog'; From = 'sys:klog'; Kind = 'klog-clean' }
        @{ Id = 'draw.klog'; From = 'draw:klog'; Kind = 'klog-clean' }
        @{ Id = 'sysver.result'; From = 'sysver'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'corever'; From = 'corever'; Kind = 'info'; Pattern = '^D3D12CORE ' }
      )
    }
  )
}
