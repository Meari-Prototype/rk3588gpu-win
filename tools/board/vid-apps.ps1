# vid-apps.ps1：应用验证的板上运行器。在会话 1 启动 Edge、Chrome 或 Windows Media Player 放本项目生成的
# 测试内容，按清单的时长运行，收内核作业计数的增量、测试页的结果行与用户态驱动日志，判定每一项。
# 清单、各项的画面、时长与判据见 docs/video/testing/apps/testing.md 的"应用验证"一节。
# 画面规则（docs/testing/display-safety.md）：每项只显示测试页或短片的同一种图样（静止的灰度渐变上一个
# 32×32 的小方块平移），浏览器带 --force-dark-mode 并直接打开页面；计划任务直接启动程序，不经 cmd.exe；
# 每项结束后桌面停留 3 秒再返回，使相邻两项的窗口关闭与出现相隔不少于 3 秒。
# 浏览器新窗口的第一帧是否深色、Windows Media Player 的窗口框架与媒体库视图画什么，都还没有在开发板上核实。
# 所以 run 与 list 缺省让每一项都在盖板下运行（Use-VidAppCover）：先在会话 1 的主屏上开一块静止的深灰全屏置顶窗口
# （paint-screen.ps1 -Color 202020，第一次显示就是深灰），等它写出"已在屏上"的文件才启动程序，程序整项都在盖板
# 下面，结束进程之后才撤盖板；盖板没有显示出来时不启动程序。屏上每项只有盖板脚本（与 wmp 的窗口清单）的控制台
# 窗口出现、盖板出现、盖板撤去这几次大面积变化，彼此相隔 1 秒以上。-NoCover 只给电脑侧在场截图的 r-vid-apps.sh
# （维护者遮挡 Linkr 画面之后），清单的 Cover 为真的项（edge-av1web-*）带 -NoCover 也在盖板下。
# 不得在清单里加入画面内容不明或会闪烁的项。
# 注册表：两个专利开关与引擎节点只读。只有 wmp-play-h264 一项写注册表：启动播放器之前把跳过第一次启动向导的值写成 1
# （Get-WmpFirstRunValues），结束后按原值恢复，两行 WMP-FIRSTRUN 写出原值与恢复结果；播放器的界面是否就绪由会话 1 的
# 窗口清单（winlist）判，打印 WMP-UI 一行。
# edge-rec-screen 的页面要一次按键才调用 getDisplayMedia：运行器见到等按键的一行之后经 CDP 在页面目标上发一次空格键，
# 打印 KEY-SENT 一行，不需要人在场。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-APPS
<#
.SYNOPSIS
  应用验证的板上运行器：list 打印清单；run <项> 在会话 1 运行一项并判定，末行
  "APP <项> RESULT pass|fail|info|skip <原因>"；winlist 是 run 在会话 1 起的窗口清单（不单独使用）。

.DESCRIPTION
  run 先核对这一项的程序装在开发板上（清单里的安装位置有 Exe）：没有时打印 "PROGRAM-MISSING <项> <程序> <路径>"，
  不读前提、不开盖板、不启动任何东西，记 skip，原因 "<程序> is not installed (<路径> not found)"（开发板缺被测程序是
  环境缺前提，不是被测功能失败；判据对这一项出 SKIP）。
  再注销上一次运行被中断时留下的 rock5t-vidapps-* 计划任务（每个写一行 stale task <名字> unregistered）。
  run 的次序：读前提（gpudiag state 的节点、适配器类键的两个专利开关、页面与短片文件、
  需要时 hmftprobe list 列出的硬件编码 MFT；片源项另读片源清单 av1web-manifest.txt 里该片源的 shown、coded 两数；
  盖板要 paint-screen.ps1，先找 AppsDir，再找驱动包目录）→ 前提不满足时记 info 并写缺什么，不启动程序 → 结束残留的
  msedge、chrome、wmplayer、setup_wm 进程 → 第一次 gpudiag state → 先用另一个一次性交互计划任务开盖板（-NoCover
  时只有 edge-av1web-* 开），等 paint-screen.ps1 写出 ReadyFile（最多 30 秒），打印 "COVER-SHOWN <项> <HH:mm:ss>"；
  等不到时撤去盖板任务，不启动程序，判 fail → wmp 一项写跳过第一次启动向导的值（"WMP-FIRSTRUN <项> preset: …"），
  并用第三个计划任务在会话 1 运行本脚本的 winlist，等它写出 WINLIST START → 一次性交互计划任务（控制台用户、
  LogonType Interactive、不存密码；动作直接是程序本身）启动程序，进入运行后打印 "CASE-STARTED <项> <HH:mm:ss>" →
  轮询 chrome_debug.log（与 CDP 的控制台消息）：页面写出 "VIDAPP INFO waiting for a key press" 时打印一次
  "PAGE-WAITING-KEY <项> <HH:mm:ss>"，随即经 CDP 发一次空格键并打印 "KEY-SENT <项> <HH:mm:ss> … <应答>"；
  找到 "VIDAPP RESULT" 后再等 2 秒，或到时限 → 结束计划任务与进程 → wmp 一项等窗口清单写完再结束它的任务 →
  撤盖板（打印 "COVER-REMOVED <项> <HH:mm:ss>"）→ wmp 一项恢复注册表（"WMP-FIRSTRUN <项> restored: …"）并按
  窗口清单打印 "WMP-UI <项> ready|not-ready: …" → 等 2 秒第二次 gpudiag state → 取本次浏览器进程的用户态驱动
  日志段 → 浏览器项打印 chrome_debug.log 里解码与编码相关源文件的行（"declog: …"）与 CDP 收到的媒体日志文字
  （"cdpmsg: …"）→ 打印本项开始以来代码完整性日志里本程序被拒绝装载的映像（"cievent: …"，事件 3033）→ 判定 →
  停 3 秒 → 末行。读前提之后另打印一行 "d3d12 off: …"（D3D12 的两处关闭文件在不在）。这几行都只读、只记录。
  浏览器另带 --remote-debugging-port=<CdpPort>：本脚本在会话 0 经 http://127.0.0.1:<CdpPort>/json/version 与
  /json/list 找到页面目标，经 WebSocket 发 Media.enable 与 Runtime.enable，收集事件到结果行出现为止；结束前在
  浏览器目标上调一次 SystemInfo.getInfo。这三条只读；另外只有页面等按键时发三条（Emulation.setFocusEmulationEnabled
  与 Input.dispatchKeyEvent 的按下、抬起），不发别的改页面或浏览器状态的命令。解码器名取
  Media.playerPropertiesChanged 中名为 kVideoDecoderName 的属性；Runtime.consoleAPICalled 里的结果行是
  chrome_debug.log 之外的第二来源。连不上时写原因，其余判定不变。
  每项的输出目录 <OutDir>\<项>-<HHmmss>\：state-0.txt、state-1.txt、chrome_debug.log、result.txt、
  umd-browser.txt、cdp-media.jsonl、cdp-sysinfo.json、cover-ready.txt、wmp-windows.txt、verdict.txt 与命中的
  d3d10umd-<pid>.log。
  判定、清单、参数与解析都是纯函数，单测 tools/test/test-vid-apps.ps1 用 AST 取出后按开发板实测行回放。
  电脑上的 tools/board/r-vid-apps.sh 把页面、短片与本脚本复制到开发板，逐项调用 run -NoCover 并拍 Linkr 截图。

.PARAMETER Command
  list、run 或 winlist。

.PARAMETER Name
  run 的项名（见 list）；winlist 的进程名，逗号分隔（例如 wmplayer,setup_wm）。

.PARAMETER WmpFirstRun
  wmp-play-h264 启动播放器前写跳过第一次启动向导的注册表值、结束后按原值恢复。缺省不写：改开发板注册表须经维护者批准
  （AGENTS.md 安全红线 2），批准前只打印 "WMP-FIRSTRUN <项> skipped: …"，向导挡住时该项按窗口清单记 info。

.PARAMETER NoCover
  不开盖板（只对 Cover 不为真的项）：程序窗口直接出现在屏上。只在维护者遮挡 Linkr 画面之后、为截图运行时给。

.PARAMETER Seconds
  winlist 最多列多少秒（缺省 30）。

.PARAMETER OutFile
  winlist 写窗口清单的文件。

.PARAMETER AppsDir
  页面、短片与本脚本所在的目录（缺省 C:\rock5t\tmp\vidapps）。浏览器的用户数据目录也建在这里。

.PARAMETER OutDir
  输出目录的上层（缺省 <AppsDir>\out）。放在 C:\rock5t\ 下：控制台用户读写不了运行本脚本账号的 %TEMP%。

.PARAMETER Gpudiag
  gpudiag.ps1 的路径。缺省 C:\rock5t\drivers\rk3588gpu\<现装驱动版本>\gpudiag.ps1，版本取本 GPU 的设备实例号
  （硬件 ID ACPI\RKCP3005\0）在 Win32_VideoController 里的 DriverVersion —— 按实例号认，不看显示名（适配器报的
  名字随 INF 改）。hmftprobe.exe 在同一目录找。

.PARAMETER TimeoutSec
  等结果行的时限（缺省 0：清单的运行秒数 + 40）。

.PARAMETER CdpPort
  浏览器的远程调试端口（缺省 9222）。只在本机回环口上连。

.PARAMETER NoCdp
  不给浏览器开远程调试端口，不取 CDP；判定的说明写 "decoder name: not available (-NoCdp is given)"。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\tmp\vidapps\vid-apps.ps1 list
  pwsh -NoProfile -File C:\rock5t\tmp\vidapps\vid-apps.ps1 run edge-play-h264
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Position = 0)][string]$Command = 'list',
  [Parameter(Position = 1)][string]$Name = '',
  [string]$AppsDir = 'C:\rock5t\tmp\vidapps',
  [string]$OutDir = '',
  [string]$Gpudiag = '',
  [string]$UmdLogDir = 'C:\rock5t\tmp',
  [int]$TimeoutSec = 0,
  [int]$CdpPort = 9222,
  [switch]$NoCdp,
  [switch]$NoCover,
  [switch]$WmpFirstRun,
  [int]$Seconds = 30,
  [string]$OutFile = ''
)
$ErrorActionPreference = 'Stop'

# ---------------------------------------------------------------------------------------------
# 纯函数（单测用 AST 取出逐个核对；不读脚本级变量）
# ---------------------------------------------------------------------------------------------

# 清单。每项：
#   Program   edge | chrome | wmp；Exe 是程序路径（开发板实测的安装位置）。
#   Page      浏览器打开的页面与查询串（AppsDir 下）；wmp 是短片文件名。
#   RunSec    运行秒数：页面的计量秒数（MSE 放 10 秒；录制的一项录与放各 10 秒），wmp 到时结束。等结果行的时限是它加 40 秒，
#             计划任务的 ExecutionTimeLimit 是它加 120 秒。
#   Kind      play | mse | rtc | rec | wmp；FramesKey 是结果行里判帧数的键。
#   Counter   dec（video_jobs_enc、video_jobs_av1 以外各段的 done 合计）| av1 | enc。
#   FramesMin 页面帧数的门槛：播放类 floor(0.75 × 30 × 秒数)，WebRTC floor(0.5 × 30 × 秒数)；计数增量的门槛
#             是页面帧数的 0.9 倍向上取整。JobsMin 是没有页面帧数的项（wmp、录制）的计数门槛。
#   Needs     前提：h264、hevc（专利开关开）、av1、enc（有节点）、mft-h264（硬件编码 MFT 已列出）、
#             file:<文件名>（AppsDir 下有这个文件）。
#   Expect    hw：按门槛判 pass 或 fail；info：只记读数，有 JobsMin 时计数达标记 pass。
#   Extra     额外的浏览器开关；Nosb 为真时另核 GPU 进程日志里的解码行。MSE 放片源的四项给 $fileXhr（见清单里的注释）。
#   Picture   英文一句画面说明（list 与 run 打印）。
#   Cover     为真时整项在盖板下运行（见文件头），浏览器另带不把被遮住的窗口转入后台的开关。
#   Clip      片源项的片源文件名：页面只放一遍（loop=0），FramesWant、JobsWant 在运行时取片源清单的 shown、coded，
#             判定改为页面帧数与计数增量都与片源相等；清单里没有这一项时前提不满足。不是片源项时为空串，两数为 0。
#   Known     已知限制（英文一句，不是已知限制时为空串）：info 项的原因末尾加 "; known limitation: <Known>"。
#   D3d12Enc  为真时这一项判的是 D3D12 视频编码器（encimpl 必须是它，另核像素、PLI 与 UMD 的拒绝行）。
#   UmdVerbose 为真时这一项运行期间打开 D3D12 用户态驱动的详细开关（写 <UmdLogDir>\rk_d3d12_verbose.txt，结束后删）：
#             每帧的 h264 refmark 行只在详细开关打开时写，这一项的取证靠它（docs/d3d12/loading/logging/）。
function Get-VidAppCatalog {
  $edge = 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
  $chrome = 'C:\Program Files\Google\Chrome\Application\chrome.exe'
  $wmp = 'C:\Program Files (x86)\Windows Media Player\wmplayer.exe'
  $exe = @{ edge = $edge; chrome = $chrome; wmp = $wmp }
  $picPlay = 'dark page, 640x360 video of the test clip: static grey gradient with one 32x32 light square moving right 8 px per frame, 10 s loop; no flashing'
  $picRtc = 'dark page, 640x360 canvas on the left: static grey gradient with one 32x32 square moving right, its WebRTC loopback copy on the right; no flashing'
  $picRec = 'dark page, 640x360 canvas: static grey gradient with one 32x32 square moving right, recorded for 10 s; no flashing'
  $picScr = 'dark page, 640x360 canvas: static grey gradient with one 32x32 square moving right; the whole screen is recorded for 10 s and the browser shows its own sharing bar; no flashing'
  # 播放器窗口的框架、媒体库视图与放完之后停在哪个视图都没有查清：缺省在盖板下运行，-NoCover 只在维护者遮挡
  # Linkr 画面之后给。第一次启动的向导由运行器写注册表跳过（Get-WmpFirstRunValues），是否出现由窗口清单判。
  $picWmp = 'Windows Media Player window playing the test clip once (static grey gradient with one 32x32 light square moving right, 10 s); its frame and library view are NOT verified: run it only under the cover, or with -NoCover after the viewer has covered Linkr'
  $play = 'vid-play.html?src={0}&secs=20&codec={1}'
  $h264 = 'pattern-720p-h264.mp4'; $hevc = 'pattern-720p-hevc.mp4'; $av1 = 'pattern-720p-av1.mp4'
  $vp9w = 'pattern-720p-vp9.webm'; $av1w = 'pattern-720p-av1.webm'
  # AV1 网页片源（tools/board/vid-av1web.py 生成，画面与防闪烁读数见 docs/video/testing/apps/design.md）：只放一遍，
  # secs 是从开始播放算起的上限（片源 10 秒）。
  $once = 'vid-play.html?src={0}&secs=30&loop=0'
  $picCover = 'dark grey 202020 full-screen cover on the primary screen for the whole case, the browser stays under it; under the cover a dark page plays the clip once: slowly panning dark grey gradient with one 48x48 grey square; no flashing'
  # MSE：期望 hw 的四项经 MediaSource 放电脑上预先编好的 720p 片源（pattern-720p-vp9.webm 由 H.264 短片转码、
  # pattern-720p-av1.webm 由 AV1 短片换封装，各 300 帧；生成命令见 testing.md 的 apps 一节），帧数不再取决于开发板上
  # 软件编码器的速度：页面自己录的内容在开发板上只有 216～295 帧（门槛 225，chrome-mse-vp9 216、
  # chrome-mse-av1 217）。file:/// 页面要读本地片源，浏览器另带 --allow-file-access-from-files（页面用 XMLHttpRequest）。
  # 解码器排序不是原因，以前给的 --disable-features=ResolutionBasedDecoderPriority 已去掉：DecoderSelector 按分辨率排序
  # 只用于不支持配置变化的流，MSE 的流支持配置变化，不排序 [参考: ext-src\chromium-media-select\decoder_selector.cc:370-377]；
  # 排序函数也不再读这一特性 [参考: ext-src\chromium-media-select\decoder_selector.cc:59-73]；
  # 开发板上带这一开关仍选 VpxVideoDecoder、Dav1dVideoDecoder（开发板实测）。没有排序时次序是 Mojo（平台）解码器在前、
  # Vpx、Dav1d、FFmpeg 在后 [参考: ext-src\chromium-media-select\default_decoder_factory.cc:131-164]，
  # 选到软件解码器说明平台解码器初始化失败，原因只写在 "Cannot select …" 的媒体日志（run 打印成 cdpmsg 行，
  # [参考: ext-src\chromium-media-select\decoder_selector.cc:264-267]）。
  # edge-mse-vp9-rec 照旧放页面录的内容、只记读数：它的 cdpmsg 给出录制内容不用平台解码器的原因。
  $fileXhr = '--allow-file-access-from-files'
  $mse = 'vid-mse.html?codec={0}&src={1}&secs=10'
  $picMse = 'dark page, 640x360 video of the test clip fed through Media Source: static grey gradient with one 32x32 light square moving right 8 px per frame, 10 s once; no flashing'
  $picMseRec = 'dark page, 320x180 canvas: static grey gradient with one 32x32 square moving right 4 px per frame for 10 s, then the recorded copy in a 640x360 video; no flashing'
  # WebRTC H.264：已知限制（docs/video/encode/hmft/README.md 的"已知限制"）。测试签名的驱动包下，
  # 带 GPU 沙箱的浏览器 GPU 进程降权后只装载微软签名的映像 [参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:501-510]，
  # 拒装 rk3588gpu_hmft_h264.dll（开发板实测 msedge.exe 的代码完整性事件 3033，Status=0xC0000428），编码退回 OpenH264。所以：
  #   - 带沙箱的 edge-rtc-h264、chrome-rtc-h264 只记读数（info），原因写这条已知限制（Known）；
  #   - 关 GPU 沙箱的 edge-rtc-h264-nosb、chrome-rtc-h264-nosb 是必须通过的判定项（hw）：门槛与其它 WebRTC hw 规则相同，
  #     另要 encimpl 不是 OpenH264。它们证明编码 MFT 本身是好的；它们也不过时签名之外还有原因，切片照样判 FAIL；
  #   - edge-rtc-h264-3p 只撤掉"只装载微软签名的映像"、沙箱其余部分保留（--allow-third-party-modules），只记读数。
  # 第二条已知限制：D3D12 视频编码器（docs/video/encode/hmft/README.md 的"已知限制"）。浏览器的编码器工厂先试 D3D12、
  # 后试 Media Foundation [参考: ext-src\chromium-media-select\gpu_video_encode_accelerator_factory.cc:219-250]，
  # 特性 D3D12VideoEncodeAccelerator 缺省打开 [参考: ext-src\chromium-media-apps\media_switches.cc:1583]。
  # 能建 D3D12 设备时（关沙箱或撤掉签名策略），本驱动的 D3D12 用户态驱动报 H.264 编码，浏览器选它；它的 H.264 初始化
  # 要求驱动报长期参考帧（MaxLongTermReferences 不为 0），本驱动报 0，初始化在工厂返回之后失败，WebRTC 直接退回
  # OpenH264，不再试 Media Foundation（开发板实测 Edge 158：declog 有
  # "D3D12VideoEncoder doesn't support long term reference for H264"，编码计数 +0）。所以：
  #   - 关沙箱的两项另带 --disable-features=D3D12VideoEncodeAccelerator，编码走 Media Foundation，判的仍是本驱动的 MFT；
  #     Chrome 155 没有选 D3D12 编码器，Chrome 158 有同一检查，两项一起带，浏览器升级后仍判同一条路；
  #   - edge-rtc-h264-3p 保留缺省特性，只记读数，原因写这条已知限制。
  $rtcNeeds = @('enc', 'mft-h264', 'file:vid-rtc.html')
  $rtcD3d12Needs = @('enc', 'file:vid-rtc.html')
  $sigLimit = @{ Known = 'signature policy: the sandboxed GPU process refuses the test-signed rk3588gpu_hmft_h264.dll (CodeIntegrity 3033), see docs/video/encode/hmft/README.md, known limitations' }
  $d3d12EncLimit = @{ Known = 'D3D12 video encoder: the browser tries its D3D12 H.264 encoder before Media Foundation, that encoder needs long-term reference frames (the driver reports MaxLongTermReferences 0) and WebRTC falls back to OpenH264, see docs/video/encode/hmft/README.md, known limitations' }
  $rtcNosb = '--disable-gpu-sandbox --disable-features=D3D12VideoEncodeAccelerator'
  $d3d12EncOpt = @{ D3d12Enc = $true }
  # l1t2 一项的选项：要详细行（UMD 的每帧 h264 refmark 行），见清单里那一行的注释。
  $l1t2EncOpt = @{ D3d12Enc = $true; UmdVerbose = $true }
  $needWeb = { param($clip) @('av1', "file:$clip", 'file:vid-play.html', 'file:av1web-manifest.txt', 'clip') }
  $web = { param($clip) @{ Clip = $clip } }
  # 名字, 程序, 页面, 秒数, 种类, 计数段, 前提, 期望, 额外开关, 画面[, 选项]。每行前的逗号使外层 @() 不把行展开。
  $rows = @(
    ,@('edge-play-h264', 'edge', ($play -f $h264, 'avc1.4D4028'), 20, 'play', 'dec', @('h264', "file:$h264", 'file:vid-play.html'), 'hw', '', $picPlay)
    ,@('chrome-play-h264', 'chrome', ($play -f $h264, 'avc1.4D4028'), 20, 'play', 'dec', @('h264', "file:$h264", 'file:vid-play.html'), 'hw', '', $picPlay)
    ,@('edge-play-h264-nosb', 'edge', ($play -f $h264, 'avc1.4D4028'), 20, 'play', 'dec', @('h264', "file:$h264", 'file:vid-play.html'), 'hw', '--disable-gpu-sandbox', $picPlay)
    ,@('chrome-play-hevc', 'chrome', ($play -f $hevc, 'hvc1.1.6.L93.90'), 20, 'play', 'dec', @('hevc', "file:$hevc", 'file:vid-play.html'), 'hw', '', $picPlay)
    ,@('edge-play-hevc', 'edge', ($play -f $hevc, 'hvc1.1.6.L93.90'), 20, 'play', 'dec', @('hevc', "file:$hevc", 'file:vid-play.html'), 'info', '', $picPlay)
    ,@('chrome-play-av1', 'chrome', ($play -f $av1, 'av01.0.08M.08'), 20, 'play', 'av1', @('av1', "file:$av1", 'file:vid-play.html'), 'hw', '', $picPlay)
    ,@('edge-mse-vp9', 'edge', ($mse -f 'vp9', $vp9w), 20, 'mse', 'dec', @('file:vid-mse.html', "file:$vp9w"), 'hw', $fileXhr, $picMse)
    ,@('chrome-mse-vp9', 'chrome', ($mse -f 'vp9', $vp9w), 20, 'mse', 'dec', @('file:vid-mse.html', "file:$vp9w"), 'hw', $fileXhr, $picMse)
    ,@('edge-mse-av1', 'edge', ($mse -f 'av1', $av1w), 20, 'mse', 'av1', @('av1', 'file:vid-mse.html', "file:$av1w"), 'hw', $fileXhr, $picMse)
    ,@('chrome-mse-av1', 'chrome', ($mse -f 'av1', $av1w), 20, 'mse', 'av1', @('av1', 'file:vid-mse.html', "file:$av1w"), 'hw', $fileXhr, $picMse)
    ,@('edge-mse-vp9-rec', 'edge', 'vid-mse.html?codec=vp9&secs=10', 20, 'mse', 'dec', @('file:vid-mse.html'), 'info', '', $picMseRec)
    ,@('wmp-play-h264', 'wmp', $h264, 25, 'wmp', 'dec', @('h264', "file:$h264"), 'info', '', $picWmp)
    ,@('edge-rtc-h264', 'edge', 'vid-rtc.html?codec=h264&secs=20&stats=gum', 20, 'rtc', 'enc', $rtcNeeds, 'info', '', $picRtc, $sigLimit)
    ,@('chrome-rtc-h264', 'chrome', 'vid-rtc.html?codec=h264&secs=20&stats=gum', 20, 'rtc', 'enc', $rtcNeeds, 'info', '', $picRtc, $sigLimit)
    ,@('edge-rtc-h264-nosb', 'edge', 'vid-rtc.html?codec=h264&secs=20&stats=gum', 20, 'rtc', 'enc', $rtcNeeds, 'hw', $rtcNosb, $picRtc)
    ,@('chrome-rtc-h264-nosb', 'chrome', 'vid-rtc.html?codec=h264&secs=20&stats=gum', 20, 'rtc', 'enc', $rtcNeeds, 'hw', $rtcNosb, $picRtc)
    ,@('edge-rtc-h264-3p', 'edge', 'vid-rtc.html?codec=h264&secs=20&stats=gum', 20, 'rtc', 'enc', $rtcNeeds, 'info', '--allow-third-party-modules', $picRtc, $d3d12EncLimit)
    # 开关 VideoEncodeH264Ltr=1 下的 Edge 缺省特性（保留 D3D12VideoEncodeAccelerator）WebRTC H.264：
    # 走 D3D12 硬件编码（不经 HMFT），加像素比对、PLI=0、解码帧数与错误日志判据；l1t2 覆盖双层时域分层。
    ,@('edge-rtc-h264-d3d12', 'edge', 'vid-rtc.html?codec=h264&secs=20&stats=gum', 20, 'rtc', 'enc', $rtcD3d12Needs, 'hw', '--disable-gpu-sandbox', $picRtc, $d3d12EncOpt)
    # l1t2 另要两样取证：接收端的丢帧原因（--vmodule 打开 Chromium 的组帧、找参考与参数集三类源）与编码器每帧的参考
    # 标记（详细开关写 UMD 的 h264 refmark 行，见 UmdVerbose）。判据仍是整段的 0.9 倍，分辨率稳定之后那一段只当读数
    # （见 Get-VidAppVerdict 与 docs/video/testing/apps/testing.md）。
    ,@('edge-rtc-h264-d3d12-l1t2', 'edge', 'vid-rtc.html?codec=h264&secs=20&stats=gum&scalability=L1T2', 20, 'rtc', 'enc', $rtcD3d12Needs, 'hw', '--disable-gpu-sandbox --vmodule=rtp_video_stream_receiver2=2,packet_buffer=2,rtp_frame_reference_finder*=2,h264_sps_pps_tracker=2', $picRtc, $l1t2EncOpt)
    # 对照步，只记读数（info）：同一页面、同样 L1T2，Edge 关掉加速视频编码（编码走软件 OpenH264，接收端仍是本驱动的
    # D3D11 解码器）。与上一项一比就能分清丢帧是"Chromium 在 L1T2 加分辨率爬坡时本来就丢"，还是"我们的码流让它丢"。
    ,@('edge-rtc-h264-sw-l1t2', 'edge', 'vid-rtc.html?codec=h264&secs=20&stats=gum&scalability=L1T2', 20, 'rtc', 'enc', $rtcD3d12Needs, 'info', '--disable-gpu-sandbox --disable-accelerated-video-encode --vmodule=rtp_video_stream_receiver2=2,packet_buffer=2,rtp_frame_reference_finder*=2,h264_sps_pps_tracker=2', $picRtc)
    ,@('chrome-rtc-vp9', 'chrome', 'vid-rtc.html?codec=vp9&secs=20&stats=gum', 20, 'rtc', 'dec', @('file:vid-rtc.html'), 'info', '', $picRtc)
    ,@('chrome-rtc-av1', 'chrome', 'vid-rtc.html?codec=av1&secs=20&stats=gum', 20, 'rtc', 'av1', @('file:vid-rtc.html'), 'info', '', $picRtc)
    ,@('chrome-rtc-hevc', 'chrome', 'vid-rtc.html?codec=hevc&secs=20&stats=gum', 20, 'rtc', 'dec', @('file:vid-rtc.html'), 'info', '', $picRtc)
    ,@('edge-rec-h264', 'edge', 'vid-rec.html?src=canvas&secs=10', 10, 'rec', 'enc', @('enc', 'file:vid-rec.html'), 'info', '', $picRec)
    ,@('edge-rec-screen', 'edge', 'vid-rec.html?src=screen&secs=10', 10, 'rec', 'enc', @('enc', 'file:vid-rec.html'), 'info', '--auto-select-screen-capture-source', $picScr)
    ,@('edge-av1web-720p-8bit', 'edge', ($once -f 'av1web-720p-8bit.mp4'), 30, 'play', 'av1', (& $needWeb 'av1web-720p-8bit.mp4'), 'hw', '', $picCover, (& $web 'av1web-720p-8bit.mp4'))
    ,@('edge-av1web-1080p-8bit-grain', 'edge', ($once -f 'av1web-1080p-8bit-grain.mp4'), 30, 'play', 'av1', (& $needWeb 'av1web-1080p-8bit-grain.mp4'), 'hw', '', $picCover, (& $web 'av1web-1080p-8bit-grain.mp4'))
    ,@('edge-av1web-720p-10bit-grain', 'edge', ($once -f 'av1web-720p-10bit-grain.mp4'), 30, 'play', 'av1', (& $needWeb 'av1web-720p-10bit-grain.mp4'), 'hw', '', $picCover, (& $web 'av1web-720p-10bit-grain.mp4'))
    ,@('edge-av1web-1080p-10bit', 'edge', ($once -f 'av1web-1080p-10bit.mp4'), 30, 'play', 'av1', (& $needWeb 'av1web-1080p-10bit.mp4'), 'hw', '', $picCover, (& $web 'av1web-1080p-10bit.mp4'))
    # 同一段 720p 片源关 GPU 沙箱再放一遍：沙箱里的 GPU 进程写不出用户态驱动日志，失败时靠这一项取驱动一侧的原文。
    ,@('edge-av1web-720p-8bit-nosb', 'edge', ($once -f 'av1web-720p-8bit.mp4'), 30, 'play', 'av1', (& $needWeb 'av1web-720p-8bit.mp4'), 'hw', '--disable-gpu-sandbox', $picCover, (& $web 'av1web-720p-8bit.mp4'))
  )
  foreach ($r in $rows) {
    $kind = $r[4]; $secs = $r[3]
    $opt = if ($r.Count -gt 10 -and $r[10]) { $r[10] } else { @{} }
    $clip = if ($opt.ContainsKey('Clip')) { [string]$opt.Clip } else { '' }
    # 门槛的秒数是页面的计量秒数：MSE 播放 10 秒（RunSec 含录制的 10 秒），其余与 RunSec 相同。
    $measure = if ($kind -eq 'mse') { 10 } else { $secs }
    $framesMin = switch ($kind) {
      'play' { [int][math]::Floor(0.75 * 30 * $measure) }
      'mse' { [int][math]::Floor(0.75 * 30 * $measure) }
      'rtc' { [int][math]::Floor(0.5 * 30 * $measure) }
      default { 0 }
    }
    # 片源项不按秒数估门槛：运行时取片源清单的帧数，判相等。
    if ($clip) { $framesMin = 0 }
    # wmp：播放器只放一遍 10 秒、每秒 30 帧的短片（参数里没有循环），最多 300 个解码作业，门槛取它的 0.9 倍
    # 即 270（开发板实测：浏览器直接打开同一短片放一遍，video_jobs done 增加 300）。
    # 画布录制按 10 秒编码的帧数门槛（150）的 0.9 倍。屏幕录制只记读数：编码帧数随屏幕内容变化，没有门槛。
    $jobsMin = switch ($kind) { 'wmp' { 270 } 'rec' { if ($r[2] -match 'src=canvas') { 135 } else { 0 } } default { 0 } }
    $framesKey = switch ($kind) { 'rtc' { 'framesencoded' } 'play' { 'frames' } 'mse' { 'frames' } default { '' } }
    [pscustomobject]@{
      Name = $r[0]; Program = $r[1]; Exe = $exe[$r[1]]; Page = $r[2]; RunSec = $secs; Kind = $kind
      Counter = $r[5]; FramesKey = $framesKey; FramesMin = $framesMin; JobsMin = $jobsMin
      Needs = [string[]]$r[6]; Expect = $r[7]; Extra = $r[8]; Nosb = ($r[8] -match 'disable-gpu-sandbox')
      Picture = $r[9]; Cover = [bool]($opt.ContainsKey('Cover') -and $opt.Cover); Clip = $clip; FramesWant = 0; JobsWant = 0
      Known = $(if ($opt.ContainsKey('Known')) { [string]$opt.Known } else { '' })
      D3d12Enc = [bool]($opt.ContainsKey('D3d12Enc') -and $opt.D3d12Enc)
      UmdVerbose = [bool]($opt.ContainsKey('UmdVerbose') -and $opt.UmdVerbose)
    }
  }
}

# 片源清单（tools/board/vid-av1web.py 写的 av1web-manifest.txt）里 Clip 一行的两个帧数：shown 是解码器显示的帧数，
# coded 是要解码的帧数（每帧一个硬件作业；show_existing_frame 只显示已解出的帧，不解码）。行形：
#   CLIP <文件名> size=<宽>x<高> bitdepth=<n> … shown=<n> coded=<n> …
# 没有这一行、缺字段或不是正整数时 Reason 写原因，两数为 0。
function Get-VidAppClipFacts([string[]]$Lines, [string]$Clip) {
  $r = [pscustomobject]@{ Shown = 0; Coded = 0; Line = ''; Reason = '' }
  $hit = @($Lines | Where-Object { "$_" -match ('^CLIP ' + [regex]::Escape($Clip) + '\s') })
  if (-not $hit.Count) { $r.Reason = "no CLIP line for $Clip in the clip manifest ($(@($Lines).Count) line(s))"; return $r }
  $r.Line = $hit[0]
  foreach ($k in @('shown', 'coded')) {
    $m = [regex]::Match($hit[0], "\s$k=(\d+)(?=\s|$)")
    if (-not $m.Success -or [int64]$m.Groups[1].Value -le 0 -or [int64]$m.Groups[1].Value -gt 1000000) {
      $r.Shown = 0; $r.Coded = 0
      $r.Reason = "the CLIP line for $Clip has no positive $k= field: $($hit[0])"
      return $r
    }
    if ($k -eq 'shown') { $r.Shown = [int]$m.Groups[1].Value } else { $r.Coded = [int]$m.Groups[1].Value }
  }
  return $r
}

# 盖板的计划任务参数：paint-screen.ps1 在主屏上开静止的深灰全屏置顶窗口（与测试页的背景同色 202020），窗口已在屏上
# 时写 ReadyFile。Seconds 是盖板最长停留的秒数；正常情况下运行器在浏览器结束之后先结束这个计划任务。
function Get-VidAppCoverArgs([string]$Script, [int]$Seconds, [string]$ReadyFile) {
  "-NoProfile -File `"$Script`" -Screen primary -Color 202020 -Seconds $Seconds -ReadyFile `"$ReadyFile`""
}

# 让一项在盖板下运行（run 与 list 不给 -NoCover 时对每一项调用）：浏览器新窗口的第一帧与播放器的窗口都没有在开发板上
# 核实，盖板是本项目画的静止深灰（202020），屏上只出现它。前提多一条 cover（要 paint-screen.ps1），画面说明前面加上盖板
# 一句；Get-VidAppArgs 按 Cover 给浏览器加不转入后台的开关与窗口位置。已经是盖板项的不变。返回同一个对象。
function Use-VidAppCover($App) {
  if ($App.Cover) { return $App }
  $App.Cover = $true
  $App.Needs = [string[]](@($App.Needs) + 'cover')
  $App.Picture = "dark grey 202020 full-screen cover on the primary screen for the whole case, the $($App.Program) window stays under it; under the cover: $($App.Picture)"
  return $App
}

# 窗口清单的计划任务参数：会话 1 里以 pwsh 运行本脚本的 winlist，最多 Seconds 秒列出 Names（逗号分隔的进程名）的
# 可见顶层窗口，写 OutFile。
function Get-VidAppWinlistArgs([string]$Script, [string]$Names, [int]$Seconds, [string]$OutFile) {
  "-NoProfile -File `"$Script`" winlist $Names -Seconds $Seconds -OutFile `"$OutFile`""
}

# wmp-play-h264 启动播放器之前写的值（都是 REG_DWORD 1，结束后按原值恢复）：
#   - 机器策略"不显示首次使用对话框"：HKLM\SOFTWARE\Policies\Microsoft\WindowsMediaPlayer 的 GroupPrivacyAcceptance。
#     播放器是 x86 程序（只有 Program Files (x86) 下的一份），64 位与 32 位两个注册表视图都写；两个视图是同一个键时
#     写两次没有区别 [推断：策略名与值名按 WindowsMediaPlayer.admx，本机没有原文]。
#   - 控制台用户（Sid）的 HKU\<Sid>\Software\Microsoft\MediaPlayer\Preferences 的 AcceptedPrivacyStatement [推断]。
#     Sid 为空（取不到控制台用户的 SID）时不写这一项。
# 是否真的跳过了向导不靠这几个值判，由窗口清单判（Get-WmpUiFacts）。
function Get-WmpFirstRunValues([string]$Sid) {
  $pol = 'SOFTWARE\Policies\Microsoft\WindowsMediaPlayer'
  $r = @(
    [pscustomobject]@{ Hive = 'HKLM'; View = 'Registry64'; Key = $pol; Name = 'GroupPrivacyAcceptance'; Value = 1; Label = "HKLM\$pol\GroupPrivacyAcceptance (64-bit view)" }
    [pscustomobject]@{ Hive = 'HKLM'; View = 'Registry32'; Key = $pol; Name = 'GroupPrivacyAcceptance'; Value = 1; Label = "HKLM\$pol\GroupPrivacyAcceptance (32-bit view)" }
  )
  if ($Sid) {
    $pref = "$Sid\Software\Microsoft\MediaPlayer\Preferences"
    $r += [pscustomobject]@{ Hive = 'HKU'; View = 'Default'; Key = $pref; Name = 'AcceptedPrivacyStatement'; Value = 1; Label = "HKU\$pref\AcceptedPrivacyStatement" }
  }
  return $r
}

# 会话 1 的窗口清单（winlist 写的行）里 Windows Media Player 的界面是否就绪。行形：
#   WINLIST START <yyyy-MM-dd HH:mm:ss> process=<名字,…> seconds=<n>
#   WIN <秒> hwnd=0x<十六进制> pid=<n> proc=<进程名> class=<类名> size=<宽>x<高> title=<标题>   （新出现或类名、标题变了）
#   GONE <秒> hwnd=0x<十六进制>                                                                （不再可见）
#   WINLIST DONE samples=<n> (<为什么结束>)
# 主窗口：wmplayer 进程的可见顶层窗口，类名取 WMPlayerApp 或 WMP Skin Host。开发板实测：Windows 11 的 wmplayer.exe
# 起的是“旧版 Windows Media Player”，主窗口类名是 WMP Skin Host；同一进程另有几块 660x69、660x55 的控制条，
# 所以同类名的多块窗口按面积取最大的一块当主窗口。WMPlayerApp 是 WMP 12 那一代的写法 [推断]。
# 向导的候选：wmplayer 进程的对话框类 #32770，或 setup_wm 进程的任何可见窗口 [推断]。
# Ready：有 WINLIST START、见过主窗口、没有见过向导的候选。Text 写主窗口（类名、标题、pid、出现与消失的秒数）、
# 向导的候选与其它窗口，或不就绪的原因。不认识的行不计。
function Get-WmpUiFacts([string[]]$Lines) {
  # 主窗口的类名：WMPlayerApp（WMP 12 那一代 [推断]）与 WMP Skin Host（开发板实测）。
  $WmpMainClasses = @('WMPlayerApp', 'WMP Skin Host')
  $f = [pscustomobject]@{ Ready = $false; Text = ''; Started = $false; Done = $false; Windows = 0 }
  $wins = [ordered]@{}
  foreach ($l in $Lines) {
    $s = "$l"
    if ($s -match '^WINLIST START ') { $f.Started = $true; continue }
    if ($s -match '^WINLIST DONE ') { $f.Done = $true; continue }
    $m = [regex]::Match($s, '^WIN (?<t>\d+(?:\.\d+)?) hwnd=(?<h>0x[0-9A-Fa-f]+) pid=(?<pid>\d+) proc=(?<proc>\S+) class=(?<cls>.*?) size=(?<w>\d+)x(?<hh>\d+) title=(?<title>.*)$')
    if ($m.Success) {
      $h = $m.Groups['h'].Value.ToLowerInvariant()
      if (-not $wins.Contains($h)) { $wins[$h] = [pscustomobject]@{ First = $m.Groups['t'].Value; Gone = ''; Pid = $m.Groups['pid'].Value; Proc = $m.Groups['proc'].Value; Class = ''; Title = ''; Kind = ''; Area = 0 } }
      $w = $wins[$h]
      $w.Class = $m.Groups['cls'].Value; $w.Title = $m.Groups['title'].Value; $w.Gone = ''
      $w.Area = [int]$m.Groups['w'].Value * [int]$m.Groups['hh'].Value
      $w.Kind = if ($w.Proc -ieq 'setup_wm' -or ($w.Proc -ieq 'wmplayer' -and $w.Class -ceq '#32770')) { 'wizard' }
        elseif ($w.Proc -ieq 'wmplayer' -and $WmpMainClasses -ccontains $w.Class) { 'main' } else { 'other' }
      continue
    }
    $g = [regex]::Match($s, '^GONE (?<t>\d+(?:\.\d+)?) hwnd=(?<h>0x[0-9A-Fa-f]+)')
    if ($g.Success -and $wins.Contains($g.Groups['h'].Value.ToLowerInvariant())) { $wins[$g.Groups['h'].Value.ToLowerInvariant()].Gone = $g.Groups['t'].Value }
  }
  $f.Windows = $wins.Count
  if (-not $f.Started) { $f.Text = 'no window list from session 1 (no WINLIST START line)'; return $f }
  $desc = { param($w) "$($w.Class) `"$($w.Title)`" ($($w.Proc) pid $($w.Pid)) from $($w.First) s$(if ($w.Gone) { " to $($w.Gone) s" })" }
  $main = @($wins.Values | Where-Object { $_.Kind -eq 'main' } | Sort-Object -Property Area -Descending)
  $wiz = @($wins.Values | Where-Object { $_.Kind -eq 'wizard' })
  $other = @($wins.Values | Where-Object { $_.Kind -eq 'other' })
  $otherText = if ($other.Count) { 'other windows: ' + (@($other | ForEach-Object { & $desc $_ }) -join '; ') } else { 'no other window' }
  if ($wiz.Count) {
    $mainText = if ($main.Count) { 'main window ' + (& $desc $main[0]) } else { 'no main window' }
    $f.Text = "first-run wizard candidate(s): $(@($wiz | ForEach-Object { & $desc $_ }) -join '; '); $mainText; $otherText"
    return $f
  }
  if (-not $main.Count) {
    $f.Text = "no visible Windows Media Player main window ($($WmpMainClasses -join ' or ')) of wmplayer in the window list ($($wins.Count) window(s)$(if ($other.Count) { ': ' + (@($other | ForEach-Object { & $desc $_ }) -join '; ') }))"
    return $f
  }
  $f.Ready = $true
  $f.Text = "main window $(& $desc $main[0]); no first-run wizard window; $otherText"
  return $f
}

# CDP 命令的一行 JSON：id、method，有参数时另加 params（参数按给定的次序）。
function Format-CdpCommand([int]$Id, [string]$Method, $Params = $null) {
  $o = [ordered]@{ id = $Id; method = $Method }
  if ($null -ne $Params) { $o['params'] = $Params }
  return ($o | ConvertTo-Json -Compress -Depth 5)
}

# edge-rec-screen 的一次空格键：页面在 keydown 里调用 getDisplayMedia（要页面有用户激活 [推断]），由运行器代替在场的人按。
# 先让页面按已聚焦、激活处理（浏览器窗口在盖板下面，不一定是前台窗口），再发按下与抬起。返回三条命令（Id、Method、
# Params），id 从 FirstId 起。依据：Emulation.setFocusEmulationEnabled "Enables or disables simulating a focused and
# active page"（ext-src\devtools-protocol\browser_protocol.json:11433-11443）；Input.dispatchKeyEvent "Dispatches a key
# event to the page"，type 取 keyDown 与 keyUp，另有 text、code、key、windowsVirtualKeyCode（同一文件 14310-14372）。
# 不用 Runtime.evaluate：不在页面里执行脚本，页面照常在自己的按键监听里开始录屏。
function Get-CdpSpaceKeyCommands([int]$FirstId) {
  @(
    [pscustomobject]@{ Id = $FirstId; Method = 'Emulation.setFocusEmulationEnabled'; Params = [ordered]@{ enabled = $true } }
    [pscustomobject]@{ Id = $FirstId + 1; Method = 'Input.dispatchKeyEvent'; Params = [ordered]@{ type = 'keyDown'; key = ' '; code = 'Space'; windowsVirtualKeyCode = 32; text = ' ' } }
    [pscustomobject]@{ Id = $FirstId + 2; Method = 'Input.dispatchKeyEvent'; Params = [ordered]@{ type = 'keyUp'; key = ' '; code = 'Space'; windowsVirtualKeyCode = 32 } }
  )
}

# 几条命令的应答（收到的消息每行一条 JSON）：每个 Id 取 id 相同、带 result 或 error 的一条，写成 "id <n> ok"、
# "id <n> error <消息>" 或 "id <n> no reply"，以 ", " 相接。事件（没有 id）与不是 JSON 的行不计。
function Get-CdpReplyStatus([string[]]$Lines, [int[]]$Ids) {
  $st = [ordered]@{}
  foreach ($i in $Ids) { $st["$i"] = 'no reply' }
  foreach ($l in $Lines) {
    if (-not "$l".Trim()) { continue }
    try { $m = $l | ConvertFrom-Json -ErrorAction Stop } catch { continue }
    if ($null -eq $m -or $m -isnot [pscustomobject] -or -not $m.PSObject.Properties['id']) { continue }
    $k = "$($m.id)"
    if (-not $st.Contains($k)) { continue }
    if ($m.PSObject.Properties['error']) {
      $e = $m.error
      $st[$k] = 'error ' + $(if ($null -ne $e -and $e -is [pscustomobject] -and $e.PSObject.Properties['message']) { [string]$e.message } else { 'without a message' })
    } elseif ($m.PSObject.Properties['result']) { $st[$k] = 'ok' }
  }
  return (@($st.Keys | ForEach-Object { "id $_ $($st[$_])" }) -join ', ')
}

# list 的一行。
function Format-VidAppCase($App) {
  "CASE $($App.Name) $($App.Program) secs=$($App.RunSec) expect=$($App.Expect) picture=$($App.Picture)"
}

# 程序的参数串（计划任务直接把它交给程序）。浏览器：独立的用户数据目录、不显示首次运行与默认浏览器检查、
# 深色界面、静音自动播放、日志写进 LogFile（页面的 console.log 结果行在这里）；WebRTC 与录制另给
# --auto-accept-camera-and-microphone-capture 跳过摄像头与麦克风的授权提示（它不作用于屏幕采集）；
# 录屏以外另给 --use-fake-device-for-media-stream 用假设备代替真实的摄像头与麦克风；额外开关；
# 页面地址放最后并加引号。wmp：短片的完整路径。
# 目录都在 C:\rock5t\ 下、没有空格，不加引号（与开发板上用过的写法相同）。
# CdpPort 大于 0 时加 --remote-debugging-port（开发板实测：会话 0 经 127.0.0.1 连得上会话 1 的浏览器）。
function Get-VidAppArgs($App, [string]$AppsDir, [string]$ProfileDir, [string]$LogFile, [int]$CdpPort = 0) {
  if ($App.Program -eq 'wmp') { return "`"$(Join-Path $AppsDir $App.Page)`"" }
  $a = @("--user-data-dir=$ProfileDir", '--no-first-run', '--no-default-browser-check', '--force-dark-mode',
    '--autoplay-policy=no-user-gesture-required', '--enable-logging', '--v=1', "--log-file=$LogFile")
  if ($CdpPort -gt 0) { $a += "--remote-debugging-port=$CdpPort" }
  if ($App.Kind -in @('rtc', 'rec')) {
    if ($App.Page -notmatch 'src=screen') { $a += '--use-fake-device-for-media-stream' }
    $a += '--auto-accept-camera-and-microphone-capture'
  }
  # 盖板项：浏览器开在盖板下面，被遮住的窗口不转入后台（不降渲染、不挂起后台的媒体），按可见窗口放完；
  # 窗口固定在主屏左上角，与盖板在同一块屏上。
  if ($App.Cover) {
    $a += '--disable-backgrounding-occluded-windows', '--disable-background-media-suspend', '--window-position=0,0', '--window-size=1280,800'
  }
  if ($App.Extra) { $a += $App.Extra }
  $url = 'file:///' + ((Join-Path $AppsDir $App.Page) -replace '\\', '/')
  $a += "`"$url`""
  return ($a -join ' ')
}

# 页面是否已写出等按键的一行（vid-rec.html?src=screen 挂上按键监听之后写 VIDAPP INFO waiting for a key press）。
# 写出之后运行器经 CDP 发空格键（Get-CdpSpaceKeyCommands）。Lines 是 chrome_debug.log 的行或 CDP 收到的消息行。
function Test-PageWaitingKey([string[]]$Lines) {
  foreach ($l in $Lines) { if ($l -match 'VIDAPP INFO waiting for a key press') { return $true } }
  return $false
}

# 取最后一行 VIDAPP RESULT 并解析成键值。日志里的控制台行形如
#   [<pid>:<tid>:<MMDD/HHMMSS.mmm>:INFO:CONSOLE:<行号>] "<消息>", source: <页面地址> (<行号>)
# 消息之后的 ", source: …" 去掉；值里没有空格（页面把空白换成 _）。没有结果行时返回 $null。
function Get-VidAppResultLine([string[]]$Lines) {
  $hit = $null
  foreach ($l in $Lines) { if ($l -match 'VIDAPP RESULT ') { $hit = $l } }
  if ($null -eq $hit) { return $null }
  $body = $hit.Substring($hit.IndexOf('VIDAPP RESULT ') + 'VIDAPP RESULT '.Length)
  $m = [regex]::Match($body, '^(.*?)", source: .*$')
  if ($m.Success) { $body = $m.Groups[1].Value }
  $body = $body.Trim().TrimEnd('"')
  $kv = [ordered]@{}
  foreach ($t in ($body -split '\s+')) {
    $i = $t.IndexOf('=')
    if ($i -gt 0) { $kv[$t.Substring(0, $i)] = $t.Substring($i + 1) }
  }
  [pscustomobject]@{ Line = "VIDAPP RESULT $body"; Values = $kv }
}

# gpudiag state 的作业计数行（规则与 vid-regress.ps1 的同名函数相同，两份脚本各自独立）：行名以 video_jobs
# 开头、不是 video_jobs_inflight、不含 not reported 的每一行解析成"段名 → 字段 → 值"；", last " 之后不收。
function Get-VideoJobs([string[]]$Lines) {
  $seg = [ordered]@{}
  foreach ($l in $Lines) {
    $m = [regex]::Match($l, '^\s*(video_jobs\w*)\s+(.*)$')
    if (-not $m.Success) { continue }
    $name = $m.Groups[1].Value; $body = $m.Groups[2].Value
    if ($name -eq 'video_jobs_inflight' -or $body -match 'not reported') { continue }
    $body = ($body -split ', last ')[0]
    $f = [ordered]@{}
    foreach ($kv in [regex]::Matches($body, '(\w+) (\d+)')) { $f[$kv.Groups[1].Value] = [int64]$kv.Groups[2].Value }
    $seg[$name] = $f
  }
  return $seg
}

# 两次计数的增量：After 的每一段每一字段减去 Before 的同名值（Before 没有时按 0）。
function Get-VideoJobsDelta($Before, $After) {
  $d = [ordered]@{}
  foreach ($s in $After.Keys) {
    $f = [ordered]@{}
    foreach ($k in $After[$s].Keys) {
      $b = if ($Before.Contains($s) -and $Before[$s].Contains($k)) { $Before[$s][$k] } else { 0 }
      $f[$k] = $After[$s][$k] - $b
    }
    $d[$s] = $f
  }
  return $d
}

# 运行状态（规则与 vid-regress.ps1 的同名函数相同）：video_jobs 行的 nodes 与 video_jobs_inflight 行的各引擎
# 节点序（0 表示没有节点）。Ok 为假时 Reason 写原因。
function Get-VidRunState([string[]]$Lines) {
  $st = [pscustomobject]@{ Ok = $false; Reason = ''; Nodes = 0; vdec0 = 0; av1 = 0; enc = 0; Note = '' }
  $jl = @($Lines | Where-Object { $_ -match '^\s*video_jobs\s' })
  if (-not $jl.Count) { $st.Reason = 'no video_jobs line in gpudiag state'; return $st }
  if ($jl[0] -match 'not reported') { $st.Reason = "video_jobs $(($jl[0] -replace '^\s*video_jobs\s+', ''))"; return $st }
  if ($jl[0] -notmatch '\bnodes (\d+)') { $st.Reason = "video_jobs line has no nodes field: $($jl[0].Trim())"; return $st }
  $st.Nodes = [int]$Matches[1]
  $il = @($Lines | Where-Object { $_ -match '^\s*video_jobs_inflight\s' })
  if (-not $il.Count -or $il[0] -match 'not reported') {
    $st.Note = 'video_jobs_inflight not reported: AV1 and encoding treated as having no node'
  } else {
    foreach ($m in [regex]::Matches($il[0], '(\w+) (?:node (\d+) max \d+|no node)')) {
      $n = if ($m.Groups[2].Success) { [int]$m.Groups[2].Value } else { 0 }
      switch ($m.Groups[1].Value) { 'vdec0' { $st.vdec0 = $n } 'av1' { $st.av1 = $n } 'enc' { $st.enc = $n } }
    }
  }
  if ($st.Nodes -lt 2) { $st.Reason = "video_jobs nodes $($st.Nodes) (want >= 2: is VideoEnable 1 and the video power chain up?)"; return $st }
  $st.Ok = $true
  return $st
}

# 专利开关的读数：值不存在为关；REG_DWORD 的 1 为开；其它值与其它类型都按关（与驱动的读法相同）。
function Get-SwitchState($Value, [string]$Kind) {
  if ($null -eq $Value) { return 'off' }
  if ($Kind -ne 'DWord') { return 'off' }
  if ([int64]$Value -eq 1) { return 'on' }
  return 'off'
}

# 取一份 d3d10umd-<pid>.log 里本次运行的段落（照 d11-apps.ps1 的同名函数）：段头
# "=== d3d10umd <版本> log, pid <n>, process <exe 路径>" 的路径含 ProcessName、且紧随的
# "=== log start: … tick <n>" 不小于 StartTick（32 位回绕比较）。ProcessName 给浏览器的完整路径，
# 同期 dwm.exe 等别的进程的段落不取。
function Get-UmdSectionLines([string[]]$LogLines, [long]$StartTick, [string]$ProcessName) {
  $secs = [Collections.Generic.List[object]]::new()
  $cur = $null
  foreach ($l in $LogLines) {
    if ($l -match '^=== d3d10umd \S+ log, pid \d+, process ') {
      $cur = @{ Header = $l; Tick = $null; Lines = [Collections.Generic.List[string]]::new() }
      $secs.Add($cur)
    }
    if ($null -eq $cur) { continue }
    $cur.Lines.Add($l)
    if ($null -eq $cur.Tick -and $l -match '^=== log start: \d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} local, tick (\d+)') {
      $cur.Tick = [long]$Matches[1]
    }
  }
  $sel = [Collections.Generic.List[string]]::new()
  $count = 0
  foreach ($s in $secs) {
    if ($s.Header -notmatch [regex]::Escape($ProcessName)) { continue }
    if ($null -eq $s.Tick) { continue }
    $d = ($s.Tick -band 0xFFFFFFFFL) - ($StartTick -band 0xFFFFFFFFL)
    if ($d -lt -2147483648L) { $d += 4294967296L }
    if ($d -lt 0 -or $d -gt 2147483647L) { continue }
    $count++
    foreach ($l in $s.Lines) { $sel.Add($l) }
  }
  [pscustomobject]@{ Lines = [string[]]$sel.ToArray(); Count = $count; Sections = $secs.Count }
}

# chrome_debug.log 里解码相关源文件写的行（只读读数，run 打印成 declog 行）。WebRTC 的硬件解码换成软件解码时，
# 渲染进程的 rtc_video_decoder_adapter.cc 用 LOG(ERROR) 写原因（"ReinitializeSync failed"、"Failed parsing stream to
# get resolution"、"Unsupported resolution: …"、"Too many decoder instances"、"Pending buffers overflow happens too many
# times"、"… spatial layers support"）；它给解码器的媒体日志是 NullMediaLog，解码器自己的错误不进 CDP 的 Media 事件
# （[参考: ext-src\chromium-media-apps\rtc_video_decoder_adapter.cc:202-846]）。
# 行形 "[pid:tid:MMDD/HHMMSS.mmm:<级别>:<源文件>:<行号>] <消息>"（开发板实测的一行：级别 ERROR、源文件
# media\base\status.h、消息 DecoderStatus::0，原文在单测里），也认 "<源文件>(<行号>)" 的旧写法；
# 页面的控制台行（源文件为 CONSOLE）不取。源文件路径含解码相关的名字的行按"级别:源文件:行号] 消息"去重，
# ERROR 与 FATAL 在前、WARNING 次之、其余随后，同组按首次出现的次序，最多 Max 条，每条前写重复次数；消息超过
# 240 个字符时截断并加 "..."。
# 编码一侧的源文件也取：WebRTC 编码换成软件的原因由渲染进程的 rtc_video_encoder.cc 用 LOG 写（例如
# "Fallback to SW due to low resolution …"，[参考: ext-src\chromium-media-apps\rtc_video_encoder.cc:704-708]），
# WebRTC 的 video_encoder_software_fallback_wrapper 写回退；GPU 进程的 media\gpu\ 已在内（Media Foundation 编码器、
# gpu_video_encode_accelerator_factory.cc）。Media Foundation 查编码能力的失败只用 DVLOG 写，正式版浏览器不输出，
# --vmodule 也带不出来（[参考: ext-src\chromium-mf-encode\mf_video_encoder_shared_state.cc:45-58]）。
function Get-DecoderLogLines([string[]]$Lines, [int]$Max = 20) {
  $srcRx = '(?i)(video_decoder|decoder_selector|decoder_stream|generic_decoder|video_encoder|media[\\/]gpu[\\/]|d3d|media[\\/]base[\\/]status\.h)'
  $byKey = [ordered]@{}
  $total = 0
  foreach ($l in @($Lines)) {
    if ($l -notmatch '^\[\d+:\d+:\d{4}/\d{6}\.\d{3}:(?<sev>[A-Z]+\d*):(?<src>[^\]]+?)(?::(?<ln>\d+)|\((?<ln>\d+)\))\]\s?(?<msg>.*)$') { continue }
    $sev = $Matches.sev; $src = $Matches.src; $ln = $Matches.ln; $msg = $Matches.msg
    if ($src -eq 'CONSOLE' -or $src -notmatch $srcRx) { continue }
    if ($msg.Length -gt 240) { $msg = $msg.Substring(0, 240) + '...' }
    $total++
    $key = "${sev}:${src}:${ln}] $msg"
    if ($byKey.Contains($key)) { $byKey[$key].Count++; continue }
    $rank = if ($sev -in @('ERROR', 'FATAL')) { 0 } elseif ($sev -eq 'WARNING') { 1 } else { 2 }
    $byKey[$key] = [pscustomobject]@{ Key = $key; Count = 1; Rank = $rank; Order = $byKey.Count }
  }
  $sorted = @($byKey.Values | Sort-Object Rank, Order | Select-Object -First $Max)
  [pscustomobject]@{
    Total = $total; Distinct = $byKey.Count
    Lines = [string[]]@($sorted | ForEach-Object { "$($_.Count)x $($_.Key)" })
  }
}

# chrome_debug.log 里接收端为什么丢帧的三类源（只读读数，run 打印成 declog-reasons 行）：packet_buffer（组帧、等参考、
# 按时间丢旧帧），rtp_frame_reference_finder*（找参考帧），h264_sps_pps_tracker（参数集），另收 rtp_video_stream_receiver2
# 自己的汇总与拒绝行。这几类只在 --vmodule 打开时输出（Edge 的命令行由清单里的 Extra 给，见 l1t2 那一行）。
# 行形与 Get-DecoderLogLines 相同（"[pid:tid:时刻:级别:源文件:行号] 消息"）；源文件取最后一段（日志里写的是
# "modules\video_coding\packet_buffer.cc" 这样的相对路径）。
# 丢帧原因一般是同一两句话反复出现，逐行列出看不出比例，所以同一源的同一句话（数字换成 # 之后相同）合成一项：
# 写首次出现的那一句原文与次数，按次数多的在前、同次数据日志次序，最多 Max 项。Total 是这几类行的总行数，
# Distinct 是合并后的项数，Sources 是每个源的行数（按源文件名的字典序，写成 "packet_buffer 112, ..."）。
function Get-DropReasonLines([string[]]$Lines, [int]$Max = 20) {
  $srcRx = '^(packet_buffer|rtp_frame_reference_finder\w*|h264_sps_pps_tracker|rtp_video_stream_receiver2)(\.|$)'
  $byKey = [ordered]@{}
  $srcCount = @{}
  $total = 0
  foreach ($l in @($Lines)) {
    if ($l -notmatch '^\[\d+:\d+:\d{4}/\d{6}\.\d{3}:(?<sev>[A-Z]+\d*):(?<src>[^\]]+?)(?::(?<ln>\d+)|\((?<ln>\d+)\))\]\s?(?<msg>.*)$') { continue }
    $src = ($Matches.src -split '[\\/]')[-1]
    $msg = $Matches.msg
    if ($src -notmatch $srcRx) { continue }
    $total++
    if ($srcCount.ContainsKey($src)) { $srcCount[$src]++ } else { $srcCount[$src] = 1 }
    if ($msg.Length -gt 200) { $msg = $msg.Substring(0, 200) + '...' }
    $key = $src + '] ' + ($msg -replace '\d+', '#')
    if ($byKey.Contains($key)) { $byKey[$key].Count++; continue }
    $byKey[$key] = [pscustomobject]@{ Key = $key; Count = 1; Order = $byKey.Count; Text = "${src}: $msg" }
  }
  $sorted = @($byKey.Values | Sort-Object -Property @{ Expression = 'Count'; Descending = $true }, Order | Select-Object -First $Max)
  $srcText = (@($srcCount.Keys | Sort-Object | ForEach-Object { "$_ $($srcCount[$_])" })) -join ', '
  [pscustomobject]@{
    Total = $total; Distinct = $byKey.Count; Sources = $srcText
    Lines = [string[]]@($sorted | ForEach-Object { "$($_.Count)x $($_.Text)" })
  }
}

# d3d12umd-<pid>.log 里每帧一行的参考标记（只读读数，run 打印成 umd12-refmark 行）：
#   pfnEncodeFrame: h264 refmark frame_type=… nonref=… templayer=… fn=… poc=… l0desc=… adaptive=… mmco=[…] mod=[…]
#   ltrflag=… nopp=… sessfn=… maxlt=… ltmask=0x…
# 这一行是详细行（d3d12_log_verbose），只有详细开关打开时才写；日志里一行都没有时说明这一步没打开开关（清单里 UmdVerbose
# 的那一项由运行层写开关文件），不是没有参考标记。L1T2 的 T1 帧 nonref=1、T0 帧 nonref=0：接收端丢帧时按这个分组就能
# 分清丢的是哪一层，被丢的帧再按同一行的 fn、poc 与 Chromium 的丢帧原因对齐。
# NonRef1 是 nonref=1 的行数，NonRef0 是 nonref=0 的行数，Other 是没有 nonref= 字段或取了别的值的行数，三者之和是 Total；
# Lines 是前 Max 行原文（带行首时刻）。
function Get-RefmarkLines([string[]]$Lines, [int]$Max = 40) {
  $n1 = 0; $n0 = 0; $other = 0
  $sel = [Collections.Generic.List[string]]::new()
  foreach ($l in @($Lines)) {
    if ($l -notmatch 'h264 refmark ') { continue }
    $m = [regex]::Match($l, '\snonref=(\d+)(?=\s|$)')
    if (-not $m.Success) { $other++ }
    elseif ($m.Groups[1].Value -eq '1') { $n1++ }
    elseif ($m.Groups[1].Value -eq '0') { $n0++ }
    else { $other++ }
    if ($sel.Count -lt $Max) { $sel.Add($l) }
  }
  [pscustomobject]@{
    Total = $n1 + $n0 + $other; NonRef1 = $n1; NonRef0 = $n0; Other = $other
    Lines = [string[]]$sel.ToArray()
  }
}

# d3d12umd-<pid>.log 里按新原因码 SESSION 拒绝的片（只读读数，run 打印成 umd12-session 行，原文照录）：
#   pfnEncodeFrame: invalid argument: <字段>=<值> (0x<值>): … encoder session (SESSION, code 20), return …
# 有这一行说明应用自己请求了本会话没有建立过的长期参考（换分辨率重建之后没有 IDR，或 MMCO/L0 修改指向没建立的索引），
# 那一片解码端必然丢；一行都没有而接收端仍丢帧，说明请求自洽，丢帧在 Chromium 一侧。
function Get-SessionRejectLines([string[]]$Lines, [int]$Max = 40) {
  $sel = [Collections.Generic.List[string]]::new()
  $total = 0
  foreach ($l in @($Lines)) {
    if ($l -notmatch '\(SESSION, code \d+\)') { continue }
    $total++
    if ($sel.Count -lt $Max) { $sel.Add($l) }
  }
  [pscustomobject]@{ Total = $total; Lines = [string[]]$sel.ToArray() }
}

# 代码完整性日志（Microsoft-Windows-CodeIntegrity/Operational）事件 3033 里本程序被拒绝装载的映像（只读读数，run 打印成
# cievent 行）。带 GPU 沙箱的浏览器 GPU 进程在降权时打开"只装载微软签名的映像"，降权之后才装的测试签名文件被拒
# （[参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:501-510]；docs/d3d12/system-layers/webgpu/platform.md
# "带沙箱时缺少本适配器的可能原因"）。开发板实测（包内 sigpolicy 的 off.txt）msedge.exe 的 3033
# 有 rk3588gpu_hmft_h264.dll 七条、rk3588gpu_umd12.dll 三条。Events 每项有 EventData 的 FileNameBuffer、
# ProcessNameBuffer、RequestedPolicy、ValidatedPolicy、Status（十进制）几个字段；ProcessNameBuffer 的文件名与 Exe 的
# 文件名相同（不区分大小写）才算本程序。同一文件、同一组策略与状态合为一条，按首次出现的次序，最多 Max 条，每条前写次数，
# 状态写成十六进制（3221226536 即 0xC0000428，STATUS_INVALID_IMAGE_HASH）。Other 是别的程序的条数。
function Get-CiRefusalLines([object[]]$Events, [string]$Exe, [int]$Max = 10) {
  $leaf = { param([string]$p) if (-not $p) { '' } else { ($p -split '[\\/]')[-1] } }
  $me = & $leaf $Exe
  $byKey = [ordered]@{}
  $total = 0; $other = 0
  foreach ($e in @($Events)) {
    if ($null -eq $e) { continue }
    $get = { param([string]$n) if ($e.PSObject.Properties[$n]) { [string]$e.$n } else { '' } }
    if ((& $leaf (& $get 'ProcessNameBuffer')) -ine $me) { $other++; continue }
    $total++
    $file = & $get 'FileNameBuffer'
    $st = & $get 'Status'; $sv = [uint64]0
    $stText = if ([uint64]::TryParse($st, [ref]$sv)) { '0x{0:X8}' -f $sv } else { $st }
    $key = "$(& $leaf $file) (RequestedPolicy=$(& $get 'RequestedPolicy') ValidatedPolicy=$(& $get 'ValidatedPolicy') Status=$stText) $file"
    if ($byKey.Contains($key)) { $byKey[$key]++ } else { $byKey[$key] = 1 }
  }
  [pscustomobject]@{
    Total = $total; Files = $byKey.Count; Other = $other
    Lines = [string[]]@($byKey.Keys | Select-Object -First $Max | ForEach-Object { "$($byKey[$_])x $_" })
  }
}

# hmftprobe list 的输出里，Chromium 枚举硬件编码器用的那一组（MFTEnum2，标志 MFT_ENUM_FLAG_HARDWARE |
# MFT_ENUM_FLAG_SORTANDFILTER = 0x44）是否在某个适配器下列出 Name。
function Get-MftListed([string[]]$Lines, [string]$Name) {
  foreach ($l in $Lines) {
    $m = [regex]::Match($l, '^MFTEnum2 flags=0x44 adapter=\S+ idx=\d+ name="([^"]*)"')
    if ($m.Success -and $m.Groups[1].Value -eq $Name) { return $true }
  }
  return $false
}

# 这一项的程序没有装在开发板上（清单里的安装位置没有 Exe，ExeFound 为假）时的结论：skip，原因写
# "<程序> is not installed (<路径> not found)"；装了时返回 $null。不判 fail：被测的是驱动在这个程序里的表现，
# 程序不在是开发板缺前提（SD 卡系统没有装 Chrome 一类）；也不记 info：info 是跑过、只记读数，这一项根本没有跑。
function Get-VidAppProgramSkip($App, [bool]$ExeFound) {
  if ($ExeFound) { return $null }
  [pscustomobject]@{ Result = 'skip'; Reason = "$($App.Program) is not installed ($($App.Exe) not found)" }
}

# 前提的核对。Facts：VideoOk、VideoReason、H264、Hevc（on|off）、Av1Node、EncNode（0 表示没有节点）、
# MftListed（布尔）、MftNote、Files（文件名 → 是否存在）；片源项另读 ClipReason
# （Get-VidAppClipFacts 的原因，空串为取到了帧数），盖板项另读 CoverScript（paint-screen.ps1 的路径，空串为没找到）。
# 返回不满足的各条（写出对象、读数与期望），全部满足时为空数组。
function Get-VidAppPrereq($App, $Facts) {
  $miss = @()
  if (-not $Facts.VideoOk) { return @("video is not running: $($Facts.VideoReason)") }
  foreach ($n in $App.Needs) {
    switch -Regex ($n) {
      '^h264$' { if ($Facts.H264 -ne 'on') { $miss += "VideoDecodeH264 is $($Facts.H264) (want on)" } }
      '^hevc$' { if ($Facts.Hevc -ne 'on') { $miss += "VideoDecodeHevc is $($Facts.Hevc) (want on)" } }
      '^av1$' { if (-not $Facts.Av1Node) { $miss += 'no AV1 node (video_jobs_inflight: av1 no node)' } }
      '^enc$' { if (-not $Facts.EncNode) { $miss += 'no encoding node (video_jobs_inflight: enc no node)' } }
      '^mft-h264$' { if (-not $Facts.MftListed) { $miss += "H.264 hardware encoder MFT not listed by MFTEnum2 flags=0x44 ($($Facts.MftNote))" } }
      '^clip$' { if ($Facts.ClipReason) { $miss += "clip frame counts: $($Facts.ClipReason)" } }
      '^cover$' { if (-not $Facts.CoverScript) { $miss += 'paint-screen.ps1 not found in the apps directory or the package directory (the cover needs it)' } }
      '^file:(.+)$' { $f = $Matches[1]; if (-not $Facts.Files[$f]) { $miss += "$f not found in the apps directory" } }
    }
  }
  return $miss
}

# 本项的计数读数：Counter 段的 done 增量（dec 为 video_jobs_enc、video_jobs_av1 以外各段的合计）与
# 各段故障类字段（fail、timeout、reset、fault）不为 0 的增量；reject 不算。
function Get-VidAppJobs($Delta, [string]$Counter) {
  $done = 0; $faults = @(); $have = $false
  foreach ($s in $Delta.Keys) {
    foreach ($k in @('fail', 'timeout', 'reset', 'fault')) {
      if ($Delta[$s].Contains($k) -and $Delta[$s][$k] -ne 0) { $faults += "$s $k +$($Delta[$s][$k])" }
    }
    $mine = switch ($Counter) {
      'dec' { $s -ne 'video_jobs_enc' -and $s -ne 'video_jobs_av1' }
      'av1' { $s -eq 'video_jobs_av1' }
      'enc' { $s -eq 'video_jobs_enc' }
    }
    if ($mine -and $Delta[$s].Contains('done')) { $done += $Delta[$s]['done']; $have = $true }
  }
  $label = switch ($Counter) { 'dec' { 'decode jobs' } 'av1' { 'video_jobs_av1 jobs' } 'enc' { 'video_jobs_enc jobs' } }
  [pscustomobject]@{ Done = $done; Have = $have; Faults = $faults; Label = $label }
}

# CDP 的两个 HTTP 端点（/json/version、/json/list 的 JSON 原文）里找浏览器目标与本项的页面目标。
# 页面目标：type 为 page、url 含 "/<PageFile>"（例如 /vid-play.html）的第一项；扩展的后台页与 Service Worker
# 不取。返回 Browser、BrowserWs、PageWs、PageUrl；缺哪一项时 Reason 写原因（其余字段为空串）。
function Get-CdpTargets([string]$VersionJson, [string]$ListJson, [string]$PageFile) {
  $r = [pscustomobject]@{ Browser = ''; BrowserWs = ''; PageWs = ''; PageUrl = ''; Reason = '' }
  try { $v = $VersionJson | ConvertFrom-Json -ErrorAction Stop } catch { $r.Reason = "/json/version is not JSON: $($_.Exception.Message)"; return $r }
  if ($null -eq $v -or -not $v.PSObject.Properties['webSocketDebuggerUrl']) { $r.Reason = '/json/version has no webSocketDebuggerUrl'; return $r }
  $r.BrowserWs = [string]$v.webSocketDebuggerUrl
  if ($v.PSObject.Properties['Browser']) { $r.Browser = [string]$v.Browser }
  try { $list = @($ListJson | ConvertFrom-Json -ErrorAction Stop) } catch { $r.Reason = "/json/list is not JSON: $($_.Exception.Message)"; return $r }
  $types = @()
  foreach ($t in $list) {
    if ($null -eq $t) { continue }
    $ty = if ($t.PSObject.Properties['type']) { [string]$t.type } else { '' }
    $url = if ($t.PSObject.Properties['url']) { [string]$t.url } else { '' }
    $types += $ty
    if ($ty -eq 'page' -and $url -like "*/$PageFile*" -and $t.PSObject.Properties['webSocketDebuggerUrl']) {
      $r.PageWs = [string]$t.webSocketDebuggerUrl; $r.PageUrl = $url
      return $r
    }
  }
  $r.Reason = "no page target for $PageFile in /json/list ($($types.Count) target(s): $(($types | Select-Object -Unique) -join ','))"
  return $r
}

# 页面目标上收到的 CDP 消息（每行一条 JSON）里的媒体事实 [推断：Media 域的事件格式按 browser_protocol.json
# 1.3，属性名与解码器名按 Chromium 源码；Runtime.consoleAPICalled 的参数格式本机没有协议原文]：
#   - Media.playerPropertiesChanged 的 kVideoDecoderName → DecoderNames（按出现次序去重），kIsPlatformVideoDecoder
#     → Platform（最后一次的值）；属性值若是带引号的 JSON 字符串，去掉引号。
#   - Media.playerCreated 计数 Players；Media.playerErrorsRaised 的错误条数计 Errors。
#   - Runtime.consoleAPICalled 的字符串参数里最后一条含 "VIDAPP RESULT " 的 → ResultLine。
# 没有解码器名时 Reason 写收到几条消息、几个播放器。不是 JSON 的行计入 BadLines，不中断。
function Get-CdpMediaFacts([string[]]$Lines) {
  $names = [Collections.Generic.List[string]]::new()
  $f = [pscustomobject]@{ Messages = 0; BadLines = 0; Players = 0; Errors = 0; DecoderNames = [string[]]@(); Platform = ''; ResultLine = ''; Reason = '' }
  $get = { param($o, [string]$n) if ($null -ne $o -and $o.PSObject.Properties[$n]) { $o.$n } else { $null } }
  $plain = { param([string]$s) if ($s.Length -ge 2 -and $s.StartsWith('"') -and $s.EndsWith('"')) { try { [string]($s | ConvertFrom-Json) } catch { $s.Trim('"') } } else { $s } }
  foreach ($l in $Lines) {
    if (-not "$l".Trim()) { continue }
    try { $m = $l | ConvertFrom-Json -ErrorAction Stop } catch { $f.BadLines++; continue }
    $f.Messages++
    $p = & $get $m 'params'
    switch ([string](& $get $m 'method')) {
      'Media.playerCreated' { $f.Players++ }
      'Media.playerErrorsRaised' { $e = & $get $p 'errors'; if ($null -ne $e) { $f.Errors += @($e).Count } }
      'Media.playerPropertiesChanged' {
        foreach ($pr in @(& $get $p 'properties')) {
          $n = [string](& $get $pr 'name'); $v = & $plain ([string](& $get $pr 'value'))
          if ($n -eq 'kVideoDecoderName' -and $v -and -not $names.Contains($v)) { $names.Add($v) }
          if ($n -eq 'kIsPlatformVideoDecoder') { $f.Platform = $v }
        }
      }
      'Runtime.consoleAPICalled' {
        foreach ($a in @(& $get $p 'args')) {
          $v = & $get $a 'value'
          if ($v -is [string] -and $v.Contains('VIDAPP RESULT ')) { $f.ResultLine = $v }
        }
      }
    }
  }
  $f.DecoderNames = [string[]]$names.ToArray()
  if (-not $names.Count) { $f.Reason = "no kVideoDecoderName property in $($f.Messages) CDP message(s), $($f.Players) player(s)" }
  return $f
}

# 页面目标上收到的 Media.playerMessagesLogged（每条 params.messages 是 {level, message} 的数组 [推断：格式按
# browser_protocol.json 1.3 的 Media.PlayerMessage]）里的媒体日志文字（只读读数，run 打印成 cdpmsg 行）。
# 解码器选择时每个初始化失败的解码器写一条 INFO "Cannot select <解码器> for video decoding. status=<状态>"，
# 状态里有错误码与配置 [参考: ext-src\chromium-media-select\decoder_selector.cc:264-267]；
# 平台解码器在 GPU 进程里写 "Selected D3DVideoDecoder adapter LUID…"、"D3DVideoDecoder is using D3D11|D3D12 backend"、
# "D3DVideoDecoder: <原因>" [参考: ext-src\chromium-media-select\d3d11_video_decoder_backend.cc:171,241,278]、
# [参考: ext-src\chromium-media-apps\d3d_video_decoder.cc:935-945]。
# 按"级别: 消息"去重；error 在前、warning 次之、提到解码器（decoder、Cannot select）的再次之、其余随后，同组按首次
# 出现的次序，最多 Max 条，每条前写次数；消息超过 Cut 个字符时截断并加 "..."（状态里的配置较长，缺省留 600 个字符）。
# 不是 JSON 的行与别的事件不计。
function Get-CdpPlayerMessages([string[]]$Lines, [int]$Max = 12, [int]$Cut = 600) {
  $byKey = [ordered]@{}
  $total = 0
  $get = { param($o, [string]$n) if ($null -ne $o -and $o.PSObject.Properties[$n]) { $o.$n } else { $null } }
  foreach ($l in @($Lines)) {
    if (-not "$l".Trim()) { continue }
    try { $m = $l | ConvertFrom-Json -ErrorAction Stop } catch { continue }
    if ([string](& $get $m 'method') -ne 'Media.playerMessagesLogged') { continue }
    foreach ($pm in @(& $get (& $get $m 'params') 'messages')) {
      if ($null -eq $pm) { continue }
      $lv = [string](& $get $pm 'level'); $msg = ([string](& $get $pm 'message')) -replace '\s+', ' '
      if ($msg.Length -gt $Cut) { $msg = $msg.Substring(0, $Cut) + '...' }
      $total++
      $key = "${lv}: $msg"
      if ($byKey.Contains($key)) { $byKey[$key].Count++; continue }
      $rank = if ($lv -eq 'error') { 0 } elseif ($lv -eq 'warning') { 1 } elseif ($msg -match '(?i)decoder|cannot select') { 2 } else { 3 }
      $byKey[$key] = [pscustomobject]@{ Key = $key; Count = 1; Rank = $rank; Order = $byKey.Count }
    }
  }
  $sorted = @($byKey.Values | Sort-Object Rank, Order | Select-Object -First $Max)
  [pscustomobject]@{
    Total = $total; Distinct = $byKey.Count
    Lines = [string[]]@($sorted | ForEach-Object { "$($_.Count)x $($_.Key)" })
  }
}

# SystemInfo.getInfo 的应答（整条消息 {"id":…,"result":{…}} 或只是 result 对象）里浏览器报的视频解码、编码
# 能力表，每项一串 "<profile> max <宽>x<高>"（编码另加 "@<分子>/<分母>"）。Reason 写解析不了的原因。
function Get-CdpVideoCaps([string]$Json) {
  $r = [pscustomobject]@{ Decode = [string[]]@(); Encode = [string[]]@(); Reason = '' }
  if (-not "$Json".Trim()) { $r.Reason = 'SystemInfo.getInfo reply is not JSON: empty'; return $r }
  try { $m = $Json | ConvertFrom-Json -ErrorAction Stop } catch { $r.Reason = "SystemInfo.getInfo reply is not JSON: $($_.Exception.Message)"; return $r }
  $get = { param($o, [string]$n) if ($null -ne $o -and $o.PSObject.Properties[$n]) { $o.$n } else { $null } }
  $res = & $get $m 'result'
  if ($null -eq $res) {
    $err = & $get $m 'error'
    if ($null -ne $err) { $r.Reason = "SystemInfo.getInfo error: $(& $get $err 'message')"; return $r }
    $res = $m
  }
  $gpu = & $get $res 'gpu'
  if ($null -eq $gpu) { $r.Reason = 'SystemInfo.getInfo reply has no gpu object'; return $r }
  $size = { param($s) "$(& $get $s 'width')x$(& $get $s 'height')" }
  $r.Decode = [string[]]@(foreach ($c in @(& $get $gpu 'videoDecoding')) { if ($null -ne $c) { "$(& $get $c 'profile') max $(& $size (& $get $c 'maxResolution'))" } })
  $r.Encode = [string[]]@(foreach ($c in @(& $get $gpu 'videoEncoding')) { if ($null -ne $c) { "$(& $get $c 'profile') max $(& $size (& $get $c 'maxResolution'))@$(& $get $c 'maxFramerateNumerator')/$(& $get $c 'maxFramerateDenominator')" } })
  return $r
}

# 解码器名的类别（名字取自 Chromium media/base/decoder.cc 的 GetDecoderName）：D3D11VideoDecoder（D3D11 与 D3D12
# 解码器共用这一类型）与 VDAVideoDecoder（Edge 经 MFT 的路径 [推断]）为 hw；FFmpeg、Vpx、Dav1d、Aom、Dav2d 为 sw；
# 其余（例如 MojoVideoDecoder、Unknown Video Decoder）为 other，不参与判定。
function Get-DecoderClass([string]$Name) {
  if ($Name -in @('D3D11VideoDecoder', 'VDAVideoDecoder')) { return 'hw' }
  if ($Name -in @('FFmpegVideoDecoder', 'VpxVideoDecoder', 'Dav1dVideoDecoder', 'AomVideoDecoder', 'Dav2dVideoDecoder')) { return 'sw' }
  return 'other'
}

# 判定。Result 是 Get-VidAppResultLine 的结果（没有结果行为 $null）；Delta 是两次计数的增量；UmdLines 是本次
# 浏览器进程的用户态驱动日志段；Missing 是 Get-VidAppPrereq 的结果。返回 Result（pass|fail|info）与 Reason。
#   前提不满足 → info，写缺什么。
#   info 项 → 有 JobsMin 且计数达标、没有故障类增量时 pass，否则 info；原因写读数，是已知限制（Known）时末尾另加
#           "; known limitation: <Known>"。
#   hw 项 → 依次核：有结果行、error=na、帧数达门槛、计数增量不低于帧数的 0.9 倍（向上取整）、故障类增量为 0；
#           只计硬件编码段：chrome_debug.log 里有 FALLBACK_SOFTWARE（那一段 Chromium 换成了软件编码，帧不经本驱动）
#           时不按 0.9 倍判，硬件编过的段至少一帧、故障类增量为 0 即算数，回落按段数写进原因（分级）；
#           编码项（Counter 为 enc）另要结果行的 encimpl 不是 OpenH264（软件编码器；没有这一字段时只按计数判）。
#           播放类的 nosb 另要 GPU 进程日志里 "video: caps summary" 的 reported= 含 H.264 与 "video: EndFrame decoder" 行
#           （WebRTC 的 nosb 项判的是编码，不核这两行）。
#           片源项（FramesWant 大于 0）不用门槛：页面帧数等于片源的 shown（FramesWant），计数增量等于片源的 coded
#           （JobsWant，一帧一个作业），故障类增量为 0。
#           页面结果行带 steadyenc/steadydec（分辨率稳定之后那一段的帧数）时，原因末尾另写这一段，只记录：
#           "; steady window (resolution unchanged for <秒> s, <宽>x<高>): decoded=<n> of <m> encoded, dropped=<k> (reading only)"。
#           解码帧数的判据不看它。
#           第一项不符即 fail 并写读数与期望；全部相符为 pass。
#   Cdp 是 Get-CdpMediaFacts 的结果（Reason 可由运行层改写成连不上的原因）；为 $null 时（wmp、单测的旧用例）
#   不写解码器名。播放类（play、mse）给了 Cdp 时：hw 项取得的解码器名里有软件解码器（Get-DecoderClass 为 sw）
#   → 有结果行之后即 fail 并写名字；其余情形结论不变，原因末尾加 "; decoder <名字>" 或
#   "; decoder name: not available (<原因>)"。
#   Ui 是 Get-WmpUiFacts 的结果（只有 wmp 给）：info 项计数达标时另要 Ui.Ready 才记 pass，原因末尾加
#   "; ui ready: …" 或 "; ui not ready: …"。为 $null 时不看界面。
function Get-VidAppVerdict($App, $Result, $Delta, [string[]]$UmdLines, [string[]]$Missing, $Cdp = $null, $Ui = $null, [string[]]$DeclogLines = @()) {
  if (@($Missing).Count) { return [pscustomobject]@{ Result = 'info'; Reason = "prerequisite not met: $(@($Missing) -join '; ')" } }
  $j = Get-VidAppJobs $Delta $App.Counter
  $jobsText = if ($j.Have) { "$($j.Label) +$($j.Done)" } else { "$($j.Label) line missing in gpudiag state" }
  $faultText = if ($j.Faults.Count) { "fault deltas: $($j.Faults -join ', ')" } else { 'fault deltas 0' }
  $v = if ($Result) { $Result.Values } else { $null }
  $page = if ($Result) { $Result.Line } else { 'no VIDAPP RESULT line' }
  $dec = ''; $swNames = @()
  if ($null -ne $Cdp -and $App.Kind -in @('play', 'mse')) {
    $names = @($Cdp.DecoderNames)
    $swNames = @($names | Where-Object { (Get-DecoderClass $_) -eq 'sw' })
    $dec = if ($names.Count) { "; decoder $($names -join ',')" } else { "; decoder name: not available ($($Cdp.Reason))" }
  }
  $uiText = if ($null -ne $Ui) { "; ui $(if ($Ui.Ready) { 'ready' } else { 'not ready' }): $($Ui.Text)" } else { '' }
  if ($App.Expect -eq 'info') {
    if ($App.JobsMin -gt 0 -and $j.Have -and $j.Done -ge $App.JobsMin -and -not $j.Faults.Count -and ($null -eq $Ui -or $Ui.Ready)) {
      return [pscustomobject]@{ Result = 'pass'; Reason = "$jobsText (want >= $($App.JobsMin)), $faultText; $page$dec$uiText" }
    }
    $want = if ($App.JobsMin -gt 0) { " (pass needs >= $($App.JobsMin)$(if ($null -ne $Ui) { ' and a ready player window' }))" } else { '' }
    $known = if ($App.PSObject.Properties['Known'] -and $App.Known) { "; known limitation: $($App.Known)" } else { '' }
    return [pscustomobject]@{ Result = 'info'; Reason = "$jobsText$want, $faultText; $page$dec$uiText$known" }
  }
  $fail = { param($why) [pscustomobject]@{ Result = 'fail'; Reason = "$why$dec" } }
  if ($null -eq $Result) { return & $fail "no VIDAPP RESULT line in chrome_debug.log; $jobsText, $faultText" }
  if ($swNames.Count) { return [pscustomobject]@{ Result = 'fail'; Reason = "decoder $($swNames -join ',') is a software decoder (want D3D11VideoDecoder or VDAVideoDecoder); $jobsText, $faultText; $page" } }
  if ($v['error'] -ne 'na') { return & $fail "page error=$($v['error']) (want na); $jobsText; $page" }
  $isD3d12Enc = [bool]($App.PSObject.Properties['D3d12Enc'] -and $App.D3d12Enc)
  if ($App.Counter -eq 'enc' -and "$($v['encimpl'])" -match '(?i)openh264') {
    $wantEnc = if ($isD3d12Enc) { 'D3D12VideoEncodeAccelerator' } else { 'the hardware MFT' }
    return & $fail "encimpl=$($v['encimpl']) is the software encoder (want $wantEnc); $jobsText; $page"
  }
  if ($isD3d12Enc -and "$($v['encimpl'])" -match '(?i)mediafoundation') {
    return & $fail "encimpl=$($v['encimpl']) used MediaFoundation (want D3D12VideoEncodeAccelerator, not OpenH264 or MediaFoundation); $jobsText; $page"
  }
  $fs = [string]$v[$App.FramesKey]
  $frames = 0
  if (-not [int]::TryParse($fs, [ref]$frames)) { return & $fail "$($App.FramesKey)=$fs is not a number; $jobsText; $page" }
  if ($App.FramesWant -gt 0) {
    if ($frames -ne $App.FramesWant) { return & $fail "$($App.FramesKey)=$frames (want $($App.FramesWant) = the clip's shown frames); $jobsText; $page" }
    if (-not $j.Have) { return & $fail "$jobsText (want $($App.JobsWant)); $page" }
    if ($j.Done -ne $App.JobsWant) { return & $fail "$jobsText (want $($App.JobsWant) = the clip's coded frames, one job each); $page" }
    if ($j.Faults.Count) { return & $fail "$faultText (want 0); $jobsText; $page" }
    return [pscustomobject]@{ Result = 'pass'; Reason = "$($App.FramesKey)=$frames (want $($App.FramesWant)), $jobsText (want $($App.JobsWant)), $faultText$dec" }
  }
  if ($frames -lt $App.FramesMin) { return & $fail "$($App.FramesKey)=$frames (want >= $($App.FramesMin)); $jobsText; $page" }
  $need = [int][math]::Ceiling(0.9 * $frames)
  # 只计硬件编码段（A5.1）：Chromium 的编码器包装在硬件初始化失败时把那一段整个换成软件编码，chrome_debug.log 里写
  # FALLBACK_SOFTWARE；这些帧不经本驱动的编码作业，而结果行的 framesencoded 把硬件与软件编的都算进去。带宽受限、
  # 分辨率来回变时逐段回落，计数增量与 framesencoded 一比就误判（开发板实测 536 帧里只有 263 帧走硬件，判 FAIL）。
  # 回落过的那一遍不拿这条比例判：硬件编过的段只要没有故障、至少编了一帧就算数，回落按段数单列在原因里（分级），
  # 不混进比例。没有回落时比例照旧。
  $swFallback = @($DeclogLines | Where-Object { $_ -match 'FALLBACK_SOFTWARE' }).Count
  $swText = if ($swFallback -gt 0) {
    "; software fallback in $swFallback segment(s) (graded, not counted: hardware encoded $($j.Done) of $frames $($App.FramesKey) frames)"
  } else { '' }
  if (-not $j.Have) { return & $fail "$jobsText (want >= $need); $page" }
  if ($swFallback -gt 0) {
    if ($j.Done -lt 1) { return & $fail "$jobsText (want >= 1: the hardware encoder ran at least one of the $($App.FramesKey) $frames frames; $swFallback segment(s) fell back to software and are not counted)$swText; $page" }
  } elseif ($j.Done -lt $need) {
    return & $fail "$jobsText (want >= $need = ceil(0.9 * $($App.FramesKey) $frames)); $page"
  }
  if ($j.Faults.Count) { return & $fail "$faultText (want 0); $jobsText; $page" }
  $d3d12Text = ''
  if ($isD3d12Enc) {
    # 软件回落单独分级（见上）：这里只判硬件编码器自己报的错，回落的那几段不判 FAIL。
    $badDeclog = @($DeclogLines | Where-Object { $_ -match 'd3d12_video_encode_h264_delegate\.cc|D3D12VEA error' })
    if ($badDeclog.Count) { return & $fail "declog reports D3D12VEA error ($($badDeclog[0])); $jobsText; $page" }
    $badUmd = @($UmdLines | Where-Object { $_ -match 'pfnEncodeFrame: invalid argument|venc_h264_slice_poc2 failed' })
    if ($badUmd.Count) { return & $fail "d3d12umd log reports encode/rewrite rejection ($($badUmd[0])); $jobsText; $page" }
    $decoded = 0
    if (-not [int]::TryParse([string]$v['framesdecoded'], [ref]$decoded)) { return & $fail "framesdecoded=$($v['framesdecoded']) is not a number; $jobsText; $page" }
    # 解码帧数的判据是整段的 0.9 倍（ceil(0.9 × framesencoded)）：帧都发到了、接收端却丢了一批，正是这一项要判的缺陷。
    # 分辨率稳定之后那一段的帧数（页面每秒取一次 getStats，算出最后一次分辨率变化之后那一段的 steadyenc、steadydec 与
    # steadydropped）只写进原因行，用来看丢帧落在爬坡期还是稳态；判据不看它，换不换等软件编码的对照步的读数。
    $steadyText = ''
    $senc = 0; $sdec = 0
    if ([int]::TryParse([string]$v['steadyenc'], [ref]$senc) -and [int]::TryParse([string]$v['steadydec'], [ref]$sdec) -and $senc -gt 0) {
      $steadyText = "; steady window (resolution unchanged for $($v['steadysecs']) s, $($v['steadyw'])x$($v['steadyh'])): decoded=$sdec of $senc encoded, dropped=$($v['steadydropped']) (reading only)"
    }
    if ($decoded -lt $need) { return & $fail "framesdecoded=$decoded (want >= $need = ceil(0.9 * framesencoded $frames))$steadyText; $jobsText; $page" }
    $pli = 0
    if (-not [int]::TryParse([string]$v['pli'], [ref]$pli)) { return & $fail "pli=$($v['pli']) is not a number (want 0); $jobsText; $page" }
    if ($pli -ne 0) { return & $fail "pli=$pli (want 0: nonzero PLI indicates reference mismatch or broken bitstream); $jobsText; $page" }
    $pixSamples = 0
    if (-not [int]::TryParse([string]$v['pixsamples'], [ref]$pixSamples) -or $pixSamples -lt 3) {
      return & $fail "pixsamples=$($v['pixsamples']) (want >= 3 sampled loopback frames); $jobsText; $page"
    }
    $pixErr = 0.0
    if (-not [double]::TryParse([string]$v['pixerr'], [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$pixErr)) {
      return & $fail "pixerr=$($v['pixerr']) is not a number (want <= 20); $jobsText; $page"
    }
    if ($pixErr -gt 20.0) { return & $fail "pixerr=$pixErr (want <= 20: decoded picture differs from test pattern); $jobsText; $page" }
    $pixMoved = 0
    if (-not [int]::TryParse([string]$v['pixmoved'], [ref]$pixMoved) -or $pixMoved -lt 2) {
      return & $fail "pixmoved=$($v['pixmoved']) (want >= 2 distinct block positions, picture may be frozen); $jobsText; $page"
    }
    $d3d12Text = "; d3d12enc: decoded=$decoded, pli=$pli, pixerr=$pixErr ($pixSamples samples, $pixMoved pos)$steadyText"
  }
  $umdText = ''
  if ($App.Nosb -and $App.Kind -ne 'rtc') {
    $caps = @($UmdLines | Where-Object { $_ -match 'video: caps summary ' })
    $capsH264 = @($caps | Where-Object { $_ -match '\sreported=\[([^\]]*)\]' -and $Matches[1] -match '(^|;)H\.264(;|$)' })
    $endFrame = @($UmdLines | Where-Object { $_ -match 'video: EndFrame decoder ' })
    if (-not $caps.Count) { return & $fail "no 'video: caps summary' line in the browser's user-mode driver log ($(@($UmdLines).Count) line(s)); $jobsText; $page" }
    if (-not $capsH264.Count) {
      $rep = if ($caps[0] -match '\sreported=\[([^\]]*)\]') { $Matches[1] } else { '(no reported= field)' }
      return & $fail "video: caps summary reported=[$rep] (want H.264 in it); $jobsText; $page"
    }
    if (-not $endFrame.Count) { return & $fail "no 'video: EndFrame decoder' line in the browser's user-mode driver log; $jobsText; $page" }
    $umdText = '; umd: caps summary reports H.264, EndFrame decoder seen'
  }
  $jobsWant = if ($swFallback -gt 0) { '>= 1, software fallback graded' } else { ">= $need" }
  [pscustomobject]@{ Result = 'pass'; Reason = "$($App.FramesKey)=$frames (want >= $($App.FramesMin)), $jobsText (want $jobsWant), $faultText$swText$d3d12Text$umdText$dec" }
}

# gpudiag.ps1 的缺省位置：驱动包按驱动版本装在 C:\rock5t\drivers\rk3588gpu\<版本>\。
function Get-PackageDir([string]$DriverVersion) {
  if (-not $DriverVersion) { return '' }
  return "C:\rock5t\drivers\rk3588gpu\$DriverVersion"
}

# 本 GPU 适配器的读数：按设备实例号认（PNPDeviceID 以 ACPI\RKCP3005\0 开头，即硬件 ID），不看显示名——适配器报的
# 名字随 INF 改（改为 "RK3588 GPU" 之后按 *Mali* 找就一个也找不到）。没有实例号相符的控制器时不猜别的控制器，
# Note 写原因并把看到的控制器列出来（与 tools\board\perf-bench.ps1 的 Get-GpuDriverInfo 同一规则）。
function Get-VidGpuAdapter([object[]]$Controllers = @(), [string]$InstanceId = '') {
  $r = [pscustomobject]@{ Version = ''; Name = ''; PnpId = ''; Note = '' }
  if (-not $InstanceId) { $r.Note = 'no device instance ID given'; return $r }
  $all = @($Controllers | Where-Object { $null -ne $_ })
  $hit = @($all | Where-Object { [string]$_.PNPDeviceID -like "$InstanceId*" }) | Select-Object -First 1
  if (-not $hit) {
    $seen = @($all | ForEach-Object { "$($_.Name) [$($_.PNPDeviceID)] driver $($_.DriverVersion)" })
    $r.Note = "no Win32_VideoController with PNPDeviceID ${InstanceId}*; controllers: $($seen -join '; ')"
    return $r
  }
  $r.Version = "$($hit.DriverVersion)"
  $r.Name = "$($hit.Name)"
  $r.PnpId = "$($hit.PNPDeviceID)"
  return $r
}

# ---------------------------------------------------------------------------------------------
# 板上的部分
# ---------------------------------------------------------------------------------------------

$Utf8 = [Text.UTF8Encoding]::new($false)
$InstanceId = 'ACPI\RKCP3005\0'
# setup_wm：Windows Media Player 第一次启动的设置程序 [推断]，残留时一并结束。
$ProcNames = @('msedge', 'chrome', 'wmplayer', 'setup_wm')
# 窗口清单（winlist）在会话 1 里运行的就是本脚本：开发板切片里它与页面一起在 AppsDir，控制台用户读得到。
$SelfPath = $PSCommandPath
$TaskPrefix = 'rock5t-vidapps-'
# 片源清单的文件名（tools/board/vid-av1web.py 写出，与片源一起放在 AppsDir）。
$ClipManifest = 'av1web-manifest.txt'
# 驱动包里 H.264 硬件编码 MFT 的友好名（上游 Media Foundation 编码前端的名字）。
$MftH264Name = 'Microsoft AVC DX12 Encoder HMFT'

# 会话 0 运行一个外部程序并取全部输出，到时结束进程树。
# 进度行直接写标准输出（函数的返回值只有判定结果）。
function Say([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush() }

function Invoke-Captured([string]$Exe, [string[]]$ArgList, [int]$Limit) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  $p = [Diagnostics.Process]::Start($psi)
  $o = $p.StandardOutput.ReadToEndAsync(); $e = $p.StandardError.ReadToEndAsync()
  $timedOut = -not $p.WaitForExit($Limit * 1000)
  if ($timedOut) { try { $p.Kill($true) } catch { } }
  $text = ''
  if ($o.Wait(5000)) { $text += $o.Result }
  if ($e.Wait(1000) -and $e.Result) { $text += "`n" + $e.Result }
  [pscustomobject]@{ Lines = [string[]]($text -split "`r?`n"); TimedOut = $timedOut }
}

function Invoke-GpudiagState([string]$Path, [string]$SaveTo) {
  $r = Invoke-Captured ([Environment]::ProcessPath) @('-NoProfile', '-File', $Path, 'state') 60
  [IO.File]::WriteAllLines($SaveTo, $r.Lines, $Utf8)
  if ($r.TimedOut) { Say "gpudiag state: still running after 60 s, terminated" }
  return $r.Lines
}

# 适配器类键里两个专利开关的读数（只读）；读不到时两个都按关并写原因。
function Read-PatentSwitches {
  $r = [pscustomobject]@{ H264 = 'off'; Hevc = 'off'; Note = '' }
  try {
    $drv = (Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName DEVPKEY_Device_Driver -ErrorAction Stop).Data
    $key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey("SYSTEM\CurrentControlSet\Control\Class\$drv")
    if (-not $key) { $r.Note = "class key ...\Class\$drv not readable: both switches taken as off"; return $r }
    $raw = @()
    foreach ($n in @('VideoDecodeH264', 'VideoDecodeHevc')) {
      $v = $key.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
      $k = if ($null -ne $v) { [string]$key.GetValueKind($n) } else { '' }
      $s = Get-SwitchState $v $k
      if ($n -eq 'VideoDecodeH264') { $r.H264 = $s } else { $r.Hevc = $s }
      $raw += "$n=$(if ($null -eq $v) { 'absent' } else { "$k $v" }) -> $s"
    }
    $key.Dispose()
    $r.Note = "class key ...\Class\${drv}: $($raw -join ', ')"
  } catch { $r.Note = "patent switches not readable ($($_.Exception.Message)): both taken as off" }
  return $r
}

function Stop-AppProcesses {
  foreach ($n in $ProcNames) { Get-Process -Name $n -ErrorAction SilentlyContinue | ForEach-Object { try { $_.Kill($true) } catch { } } }
}

# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
# 开盖板：一次性交互计划任务（与浏览器同一个控制台用户）在会话 1 以本进程的 pwsh 运行 paint-screen.ps1，等它写出
# ReadyFile，最多 30 秒。返回空串表示盖板已在屏上；否则返回原因（计划任务已经结束时带上它的结果码）。
function Start-VidAppCover([string]$Case, [string]$Task, [string]$Script, [int]$Seconds, [string]$ReadyFile, [string]$User) {
  try {
    Remove-Item -LiteralPath $ReadyFile -Force -ErrorAction SilentlyContinue
    $pwsh = [Environment]::ProcessPath
    $coverArgs = Get-VidAppCoverArgs $Script $Seconds $ReadyFile
    Say "cover: `"$pwsh`" $coverArgs"
    $action = New-ScheduledTaskAction -Execute $pwsh -Argument $coverArgs -WorkingDirectory $AppsDir
    $principal = New-Session1Principal -UserId $User -Limited -Reason 'the cover sits over the browser window: it keeps the token of the browser task it covers'
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($Seconds + 60))
    Register-ScheduledTask -TaskName $Task -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    Start-ScheduledTask -TaskName $Task
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt 30) {
      if (Test-Path -LiteralPath $ReadyFile) {
        $shown = @(Get-Content -LiteralPath $ReadyFile -ErrorAction SilentlyContinue) | Select-Object -First 1
        Say "COVER-SHOWN $Case $(Get-Date -Format 'HH:mm:ss') after $([int]$sw.Elapsed.TotalSeconds) s: $shown"
        return ''
      }
      # 计划任务已经回到 Ready（paint-screen.ps1 退出了）而没有写出文件：不再等。
      if ($sw.Elapsed.TotalSeconds -gt 5 -and (Get-ScheduledTask -TaskName $Task).State -eq 'Ready') {
        $info = Get-ScheduledTaskInfo -TaskName $Task
        return "paint-screen.ps1 ended without writing $ReadyFile (task last result 0x$('{0:X8}' -f $info.LastTaskResult))"
      }
      Start-Sleep -Milliseconds 250
    }
    return "no $ReadyFile within 30 s (task state $((Get-ScheduledTask -TaskName $Task).State))"
  } catch { return "cover task: $($_.Exception.Message)" }
}

# 结束并注销一个辅助计划任务（盖板：结束 paint-screen.ps1 的进程，窗口随之消失；窗口清单同理）。
function Stop-VidAppTask([string]$Task) {
  try { Stop-ScheduledTask -TaskName $Task -ErrorAction SilentlyContinue } catch { }
  try { Unregister-ScheduledTask -TaskName $Task -Confirm:$false -ErrorAction Stop } catch { Say "task $Task not unregistered: $($_.Exception.Message)" }
}

# 开窗口清单：一次性交互计划任务（控制台用户）在会话 1 以本进程的 pwsh 运行本脚本的 winlist，等它写出 WINLIST START，
# 最多 20 秒（Add-Type 编译要几秒）。返回空串表示已在列；否则返回原因（不拦下这一项：Get-WmpUiFacts 会判不就绪）。
# pwsh 的控制台窗口在盖板下面（-NoCover 时在屏上：深色背景、没有文字），任务结束时消失。
function Start-VidAppWinlist([string]$Task, [string]$Names, [int]$Secs, [string]$File, [string]$User) {
  try {
    Remove-Item -LiteralPath $File -Force -ErrorAction SilentlyContinue
    $pwsh = [Environment]::ProcessPath
    $wlArgs = Get-VidAppWinlistArgs $SelfPath $Names $Secs $File
    Say "winlist: `"$pwsh`" $wlArgs"
    $action = New-ScheduledTaskAction -Execute $pwsh -Argument $wlArgs -WorkingDirectory $AppsDir
    $principal = New-Session1Principal -UserId $User -Limited -Reason 'the window list runs beside the unelevated Media Player task with the same token; it only enumerates windows and writes under the apps dir'
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($Secs + 60))
    Register-ScheduledTask -TaskName $Task -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    Start-ScheduledTask -TaskName $Task
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt 20) {
      $l = @(Read-SharedLines $File)
      $err = @($l | Where-Object { $_ -match '^WINLIST ERROR ' })
      if ($err.Count) { return $err[0] }
      if (@($l | Where-Object { $_ -match '^WINLIST START ' }).Count) { Say "WINLIST-STARTED after $([int]$sw.Elapsed.TotalSeconds) s"; return '' }
      if ($sw.Elapsed.TotalSeconds -gt 5 -and (Get-ScheduledTask -TaskName $Task).State -eq 'Ready') {
        return "winlist ended without WINLIST START (task last result 0x$('{0:X8}' -f (Get-ScheduledTaskInfo -TaskName $Task).LastTaskResult))"
      }
      Start-Sleep -Milliseconds 250
    }
    return "no WINLIST START in $File within 20 s (task state $((Get-ScheduledTask -TaskName $Task).State))"
  } catch { return "winlist task: $($_.Exception.Message)" }
}

# 会话 1 里运行（winlist）：每 500 毫秒列一次 Names 各进程的可见顶层窗口，新出现、类名或标题变了时写一行 WIN，不再可见
# 时写 GONE（行形见 Get-WmpUiFacts）。见过这些进程之后它们都结束了，或到 Secs 秒，写 WINLIST DONE 退出。只读窗口，
# 不动它们。
function Invoke-VidAppWinlist([string[]]$Names, [int]$Secs, [string]$File) {
  $inv = [Globalization.CultureInfo]::InvariantCulture
  $append = { param([string]$s) [IO.File]::AppendAllText($File, $s + "`n", $Utf8) }
  try {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
namespace VidApps {
  public static class TopWindows {
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }
    delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr hwnd, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out RECT r);
    // 可见、宽高都大于 0、属于 pids 里某个进程的顶层窗口，每个一串 "<hwnd>\t<pid>\t<类名>\t<宽>\t<高>\t<标题>"。
    public static List<string> Visible(int[] pids) {
      var want = new HashSet<uint>();
      foreach (int p in pids) want.Add((uint)p);
      var list = new List<string>();
      EnumProc cb = (h, l) => {
        if (!IsWindowVisible(h)) return true;
        uint pid; GetWindowThreadProcessId(h, out pid);
        if (!want.Contains(pid)) return true;
        RECT r; if (!GetWindowRect(h, out r)) return true;
        int w = r.Right - r.Left, hh = r.Bottom - r.Top;
        if (w <= 0 || hh <= 0) return true;
        var c = new StringBuilder(256); GetClassName(h, c, c.Capacity);
        var t = new StringBuilder(512); GetWindowText(h, t, t.Capacity);
        string title = t.ToString().Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' ');
        list.Add(string.Format("0x{0:x}\t{1}\t{2}\t{3}\t{4}\t{5}", h.ToInt64(), pid, c.ToString().Replace('\t', ' '), w, hh, title));
        return true;
      };
      EnumWindows(cb, IntPtr.Zero);
      GC.KeepAlive(cb);
      return list;
    }
  }
}
'@
  } catch { & $append "WINLIST ERROR Add-Type failed: $($_.Exception.Message)"; return }
  & $append "WINLIST START $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') process=$($Names -join ',') seconds=$Secs"
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $known = @{}; $samples = 0; $seen = $false; $why = "time limit $Secs s"
  while ($sw.Elapsed.TotalSeconds -lt $Secs) {
    $t = $sw.Elapsed.TotalSeconds.ToString('0.0', $inv)
    $pidName = @{}
    foreach ($p in @(Get-Process -Name $Names -ErrorAction SilentlyContinue)) { $pidName[[int]$p.Id] = $p.ProcessName }
    if ($pidName.Count) { $seen = $true } elseif ($seen) { $why = 'the watched processes ended'; break }
    $now = @{}
    if ($pidName.Count) {
      foreach ($s in [VidApps.TopWindows]::Visible([int[]]@($pidName.Keys))) {
        $p = $s -split "`t", 6
        $now[$p[0]] = $true
        $key = "$($p[2])|$($p[5])"
        if ($known[$p[0]] -ne $key) {
          $known[$p[0]] = $key
          & $append "WIN $t hwnd=$($p[0]) pid=$($p[1]) proc=$($pidName[[int]$p[1]]) class=$($p[2]) size=$($p[3])x$($p[4]) title=$($p[5])"
        }
      }
    }
    foreach ($h in @($known.Keys)) { if (-not $now.ContainsKey($h)) { & $append "GONE $t hwnd=$h"; $known.Remove($h) } }
    $samples++
    Start-Sleep -Milliseconds 500
  }
  & $append "WINLIST DONE samples=$samples ($why)"
}

# 读一个注册表值的原样（只读）。Spec 取 Get-WmpFirstRunValues 的一项。
function Open-WmpBaseKey($Spec) {
  $hive = if ($Spec.Hive -eq 'HKLM') { [Microsoft.Win32.RegistryHive]::LocalMachine } else { [Microsoft.Win32.RegistryHive]::Users }
  return [Microsoft.Win32.RegistryKey]::OpenBaseKey($hive, [Microsoft.Win32.RegistryView]$Spec.View)
}

# wmp-play-h264：写跳过第一次启动向导的值。先读全部原值再写（两个视图可能是同一个键，先写一个会改掉另一个的"原值"）。
# 打印一行 "WMP-FIRSTRUN <项> preset: <值> <原值> -> 1; …"，返回原值表交给 Restore-WmpFirstRun。
function Set-WmpFirstRun([string]$Case, [string]$User) {
  $notes = @()
  $sid = try { ([Security.Principal.NTAccount]$User).Translate([Security.Principal.SecurityIdentifier]).Value } catch { $notes += "no SID for ${User} ($($_.Exception.Message)): the per-user value is not written"; '' }
  $saved = [Collections.Generic.List[object]]::new()
  foreach ($s in @(Get-WmpFirstRunValues $sid)) {
    try {
      $b = Open-WmpBaseKey $s
      $k = $b.OpenSubKey($s.Key)
      $o = [pscustomobject]@{ Spec = $s; KeyExisted = ($null -ne $k); Exists = $false; Kind = $null; Value = $null; Written = $false }
      if ($k) {
        $v = $k.GetValue($s.Name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        if ($null -ne $v) { $o.Exists = $true; $o.Kind = $k.GetValueKind($s.Name); $o.Value = $v }
        $k.Dispose()
      }
      $b.Dispose()
      $saved.Add($o)
    } catch { $notes += "$($s.Label) not read ($($_.Exception.Message))" }
  }
  foreach ($o in $saved) {
    $old = if ($o.Exists) { "$($o.Kind) $($o.Value)" } else { 'absent' }
    try {
      $b = Open-WmpBaseKey $o.Spec
      $k = $b.CreateSubKey($o.Spec.Key, $true)
      $k.SetValue($o.Spec.Name, [int]$o.Spec.Value, [Microsoft.Win32.RegistryValueKind]::DWord)
      $k.Dispose(); $b.Dispose()
      $o.Written = $true
      $notes += "$($o.Spec.Label) $old -> $($o.Spec.Value)"
    } catch { $notes += "$($o.Spec.Label) $old not written ($($_.Exception.Message))" }
  }
  Say "WMP-FIRSTRUN $Case preset: $($notes -join '; ')"
  return , $saved.ToArray()
}

# 按原值恢复（反序）：写之前没有的值删去，键是本次新建的且已空时删去键。全部成功时打印
# "WMP-FIRSTRUN <项> restored: …"，有一项失败时打印 "WMP-FIRSTRUN <项> restore-failed: …"。
function Restore-WmpFirstRun([string]$Case, [object[]]$Saved) {
  $notes = @(); $bad = 0
  for ($i = $Saved.Count - 1; $i -ge 0; $i--) {
    $o = $Saved[$i]
    if (-not $o.Written) { continue }
    try {
      $b = Open-WmpBaseKey $o.Spec
      if ($o.Exists) {
        $k = $b.CreateSubKey($o.Spec.Key, $true)
        $k.SetValue($o.Spec.Name, $o.Value, $o.Kind)
        $k.Dispose()
        $notes += "$($o.Spec.Label) -> $($o.Kind) $($o.Value)"
      } else {
        $k = $b.OpenSubKey($o.Spec.Key, $true)
        if ($k) {
          $k.DeleteValue($o.Spec.Name, $false)
          $empty = ($k.ValueCount -eq 0 -and $k.SubKeyCount -eq 0)
          $k.Dispose()
          if (-not $o.KeyExisted -and $empty) { $b.DeleteSubKey($o.Spec.Key, $false) }
        }
        $notes += "$($o.Spec.Label) -> absent"
      }
      $b.Dispose()
    } catch { $bad++; $notes += "$($o.Spec.Label) not restored ($($_.Exception.Message))" }
  }
  Say "WMP-FIRSTRUN $Case $(if ($bad) { 'restore-failed' } else { 'restored' }): $(if ($notes.Count) { $notes -join '; ' } else { 'nothing was written' })"
}

# 共享读日志文件（浏览器还在写）。
function Read-SharedLines([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { return [string[]]@() }
  $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
  try { $sr = [IO.StreamReader]::new($fs, $Utf8); return [string[]]($sr.ReadToEnd() -split "`r?`n") } finally { $fs.Dispose() }
}

# ---- CDP 的薄层：HTTP 端点与 WebSocket 收发。解析都在上面的纯函数里。----

function Get-CdpHttp([string]$Path) {
  try {
    $r = Invoke-WebRequest -Uri "http://127.0.0.1:$CdpPort$Path" -TimeoutSec 3 -UseBasicParsing -ErrorAction Stop
    return [pscustomobject]@{ Ok = $true; Text = [string]$r.Content; Err = '' }
  } catch { return [pscustomobject]@{ Ok = $false; Text = ''; Err = "http://127.0.0.1:$CdpPort${Path}: $($_.Exception.Message)" } }
}

# 连一个目标的 WebSocket。返回接收状态：Ws、接收缓冲、未完成的 ReceiveAsync、拼消息的内存流、收到的消息行。
function Open-CdpSocket([string]$Url) {
  $ws = [Net.WebSockets.ClientWebSocket]::new()
  if (-not $ws.ConnectAsync([Uri]$Url, [Threading.CancellationToken]::None).Wait(5000)) { $ws.Abort(); throw "WebSocket connect to $Url timed out after 5 s" }
  [pscustomobject]@{ Ws = $ws; Buf = [byte[]]::new(65536); Pending = $null; Ms = [IO.MemoryStream]::new(); Lines = [Collections.Generic.List[string]]::new(); Err = '' }
}

function Send-CdpCommand($Rx, [int]$Id, [string]$Method, $Params = $null) {
  $b = $Utf8.GetBytes((Format-CdpCommand $Id $Method $Params))
  if (-not $Rx.Ws.SendAsync([ArraySegment[byte]]::new($b), [Net.WebSockets.WebSocketMessageType]::Text, $true, [Threading.CancellationToken]::None).Wait(5000)) {
    throw "WebSocket send $Method timed out after 5 s"
  }
}

# 收下已经到达的消息，最多等 WaitMs 毫秒；没收完的 ReceiveAsync 留到下一次调用（不取消，取消会关掉连接）。
# 一条消息可能分成几帧，按 EndOfMessage 拼齐后作为一行（换行换成空格）记入 Lines。
function Receive-CdpMessages($Rx, [int]$WaitMs) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while (-not $Rx.Err) {
    if ($null -eq $Rx.Pending) {
      if ($Rx.Ws.State -ne [Net.WebSockets.WebSocketState]::Open) { $Rx.Err = "socket state $($Rx.Ws.State)"; break }
      $Rx.Pending = $Rx.Ws.ReceiveAsync([ArraySegment[byte]]::new($Rx.Buf), [Threading.CancellationToken]::None)
    }
    $left = [Math]::Max(0, $WaitMs - [int]$sw.ElapsedMilliseconds)
    try { if (-not $Rx.Pending.Wait($left)) { break } } catch { $Rx.Err = "receive failed: $($_.Exception.InnerException.Message)"; $Rx.Pending = $null; break }
    $res = $Rx.Pending.Result; $Rx.Pending = $null
    if ($res.MessageType -eq [Net.WebSockets.WebSocketMessageType]::Close) { $Rx.Err = 'closed by the browser'; break }
    $Rx.Ms.Write($Rx.Buf, 0, $res.Count)
    if ($res.EndOfMessage) { $Rx.Lines.Add(($Utf8.GetString($Rx.Ms.ToArray()) -replace "`r?`n", ' ')); $Rx.Ms.SetLength(0) }
  }
}

# 在浏览器目标上调一次 SystemInfo.getInfo，最多等 10 秒应答（id 为 1 的消息）。返回应答原文，取不到时为空串并写原因。
function Get-CdpSystemInfo([string]$BrowserWs) {
  $rx = $null
  try {
    $rx = Open-CdpSocket $BrowserWs
    Send-CdpCommand $rx 1 'SystemInfo.getInfo'
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt 10 -and -not $rx.Err) {
      Receive-CdpMessages $rx 1000
      $hit = @($rx.Lines | Where-Object { $_ -match '"id"\s*:\s*1\s*[,}]' -and $_ -notmatch '^\s*\{\s*"method"' })
      if ($hit.Count) { return [pscustomobject]@{ Text = $hit[0]; Err = '' } }
    }
    return [pscustomobject]@{ Text = ''; Err = "no SystemInfo.getInfo reply in 10 s$(if ($rx.Err) { " ($($rx.Err))" })" }
  } catch { return [pscustomobject]@{ Text = ''; Err = "SystemInfo.getInfo: $($_.Exception.Message)" } } finally { if ($rx) { $rx.Ws.Abort(); $rx.Ws.Dispose() } }
}

# 页面等按键时经页面目标的连接发一次空格键（Get-CdpSpaceKeyCommands，id 3～5；1、2 是 Media.enable 与 Runtime.enable），
# 收 1.5 秒应答。返回要打印的一行：KEY-SENT 带三条命令的应答，发不出时 KEY-NOT-SENT 带原因。
function Send-CdpSpaceKey([string]$Case, $Rx) {
  try {
    $cmds = @(Get-CdpSpaceKeyCommands 3)
    foreach ($c in $cmds) { Send-CdpCommand $Rx $c.Id $c.Method $c.Params }
    Receive-CdpMessages $Rx 1500
    $st = Get-CdpReplyStatus ([string[]]$Rx.Lines.ToArray()) ([int[]]@($cmds | ForEach-Object { $_.Id }))
    return "KEY-SENT $Case $(Get-Date -Format 'HH:mm:ss') Space via CDP (Emulation.setFocusEmulationEnabled, Input.dispatchKeyEvent keyDown and keyUp): $st"
  } catch { return "KEY-NOT-SENT $Case $(Get-Date -Format 'HH:mm:ss') CDP send failed: $($_.Exception.Message)" }
}

function Invoke-VidAppRun($App) {
  $outRoot = if ($OutDir) { $OutDir } else { Join-Path $AppsDir 'out' }
  Say "=== $($App.Name): $($App.Program) $($App.Page) secs=$($App.RunSec) expect=$($App.Expect)"
  # 程序不在开发板上：不读前提、不开盖板、不起计划任务，直接记 skip（屏上没有任何变化）。
  $skip = Get-VidAppProgramSkip $App (Test-Path -LiteralPath $App.Exe -PathType Leaf)
  if ($skip) { Say "PROGRAM-MISSING $($App.Name) $($App.Program) $($App.Exe)"; return $skip }
  Say "picture: $($App.Picture)"
  # 上一次运行被中断（例如电脑侧的 ssh 超时结束了本脚本，finally 没有运行）时留下的计划任务先注销。
  foreach ($t in @(Get-ScheduledTask -TaskName "$TaskPrefix*" -ErrorAction SilentlyContinue)) {
    try {
      Stop-ScheduledTask -TaskName $t.TaskName -ErrorAction SilentlyContinue
      Unregister-ScheduledTask -TaskName $t.TaskName -Confirm:$false -ErrorAction Stop
      Say "stale task $($t.TaskName) unregistered"
    } catch { Say "stale task $($t.TaskName) not unregistered: $($_.Exception.Message)" }
  }
  $user = try { (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { '' }
  if (-not $user) { return [pscustomobject]@{ Result = 'info'; Reason = 'no console user (Win32_ComputerSystem.UserName empty): session 1 needs a user logged on at the board console' } }
  $gd = $Gpudiag; $pkg = ''
  if (-not $gd) {
    $cimErr = ''; $ctrls = @()
    try { $ctrls = @(Get-CimInstance Win32_VideoController -OperationTimeoutSec 10 -ErrorAction Stop) } catch { $cimErr = $_.Exception.Message }
    $ad = Get-VidGpuAdapter $ctrls $InstanceId
    $pkg = Get-PackageDir $ad.Version
    $gd = if ($pkg) { Join-Path $pkg 'gpudiag.ps1' } else { '' }
    if (-not $gd) {
      $why = if ($cimErr) { "Win32_VideoController not readable: $cimErr" } elseif ($ad.Note) { $ad.Note } else { "no driver version on the GPU device $InstanceId" }
      return [pscustomobject]@{ Result = 'info'; Reason = "gpudiag.ps1 not located: $why (give -Gpudiag)" }
    }
  } else { $pkg = Split-Path -Parent $gd }
  if (-not (Test-Path -LiteralPath $gd)) { return [pscustomobject]@{ Result = 'info'; Reason = "gpudiag.ps1 not found at $gd (give -Gpudiag)" } }

  $stamp = Get-Date -Format 'HHmmss'
  $runDir = Join-Path $outRoot "$($App.Name)-$stamp"
  New-Item -ItemType Directory -Force $runDir | Out-Null
  Say "out dir: $runDir; console user: $user; gpudiag: $gd"

  # 前提。
  Stop-AppProcesses
  $s0 = Invoke-GpudiagState $gd (Join-Path $runDir 'state-0.txt')
  $st = Get-VidRunState $s0
  $sw = Read-PatentSwitches
  $files = @{}
  foreach ($n in $App.Needs) { if ($n -match '^file:(.+)$') { $files[$Matches[1]] = Test-Path -LiteralPath (Join-Path $AppsDir $Matches[1]) } }
  $mftListed = $false; $mftNote = ''
  if ($App.Needs -contains 'mft-h264') {
    $hp = Join-Path $pkg 'hmftprobe.exe'
    if (Test-Path -LiteralPath $hp) {
      $hr = Invoke-Captured $hp @('list') 60
      [IO.File]::WriteAllLines((Join-Path $runDir 'hmftprobe-list.txt'), $hr.Lines, $Utf8)
      $mftListed = Get-MftListed $hr.Lines $MftH264Name
      $mftNote = "hmftprobe list: '$MftH264Name' $(if ($mftListed) { 'listed' } else { 'not listed' })$(if ($hr.TimedOut) { ', timed out after 60 s' })"
    } else { $mftNote = "$hp not found" }
  }
  # 片源项：帧数取自与片源一起放在 AppsDir 的清单。盖板项：paint-screen.ps1 先找 AppsDir（与运行器一起放上来的
  # 副本），再找驱动包目录。
  $clipReason = ''
  if ($App.Clip) {
    $mf = Join-Path $AppsDir $ClipManifest
    $cf = Get-VidAppClipFacts $(if (Test-Path -LiteralPath $mf) { [IO.File]::ReadAllLines($mf) } else { [string[]]@() }) $App.Clip
    $clipReason = $cf.Reason
    if (-not $cf.Reason) { $App.FramesWant = $cf.Shown; $App.JobsWant = $cf.Coded; Say "clip: $($cf.Line)" }
  }
  $coverScript = ''
  if ($App.Cover) {
    foreach ($c in @((Join-Path $AppsDir 'paint-screen.ps1'), $(if ($pkg) { Join-Path $pkg 'paint-screen.ps1' } else { '' }))) {
      if ($c -and (Test-Path -LiteralPath $c)) { $coverScript = $c; break }
    }
  }
  $facts = [pscustomobject]@{
    VideoOk = $st.Ok; VideoReason = $st.Reason; H264 = $sw.H264; Hevc = $sw.Hevc; Av1Node = $st.av1; EncNode = $st.enc
    MftListed = $mftListed; MftNote = $mftNote; Files = $files
    ClipReason = $clipReason; CoverScript = $coverScript
  }
  Say "state: nodes $($st.Nodes), av1 node $($st.av1), enc node $($st.enc); H.264 $($sw.H264), HEVC $($sw.Hevc) ($($sw.Note))$(if ($mftNote) { "; $mftNote" })"
  # D3D12 的两处关闭文件（只读）：浏览器的进程看不到运行器的环境变量，这两处任一存在时本驱动的 D3D12 对它关闭
  # （docs/d3d12/loading/policy/README.md 的"D3D12 关闭开关"；DLL 同目录即驱动库目录 %13%）。
  $offFixed = 'C:\rock5t\rk_d3d12_off.txt'
  $storeDirs = @(Get-ChildItem -LiteralPath (Join-Path $env:SystemRoot 'System32\DriverStore\FileRepository') -Filter 'rk3588gpu.inf_*' -Directory -ErrorAction SilentlyContinue)
  $storeOff = @($storeDirs | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'rk_d3d12_off.txt') -PathType Leaf })
  Say "d3d12 off: $offFixed $(if (Test-Path -LiteralPath $offFixed -PathType Leaf) { 'present' } else { 'absent' }); rk_d3d12_off.txt next to the driver in $($storeOff.Count) of $($storeDirs.Count) rk3588gpu.inf_* driver store dir(s)$(if ($storeOff.Count) { ': ' + (@($storeOff.Name) -join ', ') })"
  $missing = @(Get-VidAppPrereq $App $facts)
  if ($missing.Count) {
    $v = Get-VidAppVerdict $App $null ([ordered]@{}) @() $missing
    [IO.File]::WriteAllText((Join-Path $runDir 'verdict.txt'), "APP $($App.Name) RESULT $($v.Result) $($v.Reason)`n", $Utf8)
    return $v
  }

  # 详细开关（清单里写了 UmdVerbose 的项才开，见 Get-VidAppCatalog）：D3D12 用户态驱动第一次写日志时读它、之后每 5 秒
  # 复核一次（d3d12_log.c），浏览器的进程看不到运行器的环境变量，所以按文件开关打开——写 <UmdLogDir>\rk_d3d12_verbose.txt，
  # 本项的程序都结束之后删掉。每帧的 h264 refmark 行只在这时写出；没有这一行时分不清 nonref=1 与 0。
  $umdVerboseFile = Join-Path $UmdLogDir 'rk_d3d12_verbose.txt'
  $umdVerboseOn = $false
  if ($App.UmdVerbose) {
    try {
      [IO.File]::WriteAllText($umdVerboseFile, "verbose logging for the vid-apps case $($App.Name) ($stamp)`n", $Utf8)
      $umdVerboseOn = $true
      Say "umd12 verbose: switch file $umdVerboseFile written (removed when this case ends; the detailed lines are only written while it exists)"
    } catch { Say "umd12 verbose: switch file $umdVerboseFile not written: $($_.Exception.Message); the detailed lines will be missing from this case" }
  }

  $profileDir = Join-Path $AppsDir "prof-$($App.Name)-$stamp"
  $logFile = Join-Path $profileDir 'chrome_debug.log'
  $useCdp = ($App.Program -ne 'wmp' -and -not $NoCdp)
  $exeArgs = Get-VidAppArgs $App $AppsDir $profileDir $logFile $(if ($useCdp) { $CdpPort } else { 0 })
  Say "exe: `"$($App.Exe)`" $exeArgs"
  # 浏览器等结果行，最多运行秒数 + 40；wmp 没有结果行，到运行秒数结束。
  $wait = if ($TimeoutSec -gt 0) { $TimeoutSec } elseif ($App.Program -eq 'wmp') { $App.RunSec } else { $App.RunSec + 40 }
  $jobs0 = Get-VideoJobs $s0
  $startTick = [Environment]::TickCount64
  $t0 = Get-Date
  $task = "$TaskPrefix$stamp"
  $registered = $false; $taskErr = ''; $result = $null; $gpuPids = @{}
  # CDP：页面目标的接收状态、连不上的最后原因、/json/version 的浏览器目标、SystemInfo.getInfo 的应答。
  $rx = $null; $cdpNote = if ($NoCdp) { '-NoCdp is given' } else { 'no CDP connection attempt yet' }; $cdpT = $null; $sysInfo = $null
  $pageFile = ($App.Page -split '\?')[0]
  $waitKeySeen = $false; $keySent = $false
  # 盖板显示出来之前不启动程序。盖板的时限比程序计划任务的时限（RunSec + 120 秒）长，运行器被中断、没能撤盖板时，
  # 程序先于盖板结束。
  $coverTask = ''; $coverReady = ''
  if ($App.Cover) {
    $coverTask = "$TaskPrefix$stamp-cover"
    $coverReady = Join-Path $AppsDir "cover-ready-$($App.Name)-$stamp.txt"
    $why = Start-VidAppCover $App.Name $coverTask $coverScript ($App.RunSec + 180) $coverReady $user
    if ($why) {
      Stop-VidAppTask $coverTask
      $v = [pscustomobject]@{ Result = 'fail'; Reason = "cover not shown: $why; the program was not started (a window whose picture is not verified is never shown uncovered)" }
      [IO.File]::WriteAllText((Join-Path $runDir 'verdict.txt'), "APP $($App.Name) RESULT $($v.Result) $($v.Reason)`n", $Utf8)
      return $v
    }
  }
  # wmp：写跳过第一次启动向导的值（finally 里恢复），开会话 1 的窗口清单（等程序结束再停），界面是否就绪由它判。
  $wmpSaved = $null; $winTask = ''; $winFile = ''
  try {
    if ($App.Program -eq 'wmp') {
      if ($WmpFirstRun) { $wmpSaved = Set-WmpFirstRun $App.Name $user }
      else { Say "WMP-FIRSTRUN $($App.Name) skipped: registry not written (needs -WmpFirstRun, approved by the maintainer)" }
      $winTask = "$TaskPrefix$stamp-win"
      $winFile = Join-Path $AppsDir "wmp-windows-$($App.Name)-$stamp.txt"
      $why = Start-VidAppWinlist $winTask 'wmplayer,setup_wm' ($App.RunSec + 30) $winFile $user
      if ($why) { Say "winlist: $why" }
    }
    # 动作直接是程序：不经 cmd.exe，会话 1 的桌面上不多出控制台窗口；结果取自 --log-file 与 CDP，不需要重定向与退出码。
    $action = New-ScheduledTaskAction -Execute $App.Exe -Argument $exeArgs -WorkingDirectory $AppsDir
    $principal = New-Session1Principal -UserId $user -Limited -Reason 'browsers and Windows Media Player run unelevated the way the console user starts them; results come from --log-file and CDP under the apps dir, gpudiag runs in the session 0 parent'
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($App.RunSec + 120))
    Register-ScheduledTask -TaskName $task -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    $registered = $true
    # 程序就要启动：要拍第一帧的主机侧从这一行起拍，不等 CASE-STARTED。CASE-STARTED 要等计划任务进入 Running
    # （下面那个循环），开发板实测晚到约 6 秒，那时第一张截图已经是短片的第 178 帧。
    Say "PROGRAM-LAUNCH $($App.Name) $(Get-Date -Format 'HH:mm:ss.fff')"
    Start-ScheduledTask -TaskName $task
    $sw0 = [Diagnostics.Stopwatch]::StartNew()
    $state = (Get-ScheduledTask -TaskName $task).State
    while ($state -ne 'Running' -and $sw0.Elapsed.TotalSeconds -lt 10) { Start-Sleep -Milliseconds 200; $state = (Get-ScheduledTask -TaskName $task).State }
    Say "CASE-STARTED $($App.Name) $(Get-Date -Format 'HH:mm:ss')"
    $sw1 = [Diagnostics.Stopwatch]::StartNew()
    while ($sw1.Elapsed.TotalSeconds -lt $wait) {
      if ($rx -and -not $rx.Err) { Receive-CdpMessages $rx 1000 } else { Start-Sleep -Seconds 1 }
      if ($useCdp -and -not $rx) {
        # 页面目标出现之前每秒试一次；连上后只发 Media.enable 与 Runtime.enable 两条只读命令。
        $hv = Get-CdpHttp '/json/version'
        $hl = if ($hv.Ok) { Get-CdpHttp '/json/list' } else { $hv }
        if (-not $hl.Ok) { $cdpNote = $hl.Err }
        else {
          $cdpT = Get-CdpTargets $hv.Text $hl.Text $pageFile
          if (-not $cdpT.PageWs) { $cdpNote = $cdpT.Reason }
          else {
            try {
              $rx = Open-CdpSocket $cdpT.PageWs
              Send-CdpCommand $rx 1 'Media.enable'
              Send-CdpCommand $rx 2 'Runtime.enable'
              $cdpNote = ''
              Say "cdp: $($cdpT.Browser) page target $($cdpT.PageUrl) after $([int]$sw1.Elapsed.TotalSeconds) s"
            } catch { $cdpNote = $_.Exception.Message; if ($rx) { $rx.Ws.Abort() }; $rx = $null }
          }
        }
      }
      if ($App.Program -ne 'wmp') {
        # GPU 进程只为记录 pid；用户态驱动日志按段头的进程路径取，不依赖它。
        try {
          Get-CimInstance Win32_Process -Filter "Name='$([IO.Path]::GetFileName($App.Exe))'" -OperationTimeoutSec 5 -ErrorAction Stop |
            Where-Object { $_.CommandLine -match '--type=gpu-process' } | ForEach-Object { $gpuPids[[int]$_.ProcessId] = $true }
        } catch { }
        $logLines = Read-SharedLines $logFile
        if (-not $waitKeySeen -and ((Test-PageWaitingKey $logLines) -or ($rx -and (Test-PageWaitingKey ([string[]]$rx.Lines.ToArray()))))) {
          $waitKeySeen = $true
          Say "PAGE-WAITING-KEY $($App.Name) $(Get-Date -Format 'HH:mm:ss')"
        }
        # 页面在等按键：经 CDP 发一次空格键，代替在场的人按。页面目标还没连上时下一轮再试。
        if ($waitKeySeen -and -not $keySent -and $rx -and -not $rx.Err) { $keySent = $true; Say (Send-CdpSpaceKey $App.Name $rx) }
        $result = Get-VidAppResultLine $logLines
        # 第二来源：CDP 收到的控制台消息（chrome_debug.log 没写出或写得晚时）。
        if (-not $result -and $rx) {
          $cr = (Get-CdpMediaFacts @($rx.Lines | Where-Object { $_.Contains('VIDAPP RESULT ') })).ResultLine
          if ($cr) { $result = Get-VidAppResultLine @($cr); Say 'result line taken from the CDP console messages' }
        }
        if ($result) { if ($rx) { Receive-CdpMessages $rx 2000 } else { Start-Sleep -Seconds 2 }; break }
      }
      if ((Get-ScheduledTask -TaskName $task).State -ne 'Running' -and $App.Program -ne 'wmp') { Say "the program exited before the result line ($([int]$sw1.Elapsed.TotalSeconds) s)"; break }
    }
    if (-not $result -and $App.Program -ne 'wmp') { Say "no VIDAPP RESULT line after $([int]$sw1.Elapsed.TotalSeconds) s" }
    if ($waitKeySeen -and -not $keySent) { Say "KEY-NOT-SENT $($App.Name) $(Get-Date -Format 'HH:mm:ss') no CDP page connection ($cdpNote)" }
    # 浏览器还在时取一次浏览器报的视频能力表。
    if ($cdpT -and $cdpT.BrowserWs) { $sysInfo = Get-CdpSystemInfo $cdpT.BrowserWs }
  } catch { $taskErr = $_.Exception.Message } finally {
    if ($registered) {
      try { Stop-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue } catch { }
      try { Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction Stop } catch { $taskErr += " unregister failed: $($_.Exception.Message)" }
    }
    if ($rx) { try { $rx.Ws.Abort(); $rx.Ws.Dispose() } catch { } }
    Stop-AppProcesses
    # 详细开关只在本项运行期间打开：程序都结束之后删掉，别让后面的项与别的程序也写详细行。
    if ($umdVerboseOn) {
      try { Remove-Item -LiteralPath $umdVerboseFile -Force -ErrorAction Stop; Say "umd12 verbose: switch file removed" }
      catch { Say "umd12 verbose: switch file $umdVerboseFile not removed: $($_.Exception.Message)" }
    }
    # 窗口清单见到播放器结束后自己写 WINLIST DONE 退出；最多等 5 秒再结束它的任务（它的控制台窗口先于盖板消失）。
    if ($winTask) {
      $swd = [Diagnostics.Stopwatch]::StartNew()
      while ($swd.Elapsed.TotalSeconds -lt 5 -and -not @(Read-SharedLines $winFile | Where-Object { $_ -match '^WINLIST DONE ' }).Count) { Start-Sleep -Milliseconds 250 }
      Stop-VidAppTask $winTask
      if (Test-Path -LiteralPath $winFile) {
        Copy-Item -LiteralPath $winFile (Join-Path $runDir 'wmp-windows.txt') -Force -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $winFile -Force -ErrorAction SilentlyContinue
      }
    }
    # 程序的进程都结束之后才撤盖板：撤去时屏上只剩桌面。
    if ($coverTask) {
      Start-Sleep -Seconds 1
      Stop-VidAppTask $coverTask
      Say "COVER-REMOVED $($App.Name) $(Get-Date -Format 'HH:mm:ss')"
      if (Test-Path -LiteralPath $coverReady) {
        Copy-Item -LiteralPath $coverReady (Join-Path $runDir 'cover-ready.txt') -Force -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $coverReady -Force -ErrorAction SilentlyContinue
      }
    }
    if ($null -ne $wmpSaved) { Restore-WmpFirstRun $App.Name $wmpSaved }
  }
  if ($taskErr) { Say "scheduled task for ${user}: $taskErr" }
  # wmp：播放器的界面是否就绪（窗口清单）。
  $ui = $null
  if ($App.Program -eq 'wmp') {
    $wl = Read-SharedLines (Join-Path $runDir 'wmp-windows.txt')
    $ui = Get-WmpUiFacts $wl
    Say "WMP-UI $($App.Name) $(if ($ui.Ready) { 'ready' } else { 'not-ready' }): $($ui.Text)"
  }
  if ($App.Program -ne 'wmp' -and -not $result) { $result = Get-VidAppResultLine (Read-SharedLines $logFile) }
  Start-Sleep -Seconds 2
  $s1 = Invoke-GpudiagState $gd (Join-Path $runDir 'state-1.txt')
  $delta = Get-VideoJobsDelta $jobs0 (Get-VideoJobs $s1)

  if (Test-Path -LiteralPath $logFile) { Copy-Item -LiteralPath $logFile (Join-Path $runDir 'chrome_debug.log') -Force }
  [IO.File]::WriteAllText((Join-Path $runDir 'result.txt'), $(if ($result) { $result.Line } else { '' }) + "`n", $Utf8)
  $umd = [Collections.Generic.List[string]]::new()
  $umdFiles = 0
  foreach ($c in @(Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d10umd-*.log' -File -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-5) })) {
    $sec = Get-UmdSectionLines (Read-SharedLines $c.FullName) $startTick $App.Exe
    if (-not $sec.Count) { continue }
    $umdFiles++
    foreach ($l in $sec.Lines) { $umd.Add($l) }
    Copy-Item -LiteralPath $c.FullName (Join-Path $runDir $c.Name) -Force
  }
  [IO.File]::WriteAllLines((Join-Path $runDir 'umd-browser.txt'), [string[]]$umd.ToArray(), $Utf8)
  # D3D12 用户态驱动日志（d3d12umd-<pid>.log）：按末改时间与首行 exe=<进程名> 归并，供 D3d12Enc 项判据与取证。
  $umd12 = [Collections.Generic.List[string]]::new()
  $umd12Files = 0
  $exeLeaf = [IO.Path]::GetFileName($App.Exe)
  foreach ($c in @(Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d12umd-*.log' -File -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-5) })) {
    $ls = Read-SharedLines $c.FullName
    if (-not $ls.Count -or $ls[0] -notmatch ("exe=" + [regex]::Escape($exeLeaf) + "(\s|$)")) { continue }
    $umd12Files++
    foreach ($l in $ls) { $umd12.Add($l); $umd.Add($l) }
    Copy-Item -LiteralPath $c.FullName (Join-Path $runDir $c.Name) -Force
  }
  if ($umd12.Count) {
    [IO.File]::WriteAllLines((Join-Path $runDir 'umd12-browser.txt'), [string[]]$umd12.ToArray(), $Utf8)
  }
  Say "gpu process pid(s): $(if ($gpuPids.Count) { $gpuPids.Keys -join ',' } else { 'not seen' }); umd: $umdFiles file(s) of this program, $($umd.Count) line(s), caps summary $(if (@($umd | Where-Object { $_ -match 'video: caps summary ' }).Count) { 'seen' } else { 'not seen' }); umd12: $umd12Files file(s), $($umd12.Count) line(s)"
  foreach ($l in @($umd12 | Where-Object { $_ -match 'enc-h264-ltr-switch=|pfnEncodeFrame: invalid argument|venc_h264_slice_poc2 failed|PICTURE_CONTROL_SUPPORT' } | Select-Object -First 10)) {
    Say "umd12: $l"
  }
  # 每帧的参考标记：按 nonref 计数（L1T2 的 T1 帧 nonref=1、T0 帧 nonref=0），再回显前 40 行原文；SESSION 拒绝行原样回显。
  # 两段都先出一行计数，没有行时那一行就说明了是没打开详细开关、还是确实没有拒绝。
  $rm = Get-RefmarkLines ([string[]]$umd12.ToArray()) 40
  $rmWhy = if ($App.UmdVerbose) { '' } else { ' (this case does not open the detailed switch: it has no UmdVerbose)' }
  Say "umd12-refmark: $($rm.Total) line(s), nonref=1 $($rm.NonRef1), nonref=0 $($rm.NonRef0), other $($rm.Other); first $($rm.Lines.Count) shown$rmWhy"
  foreach ($l in $rm.Lines) { Say "umd12-refmark: $l" }
  $sej = Get-SessionRejectLines ([string[]]$umd12.ToArray()) 40
  Say "umd12-session: $($sej.Total) rejection line(s) by the reason SESSION (the frame asks for a long term reference this encoder session never set up); first $($sej.Lines.Count) shown"
  foreach ($l in $sej.Lines) { Say "umd12-session: $l" }
  foreach ($s in $delta.Keys) { Say "jobs: $s $(@($delta[$s].Keys | Where-Object { $_ -ne 'nodes' } | ForEach-Object { "$_ +$($delta[$s][$_])" }) -join ', ')" }
  Say "page: $(if ($result) { $result.Line } else { 'no VIDAPP RESULT line' })"
  $cdp = $null
  $dl = $null
  if ($App.Program -ne 'wmp') {
    # 赋值写成 [string[]]@(…)：if 语句输出一个空数组时会被展开成 $null，WriteAllLines 拿到 $null 就抛异常。
    $lines = [string[]]@(if ($rx) { $rx.Lines.ToArray() })
    [IO.File]::WriteAllLines((Join-Path $runDir 'cdp-media.jsonl'), $lines, $Utf8)
    $cdp = Get-CdpMediaFacts $lines
    if (-not $rx) { $cdp.Reason = "no CDP connection: $cdpNote" }
    elseif ($rx.Err -and -not $cdp.DecoderNames.Count) { $cdp.Reason += "; socket: $($rx.Err)" }
    Say "cdp: $($cdp.Messages) message(s), $($cdp.Players) player(s), $($cdp.Errors) player error(s), decoder name(s) $(if ($cdp.DecoderNames.Count) { $cdp.DecoderNames -join ',' } else { "not available ($($cdp.Reason))" }), platform decoder $(if ($cdp.Platform) { $cdp.Platform } else { 'na' })"
    if ($sysInfo -and $sysInfo.Text) {
      [IO.File]::WriteAllText((Join-Path $runDir 'cdp-sysinfo.json'), $sysInfo.Text + "`n", $Utf8)
      $caps = Get-CdpVideoCaps $sysInfo.Text
      if ($caps.Reason) { Say "cdp sysinfo: $($caps.Reason)" }
      else { Say "cdp sysinfo: decode [$($caps.Decode -join '; ')]; encode [$($caps.Encode -join '; ')]" }
    } elseif ($sysInfo) { Say "cdp sysinfo: $($sysInfo.Err)" }
    # 解码相关源文件写进 chrome_debug.log 的行：WebRTC 换成软件解码的原因只在这里（Get-DecoderLogLines 的注释）。
    $dl = Get-DecoderLogLines (Read-SharedLines $logFile) 20
    Say "declog: $($dl.Total) line(s), $($dl.Distinct) distinct, from decoder and encoder sources in chrome_debug.log$(if ($dl.Distinct -gt $dl.Lines.Count) { "; first $($dl.Lines.Count) shown" })"
    foreach ($l in $dl.Lines) { Say "declog: $l" }
    # 接收端为什么丢帧：组帧（packet_buffer）、找参考（rtp_frame_reference_finder*）、参数集（h264_sps_pps_tracker）与
    # rtp_video_stream_receiver2 四类源的原因直方图（Get-DropReasonLines 的注释）；这几类要 --vmodule 才有行。
    $dr = Get-DropReasonLines (Read-SharedLines $logFile) 20
    Say "declog-reasons: $($dr.Total) line(s), $($dr.Distinct) distinct, from the receiver's frame buffer, reference finder, SPS/PPS tracker and RTP receiver; by source $(if ($dr.Sources) { $dr.Sources } else { 'none' })$(if ($dr.Distinct -gt $dr.Lines.Count) { "; first $($dr.Lines.Count) shown" })"
    foreach ($l in $dr.Lines) { Say "declog-reasons: $l" }
    # 媒体日志文字：平台解码器没被选中的原因（Get-CdpPlayerMessages 的注释）。
    $pm = Get-CdpPlayerMessages $lines 12 600
    Say "cdpmsg: $($pm.Total) media log message(s), $($pm.Distinct) distinct, from Media.playerMessagesLogged$(if ($pm.Distinct -gt $pm.Lines.Count) { "; first $($pm.Lines.Count) shown" })"
    foreach ($l in $pm.Lines) { Say "cdpmsg: $l" }
  }
  # 代码完整性日志：本项开始以来本程序被拒绝装载的映像（Get-CiRefusalLines 的注释）。
  $ciEv = @(); $ciErr = ''
  try {
    $ciEv = @(Get-WinEvent -FilterHashtable @{ LogName = 'Microsoft-Windows-CodeIntegrity/Operational'; Id = 3033; StartTime = $t0.AddSeconds(-5) } -MaxEvents 200 -ErrorAction Stop | ForEach-Object {
        $o = [ordered]@{}
        foreach ($d in @(([xml]$_.ToXml()).Event.EventData.Data)) { if ($d) { $o[[string]$d.Name] = [string]$d.InnerText } }
        [pscustomobject]$o
      })
  } catch { if ($_.FullyQualifiedErrorId -notlike 'NoMatchingEventsFound*') { $ciErr = $_.Exception.Message } }
  $ci = Get-CiRefusalLines $ciEv $App.Exe 10
  if ($ciErr) { Say "cievent: CodeIntegrity/Operational not read: $ciErr" }
  else { Say "cievent: $($ci.Total) image load refusal(s) (CodeIntegrity 3033) of $($ci.Files) file(s) by $([IO.Path]::GetFileName($App.Exe)) since the case started; $($ci.Other) by other programs" }
  foreach ($l in $ci.Lines) { Say "cievent: $l" }
  $dlLines = if ($null -ne $dl) { [string[]]$dl.Lines } else { [string[]]@() }
  $v = Get-VidAppVerdict $App $result $delta ([string[]]$umd.ToArray()) @() $cdp $ui $dlLines
  [IO.File]::WriteAllText((Join-Path $runDir 'verdict.txt'), "APP $($App.Name) RESULT $($v.Result) $($v.Reason)`n", $Utf8)
  # 桌面停留 3 秒：本项的窗口关闭与下一项的窗口出现相隔不少于 3 秒（docs/testing/display-safety.md）。
  Start-Sleep -Seconds 3
  return $v
}

switch ($Command) {
  'list' {
    $cat = @(Get-VidAppCatalog)
    foreach ($a in $cat) { Format-VidAppCase $a }
    "VIDAPPS LIST $($cat.Count) case(s)"
  }
  'run' {
    $cat = @(Get-VidAppCatalog)
    $app = $cat | Where-Object { $_.Name -ieq $Name } | Select-Object -First 1
    if (-not $app) { throw "unknown case '$Name'; valid names: $($cat.Name -join ', ')" }
    $v = Invoke-VidAppRun $app
    "APP $($app.Name) RESULT $($v.Result) $($v.Reason)"
  }
  'winlist' {
    if (-not $OutFile) { throw 'winlist needs -OutFile' }
    Invoke-VidAppWinlist @($Name -split ',' | Where-Object { $_ }) $Seconds $OutFile
  }
  default { throw "unknown command '$Command'; use list, run or winlist" }
}
