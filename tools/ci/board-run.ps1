# board-run.ps1：开发板判据的通用运行器。读各模块文档目录下的 board-checks.psd1，按切片、模块号或改动的路径选取，
# 输出统一的结果行。判据文件的格式（第 1、2 版）、切片、分组与判定规则写在 tools\ci\lib\board-checks.ps1 的文件头。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-REG
#
# 用法（pwsh 7，电脑上，不连开发板）：
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -List                               列出全部判据文件的计划
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Changed driver\dispout_flip.c   只列改动命中的模块
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Plan <batch-plan.json>       按上板计划列出切片与分组
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Json                         切片目录，一行 JSON（见下）
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> [-Module <文档号,…>]  对已有的证据重新判定
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> … -SummaryOut <文件>  回放并把判定写成 summary.json
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -RescueSwitches                        只按开关账本救回（失联时的还原与等开机，供上板调度服务调用）
#
# -List -Json 只打印一行 JSON（UTF-8），供 tools\board\compose-batch.py 拼上板计划：
#   {"schema": 1, "slices": [{"module", "slice", "key": "<文档号>:<切片名>", "schema": <判据文件的版本>,
#     "file": "<仓库相对路径>", "title", "minutes", "seconds": <时长预算，缺省 60>,
#     "only_if_fail": "<切片名，没有时为空串>", "preflight": 0|1, "visible", "attended": "<要维护者做什么，没有时为空串>",
#     "screen": "<屏幕上画什么，没有时为空串>", "probe_source": "none|package|upload",
#     "parts": [<切片要的包部分>], "package": "<base|wddm32|any>",
#     "programs": [{"step", "name", "source": "upload|package", "per_arch": true|false, "arches": [<架构>]}],
#     "scripts": [{"step", "name": "<包根脚本名，例如 d9-apps.ps1>"}],
#     "uploads": [{"step", "path": "<Upload，/ 分隔>", "make": "<判据写的 Make>"}],
#     "commands": ["<运行步骤的 Exe 与 Args，空格相接，占位符不展开>"],
#     "disturb": "none|switch|gpu-device|reboot",
#     "switches": "<开关串，没有时为空串>", "actions": [<步骤的动作>], "needs": [<事实名>], "requires": [<按片前提事实名>], "paths": [<源码路径>]}, …]}
#   disturb 与开关串的含义见 board-checks.ps1 的 Get-BoardDisturb 与 Get-BoardSwitchKey，probe_source 见
#   Get-BoardProbeSource，parts 与 package 是判据文件写的包的部分与档位（没写时 package 为 base、parts 为空），
#   programs 见 Get-BoardPrograms（切片运行的程序与它的架构），scripts 见 Get-BoardScripts（步骤经 '{pkg}\<名>.ps1'
#   调用的包根脚本：上板计划按它判切片用到携带这些脚本的组件，脚本本身不是要编的程序），uploads 见 Get-BoardUploads
#   （切片经 Upload 传的数据文件，例如码流包与片源包：不是程序，不进 programs），commands 见 Get-BoardCommands（切片
#   与前提的每个运行步骤一行，上板调度服务收请求时按它核对禁跑清单）。选取规则与 -List 相同。
#
# 选取（三者都不给时选全部判据文件的全部切片；模板 docs\project\templates\board-checks.psd1 不在其内）：
#   -Plan <batch-plan.json>   tools\board\compose-batch.py 写的上板计划，按其中 slices 的 module、slice 选切片。
#                             计划的字段见 compose-batch.py 的文件头；本运行器核对 schema（须为 1）、changed_files
#                             （列表，可为空）与 slices，只按 slices 选取。
#   -Module <项,…>            项写 '<文档号>'（该模块的全部切片）或 '<文档号>:<切片名>'。
#   -Changed <路径,…>         改动命中的模块的全部切片。
# 第 1 版的文件是一个名为 all 的切片，结果行的编号与证据布局不变；第 2 版的切片编号为 '<文档号>:<切片名>'。
#
# 回放（-Replay）：不运行任何程序，读证据目录里的文件，按判据文件判定。用途是核对判读逻辑，以及证据取回后离线重判。
#   事实：<证据目录>\facts.json，或用 -Facts 另给。键是事实名（display.paths、probe.arches、package.version 等）。
#   切片要的包档位与部分按事实 package.version、package.parts 核对（缺部分、档位不符时判 INVALID，见上面“在开发板上
#   运行”）；-PackageVersion 给了而事实里没有包版本时按它核对，两处都没有时这一项判不出，不做这项核对（旧证据照常可判）。
#   没有 package.parts 这一项时按 unknown 处理：要部分（Parts）的切片判 INVALID。
#   证据文件的缺省位置：<证据目录>\<文档号>\<步骤实例名>.txt 与 <步骤实例名>-klog.txt；第 2 版在 <文档号>\<切片名>\ 下。
#   证据目录不是这个布局时用 -Map 给一份 .psd1：
#     @{ Modules = @{ '<文档号>' = @{ '<步骤实例名>' = '<相对路径>'; '<步骤实例名>:klog' = '<相对路径>' } } }
#   第 2 版的切片在 Modules 里的键写 '<文档号>:<切片名>'。
#   -Map 里的 Facts 键（哈希表）在没有 facts.json、也没有 -Facts 时用作事实。
#   给了 -Map 而没有给 -Module、-Changed、-Plan 时，只选对应表的 Modules 里有的模块与切片。
#   加 -Compare：回放之后与旧上板脚本写的 summary.txt 逐项比对。对应表另写
#     Compare = @{ '<文档号>' = @{ Summary = '<相对路径>'; Pairs = @{ '<判据号>' = '<旧脚本的项号>' } } }
#   每对输出一行 SAME、DIFF 或 MISSING，末行 BOARD-COMPARE: same=N diff=N missing=N；有 DIFF 或 MISSING 时退出码 1。
#   旧脚本的 CHECK（只记录）对应这里的 INFO。
#   加 -SummaryOut <文件>：把判定照 -Run 的格式写成一份 summary.json（另加 runner 与 replay_of 两个键，见下）。
#     不在被回放的证据目录里写任何文件，所以对开发板证据的目录可以只读。
#
# 输出行（英文）：
#   PLAN <文档号或文档号:切片名> (<分钟> min, visible <档>) <- <理由>      选中的切片
#   GROUP <n> slice(s) share the switches <开关>: …                       开关相同、连续运行的一组（-Run 与 -List）
#   REBOOT <n> slice(s) share one reboot of the board (RebootShare '<名>'): …   合用一次整板重启的几片（-Run 与 -List）
#   <PASS|FAIL|SKIP|INVALID|INFO> <编号>: <原文>
#   PREFLIGHT: <哪些切片没跑、缺什么、补齐后重跑>                       前提不过时给维护者的一行（-Run 与 -Replay）
#   BOARD-RUN: <PASS|FAIL|INVALID> (pass=N fail=N skip=N invalid=N)     末行（-Run 时它前面另有一行 evidence: <目录>）
# 退出码：0 全部通过或没有选中切片；1 有 FAIL；2 没有 FAIL 而有 INVALID；3 参数、判据文件或上板计划有错，
#   或 -Run 时本程序自身出错（run.error）；4 -Run 被 Ctrl+C 一类中断（run.interrupted）；5 -Run 见到 -StopFile，
#   停在提交点（run.stopped，见下面“切片的提交”）。
#   -RescueSwitches 另用 0、1、3 三个退出码，见下面那一节。
#
# 在开发板上运行（-Run）：
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -ProbeOnly                       只读探测，打印事实表
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Plan <batch-plan.json> [-PackageDir <出包产物目录>]
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <项,…> [-PackageDir <出包产物目录>]
#   次序：取板锁（tools\board\board-lock.sh 不存在或设了 RK3588GPU_NO_LOCK=1 时不加锁）；前置探测（包版本、包里带的各部分、内核日志可取、控制台会话、显示拓扑、开关现状，以及判据写的
#   注册表事实 reg:<Scope>\<值名>）；前提（Preflight，见下）；切片要的档位与部分与板上实装包不符的只出一行 INVALID
#   （'<前缀>.package' 或 '<前缀>.parts'，见 board-checks.ps1 文件头），所需条件不满足的切片只出判定行；其余切片按
#   开关分组（board-checks.ps1 文件头“分组”），每组改开关、需要时重启 GPU 设备、依次运行各切片的步骤与动作并取回证据、
#   随即判定，组末还原开关并读回；收尾核对系统事件与设备问题码；放板锁。
#   开发板地址：命令行 -BoardHost 优先，其次环境变量 RK3588GPU_BOARD_HOST（旧名 RK3588GPU_BOARD 仍认）；本脚本不内置主机名，
#   两者都不给时在建证据目录、取板锁之前写一行 'board-run: no board host …'，退出码 3（给了 -Backend 时不连开发板，不要地址）。
#   开发板另有 Armbian 一侧时设环境变量 RK3588GPU_BOARD_LINUX_HOST：整板重启落进 Armbian 时经它切回 Windows（不设时不探测）。
#   本运行器只写证据目录、summary.txt 与 summary.json，不建问题单、不写 issues/。
#   选取之后先按切片键 Seconds（时长预算，缺省 60 秒）从短到长排序，预算相同的保持原次序；-List、-List -Json 与 -Run
#   用的是同一个次序。每片跑完比对用时，超出时记一行 INFO '<前缀>.budget'，原文以 OVER-BUDGET <用时>/<预算> 开头（只记
#   不判，切片判定只看判定项）；summary.json 的每片写 seconds 与 budget，上板分拣据此把超预算记进模块的非阻塞预算单。
#   前提（Preflight）：判据文件顶层或切片里写的步骤与判定。一批里所有切片的前提合在一起先跑，一次列出全部不满足项。
#   不是 PASS/INFO 的一条只拦它护着的切片（切片的前提护着那一片，模块顶层的护着本批里该模块的各片）：这些切片各记
#   一行 INVALID '<前缀>.preflight'，原因写"unmet premise: <判定项> <原文>"，不运行任何步骤；另打印一行 PREFLIGHT 给
#   维护者（哪几片没跑、缺什么、补齐后重跑），其余切片照常运行。本批全部切片都被拦下时整批停下（末行 INVALID、
#   退出码 2）；在场批次（有切片写了 Attended）任何一条不过即整批停下，每片的原因列全部不满足项（规则在
#   board-checks.ps1 的 Get-BoardPreflightOutcome）。前提的步骤与证据放在
#   <证据目录>\preflight\<文档号>[\<切片名>]\。-Replay 在证据里有这个目录时按其中的文件重判前提，判法与结果行同上
#   （被拦下的切片自己的判据不再判）；没有这个目录时不判前提（证据早于前提，或那一批没有前提）。
#   OnlyIfFail（切片键）：同批指定的切片已经判为 PASS 时这一片不运行，只记一行 SKIP '<前缀>.onlyif'（切片判 SKIP、
#   skipped 为真，批次不因此判 INVALID）；指定的切片不在这一批里时照常运行。
#   证据写到 -Evidence（缺省是主工作树的 logs\board\<时刻>-board-run\）：facts.json、probe\、preflight\、
#   <文档号>\[<切片名>]\、summary.txt 与 summary.json。判定与 -Replay 相同，所以同一个目录可以随后用 -Replay 重判。
#   -PackageDir 或 -PackageVersion 给出期望的包版本；与板上不同时整次 INVALID。板上的包按开发板的实装状态
#   installed-state.json 记的最近一次装包认，不按 GPU 设备的驱动版本认：内容未变的组件装包时保留旧版本，设备的驱动
#   版本可以早于包版本（规则见 board-agent.ps1 的 Get-ProbePackage）。-PackageDir 的 build-info.txt 里
#   'component <名> <内容标识> <说明>' 的行照抄进 summary.json 的 components（名 -> 内容标识），
#   'commit gpu-win <头>'、'commit mesa <头> <架构,…>' 与按组件的 'commit mesa-of <组件> <头> <架构,…>' 的行抄进
#   commits（见下）。判据的 Upload 从板上已装的包里取（上板只有包一条渠道）：程序 <架构>/<程序>.exe 取包根或
#   probe-x64\、probe-x86\，数据文件取包内 data\<路径>，在板上复制到 {stage}\<路径>；包里没有就记 INVALID
#   '<前缀>.<步骤>.upload'。给了 -PackageDir 时切片开跑之前先按电脑上那一份包核对数据文件，有不在的就整片不运行，只出
#   一行 INVALID '<前缀>.upload'，写出不在的文件与包的出处记录写的原因（Test-BoardSliceUploads）。-ProbeRoot 已退役
#   （给了也不用）。-Backend 给一份定义 New-BoardBackend 的脚本，代替 ssh（自测用
#   tools\ci\test\fake-board.ps1）。
#   -GpuWinCommit 与 -MesaCommit 两个 40 位提交号同给时直接作 summary.json 的 commits，不给 -PackageDir：
#   只换探针的一批不装包，除探针以外各组件的内容与板上的包相同，读数按这两个头算。
#   整次无法取证时（连不上、版本不符、内核日志读不出、板锁被占、整板重启后回不来）写一行 INVALID run.<项> 并停止。
#   本程序或后端自身出错时写一行 INVALID run.error（原文写出错位置），照常写 summary.json，退出码 3。
#   被 Ctrl+C 一类中断（PipelineStoppedException）时同样照写 summary.txt、summary.json 与末行，另写一行
#   INVALID run.interrupted（原文写中断时运行到哪一组），没有跑完的切片不判 PASS，退出码 4。
#   三种停止都先还原已改的开关、复位 Verifier、补做上一组省去的 GPU 设备重启、放板锁。
#   执行层另写这些结果行：run.probe、run.display、run.display.primary（主显示器不是 Linkr 时的读数与放回与否）、<前缀>.switch.<名>、<前缀>.restart.on|off、<前缀>.reboot.on|off、<前缀>.restore.<名>、
#   <前缀>.<步骤>.run|upload|after|restart|device|reboot|verifier|snap、<前缀>.verifier.undo、run.events、run.device。
#   开发板卡死（某一步结束之后仍有进程退不掉）时之后的切片各写 <前缀>.board.wedged（INVALID），收尾写一行 INFO run.wedged。
#   组的开关、重启与还原行用组内第一个切片的前缀。开关的读回值与判据不符时 switch 行判 INVALID，该组不运行。
#   还原读回的值不对、或开发板已回不来时 restore 行判 INVALID，原文写明要手工还原的项与原值。restart.off 在省去本组末
#   的重启时记 INFO，写明由哪一次重启生效；补做时记补做的结果；开发板已回不来时判 INVALID，写明要手工重启 GPU 设备。
#
# 切片的提交（-CommitFile <文件>、-StopFile <文件>，由上板调度服务给出；两个都不给时本节不适用，行为与从前相同）：
#   提交点在两组之间。一组跑完（组末还原已做、蓝屏看门狗已核对），再问一次 GPU 设备的问题码（板上代理 devprob），
#   以下条件都成立时这一组的切片就此“提交”：问题码为 0、这一组欠下的 GPU 设备重启已经做过、整次运行的行（run.events
#   以外）还没有 FAIL 或 INVALID、开发板没有失联或卡死。提交的切片判定就此定下：之后的中断、出错与收尾核对
#   （run.interrupted、run.error、run.device 等）不再按“切片的判定”第 2 条判它 INVALID，summary.json 里这几片写
#   committed 为真，其余切片写 committed 为假。没有开关、不合用整板重启的切片一片一组，所以提交按切片走；同组的几片
#   共用开关与还原，一起提交。包缺部分、条件不满足、前提不过而没有运行的切片在开跑之前就判定，随第一个提交点一起提交。
#   问题码不为 0（或读不出）时写一行 INFO run.commit，这一组与之后各组都不再提交：设备坏在这一组之后，后面的读数不可信。
#   每次提交在终端打一行 COMMIT <切片>=<判定>, …。中断、出错时已跑完而没提交的组（例如欠着下一组的 GPU 设备重启）
#   在补做重启之后再试一次提交。
#   -CommitFile：每组开始之前追加一行 {"begin": [<切片键>, …]}，每提交一片追加一行（summary.json 的 slices 一项，
#   committed 为真）。文件只追加；读的人逐行解析，读不出的行（被打断时写了一半的最后一行）跳过。上板调度服务在运行器被
#   中断、开发板失联时据此把已提交的判定写回请求，没提交的切片留到下一批接着跑，最后一个 begin 里没提交的切片是被
#   打断的那一组。写不进这个文件时写一行 INFO run.commit，照常运行。
#   -StopFile：每组开始之前看这个文件在不在；在时就停在这个提交点：写一行 INFO run.stopped，这一组与之后各组的切片
#   各写一行 INVALID <前缀>.not-run（判 INVALID、skipped 为真，没有在开发板上判过），照常收尾（补做重启、收尾核对、
#   核开关账本、放板锁、写汇总），退出码 5。
#
# summary.json（UTF-8，无 BOM）：
#   {"schema": 1, "pkg": "<板上包版本；没有探测到时取期望的版本，再没有时为 unknown>",
#    "started": "<ISO 8601 带时区>", "finished": "<ISO 8601 带时区>", "verdict": "PASS|FAIL|INVALID",
#    "counts": {"pass", "fail", "skip", "invalid"}, "evidence": "<证据目录>", "plan": "<上板计划文件或空串>",
#    "commits": {"gpu-win": "<40 位>", "mesa": "<40 位>"},
#    "components": {"<组件>": "<内容标识>", …}, "run": [{"verdict", "id", "text"}, …],
#    "slices": [{"module", "slice", "verdict": "PASS|FAIL|INVALID|SKIP", "skipped", "reason", "issues": [<问题单号>],
#                "seconds", "budget", "evidence": "<证据目录下的相对目录>", "lines": [{"verdict", "id", "text"}, …],
#                "excerpt": ["<文件名>: <原文>", …],
#                "shared": [{"step", "share", "from", "from_step", "evidence"}, …],
#                "reboot": {"step", "share", "slices": [<切片>], "pre": [<步骤>], "previous_boot", "boot"}}, …]}
#   shared 只在切片有步骤的证据取自别的切片时写（步骤键 Share，board-checks.ps1 文件头）：step 是本切片的实例名，
#   from 与 from_step 是运行它的切片与那一片的实例名，evidence 是那一片的证据目录；取自证据目录里的 <实例>-shared.txt。
#   reboot 只在切片写了 RebootShare、运行到了整板重启时写（切片键 RebootShare，board-checks.ps1 文件头）：step 是重启的
#   步骤，slices 是合用这次重启的切片，pre 是这一片在重启之前运行过的步骤，previous_boot 与 boot 是 reboot-wait.sh 给出的
#   重启前后的开机时刻（开机标识）；取自证据目录里的 <重启的步骤>-boot.txt。是不是新的一次开机看判定行 <前缀>.<步骤>.boot。
#   committed 只在给了 -CommitFile 或 -StopFile 时写（见上面“切片的提交”）：真表示这一片在提交点定下了判定。
#   切片的 verdict 按 board-checks.ps1 文件头“切片的判定”；module:slice 即问题单的 board_check（第 1 版的文件 slice
#   为 all）；issues 取自上板计划。上板调度服务读它，记下各片的判定。
#   excerpt 只在 FAIL 的切片上写：程序输出里含 FAIL 的行与最后一行 RESULT 行，内核日志里的 E 级行与故障事件行。
#   excerpt 总是数组，只有一行时也是：if 语句的输出会把单元素数组展开成一个字符串，ConvertTo-Json 随之写成字符串而不是数组，因此整条 if 包进 @()。
#   commits 记读数对应的两棵树：-PackageDir 时取自它的 build-info.txt（mesa 取 arm64 那一行，没有 arm64 时取第一行；
#   包里没有这两行时整个键不写），给了 -GpuWinCommit 与 -MesaCommit 时取自参数。两个都没有时不写这个键：这样的读数
#   判断不了对应的代码，汇总读数时按“没有记下提交”把读数算旧。
#   -Replay -SummaryOut 写的文件照这个格式，另加 "runner": "board-run-replay" 与 "replay_of": "<证据目录>"，
#   pkg 取 -PackageVersion，没有时取事实 package.version，再没有时为 unknown，evidence 为 -SummaryOut 所在的目录。
# 三种方式都不给时写一行说明，退出码 3。
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Root = '',
  [string[]]$Module,
  [string[]]$Changed,
  [string]$Plan = '',
  [switch]$List,
  [switch]$Json,
  [string]$Replay = '',
  [string]$SummaryOut = '',
  [string]$Facts = '',
  [string]$Map = '',
  [switch]$Compare,
  [string]$GpuWinCommit = '',
  [string]$MesaCommit = '',
  [switch]$Run,
  [switch]$ProbeOnly,
  [string]$Evidence = '',
  [string]$PackageVersion = '',
  [string]$PackageDir = '',
  # 已退役：Upload 从板上已装的包里取，不再从电脑上的目录传（保留参数只为旧调用不报错）
  [string]$ProbeRoot = '',
  [string]$BoardHost = '',
  [string]$Backend = '',
  [string]$LockName = 'board-run',
  [switch]$AllowFast,
  [switch]$FailDump,
  # 切片的提交与停在提交点（文件头“切片的提交”）：由上板调度服务给出。
  [string]$CommitFile = '',
  [string]$StopFile = '',
  # 只按开关账本救回：不取板锁、不读判据、不运行切片（失联时的还原与等开机，见下面 -RescueSwitches 一段）。
  [switch]$RescueSwitches,
  # 快速通道（§1.3）：按板上读回的组件标识与 .sys SHA256 / loaded 构建号 / 问题码 / 开机标识核对，不按包版本拒跑；
  # Vulkan 叠加件通过 VK_DRIVER_FILES 仅作用于切片子进程。
  [switch]$Fast,
  [string]$OverlayManifest = '',
  [string]$VkDriverFiles = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
if (-not (Get-Command -Name Import-BoardSpec -CommandType Function -ErrorAction SilentlyContinue)) {
  . (Join-Path $PSScriptRoot 'lib\board-checks.ps1')
}
if ($Run -or $RescueSwitches) {
  if (-not (Get-Command -Name Invoke-BoardProbe -CommandType Function -ErrorAction SilentlyContinue)) {
    . (Join-Path $PSScriptRoot 'lib\board-exec.ps1')
  } else {
    Reset-BoardExecState
  }
}

if (-not $Root) { $Root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..')) }
function Split-List([string[]]$Items) { @($Items | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
function New-PlanItem($Spec, [string]$Why, [string[]]$Issues = @()) { [pscustomobject]@{ Spec = $Spec; Why = $Why; Issues = @($Issues) } }
function Write-PlanLine($Item) { [Console]::WriteLine("PLAN $($Item.Spec.Prefix) ($($Item.Spec.Minutes) min, visible $($Item.Spec.Visible)) <- $($Item.Why)") }
function Write-GroupLine($Group) {
  if (@($Group.Items).Count -gt 1 -and $Group.Key) {
    [Console]::WriteLine("GROUP $(@($Group.Items).Count) slice(s) share the switches $($Group.Key): $(@($Group.Items | ForEach-Object { $_.Spec.Key }) -join ', ')")
  }
  # 合用一次整板重启的几片（切片键 RebootShare，同键的排在一起）：每个键一行，只有一片的不写。
  $byShare = [ordered]@{}
  foreach ($it in @($Group.Items)) {
    $k = Get-BoardRebootShareKey $it.Spec
    if (-not $k) { continue }
    if (-not $byShare.Contains($k)) { $byShare[$k] = [Collections.Generic.List[string]]::new() }
    $byShare[$k].Add("$($it.Spec.Key)")
  }
  foreach ($k in $byShare.Keys) {
    if ($byShare[$k].Count -gt 1) { [Console]::WriteLine("REBOOT $($byShare[$k].Count) slice(s) share one reboot of the board (RebootShare '$(($k -split '\|')[0])'): $($byShare[$k] -join ', ')") }
  }
}
function Get-IsoNow { (Get-Date).ToString('yyyy-MM-ddTHH:mm:sszzz', [Globalization.CultureInfo]::InvariantCulture) }

# ---- -RescueSwitches：失联时只按开关账本救回（上板调度服务等开机之前调它） ----
# 不取板锁、不读判据、不运行切片：按账本把原值写回、读回相符后删行，再重启一次并等稳定开机（规则见 board-exec.ps1 的
# 文件头）。板子被标失联时板锁自己会拒绝（Enter-BoardLock 看到 BOARD-DEAD 就不取锁），而救回正是要在这个状态下做，
# 所以这一模式不取锁：它只写账本里的几个注册表值并重启开发板。
# 退出码：0 账本里的开关已全部写回、开发板已回到 Windows 且会话 1 与 GPU 就绪；1 账本为空或没有账本，没碰开发板
#         （调用方照旧等开机）；3 账本里有开关但没救回来（原文列出还要手工改回的项）。
if ($RescueSwitches) {
  try {
    $lkDir = if ($env:GPUWIN_BOARD_LOCK) { $env:GPUWIN_BOARD_LOCK } else { Get-BoardLockDir $Root }
    $ledPath = Get-BoardSwitchLedgerPath $lkDir
    Set-BoardSwitchLedger $ledPath
    $ledRows = @(Read-BoardSwitchLedger $ledPath)
    if (-not $ledRows.Count) {
      [Console]::WriteLine("INFO run.switch.rescue: the switch ledger $ledPath has no row; nothing was sent to the board")
      exit 1
    }
    $beRescue = if ($Backend) { . $Backend; New-BoardBackend } else { New-BoardSshBackend -BoardHost $BoardHost -Root $Root }
    $sayRescue = { param($r) [Console]::WriteLine((Format-BoardLine $r)) }
    $saved = Invoke-BoardSwitchRescue -Backend $beRescue -Path $ledPath -Emit $sayRescue -What 'an earlier run' -AgentFile (Join-Path $Root 'tools\board\board-agent.ps1')
    if ($beRescue.ContainsKey('Close') -and $null -ne $beRescue['Close']) { try { & $beRescue['Close'] } catch { } }
    if ($saved) { exit 0 }
    exit 3
  } catch {
    [Console]::WriteLine("INVALID run.switch.rescue: $($_.Exception.Message -replace '^INVALID: ', '')")
    exit 3
  }
}

# ---- 快速通道（-Fast，§1.3）独立辅助函数：叠加清单读取、读回核对与切片级 VK_DRIVER_FILES 隔离 ----
function Read-BoardOverlayManifest([string]$Path) {
  if (-not $Path -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
  try {
    $obj = [IO.File]::ReadAllText($Path) | ConvertFrom-Json -AsHashtable
    if ($obj -is [Collections.IDictionary]) { return $obj }
  } catch { }
  return $null
}
function Parse-BoardLoadedLine([string]$Line) {
  if (-not $Line) { return [pscustomobject]@{ Found = $false; Version = ''; BuildId = '' } }
  if ($Line -match 'rk3588gpu\s+([0-9.]+)\s+loaded\s*\(([^)]*)\)') {
    $ver = $Matches[1]
    $inside = $Matches[2]
    $bid = ''
    if ($inside -match '\bbuild\s+([A-Za-z0-9_.-]+)') { $bid = $Matches[1] }
    return [pscustomobject]@{ Found = $true; Version = $ver; BuildId = $bid }
  }
  return [pscustomobject]@{ Found = $false; Version = ''; BuildId = '' }
}
function Compare-BoardDriverVer([string]$A, [string]$B) {
  if (-not $A -or -not $B) { return $null }
  $pa = @($A.Trim() -split '\.'); $pb = @($B.Trim() -split '\.')
  if ($pa.Count -ne 4 -or $pb.Count -ne 4) { return $null }
  for ($i = 0; $i -lt 4; $i++) {
    $va = 0L; $vb = 0L
    if (-not [long]::TryParse($pa[$i], [ref]$va) -or -not [long]::TryParse($pb[$i], [ref]$vb)) { return $null }
    if ($va -lt $vb) { return -1 }
    if ($va -gt $vb) { return 1 }
  }
  return 0
}
# 纯函数核对快速通道读回：FileRepository .sys SHA256（含 DriverVer 不高于实装时未替换的判别）、
# loaded 行构建号、设备问题码、开机标识前后一致、预期组件内容标识；任一项不符即判 INVALID。
function Test-BoardFastReadback {
  param(
    [Collections.IDictionary]$Readback,
    [Collections.IDictionary]$Expected,
    [string]$StartBootId = '',
    [string]$EndBootId = ''
  )
  $out = [Collections.Generic.List[object]]::new()
  $rb = if ($Readback) { $Readback } else { @{} }
  $ex = if ($Expected) { $Expected } else { @{} }
  $rbBoot = if ($rb.Contains('BootId')) { "$($rb['BootId'])".Trim() } else { '' }
  $exBoot = if ($ex.Contains('BootId')) { "$($ex['BootId'])".Trim() } else { '' }
  if ($exBoot -and $rbBoot -and $rbBoot -cne $exBoot) {
    $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.boot'; Text = "boot id changed before fast-channel run (want $exBoot, got $rbBoot): readings are INVALID" })
  }
  if ($StartBootId -and $EndBootId -and $StartBootId -cne $EndBootId) {
    $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.boot'; Text = "boot id changed during fast-channel run ($StartBootId -> $EndBootId): readings are INVALID" })
  }
  $prob = if ($rb.Contains('Problem')) { "$($rb['Problem'])".Trim() } else { '' }
  $status = if ($rb.Contains('Status')) { "$($rb['Status'])".Trim() } else { '' }
  if ($prob -and $prob -cne '0') {
    $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "GPU device problem code is $prob (status $status), want 0 / OK" })
  } elseif ($status -and $status -cne 'OK') {
    $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "GPU device status is $status (problem $prob), want OK / 0" })
  }
  $wantSha = if ($ex.Contains('SysSha256')) { "$($ex['SysSha256'])".Trim().ToLowerInvariant() } else { '' }
  $gotSha = if ($rb.Contains('SysSha256')) { "$($rb['SysSha256'])".Trim().ToLowerInvariant() } else { '' }
  $wantVer = if ($ex.Contains('Version')) { "$($ex['Version'])".Trim() } else { '' }
  $gotVer = if ($rb.Contains('KmdVersion')) { "$($rb['KmdVersion'])".Trim() } else { '' }
  if ($wantSha) {
    if (-not $gotSha) {
      $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "FileRepository rk3588gpu.sys SHA256 could not be read on the board (want $wantSha)" })
    } elseif ($gotSha -cne $wantSha) {
      $cmp = Compare-BoardDriverVer $wantVer $gotVer
      $verNote = if ($null -ne $cmp -and $cmp -le 0) {
        "; DriverVer $wantVer is not higher than installed $gotVer (pnputil did not replace the driver)"
      } elseif ($wantVer -and $gotVer) {
        "; DriverVer $wantVer vs installed $gotVer"
      } else { '' }
      $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "FileRepository rk3588gpu.sys SHA256 mismatch (want $wantSha, got $gotSha$verNote)" })
    }
  }
  $wantBuild = if ($ex.Contains('LoadedBuild')) { "$($ex['LoadedBuild'])".Trim() } else { '' }
  $wantLoadedVer = if ($ex.Contains('LoadedVersion')) { "$($ex['LoadedVersion'])".Trim() } else { '' }
  if ($wantBuild -or $wantLoadedVer) {
    $loadedLine = if ($rb.Contains('LoadedLine')) { "$($rb['LoadedLine'])".Trim() } else { '' }
    $parsed = Parse-BoardLoadedLine $loadedLine
    if (-not $parsed.Found) {
      $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "kernel log loaded line missing or unparseable (want build='$wantBuild' version='$wantLoadedVer', got '$loadedLine')" })
    } else {
      if ($wantBuild -and $parsed.BuildId -cne $wantBuild) {
        $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "kernel log loaded line build id mismatch (want $wantBuild, got '$($parsed.BuildId)'; line: $loadedLine)" })
      }
      if ($wantLoadedVer -and $parsed.Version -cne $wantLoadedVer) {
        $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "kernel log loaded line version mismatch (want $wantLoadedVer, got '$($parsed.Version)'; line: $loadedLine)" })
      }
    }
  }
  $exComps = if ($ex.Contains('Components') -and $ex['Components'] -is [Collections.IDictionary]) { $ex['Components'] } else { @{} }
  $rbComps = if ($rb.Contains('Components') -and $rb['Components'] -is [Collections.IDictionary]) { $rb['Components'] } else { @{} }
  foreach ($ck in @($exComps.Keys)) {
    $wId = "$($exComps[$ck])".Trim()
    if (-not $wId -or $wId -in @('not-in-package', 'unknown')) { continue }
    $gId = if ($rbComps.Contains($ck)) { "$($rbComps[$ck])".Trim() } else { '' }
    if ($gId -cne $wId) {
      $out.Add([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.fast'; Text = "component $ck content id mismatch on board (want $wId, got '$(if ($gId) { $gId } else { 'missing' })')" })
    }
  }
  if ($out.Count -eq 0) {
    $parts = @()
    if ($gotSha) { $parts += "sys=$($gotSha.Substring(0, [Math]::Min(12, $gotSha.Length)))" }
    if ($rb.Contains('LoadedLine') -and "$($rb['LoadedLine'])") {
      $pl = Parse-BoardLoadedLine "$($rb['LoadedLine'])"
      if ($pl.BuildId) { $parts += "build=$($pl.BuildId)" } elseif ($pl.Version) { $parts += "loaded=$($pl.Version)" }
    }
    if ($prob) { $parts += "problem=$prob" }
    if ($rbBoot) { $parts += "boot=$rbBoot" } elseif ($StartBootId) { $parts += "boot=$StartBootId" }
    if ($rbComps.Count -gt 0) { $parts += "components=$($rbComps.Count)" }
    $out.Add([pscustomobject]@{ Verdict = 'PASS'; Id = 'run.fast'; Text = "fast-channel readback verified ($($parts -join ', '))" })
  }
  return $out.ToArray()
}
# 将 Vulkan 叠加件的 VK_DRIVER_FILES 仅注入切片的 run 步骤进程环境（克隆步骤与 Env，不改全局环境/注册表）。
function Add-BoardSliceVkOverlay([object[]]$Items, [string]$VkDriverFilesPath) {
  if (-not $VkDriverFilesPath) { return @($Items) }
  $out = [Collections.Generic.List[object]]::new()
  foreach ($it in @($Items)) {
    $spec = $it.Spec
    $newSteps = [Collections.Generic.List[object]]::new()
    foreach ($st in @($spec.Steps)) {
      $clone = [ordered]@{}
      foreach ($k in $st.Keys) { $clone[$k] = $st[$k] }
      $act = if ($clone.Contains('Action') -and "$($clone['Action'])") { "$($clone['Action'])" } else { 'run' }
      if ($act -eq 'run') {
        $envMap = [ordered]@{}
        if ($clone.Contains('Env') -and $clone['Env'] -is [Collections.IDictionary]) {
          foreach ($ek in $clone['Env'].Keys) { $envMap[$ek] = $clone['Env'][$ek] }
        }
        if (-not $envMap.Contains('VK_DRIVER_FILES')) { $envMap['VK_DRIVER_FILES'] = $VkDriverFilesPath }
        $clone['Env'] = $envMap
      }
      $newSteps.Add($clone)
    }
    $newSpec = [ordered]@{}
    foreach ($k in $spec.Keys) { $newSpec[$k] = $spec[$k] }
    $newSpec['Steps'] = $newSteps.ToArray()
    $out.Add([pscustomobject]@{ Spec = $newSpec; Why = $it.Why; Issues = @($it.Issues) })
  }
  return $out.ToArray()
}
# 板上一次读回快速通道所需的真实组件标识、FileRepository .sys SHA256、loaded 行与开机标识。
function Invoke-BoardFastReadback([hashtable]$Backend, [hashtable]$Facts) {
  $rb = [ordered]@{
    Problem    = "$($Facts['device.problem'])"
    Status     = "$($Facts['device.status'])"
    BootId     = "$($Facts['boot.filetime'])"
    KmdVersion = "$($Facts['kmd.version'])"
    SysSha256  = if ($Facts.ContainsKey('kmd.sys.sha256')) { "$($Facts['kmd.sys.sha256'])" } else { '' }
    LoadedLine = if ($Facts.ContainsKey('kmd.loaded.line')) { "$($Facts['kmd.loaded.line'])" } else { '' }
    Components = [ordered]@{}
  }
  foreach ($fk in @($Facts.Keys)) {
    if ($fk -match '^component\.([a-z0-9-]+)$') { $rb['Components'][$Matches[1]] = "$($Facts[$fk])" }
  }
  if ($Backend.Name -like '*fake*' -or ($rb['SysSha256'] -and $rb['LoadedLine'])) { return $rb }
  $ps = @'
$ErrorActionPreference = 'SilentlyContinue'
$inf = (Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -KeyName DEVPKEY_Device_DriverInfPath).Data
$ver = (Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -KeyName DEVPKEY_Device_DriverVersion).Data
$prob = (Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -KeyName DEVPKEY_Device_ProblemCode).Data
$dev = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' | Select-Object -First 1
if ($ver) { "FAST-RB kmd.version=$ver" }
if ($null -ne $prob) { "FAST-RB device.problem=$prob" }
if ($dev) { "FAST-RB device.status=$($dev.Status)" }
$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToFileTimeUtc()
if ($boot) { "FAST-RB boot.filetime=$boot" }
if ($inf) {
  $drv = Get-WindowsDriver -Online | Where-Object Driver -ieq $inf | Select-Object -First 1
  if ($drv -and $drv.OriginalFileName) {
    $sys = Join-Path (Split-Path $drv.OriginalFileName -Parent) 'rk3588gpu.sys'
    if (Test-Path -LiteralPath $sys -PathType Leaf) {
      "FAST-RB kmd.sys.sha256=$((Get-FileHash -LiteralPath $sys -Algorithm SHA256).Hash.ToLowerInvariant())"
    }
  }
}
# loaded 行只在驱动加载时写一次；装包到运行之间日志常写出好几 MB，只看文件末尾会找不到。从末尾按块往前找最后一行，
# 当前文件里没有时再找轮转出的 .log.1。块的第一行可能被切断，留下来与更早的一块拼上。
$ld = ''
foreach ($kl in @('C:\rock5t\gpu\logs\rk3588gpu-kernel.log', 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log.1')) {
  if ($ld -or -not (Test-Path -LiteralPath $kl -PathType Leaf)) { continue }
  $fs = [IO.File]::Open($kl, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
  try {
    $end = $fs.Length; $carry = ''
    while ($end -gt 0 -and -not $ld) {
      $take = [Math]::Min($end, 4MB); $start = $end - $take
      [void]$fs.Seek($start, [IO.SeekOrigin]::Begin)
      $buf = [byte[]]::new([int]$take); [void]$fs.Read($buf, 0, $buf.Length)
      $lines = @(([Text.Encoding]::UTF8.GetString($buf) + $carry) -split "`r?`n")
      $carry = ''
      if ($start -gt 0) { $carry = $lines[0]; $lines = @($lines | Select-Object -Skip 1) }
      $hit = @($lines | Where-Object { $_ -match 'rk3588gpu\s+[0-9.]+\s+loaded\s*\(' } | Select-Object -Last 1)
      if ($hit.Count) { $ld = $hit[0].Trim() }
      $end = $start
    }
  } finally { $fs.Dispose() }
}
if ($ld) { "FAST-RB kmd.loaded.line=$ld" }
$sf = 'C:\rock5t\gpu\installed-state.json'
if (Test-Path -LiteralPath $sf -PathType Leaf) {
  $st = [IO.File]::ReadAllText($sf) | ConvertFrom-Json -AsHashtable
  if ($st['components'] -is [Collections.IDictionary]) {
    foreach ($ck in @($st['components'].Keys)) {
      $cid = "$($st['components'][$ck]['id'])"
      if ($cid) { "FAST-RB component.$ck=$cid" }
    }
  }
  $pdir = "$($st['run']['dir'])"
  if ($pdir -and (Test-Path -LiteralPath (Join-Path $pdir 'build-info.txt') -PathType Leaf)) {
    foreach ($bl in [IO.File]::ReadAllLines((Join-Path $pdir 'build-info.txt'))) {
      if ($bl -match '^component\s+(\S+)\s+(\S+)') { "FAST-RB pkgcomp.$($Matches[1])=$($Matches[2])" }
    }
  }
}
'@
  $enc = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($ps))
  $raw = @(& $Backend.Run "pwsh -NoProfile -NonInteractive -EncodedCommand $enc" 60)
  foreach ($l in $raw) {
    if ($l -match '^FAST-RB ([A-Za-z0-9._-]+)=(.*)$') {
      $k = $Matches[1]; $v = $Matches[2].Trim()
      switch ($k) {
        'kmd.version'    { $rb['KmdVersion'] = $v }
        'device.problem' { $rb['Problem'] = $v }
        'device.status'  { $rb['Status'] = $v }
        'boot.filetime'  { $rb['BootId'] = $v }
        'kmd.sys.sha256' { $rb['SysSha256'] = $v }
        'kmd.loaded.line'{ $rb['LoadedLine'] = $v }
        default {
          if ($k -match '^component\.([a-z0-9-]+)$') { $rb['Components'][$Matches[1]] = $v }
          elseif ($k -match '^pkgcomp\.([a-z0-9-]+)$' -and -not $rb['Components'].Contains($Matches[1])) { $rb['Components'][$Matches[1]] = $v }
        }
      }
    }
  }
  return $rb
}
function Invoke-BoardFastBootRecheck([hashtable]$Backend) {
  if ($Backend.Name -like '*fake*') {
    $raw = Invoke-BoardAgent $Backend 'probe' @() 60
    foreach ($l in $raw) { if ($l -match '^FACT boot\.filetime=(\S+)') { return $Matches[1].Trim() } }
    return ''
  }
  $raw = @(& $Backend.Run 'pwsh -NoProfile -Command "''FAST-BOOT '' + (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToFileTimeUtc()"' 30)
  foreach ($l in $raw) { if ($l -match '^FAST-BOOT (\S+)') { return $Matches[1].Trim() } }
  return ''
}

# 前提（Preflight）：一批里所有切片的前提合在一起先跑（模块顶层的一次、每个切片自己的一次），判完再决定哪些切片不跑。
# 步骤的证据写到 <证据目录>\preflight\<文档号>[\<切片名>]\。返回 Entries（每一步、每一条判定的行与它护着的切片）
# 与 Outcome（Ok、Stop、Blocked、MatterLine，见 board-checks.ps1 的 Get-BoardPreflightOutcome）。前提步骤自己的行也算
# 前提：它判不过同样拦下它护着的切片（例如前提要读的设备状态读不到）。
function Invoke-BoardBatchPreflight {
  param([hashtable]$Backend, [object[]]$Items, [hashtable]$Facts, [string]$Evidence, [string]$ProbeRoot, [string]$AgentFile,
    [switch]$AllowFast)
  $jobs = @(Get-BoardPreflightJobs -Items $Items)
  $entries = [Collections.Generic.List[object]]::new()
  foreach ($job in $jobs) {
    $pdir = Join-Path $Evidence $job.Spec.Dir
    New-Item -ItemType Directory -Force $pdir | Out-Null
    $resolve = { param([string]$Inst, [string]$Kind) Join-Path $pdir (Get-BoardEvidenceLeaf $Inst $Kind) }.GetNewClosure()
    $pfSay = { param($r) $entries.Add([pscustomobject]@{ Result = $r; Keys = $job.Keys }) }.GetNewClosure()
    if (@($job.Spec.Steps | Where-Object { $null -ne $_ }).Count) {
      Invoke-BoardSliceSteps -Backend $Backend -Spec $job.Spec -Facts $Facts -Evidence $Evidence -ProbeRoot $ProbeRoot -AgentFile $AgentFile -Say $pfSay
    }
    foreach ($r in (Invoke-BoardChecks -Spec $job.Spec -Facts $Facts -Resolve $resolve -AllowFast:$AllowFast)) {
      $entries.Add([pscustomobject]@{ Result = $r; Keys = $job.Keys })
    }
  }
  [pscustomobject]@{ Entries = $entries.ToArray(); Outcome = (Get-BoardPreflightOutcome -Entries $entries.ToArray() -Items $Items) }
}

# build-info.txt 的 commit 行（tools\build.ps1 写出）：'commit gpu-win <头>[ dirty]'、'commit mesa <头> <架构,…>[ dirty]'
# 与按组件的 'commit mesa-of <组件> <头> <架构,…>[ dirty]'。返回 summary.json 的 commits：mesa 取 arm64 那一行，没有
# arm64 时取第一行；mesa_of 是组件 -> 含 arm64 的那一行的头（开发板本机运行 arm64 的用户态驱动；同一包里各组件可以
# 编自不同的 mesa 提交，判绿按模块的源码落在哪些组件取头）。没有的行不写进返回的哈希表（旧包没有这些行时整个键都不写）。
function Read-BoardCommits([string[]]$Info) {
  $gpu = ''; $mesa = ''; $first = ''
  $of = [ordered]@{}
  foreach ($l in $Info) {
    if ($l -match '^commit\s+gpu-win\s+([0-9a-f]{40})(\s|$)') { $gpu = $Matches[1]; continue }
    if ($l -cmatch '^commit\s+mesa-of\s+([a-z0-9-]+)\s+([0-9a-f]{40})\s+([a-z0-9,]+)(\s|$)') {
      if (@($Matches[3] -split ',') -ccontains 'arm64') { $of[$Matches[1]] = $Matches[2] }
      continue
    }
    if ($l -match '^commit\s+mesa\s+([0-9a-f]{40})\s+([a-z0-9,]+)(\s|$)') {
      $h = $Matches[1]
      if (-not $first) { $first = $h }
      if (@($Matches[2] -split ',') -ccontains 'arm64') { $mesa = $h }
    }
  }
  if (-not $mesa) { $mesa = $first }
  $out = [ordered]@{}
  if ($gpu) { $out['gpu-win'] = $gpu }
  if ($mesa) { $out['mesa'] = $mesa }
  if ($of.Count) { $out['mesa_of'] = $of }
  $out
}

# 读上板计划。字段写错时抛出异常，写出文件与字段。
function Read-BoardPlan([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "board-run: the plan file does not exist: $Path" }
  try { $j = [IO.File]::ReadAllText($Path) | ConvertFrom-Json -AsHashtable }
  catch { throw "board-run: the plan file $Path is not readable JSON: $($_.Exception.Message)" }
  if ($j -isnot [hashtable]) { throw "board-run: the plan file $Path is not a JSON object" }
  if ($j['schema'] -ne 1) { throw "board-run: the plan file $Path has schema '$($j['schema'])', this runner reads 1" }
  if ($j['slices'] -isnot [array] -and $null -ne $j['slices']) { throw "board-run: the plan file $Path has no 'slices' list" }
  if (-not $j.ContainsKey('slices')) { throw "board-run: the plan file $Path has no 'slices' list" }
  # changed_files 是上板计划的必填字段（出包按它选组件）；本运行器不用它，缺了说明文件不是 compose-batch.py 写的。
  if (-not $j.ContainsKey('changed_files') -or ($j['changed_files'] -isnot [array] -and $null -ne $j['changed_files'])) {
    throw "board-run: the plan file $Path has no 'changed_files' list (write [] when nothing changed)"
  }
  foreach ($e in @($j['slices'])) {
    if ($e -isnot [hashtable] -or "$($e['module'])" -notmatch '^[A-Z][A-Z0-9-]*$' -or "$($e['slice'])" -cnotmatch '^[a-z][a-z0-9-]*$') {
      throw "board-run: the plan file $Path has a slice entry without a valid 'module' and 'slice': $($e | ConvertTo-Json -Compress)"
    }
  }
  $j
}

try {
  # ---- 先判选取范围：点名模块、上板计划、对应表或纯探测时只读入用到的判据文件，免得每次都解析全仓上百份 ----
  $planPath = ''
  $pj = $null
  $mapData = @{}
  $mods = @(Split-List $Module)
  $wantMods = $null
  $isPureProbeOnly = $Run -and $ProbeOnly -and (-not $List) -and (-not $Replay) -and (-not $Plan) -and (-not $mods.Count) -and (-not $PSBoundParameters.ContainsKey('Changed')) -and (-not $Map)
  if ($Plan) {
    $planPath = [IO.Path]::GetFullPath($Plan)
    $pj = Read-BoardPlan $planPath
    $wantMods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($e in @($pj['slices'])) { $null = $wantMods.Add("$($e.module)") }
  } elseif ($mods.Count) {
    $wantMods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($m in $mods) {
      $mn = if ($m -match '^([^:]+):') { $Matches[1] } else { $m }
      $null = $wantMods.Add($mn)
    }
  } elseif ($PSBoundParameters.ContainsKey('Changed')) {
    $wantMods = $null
  } elseif ($Map) {
    $mapData = Import-PowerShellDataFile -LiteralPath $Map
    $wantMods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $mapModsPre = $mapData['Modules']
    if ($mapModsPre) {
      foreach ($mk in $mapModsPre.Keys) {
        $mn = if ("$mk" -match '^([^:]+):') { $Matches[1] } else { "$mk" }
        $null = $wantMods.Add($mn)
      }
    }
  } elseif ($isPureProbeOnly) {
    $wantMods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  }

  # ---- 读判据文件（按 $wantMods 精准读入；未限定时读入全部并核对模板） ----
  $docsDir = Join-Path $Root 'docs'
  $byMod = @{}
  $allMods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $liveList = [Collections.Generic.List[hashtable]]::new()
  if ($null -eq $wantMods -or $wantMods.Count -gt 0) {
    $specPaths = @(if (Test-Path -LiteralPath $docsDir -PathType Container) {
        @([IO.Directory]::EnumerateFiles($docsDir, 'board-checks.psd1', [IO.SearchOption]::AllDirectories)) | Sort-Object
      })
    if ($null -eq $wantMods) {
      foreach ($fp in $specPaths) {
        $s = Import-BoardSpec $fp
        # 模板（Module 为 '{{doc}}'）照常读入核对写法，不进任何计划。
        if ($s.IsTemplate) { continue }
        if ($byMod.ContainsKey($s.Module)) { throw "board-run: the module $($s.Module) has two files: $($byMod[$s.Module].File) and $($s.File)" }
        $byMod[$s.Module] = $s
        $null = $allMods.Add("$($s.Module)")
        $liveList.Add($s)
      }
    } else {
      $modRx = [regex]'(?m)(?:^|[\{\;])\s*Module\s*=\s*(?:''([^'']+)''|"([^"]+)")'
      $fileByMod = @{}
      $toLoad = [Collections.Generic.List[string]]::new()
      foreach ($fp in $specPaths) {
        $txt = [IO.File]::ReadAllText($fp)
        $m = $modRx.Match($txt)
        if ($m.Success) {
          $mn = if ($m.Groups[1].Success) { $m.Groups[1].Value } else { $m.Groups[2].Value }
          if ($mn -ceq '{{doc}}') { continue }
          if ($fileByMod.ContainsKey($mn)) {
            throw "board-run: the module $mn has two files: $($fileByMod[$mn]) and $fp"
          }
          $fileByMod[$mn] = $fp
          $null = $allMods.Add($mn)
          if ($wantMods.Contains($mn)) { $toLoad.Add($fp) }
        } else {
          $toLoad.Add($fp)
        }
      }
      foreach ($fp in $toLoad) {
        $s = Import-BoardSpec $fp
        if ($s.IsTemplate) { continue }
        if ($byMod.ContainsKey($s.Module)) { throw "board-run: the module $($s.Module) has two files: $($byMod[$s.Module].File) and $($s.File)" }
        $byMod[$s.Module] = $s
        $null = $allMods.Add("$($s.Module)")
        $liveList.Add($s)
      }
    }
  }
  $live = $liveList.ToArray()
  $findSlice = {
    param([string]$Mod, [string]$Name)
    if (-not $byMod.ContainsKey($Mod)) { throw "board-run: no board-checks.psd1 for the module '$Mod' (have: $(@($allMods | Sort-Object) -join ', '))" }
    $hit = @($byMod[$Mod].Slices | Where-Object { -not $Name -or $_.Slice -ceq $Name })
    if (-not $hit.Count) {
      $have = @($byMod[$Mod].Slices | ForEach-Object Slice) -join ', '
      throw "board-run: the module $Mod has no slice '$Name' (slices: $have; a Schema 1 file is the one slice 'all')"
    }
    $hit
  }

  # ---- 选切片：-Plan 优先；其次 -Module；其次 -Changed；都不给时全选（纯 -ProbeOnly 不选切片） ----
  $sel = [Collections.Generic.List[object]]::new()
  if ($Plan) {
    $seen = @{}
    foreach ($e in @($pj['slices'])) {
      $k = "$($e.module):$($e.slice)"
      if ($seen.ContainsKey($k)) { throw "board-run: the plan file $planPath lists the slice $k twice" }
      $seen[$k] = 1
      foreach ($x in (& $findSlice $e.module $e.slice)) { $sel.Add((New-PlanItem $x 'plan' ([string[]]@($e['issues'] | Where-Object { $_ })))) }
    }
  } elseif ($mods.Count) {
    foreach ($m in $mods) {
      $name = ''
      if ($m -match '^([^:]+):(.*)$') { $m = $Matches[1]; $name = $Matches[2] }
      foreach ($x in (& $findSlice $m $name)) { $sel.Add((New-PlanItem $x 'requested')) }
    }
  } elseif ($PSBoundParameters.ContainsKey('Changed')) {
    foreach ($p in @(Select-BoardSpecs -Specs $live -Changed (Split-List $Changed))) { foreach ($x in $p.Spec.Slices) { $sel.Add((New-PlanItem $x $p.Why)) } }
  } elseif ($Map) {
    # 给了对应表而没有点名模块：只选对应表里有的模块与切片，其余在这份证据里没有文件。
    $mapMods = $mapData['Modules']
    foreach ($s in $live) {
      foreach ($x in $s.Slices) {
        $mk = if ($x.Schema -eq 1) { $x.Module } else { $x.Key }
        if ($mapMods -and $mapMods.ContainsKey($mk)) { $sel.Add((New-PlanItem $x 'in the map')) }
      }
    }
  } elseif (-not $isPureProbeOnly) {
    foreach ($s in $live) { foreach ($x in $s.Slices) { $sel.Add((New-PlanItem $x 'all')) } }
  }
  # 时长预算（切片键 Seconds，缺省 60）：同一批里按预算从短到长排，预算相同的按选取的次序（-Stable）。
  # 运行器在这一个次序上分组与运行，-List、-List -Json 与 -Run 看到的是同一个次序。
  $sel = [Collections.Generic.List[object]]@($sel | Sort-Object -Stable -Property @{ Expression = { Get-BoardSliceBudget $_.Spec } })

  if (-not $List -and -not $Replay -and -not $Run) {
    [Console]::WriteLine('board-run: give one of -List, -Replay <evidence directory> or -Run')
    exit 3
  }

  # ---- summary.json 的 commits：包自己的两行 commit，或只换探针的一批另给的两个头 ----
  if ($GpuWinCommit -or $MesaCommit) {
    if (-not $Run) { throw 'board-run: -GpuWinCommit and -MesaCommit go with -Run, which writes summary.json' }
    if (-not $GpuWinCommit -or -not $MesaCommit) { throw 'board-run: give both -GpuWinCommit and -MesaCommit (the two heads this batch was built from)' }
    foreach ($p in @(@('GpuWinCommit', $GpuWinCommit), @('MesaCommit', $MesaCommit))) {
      if ($p[1] -notmatch '^[0-9a-f]{40}$') { throw "board-run: -$($p[0]) '$($p[1])' is not a 40-digit lowercase commit" }
    }
    if ($PackageDir) { throw 'board-run: give -PackageDir or -GpuWinCommit and -MesaCommit, not both: a package records the commits it was built from' }
  }

  # ---- 在开发板上运行 ----
  if ($Run) {
    # 开发板地址（文件头“在开发板上运行”）：没有就在这里停下，不建证据目录、不取板锁。
    if (-not $Backend -and -not $BoardHost) {
      $BoardHost = Get-BoardDefaultHost
      if (-not $BoardHost) { throw 'board-run: no board host; pass -BoardHost <host> or set RK3588GPU_BOARD_HOST to the ssh host name or alias of the board' }
    }
    $useLock = Test-BoardLockEnabled $Root
    if (-not $ProbeRoot) { $ProbeRoot = Get-BoardProbeRoot -Root $Root -PackageDir $PackageDir }
    if (-not $Evidence) {
      $main = if ($useLock) {
        Split-Path (Get-BoardLockDir $Root) -Parent | Split-Path -Parent | Split-Path -Parent
      } else {
        Get-BoardStateRoot $Root
      }
      $Evidence = Join-Path $main ("logs\board\{0}-board-run" -f (Get-Date -Format 'yyyyMMdd-HHmm'))
    }
    New-Item -ItemType Directory -Force $Evidence | Out-Null
    $Evidence = (Resolve-Path -LiteralPath $Evidence).Path
    $started = Get-IsoNow
    $expect = @{}
    $components = [ordered]@{}
    $commits = [ordered]@{}
    $ovManifestPath = $OverlayManifest
    if (-not $ovManifestPath -and $PackageDir -and (Test-Path -LiteralPath (Join-Path $PackageDir 'overlay-manifest.json') -PathType Leaf)) {
      $ovManifestPath = Join-Path $PackageDir 'overlay-manifest.json'
    }
    $ovManifest = Read-BoardOverlayManifest $ovManifestPath
    $pkgBuildId = ''
    $pkgKmdSysSha = ''
    if ($PackageDir) {
      $info = [IO.File]::ReadAllLines((Join-Path $PackageDir 'build-info.txt'))
      $v = @($info | ForEach-Object { if ($_ -match '^version\s+(\S+)') { $Matches[1] } }) | Select-Object -First 1
      if (-not $v) { throw "board-run: no 'version' line in $PackageDir\build-info.txt" }
      # -Fast 模式按板上读回的组件标识与 .sys SHA256/构建号核对，不按包版本拒跑。
      if (-not $Fast) { $expect['package.version'] = $v }
      # 组件行 'component <名> <内容标识> <说明>'，与 tools\install-resident.ps1 的读法相同。
      foreach ($l in $info) {
        if ($l -match '^component\s+(\S+)\s+(\S+)') { $components[$Matches[1]] = $Matches[2] }
        elseif ($l -match '^kmd_build_id\s+(\S+)') { $pkgBuildId = $Matches[1] }
        elseif ($l -match '^kmd_sys_sha256\s+([0-9a-fA-F]{64})') { $pkgKmdSysSha = $Matches[1].ToLowerInvariant() }
      }
      $commits = Read-BoardCommits $info
    } elseif ($GpuWinCommit) {
      # 只换探针的一批：不装包，两个头由调用方给出。
      $commits['gpu-win'] = $GpuWinCommit
      $commits['mesa'] = $MesaCommit
    }
    if ($PackageVersion -and -not $Fast) { $expect['package.version'] = $PackageVersion }
    $fastOverlayMeta = $null
    $fastStartBootId = ''
    $fastEndBootId = ''
    # 后端在拿到板锁之后、内层 try 里建：建不起来（例如找不到运行 reboot-wait.sh 的 Git Bash）时同样写一行
    # INVALID run.setup，照常写汇总、放板锁；在这之前连一句板上的命令都不发。
    $be = $null
    $agentFile = Join-Path $Root 'tools\board\board-agent.ps1'
    $all = [Collections.Generic.List[object]]::new()
    $runLines = [Collections.Generic.List[object]]::new()
    $sliceLines = @{}
    $checkLines = @{}
    # 包缺部分、档位不符而没有运行的切片：判 INVALID 且 skipped 为真。
    $notRun = @{}
    foreach ($p in $sel) { $sliceLines[$p.Spec.Key] = [Collections.Generic.List[object]]::new(); $checkLines[$p.Spec.Key] = [Collections.Generic.List[object]]::new() }
    $secs = @{}
    $dumpSecs = @{}
    $debugSecs = @{}
    # 写出一行结果并按归属收集：给了切片的 Key 时记在这些切片下，否则是整次运行的行。
    $say = {
      param($r, [string[]]$Keys = @())
      [Console]::WriteLine((Format-BoardLine $r))
      $all.Add($r)
      if (-not $Keys -or -not $Keys.Count) { $runLines.Add($r) } else { foreach ($k in $Keys) { if ($sliceLines.ContainsKey($k)) { $sliceLines[$k].Add($r) } } }
    }.GetNewClosure()
    $lockDir = ''
    if ($useLock) {
      $lockDir = Get-BoardLockDir $Root
      # 开关账本（规则见 board-exec.ps1 文件头）：本批的 Switches 写过而没还原的值，开头与放板锁之前各核一次。
      $ledger = Get-BoardSwitchLedgerPath $lockDir
      $minutes = 5; foreach ($p in $sel) { $minutes += [int]$p.Spec.Minutes }
      $purpose = if ($sel.Count) { "board-run: $(@($sel | ForEach-Object { $_.Spec.Prefix }) -join ',')" } else { 'board-run: probe-only' }
      $lock = Enter-BoardLock -Dir $lockDir -Name $LockName -Minutes $minutes -Purpose $purpose -Root $Root
    } else {
      $ledger = if ($env:GPUWIN_BOARD_LOCK) { Get-BoardSwitchLedgerPath $env:GPUWIN_BOARD_LOCK } else { Join-Path (Get-BoardStateRoot $Root) 'tmp\board-run\switch-ledger.txt' }
      $lock = [pscustomobject]@{ Ok = $true; Inherited = $false; Skipped = $true; Text = 'board lock skipped' }
    }
    # 账本路径交给执行层：Invoke-BoardReboot 回不来时按它救回（Invoke-BoardSwitchRescue，规则见 board-exec.ps1 文件头）。
    Set-BoardSwitchLedger $ledger
    $factTable = @{}
    $crashed = $false
    $ranTopoSlice = $false
    $topoRestored = $false
    # 欠下的 GPU 设备重启，各组共用（规则见 board-exec.ps1 文件头）。Shares 是这一批里共享步骤（Share）作数的运行，
    # Batch 是这一批要运行的切片（运行共享的一步时并进它们的判据取证）；两项见 board-checks.ps1 文件头“步骤键 Share”。
    $state = @{ Pending = [Collections.Generic.List[object]]::new(); Shares = @{}; Batch = @() }
    # ---- 切片的提交（文件头“切片的提交”）：给了 -CommitFile 或 -StopFile 时才做 ----
    $tx = [bool]($CommitFile -or $StopFile)
    # 已提交的切片：键 -> 它在 summary.json 里的那一项（提交时定下，之后不再重算）。
    $committed = [ordered]@{}
    # 跑完了的组（每项是一组的计划项），按运行的次序；提交过的切片按 $committed 跳过。
    $doneGroups = [Collections.Generic.List[object]]::new()
    # 不再提交的原因（GPU 设备的问题码不为 0 或读不出）；空串表示照常提交。
    $commitHold = ''
    # 见到 -StopFile、停在了提交点：退出码 5。
    $runStopped = $false
    $asLine = { param($r) [ordered]@{ verdict = "$($r.Verdict)"; id = "$($r.Id)"; text = "$($r.Text)" } }
    # 一片在 summary.json 里的那一项（-CommitFile 的一行与它同形）。
    $entryOf = {
      param($p)
      $s = $p.Spec
      $v = Get-BoardSliceVerdict -Lines $sliceLines[$s.Key].ToArray() -Checks $checkLines[$s.Key].ToArray() -RunLines $runLines.ToArray() -NotRun:($notRun.ContainsKey($s.Key))
      $ex = @(if ($v.Verdict -ceq 'FAIL') { Get-BoardSliceExcerpt -Dir (Join-Path $Evidence $s.Dir) })
      $entry = [ordered]@{
        module = $s.Module; slice = $s.Slice; verdict = $v.Verdict; skipped = [bool]$v.Skipped; reason = $v.Reason
        issues = @($p.Issues); seconds = $(if ($secs.ContainsKey($s.Key)) { $secs[$s.Key] } else { 0 })
        budget = (Get-BoardSliceBudget $s)
        evidence = $s.Dir.Replace('\', '/'); lines = @($sliceLines[$s.Key] | ForEach-Object { & $asLine $_ }); excerpt = $ex
      }
      # 证据取自别的切片的步骤（Share）时写明取自哪个切片的哪一步；没有时不写这个键。
      $shared = @(Get-BoardSharedEvidence -Dir (Join-Path $Evidence $s.Dir))
      if ($shared.Count) { $entry['shared'] = $shared }
      # 合用整板重启（RebootShare）的开机记录：合用这次重启的切片与重启前后的开机标识；没有时不写这个键。
      $boot = Get-BoardRebootRecord -Dir (Join-Path $Evidence $s.Dir)
      if ($boot) { $entry['reboot'] = $boot }
      # 失败转储与调试重跑（OnFailDump / DebugRerun）：有产出或运行过时才写，不写新键且未触发的切片不改变 summary.json 结构。
      $dumps = @(Get-BoardSliceDumps -Dir (Join-Path $Evidence $s.Dir))
      if ($dumps.Count) { $entry['dumps'] = $dumps }
      if ($dumpSecs.ContainsKey($s.Key)) { $entry['dump_seconds'] = $dumpSecs[$s.Key] }
      if ($debugSecs.ContainsKey($s.Key)) { $entry['debug_rerun_seconds'] = $debugSecs[$s.Key] }
      $entry
    }
    # -CommitFile 追加一行；写不进时记一行 INFO run.commit，照常运行（汇总里的 committed 不受影响）。
    $commitLine = {
      param($Obj)
      if (-not $CommitFile) { return }
      try {
        $cdir = Split-Path -Parent $CommitFile
        if ($cdir -and -not (Test-Path -LiteralPath $cdir)) { $null = New-Item -ItemType Directory -Path $cdir -Force }
        [IO.File]::AppendAllText($CommitFile, (ConvertTo-Json -InputObject $Obj -Depth 8 -Compress) + "`n", [Text.UTF8Encoding]::new($false))
      } catch {
        & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.commit'; Text = "the commit file $CommitFile could not be written: $($_.Exception.Message)" })
      }
    }
    # 提交跑完了的各组：条件见文件头“切片的提交”。欠着 GPU 设备重启的组等那次重启做过再提交。
    # PLAN 只公布整组；单独记录执行位置，不把开始执行当成已提交判定。
    if ($CommitFile) {
      $state.Progress = {
        param($key, $phase)
        & $commitLine ([ordered]@{ active = "$key"; phase = "$phase"; at = [DateTimeOffset]::Now.ToString('o') })
      }.GetNewClosure()
    }
    $commitGroups = {
      if (-not $tx -or $commitHold -or (Test-BoardLost) -or (Get-BoardWedged)) { return }
      if (@($runLines | Where-Object { "$($_.Id)" -cne 'run.events' -and @('FAIL', 'INVALID') -ccontains "$($_.Verdict)" }).Count) { return }
      $owed = @($state.Pending | ForEach-Object { @($_.Keys) })
      foreach ($grp in @($doneGroups)) {
        $items = @($grp | Where-Object { -not $committed.Contains("$($_.Spec.Key)") })
        if (-not $items.Count) { continue }
        if (@($items | Where-Object { $owed -ccontains "$($_.Spec.Key)" }).Count) { continue }
        $said = foreach ($p in $items) {
          $e = & $entryOf $p
          $e['committed'] = $true
          $committed["$($p.Spec.Key)"] = $e
          # 被打断而没有 summary.json 时，提交点本身也必须能认出实测的包和源码。
          $version = if ($factTable['package.version']) { "$($factTable['package.version'])" } else { "$($expect['package.version'])" }
          & $commitLine ($e + @{ pkg = $version; commits = $commits; at = (Get-IsoNow)
                                 root = $Evidence.Replace('\', '/') })
          "$($p.Spec.Key)=$($e.verdict)"
        }
        [Console]::WriteLine("COMMIT $(@($said) -join ', ')")
      }
    }
    # 运行到了哪里：被中断时写进 run.interrupted。
    $where = 'the probe'
    # Ctrl+C 一类中断（PipelineStoppedException）不进任何 catch，只走 finally；$stopped 只在走完 try（含 catch 接住的
    # 停止）之后清掉，finally 据此认出中断。
    $stopped = $true
    try {
      if (-not $lock.Ok) {
        & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.lock'; Text = $lock.Text })
      } else {
        try {
          try {
            $be = if ($Backend) { . $Backend; New-BoardBackend } else { New-BoardSshBackend -BoardHost $BoardHost -Root $Root }
            # 判据写的注册表事实（reg:<Scope>\<值名>）：Needs、Preflight 与算式引用的，开批时一并读出。
            $regFacts = [Collections.Generic.List[string]]::new()
            foreach ($p in $sel) {
              foreach ($n in @(Get-BoardRegistryFactNames $p.Spec)) { if (-not $regFacts.Contains($n)) { $regFacts.Add($n) } }
            }
            $batchSpecs = @($sel | ForEach-Object { $_.Spec })
            $modifiesTopo = Test-BoardBatchModifiesTopo $batchSpecs
            $needTotalLines = Test-BoardBatchNeedsTopoTotalLines $batchSpecs
            $needDisplayDetails = Test-BoardBatchNeedsDisplayDetails $batchSpecs
            $needVideo = Test-BoardBatchNeedsVideo $batchSpecs
            $needCapture = Test-BoardBatchNeedsCapture $batchSpecs
            $needDisplay = $ProbeOnly -or $modifiesTopo -or $needTotalLines -or $needDisplayDetails -or $needCapture -or (Test-BoardBatchNeedsDisplay $batchSpecs)
            $saveTopo = $ProbeOnly -or $modifiesTopo -or $needTotalLines
            $factTable = Invoke-BoardProbe -Backend $be -Evidence $Evidence -AgentFile $agentFile -Expect $expect -Registry $regFacts.ToArray() `
              -NeedDisplay:$needDisplay -SaveTopo:$saveTopo -VerifyKlog:$ProbeOnly -NeedDisplayDetails:$needDisplayDetails -NeedVideo:$needVideo -NeedCapture:$needCapture
            $dispSummary = if ($factTable['display.readable'] -ceq 'skipped') {
              'display skipped (no slice reads or changes display topology)'
            } else {
              "display $($factTable['display.kind']) with $($factTable['display.paths']) active path(s), targets '$($factTable['display.targets'])'"
            }
            & $say ([pscustomobject]@{ Verdict = 'PASS'; Id = 'run.probe'
                Text = "package $($factTable['package.version']) ($(Format-BoardPackageSource $factTable)); kernel log readable; console session $($factTable['session.console']); $dispSummary; probe architectures $($factTable['probe.arches'] -join ',')" })
            if ($factTable['display.readable'] -ceq 'no') {
              & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.display'; Text = "the display topology could not be read: $($factTable['display.why'])" })
            }
            # 主显示器不是标准那一台（Linkr）时，开批探测写下读数与有没有放回（board-exec.ps1 的 Get-BoardPrimaryCheck）。
            if ("$($factTable['display.primary.note'])") {
              & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.display.primary'; Text = "$($factTable['display.primary.note'])" })
            }
            $fastVerifyFailed = $false
            if ($Fast -and -not $ProbeOnly) {
              $fastStartBootId = "$($factTable['boot.filetime'])"
              $rb = Invoke-BoardFastReadback -Backend $be -Facts $factTable
              if (-not $fastStartBootId -and $rb['BootId']) { $fastStartBootId = "$($rb['BootId'])" }
              # summary.json 写板上实际读回的组件标识（叠加组件与基线保留组件均以板上实读为准）。
              foreach ($ck in @($rb['Components'].Keys)) { $components[$ck] = $rb['Components'][$ck] }
              $fastExpect = [ordered]@{}
              $ovOnly = @(if ($ovManifest -and $ovManifest.Contains('only')) { @($ovManifest['only']) } else { @() })
              $wantSha = if ($ovManifest -and $ovManifest.Contains('kmd_sys_sha256') -and "$($ovManifest['kmd_sys_sha256'])") { "$($ovManifest['kmd_sys_sha256'])" } else { $pkgKmdSysSha }
              $wantBuild = if ($ovManifest -and $ovManifest.Contains('kmd_build_id') -and "$($ovManifest['kmd_build_id'])") { "$($ovManifest['kmd_build_id'])" } else { $pkgBuildId }
              $wantVer = if ($ovManifest -and $ovManifest.Contains('version') -and "$($ovManifest['version'])") { "$($ovManifest['version'])" } else { '' }
              if ($wantSha -and (-not $ovOnly.Count -or ($ovOnly -contains 'kmd'))) { $fastExpect['SysSha256'] = $wantSha }
              if ($wantBuild -and (-not $ovOnly.Count -or ($ovOnly -contains 'kmd'))) { $fastExpect['LoadedBuild'] = $wantBuild }
              if ($wantVer) { $fastExpect['Version'] = $wantVer }
              if ($ovManifest -and $ovManifest.Contains('components') -and $ovManifest['components'] -is [Collections.IDictionary] -and $ovOnly.Count) {
                $ovExComps = [ordered]@{}
                foreach ($oc in $ovOnly) {
                  if ($ovManifest['components'].Contains($oc)) { $ovExComps[$oc] = $ovManifest['components'][$oc] }
                }
                if ($ovExComps.Count) { $fastExpect['Components'] = $ovExComps }
              }
              foreach ($fr in @(Test-BoardFastReadback -Readback $rb -Expected $fastExpect -StartBootId $fastStartBootId)) {
                & $say $fr
                if ($fr.Verdict -ceq 'INVALID') { $fastVerifyFailed = $true }
              }
              $effVkFiles = $VkDriverFiles
              if (-not $effVkFiles -and $ovManifest -and $ovManifest.Contains('vk_icd_json') -and "$($ovManifest['vk_icd_json'])") {
                $relVk = "$($ovManifest['vk_icd_json'])".Replace('/', '\').TrimStart('\')
                $effVkFiles = Join-Path "$($factTable['package.dir'])" $relVk
              }
              if ($effVkFiles) {
                $sel = [Collections.Generic.List[object]]::new([object[]]@(Add-BoardSliceVkOverlay -Items $sel.ToArray() -VkDriverFilesPath $effVkFiles))
                & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.vkoverlay'; Text = "VK_DRIVER_FILES scoped to slice processes only: $effVkFiles" })
              }
              $rbLoaded = Parse-BoardLoadedLine "$($rb['LoadedLine'])"
              $fastOverlayMeta = [ordered]@{
                fast            = $true
                base_pkg        = $(if ($ovManifest -and $ovManifest.Contains('base_version')) { "$($ovManifest['base_version'])" } else { '' })
                components      = @($ovOnly)
                formal_config   = $(if ($ovManifest -and $ovManifest.Contains('formal_config')) { [bool]$ovManifest['formal_config'] } else { $true })
                start_boot_id   = $fastStartBootId
                end_boot_id     = $fastStartBootId
                boot_changed    = $false
                sys_sha256      = "$($rb['SysSha256'])"
                loaded_build    = $rbLoaded.BuildId
                vk_driver_files = $effVkFiles
              }
            }
            if ($ProbeOnly) {
              foreach ($k in @($factTable.Keys | Sort-Object)) { [Console]::WriteLine("FACT $k=$(@($factTable[$k]) -join ',')") }
            } elseif (-not $fastVerifyFailed) {
              # 上一次运行的 Switches 写过而没还原的值（运行器被强行结束一类）：先复位，再读各组的原值。
              $where = 'the switch ledger check'
              Repair-BoardSwitchLedger -Backend $be -Path $ledger -Emit $say -When start -KlogFile (Join-Path $Evidence 'probe\switch-start-klog.txt')
              $ft = $factTable
              $judge = {
                param($s)
                $dirAbs = Join-Path $Evidence $s.Dir
                $resolve = { param([string]$Inst, [string]$Kind) Join-Path $dirAbs (Get-BoardEvidenceLeaf $Inst $Kind) }.GetNewClosure()
                foreach ($r in (Invoke-BoardChecks -Spec $s -Facts $ft -Resolve $resolve -AllowFast:$AllowFast)) {
                  & $say $r ([string[]]@($s.Key))
                  $checkLines[$s.Key].Add($r)
                }
              }.GetNewClosure()

              # ---- 前提（Preflight）：整批最先运行 ----
              # 一批里所有切片的前提合在一起先跑，一次列出全部不满足项；不过的一条只拦它护着的切片：这些切片各记一行
              # INVALID '<切片>.preflight'，原因写"unmet premise: <判定项> <原文>"，不运行；另打印一行给维护者看的说明。
              # 全部切片都被拦下（或在场批次有一条不过）时整批停下。
              $where = 'the preflight'
              $pf = Invoke-BoardBatchPreflight -Backend $be -Items $sel.ToArray() -Facts $factTable -Evidence $Evidence `
                -ProbeRoot $ProbeRoot -AgentFile $agentFile -Say $say -AllowFast:$AllowFast
              foreach ($e in @($pf.Entries)) {
                # 前提自己过的那些照常记（归属它护着的切片）；不过的那些不记 FAIL：被拦下的切片改记 INVALID 与原因。
                if (@('PASS', 'INFO') -ccontains $e.Result.Verdict) { & $say $e.Result ([string[]]$e.Keys) }
              }
              $blocked = $pf.Outcome.Blocked
              if (-not $pf.Outcome.Ok) {
                foreach ($p in $sel) {
                  if (-not $blocked.Contains($p.Spec.Key)) { continue }
                  & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = "$($p.Spec.Prefix).preflight"; Text = $blocked[$p.Spec.Key] }) ([string[]]@($p.Spec.Key))
                }
                [Console]::WriteLine($pf.Outcome.MatterLine)
              }
              if (-not $pf.Outcome.Stop) {
                # 切片要的档位与部分与板上的包不符时不运行任何步骤，只出一行 INVALID（切片判 INVALID、skipped 为真）；
                # 所需条件不满足的切片同样不碰开发板，判定给出那一行 SKIP 或 INVALID；其余按开关分组运行。
                $ready = [Collections.Generic.List[object]]::new()
                foreach ($p in $sel) {
                  if ($blocked.Contains($p.Spec.Key)) { continue }
                  $bad = Test-BoardSlicePackage $p.Spec $factTable
                  if ($bad) { Write-PlanLine $p; & $say $bad ([string[]]@($p.Spec.Key)); $notRun[$p.Spec.Key] = 1; continue }
                  # 要的数据文件不在包里：缺前提，整片不运行（不改开关、不重启 GPU 设备），写出文件与出处记录写的原因。
                  $bad = Test-BoardSliceUploads $p.Spec $PackageDir
                  if ($bad) { Write-PlanLine $p; & $say $bad ([string[]]@($p.Spec.Key)); $notRun[$p.Spec.Key] = 1; continue }
                  if ((Test-BoardNeeds $p.Spec $factTable -AllowFast:$AllowFast).Verdict) { Write-PlanLine $p; & $judge $p.Spec }
                  else { $ready.Add($p) }
                }
                $state.Batch = @($ready | ForEach-Object { $_.Spec })
                # OnlyIfFail：同批里指定的切片判为 PASS 时这一片不运行，只记一行 SKIP（切片没有在板上判过）。
                # 指定的切片不在这一批里时不跳过：单独点名跑它就是要跑它。
                $shouldRun = {
                  param($s)
                  $dep = "$($s['OnlyIfFail'])"
                  if (-not $dep) { return '' }
                  $key = "$($s.Module):$dep"
                  if (-not $sliceLines.ContainsKey($key)) { return '' }
                  $v = Get-BoardSliceVerdict -Lines $sliceLines[$key].ToArray() -Checks $checkLines[$key].ToArray() -RunLines $runLines.ToArray()
                  if ($v.Verdict -cne 'PASS') { return '' }
                  "not run: OnlyIfFail names the slice $key, which passed"
                }.GetNewClosure()
                $skipJudge = {
                  param($s, $line)
                  $checkLines[$s.Key].Add($line)
                }.GetNewClosure()
                $getVerdict = {
                  param($s)
                  (Get-BoardSliceVerdict -Lines $sliceLines[$s.Key].ToArray() -Checks $checkLines[$s.Key].ToArray() -RunLines $runLines.ToArray() -NotRun:($notRun.ContainsKey($s.Key))).Verdict
                }.GetNewClosure()
                $groups = @(Group-BoardSlices $ready.ToArray())
                # 蓝屏看门狗（Invoke-BoardBugcheckWatch）：每组跑完核一次事件，新增的只记在这一组的切片上。
                $bcState = @{ EventsSeen = 0 }
                $notifyFile = if ($env:GPUWIN_BOARD_NOTIFY) { $env:GPUWIN_BOARD_NOTIFY } else { Join-Path (Get-BoardStateRoot $Root) 'tmp\greenq\notify.log' }
                # 开跑之前就判定了的切片（包缺部分、条件不满足、前提不过）随第一个提交点一起提交。
                $readyKeys = @($ready | ForEach-Object { "$($_.Spec.Key)" })
                $early = @($sel | Where-Object { $readyKeys -cnotcontains "$($_.Spec.Key)" })
                if ($tx -and $early.Count) { $doneGroups.Add($early) }
                & $commitGroups
                for ($gi = 0; $gi -lt $groups.Count; $gi++) {
                  $g = $groups[$gi]
                  if ($StopFile -and (Test-Path -LiteralPath $StopFile)) {
                    # 停在提交点（文件头“切片的提交”）：这一组与之后各组都不运行，没在开发板上判过。
                    $rest = @($groups[$gi..($groups.Count - 1)] | ForEach-Object { @($_.Items) })
                    $runStopped = $true
                    $where = "the commit point before group $($gi + 1) of $($groups.Count)"
                    & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.stopped'
                        Text = "stopped at the commit point before group $($gi + 1) of $($groups.Count): the stop file $StopFile is there; $($committed.Count) slice(s) committed, $($rest.Count) slice(s) not run" })
                    foreach ($p in $rest) {
                      $notRun[$p.Spec.Key] = 1
                      & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = "$($p.Spec.Prefix).not-run"
                          Text = "not run: the run stopped at a commit point (the stop file $StopFile is there) before this slice; the board queue runs it in a later batch" }) ([string[]]@($p.Spec.Key))
                    }
                    break
                  }
                  $where = "group $($gi + 1) of $($groups.Count) ($(@($g.Items | ForEach-Object { $_.Spec.Key }) -join ', '))"
                  & $commitLine ([ordered]@{ begin = @($g.Items | ForEach-Object { "$($_.Spec.Key)" }) })
                  foreach ($p in $g.Items) {
                    if (Test-BoardSliceModifiesTopo $p.Spec) { $ranTopoSlice = $true }
                    Write-PlanLine $p
                    # 步骤要的架构板上一个也没有：这一步与依赖它的判据各出一行 SKIP，不运行。
                    foreach ($x in @(Get-BoardStepSkips $p.Spec $factTable)) {
                      & $say ([pscustomobject]@{ Verdict = 'SKIP'; Id = "$($p.Spec.Prefix).$($x.Name)"; Text = $x.Text }) ([string[]]@($p.Spec.Key))
                    }
                  }
                  Write-GroupLine $g
                  $next = ($gi + 1 -lt $groups.Count) -and ($groups[$gi + 1].Restart -or $groups[$gi + 1].Reboot)
                  Invoke-BoardGroupRun -Backend $be -Slices @($g.Items | ForEach-Object { $_.Spec }) -Facts $factTable -Evidence $Evidence `
                    -ProbeRoot $ProbeRoot -AgentFile $agentFile -Emit $say -Judge $judge -State $state -NextRestarts:($g.Restart -and $next) -Seconds $secs `
                    -ShouldRun $shouldRun -SkipJudge $skipJudge -Ledger $ledger -GetVerdict $getVerdict -DumpSeconds $dumpSecs -DebugSeconds $debugSecs -GlobalFailDump:$FailDump
                  if ($state['Progress']) { & $state.Progress '' 'checks' }
                  Invoke-BoardBugcheckWatch -Backend $be -Facts $factTable -State $bcState -Slices @($g.Items | ForEach-Object { $_.Spec }) -Emit $say `
                    -NotifyFile $notifyFile -Evidence $Evidence
                  if ($tx) {
                    # 提交点：GPU 设备的问题码不为 0（或读不出）时这一组与之后各组都不提交。
                    if (-not $commitHold -and -not (Test-BoardLost) -and -not (Get-BoardWedged)) {
                      $prob = try { "$(Get-BoardValue (Invoke-BoardAgent $be 'devprob') 'PNPPROB ')" } catch { "unreadable ($($_.Exception.Message))" }
                      if ($prob -notmatch '^0 ') {
                        $commitHold = "GPU device problem code and status after group $($gi + 1) of $($groups.Count): $prob"
                        & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.commit'; Text = "$commitHold; this group and the ones after it are not committed" })
                      }
                    }
                    $doneGroups.Add(@($g.Items))
                    & $commitGroups
                  }
                }
                $where = 'the closing checks'
                Complete-BoardPendingRestart -Backend $be -State $state -Emit $say -Why 'still owed after the last group'
                # 最后一组欠下的 GPU 设备重启刚补做：它这时才能提交。
                & $commitGroups
                if ($ranTopoSlice -and $factTable.ContainsKey('topo.saved') -and $factTable['topo.saved'] -ceq 'yes' -and -not $topoRestored) {
                  $topoRestored = $true
                  & $say (Restore-BoardTopo -Backend $be -Facts $factTable -Evidence $Evidence)
                }
                foreach ($r in (Invoke-BoardClosing -Backend $be -Facts $factTable -Evidence $Evidence)) { & $say $r }
                if ($Fast -and $fastStartBootId) {
                  $fastEndBootId = Invoke-BoardFastBootRecheck -Backend $be
                  if ($fastOverlayMeta -and $fastEndBootId) {
                    $fastOverlayMeta['end_boot_id'] = $fastEndBootId
                    $fastOverlayMeta['boot_changed'] = ($fastEndBootId -cne $fastStartBootId)
                  }
                  if ($fastEndBootId -and $fastEndBootId -cne $fastStartBootId) {
                    foreach ($br in @(Test-BoardFastReadback -Readback @{} -Expected @{} -StartBootId $fastStartBootId -EndBootId $fastEndBootId)) {
                      if ($br.Verdict -ceq 'INVALID') { & $say $br }
                    }
                  }
                }
              }
            }
          } catch {
            # 取证失效（INVALID: 开头）写 run.setup；其余是本程序或后端自身的错误，写 run.error 与出错位置，退出码 3。
            # 两种情况都照常写出 summary.json：开关已由各组的 finally 还原，切片按“整次运行的行”判 INVALID。
            $msg = "$($_.Exception.Message)"
            if ($msg -match '^INVALID: ') { & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.setup'; Text = $msg.Substring(9) }) }
            else {
              $at = "$(Split-Path "$($_.InvocationInfo.ScriptName)" -Leaf):$($_.InvocationInfo.ScriptLineNumber)"
              & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.error'; Text = "the runner stopped on an unexpected error at ${at}: $msg" })
              $crashed = $true
            }
          }
        } finally {
          # 异常或中断退出时，上一组省去的 GPU 设备重启可能还欠着（下一组没有运行）：开关已还原，但驱动只在设备重启时
          # 读开关，不补做就一直按改过的值运行，而注册表与结果行都显示已还原。放板锁之前补做；开发板已回不来时写明手工重启。
          # 后端没有建成（例如找不到 Git Bash）时没有任何改动与欠下的重启，不发命令。
          if ($be) { Complete-BoardPendingRestart -Backend $be -State $state -Emit $say -Why 'the run stopped before the next group restarted the GPU device' }
          # 中断时已跑完、只差这次重启的组这时提交（出错时整次运行已有 INVALID 行，不提交）；提交出错不挡放板锁。
          try { & $commitGroups }
          catch { & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.commit'; Text = "the slices that finished could not be committed: $($_.Exception.Message)" }) }
          # 组末没还原成的开关（读回不符、还原时出错）在放板锁之前再复位一次；出错只记一行，板锁照放。
          if ($be -and -not $ProbeOnly) {
            try { Repair-BoardSwitchLedger -Backend $be -Path $ledger -Emit $say -When end -KlogFile (Join-Path $Evidence 'probe\switch-end-klog.txt') }
            catch { & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.switch'; Text = "the switch ledger $ledger could not be checked: $($_.Exception.Message)" }) }
            if ($ranTopoSlice -and $factTable.ContainsKey('topo.saved') -and $factTable['topo.saved'] -ceq 'yes' -and -not $topoRestored) {
              $topoRestored = $true
              try { & $say (Restore-BoardTopo -Backend $be -Facts $factTable -Evidence $Evidence) }
              catch { & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.topo'; Text = "the display topology could not be restored: $($_.Exception.Message)" }) }
            }
          }
          if ($useLock) { Exit-BoardLock -Dir $lockDir -Name $LockName -Root $Root }
        }
      }
      $stopped = $false
    } catch {
      # 收尾（补做重启、放板锁）自身出错：照常写汇总，退出码 3。
      $at = "$(Split-Path "$($_.InvocationInfo.ScriptName)" -Leaf):$($_.InvocationInfo.ScriptLineNumber)"
      & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.error'; Text = "the runner stopped on an unexpected error at ${at}: $($_.Exception.Message)" })
      $crashed = $true
      $stopped = $false
    } finally {
      # 汇总写在 finally 里：Ctrl+C 一类中断同样写出 summary.txt、summary.json 与末行。中断记一行 INVALID run.interrupted，
      # 没有 FAIL 的切片因此判 INVALID（切片的判定规则 2），没有跑完的切片不会判 PASS；退出码 4。
      if ($stopped) {
        & $say ([pscustomobject]@{ Verdict = 'INVALID'; Id = 'run.interrupted'
            Text = "the run was interrupted (Ctrl+C or a stop request) during $where; the restores, resets and restarts done while stopping are in the lines above; a slice that did not finish is not judged" })
      }
      # 开发板卡死（board-exec.ps1 的 Get-BoardWedged）：写一行 INFO run.wedged。INFO 不改切片结论（卡死之前通过的
      # 切片照样算数，之后的切片各有一行 INVALID <前缀>.board.wedged）；队列服务按这一行在取下一批之前重启开发板。
      $wedged = if ($Run) { Get-BoardWedged } else { '' }
      if ($wedged) {
        & $say ([pscustomobject]@{ Verdict = 'INFO'; Id = 'run.wedged'
            Text = "the board is wedged: $wedged; the steps and slices after it did not run and the GPU device was not restarted; reboot the board before the next run (the board scheduler does it)" })
      }
      $sum = Get-BoardSummary $all.ToArray()
      [IO.File]::WriteAllLines((Join-Path $Evidence 'summary.txt'), [string[]](@($all | ForEach-Object { Format-BoardLine $_ }) + $sum.Line))

      # ---- summary.json ----
      $runArr = @($runLines | ForEach-Object { & $asLine $_ })
      # 提交过的切片取提交时定下的那一项（文件头“切片的提交”），其余此刻判定。
      $sliceArr = foreach ($p in $sel) {
        if ($committed.Contains("$($p.Spec.Key)")) { $committed["$($p.Spec.Key)"]; continue }
        $entry = & $entryOf $p
        if ($tx) { $entry['committed'] = $false }
        $entry
      }
      $pkg = if ($factTable['package.version']) { "$($factTable['package.version'])" } elseif ($expect['package.version']) { "$($expect['package.version'])" } else { 'unknown' }
      $doc = [ordered]@{
        schema = 1; pkg = $pkg; started = $started; finished = (Get-IsoNow); verdict = $sum.Verdict
        counts = [ordered]@{ pass = $sum.Counts.PASS; fail = $sum.Counts.FAIL; skip = $sum.Counts.SKIP; invalid = $sum.Counts.INVALID }
        evidence = $Evidence.Replace('\', '/'); plan = $planPath.Replace('\', '/')
      }
      # 没有记下提交时整个键不写（旧包）：汇总读数时据此把这批读数算旧。
      if ($commits.Count) { $doc['commits'] = $commits }
      $doc['components'] = $components
      if ($fastOverlayMeta) { $doc['overlay'] = $fastOverlayMeta }
      $doc['run'] = @($runArr)
      $doc['slices'] = @($sliceArr)
      [IO.File]::WriteAllText((Join-Path $Evidence 'summary.json'), ($doc | ConvertTo-Json -Depth 8) + "`n")
      [Console]::WriteLine("evidence: $Evidence")
      [Console]::WriteLine($sum.Line)
      # exit 写在 finally 里，中断时同样以非 0 退出（PipelineStoppedException 不经 catch，pwsh -File 否则以 0 退出）。
      # 本脚本带 [CmdletBinding()]：真实的 Ctrl+C 之后，pwsh -File 不采用 finally 里 exit 的值，仍以 0 退出（普通脚本与
      # PowerShell.Stop() 没有这个现象），所以由 pwsh -File 直接运行时先用 SetShouldExit 把退出码交给宿主。
      # 在交互会话里进程内调用时不这样做：SetShouldExit 会结束那个会话。
      if ($stopped) {
        $self = $PSCommandPath
        $top = @([Environment]::GetCommandLineArgs() | Select-Object -Skip 1 |
            Where-Object { try { [IO.Path]::GetFullPath($_) -eq $self } catch { $false } }).Count
        if ($top) { $host.SetShouldExit(4) }
        exit 4
      }
      if ($crashed) { exit 3 }
      if ($runStopped) { exit 5 }
      exit $sum.Exit
    }
  }

  # ---- 事实 ----
  if ($Map -and -not $mapData.Count) { $mapData = Import-PowerShellDataFile -LiteralPath $Map }
  $factTable = @{}
  $factFile = $Facts
  if (-not $factFile -and $Replay) {
    $cand = Join-Path $Replay 'facts.json'
    if (Test-Path -LiteralPath $cand) { $factFile = $cand }
  }
  if ($factFile) {
    $factTable = Get-Content -LiteralPath $factFile -Raw | ConvertFrom-Json -AsHashtable
  } elseif ($mapData.ContainsKey('Facts')) {
    $factTable = $mapData.Facts
  }

  # ---- 计划 ----
  if ($List -and $Json) {
    # 机器可读的切片目录：按选取的次序，不分组。字段见文件头 -Json 一条。
    $rows = foreach ($p in $sel) {
      $s = $p.Spec
      [ordered]@{
        module = "$($s.Module)"; slice = "$($s.Slice)"; key = "$($s.Key)"; schema = [int]$s.Schema
        file = [IO.Path]::GetRelativePath($Root, $s.File).Replace('\', '/'); title = "$($s.Title)"
        minutes = [int]$s.Minutes; seconds = (Get-BoardSliceBudget $s); only_if_fail = "$($s['OnlyIfFail'])"
        visible = "$($s.Visible)"; disturb = (Get-BoardDisturb $s); switches = (Get-BoardSwitchKey $s)
        preflight = $(if ($s.ContainsKey('Preflight') -or $s.ContainsKey('ModulePreflight')) { 1 } else { 0 })
        attended = "$($s['Attended'])"; screen = "$($s['Screen'])"; probe_source = (Get-BoardProbeSource $s)
        parts = @(@($s['Parts']) | Where-Object { $_ } | ForEach-Object { "$_" })
        package = "$(if ($s.ContainsKey('Package')) { $s['Package'] } else { 'base' })"
        programs = @(Get-BoardPrograms $s)
        scripts = @(Get-BoardScripts $s)
        uploads = @(Get-BoardUploads $s)
        commands = @(Get-BoardCommands $s)
        actions = @(@($s.Steps) | Where-Object { $null -ne $_ } | ForEach-Object { if ($_['Action']) { "$($_.Action)" } else { 'run' } } | Select-Object -Unique)
        needs = @(@(@($s['Needs']) + @($s['Requires'])) | Where-Object { $null -ne $_ } | ForEach-Object { "$($_.Fact)" } | Select-Object -Unique)
        requires = @(@(@($s['Requires']) + @(@($s['Needs']) | Where-Object { $null -ne $_ -and $_['Unmet'] -ceq 'INVALID' })) | Where-Object { $null -ne $_ } | ForEach-Object { "$($_.Fact)" } | Select-Object -Unique)
        conditions = @(@($s['Needs']) | Where-Object { $null -ne $_ })
        paths = @(Get-BoardSpecPaths $s)
      }
    }
    [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
    [Console]::WriteLine(([ordered]@{ schema = 1; slices = @($rows) } | ConvertTo-Json -Depth 6 -Compress))
    exit 0
  }
  if ($List) {
    # 列出的次序就是 -Run 的次序：所需条件只在开发板上才知道，这里按全部满足分组。
    foreach ($g in @(Group-BoardSlices $sel.ToArray())) {
      foreach ($p in $g.Items) {
        $s = $p.Spec
        Write-PlanLine $p
        foreach ($n in @($s['Needs'])) {
          if ($n) {
            $tag = if ($n['Unmet'] -ceq 'INVALID') { 'require' } else { 'need  ' }
            [Console]::WriteLine("  $tag $($n.Text)")
          }
        }
        foreach ($n in @($s['Requires'])) { if ($n) { [Console]::WriteLine("  require $($n.Text)") } }
        # 开关按缺省值补全后写出（不写 Scope、Restart 时为 Parameters、none），与 -List -Json 的开关串相同。
        foreach ($w in @($s['Switches'])) { if ($w) { $x = Get-BoardSwitch $w; [Console]::WriteLine("  switch $($x.Scope)\$($x.Name) = $($x.Value) (restart: $($x.Restart))") } }
        foreach ($st in @($s.Steps)) {
          if ($null -eq $st) { continue }
          $act = if ($st['Action']) { "$($st.Action)" } else { 'run' }
          $after = if ($st['AfterMatch']) { " after klog /$($st.AfterMatch.Pattern)/" } else { '' }
          $rep = if ($st['Repeat'] -is [hashtable] -and $st.Repeat.ContainsKey('Count')) { ", repeat $($st.Repeat.Count)x" } else { '' }
          $sk = if ($st['SkipIf']) { " skip-if $($st.SkipIf.Value)" } else { '' }
          $fin = if ($st['Finally']) { ', finally' } else { '' }
          if ($act -ceq 'run') {
            $per = if ($st['PerArch']) { ', per arch' } else { '' }
            if ($st['Share']) { $per += ", share $($st.Share)" }
            if ($st['Background']) { $per += ', background' }
            $per += "$rep$fin"
            [Console]::WriteLine("  step   $($st.Name) [$($st.Session)$per]$($after)$($sk): $($st.Exe) $(@($st['Args']) -join ' ')")
          } elseif ($act -ceq 'join') {
            $jExtra = " $($st.Target)" + $(if ($st['Kill']) { ', kill' } else { '' })
            [Console]::WriteLine("  step   $($st.Name) [join$jExtra$fin]$after$sk")
          } elseif ($act -ceq 'host-run') {
            [Console]::WriteLine("  step   $($st.Name) [host-run$rep$fin]$($after)$($sk): $($st.Program) $(@($st['Args']) -join ' ')")
          } elseif ($act -ceq 'host-agent') {
            $haExtra = if ("$($st['Op'])" -ceq 'start') { " start $($st.Program)" } else { " stop $($st.Target)" }
            [Console]::WriteLine("  step   $($st.Name) [host-agent$haExtra]$after$sk")
          } elseif ($act -ceq 'window') {
            $wStreams = @(Get-BoardWindowStreams $st)
            $wExtra = if ($wStreams.Count -eq 1 -and $wStreams[0] -ceq 'klog') { '' } else { ", stream $($wStreams -join '+')" }
            [Console]::WriteLine("  step   $($st.Name) [window$wExtra]$after$sk")
          } elseif ($act -ceq 'linkr-snap') {
            $sExtra = if ($st['Judge'] -is [hashtable]) { ", judge $($st['Judge']['Mode'])" } else { '' }
            [Console]::WriteLine("  step   $($st.Name) [linkr-snap$sExtra$rep$fin]$after$sk")
          } else {
            [Console]::WriteLine("  step   $($st.Name) [$act$rep$fin]$after$sk")
          }
        }
        [Console]::WriteLine("  checks $(@($s.Checks).Count)")
        # 时长预算（Seconds，缺省 60）与 OnlyIfFail、前提：-List 与 -Run 用的是同一份判据数据。
        [Console]::WriteLine("  budget $(Get-BoardSliceBudget $s) s")
        if ("$($s['OnlyIfFail'])") { [Console]::WriteLine("  onlyif fail of $(if ($s.Schema -eq 1) { $s.Module } else { "$($s.Module):$($s['OnlyIfFail'])" })") }
        if ($s['RebootShare']) { [Console]::WriteLine("  reboot shared as $($s.RebootShare)") }
        if ($s.ContainsKey('OnFailDump') -and -not ($s['OnFailDump'] -is [bool] -and -not $s['OnFailDump'])) {
          $dfDesc = if (($s['OnFailDump'] -is [bool] -and $s['OnFailDump']) -or "$($s['OnFailDump'])" -ceq 'default') {
            'default (snapshot, drvlogs)'
          } else {
            (@(@($s['OnFailDump']) | ForEach-Object { if ($_['Name']) { "$($_.Name)" } else { "$($_.Action)" } }) -join ', ')
          }
          [Console]::WriteLine("  onfail $dfDesc")
        }
        if ($s.ContainsKey('DebugRerun') -and $null -ne $s['DebugRerun']) {
          $drStep = if ($s['DebugRerun'] -is [hashtable]) { "$($s.DebugRerun.Step)" } else { "$($s.DebugRerun)" }
          [Console]::WriteLine("  debug  rerun $drStep")
        }
        $pf = $null
        if ($s.ContainsKey('Preflight') -and $s['Preflight']) { $pf = $s['Preflight'] }
        elseif ($s.ContainsKey('ModulePreflight') -and $s['ModulePreflight']) { $pf = $s['ModulePreflight'] }
        if ($pf) { [Console]::WriteLine("  preflight $(@($pf['Steps'] | Where-Object { $null -ne $_ }).Count) step(s), $(@($pf['Checks'] | Where-Object { $null -ne $_ }).Count) check(s)") }
      }
      Write-GroupLine $g
    }
    $min = 0; foreach ($p in $sel) { $min += [int]$p.Spec.Minutes }
    $nMod = @($sel | ForEach-Object { $_.Spec.Module } | Sort-Object -Unique).Count
    $nSl = if ($sel.Count -ne $nMod) { ", $($sel.Count) slice(s)" } else { '' }
    [Console]::WriteLine("BOARD-RUN: PLAN ($nMod module(s)$nSl, about $min min)")
    exit 0
  }
  foreach ($p in $sel) { Write-PlanLine $p }

  # ---- 回放 ----
  if (-not (Test-Path -LiteralPath $Replay -PathType Container)) { throw "board-run: the evidence directory does not exist: $Replay" }
  # 包档位按 -PackageVersion 核对（文件头“回放”一段）：事实里没有包版本时按它补齐。
  if ($PackageVersion -and -not $factTable.ContainsKey('package.version')) { $factTable['package.version'] = $PackageVersion }
  $started = Get-IsoNow
  $all = [Collections.Generic.List[object]]::new()
  $sliceLines = @{}
  $checkLines = @{}
  # 包缺部分、档位不符而没有判定的切片：判 INVALID 且 skipped 为真。
  $notRun = @{}
  foreach ($p in $sel) { $sliceLines[$p.Spec.Key] = [Collections.Generic.List[object]]::new(); $checkLines[$p.Spec.Key] = [Collections.Generic.List[object]]::new() }
  # 前提：证据目录里有 preflight\<文档号>[\<切片名>]\ 的按它重判，判法与 -Run 相同。过了的行（PASS、INFO）记给
  # 它护着的切片；不过的一条拦下它护着的切片：各记一行 INVALID '<前缀>.preflight' 并写原因，切片自己的判据不再判
  # （那一批没有运行它的步骤），另打印给维护者的一行；全部切片都被拦下时整批停下（Get-BoardPreflightOutcome）。
  # 没有这个目录的前提（证据早于前提，或那一批没有写前提）不判。
  $pfEntries = [Collections.Generic.List[object]]::new()
  foreach ($job in @(Get-BoardPreflightJobs -Items $sel.ToArray())) {
    $pdir = Join-Path $Replay $job.Spec.Dir
    if (-not (Test-Path -LiteralPath $pdir -PathType Container)) { continue }
    $pfResolve = { param([string]$Inst, [string]$Kind) Join-Path $pdir (Get-BoardEvidenceLeaf $Inst $Kind) }.GetNewClosure()
    foreach ($r in (Invoke-BoardChecks -Spec $job.Spec -Facts $factTable -Resolve $pfResolve -AllowFast:$AllowFast)) {
      $pfEntries.Add([pscustomobject]@{ Result = $r; Keys = $job.Keys })
      if (@('PASS', 'INFO') -cnotcontains $r.Verdict) { continue }
      [Console]::WriteLine((Format-BoardLine $r))
      $all.Add($r)
      foreach ($k in $job.Keys) { if ($sliceLines.ContainsKey($k)) { $sliceLines[$k].Add($r) } }
    }
  }
  $pfOut = Get-BoardPreflightOutcome -Entries $pfEntries.ToArray() -Items $sel.ToArray()
  if (-not $pfOut.Ok) {
    foreach ($p in $sel) {
      if (-not $pfOut.Blocked.Contains($p.Spec.Key)) { continue }
      $r = [pscustomobject]@{ Verdict = 'INVALID'; Id = "$($p.Spec.Prefix).preflight"; Text = $pfOut.Blocked[$p.Spec.Key] }
      [Console]::WriteLine((Format-BoardLine $r))
      $all.Add($r)
      $sliceLines[$p.Spec.Key].Add($r)
    }
    [Console]::WriteLine($pfOut.MatterLine)
  }
  foreach ($p in $sel) {
    if ($pfOut.Blocked.Contains($p.Spec.Key)) { continue }
    $s = $p.Spec
    $bad = Test-BoardSlicePackage $s $factTable
    if ($bad) {
      [Console]::WriteLine((Format-BoardLine $bad))
      $all.Add($bad)
      $sliceLines[$s.Key].Add($bad)
      $notRun[$s.Key] = 1
      continue
    }
    $modMap = @{}
    $mk = if ($s.Schema -eq 1) { $s.Module } else { $s.Key }
    if ($mapData.ContainsKey('Modules') -and $mapData.Modules.ContainsKey($mk)) { $modMap = $mapData.Modules[$mk] }
    $sliceDir = Join-Path $Replay $s.Dir
    $resolve = {
      param([string]$Inst, [string]$Kind)
      $key = if ($Kind -eq 'klog') { "${Inst}:klog" } else { $Inst }
      if ($modMap.ContainsKey($key)) { return (Join-Path $Replay $modMap[$key]) }
      $leaf = Get-BoardEvidenceLeaf $Inst $Kind
      Join-Path $sliceDir $leaf
    }.GetNewClosure()
    foreach ($r in (Invoke-BoardChecks -Spec $s -Facts $factTable -Resolve $resolve -AllowFast:$AllowFast)) {
      [Console]::WriteLine((Format-BoardLine $r))
      $all.Add($r)
      $checkLines[$s.Key].Add($r)
      $sliceLines[$s.Key].Add($r)
    }
  }
  $sum = Get-BoardSummary $all.ToArray()
  [Console]::WriteLine($sum.Line)

  # ---- 回放的判定写成 summary.json（照 -Run 的格式）：不在被回放的证据目录里写任何文件 ----
  if ($SummaryOut) {
    $outPath = [IO.Path]::GetFullPath($SummaryOut)
    New-Item -ItemType Directory -Force (Split-Path $outPath -Parent) | Out-Null
    $asLine = { param($r) [ordered]@{ verdict = "$($r.Verdict)"; id = "$($r.Id)"; text = "$($r.Text)" } }
    $sliceArr = foreach ($p in $sel) {
      $s = $p.Spec
      $v = Get-BoardSliceVerdict -Lines $sliceLines[$s.Key].ToArray() -Checks $checkLines[$s.Key].ToArray() -RunLines @() -NotRun:($notRun.ContainsKey($s.Key))
      $ex = @(if ($v.Verdict -ceq 'FAIL') { Get-BoardSliceExcerpt -Dir (Join-Path $Replay $s.Dir) })
      $entry = [ordered]@{
        module = $s.Module; slice = $s.Slice; verdict = $v.Verdict; skipped = [bool]$v.Skipped; reason = $v.Reason
        issues = @($p.Issues); seconds = 0
        evidence = $s.Dir.Replace('\', '/'); lines = @($sliceLines[$s.Key] | ForEach-Object { & $asLine $_ }); excerpt = $ex
      }
      $shared = @(Get-BoardSharedEvidence -Dir (Join-Path $Replay $s.Dir))
      if ($shared.Count) { $entry['shared'] = $shared }
      $boot = Get-BoardRebootRecord -Dir (Join-Path $Replay $s.Dir)
      if ($boot) { $entry['reboot'] = $boot }
      $entry
    }
    $pkg = if ($PackageVersion) { $PackageVersion } elseif ($factTable['package.version']) { "$($factTable['package.version'])" } else { 'unknown' }
    $doc = [ordered]@{
      schema = 1; pkg = $pkg; started = $started; finished = (Get-IsoNow); verdict = $sum.Verdict
      counts = [ordered]@{ pass = $sum.Counts.PASS; fail = $sum.Counts.FAIL; skip = $sum.Counts.SKIP; invalid = $sum.Counts.INVALID }
      evidence = (Split-Path $outPath -Parent).Replace('\', '/'); plan = $planPath.Replace('\', '/')
      runner = 'board-run-replay'; replay_of = ([IO.Path]::GetFullPath($Replay)).Replace('\', '/')
    }
    $doc['components'] = [ordered]@{}
    $doc['run'] = @()
    $doc['slices'] = @($sliceArr)
    [IO.File]::WriteAllText($outPath, ($doc | ConvertTo-Json -Depth 8) + "`n")
  }

  # ---- 与旧脚本的结果逐项比对 ----
  if ($Compare) {
    if (-not $mapData.ContainsKey('Compare')) { throw "board-run: -Compare needs a Compare table in the map file" }
    $mine = @{}
    foreach ($r in $all) { $mine[$r.Id] = $r.Verdict }
    $same = 0; $diff = 0; $missing = 0
    foreach ($m in @($mapData.Compare.Keys | Sort-Object)) {
      if (-not @($sel | Where-Object { $_.Spec.Prefix -eq $m })) { continue }
      $entry = $mapData.Compare[$m]
      $theirs = @{}
      $sumFile = Join-Path $Replay $entry.Summary
      if (Test-Path -LiteralPath $sumFile) {
        foreach ($l in [IO.File]::ReadAllLines($sumFile)) {
          if ($l -match '^(PASS|FAIL|CHECK|SKIP|INVALID) (\S+?): ') { $theirs[$Matches[2]] = $Matches[1] }
        }
      }
      foreach ($k in @($entry.Pairs.Keys | Sort-Object)) {
        $a = $mine["$m.$k"]; $their = $entry.Pairs[$k]; $b = $theirs[$their]
        # 旧脚本的 CHECK 是只记录的行，对应这里的 INFO。
        if ($b -eq 'CHECK') { $b = 'INFO' }
        if (-not $a -or -not $b) { $missing++; [Console]::WriteLine("MISSING $m.$k ($(if ($a) { $a } else { 'no line' })) vs $their ($(if ($b) { $b } else { 'no line' }))") }
        elseif ($a -eq $b) { $same++; [Console]::WriteLine("SAME $m.$k = ${their}: $a") }
        else { $diff++; [Console]::WriteLine("DIFF $m.$k ($a) vs $their ($b)") }
      }
    }
    [Console]::WriteLine("BOARD-COMPARE: same=$same diff=$diff missing=$missing")
    if ($diff -or $missing) { exit 1 }
    exit 0
  }
  exit $sum.Exit
} catch {
  # 本脚本自己抛出的原因已以 "board-run: " 开头，不再重复。
  [Console]::WriteLine("board-run: " + ("$($_.Exception.Message)" -replace '^board-run: ', ''))
  exit 3
}
