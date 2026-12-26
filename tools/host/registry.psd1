# tools\host\registry.psd1：运行器电脑侧步骤（host-run / host-agent，G7）的登记清单。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 安全边界：
#   1. board-exec.ps1 的 host-run 与 host-agent 只允许按名称运行本文件 Programs 中登记的程序；
#      未登记的名称、带路径分隔符/盘符/.. 的名称，或解析后越出仓库 tools/host/（及首批已登记的 tools/board/）
#      边界的路径一律拒收判 INVALID，绝不启动子进程。
#   2. Path 相对仓库根目录，使用正斜杠；Kind 仅认 'ps1'、'python'、'exe'。
#   3. Agent = $true 表示该程序允许以 Action = 'host-agent' 后台起停；StopArgs 为停止与恢复设置的缺省参数
#      （可在步骤上覆盖，切片结束含超时/失败/异常/中断时于 finally 路径自动调用）。
@{
  Schema   = 1
  Programs = @{
    'dflip-decode.ps1' = @{
      Kind        = 'ps1'
      Path        = 'tools/board/dflip-decode.ps1'
      Description = 'Decode ETW dflip trace on the host PC (G7 / V1).'
      Agent       = $false
    }
    'linkr-pix.py' = @{
      Kind        = 'python'
      Path        = 'tools/board/linkr-pix.py'
      Description = 'Capture image pixel judge and capture.target identifier (G7 / G8).'
      Agent       = $false
    }
    'rtw89win-thru.ps1' = @{
      Kind        = 'ps1'
      Path        = 'tools/host/rtw89win-thru.ps1'
      Description = 'Host-side bidirectional throughput helper for Wi-Fi Direct / SoftAP (G7 / M9).'
      Agent       = $false
    }
    'mira-rx' = @{
      Kind        = 'exe'
      Path        = 'tools/host/mira-rx/mira-rx.exe'
      Description = 'Host-side Miracast receiver agent (G7 / M5).'
      Agent       = $true
      StopArgs    = @('stop')
    }
    'wfd-peer.ps1' = @{
      Kind        = 'ps1'
      Path        = 'tools/host/wfd-peer.ps1'
      Description = 'Host-side Wi-Fi Direct advertisement and peer watcher agent (G7 / M9).'
      Agent       = $true
      StopArgs    = @('-Stop')
    }
    'adb-helper.ps1' = @{
      Kind        = 'ps1'
      Path        = 'tools/host/adb-helper.ps1'
      Description = 'Host-side registered adb helper (G7 / M9).'
      Agent       = $false
    }
    'tdr-quiet.ps1' = @{
      Kind        = 'ps1'
      Path        = 'tools/host/tdr-quiet.ps1'
      Description = 'Read a step kernel log on the host PC: longest gap of node progress before the OS TDR (KMD-RCV-TDR / KMD-RCV-ENG premise).'
      Agent       = $false
    }
    'host-stub.ps1' = @{
      Kind        = 'ps1'
      Path        = 'tools/host/host-stub.ps1'
      Description = 'Self-test host-run / host-agent stub (token/evidence echo, ready line, child process, settings restore).'
      Agent       = $true
      StopArgs    = @('-Mode', 'stop')
    }
  }
}
