# x64 与 x86 应用经 ICD 加载本驱动的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”与“开发板判据”两节。
# 按切片组织：引用写 'CMP-REG-ARCH:<切片名>'。
# 三个探针随驱动包走（包根 opencl\clprobe-{x64,x86,arm64}.exe），不经 Upload；改了探针要重新出包。
# 探针只调 OpenCL，不建窗口，不出画面。Paths 不写，取同目录 README.md“代码位置”表的第一列。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-REG-ARCH'
  Title   = 'OpenCL on three architectures: x64, x86 and ARM64 clprobe -loader from the package, timings, kernel log and display-driver timeout events'
  Minutes = 2
  # none 表示不出画面。
  Visible = 'none'
  Slices  = @(
    # three-arch：testing.md“开发板测试”的六步合成一个步骤。三个探针依次以 -loader 运行（经系统 OpenCL.dll 加载器），
    # 每行输出前加 '<架构>| '，判据按架构分开；每个探针另记一行墙钟耗时。三个探针跑完后查本步骤开始之后的系统日志
    # 4101、4102 事件（显示驱动程序超时恢复）。
    # 期望值：-loader 模式依次判 load、platforms、devices、context、build、vecadd 六项（clprobe.c 的 main），全过时
    # 末行 RESULT pass=6 fail=0 exit=0；平台名为 rusticl 的恰好一个；模块行的名单按进程的架构而不同（clprobe 的 README
    # “模块行”一节）：ARM64 与 x64 进程是垫片 RusticlOpenCL.dll 加各自的实体，32 位进程只有 RusticlOpenCL_x86.dll。
    # 设备名、编译耗时与内核耗时只记 INFO，不立门槛。
    @{
      Name    = 'three-arch'
      Seconds = 45
      Why     = 'Not measured on the board yet: three clprobe -loader runs, each loads rusticl, creates a context, builds and runs one small kernel; the x64 and x86 processes run under emulation and the first build per architecture fills the shader cache. Budget 45 s.'
      Parts   = @('opencl')
      Steps   = @(
        @{ Name = 'probe'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$t0 = Get-Date
$rc = 0
foreach ($a in 'x64', 'x86', 'arm64') {
  $exe = '{pkg}\opencl\clprobe-' + $a + '.exe'
  if (-not (Test-Path -LiteralPath $exe)) { 'ARCH-MISSING ' + $a + ' ' + $exe; if ($rc -eq 0) { $rc = 2 }; continue }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $out = @(& $exe -loader 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  $sw.Stop()
  $out | ForEach-Object { $a + '| ' + $_ }
  'ARCH-RUN ' + $a + ' exit=' + $code + ' wall_ms=' + [int]$sw.Elapsed.TotalMilliseconds
  if ($code -ne 0 -and $rc -eq 0) { $rc = $code }
}
$ev = @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 4101, 4102; StartTime = $t0 } -MaxEvents 5 -ErrorAction SilentlyContinue)
'ARCH-TDR-EVENTS ' + $ev.Count
$ev | ForEach-Object { 'ARCH-TDR ' + $_.TimeCreated.ToString('o') + ' id=' + $_.Id + ' ' + (("$($_.Message)" -split "`r?`n")[0]) }
exit $rc
'@) }
      )
      Checks  = @(
        @{ Id = 'present'; From = 'probe'; Kind = 'absent'; Pattern = '^ARCH-MISSING ' }
        # 第 1～3 步：每个探针六项全过，进程以 0 退出。
        @{ Id = 'x64.result'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x64\| RESULT pass=6 fail=0 exit=0$' }
        @{ Id = 'x86.result'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x86\| RESULT pass=6 fail=0 exit=0$' }
        @{ Id = 'arm64.result'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^arm64\| RESULT pass=6 fail=0 exit=0$' }
        @{ Id = 'exit'; From = 'probe'; Kind = 'match'; Count = 3; Pattern = '^ARCH-RUN (x64|x86|arm64) exit=0 ' }
        # 加载器列出的平台里名为 rusticl 的恰好一个：同一份实现注册两次时这里是 2。
        @{ Id = 'x64.platform'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x64\| platform\[[0-9]+\] name=rusticl$' }
        @{ Id = 'x86.platform'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x86\| platform\[[0-9]+\] name=rusticl$' }
        @{ Id = 'arm64.platform'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^arm64\| platform\[[0-9]+\] name=rusticl$' }
        # 模块行：x64 与 ARM64 进程经垫片装各自的实体；x86 进程只装 x86 实体，不经垫片，也不装另两份实体。
        @{ Id = 'x64.shim'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x64\|    module .*\\RusticlOpenCL\.dll$' }
        @{ Id = 'x64.impl'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x64\|    module .*\\RusticlOpenCL_x64\.dll$' }
        @{ Id = 'x86.impl'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^x86\|    module .*\\RusticlOpenCL_x86\.dll$' }
        @{ Id = 'x86.only'; From = 'probe'; Kind = 'absent'; Pattern = '^x86\|    module .*\\RusticlOpenCL(_x64|_arm64)?\.dll$' }
        @{ Id = 'arm64.shim'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^arm64\|    module .*\\RusticlOpenCL\.dll$' }
        @{ Id = 'arm64.impl'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^arm64\|    module .*\\RusticlOpenCL_arm64\.dll$' }
        # 第 4 步：三个架构各一次编译与执行耗时，只记读数。
        @{ Id = 'device'; From = 'probe'; Kind = 'info'; Pattern = '^(x64|x86|arm64)\| device\[[0-9.]+\] name=' }
        @{ Id = 'build-time'; From = 'probe'; Kind = 'info'; Pattern = '^(x64|x86|arm64)\|    build time ' }
        @{ Id = 'kernel-time'; From = 'probe'; Kind = 'info'; Pattern = '^(x64|x86|arm64)\|    kernel time ' }
        @{ Id = 'wall'; From = 'probe'; Kind = 'info'; Pattern = '^ARCH-RUN ' }
        # 第 5 步：内核日志干净（退出拆除的两类 I 级行不算），没有页错误。
        @{ Id = 'klog'; From = 'probe:klog'; Kind = 'klog-clean' }
        # 第 6 步：本步骤开始之后系统日志里没有 4101、4102 事件。
        @{ Id = 'tdr'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^ARCH-TDR-EVENTS 0$' }
        @{ Id = 'tdr-events'; From = 'probe'; Kind = 'info'; Pattern = '^ARCH-TDR ' }
      )
    }
  )
}
