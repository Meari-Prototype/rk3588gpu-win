# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# hrx-check.ps1：HDMI 输入（采集驱动 rk3588hdmirx 与输入音频驱动 rk3588hdmirxaud）的开发板判据脚本。
# 用途：开发板判据只读驱动自己给出的结论与计数（hrxdiag ready 的三行、hrxdiag signal 的锁定时序、两个驱动的日志），
#   单项一两秒内判完；先核对前提、不满足即停（快速失败），再跑耗时的项。不写注册表、不重启整板。
# 用法（板上，PowerShell 7，管理员会话；切片经 ssh 在会话 0 运行，edge 一项在控制台会话运行）：
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode bringup|lock|smoke
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode plug [-WindowSec 180] [-StopFile <路径>]
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode perf [-Fmt nv12,yuyv422,bgr0] [-Sec 2]
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode edge [-Sec 8]
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode frame
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode audio|audio-disable|audio-edid|idle [-Sec 1]
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode restart|disable [-TimeoutMs 5000]
#   pwsh -NoProfile -File <包根>\hrx-check.ps1 -Mode debug
#   工具目录 -ToolDir 缺省为脚本所在目录（驱动包根），其中要有 hrxdiag.ps1；edge 另要 hrx-capture.html，audio 与 idle
#   另要 wasrec-arm64.exe。perf 用 -Ffmpeg（缺省 C:\rock5t\tools\ffmpeg.exe）。
# 四种结论（docs\hdmi-rx\capture\controller\testing.md 的"末行与错误行"）：
#   PASS     每一项都通过。
#   INVALID  前提不满足，判不了：没有信号源（readycode 5，没有 5V）；有 5V 而 TMDS 时钟为 0（信号源有电没发信号，
#            readycode 6、7；ctx 的 tmds_zero_ms 是驱动记下的 TMDS 时钟为 0 持续的毫秒数）；信号源送的是数字静音或
#            平样本（audio）；另有应用在采集（perf、edge）；开发板上不随驱动包安装的程序缺失（ffmpeg、Edge）。写 ENV 行。
#   SKIP     设备在，但信号源送的东西这一项测不了：信号超出能力（readycode 8：时序、位深、色彩格式、HDR 的 EOTF、
#            YCbCr 的 BT.2020）；DVI、没有标准采样率、Audio 信息帧写的不是 PCM（audio）；浏览器协商出的时序与锁定的
#            宽高、扫描方式或交帧率不同、或浏览器没有 track.stats（edge）；驱动没报的像素格式（perf）。写 SKIP 行。
#   STOP     不通过（判据判 FAIL）：readycode 1～4；readycode 6、7 而 TMDS 时钟不为 0 却锁不上；日志有 E 行；读数超出
#            门槛；设备或驱动包里的工具（hrxdiag.ps1、hrx-capture.html、wasrec）缺失。写 ERR 行。
#   分类只看 hrxdiag ready 第三行 readycode 的数值与 hrxdiag signal 的原始读数（TMDS 时钟 = CMU_TMDSQPCLK_FREQ × 4 kHz），
#   不解析结论的英文。旧版 hrxdiag 没有 readycode 一行时，按结论行的开头逐字反查 HrxReadyCodeText 的原文得出代码
#   （$HrxReadyCodeText，单测逐项与 hdmirx\hrx_calc.h 对照），并写一行 READY 说明。
# 输出（英文）：中间行是读数；每个不通过的项立即写一行（同一 case、obj、field 只写第一次，其后只计数）：
#   ERR|ENV|SKIP hrx-check case=<mode> obj=<对象> field=<字段> want=<期望> got=<实际> [basis=<门槛出处>] [ctx="k=v,…"]
#   INVALID 的 ENV 行（以及结论代码引起的 ERR、SKIP 行）的 ctx 带 readycode、video、audio、状态机状态、TMDS 时钟（kHz）、
#   三个锁定条件、5V 去抖结论与十个采样、GPIO 中断计数、是否轮询与 HPD 电平。结论不是 PASS 时随后自动做一次只读转储：
#   hrxdiag dump 一次取齐 state、signal、ready（含驱动计数一行）、5v、ddc、frame stats、audio、events 与采集驱动日志环的
#   末 200 行，每段一块（part 为段名，log-tail 是日志环）；另附输入音频驱动本次加载以来日志的末 200 行（part=hdmirxaud-log）；
#   hrxdiag dump 的退出码不为 0（日志环读不出）时另附采集驱动日志文件的末 200 行（part=hdmirx-log）。每块
#   "DUMP hrx-check case=<mode> part=<段> begin" … "DUMP hrx-check case=<mode> part=<段> end lines=<n>"，段内每行加 "DUMP " 前缀。
#   最后三行：ERRSUM hrx-check err=<n> env=<n> skip=<n> repeats=<n>；
#   HRXCHECK <mode> PASS 或 HRXCHECK <mode> STOP|INVALID|SKIP <step>: <原因>; <怎么做>（取该类的第一项）；
#   RESULT pass=<通过项数> fail=<ERR 项数> skip=<ENV 与 SKIP 项数> exit=<退出码>。
#   退出码：0 PASS，1 STOP（含用法错误），2 INVALID，3 SKIP。
# 各模式：
#   bringup  与信号源无关的项，没有信号源也全判：设备 ACPI\RKCP3008\0 与 ACPI\RKCP3009\0 为 OK → 开关 HdmiRxEnable
#            不为 0（只读注册表）→ 驱动已上电并写好 EDID（最多等 3000 ms，readycode 不是 1～4，结论已写）→ 本次加载
#            以来的采集驱动日志有 edid: profile N written, 256 bytes verified 与 signal: bring-up done N ms（N 不超过
#            3000）→ readycode 为 5（没有 5V）时 hrxdiag ddc 的 HPD 为撤销 → hrxdiag 5v 不在轮询（5V 的 GPIO 中断已
#            连接；轮询时 ctx 带日志里写原因的那一行）→ 日志没有 E 行。
#   lock     要信号源：hrxdiag ready 为就绪（不就绪时最多等 3000 ms，仍不就绪按 readycode 分类，没有 5V 判 INVALID
#            并写读数）；就绪时本次加载以来的日志要有 signal: first lock 一行。
#   smoke    bringup 与 lock 的各项（perf、edge、audio 切片的前提步骤用）：没有信号源时 bringup 的各项照判，末行
#            INVALID。
#   plug     每 250 ms 读一次 ready，第一行变化时记一个事件（EVENT 行）；窗口结束时按"变化"统计用时（见
#            Measure-HrxPlug），有超过 3000 ms 的变化即 STOP，最终不就绪按 readycode 分类。要维护者在窗口里插拔线、
#            改分辨率与刷新率。给了 -StopFile 时是分步做法：开始时删掉这个文件，调用方逐步提示维护者拔线、插回、改
#            分辨率与刷新率，每步做完核对读数，最后建这个文件，窗口在下一次读数时结束（-WindowSec 只是上限）；另写一行
#            PLUG actions（拔线次数与时序变化次数，Measure-HrxPlugActions），没有看到拔线判 INVALID（空窗口不算测过）。
#   perf     按锁定的宽高与四舍五入的交帧率（隔行时场率 ÷ 2），用 ffmpeg dshow 逐个格式采集 -Sec 秒并丢弃输出；
#            开始前跑一次 ffmpeg -list_options 读驱动报的像素格式，-Fmt 里没报的写 SKIP（不判 FAIL）。采集中读 ready
#            的 perf 行：帧率在锁定交帧率的 ±2% 之内、丢帧 0、转换最长用时小于一个交帧间隔。没有锁定时按 readycode 分类。
#   edge     在控制台会话里用 Edge 打开包根的 hrx-capture.html，URL 带锁定的宽高、扫描方式与交帧率（getUserMedia
#            的理想约束）；页面每秒把 Settings、Track delivered、Track total 三行写进 document.title，脚本在会话 1
#            按本次 --user-data-dir 找浏览器进程、读以 $HrxEdgeTitlePrefix 开头的窗口标题，取第 4 秒以后的读数。
#            Settings 的宽高与帧率对锁定值（±1%）、两条轨道帧率不低于锁定交帧率的 95% 才通过；浏览器协商出别的
#            时序或没有 track.stats 写 SKIP，帧率不到 95% 写 ERR。随后关掉这次启动的 Edge，等 perf 行变成 none
#            （驱动的采集引脚停止），5 秒内没有释放即 STOP。
#   audio    readycode 的音频一项为 VALID（DVI、没有标准采样率、不是 PCM 判 SKIP）、hrxdiag audio 有效且采样率是 32000、44100、
#            48000 之一；录音前后各读一次 hrxdiag audio 与 ready，取 FIFO 上溢、下溢、重设与音频代号的增量，并读录音期间
#            日志的 stream: mode: 行；wasrec 录 -Sec 秒；判法：驱动这一侧（环与 ACX）都有非零而录音全零 FAIL（问题在包缓冲之后）、
#            环有非零 ACX 为零 FAIL、FIFO 计数增量为 0 不成立或录音帧数与采样率 × 秒数差超过一个 10 ms 包 FAIL、数字静音或
#            平样本 INVALID、DVI 与没有标准采样率 SKIP；最后按驱动电平报告的数值 × 录音峰值判，次序同 hdmirx\hrx_signal.c 的
#            HrxReadyAudioLevel。wasrec 的末行 STAT wasrec 只记录（零段、重复块、裁切、直流与左右相关没有门槛）并写进 STAT。
#   audio-disable 录音中停用再启用采集设备：要求信号源在送音频（音频代号 VALID 0 或 NOT_PCM 4，否则 SKIP）；起 wasrec 录 -Sec 秒
#            （缺省 3），1 秒后读一次代号（应仍原值），pnputil /disable-device ACPI\RKCP3008\0，等 400 ms 读代号（应变成非原值，
#            或 readycode 5/6/7 时不可用）与日志（valid 0、silence clock），再等 600 ms /enable-device，1 秒后代号回到原值、
#            日志有 valid 1 与 dma started；另判录音不中断、帧数、设备恢复与没有 E 行。
#   audio-edid 录音中做 EDID 音频变体 v4（SAD 只 44.1 kHz）与 v5（QS 0）：起 wasrec 录 -Sec 秒（缺省 10），1 秒后
#            replug 200 4，约 3 秒读 ready 的 audio、hrxdiag audio 的采样率、hrxdiag signal 的音频 InfoFrame 与
#            audif: status / endpoint: format change；约 4 秒 replug 200 5（只记录），约 6 秒 replug 200 0 恢复；
#            三次脉冲必须都在录音窗口内（超出记 ERR 与时刻）。驱动或源侧到 44100 判源跟随，源没换 SKIP
#            source ignored sample_rate，源侧 44100 而驱动仍 48000 判 FAIL；结束核对回到原采样率。
#   restart  按重启前后结论的类别判（Get-HrxCodeClass：ready、no-source、unsupported 是确定类别）：先读结论，最多
#            等 3000 ms 等到一个确定类别（等不到时按 readycode 分类：ERR 即停，ENV 时照判重启的各项、不比类别）→
#            记下采集驱动日志的长度 → pnputil /restart-device（用时从这里算）→ 每 100 ms 读 ready，直到回到同一类别
#            （ready 要就绪）或 -TimeoutMs → pnputil 退出码 0；日志从记下的位置起有 remove device 或 driver unload 与
#            随后的 start device；3000 ms 之内回到重启前的类别；重启前就绪的，时序与重启前相同、日志另有 signal: first lock
#            一行（重启后信号代号从 1 重新计，不比代号）；设备为 OK。
#   disable  同 restart，动作换成 pnputil /disable-device 再 /enable-device，用时从启用算。停用失败或出错也启用一次
#            （启用在 finally 里），两个退出码都写进读数行，任一不为 0 即停。
#   debug    lock 判 FAIL 或 INVALID 之后运行（切片键 OnlyIfFail），开运行时调试开关、重跑一次 lock、转储，判调试与转储
#            这条路本身：hrxdiag debug on 10 读回开着 → 重跑一次 lock 的各项，只记录：输出行首加 "DEBUG lock: "，通过与否
#            不计入本模式 → hrxdiag events 退出码 0、项数等于 min(总数, 32)、每项一行 → hrxdiag dump 退出码 0、九段齐全且
#            ready 一段有驱动计数一行（各段写成 DUMP 块）→ 本次加载以来的日志在最后一行 debug: on for 之后有 signal.dump raw
#            与 audio.dump level（上电与写 EDID 之后，readycode 为 0、5～8 时；其余代码没有线程的轮次，判 INVALID）→ 打开后满
#            10 秒读回关着、剩余 0 → 日志在 debug: on 之后有 debug: off (expired after 10 s)。调试开关不写注册表、不重启设备。
#   idle     不要信号源：输入音频设备 ACPI\RKCP3009\0 为 OK → 按设备实例在 MMDevices 里找录音端点（Get-HrxAudioEndpoints；
#            所属设备去掉 "{n}." 前缀后等于 ACPI\RKCP3009\0），DeviceState 0x1、类型描述 HDMI Input、FormFactor 7 →
#            wasrec 按端点 ID（"{0.0.1.00000000}." 加端点的键名）录 -Sec 秒：退出码 0，帧数等于采样率 × 秒数 →
#            结论的音频一项不是 VALID 时录音全零、输入音频驱动日志在录音期间有 stream: mode: silence clock started；
#            是 VALID 时日志有 dma started 或 silence clock started，录音电平只记录 → 输入音频驱动日志没有 E 行。格式表
#            （最后一行 endpoint: circuit … added 或 format list follows the input）只记录：拔线后列表按设计停在上一次
#            输入的采样率。
# 门槛的出处：
#   - 3000 ms：维护者定的就绪预算（信号源接入、设备启动或时序变化后 3 秒内给出结论；
#     docs\hdmi-rx\capture\controller\design.md 的"启动到就绪"）。bringup 的 bring-up done 与 restart、disable 回到
#     动作之前类别的用时用同一预算。
#   - bringup 的 HPD 撤销与 5V 中断已连接：docs\hdmi-rx\capture\controller\design.md 的"HPD"（去抖后有 5V 才置 HPD）
#     与"5V 检测"（变化通知用 GPIO 中断，连接失败时轮询并写一行原因）。
#   - idle 的端点属性与 DeviceState：docs\hdmi-rx\capture\audio\reference.md 的"录音端点的注册表属性与设备接口"；端点 ID
#     的写法 "{0.0.1.00000000}.{端点 GUID}" 取开发板实测的 wasrec 输出；没有有效音频时流由静音时钟输出零样本。
#   - perf 的 ±2%：驱动的"最近一秒"按样本间隔计（窗口内 N 个间隔 ÷ 首末样本的时间差，hrx_calc.h 的
#     HrxPinRateRecord），首末样本的交出时刻各带调度抖动；一个窗口差一个样本相对 60 帧约 1.7%，取 2% [推断]。
#   - perf 的转换最长用时小于一个帧间隔（1e6 × 交帧率分母 ÷ 分子 微秒）：转换一帧超过一个帧间隔时下一帧必然排队或丢。
#   - 交帧率：hrxdiag signal 的 frame rate 是驱动锁到的帧率；隔行时 FrameNum/FrameDen 是场率，一帧含两场，交帧率 =
#     场率 ÷ 2（1080i50 为 25 Hz、交帧间隔 40000 µs）。ffmpeg 的 -framerate、edge 页的参数与两处期望都用这个值；
#     hdmirx\hrx_calc.h 的 HrxModeTableBuild 对隔行给的 AvgTimePerFrame 同样是交帧间隔。
#   - edge 的 Settings 帧率 ±1%：浏览器把实测的 59.94 报成 59.94 或 60 是同一档，差不到 1%。
#   - edge 的 95%：允许浏览器一侧每秒少收约 3 帧（60 帧时），远低于整档掉帧（例如开发板实测的 24.97 帧）[推断]。
#   - edge 的 5000 ms：关窗之后等 3000 ms 再结束进程树，加 2000 ms 给引脚停止 [推断]。
#   - audio 的标准采样率：hrxdiag audio 的 sample rate 一行（"32000, 44100 or 48000; 0 when invalid"）。
#   - debug 的各项：开关与到期按 hdmirx\hrx_calc.h 的 HrxDebugActive（到期时刻之后即关；从本脚本收到打开的回包起计时，
#     满 10 秒时驱动的到期时刻一定已过），事件项数按 HRX_SIG_EVENT_MAX（32），转储的段与计数行按 tools\hrxdiag.ps1 的
#     dump 与 HRX_DIAG_READY 版本 2；原始读数与音频电平的转储按 hdmirx\hrx_signal.c 的 HrxDebugRound（打开后的首轮
#     必写）。没有数值门槛。
# hrxdiag 的调用：在本进程里以 & <包根>\hrxdiag.ps1 ready 运行（与 pwsh -NoProfile -File 同一份脚本、同样的输出与
#   退出码；它的 exit 只结束它自己）。原因：另起 pwsh 每次 0.4～4 秒，plug 每 250 ms 一次、restart 每 100 ms 一次
#   读不过来；同一份 Add-Type 源码第二次不再编译。
# 被 tools\test\test-hrx-check.ps1 点源时只定义函数，不运行主流程。纯解析、分类与阈值都写成函数（ConvertFrom-*、
#   Get-*、Test-*、Measure-*、Format-*、Select-*）；板上的设备、注册表、pnputil 与会话号也各包成一个函数
#   （Get-HrxDevice、Get-HrxSwitchValue、Get-HrxAudioEndpoints、Invoke-HrxPnputil、Get-HrxSessionId），单测换掉它们后
#   按开发板实测的原文整段运行各模式。
# 文档：HRX-CAP-CTRL、HRX-CAP-FDMA、HRX-CAP-AVS、HRX-CAP-AUD 的 board-checks.psd1 按切片调用本脚本。
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Mode = '',
  [int]$WindowSec = 180,
  [string]$StopFile = '',
  [string[]]$Fmt = @('nv12', 'yuyv422', 'bgr0'),
  [int]$Sec = 0,
  [int]$TimeoutMs = 5000,
  [string]$ToolDir = $PSScriptRoot,
  [string]$Ffmpeg = 'C:\rock5t\tools\ffmpeg.exe',
  [string]$Edge = '',
  [string]$LogFile = 'C:\rock5t\hdmirx\logs\hdmirx-kernel.log',
  [string]$AudLogFile = 'C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# ---- 常量 ----------------------------------------------------------------------------------------------------------
$script:HrxCapId = 'ACPI\RKCP3008\0'
$script:HrxAudId = 'ACPI\RKCP3009\0'
$script:HrxParamKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters'
$script:HrxParamKeyText = 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters'
$script:HrxModes = @('smoke', 'bringup', 'lock', 'plug', 'replug', 'edid-matrix', 'perf', 'edge', 'frame', 'audio', 'audio-disable', 'audio-edid', 'idle', 'restart', 'disable', 'debug')
# 就绪预算（毫秒）：见文件头"门槛的出处"。
$script:HrxBudgetMs = 3000
# bring-up done 的上限：同一就绪预算。单列一个名字：单测为了快把等待用的 $HrxBudgetMs 改小时，这个上限不跟着变。
$script:HrxBringUpMaxMs = $script:HrxBudgetMs
$script:HrxVideoDevice = 'ROCK 5T HDMI Input'
$script:HrxAudioEndpoint = 'HDMI Input (ROCK 5T HDMI Input)'
$script:HrxPerfTolPct = 2
$script:HrxEdgeMinPct = 95
# edge 取第 4 秒以后的读数：页面先按缺省设备打开、授权后再按名字改开一次，前几秒的读数含两次打开。
$script:HrxEdgeFromMs = 4000
$script:HrxEdgeCloseMs = 3000
$script:HrxEdgeReleaseMs = 5000
# hrx-capture.html 把 Settings、Track delivered、Track total 三行每秒写进 document.title 时加的固定前缀：
# 脚本按它从本次 Edge 的窗口标题里认出这一页（标题不是画面，页面可见内容不变）。
$script:HrxEdgeTitlePrefix = 'HRXCAP'
# 页面在 URL 没带参数时的缺省时序（getUserMedia 的理想约束）：1920×1080、逐行、60 帧/秒，写在
# tools\board\hrx-capture.html 里；脚本总是按锁定的宽高、扫描方式与交帧率带参数打开。
# 结论里帧率小数的抖动（百分之一赫兹）：像素时钟按 CMU 的 4 kHz 一档测得，1 档使帧率变化不到 0.01 Hz，取整后
# 至多跳 1 个百分位；23.976 与 24 Hz 相差 2 个百分位，仍判为变化 [推断]。
$script:HrxHzJitterCenti = 1
# perf 的三种格式：ffmpeg dshow 的 -pixel_format 名（NV12、YUY2、RGB32）。
$script:HrxFmtNames = @('nv12', 'yuyv422', 'bgr0')
# audio 的标准采样率（hrxdiag audio 的 sample rate 一行）。
$script:HrxAudioRates = @(32000, 44100, 48000)
# 转储每段的行数上限（docs\hdmi-rx\capture\controller\testing.md 的"末行与错误行"）。
$script:HrxDumpMax = 200
# hrxdiag dump 的各段（tools\hrxdiag.ps1 的 dump，次序相同）。
$script:HrxDumpParts = @('state', 'signal', 'ready', '5v', 'ddc', 'frame-stats', 'audio', 'events', 'log-tail')
# 本次运行已经取过 hrxdiag dump（debug 模式）时为它的退出码，没有取过为 $null：非 PASS 时的自动转储不再取第二次。
$script:HrxDumpExit = $null
# debug 模式打开调试开关的秒数（hrxdiag debug on 的参数，驱动的上限是 600 秒）。
$script:HrxDebugSec = 10
# debug 模式满 $HrxDebugSec 秒之后再等的毫秒数才读回关着：驱动打开与查询时取的 KeQueryInterruptTime 按时钟中断更新
# （缺省约 15.6 ms 一跳），查询读到的值可能比实际早一跳；取 100 ms [推断]。
$script:HrxDebugMarginMs = 100
# 事件环的项数上限（hdmirx\hrx_calc.h 的 HRX_SIG_EVENT_MAX）。
$script:HrxEventMax = 32
$script:HrxLogErrorLine = [regex]'^\[\s*[0-9.]+\]\s+E\s'
# 每次加载的第一行：采集驱动 "hdmirx: driver entry: version a.b.c.d"，输入音频驱动
# "hdmirxaud: driver entry: version a.b.c.d"（旧驱动没有版本时只有 "hdmirxaud: driver entry"）。
$script:HrxCapEntry = [regex]'\]\s+[IWED]\s+hdmirx: driver entry\b'
$script:HrxAudEntry = [regex]'\]\s+[IWED]\s+hdmirxaud: driver entry(?:: version \d+\.\d+\.\d+\.\d+)?$'
$script:HrxFirstLock = [regex]'\]\s+[IWED]\s+hdmirx: signal: first lock '
$script:HrxBringUp = [regex]'\]\s+[IWED]\s+hdmirx: signal: bring-up done '
$script:HrxLevelLine = [regex]'\]\s+[IWED]\s+hdmirxaud: stream: level: '
$script:HrxRemoveLine = [regex]'\]\s+[IWED]\s+hdmirx: (remove device|driver unload)\b'
$script:HrxUnloadLine = [regex]'\]\s+[IWED]\s+hdmirx: driver unload\b'
$script:HrxStartLine = [regex]'\]\s+[IWED]\s+hdmirx: start device$'
# 上电与写 EDID（hdmirx\hrx_hw.c 的 EDID 写入核对、hrx_driver.c 的 bring-up done）与 5V 轮询的原因行（hrx_driver.c 里
# 写原因的几行都以 "5V by polling" 结尾或含这几个字）。
$script:HrxEdidVerified = [regex]'\]\s+[IWED]\s+hdmirx: edid: profile \d+ written, 256 bytes verified$'
$script:HrxBringUpMs = [regex]'hdmirx: signal: bring-up done (?<ms>\d+) ms after the start sequence began'
$script:HrxPollingLine = [regex]'\]\s+[IWED]\s+hdmirx: .*5V by polling'
# 运行时调试开关的日志（hdmirx\hrx_signal.c 的 HrxDebugSet、HrxDebugCheck、HrxDebugRound）。
$script:HrxDebugOnLine = [regex]'\]\s+[IWED]\s+hdmirx: debug: on for (?<s>\d+) s\b'
$script:HrxDebugOffLine = [regex]'\]\s+[IWED]\s+hdmirx: debug: off \(expired after (?<s>\d+) s\)'
$script:HrxDebugRawLine = [regex]'\]\s+D\s+hdmirx: signal\.dump raw: '
$script:HrxDebugAviLine = [regex]'\]\s+D\s+hdmirx: signal\.dump avi: '
$script:HrxDebugPinLine = [regex]'\]\s+D\s+hdmirx: pin\.dump stages: '
$script:HrxDebugAudioLine = [regex]'\]\s+D\s+hdmirx: audio\.dump level: '
# hrxdiag debug、events 与 dump 的数值行（tools\hrxdiag.ps1 的 Get-DebugLine、Get-EventLines、dump）。
$script:HrxDebugState = [regex]'^debugstate active=(?<a>\d+) remaining_ms=(?<ms>\d+) seconds=(?<s>\d+)$'
$script:HrxEventsHead = [regex]'^events count=(?<n>\d+) total=(?<t>\d+) now=\S+$'
$script:HrxEventLine = [regex]'^event seq=(?<seq>\d+) '
$script:HrxCounterLine = [regex]'^counters gen=\d+ audio_gen=\d+ events=\d+ debug_ms=\d+ fivev_rise=\d+ '
# 输入音频驱动的流模式与格式表（hdmirxaud\aud_stream.c 的 AudStreamApplyMode、aud_circuit.c 的建电路与格式表）。
$script:HrxAudModeLine = [regex]'\]\s+[IWED]\s+hdmirxaud: stream: mode: (?<mode>silence clock|dma) started '
$script:HrxAudStatusLine = [regex]'\]\s+[IWED]\s+hdmirxaud: audif: status: generation (?<g>\d+), valid (?<v>\d+), fs (?<fs>\d+), channels (?<ch>\d+)'
$script:HrxAudChangeLine = [regex]'\]\s+[IWED]\s+hdmirxaud: endpoint: format change: stream (?<s>\d+) Hz, input (?<i>\d+) Hz'
$script:HrxAudFormatLine = [regex]'\]\s+[IWED]\s+hdmirxaud: endpoint: (circuit \S+ added |format list follows the input)'
# 录音端点（docs\hdmi-rx\capture\audio\reference.md 的"录音端点的注册表属性与设备接口"）：MMDevices 的录音一支、
# 所属设备、适配器名、类型描述与 FormFactor 四个属性名，期望的类型描述与 FormFactor（7 = UnknownDigitalPassthrough）。
$script:HrxMmdevCapture = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Capture'
$script:HrxPropDevice = '{b3f8fa53-0004-438e-9003-51a46e139bfc},2'
$script:HrxPropAdapter = '{b3f8fa53-0004-438e-9003-51a46e139bfc},6'
$script:HrxPropDesc = '{a45c254e-df1c-4efd-8020-67d146a850e0},2'
$script:HrxPropForm = '{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},0'
$script:HrxEndpointDesc = 'HDMI Input'
$script:HrxEndpointForm = 7
# 端点 ID = 这个前缀加 MMDevices 里端点的键名（开发板实测的 wasrec 输出 "endpoint ID: {0.0.1.00000000}.{dc67e252-…}"）。
$script:HrxEndpointPrefix = '{0.0.1.00000000}.'

# 结论的数值（hdmirx\hrx_calc.h 的 HRX_READY_*、HRX_READY_VIDEO_*、HRX_READY_AUDIO_*），下标即取值。
$script:HrxReadyCodeNames = @('OK', 'SWITCH_OFF', 'NO_THREAD', 'BRINGUP', 'BRINGUP_FAILED', 'NO_SOURCE', 'WAIT_LOCK', 'LOCK_FAILED', 'UNSUPPORTED')
$script:HrxVideoNames = @('NO_APP', 'FLOWING', 'STALLED')
$script:HrxAudioNames = @('VALID', 'DVI', 'NONE', 'NA', 'NOT_PCM')
# 各代码的结论原文（hdmirx\hrx_calc.h 的 HrxReadyCodeText，下标即代码）：只用于旧版 hrxdiag 没有 readycode 一行时
# 反查代码。驱动在原文之后接 ": <读数>"（代码 0）或 " (<读数>)"（代码 5 的 5V 采样与 GPIO 中断计数，代码 6、7、8），
# 其余代码只有原文。
$script:HrxReadyCodeText = @(
  'ready'
  'not ready: HdmiRxEnable is 0 (switched off); delete the value or set it to 1, then restart the device'
  'not ready: the signal thread is not running (device not started, stopping, or the thread could not be created)'
  'not ready: powering on the receiver and writing the EDID'
  'not ready: power on or the EDID write failed (see the lines above); restart the device to retry'
  'not ready: no source on HDMI IN (no 5V); connect a powered source'
  'not ready: 5V present, HPD asserted, waiting for the source to send a signal and for lock'
  'not ready: 5V present but lock failed; check the cable and the source output'
  'not ready: locked, but the signal is beyond the capture limits'
)
$script:HrxReadyCodeLine = [regex]'^readycode code=(?<code>\d+) video=(?<video>\d+) audio=(?<audio>\d+) rate_age_ms=(?<age>\d+|-)$'

# 结论第一行的各段（hdmirx\hrx_signal.c 的 HrxReadyUpdate 写法）。
$script:HrxReadyHead = [regex]('^ready: (?<sig>(?<w>\d+)x(?<h>\d+)(?<scan>[pi]) (?<hz>\d+)\.(?<hzc>\d\d) Hz \S+ \d+-bit \S+ BT\.\d+ ' +
  '(?<bus>HDMI|DVI)), generation (?<gen>\d+)')
$script:HrxPathSeg = [regex]'; path: (?<p>.*?)(?=; video: |; audio: |$)'
$script:HrxVideoSeg = [regex]'; video: (?<v>.*?)(?=; audio: |$)'
$script:HrxAudioSeg = [regex]'; audio: (?<a>.*)$'
$script:HrxVideoCapturing = [regex]'^an application is capturing, (?<f>\d+)\.(?<c>\d\d) fps in the last second \(input (?<in>\d+)\)'
$script:HrxVideoSelfCheck = [regex]'^no application, self-check got a frame (?<ms>\d+) ms after the DMA start, picture (?<pic>BLACK|not black)'
$script:HrxAudioRate = [regex]'^(?<hz>\d+) Hz \(N (?<n>\d+), CTS (?<cts>\d+)\)'
$script:HrxAudioLevel = [regex]'input level \((?<src>probe|recording), (?<age>\d+) ms ago(?<stale>, stale)?\)'
$script:HrxConclusion = [regex]' -> (?<c>.+)$'
# 电平报告的数值：ready 的音频一段（HrxReadyAudioLevel 的格式串）与输入音频驱动日志的 stream: level: 一行
# （hdmirxaud\aud_stream.c 的 AudStreamLevelReport）。
$script:HrxLevelNums = [regex]('input level \((?<src>probe|recording), (?<age>\d+) ms ago(?<stale>, stale)?\): i2s7 nonzero (?<rn>\d+) of (?<n>\d+) ' +
  'peak (?<rp>\d+)(?:, to ACX nonzero (?<an>\d+) peak (?<ap>\d+))?')
$script:HrxLevelFlat = [regex]'sample packets present 0x(?<pr>[0-9A-Fa-f]+) flat 0x(?<fl>[0-9A-Fa-f]+)'
$script:HrxLevelLogNums = [regex]('stream: level: the last (?<ms>\d+) ms: i2s7 ring nonzero (?<rn>\d+) of (?<n>\d+) \(peak (?<rp>\d+)\), ' +
  'packets to ACX nonzero (?<an>\d+) of \d+ \(peak (?<ap>\d+)\)')
$script:HrxPerfLine = [regex]('^perf: last second \((?<age>\d+) ms ago\): (?<f>\d+)\.(?<c>\d\d) fps delivered, input (?<in>\d+), ' +
  'conversion max (?<conv>\d+) us, dropped (?<drop>\d+), fifo overflow (?<fifo>\d+)')
$script:HrxSignalLocked = [regex]'^\s*signal: LOCKED (?<w>\d+)x(?<h>\d+)(?<scan>[pi]) (?<hz>\d+)\.(?<hzc>\d\d) Hz '
$script:HrxSignalLine = [regex]'^\s*signal: (?<s>.+)$'
$script:HrxFrameRate = [regex]'^\s*frame rate\s*: (?<num>\d+)/(?<den>\d+) = (?<hz>\d+\.\d\d) Hz, pixel clock (?<pclk>\d+) Hz'
# ffmpeg -list_options 从 DirectShow 驱动枚举出的像素格式（"pixel_format=nv12 min s=…"）：perf 先读它，
# -Fmt 里驱动没报的格式判 SKIP。
$script:HrxFmtList = [regex]'pixel_format=(?<f>[A-Za-z0-9]+)'
# hrx-capture.html 写进窗口标题的三行（前缀之后）：Settings: <w>x<h> @ <fps> | Track delivered: <n> fps |
# Track total: <n> fps, discarded <d>。
$script:HrxEdgeTitleSettings = [regex]'Settings: (?<w>\d+)x(?<h>\d+) @ (?<f>\d+(?:\.(?<fc>\d+))?)'
$script:HrxEdgeTitleDelivered = [regex]'Track delivered: (?<n>\d+) fps'
$script:HrxEdgeTitleTotal = [regex]'Track total: (?<n>\d+) fps(?:, discarded (?<d>\d+))?'
# hrxdiag signal、5v、ddc、audio 的数值行（tools\hrxdiag.ps1 的 Show-Signal、Show-Fivev、Show-Ddc、Show-Audio）。
$script:HrxSigResult = [regex]'^\s*result\s*: 0x(?<r>[0-9A-F]{8})'
$script:HrxSigState = [regex]'^\s*state\s*: (?<name>[A-Z_]+) \((?<n>\d+)\), (?<ms>\d+) ms in this state'
$script:HrxSigLockCond = [regex]'^\s*lock conditions : TMDS valid stable (?<a>\d+), DMA lock (?<b>\d+), TMDS clock locked (?<c>\d+); all (?<all>\d+)'
$script:HrxSigRaw = [regex]'^\s+(?<name>[A-Z0-9_]+)\s+0x(?<off>[0-9A-F]{4}) = 0x(?<val>[0-9A-F]{8})$'
$script:HrxSigCode = [regex]'^\s*signalcode unsupported=(?<u>\d+) tmds_zero_ms=(?<z>\d+) '
$script:HrxFivevSamples = [regex]'^\s*gpio2_b7 samples\s*: (?<s>[LH](?: [LH])*)$'
$script:HrxFivevDebounce = [regex]'^\s*debounce\s*: (?<d>5V present|no 5V|not read)'
$script:HrxFivevIrq = [regex]'^\s*gpio interrupt count: (?<n>\d+)'
$script:HrxFivevPolling = [regex]'^\s*polling\s*: (?<p>yes|no)\b'
$script:HrxDdcState = [regex]'^\s*control state (?<name>\S+) \((?<n>\d+)\), hpd level (?<hpd>[01])'
$script:HrxAudValid = [regex]'^\s*valid\s*: (?<v>yes|no)\b'
$script:HrxAudRate = [regex]'^\s*sample rate\s*: (?<hz>\d+) Hz'
$script:HrxAudAcr = [regex]'^\s*ACR\s*: N (?<n>\d+), CTS (?<cts>\d+), TMDS clock (?<tmds>\d+) Hz'
$script:HrxAudFifo = [regex]'^\s*fifo level\s*: (?<l>\d+)'
$script:HrxAudCounts = [regex]'^\s*overflow / underflow / resets : (?<o>\d+) / (?<u>\d+) / (?<r>\d+)'
$script:HrxAudGen = [regex]'^\s*audio generation: (?<g>\d+)'
$script:HrxWasrecSecond = [regex]'^second (?<n>\d+): frames (?<f>\d+), peak (?<p>-inf|-?\d+(?:\.\d+)?) dBFS'
$script:HrxWasrecRecorded = [regex]'^recorded: (?<f>\d+) frames, (?<hz>\d+) Hz, (?<ch>\d+) channels, PCM16; discontinuity packets (?<d>\d+);'
$script:HrxWasrecEndpoint = [regex]'^endpoint ID: (?<id>\S+)$'
# wasrec 的末行 STAT wasrec：frames= want= disc_packets= zero_runs_ge_5ms= repeat_blocks_10ms= clip= dc= lr_corr=（后四项只记录）。
$script:HrxWasrecStat = [regex]'^STAT wasrec (?<body>.*)$'
$script:HrxKeyValue = [regex]'(?<k>[a-z_0-9]+)=(?<v>[^ ]+)'
# 每次读数都在变、而结论没有变的读数：plug 比较两次结论时换成 #（年龄、最近一秒的计数、电平计数与 TMDS 的测量值）。
# 只比"去掉这些读数与帧率小数抖动以外"的原文；否则每 250 ms 的读数都会因年龄变化而记成一个事件。
$script:HrxVolatile = @(
  @{ Re = [regex]'\d+\.\d\d fps in the last second \(input \d+\), conversion max \d+ us, dropped \d+, fifo overflow \d+'; To = '# fps in the last second' }
  @{ Re = [regex]'frames arriving, \d+ in the last second'; To = 'frames arriving, # in the last second' }
  @{ Re = [regex]'TMDS (clock )?\d+\.\d+ MHz'; To = 'TMDS ${1}# MHz' }
  @{ Re = [regex]'\d+ ms ago'; To = '# ms ago' }
  @{ Re = [regex]'5V for \d+ ms'; To = '5V for # ms' }
  @{ Re = [regex]'5V samples [LH]+, \d+ of'; To = '5V samples #, # of' }
  @{ Re = [regex]'gpio interrupt count \d+'; To = 'gpio interrupt count #' }
  @{ Re = [regex]', stale\)'; To = ')' }
  @{ Re = [regex]'i2s7 nonzero \d+ of \d+ peak \d+'; To = 'i2s7 nonzero # of # peak #' }
  @{ Re = [regex]'to ACX nonzero \d+ peak \d+'; To = 'to ACX nonzero # peak #' }
  # 音频一段的 ACR CTS 是读数：开发板实测同一信号下在 148390～148502 之间跳动，分步 plug 一个窗口记了 100 多条
  # 只有它不同的 EVENT。
  @{ Re = [regex]'CTS \d+\)'; To = 'CTS #)' }
)
$script:HrxHzValue = [regex]'\b(?<w>\d+)\.(?<c>\d\d) Hz\b'
$script:HrxInv = [Globalization.CultureInfo]::InvariantCulture

# ---- 输出、停止与结果的记录 ---------------------------------------------------------------------------------------------

function Say([string]$Text) { Write-Host $Text }

function Format-HrxClip([string]$Text, [int]$Max) {
  if ($Text.Length -le $Max) { return $Text }
  $Text.Substring(0, $Max)
}

# 一个不通过的项：步骤名、原因与怎么做（写进末行），另带错误行的各字段。$Err 可写 Kind（ERR、ENV、SKIP，缺省 ERR）、
# Obj（缺省为步骤名）、Field、Want、Got、Basis、Ctx（有序表）。由 Stop-Hrx 抛出，或经 Add-HrxIssue 记下后继续。
function New-HrxStop([string]$Step, [string]$Reason, [string]$Action = '', [hashtable]$Err = @{}) {
  $get = { param($k, $d) if ($Err.ContainsKey($k) -and $null -ne $Err[$k]) { $Err[$k] } else { $d } }
  [pscustomobject]@{
    HrxStep = $Step; Reason = $Reason; Action = $Action
    Kind = "$(& $get 'Kind' 'ERR')"; Obj = "$(& $get 'Obj' $Step)"; Field = "$(& $get 'Field' 'result')"
    Want = "$(& $get 'Want' '-')"; Got = "$(& $get 'Got' '-')"; Basis = "$(& $get 'Basis' '')"; Ctx = (& $get 'Ctx' $null)
  }
}

function Stop-Hrx([string]$Step, [string]$Reason, [string]$Action = '', [hashtable]$Err = @{}) {
  throw (New-HrxStop $Step $Reason $Action $Err)
}

# 末行 "HRXCHECK <mode> <STOP|INVALID|SKIP> <step>: <原因>; <怎么做>"。原因里已带"; 怎么做"时 Action 为空。
function Format-HrxStop([string]$Mode, $Stop, [string]$Word = 'STOP') {
  $r = ($Stop.Reason -replace '[\r\n]+', ' ').Trim()
  $a = ($Stop.Action -replace '[\r\n]+', ' ').Trim()
  $line = "HRXCHECK $Mode $Word $($Stop.HrxStep): $r"
  if ($a) { $line += "; $a" }
  $line
}

# 错误行里的一个值：空串写 -；含空白或引号时加双引号，内部引号写 \"。
function Format-HrxValue([string]$Value) {
  if ($null -eq $Value -or $Value -eq '') { return '-' }
  $v = ($Value -replace '[\r\n]+', ' ')
  if ($v -match '[\s"]') { return '"' + $v.Replace('"', '\"') + '"' }
  $v
}

# ctx 的值：有序表的 k=v 以逗号相接，整体加双引号。
function Format-HrxCtx($Ctx) {
  $parts = [Collections.Generic.List[string]]::new()
  foreach ($k in $Ctx.Keys) { $parts.Add("$k=$("$($Ctx[$k])" -replace '[\r\n]+', ' ')") }
  '"' + ($parts -join ',').Replace('"', '\"') + '"'
}

# 一行 ERR、ENV 或 SKIP（docs\hdmi-rx\capture\controller\testing.md 的"末行与错误行"）。
function Format-HrxIssueLine([string]$Case, $Issue) {
  $line = '{0} hrx-check case={1} obj={2} field={3} want={4} got={5}' -f $Issue.Kind, (Format-HrxValue $Case), (Format-HrxValue $Issue.Obj),
  (Format-HrxValue $Issue.Field), (Format-HrxValue $Issue.Want), (Format-HrxValue $Issue.Got)
  if ($Issue.Basis) { $line += " basis=$(Format-HrxValue $Issue.Basis)" }
  if ($null -ne $Issue.Ctx -and $Issue.Ctx.Count -gt 0) { $line += " ctx=$(Format-HrxCtx $Issue.Ctx)" }
  $line
}

# 本次运行的结果：通过的项数与不通过的项（每个 case、obj、field 第一次的那一项）。
function Reset-HrxResult([string]$Case) {
  $script:HrxCase = $Case
  $script:HrxPassCount = 0
  $script:HrxIssues = [Collections.Generic.List[object]]::new()
  $script:HrxSeen = @{}
  $script:HrxRepeats = 0
}

Reset-HrxResult 'none'

function Add-HrxPass([int]$Count = 1) { $script:HrxPassCount += $Count }

# 记一个不通过的项并立即写它的一行；同一 (case, obj, field) 第二次起只计数。
function Add-HrxIssue($Issue) {
  $key = "$($script:HrxCase)|$($Issue.Obj)|$($Issue.Field)"
  if ($script:HrxSeen.ContainsKey($key)) { $script:HrxRepeats++; return }
  $script:HrxSeen[$key] = 1
  $script:HrxIssues.Add($Issue)
  Say (Format-HrxIssueLine $script:HrxCase $Issue)
}

# 整体结论：有 ERR 即 STOP；否则有 ENV 即 INVALID；否则有 SKIP 即 SKIP；否则 PASS。
function Get-HrxOutcome {
  $kinds = @($script:HrxIssues | ForEach-Object { $_.Kind })
  if ($kinds -ccontains 'ERR') { return 'STOP' }
  if ($kinds -ccontains 'ENV') { return 'INVALID' }
  if ($kinds -ccontains 'SKIP') { return 'SKIP' }
  'PASS'
}

function Get-HrxExitCode([string]$Outcome) {
  switch ($Outcome) { 'PASS' { 0 } 'STOP' { 1 } 'INVALID' { 2 } 'SKIP' { 3 } default { 1 } }
}

# 末三行：ERRSUM、HRXCHECK 与 RESULT。
function Format-HrxEnd([string]$Mode, [string]$Outcome) {
  $err = @($script:HrxIssues | Where-Object { $_.Kind -ceq 'ERR' }).Count
  $envN = @($script:HrxIssues | Where-Object { $_.Kind -ceq 'ENV' }).Count
  $skip = @($script:HrxIssues | Where-Object { $_.Kind -ceq 'SKIP' }).Count
  $exit = Get-HrxExitCode $Outcome
  $end = "HRXCHECK $Mode PASS"
  if ($Outcome -ne 'PASS') {
    $kind = switch ($Outcome) { 'STOP' { 'ERR' } 'INVALID' { 'ENV' } default { 'SKIP' } }
    $first = @($script:HrxIssues | Where-Object { $_.Kind -ceq $kind })[0]
    $end = Format-HrxStop $Mode $first $Outcome
  }
  @(
    ('ERRSUM hrx-check err={0} env={1} skip={2} repeats={3}' -f $err, $envN, $skip, $script:HrxRepeats)
    $end
    ('RESULT pass={0} fail={1} skip={2} exit={3}' -f $script:HrxPassCount, $err, ($envN + $skip), $exit)
  )
}

# 一段转储：首尾两行与加了 "DUMP " 前缀的内容行，内容超过上限时取最后的 $Max 行。
function Format-HrxDump([string]$Case, [string]$Part, [string[]]$Lines, [int]$Max = $script:HrxDumpMax) {
  $all = ConvertTo-HrxLines $Lines
  if ($all.Count -gt $Max) { $all = [string[]]$all[($all.Count - $Max)..($all.Count - 1)] }
  $out = [Collections.Generic.List[string]]::new()
  $out.Add("DUMP hrx-check case=$Case part=$Part begin")
  foreach ($l in $all) { $out.Add("DUMP $l") }
  $out.Add("DUMP hrx-check case=$Case part=$Part end lines=$($all.Count)")
  , $out.ToArray()
}

# hrxdiag dump 的输出按段拆开（"dump: <段> begin" … "dump: <段> end exit=<n>"）：Parts 是各段的 Name、Lines（段内各行，末尾
# 加 exit=<该段的退出码>）与 Exit（没有 end 行时为 $null，Lines 末尾不加）；Loose 是段外的行（例如找不到设备时 hrxdiag 的
# 那一行）。
function Split-HrxDiagDump([string[]]$Lines) {
  $parts = [Collections.Generic.List[object]]::new()
  $loose = [Collections.Generic.List[string]]::new()
  $cur = $null
  foreach ($l in (ConvertTo-HrxLines $Lines)) {
    if ($l -match '^dump: (?<n>\S+) begin$') {
      $cur = [pscustomobject]@{ Name = $Matches['n']; Lines = [Collections.Generic.List[string]]::new(); Exit = $null }
      $parts.Add($cur)
      continue
    }
    if ($null -ne $cur -and $l -match '^dump: (?<n>\S+) end exit=(?<c>-?\d+)$' -and $Matches['n'] -ceq $cur.Name) {
      $cur.Exit = [int]$Matches['c']
      $cur.Lines.Add("exit=$($Matches['c'])")
      $cur = $null
      continue
    }
    if ($null -ne $cur) { $cur.Lines.Add($l) } else { $loose.Add($l) }
  }
  [pscustomobject]@{ Parts = $parts.ToArray(); Loose = $loose.ToArray() }
}

# 写出 hrxdiag dump 的各段（每段一个 DUMP 块，part 为段名）；有段外的行或退出码不为 0 时另写一块 part=dump（段外的行与
# exit=<退出码>）。返回拆开的结果。
function Write-HrxDiagDump([string]$Case, $Run) {
  $split = Split-HrxDiagDump $Run.Lines
  foreach ($p in $split.Parts) { foreach ($l in (Format-HrxDump $Case $p.Name $p.Lines)) { Say $l } }
  if ($split.Loose.Count -or $Run.Code -ne 0) {
    foreach ($l in (Format-HrxDump $Case 'dump' (@($split.Loose) + "exit=$($Run.Code)"))) { Say $l }
  }
  $split
}

# ---- 解析：hrxdiag ready 的三行 --------------------------------------------------------------------------------------

# 解析结论一行（"verdict: ..."）。Kind：ready、not-ready、not-available（驱动没有 READY 属性）、unknown（代码越界）、
# missing（不是 verdict 行，例如 hrxdiag 的报错）。Text 是 "verdict: " 之后的原文（missing 时为整行）。
# 就绪时另解出信号、路径、画面与音频各段；结论在 640 字节处截断时（驱动的文字上限），缺的段保持空值。
# 这些段只用于打印与 plug 比较结论；结论的分类只看 readycode 的数值（Get-HrxReadyClass）。
function ConvertFrom-HrxVerdict([string]$Line) {
  $v = [ordered]@{
    Kind = 'missing'; Text = $Line; Reason = ''
    Signal = ''; Width = 0; Height = 0; Scan = ''; Centi = -1; Bus = ''; Generation = -1
    Path = ''; TmdsMHz = ''; Lock = ''; LockedAfter5VMs = -1
    Video = ''; VideoKind = ''; VideoCenti = -1; VideoInput = -1; VideoFirstFrameMs = -1; VideoPicture = ''
    Audio = ''; AudioKind = ''; AudioHz = 0; AudioN = 0; AudioCts = 0
    LevelSource = ''; LevelAgeMs = -1; LevelStale = $false; AudioConclusion = ''
  }
  if ($null -eq $Line) { $v.Text = ''; return [pscustomobject]$v }
  if (-not $Line.StartsWith('verdict: ')) { return [pscustomobject]$v }
  $t = $Line.Substring(9)
  $v.Text = $t
  if ($t.StartsWith('not available')) { $v.Kind = 'not-available'; $v.Reason = $t; return [pscustomobject]$v }
  if ($t.StartsWith('not ready: ')) { $v.Kind = 'not-ready'; $v.Reason = $t.Substring(11); return [pscustomobject]$v }
  $m = $script:HrxReadyHead.Match($t)
  if (-not $m.Success) { $v.Kind = 'unknown'; $v.Reason = $t; return [pscustomobject]$v }
  $v.Kind = 'ready'
  $v.Signal = $m.Groups['sig'].Value
  $v.Width = [int]$m.Groups['w'].Value
  $v.Height = [int]$m.Groups['h'].Value
  $v.Scan = $m.Groups['scan'].Value
  $v.Centi = [int]$m.Groups['hz'].Value * 100 + [int]$m.Groups['hzc'].Value
  $v.Bus = $m.Groups['bus'].Value
  $v.Generation = [long]$m.Groups['gen'].Value
  $p = $script:HrxPathSeg.Match($t)
  if ($p.Success) {
    $v.Path = $p.Groups['p'].Value
    $x = [regex]::Match($v.Path, 'TMDS (?<t>\d+\.\d+) MHz')
    if ($x.Success) { $v.TmdsMHz = $x.Groups['t'].Value }
    $x = [regex]::Match($v.Path, 'lock (?<l>\d+/\d+/\d+)')
    if ($x.Success) { $v.Lock = $x.Groups['l'].Value }
    $x = [regex]::Match($v.Path, 'locked (?<ms>\d+) ms after 5V')
    if ($x.Success) { $v.LockedAfter5VMs = [long]$x.Groups['ms'].Value }
  }
  $p = $script:HrxVideoSeg.Match($t)
  if ($p.Success) {
    $vt = $p.Groups['v'].Value
    $v.Video = $vt
    $x = $script:HrxVideoCapturing.Match($vt)
    $s = $script:HrxVideoSelfCheck.Match($vt)
    if ($x.Success) {
      $v.VideoKind = 'capturing'
      $v.VideoCenti = [int]$x.Groups['f'].Value * 100 + [int]$x.Groups['c'].Value
      $v.VideoInput = [long]$x.Groups['in'].Value
    } elseif ($vt.StartsWith('frames arriving, ')) { $v.VideoKind = 'arriving' }
    elseif ($vt.StartsWith('STALLED')) { $v.VideoKind = 'stalled' }
    elseif ($s.Success) {
      $v.VideoKind = 'self-check'
      $v.VideoFirstFrameMs = [long]$s.Groups['ms'].Value
      $v.VideoPicture = $s.Groups['pic'].Value
    } elseif ($vt.StartsWith('self-check skipped')) { $v.VideoKind = 'skipped' }
    elseif ($vt.StartsWith('self-check FAILED')) { $v.VideoKind = 'failed' }
    elseif ($vt.StartsWith('no application, self-check pending')) { $v.VideoKind = 'pending' }
    else { $v.VideoKind = 'other' }
  }
  $p = $script:HrxAudioSeg.Match($t)
  if ($p.Success) {
    $at = $p.Groups['a'].Value
    $v.Audio = $at
    $x = $script:HrxAudioRate.Match($at)
    if ($x.Success) {
      $v.AudioKind = 'rate'
      $v.AudioHz = [int]$x.Groups['hz'].Value
      $v.AudioN = [long]$x.Groups['n'].Value
      $v.AudioCts = [long]$x.Groups['cts'].Value
      $l = $script:HrxAudioLevel.Match($at)
      if ($l.Success) {
        $v.LevelSource = $l.Groups['src'].Value
        $v.LevelAgeMs = [long]$l.Groups['age'].Value
        $v.LevelStale = $l.Groups['stale'].Success
      } elseif ($at.Contains('input level not measured yet')) { $v.LevelSource = 'none' }
      $c = $script:HrxConclusion.Match($at)
      if ($c.Success) { $v.AudioConclusion = $c.Groups['c'].Value }
    } elseif ($at.StartsWith('none (DVI mode')) { $v.AudioKind = 'dvi' }
    elseif ($at.StartsWith('NONE, ')) { $v.AudioKind = 'none' }
    elseif ($at.StartsWith('NOT PCM, ')) { $v.AudioKind = 'notpcm' }
    else { $v.AudioKind = 'other' }
  }
  [pscustomobject]$v
}

# 解析交帧读数一行（"perf: ..."）。Kind：reading、none（没有应用在采集）、missing。Centi 是帧率 × 100。
function ConvertFrom-HrxPerf([string]$Line) {
  $p = [ordered]@{ Kind = 'missing'; Text = "$Line"; AgeMs = -1; Centi = -1; Input = -1; ConvMaxUs = -1; Dropped = -1; FifoOverflow = -1 }
  if ($null -eq $Line) { return [pscustomobject]$p }
  if ($Line.StartsWith('perf: last second: none')) { $p.Kind = 'none'; return [pscustomobject]$p }
  $m = $script:HrxPerfLine.Match($Line)
  if (-not $m.Success) { return [pscustomobject]$p }
  $p.Kind = 'reading'
  $p.AgeMs = [long]$m.Groups['age'].Value
  $p.Centi = [int]$m.Groups['f'].Value * 100 + [int]$m.Groups['c'].Value
  $p.Input = [long]$m.Groups['in'].Value
  $p.ConvMaxUs = [long]$m.Groups['conv'].Value
  $p.Dropped = [long]$m.Groups['drop'].Value
  $p.FifoOverflow = [long]$m.Groups['fifo'].Value
  [pscustomobject]$p
}

# 解析结论的数值一行（"readycode code=<n> video=<n> audio=<n> rate_age_ms=<n|->"，tools\hrxdiag.ps1 的
# Get-ReadyLines）。不是这一行时返回 $null；RateAgeMs 为 - 时记 -1。
function ConvertFrom-HrxReadyCode([string]$Line) {
  $m = $script:HrxReadyCodeLine.Match("$Line")
  if (-not $m.Success) { return $null }
  [pscustomobject]@{
    Code = [int]$m.Groups['code'].Value; Video = [int]$m.Groups['video'].Value; Audio = [int]$m.Groups['audio'].Value
    RateAgeMs = $(if ($m.Groups['age'].Value -eq '-') { [long]-1 } else { [long]$m.Groups['age'].Value })
  }
}

# 旧版 hrxdiag（没有 readycode 一行）：按结论原文的开头逐字反查代码（见 $HrxReadyCodeText）；驱动代码越界时的
# "verdict code <n>" 取其中的数；都不是时为 -1。
function Get-HrxCodeFromText([string]$Text) {
  if (-not $Text) { return -1 }
  for ($c = 0; $c -lt $script:HrxReadyCodeText.Count; $c++) {
    $t = $script:HrxReadyCodeText[$c]
    if ($Text -ceq $t -or $Text.StartsWith("${t}:", [StringComparison]::Ordinal) -or $Text.StartsWith("$t (", [StringComparison]::Ordinal)) { return $c }
  }
  $m = [regex]::Match($Text, '^verdict code (?<n>\d+)$')
  if ($m.Success) { return [int]$m.Groups['n'].Value }
  -1
}

# 代码的名字（错误行的 got、ctx 用）："NO_SOURCE(5)"；读不出时 "absent"。
function Get-HrxCodeName([int]$Code, [string[]]$Names = $script:HrxReadyCodeNames) {
  if ($Code -lt 0) { return 'absent' }
  if ($Code -lt $Names.Count) { return "$($Names[$Code])($Code)" }
  "unknown($Code)"
}

# ready 的音频代号：readycode 的 audio；旧版 hrxdiag 没有这一行时按结论里音频一段的写法取。
function Get-HrxReadyAudioCode($Ready) {
  $ac = $Ready.AudioCode
  if ($Ready.CodeFrom -ne 'readycode') { $ac = switch ($Ready.Verdict.AudioKind) { 'rate' { 0 } 'dvi' { 1 } 'none' { 2 } 'notpcm' { 4 } default { -1 } } }
  [long]$ac
}

# hrxdiag ready 的全部输出 → First（结论行，没有时取第一行）、Second（perf 行）、CodeLine（readycode 行）与它们的解析：
#   Code、Video、AudioCode、RateAgeMs：readycode 的数值（没有这一行时按结论原文反查代码，Video、AudioCode 为 -1）；
#   CodeFrom：readycode、text（反查得出）或 none；HasText：驱动写过结论（设备刚启动、还没写过时结论为空而代码为 0）；
#   Ok：代码 0 且驱动写过结论。
function ConvertFrom-HrxReady([string[]]$Lines) {
  $all = @($Lines | Where-Object { $null -ne $_ })
  $first = @($all | Where-Object { $_.StartsWith('verdict: ') } | Select-Object -First 1)
  $second = @($all | Where-Object { $_.StartsWith('perf: ') } | Select-Object -First 1)
  $third = @($all | Where-Object { $_.StartsWith('readycode ') } | Select-Object -First 1)
  $f = $(if ($first.Count) { $first[0] } elseif ($all.Count) { $all[0] } else { '' })
  $s = $(if ($second.Count) { $second[0] } else { '' })
  $cl = $(if ($third.Count) { $third[0] } else { '' })
  $v = ConvertFrom-HrxVerdict $f
  $hasText = (@('missing', 'not-available') -cnotcontains $v.Kind) -and $v.Text -ne ''
  $rc = ConvertFrom-HrxReadyCode $cl
  $o = [ordered]@{
    First = $f; Second = $s; CodeLine = $cl; Verdict = $v; Perf = (ConvertFrom-HrxPerf $s)
    Code = -1; Video = -1; AudioCode = -1; RateAgeMs = [long]-1; CodeFrom = 'none'; HasText = $hasText; Ok = $false
  }
  if ($null -ne $rc) {
    $o.Code = $rc.Code; $o.Video = $rc.Video; $o.AudioCode = $rc.Audio; $o.RateAgeMs = $rc.RateAgeMs; $o.CodeFrom = 'readycode'
  } elseif ($hasText) {
    $o.Code = Get-HrxCodeFromText $v.Text
    if ($o.Code -ge 0) { $o.CodeFrom = 'text' }
  }
  $o.Ok = ($o.Code -eq 0 -and $hasText)
  [pscustomobject]$o
}

# 代码的类别（plug 的用时统计）：ready；no-source（没有 5V，线拔着）与 unsupported（锁定了但信号超出能力）是
# 驱动对连接给出的确定结论；其余（上电与写 EDID、等锁定、锁定失败、开关关、线程不在、读不出）都是过渡。
function Get-HrxCodeClass([int]$Code, [bool]$HasText = $true) {
  if ($Code -eq 0 -and $HasText) { return 'ready' }
  if ($Code -eq 5) { return 'no-source' }
  if ($Code -eq 8) { return 'unsupported' }
  'pending'
}

# 一份结论原文的类别：按原文反查代码（plug 的读数没有 readycode 时用）。
function Get-HrxVerdictClass($Verdict) {
  $hasText = (@('missing', 'not-available') -cnotcontains $Verdict.Kind) -and $Verdict.Text -ne ''
  $code = $(if ($hasText) { Get-HrxCodeFromText $Verdict.Text } else { -1 })
  Get-HrxCodeClass $code $hasText
}

# ---- 结论的分类（只看数值） --------------------------------------------------------------------------------------------

# 按 readycode 的代码分类：Kind 为 PASS、ENV（INVALID）、SKIP 或 ERR（STOP），另带错误行的 Obj、Field、Want、Got、
# Basis 与末行的 Reason、Action。$Signal 是 ConvertFrom-HrxSignal 的结果，只在代码 6、7 时用：TMDS 时钟为 0 是信号源
# 有电没发信号（INVALID），不为 0 却锁不上是 STOP，读不出（$null 或没有 CMU_TMDSQPCLK_FREQ 一行）同样 STOP。
function Get-HrxReadyClass([int]$Code, [bool]$HasText = $true, $Signal = $null) {
  $name = Get-HrxCodeName $Code
  $o = [ordered]@{ Kind = 'ERR'; Obj = 'driver'; Field = 'readycode'; Want = 'OK(0)'; Got = $name; Basis = ''; Reason = ''; Action = '' }
  if ($Code -ge 0 -and $Code -lt $script:HrxReadyCodeNames.Count) { $o.Basis = "hrx_calc.h:HRX_READY_$($script:HrxReadyCodeNames[$Code])" }
  $restart = "pnputil /restart-device `"$($script:HrxCapId)`""
  switch ($Code) {
    0 {
      if ($HasText) { $o.Kind = 'PASS'; break }
      $o.Field = 'verdict'; $o.Want = 'written'; $o.Got = 'empty'
      $o.Reason = 'readycode 0 with an empty verdict: the driver has written no verdict since the device started'
      $o.Action = "read $LogFile for the signal: verdict: lines"
    }
    1 {
      $o.Obj = 'switch'; $o.Field = 'HdmiRxEnable'; $o.Want = '1'; $o.Got = '0'
      $o.Reason = "the driver runs with HdmiRxEnable 0 (readycode $name)"
      $o.Action = "delete HdmiRxEnable under $($script:HrxParamKeyText), then $restart"
    }
    2 {
      $o.Field = 'signal_thread'; $o.Want = 'running'; $o.Got = 'stopped'
      $o.Reason = "the signal thread is not running (readycode $name)"
      $o.Action = "read $LogFile for the start device and signal thread lines"
    }
    3 {
      $o.Field = 'bring_up'; $o.Want = 'done'; $o.Got = 'pending'
      $o.Reason = "power on and the EDID write are not done (readycode $name)"
      $o.Action = "read $LogFile for the signal: bring-up lines"
    }
    4 {
      $o.Field = 'bring_up'; $o.Want = 'done'; $o.Got = 'failed'
      $o.Reason = "power on or the EDID write failed (readycode $name)"
      $o.Action = "read $LogFile for the E lines before the verdict, then $restart"
    }
    5 {
      $o.Kind = 'ENV'; $o.Obj = 'source'; $o.Field = '5v'; $o.Want = 'present'; $o.Got = 'absent'
      $o.Reason = "no source on HDMI IN: no 5V (readycode $name)"
      $o.Action = 'connect a powered source'
    }
    { $_ -eq 6 -or $_ -eq 7 } {
      $khz = $(if ($null -ne $Signal -and $null -ne $Signal.PSObject.Properties['TmdsKhz']) { [long]$Signal.TmdsKhz } else { [long]-1 })
      $lock = $(if ($null -ne $Signal -and $null -ne $Signal.PSObject.Properties['Lock'] -and $Signal.Lock) { $Signal.Lock } else { 'absent' })
      if ($khz -eq 0) {
        $o.Kind = 'ENV'; $o.Obj = 'source'; $o.Field = 'tmds_clock'; $o.Want = '>0'; $o.Got = '0'
        $o.Reason = "5V present but the TMDS clock is 0: the source is powered and sends no signal (readycode $name)"
        $o.Action = 'wake the source and select its HDMI output'
      } elseif ($khz -lt 0) {
        $o.Obj = 'signal'; $o.Field = 'tmds_clock'; $o.Want = 'read'; $o.Got = 'absent'
        $o.Reason = "not locked (readycode $name) and hrxdiag signal gives no TMDS clock reading"
        $o.Action = 'run hrxdiag.ps1 signal by hand and read its result line'
      } else {
        $o.Obj = 'signal'; $o.Field = 'lock'; $o.Want = 'locked'; $o.Got = $name
        $o.Reason = "5V and a TMDS clock of $khz kHz are present but the receiver does not lock (lock conditions $lock, readycode $name)"
        $o.Action = "check the cable and the source output; read $LogFile for the signal: lines"
      }
    }
    8 {
      $o.Kind = 'SKIP'; $o.Obj = 'timing'; $o.Field = 'capture_limits'; $o.Want = 'supported'; $o.Got = 'beyond'
      $o.Reason = "locked, but the signal is beyond the capture limits (readycode $name)"
      $o.Action = 'set the source to a timing, bit depth and color format within the capture limits, SDR, BT.601 or BT.709'
    }
    default {
      $o.Obj = 'driver'; $o.Field = 'readycode'; $o.Want = '0..8'; $o.Got = $name
      $o.Reason = "no verdict code from hrxdiag ready (readycode $name)"
      $o.Action = 'run hrxdiag.ps1 ready by hand and read its three lines'
    }
  }
  [pscustomobject]$o
}

# ENV 等行的 ctx：结论的数值，加 hrxdiag signal、5v、ddc 的读数。$Readings 是 Read-HrxEnv 的结果（各项可以为 $null）。
function Get-HrxEnvContext($Ready, $Readings) {
  $get = { param($o, $k) if ($null -ne $o -and $null -ne $o.PSObject.Properties[$k]) { $o.$k } else { $null } }
  $num = { param($v) if ($null -ne $v -and "$v" -ne '' -and [long]$v -ge 0) { "$v" } else { 'absent' } }
  $sig = & $get $Readings 'Signal'
  $fv = & $get $Readings 'Fivev'
  $ddc = & $get $Readings 'Ddc'
  $c = [ordered]@{}
  $c['readycode'] = & $num (& $get $Ready 'Code')
  $c['video'] = & $num (& $get $Ready 'Video')
  $c['audio'] = & $num (& $get $Ready 'AudioCode')
  $c['state'] = $(if (& $get $sig 'StateName') { "$($sig.StateName)($($sig.State))" } else { 'absent' })
  $c['tmds_khz'] = & $num (& $get $sig 'TmdsKhz')
  $c['tmds_zero_ms'] = & $num (& $get $sig 'TmdsZeroMs')
  $c['lock'] = $(if (& $get $sig 'Lock') { $sig.Lock } else { 'absent' })
  $c['5v'] = $(if (& $get $fv 'Debounce') { $fv.Debounce } else { 'absent' })
  $c['5v_samples'] = $(if (& $get $fv 'Samples') { $fv.Samples } else { 'absent' })
  $c['gpio_irq'] = & $num (& $get $fv 'Irq')
  $c['polling'] = $(if (& $get $fv 'Polling') { $fv.Polling } else { 'absent' })
  $c['hpd'] = & $num (& $get $ddc 'Hpd')
  $c
}

# ---- 解析：hrxdiag signal、5v、ddc、audio ----------------------------------------------------------------------------

# 取摘要行（"  signal: LOCKED 1920x1080p 60.00 Hz ..."）、帧率行（"  frame rate      : 148504/2475 = 60.00 Hz, ..."）、
# 状态行、三个锁定条件与原始读数。Locked 为真时 Width、Height、Num、Den 可用；Summary 是摘要行 "signal: " 之后的原文；
# TmdsKhz 是原始读数 CMU_TMDSQPCLK_FREQ × 4（单位 4 kHz，hdmirx\hrx_signal.c 的 HrxReadyUpdate），没有这一行时为 -1；
# Lock 是三个锁定条件 "a/b/c"（TMDS valid stable、DMA lock、TMDS clock locked），没有时为空；TmdsZeroMs 与 Unsupported
# 取自 signalcode 一行（驱动记下的 TMDS 时钟为 0 持续的毫秒数与不支持的原因码；旧驱动没有这一行时为 -1）。
function ConvertFrom-HrxSignal([string[]]$Lines) {
  $o = [ordered]@{
    Locked = $false; Summary = ''; Width = 0; Height = 0; Scan = ''; Centi = -1; Num = [long]0; Den = [long]0; PixelClock = [long]0
    Result = ''; StateName = ''; State = -1; Lock = ''; TmdsKhz = [long]-1; TmdsZeroMs = [long]-1; Unsupported = [long]-1
    Raw = [ordered]@{}
  }
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    $m = $script:HrxSignalLocked.Match($l)
    if ($m.Success) {
      $o.Locked = $true
      $o.Width = [int]$m.Groups['w'].Value
      $o.Height = [int]$m.Groups['h'].Value
      $o.Scan = $m.Groups['scan'].Value
      $o.Centi = [int]$m.Groups['hz'].Value * 100 + [int]$m.Groups['hzc'].Value
    }
    $m = $script:HrxSignalLine.Match($l)
    if ($m.Success -and -not $o.Summary) { $o.Summary = $m.Groups['s'].Value }
    $m = $script:HrxFrameRate.Match($l)
    if ($m.Success) {
      $o.Num = [long]$m.Groups['num'].Value
      $o.Den = [long]$m.Groups['den'].Value
      $o.PixelClock = [long]$m.Groups['pclk'].Value
    }
    $m = $script:HrxSigResult.Match($l)
    if ($m.Success -and -not $o.Result) { $o.Result = $m.Groups['r'].Value }
    $m = $script:HrxSigState.Match($l)
    if ($m.Success) { $o.StateName = $m.Groups['name'].Value; $o.State = [int]$m.Groups['n'].Value }
    $m = $script:HrxSigLockCond.Match($l)
    if ($m.Success) { $o.Lock = '{0}/{1}/{2}' -f $m.Groups['a'].Value, $m.Groups['b'].Value, $m.Groups['c'].Value }
    $m = $script:HrxSigRaw.Match($l)
    if ($m.Success) { $o.Raw[$m.Groups['name'].Value] = [Convert]::ToUInt32($m.Groups['val'].Value, 16) }
    $m = $script:HrxSigCode.Match($l)
    if ($m.Success) { $o.Unsupported = [long]$m.Groups['u'].Value; $o.TmdsZeroMs = [long]$m.Groups['z'].Value }
  }
  if ($o.Raw.Contains('CMU_TMDSQPCLK_FREQ')) { $o.TmdsKhz = [long]$o.Raw['CMU_TMDSQPCLK_FREQ'] * 4 }
  # 帧率的分子或分母为 0 时算不出帧间隔，按没有锁定处理（读数不完整）。
  if ($o.Num -le 0 -or $o.Den -le 0) { $o.Locked = $false }
  [pscustomobject]$o
}

# ffmpeg -list_options 的输出里驱动报的子类型（每行 "pixel_format=nv12 min s=…"）：返回去重后的小写名字，
# 按输出次序。一行也没有时为空数组。
function ConvertFrom-HrxFmtList([string[]]$Lines) {
  $out = [Collections.Generic.List[string]]::new()
  foreach ($l in (ConvertTo-HrxLines $Lines)) {
    $m = $script:HrxFmtList.Match($l)
    if (-not $m.Success) { continue }
    $f = $m.Groups['f'].Value.ToLowerInvariant()
    if (-not $out.Contains($f)) { $out.Add($f) }
  }
  $out.ToArray()
}

# hrx-capture.html 写进 document.title 的三行（前缀之后）：返回 Settings 是否带约定前缀、宽、高、帧率（百分之一）、
# Track delivered、Track total、discarded（没有或仍在 measuring 时为 -1；not supported 时也为 -1）。DVI 只影响
# 音频一项，本项不看摘要里的总线。
function ConvertFrom-HrxEdgeTitle([string]$Title) {
  $o = [ordered]@{ Settings = $false; Width = 0; Height = 0; Centi = -1; Delivered = -1; Total = -1; Discarded = -1 }
  if ($null -eq $Title -or -not $Title.StartsWith($script:HrxEdgeTitlePrefix, [StringComparison]::Ordinal)) { return [pscustomobject]$o }
  $m = $script:HrxEdgeTitleSettings.Match($Title)
  if ($m.Success) {
    $o.Settings = $true
    $o.Width = [int]$m.Groups['w'].Value
    $o.Height = [int]$m.Groups['h'].Value
    $f = [double]0
    $text = $m.Groups['f'].Value
    if ([double]::TryParse($text, [Globalization.NumberStyles]::Float, $script:HrxInv, [ref]$f)) {
      $o.Centi = [long][math]::Round($f * 100.0)
    }
  }
  $m = $script:HrxEdgeTitleDelivered.Match($Title)
  if ($m.Success) { $o.Delivered = [long]$m.Groups['n'].Value }
  $m = $script:HrxEdgeTitleTotal.Match($Title)
  if ($m.Success) {
    $o.Total = [long]$m.Groups['n'].Value
    if ($m.Groups['d'].Success) { $o.Discarded = [long]$m.Groups['d'].Value }
  }
  [pscustomobject]$o
}

# 从窗口列表（每项 ProcessId、Title）里取本次 Edge 的测试页标题：只认 Pids（本次用户数据目录的进程）里的窗口，
# Pids 为空时看全部；标题以约定前缀开头。没有时返回空串。纯函数，单测换掉窗口来源。
function Select-HrxEdgeTitle {
  param([object[]]$Windows, [string]$Prefix, [int[]]$Pids = @())
  foreach ($w in @($Windows)) {
    if ($null -eq $w) { continue }
    $id = [int]$w.ProcessId
    if (@($Pids).Count -gt 0 -and $Pids -notcontains $id) { continue }
    $title = "$($w.Title)"
    if ($title -and $title.StartsWith($Prefix, [StringComparison]::Ordinal)) { return $title }
  }
  ''
}

# edge 的三行读数与锁定交帧率的期望（纯函数，见文件头的 edge 一项）：Settings 的宽高与帧率对锁定的宽高、
# 扫描方式与交帧率（帧率按 FrameNum/FrameDen 推，±1% 容差），Track delivered 与 Track total 不低于锁定交帧率的
# 95%（$HrxEdgeMinPct）。返回四项检查：Field、Ok（$true 通过、$false 不通过、$null 该项没读数）、Kind（不通过
# 时写 SKIP 还是 ERR）、Want、Got、Why。浏览器协商出别的时序判 SKIP，不判 FAIL。
function Get-HrxEdgeChecks([string]$Title, [int]$Width, [int]$Height, [string]$Scan, [long]$Num, [long]$Den) {
  $t = ConvertFrom-HrxEdgeTitle $Title
  $rate = Get-HrxDeliveredRate $Num $Den $Scan
  $lockText = Format-HrxCenti (Get-HrxCenti $rate.Num $rate.Den)
  $gotSize = $(if ($t.Settings) { "$($t.Width)x$($t.Height)" } else { 'absent' })
  $sizeOk = [bool]($t.Settings -and $t.Width -eq $Width -and $t.Height -eq $Height)
  $gotFps = $(if ($t.Centi -ge 0) { Format-HrxCenti $t.Centi } else { 'absent' })
  $fpsOk = [bool]($t.Centi -ge 0 -and (Test-HrxFpsNear $t.Centi $rate.Num $rate.Den 1))
  $wantRate = ">=$($script:HrxEdgeMinPct)%*$lockText"
  # 浏览器协商的时序与锁定值不同时，两条轨道帧率不再按锁定交帧率判（否则会把"浏览器换了模式"误判成 FAIL）：
  # 两项都返回 Ok = $null、Kind = SKIP 并带读数。只有 Settings 相符时才按 95% 判，低了写 ERR。
  $timingOk = [bool]($sizeOk -and $fpsOk)
  $otherTimingWhy = 'the browser negotiated a different timing, the track rates are not judged against the locked timing'
  $delOk = $(if (-not $timingOk -or $t.Delivered -lt 0) { $null } else { [bool](Test-HrxFpsAtLeast ($t.Delivered * 100) $rate.Num $rate.Den $script:HrxEdgeMinPct) })
  $totOk = $(if (-not $timingOk -or $t.Total -lt 0) { $null } else { [bool](Test-HrxFpsAtLeast ($t.Total * 100) $rate.Num $rate.Den $script:HrxEdgeMinPct) })
  $delGot = $(if ($t.Delivered -ge 0) { "$($t.Delivered)" } else { 'absent' })
  $totGot = $(if ($t.Total -ge 0) { "$($t.Total)" } else { 'absent' })
  $delWhy = $(if (-not $timingOk) { $otherTimingWhy } else { "track delivered $delGot is below $($script:HrxEdgeMinPct)% of the locked $lockText Hz" })
  $totWhy = $(if (-not $timingOk) { $otherTimingWhy } else { "track total $totGot is below $($script:HrxEdgeMinPct)% of the locked $lockText Hz" })
  @(
    [pscustomobject]@{ Field = 'settings_size'; Ok = $sizeOk; Kind = 'SKIP'; Want = "$Width`x$Height$Scan"; Got = $gotSize
      Why = "the browser negotiated $gotSize, the locked timing is $Width`x$Height$Scan" }
    [pscustomobject]@{ Field = 'settings_fps'; Ok = $fpsOk; Kind = 'SKIP'; Want = "$lockText Hz"; Got = $gotFps
      Why = "the browser reports $gotFps fps, the locked delivered frame rate is $lockText Hz" }
    [pscustomobject]@{ Field = 'delivered'; Ok = $delOk; Kind = $(if ($delOk -eq $null) { 'SKIP' } else { 'ERR' }); Want = $wantRate; Got = $delGot
      Why = $delWhy }
    [pscustomobject]@{ Field = 'total'; Ok = $totOk; Kind = $(if ($totOk -eq $null) { 'SKIP' } else { 'ERR' }); Want = $wantRate; Got = $totGot
      Why = $totWhy }
  )
}

# hrxdiag 5v：十个采样（L、H 相接）、去抖结论（present、absent、unread）、GPIO 中断计数与是否轮询（yes、no）。
function ConvertFrom-HrxFivev([string[]]$Lines) {
  $o = [ordered]@{ Samples = ''; Debounce = ''; Irq = [long]-1; Polling = '' }
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    $m = $script:HrxFivevSamples.Match($l)
    if ($m.Success) { $o.Samples = $m.Groups['s'].Value.Replace(' ', '') }
    $m = $script:HrxFivevDebounce.Match($l)
    if ($m.Success) { $o.Debounce = switch ($m.Groups['d'].Value) { '5V present' { 'present' } 'no 5V' { 'absent' } default { 'unread' } } }
    $m = $script:HrxFivevIrq.Match($l)
    if ($m.Success) { $o.Irq = [long]$m.Groups['n'].Value }
    $m = $script:HrxFivevPolling.Match($l)
    if ($m.Success) { $o.Polling = $m.Groups['p'].Value }
  }
  [pscustomobject]$o
}

# hrxdiag ddc：控制状态与 HPD 电平（0 撤销、1 置位；没有这一行时 -1）。
function ConvertFrom-HrxDdc([string[]]$Lines) {
  $o = [ordered]@{ StateName = ''; State = -1; Hpd = -1 }
  foreach ($l in @($Lines)) {
    $m = $script:HrxDdcState.Match("$l")
    if ($m.Success) { $o.StateName = $m.Groups['name'].Value; $o.State = [int]$m.Groups['n'].Value; $o.Hpd = [int]$m.Groups['hpd'].Value }
  }
  [pscustomobject]$o
}

# hrxdiag audio：有效（$true、$false；没有这一行时 $null）、采样率、ACR 的 N 与 CTS、TMDS 时钟、FIFO 水位、上溢、
# 下溢、重设次数与音频代号（没有的为 -1）。
function ConvertFrom-HrxAudioDiag([string[]]$Lines) {
  $o = [ordered]@{ Valid = $null; Rate = [long]-1; AcrN = [long]-1; AcrCts = [long]-1; TmdsHz = [long]-1; FifoLevel = [long]-1
    Overflow = [long]-1; Underflow = [long]-1; Resets = [long]-1; Generation = [long]-1
  }
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    $m = $script:HrxAudValid.Match($l); if ($m.Success) { $o.Valid = ($m.Groups['v'].Value -eq 'yes') }
    $m = $script:HrxAudRate.Match($l); if ($m.Success) { $o.Rate = [long]$m.Groups['hz'].Value }
    $m = $script:HrxAudAcr.Match($l)
    if ($m.Success) { $o.AcrN = [long]$m.Groups['n'].Value; $o.AcrCts = [long]$m.Groups['cts'].Value; $o.TmdsHz = [long]$m.Groups['tmds'].Value }
    $m = $script:HrxAudFifo.Match($l); if ($m.Success) { $o.FifoLevel = [long]$m.Groups['l'].Value }
    $m = $script:HrxAudCounts.Match($l)
    if ($m.Success) { $o.Overflow = [long]$m.Groups['o'].Value; $o.Underflow = [long]$m.Groups['u'].Value; $o.Resets = [long]$m.Groups['r'].Value }
    $m = $script:HrxAudGen.Match($l); if ($m.Success) { $o.Generation = [long]$m.Groups['g'].Value }
  }
  [pscustomobject]$o
}

# ---- 解析：驱动日志 --------------------------------------------------------------------------------------------------

# 本次加载以来的日志：从最后一行加载首行（$Entry）起，含该行。没有加载首行时整段返回，FromEntry 为假
# （日志轮转过，加载首行在 .1 里，调用方另读 .1 再取一次）。
function Get-HrxLogSinceLoad([string[]]$Lines, [regex]$Entry) {
  $all = ConvertTo-HrxLines $Lines
  $at = -1
  for ($i = $all.Count - 1; $i -ge 0; $i--) {
    if ($Entry.IsMatch($all[$i])) { $at = $i; break }
  }
  if ($at -lt 0) { return [pscustomobject]@{ Lines = $all; FromEntry = $false; Entry = '' } }
  [pscustomobject]@{ Lines = [string[]]@($all[$at..($all.Count - 1)]); FromEntry = $true; Entry = $all[$at] }
}

# 去掉空引用，返回 string[]（日志可有约 8 万行：用 foreach 语句而不用管道，板上快一个数量级）。
# 本函数与 Get-HrxLogErrors 把数组整体作为一个对象返回（行数为 0 或 1 时也是数组），调用方直接赋值，不再包 @()：
# 包了会成为只有一项的嵌套数组。
function ConvertTo-HrxLines([string[]]$Lines) {
  $out = [Collections.Generic.List[string]]::new()
  foreach ($l in @($Lines)) { if ($null -ne $l) { $out.Add($l) } }
  , $out.ToArray()
}

# E 级的行（"[ 秒.微秒] E hdmirx: ..."）。
function Get-HrxLogErrors([string[]]$Lines) {
  $out = [Collections.Generic.List[string]]::new()
  foreach ($l in (ConvertTo-HrxLines $Lines)) { if ($script:HrxLogErrorLine.IsMatch($l)) { $out.Add($l) } }
  , $out.ToArray()
}

# 匹配 $Re 的最后一行；没有时为空串。
function Get-HrxLogLast([string[]]$Lines, [regex]$Re) {
  $all = ConvertTo-HrxLines $Lines
  for ($i = $all.Count - 1; $i -ge 0; $i--) {
    if ($Re.IsMatch($all[$i])) { return $all[$i] }
  }
  ''
}

# 重启设备之后的日志（从重启前记下的位置读起）：Removed 有 remove device 或 driver unload；Unloaded 有 driver unload；
# Started 在第一行 remove/unload 之后有 start device。Ok 为 Removed 且 Started。
function Test-HrxRestartLog([string[]]$Lines) {
  $all = ConvertTo-HrxLines $Lines
  $rm = -1
  $unload = $false
  $started = $false
  for ($i = 0; $i -lt $all.Count; $i++) {
    if ($script:HrxUnloadLine.IsMatch($all[$i])) { $unload = $true }
    if ($rm -lt 0 -and $script:HrxRemoveLine.IsMatch($all[$i])) { $rm = $i }
    elseif ($rm -ge 0 -and $script:HrxStartLine.IsMatch($all[$i])) { $started = $true }
  }
  [pscustomobject]@{ Removed = ($rm -ge 0); Unloaded = $unload; Started = $started; Ok = (($rm -ge 0) -and $started) }
}

# 最后一次打开调试开关以来的日志（hdmirx\hrx_signal.c 的 HrxDebugSet、HrxDebugCheck、HrxDebugRound）：On 是最后一行
# debug: on for（没有时为空串，其余各项保持空值），OnSec 是它的秒数；其后到第一行 debug: off (expired after N s) 为止的
# 各类转储行：Raw、Avi、Pin、Audio 是各类的第一行（没有时为空串），RawCount、AviCount、PinCount、AudioCount 是行数；
# Off 是那一行 off（没有时为空串），OffSec 是它的秒数。
function Get-HrxDebugLog([string[]]$Lines) {
  $all = ConvertTo-HrxLines $Lines
  $o = [ordered]@{
    On = ''; OnSec = -1; Raw = ''; Avi = ''; Pin = ''; Audio = ''
    RawCount = 0; AviCount = 0; PinCount = 0; AudioCount = 0; Off = ''; OffSec = -1
  }
  $at = -1
  for ($i = $all.Count - 1; $i -ge 0; $i--) {
    if ($script:HrxDebugOnLine.IsMatch($all[$i])) { $at = $i; break }
  }
  if ($at -lt 0) { return [pscustomobject]$o }
  $o.On = $all[$at]
  $o.OnSec = [int]$script:HrxDebugOnLine.Match($all[$at]).Groups['s'].Value
  $kinds = @(
    @{ Re = $script:HrxDebugRawLine; Name = 'Raw' }
    @{ Re = $script:HrxDebugAviLine; Name = 'Avi' }
    @{ Re = $script:HrxDebugPinLine; Name = 'Pin' }
    @{ Re = $script:HrxDebugAudioLine; Name = 'Audio' }
  )
  for ($i = $at + 1; $i -lt $all.Count; $i++) {
    $l = $all[$i]
    $m = $script:HrxDebugOffLine.Match($l)
    if ($m.Success) { $o.Off = $l; $o.OffSec = [int]$m.Groups['s'].Value; break }
    foreach ($k in $kinds) {
      if ($k.Re.IsMatch($l)) {
        $o["$($k.Name)Count"]++
        if (-not $o[$k.Name]) { $o[$k.Name] = $l }
        break
      }
    }
  }
  [pscustomobject]$o
}

# ---- 解析：hrxdiag debug 与 events ------------------------------------------------------------------------------------

# hrxdiag debug 的 debugstate 一行 → Active、RemainingMs、Seconds 与 Line；没有这一行时为 $null。
function ConvertFrom-HrxDebugState([string[]]$Lines) {
  foreach ($l in (ConvertTo-HrxLines $Lines)) {
    $m = $script:HrxDebugState.Match($l)
    if ($m.Success) {
      return [pscustomobject]@{
        Active = [int]$m.Groups['a'].Value; RemainingMs = [long]$m.Groups['ms'].Value; Seconds = [long]$m.Groups['s'].Value; Line = $l
      }
    }
  }
  $null
}

# hrxdiag events 的输出 → Head（events count= total= now= 一行，没有时为空串）、Count 与 Total（没有时 -1）、Items（event
# 行数）、Last（最后一行 event，没有时为空串）、Counters（counters 一行，没有时为空串）。
function ConvertFrom-HrxEvents([string[]]$Lines) {
  $o = [ordered]@{ Head = ''; Count = [long]-1; Total = [long]-1; Items = 0; Last = ''; Counters = '' }
  foreach ($l in (ConvertTo-HrxLines $Lines)) {
    $m = $script:HrxEventsHead.Match($l)
    if ($m.Success) {
      $o.Head = $l; $o.Count = [long]$m.Groups['n'].Value; $o.Total = [long]$m.Groups['t'].Value
    } elseif ($script:HrxEventLine.IsMatch($l)) {
      $o.Items++; $o.Last = $l
    } elseif (-not $o.Counters -and $script:HrxCounterLine.IsMatch($l)) { $o.Counters = $l }
  }
  [pscustomobject]$o
}

# 事件环读数自洽：项数等于 min(总数, HRX_SIG_EVENT_MAX)，event 行数等于项数。没有 events 一行时不成立。
function Test-HrxEventsCount($Events) {
  if ($Events.Count -lt 0 -or $Events.Total -lt 0) { return $false }
  ($Events.Count -eq [math]::Min($Events.Total, [long]$script:HrxEventMax)) -and ($Events.Items -eq $Events.Count)
}

# ---- 解析：wasrec 与电平报告 ------------------------------------------------------------------------------------------

# 每秒一行 "second N: frames F, peak X dBFS, RMS Y dBFS"。PeakDb 是各秒峰值的最大者（全为 -inf 时为负无穷），
# AllSilent 为真表示每一秒都是 -inf（录到的样本全为 0）。另取末行 "recorded: F frames, R Hz, …"（RecFrames、RecHz、
# Discontinuity，没有这一行时为 -1）与 "endpoint ID: …"（EndpointId，没有时为空串）。
function ConvertFrom-HrxWasrec([string[]]$Lines) {
  $n = 0; $frames = [long]0; $peak = [double]::NegativeInfinity
  $recFrames = [long]-1; $recHz = [long]-1; $disc = [long]-1; $epId = ''
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    $r = $script:HrxWasrecRecorded.Match($l)
    if ($r.Success) { $recFrames = [long]$r.Groups['f'].Value; $recHz = [long]$r.Groups['hz'].Value; $disc = [long]$r.Groups['d'].Value; continue }
    $e = $script:HrxWasrecEndpoint.Match($l)
    if ($e.Success) { $epId = $e.Groups['id'].Value; continue }
    $m = $script:HrxWasrecSecond.Match($l)
    if (-not $m.Success) { continue }
    $n++
    $frames += [long]$m.Groups['f'].Value
    $p = $m.Groups['p'].Value
    if ($p -ne '-inf') {
      $d = [double]::Parse($p, $script:HrxInv)
      if ($d -gt $peak) { $peak = $d }
    }
  }
  [pscustomobject]@{ Seconds = $n; Frames = $frames; PeakDb = $peak; AllSilent = ($n -gt 0 -and [double]::IsNegativeInfinity($peak))
    RecFrames = $recFrames; RecHz = $recHz; Discontinuity = $disc; EndpointId = $epId
  }
}

# wasrec 末行 STAT wasrec 的计数。没有这一行（旧版 wasrec）时各项为 -1、Dc 与 LrCorr 为空串。
# Case 是自检时写的场景名（录音时为 ''）。数值项只解析十进制，lr_corr 的 "-" 原样保留。
function New-HrxWasrecStats {
  [pscustomobject]@{ Case = ''; Frames = [long]-1; Want = [long]-1; Discontinuity = [long]-1
    ZeroRuns = [long]-1; RepeatBlocks = [long]-1; Clip = [long]-1; Dc = ''; LrCorr = ''
  }
}

function ConvertFrom-HrxWasrecStats([string[]]$Lines) {
  $o = New-HrxWasrecStats
  $line = ''
  foreach ($l in @($Lines)) { if ($null -ne $l -and $script:HrxWasrecStat.IsMatch($l)) { $line = $l } }
  if (-not $line) { return $o }
  $body = $script:HrxWasrecStat.Match($line).Groups['body'].Value
  foreach ($m in $script:HrxKeyValue.Matches($body)) {
    switch ($m.Groups['k'].Value) {
      'case' { $o.Case = $m.Groups['v'].Value }
      'frames' { $o.Frames = [long]$m.Groups['v'].Value }
      'want' { $o.Want = [long]$m.Groups['v'].Value }
      'disc_packets' { $o.Discontinuity = [long]$m.Groups['v'].Value }
      'zero_runs_ge_5ms' { $o.ZeroRuns = [long]$m.Groups['v'].Value }
      'repeat_blocks_10ms' { $o.RepeatBlocks = [long]$m.Groups['v'].Value }
      'clip' { $o.Clip = [long]$m.Groups['v'].Value }
      'dc' { $o.Dc = $m.Groups['v'].Value }
      'lr_corr' { $o.LrCorr = $m.Groups['v'].Value }
    }
  }
  $o
}

# 音频读数（hrxdiag audio）在录音前后的增量：FIFO 上溢、下溢、重设三个计数各自应有 0 增量；音频代号只记录。
# 任一侧没有读数（-1）时对应增量为 -1。
function New-HrxAudioCounts {
  [pscustomobject]@{ Overflow = [long]-1; Underflow = [long]-1; Resets = [long]-1; Generation = [long]-1
    OverflowDelta = [long]-1; UnderflowDelta = [long]-1; ResetsDelta = [long]-1; GenerationDelta = [long]-1
  }
}

function Get-HrxAudioCounts($Before, $After) {
  $o = New-HrxAudioCounts
  $o.Overflow = $Before.Overflow; $o.Underflow = $Before.Underflow; $o.Resets = $Before.Resets; $o.Generation = $Before.Generation
  $delta = {
    param($a, $b)
    if ($null -eq $a -or $null -eq $b -or $a -lt 0 -or $b -lt 0) { [long]-1 } else { [long]$b - [long]$a }
  }
  $o.OverflowDelta = & $delta $Before.Overflow $After.Overflow
  $o.UnderflowDelta = & $delta $Before.Underflow $After.Underflow
  $o.ResetsDelta = & $delta $Before.Resets $After.Resets
  $o.GenerationDelta = & $delta $Before.Generation $After.Generation
  $o
}

# 输入音频驱动日志一段里的最后状态、流模式与格式变化：Valid/Fs/Generation 为 -1 表示没有该行，
# Mode 为 ''（无模式行），ChangeStream/ChangeInput 为 -1（无格式变化行）。audio-disable 与 audio-edid 用它判
# disable 后的 valid 0、enable 后的 valid 1 与录音中的格式变化。
function Get-HrxAudStatus([string[]]$Lines) {
  $o = [pscustomobject]@{ Valid = [long]-1; Fs = [long]-1; Generation = [long]-1; Mode = ''; ChangeStream = [long]-1; ChangeInput = [long]-1 }
  $line = Get-HrxLogLast $Lines $script:HrxAudStatusLine
  if ($line) {
    $m = $script:HrxAudStatusLine.Match($line)
    $o.Valid = [long]$m.Groups['v'].Value; $o.Fs = [long]$m.Groups['fs'].Value; $o.Generation = [long]$m.Groups['g'].Value
  }
  $line = Get-HrxLogLast $Lines $script:HrxAudModeLine
  if ($line) { $o.Mode = $script:HrxAudModeLine.Match($line).Groups['mode'].Value }
  $line = Get-HrxLogLast $Lines $script:HrxAudChangeLine
  if ($line) {
    $m = $script:HrxAudChangeLine.Match($line)
    $o.ChangeStream = [long]$m.Groups['s'].Value; $o.ChangeInput = [long]$m.Groups['i'].Value
  }
  $o
}

# ---- 解析：录音端点 --------------------------------------------------------------------------------------------------

# 在 MMDevices 录音端点的列表（Get-HrxAudioEndpoints 的结果：Key、State、Device、Adapter、Desc、Form）里按设备实例找
# 端点：所属设备去掉可选的 "{n}." 前缀后与 $InstanceId 相同（不分大小写）。有多个时取 DeviceState 为 1（活动）的第一个，
# 都不活动时取第一个；没有时为 $null。返回的项另带 Id（端点 ID = $HrxEndpointPrefix + 键名）与 Matches（匹配的个数）。
function Select-HrxAudioEndpoint($Endpoints, [string]$InstanceId) {
  $hit = @(@($Endpoints) | Where-Object { $null -ne $_ -and ("$($_.Device)" -replace '^\{\d+\}\.', '') -ieq $InstanceId })
  if ($hit.Count -eq 0) { return $null }
  $act = @($hit | Where-Object { "$($_.State)" -ne '' -and [long]$_.State -eq 1 })
  $pick = $(if ($act.Count) { $act[0] } else { $hit[0] })
  [pscustomobject]@{
    Key = $pick.Key; Id = $script:HrxEndpointPrefix + $pick.Key; State = $pick.State; Device = $pick.Device; Adapter = $pick.Adapter
    Desc = $pick.Desc; Form = $pick.Form; Matches = $hit.Count
  }
}

# DeviceState 的写法：0x1；读不到时 absent。
function Format-HrxState($State) {
  if ($null -eq $State -or "$State" -eq '') { return 'absent' }
  '0x{0:x}' -f [long]$State
}

function Format-HrxDb([double]$Db) {
  if ([double]::IsNegativeInfinity($Db)) { return '-inf' }
  $Db.ToString('F2', $script:HrxInv)
}

# 输入音频驱动日志一行 stream: level: 的结论（"-> " 之后，只用于打印）；静音时钟一行没有结论，返回空串。
function Get-HrxLevelConclusion([string]$Line) {
  $m = $script:HrxConclusion.Match("$Line")
  $(if ($m.Success) { $m.Groups['c'].Value } else { '' })
}

# 电平报告的数值。From：ready（结论的 input level 一段）、log（输入音频驱动日志的 stream: level: 一行）或空串（都没有）。
# Source：probe（锁定后的自检）或 recording（录音流）；日志行都来自录音流。Flat 是接收控制器的平样本位（-1 未读）。
function New-HrxLevel {
  [pscustomobject]@{ From = ''; Source = ''; AgeMs = [long]-1; Stale = $false; Samples = [long]-1; RingNonzero = [long]-1; RingPeak = [long]-1
    AcxNonzero = [long]-1; AcxPeak = [long]-1; Present = [long]-1; Flat = [long]-1
  }
}

function ConvertFrom-HrxLevel([string]$VerdictText) {
  $o = New-HrxLevel
  $m = $script:HrxLevelNums.Match("$VerdictText")
  if (-not $m.Success) { return $o }
  $o.From = 'ready'
  $o.Source = $m.Groups['src'].Value
  $o.AgeMs = [long]$m.Groups['age'].Value
  $o.Stale = $m.Groups['stale'].Success
  $o.RingNonzero = [long]$m.Groups['rn'].Value
  $o.Samples = [long]$m.Groups['n'].Value
  $o.RingPeak = [long]$m.Groups['rp'].Value
  if ($m.Groups['an'].Success) { $o.AcxNonzero = [long]$m.Groups['an'].Value; $o.AcxPeak = [long]$m.Groups['ap'].Value }
  $f = $script:HrxLevelFlat.Match("$VerdictText")
  if ($f.Success) { $o.Present = [Convert]::ToInt64($f.Groups['pr'].Value, 16); $o.Flat = [Convert]::ToInt64($f.Groups['fl'].Value, 16) }
  $o
}

function ConvertFrom-HrxLevelLog([string]$Line) {
  $o = New-HrxLevel
  $m = $script:HrxLevelLogNums.Match("$Line")
  if (-not $m.Success) { return $o }
  $o.From = 'log'
  $o.Source = 'recording'
  $o.RingNonzero = [long]$m.Groups['rn'].Value
  $o.Samples = [long]$m.Groups['n'].Value
  $o.RingPeak = [long]$m.Groups['rp'].Value
  $o.AcxNonzero = [long]$m.Groups['an'].Value
  $o.AcxPeak = [long]$m.Groups['ap'].Value
  $o
}

# 音频的判定：驱动电平报告的数值 × 录音峰值 × 录音前后的计数增量与帧数，次序同 hdmirx\hrx_signal.c 的
# HrxReadyAudioLevel（没有样本、驱动清零、有声、平样本、数字静音），另加 H8 的两项：FIFO 上溢/下溢/重设的增量不为 0、
# 录音帧数与采样率 × 秒数差超过一个 10 ms 包。返回 $null 表示通过，否则是一个不通过的项（ERR 或 ENV）。
# $Counts 为 Get-HrxAudioCounts 的结果，$Stats 为 ConvertFrom-HrxWasrecStats 的结果（两者为 $null 时不判对应项，
# 旧版 wasrec 没有 STAT 行时仍按电平判）；$Want 是调用方给的期望帧数（没有 STAT 时用），$Rate 是驱动报的采样率。
function Get-HrxAudioVerdict($Level, $Wasrec, $Counts = $null, $Stats = $null, [long]$Want = -1, [long]$Rate = -1) {
  $logPath = 'C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log'
  if ($Wasrec.Seconds -eq 0) {
    return (New-HrxStop 'wasrec' 'no "second N:" line in the wasrec output' "read the wasrec lines above; check the endpoint name $($script:HrxAudioEndpoint)" @{ Obj = 'wasrec'; Field = 'seconds'; Want = '>=1'; Got = '0' })
  }
  if (-not $Level.From) {
    return (New-HrxStop 'audio' 'no level reading from the driver (the verdict has no input level with counts and the hdmirxaud log has no stream: level: line with counts)' "read $logPath" @{ Obj = 'level'; Field = 'report'; Want = 'present'; Got = 'absent' })
  }
  $ctx = [ordered]@{ from = $Level.From; source = $Level.Source; samples = $Level.Samples; ring_nonzero = $Level.RingNonzero; acx_nonzero = $Level.AcxNonzero; flat = $Level.Flat }
  if ($null -ne $Counts) {
    $ctx.ovf_delta = $Counts.OverflowDelta; $ctx.unf_delta = $Counts.UnderflowDelta; $ctx.resets_delta = $Counts.ResetsDelta
    $ctx.audio_gen_delta = $Counts.GenerationDelta
  }
  if ($null -ne $Stats -and $Stats.Frames -ge 0) { $ctx.wasrec_frames = $Stats.Frames; $ctx.wasrec_want = $Stats.Want; $ctx.zero_runs = $Stats.ZeroRuns; $ctx.repeat_blocks = $Stats.RepeatBlocks }
  if ($null -ne $Counts -and ($Counts.OverflowDelta -ne 0 -or $Counts.UnderflowDelta -ne 0 -or $Counts.ResetsDelta -ne 0)) {
    return (New-HrxStop 'audio' ("the receiver controller counted FIFO overflow, underflow or resets during the recording (overflow {0}, underflow {1}, resets {2})" -f $Counts.OverflowDelta, $Counts.UnderflowDelta, $Counts.ResetsDelta) 'read the hdmirxaud log for the stream: and audif: status lines, then restart the capture device' @{
      Obj = 'audio'; Field = 'fifo_counts'; Want = '0/0/0'; Got = ('{0}/{1}/{2}' -f $Counts.OverflowDelta, $Counts.UnderflowDelta, $Counts.ResetsDelta); Ctx = $ctx })
  }
  $rate = $(if ($Rate -gt 0) { $Rate } elseif ($Wasrec.RecHz -gt 0) { $Wasrec.RecHz } else { [long]0 })
  $packet = $(if ($rate -gt 0) { [long][math]::Floor($rate / 100) } else { [long]0 })
  if ($packet -lt 1) { $packet = 1 }
  $frames = $(if ($null -ne $Stats -and $Stats.Frames -ge 0) { $Stats.Frames } elseif ($Wasrec.RecFrames -ge 0) { $Wasrec.RecFrames } else { [long]-1 })
  $want = $(if ($null -ne $Stats -and $Stats.Want -ge 0) { $Stats.Want } elseif ($Want -ge 0) { $Want } else { [long]-1 })
  if ($frames -ge 0 -and $want -ge 0 -and [math]::Abs($frames - $want) -gt $packet) {
    return (New-HrxStop 'wasrec' ("wasrec recorded {0} frames, the capture target is {1} frames (more than one {2}-frame packet apart)" -f $frames, $want, $packet) 'read the wasrec lines above and the hdmirxaud log stream: lines' @{
      Obj = 'wasrec'; Field = 'frames'; Want = "$want +/- $packet"; Got = "$frames"; Ctx = $ctx })
  }
  if ($Level.Samples -eq 0) {
    return (New-HrxStop 'audio' 'the input audio driver received no samples (the DMA position did not advance)' "read $logPath" @{ Obj = 'level'; Field = 'samples'; Want = '>0'; Got = '0'; Ctx = $ctx })
  }
  if ($Level.RingNonzero -gt 0 -and $Level.Source -eq 'recording' -and $Level.AcxNonzero -eq 0) {
    return (New-HrxStop 'audio' "the input audio driver zeroed the samples (i2s7 ring nonzero $($Level.RingNonzero), to ACX nonzero 0)" "read $logPath" @{ Obj = 'level'; Field = 'acx_nonzero'; Want = '>0'; Got = '0'; Ctx = $ctx })
  }
  if ($Level.RingNonzero -gt 0) {
    if ($Wasrec.AllSilent) {
      return (New-HrxStop 'audio' 'the driver hears sound but the recording is all zero; the fault is after the packet buffer (ACX or the audio engine)' 'read the hdmirxaud log lines stream: level: and the endpoint state' @{ Obj = 'wasrec'; Field = 'peak'; Want = '>-inf'; Got = '-inf'; Ctx = $ctx })
    }
    return $null
  }
  if ($Level.Flat -gt 0) {
    return (New-HrxStop 'audio' ('the driver reads flat samples (flat 0x{0:X}): the source sends no audio data' -f $Level.Flat) 'play sound on the source and run again' @{ Kind = 'ENV'; Obj = 'source'; Field = 'audio_flat'; Want = '0'; Got = ('0x{0:X}' -f $Level.Flat); Ctx = $ctx })
  }
  New-HrxStop 'audio' "the driver reads digital silence (i2s7 ring nonzero 0 of $($Level.Samples)); the source sends silence" 'play sound on the source and run again' @{ Kind = 'ENV'; Obj = 'source'; Field = 'audio_level'; Want = 'nonzero'; Got = "0/$($Level.Samples)"; Ctx = $ctx }
}

# ---- 阈值 ------------------------------------------------------------------------------------------------------------
# 帧率按百分之一（Centi）与分子分母做整数比较，不经浮点：边界值（例如 58.80 对 60 的 2%）不因舍入误判。

# 锁定帧率 × 100，四舍五入（与驱动、hrxdiag 的写法相同）。
function Get-HrxCenti([long]$Num, [long]$Den) {
  [long][math]::Floor(([double]$Num * 100 + [double]$Den / 2) / [double]$Den)
}

function Format-HrxCenti([long]$Centi) {
  '{0}.{1:D2}' -f [long][math]::Floor($Centi / 100), [int]($Centi % 100)
}

# 交帧率（逐行时就是 hrxdiag signal 的 frame rate；隔行时 FrameNum/FrameDen 是场率，一帧含两场，
# 交帧率 = 场率 ÷ 2，即分母乘 2）。perf 的 ffmpeg -framerate 与 edge 页的参数、两处期望都用它。
function Get-HrxDeliveredRate([long]$Num, [long]$Den, [string]$Scan) {
  if ($Scan -ceq 'i') { [pscustomobject]@{ Num = [long]$Num; Den = [long]$Den * 2 } }
  else { [pscustomobject]@{ Num = [long]$Num; Den = [long]$Den } }
}

# 一个帧间隔（微秒，向下取整，只用于显示）。
function Get-HrxFrameUs([long]$Num, [long]$Den) {
  [long][math]::Floor(1000000.0 * $Den / $Num)
}

# ffmpeg 的 -framerate：锁定帧率四舍五入成整数（59.94 → 60，23.976 → 24）。
function Get-HrxRoundFps([long]$Num, [long]$Den) {
  [long][math]::Floor((2 * $Num + $Den) / (2 * $Den))
}

# |Centi / 100 − Num / Den| ≤ Pct% × Num / Den，即 |Centi × Den − 100 × Num| ≤ Pct × Num。
function Test-HrxFpsNear([long]$Centi, [long]$Num, [long]$Den, [int]$Pct) {
  [math]::Abs($Centi * $Den - 100 * $Num) -le [long]$Pct * $Num
}

# Centi / 100 ≥ Pct% × Num / Den，即 Centi × Den ≥ Pct × Num。
function Test-HrxFpsAtLeast([long]$Centi, [long]$Num, [long]$Den, [int]$Pct) {
  $Centi * $Den -ge [long]$Pct * $Num
}

# 转换最长用时小于一个帧间隔：ConvUs < 1e6 × Den / Num，即 ConvUs × Num < 1e6 × Den。
function Test-HrxConvFits([long]$ConvUs, [long]$Num, [long]$Den) {
  $ConvUs * $Num -lt 1000000 * $Den
}

# perf 一种格式的三项判定：每项 Field、Ok、Want、Got、Basis 与不通过时的原因 Why（英文）。
function Get-HrxPerfChecks($Perf, [long]$Num, [long]$Den) {
  $locked = Format-HrxCenti (Get-HrxCenti $Num $Den)
  $fpsOk = Test-HrxFpsNear $Perf.Centi $Num $Den $script:HrxPerfTolPct
  $convOk = Test-HrxConvFits $Perf.ConvMaxUs $Num $Den
  @(
    [pscustomobject]@{ Field = 'fps'; Ok = $fpsOk; Want = "$locked+-$($script:HrxPerfTolPct)%"; Got = (Format-HrxCenti $Perf.Centi); Basis = 'hrx_calc.h:HrxPinRateRecord'
      Why = ('fps {0} is outside {1} Hz +-{2}%' -f (Format-HrxCenti $Perf.Centi), $locked, $script:HrxPerfTolPct) }
    [pscustomobject]@{ Field = 'dropped'; Ok = ($Perf.Dropped -eq 0); Want = '0'; Got = "$($Perf.Dropped)"; Basis = ''; Why = "dropped $($Perf.Dropped)" }
    [pscustomobject]@{ Field = 'conversion_max_us'; Ok = $convOk; Want = "<$(Get-HrxFrameUs $Num $Den)"; Got = "$($Perf.ConvMaxUs)"; Basis = 'frame_interval'
      Why = ('conversion max {0} us is not below the frame interval {1} us' -f $Perf.ConvMaxUs, (Get-HrxFrameUs $Num $Den)) }
  )
}

# perf 一种格式的判定：返回空串表示通过，否则是原因（英文，可有多条，以 '; ' 相接）。
function Get-HrxPerfProblem($Perf, [long]$Num, [long]$Den) {
  (@(Get-HrxPerfChecks $Perf $Num $Den | Where-Object { -not $_.Ok } | ForEach-Object { $_.Why })) -join '; '
}

# ---- plug：结论的比较与用时统计 ----------------------------------------------------------------------------------------

# 比较用的键：读数换成 #（见 $HrxVolatile），帧率 "<整数>.<两位> Hz" 换成 #Hz 并另取出百分之一赫兹的数值。
function Get-HrxVerdictKey([string]$Text) {
  $k = "$Text"
  foreach ($r in $script:HrxVolatile) { $k = $r.Re.Replace($k, $r.To) }
  $hz = [Collections.Generic.List[long]]::new()
  foreach ($m in $script:HrxHzValue.Matches($k)) { $hz.Add([long]$m.Groups['w'].Value * 100 + [long]$m.Groups['c'].Value) }
  [pscustomobject]@{ Key = $script:HrxHzValue.Replace($k, '#Hz'); Hz = $hz.ToArray() }
}

# 两份结论是否相同：键逐字相同，帧率逐个相差不超过 $HrxHzJitterCenti。
function Test-HrxVerdictSame([string]$A, [string]$B) {
  $ka = Get-HrxVerdictKey $A
  $kb = Get-HrxVerdictKey $B
  if ($ka.Key -cne $kb.Key -or $ka.Hz.Count -ne $kb.Hz.Count) { return $false }
  for ($i = 0; $i -lt $ka.Hz.Count; $i++) {
    if ([math]::Abs($ka.Hz[$i] - $kb.Hz[$i]) -gt $script:HrxHzJitterCenti) { return $false }
  }
  $true
}

# 一份读数的类别：读数带 Code（readycode 的代码）时按代码，否则按结论原文反查（Get-HrxVerdictClass）。
function Get-HrxSampleClass($Sample, $Verdict) {
  if ($null -ne $Sample.PSObject.Properties['Code'] -and [int]$Sample.Code -ge 0) {
    return (Get-HrxCodeClass ([int]$Sample.Code) ($Verdict.Text -ne ''))
  }
  Get-HrxVerdictClass $Verdict
}

# 按读数序列统计（每项 T = 窗口内的毫秒数，Line = ready 的第一行，可带 Code = readycode 的代码）：
#   事件：第一行与上一份不同（Test-HrxVerdictSame）的读数，第一份读数不算。
#   变化：一段连续的过渡结论（Get-HrxCodeClass 为 pending），从第一份过渡读数起算，到下一份确定结论（ready、
#     no-source、unsupported）为止；结论在两次读数之间直接从一个确定结论跳到另一个就绪（或换了时序、换了代号的就绪）
#     时也算一个变化，用时 0。拔线之后停在 no-source 的时间不计：那时驱动已给出"没有信号源"这一确定结论。
#   Within：以就绪结束、用时不超过预算的变化；Slower：用时超过预算的变化（不论以什么结束，窗口结束时仍未结束的
#     过渡段按到最后一份读数计）；MaxMs：各变化用时的最大者（没有变化时为 0）。
#   StillNotReady：最后一份读数不是就绪。Final：最后一份读数的结论原文。
function Measure-HrxPlug($Samples, [int]$BudgetMs = $script:HrxBudgetMs) {
  $events = [Collections.Generic.List[object]]::new()
  $within = 0; $slower = 0; $max = [long]0
  $prevLine = $null; $prevV = $null; $prevCls = ''
  $open = [long]-1
  $lastT = [long]0
  foreach ($s in @($Samples)) {
    $v = ConvertFrom-HrxVerdict $s.Line
    $cls = Get-HrxSampleClass $s $v
    $lastT = [long]$s.T
    if ($null -eq $prevLine) {
      $prevLine = $s.Line; $prevV = $v; $prevCls = $cls
      if ($cls -eq 'pending') { $open = $lastT }
      continue
    }
    if (Test-HrxVerdictSame $prevLine $s.Line) { continue }
    $events.Add([pscustomobject]@{ T = $lastT; Text = $v.Text })
    if ($cls -eq 'pending') {
      if ($open -lt 0) { $open = $lastT }
    } elseif ($open -ge 0) {
      $ms = $lastT - $open
      if ($ms -gt $max) { $max = $ms }
      if ($ms -gt $BudgetMs) { $slower++ } elseif ($cls -eq 'ready') { $within++ }
      $open = -1
    } elseif ($cls -eq 'ready') {
      $newSignal = ($prevCls -ne 'ready') -or ($prevV.Generation -ne $v.Generation) -or -not (Test-HrxVerdictSame $prevV.Signal $v.Signal)
      if ($newSignal) { $within++ }
    }
    $prevLine = $s.Line; $prevV = $v; $prevCls = $cls
  }
  if ($open -ge 0) {
    $ms = $lastT - $open
    if ($ms -gt $max) { $max = $ms }
    if ($ms -gt $BudgetMs) { $slower++ }
  }
  $final = $(if ($null -ne $prevV) { $prevV.Text } else { '' })
  [pscustomobject]@{
    Events = $events.ToArray(); Within = $within; Slower = $slower; MaxMs = $max
    StillNotReady = ($prevCls -ne 'ready'); Final = $final
  }
}

# 分步做法要核对维护者的动作确实发生了（读数序列同 Measure-HrxPlug）：
#   Unplugged：类别从别的类别进入 no-source（没有 5V）的次数，第一份读数就是 no-source 时不算。
#   TimingChanges：一份就绪读数的信号描述（ConvertFrom-HrxVerdict 的 Signal：分辨率、刷新率、色彩格式）与上一份就绪
#     读数不同的次数，中间隔着过渡或没有信号源的读数也比；拔插后回到同一时序不算。
function Measure-HrxPlugActions($Samples) {
  $unplugged = 0; $timing = 0
  $prevCls = $null; $lastReadySignal = $null
  foreach ($s in @($Samples)) {
    $v = ConvertFrom-HrxVerdict $s.Line
    $cls = Get-HrxSampleClass $s $v
    if ($cls -eq 'no-source' -and $null -ne $prevCls -and $prevCls -ne 'no-source') { $unplugged++ }
    if ($cls -eq 'ready') {
      if ($null -ne $lastReadySignal -and -not (Test-HrxVerdictSame $lastReadySignal $v.Signal)) { $timing++ }
      $lastReadySignal = $v.Signal
    }
    $prevCls = $cls
  }
  [pscustomobject]@{ Unplugged = $unplugged; TimingChanges = $timing }
}

function Format-HrxPlugSummary($Plug, [int]$BudgetMs = $script:HrxBudgetMs) {
  'PLUG events {0}, ready again within {1} ms {2}, slower {3} (max {4} ms), still not ready {5}, final: {6}' -f `
    $Plug.Events.Count, $BudgetMs, $Plug.Within, $Plug.Slower, $Plug.MaxMs, [int]$Plug.StillNotReady, (Format-HrxClip $Plug.Final 160)
}

# hrxdiag replug 的 REPLUG 一行（HRX_DIAG_REPLUG，64 字节；行由 tools\hrxdiag.ps1 的 Show-Replug 写出）
# 解析成对象。没有这一行时 Present 为 $false，其余字段保持缺省。
function ConvertFrom-HrxReplug([string[]]$Lines) {
  $o = [ordered]@{
    Present = $false; Line = ''; Result = 0xFFFFFFFFu; Variant = -1; LowMs = -1
    RevokeMs = -1; AssertMs = -1; LostMs = -1; RelockMs = -1; ReadyMs = -1
    Sequence = -1; Generation = -1; Block0 = -1; Block1 = -1; ParseOk = -1; Profile = -1; VariantName = ''
  }
  $line = @(@($Lines) | Where-Object { $_ -match '^REPLUG ' } | Select-Object -Last 1)
  if ($line.Count -eq 0) { return [pscustomobject]$o }
  $o.Line = $line[0]
  $o.Present = $true
  $m = [regex]::Match($o.Line, 'result=0x(?<r>[0-9A-Fa-f]{8}) variant=(?<v>\d+) low_ms=(?<low>\d+) revoke_ms=(?<rev>\d+) assert_ms=(?<as>\d+) lost_ms=(?<lost>\d+) relock_ms=(?<rel>\d+) ready_ms=(?<rdy>\d+) sequence=(?<seq>\d+) generation=(?<gen>\d+) block0=0x(?<b0>[0-9A-Fa-f]{2}) block1=0x(?<b1>[0-9A-Fa-f]{2}) parse=(?<parse>\S+) profile=(?<prof>\d+) variant_name=(?<vn>(.*))')
  if (-not $m.Success) { return [pscustomobject]$o }
  $o.Result = [Convert]::ToUInt32($m.Groups['r'].Value, 16)
  $o.Variant = [long]$m.Groups['v'].Value; $o.LowMs = [long]$m.Groups['low'].Value
  $o.RevokeMs = [long]$m.Groups['rev'].Value; $o.AssertMs = [long]$m.Groups['as'].Value
  $o.LostMs = [long]$m.Groups['lost'].Value; $o.RelockMs = [long]$m.Groups['rel'].Value
  $o.ReadyMs = [long]$m.Groups['rdy'].Value; $o.Sequence = [long]$m.Groups['seq'].Value
  $o.Generation = [long]$m.Groups['gen'].Value
  $o.Block0 = [Convert]::ToInt32($m.Groups['b0'].Value, 16); $o.Block1 = [Convert]::ToInt32($m.Groups['b1'].Value, 16)
  $o.ParseOk = $(if ($m.Groups['parse'].Value -ceq 'ok') { 1 } else { 0 })
  $o.Profile = [int]$m.Groups['prof'].Value; $o.VariantName = $m.Groups['vn'].Value
  [pscustomobject]$o
}

# replug 的判据（纯函数，test-hrx-check 用设想与实测读数覆盖跟随、信号源不跟随与驱动没跟上）：
# 返回一组项（Field、Ok、Kind = PASS/ERR/SKIP、Why、Want、Got）。判法：
# - 驱动完成 HPD 撤销/写 EDID/置位后等待失锁重锁超时会返回 0xC00000B5（STATUS_IO_TIMEOUT）并带出
#   assert_ms 与 lost_ms/relock_ms；此时仍先严查低电平（>=143 ms）、EDID 校验和/解析与置位时刻；
# - 信号源对 HPD 无反应（lost_ms 为 0）判 SKIP 并写 source ignored lock_lost；
# - 失锁后没有重锁（relock_ms 为 0）判 SKIP 并写 source ignored relock；
# - 非超时的错误码、置位前即超时、或重锁后没有就绪（ready_ms 0）/代号没前进判 ERR（驱动问题）。
function Get-HrxReplugChecks($R, [long]$GenBefore, [int]$BudgetMs = $script:HrxBudgetMs) {
  $items = [Collections.Generic.List[object]]::new()
  if ($null -eq $R -or -not $R.Present) {
    $items.Add([pscustomobject]@{ Field = 'result'; Ok = $false; Kind = 'ERR'; Why = 'no REPLUG line in the output'; Want = '0'; Got = 'absent' })
    return $items.ToArray()
  }
  $hex = '0x{0:X8}' -f [uint32]$R.Result
  $timeoutStatus = 0xC00000B5u
  $isTimeoutAfterAssert = ($R.Result -eq $timeoutStatus -and $R.AssertMs -gt 0)
  if ($R.Result -ne 0 -and -not $isTimeoutAfterAssert) {
    $items.Add([pscustomobject]@{ Field = 'result'; Ok = $false; Kind = 'ERR'; Why = "the driver returned $hex"; Want = '0x00000000'; Got = $hex })
    return $items.ToArray()
  }
  if ($R.Result -eq 0) {
    $items.Add([pscustomobject]@{ Field = 'result'; Ok = $true; Kind = 'PASS'; Why = ''; Want = '0'; Got = '0' })
  }
  if ($R.LowMs -lt 143) {
    $items.Add([pscustomobject]@{ Field = 'low_ms'; Ok = $false; Kind = 'ERR'; Why = 'the HPD low level is shorter than 143 ms'; Want = '>=143'; Got = "$($R.LowMs)"; Basis = 'registers.md:153' })
  } else { $items.Add([pscustomobject]@{ Field = 'low_ms'; Ok = $true; Kind = 'PASS'; Why = ''; Want = '>=143'; Got = "$($R.LowMs)" }) }
  if ($R.Block0 -ne 0 -or $R.Block1 -ne 0 -or $R.ParseOk -ne 1) {
    $items.Add([pscustomobject]@{ Field = 'edid'; Ok = $false; Kind = 'ERR'; Why = 'the written EDID does not check out'; Want = 'sums 0/0, parse ok'; Got = "sums $($R.Block0)/$($R.Block1), parse $($R.ParseOk)" })
  } else { $items.Add([pscustomobject]@{ Field = 'edid'; Ok = $true; Kind = 'PASS'; Why = ''; Want = 'sums 0/0, parse ok'; Got = 'sums 0/0, parse ok' }) }
  if ($R.AssertMs -le 0 -or ($R.RevokeMs -gt 0 -and $R.AssertMs -lt $R.RevokeMs)) {
    $items.Add([pscustomobject]@{ Field = 'assert'; Ok = $false; Kind = 'ERR'; Why = 'HPD was not revoked and asserted'; Want = 'revoke then assert'; Got = "revoke $($R.RevokeMs), assert $($R.AssertMs)" })
    return $items.ToArray()
  }
  # RevokeMs 为 0 只记录：撤销发生在请求开始的同一毫秒、时间戳取整到 0 时仍可用
  # AssertMs（置位相对请求开始的毫秒数）判低电平不短于 143 ms。RevokeMs 大于 0 时用两时刻之差。
  $lowSpan = $(if ($R.RevokeMs -gt 0) { $R.AssertMs - $R.RevokeMs } else { $R.AssertMs })
  if ($lowSpan -lt 143) {
    $items.Add([pscustomobject]@{ Field = 'low_ms'; Ok = $false; Kind = 'ERR'; Why = 'assert came less than 143 ms after revoke'; Want = '>=143'; Got = "$lowSpan"; Basis = 'registers.md:153' })
  }
  if ($R.LostMs -eq 0) {
    $items.Add([pscustomobject]@{ Field = 'lock_lost'; Ok = $false; Kind = 'SKIP'; Why = 'source ignored HPD (the driver never saw the lock drop)'; Want = 'lost'; Got = '0' })
    return $items.ToArray()
  }
  if ($R.RelockMs -eq 0) {
    $items.Add([pscustomobject]@{ Field = 'relock'; Ok = $false; Kind = 'SKIP'; Why = 'source ignored relock (no lock came back after the pulse)'; Want = 'relocked'; Got = '0' })
    return $items.ToArray()
  }
  if ($R.Result -ne 0) {
    $items.Add([pscustomobject]@{ Field = 'result'; Ok = $false; Kind = 'ERR'; Why = "the driver returned $hex after relock"; Want = '0x00000000'; Got = $hex })
  }
  $delta = $R.ReadyMs - $R.AssertMs
  if ($R.ReadyMs -eq 0) {
    $items.Add([pscustomobject]@{ Field = 'ready'; Ok = $false; Kind = 'ERR'; Why = 'the driver did not report ready after the relock'; Want = "<=$BudgetMs"; Got = '0'; Basis = 'maintainer_ready_budget_3000ms' })
  } elseif ($delta -gt $BudgetMs) {
    $items.Add([pscustomobject]@{ Field = 'ready'; Ok = $false; Kind = 'ERR'; Why = "ready $delta ms after assert, over the budget"; Want = "<=$BudgetMs"; Got = "$delta"; Basis = 'maintainer_ready_budget_3000ms' })
  } else { $items.Add([pscustomobject]@{ Field = 'ready'; Ok = $true; Kind = 'PASS'; Why = ''; Want = "<=$BudgetMs"; Got = "$delta" }) }
  if ($R.Generation -le $GenBefore) {
    $items.Add([pscustomobject]@{ Field = 'generation'; Ok = $false; Kind = 'ERR'; Why = 'the signal generation did not move forward'; Want = ">$GenBefore"; Got = "$($R.Generation)" })
  } else { $items.Add([pscustomobject]@{ Field = 'generation'; Ok = $true; Kind = 'PASS'; Why = ''; Want = ">$GenBefore"; Got = "$($R.Generation)" }) }
  $items.ToArray()
}

# ---- 板上操作（单测换掉其中与设备、注册表、进程打交道的几个）----------------------------------------------------------------

function Get-HrxToolPath([string]$Name) { Join-Path $script:HrxTools $Name }

# 在本进程里运行 hrxdiag.ps1（见文件头），返回 Code（它的退出码）与 Lines。它抛出的终止错误记成 Code 1。
function Invoke-HrxDiag([string[]]$Arguments) {
  $path = Get-HrxToolPath 'hrxdiag.ps1'
  $global:LASTEXITCODE = 0
  try {
    $out = @(& $path @Arguments 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
  } catch {
    return [pscustomobject]@{ Code = 1; Lines = @("hrxdiag $($Arguments -join ' '): $($_.Exception.Message)") }
  }
  [pscustomobject]@{ Code = $code; Lines = $out }
}

# 读一次 ready：ConvertFrom-HrxReady 的结果另加 Exit（hrxdiag 的退出码）。
function Read-HrxReady {
  $r = Invoke-HrxDiag @('ready')
  $o = ConvertFrom-HrxReady $r.Lines
  $o | Add-Member -NotePropertyName Exit -NotePropertyValue $r.Code
  $o
}

# 打印 ready 的三行（读不出时打印 hrxdiag 的那一行）。
function Show-HrxReady($Ready, [switch]$NoPerf) {
  Say $Ready.First
  if (-not $NoPerf -and $Ready.Second) { Say $Ready.Second }
  if ($Ready.CodeLine) { Say $Ready.CodeLine }
}

# 环境读数（只读）：hrxdiag signal（给了 $Signal 时不再读）、5v 与 ddc 的解析。
function Read-HrxEnv($Signal = $null) {
  if ($null -eq $Signal) { $Signal = ConvertFrom-HrxSignal (Invoke-HrxDiag @('signal')).Lines }
  [pscustomobject]@{
    Signal = $Signal
    Fivev = (ConvertFrom-HrxFivev (Invoke-HrxDiag @('5v')).Lines)
    Ddc = (ConvertFrom-HrxDdc (Invoke-HrxDiag @('ddc')).Lines)
  }
}

# hrxdiag 读不出驱动时（找不到设备、请求失败、驱动没有 READY 属性）立即停止：其后每一项都靠它。
function Assert-HrxReadable($Ready) {
  if ($Ready.Exit -eq 3) {
    Stop-Hrx 'ready' "hrxdiag finds no capture device ($($Ready.First))" "check $($script:HrxCapId) in Device Manager and install the driver package" @{ Obj = $script:HrxCapId; Field = 'present'; Want = 'present'; Got = 'absent' }
  }
  if ($Ready.Verdict.Kind -eq 'not-available') {
    Stop-Hrx 'ready' "the driver gives no verdict ($($Ready.Verdict.Text))" 'install the current driver package (the READY property is missing)' @{ Obj = 'driver'; Field = 'READY'; Want = 'present'; Got = 'absent' }
  }
  if ($Ready.Verdict.Kind -eq 'missing') {
    Stop-Hrx 'ready' "hrxdiag ready exit $($Ready.Exit): $($Ready.First)" 'run hrxdiag.ps1 ready by hand and read its message' @{ Obj = 'hrxdiag'; Field = 'ready'; Want = 'verdict'; Got = "exit $($Ready.Exit)" }
  }
}

# 结论不是就绪时按数值分类：PASS 原样返回；ERR 停止；ENV、SKIP 记一行后返回（-Fatal 时同样停止，用于其后的项
# 都靠信号的模式）。不通过的项的 ctx 带环境读数（Read-HrxEnv）。
function Resolve-HrxReady([string]$Step, $Ready, [switch]$Fatal) {
  if ($Ready.CodeFrom -eq 'text') { Say "READY readycode absent (hrxdiag has no readycode line); code $($Ready.Code) from the verdict text" }
  $sig = $null
  if ($Ready.Code -eq 6 -or $Ready.Code -eq 7) { $sig = ConvertFrom-HrxSignal (Invoke-HrxDiag @('signal')).Lines }
  $cls = Get-HrxReadyClass $Ready.Code $Ready.HasText $sig
  if ($cls.Kind -eq 'PASS') { return $cls }
  $envr = Read-HrxEnv $sig
  $issue = New-HrxStop $Step $cls.Reason $cls.Action @{
    Kind = $cls.Kind; Obj = $cls.Obj; Field = $cls.Field; Want = $cls.Want; Got = $cls.Got; Basis = $cls.Basis
    Ctx = (Get-HrxEnvContext $Ready $envr)
  }
  if ($cls.Kind -eq 'ERR' -or $Fatal) { throw $issue }
  Add-HrxIssue $issue
  $cls
}

# 读日志文件（共享读，驱动开着它）：从 $Offset 起到末尾；文件比 $Offset 短（轮转过）时从头读。
function Read-HrxLogFile([string]$Path, [long]$Offset = 0) {
  if (-not (Test-Path -LiteralPath $Path)) { return $null }
  $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
  try {
    $len = $fs.Length
    $rotated = $false
    if ($Offset -gt $len) { $Offset = 0; $rotated = $true }
    [void]$fs.Seek($Offset, [IO.SeekOrigin]::Begin)
    $n = [int]($len - $Offset)
    $buf = [byte[]]::new($n)
    $got = 0
    while ($got -lt $n) {
      $x = $fs.Read($buf, $got, $n - $got)
      if ($x -le 0) { break }
      $got += $x
    }
    $text = [Text.Encoding]::UTF8.GetString($buf, 0, $got)
  } finally {
    $fs.Dispose()
  }
  $lines = $text.Split([char[]]"`r`n", [StringSplitOptions]::RemoveEmptyEntries)
  [pscustomobject]@{ Length = $len; Rotated = $rotated; Lines = $lines }
}

# 本次加载以来的日志：当前文件里没有加载首行时把轮转出的 .1 接在前面再取。文件不在时为 $null。
function Read-HrxDriverLog([string]$Path, [regex]$Entry) {
  $cur = Read-HrxLogFile $Path
  if ($null -eq $cur) { return $null }
  $since = Get-HrxLogSinceLoad $cur.Lines $Entry
  if (-not $since.FromEntry) {
    $old = Read-HrxLogFile "$Path.1"
    if ($null -ne $old) { $since = Get-HrxLogSinceLoad (@($old.Lines) + @($cur.Lines)) $Entry }
  }
  $since
}

# 启动一个程序（不弹窗，标准输出与标准错误各起一个异步读，避免管道写满时程序停住）。
function Start-HrxExe([string]$Exe, [string[]]$Arguments) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $p = [Diagnostics.Process]::Start($psi)
  [pscustomobject]@{ Process = $p; Out = $p.StandardOutput.ReadToEndAsync(); Err = $p.StandardError.ReadToEndAsync() }
}

# 等程序结束，超时即结束它的进程树。返回 Code、TimedOut 与输出的行（标准输出在前）。
function Wait-HrxExe($Run, [int]$TimeoutMs) {
  $timedOut = -not $Run.Process.WaitForExit($TimeoutMs)
  if ($timedOut) {
    try { $Run.Process.Kill($true) } catch { }
    [void]$Run.Process.WaitForExit(5000)
  }
  $Run.Process.WaitForExit()
  $text = $Run.Out.GetAwaiter().GetResult() + "`n" + $Run.Err.GetAwaiter().GetResult()
  [pscustomobject]@{
    Code = $Run.Process.ExitCode; TimedOut = $timedOut
    Lines = $text.Split([char[]]"`r`n", [StringSplitOptions]::RemoveEmptyEntries)
  }
}

# 设备（Get-PnpDevice）：不在时为 $null。
function Get-HrxDevice([string]$Id) {
  try { Get-PnpDevice -InstanceId $Id -ErrorAction Stop } catch { $null }
}

# 开关 HdmiRxEnable（只读注册表）：没写时为 $null。
function Get-HrxSwitchValue {
  try { (Get-ItemProperty -LiteralPath $script:HrxParamKey -Name 'HdmiRxEnable' -ErrorAction Stop).HdmiRxEnable } catch { $null }
}

# pnputil 对采集设备的一个动作（/restart-device、/disable-device、/enable-device）：返回 Lines 与 Exit。
function Invoke-HrxPnputil([string]$Verb) {
  $pn = @(& pnputil.exe $Verb $script:HrxCapId 2>&1 | ForEach-Object { "$_" })
  [pscustomobject]@{ Lines = $pn; Exit = $LASTEXITCODE }
}

# MMDevices 的录音端点（只读注册表）：每个端点一项 Key（键名，即端点 GUID）、State（DeviceState）、Device（所属设备）、
# Adapter（适配器名）、Desc（类型描述）、Form（FormFactor）；读不到的项为 $null。
function Get-HrxAudioEndpoints {
  $out = [Collections.Generic.List[object]]::new()
  foreach ($k in @(Get-ChildItem -LiteralPath $script:HrxMmdevCapture -ErrorAction SilentlyContinue)) {
    $st = Get-ItemProperty -LiteralPath $k.PSPath -ErrorAction SilentlyContinue
    $pr = Get-ItemProperty -LiteralPath (Join-Path $k.PSPath 'Properties') -ErrorAction SilentlyContinue
    $get = { param($o, $n) if ($null -ne $o -and $null -ne $o.PSObject.Properties[$n]) { $o.$n } else { $null } }
    $out.Add([pscustomobject]@{
        Key = $k.PSChildName; State = (& $get $st 'DeviceState'); Device = (& $get $pr $script:HrxPropDevice)
        Adapter = (& $get $pr $script:HrxPropAdapter); Desc = (& $get $pr $script:HrxPropDesc); Form = (& $get $pr $script:HrxPropForm)
      })
  }
  , $out.ToArray()
}

function Get-HrxSessionId { [Diagnostics.Process]::GetCurrentProcess().SessionId }

# 锁定的时序（perf 与 edge 的期望值由它推出）。没有锁定时按 readycode 分类并停止：没有信号源判 INVALID，信号超出能力
# 判 SKIP，其余 STOP；不看摘要行的英文。
function Get-HrxLocked {
  $r = Invoke-HrxDiag @('signal')
  $sig = ConvertFrom-HrxSignal $r.Lines
  if ($r.Code -eq 3) { Stop-Hrx 'signal' 'hrxdiag finds no capture device' "check $($script:HrxCapId) in Device Manager" @{ Obj = $script:HrxCapId; Field = 'present'; Want = 'present'; Got = 'absent' } }
  if (-not $sig.Locked) {
    $what = $(if ($sig.Summary) { $sig.Summary } else { "hrxdiag signal exit $($r.Code)" })
    Say "SIGNAL $what"
    $ready = Read-HrxReady
    Show-HrxReady $ready -NoPerf
    Assert-HrxReadable $ready
    if ($ready.CodeFrom -eq 'text') { Say "READY readycode absent (hrxdiag has no readycode line); code $($ready.Code) from the verdict text" }
    $cls = Get-HrxReadyClass $ready.Code $ready.HasText $sig
    if ($cls.Kind -eq 'PASS') {
      Stop-Hrx 'signal' "hrxdiag signal is not locked ($what) while the verdict is ready" "run hrxdiag.ps1 signal and ready by hand" @{ Obj = 'signal'; Field = 'locked'; Want = '1'; Got = '0' }
    }
    $envr = Read-HrxEnv $sig
    throw (New-HrxStop 'signal' "not locked ($what): $($cls.Reason)" $cls.Action @{
        Kind = $cls.Kind; Obj = $cls.Obj; Field = $cls.Field; Want = $cls.Want; Got = $cls.Got; Basis = $cls.Basis; Ctx = (Get-HrxEnvContext $ready $envr)
      })
  }
  Add-HrxPass
  Say "SIGNAL $($sig.Summary)"
  $rate = Get-HrxDeliveredRate $sig.Num $sig.Den $sig.Scan
  if ($sig.Scan -ceq 'i') {
    Say ('SIGNAL field rate {0}/{1} = {2} Hz, delivered frame rate {3}/{4} = {5} Hz, frame interval {6} us' -f `
        $sig.Num, $sig.Den, (Format-HrxCenti (Get-HrxCenti $sig.Num $sig.Den)), $rate.Num, $rate.Den,
      (Format-HrxCenti (Get-HrxCenti $rate.Num $rate.Den)), (Get-HrxFrameUs $rate.Num $rate.Den))
  } else {
    Say ('SIGNAL frame rate {0}/{1} = {2} Hz, frame interval {3} us' -f $sig.Num, $sig.Den,
      (Format-HrxCenti (Get-HrxCenti $sig.Num $sig.Den)), (Get-HrxFrameUs $sig.Num $sig.Den))
  }
  Add-Member -InputObject $sig -NotePropertyName RateNum -NotePropertyValue ([long]$rate.Num) -Force
  Add-Member -InputObject $sig -NotePropertyName RateDen -NotePropertyValue ([long]$rate.Den) -Force
  $sig
}

# 采集前没有别的应用在采集：perf 行应为 none，否则读数混进别的应用（前提不满足，INVALID）。
function Assert-HrxNoCapture([string]$Step) {
  $r = Read-HrxReady
  Assert-HrxReadable $r
  if ($r.Perf.Kind -eq 'reading') {
    Stop-Hrx $Step "another application is capturing ($($r.Second))" 'close the camera, OBS or browser tab that uses the HDMI input and run again' @{ Kind = 'ENV'; Obj = 'capture'; Field = 'other_app'; Want = 'none'; Got = 'capturing' }
  }
  Add-HrxPass
}

# 非 PASS 时的只读转储（见文件头）：hrxdiag dump 一次取齐各段（本次运行已经取过时不再取），另附输入音频驱动本次加载以来
# 日志的末 200 行；hrxdiag dump 没有取或退出码不为 0（日志环读不出）时另附采集驱动日志文件的末 200 行。
function Write-HrxDump([string]$Case) {
  $code = $script:HrxDumpExit
  if ($null -eq $code -and (Test-Path -LiteralPath (Get-HrxToolPath 'hrxdiag.ps1'))) {
    $r = Invoke-HrxDiag @('dump')
    [void](Write-HrxDiagDump $Case $r)
    $code = $r.Code
  }
  $ringOk = ($null -ne $code -and $code -eq 0)
  $logs = @(@{ Part = 'hdmirxaud-log'; Path = $AudLogFile; Entry = $script:HrxAudEntry })
  if (-not $ringOk) { $logs = @(@{ Part = 'hdmirx-log'; Path = $LogFile; Entry = $script:HrxCapEntry }) + $logs }
  foreach ($x in $logs) {
    $log = Read-HrxDriverLog $x.Path $x.Entry
    $lines = $(if ($null -eq $log) { [string[]]@("$($x.Path) not found") } else { $log.Lines })
    foreach ($l in (Format-HrxDump $Case $x.Part $lines)) { Say $l }
  }
}

# ---- 各模式 ----------------------------------------------------------------------------------------------------------

# 一个设备为 OK：不在或不是 OK 即停（其后的项都靠它）。$Tag 是读数行的前缀。
function Test-HrxDeviceOk([string]$Tag, [string]$Id) {
  $d = Get-HrxDevice $Id
  if ($null -eq $d) {
    Stop-Hrx 'device' "$Id is not present" 'install the driver package with the HDMI input drivers and the ACPI table with the HDMI input nodes' @{ Obj = $Id; Field = 'present'; Want = 'present'; Got = 'absent' }
  }
  $prob = $(if ($d.PSObject.Properties['ConfigManagerErrorCode']) { $d.ConfigManagerErrorCode } else { '?' })
  Say "$Tag device ${Id}: $($d.Status), problem $prob, $($d.FriendlyName)"
  if ("$($d.Status)" -ne 'OK') {
    Stop-Hrx 'device' "$Id status $($d.Status), problem $prob" "read the driver log under C:\rock5t\hdmirx\logs, then pnputil /restart-device `"$Id`"" @{ Obj = $Id; Field = 'status'; Want = 'OK'; Got = "$($d.Status)"; Ctx = [ordered]@{ problem = "$prob" } }
  }
  Add-HrxPass
}

# 开关（只读）：不在时按驱动的缺省 1；为 0 即停。
function Test-HrxSwitch([string]$Tag) {
  $sv = Get-HrxSwitchValue
  if ($null -eq $sv) {
    Say "$Tag switch HdmiRxEnable: not set (the driver default 1)"
  } else {
    Say "$Tag switch HdmiRxEnable: $sv"
    if ("$sv" -eq '0') {
      Stop-Hrx 'switch' "HdmiRxEnable is set to 0 under $($script:HrxParamKeyText)" "delete the value, then pnputil /restart-device `"$($script:HrxCapId)`"" @{ Obj = 'switch'; Field = 'HdmiRxEnable'; Want = '1'; Got = '0' }
    }
  }
  Add-HrxPass
}

# 读 ready，直到 $Done 对读数成立或用完就绪预算（设备刚启动或刚启用时的上电、写 EDID 与锁定；刚启用时设备接口
# 可能还没登记好，hrxdiag 暂时找不到设备，同样等）。返回最后一次读数，另带 WaitedMs。
function Wait-HrxReady([scriptblock]$Done) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $r = Read-HrxReady
  while (-not (& $Done $r) -and $sw.ElapsedMilliseconds -lt $script:HrxBudgetMs) {
    Start-Sleep -Milliseconds 100
    $r = Read-HrxReady
  }
  $r | Add-Member -NotePropertyName WaitedMs -NotePropertyValue ([long]$sw.ElapsedMilliseconds) -Force
  $r
}

# 驱动已上电并写好 EDID（与信号源无关）：readycode 为 0 且结论已写，或为 5～8（没有 5V、等锁定、锁定失败、时序超出
# 能力都在上电与写 EDID 之后）。其余（开关为 0、线程不在、上电中、上电失败、结论为空、代码越界）按 readycode 分类
# 即停，ctx 带环境读数。-Note 时按原文反查的代码另写一行 READY 说明（smoke 由随后的 Resolve-HrxReady 写）。
function Test-HrxBringupCode([string]$Step, $Ready, [switch]$Note) {
  $done = $Ready.Ok -or ($Ready.Code -ge 5 -and $Ready.Code -le 8)
  if ($Ready.CodeFrom -eq 'text' -and ($Note -or -not $done)) { Say "READY readycode absent (hrxdiag has no readycode line); code $($Ready.Code) from the verdict text" }
  if ($done) { Add-HrxPass; return }
  $cls = Get-HrxReadyClass $Ready.Code $Ready.HasText
  $envr = Read-HrxEnv
  throw (New-HrxStop $Step $cls.Reason $cls.Action @{
      Kind = 'ERR'; Obj = $cls.Obj; Field = $cls.Field; Want = $cls.Want; Got = $cls.Got; Basis = $cls.Basis; Ctx = (Get-HrxEnvContext $Ready $envr)
    })
}

# 本次加载以来的采集驱动日志；日志由工作项落盘，$Want 里的行没有全到时最多再等 1 秒。文件不在即停。
function Read-HrxCapLog([regex[]]$Want = @()) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while ($true) {
    $log = Read-HrxDriverLog $LogFile $script:HrxCapEntry
    if ($null -eq $log) { Stop-Hrx 'log' "$LogFile not found" 'install the driver package (the installer creates the log directory)' @{ Obj = 'log'; Field = 'file'; Want = 'present'; Got = 'absent' } }
    $missing = @($Want | Where-Object { $null -ne $_ -and -not (Get-HrxLogLast $log.Lines $_) })
    if ($missing.Count -eq 0 -or $sw.ElapsedMilliseconds -ge 1000) { return $log }
    Start-Sleep -Milliseconds 200
  }
}

# 上电与写 EDID 的日志（与信号源无关）：EDID 写入并核对一致的一行、bring-up done 一行且用时不超过就绪预算、没有 E 行。
function Test-HrxBringupLog([string]$Tag, $Log) {
  $errs = Get-HrxLogErrors $Log.Lines
  $from = $(if ($Log.FromEntry) { $Log.Entry } else { 'no driver entry line, the whole file' })
  Say "$Tag log: $(@($Log.Lines).Count) line(s) since the driver load ($from), $($errs.Count) E line(s)"
  foreach ($e in @($errs | Select-Object -First 3)) { Say "$Tag E line: $e" }
  $edid = Get-HrxLogLast $Log.Lines $script:HrxEdidVerified
  $bring = Get-HrxLogLast $Log.Lines $script:HrxBringUp
  if ($edid) { Say "$Tag edid: $edid" }
  if ($bring) { Say "$Tag bring-up: $bring" }
  if (-not $edid) {
    Add-HrxIssue (New-HrxStop 'edid' 'no "edid: profile N written, 256 bytes verified" line since the driver load' "read $LogFile for the edid: lines" @{ Obj = 'log'; Field = 'edid_verified'; Want = 'present'; Got = 'absent' })
  } else { Add-HrxPass }
  if (-not $bring) {
    Add-HrxIssue (New-HrxStop 'bring-up' 'no "signal: bring-up done" line since the driver load' "read $LogFile for the power on and edid: lines" @{ Obj = 'log'; Field = 'bring_up_done'; Want = 'present'; Got = 'absent' })
  } else {
    $ms = [long]$script:HrxBringUpMs.Match($bring).Groups['ms'].Value
    if ($ms -gt $script:HrxBringUpMaxMs) {
      Add-HrxIssue (New-HrxStop 'bring-up' "bring-up done $ms ms after the start sequence began, over the $($script:HrxBringUpMaxMs) ms budget" "read $LogFile for the power on and edid: lines before it" @{
          Obj = 'bring_up'; Field = 'ms'; Want = "<=$($script:HrxBringUpMaxMs)"; Got = "$ms"; Basis = 'maintainer_ready_budget_3000ms'
        })
    } else { Add-HrxPass }
  }
  if ($errs.Count) {
    Add-HrxIssue (New-HrxStop 'log' "$($errs.Count) E line(s) since the driver load, the first: $($errs[0])" "read $LogFile" @{ Obj = 'log'; Field = 'e_lines'; Want = '0'; Got = "$($errs.Count)" })
  } else { Add-HrxPass }
}

# 5V 一路（与信号源无关）：readycode 为 5（没有 5V）时 hrxdiag ddc 的 HPD 为撤销；hrxdiag 5v 不在轮询（GPIO 中断已连接，
# 轮询时末行带日志里写原因的那一行）。
function Test-HrxFivevPath([string]$Tag, $Ready, $Log) {
  $fv = ConvertFrom-HrxFivev (Invoke-HrxDiag @('5v')).Lines
  $show = { param($v) if ("$v" -ne '' -and "$v" -ne '-1') { "$v" } else { 'absent' } }
  $deb = switch ($fv.Debounce) { 'present' { '5V present' } 'absent' { 'no 5V' } 'unread' { 'not read' } default { 'absent' } }
  Say ('{0} 5v: samples {1}, debounce {2}, gpio interrupt count {3}, polling {4}' -f $Tag, (& $show $fv.Samples), $deb, (& $show $fv.Irq), (& $show $fv.Polling))
  if ($Ready.Code -eq 5) {
    $ddc = ConvertFrom-HrxDdc (Invoke-HrxDiag @('ddc')).Lines
    Say ('{0} hpd: level {1}, control state {2}' -f $Tag, (& $show $ddc.Hpd), (& $show $ddc.StateName))
    if ($ddc.Hpd -ne 0) {
      $why = $(if ($ddc.Hpd -lt 0) { 'hrxdiag ddc gives no hpd level line' } else { 'HPD is asserted while there is no 5V (readycode NO_SOURCE(5))' })
      Add-HrxIssue (New-HrxStop 'hpd' $why "run hrxdiag.ps1 ddc by hand; read $LogFile for the hpd: lines" @{
          Obj = 'hpd'; Field = 'level'; Want = '0'; Got = (& $show $ddc.Hpd); Basis = 'design.md:HPD'
          Ctx = [ordered]@{ readycode = 5; '5v' = (& $show $fv.Debounce); state = (& $show $ddc.StateName) }
        })
    } else { Add-HrxPass }
  }
  if ($fv.Polling -ne 'no') {
    $line = Get-HrxLogLast $Log.Lines $script:HrxPollingLine
    if ($line) { Say "$Tag polling reason: $line" }
    $why = $(if ($fv.Polling -eq 'yes') { "5V is polled, the GPIO change interrupt is not connected ($(if ($line) { $line } else { 'no 5V by polling line in the log' }))" } else { 'hrxdiag 5v gives no polling line' })
    Add-HrxIssue (New-HrxStop 'fivev' $why "read $LogFile for the fivev: and resource lines" @{
        Obj = 'fivev'; Field = 'polling'; Want = 'no'; Got = (& $show $fv.Polling); Basis = 'design.md:5V'; Ctx = [ordered]@{ gpio_irq = (& $show $fv.Irq) }
      })
  } else { Add-HrxPass }
}

# 就绪之后的日志：本次加载以来有 signal: first lock 一行（锁定时写，落盘由工作项做，最多再等 1 秒）。
function Test-HrxFirstLock([string]$Tag) {
  $log = Read-HrxCapLog @($script:HrxFirstLock)
  $lock = Get-HrxLogLast $log.Lines $script:HrxFirstLock
  if ($lock) {
    Say "$Tag first lock: $lock"
    Add-HrxPass
  } else {
    Add-HrxIssue (New-HrxStop 'log' 'no "signal: first lock" line since the driver load' "read $LogFile around the signal: lines" @{ Obj = 'log'; Field = 'first_lock'; Want = 'present'; Got = 'absent' })
  }
}

# bringup：与信号源无关的项（见文件头），没有信号源也全判。
function Invoke-HrxBringup {
  foreach ($id in $script:HrxCapId, $script:HrxAudId) { Test-HrxDeviceOk 'BRINGUP' $id }
  Test-HrxSwitch 'BRINGUP'
  $r = Wait-HrxReady { param($x) $x.Ok -or ($x.Code -ge 5 -and $x.Code -le 8) }
  Show-HrxReady $r
  Assert-HrxReadable $r
  Test-HrxBringupCode 'driver' $r -Note
  Say ('BRINGUP verdict class {0} (readycode {1}) after {2} ms of waiting' -f (Get-HrxCodeClass $r.Code $r.HasText), (Get-HrxCodeName $r.Code), $r.WaitedMs)
  $log = Read-HrxCapLog @($script:HrxEdidVerified, $script:HrxBringUp)
  Test-HrxBringupLog 'BRINGUP' $log
  Test-HrxFivevPath 'BRINGUP' $r $log
}

# lock：要信号源。不就绪时按 readycode 分类（没有 5V 判 INVALID 并写读数）；就绪时日志另要有 signal: first lock。
function Invoke-HrxLock {
  $r = Wait-HrxReady { param($x) $x.Ok }
  Show-HrxReady $r
  Assert-HrxReadable $r
  Add-HrxPass
  $cls = Resolve-HrxReady 'ready' $r
  if ($cls.Kind -ne 'PASS') { return }
  Say "LOCK ready after $($r.WaitedMs) ms of waiting"
  Add-HrxPass
  Test-HrxFirstLock 'LOCK'
}

# smoke：bringup 与 lock 的各项（perf、edge、audio 切片的前提步骤用）。就绪的分类排在日志之前：没有信号源时先写 ENV，
# 再照判与信号源无关的项；STOP 即停。
function Invoke-HrxSmoke {
  foreach ($id in $script:HrxCapId, $script:HrxAudId) { Test-HrxDeviceOk 'SMOKE' $id }
  Test-HrxSwitch 'SMOKE'
  $r = Wait-HrxReady { param($x) $x.Ok }
  Show-HrxReady $r
  Assert-HrxReadable $r
  Test-HrxBringupCode 'ready' $r
  $cls = Resolve-HrxReady 'ready' $r
  $ready = ($cls.Kind -eq 'PASS')
  if ($ready) { Say "SMOKE ready after $($r.WaitedMs) ms of waiting"; Add-HrxPass }
  $log = Read-HrxCapLog @($script:HrxEdidVerified, $script:HrxBringUp)
  Test-HrxBringupLog 'SMOKE' $log
  Test-HrxFivevPath 'SMOKE' $r $log
  if ($ready) { Test-HrxFirstLock 'SMOKE' }
}

function Invoke-HrxPlug {
  $period = 250
  # 分步做法：开始前删掉上一次留下的停止文件，免得窗口一开就结束。
  if ($StopFile -and (Test-Path -LiteralPath $StopFile)) { Remove-Item -LiteralPath $StopFile -Force }
  $first = Read-HrxReady
  Assert-HrxReadable $first
  Add-HrxPass
  Say ('PLUG window {0} s, a reading every {1} ms, budget {2} ms; start: {3}' -f $WindowSec, $period, $script:HrxBudgetMs, (Format-HrxClip $first.Verdict.Text 160))
  if ($StopFile) { Say "PLUG staged: the window ends at the first reading after $StopFile appears (at most $WindowSec s)" }
  $samples = [Collections.Generic.List[object]]::new()
  $samples.Add([pscustomobject]@{ T = 0; Line = $first.First; Code = $first.Code })
  $prev = $first.First
  $last = $first
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $next = [long]$period
  $end = [long]$WindowSec * 1000
  while ($sw.ElapsedMilliseconds -lt $end) {
    $wait = $next - $sw.ElapsedMilliseconds
    if ($wait -gt 0) { Start-Sleep -Milliseconds $wait }
    # 读一次比周期还长时不补读，下一次从当前时刻再隔一个周期。
    $next = [math]::Max($next + $period, $sw.ElapsedMilliseconds + 1)
    $t = $sw.ElapsedMilliseconds
    $r = Read-HrxReady
    $last = $r
    $samples.Add([pscustomobject]@{ T = $t; Line = $r.First; Code = $r.Code })
    if (-not (Test-HrxVerdictSame $prev $r.First)) {
      Say ('EVENT +{0} {1}' -f ($t / 1000.0).ToString('F1', $script:HrxInv), (Format-HrxClip $r.Verdict.Text 120))
      $prev = $r.First
    }
    if ($StopFile -and (Test-Path -LiteralPath $StopFile)) {
      Say ('PLUG stop file seen at +{0} s, the window ends' -f ($t / 1000.0).ToString('F1', $script:HrxInv))
      Remove-Item -LiteralPath $StopFile -Force -ErrorAction SilentlyContinue
      break
    }
  }
  $m = Measure-HrxPlug $samples.ToArray()
  if ($m.Events.Count -eq 0) { Say 'PLUG no change in the window' }
  Say (Format-HrxPlugSummary $m)
  if ($StopFile) {
    $act = Measure-HrxPlugActions $samples.ToArray()
    Say ('PLUG actions: unplugged {0}, timing changes {1}' -f $act.Unplugged, $act.TimingChanges)
    if ($act.Unplugged -eq 0) {
      Add-HrxIssue (New-HrxStop 'plug' 'the staged window saw no unplug (no reading without a source), so the hot plug was not exercised' 'run the staged plug again and unplug the HDMI cable when asked' @{
          Kind = 'ENV'; Obj = 'plug'; Field = 'unplugged'; Want = '>=1'; Got = '0'
        })
    } else { Add-HrxPass }
  }
  if ($m.Slower -gt 0) {
    Add-HrxIssue (New-HrxStop 'plug' "$($m.Slower) change(s) took longer than $($script:HrxBudgetMs) ms (max $($m.MaxMs) ms)" "read the EVENT lines above and $LogFile around them" @{ Obj = 'plug'; Field = 'change_ms'; Want = "<=$($script:HrxBudgetMs)"; Got = "$($m.MaxMs)"; Basis = 'maintainer_ready_budget_3000ms' })
  } else { Add-HrxPass }
  # 窗口结束时不就绪：按最后一份读数的代码分类（拔着线判 INVALID，信号超出能力判 SKIP）。
  if ($m.StillNotReady) {
    Show-HrxReady $last -NoPerf
    Assert-HrxReadable $last
    [void](Resolve-HrxReady 'plug' $last -Fatal)
  }
  Add-HrxPass
}

# 把 Get-HrxReplugChecks 的一组项写进结果：PASS 计一次通过；SKIP 写成 "source ignored <字段>"
# （信号源没跟随，不判驱动缺陷）；ERR 写成驱动的项（信号源跟随了而驱动没跟上）。
function Add-HrxReplugItems([string]$Step, $Items, [string]$Action) {
  foreach ($i in @($Items)) {
    if ($i.Ok) { Add-HrxPass; continue }
    $why = $i.Why
    if ($i.Kind -eq 'SKIP') { $why = "source ignored $($i.Field): $($i.Why)" }
    $b = $(if ($null -ne $i.PSObject.Properties['Basis'] -and -not [string]::IsNullOrEmpty($i.Basis)) { $i.Basis } else { '' })
    Add-HrxIssue (New-HrxStop $Step $why $Action @{
        Kind = $i.Kind; Obj = 'replug'; Field = $i.Field; Want = $i.Want; Got = $i.Got; Basis = $b
      })
  }
}

# replug：一次 HPD 脉冲（HRX-CAP-CTRL:replug、普查 H7）。前提是驱动就绪（有信号源）。有 ffmpeg 时
# 先起一次约 12 秒的采集，脉冲落在采集中；之后按 REPLUG 的读数判置位到就绪 3000 ms、代号前进，
# 并看驱动日志在采集期间有没有 pin: generation 的动作行（黑帧在采集期间持续交出，ffmpeg 退出 0）。
function Invoke-HrxReplug {
  $r = Wait-HrxReady { param($x) $x.Ok }
  Show-HrxReady $r
  Assert-HrxReadable $r
  $cls = Resolve-HrxReady 'replug' $r
  if ($cls.Kind -ne 'PASS') { return }
  $sig = Get-HrxLocked
  Add-HrxPass
  $genBefore = [long]$r.Verdict.Generation
  $logOffset = $(if (Test-Path -LiteralPath $LogFile) { (Get-Item -LiteralPath $LogFile).Length } else { 0 })
  $capture = $null
  if (Test-Path -LiteralPath $Ffmpeg) {
    Assert-HrxNoCapture 'replug'
    $size = '{0}x{1}' -f $sig.Width, $sig.Height
    $fps = Get-HrxRoundFps $sig.RateNum $sig.RateDen
    $capture = Start-HrxExe $Ffmpeg @('-hide_banner', '-nostats', '-loglevel', 'error', '-f', 'dshow', '-rtbufsize', '256M',
      '-video_size', $size, '-framerate', "$fps", '-pixel_format', 'nv12', '-i', "video=$($script:HrxVideoDevice)",
      '-t', '12', '-f', 'null', '-')
    Say "REPLUG capture: NV12 $size at $fps fps for 12 s; the pulse runs 1 s after the start"
    Start-Sleep -Milliseconds 1000
  } else {
    Say "REPLUG capture: not started ($Ffmpeg not found); only the pulse and its readings are judged"
  }
  $out = Invoke-HrxDiag @('replug', '200', '0')
  foreach ($l in @($out.Lines)) {
    if ($l -match '^(REPLUG|  result) ') { Say $l }
  }
  $rp = ConvertFrom-HrxReplug $out.Lines
  $rpChecks = @(Get-HrxReplugChecks $rp $genBefore)
  Add-HrxReplugItems 'replug' $rpChecks 'keep the source connected and run hrx-check -Mode replug again'
  $rpIgnored = (@($rpChecks | Where-Object { $_.Kind -eq 'SKIP' }).Count -gt 0)
  if ($null -ne $capture) {
    $done = Wait-HrxExe $capture 20000
    Say ('REPLUG capture exit {0}{1}' -f $done.Code, $(if ($done.TimedOut) { ' (did not finish in time)' } else { '' }))
    if ($done.Code -ne 0 -or $done.TimedOut) {
      Add-HrxIssue (New-HrxStop 'replug-capture' 'the capture did not keep delivering frames across the pulse' `
        'read the ffmpeg lines and the driver pin: lines' @{ Obj = 'replug'; Field = 'capture'; Want = 'exit 0'; Got = $(if ($done.TimedOut) { 'timeout' } else { "exit $($done.Code)" }) })
    } else { Add-HrxPass }
    $seg = Read-HrxLogFile $LogFile $logOffset
    $lines = $(if ($null -ne $seg) { @($seg.Lines) } else { @() })
    $genLine = @($lines | Where-Object { $_ -match 'pin: generation \d+ -> \d+' } | Select-Object -Last 1)
    if ($genLine.Count) {
      Say "REPLUG log: $($genLine[0])"
      Add-HrxPass
    } elseif ($rpIgnored) {
      Say 'REPLUG log: no "pin: generation N -> M" line (source ignored HPD)'
    } else {
      Add-HrxIssue (New-HrxStop 'replug-log' 'no "pin: generation N -> M" line while the capture ran' "read $LogFile around the pulse" @{
          Obj = 'replug'; Field = 'pin_generation'; Want = 'present'; Got = 'absent'
        })
    }
  }
  Say ('STAT hrx-check case=replug sequence={0} generation={1} assert_ms={2} ready_ms={3} lost_ms={4} relock_ms={5} capture={6}' -f `
    $rp.Sequence, $rp.Generation, $rp.AssertMs, $rp.ReadyMs, $rp.LostMs, $rp.RelockMs, $(if ($null -ne $capture) { 'on' } else { 'off' }))
}

# 源侧证据（`hrxdiag signal` 的摘要与 source info 一行）：源声明的 VIC、AVI 的 Y（0 = RGB）、
# 音频 InfoFrame 的状态与采样率。驱动自己的结论另从 ready 读；两者分开，才能分清"源没换"与
# "源换了而驱动没跟上"。
function Get-HrxMatrixSource([string[]]$Lines) {
  $o = [ordered]@{
    SourceOk = $false; Locked = $false; Width = 0; Height = 0; Color = ''; Bus = ''
    Vic = -1; AviY = -1; AviAbsent = $false; AudioHz = 0; AudioAbsent = $false; AudioKind = ''
  }
  $sourceInfo = $false
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    if ($l -match '^\s*source info\s*:') { $sourceInfo = $true }
    $m = [regex]::Match($l, '^\s*signal: (?:LOCKED )?(?<w>\d+)x(?<h>\d+)[pi] .* (?:RGB|4:2:2|4:4:4|4:2:0) .* (?<bus>HDMI|DVI)')
    if ($m.Success) {
      $o.Locked = $true; $o.Width = [int]$m.Groups['w'].Value; $o.Height = [int]$m.Groups['h'].Value
      $o.Bus = $m.Groups['bus'].Value
      $o.Color = $(if ($l -match '(\d+x\d+[pi]\s+\d+\.\d\d Hz\s+)(?<c>RGB|4:2:2|4:4:4|4:2:0)') { $Matches['c'] } else { '' })
    }
    $m = [regex]::Match($l, 'AVI (?<st>absent|ok|not decoded|BAD CHECKSUM)')
    if ($m.Success) {
      if ($m.Groups['st'].Value -ceq 'absent') { $o.AviAbsent = $true }
      $x = [regex]::Match($l, 'AVI .*?; Y (?<y>\d+) C (?<c>\d+) EC (?<ec>\d+) Q (?<q>\d+) VIC (?<vic>\d+)')
      if ($x.Success) { $o.AviY = [int]$x.Groups['y'].Value; $o.Vic = [int]$x.Groups['vic'].Value }
    }
    $m = [regex]::Match($l, 'audio IF (?<st>absent|ok|not decoded|BAD CHECKSUM)')
    if ($m.Success) {
      $o.AudioKind = $m.Groups['st'].Value
      if ($m.Groups['st'].Value -ceq 'absent') { $o.AudioAbsent = $true }
      $x = [regex]::Match($l, 'audio IF .*? (?<hz>\d+) Hz')
      if ($x.Success) { $o.AudioHz = [int]$x.Groups['hz'].Value }
    }
  }
  # 没有 `source info : AVI …` 行、或 VIC/AVI Y/色度/总线都读不到时 SourceOk 为假：
  # 调用方据此判 SKIP（unreadable），不能因为驱动结论恰好是目标态而假 PASS。
  $o.SourceOk = ($sourceInfo -and ($o.Vic -ge 0 -or $o.AviY -ge 0 -or $o.Color -ne '' -or $o.Bus -ne ''))
  [pscustomobject]$o
}

# edid-matrix：逐个写入 v1～v3（HRX-CAP-CTRL:edid-matrix、普查 H7）。每个变体同时看 before 与
# after：源侧证据（`hrxdiag signal` 的 source info）说明源是否换了；驱动结论（ready）说明驱动
# 是否跟上。源已处于目标态（不可观测）判 SKIP；源仍没换判 SKIP 并写 source ignored <项>；
# 源换了而驱动没跟上判 FAIL（ERR）。v4（SAD 44.1 kHz）与 v5（QS=0）从本片移出，留到录音切片；
# 结束时写回缺省 EDID 并核对回到原时序。
function Invoke-HrxEdidMatrix {
  $first = Wait-HrxReady { param($x) $x.Ok }
  Show-HrxReady $first
  Assert-HrxReadable $first
  $cls = Resolve-HrxReady 'edid-matrix' $first
  if ($cls.Kind -ne 'PASS') { return }
  $base = $first.Verdict
  $genBefore = [long]$base.Generation
  Say ('EDID-MATRIX start: {0} (generation {1})' -f (Format-HrxClip $base.Text 160), $genBefore)
  foreach ($v in 1..3) {
    $before = Read-HrxReady
    Assert-HrxReadable $before
    $beforeSrc = Get-HrxMatrixSource (Invoke-HrxDiag @('signal')).Lines
    $vname = @('default profile', '720p', 'no YCbCr', 'no CTA (DVI, no audio)', 'SAD 44.1 kHz only', 'QS 0')[$v]
    Say ('EDID-MATRIX variant {0} ({1}): {2}' -f $v, $vname, (Format-HrxClip $before.Verdict.Text 120))
    $out = Invoke-HrxDiag @('replug', '200', "$v")
    foreach ($l in @($out.Lines)) { if ($l -match '^REPLUG ') { Say $l } }
    $rp = ConvertFrom-HrxReplug $out.Lines
    $beforeGen = [long]$before.Verdict.Generation
    $checks = @(Get-HrxReplugChecks $rp $beforeGen)
    $bad = @($checks | Where-Object { -not $_.Ok })
    Add-HrxReplugItems 'edid-matrix' $checks 'keep the source connected; the source may ignore this EDID variant'
    if ($bad.Count -gt 0) {
      # 已按 ERR/SKIP 记下：驱动没跟上或信号源不接受这次脉冲，继续下一变体。
      continue
    }
    $after = Read-HrxReady
    Assert-HrxReadable $after
    $afterSrc = Get-HrxMatrixSource (Invoke-HrxDiag @('signal')).Lines
    $afterText = $after.Verdict.Signal
    $why = ''
    $ok = $false
    $driverLag = $false
    switch ($v) {
      1 {
        $after720 = ($after.Verdict.Width -eq 1280 -and $after.Verdict.Height -eq 720)
        $sourceKnown = ($afterSrc.SourceOk -and ($afterSrc.Vic -ge 0 -or
          ($afterSrc.Width -gt 0 -and $afterSrc.Height -gt 0)))
        if (-not $sourceKnown) {
          $why = 'source ignored unreadable (no source info VIC or width/height; cannot tell whether the source followed)'
        } else {
          $source720 = ($afterSrc.Vic -eq 4 -or
            ($afterSrc.Width -eq 1280 -and $afterSrc.Height -eq 720))
          if ($beforeSrc.SourceOk -and $beforeSrc.Vic -eq 4 -and -not $after720) {
            $driverLag = $true; $why = 'source was already 720p but the driver still reports the old timing'
          } elseif ($after720 -and $source720) {
            $ok = $true
          } elseif ($source720) {
            $driverLag = $true; $why = 'source switched to 720p but the driver did not follow'
          } else { $why = 'preferred timing (1280x720p)' }
        }
      }
      2 {
        $beforeRgb = ($beforeSrc.SourceOk -and $beforeSrc.AviY -eq 0)
        $afterKnown = ($afterSrc.SourceOk -and $afterSrc.AviY -ge 0)
        $driverYcbcr = ($after.Verdict.Signal -match '4:4:4|4:2:2')
        if ($beforeRgb) { $why = 'already/no YCbCr declared (source already RGB; not observable)' }
        elseif (-not $afterKnown) {
          $why = 'source ignored unreadable (no source info AVI Y; cannot tell whether the source replaced YCbCr with RGB)'
        } elseif ($afterSrc.AviY -eq 0) {
          if ($driverYcbcr) {
            $driverLag = $true; $why = 'source switched to RGB but the driver still reports YCbCr'
          } else { $ok = $true }
        } else { $why = 'YCbCr declaration removed' }
      }
      default {
        # v3 只认源侧总线为 DVI（不把音频 absent/kind none 当作 DVI）。
        $beforeDvi = ($beforeSrc.SourceOk -and $beforeSrc.Bus -ceq 'DVI')
        $afterDvi = ($afterSrc.SourceOk -and $afterSrc.Bus -ceq 'DVI')
        $driverDvi = ($after.Verdict.Bus -ceq 'DVI' -or $after.Verdict.AudioKind -eq 'dvi' -or $after.Verdict.AudioKind -eq 'none')
        if ($beforeDvi) { $why = 'already DVI (not observable)' }
        elseif (-not $afterSrc.SourceOk -or ($afterSrc.Bus -cne 'DVI' -and $afterSrc.Bus -cne 'HDMI')) {
          $why = 'source ignored unreadable (no source info DVI/HDMI bus; cannot tell whether the source followed)'
        } elseif ($afterDvi) {
          if ($driverDvi -and $after.Verdict.Bus -ceq 'DVI') { $ok = $true }
          else {
            $driverLag = $true; $why = 'source switched to DVI but the driver still reports HDMI/audio'
          }
        } else { $why = 'CTA extension removed (expect DVI, no audio)' }
      }
    }
    if ($ok) { Add-HrxPass; Say ('EDID-MATRIX variant {0}: source followed -> {1}' -f $v, (Format-HrxClip $afterText 120)) }
    elseif ($driverLag) {
      Say ('EDID-MATRIX variant {0}: the source changed but the driver did not follow ({1}); now {2}' -f $v, $why, (Format-HrxClip $afterText 120))
      Add-HrxIssue (New-HrxStop 'edid-matrix' "the source changed but the driver did not follow: $why" 'read the driver log around the replug and hrxdiag signal; the source changed its output but the driver kept its old timing/format' @{
          Obj = 'edid-matrix'; Field = 'driver_follow'; Want = $vname; Got = (Format-HrxClip $afterText 80)
        })
    } else {
      Say ('EDID-MATRIX variant {0}: source did not follow ({1}); now {2}' -f $v, $why, (Format-HrxClip $afterText 120))
      Add-HrxIssue (New-HrxStop 'edid-matrix' "source ignored $($vname): $why" 'the source does not renegotiate from this EDID; this is not a driver defect' @{
          Kind = 'SKIP'; Obj = 'edid-matrix'; Field = 'source_follow'; Want = $vname; Got = (Format-HrxClip $afterText 80)
        })
    }
  }
  foreach ($v in 4..5) {
    $vname = @('default profile', '720p', 'no YCbCr', 'no CTA (DVI, no audio)', 'SAD 44.1 kHz only', 'QS 0')[$v]
    $why = $(if ($v -eq 4) { 'audio variant is judged in the recording slice' } else { 'QS 0 is not observable; audio variant is judged in the recording slice' })
    Say ('EDID-MATRIX variant {0} ({1}): {2}' -f $v, $vname, $why)
    Add-HrxIssue (New-HrxStop 'edid-matrix' "audio variant is judged in the recording slice: $vname" 'run the HRX-CAP-AUD recording slice; SAD 44.1 kHz and QS 0 are not observable in the signal description alone' @{
        Kind = 'SKIP'; Obj = 'edid-matrix'; Field = 'audio_variant'; Want = 'recording slice'; Got = $vname
      })
  }
  # 恢复缺省 EDID（变体 0 = EdidProfile）并核对回到原时序；信号源不回来时按 SKIP 记。
  $out = Invoke-HrxDiag @('replug', '200', '0')
  foreach ($l in @($out.Lines)) { if ($l -match '^REPLUG ') { Say $l } }
  $rp = ConvertFrom-HrxReplug $out.Lines
  Add-HrxReplugItems 'edid-matrix' (Get-HrxReplugChecks $rp $genBefore) 'keep the source connected and run hrx-check -Mode edid-matrix again'
  $back = Wait-HrxReady { param($x) $x.Ok }
  Show-HrxReady $back
  if ($back.Ok -and (Test-HrxVerdictSame $base.Signal $back.Verdict.Signal)) {
    Add-HrxPass
    Say ('EDID-MATRIX restored: {0}' -f (Format-HrxClip $back.Verdict.Signal 120))
  } elseif ($back.Ok) {
    Add-HrxIssue (New-HrxStop 'edid-matrix' "the timing did not return after the default EDID was written ($($back.Verdict.Signal))" `
      'read the driver log around the last replug; the source may not re-read EDID' @{
        Obj = 'edid-matrix'; Field = 'restored'; Want = (Format-HrxClip $base.Signal 80); Got = (Format-HrxClip $back.Verdict.Signal 80)
      })
  } else {
    Add-HrxIssue (New-HrxStop 'edid-matrix' 'the driver is not ready after the default EDID was written' `
      'keep the source connected and run hrx-check -Mode edid-matrix again' @{ Kind = 'SKIP'; Obj = 'edid-matrix'; Field = 'restored'; Want = 'ready'; Got = "code $($back.Code)" })
  }
  Say ('STAT hrx-check case=edid-matrix variants=5 readycode={0}' -f $back.Code)
}

# 驱动报给 ffmpeg 的子类型：跑一次 -list_options（不改设备、不开始采集），10 秒内结束。读不出时返回空数组，
# 由调用方记一行照常采集；ffmpeg 本身缺失在 perf 的开头已判 INVALID。
function Get-HrxFmtCapability([string]$Exe) {
  $run = Start-HrxExe $Exe @('-hide_banner', '-list_options', 'true', '-f', 'dshow', '-i', "video=$($script:HrxVideoDevice)")
  $done = Wait-HrxExe $run 10000
  ConvertFrom-HrxFmtList $done.Lines
}

# frame：画面由程序判（HRX-CAP-FDMA:frame）。前提是锁定且受支持、没有应用在采集；调 hrxdiag frame compare
# （模式 2）导出两块原始帧与第一块的 NV12/YUY2/RGB32 三份转换，按读数判毒值残留、两帧新鲜、覆盖率、行距与
# 打包、越界、网格哈希与逐字节对照；两次导出之间的网格哈希变化次数只记 STAT（静态为 0，不设门槛）。
function Invoke-HrxFrame {
  $r = Wait-HrxReady { param($x) $x.Ok }
  Show-HrxReady $r
  Assert-HrxReadable $r
  $cls = Resolve-HrxReady 'frame' $r
  if ($cls.Kind -ne 'PASS') { return }
  Assert-HrxNoCapture 'frame'
  $out = Invoke-HrxDiag @('frame', 'compare')
  $hash = $null
  foreach ($l in $out.Lines) {
    if ($l -match '^STAT hrxdiag ') { Say ($l -replace '^STAT hrxdiag', 'STAT hrx-check') }
    elseif ($l -match '^FRAME ') { Say $l }
    if ($l -match 'grid=0x(?<h>[0-9A-F]{8})') { $hash = $Matches['h'] }
  }
  if ($out.Code -eq 1) {
    $first = @($out.Lines | Where-Object { $_ -match '^ERR hrxdiag ' })[0]
    $m = [regex]::Match("$first", 'obj=(?<o>\S+) field=(?<f>\S+) want=(?<w>\S+) got=(?<g>\S+)')
    Add-HrxIssue (New-HrxStop 'frame' "frame compare found a mismatch ($first)" `
      'read the FRAME lines above and C:\rock5t\hdmirx\frames\ (frame-<seq>.bin and the -nv12/-yuy2/-rgb32 files)' @{
        Obj = $(if ($m.Success) { $m.Groups['o'].Value } else { 'convert' })
        Field = $(if ($m.Success) { $m.Groups['f'].Value } else { 'bytes' })
        Want = $(if ($m.Success) { $m.Groups['w'].Value } else { '0' })
        Got = $(if ($m.Success) { $m.Groups['g'].Value } else { 'mismatch' })
      })
    return
  }
  if ($out.Code -eq 3) {
    $first = @($out.Lines | Where-Object { $_ -match '^SKIP hrxdiag ' })[0]
    Add-HrxIssue (New-HrxStop 'frame' "frame compare skipped ($first)" `
      'the source did not give two still frames, is not BGR24 or the driver could not export the three conversions; read the SKIP line' @{
        Kind = 'SKIP'; Obj = 'frame'; Field = 'compare'; Want = 'still'; Got = 'skipped'
      })
    return
  }
  if ($out.Code -eq 2) {
    Add-HrxIssue (New-HrxStop 'frame' 'no frame exported: the signal is not locked or not supported' `
      'connect a source within the capture limits and run again' @{ Kind = 'ENV'; Obj = 'frame'; Field = 'lock'; Want = 'locked'; Got = 'not locked' })
    return
  }
  # 噪声画面只记录、不判驱动缺陷：row_diff 大于 20.0（或覆盖率为 0）时写一行 STAT；HDCP 活跃时另写一行 SKIP
  # 说明加密画面不判驱动缺陷。之后继续按通过路径判。
  $stat = @($out.Lines | Where-Object { $_ -match '^STAT hrxdiag case=frame coverage=' })
  $rdm = $(if ($stat.Count -gt 0) { [regex]::Match($stat[0], 'row_diff=(?<d>\d+)') } else { $null })
  $covm = $(if ($stat.Count -gt 0) { [regex]::Match($stat[0], 'coverage=(?<c>\d+)') } else { $null })
  $rd = $(if ($null -ne $rdm -and $rdm.Success) { [int]$rdm.Groups['d'].Value } else { -1 })
  $cov = $(if ($null -ne $covm -and $covm.Success) { [int]$covm.Groups['c'].Value } else { -1 })
  $rom = $(if ($stat.Count -gt 0) { [regex]::Match($stat[0], 'row_offset=(?<o>\d+)') } else { $null })
  $ro = $(if ($null -ne $rom -and $rom.Success) { [int]$rom.Groups['o'].Value } else { -1 })
  # 画面读数只记录：覆盖率与行差受黑边、压缩噪声影响，不作门槛。全黑/无内容（coverage=0 且 row_diff=0）
  # 写一行 SKIP；行没写由毒值残留的 ERR 证明；行偏移非 0 才是行距/打包错了，判 ERR。
  if ($cov -eq 0 -and $rd -eq 0) {
    Add-HrxIssue (New-HrxStop 'frame' 'the picture is black (coverage=0, row_diff=0)' `
      'read the FRAME picture line and the source output; the source may be off or the cable disconnected' @{
        Kind = 'SKIP'; Obj = 'frame'; Field = 'picture'; Want = 'content'; Got = 'black'; Basis = 'frame-a'
      })
    return
  }
  if ($ro -ne 0) {
    Add-HrxIssue (New-HrxStop 'frame' ("the row offset is $ro, want 0") `
      'read the FRAME picture line; the stride and packing are wrong (board frame-a: 1558 at offset 0, 6564 at 64)' @{
        Obj = 'frame'; Field = 'row_offset'; Want = '0'; Got = $ro; Basis = 'frame-a:row_diff 1558 at 0, 6564 at 64'
      })
    return
  }
  if (($rd -gt 20000) -or ($cov -eq 0)) {
    $hdcp = 0
    $hm = [regex]::Match((@((Invoke-HrxDiag @('signal')).Lines) -join "`n"), 'signalcode .*hdcp14=(?<h>\d+)')
    if ($hm.Success) { $hdcp = [int]$hm.Groups['h'].Value }
    Say ('STAT hrx-check case=frame picture=noise row_diff={0} coverage={1} hdcp14={2}' -f $rd, $cov, $hdcp)
    if ($hdcp -ne 0) {
      Add-HrxIssue (New-HrxStop 'frame' ("the picture is encrypted (HDCP 1.4 $hdcp); the encrypted picture is not a driver defect") `
        'read the FRAME picture line and the signal source info; use a source that is not HDCP-protected to judge the driver' @{
          Kind = 'SKIP'; Obj = 'frame'; Field = 'picture'; Want = 'coherent'; Got = 'encrypted'; Basis = 'registers.md:HDCP14_STATUS'
        })
      return
    }
  }
  Add-HrxPass
  # 1 秒钟后再导一次，比较 16×9 网格哈希的变化次数（静态为 0；只记录，不设门槛）。
  Start-Sleep -Milliseconds 1000
  $out2 = Invoke-HrxDiag @('frame', 'compare')
  $hash2 = $null
  foreach ($l in $out2.Lines) { if ($l -match 'grid=0x(?<h>[0-9A-F]{8})') { $hash2 = $Matches['h'] } }
  $changes = 'absent'
  if ($out2.Code -eq 0) {
    $changes = $(if ($null -ne $hash -and $null -ne $hash2 -and $hash -ceq $hash2) { 0 } else { 1 })
  }
  Say ('STAT hrx-check case=frame grid_changes={0} first=0x{1} second=0x{2}' -f $changes,
    $(if ($hash) { $hash } else { 'absent' }), $(if ($hash2) { $hash2 } else { 'absent' }))
  Add-HrxPass
}

function Invoke-HrxPerf {
  $fmts = @($Fmt | ForEach-Object { "$_".Split(',') } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  foreach ($f in $fmts) {
    if ($script:HrxFmtNames -cnotcontains $f) { Stop-Hrx 'usage' "format '$f' is not one of $($script:HrxFmtNames -join ', ')" 'pass -Fmt with names from that list' @{ Obj = 'usage'; Field = 'fmt'; Want = ($script:HrxFmtNames -join '|'); Got = $f } }
  }
  if (-not (Test-Path -LiteralPath $Ffmpeg)) { Stop-Hrx 'ffmpeg' "$Ffmpeg not found" 'copy ffmpeg.exe to C:\rock5t\tools or pass -Ffmpeg' @{ Kind = 'ENV'; Obj = 'ffmpeg'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  $sig = Get-HrxLocked
  Assert-HrxNoCapture 'perf'
  # 格式能力：先问驱动支持哪些子类型（ffmpeg -list_options 从 DirectShow 枚举），驱动没报的 -Fmt 判 SKIP。
  # 读不出列表（旧版 ffmpeg 不认 -list_options）时只记录一行，照常采集；采集失败仍按 ffmpeg 的退出码判。
  $caps = @(Get-HrxFmtCapability $Ffmpeg)
  Say ('PERF formats from the driver: {0}' -f $(if ($caps.Count) { $caps -join ', ' } else { 'none (the list could not be read)' }))
  $fps = Get-HrxRoundFps $sig.RateNum $sig.RateDen
  $size = '{0}x{1}' -f $sig.Width, $sig.Height
  Say ('PERF capture {0} at {1} fps ({2} {3}/{4} Hz) for {5} s per format: {6}' -f `
      $size, $fps, $(if ($sig.Scan -ceq 'i') { 'delivered frame rate' } else { 'frame rate' }), $sig.RateNum, $sig.RateDen, $Sec, ($fmts -join ', '))
  foreach ($f in $fmts) {
    if ($caps.Count -gt 0 -and $caps -cnotcontains $f) {
      Say "PERF $f is not offered by the driver (it lists $($caps -join ', '))"
      Add-HrxIssue (New-HrxStop "perf-$f" "the driver does not offer $f (ffmpeg -list_options lists $($caps -join ', '))" 'set the source to a format the driver offers and run again' @{
          Kind = 'SKIP'; Obj = "perf-$f"; Field = 'pixel_format'; Want = $f; Got = 'absent'; Basis = 'ffmpeg:-list_options'; Ctx = @{ listed = ($caps -join ',') }
        })
      continue
    }
    # -rtbufsize：ffmpeg 一侧的实时缓冲缺省约 3 MB，小于一帧 1080p RGB32（约 8 MB），放大后不因它丢帧；丢帧只按驱动的计数判。
    $ffArgs = @('-hide_banner', '-nostats', '-loglevel', 'error', '-f', 'dshow', '-rtbufsize', '256M', '-video_size', $size,
      '-framerate', "$fps", '-pixel_format', $f, '-i', "video=$($script:HrxVideoDevice)", '-t', "$Sec", '-f', 'null', '-')
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $run = Start-HrxExe $Ffmpeg $ffArgs
    # 第一个"最近一秒"在第一个样本之后约 1 秒结算：从启动后 1.5 秒起每 250 ms 读一次，取第一份新的读数。
    Start-Sleep -Milliseconds 1500
    $perf = $null
    $line = ''
    while ($true) {
      $r = Read-HrxReady
      if ($r.Perf.Kind -eq 'reading' -and $r.Perf.AgeMs -le 1500) { $perf = $r.Perf; $line = $r.Second; break }
      if ($run.Process.HasExited -or $sw.ElapsedMilliseconds -gt ($Sec * 1000 + 10000)) { $line = $r.Second; break }
      Start-Sleep -Milliseconds 250
    }
    $done = Wait-HrxExe $run ($Sec * 1000 + 20000)
    if ($done.Code -ne 0 -or $done.TimedOut) {
      foreach ($l in @($done.Lines | Select-Object -Last 5)) { Say "PERF $f ffmpeg: $l" }
      $why = $(if ($done.TimedOut) { 'ffmpeg did not finish in time' } else { "ffmpeg exit $($done.Code)" })
      Add-HrxIssue (New-HrxStop "perf-$f" $why 'read the ffmpeg lines above; run the same ffmpeg command by hand' @{ Obj = "perf-$f"; Field = 'ffmpeg_exit'; Want = '0'; Got = $(if ($done.TimedOut) { 'timeout' } else { "$($done.Code)" }) })
      continue
    }
    if ($null -eq $perf) {
      Say "PERF $f no reading while ffmpeg ran (last: $line)"
      Add-HrxIssue (New-HrxStop "perf-$f" 'no perf reading while ffmpeg captured' 'read hrxdiag ready during a capture and the driver log pin: lines' @{ Obj = "perf-$f"; Field = 'reading'; Want = 'present'; Got = 'absent' })
      continue
    }
    Say ('PERF {0} fps {1} (locked {2}), input {3}, conversion max {4} us (frame {5} us), dropped {6}, fifo overflow {7}' -f `
        $f, (Format-HrxCenti $perf.Centi), (Format-HrxCenti (Get-HrxCenti $sig.RateNum $sig.RateDen)), $perf.Input, $perf.ConvMaxUs,
      (Get-HrxFrameUs $sig.RateNum $sig.RateDen), $perf.Dropped, $perf.FifoOverflow)
    foreach ($c in (Get-HrxPerfChecks $perf $sig.RateNum $sig.RateDen)) {
      if ($c.Ok) { Add-HrxPass; continue }
      Add-HrxIssue (New-HrxStop "perf-$f" $c.Why "read $LogFile lines pin: stop summary and pin: stop rate" @{ Obj = "perf-$f"; Field = $c.Field; Want = $c.Want; Got = $c.Got; Basis = $c.Basis })
    }
  }
}

function Find-HrxEdge {
  if ($Edge) { return $Edge }
  foreach ($p in 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe', 'C:\Program Files\Microsoft\Edge\Application\msedge.exe') {
    if (Test-Path -LiteralPath $p) { return $p }
  }
  ''
}

# 本次启动的 Edge 进程。msedge.exe 是启动器：开新的用户数据目录时它拉起浏览器进程后自己退出，浏览器进程与它的子进程
# 不在启动器的进程树里，对启动器关窗、结束进程树都碰不到它们。开发板实测：启动 8 秒后启动器已退出、关窗返回 False，
# 17 个 msedge 进程（浏览器 1、渲染 9、工具 5，其中有 video_capture 服务）的命令行都带本次的用户数据目录，采集引脚
# 在脚本结束后又开了约 56 秒；结束这 17 个进程后引脚当即停止。
# 纯函数：从进程列表（每项有 ProcessId 与 CommandLine）里挑出命令行含本次用户数据目录（带随机 GUID，不会撞上别的
# Edge）的进程，浏览器进程（命令行没有 --type=）排在最前。
function Select-HrxEdgeProcess {
  param([object[]]$Processes, [string]$UserData)
  # 返回的数组经管道展开，调用方用 @() 收回（空时得到空数组）。
  if (-not $UserData) { return }
  $ours = @($Processes | Where-Object { $null -ne $_ -and "$($_.CommandLine)".IndexOf($UserData, [StringComparison]::OrdinalIgnoreCase) -ge 0 })
  @($ours | Where-Object { "$($_.CommandLine)" -notmatch '--type=' }) + @($ours | Where-Object { "$($_.CommandLine)" -match '--type=' })
}

function Get-HrxEdgeProcess([string]$UserData) {
  Select-HrxEdgeProcess @(Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" -ErrorAction SilentlyContinue) $UserData
}

# 本次 Edge 测试页的窗口标题：按本次用户数据目录找浏览器进程，收集各进程的主窗口标题，先只认这些进程的窗口，
# 找不到再按前缀在全部窗口里找一次（窗口可能挂在别的子进程上）。没有窗口或标题还没写时为 $null。
function Get-HrxEdgeTitle([string]$UserData) {
  $pids = @(Get-HrxEdgeProcess $UserData | ForEach-Object { [int]$_.ProcessId })
  $windows = @(Get-Process -ErrorAction SilentlyContinue |
    Where-Object { "$($_.MainWindowTitle)" } |
    ForEach-Object { [pscustomobject]@{ ProcessId = $_.Id; Title = $_.MainWindowTitle } })
  $title = Select-HrxEdgeTitle $windows $script:HrxEdgeTitlePrefix $pids
  if ($title) { return $title }
  $title = Select-HrxEdgeTitle $windows $script:HrxEdgeTitlePrefix @()
  if ($title) { $title } else { $null }
}

# 启动本次的 Edge 进程（单测换成替身，不真的开浏览器）。
function Start-HrxEdgeProcess([Diagnostics.ProcessStartInfo]$Info) { [Diagnostics.Process]::Start($Info) }

# 结束本次用户数据目录的全部 Edge 进程，返回结束了几个。
function Stop-HrxEdgeProcess([string]$UserData) {
  $n = 0
  foreach ($p in (Get-HrxEdgeProcess $UserData)) {
    try { Stop-Process -Id $p.ProcessId -Force -ErrorAction Stop; $n++ } catch { }
  }
  $n
}

function Invoke-HrxEdge {
  if ($Sec * 1000 -le $script:HrxEdgeFromMs) { Stop-Hrx 'usage' "-Sec $Sec leaves no reading after the first $($script:HrxEdgeFromMs / 1000) s" 'pass -Sec 6 or more' @{ Obj = 'usage'; Field = 'sec'; Want = ">$($script:HrxEdgeFromMs / 1000)"; Got = "$Sec" } }
  if ((Get-HrxSessionId) -eq 0) {
    Stop-Hrx 'session' 'edge runs in session 0, where Edge has no desktop' "run this step in the console session (Session = 'console')" @{ Obj = 'session'; Field = 'id'; Want = 'console'; Got = '0' }
  }
  $page = Get-HrxToolPath 'hrx-capture.html'
  if (-not (Test-Path -LiteralPath $page)) { Stop-Hrx 'edge' "$page not found" 'copy hrx-capture.html from tools\board next to this script' @{ Obj = 'hrx-capture.html'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  $exe = Find-HrxEdge
  if (-not $exe) { Stop-Hrx 'edge' 'msedge.exe not found under Program Files' 'install Microsoft Edge or pass -Edge' @{ Kind = 'ENV'; Obj = 'msedge.exe'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  Add-HrxPass
  $sig = Get-HrxLocked
  # 页面按锁定的宽高、扫描方式与交帧率打开（URL 参数，getUserMedia 的理想约束），不再要求信号源是 1920x1080p。
  # 浏览器协商出别的时序时按标题读数判 SKIP，不判 FAIL。
  $rate = Get-HrxDeliveredRate $sig.Num $sig.Den $sig.Scan
  $fpsText = Format-HrxCenti (Get-HrxCenti $rate.Num $rate.Den)
  Assert-HrxNoCapture 'edge'
  $userData = Join-Path $env:TEMP ('hrx-check-edge-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Force -Path $userData | Out-Null
  $url = ([Uri](Resolve-Path -LiteralPath $page).Path).AbsoluteUri +
    ('?width={0}&height={1}&scan={2}&fps={3}' -f $sig.Width, $sig.Height, $sig.Scan, $fpsText)
  # --no-first-run 与 --no-default-browser-check：新的用户数据目录第一次启动时不出欢迎页与"设为默认浏览器"的提示，
  # 免得盖住测试页。
  $psi = [Diagnostics.ProcessStartInfo]::new($exe)
  foreach ($a in "--user-data-dir=$userData", '--new-window', '--no-first-run', '--no-default-browser-check',
    '--use-fake-ui-for-media-stream', '--autoplay-policy=no-user-gesture-required', $url) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $proc = $null
  $titles = [Collections.Generic.List[object]]::new()
  $releasedMs = -1
  try {
    $proc = Start-HrxEdgeProcess $psi
    Say "EDGE started pid $($proc.Id): $url"
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $next = [long]500
    while ($sw.ElapsedMilliseconds -lt $Sec * 1000) {
      $wait = $next - $sw.ElapsedMilliseconds
      if ($wait -gt 0) { Start-Sleep -Milliseconds $wait }
      $next = [math]::Max($next + 500, $sw.ElapsedMilliseconds + 1)
      $t = $sw.ElapsedMilliseconds
      if ($t -lt $script:HrxEdgeFromMs) { continue }
      $title = Get-HrxEdgeTitle $userData
      if (-not $title) { Say ('EDGE +{0} no title yet' -f ($t / 1000.0).ToString('F1', $script:HrxInv)); continue }
      Say ('EDGE +{0} {1}' -f ($t / 1000.0).ToString('F1', $script:HrxInv), $title)
      $titles.Add((ConvertFrom-HrxEdgeTitle $title))
    }
    # 关掉这次启动的 Edge：按用户数据目录找到浏览器进程（启动器早已退出，见 Select-HrxEdgeProcess），先关它的窗口；
    # 3 秒后还有本次的进程就全部结束。期间每 250 ms 读 perf 行，变成 none 即释放。
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $edgeProcs = @(Get-HrxEdgeProcess $userData)
    $closeSent = $false
    if ($edgeProcs.Count -gt 0) {
      try { $closeSent = (Get-Process -Id $edgeProcs[0].ProcessId -ErrorAction Stop).CloseMainWindow() } catch { }
    }
    if (-not $closeSent -and -not $proc.HasExited) { $closeSent = $proc.CloseMainWindow() }
    Say "EDGE closing: $($edgeProcs.Count) process(es) with this run's user data directory, launcher exited $($proc.HasExited), window close sent $closeSent"
    $killed = $false
    while ($sw.ElapsedMilliseconds -le $script:HrxEdgeReleaseMs) {
      $r = Read-HrxReady
      if ($r.Perf.Kind -eq 'none') { $releasedMs = $sw.ElapsedMilliseconds; break }
      if (-not $killed -and $sw.ElapsedMilliseconds -ge $script:HrxEdgeCloseMs) {
        $left = @(Get-HrxEdgeProcess $userData)
        if ($left.Count -gt 0 -or -not $proc.HasExited) {
          Say "EDGE still running 3 s after the window close ($($left.Count) process(es)), ending them"
          if (-not $proc.HasExited) { try { $proc.Kill($true) } catch { } }
          [void](Stop-HrxEdgeProcess $userData)
        }
        $killed = $true
      }
      Start-Sleep -Milliseconds 250
    }
  } finally {
    if ($null -ne $proc -and -not $proc.HasExited) { try { $proc.Kill($true) } catch { } ; [void]$proc.WaitForExit(5000) }
    $leftover = Stop-HrxEdgeProcess $userData
    if ($leftover -gt 0) { Say "EDGE ended $leftover leftover process(es) with this run's user data directory" }
    Remove-Item -LiteralPath $userData -Recurse -Force -ErrorAction SilentlyContinue
  }
  # 读数：页面标题里每秒一行 Settings 与 Track delivered、Track total。只取带 Settings 的读数（页面已打开）；
  # Settings 取最后一次（打开两次后不再变），两条轨道帧率取有效读数的平均（measuring 与不支持 skipped）；
  # 一个带 Settings 的读数也没有，说明 Edge 没打开页面或没采集。
  $opened = @($titles | Where-Object { $_.Settings })
  if ($opened.Count -eq 0) {
    Stop-Hrx 'edge' "no page reading after the first $($script:HrxEdgeFromMs / 1000) s (Edge did not open hrx-capture.html)" 'look at the Edge page status line; check the camera permission and the device name ROCK 5T HDMI Input' @{ Obj = 'edge'; Field = 'reading'; Want = 'present'; Got = 'absent' }
  }
  $last = $opened[$opened.Count - 1]
  $delSum = [long]0; $delN = 0; $totSum = [long]0; $totN = 0; $discSum = [long]0
  foreach ($x in $opened) {
    if ($x.Delivered -ge 0) { $delSum += $x.Delivered; $delN++ }
    if ($x.Total -ge 0) { $totSum += $x.Total; $totN++; $discSum += $x.Discarded }
  }
  $delMean = $(if ($delN) { [long][math]::Floor(($delSum + [math]::Floor($delN / 2)) / $delN) } else { -1 })
  $totMean = $(if ($totN) { [long][math]::Floor(($totSum + [math]::Floor($totN / 2)) / $totN) } else { -1 })
  $titleText = '{0} Settings: {1}x{2} @ {3} | Track delivered: {4} | Track total: {5}, discarded {6}' -f $script:HrxEdgeTitlePrefix,
    $last.Width, $last.Height, $(if ($last.Centi -ge 0) { Format-HrxCenti $last.Centi } else { 'measuring' }),
    $(if ($delMean -ge 0) { "$delMean fps" } else { 'measuring' }), $(if ($totMean -ge 0) { "$totMean fps" } else { 'measuring' }), $discSum
  Say ('EDGE settings {0}x{1} @ {2} (locked {3}x{4}{5} @ {6} Hz)' -f $last.Width, $last.Height,
    $(if ($last.Centi -ge 0) { Format-HrxCenti $last.Centi } else { 'absent' }), $sig.Width, $sig.Height, $sig.Scan, $fpsText)
  Say ('EDGE fps {0} delivered, {1} total (want >= {2}% of the locked {3} Hz)' -f
    $(if ($delMean -ge 0) { "$delMean" } else { 'absent' }), $(if ($totMean -ge 0) { "$totMean" } else { 'absent' }),
    $script:HrxEdgeMinPct, $fpsText)
  foreach ($c in (Get-HrxEdgeChecks $titleText $sig.Width $sig.Height $sig.Scan $sig.Num $sig.Den)) {
    if ($c.Ok -eq $true) { Add-HrxPass; continue }
    $why = $(if ($null -eq $c.Ok) { "track stats are not available in this browser (the page reports $($c.Field) as measuring or not supported)" } else { $c.Why })
    Add-HrxIssue (New-HrxStop 'edge' $why "read the EDGE lines above and $LogFile lines pin: stop rate and pin: stop summary" @{
        Kind = $c.Kind; Obj = 'edge'; Field = $c.Field; Want = $c.Want; Got = $c.Got
      })
  }
  if ($releasedMs -ge 0) { Say "EDGE released after $releasedMs ms" } else { Say "EDGE not released within $($script:HrxEdgeReleaseMs) ms" }
  if ($releasedMs -lt 0) {
    Add-HrxIssue (New-HrxStop 'release' "the capture pin did not stop within $($script:HrxEdgeReleaseMs) ms after closing Edge" "read $LogFile after the last pin: line" @{ Obj = 'edge'; Field = 'release_ms'; Want = "<=$($script:HrxEdgeReleaseMs)"; Got = 'none' })
  } else { Add-HrxPass }
}

function Invoke-HrxAudio {
  $wasrec = Get-HrxToolPath 'wasrec-arm64.exe'
  if (-not (Test-Path -LiteralPath $wasrec)) { Stop-Hrx 'wasrec' "$wasrec not found" 'build it with tools\board\build-wasrec.ps1 and rebuild the driver package' @{ Obj = 'wasrec'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  # 录音之前：结论与 receiver 读数各一次。
  $r = Read-HrxReady
  Show-HrxReady $r -NoPerf
  Assert-HrxReadable $r
  [void](Resolve-HrxReady 'ready' $r -Fatal)
  Add-HrxPass
  # 音频一项的代码：readycode 的 audio；旧版 hrxdiag 没有这一行时按结论里音频一段的写法取。
  $ac = $r.AudioCode
  if ($r.CodeFrom -ne 'readycode') { $ac = switch ($r.Verdict.AudioKind) { 'rate' { 0 } 'dvi' { 1 } 'none' { 2 } 'notpcm' { 4 } default { -1 } } }
  $an = Get-HrxCodeName $ac $script:HrxAudioNames
  if ($ac -eq 4) {
    Stop-Hrx 'audio' "the audio info frame gives a compressed coding type, the EDID declares 2-channel LPCM only (audio $an)" 'set the source audio output to PCM (stereo) and run again' @{ Kind = 'SKIP'; Obj = 'audio'; Field = 'coding'; Want = 'PCM'; Got = 'compressed'; Basis = 'hrx_calc.h:HRX_READY_AUDIO_NOT_PCM' }
  }
  if ($ac -eq 1) {
    Stop-Hrx 'audio' "DVI mode: the signal carries no audio (audio $an)" 'set the source to HDMI output with audio' @{ Kind = 'SKIP'; Obj = 'audio'; Field = 'bus'; Want = 'HDMI'; Got = 'DVI'; Basis = 'hrx_calc.h:HRX_READY_AUDIO_DVI' }
  }
  if ($ac -eq 2) {
    Stop-Hrx 'audio' "no standard sample rate from the ACR packets: the source sends no audio (audio $an)" 'play sound on the source and run again' @{ Kind = 'SKIP'; Obj = 'audio'; Field = 'sample_rate'; Want = ($script:HrxAudioRates -join '|'); Got = 'none'; Basis = 'hrx_calc.h:HRX_READY_AUDIO_NONE' }
  }
  if ($ac -ne 0) { Stop-Hrx 'audio' "the verdict gives no audio code (audio $an)" 'run hrxdiag.ps1 ready by hand' @{ Obj = 'driver'; Field = 'audio'; Want = 'VALID(0)'; Got = $an } }
  Add-HrxPass
  # 接收控制器的音频读数（数值）：有效且采样率是标准值；其余读数只记录（STAT）。
  $ad = ConvertFrom-HrxAudioDiag (Invoke-HrxDiag @('audio')).Lines
  $fs = $ad.Rate
  Say ('AUDIO receiver: valid {0}, {1} Hz, N {2}, CTS {3}, fifo level {4}, overflow {5}, underflow {6}, resets {7}' -f `
      $(if ($null -eq $ad.Valid) { 'absent' } elseif ($ad.Valid) { 'yes' } else { 'no' }), $fs, $ad.AcrN, $ad.AcrCts, $ad.FifoLevel, $ad.Overflow, $ad.Underflow, $ad.Resets)
  if ($ad.Valid -ne $true -or $script:HrxAudioRates -notcontains $fs) {
    Stop-Hrx 'audio' "hrxdiag audio gives no valid standard sample rate (valid $($ad.Valid), $fs Hz)" 'play sound on the source and run again' @{ Kind = 'SKIP'; Obj = 'audio'; Field = 'sample_rate'; Want = ($script:HrxAudioRates -join '|'); Got = "$fs" }
  }
  Add-HrxPass
  # 录音前记下输入音频驱动日志的长度：之后只看这次录音期间的 stream: 行。
  $offset = [long]0
  if (Test-Path -LiteralPath $AudLogFile) { $offset = (Get-Item -LiteralPath $AudLogFile).Length }
  $wav = Join-Path $env:TEMP "hrx-check-$PID.wav"
  try {
    $done = Wait-HrxExe (Start-HrxExe $wasrec @('--name', $script:HrxAudioEndpoint, '--seconds', "$Sec", '--output', $wav)) ($Sec * 1000 + 20000)
  } finally {
    Remove-Item -LiteralPath $wav -Force -ErrorAction SilentlyContinue
  }
  foreach ($l in @($done.Lines | Where-Object { $_.StartsWith('second ') -or $_.StartsWith('recorded:') -or $_.StartsWith('STAT wasrec') })) { Say "WASREC $l" }
  if ($done.Code -ne 0 -or $done.TimedOut) {
    foreach ($l in @($done.Lines | Select-Object -Last 3)) { Say "WASREC $l" }
    Stop-Hrx 'wasrec' "wasrec exit $($done.Code)$(if ($done.TimedOut) { ' (timed out)' })" 'read the wasrec lines above' @{ Obj = 'wasrec'; Field = 'exit'; Want = '0'; Got = $(if ($done.TimedOut) { 'timeout' } else { "$($done.Code)" }) }
  }
  $rec = ConvertFrom-HrxWasrec $done.Lines
  $stats = ConvertFrom-HrxWasrecStats $done.Lines
  # 录音之后：结论与 receiver 读数各再一次，取 FIFO 计数与音频代号的增量。
  $r = Read-HrxReady
  Say $r.First
  $ad2 = ConvertFrom-HrxAudioDiag (Invoke-HrxDiag @('audio')).Lines
  $counts = Get-HrxAudioCounts $ad $ad2
  Say ('AUDIO counts after: overflow {0}, underflow {1}, resets {2}, audio generation {3}; increments {4}/{5}/{6}, audio generation {7}' -f `
      $ad2.Overflow, $ad2.Underflow, $ad2.Resets, $ad2.Generation, $counts.OverflowDelta, $counts.UnderflowDelta, $counts.ResetsDelta, $counts.GenerationDelta)
  # 录音期间输入音频驱动的流模式（日志由工作项落盘：最多等 2 秒）。
  $mode = ''
  $mline = ''
  $lw = [Diagnostics.Stopwatch]::StartNew()
  while ($true) {
    $f = Read-HrxLogFile $AudLogFile $offset
    if ($null -ne $f) {
      $mline = Get-HrxLogLast $f.Lines $script:HrxAudModeLine
      if ($mline) { $mode = $script:HrxAudModeLine.Match($mline).Groups['mode'].Value }
    }
    if ($mline -or $lw.ElapsedMilliseconds -ge 2000) { break }
    Start-Sleep -Milliseconds 200
  }
  Say "AUDIO stream: $(if ($mline) { $mline } else { "no stream: mode: line after offset $offset of $AudLogFile" })"
  # 电平报告来自录音流（recording）；没有更新时仍是锁定后的自检（probe），照样判。
  $log = Read-HrxDriverLog $AudLogFile $script:HrxAudEntry
  $lline = $(if ($null -ne $log) { Get-HrxLogLast $log.Lines $script:HrxLevelLine } else { '' })
  Say "AUDIO log: $(if ($lline) { $lline } else { 'no stream: level: line since the hdmirxaud load' })"
  $level = ConvertFrom-HrxLevel $r.Verdict.Text
  if (-not $level.From) { $level = ConvertFrom-HrxLevelLog $lline }
  $src = $(if ($level.From -eq 'ready') { "ready ($($level.Source), $($level.AgeMs) ms ago$(if ($level.Stale) { ', stale' }))" } elseif ($level.From) { 'the hdmirxaud log' } else { 'none' })
  Say ('AUDIO level from {0}: samples {1}, i2s7 nonzero {2} peak {3}, to ACX nonzero {4} peak {5}, flat {6}' -f $src, $level.Samples, $level.RingNonzero, $level.RingPeak, $level.AcxNonzero, $level.AcxPeak, $level.Flat)
  Say ('AUDIO {0} Hz, wasrec peak {1} dBFS, {2} second(s), {3} frame(s)' -f $fs, (Format-HrxDb $rec.PeakDb), $rec.Seconds, $rec.Frames)
  Say (('STAT hrx-check case=audio rate={0} acr_n={1} acr_cts={2} fifo_level={3} overflow={4} underflow={5} resets={6} generation={7}' -f `
      $fs, $ad.AcrN, $ad.AcrCts, $ad.FifoLevel, $ad.Overflow, $ad.Underflow, $ad.Resets, $ad.Generation) `
    + (' ovf_delta={0} unf_delta={1} resets_delta={2} audio_gen_delta={3} wasrec_frames={4} wasrec_want={5} disc_packets={6} zero_runs={7} repeat_blocks={8} clip={9} dc={10} lr_corr={11} stream={12} brackets={13}' -f `
      $counts.OverflowDelta, $counts.UnderflowDelta, $counts.ResetsDelta, $counts.GenerationDelta, $stats.Frames, $stats.Want, $stats.Discontinuity, $stats.ZeroRuns, $stats.RepeatBlocks, $stats.Clip, $(if ($stats.Dc) { $stats.Dc } else { 'absent' }), $(if ($stats.LrCorr) { $stats.LrCorr } else { 'absent' }), $(if ($mode) { $mode.Replace(' ', '_') } else { 'absent' }), $(if ($mline) { 1 } else { 0 })))
  $want = $(if ($fs -gt 0) { $fs * $Sec } else { [long]-1 })
  $stop = Get-HrxAudioVerdict $level $rec $counts $stats $want $fs
  if ($null -ne $stop) { throw $stop }
  Add-HrxPass
}

# pnputil 的一个动作：打印它的输出与用时，返回 Ms（用时）与 Stop（退出码不为 0 时的不通过项，为 0 时为 $null 并计
# 一项通过）。不在这里抛出：disable 的停用失败之后还要启用。$Label 写进读数行（restart 为空，disable 为 " disable"、
# " enable"）。
function Invoke-HrxPnputilStep([string]$Tag, [string]$Label, [string]$Verb) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $pn = Invoke-HrxPnputil $Verb
  $ms = $sw.ElapsedMilliseconds
  foreach ($l in @($pn.Lines | Where-Object { "$_".Trim() })) { Say "$Tag pnputil${Label}: $("$l".Trim())" }
  Say "$Tag pnputil$Label returned after $ms ms (exit $($pn.Exit))"
  $stop = $null
  if ($pn.Exit -ne 0) {
    $stop = New-HrxStop 'pnputil' "pnputil $Verb exit $($pn.Exit)" 'read the pnputil lines above; a reboot request means the driver did not unload' @{ Obj = 'pnputil'; Field = $(if ($Label) { "$($Label.Trim())_exit" } else { 'exit' }); Want = '0'; Got = "$($pn.Exit)" }
  } else { Add-HrxPass }
  [pscustomobject]@{ Ms = $ms; Stop = $stop }
}

# audio-edid：录音中做音频 EDID 变体 v4（SAD 只 44.1 kHz）与 v5（QS 0）。起 wasrec 录 -Sec 秒，1 秒后
# replug 200 4；再等 1 秒读 ready 的 audio、hrxdiag audio 的采样率、hrxdiag signal 的音频 InfoFrame 与日志的
# audif: status / endpoint: format change：驱动或源侧到 44100 判源跟随；源没换判 SKIP source ignored sample_rate；
# 源侧 44100 而驱动仍 48000 判 FAIL。v5 只记录；结束 replug 200 0 恢复并核对回到原采样率。
function Invoke-HrxAudioEdid {
  $wasrec = Get-HrxToolPath 'wasrec-arm64.exe'
  if (-not (Test-Path -LiteralPath $wasrec)) { Stop-Hrx 'wasrec' "$wasrec not found" 'build it with tools\board\build-wasrec.ps1 and rebuild the driver package' @{ Obj = 'wasrec'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  Test-HrxDeviceOk 'AUDIO-EDID' $script:HrxCapId
  $r = Read-HrxReady
  Show-HrxReady $r -NoPerf
  Assert-HrxReadable $r
  $ac = Get-HrxReadyAudioCode $r
  if ($ac -ne 0 -and $ac -ne 4) {
    Stop-Hrx 'audio' "the audio code is $(Get-HrxCodeName $ac $script:HrxAudioNames): the source sends no valid audio, so the 44.1 kHz EDID variant cannot be observed" 'play sound on the source (a standard rate and PCM or NOT_PCM) and run again' @{
      Kind = 'SKIP'; Obj = 'audio'; Field = 'before'; Want = 'VALID(0)|NOT_PCM(4)'; Got = (Get-HrxCodeName $ac $script:HrxAudioNames) }
  }
  $ad = ConvertFrom-HrxAudioDiag (Invoke-HrxDiag @('audio')).Lines
  if ($ad.Valid -ne $true -or $script:HrxAudioRates -notcontains $ad.Rate) {
    Stop-Hrx 'audio' "hrxdiag audio gives no valid standard sample rate (valid $($ad.Valid), $($ad.Rate) Hz)" 'play sound on the source and run again' @{
      Kind = 'SKIP'; Obj = 'audio'; Field = 'sample_rate'; Want = ($script:HrxAudioRates -join '|'); Got = "$($ad.Rate)" }
  }
  Add-HrxPass
  $origRate = $ad.Rate
  $src0 = Get-HrxMatrixSource (Invoke-HrxDiag @('signal')).Lines
  if ($origRate -eq 44100 -or $src0.AudioHz -eq 44100) {
    Stop-Hrx 'audio-edid' 'the source already sends 44.1 kHz: the v4 target is already present, so the change is not observable' 'set the source to 48 kHz and run again' @{
      Kind = 'SKIP'; Obj = 'audio-edid'; Field = 'sample_rate'; Want = '48000|32000'; Got = '44100' }
  }
  Add-HrxPass
  $offset = [long]0
  if (Test-Path -LiteralPath $AudLogFile) { $offset = (Get-Item -LiteralPath $AudLogFile).Length }
  $wav = Join-Path $env:TEMP "hrx-check-edid-$PID.wav"
  $recordSw = [Diagnostics.Stopwatch]::StartNew()
  $run = Start-HrxExe $wasrec @('--name', $script:HrxAudioEndpoint, '--seconds', "$Sec", '--output', $wav)
  $done = $null
  $r4 = $null; $ad4 = $null; $src4 = $null; $st4 = $null
  $rp4 = $null; $rp5 = $null; $rp0 = $null
  $sourceHz = [long]-1; $driverHz = [long]-1; $backHz = [long]-1
  $t4 = [long]-1; $t5 = [long]-1; $t0 = [long]-1
  $genBefore = [long]$r.Verdict.Generation
  $rp4Ignored = $false; $rp0Ignored = $false
  $rp0Ok = $false
  try {
    # 录音窗口内的时序：1 秒 v4、约 3 秒读、约 4 秒 v5、约 6 秒 v0；三次脉冲都必须落在 -Sec 秒之内。
    Start-Sleep -Milliseconds 1000
    $out4 = Invoke-HrxDiag @('replug', '200', '4')
    $t4 = $recordSw.ElapsedMilliseconds
    foreach ($l in @($out4.Lines)) { if ($l -match '^REPLUG ') { Say $l } }
    $rp4 = ConvertFrom-HrxReplug $out4.Lines
    $rp4Checks = @(Get-HrxReplugChecks $rp4 $genBefore)
    $rp4Errs = @($rp4Checks | Where-Object { -not $_.Ok -and $_.Kind -ne 'SKIP' })
    $rp4Skips = @($rp4Checks | Where-Object { $_.Kind -eq 'SKIP' })
    $rp4Ok = ($out4.Code -eq 0 -and $rp4.Present -and $rp4.Result -eq 0)
    $rp4Ignored = ($rp4Errs.Count -eq 0 -and $rp4Skips.Count -gt 0)
    if ($rp4Ok) {
      Add-HrxPass
    } elseif ($rp4Ignored) {
      Add-HrxReplugItems 'audio-edid' @($rp4Skips) 'the source ignored the v4 HPD pulse; this is not a driver defect'
    } else {
      Add-HrxIssue (New-HrxStop 'replug' 'the v4 replug did not complete' 'read the REPLUG lines and the driver log around the pulse' @{
          Obj = 'replug'; Field = 'result_v4'; Want = '0x00000000'; Got = $(if ($rp4.Present) { ('0x{0:X8}' -f [uint32]$rp4.Result) } else { 'absent' }) })
    }
    Start-Sleep -Milliseconds 2000
    $r4 = Read-HrxReady
    $ad4 = ConvertFrom-HrxAudioDiag (Invoke-HrxDiag @('audio')).Lines
    $src4 = Get-HrxMatrixSource (Invoke-HrxDiag @('signal')).Lines
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
      $f = Read-HrxLogFile $AudLogFile $offset
      if ($null -ne $f) { $st4 = Get-HrxAudStatus $f.Lines }
      if (($null -ne $st4) -and ($st4.ChangeInput -gt 0 -or $st4.Fs -gt 0)) { break }
      if ($sw.ElapsedMilliseconds -ge 1000) { break }
      Start-Sleep -Milliseconds 200
    }
    $driverHz = $(if ($ad4.Rate -gt 0) { [long]$ad4.Rate } elseif ($r4.Verdict.AudioHz -gt 0) { [long]$r4.Verdict.AudioHz } else { [long]-1 })
    $sourceHz = $(if ($src4.AudioHz -gt 0) { [long]$src4.AudioHz } elseif ($null -ne $st4 -and $st4.ChangeInput -gt 0) { [long]$st4.ChangeInput } else { [long]-1 })
    Say ('AUDIO-EDID v4: source {0} Hz, driver {1} Hz, log fs {2} Hz, change stream {3} input {4}' -f `
        $sourceHz, $driverHz, $(if ($null -ne $st4) { $st4.Fs } else { -1 }), $(if ($null -ne $st4) { $st4.ChangeStream } else { -1 }), $(if ($null -ne $st4) { $st4.ChangeInput } else { -1 }))
    if ($driverHz -eq 44100) {
      Add-HrxPass
      Say 'AUDIO-EDID v4: source followed, the driver reports 44100 Hz'
    } elseif ($sourceHz -eq 44100) {
      Add-HrxIssue (New-HrxStop 'audio-edid' "the source now sends 44100 Hz but the driver still reports $driverHz Hz" 'read the driver log for the format change and the audio endpoint; the source changed but the driver did not follow' @{
          Obj = 'audio-edid'; Field = 'driver_follow'; Want = '44100'; Got = "$driverHz" })
    } else {
      Add-HrxIssue (New-HrxStop 'audio-edid' "source ignored sample_rate: the source still sends $sourceHz Hz and the driver reports $driverHz Hz" 'the source does not renegotiate its audio rate from this EDID; this is not a driver defect' @{
          Kind = 'SKIP'; Obj = 'audio-edid'; Field = 'source_follow'; Want = '44100'; Got = "$sourceHz" })
    }
    $wait5 = [long]4 * 1000 - $recordSw.ElapsedMilliseconds
    if ($wait5 -gt 0) { Start-Sleep -Milliseconds ([int]$wait5) }
    $out5 = Invoke-HrxDiag @('replug', '200', '5')
    $t5 = $recordSw.ElapsedMilliseconds
    foreach ($l in @($out5.Lines)) { if ($l -match '^REPLUG ') { Say $l } }
    $rp5 = ConvertFrom-HrxReplug $out5.Lines
    Say ('AUDIO-EDID v5: QS 0 replug recorded (not observable); result {0}' -f $(if ($rp5.Present) { ('0x{0:X8}' -f [uint32]$rp5.Result) } else { 'absent' }))
    $wait0 = [long]6 * 1000 - $recordSw.ElapsedMilliseconds
    if ($wait0 -gt 0) { Start-Sleep -Milliseconds ([int]$wait0) }
    $out0 = Invoke-HrxDiag @('replug', '200', '0')
    $t0 = $recordSw.ElapsedMilliseconds
    foreach ($l in @($out0.Lines)) { if ($l -match '^REPLUG ') { Say $l } }
    $rp0 = ConvertFrom-HrxReplug $out0.Lines
    $rp0Checks = @(Get-HrxReplugChecks $rp0 $genBefore)
    $rp0Errs = @($rp0Checks | Where-Object { -not $_.Ok -and $_.Kind -ne 'SKIP' })
    $rp0Skips = @($rp0Checks | Where-Object { $_.Kind -eq 'SKIP' })
    $rp0Ok = ($out0.Code -eq 0 -and $rp0.Present -and $rp0.Result -eq 0)
    $rp0Ignored = ($rp0Errs.Count -eq 0 -and $rp0Skips.Count -gt 0)
    $sw2 = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
      $adBack = ConvertFrom-HrxAudioDiag (Invoke-HrxDiag @('audio')).Lines
      $backHz = $(if ($adBack.Rate -gt 0) { [long]$adBack.Rate } else { [long]-1 })
      if ($backHz -eq $origRate) { break }
      if ($sw2.ElapsedMilliseconds -ge 3000) { break }
      Start-Sleep -Milliseconds 200
    }
    if (($rp0Ok -or $rp0Ignored) -and $backHz -eq $origRate) {
      Add-HrxPass
      Say ('AUDIO-EDID restored: {0} Hz after replug 200 0' -f $backHz)
    } else {
      Add-HrxIssue (New-HrxStop 'audio-edid' "the default EDID did not restore the original sample rate (want $origRate, got $backHz)" 'read the REPLUG lines and hrxdiag audio; keep the source connected and run again' @{
          Obj = 'audio-edid'; Field = 'restored'; Want = "$origRate"; Got = "$backHz" })
    }
  } finally {
    $done = Wait-HrxExe $run ($Sec * 1000 + 25000)
    Remove-Item -LiteralPath $wav -Force -ErrorAction SilentlyContinue
  }
  $limitMs = [long]$Sec * 1000
  $windowOk = ($t4 -ge 0 -and $t4 -lt $limitMs -and $t5 -ge 0 -and $t5 -lt $limitMs -and $t0 -ge 0 -and $t0 -lt $limitMs)
  Say ('AUDIO-EDID window: v4 {0} ms, v5 {1} ms, v0 {2} ms, recording {3} ms' -f $t4, $t5, $t0, $limitMs)
  if ($windowOk) {
    Add-HrxPass
  } elseif (($rp4Ignored -or $rp0Ignored) -and $t4 -ge 0 -and $t4 -lt $limitMs) {
    Add-HrxIssue (New-HrxStop 'audio-edid' "source ignored HPD: replug timeouts pushed v5/v0 past the recording window (v4 $t4 ms, v5 $t5 ms, v0 $t0 ms; recording 0..$limitMs ms)" 'the source ignored HPD so each replug waited for the driver timeout; this is not a driver defect' @{
        Kind = 'SKIP'; Obj = 'audio-edid'; Field = 'recording_window'; Want = "0..$limitMs"; Got = "v4=$t4,v5=$t5,v0=$t0" })
  } else {
    Add-HrxIssue (New-HrxStop 'audio-edid' "a replug fell outside the recording window (v4 $t4 ms, v5 $t5 ms, v0 $t0 ms; recording 0..$limitMs ms)" 'keep the source connected and use -Sec 10 or longer' @{
        Obj = 'audio-edid'; Field = 'recording_window'; Want = "0..$limitMs"; Got = "v4=$t4,v5=$t5,v0=$t0" })
  }
  foreach ($l in @($done.Lines | Where-Object { $_.StartsWith('second ') -or $_.StartsWith('recorded:') -or $_.StartsWith('STAT wasrec') })) { Say "WASREC $l" }
  $rec = ConvertFrom-HrxWasrec $done.Lines
  $stats = ConvertFrom-HrxWasrecStats $done.Lines
  if ($done.Code -ne 0 -or $done.TimedOut) {
    foreach ($l in @($done.Lines | Select-Object -Last 3)) { Say "WASREC $l" }
    Add-HrxIssue (New-HrxStop 'wasrec' "wasrec exit $($done.Code)$(if ($done.TimedOut) { ' (timed out)' }) during the EDID cycle: the recording stopped" 'read the wasrec lines above and the hdmirxaud log stream: lines' @{
        Obj = 'wasrec'; Field = 'exit'; Want = '0'; Got = $(if ($done.TimedOut) { 'timeout' } else { "$($done.Code)" }) })
  } else { Add-HrxPass }
  $frames = $(if ($stats.Frames -ge 0) { $stats.Frames } else { $rec.RecFrames })
  $rate = $rec.RecHz
  $want = $(if ($rate -gt 0) { $rate * $Sec } else { [long]-1 })
  $packet = $(if ($rate -gt 0) { [long][math]::Floor($rate / 100) } else { [long]1 })
  if ($packet -lt 1) { $packet = 1 }
  if ($frames -lt 0) {
    Add-HrxIssue (New-HrxStop 'wasrec' 'no "recorded:" line in the wasrec output: the recording was not finalized' 'read the wasrec lines above' @{ Obj = 'wasrec'; Field = 'recorded'; Want = 'present'; Got = 'absent' })
  } elseif ($want -lt 0) {
    Add-HrxIssue (New-HrxStop 'wasrec' 'the wasrec output gives no sample rate' 'read the mix format line above' @{ Obj = 'wasrec'; Field = 'rate'; Want = '>0'; Got = "$rate" })
  } elseif ([math]::Abs($frames - $want) -gt $packet) {
    Add-HrxIssue (New-HrxStop 'wasrec' ("wasrec recorded {0} frames, the capture target is {1} frames (more than one {2}-frame packet apart)" -f $frames, $want, $packet) 'read the wasrec lines above and the hdmirxaud log stream: lines' @{
        Obj = 'wasrec'; Field = 'frames'; Want = "$want +/- $packet"; Got = "$frames" })
  } else { Add-HrxPass }
  Test-HrxDeviceOk 'AUDIO-EDID' $script:HrxCapId
  $log = Read-HrxDriverLog $AudLogFile $script:HrxAudEntry
  if ($null -eq $log) { Stop-Hrx 'log' "$AudLogFile not found" 'install the driver package (the installer creates the log directory)' @{ Obj = 'log'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  $errs = Get-HrxLogErrors $log.Lines
  $from = $(if ($log.FromEntry) { $log.Entry } else { 'no driver entry line, the whole file' })
  Say "AUDIO-EDID log: $(@($log.Lines).Count) line(s) since the hdmirxaud load ($from), $($errs.Count) E line(s)"
  foreach ($e in @($errs | Select-Object -First 3)) { Say "AUDIO-EDID E line: $e" }
  if ($errs.Count) {
    Add-HrxIssue (New-HrxStop 'log' "$($errs.Count) E line(s) since the hdmirxaud load, the first: $($errs[0])" "read $AudLogFile" @{ Obj = 'aud_log'; Field = 'e_lines'; Want = '0'; Got = "$($errs.Count)" })
  } else { Add-HrxPass }
  Say ('STAT hrx-check case=audio-edid rate_before={0} source={1} driver={2} restored={3} audio_before={4} change_stream={5} change_input={6} qs={7}' -f `
      $origRate, $sourceHz, $driverHz, $backHz, $ac, $(if ($null -ne $st4) { $st4.ChangeStream } else { -1 }), $(if ($null -ne $st4) { $st4.ChangeInput } else { -1 }), $(if ($null -ne $rp5) { 'replugged' } else { 'absent' }))
}

# audio-disable：录音中停用再启用采集设备（ACPI\RKCP3008\0）。要求信号源在送音频：录音前音频代号为 VALID 0 或
# NOT_PCM 4；录音 1 秒后应仍是原值；停用后 300～500 ms 内代号应变成非原值（NONE/DVI 或 readycode 5/6/7 时不可用）、
# 日志出现 audif: status … valid 0 与 stream: mode: silence clock started；启用后 1 秒内代号回到原值、日志出现
# valid 1 与 dma started。另判录音不中断、帧数、设备恢复与没有 E 行。
function Invoke-HrxAudioDisable {
  $wasrec = Get-HrxToolPath 'wasrec-arm64.exe'
  if (-not (Test-Path -LiteralPath $wasrec)) { Stop-Hrx 'wasrec' "$wasrec not found" 'build it with tools\board\build-wasrec.ps1 and rebuild the driver package' @{ Obj = 'wasrec'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  # 1. 采集设备在，驱动可读。
  Test-HrxDeviceOk 'DISABLE' $script:HrxCapId
  $r = Read-HrxReady
  Show-HrxReady $r -NoPerf
  Assert-HrxReadable $r
  $origCode = Get-HrxReadyAudioCode $r
  if ($origCode -ne 0 -and $origCode -ne 4) {
    Stop-Hrx 'audio' "the audio code before the disable is $(Get-HrxCodeName $origCode $script:HrxAudioNames): the source sends no valid audio, so the valid 1 -> 0 -> 1 transition cannot be observed" 'play sound on the source (a standard rate and PCM or NOT_PCM) and run again' @{
      Kind = 'SKIP'; Obj = 'audio'; Field = 'before'; Want = 'VALID(0)|NOT_PCM(4)'; Got = (Get-HrxCodeName $origCode $script:HrxAudioNames) }
  }
  Add-HrxPass
  $ad = ConvertFrom-HrxAudioDiag (Invoke-HrxDiag @('audio')).Lines
  Say ('DISABLE audio before: {0}, {1} Hz, overflow {2}, underflow {3}, resets {4}, generation {5}' -f (Get-HrxCodeName $origCode $script:HrxAudioNames), $ad.Rate, $ad.Overflow, $ad.Underflow, $ad.Resets, $ad.Generation)
  # 2. 录音，1 秒后读一次代号（应仍为原值），再停用，等 400 ms 读代号与日志，再等 600 ms 启用，1 秒后读回代号与日志。
  $wav = Join-Path $env:TEMP "hrx-check-disable-$PID.wav"
  $run = Start-HrxExe $wasrec @('--name', $script:HrxAudioEndpoint, '--seconds', "$Sec", '--output', $wav)
  $done = $null
  $pre = $null; $dur = $null; $after = $null; $sd = $null; $se = $null
  $stopDisable = $null; $stopEnable = $null; $off = $null; $on = $null
  $offD = [long]0; $offE = [long]0
  try {
    Start-Sleep -Milliseconds 1000
    $pre = Read-HrxReady
    $preCode = Get-HrxReadyAudioCode $pre
    if ($preCode -eq $origCode) { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop 'audio' "the audio code changed before the disable ($(Get-HrxCodeName $preCode $script:HrxAudioNames), want $(Get-HrxCodeName $origCode $script:HrxAudioNames)); the source changed during the run" 'keep the source audio steady and run again' @{
          Kind = 'ENV'; Obj = 'audio'; Field = 'before_disable'; Want = (Get-HrxCodeName $origCode $script:HrxAudioNames); Got = (Get-HrxCodeName $preCode $script:HrxAudioNames) })
    }
    $offD = $(if (Test-Path -LiteralPath $AudLogFile) { (Get-Item -LiteralPath $AudLogFile).Length } else { 0 })
    try { $off = Invoke-HrxPnputilStep 'DISABLE' ' disable' '/disable-device' } catch {
      $stopDisable = New-HrxStop 'pnputil' "pnputil /disable-device threw: $($_.Exception.Message)" 'read the pnputil lines above' @{ Obj = 'pnputil'; Field = 'disable_exit'; Want = '0'; Got = 'thrown' }
    }
    if ($null -ne $off -and $null -ne $off.Stop) { $stopDisable = $off.Stop }
    Start-Sleep -Milliseconds 400
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
      $f = Read-HrxLogFile $AudLogFile $offD
      if ($null -ne $f) { $sd = Get-HrxAudStatus $f.Lines }
      if ($null -ne $sd -and $sd.Valid -eq 0 -and $sd.Mode -eq 'silence clock') { break }
      if ($sw.ElapsedMilliseconds -ge 2000) { break }
      Start-Sleep -Milliseconds 200
    }
    $dur = Read-HrxReady
    $durUnavailable = ($dur.Exit -eq 3 -or $dur.Verdict.Kind -eq 'missing' -or ($dur.Code -ge 5 -and $dur.Code -le 7))
    $durCode = $(if ($durUnavailable) { [long]-1 } else { Get-HrxReadyAudioCode $dur })
    $durChanged = ($durUnavailable -or $durCode -ne $origCode)
    Start-Sleep -Milliseconds 600
    $offE = $(if (Test-Path -LiteralPath $AudLogFile) { (Get-Item -LiteralPath $AudLogFile).Length } else { 0 })
    try { $on = Invoke-HrxPnputilStep 'DISABLE' ' enable' '/enable-device' } catch {
      $stopEnable = New-HrxStop 'pnputil' "pnputil /enable-device threw: $($_.Exception.Message)" 'read the pnputil lines above' @{ Obj = 'pnputil'; Field = 'enable_exit'; Want = '0'; Got = 'thrown' }
    }
    if ($null -ne $on -and $null -ne $on.Stop) { $stopEnable = $on.Stop }
    Start-Sleep -Milliseconds 1000
    $sw2 = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
      $after = Read-HrxReady
      $afterCode = $(if ($after.Exit -eq 3 -or $after.Verdict.Kind -eq 'missing') { [long]-1 } else { Get-HrxReadyAudioCode $after })
      if ($after.Exit -ne 3 -and $afterCode -eq $origCode) { break }
      if ($sw2.ElapsedMilliseconds -ge 10000) { break }
      Start-Sleep -Milliseconds 200
    }
    $sw3 = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
      $f = Read-HrxLogFile $AudLogFile $offE
      if ($null -ne $f) { $se = Get-HrxAudStatus $f.Lines }
      if ($null -ne $se -and $se.Valid -eq 1 -and $se.Mode -eq 'dma') { break }
      if ($sw3.ElapsedMilliseconds -ge 5000) { break }
      Start-Sleep -Milliseconds 200
    }
  } finally {
    $done = Wait-HrxExe $run ($Sec * 1000 + 25000)
    Remove-Item -LiteralPath $wav -Force -ErrorAction SilentlyContinue
  }
  foreach ($s in @($stopDisable, $stopEnable)) { if ($null -ne $s) { Add-HrxIssue $s } }
  $durCode = $(if ($null -eq $dur) { [long]-1 } else { $durCode })
  $afterCode = $(if ($null -eq $after) { [long]-1 } else { $(if ($after.Exit -eq 3 -or $after.Verdict.Kind -eq 'missing') { [long]-1 } else { Get-HrxReadyAudioCode $after }) })
  Say ('DISABLE audio before={0} disabled={1} enabled={2}' -f $origCode, $durCode, $afterCode)
  # 3. 停用后代号变了、日志 valid 0 与静音时钟；启用后代号回到原值、日志 valid 1 与 DMA。
  $durChanged = ($null -ne $dur -and ($dur.Exit -eq 3 -or $dur.Verdict.Kind -eq 'missing' -or ($dur.Code -ge 5 -and $dur.Code -le 7) -or $durCode -ne $origCode))
  if ($durChanged) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'audio' "the audio code is still $(Get-HrxCodeName $durCode $script:HrxAudioNames) after the capture device was disabled; the disable did not reach the input audio driver" 'read the hdmirxaud log audif: status lines and the pnputil lines' @{
        Obj = 'audio'; Field = 'disabled'; Want = "not $(Get-HrxCodeName $origCode $script:HrxAudioNames)"; Got = (Get-HrxCodeName $durCode $script:HrxAudioNames) })
  }
  if ($null -ne $sd -and $sd.Valid -eq 0) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'stream' "the hdmirxaud log has no audif: status … valid 0 after the capture device was disabled (last valid $(if ($null -ne $sd) { $sd.Valid } else { 'absent' }))" "read $AudLogFile around the disable" @{
        Obj = 'stream'; Field = 'valid0'; Want = '0'; Got = $(if ($null -ne $sd -and $sd.Valid -ge 0) { "$($sd.Valid)" } else { 'absent' }) })
  }
  if ($null -ne $sd -and $sd.Mode -eq 'silence clock') { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'stream' "the hdmirxaud log has no stream: mode: silence clock started after the capture device was disabled (last mode $(if ($null -ne $sd -and $sd.Mode) { $sd.Mode } else { 'absent' }))" "read $AudLogFile around the disable" @{
        Obj = 'stream'; Field = 'mode_after_disable'; Want = 'silence_clock'; Got = $(if ($null -ne $sd -and $sd.Mode) { $sd.Mode.Replace(' ', '_') } else { 'absent' }) })
  }
  if ($null -ne $after -and $afterCode -eq $origCode) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'audio' "the audio code did not come back after the capture device was enabled (want $(Get-HrxCodeName $origCode $script:HrxAudioNames), got $(if ($null -ne $afterCode) { Get-HrxCodeName $afterCode $script:HrxAudioNames } else { 'absent' }))" 'read the hdmirxaud log audif: status lines and the pnputil lines' @{
        Obj = 'audio'; Field = 'enabled'; Want = (Get-HrxCodeName $origCode $script:HrxAudioNames); Got = $(if ($null -ne $afterCode) { Get-HrxCodeName $afterCode $script:HrxAudioNames } else { 'absent' }) })
  }
  if ($null -ne $se -and $se.Valid -eq 1) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'stream' "the hdmirxaud log has no audif: status … valid 1 after the capture device was enabled (last valid $(if ($null -ne $se) { $se.Valid } else { 'absent' }))" "read $AudLogFile around the enable" @{
        Obj = 'stream'; Field = 'valid1'; Want = '1'; Got = $(if ($null -ne $se -and $se.Valid -ge 0) { "$($se.Valid)" } else { 'absent' }) })
  }
  if ($null -ne $se -and $se.Mode -eq 'dma') { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'stream' "the hdmirxaud log has no stream: mode: dma started after the capture device was enabled (last mode $(if ($null -ne $se -and $se.Mode) { $se.Mode } else { 'absent' }))" "read $AudLogFile around the enable" @{
        Obj = 'stream'; Field = 'mode_after_enable'; Want = 'dma'; Got = $(if ($null -ne $se -and $se.Mode) { $se.Mode.Replace(' ', '_') } else { 'absent' }) })
  }
  # 4. 录音不中断、帧数、设备恢复与 E 行。
  foreach ($l in @($done.Lines | Where-Object { $_.StartsWith('second ') -or $_.StartsWith('recorded:') -or $_.StartsWith('STAT wasrec') })) { Say "WASREC $l" }
  $rec = ConvertFrom-HrxWasrec $done.Lines
  $stats = ConvertFrom-HrxWasrecStats $done.Lines
  if ($done.Code -ne 0 -or $done.TimedOut) {
    foreach ($l in @($done.Lines | Select-Object -Last 3)) { Say "WASREC $l" }
    Add-HrxIssue (New-HrxStop 'wasrec' "wasrec exit $($done.Code)$(if ($done.TimedOut) { ' (timed out)' }) during the disable/enable cycle: the recording stopped" 'read the wasrec lines above and the hdmirxaud log stream: lines' @{
        Obj = 'wasrec'; Field = 'exit'; Want = '0'; Got = $(if ($done.TimedOut) { 'timeout' } else { "$($done.Code)" }) })
  } else { Add-HrxPass }
  $frames = $(if ($stats.Frames -ge 0) { $stats.Frames } else { $rec.RecFrames })
  $rate = $rec.RecHz
  $want = $(if ($rate -gt 0) { $rate * $Sec } else { [long]-1 })
  $packet = $(if ($rate -gt 0) { [long][math]::Floor($rate / 100) } else { [long]1 })
  if ($packet -lt 1) { $packet = 1 }
  if ($frames -lt 0) {
    Add-HrxIssue (New-HrxStop 'wasrec' 'no "recorded:" line in the wasrec output: the recording was not finalized' 'read the wasrec lines above' @{ Obj = 'wasrec'; Field = 'recorded'; Want = 'present'; Got = 'absent' })
  } elseif ($want -lt 0) {
    Add-HrxIssue (New-HrxStop 'wasrec' 'the wasrec output gives no sample rate' 'read the mix format line above' @{ Obj = 'wasrec'; Field = 'rate'; Want = '>0'; Got = "$rate" })
  } elseif ([math]::Abs($frames - $want) -gt $packet) {
    Add-HrxIssue (New-HrxStop 'wasrec' ("wasrec recorded {0} frames, the capture target is {1} frames (more than one {2}-frame packet apart)" -f $frames, $want, $packet) 'read the wasrec lines above and the hdmirxaud log stream: lines' @{
        Obj = 'wasrec'; Field = 'frames'; Want = "$want +/- $packet"; Got = "$frames" })
  } else { Add-HrxPass }
  Test-HrxDeviceOk 'DISABLE' $script:HrxCapId
  $log = Read-HrxDriverLog $AudLogFile $script:HrxAudEntry
  if ($null -eq $log) { Stop-Hrx 'log' "$AudLogFile not found" 'install the driver package (the installer creates the log directory)' @{ Obj = 'log'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  $errs = Get-HrxLogErrors $log.Lines
  $from = $(if ($log.FromEntry) { $log.Entry } else { 'no driver entry line, the whole file' })
  Say "DISABLE log: $(@($log.Lines).Count) line(s) since the hdmirxaud load ($from), $($errs.Count) E line(s)"
  foreach ($e in @($errs | Select-Object -First 3)) { Say "DISABLE E line: $e" }
  if ($errs.Count) {
    Add-HrxIssue (New-HrxStop 'log' "$($errs.Count) E line(s) since the hdmirxaud load, the first: $($errs[0])" "read $AudLogFile" @{ Obj = 'aud_log'; Field = 'e_lines'; Want = '0'; Got = "$($errs.Count)" })
  } else { Add-HrxPass }
  $mode = $(if ($null -ne $se -and $se.Mode) { $se.Mode } else { '' })
  Say ('STAT hrx-check case=audio-disable rate={0} frames={1} want={2} disc_packets={3} zero_runs={4} repeat_blocks={5} clip={6} dc={7} lr_corr={8} stream={9} audio_before={10} audio_disabled={11} audio_enabled={12} valid0={13} valid1={14}' -f `
      $rate, $frames, $want, $stats.Discontinuity, $stats.ZeroRuns, $stats.RepeatBlocks, $stats.Clip, $(if ($stats.Dc) { $stats.Dc } else { 'absent' }), $(if ($stats.LrCorr) { $stats.LrCorr } else { 'absent' }), $(if ($mode) { $mode.Replace(' ', '_') } else { 'absent' }), $origCode, $durCode, $afterCode, $(if ($null -ne $sd -and $sd.Valid -eq 0) { 1 } else { 0 }), $(if ($null -ne $se -and $se.Valid -eq 1) { 1 } else { 0 }))
}

# restart 与 disable：重启（或停用再启用）采集设备前后结论的类别相同，见文件头。
function Invoke-HrxCycle([string]$Mode) {
  $tag = $Mode.ToUpperInvariant()
  # 1. 之前的结论：最多等就绪预算，等到一个确定类别。等不到时按 readycode 分类：ERR 即停；ENV（有 5V 而 TMDS 时钟
  #    为 0）记一行后照判重启的各项，不比类别。
  $before = Wait-HrxReady { param($x) (Get-HrxCodeClass $x.Code $x.HasText) -ne 'pending' }
  Show-HrxReady $before -NoPerf
  Assert-HrxReadable $before
  $cls0 = Get-HrxCodeClass $before.Code $before.HasText
  Say ('{0} before: {1} (readycode {2}) after {3} ms of waiting' -f $tag, $cls0, (Get-HrxCodeName $before.Code), $before.WaitedMs)
  if ($cls0 -eq 'pending') {
    [void](Resolve-HrxReady 'before' $before)
    $cls0 = ''
  } else { Add-HrxPass }
  # 2. 动作：记下采集驱动日志的长度；restart 的用时从 pnputil 开始算，disable 从启用开始算（应用看到的就是这段）。
  $offset = [long]0
  if (Test-Path -LiteralPath $LogFile) { $offset = (Get-Item -LiteralPath $LogFile).Length }
  Say "$tag log offset $offset"
  $sw = [Diagnostics.Stopwatch]::StartNew()
  if ($Mode -eq 'restart') {
    $steps = @(Invoke-HrxPnputilStep $tag '' '/restart-device')
  } else {
    # 停用在 try 里、启用在 finally 里（同 board-agent.ps1 的 disable-enable）：停用失败或中途出错也启用一次，本模式结束时
    # 设备不留在停用状态。原因：pnputil /disable-device 返回要求重启时，系统可能仍记下"已停用"，设备一直停用到有人启用
    # （docs\project\board.md 的"已知现象"）。停用一步抛出的异常记成它的不通过项，与启用的结果一起判。
    $off = $null
    try {
      $off = Invoke-HrxPnputilStep $tag ' disable' '/disable-device'
    } catch {
      $off = [pscustomobject]@{ Ms = 0; Stop = (New-HrxStop 'pnputil' "pnputil /disable-device threw: $($_.Exception.Message)" 'the enable step still ran; read its pnputil lines' @{
            Obj = 'pnputil'; Field = 'disable_exit'; Want = '0'; Got = 'thrown' }) }
    } finally {
      $sw = [Diagnostics.Stopwatch]::StartNew()
      $on = Invoke-HrxPnputilStep $tag ' enable' '/enable-device'
    }
    $steps = @($off, $on)
  }
  # 任一退出码不为 0 即停，其后的项都靠设备重启过；两个都不为 0 时各写一行错误行，停用的在前。
  $bad = @($steps | Where-Object { $null -ne $_.Stop })
  if ($bad.Count) {
    foreach ($s in $bad) { Add-HrxIssue $s.Stop }
    return
  }
  $pnMs = $steps[-1].Ms
  # 3. 每 100 ms 读一次，直到回到重启前的类别（ready 要就绪；之前判了 ENV 时等到驱动上电并写好 EDID），最多 -TimeoutMs；
  #    pnputil 自己就用完了 -TimeoutMs 时也至少读一次。重启前就绪的不在没有 5V 的结论上提前结束：刚启动时 5V 还没去抖，
  #    有信号源也会先报没有 5V。
  $backMs = [long]-1
  do {
    $r = Read-HrxReady
    $back = $(if ($cls0) { (Get-HrxCodeClass $r.Code $r.HasText) -eq $cls0 } else { $r.Ok -or ($r.Code -ge 5 -and $r.Code -le 8) })
    if ($back) { $backMs = $sw.ElapsedMilliseconds; break }
    Start-Sleep -Milliseconds 100
  } while ($sw.ElapsedMilliseconds -le $TimeoutMs)
  $cls1 = Get-HrxCodeClass $r.Code $r.HasText
  # 4. 日志：remove device 或 driver unload 与随后的 start device；重启前就绪的另要 signal: first lock。日志由工作项落盘：
  #    最多再等 2 秒。
  $wantLock = ($cls0 -eq 'ready')
  $chk = $null
  $lines = [string[]]@()
  $lock = ''
  $lw = [Diagnostics.Stopwatch]::StartNew()
  while ($true) {
    $f = Read-HrxLogFile $LogFile $offset
    if ($null -ne $f) { $lines = [string[]]$f.Lines }
    $chk = Test-HrxRestartLog $lines
    $lock = Get-HrxLogLast $lines $script:HrxFirstLock
    if (($chk.Ok -and ($lock -or -not $wantLock)) -or $lw.ElapsedMilliseconds -ge 2000) { break }
    Start-Sleep -Milliseconds 200
  }
  $what = $(if ($cls0) { $cls0 } else { 'a verdict after bring-up' })
  if ($backMs -ge 0) {
    Say ('{0} back to {1} after {2} ms (pnputil returned after {3} ms), unload {4}' -f $tag, $what, $backMs, $pnMs, [int]$chk.Unloaded)
  } else {
    Say ('{0} not back to {1} within {2} ms (now {3}, readycode {4}), unload {5}' -f $tag, $what, $TimeoutMs, $cls1, (Get-HrxCodeName $r.Code), [int]$chk.Unloaded)
  }
  Say ('{0} log: remove or unload {1}, start device after it {2}' -f $tag, [int]$chk.Removed, [int]$chk.Started)
  foreach ($re in $script:HrxBringUp, $script:HrxFirstLock) {
    $l = Get-HrxLogLast $lines $re
    if ($l) { Say "$tag log: $l" }
  }
  Show-HrxReady $r
  if (-not $chk.Ok) {
    Add-HrxIssue (New-HrxStop "$Mode-log" "no remove device or driver unload line followed by start device after offset $offset" "the device did not restart; read $LogFile" @{
        Obj = 'log'; Field = 'restart_lines'; Want = 'remove-then-start'; Got = ('removed {0} started {1}' -f [int]$chk.Removed, [int]$chk.Started)
      })
  } else { Add-HrxPass }
  # 5. 类别：3000 ms 之内回到重启前的类别；重启前就绪的，时序与重启前相同，日志有 first lock 一行。
  if ($backMs -lt 0) {
    Assert-HrxReadable $r
    $envr = Read-HrxEnv
    $want = $(if ($cls0) { $cls0 } else { 'not-pending' })
    Add-HrxIssue (New-HrxStop 'class' "the verdict did not come back to $what within $TimeoutMs ms after pnputil (now $cls1, readycode $(Get-HrxCodeName $r.Code))" "read $LogFile after offset $offset for the signal: lines" @{
        Obj = 'verdict'; Field = 'class'; Want = $want; Got = $cls1; Ctx = (Get-HrxEnvContext $r $envr)
      })
  } elseif ($backMs -gt $script:HrxBudgetMs) {
    Add-HrxIssue (New-HrxStop 'budget' "back to $what after $backMs ms, over the $($script:HrxBudgetMs) ms budget" "read the $tag log lines (bring-up done, first lock) for the slow step" @{
        Obj = 'verdict'; Field = 'back_ms'; Want = "<=$($script:HrxBudgetMs)"; Got = "$backMs"; Basis = 'maintainer_ready_budget_3000ms'
      })
  } else { Add-HrxPass }
  if ($wantLock -and $backMs -ge 0) {
    if (Test-HrxVerdictSame $before.Verdict.Signal $r.Verdict.Signal) { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop 'timing' "the timing after $Mode ($($r.Verdict.Signal)) differs from the one before ($($before.Verdict.Signal))" 'keep the source settings unchanged during the run; read the signal: lines' @{
          Obj = 'signal'; Field = 'timing'; Want = $before.Verdict.Signal; Got = $r.Verdict.Signal
        })
    }
    if ($lock) { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop "$Mode-log" "no signal: first lock line after offset $offset although the verdict is ready again" "read $LogFile after offset $offset" @{ Obj = 'log'; Field = 'first_lock'; Want = 'present'; Got = 'absent' })
    }
  }
  # 前后的信号代号只记录：重启后信号线程把信号清零，代号从 1 重新计。
  Say ('STAT hrx-check case={0} before={1}({2}) after={3}({4}) back_ms={5} pnputil_ms={6} generation_before={7} generation_after={8}' -f `
      $Mode, $(if ($cls0) { $cls0 } else { 'pending' }), $before.Code, $cls1, $r.Code, $backMs, $pnMs, $before.Verdict.Generation, $r.Verdict.Generation)
  # 6. 设备为 OK（disable 时即启用之后回到问题码 0）。
  Test-HrxDeviceOk $tag $script:HrxCapId
}

# idle：不要信号源的输入音频项（见文件头）。
function Invoke-HrxIdle {
  $wasrec = Get-HrxToolPath 'wasrec-arm64.exe'
  if (-not (Test-Path -LiteralPath $wasrec)) { Stop-Hrx 'wasrec' "$wasrec not found" 'build it with tools\board\build-wasrec.ps1 and rebuild the driver package' @{ Obj = 'wasrec'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  # 1. 输入音频设备。
  Test-HrxDeviceOk 'IDLE' $script:HrxAudId
  # 2. 录音端点：按设备实例找，再核对状态、类型描述与 FormFactor。
  # Get-HrxAudioEndpoints 把数组整体作为一个对象返回，先赋值再包 @()（直接包会成为只有一项的嵌套数组）。
  $eps = Get-HrxAudioEndpoints
  $eps = @($eps | Where-Object { $null -ne $_ })
  $ep = Select-HrxAudioEndpoint $eps $script:HrxAudId
  if ($null -eq $ep) {
    Stop-Hrx 'endpoint' "no capture endpoint under $($script:HrxMmdevCapture) belongs to $($script:HrxAudId) ($($eps.Count) capture endpoint(s) listed)" 'run the endpoint script of docs\hdmi-rx\capture\audio\testing.md step 1' @{
      Obj = 'endpoint'; Field = 'present'; Want = 'present'; Got = 'absent'; Ctx = [ordered]@{ capture_endpoints = $eps.Count }
    }
  }
  Add-HrxPass
  Say ('IDLE endpoint {0}: state {1}, desc {2}, form {3}, adapter {4}, device {5} ({6} endpoint(s) of this device)' -f $ep.Id, (Format-HrxState $ep.State), $ep.Desc, $ep.Form, $ep.Adapter, $ep.Device, $ep.Matches)
  $basis = 'audio/reference.md:MMDevices'
  if ("$($ep.State)" -ne '' -and [long]$ep.State -eq 1) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'endpoint' "the endpoint is not active (DeviceState $(Format-HrxState $ep.State))" 'check ACPI\RKCP3009\0 and the hdmirxaud log for the endpoint: circuit lines' @{ Obj = 'endpoint'; Field = 'DeviceState'; Want = '0x1'; Got = (Format-HrxState $ep.State); Basis = $basis })
  }
  if ("$($ep.Desc)" -ceq $script:HrxEndpointDesc) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'endpoint' "the endpoint type description is '$($ep.Desc)', not '$($script:HrxEndpointDesc)'" 'an old endpoint keeps its old description; see docs\hdmi-rx\capture\audio\testing.md step 1' @{ Obj = 'endpoint'; Field = 'DeviceDesc'; Want = $script:HrxEndpointDesc; Got = "$($ep.Desc)"; Basis = $basis })
  }
  if ("$($ep.Form)" -ne '' -and [long]$ep.Form -eq $script:HrxEndpointForm) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'endpoint' "the endpoint FormFactor is '$($ep.Form)', not $($script:HrxEndpointForm) (UnknownDigitalPassthrough)" 'see docs\hdmi-rx\capture\audio\testing.md step 1' @{ Obj = 'endpoint'; Field = 'FormFactor'; Want = "$($script:HrxEndpointForm)"; Got = "$($ep.Form)"; Basis = $basis })
  }
  # 3. 结论的音频一项：不是 VALID 时没有有效音频输入，流由静音时钟输出零样本。旧版 hrxdiag 没有 readycode 一行时按
  #    结论里音频一段的写法取。
  $r = Read-HrxReady
  Show-HrxReady $r -NoPerf
  Assert-HrxReadable $r
  Add-HrxPass
  $ac = $r.AudioCode
  if ($r.CodeFrom -ne 'readycode') { $ac = switch ($r.Verdict.AudioKind) { 'rate' { 0 } 'dvi' { 1 } 'none' { 2 } 'notpcm' { 4 } default { -1 } } }
  # NOT_PCM 时接收控制器同样在输出音频（ACR 有效，只是信息帧写的是压缩格式），流与 VALID 一样走 DMA 或静音时钟。
  $valid = ($ac -eq 0 -or $ac -eq 4)
  Say "IDLE audio $(Get-HrxCodeName $ac $script:HrxAudioNames): expect $(if ($valid) { 'the DMA or the silence clock' } else { 'the silence clock and an all-zero recording' })"
  # 4. wasrec 按端点 ID 录 -Sec 秒：退出码 0，帧数等于采样率 × 秒数（wasrec 录满即停）。
  $offset = [long]0
  if (Test-Path -LiteralPath $AudLogFile) { $offset = (Get-Item -LiteralPath $AudLogFile).Length }
  $wav = Join-Path $env:TEMP "hrx-check-idle-$PID.wav"
  try {
    $done = Wait-HrxExe (Start-HrxExe $wasrec @('--id', $ep.Id, '--seconds', "$Sec", '--output', $wav)) ($Sec * 1000 + 20000)
  } finally {
    Remove-Item -LiteralPath $wav -Force -ErrorAction SilentlyContinue
  }
  foreach ($l in @($done.Lines | Where-Object { $_ -match '^(endpoint ID|mix format|second \d+|recorded): ' })) { Say "WASREC $l" }
  if ($done.Code -ne 0 -or $done.TimedOut) {
    foreach ($l in @($done.Lines | Select-Object -Last 3)) { Say "WASREC $l" }
    Stop-Hrx 'wasrec' "wasrec exit $($done.Code)$(if ($done.TimedOut) { ' (timed out)' })" 'read the wasrec lines above' @{ Obj = 'wasrec'; Field = 'exit'; Want = '0'; Got = $(if ($done.TimedOut) { 'timeout' } else { "$($done.Code)" }) }
  }
  Add-HrxPass
  $rec = ConvertFrom-HrxWasrec $done.Lines
  if ($rec.RecFrames -lt 0) {
    Add-HrxIssue (New-HrxStop 'wasrec' 'no "recorded:" line in the wasrec output' 'read the wasrec lines above' @{ Obj = 'wasrec'; Field = 'recorded'; Want = 'present'; Got = 'absent' })
  } elseif ($rec.RecFrames -ne $rec.RecHz * $Sec) {
    Add-HrxIssue (New-HrxStop 'wasrec' "wasrec recorded $($rec.RecFrames) frames in $Sec s at $($rec.RecHz) Hz" 'read the wasrec lines above and the hdmirxaud log stream: lines' @{ Obj = 'wasrec'; Field = 'frames'; Want = "$($rec.RecHz * $Sec)"; Got = "$($rec.RecFrames)" })
  } else { Add-HrxPass }
  # 5. 录音期间的流模式（输入音频驱动日志由工作项落盘：最多再等 2 秒）与录音内容。
  $mode = ''
  $mline = ''
  $lw = [Diagnostics.Stopwatch]::StartNew()
  while ($true) {
    $f = Read-HrxLogFile $AudLogFile $offset
    if ($null -ne $f) {
      $mline = Get-HrxLogLast $f.Lines $script:HrxAudModeLine
      if ($mline) { $mode = $script:HrxAudModeLine.Match($mline).Groups['mode'].Value }
    }
    if ($mline -or $lw.ElapsedMilliseconds -ge 2000) { break }
    Start-Sleep -Milliseconds 200
  }
  Say "IDLE stream: $(if ($mline) { $mline } else { "no stream: mode: line after offset $offset of $AudLogFile" })"
  if ($valid) {
    if ($mode) { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop 'stream' "no stream: mode: dma started or silence clock started line during the recording (after offset $offset)" "read $AudLogFile for the stream: lines" @{ Obj = 'stream'; Field = 'mode'; Want = 'dma|silence_clock'; Got = 'absent' })
    }
  } else {
    if ($rec.AllSilent) { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop 'wasrec' "no valid audio input, but the recording is not all zero (peak $(Format-HrxDb $rec.PeakDb) dBFS, $($rec.Seconds) second line(s))" "read $AudLogFile for the stream: lines" @{ Obj = 'wasrec'; Field = 'peak'; Want = '-inf'; Got = (Format-HrxDb $rec.PeakDb) })
    }
    if ($mode -eq 'silence clock') { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop 'stream' "no valid audio input, but the stream did not start the silence clock during the recording ($(if ($mode) { "$mode started" } else { 'no stream: mode: line' }))" "read $AudLogFile for the stream: and audif: status lines" @{ Obj = 'stream'; Field = 'mode'; Want = 'silence_clock'; Got = $(if ($mode) { $mode.Replace(' ', '_') } else { 'absent' }) })
    }
  }
  # 6. 输入音频驱动本次加载以来没有 E 行；格式表只记录。
  $log = Read-HrxDriverLog $AudLogFile $script:HrxAudEntry
  if ($null -eq $log) { Stop-Hrx 'log' "$AudLogFile not found" 'install the driver package (the installer creates the log directory)' @{ Obj = 'log'; Field = 'file'; Want = 'present'; Got = 'absent' } }
  $errs = Get-HrxLogErrors $log.Lines
  $from = $(if ($log.FromEntry) { $log.Entry } else { 'no driver entry line, the whole file' })
  Say "IDLE log: $(@($log.Lines).Count) line(s) since the hdmirxaud load ($from), $($errs.Count) E line(s)"
  foreach ($e in @($errs | Select-Object -First 3)) { Say "IDLE E line: $e" }
  if ($errs.Count) {
    Add-HrxIssue (New-HrxStop 'log' "$($errs.Count) E line(s) since the hdmirxaud load, the first: $($errs[0])" "read $AudLogFile" @{ Obj = 'aud_log'; Field = 'e_lines'; Want = '0'; Got = "$($errs.Count)" })
  } else { Add-HrxPass }
  $fl = Get-HrxLogLast $log.Lines $script:HrxAudFormatLine
  Say "IDLE format list: $(if ($fl) { $fl } else { 'no endpoint: circuit or format list line since the hdmirxaud load' })"
  Say ('STAT hrx-check case=idle endpoint={0} state={1} audio={2} rate={3} frames={4} discontinuity={5} peak_db={6} stream={7}' -f `
      $ep.Id, (Format-HrxState $ep.State), $ac, $rec.RecHz, $rec.RecFrames, $rec.Discontinuity, (Format-HrxDb $rec.PeakDb), $(if ($mode) { $mode.Replace(' ', '_') } else { 'absent' }))
}

# debug 模式重跑一次 lock：本模式的结果另存后换成 case=lock 的一份，lock 的每一行（含不通过的项与末三行）加前缀
# "DEBUG lock: "，不计入本模式（probe-result 与 absent 判据只认行首的 RESULT 与 ERR）。返回 lock 的结论。
function Invoke-HrxDebugRerun {
  $saved = @{
    Case = $script:HrxCase; Pass = $script:HrxPassCount; Issues = $script:HrxIssues; Seen = $script:HrxSeen; Repeats = $script:HrxRepeats
  }
  # 本函数里定义的 Say 盖住外层的 Say：PowerShell 按调用链查找函数，Invoke-HrxLock 与它调用的函数都用这一个。
  $outerSay = ${function:Say}
  function Say([string]$Text) { & $outerSay "DEBUG lock: $Text" }
  Reset-HrxResult 'lock'
  try {
    try { Invoke-HrxLock } catch {
      $o = $_.TargetObject
      if ($null -ne $o -and $null -ne $o.PSObject.Properties['HrxStep']) { Add-HrxIssue $o }
      else {
        Add-HrxIssue (New-HrxStop 'internal' "$($_.Exception.Message) (hrx-check.ps1 line $($_.InvocationInfo.ScriptLineNumber))" 'report this line' @{ Obj = 'hrx-check'; Field = 'exception'; Want = 'none'; Got = 'thrown' })
      }
    }
    $outcome = Get-HrxOutcome
    foreach ($l in (Format-HrxEnd 'lock' $outcome)) { Say $l }
  } finally {
    $script:HrxCase = $saved.Case
    $script:HrxPassCount = $saved.Pass
    $script:HrxIssues = $saved.Issues
    $script:HrxSeen = $saved.Seen
    $script:HrxRepeats = $saved.Repeats
  }
  $outcome
}

# 读最后一次打开调试开关以来的日志（Get-HrxDebugLog）；$Need 里的项（Raw、Avi、Audio、Off 等）没有全到时最多再等
# 1 秒（日志由工作项落盘）。
function Read-HrxDebugLog([string[]]$Need) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while ($true) {
    $dl = Get-HrxDebugLog (Read-HrxCapLog).Lines
    $missing = @($Need | Where-Object { -not $dl.$_ })
    if ($missing.Count -eq 0 -or $sw.ElapsedMilliseconds -ge 1000) { return $dl }
    Start-Sleep -Milliseconds 200
  }
}

# debug：开调试开关、重跑一次 lock、转储，判调试与转储这条路本身（见文件头）。
function Invoke-HrxDebug {
  $sec = $script:HrxDebugSec
  # 1. 打开调试开关：读回开着。计时从收到回包起，满 $sec 秒时驱动的到期时刻一定已过。
  $on = Invoke-HrxDiag @('debug', 'on', "$sec")
  $sw = [Diagnostics.Stopwatch]::StartNew()
  foreach ($l in @($on.Lines)) { Say "DEBUG $l" }
  if ($on.Code -eq 3) {
    Stop-Hrx 'debug' 'hrxdiag finds no capture device' "check $($script:HrxCapId) in Device Manager and install the driver package" @{ Obj = $script:HrxCapId; Field = 'present'; Want = 'present'; Got = 'absent' }
  }
  $st = ConvertFrom-HrxDebugState $on.Lines
  if ($on.Code -ne 0 -or $null -eq $st -or $st.Active -ne 1) {
    $got = $(if ($on.Code -ne 0) { "exit $($on.Code)" } elseif ($null -eq $st) { 'absent' } else { "$($st.Active)" })
    Stop-Hrx 'debug' "hrxdiag debug on $sec does not turn the debug switch on ($got)" 'run hrxdiag.ps1 debug on 10 by hand in an administrator session; install the current driver package if the DEBUG property is missing' @{
      Obj = 'debug'; Field = 'active'; Want = '1'; Got = $got; Basis = 'hrx_diag.h:HRX_DIAG_DEBUG'
    }
  }
  Add-HrxPass
  # 2. 重跑一次 lock，只记录。
  $lock = Invoke-HrxDebugRerun
  Say "DEBUG lock outcome $lock (recorded, not counted)"
  # 3. 结论：readycode 决定缺转储行时判 ERR 还是 INVALID（线程不在或还没上电时没有读到原始读数的轮次）。
  $r = Read-HrxReady
  Show-HrxReady $r -NoPerf
  Assert-HrxReadable $r
  Add-HrxPass
  $rounds = ($r.Ok -or ($r.Code -ge 5 -and $r.Code -le 8))
  # 4. 事件环：退出码 0，项数等于 min(总数, 32)，每项一行。
  $evRun = Invoke-HrxDiag @('events')
  $ev = ConvertFrom-HrxEvents $evRun.Lines
  if ($ev.Counters) { Say "DEBUG $($ev.Counters)" }
  Say ('DEBUG events: exit {0}, {1}, {2} event line(s){3}' -f $evRun.Code, $(if ($ev.Head) { $ev.Head } else { 'no events line' }), $ev.Items, $(if ($ev.Last) { "; the last: $($ev.Last)" } else { '' }))
  $basisEv = 'hrx_calc.h:HRX_SIG_EVENT_MAX'
  if ($evRun.Code -ne 0 -or -not $ev.Head) {
    foreach ($l in @($evRun.Lines | Select-Object -First 3)) { Say "DEBUG events: $l" }
    Add-HrxIssue (New-HrxStop 'events' "hrxdiag events exit $($evRun.Code)$(if (-not $ev.Head) { ', no events line' })" 'run hrxdiag.ps1 events by hand; install the current driver package if the EVENTS property is missing' @{ Obj = 'events'; Field = 'exit'; Want = '0'; Got = "$($evRun.Code)"; Basis = 'hrx_diag.h:HRX_DIAG_EVENTS' })
  } else {
    Add-HrxPass
    if (Test-HrxEventsCount $ev) { Add-HrxPass } else {
      $want = [math]::Min($ev.Total, [long]$script:HrxEventMax)
      Add-HrxIssue (New-HrxStop 'events' "the event ring reads count $($ev.Count) of total $($ev.Total) with $($ev.Items) event line(s), not min(total, $($script:HrxEventMax)) = $want" 'compare hrxdiag.ps1 events with hdmirx\hrx_calc.h HrxSignalEventPush' @{
        Obj = 'events'; Field = 'count'; Want = "$want"; Got = "$($ev.Count)"; Basis = $basisEv; Ctx = [ordered]@{ total = $ev.Total; lines = $ev.Items }
      })
    }
    if ($ev.Counters) { Add-HrxPass } else {
      Add-HrxIssue (New-HrxStop 'events' 'hrxdiag events gives no counters line' 'run hrxdiag.ps1 events by hand' @{ Obj = 'events'; Field = 'counters'; Want = 'present'; Got = 'absent'; Basis = 'hrx_diag.h:HRX_DIAG_EVENTS' })
    }
  }
  # 5. 转储：退出码 0、九段齐全、ready 一段有驱动计数一行；各段写成 DUMP 块，非 PASS 时的自动转储不再取第二次。
  $dump = Invoke-HrxDiag @('dump')
  $split = Write-HrxDiagDump $script:HrxCase $dump
  $script:HrxDumpExit = $dump.Code
  $done = @($split.Parts | Where-Object { $null -ne $_.Exit } | ForEach-Object { $_.Name })
  $missing = @($script:HrxDumpParts | Where-Object { $done -cnotcontains $_ })
  Say ('DEBUG dump: exit {0}, parts {1}' -f $dump.Code, ((@($split.Parts) | ForEach-Object { "$($_.Name)=$(if ($null -ne $_.Exit) { $_.Exit } else { 'open' })" }) -join ' '))
  $basisDump = 'hrxdiag.ps1:dump'
  if ($dump.Code -eq 0) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'dump' "hrxdiag dump exit $($dump.Code) (the log ring could not be read)" 'read the part=log-tail and part=dump blocks above' @{ Obj = 'dump'; Field = 'exit'; Want = '0'; Got = "$($dump.Code)"; Basis = $basisDump })
  }
  if ($missing.Count -eq 0) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'dump' "hrxdiag dump misses $($missing.Count) of $($script:HrxDumpParts.Count) parts ($($missing -join ','))" 'run hrxdiag.ps1 dump by hand' @{
      Obj = 'dump'; Field = 'parts'; Want = "$($script:HrxDumpParts.Count)"; Got = "$($script:HrxDumpParts.Count - $missing.Count)"; Basis = $basisDump; Ctx = [ordered]@{ missing = ($missing -join '/') }
    })
  }
  $readyPart = @($split.Parts | Where-Object { $_.Name -ceq 'ready' } | Select-Object -First 1)
  $hasCounters = ($readyPart.Count -gt 0) -and (@($readyPart[0].Lines | Where-Object { $script:HrxCounterLine.IsMatch($_) }).Count -gt 0)
  if ($hasCounters) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'dump' 'the ready part of hrxdiag dump has no counters line' 'install the current driver package (HRX_DIAG_READY version 2) and hrxdiag.ps1' @{ Obj = 'dump'; Field = 'counters'; Want = 'present'; Got = 'absent'; Basis = 'hrx_diag.h:HRX_DIAG_READY' })
  }
  # 6. 日志：最后一行 debug: on for 之后有原始读数、AVI 字节与音频电平的转储；引脚的转储只在有应用采集时才有，只记录。
  $dl = Read-HrxDebugLog @('On', 'Raw', 'Avi', 'Audio')
  Say "DEBUG log on: $(if ($dl.On) { $dl.On } else { 'no debug: on for line since the driver load' })"
  foreach ($k in 'Raw', 'Avi', 'Pin', 'Audio') {
    Say ('DEBUG log {0}: {1} line(s){2}' -f $k.ToLowerInvariant(), $dl."${k}Count", $(if ($dl.$k) { ", the first: $($dl.$k)" } else { '' }))
  }
  if (-not $dl.On) {
    Add-HrxIssue (New-HrxStop 'log' 'no "debug: on for" line since the driver load after hrxdiag debug on' "read $LogFile for the debug: lines" @{ Obj = 'log'; Field = 'debug_on'; Want = 'present'; Got = 'absent'; Basis = 'hrx_signal.c:HrxDebugSet' })
  } elseif ($dl.OnSec -ne $sec) {
    Add-HrxIssue (New-HrxStop 'log' "the last debug: on line is for $($dl.OnSec) s, not $sec s" "read $LogFile for the debug: lines" @{ Obj = 'log'; Field = 'debug_on'; Want = "$sec"; Got = "$($dl.OnSec)"; Basis = 'hrx_signal.c:HrxDebugSet' })
  } else { Add-HrxPass }
  foreach ($x in @(
      @{ Key = 'Raw'; Field = 'raw_dump'; Text = 'signal.dump raw' }
      @{ Key = 'Avi'; Field = 'avi_dump'; Text = 'signal.dump avi' }
      @{ Key = 'Audio'; Field = 'audio_dump'; Text = 'audio.dump level' })) {
    if ($dl.On -and $dl.($x.Key)) { Add-HrxPass; continue }
    $code = Get-HrxCodeName $r.Code
    if ($rounds) {
      Add-HrxIssue (New-HrxStop 'log' "no `"$($x.Text)`" line after the last debug: on line (readycode ${code}: the signal thread reads the raw registers every round)" "read $LogFile for the debug: and signal: lines" @{
        Obj = 'log'; Field = $x.Field; Want = 'present'; Got = 'absent'; Basis = 'hrx_signal.c:HrxDebugRound'; Ctx = [ordered]@{ readycode = $r.Code }
      })
    } else {
      Add-HrxIssue (New-HrxStop 'log' "no `"$($x.Text)`" line after the last debug: on line: readycode $code, the signal thread has no round with a raw reading" 'start the device and finish power on (see the lock lines above), then run again' @{
        Kind = 'ENV'; Obj = 'log'; Field = $x.Field; Want = 'present'; Got = 'absent'; Basis = 'hrx_signal.c:HrxDebugRound'; Ctx = [ordered]@{ readycode = $r.Code }
      })
    }
  }
  # 7. 满 $sec 秒（另加 $HrxDebugMarginMs）之后读回关着、剩余 0。
  $left = $sec * 1000 + $script:HrxDebugMarginMs - $sw.ElapsedMilliseconds
  if ($left -gt 0) { Start-Sleep -Milliseconds $left }
  $q = Invoke-HrxDiag @('debug')
  $elapsed = $sw.ElapsedMilliseconds
  foreach ($l in @($q.Lines)) { Say "DEBUG $l" }
  $st2 = ConvertFrom-HrxDebugState $q.Lines
  Say "DEBUG queried $elapsed ms after the debug on reply"
  if ($q.Code -ne 0 -or $null -eq $st2 -or $st2.Active -ne 0 -or $st2.RemainingMs -ne 0) {
    $got = $(if ($q.Code -ne 0) { "exit $($q.Code)" } elseif ($null -eq $st2) { 'absent' } else { "active $($st2.Active) remaining_ms $($st2.RemainingMs)" })
    Add-HrxIssue (New-HrxStop 'debug' "the debug switch is not off $elapsed ms after it was turned on for $sec s ($got)" 'compare hdmirx\hrx_signal.c HrxDebugQuery with hrx_calc.h HrxDebugActive' @{
      Obj = 'debug'; Field = 'active'; Want = '0'; Got = $got; Basis = 'hrx_calc.h:HrxDebugActive'; Ctx = [ordered]@{ elapsed_ms = $elapsed; seconds = $sec }
    })
  } else { Add-HrxPass }
  # 8. 日志在最后一行 debug: on 之后有 debug: off (expired after <秒数> s)。
  $dl2 = Read-HrxDebugLog @('On', 'Off')
  Say "DEBUG log off: $(if ($dl2.Off) { $dl2.Off } else { 'no debug: off (expired after N s) line after the last debug: on line' })"
  if ($dl2.On -and $dl2.Off -and $dl2.OffSec -eq $sec) { Add-HrxPass } else {
    Add-HrxIssue (New-HrxStop 'log' "no `"debug: off (expired after $sec s)`" line after the last debug: on line" "read $LogFile for the debug: lines" @{
      Obj = 'log'; Field = 'debug_off'; Want = "expired_after_$sec"; Got = $(if ($dl2.Off) { "expired_after_$($dl2.OffSec)" } else { 'absent' }); Basis = 'hrx_signal.c:HrxDebugCheck'
    })
  }
  Say ('STAT hrx-check case=debug readycode={0} lock={1} events={2} raw_dumps={3} avi_dumps={4} pin_dumps={5} audio_dumps={6} dump_exit={7} elapsed_ms={8}' -f `
      $r.Code, $lock, $ev.Total, $dl2.RawCount, $dl2.AviCount, $dl2.PinCount, $dl2.AudioCount, $dump.Code, $elapsed)
}

# ---- 主流程 ----------------------------------------------------------------------------------------------------------

# 运行一个模式，写出不通过的项、转储与末三行，返回退出码。
function Invoke-HrxMain([string]$Mode) {
  $case = $(if ($Mode) { $Mode } else { 'none' })
  Reset-HrxResult $case
  $script:HrxDumpExit = $null
  if ($script:HrxModes -cnotcontains $Mode) {
    Say "usage: pwsh -NoProfile -File hrx-check.ps1 -Mode <$($script:HrxModes -join '|')> [-WindowSec 180] [-StopFile <path>] [-Fmt nv12,yuyv422,bgr0] [-Sec n] [-TimeoutMs 5000] [-ToolDir <dir>]"
    Add-HrxIssue (New-HrxStop 'usage' "-Mode is '$Mode'" "pass one of $($script:HrxModes -join ', ')" @{ Obj = 'usage'; Field = 'mode'; Want = ($script:HrxModes -join '|'); Got = $Mode })
    $end = Format-HrxEnd $case 'STOP'
    foreach ($l in $end) { Say $l }
    return 1
  }
  if ($script:Sec -le 0) { $script:Sec = $(switch ($Mode) { 'perf' { 2 } 'edge' { 8 } 'audio' { 1 } 'audio-disable' { 3 } 'audio-edid' { 10 } default { 1 } }) }
  $script:HrxTools = $ToolDir
  try {
    if (-not (Test-Path -LiteralPath (Get-HrxToolPath 'hrxdiag.ps1'))) {
      Stop-Hrx 'tools' "hrxdiag.ps1 not found in $ToolDir" 'run this script from the driver package root or pass -ToolDir' @{ Obj = 'hrxdiag.ps1'; Field = 'file'; Want = 'present'; Got = 'absent' }
    }
    switch ($Mode) {
      'smoke' { Invoke-HrxSmoke }
      'bringup' { Invoke-HrxBringup }
      'lock' { Invoke-HrxLock }
      'plug' { Invoke-HrxPlug }
      'replug' { Invoke-HrxReplug }
      'edid-matrix' { Invoke-HrxEdidMatrix }
      'perf' { Invoke-HrxPerf }
      'edge' { Invoke-HrxEdge }
      'frame' { Invoke-HrxFrame }
      'audio' { Invoke-HrxAudio }
      'audio-disable' { Invoke-HrxAudioDisable }
      'audio-edid' { Invoke-HrxAudioEdid }
      'idle' { Invoke-HrxIdle }
      'debug' { Invoke-HrxDebug }
      { $_ -eq 'restart' -or $_ -eq 'disable' } { Invoke-HrxCycle $Mode }
    }
  } catch {
    $o = $_.TargetObject
    if ($null -ne $o -and $null -ne $o.PSObject.Properties['HrxStep']) {
      Add-HrxIssue $o
    } else {
      Add-HrxIssue (New-HrxStop 'internal' "$($_.Exception.Message) (hrx-check.ps1 line $($_.InvocationInfo.ScriptLineNumber))" 'report this line' @{ Obj = 'hrx-check'; Field = 'exception'; Want = 'none'; Got = 'thrown' })
    }
  }
  $outcome = Get-HrxOutcome
  if ($outcome -ne 'PASS') {
    try { Write-HrxDump $case } catch { Say "DUMP hrx-check case=$case error: $($_.Exception.Message)" }
  }
  foreach ($l in (Format-HrxEnd $case $outcome)) { Say $l }
  Get-HrxExitCode $outcome
}

# 被 tools\test\test-hrx-check.ps1 点源时只加载上面的函数与常量，不运行。
if ($MyInvocation.InvocationName -eq '.') { return }

exit (Invoke-HrxMain $Mode)
