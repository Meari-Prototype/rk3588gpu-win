# 即插即用判据的写法

本文件规定开发板上即插即用判据的写法。判据文件是模块目录下的 `board-checks.psd1`，第 2 版按切片组织；每个键的完整写法、判定规则与分组规则以 `tools/ci/lib/board-checks.ps1` 的文件头为准，本文件写选择键的规则与理由。判据的执行、选片与结果汇总见[回归测试脚本](regression/reference.md)。

- 文档号：`TST-BRD`。
- 本文件只写判据的写法，不写开发板的操作。开发板上单独运行判据的方法见[开发板测试 › 单独运行判据](README.md#单独运行判据)。

## 1. 原则

1. 功能从缺省状态验证：不改注册表，不重启 GPU 设备或整板，不设环境变量与开关文件。缺省状态下功能不可用时判 `FAIL`，并记为驱动缺口。
2. 状态由驱动自行判断：驱动在插入、接线、启动或改设置之后的数秒内写出结论，例如就绪、锁定的时序，或停在哪一步及其取值。
3. 判据读驱动的结论与计数：每项用一两条命令、数秒内读完。驱动的结论或计数尚未提供时记为驱动缺口，不用运行数分钟的外部程序去推断状态。
4. 期望值由读到的状态推出：分辨率、刷新率、端口、显示器、能力、帧数与作业数都取自当次运行的读数，不写死。
5. 常数门槛写出处：规范条款、驱动声明的取值、参考实现的校验值，或写明来由的实测基线。写不出出处时只记录读数，不作判据。
6. 需要有人在场操作的项写成操作窗口：操作者随意操作，判据逐事件核对驱动是否每次都跟上；不在某一时刻要求操作者做某件事。

## 2. 能写什么，不许写什么

| 要表达的 | 写法 | 不许写 | 理由 |
|---|---|---|---|
| 验证缺省状态下的功能 | 切片不写 `Switches`、不含 `reboot`、`restart-gpu`、`disable-enable` 步骤，在开发板原有设置上运行 | 以开关或重启绕过缺省状态下的失效 | 缺省失效就是驱动缺口，绕过之后测到的不是用户实际使用的功能 |
| 读前提 | 切片键 `Preflight`（一组步骤与判定），或 `Needs` 里写事实 | 把前提写在注释里，或等到轮到该切片才判 | 一批开始时先列全部前提，不满足的只拦下它护着的切片，其余照跑；在场批次整批停下，不浪费在场操作者的时间 |
| 读状态与计数 | 驱动日志的结论行、计数行，或程序输出 | `sleep` 固定时长、长时间轮询，或事后从日志推断当时的状态 | 驱动的结论就是状态本身；等待只增加用时，不增加证据 |
| 推期望值 | 先 `Capture` 或 `WaitFor` 读一项状态，再用 `Kind = 'value'` 计算 | 写死显示器型号、端口号、分辨率、刷新率与信号源设置 | 对调线缆或换显示器之后写死的值全部失效 |
| 判数值与增量 | `Kind = 'value'`，`Value`、`Min`、`Max`、`Equals` 可引用变量与事实，支持四则运算与 `ceil` | 把算术写进步骤的内联 PowerShell | 写在判据里的算式进主机单测，写在步骤里的不进 |
| 判时延 | `Kind = 'latency'`，写 `Start`、`End`、`Key`、`MaxMs` 与必填的 `Source` | 只写门槛不写 `Source` | 门槛要有出处；每个事件的用时都要写出 |
| 判事件先后顺序 | `Kind = 'order'`，写 `Before`、`After` 两个正则（可选 `Key` 命名捕获组按每键校验先后） | 靠人工比对时间戳，或把先后拆成两条无关 `match` | 同类时间戳（`[秒.微秒]` / `HH:MM:SS.fff`）按开机纪元与时间戳判先后，无时间戳时按行序判；日志不完整判 `INVALID`（第 6 节） |
| 判多条证据的组合 | `Kind = 'all'` 或 `Kind = 'any'`，写 `Of = @( 子判据, … )`，子判据写 `Kind = 'match'\|'absent'\|'info'\|'order'\|'all'\|'any'`、可选 `Label` | 把复合条件硬凑进一条跨行正则，或用只记录读数的 `info` 顶替会判 PASS/FAIL 的判据 | 子判据共享外层的 `From` 与变量；`info` 子判据只作诊断记录，不改结论，它的原文写进组合判据的原文，FAIL 时能看出命中了哪些、缺了哪些证据（第 6 节） |
| 后台运行负载并同步前景操作 | 在 `run` 步骤写 `Background = $true`，前景跑 `WaitFor`/注入/查询，再由 `Action = 'join'`（`Target`、可选 `TimeoutSec`/`Kill`）回收输出 | 写阻塞式 `console` 步骤企图在其运行期间截屏，或自己起脱管子进程不管收尾 | 切片异常结束（前景步超时、运行器异常/中断、后台进程拒不退出）时 `finally` 必然强杀后台进程树并取回已有输出，绝不留孤儿进程（第 8 节） |
| 无论成败都执行的还原步 | 在还原步骤写 `Finally = $true`（支持 `run`、`restart-gpu`、`disable-enable`、`pnp-check`、`reboot`、`linkr-snap`） | 把清理/还原写成普通末步，前序失败或超时后跳过不还原 | 无论前序步骤 `FAIL`/`INVALID`/超时/前提不满足还是运行器抛异常/中断，必定在切片 `finally` 路径（后台清理之后）逐一执行（第 8 节） |
| 引用开关组首重启的内核日志 | 在带对应 `Switches` 的切片判据里直接写 `From = 'restart.on:klog'`（`gpu-device`）或 `'reboot.on:klog'`（`reboot`） | 为收启动日志在切片里重复写一步 `restart-gpu` | 组首重启的内核日志复制到同组每片证据目录（`restart-on-klog.txt` / `reboot-on-klog.txt`），`-Run` 与 `-Replay` 均可直接判读（第 3 节） |
| 板上找不到程序或脚本 | 运行器自动识别（`is not recognized`、`CommandNotFoundException`、`exit=64` 等）并判 `INVALID` | 依赖 `absent` 判据在短/空日志上放假 `PASS`，或把缺失程序误判成驱动 `FAIL` | 引用缺失程序步骤（及其 `:klog`、`-umd12`）的判据、`Extract` 与 `Capture` 一律判 `INVALID` 并附结构化原因 `{obj=<程序> field=program want=present got=missing rc=<码>}`（第 10.3 节） |
| 需要有人在场的一次操作 | `Attended` 一句英文，切片里写 `Action = 'window'` 与 `Kind = 'each'` | 固定剧本逐步要求操作者在某一时刻插拔 | 操作者的操作次数与时刻不受控；判据只判驱动每次都跟上 |
| 只判结论、很快的切片 | 切片键 `Seconds`（缺省 60），按实测值写 | 写比实测大的预算来掩盖慢步骤 | `Seconds` 是预算，不是声明值；超出预算时另记一行 `INFO <切片>.budget`（`OVER-BUDGET <用时>/<预算>`），实测秒数与预算一并写进 `summary.json`（第 8 节） |
| 诊断、故障注入、取证 | 写 `Why` 说明属于哪一类；只为失败后取证的切片加 `OnlyIfFail` | 每批都运行开调试或关沙箱的切片 | 这类切片改变环境，通过时不取证就没有价值 |
| 几个切片判同一次运行的输出 | 各切片的那一步写同一个 `Share = '<共享名>'`，程序、参数、架构、开关与包档位写成一样 | 为省一次运行把几个切片的判据并成一片，或让一片去读另一片的证据目录 | 同一批里条件全同的那一步只运行一次，各片仍按自己的判据判、各自出结论；条件有一项不同就各自运行（第 8 节） |
| 几个切片合用一次整板重启 | 各切片写同一个切片键 `RebootShare = '<共享名>'`，开关与包档位写成一样，切片里恰有一步 `reboot` | 为省一次重启把几个切片的步骤并成一片 | 同一批里各片重启之前的步骤依次运行，整板只重启一次，再依次运行各片重启之后的步骤并判定；不写这个键的切片照旧自己重启；重启之后是不是新的一次开机由判定核对（第 8 节） |
| 按读数决定某一步是否执行 | 步骤键 `SkipIf = @{ Value; Equals\|Min\|Max; Text }`，算式与 `Kind = 'value'` 相同，可引用前面步骤 `Capture` 的值与 `reg:`、`fact:` 事实 | 明知状态相同仍无条件整板重启，或把跳过逻辑藏进步骤脚本 | 条件成立时跳过该步并写一行 `SKIP`（带原因与读到的值），引用它的判据判 `SKIP`；引用的值读不到时判 `INVALID` 且不运行该步，不当作成立或不成立（第 4 节） |
| 同一步骤按固定次数重复 | 步骤键 `Repeat = @{ Count = <≥2 的整数>; Why = '<出处>' }` | 把同一步复制写几遍，或写重复次数不写出处 | 每次证据分开存为 `<步骤>-1…N`；判据缺省逐次判定（每次都要成立，失败时写出第几次），写 `Repeat = 'all'` 时合计判定（第 8 节） |
| 尚未写完的判据 | 写完再运行 | 留 `CRITERIA-PENDING` 占位却把切片排进运行 | 占位切片判不出东西，运行它只多占一次开发板时间 |
| 程序末行的计数 | `Kind = 'probe-result'`，用于末行是 `RESULT pass=<N> fail=<M> [skip=<K>] [exit=<E>]` 的程序：`skip=` 可以不写（按 0 算），也可以写在 `exit=` 之后 | 为末行不合该格式的程序误用 `probe-result`，或 `match` 正则与程序源码打印的 `RESULT` 格式不符；切片写入整套回归、HLK、全量 CTS 等长时间测试 | `probe-result` 另核对计数超出 64 位、`exit` 不是十进制整数与 `RESULT` 之后进程非 0 退出，判 `FAIL` 时自动附同源前 2 条结构化 `ERR` |
| 扫结构化错误行与环境行 | `Kind = 'errors'`（`From` 可为步骤输出、`:klog`、`:<驱动流>` 或 `-umd12`；`Max` 缺省 `0`；故障注入等预期错误写 `Allow = @( @{ Pattern\|Case\|Obj\|Field\|Want\|Got\|Rc; Source = '<出处>' } )`） | 只靠零散正则匹配自由文本报错，或写 `Allow` 不写出处 | 有 `ENV` 行判 `INVALID`，未放过的 `ERR` 超出 `Max` 判 `FAIL` 并列出前 3 条拆好字段，来源无效判 `INVALID`；`Allow` 缺出处读入即报错（第 10 节） |
| 失败自动转储与调试重跑 | 切片键 `OnFailDump = $true\|'default'\|@(…)` 与 `DebugRerun = '<步骤>'\|@{ Step; Args; Env; TimeoutSec }` | 为取证把整片改成常开详细日志，或让转储步骤影响切片判定与预算 | 仅在切片判 `FAIL` 或 `INVALID` 后运行，写 `dump-<步骤>.txt`，只记 `INFO` 不改判定；`PASS`/`SKIP` 不运行；`DebugRerun` 用时另记，不计入预算（第 10.4 节） |
| 读取非 GPU 内核日志流 | 在 `window` 写 `Stream`/`Streams`，或在判据 `From` 写 `<步骤>:<流>`（`hdmirx`/`hdmirxaud`/`usbc`/`idd`/`d3d12umd`/`d3d10umd`），配合 `each`/`latency`/`order` 判读 `[秒.微秒]` 或 `HH:MM:SS.fff` 时间戳 | 把所有驱动日志都硬塞进 GPU 内核日志或靠手动 grep | 运行器经 `board-agent.ps1 drvlogs` 增量落盘为 `<实例>-<流>.txt`，`-Run` 与 `-Replay` 同判（第 6、7.2 节） |
| 在电脑侧运行工具或后台代理 | `Action = 'host-run'`（`Program` 须在 `tools/host/registry.psd1` 登记）与 `Action = 'host-agent'`（`Op = 'start'\|'stop'` 配对，支持 `StopArgs` 还原） | 在切片里写任意本地路径/命令，或只写 `start` 不写 `stop` | 未登记或越界路径拒收判 `INVALID`（绝不执行）；`host-agent` 在切片异常/超时/中断时由 `finally` 强杀进程树并执行还原（第 10.5 节） |
| 采集画面由程序自动判读 | `Action = 'linkr-snap'` 加 `Judge = @{ Mode = 'signal'\|'solid'\|'regions'\|'scene'\|'card'\|'match'; … }`，探针打印 `SCREEN` 行声明区域与期望 | 靠人眼看截图判 `PASS`，或写死采集卡接在几号口 | `linkr-pix.py` 按带出处的门槛自动判读（`match` 只记 `INFO` 不阻断），`capture.target` 与被测口不符时判 `SKIP` 并写读数（第 10.5 节） |

## 3. 从缺省状态验证

- 切片不写 `Switches`，不含 `reboot`、`restart-gpu`、`disable-enable` 步骤时，运行器在开发板原有设置上运行它。这是功能验证的缺省写法。
- 缺省状态下功能不可用时判 `FAIL`。不为了通过而写一个打开功能的开关：开关只改变测到的对象，不改变用户实际使用的状态。
- 不写与缺省值相同的开关。写入缺省值不改变任何东西，却要重启一次设备；写 `Switches` 前先按注册表参考核对各开关的缺省值。
- 开关组开头，运行器逐项核对板上当前读数是否已等于目标值（含 `absent` 匹配开关项显式写的 `Default` 或[注册表参考](../../kmd/diagnostics/registry/reference.md)总表中的已知驱动缺省值）：已等于目标值的开关跳过写注册表与还原，记一行 `INFO <前缀>.switch.<名>`；若组内全部开关均已等于目标值且没有切片引用组首重启内核日志，同时跳过组首 GPU 重启或整板重启并记一行 `INFO <前缀>.restart.on`（或 `reboot.on`）跳过记录（上一组欠着延后重启时先补做再跑本组）。
- 开关组内任一切片的判据、`Extract` 或 `SkipWhen` 可直接写 `From = 'restart.on:klog'`（需声明 `Restart = 'gpu-device'` 的开关）或 `From = 'reboot.on:klog'`（需声明 `Restart = 'reboot'` 的开关）引用组首重启期间的内核日志；运行器将 `restart-on-klog.txt` / `reboot-on-klog.txt` 复制到同组每片证据目录，`-Run` 与 `-Replay` 均可直接判读，不必再为收启动日志多写一步 `restart-gpu`。
- 只有下列四种情形可以写开关或重启，并在切片里写 `Why` 含对应分类词：
  1. 故障注入与诊断注入（`诊断` / `故障注入` / `diagnostic` / `fault injection`）：引擎判死、页错误、提交失败、温度门限。
  2. 调试与取证（`调试` / `取证` / `debug`）：提高日志级别、打开逐帧记录。这类切片只在功能切片失败时运行，必加 `OnlyIfFail = '<功能切片名>'`。
  3. 被测对象本身是重启、停用再启用、关机或开机（`被测对象` / `subject under test` / `reboot under test` / `restart under test`）。
  4. 平台约束（`平台约束` / `platform constraint`）：仅在开机时读取的系统行为，例如更换 ACPI 表。判据先比较新旧内容，相同时不重启。
- 开关仅在启动时读取、因而必须重启时，另记一条驱动缺口：该开关改为运行时读取。
- 功能验证从缺省状态开始的一个实例见[虚拟显示器的配置测试](../../virtual-display/config/runtime-apply/testing.md)：不停用设备改虚拟显示器的台数、模式与 `Presence`，同时判“日志文件名不变、没有新的 `D0_ENTRY`”。判据既证明配置生效，也证明驱动没有重建设备。

## 4. 期望值由读到的状态推出

先读实际状态，再推出期望值：

- 分辨率与刷新率取锁定的时序或当前显示模式。
- 端口与显示器取枚举结果或 EDID 读数。
- 能力取 EDID 或驱动报告的能力位。
- 帧数与作业数取片源的头信息、探针的计数行或程序的输出。

判据的写法：

- `Capture` 是运行步骤的可选键：`Capture = @{ Name = '<变量名>'; Pattern = '<正则>' }`。正则的捕获组写成 `(?<value>…)`，没有这个组时取第一个捕获组，再没有时取整个匹配。变量名是小写字母、数字与下划线，后续步骤的参数、判据的 `Pattern` 与 `Kind = 'value'` 的算式都用 `{变量名}` 引用。
- 这一步的输出里没有匹配的行时，结果行 `<前缀>.capture.<变量名>` 判 `FAIL`，引用它的判据各判 `INVALID`。程序没有报出这个值，期望值就推不出来。
- `Capture` 也可以写成几项的数组，一步的输出里取几个值。同名的几项是同一个值的几种读数（例如系统报的与驱动日志里的），只能写在同一步里：几种读数不一致时 `<前缀>.capture.<变量名>` 判 `INVALID`，原文写出每种读数的取值与它所在的那一行；都一致且不止一种时记一行 `INFO`；只取到其中一种时按那一种，不算矛盾；一种也没有时判 `FAIL`。
- 数组里后面一项的 `Pattern` 可以写 `{名字}`，引用同一步里写在它前面、之后不再出现的名字，或前面步骤取到的值。例如先认出 Pixio 的目标号，再按 `^ROUTE target={pixio} port=(?<value>\d+) ` 取它的口号。
- 一项可以另写 `Premise = '<英文一句：切片要板上有什么>'`，这个名字就是切片的前提。它取不到（没有匹配的行、几种读数不一致）时不是被测功能的错：运行器不再运行切片后面的步骤，只出一行 `INVALID <前缀>.premise.<变量名>`，原文写 `Premise`、`Missing:` 缺什么，以及这一步读到的前 8 行；其余判据都不判，切片判 `INVALID`。依赖某台显示器的切片用它，显示器没接或关着时判 `INVALID`，不判 `FAIL`。
- 前提是整批不变的接线事实（例如“Pixio 接在某个 HDMI 目标上”）时，在带 `Premise` 的那一项另写 `Carry = $true`。同一批里一片判它不满足后，后面写了同一句 `Premise` 且 `Carry = $true` 的切片不再运行：不写开关、不重启 GPU 设备、一步不跑，只记一行 `SKIP <前缀>.premise.<变量名>`，原文写哪一片已判不满足、它的证据文件与这句前提；切片判 `SKIP`、`skipped` 为真，批次不因此判 `INVALID`。一组开关相同的切片全被这样拦下时，整组不写开关、不重启。前提会随开关、换模式、注入或前面切片的操作而变的不写 `Carry`；`window` 步骤之后才读的前提不沿用。同名几项按第一处写了 `Premise` 的那一项取 `Carry`，几项都写上更清楚。
- 步骤的参数引用了取不到的变量时，这一步是在不知道那个值的情况下运行的：来源写这一步的判据各判 `INVALID`，原文写 `the step <步骤> ran without a known {<变量名>}` 与原因。
- 接法从读数取：两个 HDMI 口接哪台显示器不固定，目标号、口号、源号、GDI 设备名、显示器序号与寄存器地址都从 `display-route.ps1` 的读数推出，写法见[开发板辅助脚本](../helpers/board-scripts/README.md)的“display-route.ps1 的用法”。认 Pixio 的读数有两种：系统报 `hdrSupported=1` 的目标，与内核日志 `link info` 行写 `hdr yes` 的目标；两种写成同名的两项、带 `Premise`。实例见 [HDR10 信令](../../display/hdr/hdr10-signaling/board-checks.psd1)。
- `WaitFor` 是运行步骤的可选键：`WaitFor = @{ Pattern = '<正则>'; TimeoutSec = 30; IntervalSec = 2 }`。运行器重复运行这一步，直到输出出现匹配的行或到了上限；等到时判 `PASS` 并写出第几次与用时，等不到判 `FAIL` 并写出最后一次输出的第一行。
- 等到时实际用时存为变量 `{<步骤名>.ms}`，由 `Kind = 'value'` 判。例如 `Value = '{lock.ms}'`、`Max = 3000`，即要求这一步在 3 秒内等到。
- `Kind = 'value'` 比数值：`Equals` 数值相等，`Min` 不小于，`Max` 不大于。同一变量前后取两次再求差就是计数增量，例如 `Value = '{after}-{before}'`、`Min = 1`。取值不是数时判 `INVALID` 并写出取值。
- 读数在内核日志里时用 `Extract` 取：命名组成为变量，判据以 `ForEach = '<Extract 名>'` 引用。日志里同类的行多于一段时，`After` 与 `Until` 截出要的一段，例如 `After` 写驱动加载行，只看重启后新起的这一次；`After` 写一个口开始读 EDID 的行、`Until` 写它读完的行，只看这个口的 EDID。
- 读数是驱动新加的一行、旧驱动不写时，在取它的 `Extract` 上写 `Premise = '<英文一句：这一行从哪里来>'`：取不到时只出一行 `INVALID <前缀>.premise.<Extract 名>`，原文写 `Premise`、`Missing:` 与取到几行；依赖它的判据不出行，切片判 `INVALID`，不判 `FAIL`。`Premise` 不能与 `Rows` 同写。实例见[第一个口的模式切换](../../display/hdmi/port0-mode-switch/board-checks.psd1)的 `stop-restore`。
- 期望值要按读数查参考表时，把表写成 `Extract` 的 `Rows`，用 `Join` 与 `On` 按读数取一行，例如按固件留下的像素时钟查锁相环参数。表的出处写在判据文件的注释里，期望不取自被判的那一行。
- 只有几条判据依赖的前提不满足时（例如这一步要的模式显示器的模式表里没有），在这几条判据或它们的 `Extract` 上写 `SkipWhen = @{ From; Present; Absent; Text }`，各判 `SKIP` 并写出原因；整片都不适用时写在切片上。`SKIP` 的原文要带读到的值时另写 `Quote = '<正则>'`：原文之后接来源里第一条匹配的行，例如[多平面翻页](../../display/mpo/plane-flip/board-checks.psd1)的 `tdr-close` 在叠加平面被拒时接被拒的那一行。
- 某一步按前面步骤或开批事实的读数决定要不要执行时，在这一步上写 `SkipIf = @{ Value; Equals|Min|Max; Text }`（`Value` 与 `Equals`/`Min`/`Max` 都是算式，写法与 `Kind = 'value'` 相同，可引用前面步骤 `Capture` 取到的值以及 `reg:`、`fact:` 事实；`Text` 写英文原因）。条件成立时不运行这一步，写一行 `SKIP <前缀>.<步骤>.skip` 带原因和读到的值；引用被跳过步骤的判据与 `Extract` 判 `SKIP`，不判 `FAIL`。条件引用的值读不到或不是数时判 `INVALID <前缀>.<步骤>.skip` 并写原因，该步不运行，不当作成立或不成立；回放同判。例如 `INS-ACPI-GPU:audio-dep` 先比较开发板与包内的 ACPI 表，相同时跳过整板重启。

一个推期望值的实例见[视频测试程序的回归](../../video/testing/apps/testing.md)：`state` 一步先读两个专利开关与节点序，再按读数推出各命令的 `-expect-*`；删去一个开关后，`state` 的说明写 `VideoDecodeH264=absent -> off`，各命令带 `-expect-h264 off` 并通过，跳过项只列在说明里。判据不写死“这个开关是开的”。

另一个实例见[USB-C 连接器的测试](../../usbc-dp/typec/connector/testing.md)：第二次插入的判据全部由第 3、4 步的读数推出，包括另一个 CC、改变的方向，以及 `reinits` 的增量；不写死插第几次会得到哪一个 CC。

前提与不适用情形的判定口径：

- 切片的被测设备一个都没有（例如没有 DP 接收端、没有 HDMI 信号源、没有投屏接收端、没有 HDR 接收端，或开发板网卡不在）：本片判 `INVALID`，写出读到的状态，不判 `SKIP`，也不判 `FAIL`（写作 `Requires`、`Needs` 加 `Unmet = 'INVALID'`、`Preflight` 或 `Capture` 的 `Premise`）。
- 逐口或逐目标遍历时某一口空着：该口那一项判 `SKIP` 并写出读到的状态，不把“没有接收端”当作失败；实例见[显示扫描的帧同步测试](../../display/scanout/vrr/testing.md)。
- 设备在，但不支持某项能力或模式（例如没有 HDR 块、没有 TEST_CRC、只有一种模式、DVI、非 PCM）：该项判 `SKIP` 并写出能力读数。
- 驱动自己的缺口按“第 3 节”判 `FAIL`，不当 `SKIP` 放过。
- 切片的判据行只有 `SKIP`、没有判出 `PASS`、`FAIL` 或 `INVALID` 时，汇总里该切片判 `SKIP`（`skipped` 为真），不再记 `INVALID (skipped)`。

## 5. 常数门槛写出处

- 数值门槛可以写成四种出处之一：
  1. 外部规范或系统超时的条款。
  2. 驱动声明或参考实现的取值。
  3. 维护者确定的产品指标，例如“插入后 3 秒内可用”；采用这一种时写明由维护者确定。
  4. 写明来由与检验方法的实测基线：统计所需的样本数、检验方法与结论。
- 写不出出处的门槛不作判据，只记录读数：用 `Kind = 'info'` 或 `Kind = 'value'` 只写出计算得到的数，不写 `Min`、`Max`、`Equals`。
- `Source` 写出门槛的出处，至少 8 个字符。`Kind = 'latency'`、`Kind = 'each'`，以及 `Min`、`Max`、`Equals` 写了常数（不引用 `{变量}`，也不是 0 或 1）的 `Kind = 'value'` 缺 `Source` 时，由判据运行器读入时拦下；`tools/ci/lib/board-checks.ps1` 的 `$script:BoardThresholdNoSource` 列出此前已有的三项例外，模块再改到这几项时补上 `Source` 并从表里删去。
- 复现率一类门槛要写成检验而不是一个凭感觉的百分比。[页错误的复现率](../../kmd/recovery/page-faults/testing.md)用 Fisher 精确检验：同一负载 `FlushIdMode = 1` 在两个驱动包上合计 60 次出现 17 次，判据比较各组 40 次的复现率，双侧概率不大于 0.001 才算条件已去掉。门槛与检验方法都写在同一节里。
- 时长预算的门槛同样写出处：`Seconds` 超过 60 时写 `Why = '<一句话：规范要求的时长、样本数及其出处>'`。
- 重复次数的门槛同样写出处：步骤写 `Repeat = @{ Count = <≥2 的整数>; Why = '<出处>' }` 时，`Why` 必填（至少 8 个字符），写明重复次数的依据（规范、状态转换或复现次数），缺少时运行器读入即报错。

## 6. 时延判据

- `Kind = 'latency'` 取两个正则 `Start` 与 `End`，`Key` 指名两边都有的捕获组 `(?<Key>…)`。运行器按行序把每一条 `Start` 与它之后同键的第一条 `End` 配对，用行首 `[秒.微秒]` 或 `[YYYY-MM-DD ]HH:MM:SS.fff` 时间戳算用时（同类时钟，`HH:MM:SS.fff` 自动处理跨零点）。
- 起点与终点都取驱动日志或带时间戳步骤输出的时间戳：
  - 冷启动从驱动加载行到就绪结论行，`Start` 写驱动加载那一行。
  - 热插拔从检测到连接的行到该端口的就绪结论行。
- `MaxMs` 是门槛，`Source` 必写，写出门槛的出处：外部规范或系统超时的条款、驱动声明或参考实现的取值，或维护者确定的产品指标（例如“插入后 3 秒内可用”，写明由维护者确定）。结果行写每一对的用时、最大值与未配对数；最大值超过 `MaxMs` 或有未配对的 `Start` 时判 `FAIL`。
- 每个事件单独判，不取平均值。一个事件慢了就是一次可见的等待，平均值会把它掩掉。
- 来源可写 `<步骤>:klog`、`<步骤>:<驱动流>`（`hdmirx`/`hdmirxaud`/`usbc`/`idd`/`d3d12umd`/`d3d10umd`，落盘为 `<实例>-<流>.txt`）、`<步骤>-umd12` 或带时间戳的步骤输出 `<步骤>`。判据不自己解析时间戳算术。
- 只判先后顺序、不设固定毫秒门槛时用 `Kind = 'order'`：写必填正则 `Before` 与 `After`（支持 `{变量}` 占位符，不写 `Pattern`，也不写范围截断键 `Until`），可选 `Key` 指名两个正则共有的命名捕获组 `(?<Key>…)` 按每个键分别核对先后。两行均带同类时间戳（内核日志 `[秒.微秒]` 或驱动日志 `HH:MM:SS.fff`）时先按开机纪元（`KLOGR boot:`）再按时间戳比较（同时间戳按行序破平），无时间戳时按行序比较；任一正则未命中、先后颠倒或同键缺一边判 `FAIL`，内核日志不完整（`incomplete`）判 `INVALID`。
- 两条以上的证据要同时成立或任一成立时用 `Kind = 'all'` 或 `Kind = 'any'`，把子判据写在 `Of = @( @{ Kind = …; … }, … )` 里（子判据可写 `match`、`absent`、`info`、`order`、`all`、`any`，共享外层的 `From`、`ForEach` 与变量，可选 `Label` 写进结果原文）。`all` 要求所有非 `info` 子判据 PASS，`any` 只要任一非 `info` 子判据 PASS；`Kind = 'info'` 的子判据只作诊断记录，不改结论，它的原文写进组合判据的原文（FAIL 时列出全部子判据与证据，用来区分命中了哪些、缺了哪些）。

## 7. 有人在场的写法

### 7.1 前提

- 切片需要有人在场时写 `Attended`，一句英文写明在场的人做什么，例如 `Plug the HDMI cable in and out a few times.`。非空、不超过 200 字符。
- 开始前一次列出全部前提：接哪些设备、信号源输出什么内容（例如持续的声音、非全黑的画面）。前提写进切片键 `Preflight`：

  ```powershell
  Preflight = @{
    Steps  = @(
      @{ Name = 'device'; Action = 'pnp-check' }
      @{ Name = 'state'; Action = 'run'; Session = 'service'; Exe = '{pkg}\gpudiag.ps1'; Args = @('state'); TimeoutSec = 20 }
    )
    Checks = @(
      @{ Id = 'device-ok'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      @{ Id = 'video-on'; From = 'state'; Kind = 'match'; Pattern = 'VideoEnable=1' }
    )
  }
  ```

- `Preflight` 可以写在模块顶层或切片里，只认 `Steps` 与 `Checks` 两个键。整批开始时最先运行；一批里所有切片的前提合在一起先行运行，一次列出全部不满足的项。不是 `PASS` 或 `INFO` 的一条只拦下它护着的切片：切片里写的护着那一片，模块顶层写的护着本批里该模块的各片。被拦下的切片不运行，汇总里各记 `INVALID`，原因写纯英文 `unmet premise: <判定项> <原文>`（多项以 `; ` 相接，避免控制台编码乱码）；其余切片照常运行。另打印一行给操作者看的说明，写明哪几片没跑、缺什么、该怎么接。本批全部切片都被拦下时整批停下。在场批次（有切片写了 `Attended`）任何一条不过即整批停下，每个切片的原因列全部不满足项。
- 前提读板上已有的状态，不写开关、不重启。`Preflight` 因此不接受 `window` 步骤，写了读入即报错。
- 能自动测量的前提一律由判据测量。操作者到场之前，设备在位、信号已锁定、输入非空都要先判过；不满足时不叫人到场。
- 开发板常设的非缺省值写成注册表事实 `reg:<Scope>\<值名>`，Scope 写 `Parameters` 或 `ClassKey`。事实在开批时读一次，值写成 `0x…`、`absent` 或 `unknown`；比较按数值，`absent` 算 0，`unknown` 不算数。`Needs`、`Requires` 与算式都可以引用：

  ```powershell
  Needs = @(
    @{ Fact = 'reg:Parameters\HwSch'; Equals = 0; Text = 'HwSch unset or 0 (at 1 the driver reports no video node)' }
  )
  Requires = @(
    @{ Fact = 'dp.connected'; Equals = 'yes'; Text = 'a DP sink connected on USB-C' }
  )
  ```

  依赖这类常设值的切片必须把事实写进 `Needs`、`Requires` 或 `Preflight`，否则判据看不出开发板与别的板子不同。驱动缺省就满足的开关不写成前提：`absent` 按 0 比较，缺省开的开关（如 `VideoEnable`）不设时会被判为不满足。
- `Needs` 每项写 `Fact`、`Text` 与 `Min`、`Max`、`Equals` 至少一项，另可选 `Unmet = 'SKIP' | 'INVALID'`（缺省 `'SKIP'`）。`Unmet` 为缺省 `'SKIP'` 且事实不满足时，本片不运行步骤，出 `SKIP <前缀>.needs` 并写出读到的值，切片判 `SKIP`（`skipped` 为真）；事实没有探测到时判 `INVALID`。
- 按片前提写成 `Requires`（顶层或切片键，写法同 `Needs`，不写 `Unmet`），或在 `Needs` 的该项写 `Unmet = 'INVALID'`：事实不满足时（例如整片的被测设备不在）本片不运行步骤，只出一行 `INVALID <前缀>.requires`，原文写出事实名、期望与读到的值（`requires: <Text> (probed <Fact> = <值>, want <期望>)`）；**只判本片 `INVALID`**，同批其他切片照常执行与判定。事实没有探测到时同样判 `INVALID <前缀>.requires`。
- 开批派生事实（按本批切片引用需求自动探测并写入 `facts.json`，供 `Needs`、`Requires`、`SkipIf`、`Kind = 'value'` 与 `Judge` 引用）：
  - 显示拓扑与端口能力：`display.readable`、`display.paths`、`display.kind`、`display.targets`、`display.primary.{target,mode,refresh}`、`display.hdr.targets`（支持 HDR 的目标号列表，`Min = 1` 按个数比较），以及逐目标 `display.t<N>.{source,active,lines,refresh,total_lines,port,vp,receiver,hdr,dc30,max_tmds,preferred}`（`hdr`/`dc30` 为 `0|1`，`max_tmds` 为整数 kHz）。
  - 视频硬件单元节点：`video.readable` 与 `video.node.{vdec,av1,enc,leg,jpg,rga,iep,vd1}`（取自 `gpudiag state` 的 `video_jobs_inflight`，有节点为正整数节点号，无节点为 `0`）。
  - 采集目标与运行令牌：`capture.target`（开批由 `linkr-pix.py identify` 比对采集图与板上活动屏认出的显示目标号，无信号或低相关为 `'none'`）与 `run.token`（每次运行唯一令牌，供电脑侧步骤 `{run.token}` 引用）。

### 7.2 操作窗口

- 插拔与改设置写成一段窗口：步骤 `Action = 'window'`，写 `Prompt`（英文一句，不超过 200 字符）与 `Seconds` 或 `UntilPattern`。`Prompt` 写明操作者可以做什么，次数与时刻不限。
- 窗口期间运行器每 2 秒轮询采集日志流：缺省采集 GPU 内核日志（`<步骤>-klog.txt`）；写 `Stream = '<流>'` 或 `Streams = @('<流1>', …)`（支持 `klog`、`hdmirx`、`hdmirxaud`、`usbc`、`idd`、`d3d12umd`、`d3d10umd`，二者不可同写）时经 `board-agent.ps1 drvlogs` 采集对应驱动日志并写 `<步骤>-<流>.txt`（`UntilPattern` 在全部采集流上匹配），并记一行 `INFO` 写实际用时与行数。只写 `UntilPattern` 时最多等 120 秒。
- 用了窗口的切片必须写 `Attended`，否则读入报错。
- 窗口里逐事件判：`Kind = 'each'`，写 `Trigger` 与 `Response` 两个正则、配对的 `Key`、`WithinMs` 与事件数下限 `Min`（`From` 可为 `<步骤>:klog`、`<步骤>:<驱动流>`、`<步骤>-umd12` 或步骤输出，时间戳支持 `[秒.微秒]` 与 `HH:MM:SS.fff`）。每一条 `Trigger` 行都要在 `WithinMs` 内有同一个 `Key` 的 `Response` 行；有一个事件没有回应、有一条超时或有行没有时间戳时判 `FAIL`。
- 判据只判“驱动每次都跟上了”，不判操作者做了几次、在什么时候做。固定剧本要求操作者在某一时刻插拔，操作者做不到，判据也测不到真实使用中的任意顺序。

## 8. 用时与预算

- 切片键 `Seconds` 是时长预算，单位秒，缺省 60。运行器在一批里按预算从短到长排切片，实测超过预算时另记一行 `INFO '<前缀>.budget'`，原文以 `OVER-BUDGET <用时>/<预算>` 开头：只记不判，判定项都通过的切片仍判 `PASS`。超预算说明判据慢，不说明被测功能坏了。
- 预算超过 60 秒时必须写 `Why` 说明出处。`Why` 的一句话写出规范要求的时长、统计所需的样本数及其出处。
- 只读结论的切片预算为数秒。只有被测对象本身需要时间时（解码一段片源、触发一次超时恢复、温升）才更长，并在 `Why` 写明原因。
- `summary.json` 为每个切片写实测秒数 `seconds` 与预算 `budget`。超预算只记在结果行与汇总里，不改变切片判定；切片同时有 `FAIL` 时照常按失败处理。改法是按这次各步的用时重写 `Seconds` 与 `Why`，或把慢的步骤改快。
- 预算反过来远大于实测时（例如预算超过 60 秒而最近多次 `PASS` 用时中位数的 3 倍仍小于预算），同样应按实测重写 `Seconds`，超过 60 秒时写 `Why`。
- 不写没有 `Why` 的 `sleep` 自己等。步骤要等一个条件成立时用 `WaitFor`，上限写 `TimeoutSec`；等到的用时存为 `{<步骤名>.ms}`，可另判它是否在门槛之内。
- 几个切片判同一个程序的同一次运行时，各片的那一步写同一个 `Share = '<共享名>'`（运行步骤的键，小写字母、数字与 `-`）。同一批里共享名、会话、程序、参数、环境变量、架构、上传的程序、取不取内核日志、开关组与包档位都相同、两次之间没有整板重启的步骤只运行一次（重启之后的步骤不取重启之前那一次运行的证据）；后面的切片复制那一次的输出与日志作为自己这一步的证据，记一行 `INFO <前缀>.<步骤>.shared`，证据目录里的 `<步骤>-shared.txt` 与 `summary.json` 的 `shared` 写明证据取自哪个切片的哪一步。任何一项不同就各自运行，`INFO` 写出哪一项不同。先运行的那一片被跳过或这一步 `INVALID` 时，由下一个要它的切片运行。判据照常按本切片的步骤名引用，回放与在线运行同判。`Share` 不能与 `WaitFor`、`AfterMatch` 同写，不写在 `Preflight` 里。
- 要整板重启的切片，重启之后的读数不怕别的切片的步骤排在它的重启与读数之间时，写切片键 `RebootShare = '<共享名>'`（小写字母、数字与 `-`）。同一批里写了同一个名字、开关组与包档位都相同的切片排在一起：各片重启之前的步骤依次运行，整板重启一次，再依次运行各片重启之后的步骤并判定。没写这个键的切片照旧自己重启。一片重启之前的步骤失败只影响它自己的判定；它的前提（`Premise`）没有取到时它不再运行，不拦别的切片的重启。写了这个键的切片恰有一步 `Action = 'reboot'`（它之前的步骤在重启之前运行，之后的在重启之后），没有 `verifier-oneboot` 步骤，重启那一步不写 `AfterMatch`。
- 合用重启的每片证据目录里有 `<重启的步骤>-boot.txt`：首行写合用这次重启的切片与这一片在重启之前运行过的步骤，其后是 `tools/board/reboot-wait.sh` 的 `previous boot …; reboot issued at …` 与 `WINDOWS UP: boot …` 两行原文，开机时刻就是开机标识。判定出一行 `<前缀>.<重启的步骤>.boot`：重启之后的开机标识与重启之前的相同（开发板没有真的重启）、或这一片重启之前的步骤没有都记在重启之前时判 `INVALID`，重启之后各步的判据同判 `INVALID`，不判 `FAIL`；回放同判。
- 只为失败后取证的切片写 `OnlyIfFail = '<切片名>'`：同一批里那一个切片判 `FAIL` 或 `INVALID` 时才运行；那一片通过时这一片不运行，记一行 `SKIP`，切片判 `SKIP`（`skipped` 为真），批次不算 `INVALID`。指定的切片不在这一批里时不跳过，单独点名运行它就是要运行它。
- 同一步骤要按固定次数重复执行时（例如 `KMD-MEM-SCAN:pnp-restart` 的连续重启），在该步写 `Repeat = @{ Count = <≥2 的整数>; Why = '<出处>' }`。运行器将其展开为 `<步骤>-1`…`<步骤>-N`（与 `PerArch` 同写时为 `<步骤>-<架构>-1`…`N`），每次的输出与内核日志分开存放。引用该步的判据与 `Extract` 缺省逐次判定（`Repeat = 'each'`，每次都要成立，编号可用 `{iter}` 或自动追加 `.1`…`.N`，原文带 `repeat <k> of <N>:` 写明第几次）；判据或 `Extract` 写 `Repeat = 'all'` 时把各次合并为一次合计判定（原文带 `across <N> repeat(s)`，`probe-result` 对各次计数求和并逐次核对退出码，任一次来源无效即判 `INVALID`）。`Repeat` 不能与 `Share`、`WaitFor`、`Capture` 同写，不能用于 `window`、`verifier-oneboot`、`Preflight` 步骤或 `RebootShare` 切片的 `reboot` 步骤；不写 `Repeat` 的步骤行为不变。
- 需要一边在后台跑探针/负载、一边在前景做 `WaitFor`、故障注入、诊断查询或抓帧时，在后台 `run` 步骤上写 `Background = $true`（不可与 `WaitFor`、`Capture`、`Share`、`Repeat`、`PerArch`、`Finally` 同写，不可用于 `Preflight`），并在后续步骤写 `Action = 'join'`（必填 `Target = '<后台步骤名>'`，可选 `TimeoutSec` 缺省 60 秒，可选 `Kill = $true` 主动强杀并收输出；每个后台步骤必须且只能被 `join` 一次，期间不得有 `reboot` 或 `verifier-oneboot`）。正常结束或 `Kill = $true` 结束记 `INFO`，后台进程到时拒不退出时强杀整棵进程树、取回已有输出并记 `INVALID`（进程树结束不了时置组停标志，不再运行同组后续步）。若切片异常结束（前景步超时、运行器抛异常/中断、前提不满足），执行层的 `finally` 路径必然逆序强杀所有未 `join` 的后台进程树并取回已有输出落盘到 `<后台步骤>.txt`，绝不留下孤儿进程。
- 切片修改了场上临时状态（如虚拟显示器台数、HDR 开关、临时模式）且无论成败都必须还原时，在还原步骤上写 `Finally = $true`（不可用于 `window`、`verifier-oneboot`、`join`、`Preflight` 或 `RebootShare` 的 `reboot` 步，不可与 `Background`、`Share`、`AfterMatch` 或 `Capture` 的 `Premise` 同写）。无论前序步骤 `PASS`、`FAIL`、`INVALID`、超时、前提不满足还是运行器抛异常/中断，所有 `Finally = $true` 步骤必定在切片 `finally` 路径（未 `join` 后台步骤清理之后、Driver Verifier 复位之前）按声明次序逐一执行，每步独立捕获异常互不阻塞；仅整板失联时跳过并记 `INVALID`。

## 9. 有人在场的批次

带 `Attended` 的切片需要人在开发板旁配合，运行前先核对要做的操作与硬件接线。

1. 先用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -List -Module <文档号>[:<切片名>]`（或加 `-Json`）查看要运行切片的 `Attended` 说明，以及是否带前提（`Preflight`）。
2. 按前提接好设备、确认信号源输出与所需操作，再按[开发板测试 › 单独运行判据](README.md#单独运行判据)运行对应切片。
3. 开始运行后先核对前提。在场批次里任一条前提不过即整批停下，结果写 `unmet premise: …`，并在控制台打印 `PREFLIGHT:` 行说明缺什么、该怎么接；切片不运行。
4. 窗口里操作者在开发板旁随意操作。窗口结束后判据逐事件核对驱动每次都在门槛内写出就绪结论。
5. 运行结束后直接看控制台末行与证据目录里的 `summary.txt`、`summary.json`（判 `FAIL` 的切片另带 `excerpt` 原文摘录），不在事后询问当时是否做过某件事；能自动测量的前提由判据测量。
6. `summary.json` 记录整次运行起止时间与各切片的实测秒数 `seconds` 和预算 `budget`。

## 10. 错误行契约与 `errors` 判据

程序输出与驱动日志共用一套结构化错误行契约，使判据运行器可以用同一种 `Kind = 'errors'` 判法扫描所有来源，在失败时直接给出对象、字段、期望与实际值。

### 10.1 程序输出统一格式

探针、板上脚本与电脑侧程序输出一律英文一行，键值以空格分隔：

```
ERR    <源> case=<用例> obj=<对象> field=<字段> want=<期望> got=<实际> [rc=<码>] [basis=<门槛出处>] [ctx="k=v,k=v"] [dump=<文件>]
ENV    <源> case=<用例> obj=<对象> field=<前提> want=<要求> got=<读数> [ctx=…]
SKIP   <源> case=<用例> obj=<对象> field=<能力> want=<要求> got=<读数> [ctx=…]
STAT   <源> <k>=<v> …
ERRSUM <源> err=<n> env=<n> skip=<n> repeats=<n>
DUMP   <源> case=<用例> begin
…（定位所需的状态，每段不超过 200 行）
DUMP   <源> end lines=<n>
RESULT pass=<p> fail=<f> skip=<s> exit=<十进制>
```

- `<源>` 写程序名（如 `d3d12probe`、`vdecprobe`、`hrx-check`、`gpudiag`、`castsim`、`mira-rx`、`mira-cast`、`capture-check`、`wasrec`）。
- 类别语义：`ERR` 判 `FAIL`；`ENV` 表示被测设备不在或前提不满足，判 `INVALID`；`SKIP` 表示设备在但不支持（已有的 `TEST <名> SKIP reason=…` 保留）；`STAT` 只记录。
- 值的写法：不含空格、双引号或 `=` 时直接写；含空格、双引号或 `=` 时加双引号，内部双引号写 `\"`（Windows 路径中的反斜杠如 `\\.\DISPLAY1` 原样保留）。不适用写 `-`，没找到写 `absent`。`basis=` 写门槛的出处（规范条款、驱动常量名或实测基线）；没有出处的数值不当门槛，只进 `STAT`。
- `rc=` 的写法：HRESULT 与 NTSTATUS 写 `0x%08X(名字)`；VkResult 写 `VK_ERROR_DEVICE_LOST(-4)`；Win32 错误写 `win32:<n>`。
- 位置与去重：`ERR` 写在该项的 `TEST … FAIL` 行之前，`TEST` 行带 `err=<本项 ERR 行数>` 与适配器号；同一 `(case, obj, field)` 只写第一次，之后只计数，`RESULT` 之前写 `ERRSUM`。
- 退出码：环境不可用（如 `exit=2`）末行 `skip≥1` 并写 `ENV` 行；崩溃由异常过滤写十进制异常码与 `ERR … obj=process field=exception`。
- PowerShell 板上脚本与 `tools/gpudiag.ps1` 共用 `tools/lib/probe-err.ps1` 的 `Write-ProbeError`（配套 `New-ProbeErrorState`、`Format-ProbeErrorLine` 与 `Write-ProbeErrorSummary`）写出这些行。

### 10.2 驱动日志统一格式

内核日志与用户态驱动日志保留原有行首，在句末追加结构化尾部：

```
[秒.微秒] E <模块>: <英文一句> {obj=<对象> field=<字段> want=<期望> got=<实际> [st=0x<NTSTATUS>] [ctx="k=v,…"]}
[秒.微秒] D <模块>.dump <段名>: <十六进制>
```

- `W` 级的拒绝与交叉核对行同样在句末加 `{obj=…}` 尾部；用户态驱动日志保留原行首（如 `HH:MM:SS.mmm t<tid> E|W …` 或 `E <模块>: …`）并加同一尾部。
- `D <模块>.dump` 只在该模块的调试转储开关打开时写出。结论行（`ready`、`link info`、`not ready` 等）在失败与不适用路径上照样写出并带原因。

### 10.3 `Kind = 'errors'` 判据与 `probe-result` 附带错误行

- `Kind = 'errors'` 不写 `Pattern`；`From` 可为步骤输出、`<步骤>:klog` 或 `<步骤>-umd12`，支持 `After`、`Until` 与 `Repeat`。
- 运行器扫描来源中的程序 `ERR`/`ENV` 行及驱动日志 `E`/`W` 级带 `{obj=…}` 尾部的行；闭合的 `DUMP … begin` 到 `DUMP … end` 块与 `DUMP ` 开头行自动跳过，`SKIP` 行只记录不计错误。
- 判定次序：
  1. 来源无效判 `INVALID`。
  2. 出现 `ENV` 行判 `INVALID`，原文列出前 3 条拆好的字段。
  3. 未被 `Allow` 放过的 `ERR` 行数超过 `Max`（缺省 `0`，须为非负整数）判 `FAIL`，原文列出前 3 条拆好的 `case`、`obj`、`field`、`want->got`、`rc`（驱动日志为 `st`）。
  4. 其余判 `PASS`。
- `Allow` 用于放过故障注入一类的预期错误：写哈希表列表，每项须至少写一个匹配键（`Pattern` 正则，或精确字段 `Case`、`Obj`、`Field`、`Want`、`Got`、`Rc`，多项相与），并必写出处 `Source`（或 `Why`，非空单行、不少于 8 个字符）：

  ```powershell
  @{ Id = 'errs'; From = 'fault:klog'; Kind = 'errors'
     Allow = @( @{ Obj = 'mmu'; Field = 'page_fault'; Source = 'fault injection slice injects one MMU page fault' } ) }
  ```

  写成裸字符串、空列表、缺匹配键或缺出处时，判据运行器读入即报错。
- `Kind = 'probe-result'` 判 `FAIL` 时自动附带同源前 2 条结构化 `ERR` 行的拆好字段（来源不含 `ERR` 行时输出不变）。
- 步骤引用的程序或脚本在包内或开发板上不存在时（如输出含 `is not recognized`、`CommandNotFoundException`、`The system cannot find the file specified` 或无有效结果行的 `exit=64`），判定层自动将引用该步及其 `:klog`、`-umd12` 的所有判据（`info` 仍记 `INFO`）、`Extract` 与 `Capture` 判为 `INVALID`，并附结构化原因 `{obj=<程序> field=program want=present got=missing rc=<码>}`，不再误判为驱动 `FAIL`，也绝不允许 `absent` 判据借短/空日志放假 `PASS`（`-Run` 与 `-Replay` 同判）。

### 10.4 失败转储（`OnFailDump`）与调试重跑（`DebugRerun`）

切片正常运行仍保持轻量的缺省档；需要失败后自动补齐定位证据或开调试档重跑时，使用 `OnFailDump` 与 `DebugRerun` 两个可选切片键（不写这两个键的切片行为完全不变）：

- `OnFailDump`（第 1 版写顶层，第 2 版可写顶层作各片缺省或在切片内以 `$false`、`$true`、`'default'` 或步骤列表覆盖）：
  - `$true` 或 `'default'`：在切片判 `FAIL` 或 `INVALID` 后立即运行两步缺省转储：`snapshot`（`{pkg}\gpudiag.ps1 snapshot`，存 `dump-snapshot.txt`）与 `drvlogs`（调用 `board-agent.ps1 drvlogs` 按切片前打的标记增量取 `gpu`、`d3d12umd`、`d3d10umd` 及切片 `Paths` 涉及的 `hdmirx`/`hdmirxaud`/`usbc`/`idd` 日志，存 `dump-drvlogs.txt`）。
  - 自定义列表 `@( @{ Name = '<名>'; Exe; Args; Session; TimeoutSec; Env }, … )`：可写自定义 `run` 步骤或混写 `@{ Action = 'snapshot' }`、`@{ Action = 'drvlogs'; Streams = @(…) }`、`@{ Action = 'default' }`，每步产物落盘为 `dump-<名>.txt`。
- `DebugRerun`（第 1 版写顶层，第 2 版只写在切片里）：写 `'<步骤名>'` 或 `@{ Step = '<步骤名>'; Args = @(…); Env = @{…}; TimeoutSec = <正整数> }`（须指向本片内一个 `Action = 'run'` 步骤）。切片判 `FAIL` 或 `INVALID` 后，带调试参数（缺省 `-debug`）与详细日志环境变量（`PROBE_DEBUG=1`、`RK_D3D12_VERBOSE=1`、`RK_UMD_VERBOSE=1`）重跑该步一次，输出存为 `dump-debug-<实例名>.txt`（带 `KernelLog` 时另存 `dump-debug-<实例名>-klog.txt`），不覆盖原步骤证据。
- 约束与口径：
  1. 转储与调试重跑仅在切片运行并判为 `FAIL` 或 `INVALID` 后触发；`PASS`、`SKIP` 或因前提/包不符未运行的切片不触发，也不产生 `dump-*.txt`。
  2. 所有转储与调试重跑结果只记 `INFO` 行（`<前缀>.dump.<名>`），即使转储命令自身出错也只记 `INFO`，绝不改变切片原有判定，离线回放结果与未转储时完全一致。
  3. 转储与 `DebugRerun` 的用时均在切片时长预算（`Seconds`）结算之后单独计时，不计入 `seconds` 与 `OVER-BUDGET`，有产出时分别写进 `summary.json` 的 `dumps`、`dump_seconds` 与 `debug_rerun_seconds`。

### 10.5 电脑侧步骤（`host-run` / `host-agent`）与采集画面判读（`linkr-snap Judge`）

- **`Action = 'host-run'`（电脑侧单次工具）**：
  - 必填 `Program`（裸程序名，严禁路径、盘符与 `..`），**只允许运行 `tools/host/registry.psd1` 登记表内且路径落在 `tools/host/` 或 `tools/board/` 下的程序**。未登记或越界路径在执行期一律拒收（绝不执行），写 `HOST-REJECT` 与 `ENV` 行到 `<步骤>.txt` 并记 `INVALID <前缀>.<步骤>.host`；引用该步的判据一律受污染判 `INVALID`（绝不允许 `absent` 放假 `PASS`）。
  - 支持 `Args`（展开 `{run.token}`、`{evidence}`、`{run.evidence}`、`{root}`、`{fact:<名>}` 与前面步骤的 `{<变量>}`）、`Env`、`TimeoutSec`（到时强杀进程树并判 `INVALID`）、`Capture`、`SkipIf`、`Repeat`、`Finally`、`AfterMatch`。输出存为 `<步骤>.txt`，照常供判据引用。
- **`Action = 'host-agent'`（电脑侧后台代理）**：
  - 必填 `Op = 'start' | 'stop'`。`start` 必填 `Program`（登记表中须标 `Agent = $true`），可选 `Args`、`StopArgs`（覆盖登记表缺省还原参数）、`Env`、`ReadyPattern`、`ReadyTimeoutSec`、`TimeoutSec`；`stop` 必填 `Target` 指向同切片内前面一个未停的 `start` 步骤。每个 `start` 必须有配对 `stop`（读入即核对），不可用于 `Preflight`。
  - 无论切片正常结束、代理提前崩溃退出、前景步超时、运行器抛异常/中断还是整板失联，执行层在 `finally` 路径必然逆序执行 `StopArgs` 还原电脑侧设置、强杀整棵进程树并冲刷回收全部输出到 `<start>.txt`。
- **`Action = 'linkr-snap'` 的 `Judge` 与探针 `SCREEN` 行**：
  - `linkr-snap` 默认调用 Linkr 截屏（可通过环境变量 `GPUWIN_CAPTURE_CMD` 替换为任意 UVC 采集命令，占位 `{out}`）。可选写 `Judge = @{ Mode = 'signal'|'solid'|'regions'|'scene'|'card'|'match'; ... }`，执行层落盘 `STAT`/`ERR`/`ENV`/`JUDGE` 行到 `<步骤>.txt`（可配 `Capture` / `Kind = 'errors'`）并在失败时存裁图 `fail-*.png`；判定层输出 `<前缀>.<步骤>.judge`（`-Run` 与 `-Replay` 同判）。
  - 六种 `Judge.Mode` 与门槛出处（实现在 `tools/board/linkr-pix.py`）：
    1. `signal`：文件 `< 1000` 字节或图像无法解码判 `INVALID`（无信号时 Linkr 的截图只有几十字节，门槛见 `linkr-pix.py` 的 `SIGNAL_MIN_BYTES`），其余 `PASS`。
    2. `solid`：全屏或 `Rect` 内像素在期望 `Rgb`（未写时取主色）每通道 `±Tol`（缺省 `24`）内的占比 `>= MinShare`（缺省 `95%`，出处 `docs/display/hdmi/port0-mode-switch/testing.md:197`）。
    3. `regions`：每个区域的每通道中位数落在 `Rgb ± Tol`（缺省 `8`，出处 `docs/display/mpo/yuv-planes/testing.md:64`）；区域可由 `Regions` 或 `ScreenFrom` 给出。
    4. `scene`：按 `mesa/tests/capprobe/cap_judge.h` 判 `app`（深灰底 `(26,26,31) ±4` 块外占比 `>= 0.90` + 青绿块 `(0,204,179) ±6` 面积 `1152..3456`、外接框 `40..56`）或 `desktop`（非黑帧）。
    5. `card`：几何测试卡（`#404040` 背景 + 5 个 `64x64` 彩色标记，四角内缩 `32px`），质心误差 `<= PosTol`（缺省 `2px`）、颜色 `±Tol`（缺省 `4`）。
    6. `match`：与 `Ref` 板上同屏截图按 `32x18` 块均值算 `corr`/`mae`/`max_diff`，当前**只记 `INFO` 不阻断**，攒够基线再定门槛。
  - 探针 `SCREEN` 行：探针在画面稳定后输出 `SCREEN target=<n> rect=x0,y0,x1,y1 rgb=r,g,b tol=<n|n(basis)> [basis="..."] [name=...] [src=WxH]`；`Judge` 写 `ScreenFrom = '<探针步骤名>'` 时自动读取目标号、区域、期望颜色、容差与源分辨率（按源/采集分辨率比例自动缩放坐标）。
  - 事实 `capture.target` 联动：当 `Judge.Target`（或 `ScreenFrom` 的 `SCREEN target=<n>`）已知且与开批事实 `capture.target` 不一致时（含 `capture.target = 'none'`），判读项判 `SKIP` 并写出两者取值，不误判 `FAIL`。

## 11. 写完之后的检查

按切片逐项核对：

- 缺省状态：没有 `Switches`、没有 `reboot`/`restart-gpu`/`disable-enable` 步骤；有开关或重启时，`Why` 写明属诊断、故障注入、调试、被测对象或平台约束的哪一种。
- 期望值：没有写死的显示器、端口、分辨率、刷新率与信号源；推期望值的读数来自 `Capture`、`WaitFor`、`Needs` 或程序输出。
- 门槛：`Min`、`Max`、`Equals`、`MaxMs`、`WithinMs`、`Seconds` 都有出处（缺 `Source` 的由判据运行器读入时拦下，见第 5 节）。
- 前提：需要有人在场、依赖常设值、依赖包的部分或档位时，前提写进了 `Preflight` 或 `Needs`。
- 在场：`Attended` 写了在场的人做什么；有 `window` 步骤时写了 `Attended`；`Prompt` 写明可做的操作，次数与时刻不限。
- 时长：`Seconds` 按实测值写；超过 60 时写了 `Why`；不写无 `Why` 的 `sleep`；不写入整套回归、HLK、全量 CTS 等长时间测试。同一批里另有切片运行同一个程序、同样的参数时，两边的那一步写了同一个 `Share`。要整板重启、重启之后的读数不怕别的切片的步骤排在中间时，写了 `RebootShare`。可按读数跳过的步骤写了 `SkipIf`；按次数重复的步骤写了 `Repeat = @{ Count; Why }` 且给出次数出处。
- 结果行与错误行：程序末行是 `RESULT pass=<N> fail=<M> [skip=<K>] [exit=<E>]` 时用 `probe-result`；`match` 的 `^RESULT` 正则与程序源码格式串一致；写了 `Kind = 'errors'` 且带 `Allow` 时，每项都写明了出处 `Source`（或 `Why`）。
- 占位：没有 `CRITERIA-PENDING`；判据没有写完的切片不运行。
- 取证：只为失败后运行的调试/取证切片写了 `OnlyIfFail`。
