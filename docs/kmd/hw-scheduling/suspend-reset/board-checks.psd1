# 上下文挂起恢复与引擎复位的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“引擎复位窗口里的挂起完成与硬件队列页错误”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-HWS-SUSP'
  Title   = 'Hardware scheduling: suspend completions and hw queue page faults are held in the engine reset window'
  Minutes = 15
  Visible = 'none'
  Slices  = @(
    # 复位窗口里压住挂起完成与硬件队列页错误、关窗之后补报：读数只记录，判据是没有 0x119 引起的意外重启、
    # 没有新的页错误与新的 E 级行。判死要打开硬件调度（HwSch 缺省 1，不写与缺省相同的开关；Needs 核对参数键为 1，
    # 同一批里各开关组的收尾已按原值恢复并重载设备）。
    # 读数 1：判死原因不取 1（原因 1 由驱动在 ResetHwEngine 内自行复位），系统升级为整卡复位，
    #   记整卡复位前后系统了结提交与清理期的行。
    # 读数 2：判死原因 1，走引擎级复位，记复位窗口与补报的行。窗口里有没有在途挂起随时序而定，
    #   不把抓到 held 行作为必过项。
    # 读数 3：最后停用再启用一次 GPU 设备，看调度日志缓冲的解除与重设。
    @{
      Name     = 'cleanup'
      Minutes  = 16
      Seconds  = 135
      Why      = 'diagnostic (reset window): measured 105 s on the board while the HwSch switch still cost two GPU device restarts (set and restore); the switch is gone now and the slice starts on the batch-restored default HwSch = 1, so 135 s keeps room for the adapter-reset and engine-reset gpudiag reads with their kmtsmoke runs and one GPU device disable and enable'
      Needs    = @( @{ Fact = 'reg:Parameters\HwSch'; Equals = 1; Unmet = 'INVALID'
                      Text = 'Parameters\HwSch is 1 on the board, the driver default, so the loaded device instance runs with hardware scheduling on' } )
      Steps    = @(
        # 硬件调度取缺省的 HwSch = 1，不写与缺省相同的开关；Needs 已核对参数键为 1，设备实例载入时即读它。不用一次性
        # 开关 2：驱动把一次性开关写回的 0 放在持久状态键，那个值只在参数键仍是 2 时作数，参数键不是 2 时驱动加载时删掉
        # 它、改读参数键；而持久状态键里的值用户态删不掉（开发板实测：删后仍剩 1 个，驱动报 held at 0 by the persistent
        # state），再写 2 会一直被压成 0。
        # gpudiag.ps1 开头是 #Requires -Version 7.0：Windows PowerShell 5.1 下报 ScriptRequiresUnmatchedPSVersion、
        # 输出为空，等不到要抓的行。这两步改用 pwsh 7，它不在 PATH 里，写明绝对路径。
        @{ Name = 'adapter'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\gpudiag.ps1'' engine fault 2; Start-Sleep -Seconds 2; & ''{pkg}\kmtsmoke-arm64.exe'' -Timeout 10000 | Out-Null; Start-Sleep -Seconds 45; ''ADAPTER-RESET-DONE''; exit 0') }
        @{ Name = 'engine'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\gpudiag.ps1'' engine fault 1; Start-Sleep -Seconds 2; & ''{pkg}\kmtsmoke-arm64.exe'' -Timeout 10000 | Out-Null; Start-Sleep -Seconds 30; ''ENGINE-RESET-DONE''; exit 0') }
        # 读数 3：停用再启用一次 GPU 设备。适配器拆除时系统先解除调度日志缓冲（条目数 0、CPU 指针为空），这一步早于
        #   StopDevice；设备回到问题码 0、状态 OK 之后，系统对硬件调度节点重设缓冲。
        #   停用再启用会卸载并重新载入驱动，重载时重读 HwSch：参数键仍是 1，重载后照样开硬件调度，系统重设缓冲。
        @{ Name = 'device'; Action = 'disable-enable'; TimeoutSec = 120 }
      )
      Checks   = @(
        # 读数 1（只记录）：系统在升级整卡复位之前替已交出的提交写栅栏，复位窗口里那一笔丢弃；清理期走完。
        @{ Id = 'adapter.dropped'; From = 'adapter:klog'; Kind = 'info'; Pattern = 'hwq: system context submit fence [0-9]+ dropped' }
        @{ Id = 'adapter.fence'; From = 'adapter:klog'; Kind = 'info'; Pattern = 'hwq: kernel fence #[0-9]+: write' }
        @{ Id = 'adapter.registry'; From = 'adapter:klog'; Kind = 'info'; Pattern = 'registry slot [0-9]+ .*never executed' }
        @{ Id = 'adapter.restart'; From = 'adapter:klog'; Kind = 'info'; Pattern = 'tdr: RestartFromTimeout' }
        # 读数 2（只记录）：引擎级复位的窗口与补报行。关窗那一行两种结局（压住过 / 没压住）都会写。
        @{ Id = 'engine.window'; From = 'engine:klog'; Kind = 'match'; Pattern = 'reset hw engine node 0: completion reports of this node are held until ResumeHwEngine' }
        @{ Id = 'engine.closed'; From = 'engine:klog'; Kind = 'match'; Pattern = 'resume hw engine node 0: reset window closed' }
        @{ Id = 'engine.held'; From = 'engine:klog'; Kind = 'info'; Pattern = 'SUSPEND_CONTEXT_COMPLETED' }
        @{ Id = 'engine.fault'; From = 'engine:klog'; Kind = 'info'; Pattern = 'HWQUEUE_PAGE_FAULTED' }
        # 读数 3（判据）：停用设备时有解除行，没有以条目数 0 拒绝的旧行；启用后有新的设置行。
        @{ Id = 'device.released'; From = 'device:klog'; Kind = 'match'; Pattern = 'I hwq: scheduling log buffer released' }
        @{ Id = 'device.notreleased'; From = 'device:klog'; Kind = 'absent'; Pattern = 'W hwq: set scheduling log buffer on adapter .*entries 0, .*-> STATUS_NOT_IMPLEMENTED' }
        @{ Id = 'device.hwsch'; From = 'device:klog'; Kind = 'match'; Pattern = 'hwsch: hardware scheduling declared on node 0' }
        @{ Id = 'device.set'; From = 'device:klog'; Kind = 'match'; Pattern = 'hwq: scheduling log buffer set on adapter' }
        # 解除行在 engine: stop 之前：运行器的 match 按行判，表达不了两行的先后，这一行只记录，由人工看时间戳。
        @{ Id = 'device.stop'; From = 'device:klog'; Kind = 'info'; Pattern = 'engine: stop \(.*\) from ' }
        # 判据：没有新的页错误，也没有新的 E 级行。不计的是注入与复位本身写的行：注入那一刻的
        #   "reset: <原因>: engine faulted, completions stopped, waiting for the VidSch TDR"、作业超时上报
        #   GPU_ENGINE_TIMEOUT、整卡复位的 tdr: ResetFromTimeout；读数 1 另不计 ResetHwEngine 按设计失败、
        #   交系统升级整卡复位的那一行（"engine reset round <n> step <m> … the OS escalates to an adapter reset"）。
        #   读数 2 的引擎级复位应当成功，那一行在读数 2 里照样算 E 行。
        @{ Id = 'adapter.pagefault'; From = 'adapter:klog'; Kind = 'absent'; Pattern = 'vm: unhandled page fault|hwq: HWQUEUE_PAGE_FAULTED va' }
        @{ Id = 'adapter.elog'; From = 'adapter:klog'; Kind = 'absent'; Pattern = '^\[\s*[0-9.]+\]\s+E\s(?!.*(GPU_ENGINE_TIMEOUT|tdr: ResetFromTimeout|engine faulted, completions stopped, waiting for the VidSch TDR|engine reset round [0-9]+ step [0-9]+ .*the OS escalates to an adapter reset))' }
        @{ Id = 'engine.pagefault'; From = 'engine:klog'; Kind = 'absent'; Pattern = 'vm: unhandled page fault|hwq: HWQUEUE_PAGE_FAULTED va' }
        @{ Id = 'engine.elog'; From = 'engine:klog'; Kind = 'absent'; Pattern = '^\[\s*[0-9.]+\]\s+E\s(?!.*(GPU_ENGINE_TIMEOUT|tdr: ResetFromTimeout|engine faulted, completions stopped, waiting for the VidSch TDR))' }
      )
    }
  )
}
