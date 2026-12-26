# board-checks.ps1：开发板判据的判定库。运行器 tools\ci\board-run.ps1 与单测 tools\test\test-board-run.ps1 用 dot-source 读入。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-REG
#
# 判据文件是各模块文档目录下的 board-checks.psd1（Import-PowerShellDataFile 读入的哈希表，只有数据，不执行代码）。
# 有两版，按 Schema 区分。两版的步骤、判据写法相同；第 2 版把步骤与判据分进若干个切片，问题单与上板计划按切片选取。
#
# 第 1 版的键：
#   Schema   = 1
#   Module   = '<文档号>'                 与模块注册表的文档号相同
#   Title    = '<英文一句>'
#   Minutes  = <整数>                     在开发板上的预计耗时
#   Visible  = 'none' | 'static' | 'slow' | 'fast'
#              none 不出画面；static 静止画面；slow 慢速变化（任意 1 秒内大面积变化不超过 3 次）；
#              fast 画面快速变化。fast 的模块缺省不运行，结果行为 SKIP。
#   Attended = '<英文一句>'               可选。要维护者在场做的那件事（插拔线缆、看屏、断电重启）。有这个键的切片
#              要人在场，自动排的批次不收它；没写时不需要维护者。非空、不超过 200 字符，写成别的类型或空的即读入报错。
#   Screen   = '<英文一句>'               切片的有效 Visible 为 static 或 slow 时必写：屏幕上画的是什么。非空、不超过
#              200 字符。Visible 为 none 时写了它读入报错（不出画面却说画了什么，数据与事实不符）。理由：有画面的切片
#              要维护者在场看效果，画面内容写在这里，排批次与读结果时一处取用，不必再翻模块文档。
#   Parts    = @('<部分名>', …)           可选。驱动包里要有这些部分。部分名只认 tools\build.ps1 的 $ProfileParts
#              （opencl、linux、mcdm），写错时读入报错并写出可用的名字。板上的实装包缺其中任何一项、或读不出包里带了
#              哪些部分时，该切片不运行任何步骤，出一行 '<前缀>.parts' 的 INVALID。第 1 版写在顶层，第 2 版写在切片里
#              （顶层的 Parts 会被忽略，所以那里写了它读入报错）。
#   Package  = '<档位名>' | 'any'         可选。切片要哪一种驱动包。档位名取 tools\build.ps1 的 $PackageVariants
#              （base、wddm32），any 表示两种包上都能运行；不写时为 base。写错时读入报错并写出可用的名字。板上的包是
#              别的档位时，该切片同样不运行任何步骤，出一行 '<前缀>.package' 的 INVALID；档位先于部分核对。
#              第 2 版写在顶层时是各切片的缺省。
#   Paths    = @('<仓库相对路径或以 / 结尾的目录前缀>', …)   可选。不写时取同目录 README.md“代码位置”表第一列的路径
#   Needs    = @( @{ Fact = '<事实名>'; Min = <数> | Max = <数> | Equals = '<值>'; Text = '<英文：所需条件>'; Unmet = 'SKIP' | 'INVALID' }, … )   可选
#              条件不满足时缺省判 SKIP（编号 '<前缀>.needs'）；写 Unmet = 'INVALID' 时判 INVALID（编号 '<前缀>.requires'，
#              原文写事实名、期望与读到的值，只判本片 INVALID，同批其他切片照常运行）。事实未探测到时一律判 INVALID。
#   Requires = @( @{ Fact = '<事实名>'; Min = <数> | Max = <数> | Equals = '<值>'; Text = '<英文：按片前提>' }, … )   可选
#              写法同 Needs（不写 Unmet），不满足时本片不运行步骤，只判本片 INVALID（编号 '<前缀>.requires'，原文写事实名、
#              期望与读到的值），同批其他切片照常运行；用于整片被测设备不在一类按片前提（区别于逐口空口或能力不支持的 SKIP）。
#   Switches = @( @{ Name; Value; Scope = 'Parameters' | 'ClassKey'; Restart = 'gpu-device' | 'reboot' | 'none'; Default }, … )   可选
#              Scope 缺省 Parameters，Restart 缺省 none。Value 是 -2147483648 到 4294967295 的整数（REG_DWORD 的
#              32 位，负数取其补码，-1 即 0xffffffff）；超出时读入判据文件即报错。Default（可选，32 位整数）声明该开关
#              缺省值（没写时也会按仓库 docs\kmd\diagnostics\registry\reference.md 总表查）；组首读到每个开关均已等于
#              目标值（含 absent 匹配已知缺省值）时，跳过无效的写注册表、重启与还原，并写 INFO 跳过记录。
#   Steps    = @( @{ Name; Exe; Args = @(…); Session = 'service' | 'console'; PerArch = $true|$false; Env = @{…};
#                    Upload; TimeoutSec; KernelLog = $true|$false; Background = $true|$false; Finally = $true|$false }, … )
#              Session：service 经 ssh 直接运行（会话 0）；console 必须在控制台会话里运行（查询或改变显示配置、
#              创建窗口的程序），由运行器经一次性的计划任务转过去。判据文件只声明，不自己处理转会话。
#              Exe 与 Args 里可写 {pkg}（板上的驱动包目录）、{probe}（该架构的探针目录）、{stage}（Upload 传到的目录）、
#              {arch}。Upload 是电脑上探针产物目录下的相对路径，运行器在这一步之前把它传到 {stage}。
#              Upload 的末段以 .exe 结尾时传的是测试程序（随出包或只换探针一起编出）；其余（.zip 一类）是数据文件：
#              码流包、片源包等由电脑上的脚本事先生成、不经出包编出的上传件（Test-BoardDataUpload）。传数据文件的
#              步骤必写 Make = '<英文：电脑上生成它的命令，或写明命令所在的文档一节>'（一行，非空，不超过 400 字符），
#              没写、写空，或写在不传数据文件的步骤上，读入判据文件即报错。数据文件不是程序：不进切片目录的 programs，
#              另列在 uploads（Get-BoardUploads）；运行器在切片开跑之前核对它在电脑上，不在时整片不运行、判 INVALID
#              并写出文件与 Make（Test-BoardSliceUploads）。
#              Arches = @('arm64' | 'x64' | 'x86', …) 可选，只对 PerArch 为真的步骤有意义：这一步在哪些架构上运行。
#              实际展开的架构是它与事实 probe.arches 的交集。写成空表、写了不认识的名字，或写在不是 PerArch 的步骤上，
#              读入判据文件即报错，原文写出文件、切片、步骤与键。
#   Extract  = @( @{ Name; From; Pattern; Min = 1; Join; On; After; Until; Rows; SkipWhen; Premise }, … )   可选。Pattern 的命名组成为每一项的变量。
#              Premise = '<英文一句：这一行从哪里来>'（From 的 Extract 可选）：取到的项数少于 Min 时不判 FAIL，判一行
#                INVALID <前缀>.premise.<Extract 名>，原文写 Premise、Missing: 与取到几行；依赖它的判据同样不出行。用于
#                旧驱动不写的新行：读不到说明装的驱动不对，不是被测功能的错。不能与 Rows 同写（参考表总取得到）。
#              Join = '<另一个 Extract>'、On = '<变量名>'：把那个 Extract 里 On 变量相同的一项的变量并进来；找不到时该项作废；右表同键有多条（同源成对重复事件）时按同键出现次序逐条配对，右表仅 1 条时共享该条
#              After = '<正则>'、Until = '<正则>'（Extract 与 match、absent、info 判据可选）：只看来源的一段。After 取第一条
#                匹配行之后的行（例如驱动加载行之后，只看新起的这一次）；Until 再截到其后第一条匹配行为止（含这一行，
#                例如一个口的 EDID 那一段）。找不到 After 或 Until 的行时判 FAIL，不退回整份来源：范围是判定的一部分。
#              Rows = @('<行>', …)：不读来源、不写 From，按 Pattern 逐行取这几行，用于把参考表写进判据（例如按像素时钟查
#                锁相环参数的表，Join 到读出的时钟上取一行）。表从哪里来写在判据文件的注释里。
#              SkipWhen = @{ From; Present = @('<正则>', …); Absent = @('<正则>', …); Text; Quote }（Extract 与判据可选）：
#                条件同下面的 SkipWhen，成立时这一个 Extract 不取（依赖它的 ForEach 判据各出一行 SKIP），或这一条判据只出
#                一行 SKIP，原文是 Text。用于“这一步要的模式这台显示器没有”一类只影响几条判据的情形
#   SkipWhen = @( @{ Id; From; Present = @('<正则>', …); Absent = @('<正则>', …); Text; Quote }, … )   可选。
#              对 From 的全文（各行以换行相接，正则的 . 匹配换行）：Present 全部匹配且 Absent 全部不匹配时，
#              整个模块只出一行 SKIP，原文是 Text。用于“这份输出不适用本判据”的情形，例如旧版探针的输出。
#              Quote = '<正则>'（两种 SkipWhen 都可选）：成立时原文之后接 '; read: <From 里第一条匹配 Quote 的行>'，
#              写出判 SKIP 所依据的读数（例如被拒的那一行）；没有匹配的行时接 '; read: no line matching /<Quote>/'
#   Checks   = @( @{ Id; From; Kind = 'match' | 'absent' | 'info' | 'klog-clean' | 'probe-result' | 'json-result' |
#                    'value' | 'latency' | 'each' | 'errors' | 'order' | 'all' | 'any'; Pattern; Before; After; Key; Min; Count; Max; Allow; ForEach; AllowZeroPass; Of }, … )
#              大小写：absent 区分大小写（同 Extract、SkipWhen、After、Until 的 .NET 正则缺省），match 与 info 不分大小写。
#              absent 命中一行即判 FAIL，不分大小写会把驱动里一句正常的小写文字当成大写的那种结论；Pattern 的字面文字按
#              驱动或程序写出的原样大小写写，开发侧的判据检查（board-absent-case 规则）核对它在源码的格式串里找得到。
#              klog-clean 不写 Pattern，来源必须是内核日志：没有 E 级的行，也没有 tools\lib\kernel-faults.ps1 认出的
#              页错误与超时恢复事件。事件的认法只在那一份库里维护，判据文件不各写一份正则。
#              probe-result 不写 Pattern，来源必须是程序输出：取最后一行 RESULT 行，写法
#              RESULT pass=<N> fail=<M> [skip=<K>] [exit=<E>]，其后可带说明。skip= 可以不写（按 0 算），也可以写在
#              exit= 之后：开发板实测 d3d12probe 两种都有，-hang 一类模式打 RESULT pass=16 fail=0 exit=0，
#              etw-markers 打 RESULT pass=6 fail=0 exit=0 skip=0。要求 fail 为 0，带 exit 时 exit 为 0，
#              pass 不少于 1（AllowZeroPass = $true 时可以为 0）。没有 RESULT 行、RESULT 行缺计数或不符要求时 FAIL，
#              原文写明哪个字段、取值多少；若同源含有结构化 ERR 行，判 FAIL 时另附同源前 2 条拆好的 ERR 字段
#              （'; err(<总数>): …'；同源没有 ERR 行时输出不变）。exit 只认十进制整数（probe_result.h 以 %d 写出），写成别的（0xC0000005、1abc）
#              判 FAIL；计数超出 64 位整数同样判 FAIL，写明字段。AllowZeroPass 只能写 $true 或 $false，写成别的
#              （'false'、'no'、0）时读入判据文件即报错。
#              进程退出码：运行器的步骤脚本在程序结束后写一行 exit=<进程退出码>。最后一行 RESULT 之后记下的进程退出码不为 0
#              时，按这一行 RESULT 自报的 exit 核对：自报的 exit 为 0 或不写 exit 时判 FAIL；自报的 exit 不为 0 时，与进程
#              退出码相同才不核对，不同（例如自报 exit=1，进程以访问违例 -1073741819 退出）时判 FAIL。判 FAIL 时原文写出
#              两者的取值：探针写完 RESULT 之后在清理阶段崩溃或出错，RESULT 行不能作数。其后没有 exit=<十进制整数> 一行
#              （旧版运行器的证据、步骤没有跑完）时不核对。自报的 exit 只认紧跟计数的 exit 字段，说明字段与引号内的
#              文字（reason="child exit=0"）不算，取法见 Get-BoardResultExit。
#              match 判据命中的行里有 RESULT 行时，判据成立之后同样按这一条核对。核对的总是最后一行 RESULT，不论命中的是
#              哪一行；自报的 exit 不为 0 而与进程退出码相同时不核对，这时判据的 Pattern 多半有意不看 exit。
#   第 1 版的整份文件算一个切片，切片名固定为 all：问题单写 board_check: "<文档号>:all"，上板汇总 summary.json 的
#   slice 也写 all。结果行的编号仍是 <文档号>.<判据号>，证据放在 <证据目录>\<文档号>\。
#
# 第 2 版的键：
#   Schema = 2；Module、Title、Minutes、Visible、Paths、Needs、Requires、Attended、Screen 同第 1 版，是各切片共用的缺省；
#   顶层不写 Steps、Checks 等。
#   Slices = @( @{ Name = '<切片名>'; Minutes; Visible; Needs; Requires; Attended; Screen; Switches; Steps; Extract; SkipWhen; Checks }, … )
#     Name 由小写字母、数字与 '-' 组成、以字母开头，模块内不重复；问题单的 board_check 写 '<文档号>:<切片名>'。
#     Steps 与 Checks 必写。Minutes、Visible、Attended、Screen 不写时取模块的；Needs、Requires 与模块的合在一起核对；
#     其余键写法同第 1 版。
#   结果行的编号是 <文档号>:<切片名>.<判据号>，证据放在 <证据目录>\<文档号>\<切片名>\。
#
# 步骤的动作（两版都可用）：Action 缺省 'run'，即上面的程序步骤；其余动作只写 Name 与下列键：
#   'restart-gpu'       重启 GPU 设备并核对固件重新启动（与开关的重启同一判法），结果行 <前缀>.<步骤>.restart。
#   'disable-enable'    pnputil 先停用再启用 InstanceId（缺省为 GPU 设备 ACPI\RKCP3005\0），等它回到问题码 0、状态 OK
#                       （TimeoutSec 缺省 60）；结果行 <前缀>.<步骤>.device。
#   'pnp-check'         读 InstanceId（缺省 GPU 设备）的问题码、状态与驱动版本，结果行 <前缀>.<步骤>.device；
#                       Status 缺省 'OK'（同时要求问题码 0），写别的状态（例如 'Error'）时核对设备停在该状态。
#   'reboot'            整板重启，经 tools\board\reboot-wait.sh 等 Windows 回来；结果行 <前缀>.<步骤>.reboot。
#                       回不来时整次运行停下，写一行 INVALID run.setup。
#   'verifier-oneboot'  对 Driver（缺省 rk3588gpu.sys）打开 Driver Verifier 标准项、只对下一次开机生效，整板重启，
#                       以 verifier /query 核对该驱动在受验证列表里；结果行 <前缀>.<步骤>.verifier。切片结束时
#                       （含异常退出）运行器 verifier /reset 并再重启一次，结果行 <前缀>.verifier.undo。
#   'linkr-snap'        电脑上用 UVC/Linkr 采集设备截一张 HDMI 画面存为 <步骤>.jpg；结果行 <前缀>.<步骤>.snap 为 INFO（只记录）。
#                       可选写 Judge = @{ Mode = 'signal'|'solid'|'regions'|'scene'|'card'|'match'; ... } 自动判读，
#                       结果行 <前缀>.<步骤>.judge（回放同判），并将 STAT/ERR/ENV/JUDGE 行写入 <步骤>.txt（可配 Capture / errors）。
#                       Mode 门槛见 docs\testing\board\criteria.md（match 只记录 INFO 不阻断）；Target（或 ScreenFrom 指向的
#                       探针 SCREEN target=<n> 行）与事实 capture.target 不一致时判 SKIP 并写出两者取值。
#   'host-run'          在电脑侧运行白名单内的工具（Program 须在 tools\host\registry.psd1 登记，未登记或越界路径一律拒收
#                       判 INVALID 并写 HOST-REJECT 行，绝不执行）；支持 Args（展开 {run.token}、{evidence}、{run.evidence}、
#                       {root}、{变量}、{fact:<名>}）、Env、TimeoutSec、Capture、SkipIf、Repeat、Finally、AfterMatch；
#                       输出存为 <步骤>.txt，照常供判据引用。
#   'host-agent'        起停电脑侧后台代理进程：Op = 'start' 必写 Program（登记表中 Agent = $true），可选 Args、StopArgs、
#                       Env、ReadyPattern、ReadyTimeoutSec、TimeoutSec；Op = 'stop' 必写 Target 指向前面一个未停的 start 步骤。
#                       每个 start 必须有配对的 stop（读入即核对）；切片结束（含超时、失败、运行器异常/中断）时执行层在 finally
#                       路径必定停止代理进程树、回收输出并执行 StopArgs 还原设置。不可写在 Preflight 里。
#   restart-gpu、disable-enable、reboot、verifier-oneboot 缺省取该步期间的内核日志（KernelLog 缺省为真），其余缺省不取。
#   动作的输出写 <步骤>.txt，内核日志写 <步骤>-klog.txt，判据照常以 '<步骤>' 与 '<步骤>:klog' 引用。
#   AfterMatch = @{ Stream = 'klog'; Pattern = '<正则>'; TimeoutSec = 30 }（任何步骤可选）：运行该步之前等内核日志出现
#     匹配的行。从上一步开始时的位置读起（第一步从开关的 GPU 设备重启之前读起，没有重启时从该步之前读起），只看当前
#     这次开机的行。等到时结果行 <前缀>.<步骤>.after 为 PASS；等不到为 FAIL，该步不运行。
#   'window'            维护者在场的一段操作窗口：按 Seconds 到时结束，或 UntilPattern 一出现就提前结束；
#                      窗口期间每 2 秒轮询采集日志流：缺省 Stream = 'klog'（GPU 内核日志，写 <步骤>-klog.txt，以 '<步骤>:klog'
#                      引用）；也可写 Stream = 'hdmirx'|'hdmirxaud'|'usbc'|'idd'|'d3d12umd'|'d3d10umd' 或 Streams = @(...)
#                      经 board-agent.ps1 drvlogs 采集对应驱动日志流，写 <步骤>-<流>.txt，以 '<步骤>:<流>' 引用。
#                      一行 INFO <前缀>.<步骤>.window 记实际用时与取到的行数。Prompt 必写（英文一句，不超过 200 字符），
#                      写明维护者在窗口里可以做的操作，次数与时刻不限，例如 'Plug the HDMI cable in and out a few times.'
#                      只写 Name、Action、Prompt、可选 Stream/Streams 与 Seconds/UntilPattern：窗口不运行程序；只写 UntilPattern 时最多等 120 秒。
#                      用了窗口的切片必须写 Attended，否则读入报错（上板调度服务按 Attended 决定要不要把维护者叫来）。
#   'join'              等待并回收前面一个后台 run 步骤（Background = $true）的输出与退出码。Target 必写，指名前面一个
#                      Background = $true 的步骤名（每个后台步骤必须且只能被 join 一次，期间不得有 reboot/verifier-oneboot）；
#                      TimeoutSec 可选（正整数，缺省 60 秒）；Kill = $true|$false 可选（缺省 $false；为真时直接强制结束后台
#                      进程树并收已有输出，适合后台长跑负载配前景抓取/注入的场景）。正常结束或 Kill 结束记 INFO，超时强制结束
#                      记 INVALID（均取回已有输出写进 <Target>.txt）；结束不了进程树时置 $script:BoardStopGroup 停止同组后续步。
#                      切片异常结束时（前景步超时、运行器抛异常/中断、前提不满足），执行层的 finally 路径必然强杀所有未 join 的
#                      后台进程树并取回已有输出，绝不留孤儿进程。
#   步骤键 Background = $true|$false（仅 run 步骤可选）：为真时在后台启动（不阻塞后续步骤），不可与 WaitFor、Capture、Share、
#                      Repeat、PerArch、Finally 同写，不可写在 Preflight 里；须由后续 Action = 'join' 回收。
#   步骤键 Finally = $true|$false（步骤可选）：为真时成为切片级还原步，无论前序步骤 PASS、FAIL、INVALID、超时、前提不满足还是
#                      运行器抛异常/中断，必定在切片的 finally 路径（后台步骤清理之后、Verifier 复位之前）按声明次序执行，每步
#                      独立捕获异常，互不阻塞；仅在整板失联（$script:BoardLost）时跳过并记 INVALID。不可用于 window、
#                      verifier-oneboot、join、Preflight 或 RebootShare 的 reboot 步，不可与 Background、Share、AfterMatch、Premise 同写。
#
# 判据的四种新判法（Kind）与两个步骤键（Capture、WaitFor）：
#   Capture = @{ Name = '<变量名>'; Pattern = '<正则>' }（run 步骤可选）：从这一步的输出里按正则取一个值存为变量。
#     取值的捕获组写成 (?<value>…)，没有这个组时取第一个捕获组，再没有时取整个匹配。变量名是小写字母、数字与 '_'
#     （与 {名字} 同一口径），后面的步骤参数、判据的 Pattern 与算式都可以引用它。这一步的输出里没有匹配的行时，
#     结果行 <前缀>.capture.<变量名> 判 FAIL（程序没报出这个值），引用它的判据各判 INVALID。
#     Capture 也可以写成几项的数组，一步的输出里取几个值：
#     - 同名的几项是同一个值的几种读数（例如系统报的与驱动日志里的），只能写在同一步里。取到的几种必须相同：
#       不同时 <前缀>.capture.<变量名> 判 INVALID，原文写出每种读数的取值与它所在的那一行；都相同且不止一种时记一行
#       INFO 写出各自的原文；只取到其中一种时按那一种（读数缺一种不算矛盾）；一种也没有取到时同上判 FAIL。
#     - Pattern 里可以写 {名字}，引用前面步骤取到的值，或同一步里写在它前面、之后不再出现的名字（引用时那个值的
#       几种读数都已取完）；代入时按正则转义。引用的值取不到（FAIL、INVALID）时这一项同样取不到，不另出行。
#     - 一项可以另写 Premise = '<英文一句：切片要板上有什么>'，这个名字就是切片的前提（例如“报 HDR 的显示器接在某个
#       HDMI 目标上”）。它取不到（没有匹配的行、几种读数不一致、来源无效）时不是被测功能的错：执行层不再运行切片后面的
#       步骤，判定层只出一行 INVALID <前缀>.premise.<变量名>，原文写 Premise、缺什么，以及这一步读到了什么（输出的前 8 行），
#       不出 capture 行，其余判据都不判，切片判 INVALID。
#     - 写了 Premise 的一项可以另写 Carry = $true：这个前提是整批不变的接线事实（例如“Pixio 接在某个 HDMI 目标上”）。
#       同一批里一片判它不满足后，后面写了同一句 Premise 且 Carry = $true 的切片不再运行：不写开关、不重启、一步不跑，
#       只记一行 SKIP <前缀>.premise.<变量名>，原文写哪一片已判不满足、它的证据文件与这句 Premise（切片判 SKIP、
#       skipped 为真，批次不因此判 INVALID）；一组开关相同的切片全被这样拦下时整组不写开关、不重启
#       （board-exec.ps1 的 Get-BoardCarrySkip）。前提会随开关、换模式、注入或前面切片的操作而变的不写 Carry；
#       window 步骤之后才读的前提不沿用（窗口里维护者可能刚接好）。同名几项按第一处写了 Premise 的那一项取 Carry。
#     步骤的 Exe 或 Args 引用了取不到的变量（Capture 判 FAIL 或 INVALID）时，这一步是在不知道那个值的情况下运行的：
#     来源写这一步（'<步骤名>' 与 '<步骤名>:klog'）的判据与 Extract 各判 INVALID，原文写出是哪个变量、为什么取不到；
#     这一步自己的 Capture 同样取不到。
#   WaitFor = @{ Pattern = '<正则>'; TimeoutSec = 60; IntervalSec = 2 }（run 步骤可选）：重复运行这一步，直到它的输出里
#     出现匹配的行或到了上限。等到时结果行 <前缀>.<步骤>.wait 判 PASS（写第几次、用了多少毫秒），用时存为变量
#     '{<步骤名>.ms}'，供 Kind = 'value' 判；等不到判 FAIL 并写出最后一次输出的第一行，这一片不再重试。
#     用时写在 <步骤>-wait.txt（WAIT <步骤> ms=<毫秒> attempt=<次> matched=yes|no），判定层从那一个文件取，回放同样。
#   Kind = 'value'：数值判定。Value 与 Min、Max、Equals 都是算式，支持 {变量}、{fact:<事实名>}、
#     {reg:<Scope>\<值名>}、十进制与 0x 十六进制数、+ - * / 、括号与 ceil(…)。按数值比较：Equals 数值相等、
#     Min 不小于、Max 不大于。同一变量前后取两次再求差就是计数增量：Value = '{after}-{before}'。
#     不写 From（不读来源文件）；取值不是数时判 INVALID 并写出取值。结果行写算式、算出的数与每个引用的取值。
#   Kind = 'latency'：时延判定。Start 与 End 是两个正则，Key 指名两边都有的捕获组 (?<Key>…)；按行序把每一条 Start
#     与它之后同键的第一条 End 配对，用行首的 [秒.微秒] 或 HH:MM:SS.fff 时间戳算用时（同类时钟，HH:MM:SS.fff 处理跨零点）。
#     MaxMs 是门槛，Source 必写（门槛的出处：外部规范、系统超时，或维护者确定的产品指标）。结果行写每一对的用时、最大值与
#     未配对数（有 Start 没有 End 的条数）；最大值超过 MaxMs 或有未配对的 Start 判 FAIL。冷启动的起点取驱动加载行。
#     来源可为 '<步骤>:klog'、'<步骤>:<驱动流>'（hdmirx/hdmirxaud/usbc/idd/d3d12umd/d3d10umd）、'<步骤>-umd12' 或 '<步骤>'。
#   Kind = 'each'：逐事件判定，配 'window' 或其他步骤用。每一条 Trigger 行都要在 WithinMs 内有同一个 Key 的 Response 行
#     （行首时间戳支持 [秒.微秒] 与 HH:MM:SS.fff），事件数不少于 Min（缺省 1）；漏一个事件、有一条超过 WithinMs 或有行没有
#     时间戳都判 FAIL。来源可为 '<步骤>:klog'、'<步骤>:<驱动流>'、'<步骤>-umd12' 或 '<步骤>'。
#     窗口里维护者做的事不限次数与时序，判据只判"驱动每次都跟上了"。
#   Kind = 'errors'：结构化错误行判定（统一格式见 docs\testing\board\criteria.md）。不写 Pattern；From 可为步骤输出、
#     '<步骤>:klog' 或 '<步骤>-umd12'，支持 After、Until 与 Repeat。扫描程序输出的 ERR / ENV 行与驱动日志（内核日志、
#     用户态驱动日志的 E / W 级行）句末带 '{obj=… field=… want=… got=…}' 尾部的行；DUMP … begin 到 DUMP … end 块内与
#     'DUMP ' 开头行跳过，SKIP 行只作记录不计错误。判法：
#     - 来源无效判 INVALID；
#     - 有 ENV 行判 INVALID，原文列前 3 条拆好的字段；
#     - 未被 Allow 放过的 ERR 行数超过 Max（缺省 0，须为非负整数）判 FAIL，原文列前 3 条拆好的 case、obj、field、
#       want->got 与 rc（或 st）；
#     - 其余判 PASS。
#     Allow（可选，放过故障注入一类的预期错误）：哈希表列表，每项须至少写一个匹配键（Pattern 正则匹配整行，或 Case /
#     Obj / Field / Want / Got / Rc 按拆出的字段精确匹配，多项相与；可引用切片变量 {名字}），并必写出处 Source（或 Why，
#     非空单行且不少于 8 个字符）；写成裸字符串、空列表、缺匹配键或缺出处时读入即报错。
#   Kind = 'order'：先后顺序判定。Before 与 After 为两个必填正则（支持 {名字} 占位符），不写 Pattern，也不写范围截断键
#     Until；可选 Key 指名两个正则共有的命名捕获组 (?<Key>…)，按每个键分别校验先后。两行均带同类时间戳（内核日志
#     [秒.微秒] 或驱动日志 HH:MM:SS.mmm）时按开机纪元（KLOGR boot:）与时间戳比较先后（同时间戳按行序破平），否则按行序比较；
#     缺少任一匹配、Before 未严格早于 After、或同键任一边缺失时判 FAIL；内核日志不完整（incomplete）判 INVALID。
#   Kind = 'all' | 'any'：组合判定。不写 Pattern、Before、After、Key，写 Of = @( 子判据, … )，每项是哈希表，写 Kind、
#     可选 Label（非空单行，展开 {名字} 后写进结果原文）与该 Kind 自己的键；子判据继承外层判据的 From、ForEach 与变量，
#     不写 From、Id、Repeat、ForEach、After、Until、SkipWhen、Allow。可嵌套的子判据 Kind 为 match、absent、info、order、
#     all、any（match/absent 写 Pattern，可选 Min、Count；order 写 Before、After，可选 Key；all/any 再写 Of）。
#     all 要求所有非 info 子判据 PASS（有 FAIL 判 FAIL，否则有 INVALID 判 INVALID）；any 只要有一个非 info 子判据 PASS
#     就 PASS（都不 PASS 时有 INVALID 判 INVALID，否则 FAIL）；Of 里至少要有一条非 info 子判据。
#     Kind = 'info' 的子判据只作诊断记录，不影响合并结论，原文写进组合判据的原文（PASS 时只写判过的子判据，FAIL 或
#     INVALID 时写出全部子判据的原文，用来区分命中了哪些、缺了哪些证据）。内核日志不完整（incomplete）时逐条子判据沿用
#     原来的判法（例如 order 判 INVALID）再按上面的规则合并。
#
# 前提（Preflight，顶层或切片键）：@{ Steps = @(…); Checks = @(…) }，写法与步骤、判据相同，只认这两个键。
#   整批开始时最先运行，一批里所有切片的前提合在一起先跑，一次列出全部不满足项。不是 PASS/INFO 的一条只拦它护着的
#   切片（切片的 Preflight 护着那一片，模块顶层的护着本批里该模块的各片）：这些切片不运行，汇总里各记一行 INVALID，
#   原因写 'unmet premise: <判定项> <原文>'（多项以 '; ' 相接），其余切片照常运行；本批全部切片都被拦下时整批停下。
#   在场批次（有切片写了 Attended）任何一条不过即整批停下，每个切片的原因列全部不满足项。两种情况都另打印一行
#   PREFLIGHT 给维护者看（缺什么、该怎么接，见 Get-BoardPreflightOutcome）。前提读的是板上已有的状态（设备、注册表值、
#   程序输出），不写开关、不重启：它不产生操作窗口，所以不接受 window 步骤（读入报错）。模块顶层的 Preflight 对这个
#   文件的每个切片只跑一次。
#
# 注册表事实（Needs、Requires 与 Preflight、算式可引用）：'reg:<Scope>\<值名>'，Scope 写 Parameters 或 ClassKey。
#   运行器开批时读出这些值（board-exec.ps1 的 Get-BoardRegistryFact），值写成 '0x…'（REG_DWORD 的十六进制）、
#   'absent'（没写过，驱动读到它的缺省值）或 'unknown'（读不出、或不是 REG_DWORD）。比较时按数值读：absent 算 0，
#   unknown 不算数（Needs 缺省判 SKIP，Requires 或 Unmet = 'INVALID' 判 INVALID，均写出读到的值；算式判 INVALID）。
#   现有一批切片依赖开发板上的常设值（例如 VideoEnable=1），写进 Needs、Requires 或 Preflight 才能核对。
#
# 切片键 Seconds（时长预算，秒；缺省 60）：运行器在一批里按预算从短到长排切片（预算相同保持原次序）；
#   实测超过预算时另记一行 INFO '<前缀>.budget'，原文以 OVER-BUDGET <用时>/<预算> 开头（只记不判，不计入切片判定），
#   summary.json 的每片写 seconds 与 budget，上板分拣据此把超预算记进模块的非阻塞预算单。
#   超过 60 秒的预算要写 Why（写法规则见 docs/testing/board/）。
# 切片键 OnlyIfFail = '<切片名>'：只在同一批里那一个切片判为 FAIL 或 INVALID 时才运行（关沙箱、开调试、留取证的切片）。
#   那一片通过时这一片不运行，记一行 SKIP '<前缀>.onlyif'（切片判 SKIP、skipped 为真，批次不算 INVALID）；
#   指定的切片不在这一批里时不跳过（单独点名跑它就是要跑它）。
# 步骤键 Share = '<共享名>'（run 步骤可选）：一次运行的证据给同一批里几个切片判。同一批里共享名、会话、程序、参数、
#   环境变量、架构、上传的程序、取不取内核日志、开关组（Switches，见“分组”）与包档位（Package）都相同、两次之间没有
#   整板重启的步骤只运行一次（board-exec.ps1 的 Get-BoardShareKey；程序与参数按代入变量之后的原文比；整板重启按这次
#   运行发出过的次数比，重启之后的步骤不取重启之前那一次运行的证据）。后面的切片不再运行，把那一次的输出、
#   内核日志与用户态驱动日志复制成自己这一步的证据，另写 <实例>-shared.txt 一行
#   'SHARED <实例> share=<共享名> from=<切片> step=<那一片的实例> evidence=<那一片的证据目录>'，并记一行 INFO
#   <前缀>.<实例>.shared，写证据取自哪个切片的哪一步。任何一项不同就各自运行，INFO 写出哪一项不同。判据照常按本切片的
#   步骤名引用；回放读复制过来的文件，与在线运行同判；summary.json 的切片另写 shared（Get-BoardSharedEvidence）。
#   只有作数的一次给别人用：这一步没有记 INVALID、输出非空、取内核日志时日志头有效。首个要它的切片被跳过（OnlyIfFail、
#   Preflight 不过、包不符、开关读回不符）或这一步不作数时，由下一个要它的切片运行。运行共享的一步时，同批里同名
#   共享步骤的判据一并算进“取不取用户态驱动日志”“内核日志能否在板上就地判”，证据够每个共用它的切片判。
#   共享名是小写字母、数字与 '-'，至多 64 个字符，一个切片里不重名；不能与 WaitFor、AfterMatch 同写（等待与日志起点
#   属于各自的切片），不写在 Preflight 里。共享的一步单独一次调用，不与相邻步骤合并。
# 切片键 RebootShare = '<共享名>'（第 2 版的切片可选）：这个切片的整板重启可以与别的切片合用一次。同一批里写了同一个
#   名字、开关组（见“分组”）与包档位（Package）都相同的切片排在一起（Group-BoardSlices），由运行器一起运行：各片重启
#   之前的步骤依次运行，整板重启一次，再依次运行各片重启之后的步骤并判定（board-exec.ps1 的 Invoke-BoardRebootShare）。
#   不写这个键的切片照旧自己重启，不与任何切片合用。一片重启之前的步骤失败只影响它自己的判定；前提（Capture 的
#   Premise）没有取到的那一片不再运行后面的步骤，不算进这次重启，别的切片照常重启、运行。
#   写法：名字同 Share（小写字母、数字与 '-'，至多 64 个字符）；切片恰有一步 Action = 'reboot'（它之前的步骤在重启之前
#   运行，之后的在重启之后），没有 verifier-oneboot 步骤（它自己重启两次），重启那一步不写 AfterMatch，没有名为
#   '<重启的步骤>-boot' 的步骤（输出会与开机记录同名）。只写在切片里，写在顶层读入即报错。
#   开机标识：重启之后每片的证据目录各有一份 <重启的步骤>-boot.txt，首行 'REBOOT-SHARE share=<名> slices=<切片,…>
#   pre=<这一片在重启之前运行过的步骤实例,…|none>'，其后是 tools\board\reboot-wait.sh 的两行原文 'previous boot <时刻>;
#   reboot issued at <时刻>' 与 'WINDOWS UP: boot <时刻> …'（开机时刻 HH:MM:SS 即开机标识）。判定层据此出一行
#   <前缀>.<重启的步骤>.boot（Test-BoardRebootBoot，回放同判）：重启之后的开机与重启之前的相同（没有真的重启）、
#   这一片重启之前的步骤没有都记在 pre 里、或文件缺这几行时判 INVALID，并且重启那一步与其后各步的证据不作数
#   （引用它们的判据与 Capture 判 INVALID）；其余 PASS，写开机标识与合用这次重启的切片。summary.json 的切片另写
#   reboot（Get-BoardRebootRecord），照录这份记录。
# 步骤键 SkipIf = @{ Value = '<算式>'; Equals|Min|Max = '<算式>'; Text = '<英文原因>' }（任何步骤可选）：按前面步骤
#   Capture 取到的值、WaitFor 的 {<步骤>.ms} 以及 reg:、fact: 事实决定要不要运行这一步，算式写法与 Kind = 'value'
#   相同（Get-BoardExpressionValue）。Value 与 Text 必写，Equals/Min/Max 至少写一项，只认这五个键；引用的 {名字} 必须由
#   排在这一步之前的 Capture 定义（读入即核对）。条件成立时不运行这一步，写一行 SKIP <前缀>.<步骤>.skip（带原因和
#   读到的值），引用这一步的判据与 Extract 判 SKIP、不判 FAIL；条件引用的值读不到或不是数时判 INVALID <前缀>.<步骤>.skip
#   并写原因，这一步同样不运行（不当作成立或不成立），引用这一步的判据判 INVALID；条件不成立时照常运行。回放同判。
#   带 RebootShare 的切片的 reboot 一步不写 SkipIf。
# 步骤键 Repeat = @{ Count = <≥2 的整数>; Why = '<次数出处>' }（run 与 restart-gpu、disable-enable、pnp-check、reboot、
#   linkr-snap 步骤可选）：把这一步按固定次数重复运行，展开为实例 '<步骤名>-1'…'<步骤名>-N'（与 PerArch 同写时为
#   '<步骤名>-<架构>-1'…'N'），每次的输出与内核日志分开存放（<实例>.txt、<实例>-klog.txt）。Count 须为不少于 2 的整数；
#   Why 必填（非空单行字符串，至少 8 个字符），写明重复次数的出处（同 Seconds 的 Why），缺少或只写裸整数时读入即报错。
#   不能与 Share、WaitFor、Capture 同写，不能用于 window、verifier-oneboot、Preflight 步骤或 RebootShare 切片的 reboot 步骤，
#   也不能与同切片里已有 '<步骤名>-<k>' 步骤重名。引用重复步骤的判据与 Extract：
#   - 缺省（或写 Repeat = 'each'）逐次判定：对 1..Count 每次各判一次，每次都要成立；Id 可写 {iter}（展开为 1..N），
#     没写 {iter} 时自动追加 '.1'…'.N'，原文以 'repeat <k> of <N>: ' 开头写明是第几次（失败时直接写出第几次）。
#   - 写 Repeat = 'all' 合计判定：把 1..Count 合并为一条判定（原文以 'across <N> repeat(s) (<步骤>-1..N…): ' 开头）；
#     任一次的来源无效即判 INVALID；probe-result / json-result 对各次计数求和并逐次核对退出码与崩溃；match、absent、
#     info、klog-clean、latency、each 与 Extract 在合并后的行上判定（match 命中 RESULT 行时同样逐次核对退出码）。
#     写 Repeat = 'all' 时不能引用 {iter}；不指向重复步骤的判据与 Extract 不能写 Repeat 或 {iter}。
# 切片键 OnFailDump（可选；第 1 版写顶层，第 2 版可写顶层作各片缺省或在切片里覆盖）：切片运行并判为 FAIL 或 INVALID 后
#   立即执行的失败转储，每步产物落盘为证据目录下的 dump-<步骤名>.txt；所有转储结果只记 INFO（<前缀>.dump.<步骤名>），
#   绝不改变切片原有判定，也不计入切片的 Seconds 预算。PASS、SKIP 或未运行的切片不执行转储，不产生 dump-*.txt。
#   不写这个键时切片行为与此前完全一致。写法：
#   - $true 或 'default'：执行缺省失败转储（snapshot 调用 {pkg}\gpudiag.ps1 snapshot -> dump-snapshot.txt；drvlogs 调
#     board-agent.ps1 drvlogs 按切片 Paths 增量取 gpu、d3d12umd、d3d10umd 及涉及的 hdmirx/hdmirxaud/usbc/idd 日志 ->
#     dump-drvlogs.txt）。
#   - $false：关闭（第 2 版切片可用于覆盖顶层的 OnFailDump）。
#   - 哈希表列表：自定义转储步骤（可与内置动作混写）。每项可写 Action = 'run'（写了 Exe 时缺省）|'snapshot'|'drvlogs'|'default'：
#     * 'run'：Name（小写字母/数字/'-'）、Exe、Session（'service'|'console'）必填，可选 Args、Env、TimeoutSec；
#     * 'snapshot'：可选 Name（缺省 'snapshot'）、TimeoutSec；
#     * 'drvlogs'：可选 Name（缺省 'drvlogs'）、Streams（有效驱动流名数组，见 board-agent.ps1 drvlogs）；
#     * 'default'：展开为内置的 snapshot 与 drvlogs 两步。各转储项 Name 不可重名。
# 切片键 DebugRerun（可选；第 1 版写顶层，第 2 版只写在切片里）：切片运行并判为 FAIL 或 INVALID 后，带调试档参数与环境变量
#   重跑指定的一个 run 步骤一次。写法为 '<步骤名>'，或哈希表 @{ Step = '<步骤名>'; Args = @(…); Env = @{…}; TimeoutSec = <正整数> }
#   （Args 缺省 @('-debug')；Env 在该步原有环境变量基础上自动补 PROBE_DEBUG=1、RK_D3D12_VERBOSE=1、RK_UMD_VERBOSE=1）。
#   重跑输出存为 dump-debug-<实例名>.txt（带 KernelLog 时另存 dump-debug-<实例名>-klog.txt），不覆盖原步骤证据（回放同判），
#   只记 INFO（<前缀>.dump.debug.<实例名>），绝不改变切片判定；重跑用时单独记录（summary.json 的 debug_rerun_seconds），
#   绝不计入切片的 seconds 与 Seconds 预算（不触发 OVER-BUDGET）。PASS 或 SKIP 切片不执行重跑。不写这个键时行为不变。
#
# 开批派生事实（Needs、Requires、SkipIf、value 与 Judge 可引用，开批按本批切片需求探测并写入 facts.json）：
#   display.readable、display.paths、display.kind、display.targets、
#   display.primary.{target,mode,refresh}、display.hdr.targets（支持 HDR 的目标号列表）、
#   display.t<N>.{source,active,lines,refresh,total_lines,port,vp,receiver,hdr,dc30,max_tmds,preferred}（显示拓扑与端口能力）；
#   video.readable、video.node.{vdec,av1,enc,leg,jpg,rga,iep,vd1}（各视频硬件单元分配的节点号，0 表示无节点）；
#   capture.target（电脑侧采集设备所接的显示目标号，无信号或低相关时为 'none'）；
#   run.token（本次运行唯一令牌，供 host-run / host-agent 参数 {run.token} 引用）。
#
# 来源（From）：'<步骤名>' 是该步骤的程序输出，'<步骤名>:klog' 是该步骤期间的 GPU 内核日志，'<步骤名>:<驱动流>'
#   （hdmirx、hdmirxaud、usbc、idd、d3d12umd、d3d10umd）是经 board-agent.ps1 drvlogs 采集的对应驱动日志流
#   （落盘为 <实例>-<驱动流>.txt），'<步骤名>-umd12' 为旧式用户态驱动日志。开关组首重启的内核日志可由同组内
#   任意切片以 'restart.on:klog'（需有 Restart = 'gpu-device' 开关，落盘为 restart-on-klog.txt 并复制到组内各片证据目录）或
#   'reboot.on:klog'（需有 Restart = 'reboot' 开关，落盘为 reboot-on-klog.txt）引用，-Run 与 -Replay 均可直接判读。
#   PerArch 的步骤按事实
#   probe.arches 展开，实例名为 '<步骤名>-<架构>'；判据写 From = '<步骤名>-{arch}'、ForEach = 'arch'。
#   步骤写了 Arches 时，展开与引用这一步的判据（From 里写 '<步骤名>-{arch}' 的判据与 Extract、{#名字} 计数）都只取
#   它与 probe.arches 的交集：没有运行的架构不判 INVALID。交集为空时这一步与依赖它的每个判据各出一行 SKIP，原文写
#   "step <步骤名> runs on <Arches>, the package has probe architectures <事实 probe.arches>"，判据那一行的编号里
#   的 {arch} 写成 none。
# 占位符：Pattern、Id、Count、From 里的 {名字} 换成当前项的变量；写进 Pattern 时按正则转义。ForEach 只支持一层：
#   'arch'（事实 probe.arches 的每一项，变量 arch），或一个 Extract 的名字（变量是该 Extract 的命名组）。
#   {#名字} 是名为“名字”的 Extract 的项数；当前项有变量 arch 或 iter 时只数同一架构/同一次的项。例：Count = '{#adapter}'。
#   变量只有这几种来源：Extract 的名字与它的命名组、{#名字}、Capture 的 Name、{arch}，以及指向重复步骤的判据或
#   按次取的 Extract 上的 {iter}。引用别的名字读入即报错
#   （写到上板才发现名字写错，代价是一整批）。算式里的 {fact:<名>} 与 {reg:…} 不算占位符，由算式自己取。
#   带点的名字（{<步骤名>.ms}）只能用在算式与步骤参数里，Pattern 的 {名字} 只认小写字母、数字与 '_'。
#
# 模板：Module 写成 '{{doc}}' 的文件是 tools\gwlib\newdoc.py 用的模板（docs\project\templates\board-checks.psd1），
#   切片名可以写成 {{键}}。照常读入与核对，IsTemplate 为真；运行器不把它排进任何计划。
#
# 四种判定结果，另有不计入结果的 INFO 行：
#   PASS     判据成立
#   FAIL     判据不成立，来源本身有效
#   SKIP     所需条件不满足，没有运行；原文写明所需条件
#   INVALID  取证手段失效，判不出：来源文件不存在、为空，或内核日志的首行不是取日志工具写的头；或步骤引用的程序/脚本在
#            板上找不到（is not recognized、CommandNotFoundException、exit=64 等），此时引用该步及其 :klog/-umd12 的
#            判据、Extract 与 Capture 一律判 INVALID 并带结构化原因 {obj=<程序> field=program want=present got=missing rc=<码>}，
#            绝不误判 FAIL，也不允许 absent 借空/短日志放假 PASS。
#   来源无效时 match、absent 与 probe-result 都判 INVALID。absent 在无效的来源上不得判 PASS：无效的日志里当然找不到错误行。
#
# 包的部分与档位（Parts、Package）：在运行步骤之前按板上的实装包核对（Test-BoardSlicePackage），不符时出一行
#   '<前缀>.parts' 或 '<前缀>.package' 的 INVALID，切片 skipped 为真，不判 FAIL，也不出 SKIP 行：缺部分、档位不对是
#   出包或排批错了，测不到不等于驱动坏，也不能像 SKIP 那样被当作"本来就不适用"而放过。包带了哪些部分取板上实装包目录
#   里 build-info.txt 的 profile 一行（事实 package.parts）；装的是哪一档取事实 package.version 的第一段对档位表的
#   DdiLevel，对不上任何一档时为 unknown。没有 Parts 也没有 Package 的切片不受影响。
#
# 分组（Group-BoardSlices）：开关相同（各项的 Scope、Name、Value、Restart 全部相同，不计次序）的切片归为一组连续运行：
#   组首读原值、改开关并核对读回值（不符时该组的切片不运行，判 INVALID），需要时重启一次 GPU 设备（有 Restart = 'reboot'
#   的开关时整板重启一次）；组内切片之间不还原、不重启；组末还原并读回核对，再重启一次。没有开关的切片各自成组，按计划
#   的次序排在最前，在开发板原有的设置下运行；有开关的组排在后面，依次是不需要重启的、重启 GPU 设备的、整板重启的，
#   同类按开关的写法排序。下一组也要重启 GPU 设备或整板重启时本组末的 GPU 设备重启省去，由下一组改完开关之后的重启
#   代替；下一组没有重启成、或整次运行异常或中断退出时补做（见 board-exec.ps1）。
#   合用整板重启的切片（RebootShare 与包档位相同）：没有开关的几片合成一组（排在其中第一片的位置），有开关的在本组里
#   移到其中第一片的位置、排在一起。
#
# 切片的判定（Get-BoardSliceVerdict，写进上板汇总 summary.json）：归属该切片的结果行包括它的判据行、步骤与动作的行，
#   以及所在组的开关、重启与还原行。按下列次序取第一条成立的：
#   1. 有 FAIL：FAIL。
#   2. 整次运行的行（run.*）有 FAIL 或 INVALID：INVALID，这次运行里的通过不作数。run.events（运行中出现意外重启或
#      蓝屏事件）不在此列：蓝屏看门狗每组跑完核一次事件，新增的记成出事那几片的 FAIL <前缀>.bugcheck，其余切片照常判。
#      运行器带 -CommitFile 或 -StopFile 时，已在提交点定下的切片不再按这一条重判（board-run.ps1 文件头“切片的提交”）。
#   3. 有 INVALID：INVALID。
#   4. 判据行只有 SKIP、没有判出 PASS、FAIL 或 INVALID：SKIP，skipped 为真（没有在开发板上判过，例如条件或能力不适用）。
#   5. 有 PASS：PASS。
#   6. 其余（只有 INFO 或什么都没有）：INVALID。
#
# 约束：本文件的函数不运行任何程序，不连开发板；只读调用方给出的文件。结果行用英文。
#   唯一的例外是 Preflight 不过时写进汇总的那一句 '前提不满足：<判定项> <原文>'（与打印给维护者的说明同一句），
#   它是给人看的原因，不经过 ssh，也不被别的工具解析。

# 内核日志取回工具在首行写的头：通常是 KLOGR from <偏移> of <长度>；日志轮转过时是 KLOGR rotated: …；
# 轮转超过保留份数或身份读不出时是 KLOGR incomplete: …（仍含有效尾部日志行，判读层按 incomplete 诚实处置：
# 尾部已见真实故障/违禁行判 FAIL，未见故障时对全量否定类判据判 INVALID 绝不放假 PASS，不误报“不是内核日志”）。
# 首行不是这三种形状时，文件的内容是取日志工具自己的报错，不是内核日志。
$script:BoardKlogHead = [regex]'^KLOGR (from \d+ of \d+|rotated: )'
$script:BoardKlogIncompleteHead = [regex]'^KLOGR incomplete:\s*(.*)$'
$script:BoardAnsi = [regex]'\x1b\[[0-9;]*m'
$script:BoardVisible = @('none', 'static', 'slow', 'fast')
# Attended 与 Screen 一句话的长度上限：够写完整的操作与画面，又不至于长到读不完。
$script:BoardNoteMax = 200
# 数据文件的 Make（生成它的命令）的长度上限：两条串起来的命令也写得下，又能在一行结果里读完。
$script:BoardMakeMax = 400
$script:BoardPlaceholder = [regex]'\{(#?[a-z][a-z0-9_]*)\}'
$script:BoardSessions = @('service', 'console')
$script:BoardKlogError = [regex]'^\[\s*[0-9.]+\]\s+E\s'
$script:BoardKinds = @('match', 'absent', 'info', 'klog-clean', 'probe-result', 'json-result', 'value', 'latency', 'each', 'errors', 'order', 'all', 'any')
$script:BoardNestedKinds = @('match', 'absent', 'info', 'order', 'all', 'any')
$script:BoardActions = @('run', 'restart-gpu', 'disable-enable', 'pnp-check', 'reboot', 'verifier-oneboot', 'linkr-snap', 'window', 'join', 'host-run', 'host-agent')
$script:BoardDumpActions = @('run', 'snapshot', 'drvlogs', 'default')
$script:BoardDrvLogStreams = @('gpu', 'hdmirx', 'hdmirxaud', 'usbc', 'idd', 'd3d12umd', 'd3d10umd', 'all')
# 非 GPU 内核日志的额外驱动日志流：From 写 '<步骤>:<流>'，落盘为 <实例>-<流>.txt，由 board-agent.ps1 drvlogs 采集。
$script:BoardExtraLogStreams = @('hdmirx', 'hdmirxaud', 'usbc', 'idd', 'd3d12umd', 'd3d10umd')
# window 步骤可采集的日志流：缺省 'klog'（GPU 内核日志），也可指定上述驱动日志流。
$script:BoardWindowStreams = @('klog', 'hdmirx', 'hdmirxaud', 'usbc', 'idd', 'd3d12umd', 'd3d10umd')
# G8：linkr-snap 的 Judge.Mode 六种判法与探针 SCREEN 声明行。
$script:BoardJudgeModes = @('signal', 'solid', 'regions', 'scene', 'card', 'match')
$script:BoardScreenHead = [regex]'^SCREEN\s+(?<rest>.+)$'
$script:BoardLinkrPixScript = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\board\linkr-pix.py'))
# G7：host-run / host-agent 白名单登记表与拒收行。
$script:BoardHostProgramName = [regex]'^[A-Za-z0-9][A-Za-z0-9._-]*$'
$script:BoardHostRejectHead = [regex]'^HOST-REJECT\s+(?<rest>.+)$'
$script:BoardHostRegistryPath = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\host\registry.psd1'))
$script:BoardHostBuiltinVars = @('run.token', 'evidence', 'run.evidence', 'root')
# 这几个动作缺省取该步期间的内核日志：它们改变设备或整板的状态，日志是判断它们做成与否的依据。
$script:BoardKlogActions = @('restart-gpu', 'disable-enable', 'reboot', 'verifier-oneboot')
$script:BoardName = [regex]'^[a-z][a-z0-9-]*$'
# 步骤的 Arches 能写的架构：事实 probe.arches 的取值也只有这三个。
$script:BoardArches = @('arm64', 'x64', 'x86')
# 档位名里表示"两种包上都能运行"的一个值，与 tools\build.ps1 的档位表的档位名并列。
$script:BoardAnyPackage = 'any'
# 部分名与档位名各只有一份来源：tools\build.ps1 的 $ProfileParts 与 $PackageVariants。读入判据文件时从那份脚本的
# 语法树取出（同 tools\test\test-components.ps1 的取法），不在这里另抄一份；取不出时报错，不静默放过。
# 路径是判据库所在仓库的 tools\build.ps1：判据文件与它同一个仓库。
$script:BoardBuildScript = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\build.ps1'))
$script:BoardTables = $null
$script:BoardTemplateKey = [regex]'^\{\{[a-z_]+\}\}$'
$script:BoardSwitchName = [regex]'^[A-Za-z0-9_.-]+$'
# 开关 Value 的范围：REG_DWORD 的 32 位，负数取其补码。
$script:BoardDwordMin = -2147483648L
$script:BoardDwordMax = 4294967295L
$script:BoardV1Slice = 'all'
# 探针末行的契约。exit 之后可以有说明（例如 device="…"），所以只要求计数之后是空白或行尾。exit 取到下一个空白为止
# 的原文，由 Test-BoardProbeResult 核对是十进制整数：只取数字时 exit=0xC0000005 会整段不算 exit，而按缺 exit 通过。
# skip 可以不写，也可以在 exit 之前或之后（probe_result.h 写在 exit 之前，d3d12probe 写在之后或不写），两处同名一组。
$script:BoardResultHead = [regex]'^RESULT(\s|$)'
$script:BoardResultJsonHead = [regex]'^RESULT-JSON(\s|$)'
$script:BoardResultCounts = [regex]'^RESULT pass=(?<pass>\d+) fail=(?<fail>\d+)(?: skip=(?<skip>\d+))?(?: exit=(?<exit>\S*))?(?: skip=(?<skip>\d+))?(?=\s|$)'
# RESULT 行的分词：以空白分隔，引号内的空白不分隔，reason="child exit=0" 是一个词；没有配对的引号延到行尾。
# 写法同 probe_result.h 的说明字段，也同 compat 探针的 icd="pass=2 fail=0 exit=0"。
$script:BoardResultWord = [regex]'(?:"[^"]*(?:"|$)|[^\s"])+'
# 计数字段：<名>=<十进制数>，例如 pass=28、partial=1、items=1。exit 另认，不算计数。
$script:BoardResultCount = [regex]'^[A-Za-z_][A-Za-z0-9_]*=[0-9]+$'
# 步骤脚本最后写的进程退出码（board-exec.ps1 的 New-BoardStepScript）。控制台会话的输出在它之后另有 BG-END 一行。
$script:BoardStepExit = [regex]'^exit=(?<code>-?\d+)$'
# 结构化错误行契约（Kind = 'errors' 与 probe-result FAIL 附带同源前 2 条 ERR）：
#   程序输出：ERR / ENV / SKIP <源> case=… obj=… field=… want=… got=… [rc=…] [basis=…] [ctx="…"] [dump=…]
#   驱动日志：内核日志（[秒.微秒] E|W …）或用户态驱动日志（HH:MM:SS.mmm t<tid> E|W … / E|W <模块>: …）句末带 {obj=…} 尾部
$script:BoardErrProgHead = [regex]'^(?<kind>ERR|ENV|SKIP)\s+(?<src>[A-Za-z0-9._-]+)\s+(?<rest>.+)$'
$script:BoardErrDrvKlog = [regex]'^\[\s*[0-9.]+\]\s+(?<lvl>[EW])\s+(?<msg>.*)$'
$script:BoardErrDrvUmd = [regex]'^\d\d:\d\d:\d\d\.\d+\s+t\d+\s+(?<lvl>[EW])\s+(?<msg>.*)$'
$script:BoardErrDrvBare = [regex]'^(?<lvl>[EW])\s+(?<mod>[A-Za-z0-9_.-]+):\s*(?<msg>.*)$'
$script:BoardErrDumpBegin = [regex]'^DUMP\s+\S+.*\sbegin$'
$script:BoardErrDumpEnd = [regex]'^DUMP\s+\S+.*\send(?:\s|$)'
$script:BoardErrAllowKeys = @('Pattern', 'Case', 'Obj', 'Field', 'Want', 'Got', 'Rc', 'Source', 'Why')
$script:BoardErrAllowMatchers = @('Pattern', 'Case', 'Obj', 'Field', 'Want', 'Got', 'Rc')
# 失败摘录优先匹配的结构化行：G3 程序的 ERR/ENV 行，以及内核/驱动日志中带 {obj= 的 E 级行。
$script:BoardExcerptErrEnv = [regex]'^(?:ERR|ENV)\s+'
$script:BoardExcerptStructE = [regex]'(?:^\[\s*[0-9.]+\]\s+E\s|^\d\d:\d\d:\d\d\.\d+\s+t\d+\s+E\s|^E\s+[A-Za-z0-9_.-]+:).*\{obj='
# Capture 的变量名，以及判据里 {名字} 的写法：小写字母开头，其后小写字母、数字与 '_'（与 BoardPlaceholder 同一口径）。
$script:BoardVarName = [regex]'^[a-z][a-z0-9_]*$'
# 事实名 reg:<Scope>\<值名>：开批时由运行器读注册表值（board-exec.ps1 的 Get-BoardRegistryFact）。
$script:BoardRegFact = [regex]'^reg:(Parameters|ClassKey)\\([A-Za-z0-9_.-]+)$'
# 切片缺省时长预算（秒）。超了记一行 INFO <切片>.budget（OVER-BUDGET），只记不判。
$script:BoardSecondsDefault = 60
# 内核日志与驱动日志行首的时间戳：[ 秒.微秒] 或 [YYYY-MM-DD ]HH:MM:SS.fff。latency、each 与 order 均可按同类时钟算用时/先后。
$script:BoardKlogStamp = [regex]'^\[\s*(?<s>\d+)\.(?<f>\d+)\]'
$script:BoardHmsStamp = [regex]'^(?<h>\d\d):(?<m>\d\d):(?<s>\d\d)\.(?<f>\d+)'
$script:BoardIsoHmsStamp = [regex]'^(?:\d{4}-\d\d-\d\d[ T])?(?<h>\d\d):(?<m>\d\d):(?<s>\d\d)\.(?<f>\d+)'
# 找不到程序或脚本的检测正则（Test-BoardMissingProgram）：只认系统/壳明确报出的找不到命令/脚本/文件与 pwsh exit=64。
$script:BoardMissTerm = [regex]"(?:The term\s+|术语\s+)?'(?<prog>[^']+)'\s+(?:is not recognized as (?:the|a) name of (?:a cmdlet|a script file)|不会被识别为|\?+\s+cmdlet)"
$script:BoardMissScriptArg = [regex]"The argument '(?<prog>[^']+)' is not recognized as the name of a script file"
$script:BoardMissCmd = [regex]"'(?<prog>[^']+)' is not recognized as an internal or external command"
$script:BoardMissNotFoundEx = [regex]'\bCommandNotFoundException\b'
$script:BoardMissWin32File = [regex]'This command cannot be run due to the error:\s*The system cannot find the file specified'
$script:BoardMissPwshUsage = [regex]'pwsh\[\.exe\]\s+\[-Login\]'
$script:BoardMissQuotedPath = [regex]"'(?<prog>[^']+\.(?:ps1|exe|cmd|bat))'"
$script:BoardRegTableHead = [regex]'^\|\s*名称\s*\|.*\|\s*缺省值\s*\|'
$script:BoardRegDefNum = [regex]'^(-?(?:0[xX][0-9a-fA-F]+|\d+))(?=$|[^0-9a-fA-FxX])'
# 预检不过时，汇总里每个切片的原因前缀（纯英文，判定项与原文接在后面，避免控制台乱码）。
$script:BoardPreflightReason = 'unmet premise: '
# 合用整板重启的开机记录 <重启的步骤>-boot.txt（切片键 RebootShare）：首行是执行层写的头，其后两行是
# tools\board\reboot-wait.sh 的原文：reboot 一步的 "previous boot $(ft_hms …); reboot issued at $(ft_hms …)" 与 wait 一步的
# "WINDOWS UP: boot $hms (waited ${el}s); session 1 logged in"（该脚本 reboot、wait 两段的 echo）。时刻是 HH:MM:SS。
$script:BoardRebootHead = [regex]'^REBOOT-SHARE share=(?<share>\S+) slices=(?<slices>\S+) pre=(?<pre>\S+)$'
$script:BoardBootBefore = [regex]'^previous boot (?<boot>\d\d:\d\d:\d\d); reboot issued at (?<issued>\d\d:\d\d:\d\d)$'
$script:BoardBootAfter = [regex]'^WINDOWS UP: boot (?<boot>\d\d:\d\d:\d\d) '
. (Join-Path $PSScriptRoot '..\..\lib\kernel-faults.ps1')

function Format-BoardClip([string]$Text, [int]$Max = 200) {
  if ($Text.Length -le $Max) { return $Text }
  $Text.Substring(0, $Max) + '...'
}

# 从正则里提取字面前缀（至少 6 个字符；不够时取第一个冒号前的模块/标签前缀）。
# 用于 match 与 Extract 找不到行时在来源里找最接近的 3 行，直接带出实际输出与期望的差异。
function Get-BoardPatternPrefix([string]$Pattern) {
  if (-not $Pattern) { return '' }
  $s = $Pattern
  if ($s -match '^\(\?[imsxne-]+\)') { $s = $s.Substring($Matches[0].Length) }
  while ($s.Length -gt 0) {
    if ($s.StartsWith('(?:', [StringComparison]::Ordinal)) { $s = $s.Substring(3) }
    elseif ($s -cmatch '^\(\?<[A-Za-z_][A-Za-z0-9_]*>') { $s = $s.Substring($Matches[0].Length) }
    elseif ($s -cmatch '^(?:\\s[*+?]?| [*+?]|\\[AbB])') { $s = $s.Substring($Matches[0].Length) }
    elseif ($s[0] -eq '^' -or $s[0] -eq ' ') { $s = $s.Substring(1) }
    elseif ($s[0] -eq '(' -and -not $s.StartsWith('(?', [StringComparison]::Ordinal)) { $s = $s.Substring(1) }
    else { break }
  }
  $sb = [Text.StringBuilder]::new()
  $i = 0
  $n = $s.Length
  $hitMeta = $false
  $meta = '.+*?[](){}|$^'
  while ($i -lt $n) {
    $ch = $s[$i]
    $tok = ''
    $endI = $i
    if ($ch -eq '\') {
      if ($i + 1 -ge $n) { break }
      $nxt = $s[$i + 1]
      if ([char]::IsLetterOrDigit($nxt)) {
        $rest = $s.Substring($i)
        if ($rest -notmatch '^(?:\\[bzZ]|\$)+$') { $hitMeta = $true }
        break
      }
      $tok = [string]$nxt
      $endI = $i + 2
    } elseif ($meta.IndexOf($ch) -ge 0) {
      $rest = $s.Substring($i)
      if ($rest -notmatch '^(?:\\[bzZ]|\$)+$') { $hitMeta = $true }
      break
    } else {
      $tok = [string]$ch
      $endI = $i + 1
    }
    if ($endI -lt $n -and ('?*+{'.IndexOf($s[$endI]) -ge 0)) {
      $hitMeta = $true
      break
    }
    $null = $sb.Append($tok)
    $i = $endI
  }
  $raw = $sb.ToString().Trim()
  # 字面前缀内含冒号分隔（冒号后为空白或行尾，避开 [7:0] 一类位域）：取首个不少于 6 个字符的标签前缀（如 'link info:'）
  foreach ($m in [regex]::Matches($raw, ':(?=\s|$)')) {
    $cand = $raw.Substring(0, $m.Index + 1).Trim()
    if ($cand.Length -ge 6) { return $cand }
  }
  if ($raw.Length -ge 6) {
    # 整条正则无中间元字符且含空格时，去掉末尾期望值词元（仍须 >= 6），使同前缀的实际行能被带出
    if (-not $hitMeta) {
      $sp = $raw.LastIndexOf(' ')
      if ($sp -ge 6) {
        $shorter = $raw.Substring(0, $sp).Trim()
        # 避免把成对括号里的说明（如 "(step up)"）截成未闭合的 "(step"
        $lp = $shorter.LastIndexOf('(')
        if ($lp -ge 6 -and $lp -gt $shorter.LastIndexOf(')')) {
          $shorter = $shorter.Substring(0, $lp).Trim()
        }
        if ($shorter.Length -ge 6) { return $shorter }
      }
    }
    return $raw
  }
  # 字面前缀不足 6 个字符：退回正则里第一个冒号前的模块/标签前缀（跳过负向先行断言）
  $scan = [regex]::Replace($s, '\(\?![^)]*\)', '')
  $unesc = [regex]::Replace($scan, '\\([^A-Za-z0-9])', '$1')
  $cm = [regex]::Match($unesc, '(?<tag>[A-Za-z0-9_.-]{2,}:)(?=\s|$)')
  if ($cm.Success) { return $cm.Groups['tag'].Value }
  $raw
}

# match 与 Extract 找不到行时追加的诊断尾：有包含前缀的行时列出最接近的前 3 行，否则说明已读行数与末行。
function Format-BoardMissingTail {
  param(
    [string]$Pattern = '',
    [AllowNull()][AllowEmptyCollection()][string[]]$Lines = @()
  )
  $prefix = Get-BoardPatternPrefix $Pattern
  $total = if ($null -eq $Lines) { 0 } else { $Lines.Count }
  $last = ''
  for ($i = $total - 1; $i -ge 0; $i--) {
    $t = "$($Lines[$i])".Trim()
    if ($t.Length -gt 0) { $last = $t; break }
  }
  if (-not $prefix) {
    if ($total -eq 0) { return '; 0 lines read' }
    return "; $total lines read, last: $(Format-BoardClip $last)"
  }
  $k = 0
  $top = [Collections.Generic.List[string]]::new()
  for ($i = 0; $i -lt $total; $i++) {
    $lineText = "$($Lines[$i])"
    if ($lineText.IndexOf($prefix, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
      $k++
      if ($top.Count -lt 3) { $top.Add((Format-BoardClip $lineText.Trim())) }
    }
  }
  if ($k -gt 0) {
    return "; closest ($k of $total lines contain '$prefix'): $($top -join ' | ')"
  }
  if ($total -eq 0) { return "; no line contains '$prefix'; 0 lines read" }
  return "; no line contains '$prefix'; $total lines read, last: $(Format-BoardClip $last)"
}

# 从 PowerShell 脚本的语法树取一条赋值语句的右侧原文（表一类的常量），不复制内容。$Name 不带 $。
# 找不到或找到多条时抛出异常，写出文件与变量名。
function Get-BoardAssignmentText([string]$Path, [string]$Name) {
  $tk = $null; $er = $null
  $ast = [Management.Automation.Language.Parser]::ParseFile($Path, [ref]$tk, [ref]$er)
  if ($er.Count) { throw "board-checks: $Path has $($er.Count) parse error(s): $($er[0].Message)" }
  # 名字按大小写核对：tools\build.ps1 里另有 $profileParts 一类同名不同大小写的变量，不按它们的值取表。
  $a = @($ast.FindAll({ param($nd) $nd -is [Management.Automation.Language.AssignmentStatementAst] -and $nd.Left.Extent.Text -ceq ('$' + $Name) }, $true))
  if ($a.Count -ne 1) { throw "board-checks: $Path assigns `$$Name $($a.Count) time(s), want exactly 1 (the part names and the package variants are read from it)" }
  $a[0].Right.Extent.Text
}

# 判据文件能写的部分名与档位名：tools\build.ps1 的 $ProfileParts 与 $PackageVariants。返回 Parts（部分名）与
# Variants（每项 Name、DdiLevel）。第一次用时从语法树取出并记下，其后直接用；-BuildScript 另给一份脚本时每次重取。
function Get-BoardPackageTables([string]$BuildScript = '') {
  if (-not $BuildScript -and $null -ne $script:BoardTables) { return $script:BoardTables }
  $path = if ($BuildScript) { $BuildScript } else { $script:BoardBuildScript }
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
    throw "board-checks: the package tables are read from $path, which does not exist (the part names in Parts and the names in Package come from there)"
  }
  $parts = @(Invoke-Expression (Get-BoardAssignmentText $path 'ProfileParts') | ForEach-Object { "$($_.Name)" })
  if (-not $parts.Count) { throw "board-checks: $path has no `$ProfileParts entry (the part names a criteria file may write in Parts)" }
  # $PackageVariants 的 base 档取 $DdiLevelDefault（与 -DdiLevel 的缺省值是同一个变量）：先给它赋值再取出表。
  Set-Variable -Name DdiLevelDefault -Value (Invoke-Expression (Get-BoardAssignmentText $path 'DdiLevelDefault')) -Scope Local
  $variants = @(Invoke-Expression (Get-BoardAssignmentText $path 'PackageVariants') |
      ForEach-Object { [pscustomobject]@{ Name = "$($_.Name)"; DdiLevel = "$($_.DdiLevel)" } })
  if (-not $variants.Count) { throw "board-checks: $path has no `$PackageVariants entry (the names a criteria file may write in Package)" }
  $t = [pscustomobject]@{ Parts = $parts; Variants = $variants }
  if (-not $BuildScript) { $script:BoardTables = $t }
  $t
}

# 核对 Parts 键：非空的字符串列表，每项是部分表里的名字。写错时抛出异常，写出文件、切片、键与可用的名字。
function Test-BoardPartsKey([string]$Path, [string]$Where, [hashtable]$Body) {
  if (-not $Body.ContainsKey('Parts')) { return }
  $known = @((Get-BoardPackageTables).Parts)
  $v = $Body['Parts']
  if ($v -is [string]) { $list = @($v) } elseif ($v -is [array]) { $list = @($v) } else { $list = @() }
  if (-not $list.Count) {
    throw "board-checks: $Path ${Where}has 'Parts' = '$v', want a list of part names such as @('opencl') (parts: $($known -join ', '))"
  }
  foreach ($x in $list) {
    if ($known -cnotcontains "$x") {
      throw "board-checks: $Path ${Where}has Parts entry '$x', want one of $($known -join ', ')"
    }
  }
}

# 核对 Package 键：档位表里的名字或 any。写错时抛出异常，写出文件、切片、键与可用的名字。
function Test-BoardPackageKey([string]$Path, [string]$Where, [hashtable]$Body) {
  if (-not $Body.ContainsKey('Package')) { return }
  $ok = @(@((Get-BoardPackageTables).Variants | ForEach-Object Name) + $script:BoardAnyPackage)
  $v = $Body['Package']
  if ($v -isnot [string]) {
    $type = if ($null -eq $v) { 'null' } else { $v.GetType().Name }
    throw "board-checks: $Path ${Where}has 'Package' = '$v' ($type), want one of $($ok -join ', ')"
  }
  if ($ok -cnotcontains $v) {
    throw "board-checks: $Path ${Where}has Package '$v', want one of $($ok -join ', ')"
  }
}

# 读一个来源文件。返回 State（ok、missing、empty、stale）、Why（英文原因）与 Lines（去掉颜色转义与回车的各行）。
function Read-BoardSource {
  param([Parameter(Mandatory)][string]$Path, [ValidateSet('out', 'klog')][string]$Kind = 'out')
  $name = Split-Path $Path -Leaf
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    return [pscustomobject]@{ State = 'missing'; Why = "$name does not exist"; Lines = @() }
  }
  $bytes = ([IO.FileInfo]::new($Path)).Length
  $lines = @([IO.File]::ReadAllLines($Path) | ForEach-Object { $script:BoardAnsi.Replace($_, '').TrimEnd("`r") })
  $first = @($lines | Where-Object { $_.Trim() }) | Select-Object -First 1
  if (-not $first) {
    return [pscustomobject]@{ State = 'empty'; Why = "$name is empty ($bytes bytes)"; Lines = @() }
  }
  if ($Kind -eq 'klog' -and -not $script:BoardKlogHead.IsMatch($first)) {
    if ($script:BoardKlogIncompleteHead.IsMatch($first)) {
      $why = "$name is incomplete ($bytes bytes; $(Format-BoardClip $first 160))"
      return [pscustomobject]@{ State = 'incomplete'; Why = $why; Lines = $lines }
    }
    $why = "$name is not a kernel log ($bytes bytes, first line: $(Format-BoardClip $first 70))"
    return [pscustomobject]@{ State = 'stale'; Why = $why; Lines = @() }
  }
  [pscustomobject]@{ State = 'ok'; Why = ''; Lines = $lines }
}

# 拆分来源 From：'<步骤>:klog' -> Kind='klog'；'<步骤>:<驱动流>'（hdmirx/hdmirxaud/usbc/idd/d3d12umd/d3d10umd）->
# Kind='out' 且 IsExtra=$true（按 '<步骤>:<流>' 交给 $Resolve，由 Get-BoardEvidenceLeaf 映射为 <步骤>-<流>.txt）；其余为普通输出。
function Split-BoardFrom([string]$From) {
  if ($From.EndsWith(':klog')) {
    return [pscustomobject]@{ Inst = $From.Substring(0, $From.Length - 5); Kind = 'klog'; Stream = 'klog'; Suffix = ':klog'; IsExtra = $false }
  }
  $colon = $From.LastIndexOf(':')
  if ($colon -gt 0) {
    $st = $From.Substring($colon + 1)
    if ($script:BoardExtraLogStreams -ccontains $st) {
      return [pscustomobject]@{ Inst = $From.Substring(0, $colon); Kind = 'out'; Stream = $st; Suffix = ":$st"; IsExtra = $true }
    }
  }
  [pscustomobject]@{ Inst = $From; Kind = 'out'; Stream = ''; Suffix = ''; IsExtra = $false }
}

# 证据文件名：开关组首重启内核日志 restart.on:klog / reboot.on:klog 对应 restart-on-klog.txt / reboot-on-klog.txt，
# 额外驱动日志流 <实例>:<流> 对应 <实例>-<流>.txt，其余沿用 <实例>-klog.txt 或 <实例>.txt。-Run 与 -Replay 共用。
function Get-BoardEvidenceLeaf([string]$Inst, [string]$Kind = 'out') {
  if ($Kind -ceq 'klog') {
    if ($Inst -ceq 'restart.on') { return 'restart-on-klog.txt' }
    if ($Inst -ceq 'reboot.on') { return 'reboot-on-klog.txt' }
    return "$Inst-klog.txt"
  }
  $colon = $Inst.LastIndexOf(':')
  if ($colon -gt 0) {
    $st = $Inst.Substring($colon + 1)
    if ($script:BoardExtraLogStreams -ccontains $st) {
      return "$($Inst.Substring(0, $colon))-$st.txt"
    }
  }
  "$Inst.txt"
}

# window 步骤声明采集的日志流列表：未写时缺省 @('klog')。
function Get-BoardWindowStreams([hashtable]$Step) {
  if ($null -eq $Step) { return @('klog') }
  if ($Step.ContainsKey('Streams') -and $null -ne $Step['Streams']) {
    return @($Step['Streams'] | ForEach-Object { "$_" })
  }
  if ($Step.ContainsKey('Stream') -and "$($Step['Stream'])") {
    return @("$($Step['Stream'])")
  }
  @('klog')
}

# 切片（Checks / Extract / SkipWhen / 单项 SkipWhen）是否引用了开关组首重启的内核日志（restart.on:klog 或 reboot.on:klog）。
# Mode 为空时两者都查；给 'gpu-device' 时只查 restart.on:klog；给 'reboot' 时只查 reboot.on:klog。
function Test-BoardSliceRefsGroupRestartKlog([hashtable]$Spec, [string]$Mode = '') {
  $wantRestart = (-not $Mode) -or ($Mode -ceq 'gpu-device')
  $wantReboot = (-not $Mode) -or ($Mode -ceq 'reboot')
  $froms = [Collections.Generic.List[string]]::new()
  foreach ($c in @($Spec['Checks'])) {
    if ($c -isnot [hashtable]) { continue }
    if ($c.ContainsKey('From')) { $froms.Add("$($c['From'])") }
    if ($c['SkipWhen'] -is [hashtable] -and $c['SkipWhen'].ContainsKey('From')) { $froms.Add("$($c['SkipWhen']['From'])") }
  }
  foreach ($e in @($Spec['Extract'])) {
    if ($e -isnot [hashtable]) { continue }
    if ($e.ContainsKey('From')) { $froms.Add("$($e['From'])") }
    if ($e['SkipWhen'] -is [hashtable] -and $e['SkipWhen'].ContainsKey('From')) { $froms.Add("$($e['SkipWhen']['From'])") }
  }
  foreach ($w in @($Spec['SkipWhen'])) {
    if ($w -is [hashtable] -and $w.ContainsKey('From')) { $froms.Add("$($w['From'])") }
  }
  foreach ($f in $froms) {
    if ($wantRestart -and $f -ceq 'restart.on:klog') { return $true }
    if ($wantReboot -and $f -ceq 'reboot.on:klog') { return $true }
  }
  $false
}

# 从文档里「名称 | 类型 | 缺省值」表取出注册表开关的整数缺省值（与 tools/doc-lint.py 的 registry_defaults_in 同口径）：
# 只收缺省值一格开头是整数（十进制或 0x 十六进制）的行。
function Get-BoardRegistryDefaultsFromText([string]$Text) {
  $out = @{}
  if (-not $Text) { return $out }
  $rows = $Text -split "`r?`n"
  for ($i = 0; $i -lt $rows.Count; $i++) {
    if (-not $script:BoardRegTableHead.IsMatch($rows[$i])) { continue }
    for ($j = $i + 1; $j -lt $rows.Count; $j++) {
      $row = $rows[$j]
      if (-not $row.StartsWith('|')) { break }
      $cells = @($row.Trim().Trim('|').Split('|') | ForEach-Object { $_.Trim() })
      if ($cells.Count -lt 3 -or -not $cells[0].Trim('` -:')) { continue }
      $name = $cells[0].Trim().Trim('`').Trim()
      $valCell = $cells[2].Trim().Trim('`').Trim()
      $m = $script:BoardRegDefNum.Match($valCell)
      if (-not $name -or -not $m.Success) { continue }
      $tok = $m.Groups[1].Value
      try {
        $num = if ($tok -match '^-?0[xX]') {
          $neg = $tok.StartsWith('-')
          $hex = $tok.TrimStart('-').Substring(2)
          $v = [Convert]::ToInt64($hex, 16)
          if ($neg) { -$v } else { $v }
        } else {
          [long]::Parse($tok, [Globalization.NumberStyles]::AllowLeadingSign, [Globalization.CultureInfo]::InvariantCulture)
        }
        $out[$name] = $num
      } catch { }
    }
  }
  $out
}

# 按判据文件所在仓库根（向上找 docs\kmd\diagnostics\registry\reference.md）与同目录 reference.md 取出注册表开关缺省值。
# 不存在参考文档时（如临时单测目录）返回空表，不跨到别处猜测。
function Get-BoardSwitchDefaults([string]$SpecFile = '') {
  $out = @{}
  if (-not $SpecFile) { return $out }
  $dir = try { Split-Path -Path ([IO.Path]::GetFullPath($SpecFile)) -Parent } catch { '' }
  if (-not $dir -or -not (Test-Path -LiteralPath $dir -PathType Container)) { return $out }
  $files = [Collections.Generic.List[string]]::new()
  $cur = $dir
  for ($d = 0; $d -lt 12; $d++) {
    $cand = Join-Path $cur 'docs\kmd\diagnostics\registry\reference.md'
    if (Test-Path -LiteralPath $cand -PathType Leaf) {
      $files.Add($cand)
      break
    }
    $parent = Split-Path -Path $cur -Parent
    if (-not $parent -or $parent -ceq $cur) { break }
    $cur = $parent
  }
  $localRef = Join-Path $dir 'reference.md'
  if ((Test-Path -LiteralPath $localRef -PathType Leaf) -and -not $files.Contains($localRef)) {
    $files.Add($localRef)
  }
  foreach ($f in $files) {
    try {
      $defs = Get-BoardRegistryDefaultsFromText ([IO.File]::ReadAllText($f))
      foreach ($k in $defs.Keys) { $out[$k] = $defs[$k] }
    } catch { }
  }
  $out
}

# 判断一个注册表开关的当前读数是否已等于目标值（含 absent 匹配显式 Default 或参考表中的已知驱动缺省值）。
function Test-BoardSwitchAtTarget {
  param([Parameter(Mandatory)][hashtable]$Switch, [Parameter(Mandatory)][string]$CurrentValue, [hashtable]$Defaults = @{})
  $want = '0x{0:x}' -f ([long]$Switch.Value -band 0xFFFFFFFFL)
  if ($CurrentValue -ceq $want) {
    return [pscustomobject]@{ AtTarget = $true; Want = $want; Why = "was $CurrentValue, matches target $want" }
  }
  if ($CurrentValue -ceq 'absent') {
    $hasDef = $false
    $defVal = 0L
    if ($Switch.ContainsKey('Default')) {
      $hasDef = $true
      $defVal = [long]$Switch['Default']
    } elseif ($Defaults -and $Defaults.ContainsKey("$($Switch.Name)")) {
      $hasDef = $true
      $defVal = [long]$Defaults["$($Switch.Name)"]
    }
    if ($hasDef) {
      $defHex = '0x{0:x}' -f ($defVal -band 0xFFFFFFFFL)
      if ($defHex -ceq $want) {
        return [pscustomobject]@{ AtTarget = $true; Want = $want; Why = "was absent, driver default $defHex matches target $want" }
      }
    }
  }
  [pscustomobject]@{ AtTarget = $false; Want = $want; Why = '' }
}

# 检测步骤输出是否表明程序或脚本在板上不存在（PowerShell / cmd / pwsh exit=64）。命中时返回带结构化原因的对象，
# 供判定层判 INVALID（不误判 FAIL，也不允许 absent 借空/短日志放假 PASS）；否则返回 $null。
function Test-BoardMissingProgram {
  param([AllowEmptyCollection()][string[]]$Lines = @(), [string]$StepName = '')
  if (-not @($Lines).Count) { return $null }
  $hasProbeRun = $false
  $hasExit64 = $false
  $hasPwshUsage = $false
  $quotedPath = ''
  $firstHit = ''
  $prog = ''
  $rc = ''
  $exitCode = ''
  # PowerShell 7 ConciseView 按空白折行写长路径（多行 '   | …'）：另拼一份去掉 '| ' 的续行供匹配。
  $scanLines = [Collections.Generic.List[string]]::new()
  $barBuf = [Collections.Generic.List[string]]::new()
  foreach ($raw in $Lines) {
    $l = "$raw"
    $scanLines.Add($l)
    if ($l -match '^\s*\|\s*(.+)$') {
      $barBuf.Add($Matches[1].Trim())
    } elseif ($barBuf.Count) {
      $scanLines.Add(($barBuf -join ' '))
      $barBuf.Clear()
    }
  }
  if ($barBuf.Count) { $scanLines.Add(($barBuf -join ' ')) }
  foreach ($raw in $scanLines) {
    $l = "$raw"
    if ($script:BoardResultHead.IsMatch($l) -or $script:BoardResultJsonHead.IsMatch($l) -or $l -cmatch '^TEST\s+\S+\s+(PASS|FAIL|SKIP)\b') {
      $hasProbeRun = $true
    }
    if ($script:BoardStepExit.IsMatch($l)) {
      $exitCode = $script:BoardStepExit.Match($l).Groups['code'].Value
      if ($exitCode -ceq '64') { $hasExit64 = $true }
      continue
    }
    if (-not $quotedPath -and $script:BoardMissQuotedPath.IsMatch($l)) {
      $quotedPath = $script:BoardMissQuotedPath.Match($l).Groups['prog'].Value
    }
    if ($script:BoardMissPwshUsage.IsMatch($l)) { $hasPwshUsage = $true }
    if (-not $firstHit) {
      $m = $script:BoardMissTerm.Match($l)
      # 旧步骤经 Windows 管道时，中文错误有按 936 读取 UTF-8 的记录。只用还原的副本核对原判据。
      if (-not $m.Success -and $l.Contains(' cmdlet') -and $l.Contains("'")) {
        $bytes = [Text.Encoding]::GetEncoding(936).GetBytes($l)
        $m = $script:BoardMissTerm.Match([Text.Encoding]::UTF8.GetString($bytes))
      }
      if ($m.Success) { $firstHit = $l; $prog = $m.Groups['prog'].Value; $rc = 'CommandNotFound'; continue }
      $m = $script:BoardMissScriptArg.Match($l)
      if ($m.Success) { $firstHit = $l; $prog = $m.Groups['prog'].Value; $rc = '64'; continue }
      $m = $script:BoardMissCmd.Match($l)
      if ($m.Success) { $firstHit = $l; $prog = $m.Groups['prog'].Value; $rc = 'CommandNotFound'; continue }
      if ($script:BoardMissNotFoundEx.IsMatch($l)) {
        $firstHit = $l
        if ($l -match "'([^']+)'") { $prog = $Matches[1] }
        $rc = 'CommandNotFound'
        continue
      }
      if ($script:BoardMissWin32File.IsMatch($l)) {
        $firstHit = $l; $rc = 'FileNotFound'; continue
      }
    }
  }
  if (-not $firstHit -and $hasExit64 -and -not $hasProbeRun) {
    $rc = '64'
    $prog = $quotedPath
    $cand = @($Lines | Where-Object { "$_" -and $_ -notmatch '^(BG-|STEP-|exit=)' } | Select-Object -First 1)
    $firstHit = if ($cand.Count) { "$($cand[0])" } elseif ($hasPwshUsage) { 'pwsh exited 64 (script file not found)' } else { 'exit=64' }
  }
  if ($firstHit -and $rc -ceq 'FileNotFound' -and $hasProbeRun) { return $null }
  if (-not $firstHit) { return $null }
  if (-not $prog -and $quotedPath) { $prog = $quotedPath }
  if ($exitCode -and ($rc -ceq 'CommandNotFound' -or -not $rc)) {
    if ($exitCode -ceq '64') { $rc = '64' }
  }
  $leaf = if ($prog) { Split-Path ($prog.Replace('/', '\')) -Leaf } else { '-' }
  if (-not $leaf) { $leaf = $prog }
  $objToken = if ($leaf -match '[\s"=]') { '"' + $leaf.Replace('"', '\"') + '"' } else { $leaf }
  $stepTag = if ($StepName) { " in step $StepName" } else { '' }
  $reason = "program or script not found$stepTag {obj=$objToken field=program want=present got=missing rc=$rc}: $(Format-BoardClip $firstHit 180)"
  [pscustomobject]@{ Missing = $true; Target = $leaf; FullTarget = $prog; Code = $rc; Line = $firstHit; Reason = $reason }
}

# ---- G7：电脑侧工具白名单登记表与拒收检测 ----

# 读取 tools\host\registry.psd1 核对电脑侧程序名是否在白名单内、路径是否严格落在 tools\host\ 或 tools\board\ 下且文件存在。
# 未登记、含路径分隔符/..、非后台登记或越界一律拒收，返回 Allowed = $false 与结构化 Reason（执行层落盘 HOST-REJECT 并判 INVALID）。
function Resolve-BoardHostProgram {
  param(
    [Parameter(Mandatory)][AllowEmptyString()][string]$Program,
    [string]$Root = '',
    [switch]$RequireAgent
  )
  $p = "$Program".Trim()
  $repoRoot = if ($Root) { [IO.Path]::GetFullPath($Root) } else { [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..')) }
  $regPath = Join-Path $repoRoot 'tools\host\registry.psd1'
  $rej = {
    param([string]$Field, [string]$Want, [string]$Got, [string]$Why)
    $objTok = if (-not $p) { '-' } elseif ($p -match '[\s"=]') { '"' + $p.Replace('"', '\"') + '"' } else { $p }
    [pscustomobject]@{
      Allowed = $false; Program = $p; Kind = ''; FullPath = ''; RelPath = ''; Agent = $false; StopArgs = @()
      Field = $Field; Want = $Want; Got = $Got
      Reason = "$Why {obj=$objTok field=$Field want=$Want got=$Got}"
    }
  }
  if (-not $p) { return (& $rej 'program' 'registered' 'empty' 'host program name is empty') }
  if ($p.Contains('/') -or $p.Contains('\') -or $p.Contains('..') -or $p.Contains(':') -or -not $script:BoardHostProgramName.IsMatch($p)) {
    return (& $rej 'program' 'bare-registered-name' 'path-or-illegal' "host program '$p' is rejected: only bare names registered in tools/host/registry.psd1 are allowed (no paths, drive letters or '..')")
  }
  if (-not (Test-Path -LiteralPath $regPath -PathType Leaf)) {
    return (& $rej 'registry' 'present' 'missing' "host program registry not found at $regPath")
  }
  $reg = try { Import-PowerShellDataFile -LiteralPath $regPath } catch {
    return (& $rej 'registry' 'valid-psd1' 'parse-error' "host program registry $regPath failed to load: $($_.Exception.Message)")
  }
  if ($reg -isnot [hashtable] -or -not $reg.ContainsKey('Programs') -or $reg['Programs'] -isnot [hashtable]) {
    return (& $rej 'registry' 'Programs-table' 'invalid' "host program registry $regPath lacks a Programs table")
  }
  if (-not $reg['Programs'].ContainsKey($p)) {
    $known = @($reg['Programs'].Keys | Sort-Object) -join ','
    return (& $rej 'program' 'registered' 'unregistered' "host program '$p' is not registered in tools/host/registry.psd1 (registered: $known)")
  }
  $ent = $reg['Programs'][$p]
  if ($ent -isnot [hashtable] -or -not $ent.ContainsKey('Path') -or -not $ent.ContainsKey('Kind')) {
    return (& $rej 'registry' 'Path-and-Kind' 'incomplete' "host registry entry '$p' lacks Path or Kind")
  }
  $kind = "$($ent['Kind'])"
  if (@('ps1', 'py', 'exe') -cnotcontains $kind) {
    return (& $rej 'kind' 'ps1|py|exe' $kind "host registry entry '$p' has unsupported Kind '$kind'")
  }
  $canAgent = [bool]($ent.ContainsKey('Agent') -and $ent['Agent'] -eq $true)
  if ($RequireAgent -and -not $canAgent) {
    return (& $rej 'agent' 'true' 'false' "host program '$p' is not registered for Action 'host-agent' (Agent = `$true required in tools/host/registry.psd1)")
  }
  $rel = "$($ent['Path'])".Replace('\', '/')
  if ($rel.Contains('..') -or [IO.Path]::IsPathRooted($rel)) {
    return (& $rej 'path' 'tools/host-or-board' 'out-of-bounds' "host registry entry '$p' has out-of-bounds Path '$rel'")
  }
  $full = [IO.Path]::GetFullPath((Join-Path $repoRoot ($rel.Replace('/', '\'))))
  $allowedDirs = @(
    ([IO.Path]::GetFullPath((Join-Path $repoRoot 'tools\host')) + [IO.Path]::DirectorySeparatorChar),
    ([IO.Path]::GetFullPath((Join-Path $repoRoot 'tools\board')) + [IO.Path]::DirectorySeparatorChar)
  )
  $inBounds = $false
  foreach ($ad in $allowedDirs) {
    if ($full.StartsWith($ad, [StringComparison]::OrdinalIgnoreCase)) { $inBounds = $true; break }
  }
  if (-not $inBounds) {
    return (& $rej 'path' 'tools/host-or-board' 'out-of-bounds' "host registry entry '$p' resolves to '$full', outside tools/host/ and tools/board/")
  }
  if (-not (Test-Path -LiteralPath $full -PathType Leaf)) {
    return (& $rej 'file' 'present' 'missing' "registered host program '$p' does not exist on this computer at $full")
  }
  $stopArgs = @(if ($ent.ContainsKey('StopArgs') -and $null -ne $ent['StopArgs']) { @($ent['StopArgs'] | ForEach-Object { "$_" }) })
  [pscustomobject]@{
    Allowed = $true; Program = $p; Kind = $kind; FullPath = $full; RelPath = $rel
    Agent = $canAgent; StopArgs = $stopArgs
    Field = ''; Want = ''; Got = ''; Reason = ''
  }
}

# 检测步骤输出是否表明电脑侧程序被白名单拒收（HOST-REJECT 行），供判定层污染该步、避免 absent 借短输出放假 PASS。
function Test-BoardHostRejected {
  param([AllowEmptyCollection()][string[]]$Lines = @(), [string]$StepName = '')
  if (-not @($Lines).Count) { return $null }
  foreach ($raw in $Lines) {
    $l = "$raw"
    $m = $script:BoardHostRejectHead.Match($l)
    if ($m.Success) {
      $stepTag = if ($StepName) { " in step $StepName" } else { '' }
      return [pscustomobject]@{ Rejected = $true; Line = $l; Reason = "host program rejected${stepTag}: $($m.Groups['rest'].Value)" }
    }
  }
  $null
}

# ---- G8：探针 SCREEN 行解析与 linkr-snap Judge 判读 ----

# 解析探针输出的 SCREEN 声明行：
#   SCREEN target=<n> rect=x0,y0,x1,y1 rgb=r,g,b tol=<n|n(basis)> [basis="..."] [name=...] [src=WxH] [mode=...]
function ConvertFrom-BoardScreenLines {
  param([AllowEmptyCollection()][string[]]$Lines = @())
  $out = [Collections.Generic.List[object]]::new()
  $idx = 0
  foreach ($raw in $Lines) {
    $l = "$raw".Trim()
    $m = $script:BoardScreenHead.Match($l)
    if (-not $m.Success) { continue }
    $p = ConvertFrom-BoardErrorFields -Text $m.Groups['rest'].Value
    if (-not $p.Ok) { continue }
    $f = $p.Fields
    $rect = if ($f.Contains('rect')) { "$($f['rect'])" } else { '' }
    $rgb = if ($f.Contains('rgb')) { "$($f['rgb'])" } else { '' }
    if ($rect -and $rect -notmatch '^-?\d+,-?\d+,-?\d+,-?\d+$') { continue }
    if ($rgb -and $rgb -notmatch '^\d+,\d+,\d+$') { continue }
    $tolVal = $null
    $tolBasis = ''
    if ($f.Contains('tol')) {
      $ts = "$($f['tol'])".Trim()
      if ($ts -match '^(\d+)(?:\((.+)\))?$') {
        $tolVal = [int]$Matches[1]
        if ($Matches[2]) { $tolBasis = $Matches[2].Trim() }
      }
    }
    $basis = if ($f.Contains('basis') -and "$($f['basis'])") { "$($f['basis'])" } else { $tolBasis }
    $name = if ($f.Contains('name') -and "$($f['name'])") { "$($f['name'])" } else { "r$idx" }
    $out.Add([pscustomobject]@{
      Name    = $name
      Target  = $(if ($f.Contains('target')) { "$($f['target'])" } else { '' })
      Rect    = $rect
      Rgb     = $rgb
      Tol     = $tolVal
      Basis   = $basis
      SrcSize = $(if ($f.Contains('src')) { "$($f['src'])" } else { '' })
      Mode    = $(if ($f.Contains('mode')) { "$($f['mode'])" } else { '' })
      Line    = $l
    })
    $idx++
  }
  $out.ToArray()
}

# 核对 linkr-snap 的 Judge 哈希表写法（规则见文件头与 docs\testing\board\criteria.md）。
function Test-BoardSnapJudgeKey {
  param([string]$Path, [string]$Where, [hashtable]$Step, [hashtable]$PriorSteps)
  $j = $Step['Judge']
  if ($j -isnot [hashtable]) {
    $type = if ($null -eq $j) { 'null' } else { $j.GetType().Name }
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has Judge = '$j' ($type), want @{ Mode = 'signal'|'solid'|'regions'|'scene'|'card'|'match'; ... }"
  }
  $allowed = @('Mode', 'Target', 'Rgb', 'Rect', 'Tol', 'MinShare', 'Regions', 'ScreenFrom', 'Expect', 'BgTol', 'BlockTol', 'SrcSize', 'PosTol', 'CenterRgb', 'Ref', 'Basis', 'DebugCrop')
  foreach ($k in $j.Keys) {
    if ($allowed -cnotcontains "$k") {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has unknown key '$k', want only $($allowed -join ', ')"
    }
  }
  if (-not $j.ContainsKey('Mode') -or $script:BoardJudgeModes -cnotcontains "$($j['Mode'])") {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has Mode '$($j['Mode'])', want one of $($script:BoardJudgeModes -join ', ')"
  }
  $mode = "$($j['Mode'])"
  if ($j.ContainsKey('ScreenFrom')) {
    $sf = $j['ScreenFrom']
    if ($sf -isnot [string] -or -not $sf.Trim()) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has invalid ScreenFrom '$sf', want the name of an earlier step"
    }
    if (-not $PriorSteps.ContainsKey($sf)) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has ScreenFrom '$sf', which is not an earlier step of this slice"
    }
  }
  if ($j.ContainsKey('Expect')) {
    if ($mode -cne 'scene') {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has Expect with Mode '$mode': Expect is only for Mode 'scene'"
    }
    if (@('app', 'desktop') -cnotcontains "$($j['Expect'])") {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has Expect '$($j['Expect'])', want 'app' or 'desktop'"
    }
  }
  foreach ($nk in 'Tol', 'BgTol', 'BlockTol') {
    if ($j.ContainsKey($nk) -and ($j[$nk] -is [bool] -or "$($j[$nk])" -notmatch '^\d+$')) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has $nk '$($j[$nk])', want a non-negative integer"
    }
  }
  if ($j.ContainsKey('MinShare')) {
    $ms = ConvertTo-BoardNumber "$($j['MinShare'])"
    if ($j['MinShare'] -is [bool] -or $null -eq $ms -or $ms -le 0 -or $ms -gt 100) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has MinShare '$($j['MinShare'])', want a number in (0, 100]"
    }
  }
  if ($j.ContainsKey('PosTol')) {
    $pt = ConvertTo-BoardNumber "$($j['PosTol'])"
    if ($j['PosTol'] -is [bool] -or $null -eq $pt -or $pt -le 0) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has PosTol '$($j['PosTol'])', want a positive number"
    }
  }
  if ($j.ContainsKey('DebugCrop') -and $j['DebugCrop'] -isnot [bool]) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has DebugCrop '$($j['DebugCrop'])', want `$true or `$false"
  }
  if ($j.ContainsKey('Regions')) {
    $regs = @($j['Regions'])
    if (-not $regs.Count) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge has an empty Regions list"
    }
    for ($ri = 0; $ri -lt $regs.Count; $ri++) {
      $rg = $regs[$ri]
      if ($rg -isnot [hashtable]) {
        throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge Regions[$ri] is not a hash table @{ Name; Rect; Rgb }"
      }
      foreach ($rk in 'Name', 'Rect', 'Rgb') {
        if (-not $rg.ContainsKey($rk) -or $rg[$rk] -isnot [string] -or -not $rg[$rk].Trim()) {
          throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge Regions[$ri] lacks non-empty string '$rk'"
        }
      }
      if ($rg.ContainsKey('Tol') -and ($rg['Tol'] -is [bool] -or "$($rg['Tol'])" -notmatch '^\d+$')) {
        throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge Regions[$ri] has Tol '$($rg['Tol'])', want a non-negative integer"
      }
    }
  }
  if ($mode -ceq 'regions' -and -not $j.ContainsKey('Regions') -and -not $j.ContainsKey('ScreenFrom')) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' Judge Mode 'regions' requires Regions or ScreenFrom"
  }
}

# 对一张采集截图执行 G8 Judge 判读（调 tools\board\linkr-pix.py judge，结合 SCREEN 声明行与事实 capture.target）。
# 返回 Verdict（PASS/FAIL/INVALID/SKIP/INFO）、Text（结果行原文）与 Lines（linkr-pix.py 的 STAT/ERR/ENV/JUDGE 原始行）。
function Invoke-BoardSnapJudge {
  param(
    [Parameter(Mandatory)][hashtable]$Judge,
    [Parameter(Mandatory)][string]$ImagePath,
    [string]$EvidenceDir = '',
    [string]$InstName = 'snap',
    [hashtable]$Facts = @{},
    [hashtable]$Vars = @{},
    [scriptblock]$ReadScreen = $null,
    [string]$DebugDir = '',
    [string]$LinkrPixScript = ''
  )
  $mode = "$($Judge['Mode'])"
  $expandVal = {
    param([string]$Raw)
    if (-not $Raw) { return '' }
    Expand-BoardText $Raw $Vars
  }

  $target = if ($Judge.ContainsKey('Target') -and $null -ne $Judge['Target'] -and "$($Judge['Target'])".Trim()) {
    & $expandVal "$($Judge['Target'])"
  } else { '' }
  $targetSource = if ($target) { 'Judge.Target' } else { '' }

  # 若显式指定 Target 且已知 capture.target 不一致，直接 SKIP（不必再读 SCREEN 或调像素脚本）。
  if ($target -and $Facts.ContainsKey('capture.target')) {
    $capT = "$($Facts['capture.target'])".Trim()
    if ($capT -cne $target) {
      $skipLine = "SKIP linkr-pix case=$mode obj=capture.target field=target want=$target got=$capT"
      return [pscustomobject]@{
        Verdict = 'SKIP'
        Text    = "capture.target is '$capT', tested target is '$target' (from $targetSource); capture judge skipped"
        Lines   = @($skipLine)
      }
    }
  }

  # 若声明 ScreenFrom，读取探针输出中的 SCREEN 行以获取目标号、区域、颜色、容差与分辨率。
  $screens = @()
  $screenFrom = if ($Judge.ContainsKey('ScreenFrom')) { "$($Judge['ScreenFrom'])" } else { '' }
  if ($screenFrom) {
    if ($null -eq $ReadScreen) {
      return [pscustomobject]@{
        Verdict = 'INVALID'
        Text    = "cannot read SCREEN lines from step '$screenFrom': no source reader supplied"
        Lines   = @("ENV linkr-pix case=$mode obj=screen field=reader want=present got=missing")
      }
    }
    $sSrc = & $ReadScreen $screenFrom
    if ($sSrc.State -cne 'ok') {
      return [pscustomobject]@{
        Verdict = 'INVALID'
        Text    = "cannot read SCREEN lines from '$screenFrom': $($sSrc.Why)"
        Lines   = @("ENV linkr-pix case=$mode obj=screen field=source want=ok got=$($sSrc.State)")
      }
    }
    $screens = @(ConvertFrom-BoardScreenLines -Lines $sSrc.Lines)
    if (-not $screens.Count) {
      return [pscustomobject]@{
        Verdict = 'INVALID'
        Text    = "no valid SCREEN line found in '$screenFrom'"
        Lines   = @("ENV linkr-pix case=$mode obj=screen field=SCREEN want=present got=missing")
      }
    }
    $sTargets = @($screens | Where-Object { $_.Target } | ForEach-Object { $_.Target } | Select-Object -Unique)
    if (-not $target -and $sTargets.Count -gt 1) {
      return [pscustomobject]@{
        Verdict = 'INVALID'
        Text    = "conflicting SCREEN target values in '$screenFrom': $($sTargets -join ', ')"
        Lines   = @("ENV linkr-pix case=$mode obj=screen field=target want=single got=$($sTargets -join ',')")
      }
    }
    if (-not $target -and $sTargets.Count -eq 1) {
      $target = $sTargets[0]
      $targetSource = "SCREEN in $screenFrom"
    }
  }

  if ($target -and $Facts.ContainsKey('capture.target')) {
    $capT = "$($Facts['capture.target'])".Trim()
    if ($capT -cne $target) {
      $skipLine = "SKIP linkr-pix case=$mode obj=capture.target field=target want=$target got=$capT"
      return [pscustomobject]@{
        Verdict = 'SKIP'
        Text    = "capture.target is '$capT', tested target is '$target' (from $targetSource); capture judge skipped"
        Lines   = @($skipLine)
      }
    }
  }

  if (-not (Test-Path -LiteralPath $ImagePath -PathType Leaf)) {
    $leaf = Split-Path -Path $ImagePath -Leaf
    return [pscustomobject]@{
      Verdict = 'INVALID'
      Text    = "capture image $leaf does not exist"
      Lines   = @("ENV linkr-pix case=$mode obj=capture field=file want=present got=missing")
    }
  }

  $pix = if ($LinkrPixScript) { $LinkrPixScript } else { $script:BoardLinkrPixScript }
  if (-not (Test-Path -LiteralPath $pix -PathType Leaf)) {
    return [pscustomobject]@{
      Verdict = 'INVALID'
      Text    = "linkr-pix.py not found at $pix"
      Lines   = @("ENV linkr-pix case=$mode obj=tool field=linkr-pix want=present got=missing")
    }
  }

  $specObj = [ordered]@{}
  if ($Judge.ContainsKey('Rgb') -and "$($Judge['Rgb'])") { $specObj['rgb'] = (& $expandVal "$($Judge['Rgb'])") }
  elseif ($screens.Count -and $mode -ceq 'solid' -and $screens[0].Rgb) { $specObj['rgb'] = $screens[0].Rgb }

  if ($Judge.ContainsKey('Rect') -and "$($Judge['Rect'])") { $specObj['rect'] = (& $expandVal "$($Judge['Rect'])") }
  elseif ($screens.Count -and ($mode -ceq 'solid' -or $mode -ceq 'scene') -and $screens[0].Rect) { $specObj['rect'] = $screens[0].Rect }

  if ($Judge.ContainsKey('Tol')) { $specObj['tol'] = [int]$Judge['Tol'] }
  elseif ($screens.Count -and $null -ne $screens[0].Tol) { $specObj['tol'] = [int]$screens[0].Tol }

  if ($Judge.ContainsKey('MinShare')) { $specObj['min_share'] = [double]$Judge['MinShare'] }
  if ($Judge.ContainsKey('Expect')) { $specObj['expect'] = "$($Judge['Expect'])" }
  if ($Judge.ContainsKey('BgTol')) { $specObj['bg_tol'] = [int]$Judge['BgTol'] }
  if ($Judge.ContainsKey('BlockTol')) { $specObj['block_tol'] = [int]$Judge['BlockTol'] }
  if ($Judge.ContainsKey('PosTol')) { $specObj['pos_tol'] = [double]$Judge['PosTol'] }
  if ($Judge.ContainsKey('CenterRgb') -and "$($Judge['CenterRgb'])") { $specObj['center_rgb'] = (& $expandVal "$($Judge['CenterRgb'])") }

  if ($Judge.ContainsKey('SrcSize') -and "$($Judge['SrcSize'])") { $specObj['src_size'] = (& $expandVal "$($Judge['SrcSize'])") }
  else {
    $firstSrc = @($screens | Where-Object { $_.SrcSize } | Select-Object -First 1)
    if ($firstSrc.Count) { $specObj['src_size'] = $firstSrc[0].SrcSize }
  }

  if ($Judge.ContainsKey('Basis') -and "$($Judge['Basis'])") { $specObj['basis'] = "$($Judge['Basis'])" }
  else {
    $firstBasis = @($screens | Where-Object { $_.Basis } | Select-Object -First 1)
    if ($firstBasis.Count) { $specObj['basis'] = $firstBasis[0].Basis }
  }

  if ($mode -ceq 'regions') {
    $regList = [Collections.Generic.List[object]]::new()
    foreach ($sc in $screens) {
      if ($sc.Rect -and $sc.Rgb) {
        $item = [ordered]@{ name = $sc.Name; rect = $sc.Rect; rgb = $sc.Rgb }
        if ($null -ne $sc.Tol) { $item['tol'] = [int]$sc.Tol }
        $regList.Add($item)
      }
    }
    if ($Judge.ContainsKey('Regions')) {
      foreach ($rg in @($Judge['Regions'])) {
        $item = [ordered]@{
          name = "$($rg['Name'])"
          rect = (& $expandVal "$($rg['Rect'])")
          rgb  = (& $expandVal "$($rg['Rgb'])")
        }
        if ($rg.ContainsKey('Tol')) { $item['tol'] = [int]$rg['Tol'] }
        $regList.Add($item)
      }
    }
    $specObj['regions'] = $regList.ToArray()
  }

  if ($mode -ceq 'match') {
    $refPath = ''
    $evDir = if ($EvidenceDir) { $EvidenceDir } else { Split-Path -Path $ImagePath -Parent }
    if ($Judge.ContainsKey('Ref') -and "$($Judge['Ref'])") {
      $rv = & $expandVal "$($Judge['Ref'])"
      if ([IO.Path]::IsPathRooted($rv) -and (Test-Path -LiteralPath $rv -PathType Leaf)) { $refPath = $rv }
      else {
        foreach ($cand in @($rv, "$rv.png", "$rv.jpg", "$rv.bmp")) {
          $fullCand = Join-Path $evDir $cand
          if (Test-Path -LiteralPath $fullCand -PathType Leaf) { $refPath = $fullCand; break }
        }
      }
    } else {
      foreach ($cand in @("$InstName-ref.png", "$InstName-ref.jpg", "$InstName-ref.bmp")) {
        $fullCand = Join-Path $evDir $cand
        if (Test-Path -LiteralPath $fullCand -PathType Leaf) { $refPath = $fullCand; break }
      }
    }
    if ($refPath) { $specObj['ref'] = $refPath }
  }

  $wantDebug = if ($Judge.ContainsKey('DebugCrop')) { [bool]$Judge['DebugCrop'] } else { $true }
  if ($wantDebug -and $DebugDir -and (Test-Path -LiteralPath $DebugDir -PathType Container)) {
    $specObj['debug_dir'] = $DebugDir
  }

  $tmpSpec = Join-Path ([IO.Path]::GetTempPath()) ("linkr-judge-" + [Guid]::NewGuid().ToString('N') + '.json')
  try {
    [IO.File]::WriteAllText($tmpSpec, ($specObj | ConvertTo-Json -Depth 6 -Compress), [Text.UTF8Encoding]::new($false))
    $rawOut = @(& python -I $pix 'judge' $ImagePath '--mode' $mode '--spec-json' "@$tmpSpec" 2>&1 | ForEach-Object { "$_" })
    $ec = $LASTEXITCODE
  } catch {
    return [pscustomobject]@{
      Verdict = 'INVALID'
      Text    = "failed to invoke linkr-pix.py: $($_.Exception.Message)"
      Lines   = @("ENV linkr-pix case=$mode obj=python field=exec want=ok got=exception")
    }
  } finally {
    if (Test-Path -LiteralPath $tmpSpec -PathType Leaf) { Remove-Item -LiteralPath $tmpSpec -Force -ErrorAction SilentlyContinue }
  }

  $verdict = ''
  $reason = ''
  foreach ($ln in $rawOut) {
    if ($ln -cmatch '^JUDGE\s+linkr-pix\s+(?<rest>.+)$') {
      $pf = ConvertFrom-BoardErrorFields -Text $Matches['rest']
      if ($pf.Ok) {
        if ($pf.Fields.Contains('verdict')) { $verdict = "$($pf.Fields['verdict'])" }
        if ($pf.Fields.Contains('reason')) { $reason = "$($pf.Fields['reason'])" }
      }
    }
  }
  if (-not $verdict) {
    $verdict = if ($ec -eq 0) { if ($mode -ceq 'match') { 'INFO' } else { 'PASS' } } elseif ($ec -eq 1) { 'FAIL' } else { 'INVALID' }
  }
  if (-not $reason) {
    $firstLine = @($rawOut | Where-Object { $_.Trim() } | Select-Object -First 1)
    $reason = if ($firstLine.Count) { Format-BoardClip "$($firstLine[0])" 240 } else { "linkr-pix.py exited $ec" }
  }
  [pscustomobject]@{ Verdict = $verdict; Text = $reason; Lines = $rawOut }
}

# 来源的一段（Extract 与判据的 After、Until）：After 取第一条匹配行之后的行，Until 截到其后第一条匹配行（含）。
# 返回 Lines、Why（找不到 After 或 Until 时的英文原因，Lines 为空）与 Where（写进结果行的范围说明）。
function Select-BoardRange {
  param([AllowEmptyCollection()][string[]]$Lines = @(), [string]$After = '', [string]$Until = '')
  $from = 0
  $to = $Lines.Count - 1
  $where = ''
  if ($After) {
    $rx = [regex]::new($After)
    $i = 0
    while ($i -lt $Lines.Count -and -not $rx.IsMatch($Lines[$i])) { $i++ }
    if ($i -ge $Lines.Count) { return [pscustomobject]@{ Lines = @(); Why = "no line matching After /$After/"; Where = '' } }
    $from = $i + 1
    $where = " after /$After/"
  }
  if ($Until) {
    $rx = [regex]::new($Until)
    $j = $from
    while ($j -lt $Lines.Count -and -not $rx.IsMatch($Lines[$j])) { $j++ }
    if ($j -ge $Lines.Count) { return [pscustomobject]@{ Lines = @(); Why = "no line matching Until /$Until/$where"; Where = '' } }
    $to = $j
    $where += " until /$Until/"
  }
  $sel = if ($from -le $to) { @($Lines[$from..$to]) } else { @() }
  [pscustomobject]@{ Lines = $sel; Why = ''; Where = $where }
}

# SkipWhen 的条件：来源有效，且全文（各行以换行相接，. 匹配换行）Present 全部匹配、Absent 全部不匹配时成立。
# 来源无效时不成立，由判据各自写出来源的问题。$Read 是调用方按 From 读来源的脚本块。
function Test-BoardSkipHit {
  param([Parameter(Mandatory)][hashtable]$When, [Parameter(Mandatory)][scriptblock]$Read)
  $src = & $Read "$($When.From)"
  if ($src.State -ne 'ok') { return $false }
  $text = $src.Lines -join "`n"
  foreach ($p in @($When['Present'])) { if ($p -and -not [regex]::IsMatch($text, $p, 'Singleline')) { return $false } }
  foreach ($p in @($When['Absent'])) { if ($p -and [regex]::IsMatch($text, $p, 'Singleline')) { return $false } }
  $true
}

# SkipWhen 成立时的原文：Text，写了 Quote 时另接 From 里第一条匹配 Quote 的行（判 SKIP 所依据的读数）。
# 引用的行截到 400 字符：驱动的拒绝行带对象、字段、取值与原因，常在 200 字符以上。
function Get-BoardSkipText {
  param([Parameter(Mandatory)][hashtable]$When, [Parameter(Mandatory)][scriptblock]$Read)
  $text = "$($When.Text)"
  if (-not $When['Quote']) { return $text }
  $src = & $Read "$($When.From)"
  $hit = @($src.Lines | Where-Object { "$_" -match $When.Quote } | Select-Object -First 1)
  if ($hit.Count) { return "$text; read: $(Format-BoardClip "$($hit[0])" 400)" }
  "$text; read: no line matching /$($When.Quote)/"
}

# 把 {名字} 换成变量的值。-Regex 时按正则转义。变量不存在时抛出异常：判据文件写错，不静默放过。
function Expand-BoardText {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Text, [hashtable]$Vars = @{}, [switch]$Regex)
  $script:BoardPlaceholder.Replace($Text, {
      param($m)
      $k = $m.Groups[1].Value
      if (-not $Vars.ContainsKey($k)) { throw "board-checks: unknown placeholder {$k} in '$Text'" }
      if ($Regex) { [regex]::Escape("$($Vars[$k])") } else { "$($Vars[$k])" }
    })
}

# 一步的 Capture 写成一项（@{ Name; Pattern }）或几项的数组，这里逐项输出；没有 Capture 时什么也不输出。
# 调用方写 @(Get-BoardCaptureList $st) 取数组。
function Get-BoardCaptureList($Step) {
  if ($null -eq $Step -or $Step -isnot [hashtable] -or -not $Step['Capture']) { return }
  foreach ($cp in @($Step.Capture)) { $cp }
}

# 一步的 Capture 里写了 Premise 的名字 → 那一句前提（同名几项取第一处写的）。执行层取不到其中任何一个时不再运行
# 切片后面的步骤，判定层出一行 INVALID '<前缀>.premise.<名字>'（文件头 Capture 一段）。
function Get-BoardPremises($Step) {
  $h = [ordered]@{}
  foreach ($cp in @(Get-BoardCaptureList $Step)) {
    if ($cp -is [hashtable] -and $cp['Premise'] -and -not $h.Contains("$($cp.Name)")) { $h["$($cp.Name)"] = "$($cp.Premise)" }
  }
  $h
}

# 一步的 Capture 里写了 Premise 且 Carry = $true 的名字 → 那一句前提（同名几项按第一处写了 Premise 的那一项，
# 同 Get-BoardPremises）。规则见文件头 Capture 一段。
function Get-BoardCarryPremises($Step) {
  $h = [ordered]@{}
  $seen = @{}
  foreach ($cp in @(Get-BoardCaptureList $Step)) {
    if ($cp -isnot [hashtable] -or -not $cp['Premise'] -or $seen.ContainsKey("$($cp.Name)")) { continue }
    $seen["$($cp.Name)"] = 1
    if ($cp['Carry'] -eq $true) { $h["$($cp.Name)"] = "$($cp.Premise)" }
  }
  $h
}

# 一个取值按数值读：十进制整数、小数、0x 十六进制（注册表值就是这样写出的），以及 absent。
# absent 是 REG_DWORD 没写过的样子：驱动读到的是它的缺省值，所以按 0 算（缺省值不是 0 时判据里写明那个值）。
# 其余（yes、unknown、nokey、type DWord…）不是数，返回 $null，由调用方判 INVALID 或 SKIP。
function ConvertTo-BoardNumber([string]$Text) {
  $t = "$Text".Trim()
  if (-not $t) { return $null }
  if ($t -ceq 'absent') { return [double]0 }
  if ($t -match '^0[xX]([0-9a-fA-F]+)$') {
    $v = 0L
    if ([long]::TryParse($Matches[1], [Globalization.NumberStyles]::AllowHexSpecifier, [Globalization.CultureInfo]::InvariantCulture, [ref]$v)) { return [double]$v }
    return $null
  }
  $d = 0.0
  if ([double]::TryParse($t, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$d)) { return [double]$d }
  $null
}

# 日志行首时间戳：同时认内核/驱动日志 [秒.微秒] 与驱动/用户态/程序输出 [YYYY-MM-DD ]HH:MM:SS.fff；无时间戳返回 $null。
function Get-BoardLineStamp([string]$Line) {
  $m = $script:BoardKlogStamp.Match("$Line")
  if ($m.Success) {
    return [pscustomobject]@{ Kind = 'klog'; Sec = [double]"$($m.Groups['s'].Value).$($m.Groups['f'].Value)"; Text = "$($m.Groups['s'].Value).$($m.Groups['f'].Value)s" }
  }
  $m2 = $script:BoardIsoHmsStamp.Match("$Line")
  if ($m2.Success) {
    $sec = ([int]$m2.Groups['h'].Value * 3600) + ([int]$m2.Groups['m'].Value * 60) + [int]$m2.Groups['s'].Value + [double]("0.$($m2.Groups['f'].Value)")
    return [pscustomobject]@{ Kind = 'hms'; Sec = $sec; Text = "$($m2.Groups['h'].Value):$($m2.Groups['m'].Value):$($m2.Groups['s'].Value).$($m2.Groups['f'].Value)" }
  }
  $null
}

# 计算两个同类时间戳之差（毫秒）；HH:MM:SS.fff 处理跨零点回绕（差值 < -12h 补 86400 s）。不同类时钟返回 $null。
function Get-BoardStampDeltaMs($StartStamp, $EndStamp) {
  if ($null -eq $StartStamp -or $null -eq $EndStamp) { return $null }
  if ($StartStamp.Kind -cne $EndStamp.Kind) { return $null }
  $diff = [double]$EndStamp.Sec - [double]$StartStamp.Sec
  if ($StartStamp.Kind -ceq 'hms' -and $diff -lt -43200.0) { $diff += 86400.0 }
  [Math]::Round($diff * 1000.0, 1)
}

# 内核日志与驱动日志行首的时间戳，单位秒（浮点）。同时支持 [秒.微秒] 与 [YYYY-MM-DD ]HH:MM:SS.fff。没有时间戳的行返回 $null。
function Get-BoardLineTime([string]$Line) {
  $st = Get-BoardLineStamp $Line
  if ($null -eq $st) { return $null }
  [double]$st.Sec
}

# Kind = 'order' 用的行首时间戳：同时认内核日志 [秒.微秒] 与驱动/用户态日志 [YYYY-MM-DD ]HH:MM:SS.fff；同类时钟才按时间戳比较。
function Get-BoardOrderStamp([string]$Line) {
  Get-BoardLineStamp $Line
}

# 判据的算式：{变量}、{fact:<事实名>}、{reg:<Scope>\<值名>}、十进制与 0x 十六进制数、+ - * / 、括号与 ceil(…)。
# 变量先取，取不到再取事实。取值不是数时报错（INVALID），不抛异常：判据写错一项不拖垮整次运行。
# 返回 Ok、Value（数）、Refs（@(@{ Name; Text; Value })，写进结果行）、Why（Ok 为假时的原文）。
function Get-BoardExpressionValue {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Expr, [hashtable]$Vars = @{}, [hashtable]$Facts = @{})
  $toks = [Collections.Generic.List[object]]::new()
  $i = 0
  $t = $Expr
  while ($i -lt $t.Length) {
    $ch = $t[$i]
    if ([char]::IsWhiteSpace($ch)) { $i++; continue }
    if ($ch -ceq '{') {
      $j = $t.IndexOf('}', $i)
      if ($j -lt 0) { return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = @(); Why = "the expression '$Expr' has a '{' without a '}'" } }
      $toks.Add([pscustomobject]@{ T = 'ref'; Text = $t.Substring($i + 1, $j - $i - 1) }); $i = $j + 1; continue
    }
    if ($ch -match '[0-9.]') {
      $j = $i
      while ($j -lt $t.Length -and $t[$j] -match '[0-9a-fA-FxX.]') { $j++ }
      $toks.Add([pscustomobject]@{ T = 'num'; Text = $t.Substring($i, $j - $i) }); $i = $j; continue
    }
    if ($ch -match '[A-Za-z]') {
      $j = $i
      while ($j -lt $t.Length -and $t[$j] -match '[A-Za-z]') { $j++ }
      $toks.Add([pscustomobject]@{ T = 'word'; Text = $t.Substring($i, $j - $i) }); $i = $j; continue
    }
    if ('+-*/()'.Contains($ch)) { $toks.Add([pscustomobject]@{ T = 'op'; Text = "$ch" }); $i++; continue }
    return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = @(); Why = "the expression '$Expr' has an unexpected character '$ch'" }
  }
  $st = @{ Pos = 0; Refs = [Collections.Generic.List[object]]::new(); Why = '' }
  $peek = { if ($st.Pos -lt $toks.Count) { $toks[$st.Pos] } else { $null } }
  $num = {
    $v = ConvertTo-BoardNumber "$($args[0].Text)"
    if ($null -eq $v) { return $null }
    [double]$v
  }
  $ref = {
    param([string]$Name)
    $text = $null
    if ($Name.StartsWith('fact:', [StringComparison]::Ordinal)) {
      $n = $Name.Substring(5)
      if ($Facts.ContainsKey($n)) { $text = "$($Facts[$n])" } else { $st.Why = "the fact '$n' was not probed; the expression '$Expr' needs it"; return $null }
    } elseif ($Vars.ContainsKey($Name)) {
      $text = "$($Vars[$Name])"
    } elseif ($Facts.ContainsKey($Name)) {
      $text = "$($Facts[$Name])"
    } else {
      $st.Why = "the variable {$Name} in the expression '$Expr' was not captured and is not a fact"
      return $null
    }
    $v = ConvertTo-BoardNumber $text
    if ($null -eq $v) { $st.Why = "the value of {$Name} is '$text' in the expression '$Expr', which is not a number"; return $null }
    $st.Refs.Add([pscustomobject]@{ Name = $Name; Text = $text; Value = $v })
    [double]$v
  }
  $primary = $null
  $primary = {
    $tk = & $peek
    if (-not $tk) { $st.Why = "the expression '$Expr' ends before its value is complete"; return $null }
    if ($tk.T -ceq 'num') { $st.Pos++; $v = & $num $tk
      if ($null -eq $v) { $st.Why = "the number '$($tk.Text)' in the expression '$Expr' is not a number" }
      return $v }
    if ($tk.T -ceq 'ref') { $st.Pos++; return (& $ref $tk.Text) }
    if ($tk.T -ceq 'word') {
      $st.Pos++
      if ($tk.Text -cne 'ceil') { $st.Why = "the expression '$Expr' uses '$($tk.Text)', only ceil(…) is supported"; return $null }
      if ("$((& $peek).Text)" -cne '(') { $st.Why = "ceil in the expression '$Expr' is not followed by '('"; return $null }
      $st.Pos++
      $inner = & $exprFn
      if ($null -eq $inner) { return $null }
      if ("$((& $peek).Text)" -cne ')') { $st.Why = "the ceil(… in the expression '$Expr' has no ')'"; return $null }
      $st.Pos++
      return [Math]::Ceiling($inner)
    }
    if ($tk.T -ceq 'op' -and $tk.Text -ceq '(') {
      $st.Pos++
      $inner = & $exprFn
      if ($null -eq $inner) { return $null }
      if ("$((& $peek).Text)" -cne ')') { $st.Why = "the expression '$Expr' has a '(' without ')'"; return $null }
      $st.Pos++
      return $inner
    }
    $st.Why = "the expression '$Expr' has an unexpected '$($tk.Text)'"
    $null
  }
  $unary = {
    $tk = & $peek
    if ($tk -and $tk.T -ceq 'op' -and $tk.Text -ceq '-') { $st.Pos++; $v = & $unary; if ($null -eq $v) { return $null }; return (- $v) }
    if ($tk -and $tk.T -ceq 'op' -and $tk.Text -ceq '+') { $st.Pos++; return (& $unary) }
    & $primary
  }
  $term = {
    $v = & $unary
    if ($null -eq $v) { return $null }
    while ($true) {
      $tk = & $peek
      if (-not $tk -or $tk.T -cne 'op' -or (@('*', '/') -cnotcontains $tk.Text)) { return $v }
      $st.Pos++
      $r = & $unary
      if ($null -eq $r) { return $null }
      if ($tk.Text -ceq '*') { $v = $v * $r }
      else {
        if ($r -eq 0) { $st.Why = "the expression '$Expr' divides by zero"; return $null }
        $v = $v / $r
      }
    }
  }
  $exprFn = {
    $v = & $term
    if ($null -eq $v) { return $null }
    while ($true) {
      $tk = & $peek
      if (-not $tk -or $tk.T -cne 'op' -or (@('+', '-') -cnotcontains $tk.Text)) { return $v }
      $st.Pos++
      $r = & $term
      if ($null -eq $r) { return $null }
      $v = if ($tk.Text -ceq '+') { $v + $r } else { $v - $r }
    }
  }
  $value = & $exprFn
  if ($null -eq $value) {
    $why = if ($st.Why) { $st.Why } else { "the expression '$Expr' is not complete" }
    return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = $st.Refs.ToArray(); Why = $why }
  }
  if ($st.Pos -lt $toks.Count) {
    return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = $st.Refs.ToArray(); Why = "the expression '$Expr' has more after its value: '$($toks[$st.Pos].Text)'" }
  }
  [pscustomobject]@{ Ok = $true; Value = [double]$value; Refs = $st.Refs.ToArray(); Why = '' }
}

# 算式的引用写成一句：after=1024, before=900。
function Format-BoardExpressionRefs($Refs) {
  @(@($Refs) | ForEach-Object { "$($_.Name)=$($_.Text)" }) -join ', '
}

# 核对 Attended 与 Screen 两个键的写法：非空字符串，不超过 200 字符。$Where 是报错里切片的说明，第 1 版为空。
# 写错时抛出异常，写出文件、切片与键。只在写了的键上核对，必写与不许写由 Test-BoardSliceBody 按有效 Visible 判。
function Test-BoardNoteText {
  param([string]$Path, [string]$Where, [hashtable]$Body)
  foreach ($k in 'Attended', 'Screen') {
    if (-not $Body.ContainsKey($k)) { continue }
    $what = if ($k -ceq 'Attended') { 'what the maintainer does at the board' } else { 'what the screen shows' }
    $v = $Body[$k]
    if ($v -isnot [string]) {
      $type = if ($null -eq $v) { 'null' } else { $v.GetType().Name }
      throw "board-checks: $Path ${Where}has '$k' = '$v' ($type), want one English sentence of at most $($script:BoardNoteMax) characters ($what)"
    }
    if (-not $v.Trim()) {
      throw "board-checks: $Path ${Where}has an empty '$k', want one English sentence of at most $($script:BoardNoteMax) characters ($what)"
    }
    if ($v.Length -gt $script:BoardNoteMax) {
      throw "board-checks: $Path ${Where}has '$k' of $($v.Length) characters, want at most $($script:BoardNoteMax)"
    }
  }
}

# 数值门槛的出处：each 的 WithinMs 与 value 的常数 Min、Max、Equals（不引用 {变量}、也不是 0 或 1）要写 Source，
# 写门槛从哪里来（外部规范、系统超时，或维护者确定的产品指标），至少 8 个字符；latency 的 MaxMs 同一口径，在读入处另核。
# 下表是本条规则落地之前已有、还没写 Source 的三项（<docs 下的相对路径>#<切片名>/<判据 Id>），只放行它们；模块再改到
# 这几项时补上 Source 并从表里删去。表外的新写法缺 Source 时读入报错。
$script:BoardThresholdNoSource = @(
  'docs/display/miracast/inbox-stack/board-checks.psd1#bypass/blocks',
  'docs/display/topology/mode-set/board-checks.psd1#desk-back/p1open',
  'docs/usbc-dp/output/target/board-checks.psd1#linkr-keep/paths'
)
function Test-BoardThresholdSource {
  param([string]$Path, [string]$Where, [hashtable]$Check, [string]$What)
  if ($Check.ContainsKey('Source') -and "$($Check.Source)".Trim().Length -ge 8) { return }
  $rel = ($Path -replace '\\', '/') -replace '^.*?/(docs/)', '$1'
  $slice = if ($Where -match "^slice '([^']+)'") { $Matches[1] } else { 'all' }
  if ($script:BoardThresholdNoSource -ccontains "$rel#$slice/$($Check.Id)") { return }
  throw "board-checks: $Path ${Where}check '$($Check.Id)' has $What but Source is '$($Check['Source'])': write Source = '<where the threshold comes from: a specification, a system timeout, or a product figure the maintainer set>' (at least 8 characters), or compare against a {variable} instead of a constant"
}

# 核对步骤键 SkipIf（规则见文件头）：算式与 Kind = 'value' 相同，Value 与 Text 必写，Equals/Min/Max 至少写一项。
function Test-BoardSkipIfKey {
  param([string]$Path, [string]$Where, [hashtable]$Step)
  $sk = $Step['SkipIf']
  if ($sk -isnot [hashtable]) {
    $type = if ($null -eq $sk) { 'null' } else { $sk.GetType().Name }
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has SkipIf = '$sk' ($type), want @{ Value = '<expr>'; Equals|Min|Max = '<expr>'; Text = '<why skipped>' }"
  }
  foreach ($k in $sk.Keys) {
    if (@('Value', 'Equals', 'Min', 'Max', 'Text') -cnotcontains "$k") {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' SkipIf has unknown key '$k', want only Value, Equals, Min, Max and Text"
    }
  }
  foreach ($k in 'Value', 'Min', 'Max', 'Equals') {
    if (-not $sk.ContainsKey($k)) { continue }
    $v = $sk[$k]
    if (($null -eq $v) -or $v -is [bool] -or $v -is [array] -or -not "$v".Trim()) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' SkipIf has $k '$v', want an expression such as '{acpi_same}'"
    }
  }
  if (-not $sk.ContainsKey('Value')) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has SkipIf without 'Value' (the expression to evaluate)"
  }
  if (-not ($sk.ContainsKey('Equals') -or $sk.ContainsKey('Min') -or $sk.ContainsKey('Max'))) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has SkipIf with none of Equals, Min, Max: say when the step is skipped"
  }
  if (-not $sk.ContainsKey('Text') -or $sk.Text -isnot [string] -or -not $sk.Text.Trim() -or $sk.Text -match '[\r\n]' -or $sk.Text.Length -gt $script:BoardNoteMax) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has SkipIf Text '$($sk['Text'])', want one non-empty English line of at most $($script:BoardNoteMax) characters"
  }
}

# 核对步骤键 Repeat（规则见文件头）：@{ Count = <≥2 的整数>; Why = '<次数出处，至少 8 字符>' }。
# 不与 Share、WaitFor、Capture 同写，不能用于 window、verifier-oneboot 步骤。
function Test-BoardRepeatKey {
  param([string]$Path, [string]$Where, [hashtable]$Step, [string]$Act)
  if (@('window', 'verifier-oneboot', 'host-agent') -ccontains $Act) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' is Action '$Act', which takes no 'Repeat'"
  }
  foreach ($k in 'Share', 'WaitFor', 'Capture') {
    if ($Step.ContainsKey($k)) {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' has Repeat with ${k}: a repeated step runs independently per iteration without $k"
    }
  }
  $rep = $Step['Repeat']
  if ($rep -isnot [hashtable]) {
    $type = if ($null -eq $rep) { 'null' } else { $rep.GetType().Name }
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has Repeat = '$rep' ($type), want @{ Count = <integer >= 2>; Why = '<where the repeat count comes from>' }"
  }
  foreach ($k in $rep.Keys) {
    if (@('Count', 'Why') -cnotcontains "$k") {
      throw "board-checks: $Path ${Where}step '$($Step.Name)' Repeat has unknown key '$k', want only Count and Why"
    }
  }
  if (-not $rep.ContainsKey('Count') -or $rep.Count -is [bool] -or "$($rep.Count)" -notmatch '^[1-9]\d*$' -or [int]$rep.Count -lt 2) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' Repeat has Count '$($rep['Count'])', want an integer of at least 2 (a step that runs once writes no Repeat)"
  }
  $why = $rep['Why']
  if (-not $rep.ContainsKey('Why') -or $why -isnot [string] -or $why -match '[\r\n]' -or $why.Trim().Length -lt 8) {
    throw "board-checks: $Path ${Where}step '$($Step.Name)' has Repeat without a valid 'Why' ('$why'): write Why = '<where the repeat count comes from: a specification, a reproducer count, or a state transition>' (at least 8 characters)"
  }
}

# 来源 From 是否指向一个带 Repeat 的步骤（例如 'r'、'r:klog'、'r:hdmirx'、'r-umd12'、'r-{iter}:klog'、'p-{arch}:klog'、'p-arm64:klog'）。
# 指向某一次具体实例（例如 'r-2:klog'）或不带 Repeat 的步骤时返回 $null。
function Get-BoardRepeatTarget {
  param([hashtable]$StepsByName, [string]$From)
  if (-not $From) { return $null }
  $sp = Split-BoardFrom $From
  $kind = $sp.Kind
  $stream = if ($sp.IsExtra) { $sp.Stream } else { '' }
  $stem = $sp.Inst
  $umd = ''
  if (-not $sp.IsExtra -and $stem.EndsWith('-umd12')) { $umd = '-umd12'; $stem = $stem.Substring(0, $stem.Length - 6) }
  $explicitIter = $false; $base = $stem
  if ($base.EndsWith('-{iter}')) { $explicitIter = $true; $base = $base.Substring(0, $base.Length - 7) }
  foreach ($st in $StepsByName.Values) {
    if ($null -eq $st -or $st['Repeat'] -isnot [hashtable] -or -not $st.Repeat.ContainsKey('Count')) { continue }
    $sn = "$($st.Name)"
    $hit = if (-not $st['PerArch']) {
      $base -ceq $sn
    } else {
      ($base -ceq "$sn-{arch}") -or ($base -cmatch ('^' + [regex]::Escape($sn) + '-(arm64|x64|x86)$'))
    }
    if ($hit) {
      return [pscustomobject]@{ Step = $st; Count = [int]$st.Repeat.Count; ExplicitIter = $explicitIter; Base = $base; Umd = $umd; Kind = $kind; Stream = $stream; Suffix = $sp.Suffix }
    }
  }
  $null
}

# 核对判据或 Extract 的 Repeat 键（'each' | 'all'）及 From 里的 {iter}。
function Test-BoardRepeatModeKey {
  param([string]$Path, [string]$Where, [string]$What, [hashtable]$Obj, [hashtable]$StepsByName)
  $hasRep = $Obj.ContainsKey('Repeat')
  if ($hasRep) {
    if ("$($Obj['Kind'])" -ceq 'value') {
      throw "board-checks: $Path ${Where}$What is Kind 'value', which has no From and takes no 'Repeat'"
    }
    if ($Obj.ContainsKey('Rows')) {
      throw "board-checks: $Path ${Where}$What has Rows with Repeat: a table has no repeated step"
    }
    if (@('each', 'all') -cnotcontains "$($Obj.Repeat)") {
      throw "board-checks: $Path ${Where}$What has Repeat '$($Obj.Repeat)', want 'each' or 'all'"
    }
  }
  $from = "$($Obj['From'])"
  $target = if ($from) { Get-BoardRepeatTarget $StepsByName $from } else { $null }
  if ($hasRep -and $null -eq $target) {
    throw "board-checks: $Path ${Where}$What has Repeat = '$($Obj.Repeat)', but From '$from' does not refer to a step with Repeat"
  }
  if ($from.Contains('{iter}') -and $null -eq $target) {
    throw "board-checks: $Path ${Where}$What has From '$from' with {iter}, which does not refer to a step with Repeat"
  }
  if ($hasRep -and "$($Obj.Repeat)" -ceq 'all') {
    $iterKeys = @(if ("$($Obj['Kind'])" -ceq 'order') {
      'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response', 'Before', 'After'
    } else {
      'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response'
    })
    foreach ($k in $iterKeys) {
      if ($Obj.ContainsKey($k) -and "$($Obj[$k])".Contains('{iter}')) {
        throw "board-checks: $Path ${Where}$What has Repeat = 'all' and refers to {iter} in its ${k}: an aggregate check combines all iterations into one"
      }
    }
    if ($Obj.ContainsKey('Allow') -and $null -ne $Obj['Allow']) {
      foreach ($al in @($Obj['Allow'])) {
        if ($al -isnot [hashtable]) { continue }
        foreach ($mk in $script:BoardErrAllowMatchers) {
          if ($al.ContainsKey($mk) -and "$($al[$mk])".Contains('{iter}')) {
            throw "board-checks: $Path ${Where}$What has Repeat = 'all' and refers to {iter} in Allow.${mk}: an aggregate check combines all iterations into one"
          }
        }
      }
    }
    foreach ($e in @(Get-BoardNestedCheckTexts -Check $Obj)) {
      if ("$($e.Text)".Contains('{iter}')) {
        throw "board-checks: $Path ${Where}$What has Repeat = 'all' and refers to {iter} in its $($e.Key): an aggregate check combines all iterations into one"
      }
    }
  }
}

# 核对 Kind = 'errors' 的 Max 与 Allow 键（规则见文件头）：Max 为非负整数；Allow 为非空哈希表列表，每项须带匹配键与出处（Source 或 Why，至少 8 个字符）。
function Test-BoardErrorsCheckKey {
  param([string]$Path, [string]$Where, [hashtable]$Check)
  if ($Check.ContainsKey('Pattern') -and "$($Check['Pattern'])") {
    throw "board-checks: $Path ${Where}check '$($Check.Id)' is Kind 'errors', which takes no 'Pattern' (use Allow = @( @{ Pattern = '…'; Source = '…' } ) to allow expected errors)"
  }
  if ($Check.ContainsKey('Max')) {
    $mv = $Check['Max']
    $parsed = 0
    if ($null -eq $mv -or $mv -is [bool] -or "$mv" -notmatch '^\d+$' -or
      -not [int]::TryParse("$mv", [Globalization.NumberStyles]::None, [Globalization.CultureInfo]::InvariantCulture, [ref]$parsed)) {
      throw "board-checks: $Path ${Where}check '$($Check.Id)' has Max '$mv', want a non-negative integer"
    }
  }
  if (-not $Check.ContainsKey('Allow')) { return }
  $raw = $Check['Allow']
  if ($null -eq $raw -or $raw -is [string] -or $raw -is [bool] -or ($raw -isnot [hashtable] -and $raw -isnot [array])) {
    throw "board-checks: $Path ${Where}check '$($Check.Id)' has Allow '$raw', want a list of @{ Pattern|Case|Obj|Field|Want|Got|Rc; Source = '<provenance>' } entries"
  }
  $entries = @($raw)
  if (-not $entries.Count) {
    throw "board-checks: $Path ${Where}check '$($Check.Id)' has an empty Allow list: remove Allow or list each allowed error with its Source"
  }
  for ($idx = 0; $idx -lt $entries.Count; $idx++) {
    $ent = $entries[$idx]
    if ($ent -isnot [hashtable]) {
      throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] is '$ent', want @{ Pattern|Case|Obj|Field|Want|Got|Rc; Source = '<provenance>' } (every allowed error must state its Source)"
    }
    foreach ($k in $ent.Keys) {
      if ($script:BoardErrAllowKeys -cnotcontains "$k") {
        throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] has unknown key '$k', want only $($script:BoardErrAllowKeys -join ', ')"
      }
    }
    $hasProv = $false
    foreach ($pk in 'Source', 'Why') {
      if (-not $ent.ContainsKey($pk)) { continue }
      $pv = $ent[$pk]
      if ($pv -isnot [string] -or $pv -match '[\r\n]' -or $pv.Trim().Length -lt 8) {
        throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] has invalid $pk '$pv': write one non-empty line of at least 8 characters stating where this exception comes from"
      }
      $hasProv = $true
    }
    if (-not $hasProv) {
      throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] lacks 'Source' (or 'Why'): every allowed error must state its provenance (at least 8 characters)"
    }
    $matchers = 0
    foreach ($mk in $script:BoardErrAllowMatchers) {
      if (-not $ent.ContainsKey($mk)) { continue }
      $mv = $ent[$mk]
      if ($mv -isnot [string] -or -not $mv -or $mv -match '[\r\n]') {
        throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] has invalid $mk '$mv', want a non-empty single-line string"
      }
      if ($mk -ceq 'Pattern') {
        try { $null = [regex]::new(($script:BoardPlaceholder.Replace($mv, 'x'))) }
        catch { throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] has Pattern /$mv/, which is not a regular expression: $($_.Exception.Message)" }
      }
      $matchers++
    }
    if ($matchers -eq 0) {
      throw "board-checks: $Path ${Where}check '$($Check.Id)' Allow[$idx] has none of $($script:BoardErrAllowMatchers -join ', '): say which error line is allowed"
    }
  }
}

# Kind = 'all' / 'any' 的嵌套子判据（Of）读入校验：每项是哈希表，写 Kind、可选 Label 与这种 Kind 自己的键；
# 子判据继承外层的 From、ForEach 与变量，只可嵌套 match、absent、info、order、all、any。返回这一层非 info 子判据的个数；
# 一层里没有任何非 info 子判据（全是只作记录的 info）时读入报错，免得组合判据被一个只记录的项判成恒 PASS。
function Test-BoardNestedChecksKey {
  param([string]$Path, [string]$Where, [string]$Owner, $Of, [int]$Depth = 0)
  if ($Depth -gt 8) { throw "board-checks: $Path ${Where}$Owner nests Kind 'all'/'any' more than 8 levels deep" }
  if ($null -eq $Of -or $Of -is [string] -or $Of -is [bool] -or ($Of -isnot [hashtable] -and $Of -isnot [array])) {
    throw "board-checks: $Path ${Where}$Owner has Of '$Of', want a non-empty list of nested checks @( @{ Kind = ... }, ... )"
  }
  $items = @($Of)
  if (-not $items.Count) { throw "board-checks: $Path ${Where}$Owner has an empty Of list (list the nested checks to combine)" }
  $decision = 0
  for ($idx = 0; $idx -lt $items.Count; $idx++) {
    $sub = $items[$idx]
    $at = "Of[$idx]"
    if ($sub -isnot [hashtable]) { throw "board-checks: $Path ${Where}$Owner $at is '$sub', want a hash table @{ Kind = ...; ... }" }
    if (-not $sub.ContainsKey('Kind')) { throw "board-checks: $Path ${Where}$Owner $at lacks 'Kind'" }
    $sk = "$($sub['Kind'])"
    if ($script:BoardNestedKinds -cnotcontains $sk) {
      throw "board-checks: $Path ${Where}$Owner $at has Kind '$sk', want one of $($script:BoardNestedKinds -join ', ')"
    }
    foreach ($k in 'Id', 'From', 'ForEach', 'Repeat', 'SkipWhen', 'Allow', 'Until') {
      if ($sub.ContainsKey($k)) {
        throw "board-checks: $Path ${Where}$Owner $at (Kind '$sk') has '$k': nested checks share the outer check's From and take no range, SkipWhen, Repeat, ForEach or Allow"
      }
    }
    if ($sk -cne 'order' -and $sub.ContainsKey('After')) {
      throw "board-checks: $Path ${Where}$Owner $at (Kind '$sk') has 'After': nested checks share the outer check's From and take no range, SkipWhen, Repeat, ForEach or Allow"
    }
    if ($sub.ContainsKey('Label')) {
      if ($sub['Label'] -isnot [string] -or -not "$($sub['Label'])".Trim() -or "$($sub['Label'])" -match '[\r\n]') {
        throw "board-checks: $Path ${Where}$Owner $at has invalid Label '$($sub['Label'])', want one non-empty single-line string"
      }
    }
    $allowed = if ($sk -ceq 'order') { @('Kind', 'Label', 'Before', 'After', 'Key') }
      elseif ($sk -ceq 'info') { @('Kind', 'Label', 'Pattern') }
      elseif ($sk -ceq 'all' -or $sk -ceq 'any') { @('Kind', 'Label', 'Of') }
      else { @('Kind', 'Label', 'Pattern', 'Min', 'Count') }
    foreach ($k in @($sub.Keys)) {
      if ($allowed -cnotcontains "$k") {
        throw "board-checks: $Path ${Where}$Owner $at (Kind '$sk') has unknown key '$k', want only $($allowed -join ', ')"
      }
    }
    if (@('match', 'absent', 'info') -ccontains $sk) {
      if (-not $sub.ContainsKey('Pattern') -or $sub['Pattern'] -isnot [string] -or -not "$($sub['Pattern'])".Trim()) {
        throw "board-checks: $Path ${Where}$Owner $at (Kind '$sk') lacks a non-empty 'Pattern' regular expression"
      }
      try { $null = [regex]::new(($script:BoardPlaceholder.Replace("$($sub['Pattern'])", 'x'))) }
      catch { throw "board-checks: $Path ${Where}$Owner $at has Pattern /$($sub['Pattern'])/, which is not a regular expression: $($_.Exception.Message)" }
      if ($sk -cne 'info') {
        foreach ($mk in 'Min', 'Count') {
          if ($sub.ContainsKey($mk) -and "$($sub[$mk])" -notmatch '^\d+$') {
            throw "board-checks: $Path ${Where}$Owner $at has $mk '$($sub[$mk])', want a non-negative integer"
          }
        }
        $decision++
      }
    } elseif ($sk -ceq 'order') {
      foreach ($k in 'Before', 'After') {
        if (-not $sub.ContainsKey($k) -or $sub[$k] -isnot [string] -or -not "$($sub[$k])".Trim()) {
          throw "board-checks: $Path ${Where}$Owner $at is Kind 'order' without a non-empty '$k' regular expression"
        }
      }
      $rxB = [regex]::new(($script:BoardPlaceholder.Replace("$($sub.Before)", 'x')))
      $rxA = [regex]::new(($script:BoardPlaceholder.Replace("$($sub.After)", 'x')))
      if ($sub.ContainsKey('Key')) {
        if ($sub['Key'] -isnot [string] -or -not "$($sub['Key'])".Trim()) {
          throw "board-checks: $Path ${Where}$Owner $at has Key '$($sub['Key'])', want a non-empty named capture group"
        }
        foreach ($rx in $rxB, $rxA) {
          if (@($rx.GetGroupNames()) -cnotcontains "$($sub.Key)") {
            throw "board-checks: $Path ${Where}$Owner $at has Key '$($sub.Key)', which is not a named group (?<$($sub.Key)>…) of both Before and After"
          }
        }
      }
      $decision++
    } else {
      if (-not $sub.ContainsKey('Of')) { throw "board-checks: $Path ${Where}$Owner $at is Kind '$sk' without 'Of' (the nested checks to combine)" }
      $null = Test-BoardNestedChecksKey -Path $Path -Where $Where -Owner "$Owner $at" -Of $sub['Of'] -Depth ($Depth + 1)
      $decision++
    }
  }
  if ($decision -eq 0) {
    throw "board-checks: $Path ${Where}$Owner has Of with only Kind 'info' nested checks: write at least one match, absent, order, all or any check that decides PASS or FAIL"
  }
  $decision
}

# 组合判据（Kind = 'all' / 'any'）里嵌套子判据的文本字段，供占位符（{名字}）、{iter}、作废 Extract 与取不到的 Capture
# 统一核对：返回 @{ Key = 'Of[0].Pattern'; Text = '…' } 列表，Key 写进报错原文标明位置。
function Get-BoardNestedCheckTexts {
  param([hashtable]$Check)
  $out = [Collections.Generic.List[object]]::new()
  if (($Check['Kind'] -ceq 'all' -or $Check['Kind'] -ceq 'any') -and $Check.ContainsKey('Of')) {
    $idx = 0
    foreach ($sub in @($Check['Of'])) {
      if ($sub -is [hashtable]) {
        foreach ($k in 'Pattern', 'Min', 'Count', 'Before', 'After', 'Key', 'Label') {
          if ($sub.ContainsKey($k)) { $out.Add([pscustomobject]@{ Key = "Of[$idx].$k"; Text = "$($sub[$k])" }) }
        }
        foreach ($e in @(Get-BoardNestedCheckTexts -Check $sub)) {
          $out.Add([pscustomobject]@{ Key = "Of[$idx].$($e.Key)"; Text = "$($e.Text)" })
        }
      }
      $idx++
    }
  }
  $out.ToArray()
}

# 求步骤 SkipIf 的结果：State 为 'skip'（条件成立，跳过该步）、'run'（条件不成立，运行该步）或 'invalid'（引用的值读不到或不是数）。
# 算式与 Kind = 'value' 同一口径（Get-BoardExpressionValue），原文带原因与每个引用的读数。
function Test-BoardStepSkipIf {
  param(
    [Parameter(Mandatory)][hashtable]$SkipIf,
    [hashtable]$Vars = @{},
    [hashtable]$Facts = @{},
    [hashtable]$CapBad = @{},
    [hashtable]$CapSkipped = @{}
  )
  $evalExpr = {
    param([string]$ExprStr, [string]$Tag)
    foreach ($m in $script:BoardPlaceholder.Matches($ExprStr)) {
      $vn = $m.Groups[1].Value
      if ($CapBad.ContainsKey($vn)) { return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = @(); Why = "$($CapBad[$vn])$Tag" } }
      if ($CapSkipped.ContainsKey($vn)) { return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = @(); Why = "the variable {$vn} was not captured because its step was skipped: $($CapSkipped[$vn])$Tag" } }
    }
    foreach ($bk in $CapBad.Keys) {
      if ($ExprStr.Contains("{$bk}") -and -not ($script:BoardPlaceholder.IsMatch("{$bk}"))) {
        return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = @(); Why = "$($CapBad[$bk])$Tag" }
      }
    }
    $res = Get-BoardExpressionValue -Expr $ExprStr -Vars $Vars -Facts $Facts
    if (-not $res.Ok) { return [pscustomobject]@{ Ok = $false; Value = 0.0; Refs = @(); Why = "$($res.Why)$Tag" } }
    $res
  }
  $allRefs = [Collections.Generic.List[object]]::new()
  $seenRef = @{}
  $addRefs = {
    param($refs)
    foreach ($rf in @($refs)) {
      if ($null -eq $rf -or $seenRef.ContainsKey($rf.Name)) { continue }
      $seenRef[$rf.Name] = 1
      $allRefs.Add($rf)
    }
  }
  $v = & $evalExpr "$($SkipIf.Value)" ''
  if (-not $v.Ok) { return [pscustomobject]@{ State = 'invalid'; Verdict = 'INVALID'; Text = $v.Why } }
  & $addRefs $v.Refs
  $bounds = [Collections.Generic.List[string]]::new()
  $ok = $true
  if ($SkipIf.ContainsKey('Equals')) {
    $b = & $evalExpr "$($SkipIf.Equals)" ' (in Equals)'
    if (-not $b.Ok) { return [pscustomobject]@{ State = 'invalid'; Verdict = 'INVALID'; Text = $b.Why } }
    & $addRefs $b.Refs
    $bounds.Add("want $($b.Value)")
    $ok = $ok -and ($v.Value -eq $b.Value)
  }
  if ($SkipIf.ContainsKey('Min')) {
    $b = & $evalExpr "$($SkipIf.Min)" ' (in Min)'
    if (-not $b.Ok) { return [pscustomobject]@{ State = 'invalid'; Verdict = 'INVALID'; Text = $b.Why } }
    & $addRefs $b.Refs
    $bounds.Add("want at least $($b.Value)")
    $ok = $ok -and ($v.Value -ge $b.Value)
  }
  if ($SkipIf.ContainsKey('Max')) {
    $b = & $evalExpr "$($SkipIf.Max)" ' (in Max)'
    if (-not $b.Ok) { return [pscustomobject]@{ State = 'invalid'; Verdict = 'INVALID'; Text = $b.Why } }
    & $addRefs $b.Refs
    $bounds.Add("want at most $($b.Value)")
    $ok = $ok -and ($v.Value -le $b.Value)
  }
  $refsText = Format-BoardExpressionRefs $allRefs.ToArray()
  $shown = "value $($SkipIf.Value) = $($v.Value)" + $(if ($refsText) { " ($refsText)" } else { '' }) + ', ' + ($bounds -join ' and ')
  if ($ok) { return [pscustomobject]@{ State = 'skip'; Verdict = 'SKIP'; Text = "$($SkipIf.Text) ($shown)" } }
  [pscustomobject]@{ State = 'run'; Verdict = ''; Text = $shown }
}

# 核对一个切片（第 1 版是整份文件）的开关、步骤、判据、Extract 与 SkipWhen。$Where 是报错里切片的说明，第 1 版为空。
# -Visible 是这个切片的有效画面档，-HasScreen 表示它自己或模块写了 Screen：有画面的切片必须写出画面内容，
# 不出画面的切片写了它即数据与事实不符（见文件头 Screen 一条）。
# 写错时抛出异常，写出文件、切片与键。
function Test-BoardSliceBody {
  param([string]$Path, [string]$Where, [hashtable]$Body, [string]$Visible = '', [bool]$HasScreen = $false, [string]$Attended = '')
  Test-BoardNoteText -Path $Path -Where $Where -Body $Body
  Test-BoardPartsKey -Path $Path -Where $Where -Body $Body
  if ($Visible -ceq 'static' -or $Visible -ceq 'slow') {
    if (-not $HasScreen) {
      throw "board-checks: $Path ${Where}lacks the key 'Screen' (Visible = '$Visible' draws a picture; write one English sentence on what the screen shows)"
    }
  } elseif ($Visible -ceq 'none' -and $HasScreen) {
    throw "board-checks: $Path ${Where}has Screen but Visible = 'none' draws no picture, so the two contradict each other"
  }
  foreach ($w in @($Body['Switches'])) {
    if ($null -eq $w) { continue }
    foreach ($k in 'Name', 'Value') { if (-not $w.ContainsKey($k)) { throw "board-checks: $Path ${Where}has a switch without '$k'" } }
    if (-not $script:BoardSwitchName.IsMatch("$($w.Name)")) { throw "board-checks: $Path ${Where}switch name '$($w.Name)' must be letters, digits, '_', '.' or '-'" }
    if ("$($w.Value)" -notmatch '^-?\d+$') { throw "board-checks: $Path ${Where}switch '$($w.Name)' has Value '$($w.Value)', want an integer" }
    # 开关是 REG_DWORD，只有 32 位：负数取其补码，所以范围是 [-2^31, 2^32-1]。超出时运行器的 [long] 转换会抛异常，
    # 或者写入注册表后的值与判据不同、切片在另一个值下运行，读入时就拒绝。
    $dv = [decimal]0
    if (-not [decimal]::TryParse("$($w.Value)", [Globalization.NumberStyles]::AllowLeadingSign, [Globalization.CultureInfo]::InvariantCulture, [ref]$dv) -or
      $dv -lt [decimal]$script:BoardDwordMin -or $dv -gt [decimal]$script:BoardDwordMax) {
      throw "board-checks: $Path ${Where}switch '$($w.Name)' has Value '$($w.Value)', want an integer from $($script:BoardDwordMin) to $($script:BoardDwordMax) (a REG_DWORD holds 32 bits; a negative value stands for its two's complement)"
    }
    if ($w.ContainsKey('Scope') -and @('Parameters', 'ClassKey') -cnotcontains $w.Scope) { throw "board-checks: $Path ${Where}switch '$($w.Name)' has Scope '$($w.Scope)', want Parameters or ClassKey" }
    if ($w.ContainsKey('Restart') -and @('gpu-device', 'reboot', 'none') -cnotcontains $w.Restart) { throw "board-checks: $Path ${Where}switch '$($w.Name)' has Restart '$($w.Restart)', want gpu-device, reboot or none" }
    if ($w.ContainsKey('Default')) {
      if ("$($w.Default)" -notmatch '^-?\d+$') { throw "board-checks: $Path ${Where}switch '$($w.Name)' has Default '$($w.Default)', want an integer" }
      $ddv = [decimal]0
      if (-not [decimal]::TryParse("$($w.Default)", [Globalization.NumberStyles]::AllowLeadingSign, [Globalization.CultureInfo]::InvariantCulture, [ref]$ddv) -or
        $ddv -lt [decimal]$script:BoardDwordMin -or $ddv -gt [decimal]$script:BoardDwordMax) {
        throw "board-checks: $Path ${Where}switch '$($w.Name)' has Default '$($w.Default)', want an integer from $($script:BoardDwordMin) to $($script:BoardDwordMax)"
      }
    }
  }
  $steps = @{}
  $shares = @{}
  $priorCaps = @{}
  $bgSteps = @{}
  $openBg = [ordered]@{}
  $joinedBg = @{}
  $hostAgentStarts = @{}
  $openHostAgents = [ordered]@{}
  $stoppedHostAgents = @{}
  foreach ($st in @($Body.Steps)) {
    if ($null -eq $st) { continue }
    if (-not $st.ContainsKey('Name')) { throw "board-checks: $Path ${Where}has a step without 'Name'" }
    $act = if ($st.ContainsKey('Action')) { "$($st.Action)" } else { 'run' }
    if ($script:BoardActions -cnotcontains $act) { throw "board-checks: $Path ${Where}step '$($st.Name)' has Action '$act', want one of $($script:BoardActions -join ', ')" }
    if ($act -ceq 'run') {
      foreach ($k in 'Name', 'Exe', 'Session') { if (-not $st.ContainsKey($k)) { throw "board-checks: $Path ${Where}has a step without '$k'" } }
      if ($script:BoardSessions -cnotcontains $st.Session) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Session '$($st.Session)', want one of $($script:BoardSessions -join ', ')"
      }
    } elseif ($act -ceq 'host-run' -or $act -ceq 'host-agent') {
      foreach ($k in 'Exe', 'Session', 'PerArch', 'Upload') {
        if ($st.ContainsKey($k)) { throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no '$k'" }
      }
      if ($st.ContainsKey('Env') -and $st['Env'] -isnot [hashtable]) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Env that is not a hash table"
      }
      if ($st.ContainsKey('TimeoutSec') -and "$($st.TimeoutSec)" -notmatch '^[1-9]\d*$') {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has TimeoutSec '$($st.TimeoutSec)', want a positive integer"
      }
    } else {
      foreach ($k in 'Exe', 'Session', 'PerArch', 'Upload', 'Args', 'Env') {
        if ($st.ContainsKey($k)) { throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no '$k'" }
      }
    }
    if ($st.Name -notmatch '^[a-z][a-z0-9-]*$') { throw "board-checks: $Path ${Where}step name '$($st.Name)' must be lower-case letters, digits and '-'" }
    # 传数据文件的步骤写明电脑上怎样生成它：文件不在时计划、出包与运行器都按这一句告诉人该运行什么。
    $dataUp = $act -ceq 'run' -and (Test-BoardDataUpload "$($st['Upload'])")
    if ($st.ContainsKey('Make')) {
      if (-not $dataUp) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Make but uploads no data file (Make is for an Upload that is not a program .exe)"
      }
      $mk = $st['Make']
      if ($mk -isnot [string] -or -not $mk.Trim() -or $mk -match '[\r\n]' -or $mk.Length -gt $script:BoardMakeMax) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Make '$mk', want one line of at most $($script:BoardMakeMax) characters: the command on the PC that makes $($st.Upload)"
      }
    } elseif ($dataUp) {
      throw "board-checks: $Path ${Where}step '$($st.Name)' uploads the data file '$($st.Upload)' without 'Make' (write the command on the PC that makes it, so a missing file says how to make it)"
    }
    # Arches 只对 PerArch 的步骤有意义：写它不是 PerArch 的步骤上，说明作者以为它会在几个架构上各跑一遍。
    if ($st.ContainsKey('Arches')) {
      if (-not $st['PerArch']) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Arches, which only a PerArch step takes (set PerArch = `$true to run it once per probe architecture)"
      }
      $ar = @($st.Arches)
      if (-not $ar.Count) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has an empty Arches, want one or more of $($script:BoardArches -join ', ')"
      }
      foreach ($a in $ar) {
        if ($script:BoardArches -cnotcontains "$a") {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has Arches entry '$a', want one of $($script:BoardArches -join ', ')"
        }
      }
    }
    if ($steps.ContainsKey($st.Name)) { throw "board-checks: $Path ${Where}has two steps named '$($st.Name)'" }
    if ($act -ceq 'verifier-oneboot' -and $st.ContainsKey('Driver') -and "$($st.Driver)" -notmatch '^[A-Za-z0-9._-]+\.sys$') {
      throw "board-checks: $Path ${Where}step '$($st.Name)' has Driver '$($st.Driver)', want a file name such as rk3588gpu.sys"
    }
    if ($st.ContainsKey('AfterMatch')) {
      $am = $st.AfterMatch
      if ($am -isnot [hashtable] -or -not $am.ContainsKey('Pattern')) { throw "board-checks: $Path ${Where}step '$($st.Name)' has an AfterMatch without 'Pattern'" }
      if ($am.ContainsKey('Stream') -and $am.Stream -cne 'klog') { throw "board-checks: $Path ${Where}step '$($st.Name)' AfterMatch has Stream '$($am.Stream)', only 'klog' is supported" }
      if ($am.ContainsKey('TimeoutSec') -and "$($am.TimeoutSec)" -notmatch '^[1-9]\d*$') { throw "board-checks: $Path ${Where}step '$($st.Name)' AfterMatch has TimeoutSec '$($am.TimeoutSec)', want a positive integer" }
      $null = [regex]::new($am.Pattern)
    }
    # 窗口：维护者在场的操作（插拔、改信号源），窗口期间持续采集日志流（缺省 GPU 内核日志，也可写 Stream/Streams 采驱动日志流）。
    # Prompt 用一句英文写可以做什么，按 Seconds 到时结束或按 UntilPattern 提前结束。带窗口的切片必须写 Attended（见下面的核对）。
    if ($act -ceq 'window') {
      if (-not $st.ContainsKey('Prompt')) { throw "board-checks: $Path ${Where}step '$($st.Name)' is a window without 'Prompt' (one English sentence on what the maintainer may do while it runs)" }
      if ($st['Prompt'] -isnot [string] -or -not "$($st.Prompt)".Trim()) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Prompt '$($st.Prompt)', want one English sentence of at most $($script:BoardNoteMax) characters"
      }
      if ("$($st.Prompt)".Length -gt $script:BoardNoteMax) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has a Prompt of $("$($st.Prompt)".Length) characters, want at most $($script:BoardNoteMax)"
      }
      if (-not $st.ContainsKey('Seconds') -and -not $st.ContainsKey('UntilPattern')) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' is a window without 'Seconds' and without 'UntilPattern': say when it ends"
      }
      if ($st.ContainsKey('Seconds') -and "$($st.Seconds)" -notmatch '^[1-9]\d*$') {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Seconds '$($st.Seconds)', want a positive integer"
      }
      if ($st.ContainsKey('UntilPattern')) { $null = [regex]::new($st.UntilPattern) }
      if ($st.ContainsKey('Stream') -and $st.ContainsKey('Streams')) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has both Stream and Streams: write either Stream = '<one>' or Streams = @(...)"
      }
      if ($st.ContainsKey('Stream')) {
        if ($st['Stream'] -isnot [string] -or $script:BoardWindowStreams -cnotcontains "$($st.Stream)") {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has Stream '$($st['Stream'])', want one of $($script:BoardWindowStreams -join ', ')"
        }
      }
      if ($st.ContainsKey('Streams')) {
        $wsList = @($st['Streams'])
        if (-not $wsList.Count) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has an empty Streams list, want one or more of $($script:BoardWindowStreams -join ', ')"
        }
        $wsSeen = @{}
        foreach ($ws in $wsList) {
          if ($ws -isnot [string] -or $script:BoardWindowStreams -cnotcontains $ws) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' has Streams entry '$ws', want one of $($script:BoardWindowStreams -join ', ')"
          }
          if ($wsSeen.ContainsKey($ws)) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' lists stream '$ws' more than once in Streams"
          }
          $wsSeen[$ws] = 1
        }
      }
    } elseif ($st.ContainsKey('Stream') -or $st.ContainsKey('Streams')) {
      throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no 'Stream' or 'Streams' (only Action 'window' selects log streams)"
    }
    # host-run（G7）：电脑侧登记程序步骤（具体白名单核对在执行期，未登记或越界路径拒收判 INVALID）。
    if ($act -ceq 'host-run') {
      if (-not $st.ContainsKey('Program') -or $st['Program'] -isnot [string] -or -not "$($st.Program)".Trim() -or "$($st.Program)" -match '[\r\n]') {
        throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-run' without a single-line string 'Program' (registered in tools/host/registry.psd1)"
      }
      foreach ($ck in 'Op', 'Target', 'StopArgs', 'ReadyPattern', 'ReadyTimeoutSec') {
        if ($st.ContainsKey($ck)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-run', which takes no '$ck'"
        }
      }
    }
    # host-agent（G7）：起停电脑侧后台代理进程；每个 start 必须在同切片内有配对的 stop。
    if ($act -ceq 'host-agent') {
      foreach ($ck in 'Capture', 'WaitFor', 'Share', 'Repeat', 'Background') {
        if ($st.ContainsKey($ck)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-agent', which takes no '$ck'"
        }
      }
      if (-not $st.ContainsKey('Op') -or @('start', 'stop') -cnotcontains "$($st['Op'])") {
        throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-agent' with Op '$($st['Op'])', want 'start' or 'stop'"
      }
      if ("$($st['Op'])" -ceq 'start') {
        if (-not $st.ContainsKey('Program') -or $st['Program'] -isnot [string] -or -not "$($st.Program)".Trim() -or "$($st.Program)" -match '[\r\n]') {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-agent' (Op 'start') without a single-line string 'Program'"
        }
        if ($st.ContainsKey('Target')) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-agent' (Op 'start'), which takes no 'Target'"
        }
        if ($st.ContainsKey('ReadyPattern')) {
          if ($st['ReadyPattern'] -isnot [string] -or -not "$($st['ReadyPattern'])") {
            throw "board-checks: $Path ${Where}step '$($st.Name)' has invalid ReadyPattern '$($st['ReadyPattern'])'"
          }
          $null = [regex]::new("$($st['ReadyPattern'])")
        }
        if ($st.ContainsKey('ReadyTimeoutSec') -and "$($st['ReadyTimeoutSec'])" -notmatch '^[1-9]\d*$') {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has ReadyTimeoutSec '$($st['ReadyTimeoutSec'])', want a positive integer"
        }
        $hostAgentStarts["$($st.Name)"] = $st
        $openHostAgents["$($st.Name)"] = $st
      } else {
        if (-not $st.ContainsKey('Target') -or $st['Target'] -isnot [string] -or -not "$($st.Target)".Trim()) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-agent' (Op 'stop') without 'Target' (the name of an earlier host-agent start step)"
        }
        foreach ($ck in 'Program', 'ReadyPattern', 'ReadyTimeoutSec') {
          if ($st.ContainsKey($ck)) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'host-agent' (Op 'stop'), which takes no '$ck'"
          }
        }
        $htgt = "$($st.Target)"
        if (-not $hostAgentStarts.ContainsKey($htgt)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' stops host-agent Target '$htgt', which is not an earlier host-agent start step"
        }
        if ($stoppedHostAgents.ContainsKey($htgt)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' stops host-agent Target '$htgt', which was already stopped by '$($stoppedHostAgents[$htgt])'"
        }
        $stoppedHostAgents[$htgt] = "$($st.Name)"
        $openHostAgents.Remove($htgt)
      }
    }
    # linkr-snap 的 Judge（G8）：只允许写在 linkr-snap 步骤上。
    if ($st.ContainsKey('Judge')) {
      if ($act -cne 'linkr-snap') {
        throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no 'Judge' (only Action 'linkr-snap' takes Judge)"
      }
      Test-BoardSnapJudgeKey -Path $Path -Where $Where -Step $st -PriorSteps $steps
    }
    # Capture：从这一步的输出按正则取值存为变量（一项或几项）。名字与 {名字} 同一口径，后面的步骤参数与判据才能引用它。
    if ($st.ContainsKey('Capture')) {
      if (@('run', 'host-run', 'linkr-snap') -cnotcontains $act) { throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no 'Capture' (only run, host-run and linkr-snap steps have an output to read)" }
      $cps = @(Get-BoardCaptureList $st)
      if (-not $cps.Count) { throw "board-checks: $Path ${Where}step '$($st.Name)' has a Capture without 'Name' and 'Pattern'" }
      foreach ($cp in $cps) {
        if ($cp -isnot [hashtable] -or -not $cp.ContainsKey('Name') -or -not $cp.ContainsKey('Pattern')) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has a Capture without 'Name' and 'Pattern'"
        }
        if (-not $script:BoardVarName.IsMatch("$($cp.Name)")) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has Capture Name '$($cp.Name)', want lower-case letters, digits and '_', starting with a letter"
        }
        # Premise 是一句英文，写切片要板上有什么（进结果行的原文）；空的或别的类型读入报错。
        if ($cp.ContainsKey('Premise') -and ($cp.Premise -isnot [string] -or "$($cp.Premise)".Trim() -eq '' -or "$($cp.Premise)".Length -gt 200)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has a Capture of {$($cp.Name)} with Premise '$($cp.Premise)', want one non-empty English sentence of at most 200 characters"
        }
        # Carry 只写在前提上：它说的是这一句前提在一批里不变。
        if ($cp.ContainsKey('Carry')) {
          if ($cp.Carry -isnot [bool]) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' has a Capture of {$($cp.Name)} with Carry '$($cp.Carry)', want `$true or `$false"
          }
          if (-not $cp.ContainsKey('Premise')) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' has a Capture of {$($cp.Name)} with Carry but no Premise: only a premise carries over within a batch"
          }
        }
        $null = [regex]::new($cp.Pattern)
      }
    }
    # WaitFor：重复运行这一步直到输出匹配，给出间隔与上限秒数。
    if ($st.ContainsKey('WaitFor')) {
      if ($act -cne 'run') { throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no 'WaitFor' (only a run step is repeated)" }
      $wf = $st.WaitFor
      if ($wf -isnot [hashtable] -or -not $wf.ContainsKey('Pattern')) { throw "board-checks: $Path ${Where}step '$($st.Name)' has a WaitFor without 'Pattern'" }
      foreach ($k in 'TimeoutSec', 'IntervalSec') {
        if ($wf.ContainsKey($k) -and "$($wf[$k])" -notmatch '^[1-9]\d*$') { throw "board-checks: $Path ${Where}step '$($st.Name)' WaitFor has $k '$($wf[$k])', want a positive integer" }
      }
      $null = [regex]::new($wf.Pattern)
    }
    # Share：一次运行的证据给同一批里几个切片判（规则见文件头“步骤键 Share”）。
    if ($st.ContainsKey('Share')) {
      if ($act -cne 'run') { throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no 'Share' (only the output of a run step is shared)" }
      $sh = $st['Share']
      if ($sh -isnot [string] -or -not $script:BoardName.IsMatch($sh) -or $sh.Length -gt 64) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Share '$sh', want a name of at most 64 lower-case letters, digits and '-', starting with a letter"
      }
      foreach ($k in 'WaitFor', 'AfterMatch') {
        if ($st.ContainsKey($k)) { throw "board-checks: $Path ${Where}step '$($st.Name)' has Share with ${k}: the wait belongs to this slice, so the run is not shared" }
      }
      if ($shares.ContainsKey($sh)) {
        throw "board-checks: $Path ${Where}steps '$($shares[$sh])' and '$($st.Name)' both have Share '$sh'; Share is for the steps of other slices, a check of this slice refers to the step itself"
      }
      $shares[$sh] = "$($st.Name)"
    }
    # SkipIf：按前面步骤 Capture 取到的值与 reg:/fact: 事实决定是否跳过这一步。
    if ($st.ContainsKey('SkipIf')) {
      Test-BoardSkipIfKey -Path $Path -Where $Where -Step $st
      foreach ($k in 'Value', 'Equals', 'Min', 'Max') {
        if (-not $st.SkipIf.ContainsKey($k)) { continue }
        foreach ($m in $script:BoardPlaceholder.Matches("$($st.SkipIf[$k])")) {
          $vn = $m.Groups[1].Value
          if (-not $priorCaps.ContainsKey($vn)) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' SkipIf refers to the variable {$vn} in its $k, which no Capture of an earlier step defines"
          }
        }
      }
    }
    # Repeat：同一步骤按固定次数重复，要求写出次数的出处 Why。
    if ($st.ContainsKey('Repeat')) {
      Test-BoardRepeatKey -Path $Path -Where $Where -Step $st -Act $act
    }
    # Background：后台启动的 run 步骤，须由后续 Action = 'join' 步骤回收。
    if ($st.ContainsKey('Background')) {
      if ($st['Background'] -isnot [bool]) {
        $btype = if ($null -eq $st['Background']) { 'null' } else { $st['Background'].GetType().Name }
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Background '$($st['Background'])' ($btype), want `$true or `$false"
      }
      if ($st['Background']) {
        if ($act -cne 'run') {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which takes no Background = `$true (only Action 'run' can run in background)"
        }
        foreach ($ck in 'WaitFor', 'Capture', 'Share', 'Repeat', 'PerArch') {
          if ($st.ContainsKey($ck) -and $st[$ck]) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' has Background = `$true with ${ck}: a background step cannot combine with $ck"
          }
        }
        $bgSteps["$($st.Name)"] = $st
        $openBg["$($st.Name)"] = $st
      }
    }
    # Action = 'join'：等待并回收前面一个后台 run 步骤的输出与退出码。
    if ($act -ceq 'join') {
      foreach ($ck in 'Capture', 'WaitFor', 'Share', 'Repeat', 'Background') {
        if ($st.ContainsKey($ck)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'join', which takes no '$ck'"
        }
      }
      if (-not $st.ContainsKey('Target') -or $st['Target'] -isnot [string] -or -not "$($st.Target)".Trim()) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' is Action 'join' without 'Target' (the name of an earlier Background = `$true step)"
      }
      $tgt = "$($st.Target)"
      if (-not $bgSteps.ContainsKey($tgt)) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' joins Target '$tgt', which is not an earlier Background = `$true step"
      }
      if ($joinedBg.ContainsKey($tgt)) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' joins Target '$tgt', which was already joined by '$($joinedBg[$tgt])'"
      }
      if ($st.ContainsKey('TimeoutSec') -and "$($st.TimeoutSec)" -notmatch '^[1-9]\d*$') {
        throw "board-checks: $Path ${Where}step '$($st.Name)' has TimeoutSec '$($st.TimeoutSec)', want a positive integer"
      }
      if ($st.ContainsKey('Kill') -and $st['Kill'] -isnot [bool]) {
        $ktype = if ($null -eq $st['Kill']) { 'null' } else { $st['Kill'].GetType().Name }
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Kill '$($st['Kill'])' ($ktype), want `$true or `$false"
      }
      $joinedBg[$tgt] = "$($st.Name)"
      $openBg.Remove($tgt)
    }
    if (($act -ceq 'reboot' -or $act -ceq 'verifier-oneboot') -and $openBg.Count) {
      throw "board-checks: $Path ${Where}step '$($st.Name)' ($act) cannot run while background step(s) $(@($openBg.Keys) -join ', ') are still unjoined"
    }
    # Finally：无论前序步骤成败/超时/抛异常/中断都在切片 finally 路径必定执行的还原步。
    if ($st.ContainsKey('Finally')) {
      if ($st['Finally'] -isnot [bool]) {
        $ftype = if ($null -eq $st['Finally']) { 'null' } else { $st['Finally'].GetType().Name }
        throw "board-checks: $Path ${Where}step '$($st.Name)' has Finally '$($st['Finally'])' ($ftype), want `$true or `$false"
      }
      if ($st['Finally']) {
        if (@('window', 'verifier-oneboot', 'join', 'host-agent') -ccontains $act) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' is Action '$act', which cannot have Finally = `$true"
        }
        foreach ($ck in 'Background', 'Share', 'AfterMatch') {
          if ($st.ContainsKey($ck) -and $st[$ck]) {
            throw "board-checks: $Path ${Where}step '$($st.Name)' has Finally = `$true with ${ck}: a restore step runs unconditionally in finally"
          }
        }
        if ((Get-BoardPremises $st).Count) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has Finally = `$true with a Capture Premise: a restore step cannot abort earlier steps"
        }
      }
    }
    foreach ($cp in @(Get-BoardCaptureList $st)) {
      if ($cp -is [hashtable] -and $cp.ContainsKey('Name')) { $priorCaps["$($cp.Name)"] = 1 }
    }
    $steps[$st.Name] = $st
  }
  if ($openBg.Count) {
    throw "board-checks: $Path ${Where}background step(s) $(@($openBg.Keys) -join ', ') have no later Action = 'join' step"
  }
  if ($openHostAgents.Count) {
    throw "board-checks: $Path ${Where}host-agent start step(s) $(@($openHostAgents.Keys) -join ', ') have no later Action = 'host-agent' (Op = 'stop') step"
  }
  # 重复步骤展开为 '<步骤名>-1'…'<步骤名>-N'：不能与同切片里已有步骤重名。
  foreach ($st in @($Body.Steps)) {
    if ($null -eq $st -or -not $st.ContainsKey('Repeat')) { continue }
    $rc = [int]$st.Repeat.Count
    for ($k = 1; $k -le $rc; $k++) {
      $clash = "$($st.Name)-$k"
      if ($steps.ContainsKey($clash)) {
        throw "board-checks: $Path ${Where}step '$($st.Name)' repeats $rc times and clashes with the step named '$clash'"
      }
    }
  }
  $ids = @{}
  # Extract 的命名组只在逐项判（ForEach = '<Extract 名>'）时是判据的变量；不写 ForEach 的判据引用它，展开时是未知占位符，
  # 开发板上整片判 INVALID（12-15 第 4 波 KMD-RCV-ENG:x-t501-s3-two 的 suffix 判据写 {mask}，报
  # "unknown placeholder {mask}"）。载入时就停，写明该写的 ForEach；与步骤 Capture 同名的不算（Capture 的值是切片级变量）。
  $exVars = @{}
  foreach ($ex in @($Body['Extract'])) {
    if ($ex -isnot [hashtable]) { continue }
    foreach ($m in [regex]::Matches("$($ex['Pattern'])", '\(\?<([A-Za-z_][A-Za-z0-9_]*)>')) {
      if (-not $exVars.ContainsKey($m.Groups[1].Value)) { $exVars[$m.Groups[1].Value] = "$($ex['Name'])" }
    }
  }
  $capNames = @{}
  foreach ($st in @($Body.Steps)) { foreach ($cp in @(Get-BoardCaptureList $st)) { if ($cp -is [hashtable]) { $capNames["$($cp['Name'])"] = $true } } }
  foreach ($c in @($Body.Checks)) {
    if ($null -eq $c -or $c -isnot [hashtable] -or $c.ContainsKey('ForEach')) { continue }
    $exTexts = [Collections.Generic.List[object]]::new()
    foreach ($k in 'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response', 'Before', 'After') {
      if ($c.ContainsKey($k)) { $exTexts.Add([pscustomobject]@{ Key = $k; Text = "$($c[$k])" }) }
    }
    foreach ($e in @(Get-BoardNestedCheckTexts -Check $c)) { $exTexts.Add($e) }
    foreach ($e in $exTexts) {
      foreach ($m in $script:BoardPlaceholder.Matches($e.Text)) {
        $n = $m.Groups[1].Value
        if ($exVars.ContainsKey($n) -and -not $capNames.ContainsKey($n)) {
          throw "board-checks: $Path ${Where}check '$($c['Id'])' uses {$n} in $($e.Key), a variable of Extract '$($exVars[$n])' that only exists item by item: write ForEach = '$($exVars[$n])' on the check (or take the value with a Capture on the step)"
        }
      }
    }
  }
  foreach ($c in @($Body.Checks)) {
    if ($null -eq $c) { continue }
    foreach ($k in 'Id', 'Kind') { if (-not $c.ContainsKey($k)) { throw "board-checks: $Path ${Where}has a check without '$k'" } }
    # value 不读来源文件：它与 Min/Max/Equals 都比变量与事实，来源是开批时读到的事实与前面步骤取的变量。
    if ($c.Kind -cne 'value' -and -not $c.ContainsKey('From')) { throw "board-checks: $Path ${Where}has a check without 'From'" }
    if ($script:BoardKinds -cnotcontains $c.Kind) { throw "board-checks: $Path ${Where}check '$($c.Id)' has Kind '$($c.Kind)'" }
    if ($c.Kind -ceq 'klog-clean') {
      if (-not $c.From.EndsWith(':klog')) { throw "board-checks: $Path ${Where}check '$($c.Id)' is klog-clean, its From must end with ':klog'" }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'probe-result') {
      $spPr = Split-BoardFrom "$($c.From)"
      if ($spPr.Kind -ceq 'klog' -or $spPr.IsExtra) { throw "board-checks: $Path ${Where}check '$($c.Id)' is probe-result, its From must be a program output, not '$($spPr.Suffix)'" }
      # 只认布尔值：'false'、'no' 这类字符串转成布尔都是真，会把“不允许零通过”读成允许。
      if ($c.ContainsKey('AllowZeroPass') -and $c.AllowZeroPass -isnot [bool]) {
        $type = if ($null -eq $c.AllowZeroPass) { 'null' } else { $c.AllowZeroPass.GetType().Name }
        throw "board-checks: $Path ${Where}check '$($c.Id)' has AllowZeroPass '$($c.AllowZeroPass)' ($type), want `$true or `$false"
      }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'json-result') {
      # 结构化 RESULT-JSON 末行判定（配套 mesa/tests/common/rk_probe_json.h），避免手写正则误报。
      $spJr = Split-BoardFrom "$($c.From)"
      if ($spJr.Kind -ceq 'klog' -or $spJr.IsExtra) { throw "board-checks: $Path ${Where}check '$($c.Id)' is json-result, its From must be a program output, not '$($spJr.Suffix)'" }
      if ($c.ContainsKey('AllowZeroPass') -and $c.AllowZeroPass -isnot [bool]) {
        $type = if ($null -eq $c.AllowZeroPass) { 'null' } else { $c.AllowZeroPass.GetType().Name }
        throw "board-checks: $Path ${Where}check '$($c.Id)' has AllowZeroPass '$($c.AllowZeroPass)' ($type), want `$true or `$false"
      }
      if ($c.ContainsKey('Probe') -and ($c.Probe -isnot [string] -or -not "$($c.Probe)".Trim())) {
        throw "board-checks: $Path ${Where}check '$($c.Id)' has invalid Probe '$($c.Probe)', want a non-empty string"
      }
      foreach ($mk in 'MetricsMin', 'MetricsMax', 'MetricsEquals') {
        if ($c.ContainsKey($mk) -and $c[$mk] -isnot [hashtable]) {
          throw "board-checks: $Path ${Where}check '$($c.Id)' has $mk that is not a hashtable"
        }
      }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'value') {
      # 数值判定：Value 与 Min/Max/Equals 是算式（变量、事实、+ - * / 、ceil），按数值比较。三个界限键至少写一个。
      foreach ($k in 'Value', 'Min', 'Max', 'Equals') {
        if (-not $c.ContainsKey($k)) { continue }
        $v = $c[$k]
        if (($null -eq $v) -or $v -is [bool] -or $v -is [array] -or -not "$v".Trim()) {
          throw "board-checks: $Path ${Where}check '$($c.Id)' has $k '$v', want an expression such as '{after}-{before}'"
        }
      }
      if (-not $c.ContainsKey('Value')) { throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'value' without 'Value' (the expression to compare)" }
      if (-not ($c.ContainsKey('Min') -or $c.ContainsKey('Max') -or $c.ContainsKey('Equals'))) {
        throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'value' with none of Min, Max, Equals: say what it is compared with"
      }
      # 常数门槛（不引用 {变量}、也不是 0 或 1）要写 Source：门槛的出处。
      foreach ($k in 'Min', 'Max', 'Equals') {
        if (-not $c.ContainsKey($k) -or "$($c[$k])" -match '\{' -or "$($c[$k])".Trim() -in @('0', '1')) { continue }
        Test-BoardThresholdSource -Path $Path -Where $Where -Check $c -What "$k '$($c[$k])'"
      }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'latency') {
      # 时延：Start 与 End 各一个正则，Key 指定配对用的捕获组，MaxMs 是门槛，Source 写门槛的出处（必填）。
      foreach ($k in 'Start', 'End', 'Key', 'MaxMs', 'Source') {
        if (-not $c.ContainsKey($k)) { throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'latency' without '$k'" }
      }
      if ("$($c.MaxMs)" -notmatch '^[1-9]\d*$') { throw "board-checks: $Path ${Where}check '$($c.Id)' has MaxMs '$($c.MaxMs)', want a positive integer" }
      if ("$($c.Source)".Length -lt 8 -or -not "$($c.Source)".Trim()) {
        throw "board-checks: $Path ${Where}check '$($c.Id)' has Source '$($c.Source)': write where the MaxMs threshold comes from (a specification, a system timeout, or a product figure the maintainer set)"
      }
      $rxS = [regex]::new($c.Start); $rxE = [regex]::new($c.End)
      foreach ($rx in $rxS, $rxE) {
        if (@($rx.GetGroupNames()) -cnotcontains "$($c.Key)") {
          throw "board-checks: $Path ${Where}check '$($c.Id)' has Key '$($c.Key)', which is not a named group (?<$($c.Key)>…) of both Start and End"
        }
      }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'each') {
      # 逐事件：每条 Trigger 行都要在 WithinMs 内有同一个 Key 的 Response 行，事件数不少于 Min。
      foreach ($k in 'Trigger', 'Response', 'Key', 'WithinMs') {
        if (-not $c.ContainsKey($k)) { throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'each' without '$k'" }
      }
      if ("$($c.WithinMs)" -notmatch '^[1-9]\d*$') { throw "board-checks: $Path ${Where}check '$($c.Id)' has WithinMs '$($c.WithinMs)', want a positive integer" }
      Test-BoardThresholdSource -Path $Path -Where $Where -Check $c -What "WithinMs '$($c.WithinMs)'"
      if ($c.ContainsKey('Min') -and "$($c.Min)" -notmatch '^[1-9]\d*$') { throw "board-checks: $Path ${Where}check '$($c.Id)' has Min '$($c.Min)', want a positive integer" }
      $rxT = [regex]::new($c.Trigger); $rxR = [regex]::new($c.Response)
      foreach ($rx in $rxT, $rxR) {
        if (@($rx.GetGroupNames()) -cnotcontains "$($c.Key)") {
          throw "board-checks: $Path ${Where}check '$($c.Id)' has Key '$($c.Key)', which is not a named group (?<$($c.Key)>…) of both Trigger and Response"
        }
      }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'errors') {
      Test-BoardErrorsCheckKey -Path $Path -Where $Where -Check $c
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'order') {
      # 先后顺序：Before 与 After 为必填正则，不写 Pattern 也不写 Until；可选 Key 指名两边共有的命名捕获组。
      if ($c.ContainsKey('Pattern') -and "$($c['Pattern'])") {
        throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'order', which takes Before and After, not 'Pattern'"
      }
      foreach ($k in 'Before', 'After') {
        if (-not $c.ContainsKey($k) -or $c[$k] -isnot [string] -or -not "$($c[$k])".Trim()) {
          throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'order' without a non-empty '$k' regular expression"
        }
      }
      $rxB = [regex]::new(($script:BoardPlaceholder.Replace("$($c.Before)", 'x')))
      $rxA = [regex]::new(($script:BoardPlaceholder.Replace("$($c.After)", 'x')))
      if ($c.ContainsKey('Key')) {
        if ($c['Key'] -isnot [string] -or -not "$($c['Key'])".Trim()) {
          throw "board-checks: $Path ${Where}check '$($c.Id)' has Key '$($c['Key'])', want a non-empty named capture group"
        }
        foreach ($rx in $rxB, $rxA) {
          if (@($rx.GetGroupNames()) -cnotcontains "$($c.Key)") {
            throw "board-checks: $Path ${Where}check '$($c.Id)' has Key '$($c.Key)', which is not a named group (?<$($c.Key)>…) of both Before and After"
          }
        }
      }
      $c['Pattern'] = ''
    } elseif ($c.Kind -ceq 'all' -or $c.Kind -ceq 'any') {
      # 组合判定：Of 列若干子判据（match、absent、info、order、all、any），按 all / any 合并；不写 Pattern、Before、After、Key。
      if ($c.ContainsKey('Pattern') -and "$($c['Pattern'])") {
        throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind '$($c.Kind)', which takes Of, not 'Pattern'"
      }
      foreach ($k in 'Before', 'After', 'Key') {
        if ($c.ContainsKey($k)) { throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind '$($c.Kind)' with ${k}: write it in a nested check under Of" }
      }
      if (-not $c.ContainsKey('Of')) { throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind '$($c.Kind)' without 'Of' (the nested checks to combine)" }
      $null = Test-BoardNestedChecksKey -Path $Path -Where $Where -Owner "check '$($c.Id)'" -Of $c['Of']
      $c['Pattern'] = ''
    } elseif (-not $c.ContainsKey('Pattern')) { throw "board-checks: $Path ${Where}has a check without 'Pattern'" }
    if ($c.Kind -cne 'errors' -and $c.ContainsKey('Allow')) {
      throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind '$($c.Kind)' with Allow: only Kind 'errors' takes Allow"
    }
    if ($ids.ContainsKey($c.Id)) { throw "board-checks: $Path ${Where}has two checks with the id '$($c.Id)'" }
    $ids[$c.Id] = 1
    if ($c.Pattern) { $null = [regex]::new(($script:BoardPlaceholder.Replace($c.Pattern, 'x'))) }
    foreach ($k in 'Trigger', 'Response') { if ($c.ContainsKey($k)) { $null = [regex]::new(($script:BoardPlaceholder.Replace("$($c[$k])", 'x'))) } }
    Test-BoardRepeatModeKey -Path $Path -Where $Where -What "check '$($c.Id)'" -Obj $c -StepsByName $steps
  }
  # SkipWhen 的 Quote：一个正则，写错时读入即报错（成立时才用到它，等到上板才发现就晚了）。
  $quoteKey = {
    param($W, [string]$What)
    # Present 与 Absent 对全文匹配，^ 只锚在全文开头（控制台会话的步骤第一行是 BG-START）：要按行起首写 (?m)^。
    if ($W -is [hashtable]) {
      foreach ($k in 'Present', 'Absent') {
        foreach ($re in @($W[$k])) {
          if ("$re".StartsWith('^')) { throw "board-checks: $Path ${Where}$What has a SkipWhen $k /$re/: SkipWhen reads the whole text, so ^ anchors at its first line only; write (?m)^ to anchor at a line start" }
        }
      }
    }
    if (-not ($W -is [hashtable] -and $W.ContainsKey('Quote'))) { return }
    if ($W.Quote -isnot [string] -or -not $W.Quote) { throw "board-checks: $Path ${Where}$What has a SkipWhen with Quote '$($W.Quote)', want one regular expression" }
    try { $null = [regex]::new($W.Quote) } catch { throw "board-checks: $Path ${Where}$What has a SkipWhen with Quote /$($W.Quote)/, which is not a regular expression: $($_.Exception.Message)" }
  }
  # 范围（After、Until）与单项的 SkipWhen：写法错了读入即报错，不等到判定时才发现。
  $rangeKeys = {
    param([hashtable]$H, [string]$What, [bool]$SkipRange = $false)
    if (-not $SkipRange) {
      foreach ($k in 'After', 'Until') {
        if (-not $H.ContainsKey($k)) { continue }
        if ($H[$k] -isnot [string] -or -not $H[$k]) { throw "board-checks: $Path ${Where}$What has $k '$($H[$k])', want one regular expression" }
        try { $null = [regex]::new($H[$k]) } catch { throw "board-checks: $Path ${Where}$What has $k /$($H[$k])/, which is not a regular expression: $($_.Exception.Message)" }
      }
    }
    if ($H.ContainsKey('SkipWhen')) {
      $sw = $H.SkipWhen
      if ($sw -isnot [hashtable] -or -not $sw.ContainsKey('From') -or -not $sw.ContainsKey('Text')) {
        throw "board-checks: $Path ${Where}$What has a SkipWhen that is not @{ From; Present; Absent; Text }"
      }
      if (-not ($sw.ContainsKey('Present') -or $sw.ContainsKey('Absent'))) { throw "board-checks: $Path ${Where}$What has a SkipWhen with neither Present nor Absent" }
      & $quoteKey $sw $What
    }
  }
  foreach ($c in @($Body.Checks)) {
    if ($null -eq $c) { continue }
    if ($c.Kind -ceq 'order') {
      if ($c.ContainsKey('Until')) {
        throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind 'order' with Until: only match, absent, info and errors checks read a range"
      }
      & $rangeKeys $c "check '$($c.Id)'" $true
      continue
    }
    if (($c.ContainsKey('After') -or $c.ContainsKey('Until')) -and @('match', 'absent', 'info', 'errors') -cnotcontains "$($c.Kind)") {
      throw "board-checks: $Path ${Where}check '$($c.Id)' is Kind '$($c.Kind)' with After or Until: only match, absent, info and errors checks read a range"
    }
    & $rangeKeys $c "check '$($c.Id)'" $false
  }
  foreach ($e in @($Body['Extract'])) {
    if ($null -eq $e) { continue }
    foreach ($k in 'Name', 'Pattern') { if (-not $e.ContainsKey($k)) { throw "board-checks: $Path ${Where}has an extract without '$k'" } }
    # 来源二选一：From 读步骤的输出或内核日志，Rows 是写在判据文件里的参考表。
    if ($e.ContainsKey('From') -eq $e.ContainsKey('Rows')) { throw "board-checks: $Path ${Where}extract '$($e.Name)' needs exactly one of From and Rows" }
    if ($e.ContainsKey('Rows')) {
      $rows = @($e.Rows)
      if (-not $rows.Count -or @($rows | Where-Object { $_ -isnot [string] -or -not $_ }).Count) {
        throw "board-checks: $Path ${Where}extract '$($e.Name)' has Rows that are not a list of non-empty strings"
      }
      foreach ($k in 'After', 'Until', 'SkipWhen') { if ($e.ContainsKey($k)) { throw "board-checks: $Path ${Where}extract '$($e.Name)' has Rows with ${k}: a table has no source to cut or skip" } }
    }
    if ($e.ContainsKey('Join') -and -not $e.ContainsKey('On')) { throw "board-checks: $Path ${Where}extract '$($e.Name)' has Join without On" }
    # Premise 同 Capture 的写法：一句非空英文，进结果行的原文。Rows 是写在判据文件里的表，没有"读不到"可言。
    if ($e.ContainsKey('Premise')) {
      if ($e.ContainsKey('Rows')) { throw "board-checks: $Path ${Where}extract '$($e.Name)' has Rows with Premise: a table is always there, write Premise on an extract with From" }
      if ($e.Premise -isnot [string] -or "$($e.Premise)".Trim() -eq '' -or "$($e.Premise)".Length -gt 200) {
        throw "board-checks: $Path ${Where}extract '$($e.Name)' has Premise '$($e.Premise)', want one non-empty English sentence of at most 200 characters"
      }
    }
    & $rangeKeys $e "extract '$($e.Name)'"
    Test-BoardRepeatModeKey -Path $Path -Where $Where -What "extract '$($e.Name)'" -Obj $e -StepsByName $steps
  }
  foreach ($w in @($Body['SkipWhen'])) {
    if ($null -eq $w) { continue }
    foreach ($k in 'Id', 'From', 'Text') { if (-not $w.ContainsKey($k)) { throw "board-checks: $Path ${Where}has a SkipWhen entry without '$k'" } }
    & $quoteKey $w "SkipWhen '$($w.Id)'"
  }
  # 开关组首重启内核日志引用核对：restart.on:klog 需要 Restart = 'gpu-device' 的开关，reboot.on:klog 需要 Restart = 'reboot'。
  $swHasGpuRestart = @(@($Body['Switches']) | Where-Object { $null -ne $_ -and "$($_['Restart'])" -ceq 'gpu-device' }).Count -gt 0
  $swHasReboot = @(@($Body['Switches']) | Where-Object { $null -ne $_ -and "$($_['Restart'])" -ceq 'reboot' }).Count -gt 0
  $checkGroupFrom = {
    param([string]$FromVal, [string]$Owner)
    if ($FromVal -ceq 'restart.on' -or $FromVal -ceq 'reboot.on') {
      throw "board-checks: $Path ${Where}$Owner has From '$FromVal': group-start restart only provides kernel log, write '${FromVal}:klog'"
    }
    if ($FromVal -ceq 'restart.on:klog' -and -not $swHasGpuRestart) {
      throw "board-checks: $Path ${Where}$Owner has From 'restart.on:klog', which requires a Switches entry with Restart = 'gpu-device'"
    }
    if ($FromVal -ceq 'reboot.on:klog' -and -not $swHasReboot) {
      throw "board-checks: $Path ${Where}$Owner has From 'reboot.on:klog', which requires a Switches entry with Restart = 'reboot'"
    }
  }
  foreach ($c in @($Body.Checks)) {
    if ($null -eq $c) { continue }
    if ($c.ContainsKey('From')) { & $checkGroupFrom "$($c.From)" "check '$($c.Id)'" }
    if ($c['SkipWhen'] -is [hashtable] -and $c['SkipWhen'].ContainsKey('From')) { & $checkGroupFrom "$($c['SkipWhen'].From)" "check '$($c.Id)' SkipWhen" }
  }
  foreach ($e in @($Body['Extract'])) {
    if ($null -eq $e) { continue }
    if ($e.ContainsKey('From')) { & $checkGroupFrom "$($e.From)" "extract '$($e.Name)'" }
    if ($e['SkipWhen'] -is [hashtable] -and $e['SkipWhen'].ContainsKey('From')) { & $checkGroupFrom "$($e['SkipWhen'].From)" "extract '$($e.Name)' SkipWhen" }
  }
  foreach ($w in @($Body['SkipWhen'])) {
    if ($null -eq $w) { continue }
    if ($w.ContainsKey('From')) { & $checkGroupFrom "$($w.From)" "SkipWhen '$($w.Id)'" }
  }
  Test-BoardPreflightKey -Path $Path -Where $Where -Body $Body
  Test-BoardOnFailDumpKey -Path $Path -Where $Where -Body $Body
  Test-BoardDebugRerunKey -Path $Path -Where $Where -Body $Body -Steps $steps
  # 用窗口的切片要维护者在场：窗口里做的事只有人能完成，没写 Attended 时读入即报错（上板调度服务按 Attended 收不收它）。
  if (-not $Attended) {
    foreach ($st in @($Body.Steps)) {
      if ($null -eq $st -or "$($st['Action'])" -cne 'window') { continue }
      throw "board-checks: $Path ${Where}has the window step '$($st.Name)' but no 'Attended' (the maintainer does the operations in the window; write one English sentence on what)"
    }
  }
  # 判据里引用的 {名字} 必须是这个切片定义过的：Extract 的名字与它的捕获组、{#名字}、Capture 的名字、{arch}。
  # 写错名字时读入即报错，不等到上板判到那一条才发现（判到时抛异常会拖垮整次运行）。
  $def = @{ arch = 1 }
  $iterExtracts = @{}
  foreach ($e in @($Body['Extract'])) {
    if ($null -eq $e) { continue }
    if ($e.ContainsKey('Name')) { $def["$($e.Name)"] = 1; $def["#$($e.Name)"] = 1 }
    if ($e.ContainsKey('Pattern')) { foreach ($g in [regex]::new($e.Pattern).GetGroupNames()) { if ($g -notmatch '^\d+$') { $def[$g] = 1 } } }
    if ($e.ContainsKey('From') -and $null -ne (Get-BoardRepeatTarget $steps "$($e.From)") -and "$($e['Repeat'])" -cne 'all') {
      $iterExtracts["$($e.Name)"] = 1
    }
  }
  # Capture 的名字：同名的几项是同一个值的几种读数，只能写在同一步里（同一时刻的读数）。Capture 的 Pattern 里的
  # {名字} 只能引用前面步骤取到的值，或同一步里写在它前面、之后不再出现的名字：引用时那个值的几种读数都已取完。
  $capStep = @{}
  foreach ($st in @($Body.Steps)) {
    if ($null -eq $st -or -not $st['Capture']) { continue }
    $cps = @(Get-BoardCaptureList $st)
    for ($i = 0; $i -lt $cps.Count; $i++) {
      $nm = "$($cps[$i].Name)"
      if ($capStep.ContainsKey($nm) -and $capStep[$nm] -cne "$($st.Name)") {
        throw "board-checks: $Path ${Where}step '$($st.Name)' captures {$nm}, which the step '$($capStep[$nm])' captures too; the readings of one value are written in one step"
      }
      foreach ($m in $script:BoardPlaceholder.Matches("$($cps[$i].Pattern)")) {
        $ref = $m.Groups[1].Value
        $again = @($cps | Select-Object -Skip ($i + 1) | Where-Object { "$($_.Name)" -ceq $ref }).Count
        if ($ref -ceq $nm -or -not $capStep.ContainsKey($ref) -or $again) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' has a Capture of {$nm} whose Pattern refers to {$ref}, which no Capture before it defines completely"
        }
      }
      $capStep[$nm] = "$($st.Name)"
      $def[$nm] = 1
    }
  }
  # 核对 linkr-snap Judge 中引用的 {变量}（允许前面步骤 Capture 定义的变量）。
  foreach ($st in @($Body.Steps)) {
    if ($null -eq $st -or -not $st.ContainsKey('Judge') -or $st['Judge'] -isnot [hashtable]) { continue }
    $jg = $st['Judge']
    foreach ($jk in 'Target', 'Rgb', 'Rect', 'SrcSize', 'CenterRgb', 'Ref') {
      if (-not $jg.ContainsKey($jk)) { continue }
      foreach ($m in $script:BoardPlaceholder.Matches("$($jg[$jk])")) {
        $n = $m.Groups[1].Value
        if (-not $def.ContainsKey($n)) {
          throw "board-checks: $Path ${Where}step '$($st.Name)' Judge.$jk refers to the variable {$n}, which no Capture or Extract of the slice defines"
        }
      }
    }
    if ($jg.ContainsKey('Regions')) {
      foreach ($rg in @($jg['Regions'])) {
        if ($rg -isnot [hashtable]) { continue }
        foreach ($rk in 'Rect', 'Rgb') {
          if (-not $rg.ContainsKey($rk)) { continue }
          foreach ($m in $script:BoardPlaceholder.Matches("$($rg[$rk])")) {
            $n = $m.Groups[1].Value
            if (-not $def.ContainsKey($n)) {
              throw "board-checks: $Path ${Where}step '$($st.Name)' Judge.Regions.$rk refers to the variable {$n}, which no Capture or Extract of the slice defines"
            }
          }
        }
      }
    }
  }
  foreach ($c in @($Body.Checks)) {
    if ($null -eq $c) { continue }
    $allowIter = ($c.ContainsKey('From') -and $null -ne (Get-BoardRepeatTarget $steps "$($c.From)") -and "$($c['Repeat'])" -cne 'all') -or
      ($c.ContainsKey('ForEach') -and $iterExtracts.ContainsKey("$($c.ForEach)"))
    $phKeys = @(if ($c.Kind -ceq 'order') {
      'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response', 'Before', 'After'
    } else {
      'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response'
    })
    foreach ($k in $phKeys) {
      if (-not $c.ContainsKey($k)) { continue }
      foreach ($m in $script:BoardPlaceholder.Matches("$($c[$k])")) {
        $n = $m.Groups[1].Value
        if ($def.ContainsKey($n) -or ($n -ceq 'iter' -and $allowIter)) { continue }
        throw "board-checks: $Path ${Where}check '$($c.Id)' refers to the variable {$n} in its $k, which no Capture or Extract of the slice defines"
      }
    }
    foreach ($e in @(Get-BoardNestedCheckTexts -Check $c)) {
      foreach ($m in $script:BoardPlaceholder.Matches("$($e.Text)")) {
        $n = $m.Groups[1].Value
        if ($def.ContainsKey($n) -or ($n -ceq 'iter' -and $allowIter)) { continue }
        throw "board-checks: $Path ${Where}check '$($c.Id)' refers to the variable {$n} in its $($e.Key), which no Capture or Extract of the slice defines"
      }
    }
    if ($c.ContainsKey('Allow') -and $null -ne $c['Allow']) {
      foreach ($al in @($c['Allow'])) {
        if ($al -isnot [hashtable]) { continue }
        foreach ($mk in $script:BoardErrAllowMatchers) {
          if (-not $al.ContainsKey($mk)) { continue }
          foreach ($m in $script:BoardPlaceholder.Matches("$($al[$mk])")) {
            $n = $m.Groups[1].Value
            if ($def.ContainsKey($n) -or ($n -ceq 'iter' -and $allowIter)) { continue }
            throw "board-checks: $Path ${Where}check '$($c.Id)' refers to the variable {$n} in its Allow.$mk, which no Capture or Extract of the slice defines"
          }
        }
      }
    }
  }
}

# 切片或模块写的 Seconds（时长预算，秒）：没写时是缺省 60。写成别的由调用方读入时报错。
function Get-BoardSecondsValue([hashtable]$Body) {
  if ($Body -and $Body.ContainsKey('Seconds') -and "$($Body.Seconds)" -match '^[1-9]\d*$') { return [int]$Body.Seconds }
  $script:BoardSecondsDefault
}

# 核对 OnlyIfFail：一个切片名（小写字母、数字与 '-'）。写错时抛出异常，写出文件、切片与取值。
function Test-BoardOnlyIfFailKey([string]$Path, [string]$Where, [string]$Value) {
  if (-not $script:BoardName.IsMatch($Value)) {
    throw "board-checks: $Path ${Where}has OnlyIfFail '$Value', want the name of a slice of the same batch (lower-case letters, digits and '-')"
  }
}

# 核对切片键 RebootShare（规则见文件头）：名字同 Share 的写法；切片恰有一步 reboot 动作（它把步骤分成重启之前与之后
# 两段），没有 verifier-oneboot 步骤（它自己重启两次，合不进别人的重启），重启那一步不写 AfterMatch（合用的那一次重启
# 不等某一个切片的日志行）。写错时抛出异常，写出文件、切片与键。
function Test-BoardRebootShareKey([string]$Path, [string]$Where, [hashtable]$Body) {
  if (-not $Body.ContainsKey('RebootShare')) { return }
  $v = $Body['RebootShare']
  if ($v -isnot [string] -or -not $script:BoardName.IsMatch($v) -or $v.Length -gt 64) {
    throw "board-checks: $Path ${Where}has RebootShare '$v', want a name of at most 64 lower-case letters, digits and '-', starting with a letter"
  }
  $steps = @(@($Body['Steps']) | Where-Object { $_ -is [hashtable] })
  $rb = @($steps | Where-Object { "$($_['Action'])" -ceq 'reboot' })
  if ($rb.Count -ne 1) {
    throw "board-checks: $Path ${Where}has RebootShare and $($rb.Count) reboot step(s), want exactly one: the steps before it run before the shared reboot, the steps after it after"
  }
  $vf = @($steps | Where-Object { "$($_['Action'])" -ceq 'verifier-oneboot' })
  if ($vf.Count) { throw "board-checks: $Path ${Where}has RebootShare and the verifier-oneboot step '$($vf[0].Name)', which reboots the board twice on its own" }
  if ($rb[0].ContainsKey('AfterMatch')) {
    throw "board-checks: $Path ${Where}has RebootShare and an AfterMatch on its reboot step '$($rb[0].Name)': the shared reboot does not wait for a log line of one slice"
  }
  if ($rb[0].ContainsKey('SkipIf')) {
    throw "board-checks: $Path ${Where}has RebootShare and SkipIf on its reboot step '$($rb[0].Name)': the shared reboot cannot be skipped by one slice"
  }
  if ($rb[0].ContainsKey('Repeat')) {
    throw "board-checks: $Path ${Where}has RebootShare and Repeat on its reboot step '$($rb[0].Name)': a RebootShare slice has one shared reboot"
  }
  if ($rb[0]['Finally']) {
    throw "board-checks: $Path ${Where}has RebootShare and Finally = `$true on its reboot step '$($rb[0].Name)': the shared reboot cannot be a Finally step"
  }
  # 开机记录写在 <重启的步骤>-boot.txt：与它同名的步骤输出会与记录互相覆盖。
  $clash = @($steps | Where-Object { "$($_['Name'])" -ceq "$($rb[0].Name)-boot" })
  if ($clash.Count) {
    throw "board-checks: $Path ${Where}has RebootShare and a step named '$($clash[0].Name)': its output file would be the boot record of the reboot step '$($rb[0].Name)'"
  }
}

# 核对 OnFailDump 键（顶层或切片）：$true/$false/'default'，或转储步骤哈希表列表。
function Test-BoardOnFailDumpKey {
  param([string]$Path, [string]$Where, [hashtable]$Body)
  if (-not $Body.ContainsKey('OnFailDump')) { return }
  $raw = $Body['OnFailDump']
  if ($null -eq $raw) {
    throw "board-checks: $Path ${Where}has OnFailDump = null, want `$true, `$false, 'default' or a list of dump step hash tables"
  }
  if ($raw -is [bool]) { return }
  if ($raw -is [string]) {
    if ($raw -ceq 'default') { return }
    throw "board-checks: $Path ${Where}has OnFailDump '$raw', want `$true, `$false, 'default' or a list of dump step hash tables"
  }
  if ($raw -isnot [hashtable] -and $raw -isnot [array]) {
    throw "board-checks: $Path ${Where}has OnFailDump '$raw', want `$true, `$false, 'default' or a list of dump step hash tables"
  }
  $items = @($raw)
  if (-not $items.Count) {
    throw "board-checks: $Path ${Where}has an empty OnFailDump list (use `$false to disable or remove the key)"
  }
  $names = @{}
  $idx = 0
  foreach ($d in $items) {
    if ($d -isnot [hashtable]) {
      throw "board-checks: $Path ${Where}OnFailDump[$idx] is '$d', want a hash table @{ Name; Exe; Session; ... } or @{ Action = 'snapshot'|'drvlogs'|'default' }"
    }
    $act = if ($d.ContainsKey('Action')) { "$($d['Action'])" } elseif ($d.ContainsKey('Exe')) { 'run' } else { '' }
    if (-not $act -or $script:BoardDumpActions -cnotcontains $act) {
      throw "board-checks: $Path ${Where}OnFailDump[$idx] has Action '$act', want one of $($script:BoardDumpActions -join ', ')"
    }
    if ($act -ceq 'default') {
      foreach ($k in $d.Keys) {
        if ($k -cne 'Action') { throw "board-checks: $Path ${Where}OnFailDump[$idx] is Action 'default', which takes no '$k'" }
      }
      foreach ($defName in 'snapshot', 'drvlogs') {
        if ($names.ContainsKey($defName)) { throw "board-checks: $Path ${Where}OnFailDump has duplicate dump step name '$defName'" }
        $names[$defName] = 1
      }
      $idx++; continue
    }
    $allowed = @(switch -CaseSensitive ($act) {
        'run'      { 'Name', 'Action', 'Exe', 'Args', 'Session', 'Env', 'TimeoutSec' }
        'snapshot' { 'Name', 'Action', 'TimeoutSec' }
        'drvlogs'  { 'Name', 'Action', 'Streams', 'TimeoutSec' }
      })
    foreach ($k in $d.Keys) {
      if ($allowed -cnotcontains "$k") {
        throw "board-checks: $Path ${Where}OnFailDump[$idx] (Action '$act') has unknown key '$k', want only $($allowed -join ', ')"
      }
    }
    $nm = if ($d.ContainsKey('Name')) { "$($d['Name'])" } elseif ($act -cne 'run') { $act } else { '' }
    if (-not $nm -or -not $script:BoardName.IsMatch($nm)) {
      throw "board-checks: $Path ${Where}OnFailDump[$idx] has Name '$nm', want lower-case letters, digits and '-', starting with a letter"
    }
    if ($names.ContainsKey($nm)) {
      throw "board-checks: $Path ${Where}OnFailDump has duplicate dump step name '$nm'"
    }
    $names[$nm] = 1
    if ($d.ContainsKey('TimeoutSec') -and "$($d['TimeoutSec'])" -notmatch '^[1-9]\d*$') {
      throw "board-checks: $Path ${Where}OnFailDump '$nm' has TimeoutSec '$($d['TimeoutSec'])', want a positive integer"
    }
    if ($act -ceq 'run') {
      if (-not $d.ContainsKey('Exe') -or $d['Exe'] -isnot [string] -or -not $d['Exe'].Trim()) {
        throw "board-checks: $Path ${Where}OnFailDump '$nm' lacks a non-empty string 'Exe'"
      }
      if (-not $d.ContainsKey('Session') -or $script:BoardSessions -cnotcontains "$($d['Session'])") {
        throw "board-checks: $Path ${Where}OnFailDump '$nm' has Session '$($d['Session'])', want one of $($script:BoardSessions -join ', ')"
      }
      if ($d.ContainsKey('Env') -and $d['Env'] -isnot [hashtable]) {
        throw "board-checks: $Path ${Where}OnFailDump '$nm' has Env that is not a hash table"
      }
    } elseif ($act -ceq 'drvlogs' -and $d.ContainsKey('Streams')) {
      $stList = @($d['Streams'])
      if (-not $stList.Count) {
        throw "board-checks: $Path ${Where}OnFailDump '$nm' has an empty Streams list"
      }
      foreach ($st in $stList) {
        if ($script:BoardDrvLogStreams -cnotcontains "$st") {
          throw "board-checks: $Path ${Where}OnFailDump '$nm' has Streams entry '$st', want one of $($script:BoardDrvLogStreams -join ', ')"
        }
      }
    }
    $idx++
  }
}

# 核对 DebugRerun 键（切片级）：'<步骤名>' 或 @{ Step = '<步骤名>'; Args = @(…); Env = @{…}; TimeoutSec = <正整数> }。
function Test-BoardDebugRerunKey {
  param([string]$Path, [string]$Where, [hashtable]$Body, [hashtable]$Steps)
  if (-not $Body.ContainsKey('DebugRerun')) { return }
  $dr = $Body['DebugRerun']
  $stepName = ''
  if ($dr -is [string]) {
    $stepName = $dr
  } elseif ($dr -is [hashtable]) {
    $allowed = @('Step', 'Args', 'Env', 'TimeoutSec')
    foreach ($k in $dr.Keys) {
      if ($allowed -cnotcontains "$k") {
        throw "board-checks: $Path ${Where}DebugRerun has unknown key '$k', want only $($allowed -join ', ')"
      }
    }
    if (-not $dr.ContainsKey('Step') -or $dr['Step'] -isnot [string] -or -not $dr['Step'].Trim()) {
      throw "board-checks: $Path ${Where}DebugRerun lacks a non-empty string 'Step'"
    }
    $stepName = $dr['Step']
    if ($dr.ContainsKey('Args')) {
      foreach ($a in @($dr['Args'])) {
        if ($null -eq $a -or $a -isnot [string]) {
          throw "board-checks: $Path ${Where}DebugRerun Args entries must be strings"
        }
      }
    }
    if ($dr.ContainsKey('Env') -and $dr['Env'] -isnot [hashtable]) {
      throw "board-checks: $Path ${Where}DebugRerun Env must be a hash table"
    }
    if ($dr.ContainsKey('TimeoutSec') -and "$($dr['TimeoutSec'])" -notmatch '^[1-9]\d*$') {
      throw "board-checks: $Path ${Where}DebugRerun has TimeoutSec '$($dr['TimeoutSec'])', want a positive integer"
    }
  } else {
    throw "board-checks: $Path ${Where}has DebugRerun '$dr', want a step name string or @{ Step = '<name>'; Args = @(…); Env = @{…}; TimeoutSec = <n> }"
  }
  if (-not $stepName -or -not $Steps.ContainsKey($stepName)) {
    throw "board-checks: $Path ${Where}DebugRerun names step '$stepName', which is not in Steps"
  }
  $target = $Steps[$stepName]
  $act = if ($target.ContainsKey('Action')) { "$($target['Action'])" } else { 'run' }
  if ($act -cne 'run') {
    throw "board-checks: $Path ${Where}DebugRerun names step '$stepName' (Action '$act'), want an Action 'run' step"
  }
}

# 核对 Preflight 键（顶层或切片的）：一组步骤与判定，整批最先运行，不过时它护着的切片不运行。# 只认 Steps 与 Checks 两个键；它读前提，不做操作窗口，所以不接受 window 步骤（写在那里读入报错）。
function Test-BoardPreflightKey {
  param([string]$Path, [string]$Where, [hashtable]$Body)
  if (-not $Body.ContainsKey('Preflight')) { return }
  $pf = $Body['Preflight']
  if ($pf -isnot [hashtable]) {
    $type = if ($null -eq $pf) { 'null' } else { $pf.GetType().Name }
    throw "board-checks: $Path ${Where}has 'Preflight' = '$pf' ($type), want @{ Steps = @(…); Checks = @(…) }"
  }
  foreach ($k in $pf.Keys) {
    if (@('Steps', 'Checks') -cnotcontains "$k") {
      throw "board-checks: $Path ${Where}has Preflight key '$k', want only Steps and Checks"
    }
  }
  if (-not $pf.ContainsKey('Checks')) { throw "board-checks: $Path ${Where}has a Preflight without 'Checks' (the premises it judges)" }
  foreach ($st in @($pf['Steps'])) {
    if ($null -ne $st -and "$($st['Action'])" -ceq 'window') {
      throw "board-checks: $Path ${Where}Preflight step '$($st.Name)' is a window: a premise is read before the batch, not performed with the maintainer"
    }
    if ($st -is [hashtable] -and $st.ContainsKey('Share')) {
      throw "board-checks: $Path ${Where}Preflight step '$($st.Name)' has Share: a premise is read for the slices it guards, its run is not shared"
    }
    if ($st -is [hashtable] -and $st.ContainsKey('Repeat')) {
      throw "board-checks: $Path ${Where}Preflight step '$($st.Name)' has Repeat: a premise reads the current state once before the batch"
    }
    if ($st -is [hashtable] -and ($st['Background'] -or "$($st['Action'])" -ceq 'join')) {
      throw "board-checks: $Path ${Where}Preflight step '$($st.Name)' cannot use Background or Action 'join': a premise runs synchronously before the batch"
    }
    if ($st -is [hashtable] -and "$($st['Action'])" -ceq 'host-agent') {
      throw "board-checks: $Path ${Where}Preflight step '$($st.Name)' cannot use Action 'host-agent': a premise runs synchronously before the batch"
    }
    if ($st -is [hashtable] -and $st['Finally']) {
      throw "board-checks: $Path ${Where}Preflight step '$($st.Name)' cannot have Finally = `$true: a premise only reads state"
    }
  }
  # 步骤与判据按切片的口径核对；画面、包与 Source 与前提无关。
  Test-BoardSliceBody -Path $Path -Where "${Where}Preflight " -Body @{ Steps = $pf['Steps']; Checks = $pf['Checks'] } -Visible 'none'
}

# 核对 Needs / Requires 键（顶层或切片）：每项须是哈希表，含 Fact、Text（非空单行字符串），以及 Min、Max、Equals
# 至少一项；Needs 另可写 Unmet = 'SKIP' | 'INVALID'（缺省 'SKIP'），Requires 不写 Unmet（不满足一律判 INVALID）。
function Test-BoardNeedsKey([string]$Path, [string]$Where, [hashtable]$Body) {
  foreach ($key in 'Needs', 'Requires') {
    if (-not $Body.ContainsKey($key)) { continue }
    $raw = $Body[$key]
    if ($null -eq $raw) { continue }
    $allowed = @(if ($key -ceq 'Needs') { 'Fact', 'Text', 'Min', 'Max', 'Equals', 'Unmet' } else { 'Fact', 'Text', 'Min', 'Max', 'Equals' })
    foreach ($it in @($raw)) {
      if ($null -eq $it) { continue }
      if ($it -isnot [hashtable]) {
        throw "board-checks: $Path ${Where}has a $key entry that is not a hash table @{ ... }"
      }
      foreach ($k in $it.Keys) {
        if ($allowed -cnotcontains "$k") {
          $hint = if ($key -ceq 'Requires' -and "$k" -ceq 'Unmet') { ' (Requires always yields INVALID when unmet; use Needs for SKIP)' } else { '' }
          throw "board-checks: $Path ${Where}$key entry has unknown key '$k'$hint; want $($allowed -join ', ')"
        }
      }
      foreach ($req in 'Fact', 'Text') {
        if (-not $it.ContainsKey($req) -or $it[$req] -isnot [string] -or -not $it[$req].Trim() -or $it[$req] -match '[\r\n]') {
          throw "board-checks: $Path ${Where}$key entry lacks a non-empty single-line '$req'"
        }
      }
      if (-not ($it.ContainsKey('Min') -or $it.ContainsKey('Max') -or $it.ContainsKey('Equals'))) {
        throw "board-checks: $Path ${Where}$key entry for '$($it.Fact)' must set at least one of Min, Max, Equals"
      }
      foreach ($bk in 'Min', 'Max') {
        if ($it.ContainsKey($bk) -and ($null -eq $it[$bk] -or $null -eq (ConvertTo-BoardNumber "$($it[$bk])"))) {
          throw "board-checks: $Path ${Where}$key entry for '$($it.Fact)' has $bk '$($it[$bk])', want a number"
        }
      }
      if ($it.ContainsKey('Equals') -and ($null -eq $it['Equals'] -or "$($it['Equals'])" -match '[\r\n]')) {
        throw "board-checks: $Path ${Where}$key entry for '$($it.Fact)' has an invalid Equals value"
      }
      if ($it.ContainsKey('Unmet')) {
        $u = $it['Unmet']
        if ($u -isnot [string] -or @('SKIP', 'INVALID') -cnotcontains $u) {
          throw "board-checks: $Path ${Where}Needs entry for '$($it.Fact)' has Unmet '$u', want 'SKIP' or 'INVALID'"
        }
      }
    }
  }
}

# 读入一份判据文件并核对必需的键。写错时抛出异常，写出文件与键。
# 返回的哈希表另有 File、IsTemplate 与 Slices：Slices 的每一项是一个切片，带齐判定与运行用的键（Module、Title、
# Minutes、Visible、Needs、Requires、Switches、Steps、Extract、SkipWhen、Checks、File、Paths；写了时还有 RebootShare），另加：
#   Schema   文件的版本
#   Slice    切片名；第 1 版为 all
#   Key      '<文档号>:<切片名>'，即问题单的 board_check 与 summary.json 的 module、slice
#   Prefix   结果行编号的前缀：第 1 版为 '<文档号>'，第 2 版为 '<文档号>:<切片名>'
#   Dir      证据目录下的相对目录：第 1 版为 '<文档号>'，第 2 版为 '<文档号>\<切片名>'
#   Tag      板上步骤脚本与输出文件名的前缀：第 1 版为 '<文档号>'，第 2 版为 '<文档号>.<切片名>'
function Import-BoardSpec {
  param([Parameter(Mandatory)][string]$Path)
  # PowerShell 把数据文件当脚本块读，脚本块的语句数有上限，判据文件随切片增加会撞上。
  # 7.2 起 Import-PowerShellDataFile 有 -SkipLimitCheck 可以绕开；旧版本没有这个参数，按原样读。
  $s = if ((Get-Command Import-PowerShellDataFile).Parameters.ContainsKey('SkipLimitCheck')) {
    Import-PowerShellDataFile -LiteralPath $Path -SkipLimitCheck
  } else {
    Import-PowerShellDataFile -LiteralPath $Path
  }
  foreach ($k in 'Schema', 'Module', 'Title', 'Minutes', 'Visible') {
    if (-not $s.ContainsKey($k)) { throw "board-checks: $Path lacks the key '$k'" }
  }
  if (@(1, 2) -notcontains $s.Schema) { throw "board-checks: $Path has Schema $($s.Schema), this library reads 1 and 2" }
  if ($script:BoardVisible -cnotcontains $s.Visible) {
    throw "board-checks: $Path has Visible '$($s.Visible)', want one of $($script:BoardVisible -join ', ')"
  }
  $mod = "$($s.Module)"
  $tpl = ($mod -ceq '{{doc}}')
  $s['IsTemplate'] = $tpl
  $s['File'] = $Path
  # 档位可以写在第 1 版的顶层与第 2 版的顶层（缺省）与切片里：先核对顶层的写法。
  Test-BoardPackageKey -Path $Path -Where '' -Body $s
  # 时长预算 Seconds 与 OnlyIfFail 也可以写在顶层，作为各切片的缺省（同 Minutes、Visible）。
  foreach ($k in 'Seconds') {
    if ($s.ContainsKey($k) -and "$($s[$k])" -notmatch '^[1-9]\d*$') {
      throw "board-checks: $Path has $k '$($s[$k])', want a positive integer (the time budget of the slice in seconds)"
    }
  }
  if ($s.ContainsKey('OnlyIfFail')) { Test-BoardOnlyIfFailKey -Path $Path -Where '' -Value "$($s.OnlyIfFail)" }
  # 合用整板重启由每个切片自己声明：写在顶层时作者会以为全部切片都合用，读入报错。
  if ($s.ContainsKey('RebootShare')) {
    throw "board-checks: $Path has RebootShare at the top level; it is a key of a Schema 2 slice, each slice says itself that its reboot may be shared"
  }
  if ($s.Schema -eq 2 -and $s.ContainsKey('DebugRerun')) {
    throw "board-checks: $Path has DebugRerun at the top level; with Schema 2 it belongs in a slice (step names belong to each slice)"
  }
  if ($s.Schema -eq 2) { Test-BoardOnFailDumpKey -Path $Path -Where '' -Body $s }
  if ($s.Schema -eq 1) {
    foreach ($k in 'Steps', 'Checks') { if (-not $s.ContainsKey($k)) { throw "board-checks: $Path lacks the key '$k'" } }
    if ($s.ContainsKey('Slices')) { throw "board-checks: $Path has Slices, which needs Schema = 2" }
    Test-BoardNeedsKey -Path $Path -Where '' -Body $s
    Test-BoardSliceBody -Path $Path -Where '' -Body $s -Visible "$($s.Visible)" -HasScreen:($s.ContainsKey('Screen')) -Attended "$($s['Attended'])"
    $one = @{} + $s
    # 两个键总是有：没写时空串，调用方不必先问有没有。
    foreach ($k in 'Attended', 'Screen') { if (-not $one.ContainsKey($k)) { $one[$k] = '' } }
    # Parts 与 Package 也总是有：第 1 版的整份文件是那一个切片，两个键写在顶层。
    $one['Parts'] = @(@($s['Parts']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })
    $one['Package'] = "$(if ($s.ContainsKey('Package')) { $s.Package } else { 'base' })"
    $one['Needs'] = @(@($s['Needs']) | Where-Object { $null -ne $_ })
    $one['Requires'] = @(@($s['Requires']) | Where-Object { $null -ne $_ })
    # 时长预算与 OnlyIfFail 同样总是有：没写时 60 秒、空串。
    $one['Seconds'] = Get-BoardSecondsValue $s
    $one['OnlyIfFail'] = "$($s['OnlyIfFail'])"
    $one['Slice'] = $script:BoardV1Slice
    $one['Key'] = "${mod}:$($script:BoardV1Slice)"
    $one['Prefix'] = $mod
    $one['Dir'] = $mod
    $one['Tag'] = $mod
    $s['Slices'] = @($one)
    return $s
  }
  if (-not $s.ContainsKey('Slices')) { throw "board-checks: $Path lacks the key 'Slices' (Schema 2 puts the steps and checks into slices)" }
  # Parts 只写在切片里：顶层写了它会被忽略，作者会以为切片都带上了那些部分，所以这里读入报错。
  foreach ($k in 'Switches', 'Steps', 'Extract', 'SkipWhen', 'Checks', 'Parts') {
    if ($s.ContainsKey($k)) { throw "board-checks: $Path has '$k' at the top level; with Schema 2 it belongs in a slice" }
  }
  # 顶层的 Attended 与 Screen 是各切片的缺省：只核对写法，必写与否按每个切片的有效 Visible 判。
  Test-BoardNoteText -Path $Path -Where '' -Body $s
  # 顶层的 Preflight 是这一份文件各切片共用的前提：整批最先运行一次，结果归属它护着的每一个切片。
  Test-BoardPreflightKey -Path $Path -Where '' -Body $s
  Test-BoardNeedsKey -Path $Path -Where '' -Body $s
  $list = [Collections.Generic.List[hashtable]]::new()
  $names = @{}
  foreach ($sl in @($s.Slices)) {
    if ($sl -isnot [hashtable]) { throw "board-checks: $Path has a slice that is not a hash table @{ … }" }
    if (-not $sl.ContainsKey('Name')) { throw "board-checks: $Path has a slice without 'Name'" }
    $n = "$($sl.Name)"
    if (-not ($script:BoardName.IsMatch($n) -or ($tpl -and $script:BoardTemplateKey.IsMatch($n)))) {
      throw "board-checks: $Path slice name '$n' must be lower-case letters, digits and '-', starting with a letter"
    }
    if ($names.ContainsKey($n)) { throw "board-checks: $Path has two slices named '$n'" }
    $names[$n] = 1
    foreach ($k in 'Steps', 'Checks') { if (-not $sl.ContainsKey($k)) { throw "board-checks: $Path slice '$n' lacks the key '$k'" } }
    if ($sl.ContainsKey('Visible') -and $script:BoardVisible -cnotcontains $sl.Visible) {
      throw "board-checks: $Path slice '$n' has Visible '$($sl.Visible)', want one of $($script:BoardVisible -join ', ')"
    }
    # 画面档、Attended 与 Screen 是切片自己的，没写时取模块的。
    $vis = "$(if ($sl.ContainsKey('Visible')) { $sl.Visible } else { $s.Visible })"
    $hasScreen = $sl.ContainsKey('Screen') -or $s.ContainsKey('Screen')
    $att = "$(if ($sl.ContainsKey('Attended')) { $sl.Attended } elseif ($s.ContainsKey('Attended')) { $s.Attended } else { '' })"
    Test-BoardNeedsKey -Path $Path -Where "slice '$n' " -Body $sl
    Test-BoardSliceBody -Path $Path -Where "slice '$n' " -Body $sl -Visible $vis -HasScreen:$hasScreen -Attended $att
    # 时长预算与 OnlyIfFail 核对写法；没写时取模块的，再没有时是 60 秒与空串。
    if ($sl.ContainsKey('Seconds') -and "$($sl.Seconds)" -notmatch '^[1-9]\d*$') {
      throw "board-checks: $Path slice '$n' has Seconds '$($sl.Seconds)', want a positive integer (the time budget in seconds)"
    }
    if ($sl.ContainsKey('OnlyIfFail')) { Test-BoardOnlyIfFailKey -Path $Path -Where "slice '$n' " -Value "$($sl.OnlyIfFail)" }
    Test-BoardRebootShareKey -Path $Path -Where "slice '$n' " -Body $sl
    $one = @{
      Schema = 2; Module = $mod; Title = $s.Title; File = $Path; IsTemplate = $tpl
      Minutes = $(if ($sl.ContainsKey('Minutes')) { $sl.Minutes } else { $s.Minutes })
      Seconds = $(if ($sl.ContainsKey('Seconds')) { [int]$sl.Seconds } else { Get-BoardSecondsValue $s })
      OnlyIfFail = "$(if ($sl.ContainsKey('OnlyIfFail')) { $sl.OnlyIfFail } else { $s['OnlyIfFail'] })"
      Visible = $vis
      Attended = $att
      Screen = "$(if ($sl.ContainsKey('Screen')) { $sl.Screen } elseif ($s.ContainsKey('Screen')) { $s.Screen } else { '' })"
      Needs = @(@($s['Needs']) + @($sl['Needs']) | Where-Object { $null -ne $_ })
      Requires = @(@($s['Requires']) + @($sl['Requires']) | Where-Object { $null -ne $_ })
      Slice = $n; Key = "${mod}:$n"; Prefix = "${mod}:$n"; Dir = "$mod\$n"; Tag = "$mod.$n"
    }
    foreach ($k in 'Switches', 'Steps', 'Extract', 'SkipWhen', 'Checks', 'RebootShare', 'DebugRerun') { if ($sl.ContainsKey($k)) { $one[$k] = $sl[$k] } }
    if ($sl.ContainsKey('OnFailDump')) { $one['OnFailDump'] = $sl['OnFailDump'] }
    elseif ($s.ContainsKey('OnFailDump')) { $one['OnFailDump'] = $s['OnFailDump'] }
    # Preflight 是切片自己的；模块顶层的 Preflight 由调用方按模块取一次（Get-BoardPreflightJobs）。
    if ($sl.ContainsKey('Preflight')) { $one['Preflight'] = $sl['Preflight'] }
    if ($s.ContainsKey('Preflight')) { $one['ModulePreflight'] = $s['Preflight'] }
    # 包的部分写在切片里；档位写在切片里时只对它有效，没写时取顶层的，再没有时为 base。
    Test-BoardPackageKey -Path $Path -Where "slice '$n' " -Body $sl
    $one['Parts'] = @(@($sl['Parts']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })
    $one['Package'] = "$(if ($sl.ContainsKey('Package')) { $sl.Package } elseif ($s.ContainsKey('Package')) { $s.Package } else { 'base' })"
    if ($s.ContainsKey('Paths')) { $one['Paths'] = $s.Paths }
    $list.Add($one)
  }
  if ($list.Count -eq 0) { throw "board-checks: $Path has an empty Slices list" }
  $s['Slices'] = $list.ToArray()
  $s
}

# 一份判据文件对应的源码路径：Paths 键，或同目录 README.md“代码位置”一节表格第一列反引号里的路径。
function Get-BoardSpecPaths {
  param([Parameter(Mandatory)][hashtable]$Spec)
  if ($Spec.ContainsKey('Paths')) { return @($Spec.Paths | ForEach-Object { "$_".Replace('\', '/') }) }
  $readme = Join-Path (Split-Path $Spec.File -Parent) 'README.md'
  if (-not (Test-Path -LiteralPath $readme)) { return @() }
  $out = [Collections.Generic.List[string]]::new()
  $on = $false
  foreach ($line in [IO.File]::ReadAllLines($readme)) {
    if ($line -match '^##\s') { $on = ($line -match '^##\s+代码位置\s*$'); continue }
    if (-not $on -or $line -notmatch '^\|([^|]*)\|') { continue }
    # 第一列可以写多个文件，各自在一对反引号里。
    foreach ($m in [regex]::Matches($Matches[1], '`([^`]+)`')) { $out.Add($m.Groups[1].Value.Replace('\', '/')) }
  }
  $out.ToArray()
}

# 按改动的路径选判据文件。返回每份选中的判据与命中的第一条路径。路径以 / 结尾的是目录前缀。
function Select-BoardSpecs {
  param([Parameter(Mandatory)][AllowEmptyCollection()][hashtable[]]$Specs, [AllowEmptyCollection()][string[]]$Changed = @())
  $norm = @($Changed | ForEach-Object { $_.Trim().Replace('\', '/') } | Where-Object { $_ })
  foreach ($s in $Specs) {
    $hit = $null
    foreach ($p in (Get-BoardSpecPaths $s)) {
      foreach ($c in $norm) {
        $same = if ($p.EndsWith('/')) { $c.StartsWith($p, [StringComparison]::OrdinalIgnoreCase) } else { $c -ieq $p }
        if ($same) { $hit = $c; break }
      }
      if ($hit) { break }
    }
    if ($hit) { [pscustomobject]@{ Spec = $s; Why = $hit } }
  }
}

# 核对所需条件（Needs 与 Requires）。返回 Verdict（空串表示满足）、Id（'needs' 或 'requires'）与 Text。
# 事实没有探测到时判 INVALID；条件不满足时：Requires 或 Unmet = 'INVALID' 的 Needs 判 INVALID（编号后缀 requires，
# 原文写事实名、期望与读到的值），其余 Needs 判 SKIP（编号后缀 needs）。
function Test-BoardNeeds {
  param([Parameter(Mandatory)][hashtable]$Spec, [Parameter(Mandatory)][hashtable]$Facts, [switch]$AllowFast)
  if ($Spec.Visible -ceq 'fast' -and -not $AllowFast) {
    return [pscustomobject]@{ Verdict = 'SKIP'; Id = 'needs'; Text = 'the picture changes fast (Visible = fast): run it by appointment only, with -AllowFast' }
  }
  $items = [Collections.Generic.List[object]]::new()
  foreach ($n in @($Spec['Needs'])) {
    if ($null -eq $n) { continue }
    $isReq = ($n.ContainsKey('Unmet') -and "$($n.Unmet)" -ceq 'INVALID')
    $items.Add([pscustomobject]@{ Entry = $n; IsReq = $isReq })
  }
  foreach ($n in @($Spec['Requires'])) {
    if ($null -eq $n) { continue }
    $items.Add([pscustomobject]@{ Entry = $n; IsReq = $true })
  }
  foreach ($it in $items) {
    $n = $it.Entry
    $isReq = $it.IsReq
    $id = if ($isReq) { 'requires' } else { 'needs' }
    if (-not $Facts.ContainsKey($n.Fact)) {
      $verb = if ($isReq) { 'required' } else { 'needed' }
      return [pscustomobject]@{ Verdict = 'INVALID'; Id = $id; Text = "the fact '$($n.Fact)' was not probed; ${verb}: $($n.Text)" }
    }
    $v = $Facts[$n.Fact]
    # 事实是列表时（例如 probe.arches），Min / Max 比的是项数。
    if ($v -is [array]) { $v = $v.Count }
    $ok = $true
    # 数值比较按 ConvertTo-BoardNumber 读：0x 十六进制与 absent 都认（注册表值 reg:<Scope>\<名> 就是这样），
    # 读不成数（unknown、yes、nokey）时按不满足处理，原文写读到的取值。
    if ($n.ContainsKey('Min')) {
      $num = ConvertTo-BoardNumber "$v"
      $minB = ConvertTo-BoardNumber "$($n.Min)"
      $ok = ($null -ne $num -and $null -ne $minB -and $num -ge $minB)
    }
    if ($ok -and $n.ContainsKey('Max')) {
      $num = ConvertTo-BoardNumber "$v"
      $maxB = ConvertTo-BoardNumber "$($n.Max)"
      $ok = ($null -ne $num -and $null -ne $maxB -and $num -le $maxB)
    }
    if ($ok -and $n.ContainsKey('Equals')) {
      $a = ConvertTo-BoardNumber "$v"; $b = ConvertTo-BoardNumber "$($n.Equals)"
      $ok = if ($null -ne $a -and $null -ne $b) { $a -eq $b } else { "$v" -ceq "$($n.Equals)" }
    }
    if (-not $ok) {
      if ($isReq) {
        $want = [Collections.Generic.List[string]]::new()
        if ($n.ContainsKey('Min')) { $want.Add("at least $($n.Min)") }
        if ($n.ContainsKey('Max')) { $want.Add("at most $($n.Max)") }
        if ($n.ContainsKey('Equals')) { $want.Add("$($n.Equals)") }
        $shown = if ($null -eq $v -or "$v" -eq '') { 'empty' } else { "$v" }
        return [pscustomobject]@{ Verdict = 'INVALID'; Id = 'requires'; Text = "requires: $($n.Text) (probed $($n.Fact) = $shown, want $($want -join ', '))" }
      }
      return [pscustomobject]@{ Verdict = 'SKIP'; Id = 'needs'; Text = "needs: $($n.Text) (probed $($n.Fact) = $v)" }
    }
  }
  [pscustomobject]@{ Verdict = ''; Id = ''; Text = '' }
}

# 一个 PerArch 步骤实际展开的架构：事实 probe.arches 与步骤的 Arches 的交集（没写 Arches 时是 probe.arches 全部）。
# 用逗号前置返回，调用方拿到的是列表而不是被拆开的元素。
function Get-BoardStepArchList([hashtable]$Step, [hashtable]$Facts) {
  $have = @(@($Facts['probe.arches']) | Where-Object { $_ } | ForEach-Object { "$_" })
  if ($Step.ContainsKey('Arches')) { $have = @($have | Where-Object { @($Step.Arches) -ccontains $_ }) }
  , $have
}

# 步骤实际展开的架构为空时 SKIP 行的原文（设计第 16.1 条）：这一步要的架构板上一个也没有。
function Format-BoardArchesSkip([hashtable]$Step, [hashtable]$Facts) {
  $have = @(@($Facts['probe.arches']) | Where-Object { $_ } | ForEach-Object { "$_" })
  "step $($Step.Name) runs on $(@($Step.Arches) -join ','), the package has probe architectures $(if ($have.Count) { $have -join ',' } else { 'none' })"
}

# 来源（判据或 Extract 的 From）写在带 Arches 的 PerArch 步骤上时，它只能取这个步骤实际展开的架构。返回 $null 表示不受
# 限制（来源不指向这样的步骤），否则返回 Arches（交集，可能为空）与 Skip（交集为空时的原文，设计第 16.1 条）。
function Get-BoardFromArches([hashtable]$Spec, [hashtable]$Facts, [string]$From) {
  foreach ($st in @($Spec.Steps)) {
    if ($null -eq $st -or -not $st['PerArch'] -or -not $st.ContainsKey('Arches')) { continue }
    if ($From.IndexOf("$($st.Name)-{arch}", [StringComparison]::Ordinal) -lt 0) { continue }
    return [pscustomobject]@{ Arches = (Get-BoardStepArchList $st $Facts); Skip = (Format-BoardArchesSkip $st $Facts) }
  }
  $null
}

# 板上实装包带了哪些部分：事实 package.parts（board-agent.ps1 的 probe 报出，逗号分隔）。返回 Known（读不到时为假）、
# Names（部分名，可能为空，表示 none）与 Raw（事实的原值，写进判定行）。事实缺这一项、为 unknown 或为空串时读不到。
function Get-BoardPackageParts([hashtable]$Facts) {
  $raw = if ($Facts.ContainsKey('package.parts')) { $Facts['package.parts'] } else { $null }
  if ($null -eq $raw) { return [pscustomobject]@{ Known = $false; Names = @(); Raw = 'unknown' } }
  if ($raw -is [array]) {
    $names = @(@($raw) | Where-Object { $_ } | ForEach-Object { "$_" } | Where-Object { $_ -cne 'none' })
    return [pscustomobject]@{ Known = $true; Names = $names; Raw = $(if ($names.Count) { $names -join ',' } else { 'none' }) }
  }
  $v = "$raw".Trim()
  if (-not $v -or $v -ceq 'unknown') { return [pscustomobject]@{ Known = $false; Names = @(); Raw = $(if ($v) { $v } else { 'unknown' }) } }
  $names = @($v -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -cne 'none' })
  [pscustomobject]@{ Known = $true; Names = $names; Raw = $(if ($names.Count) { $names -join ',' } else { 'none' }) }
}

# 板上的包是哪一档：版本号的第一段等于档位表的 DdiLevel（tools\build.ps1 出包时就核对这条规则，所以不必另加事实）。
# 版本为空或第一段对不上任何一档时返回 $null（unknown）。
function Get-BoardPackageVariant([string]$Version, $Tables = $null) {
  if ("$Version" -notmatch '^(\d+)\.') { return $null }
  $level = $Matches[1]
  if (-not $Tables) { $Tables = Get-BoardPackageTables }
  foreach ($v in @($Tables.Variants)) { if ($v.DdiLevel -ceq $level) { return $v } }
  $null
}

# 切片要的包与板上实装包的核对（文件头“包的部分与档位”一段）。返回 $null 表示可以运行，否则返回一行 INVALID：
#   Id 为 '<前缀>.package' 或 '<前缀>.parts'，档位先核对，档位不符时不再判部分；Parts 为空时不判部分。
# 版本未知（事实里没有包版本，例如回放旧证据又没有给 -PackageVersion）时判不出档位，不做这一项核对。
function Test-BoardSlicePackage {
  param([Parameter(Mandatory)][hashtable]$Spec, [Parameter(Mandatory)][hashtable]$Facts)
  $pre = Get-BoardPrefix $Spec
  $ver = "$(if ($Facts.ContainsKey('package.version')) { $Facts['package.version'] } else { '' })"
  if (-not $ver) { return $null }
  $mine = if ($Spec.ContainsKey('Package')) { "$($Spec.Package)" } else { 'base' }
  $tables = Get-BoardPackageTables
  $board = Get-BoardPackageVariant $ver $tables
  if ($mine -cne $script:BoardAnyPackage -and (-not $board -or $board.Name -cne $mine)) {
    $wantVariant = @($tables.Variants | Where-Object { $_.Name -ceq $mine })[0]
    $wantLevel = if ($wantVariant) { "$($wantVariant.DdiLevel).*" } else { '?' }
    return [pscustomobject]@{ Verdict = 'INVALID'; Id = "$pre.package"
      Text = "needs the $mine package (version $wantLevel), the board runs $ver ($(if ($board) { $board.Name } else { 'unknown' }))" }
  }
  $parts = @(@($Spec['Parts']) | Where-Object { $_ } | ForEach-Object { "$_" })
  if (-not $parts.Count) { return $null }
  $have = Get-BoardPackageParts $Facts
  $lack = @($parts | Where-Object { -not $have.Known -or $have.Names -cnotcontains $_ })
  if (-not $lack.Count) { return $null }
  [pscustomobject]@{ Verdict = 'INVALID'; Id = "$pre.parts"
    Text = "package $ver lacks part(s) $($lack -join ',') (build-info.txt profile line: parts $($have.Raw))" }
}

# 把步骤展开成实例：PerArch 的步骤在它实际展开的架构上各一个实例；带 Repeat 的步骤再按 1..Count 展开。
# 返回 Name、BaseName（去掉重复序号的部分）、Arch、Iter（不重复时 0，重复时 1..Count）、RepeatCount 与 Step。
# 实际展开的架构是事实 probe.arches 与步骤的 Arches 的交集；交集为空时不出实例（这一步不运行，运行器按
# Get-BoardStepSkips 出一行 SKIP）。
function Get-BoardStepInstances {
  param([Parameter(Mandatory)][hashtable]$Spec, [Parameter(Mandatory)][hashtable]$Facts)
  foreach ($st in @($Spec.Steps)) {
    if ($null -eq $st) { continue }
    $rep = if ($st['Repeat'] -is [hashtable] -and $st.Repeat.ContainsKey('Count')) { [int]$st.Repeat.Count } else { 0 }
    $bases = @(if ($st['PerArch']) {
        foreach ($a in (Get-BoardStepArchList $st $Facts)) { [pscustomobject]@{ Name = "$($st.Name)-$a"; Arch = "$a" } }
      } else {
        [pscustomobject]@{ Name = "$($st.Name)"; Arch = '' }
      })
    foreach ($b in $bases) {
      if ($rep -ge 2) {
        for ($k = 1; $k -le $rep; $k++) {
          [pscustomobject]@{ Name = "$($b.Name)-$k"; BaseName = $b.Name; Arch = $b.Arch; Iter = $k; RepeatCount = $rep; Step = $st }
        }
      } else {
        [pscustomobject]@{ Name = $b.Name; BaseName = $b.Name; Arch = $b.Arch; Iter = 0; RepeatCount = 0; Step = $st }
      }
    }
  }
}

# 实例去掉重复序号的基名：StrictMode 3.0 下兼容单测手写的只含 Name/Arch/Step 的实例对象。
function Get-BoardInstBaseName($Inst) {
  if ($null -ne $Inst -and $Inst.PSObject.Properties['BaseName'] -and $Inst.BaseName) { return "$($Inst.BaseName)" }
  "$($Inst.Name)"
}

# 一个切片里实际展开的架构为空的 PerArch 步骤：运行器对每一项出一行 SKIP，不运行这一步（设计第 16.1 条）。
# 返回 Name（步骤名）与 Text（SKIP 的原文）。来源是这一步的判据由 Invoke-BoardChecks 各出一行。
function Get-BoardStepSkips {
  param([Parameter(Mandatory)][hashtable]$Spec, [Parameter(Mandatory)][hashtable]$Facts)
  foreach ($st in @($Spec.Steps)) {
    if ($null -eq $st -or -not $st['PerArch'] -or -not $st.ContainsKey('Arches')) { continue }
    if ((Get-BoardStepArchList $st $Facts).Count) { continue }
    [pscustomobject]@{ Name = "$($st.Name)"; Text = (Format-BoardArchesSkip $st $Facts) }
  }
}

# 结果行编号的前缀：Import-BoardSpec 给出的切片带 Prefix；直接手写的判据哈希表（单测）用 Module。
function Get-BoardPrefix([hashtable]$Spec) { if ($Spec.ContainsKey('Prefix')) { "$($Spec.Prefix)" } else { "$($Spec.Module)" } }

# ---- 前提（Preflight）----

# 一份文件的 Preflight 变成一个可以交给执行层运行与判定层判定的“伪切片”：
#   Key、Prefix  '<文档号>.preflight'（模块的）或 '<文档号>:<切片名>.preflight'（切片的）
#   Dir          证据目录下的相对目录：preflight\<文档号> 或 preflight\<文档号>\<切片名>
#   Steps、Checks 原样；Needs 空；Package 为 any（前提与包档位无关）；Visible 为 none。
# 编号写进结果行，判据普查报告第 4 节：不满足项要在汇总里认得出是哪一条前提。
function New-BoardPreflightSpec {
  param([Parameter(Mandatory)][hashtable]$Spec, [ValidateSet('module', 'slice')][string]$Level = 'slice')
  # 切片的 Preflight 是它自己写的；模块顶层的在切片里记作 ModulePreflight（Import-BoardSpec 放的）。按 Level 只取
  # 对应的那一份：模块顶层写了、切片又写了自己的时，两份都要跑，模块的一份护着该模块各片，切片的一份只护这一片。
  # 先前不看 Level、先取切片的一份：一批里该模块排第一的切片有自己的前提时，模块那一份被它顶掉、一次也不跑
  # （DSP-HDMI-P0SW 的 takeover、VID-ENC-HMFT 的 d3d11-input 排第一时，sink 与模块前提都不判）。
  $pk = if ($Level -ceq 'module') { 'ModulePreflight' } else { 'Preflight' }
  $pf = if ($Spec.ContainsKey($pk) -and $Spec[$pk]) { $Spec[$pk] } else { $null }
  if (-not $pf) { throw "board-checks: the slice $($Spec.Key) has no $(if ($Level -ceq 'module') { 'module ' })Preflight to run" }
  $mod = "$($Spec.Module)"
  if ($Level -ceq 'module') { $key = "$mod.preflight"; $dir = "preflight\$mod" }
  else { $key = "$mod`:$($Spec.Slice).preflight"; $dir = "preflight\$mod\$($Spec.Slice)" }
  @{
    Schema = [int]$Spec.Schema; Module = $mod; Title = "$($Spec.Title)"; File = "$($Spec.File)"; IsTemplate = $false
    Minutes = 0; Seconds = $script:BoardSecondsDefault; OnlyIfFail = ''; Visible = 'none'; Attended = ''; Screen = ''
    Needs = @(); Requires = @(); Switches = @(); Extract = @(); SkipWhen = @()
    Steps = @($pf['Steps']); Checks = @($pf['Checks'])
    Parts = @(); Package = $script:BoardAnyPackage
    Slice = $(if ($Level -ceq 'module') { 'preflight' } else { "$($Spec.Slice).preflight" })
    Key = $key; Prefix = $key; Dir = $dir; Tag = $dir.Replace('\', '.')
  }
}

# 一批切片要跑的 Preflight，按运行次序：每个模块的顶层 Preflight 一次（护着这一批里该模块的全部切片），
# 每个切片自己的 Preflight 各一次。返回每项 Job：
#   Spec  伪切片（New-BoardPreflightSpec）；Keys  它的结果行与失败归属的切片（本批里的 Key，按选取次序）；
#   Label 写给人看的一句。
function Get-BoardPreflightJobs {
  param([AllowEmptyCollection()][object[]]$Items = @())
  $out = [Collections.Generic.List[object]]::new()
  $byModule = [ordered]@{}
  foreach ($it in $Items) {
    $s = $it.Spec
    if ($s.ContainsKey('Preflight') -and $s['Preflight']) {
      $out.Add([pscustomobject]@{ Spec = (New-BoardPreflightSpec $s 'slice'); Keys = [string[]]@($s.Key)
          Label = "the preflight of $($s.Key)" })
    }
    if (-not $byModule.Contains($s.Module)) { $byModule[$s.Module] = [Collections.Generic.List[object]]::new() }
    $byModule[$s.Module].Add($it)
  }
  # 模块的 Preflight 排在该模块的各切片 Preflight 之前：它读的是整批共用的前提。
  $mods = [Collections.Generic.List[object]]::new()
  foreach ($m in $byModule.Keys) {
    $first = $byModule[$m][0].Spec
    if (-not ($first.ContainsKey('ModulePreflight') -and $first['ModulePreflight'])) { continue }
    $mods.Add([pscustomobject]@{ Spec = (New-BoardPreflightSpec $first 'module')
        Keys = [string[]]@($byModule[$m] | ForEach-Object { $_.Spec.Key })
        Label = "the preflight of the module $m" })
  }
  @($mods) + @($out)
}

# Preflight 的结果行里不满足的那些：Ok 为假时 Unmet 是全部不过的项（FAIL、INVALID、SKIP 都算，前提没判成就是不过），
# Reason 是写进切片汇总的原因（'unmet premise: <判定项> <原文>'，多项以 '; ' 相接，纯英文避免控制台乱码），
# MatterLine 是整批停下时打印给维护者的那一行：缺什么、补齐后重跑（英文，与其余结果行同一口径）。
function Format-BoardPreflightFailure {
  param([AllowEmptyCollection()][object[]]$Results = @())
  $bad = @($Results | Where-Object { $null -ne $_ -and @('PASS', 'INFO') -cnotcontains $_.Verdict })
  if (-not $bad.Count) { return [pscustomobject]@{ Ok = $true; Unmet = @(); Reason = ''; MatterLine = '' } }
  $items = @($bad | ForEach-Object { "$($_.Id) $($_.Text)" })
  [pscustomobject]@{
    Ok = $false; Unmet = $bad
    Reason = $script:BoardPreflightReason + ($items -join '; ')
    MatterLine = 'PREFLIGHT: the batch stopped on unmet premise(s): ' + ($items -join '; ') + '; hook up what the premise needs and run the batch again'
  }
}

# 前提不过时哪些切片不运行（规则见文件头“前提”）。Entries 是前提的每一行与它护着的切片（Result、Keys：切片的
# Preflight 护着那一片，模块顶层的护着本批里该模块的各片，见 Get-BoardPreflightJobs）；Items 是本批的计划项（带 Spec）。
# 返回：
#   Ok          全部前提都过
#   Blocked     不运行的切片（按选取次序）：切片键 -> 写进它汇总的原因，只列护着它的那几条不满足项
#   Stop        整批停下：本批每个切片都在 Blocked 里。在场批次（有切片写了 Attended）任何一条不过即整批停下，
#               每个切片的原因列全部不满足项：维护者在场，补齐前提后整批重跑
#   MatterLine  打印给维护者的那一行：整批停下时同 Format-BoardPreflightFailure，否则写哪几片没跑、其余照跑
function Get-BoardPreflightOutcome {
  param([AllowEmptyCollection()][object[]]$Entries = @(), [AllowEmptyCollection()][object[]]$Items = @())
  $blocked = [ordered]@{}
  $all = Format-BoardPreflightFailure -Results @($Entries | ForEach-Object { $_.Result })
  if ($all.Ok) { return [pscustomobject]@{ Ok = $true; Stop = $false; Blocked = $blocked; MatterLine = '' } }
  $keys = @($Items | ForEach-Object { "$($_.Spec.Key)" })
  $attended = @($Items | Where-Object { "$($_.Spec['Attended'])" }).Count -gt 0
  foreach ($k in $keys) {
    $mine = if ($attended) { $all } else { Format-BoardPreflightFailure -Results @($Entries | Where-Object { @($_.Keys) -ccontains $k } | ForEach-Object { $_.Result }) }
    if (-not $mine.Ok) { $blocked[$k] = $mine.Reason }
  }
  $stop = $blocked.Count -ge $keys.Count
  $line = $all.MatterLine
  if (-not $stop) {
    $items = @($all.Unmet | ForEach-Object { "$($_.Id) $($_.Text)" }) -join '; '
    $line = "PREFLIGHT: $($blocked.Count) of $($keys.Count) slice(s) not run on unmet premise(s): $items; the other $($keys.Count - $blocked.Count) slice(s) run; hook up what the premise needs and run $(@($blocked.Keys) -join ', ') again"
  }
  [pscustomobject]@{ Ok = $false; Stop = $stop; Blocked = $blocked; MatterLine = $line }
}

# 一份切片要用到的注册表事实名（reg:<Scope>\<值名>）：Needs、Requires、Preflight、模块顶层的 Preflight（Import-BoardSpec
# 记作 ModulePreflight）与 value 判据的算式里提到的。
# 运行器开批时把它们一并读出来（board-exec.ps1 的 Get-BoardRegistryFact），Needs、Requires 与 Preflight 就能引用。
function Get-BoardRegistryFactNames {
  param([Parameter(Mandatory)][hashtable]$Spec)
  $texts = [Collections.Generic.List[string]]::new()
  foreach ($n in @(@($Spec['Needs']) + @($Spec['Requires']))) { if ($null -ne $n -and $n.ContainsKey('Fact')) { $texts.Add("$($n.Fact)") } }
  $premise = @()
  $pfSteps = @()
  foreach ($k in 'Preflight', 'ModulePreflight') {
    if ($Spec.ContainsKey($k) -and $Spec[$k]) {
      $premise += @($Spec[$k]['Checks'])
      $pfSteps += @($Spec[$k]['Steps'])
    }
  }
  $checks = @(@($Spec['Checks']) + $premise)
  foreach ($c in $checks) {
    if ($null -eq $c) { continue }
    foreach ($k in 'Fact', 'Value', 'Min', 'Max', 'Equals', 'Source', 'Text') {
      if ($c.ContainsKey($k)) { $texts.Add("$($c[$k])") }
    }
  }
  foreach ($st in @(@($Spec['Steps']) + $pfSteps)) {
    if ($null -eq $st -or $st['SkipIf'] -isnot [hashtable]) { continue }
    foreach ($k in 'Value', 'Min', 'Max', 'Equals') {
      if ($st.SkipIf.ContainsKey($k)) { $texts.Add("$($st.SkipIf[$k])") }
    }
  }
  $out = [Collections.Generic.List[string]]::new()
  foreach ($t in $texts) {
    foreach ($m in [regex]::Matches($t, 'reg:(?:Parameters|ClassKey)\\[A-Za-z0-9_.-]+')) {
      if (-not $out.Contains($m.Value)) { $out.Add($m.Value) }
    }
  }
  $out.ToArray()
}

# 一行 RESULT 自报的 exit 的原文；没有 exit 字段时返回 $null。Test-BoardProbeResult 判的也是这个字段。
#   合乎末行契约、计数之后紧跟 exit 的行（BoardResultCounts，例如 RESULT pass=74 fail=0 exit=0）取 exit 组。
#   其余写法（RESULT summary items=1 pass=0 fail=1 exit=1、RESULT cl pass=3 fail=0 exit=0、计数之间另有 partial=1
#   的 RESULT pass=28 fail=0 partial=1 exit=1）按词取：跳过开头不带等号的标签词（summary、cl），再跳过计数字段，
#   紧接其后的 exit=<值> 才是 exit 字段。之后的说明字段与引号内的文字不算：RESULT pass=3 fail=0 reason="child exit=0"
#   没有 exit 字段。
function Get-BoardResultExit([string]$Line) {
  $m = $script:BoardResultCounts.Match($Line)
  if ($m.Success -and $m.Groups['exit'].Success) { return $m.Groups['exit'].Value }
  $words = @($script:BoardResultWord.Matches($Line) | ForEach-Object Value | Select-Object -Skip 1)
  $i = 0
  while ($i -lt $words.Count -and -not $words[$i].Contains('=')) { $i++ }
  while ($i -lt $words.Count -and $script:BoardResultCount.IsMatch($words[$i]) -and -not $words[$i].StartsWith('exit=', [StringComparison]::Ordinal)) { $i++ }
  if ($i -lt $words.Count -and $words[$i].StartsWith('exit=', [StringComparison]::Ordinal)) { return $words[$i].Substring(5) }
  $null
}

# RESULT 之后进程以非 0 退出（规则见文件头 probe-result 的“进程退出码”）。返回一项不符的说明（英文），没有不符时返回空串。
# RESULT 行取最后一行；进程退出码取它之后最后一行 exit=<十进制整数>。
function Get-BoardExitMismatch {
  param([AllowEmptyCollection()][string[]]$Lines = @())
  $at = -1
  for ($i = $Lines.Count - 1; $i -ge 0; $i--) { if ($script:BoardResultHead.IsMatch($Lines[$i])) { $at = $i; break } }
  if ($at -lt 0) { return '' }
  $code = $null
  for ($i = $Lines.Count - 1; $i -gt $at; $i--) {
    $m = $script:BoardStepExit.Match($Lines[$i])
    if ($m.Success) { $code = $m.Groups['code'].Value; break }
  }
  if ($null -eq $code -or $code -match '^-?0+$') { return '' }
  $claim = Get-BoardResultExit $Lines[$at]
  $zero = ($null -eq $claim) -or ($claim -match '^-?0+$')
  if (-not $zero) {
    # 自报的 exit 不为 0、且与进程退出码相同：probe-result 已按 exit 不为 0 判 FAIL，match 的 Pattern 多半有意不看 exit，
    # 都不再核对。只认十进制整数（probe_result.h 以 %d 写出），按数值比较，exit=01 与 1 相同。
    $inv = [Globalization.CultureInfo]::InvariantCulture
    $sign = [Globalization.NumberStyles]::AllowLeadingSign
    $a = 0L; $b = 0L
    if ($claim -cmatch '^-?[0-9]+$' -and [long]::TryParse($claim, $sign, $inv, [ref]$a) -and
      [long]::TryParse($code, $sign, $inv, [ref]$b) -and $a -eq $b) { return '' }
  }
  # Windows 的异常退出码（例如访问违例 0xC0000005）以负的 32 位整数写出，另写十六进制便于对照。
  $n = 0
  $hex = if ([int]::TryParse($code, [ref]$n) -and $n -lt 0) { ' (0x{0:X8})' -f $n } else { '' }
  $said = if ($null -eq $claim) { 'without exit' } else { "with exit=$claim" }
  $want = if ($zero) { '0' } else { '0, or the exit on the RESULT line' }
  "process exit=$code$hex after the RESULT line $said (want $want)"
}

# ---- 结构化错误行解析与判定（Kind = 'errors' 与 probe-result 附带 ERR）----

# 拆解 k=v 键值序列（空格分隔；值含空格/引号/= 时双引号包裹，内部引号为 \"，其余反斜杠原样保留）。
# -StopAtBrace 为真时读到未加引号的 '}' 结束，且其后只许有空白（用于驱动日志句末的 {obj=...} 尾部）。
function ConvertFrom-BoardErrorFields {
  param([AllowEmptyString()][string]$Text = '', [switch]$StopAtBrace)
  $fields = [ordered]@{}
  $i = 0
  $len = $Text.Length
  $closed = $false
  while ($i -lt $len) {
    while ($i -lt $len -and [char]::IsWhiteSpace($Text[$i])) { $i++ }
    if ($i -ge $len) { break }
    if ($StopAtBrace -and $Text[$i] -ceq '}') {
      $i++
      while ($i -lt $len -and [char]::IsWhiteSpace($Text[$i])) { $i++ }
      if ($i -lt $len) { return [pscustomobject]@{ Ok = $false; Fields = $fields } }
      $closed = $true
      break
    }
    $ks = $i
    while ($i -lt $len) {
      $ch = $Text[$i]
      if (($ch -ge 'a' -and $ch -le 'z') -or ($ch -ge 'A' -and $ch -le 'Z') -or
        ($ch -ge '0' -and $ch -le '9') -or $ch -eq '_' -or $ch -eq '-' -or $ch -eq '.') {
        $i++
      } else { break }
    }
    if ($i -eq $ks -or $i -ge $len -or $Text[$i] -cne '=') {
      return [pscustomobject]@{ Ok = $false; Fields = $fields }
    }
    $key = $Text.Substring($ks, $i - $ks)
    $i++
    $val = ''
    if ($i -lt $len -and $Text[$i] -ceq '"') {
      $i++
      $sb = [Text.StringBuilder]::new()
      while ($i -lt $len) {
        $ch = $Text[$i]
        if ($ch -ceq '\' -and ($i + 1) -lt $len -and $Text[$i + 1] -ceq '"') {
          $null = $sb.Append('"')
          $i += 2
          continue
        }
        if ($ch -ceq '"') { $i++; break }
        $null = $sb.Append($ch)
        $i++
      }
      $val = $sb.ToString()
      if ($i -lt $len -and -not [char]::IsWhiteSpace($Text[$i]) -and (-not $StopAtBrace -or $Text[$i] -cne '}')) {
        return [pscustomobject]@{ Ok = $false; Fields = $fields }
      }
    } else {
      $vs = $i
      while ($i -lt $len -and -not [char]::IsWhiteSpace($Text[$i]) -and (-not $StopAtBrace -or $Text[$i] -cne '}')) { $i++ }
      $val = $Text.Substring($vs, $i - $vs)
    }
    $fields[$key] = $val
  }
  if ($StopAtBrace -and -not $closed) { return [pscustomobject]@{ Ok = $false; Fields = $fields } }
  [pscustomobject]@{ Ok = ($fields.Count -gt 0); Fields = $fields }
}

# 解析一行结构化错误/环境/跳过行（程序输出 ERR/ENV/SKIP <源> … 或驱动日志 E/W 级句末 {obj=…} 尾部）；不合格式返回 $null。
function ConvertFrom-BoardErrorLine {
  param([AllowEmptyString()][AllowNull()][string]$Line)
  if (-not $Line) { return $null }
  $s = $Line.TrimEnd()
  if (-not $s) { return $null }
  $c0 = $s[0]
  $endsBrace = $s.EndsWith('}')
  if ($c0 -cne 'E' -and $c0 -cne 'S' -and -not $endsBrace) { return $null }
  if ($c0 -ceq 'E' -or $c0 -ceq 'S') {
    $m = $script:BoardErrProgHead.Match($s)
    if ($m.Success) {
      $p = ConvertFrom-BoardErrorFields -Text $m.Groups['rest'].Value
      if (-not $p.Ok) { return $null }
      $f = $p.Fields
      if (-not ($f.Contains('obj') -or ($f.Contains('field') -and $f.Contains('got')))) { return $null }
      $rcKey = if ($f.Contains('rc')) { 'rc' } elseif ($f.Contains('st')) { 'st' } else { '' }
      return [pscustomobject]@{
        Kind        = $m.Groups['kind'].Value
        Source      = $m.Groups['src'].Value
        DriverLevel = ''
        IsDriver    = $false
        Case        = $(if ($f.Contains('case')) { "$($f['case'])" } else { '' })
        Obj         = $(if ($f.Contains('obj')) { "$($f['obj'])" } else { '' })
        Field       = $(if ($f.Contains('field')) { "$($f['field'])" } else { '' })
        Want        = $(if ($f.Contains('want')) { "$($f['want'])" } else { '' })
        Got         = $(if ($f.Contains('got')) { "$($f['got'])" } else { '' })
        Rc          = $(if ($rcKey) { "$($f[$rcKey])" } else { '' })
        RcKey       = $rcKey
        Basis       = $(if ($f.Contains('basis')) { "$($f['basis'])" } else { '' })
        Ctx         = $(if ($f.Contains('ctx')) { "$($f['ctx'])" } else { '' })
        Dump        = $(if ($f.Contains('dump')) { "$($f['dump'])" } else { '' })
        Fields      = $f
        Line        = $s
      }
    }
  }
  if (-not $endsBrace) { return $null }
  $lvl = ''; $msg = ''; $src = ''
  $dm = $script:BoardErrDrvKlog.Match($s)
  if ($dm.Success) {
    $lvl = $dm.Groups['lvl'].Value
    $msg = $dm.Groups['msg'].Value
  } else {
    $dm = $script:BoardErrDrvUmd.Match($s)
    if ($dm.Success) {
      $lvl = $dm.Groups['lvl'].Value
      $msg = $dm.Groups['msg'].Value
    } else {
      $dm = $script:BoardErrDrvBare.Match($s)
      if ($dm.Success) {
        $lvl = $dm.Groups['lvl'].Value
        $src = $dm.Groups['mod'].Value
        $msg = $dm.Groups['msg'].Value
      }
    }
  }
  if (-not $lvl) { return $null }
  if (-not $src -and $msg -cmatch '^(?<mod>[A-Za-z0-9_.-]+)(?::|\s|$)') { $src = $Matches['mod'] }
  $cands = @([regex]::Matches($msg, '(?:^|\s)\{(?=(?:case|obj|field|want|got)=)'))
  for ($ci = $cands.Count - 1; $ci -ge 0; $ci--) {
    $bracePos = $msg.IndexOf('{', $cands[$ci].Index)
    $tail = $msg.Substring($bracePos + 1)
    $p = ConvertFrom-BoardErrorFields -Text $tail -StopAtBrace
    if (-not $p.Ok) { continue }
    $f = $p.Fields
    if (-not ($f.Contains('obj') -or ($f.Contains('field') -and $f.Contains('got')))) { continue }
    $rcKey = if ($f.Contains('rc')) { 'rc' } elseif ($f.Contains('st')) { 'st' } else { '' }
    return [pscustomobject]@{
      Kind        = 'ERR'
      Source      = $src
      DriverLevel = $lvl
      IsDriver    = $true
      Case        = $(if ($f.Contains('case')) { "$($f['case'])" } else { '' })
      Obj         = $(if ($f.Contains('obj')) { "$($f['obj'])" } else { '' })
      Field       = $(if ($f.Contains('field')) { "$($f['field'])" } else { '' })
      Want        = $(if ($f.Contains('want')) { "$($f['want'])" } else { '' })
      Got         = $(if ($f.Contains('got')) { "$($f['got'])" } else { '' })
      Rc          = $(if ($rcKey) { "$($f[$rcKey])" } else { '' })
      RcKey       = $rcKey
      Basis       = $(if ($f.Contains('basis')) { "$($f['basis'])" } else { '' })
      Ctx         = $(if ($f.Contains('ctx')) { "$($f['ctx'])" } else { '' })
      Dump        = $(if ($f.Contains('dump')) { "$($f['dump'])" } else { '' })
      Fields      = $f
      Line        = $s
    }
  }
  $null
}

# 扫描来源中的全部结构化错误/环境/跳过行，跳过闭合的 DUMP … begin .. DUMP … end 块与 'DUMP ' 开头行。
function Select-BoardErrorEntries {
  param([AllowEmptyCollection()][string[]]$Lines = @())
  $errs = [Collections.Generic.List[object]]::new()
  $envs = [Collections.Generic.List[object]]::new()
  $skips = [Collections.Generic.List[object]]::new()
  $count = $Lines.Count
  $i = 0
  while ($i -lt $count) {
    $l = "$($Lines[$i])"
    if ($l.StartsWith('DUMP ', [StringComparison]::Ordinal)) {
      if ($script:BoardErrDumpBegin.IsMatch($l)) {
        $endAt = -1
        for ($j = $i + 1; $j -lt $count; $j++) {
          if ($script:BoardErrDumpEnd.IsMatch("$($Lines[$j])")) { $endAt = $j; break }
        }
        if ($endAt -ge 0) { $i = $endAt + 1; continue }
      }
      $i++
      continue
    }
    $ent = ConvertFrom-BoardErrorLine $l
    if ($null -ne $ent) {
      switch -CaseSensitive ($ent.Kind) {
        'ERR'  { $errs.Add($ent) }
        'ENV'  { $envs.Add($ent) }
        'SKIP' { $skips.Add($ent) }
      }
    }
    $i++
  }
  [pscustomobject]@{ Errors = $errs.ToArray(); Envs = $envs.ToArray(); Skips = $skips.ToArray() }
}

# 把一条拆好的错误/环境记录写成简短可读的英文摘要：case、obj、field、want->got、rc（或 st）。
function Format-BoardErrorItem {
  param([Parameter(Mandatory)]$Entry)
  $parts = [Collections.Generic.List[string]]::new()
  if ($Entry.Case -and $Entry.Case -cne '-') { $parts.Add("case=$($Entry.Case)") }
  elseif ($Entry.IsDriver -and $Entry.Source) { $parts.Add("src=$($Entry.Source)") }
  if ($Entry.Obj -and $Entry.Obj -cne '-') { $parts.Add("obj=$($Entry.Obj)") }
  if ($Entry.Field -and $Entry.Field -cne '-') { $parts.Add("field=$($Entry.Field)") }
  $hasWant = [bool]($Entry.Want -and $Entry.Want -cne '-')
  $hasGot = [bool]($Entry.Got -and $Entry.Got -cne '-')
  if ($hasWant -and $hasGot) { $parts.Add("want=$($Entry.Want)->got=$($Entry.Got)") }
  elseif ($hasWant) { $parts.Add("want=$($Entry.Want)") }
  elseif ($hasGot) { $parts.Add("got=$($Entry.Got)") }
  if ($Entry.Rc -and $Entry.Rc -cne '-') {
    $rk = if ($Entry.RcKey) { $Entry.RcKey } else { 'rc' }
    $parts.Add("$rk=$($Entry.Rc)")
  }
  if (-not $parts.Count) { return Format-BoardClip "$($Entry.Line)" }
  Format-BoardClip ($parts -join ' ') 220
}

# probe-result 判 FAIL 时附同源前 Max 条（缺省 2）结构化 ERR 的拆好字段；同源无 ERR 时返回空串。
function Format-BoardProbeErrTail {
  param([AllowEmptyCollection()][string[]]$Lines = @(), [int]$Max = 2)
  $sel = Select-BoardErrorEntries -Lines $Lines
  $errs = @($sel.Errors)
  if (-not $errs.Count) { return '' }
  $shown = @($errs | Select-Object -First $Max | ForEach-Object { Format-BoardErrorItem $_ }) -join '; '
  $more = if ($errs.Count -gt $Max) { " (+$($errs.Count - $Max) more)" } else { '' }
  "; err($($errs.Count)): $shown$more"
}

# 一条 ERR 是否命中 Allow 列表中的任一项（单项内多个键相与，多项相或）。
function Test-BoardErrorAllowed {
  param([Parameter(Mandatory)]$Entry, [AllowEmptyCollection()][object[]]$AllowList = @(), [hashtable]$Vars = @{})
  foreach ($rule in @($AllowList)) {
    if ($rule -isnot [hashtable]) { continue }
    $ok = $true
    if ($rule.ContainsKey('Pattern')) {
      $pat = Expand-BoardText "$($rule.Pattern)" $Vars -Regex
      if (-not [regex]::IsMatch("$($Entry.Line)", $pat)) { $ok = $false }
    }
    if ($ok -and $rule.ContainsKey('Case'))  { if ("$($Entry.Case)"  -cne (Expand-BoardText "$($rule.Case)"  $Vars)) { $ok = $false } }
    if ($ok -and $rule.ContainsKey('Obj'))   { if ("$($Entry.Obj)"   -cne (Expand-BoardText "$($rule.Obj)"   $Vars)) { $ok = $false } }
    if ($ok -and $rule.ContainsKey('Field')) { if ("$($Entry.Field)" -cne (Expand-BoardText "$($rule.Field)" $Vars)) { $ok = $false } }
    if ($ok -and $rule.ContainsKey('Want'))  { if ("$($Entry.Want)"  -cne (Expand-BoardText "$($rule.Want)"  $Vars)) { $ok = $false } }
    if ($ok -and $rule.ContainsKey('Got'))   { if ("$($Entry.Got)"   -cne (Expand-BoardText "$($rule.Got)"   $Vars)) { $ok = $false } }
    if ($ok -and $rule.ContainsKey('Rc'))    { if ("$($Entry.Rc)"    -cne (Expand-BoardText "$($rule.Rc)"    $Vars)) { $ok = $false } }
    if ($ok) { return $true }
  }
  $false
}

# 结构化错误行判定（Kind = 'errors'）：有 ENV 行判 INVALID；未放过的 ERR 超过 Max（缺省 0）判 FAIL 并列前 3 条拆好字段。
function Test-BoardErrorsCheck {
  param(
    [Parameter(Mandatory)][hashtable]$Check,
    [AllowEmptyCollection()][string[]]$Lines = @(),
    [string]$From = '',
    [hashtable]$Vars = @{}
  )
  $max = if ($Check.ContainsKey('Max') -and $null -ne $Check['Max']) { [int]$Check['Max'] } else { 0 }
  $allowList = @(if ($Check.ContainsKey('Allow') -and $null -ne $Check['Allow']) { @($Check['Allow']) })
  $sel = Select-BoardErrorEntries -Lines $Lines
  $envs = @($sel.Envs)
  $allowed = [Collections.Generic.List[object]]::new()
  $unallowed = [Collections.Generic.List[object]]::new()
  foreach ($e in @($sel.Errors)) {
    if ($allowList.Count -and (Test-BoardErrorAllowed -Entry $e -AllowList $allowList -Vars $Vars)) { $allowed.Add($e) }
    else { $unallowed.Add($e) }
  }
  if ($envs.Count -gt 0) {
    $shown = @($envs | Select-Object -First 3 | ForEach-Object { Format-BoardErrorItem $_ }) -join '; '
    $more = if ($envs.Count -gt 3) { " (+$($envs.Count - 3) more)" } else { '' }
    $errNote = if ($unallowed.Count) { ", err=$($unallowed.Count)" } else { '' }
    return [pscustomobject]@{ Verdict = 'INVALID'; Text = "$($envs.Count) ENV line(s)$errNote in ${From}: $shown$more" }
  }
  $allowNote = if ($allowed.Count) { ", $($allowed.Count) allowed" } else { '' }
  if ($unallowed.Count -gt $max) {
    $shown = @($unallowed | Select-Object -First 3 | ForEach-Object { Format-BoardErrorItem $_ }) -join '; '
    $more = if ($unallowed.Count -gt 3) { " (+$($unallowed.Count - 3) more)" } else { '' }
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$($unallowed.Count) error line(s) (max $max$allowNote) in ${From}: $shown$more" }
  }
  $skipNote = if (@($sel.Skips).Count) { ", $(@($sel.Skips).Count) SKIP" } else { '' }
  [pscustomobject]@{ Verdict = 'PASS'; Text = "$($unallowed.Count) error line(s) (max $max$allowNote$skipNote) in $From ($($Lines.Count) lines read)" }
}

# probe-result：取最后一行 RESULT 行判定；判 FAIL 时若同源含结构化 ERR 行，另附前 2 条拆好字段。返回 Verdict 与 Text。
function Test-BoardProbeResult {
  param([AllowEmptyCollection()][string[]]$Lines = @(), [string]$From = '', [switch]$AllowZeroPass)
  $last = @($Lines | Where-Object { $script:BoardResultHead.IsMatch($_) }) | Select-Object -Last 1
  if (-not $last) {
    $errTail = Format-BoardProbeErrTail -Lines $Lines
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "no RESULT line in $From ($($Lines.Count) lines read)$errTail" }
  }
  $clip = Format-BoardClip $last
  $m = $script:BoardResultCounts.Match($last)
  if (-not $m.Success) {
    $errTail = Format-BoardProbeErrTail -Lines $Lines
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "the last RESULT line in $From does not read 'RESULT pass=<N> fail=<M> [skip=<K>] [exit=<E>]': $clip$errTail" }
  }
  # 字段转成整数；不是十进制整数或超出 64 位时判 FAIL 并写明字段，不抛异常（抛出会让整次运行停在 run.error）。
  # exit 取 Get-BoardResultExit 认的字段：计数之间另有 partial=1 一类计数时 exit 不紧跟 fail 或 skip，也要认出来。
  $raws = @{}
  foreach ($k in 'pass', 'fail', 'skip') { if ($m.Groups[$k].Success) { $raws[$k] = $m.Groups[$k].Value } }
  $claim = Get-BoardResultExit $last
  if ($null -ne $claim) { $raws['exit'] = $claim }
  $num = @{}
  foreach ($k in 'pass', 'fail', 'skip', 'exit') {
    if (-not $raws.ContainsKey($k)) { continue }
    $raw = $raws[$k]
    if ($raw -notmatch '^-?\d+$') {
      $errTail = Format-BoardProbeErrTail -Lines $Lines
      return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$k=$raw in $From is not a decimal integer; last RESULT line: $clip$errTail" }
    }
    $v = 0L
    if (-not [long]::TryParse($raw, [Globalization.NumberStyles]::AllowLeadingSign, [Globalization.CultureInfo]::InvariantCulture, [ref]$v)) {
      $errTail = Format-BoardProbeErrTail -Lines $Lines
      return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$k=$raw in $From does not fit a 64-bit integer; last RESULT line: $clip$errTail" }
    }
    $num[$k] = $v
  }
  $bad = [Collections.Generic.List[string]]::new()
  if ($num['fail'] -ne 0) { $bad.Add("fail=$($m.Groups['fail'].Value) (want 0)") }
  if ($num.ContainsKey('exit') -and $num['exit'] -ne 0) { $bad.Add("exit=$claim (want 0)") }
  if (-not $AllowZeroPass -and $num['pass'] -lt 1) { $bad.Add("pass=0 (want at least 1; AllowZeroPass is not set)") }
  $late = Get-BoardExitMismatch $Lines
  if ($late) { $bad.Add($late) }
  if ($bad.Count) {
    $errTail = Format-BoardProbeErrTail -Lines $Lines
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$($bad -join ', ') in $From; last RESULT line: $clip$errTail" }
  }
  # 没写 skip 的行按 0 算，结果行照写 skip=0，原文另附在冒号之后。
  $skip = if ($raws.ContainsKey('skip')) { $raws['skip'] } else { '0' }
  [pscustomobject]@{ Verdict = 'PASS'; Text = "pass=$($raws['pass']) fail=0 skip=$skip$(if ($null -ne $claim) { ' exit=0' }) in ${From}: $clip" }
}

# json-result：取最后一行 RESULT-JSON {...} 强类型判定，并核对其后的进程退出码。
function Test-BoardJsonResult {
  param(
    [AllowEmptyCollection()][string[]]$Lines = @(),
    [string]$From = '',
    [switch]$AllowZeroPass,
    [string]$Probe = '',
    [hashtable]$MetricsMin = @{},
    [hashtable]$MetricsMax = @{},
    [hashtable]$MetricsEquals = @{}
  )
  $lastIdx = -1
  for ($i = 0; $i -lt $Lines.Count; $i++) {
    if ($script:BoardResultJsonHead.IsMatch("$($Lines[$i])")) { $lastIdx = $i }
  }
  if ($lastIdx -lt 0) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "no RESULT-JSON line in $From ($($Lines.Count) lines read)" }
  }
  $last = "$($Lines[$lastIdx])"
  $clip = Format-BoardClip $last
  $payload = $last.Substring(11).Trim()
  if (-not $payload.StartsWith('{')) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "RESULT-JSON line in $From does not hold a JSON object: $clip" }
  }
  try {
    $obj = $payload | ConvertFrom-Json -AsHashtable -ErrorAction Stop
  } catch {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "invalid JSON on RESULT-JSON line in $From ($($_.Exception.Message)): $clip" }
  }
  if ($obj -isnot [Collections.IDictionary]) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "RESULT-JSON payload in $From is not an object: $clip" }
  }
  $bad = [Collections.Generic.List[string]]::new()
  if (-not $obj.ContainsKey('schema') -or "$($obj['schema'])" -cne '1') {
    $bad.Add("schema='$($obj['schema'])' (want 1)")
  }
  if ($Probe -and "$($obj['probe'])" -cne $Probe) {
    $bad.Add("probe='$($obj['probe'])' (want '$Probe')")
  }
  $num = @{}
  foreach ($k in 'pass', 'fail', 'skip', 'exit') {
    if (-not $obj.ContainsKey($k)) {
      if ($k -ne 'exit') { $bad.Add("missing '$k'") }
      continue
    }
    $rv = $obj[$k]
    if ($rv -is [bool] -or $null -eq $rv) {
      $bad.Add("$k='$rv' is not an integer")
      continue
    }
    $parsed = 0L
    if (-not [long]::TryParse("$rv", [Globalization.NumberStyles]::AllowLeadingSign, [Globalization.CultureInfo]::InvariantCulture, [ref]$parsed)) {
      $bad.Add("$k='$rv' is not a 64-bit integer")
      continue
    }
    $num[$k] = $parsed
  }
  if ($num.ContainsKey('fail') -and $num['fail'] -ne 0) { $bad.Add("fail=$($num['fail']) (want 0)") }
  if ($num.ContainsKey('exit') -and $num['exit'] -ne 0) { $bad.Add("exit=$($num['exit']) (want 0)") }
  if ($num.ContainsKey('pass') -and -not $AllowZeroPass -and $num['pass'] -lt 1) {
    $bad.Add('pass=0 (want at least 1; AllowZeroPass is not set)')
  }
  $metrics = if ($obj.ContainsKey('metrics') -and $obj['metrics'] -is [Collections.IDictionary]) { $obj['metrics'] } else { @{} }
  $inv = [Globalization.CultureInfo]::InvariantCulture
  foreach ($mk in @($MetricsMin.Keys | Sort-Object)) {
    if (-not $metrics.ContainsKey($mk)) { $bad.Add("metrics.$mk missing (want >= $($MetricsMin[$mk]))"); continue }
    $av = 0.0; $bv = 0.0
    if (-not [double]::TryParse("$($metrics[$mk])", [Globalization.NumberStyles]::Float, $inv, [ref]$av) -or
        -not [double]::TryParse("$($MetricsMin[$mk])", [Globalization.NumberStyles]::Float, $inv, [ref]$bv)) {
      $bad.Add("metrics.$mk='$($metrics[$mk])' not numeric (min $($MetricsMin[$mk]))")
    } elseif ($av -lt $bv) {
      $bad.Add("metrics.$mk=$av < min $bv")
    }
  }
  foreach ($mk in @($MetricsMax.Keys | Sort-Object)) {
    if (-not $metrics.ContainsKey($mk)) { $bad.Add("metrics.$mk missing (want <= $($MetricsMax[$mk]))"); continue }
    $av = 0.0; $bv = 0.0
    if (-not [double]::TryParse("$($metrics[$mk])", [Globalization.NumberStyles]::Float, $inv, [ref]$av) -or
        -not [double]::TryParse("$($MetricsMax[$mk])", [Globalization.NumberStyles]::Float, $inv, [ref]$bv)) {
      $bad.Add("metrics.$mk='$($metrics[$mk])' not numeric (max $($MetricsMax[$mk]))")
    } elseif ($av -gt $bv) {
      $bad.Add("metrics.$mk=$av > max $bv")
    }
  }
  foreach ($mk in @($MetricsEquals.Keys | Sort-Object)) {
    if (-not $metrics.ContainsKey($mk)) { $bad.Add("metrics.$mk missing (want $($MetricsEquals[$mk]))"); continue }
    $wantV = $MetricsEquals[$mk]
    $gotV = $metrics[$mk]
    $av = 0.0; $bv = 0.0
    if ($gotV -isnot [bool] -and $wantV -isnot [bool] -and
        [double]::TryParse("$gotV", [Globalization.NumberStyles]::Float, $inv, [ref]$av) -and
        [double]::TryParse("$wantV", [Globalization.NumberStyles]::Float, $inv, [ref]$bv)) {
      if ($av -ne $bv) { $bad.Add("metrics.$mk=$av (want $bv)") }
    } elseif ("$gotV" -cne "$wantV") {
      $bad.Add("metrics.$mk='$gotV' (want '$wantV')")
    }
  }
  # 核对 RESULT-JSON 之后的进程退出码（与 Get-BoardExitMismatch 保持一致）
  $tailCode = $null
  for ($j = $Lines.Count - 1; $j -gt $lastIdx; $j--) {
    $em = $script:BoardStepExit.Match("$($Lines[$j])")
    if ($em.Success) { $tailCode = $em.Groups['code'].Value; break }
  }
  if ($null -ne $tailCode -and $tailCode -cne '0') {
    $claim = if ($num.ContainsKey('exit')) { "$($num['exit'])" } else { $null }
    if ($null -eq $claim -or $claim -ceq '0' -or $tailCode -cne $claim) {
      $n = 0
      $hex = if ([int]::TryParse($tailCode, [ref]$n) -and $n -lt 0) { ' (0x{0:X8})' -f $n } else { '' }
      $bad.Add("process exit=$tailCode$hex after RESULT-JSON line")
    }
  }
  if ($bad.Count) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$($bad -join ', ') in $From; last RESULT-JSON line: $clip" }
  }
  [pscustomobject]@{ Verdict = 'PASS'; Text = "probe=$($obj['probe']) pass=$($num['pass']) fail=0 skip=$($num['skip'])$(if ($num.ContainsKey('exit')) { ' exit=0' }) in ${From}: $clip" }
}

# 数值判定（Kind = 'value'）：Value 与 Min/Max/Equals 都是算式，取变量（Capture、Extract 的捕获组、{#名字}）与事实。
# 同一变量取两次（前后两次快照）求差就是计数增量：Value = '{after}-{before}'。取值不是数时判 INVALID 并写原文。
function Test-BoardValueCheck {
  param([Parameter(Mandatory)][hashtable]$Check, [hashtable]$Vars = @{}, [hashtable]$Facts = @{})
  $v = Get-BoardExpressionValue -Expr "$($Check.Value)" -Vars $Vars -Facts $Facts
  if (-not $v.Ok) { return [pscustomobject]@{ Verdict = 'INVALID'; Text = $v.Why } }
  $refs = Format-BoardExpressionRefs $v.Refs
  $shown = "value $($Check.Value) = $($v.Value)" + $(if ($refs) { " ($refs)" } else { '' })
  $bounds = [Collections.Generic.List[string]]::new()
  $ok = $true
  if ($Check.ContainsKey('Equals')) {
    $b = Get-BoardExpressionValue -Expr "$($Check.Equals)" -Vars $Vars -Facts $Facts
    if (-not $b.Ok) { return [pscustomobject]@{ Verdict = 'INVALID'; Text = "$($b.Why) (in Equals)" } }
    $bounds.Add("want $($b.Value)")
    $ok = $ok -and ($v.Value -eq $b.Value)
  }
  if ($Check.ContainsKey('Min')) {
    $b = Get-BoardExpressionValue -Expr "$($Check.Min)" -Vars $Vars -Facts $Facts
    if (-not $b.Ok) { return [pscustomobject]@{ Verdict = 'INVALID'; Text = "$($b.Why) (in Min)" } }
    $bounds.Add("want at least $($b.Value)")
    $ok = $ok -and ($v.Value -ge $b.Value)
  }
  if ($Check.ContainsKey('Max')) {
    $b = Get-BoardExpressionValue -Expr "$($Check.Max)" -Vars $Vars -Facts $Facts
    if (-not $b.Ok) { return [pscustomobject]@{ Verdict = 'INVALID'; Text = "$($b.Why) (in Max)" } }
    $bounds.Add("want at most $($b.Value)")
    $ok = $ok -and ($v.Value -le $b.Value)
  }
  $want = $bounds -join ' and '
  [pscustomobject]@{ Verdict = $(if ($ok) { 'PASS' } else { 'FAIL' }); Text = "$shown, $want" }
}

# 时延判定（Kind = 'latency'）：从内核日志、驱动日志或带时间戳的步骤输出算每一对的用时（支持 [秒.微秒] 与 HH:MM:SS.fff）。
# Start 与 End 各一个正则，Key 指名的捕获组把两边配起来：按行序，每一条 Start 与它之后同键的第一条 End 配对。
# 结果写每一对的用时、最大值与未配对数（有 Start 没有 End 的条数）。MaxMs 是门槛，Source 写门槛的出处。
function Test-BoardLatencyCheck {
  param([Parameter(Mandatory)][hashtable]$Check, [AllowEmptyCollection()][string[]]$Lines = @(), [string]$From = '', [hashtable]$Vars = @{})
  $patS = Expand-BoardText "$($Check.Start)" $Vars -Regex
  $patE = Expand-BoardText "$($Check.End)" $Vars -Regex
  $rxS = [regex]::new($patS); $rxE = [regex]::new($patE)
  $key = "$($Check.Key)"
  $max = [double]$Check.MaxMs
  $pending = [Collections.Generic.List[object]]::new()
  $spans = [Collections.Generic.List[double]]::new()
  $noStamp = 0
  for ($i = 0; $i -lt $Lines.Count; $i++) {
    $line = "$($Lines[$i])"
    $st = Get-BoardLineStamp $line
    $ms = $rxS.Match($line)
    $me = $rxE.Match($line)
    if (-not $ms.Success -and -not $me.Success) { continue }
    if ($null -eq $st) { $noStamp++; continue }
    if ($ms.Success) { $pending.Add([pscustomobject]@{ Key = "$($ms.Groups[$key].Value)"; Stamp = $st; Index = $i }) }
    if ($me.Success) {
      $k = "$($me.Groups[$key].Value)"
      $hit = @($pending | Where-Object { $_.Key -ceq $k -and $_.Index -lt $i -and $_.Stamp.Kind -ceq $st.Kind }) | Select-Object -First 1
      if ($hit) {
        $delta = Get-BoardStampDeltaMs $hit.Stamp $st
        if ($null -ne $delta) { $spans.Add($delta); $null = $pending.Remove($hit) }
      }
    }
  }
  $each = @($spans | ForEach-Object { "$_" }) -join ', '
  $longest = if ($spans.Count) { ($spans | Measure-Object -Maximum).Maximum } else { 0 }
  $tail = "want at most $max ms ($($Check.Source))"
  if ($noStamp) { return [pscustomobject]@{ Verdict = 'INVALID'; Text = "a line of $From matches /$patS/ or /$patE/ but has no [seconds.microseconds] or HH:MM:SS.fff stamp, so its latency cannot be computed; $tail" } }
  if (-not $spans.Count) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "no Start/End pair keyed by '$key' in $From ($($pending.Count) start(s) without an end); $tail" }
  }
  $summary = "pairs $($spans.Count) [$each] ms, longest $longest ms, unpaired $($pending.Count) in $From"
  $ok = ($longest -le $max) -and ($pending.Count -eq 0)
  [pscustomobject]@{ Verdict = $(if ($ok) { 'PASS' } else { 'FAIL' }); Text = "$summary; $tail" }
}

# 逐事件判定（Kind = 'each'）：窗口或任意带时间戳日志流（[秒.微秒] 或 HH:MM:SS.fff）中，维护者做的事不限次数与时刻，
# 这里判驱动每次都跟上了。每一条 Trigger 行都要在 WithinMs 内有同一个 Key 的 Response 行；事件数不少于 Min（缺省 1）。
function Test-BoardEachCheck {
  param([Parameter(Mandatory)][hashtable]$Check, [AllowEmptyCollection()][string[]]$Lines = @(), [string]$From = '', [hashtable]$Vars = @{})
  $patT = Expand-BoardText "$($Check.Trigger)" $Vars -Regex
  $patR = Expand-BoardText "$($Check.Response)" $Vars -Regex
  $rxT = [regex]::new($patT); $rxR = [regex]::new($patR)
  $key = "$($Check.Key)"
  $within = [double]$Check.WithinMs
  $want = if ($Check.ContainsKey('Min')) { [int]$Check.Min } else { 1 }
  $events = 0; $matched = 0; $late = 0; $noStamp = 0
  $longest = 0.0
  $firstBad = ''
  for ($i = 0; $i -lt $Lines.Count; $i++) {
    $line = "$($Lines[$i])"
    $mt = $rxT.Match($line)
    if (-not $mt.Success) { continue }
    $events++
    $k = "$($mt.Groups[$key].Value)"
    $st = Get-BoardLineStamp $line
    if ($null -eq $st) { $noStamp++; if (-not $firstBad) { $firstBad = $line }; continue }
    $found = $false
    for ($j = $i + 1; $j -lt $Lines.Count; $j++) {
      $mr = $rxR.Match("$($Lines[$j])")
      if (-not $mr.Success -or "$($mr.Groups[$key].Value)" -cne $k) { continue }
      $st2 = Get-BoardLineStamp "$($Lines[$j])"
      if ($null -eq $st2 -or $st2.Kind -cne $st.Kind) { continue }
      $ms = Get-BoardStampDeltaMs $st $st2
      if ($null -eq $ms) { continue }
      $matched++
      if ($ms -gt $longest) { $longest = $ms }
      if ($ms -gt $within) { $late++; if (-not $firstBad) { $firstBad = "$line -> response after $ms ms" } }
      $found = $true
      break
    }
    if (-not $found) { if (-not $firstBad) { $firstBad = $line }; }
  }
  $unmatched = $events - $matched
  $summary = "$events event(s) ($want wanted at least), $matched with a response within $within ms, longest $longest ms, $($unmatched + $noStamp) without one in $From"
  if ($firstBad) { $summary += "; first: $(Format-BoardClip $firstBad)" }
  $ok = ($events -ge $want) -and ($unmatched -eq 0) -and ($noStamp -eq 0) -and ($late -eq 0)
  [pscustomobject]@{ Verdict = $(if ($ok) { 'PASS' } else { 'FAIL' }); Text = $summary }
}

# 先后顺序判定（Kind = 'order'）：核对 Before 在 After 之前出现。两行均带同类时间戳（内核日志 [秒.微秒] 或驱动日志
# HH:MM:SS.fff）时先按开机纪元（KLOGR boot:）再按时间戳比较（同时间戳按行序破平），否则按行序比较。写了 Key 时按每个
# 键值分别核对 Before 与 After 均出现且 Before 早于 After。
function Test-BoardOrderCheck {
  param([hashtable]$Check, [string[]]$Lines, [string]$From, [hashtable]$Vars = @{})
  $bPat = Expand-BoardText "$($Check.Before)" $Vars -Regex
  $aPat = Expand-BoardText "$($Check.After)" $Vars -Regex
  $rxB = [regex]::new($bPat)
  $rxA = [regex]::new($aPat)
  $hasKey = $Check.ContainsKey('Key') -and "$($Check.Key)"
  $keyName = if ($hasKey) { "$($Check.Key)" } else { '' }
  $comparePair = {
    param($b, $a)
    if ($b.Boot -ne $a.Boot) {
      $okBoot = $b.Boot -lt $a.Boot
      return [pscustomobject]@{ Ok = $okBoot; Desc = "boot $($b.Boot) line $($b.LineIdx) -> boot $($a.Boot) line $($a.LineIdx)" }
    }
    if ($null -ne $b.Stamp -and $null -ne $a.Stamp -and $b.Stamp.Kind -ceq $a.Stamp.Kind) {
      $deltaMs = [Math]::Round(($a.Stamp.Sec - $b.Stamp.Sec) * 1000.0, 3)
      if ($b.Stamp.Sec -lt $a.Stamp.Sec) {
        return [pscustomobject]@{ Ok = $true; Desc = "t=$($b.Stamp.Text) -> $($a.Stamp.Text), delta=$deltaMs ms; line $($b.LineIdx) -> $($a.LineIdx)" }
      }
      if ($b.Stamp.Sec -gt $a.Stamp.Sec) {
        return [pscustomobject]@{ Ok = $false; Desc = "t=$($b.Stamp.Text) -> $($a.Stamp.Text), delta=$deltaMs ms; line $($b.LineIdx) -> $($a.LineIdx)" }
      }
      $okTie = $b.LineIdx -lt $a.LineIdx
      return [pscustomobject]@{ Ok = $okTie; Desc = "t=$($b.Stamp.Text) -> $($a.Stamp.Text), delta=0 ms; line $($b.LineIdx) -> $($a.LineIdx)" }
    }
    $okLine = $b.LineIdx -lt $a.LineIdx
    [pscustomobject]@{ Ok = $okLine; Desc = "line $($b.LineIdx) -> $($a.LineIdx)" }
  }
  $boot = 0
  if (-not $hasKey) {
    $firstB = $null
    $firstA = $null
    for ($idx = 0; $idx -lt $Lines.Count; $idx++) {
      $line = "$($Lines[$idx])"
      if ($line -cmatch '^KLOGR boot:') { $boot++; continue }
      $st = $null
      if ($null -eq $firstB -and $rxB.IsMatch($line)) {
        $st = Get-BoardOrderStamp $line
        $firstB = [pscustomobject]@{ LineIdx = ($idx + 1); Boot = $boot; Stamp = $st; Text = $line }
      }
      if ($null -eq $firstA -and $rxA.IsMatch($line)) {
        if ($null -eq $st) { $st = Get-BoardOrderStamp $line }
        $firstA = [pscustomobject]@{ LineIdx = ($idx + 1); Boot = $boot; Stamp = $st; Text = $line }
      }
      if ($null -ne $firstB -and $null -ne $firstA) { break }
    }
    if ($null -eq $firstB -and $null -eq $firstA) {
      return [pscustomobject]@{ Verdict = 'FAIL'; Text = "neither Before /$bPat/ nor After /$aPat/ matched in $From" }
    }
    if ($null -eq $firstB) {
      return [pscustomobject]@{ Verdict = 'FAIL'; Text = "no line matching Before /$bPat/ in $From; after: $(Format-BoardClip $firstA.Text)" }
    }
    if ($null -eq $firstA) {
      return [pscustomobject]@{ Verdict = 'FAIL'; Text = "no line matching After /$aPat/ in $From; before: $(Format-BoardClip $firstB.Text)" }
    }
    $cmp = & $comparePair $firstB $firstA
    if ($cmp.Ok) {
      return [pscustomobject]@{ Verdict = 'PASS'; Text = "Before preceded After ($($cmp.Desc)) in $From; before: $(Format-BoardClip $firstB.Text); after: $(Format-BoardClip $firstA.Text)" }
    }
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "order violated: Before did not precede After ($($cmp.Desc)) in $From; before: $(Format-BoardClip $firstB.Text); after: $(Format-BoardClip $firstA.Text)" }
  }
  $bByKey = [ordered]@{}
  $aByKey = [ordered]@{}
  $keys = [Collections.Generic.List[string]]::new()
  for ($idx = 0; $idx -lt $Lines.Count; $idx++) {
    $line = "$($Lines[$idx])"
    if ($line -cmatch '^KLOGR boot:') { $boot++; continue }
    $st = $null
    $mb = $rxB.Match($line)
    if ($mb.Success) {
      $kv = $mb.Groups[$keyName].Value
      if (-not $bByKey.Contains($kv)) {
        $st = Get-BoardOrderStamp $line
        $bByKey[$kv] = [pscustomobject]@{ LineIdx = ($idx + 1); Boot = $boot; Stamp = $st; Text = $line }
        if (-not $keys.Contains($kv)) { $keys.Add($kv) }
      }
    }
    $ma = $rxA.Match($line)
    if ($ma.Success) {
      $kv = $ma.Groups[$keyName].Value
      if (-not $aByKey.Contains($kv)) {
        if ($null -eq $st) { $st = Get-BoardOrderStamp $line }
        $aByKey[$kv] = [pscustomobject]@{ LineIdx = ($idx + 1); Boot = $boot; Stamp = $st; Text = $line }
        if (-not $keys.Contains($kv)) { $keys.Add($kv) }
      }
    }
  }
  if (-not $keys.Count) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "neither Before /$bPat/ nor After /$aPat/ matched any $keyName in $From" }
  }
  $bad = [Collections.Generic.List[string]]::new()
  $okCount = 0
  foreach ($kv in $keys) {
    if (-not $bByKey.Contains($kv)) {
      $bad.Add("$keyName='$kv' missing Before (after: $(Format-BoardClip $aByKey[$kv].Text))")
      continue
    }
    if (-not $aByKey.Contains($kv)) {
      $bad.Add("$keyName='$kv' missing After (before: $(Format-BoardClip $bByKey[$kv].Text))")
      continue
    }
    $cmp = & $comparePair $bByKey[$kv] $aByKey[$kv]
    if ($cmp.Ok) { $okCount++ }
    else { $bad.Add("$keyName='$kv' order violated ($($cmp.Desc); before: $(Format-BoardClip $bByKey[$kv].Text); after: $(Format-BoardClip $aByKey[$kv].Text))") }
  }
  if ($bad.Count) {
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$okCount of $($keys.Count) $keyName key(s) ordered in ${From}: $($bad -join '; ')" }
  }
  [pscustomobject]@{ Verdict = 'PASS'; Text = "all $($keys.Count) $keyName key(s) ordered (Before preceded After) in $From" }
}

# 一个切片的步骤实例里重启那一步（Action = 'reboot'）的位置；没有时为 -1。合用整板重启的切片恰有一步（读入时核对）。
function Get-BoardRebootIndex([object[]]$Insts) {
  for ($i = 0; $i -lt @($Insts).Count; $i++) { if ("$($Insts[$i].Step['Action'])" -ceq 'reboot') { return $i } }
  -1
}

# 开机记录 <重启的步骤>-boot.txt 的三行（格式见文件头“切片键 RebootShare”）：Head 是头一行，Before 是 reboot-wait.sh 的
# previous boot 一行，Up 是 WINDOWS UP 一行（Armbian 之后再等一次时有两行，取最后一行）；各是正则的匹配，没有时为 $null。
function Split-BoardRebootRecord([string[]]$Lines) {
  $head = $null; $before = $null; $up = $null
  foreach ($l in $Lines) {
    $m = $script:BoardRebootHead.Match($l); if ($m.Success -and -not $head) { $head = $m; continue }
    $m = $script:BoardBootBefore.Match($l); if ($m.Success -and -not $before) { $before = $m; continue }
    $m = $script:BoardBootAfter.Match($l); if ($m.Success) { $up = $m }
  }
  [pscustomobject]@{ Head = $head; Before = $before; Up = $up }
}

# 合用整板重启的切片（RebootShare）重启之后的证据出自哪一次开机：读重启那一步的 <实例>-boot.txt（与 <实例>.txt 同目录，
# 格式见文件头“切片键 RebootShare”与 $script:BoardRebootHead 一组正则），核对三项：
#   - 文件在、不空，有头一行、reboot-wait.sh 的 previous boot 一行与 WINDOWS UP 一行（Armbian 之后再等一次时取最后一行）；
#   - 重启之后的开机标识与重启之前的不同：相同说明开发板没有真的重启，重启之后的读数出自重启之前的那一次开机；
#   - 这一片在重启那一步之前的步骤实例都记在头一行的 pre 里：重启是在它们之后发出的，之后的开机因此在它们之后。
# 返回 Line（结果行 <前缀>.<实例>.boot）、After（重启那一步与其后各步的实例名）与 Why（不是 PASS 时的原因，PASS 时为空串）。
# 切片没有写 RebootShare 或没有重启那一步时返回 $null。
function Test-BoardRebootBoot {
  param([hashtable]$Spec, [hashtable]$Facts, [scriptblock]$Resolve)
  if (-not $Spec['RebootShare']) { return $null }
  $insts = @(Get-BoardStepInstances $Spec $Facts)
  $at = Get-BoardRebootIndex $insts
  if ($at -lt 0) { return $null }
  $name = "$($insts[$at].Name)"
  $pre = @($insts | Select-Object -First $at | ForEach-Object { "$($_.Name)" })
  $after = @($insts | Select-Object -Skip $at | ForEach-Object { "$($_.Name)" })
  $id = "$(Get-BoardPrefix $Spec).$name.boot"
  $path = Join-Path (Split-Path -Path (& $Resolve $name 'out') -Parent) "$name-boot.txt"
  $leaf = Split-Path -Path $path -Leaf
  $bad = { param([string]$t) [pscustomobject]@{ Line = [pscustomobject]@{ Verdict = 'INVALID'; Id = $id; Text = $t }; After = $after; Why = $t } }
  $src = Read-BoardSource -Path $path
  if ($src.State -ne 'ok') { return & $bad "the boot after the reboot is not known: $($src.Why)" }
  $rec = Split-BoardRebootRecord $src.Lines
  $head = $rec.Head; $before = $rec.Before; $up = $rec.Up
  $miss = @(
    if (-not $head) { "'REBOOT-SHARE share=… slices=… pre=…'" }
    if (-not $before) { "'previous boot …; reboot issued at …'" }
    if (-not $up) { "'WINDOWS UP: boot …'" })
  if ($miss.Count) { return & $bad "the boot after the reboot is not known: $leaf lacks the line(s) $($miss -join ', ')" }
  $b0 = $before.Groups['boot'].Value; $iss = $before.Groups['issued'].Value; $b1 = $up.Groups['boot'].Value
  if ($b1 -ceq $b0) {
    return & $bad "the board did not reboot: the boot after the reboot (boot $b1) is the boot before it (previous boot $b0, reboot issued at $iss), so the readings after it are of the old boot"
  }
  $ran = @(if ($head.Groups['pre'].Value -cne 'none') { $head.Groups['pre'].Value -split ',' })
  $left = @($pre | Where-Object { $ran -cnotcontains $_ })
  if ($left.Count) {
    return & $bad "the reboot is not recorded after the step(s) $($left -join ', ') of this slice (recorded before it: $(if ($ran.Count) { $ran -join ', ' } else { 'none' })), so boot $b1 may not follow them"
  }
  $who = @($head.Groups['slices'].Value -split ',')
  $steps = if ($pre.Count) { "after the step(s) $($pre -join ', ') of this slice" } else { 'before any other step of this slice' }
  $with = if ($who.Count -gt 1) { "; one reboot for $($who -join ', ') (RebootShare '$($head.Groups['share'].Value)')" } else { '' }
  [pscustomobject]@{ Line = [pscustomobject]@{ Verdict = 'PASS'; Id = $id; Text = "boot $b1 after the reboot (previous boot $b0, reboot issued at $iss $steps)$with" }; After = $after; Why = '' }
}

# 合并读取重复步骤 1..Count 的全部来源（Repeat = 'all'）：任一次来源无效即返回该次状态与原因，不跳过坏文件。
# 内核日志合并时去掉第 2..N 次首行的 KLOGR 头，同时保留每次原样在 Parts 中供 probe-result/json-result 与退出码逐次核对。
function Read-BoardRepeatAll {
  param([string]$BaseName, [string]$Umd, [string]$Kind, [int]$Count, [scriptblock]$Read, [string]$Stream = '')
  $suf = $Umd + $(if ($Kind -ceq 'klog') { ':klog' } elseif ($Stream) { ":$Stream" } else { '' })
  $label = "$BaseName-1..$Count$suf"
  $allLines = [Collections.Generic.List[string]]::new()
  $parts = [Collections.Generic.List[object]]::new()
  $incompleteWhy = ''
  for ($k = 1; $k -le $Count; $k++) {
    $instFrom = "$BaseName-$k$suf"
    $s = & $Read $instFrom
    if ($s.State -ne 'ok' -and $s.State -ne 'incomplete') {
      return [pscustomobject]@{ State = $s.State; Why = "repeat $k of ${Count}: $($s.Why)"; Lines = @(); Parts = @(); Label = $label }
    }
    if ($s.State -ceq 'incomplete' -and -not $incompleteWhy) {
      $incompleteWhy = "repeat $k of ${Count}: $($s.Why)"
    }
    $parts.Add([pscustomobject]@{ Iter = $k; From = $instFrom; Lines = $s.Lines })
    $isHead = ($s.Lines.Count -gt 0) -and ($script:BoardKlogHead.IsMatch($s.Lines[0]) -or $script:BoardKlogIncompleteHead.IsMatch($s.Lines[0]))
    $startIdx = if ($Kind -ceq 'klog' -and $k -gt 1 -and $isHead) { 1 } else { 0 }
    for ($li = $startIdx; $li -lt $s.Lines.Count; $li++) { $allLines.Add("$($s.Lines[$li])") }
  }
  if ($incompleteWhy) {
    return [pscustomobject]@{ State = 'incomplete'; Why = $incompleteWhy; Lines = $allLines.ToArray(); Parts = $parts.ToArray(); Label = $label }
  }
  [pscustomobject]@{ State = 'ok'; Why = ''; Lines = $allLines.ToArray(); Parts = $parts.ToArray(); Label = $label }
}

# probe-result 的合计判定（Repeat = 'all'）：逐次核对每份输出的 RESULT 行与进程退出码，再合计 pass/fail/skip。
function Test-BoardProbeResultAll {
  param([object[]]$Parts, [string]$Label, [switch]$AllowZeroPass)
  $count = $Parts.Count
  $tPass = 0L; $tFail = 0L; $tSkip = 0L
  $bad = [Collections.Generic.List[string]]::new()
  $inv = [Globalization.CultureInfo]::InvariantCulture
  $sign = [Globalization.NumberStyles]::AllowLeadingSign
  foreach ($p in $Parts) {
    $last = @($p.Lines | Where-Object { $script:BoardResultHead.IsMatch($_) }) | Select-Object -Last 1
    if (-not $last) { $bad.Add("repeat $($p.Iter) of ${count}: no RESULT line in $($p.From)"); continue }
    $clip = Format-BoardClip $last
    $m = $script:BoardResultCounts.Match($last)
    if (-not $m.Success) { $bad.Add("repeat $($p.Iter) of ${count}: bad RESULT line in $($p.From): $clip"); continue }
    $raws = @{}
    foreach ($k in 'pass', 'fail', 'skip') { if ($m.Groups[$k].Success) { $raws[$k] = $m.Groups[$k].Value } }
    $claim = Get-BoardResultExit $last
    if ($null -ne $claim) { $raws['exit'] = $claim }
    $num = @{}
    $parseErr = $false
    foreach ($k in 'pass', 'fail', 'skip', 'exit') {
      if (-not $raws.ContainsKey($k)) { continue }
      $raw = $raws[$k]
      $v = 0L
      if ($raw -notmatch '^-?\d+$' -or -not [long]::TryParse($raw, $sign, $inv, [ref]$v)) {
        $bad.Add("repeat $($p.Iter) of ${count}: $k=$raw in $($p.From) is not a 64-bit decimal integer")
        $parseErr = $true; break
      }
      $num[$k] = $v
    }
    if ($parseErr) { continue }
    $tPass += $num['pass']
    $tFail += $num['fail']
    if ($num.ContainsKey('skip')) { $tSkip += $num['skip'] }
    if ($num['fail'] -ne 0) { $bad.Add("repeat $($p.Iter) of ${count}: fail=$($num['fail']) (want 0) in $($p.From)") }
    if ($num.ContainsKey('exit') -and $num['exit'] -ne 0) { $bad.Add("repeat $($p.Iter) of ${count}: exit=$claim (want 0) in $($p.From)") }
    $late = Get-BoardExitMismatch $p.Lines
    if ($late) { $bad.Add("repeat $($p.Iter) of ${count}: $late in $($p.From)") }
  }
  if (-not $AllowZeroPass -and $tPass -lt 1) { $bad.Add('total pass=0 (want at least 1; AllowZeroPass is not set)') }
  if ($bad.Count) {
    $allLines = [Collections.Generic.List[string]]::new()
    foreach ($p in $Parts) { foreach ($l in @($p.Lines)) { $allLines.Add("$l") } }
    $errTail = Format-BoardProbeErrTail -Lines $allLines.ToArray()
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "total pass=$tPass fail=$tFail skip=$tSkip in ${Label}: $($bad -join '; ')$errTail" }
  }
  [pscustomobject]@{ Verdict = 'PASS'; Text = "total pass=$tPass fail=0 skip=$tSkip in $Label" }
}

# json-result 的合计判定（Repeat = 'all'）：逐次核对每份输出的 RESULT-JSON 行、schema/probe/metrics/退出码，再合计 pass/fail/skip。
function Test-BoardJsonResultAll {
  param([object[]]$Parts, [string]$Label, [switch]$AllowZeroPass, [string]$Probe = '',
    [hashtable]$MetricsMin = @{}, [hashtable]$MetricsMax = @{}, [hashtable]$MetricsEquals = @{})
  $count = $Parts.Count
  $tPass = 0L; $tFail = 0L; $tSkip = 0L
  $bad = [Collections.Generic.List[string]]::new()
  foreach ($p in $Parts) {
    $r = Test-BoardJsonResult -Lines $p.Lines -From $p.From -AllowZeroPass:$true -Probe $Probe -MetricsMin $MetricsMin -MetricsMax $MetricsMax -MetricsEquals $MetricsEquals
    if ($r.Verdict -cne 'PASS') { $bad.Add("repeat $($p.Iter) of ${count}: $($r.Text)"); continue }
    if ($r.Text -match 'pass=(\d+) fail=(\d+) skip=(\d+)') {
      $tPass += [long]$Matches[1]; $tFail += [long]$Matches[2]; $tSkip += [long]$Matches[3]
    }
  }
  if (-not $AllowZeroPass -and $tPass -lt 1) { $bad.Add('total pass=0 (want at least 1; AllowZeroPass is not set)') }
  if ($bad.Count) {
    $allLines = [Collections.Generic.List[string]]::new()
    foreach ($p in $Parts) { foreach ($l in @($p.Lines)) { $allLines.Add("$l") } }
    $errTail = Format-BoardProbeErrTail -Lines $allLines.ToArray()
    return [pscustomobject]@{ Verdict = 'FAIL'; Text = "total pass=$tPass fail=$tFail skip=$tSkip in ${Label}: $($bad -join '; ')$errTail" }
  }
  [pscustomobject]@{ Verdict = 'PASS'; Text = "total pass=$tPass fail=0 skip=$tSkip in $Label" }
}

# 来源 From 是否指向被 SkipIf 跳过的步骤。返回跳过的说明，没跳过时为空串。
function Get-BoardFromSkipped {
  param([hashtable]$StepSkipped, [string]$From)
  if (-not $StepSkipped.Count -or -not $From) { return '' }
  $sp = Split-BoardFrom $From
  $k = $sp.Inst
  if ($StepSkipped.ContainsKey($k)) { return "$($StepSkipped[$k])" }
  $base = $k
  if ($base.EndsWith('-umd12')) { $base = $base.Substring(0, $base.Length - 6) }
  if ($base.EndsWith('-{iter}')) { $base = $base.Substring(0, $base.Length - 7) }
  if ($base.EndsWith('-{arch}')) { $base = $base.Substring(0, $base.Length - 7) }
  if ($StepSkipped.ContainsKey($base)) { return "$($StepSkipped[$base])" }
  ''
}

# 组合判定（Kind = 'all' / 'any'）：Of 里每条子判据共享外层的来源与变量，递归用 Invoke-BoardSingleCheck 判；
# Kind = 'info' 的子判据只作诊断记录，不影响合并结论，它的原文写进结果（PASS 只写判过的子判据，FAIL/INVALID 写全部子判据）。
function Test-BoardCompositeCheck {
  param([hashtable]$Check, $Src, [string]$From, [hashtable]$Vars = @{})
  $isAll = ("$($Check.Kind)" -ceq 'all')
  $items = [Collections.Generic.List[object]]::new()
  $idx = 0
  foreach ($sub in @($Check['Of'])) {
    $idx++
    $sk = "$($sub['Kind'])"
    $label = if ($sub.ContainsKey('Label') -and "$($sub['Label'])".Trim()) { Expand-BoardText "$($sub['Label'])" $Vars } else { '' }
    $r = Invoke-BoardSingleCheck -Check $sub -Vars $Vars -Id "#$idx" -From $From -Src $Src -PrefixText ''
    $items.Add([pscustomobject]@{ Index = $idx; Kind = $sk; Label = $label; Info = ($sk -ceq 'info'); Verdict = "$($r.Verdict)"; Text = "$($r.Text)" })
  }
  $dec = @($items | Where-Object { -not $_.Info })
  $pass = @($dec | Where-Object { $_.Verdict -ceq 'PASS' })
  $fail = @($dec | Where-Object { $_.Verdict -ceq 'FAIL' })
  $inv = @($dec | Where-Object { $_.Verdict -ceq 'INVALID' })
  $fmtItem = {
    param($it)
    $tag = if ($it.Label) { "$($it.Label): " } else { "#$($it.Index) $($it.Kind): " }
    "$tag$($it.Text)"
  }
  $joinDec = { param($list) (@($list | ForEach-Object { & $fmtItem $_ }) -join '; ') }
  $joinAll = (@($items | ForEach-Object { & $fmtItem $_ }) -join '; ')
  if ($isAll) {
    if ($fail.Count) {
      return [pscustomobject]@{ Verdict = 'FAIL'; Text = "$($fail.Count) of $($dec.Count) check(s) failed in ${From}: $joinAll" }
    }
    if ($inv.Count) {
      return [pscustomobject]@{ Verdict = 'INVALID'; Text = "could not judge $($inv.Count) of $($dec.Count) check(s) in ${From}: $joinAll" }
    }
    return [pscustomobject]@{ Verdict = 'PASS'; Text = "all $($dec.Count) check(s) passed in ${From}: $(& $joinDec $dec)" }
  }
  if ($pass.Count) {
    return [pscustomobject]@{ Verdict = 'PASS'; Text = "any of $($dec.Count) check(s) passed in ${From}: $(& $joinDec $pass)" }
  }
  if ($inv.Count) {
    return [pscustomobject]@{ Verdict = 'INVALID'; Text = "none of $($dec.Count) check(s) passed in ${From} ($($inv.Count) could not be judged): $joinAll" }
  }
  return [pscustomobject]@{ Verdict = 'FAIL'; Text = "none of $($dec.Count) check(s) passed in ${From}: $joinAll" }
}

# 在一份已经读出的来源（单次或 Repeat='all' 合并来源）上执行非 value 判据；PrefixText 为空串时输出与未重复判据完全一致。
function Invoke-BoardSingleCheck {
  param(
    [Parameter(Mandatory)][hashtable]$Check,
    [hashtable]$Vars = @{},
    [Parameter(Mandatory)][string]$Id,
    [Parameter(Mandatory)][string]$From,
    [Parameter(Mandatory)]$Src,
    [string]$PrefixText = '',
    [object[]]$Parts = $null
  )
  $mk = { param([string]$v, [string]$t) [pscustomobject]@{ Verdict = $v; Id = $Id; Text = "$PrefixText$t" } }
  $incomplete = ($Src.State -ceq 'incomplete')
  if ($Src.State -ne 'ok' -and -not $incomplete) {
    $v = if ($Check.Kind -ceq 'info') { 'INFO' } else { 'INVALID' }
    return (& $mk $v $Src.Why)
  }
  $lines = $Src.Lines
  $fromNow = $From
  if (@('order', 'all', 'any') -cnotcontains "$($Check.Kind)" -and ($Check['After'] -or $Check['Until'])) {
    $rg = Select-BoardRange -Lines $lines -After "$($Check['After'])" -Until "$($Check['Until'])"
    if ($rg.Why) {
      $v = if ($Check.Kind -ceq 'info') { 'INFO' } elseif ($incomplete) { 'INVALID' } else { 'FAIL' }
      $tailWhy = if ($incomplete) { "; $($Src.Why)" } else { '' }
      return (& $mk $v "$($rg.Why) in $fromNow$tailWhy")
    }
    $lines = $rg.Lines
    $fromNow += $rg.Where
  }
  if ($Check.Kind -ceq 'all' -or $Check.Kind -ceq 'any') {
    $r = Test-BoardCompositeCheck -Check $Check -Src $Src -From $fromNow -Vars $Vars
    return (& $mk $r.Verdict $r.Text)
  }
  if ($Check.Kind -ceq 'order') {
    if ($incomplete) { return (& $mk 'INVALID' $Src.Why) }
    $r = Test-BoardOrderCheck $Check $lines $fromNow $Vars
    return (& $mk $r.Verdict $r.Text)
  }
  if ($Check.Kind -ceq 'probe-result') {
    if ($incomplete) { return (& $mk 'INVALID' $Src.Why) }
    $zero = ($Check['AllowZeroPass'] -is [bool]) -and $Check['AllowZeroPass']
    $r = if ($null -ne $Parts) { Test-BoardProbeResultAll -Parts $Parts -Label $fromNow -AllowZeroPass:$zero }
      else { Test-BoardProbeResult -Lines $lines -From $fromNow -AllowZeroPass:$zero }
    return (& $mk $r.Verdict $r.Text)
  }
  if ($Check.Kind -ceq 'json-result') {
    if ($incomplete) { return (& $mk 'INVALID' $Src.Why) }
    $zero = ($Check['AllowZeroPass'] -is [bool]) -and $Check['AllowZeroPass']
    $pName = if ($Check.ContainsKey('Probe')) { "$($Check['Probe'])" } else { '' }
    $mMin = if ($Check['MetricsMin'] -is [hashtable]) { $Check['MetricsMin'] } else { @{} }
    $mMax = if ($Check['MetricsMax'] -is [hashtable]) { $Check['MetricsMax'] } else { @{} }
    $mEq = if ($Check['MetricsEquals'] -is [hashtable]) { $Check['MetricsEquals'] } else { @{} }
    $r = if ($null -ne $Parts) { Test-BoardJsonResultAll -Parts $Parts -Label $fromNow -AllowZeroPass:$zero -Probe $pName -MetricsMin $mMin -MetricsMax $mMax -MetricsEquals $mEq }
      else { Test-BoardJsonResult -Lines $lines -From $fromNow -AllowZeroPass:$zero -Probe $pName -MetricsMin $mMin -MetricsMax $mMax -MetricsEquals $mEq }
    return (& $mk $r.Verdict $r.Text)
  }
  if ($Check.Kind -ceq 'latency') {
    if ($incomplete) { return (& $mk 'INVALID' $Src.Why) }
    $r = Test-BoardLatencyCheck $Check $lines $fromNow $Vars
    return (& $mk $r.Verdict $r.Text)
  }
  if ($Check.Kind -ceq 'each') {
    if ($incomplete) { return (& $mk 'INVALID' $Src.Why) }
    $r = Test-BoardEachCheck $Check $lines $fromNow $Vars
    return (& $mk $r.Verdict $r.Text)
  }
  if ($Check.Kind -ceq 'errors') {
    $r = Test-BoardErrorsCheck -Check $Check -Lines $lines -From $fromNow -Vars $Vars
    if ($incomplete) {
      if ($r.Verdict -ceq 'PASS') {
        return (& $mk 'INVALID' "$($r.Text), but cannot certify error count because $($Src.Why)")
      }
      return (& $mk $r.Verdict "$($r.Text) (partial log: $($Src.Why))")
    }
    return (& $mk $r.Verdict $r.Text)
  }
  $pat = if ($Check.ContainsKey('Pattern')) { Expand-BoardText $Check.Pattern $Vars -Regex } else { '' }
  $hits = @(if ($Check.Kind -ceq 'absent') { $lines | Where-Object { $_ -cmatch $pat } } else { $lines | Where-Object { $_ -match $pat } })
  $n = $hits.Count
  $first = if ($n) { Format-BoardClip $hits[0] } else { '' }
  if ($Check.Kind -ceq 'klog-clean') {
    $errors = @($lines | Where-Object { $script:BoardKlogError.IsMatch($_) })
    $events = @(Select-KernelFaultLines ([string[]]$lines))
    if ($errors.Count -eq 0 -and $events.Count -eq 0) {
      if ($incomplete) {
        return (& $mk 'INVALID' "0 E lines and 0 fault events in $($lines.Count) captured lines of $fromNow, but cannot certify clean because $($Src.Why)")
      }
      return (& $mk 'PASS' "kernel log E lines 0, fault and timeout-recovery events 0 in $fromNow ($($lines.Count) lines read)")
    }
    $firstBad = if ($events.Count) { $events[0] } else { $errors[0] }
    $incTag = if ($incomplete) { " (partial log: $($Src.Why))" } else { '' }
    return (& $mk 'FAIL' "kernel log E lines $($errors.Count), fault and timeout-recovery events $($events.Count) in $fromNow$incTag; first: $(Format-BoardClip $firstBad)")
  }
  switch -CaseSensitive ($Check.Kind) {
    'info' {
      $incTag = if ($incomplete) { "; partial log: $($Src.Why)" } else { '' }
      return (& $mk 'INFO' $(if ($n) { "$n line(s); first: $first$incTag" } else { "no line matching /$pat/ in $fromNow$incTag" }))
    }
    'absent' {
      if ($n -eq 0) {
        if ($incomplete) {
          return (& $mk 'INVALID' "0 lines matching /$pat/ in $($lines.Count) captured lines of $fromNow, but cannot certify absent because $($Src.Why)")
        }
        return (& $mk 'PASS' "0 lines matching /$pat/ in $fromNow ($($lines.Count) lines read)")
      }
      $incTag = if ($incomplete) { " (partial log: $($Src.Why))" } else { '' }
      return (& $mk 'FAIL' "$n line(s) matching /$pat/ in $fromNow$incTag; first: $first")
    }
    'match' {
      $isExact = $Check.ContainsKey('Count')
      if ($isExact) {
        $want = [int](Expand-BoardText "$($Check.Count)" $Vars)
        $ok = ($n -eq $want); $wantText = "want $want"
      } else {
        $want = if ($Check.ContainsKey('Min')) { [int]$Check.Min } else { 1 }
        $ok = ($n -ge $want); $wantText = "want at least $want"
      }
      if ($incomplete) {
        if ($isExact) {
          if ($n -gt $want) { return (& $mk 'FAIL' "$n line(s) matching /$pat/ in $fromNow, $wantText (partial log: $($Src.Why)); first: $first") }
          return (& $mk 'INVALID' "$n line(s) matching /$pat/ in $($lines.Count) captured lines of $fromNow ($wantText), but cannot verify exact count because $($Src.Why)")
        }
        if ($ok) { return (& $mk 'PASS' "$n line(s) ($wantText; partial log: $($Src.Why)); first: $first") }
        return (& $mk 'INVALID' "$n line(s) matching /$pat/ in $($lines.Count) captured lines of $fromNow ($wantText), but earlier segments were lost ($($Src.Why))")
      }
      # 以 RESULT 行判通过时，同 probe-result 核对其后的进程退出码（合计模式逐次核对）。
      $late = ''
      $lastResult = ''
      if ($ok -and @($hits | Where-Object { $script:BoardResultHead.IsMatch($_) }).Count) {
        if ($null -ne $Parts) {
          foreach ($p in $Parts) {
            $pl = Get-BoardExitMismatch $p.Lines
            if ($pl) {
              $late = "repeat $($p.Iter) of $($Parts.Count): $pl"
              $lastResult = "$(@($p.Lines | Where-Object { $script:BoardResultHead.IsMatch($_) }) | Select-Object -Last 1)"
              break
            }
          }
        } else {
          $late = Get-BoardExitMismatch $lines
          if ($late) { $lastResult = "$(@($lines | Where-Object { $script:BoardResultHead.IsMatch($_) }) | Select-Object -Last 1)" }
        }
      }
      if ($late) { return (& $mk 'FAIL' "$n line(s) ($wantText), but $late in $fromNow; last RESULT line: $(Format-BoardClip $lastResult)") }
      if ($ok) { return (& $mk 'PASS' "$n line(s) ($wantText); first: $first") }
      if ($n -eq 0) {
        $tail = Format-BoardMissingTail -Pattern $pat -Lines $lines
        return (& $mk 'FAIL' "no line matching /$pat/ in $fromNow ($wantText)$tail")
      }
      return (& $mk 'FAIL' "$n line(s) matching /$pat/ in $fromNow, $wantText; first: $first")
    }
  }
}

# 对一份判据（或 Import-BoardSpec 给出的一个切片）算出全部结果行。
#   -Resolve：脚本块，参数（实例名，'out' 或 'klog'），返回证据文件的路径。
# 返回对象的字段：Verdict（PASS、FAIL、SKIP、INVALID、INFO）、Id（<前缀>.<判据号>）、Text。
function Invoke-BoardChecks {
  param(
    [Parameter(Mandatory)][hashtable]$Spec,
    [Parameter(Mandatory)][hashtable]$Facts,
    [Parameter(Mandatory)][scriptblock]$Resolve,
    [switch]$AllowFast
  )
  $mod = Get-BoardPrefix $Spec
  $need = Test-BoardNeeds $Spec $Facts -AllowFast:$AllowFast
  if ($need.Verdict) {
    $nid = if ($need.PSObject.Properties['Id'] -and $need.Id) { "$($need.Id)" } else { 'needs' }
    return , [pscustomobject]@{ Verdict = $need.Verdict; Id = "$mod.$nid"; Text = $need.Text }
  }

  $cache = @{}
  # 参数引用了取不到的变量、或程序/脚本在板上找不到的步骤（实例名 → 原因），由下面取步骤变量与读来源时填。
  $tainted = @{}
  $missChecked = @{}
  $checkMissingStep = {
    param([string]$StepInst)
    if (-not $StepInst -or $StepInst -ceq 'restart.on' -or $StepInst -ceq 'reboot.on') { return }
    $spChk = Split-BoardFrom $StepInst
    $StepInst = $spChk.Inst
    if ($StepInst.EndsWith('-umd12')) { $StepInst = $StepInst.Substring(0, $StepInst.Length - 6) }
    if (-not $StepInst -or $missChecked.ContainsKey($StepInst)) { return }
    $missChecked[$StepInst] = 1
    $outPath = & $Resolve $StepInst 'out'
    if (-not (Test-Path -LiteralPath $outPath -PathType Leaf)) { return }
    $outSrc = Read-BoardSource -Path $outPath -Kind 'out'
    if ($outSrc.State -ceq 'ok') {
      $badReason = ''
      $hr = Test-BoardHostRejected -Lines $outSrc.Lines -StepName $StepInst
      if ($null -ne $hr) {
        $badReason = $hr.Reason
      } else {
        $mp = Test-BoardMissingProgram -Lines $outSrc.Lines -StepName $StepInst
        if ($null -ne $mp) { $badReason = $mp.Reason }
      }
      if ($badReason) {
        $tainted[$StepInst] = $badReason
        $tainted["$StepInst-umd12"] = $badReason
        $cache[$StepInst] = [pscustomobject]@{ State = 'tainted'; Why = $badReason; Lines = @() }
        $cache["${StepInst}:klog"] = [pscustomobject]@{ State = 'tainted'; Why = $badReason; Lines = @() }
        $cache["$StepInst-umd12"] = [pscustomobject]@{ State = 'tainted'; Why = $badReason; Lines = @() }
        foreach ($es in $script:BoardExtraLogStreams) {
          $tainted["${StepInst}:$es"] = $badReason
          $cache["${StepInst}:$es"] = [pscustomobject]@{ State = 'tainted'; Why = $badReason; Lines = @() }
        }
      }
    }
  }
  # 来源写成 '<实例名>'、'<实例名>:klog' 或 '<实例名>:<驱动流>'。同一个文件只读一次。不作数的步骤按来源无效处理（State 'tainted'）。
  $read = {
    param([string]$From)
    $sp = Split-BoardFrom $From
    $baseInst = $sp.Inst
    $resolveInst = if ($sp.IsExtra) { $From } else { $sp.Inst }
    if (-not $tainted.ContainsKey($baseInst) -and -not $tainted.ContainsKey($resolveInst)) { & $checkMissingStep $baseInst }
    if ($tainted.ContainsKey($resolveInst)) { return [pscustomobject]@{ State = 'tainted'; Why = $tainted[$resolveInst]; Lines = @() } }
    if ($tainted.ContainsKey($baseInst)) { return [pscustomobject]@{ State = 'tainted'; Why = $tainted[$baseInst]; Lines = @() } }
    if (-not $cache.ContainsKey($From)) {
      $cache[$From] = Read-BoardSource -Path (& $Resolve $resolveInst $sp.Kind) -Kind $sp.Kind
    }
    $cache[$From]
  }

  # 合用整板重启的切片（RebootShare）：重启之后的证据要出自重启之后的那一次开机（Test-BoardRebootBoot）。不成立时
  # 重启那一步与其后各步的证据不作数，引用它们的判据、SkipWhen 与 Capture 按来源无效处理；那一行 INVALID 在 SkipWhen
  # 成立时同样写出。
  $boot = Test-BoardRebootBoot -Spec $Spec -Facts $Facts -Resolve $Resolve
  $bootBad = @()
  if ($boot -and $boot.Why) {
    $bootBad = @($boot.Line)
    foreach ($nm in $boot.After) { $tainted[$nm] = $boot.Why; $tainted["$nm-umd12"] = $boot.Why }
  }

  # 不适用的情形：来源有效，且全文符合 SkipWhen 的条件时，整个模块只出一行 SKIP。来源无效时不在这里判，
  # 由后面的判据各出一行 INVALID。
  foreach ($w in @($Spec['SkipWhen'])) {
    if ($null -eq $w) { continue }
    if (Test-BoardSkipHit -When $w -Read $read) {
      $skip = [pscustomobject]@{ Verdict = 'SKIP'; Id = "$mod.$($w.Id)"; Text = (Get-BoardSkipText -When $w -Read $read) }
      if ($bootBad.Count) { return @($bootBad) + $skip }
      return , $skip
    }
  }

  $out = [Collections.Generic.List[object]]::new()
  if ($boot) { $out.Add($boot.Line) }
  # 步骤变量：步骤的 Capture 取到的值与 WaitFor 的实际用时（{<步骤名>.ms}）。它们在证据文件里，这里按 Resolve 重算，
  # 所以回放与上板判的是同一份。取不到时不出本条的行，依赖它的判据各出一行 INVALID 并写原因。
  $stepsByName = @{}
  foreach ($s0 in @($Spec['Steps'])) { if ($s0 -is [hashtable] -and $s0.ContainsKey('Name')) { $stepsByName["$($s0.Name)"] = $s0 } }
  $captures = @{}
  $capBad = @{}
  $capSkipped = @{}
  $stepSkipped = @{}
  $skipIfEval = @{}
  # 没有取到的前提（Capture 项写了 Premise）：切片只出这几行 INVALID，其余判据不判（执行层也没有运行后面的步骤）。
  $premBad = [Collections.Generic.List[object]]::new()
  foreach ($inst in @(Get-BoardStepInstances $Spec $Facts)) {
    $st = $inst.Step
    $stName = "$($st.Name)"
    $baseName = Get-BoardInstBaseName $inst
    # 步骤按读数跳过（SkipIf）：每个步骤求一次值；成立时写一行 SKIP 并标为跳过，求不出时写一行 INVALID 并标为不作数。
    if ($st['SkipIf']) {
      if (-not $skipIfEval.ContainsKey($stName)) {
        $sk = Test-BoardStepSkipIf -SkipIf $st.SkipIf -Vars $captures -Facts $Facts -CapBad $capBad -CapSkipped $capSkipped
        if ($sk.State -ceq 'skip') {
          $out.Add([pscustomobject]@{ Verdict = 'SKIP'; Id = "$mod.$stName.skip"; Text = $sk.Text })
          $skipIfEval[$stName] = $sk
        } elseif ($sk.State -ceq 'invalid') {
          $why = "the SkipIf condition of step $stName could not be evaluated: $($sk.Text)"
          $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = "$mod.$stName.skip"; Text = $why })
          $skipIfEval[$stName] = [pscustomobject]@{ State = 'invalid'; Verdict = 'INVALID'; Text = $why }
        } else {
          $skipIfEval[$stName] = $sk
        }
      }
      $sk = $skipIfEval[$stName]
      if ($sk.State -ceq 'skip') {
        $whySkip = "step $stName was skipped: $($sk.Text)"
        foreach ($skKey in @($inst.Name, "$($inst.Name)-umd12", $baseName, "$baseName-umd12", $stName, "$stName-umd12")) {
          $stepSkipped[$skKey] = $whySkip
        }
        foreach ($cp in @(Get-BoardCaptureList $st)) { $capSkipped["$($cp.Name)"] = $whySkip }
        continue
      }
      if ($sk.State -ceq 'invalid') {
        foreach ($tKey in @($inst.Name, "$($inst.Name)-umd12", $baseName, "$baseName-umd12", $stName, "$stName-umd12")) {
          $tainted[$tKey] = $sk.Text
        }
        foreach ($cp in @(Get-BoardCaptureList $st)) { $capBad["$($cp.Name)"] = $sk.Text }
        continue
      }
    }
    # 参数引用了取不到的变量：这一步不知道那个值就运行了，它的输出与内核日志不作数（文件头 Capture 一段）。
    $stepAct = if ($st['Action']) { "$($st['Action'])" } else { 'run' }
    $used = @(@(@($st['Exe']) + @($st['Args'])) | Where-Object { $null -ne $_ } |
        ForEach-Object { $script:BoardPlaceholder.Matches("$_") } | ForEach-Object { $_.Groups[1].Value } |
        Where-Object { $capBad.ContainsKey($_) -or $capSkipped.ContainsKey($_) })
    if ($used.Count) {
      $uWhy = if ($capBad.ContainsKey($used[0])) { $capBad[$used[0]] } else { $capSkipped[$used[0]] }
      $tainted[$inst.Name] = "the step $($inst.Name) ran without a known {$($used[0])}: $uWhy"
    } elseif ($stepAct -ceq 'run' -or $stepAct -ceq 'host-run' -or $stepAct -ceq 'host-agent') {
      & $checkMissingStep "$($inst.Name)"
    }
    # linkr-snap 的 Judge（G8）：在此按步骤次序判读（回放与在线同判，只读证据目录）。
    if ($stepAct -ceq 'linkr-snap' -and $st.ContainsKey('Judge') -and $st['Judge'] -is [hashtable]) {
      $jg = $st['Judge']
      $jId = "$mod.$($inst.Name).judge"
      $jVarsBad = @()
      $jVarsSkip = @()
      $jStrs = [Collections.Generic.List[string]]::new()
      foreach ($jk in 'Target', 'Rgb', 'Rect', 'SrcSize', 'CenterRgb', 'Ref') {
        if ($jg.ContainsKey($jk)) { $jStrs.Add("$($jg[$jk])") }
      }
      if ($jg.ContainsKey('Regions')) {
        foreach ($rg in @($jg['Regions'])) {
          if ($rg -is [hashtable]) {
            foreach ($rk in 'Rect', 'Rgb') { if ($rg.ContainsKey($rk)) { $jStrs.Add("$($rg[$rk])") } }
          }
        }
      }
      foreach ($js in $jStrs) {
        foreach ($m in $script:BoardPlaceholder.Matches($js)) {
          $vn = $m.Groups[1].Value
          if ($capBad.ContainsKey($vn)) { $jVarsBad += $vn }
          elseif ($capSkipped.ContainsKey($vn)) { $jVarsSkip += $vn }
        }
      }
      if ($bootBad.Count -and $boot.After -ccontains $inst.Name) {
        $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = $jId; Text = $boot.Why })
      } elseif ($jVarsBad.Count) {
        $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = $jId; Text = $capBad[$jVarsBad[0]] })
      } elseif ($jVarsSkip.Count) {
        $out.Add([pscustomobject]@{ Verdict = 'SKIP'; Id = $jId; Text = $capSkipped[$jVarsSkip[0]] })
      } elseif ($jg.ContainsKey('ScreenFrom') -and (Get-BoardFromSkipped -StepSkipped $stepSkipped -From "$($jg['ScreenFrom'])")) {
        $out.Add([pscustomobject]@{ Verdict = 'SKIP'; Id = $jId; Text = (Get-BoardFromSkipped -StepSkipped $stepSkipped -From "$($jg['ScreenFrom'])") })
      } else {
        $outPath = & $Resolve $inst.Name 'out'
        $evDir = Split-Path -Path $outPath -Parent
        $jpgPath = if ($outPath -match '(?i)\.(jpg|jpeg|png|bmp)$') { $outPath } else { Join-Path $evDir "$($inst.Name).jpg" }
        $jr = Invoke-BoardSnapJudge -Judge $jg -ImagePath $jpgPath -EvidenceDir $evDir -InstName $inst.Name -Facts $Facts -Vars $captures -ReadScreen $read -DebugDir ''
        $out.Add([pscustomobject]@{ Verdict = $jr.Verdict; Id = $jId; Text = $jr.Text })
      }
    }
    $cps = @(Get-BoardCaptureList $st)
    if ($cps.Count) {
      $src = & $read "$($inst.Name)"
      $prem = Get-BoardPremises $st
      # 前提不成立时写出这一步读到了什么：输出的前 8 行（运行器加的 BG-* 与 exit= 行不算）。
      $shown = if ($src.State -eq 'ok') {
        $ls = @($src.Lines | Where-Object { "$_".Trim() -ne '' -and $_ -notmatch '^(BG-|exit=)' } | Select-Object -First 8)
        if ($ls.Count) { "the step $($inst.Name) read: " + (@($ls | ForEach-Object { Format-BoardClip "$_" }) -join ' | ') } else { "the step $($inst.Name) printed nothing" }
      } else { "the step $($inst.Name) has no output: $($src.Why)" }
      # 同名的几项是同一个值的几种读数：逐项取，到这个名字的最后一项时定值（取到的几种必须相同）。
      $lastOf = @{}
      for ($i = 0; $i -lt $cps.Count; $i++) { $lastOf["$($cps[$i].Name)"] = $i }
      $seen = @{}
      for ($i = 0; $i -lt $cps.Count; $i++) {
        $cp = $cps[$i]
        $nm = "$($cp.Name)"
        if (-not $seen.ContainsKey($nm)) {
          $seen[$nm] = [pscustomobject]@{ Found = [Collections.Generic.List[object]]::new(); Pats = [Collections.Generic.List[string]]::new(); Blocked = '' }
        }
        $r = $seen[$nm]
        if ($src.State -eq 'ok') {
          $refs = @($script:BoardPlaceholder.Matches("$($cp.Pattern)") | ForEach-Object { $_.Groups[1].Value })
          $miss = @($refs | Where-Object { -not $captures.ContainsKey($_) })
          if ($miss.Count) {
            if (-not $r.Blocked) { $r.Blocked = $(if ($capBad.ContainsKey($miss[0])) { $capBad[$miss[0]] } else { "{$($miss[0])} is not known" }) }
          } else {
            $pat = Expand-BoardText "$($cp.Pattern)" $captures -Regex
            $r.Pats.Add($pat)
            $rx = [regex]::new($pat)
            foreach ($l in $src.Lines) {
              $m = $rx.Match($l)
              if (-not $m.Success) { continue }
              $v = if ($m.Groups['value'].Success) { $m.Groups['value'].Value } elseif ($m.Groups.Count -gt 1) { $m.Groups[1].Value } else { $m.Value }
              $r.Found.Add([pscustomobject]@{ Value = "$v"; Pattern = $pat; Line = $l })
              break
            }
          }
        }
        if ($lastOf[$nm] -ne $i) { continue }
        $row = $null
        if ($src.State -ne 'ok') {
          $capBad[$nm] = "the capture {$nm} of the step $($inst.Name) could not be read: $($src.Why)"
          $row = 'INVALID'
        } else {
          $vals = @($r.Found | ForEach-Object { $_.Value } | Select-Object -Unique)
          $each = (@($r.Found) | ForEach-Object { "'$($_.Value)' by /$($_.Pattern)/: $(Format-BoardClip $_.Line)" }) -join '; '
          if ($vals.Count -gt 1) {
            # 几种读数不一致：认不出这个值，判 INVALID 并写出每种读数的原文。
            $capBad[$nm] = "the readings of {$nm} in $($inst.Name) disagree: $each"
            $row = 'INVALID'
          } elseif ($vals.Count -eq 1) {
            $captures[$nm] = "$($vals[0])"
            if ($r.Found.Count -gt 1) {
              $out.Add([pscustomobject]@{ Verdict = 'INFO'; Id = "$mod.capture.$nm"; Text = "{$nm} = '$($vals[0])', $($r.Found.Count) readings agree: $each" })
            }
          } elseif ($r.Blocked) {
            $capBad[$nm] = $r.Blocked
          } else {
            $capBad[$nm] = "no line matching /$($r.Pats -join '/ or /')/ in $($inst.Name) to capture {$nm}"
            $row = 'FAIL'
          }
        }
        if ($row -and $prem.Contains($nm)) {
          # 前提没有取到：不是被测功能的错，切片判 INVALID，原文写前提、缺什么与这一步读到了什么。
          # 因引用的值取不到而没有取的（$row 为空）不另出行：那个值自己有一行。
          $premBad.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = "$mod.premise.$nm"; Text = "$($prem[$nm]) Missing: $($capBad[$nm]); $shown" })
        } elseif ($row) {
          $out.Add([pscustomobject]@{ Verdict = $row; Id = "$mod.capture.$nm"; Text = $capBad[$nm] })
        }
      }
    }
    if ($st['WaitFor']) {
      # 重启之后的开机不对时（合用整板重启，见上）这一步的用时同样不作数。
      if ($bootBad.Count -and $boot.After -ccontains $inst.Name) { $capBad["$($inst.Name).ms"] = $boot.Why; continue }
      # WaitFor 的用时由执行层写在 <实例名>-wait.txt：WAIT <实例名> ms=<毫秒> attempt=<次> matched=yes|no。
      $outPath = & $Resolve $inst.Name 'out'
      $waitPath = Join-Path (Split-Path -Path $outPath -Parent) "$($inst.Name)-wait.txt"
      $waited = Read-BoardSource -Path $waitPath
      $line = @($waited.Lines | Where-Object { $_ -match '^WAIT\s' }) | Select-Object -First 1
      if (-not $line -or "$line" -notmatch 'ms=(\d+).*matched=(yes|no)') {
        $capBad["$($inst.Name).ms"] = "the step $($inst.Name) has no WaitFor result in $(Split-Path -Path $waitPath -Leaf): its budget is not known"
        continue
      }
      if ($Matches[2] -cne 'yes') {
        $capBad["$($inst.Name).ms"] = "the step $($inst.Name) did not arrive within its WaitFor budget, so {$($inst.Name).ms} is not known"
        continue
      }
      $captures["$($inst.Name).ms"] = "$($Matches[1])"
    }
    if ($premBad.Count) { break }
  }
  if ($premBad.Count) { return $premBad.ToArray() }

  # 每个 Extract 的各项；来源无效或项数不足时记下结果行，依赖它的判据不再出行。
  $items = @{ arch = @(@($Facts['probe.arches']) | Where-Object { $_ } | ForEach-Object { @{ arch = "$_" } }) }
  $broken = @{}
  # 来源写在交集为空的 PerArch 步骤或被 SkipIf 跳过的步骤上的 Extract：记下 SKIP 的原文，依赖它的判据各出一行 SKIP（不多出 Extract 的行）。
  $noArch = @{}
  foreach ($e in @($Spec['Extract'])) {
    if ($null -eq $e) { continue }
    # 不适用的情形（这一步要的模式显示器没有）：不取，依赖它的判据各出一行 SKIP，与架构交集为空同一出法。
    if ($e['SkipWhen'] -and (Test-BoardSkipHit -When $e.SkipWhen -Read $read)) { $noArch[$e.Name] = Get-BoardSkipText -When $e.SkipWhen -Read $read; continue }
    if ($e.ContainsKey('From')) {
      $skWhy = Get-BoardFromSkipped -StepSkipped $stepSkipped -From "$($e.From)"
      if ($skWhy) { $noArch[$e.Name] = $skWhy; continue }
    }
    # 来源写了 {arch} 时每个架构各取一遍，每一项另带变量 arch；任何一个架构取不到，整个 Extract 作废。
    $bases = @(@{})
    if ($e.ContainsKey('From') -and $e.From.Contains('{arch}')) {
      $lim = Get-BoardFromArches $Spec $Facts $e.From
      if ($lim -and -not @($lim.Arches).Count) { $noArch[$e.Name] = $lim.Skip; continue }
      $bases = @(if ($lim) { @($lim.Arches) | ForEach-Object { @{ arch = "$_" } } } else { @($items['arch']) })
    }
    $eRep = if ($e.ContainsKey('From')) { Get-BoardRepeatTarget $stepsByName "$($e.From)" } else { $null }
    $eRepAll = ($null -ne $eRep) -and ("$($e['Repeat'])" -ceq 'all')
    if ($null -ne $eRep -and -not $eRepAll) {
      $bases = @(foreach ($b in $bases) {
          for ($rk = 1; $rk -le $eRep.Count; $rk++) { $nb = @{} + $b; $nb['iter'] = "$rk"; $nb }
        })
    }
    $rx = [regex]::new($e.Pattern)
    $min = if ($e.ContainsKey('Min')) { [int]$e.Min } else { 1 }
    $list = [Collections.Generic.List[hashtable]]::new()
    foreach ($base in $bases) {
      $repTag = ''
      # Rows：判据文件里写的参考表，当作一份总是有效的来源。
      if ($e.ContainsKey('Rows')) {
        $from = 'Rows'
        $src = [pscustomobject]@{ State = 'ok'; Why = ''; Lines = @($e.Rows | ForEach-Object { "$_" }) }
      } elseif ($eRepAll) {
        $bName = Expand-BoardText $eRep.Base $base
        $src = Read-BoardRepeatAll -BaseName $bName -Umd $eRep.Umd -Kind $eRep.Kind -Count $eRep.Count -Read $read -Stream $eRep.Stream
        $from = $src.Label
        $repTag = "across $($eRep.Count) repeat(s): "
      } elseif ($null -ne $eRep) {
        $bName = Expand-BoardText $eRep.Base $base
        $from = "$bName-$($base.iter)$($eRep.Umd)$($eRep.Suffix)"
        $src = & $read $from
        $repTag = "repeat $($base.iter) of $($eRep.Count): "
      } else {
        $from = Expand-BoardText $e.From $base
        $src = & $read $from
      }
      if ($src.State -ne 'ok') {
        $broken[$e.Name] = 1
        $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = "$mod.extract.$($e.Name)"; Text = "$repTag$($src.Why)" })
        continue
      }
      $lines = $src.Lines
      if ($e['After'] -or $e['Until']) {
        $rg = Select-BoardRange -Lines $src.Lines -After "$($e['After'])" -Until "$($e['Until'])"
        if ($rg.Why) {
          $broken[$e.Name] = 1
          $out.Add([pscustomobject]@{ Verdict = 'FAIL'; Id = "$mod.extract.$($e.Name)"; Text = "$repTag$($rg.Why) in $from" })
          continue
        }
        $lines = $rg.Lines
        $from += $rg.Where
      }
      $got = 0
      $joinSeen = @{}
      foreach ($l in $lines) {
        $m = $rx.Match($l)
        if (-not $m.Success) { continue }
        $h = @{} + $base
        foreach ($g in $rx.GetGroupNames()) { if ($g -notmatch '^\d+$') { $h[$g] = $m.Groups[$g].Value } }
        if ($e.ContainsKey('Join')) {
          if ($broken.ContainsKey($e.Join) -or -not $items.ContainsKey($e.Join)) { continue }
          $cands = @($items[$e.Join] | Where-Object {
              "$($_[$e.On])" -ceq "$($h[$e.On])" -and
              (-not $h.ContainsKey('arch') -or -not $_.ContainsKey('arch') -or $_['arch'] -ceq $h['arch']) -and
              (-not $h.ContainsKey('iter') -or -not $_.ContainsKey('iter') -or $_['iter'] -ceq $h['iter'])
            })
          if (-not $cands.Count) { continue }
          # 右表同键有多条（例如 POST 交还与 StopDevice 两次配对写回）时按出现次序逐条配对；
          # 仅 1 条（查找表 / 单次基准）或超出右表条数时取首条。
          $jArch = if ($h.ContainsKey('arch')) { "$($h['arch'])" } else { '' }
          $jIter = if ($h.ContainsKey('iter')) { "$($h['iter'])" } else { '' }
          $jKey = "$($h[$e.On])`0$jArch`0$jIter"
          $jIdx = if ($joinSeen.ContainsKey($jKey)) { $joinSeen[$jKey] } else { 0 }
          $joinSeen[$jKey] = $jIdx + 1
          $other = if ($cands.Count -gt 1 -and $jIdx -lt $cands.Count) { $cands[$jIdx] } else { $cands[0] }
          foreach ($k in $other.Keys) { if (-not $h.ContainsKey($k)) { $h[$k] = $other[$k] } }
        }
        $list.Add($h); $got++
      }
      if ($got -lt $min) {
        $broken[$e.Name] = 1
        $tail = if ($got -eq 0) { Format-BoardMissingTail -Pattern "$($e.Pattern)" -Lines $lines } else { '' }
        $miss = "${repTag}$got line(s) matching /$($e.Pattern)/ in $from, want at least $min$tail"
        # 写了 Premise 的：取不到是前提不满足（例如装的是不写这一行的旧驱动），判 INVALID，不判 FAIL。
        if ($e['Premise']) {
          $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = "$mod.premise.$($e.Name)"; Text = "$($e.Premise) Missing: $miss" })
        } else {
          $out.Add([pscustomobject]@{ Verdict = 'FAIL'; Id = "$mod.extract.$($e.Name)"; Text = $miss })
        }
      }
    }
    if (-not $broken.ContainsKey($e.Name)) { $items[$e.Name] = $list.ToArray() }
  }

  foreach ($c in @($Spec.Checks)) {
    if ($null -eq $c) { continue }
    # 来源所在的 PerArch 步骤与板上探针的架构没有交集，或所引步骤被 SkipIf 跳过：这一条判据出一行 SKIP，
    # 编号里的 {arch}、{iter} 写成 none。
    $skip = ''
    if ($c.ContainsKey('ForEach') -and -not $items.ContainsKey("$($c.ForEach)") -and $noArch.ContainsKey("$($c.ForEach)")) {
      $skip = $noArch["$($c.ForEach)"]
    } elseif ($c.ContainsKey('From') -and $c.From.Contains('-{arch}')) {
      $lim = Get-BoardFromArches $Spec $Facts $c.From
      if ($lim -and -not @($lim.Arches).Count) { $skip = $lim.Skip }
    }
    if (-not $skip -and $c.ContainsKey('From')) {
      $skip = Get-BoardFromSkipped -StepSkipped $stepSkipped -From "$($c.From)"
    }
    if (-not $skip -and $noArch.Count) {
      foreach ($nk in $noArch.Keys) {
        if ($items.ContainsKey($nk)) { continue }
        foreach ($f in 'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals') {
          if ($c.ContainsKey($f) -and "$($c[$f])".Contains("{#$nk}")) { $skip = $noArch[$nk]; break }
        }
        if (-not $skip) {
          foreach ($e in @(Get-BoardNestedCheckTexts -Check $c)) {
            if ("$($e.Text)".Contains("{#$nk}")) { $skip = $noArch[$nk]; break }
          }
        }
        if ($skip) { break }
      }
    }
    if (-not $skip -and $capSkipped.Count) {
      $csKeys = @(if ($c.Kind -ceq 'order') {
        'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response', 'Before', 'After'
      } else {
        'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response'
      })
      foreach ($f in $csKeys) {
        if (-not $c.ContainsKey($f)) { continue }
        foreach ($m in $script:BoardPlaceholder.Matches("$($c[$f])")) {
          $vn = $m.Groups[1].Value
          if ($capSkipped.ContainsKey($vn) -and -not $capBad.ContainsKey($vn)) { $skip = $capSkipped[$vn]; break }
        }
        if ($skip) { break }
      }
      if (-not $skip) {
        foreach ($e in @(Get-BoardNestedCheckTexts -Check $c)) {
          foreach ($m in $script:BoardPlaceholder.Matches("$($e.Text)")) {
            $vn = $m.Groups[1].Value
            if ($capSkipped.ContainsKey($vn) -and -not $capBad.ContainsKey($vn)) { $skip = $capSkipped[$vn]; break }
          }
          if ($skip) { break }
        }
      }
      if (-not $skip -and $c.ContainsKey('Allow') -and $null -ne $c['Allow']) {
        foreach ($al in @($c['Allow'])) {
          if ($al -isnot [hashtable]) { continue }
          foreach ($mk in $script:BoardErrAllowMatchers) {
            if (-not $al.ContainsKey($mk)) { continue }
            foreach ($m in $script:BoardPlaceholder.Matches("$($al[$mk])")) {
              $vn = $m.Groups[1].Value
              if ($capSkipped.ContainsKey($vn) -and -not $capBad.ContainsKey($vn)) { $skip = $capSkipped[$vn]; break }
            }
            if ($skip) { break }
          }
          if ($skip) { break }
        }
      }
    }
    $swOnRepeat = $c['SkipWhen'] -is [hashtable] -and $null -ne (Get-BoardRepeatTarget $stepsByName "$($c.SkipWhen.From)")
    if (-not $skip -and $c['SkipWhen'] -and -not $swOnRepeat -and (Test-BoardSkipHit -When $c.SkipWhen -Read $read)) {
      $skip = Get-BoardSkipText -When $c.SkipWhen -Read $read
    }
    if ($skip) {
      $vars = @{ arch = 'none'; iter = 'none' }
      foreach ($k in $items.Keys) { $vars["#$k"] = 0 }
      foreach ($k in $noArch.Keys) { $vars["#$k"] = 0 }
      foreach ($k in $captures.Keys) { if (-not $vars.ContainsKey($k)) { $vars[$k] = $captures[$k] } }
      $out.Add([pscustomobject]@{ Verdict = 'SKIP'; Id = "$mod." + (Expand-BoardText $c.Id $vars); Text = $skip })
      continue
    }
    # 引用作废 Extract 项数（{#名字}）的判据：Extract 那一行已写明原因，这条不再出行，与 ForEach 它时相同。不跳过时
    # 展开报 unknown placeholder，运行器整批停下（12-07 00:39 一批 D12-SHR-RES:share-ds 的 Count = '{#adapter}'）。
    $deadRef = @(foreach ($k in $broken.Keys) {
        $deadHit = $false
        foreach ($f in 'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals') { if ($c.ContainsKey($f) -and "$($c[$f])".Contains("{#$k}")) { $deadHit = $true } }
        foreach ($e in @(Get-BoardNestedCheckTexts -Check $c)) { if ("$($e.Text)".Contains("{#$k}")) { $deadHit = $true } }
        if ($deadHit) { $k }
      })
    if ($deadRef.Count) { continue }
    $each = @(@{})
    if ($c.ContainsKey('ForEach')) {
      if ($broken.ContainsKey($c.ForEach)) { continue }
      if (-not $items.ContainsKey($c.ForEach)) { throw "board-checks: $($Spec.File) check '$($c.Id)' iterates over unknown '$($c.ForEach)'" }
      $each = @($items[$c.ForEach])
      # 来源写在带 Arches 的 PerArch 步骤上时，只对这一步实际展开的架构各判一次。
      if ($c.ForEach -ceq 'arch' -and $c.ContainsKey('From') -and $c.From.Contains('-{arch}')) {
        $lim = Get-BoardFromArches $Spec $Facts $c.From
        if ($lim) { $each = @($each | Where-Object { @($lim.Arches) -ccontains "$($_['arch'])" }) }
      }
    }
    foreach ($item in $each) {
      # 当前项的变量，另加每个 Extract 的项数 {#名字}（有 arch/iter 时只数同一架构/同一次的）与步骤变量（Capture、WaitFor 的用时）。
      $vars = @{} + $item
      foreach ($k in $items.Keys) {
        $vars["#$k"] = @($items[$k] | Where-Object {
            (-not $item.ContainsKey('arch') -or -not $_.ContainsKey('arch') -or $_['arch'] -ceq $item['arch']) -and
            (-not $item.ContainsKey('iter') -or -not $_.ContainsKey('iter') -or $_['iter'] -ceq $item['iter'])
          }).Count
      }
      foreach ($k in $captures.Keys) { if (-not $vars.ContainsKey($k)) { $vars[$k] = $captures[$k] } }
      # 取不到的步骤变量（Capture 没有那一行、WaitFor 没有等到）：引用它的判据各出一行 INVALID 并写原因。
      $blocked = @()
      $blKeys = @(if ($c.Kind -ceq 'order') {
        'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response', 'Before', 'After'
      } else {
        'Id', 'From', 'Pattern', 'Count', 'Value', 'Min', 'Max', 'Equals', 'Start', 'End', 'Trigger', 'Response'
      })
      foreach ($k in $blKeys) {
        if (-not $c.ContainsKey($k)) { continue }
        foreach ($m in $script:BoardPlaceholder.Matches("$($c[$k])")) { if ($capBad.ContainsKey($m.Groups[1].Value)) { $blocked += $m.Groups[1].Value } }
        foreach ($n in $capBad.Keys) { if ("$($c[$k])".Contains("{$n}") -and -not ($script:BoardPlaceholder.IsMatch("{$n}"))) { $blocked += $n } }
      }
      foreach ($e in @(Get-BoardNestedCheckTexts -Check $c)) {
        $tx = "$($e.Text)"
        foreach ($m in $script:BoardPlaceholder.Matches($tx)) { if ($capBad.ContainsKey($m.Groups[1].Value)) { $blocked += $m.Groups[1].Value } }
        foreach ($n in $capBad.Keys) { if ($tx.Contains("{$n}") -and -not ($script:BoardPlaceholder.IsMatch("{$n}"))) { $blocked += $n } }
      }
      if ($c.ContainsKey('Allow') -and $null -ne $c['Allow']) {
        foreach ($al in @($c['Allow'])) {
          if ($al -isnot [hashtable]) { continue }
          foreach ($mk in $script:BoardErrAllowMatchers) {
            if (-not $al.ContainsKey($mk)) { continue }
            foreach ($m in $script:BoardPlaceholder.Matches("$($al[$mk])")) { if ($capBad.ContainsKey($m.Groups[1].Value)) { $blocked += $m.Groups[1].Value } }
          }
        }
      }
      if ($blocked.Count) {
        $bVars = @{} + $vars
        if (-not $bVars.ContainsKey('iter')) { $bVars['iter'] = 'none' }
        $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = "$mod." + (Expand-BoardText $c.Id $bVars); Text = $capBad[$blocked[0]] })
        continue
      }
      # 数值判定不读来源文件：它比的是变量与事实。
      if ($c.Kind -ceq 'value') {
        $id = "$mod." + (Expand-BoardText $c.Id $vars)
        $r = Test-BoardValueCheck $c $vars $Facts
        $out.Add([pscustomobject]@{ Verdict = $r.Verdict; Id = $id; Text = $r.Text })
        continue
      }
      $repTarget = if (-not $vars.ContainsKey('iter')) { Get-BoardRepeatTarget $stepsByName "$($c.From)" } else { $null }
      if ($null -ne $repTarget -and "$($c['Repeat'])" -ceq 'all') {
        $id = "$mod." + (Expand-BoardText $c.Id $vars)
        if ($swOnRepeat) {
          $swRep = Get-BoardRepeatTarget $stepsByName "$($c.SkipWhen.From)"
          $swSrc = Read-BoardRepeatAll -BaseName (Expand-BoardText $swRep.Base $vars) -Umd $swRep.Umd -Kind $swRep.Kind -Count $swRep.Count -Read $read -Stream $swRep.Stream
          $swRead = { param([string]$f) $swSrc }.GetNewClosure()
          if (Test-BoardSkipHit -When $c.SkipWhen -Read $swRead) {
            $out.Add([pscustomobject]@{ Verdict = 'SKIP'; Id = $id; Text = "across $($repTarget.Count) repeat(s) ($($swSrc.Label)): $(Get-BoardSkipText -When $c.SkipWhen -Read $swRead)" })
            continue
          }
        }
        $bName = Expand-BoardText $repTarget.Base $vars
        $src = Read-BoardRepeatAll -BaseName $bName -Umd $repTarget.Umd -Kind $repTarget.Kind -Count $repTarget.Count -Read $read -Stream $repTarget.Stream
        $out.Add((Invoke-BoardSingleCheck -Check $c -Vars $vars -Id $id -From $src.Label -Src $src -PrefixText "across $($repTarget.Count) repeat(s) ($($src.Label)): " -Parts $src.Parts))
        continue
      }
      if ($null -ne $repTarget) {
        for ($rk = 1; $rk -le $repTarget.Count; $rk++) {
          $ivars = @{} + $vars
          $ivars['iter'] = "$rk"
          $idBase = Expand-BoardText $c.Id $ivars
          $id = if ($c.Id.Contains('{iter}')) { "$mod.$idBase" } else { "$mod.$idBase.$rk" }
          $bName = Expand-BoardText $repTarget.Base $ivars
          $from = "$bName-$rk$($repTarget.Umd)$($repTarget.Suffix)"
          if ($swOnRepeat) {
            $swRep = Get-BoardRepeatTarget $stepsByName "$($c.SkipWhen.From)"
            $swBName = Expand-BoardText $swRep.Base $ivars
            $swCopy = @{} + $c.SkipWhen
            $swCopy['From'] = "$swBName-$rk$($swRep.Umd)$($swRep.Suffix)"
            if (Test-BoardSkipHit -When $swCopy -Read $read) {
              $out.Add([pscustomobject]@{ Verdict = 'SKIP'; Id = $id; Text = "repeat $rk of $($repTarget.Count): $(Get-BoardSkipText -When $swCopy -Read $read)" })
              continue
            }
          }
          $src = & $read $from
          $out.Add((Invoke-BoardSingleCheck -Check $c -Vars $ivars -Id $id -From $from -Src $src -PrefixText "repeat $rk of $($repTarget.Count): "))
        }
        continue
      }
      $id = "$mod." + (Expand-BoardText $c.Id $vars)
      $from = Expand-BoardText $c.From $vars
      $src = & $read $from
      $out.Add((Invoke-BoardSingleCheck -Check $c -Vars $vars -Id $id -From $from -Src $src))
    }
  }
  , $out.ToArray()
}

# 结果行的写法：<结果> <前缀>.<判据号>: <原文>
function Format-BoardLine {
  param([Parameter(Mandatory)]$Result)
  '{0} {1}: {2}' -f $Result.Verdict, $Result.Id, $Result.Text
}

# 汇总：有 FAIL 时整体 FAIL（退出码 1）；没有 FAIL 而有 INVALID 时整体 INVALID（退出码 2）；其余 PASS（退出码 0）。
function Get-BoardSummary {
  param([AllowEmptyCollection()][object[]]$Results = @())
  $n = @{ PASS = 0; FAIL = 0; SKIP = 0; INVALID = 0 }
  foreach ($r in $Results) { if ($n.ContainsKey($r.Verdict)) { $n[$r.Verdict]++ } }
  $v = 'PASS'; $code = 0
  if ($n.FAIL) { $v = 'FAIL'; $code = 1 } elseif ($n.INVALID) { $v = 'INVALID'; $code = 2 }
  [pscustomobject]@{ Verdict = $v; Exit = $code; Counts = $n
    Line = "BOARD-RUN: $v (pass=$($n.PASS) fail=$($n.FAIL) skip=$($n.SKIP) invalid=$($n.INVALID))" }
}

# 一项开关补上缺省值（Scope 缺省 Parameters，Restart 缺省 none），返回 Scope、Name、Value（整数）与 Restart。
# 开关串与 -List 的开关行都按它写，判据不写 Scope、Restart 时两处写出的值相同。
function Get-BoardSwitch([Parameter(Mandatory)][hashtable]$Switch) {
  [pscustomobject]@{
    Scope = if ($Switch['Scope'] -ceq 'ClassKey') { 'ClassKey' } else { 'Parameters' }
    Name = "$($Switch['Name'])"
    Value = [long]$Switch['Value']
    Restart = if ($Switch['Restart']) { "$($Switch['Restart'])" } else { 'none' }
  }
}

# 一个切片的开关写成可比较的串：各项 '<Scope>\<Name>=<Value>/<Restart>' 按序数排序后以 ';' 相接；没有开关时为空串。
function Get-BoardSwitchKey {
  param([Parameter(Mandatory)][hashtable]$Spec)
  $parts = [Collections.Generic.List[string]]::new()
  foreach ($w in @($Spec['Switches'])) {
    if ($null -eq $w) { continue }
    $x = Get-BoardSwitch $w
    $parts.Add("$($x.Scope)\$($x.Name)=$($x.Value)/$($x.Restart)")
  }
  $a = $parts.ToArray()
  [Array]::Sort($a, [StringComparer]::Ordinal)
  $a -join ';'
}

# 合用整板重启的键：切片键 RebootShare 与包档位（Package，没写时 base），'<名>|<档位>'；没写 RebootShare 时为空串。
# 同一组（开关相同）里这个键相同的切片合用一次整板重启（文件头“切片键 RebootShare”）。
function Get-BoardRebootShareKey([hashtable]$Spec) {
  if (-not $Spec['RebootShare']) { return '' }
  "$($Spec.RebootShare)|$(if ($Spec['Package']) { $Spec.Package } else { 'base' })"
}

# 同一组里合用整板重启的计划项排在一起：同键的各项移到其中第一项的位置，其余保持原次序。
function Join-BoardRebootShares([object[]]$Items) {
  $done = @{}
  for ($i = 0; $i -lt @($Items).Count; $i++) {
    $k = Get-BoardRebootShareKey $Items[$i].Spec
    if (-not $k) { $Items[$i]; continue }
    if ($done.ContainsKey($k)) { continue }
    $done[$k] = 1
    foreach ($x in $Items[$i..(@($Items).Count - 1)]) { if ((Get-BoardRebootShareKey $x.Spec) -ceq $k) { $x } }
  }
}

# 把计划里的各项（带 Spec 的对象，Spec 是一个切片）分组，规则见文件头“分组”。
# 返回各组：Key（开关串）、Restart（组内有要求重启 GPU 设备的开关）、Reboot（组内有要求整板重启的开关）、
# Items（原样的计划项，保持原次序；合用整板重启的几项排在一起）。
function Group-BoardSlices {
  param([AllowEmptyCollection()][object[]]$Items = @())
  $plain = [Collections.Generic.List[object]]::new()
  # 没有开关、合用整板重启的切片：同键的合成一组，排在其中第一片的位置。
  $plainShare = @{}
  $byKey = [ordered]@{}
  foreach ($it in $Items) {
    $k = Get-BoardSwitchKey $it.Spec
    if (-not $k) {
      $rk = Get-BoardRebootShareKey $it.Spec
      if ($rk -and $plainShare.ContainsKey($rk)) { $plainShare[$rk].Add($it); continue }
      $one = [Collections.Generic.List[object]]::new()
      $one.Add($it)
      if ($rk) { $plainShare[$rk] = $one }
      $plain.Add($one)
      continue
    }
    if (-not $byKey.Contains($k)) { $byKey[$k] = [Collections.Generic.List[object]]::new() }
    $byKey[$k].Add($it)
  }
  $keys = @($byKey.Keys | ForEach-Object { [pscustomobject]@{ Key = $_; Restart = ($_ -match '/gpu-device(;|$)'); Reboot = ($_ -match '/reboot(;|$)') } })
  $rank = { if ($_.Reboot) { 2 } elseif ($_.Restart) { 1 } else { 0 } }
  $sorted = @($keys | Sort-Object -Property @{ Expression = $rank }, @{ Expression = { $_.Key } } -CaseSensitive)
  foreach ($p in $plain) { [pscustomobject]@{ Key = ''; Restart = $false; Reboot = $false; Items = $p.ToArray() } }
  foreach ($k in $sorted) { [pscustomobject]@{ Key = $k.Key; Restart = $k.Restart; Reboot = $k.Reboot; Items = @(Join-BoardRebootShares $byKey[$k.Key].ToArray()) } }
}

# 一个切片对开发板的扰动，供上板计划排序（tools\board\compose-batch.py 经 board-run.ps1 -List -Json 读取）：
#   none        不改开关、不重启
#   switch      改开关，不重启
#   gpu-device  重启 GPU 设备（开关的 Restart、restart-gpu 或 disable-enable 动作）
#   reboot      整板重启（开关的 Restart、reboot 或 verifier-oneboot 动作）
function Get-BoardDisturb {
  param([Parameter(Mandatory)][hashtable]$Spec)
  $acts = @(@($Spec.Steps) | Where-Object { $null -ne $_ } | ForEach-Object { if ($_['Action']) { "$($_.Action)" } else { 'run' } })
  $rs = @(@($Spec['Switches']) | Where-Object { $null -ne $_ } | ForEach-Object { "$($_['Restart'])" })
  if ($rs -ccontains 'reboot' -or $acts -ccontains 'reboot' -or $acts -ccontains 'verifier-oneboot') { return 'reboot' }
  if ($rs -ccontains 'gpu-device' -or $acts -ccontains 'restart-gpu' -or $acts -ccontains 'disable-enable') { return 'gpu-device' }
  if ($rs.Count) { return 'switch' }
  'none'
}

# 一个切片的程序从哪里来（切片目录的 probe_source）：上板只有包一条渠道，经 Upload 取的程序与数据文件也在包里（运行器
# 从板上已装的包复制到 {stage}），所以只有两种取值：
#   none     没有运行程序的步骤（只有重启一类的动作）。
#   package  其余：程序取自 {pkg}、{probe}，或经 Upload 从包里取到 {stage}。
# 旧的第三种 upload（只换探针、不出包）随上传渠道退役。
function Get-BoardProbeSource {
  param([Parameter(Mandatory)][hashtable]$Spec)
  $runs = @(@($Spec['Steps']) | Where-Object { $null -ne $_ -and (-not $_['Action'] -or "$($_.Action)" -ceq 'run') })
  if (-not $runs.Count) { return 'none' }
  'package'
}

# Upload 取的是不是数据文件：末段不以 .exe 结尾（.zip 一类）。数据文件由电脑上的脚本事先生成（切片的 Make），不是
# 要编的程序；出包时放进包内 data\<路径>（tools\pkg\build-batch.py --package）。没写 Upload 时为假。
function Test-BoardDataUpload([string]$Upload) {
  if (-not $Upload) { return $false }
  (Split-Path ($Upload.Replace('\', '/')) -Leaf) -notmatch '(?i)\.exe$'
}

# 包根脚本运行的程序：步骤的 Exe 是系统程序（pwsh.exe），Args 里的 '{pkg}\<脚本>.ps1' 再从脚本所在目录（包根）运行
# 探针。只看 Exe 时这样的切片 programs 为空，上板计划的 probes 与上板调度服务都当作“本批没有切片运行它”：改过的探针不重编、
# 包里留着旧产物，也不核板上的包带没带它（12-07 包 30.0.1207.724：wb-hdr1080 经 capture-check.ps1 运行的 capprobe
# 是改读出算法之前编的，开发板仍报 got=1048416）。每个脚本列出它运行的程序（mesa\tests\build-tests.ps1 程序表
# 里的名字）与架构：Arch 是固定架构；ArchArg 是脚本的架构参数名，Args 里写了它时取其后一项，没写时取 Default（脚本
# 参数的缺省值）。取法照 tools\board\capture-check.ps1 的 Get-ProbePath：capprobe 按 -Arch 取包根或 probe-x64\，
# 场景程序 d3d11probe 恒为包根的 ARM64 版。
$script:BoardScriptPrograms = @{
  'capture-check.ps1' = @(
    @{ Name = 'capprobe'; ArchArg = '-Arch'; Default = 'arm64' }
    @{ Name = 'd3d11probe'; Arch = 'arm64' }
  )
  # vid-regress.ps1 的工具表（脚本里 $tools 一节）：开关只会少跑几项（-NoMultiArch 不跑 x64、x86，不给 -D3d12Video、
  # -Hmft 不跑那两组），这里按能跑到的全列，多列只多重编几个探针。漏列时 VID-TEST-APPS:regress 的 x64、x86 vdecprobe
  # 不重编，包里是改期望之前的旧探针，caps_format、dec_reject、d9_caps_formats 三项判假 FAIL（包 30.26.1213.1544）。
  'vid-regress.ps1' = @(
    @{ Name = 'vdecprobe'; Arch = 'arm64' }
    @{ Name = 'vdecprobe'; Arch = 'x64' }
    @{ Name = 'vdecprobe'; Arch = 'x86' }
    @{ Name = 'vencprobe'; Arch = 'arm64' }
    @{ Name = 'd3d12probe'; Arch = 'arm64' }
    @{ Name = 'd3d12probe'; Arch = 'x64' }
    @{ Name = 'hmftprobe'; Arch = 'arm64' }
    @{ Name = 'hmftenc'; Arch = 'arm64' }
    @{ Name = 'hmftenc'; Arch = 'x64' }
  )
}

# 一个步骤经包根脚本运行的程序（Get-BoardPrograms 的一部分）：Args 里每一项 '{pkg}\<脚本>.ps1'（分隔符 \ 或 /，
# 脚本名不分大小写）按 BoardScriptPrograms 展开，每项 step、name、source（package）、per_arch（假）与 arches（一个
# 架构）。表里没有的脚本不列（例如 gpudiag.ps1、advcolor.ps1 不运行探针）。
function Get-BoardScriptPrograms {
  param([Parameter(Mandatory)]$Step)
  $a = @(@($Step['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })
  for ($i = 0; $i -lt $a.Count; $i++) {
    if ($a[$i] -notmatch '^\{pkg\}[\\/](?<s>[^\\/]+\.ps1)$') { continue }
    $runs = $script:BoardScriptPrograms[$Matches['s'].ToLowerInvariant()]
    if (-not $runs) { continue }
    foreach ($r in $runs) {
      $arch = "$($r['Arch'])"
      if (-not $arch) {
        $arch = "$($r['Default'])"
        for ($j = $i + 1; $j -lt $a.Count - 1; $j++) {
          if ($a[$j] -ieq "$($r['ArchArg'])") { $arch = $a[$j + 1].ToLowerInvariant(); break }
        }
      }
      [pscustomobject]@{ step = "$($Step['Name'])"; name = "$($r.Name)"; source = 'package'; per_arch = $false; arches = @($arch) }
    }
  }
}

# 一个切片的步骤经包根脚本（'{pkg}\<名>.ps1'）运行的脚本（切片目录的 scripts 一项）：每个运行步骤的 Args 里写到的
# '{pkg}\<脚本>.ps1'（分隔符 \ 或 /，可以夹在 -Command 的一长串命令里；脚本名不分大小写）一项，记 step 与 name
# （照写的大小写），同一步骤里写了几次的只列一次。步骤与 Get-BoardCommands 同一批：切片自己、切片前提与模块前提的
# 运行步骤（前提也在板上从包根运行这些脚本）。与 programs 分开：脚本不是要编的程序，不进探针的编译名单
# （mesa\tests\build-tests.ps1 -Only 不认 .ps1），只是随包走。上板计划按这一项判切片用到携带它的组件（包根脚本由
# tools\build.ps1 拷进包根、算在 probes 里）：只看 programs 时 D9-DEV-CREAT:trackmania 这样经 d9-apps.ps1 运行程序的
# 切片 programs 为空，调度服务判它不用 probes，改过的脚本没进包，板上沿用旧脚本（20261214 那批改动给 d9-apps.ps1 加了
# -SnapAtSec，切片第一步就报参数不存在，整批白跑）。
function Get-BoardScripts {
  param([Parameter(Mandatory)][hashtable]$Spec)
  $steps = @($Spec['Steps'])
  foreach ($k in 'Preflight', 'ModulePreflight') {
    if ($Spec[$k] -is [hashtable]) { $steps += @($Spec[$k]['Steps']) }
  }
  $seen = @{}
  foreach ($st in $steps) {
    if ($null -eq $st) { continue }
    if ($st['Action'] -and "$($st.Action)" -cne 'run') { continue }
    foreach ($a in @(@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })) {
      foreach ($m in [regex]::Matches($a, '(?i)\{pkg\}[\\/](?<n>[^\\/\s]+?\.ps1)')) {
        $n = $m.Groups['n'].Value
        $k = "$($st['Name'])`0$($n.ToLowerInvariant())"
        if ($seen.ContainsKey($k)) { continue }
        $seen[$k] = $true
        [pscustomobject]@{ step = "$($st['Name'])"; name = $n }
      }
    }
  }
}

# 一个步骤在命令行里直接运行的探针（Get-BoardPrograms 的一部分）：Exe 是系统程序（pwsh.exe），Args 里写
# '{probe}\<程序>.exe'（分隔符 \ 或 /，可以夹在 -Command 的一长串命令里）。每个程序一项，同一步骤里写了几次的只列
# 一次（不分大小写），step、name（照写的大小写）、source（package）、per_arch 与 arches 的取法同 Exe 写 {probe} 的
# 步骤。只看 Exe 时这样的步骤 programs 为空，上板计划判"本批没有切片运行它"，改过的探针不重编、包里留着旧产物
# （DSP-SCAN-HWFQ:cancel 经 pwsh -Command 运行的 d3d11probe）。
# 写 '{pkg}\<程序>.exe' 或 '{pkg}\<子目录>\<程序>.exe' 的也列（source 同为 package，per_arch 为假）：包根与 vulkan\、
# opencl\ 等子目录下的程序算 arm64，probe-x64\、probe-x86\ 下的算 x64、x86（与上板调度服务 package_programs 的口径相同）。
# 这些程序同样由 tools\build.ps1 从 mesa\tests\out 拷进包，不列就不重编：KMD-DIAG-HWC:counters 经 -Command 写
# '{pkg}\vulkan\vkgfx.exe' 运行 vkgfx --loop，包里留着加 --loop 之前的旧 vkgfx，按用法错误退出 64，整片 INVALID。
# {stage} 下的程序不在这里列，由同一步骤的 Upload 列出。
function Get-BoardInlinePrograms {
  param([Parameter(Mandatory)]$Step)
  $seen = @{}
  foreach ($a in @(@($Step['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })) {
    foreach ($m in [regex]::Matches($a, '(?i)\{(?<root>probe|pkg)\}[\\/](?:(?<dir>[A-Za-z0-9_.-]+)[\\/])?(?<n>[A-Za-z0-9_-]+)\.exe')) {
      $n = $m.Groups['n'].Value
      $inPkg = $m.Groups['root'].Value -ieq 'pkg'
      # 外层的 @() 不能省：if 表达式把一项的数组摊成标量，计划 JSON 的 arches 就成了字符串 "arm64"，上板调度服务逐字符核对架构。
      $arches = @(if ($inPkg) {
        $d = $m.Groups['dir'].Value
        if ($d -ieq 'probe-x64') { 'x64' } elseif ($d -ieq 'probe-x86') { 'x86' } else { 'arm64' }
      } elseif (-not $Step['PerArch']) { 'arm64' } elseif ($Step.ContainsKey('Arches')) { @($Step.Arches) } else { @($script:BoardArches) })
      $key = "$($n.ToLowerInvariant())`0$($arches -join ',')"
      if ($seen.ContainsKey($key)) { continue }
      $seen[$key] = $true
      [pscustomobject]@{
        step = "$($Step['Name'])"; name = $n; source = 'package'; per_arch = $(if ($inPkg) { $false } else { [bool]$Step['PerArch'] })
        arches = $arches
      }
    }
  }
}

# 一个切片运行哪些程序（切片目录的 programs 一项，供上板计划按架构列出要编的探针）：
#   每项 step（步骤名）、name（程序名，取 Upload 或 Exe 的末段去掉 .exe）、source（upload：由 Upload 从电脑传上来；
#   package：取自板上的包）、per_arch 与 arches（PerArch 的步骤是 Arches 或三个架构，不是 PerArch 时只有 arm64）。
# Exe 里没有 {stage}、{probe}、{pkg} 的是系统程序（例如 powershell.exe），它本身不列；它经 Args 里的包根脚本运行的
# 程序按 Get-BoardScriptPrograms 列出，在 Args 里直接写 {probe}\<程序>.exe 运行的按 Get-BoardInlinePrograms 列出。
# Upload 传数据文件的步骤运行的是系统程序，传的文件不是程序，也不列（数据文件见 Get-BoardUploads）。这样的步骤经
# Args 里的 '{pkg}\<名>.ps1' 调用的包根脚本也不在这里列，见 Get-BoardScripts（脚本不是要编的程序）。
function Get-BoardPrograms {
  param([Parameter(Mandatory)][hashtable]$Spec)
  foreach ($st in @($Spec['Steps'])) {
    if ($null -eq $st) { continue }
    if ($st['Action'] -and "$($st.Action)" -cne 'run') { continue }
    $up = "$($st['Upload'])"
    $exe = "$($st['Exe'])"
    if (Test-BoardDataUpload $up) { $up = '' }
    if (-not $up -and $exe -notmatch '\{(stage|probe|pkg)\}') {
      Get-BoardScriptPrograms $st
      Get-BoardInlinePrograms $st
      continue
    }
    $raw = if ($up) { $up } else { $exe }
    $leaf = Split-Path ($raw.Replace('\', '/')) -Leaf
    [pscustomobject]@{
      step = "$($st.Name)"; name = ($leaf -replace '\.exe$', ''); source = $(if ($up) { 'upload' } else { 'package' })
      per_arch = [bool]$st['PerArch']
      arches = @(if (-not $st['PerArch']) { 'arm64' } elseif ($st.ContainsKey('Arches')) { @($st.Arches) } else { $script:BoardArches })
    }
  }
}

# 一个切片经 Upload 传的数据文件（切片目录的 uploads 一项）：每项 step（步骤名）、path（Upload 原样，分隔符换成 /，
# 相对电脑上的探针产物目录 mesa\tests\out）与 make（判据写的 Make：电脑上生成它的命令）。没有时不出项。
function Get-BoardUploads {
  param([Parameter(Mandatory)][hashtable]$Spec)
  foreach ($st in @($Spec['Steps'])) {
    if ($null -eq $st -or ($st['Action'] -and "$($st.Action)" -cne 'run')) { continue }
    $up = "$($st['Upload'])"
    if (-not (Test-BoardDataUpload $up)) { continue }
    [pscustomobject]@{ step = "$($st.Name)"; path = $up.Replace('\', '/'); make = "$($st['Make'])" }
  }
}

# 一个切片在开发板上运行的命令行（切片目录的 commands 一项）：切片自己、切片前提与模块前提的每个运行步骤一行，
# Exe 与 Args 原样以空格相接，占位符不展开。上板调度服务收请求时按它核对禁跑清单。
function Get-BoardCommands {
  param([Parameter(Mandatory)][hashtable]$Spec)
  $steps = @($Spec['Steps'])
  foreach ($k in 'Preflight', 'ModulePreflight') {
    if ($Spec[$k] -is [hashtable]) { $steps += @($Spec[$k]['Steps']) }
  }
  foreach ($st in $steps) {
    if ($null -eq $st -or ($st['Action'] -and "$($st.Action)" -cne 'run')) { continue }
    ((@("$($st['Exe'])") + @(@($st['Args']) | Where-Object { $null -ne $_ } | ForEach-Object { "$_" })) -join ' ').Trim()
  }
}

# 切片要的数据文件是否都在包里（-PackageDir 是电脑上那一份包，与板上已装的同一版本）：包内 data\<路径>。缺前提：
# 有不在的就整片不运行，返回一行 INVALID '<前缀>.upload'，写出每个不在的文件、包的出处记录（provenance.json）里写的原因
# 与生成它的命令；都在、没有数据文件或没给包目录时返回 $null（没给包目录时由步骤里从板上的包复制时核对）。
# 在切片开跑之前核对：步骤里才发现时，开关已改、GPU 设备已重启，后面的步骤还会对着旧目录跑出不作数的读数。
function Test-BoardSliceUploads {
  param([Parameter(Mandatory)][hashtable]$Spec, [string]$PackageDir = '')
  if (-not $PackageDir) { return $null }
  $miss = @(@(Get-BoardUploads $Spec) | Where-Object { -not (Test-Path -LiteralPath (Join-Path $PackageDir "data\$($_.path.Replace('/', '\'))") -PathType Leaf) })
  if (-not $miss.Count) { return $null }
  $prov = $null
  $pf = Join-Path $PackageDir 'provenance.json'
  if (Test-Path -LiteralPath $pf -PathType Leaf) { try { $prov = Get-Content -LiteralPath $pf -Raw | ConvertFrom-Json -AsHashtable } catch { $prov = $null } }
  $what = @($miss | ForEach-Object {
      $rec = if ($prov -and $prov['components']) { $prov.components["data:$($_.path)"] } else { $null }
      $why = if ($rec -and $rec['missing']) { "$($rec.missing)" } else { "make it with: $($_.make)" }
      "data\$($_.path.Replace('/', '\')) (step $($_.step); $why)"
    })
  [pscustomobject]@{ Verdict = 'INVALID'; Id = "$(Get-BoardPrefix $Spec).upload"
    Text = "missing prerequisite, the slice did not run: the package $PackageDir lacks the data file(s): $($what -join '; ')" }
}

# 切片的时长预算（Seconds，缺省 60 秒）。
function Get-BoardSliceBudget([hashtable]$Spec) {
  if ($Spec -and $Spec.ContainsKey('Seconds') -and "$($Spec.Seconds)" -match '^[1-9]\d*$') { return [int]$Spec.Seconds }
  $script:BoardSecondsDefault
}

# 切片的实测用时与预算比对：超出时给出一行 INFO '<前缀>.budget'，原文以 OVER-BUDGET <用时>/<预算> 开头；没有超出时
# 返回 $null。只记不判：超预算说明判据慢，不说明被测功能坏了，所以不计入切片判定（判定项都 PASS 的切片仍判 PASS），
# 由上板分拣按 summary.json 的 seconds 与 budget 记进模块的非阻塞预算单。
function New-BoardBudgetLine([hashtable]$Spec, $Seconds) {
  $budget = Get-BoardSliceBudget $Spec
  $took = [double]$Seconds
  if ($took -le $budget) { return $null }
  [pscustomobject]@{ Verdict = 'INFO'; Id = "$(Get-BoardPrefix $Spec).budget"
    Text = "OVER-BUDGET $took/$budget s: the slice took $took s, over its budget of $budget s (Seconds = $budget); not a failure, the slice verdict comes from its checks; rewrite Seconds and Why from the step times of this run" }
}

# 一个切片的判定，规则见文件头“切片的判定”。
#   -Lines：归属该切片的全部结果行；-Checks：其中的判据行；-RunLines：整次运行的行。
#   -NotRun：切片没有运行（包缺部分、档位不符）：不论已有的行是什么，判 INVALID 且 skipped 为真。
# 返回 Verdict（PASS、FAIL、INVALID、SKIP）、Skipped（没有在开发板上判过）与 Reason（判定所依据的那一行，PASS 时为空串）。
function Get-BoardSliceVerdict {
  param([AllowEmptyCollection()][object[]]$Lines = @(), [AllowEmptyCollection()][object[]]$Checks = @(), [AllowEmptyCollection()][object[]]$RunLines = @(), [switch]$NotRun)
  $pick = { param($set, [string[]]$v) @($set | Where-Object { $null -ne $_ -and $v -ccontains $_.Verdict }) | Select-Object -First 1 }
  if ($NotRun) {
    $r = & $pick $Lines @('INVALID', 'SKIP')
    return [pscustomobject]@{ Verdict = 'INVALID'; Skipped = $true; Reason = $(if ($r) { Format-BoardLine $r } else { 'the slice did not run: the package does not fit it' }) }
  }
  $r = & $pick $Lines @('FAIL')
  if ($r) { return [pscustomobject]@{ Verdict = 'FAIL'; Skipped = $false; Reason = (Format-BoardLine $r) } }
  $r = & $pick @($RunLines | Where-Object { $null -ne $_ -and "$($_.Id)" -cne 'run.events' }) @('FAIL', 'INVALID')
  if ($r) { return [pscustomobject]@{ Verdict = 'INVALID'; Skipped = $false; Reason = "the run has '$(Format-BoardLine $r)'; a pass in this run does not count" } }
  $r = & $pick $Lines @('INVALID')
  if ($r) { return [pscustomobject]@{ Verdict = 'INVALID'; Skipped = $false; Reason = (Format-BoardLine $r) } }
  $judged = & $pick $Checks @('PASS', 'FAIL', 'INVALID')
  $skip = & $pick $Checks @('SKIP')
  if (-not $judged -and $skip) { return [pscustomobject]@{ Verdict = 'SKIP'; Skipped = $true; Reason = (Format-BoardLine $skip) } }
  if (& $pick $Lines @('PASS')) { return [pscustomobject]@{ Verdict = 'PASS'; Skipped = $false; Reason = '' } }
  [pscustomobject]@{ Verdict = 'INVALID'; Skipped = $false; Reason = 'no check gave a verdict' }
}

# 失败切片的摘录：先取结构化 ERR/ENV 行与带 {obj= 的驱动 E 行，再补程序输出中含 FAIL 的行与最后一行 RESULT 行、
# 内核日志里的故障事件行与 E 级行；主证据文件优先于 dump-*.txt，去重，每个文件最多 3 行，合计最多 Max 行，每行写成 '<文件名>: <原文>'。
function Get-BoardSliceExcerpt {
  param([Parameter(Mandatory)][string]$Dir, [int]$Max = 10)
  $out = [Collections.Generic.List[string]]::new()
  if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return }
  $allFiles = @(Get-ChildItem -LiteralPath $Dir -File -Filter '*.txt' | Sort-Object Name)
  # 主证据文件优先于失败转储文件（dump-*.txt）：避免 dump-* 按字母序排在前面挤占失败摘录。
  $primary = @($allFiles | Where-Object { -not $_.Name.StartsWith('dump-') })
  $dumps = @($allFiles | Where-Object { $_.Name.StartsWith('dump-') })
  foreach ($grp in @(@{ Files = $primary }, @{ Files = $dumps })) {
    $files = $grp.Files
    if ($out.Count -ge $Max -or -not $files.Count) { continue }
    $items = [Collections.Generic.List[object]]::new()
    foreach ($f in $files) {
      if ($out.Count -ge $Max) { break }
      $lines = @([IO.File]::ReadAllLines($f.FullName) | ForEach-Object { $script:BoardAnsi.Replace($_, '').TrimEnd("`r") })
      $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
      $count = 0
      # 优先遍：先取 ERR、ENV 行与带 {obj= 的内核/驱动 E 行
      foreach ($l in $lines) {
        if ($count -ge 3 -or $out.Count -ge $Max) { break }
        if (-not $l) { continue }
        if ($script:BoardExcerptErrEnv.IsMatch($l) -or $script:BoardExcerptStructE.IsMatch($l)) {
          if ($seen.Add($l)) {
            $out.Add("$($f.Name): $(Format-BoardClip $l)")
            $count++
          }
        }
      }
      if ($count -lt 3) {
        $items.Add([pscustomobject]@{ File = $f; Lines = $lines; Seen = $seen; Count = $count })
      }
    }
    if ($out.Count -ge $Max) { break }
    # 补充遍：再补原有的 FAIL / RESULT / 故障事件 / E 级行（去重，每文件仍最多 3 行）
    foreach ($it in $items) {
      if ($out.Count -ge $Max) { break }
      $f = $it.File
      $lines = $it.Lines
      $pick = @(if ($f.Name.EndsWith('-klog.txt')) {
        @(Select-KernelFaultLines ([string[]]$lines)) + @($lines | Where-Object { $script:BoardKlogError.IsMatch($_) })
      } else {
        @($lines | Where-Object { $_ -cmatch '\bFAIL(ED)?\b' }) + @(@($lines | Where-Object { $script:BoardResultHead.IsMatch($_) }) | Select-Object -Last 1)
      })
      foreach ($l in $pick) {
        if ($it.Count -ge 3 -or $out.Count -ge $Max) { break }
        if (-not $l) { continue }
        if ($it.Seen.Add($l)) {
          $out.Add("$($f.Name): $(Format-BoardClip $l)")
          $it.Count++
        }
      }
    }
  }
  $out.ToArray()
}

# 切片证据目录里的失败转储文件列表（dump-*.txt，按文件名排序）：供 summary.json 记录，没有时返回空数组。
function Get-BoardSliceDumps {
  param([Parameter(Mandatory)][string]$Dir)
  if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return @() }
  @(Get-ChildItem -LiteralPath $Dir -File -Filter 'dump-*.txt' | Sort-Object Name | ForEach-Object { $_.Name })
}

# 切片证据目录里记下的共享证据（执行层写的 <实例>-shared.txt，见文件头“步骤键 Share”）。每项 step（本切片的实例名）、
# share（共享名）、from（运行它的切片）、from_step（那一片的实例名）、evidence（那一片的证据目录，正斜杠）。
# summary.json 的 shared 按它写，-Run 与 -Replay 取同一来源。没有时不出项。
$script:BoardSharedLine = [regex]'^SHARED (?<step>\S+) share=(?<share>\S+) from=(?<from>\S+) step=(?<from_step>\S+) evidence=(?<evidence>\S+)$'
function Get-BoardSharedEvidence {
  param([Parameter(Mandatory)][string]$Dir)
  if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return }
  foreach ($f in @(Get-ChildItem -LiteralPath $Dir -File -Filter '*-shared.txt' | Sort-Object Name)) {
    foreach ($l in [IO.File]::ReadAllLines($f.FullName)) {
      $m = $script:BoardSharedLine.Match($l)
      if (-not $m.Success) { continue }
      [ordered]@{ step = $m.Groups['step'].Value; share = $m.Groups['share'].Value; from = $m.Groups['from'].Value
        from_step = $m.Groups['from_step'].Value; evidence = $m.Groups['evidence'].Value }
    }
  }
}

# 切片证据目录里合用整板重启的开机记录（执行层写的 <重启的步骤>-boot.txt，见文件头“切片键 RebootShare”）：step（重启的
# 步骤）、share（共享名）、slices（合用这次重启的切片）、pre（这一片在重启之前运行过的步骤）、previous_boot 与 boot
# （reboot-wait.sh 给出的重启前后的开机时刻，缺那一行时为空串）。summary.json 的 reboot 按它写，-Run 与 -Replay 取同一
# 来源；只照录，是不是新的一次开机由判定行 <前缀>.<重启的步骤>.boot 判。切片恰有一步重启，取第一份头一行有效的记录；
# 没有时不返回。
function Get-BoardRebootRecord {
  param([Parameter(Mandatory)][string]$Dir)
  if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return }
  foreach ($f in @(Get-ChildItem -LiteralPath $Dir -File -Filter '*-boot.txt' | Sort-Object Name)) {
    $rec = Split-BoardRebootRecord ([IO.File]::ReadAllLines($f.FullName))
    if (-not $rec.Head) { continue }
    $pre = "$($rec.Head.Groups['pre'].Value)"
    return [ordered]@{
      step = $f.Name.Substring(0, $f.Name.Length - '-boot.txt'.Length); share = $rec.Head.Groups['share'].Value
      slices = @($rec.Head.Groups['slices'].Value -split ','); pre = @(if ($pre -cne 'none') { $pre -split ',' })
      previous_boot = $(if ($rec.Before) { $rec.Before.Groups['boot'].Value } else { '' })
      boot = $(if ($rec.Up) { $rec.Up.Groups['boot'].Value } else { '' })
    }
  }
}
