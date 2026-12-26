# 资源与分配 › 打开资源的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”与“没补的项”两节。
# 切片跑 d3d9probe -share（会话 1）并读它那一个进程的 D3D9 用户态驱动日志：-share 的子进程用 D3D9Ex 打开别的进程建的
# 共享纹理，这些打开经驱动的 pfnOpenResource，日志里有入参行、出口行与 CPU 映射的依据行。
# 不写 Switches、不重启设备：D3D12 用户态驱动要的 RK_D3D12 由步骤的 Env 给出；D3D10UMD_D3D9_TRACE=1 只让驱动写详细
# 日志（打开行的依据与出口都在详细档里）。
# 步骤按 d3d9/loading/caps 的写法：用 pwsh 起探针、等它退出、按它的进程号取 C:\rock5t\tmp\d3d10umd-<pid>.log，
# 把日志里打开相关的行原样带回，前缀 'UMD ' 与探针自己的输出分开。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D9-RES-ALLOC'
  Title   = 'D3D9 OpenResource: the opens made by d3d9probe -share reach the driver, succeed, and state the basis of the CPU-mapping decision'
  Minutes = 2
  Visible = 'none'
  Paths   = @(
    'mesa/tests/d3d9probe/'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h'
    'driver/rk3588gpu_wddm.h'
  )
  Slices  = @(
    # open-share：一次 -share 运行判五件事。
    #   1. 探针以 0 退出、没有 FAIL 项，末行 RESULT 的 fail 与 exit 为 0（模式一栏写 default）。
    #   2. 打开的发起方两项 PASS：sh_child 与 sh_d3d9（-share 的子进程用 D3D9Ex 打开 D3D9 自建的共享纹理与
    #      其它组件建的共享资源）。
    #   3. 驱动的打开出口是成功：日志里至少一行 OpenResource exit hr=0x00000000。没有这一行说明这些打开没走到驱动的
    #      pfnOpenResource，读数不能作数。
    #   4. 没有资源级私有数据的拒绝行（OpenResource rejected）：这一次运行里这些打开的 RKG_SURF_PRIV 都核得过。
    #   5. 依据定不下的打开只记一行、不拒：日志里有 OpenResource cpu_invisible=1 basis=no-alloc-priv（或
    #      foreign-alloc-priv）一行，同时第 3 条要求出口成功。这一批打不开没有分配级私有数据的分配时判 SKIP 并写出
    #      读到的依据行。
    #   6. 探针第九路（sh_open_nopriv）把 D3D11 的 WARP 设备建的一张 MISC_SHARED 纹理交给 D3D9Ex 打开：
    #      它的分配级私有数据由 d3d10warp 写，没有 RKG_ALLOC_PRIV2。打开被拒（hr 非 0）或打开成功（第 5 条的
    #      依据行随之出现）都算这一项 PASS，判 FAIL 的只有打开之后本进程原来那张共享纹理读不回来；处置行
    #      share: record sh_open_nopriv verdict=<rejected|opened> hr=<码> 只记录。
    # 依据行的原文见 design.md 的“CPU 映射的判定”与“不可信输入”两节；出口行的原文见
    # docs/d3d9/resources/shared-offer/README.md 的“pfnOpenResource 的入参检查与出口”一行。
    @{
      Name    = 'open-share'
      # 开发板实测 -share 一次 40.2 s（包 30.0.1207.413，见 D9-RES-SHR 的切片）；这里多一次日志文件的读取，
      # 预算 60 秒。
      Seconds = 60
      Steps   = @(
        @{ Name = 'share'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$o = 'C:\rock5t\tmp\d9open.txt'
$env:D3D10UMD_D3D9_TRACE = '1'
$env:RK_D3D12 = '1'
$p = Start-Process -FilePath '{probe}\d3d9probe.exe' -ArgumentList '-share' -NoNewWindow -Wait -PassThru -RedirectStandardOutput $o
Get-Content -LiteralPath $o
'EXIT ' + $p.ExitCode
$l = 'C:\rock5t\tmp\d3d10umd-' + $p.Id + '.log'
if (Test-Path -LiteralPath $l) {
  Get-Content -LiteralPath $l | Select-String -Pattern 'OpenResource|opened D3D12 shared description' | ForEach-Object { 'UMD ' + $_.Line }
} else {
  'UMD no log file ' + $l
}
'@) }
      )
      Checks  = @(
        # d3d9probe 的结果行没有 skip= 字段，probe-result 判法不适用，按行判。
        @{ Id = 'result'; From = 'share'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=default( |$)' }
        @{ Id = 'exit'; From = 'share'; Kind = 'match'; Pattern = '^EXIT 0$' }
        @{ Id = 'nofail'; From = 'share'; Kind = 'absent'; Pattern = '^TEST \S+ +FAIL' }
        @{ Id = 'child'; From = 'share'; Kind = 'match'; Pattern = '^TEST sh_child +PASS' }
        @{ Id = 'd3d9'; From = 'share'; Kind = 'match'; Pattern = '^TEST sh_d3d9 +PASS' }
        # 第 6 条：打开不带分配级私有数据的句柄这一项，打开被拒或按 CPU 映射不了收下都算过，
        # 只有打开之后本进程原来那张共享纹理读不回来才判 FAIL；处置行只记录。
        @{ Id = 'nopriv'; From = 'share'; Kind = 'match'; Pattern = '^TEST sh_open_nopriv +PASS' }
        @{ Id = 'nopriv-verdict'; From = 'share'; Kind = 'info'; Pattern = 'share: record sh_open_nopriv ' }
        @{ Id = 'opens'; From = 'share'; Kind = 'match'; Pattern = '^UMD .*OpenResource exit hr=0x00000000' }
        @{ Id = 'no-refusal'; From = 'share'; Kind = 'absent'; Pattern = '^UMD .*OpenResource rejected' }
        @{ Id = 'no-alloc-priv'; From = 'share'; Kind = 'match'
          Pattern = '^UMD .*OpenResource cpu_invisible=1 basis=(no-alloc-priv|foreign-alloc-priv) '
          SkipWhen = @{ From = 'share'; Absent = @('(?m)^UMD .*basis=(no-alloc-priv|foreign-alloc-priv) ')
            Text = 'no open in this run carried an allocation without this driver''s allocation private data, so the one-line-not-a-refusal path is not reached'
            Quote = '(?m)^UMD .*OpenResource exit ' } }
        # 依据与出口的其余读数只记录（哪一次打开走哪条路、依据是什么）。
        @{ Id = 'readings'; From = 'share'; Kind = 'info'; Pattern = '^UMD .*OpenResource ' }
        @{ Id = 'klog'; From = 'share:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
