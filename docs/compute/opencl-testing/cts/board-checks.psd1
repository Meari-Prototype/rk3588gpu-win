# OpenCL 一致性测试集（CTS）的开发板判据：单个测试程序的短复现。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。整份快速清单在开发板上要十个小时上下，不进判据文件（board-long-test）；这里只放
# 能在数分钟内跑完的单组复现，判法照 testing.md 的"单个测试程序的复现"一节与 reference.md 的结果取值。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# CTS 产物不在驱动包里：运行前先把 ARM64 的 CTS 产物目录拷到板上 C:\cts 下（testing.md"开发板上的测试 › 拷什么"）。
# 测试程序离屏运行，不建窗口，不出画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-CTS-CTS'
  Title   = 'OpenCL CTS single-group reproductions on the board: the Printf group with the ARM64 rusticl of the package'
  Minutes = 5
  # none 表示不出画面。
  Visible = 'none'
  Paths   = @('src/util/u_printf.c', 'src/compiler/nir/nir_lower_printf.c',
              'src/gallium/frontends/rusticl/rusticl_system_bindings.c')
  Slices  = @(
    # printf：Printf 组（printf/test_printf.exe）不带参数运行全组，用驱动包里 ARM64 的 rusticl。
    # 取 C:\cts 下最新的一份 ARM64 的 test_printf.exe（按 PE 头的机器类型 0xAA64 挑，x64 的一份不取），找不到或包里没有
    # RusticlOpenCL_arm64.dll 时写一行 CTS-PRINTF-MISSING，整片记 SKIP。OCL_ICD_FILENAMES 指向包里的 ARM64 实体，加载器
    # 把它排在第 0 个平台。每个子测试先把 stdout 用 freopen 指到临时文件、运行内核、再读回比对，输出跟不上重定向时
    # 报 verifyOutputBuffer failed（testing.md"Math 组"末尾两段）。
    # 期望值：CTS 的测试框架每项写一行 '<名字> passed'、'<名字> FAILED' 或 '<名字> test not supported'，末尾写
    # 'PASSED <n> of <n> tests.'（不支持的项不计入 n；有失败时改写 'FAILED <k> of <n> tests.'）；条数不写死：电脑上
    # x64 llvmpipe 的读数是 18 条全过（testing.md 验证记录），开发板上设备不支持的项（半精度、双精度一类）记
    # not supported，n 取自当次输出。另判退出码 0 与内核日志干净。
    @{
      Name     = 'printf'
      Seconds  = 300
      Why      = 'Not measured on the board yet: there is no board timing of the Printf group alone. It registers 22 tests that run in one process, each building and running one small kernel per sub-case with the ARM64 rusticl, which is one of the small groups of the CTS quick list; estimated at a few minutes, budget 300 s with the kernel log, and the step timeout is 1200 s.'
      Parts    = @('opencl')
      Steps    = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            'function Get-PeMachine($p) { try { $b = [IO.File]::ReadAllBytes($p); $o = [BitConverter]::ToInt32($b, 0x3c); [int][BitConverter]::ToUInt16($b, $o + 4) } catch { 0 } }; $cts = @(Get-ChildItem -LiteralPath "C:\cts" -Recurse -Filter "test_printf.exe" -ErrorAction SilentlyContinue | Where-Object { (Get-PeMachine $_.FullName) -eq 0xAA64 }) | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $cts) { "CTS-PRINTF-MISSING no ARM64 test_printf.exe under C:\cts"; exit 3 }; $icd = "{pkg}\wddm\RusticlOpenCL_arm64.dll"; if (-not (Test-Path -LiteralPath $icd)) { "CTS-PRINTF-MISSING no RusticlOpenCL_arm64.dll in the package"; exit 3 }; $env:OCL_ICD_FILENAMES = $icd; "CTS-PRINTF-RUN " + $cts.FullName; Set-Location -LiteralPath $cts.DirectoryName; & $cts.FullName 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE; "CTS-PRINTF-EXIT " + $code; exit $code') }
      )
      # 产物没拷到板上时记 SKIP，不读成失败：切片没有运行，条件不满足。
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-PRINTF-MISSING ')
          Text = 'the ARM64 CTS artifacts are not staged under C:\cts, or the package has no RusticlOpenCL_arm64.dll; copy the CTS build there before running this slice'
          Quote = '^CTS-PRINTF-MISSING ' }
      )
      Checks   = @(
        @{ Id = 'run'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-PRINTF-RUN ' }
        # 总结行：通过数等于运行的项数（反向引用），即没有一项 FAILED。
        @{ Id = 'passed'; From = 'cts'; Kind = 'match'; Pattern = '^PASSED ([0-9]+) of \1 tests\.\s*$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-PRINTF-EXIT 0$' }
        @{ Id = 'tests'; From = 'cts'; Kind = 'info'; Pattern = '^\S+ (passed|FAILED|test not supported)\s*$' }
        @{ Id = 'subtests'; From = 'cts'; Kind = 'info'; Pattern = '^(PASSED|FAILED) [0-9]+ of [0-9]+ sub-tests\.' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
    # math-repeat：Math 组（math_brute_force/test_bruteforce -w）里出过问题的那十一个函数（testing.md "Math 组"一节的
    # 短复现），缺省多线程（每个进程 8 条工作线程队列加 1 条 gQueue），连跑三次。11-07 的一次运行在抢占后重提交的
    # 作业上出过近零地址 0xab00 的读页错误、进程退出时每段 6 行 FATAL_FAULT (... none in flight)，成因未定；三次都
    # 不出这两类行、每次全部 PASS 才算通过。整组两段各 106 个子测试是长测，不进这一片。
    @{
      Name     = 'math-repeat'
      Seconds  = 900
      Why      = 'three multithreaded runs of the eleven Math functions that failed before (testing.md, Math group): each function takes ten seconds to a minute under -w, so one run takes a few minutes; budget 900 s for three'
      Parts    = @('opencl')
      Steps    = @(
        @{ Name = 'math'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
          Repeat = @{ Count = 3; Why = 'the 11-07 page fault and FATAL_FAULT lines appeared once in several runs; three clean multithreaded runs are the release condition of this known defect' }
          Args = @('-NoProfile', '-Command',
            'function Get-PeMachine($p) { try { $b = [IO.File]::ReadAllBytes($p); $o = [BitConverter]::ToInt32($b, 0x3c); [int][BitConverter]::ToUInt16($b, $o + 4) } catch { 0 } }; $cts = @(Get-ChildItem -LiteralPath "C:\cts" -Recurse -Filter "test_bruteforce.exe" -ErrorAction SilentlyContinue | Where-Object { (Get-PeMachine $_.FullName) -eq 0xAA64 }) | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $cts) { "CTS-MATH-MISSING no ARM64 test_bruteforce.exe under C:\cts"; exit 3 }; $icd = "{pkg}\wddm\RusticlOpenCL_arm64.dll"; if (-not (Test-Path -LiteralPath $icd)) { "CTS-MATH-MISSING no RusticlOpenCL_arm64.dll in the package"; exit 3 }; $env:OCL_ICD_FILENAMES = $icd; Remove-Item Env:\CL_TEST_SINGLE_THREADED -ErrorAction SilentlyContinue; "CTS-MATH-RUN " + $cts.FullName; Set-Location -LiteralPath $cts.DirectoryName; & $cts.FullName -w erf erfc half_log log fmod hypot isgreater ceil cospi exp2 fabs 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE; "CTS-MATH-EXIT " + $code; exit $code') }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'math-1'; Present = @('(?m)^CTS-MATH-MISSING ')
          Text = 'the ARM64 CTS artifacts are not staged under C:\cts, or the package has no RusticlOpenCL_arm64.dll; copy the CTS build there before running this slice'
          Quote = '^CTS-MATH-MISSING ' }
      )
      Checks   = @(
        @{ Id = 'run'; From = 'math'; Kind = 'info'; Pattern = '^CTS-MATH-RUN '; Repeat = 'all' }
        @{ Id = 'exit'; From = 'math'; Kind = 'match'; Pattern = '^CTS-MATH-EXIT 0$' }
        @{ Id = 'passed'; From = 'math'; Kind = 'match'; Pattern = '^PASSED ([0-9]+) of \1 tests\.\s*$' }
        @{ Id = 'fault'; From = 'math:klog'; Kind = 'absent'; Pattern = '(FATAL_FAULT|page fault|0x0+ab00\b)'; Repeat = 'all' }
        @{ Id = 'klog'; From = 'math:klog'; Kind = 'klog-clean'; Repeat = 'all' }
        @{ Id = 'summary'; From = 'math'; Kind = 'info'; Pattern = '^(PASSED|FAILED) [0-9]+ of [0-9]+ (sub-)?tests\.'; Repeat = 'all' }
      )
    }
  )
}
