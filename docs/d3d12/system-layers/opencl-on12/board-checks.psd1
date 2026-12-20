# OpenCLOn12 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”一节。
# 切片从驱动包根运行 tools\board\compat-pack.ps1 的 cl 一项（这个脚本进包根，tools\build.ps1 的出包脚本名单里有它）。
# 这一项跑两次 clprobe：一次用 -icd 直连包里的 OpenCLOn12.dll，一次经系统 OpenCL 加载器按 -platform OpenCLOn12 选平台；
# 两次都按设备名子串选中本适配器，各运行一次向量加并与 CPU 结果比对。切片只判它写出的 RESULT 行与读数行。
# 探针取包的 opencl\（clprobe-arm64.exe 等三个位宽，tools\build.ps1 出包时这么放）：compat-pack.ps1 的 -ProbeDir
# 指到那里，它按 -Arch 取对应位宽的那一个。
# 探针只调 OpenCL，不建窗口、不出画面。不写 Switches、不重启 GPU 设备：OpenCLOn12 要不要列出来由 D3D12 的开关
# （RK_D3D12）决定，这个开关是探针进程的环境变量，不改注册表。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-LAYR-CLON'
  Title   = 'OpenCLOn12: the system OpenCL loader offers the compat package platform for this adapter and the vector add matches the CPU'
  Minutes = 2
  Visible = 'none'
  Paths   = @(
    'mesa/tests/clprobe/'
    'tools/board/compat-pack.ps1'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # cl-on12：一次 compat-pack.ps1 -Item cl 运行判五件事。
    #   1. 两项都通过：RESULT cl pass，且 -icd 直连与经加载器两次的末行都是 pass=6 fail=0 exit=0
    #      （clprobe 的六项 load、platforms、devices、context、build、vecadd，clprobe.c 的 g_baseTests）。
    #   2. 选中的设备名含 RK3588（INF 的设备名子串，与 compat-pack.ps1 的 -DeviceName 缺省相同）：本项目的原生
    #      rusticl 平台那台设备叫 Mali-G610 MC4 (Panfrost)，不含这个子串，所以这一行只可能来自 OpenCLOn12 列出的本适配器。
    #   3. 加载器选中的平台是 OpenCLOn12：读数行的 platforms 列表里有它。没开 D3D12 时 clprobe 写一行
    #      SKIP platform=OpenCLOn12 reason=d3d12_switch_off，那样这一项判 fail，原因此时写在 reason 字段里。
    #   4. 只有一项，没有跳过：末行 RESULT summary items=1 pass=1 skip=0 fail=0 exit=0。
    #   5. 内核日志干净：向量加走 D3D12 的计算路径，出现 E 级行、页错误或超时恢复事件即不通过。
    # 兼容包没装时 cl 一项记 skip，整片 SKIP 并写明原因。用时按加载器加载两个平台、OpenCLOn12 编译一次 DXIL、
    # 一百万元素的向量加两次估，预算 90 秒。
    @{
      Name    = 'cl-on12'
      Seconds = 90
      Why     = 'compat-pack.ps1 runs clprobe twice behind one pwsh start: the loader loads two platforms, OpenCLOn12 compiles one DXIL kernel and the vector add runs over 1048576 elements; not measured on the board as a whole yet, the earlier one-run slice had 60 s, budget 90 s for two runs'
      Parts   = @('opencl')
      SkipWhen = @(
        @{ Id = 'nopkg'; From = 'cl'; Present = @('(?m)^RESULT cl skip '); Absent = @('(?m)^RESULT cl pass ')
          Text = 'the compat package Microsoft.D3DMappingLayers is not installed, so there is no OpenCLOn12 platform to judge; install it and run this slice again'
          Quote = '(?m)^COMPAT cl package ' }
      )
      Steps   = @(
        @{ Name = 'cl'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\compat-pack.ps1', '-Item', 'cl', '-ProbeDir', '{pkg}\opencl')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'cl'; Kind = 'match'
          Pattern = '^RESULT cl pass icd="pass=6 fail=0 exit=0" loader="pass=6 fail=0 exit=0" device="[^"]*RK3588' }
        @{ Id = 'loader.platform'; From = 'cl'; Kind = 'match'
          Pattern = '^COMPAT cl loader args=-loader -platform OpenCLOn12 .* platforms=[^ ]*OpenCLOn12' }
        @{ Id = 'package'; From = 'cl'; Kind = 'info'; Pattern = '^COMPAT cl package version=' }
        @{ Id = 'readout'; From = 'cl'; Kind = 'info'; Pattern = '^COMPAT cl (icd|loader) args=' }
        @{ Id = 'summary'; From = 'cl'; Kind = 'match'; Pattern = '^RESULT summary items=1 pass=1 skip=0 fail=0 exit=0$'
          SkipWhen = @{ From = 'cl'; Present = @('(?m)^RESULT cl fail ')
            Text = 'the item failed, which its own line reports; this line only counts it' } }
        @{ Id = 'klog'; From = 'cl:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
