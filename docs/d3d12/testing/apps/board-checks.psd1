# 应用与样例的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。改动到模块的对应取自同目录 README.md 的“代码位置”一览（第 7 行）。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-TEST-APPS'
  Title   = 'The two DXR samples build their state objects, render and exit with RESULT pass'
  Minutes = 1
  # none 表示不出画面。出画面时改为 static 或 slow，并在 README.md 写明画面内容。
  Visible = 'none'
  # 改动到模块的对应：同目录 README.md 的"代码位置"是一行列举而不是表格，判据文件自己写明这几处。
  Paths   = @(
    'tools/d12apps/'
    'tools/board/d12-apps.ps1'
    'tools/board/d12-godot/'
    'tools/test/test-d12-apps.ps1'
  )
  Slices  = @(
    @{
      Name     = 'dxr'
      Seconds  = 180
      Why      = 'measured on the board (package 30.0.1207.857): 153.5 s in all; two prepare steps, then two samples of 20 s each run in session 1 with the window close wait and two kernel log reads of about 28000 lines each'
      # 两个样例各出一个窗口：hello 是静止的画面，lighting 的光照方向与相机缓慢连续地转。
      Visible  = 'slow'
      Screen   = 'Two sample windows in turn: a still RGB ray-traced triangle on black, then a white cube under a slowly turning red light.'
      Minutes  = 2
      # 样例在会话 1 运行（运行器自己转过去），没有控制台用户时判不了画面与关窗。
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the runner starts the sample in session 1 and closes its window there)' }
      )
      Switches = @()
      Steps    = @(
        # prepare 从驱动包的 d12-samples\ 取两个样例（出包时由 tools\d12apps\pack-d12-samples.ps1 拷入），
        # 拷到工作位置并核对，SOURCE.txt 须记着补过初始化；只准备本切片的两个样例，不碰其余样例。
        # 不取板上另放的产物目录：那份不随出包更新。
        @{ Name = 'prepare-hello'; Action = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'prepare', 'dxr-hello-world', '-PkgDir', '{pkg}\d12-samples'); TimeoutSec = 60 }
        @{ Name = 'prepare-lighting'; Action = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'prepare', 'dxr-simple-lighting', '-PkgDir', '{pkg}\d12-samples'); TimeoutSec = 60 }
        # 运行器缺省跑 20 秒后关窗、10 秒内等退出，另取截屏与内核日志段落；这里留出余量。
        @{ Name = 'hello'; Action = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'run', 'dxr-hello-world'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'lighting'; Action = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d12-apps.ps1', 'run', 'dxr-simple-lighting'); TimeoutSec = 180; KernelLog = $true }
      )
      Checks   = @(
        # PREP <名字> ok：产物齐、没有顶替系统运行时的 DLL、SOURCE.txt 记着补过初始化；行内带 exe 的 SHA256。
        @{ Id = 'prepared-hello'; From = 'prepare-hello'; Kind = 'match'; Pattern = '^PREP dxr-hello-world ok( |$)' }
        @{ Id = 'prepared-lighting'; From = 'prepare-lighting'; Kind = 'match'; Pattern = '^PREP dxr-simple-lighting ok( |$)' }
        # 末行 APP <名字> RESULT pass：运行器的判定里已经含正常关窗与退出码 0、本进程的用户态日志有
        # 放行行 d3d12 on: <来源> 且没有拒绝行与设备移除、应用程序事件日志没有 1000/1001 崩溃事件、运行期间的内核日志没有
        # 超时恢复与页错误行、关窗前的截屏主色既不是纯黑也不是桌面背景色。因此 pass 一并代表这些项。
        @{ Id = 'hello.result'; From = 'hello'; Kind = 'match'; Pattern = '^APP dxr-hello-world RESULT pass( |$)' }
        @{ Id = 'lighting.result'; From = 'lighting'; Kind = 'match'; Pattern = '^APP dxr-simple-lighting RESULT pass( |$)' }
        # 运行期间的内核日志段落再核一遍：没有 E 行，也没有页错误与超时恢复事件。
        @{ Id = 'hello.klog'; From = 'hello:klog'; Kind = 'klog-clean' }
        @{ Id = 'lighting.klog'; From = 'lighting:klog'; Kind = 'klog-clean' }
        # 程序自己打印的画面说明只记录，用于与 README.md 清单里的两行对照。
        @{ Id = 'hello.picture'; From = 'hello'; Kind = 'info'; Pattern = '^picture: ' }
        @{ Id = 'lighting.picture'; From = 'lighting'; Kind = 'info'; Pattern = '^picture: ' }
      )
    }
  )
}
