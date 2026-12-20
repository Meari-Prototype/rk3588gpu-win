# 可扫描内存段的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-MEM-SCAN'
  Title   = 'Scanout segment: the GPU firmware boots after every PnP restart of the GPU device'
  Minutes = 1
  Visible = 'none'
  Slices  = @(
    # 经 PnP 重启 GPU 设备之后固件都能起来：连续三次重启（Repeat = 3）与一次停用再启用，设备都回到 OK。
    # 三次重启的理由：第 1 次覆盖开机后首次交回，第 2 次覆盖重启后交回并覆写设备硬件键下的
    # RkgVopMmuHandback\Last，第 3 次对齐多轮连续重启的复现窗口；随后一次 disable-enable 覆盖停用再启用路径。
    # 修复后的期望行：每次都有 fw: MCU booted after …，交回那一行写 (force reset mask 0x0)——没有组带着页错误被强制复位。
    # 禁止行：固件启动失败与"组带着页错误被强制复位"两类，任何一步出现即判不通过。
    #   交还时把交回记录写进设备硬件键下的易失子键（子键 RkgVopMmuHandback、值 Last、REG_BINARY），写失败会单独写一行 'W'；
    #   它也在禁止行里：这一步写了才谈得上固件启动失败时那一行能读出上一次交还的现场。
    # 修复之前这一路的现场：停设备交还时 grp0 的缺页被强制复位清掉，之后 fw: Failed to boot MCU。
    # 造条件的办法（注入开关值 2）不写进本切片：本切片在不开注入的常态下也要通过。
    @{
      Name    = 'pnp-restart'
      Minutes = 1
      # 开发板实测 29.9 s（包 30.0.1208.30）：连续 3 次 restart-gpu、1 次 disable-enable 与 1 次 pnp-check。
      Seconds = 45
      Why     = 'restart under test: verifies GPU firmware boot and clean vop_mmu handback across three consecutive PnP restarts and one disable-enable cycle (measured 29.9 s on the board, package 30.0.1208.30)'
      Steps   = @(
        @{ Name = 'r'; Action = 'restart-gpu'
          Repeat = @{ Count = 3; Why = 'covers boot-to-restart handback (1st), restart-to-restart overwriting RkgVopMmuHandback\Last (2nd), and a third consecutive PnP restart cycle matching the multi-restart window' } }
        @{ Name = 'de'; Action = 'disable-enable' }
        @{ Name = 'state'; Action = 'pnp-check' }
      )
      Checks  = @(
        @{ Id = 'r{iter}.booted'; From = 'r:klog'; Kind = 'match'; Pattern = 'fw: MCU booted after' }
        @{ Id = 'r{iter}.mask0'; From = 'r:klog'; Kind = 'match'; Pattern = 'vopmmu: paging off: grp0 status .*\(force reset mask 0x0\)' }
        @{ Id = 'r{iter}.boot'; From = 'r:klog'; Kind = 'absent'; Pattern = 'Failed to boot MCU|MCU could not be stopped after a failed FW_START' }
        @{ Id = 'r{iter}.handback'; From = 'r:klog'; Kind = 'absent'; Pattern = 'cleared by force reset during handback' }
        @{ Id = 'r{iter}.store'; From = 'r:klog'; Kind = 'absent'; Pattern = 'the handback record was NOT written to the device key' }
        @{ Id = 'de.booted'; From = 'de:klog'; Kind = 'match'; Pattern = 'fw: MCU booted after' }
        @{ Id = 'de.mask0'; From = 'de:klog'; Kind = 'match'; Pattern = 'vopmmu: paging off: grp0 status .*\(force reset mask 0x0\)' }
        @{ Id = 'de.boot'; From = 'de:klog'; Kind = 'absent'; Pattern = 'Failed to boot MCU|MCU could not be stopped after a failed FW_START' }
        @{ Id = 'de.handback'; From = 'de:klog'; Kind = 'absent'; Pattern = 'cleared by force reset during handback' }
        @{ Id = 'de.store'; From = 'de:klog'; Kind = 'absent'; Pattern = 'the handback record was NOT written to the device key' }
      )
    }
  )
}
