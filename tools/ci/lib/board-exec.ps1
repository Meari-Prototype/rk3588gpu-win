# board-exec.ps1：开发板判据运行器的执行层。tools\ci\board-run.ps1 -Run 用它连开发板、做前置探测、按判据文件的声明
# 运行各步骤并把证据取回来。判定不在这里：证据落盘之后由 board-checks.ps1 判，与 -Replay 走同一条路。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-REG
#
# 连开发板的全部动作经一个“后端”完成。后端是一张哈希表，六个脚本块：
#   Run    = { param([string]$Command, [int]$TimeoutSec) … }   在板上运行一条命令，返回输出的各行
#   Put    = { param([string]$Local, [string]$Remote) … }       传一个文件到板上；Remote 用正斜杠。成功时不返回（空），
#                                                               失败时返回一行 'ERROR put local=<本地> remote=<远端> rc=<码>'
#                                                               （rc 是 scp 的退出码，连接超时时写 timeout）。以前成功失败
#                                                               都不返回（$null = …），scp -q 失败不报，板上留着上一次的
#                                                               同名文件会被当成这一次的：步骤脚本、合批包、板上代理都要看
#                                                               这一行，没落地就不跑
#   Get    = { param([string]$Remote, [string]$Local) … }       从板上取一个文件，失败时同 Put 返回一行 'ERROR get …'
#   Sleep  = { param([int]$Seconds) … }
#   Reboot = { param([int]$TimeoutSec) … }   整板重启并等 Windows 回来；返回 Code 与 Lines（过程原文）。Code 0 为本次开机
#                                             且会话 1 已登录；3 重启前连不上；4 重启命令没有确认发出；130 被中断；其余回不来
#   Snap   = { param([string]$Local) … }     电脑上用 Linkr 采集卡截一张 HDMI 画面存到 Local；返回一行说明
# New-BoardSshBackend 给出经 ssh 与 scp 的后端：Reboot 调用 tools\board\reboot-wait.sh（reboot、wait 两次调用；进了 Armbian
# 时经 Armbian 一侧的主机切回 Windows 再等一次）。reboot 没有确认发出时不等 wait，Code 取 reboot-wait.sh 的退出码。
# 开发板的主机名不内置：Windows 一侧取 -BoardHost 或环境变量 RK3588GPU_BOARD_HOST（Get-BoardDefaultHost），Armbian 一侧取
# 环境变量 RK3588GPU_BOARD_LINUX_HOST（Get-BoardLinuxHost，不设时不探测 Armbian、也不切回）；两者都显式传给 reboot-wait.sh。
# reboot-wait.sh 用 Git for Windows 的 bash 运行，找不到时整次运行判 INVALID run.setup（见 Find-BoardBash）。
# Snap 调用 ..\edk2-rock5t\tools\linkr.py snap（令牌由 linkr.py 自己读，本文件不读令牌；环境变量 GPUWIN_LINKR 可给出
# 另一份 linkr.py）。自测用 tools\ci\test\fake-board.ps1 的后端，不连开发板。
#
# 板上一侧是 tools\board\board-agent.ps1：本文件发往板上的命令只有三种——建工作目录、调用 board-agent.ps1 的一个动作、
# 调用驱动包里的 display-topo.ps1。参数都不含引号与空格；正则与设备实例号这类任意文本按 UTF-8 写成十六进制
# （-PatternHex、-InstanceIdHex）。程序的命令行写在步骤脚本里传上去，不经 ssh 的命令行。
# 一个切片里相邻、互不相干的 run 步骤（服务会话、不要内核日志与用户态驱动日志、没有 AfterMatch）合成一次调用：
# 几步的脚本打成一个文件一次 Put，经 board-agent.ps1 的 run-steps 一次运行（见 Invoke-BoardRunSteps）。每步的脚本
# 与一步一调用时相同，时限各自在板上执行：一步超时只那一步记 INVALID，后面的照常（到时怎样停下与 run-step 不同，
# 见下文“程序步骤的时限”）。理由：一步一次调用时每一步要建一次连接、
# 起一次 pwsh（开发板实测 2～6 秒），而判断这一步真正要等的时间往往不到一秒。
#
# 一组切片（开关相同，见 board-checks.ps1 文件头“分组”）由 Invoke-BoardGroupRun 运行：组首读原值、改开关并核对读回值
# （与期望不符时该组判 INVALID、不运行），需要时重启 GPU 设备（开关写 Restart = 'reboot' 时整板重启）；各切片依次运行
# 步骤并立即判定；组末（含异常退出）还原开关、读回核对、重启 GPU 设备（或整板重启）。
#
# 判据格式的新键在这一层的落点（键的语义见 board-checks.ps1 文件头）：
#   reg:<Scope>\<值名>  事实：Invoke-BoardProbe 按 -Registry 在开批时用 board-agent.ps1 的 rval 读一次，值写进事实表
#                      （0x 十六进制、absent、unknown），Needs、Preflight 与算式因此都能引用常设的注册表值。
#   Capture（步骤键）    这一步跑完立刻从它的输出取值（Add-BoardCapture，一项或几项），后面的步骤参数里就能写 {变量名}；
#                      带 Capture 的步骤各自一次调用（Get-BoardRunBatch），取值不跨一次合并调用。写了 Premise 的一项
#                      没有取到时（Invoke-BoardSliceSteps）切片后面的步骤不再运行。
#   WaitFor（步骤键）    重复运行这一步直到输出匹配（Invoke-BoardWaitStep）：间隔 IntervalSec、上限 TimeoutSec，用时写
#                      <步骤>-wait.txt 供判定层取 {<步骤名>.ms}，等到写 PASS、等不到写 FAIL 与最后一次输出。
#   Action='window'     维护者在场的一段窗口（Invoke-BoardWindowStep）：按 Seconds 到时结束或 UntilPattern 提前结束，
#                      期间每 2 秒轮询采集日志流（缺省 GPU 内核日志写 <步骤>-klog.txt；写 Stream/Streams 时经 drvlogs
#                      采对应驱动日志写 <步骤>-<流>.txt），一行 INFO 记用时与行数。
#   Action='host-run'   电脑侧登记程序步骤（Invoke-BoardHostRun）：只运行 tools\host\registry.psd1 登记的程序，展开
#                      {run.token}、{evidence}、{run.evidence}、{root} 与切片变量；未登记或越界路径写 HOST-REJECT
#                      并判 INVALID，绝不执行。支持 Finally = $true。
#   Action='host-agent' 电脑侧后台代理起停（Start-BoardHostAgent / Stop-BoardHostAgent）：后台启动登记的代理并可选等
#                      ReadyPattern；切片结束（含超时、失败、运行器异常/中断、整板失联）时在 finally 路径必定停掉整棵
#                      进程树、回收输出并执行 StopArgs 还原设置。
#   linkr-snap Judge   截图后若声明 Judge，调 Invoke-BoardSnapJudge 落盘 STAT/ERR/ENV/JUDGE 行到 <步骤>.txt 并保存失败裁图
#                      （fail-*.png），供 Capture 与判定层（在线与回放同判）使用；支持 capture.target 不匹配判 SKIP。
#   开批派生事实         按本批切片需求在 Invoke-BoardProbe 派生 display.t<N>.*、display.primary.*、display.hdr.targets、
#                      video.node.*、capture.target 与 run.token 并写入 facts.json。
#   Seconds（切片键）    时长预算：每片跑完比对用时，超出时另记一行 INFO '<前缀>.budget'（OVER-BUDGET，只记不判）；排序在 board-run.ps1。
#   OnlyIfFail（切片键） -ShouldRun 在每片之前问一句：同批指定的切片已经判为 PASS 时这一片不运行，只记一行 SKIP 与它
#                      （-SkipJudge 把它记进判据行，切片判 INVALID、skipped 为真，批次不因此判 INVALID）。
#   Carry（Capture 项）  前提写了 Carry = $true 时，一片判它不满足（Register-BoardUnmetPremise 记进 -State 的 Unmet），
#                      同批后面写同一句前提的切片不再运行，只记一行 SKIP '<前缀>.premise.<变量名>'（Get-BoardCarrySkip，
#                      与 OnlyIfFail 同样记进判据行）；一组全被拦下时不写开关、不重启。
#   Share（步骤键）      同一批里条件全同的共享步骤只运行一次：-State 带 Shares（记下的运行）与 Batch（这一批要运行的
#                      切片）时由 Use-BoardShare 查、Register-BoardShare 记，后面的切片复制那一次的证据并写
#                      <实例>-shared.txt；运行它时按 Get-BoardShareRunSpec 并进同批各切片的判据取证。共享的一步单独一次调用。
#   RebootShare（切片键） 组里同键（Get-BoardRebootShareKey）的切片由 Invoke-BoardRebootShare 一起运行：各片重启之前的
#                      步骤（Invoke-BoardSliceSteps -Part，pre 段）依次运行，整板重启一次，每片写 <重启的步骤>.txt、
#                      -klog.txt 与开机记录 -boot.txt，再依次运行各片重启之后的步骤（post 段）并判定。
#   SkipIf（步骤键）     Invoke-BoardSliceSteps 运行该步之前按 Test-BoardStepSkipIf 用已取的 Capture 值与开批事实求值：
#                      条件成立或引用的值读不到时都不运行该步（也不等 AfterMatch），由判定层按同一读数写 SKIP 或 INVALID，
#                      回放同判。带 SkipIf 的步骤不并入 run-steps。
#   Repeat（步骤键）     Get-BoardStepInstances 把一步展开为 <步骤名>-1…N（或 <步骤名>-<架构>-1…N），Invoke-BoardSliceSteps
#                      逐次运行并分别落盘每次的证据；带 Repeat 的步骤不并入 run-steps，合计判据（Repeat = 'all'）不走
#                      板上 kjudge 精简。
#   OnFailDump（切片键） 切片运行并判为 FAIL 或 INVALID 后立即执行失败转储（Invoke-BoardFailDump），落盘为 dump-<步骤>.txt
#                      （缺省为 snapshot 与按 Paths 增量取多驱动日志的 drvlogs），只记 INFO、绝不改变切片判定、不计入预算；
#                      PASS 或 SKIP 切片不运行，也不写 dump-*.txt。不写此键时行为不变。
#   DebugRerun（切片键） 切片运行并判为 FAIL 或 INVALID 后，带调试档参数（缺省 -debug）与详细环境变量（PROBE_DEBUG=1、
#                      RK_D3D12_VERBOSE=1、RK_UMD_VERBOSE=1）重跑指定步骤一次（Invoke-BoardDebugRerun），落盘为
#                      dump-debug-<实例>.txt，只记 INFO、绝不改判、用时单独记入 DebugSeconds 而不计入切片预算。
#   Background / join  run 步骤写 Background = $true 时经 board-agent.ps1 bg-start 后台启动（Invoke-BoardBgStart），后续
#                      前景步骤运行期间不阻塞，再由 Action = 'join' 经 bg-wait / bg-stop 回收输出与退出码（Invoke-BoardBgReap）；
#                      若前景步超时、运行器抛异常/中断或提前退出，Invoke-BoardSliceSteps 的 finally 必逆序强杀全部未 join 后台
#                      进程树并取回已有输出，绝不留孤儿进程。bg-start 先等包装脚本写出自己的进程号（板上缺省 10 秒、没写出就
#                      结束重起一次），两次都不行答一行 ERROR bg-start: the wrapper did not start within <n> s，这一步当场判
#                      INVALID，不拖到 join 的超时；BG-STARTED 里两个进程号都没有时同样判 INVALID。
#   Finally（步骤键）    步骤写 Finally = $true 时归入切片的 finally 路径，在后台步骤清理之后、Verifier 复位之前按声明次序
#                      逐一执行并各自捕获异常，无论前序步骤 FAIL/INVALID/超时/前提不满足还是运行器抛异常/中断都照常执行。
#   开关已等于目标值     Invoke-BoardGroupRun 逐个核对当前读数与目标值（含 absent 匹配 Default 或参考文档已知缺省值），已相等
#                      的开关跳过写入、重启与还原并记 INFO；整组均相等且无切片引用 restart.on:klog/reboot.on:klog 时跳过组首
#                      重启（若上一组欠着 Pending 重启则先补做），写明跳过记录。组首做了重启时，restart-on-klog.txt /
#                      reboot-on-klog.txt 复制到同组每片证据目录，供各片判据以 restart.on:klog / reboot.on:klog 引用。
# 传入 -NextRestarts（下一组也要重启 GPU 设备或整板重启）时组末不重启 GPU 设备，在 -State 里记下欠一次重启，此时不写
# 结果行：驱动只在设备重启时读开关，还原的值要等到这次重启才生效，结果行等知道由哪一次重启生效时再写。
#   - 下一组改完开关后的重启（或整板重启）抵掉它：<前缀>.restart.off 记 INFO，写明由哪一次重启生效；
#   - 下一组没有重启成时由下一组在组末补做；整次运行异常或中断退出时由调用方在放板锁之前补做（Complete-BoardPendingRestart）：
#     <前缀>.restart.off 记补做的结果；开发板已回不来、补不了时判 INVALID，写明要手工重启 GPU 设备与原因。
#
# 程序步骤的时限在开发板上执行（board-agent.ps1 的 run-step 带上 -TimeoutSec，到时用 taskkill /T /F 结束整棵进程树并写
# 一行 STEP-TIMEOUT），电脑一侧的 ssh 时限是板上时限加 60 秒，只作兜底。会话 1 的步骤先走常驻代理（lc-agent-run.ps1
# -Wrap 到时用 Process.Kill($true) 结束整棵进程树，写一行 BG-TIMEOUT）；退回计划任务时包装脚本经 run-step 起这一步，
# 同样在板上按时限结束进程树。合成一次调用的几步（run-steps，见上文）各自的时限也在板上执行，到时用 PowerShell.Stop()
# 停下那一步并记 INVALID；它们不写 STEP-START 与 STEP-TIMEOUT，下面电脑一侧真超时的 step-kill 兜底也不经过它们。
#   - 板上到时：这一步没有跑完，取证不完整，结果行 INVALID，写明时限与 STEP-TIMEOUT 一行；进程树已结束，这一组照常往下运行。
#   - 电脑一侧真超时（开发板没有响应）：另开一次 ssh 按 run-step 首行 STEP-START 记下的进程号结束这一步的进程树
#     （board-agent.ps1 的 step-kill）。结束成功时照旧判 INVALID；结束不了时结果行 INVALID 并写明开发板上的进程可能仍在
#     运行，这一组的后续步骤不再运行（$script:BoardStopGroup，每组开始时清掉），免得与被判超时的残余进程重叠。
#   - 结束之后仍有进程退不掉（板上写 STEP-LEFT … state=stuck，合成调用里后面几步写 exit=wedged）：开发板卡死，
#     本次运行停在这里（$script:BoardWedged，见下）。
#
# 整次运行无法取证时抛出 BoardInvalid 异常（消息以 "INVALID:" 开头），调用方写一行 INVALID 并停止：
# 开发板连不上、板上包的版本不是期望的版本、内核日志长度读不成数字、板锁被别人持有、找不到运行 reboot-wait.sh 的
# Git Bash、整板重启之后回不到 Windows。
# 整板重启之后回不来时另置 $script:BoardLost：此后的还原与复位不再发命令（每条都要等 ssh 超时），结果行写明要手工
# 还原的项与原值。
#
# 开关账本：判据的 Switches 写过、还没还原到原值的开关记在板锁目录同级的 switch-ledger.txt（Get-BoardSwitchLedgerPath）。
# 组首改一个开关之前记一行，组末还原读回等于账本里的原值时删掉这一行；同一个开关已在账本里时不再记（保留最早的原值：
# 没还原成时后面再读到的"原值"是残留）。运行器在探测之后、第一组之前与放板锁之前各核一次账本（Repair-BoardSwitchLedger）：
# 只核账本里的开关，别的注册表值一概不碰、不报；当前值等于原值的删掉不报；不等的复位到原值，记一行 INFO
# run.switch.<值名>（原文以 WARN switch <Scope>\<值名> left set to <当前值> 开头）。理由：组末还原失败、或运行器被强行
# 结束而没走到组末时，值留在板上；下一次运行把残留当作原值读回，还原之后残留就一直留着。
#
# 失联救回：判据的开关写到板上、开发板又回不来时，账本里的开关往往就是它回不来的原因（注入的开关让每次开机都蓝屏，
# 每次开机只有 30～60 秒 ssh 连得上，等稳定开机永远等不到）。发不出重启就等不到能发重启的开机，所以回不来时先按
# 账本轮询开发板（Test-BoardReach，每次连接超时数秒，最长 $script:BoardRescueSeconds）：ssh 一应答就先写回账本里的原值，
# 只写注册表（不要求会话 1、不重启 GPU 设备，ClassKey 一类经板上代理写），读回相符后删掉账本行，再照常
# reboot-wait.sh reboot 与 wait 等稳定开机。救回成功写一行 INFO run.switch.rescue 并清掉 $script:BoardLost，调用方
# （Invoke-BoardReboot、组末还原、Repair-BoardSwitchLedger）照常往下走；等不到应答才置失联并写一行 INVALID
# run.switch.rescue，列出还要手工改回的项。账本为空时不动开发板、行为与从前一样（见 Invoke-BoardSwitchRescue）。
# 三处入口：Invoke-BoardReboot 回不来、组末还原与批末 Repair-BoardSwitchLedger 遇到 $script:BoardLost、上板调度服务的
# -RescueSwitches（等开机之前先按账本还原）。
# PSRP 会话（缺省的 ssh 后端）：同一会话同一时刻只许一条流水线在跑，互斥靠会话对象自己持有的信号量，不靠调用方自觉——
# 并发发第二条管道时 PSRP 让后到的那条报 "Cannot invoke ... because the runspace is not in the Opened state"（中文：
# 无法调用管道，因为运行空间未处于"已打开"状态），两条都取不到输出。到时、Stop-Job、Receive-Job 抛错时一律关会话，
# 不留半开的运行空间；换会话重试一次，第二次仍失败时抛 BoardInvalid（两条报错原文都写进输出，切片判 INVALID）。

$script:BoardWork = 'C:\rock5t\tmp\board-run'
$script:BoardWorkFwd = 'C:/rock5t/tmp/board-run'
# 会话 1 的常驻代理（tools\board\lc\lc-agent.ps1）与它的投递脚本 lc-agent-run.ps1 所在目录：本文件按本文件的位置
# 求出仓库根，代理与投递脚本每次运行放一次。判据执行器 crit-board.sh 的 s1 用的是同一对文件与同一个板上目录。
$script:BoardExecRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
$script:BoardProbeErrLib = Join-Path $script:BoardExecRoot 'tools\lib\probe-err.ps1'
if (-not (Get-Command -Name Format-ProbeErrorLine -ErrorAction SilentlyContinue) -and (Test-Path -LiteralPath $script:BoardProbeErrLib -PathType Leaf)) {
  . $script:BoardProbeErrLib
}
$script:BoardLcDir = 'C:\rock5t\tmp\lc'
$script:BoardLcFwd = 'C:/rock5t/tmp/lc'
$script:BoardAgentState = $null    # 会话 1 的代理问过一次就记住：$null 还没问；@{ Ok = <bool>; Text = <原因或状态> }
$script:BoardNoise = [regex]'^\*\*|post-quantum|store now|upgraded|^#< CLIXML|^<Objs'
# GPU 设备的实例号，与 board-agent.ps1 的缺省相同。
$script:BoardGpuId = 'ACPI\RKCP3005\0'
$script:BoardLost = $false
# 这次运行发出过几次整板重启（Invoke-BoardReboot 每次发出前加一）：共享步骤的条件之一（Get-BoardShareKey），
# 重启之前那一次运行的证据不给重启之后的步骤用。
$script:BoardReboots = 0
# 窗口步骤取内核日志的间隔与次数上限（自测的假开发板不真等，靠上限收住）。
$script:BoardWindowPoll = 2
$script:BoardWindowMaxPolls = 200
# 开关账本的路径（各工作树共用一份，见 Get-BoardSwitchLedgerPath）：调用方取到锁之后用 Set-BoardSwitchLedger 记下，
# 失联救回（Invoke-BoardSwitchRescue）按它写回原值。空串表示这一批没有账本，救回不做。
$script:BoardLedger = ''
# 救回的时间窗（秒）与轮询间隔（毫秒）。ssh 一应答就动手，所以轮询只要够密到接住开机后 30～60 秒的窗口。
$script:BoardRescueSeconds = 900
$script:BoardRescuePollMs = 5000
# 正在救回：救回里会调 Invoke-BoardReboot，它回不来时又要救回，置真时不再套一层。
$script:BoardRescueActive = $false
# 救回成功时那一次重启的末行（WINDOWS UP …）：Invoke-BoardReboot 的返回值与结果行用它，不写失败那一次重启的末行。
$script:BoardRescueLast = ''

# 一组里某一步在开发板上结束不了（电脑一侧真超时、清理也没成功）时置为真：这一组的后续步骤不再运行，免得与被判超时、
# 仍在操作开发板的残余进程重叠。每组开始时清掉，见文件头“程序步骤的时限”。
$script:BoardStopGroup = $false

# 开发板卡死（GPU 卡住）：板上结束一步的进程树之后，有进程在终止已经发出之后仍退不掉（board-agent.ps1 写
# STEP-LEFT … state=stuck，或合成调用里后面几步写 exit=wedged）。这种进程的线程卡在内核里等 GPU，之后的步骤一碰 GPU
# 就接着挂到时限，GPU 设备重启与收尾的诊断也会挂住（板上实测：cts-video 的 CSG 终止超时之后整板空等了 3 个小时）。
# 置为非空（第一次的原因）之后：本组后续步骤不运行（同时置 BoardStopGroup），之后的组不写开关、不重启、不运行任何
# 步骤，各片记一行 INVALID <前缀>.board.wedged；欠下的 GPU 设备重启与整板重启都不做。收尾写一行 INFO run.wedged
# （INFO 不改已判切片的结论：卡死之前通过的切片照样算数），队列服务据此在取下一批之前重启开发板。
$script:BoardWedged = ''

# 复用同一运行空间多次调用 board-run.ps1 -Run 时复位执行层的全部批内可变状态。
function Reset-BoardExecState {
  $script:BoardAgentState = $null
  $script:BoardLost = $false
  $script:BoardReboots = 0
  $script:BoardStopGroup = $false
  $script:BoardWedged = ''
  $script:BoardLedger = ''
  $script:BoardRescueActive = $false
  $script:BoardRescueLast = ''
}

# 板上结束进程树的输出（run-step 的 STEP-TIMEOUT、step-kill 的 STEPKILL 之前的各行）里有退不掉的进程时记下开发板卡死，
# 并停下本组；返回合成的原因（第一次的原因留在 $script:BoardWedged），没有时返回空串。Where 写是哪一步。
function Test-BoardWedgedLeft {
  param([AllowEmptyCollection()][object[]]$Lines = @(), [string]$Where)
  $stuck = @($Lines | Where-Object { "$_" -match '^STEP-LEFT .*\bstate=stuck\b' } | ForEach-Object { "$_".Trim() })
  if (-not $stuck.Count) { return '' }
  $why = "$Where left $($stuck.Count) process(es) that did not exit after they were terminated ($($stuck -join '; '))"
  if (-not $script:BoardWedged) { $script:BoardWedged = $why }
  $script:BoardStopGroup = $true
  $why
}

# 开发板卡死的原因（第一次）；没有卡死时为空串。运行器经它读（执行层的批内状态在本文件的脚本作用域里）。
function Get-BoardWedged { "$script:BoardWedged" }
# 开发板是否已判失联（整板重启之后回不来，见下面 $script:BoardLost 一段）。运行器在提交点经它读（board-run.ps1 文件头
# “切片的提交”）：失联之后不再提交。
function Test-BoardLost { [bool]$script:BoardLost }

# 板上代理没有运行这一步时写的那一行（board-agent.ps1 的 run-step / run-steps）：步骤脚本不在、脚本点的包目录不在板上
# （上传没落地，板上是上一次的脚本）、脚本包不是这一次传的，或单步脚本的首行不是这一次的一次性标记（step-freshness）。
# 这一步没有运行，判据读到的空输出不能判 FAIL。没有时返回空串。
function Get-BoardAgentStepError {
  param([AllowEmptyCollection()][object[]]$Lines = @())
  $hit = @($Lines | Where-Object { "$_" -match '^ERROR (no step script |step script .* names a package directory that is not on the board|step bundle .* is not the one this call sent|no step bundle |step-freshness )' }) | Select-Object -First 1
  if ($hit) { "$hit".Trim() } else { '' }
}

function New-BoardInvalid([string]$Text) { [InvalidOperationException]::new("INVALID: $Text") }

# 任意文本按 UTF-8 写成小写十六进制，经 ssh 命令行传给 board-agent.ps1 时不需要转义。
function ConvertTo-BoardHex([string]$Text) { [Convert]::ToHexString([Text.Encoding]::UTF8.GetBytes($Text)).ToLowerInvariant() }

# 开发板 Windows 一侧的 ssh 主机名或别名：读环境变量 RK3588GPU_BOARD_HOST，不设时读旧名 RK3588GPU_BOARD；都没有时返回空串，
# 由调用方报错（不内置主机名）。
function Get-BoardDefaultHost {
  foreach ($v in @($env:RK3588GPU_BOARD_HOST, $env:RK3588GPU_BOARD)) { if ($v -and $v.Trim()) { return $v.Trim() } }
  ''
}
# 同一块开发板 Armbian 一侧的 ssh 主机名或别名：读环境变量 RK3588GPU_BOARD_LINUX_HOST，不设时返回空串。
function Get-BoardLinuxHost {
  if ($env:RK3588GPU_BOARD_LINUX_HOST -and $env:RK3588GPU_BOARD_LINUX_HOST.Trim()) { return $env:RK3588GPU_BOARD_LINUX_HOST.Trim() }
  ''
}

# ---- ssh 后端 ----
# 子进程（ssh、scp、bash、python）的输出一律按 UTF-8 解：板上一侧经 ssh 发出的命令先把输出编码设成 UTF-8
# （ConvertTo-BoardSshCommand），不再随电脑上这个进程有没有控制台、控制台是什么代码页而变。
function Invoke-BoardProcess {
  param([string]$Exe, [string[]]$ArgList, [int]$TimeoutSec)
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true; $psi.RedirectStandardInput = $true; $psi.UseShellExecute = $false
  $psi.StandardOutputEncoding = [Text.UTF8Encoding]::new($false); $psi.StandardErrorEncoding = [Text.UTF8Encoding]::new($false)
  $p = [Diagnostics.Process]::Start($psi)
  $p.StandardInput.Close()
  $o = $p.StandardOutput.ReadToEndAsync(); $e = $p.StandardError.ReadToEndAsync()
  if (-not $p.WaitForExit($TimeoutSec * 1000)) {
    try { $p.Kill($true) } catch { }
    return [pscustomobject]@{ TimedOut = $true; Exit = -1; Text = "$($o.Result)" }
  }
  $p.WaitForExit()
  [pscustomobject]@{ TimedOut = $false; Exit = $p.ExitCode; Text = "$($o.Result)`n$($e.Result)" }
}

# 经 ssh.exe 发给开发板的命令：开发板 ssh 的缺省 shell 是 PowerShell 7（tools\board\sdwin\README.md），先把它的
# 输出编码设成 UTF-8，这一设也把这次会话控制台的代码页改成 65001，命令里起的 pwsh（board-agent.ps1 等）与系统工具
# 继承它，输出都是 UTF-8，与电脑一侧按 UTF-8 解码（Invoke-BoardProcess）一致。不设时它们按板上的 OEM 代码页写：
# 英文系统 437 把 '—' 写成 '-'，中文系统 936 写成 A1 AA，电脑上按 UTF-8 解成两个替换字符（开发板 SD 卡系统实测，
# 没有 PSRP 子系统时每个板上动作都走这一路）。会话没有控制台时设置抛异常、被接住，命令照原样运行；退出码仍取命令
# 本身（-c 按最后一条命令定退出码，前缀不改变它）。PSRP 一路传的是对象，不经这里。
function ConvertTo-BoardSshCommand([string]$Command) {
  'try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }; ' + $Command
}

# ssh.exe 一次调用的结果整理成后端 Run 的返回行（Clean 筛掉 ssh 自己的杂讯行）。到时：首行 SSH-TIMEOUT after <秒> s，
# 其后是已有的输出。ssh 以 255 退出（连不上、认证失败、连接中途断开）而筛过之后没有一行非空时，只返回一行
# SSH-FAIL exit=255 no output：原先返回的是 stdout 与 stderr 之间那两行空行，调用方分不出"板上答了空"与"根本没连上"，
# 读数为空的判据于是判 FAIL（开发板 SD 卡系统实测：sshd 为用户生成令牌连续失败 8 分钟，ssh 不出一字、以 255 退出，
# 设备状态读成空串判了 FAIL）。这一行以 SSH- 开头，不是任何板上动作的回答前缀；读原文落盘的调用方见
# Get-BoardSshLost。255 而有输出时原样返回（那是 ssh 或板上写的原因）。
function Format-BoardSshResult {
  param($Result, [int]$TimeoutSec, [scriptblock]$Clean)
  if ($Result.TimedOut) { return @("SSH-TIMEOUT after $TimeoutSec s") + @(& $Clean $Result.Text) }
  $lines = @(& $Clean $Result.Text)
  if ($Result.Exit -eq 255 -and -not @($lines | Where-Object { "$_".Trim() }).Count) { return @('SSH-FAIL exit=255 no output') }
  $lines
}
# 后端回答里表示"这一调用没有到达开发板或没有回来"的第一行（SSH-TIMEOUT 或 SSH-FAIL），没有时返回空串。
function Get-BoardSshLost {
  param([AllowEmptyCollection()][object[]]$Lines = @())
  $hit = @($Lines | Where-Object { "$_" -match '^SSH-(TIMEOUT|FAIL) ' }) | Select-Object -First 1
  if ($hit) { "$hit".Trim() } else { '' }
}

# reboot-wait.sh 用 Git for Windows 的 bash 运行：PATH 里的 bash.exe 可能是 WSL 的入口，它不认 F:/… 写法的路径。
# GPUWIN_BASH 给出时用它（文件不在时报错）；否则从 git --exec-path（Git for Windows 是 <根>\mingw64\libexec\git-core）
# 逐级上溯三级，取第一个有 bin\bash.exe（再试 usr\bin\bash.exe）的目录。规则与 tools\pkg\build-batch.py 的
# find_git_bash、tools\test\test-crit-run.ps1 的 Find-GitBash 相同：找不到时抛出错误并写明搜索过的
# 目录，不退回 PATH 里的 bash。
function Find-BoardBash {
  if ($env:GPUWIN_BASH) {
    if (Test-Path -LiteralPath $env:GPUWIN_BASH -PathType Leaf) { return $env:GPUWIN_BASH }
    throw "GPUWIN_BASH=$env:GPUWIN_BASH does not exist"
  }
  $ep = try { "$(& git --exec-path 2>$null)".Trim() } catch { '' }
  if (-not $ep) { throw 'git --exec-path printed nothing (git not on PATH?); set GPUWIN_BASH to bash.exe' }
  $searched = [Collections.Generic.List[string]]::new()
  $d = Split-Path ([IO.Path]::GetFullPath($ep)) -Parent
  for ($i = 0; $i -lt 3 -and $d; $i++) {
    foreach ($rel in 'bin\bash.exe', 'usr\bin\bash.exe') {
      $p = Join-Path $d $rel
      if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
      $searched.Add($p)
    }
    $d = Split-Path $d -Parent
  }
  throw "Git Bash not found next to git --exec-path $ep; looked for: $($searched -join '; '); set GPUWIN_BASH to bash.exe"
}

function New-BoardSshBackend {
  param([string]$BoardHost = '', [string]$Root = '')
  if (-not $BoardHost) { $BoardHost = Get-BoardDefaultHost }
  if (-not $BoardHost) { throw (New-BoardInvalid 'no board host: pass -BoardHost <host> or set RK3588GPU_BOARD_HOST to the ssh host name or alias of the board') }
  $linuxHost = Get-BoardLinuxHost
  $opts = @('-o', 'ConnectTimeout=15', '-o', 'ServerAliveInterval=15', '-o', 'ServerAliveCountMax=12', '-o', 'BatchMode=yes', '-o', 'LogLevel=ERROR')
  $noise = $script:BoardNoise
  $clean = { param($text) @("$text" -split "`n" | ForEach-Object { $_.TrimEnd("`r") } | Where-Object { -not $noise.IsMatch($_) }) }.GetNewClosure()
  # 只在连接阶段超时的时候重试：命令已经在板上开始运行之后再发一遍，会把有副作用的动作做两次。
  $retry = {
    param([string]$Exe, [string[]]$ArgList, [int]$TimeoutSec)
    $r = $null
    foreach ($i in 1..3) {
      $r = Invoke-BoardProcess $Exe $ArgList $TimeoutSec
      if ($r.Text -match 'connect to host.*timed out') { Start-Sleep -Seconds 10; continue }
      break
    }
    $r
  }.GetNewClosure()
  try { $bash = Find-BoardBash } catch { throw (New-BoardInvalid "the reboot step cannot run: $($_.Exception.Message)") }
  $rw = (Join-Path $Root 'tools\board\reboot-wait.sh').Replace('\', '/')
  # reboot-wait.sh 不内置主机名：两侧的主机名写在子命令之前显式传给它（Armbian 一侧没有时不传，它就不探测 Armbian）。
  $rwArgs = @($rw, '--board-host', $BoardHost) + $(if ($linuxHost) { @('--linux-host', $linuxHost) } else { @() })
  $linkr = if ($env:GPUWIN_LINKR) { $env:GPUWIN_LINKR } else { Join-Path (Split-Path $Root -Parent) 'edk2-rock5t\tools\linkr.py' }
  # 缺省自动探测 PS7 原生 PSRP 持久 SSH 会话（GPUWIN_PSRP=0 或 GPUWIN_SSH_LEGACY=1 禁用），消除每步约 4 s 握手与冷启。
  # 连接建立失败（如板上尚未运行 enable-psrp.ps1）时自动回退 ssh.exe；整板重启前主动释放会话。
  $psrp = @{
    Enabled = ($env:GPUWIN_PSRP -ne '0' -and $env:GPUWIN_SSH_LEGACY -ne '1')
    Session = $null
    # 同一会话同一时刻只许一条流水线（见 $invokePsrp）：互斥放在会话对象一侧，并发调用在这里排队，不靠调用方自觉。
    Lock    = [System.Threading.SemaphoreSlim]::new(1, 1)
    Failed  = $false
    Options = @{
      ConnectTimeout      = '15'
      ServerAliveInterval = '15'
      ServerAliveCountMax = '12'
      BatchMode           = 'yes'
      LogLevel            = 'ERROR'
    }
  }
  $closePsrp = {
    if ($null -ne $psrp.Session) {
      try { Remove-PSSession -Session $psrp.Session -ErrorAction SilentlyContinue } catch { }
      $psrp.Session = $null
    }
  }.GetNewClosure()
  $getPsrp = {
    if (-not $psrp.Enabled -or $psrp.Failed) { return $null }
    if ($null -ne $psrp.Session -and $psrp.Session.State -eq 'Opened') { return $psrp.Session }
    & $closePsrp
    try {
      $psrp.Session = New-PSSession -HostName $BoardHost -SSHTransport -Options $psrp.Options -ErrorAction Stop
      return $psrp.Session
    } catch {
      $psrp.Failed = $true
      $psrp.Session = $null
      return $null
    }
  }.GetNewClosure()
  # 关会话要排在正在跑的那条流水线后面：Reboot 与运行器在组末调 Close 时，若一条管道还在会话里，直接 Remove-PSSession
  # 会把它的运行空间从底下抽走，那条管道随后以“运行空间未处于已打开状态”报错。等不到锁时照旧关（重启前必须关掉），
  # 这条路径只在整次运行收尾或重启前走，之后的管道由 $getPsrp 重建。
  $closePsrpSafe = {
    $got = $psrp.Lock.Wait(300000)
    try { & $closePsrp } finally { if ($got) { [void]$psrp.Lock.Release() } }
  }.GetNewClosure()

  # RunAgent 是 GetNewClosure 的闭包，读不到脚本级变量：先取到局部变量，随闭包一起捕获。
  $agentBlock = $script:BoardAgentPsrpBlock
  # 一条流水线：取一条打开着的会话、经 -AsJob 发出去、等到输出。抛错（Invoke-Command / Wait-Job / Stop-Job /
  # Receive-Job）一律先关会话再往上抛：留着状态不明的运行空间，下一条管道只会接着报“运行空间未处于已打开状态”。
  $invokePsrpOnce = {
    param([scriptblock]$Script, [object[]]$ArgList, [int]$TimeoutSec)
    $s = & $getPsrp
    if ($null -eq $s) { return $null }
    $job = $null
    try {
      $job = Invoke-Command -Session $s -ScriptBlock $Script -ArgumentList $ArgList -AsJob -ErrorAction Stop
      $done = Wait-Job -Job $job -Timeout $TimeoutSec
      if ($null -eq $done) {
        try { Stop-Job -Job $job -ErrorAction SilentlyContinue } catch { }
        try { Remove-Job -Job $job -Force -ErrorAction SilentlyContinue } catch { }
        & $closePsrp
        return [pscustomobject]@{ TimedOut = $true; Lines = @("SSH-TIMEOUT after $TimeoutSec s") }
      }
      $out = @(Receive-Job -Job $job -ErrorAction Continue 2>&1 | ForEach-Object { foreach ($x in @($_)) { "$x" } })
      # 作业自己失败（运行空间被并发占用、会话断了）时 Receive-Job 只把那段报错当输出交回来，不抛异常：
      # 这里按作业状态补判一次，否则那行报错会被当成命令的正常输出存进证据（blender 的 *-klog.txt 就是这样）。
      $jobErr = if ($job.State -eq 'Failed' -and $job.ChildJobs.Count) { "$($job.ChildJobs[0].JobStateInfo.Reason)" } else { '' }
      try { Remove-Job -Job $job -Force -ErrorAction SilentlyContinue } catch { }
      $job = $null
      if ($jobErr) { & $closePsrp; throw $jobErr }
      if ($s.State -ne 'Opened') { & $closePsrp }
      return [pscustomobject]@{ TimedOut = $false; Lines = @(& $clean ($out -join "`n")) }
    } catch {
      if ($null -ne $job) { try { Remove-Job -Job $job -Force -ErrorAction SilentlyContinue } catch { } }
      & $closePsrp
      throw
    }
  }.GetNewClosure()
  $invokePsrp = {
    param([scriptblock]$Script, [object[]]$ArgList, [int]$TimeoutSec)
    if (-not $psrp.Enabled -or $psrp.Failed) { return $null }
    # 同一会话同一时刻只许一条流水线：并发时后到的在这里排队，前一条的 Wait-Job 到时会关会话，队列不会无限等下去。
    # 排队上限取本条超时加 20 分钟（一次长步骤的上限），到点仍排不上时当会话卡死处理：关会话、按超时返回。
    $lockMs = ([Math]::Max($TimeoutSec, 60) + 1200) * 1000
    $locked = $psrp.Lock.Wait($lockMs)
    if (-not $locked) {
      & $closePsrp
      return [pscustomobject]@{ TimedOut = $true; Lines = @("SSH-TIMEOUT after $TimeoutSec s (the PSRP session stayed busy for $([Math]::Round($lockMs / 1000)) s)") }
    }
    try {
      $first = ''
      try { return (& $invokePsrpOnce $Script $ArgList $TimeoutSec) }
      catch { $first = "$($_.Exception.Message)" }
      # 会话报错（运行空间未打开、连接断了）时换一条会话重试一次：Handshake 与每次管道都只用这一次尝试的结果，
      # 第二次仍失败才算本次运行取证失效。
      if ($psrp.Failed) { return $null }
      try { return (& $invokePsrpOnce $Script $ArgList $TimeoutSec) }
      catch {
        $second = "$($_.Exception.Message)"
        $what = "$Script".Trim()
        if ($what.Length -gt 80) { $what = $what.Substring(0, 80) + '…' }
        throw (New-BoardInvalid ("the PSRP session failed twice on '$what': $first; after a new session: $second"))
      }
    } finally {
      [void]$psrp.Lock.Release()
    }
  }.GetNewClosure()
  @{
    Name             = "ssh $BoardHost"
    CompressKlog     = ($env:GPUWIN_KLOG_PLAIN -ne '1')
    SupportsKjudge   = ($env:GPUWIN_KLOG_KEEP_ALL -ne '1' -and $env:GPUWIN_KJUDGE -ne '0')
    SupportsKlogCap  = ($env:GPUWIN_KLOG_CAP -ne '0')
    SupportsBatchLogs = ($env:GPUWIN_BATCH_LOGS -ne '0')
    SupportsLcBatch  = ($env:GPUWIN_LC_BATCH -ne '0')
    CanDesktopReady  = $true
    FaultsUploaded   = $false
    Psrp             = $psrp.Enabled
    Close            = $closePsrpSafe
    Run              = {
      param([string]$Command, [int]$TimeoutSec = 60)
      if ($psrp.Enabled -and -not $psrp.Failed) {
        $pr = & $invokePsrp { param($c) Invoke-Expression $c 2>&1 | ForEach-Object { foreach ($x in @($_)) { "$x" } } } @($Command) $TimeoutSec
        if ($null -ne $pr) { return $pr.Lines }
      }
      $r = & $retry 'ssh' ($opts + @($BoardHost, (ConvertTo-BoardSshCommand $Command))) $TimeoutSec
      Format-BoardSshResult -Result $r -TimeoutSec $TimeoutSec -Clean $clean
    }.GetNewClosure()
    RunAgent         = {
      param([string]$AgentPath, [string]$Action, [string[]]$Rest, [int]$TimeoutSec = 60, [string]$EnvText = '')
      if (-not $psrp.Enabled -or $psrp.Failed) { return $null }
      $pr = & $invokePsrp $agentBlock @($AgentPath, $Action, $Rest, $EnvText) $TimeoutSec
      if ($null -eq $pr) { return $null }
      , $pr.Lines
    }.GetNewClosure()
    # Put/Get 失败不再静默（约定见文件头）：scp 返回码非 0 或连接超时时返回一行 ERROR …，成功时什么也不返回。
    # 需要"没落地就不跑"的调用点（步骤脚本 2257、合批包、板上代理）用返回值判 INVALID；其余调用点没有赋值，
    # 这一行会作为控制台输出留下来（以前是 $null = …，失败完全没有痕迹）。
    Put     = {
      param([string]$Local, [string]$Remote)
      $r = & $retry 'scp' (@('-q') + $opts + @($Local, "${BoardHost}:$Remote")) 120
      if (-not $r.TimedOut -and $r.Exit -eq 0) { return }
      $why = @(& $clean $r.Text) | Where-Object { "$_".Trim() } | Select-Object -Last 1
      "ERROR put local=$Local remote=$Remote rc=$(if ($r.TimedOut) { 'timeout' } else { "$($r.Exit)" })$(if ($why) { ": $(Format-BoardClip $why 200)" })"
    }.GetNewClosure()
    Get     = {
      param([string]$Remote, [string]$Local)
      $r = & $retry 'scp' (@('-q') + $opts + @("${BoardHost}:$Remote", $Local)) 120
      if (-not $r.TimedOut -and $r.Exit -eq 0) { return }
      $why = @(& $clean $r.Text) | Where-Object { "$_".Trim() } | Select-Object -Last 1
      "ERROR get local=$Local remote=$Remote rc=$(if ($r.TimedOut) { 'timeout' } else { "$($r.Exit)" })$(if ($why) { ": $(Format-BoardClip $why 200)" })"
    }.GetNewClosure()
    Sleep   = { param([int]$Seconds) Start-Sleep -Seconds $Seconds }
    SleepMs = { param([int]$Milliseconds) Start-Sleep -Milliseconds $Milliseconds }
    # 开发板是否应答（失联救回 Invoke-BoardSwitchRescue 用它轮询）：reboot-wait.sh now 只读开机时刻，脚本里的 ssh
    # 连接超时是 3 秒，开发板不在时数秒就返回；经 Run 走的是后端自己的 ConnectTimeout=15 与三次重试，一次要一分多钟。
    Reach   = {
      param([int]$TimeoutSec = 45)
      $r = Invoke-BoardProcess $bash ($rwArgs + @('now')) $TimeoutSec
      (-not $r.TimedOut) -and ($r.Exit -eq 0)
    }.GetNewClosure()
    # 与 tools\board\crit-board.sh 的整板重启同一做法：reboot-wait.sh 记下开机时刻与发出时刻并重启，再等本次开机且
    # 会话 1 已登录；退出码 2 表示进了 Armbian，经 Armbian 一侧的主机切回 Windows 再等一次（只在给了这台主机时探测，见文件头）。
    # reboot 一步没有确认发出时不再等 wait，Code 取它的退出码（3 连不上、4 没有 BootNext 行、124 超时），Lines 带上它的原文。
    Reboot = {
      param([int]$TimeoutSec = 600)
      & $closePsrpSafe
      $lines = [Collections.Generic.List[string]]::new()
      $a = Invoke-BoardProcess $bash ($rwArgs + @('reboot')) 120
      $lines.AddRange([string[]](& $clean $a.Text))
      if ($a.TimedOut -or $a.Exit -ne 0) {
        return [pscustomobject]@{ Code = $(if ($a.TimedOut) { 124 } else { $a.Exit }); Lines = @($lines | Where-Object { $_ }) }
      }
      $w = Invoke-BoardProcess $bash ($rwArgs + @('wait', "$TimeoutSec")) ($TimeoutSec + 60)
      $lines.AddRange([string[]](& $clean $w.Text))
      if ($w.Exit -eq 2 -and $linuxHost) {
        $x = Invoke-BoardProcess 'ssh' ($opts + @($linuxHost, 'sync; rock5t-boot windows')) 90
        $lines.AddRange([string[]](& $clean $x.Text))
        $w = Invoke-BoardProcess $bash ($rwArgs + @('wait', "$TimeoutSec")) ($TimeoutSec + 60)
        $lines.AddRange([string[]](& $clean $w.Text))
      }
      [pscustomobject]@{ Code = $(if ($w.TimedOut) { 1 } else { $w.Exit }); Lines = @($lines | Where-Object { $_ }) }
    }.GetNewClosure()
    Snap   = {
      param([string]$Local)
      if ($env:GPUWIN_CAPTURE_CMD -and $env:GPUWIN_CAPTURE_CMD.Trim()) {
        $cmdLine = $env:GPUWIN_CAPTURE_CMD.Replace('{out}', $Local)
        $r = Invoke-BoardProcess 'pwsh' @('-NoProfile', '-Command', $cmdLine) 60
        return "capture-cmd exit $($r.Exit)$(if ($r.TimedOut) { ' (timed out after 60 s)' }): $((@(& $clean $r.Text) | Where-Object { $_ } | Select-Object -Last 1))"
      }
      $r = Invoke-BoardProcess 'python' @('-I', $linkr, 'snap', $Local) 60
      "linkr.py exit $($r.Exit)$(if ($r.TimedOut) { ' (timed out after 60 s)' }): $((@(& $clean $r.Text) | Where-Object { $_ } | Select-Object -Last 1))"
    }.GetNewClosure()
  }
}

# ---- 小工具 ----
# 当前单调时刻（毫秒）：单测后端给出 ClockMs 时走模拟时钟，其余走 Stopwatch 单调时钟。
function Get-BoardNowMs([hashtable]$Backend) {
  if ($Backend -and $Backend.ContainsKey('ClockMs') -and $null -ne $Backend['ClockMs']) {
    return [double](& $Backend['ClockMs'])
  }
  ([Diagnostics.Stopwatch]::GetTimestamp() * 1000.0) / [Diagnostics.Stopwatch]::Frequency
}
# 毫秒级等待：优先走后端的 SleepMs（支持亚秒轮询与模拟时钟推进），缺省退回后端的 Sleep（兼容旧假开发板）。
function Wait-BoardMs([hashtable]$Backend, [int]$Milliseconds) {
  if ($Milliseconds -le 0) { return }
  if ($Backend -and $Backend.ContainsKey('SleepMs') -and $null -ne $Backend['SleepMs']) {
    & $Backend['SleepMs'] $Milliseconds
    return
  }
  if ($Backend -and $Backend.ContainsKey('Sleep') -and $null -ne $Backend['Sleep']) {
    $sec = [Math]::Max(1, [int][Math]::Ceiling($Milliseconds / 1000.0))
    & $Backend['Sleep'] $sec
    return
  }
  Start-Sleep -Milliseconds $Milliseconds
}
# 输出里第一条以 Prefix 开头的行去掉前缀之后的部分；没有时返回 $null。
function Get-BoardValue([string[]]$Lines, [string]$Prefix) {
  foreach ($l in $Lines) { if ("$l".StartsWith($Prefix)) { return "$l".Substring($Prefix.Length).Trim() } }
  $null
}
# PSRP 会话里调用板上代理的脚本块。参数按命令行的语义交给代理（与 ssh 后端的 pwsh -File 一致）：数组展开
# （& $p $act @argv）不把 '-Off' 认作参数名，而当成位置参数的值，带具名参数的动作（kread、wait-klog、step-kill …）
# 因此在板上报"找不到接受自变量 '-Off' 的位置参数"，开批时读不了内核日志，整次判 INVALID。参数在
# Invoke-BoardAgent 里已按 ^[A-Za-z0-9._:\/,-]+$ 核过，拼成一行再 Invoke-Expression 不会被注入。
# 代理有的输出是整个数组一个对象（Read-StepOutput 的 , $lines）：pwsh -File 打到标准输出时逐元素成行，在 PSRP 里
# "$_" 会把它用空格连成一行（一批 vkray、cmat 的 RESULT 行因此不在行首，判 FAIL），所以逐元素转成字符串。
# 参数值一律加单引号，只有参数名（-字母开头）不加：不加引号时 run-steps 的 -Names a,b,c 按命令语法成了数组，绑到
# [string] 是 "a b c"，多步合批一步都对不上（一批 DPA-TC-CONN:stop-lines 判 INVALID）；'-5' 这样的负数加了
# 引号仍按值绑定。字符集已核过、没有单引号，照样按 '' 转义。
# -Env 是给代理进程设环境变量用的（第四段）：单步上传的一次性标记走 $env:BOARD_STEP_NONCE，不加命令行参数——
# 板端老代理天然忽略它（不会因为不认识的参数报绑定错），命令文本也保持原来的形状。
$script:BoardAgentPsrpBlock = {
  param($p, $act, $argv, $envText)
  # $envText 形如 'BOARD_STEP_NONCE=<十六进制>'（多项用 ';' 接）：PSRP 传字符串，不传哈希表，免去反序列化的差异。
  if ($envText) { foreach ($kv in ("$envText" -split ';')) { if ($kv) { $k, $v = $kv -split '=', 2; Set-Item -LiteralPath "env:$k" -Value "$v" } } }
  $q = @(@($argv) | ForEach-Object { if ("$_" -match '^-[A-Za-z][A-Za-z0-9]*$') { "$_" } else { "'" + ("$_" -replace "'", "''") + "'" } })
  Invoke-Expression ("& '{0}' {1} {2}" -f $p, $act, ($q -join ' ')) 2>&1 | ForEach-Object { foreach ($x in @($_)) { "$x" } }
}
function Invoke-BoardAgent {
  param([hashtable]$Backend, [string]$Action, [string[]]$Rest = @(), [int]$TimeoutSec = 60, [hashtable]$Env = @{})
  # run-steps 把几步的名字与时限用逗号连成一个参数，逗号因此是允许的字符（名字里不会有逗号）
  foreach ($a in $Rest) { if ($a -notmatch '^[A-Za-z0-9._:\\/,-]+$') { throw "board-exec: agent argument '$a' has a character that is not allowed" } }
  # 变量名与值都核过再拼进 ssh 命令行（值只允许 ^[A-Za-z0-9._:\/,=-]+$：标记是十六进制，别的用处以后要加先过这里）
  foreach ($k in @($Env.Keys)) {
    if ($k -notmatch '^[A-Za-z][A-Za-z0-9_]*$') { throw "board-exec: agent environment name '$k' is not allowed" }
    if ("$($Env[$k])" -notmatch '^[A-Za-z0-9._:\/,=-]*$') { throw "board-exec: agent environment value for '$k' has a character that is not allowed" }
  }
  $pairs = @($Env.Keys | ForEach-Object { "$_=$($Env[$_])" })
  $envText = ($pairs -join ';')
  if ($Backend.ContainsKey('RunAgent') -and $null -ne $Backend.RunAgent) {
    $pr = & $Backend.RunAgent "$script:BoardWork\board-agent.ps1" $Action $Rest $TimeoutSec $envText
    if ($null -ne $pr) { return @($pr) }
  }
  $pre = ''
  foreach ($kv in $pairs) { $kB, $vB = $kv -split '=', 2; $pre += "`$env:$kB = '$vB'; " }
  $cmd = ($pre + "pwsh -NoProfile -File $script:BoardWork\board-agent.ps1 $Action $($Rest -join ' ')").TrimEnd()
  @(& $Backend.Run $cmd $TimeoutSec)
}
# 开发板是否应答（失联救回的轮询用它问一次）：优先走后端的 Reach（ssh 后端是 reboot-wait.sh now，连接超时 3 秒），
# 没有它时经板上代理问一次 now（自测后端）。任何异常都当不应答，不往上抛：调用方是救回的轮询。
function Test-BoardReach {
  param([hashtable]$Backend, [int]$TimeoutSec = 45)
  if ($null -ne $Backend -and $Backend.ContainsKey('Reach') -and $null -ne $Backend['Reach']) {
    try { return [bool](& $Backend.Reach $TimeoutSec) } catch { return $false }
  }
  try {
    $raw = @(Invoke-BoardAgent $Backend 'now' @() $TimeoutSec)
    return [bool]@($raw | Where-Object { "$_" -match '^NOW\s' }).Count
  } catch { return $false }
}
# 步骤进程号：run-step 的首行 STEP-START 与它写进板上的 step.pid 是同一个号（Start-Process -PassThru 的 Id）。
function Get-BoardStepPid([string[]]$Lines) {
  foreach ($l in $Lines) { if ("$l" -match '^STEP-START pid=(\d+)$') { return $Matches[1] } }
  ''
}
# 电脑一侧真超时时，另开一次 ssh 结束板上这一步的进程树：board-agent.ps1 的 step-kill 给了 -StepPid 就用它，否则读板上
# 的 step.pid。Ok 为真表示这一步的进程树已经不在了——结束成功、或它本来就不在；为假时 Text 写原因。原文写进 File（给了时）。
function Stop-BoardStepTree {
  param([hashtable]$Backend, [string]$StepPid = '', [string]$File = '', [int]$TimeoutSec = 120)
  $rest = @()
  if ($StepPid) { $rest = @('-StepPid', $StepPid) }
  $raw = @(Invoke-BoardAgent $Backend 'step-kill' $rest $TimeoutSec)
  if ($File) { Save-BoardLines $File $raw }
  if ($lost = Get-BoardSshLost $raw) { return [pscustomobject]@{ Ok = $false; Text = "the cleanup could not be sent to the board ($lost)" } }
  $wedged = Test-BoardWedgedLeft -Lines $raw -Where "the step with process $(if ($StepPid) { $StepPid } else { '(step.pid)' })"
  if ($wedged) { return [pscustomobject]@{ Ok = $false; Text = "the board is wedged: $wedged" } }
  $line = "$(@($raw | Where-Object { "$_" -match '^STEPKILL ' }) | Select-Object -First 1)"
  if ($line -match '^STEPKILL gone pid=(\d+)$') { return [pscustomobject]@{ Ok = $true; Text = "the process $($Matches[1]) was no longer running ($line)" } }
  if ($line -match '^STEPKILL pid=(\d+) killed=(\d+) ended=(\w+)$') {
    if ($Matches[3] -ceq 'yes') { return [pscustomobject]@{ Ok = $true; Text = "$line" } }
    return [pscustomobject]@{ Ok = $false; Text = "$line" }
  }
  if ($line -match '^STEPKILL nopid$') { return [pscustomobject]@{ Ok = $false; Text = 'the board has no step.pid and no -StepPid was given, so nothing could be ended' } }
  [pscustomobject]@{ Ok = $false; Text = "the board gave no STEPKILL line: '$(@($raw | Select-Object -First 1))'" }
}
function Save-BoardLines([string]$Path, [string[]]$Lines) {
  New-Item -ItemType Directory -Force (Split-Path $Path -Parent) | Out-Null
  [IO.File]::WriteAllLines($Path, [string[]]@($Lines))
}
function New-BoardLine([string]$Verdict, [string]$Id, [string]$Text) { [pscustomobject]@{ Verdict = $Verdict; Id = $Id; Text = $Text } }

# ---- 板锁 ----
# 与现有的 bash 上板脚本共用同一把锁：锁是一个目录（建目录是原子的），里面的 owner 文件每行 <键>=<值>，
# 键是 name、start（纪元秒）、minutes、purpose。锁目录由环境变量 GPUWIN_BOARD_LOCK 给出；不给时是主工作树下的
# tmp\e628\board.lock（各工作树共用主工作树的那一个）。同级有 BOARD-DEAD 文件时开发板已判定失联，不取锁。
# 本函数不排队：锁被别人持有时立即返回，由调用方停下并写出持有者。
# 环境变量 GPUWIN_BOARD_LOCK_HOLDER=<持有者> 表示上级进程已经以这个身份持锁，本程序在它的批次里运行：持有者就是它时
# 不再取锁、结束时也不放锁（判据执行器另以这个身份 extend），锁空着或被别人持有时拒绝并写出两边的持有者。持有者的
# 写法与 tools\board\board-lock.sh 相同（Get-BoardLockHolder）：名字，owner 有非空的 id= 行时是 名字@标识。继承只看
# 持有者是否逐字相同（区分大小写），不看 start 与 minutes：上级续期会改这两项。理由：这个变量的含义是上级已持锁，
# 与事实不符说明上级的不变式已破，各自取锁会让两个操作者交错。
# -ProbeRoot 不给时 Upload 所相对的目录：-PackageDir 形如 <工作树>\out\<时间>、且那棵工作树有 mesa\tests\out 时取它，
# 否则取 -Root 下的 mesa\tests\out。理由：驱动包与测试程序都由打包工作树编出（tools\pkg\build-total.sh 在那棵树里
# 运行 build-tests.ps1），从主工作树取会传上去它那里已过时的程序（开发板上会因此判出假 FAIL）。
function Get-BoardProbeRoot([string]$Root, [string]$PackageDir = '') {
  if ($PackageDir) {
    $out = Split-Path ([IO.Path]::GetFullPath($PackageDir)) -Parent
    if ((Split-Path $out -Leaf) -ieq 'out') {
      $tests = Join-Path (Split-Path $out -Parent) 'mesa\tests\out'
      if (Test-Path -LiteralPath $tests -PathType Container) { return $tests }
    }
  }
  Join-Path $Root 'mesa\tests\out'
}
# Upload 从板上已装的包里取（上板只有包一条渠道，出包见 tools\pkg\build-batch.py --package）：
#   <架构>/<程序>.exe（{arch} 已展开）：arm64 在包根，x64、x86 在 probe-x64\、probe-x86\（同 tools\build.ps1 的
#   Add-ProbeList）；不带架构段的 <程序>.exe 按包根；其余（数据文件）在包内 data\<路径>。返回包内的相对路径（\ 分隔）。
function Get-BoardUploadMember([string]$Rel) {
  $r = $Rel.Replace('/', '\').TrimStart('\')
  if ($r -match '(?i)^(arm64|x64|x86)\\([^\\]+\.exe)$') {
    $a = $Matches[1].ToLowerInvariant()
    if ($a -eq 'arm64') { return $Matches[2] }
    return "probe-$a\$($Matches[2])"
  }
  if ($r -match '(?i)^[^\\]+\.exe$') { return $r }
  "data\$r"
}
# 把 Upload 要的文件从板上已装的包复制到 {stage}\<Rel>（板上本地复制，不经网络传）。成功返回空串；包里没有这个成员
# 或复制失败时返回原因（调用方记 INVALID '<前缀>.upload'）。$Done 记本批已复制过的 Rel，同一文件只复制一次。
function Copy-BoardUploadFromPackage([hashtable]$Backend, [hashtable]$Facts, [string]$Rel, [hashtable]$Done = $null) {
  if ($Done -and $Done.ContainsKey($Rel)) { return '' }
  $pkg = "$($Facts['package.dir'])"
  if (-not $pkg) { return "the board has no installed package (package.dir is empty), so $Rel cannot be taken from it" }
  $member = Get-BoardUploadMember $Rel
  $src = "$pkg\$member"
  $dst = "$script:BoardWork\stage\$($Rel.Replace('/', '\'))"
  $q = { param([string]$x) "'" + $x.Replace("'", "''") + "'" }
  $cmd = "if (Test-Path -LiteralPath $(& $q $src) -PathType Leaf) { New-Item -ItemType Directory -Force $(& $q (Split-Path $dst -Parent)) | Out-Null; " +
    "Copy-Item -LiteralPath $(& $q $src) -Destination $(& $q $dst) -Force; 'UPLOAD ok' } else { 'UPLOAD missing' }"
  $out = @(& $Backend.Run $cmd 120 | ForEach-Object { "$_" })
  if ($out -contains 'UPLOAD ok') {
    if ($Done) { $Done[$Rel] = $true }
    return ''
  }
  if ($out -contains 'UPLOAD missing') {
    return "the installed package $pkg has no $member (the package is complete by design: see provenance.json of that package for why it is missing)"
  }
  "copying $src to $dst on the board failed: $(($out | Select-Object -Last 2) -join ' | ')"
}
# 环境变量 RK3588GPU_NO_LOCK=1，或 tools\board\board-lock.sh 不在场时不加锁；在场且未设时行为不变。
function Test-BoardLockEnabled([string]$Root = '') {
  if ($env:RK3588GPU_NO_LOCK -eq '1') { return $false }
  $base = if ($Root) { $Root } else { $script:BoardExecRoot }
  if (Test-Path -LiteralPath (Join-Path $base 'tools\board\board-lock.sh') -PathType Leaf) { return $true }
  if ($Root -and $Root -ne $script:BoardExecRoot) {
    return (Test-Path -LiteralPath (Join-Path $script:BoardExecRoot 'tools\board\board-lock.sh') -PathType Leaf)
  }
  $false
}
# 不加锁时派生默认证据与开关账本路径的根目录：在 git 仓库里取主工作树，不在 git 仓库里退回 $Root。
function Get-BoardStateRoot([string]$Root) {
  $common = try { "$(& git -C $Root rev-parse --path-format=absolute --git-common-dir 2>$null)".Trim() } catch { '' }
  if ($common) { return (Split-Path $common -Parent) }
  $Root
}
function Get-BoardLockDir([string]$Root) {
  if ($env:GPUWIN_BOARD_LOCK) { return $env:GPUWIN_BOARD_LOCK }
  $common = "$(& git -C $Root rev-parse --path-format=absolute --git-common-dir 2>$null)".Trim()
  if (-not $common) { throw 'board-exec: cannot find the main work tree for the board lock; set GPUWIN_BOARD_LOCK' }
  Join-Path (Split-Path $common -Parent) 'tmp\e628\board.lock'
}
function Read-BoardLockOwner([string]$Dir) {
  $h = @{}
  $f = Join-Path $Dir 'owner'
  if (Test-Path -LiteralPath $f) { foreach ($l in [IO.File]::ReadAllLines($f)) { if ($l -match '^([a-z]+)=(.*)$') { $h[$Matches[1]] = $Matches[2] } } }
  $h
}
# 锁的持有者，与 board-lock.sh 的 holder 同一种写法：名字，owner 里有非空的 id= 行时是 名字@标识。
function Get-BoardLockHolder([hashtable]$Owner) {
  if ($Owner['id']) { return "$($Owner['name'])@$($Owner['id'])" }
  "$($Owner['name'])"
}
function Enter-BoardLock {
  param([string]$Dir, [string]$Name, [int]$Minutes, [string]$Purpose, [string]$Root = '')
  if (-not (Test-BoardLockEnabled $Root)) {
    $why = if ($env:RK3588GPU_NO_LOCK -eq '1') { 'RK3588GPU_NO_LOCK=1' } else { 'tools\board\board-lock.sh not present' }
    return [pscustomobject]@{ Ok = $true; Inherited = $false; Skipped = $true; Text = "board lock skipped ($why)" }
  }
  $dead = Join-Path (Split-Path $Dir -Parent) 'BOARD-DEAD'
  if (Test-Path -LiteralPath $dead) { return [pscustomobject]@{ Ok = $false; Inherited = $false; Text = "the board is marked dead ($dead)" } }
  # 上级已持锁时只核对持有者：不再建锁目录，也不写 owner。
  $up = $env:GPUWIN_BOARD_LOCK_HOLDER
  if ($up) {
    if (Test-Path -LiteralPath $Dir) {
      $o = Read-BoardLockOwner $Dir
      $who = Get-BoardLockHolder $o
      if ($who -ceq $up) { return [pscustomobject]@{ Ok = $true; Inherited = $true; Text = "inherited from '$up'" } }
      return [pscustomobject]@{ Ok = $false; Inherited = $false; Text = "GPUWIN_BOARD_LOCK_HOLDER is '$up' but the board lock is held by '$who' ($($o['purpose']))" }
    }
    return [pscustomobject]@{ Ok = $false; Inherited = $false; Text = "GPUWIN_BOARD_LOCK_HOLDER is '$up' but the board lock is free" }
  }
  New-Item -ItemType Directory -Force (Split-Path $Dir -Parent) | Out-Null
  # New-Item 在目录已经存在时报错：建成功的那一方拿到锁。
  try { $null = New-Item -ItemType Directory -Path $Dir -ErrorAction Stop }
  catch {
    $o = Read-BoardLockOwner $Dir
    return [pscustomobject]@{ Ok = $false; Inherited = $false; Text = "the board lock is held by '$($o['name'])' ($($o['purpose'])); lock directory $Dir" }
  }
  $start = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
  [IO.File]::WriteAllText((Join-Path $Dir 'owner'), "name=$Name`nstart=$start`nminutes=$Minutes`npurpose=$Purpose`n")
  [pscustomobject]@{ Ok = $true; Inherited = $false; Text = "acquired by $Name for $Minutes min" }
}
function Exit-BoardLock([string]$Dir, [string]$Name, [string]$Root = '') {
  if (-not $Dir -or -not (Test-BoardLockEnabled $Root)) { return }
  $o = Read-BoardLockOwner $Dir
  # 板锁继承：锁是上级的，本程序只放自己取的锁。
  if ($env:GPUWIN_BOARD_LOCK_HOLDER -and (Get-BoardLockHolder $o) -ceq $env:GPUWIN_BOARD_LOCK_HOLDER) { return }
  if ($o['name'] -ceq $Name) { Remove-Item -LiteralPath $Dir -Recurse -Force }
}

# ---- 显示拓扑 ----
# 把 display-topo.ps1 -Mode query 的输出与 -Mode save 写出的 JSON 整理成事实。display-topo.ps1 从 ssh（会话 0）调用时
# 自己转到控制台会话，转过去之后的各行前面多两个空格，所以按去掉行首空白之后的内容匹配。
# 读不出时 display.readable 为 no，display.why 写原因；常见的原因是 QueryDisplayConfig 在会话 0 返回 5。
function ConvertFrom-BoardTopo {
  param([AllowEmptyCollection()][string[]]$Query = @(), [string]$SaveJson = '')
  # 读不出时不给 display.paths：用到它的模块因此判 INVALID（事实没有探测到），而不是当作没有接显示器记 SKIP。
  $f = @{ 'display.readable' = 'no'; 'display.kind' = 'unknown'; 'display.targets' = '' }
  $q = @($Query | ForEach-Object { "$_".Trim() })
  if (-not ($q -match '^RESULT mode=query ') -or -not ($q -match '^QDC_ALL_PATHS')) {
    $why = @($q | Where-Object { $_ -match 'rc=\d+|ERROR|not found|NO CONSOLE' }) | Select-Object -First 1
    $f['display.why'] = if ($why) { $why } else { 'no RESULT mode=query line and no QDC_ALL_PATHS line in the query output' }
    return $f
  }
  $total = @{}
  if ($SaveJson) {
    try { foreach ($p in @(($SaveJson | ConvertFrom-Json).paths)) { $total["$($p.targetId)"] = [int]$p.targetTotalHeight } } catch { }
  }
  $paths = [Collections.Generic.List[object]]::new()
  $rx = [regex]'^path\[(\d+)\] rk=yes .*? source=(\d+) target=(\d+) active=True .*? mode=(\d+)x(\d+) targetMode=(\d+)x(\d+) refresh=([\d.]+)'
  $pathIdxToTarget = @{}
  $monitors = @{}
  $rkTargets = @{}
  foreach ($l in $q) {
    $m = $rx.Match($l)
    if ($m.Success) {
      $pIdx = $m.Groups[1].Value
      $tgt = $m.Groups[3].Value
      $posX = ''; $posY = ''
      if ($l -match 'position=\((-?\d+),(-?\d+)\)') { $posX = $Matches[1]; $posY = $Matches[2] }
      $gdi = if ($l -match 'gdi=(\\\\[^\s]+)') { $Matches[1] } else { '' }
      $pathIdxToTarget[$pIdx] = $tgt
      $paths.Add([pscustomobject]@{
        Source = $m.Groups[2].Value; Target = $tgt; Mode = "$($m.Groups[4].Value)x$($m.Groups[5].Value)"
        Active = "$($m.Groups[6].Value)x$($m.Groups[7].Value)"; Lines = $m.Groups[7].Value
        Refresh = $m.Groups[8].Value; PosX = $posX; PosY = $posY; Gdi = $gdi
      })
      continue
    }
    if ($l -match '^path\[(\d+)\]\s+monitor="([^"]*)"') {
      if ($pathIdxToTarget.ContainsKey($Matches[1])) { $monitors[$pathIdxToTarget[$Matches[1]]] = $Matches[2] }
      continue
    }
    if ($l -match '^rk target (\d+):.*monitor="([^"]*)"') {
      $rkTargets[$Matches[1]] = $Matches[2]
    }
  }
  $f['display.readable'] = 'yes'
  $f['display.paths'] = $paths.Count
  $f['display.targets'] = (@($paths | ForEach-Object Target) -join ',')
  $sources = @($paths | ForEach-Object Source | Sort-Object -Unique)
  # 目标数多于源数时，至少有两个目标显示同一个源（复制）。
  $f['display.kind'] = if ($paths.Count -eq 0) { 'none' } elseif ($paths.Count -eq 1) { 'single' } elseif ($sources.Count -eq 1) { 'clone' } elseif ($sources.Count -eq $paths.Count) { 'extend' } else { 'mixed' }
  $rkVpMap = @{ '0' = '2'; '1' = '1'; '2' = '0' }
  foreach ($p in $paths) {
    $tId = "$($p.Target)"
    $f["display.t$tId.source"] = $p.Source
    $f["display.t$tId.active"] = $p.Active
    $f["display.t$tId.lines"] = [int]$p.Lines
    $f["display.t$tId.refresh"] = $p.Refresh
    if ($rkVpMap.ContainsKey($tId)) {
      $f["display.t$tId.port"] = $tId
      $f["display.t$tId.vp"] = $rkVpMap[$tId]
    }
    $mon = if ($monitors.ContainsKey($tId) -and $monitors[$tId]) { $monitors[$tId] } elseif ($rkTargets.ContainsKey($tId) -and $rkTargets[$tId]) { $rkTargets[$tId] } else { '' }
    if ($mon) { $f["display.t$tId.receiver"] = $mon }
    if ($p.Gdi) { $f["display.t$tId.gdi"] = $p.Gdi }
    if ($total.ContainsKey($tId)) { $f["display.t$tId.total_lines"] = $total[$tId] }
  }
  foreach ($tId in @($rkTargets.Keys)) {
    if (-not $f.ContainsKey("display.t$tId.receiver") -and $rkTargets[$tId]) { $f["display.t$tId.receiver"] = $rkTargets[$tId] }
    if ($rkVpMap.ContainsKey($tId) -and -not $f.ContainsKey("display.t$tId.port")) {
      $f["display.t$tId.port"] = $tId
      $f["display.t$tId.vp"] = $rkVpMap[$tId]
    }
  }
  if ($paths.Count -gt 0) {
    $prim = @($paths | Where-Object { $_.PosX -ceq '0' -and $_.PosY -ceq '0' } | Select-Object -First 1)
    $p0 = if ($prim.Count) { $prim[0] } else { $paths[0] }
    $f['display.primary.target'] = "$($p0.Target)"
    $f['display.primary.mode'] = "$($p0.Active)"
    $f['display.primary.refresh'] = "$($p0.Refresh)"
  } else {
    $f['display.primary.target'] = 'none'
    $f['display.primary.mode'] = ''
    $f['display.primary.refresh'] = ''
  }
  $f
}

# 解析 gpudiag ports（v1 文本或 v2 --kv）、gpudiag link、advcolor 与内核日志片段，派生 display.t<N>.* 与 display.hdr.targets。
# 事实值规范：hdr/dc30 为 0|1（可直接用于 Requires/Needs/SkipIf/value 算式），max_tmds 为整数 kHz，display.hdr.targets 为目标号数组。
function ConvertFrom-BoardDisplayDetails {
  param(
    [AllowEmptyCollection()][string[]]$Ports = @(),
    [AllowEmptyCollection()][string[]]$Link = @(),
    [AllowEmptyCollection()][string[]]$AdvColor = @(),
    [AllowEmptyCollection()][string[]]$Klog = @()
  )
  $f = @{}
  $targets = [Collections.Generic.List[string]]::new()
  $addTarget = { param([string]$t) if ($t -match '^\d+$' -and -not $targets.Contains($t)) { $targets.Add($t) } }
  $rkVpMap = @{ '0' = '2'; '1' = '1'; '2' = '0' }
  $toBit = {
    param([string]$v)
    $s = "$v".Trim().ToLowerInvariant()
    if ($s -in @('1', 'yes', 'true', 'on')) { return 1 }
    if ($s -in @('0', 'no', 'false', 'off', 'none')) { return 0 }
    $null
  }
  $curPort = ''
  foreach ($raw in @($Ports)) {
    $l = "$raw".Trim()
    if (-not $l) { continue }
    # v2 --kv 格式：target <N> port=<P> source=<S> vp=<V> receiver="..." hdr=<0|1> dc30=<0|1> max_tmds=<khz> preferred=<WxH@Hz|none>
    if ($l -cmatch '^target\s+(?<t>\d+)\s+(?<rest>.+)$' -and $Matches['rest'].Contains('=')) {
      $t = $Matches['t']
      $restKv = $Matches['rest']
      & $addTarget $t
      $kv = ConvertFrom-BoardErrorFields -Text $restKv
      if ($kv.Ok) {
        $d = $kv.Fields
        if ($d.Contains('port')) { $f["display.t$t.port"] = "$($d['port'])" }
        if ($d.Contains('source')) { $f["display.t$t.source"] = "$($d['source'])" }
        if ($d.Contains('vp')) { $f["display.t$t.vp"] = "$($d['vp'])" }
        if ($d.Contains('receiver') -and "$($d['receiver'])") { $f["display.t$t.receiver"] = "$($d['receiver'])" }
        if ($d.Contains('preferred') -and "$($d['preferred'])") { $f["display.t$t.preferred"] = "$($d['preferred'])" }
        if ($d.Contains('hdr')) { $b = & $toBit "$($d['hdr'])"; if ($null -ne $b) { $f["display.t$t.hdr"] = [int]$b } }
        if ($d.Contains('dc30')) { $b = & $toBit "$($d['dc30'])"; if ($null -ne $b) { $f["display.t$t.dc30"] = [int]$b } }
        if ($d.Contains('max_tmds') -and "$($d['max_tmds'])" -match '^(\d+)$') { $f["display.t$t.max_tmds"] = [int]$Matches[1] }
      }
      continue
    }
    # v1 gpudiag ports 格式：port <i> : ... receiver <name>; preferred <WxH@Hz|none>, ...
    if ($l -cmatch '^port\s+(?<p>\d+)\s*:(?<rest>.*)$') {
      $curPort = $Matches['p']
      $rest = $Matches['rest']
      & $addTarget $curPort
      $f["display.t$curPort.port"] = $curPort
      if ($rkVpMap.ContainsKey($curPort)) { $f["display.t$curPort.vp"] = $rkVpMap[$curPort] }
      if ($rest -match 'receiver\s+([^;,]+)') {
        $rc = $Matches[1].Trim().Trim('"')
        if ($rc) { $f["display.t$curPort.receiver"] = $rc }
      }
      if ($rest -match 'preferred\s+([^\s,;]+)') {
        $f["display.t$curPort.preferred"] = $Matches[1].Trim()
      }
      if ($rest -match 'max_tmds[=\s]+(\d+)') { $f["display.t$curPort.max_tmds"] = [int]$Matches[1] }
      if ($rest -match '\bhdr[=\s]+(0|1|yes|no)\b') { $b = & $toBit $Matches[1]; if ($null -ne $b) { $f["display.t$curPort.hdr"] = [int]$b } }
      if ($rest -match '\bdc30[=\s]+(0|1|yes|no)\b') { $b = & $toBit $Matches[1]; if ($null -ne $b) { $f["display.t$curPort.dc30"] = [int]$b } }
      continue
    }
    if ($curPort) {
      if ($l -match 'max_tmds[=\s]+(\d+)') { $f["display.t$curPort.max_tmds"] = [int]$Matches[1] }
      if ($l -match '\bdc30[=\s]+(0|1|yes|no)\b') { $b = & $toBit $Matches[1]; if ($null -ne $b) { $f["display.t$curPort.dc30"] = [int]$b } }
      if ($l -match '\bhdr[=\s]+(0|1|yes|no)\b') { $b = & $toBit $Matches[1]; if ($null -ne $b) { $f["display.t$curPort.hdr"] = [int]$b } }
    }
  }
  foreach ($raw in @($Link)) {
    $l = "$raw".Trim()
    if ($l -match 'port\s*(\d+)\s*:.*?(?:link_max_khz|max_tmds)[=\s]+(\d+)') {
      $p = $Matches[1]
      & $addTarget $p
      if (-not $f.ContainsKey("display.t$p.port")) { $f["display.t$p.port"] = $p }
      if ($rkVpMap.ContainsKey($p) -and -not $f.ContainsKey("display.t$p.vp")) { $f["display.t$p.vp"] = $rkVpMap[$p] }
      $f["display.t$p.max_tmds"] = [int]$Matches[2]
    }
  }
  $advCur = ''
  foreach ($raw in @($AdvColor)) {
    $l = "$raw".Trim()
    if ($l -match '^target\s+(\d+)\s*:') {
      $advCur = $Matches[1]
      & $addTarget $advCur
      if ($l -match 'monitor="([^"]+)"' -and -not $f.ContainsKey("display.t$advCur.receiver")) {
        $f["display.t$advCur.receiver"] = $Matches[1]
      }
      continue
    }
    if ($l -match '^ADV\s+(\d+)\b.*?(?:supported|hdrSupported)=(0|1)') {
      $t = $Matches[1]
      & $addTarget $t
      if (-not $f.ContainsKey("display.t$t.hdr")) { $f["display.t$t.hdr"] = [int]$Matches[2] }
      continue
    }
    if ($advCur -and $l -match 'hdrSupported=(0|1)') {
      if (-not $f.ContainsKey("display.t$advCur.hdr")) { $f["display.t$advCur.hdr"] = [int]$Matches[1] }
    }
  }
  foreach ($raw in @($Klog)) {
    $l = "$raw".Trim()
    if ($l -match 'link info:\s+target\s+(\d+)\s+caps\s+0x[0-9a-fA-F]+,\s*hdr\s+(yes|no)') {
      $t = $Matches[1]
      & $addTarget $t
      if (-not $f.ContainsKey("display.t$t.hdr")) { $f["display.t$t.hdr"] = $(if ($Matches[2] -ieq 'yes') { 1 } else { 0 }) }
    }
    if ($l -match 'QUERYCOLORIMETRYOVERRIDES:\s+target\s+(\d+)\b.*?\brgb\s+0x([0-9a-fA-F]+)') {
      $t = $Matches[1]
      & $addTarget $t
      $rgbMask = [Convert]::ToInt32($Matches[2], 16)
      if (-not $f.ContainsKey("display.t$t.dc30")) { $f["display.t$t.dc30"] = $(if (($rgbMask -band 0x4) -ne 0) { 1 } else { 0 }) }
    }
  }
  $hdrTargets = [Collections.Generic.List[string]]::new()
  foreach ($t in @($targets | Sort-Object { [int]$_ })) {
    if (-not $f.ContainsKey("display.t$t.hdr")) { $f["display.t$t.hdr"] = 0 }
    if (-not $f.ContainsKey("display.t$t.dc30")) { $f["display.t$t.dc30"] = 0 }
    if (-not $f.ContainsKey("display.t$t.max_tmds")) { $f["display.t$t.max_tmds"] = 0 }
    if (-not $f.ContainsKey("display.t$t.preferred")) { $f["display.t$t.preferred"] = 'none' }
    if ([int]$f["display.t$t.hdr"] -eq 1) { $hdrTargets.Add($t) }
  }
  $f['display.hdr.targets'] = [string[]]$hdrTargets.ToArray()
  $f
}

# 解析 gpudiag state 的 video_jobs_inflight 行，派生各视频硬件单元节点号事实 video.node.{vdec,av1,enc,leg,jpg,rga,iep,vd1}。
# 有节点时为正整数节点号，无节点（no node）为 0；读不到 video_jobs_inflight 时 video.readable 为 no。
function ConvertFrom-BoardVideoNodes {
  param([AllowEmptyCollection()][string[]]$Lines = @())
  $f = @{ 'video.readable' = 'no' }
  $allKeys = @('vdec', 'av1', 'enc', 'leg', 'jpg', 'rga', 'iep', 'vd1')
  $map = @{
    'vdec0'   = 'vdec'; 'vdec' = 'vdec'
    'av1'     = 'av1'
    'enc'     = 'enc'
    'vdpu121' = 'leg'; 'leg' = 'leg'; 'legacy' = 'leg'
    'rkjpegd' = 'jpg'; 'jpg' = 'jpg'; 'jpeg' = 'jpg'
    'rga3-0'  = 'rga'; 'rga3-1' = 'rga'; 'rga' = 'rga'
    'iep2'    = 'iep'; 'iep' = 'iep'
    'vdec1'   = 'vd1'; 'vd1' = 'vd1'
  }
  $seenAny = $false
  $vals = @{}
  foreach ($raw in @($Lines)) {
    $l = "$raw".Trim()
    if (-not $l) { continue }
    if ($l -cmatch '^video\.node\.(vdec|av1|enc|leg|jpg|rga|iep|vd1)=(\d+)$') {
      $vals[$Matches[1]] = [int]$Matches[2]
      $seenAny = $true
      continue
    }
    if ($l -notmatch 'video_jobs_inflight\b') { continue }
    $seenAny = $true
    foreach ($m in [regex]::Matches($l, '\b(vdec0|vdec1|vdec|av1|enc|vdpu121|rkjpegd|rga3-0|rga3-1|rga|iep2|iep|leg|jpg|vd1)\s+(?:node\s+(\d+)|no\s+node)\b')) {
      $eng = $m.Groups[1].Value.ToLowerInvariant()
      if (-not $map.ContainsKey($eng)) { continue }
      $k = $map[$eng]
      $nodeNum = if ($m.Groups[2].Success) { [int]$m.Groups[2].Value } else { 0 }
      if (-not $vals.ContainsKey($k) -or $nodeNum -gt 0) { $vals[$k] = $nodeNum }
    }
  }
  if (-not $seenAny) { return $f }
  $f['video.readable'] = 'yes'
  foreach ($k in $allKeys) {
    $f["video.node.$k"] = if ($vals.ContainsKey($k)) { [int]$vals[$k] } else { 0 }
  }
  $f
}

# 开批确定事实 capture.target（G8）：截一张采集画面，与板上各活动目标的截屏按 32x18 块相关比对（linkr-pix.py identify），
# 认出采集设备接在哪个显示目标；无信号或相关太低时为 'none'。
function Resolve-BoardCaptureTarget {
  param(
    [hashtable]$Backend,
    [hashtable]$Facts,
    [string]$ProbeDir
  )
  New-Item -ItemType Directory -Force $ProbeDir | Out-Null
  $capFile = Join-Path $ProbeDir 'capture-probe.jpg'
  Remove-Item -LiteralPath $capFile -Force -ErrorAction SilentlyContinue
  $snapMsg = ''
  try { $snapMsg = "$(& $Backend.Snap $capFile)" } catch { $snapMsg = "snap error: $($_.Exception.Message)" }
  Save-BoardLines (Join-Path $ProbeDir 'capture-snap.txt') @($snapMsg)
  $size = if (Test-Path -LiteralPath $capFile -PathType Leaf) { ([IO.FileInfo]::new($capFile)).Length } else { 0L }
  if ($size -lt 1000) {
    Save-BoardLines (Join-Path $ProbeDir 'capture-target.txt') @("CAPTURE-TARGET target=none reason=no-signal bytes=$size")
    return 'none'
  }
  $activeTargets = @("$($Facts['display.targets'])" -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '^\d+$' })
  if (-not $activeTargets.Count) {
    Save-BoardLines (Join-Path $ProbeDir 'capture-target.txt') @('CAPTURE-TARGET target=none reason=no-active-targets')
    return 'none'
  }
  $candArgs = [Collections.Generic.List[string]]::new()
  $pkgDir = "$($Facts['package.dir'])"
  $hasGrabHook = $Backend.ContainsKey('GrabTarget') -and $null -ne $Backend['GrabTarget']
  for ($idx = 0; $idx -lt $activeTargets.Count; $idx++) {
    $t = $activeTargets[$idx]
    $localGrab = Join-Path $ProbeDir "grab-t$t.png"
    Remove-Item -LiteralPath $localGrab -Force -ErrorAction SilentlyContinue
    if ($hasGrabHook) {
      try { $null = & $Backend['GrabTarget'] $t $localGrab } catch { }
    } elseif ($pkgDir) {
      $remoteGrab = "$script:BoardWork\grab-t$t.png"
      $remoteFwd = "$script:BoardWorkFwd/grab-t$t.png"
      $gdi = if ($Facts.ContainsKey("display.t$t.gdi")) { "$($Facts["display.t$t.gdi"])" } else { '' }
      $grabCmd = "if (Test-Path -LiteralPath '$pkgDir\screen-grab.ps1') { pwsh -NoProfile -File '$pkgDir\screen-grab.ps1' -Out '$remoteGrab'$(if ($gdi) { " -Device '$gdi'" }) }"
      try {
        $null = & $Backend.Run $grabCmd 60
        & $Backend.Get $remoteFwd $localGrab
      } catch { }
    }
    if (Test-Path -LiteralPath $localGrab -PathType Leaf) {
      $candArgs.Add("${t}:$localGrab")
    }
  }
  if (-not $candArgs.Count) {
    Save-BoardLines (Join-Path $ProbeDir 'capture-target.txt') @('CAPTURE-TARGET target=none reason=no-board-grabs')
    return 'none'
  }
  $pix = $script:BoardLinkrPixScript
  $raw = @(& python -I $pix 'identify' $capFile @($candArgs.ToArray()) 2>&1 | ForEach-Object { "$_" })
  Save-BoardLines (Join-Path $ProbeDir 'capture-target.txt') $raw
  foreach ($ln in $raw) {
    if ($ln -cmatch '^CAPTURE-TARGET\s+target=(\S+)') { return $Matches[1] }
  }
  'none'
}

# ---- 前置探测 ----
# 板上建工作目录并传上 board-agent.ps1。整板重启之后再做一次：工作目录在 C:\rock5t\tmp 下，不保证重启后还在。
# 代理上传失败时返回那一行 ERROR put …（不带 MKDIR ok）：调用方按"板上没应答"抛出 INVALID——板上留着的是上一次的
# 代理，它认不认这一次要带的东西（run-step 的一次性标记、新参数与新动作）无从核对，不能拿它跑。
function Install-BoardAgent {
  param([hashtable]$Backend, [string]$AgentFile)
  $mk = @(& $Backend.Run "New-Item -ItemType Directory -Force $script:BoardWork\stage | Out-Null; 'MKDIR ok'" 60)
  if ($mk -match '^MKDIR ok') {
    $putErr = & $Backend.Put $AgentFile "$script:BoardWorkFwd/board-agent.ps1"
    if ($putErr) { return @($putErr) }
  }
  # 整板重启之后会话 1 的代理没了：下一次会话 1 的步骤重新找它，找不到才退回计划任务
  $script:BoardAgentState = $null
  if ($Backend.ContainsKey('FaultsUploaded')) { $Backend.FaultsUploaded = $false }
  , $mk
}

# ---- 会话 1 的常驻代理 ----
# 会话 1 的步骤（Session = 'console'）先找常驻代理 tools\board\lc\lc-agent.ps1：它在会话 1 里以事件通知监听
# in\（命名 EventWaitHandle + FileSystemWatcher），支持 batch 一次往返完成步骤准备、按步记偏移、直接子进程执行
# （去掉 Wrap 外层 pwsh）与输出/日志回传。只在代理不在或异常时退回计划任务（每 0.5 s 轮询），并写一行原因
# "s1: agent not running (<原因>), fell back to a scheduled task"。起停与投递由板上的 lc-agent-run.ps1 做。
function Initialize-BoardAgent {
  param([hashtable]$Backend)
  if ($null -ne $script:BoardAgentState) { return $script:BoardAgentState }
  $script:BoardAgentState = @{ Ok = $false; Text = 'the agent files could not be uploaded' }
  $lcDir = if ($Backend.ContainsKey('LcDir') -and "$($Backend['LcDir'])") { "$($Backend['LcDir'])" } else { $script:BoardLcDir }
  $lcFwd = $lcDir.Replace('\', '/')
  $mk = @(& $Backend.Run "New-Item -ItemType Directory -Force $lcDir | Out-Null; 'MKDIR ok'" 60)
  if (-not ($mk -match '^MKDIR ok')) { $script:BoardAgentState.Text = 'the board does not answer (mkdir)'; return $script:BoardAgentState }
  foreach ($f in 'lc-agent.ps1', 'lc-agent-run.ps1') {
    & $Backend.Put (Join-Path $script:BoardExecRoot "tools\board\lc\$f") "$lcFwd/$f"
  }
  $rootArg = if ($lcDir -cne $script:BoardLcDir) { " -Root '$lcDir'" } else { '' }
  $lines = @(& $Backend.Run "pwsh -NoProfile -ExecutionPolicy Bypass -File $lcDir\lc-agent-run.ps1 -Action ensure$rootArg -WaitSec 20" 120)
  $v = "$(Get-BoardValue $lines 'LC-AGENT ')"
  if ($v -like 'alive*') { $script:BoardAgentState = @{ Ok = $true; Text = "$v".Substring(6).Trim() } }
  elseif ($v -like 'down*') { $script:BoardAgentState = @{ Ok = $false; Text = "$v".Substring(4).Trim() } }
  else {
    $last = @($lines | Where-Object { $_ }) | Select-Object -Last 1
    $script:BoardAgentState = @{ Ok = $false; Text = "lc-agent-run.ps1 did not answer (last line: $last)" }
  }
  $script:BoardAgentState
}

# 经代理运行一个会话 1 的步骤脚本：脚本在会话 1 里以子进程运行（首行 BG-START 带会话号、末行 BG-END exit=<码>），
# 超过时限时停掉子进程并写一行 BG-TIMEOUT（不写 BG-END）。返回投递脚本的输出行（含一行 LC-RUN …）。
function Invoke-BoardAgentStep {
  param([hashtable]$Backend, [string]$Name, [int]$Limit)
  @(& $Backend.Run ("pwsh -NoProfile -ExecutionPolicy Bypass -File $script:BoardLcDir\lc-agent-run.ps1 -Action run " +
    "-Name 's1-$Name' -Script '$script:BoardWork\step-$Name.ps1' -Out '$script:BoardWork\out-$Name.txt' " +
    "-TimeoutSec $($Limit + 30) -Wrap") ($Limit + 120))
}

# 板上的包是怎样认出来的，写进 run.probe 与 run.setup 的原文。事实 package.source 为 installed-state 时，包是实装状态
# installed-state.json 记的最近一次装包，GPU 设备的驱动版本（事实 kmd.version）与记录相符，可以是内容未变而保留的旧版本；
# 为 driver 时包按设备的驱动版本认，package.why 写明没有用实装状态的原因（见 board-agent.ps1 的 Get-ProbePackage）。
function Format-BoardPackageSource([hashtable]$Facts) {
  if ("$($Facts['package.source'])" -ceq 'installed-state') {
    return "the last install in installed-state.json; the GPU runs driver $($Facts['kmd.version'])"
  }
  $why = "$($Facts['package.why'])"
  'taken from the GPU driver version' + $(if ($why) { ": $why" } else { '' })
}

# 会改变显示拓扑、输出口/EDID 注入、模式或电源状态的驱动开关名：同批任一切片声明这些开关时，开批必须保存拓扑并在批末还原。
$script:BoardTopoSwitches = @(
  'HpdForceMask', 'HdmiTestMask', 'DpTestMask',
  'EdidTestPort0', 'EdidTestPort1', 'EdidTestPort2', 'EdidTestPortMask',
  'DispTestCommitFail', 'DeepColor', 'HdrCaps', 'SetTimings', 'DisplayRtpm'
)

# 收集一片判据（Needs/Requires/Checks/Preflight/ModulePreflight/SkipIf/Steps.Args）引用的指定前缀事实名。
function Get-BoardFactNamesByPrefix([hashtable]$Spec, [string]$Prefix) {
  $seen = [Collections.Generic.List[string]]::new()
  $add = {
    param([string]$name)
    if ($name -and -not $seen.Contains($name)) { $seen.Add($name) }
  }
  $pEsc = [regex]::Escape($Prefix)
  $rxFact = [regex]"\{fact:($pEsc[A-Za-z0-9._-]+)\}"
  $scanBlock = {
    param($blk)
    if ($blk -isnot [hashtable]) { return }
    foreach ($k in 'Value', 'Equals', 'Min', 'Max', 'Factor', 'Sum') {
      if (-not $blk.ContainsKey($k) -or $null -eq $blk[$k]) { continue }
      foreach ($m in $rxFact.Matches("$($blk[$k])")) { & $add $m.Groups[1].Value }
    }
  }
  $scanNeeds = {
    param($list)
    foreach ($n in @($list)) {
      if ($null -eq $n) { continue }
      if ($n -is [string]) {
        if ($Prefix -ceq 'display.' -and $n -cmatch '^display') { & $add 'display.paths' }
      } elseif ($n -is [hashtable] -and "$($n['Fact'])".StartsWith($Prefix, [StringComparison]::Ordinal)) {
        & $add "$($n['Fact'])"
      }
    }
  }
  & $scanNeeds $Spec['Needs']
  & $scanNeeds $Spec['Requires']
  foreach ($c in @($Spec['Checks'])) { & $scanBlock $c }
  $pfSteps = [Collections.Generic.List[object]]::new()
  foreach ($pf in @($Spec['Preflight']) + @($Spec['ModulePreflight'])) {
    if ($pf -isnot [hashtable]) { continue }
    & $scanNeeds $pf['Needs']
    & $scanNeeds $pf['Requires']
    foreach ($c in @($pf['Checks'])) { & $scanBlock $c }
    foreach ($pst in @($pf['Steps'])) { if ($pst -is [hashtable]) { $pfSteps.Add($pst) } }
    & $scanBlock $pf
  }
  foreach ($st in @($Spec['Steps']) + @($pfSteps)) {
    if ($st -isnot [hashtable]) { continue }
    if ($st['SkipIf'] -is [hashtable]) { & $scanBlock $st['SkipIf'] }
    foreach ($a in @($st['Args'])) {
      if ($null -eq $a) { continue }
      foreach ($m in $rxFact.Matches("$a")) { & $add $m.Groups[1].Value }
    }
  }
  $seen.ToArray()
}

# 收集一片判据（Needs/Requires/Checks/Preflight/ModulePreflight/SkipIf）引用的 display.* 事实名。
function Get-BoardDisplayFactNames([hashtable]$Spec) {
  Get-BoardFactNamesByPrefix -Spec $Spec -Prefix 'display.'
}

# 同批是否有任一切片需要读取显示拓扑事实（display.*）。
function Test-BoardBatchNeedsDisplay([object[]]$Specs) {
  foreach ($s in @($Specs)) {
    if ($s -is [hashtable] -and @(Get-BoardDisplayFactNames $s).Count -gt 0) { return $true }
  }
  $false
}

# 同批是否有任一切片引用需要额外端口/链路/HDR 能力探查的显示事实（display.t<N>.(hdr|dc30|max_tmds|preferred)、display.hdr.targets）。
function Test-BoardBatchNeedsDisplayDetails([object[]]$Specs) {
  foreach ($s in @($Specs)) {
    if ($s -isnot [hashtable]) { continue }
    foreach ($f in @(Get-BoardDisplayFactNames $s)) {
      if ($f -cmatch '^display\.(t\d+\.(hdr|dc30|max_tmds|preferred)|hdr\.targets)$') { return $true }
    }
  }
  $false
}

# 同批是否有任一切片引用视频硬件节点事实（video.*）。
function Test-BoardBatchNeedsVideo([object[]]$Specs) {
  foreach ($s in @($Specs)) {
    if ($s -is [hashtable] -and @(Get-BoardFactNamesByPrefix -Spec $s -Prefix 'video.').Count -gt 0) { return $true }
  }
  $false
}

# 同批是否有任一切片引用采集目标事实（capture.target）或声明了带 Judge 的 linkr-snap 步骤。
function Test-BoardBatchNeedsCapture([object[]]$Specs) {
  foreach ($s in @($Specs)) {
    if ($s -isnot [hashtable]) { continue }
    if (@(Get-BoardFactNamesByPrefix -Spec $s -Prefix 'capture.').Count -gt 0) { return $true }
    foreach ($st in @($s['Steps'])) {
      if ($st -is [hashtable] -and "$($st['Action'])" -ceq 'linkr-snap' -and $st['Judge'] -is [hashtable]) { return $true }
    }
    foreach ($pf in @($s['Preflight']) + @($s['ModulePreflight'])) {
      if ($pf -isnot [hashtable]) { continue }
      foreach ($st in @($pf['Steps'])) {
        if ($st -is [hashtable] -and "$($st['Action'])" -ceq 'linkr-snap' -and $st['Judge'] -is [hashtable]) { return $true }
      }
    }
  }
  $false
}

# 同批是否有任一切片引用仅由 display-topo.ps1 -Mode save 提供的 display.t<N>.total_lines 事实。
function Test-BoardBatchNeedsTopoTotalLines([object[]]$Specs) {
  foreach ($s in @($Specs)) {
    if ($s -isnot [hashtable]) { continue }
    foreach ($f in @(Get-BoardDisplayFactNames $s)) {
      if ($f -cmatch '^display\.t\d+\.total_lines$') { return $true }
    }
  }
  $false
}

# 判断一片判据是否会修改显示拓扑（开关或步骤命令）：用于决定开批是否调用 display-topo.ps1 -Mode save 以及批末是否还原。
# 只读查询（display-topo -Mode query|detect、ccd-topo -Mode query/-DryRun、display-mode -Query、vmon-config -Show、
# uninstall-gpu -DryRun）不算改拓扑；任一不确定的修改路径按会改处理，宁可多保存一次也不误跳过。
function Test-BoardSliceModifiesTopo([hashtable]$Spec) {
  if ($null -eq $Spec) { return $false }
  foreach ($w in @($Spec['Switches'])) {
    if ($w -is [hashtable] -and $script:BoardTopoSwitches -ccontains "$($w['Name'])") { return $true }
  }
  $steps = [Collections.Generic.List[object]]::new()
  foreach ($st in @($Spec['Steps'])) { if ($st -is [hashtable]) { $steps.Add($st) } }
  foreach ($pf in @($Spec['Preflight']) + @($Spec['ModulePreflight'])) {
    if ($pf -isnot [hashtable]) { continue }
    foreach ($st in @($pf['Steps'])) { if ($st -is [hashtable]) { $steps.Add($st) } }
  }
  foreach ($st in $steps) {
    if ($st -isnot [hashtable]) { continue }
    $exe = "$($st['Exe'])"
    $argStr = (@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" }) -join ' '
    $cmd = "$exe $argStr"
    if ($cmd -imatch 'display-topo\.ps1') {
      if ($cmd -imatch '-Mode\s+(?!query\b|detect\b)\S+' -or $cmd -inotmatch '-Mode\s+(query|detect)\b') { return $true }
    }
    if ($cmd -imatch 'ccd-topo\.ps1') {
      $isReadOnly = ($cmd -imatch '-DryRun\b' -and $cmd -inotmatch '-Mode\s+(?!query\b)\S+') -or
        ($cmd -imatch '-Mode\s+query\b' -and $cmd -inotmatch '-Mode\s+(?!query\b)\S+')
      if (-not $isReadOnly) { return $true }
    }
    if ($cmd -imatch 'display-mode\.ps1') {
      if ($cmd -imatch '-(Width|Height|Hz|Save|Native|Scaling|Target)\b|\{native_args\}|\{alt_args\}' -or $cmd -inotmatch '-Query\b') { return $true }
    }
    if ($cmd -imatch 'advcolor\.ps1' -and $cmd -imatch '-Set\b') { return $true }
    if ($cmd -imatch 'monitor-power\.ps1') { return $true }
    if ($cmd -imatch 'vmon-config\.ps1') {
      if ($cmd -imatch '-(Presence|Edid|Enable|Disable|Set|Reset|Clear|Port|Mode)\b' -or $cmd -inotmatch '-Show\b') { return $true }
    }
    if ($cmd -imatch '\b(DisplaySwitch|SetDisplayConfig|ChangeDisplaySettings(Ex)?)\b') { return $true }
    if (($exe -imatch 'uninstall-gpu\.ps1' -or $cmd -imatch '(?:&|-File)\s+[^\s;]*uninstall-gpu\.ps1') -and $cmd -inotmatch '-DryRun\b') { return $true }
  }
  $false
}

# 同批是否有任一切片会修改显示拓扑。
function Test-BoardBatchModifiesTopo([object[]]$Specs) {
  foreach ($s in @($Specs)) {
    if ($s -is [hashtable] -and (Test-BoardSliceModifiesTopo $s)) { return $true }
  }
  $false
}

# 批末还原开批保存的显示拓扑：仅在同批运行过会修改拓扑的切片且开批已保存 topo-probe.json 时调用。
# 批内发生过整板重启时先重传本地备份，再执行 display-topo.ps1 -Mode restore。返回一条 INFO run.topo 行。
# 判据按 display-topo.ps1 的末行 RESULT mode=restore validate=<rc[,rc]> apply=<rc|none> verify=<ok|mismatch|skipped>
# （返回码是数字，none 是没调到）：apply=0 且 verify=ok 才算还原了；apply=0 而核对不一致时写明已应用、核对不符；
# 其余写没有还原，原因取 RESULT 行，前面带最后一行 ERROR:（例如 VALIDATE 的返回码）。原先按 apply=ok 判，
# display-topo.ps1 从不这样写，成功的还原也报成没有还原。
function Restore-BoardTopo {
  param([hashtable]$Backend, [hashtable]$Facts, [string]$Evidence)
  if ($script:BoardLost) {
    return (New-BoardLine 'INFO' 'run.topo' 'display topology not restored: the board did not come back after a reboot')
  }
  $pkgDir = "$($Facts['package.dir'])"
  if (-not $pkgDir) {
    return (New-BoardLine 'INFO' 'run.topo' 'display topology not restored: package.dir is unknown')
  }
  $probeDir = Join-Path $Evidence 'probe'
  New-Item -ItemType Directory -Force $probeDir | Out-Null
  $localJson = Join-Path $probeDir 'topo-probe.json'
  if ($script:BoardReboots -gt 0 -and (Test-Path -LiteralPath $localJson -PathType Leaf)) {
    & $Backend.Put $localJson "$script:BoardWorkFwd/topo-probe.json"
  }
  $topoCmd = "pwsh -NoProfile -File $pkgDir\display-topo.ps1"
  $raw = @(& $Backend.Run "$topoCmd -Mode restore -File $script:BoardWork\topo-probe.json" 120)
  Save-BoardLines (Join-Path $probeDir 'topo-restore.txt') $raw
  $trim = @($raw | ForEach-Object { "$_".Trim() })
  $res = @($trim | Where-Object { $_ -match '^RESULT mode=restore ' }) | Select-Object -Last 1
  $applied = "$res" -match '\bapply=0(\s|$)'
  if ($applied -and "$res" -match '\bverify=ok(\s|$)') {
    return (New-BoardLine 'INFO' 'run.topo' "display topology restored from topo-probe.json ($res)")
  }
  if ($applied) {
    return (New-BoardLine 'INFO' 'run.topo' "display topology applied from topo-probe.json but the check after it did not match ($res; probe\topo-restore.txt has the VERIFY lines)")
  }
  $err = @($trim | Where-Object { $_ -match '^ERROR: ' }) | Select-Object -Last 1
  $why = if ($res) { $(if ($err) { "$err; $res" } else { $res }) } else { @($trim | Where-Object { $_ }) | Select-Object -Last 1 }
  New-BoardLine 'INFO' 'run.topo' "display topology not restored from topo-probe.json: $(Format-BoardClip "$why" 300)"
}

# 开批时的主显示器是不是标准那一台（开发板的标准拓扑：扩展，主显示器是 Linkr，位置 (0,0)）。
# 入参是 ConvertFrom-BoardTopo 的事实。Linkr 按显示器名认（以 Linkr 开头），不在活动路径里、拓扑读不出时不核（Unknown）。
# 返回 State 与 Text：
#   standard  扩展且 Linkr 在 (0,0)：不写。
#   fixable   扩展、两条路径（目标 0 与 1）、Linkr 在目标 1 而主显示器是另一台：display-topo.ps1 -Mode extend -Targets 0,1
#             正好把目标 1 放在 (0,0) 当主屏、目标 0 放在右侧，与切片恢复扩展的写法相同（DSP-HDMI-P0SW:mode-720p-topo）。
#   other     扩展而主显示器不是 Linkr、又放不回去（Linkr 在目标 0、三条路径等）：只记一行。display-topo.ps1 -Mode extend
#             固定让目标 1 当主屏，Linkr 在目标 0 时用它只会让另一台当主屏。
# 不是扩展时不核：只接 Linkr 一台（Pixio 关着）是正常的环境；复制模式没有主显示器。
# 开发板实测（SD 卡系统 12-24）：装驱动重启之后 Windows 为这组显示器新建了一份配置，Pixio（3840x2160，推荐缩放 150%）在
# (0,0) 当主显示器、Linkr 在 (3840,0)；直到一片切片重新套用扩展才回到标准。这期间不设 DPI 感知、按屏幕坐标取点的探针
# 取错了点（D3D-PRES-BLT:rgb10-conv）。
function Get-BoardPrimaryCheck([hashtable]$Topo) {
  $none = [pscustomobject]@{ State = 'unknown'; Text = '' }
  if ("$($Topo['display.readable'])" -cne 'yes') { return $none }
  $targets = @("$($Topo['display.targets'])" -split ',' | Where-Object { $_ })
  $linkr = @($targets | Where-Object { "$($Topo["display.t$_.receiver"])" -match '^Linkr\b' }) | Select-Object -First 1
  if ($null -eq $linkr) { return $none }
  if ("$($Topo['display.kind'])" -cne 'extend') { return $none }
  $prim = "$($Topo['display.primary.target'])"
  $primName = "$($Topo["display.t$prim.receiver"])"
  if ($prim -ceq "$linkr") { return [pscustomobject]@{ State = 'standard'; Text = '' } }
  $std = 'the standard board setup is extend with Linkr as the primary display at (0,0)'
  $now ="the primary display is '$(if ($primName) { $primName } else { '?' })' (target $prim, $($Topo["display.t$prim.active"]) at (0,0)), Linkr is target $linkr"
  if ("$linkr" -ceq '1' -and @($targets).Count -eq 2 -and ($targets -ccontains '0')) {
    return [pscustomobject]@{ State = 'fixable'; Text = "$now; $std" }
  }
  [pscustomobject]@{ State = 'other'; Text = "$now; $std. The runner cannot put it back: display-topo.ps1 -Mode extend always makes target 1 the primary display; set Linkr as the main display in the Windows display settings" }
}

# 只读（不给 -SaveTopo 时不写板端拓扑备份；主显示器偏离标准而放得回时切一次拓扑，见下）。把 board-agent.ps1 传到板上，一次 probe 代理调用取齐基本事实与
# 内核日志长度、Parameters 注册表值；仅在 -VerifyKlog 或 probe 未给出数字 klog.len 时补跑 klen/kread，仅在
# -NeedDisplay 或 -SaveTopo 时跑 display-topo -Mode query，仅在 -SaveTopo 时跑 -Mode save 并取回 topo-probe.json。
# 读了拓扑时核一次主显示器（Get-BoardPrimaryCheck）：偏离标准时写事实 display.primary.note（运行器记一行 INFO
# run.display.primary）；能放回标准时（fixable，环境变量 GPUWIN_PRIMARY_FIX=0 时不放）在保存拓扑之前交一次
# display-topo.ps1 -Mode extend -Targets 0,1 并重查一次：只切换这一次，不重试；批末按保存的（标准的）拓扑还原。
# 原先那次查询存为 probe\topo-query-before.txt，切换的原文存为 probe\topo-primary.txt。
# 探测的原文存在 <证据目录>\probe\ 下，事实表写成 <证据目录>\facts.json。Expect 里的 package.version 给了而与板上的
# 包不同时抛出 BoardInvalid。板上的包取实装状态记的最近一次装包（装包时保留的组件仍是旧版本，GPU 设备的驱动版本不等于
# 包版本也算这一包），实装状态用不上时才按 GPU 设备的驱动版本认，原文写明原因（Format-BoardPackageSource）。
# -Registry 是判据要的注册表事实名（reg:<Scope>\<值名>）：优先从 probe 的 FACT reg:* 或 switch.* 直接复用，缺失时再调用 rval。
function Invoke-BoardProbe {
  param(
    [hashtable]$Backend,
    [string]$Evidence,
    [string]$AgentFile,
    [hashtable]$Expect = @{},
    [string[]]$Registry = @(),
    [switch]$NeedDisplay,
    [switch]$SaveTopo,
    [switch]$VerifyKlog,
    [switch]$NeedDisplayDetails,
    [switch]$NeedVideo,
    [switch]$NeedCapture
  )
  $probeDir = Join-Path $Evidence 'probe'
  New-Item -ItemType Directory -Force $probeDir | Out-Null
  $mk = Install-BoardAgent $Backend $AgentFile
  Save-BoardLines (Join-Path $probeDir 'mkdir.txt') $mk
  if (-not ($mk -match '^MKDIR ok')) { throw (New-BoardInvalid "the board does not answer over $($Backend.Name): $(($mk | Select-Object -First 2) -join ' | ')") }

  $raw = Invoke-BoardAgent $Backend 'probe' @() 120
  Save-BoardLines (Join-Path $probeDir 'agent-probe.txt') $raw
  $facts = @{}
  foreach ($l in $raw) { if ($l -match '^FACT ([A-Za-z0-9._:\\-]+)=(.*)$') { $facts[$Matches[1]] = $Matches[2].Trim() } }
  if ($facts['probe.done'] -ne 'yes') { throw (New-BoardInvalid "the probe on the board did not finish: $(($raw | Select-Object -Last 2) -join ' | ')") }
  $facts['probe.arches'] = @("$($facts['probe.arches'])" -split ',' | Where-Object { $_ })
  if ($facts['package.dir.ok'] -ne 'yes') { throw (New-BoardInvalid "the package directory $($facts['package.dir']) of package $($facts['package.version']) ($(Format-BoardPackageSource $facts)) is not on the board") }
  if ($Expect['package.version'] -and $facts['package.version'] -cne $Expect['package.version']) {
    throw (New-BoardInvalid "the board runs package $($facts['package.version']), expected $($Expect['package.version']) ($(Format-BoardPackageSource $facts))")
  }
  foreach ($k in $Expect.Keys) { if ($k -ne 'package.version') { $facts[$k] = $Expect[$k] } }
  if (-not $facts.ContainsKey('run.token') -or -not "$($facts['run.token'])") {
    $facts['run.token'] = '{0}-{1}' -f (Get-Date -Format 'yyyyMMdd-HHmmss'), ([Guid]::NewGuid().ToString('N').Substring(0, 8))
  }

  # 内核日志：probe 单次调用已带回 FACT klog.len=<数字> 时直接认定可读（免去开批额外 klen + kread 两次往返）；
  # 仅在 -VerifyKlog（如 -ProbeOnly）或 probe 未返回数字长度时回退 klen + kread 尾部实测。
  $facts['klog.readable'] = if ($facts.ContainsKey('klog.readable') -and $facts['klog.readable'] -ceq 'yes') { 'yes' } else { 'no' }
  if (-not $VerifyKlog -and $facts['klog.readable'] -cne 'yes' -and $facts.ContainsKey('klog.len') -and "$($facts['klog.len'])" -match '^\d+$') {
    $facts['klog.readable'] = 'yes'
  }
  if ($VerifyKlog -or $facts['klog.readable'] -cne 'yes') {
    $len = Get-BoardValue (Invoke-BoardAgent $Backend 'klen') 'KLOG len='
    $facts['klog.readable'] = 'no'
    if ("$len" -match '^(\d+)(?: id=(0x[0-9a-fA-F]*)?)?$') {
      $mark = [pscustomobject]@{ Len = [long]$Matches[1]; Id = "$($Matches[2])" }
      $tail = Invoke-BoardAgent $Backend 'kread' (Get-BoardKlogArgs ([pscustomobject]@{ Len = [Math]::Max(0, [long]$mark.Len - 2000); Id = $mark.Id })) 120
      Save-BoardLines (Join-Path $probeDir 'klog-tail.txt') $tail
      if (@($tail | Where-Object { "$_".Trim() }) | Select-Object -First 1 | Where-Object { $_ -match '^KLOGR (from \d+ of \d+|rotated: )' }) { $facts['klog.readable'] = 'yes' }
    }
    if ($facts['klog.readable'] -cne 'yes') { throw (New-BoardInvalid "the kernel log cannot be read (length answered '$len'): nothing that needs the kernel log could be judged") }
  }

  # 显示拓扑：不带 -Session1，display-topo.ps1 自己转到控制台会话。
  # 同批没有切片读显示事实也不改拓扑时跳过查询与保存；有切片改拓扑（或 -ProbeOnly）才保存 topo-probe.json。
  $facts['topo.saved'] = 'no'
  if ($NeedDisplay -or $SaveTopo -or $NeedDisplayDetails -or $NeedCapture) {
    $topoCmd = "pwsh -NoProfile -File $($facts['package.dir'])\display-topo.ps1"
    $query = @(& $Backend.Run "$topoCmd -Mode query" 120)
    Save-BoardLines (Join-Path $probeDir 'topo-query.txt') $query
    # 主显示器（Get-BoardPrimaryCheck）：先于保存拓扑核，放回标准之后保存的就是标准的拓扑。
    $prim = Get-BoardPrimaryCheck (ConvertFrom-BoardTopo -Query $query)
    if ($prim.State -ceq 'fixable' -and $env:GPUWIN_PRIMARY_FIX -ne '0') {
      $facts['display.primary.fixed'] = 'no'
      Save-BoardLines (Join-Path $probeDir 'topo-query-before.txt') $query
      $ext = @(& $Backend.Run "$topoCmd -Mode extend -Targets 0,1" 180)
      Save-BoardLines (Join-Path $probeDir 'topo-primary.txt') $ext
      $extRes = @($ext | ForEach-Object { "$_".Trim() } | Where-Object { $_ -match '^RESULT mode=extend ' }) | Select-Object -Last 1
      $query = @(& $Backend.Run "$topoCmd -Mode query" 120)
      Save-BoardLines (Join-Path $probeDir 'topo-query.txt') $query
      $after = Get-BoardPrimaryCheck (ConvertFrom-BoardTopo -Query $query)
      $how = if ($extRes) { $extRes } else { 'no RESULT line from display-topo.ps1 -Mode extend' }
      if ($after.State -ceq 'standard') {
        $facts['display.primary.fixed'] = 'yes'
        $facts['display.primary.note'] = "at the start $($prim.Text). Put back with one switch, display-topo.ps1 -Mode extend -Targets 0,1 ($how); Linkr is the primary display now (probe\topo-query-before.txt, probe\topo-primary.txt)"
      } else {
        $facts['display.primary.note'] = "at the start $($prim.Text). One switch with display-topo.ps1 -Mode extend -Targets 0,1 did not put it back ($how)$(if ($after.Text) { "; now $($after.Text)" } else { '' }); not tried again (probe\topo-primary.txt)"
      }
    } elseif ($prim.State -ceq 'fixable') {
      $facts['display.primary.note'] = "$($prim.Text). Not put back: GPUWIN_PRIMARY_FIX=0"
    } elseif ($prim.State -ceq 'other') {
      $facts['display.primary.note'] = $prim.Text
    }
    $json = ''
    if ($SaveTopo) {
      $save = @(& $Backend.Run "$topoCmd -Mode save -File $script:BoardWork\topo-probe.json" 120)
      Save-BoardLines (Join-Path $probeDir 'topo-save.txt') $save
      $jsonFile = Join-Path $probeDir 'topo-probe.json'
      Remove-Item -LiteralPath $jsonFile -Force -ErrorAction SilentlyContinue
      & $Backend.Get "$script:BoardWorkFwd/topo-probe.json" $jsonFile
      if (Test-Path -LiteralPath $jsonFile) {
        $json = [IO.File]::ReadAllText($jsonFile)
        # 存档成了：display-topo.ps1 -Mode save 的末行 RESULT mode=save … verify=ok（写出的文件读回逐字段一致）。原先找
        # verify=fail、apply=fail，它从不这样写，读回不符（verify=mismatch）的存档也当成了可以还原。
        $saveRes = @($save | ForEach-Object { "$_".Trim() } | Where-Object { $_ -match '^RESULT mode=save ' }) | Select-Object -Last 1
        if ($json.Trim() -and "$saveRes" -match '\bverify=ok(\s|$)' -and -not ($save -match 'ERROR:')) { $facts['topo.saved'] = 'yes' }
      }
    }
    $topo = ConvertFrom-BoardTopo -Query $query -SaveJson $json
    foreach ($k in $topo.Keys) { $facts[$k] = $topo[$k] }
  } else {
    $facts['display.readable'] = 'skipped'
    $facts['display.kind'] = 'unknown'
    $facts['display.targets'] = ''
    $facts['display.why'] = 'skipped (no slice in this batch reads or modifies display topology)'
  }

  # 端口/链路/HDR 能力派生事实（display.t<N>.{hdr,dc30,max_tmds,preferred} 与 display.hdr.targets）：按需单次调用取得。
  if ($NeedDisplayDetails) {
    $pkg = "$($facts['package.dir'])"
    $detCmd = "pwsh -NoProfile -Command `"Write-Output '=== PORTS ==='; if (Test-Path '$pkg\gpudiag.ps1') { pwsh -NoProfile -File '$pkg\gpudiag.ps1' ports }; Write-Output '=== LINK ==='; if (Test-Path '$pkg\gpudiag.ps1') { pwsh -NoProfile -File '$pkg\gpudiag.ps1' link }; Write-Output '=== ADVCOLOR ==='; if (Test-Path '$pkg\advcolor.ps1') { pwsh -NoProfile -File '$pkg\advcolor.ps1' }`""
    $detRaw = @(& $Backend.Run $detCmd 120)
    Save-BoardLines (Join-Path $probeDir 'display-details.txt') $detRaw
    $sec = 'ports'
    $pLines = [Collections.Generic.List[string]]::new()
    $lLines = [Collections.Generic.List[string]]::new()
    $aLines = [Collections.Generic.List[string]]::new()
    foreach ($dl in $detRaw) {
      $s = "$dl".Trim()
      if ($s -ceq '=== PORTS ===') { $sec = 'ports'; continue }
      if ($s -ceq '=== LINK ===') { $sec = 'link'; continue }
      if ($s -ceq '=== ADVCOLOR ===') { $sec = 'adv'; continue }
      if ($sec -ceq 'ports') { $pLines.Add("$dl") }
      elseif ($sec -ceq 'link') { $lLines.Add("$dl") }
      else { $aLines.Add("$dl") }
    }
    $detFacts = ConvertFrom-BoardDisplayDetails -Ports $pLines.ToArray() -Link $lLines.ToArray() -AdvColor $aLines.ToArray()
    foreach ($dk in $detFacts.Keys) { $facts[$dk] = $detFacts[$dk] }
  }

  # 视频硬件单元节点事实（video.node.{vdec,av1,enc,leg,jpg,rga,iep,vd1}）：按需调用 gpudiag state 派生。
  if ($NeedVideo) {
    $pkg = "$($facts['package.dir'])"
    $vidRaw = @(& $Backend.Run "pwsh -NoProfile -File $pkg\gpudiag.ps1 state" 120)
    Save-BoardLines (Join-Path $probeDir 'video-state.txt') $vidRaw
    $vidFacts = ConvertFrom-BoardVideoNodes -Lines $vidRaw
    foreach ($vk in $vidFacts.Keys) { $facts[$vk] = $vidFacts[$vk] }
  }

  # 采集目标事实（capture.target，G8）：按需在开批截一张采集图与板上活动屏比对，已由 -Expect 给出时保留。
  if ($NeedCapture -and -not $facts.ContainsKey('capture.target')) {
    $facts['capture.target'] = Resolve-BoardCaptureTarget -Backend $Backend -Facts $facts -ProbeDir $probeDir
  }

  # 判据写的注册表事实（Needs、Preflight、算式引用）：优先复用 probe 已带回的 FACT switch.<名> / FACT reg:*，
  # 未命中时再调 rval 补读（例如 absent / ClassKey / nokey）。
  foreach ($r in @($Registry)) {
    if (-not $r -or $facts.ContainsKey($r)) { continue }
    if ($r -cmatch '^reg:Parameters\\([A-Za-z0-9_.-]+)$') {
      $swKey = "switch.$($Matches[1])"
      if ($facts.ContainsKey($swKey)) {
        $facts[$r] = "$($facts[$swKey])"
        continue
      }
    }
    $facts[$r] = Get-BoardRegistryFact -Backend $Backend -Name $r
  }

  [IO.File]::WriteAllText((Join-Path $Evidence 'facts.json'), ($facts | ConvertTo-Json -Depth 4))
  $facts
}

# ---- 内核日志、设备与整板 ----
# 内核日志的标记：Len（字节）与 Id（NTFS 文件 ID，读不出时为空）。kread / wait-klog 按 Id 判轮转；没有 Id 时
# board-agent.ps1 退回只按偏移。
function Get-BoardKlen([hashtable]$Backend) {
  $raw = Invoke-BoardAgent $Backend 'klen'
  $v = Get-BoardValue $raw 'KLOG len='
  if ("$v" -notmatch '^(\d+)(?: id=(0x[0-9a-fA-F]*)?)?$') { throw (New-BoardInvalid "the kernel log length was not a number: '$(($raw | Select-Object -First 1))'; the run stops, nothing after this point is judged") }
  [pscustomobject]@{ Len = [long]$Matches[1]; Id = "$($Matches[2])" }
}
# 取日志时的参数：偏移总是给；标记有文件 ID 时一并给，由板上按文件 ID 判轮转。
function Get-BoardKlogArgs($Mark) {
  $a = @('-Off', "$([long]$Mark.Len)")
  if ("$($Mark.Id)") { $a += @('-Id', "$($Mark.Id)") }
  $a
}
# board-agent.ps1 / lc-agent-run.ps1 的 GZip 加 Base64 编解码（kread-gz、umdlogs、batch 规格与回包）。
function ConvertTo-BoardGzBase64([byte[]]$Bytes) {
  $ms = [IO.MemoryStream]::new()
  try {
    $gz = [IO.Compression.GZipStream]::new($ms, [IO.Compression.CompressionLevel]::Fastest, $true)
    try { $gz.Write($Bytes, 0, $Bytes.Length) } finally { $gz.Dispose() }
    [Convert]::ToBase64String($ms.ToArray())
  } finally { $ms.Dispose() }
}
function Expand-BoardGzBase64([string]$Text) {
  try {
    $inMs = [IO.MemoryStream]::new([Convert]::FromBase64String($Text.Trim()))
    $outMs = [IO.MemoryStream]::new()
    try {
      $gz = [IO.Compression.GZipStream]::new($inMs, [IO.Compression.CompressionMode]::Decompress)
      try { $gz.CopyTo($outMs) } finally { $gz.Dispose() }
      return , $outMs.ToArray()
    } finally { $inMs.Dispose(); $outMs.Dispose() }
  } catch {
    return $null
  }
}
# 解压 board-agent.ps1 kread-gz 返回的单行 KLOGR-GZ <base64>；格式不符时返回 $null，由调用方回退 kread。
function Expand-BoardKlogGz([string[]]$Raw) {
  $line = @($Raw | Where-Object { "$_" -match '^KLOGR-GZ ' }) | Select-Object -First 1
  if (-not $line) { return $null }
  $bytes = Expand-BoardGzBase64 $line.Substring(9)
  if ($null -eq $bytes) { return $null }
  , @([Text.UTF8Encoding]::new($false).GetString($bytes).Split("`n"))
}
# 取一次内核日志的原文：真实 SSH 后端优先用 kread-gz 压缩回传；旧版板上 agent 不识别时回退 kread，并关掉压缩
# （设 GPUWIN_KLOG_PLAIN=1 可禁用压缩）。
function Read-BoardKlogRaw([hashtable]$Backend, [string[]]$KArgs, [int]$TimeoutSec) {
  if ($Backend.ContainsKey('CompressKlog') -and $Backend.CompressKlog) {
    $raw = Invoke-BoardAgent $Backend 'kread-gz' $KArgs $TimeoutSec
    $dec = Expand-BoardKlogGz $raw
    if ($null -ne $dec) { return $dec }
    $Backend.CompressKlog = $false
  }
  Invoke-BoardAgent $Backend 'kread' $KArgs $TimeoutSec
}
# 板上回答的末行是不是 KLOGR-FILTER 行（其后可以有空行）：是时返回 Body（去掉这一行与其后的空行）与 Note（这一行），
# 不是时 Note 为空串、Body 原样。
function Split-BoardKlogFilter([string[]]$Lines) {
  $i = $Lines.Count - 1
  while ($i -ge 0 -and -not "$($Lines[$i])".Trim()) { $i-- }
  if ($i -lt 0 -or -not "$($Lines[$i])".StartsWith('KLOGR-FILTER ')) { return [pscustomobject]@{ Body = $Lines; Note = '' } }
  [pscustomobject]@{ Body = [string[]]@(if ($i -gt 0) { $Lines[0..($i - 1)] }); Note = "$($Lines[$i])" }
}
# 内核日志自标记起的各行。KeepHex：Get-BoardKlogKeep 给出的要保留的 D 级行正则（十六进制），给了时板上不取其余的
# D 级行，返回的末行总是一行 KLOGR-FILTER（板上写的，或回退时这里补的）。
# 旧版 board-agent.ps1 不认 -KeepHex（参数绑定失败，没有 KLOGR-FILTER 行）：不带它再取一次整份日志，末行补
# KLOGR-FILTER off: <原因>；这一次取成了（首行是 KLOGR 头）就记下这块板不认 -KeepHex（Backend.NoKeepHex），本次运行
# 之后不再带它。带 -KeepHex 的那一次失败时不关压缩：压缩是否可用只由不带 -KeepHex 的一次判断。
function Read-BoardKlog([hashtable]$Backend, $Mark, [int]$TimeoutSec = 300, [string]$KeepHex = '', [string]$KlogCap = '') {
  $kargs = [string[]](Get-BoardKlogArgs $Mark)
  if ($KlogCap) { $kargs = [string[]]@($kargs + @('-KlogCap', $KlogCap, '-CleanCap')) }
  if (-not $KeepHex) { return Read-BoardKlogRaw $Backend $kargs $TimeoutSec }
  $why = 'the board agent does not take -KeepHex (an older board-agent.ps1); the whole log was read'
  if (-not $Backend['NoKeepHex']) {
    $gz = $Backend.ContainsKey('CompressKlog') -and $Backend.CompressKlog
    $raw = @(Invoke-BoardAgent $Backend $(if ($gz) { 'kread-gz' } else { 'kread' }) ($kargs + @('-KeepHex', $KeepHex)) $TimeoutSec)
    $got = if ($gz) { Expand-BoardKlogGz $raw } else { $raw }
    if ($null -ne $got -and (Split-BoardKlogFilter ([string[]]@($got))).Note) { return [string[]]@($got) }
    $why = "the board gave no KLOGR-FILTER line for -KeepHex (first line: '$(Format-BoardClip "$(@($raw | Where-Object { "$_" }) | Select-Object -First 1)" 160)'); the whole log was read without it"
  }
  $lines = [string[]]@(Read-BoardKlogRaw $Backend $kargs $TimeoutSec)
  if (-not $Backend['NoKeepHex'] -and $lines.Count -and "$($lines[0])".StartsWith('KLOGR ')) { $Backend['NoKeepHex'] = $true }
  [string[]]@($lines + @("KLOGR-FILTER off: $why"))
}
function Save-BoardKlog([hashtable]$Backend, $Mark, [string]$File) { Save-BoardLines $File (Read-BoardKlog $Backend $Mark 300) }

# 调用 board-agent.ps1 kjudge 在板上就地判内核日志；旧版 agent 不支持或格式异常时返回 $null 并关闭标志。
# KeepHex 同 Read-BoardKlog：给了时板上先筛掉不留的 D 级行再判（判定不变，见 board-agent.ps1 的 kjudge）；板不认
# -KeepHex（没有 KJUDGE-JSON 行）时不带它再问一次，答得出就记下 Backend.NoKeepHex，不因此关掉板上判定。
function Invoke-BoardKjudge {
  param([hashtable]$Backend, $Mark, [hashtable]$Spec, [int]$TimeoutSec = 120, [string]$KeepHex = '', [string]$KlogCap = '')
  if (-not ($Backend.ContainsKey('SupportsKjudge') -and $Backend.SupportsKjudge)) { return $null }
  if ($Spec['klog_clean'] -and -not $Backend['FaultsUploaded']) {
    $fltLocal = Join-Path $script:BoardExecRoot 'tools\lib\kernel-faults.ps1'
    if (-not (Test-Path -LiteralPath $fltLocal -PathType Leaf)) { return $null }
    & $Backend.Put $fltLocal "$script:BoardWorkFwd/kernel-faults.ps1"
    $Backend['FaultsUploaded'] = $true
  }
  $hex = ConvertTo-BoardHex ($Spec | ConvertTo-Json -Depth 6 -Compress)
  $kargs = (Get-BoardKlogArgs $Mark) + @('-SpecHex', $hex)
  if ($KlogCap) { $kargs = @($kargs + @('-KlogCap', $KlogCap, '-CleanCap')) }
  $line = $null
  if ($KeepHex -and -not $Backend['NoKeepHex']) {
    $raw = Invoke-BoardAgent $Backend 'kjudge' ($kargs + @('-KeepHex', $KeepHex)) $TimeoutSec
    $line = @($raw | Where-Object { "$_" -match '^KJUDGE-JSON ' }) | Select-Object -First 1
  }
  if (-not $line) {
    $raw = Invoke-BoardAgent $Backend 'kjudge' $kargs $TimeoutSec
    $line = @($raw | Where-Object { "$_" -match '^KJUDGE-JSON ' }) | Select-Object -First 1
    if ($line -and $KeepHex) { $Backend['NoKeepHex'] = $true }
  }
  if (-not $line) {
    $Backend['SupportsKjudge'] = $false
    return $null
  }
  try {
    $obj = $line.Substring(12).Trim() | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    if (-not $obj['ok']) { return $null }
    return $obj
  } catch {
    $Backend['SupportsKjudge'] = $false
    return $null
  }
}

# 检查某步骤的 :klog 来源是否可安全走板上 kjudge（仅含无范围/无占位符的 klog-clean/match/absent，且无 Extract/SkipWhen 引用）。
# 合计判据（Repeat = 'all'）需要各次全部日志行，不走 kjudge 精简。
function Get-BoardKjudgeSpec([hashtable]$Spec, [string]$InstName, [string]$StepName, [string]$BaseName = '') {
  $targets = @("$InstName`:klog")
  if ($BaseName -and $BaseName -cne $InstName) { $targets += "$BaseName`:klog" }
  if ($StepName -and $StepName -cne $InstName -and $StepName -cne $BaseName) { $targets += "$StepName`:klog" }
  $matchFrom = {
    param([string]$fr)
    ($targets -ccontains $fr) -or ($fr -ceq "$StepName-{arch}:klog") -or ($fr -ceq "$StepName-{iter}:klog") -or ($fr -ceq "$StepName-{arch}-{iter}:klog")
  }
  foreach ($blk in @($Spec['Extract']) + @($Spec['SkipWhen'])) {
    if ($null -eq $blk) { continue }
    $fr = "$($blk['From'])"
    if (& $matchFrom $fr) { return $null }
  }
  $wantClean = $false
  $matchList = [Collections.Generic.List[object]]::new()
  $absents = [Collections.Generic.List[object]]::new()
  $hitAny = $false
  foreach ($c in @($Spec['Checks'])) {
    if ($null -eq $c) { continue }
    $fr = "$($c['From'])"
    if (-not (& $matchFrom $fr)) { continue }
    $hitAny = $true
    if ("$($c['Repeat'])" -ceq 'all') { return $null }
    if ($c['After'] -or $c['Until'] -or $c['SkipWhen']) { return $null }
    if ($c['ForEach'] -and "$($c['ForEach'])" -ne 'arch') { return $null }
    $kind = "$($c['Kind'])"
    if ($kind -ceq 'klog-clean') {
      $wantClean = $true
    } elseif ($kind -ceq 'match' -or $kind -ceq 'absent') {
      $pat = "$($c['Pattern'])"
      if ($pat -match '\{[a-z#]') { return $null }
      if ($c.ContainsKey('Count') -and "$($c['Count'])" -notmatch '^\d+$') { return $null }
      $item = @{ id = "$($c['Id'])"; pattern = $pat }
      if ($c.ContainsKey('Min') -and $null -ne $c['Min']) { $item['min'] = [int]$c['Min'] }
      if ($c.ContainsKey('Count') -and $null -ne $c['Count']) { $item['count'] = [int]$c['Count'] }
      if ($kind -ceq 'match') { $matchList.Add($item) } else { $absents.Add($item) }
    } else {
      return $null
    }
  }
  if (-not $hitAny) { return $null }
  @{ klog_clean = $wantClean; match = @($matchList); absent = @($absents); max_sample = 3 }
}

# From 是否读这一实例的内核日志：'<实例名>:klog'、'<基名>:klog'、'<步骤名>:klog'、'<步骤名>-{arch}:klog'，或带占位符、展开后可能是它。
function Test-BoardKlogFrom([string]$From, [string]$InstName, [string]$StepName, [string]$BaseName = '') {
  $mine = "${InstName}:klog"
  $cands = [Collections.Generic.List[string]]::new()
  $cands.Add($mine)
  if ($BaseName) { $cands.Add("${BaseName}:klog") }
  $cands.Add("${StepName}:klog")
  $cands.Add("$StepName-{arch}:klog")
  $cands.Add("$StepName-{iter}:klog")
  $cands.Add("$StepName-{arch}-{iter}:klog")
  if ($cands.Contains($From)) { return $true }
  if (-not $From.EndsWith(':klog') -or -not $From.Contains('{')) { return $false }
  $rx = '^' + ([regex]::Escape($From) -replace '\\\{[a-z][a-z0-9_]*}', '.+') + '$'
  ($mine -cmatch $rx) -or ($BaseName -and ("${BaseName}:klog" -cmatch $rx))
}

# 本步内核日志里要留下的 D 级行（Save-BoardKlogForStep 取日志时，板上不取其余的 D 级行；不是 D 级的行一律留下）。
# 一条判据在 Get-BoardKlogKeep 里要留下的正则：组合判据（Kind = 'all' / 'any'）递归取 Of 里各子判据的正则；
# 不是逐行匹配的种类（value、probe-result、errors 等）返回 $null，调用方整份照取。
function Get-BoardCheckKeepRegexes([hashtable]$Check) {
  $kind = "$($Check['Kind'])"
  $pats = [Collections.Generic.List[string]]::new()
  if ($kind -ceq 'all' -or $kind -ceq 'any') {
    if (-not $Check.ContainsKey('Of')) { return $null }
    foreach ($sub in @($Check['Of'])) {
      if ($sub -isnot [hashtable]) { return $null }
      $inner = Get-BoardCheckKeepRegexes -Check $sub
      if ($null -eq $inner) { return $null }
      foreach ($p in $inner.Patterns) { $pats.Add("$p") }
    }
    return [pscustomobject]@{ Patterns = [string[]]$pats.ToArray() }
  }
  if (@('match', 'absent', 'info', 'klog-clean', 'latency', 'each', 'order') -cnotcontains $kind) { return $null }
  foreach ($k in 'Pattern', 'After', 'Until', 'Start', 'End', 'Trigger', 'Response', 'Before') { if ($Check[$k]) { $pats.Add("$($Check[$k])") } }
  if ($kind -ceq 'klog-clean') { $pats.Add('sched counts') }
  [pscustomobject]@{ Patterns = [string[]]$pats.ToArray() }
}

# D 级是驱动的调试行，量最大（页表更新一类，一步可达几十 MB）。判定层读这份日志的只有判据（Checks）与取值（Extract）
# 的各个正则（match、absent、info 按 Pattern 逐行计数，After、Until 只看边界行，latency、each 只看 Start、End、
# Trigger、Response 命中的行及其时间戳；组合判据 all/any 取 Of 里各子判据的正则），以及 klog-clean（E 级行、
# kernel-faults.ps1 认的 W、E 级事件行与 'sched counts' 计数行）。留下匹配这些正则的 D 级行（klog-clean 另留
# 'sched counts' 行，不依赖驱动以哪一级写它），每条判定读到的行与整份取回时相同，判定不变。返回 Patterns（正则的
# 数组；可为空，即没有判据读 D 级行）、Hex（交给板上的 -KeepHex）与 Why（一句说明）。下列情形不筛（Patterns、Hex
# 为 $null，Why 写原因），整份照取：
#   - 环境变量 GPUWIN_KLOG_KEEP_ALL=1；
#   - SkipWhen 读这份日志：它对全文（各行以换行相接，. 匹配换行）匹配，一个正则可以跨几行，不能逐行判；
#   - 判据的判法不是逐行匹配的几种（match、absent、info、klog-clean、latency、each、order 与全由它们组成的 all/any）；
#   - 正则里有占位符 {名字}（判定时才换成取到的值，这里按 .* 放宽）又有否定的环视：放宽之后否定环视反而收紧；
#   - 正则写错：判定层同样报错，这里不筛，免得少取；
#   - 正则写成十六进制超过 6000 个字符：经 ssh 的一条命令放不下（板上 cmd 一行最多 8191 个字符）。
# 板上不分大小写匹配：判定层的 match、info 不分大小写，absent、Extract 与范围的边界区分，留下的是它们的超集。
function Get-BoardKlogKeep([hashtable]$Spec, [string]$InstName, [string]$StepName, [string]$BaseName = '') {
  $none = { param([string]$Why) [pscustomobject]@{ Patterns = $null; Hex = $null; Why = $Why } }
  if ($env:GPUWIN_KLOG_KEEP_ALL -eq '1') { return & $none 'GPUWIN_KLOG_KEEP_ALL=1' }
  $blocks = @(@($Spec['Checks']) + @($Spec['Extract']) | Where-Object { $_ -is [hashtable] })
  foreach ($w in @(@($Spec['SkipWhen']) + @($blocks | ForEach-Object { $_['SkipWhen'] }))) {
    if ($w -is [hashtable] -and (Test-BoardKlogFrom "$($w['From'])" $InstName $StepName $BaseName)) { return & $none "a SkipWhen reads $($w['From']) as one text" }
  }
  $pats = [Collections.Generic.List[string]]::new()
  foreach ($c in @($Spec['Checks'])) {
    if ($c -isnot [hashtable] -or -not (Test-BoardKlogFrom "$($c['From'])" $InstName $StepName $BaseName)) { continue }
    $keepRx = Get-BoardCheckKeepRegexes -Check $c
    if ($null -eq $keepRx) {
      return & $none "check '$($c['Id'])' reads $($c['From']) with Kind '$($c['Kind'])', which is not matched line by line"
    }
    foreach ($p in $keepRx.Patterns) { $pats.Add("$p") }
  }
  foreach ($e in @($Spec['Extract'])) {
    if ($e -isnot [hashtable] -or -not (Test-BoardKlogFrom "$($e['From'])" $InstName $StepName $BaseName)) { continue }
    foreach ($k in 'Pattern', 'After', 'Until') { if ($e[$k]) { $pats.Add("$($e[$k])") } }
  }
  $keep = [Collections.Generic.List[string]]::new()
  foreach ($p in $pats) {
    $q = [regex]::Replace($p, '\{#?[a-z][a-z0-9_]*\}', '.*')
    if ($q -cne $p -and $p -match '\(\?<?!') { return & $none "the pattern /$p/ has a {name} and a negative lookaround" }
    try { $null = [regex]::new($q, 'IgnoreCase') } catch { return & $none "the pattern /$p/ does not compile" }
    if (-not $keep.Contains($q)) { $keep.Add($q) }
  }
  $hex = ConvertTo-BoardHex (ConvertTo-Json -InputObject ([string[]]$keep.ToArray()) -Compress)
  if ($hex.Length -gt 6000) { return & $none "the $($keep.Count) keep pattern(s) take $($hex.Length) hexadecimal characters, more than 6000 for one command" }
  [pscustomobject]@{ Patterns = [string[]]$keep.ToArray(); Hex = $hex; Why = "$($keep.Count) keep pattern(s)" }
}

# 优先板上 kjudge；仅在 PASS 时写回放兼容的精简 klog（头行 + 命中样本 + 摘要注释），FAIL 或不支持时拉全量 kread-gz。
# 两条路都按 Get-BoardKlogKeep 在板上筛掉不留的 D 级行。整份取回时末行的 KLOGR-FILTER 不进日志文件，写到同目录的
# <实例名>-klog-filter.txt：KLOGR-FILTER dropped=<筛掉的行数> patterns=<正则个数>，或不筛时 KLOGR-FILTER off: <原因>
# （判据用不到 D 级行以外的原因、板上正则编不成、旧版代理不认 -KeepHex），读证据时从那里知道这份日志少了哪些行。
function Save-BoardKlogForStep {
  param([hashtable]$Backend, [hashtable]$Spec, [object]$Inst, $Mark, [string]$File, [string]$KlogCap = '')
  $baseName = Get-BoardInstBaseName $Inst
  $keep = Get-BoardKlogKeep $Spec "$($Inst.Name)" "$($Inst.Step.Name)" $baseName
  $hex = "$($keep.Hex)"
  if ($Backend.ContainsKey('SupportsKjudge') -and $Backend.SupportsKjudge) {
    $jspec = Get-BoardKjudgeSpec $Spec "$($Inst.Name)" "$($Inst.Step.Name)" $baseName
    if ($null -ne $jspec) {
      $jr = Invoke-BoardKjudge -Backend $Backend -Mark $Mark -Spec $jspec -KeepHex $hex -KlogCap $KlogCap
      if ($null -ne $jr -and [bool]$jr['pass'] -and [bool]$jr['header_ok']) {
        $compact = [Collections.Generic.List[string]]::new()
        $compact.Add("$($jr['header'])")
        foreach ($s in @($jr['samples'])) {
          if ("$s") { $compact.Add("$s") }
        }
        $filter = if ($jr['filter']) { "; $($jr['filter'])" } else { '' }
        $compact.Add("# KJUDGE pass lines=$($jr['lines']) err=0 fault=0$filter (set GPUWIN_KLOG_KEEP_ALL=1 to save full klog)")
        Save-BoardLines $File ([string[]]$compact.ToArray())
        return
      }
    }
  }
  $got = Split-BoardKlogFilter ([string[]]@(Read-BoardKlog $Backend $Mark 300 $hex $KlogCap))
  $note = if ($got.Note) { $got.Note } else { "KLOGR-FILTER off: $($keep.Why)" }
  Save-BoardLines $File $got.Body
  Save-BoardLines ($File -replace '\.txt$', '-filter.txt') @($note)
}

# 重启 GPU 设备并按条件等待固件重新启动（去掉固定睡眠，上限 30 秒），内核日志写到 KlogFile。
# 轮询设备问题码回到 0 且内核日志出现 'fw: MCU booted after' 即立即返回；连续 3 次读到问题码 43 时快速失败；
# 超时判 FAIL 并在 Lines/Text/ErrLine 写入符合统一契约的结构化错误行 ERR。返回结果行对象，另带 Off（重启前的内核日志
# 标记：长度与文件 ID）、Lines（板上的回答与超时错误行）、TimedOut、ElapsedMs 与 ErrLine。Verdict 为 FAIL 时：
# 组首让开关生效的那次重启失败，该组不运行（开关是否生效无从得知，结果不可归因）；切片里的 restart-gpu 动作失败，
# 切片已判 FAIL，后面的步骤照常运行，它们的输出与内核日志留作排查，开关的还原与复位照常由组末与切片末的 finally 做。
function Restart-BoardGpu {
  param(
    [hashtable]$Backend,
    [string]$KlogFile,
    [string]$Id,
    [int]$TimeoutSec = 30,
    [int]$PollMs = 500
  )
  $mark = Get-BoardKlen $Backend
  $r = Invoke-BoardAgent $Backend 'restart-gpu' @() 150
  $timeoutMs = [Math]::Max(1, $TimeoutSec) * 1000
  $stepMs = [Math]::Max(50, $PollMs)
  $t0 = Get-BoardNowMs $Backend
  $hasRealOrVirtClock = ($Backend.ContainsKey('ClockMs') -and $null -ne $Backend['ClockMs']) -or ($Backend.ContainsKey('SleepMs') -and $null -ne $Backend['SleepMs'])
  $maxPolls = [Math]::Max(1, [int][Math]::Ceiling($timeoutMs / [double]$stepMs))
  $prob = ''
  $klog = @()
  $booted = 0
  $bad = 0
  $badProbStreak = 0
  $timedOut = $false
  $polls = 0
  while ($true) {
    $polls++
    $klogFresh = $false
    $prob = "$(Get-BoardValue (Invoke-BoardAgent $Backend 'devprob') 'PNPPROB ')"
    if ($prob -match '^0 ') {
      $badProbStreak = 0
      $klog = @(Read-BoardKlog $Backend $mark 300)
      $klogFresh = $true
      $booted = @($klog | Where-Object { $_ -match 'fw: MCU booted after' }).Count
      $bad = @($klog | Where-Object { $_ -match 'Failed to boot MCU|\] E fw:|\] E BROKEN' }).Count
      if ($booted -ge 1 -or $bad -ge 1) { break }
    } elseif ($prob -match '^43\b') {
      $badProbStreak++
      if ($badProbStreak -ge 3) {
        $klog = @(Read-BoardKlog $Backend $mark 300)
        $booted = @($klog | Where-Object { $_ -match 'fw: MCU booted after' }).Count
        $bad = @($klog | Where-Object { $_ -match 'Failed to boot MCU|\] E fw:|\] E BROKEN' }).Count
        break
      }
    } else {
      $badProbStreak = 0
    }
    $elapsedMs = (Get-BoardNowMs $Backend) - $t0
    if ($elapsedMs -ge $timeoutMs -or (-not $hasRealOrVirtClock -and $polls -ge $maxPolls) -or $polls -ge 10000) {
      $timedOut = $true
      if (-not $klogFresh) {
        $klog = @(Read-BoardKlog $Backend $mark 300)
        $booted = @($klog | Where-Object { $_ -match 'fw: MCU booted after' }).Count
        $bad = @($klog | Where-Object { $_ -match 'Failed to boot MCU|\] E fw:|\] E BROKEN' }).Count
      }
      break
    }
    $remMs = [int][Math]::Ceiling($timeoutMs - $elapsedMs)
    Wait-BoardMs $Backend ([Math]::Min($stepMs, [Math]::Max(50, $remMs)))
  }
  if ($KlogFile) { Save-BoardLines $KlogFile $klog }
  $elMs = [int][Math]::Round((Get-BoardNowMs $Backend) - $t0)
  $ok = (-not $timedOut -and $booted -ge 1 -and $bad -eq 0 -and $prob -match '^0 ')
  $errLine = ''
  $outLines = [Collections.Generic.List[string]]::new()
  foreach ($x in @($r)) { if ($null -ne $x) { $outLines.Add("$x") } }
  $outLines.Add("PNPPROB $prob")
  $text = "GPU device restart ($(Get-BoardValue $r 'RESTART ')): 'fw: MCU booted after' lines $booted, firmware error lines $bad, device problem '$prob'"
  if ($timedOut) {
    $probShort = if ($prob) { $prob } else { 'unknown' }
    $errLine = Format-ProbeErrorLine -Source 'board-exec' -Kind 'ERR' -Case 'restart-gpu' -Obj $script:BoardGpuId `
      -Field 'ready' -Want 'prob=0,mcu_booted>=1' -Got "prob=$probShort booted=$booted bad=$bad" -Rc 'timeout' `
      -Basis "timeout=${TimeoutSec}s" -Ctx ([ordered]@{ elapsed_ms = $elMs; polls = $polls; id = $(if ($Id) { $Id } else { '-' }) })
    $outLines.Add($errLine)
    $text = "${text}; timed out after $TimeoutSec s; $errLine"
  }
  [pscustomobject]@{
    Verdict = $(if ($ok) { 'PASS' } else { 'FAIL' })
    Id = $Id
    Text = $text
    Off = $mark
    Lines = $outLines.ToArray()
    TimedOut = $timedOut
    ElapsedMs = $elMs
    ErrLine = $errLine
  }
}

# 整板重启后按条件轮询会话 1（控制台已登录、dwm 在跑）、GPU 设备问题码 0 与显示路径可读，取代无条件 60 秒睡眠。
# 超时返回 Ok=$false 与符合统一契约的结构化错误行 ERR。
function Wait-BoardRebootReady {
  param(
    [hashtable]$Backend,
    [string]$PackageDir = '',
    [int]$TimeoutSec = 90,
    [int]$PollMs = 2000,
    [int]$MinDisplayPaths = 0,
    [string]$What = 'reboot'
  )
  $timeoutMs = [Math]::Max(1, $TimeoutSec) * 1000
  $stepMs = [Math]::Max(50, $PollMs)
  $t0 = Get-BoardNowMs $Backend
  $hasRealOrVirtClock = ($Backend.ContainsKey('ClockMs') -and $null -ne $Backend['ClockMs']) -or ($Backend.ContainsKey('SleepMs') -and $null -ne $Backend['SleepMs'])
  $maxPolls = [Math]::Max(1, [int][Math]::Ceiling($timeoutMs / [double]$stepMs))
  $pkgDir = $PackageDir
  $console = 'no'; $dwm = 'no'; $prob = 'unknown'; $disp = 'no'; $paths = -1; $dispWhy = 'waiting for session 1'
  $polls = 0
  $readyCmd = "`$u = ''; try { `$u = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10).UserName } catch { }; `$d = [bool](Get-Process -Name dwm -ErrorAction SilentlyContinue | Where-Object { `$_.SessionId -gt 0 }); `$p = (Get-PnpDeviceProperty -InstanceId '$script:BoardGpuId' -KeyName DEVPKEY_Device_ProblemCode -ErrorAction SilentlyContinue).Data; 'BOARD-READY console=' + `$(if (`$u) { 'yes' } else { 'no' }) + ' dwm=' + `$(if (`$d) { 'yes' } else { 'no' }) + ' prob=' + `$(if (`$null -ne `$p) { [int]`$p } else { 'unknown' })"
  while ($true) {
    $polls++
    $console = 'no'; $dwm = 'no'; $prob = 'unknown'; $disp = 'no'; $paths = -1; $dispWhy = 'waiting for session 1'
    if ($Backend.ContainsKey('CanDesktopReady') -and $Backend['CanDesktopReady']) {
      $raw = @(& $Backend.Run $readyCmd 30)
      $line = @($raw | Where-Object { "$_" -match '^BOARD-READY console=(yes|no) dwm=(yes|no) prob=(\S+)' }) | Select-Object -First 1
      if ($line -and "$line" -match '^BOARD-READY console=(yes|no) dwm=(yes|no) prob=(\S+)') {
        $console = $Matches[1]; $dwm = $Matches[2]; $prob = $Matches[3]
      }
    } else {
      $raw = @(Invoke-BoardAgent $Backend 'probe' @() 60)
      $pf = @{}
      foreach ($l in $raw) { if ($l -match '^FACT ([A-Za-z0-9._:\\-]+)=(.*)$') { $pf[$Matches[1]] = $Matches[2].Trim() } }
      $console = if ($pf['session.console'] -ceq 'yes') { 'yes' } else { 'no' }
      $dwm = if ($pf.ContainsKey('desktop.dwm')) { if ($pf['desktop.dwm'] -ceq 'yes') { 'yes' } else { 'no' } } else { $console }
      $prob = if ($pf.ContainsKey('device.problem') -and $pf['device.problem'] -ne '') { "$($pf['device.problem'])" } else { 'unknown' }
      if (-not $pkgDir -and $pf['package.dir']) { $pkgDir = "$($pf['package.dir'])" }
    }
    if ($console -ceq 'yes' -and $dwm -ceq 'yes' -and $prob -ceq '0') {
      if ($pkgDir) {
        $q = @(& $Backend.Run "pwsh -NoProfile -File $pkgDir\display-topo.ps1 -Mode query" 60)
        $topo = ConvertFrom-BoardTopo -Query $q
        $disp = "$($topo['display.readable'])"
        $paths = if ($topo.ContainsKey('display.paths')) { [int]$topo['display.paths'] } else { -1 }
        $dispWhy = if ($disp -ceq 'yes') { 'ok' } else { "$($topo['display.why'])" }
        if ($disp -ceq 'yes' -and $paths -ge $MinDisplayPaths) {
          $el = [int][Math]::Round((Get-BoardNowMs $Backend) - $t0)
          return [pscustomobject]@{
            Ok = $true; Console = $console; Dwm = $dwm; Prob = $prob; Display = $disp; Paths = $paths
            ElapsedMs = $el; Polls = $polls; ErrLine = ''
            Line = "REBOOT-READY console=$console dwm=$dwm prob=$prob display=$disp paths=$paths elapsed_ms=$el polls=$polls"
          }
        }
      } else {
        $disp = 'skipped'; $paths = 0
        $el = [int][Math]::Round((Get-BoardNowMs $Backend) - $t0)
        return [pscustomobject]@{
          Ok = $true; Console = $console; Dwm = $dwm; Prob = $prob; Display = $disp; Paths = $paths
          ElapsedMs = $el; Polls = $polls; ErrLine = ''
          Line = "REBOOT-READY console=$console dwm=$dwm prob=$prob display=$disp paths=$paths elapsed_ms=$el polls=$polls"
        }
      }
    }
    $elapsedMs = (Get-BoardNowMs $Backend) - $t0
    if ($elapsedMs -ge $timeoutMs -or (-not $hasRealOrVirtClock -and $polls -ge $maxPolls) -or $polls -ge 10000) {
      $el = [int][Math]::Round($elapsedMs)
      $want = if ($MinDisplayPaths -gt 0) { "console=yes,dwm=yes,prob=0,display=yes,paths>=$MinDisplayPaths" } else { 'console=yes,dwm=yes,prob=0,display=yes' }
      $got = "console=$console,dwm=$dwm,prob=$prob,display=$disp,paths=$paths"
      $errLine = Format-ProbeErrorLine -Source 'board-exec' -Kind 'ERR' -Case 'reboot-ready' -Obj 'session1-display' `
        -Field 'ready' -Want $want -Got $got -Rc 'timeout' -Basis "timeout=${TimeoutSec}s" `
        -Ctx ([ordered]@{ elapsed_ms = $el; polls = $polls; what = $What; why = $dispWhy })
      return [pscustomobject]@{
        Ok = $false; Console = $console; Dwm = $dwm; Prob = $prob; Display = $disp; Paths = $paths
        ElapsedMs = $el; Polls = $polls; ErrLine = $errLine; Line = $errLine
      }
    }
    $remMs = [int][Math]::Ceiling($timeoutMs - $elapsedMs)
    Wait-BoardMs $Backend ([Math]::Min($stepMs, [Math]::Max(50, $remMs)))
  }
}

# 整板重启：经后端的 Reboot 等 Windows 回来，过程原文写到 File。回不来时抛出 BoardInvalid，整次运行停下。
# 回来之后建一次工作目录、传一次 board-agent.ps1，并按条件轮询会话 1（dwm）、GPU 问题码 0 与显示路径就绪
# （Wait-BoardRebootReady，取代无条件 60 秒睡眠；超时把结构化 ERR 行追加写进 File 并抛出 BoardInvalid）。
# 后端的 Code：1 超时、3 重启前连不上、其他非 0 都按回不来处理；4 是重启命令没有确认发出，开发板可能仍在同一次开机上，
# 不置 BoardLost（组末的还原照常发命令）；130 是 wait 被 INT、TERM 结束，按运行器现有的中断路径抛出。
function Invoke-BoardReboot {
  param(
    [hashtable]$Backend,
    [string]$AgentFile,
    [string]$File,
    [string]$What,
    [string]$PackageDir = '',
    [int]$ReadyTimeoutSec = 90,
    [int]$ReadyPollMs = 2000,
    [int]$MinDisplayPaths = 0,
    [scriptblock]$Emit = $null,
    [string]$Ledger = ''
  )
  # 发出之前就计数：重启没有确认发出或回不来时开发板的状态同样不明，之前的共享运行不再作数。
  $script:BoardReboots++
  $rb = & $Backend.Reboot 600
  $lines = @($rb.Lines)
  Save-BoardLines $File $lines
  $last = @($lines | Where-Object { $_ }) | Select-Object -Last 1
  if ($rb.Code -eq 130) { throw [Management.Automation.PipelineStoppedException]::new() }
  if ($rb.Code -eq 4) {
    throw (New-BoardInvalid "the board did not take the reboot command for $What (reboot-wait exit 4: $last); the run stops")
  }
  if ($rb.Code -ne 0) {
    # 回不来时先按账本救一次（规则见文件头）：开关没有还原就等不到能发重启的开机，重启这一步因此永远等不到。救回来时
    # 开发板已重新开机，照常往下走（重装代理、等会话 1 就绪），这一次重启仍算回来了。
    $lp = if ($Ledger) { $Ledger } else { $script:BoardLedger }
    if (Invoke-BoardSwitchRescue -Backend $Backend -Path $lp -Emit $Emit -What $What -AgentFile $AgentFile -PackageDir $PackageDir) {
      if ($script:BoardRescueLast) { $last = $script:BoardRescueLast }
      $lines = @($lines) + @("RESCUE the switches in the ledger were set back and the board came back to Windows: $last")
      Save-BoardLines $File $lines
    } else {
      $script:BoardLost = $true
      throw (New-BoardInvalid "the board did not come back to Windows after $What (reboot-wait exit $($rb.Code): $last); the run stops")
    }
  }
  $mk = Install-BoardAgent $Backend $AgentFile
  if (-not ($mk -match '^MKDIR ok')) {
    $script:BoardLost = $true
    throw (New-BoardInvalid "the board does not answer after $What`: $(($mk | Select-Object -First 2) -join ' | ')")
  }
  $ready = Wait-BoardRebootReady -Backend $Backend -PackageDir $PackageDir -TimeoutSec $ReadyTimeoutSec -PollMs $ReadyPollMs -MinDisplayPaths $MinDisplayPaths -What $What
  Save-BoardLines $File (@($lines) + @($ready.Line))
  if (-not $ready.Ok) {
    throw (New-BoardInvalid "the board did not become ready after $What within $ReadyTimeoutSec s: $($ready.ErrLine)")
  }
  $last
}

# 等内核日志出现匹配的行（AfterMatch）。返回结果行：等到为 PASS，等不到为 FAIL，板上没有回答为 INVALID。
function Wait-BoardKlog {
  param([hashtable]$Backend, $Mark, [hashtable]$After, [string]$File, [string]$Id)
  $limit = if ($After['TimeoutSec']) { [int]$After.TimeoutSec } else { 30 }
  $pat = "$($After.Pattern)"
  $a = @('-Off', "$([long]$Mark.Len)")
  if ("$($Mark.Id)") { $a += @('-Id', "$($Mark.Id)") }
  $a += @('-PatternHex', (ConvertTo-BoardHex $pat), '-TimeoutSec', "$limit")
  $raw = Invoke-BoardAgent $Backend 'wait-klog' $a ($limit + 60)
  Save-BoardLines $File $raw
  $w = Get-BoardValue $raw 'WAITKLOG '
  if ("$w" -match '^match after (\d+) s: (.*)$') { return New-BoardLine 'PASS' $Id "kernel log line matching /$pat/ after $($Matches[1]) s: $(Format-BoardClip $Matches[2])" }
  if ("$w" -match '^timeout') { return New-BoardLine 'FAIL' $Id "no kernel log line of the current boot matching /$pat/ within $limit s since offset $($Mark.Len); the step was not run ($w)" }
  New-BoardLine 'INVALID' $Id "wait-klog gave no WAITKLOG line: '$(Format-BoardClip "$(($raw | Select-Object -First 1))")'; the step was not run"
}

# 步骤脚本：设环境变量，进驱动包目录，运行程序，最后一行写退出码。单引号里的单引号写两遍。
# 判定按最后这一行 exit=<进程退出码> 核对 RESULT 之后程序是否以非 0 退出（board-checks.ps1 文件头 probe-result 一条）。
# 第二行把控制台输出编码设成 UTF-8（无 BOM），程序跑完（含没能启动）再改回原来的：包装层按 [Console]::OutputEncoding
# 解子进程的输出、再按它写回，原先就是控制台代码页。英文系统的 OEM 437 是单字节代码页，一来一回逐字节不变；中文系统
# 的 936 是双字节代码页，子进程写的 UTF-8 经这一来一回有损（开发板 SD 卡系统实测：vid-regress.ps1 登记行的
# "— " 成了 '?'，后面的空格也没了，判据对不上）。设置时改的是这一步所在控制台的代码页，子进程启动时继承：按控制台
# 代码页输出的程序（pwsh、.NET 程序、cmd 与多数系统命令行工具）随之写 UTF-8，自己设 UTF-8 的脚本与原样写字节的探针
# 本来就是 UTF-8，包装层都按 UTF-8 正确读回。读这份输出的几处本来就按 UTF-8 读：run-step 把字节落盘后按 UTF-8 读回，
# run-steps 在代理进程里拿字符串，会话 1 的 lc-agent.ps1 对包装脚本按 UTF-8 解码。固定按 OEM 或 ANSI 代码页写的程序
# 写出的非 ASCII 字节原先也在 run-step 按 UTF-8 读回时坏掉，现在坏在包装层，结果相同。改回原来的代码页是因为控制台可能
# 与别的进程共用（lc-agent.ps1、run-steps 在代理进程的运行空间里执行这一步、电脑上单测直接运行它）；控制台不在时
# 设置会抛异常，这时什么也不改，与原先一样。
function New-BoardStepScript {
  param([hashtable]$Step, [hashtable]$Vars)
  $q = { param($s) "'" + ("$s" -replace "'", "''") + "'" }
  $sub = { param($s) $t = "$s"; foreach ($k in $Vars.Keys) { $t = $t.Replace("{$k}", "$($Vars[$k])") }; $t }
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add("`$ErrorActionPreference = 'Continue'")
  $lines.Add($script:BoardStepUtf8On)
  if ($Step['Env']) { foreach ($k in @($Step.Env.Keys | Sort-Object)) { $lines.Add("`$env:$k = $(& $q $Step.Env[$k])") } }
  $lines.Add("Set-Location -LiteralPath $(& $q $Vars['pkg'])")
  $argv = @(@($Step['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { & $q (& $sub $_) }) -join ' '
  # 未能启动时没有进程退出码。先输出稳定的异常名和命令名，判定不依赖本地化的错误文本或控制台编码。
  $lines.Add('try {')
  $lines.Add("  & $(& $q (& $sub $Step.Exe)) $argv 2>&1 | ForEach-Object { `"`$_`" }".Replace('  2>&1', ' 2>&1'))
  $lines.Add('} catch [System.Management.Automation.CommandNotFoundException] {')
  $lines.Add('  "CommandNotFoundException: ''$($_.Exception.CommandName)''"')
  $lines.Add('  $_.Exception.Message')
  $lines.Add("  $script:BoardStepUtf8Off")
  $lines.Add('  return "exit="')
  $lines.Add('}')
  $lines.Add($script:BoardStepUtf8Off)
  $lines.Add('"exit=$LASTEXITCODE"')
  $lines.ToArray()
}
# 步骤脚本里设与还原 UTF-8 输出编码的两行（New-BoardStepScript 的说明）。只在设成了时还原，exit= 一行是 ASCII，
# 还原之后再写与哪种代码页都是同样的字节。
$script:BoardStepUtf8On = '$__rkOutEnc = $null; try { $__rkOutEnc = [Console]::OutputEncoding; [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { $__rkOutEnc = $null }'
$script:BoardStepUtf8Off = 'if ($null -ne $__rkOutEnc) { try { [Console]::OutputEncoding = $__rkOutEnc } catch { } }'

# 一个步骤实例的架构：PerArch 步骤是它自己那一份的架构；其余步骤只在 arm64 上跑一次、实例不带架构，按 arm64
# 算（与 Get-BoardPrograms 的 arches 同一口径）。Upload 与参数里的 {arch} 都按它展开：不带架构的步骤写
# Upload = '{arch}/<程序>.exe' 时，原先 {arch} 展开成空串，找的是 mesa\tests\out\<程序>.exe，整步判 INVALID。
function Get-BoardInstArch($Inst) {
  if ($Inst -and "$($Inst.Arch)") { "$($Inst.Arch)" } else { 'arm64' }
}

# 步骤脚本里的变量：驱动包目录、暂存目录、架构与该架构的探针目录；另加前面步骤 Capture 取到的值（-Caps），
# 后面的步骤参数里就能引用 {<变量名>}。
function Get-BoardStepVars([hashtable]$Facts, $Inst, [hashtable]$Caps = @{}) {
  $v = @{ pkg = $Facts['package.dir']; stage = "$script:BoardWork\stage"; arch = (Get-BoardInstArch $Inst)
    probe = $(if (-not $Inst.Arch -or $Inst.Arch -eq 'arm64') { $Facts['package.dir'] } else { "$($Facts['package.dir'])\probe-$($Inst.Arch)" }) }
  foreach ($k in $Caps.Keys) { if (-not $v.ContainsKey($k)) { $v[$k] = $Caps[$k] } }
  $v
}

# 一步的 Capture：从它的输出里按正则取值，存进 $Caps 供后面的步骤参数与判据引用。Capture 写一项或几项的数组。
# 取值的捕获组写 (?<value>…)；没有时取第一个捕获组，再没有时取整个匹配。取不到时什么也不存（判定层另行判 FAIL）。
# 同名的几项是同一个值的几种读数：取到的几种都相同时存这个值；不同时不存（后面引用它的步骤参数不替换，判定层判
# INVALID 并写出各自的原文），与判定层同一口径。
# Pattern 里的 {名字} 换成已取到的值（按正则转义）；引用的名字还没有取到时这一项不取。
function Add-BoardCapture([hashtable]$Step, [string]$File, [hashtable]$Caps) {
  if (-not $Step['Capture']) { return }
  $src = Read-BoardSource -Path $File
  if ($src.State -ne 'ok') { return }
  $lines = $src.Lines
  $cps = @($Step.Capture)
  $lastOf = @{}
  for ($i = 0; $i -lt $cps.Count; $i++) { $lastOf["$($cps[$i].Name)"] = $i }
  $found = @{}
  for ($i = 0; $i -lt $cps.Count; $i++) {
    $nm = "$($cps[$i].Name)"
    if (-not $found.ContainsKey($nm)) { $found[$nm] = [Collections.Generic.List[string]]::new() }
    $pat = "$($cps[$i].Pattern)"
    $refs = @([regex]::Matches($pat, '\{([a-z][a-z0-9_]*)\}') | ForEach-Object { $_.Groups[1].Value })
    if (-not @($refs | Where-Object { -not $Caps.ContainsKey($_) }).Count) {
      foreach ($r in $refs) { $pat = $pat.Replace("{$r}", [regex]::Escape("$($Caps[$r])")) }
      $rx = [regex]::new($pat)
      foreach ($l in $lines) {
        $m = $rx.Match("$l")
        if (-not $m.Success) { continue }
        $found[$nm].Add($(if ($m.Groups['value'].Success) { $m.Groups['value'].Value } elseif ($m.Groups.Count -gt 1) { $m.Groups[1].Value } else { $m.Value }))
        break
      }
    }
    if ($lastOf[$nm] -ne $i) { continue }
    $vals = @($found[$nm] | Select-Object -Unique)
    if ($vals.Count -eq 1) { $Caps[$nm] = "$($vals[0])" }
  }
}

# 判据写的注册表事实 reg:<Scope>\<值名>：开批时读一次（board-agent.ps1 的 rval，只读）。
# 值写 '0x…'（REG_DWORD 的十六进制）、'absent'（没写过）或 'unknown'（读不出、不是 REG_DWORD、取值名写错）。
function Get-BoardRegistryFact {
  param([hashtable]$Backend, [string]$Name)
  if ("$Name" -notmatch '^reg:(Parameters|ClassKey)\\([A-Za-z0-9_.-]+)$') { return 'unknown' }
  $scope = if ($Matches[1] -ceq 'ClassKey') { 'C' } else { 'P' }
  $raw = Get-BoardValue (Invoke-BoardAgent $Backend 'rval' @('-Scope', $scope, '-Name', $Matches[2])) 'RVAL '
  if ("$raw" -match '^(absent|0x[0-9a-f]+)$') { return "$raw" }
  'unknown'
}

# 判据引用了 <步骤名>-umd12（或 <实例名>-umd12）的步骤要取用户态驱动的日志：这类步骤不能用一次调用运行（步前要在板上
# 记下各份日志的长度，步后按它取回），单独运行。
function Test-BoardWantsUmd([hashtable]$Spec, $Inst) {
  $st = $Inst.Step
  $baseName = Get-BoardInstBaseName $Inst
  $froms = @(@($Spec.Checks) + @($Spec['Extract']) + @($Spec['SkipWhen']) | Where-Object { $null -ne $_ } |
      ForEach-Object { if ($_.ContainsKey('From')) { "$($_.From)" } })
  @($froms | Where-Object {
      $_ -match "^$([regex]::Escape($st.Name))-(\{arch\}-)?(\{iter\}-)?umd12$" -or
      $_ -ceq "$($Inst.Name)-umd12" -or
      $_ -ceq "$baseName-umd12"
    }).Count -gt 0
}

# 收集判据/Extract/SkipWhen 引用该步骤实例的额外驱动日志流（'<步骤>:<流>'，如 hdmirx/hdmirxaud/usbc/idd/d3d12umd/d3d10umd）。
function Get-BoardStepDrvStreams([hashtable]$Spec, $Inst) {
  $st = $Inst.Step
  $baseName = Get-BoardInstBaseName $Inst
  $froms = [Collections.Generic.List[string]]::new()
  foreach ($blk in @($Spec['Checks']) + @($Spec['Extract']) + @($Spec['SkipWhen'])) {
    if ($blk -isnot [hashtable]) { continue }
    if ($blk.ContainsKey('From')) { $froms.Add("$($blk['From'])") }
    if ($blk['SkipWhen'] -is [hashtable] -and $blk['SkipWhen'].ContainsKey('From')) { $froms.Add("$($blk['SkipWhen']['From'])") }
  }
  $want = [Collections.Generic.List[string]]::new()
  $snEsc = [regex]::Escape("$($st.Name)")
  foreach ($fr in $froms) {
    $sp = Split-BoardFrom $fr
    if (-not $sp.IsExtra) { continue }
    $hit = ($sp.Inst -ceq "$($Inst.Name)") -or ($sp.Inst -ceq $baseName) -or ($sp.Inst -ceq "$($st.Name)") -or
      ($sp.Inst -cmatch "^$snEsc-(\{arch\}|\{iter\}|\{arch\}-\{iter\})$")
    if ($hit -and -not $want.Contains($sp.Stream)) { $want.Add($sp.Stream) }
  }
  $want.ToArray()
}

# 经 board-agent.ps1 drvlogs -Mode fetch 取回各驱动日志流增量，按流解包并落盘（<Dir>\<InstName>-<流>.txt）。
# state=unchanged（文件存在但本步未新增字节）写单行注释头避免 absent 误判 INVALID；文件缺失或无 DRVLOGS done 则置不完整。
function Invoke-BoardDrvStreamFetch {
  param(
    [hashtable]$Backend,
    [string]$MarkName,
    [string[]]$Streams,
    [string]$Dir = '',
    [string]$InstName = '',
    [int]$TimeoutSec = 300
  )
  $raw = @(Invoke-BoardAgent $Backend 'drvlogs' @('-Mode', 'fetch', '-Name', $MarkName, '-Streams', ($Streams -join ',')) $TimeoutSec)
  $byStream = [ordered]@{}
  $unchanged = @{}
  foreach ($st in $Streams) { $byStream[$st] = [Collections.Generic.List[string]]::new() }
  $curStream = ''
  $curLeaf = ''
  $done = $false
  foreach ($l in $raw) {
    $s = "$l"
    if ($s -match '^DRVTAIL (\S+) (\S+) (.*)$') {
      $curStream = $Matches[1]
      $curLeaf = $Matches[2]
      if (-not $byStream.Contains($curStream)) { $byStream[$curStream] = [Collections.Generic.List[string]]::new() }
      continue
    }
    if ($s -match '^DRVTAIL-GZ (\S+)$' -and $curStream) {
      $bytes = Expand-BoardGzBase64 $Matches[1]
      if ($null -ne $bytes) {
        $txt = [Text.Encoding]::UTF8.GetString($bytes)
        foreach ($dl in $txt.Split("`n")) {
          $trim = $dl.TrimEnd("`r")
          $byStream[$curStream].Add($trim)
        }
        $lst = $byStream[$curStream]
        if ($lst.Count -gt 0 -and $lst[$lst.Count - 1] -ceq '') { $lst.RemoveAt($lst.Count - 1) }
      }
      $curStream = ''; $curLeaf = ''
      continue
    }
    if ($s -match '^DRVLOG (\S+) (\S+) state=unchanged\b') {
      $unchanged[$Matches[1]] = $s
      continue
    }
    if ($s -match '^DRVLOGS fetch done\b') { $done = $true }
  }
  $linesByStream = [ordered]@{}
  foreach ($st in $Streams) {
    $arr = $byStream[$st].ToArray()
    if (-not $arr.Count -and $unchanged.ContainsKey($st)) {
      $arr = @("# $($unchanged[$st])")
    }
    $linesByStream[$st] = $arr
    if ($Dir -and $InstName) {
      Save-BoardLines (Join-Path $Dir "$InstName-$st.txt") ([string[]]$arr)
    }
  }
  [pscustomobject]@{ Done = $done; LinesByStream = $linesByStream; Raw = $raw }
}

# 一份用户态驱动日志自字节偏移 From 起的各行（行的切法同 ReadAllLines）；From 为负或超过文件长度时从 0 起。
# 取用户态驱动日志时板上已切好这一步的部分（board-agent.ps1 的 umdlogs，切点见其中的 Get-UmdCutFrom），这里从 0 读
# 取回的那一段。
function Read-BoardLogTail([string]$Path, [long]$From) {
  $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
  try {
    if ($From -lt 0 -or $From -gt $fs.Length) { $From = 0 }
    $null = $fs.Seek($From, [IO.SeekOrigin]::Begin)
    $sr = [IO.StreamReader]::new($fs, [Text.UTF8Encoding]::new($false), $From -eq 0)
    $lines = [Collections.Generic.List[string]]::new()
    while ($null -ne ($l = $sr.ReadLine())) { $lines.Add($l) }
    , $lines.ToArray()
  } finally { $fs.Dispose() }
}

# 会话 1 计划任务退路的轮询等待（缺省每 0.5 s 轮询一次 task-poll，取代旧的 10 s 慢轮询）。
# 启动初期给短暂宽限（5 s）防任务尚未从 Ready 切到 Running 时误早退；收到 end=True 立即结束。
function Wait-BoardScheduledTask {
  param(
    [hashtable]$Backend,
    [string]$Name,
    [int]$LimitSec,
    [int]$PollMs = 500,
    [int]$StartupGraceMs = 5000
  )
  $stepMs = [Math]::Max(50, $PollMs)
  $timeoutMs = [long]([Math]::Max(1, $LimitSec) + 30) * 1000L
  $t0 = Get-BoardNowMs $Backend
  $hasRealOrVirtClock = ($Backend.ContainsKey('ClockMs') -and $null -ne $Backend['ClockMs']) -or ($Backend.ContainsKey('SleepMs') -and $null -ne $Backend['SleepMs'])
  $maxPolls = [Math]::Max(1, [int][Math]::Ceiling($timeoutMs / [double]$stepMs))
  $done = $false
  $poll = ''
  $polls = 0
  $seenRunning = $false
  while ($true) {
    $elapsedMs = (Get-BoardNowMs $Backend) - $t0
    if ($polls -gt 0 -and ($elapsedMs -ge $timeoutMs -or (-not $hasRealOrVirtClock -and $polls -ge $maxPolls) -or $polls -ge 10000)) { break }
    $remMs = [int][Math]::Ceiling($timeoutMs - $elapsedMs)
    Wait-BoardMs $Backend ([Math]::Min($stepMs, [Math]::Max(50, $remMs)))
    $polls++
    $poll = "$(Get-BoardValue (Invoke-BoardAgent $Backend 'task-poll' @('-Name', $Name)) 'TASK ')"
    if ($poll -match 'end=True') { $done = $true; break }
    if ($poll -match 'state=(Running|Queued)') {
      $seenRunning = $true
      continue
    }
    if (-not $poll) { continue }
    if ($poll -match 'state=(missing|Disabled)') { break }
    $nowElapsed = (Get-BoardNowMs $Backend) - $t0
    if ($seenRunning -or $nowElapsed -ge $StartupGraceMs -or (-not $hasRealOrVirtClock -and $polls -ge 10)) {
      $poll2 = "$(Get-BoardValue (Invoke-BoardAgent $Backend 'task-poll' @('-Name', $Name)) 'TASK ')"
      if ($poll2) { $poll = $poll2 }
      if ($poll -match 'end=True') { $done = $true }
      break
    }
  }
  [pscustomobject]@{ Done = $done; Poll = $poll; Polls = $polls; ElapsedMs = [int][Math]::Round((Get-BoardNowMs $Backend) - $t0) }
}

# 从 board-agent.ps1 umdlogs 原文（单步或合批回传）解包落盘 <实例>-umd12-logs\*、cut.txt 与 <实例>-umd12.txt。
function Save-BoardUmdFromRaw {
  param(
    [AllowEmptyCollection()][string[]]$Raw = @(),
    [string]$Dir,
    [string]$InstName,
    [string]$InvalidId,
    [scriptblock]$Say
  )
  $umdDir = Join-Path $Dir "$InstName-umd12-logs"
  New-Item -ItemType Directory -Force $umdDir | Out-Null
  $umd = [Collections.Generic.List[string]]::new()
  $cut = [Collections.Generic.List[string]]::new()
  $leaf = ''
  $umdDone = $false
  foreach ($l in @($Raw)) {
    if ("$l" -match '^UMDTAIL (\S+) (from=\d+ length=\d+.*)$') { $leaf = $Matches[1]; $cut.Add("$leaf $($Matches[2])"); continue }
    if ("$l" -match '^UMDTAIL-GZ (\S+)$' -and $leaf) {
      $bytes = Expand-BoardGzBase64 $Matches[1]
      if ($null -eq $bytes) { $cut.Add("${leaf}: the UMDTAIL-GZ line does not decode"); $leaf = ''; continue }
      $f = Join-Path $umdDir $leaf
      [IO.File]::WriteAllBytes($f, $bytes)
      $umd.AddRange([string[]](Read-BoardLogTail $f 0))
      $leaf = ''
      continue
    }
    if ("$l" -match '^UMDLOGS done ') { $umdDone = $true }
    if ("$l" -match '^UMDSKIP |^UMDLOGS ') { $cut.Add("$l") }
  }
  Save-BoardLines (Join-Path $umdDir 'cut.txt') $cut.ToArray()
  Save-BoardLines (Join-Path $Dir "$InstName-umd12.txt") $umd.ToArray()
  if (-not $umdDone) {
    & $Say (New-BoardLine 'INVALID' $InvalidId "the user-mode driver logs of this step could not be read: the board gave no UMDLOGS done line (first line: '$(Format-BoardClip "$(@($Raw | Where-Object { "$_" }) | Select-Object -First 1)" 160)')")
  }
  $umdDone
}

# 从合批回传的 kjudge 或 kread-gz/kread 结果落盘 <实例>-klog.txt 与 <实例>-klog-filter.txt，口径与 Save-BoardKlogForStep 相同。
function Save-BoardKlogFromBatchResult {
  param($KjudgeObj, [string]$KlogGz = '', [string[]]$KlogLines = $null, $Keep = $null, [string]$File)
  if ($null -ne $KjudgeObj -and [bool]$KjudgeObj['pass'] -and [bool]$KjudgeObj['header_ok']) {
    $compact = [Collections.Generic.List[string]]::new()
    $compact.Add("$($KjudgeObj['header'])")
    foreach ($s in @($KjudgeObj['samples'])) { if ("$s") { $compact.Add("$s") } }
    $filter = if ($KjudgeObj['filter']) { "; $($KjudgeObj['filter'])" } else { '' }
    $compact.Add("# KJUDGE pass lines=$($KjudgeObj['lines']) err=0 fault=0$filter (set GPUWIN_KLOG_KEEP_ALL=1 to save full klog)")
    Save-BoardLines $File ([string[]]$compact.ToArray())
    return
  }
  $rawLines = @()
  if ($KlogGz) {
    $bytes = Expand-BoardGzBase64 $KlogGz
    if ($null -ne $bytes) { $rawLines = @([Text.UTF8Encoding]::new($false).GetString($bytes).Split("`n")) }
  } elseif ($null -ne $KlogLines) {
    $rawLines = @($KlogLines)
  }
  $got = Split-BoardKlogFilter ([string[]]$rawLines)
  $why = if ($null -ne $Keep -and "$($Keep.Why)") { "$($Keep.Why)" } else { 'no filter' }
  $note = if ($got.Note) { $got.Note } else { "KLOGR-FILTER off: $why" }
  Save-BoardLines $File $got.Body
  Save-BoardLines ($File -replace '\.txt$', '-filter.txt') @($note)
}

# 运行一个程序步骤（Action = 'run'）的一个实例，证据写到 Dir。返回运行前的内核日志标记（长度与文件 ID）；没有运行时返回 $null。
function Invoke-BoardRunStep {
  param([hashtable]$Backend, [hashtable]$Spec, [object]$Inst, [hashtable]$Facts, [string]$Dir, [string]$ProbeRoot, [scriptblock]$Say,
    [hashtable]$Caps = @{})
  $st = $Inst.Step
  $pre = Get-BoardPrefix $Spec
  $drvStreams = @(Get-BoardStepDrvStreams $Spec $Inst)
  # 会话 1 步骤在后端支持 SupportsLcBatch 且无额外驱动流时优先走常驻代理 batch 一次往返（上传/记偏移/运行/收输出与日志）；
  # 代理不可用或异常时自动落回下方原路径（0.5 s 计划任务退路）。
  if ($st.Session -ceq 'console' -and $drvStreams.Count -eq 0 -and $Backend.ContainsKey('SupportsLcBatch') -and [bool]$Backend.SupportsLcBatch) {
    $cb = Invoke-BoardConsoleBatch -Backend $Backend -Spec $Spec -Insts @($Inst) -Facts $Facts -Dir $Dir -ProbeRoot $ProbeRoot -Say $Say -Caps $Caps -WantLastMark
    if (-not $cb.Fallback) { return $cb.Mark }
  }
  $vars = Get-BoardStepVars $Facts $Inst $Caps
  $name = "$($Spec.Tag).$($Inst.Name)"
  if ($st['Upload']) {
    $rel = "$($st.Upload)".Replace('{arch}', (Get-BoardInstArch $Inst))
    $why = Copy-BoardUploadFromPackage $Backend $Facts $rel
    if ($why) { & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).upload" $why); return $null }
  }
  # 判据引用了 <实例名>-umd12 的步骤要取用户态驱动的日志。用户态驱动的详细行只由这一步的程序写：步骤脚本给程序设
  # RK_D3D12_VERBOSE=1（判据的 Env 自己写了这个变量时照判据），子进程继承。不建板上全局的开关文件 rk_d3d12_verbose.txt：
  # 它让桌面合成等所有进程都写详细行（驱动每 5 秒复核一次开关），日志与开销都落在别的进程上。
  $wantUmd = Test-BoardWantsUmd $Spec $Inst
  $stepDef = $st
  if ($wantUmd -and -not ($st['Env'] -and $st.Env.Contains('RK_D3D12_VERBOSE'))) {
    $env1 = @{ RK_D3D12_VERBOSE = '1' }
    if ($st['Env']) { foreach ($k in $st.Env.Keys) { $env1[$k] = $st.Env[$k] } }
    $stepDef = $st.Clone()
    $stepDef['Env'] = $env1
  }
  $stepFile = Join-Path $Dir "step-$($Inst.Name).ps1"
  # 首行是这一次上传的一次性标记：板端 run-step 从 BOARD_STEP_NONCE（没有时用 -Nonce 参数）拿到同一个标记来核对
  # （board-agent.ps1），对不上、或文件是空的就不执行并答一行 ERROR step-freshness。板上留着上一次的同名脚本
  # （Put（scp）失败、或上一次运行留下的）时不再被当成这一次的运行。标记与证据里的 step-<实例>.ps1 是同一份，
  # 复跑时能看出板上该是哪一份。
  $nonce = [guid]::NewGuid().ToString('N')
  Save-BoardLines $stepFile ([string[]](@("#@CRIT-STEP $nonce") + (New-BoardStepScript $stepDef $vars)))
  $putErr = & $Backend.Put $stepFile "$script:BoardWorkFwd/step-$name.ps1"
  if ($putErr) {
    & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).upload" "the step script of '$($Inst.Name)' did not land on the board: $putErr")
    return $null
  }

  # 步前在板上记下每份用户态驱动日志的长度与首行指纹（umdmark 存成板上的标记文件）；步后 umdlogs 按它只回这一步启动的
  # 进程写的部分（见 board-agent.ps1 的 umdlogs），压缩成一行，不再逐份整文件取回。
  $off = Get-BoardKlen $Backend
  if ($wantUmd) { $null = Invoke-BoardAgent $Backend 'umdmark' @('-Name', $name, '-Prefix', 'd3d12umd') }
  if ($drvStreams.Count) { $null = Invoke-BoardAgent $Backend 'drvlogs' @('-Mode', 'mark', '-Name', $name, '-Streams', ($drvStreams -join ',')) 60 }
  $limit = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 120 }
  $outFile = Join-Path $Dir "$($Inst.Name).txt"
  # 后端支持板端增量采集（SupportsKlogCap）且本步声明 KernelLog 时，在 run-step / task-start 运行期间
  # 按偏移增量采集内核日志到 kcap-<name>（并即时筛除无用 D 级行），避免长步骤多次轮转覆盖早期段。
  $useKlogCap = [bool]$st['KernelLog'] -and $Backend.ContainsKey('SupportsKlogCap') -and [bool]$Backend.SupportsKlogCap
  $klogCapName = if ($useKlogCap) { "kcap-$name" } else { '' }
  $klogCapArgs = @()
  if ($useKlogCap) {
    $capKeep = Get-BoardKlogKeep $Spec "$($Inst.Name)" "$($Inst.Step.Name)" (Get-BoardInstBaseName $Inst)
    $klogCapArgs = @('-KlogCap', $klogCapName, '-Off', "$([long]$off.Len)")
    if ("$($off.Id)") { $klogCapArgs += @('-Id', "$($off.Id)") }
    if ($capKeep.Hex -and -not $Backend['NoKeepHex']) { $klogCapArgs += @('-KeepHex', "$($capKeep.Hex)") }
    if ($Backend.ContainsKey('KlogPollMs') -and [int]$Backend['KlogPollMs'] -gt 0) { $klogCapArgs += @('-KlogPollMs', "$([int]$Backend['KlogPollMs'])") }
  }
  if ($st.Session -ceq 'console') {
    $minutes = [Math]::Max(1, [int][Math]::Ceiling($limit / 60.0))
    # 先走常驻代理；代理不在（或这一步投不进去）时退回计划任务（每 0.5 s 轮询），并写一行原因。代理一侧这一步的时限
    # 同样在板上执行：到时用 Process.Kill($true) 结束这一步的整棵进程树，写一行 BG-TIMEOUT（不写 BG-END）。
    $viaAgent = $false
    $agent = Initialize-BoardAgent $Backend
    if ($agent.Ok) {
      $r = "$(Get-BoardValue (Invoke-BoardAgentStep $Backend $name $limit) 'LC-RUN ')"
      if ($r -like 'ok*') { $viaAgent = $true }
      else {
        $why = if ($r -like 'down*') { "$r".Substring(4).Trim() } elseif ($r -like 'timeout*') { "the step did not end within $($limit + 30) s ($r)" } else { "no answer from lc-agent-run.ps1 ($r)" }
        $script:BoardAgentState = @{ Ok = $false; Text = $why }
        [Console]::WriteLine("s1: agent not running ($why), fell back to a scheduled task")
      }
    } else {
      [Console]::WriteLine("s1: agent not running ($($agent.Text)), fell back to a scheduled task")
    }
    if ($viaAgent) {
      $klogCapName = ''
      Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
      & $Backend.Get "$script:BoardWorkFwd/out-$name.txt" $outFile
      $tail = if (Test-Path -LiteralPath $outFile) { @(Get-Content -LiteralPath $outFile -Tail 3) } else { @() }
      if (-not (@($tail) -match '^BG-END')) {
        & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "no BG-END line within $limit s (last line: $(@($tail) | Where-Object { $_ } | Select-Object -Last 1)); the output file is kept as it is")
      }
    } else {
      # 时限一并交给板上：计划任务的包装脚本经 run-step 起这一步，到时在板上一侧结束整棵进程树并写一行 STEP-TIMEOUT。
      $tsArgs = @('-Name', $name, '-Minutes', "$minutes", '-TimeoutSec', "$limit") + $klogCapArgs
      $started = Get-BoardValue (Invoke-BoardAgent $Backend 'task-start' $tsArgs 90) 'TASK '
      if ($started -ne 'started') { & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the console-session task was not started ($started): a user must be logged on at the console"); return $off }
      $taskWait = Wait-BoardScheduledTask -Backend $Backend -Name $name -LimitSec $limit -PollMs 500
      $done = [bool]$taskWait.Done
      $poll = "$($taskWait.Poll)"
      Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
      & $Backend.Get "$script:BoardWorkFwd/out-$name.txt" $outFile
      $body = @(if (Test-Path -LiteralPath $outFile) { [IO.File]::ReadAllLines($outFile) })
      $stepPid = Get-BoardStepPid $body
      # STEP-START 只给电脑一侧取进程号，不是这一步的输出：证据里去掉，与走代理时的证据相同。
      if ($stepPid) { Save-BoardLines $outFile @($body | Where-Object { "$_" -notmatch '^STEP-START pid=\d+$' }) }
      $timedOut = @($body | Where-Object { "$_" -match '^STEP-TIMEOUT ' }) | Select-Object -First 1
      # 没有末行、也没有 STEP-TIMEOUT 时这一步还在跑：按首行记下的进程号结束板上这一棵树（会话 1 的步骤同样按进程树结束）。
      $stop = $null
      if (-not $done -and -not $timedOut) { $stop = Stop-BoardStepTree -Backend $Backend -StepPid $stepPid -File "$Dir\$($Inst.Name)-stepkill.txt" }
      $null = Invoke-BoardAgent $Backend 'task-clean' @('-Name', $name)
      $wedged = if ($timedOut) { Test-BoardWedgedLeft -Lines $body -Where "$pre.$($Inst.Name)" } else { '' }
      if ($wedged) {
        & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the step ran past the limit of $limit s and processes of its tree did not exit after they were terminated ($timedOut): the board is wedged, the later steps and slices of this run do not run and the board is rebooted after it")
      } elseif ($timedOut) {
        if ("$timedOut" -match 'ended=no') {
          $script:BoardStopGroup = $true
          & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the step ran past the limit of $limit s and the board could not end its process tree ($timedOut): the processes on the board may still be running; the later steps of this group did not run")
        } else {
          & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the step ran past the limit of $limit s and did not finish; the board ended its process tree ($timedOut)")
        }
      } elseif (-not $done) {
        $script:BoardStopGroup = -not $stop.Ok
        & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "$(if ($stop.Ok) { "no BG-END line within $limit s (last poll: $poll); the step is incomplete and its process tree on the board was ended ($($stop.Text))" } else { "no BG-END line within $limit s (last poll: $poll) and its process tree could not be ended ($($stop.Text)): the processes on the board may still be running; the later steps of this group did not run" })")
      }
    }
  } else {
    # 板上自己执行时限（run-step 带上时限），电脑一侧的 ssh 时限是板上时限加 60 秒，只作兜底。
    # 一次性标记走环境变量（Invoke-BoardAgent 的 -Env，变量名 BOARD_STEP_NONCE）：板端老的 run-step 不认识它就不核对
    # （不会像多一个参数那样报"找不到接受该参数名的参数"），命令文本也保持原样（单测按文本比对这一条命令）。
    $rsArgs = @('-Name', $name, '-TimeoutSec', "$limit") + $klogCapArgs
    $lines = Invoke-BoardAgent $Backend 'run-step' $rsArgs ($limit + 60) -Env @{ BOARD_STEP_NONCE = $nonce }
    # STEP-START 只给电脑一侧取进程号（step-kill 用），不是这一步的输出：证据里去掉，与合成一次调用时的证据相同。
    # 主机侧再滤一遍 $script:BoardNoise（ssh/PSRP 的 clean 已滤过，别的后端可能没滤）；滤完一行不剩时写一行诊断，
    # 绝不静默落盘 0 字节（blender 四次 0 字节 INVALID 的兜底）：raw 是代理返回的总行数，noise 是滤掉的杂讯行数，
    # sample 是代理返回的第一行原文（截短）。
    $rawStep = @($lines)
    $noiseRx = $script:BoardNoise
    $noiseCount = @($rawStep | Where-Object { $noiseRx.IsMatch("$_") }).Count
    $stepLines = @($rawStep | Where-Object { "$_" -notmatch '^STEP-START pid=\d+$' -and -not $noiseRx.IsMatch("$_") })
    if ($stepLines.Count -eq 0) {
      $sample = if ($rawStep.Count) { Format-BoardClip "$($rawStep[0])" 160 } else { '' }
      $stepLines = @("STEP-EMPTY-HOST raw=$($rawStep.Count) noise=$noiseCount sample=$sample")
    }
    Save-BoardLines $outFile $stepLines
    $timedOut = @($lines | Where-Object { "$_" -match '^STEP-TIMEOUT ' }) | Select-Object -First 1
    $wedged = if ($timedOut) { Test-BoardWedgedLeft -Lines $lines -Where "$pre.$($Inst.Name)" } else { '' }
    if ($wedged) {
      & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the step ran past the limit of $limit s and processes of its tree did not exit after they were terminated ($timedOut): the board is wedged, the later steps and slices of this run do not run and the board is rebooted after it")
    } elseif ($timedOut) {
      if ("$timedOut" -match 'ended=no') {
        $script:BoardStopGroup = $true
        & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the step ran past the limit of $limit s and the board could not end its process tree ($timedOut): the processes on the board may still be running; the later steps of this group did not run")
      } else {
        & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the step ran past the limit of $limit s and did not finish; the board ended its process tree ($timedOut)")
      }
    } elseif ($agentErr = Get-BoardAgentStepError $lines) {
      # 这一步没有运行：不留证据文件，读它的判据判 INVALID（文件不存在），代理那一行写在 run 行里
      Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
      & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the board agent did not run the step: $agentErr")
    } elseif ($lines -match '^SSH-TIMEOUT') {
      # 开发板没有响应：另开一次 ssh 按记下的进程号结束这一步的进程树，清理不了时这一组的后续步骤不再运行。
      $stop = Stop-BoardStepTree -Backend $Backend -StepPid (Get-BoardStepPid $lines) -File "$Dir\$($Inst.Name)-stepkill.txt"
      $script:BoardStopGroup = -not $stop.Ok
      & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "$(if ($stop.Ok) { "the step did not return within $($limit + 60) s over ssh (the board-side limit is $limit s): the step is incomplete and its process tree on the board was ended ($($stop.Text))" } else { "the step did not return within $($limit + 60) s over ssh and its process tree could not be ended ($($stop.Text)): the processes on the board may still be running; the later steps of this group did not run" })")
    } elseif ($lines -match '^SSH-FAIL ') {
      # ssh 以 255 退出、一字未出：板上代理没有回答（连不上、认证失败或连接被丢弃）。不留证据文件，读它的判据判 INVALID，
      # 与代理没有运行这一步同一处理；空输出不当作这一步的读数。
      Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
      & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).run" "the board agent gave no answer over ssh ($(Get-BoardSshLost $lines)): the step may not have run and its output, if any, is lost")
    }
  }
  if ($wantUmd) {
    $rawUmd = @(Invoke-BoardAgent $Backend 'umdlogs' @('-Name', $name, '-Prefix', 'd3d12umd') 300)
    $null = Save-BoardUmdFromRaw -Raw $rawUmd -Dir $Dir -InstName "$($Inst.Name)" -InvalidId "$pre.$($Inst.Name).umd12" -Say $Say
  }
  if ($drvStreams.Count) {
    $drvRes = Invoke-BoardDrvStreamFetch -Backend $Backend -MarkName $name -Streams $drvStreams -Dir $Dir -InstName "$($Inst.Name)"
    if (-not $drvRes.Done) {
      $firstDrv = @($drvRes.Raw | Where-Object { "$_".Trim() } | Select-Object -First 1) -join ''
      & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).drvlogs" "driver log stream(s) $($drvStreams -join ',') could not be read: no DRVLOGS fetch done line (first line: '$(Format-BoardClip $firstDrv 160)')")
    }
  }
  if ($st['KernelLog']) { Save-BoardKlogForStep -Backend $Backend -Spec $Spec -Inst $Inst -Mark $off -File (Join-Path $Dir "$($Inst.Name)-klog.txt") -KlogCap $klogCapName }
  $off
}

# 后台启动一个程序步骤（Background = $true）：经 board-agent.ps1 bg-start 启动后立即返回句柄，供后续 Action = 'join'
# 或切片异常结束时的 finally 回收输出与结束进程树。启动失败或缺少上传文件时记 INVALID 并返回 $null。
function Invoke-BoardBgStart {
  param([hashtable]$Backend, [hashtable]$Spec, [object]$Inst, [hashtable]$Facts, [string]$Dir, [string]$ProbeRoot, [scriptblock]$Say,
    [hashtable]$Caps = @{})
  $st = $Inst.Step
  $pre = Get-BoardPrefix $Spec
  $vars = Get-BoardStepVars $Facts $Inst $Caps
  $name = "$($Spec.Tag).$($Inst.Name)"
  if ($st['Upload']) {
    $rel = "$($st.Upload)".Replace('{arch}', (Get-BoardInstArch $Inst))
    $why = Copy-BoardUploadFromPackage $Backend $Facts $rel
    if ($why) { & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).upload" $why); return $null }
  }
  $wantUmd = Test-BoardWantsUmd $Spec $Inst
  $stepDef = $st
  if ($wantUmd -and -not ($st['Env'] -and $st.Env.Contains('RK_D3D12_VERBOSE'))) {
    $env1 = @{ RK_D3D12_VERBOSE = '1' }
    if ($st['Env']) { foreach ($k in $st.Env.Keys) { $env1[$k] = $st.Env[$k] } }
    $stepDef = $st.Clone()
    $stepDef['Env'] = $env1
  }
  $stepFile = Join-Path $Dir "step-$($Inst.Name).ps1"
  Save-BoardLines $stepFile (New-BoardStepScript $stepDef $vars)
  & $Backend.Put $stepFile "$script:BoardWorkFwd/step-$name.ps1"
  $off = Get-BoardKlen $Backend
  if ($wantUmd) { $null = Invoke-BoardAgent $Backend 'umdmark' @('-Name', $name, '-Prefix', 'd3d12umd') }
  $drvStreams = @(Get-BoardStepDrvStreams $Spec $Inst)
  if ($drvStreams.Count) { $null = Invoke-BoardAgent $Backend 'drvlogs' @('-Mode', 'mark', '-Name', $name, '-Streams', ($drvStreams -join ',')) 60 }
  $limit = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 120 }
  $ceil = [Math]::Max(30, $limit) + 300
  $raw = @()
  if ($st.Session -ceq 'console') {
    $viaAgent = $false
    $agent = Initialize-BoardAgent $Backend
    if ($agent.Ok) {
      $launchName = "bglaunch-$name"
      $launchFile = Join-Path $Dir "step-bglaunch-$($Inst.Name).ps1"
      Save-BoardLines $launchFile @(
        "`$ErrorActionPreference = 'Continue'"
        "& pwsh -NoProfile -File '$script:BoardWork\board-agent.ps1' bg-start -Name '$name' -TimeoutSec $ceil 2>&1 | ForEach-Object { `"`$_`" }"
        "`"exit=`$LASTEXITCODE`""
      )
      & $Backend.Put $launchFile "$script:BoardWorkFwd/step-$launchName.ps1"
      $r = "$(Get-BoardValue (Invoke-BoardAgentStep $Backend $launchName 30) 'LC-RUN ')"
      if ($r -like 'ok*') {
        $launchOut = Join-Path $Dir "bglaunch-$($Inst.Name).txt"
        Remove-Item -LiteralPath $launchOut -Force -ErrorAction SilentlyContinue
        & $Backend.Get "$script:BoardWorkFwd/out-$launchName.txt" $launchOut
        if (Test-Path -LiteralPath $launchOut -PathType Leaf) {
          $raw = @([IO.File]::ReadAllLines($launchOut))
          if (@($raw | Where-Object { "$_" -match '^BG-STARTED ' }).Count) { $viaAgent = $true }
          # 代理明确答了"包装脚本没起来"（ERROR bg-start: the wrapper did not start within <n> s）时不再经直接调用重试：
          # 再等一次同样的限时换同一个答案，只多花 20 秒。
          elseif (@($raw | Where-Object { "$_" -match '^ERROR bg-start: the wrapper did not start within ' }).Count) { $viaAgent = $true }
        }
      }
    }
    if (-not $viaAgent) {
      $raw = @(Invoke-BoardAgent $Backend 'bg-start' @('-Name', $name, '-TimeoutSec', "$ceil", '-Console') 60)
    }
  } else {
    $raw = @(Invoke-BoardAgent $Backend 'bg-start' @('-Name', $name, '-TimeoutSec', "$ceil") 60)
  }
  $startedLine = @($raw | Where-Object { "$_" -match '^BG-STARTED\s+' }) | Select-Object -Last 1
  if (-not $startedLine) {
    # 板上代理先等包装脚本写出自己的进程号（缺省 10 秒、最多两次），两次都没写出来时答一行
    # `ERROR bg-start: the wrapper did not start within <n> s`（后台步骤停在启动阶段时，上一版只答 wrap=0，
    # 这一步拖到 join 的 60 秒才判前提不满足）。这一行原样作为判 INVALID 的原因。
    $wrapErr = @($raw | Where-Object { "$_" -match '^ERROR bg-start: the wrapper did not start within ' }) | Select-Object -Last 1
    $why = if ($wrapErr) { "$wrapErr" } else { @($raw | Where-Object { "$_".Trim() } | Select-Object -First 1) -join '' }
    & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).bg-start" "background step '$($Inst.Name)' did not start on the board: $(Format-BoardClip $why 200)")
    return $null
  }
  $bgPid = if ("$startedLine" -match 'pid=(\d+)') { [int]$Matches[1] } else { 0 }
  $wrapPid = if ("$startedLine" -match 'wrap=(\d+)') { [int]$Matches[1] } else { 0 }
  if ($bgPid -le 0 -and $wrapPid -le 0) {
    # 答了 BG-STARTED 却两个进程号都没有：包装脚本没起来（旧版板上代理不查这一项）。直接判，不拖到 join 的超时。
    & $Say (New-BoardLine 'INVALID' "$pre.$($Inst.Name).bg-start" "background step '$($Inst.Name)' reported no process on the board ($startedLine): the wrapper did not start")
    return $null
  }
  & $Say (New-BoardLine 'INFO' "$pre.$($Inst.Name).bg-start" "started in background (pid=$bgPid, wrap=$wrapPid, session=$($st.Session))")
  [pscustomobject]@{
    Name       = $name
    Inst       = $Inst
    Off        = $off
    WantUmd    = $wantUmd
    DrvStreams = $drvStreams
    Pid        = $bgPid
    WrapPid    = $wrapPid
    Dir        = $Dir
  }
}

# 回收一个后台步骤（正常 join 等待、Kill=$true 主动结束、或异常路径 finally 强杀）：取回全部已有输出写进 <后台步>.txt，
# 并按声明取用户态驱动日志与内核日志。结束不了进程树（ended=no）时置 $script:BoardStopGroup 停止同组后续步。
function Invoke-BoardBgReap {
  param(
    [hashtable]$Backend,
    [hashtable]$Spec,
    [Parameter(Mandatory)]$Bg,
    [scriptblock]$Say,
    [string]$JoinInstName = '',
    [int]$TimeoutSec = 60,
    [switch]$ForceStop,
    [string]$Why = ''
  )
  $st = $Bg.Inst.Step
  $pre = Get-BoardPrefix $Spec
  $outFile = Join-Path $Bg.Dir "$($Bg.Inst.Name).txt"
  $raw = @()
  $sshTimedOut = $false
  $sshLost = ''
  if ($ForceStop) {
    $raw = @(Invoke-BoardAgent $Backend 'bg-stop' @('-Name', $Bg.Name) 60)
  } else {
    $raw = @(Invoke-BoardAgent $Backend 'bg-wait' @('-Name', $Bg.Name, '-TimeoutSec', "$TimeoutSec") ($TimeoutSec + 60))
    # ssh 到时或一字未出（SSH-FAIL）都是没等到回答：照样发 bg-stop 收输出、结束进程树。判定行写明是哪一种。
    if ($sshLost = Get-BoardSshLost $raw) {
      $sshTimedOut = $true
      $raw = @(Invoke-BoardAgent $Backend 'bg-stop' @('-Name', $Bg.Name) 60)
    }
  }
  $statusLine = ''
  $statusIdx = -1
  for ($idx = $raw.Count - 1; $idx -ge 0; $idx--) {
    if ("$($raw[$idx])" -match '^BG-(DONE|TIMEOUT|STOPPED)\s+') {
      $statusLine = "$($raw[$idx])"
      $statusIdx = $idx
      break
    }
  }
  $body = @(if ($statusIdx -gt 0) { $raw[0..($statusIdx - 1)] } elseif ($statusIdx -eq 0) { @() } else { $raw })
  # 没有状态行、回答是 ssh 没连上的那一行时，这一步的输出没有取回：不留证据文件（读它的判据判 INVALID），
  # 不把 SSH-FAIL / SSH-TIMEOUT 当作程序的输出。
  if (-not $statusLine -and (Get-BoardSshLost $raw)) {
    $body = @()
    Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
  } else {
    Save-BoardLines $outFile ([string[]]$body)
  }
  if ($Bg.WantUmd) {
    try {
      $umdDir = Join-Path $Bg.Dir "$($Bg.Inst.Name)-umd12-logs"
      New-Item -ItemType Directory -Force $umdDir | Out-Null
      $umd = [Collections.Generic.List[string]]::new()
      $cut = [Collections.Generic.List[string]]::new()
      $leaf = ''
      $umdDone = $false
      $uRaw = @(Invoke-BoardAgent $Backend 'umdlogs' @('-Name', $Bg.Name, '-Prefix', 'd3d12umd') 300)
      foreach ($l in $uRaw) {
        if ("$l" -match '^UMDTAIL (\S+) (from=\d+ length=\d+.*)$') { $leaf = $Matches[1]; $cut.Add("$leaf $($Matches[2])"); continue }
        if ("$l" -match '^UMDTAIL-GZ (\S+)$' -and $leaf) {
          $bytes = Expand-BoardGzBase64 $Matches[1]
          if ($null -eq $bytes) { $cut.Add("${leaf}: the UMDTAIL-GZ line does not decode"); $leaf = ''; continue }
          $f = Join-Path $umdDir $leaf
          [IO.File]::WriteAllBytes($f, $bytes)
          $umd.AddRange([string[]](Read-BoardLogTail $f 0))
          $leaf = ''
          continue
        }
        if ("$l" -match '^UMDLOGS done ') { $umdDone = $true }
        if ("$l" -match '^UMDSKIP |^UMDLOGS ') { $cut.Add("$l") }
      }
      Save-BoardLines (Join-Path $umdDir 'cut.txt') $cut.ToArray()
      Save-BoardLines (Join-Path $Bg.Dir "$($Bg.Inst.Name)-umd12.txt") $umd.ToArray()
      if (-not $umdDone) {
        & $Say (New-BoardLine 'INVALID' "$pre.$($Bg.Inst.Name).umd12" "the user-mode driver logs of background step '$($Bg.Inst.Name)' could not be read: no UMDLOGS done line")
      }
    } catch {
      & $Say (New-BoardLine 'INVALID' "$pre.$($Bg.Inst.Name).umd12" "the user-mode driver logs of background step '$($Bg.Inst.Name)' failed: $($_.Exception.Message)")
    }
  }
  if ($Bg.PSObject.Properties['DrvStreams'] -and @($Bg.DrvStreams).Count) {
    try {
      $drvRes = Invoke-BoardDrvStreamFetch -Backend $Backend -MarkName $Bg.Name -Streams @($Bg.DrvStreams) -Dir $Bg.Dir -InstName "$($Bg.Inst.Name)"
      if (-not $drvRes.Done) {
        & $Say (New-BoardLine 'INVALID' "$pre.$($Bg.Inst.Name).drvlogs" "driver log stream(s) $(@($Bg.DrvStreams) -join ',') of background step '$($Bg.Inst.Name)' could not be read: no DRVLOGS fetch done line")
      }
    } catch {
      & $Say (New-BoardLine 'INVALID' "$pre.$($Bg.Inst.Name).drvlogs" "driver log stream(s) of background step '$($Bg.Inst.Name)' failed: $($_.Exception.Message)")
    }
  }
  if ($st['KernelLog']) {
    try {
      Save-BoardKlogForStep -Backend $Backend -Spec $Spec -Inst $Bg.Inst -Mark $Bg.Off -File (Join-Path $Bg.Dir "$($Bg.Inst.Name)-klog.txt")
    } catch {
      & $Say (New-BoardLine 'INVALID' "$pre.$($Bg.Inst.Name).klog" "the kernel log of background step '$($Bg.Inst.Name)' could not be read: $($_.Exception.Message)")
    }
  }
  $stateKind = 'unknown'
  $exitVal = ''
  $killedVal = '0'
  $ended = $false
  $alreadyVal = 'no'
  if ($statusLine -match '^BG-DONE\s+.*exit=(\S+)') {
    $stateKind = 'done'; $exitVal = $Matches[1]; $ended = $true
  } elseif ($statusLine -match '^BG-TIMEOUT\s+') {
    $stateKind = 'timeout'
    $killedVal = if ($statusLine -match 'killed=(\d+)') { $Matches[1] } else { '0' }
    $ended = ($statusLine -match 'ended=yes')
  } elseif ($statusLine -match '^BG-STOPPED\s+') {
    $stateKind = if ($sshTimedOut) { 'timeout' } else { 'stopped' }
    $alreadyVal = if ($statusLine -match 'already=(yes|no)') { $Matches[1] } else { 'no' }
    $exitVal = if ($statusLine -match 'exit=(\S+)') { $Matches[1] } else { 'killed' }
    $killedVal = if ($statusLine -match 'killed=(\d+)') { $Matches[1] } else { '0' }
    $ended = ($statusLine -match 'ended=yes')
  }
  if ($JoinInstName) {
    Save-BoardLines (Join-Path $Bg.Dir "$JoinInstName.txt") @(
      "BG-JOIN target=$($Bg.Inst.Name) state=$stateKind exit=$(if ($exitVal) { $exitVal } else { '-' }) killed=$killedVal ended=$(if ($ended) { 'yes' } else { 'no' }) lines=$($body.Count)"
    )
  }
  if (-not $JoinInstName) {
    # finally 路径强制清理未 join 的后台步骤
    $whyText = if ($Why) { "$Why; " } else { '' }
    if ($ended) {
      & $Say (New-BoardLine 'INFO' "$pre.$($Bg.Inst.Name).bg-cleanup" "background step '$($Bg.Inst.Name)' stopped during cleanup (${whyText}already=$alreadyVal, exit=$exitVal, killed=$killedVal, ended=yes, retrieved $($body.Count) line(s))")
    } else {
      $script:BoardStopGroup = $true
      $firstRaw = @($raw | Where-Object { "$_".Trim() } | Select-Object -First 1) -join ''
      & $Say (New-BoardLine 'INVALID' "$pre.$($Bg.Inst.Name).bg-cleanup" "background step '$($Bg.Inst.Name)' could not be ended during cleanup (${whyText}status='$(if ($statusLine) { $statusLine } else { Format-BoardClip $firstRaw 120 })', retrieved $($body.Count) line(s)): processes on the board may still be running")
    }
    return
  }
  $jid = "$pre.$JoinInstName.join"
  if ($ForceStop) {
    if ($ended) {
      & $Say (New-BoardLine 'INFO' $jid "background step '$($Bg.Inst.Name)' stopped as requested (already=$alreadyVal, exit=$exitVal, killed=$killedVal, ended=yes, retrieved $($body.Count) line(s))")
    } else {
      $script:BoardStopGroup = $true
      & $Say (New-BoardLine 'INVALID' $jid "background step '$($Bg.Inst.Name)' could not be ended ($statusLine, retrieved $($body.Count) line(s)): the later steps of this group did not run")
    }
    return
  }
  if ($stateKind -ceq 'done') {
    & $Say (New-BoardLine 'INFO' $jid "background step '$($Bg.Inst.Name)' finished (exit=$exitVal, $($body.Count) line(s))")
  } elseif ($stateKind -ceq 'timeout') {
    $via = if ($sshTimedOut) { "over ssh ($sshLost) and bg-stop ran" } else { "within $TimeoutSec s" }
    if (-not $ended) {
      $script:BoardStopGroup = $true
      & $Say (New-BoardLine 'INVALID' $jid "background step '$($Bg.Inst.Name)' did not exit $via and its process tree could not be ended ($statusLine, retrieved $($body.Count) line(s)): the later steps of this group did not run")
    } else {
      & $Say (New-BoardLine 'INVALID' $jid "background step '$($Bg.Inst.Name)' did not exit $via; its process tree was killed (killed=$killedVal, ended=yes) and $($body.Count) line(s) of output were collected")
    }
  } else {
    $script:BoardStopGroup = $true
    $firstRaw = @($raw | Where-Object { "$_".Trim() } | Select-Object -First 1) -join ''
    & $Say (New-BoardLine 'INVALID' $jid "background step '$($Bg.Inst.Name)' join returned unexpected answer '$(Format-BoardClip $firstRaw 140)' (retrieved $($body.Count) line(s))")
  }
}

# 重复运行一个程序步骤直到它的输出匹配（步骤键 WaitFor）。返回运行前的内核日志标记。
# 用时记在 <实例名>-wait.txt：WAIT <实例名> ms=<毫秒> attempt=<次> matched=yes|no，判定层从那里取 {<步骤名>.ms}。
# 等到写一行 PASS（第几次、多少毫秒）；等不到写一行 FAIL 与最后一次输出的第一行，后面的步骤照常。
function Invoke-BoardWaitStep {
  param([hashtable]$Backend, [hashtable]$Spec, [object]$Inst, [hashtable]$Facts, [string]$Dir, [string]$ProbeRoot, [scriptblock]$Say,
    [hashtable]$Caps = @{})
  $pre = Get-BoardPrefix $Spec
  $wf = $Inst.Step.WaitFor
  $limit = if ($wf['TimeoutSec']) { [int]$wf.TimeoutSec } else { 60 }
  $interval = if ($wf['IntervalSec']) { [int]$wf.IntervalSec } else { 2 }
  $rx = [regex]::new("$($wf.Pattern)")
  $outFile = Join-Path $Dir "$($Inst.Name).txt"
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $attempt = 0
  $ok = $false
  $last = ''
  $off = $null
  while ($true) {
    $attempt++
    $off = Invoke-BoardRunStep -Backend $Backend -Spec $Spec -Inst $Inst -Facts $Facts -Dir $Dir -ProbeRoot $ProbeRoot -Say $Say -Caps $Caps
    $last = ''
    if (Test-Path -LiteralPath $outFile -PathType Leaf) {
      foreach ($l in [IO.File]::ReadAllLines($outFile)) {
        if (-not $last -and "$l".Trim()) { $last = "$l" }
        if ($rx.IsMatch("$l")) { $ok = $true; break }
      }
    }
    if ($ok) { break }
    if ($sw.Elapsed.TotalSeconds -ge $limit) { break }
    & $Backend.Sleep $interval
  }
  $ms = [int]$sw.Elapsed.TotalMilliseconds
  Save-BoardLines (Join-Path $Dir "$($Inst.Name)-wait.txt") @(
    "WAIT $($Inst.Name) ms=$ms attempt=$attempt matched=$(if ($ok) { 'yes' } else { 'no' }) pattern=$($wf.Pattern)")
  if ($ok) {
    $Caps["$($Inst.Name).ms"] = "$ms"
    & $Say (New-BoardLine 'PASS' "$pre.$($Inst.Name).wait" "the output matched /$($wf.Pattern)/ after $ms ms in attempt $attempt (budget $limit s)")
  } else {
    & $Say (New-BoardLine 'FAIL' "$pre.$($Inst.Name).wait" "no line matching /$($wf.Pattern)/ in $attempt attempt(s) within $limit s; last output: $(Format-BoardClip $last)")
  }
  $off
}

# 一段维护者在场的操作窗口（动作 'window'）：按 Seconds 到时结束，或 UntilPattern 一出现就结束（只写 UntilPattern 时
# 最多等 120 秒）。缺省只采集 GPU 内核日志（<实例名>-klog.txt）；写 Stream/Streams 指定驱动日志流（hdmirx/hdmirxaud/usbc/idd/d3d12umd/d3d10umd）
# 时经 drvlogs mark/fetch 轮询采集并写 <实例名>-<流>.txt，UntilPattern 在全部采集流上匹配。
# 取日志的次数有上限（$script:BoardWindowMaxPolls），后端不真等时（自测的假开发板）也不会空转。
function Invoke-BoardWindowStep {
  param([hashtable]$Backend, [hashtable]$Spec, [object]$Inst, [string]$Dir, [scriptblock]$Say)
  $pre = Get-BoardPrefix $Spec
  $st = $Inst.Step
  $until = "$($st['UntilPattern'])"
  $secs = if ($st['Seconds']) { [int]$st.Seconds } elseif ($until) { 120 } else { 0 }
  $streams = @(Get-BoardWindowStreams $st)
  $defaultKlogOnly = ($streams.Count -eq 1 -and $streams[0] -ceq 'klog')
  $wantKlog = $streams -ccontains 'klog'
  $extraStreams = @($streams | Where-Object { $_ -cne 'klog' })
  $markName = "$($Spec.Tag).$($Inst.Name)"
  $off = if ($wantKlog) { Get-BoardKlen $Backend } else { $null }
  if ($extraStreams.Count) {
    $null = Invoke-BoardAgent $Backend 'drvlogs' @('-Mode', 'mark', '-Name', $markName, '-Streams', ($extraStreams -join ',')) 60
  }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $ended = "the budget of $secs s"
  $klogLines = @()
  $drvMap = [ordered]@{}
  foreach ($es in $extraStreams) { $drvMap[$es] = @() }
  $polls = 0
  while ($true) {
    $hitUntil = $false
    if ($wantKlog) {
      $klogLines = @(Invoke-BoardAgent $Backend 'kread' (Get-BoardKlogArgs $off) 300)
      if ($until -and @($klogLines | Where-Object { $_ -match $until }).Count) { $hitUntil = $true }
    }
    if ($extraStreams.Count) {
      $drvRes = Invoke-BoardDrvStreamFetch -Backend $Backend -MarkName $markName -Streams $extraStreams
      foreach ($es in $extraStreams) {
        $drvMap[$es] = @($drvRes.LinesByStream[$es])
        if (-not $hitUntil -and $until -and @($drvMap[$es] | Where-Object { $_ -match $until }).Count) { $hitUntil = $true }
      }
    }
    if ($hitUntil) { $ended = "the pattern /$until/"; break }
    if ($sw.Elapsed.TotalSeconds -ge $secs) { break }
    if ($polls -ge $script:BoardWindowMaxPolls) { $ended = "the cap of $($script:BoardWindowMaxPolls) reads (was $($st.Seconds) s or /$until/)"; break }
    $polls++
    & $Backend.Sleep $script:BoardWindowPoll
    Start-Sleep -Milliseconds 100
  }
  if ($wantKlog) { Save-BoardLines (Join-Path $Dir "$($Inst.Name)-klog.txt") ([string[]]$klogLines) }
  foreach ($es in $extraStreams) {
    Save-BoardLines (Join-Path $Dir "$($Inst.Name)-$es.txt") ([string[]]$drvMap[$es])
  }
  $took = [Math]::Round($sw.Elapsed.TotalSeconds, 1)
  if ($defaultKlogOnly) {
    & $Say (New-BoardLine 'INFO' "$pre.$($Inst.Name).window" "the window ran $took s (ended by $ended); $($klogLines.Count) kernel log line(s) collected; the maintainer could: $($st.Prompt)")
  } else {
    $parts = [Collections.Generic.List[string]]::new()
    if ($wantKlog) { $parts.Add("$($klogLines.Count) kernel log line(s)") }
    foreach ($es in $extraStreams) { $parts.Add("$(@($drvMap[$es]).Count) $es log line(s)") }
    & $Say (New-BoardLine 'INFO' "$pre.$($Inst.Name).window" "the window ran $took s (ended by $ended); $($parts -join ', ') collected; the maintainer could: $($st.Prompt)")
  }
}

# 从下标 Start 起可以并成一次调用的步骤（相邻、同会话、互不相干）：动作是 run、没有 AfterMatch、无额外驱动流，
# 允许带内核日志（KernelLog）与用户态驱动日志（umd12）。服务会话相邻步骤归为一批走 board-agent.ps1 run-steps，
# 控制台会话相邻步骤归为一批走 lc-agent-run.ps1 -Action batch；会话切换、非 run、Capture/WaitFor/SkipIf/Repeat/
# Background/Finally、AfterMatch、紧邻 AfterMatch 之前一步均断开。
function Get-BoardRunBatch {
  param([object[]]$Insts, [int]$Start, [hashtable]$Spec)
  $out = [Collections.Generic.List[object]]::new()
  $wantSess = ''
  for ($i = $Start; $i -lt $Insts.Count; $i++) {
    $st = $Insts[$i].Step
    $act = if ($st['Action']) { "$($st.Action)" } else { 'run' }
    if ($act -cne 'run') { break }
    if ($st['Capture'] -or $st['WaitFor'] -or $st['SkipIf'] -or $st['Repeat'] -or $st['Background'] -or $st['Finally']) { break }
    if ($st['AfterMatch']) { break }
    if (@(Get-BoardStepDrvStreams $Spec $Insts[$i]).Count -gt 0) { break }
    if ($i + 1 -lt $Insts.Count -and $Insts[$i + 1].Step['AfterMatch']) { break }
    $sess = if ($st['Session'] -ceq 'console') { 'console' } else { 'service' }
    if (-not $wantSess) { $wantSess = $sess }
    elseif ($sess -cne $wantSess) { break }
    $out.Add($Insts[$i])
  }
  # 返回列表本身：调用方用 @(…) 取，空列表与一步时不带多余的包装
  $out.ToArray()
}

# 一批步骤的输出拆回每一步：以 "CRIT-STEP <名> exit=<退出码|timeout> ms=<毫秒>" 分界（board-agent.ps1 的 run-steps 写），
# 同并识别每步前附的 CRIT-KJUDGE / CRIT-KLOG-GZ / CRIT-UMD-GZ 日志回传行。
# 返回 名 → @{ Lines; Code; Kjudge; KlogGz; UmdGz }；没有到达的步骤不在其中。
function ConvertFrom-BoardStepBatch {
  param([string[]]$Lines, [string[]]$Names)
  $out = [ordered]@{}
  $i = 0
  $buf = [Collections.Generic.List[string]]::new()
  $kj = ''
  $kgz = ''
  $ugz = ''
  foreach ($l in $Lines) {
    if ("$l" -match '^CRIT-KJUDGE (\S+) (.+)$') {
      if ($i -lt $Names.Count -and $Matches[1] -ceq $Names[$i]) { $kj = $Matches[2] }
      continue
    }
    if ("$l" -match '^CRIT-KLOG-GZ (\S+) (\S+)$') {
      if ($i -lt $Names.Count -and $Matches[1] -ceq $Names[$i]) { $kgz = $Matches[2] }
      continue
    }
    if ("$l" -match '^CRIT-UMD-GZ (\S+) (\S+)$') {
      if ($i -lt $Names.Count -and $Matches[1] -ceq $Names[$i]) { $ugz = $Matches[2] }
      continue
    }
    if ("$l" -match '^CRIT-STEP (\S+) exit=(\S*) ms=(\d+)$') {
      if ($i -lt $Names.Count -and $Matches[1] -ceq $Names[$i]) {
        $out[$Matches[1]] = [pscustomobject]@{ Lines = @($buf.ToArray()); Code = $Matches[2]; Kjudge = $kj; KlogGz = $kgz; UmdGz = $ugz }
        $buf = [Collections.Generic.List[string]]::new()
        $kj = ''; $kgz = ''; $ugz = ''
        $i++
      }
      continue
    }
    if ($i -lt $Names.Count) { $buf.Add("$l") }
  }
  $out
}

# 一次调用运行相邻的服务会话步骤：脚本打成一个文件一次 Put（每段以 "#@CRIT-STEP <名>" 起头；带 KernelLog 或 umd12
# 时另写一行 "#@CRIT-META <JSON>"），经 board-agent.ps1 run-steps 一次完成执行与每步 kjudge/kread-gz/KlogCap/umdlogs
# 收集，再拆回各步的证据文件（<名>.txt、<名>-klog.txt、<名>-umd12.txt）。一步超时只记那一步 INVALID，后面的照常。
function Invoke-BoardRunSteps {
  param([hashtable]$Backend, [hashtable]$Spec, [object[]]$Insts, [hashtable]$Facts, [string]$Dir, [string]$ProbeRoot, [scriptblock]$Say,
    [hashtable]$Caps = @{})
  $pre = Get-BoardPrefix $Spec
  $bundle = [Collections.Generic.List[string]]::new()
  $names = [Collections.Generic.List[string]]::new()
  $limits = [Collections.Generic.List[string]]::new()
  $limitOf = @{}
  $instOf = @{}
  $keepOf = @{}
  $wantKlogOf = @{}
  $wantUmdOf = @{}
  $uploaded = @{}
  $needFaults = $false
  $supportsKjudge = ($Backend.ContainsKey('SupportsKjudge') -and [bool]$Backend.SupportsKjudge)
  $supportsKlogCap = ($Backend.ContainsKey('SupportsKlogCap') -and [bool]$Backend.SupportsKlogCap)

  foreach ($inst in $Insts) {
    $st = $inst.Step
    if ($st['Upload']) {
      $rel = "$($st.Upload)".Replace('{arch}', (Get-BoardInstArch $inst))
      # 包里没有要的程序：这一步不运行（与一步一调用时相同），同一批的其余步骤照常
      $why = Copy-BoardUploadFromPackage $Backend $Facts $rel $uploaded
      if ($why) { & $Say (New-BoardLine 'INVALID' "$pre.$($inst.Name).upload" $why); continue }
    }
    $wantUmd = Test-BoardWantsUmd $Spec $inst
    $wantKlog = ($st.ContainsKey('KernelLog') -and [bool]$st.KernelLog)
    $stepDef = $st
    if ($wantUmd -and -not ($st['Env'] -and $st.Env.Contains('RK_D3D12_VERBOSE'))) {
      $env1 = @{ RK_D3D12_VERBOSE = '1' }
      if ($st['Env']) { foreach ($k in $st.Env.Keys) { $env1[$k] = $st.Env[$k] } }
      $stepDef = $st.Clone()
      $stepDef['Env'] = $env1
    }
    $bundle.Add("#@CRIT-STEP $($inst.Name)")
    if ($wantKlog -or $wantUmd) {
      $keep = if ($wantKlog) { Get-BoardKlogKeep $Spec "$($inst.Name)" "$($inst.Step.Name)" (Get-BoardInstBaseName $inst) } else { $null }
      $keepOf[$inst.Name] = $keep
      $jspec = if ($wantKlog -and $supportsKjudge) { Get-BoardKjudgeSpec $Spec "$($inst.Name)" "$($inst.Step.Name)" (Get-BoardInstBaseName $inst) } else { $null }
      if ($null -ne $jspec -and [bool]$jspec['klog_clean']) { $needFaults = $true }
      $metaObj = [ordered]@{
        tag       = "$($Spec.Tag).$($inst.Name)"
        klog      = $wantKlog
        umd       = $wantUmd
        umdPrefix = 'd3d12umd'
      }
      if ($wantKlog) {
        if ($null -ne $keep -and "$($keep.Hex)" -and -not $Backend['NoKeepHex']) { $metaObj['keepHex'] = "$($keep.Hex)" }
        if ($null -ne $jspec) { $metaObj['kjudgeSpec'] = $jspec }
        if ($supportsKlogCap) {
          $metaObj['klogCap'] = $true
          if ($Backend.ContainsKey('KlogPollMs') -and [int]$Backend['KlogPollMs'] -gt 0) { $metaObj['klogPollMs'] = [int]$Backend['KlogPollMs'] }
        }
        $fltRemote = if ($Backend.ContainsKey('FaultsLib') -and "$($Backend['FaultsLib'])") { "$($Backend['FaultsLib'])" } else { "$script:BoardWork\kernel-faults.ps1" }
        $metaObj['faultsLib'] = $fltRemote
      }
      $bundle.Add('#@CRIT-META ' + ($metaObj | ConvertTo-Json -Depth 6 -Compress))
    }
    $bundle.AddRange([string[]](New-BoardStepScript $stepDef (Get-BoardStepVars $Facts $inst $Caps)))
    $names.Add($inst.Name)
    $instOf[$inst.Name] = $inst
    $wantKlogOf[$inst.Name] = $wantKlog
    $wantUmdOf[$inst.Name] = $wantUmd
    $limit = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 120 }
    $limits.Add("$($limit + 30)")
    $limitOf[$inst.Name] = $limit + 30
  }
  if (-not $names.Count) { return }
  if ($needFaults -and -not $Backend['FaultsUploaded']) {
    $fltLocal = Join-Path $script:BoardExecRoot 'tools\lib\kernel-faults.ps1'
    if (Test-Path -LiteralPath $fltLocal -PathType Leaf) {
      & $Backend.Put $fltLocal "$script:BoardWorkFwd/kernel-faults.ps1"
      $Backend['FaultsUploaded'] = $true
    }
  }
  $bundleName = "steps-$($names[0]).ps1"
  # 首行带一次性标记，run-steps 核对：板上留着的同名旧包（别的切片第一步同名、或上一次运行）对不上时，代理不运行、
  # 答一行 ERROR，下面按"一步都没有到"判 INVALID。Put 失败以前不报（板上旧包会被当成这一批），现在 Put 返回一行
  # ERROR put …：直接按上传失败判 INVALID，不白等一次板上的往返。
  $nonce = [guid]::NewGuid().ToString('N')
  $bundle.Insert(0, "#@CRIT-BUNDLE $nonce")
  $bundleFile = Join-Path $Dir $bundleName
  Save-BoardLines $bundleFile $bundle.ToArray()
  $putErr = & $Backend.Put $bundleFile "$script:BoardWorkFwd/$bundleName"
  if ($putErr) {
    & $Say (New-BoardLine 'INVALID' "$pre.$($names[0]).upload" "the bundle of $($names.Count) step(s) did not land on the board: $putErr")
    return
  }
  $total = 0
  foreach ($l in $limits) { $total += [int]$l }
  $raw = Invoke-BoardAgent $Backend 'run-steps' @('-Bundle', "$script:BoardWorkFwd/$bundleName", '-Nonce', $nonce, '-Names', ($names -join ','), '-Timeouts', ($limits -join ',')) ($total + 120)
  $got = ConvertFrom-BoardStepBatch $raw $names.ToArray()
  if (-not $got.Contains($names[0]) -and -not $script:BoardLost) {
    # 一步都没有到：板上的那一步没有执行（脚本不在、ssh 到时、board-agent.ps1 报错）。原文留作原因，后面各步的证据为空
    $why = @($raw | Where-Object { $_ -match '^SSH-(TIMEOUT|FAIL) |^ERROR ' }) | Select-Object -First 1
    & $Say (New-BoardLine 'INVALID' "$pre.$($names[0]).run" "the batch of $($names.Count) step(s) did not run: $(if ($why) { $why } else { (@($raw | Select-Object -First 1) -join '') })")
  }
  foreach ($n in $names) {
    $entry = if ($got.Contains($n)) { $got[$n] } else { $null }
    # exit=wedged 的步骤没有运行：板上那一行 STEP-SKIPPED 只是原因，不当这一步的输出（证据文件留空，判据读不到假内容）
    $lines = @(if ($null -ne $entry -and "$($entry.Code)" -cne 'wedged') { @($entry.Lines) } else { @() })
    Save-BoardLines (Join-Path $Dir "$n.txt") ([string[]]$lines)
    if ($null -ne $entry -and "$($entry.Code)" -ceq 'timeout') {
      $wedged = Test-BoardWedgedLeft -Lines $lines -Where "$pre.$n"
      if ($wedged) {
        & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "the step did not return within $($limitOf[$n]) s and processes it started did not exit after they were terminated: the board is wedged ($wedged); the later steps and slices of this run do not run and the board is rebooted after it")
      } else {
        & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "the step did not return within $($limitOf[$n]) s")
      }
    } elseif ($null -ne $entry -and ($agentErr = Get-BoardAgentStepError $lines)) {
      Remove-Item -LiteralPath (Join-Path $Dir "$n.txt") -Force -ErrorAction SilentlyContinue   # 同单步一路：没运行的步骤不留证据文件
      & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "the board agent did not run the step: $agentErr")
    } elseif ($null -ne $entry -and "$($entry.Code)" -ceq 'wedged') {
      $script:BoardStopGroup = $true
      & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "not run: an earlier step of the same call left processes that did not exit (the board is wedged: $script:BoardWedged)")
    }
    if ($wantUmdOf[$n]) {
      $uRaw = @()
      if ($null -ne $entry -and $entry.UmdGz) {
        $ub = Expand-BoardGzBase64 $entry.UmdGz
        if ($null -ne $ub) { $uRaw = @([Text.UTF8Encoding]::new($false).GetString($ub).Split("`n") | ForEach-Object { $_.TrimEnd("`r") }) }
      }
      $null = Save-BoardUmdFromRaw -Raw $uRaw -Dir $Dir -InstName $n -InvalidId "$pre.$n.umd12" -Say $Say
    }
    if ($wantKlogOf[$n]) {
      $kjObj = $null
      if ($null -ne $entry -and $entry.Kjudge) {
        try { $kjObj = $entry.Kjudge | ConvertFrom-Json -AsHashtable -ErrorAction Stop } catch { $kjObj = $null }
      }
      Save-BoardKlogFromBatchResult -KjudgeObj $kjObj -KlogGz $(if ($null -ne $entry) { "$($entry.KlogGz)" } else { '' }) -Keep $keepOf[$n] -File (Join-Path $Dir "$n-klog.txt")
    }
  }
}

# 会话 1（Session = 'console'）一批（1 步或多步）经 lc-agent-run.ps1 -Action batch 一次往返完成：
# 规格内联压缩传参（超过 6000 字符时退回单次 Put），代理在会话 1 直接起子进程（去掉 Wrap 多一层 pwsh），
# 按步记录 klen/umdmark、收齐每步输出与 kjudge/kread-gz/umdlogs 并压缩一次回传。
# 代理不可用或异常时返回 Fallback=$true，由调用方干净退回原逐步/计划任务（0.5 s 轮询）路径。
function Invoke-BoardConsoleBatch {
  param(
    [hashtable]$Backend,
    [hashtable]$Spec,
    [object[]]$Insts,
    [hashtable]$Facts,
    [string]$Dir,
    [string]$ProbeRoot,
    [scriptblock]$Say,
    [hashtable]$Caps = @{},
    [switch]$WantLastMark
  )
  $pre = Get-BoardPrefix $Spec
  $agent = Initialize-BoardAgent $Backend
  if (-not $agent.Ok) {
    return [pscustomobject]@{ Ok = $false; Fallback = $true; Mark = $null }
  }
  $uploaded = @{}
  $runInsts = [Collections.Generic.List[object]]::new()
  foreach ($inst in $Insts) {
    $st = $inst.Step
    if ($st['Upload']) {
      $rel = "$($st.Upload)".Replace('{arch}', (Get-BoardInstArch $inst))
      $why = Copy-BoardUploadFromPackage $Backend $Facts $rel $uploaded
      if ($why) {
        & $Say (New-BoardLine 'INVALID' "$pre.$($inst.Name).upload" $why)
        continue
      }
    }
    $runInsts.Add($inst)
  }
  if (-not $runInsts.Count) {
    return [pscustomobject]@{ Ok = $true; Fallback = $false; Mark = $null }
  }

  $supportsKjudge = ($Backend.ContainsKey('SupportsKjudge') -and [bool]$Backend.SupportsKjudge)
  $compressKlog = if ($Backend.ContainsKey('CompressKlog')) { [bool]$Backend.CompressKlog } else { $true }
  $boardWork = if ($Backend.ContainsKey('BoardWork') -and "$($Backend['BoardWork'])") { "$($Backend['BoardWork'])" } else { $script:BoardWork }
  $boardAgentPath = if ($Backend.ContainsKey('BoardAgent') -and "$($Backend['BoardAgent'])") { "$($Backend['BoardAgent'])" } else { "$boardWork\board-agent.ps1" }
  $faultsRemote = if ($Backend.ContainsKey('FaultsLib') -and "$($Backend['FaultsLib'])") { "$($Backend['FaultsLib'])" } else { "$boardWork\kernel-faults.ps1" }
  $lcDir = if ($Backend.ContainsKey('LcDir') -and "$($Backend['LcDir'])") { "$($Backend['LcDir'])" } else { $script:BoardLcDir }

  $stepSpecs = [Collections.Generic.List[object]]::new()
  $limitOf = @{}
  $keepOf = @{}
  $wantKlogOf = @{}
  $wantUmdOf = @{}
  $needFaults = $false
  $totalLimit = 30
  for ($idx = 0; $idx -lt $runInsts.Count; $idx++) {
    $inst = $runInsts[$idx]
    $st = $inst.Step
    $vars = Get-BoardStepVars $Facts $inst $Caps
    $sub = { param($s) $t = "$s"; foreach ($k in $vars.Keys) { $t = $t.Replace("{$k}", "$($vars[$k])") }; $t }
    $wantUmd = Test-BoardWantsUmd $Spec $inst
    $wantKlog = ($st.ContainsKey('KernelLog') -and [bool]$st.KernelLog)
    $envMap = [ordered]@{}
    if ($wantUmd -and -not ($st['Env'] -and $st.Env.Contains('RK_D3D12_VERBOSE'))) { $envMap['RK_D3D12_VERBOSE'] = '1' }
    if ($st['Env']) { foreach ($k in @($st.Env.Keys | Sort-Object)) { $envMap["$k"] = "$($st.Env[$k])" } }
    # 会话 1 的这一路不写步骤脚本（合批内联 exe/args/env，代理按 ProcessStartInfo 的 Environment 给子进程设变量），
    # 证据里就没有 service 步骤那份 step-<名>.ps1：这一步带了哪些环境变量只能猜（llama 一步就是
    # 这样）。这里按同一份 envMap 把等价的步骤脚本落盘到证据目录，只写不传（板上仍用合批内联的那份）。
    $stepDef = $st
    if (@($envMap.Keys).Count) {
      $env2 = @{}
      foreach ($k in $envMap.Keys) { $env2["$k"] = "$($envMap[$k])" }
      $stepDef = $st.Clone()
      $stepDef['Env'] = $env2
    }
    Save-BoardLines (Join-Path $Dir "step-$($inst.Name).ps1") (New-BoardStepScript $stepDef $vars)
    $limit = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 120 }
    $totalLimit += $limit
    $limitOf[$inst.Name] = $limit
    $wantKlogOf[$inst.Name] = $wantKlog
    $wantUmdOf[$inst.Name] = $wantUmd
    $keep = if ($wantKlog) { Get-BoardKlogKeep $Spec "$($inst.Name)" "$($inst.Step.Name)" (Get-BoardInstBaseName $inst) } else { $null }
    $keepOf[$inst.Name] = $keep
    $jspec = if ($wantKlog -and $supportsKjudge) { Get-BoardKjudgeSpec $Spec "$($inst.Name)" "$($inst.Step.Name)" (Get-BoardInstBaseName $inst) } else { $null }
    if ($null -ne $jspec -and [bool]$jspec['klog_clean']) { $needFaults = $true }
    $expArgs = @(@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { & $sub $_ })
    $sObj = [ordered]@{
      name          = "$($inst.Name)"
      tag           = "$($Spec.Tag).$($inst.Name)"
      exe           = (& $sub $st['Exe'])
      args          = $expArgs
      env           = $envMap
      workdir       = "$($vars['pkg'])"
      out           = "$boardWork\out-$($Spec.Tag).$($inst.Name).txt"
      timeoutSec    = $limit
      writeBg       = $true
      writeExitLine = $true
      klog          = $wantKlog
      wantMark      = ($wantKlog -or ($WantLastMark -and $idx -eq ($runInsts.Count - 1)))
      umd           = $wantUmd
      umdPrefix     = 'd3d12umd'
    }
    if ($wantKlog -and $null -ne $keep -and "$($keep.Hex)" -and -not $Backend['NoKeepHex']) { $sObj['keepHex'] = "$($keep.Hex)" }
    if ($wantKlog -and $null -ne $jspec) { $sObj['kjudgeSpec'] = $jspec }
    $stepSpecs.Add($sObj)
  }

  if ($needFaults -and -not $Backend['FaultsUploaded']) {
    $fltLocal = Join-Path $script:BoardExecRoot 'tools\lib\kernel-faults.ps1'
    if (Test-Path -LiteralPath $fltLocal -PathType Leaf) {
      & $Backend.Put $fltLocal "$script:BoardWorkFwd/kernel-faults.ps1"
      $Backend['FaultsUploaded'] = $true
    }
  }

  $batchSpec = [ordered]@{
    name           = "s1batch-$($Spec.Tag).$($runInsts[0].Name)"
    boardAgent     = $boardAgentPath
    workDir        = $boardWork
    faultsLib      = $faultsRemote
    compressKlog   = $compressKlog
    supportsKjudge = $supportsKjudge
    steps          = @($stepSpecs.ToArray())
  }
  if ($Backend.ContainsKey('KernelLog') -and "$($Backend['KernelLog'])") { $batchSpec['kernelLog'] = "$($Backend['KernelLog'])" }
  if ($Backend.ContainsKey('UmdDir') -and "$($Backend['UmdDir'])") { $batchSpec['umdDir'] = "$($Backend['UmdDir'])" }
  if ($Backend.ContainsKey('Pwsh7') -and "$($Backend['Pwsh7'])") { $batchSpec['pwsh'] = "$($Backend['Pwsh7'])" }

  $jsonText = $batchSpec | ConvertTo-Json -Depth 10 -Compress
  $specHex = ConvertTo-BoardHex $jsonText
  $rootArg = if ($lcDir -cne $script:BoardLcDir) { " -Root '$lcDir'" } else { '' }
  $pwshArg = if ($Backend.ContainsKey('Pwsh7') -and "$($Backend['Pwsh7'])") { " -Pwsh7 '$($Backend['Pwsh7'])'" } else { '' }
  if ($specHex.Length -le 6000) {
    $cmd = "pwsh -NoProfile -ExecutionPolicy Bypass -File $lcDir\lc-agent-run.ps1 -Action batch$rootArg$pwshArg -SpecHex '$specHex' -TimeoutSec $totalLimit"
  } else {
    $specLeaf = "s1batch-$($Spec.Tag).$($runInsts[0].Name).json"
    $specLocal = Join-Path $Dir $specLeaf
    [IO.File]::WriteAllText($specLocal, $jsonText, [Text.UTF8Encoding]::new($false))
    $bwFwd = $boardWork.Replace('\', '/')
    # 规格没落地时板上读的是上一次的同名文件（会跑错的一批步骤）：不投递，退回逐步路径（Fallback，见本函数头）。
    $putErr = & $Backend.Put $specLocal "$bwFwd/$specLeaf"
    if ($putErr) {
      $script:BoardAgentState = @{ Ok = $false; Text = "the batch spec could not be uploaded ($putErr)" }
      return [pscustomobject]@{ Ok = $false; Fallback = $true; Mark = $null }
    }
    $cmd = "pwsh -NoProfile -ExecutionPolicy Bypass -File $lcDir\lc-agent-run.ps1 -Action batch$rootArg$pwshArg -SpecFile '$boardWork\$specLeaf' -TimeoutSec $totalLimit"
  }

  $raw = @(& $Backend.Run $cmd ($totalLimit + 120))
  $r = "$(Get-BoardValue $raw 'LC-BATCH ')"
  if ($r -notlike 'ok*') {
    $why = if ($r -like 'down*') { "$r".Substring(4).Trim() } elseif ($r -like 'timeout*') { "the batch did not end within $totalLimit s ($r)" } else { "no answer from lc-agent-run.ps1 -Action batch ($(if ($lost = Get-BoardSshLost $raw) { $lost } else { $r }))" }
    $script:BoardAgentState = @{ Ok = $false; Text = $why }
    return [pscustomobject]@{ Ok = $false; Fallback = $true; Mark = $null }
  }
  $gzLine = @($raw | Where-Object { "$_" -match '^LC-BATCH-GZ ' }) | Select-Object -First 1
  if (-not $gzLine) {
    $script:BoardAgentState = @{ Ok = $false; Text = 'lc-agent-run.ps1 -Action batch returned no LC-BATCH-GZ payload' }
    return [pscustomobject]@{ Ok = $false; Fallback = $true; Mark = $null }
  }
  $resBytes = Expand-BoardGzBase64 $gzLine.Substring(12)
  $resObj = $null
  if ($null -ne $resBytes) {
    try { $resObj = ([Text.UTF8Encoding]::new($false).GetString($resBytes)) | ConvertFrom-Json -AsHashtable -ErrorAction Stop } catch { $resObj = $null }
  }
  if ($null -eq $resObj -or -not [bool]$resObj['ok']) {
    $errWhy = if ($null -ne $resObj -and $resObj.ContainsKey('error')) { "$($resObj['error'])" } else { 'invalid LC-BATCH-GZ payload' }
    $script:BoardAgentState = @{ Ok = $false; Text = "lc-agent batch failed: $errWhy" }
    return [pscustomobject]@{ Ok = $false; Fallback = $true; Mark = $null }
  }

  $byName = @{}
  foreach ($sr in @($resObj['steps'])) {
    if ($sr -is [hashtable] -and $sr.ContainsKey('name')) { $byName["$($sr['name'])"] = $sr }
  }
  $lastMark = $null
  foreach ($inst in $runInsts) {
    $n = "$($inst.Name)"
    $sr = if ($byName.ContainsKey($n)) { $byName[$n] } else { $null }
    $outFile = Join-Path $Dir "$n.txt"
    $lines = @(if ($null -ne $sr -and $sr.ContainsKey('lines') -and $null -ne $sr['lines']) { @($sr['lines'] | ForEach-Object { "$_" }) } else { @() })
    Save-BoardLines $outFile ([string[]]$lines)
    $lim = $limitOf[$n]
    if ($null -eq $sr) {
      & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "the step was not returned by the console batch (earlier step may have failed to stop)")
      continue
    }
    if ($sr.ContainsKey('klen') -and $sr['klen'] -is [hashtable] -and $sr['klen'].ContainsKey('len')) {
      $lastMark = [pscustomobject]@{ Len = [long]$sr['klen']['len']; Id = "$($sr['klen']['id'])" }
    }
    if ([bool]$sr['timedOut']) {
      if ($sr.ContainsKey('killEnded') -and -not [bool]$sr['killEnded']) {
        $script:BoardStopGroup = $true
        & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "the step ran past the limit of $lim s and the board could not end its process tree (BG-TIMEOUT): the processes on the board may still be running; the later steps of this group did not run")
      } else {
        & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "no BG-END line within $lim s (last line: BG-TIMEOUT after $lim s); the output file is kept as it is")
      }
    } else {
      $tail = @(if ($lines.Count -gt 3) { $lines[($lines.Count - 3)..($lines.Count - 1)] } else { $lines })
      if (-not (@($tail) -match '^BG-END')) {
        & $Say (New-BoardLine 'INVALID' "$pre.$n.run" "no BG-END line within $lim s (last line: $(@($tail) | Where-Object { $_ } | Select-Object -Last 1)); the output file is kept as it is")
      }
    }
    if ($wantUmdOf[$n]) {
      $uRaw = @(if ($sr.ContainsKey('umdLines') -and $null -ne $sr['umdLines']) { @($sr['umdLines'] | ForEach-Object { "$_" }) } else { @() })
      $null = Save-BoardUmdFromRaw -Raw $uRaw -Dir $Dir -InstName $n -InvalidId "$pre.$n.umd12" -Say $Say
    }
    if ($wantKlogOf[$n]) {
      $kjObj = if ($sr.ContainsKey('kjudge') -and $sr['kjudge'] -is [hashtable]) { $sr['kjudge'] } else { $null }
      $kGz = if ($sr.ContainsKey('klogGz') -and $null -ne $sr['klogGz']) { "$($sr['klogGz'])" } else { '' }
      $kLn = if ($sr.ContainsKey('klogLines') -and $null -ne $sr['klogLines']) { [string[]]@($sr['klogLines'] | ForEach-Object { "$_" }) } else { $null }
      Save-BoardKlogFromBatchResult -KjudgeObj $kjObj -KlogGz $kGz -KlogLines $kLn -Keep $keepOf[$n] -File (Join-Path $Dir "$n-klog.txt")
    }
  }
  [pscustomobject]@{ Ok = $true; Fallback = $false; Mark = $lastMark }
}

# ---- 共享步骤（步骤键 Share，规则见 board-checks.ps1 文件头） ----
# 一步的共享条件：各项全同才共用一次运行。程序、参数取代入变量之后的原文（{probe} 随架构不同，前面步骤 Capture 到的
# 值已代入）。返回有序表 名 -> 值，比对时写出哪一项不同。时限（TimeoutSec）不算：它只决定等多久，先运行的那一次
# 超时就不作数，由下一个要它的切片按自己的时限运行。reboots 是这次运行到这一步之前发出过的整板重启次数：两次运行
# 之间隔了整板重启（切片自己的 reboot 动作、合用的整板重启、开关组的重启）时读数出自不同的开机，不共用。
function Get-BoardShareKey {
  param([hashtable]$Spec, [object]$Inst, [hashtable]$Facts, [hashtable]$Caps = @{})
  $st = $Inst.Step
  $vars = Get-BoardStepVars $Facts $Inst $Caps
  $sub = { param($s) $t = "$s"; foreach ($k in $vars.Keys) { $t = $t.Replace("{$k}", "$($vars[$k])") }; $t }
  [ordered]@{
    share    = "$($st['Share'])"
    session  = "$($st['Session'])"
    arch     = "$($Inst.Arch)"
    program  = (& $sub $st['Exe'])
    args     = (ConvertTo-Json -Compress -InputObject @(@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { & $sub $_ }))
    env      = (@(@(if ($st['Env']) { $st.Env.Keys }) | Sort-Object | ForEach-Object { "$_=$($st.Env[$_])" }) -join ';')
    upload   = "$($st['Upload'])".Replace('{arch}', (Get-BoardInstArch $Inst))
    klog     = "$([bool]$st['KernelLog'])"
    switches = (Get-BoardSwitchKey $Spec)
    package  = "$($Spec['Package'])"
    reboots  = "$script:BoardReboots"
  }
}

# 判据的 From 引用名为 Peer 的步骤时（'<步骤>'、'<步骤>-<架构或 {arch}>'，其后可接 '-umd12' 或 ':klog'），换成名为
# Step 的步骤；引用别的步骤时返回 $null。
function Convert-BoardShareFrom([string]$From, [string]$Peer, [string]$Step) {
  if (-not $From.StartsWith($Peer, [StringComparison]::Ordinal)) { return $null }
  $rest = $From.Substring($Peer.Length)
  $extraAlt = $script:BoardExtraLogStreams -join '|'
  if ($rest -cnotmatch "^(-(\{arch\}|arm64|x64|x86))?((-umd12)?(:klog)?|:($extraAlt))$") { return $null }
  "$Step$rest"
}

# 运行共享的一步时用的判据：本切片的判据之外，加上同一批（Batch）里别的切片引用同名共享步骤的 Checks、Extract 与
# SkipWhen（From 换成本步骤名，编号前加 '<切片>/'）。执行层按它决定这一步取不取用户态驱动日志（Test-BoardWantsUmd）、
# 内核日志能否在板上就地判（Get-BoardKjudgeSpec）：证据要够每个共用它的切片判。没有别的切片用这个共享名时原样返回。
function Get-BoardShareRunSpec {
  param([hashtable]$Spec, [hashtable]$Step, [object[]]$Batch = @())
  $name = "$($Step['Share'])"
  $add = @{}
  foreach ($k in 'Checks', 'Extract', 'SkipWhen') { $add[$k] = [Collections.Generic.List[object]]::new() }
  $n = 0
  foreach ($p in @($Batch)) {
    if ($p -isnot [hashtable] -or "$($p['Key'])" -ceq "$($Spec['Key'])") { continue }
    foreach ($ps in @($p['Steps'])) {
      if ($ps -isnot [hashtable] -or "$($ps['Share'])" -cne $name) { continue }
      foreach ($k in 'Checks', 'Extract', 'SkipWhen') {
        foreach ($c in @($p[$k])) {
          if ($c -isnot [hashtable] -or -not $c.ContainsKey('From')) { continue }
          $to = Convert-BoardShareFrom "$($c.From)" "$($ps.Name)" "$($Step.Name)"
          if ($null -eq $to) { continue }
          $copy = @{} + $c
          $copy['From'] = $to
          if ($copy.ContainsKey('Id')) { $copy['Id'] = "$($p.Key)/$($c.Id)" }
          $add[$k].Add($copy)
          $n++
        }
      }
    }
  }
  if (-not $n) { return $Spec }
  $m = @{} + $Spec
  foreach ($k in 'Checks', 'Extract', 'SkipWhen') { $m[$k] = @(@($Spec[$k]) + $add[$k].ToArray() | Where-Object { $null -ne $_ }) }
  $m
}

# 共享步骤运行之前查同一批里有没有可用的那一次运行（State.Shares[共享名]，Register-BoardShare 记下的）。条件全同时把
# 它的证据复制成本步骤的证据（输出、内核日志、用户态驱动日志，名字换成本步骤的实例名），写 <实例名>-shared.txt，记一行
# INFO <前缀>.<实例名>.shared，返回 @{ Mark = 那一次运行前的内核日志标记 }；有记下的运行而条件不同时，记一行 INFO 写明
# 哪一项不同，返回 $null，由调用方照常运行；没有记下的运行时不出行，返回 $null。
function Use-BoardShare {
  param([hashtable]$Spec, [object]$Inst, [hashtable]$Facts, [string]$Dir, [hashtable]$Caps, [hashtable]$State, [scriptblock]$Say)
  $name = "$($Inst.Step.Share)"
  $pre = Get-BoardPrefix $Spec
  $runs = @(@($State.Shares[$name]) | Where-Object { $null -ne $_ })
  if (-not $runs.Count) { return $null }
  $mine = Get-BoardShareKey -Spec $Spec -Inst $Inst -Facts $Facts -Caps $Caps
  $diff = ''
  foreach ($e in $runs) {
    $bad = @($mine.Keys | Where-Object { "$($mine[$_])" -cne "$($e.Parts[$_])" })
    if (-not $bad.Count) {
      # -klog-filter：那一次取内核日志时筛掉了哪些 D 级行（Save-BoardKlogForStep），随日志一起复制；额外驱动流日志一并复制
      $copySufs = @('', '-klog', '-klog-filter', '-umd12') + @($script:BoardExtraLogStreams | ForEach-Object { "-$_" })
      foreach ($suf in $copySufs) {
        $src = Join-Path $e.Dir "$($e.Inst)$suf.txt"
        if (Test-Path -LiteralPath $src -PathType Leaf) { Copy-Item -LiteralPath $src -Destination (Join-Path $Dir "$($Inst.Name)$suf.txt") -Force }
      }
      $rel = "$($e.Rel)".Replace('\', '/')
      Save-BoardLines (Join-Path $Dir "$($Inst.Name)-shared.txt") @("SHARED $($Inst.Name) share=$name from=$($e.Key) step=$($e.Inst) evidence=$rel")
      & $Say (New-BoardLine 'INFO' "$pre.$($Inst.Name).shared" "not run again: the evidence is that of the step $($e.Inst) of $($e.Key) (Share '$name': the same program, arguments, environment, architecture, switches and package, no reboot of the board in between), copied from $rel")
      return [pscustomobject]@{ Mark = $e.Mark }
    }
    if (-not $diff) {
      $k = $bad[0]
      $diff = "the step $($e.Inst) of $($e.Key) differs in $($bad -join ', ') ($k '$(Format-BoardClip "$($mine[$k])" 80)' here, '$(Format-BoardClip "$($e.Parts[$k])" 80)' there)"
    }
  }
  & $Say (New-BoardLine 'INFO' "$pre.$($Inst.Name).shared" "run here: Share '$name' has a run earlier in this batch, but $diff")
  $null
}

# 共享步骤照常运行之后记进 State.Shares，供同一批后面的切片用。只记作数的一次：这一步没有记 INVALID（没有跑完、超时、
# 程序没传上去）、运行了（Mark 不为空）、输出文件按判定层的口径有效（Read-BoardSource：在、非空），取内核日志时日志
# 同样有效（首行是取日志工具写的头）。不作数的一次不记，下一个要它的切片自己运行。
# 条件按运行前的取值算：Caps 是这一步自己的 Capture 加进来之前的那一份。
function Register-BoardShare {
  param([hashtable]$Spec, [object]$Inst, [hashtable]$Facts, [string]$Dir, [hashtable]$Caps, [hashtable]$State, $Mark, [bool]$Invalid)
  if ($Invalid -or $null -eq $Mark) { return }
  $outSrc = Read-BoardSource -Path (Join-Path $Dir "$($Inst.Name).txt")
  if ($outSrc.State -cne 'ok') { return }
  if ($null -ne (Test-BoardMissingProgram -Lines $outSrc.Lines -StepName "$($Inst.Name)")) { return }
  if ($Inst.Step['KernelLog'] -and (Read-BoardSource -Path (Join-Path $Dir "$($Inst.Name)-klog.txt") -Kind 'klog').State -cne 'ok') { return }
  $name = "$($Inst.Step.Share)"
  if (-not $State.Shares.ContainsKey($name)) { $State.Shares[$name] = [Collections.Generic.List[object]]::new() }
  $State.Shares[$name].Add([pscustomobject]@{
      Parts = (Get-BoardShareKey -Spec $Spec -Inst $Inst -Facts $Facts -Caps $Caps)
      Key = "$($Spec.Key)"; Inst = "$($Inst.Name)"; Dir = $Dir; Rel = "$($Spec.Dir)"; Mark = $Mark })
}

# 一片判不满足的前提里写了 Carry 的（board-checks.ps1 文件头 Capture 一段）记进 State.Unmet：Premise 原文 ->
# 判它不满足的切片（Key）与那一步的证据文件（File，证据目录下的相对路径）。同一句只记第一次。
function Register-BoardUnmetPremise {
  param([hashtable]$Spec, [hashtable]$Step, [string[]]$Names, [string]$File, [hashtable]$State)
  $carry = Get-BoardCarryPremises $Step
  foreach ($n in $Names) {
    if (-not $carry.Contains($n)) { continue }
    if (-not $State.ContainsKey('Unmet')) { $State['Unmet'] = @{} }
    $p = "$($carry[$n])"
    if (-not $State.Unmet.ContainsKey($p)) { $State.Unmet[$p] = [pscustomobject]@{ Key = "$($Spec.Key)"; File = $File } }
  }
}

# 切片写了 Carry 的前提里有同批另一片已判不满足的：返回这一片的那一行 SKIP <前缀>.premise.<变量名>；没有时 $null。
# 按步骤次序找；window 步骤之后的前提不算（窗口里维护者可能刚接好）。
function Get-BoardCarrySkip {
  param([hashtable]$Spec, [hashtable]$State)
  if ($null -eq $State -or -not $State.ContainsKey('Unmet') -or -not $State.Unmet.Count) { return $null }
  foreach ($st in @($Spec['Steps'])) {
    if ($st -isnot [hashtable]) { continue }
    if ("$($st['Action'])" -ceq 'window') { break }
    $carry = Get-BoardCarryPremises $st
    foreach ($n in @($carry.Keys)) {
      $u = $State.Unmet["$($carry[$n])"]
      if ($null -eq $u -or $u.Key -ceq "$($Spec.Key)") { continue }
      return (New-BoardLine 'SKIP' "$(Get-BoardPrefix $Spec).premise.$n" "not run: $($u.Key) of this batch found this premise unmet ($($u.File)) and it carries over within a batch (Carry): $($carry[$n])")
    }
  }
  $null
}

# ---- G7：电脑侧登记工具（host-run 与 host-agent） ----

# 展开电脑侧步骤的参数占位符：{run.token}、{evidence}、{run.evidence}、{root}、{fact:<名>} 与已 Capture 的 {<变量>}。
function Expand-BoardHostArg {
  param(
    [AllowEmptyString()][string]$Value = '',
    [hashtable]$Facts = @{},
    [hashtable]$Caps = @{},
    [string]$Dir = '',
    [string]$Evidence = '',
    [string]$HostRoot = ''
  )
  $t = "$Value"
  if (-not $t) { return '' }
  $rootUse = if ($HostRoot) { $HostRoot } else { $script:BoardExecRoot }
  $tok = if ($Facts.ContainsKey('run.token')) { "$($Facts['run.token'])" } else { '' }
  $t = $t.Replace('{run.token}', $tok)
  $t = $t.Replace('{evidence}', $Dir)
  $t = $t.Replace('{run.evidence}', $Evidence)
  $t = $t.Replace('{root}', $rootUse)
  $t = [regex]::Replace($t, '\{fact:([A-Za-z0-9._:\\-]+)\}', {
      param($m)
      $fn = $m.Groups[1].Value
      if ($Facts.ContainsKey($fn)) { "$($Facts[$fn])" } else { $m.Value }
    })
  foreach ($k in @($Caps.Keys)) {
    $t = $t.Replace("{$k}", "$($Caps[$k])")
  }
  $t
}

# 按登记表 Kind（ps1/py/exe）构造电脑侧启动命令与参数列表（逐项传入 ProcessStartInfo.ArgumentList，避免壳注入）。
function Get-BoardHostLaunchSpec {
  param([Parameter(Mandatory)]$Resolved, [string[]]$ArgList = @())
  switch -CaseSensitive ($Resolved.Kind) {
    'ps1' {
      return [pscustomobject]@{
        Exe  = 'pwsh'
        Args = [string[]](@('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $Resolved.FullPath) + @($ArgList))
      }
    }
    'py' {
      return [pscustomobject]@{
        Exe  = 'python'
        Args = [string[]](@('-I', $Resolved.FullPath) + @($ArgList))
      }
    }
    default {
      return [pscustomobject]@{
        Exe  = $Resolved.FullPath
        Args = [string[]]@($ArgList)
      }
    }
  }
}

# 运行一个电脑侧登记程序步骤（Action = 'host-run'）：先按 tools\host\registry.psd1 核白名单，未登记或越界路径一律拒收、
# 落盘 HOST-REJECT 与 ENV 行并记 INVALID，绝不执行；通过后同步执行并写 stdout/stderr 与 exit=<码> 到 <实例>.txt。
function Invoke-BoardHostRun {
  param(
    [hashtable]$Spec,
    [object]$Inst,
    [hashtable]$Facts,
    [string]$Dir,
    [string]$Evidence,
    [scriptblock]$Say,
    [hashtable]$Caps = @{},
    [string]$HostRoot = ''
  )
  $st = $Inst.Step
  $pre = Get-BoardPrefix $Spec
  $id = "$pre.$($Inst.Name).host"
  $outFile = Join-Path $Dir "$($Inst.Name).txt"
  $rootUse = if ($HostRoot) { $HostRoot } else { $script:BoardExecRoot }
  $res = Resolve-BoardHostProgram -Program "$($st.Program)" -Root $rootUse
  if (-not $res.Allowed) {
    $objTok = if (-not "$($st.Program)") { '-' } elseif ("$($st.Program)" -match '[\s"=]') { '"' + "$($st.Program)".Replace('"', '\"') + '"' } else { "$($st.Program)" }
    Save-BoardLines $outFile @(
      "HOST-REJECT program=$($st.Program) reason=$($res.Reason)"
      "ENV host-run case=whitelist obj=$objTok field=$($res.Field) want=$($res.Want) got=$($res.Got)"
    )
    & $Say (New-BoardLine 'INVALID' $id $res.Reason)
    return $false
  }
  $expArgs = @(@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object {
      Expand-BoardHostArg -Value "$_" -Facts $Facts -Caps $Caps -Dir $Dir -Evidence $Evidence -HostRoot $rootUse
    })
  $launch = Get-BoardHostLaunchSpec -Resolved $res -ArgList $expArgs
  $limit = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 120 }
  $psi = [Diagnostics.ProcessStartInfo]::new($launch.Exe)
  foreach ($a in @($launch.Args)) { $psi.ArgumentList.Add("$a") }
  $psi.WorkingDirectory = $rootUse
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.RedirectStandardInput = $true
  $psi.UseShellExecute = $false
  if ($st['Env'] -is [hashtable]) {
    foreach ($ek in $st['Env'].Keys) {
      $psi.Environment["$ek"] = Expand-BoardHostArg -Value "$($st['Env'][$ek])" -Facts $Facts -Caps $Caps -Dir $Dir -Evidence $Evidence -HostRoot $rootUse
    }
  }
  $p = [Diagnostics.Process]::Start($psi)
  $p.StandardInput.Close()
  $oTask = $p.StandardOutput.ReadToEndAsync()
  $eTask = $p.StandardError.ReadToEndAsync()
  $exited = $p.WaitForExit($limit * 1000)
  if (-not $exited) {
    try { $p.Kill($true) } catch { }
    try { $null = $p.WaitForExit(5000) } catch { }
    try { $null = [Threading.Tasks.Task]::WaitAll(@($oTask, $eTask), 2000) } catch { }
    $oTxt = if ($oTask.IsCompletedSuccessfully) { "$($oTask.Result)" } else { '' }
    $eTxt = if ($eTask.IsCompletedSuccessfully) { "$($eTask.Result)" } else { '' }
    $lines = [Collections.Generic.List[string]]::new()
    foreach ($seg in @($oTxt, $eTxt)) {
      if ($seg) {
        foreach ($ln in ($seg -split "`n")) { $lines.Add($ln.TrimEnd("`r")) }
        if ($lines.Count -gt 0 -and $lines[$lines.Count - 1] -ceq '') { $lines.RemoveAt($lines.Count - 1) }
      }
    }
    $lines.Add("HOST-TIMEOUT after $limit s (program=$($res.Program), killed=yes)")
    Save-BoardLines $outFile $lines.ToArray()
    $p.Dispose()
    & $Say (New-BoardLine 'INVALID' $id "host-run '$($res.Program)' ran past the limit of $limit s and its process tree was killed")
    return $false
  }
  $p.WaitForExit()
  $code = $p.ExitCode
  $oTxt = "$($oTask.Result)"
  $eTxt = "$($eTask.Result)"
  $p.Dispose()
  $lines = [Collections.Generic.List[string]]::new()
  foreach ($seg in @($oTxt, $eTxt)) {
    if ($seg) {
      foreach ($ln in ($seg -split "`n")) { $lines.Add($ln.TrimEnd("`r")) }
      if ($lines.Count -gt 0 -and $lines[$lines.Count - 1] -ceq '') { $lines.RemoveAt($lines.Count - 1) }
    }
  }
  $lines.Add("exit=$code")
  Save-BoardLines $outFile $lines.ToArray()
  $true
}

# 后台启动一个电脑侧登记代理进程（Action = 'host-agent', Op = 'start'）：
# stdout/stderr 由无缓冲 FileStream + BaseStream.CopyToAsync 持续落盘，不阻塞子进程管线；可选等待 ReadyPattern。
# 失败或超时时立即终止进程树并执行 StopArgs 还原，返回 $null；成功返回句柄供 Stop-BoardHostAgent 或 finally 清理。
function Start-BoardHostAgent {
  param(
    [hashtable]$Spec,
    [object]$Inst,
    [hashtable]$Facts,
    [string]$Dir,
    [string]$Evidence,
    [scriptblock]$Say,
    [hashtable]$Caps = @{},
    [string]$HostRoot = ''
  )
  $st = $Inst.Step
  $pre = Get-BoardPrefix $Spec
  $id = "$pre.$($Inst.Name).host-agent"
  $outFile = Join-Path $Dir "$($Inst.Name).txt"
  $errFile = Join-Path $Dir "$($Inst.Name).stderr.tmp"
  $rootUse = if ($HostRoot) { $HostRoot } else { $script:BoardExecRoot }
  $res = Resolve-BoardHostProgram -Program "$($st.Program)" -Root $rootUse -RequireAgent
  if (-not $res.Allowed) {
    $objTok = if (-not "$($st.Program)") { '-' } elseif ("$($st.Program)" -match '[\s"=]') { '"' + "$($st.Program)".Replace('"', '\"') + '"' } else { "$($st.Program)" }
    Save-BoardLines $outFile @(
      "HOST-REJECT program=$($st.Program) reason=$($res.Reason)"
      "ENV host-agent case=whitelist obj=$objTok field=$($res.Field) want=$($res.Want) got=$($res.Got)"
    )
    & $Say (New-BoardLine 'INVALID' $id $res.Reason)
    return $null
  }
  $expArgs = @(@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object {
      Expand-BoardHostArg -Value "$_" -Facts $Facts -Caps $Caps -Dir $Dir -Evidence $Evidence -HostRoot $rootUse
    })
  $rawStopArgs = @(if ($st.ContainsKey('StopArgs') -and $null -ne $st['StopArgs']) { @($st['StopArgs']) } else { @($res.StopArgs) })
  $expStopArgs = @($rawStopArgs | Where-Object { $null -ne $_ } | ForEach-Object {
      Expand-BoardHostArg -Value "$_" -Facts $Facts -Caps $Caps -Dir $Dir -Evidence $Evidence -HostRoot $rootUse
    })
  $launch = Get-BoardHostLaunchSpec -Resolved $res -ArgList $expArgs
  $psi = [Diagnostics.ProcessStartInfo]::new($launch.Exe)
  foreach ($a in @($launch.Args)) { $psi.ArgumentList.Add("$a") }
  $psi.WorkingDirectory = $rootUse
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.RedirectStandardInput = $true
  $psi.UseShellExecute = $false
  $expEnv = @{}
  if ($st['Env'] -is [hashtable]) {
    foreach ($ek in $st['Env'].Keys) {
      $ev = Expand-BoardHostArg -Value "$($st['Env'][$ek])" -Facts $Facts -Caps $Caps -Dir $Dir -Evidence $Evidence -HostRoot $rootUse
      $psi.Environment["$ek"] = $ev
      $expEnv["$ek"] = $ev
    }
  }
  New-Item -ItemType Directory -Force $Dir | Out-Null
  $outFs = [IO.FileStream]::new($outFile, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite, 1)
  $errFs = [IO.FileStream]::new($errFile, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite, 1)
  $p = $null
  try {
    $p = [Diagnostics.Process]::Start($psi)
    $p.StandardInput.Close()
  } catch {
    try { $outFs.Dispose() } catch { }
    try { $errFs.Dispose() } catch { }
    Remove-Item -LiteralPath $errFile -Force -ErrorAction SilentlyContinue
    & $Say (New-BoardLine 'INVALID' $id "host-agent '$($res.Program)' failed to start: $($_.Exception.Message)")
    return $null
  }
  $outCopy = $p.StandardOutput.BaseStream.CopyToAsync($outFs)
  $errCopy = $p.StandardError.BaseStream.CopyToAsync($errFs)
  $handle = [pscustomobject]@{
    Inst     = $Inst
    Resolved = $res
    Process  = $p
    Pid      = $p.Id
    OutFile  = $outFile
    ErrFile  = $errFile
    OutFs    = $outFs
    ErrFs    = $errFs
    OutCopy  = $outCopy
    ErrCopy  = $errCopy
    StopArgs = $expStopArgs
    Env      = $expEnv
    Dir      = $Dir
    HostRoot = $rootUse
    Facts    = $Facts
    Caps     = $Caps
    Evidence = $Evidence
    Stopped  = $false
  }
  if ($st.ContainsKey('ReadyPattern') -and "$($st['ReadyPattern'])") {
    $rxReady = [regex]::new("$($st['ReadyPattern'])")
    $rLimit = if ($st['ReadyTimeoutSec']) { [int]$st.ReadyTimeoutSec } else { 15 }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $ready = $false
    while ($true) {
      foreach ($rf in @($outFile, $errFile)) {
        if (Test-Path -LiteralPath $rf -PathType Leaf) {
          foreach ($ln in @(Read-BoardLogTail $rf 0)) {
            if ($rxReady.IsMatch("$ln")) { $ready = $true; break }
          }
        }
        if ($ready) { break }
      }
      if ($ready) { break }
      if ($p.HasExited) {
        try { $null = [Threading.Tasks.Task]::WaitAll(@($outCopy, $errCopy), 500) } catch { }
        foreach ($rf in @($outFile, $errFile)) {
          if (Test-Path -LiteralPath $rf -PathType Leaf) {
            foreach ($ln in @(Read-BoardLogTail $rf 0)) {
              if ($rxReady.IsMatch("$ln")) { $ready = $true; break }
            }
          }
          if ($ready) { break }
        }
        if (-not $ready) {
          $ecEarly = $p.ExitCode
          $null = Stop-BoardHostAgent -Spec $Spec -Handle $handle -Say { param($x) } -Why "exited early (exit=$ecEarly) before ReadyPattern"
          & $Say (New-BoardLine 'INVALID' $id "host-agent '$($res.Program)' exited early (exit=$ecEarly) before ReadyPattern /$($st['ReadyPattern'])/ matched")
          return $null
        }
        break
      }
      if ($sw.Elapsed.TotalSeconds -ge $rLimit) {
        $null = Stop-BoardHostAgent -Spec $Spec -Handle $handle -Say { param($x) } -Why "did not match ReadyPattern within $rLimit s"
        & $Say (New-BoardLine 'INVALID' $id "host-agent '$($res.Program)' did not match ReadyPattern /$($st['ReadyPattern'])/ within $rLimit s; process tree was killed")
        return $null
      }
      Start-Sleep -Milliseconds 100
    }
    $ms = [int]$sw.Elapsed.TotalMilliseconds
    & $Say (New-BoardLine 'INFO' $id "started host-agent '$($res.Program)' (pid=$($p.Id), ready in $ms ms)")
  } else {
    & $Say (New-BoardLine 'INFO' $id "started host-agent '$($res.Program)' (pid=$($p.Id))")
  }
  $handle
}

# 停止一个电脑侧后台代理进程（正常 Op='stop' 或异常路径 finally 清理）：执行 StopArgs 还原设置（即使代理已提前崩溃退出也必定执行）、
# 强杀整棵进程树、冲刷回收全部输出到 <start>.txt 并写结果行。
function Stop-BoardHostAgent {
  param(
    [hashtable]$Spec,
    [Parameter(Mandatory)]$Handle,
    [scriptblock]$Say,
    [string]$StopInstName = '',
    [string[]]$OverrideStopArgs = $null,
    [int]$TimeoutSec = 15,
    [string]$Why = ''
  )
  if ($Handle.Stopped) { return }
  $Handle.Stopped = $true
  $pre = Get-BoardPrefix $Spec
  $p = $Handle.Process
  $already = $false
  try { $already = [bool]$p.HasExited } catch { $already = $true }
  $stopArgsToRun = @(if ($null -ne $OverrideStopArgs -and $OverrideStopArgs.Count -gt 0) {
      @($OverrideStopArgs | ForEach-Object {
          Expand-BoardHostArg -Value "$_" -Facts $Handle.Facts -Caps $Handle.Caps -Dir $Handle.Dir -Evidence $Handle.Evidence -HostRoot $Handle.HostRoot
        })
    } else {
      @($Handle.StopArgs)
    })

  # 1. 若配置了 StopArgs 还原钩子，先运行它以优雅停机/恢复电脑侧设置（即使代理已提前退出也执行还原）。
  $restoreRan = $false
  $restoreExit = ''
  $restoreLines = @()
  if ($stopArgsToRun.Count -gt 0) {
    $restoreRan = $true
    try {
      $rl = Get-BoardHostLaunchSpec -Resolved $Handle.Resolved -ArgList $stopArgsToRun
      $rpsi = [Diagnostics.ProcessStartInfo]::new($rl.Exe)
      foreach ($a in @($rl.Args)) { $rpsi.ArgumentList.Add("$a") }
      $rpsi.WorkingDirectory = $Handle.HostRoot
      $rpsi.RedirectStandardOutput = $true
      $rpsi.RedirectStandardError = $true
      $rpsi.RedirectStandardInput = $true
      $rpsi.UseShellExecute = $false
      foreach ($ek in @($Handle.Env.Keys)) { $rpsi.Environment["$ek"] = "$($Handle.Env[$ek])" }
      $rp = [Diagnostics.Process]::Start($rpsi)
      $rp.StandardInput.Close()
      $ro = $rp.StandardOutput.ReadToEndAsync()
      $re = $rp.StandardError.ReadToEndAsync()
      $rLim = [Math]::Max(5, [Math]::Min(30, $TimeoutSec))
      if (-not $rp.WaitForExit($rLim * 1000)) {
        try { $rp.Kill($true) } catch { }
        $restoreExit = 'timeout'
      } else {
        $rp.WaitForExit()
        $restoreExit = "$($rp.ExitCode)"
        $rAll = "$($ro.Result)`n$($re.Result)"
        $restoreLines = @($rAll -split "`n" | ForEach-Object { $_.TrimEnd("`r") } | Where-Object { $_ })
      }
      $rp.Dispose()
    } catch {
      $restoreExit = "error:$($_.Exception.Message)"
    }
  }

  # 2. 若代理进程仍未退出，先短暂等待优雅结束（已跑 StopArgs 时），再强杀整棵进程树。
  $killed = $false
  if (-not $already) {
    if ($restoreRan) {
      try { $null = $p.WaitForExit(1500) } catch { }
    }
    $stillRunning = $false
    try { $stillRunning = -not $p.HasExited } catch { $stillRunning = $false }
    if ($stillRunning) {
      $killed = $true
      try { $p.Kill($true) } catch { }
      try { $null = $p.WaitForExit([Math]::Max(2000, [Math]::Min(10000, $TimeoutSec * 1000))) } catch { }
    }
  }
  $ended = $true
  $exitStr = 'killed'
  try {
    $ended = [bool]$p.HasExited
    if ($ended -and -not $killed) { $exitStr = "$($p.ExitCode)" }
    elseif ($ended) { $exitStr = "killed($($p.ExitCode))" }
    else { $exitStr = 'running' }
  } catch { $ended = $true }

  # 3. 冲刷并关闭输出流，合并 stderr 到 <start>.txt 并补末行 exit=。
  try { $null = [Threading.Tasks.Task]::WaitAll(@($Handle.OutCopy, $Handle.ErrCopy), 2000) } catch { }
  try { $Handle.OutFs.Flush(); $Handle.OutFs.Dispose() } catch { }
  try { $Handle.ErrFs.Flush(); $Handle.ErrFs.Dispose() } catch { }
  try { $p.Dispose() } catch { }

  $body = [Collections.Generic.List[string]]::new()
  if (Test-Path -LiteralPath $Handle.OutFile -PathType Leaf) {
    foreach ($ln in [IO.File]::ReadAllLines($Handle.OutFile)) { $body.Add("$ln") }
  }
  if (Test-Path -LiteralPath $Handle.ErrFile -PathType Leaf) {
    foreach ($ln in [IO.File]::ReadAllLines($Handle.ErrFile)) { if ($ln) { $body.Add("$ln") } }
    Remove-Item -LiteralPath $Handle.ErrFile -Force -ErrorAction SilentlyContinue
  }
  if (-not ($body.Count -gt 0 -and $body[$body.Count - 1] -match '^exit=')) {
    $body.Add("exit=$(if ($killed) { '-1' } elseif ($exitStr -match '^-?\d+$') { $exitStr } else { '0' })")
  }
  Save-BoardLines $Handle.OutFile $body.ToArray()

  $alreadyStr = if ($already) { 'yes' } else { 'no' }
  $endedStr = if ($ended) { 'yes' } else { 'no' }
  $restoreTag = if ($restoreRan) { " restore=$restoreExit" } else { '' }
  $restoreDesc = if ($restoreRan) { ", restore=$restoreExit" } else { '' }
  if ($StopInstName) {
    $stopLines = @("HOST-AGENT-STOP target=$($Handle.Inst.Name) program=$($Handle.Resolved.Program) pid=$($Handle.Pid) already=$alreadyStr exit=$exitStr ended=$endedStr$restoreTag lines=$($body.Count)") + @($restoreLines)
    Save-BoardLines (Join-Path $Handle.Dir "$StopInstName.txt") $stopLines
    $sid = "$pre.$StopInstName.host-agent"
    if ($ended) {
      & $Say (New-BoardLine 'INFO' $sid "host-agent '$($Handle.Inst.Name)' stopped (pid=$($Handle.Pid), already=$alreadyStr, exit=$exitStr, ended=yes$restoreDesc, $($body.Count) line(s))")
    } else {
      & $Say (New-BoardLine 'INVALID' $sid "host-agent '$($Handle.Inst.Name)' could not be stopped (pid=$($Handle.Pid), ended=no$restoreDesc)")
    }
    return
  }
  $whyText = if ($Why) { "$Why; " } else { '' }
  $cid = "$pre.$($Handle.Inst.Name).host-agent-cleanup"
  if ($ended) {
    & $Say (New-BoardLine 'INFO' $cid "host-agent '$($Handle.Inst.Name)' stopped during cleanup (${whyText}pid=$($Handle.Pid), already=$alreadyStr, exit=$exitStr, ended=yes$restoreDesc, $($body.Count) line(s))")
  } else {
    & $Say (New-BoardLine 'INVALID' $cid "host-agent '$($Handle.Inst.Name)' could not be stopped during cleanup (${whyText}pid=$($Handle.Pid), ended=no$restoreDesc)")
  }
}

# 设备动作（pnp-check、disable-enable）的证据与判定行（<步骤>.device）。board-agent.ps1 的这两个动作不论设备在不在，
# 第一行都写 DEVICE <实例号>：回答里没有这一行就是板上代理没有回答（ssh 没连上或一字未出、代理没跑起来），判 INVALID，
# 不按空的设备状态判 FAIL，也不留证据文件（读它的判据判 INVALID），原因写回答的第一行（开发板 SD 卡系统实测：sshd 生成令牌
# 连续失败的 8 分钟里 device.txt 只有两行空行，原先判了 FAIL）。有这一行时照原样落盘、按读数判。
function Save-BoardDeviceStep {
  param([string]$Action, [AllowEmptyCollection()][object[]]$Raw = @(), [string]$File, [string]$Id, [string]$DevId, [string]$Want = 'OK')
  $raw = @($Raw | ForEach-Object { "$_" })
  if (-not @($raw | Where-Object { $_.StartsWith('DEVICE ') }).Count) {
    Remove-Item -LiteralPath $File -Force -ErrorAction SilentlyContinue
    $first = Get-BoardSshLost $raw
    if (-not $first) { $first = Format-BoardClip "$(@($raw | Where-Object { $_.Trim() }) | Select-Object -First 1)" 160 }
    return New-BoardLine 'INVALID' "$Id.device" "the board agent gave no answer to $Action ($DevId): $(if ($first) { "first line '$first'" } else { "$($raw.Count) empty line(s)" }); the device state was not read"
  }
  Save-BoardLines $File $raw
  if ($Action -ceq 'disable-enable') {
    $d = Get-BoardValue $raw 'DISABLE '; $e = Get-BoardValue $raw 'ENABLE '; $p = Get-BoardValue $raw 'PNPPROB '
    $ok = ("$d" -match '^exit=0\b' -and "$e" -match '^exit=0\b' -and "$p" -match '^0 OK$')
    return New-BoardLine $(if ($ok) { 'PASS' } else { 'FAIL' }) "$Id.device" "disable '$d', enable '$e', then device problem and status '$p' ($DevId)"
  }
  $p = "$(Get-BoardValue $raw 'PNPPROB ')"; $ver = Get-BoardValue $raw 'PNPVER '
  $parts = @($p -split ' ', 2) + @('', '')
  $ok = ($parts[1] -ceq $Want -and ($Want -cne 'OK' -or $parts[0] -eq '0'))
  New-BoardLine $(if ($ok) { 'PASS' } else { 'FAIL' }) "$Id.device" "device problem and status '$p' (want status $Want$(if ($Want -ceq 'OK') { ' and problem 0' })), driver version '$ver' ($DevId)"
}

# 运行一个切片的全部步骤，证据写到 <证据目录>\<切片的 Dir>\。结果行（步骤没有跑完、动作的判定、AfterMatch）经 Say 写出；
# 判据的结果行由调用方随后对证据目录判定得到。Mark 是第一步 AfterMatch 读内核日志的起点（$null 表示到时再取）。
# Verifier 只对下一次开机生效，但开了之后的这次开机一直在 Verifier 下：切片结束时（含异常退出）复位并再重启一次。
# Part 给出时只运行一段（合用整板重启，Invoke-BoardRebootShare）：Side 为 'pre' 时运行重启那一步之前的步骤，为 'post'
# 时运行其后的步骤，重启那一步本身由调用方做。Caps 是两段共用的 Capture 取值；pre 段结束时写回 Pre（运行到的步骤实例名）、
# Stopped（前提没有取到，后面的步骤不再运行）与 Mark。
function Invoke-BoardSliceSteps {
  param([hashtable]$Backend, [hashtable]$Spec, [hashtable]$Facts, [string]$Evidence, [string]$ProbeRoot, [string]$AgentFile,
    [scriptblock]$Say, $Mark = $null, [hashtable]$State = $null, [hashtable]$Part = $null, [hashtable]$OutCaps = $null)
  $pre = Get-BoardPrefix $Spec
  $dir = Join-Path $Evidence $Spec.Dir
  New-Item -ItemType Directory -Force $dir | Out-Null
  # 共享步骤（Share）只在给了带 Shares 的 State 时共用（board-run.ps1 -Run 的一批）；前提与直接调用时照常运行。
  $sharing = ($null -ne $State) -and $State.ContainsKey('Shares')
  $undo = [Collections.Generic.List[string]]::new()
  # 步骤的 Capture 取到的值：后面的步骤参数与判据引用它（判据那一侧由判定层从证据里重算，回放同样）。
  $caps = if ($Part) { $Part.Caps } elseif ($null -ne $OutCaps) { $OutCaps } else { @{} }
  $allInsts = @(Get-BoardStepInstances $Spec $Facts)
  $rangeInsts = @(
    if ($Part) {
      $at = Get-BoardRebootIndex $allInsts
      if ($Part.Side -ceq 'pre') { @($allInsts | Select-Object -First $at) } else { @($allInsts | Select-Object -Skip ($at + 1)) }
    } else {
      $allInsts
    }
  )
  $insts = @($rangeInsts | Where-Object { -not [bool]$_.Step['Finally'] })
  $finallyInsts = @($rangeInsts | Where-Object { [bool]$_.Step['Finally'] })
  $i = 0
  $end = $insts.Count
  $stopped = $false
  $skipIfEval = @{}
  $knownCaps = @{}
  $activeBg = [ordered]@{}
  $skippedBg = @{}
  $activeHostAgents = [ordered]@{}
  $skippedHostAgents = @{}
  $abortReason = ''
  $completedNormal = $false
  $readLocalEv = {
    param([string]$From)
    $sp = Split-BoardFrom $From
    $rInst = if ($sp.IsExtra) { $From } else { $sp.Inst }
    Read-BoardSource -Path (Join-Path $dir (Get-BoardEvidenceLeaf $rInst $sp.Kind)) -Kind $sp.Kind
  }.GetNewClosure()
  try {
    while ($i -lt $end) {
      $inst = $insts[$i]
      $st = $inst.Step
      $noPremise = @()
      $act = if ($st['Action']) { "$($st.Action)" } else { 'run' }
      $id = "$pre.$($inst.Name)"
      $base = Join-Path $dir $inst.Name
      # 步骤按读数跳过（SkipIf）：条件成立或引用的值读不到时都不运行这一步（也不等 AfterMatch），由判定层按同一读数出 SKIP 或 INVALID。
      if ($st['SkipIf']) {
        $stName = "$($st.Name)"
        if (-not $skipIfEval.ContainsKey($stName)) {
          $skipIfEval[$stName] = Test-BoardStepSkipIf -SkipIf $st.SkipIf -Vars $caps -Facts $Facts
        }
        if ($skipIfEval[$stName].State -cne 'run') {
          if ($st['Background']) { $skippedBg["$($inst.Name)"] = 1 }
          if ($act -ceq 'host-agent' -and "$($st['Op'])" -ceq 'start') { $skippedHostAgents["$($inst.Name)"] = 1 }
          foreach ($cp in @(Get-BoardCaptureList $st)) { $knownCaps["$($cp.Name)"] = 1 }
          $i++
          continue
        }
      }
      if ($st['AfterMatch']) {
        if ($null -eq $Mark) { $Mark = Get-BoardKlen $Backend }
        $r = Wait-BoardKlog -Backend $Backend -Mark $Mark -After $st.AfterMatch -File "$base-after.txt" -Id "$id.after"
        & $Say $r
        if ($r.Verdict -ne 'PASS') { $i++; continue }
      }
      $fgTimedOut = @{ Hit = $false }
      $stepSay = if ($activeBg.Count -or $activeHostAgents.Count) {
        {
          param($r)
          if ("$($r.Verdict)" -ceq 'INVALID' -and ("$($r.Id)" -like '*.run' -or "$($r.Id)" -like '*.host') -and "$($r.Text)" -match 'STEP-TIMEOUT|ran past the limit|did not return within|no BG-END|HOST-TIMEOUT') {
            $fgTimedOut.Hit = $true
          }
          & $Say $r
        }.GetNewClosure()
      } else { $Say }
      $batch = @(Get-BoardRunBatch $insts $i $Spec)
      # 共享步骤要先查同一批里有没有可用的那一次运行，单独一次调用：合并调用截在它之前。只运行一段（Part）时截在段尾。
      $cut = 0
      while ($cut -lt $batch.Count -and ($i + $cut) -lt $end -and -not ($sharing -and $batch[$cut].Step['Share'])) { $cut++ }
      if ($cut -lt $batch.Count) { $batch = @($batch | Select-Object -First $cut) }
      if ($batch.Count -ge 1 -and $batch[0].Step['Session'] -ceq 'console' -and $Backend.ContainsKey('SupportsLcBatch') -and [bool]$Backend.SupportsLcBatch) {
        $cbRes = Invoke-BoardConsoleBatch -Backend $Backend -Spec $Spec -Insts $batch -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $stepSay -Caps $caps
        if (-not $cbRes.Fallback) {
          if ($null -ne $cbRes.Mark) { $Mark = $cbRes.Mark }
          if ($fgTimedOut.Hit -and ($activeBg.Count -or $activeHostAgents.Count)) {
            $abortReason = "a foreground step in console batch starting at '$($inst.Name)' timed out"
            $stopped = $true
            break
          }
          $i += $batch.Count
          continue
        }
      }
      if ($batch.Count -ge 2 -and $batch[0].Step['Session'] -cne 'console') {
        if (-not ($Backend.ContainsKey('SupportsBatchLogs') -and [bool]$Backend.SupportsBatchLogs)) {
          $logCut = 0
          while ($logCut -lt $batch.Count) {
            $bSt = $batch[$logCut].Step
            if (($bSt.ContainsKey('KernelLog') -and [bool]$bSt.KernelLog) -or (Test-BoardWantsUmd $Spec $batch[$logCut])) { break }
            $logCut++
          }
          $batch = @(if ($logCut -gt 0) { $batch | Select-Object -First $logCut } else { @() })
        }
        if ($batch.Count -ge 2) {
          Invoke-BoardRunSteps -Backend $Backend -Spec $Spec -Insts $batch -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $stepSay -Caps $caps
          if ($fgTimedOut.Hit -and ($activeBg.Count -or $activeHostAgents.Count)) {
            $abortReason = "a foreground step in batch starting at '$($inst.Name)' timed out"
            $stopped = $true
            break
          }
          $i += $batch.Count
          continue
        }
      }
      $klog = if ($st.ContainsKey('KernelLog')) { [bool]$st.KernelLog } else { $script:BoardKlogActions -ccontains $act }
      $limit = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 60 }
      $devId = if ($st['InstanceId']) { "$($st.InstanceId)" } else { $script:BoardGpuId }
      switch -CaseSensitive ($act) {
        'run' {
          if ($st['Background']) {
            $bgHandle = Invoke-BoardBgStart -Backend $Backend -Spec $Spec -Inst $inst -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $Say -Caps $caps
            if ($null -ne $bgHandle) {
              $activeBg["$($inst.Name)"] = $bgHandle
              $Mark = $bgHandle.Off
            }
            break
          }
          # 共享步骤：同一批里已有条件全同、作数的一次运行时不再运行，复制那一次的证据（Mark 取那一次运行前的标记）。
          $shareStep = $sharing -and [bool]$st['Share']
          $reused = if ($shareStep) { Use-BoardShare -Spec $Spec -Inst $inst -Facts $Facts -Dir $dir -Caps $caps -State $State -Say $Say } else { $null }
          if ($reused) {
            $off = $reused.Mark
          } else {
            # 共享步骤照常运行时按同批各切片的判据取证，并留意这一步有没有记 INVALID（不作数的一次不给别人用）。
            $runSpec = $Spec
            $runSay = $stepSay
            $seen = @{ Invalid = $false }
            if ($shareStep) {
              $runSpec = Get-BoardShareRunSpec -Spec $Spec -Step $st -Batch @($State['Batch'])
              $runSay = { param($r) if ("$($r.Verdict)" -ceq 'INVALID') { $seen.Invalid = $true }; & $stepSay $r }.GetNewClosure()
            }
            # WaitFor：重复运行到输出匹配（用时存为 {<步骤名>.ms}）；否则照常跑一次。跑完取这一步的 Capture。
            $off = if ($st['WaitFor']) {
              Invoke-BoardWaitStep -Backend $Backend -Spec $runSpec -Inst $inst -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $runSay -Caps $caps
            } else {
              Invoke-BoardRunStep -Backend $Backend -Spec $runSpec -Inst $inst -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $runSay -Caps $caps
            }
            if ($shareStep) { Register-BoardShare -Spec $Spec -Inst $inst -Facts $Facts -Dir $dir -Caps $caps -State $State -Mark $off -Invalid $seen.Invalid }
          }
          $usedMiss = @(@(@($st['Exe']) + @($st['Args'])) | Where-Object { $null -ne $_ } |
              ForEach-Object { $script:BoardPlaceholder.Matches("$_") } | ForEach-Object { $_.Groups[1].Value } |
              Where-Object { $knownCaps.ContainsKey($_) -and -not $caps.ContainsKey($_) })
          if ($st['Capture'] -and -not $usedMiss.Count) { Add-BoardCapture $st "$base.txt" $caps }
          foreach ($cp in @(Get-BoardCaptureList $st)) { $knownCaps["$($cp.Name)"] = 1 }
          if ($null -ne $off) { $Mark = $off }
          # 前提（Capture 项写了 Premise）没有取到：板上没有切片要的东西，后面的步骤不运行；判定层按这一步的证据
          # 出一行 INVALID <前缀>.premise.<名字>，回放同样。
          $noPremise = @(@((Get-BoardPremises $st).Keys) | Where-Object { -not $caps.ContainsKey($_) })
          # 其中写了 Carry 的记进本批：同批后面写同一句前提的切片不再运行（Get-BoardCarrySkip）。
          if ($noPremise.Count -and $null -ne $State) {
            Register-BoardUnmetPremise -Spec $Spec -Step $st -Names $noPremise -File (("$($Spec.Dir)\$($inst.Name).txt") -replace '\\', '/') -State $State
          }
        }
        'join' {
          $tgt = "$($st.Target)"
          if ($skippedBg.ContainsKey($tgt)) {
            break
          }
          if (-not $activeBg.Contains($tgt)) {
            & $Say (New-BoardLine 'INVALID' "$id.join" "background step '$tgt' was not running (did not start or already joined)")
            break
          }
          $bg = $activeBg[$tgt]
          $jTimeout = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 60 }
          $jKill = [bool]$st['Kill']
          Invoke-BoardBgReap -Backend $Backend -Spec $Spec -Bg $bg -Say $Say -JoinInstName "$($inst.Name)" -TimeoutSec $jTimeout -ForceStop:$jKill
          $activeBg.Remove($tgt)
        }
        'window' {
          # 维护者在场的一段操作窗口：缺省采集 GPU 内核日志（<步骤>-klog.txt），写 Stream/Streams 时采集对应驱动日志流。
          $wStreams = @(Get-BoardWindowStreams $st)
          $off = if ($wStreams -ccontains 'klog') { Get-BoardKlen $Backend } else { $null }
          Invoke-BoardWindowStep -Backend $Backend -Spec $Spec -Inst $inst -Dir $dir -Say $Say
          if ($null -ne $off) { $Mark = $off }
        }
        'host-run' {
          $hOk = Invoke-BoardHostRun -Spec $Spec -Inst $inst -Facts $Facts -Dir $dir -Evidence $Evidence -Say $stepSay -Caps $caps
          $usedMiss = @(@($st['Args']) | Where-Object { $null -ne $_ } |
              ForEach-Object { $script:BoardPlaceholder.Matches("$_") } | ForEach-Object { $_.Groups[1].Value } |
              Where-Object { $knownCaps.ContainsKey($_) -and -not $caps.ContainsKey($_) })
          if ($hOk -and $st['Capture'] -and -not $usedMiss.Count) { Add-BoardCapture $st "$base.txt" $caps }
          foreach ($cp in @(Get-BoardCaptureList $st)) { $knownCaps["$($cp.Name)"] = 1 }
          $noPremise = @(@((Get-BoardPremises $st).Keys) | Where-Object { -not $caps.ContainsKey($_) })
          if ($noPremise.Count -and $null -ne $State) {
            Register-BoardUnmetPremise -Spec $Spec -Step $st -Names $noPremise -File (("$($Spec.Dir)\$($inst.Name).txt") -replace '\\', '/') -State $State
          }
        }
        'host-agent' {
          if ("$($st['Op'])" -ceq 'start') {
            $ha = Start-BoardHostAgent -Spec $Spec -Inst $inst -Facts $Facts -Dir $dir -Evidence $Evidence -Say $Say -Caps $caps
            if ($null -ne $ha) { $activeHostAgents["$($inst.Name)"] = $ha }
          } else {
            $htgt = "$($st.Target)"
            if ($skippedHostAgents.ContainsKey($htgt)) { break }
            if (-not $activeHostAgents.Contains($htgt)) {
              & $Say (New-BoardLine 'INVALID' "$id.host-agent" "host-agent '$htgt' was not running (did not start or already stopped)")
              break
            }
            $ha = $activeHostAgents[$htgt]
            $hLim = if ($st['TimeoutSec']) { [int]$st.TimeoutSec } else { 15 }
            $ovStop = if ($st.ContainsKey('StopArgs') -and $null -ne $st['StopArgs']) { [string[]]@($st['StopArgs'] | ForEach-Object { "$_" }) } else { $null }
            Stop-BoardHostAgent -Spec $Spec -Handle $ha -Say $Say -StopInstName "$($inst.Name)" -OverrideStopArgs $ovStop -TimeoutSec $hLim
            $activeHostAgents.Remove($htgt)
          }
        }
        'restart-gpu' {
          $r = Restart-BoardGpu -Backend $Backend -KlogFile "$base-klog.txt" -Id "$id.restart"
          Save-BoardLines "$base.txt" $r.Lines
          & $Say $r
          $Mark = $r.Off
        }
        'disable-enable' {
          $off = Get-BoardKlen $Backend
          $raw = Invoke-BoardAgent $Backend 'disable-enable' @('-InstanceIdHex', (ConvertTo-BoardHex $devId), '-TimeoutSec', "$limit") ($limit + 180)
          & $Say (Save-BoardDeviceStep -Action 'disable-enable' -Raw $raw -File "$base.txt" -Id $id -DevId $devId)
          if ($klog) { Save-BoardKlog $Backend $off "$base-klog.txt" }
          $Mark = $off
        }
        'pnp-check' {
          $off = if ($klog) { Get-BoardKlen $Backend } else { $null }
          $raw = Invoke-BoardAgent $Backend 'pnp-check' @('-InstanceIdHex', (ConvertTo-BoardHex $devId))
          $want = if ($st['Status']) { "$($st.Status)" } else { 'OK' }
          & $Say (Save-BoardDeviceStep -Action 'pnp-check' -Raw $raw -File "$base.txt" -Id $id -DevId $devId -Want $want)
          if ($klog) { Save-BoardKlog $Backend $off "$base-klog.txt"; $Mark = $off }
        }
        'reboot' {
          $off = Get-BoardKlen $Backend
          $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File "$base.txt" -What "the reboot step $id" -PackageDir "$($Facts['package.dir'])" -Emit $Say
          & $Say (New-BoardLine 'PASS' "$id.reboot" "the board came back to Windows: $last")
          if ($klog) { Save-BoardKlog $Backend $off "$base-klog.txt" }
          $Mark = $off
        }
        'verifier-oneboot' {
          $drv = if ($st['Driver']) { "$($st.Driver)" } else { 'rk3588gpu.sys' }
          $off = Get-BoardKlen $Backend
          # 先记下复位，再写设置：这一调用中途出错（例如 ssh 断开）时板上可能已经写入设置，重启中途出错时同样已写入，
          # 两种情况切片结束都要复位。没有写入时复位只多一次整板重启。
          $undo.Add($drv)
          $set = Invoke-BoardAgent $Backend 'verifier-oneboot' @('-Driver', $drv) 120
          Save-BoardLines "$base.txt" $set
          $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File "$base-reboot.txt" -What "the verifier step $id" -PackageDir "$($Facts['package.dir'])" -Emit $Say
          $q = Invoke-BoardAgent $Backend 'verifier-query' @('-Driver', $drv) 120
          Save-BoardLines "$base.txt" (@($set) + @($q))
          $listed = "$(Get-BoardValue $q 'VERIFIER module=')" -match 'listed=yes'
          $sets = (@($set | Where-Object { $_ -match '^VERIFIER ' }) -join '; ')
          & $Say (New-BoardLine $(if ($listed) { 'PASS' } else { 'FAIL' }) "$id.verifier" "$sets; after the reboot ($last) verifier /query lists ${drv}: $(if ($listed) { 'yes' } else { 'no' })")
          if ($klog) { Save-BoardKlog $Backend $off "$base-klog.txt" }
          $Mark = $off
        }
        'linkr-snap' {
          $pic = "$base.jpg"
          Remove-Item -LiteralPath $pic -Force -ErrorAction SilentlyContinue
          $t = & $Backend.Snap $pic
          $size = if (Test-Path -LiteralPath $pic) { ([IO.FileInfo]::new($pic)).Length } else { 0 }
          $outLines = @("$t")
          if ($st.ContainsKey('Judge') -and $st['Judge'] -is [hashtable]) {
            $jr = Invoke-BoardSnapJudge -Judge $st['Judge'] -ImagePath $pic -EvidenceDir $dir -InstName "$($inst.Name)" -Facts $Facts -Vars $caps -ReadScreen $readLocalEv -DebugDir $dir
            $outLines = @("$t") + @($jr.Lines)
          }
          Save-BoardLines "$base.txt" $outLines
          if ($st['Capture']) { Add-BoardCapture $st "$base.txt" $caps }
          foreach ($cp in @(Get-BoardCaptureList $st)) { $knownCaps["$($cp.Name)"] = 1 }
          & $Say (New-BoardLine 'INFO' "$id.snap" $(if ($size) { "$size bytes in $(Split-Path $pic -Leaf)" } else { "no picture: $t" }))
        }
      }
      # 前景步骤在后台步骤或电脑侧后台代理仍运行时超时：立刻停下后续常规步，进入 finally 强杀并清理，再执行还原步。
      if ($fgTimedOut.Hit -and ($activeBg.Count -or $activeHostAgents.Count)) {
        $abortReason = "foreground step '$($inst.Name)' timed out"
        $stopped = $true
        break
      }
      # 这一步的进程树结束不了（$script:BoardStopGroup）时这一组的后续步骤不再运行：那一步可能仍在操作开发板。
      # 只运行重启之前一段（Part）时这一片因此不参加合用的重启（Stopped）。
      if ($script:BoardStopGroup) {
        $abortReason = "step '$($inst.Name)' could not be ended"
        & $Say (New-BoardLine 'INVALID' "$pre.steps.stopped" "the steps after '$($inst.Name)' did not run: a step of this group could not be ended on the board, so its processes may still be running")
        $stopped = $true
        break
      }
      if ($noPremise.Count) {
        $abortReason = "premise unmet in step '$($inst.Name)'"
        $stopped = $true
        break
      }
      $i++
    }
    if ($Part) {
      $Part.Mark = $Mark
      if ($Part.Side -ceq 'pre') { $Part.Pre = @($insts | Select-Object -First $i | ForEach-Object { "$($_.Name)" }); $Part.Stopped = $stopped }
    }
    $completedNormal = $true
  } finally {
    # 0. 停止全部未 stop 的电脑侧后台代理（逆序），回收输出并执行 StopArgs 还原设置（电脑侧执行，不受 $script:BoardLost 影响）。
    if ($activeHostAgents.Count) {
      $whyHostCleanup = if ($abortReason) { $abortReason } elseif (-not $completedNormal) { 'slice ended abnormally (exception or interrupt)' } else { 'unstopped at slice end' }
      $haKeys = @($activeHostAgents.Keys)
      for ($hi = $haKeys.Count - 1; $hi -ge 0; $hi--) {
        $hk = $haKeys[$hi]
        $ha = $activeHostAgents[$hk]
        try {
          Stop-BoardHostAgent -Spec $Spec -Handle $ha -Say $Say -Why $whyHostCleanup
        } catch {
          & $Say (New-BoardLine 'INVALID' "$pre.$($ha.Inst.Name).host-agent-cleanup" "failed to stop host-agent '$($ha.Inst.Name)' ($whyHostCleanup): $($_.Exception.Message)")
        }
      }
      $activeHostAgents.Clear()
    }
    # 1. 强杀全部未 join 的后台步骤（逆序）并取回已有输出，绝不留下孤儿进程影响后续切片。
    if ($activeBg.Count) {
      $whyCleanup = if ($abortReason) { $abortReason } elseif (-not $completedNormal) { 'slice ended abnormally (exception or interrupt)' } else { 'unjoined at slice end' }
      $bgKeys = @($activeBg.Keys)
      for ($bi = $bgKeys.Count - 1; $bi -ge 0; $bi--) {
        $bk = $bgKeys[$bi]
        $bg = $activeBg[$bk]
        if ($script:BoardLost) {
          & $Say (New-BoardLine 'INVALID' "$pre.$($bg.Inst.Name).bg-cleanup" "not stopped ($whyCleanup): the board did not come back after a reboot; check process $($bg.Pid) on the board")
          continue
        }
        try {
          Invoke-BoardBgReap -Backend $Backend -Spec $Spec -Bg $bg -Say $Say -ForceStop -Why $whyCleanup
        } catch {
          $script:BoardStopGroup = $true
          & $Say (New-BoardLine 'INVALID' "$pre.$($bg.Inst.Name).bg-cleanup" "failed to stop background step '$($bg.Inst.Name)' ($whyCleanup): $($_.Exception.Message)")
        }
      }
      $activeBg.Clear()
    }
    # 2. 无论前序步骤成败、超时、前提不满足还是运行器抛异常/中断，按声明次序执行所有 Finally = $true 还原步。
    foreach ($fInst in $finallyInsts) {
      $fst = $fInst.Step
      $fact = if ($fst['Action']) { "$($fst.Action)" } else { 'run' }
      $fid = "$pre.$($fInst.Name)"
      $fbase = Join-Path $dir $fInst.Name
      if ($script:BoardLost -and $fact -cne 'host-run') {
        & $Say (New-BoardLine 'INVALID' "$fid.finally" "restore step '$($fInst.Name)' did not run: the board did not come back after a reboot")
        continue
      }
      if ($fst['SkipIf']) {
        $fstName = "$($fst.Name)"
        if (-not $skipIfEval.ContainsKey($fstName)) {
          $skipIfEval[$fstName] = Test-BoardStepSkipIf -SkipIf $fst.SkipIf -Vars $caps -Facts $Facts
        }
        if ($skipIfEval[$fstName].State -cne 'run') { continue }
      }
      $fklog = if ($fst.ContainsKey('KernelLog')) { [bool]$fst.KernelLog } else { $script:BoardKlogActions -ccontains $fact }
      $flimit = if ($fst['TimeoutSec']) { [int]$fst.TimeoutSec } else { 60 }
      $fdevId = if ($fst['InstanceId']) { "$($fst.InstanceId)" } else { $script:BoardGpuId }
      try {
        switch -CaseSensitive ($fact) {
          'run' {
            $fBad = @{ Invalid = $false }
            $fSay = { param($r) if ("$($r.Verdict)" -ceq 'INVALID') { $fBad.Invalid = $true }; & $Say $r }.GetNewClosure()
            $null = if ($fst['WaitFor']) {
              Invoke-BoardWaitStep -Backend $Backend -Spec $Spec -Inst $fInst -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $fSay -Caps $caps
            } else {
              Invoke-BoardRunStep -Backend $Backend -Spec $Spec -Inst $fInst -Facts $Facts -Dir $dir -ProbeRoot $ProbeRoot -Say $fSay -Caps $caps
            }
            if ($fst['Capture']) { Add-BoardCapture $fst "$fbase.txt" $caps }
            if (-not $fBad.Invalid) {
              & $Say (New-BoardLine 'INFO' "$fid.finally" "restore step '$($fInst.Name)' completed")
            }
          }
          'restart-gpu' {
            $r = Restart-BoardGpu -Backend $Backend -KlogFile "$fbase-klog.txt" -Id "$fid.restart"
            Save-BoardLines "$fbase.txt" $r.Lines
            & $Say $r
          }
          'disable-enable' {
            $foff = Get-BoardKlen $Backend
            $raw = Invoke-BoardAgent $Backend 'disable-enable' @('-InstanceIdHex', (ConvertTo-BoardHex $fdevId), '-TimeoutSec', "$flimit") ($flimit + 180)
            & $Say (Save-BoardDeviceStep -Action 'disable-enable' -Raw $raw -File "$fbase.txt" -Id $fid -DevId $fdevId)
            if ($fklog) { Save-BoardKlog $Backend $foff "$fbase-klog.txt" }
          }
          'pnp-check' {
            $foff = if ($fklog) { Get-BoardKlen $Backend } else { $null }
            $raw = Invoke-BoardAgent $Backend 'pnp-check' @('-InstanceIdHex', (ConvertTo-BoardHex $fdevId))
            $want = if ($fst['Status']) { "$($fst.Status)" } else { 'OK' }
            & $Say (Save-BoardDeviceStep -Action 'pnp-check' -Raw $raw -File "$fbase.txt" -Id $fid -DevId $fdevId -Want $want)
            if ($fklog) { Save-BoardKlog $Backend $foff "$fbase-klog.txt" }
          }
          'reboot' {
            $foff = Get-BoardKlen $Backend
            $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File "$fbase.txt" -What "the restore reboot step $fid" -PackageDir "$($Facts['package.dir'])" -Emit $Say
            & $Say (New-BoardLine 'PASS' "$fid.reboot" "the board came back to Windows: $last")
            if ($fklog) { Save-BoardKlog $Backend $foff "$fbase-klog.txt" }
          }
          'linkr-snap' {
            $pic = "$fbase.jpg"
            Remove-Item -LiteralPath $pic -Force -ErrorAction SilentlyContinue
            $t = & $Backend.Snap $pic
            $size = if (Test-Path -LiteralPath $pic) { ([IO.FileInfo]::new($pic)).Length } else { 0 }
            $outLines = @("$t")
            if ($fst.ContainsKey('Judge') -and $fst['Judge'] -is [hashtable]) {
              $jr = Invoke-BoardSnapJudge -Judge $fst['Judge'] -ImagePath $pic -EvidenceDir $dir -InstName "$($fInst.Name)" -Facts $Facts -Vars $caps -ReadScreen $readLocalEv -DebugDir $dir
              $outLines = @("$t") + @($jr.Lines)
            }
            Save-BoardLines "$fbase.txt" $outLines
            if ($fst['Capture']) { Add-BoardCapture $fst "$fbase.txt" $caps }
            & $Say (New-BoardLine 'INFO' "$fid.snap" $(if ($size) { "$size bytes in $(Split-Path $pic -Leaf)" } else { "no picture: $t" }))
          }
          'host-run' {
            $hOk = Invoke-BoardHostRun -Spec $Spec -Inst $fInst -Facts $Facts -Dir $dir -Evidence $Evidence -Say $Say -Caps $caps
            if ($hOk) {
              if ($fst['Capture']) { Add-BoardCapture $fst "$fbase.txt" $caps }
              & $Say (New-BoardLine 'INFO' "$fid.finally" "host restore step '$($fInst.Name)' completed")
            }
          }
        }
      } catch {
        & $Say (New-BoardLine 'INVALID' "$fid.finally" "restore step '$($fInst.Name)' failed: $($_.Exception.Message)")
      }
    }
    # 3. Driver Verifier 复位
    foreach ($drv in $undo) {
      if ($script:BoardLost) {
        & $Say (New-BoardLine 'INVALID' "$pre.verifier.undo" "not reset: the board did not come back after a reboot; run verifier /reset and reboot the board by hand ($drv)")
        continue
      }
      try {
        $rs = Invoke-BoardAgent $Backend 'verifier-reset' @() 120
        $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File (Join-Path $dir 'verifier-undo-reboot.txt') -What "the verifier reset of $pre" -PackageDir "$($Facts['package.dir'])" -Emit $Say
        $q = Invoke-BoardAgent $Backend 'verifier-query' @('-Driver', $drv) 120
        Save-BoardLines (Join-Path $dir 'verifier-undo.txt') (@($rs) + @($q))
        $gone = "$(Get-BoardValue $q 'VERIFIER module=')" -match 'listed=no'
        & $Say (New-BoardLine $(if ($gone) { 'PASS' } else { 'FAIL' }) "$pre.verifier.undo" "$(Get-BoardValue $rs 'VERIFIER ') ; after the reboot ($last) $drv is $(if ($gone) { 'no longer' } else { 'still' }) verified")
      } catch {
        & $Say (New-BoardLine 'INVALID' "$pre.verifier.undo" "the Verifier was not reset: $($_.Exception.Message); run verifier /reset and reboot the board by hand")
      }
    }
  }
}

# ---- 失败转储与调试重跑（切片键 OnFailDump 与 DebugRerun，规则见 board-checks.ps1 文件头） ----
# 按切片 Paths（与文档号前缀）确定失败转储 drvlogs 需要采集的驱动日志流：始终含 gpu、d3d12umd、d3d10umd，
# 路径或模块涉及 hdmirx / hdmirxaud / usbc / idd 时自动带上对应驱动日志。
function Get-BoardDrvLogStreams([hashtable]$Spec) {
  $streams = [Collections.Generic.List[string]]::new()
  foreach ($base in 'gpu', 'd3d12umd', 'd3d10umd') { $streams.Add($base) }
  $paths = @(
    if ($Spec.ContainsKey('File') -and $Spec['File']) { Get-BoardSpecPaths $Spec }
    elseif ($Spec.ContainsKey('Paths')) { @($Spec['Paths'] | ForEach-Object { "$_".Replace('\', '/') }) }
    else { @() }
  )
  $joined = ($paths -join "`n").ToLowerInvariant()
  $mod = "$($Spec['Module'])".ToUpperInvariant()
  if ($joined -match '(^|\n)hdmirx/' -or $mod -like 'HRX-*') { if (-not $streams.Contains('hdmirx')) { $streams.Add('hdmirx') } }
  if ($joined -match '(^|\n)hdmirxaud/' -or $mod -ceq 'HRX-CAP-AUD') { if (-not $streams.Contains('hdmirxaud')) { $streams.Add('hdmirxaud') } }
  if ($joined -match '(^|\n)usbc/' -or $mod -like 'DPA-*') { if (-not $streams.Contains('usbc')) { $streams.Add('usbc') } }
  if ($joined -match '(^|\n)idd/' -or $mod -like 'VDP-*') { if (-not $streams.Contains('idd')) { $streams.Add('idd') } }
  $streams.ToArray()
}

# 解析切片生效的失败转储步骤列表（未写 OnFailDump 且未开 -GlobalDefault 时为空数组，保持不写新键的切片行为完全不变）。
function Get-BoardFailDumpSteps {
  param([hashtable]$Spec, [switch]$GlobalDefault)
  $out = [Collections.Generic.List[hashtable]]::new()
  $addDefault = {
    $out.Add(@{ Action = 'snapshot'; Name = 'snapshot' })
    $out.Add(@{ Action = 'drvlogs'; Name = 'drvlogs' })
  }
  if ($Spec.ContainsKey('OnFailDump')) {
    $raw = $Spec['OnFailDump']
    if ($raw -is [bool]) {
      if ($raw) { & $addDefault }
      return $out.ToArray()
    }
    if ($raw -is [string] -and $raw -ceq 'default') {
      & $addDefault
      return $out.ToArray()
    }
    foreach ($d in @($raw)) {
      if ($d -isnot [hashtable]) { continue }
      $act = if ($d.ContainsKey('Action')) { "$($d['Action'])" } elseif ($d.ContainsKey('Exe')) { 'run' } else { '' }
      if ($act -ceq 'default') { & $addDefault; continue }
      $copy = @{} + $d
      $copy['Action'] = $act
      if (-not $copy.ContainsKey('Name') -or -not "$($copy['Name'])") { $copy['Name'] = $act }
      $out.Add($copy)
    }
    return $out.ToArray()
  }
  if ($GlobalDefault) { & $addDefault }
  $out.ToArray()
}

# 切片开始前为需要 drvlogs 转储的切片打一次驱动日志标记；仅当切片启用了 drvlogs 转储时发一条 drvlogs -Mode mark，
# 标记失败不中断切片正常运行。
function Invoke-BoardDrvLogMark {
  param([hashtable]$Backend, [hashtable]$Spec, [object[]]$DumpSteps)
  $drvSteps = @($DumpSteps | Where-Object { $_ -is [hashtable] -and "$($_['Action'])" -ceq 'drvlogs' })
  if (-not $drvSteps.Count -or $script:BoardLost) { return @() }
  $streams = [Collections.Generic.List[string]]::new()
  foreach ($d in $drvSteps) {
    $list = @(if ($d.ContainsKey('Streams') -and @($d['Streams']).Count) { @($d['Streams']) } else { Get-BoardDrvLogStreams $Spec })
    foreach ($st in $list) { if ($st -and -not $streams.Contains("$st")) { $streams.Add("$st") } }
  }
  if (-not $streams.Count) { return @() }
  try {
    $null = Invoke-BoardAgent $Backend 'drvlogs' @('-Mode', 'mark', '-Name', "$($Spec.Tag)", '-Streams', ($streams -join ',')) 60
  } catch { }
  $streams.ToArray()
}

# 在开发板上运行单条失败转储或调试重跑步骤，输出写入 Dir\OutLeaf；任何异常或超时都不发 FAIL/INVALID，只把状态交给调用方记 INFO。
function Invoke-BoardDumpSingleRun {
  param(
    [hashtable]$Backend,
    [hashtable]$StepDef,
    [string]$Tag,
    [hashtable]$Facts,
    [string]$Dir,
    [string]$OutLeaf,
    [hashtable]$Caps = @{},
    [string]$Arch = ''
  )
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $outFile = Join-Path $Dir $OutLeaf
  $instObj = [pscustomobject]@{ Name = $OutLeaf; Arch = $Arch; Step = $StepDef }
  $vars = Get-BoardStepVars $Facts $instObj $Caps
  $scriptFile = Join-Path $Dir "step-dump-$Tag.ps1"
  # 与单步一致：首行是这一次上传的一次性标记，板端 run-step 照着核对；上传失败时这一步不跑，只记一条 DUMP-NOTE
  # （失败转储不改变切片判定，见本函数头）。
  $nonce = [guid]::NewGuid().ToString('N')
  Save-BoardLines $scriptFile ([string[]](@("#@CRIT-STEP $nonce") + (New-BoardStepScript $StepDef $vars)))
  $putErr = & $Backend.Put $scriptFile "$script:BoardWorkFwd/step-$Tag.ps1"
  if ($putErr) {
    Save-BoardLines $outFile @("DUMP-NOTE the dump step script did not land on the board: $putErr")
    return [pscustomobject]@{ Ok = $false; File = $outFile; Leaf = $OutLeaf; Bytes = 0L; Seconds = [Math]::Round($sw.Elapsed.TotalSeconds, 1); Note = 'upload failed' }
  }
  $limit = if ($StepDef.ContainsKey('TimeoutSec') -and [int]$StepDef['TimeoutSec'] -gt 0) { [int]$StepDef['TimeoutSec'] } else { 90 }
  $sess = if ($StepDef.ContainsKey('Session') -and "$($StepDef['Session'])") { "$($StepDef['Session'])" } else { 'service' }
  $note = ''
  if ($sess -ceq 'console') {
    $viaAgent = $false
    $ag = Initialize-BoardAgent $Backend
    if ($ag.Ok) {
      $r = "$(Get-BoardValue (Invoke-BoardAgentStep $Backend $Tag $limit) 'LC-RUN ')"
      if ($r -like 'ok*') { $viaAgent = $true }
    }
    if ($viaAgent) {
      Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
      & $Backend.Get "$script:BoardWorkFwd/out-$Tag.txt" $outFile
      if (-not (Test-Path -LiteralPath $outFile)) { Save-BoardLines $outFile @('DUMP-NOTE console agent produced no output file'); $note = 'no output file' }
    } else {
      $minutes = [Math]::Max(1, [int][Math]::Ceiling($limit / 60.0))
      $started = Get-BoardValue (Invoke-BoardAgent $Backend 'task-start' @('-Name', $Tag, '-Minutes', "$minutes", '-TimeoutSec', "$limit") 90) 'TASK '
      if ($started -ne 'started') {
        Save-BoardLines $outFile @("DUMP-NOTE console task was not started ($started)")
        $note = "task not started ($started)"
      } else {
        $null = Wait-BoardScheduledTask -Backend $Backend -Name $Tag -LimitSec $limit -PollMs 500
        Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
        & $Backend.Get "$script:BoardWorkFwd/out-$Tag.txt" $outFile
        $body = @(if (Test-Path -LiteralPath $outFile) { [IO.File]::ReadAllLines($outFile) } else { @('DUMP-NOTE console task produced no output file') })
        Save-BoardLines $outFile @($body | Where-Object { "$_" -notmatch '^STEP-START pid=\d+$' })
        $null = Invoke-BoardAgent $Backend 'task-clean' @('-Name', $Tag)
      }
    }
  } else {
    $lines = @(Invoke-BoardAgent $Backend 'run-step' @('-Name', $Tag, '-TimeoutSec', "$limit") ($limit + 60) -Env @{ BOARD_STEP_NONCE = $nonce })
    Save-BoardLines $outFile @($lines | Where-Object { "$_" -notmatch '^STEP-START pid=\d+$' })
    if ($lines -match '^STEP-TIMEOUT |^SSH-TIMEOUT') { $note = 'timed out' }
    elseif ($lines -match '^SSH-FAIL ') { $note = 'no answer over ssh' }
  }
  $sw.Stop()
  $bytes = if (Test-Path -LiteralPath $outFile -PathType Leaf) { ([IO.FileInfo]::new($outFile)).Length } else { 0L }
  [pscustomobject]@{ Ok = ($note -eq ''); File = $outFile; Leaf = $OutLeaf; Bytes = $bytes; Seconds = [Math]::Round($sw.Elapsed.TotalSeconds, 1); Note = $note }
}

# 切片判 FAIL 或 INVALID 后执行失败转储步骤：产出 dump-<步骤名>.txt，只经 Say 记 INFO，绝不改变切片判定，不计入切片预算。
function Invoke-BoardFailDump {
  param(
    [hashtable]$Backend,
    [hashtable]$Spec,
    [hashtable]$Facts,
    [string]$Evidence,
    [scriptblock]$Say,
    [hashtable]$Caps = @{},
    [switch]$GlobalDefault
  )
  $dumpSteps = @(Get-BoardFailDumpSteps -Spec $Spec -GlobalDefault:$GlobalDefault)
  if (-not $dumpSteps.Count -or $script:BoardLost) {
    return [pscustomobject]@{ Ran = $false; Seconds = 0.0; Files = @() }
  }
  $swAll = [Diagnostics.Stopwatch]::StartNew()
  $dir = Join-Path $Evidence $Spec.Dir
  New-Item -ItemType Directory -Force $dir | Out-Null
  $pre = Get-BoardPrefix $Spec
  $files = [Collections.Generic.List[string]]::new()
  foreach ($d in $dumpSteps) {
    $nm = "$($d['Name'])"
    $act = "$($d['Action'])"
    $outLeaf = "dump-$nm.txt"
    $outFile = Join-Path $dir $outLeaf
    $stepSw = [Diagnostics.Stopwatch]::StartNew()
    try {
      switch -CaseSensitive ($act) {
        'snapshot' {
          $snapStep = @{
            Name = $nm; Exe = 'pwsh'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'snapshot')
            Session = 'service'; TimeoutSec = $(if ($d.ContainsKey('TimeoutSec')) { [int]$d['TimeoutSec'] } else { 60 })
          }
          $res = Invoke-BoardDumpSingleRun -Backend $Backend -StepDef $snapStep -Tag "$($Spec.Tag).dump-$nm" -Facts $Facts -Dir $dir -OutLeaf $outLeaf -Caps $Caps
          $files.Add($outLeaf)
          $extra = if ($res.Note) { " ($($res.Note))" } else { '' }
          & $Say (New-BoardLine 'INFO' "$pre.dump.$nm" "failure dump 'snapshot' saved to $outLeaf ($($res.Bytes) bytes, $($res.Seconds) s$extra; verdict unchanged)")
        }
        'drvlogs' {
          $streams = @(if ($d.ContainsKey('Streams') -and @($d['Streams']).Count) { @($d['Streams']) } else { Get-BoardDrvLogStreams $Spec })
          $lim = if ($d.ContainsKey('TimeoutSec') -and [int]$d['TimeoutSec'] -gt 0) { [int]$d['TimeoutSec'] } else { 180 }
          $raw = @(Invoke-BoardAgent $Backend 'drvlogs' @('-Mode', 'fetch', '-Name', "$($Spec.Tag)", '-Streams', ($streams -join ',')) $lim)
          $rendered = [Collections.Generic.List[string]]::new()
          $rendered.Add("# DRVLOGS streams=$($streams -join ',')")
          $curHead = ''
          $logCount = 0
          $doneLine = ''
          foreach ($l in $raw) {
            if ("$l" -match '^DRVTAIL (\S+) (\S+) (.*)$') {
              $curHead = "$l"
              $rendered.Add("=== $l ===")
              continue
            }
            if ("$l" -match '^DRVTAIL-GZ (\S+)$' -and $curHead) {
              $bytes = Expand-BoardGzBase64 $Matches[1]
              if ($null -eq $bytes) {
                $rendered.Add('# DRVTAIL-GZ decode failed')
              } else {
                $txt = [Text.Encoding]::UTF8.GetString($bytes)
                foreach ($dl in $txt.Split("`n")) { $rendered.Add($dl.TrimEnd("`r")) }
              }
              $curHead = ''
              $logCount++
              continue
            }
            if ("$l" -match '^DRVLOGS ') { $doneLine = "$l"; $rendered.Add("$l"); continue }
            if ("$l" -match '^DRVLOG ') { $rendered.Add("$l"); continue }
            if ("$l".Trim()) { $rendered.Add("$l") }
          }
          Save-BoardLines $outFile $rendered.ToArray()
          $files.Add($outLeaf)
          $sz = if (Test-Path -LiteralPath $outFile -PathType Leaf) { ([IO.FileInfo]::new($outFile)).Length } else { 0L }
          $sec = [Math]::Round($stepSw.Elapsed.TotalSeconds, 1)
          $note = if ($doneLine) { $doneLine } else { 'no DRVLOGS footer' }
          & $Say (New-BoardLine 'INFO' "$pre.dump.$nm" "failure dump 'drvlogs' ($($streams -join ',')) saved to $outLeaf ($logCount file(s), $sz bytes, $sec s, $note; verdict unchanged)")
        }
        'run' {
          $res = Invoke-BoardDumpSingleRun -Backend $Backend -StepDef $d -Tag "$($Spec.Tag).dump-$nm" -Facts $Facts -Dir $dir -OutLeaf $outLeaf -Caps $Caps
          $files.Add($outLeaf)
          $extra = if ($res.Note) { " ($($res.Note))" } else { '' }
          & $Say (New-BoardLine 'INFO' "$pre.dump.$nm" "failure dump '$nm' saved to $outLeaf ($($res.Bytes) bytes, $($res.Seconds) s$extra; verdict unchanged)")
        }
      }
    } catch {
      Save-BoardLines $outFile @("DUMP-ERROR $($_.Exception.Message)")
      $files.Add($outLeaf)
      $sec = [Math]::Round($stepSw.Elapsed.TotalSeconds, 1)
      & $Say (New-BoardLine 'INFO' "$pre.dump.$nm" "failure dump '$nm' failed after $sec s (ignored, verdict unchanged): $($_.Exception.Message)")
    }
  }
  $swAll.Stop()
  [pscustomobject]@{ Ran = $true; Seconds = [Math]::Round($swAll.Elapsed.TotalSeconds, 1); Files = $files.ToArray() }
}

# 切片判 FAIL 或 INVALID 后按 DebugRerun 带调试档参数与环境变量重跑指定步骤一次：
# 输出落盘为 dump-debug-<实例>.txt（不覆盖原步骤证据，回放同判），只记 INFO、绝不改变判定，用时单独返回不计入切片预算。
function Invoke-BoardDebugRerun {
  param(
    [hashtable]$Backend,
    [hashtable]$Spec,
    [hashtable]$Facts,
    [string]$Evidence,
    [string]$ProbeRoot,
    [scriptblock]$Say,
    [hashtable]$Caps = @{}
  )
  if (-not $Spec.ContainsKey('DebugRerun') -or $null -eq $Spec['DebugRerun'] -or $script:BoardLost) {
    return [pscustomobject]@{ Ran = $false; Seconds = 0.0; Files = @() }
  }
  $dr = $Spec['DebugRerun']
  $stepName = if ($dr -is [hashtable]) { "$($dr['Step'])" } else { "$dr" }
  $extraArgs = @(if ($dr -is [hashtable] -and $dr.ContainsKey('Args')) { @($dr['Args'] | ForEach-Object { "$_" }) } else { @('-debug') })
  $extraEnv = if ($dr -is [hashtable] -and $dr.ContainsKey('Env') -and $dr['Env'] -is [hashtable]) { $dr['Env'] } else { @{} }
  $overrideTimeout = if ($dr -is [hashtable] -and $dr.ContainsKey('TimeoutSec')) { [int]$dr['TimeoutSec'] } else { 0 }
  $targetStep = @($Spec['Steps'] | Where-Object { $_ -is [hashtable] -and "$($_['Name'])" -ceq $stepName }) | Select-Object -First 1
  if ($null -eq $targetStep) {
    return [pscustomobject]@{ Ran = $false; Seconds = 0.0; Files = @() }
  }
  $swDbg = [Diagnostics.Stopwatch]::StartNew()
  $dir = Join-Path $Evidence $Spec.Dir
  New-Item -ItemType Directory -Force $dir | Out-Null
  $pre = Get-BoardPrefix $Spec
  $files = [Collections.Generic.List[string]]::new()
  # 按架构展开（PerArch 步骤只对板上有的架构各重跑一次；即使原步骤写了 Repeat 也只调试重跑一次）。
  $arches = @(
    if ($targetStep['PerArch']) {
      $have = @($Facts['probe.arches'] | Where-Object { $_ })
      if ($targetStep['Arches']) { @($targetStep['Arches'] | Where-Object { $have -ccontains "$_" }) } else { $have }
    } else { @('') }
  )
  foreach ($ar in $arches) {
    $instName = if ($ar) { "$stepName-$ar" } else { $stepName }
    $outLeaf = "dump-debug-$instName.txt"
    $outFile = Join-Path $dir $outLeaf
    try {
      $stDbg = @{} + $targetStep
      $baseArgs = @($targetStep['Args'] | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })
      $mergedArgs = [Collections.Generic.List[string]]::new()
      foreach ($a in $baseArgs) { $mergedArgs.Add($a) }
      foreach ($ea in $extraArgs) {
        if ($ea -and -not ($baseArgs -ccontains $ea)) { $mergedArgs.Add($ea) }
      }
      $stDbg['Args'] = $mergedArgs.ToArray()
      $envDbg = @{ PROBE_DEBUG = '1'; RK_D3D12_VERBOSE = '1'; RK_UMD_VERBOSE = '1' }
      if ($targetStep['Env'] -is [hashtable]) { foreach ($k in $targetStep['Env'].Keys) { $envDbg[$k] = $targetStep['Env'][$k] } }
      foreach ($k in $extraEnv.Keys) { $envDbg[$k] = $extraEnv[$k] }
      $stDbg['Env'] = $envDbg
      if ($overrideTimeout -gt 0) { $stDbg['TimeoutSec'] = $overrideTimeout }
      if ($targetStep['Upload']) {
        $rel = "$($targetStep['Upload'])".Replace('{arch}', $ar)
        $why = Copy-BoardUploadFromPackage $Backend $Facts $rel
        if ($why) {
          Save-BoardLines $outFile @("DEBUG-RERUN-SKIP upload not in the package: $why")
          $files.Add($outLeaf)
          & $Say (New-BoardLine 'INFO' "$pre.dump.debug.$instName" "debug rerun of '$instName' skipped: $why; verdict unchanged")
          continue
        }
      }
      $kMark = if ($targetStep['KernelLog']) { try { Get-BoardKlen $Backend } catch { $null } } else { $null }
      $res = Invoke-BoardDumpSingleRun -Backend $Backend -StepDef $stDbg -Tag "$($Spec.Tag).dbg-$instName" -Facts $Facts -Dir $dir -OutLeaf $outLeaf -Caps $Caps -Arch $ar
      $files.Add($outLeaf)
      $kNote = ''
      if ($null -ne $kMark) {
        $kLeaf = "dump-debug-$instName-klog.txt"
        try {
          Save-BoardKlog $Backend $kMark (Join-Path $dir $kLeaf)
          $files.Add($kLeaf)
          $kNote = ", $kLeaf"
        } catch { }
      }
      $extra = if ($res.Note) { ", $($res.Note)" } else { '' }
      & $Say (New-BoardLine 'INFO' "$pre.dump.debug.$instName" "debug rerun of '$instName' (extra args: $($extraArgs -join ' '); PROBE_DEBUG=1, RK_D3D12_VERBOSE=1, RK_UMD_VERBOSE=1) took $($res.Seconds) s (not counted in slice budget); saved $outLeaf$kNote ($($res.Bytes) bytes$extra; verdict unchanged)")
    } catch {
      Save-BoardLines $outFile @("DEBUG-RERUN-ERROR $($_.Exception.Message)")
      $files.Add($outLeaf)
      & $Say (New-BoardLine 'INFO' "$pre.dump.debug.$instName" "debug rerun of '$instName' failed (ignored, verdict unchanged): $($_.Exception.Message)")
    }
  }
  $swDbg.Stop()
  [pscustomobject]@{ Ran = $true; Seconds = [Math]::Round($swDbg.Elapsed.TotalSeconds, 1); Files = $files.ToArray() }
}

# ---- 开关账本（规则见文件头） ----
# 账本文件的路径：板锁目录同级的 switch-ledger.txt，各工作树经同一把板锁共用这一份。
function Get-BoardSwitchLedgerPath([string]$LockDir) { Join-Path (Split-Path $LockDir -Parent) 'switch-ledger.txt' }
# 记下这一批的账本路径（board-run.ps1 取到锁之后调一次）：Invoke-BoardReboot 回不来时按它救回。
function Set-BoardSwitchLedger([string]$Path) { $script:BoardLedger = "$Path" }
# 读账本：每行六栏，制表符相隔：Scope（P 或 C）、值名、原值（absent 或 0x…）、设的值、Restart、写入它的运行（证据目录）。
# 文件不在时为空表；栏数不对的行抛出异常，写明行号与原文（账本只由本文件写，坏行说明文件被改过）。
function Read-BoardSwitchLedger([string]$Path) {
  if (-not $Path -or -not (Test-Path -LiteralPath $Path)) { return @() }
  $n = 0
  @(foreach ($l in [IO.File]::ReadAllLines($Path)) {
    $n++
    if (-not $l) { continue }
    $c = $l -split "`t"
    if ($c.Count -ne 6 -or $c[0] -cnotmatch '^[PC]$' -or $c[2] -cnotmatch '^(absent|0x[0-9a-f]+)$') {
      throw "switch ledger ${Path}:${n} is '$l', want '<P|C><TAB><name><TAB><absent|0x...><TAB><value><TAB><restart><TAB><run>'"
    }
    [pscustomobject]@{ Scope = $c[0]; Name = $c[1]; Was = $c[2]; Set = $c[3]; Restart = $c[4]; Run = $c[5] }
  })
}
function Save-BoardSwitchLedger([string]$Path, [object[]]$Rows) {
  if (-not @($Rows).Count) { if (Test-Path -LiteralPath $Path) { Remove-Item -LiteralPath $Path -Force }; return }
  New-Item -ItemType Directory -Force (Split-Path $Path -Parent) | Out-Null
  [IO.File]::WriteAllLines($Path, [string[]]@($Rows | ForEach-Object { @($_.Scope, $_.Name, $_.Was, $_.Set, $_.Restart, $_.Run) -join "`t" }))
}
# 组首改开关之前记一行；同一个开关已在账本里时不记（保留最早的原值）。
function Add-BoardSwitchLedger([string]$Path, [string]$Scope, [string]$Name, [string]$Was, [string]$Set, [string]$Restart, [string]$Run) {
  if (-not $Path) { return }
  $rows = @(Read-BoardSwitchLedger $Path)
  if (@($rows | Where-Object { $_.Scope -ceq $Scope -and $_.Name -ceq $Name }).Count) { return }
  Save-BoardSwitchLedger $Path (@($rows) + [pscustomobject]@{ Scope = $Scope; Name = $Name; Was = $Was; Set = $Set; Restart = "$Restart"; Run = $Run })
}
# 组末还原读回等于 Was 时调用：账本里这一项的原值也是 Was 时删掉；不是（账本记的是更早的原值，Was 是残留）时留着。
function Remove-BoardSwitchLedger([string]$Path, [string]$Scope, [string]$Name, [string]$Was) {
  if (-not $Path) { return }
  $rows = @(Read-BoardSwitchLedger $Path)
  Save-BoardSwitchLedger $Path @($rows | Where-Object { -not ($_.Scope -ceq $Scope -and $_.Name -ceq $Name -and $_.Was -ceq $Was) })
}
# 失联救回（规则见文件头）：按账本轮询开发板，ssh 一应答就先把原值写回、读回相符后删掉账本行，再重启一次并等稳定
# 开机。返回真表示开发板已回来且账本已清空，调用方可以照常发命令；账本为空（没有文件或没有行）时不动开发板、返回假，
# 与从前一样。等不到应答、写回一直不符或重启之后起不来时置 $script:BoardLost 并写一行 INVALID
# run.switch.rescue，列出还要手工改回的项；返回假。
#   Path 不给时取 $script:BoardLedger（board-run.ps1 用 Set-BoardSwitchLedger 记下的那一份）。
#   What 写是哪一次运行欠下的开关，进结果行原文。TimeoutSec 与 PollMs 缺省取 $script:BoardRescueSeconds 与
#   $script:BoardRescuePollMs；轮询与时限走 Get-BoardNowMs/Wait-BoardMs，自测的模拟时钟不用真等 15 分钟。
#   写回只用板上代理的 rval/swset/swdel（只写注册表，不要求会话 1、不重启 GPU 设备）。救回里会调 Invoke-BoardReboot，
#   它回不来时又要救回，因此 $script:BoardRescueActive 为真时这一层不再套。
function Invoke-BoardSwitchRescue {
  param(
    [hashtable]$Backend,
    [string]$Path = '',
    [scriptblock]$Emit = $null,
    [string]$What = 'this run',
    [int]$TimeoutSec = 0,
    [int]$PollMs = 0,
    [string]$AgentFile = '',
    [string]$PackageDir = ''
  )
  if (-not $Path) { $Path = $script:BoardLedger }
  if (-not $Path) { return $false }
  $rows = @(Read-BoardSwitchLedger $Path)
  if (-not $rows.Count) { return $false }
  if ($script:BoardRescueActive) { return $false }
  if (-not $AgentFile) { $AgentFile = Join-Path $script:BoardExecRoot 'tools\board\board-agent.ps1' }
  $seconds = if ($TimeoutSec -gt 0) { $TimeoutSec } else { $script:BoardRescueSeconds }
  $limit = [Math]::Max(1, $seconds) * 1000
  $poll = if ($PollMs -gt 0) { $PollMs } else { $script:BoardRescuePollMs }
  $names = @($rows | ForEach-Object { "$(if ($_.Scope -ceq 'C') { 'ClassKey' } else { 'Parameters' })\$($_.Name)" })
  $t0 = Get-BoardNowMs $Backend
  $why = 'the board did not answer'
  $rounds = 0
  $script:BoardRescueActive = $true
  try {
    while ($true) {
      $rounds++
      if (Test-BoardReach -Backend $Backend) {
        # 开发板应答：先传一次板上代理（开机之后板上的那两份可能不在了），再按账本把原值写回。
        $mk = @(Install-BoardAgent $Backend $AgentFile)
        if (@($mk | Where-Object { "$_" -match '^MKDIR ok' }).Count) {
          $left = 0
          $why = 'the switches could not be written back'
          foreach ($e in @(Read-BoardSwitchLedger $Path)) {
            $where = "$(if ($e.Scope -ceq 'C') { 'ClassKey' } else { 'Parameters' })\$($e.Name)"
            try {
              $back = if ($e.Was -ceq 'absent') { Invoke-BoardAgent $Backend 'swdel' @('-Scope', $e.Scope, '-Name', $e.Name) }
              else { Invoke-BoardAgent $Backend 'swset' @('-Scope', $e.Scope, '-Name', $e.Name, '-Value', "$([Convert]::ToInt64($e.Was, 16))") }
              $now = Get-BoardValue $back 'RVAL '
              if ($now -ceq $e.Was) { Remove-BoardSwitchLedger $Path $e.Scope $e.Name $e.Was; continue }
              $left++
              $why = "switch $where was set back to $($e.Was) but reads back '$now'"
            } catch {
              $left++
              $why = "switch $where could not be set back to $($e.Was) ($($_.Exception.Message -replace '^INVALID: ', ''))"
            }
          }
          # 账本清空之后照常重启一次并等稳定开机（会话 1 已登录、GPU 与显示驱动问题码 0）。
          if (-not $left) {
            try {
              $file = Join-Path (Split-Path $Path -Parent) 'switch-rescue-reboot.txt'
              $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File $file -What "the rescue of the switches of $What" -PackageDir $PackageDir
              $script:BoardRescueLast = "$last"
              # 开发板回来了：清掉失联标记，调用方（组末还原、核账本、重启之后的步骤）照常发命令。
              $script:BoardLost = $false
              if ($Emit) {
                & $Emit (New-BoardLine 'INFO' 'run.switch.rescue' "the board did not come back to Windows after a reboot; the $($rows.Count) switch(es) of the ledger ($($names -join ', ')) were set back to their values first ($($what): only the registry was written, session 1 was not needed and the GPU device was not restarted), the ledger is empty; the board then came back: $last")
              }
              return $true
            } catch {
              $m = "$($_.Exception.Message)"
              $why = $m -replace '^INVALID: ', ''
              # 重启命令已经发出、板子就是起不来（exit 1 超时、2 进了 Armbian、124 卡住）：开关已经写回，再发一次同样
              # 救不回同一件事，交给人工处理。只有"连不上、命令没发出"（exit 3）才在窗口里等下一次开机的那 30～60 秒。
              if ($m -notmatch 'reboot-wait exit 3') { break }
            }
          }
        } else {
          $why = "the board answered but the agent could not be put on it ($(@($mk | Select-Object -First 1)))"
        }
      }
      if ((Get-BoardNowMs $Backend) - $t0 -ge $limit) { break }
      Wait-BoardMs $Backend $poll
    }
  } finally {
    $script:BoardRescueActive = $false
  }
  # 等不到应答（或写回、重启一直不成功）：才置失联，结果行分开写“没写回去”与“写回去了但板子还是没回来”，
  # 并写明账本里还要手工改回的项（或账本已经是空的）。
  $script:BoardLost = $true
  if ($Emit) {
    $keep = @(Read-BoardSwitchLedger $Path | ForEach-Object { "$(if ($_.Scope -ceq 'C') { 'ClassKey' } else { 'Parameters' })\$($_.Name) back to '$($_.Was)'" })
    $what2 = if ($keep.Count) { "the switches written by $($What) could not be set back" }
              else { "the switches written by $($What) were set back, but the board did not come back to Windows" }
    $told = if ($keep.Count) { "; set $($keep -join '; ') by hand before the board is rebooted" } else { "; the switch ledger $Path is empty" }
    & $Emit (New-BoardLine 'INVALID' 'run.switch.rescue' "${what2} within $([int]($limit / 1000)) s ($rounds attempt(s), each with a connect timeout of a few seconds): $why$told")
  }
  return $false
}

# 核账本：账本里每个开关读一次当前值；等于原值的删掉不报，不等的复位到原值并读回，记一行 INFO run.switch.<值名>，原文以
# WARN switch <Scope>\<值名> left set to <当前值> 开头，写明是哪次运行写的、原值与设的值、复位之后的读回。复位读回不符或
# 读不出时这一项留在账本里，结果行写明要手工改回的值：When 为 start 时判 INVALID（这次运行的开发板状态不对，切片的读数
# 不能用），为 end 时仍记 INFO（本批的读数在复位之前已取完，下一次运行开头再核）。复位了 Restart 为 gpu-device 的开关时
# 重启一次 GPU 设备，结果记 run.switch.restart（驱动只在设备重启时读开关）；Restart 为 reboot 的写明要等下一次整板重启。
# 那次重启的内核日志写到 KlogFile。开发板已回不来（$script:BoardLost）时先按账本救一次（Invoke-BoardSwitchRescue）：开关
# 没还原就等不到能发重启的开机；救不回来时不发命令，账本原样留给下一次运行。
function Repair-BoardSwitchLedger {
  param([hashtable]$Backend, [string]$Path, [scriptblock]$Emit, [ValidateSet('start', 'end')][string]$When, [string]$KlogFile)
  $rows = @(Read-BoardSwitchLedger $Path)
  if (-not $rows.Count) { return }
  if ($script:BoardLost) {
    $null = Invoke-BoardSwitchRescue -Backend $Backend -Path $Path -Emit $Emit -What 'the run that wrote them'
    if ($script:BoardLost) { return }
    # 救回已经把写回成功的行删掉了：只核还留着的那几项。
    $rows = @(Read-BoardSwitchLedger $Path)
    if (-not $rows.Count) { return }
  }
  $keep = [Collections.Generic.List[object]]::new()
  $restart = $false
  $failV = if ($When -ceq 'start') { 'INVALID' } else { 'INFO' }
  foreach ($e in $rows) {
    $where = "$(if ($e.Scope -ceq 'C') { 'ClassKey' } else { 'Parameters' })\$($e.Name)"
    $id = "run.switch.$($e.Name)"
    try {
      $cur = Get-BoardValue (Invoke-BoardAgent $Backend 'rval' @('-Scope', $e.Scope, '-Name', $e.Name)) 'RVAL '
      if ($cur -ceq $e.Was) { continue }
      $head = "WARN switch $where left set to $cur (written by the Switches of the run $($e.Run): it was $($e.Was) before, set to $($e.Set))"
      $back = if ($e.Was -ceq 'absent') { Invoke-BoardAgent $Backend 'swdel' @('-Scope', $e.Scope, '-Name', $e.Name) }
      else { Invoke-BoardAgent $Backend 'swset' @('-Scope', $e.Scope, '-Name', $e.Name, '-Value', "$([Convert]::ToInt64($e.Was, 16))") }
      $now = Get-BoardValue $back 'RVAL '
      if ($now -ceq $e.Was) {
        $after = if ($e.Restart -ceq 'reboot') { '; it takes effect with the next reboot of the board' } else { '' }
        & $Emit (New-BoardLine 'INFO' $id "${head}; reset to $($e.Was), reads back $now$after")
        if ($e.Restart -ceq 'gpu-device') { $restart = $true }
      } else {
        $keep.Add($e)
        & $Emit (New-BoardLine $failV $id "${head}; the reset to $($e.Was) reads back '$now'; set $where back to '$($e.Was)' by hand")
      }
    } catch {
      $keep.Add($e)
      & $Emit (New-BoardLine $failV $id "switch $where could not be checked against the ledger ($($_.Exception.Message -replace '^INVALID: ', '')); set it back to '$($e.Was)' by hand if it differs")
    }
  }
  Save-BoardSwitchLedger $Path $keep.ToArray()
  if ($restart) { & $Emit (Restart-BoardGpu -Backend $Backend -KlogFile $KlogFile -Id 'run.switch.restart') }
}

# 合用一次整板重启的几个切片（切片键 RebootShare，规则见 board-checks.ps1 文件头）：同一组里键（Get-BoardRebootShareKey）
# 相同的切片，按运行次序。参数同 Invoke-BoardGroupRun，Mark 是组首重启之后的内核日志标记。
#   1. 各片依次：同批已判不满足的前提（Carry）与 OnlyIfFail 跳过的只记 SKIP；其余运行重启那一步之前的步骤（pre 段）。前提没有取到的一片不再运行后面的
#      步骤，不算进这次重启（它的判定只有前提那一行）。
#   有一步在板上结束不了（$script:BoardStopGroup，见文件头）时同组照切片自己重启时的口径：后面的切片一步不运行，这次
#   重启不发出，已运行完 pre 段的切片与之后要运行 post 段的切片各记一行 INVALID <前缀>.steps.stopped。
#   2. 还有要重启的切片时整板重启一次。过程原文写进第一片的 <重启的步骤>.txt，取内核日志时写进第一片要它的切片的
#      -klog.txt，再复制给每一片（各片重启那一步的名字可以不同）；每片另写开机记录 <重启的步骤>-boot.txt：首行
#      REBOOT-SHARE share=<名> slices=<参加重启的切片,…> pre=<这一片 pre 段运行到的步骤实例,…|none>，其后是 reboot-wait.sh
#      的 previous boot 与 WINDOWS UP 两行原文；每片记一行 PASS <前缀>.<重启的步骤>.reboot。回不来时与重启动作一样抛出
#      BoardInvalid，整次运行停下。
#   3. 各片依次运行重启之后的步骤（post 段，内核日志从重启之前的标记读起）并判定，按 Seconds 比对预算。用时是这一片
#      两段步骤的用时加上重启用时的平分（参加重启的切片各一份）。
function Invoke-BoardRebootShare {
  param([hashtable]$Backend, [object[]]$Slices, [hashtable]$Facts, [string]$Evidence, [string]$ProbeRoot, [string]$AgentFile,
    [scriptblock]$Emit, [scriptblock]$Judge, [hashtable]$State, [hashtable]$Seconds = @{}, [scriptblock]$ShouldRun = $null,
    [scriptblock]$SkipJudge = $null, $Mark = $null, [scriptblock]$GetVerdict = $null,
    [hashtable]$DumpSeconds = @{}, [hashtable]$DebugSeconds = @{}, [switch]$GlobalFailDump)
  $runs = [Collections.Generic.List[object]]::new()
  foreach ($s in $Slices) {
    if ($State['Progress']) { & $State.Progress $s.Key 'pre' }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $one = [string[]]@($s.Key)
    $sliceSay = { param($r) & $Emit $r $one }.GetNewClosure()
    $part = @{ Side = 'pre'; Caps = @{}; Pre = @(); Stopped = $false; Skipped = $false; Mark = $null }
    $dumpSteps = @(Get-BoardFailDumpSteps -Spec $s -GlobalDefault:$GlobalFailDump)
    $line = Get-BoardCarrySkip -Spec $s -State $State
    if (-not $line) {
      $skipWhy = if ($ShouldRun) { & $ShouldRun $s } else { '' }
      if ($skipWhy) { $line = New-BoardLine 'SKIP' "$(Get-BoardPrefix $s).onlyif" $skipWhy }
    }
    if ($line) {
      & $Emit $line $one
      if ($SkipJudge) { & $SkipJudge $s $line }
      $part.Stopped = $true; $part.Skipped = $true
    } elseif ($script:BoardStopGroup) {
      & $sliceSay (New-BoardLine 'INVALID' "$(Get-BoardPrefix $s).steps.stopped" "no step of this slice ran: a step of an earlier slice of this group could not be ended on the board, so its processes may still be running")
      $part.Stopped = $true
    } else {
      if ($dumpSteps.Count) { $null = Invoke-BoardDrvLogMark -Backend $Backend -Spec $s -DumpSteps $dumpSteps }
      Invoke-BoardSliceSteps -Backend $Backend -Spec $s -Facts $Facts -Evidence $Evidence -ProbeRoot $ProbeRoot -AgentFile $AgentFile -Say $sliceSay -Mark $Mark -State $State -Part $part
    }
    $runs.Add([pscustomobject]@{ Spec = $s; Part = $part; Say = $sliceSay; Keys = $one; Secs = $sw.Elapsed.TotalSeconds; DumpSteps = $dumpSteps })
  }
  $go = @($runs | Where-Object { -not $_.Part.Stopped })
  # 重启之前有一步在板上结束不了：这次重启与其后的步骤都不运行（同切片自己的重启那一步不再发出）。
  if ($go.Count -and $script:BoardStopGroup) {
    foreach ($g in $go) {
      & $g.Say (New-BoardLine 'INVALID' "$(Get-BoardPrefix $g.Spec).steps.stopped" "the reboot and the steps after it did not run: a step of this group could not be ended on the board, so its processes may still be running")
      $g.Part.Stopped = $true
    }
    $go = @()
  }
  $off = $null
  $share = 0.0
  if ($go.Count) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $keys = @($go | ForEach-Object { "$($_.Spec.Key)" })
    $rbName = { param($s) "$(@(@($s.Steps) | Where-Object { $null -ne $_ -and "$($_['Action'])" -ceq 'reboot' })[0].Name)" }
    $wantKlog = { param($s) $st = @(@($s.Steps) | Where-Object { $null -ne $_ -and "$($_['Action'])" -ceq 'reboot' })[0]; if ($st.ContainsKey('KernelLog')) { [bool]$st.KernelLog } else { $true } }
    $first = $go[0].Spec
    $file = Join-Path (Join-Path $Evidence $first.Dir) "$(& $rbName $first).txt"
    $who = if ($keys.Count -gt 1) { "the reboot shared by $($keys -join ', ') (RebootShare '$($first.RebootShare)')" } else { "the reboot step $(Get-BoardPrefix $first).$(& $rbName $first)" }
    if ($State['Progress']) { & $State.Progress '' 'reboot' }
    $off = Get-BoardKlen $Backend
    $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File $file -What $who -PackageDir "$($Facts['package.dir'])" -Emit $Emit
    $kSrc = $null
    $kFirst = @($go | Where-Object { & $wantKlog $_.Spec } | Select-Object -First 1)
    if ($kFirst.Count) {
      $kSrc = Join-Path (Join-Path $Evidence $kFirst[0].Spec.Dir) "$(& $rbName $kFirst[0].Spec)-klog.txt"
      Save-BoardKlog $Backend $off $kSrc
    }
    $boot = @([IO.File]::ReadAllLines($file) | Where-Object { $_ -match '^(previous boot |WINDOWS UP: )' })
    $with = if ($keys.Count -gt 1) { "; one reboot for $($keys -join ', ') (RebootShare '$($first.RebootShare)')" } else { '' }
    foreach ($g in $go) {
      $base = Join-Path (Join-Path $Evidence $g.Spec.Dir) (& $rbName $g.Spec)
      if ("$base.txt" -ne $file) { Copy-Item -LiteralPath $file -Destination "$base.txt" -Force }
      if ($kSrc -and (& $wantKlog $g.Spec) -and "$base-klog.txt" -ne $kSrc -and (Test-Path -LiteralPath $kSrc)) { Copy-Item -LiteralPath $kSrc -Destination "$base-klog.txt" -Force }
      $ran = if (@($g.Part.Pre).Count) { @($g.Part.Pre) -join ',' } else { 'none' }
      Save-BoardLines "$base-boot.txt" (@("REBOOT-SHARE share=$($g.Spec.RebootShare) slices=$($keys -join ',') pre=$ran") + $boot)
      & $g.Say (New-BoardLine 'PASS' "$(Get-BoardPrefix $g.Spec).$(& $rbName $g.Spec).reboot" "the board came back to Windows: $last$with")
    }
    $share = $sw.Elapsed.TotalSeconds / $go.Count
  }
  foreach ($r in $runs) {
    if ($State['Progress']) { & $State.Progress $r.Spec.Key 'post' }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    if (-not $r.Part.Stopped) {
      if ($script:BoardStopGroup) {
        & $r.Say (New-BoardLine 'INVALID' "$(Get-BoardPrefix $r.Spec).steps.stopped" "the steps after the reboot did not run: a step of this group could not be ended on the board, so its processes may still be running")
      } else {
        $r.Part.Side = 'post'
        Invoke-BoardSliceSteps -Backend $Backend -Spec $r.Spec -Facts $Facts -Evidence $Evidence -ProbeRoot $ProbeRoot -AgentFile $AgentFile -Say $r.Say -Mark $off -State $State -Part $r.Part
      }
    }
    if (-not $r.Part.Skipped) { & $Judge $r.Spec }
    $Seconds[$r.Spec.Key] = [Math]::Round($r.Secs + $sw.Elapsed.TotalSeconds + $(if ($r.Part.Stopped) { 0 } else { $share }), 1)
    $over = New-BoardBudgetLine $r.Spec $Seconds[$r.Spec.Key]
    if ($over) { & $Emit $over $r.Keys }
    if (-not $r.Part.Skipped -and -not $script:BoardLost -and -not $script:BoardStopGroup -and ($r.DumpSteps.Count -or $r.Spec.ContainsKey('DebugRerun'))) {
      $sv = if ($GetVerdict) { "$(& $GetVerdict $r.Spec)" } else { '' }
      if ($sv -ceq 'FAIL' -or $sv -ceq 'INVALID') {
        if ($r.DumpSteps.Count) {
          $fd = Invoke-BoardFailDump -Backend $Backend -Spec $r.Spec -Facts $Facts -Evidence $Evidence -Say $r.Say -Caps $r.Part.Caps -GlobalDefault:$GlobalFailDump
          if ($fd.Ran) { $DumpSeconds[$r.Spec.Key] = $fd.Seconds }
        }
        if ($r.Spec.ContainsKey('DebugRerun')) {
          $dr = Invoke-BoardDebugRerun -Backend $Backend -Spec $r.Spec -Facts $Facts -Evidence $Evidence -ProbeRoot $ProbeRoot -Say $r.Say -Caps $r.Part.Caps
          if ($dr.Ran) { $DebugSeconds[$r.Spec.Key] = $dr.Seconds }
        }
      }
    }
  }
}

# 运行一组开关相同的切片。Slices 是 Import-BoardSpec 给出的切片（按运行次序）；Emit 是脚本块，参数（结果行，切片的 Key 列表），
# 组的开关、重启与还原行归属组内全部切片；Judge 是脚本块，参数（切片），在该切片的步骤之后立即判定。
# State 是整次运行共用的哈希表：Pending 是欠下的 GPU 设备重启的列表，每项 Id（结果行编号 <前缀>.restart.off）、
# Keys（归属的切片）、File（补做时内核日志的文件）；规则见文件头。Seconds 收集各切片的用时（秒）。
# ShouldRun 是脚本块，参数（切片），返回空串表示照常运行，返回一句原因表示这一片不运行（切片键 OnlyIfFail：
# 同批指定的切片通过时只记一行 SKIP 与它）；SkipJudge 是脚本块，参数（切片，那一行 SKIP），把这一行记进判据行，
# 切片因此判 INVALID、skipped 为真（没有在开发板上判过）。同批已判不满足的前提（Capture 的 Carry，Get-BoardCarrySkip）
# 拦下的切片同样只记一行 SKIP 并交给 SkipJudge；组里每一片都被拦下时不写开关、不重启。
# 每片跑完按切片键 Seconds 比对用时，超出时另记一行 INFO '<前缀>.budget'（OVER-BUDGET，只记不判）。
# 写了 RebootShare 的切片按键合用一次整板重启（Invoke-BoardRebootShare），没写的逐片运行。
# 还原放在 finally 里，步骤中途抛出任何异常（取证失效、板上无回答、本程序自身的错误）都先还原开关再把异常交给调用方；
# 每一项还原各自捕获异常，一项失败不影响其余各项。还原读回的值与原值不同是开发板环境的问题，不是被测驱动的问题，
# 结果行判 INVALID，原文写明原值，供手工还原。
function Invoke-BoardGroupRun {
  param([hashtable]$Backend, [object[]]$Slices, [hashtable]$Facts, [string]$Evidence, [string]$ProbeRoot, [string]$AgentFile,
    [scriptblock]$Emit, [scriptblock]$Judge, [hashtable]$State, [switch]$NextRestarts, [hashtable]$Seconds = @{},
    [scriptblock]$ShouldRun = $null, [scriptblock]$SkipJudge = $null, [string]$Ledger = '',
    [scriptblock]$GetVerdict = $null, [hashtable]$DumpSeconds = @{}, [hashtable]$DebugSeconds = @{}, [switch]$GlobalFailDump)
  $first = $Slices[0]
  $pre = Get-BoardPrefix $first
  $keys = [string[]]@($Slices | ForEach-Object { $_.Key })
  $dir = Join-Path $Evidence $first.Dir
  New-Item -ItemType Directory -Force $dir | Out-Null
  $what = if ($Slices.Count -gt 1) { 'group' } elseif ($first.Schema -eq 2) { 'slice' } else { 'module' }
  $say = { param($r) & $Emit $r $keys }.GetNewClosure()
  $orig = [Collections.Generic.List[object]]::new()
  $restart = $false
  $reboot = $false
  $go = $true
  $mark = $null
  # 上一组留下的“这一步结束不了”不带进这一组。
  $script:BoardStopGroup = $false
  # 组里每一片都被同批已判不满足的前提（Capture 的 Carry）拦下时不写开关、不重启：下面逐片只记那一行 SKIP。
  $carried = @($Slices | Where-Object { Get-BoardCarrySkip -Spec $_ -State $State }).Count -eq $Slices.Count
  $switches = @(if ($carried) { @() } else { @($first['Switches']) | Where-Object { $null -ne $_ } })
  $swDefaults = Get-BoardSwitchDefaults $(if ($first.ContainsKey('File') -and $first['File']) { "$($first['File'])" } else { '' })
  $wantRestart = @($switches | Where-Object { $_['Restart'] -ceq 'gpu-device' }).Count -gt 0
  $wantReboot = @($switches | Where-Object { $_['Restart'] -ceq 'reboot' }).Count -gt 0
  $refsRebootKlog = @($Slices | Where-Object { Test-BoardSliceRefsGroupRestartKlog $_ 'reboot' }).Count -gt 0
  $refsRestartKlog = @($Slices | Where-Object { Test-BoardSliceRefsGroupRestartKlog $_ 'gpu-device' }).Count -gt 0
  $copyGroupKlog = {
    param([string]$Leaf)
    $srcFile = Join-Path $dir $Leaf
    if (-not (Test-Path -LiteralPath $srcFile -PathType Leaf)) { return }
    foreach ($sl in $Slices) {
      $sDir = Join-Path $Evidence $sl.Dir
      if ($sDir -ceq $dir) { continue }
      New-Item -ItemType Directory -Force $sDir | Out-Null
      Copy-Item -LiteralPath $srcFile -Destination (Join-Path $sDir $Leaf) -Force
    }
  }
  # 开发板已判卡死（$script:BoardWedged，见文件头）：这一组不写开关、不重启、不运行任何步骤，每片记一行 INVALID 后照常判定。
  if ($script:BoardWedged) {
    foreach ($s in $Slices) {
      $one = [string[]]@($s.Key)
      & $Emit (New-BoardLine 'INVALID' "$(Get-BoardPrefix $s).board.wedged" "not run: the board is wedged since $script:BoardWedged; nothing was sent to the board for this slice") $one
      & $Judge $s
      $Seconds[$s.Key] = 0
    }
    return
  }
  try {
    # 开关：先读原值，读不出就不改；已等于目标值（含 absent 匹配已知缺省值）时跳过写入、重启与还原。
    foreach ($w in $switches) {
      if ($null -eq $w) { continue }
      $scope = if ($w['Scope'] -ceq 'ClassKey') { 'C' } else { 'P' }
      $was = Get-BoardValue (Invoke-BoardAgent $Backend 'rval' @('-Scope', $scope, '-Name', $w.Name)) 'RVAL '
      if ("$was" -notmatch '^(absent|0x[0-9a-f]+)$') { & $say (New-BoardLine 'INVALID' "$pre.switch.$($w.Name)" "the original value could not be read ('$was'); nothing was changed, the $what was not run"); $go = $false; break }
      $atTarget = Test-BoardSwitchAtTarget -Switch $w -CurrentValue "$was" -Defaults $swDefaults
      if ($atTarget.AtTarget) {
        & $say (New-BoardLine 'INFO' "$pre.switch.$($w.Name)" "already at $($w.Value) ($($atTarget.Why); skipped write and restore)")
        continue
      }
      $orig.Add([pscustomobject]@{ Scope = $scope; Name = $w.Name; Was = $was })
      # 先记账本再写：写到一半被强行结束时，账本里已有这一项，下一次运行开头按它复位。
      Add-BoardSwitchLedger $Ledger $scope $w.Name $was "$($w.Value)" "$($w['Restart'])" $Evidence
      $now = Get-BoardValue (Invoke-BoardAgent $Backend 'swset' @('-Scope', $scope, '-Name', $w.Name, '-Value', "$([long]$w.Value)")) 'RVAL '
      # 写过就可能改了值：重启标志先记下，组末还原之后照常重启，板上的状态与注册表一致。
      if ($w['Restart'] -ceq 'gpu-device') { $restart = $true }
      if ($w['Restart'] -ceq 'reboot') { $reboot = $true }
      # 读回按 REG_DWORD 的 32 位无符号值比较（board-agent.ps1 的 rval 以这种写法回答）；负的 Value 对应其补码。
      # 不符时开关没有按判据生效，该组的结果不能归因于这个开关：不运行，判 INVALID，组末照常还原。
      $want = '0x{0:x}' -f ([long]$w.Value -band 0xFFFFFFFFL)
      if ("$now" -cne $want) {
        & $say (New-BoardLine 'INVALID' "$pre.switch.$($w.Name)" "set to $($w.Value) but reads back '$now', want '$want' (was $was): the switch did not take effect, the $what was not run")
        $go = $false; break
      }
      if ($scope -ceq 'P' -and $null -ne $Facts) { $Facts["switch.$($w.Name)"] = "$now" }
      & $say (New-BoardLine 'INFO' "$pre.switch.$($w.Name)" "set to $($w.Value) (was $was, reads back $now)")
    }
    if ($go -and ($reboot -or ($wantReboot -and $refsRebootKlog))) {
      # 整板重启让开关生效，同时代替 GPU 设备重启与上一组欠下的重启。回不来时抛出 BoardInvalid，finally 写出手工还原的项。
      $off = Get-BoardKlen $Backend
      $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File (Join-Path $dir 'reboot-on.txt') -What "setting the switches of $pre" -PackageDir "$($Facts['package.dir'])" -Emit $say
      Save-BoardKlog $Backend $off (Join-Path $dir 'reboot-on-klog.txt')
      & $copyGroupKlog 'reboot-on-klog.txt'
      & $say (New-BoardLine 'PASS' "$pre.reboot.on" "the board came back to Windows after setting the switches: $last")
      Resolve-BoardPendingRestart -State $State -Emit $Emit -By "the reboot after setting the switches of $pre ($pre.reboot.on)"
      $mark = $off
    } elseif ($go -and ($restart -or ($wantRestart -and $refsRestartKlog))) {
      $r = Restart-BoardGpu -Backend $Backend -KlogFile (Join-Path $dir 'restart-on-klog.txt') -Id "$pre.restart.on"
      & $copyGroupKlog 'restart-on-klog.txt'
      & $say $r
      # 这次重启也抵掉上一组省去的重启（重启做了，成败记在本组的 restart.on）。
      Resolve-BoardPendingRestart -State $State -Emit $Emit -By "the GPU device restart after setting the switches of $pre ($pre.restart.on, $($r.Verdict))"
      if ($r.Verdict -ne 'PASS') { $go = $false } else { $mark = $r.Off }
    } elseif ($go -and $switches.Count -and -not $orig.Count) {
      # 所有开关均已等于目标值且无切片引用组首重启内核日志：跳过无效重启；若上一组欠着 Pending 重启，先补做再跑本组。
      if ($State.Pending.Count) {
        Complete-BoardPendingRestart -Backend $Backend -State $State -Emit $Emit -Why "$pre skipped its restart because all switches already equalled their target values"
      }
      if ($wantReboot) {
        & $say (New-BoardLine 'INFO' "$pre.reboot.on" 'skipped reboot: all switches already equal target values')
      } elseif ($wantRestart) {
        & $say (New-BoardLine 'INFO' "$pre.restart.on" 'skipped GPU device restart: all switches already equal target values')
      }
    }
    # 合用整板重启（切片键 RebootShare）：同键的切片在轮到其中第一片时由 Invoke-BoardRebootShare 一起运行，其余照常
    # 逐片运行。开关没有生效（$go 为假）时不运行任何步骤，逐片照常判定。
    $shared = @{}
    foreach ($s in $Slices) {
      $rk = if ($go) { Get-BoardRebootShareKey $s } else { '' }
      if ($rk) {
        if (-not $shared.ContainsKey($rk)) {
          $shared[$rk] = 1
          Invoke-BoardRebootShare -Backend $Backend -Slices @($Slices | Where-Object { (Get-BoardRebootShareKey $_) -ceq $rk }) -Facts $Facts `
            -Evidence $Evidence -ProbeRoot $ProbeRoot -AgentFile $AgentFile -Emit $Emit -Judge $Judge -State $State -Seconds $Seconds `
            -ShouldRun $ShouldRun -SkipJudge $SkipJudge -Mark $mark -GetVerdict $GetVerdict -DumpSeconds $DumpSeconds -DebugSeconds $DebugSeconds -GlobalFailDump:$GlobalFailDump
        }
        continue
      }
      if ($State['Progress']) { & $State.Progress $s.Key 'run' }
      $sw = [Diagnostics.Stopwatch]::StartNew()
      $one = [string[]]@($s.Key)
      $sliceSay = { param($r) & $Emit $r $one }.GetNewClosure()
      $sliceCaps = @{}
      $dumpSteps = @(Get-BoardFailDumpSteps -Spec $s -GlobalDefault:$GlobalFailDump)
      # 同批已判不满足的前提（Carry）与 OnlyIfFail（同批指定的切片通过）：这一片不运行，只记一行 SKIP 与它
      # （并记进判据行：切片没有在板上判过）。
      $skipLine = Get-BoardCarrySkip -Spec $s -State $State
      if (-not $skipLine) {
        $skipWhy = if ($ShouldRun) { & $ShouldRun $s } else { '' }
        $skipLine = if ($skipWhy) { New-BoardLine 'SKIP' "$(Get-BoardPrefix $s).onlyif" $skipWhy } else { $null }
      }
      if ($go -and -not $skipLine) {
        if (-not $script:BoardStopGroup) {
          if ($dumpSteps.Count) { $null = Invoke-BoardDrvLogMark -Backend $Backend -Spec $s -DumpSteps $dumpSteps }
          Invoke-BoardSliceSteps -Backend $Backend -Spec $s -Facts $Facts -Evidence $Evidence -ProbeRoot $ProbeRoot -AgentFile $AgentFile -Say $sliceSay -Mark $mark -State $State -OutCaps $sliceCaps
        } else {
          # 前面那个切片有一步在板上结束不了：这一步不发任何命令，只写一行说明，切片因此判 INVALID。
          & $sliceSay (New-BoardLine 'INVALID' "$(Get-BoardPrefix $s).steps.stopped" "no step of this slice ran: a step of an earlier slice of this group could not be ended on the board, so its processes may still be running")
        }
      }
      if ($skipLine) {
        & $Emit $skipLine $one
        if ($SkipJudge) { & $SkipJudge $s $skipLine }
      } else {
        & $Judge $s
      }
      $Seconds[$s.Key] = [Math]::Round($sw.Elapsed.TotalSeconds, 1)
      # 时长预算（Seconds，缺省 60 秒）：超了只记一行 INFO（OVER-BUDGET），不停、不计入判定（超预算是判据慢，不是驱动坏）。
      # 预算在失败转储与调试重跑之前结算：两者的用时单独记录，绝不计入切片预算。
      $over = New-BoardBudgetLine $s $Seconds[$s.Key]
      if ($over) { & $Emit $over $one }
      if ($go -and -not $skipLine -and -not $script:BoardLost -and -not $script:BoardStopGroup -and ($dumpSteps.Count -or $s.ContainsKey('DebugRerun'))) {
        $sv = if ($GetVerdict) { "$(& $GetVerdict $s)" } else { '' }
        if ($sv -ceq 'FAIL' -or $sv -ceq 'INVALID') {
          if ($dumpSteps.Count) {
            $fd = Invoke-BoardFailDump -Backend $Backend -Spec $s -Facts $Facts -Evidence $Evidence -Say $sliceSay -Caps $sliceCaps -GlobalDefault:$GlobalFailDump
            if ($fd.Ran) { $DumpSeconds[$s.Key] = $fd.Seconds }
          }
          if ($s.ContainsKey('DebugRerun')) {
            $dr = Invoke-BoardDebugRerun -Backend $Backend -Spec $s -Facts $Facts -Evidence $Evidence -ProbeRoot $ProbeRoot -Say $sliceSay -Caps $sliceCaps
            if ($dr.Ran) { $DebugSeconds[$s.Key] = $dr.Seconds }
          }
        }
      }
    }
  } finally {
    if ($State['Progress']) { & $State.Progress '' 'restore' }
    # 开发板在整板重启之后回不来、账本里还留着本组的开关：先按账本写回原值再重启（规则见文件头），救回来之后下面的
    # 逐项还原与组末重启照常发命令；救不回来时照旧各写一行 INVALID 与手工还原的项。
    if ($script:BoardLost -and $orig.Count) {
      $null = Invoke-BoardSwitchRescue -Backend $Backend -Path $Ledger -Emit $say -What "the switches of $pre" -AgentFile $AgentFile -PackageDir "$($Facts['package.dir'])"
    }
    # 还原开关并读回。开发板连不上时读回的值为空，结果行写明原值。
    foreach ($o in $orig) {
      $where = "$(if ($o.Scope -ceq 'C') { 'ClassKey' } else { 'Parameters' })\$($o.Name)"
      if ($script:BoardLost) {
        & $say (New-BoardLine 'INVALID' "$pre.restore.$($o.Name)" "not restored: the board did not come back after a reboot; set $where back to '$($o.Was)' by hand")
        continue
      }
      try {
        $back = if ($o.Was -eq 'absent') { Invoke-BoardAgent $Backend 'swdel' @('-Scope', $o.Scope, '-Name', $o.Name) }
        else { Invoke-BoardAgent $Backend 'swset' @('-Scope', $o.Scope, '-Name', $o.Name, '-Value', "$([Convert]::ToInt64($o.Was, 16))") }
        $now = Get-BoardValue $back 'RVAL '
        if ($now -ceq $o.Was) {
          & $say (New-BoardLine 'PASS' "$pre.restore.$($o.Name)" "reads back '$now', the value before the $what was '$($o.Was)'")
          Remove-BoardSwitchLedger $Ledger $o.Scope $o.Name $o.Was
          if ($o.Scope -ceq 'P' -and $null -ne $Facts) {
            if ($now -ceq 'absent') { $Facts.Remove("switch.$($o.Name)") } else { $Facts["switch.$($o.Name)"] = "$now" }
          }
        }
        else { & $say (New-BoardLine 'INVALID' "$pre.restore.$($o.Name)" "reads back '$now', the value before the $what was '$($o.Was)'; set $where back by hand") }
      } catch {
        & $say (New-BoardLine 'INVALID' "$pre.restore.$($o.Name)" "not restored: $($_.Exception.Message); set $where back to '$($o.Was)' by hand")
      }
    }
    if ($orig.Count -and $reboot) {
      $rebooted = $false
      if ($script:BoardLost) {
        & $say (New-BoardLine 'INVALID' "$pre.reboot.off" 'not rebooted: the board did not come back after an earlier reboot')
      } elseif ($script:BoardWedged) {
        & $say (New-BoardLine 'INVALID' "$pre.reboot.off" "not rebooted within the run: the board is wedged ($script:BoardWedged); the queue reboots it after the run, which also applies the restored switches")
      } else {
        try {
          $last = Invoke-BoardReboot -Backend $Backend -AgentFile $AgentFile -File (Join-Path $dir 'reboot-off.txt') -What "restoring the switches of $pre" -PackageDir "$($Facts['package.dir'])" -Emit $say
          & $say (New-BoardLine 'PASS' "$pre.reboot.off" "the board came back to Windows after restoring the switches: $last")
          $rebooted = $true
        } catch { & $say (New-BoardLine 'INVALID' "$pre.reboot.off" "$($_.Exception.Message -replace '^INVALID: ', '')") }
      }
      if ($rebooted) { Resolve-BoardPendingRestart -State $State -Emit $Emit -By "the reboot after restoring the switches of $pre ($pre.reboot.off)" }
      else { Complete-BoardPendingRestart -Backend $Backend -State $State -Emit $Emit -Why "the reboot after restoring the switches of $pre did not happen" }
    } elseif ($restart -and $orig.Count) {
      $State.Pending.Add([pscustomobject]@{ Id = "$pre.restart.off"; Keys = $keys; File = (Join-Path $dir 'restart-off-klog.txt') })
      if (-not $NextRestarts) { Complete-BoardPendingRestart -Backend $Backend -State $State -Emit $Emit }
    } elseif ($State.Pending.Count) {
      Complete-BoardPendingRestart -Backend $Backend -State $State -Emit $Emit -Why "$pre did not restart the GPU device after setting its switches"
    }
  }
}

# 欠下的重启由另一次重启（下一组让开关生效的 GPU 设备重启或整板重启）抵掉：每项写一行 INFO，By 写明是哪一次。
function Resolve-BoardPendingRestart {
  param([hashtable]$State, [scriptblock]$Emit, [string]$By)
  foreach ($p in @($State.Pending)) {
    & $Emit (New-BoardLine 'INFO' $p.Id "no GPU device restart of its own after the restore: the restored values take effect with $By") ([string[]]$p.Keys)
  }
  $State.Pending.Clear()
}

# 补做欠下的 GPU 设备重启：本组末的重启、下一组没有重启成（开关读不出、读回不符、或重启之前出错）、整次运行异常
# 或中断退出（调用方在放板锁之前调用），或者全部组之后仍欠着。只重启一次；欠着几项就写几行，每行归属各自的切片，
# 结果相同。Why 写为什么在这里补做（不给时是本组末自己的重启），原文写成 made up (<Why>): <重启的结果>。开发板已
# 回不来、或重启本身出错时判 INVALID，原文写 not made up (<Why>) 或 not restarted，并写明要手工重启 GPU 设备。
function Complete-BoardPendingRestart {
  param([hashtable]$Backend, [hashtable]$State, [scriptblock]$Emit, [string]$Why = '')
  if (-not $State.Pending.Count) { return }
  $owed = @($State.Pending)
  $State.Pending.Clear()
  $by = "restart the GPU device $script:BoardGpuId by hand (or reboot the board) so that the restored switch values take effect"
  $done = $false
  if ($script:BoardLost) { $t = "the board did not come back after a reboot; $by" }
  elseif ($script:BoardWedged) { $t = "the board is wedged ($script:BoardWedged), so the GPU device was not restarted; the queue reboots the board after the run, which also applies the restored switch values" }
  else {
    try { $r = Restart-BoardGpu -Backend $Backend -KlogFile $owed[-1].File -Id $owed[-1].Id; $done = $true; $t = $r.Text }
    catch { $t = "$($_.Exception.Message -replace '^INVALID: ', ''); $by" }
  }
  # 重启做了就按它的判法记 PASS 或 FAIL；没有做成判 INVALID（开发板环境的问题，不是被测驱动的问题）。
  $v = if ($done) { $r.Verdict } else { 'INVALID' }
  $head = if ($Why) { "$(if ($done) { 'made up' } else { 'not made up' }) (${Why}): " } elseif (-not $done) { 'not restarted: ' } else { '' }
  $one = if ($owed.Count -gt 1) { "one restart for the restores of $(@($owed | ForEach-Object Id) -join ', '): " } else { '' }
  foreach ($p in $owed) { & $Emit (New-BoardLine $v $p.Id "$one$head$t") ([string[]]$p.Keys) }
}

# 蓝屏看门狗：每组切片跑完查一次运行开始以来的 41、1001、6008 事件（意外重启与蓝屏），比上一次多出来的那几条
# 记在这一组的切片上（每片一行 FAIL <前缀>.bugcheck，原文带停机码），整次运行的其余切片照常判，不连坐。
# 同时往 -NotifyFile 追加一行 '<时刻> BUGCHECK <切片> | <事件> | evidence <目录>'，供后台盯着这个文件的人当场知道，
# 不必等批末。事件日志读不出来时这一次不判（收尾的 run.events 照常再核一次）；开发板失联或已判卡死时不查。
# -State 是调用方的一张表，记已经归属过的事件条数（EventsSeen）。
function Invoke-BoardBugcheckWatch {
  param([hashtable]$Backend, [hashtable]$Facts, [hashtable]$State, [object[]]$Slices, [scriptblock]$Emit, [string]$NotifyFile = '', [string]$Evidence = '')
  if ($script:BoardLost -or $script:BoardWedged -or -not $Facts.ContainsKey('now.filetime') -or -not @($Slices).Count) { return }
  $ev = try { @(Invoke-BoardAgent $Backend 'events' @('-SinceFt', "$($Facts['now.filetime'])") 90) } catch { @() }
  $n = Get-BoardValue $ev 'EVENTS '
  if ("$n" -notmatch '^\d+$') { return }
  $seen = if ($State.ContainsKey('EventsSeen')) { [int]$State['EventsSeen'] } else { 0 }
  if ([int]$n -le $seen) { return }
  $all = @($ev | Where-Object { "$_".StartsWith('EVENT ') } | ForEach-Object { "$_".Substring(6).Trim() } | Sort-Object)
  $new = @($all | Select-Object -Skip $seen)
  $State['EventsSeen'] = [int]$n
  $keys = @($Slices | ForEach-Object { "$($_.Key)" })
  $grp = if ($keys.Count -gt 1) { " (one check for the group $($keys -join ', '))" } else { '' }
  $text = "$([int]$n - $seen) new event(s) 41, 1001 or 6008 while this slice ran$($grp): $($new -join '; ')"
  foreach ($s in $Slices) { & $Emit (New-BoardLine 'FAIL' "$($s.Prefix).bugcheck" $text) ([string[]]@("$($s.Key)")) }
  if ($NotifyFile) {
    try {
      $dir = Split-Path -Parent $NotifyFile
      if ($dir -and -not (Test-Path -LiteralPath $dir)) { $null = New-Item -ItemType Directory -Path $dir -Force }
      [IO.File]::AppendAllText($NotifyFile, "$(Get-Date -Format s) BUGCHECK $($keys -join ',') | $($new -join '; ') | evidence $Evidence`n", [Text.UTF8Encoding]::new($false))
    } catch { }
  }
}

# 收尾：运行开始以来没有意外重启与蓝屏的事件，设备问题码为 0。
function Invoke-BoardClosing {
  param([hashtable]$Backend, [hashtable]$Facts, [string]$Evidence)
  $ev = Invoke-BoardAgent $Backend 'events' @('-SinceFt', "$($Facts['now.filetime'])") 90
  Save-BoardLines (Join-Path $Evidence 'probe\events.txt') $ev
  $n = Get-BoardValue $ev 'EVENTS '
  $devRaw = @(Invoke-BoardAgent $Backend 'devprob')
  $prob = Get-BoardValue $devRaw 'PNPPROB '
  @(
    if ("$n" -notmatch '^\d+$') { [pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.events'; Text = "the event log could not be read: $(($ev | Select-Object -First 1))" } }
    elseif ([int]$n -eq 0) { [pscustomobject]@{ Verdict = 'PASS'; Id = 'run.events'; Text = 'no event 41, 1001 or 6008 since the start of the run' } }
    else { [pscustomobject]@{ Verdict = 'FAIL'; Id = 'run.events'; Text = "$n event(s) 41, 1001 or 6008 since the start of the run; first: $(Get-BoardValue $ev 'EVENT ')" } }
    # 没有 PNPPROB 一行（ssh 没连上、代理没回答）时设备状态没有读到：判 INVALID，与 run.events 读不出同一处理，不判 FAIL。
    if (-not "$prob".Trim()) {
      $first = Get-BoardSshLost $devRaw
      if (-not $first) { $first = Format-BoardClip "$(@($devRaw | Where-Object { "$_".Trim() }) | Select-Object -First 1)" 160 }
      [pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.device'; Text = "the GPU device state could not be read: $(if ($first) { "first line '$first'" } else { 'the board agent gave no answer' })" }
    } else {
      [pscustomobject]@{ Verdict = $(if ("$prob" -match '^0 ') { 'PASS' } else { 'FAIL' }); Id = 'run.device'; Text = "GPU device problem code and status: $prob" }
    }
  )
}
