# 内核态 CPU 事件的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md“开发板测试”的第 1～4 小节与“判据”一节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# kmtprobe cpuevent 只建事件、同步对象并发 Escape，不画任何画面；不带 -reset，不复位 GPU 引擎。每片末尾重启一次
# GPU 设备，读停止设备时的两行（testing.md“开发板测试”第 4 小节）：探针退出前销毁了对象，"objects still registered at stop
# device" 一行不应出现。重启时桌面黑一次（P0 允许的每次设备重启一次），不需要人在场。
@{
  Schema  = 2
  Module  = 'KMD-UAPI-CPUEV'
  Title   = 'Kernel-mode CPU events: kmtprobe cpuevent passes every step and no object is left registered at stop device'
  Minutes = 2
  Visible = 'none'
  Slices  = @(
    # 3.0 档（基线包）：各步 ok，内核日志三行 I，停止设备时链上没有剩余对象。
    @{
      Name    = 'stop-objects'
      Seconds = 60
      Why     = 'subject under test: the two cpu event lines checked here are written only when the device stops (testing.md, board test step 4), so the slice restarts the GPU device once after kmtprobe cpuevent'
      Steps   = @(
        @{ Name = 'probe'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('cpuevent'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'stop'; Action = 'restart-gpu' }
      )
      Extract = @(
        @{ Name = 'destroyed'; From = 'probe:klog'; Pattern = 'ddi: DestroyCpuEvent object \S+ \(dxg event \S+, (?<sig>\d+) signal\(s\)\)' }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'probe'; Kind = 'probe-result' }
        @{ Id = 'caps'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: caps ok caps=0x[0-9A-F]+ kmd_cpu_event=1' }
        @{ Id = 'syncobject'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: syncobject ok .*type=4 signal_by_kmd=1' }
        @{ Id = 'fire'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: fire ok matched=0 wait=signal ' }
        @{ Id = 'single'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: single ok wait=timeout ' }
        @{ Id = 'reserved'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: reserved_usage ok usage0=0x2C nt=' }
        @{ Id = 'after'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: after_destroy ok matched=0 wait=timeout' }
        @{ Id = 'nofail'; From = 'probe'; Kind = 'absent'; Pattern = '^cpuevent: \S+ FAIL' }
        @{ Id = 'create'; From = 'probe:klog'; Kind = 'match'; Pattern = 'I ddi: CreateCpuEvent object \S+ \(kmd device handle ' }
        @{ Id = 'usage'; From = 'probe:klog'; Kind = 'match'; Pattern = 'I escape: CPUEVENTUSAGE object \S+ \(device \S+, kinds 0xc, group filter 0\)' }
        @{ Id = 'signals'; ForEach = 'destroyed'; Kind = 'value'; Value = '{sig}'; Min = 1 }
        @{ Id = 'signalfail'; From = 'probe:klog'; Kind = 'absent'; Pattern = 'DxgkCbSignalEvent -> 0x' }
        @{ Id = 'leftover'; From = 'stop:klog'; Kind = 'absent'; Pattern = 'objects still registered at stop device' }
        @{ Id = 'dropped'; From = 'stop:klog'; Kind = 'info'; Pattern = 'cpu event: stop device dropped ' }
      )
    }
    # 3.2 档：同一组判据，另核特性表的 3 号在这一档同样打开（testing.md“开发板测试”第 1 小节“3.0 与 3.2 档各看一次”）。
    # Package = 'wddm32'：板上装的是级别 32 的包时才运行，换档位包装这一档。
    @{
      Name    = 'level32'
      Package = 'wddm32'
      Seconds = 60
      Why     = 'subject under test: the two cpu event lines checked here are written only when the device stops (testing.md, board test step 4), so the slice restarts the GPU device once after kmtprobe cpuevent'
      Steps   = @(
        @{ Name = 'features'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('features'); TimeoutSec = 30; KernelLog = $true }
        @{ Name = 'probe'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('cpuevent'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'stop'; Action = 'restart-gpu' }
      )
      Extract = @(
        @{ Name = 'destroyed'; From = 'probe:klog'; Pattern = 'ddi: DestroyCpuEvent object \S+ \(dxg event \S+, (?<sig>\d+) signal\(s\)\)' }
      )
      Checks  = @(
        @{ Id = 'features.result'; From = 'features'; Kind = 'probe-result' }
        @{ Id = 'feature3'; From = 'features'; Kind = 'match'; Pattern = '^FEATURE id=3 name=KMD_SIGNAL_CPU_EVENT version=1 enabled=1 known=1 drv=1 cfg=1 ' }
        @{ Id = 'result'; From = 'probe'; Kind = 'probe-result' }
        @{ Id = 'caps'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: caps ok caps=0x[0-9A-F]+ kmd_cpu_event=1' }
        @{ Id = 'syncobject'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: syncobject ok .*type=4 signal_by_kmd=1' }
        @{ Id = 'fire'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: fire ok matched=0 wait=signal ' }
        @{ Id = 'single'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: single ok wait=timeout ' }
        @{ Id = 'reserved'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: reserved_usage ok usage0=0x2C nt=' }
        @{ Id = 'after'; From = 'probe'; Kind = 'match'; Pattern = '^cpuevent: after_destroy ok matched=0 wait=timeout' }
        @{ Id = 'nofail'; From = 'probe'; Kind = 'absent'; Pattern = '^cpuevent: \S+ FAIL' }
        @{ Id = 'create'; From = 'probe:klog'; Kind = 'match'; Pattern = 'I ddi: CreateCpuEvent object \S+ \(kmd device handle ' }
        @{ Id = 'usage'; From = 'probe:klog'; Kind = 'match'; Pattern = 'I escape: CPUEVENTUSAGE object \S+ \(device \S+, kinds 0xc, group filter 0\)' }
        @{ Id = 'signals'; ForEach = 'destroyed'; Kind = 'value'; Value = '{sig}'; Min = 1 }
        @{ Id = 'signalfail'; From = 'probe:klog'; Kind = 'absent'; Pattern = 'DxgkCbSignalEvent -> 0x' }
        @{ Id = 'leftover'; From = 'stop:klog'; Kind = 'absent'; Pattern = 'objects still registered at stop device' }
        @{ Id = 'dropped'; From = 'stop:klog'; Kind = 'info'; Pattern = 'cpu event: stop device dropped ' }
      )
    }
  )
}
