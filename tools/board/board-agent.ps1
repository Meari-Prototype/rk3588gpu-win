# board-agent.ps1：开发板判据运行器在开发板上的一侧。电脑上的 tools\ci\board-run.ps1 -Run 每次运行开始时（以及整板
# 重启之后）把本文件传到板上的工作目录（缺省 C:\rock5t\tmp\board-run\），之后经 ssh 以
#   pwsh -NoProfile -File <工作目录>\board-agent.ps1 <动作> [参数]
# 调用。动作的参数只有名字、数字与路径，不含引号与空格，所以 ssh 一侧不需要转义；正则与设备实例号这类任意文本由电脑
# 按 UTF-8 写成十六进制传来（-PatternHex、-InstanceIdHex），也可以直接写 -Pattern、-InstanceId（不含空格与引号时）。
# 要运行的程序与它的参数写在步骤脚本 step-<名>.ps1 里，由电脑生成后传上来。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 动作与输出（每个动作的输出都以固定前缀开头，电脑一侧按前缀取值；输出用英文）：
#   probe                         只读探测，每个事实一行 FACT <名>=<值>。板上装的是哪一个包按实装状态 installed-state.json
#                                 认（规则见 Get-ProbePackage），不按 GPU 设备的驱动版本认：内容未变的组件保留旧版本时，
#                                 设备的驱动版本是保留的那个旧版本
#   now                           NOW <yyyy-MM-ddTHH:mm:ss>
#   klen                          KLOG len=<内核日志文件的字节数> id=<NTFS 文件 ID；读不出时 id= 后为空>
#   kread -Off <偏移> [-Id <标记的文件 ID>] [-KlogCap <采集名>] [-CleanCap]
#                                 首行 KLOGR from <偏移> of <长度>，其后是日志自该偏移起的内容；日志轮转过时首行是
#                                 KLOGR rotated: …，先给标记所在代（.log.1 至 .log.N）自偏移起的部分，再依次给较新各代
#                                 与当前文件全文。给了 -Id 时按文件 ID 判轮转（与 crit-klog.ps1 相同）：标记的文件是当前文件、
#                                 是 .log.1..N、都不是（轮转超过保留份数，首行 KLOGR incomplete: …）。不给 -Id 时只按偏移（旧行为）。
#                                 给了 -KlogCap 且板上存在对应采集文件（run-step 期间增量写出）时直接读取该完整采集结果
#                                 （带 -CleanCap 时读取后删除板端采集文件）；不存在时自动回退实时按 -Off/-Id 读取。
#                                 开机边界：行首时间戳（开机以来的秒数）比上一行小 5 秒以上时，说明其后的行来自下一次
#                                 开机，在该行之前插一行 KLOGR boot: …（不以 [ 开头，判定里不算日志行）
#                                 -KeepHex <十六进制>：要保留的正则组成的 JSON 数组（UTF-8 写成十六进制，可以是空数组）。
#                                 给了就不取 D 级行，只留匹配其中任一正则（不分大小写）的 D 级行，末行另写
#                                 KLOGR-FILTER dropped=<筛掉的行数> patterns=<正则个数>；有正则写错时一行也不筛，末行是
#                                 KLOGR-FILTER off: <原因>。开机边界只在留下的行之间判（判定不读 KLOGR boot 行）
#   kread-gz -Off <偏移> [-Id] [-KeepHex] [-KlogCap] [-CleanCap]
#                                 与 kread 相同的各行以换行相接、GZip 压缩后 Base64 写成一行 KLOGR-GZ <Base64>
#   kjudge -Off <偏移> [-Id] [-KeepHex] [-KlogCap] [-CleanCap] -SpecHex <十六进制> [-FaultsLib <kernel-faults.ps1>]
#                                 在板上按规格（JSON：klog_clean、match、absent、max_sample）判这一段内核日志，只回一行
#                                 KJUDGE-JSON <结果>；给了 -KeepHex 时同 kread 先筛 D 级行，结果另带 filter 一项；
#                                 给了 -KlogCap 且存在采集文件时逐行流式判读（-CleanCap 仅在 pass 且头有效时删除采集文件）
#   wait-klog -Off <偏移> [-Id <标记的文件 ID>] -PatternHex <十六进制> [-TimeoutSec <秒>]
#                                 先按标记读全（含轮转、文件 ID 与开机边界的处理，只看最后一个开机边界之后的行），之后每半秒
#                                 只读当前日志文件新写的整行；文件变短（轮转）时再按标记读全。直到有一行匹配正则或到时
#                                 （缺省 30 秒）：WAITKLOG match after <秒> s: <该行>，或 WAITKLOG timeout after <秒> s: …
#   rval -Scope P|C -Name <值名>  RVAL absent | RVAL nokey | RVAL 0x<十六进制> | RVAL type <类型>（该值不是 REG_DWORD）。
#                                 P 是驱动服务的 Parameters 键，C 是适配器的类键。十六进制是 32 位无符号值
#   swset -Scope -Name -Value <十进制>   写 REG_DWORD，随后输出读回的 RVAL 行。Value 为 -2147483648 到 4294967295，
#                                 负数取其补码（-1 写成 0xffffffff）；超出时输出 ERROR，退出码 4
#   swdel -Scope -Name            删除该值，随后输出读回的 RVAL 行
#   restart-gpu                   pnputil /restart-device，输出 RESTART <pnputil 的末行>
#   devprob                       PNPPROB <问题码|unknown> <状态|absent>（GPU 设备）
#   disable-enable -InstanceIdHex <十六进制> [-TimeoutSec <秒>]
#                                 pnputil /disable-device 再 /enable-device（停用失败或出错时也启用），等设备回到问题码 0
#                                 （缺省最多 60 秒）。输出 DEVICE <实例号>、DISABLE exit=<码> <末行>、ENABLE exit=<码> <末行>、
#                                 PNPPROB <问题码> <状态>
#   pnp-check -InstanceIdHex <十六进制>   只读：DEVICE <实例号>、PNPPROB <问题码> <状态>、PNPVER <驱动版本|unknown>
#   verifier-oneboot -Driver <文件名>     verifier /standard /driver <文件名> 与 verifier /bootmode oneboot：只对下一次开机
#                                 生效。输出 VERIFIER standard exit=<码> <末行>（2 表示要重启才生效）、VERIFIER bootmode exit=<码> <末行>
#   verifier-query -Driver <文件名>       只读：verifier /query 的原文（前 40 行），末行 VERIFIER module=<文件名> listed=yes|no
#                                 （listed 看有没有 "MODULE: <文件名>" 一行，即这次开机该驱动在受验证列表里）
#   verifier-reset                verifier /reset，输出 VERIFIER reset exit=<码> <末行>
#   events -SinceFt <FILETIME>    该时刻以来系统日志里的 41、1001、6008 事件，每个一行 EVENT <时刻> <编号> <来源>；末行 EVENTS <个数>
#   verbose -On | -Off            建立或删除用户态驱动的详细日志开关文件（对板上所有进程生效），输出 VERBOSE on|off。
#                                 运行器不调用它：要详细行的步骤由步骤脚本给本步的程序设 RK_D3D12_VERBOSE=1
#   umdmark -Name <名> -Prefix <前缀>   步前的标记：首行 NOW <yyyy-MM-ddTHH:mm:ss>，其后每份用户态驱动日志一行
#                                 UMDLEN <文件名> <字节数> <首行指纹>（见 Get-UmdLogHead），末行 UMDMARK done；同样的几行
#                                 另存为工作目录下的 umdmark-<名>.txt
#   umdlogs -Name <名> -Prefix <前缀>   按 umdmark-<名>.txt 取这一步写的用户态驱动日志，桌面合成进程的一份不取。每份先定
#                                 切点（Get-UmdCutFrom）：步前不在、比步前短、或首行指纹变了（驱动截断重写了同进程号的
#                                 旧文件）时从 0 起，其余从步前的字节数起；再从切点之后第一行 "<前缀> log open pid=" 起取
#                                 （这一步启动的进程打开日志时先写这一行；在它之前的行是步前就开着这份日志的进程写的）。
#                                 每份两行：UMDTAIL <文件名> from=<起点字节> length=<文件长度> cut=<切点字节> why=<new|
#                                 shorter|rewritten|appended> 与 UMDTAIL-GZ <这一段 GZip 压缩后的 Base64>；步内写过、切点
#                                 之后却没有 open 行的一份写 UMDSKIP <文件名> cut= length= why=: <原因>。步内没写过的不出行。
#                                 末行 UMDLOGS done files=<份数>；没有标记文件时只有一行 UMDLOGS nomark <路径>
#   drvlogs -Mode mark|fetch -Name <名> [-Streams <流,…>] [-MaxBytes <每文件字节上限>]
#                                 切片失败转储用，按偏移/标记增量取各驱动日志（gpu、hdmirx、hdmirxaud、usbc、idd、
#                                 d3d12umd、d3d10umd，缺省 gpu,d3d12umd,d3d10umd；all 展开全部七路）。
#                                 mark：记下每份日志当前长度、文件 ID 与首行指纹并写 drvmark-<名>.txt，末行 DRVLOGS mark done files=<N>。
#                                 fetch：按 drvmark-<名>.txt 只取标记之后的新增字节（单文件支持 .1 轮转与重写检测，目录流按
#                                 Get-UmdCutFrom 切点；d3d12umd/d3d10umd 跳过 dwm 进程；超出 MaxBytes 时保留末尾部分并标 truncated=），
#                                 每份有增量的日志输出 DRVTAIL <流> <文件名> … 与 DRVTAIL-GZ <Base64>，无增量或缺失输出
#                                 DRVLOG <流> <文件名|-> state=<absent|unchanged|empty>，末行 DRVLOGS fetch done files=<N>；
#                                 无标记文件时输出 DRVLOGS nomark <路径>
#   run-step -Name <名> [-TimeoutSec <秒>] [-Out <文件名>] [-KlogCap <采集名> -Off <偏移> [-Id <ID>] [-KeepHex <十六进制>] [-KlogPollMs <毫秒>] [-KlogSettleMs <毫秒>] [-Nonce <标记>]
#                                 在当前会话运行 step-<名>.ps1：用 [Diagnostics.Process]（UseShellExecute = $false、CreateNoWindow = $true，
#                                 不与子进程共享 Session 0 控制台）起这一步，stdout/stderr 异步重定向到输出文件，进程号写进
#                                 <工作目录>\step.pid，首行 STEP-START pid=<n>，程序的输出原样写到标准输出与 <Out>
#                                 （缺省 out-<名>.txt）。输出回读与 STEP-TIMEOUT / STEP-EMPTY 在 finally 里执行，步骤异常退出或
#                                 被信号中止也照常读回已写出的输出并落下诊断。给了 -KlogCap 时在等待步骤结束期间按 -KlogPollMs（缺省 2000 毫秒）
#                                 增量采集内核日志（跨任意次轮转、可选按 -KeepHex 即时筛 D 级行）到 <工作目录>\<采集名>.txt 与
#                                 .meta.json，消除长步骤轮转超过保留份数导致的日志丢失。步骤进程退出后收尾排水前还有一个收敛窗
#                                 （-KlogSettleMs，缺省 1300 毫秒，0 关闭）：驱动按块落盘（未落盘的内容到 128 KB 唤醒落盘
#                                 线程，另有每秒一次的定时落盘），末尾几行可能还在环里，读到文件末尾就收尾会漏掉这一步最后
#                                 写的行。窗口内每 200 毫秒排一次水，见到过新内容之后再连续一个窗口没有新内容即收尾；
#                                 一次新内容都没见到时等满窗口（文件里没有新字节说明不了环里没有没落盘的行）。给了 -TimeoutSec
#                                 时这一步的时限在板上执行：
#                                 WaitForExit 到时限仍未退出时用 taskkill /T /F 结束整棵进程树，输出一行
#                                 STEP-TIMEOUT pid=<n> killed=<结束的子进程数> ended=<yes|no>，再返回（整棵树有进程退不掉时，
#                                 STEP-TIMEOUT 之前每个各一行 STEP-LEFT pid=<n> name=<名> threads=<数> state=<stuck|denied>
#                                 after_ms=<毫秒>，见 Stop-StepTree；stuck 是 GPU 卡死的确证）。没超时但 stdout 与 stderr 合计
#                                 0 行时多写一行诊断 STEP-EMPTY pid=<n> exit=<码> out_bytes=<字节> err_bytes=<字节>
#                                 file=<输出文件名>（如 out-blender.txt），不留静默 0 字节黑盒。本动作的退出码是
#                                 这一步进程的退出码，进程没结束成时是 1（电脑一侧只看输出行，不看退出码）。脚本里写死的驱动包
#                                 目录（C:\rock5t\drivers\rk3588gpu\<版本>）有不在板上的时不跑，输出一行 ERROR 并退出 4（见
#                                 Get-StepScriptMissingPackage：工作目录里的脚本每次运行前重传，留下的就是上一次的）。
#                                 给了 -Nonce（或环境变量 BOARD_STEP_NONCE，电脑一侧的 Invoke-BoardRunStep 用后者，
#                                 命令行参数形状因此不变）时先核对脚本首行（上传前写成 "#@CRIT-STEP <标记>"）：文件是空的、
#                                 或首行不是它（板上留着上一次的同名脚本、上传没落地），就不执行并答一行
#                                 "ERROR step-freshness name=<名> want=<标记> got=<首行|empty> bytes=<字节数>"，退出 4；
#                                 退出码与 ERROR 行让电脑一侧判 INVALID。两个来源都没有时保持旧行为（不核对，run-steps
#                                 内部调用 run-step 就是这一条路）
#   run-steps -Bundle <文件> -Names <名,…> -Timeouts <秒,…>
#                                 一次运行几步（电脑一侧把相邻的服务会话步骤合成这一次调用）：每步的脚本从 -Bundle 读，
#                                 每段以 "#@CRIT-STEP <名>" 起头；可选紧接一行 "#@CRIT-META <JSON>" 声明本步所需的
#                                 内核日志（klog、keepHex、kjudgeSpec、klogCap、klogPollMs）与用户态驱动日志（umd、
#                                 umdPrefix），步前自动记偏移/umdmark、步后同进程收集 kjudge/kread-gz 与 umdlogs 并以
#                                 CRIT-KJUDGE / CRIT-KLOG-GZ / CRIT-UMD-GZ 行随本步回传（完全复用单步 klen/kread-gz/kjudge/umdmark/umdlogs 的逻辑）。
#                                 逐步运行，输出逐行写出并另存 out-<名>.txt，步末写一行
#                                 CRIT-STEP <名> exit=<退出码|timeout|wedged> ms=<毫秒>。一步到时只停这一步，后面的照常；
#                                 到时的那一步留下退不掉的进程（STEP-LEFT state=stuck）时后面几步不再运行，各写一行
#                                 STEP-SKIPPED 与 exit=wedged。
#                                 不带 klogCap 时到时先结束这一步新起的进程树，再用 PowerShell.Stop() 停下这一步（有进程
#                                 退不掉时只发 BeginStop、不等，见 Invoke-BoardStepBody）；
#                                 带 klogCap 时经 run-step 起进程并增量采日志、到时 taskkill /T /F 杀整棵进程树。
#   step-kill [-StepPid <进程号>]  电脑一侧真超时时结束这一步记下的进程树：给了 -StepPid 用它，否则读 step.pid（由
#                                 run-step 写入）。输出 STEPKILL pid=<n> killed=<m> ended=<yes|no>（之前是各留下进程的
#                                 STEP-LEFT 行，同 run-step）；进程本来就不在时是
#                                 STEPKILL gone pid=<n>；没有记下的进程号时是 STEPKILL nopid
#   task-start -Name <名> -Minutes <限时> [-TimeoutSec <秒>]   在控制台会话运行 step-<名>.ps1：以已登录的控制台用户注册
#                                 一次性的计划任务并启动。输出 TASK started | TASK nouser | TASK nopwsh。程序的输出写到
#                                 out-<名>.txt，首行 BG-START <时刻> session <会话号>，末行 BG-END exit=<退出码> end <时刻>。
#                                 会话 1 的步骤同样按进程树结束：包装脚本经 run-step 起步骤并带上时限（不写 -TimeoutSec 时
#                                 取 -Minutes 的分钟数），到时由 run-step 结束整棵进程树并写一行 STEP-TIMEOUT
#   task-poll -Name <名>          TASK state=<任务状态|missing> end=<True|False>
#   task-clean -Name <名>         停止并注销计划任务，输出 TASK cleaned
#   bg-start -Name <名> [-TimeoutSec <硬上限秒>] [-Console] [-WrapStartSec <等包装脚本秒>]
#                                 在后台启动 step-<名>.ps1（经独立包装进程重定向 stdin/stdout/stderr 到文件，不继承 ssh 管道，
#                                 立即返回）。输出 BG-STARTED name=<名> pid=<步骤进程号> wrap=<包装进程号> out=<.out 字节>。
#                                 给了 -Console 时经一次性交互计划任务在控制台会话（会话 1）启动包装进程。硬上限缺省 3600 秒，
#                                 防孤儿进程常驻。起来之前先等包装脚本写自己的进程号：缺省 10 秒（-WrapStartSec 调短）内没写
#                                 出来就结束这棵树重起一次，两次都不行答一行
#                                 `ERROR bg-start: the wrapper did not start within <n> s` 并退出 4（执行层判 INVALID）。
#                                 脚本点的包目录不在板上时与 run-step 一样不启动，输出一行 ERROR 并退出 4。
#   bg-wait -Name <名> [-TimeoutSec <等待秒>]
#                                 等待后台步骤结束（缺省 60 秒）并取回全部已有输出（另存 out-<名>.txt）；等的期间每 5 秒写
#                                 一行 BG-POLL（包装脚本与步骤进程的进程号、是否活着、是否已经起来、.out 字节数）。
#                                 正常结束末行 BG-DONE name=<名> pid=<n> exit=<码>；超时未退出时 taskkill /T /F 结束步骤与
#                                 包装整棵进程树、取回已有输出，末行 BG-TIMEOUT name=<名> pid=<n> killed=<m> ended=<yes|no>
#   bg-stop -Name <名>            立即强制结束后台步骤整棵进程树（已结束时只收输出），取回全部已有输出（另存 out-<名>.txt），
#                                 末行 BG-STOPPED name=<名> pid=<n> already=<yes|no> exit=<码|killed> killed=<m> ended=<yes|no>
#
# 约束：probe、now、klen、kread、kread-gz、kjudge、wait-klog、rval、devprob、pnp-check、verifier-query、events、umdmark、umdlogs、drvlogs、task-poll 只读
# （umdmark 与 drvlogs -Mode mark 只在工作目录写自己的标记文件）。
# 其余动作改变开发板的状态，由运行器按判据文件的声明调用，并负责还原（disable-enable 在本动作之内启用回来）。
# 整板重启不在这里做：电脑一侧经 tools\board\reboot-wait.sh 重启并等开机。本文件不记录也不输出用户名。
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory, Position = 0)][string]$Action,
  [string]$Name = '',
  [string]$Scope = 'P',
  [long]$Value = 0,
  [long]$Off = -1,
  [string]$Id = '',
  [long]$SinceFt = 0,
  [string]$Prefix = 'd3d12umd',
  [int]$Minutes = 5,
  [switch]$On,
  [string]$Pattern = '',
  [string]$PatternHex = '',
  [string]$InstanceId = '',
  [string]$InstanceIdHex = '',
  [int]$TimeoutSec = 0,
  [string]$Driver = 'rk3588gpu.sys',
  [string]$StepPid = '',
  [string]$Out = '',
  # run-steps：几步的名字与各自的时限（逗号分隔），以及装着这几步脚本的文件
  [string]$Names = '',
  [string]$Timeouts = '',
  [string]$Bundle = '',
  # run-steps：脚本包首行 "#@CRIT-BUNDLE <标记>" 的标记；给了就核对，对不上（上传没落地、读到别的切片同名的旧包）不运行
  [string]$Nonce = '',
  # kjudge：板上就地判内核日志的 JSON 规格（UTF-8 小写十六进制）与 kernel-faults.ps1 路径
  [string]$SpecHex = '',
  [string]$FaultsLib = '',
  # kread、kread-gz、kjudge：要保留的 D 级行的正则（JSON 数组，UTF-8 小写十六进制）；给了就不取其余的 D 级行
  [string]$KeepHex = '',
  # run-step / task-start / kread / kread-gz / kjudge：长步骤运行期间的板端增量内核日志采集名、轮询毫秒与读后清理开关
  [string]$KlogCap = '',
  [int]$KlogPollMs = 2000,
  # run-step：步骤进程退出后收尾排水前的收敛窗上限（毫秒，0 关闭）：窗口内每 200 毫秒排一次水，见到过新内容之后
  # 再连续一个窗口没有新内容即收尾（驱动按块落盘，末尾几行可能还在环里）
  [int]$KlogSettleMs = 1300,
  [switch]$CleanCap,
  # drvlogs：多驱动日志增量标记与取回（Mode 为 mark 或 fetch；Streams 为逗号分隔的流名；MaxBytes 为单文件回传上限）
  [string]$Mode = '',
  [string]$Streams = '',
  [int]$MaxBytes = 524288,
  # bg-start：在控制台会话（会话 1）经计划任务启动后台步骤
  [switch]$Console,
  # bg-start：等包装脚本写出自己的进程号的限时（秒），0 取缺省 10 秒；自测里调短
  [int]$WrapStartSec = 0,

  # 以下几项只在自测里改：各驱动日志文件/目录、工作目录、用户态驱动日志目录与装包脚本写的实装状态。
  [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
  [string]$HdmirxLog = 'C:\rock5t\hdmirx\logs\hdmirx-kernel.log',
  [string]$HdmirxAudLog = 'C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log',
  [string]$UsbcLog = 'C:\rock5t\usbc\logs\usbc-kernel.log',
  [string]$IddLogDir = 'C:\rock5t\idd\logs',
  [string]$WorkDir = '',
  [string]$UmdDir = 'C:\rock5t\tmp',
  [string]$StateFile = 'C:\rock5t\gpu\installed-state.json'
)
$ErrorActionPreference = 'Stop'
if (-not $WorkDir) { $WorkDir = $PSScriptRoot }
$gpu = 'ACPI\RKCP3005\0'
$paramKey = 'HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'
$verboseFile = Join-Path $UmdDir 'rk_d3d12_verbose.txt'
# 上一次 Read-From 读到的末尾字节位置（wait-klog 的增量读从那里接着读）
$script:ReadEnd = 0L
if ($Name -and $Name -notmatch '^[A-Za-z0-9._-]+$') { "ERROR bad -Name '$Name'"; exit 4 }
if ($Prefix -notmatch '^[A-Za-z0-9_]+$') { "ERROR bad -Prefix '$Prefix'"; exit 4 }
foreach ($n in @("$Names" -split ',')) { if ($n -and $n -notmatch '^[A-Za-z0-9._-]+$') { "ERROR bad name '$n' in -Names"; exit 4 } }
if ($Driver -notmatch '^[A-Za-z0-9._-]+\.sys$') { "ERROR bad -Driver '$Driver'"; exit 4 }
if ($KlogCap -and $KlogCap -notmatch '^[A-Za-z0-9._-]+$') { "ERROR bad -KlogCap '$KlogCap'"; exit 4 }

# Invoke-BoardStepBody <脚本文本> <超时秒>：在一个 runspace 里运行一步的脚本。与 run-step 起一个 pwsh 进程一样，这一步
#   从干净的会话状态开始，但不起进程（起 pwsh 约 0.5 秒，一步一次调用时它占了大半时间）。返回 Lines（输出的各行）、
#   Code（$LASTEXITCODE，没有运行外部程序时为空）、TimedOut、Ms。到时用 PowerShell.Stop() 停下这一步。
#   进程环境变量不随 runspace 隔离：runspace 与代理是同一个进程，步骤里的 $env:X = …（判据的 Env 键就生成这一句）
#   改的是整个进程，后面的步骤与同一批后面的切片都会继承。开发板实测：一片设 RK_VK_GS = 0 之后，同一批后面的
#   切片都在关掉几何着色器的环境里运行，D3D12 只剩计算级、建图形设备被拒。所以这一步开始前记下进程环境变量，
#   结束时（含到时）按记下的恢复：这一步新加的删掉，改过或删掉的写回原值。
#   与 tools/board/crit-batch.ps1 的 Invoke-CritStepBody 相同（两处各带一份，改动时两份一起改）。
function Save-StepEnv {
  $h = @{}
  foreach ($e in [Environment]::GetEnvironmentVariables('Process').GetEnumerator()) { $h["$($e.Key)"] = "$($e.Value)" }
  , $h
}
function Restore-StepEnv([hashtable]$Before) {
  foreach ($k in @([Environment]::GetEnvironmentVariables('Process').Keys)) {
    if (-not $Before.ContainsKey("$k")) { [Environment]::SetEnvironmentVariable("$k", $null, 'Process') }
  }
  foreach ($k in @($Before.Keys)) {
    if ([Environment]::GetEnvironmentVariable($k, 'Process') -cne $Before[$k]) { [Environment]::SetEnvironmentVariable($k, $Before[$k], 'Process') }
  }
}
function Invoke-BoardStepBody {
  param([string]$Text, [int]$TimeoutSec)
  $wrap = @"
`$ErrorActionPreference = 'Continue'
`$global:CRIT_EXIT = `$null
& {
$Text
} 2>&1 | ForEach-Object { "`$_" }
`$global:CRIT_EXIT = `$LASTEXITCODE
"@
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $r = [pscustomobject]@{ Lines = [Collections.Generic.List[string]]::new(); Code = $null; TimedOut = $false; Ms = 0 }
  $envBefore = Save-StepEnv
  # 这一步起的原生程序是本进程的子进程：记下开跑前已有的子进程，到时只结束这一步新起的那几棵树。
  $kidsBefore = @(Get-StepDescendant $PID)
  $ps = [PowerShell]::Create()
  $job = $null
  $abandon = $false
  try {
    $null = $ps.AddScript($wrap)
    $job = $ps.BeginInvoke()
    if (-not $job.AsyncWaitHandle.WaitOne([Math]::Max(1, $TimeoutSec) * 1000)) {
      $r.TimedOut = $true
      # PowerShell.Stop() 停正在跑原生程序的管道时会结束那个程序并等它退出：程序卡在内核里（GPU 卡死）时 Stop() 一直
      # 不返回，整个代理跟着挂住。先按 Stop-StepTree 的规则结束这一步新起的进程树并核对；有退不掉的（STEP-LEFT
      # state=stuck）就只发 BeginStop、不等，运行空间也不回收，代理照常交回这一步与后面的结果。
      foreach ($k in @(Get-StepDescendant $PID | Where-Object { $kidsBefore -notcontains $_ })) {
        if (-not (Get-Process -Id $k -ErrorAction SilentlyContinue)) { continue }
        $parent = try { [int](Get-CimInstance -ClassName Win32_Process -Filter "ProcessId=$k" -OperationTimeoutSec 10).ParentProcessId } catch { 0 }
        if ($parent -ne $PID) { continue }
        foreach ($l in @((Stop-StepTree $k).Left)) { $r.Lines.Add($l) }
      }
      if (@($r.Lines | Where-Object { $_ -match '^STEP-LEFT .*\bstate=stuck\b' }).Count) {
        $abandon = $true
        try { $null = $ps.BeginStop($null, $null) } catch { }
      } else {
        try { $ps.Stop() } catch { }
      }
    } else {
      foreach ($o in $ps.EndInvoke($job)) {
        foreach ($l in "$o".Split("`n")) { $r.Lines.Add($l.TrimEnd("`r")) }
      }
      $r.Code = $ps.Runspace.SessionStateProxy.GetVariable('CRIT_EXIT')
    }
  } catch {
    if (-not $r.TimedOut) { $r.Lines.Add("ERROR the step stopped: $($_.Exception.Message)") }
    if (-not $abandon) { try { $ps.Stop() } catch { } }
  } finally {
    if (-not $abandon) { $ps.Dispose() }
    Restore-StepEnv $envBefore
  }
  $sw.Stop()
  $r.Ms = [int]$sw.Elapsed.TotalMilliseconds
  , $r
}
function ConvertFrom-Hex([string]$Hex, [string]$What) {
  # 写错时直接写到标准输出并退出：函数的输出会被赋给调用方的变量，不会显示出来。
  try { [Text.Encoding]::UTF8.GetString([Convert]::FromHexString($Hex)) } catch { [Console]::WriteLine("ERROR bad -$What '$Hex'"); exit 4 }
}
if ($PatternHex) { $Pattern = ConvertFrom-Hex $PatternHex 'PatternHex' }
if ($InstanceIdHex) { $InstanceId = ConvertFrom-Hex $InstanceIdHex 'InstanceIdHex' }
if (-not $InstanceId) { $InstanceId = $gpu }

# 内核日志的 D 级行筛除（kread、kread-gz、kjudge 的 -KeepHex）：留下不是 D 级的行，以及匹配 Keep 中任一正则（不分
# 大小写）的 D 级行。逐行单独匹配，与判定层对每一行单独匹配同一口径（几个正则不拼成一个，各自的分组与环视互不影响）；
# 匹配前去掉行尾的回车，与判定层读证据文件（ReadAllLines）时看到的行相同，写了 $ 的正则不因回车而漏掉。
# 判定用到的正则由电脑一侧从判据里收齐（board-exec.ps1 的 Get-BoardKlogKeep），判定层的 match、info 不分大小写，
# absent 与 Extract 区分，这里不分大小写，留下的是它们的超集。用表达式树编成一个委托，由 LINQ 在 .NET 里逐行调用：
# 39 万行的日志，PowerShell 循环逐行判约 1.5 秒，委托约 0.25 秒（电脑实测）。正则写错时抛出。
function New-KlogKeepFilter([string[]]$Keep) {
  $E = [Linq.Expressions.Expression]
  $s = $E::Parameter([string], 's')
  $isMatch = [regex].GetMethod('IsMatch', [type[]]@([string]))
  $line = $E::Call($s, [string].GetMethod('TrimEnd', [type[]]@([char])), $E::Constant([char]13))
  $body = $E::Not($E::Call($E::Constant([regex]::new('^\[[^\]]*\] D ')), $isMatch, $s))
  foreach ($k in $Keep) { $body = $E::OrElse($body, $E::Call($E::Constant([regex]::new($k, 'IgnoreCase')), $isMatch, $line)) }
  $E::Lambda([Func[string, bool]], $body, $s).Compile()
}
$klogFilter = $null
$klogFilterNote = ''
$script:KlogDropped = 0
if ($KeepHex) {
  $keepJson = ConvertFrom-Hex $KeepHex 'KeepHex'
  try { $keep = ConvertFrom-Json -InputObject $keepJson -NoEnumerate } catch { $keep = $null }
  if ($keep -isnot [array]) { "ERROR bad -KeepHex: the text is not a JSON array: $keepJson"; exit 4 }
  try {
    $klogFilter = New-KlogKeepFilter ([string[]]$keep)
    $klogFilterNote = "patterns=$($keep.Count)"
  } catch {
    $klogFilterNote = "off: a keep pattern does not compile ($($_.Exception.GetBaseException().Message -replace '\s*[\r\n]+\s*', ' ')); no line is dropped"
  }
}
# 一段字节（自 Offset 起 Count 个，Count 缺省到末尾）用 GZip（Fastest）压缩后的 Base64：kread-gz 与 umdlogs 用一行
# 回传大段日志，经 ssh 传输的字节数少得多。
function ConvertTo-GzBase64([byte[]]$Bytes, [int]$Offset = 0, [int]$Count = -1) {
  if ($Count -lt 0) { $Count = $Bytes.Length - $Offset }
  $ms = [IO.MemoryStream]::new()
  try {
    $gz = [IO.Compression.GZipStream]::new($ms, [IO.Compression.CompressionLevel]::Fastest, $true)
    try { $gz.Write($Bytes, $Offset, $Count) } finally { $gz.Dispose() }
    [Convert]::ToBase64String($ms.ToArray())
  } finally { $ms.Dispose() }
}
# kread、kread-gz 末行的说明：筛掉了几行 D 级行，或为什么没有筛。
function Get-KlogFilterLine {
  if ($klogFilter) { return "KLOGR-FILTER dropped=$($script:KlogDropped) $klogFilterNote" }
  "KLOGR-FILTER $klogFilterNote"
}

function Get-ClassKey {
  $drv = (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data
  if ($drv) { "HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Class\$drv" } else { '' }
}
function Get-ScopeKey { if ($Scope -ceq 'P') { $paramKey } elseif ($Scope -ceq 'C') { Get-ClassKey } else { '' } }
# REG_DWORD 读出来是 Int32，0x80000000 及以上的值是负数，转成 [uint32] 会抛异常。.NET 把负的 Int32 格式化成十六进制时
# 写出 32 位补码（-1 写成 ffffffff），与“负数取其补码”的约定一致。不是 REG_DWORD 的值返回 $null。
function Format-RegDword($Raw) {
  if ($Raw -is [int] -or $Raw -is [uint32]) { return '0x{0:x}' -f $Raw }
  $null
}
# swset 的 -Value 换成 REG_DWORD 的 32 位无符号值，负数取其补码。范围是 -2147483648 到 4294967295（运行器读入判据时
# 已按此核对）；超出时返回 $null，不截断。
function ConvertTo-RegDword([long]$V) {
  if ($V -lt -2147483648L -or $V -gt 4294967295L) { return $null }
  [uint32]($V -band 0xFFFFFFFFL)
}
function Read-Value([string]$Key, [string]$ValueName) {
  if (-not $Key -or -not (Test-Path -LiteralPath "Registry::$Key")) { return 'RVAL nokey' }
  $p = Get-ItemProperty -LiteralPath "Registry::$Key" -Name $ValueName -ErrorAction SilentlyContinue
  if ($null -eq $p) { return 'RVAL absent' }
  $raw = $p.$ValueName
  $hex = Format-RegDword $raw
  if ($null -eq $hex) { return "RVAL type $(if ($null -eq $raw) { 'null' } else { $raw.GetType().Name })" }
  "RVAL $hex"
}
# 内核日志的长度（字节）；文件不在（卸载之后、驱动再次加载之前）时为 0，klen 照常回答一个数。
function Get-KlogLength {
  if (Test-Path -LiteralPath $KernelLog -PathType Leaf) { return (Get-Item -LiteralPath $KernelLog).Length }
  0
}
function Read-From([string]$Path, [long]$Offset) {
  # 文件不在（卸载之后、驱动再次加载之前）按空文件读：什么也不读，下一次仍从这个偏移起。
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { $script:ReadEnd = $Offset; return '' }
  $f = [IO.File]::Open($Path, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
  try {
    # 偏移超过长度时什么也不读，下一次增量读仍从这个偏移起（文件长过它之后才有内容）
    if ($Offset -gt $f.Length) { $script:ReadEnd = $Offset; return '' }
    [void]$f.Seek($Offset, 'Begin')
    $sr = [IO.StreamReader]::new($f, [Text.Encoding]::UTF8, $true, 65536, $true)
    try { $sr.ReadToEnd(); $script:ReadEnd = $f.Position } finally { $sr.Dispose() }
  } finally { $f.Dispose() }
}
# 当前日志文件自 From 起新写的整行：读到文件此刻的末尾，只取到最后一个换行为止（不完整的一行留到下一次）。
# 返回 Text（这几行，不含最后的换行）与 Next（下一次的起点，即最后一个换行之后）。
function Read-KlogNewLines([long]$From) {
  # 文件还不在（驱动还没有新建它）：这一次没有新行，下一次仍从 From 读起。
  if (-not (Test-Path -LiteralPath $KernelLog -PathType Leaf)) { return [pscustomobject]@{ Text = ''; Next = $From } }
  $f = [IO.File]::Open($KernelLog, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
  $got = 0
  try {
    # 两次读之间最多写入半秒的日志；上限取轮转的最大份长 64 MiB，读入一个数组放得下
    $n = [int][Math]::Min([Math]::Max($f.Length - $From, 0L), 64MB)
    $buf = [byte[]]::new($n)
    [void]$f.Seek($From, 'Begin')
    while ($got -lt $n) { $r = $f.Read($buf, $got, $n - $got); if ($r -le 0) { break }; $got += $r }
  } finally { $f.Dispose() }
  $end = if ($got -gt 0) { [Array]::LastIndexOf($buf, [byte]10, $got - 1) } else { -1 }
  if ($end -lt 0) { return [pscustomobject]@{ Text = ''; Next = $From } }
  [pscustomobject]@{ Text = [Text.Encoding]::UTF8.GetString($buf, 0, $end); Next = $From + $end + 1 }
}
# wait-klog 读到的一批整行：逐行看开机边界（时间戳比上一行退回 5 秒以上，与 Get-KlogLines 同一判法）与正则，
# 更新并返回状态 State：Hit（当前这次开机里第一条匹配的行，没有时为空串）、Count（当前这次开机已读的非空行数）、
# Last（最后一个时间戳，没有时为 $null）。遇到开机边界时此前的匹配与计数都作废，只看当前这次开机。
function Step-KlogWait($State, [string[]]$Lines, [regex]$Rx) {
  $stamp = [regex]'^\[\s*([0-9]+\.[0-9]+)\]'
  $inv = [Globalization.CultureInfo]::InvariantCulture
  foreach ($l in $Lines) {
    $m = $stamp.Match($l)
    if ($m.Success) {
      $t = [double]::Parse($m.Groups[1].Value, $inv)
      if ($null -ne $State.Last -and $t -lt $State.Last - 5) { $State.Hit = ''; $State.Count = 0 }
      $State.Last = $t
    }
    if ($l) { $State.Count++ }
    if (-not $State.Hit -and $Rx.IsMatch($l)) { $State.Hit = $l }
  }
  $State
}
# 用 NTFS 文件 ID 区分未轮转、轮转一次、轮转多次（.log.2..N）与超出保留份数。规则与 tools/install-resident.ps1 的 Get-StartOkReadPlan 兼容。
# OlderFileIds 为 .log.2、.log.3…（下标 0 对应 .log.2）的 NTFS 文件 ID 数组，缺省为空。
# 以下两个纯函数与 tools/board/crit-klog.ps1 的 Get-KlogReadPlan、Find-KlogBootStart 逐字相同（两个脚本上传时各带一份），
# 改动时两份一起改。
function Get-KlogReadPlan([string]$MarkFileId, [long]$MarkLength, [string]$CurrentFileId, [string]$OldFileId, [string[]]$OlderFileIds = @()) {
  if (-not $MarkFileId -or $MarkLength -lt 0 -or -not $CurrentFileId) {
    return [pscustomobject]@{ Valid = $false; Rotation = 'unknown'; CurrentOffset = 0L; OldOffset = $null; Gen = -1; Reason = 'file identity or mark is unreadable' }
  }
  if ($CurrentFileId -ieq $MarkFileId) {
    return [pscustomobject]@{ Valid = $true; Rotation = 'none'; CurrentOffset = $MarkLength; OldOffset = $null; Gen = 0; Reason = '' }
  }
  if ($OldFileId -and $OldFileId -ieq $MarkFileId) {
    return [pscustomobject]@{ Valid = $true; Rotation = 'once'; CurrentOffset = 0L; OldOffset = $MarkLength; Gen = 1; Reason = '' }
  }
  for ($gi = 0; $gi -lt $OlderFileIds.Count; $gi++) {
    if ($OlderFileIds[$gi] -and $OlderFileIds[$gi] -ieq $MarkFileId) {
      return [pscustomobject]@{ Valid = $true; Rotation = 'multi'; CurrentOffset = 0L; OldOffset = $MarkLength; Gen = ($gi + 2); Reason = '' }
    }
  }
  return [pscustomobject]@{ Valid = $false; Rotation = 'multiple-or-unknown'; CurrentOffset = 0L; OldOffset = $null; Gen = -1; Reason = 'the mark file is neither the current log nor .log.1..N' }
}
# 行首时间戳是开机以来的秒数（驱动取 KeQueryInterruptTimePrecise）；同一次开机里各行的先后最多差零点几秒，
# 退回 5 秒以上只能是又开了一次机。返回最后一条边界之后的起点：OldStart 是 .log.1 中从这一行起（-1 表示不要
# .log.1），CurrentStart 是当前文件中从这一行起；Found 为假表示两份文件里都没有边界。
function Find-KlogBootStart([string[]]$OldLines, [string[]]$CurrentLines) {
  $stamp = [regex]'^\[\s*([0-9]+\.[0-9]+)\]'
  $inv = [Globalization.CultureInfo]::InvariantCulture
  $last = $null
  $found = $false
  $oldStart = -1
  $curStart = 0
  $i = 0
  foreach ($l in $OldLines) {
    $m = $stamp.Match($l)
    if ($m.Success) {
      $t = [double]::Parse($m.Groups[1].Value, $inv)
      if ($null -ne $last -and $t -lt $last - 5) { $found = $true; $oldStart = $i; $curStart = 0 }
      $last = $t
    }
    $i++
  }
  $i = 0
  foreach ($l in $CurrentLines) {
    $m = $stamp.Match($l)
    if ($m.Success) {
      $t = [double]::Parse($m.Groups[1].Value, $inv)
      if ($null -ne $last -and $t -lt $last - 5) { $found = $true; $oldStart = -1; $curStart = $i }
      $last = $t
    }
    $i++
  }
  return [pscustomobject]@{ Found = $found; OldStart = $oldStart; CurrentStart = $curStart }
}
# 长步骤采集循环用：通过 kernel32 GetFileInformationByHandleEx(FileIdInfo=18) 零子进程取 128 位 NTFS File ID，
# 输出格式与 fsutil file queryfileid 逐位一致（0x + 32 位小写十六进制），仅在 run-step -KlogCap 启动时编译一次，
# 免去高频轮询反复起 fsutil.exe 的开销与竞态窗口。
$script:FastFileIdReady = $false
function Initialize-FastFileId {
  if ($script:FastFileIdReady) { return }
  if (-not ('RkBoardFileId' -as [type])) {
    try {
      Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;
public static class RkBoardFileId {
  [StructLayout(LayoutKind.Sequential)]
  public struct FILE_ID_INFO {
    public ulong VolumeSerialNumber;
    [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)]
    public byte[] FileId;
  }
  [DllImport("kernel32.dll", SetLastError = true)]
  private static extern bool GetFileInformationByHandleEx(SafeFileHandle hFile, int FileInformationClass, out FILE_ID_INFO lpFileInformation, uint dwBufferSize);
  public static string Query(string path) {
    try {
      using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
        FILE_ID_INFO info;
        if (!GetFileInformationByHandleEx(fs.SafeFileHandle, 18, out info, (uint)Marshal.SizeOf(typeof(FILE_ID_INFO)))) return "";
        var sb = new StringBuilder("0x", 34);
        for (int i = 15; i >= 0; i--) sb.Append(info.FileId[i].ToString("x2"));
        return sb.ToString();
      }
    } catch { return ""; }
  }
}
'@ -ErrorAction Stop
    } catch { return }
  }
  $script:FastFileIdReady = $true
}
# fsutil 返回的 NTFS File ID 在改名后不变；创建时间不能代替文件身份。输出与 install-resident.ps1 的解析相同。
function Get-LogFileId([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { return '' }
  if ($script:FastFileIdReady) {
    $fast = [RkBoardFileId]::Query($Path)
    if ($fast) { return $fast }
  }
  try {
    $out = @(& fsutil.exe file queryfileid $Path 2>$null | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { return '' }
    foreach ($line in $out) {
      if ($line -match '(?i)File ID is (0x[0-9a-f]+)') { return $Matches[1].ToLowerInvariant() }
      # 非英文系统上 fsutil 的输出把 "File ID is" 译成别的文字（本机实测中文是 "文件 ID 为"）：报文里只有一个
      # 0x 开头的文件 ID，取它；这不是另一种格式，只是不依赖那一句的译文。
      if ($line -match '(?i)(0x[0-9a-f]{8,})') { return $Matches[1].ToLowerInvariant() }
    }
  } catch { }
  return ''
}
# 用户态驱动日志的首行指纹：文件开头到第一个换行（不含换行，至多 1024 字节）的 SHA-256 取前 16 个十六进制字符（小写）；
# 空文件或首字节即换行时为 -，读不出时为 ?。驱动碰上同进程号的旧文件时截断重写（首行换成新进程的 open 行），同一进程
# 追加时首行不变：umdmark 记下步前的一次，umdlogs 与步后的比，两次不同时整份都是这一步写的（Get-UmdCutFrom）。
# 按读打开并放行读写与删除，不挡驱动打开。
function Get-UmdLogHead([string]$Path) {
  try {
    $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
    try { $buf = [byte[]]::new(1024); $n = $fs.Read($buf, 0, $buf.Length) } finally { $fs.Dispose() }
  } catch { return '?' }
  $end = [Array]::IndexOf($buf, [byte]10, 0, $n)
  if ($end -lt 0) { $end = $n }
  if ($end -le 0) { return '-' }
  $line = [byte[]]::new($end)
  [Array]::Copy($buf, $line, $end)
  [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($line)).Substring(0, 16).ToLowerInvariant()
}
# umdlogs 的切点：一份用户态驱动日志里这一步写的部分不早于哪个字节。Before 是步前的长度（步前没有这份时为 -1），
# HeadBefore、HeadAfter 是步前、步后的首行指纹（Get-UmdLogHead），Length 是步后的长度。返回 From 与 Why：
#   - 步前没有（new）或比步前短（shorter，这一步里删掉重建或截短过）：整份都是这一步写的，从 0 起；
#   - 首行指纹两次都读到了、且不同（rewritten）：现行驱动碰上同进程号的旧文件时截断重写，新进程写得比旧文件长时文件
#     并不变短，只能靠首行认出；从 0 起；
#   - 其余（appended）：步前已在的进程接着写，或旧版驱动在进程号复用时接在旧进程的行后面写（可能隔了几次开机），
#     步前长度之前的行不是这一步写的，从 Before 起。指纹缺（标记出自旧版本）或读不出（?）时同样按长度切。
# 切点之后再从第一行 open 行起取（umdlogs）：切点与 open 行之间是步前就开着这份日志的进程写的。
function Get-UmdCutFrom([long]$Before, [string]$HeadBefore, [long]$Length, [string]$HeadAfter) {
  if ($Before -lt 0) { return [pscustomobject]@{ From = 0L; Why = 'new' } }
  if ($Before -gt $Length) { return [pscustomobject]@{ From = 0L; Why = 'shorter' } }
  $known = '^([0-9a-f]{16}|-)$'
  if ($HeadBefore -cmatch $known -and $HeadAfter -cmatch $known -and $HeadBefore -cne $HeadAfter) { return [pscustomobject]@{ From = 0L; Why = 'rewritten' } }
  [pscustomobject]@{ From = $Before; Why = 'appended' }
}
function Get-DevProb([string]$Id = $gpu) {
  $d = Get-PnpDevice -InstanceId $Id -ErrorAction SilentlyContinue
  $p = (Get-PnpDeviceProperty -InstanceId $Id -KeyName DEVPKEY_Device_ProblemCode -ErrorAction SilentlyContinue).Data
  'PNPPROB ' + $(if ($null -ne $p) { [int]$p } else { 'unknown' }) + ' ' + $(if ($d) { $d.Status } else { 'absent' })
}
function Get-ConsoleUser {
  try { (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10).UserName } catch { '' }
}
# 外部程序的输出去掉空行后的末行，写进一行回答里。
function Get-LastLine([object[]]$Out) { (@($Out | ForEach-Object { "$_".Trim() } | Where-Object { $_ }) | Select-Object -Last 1) }

# 根进程的全部后代（子、孙…），按 Win32_Process 的 ParentProcessId 逐层展开。读不出时返回空表：这时只按根进程判，
# 结束的子进程数可能比实际的少，不因此不结束。
function Get-StepDescendant([int]$RootPid) {
  $out = [Collections.Generic.List[int]]::new()
  try {
    $all = @(Get-CimInstance -ClassName Win32_Process -OperationTimeoutSec 10 | Select-Object ProcessId, ParentProcessId)
    $frontier = @($RootPid)
    foreach ($round in 1..8) {
      if (-not $frontier.Count) { break }
      $next = @($all | Where-Object { $frontier -contains [int]$_.ParentProcessId } | ForEach-Object { [int]$_.ProcessId })
      if (-not $next.Count) { break }
      foreach ($i in $next) { if (-not $out.Contains($i)) { $out.Add($i) } }
      $frontier = $next
    }
  } catch { }
  , $out
}
# 结束一个步骤的整棵进程树：先数一遍后代，再 taskkill /T /F /PID，然后等根进程与开头数到的全部后代都退掉，整棵树都
# 不在了才算 Ended。开发板上这一步起的程序（pwsh 与它 Start-Process 起的探针）都在树里，/T 一并结束。
# 只看根进程不够：根进程（步骤的 pwsh）退了、它起的探针却可能还在。GPU 卡死时用过 GPU 的进程线程卡在内核里等 GPU，
# TerminateProcess 成功了也退不掉（板上实测：deqp-vk 在超时被杀之后又留了 3 个小时，每个只剩一个线程）。
# 5 秒后还在的进程逐个再 Stop-Process 一次；到 $StepStuckMs 仍在的，Stop-Process 没报错的记 stuck（终止已经发出、
# 进程退不掉，就是上面那种卡死），报错的记 denied（无权结束，不是卡死）。返回 Killed、Ended 与 Left（各留下的进程一行，
# 写法同 STEP-LEFT 行）。
$StepStuckMs = 20000
function Stop-StepTree([int]$StepPid) {
  $kids = Get-StepDescendant $StepPid
  $null = & taskkill.exe /T /F /PID $StepPid 2>&1
  $tree = @($StepPid) + @($kids)
  $denied = @{}
  $retried = $false
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $alive = @()
  while ($true) {
    $alive = @($tree | Where-Object { Get-Process -Id $_ -ErrorAction SilentlyContinue })
    if (-not $alive.Count -or $sw.ElapsedMilliseconds -ge $StepStuckMs) { break }
    if (-not $retried -and $sw.ElapsedMilliseconds -ge 5000) {
      $retried = $true
      foreach ($a in $alive) {
        try { Stop-Process -Id $a -Force -ErrorAction Stop }
        catch { if (Get-Process -Id $a -ErrorAction SilentlyContinue) { $denied[$a] = "$($_.Exception.Message)" } }
      }
    }
    Start-Sleep -Milliseconds 250
  }
  $killed = @($kids | Where-Object { -not (Get-Process -Id $_ -ErrorAction SilentlyContinue) }).Count
  $left = foreach ($a in $alive) {
    $p = Get-Process -Id $a -ErrorAction SilentlyContinue
    if (-not $p) { continue }
    $n = try { $p.Threads.Count } catch { -1 }
    $state = if ($denied.ContainsKey($a)) { 'denied' } else { 'stuck' }
    "STEP-LEFT pid=$a name=$($p.ProcessName) threads=$n state=$state after_ms=$($sw.ElapsedMilliseconds)"
  }
  [pscustomobject]@{ Killed = $killed; Ended = (-not @($left).Count); Left = @($left) }
}
# 步骤脚本里写死的驱动包目录必须还在板上，否则不跑这一步。脚本里有 C:\rock5t\drivers\rk3588gpu\<版本> 这类字面路径
# （{pkg}、{probe} 都由电脑一侧换成当次安装的包），跑之前逐个看一遍：包被删掉之后路径不在，程序与探针都找不到，
# 读数全成 -1。工作目录里的步骤脚本是电脑一侧每次运行前重传的同名文件；上传没落地时留下的还是上一次的脚本，它指的
# 是那一批的包——VID-ENG-MCORE:rtpm-pair 曾这样按上一批的包跑了三轮，gpudiag 与 vdecprobe 都不在，三轮读数全是 -1。
# 返回脚本点到的、板上不存在的包目录（去重）；都在或没有这类字面路径时返回空数组。
function Get-StepScriptMissingPackage([string]$Path) {
  $rx = '(?i)C:[\\/]+rock5t[\\/]+drivers[\\/]+rk3588gpu[\\/]+[^''"\\/\s,;)]+'
  $out = [Collections.Generic.List[string]]::new()
  foreach ($l in [IO.File]::ReadAllLines($Path)) {
    foreach ($m in [regex]::Matches("$l", $rx)) {
      $p = $m.Value
      if (-not $out.Contains($p) -and -not (Test-Path -LiteralPath $p)) { $out.Add($p) }
    }
  }
  $out.ToArray()
}
# step.pid 记下的进程号（run-step 起步骤时写入）。没有这个文件或读不成数字时返回 0。
function Get-StepPidFile {
  $f = Join-Path $WorkDir 'step.pid'
  if (-not (Test-Path -LiteralPath $f)) { return 0 }
  $t = "$(@([IO.File]::ReadAllLines($f)) | Select-Object -First 1)".Trim()
  if ($t -match '^\d+$') { return [int]$t }
  0
}
function Get-BgPidFile([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return 0 }
  try {
    $chunk = Read-StepOutput $Path
    $t = if ($chunk.Count) { "$($chunk[0])".Trim() } else { '' }
    if ($t -match '^\d+$') { return [int]$t }
  } catch { }
  0
}
# 后台步骤的包装脚本到底起来没有：bg-start 等它写自己的进程号，bg-wait 的轮询行报它。纯函数，四个入参都是板上能直接读到的
# 事实：wrap.pid 里读到的进程号（还没写出时为 0）、步骤 pid 文件里读到的进程号（同上）、.done 是否已落盘、bg-start 自己起的
# 那个包装进程的进程号与它是否还活着（会话 1 的计划任务由任务计划起，拿不到进程号时为 0，这时只能看文件）。
# 返回 started（包装脚本跑起来了：三个文件里有一个就说明它执行到了自己的第一句之后）、dead（自己起的包装进程一个文件都没
# 写就退了，重起一次才值得）、timeout（等满限时仍没写出）、starting（继续等）。
function Get-BgWrapStartState {
  param(
    [int]$WrapPidFile = 0,
    [int]$StepPidFile = 0,
    [bool]$DonePresent = $false,
    [int]$LaunchedPid = 0,
    [bool]$LaunchedAlive = $false,
    [int]$ElapsedMs = 0,
    [int]$LimitMs = 0
  )
  if ($WrapPidFile -gt 0 -or $StepPidFile -gt 0 -or $DonePresent) { return 'started' }
  if ($LaunchedPid -gt 0 -and -not $LaunchedAlive) { return 'dead' }
  if ($ElapsedMs -ge $LimitMs) { return 'timeout' }
  'starting'
}
# bg-start 两次都没等到包装脚本写自己的进程号时的那一行：执行层按这一行的前缀把这一步判 INVALID，所以原文在这里固定下来。
function Format-BgWrapStartError([string]$BgName, [int]$Seconds, [int]$Tries) {
  "ERROR bg-start: the wrapper did not start within $Seconds s (name=$BgName, tries=$Tries; it wrote neither bg-$BgName.wrap.pid nor bg-$BgName.pid nor bg-$BgName.done; the process tree of the last try was ended)"
}
function Read-BgOutputLines([string]$OutFile, [string]$ErrFile, [string]$DestFile) {
  $lines = [Collections.Generic.List[string]]::new()
  foreach ($p in $OutFile, $ErrFile) {
    if (Test-Path -LiteralPath $p -PathType Leaf) {
      try {
        $chunk = Read-StepOutput $p
        foreach ($l in $chunk) { $lines.Add("$l") }
      } catch { }
    }
  }
  $arr = $lines.ToArray()
  if ($DestFile) {
    try { [IO.File]::WriteAllLines($DestFile, [string[]]$arr) } catch { }
  }
  , $arr
}
function Stop-BgProcessTree([string]$BgName, [int]$StepPid, [int]$WrapPid) {
  $killed = 0
  $stepAlive = ($StepPid -gt 0) -and [bool](Get-Process -Id $StepPid -ErrorAction SilentlyContinue)
  if ($stepAlive) {
    $r1 = Stop-StepTree $StepPid
    $killed += $r1.Killed
  }
  $wrapAlive = ($WrapPid -gt 0) -and ($WrapPid -ne $StepPid) -and [bool](Get-Process -Id $WrapPid -ErrorAction SilentlyContinue)
  if ($wrapAlive) {
    $r2 = Stop-StepTree $WrapPid
    $killed += $r2.Killed
  }
  $taskFile = Join-Path $WorkDir "bg-$BgName.task"
  if (Test-Path -LiteralPath $taskFile -PathType Leaf) {
    $tChunk = Read-StepOutput $taskFile
    $tn = if ($tChunk.Count) { "$($tChunk[0])".Trim() } else { '' }
    if ($tn) {
      Stop-ScheduledTask -TaskName $tn -ErrorAction SilentlyContinue
      Unregister-ScheduledTask -TaskName $tn -Confirm:$false -ErrorAction SilentlyContinue
    }
  }
  $stepGone = ($StepPid -le 0) -or -not [bool](Get-Process -Id $StepPid -ErrorAction SilentlyContinue)
  $wrapGone = ($WrapPid -le 0) -or -not [bool](Get-Process -Id $WrapPid -ErrorAction SilentlyContinue)
  [pscustomobject]@{ Killed = $killed; Ended = ($stepGone -and $wrapGone) }
}
function Remove-BgStateFiles([string]$BgName) {
  $taskFile = Join-Path $WorkDir "bg-$BgName.task"
  if (Test-Path -LiteralPath $taskFile -PathType Leaf) {
    $tChunk = Read-StepOutput $taskFile
    $tn = if ($tChunk.Count) { "$($tChunk[0])".Trim() } else { '' }
    if ($tn) {
      Stop-ScheduledTask -TaskName $tn -ErrorAction SilentlyContinue
      Unregister-ScheduledTask -TaskName $tn -Confirm:$false -ErrorAction SilentlyContinue
    }
  }
  foreach ($suf in '.pid', '.wrap.pid', '.done', '.done.tmp', '.task') {
    Remove-Item -LiteralPath (Join-Path $WorkDir "bg-$BgName$suf") -Force -ErrorAction SilentlyContinue
  }
}
# 步骤输出文件的各行，以允许别人同时读写的方式打开。进程树刚被 taskkill 结束时，树里还在退出的进程可能仍握着继承来的
# 重定向句柄，ReadAllLines（只许别人读）这时会报文件正被另一进程使用，STEP-TIMEOUT 一行就写不出来。
function Read-StepOutput([string]$Path) {
  $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
  try {
    $sr = [IO.StreamReader]::new($fs)
    $lines = [Collections.Generic.List[string]]::new()
    while ($null -ne ($l = $sr.ReadLine())) { $lines.Add($l) }
    , $lines.ToArray()
  } finally { $fs.Dispose() }
}

# 板上装的是哪一个包（probe 的 package.version 与 package.dir）。纯函数，入参是 GPU 设备现在的驱动版本、实装状态
# installed-state.json 的全文（文件不在时为 $null）、读文件时的错误（读出了时为空串）与包目录的上级目录。
# 实装状态由 tools\install-resident.ps1 写：run 记最近一次装包（package 包版本、dir 包目录、state），
# components.kmd.installed_version 记这一次装完之后 GPU 设备应在用的驱动版本。内容未变的组件保留旧版本时，那里是保留的
# 旧版本而不是本包的版本号，所以设备的驱动版本不能拿来认包。
# 下列三条都成立时认 run 记的包（Source 为 installed-state）：最近一次装包的 state 为 ok；记了 package 与 dir；记录的 KMD
# 版本等于设备现在的驱动版本（不等说明驱动之后经别的途径换过，记录已过时）。任一条不成立时按设备的驱动版本认包
# （Source 为 driver，包目录取 <Root>\<驱动版本>），Why 写明没有用实装状态的原因。
# 返回 @{ Version; Dir; Source; Why }。
function Get-ProbePackage {
  param([string]$DriverVersion, $StateText, [string]$StateError, [string]$Root)
  $why = ''
  $run = $null; $kmd = $null
  if ($StateError) { $why = "installed-state.json cannot be read ($StateError)" }
  elseif ($null -eq $StateText) { $why = 'no installed-state.json' }
  else {
    $st = $null
    try { $st = "$StateText" | ConvertFrom-Json -AsHashtable -ErrorAction Stop } catch { $why = "installed-state.json is not JSON ($($_.Exception.Message))" }
    if (-not $why) {
      if ($st -isnot [Collections.IDictionary] -or "$($st['schema'])" -ne '1') { $why = 'installed-state.json is not schema 1' }
      else {
        if ($st['run'] -is [Collections.IDictionary]) { $run = $st['run'] }
        if ($st['components'] -is [Collections.IDictionary] -and $st['components']['kmd'] -is [Collections.IDictionary]) { $kmd = $st['components']['kmd'] }
      }
    }
  }
  if (-not $why) {
    $pkg = if ($run) { "$($run['package'])" } else { '' }
    $dir = if ($run) { "$($run['dir'])" } else { '' }
    $state = if ($run) { "$($run['state'])" } else { '' }
    $kv = if ($kmd) { "$($kmd['installed_version'])" } else { '' }
    if (-not $pkg -or -not $dir) { $why = 'installed-state.json records no package or directory for the last install' }
    elseif ($state -cne 'ok') { $why = "the last install in installed-state.json (package $pkg) is '$state', not ok" }
    elseif (-not $kv) { $why = "installed-state.json records no KMD version after package $pkg" }
    elseif ($kv -cne $DriverVersion) { $why = "installed-state.json records KMD $kv after package $pkg, but the GPU runs '$DriverVersion' (the record is stale)" }
    else { return [pscustomobject]@{ Version = $pkg; Dir = $dir; Source = 'installed-state'; Why = '' } }
  }
  # 原因写在一行 FACT 里：异常的原文可能带换行。
  [pscustomobject]@{ Version = $DriverVersion; Dir = "$($Root.TrimEnd('\'))\$DriverVersion"; Source = 'driver'; Why = ($why -replace '\s*[\r\n]+\s*', ' ') }
}

# 发现同目录现存轮转代（.log.1 至 .log.16）的 NTFS 文件 ID：未轮转或命中 .log.1 时立即返回，避免多余的 fsutil 调用。
function Get-KlogRotatedIds([string]$LogPath, [string]$MarkId, [string]$CurId) {
  $maxGen = 0
  for ($g = 1; $g -le 16; $g++) {
    if ([IO.File]::Exists("$LogPath.$g")) { $maxGen = $g }
  }
  if ($CurId -and $MarkId -and $CurId -ieq $MarkId) {
    return [pscustomobject]@{ OldId = ''; OlderIds = [string[]]@(); MaxGen = $maxGen }
  }
  $oldId = if ($maxGen -ge 1 -and [IO.File]::Exists("$LogPath.1")) { Get-LogFileId "$LogPath.1" } else { '' }
  if ($oldId -and $MarkId -and $oldId -ieq $MarkId) {
    return [pscustomobject]@{ OldId = $oldId; OlderIds = [string[]]@(); MaxGen = $maxGen }
  }
  $older = [Collections.Generic.List[string]]::new()
  for ($g = 2; $g -le $maxGen; $g++) {
    $gp = "$LogPath.$g"
    $gid = if ([IO.File]::Exists($gp)) { Get-LogFileId $gp } else { '' }
    $older.Add($gid)
    if ($gid -and $MarkId -and $gid -ieq $MarkId) { break }
  }
  [pscustomobject]@{ OldId = $oldId; OlderIds = $older.ToArray(); MaxGen = $maxGen }
}

# 内核日志自偏移起的各行：首项是 KLOGR 头，其后是日志的行，开机边界之前插一行 KLOGR boot: …。
# 给了 MarkId 时按文件 ID 判轮转：标记的文件是当前文件 → 自偏移读；是 .log.1..N → 先读标记所在代自偏移起，
# 再依次读较新各代与当前文件全文；都不是（轮转超过保留份数或身份读不出）→ 首行 KLOGR incomplete: …，现存各代与当前文件都读全文。
# 不给 MarkId 时只按偏移（旧行为）。读出的每段按换行切开逐行写出，段尾的换行留下一个空串。
# 给了 Filter（New-KlogKeepFilter 编出的委托）时每段先筛掉不留的 D 级行，筛掉的行数累加到 $script:KlogDropped；
# 开机边界只在留下的行之间判：边界两侧留下的行通常相隔几分钟以上，判定层也不读 KLOGR boot 行。
function Get-KlogLines([long]$Offset, [string]$MarkId = '', $Filter = $null) {
  $out = [Collections.Generic.List[string]]::new()
  $chunks = [Collections.Generic.List[string]]::new()
  $old = "$KernelLog.1"
  $oldExists = Test-Path -LiteralPath $old
  # 内核日志文件不在（卸载之后、驱动再次加载之前）：长度按 0，头行照常写，另写一行说明；驱动新建文件后从 0 读起。
  $len = Get-KlogLength
  if (-not (Test-Path -LiteralPath $KernelLog -PathType Leaf)) {
    $out.Add("KLOGR from 0 of 0")
    $out.Add("KLOGR missing: $KernelLog does not exist (no driver has written it since it was removed); read as an empty log")
    return , $out
  }
  if ($MarkId) {
    $curId = Get-LogFileId $KernelLog
    $rot = Get-KlogRotatedIds $KernelLog $MarkId $curId
    $plan = Get-KlogReadPlan $MarkId $Offset $curId $rot.OldId $rot.OlderIds
    if ($plan.Valid -and $plan.Rotation -eq 'none') {
      $out.Add("KLOGR from $Offset of $len")
      $chunks.Add((Read-From $KernelLog $Offset))
    } elseif ($plan.Valid -and $plan.Rotation -eq 'once') {
      $out.Add("KLOGR rotated: the mark file is .log.1; reading $old from $Offset, then $KernelLog from 0")
      $chunks.Add((Read-From $old $Offset))
      $chunks.Add((Read-From $KernelLog 0))
    } elseif ($plan.Valid -and $plan.Rotation -eq 'multi') {
      $gMark = $plan.Gen
      $out.Add("KLOGR rotated: the mark file is .log.$gMark; reading $KernelLog.$gMark from $Offset through $KernelLog")
      $chunks.Add((Read-From "$KernelLog.$gMark" $Offset))
      for ($g = $gMark - 1; $g -ge 1; $g--) {
        if ([IO.File]::Exists("$KernelLog.$g")) { $chunks.Add((Read-From "$KernelLog.$g" 0)) }
      }
      $chunks.Add((Read-From $KernelLog 0))
    } else {
      $out.Add('KLOGR incomplete: the mark file is neither the current log nor .log.1..N (rotated more than kept files, or the file ID was unreadable); reading available rotated logs and the current log whole')
      for ($g = $rot.MaxGen; $g -ge 1; $g--) {
        if ([IO.File]::Exists("$KernelLog.$g")) { $chunks.Add((Read-From "$KernelLog.$g" 0)) }
      }
      $chunks.Add((Read-From $KernelLog 0))
    }
  } elseif ($Offset -le $len) {
    $out.Add("KLOGR from $Offset of $len")
    $chunks.Add((Read-From $KernelLog $Offset))
  } else {
    $out.Add("KLOGR rotated: offset $Offset is beyond length $len; reading $old from $Offset, then $KernelLog from 0")
    if ($oldExists) {
      if ($Offset -le (Get-Item -LiteralPath $old).Length) { $chunks.Add((Read-From $old $Offset)) } else { $chunks.Add((Read-From $old 0)) }
    }
    $chunks.Add((Read-From $KernelLog 0))
  }
  # 行首时间戳是开机以来的秒数（驱动取 KeQueryInterruptTimePrecise）；同一次开机里各行的先后最多差零点几秒，
  # 退回 5 秒以上只能是又开了一次机。
  $stamp = [regex]'^\[\s*([0-9]+\.[0-9]+)\]'
  $inv = [Globalization.CultureInfo]::InvariantCulture
  $last = $null; $lastText = ''
  foreach ($c in $chunks) {
    $lines = $c.Split("`n")
    if ($Filter) {
      $n = $lines.Count
      $lines = [Linq.Enumerable]::ToArray([Linq.Enumerable]::Where($lines, $Filter))
      $script:KlogDropped += $n - $lines.Count
    }
    foreach ($l in $lines) {
      $m = $stamp.Match($l)
      if ($m.Success) {
        $t = [double]::Parse($m.Groups[1].Value, $inv)
        if ($null -ne $last -and $t -lt $last - 5) { $out.Add("KLOGR boot: the timestamp goes back from $lastText s to $($m.Groups[1].Value) s; the lines below are from a later boot") }
        $last = $t; $lastText = $m.Groups[1].Value
      }
      $out.Add($l)
    }
  }
  , $out
}

# ---- 长步骤运行期间增量采集内核日志（run-step -KlogCap） ----
# 以有界块（4 MiB）从 Path 的 From 偏移起流式读入整行（IncludePartial 为真时包含文件尾未换行部分），
# 即时应用 D 级行过滤与开机边界检测并写入 Writer。返回下一次读取的字节偏移。
$script:KlogStampRx = [regex]'^\[\s*([0-9]+\.[0-9]+)\]'
function Write-KlogChunkFromFile {
  param([hashtable]$Cap, [IO.StreamWriter]$Writer, [string]$Path, [long]$From, [bool]$IncludePartial, $Filter)
  if (-not [IO.File]::Exists($Path)) { return $From }
  $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
  try {
    $pos = if ($From -lt 0L) { 0L } else { $From }
    $endLen = $fs.Length
    if ($pos -ge $endLen) { return $pos }
    $chunkMax = 4MB
    $buf = [byte[]]::new([int][Math]::Min($chunkMax, [Math]::Max(4096L, $endLen - $pos)))
    $inv = [Globalization.CultureInfo]::InvariantCulture
    $stamp = $script:KlogStampRx
    while ($pos -lt $endLen) {
      $want = [int][Math]::Min([long]$buf.Length, $endLen - $pos)
      if ($want -le 0) { break }
      [void]$fs.Seek($pos, [IO.SeekOrigin]::Begin)
      $got = 0
      while ($got -lt $want) {
        $rd = $fs.Read($buf, $got, $want - $got)
        if ($rd -le 0) { break }
        $got += $rd
      }
      if ($got -le 0) { break }
      $lastLf = [Array]::LastIndexOf($buf, [byte]10, $got - 1)
      $takeBytes = 0
      $advance = 0
      if ($lastLf -ge 0) {
        $takeBytes = $lastLf
        $advance = $lastLf + 1
      } elseif ($IncludePartial -or $got -ge $chunkMax) {
        $takeBytes = $got
        $advance = $got
      } else {
        break
      }
      $text = [Text.Encoding]::UTF8.GetString($buf, 0, $takeBytes)
      $rawLines = $text.Split("`n")
      if ($Filter) {
        $beforeCnt = $rawLines.Count
        $kept = [Linq.Enumerable]::ToArray([Linq.Enumerable]::Where($rawLines, $Filter))
        $Cap.Dropped += ($beforeCnt - $kept.Count)
      } else {
        $kept = $rawLines
      }
      foreach ($rl in $kept) {
        $cleanL = $rl.TrimEnd("`r")
        $m = $stamp.Match($cleanL)
        if ($m.Success) {
          $t = [double]::Parse($m.Groups[1].Value, $inv)
          if ($null -ne $Cap.LastTs -and $t -lt $Cap.LastTs - 5) {
            $Writer.WriteLine("KLOGR boot: the timestamp goes back from $($Cap.LastTsText) s to $($m.Groups[1].Value) s; the lines below are from a later boot")
            $Cap.Lines++
          }
          $Cap.LastTs = $t
          $Cap.LastTsText = $m.Groups[1].Value
        }
        $Writer.WriteLine($cleanL)
        $Cap.Lines++
      }
      $pos += $advance
    }
    return $pos
  } finally {
    $fs.Dispose()
  }
}

# 单轮增量排水：比较当前日志文件 ID 与上次游标；未轮转仅追加新整行，发生轮转时按 Get-KlogReadPlan 跨 .log.1..N 顺序补齐。
# 驱动轮转改名瞬间（关闭旧文件 → 改名 → 建新文件）可能出现毫秒级空档，遇到当前文件暂不可见或 ID 暂未落定先短暂重试，不误判为 incomplete。
function Invoke-KlogDrainTick {
  param([hashtable]$Cap, [IO.StreamWriter]$Writer, $Filter, [bool]$Final = $false)
  for ($attempt = 0; $attempt -lt 3; $attempt++) {
    if (-not [IO.File]::Exists($KernelLog)) {
      if ($attempt -lt 2) { Start-Sleep -Milliseconds 30; continue }
      return
    }
    $curId = Get-LogFileId $KernelLog
    if ($Cap.CurId) {
      if (-not $curId) {
        if ($attempt -lt 2) { Start-Sleep -Milliseconds 30; continue }
        if (-not $Final) { return }
      }
      if ($curId -and $curId -ieq $Cap.CurId) {
        $next = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path $KernelLog -From $Cap.CurPos -IncludePartial $Final -Filter $Filter
        $Cap.CurPos = $next
        $idAfter = Get-LogFileId $KernelLog
        if ($idAfter -and $idAfter -ieq $curId) { $Writer.Flush(); return }
        if ($attempt -lt 2) { Start-Sleep -Milliseconds 30; continue }
        $Writer.Flush(); return
      }
      $rot = Get-KlogRotatedIds $KernelLog $Cap.CurId $curId
      $plan = Get-KlogReadPlan $Cap.CurId $Cap.CurPos $curId $rot.OldId $rot.OlderIds
      if ($plan.Valid -and $plan.Gen -ge 1) {
        $null = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path "$KernelLog.$($plan.Gen)" -From $Cap.CurPos -IncludePartial $true -Filter $Filter
        for ($g = $plan.Gen - 1; $g -ge 1; $g--) {
          if ([IO.File]::Exists("$KernelLog.$g")) {
            $null = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path "$KernelLog.$g" -From 0L -IncludePartial $true -Filter $Filter
          }
        }
        $Cap.Rotations += $plan.Gen
        $Cap.CurId = $curId
        $Cap.CurPos = 0L
        $next = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path $KernelLog -From 0L -IncludePartial $Final -Filter $Filter
        $Cap.CurPos = $next
        $idAfter = Get-LogFileId $KernelLog
        if ($idAfter -and $idAfter -ieq $curId) { $Writer.Flush(); return }
        if ($attempt -lt 2) { Start-Sleep -Milliseconds 30; continue }
        $Writer.Flush(); return
      }
      if ($attempt -lt 2) { Start-Sleep -Milliseconds 30; continue }
      $Cap.Incomplete = $true
      if (-not $Cap.GapWhy) { $Cap.GapWhy = 'rotated past all kept .log.1..N between capture polls' }
      for ($g = $rot.MaxGen; $g -ge 1; $g--) {
        if ([IO.File]::Exists("$KernelLog.$g")) {
          $null = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path "$KernelLog.$g" -From 0L -IncludePartial $true -Filter $Filter
        }
      }
      $Cap.CurId = $curId
      $Cap.CurPos = 0L
      $Cap.CurPos = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path $KernelLog -From 0L -IncludePartial $Final -Filter $Filter
      $Writer.Flush()
      return
    }
    $curLen = (Get-Item -LiteralPath $KernelLog).Length
    if ($curLen -lt $Cap.CurPos) {
      if ([IO.File]::Exists("$KernelLog.1")) {
        $null = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path "$KernelLog.1" -From $Cap.CurPos -IncludePartial $true -Filter $Filter
      }
      $Cap.Rotations++
      $Cap.CurPos = 0L
    }
    $Cap.CurPos = Write-KlogChunkFromFile -Cap $Cap -Writer $Writer -Path $KernelLog -From $Cap.CurPos -IncludePartial $Final -Filter $Filter
    if ($curId) { $Cap.CurId = $curId }
    $Writer.Flush()
    return
  }
}

function Get-KlogCapInfo([string]$CapName) {
  if (-not $CapName) { return $null }
  $txt = Join-Path $WorkDir "$CapName.txt"
  $metaPath = Join-Path $WorkDir "$CapName.meta.json"
  if (-not [IO.File]::Exists($txt) -or -not [IO.File]::Exists($metaPath)) { return $null }
  try {
    $meta = [IO.File]::ReadAllText($metaPath) | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    return [pscustomobject]@{ Txt = $txt; MetaPath = $metaPath; Meta = $meta }
  } catch {
    return $null
  }
}
function Remove-KlogCapFiles($CapInfo) {
  if ($null -eq $CapInfo) { return }
  Remove-Item -LiteralPath $CapInfo.Txt, $CapInfo.MetaPath -Force -ErrorAction SilentlyContinue
}

switch -CaseSensitive ($Action) {
  'now' { 'NOW ' + (Get-Date -Format s) }
  'klen' { 'KLOG len=' + (Get-KlogLength) + ' id=' + (Get-LogFileId $KernelLog) }
  'kread' {
    $capInfo = Get-KlogCapInfo $KlogCap
    if ($null -ne $capInfo) {
      "$($capInfo.Meta['header'])"
      $applyFlt = ($null -ne $klogFilter) -and (-not "$($capInfo.Meta['filter'])")
      foreach ($cl in [IO.File]::ReadLines($capInfo.Txt)) {
        if ($applyFlt) {
          if (-not $klogFilter.Invoke($cl)) { $script:KlogDropped++; continue }
        }
        $cl
      }
      if ($KeepHex) {
        if ("$($capInfo.Meta['filter'])") { "$($capInfo.Meta['filter'])" } else { Get-KlogFilterLine }
      }
      if ($CleanCap) { Remove-KlogCapFiles $capInfo }
      break
    }
    if ($Off -lt 0) { 'ERROR kread needs -Off'; exit 4 }
    foreach ($l in (Get-KlogLines $Off $Id $klogFilter)) { $l }
    if ($KeepHex) { Get-KlogFilterLine }
  }
  'kread-gz' {
    # 与 kread 相同的各行（含 KLOGR-FILTER 末行）压缩成一行回传，减少经 ssh 传输的字节数
    $capInfo = Get-KlogCapInfo $KlogCap
    if ($null -ne $capInfo) {
      $u8 = [Text.UTF8Encoding]::new($false)
      $ms = [IO.MemoryStream]::new()
      try {
        $gz = [IO.Compression.GZipStream]::new($ms, [IO.Compression.CompressionLevel]::Fastest, $true)
        try {
          $swGz = [IO.StreamWriter]::new($gz, $u8, 65536, $true)
          $swGz.NewLine = "`n"
          try {
            $swGz.Write("$($capInfo.Meta['header'])")
            $applyFlt = ($null -ne $klogFilter) -and (-not "$($capInfo.Meta['filter'])")
            foreach ($cl in [IO.File]::ReadLines($capInfo.Txt)) {
              if ($applyFlt) {
                if (-not $klogFilter.Invoke($cl)) { $script:KlogDropped++; continue }
              }
              $swGz.Write("`n")
              $swGz.Write($cl)
            }
            if ($KeepHex) {
              $swGz.Write("`n")
              $swGz.Write($(if ("$($capInfo.Meta['filter'])") { "$($capInfo.Meta['filter'])" } else { Get-KlogFilterLine }))
            }
          } finally { $swGz.Dispose() }
        } finally { $gz.Dispose() }
        'KLOGR-GZ ' + [Convert]::ToBase64String($ms.ToArray())
      } finally { $ms.Dispose() }
      if ($CleanCap) { Remove-KlogCapFiles $capInfo }
      break
    }
    if ($Off -lt 0) { 'ERROR kread-gz needs -Off'; exit 4 }
    $lines = Get-KlogLines $Off $Id $klogFilter
    if ($KeepHex) { $lines.Add((Get-KlogFilterLine)) }
    'KLOGR-GZ ' + (ConvertTo-GzBase64 ([Text.UTF8Encoding]::new($false).GetBytes(($lines -join "`n"))))
  }
  'kjudge' {
    # 板上就地判定内核日志：复用同源 kernel-faults.ps1，通过时仅回传摘要，失败时由主机拉全量日志。
    $capInfo = Get-KlogCapInfo $KlogCap
    if ($null -eq $capInfo -and $Off -lt 0) { 'ERROR kjudge needs -Off'; exit 4 }
    if (-not $SpecHex) { 'ERROR kjudge needs -SpecHex'; exit 4 }
    $specJson = ConvertFrom-Hex $SpecHex 'SpecHex'
    try {
      $specObj = $specJson | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    } catch {
      "ERROR bad kjudge spec JSON: $($_.Exception.Message)"; exit 4
    }
    $wantClean = [bool]($specObj['klog_clean'])
    if ($wantClean) {
      $fltPath = $FaultsLib
      if (-not $fltPath) {
        $cand = Join-Path $WorkDir 'kernel-faults.ps1'
        if (Test-Path -LiteralPath $cand -PathType Leaf) { $fltPath = $cand }
      }
      if (-not $fltPath -or -not (Test-Path -LiteralPath $fltPath -PathType Leaf)) {
        'KJUDGE-JSON ' + (@{ ok = $false; pass = $false; error = 'kernel-faults.ps1 not found' } | ConvertTo-Json -Compress)
        break
      }
      . $fltPath
    }
    $maxSample = 3
    if ($specObj.ContainsKey('max_sample') -and [int]$specObj['max_sample'] -ge 1) {
      $maxSample = [Math]::Min(16, [int]$specObj['max_sample'])
    }
    if ($null -ne $capInfo) {
      # 采集文件逐行流式判读（避免把几十万行全部读入内存），只将 W/E 与 sched counts 行送入 Select-KernelFaultLines。
      $header = "$($capInfo.Meta['header'])"
      $headerOk = ($header -match '^KLOGR (from \d+ of \d+|rotated: )')
      $applyFlt = ($null -ne $klogFilter) -and (-not "$($capInfo.Meta['filter'])")
      $errCount = 0
      $errSamples = [Collections.Generic.List[string]]::new()
      $faultCount = 0
      $faultSamples = [Collections.Generic.List[string]]::new()
      $faultCand = [Collections.Generic.List[string]]::new()
      $allPass = $headerOk
      $errRx = [regex]'^\[\s*[0-9.]+\]\s+E\s'
      $weRx = [regex]'^(?:\[\s*[0-9.]+\]\s+)?[WE]\s'
      $matchStates = [Collections.Generic.List[hashtable]]::new()
      $matchOut = [Collections.Generic.List[object]]::new()
      $matchSamples = [Collections.Generic.List[string]]::new()
      if ($headerOk -and $specObj.ContainsKey('match')) {
        foreach ($mItem in @($specObj['match'])) {
          if ($null -eq $mItem) { continue }
          $pat = "$($mItem['pattern'])"
          $minCnt = if ($mItem.ContainsKey('min') -and $null -ne $mItem['min']) { [int]$mItem['min'] } else { 1 }
          $exact = if ($mItem.ContainsKey('count') -and $null -ne $mItem['count']) { [int]$mItem['count'] } else { -1 }
          try {
            $rx = [regex]::new($pat, [Text.RegularExpressions.RegexOptions]::IgnoreCase)
            $matchStates.Add(@{ Id = "$($mItem['id'])"; Rx = $rx; Min = $minCnt; Exact = $exact; Cnt = 0; First = '' })
          } catch {
            $allPass = $false
            $matchOut.Add(@{ id = "$($mItem['id'])"; count = 0; ok = $false; error = $_.Exception.Message })
          }
        }
      }
      $absentStates = [Collections.Generic.List[hashtable]]::new()
      $absentOut = [Collections.Generic.List[object]]::new()
      if ($headerOk -and $specObj.ContainsKey('absent')) {
        foreach ($aItem in @($specObj['absent'])) {
          if ($null -eq $aItem) { continue }
          $pat = "$($aItem['pattern'])"
          try {
            $rx = [regex]::new($pat)
            $absentStates.Add(@{ Id = "$($aItem['id'])"; Rx = $rx; Cnt = 0; First = '' })
          } catch {
            $allPass = $false
            $absentOut.Add(@{ id = "$($aItem['id'])"; count = 0; ok = $false; error = $_.Exception.Message })
          }
        }
      }
      $totalLines = 1
      foreach ($cl in [IO.File]::ReadLines($capInfo.Txt)) {
        if ($applyFlt) {
          if (-not $klogFilter.Invoke($cl)) { $script:KlogDropped++; continue }
        }
        $totalLines++
        if (-not $headerOk) { continue }
        $cleanL = "$cl".TrimEnd("`r")
        if ($wantClean) {
          if ($errRx.IsMatch($cleanL)) {
            $errCount++
            if ($errSamples.Count -lt $maxSample) { $errSamples.Add($cleanL) }
          }
          if ($weRx.IsMatch($cleanL) -or $cleanL.IndexOf('sched counts', [StringComparison]::OrdinalIgnoreCase) -ge 0) {
            $faultCand.Add($cleanL)
          }
        }
        foreach ($ms in $matchStates) {
          if ($ms.Rx.IsMatch($cleanL)) {
            $ms.Cnt++
            if (-not $ms.First) { $ms.First = $cleanL }
            if ($matchSamples.Count -lt 64 -and $ms.Cnt -le [Math]::Max($ms.Min, $(if ($ms.Exact -ge 0) { $ms.Exact } else { 1 }))) {
              $matchSamples.Add($cleanL)
            }
          }
        }
        foreach ($as in $absentStates) {
          if ($as.Rx.IsMatch($cleanL)) {
            $as.Cnt++
            if (-not $as.First) { $as.First = $cleanL }
          }
        }
      }
      if ($headerOk -and $wantClean) {
        $evLines = @(Select-KernelFaultLines ([string[]]$faultCand.ToArray()))
        $faultCount = $evLines.Count
        foreach ($el in $evLines) {
          if ($faultSamples.Count -lt $maxSample) { $faultSamples.Add("$el".TrimEnd("`r")) }
        }
        if ($errCount -gt 0 -or $faultCount -gt 0) { $allPass = $false }
      }
      foreach ($ms in $matchStates) {
        $itemOk = if ($ms.Exact -ge 0) { $ms.Cnt -eq $ms.Exact } else { $ms.Cnt -ge $ms.Min }
        if (-not $itemOk) { $allPass = $false }
        $matchOut.Add(@{ id = $ms.Id; count = $ms.Cnt; ok = $itemOk; sample = $ms.First })
      }
      foreach ($as in $absentStates) {
        $itemOk = ($as.Cnt -eq 0)
        if (-not $itemOk) { $allPass = $false }
        $absentOut.Add(@{ id = $as.Id; count = $as.Cnt; ok = $itemOk; sample = $as.First })
      }
      $fltOut = if ("$($capInfo.Meta['filter'])") { "$($capInfo.Meta['filter'])" } elseif ($KeepHex) { Get-KlogFilterLine } else { '' }
      # 仅在板上判定通过且头有效时清理采集文件；失败时保留供紧随其后的 kread-gz 拉回全量采集日志。
      if ($CleanCap -and $allPass -and $headerOk) { Remove-KlogCapFiles $capInfo }
      $res = [ordered]@{
        ok            = $true
        pass          = $allPass
        header_ok     = $headerOk
        header        = $header
        lines         = $totalLines
        err_count     = $errCount
        err_samples   = @($errSamples)
        fault_count   = $faultCount
        fault_samples = @($faultSamples)
        match         = @($matchOut)
        absent        = @($absentOut)
        samples       = @($matchSamples)
        filter        = $fltOut
      }
      'KJUDGE-JSON ' + ($res | ConvertTo-Json -Depth 6 -Compress)
      break
    }
    # 筛 D 级行不改变判定：klog_clean 只看 E 级行与 kernel-faults.ps1 认的 W、E 级事件行，match、absent 的正则在 -KeepHex 里
    $linesList = Get-KlogLines $Off $Id $klogFilter
    $lines = [string[]]$linesList.ToArray()
    $header = if ($lines.Count -gt 0) { "$($lines[0])" } else { '' }
    $headerOk = ($header -match '^KLOGR (from \d+ of \d+|rotated: )')
    $errCount = 0
    $errSamples = [Collections.Generic.List[string]]::new()
    $faultCount = 0
    $faultSamples = [Collections.Generic.List[string]]::new()
    $allPass = $headerOk
    if ($headerOk -and $wantClean) {
      $errRx = [regex]'^\[\s*[0-9.]+\]\s+E\s'
      foreach ($l in $lines) {
        if ($errRx.IsMatch("$l")) {
          $errCount++
          if ($errSamples.Count -lt $maxSample) { $errSamples.Add("$l".TrimEnd("`r")) }
        }
      }
      $evLines = @(Select-KernelFaultLines ([string[]]$lines))
      $faultCount = $evLines.Count
      foreach ($el in $evLines) {
        if ($faultSamples.Count -lt $maxSample) { $faultSamples.Add("$el".TrimEnd("`r")) }
      }
      if ($errCount -gt 0 -or $faultCount -gt 0) { $allPass = $false }
    }
    $matchOut = [Collections.Generic.List[object]]::new()
    $matchSamples = [Collections.Generic.List[string]]::new()
    if ($headerOk -and $specObj.ContainsKey('match')) {
      foreach ($mItem in @($specObj['match'])) {
        if ($null -eq $mItem) { continue }
        $pat = "$($mItem['pattern'])"
        $minCnt = if ($mItem.ContainsKey('min') -and $null -ne $mItem['min']) { [int]$mItem['min'] } else { 1 }
        $exact = if ($mItem.ContainsKey('count') -and $null -ne $mItem['count']) { [int]$mItem['count'] } else { -1 }
        try {
          $rx = [regex]::new($pat, [Text.RegularExpressions.RegexOptions]::IgnoreCase)
        } catch {
          $allPass = $false
          $matchOut.Add(@{ id = "$($mItem['id'])"; count = 0; ok = $false; error = $_.Exception.Message })
          continue
        }
        $cnt = 0
        $first = ''
        foreach ($l in $lines) {
          if ($rx.IsMatch("$l")) {
            $cnt++
            $cleanL = "$l".TrimEnd("`r")
            if (-not $first) { $first = $cleanL }
            if ($matchSamples.Count -lt 64 -and $cnt -le [Math]::Max($minCnt, $(if ($exact -ge 0) { $exact } else { 1 }))) {
              $matchSamples.Add($cleanL)
            }
          }
        }
        $itemOk = if ($exact -ge 0) { $cnt -eq $exact } else { $cnt -ge $minCnt }
        if (-not $itemOk) { $allPass = $false }
        $matchOut.Add(@{ id = "$($mItem['id'])"; count = $cnt; ok = $itemOk; sample = $first })
      }
    }
    $absentOut = [Collections.Generic.List[object]]::new()
    if ($headerOk -and $specObj.ContainsKey('absent')) {
      foreach ($aItem in @($specObj['absent'])) {
        if ($null -eq $aItem) { continue }
        $pat = "$($aItem['pattern'])"
        try {
          # absent 与 board-checks.ps1 一致，严格区分大小写
          $rx = [regex]::new($pat)
        } catch {
          $allPass = $false
          $absentOut.Add(@{ id = "$($aItem['id'])"; count = 0; ok = $false; error = $_.Exception.Message })
          continue
        }
        $cnt = 0
        $first = ''
        foreach ($l in $lines) {
          if ($rx.IsMatch("$l")) {
            $cnt++
            if (-not $first) { $first = "$l".TrimEnd("`r") }
          }
        }
        $itemOk = ($cnt -eq 0)
        if (-not $itemOk) { $allPass = $false }
        $absentOut.Add(@{ id = "$($aItem['id'])"; count = $cnt; ok = $itemOk; sample = $first })
      }
    }
    $res = [ordered]@{
      ok            = $true
      pass          = $allPass
      header_ok     = $headerOk
      header        = $header
      lines         = $lines.Count
      err_count     = $errCount
      err_samples   = @($errSamples)
      fault_count   = $faultCount
      fault_samples = @($faultSamples)
      match         = @($matchOut)
      absent        = @($absentOut)
      samples       = @($matchSamples)
      filter        = $(if ($KeepHex) { Get-KlogFilterLine } else { '' })
    }
    'KJUDGE-JSON ' + ($res | ConvertTo-Json -Depth 6 -Compress)
  }
  'wait-klog' {
    if ($Off -lt 0) { 'ERROR wait-klog needs -Off'; exit 4 }
    if (-not $Pattern) { 'ERROR wait-klog needs -Pattern or -PatternHex'; exit 4 }
    try { $rx = [regex]::new($Pattern) } catch { "ERROR bad pattern: $($_.Exception.Message)"; exit 4 }
    $limit = if ($TimeoutSec -gt 0) { $TimeoutSec } else { 30 }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # 第一次按标记读全（含轮转、文件 ID 与开机边界的处理），之后每半秒只读当前日志文件新写的整行。文件比上次读到的
    # 位置短，说明轮转过（驱动把当前文件改名为 .log.1、另开新文件），再按标记读全。整份重读每次要读几十 MB、
    # 带 -Id 时还要起两次 fsutil，增量读只读这半秒新写的部分。
    $st = $null
    $pos = 0L
    while ($true) {
      if ($null -ne $st -and [IO.FileInfo]::new($KernelLog).Length -lt $pos) { $st = $null }
      if ($null -eq $st) {
        $all = Get-KlogLines $Off $Id
        # 末项是当前文件里最后一个换行之后的部分：完整时是空串，否则是写了一半的一行，下次从它的行首重读
        $partial = $all[$all.Count - 1]
        $pos = $script:ReadEnd - [Text.Encoding]::UTF8.GetByteCount($partial)
        $body = @($all.GetRange(1, $all.Count - 2) | Where-Object { -not $_.StartsWith('KLOGR ') })
        $st = Step-KlogWait ([pscustomobject]@{ Hit = ''; Count = 0; Last = $null }) $body $rx
      } else {
        $new = Read-KlogNewLines $pos
        if ($new.Next -gt $pos) { $st = Step-KlogWait $st $new.Text.Split("`n") $rx; $pos = $new.Next }
      }
      if ($st.Hit) { "WAITKLOG match after $([int]$sw.Elapsed.TotalSeconds) s: $("$($st.Hit)".TrimEnd("`r"))"; break }
      if ($sw.Elapsed.TotalSeconds -ge $limit) {
        "WAITKLOG timeout after $limit s: no line matching /$Pattern/ in $($st.Count) line(s) of the current boot since offset $Off"
        break
      }
      Start-Sleep -Milliseconds 500
    }
  }
  'rval' { Read-Value (Get-ScopeKey) $Name }
  'swset' {
    $k = Get-ScopeKey
    if (-not $k) { 'RVAL nokey'; break }
    $dw = ConvertTo-RegDword $Value
    if ($null -eq $dw) { "ERROR -Value $Value is outside -2147483648..4294967295 (a REG_DWORD holds 32 bits)"; exit 4 }
    # 写成无符号的十六进制：reg.exe 对负的十进制怎样处理没有核实过，0x 开头的写法是 REG_DWORD 的常规写法。
    & reg.exe add ($k -replace '^HKEY_LOCAL_MACHINE', 'HKLM') /v $Name /t REG_DWORD /d ('0x{0:x}' -f $dw) /f | Out-Null
    Read-Value $k $Name
  }
  'swdel' {
    $k = Get-ScopeKey
    if (-not $k) { 'RVAL nokey'; break }
    & reg.exe delete ($k -replace '^HKEY_LOCAL_MACHINE', 'HKLM') /v $Name /f 2>$null | Out-Null
    Read-Value $k $Name
  }
  'restart-gpu' { 'RESTART ' + (@(& pnputil.exe /restart-device $gpu 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ }) | Select-Object -Last 1) }
  'devprob' { Get-DevProb }
  'disable-enable' {
    "DEVICE $InstanceId"
    $limit = if ($TimeoutSec -gt 0) { $TimeoutSec } else { 60 }
    try {
      $d = @(& pnputil.exe /disable-device $InstanceId 2>&1)
      "DISABLE exit=$LASTEXITCODE $(Get-LastLine $d)"
    } finally {
      # 停用失败或中途出错也启用一次：本动作结束时设备不留在停用状态。
      $e = @(& pnputil.exe /enable-device $InstanceId 2>&1)
      "ENABLE exit=$LASTEXITCODE $(Get-LastLine $e)"
    }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Get-DevProb $InstanceId
    while ($p -notmatch '^PNPPROB 0 ' -and $sw.Elapsed.TotalSeconds -lt $limit) { Start-Sleep -Seconds 2; $p = Get-DevProb $InstanceId }
    $p
  }
  'pnp-check' {
    "DEVICE $InstanceId"
    Get-DevProb $InstanceId
    $v = (Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data
    'PNPVER ' + $(if ($v) { $v } else { 'unknown' })
  }
  'verifier-oneboot' {
    $a = @(& verifier.exe /standard /driver $Driver 2>&1)
    "VERIFIER standard exit=$LASTEXITCODE $(Get-LastLine $a)"
    $b = @(& verifier.exe /bootmode oneboot 2>&1)
    "VERIFIER bootmode exit=$LASTEXITCODE $(Get-LastLine $b)"
  }
  'verifier-query' {
    $q = @(& verifier.exe /query 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
    $q | Select-Object -First 40
    $listed = @($q | Where-Object { $_ -match "^MODULE:\s*$([regex]::Escape($Driver))(\s|$)" }).Count -gt 0
    "VERIFIER module=$Driver listed=$(if ($listed) { 'yes' } else { 'no' })"
  }
  'verifier-reset' {
    $r = @(& verifier.exe /reset 2>&1)
    "VERIFIER reset exit=$LASTEXITCODE $(Get-LastLine $r)"
  }
  'events' {
    $since = [DateTime]::FromFileTimeUtc($SinceFt).ToLocalTime()
    $ev = @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 41, 1001, 6008; StartTime = $since } -ErrorAction SilentlyContinue)
    # 按时间先后列出；蓝屏的两条带上停机码：1001（WER-SystemErrorReporting）取第一个参数的原文（停机码与四个参数），
    # 41（Kernel-Power）取 BugcheckCode（非 0 时）。运行器的蓝屏看门狗按条数切出新增的事件，原文写进结果行。
    foreach ($e in @($ev | Sort-Object TimeCreated)) {
      $bc = ''
      try {
        if ($e.Id -eq 1001 -and "$($e.ProviderName)" -match 'WER-SystemErrorReporting' -and $e.Properties.Count) { $bc = ' bugcheck ' + (("$($e.Properties[0].Value)" -replace '\s+', ' ').Trim()) }
        elseif ($e.Id -eq 41 -and $e.Properties.Count -and [uint64]$e.Properties[0].Value -ne 0) { $bc = ' bugcheck 0x{0:X8}' -f [uint64]$e.Properties[0].Value }
      } catch { $bc = '' }
      'EVENT {0:s} {1} {2}{3}' -f $e.TimeCreated, $e.Id, $e.ProviderName, $bc
    }
    "EVENTS $($ev.Count)"
  }
  'verbose' {
    if ($On) { Set-Content -LiteralPath $verboseFile -Value '1'; 'VERBOSE on' }
    else { Remove-Item -LiteralPath $verboseFile -Force -ErrorAction SilentlyContinue; 'VERBOSE off' }
  }
  'umdmark' {
    # 步前的标记：时刻、每份日志此刻的字节数与首行指纹，另存成标记文件，步后的 umdlogs 按它只取这一步写的部分
    # （切法见 Get-UmdCutFrom）。
    $mark = @('NOW ' + (Get-Date -Format s)) +
      @(Get-ChildItem -Path (Join-Path $UmdDir "$Prefix-*.log") -File -ErrorAction SilentlyContinue | ForEach-Object { "UMDLEN $($_.Name) $($_.Length) $(Get-UmdLogHead $_.FullName)" }) +
      @('UMDMARK done')
    if ($Name) { [IO.File]::WriteAllLines((Join-Path $WorkDir "umdmark-$Name.txt"), [string[]]$mark) }
    $mark
  }
  'umdlogs' {
    if (-not $Name) { 'ERROR umdlogs needs -Name (the name given to umdmark)'; exit 4 }
    $markFile = Join-Path $WorkDir "umdmark-$Name.txt"
    if (-not (Test-Path -LiteralPath $markFile -PathType Leaf)) { "UMDLOGS nomark $markFile"; break }
    $before = @{}
    $headBefore = @{}
    foreach ($l in [IO.File]::ReadAllLines($markFile)) {
      if ($l -match '^UMDLEN (\S+) (\d+)(?: (\S+))?$') { $before[$Matches[1]] = [long]$Matches[2]; $headBefore[$Matches[1]] = "$($Matches[3])" }
    }
    $dwm = (Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id
    # 用户态驱动每个进程第一次写日志时先写这一行（行形 "时:分:秒.毫秒 t<线程号> K <前缀> log open pid=…"），
    # 这一步启动的进程写的部分从它起；在它之前、切点之后的行是步前就开着这份日志的进程（例如常驻的程序）写的。
    $open = [regex]::new("(?m)^\d\d:\d\d:\d\d\.\d{3} t\d+ K $([regex]::Escape($Prefix)) log open pid=")
    $latin1 = [Text.Encoding]::Latin1
    $files = 0
    foreach ($f in @(Get-ChildItem -Path (Join-Path $UmdDir "$Prefix-*.log") -File -ErrorAction SilentlyContinue)) {
      if ($dwm -and $f.Name -eq "$Prefix-$dwm.log") { continue }
      $len = $f.Length
      $b = if ($before.ContainsKey($f.Name)) { $before[$f.Name] } else { -1L }
      $cut = Get-UmdCutFrom $b "$($headBefore[$f.Name])" $len (Get-UmdLogHead $f.FullName)
      $from = $cut.From
      # 步内没写过（长度没变、首行没变）的一份不出行
      if ($len -le $from) { continue }
      $fs = [IO.File]::Open($f.FullName, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
      try {
        $buf = [byte[]]::new([int]($len - $from))
        [void]$fs.Seek($from, 'Begin')
        $got = 0
        while ($got -lt $buf.Length) { $r = $fs.Read($buf, $got, $buf.Length - $got); if ($r -le 0) { break }; $got += $r }
      } finally { $fs.Dispose() }
      # Latin1 一个字节对一个字符，找到的下标就是字节偏移
      $m = $open.Match($latin1.GetString($buf, 0, $got))
      if (-not $m.Success) { "UMDSKIP $($f.Name) cut=$from length=$len why=$($cut.Why): no '$Prefix log open' line after the cut, the lines are from a process that had the log open before the step"; continue }
      "UMDTAIL $($f.Name) from=$($from + $m.Index) length=$len cut=$from why=$($cut.Why)"
      'UMDTAIL-GZ ' + (ConvertTo-GzBase64 $buf $m.Index ($got - $m.Index))
      $files++
    }
    "UMDLOGS done files=$files"
  }
  'drvlogs' {
    # 多驱动日志增量标记与取回（失败转储 G6 用）：保留 kread/umdmark/umdlogs 原接口不变，
    # 本动作按流名覆盖 gpu、hdmirx、hdmirxaud、usbc、idd、d3d12umd、d3d10umd。
    if (-not $Name) { 'ERROR drvlogs needs -Name'; exit 4 }
    if ($Mode -cne 'mark' -and $Mode -cne 'fetch') { "ERROR drvlogs needs -Mode mark or fetch (got '$Mode')"; exit 4 }
    $allDrvStreams = @('gpu', 'hdmirx', 'hdmirxaud', 'usbc', 'idd', 'd3d12umd', 'd3d10umd')
    $drvDefs = @{
      gpu       = @{ Kind = 'file'; Path = $KernelLog; Rotate = $true }
      hdmirx    = @{ Kind = 'file'; Path = $HdmirxLog; Rotate = $true }
      hdmirxaud = @{ Kind = 'file'; Path = $HdmirxAudLog; Rotate = $true }
      usbc      = @{ Kind = 'file'; Path = $UsbcLog; Rotate = $false }
      idd       = @{ Kind = 'dir'; Dir = $IddLogDir; Glob = 'rk3588idd-*.log'; SkipDwm = $false; Prefix = 'rk3588idd' }
      d3d12umd  = @{ Kind = 'dir'; Dir = $UmdDir; Glob = 'd3d12umd-*.log'; SkipDwm = $true; Prefix = 'd3d12umd' }
      d3d10umd  = @{ Kind = 'dir'; Dir = $UmdDir; Glob = 'd3d10umd-*.log'; SkipDwm = $true; Prefix = 'd3d10umd' }
    }
    $resolveStreams = {
      param([string]$raw)
      $src = if ($raw) { $raw } else { 'gpu,d3d12umd,d3d10umd' }
      $outList = [Collections.Generic.List[string]]::new()
      foreach ($tok in @($src -split ',')) {
        $t = $tok.Trim()
        if (-not $t) { continue }
        if ($t -ceq 'all') {
          foreach ($a in $allDrvStreams) { if (-not $outList.Contains($a)) { $outList.Add($a) } }
          continue
        }
        if (-not $drvDefs.ContainsKey($t)) {
          [Console]::WriteLine("ERROR bad stream '$t' in -Streams (want one of $($allDrvStreams -join ', '), all)")
          exit 4
        }
        if (-not $outList.Contains($t)) { $outList.Add($t) }
      }
      if (-not $outList.Count) { [Console]::WriteLine('ERROR drvlogs -Streams resolved to empty list'); exit 4 }
      $outList.ToArray()
    }
    $readBytesFrom = {
      param([string]$path, [long]$offset)
      if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return [byte[]]::new(0) }
      $fs = [IO.File]::Open($path, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
      try {
        $start = [Math]::Max(0L, [Math]::Min($offset, $fs.Length))
        $rem = [int][Math]::Min([Math]::Max($fs.Length - $start, 0L), 64MB)
        if ($rem -le 0) { return [byte[]]::new(0) }
        $buf = [byte[]]::new($rem)
        [void]$fs.Seek($start, 'Begin')
        $got = 0
        while ($got -lt $rem) { $rd = $fs.Read($buf, $got, $rem - $got); if ($rd -le 0) { break }; $got += $rd }
        if ($got -lt $rem) {
          $trim = [byte[]]::new($got)
          [Array]::Copy($buf, 0, $trim, 0, $got)
          return $trim
        }
        return $buf
      } finally { $fs.Dispose() }
    }
    $clipTailBytes = {
      param([byte[]]$bytes, [int]$cap)
      if ($bytes.Length -le $cap) { return [pscustomobject]@{ Bytes = $bytes; Truncated = 0 } }
      $drop = $bytes.Length - $cap
      $tail = [byte[]]::new($cap)
      [Array]::Copy($bytes, $drop, $tail, 0, $cap)
      [pscustomobject]@{ Bytes = $tail; Truncated = $drop }
    }
    $markFile = Join-Path $WorkDir "drvmark-$Name.txt"
    if ($Mode -ceq 'mark') {
      $wantStreams = @(& $resolveStreams $Streams)
      $lines = [Collections.Generic.List[string]]::new()
      $lines.Add('NOW ' + (Get-Date -Format s))
      $lines.Add('DRVSTREAMS ' + ($wantStreams -join ','))
      $fileCount = 0
      foreach ($st in $wantStreams) {
        $def = $drvDefs[$st]
        if ($def.Kind -ceq 'file') {
          $leaf = Split-Path $def.Path -Leaf
          if (Test-Path -LiteralPath $def.Path -PathType Leaf) {
            $len = (Get-Item -LiteralPath $def.Path).Length
            $fid = Get-LogFileId $def.Path; if (-not $fid) { $fid = '-' }
            $hd = Get-UmdLogHead $def.Path; if (-not $hd) { $hd = '-' }
            $lines.Add("DRVFILE $st $leaf $len $fid $hd")
            $fileCount++
          } else {
            $lines.Add("DRVFILE $st $leaf -1 - -")
          }
        } else {
          if (Test-Path -LiteralPath $def.Dir -PathType Container) {
            foreach ($f in @(Get-ChildItem -Path (Join-Path $def.Dir $def.Glob) -File -ErrorAction SilentlyContinue | Sort-Object Name)) {
              $hd = Get-UmdLogHead $f.FullName; if (-not $hd) { $hd = '-' }
              $lines.Add("DRVFILE $st $($f.Name) $($f.Length) - $hd")
              $fileCount++
            }
          }
        }
      }
      $lines.Add("DRVLOGS mark done files=$fileCount")
      New-Item -ItemType Directory -Force $WorkDir | Out-Null
      [IO.File]::WriteAllLines($markFile, [string[]]$lines.ToArray())
      $lines.ToArray()
    } else {
      if (-not (Test-Path -LiteralPath $markFile -PathType Leaf)) { "DRVLOGS nomark $markFile"; break }
      $marked = @{}
      $markStreams = ''
      foreach ($l in [IO.File]::ReadAllLines($markFile)) {
        if ($l -match '^DRVSTREAMS (\S+)$') { $markStreams = $Matches[1]; continue }
        if ($l -match '^DRVFILE (\S+) (\S+) (-?\d+) (\S+) (\S+)$') {
          $marked["$($Matches[1])/$($Matches[2])"] = @{ Len = [long]$Matches[3]; Id = $Matches[4]; Head = $Matches[5] }
        }
      }
      $wantStreams = @(& $resolveStreams $(if ($Streams) { $Streams } else { $markStreams }))
      $cap = if ($MaxBytes -gt 0) { $MaxBytes } else { 524288 }
      $dwm = (Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id
      $emitted = 0
      foreach ($st in $wantStreams) {
        $def = $drvDefs[$st]
        if ($def.Kind -ceq 'file') {
          $leaf = Split-Path $def.Path -Leaf
          if (-not (Test-Path -LiteralPath $def.Path -PathType Leaf)) { "DRVLOG $st $leaf state=absent"; continue }
          $curLen = (Get-Item -LiteralPath $def.Path).Length
          $curId = Get-LogFileId $def.Path
          $curHead = Get-UmdLogHead $def.Path
          $mk = $marked["$st/$leaf"]
          $bLen = if ($null -ne $mk) { [long]$mk.Len } else { -1L }
          $bId = if ($null -ne $mk -and $mk.Id -cne '-') { "$($mk.Id)" } else { '' }
          $bHead = if ($null -ne $mk -and $mk.Head -cne '-') { "$($mk.Head)" } else { '' }
          $rotated = $false
          $old = "$($def.Path).1"
          if ($def.Rotate -and $bLen -ge 0 -and (Test-Path -LiteralPath $old -PathType Leaf)) {
            if ($bId -and $curId -and $curId -cne $bId -and (Get-LogFileId $old) -ceq $bId) { $rotated = $true }
            elseif (-not $bId -and $curLen -lt $bLen) { $rotated = $true }
          }
          $rawBytes = [byte[]]::new(0)
          $from = 0L
          $why = 'appended'
          if ($rotated) {
            $oldLen = (Get-Item -LiteralPath $old).Length
            $oldOff = if ($bLen -le $oldLen) { $bLen } else { 0L }
            $b1 = & $readBytesFrom $old $oldOff
            $b2 = & $readBytesFrom $def.Path 0L
            $rawBytes = [byte[]]::new($b1.Length + $b2.Length)
            if ($b1.Length -gt 0) { [Array]::Copy($b1, 0, $rawBytes, 0, $b1.Length) }
            if ($b2.Length -gt 0) { [Array]::Copy($b2, 0, $rawBytes, $b1.Length, $b2.Length) }
            $from = $oldOff; $why = 'rotated'
          } elseif ($bLen -lt 0) {
            $rawBytes = & $readBytesFrom $def.Path 0L; $from = 0L; $why = 'new'
          } elseif ($curLen -lt $bLen) {
            $rawBytes = & $readBytesFrom $def.Path 0L; $from = 0L; $why = 'shorter'
          } elseif ($bHead -and $curHead -and $curHead -cne $bHead) {
            $rawBytes = & $readBytesFrom $def.Path 0L; $from = 0L; $why = 'rewritten'
          } elseif ($curLen -eq $bLen) {
            "DRVLOG $st $leaf state=unchanged bytes=0"; continue
          } else {
            $rawBytes = & $readBytesFrom $def.Path $bLen; $from = $bLen; $why = 'appended'
          }
          if ($rawBytes.Length -eq 0) { "DRVLOG $st $leaf state=empty bytes=0"; continue }
          $clipped = & $clipTailBytes $rawBytes $cap
          $trunc = if ($clipped.Truncated -gt 0) { " truncated=$($clipped.Truncated)" } else { '' }
          "DRVTAIL $st $leaf from=$from length=$curLen bytes=$($clipped.Bytes.Length) why=$why$trunc"
          'DRVTAIL-GZ ' + (ConvertTo-GzBase64 $clipped.Bytes 0 $clipped.Bytes.Length)
          $emitted++
        } else {
          if (-not (Test-Path -LiteralPath $def.Dir -PathType Container)) { "DRVLOG $st - state=absent"; continue }
          $dirHit = 0
          foreach ($f in @(Get-ChildItem -Path (Join-Path $def.Dir $def.Glob) -File -ErrorAction SilentlyContinue | Sort-Object Name)) {
            if ($def.SkipDwm -and $dwm -and $f.Name -eq "$($def.Prefix)-$dwm.log") { continue }
            $mk = $marked["$st/$($f.Name)"]
            $bLen = if ($null -ne $mk) { [long]$mk.Len } else { -1L }
            $bHead = if ($null -ne $mk -and $mk.Head -cne '-') { "$($mk.Head)" } else { '' }
            $curLen = $f.Length
            $curHead = Get-UmdLogHead $f.FullName
            $cut = Get-UmdCutFrom $bLen $bHead $curLen $curHead
            if ($curLen -le $cut.From) { continue }
            $rawBytes = & $readBytesFrom $f.FullName $cut.From
            if ($rawBytes.Length -eq 0) { continue }
            $clipped = & $clipTailBytes $rawBytes $cap
            $trunc = if ($clipped.Truncated -gt 0) { " truncated=$($clipped.Truncated)" } else { '' }
            "DRVTAIL $st $($f.Name) from=$($cut.From) length=$curLen bytes=$($clipped.Bytes.Length) why=$($cut.Why)$trunc"
            'DRVTAIL-GZ ' + (ConvertTo-GzBase64 $clipped.Bytes 0 $clipped.Bytes.Length)
            $emitted++; $dirHit++
          }
          if ($dirHit -eq 0) { "DRVLOG $st - state=unchanged bytes=0" }
        }
      }
      "DRVLOGS fetch done files=$emitted"
    }
  }
  'run-step' {
    $step = Join-Path $WorkDir "step-$Name.ps1"
    if (-not (Test-Path -LiteralPath $step)) { "ERROR no step script $step"; exit 4 }
    if ($Out -and $Out -notmatch '^[A-Za-z0-9._-]+$') { "ERROR bad -Out '$Out'"; exit 4 }
    # 一次性标记：电脑一侧上传前把 "#@CRIT-STEP <标记>" 写在脚本首行，并把同一个标记放在环境变量
    # BOARD_STEP_NONCE 里（board-exec.ps1 的 Invoke-BoardRunStep；命令行参数形状不变，板端老代理不认识就忽略）。
    # 文件是空的、或首行不是这一次的标记（板上留着上一次的同名脚本、上传没落地），这一步就不执行——跑旧脚本会得到
    # "退出码 0、什么也没打印"的空证据，判据只能看成没配好。两个来源都没有时保持旧行为（run-steps 内部调用走这条路）。
    # -Nonce 参数同样可用（与环境变量等价），给的是参数时先用它；环境变量读过即清，免得留到下一个复用运行空间的调用。
    $wantNonce = if ($Nonce) { "$Nonce".Trim() } else { "$env:BOARD_STEP_NONCE".Trim() }
    if ("$env:BOARD_STEP_NONCE") { Remove-Item -LiteralPath env:BOARD_STEP_NONCE -ErrorAction SilentlyContinue }
    if ($wantNonce) {
      $bytes = 0L
      $first = ''
      try {
        $fs = [IO.File]::Open($step, [IO.FileMode]::Open, [IO.FileAccess]::Read, $([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        try { $bytes = $fs.Length; $sr = [IO.StreamReader]::new($fs); $first = "$($sr.ReadLine())".Trim() } finally { $fs.Dispose() }
      } catch {
        "ERROR step-freshness name=$Name want=$wantNonce got=unreadable bytes=0 ($($_.Exception.Message))"; exit 4
      }
      if ($bytes -le 0) { "ERROR step-freshness name=$Name want=$wantNonce got=empty bytes=$bytes"; exit 4 }
      if ($first -cne "#@CRIT-STEP $wantNonce") { "ERROR step-freshness name=$Name want=$wantNonce got=$first bytes=$bytes"; exit 4 }
    }
    # 脚本点的包目录不在板上时不跑（见 Get-StepScriptMissingPackage）：这一步报一行明确错误，不静默读成 -1。
    $miss = @(Get-StepScriptMissingPackage $step)
    if ($miss.Count) {
      "ERROR step script $step names a package directory that is not on the board: $($miss -join ', ') (the script points at an earlier package; the upload of this step did not land)"; exit 4
    }
    $pwsh = (Get-Process -Id $PID).Path
    $file = Join-Path $WorkDir $(if ($Out) { $Out } else { "out-$Name.txt" })
    $errFile = "$file.err.txt"
    Remove-Item -LiteralPath $file, $errFile -Force -ErrorAction SilentlyContinue
    # 给了 -KlogCap 时在步骤运行期间增量采集内核日志到 <WorkDir>\<KlogCap>.txt 与 .meta.json，
    # 长步骤连续轮转多次也不会被驱动覆盖丢失。
    $capState = $null
    $capWriter = $null
    $capMetaPath = ''
    if ($KlogCap) {
      Initialize-FastFileId
      $capTxtPath = Join-Path $WorkDir "$KlogCap.txt"
      $capMetaPath = Join-Path $WorkDir "$KlogCap.meta.json"
      Remove-Item -LiteralPath $capTxtPath, $capMetaPath -Force -ErrorAction SilentlyContinue
      $stOff = if ($Off -ge 0) { $Off } else { Get-KlogLength }
      $stId = if ($Id) { $Id } elseif ($Off -lt 0) { Get-LogFileId $KernelLog } else { '' }
      $capState = @{
        StartOff   = $stOff
        StartId    = $stId
        CurId      = $stId
        CurPos     = $stOff
        Rotations  = 0
        Incomplete = $false
        GapWhy     = ''
        Dropped    = 0L
        Lines      = 0L
        LastTs     = $null
        LastTsText = ''
      }
      New-Item -ItemType Directory -Force $WorkDir | Out-Null
      $capWriter = [IO.StreamWriter]::new($capTxtPath, $false, [Text.UTF8Encoding]::new($false))
      $capWriter.NewLine = "`n"
    }
    # 进程输出读回与 STEP-EMPTY/STEP-TIMEOUT 都放进 finally：步骤进程抛异常、被信号中止或管道停止时也照样把
    # 已写出的输出读回来并落下诊断，不会跳过回读留下 0 字节黑盒（见 blender 0 字节 INVALID）。
    $p = $null
    $outFs = $null
    $errFs = $null
    $outTask = $null
    $errTask = $null
    $runErr = ''
    $limit = if ($TimeoutSec -gt 0) { $TimeoutSec } else { 0 }
    $timedOut = $false
    $stop = $null
    $code = 1
    try {
      # 步骤进程用 [Diagnostics.Process]（UseShellExecute = $false、CreateNoWindow = $true）起，不继承也不共享
      # Session 0 控制台：四层 -NoNewWindow 共用控制台时，子进程崩溃/收到控制台信号会把 PipelineStoppedException
      # 带进代理，跳过下面的输出回读。进程号写进 step.pid：电脑一侧的 ssh 真超时时按它结束整棵树（step-kill）。
      $psi = [Diagnostics.ProcessStartInfo]::new($pwsh)
      $psi.UseShellExecute = $false
      $psi.CreateNoWindow = $true
      $psi.RedirectStandardOutput = $true
      $psi.RedirectStandardError = $true
      $psi.RedirectStandardInput = $true
      foreach ($arg in @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $step)) { $psi.ArgumentList.Add($arg) }
      $outFs = [IO.FileStream]::new($file, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
      $errFs = [IO.FileStream]::new($errFile, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
      $p = [Diagnostics.Process]::Start($psi)
      $p.StandardInput.Close()
      $outTask = $p.StandardOutput.BaseStream.CopyToAsync($outFs)
      $errTask = $p.StandardError.BaseStream.CopyToAsync($errFs)
      Set-Content -LiteralPath (Join-Path $WorkDir 'step.pid') -Value $p.Id
      "STEP-START pid=$($p.Id)"
      if ($null -ne $capState) {
        $pollMs = if ($KlogPollMs -ge 20) { $KlogPollMs } else { 2000 }
        $swStep = [Diagnostics.Stopwatch]::StartNew()
        $limitMs = if ($limit -gt 0) { [long]$limit * 1000L } else { 0L }
        while ($true) {
          $waitMs = $pollMs
          if ($limitMs -gt 0) {
            $remMs = $limitMs - $swStep.ElapsedMilliseconds
            if ($remMs -le 0) { $timedOut = $true; break }
            if ($remMs -lt $waitMs) { $waitMs = [int]$remMs }
          }
          if ($p.WaitForExit($waitMs)) { break }
          try { Invoke-KlogDrainTick -Cap $capState -Writer $capWriter -Filter $klogFilter -Final:$false } catch { }
        }
      } elseif ($limit -gt 0) {
        $timedOut = -not $p.WaitForExit($limit * 1000)
      } else {
        $p.WaitForExit()
      }
      $stop = if ($timedOut) { Stop-StepTree $p.Id } else { $null }
    } catch {
      $runErr = $_
      if ($null -ne $p -and -not $p.HasExited) { try { $stop = Stop-StepTree $p.Id } catch { } }
    } finally {
      Remove-Item -LiteralPath (Join-Path $WorkDir 'step.pid') -Force -ErrorAction SilentlyContinue
      if ($null -ne $capState -and $null -ne $capWriter) {
        # 驱动按块落盘：环里没落盘的内容到 128 KB 才唤醒落盘线程，另加每秒一次的定时落盘（driver/log.c），所以步骤进程
        # 退出时这一步最后写的几行可能还在环里。直接读到文件末尾就收尾会漏掉末尾的行（开发板实测：kmtprobe ctm 的收尾
        # 一步只读到之前别的进程的 3 行，关表那一行在等待之后才落盘）。
        # 收尾不按固定的一个落盘周期干等：每 200 毫秒排一次水，见到过新内容之后再连续一个窗口没有新内容就收尾，
        # 步骤末尾的行在窗口内落盘时只等约两个窗口；一次新内容都没见到时不提前收尾——文件里没有新字节说明不了环里
        # 没有没落盘的行（要等定时落盘才写出来），这种情形仍等满 -KlogSettleMs。上限始终是 -KlogSettleMs（0 关闭等待）。
        if ($KlogSettleMs -gt 0) {
          $settleWindowMs = 200
          $settleSw = [Diagnostics.Stopwatch]::StartNew()
          $settleMark = "$($capState.Rotations):$($capState.CurPos)"
          $settleGrew = $false
          while ($true) {
            try { Invoke-KlogDrainTick -Cap $capState -Writer $capWriter -Filter $klogFilter -Final:$false } catch { }
            $mark = "$($capState.Rotations):$($capState.CurPos)"
            $grewNow = ($mark -ne $settleMark)
            $settleMark = $mark
            if ($grewNow) { $settleGrew = $true }
            elseif ($settleGrew) { break }
            $leftMs = $KlogSettleMs - $settleSw.ElapsedMilliseconds
            if ($leftMs -le 0) { break }
            Start-Sleep -Milliseconds ([int][Math]::Min($settleWindowMs, $leftMs))
          }
        }
        try { Invoke-KlogDrainTick -Cap $capState -Writer $capWriter -Filter $klogFilter -Final:$true } catch { }
        $capWriter.Dispose()
        $capHdr = if ($capState.Incomplete) {
          "KLOGR incomplete: $($capState.GapWhy); captured available segments"
        } elseif ($capState.Rotations -gt 0) {
          "KLOGR rotated: captured $($capState.Rotations) rotation(s) incrementally during step from offset $($capState.StartOff) (end $($capState.CurPos))"
        } else {
          "KLOGR from $($capState.StartOff) of $($capState.CurPos)"
        }
        $capFlt = if ($KeepHex) {
          if ($klogFilter) { "KLOGR-FILTER dropped=$($capState.Dropped) $klogFilterNote" } else { "KLOGR-FILTER $klogFilterNote" }
        } else { '' }
        $metaObj = [ordered]@{
          header     = $capHdr
          incomplete = [bool]$capState.Incomplete
          rotations  = [int]$capState.Rotations
          lines      = [long]$capState.Lines
          filter     = $capFlt
        }
        [IO.File]::WriteAllText($capMetaPath, ($metaObj | ConvertTo-Json -Compress), [Text.UTF8Encoding]::new($false))
      }
      # 步骤进程退出、两份输出拷贝完成后再回读；异常/信号中止时 catch 已结束进程树，这里照常收尾并落下诊断。
      if ($null -ne $p) { try { if (-not $p.HasExited) { [void]$p.WaitForExit(5000) } } catch { } }
      if ($null -ne $outTask) { try { [void]$outTask.Wait(10000) } catch { } }
      if ($null -ne $errTask) { try { [void]$errTask.Wait(10000) } catch { } }
      if ($null -ne $outFs) { try { $outFs.Dispose() } catch { } }
      if ($null -ne $errFs) { try { $errFs.Dispose() } catch { } }
      # 输出原样写出（先标准输出、再标准错误的各行），超时的 STEP-TIMEOUT 行排在后面：证据在前、结论在后。
      # Read-StepOutput 以一元逗号整个返回数组：逐行写出，run-steps 在同一进程里调用本动作时才是一行一项（否则数组被当成
      # 一个对象，经 "$_" 并成用空格连起来的一行）。
      $outCount = 0; $errCount = 0
      try {
        if (Test-Path -LiteralPath $file) { $ol = Read-StepOutput $file; $outCount = @($ol).Count; foreach ($l in $ol) { $l } }
      } catch { "ERROR run-step: reading $([IO.Path]::GetFileName($file)) failed: $($_.Exception.Message)" }
      try {
        if (Test-Path -LiteralPath $errFile) { $el = Read-StepOutput $errFile; $errCount = @($el).Count; foreach ($l in $el) { $l } }
      } catch { "ERROR run-step: reading $([IO.Path]::GetFileName($errFile)) failed: $($_.Exception.Message)" }
      if ($runErr) { "ERROR run-step: $($runErr.Exception.Message)" }
      if ($timedOut -and $null -ne $stop) {
        foreach ($l in @($stop.Left)) { $l }
        "STEP-TIMEOUT pid=$($p.Id) killed=$($stop.Killed) ended=$(if ($stop.Ended) { 'yes' } else { 'no' })"
      }
      $code = if ($null -ne $p) { try { $p.ExitCode } catch { 1 } } else { 1 }
      if (-not $timedOut -and ($outCount + $errCount) -eq 0) {
        # 空输出不再静默：记下进程号、退出码、两份输出文件的字节数与输出文件名，证据里能看出这一步起了进程却没吐一行。
        $ob = if (Test-Path -LiteralPath $file -PathType Leaf) { [long](Get-Item -LiteralPath $file).Length } else { 0L }
        $eb = if (Test-Path -LiteralPath $errFile -PathType Leaf) { [long](Get-Item -LiteralPath $errFile).Length } else { 0L }
        $pidTxt = if ($null -ne $p) { $p.Id } else { 0 }
        "STEP-EMPTY pid=$pidTxt exit=$code out_bytes=$ob err_bytes=$eb file=$([IO.Path]::GetFileName($file))"
      }
      if ($null -ne $p) { try { $p.Dispose() } catch { } }
    }
    exit $(if ($null -eq $code) { 1 } else { $code })
  }
  'step-kill' {
    # 电脑一侧真超时时结束这一步记下的进程树：给了 -StepPid 就用它，否则读 step.pid。
    $target = if ($StepPid -match '^\d+$') { [int]$StepPid } else { Get-StepPidFile }
    if ($target -le 0) { 'STEPKILL nopid'; break }
    if (-not (Get-Process -Id $target -ErrorAction SilentlyContinue)) {
      Remove-Item -LiteralPath (Join-Path $WorkDir 'step.pid') -Force -ErrorAction SilentlyContinue
      "STEPKILL gone pid=$target"
      break
    }
    $r = Stop-StepTree $target
    Remove-Item -LiteralPath (Join-Path $WorkDir 'step.pid') -Force -ErrorAction SilentlyContinue
    foreach ($l in @($r.Left)) { $l }
    "STEPKILL pid=$target killed=$($r.Killed) ended=$(if ($r.Ended) { 'yes' } else { 'no' })"
  }
  'run-steps' {
    # 一次调用运行几步：脚本从 -Bundle 读（每段以 "#@CRIT-STEP <名>" 起头，可选 "#@CRIT-META <JSON>" 声明本步日志），
    # 逐步运行，每步的输出逐行写出并另存 out-<名>.txt，按声明附 CRIT-KJUDGE / CRIT-KLOG-GZ / CRIT-UMD-GZ 行，
    # 步末写一行 CRIT-STEP <名> exit=<码|timeout> ms=<毫秒>。一步到时只停这一步。
    if (-not $Bundle) { 'ERROR run-steps needs -Bundle'; exit 4 }
    if (-not (Test-Path -LiteralPath $Bundle)) { "ERROR no step bundle $Bundle"; exit 4 }
    if ($Nonce) {
      $first = "$(@([IO.File]::ReadLines($Bundle)) | Select-Object -First 1)".Trim()
      if ($first -cne "#@CRIT-BUNDLE $Nonce") {
        "ERROR step bundle $Bundle is not the one this call sent (first line '$first', want '#@CRIT-BUNDLE $Nonce'): the upload did not land, nothing was run"; exit 4
      }
    }
    $scripts = @{}
    $metas = @{}
    $cur = ''
    foreach ($l in [IO.File]::ReadAllLines($Bundle)) {
      if ($l -match '^#@CRIT-STEP (\S+)$') { $cur = $Matches[1]; $scripts[$cur] = [Collections.Generic.List[string]]::new(); continue }
      if ($cur -and $l -match '^#@CRIT-META (.+)$') {
        try { $metas[$cur] = $Matches[1] | ConvertFrom-Json -AsHashtable -ErrorAction Stop } catch { }
        continue
      }
      if ($cur) { $scripts[$cur].Add($l) }
    }
    $want = @("$Names" -split ',' | Where-Object { $_ })
    $limits = @("$Timeouts" -split ',' | Where-Object { $_ })
    $self = if ($PSCommandPath) { $PSCommandPath } else { Join-Path $WorkDir 'board-agent.ps1' }
    $selfBase = @{ WorkDir = $WorkDir; KernelLog = $KernelLog; UmdDir = $UmdDir }
    # 有一步留下了结束不掉的进程（STEP-LEFT state=stuck，GPU 卡死）之后，这次调用的后面几步不再运行：它们一碰 GPU 就会
    # 接着挂到时限。每步只写一行 STEP-SKIPPED 与 CRIT-STEP <名> exit=wedged，电脑一侧据此判 INVALID 并停下本次运行。
    $wedgedBy = ''
    for ($i = 0; $i -lt $want.Count; $i++) {
      $n = $want[$i]
      if (-not $scripts.ContainsKey($n)) { "ERROR no step '$n' in $Bundle"; exit 4 }
      if ($wedgedBy) {
        "STEP-SKIPPED $n not run: the step $wedgedBy of this call left processes that did not exit after they were terminated"
        "CRIT-STEP $n exit=wedged ms=0"
        [IO.File]::WriteAllLines((Join-Path $WorkDir "out-$n.txt"), [string[]]@("STEP-SKIPPED $n not run: the step $wedgedBy of this call left processes that did not exit after they were terminated"))
        continue
      }
      $limit = 0
      if ($i -lt $limits.Count -and -not [int]::TryParse($limits[$i], [ref]$limit)) { $limit = 0 }
      if ($limit -lt 1) { $limit = 120 }
      if (-not $metas.ContainsKey($n)) {
        $one = Invoke-BoardStepBody ($scripts[$n] -join "`n") $limit
        $kept = [Collections.Generic.List[string]]::new()
        foreach ($l in $one.Lines) { "$l"; $kept.Add("$l") }
        if ($one.TimedOut) { "CRIT-STEP $n exit=timeout ms=$($one.Ms)" }
        else { "CRIT-STEP $n exit=$($one.Code) ms=$($one.Ms)" }
        [IO.File]::WriteAllLines((Join-Path $WorkDir "out-$n.txt"), [string[]]$kept.ToArray())
        if (@($kept | Where-Object { $_ -match '^STEP-LEFT .*\bstate=stuck\b' }).Count) { $wedgedBy = $n }
        continue
      }
      $m = $metas[$n]
      $tag = if ($m.ContainsKey('tag') -and "$($m['tag'])") { "$($m['tag'])" } else { $n }
      $wantKlog = ($m.ContainsKey('klog') -and [bool]$m['klog'])
      $wantUmd = ($m.ContainsKey('umd') -and [bool]$m['umd'])
      $umdPrefix = if ($m.ContainsKey('umdPrefix') -and "$($m['umdPrefix'])") { "$($m['umdPrefix'])" } else { 'd3d12umd' }
      $keepHex = if ($m.ContainsKey('keepHex') -and "$($m['keepHex'])") { "$($m['keepHex'])" } else { '' }
      $kjudgeSpec = if ($m.ContainsKey('kjudgeSpec') -and $m['kjudgeSpec'] -is [hashtable]) { $m['kjudgeSpec'] } else { $null }
      $useKlogCap = ($wantKlog -and $m.ContainsKey('klogCap') -and [bool]$m['klogCap'])
      $klogPoll = if ($m.ContainsKey('klogPollMs') -and [int]$m['klogPollMs'] -gt 0) { [int]$m['klogPollMs'] } else { $KlogPollMs }
      $fltLib = if ($m.ContainsKey('faultsLib') -and "$($m['faultsLib'])") { "$($m['faultsLib'])" } elseif ($FaultsLib) { $FaultsLib } else { '' }

      $stOff = 0L
      $stId = ''
      if ($wantKlog) {
        $stOff = Get-KlogLength
        $stId = Get-LogFileId $KernelLog
      }
      if ($wantUmd) {
        $null = & $self 'umdmark' @selfBase -Name $tag -Prefix $umdPrefix
      }

      $kept = [Collections.Generic.List[string]]::new()
      $stepCode = ''
      $stepMs = 0
      $capName = if ($useKlogCap) { "kcap-$tag" } else { '' }
      if ($useKlogCap) {
        $stepScriptPath = Join-Path $WorkDir "step-$tag.ps1"
        [IO.File]::WriteAllLines($stepScriptPath, [string[]]$scripts[$n].ToArray(), [Text.UTF8Encoding]::new($false))
        $rsParams = @{ WorkDir = $WorkDir; KernelLog = $KernelLog; Name = $tag; TimeoutSec = $limit; Out = "stepout-$n.txt"; KlogCap = $capName; Off = $stOff; KlogPollMs = $klogPoll }
        if ($stId) { $rsParams['Id'] = $stId }
        if ($keepHex) { $rsParams['KeepHex'] = $keepHex }
        $rsSw = [Diagnostics.Stopwatch]::StartNew()
        $rsOut = @(& $self 'run-step' @rsParams 2>&1 | ForEach-Object { "$_" })
        $rsExit = $LASTEXITCODE
        $rsSw.Stop()
        $stepMs = [int]$rsSw.ElapsedMilliseconds
        $timedOutCap = [bool](@($rsOut | Where-Object { $_ -match '^STEP-TIMEOUT ' }).Count)
        foreach ($l in $rsOut) {
          if ("$l" -match '^STEP-START pid=\d+$') { continue }
          "$l"
          $kept.Add("$l")
        }
        $stepCode = if ($timedOutCap) { 'timeout' } else { "$rsExit" }
      } else {
        $one = Invoke-BoardStepBody ($scripts[$n] -join "`n") $limit
        foreach ($l in $one.Lines) { "$l"; $kept.Add("$l") }
        $stepCode = if ($one.TimedOut) { 'timeout' } else { "$($one.Code)" }
        $stepMs = $one.Ms
      }
      [IO.File]::WriteAllLines((Join-Path $WorkDir "out-$n.txt"), [string[]]$kept.ToArray())
      if (@($kept | Where-Object { $_ -match '^STEP-LEFT .*\bstate=stuck\b' }).Count) { $wedgedBy = $n }

      if ($wantUmd) {
        $uLines = @(& $self 'umdlogs' @selfBase -Name $tag -Prefix $umdPrefix 2>&1 | ForEach-Object { "$_" })
        "CRIT-UMD-GZ $n $(ConvertTo-GzBase64 ([Text.UTF8Encoding]::new($false).GetBytes(($uLines -join "`n"))))"
      }
      if ($wantKlog) {
        $kParams = @{ WorkDir = $WorkDir; KernelLog = $KernelLog; Off = $stOff }
        if ($stId) { $kParams['Id'] = $stId }
        if ($keepHex) { $kParams['KeepHex'] = $keepHex }
        if ($capName) { $kParams['KlogCap'] = $capName; $kParams['CleanCap'] = $true }
        $judgedPass = $false
        if ($null -ne $kjudgeSpec) {
          $specHex = [Convert]::ToHexString([Text.Encoding]::UTF8.GetBytes(($kjudgeSpec | ConvertTo-Json -Depth 6 -Compress))).ToLowerInvariant()
          $kjParams = @{} + $kParams + @{ SpecHex = $specHex }
          if ($fltLib) { $kjParams['FaultsLib'] = $fltLib }
          $kjOut = @(& $self 'kjudge' @kjParams 2>&1 | ForEach-Object { "$_" })
          $kjHit = @($kjOut | Where-Object { $_ -match '^KJUDGE-JSON ' }) | Select-Object -First 1
          if ($kjHit) {
            try {
              $kjParsed = $kjHit.Substring(12).Trim() | ConvertFrom-Json -AsHashtable -ErrorAction Stop
              if ($kjParsed['ok'] -and [bool]$kjParsed['pass'] -and [bool]$kjParsed['header_ok']) {
                "CRIT-KJUDGE $n $($kjHit.Substring(12).Trim())"
                $judgedPass = $true
              }
            } catch { }
          }
        }
        if (-not $judgedPass) {
          $krOut = @(& $self 'kread-gz' @kParams 2>&1 | ForEach-Object { "$_" })
          $gzHit = @($krOut | Where-Object { $_ -match '^KLOGR-GZ (\S+)$' }) | Select-Object -First 1
          if ($gzHit -and "$gzHit" -match '^KLOGR-GZ (\S+)$') {
            "CRIT-KLOG-GZ $n $($Matches[1])"
          }
        }
      }
      "CRIT-STEP $n exit=$stepCode ms=$stepMs"
    }
  }
  'task-start' {
    $pwsh = (Get-Process -Id $PID).Path
    $user = Get-ConsoleUser
    if (-not $user) { 'TASK nouser'; break }
    if (-not (Test-Path -LiteralPath $pwsh)) { 'TASK nopwsh'; break }
    $step = Join-Path $WorkDir "step-$Name.ps1"
    $out = Join-Path $WorkDir "out-$Name.txt"
    $wrap = Join-Path $WorkDir "bg-$Name.ps1"
    $task = "rock5t-boardrun-$Name"
    $self = if ($PSCommandPath) { $PSCommandPath } else { Join-Path $WorkDir 'board-agent.ps1' }
    $limit = if ($TimeoutSec -gt 0) { $TimeoutSec } else { [Math]::Max(1, $Minutes) * 60 }
    # 包装脚本自己写首末两行：电脑一侧靠末行判断程序已经结束，靠首行的会话号核对确实在控制台会话里运行。
    # 会话 1 的步骤同样按进程树结束：包装脚本经本脚本的 run-step 起步骤并带上时限（-Out 另给一个文件，免得与
    # out-<名>.txt 互相覆盖），到时由 run-step 结束整棵进程树并把一行 STEP-TIMEOUT 写进 out-<名>.txt。
    $capArgStr = ''
    if ($KlogCap) {
      $capArgStr = " -KlogCap '$KlogCap'"
      if ($Off -ge 0) { $capArgStr += " -Off $Off" }
      if ($Id) { $capArgStr += " -Id '$Id'" }
      if ($KeepHex) { $capArgStr += " -KeepHex '$KeepHex'" }
      if ($KlogPollMs -gt 0 -and $KlogPollMs -ne 2000) { $capArgStr += " -KlogPollMs $KlogPollMs" }
    }
    Set-Content -LiteralPath $wrap -Value @(
      "`$ErrorActionPreference = 'Continue'"
      "Set-Content -LiteralPath '$out' -Value ('BG-START ' + (Get-Date -Format s) + ' session ' + (Get-Process -Id `$PID).SessionId)"
      "& '$pwsh' -NoProfile -NonInteractive -ExecutionPolicy Bypass -File '$self' run-step -Name '$Name' -TimeoutSec $limit -Out 'stepout-$Name.txt'$capArgStr *>> '$out'"
      "'BG-END exit=' + `$LASTEXITCODE + ' end ' + (Get-Date -Format s) | Add-Content -LiteralPath '$out'"
    )
    Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
    # 上一步的进程号不能留给这一次：包装脚本起步骤时自己写 step.pid。
    Remove-Item -LiteralPath (Join-Path $WorkDir 'step.pid') -Force -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue
    $a = New-ScheduledTaskAction -Execute $pwsh -Argument "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$wrap`""
    $p = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
    $s = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes ($Minutes + 10))
    Register-ScheduledTask -TaskName $task -Action $a -Principal $p -Settings $s -Force | Out-Null
    Start-ScheduledTask -TaskName $task
    'TASK started'
  }
  'task-poll' {
    $k = Get-ScheduledTask -TaskName "rock5t-boardrun-$Name" -ErrorAction SilentlyContinue
    $out = Join-Path $WorkDir "out-$Name.txt"
    $end = $false
    if (Test-Path -LiteralPath $out) { $end = [bool](@(Get-Content -LiteralPath $out -Tail 3) -match '^BG-END') }
    'TASK state=' + $(if ($k) { $k.State } else { 'missing' }) + " end=$end"
  }
  'task-clean' {
    Stop-ScheduledTask -TaskName "rock5t-boardrun-$Name" -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName "rock5t-boardrun-$Name" -Confirm:$false -ErrorAction SilentlyContinue
    'TASK cleaned'
  }
  'bg-start' {
    if (-not $Name) { 'ERROR bg-start needs -Name'; exit 4 }
    $step = Join-Path $WorkDir "step-$Name.ps1"
    if (-not (Test-Path -LiteralPath $step -PathType Leaf)) { "ERROR no step script $step"; exit 4 }
    # 与 run-step 同一道核对：脚本点的包目录不在板上时不起这一步（见 Get-StepScriptMissingPackage）。
    $miss = @(Get-StepScriptMissingPackage $step)
    if ($miss.Count) {
      "ERROR step script $step names a package directory that is not on the board: $($miss -join ', ') (the script points at an earlier package; the upload of this step did not land)"; exit 4
    }
    $pwsh = (Get-Process -Id $PID).Path
    if (-not (Test-Path -LiteralPath $pwsh -PathType Leaf)) { 'ERROR bg-start nopwsh'; exit 4 }
    $ceilSec = if ($TimeoutSec -gt 0) { [Math]::Min($TimeoutSec, 86400) } else { 3600 }
    $inFile = Join-Path $WorkDir "bg-$Name.in"
    $outFile = Join-Path $WorkDir "bg-$Name.out"
    $errFile = Join-Path $WorkDir "bg-$Name.err"
    $wrapIn = Join-Path $WorkDir "bg-$Name.wrap.in"
    $wrapOut = Join-Path $WorkDir "bg-$Name.wrap.out"
    $wrapErr = Join-Path $WorkDir "bg-$Name.wrap.err"
    $pidFile = Join-Path $WorkDir "bg-$Name.pid"
    $wrapPidFile = Join-Path $WorkDir "bg-$Name.wrap.pid"
    $doneFile = Join-Path $WorkDir "bg-$Name.done"
    $doneTmp = Join-Path $WorkDir "bg-$Name.done.tmp"
    $taskFile = Join-Path $WorkDir "bg-$Name.task"
    $wrap = Join-Path $WorkDir "bgwrap-$Name.ps1"
    foreach ($f in $outFile, $errFile, $wrapOut, $wrapErr, $pidFile, $wrapPidFile, $doneFile, $doneTmp, $taskFile) {
      # 上一次留下的同名残留有一类删不掉（例如占成非空目录）：删不掉也继续起，留给下面的限时判，不在这里退出
      # （上一版会连一行输出都没有就退出 1，执行层只看到空回答）。
      try { Remove-Item -LiteralPath $f -Force -ErrorAction Stop } catch { }
    }
    [IO.File]::WriteAllText($inFile, '')
    [IO.File]::WriteAllText($wrapIn, '')
    $q = { param([string]$s) $s.Replace("'", "''") }
    $wrapLines = @(
      "`$ErrorActionPreference = 'Continue'"
      "[IO.File]::WriteAllText('$(& $q $wrapPidFile)', `"`$PID`")"
      "`$p = Start-Process -FilePath '$(& $q $pwsh)' -ArgumentList @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', '$(& $q $step)') -RedirectStandardInput '$(& $q $inFile)' -RedirectStandardOutput '$(& $q $outFile)' -RedirectStandardError '$(& $q $errFile)' -NoNewWindow -PassThru"
      "[IO.File]::WriteAllText('$(& $q $pidFile)', `"`$(`$p.Id)`")"
      "`$timedOut = -not `$p.WaitForExit($($ceilSec * 1000))"
      "if (`$timedOut) {"
      "  `$null = & taskkill.exe /T /F /PID `$p.Id 2>&1"
      "  [IO.File]::WriteAllText('$(& $q $doneTmp)', 'exit=timeout')"
      "} else {"
      "  `$c = try { `$p.ExitCode } catch { 1 }"
      "  if (`$null -eq `$c) { `$c = 1 }"
      "  [IO.File]::WriteAllText('$(& $q $doneTmp)', `"exit=`$c`")"
      "}"
      "Move-Item -LiteralPath '$(& $q $doneTmp)' -Destination '$(& $q $doneFile)' -Force"
    )
    [IO.File]::WriteAllLines($wrap, [string[]]$wrapLines)
    # 先等包装脚本写自己的进程号：它一个文件都没写出时后面的 bg-wait 只能拿到 0 与空输出，判据那一步只会等到超时。
    # 缺省每次 10 秒、最多两次（第一次没写出来就结束这棵树重起一次）；两次都不行答 ERROR 让执行层判 INVALID。
    $wrapStartSec = if ($WrapStartSec -gt 0) { [Math]::Min($WrapStartSec, 600) } else { 10 }
    $wrapStartMs = $wrapStartSec * 1000
    $wrapStartTries = 2
    $taskName = "rock5t-boardbg-$Name"
    $user = ''
    if ($Console) {
      $user = Get-ConsoleUser
      if (-not $user) { 'ERROR bg-start nouser'; exit 4 }
      [IO.File]::WriteAllText($taskFile, $taskName)
    }
    $stepPid = 0
    $wrapPid = 0
    $startState = 'starting'
    for ($try = 1; $try -le $wrapStartTries; $try++) {
      $launchedPid = 0
      if ($Console) {
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
        $a = New-ScheduledTaskAction -Execute $pwsh -Argument "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$wrap`""
        $pr = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
        $s = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($ceilSec + 120))
        Register-ScheduledTask -TaskName $taskName -Action $a -Principal $pr -Settings $s -Force | Out-Null
        Start-ScheduledTask -TaskName $taskName
      } else {
        # 不带 -RedirectStandard* 的 Start-Process 走 ShellExecuteEx（不继承父进程与 ssh 的管道句柄，bg-start 立即返回，
        # 且留在调用方当前会话）；若会话 0 限制 ShellExecuteEx 则退回 Win32_Process.Create（同样不继承句柄）。
        try {
          $wp = Start-Process -FilePath $pwsh -ArgumentList @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $wrap) -WindowStyle Hidden -PassThru
          $launchedPid = $wp.Id
        } catch {
          $cim = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = "`"$pwsh`" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$wrap`"" }
          if ($cim -and [int]$cim.ProcessId -gt 0) { $launchedPid = [int]$cim.ProcessId }
        }
      }
      $swStart = [Diagnostics.Stopwatch]::StartNew()
      while ($true) {
        $wrapPid = Get-BgPidFile $wrapPidFile
        $stepPid = Get-BgPidFile $pidFile
        $alive = ($launchedPid -gt 0) -and [bool](Get-Process -Id $launchedPid -ErrorAction SilentlyContinue)
        $startState = Get-BgWrapStartState -WrapPidFile $wrapPid -StepPidFile $stepPid -DonePresent (Test-Path -LiteralPath $doneFile -PathType Leaf) `
          -LaunchedPid $(if ($Console) { 0 } else { $launchedPid }) -LaunchedAlive $alive `
          -ElapsedMs $swStart.ElapsedMilliseconds -LimitMs $wrapStartMs
        if ($startState -ne 'starting') { break }
        Start-Sleep -Milliseconds 50
      }
      if ($startState -eq 'started') { break }
      # 没起来：结束这一次起的整棵进程树（含计划任务），清掉这三个文件再重起一次
      $killPid = if ($wrapPid -gt 0) { $wrapPid } elseif ($launchedPid -gt 0) { $launchedPid } else { 0 }
      $null = Stop-BgProcessTree -BgName $Name -StepPid $stepPid -WrapPid $killPid
      foreach ($f in $wrapPidFile, $pidFile, $doneTmp) { try { Remove-Item -LiteralPath $f -Force -ErrorAction Stop } catch { } }
    }
    if ($startState -ne 'started') {
      Format-BgWrapStartError -BgName $Name -Seconds $wrapStartSec -Tries $wrapStartTries
      exit 4
    }
    # 包装脚本起来了；再等它把步骤的进程号（或 .done）写出来，判据与 bg-wait 都靠这两个文件。
    $swStart = [Diagnostics.Stopwatch]::StartNew()
    while ($swStart.ElapsedMilliseconds -lt 10000) {
      $stepPid = Get-BgPidFile $pidFile
      if ($stepPid -gt 0 -or (Test-Path -LiteralPath $doneFile -PathType Leaf)) { break }
      if ($wrapPid -gt 0 -and -not (Get-Process -Id $wrapPid -ErrorAction SilentlyContinue)) { break }
      Start-Sleep -Milliseconds 50
    }
    if ($stepPid -le 0) { $stepPid = Get-BgPidFile $pidFile }
    # out=<字节>：包装脚本起来之后步骤还没写一个字节时这里是 0，包装脚本写不出 pid 的那一类问题一眼看得出。
    $outLen = 0
    if (Test-Path -LiteralPath $outFile -PathType Leaf) { $outLen = (Get-Item -LiteralPath $outFile).Length }
    "BG-STARTED name=$Name pid=$stepPid wrap=$wrapPid out=$outLen"
  }
  'bg-wait' {
    if (-not $Name) { 'ERROR bg-wait needs -Name'; exit 4 }
    $waitSec = if ($TimeoutSec -gt 0) { $TimeoutSec } else { 60 }
    $pidFile = Join-Path $WorkDir "bg-$Name.pid"
    $wrapPidFile = Join-Path $WorkDir "bg-$Name.wrap.pid"
    $doneFile = Join-Path $WorkDir "bg-$Name.done"
    $outFile = Join-Path $WorkDir "bg-$Name.out"
    $errFile = Join-Path $WorkDir "bg-$Name.err"
    $destFile = Join-Path $WorkDir $(if ($Out) { $Out } else { "out-$Name.txt" })
    $stepPid = Get-BgPidFile $pidFile
    $wrapPid = Get-BgPidFile $wrapPidFile
    $swWait = [Diagnostics.Stopwatch]::StartNew()
    $finished = $false
    $nextPoll = 0
    while ($true) {
      if (Test-Path -LiteralPath $doneFile -PathType Leaf) { $finished = $true; break }
      if ($stepPid -le 0) { $stepPid = Get-BgPidFile $pidFile }
      if ($wrapPid -le 0) { $wrapPid = Get-BgPidFile $wrapPidFile }
      $sAlive = ($stepPid -gt 0) -and [bool](Get-Process -Id $stepPid -ErrorAction SilentlyContinue)
      $wAlive = ($wrapPid -gt 0) -and [bool](Get-Process -Id $wrapPid -ErrorAction SilentlyContinue)
      if (($stepPid -gt 0 -or $wrapPid -gt 0) -and -not $sAlive -and -not $wAlive) {
        Start-Sleep -Milliseconds 150
        $finished = $true
        break
      }
      if ($stepPid -le 0 -and $wrapPid -le 0 -and $swWait.ElapsedMilliseconds -ge 500) {
        $finished = $true
        break
      }
      if ($swWait.ElapsedMilliseconds -ge ($waitSec * 1000)) { break }
      # 等的时候每 5 秒写一行轮询：包装脚本起来没有、两个进程号与是否还活着、步骤写了多少字节。后台步骤停在启动阶段时
      # 板上的记录里就有这一行（started=no、wrap=-、out=0），不用等到判据那一步超时才知道。
      if ($swWait.ElapsedMilliseconds -ge $nextPoll) {
        $nextPoll = $swWait.ElapsedMilliseconds + 5000
        $outLen = 0
        if (Test-Path -LiteralPath $outFile -PathType Leaf) { $outLen = (Get-Item -LiteralPath $outFile).Length }
        "BG-POLL name=$Name waited_ms=$($swWait.ElapsedMilliseconds) started=$(if ($wrapPid -gt 0 -or $stepPid -gt 0) { 'yes' } else { 'no' }) wrap=$(if ($wrapPid -gt 0) { $wrapPid } else { '-' }) wrap_alive=$(if ($wAlive) { 'yes' } else { 'no' }) step=$(if ($stepPid -gt 0) { $stepPid } else { '-' }) step_alive=$(if ($sAlive) { 'yes' } else { 'no' }) out=$outLen"
      }
      Start-Sleep -Milliseconds 100
    }
    if ($finished) {
      $code = '0'
      if (Test-Path -LiteralPath $doneFile -PathType Leaf) {
        $dChunk = Read-StepOutput $doneFile
        $dl = if ($dChunk.Count) { "$($dChunk[0])".Trim() } else { '' }
        if ($dl -match '^exit=(.+)$') { $code = $Matches[1] }
      }
      if ($wrapPid -gt 0 -and (Get-Process -Id $wrapPid -ErrorAction SilentlyContinue)) {
        for ($wi = 0; $wi -lt 20; $wi++) {
          if (-not (Get-Process -Id $wrapPid -ErrorAction SilentlyContinue)) { break }
          Start-Sleep -Milliseconds 50
        }
      }
      $outLines = Read-BgOutputLines $outFile $errFile $destFile
      foreach ($l in $outLines) { "$l" }
      Remove-BgStateFiles $Name
      if ($code -ceq 'timeout') {
        "BG-TIMEOUT name=$Name pid=$stepPid killed=0 ended=yes"
        exit 1
      }
      "BG-DONE name=$Name pid=$stepPid exit=$code"
      exit $(if ($code -match '^-?\d+$') { [int]$code } else { 0 })
    }
    $stop = Stop-BgProcessTree -BgName $Name -StepPid $stepPid -WrapPid $wrapPid
    Start-Sleep -Milliseconds 100
    $outLines = Read-BgOutputLines $outFile $errFile $destFile
    foreach ($l in $outLines) { "$l" }
    if ($stop.Ended) { Remove-BgStateFiles $Name }
    "BG-TIMEOUT name=$Name pid=$stepPid killed=$($stop.Killed) ended=$(if ($stop.Ended) { 'yes' } else { 'no' })"
    exit 1
  }
  'bg-stop' {
    if (-not $Name) { 'ERROR bg-stop needs -Name'; exit 4 }
    $pidFile = Join-Path $WorkDir "bg-$Name.pid"
    $wrapPidFile = Join-Path $WorkDir "bg-$Name.wrap.pid"
    $doneFile = Join-Path $WorkDir "bg-$Name.done"
    $outFile = Join-Path $WorkDir "bg-$Name.out"
    $errFile = Join-Path $WorkDir "bg-$Name.err"
    $destFile = Join-Path $WorkDir $(if ($Out) { $Out } else { "out-$Name.txt" })
    $stepPid = Get-BgPidFile $pidFile
    $wrapPid = Get-BgPidFile $wrapPidFile
    $sAlive = ($stepPid -gt 0) -and [bool](Get-Process -Id $stepPid -ErrorAction SilentlyContinue)
    $wAlive = ($wrapPid -gt 0) -and [bool](Get-Process -Id $wrapPid -ErrorAction SilentlyContinue)
    # 包装进程在写入 .done 后可能还需几十毫秒退出；若步骤已退出且 .done 已落盘，短暂等包装进程收尾，免得误报 already=no。
    if ((Test-Path -LiteralPath $doneFile -PathType Leaf) -and -not $sAlive -and $wAlive) {
      for ($wi = 0; $wi -lt 20; $wi++) {
        if (-not (Get-Process -Id $wrapPid -ErrorAction SilentlyContinue)) { $wAlive = $false; break }
        Start-Sleep -Milliseconds 50
      }
    }
    $already = (Test-Path -LiteralPath $doneFile -PathType Leaf) -and -not $sAlive -and -not $wAlive
    $code = 'killed'
    if ($already) {
      $dChunk = Read-StepOutput $doneFile
      $dl = if ($dChunk.Count) { "$($dChunk[0])".Trim() } else { '' }
      if ($dl -match '^exit=(.+)$') { $code = $Matches[1] }
      $outLines = Read-BgOutputLines $outFile $errFile $destFile
      foreach ($l in $outLines) { "$l" }
      Remove-BgStateFiles $Name
      "BG-STOPPED name=$Name pid=$stepPid already=yes exit=$code killed=0 ended=yes"
      break
    }
    $stop = Stop-BgProcessTree -BgName $Name -StepPid $stepPid -WrapPid $wrapPid
    Start-Sleep -Milliseconds 100
    $outLines = Read-BgOutputLines $outFile $errFile $destFile
    foreach ($l in $outLines) { "$l" }
    if ($stop.Ended) { Remove-BgStateFiles $Name }
    "BG-STOPPED name=$Name pid=$stepPid already=no exit=$code killed=$($stop.Killed) ended=$(if ($stop.Ended) { 'yes' } else { 'no' })"
  }
  'probe' {
    $kmdVer = "$((Get-CimInstance Win32_VideoController | Where-Object PNPDeviceID -like 'ACPI\RKCP3005\*' | Select-Object -First 1).DriverVersion)"   # 按硬件 ID 认本 GPU，不看设备名
    $stText = $null; $stErr = ''
    if (Test-Path -LiteralPath $StateFile -PathType Leaf) {
      try { $stText = [IO.File]::ReadAllText($StateFile) } catch { $stErr = $_.Exception.Message }
    }
    $pp = Get-ProbePackage -DriverVersion $kmdVer -StateText $stText -StateError $stErr -Root 'C:\rock5t\drivers\rk3588gpu'
    $ver = $pp.Version
    $pkg = $pp.Dir
    "FACT package.version=$ver"
    "FACT package.dir=$pkg"
    "FACT package.source=$($pp.Source)"
    "FACT package.why=$($pp.Why)"
    "FACT kmd.version=$kmdVer"
    'FACT package.dir.ok=' + $(if ($ver -and (Test-Path -LiteralPath (Join-Path $pkg 'install-resident.ps1'))) { 'yes' } else { 'no' })
    'FACT package.glprobe=' + $(if (Test-Path -LiteralPath (Join-Path $pkg 'vulkan\glprobe.exe')) { 'yes' } else { 'no' })
    $arches = @()
    if (Test-Path -LiteralPath (Join-Path $pkg 'd3d12probe.exe')) { $arches += 'arm64' }
    foreach ($d in Get-ChildItem -LiteralPath $pkg -Directory -Filter 'probe-*' -ErrorAction SilentlyContinue) { $arches += $d.Name.Substring(6) }
    "FACT probe.arches=$($arches -join ',')"
    # 包里带了哪些部分：build-info.txt 的 profile 一行写成 'profile <档位>  parts <部分,…|none>; why: …; left out: …'，
    # 部分列表由 tools\build.ps1 的 Get-ProfileParts 在同一次出包里写出，与包里实际带的内容同源。读不到这一行（旧包、
    # 没有这个文件）时报 unknown：判据据此判不出缺哪个部分，不拿别的文件（total.inputs、INF）推断。
    $parts = 'unknown'
    $info = Join-Path $pkg 'build-info.txt'
    if (Test-Path -LiteralPath $info) {
      foreach ($l in @(Get-Content -LiteralPath $info)) {
        if ($l -match '^profile\s+(dev|release)\s+parts\s+([a-z,]+)(;|\s|$)') { $parts = $Matches[2]; break }
      }
    }
    "FACT package.parts=$parts"
    'FACT boot.filetime=' + (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToFileTimeUtc()
    'FACT now.filetime=' + (Get-Date).ToFileTimeUtc()
    'FACT session.console=' + $(if (Get-ConsoleUser) { 'yes' } else { 'no' })
    $dp = (Get-DevProb) -split ' '
    "FACT device.problem=$($dp[1])"
    "FACT device.status=$($dp[2])"
    'FACT klog.len=' + $(if (Test-Path -LiteralPath $KernelLog) { (Get-Item -LiteralPath $KernelLog).Length } else { 'missing' })
    'FACT classkey=' + $(if (Get-ClassKey) { 'yes' } else { 'no' })
    if (Test-Path -LiteralPath "Registry::$paramKey") {
      $props = Get-ItemProperty -LiteralPath "Registry::$paramKey"
      foreach ($n in (Get-Item -LiteralPath "Registry::$paramKey").GetValueNames() | Sort-Object) {
        $hex = Format-RegDword $props.$n
        if ($null -ne $hex) { "FACT switch.$n=$hex" }
      }
    }
    'FACT probe.done=yes'
  }
  default { "ERROR unknown action '$Action'"; exit 4 }
}
