# 设备创建与函数表的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明：本文件头与 docs\d3d9\device\README.md 的"TrackMania 第一帧后退出"一节。
# 按切片组织：引用写 'D9-DEV-CREAT:trackmania'，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D9-DEV-CREAT'
  Title   = 'TrackMania (D3D9) keeps its window at 15 s and presents more than one frame'
  Minutes = 2
  # 游戏窗口有画面：启动时的黑帧、商标画面与主菜单，进赛道之前相机不动。
  # 已确认这个游戏不会频闪（docs\d3d9\testing\apps\testing.md 的"画面说明"），按慢速变化写。
  Visible = 'slow'
  Screen  = 'The TrackMania window: a black frame, then the startup screens and the main menu; the camera stays still until a track loads.'
  Paths   = @(
    'tools/board/d9-apps.ps1'
    'tools/test/test-d9-apps.ps1'
    'docs/d3d9/testing/apps/testing.md'
  )
  Slices  = @(
    # 游戏在第一帧之后销毁设备、以退出码 0 退出（Rename 恒回 S_OK 之后仍如此）。
    # 本片判两件能分开"驱动没给画面"与"游戏自己退出"的事：15 秒时游戏窗口还在、本进程到内核的
    # 呈现次数大于 1。驱动日志（适配器/建设备/退出追踪/失败码记录）与窗口列表只记录，读法与逐项对照见
    # docs\d3d9\device\README.md 的"TrackMania 第一帧后退出"。
    @{
      Name    = 'trackmania'
      Minutes = 4
      # 预算：开发板实测整片 200 秒（包 30.26.1214.2046）。游戏本身跑满 30 秒时限后被结束，连同转到会话 1 的
      # 计划任务共 43 秒；其余是安装检查、查询适配器、截图与窗口采样的会话 1 工作进程、取内核日志段与收集输出。
      # 按实测留两成余量。
      Seconds = 240
      Why     = 'measured on the board: the slice took 200 s (the game ran its 30 s limit and was ended, 43 s with the hand-off to session 1; the rest is the install check, the adapter query, the session-1 snapshot and window sampling, the kernel log segment and output collection); 240 s leaves a fifth of room'
      # 程序在会话 1 运行（d9-apps.ps1 经一次性计划任务转过去），画面判读与首启的系统提示也在那一侧。
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the runner starts the game in session 1 and samples the window list there)' }
      )
      Steps   = @(
        # 已装则只写一行 PREP tmnf skip；没装时从 C:\rock5t\apps\d3d9\ 的安装器静默装。
        @{ Name = 'prepare'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d9-apps.ps1', 'prepare', 'tmnf'); TimeoutSec = 120 }
        # 运行 30 秒：游戏自己退出（退出码 0、约 26 秒，开发板实测）时提前结束，本进程的退出码与时刻
        # 照样记进输出。WinListAtSec 在第 5、10、15 秒各列一次会话 1 的可见顶层窗口，判"15 秒时窗口还在"
        # 与"前台是不是系统提示"（防火墙询问、TmForever Network check）都用它。
        # 游戏自己的"网络检验"对话框（顶层窗口类 '#32770'、标题 'TmForever 网络检验'）由 run 的自动确认
        # 过掉：同一个 cmd 行里另起一个 dismiss 进程，按类名与标题认框、用 UI Automation 点它的确定/重试
        # 按钮（UIA 取不到时给按钮子窗口发 BM_CLICK，都不按坐标点）。包 30.26.1213.2117 那次前台 38 秒
        # 一直是这个框、呈现 0 次，过了它才是本片要判的"第一帧之后退出"。
        # -SnapAtSec 8：第 8 秒用包根 capprobe.exe 截一帧存 PNG（-SnapMethod 缺省 dda），第一帧的画面
        # 本身留一份给后续判；截不到时只记录、不判失败。时限放到 240 秒：多了两个 start /b 进程
        # （pwsh 启动 + Add-Type 编译各几秒）与一次截屏（capprobe 建设备与截屏会话要一两秒）。
        # -Reserved：TrackMania 仍由 run 拦截，加这个开关才放行；已确认不会频闪。
        # -Trace：设 RK_UMD_VERBOSE=1 与 D3D10UMD_D3D9_TRACE=1，取值行来自设备销毁时写的退出追踪。
        @{ Name = 'trackmania'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', '{pkg}\d9-apps.ps1', 'run', 'trackmania', '-Reserved', '-Trace',
            '-TimeoutSec', '30', '-WinListAtSec', '5,10,15', '-SnapAtSec', '8'); TimeoutSec = 240; KernelLog = $true
          # 结论行摘要里的呈现次数（"presents <n>"，取本进程用户态驱动日志里 D3D9Present count 行的
          # 最大值）。取不到时这一步判 FAIL：连结论行都没有，说明 d9-apps.ps1 没跑到判定。
          Capture = @{ Name = 'presents'; Pattern = '^APP trackmania RESULT \S+ .*presents (?<value>\d+)' } }
      )
      Extract = @(
        # 第 15 秒那次采样里属于 TmForever.exe 的窗口，尺寸非零；pid 与宽高取出来给判据带进原文。
        # 装了游戏却在 15 秒时找不到它，说明进程已经退出或窗口没建出来，这一项判 FAIL 并带出
        # 那一段采样的原文。
        @{ Name = 'window15'; From = 'trackmania'; After = '^winlist sample \+15\.0s'
          Pattern = "^winlist   #\d+ hwnd \S+ pid (?<pid>\d+) TmForever rect -?\d+,-?\d+,-?\d+,-?\d+ \((?<w>[1-9]\d*)x(?<h>[1-9]\d*)\)" }
      )
      Checks  = @(
        # 判据 1：15 秒时游戏窗口还在，逐个窗口一行（原文带 pid 与宽高）。取到的那一项由 window15 决定。
        @{ Id = 'window15.{pid}'; ForEach = 'window15'; Kind = 'value'; Value = '{w}'; Min = 1
          Source = 'the window is on screen: the sampler lists the session-1 windows at +15.0 s and only a non-zero size counts' }
        # 判据 2：呈现帧数大于 1——第一帧之后游戏没停下、也没退出。下限写 2，不写程序表里的 10：
        # 本片只证明"过了第一帧"，跑满帧要 600 秒那一片的事。
        @{ Id = 'presents'; Kind = 'value'; Value = '{presents}'; Min = 2
          Source = 'the check asks for more than one frame after the first one; the driver counts the frames that reach pfnPresentCb' }
        # 准备行只记录：已装是 skip，没装是 ok。
        @{ Id = 'prepare'; From = 'prepare'; Kind = 'info'; Pattern = '^PREP tmnf ' }
        # 结论行只记录：退出码、是否到时限被结束、提前退出的秒数与原因都在这一行里。
        @{ Id = 'app'; From = 'trackmania'; Kind = 'info'; Pattern = '^APP trackmania RESULT ' }
        # 窗口列表只记录：第 5、10、15 秒各有一行采样头与每个可见窗口一行（前台标记、类名、标题）。
        # 前台若是系统提示（防火墙询问、TmForever Network check），标题带在这几行里。
        @{ Id = 'winlist'; From = 'trackmania'; Kind = 'info'; Pattern = '^winlist ' }
        # 驱动日志只记录：适配器放行、建屏、建设备、退出追踪（行首是设备状态 state=ok|lost|removed，
        # 后面是销毁前最后几个入口与返回码）与失败码记录行（reason=entry-failed）。
        @{ Id = 'umd'; From = 'trackmania'; Kind = 'info'; Pattern = '^  umd: ' }
        # 对话框与截帧只记录：点过哪个按钮、用的哪种方法（uia-invoke 或 bm-click）、那一帧的判定与 PNG 路径。
        @{ Id = 'dialog'; From = 'trackmania'; Kind = 'info'; Pattern = '^(dismiss|snap)[: ]' }
        # 建设备时 GetCaps 的应答只记录：D3D9 的 caps/caps2/dev/dev2/vs/ps 六个数（游戏据以判断硬件）。
        @{ Id = 'caps'; From = 'trackmania'; Kind = 'info'; Pattern = 'GetCaps D3D9 caps=' }
        # 内核日志段只记录：行数与 E 级行数在这一行里，判据不设门槛（本片不判内核日志）。
        @{ Id = 'kmd'; From = 'trackmania'; Kind = 'info'; Pattern = '^kmd: ' }
        # 引擎日志只记录：游戏自己写的 *.log/*.html 是否复制到本次输出目录。
        @{ Id = 'engine'; From = 'trackmania'; Kind = 'info'; Pattern = '^engine log: ' }
      )
    }
  )
}
