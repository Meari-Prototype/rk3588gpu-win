# 接口版本的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“上板读数：能力结构与特性”一节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-LC-UPG'
  Title   = 'Interface level: the OS answers the WDDM 2.7 capability structure and every driver feature query'
  Minutes = 1
  # 两个子命令只查询，不建窗口、不改开关。
  Visible = 'none'
  Slices  = @(
    # kmtprobe wddmcaps 与 features（testing.md“上板读数”一表的前两行）：2.7 的能力结构查不到判 FAIL，2.9～3.1 查不到
    # 只记 INFO；特性表 13 项各问一次，调用失败判 FAIL。读数由驱动档位与系统决定，两种档位的包上都能运行（Package any），
    # 判据只要求系统答得出来，字段的取值只记录。内核态 CPU 事件的 3 号在 3.0 起的两档都打开（KMD-UAPI-CPUEV 的
    # 验证记录），按它核一行。
    @{
      Name    = 'caps-features'
      Package = 'any'
      Seconds = 30
      Steps   = @(
        @{ Name = 'wddmcaps'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('wddmcaps'); TimeoutSec = 30; KernelLog = $true }
        @{ Name = 'features'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('features'); TimeoutSec = 30; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'wddmcaps.result'; From = 'wddmcaps'; Kind = 'probe-result' }
        @{ Id = 'caps27'; From = 'wddmcaps'; Kind = 'match'; Pattern = '^WDDMCAPS 2\.7 adapter=\S+ ours=1 HwSchSupported=[01] HwSchEnabled=[01] HwSchEnabledByDefault=[01] ' }
        @{ Id = 'caps.newer'; From = 'wddmcaps'; Kind = 'info'; Pattern = '^WDDMCAPS (2\.9|3\.0|3\.1) |caps=(2\.9|3\.0|3\.1) nt=' }
        @{ Id = 'features.result'; From = 'features'; Kind = 'probe-result' }
        @{ Id = 'features.count'; From = 'features'; Kind = 'match'; Count = 13; Pattern = '^FEATURE id=\d+ name=\S+ version=\d+ enabled=[01] known=[01] drv=[01] cfg=[01] raw=0x' }
        @{ Id = 'feature3'; From = 'features'; Kind = 'match'; Pattern = '^FEATURE id=3 name=KMD_SIGNAL_CPU_EVENT version=1 enabled=1 known=1 drv=1 cfg=1 ' }
        @{ Id = 'features.all'; From = 'features'; Kind = 'info'; Pattern = '^FEATURE id=' }
        @{ Id = 'klog'; From = 'features:klog'; Kind = 'klog-clean' }
      )
    }
    # 两行级别与包声明的一致性（testing.md“上板读数”一表中回归 T4b-W 的第一条：加载行与 `start device:` 行的级别
    # 对期望值）。期望值不写死档位：包版本号的第一段就是这一级的 WDDM 版本号（testing.md“按级别生成驱动包”一节），
    # 从板上包的 build-info.txt 读出，与驱动在加载行和 StartDevice 行报出的级别逐个相等。两行由同一次 GPU 设备重启用出：
    # 级别在加载时选定，只能靠重新加载观察；本次只要这一对结论行，不写注册表开关。
    @{
      Name    = 'level-lines'
      Minutes = 2
      Seconds = 90
      Why     = 'subject under test: the DDI level is chosen when the driver loads, so the slice restarts the GPU device once (about 25 s on the board) to get the load line and the start-device line of this load, after one pwsh read of build-info.txt.'
      Steps   = @(
        @{ Name = 'pkg'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Capture = @(
             @{ Name = 'ddi'; Pattern = '^DDIUPG version=\S+ ddi=(?<value>\d+)$'
                Premise = 'the driver package on the board carries build-info.txt with the version line whose first segment is the WDDM level of this package.' }
           )
           Args = @('-NoProfile', '-Command',
             '$t = @(Get-Content -LiteralPath ''{pkg}\build-info.txt'' -ErrorAction SilentlyContinue | Where-Object { $_ -match ''^version\s+(\S+)'' });',
             'if ($t.Count -lt 1) { ''DDIUPG no version line in build-info.txt''; exit 1 };',
             '$v = ([regex]''^version\s+(\S+)'').Match($t[0]).Groups[1].Value;',
             '''DDIUPG version='' + $v + '' ddi='' + $v.Split(''.'')[0]') }
        @{ Name = 'restart'; Action = 'restart-gpu' }
      )
      Extract  = @(
        # 加载行：`[秒.微秒] I rk3588gpu <版本> loaded (WDDM <级别> interface 0x<…> …, ABI <n>, build <…>)`。
        # 取不到不算被测功能的错：两行来自这一次重装的驱动，读不到说明这一段内核日志没对齐。
        @{ Name = 'load'; From = 'restart:klog'
           Premise = 'the driver prints its WDDM level in the load line of this GPU device restart.'
           Pattern = 'rk3588gpu \S+ loaded \(WDDM (?<major>\d+)\.(?<minor>\d+) interface 0x' }
        # 设备启动行：`I start device: rk3588gpu <版本> (WDDM <级别>, driver interface version 0x<…>), LUID …`。
        @{ Name = 'dev'; From = 'restart:klog'
           Premise = 'the driver prints its WDDM level in the start-device line of this GPU device restart.'
           Pattern = 'I start device: rk3588gpu \S+ \(WDDM (?<major>\d+)\.(?<minor>\d+), driver interface version 0x' }
      )
      Checks   = @(
        @{ Id = 'pkg.reading'; From = 'pkg'; Kind = 'info'; Pattern = '^DDIUPG ' }
        @{ Id = 'load.level'; ForEach = 'load'; Kind = 'value'; Value = '{major}*10+{minor}'; Equals = '{ddi}' }
        @{ Id = 'dev.level'; ForEach = 'dev'; Kind = 'value'; Value = '{major}*10+{minor}'; Equals = '{ddi}' }
        @{ Id = 'load.same'; ForEach = 'load'; From = 'restart:klog'; Kind = 'match'
           Pattern = 'start device: rk3588gpu \S+ \(WDDM {major}\.{minor}, driver interface version 0x' }
        @{ Id = 'levels'; From = 'restart:klog'; Kind = 'info'; Pattern = '\(WDDM \d+\.\d+' }
      )
    }
  )
}
