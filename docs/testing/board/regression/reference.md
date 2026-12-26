# 判据运行器参考

本文件写各模块常设上板判据运行器 `tools/ci/board-run.ps1` 的判据文件格式、分组规则、运行步骤与 `summary.json` 结构。判据文件每个键的完整定义写在 `tools/ci/lib/board-checks.ps1` 文件头，本文件只写结论与用法。完整回归 `run-stage2-t4b.ps1` 见 [README.md](README.md)，单独运行命令与前提见[开发板测试 › 单独运行判据](../README.md#单独运行判据)。

- 文档号：`TST-BRD-REG`。
- 读者：编写模块判据与直接运行开发板判据的开发者。

## 判据文件

每个模块至多一份判据文件 `docs/<大模块>/<中模块>/[<小模块>/]board-checks.psd1`，由 `Import-PowerShellDataFile` 读入，只有数据，不执行代码。一个模块出现两份时，运行器以退出码 3 停止并写出两份的路径。

### 两个版本与切片

| 项 | 第 1 版（`Schema = 1`） | 第 2 版（`Schema = 2`） |
|---|---|---|
| 步骤与判据写在哪 | 顶层 | `Slices` 列表的每一项；顶层只写各切片共用的缺省（`Module`、`Title`、`Minutes`、`Visible`、`Attended`、`Screen`、`Paths`、`Needs`） |
| 切片 | 整份文件是一个切片，名字固定为 `all` | 每一项一个切片，`Name` 由小写字母、数字与 `-` 组成、以字母开头，模块内不重复 |
| 切片号 | `<文档号>:all` | `<文档号>:<切片名>` |
| 结果行的编号 | `<文档号>.<判据号>` | `<文档号>:<切片名>.<判据号>` |
| 证据放在 | `<证据目录>\<文档号>\` | `<证据目录>\<文档号>\<切片名>\` |

- 第 2 版的切片不写 `Minutes`、`Visible`、`Attended`、`Screen` 时取模块的值；切片的 `Needs` 与模块的 `Needs` 合在一起核对；`Paths` 取模块的。`Paths` 不写时取同目录 `README.md`"代码位置"表第一列反引号里的路径。
- 第 2 版的顶层写了 `Switches`、`Steps`、`Extract`、`SkipWhen`、`Checks`、`Parts`，或 `Slices` 为空时，读入失败，运行器以退出码 3 停止，原因写出文件与键。`Parts` 只写在切片里：写在顶层会被忽略，作者会以为各切片都带上了那些部分。`Package` 与 `Attended`、`Screen` 一样可以写在顶层，是各切片的缺省。

### 画面档与所需条件

- `Visible` 取 `none`、`static`、`slow`、`fast`。`fast` 的切片缺省不运行，结果行为 `SKIP`；给 `-AllowFast` 才运行，只用于预约的场次。
- `Needs` 的每一项是一个事实名（如 `display.paths`、`probe.arches`、`package.version`）加 `Min` 或 `Equals`。事实是列表时 `Min` 比的是项数。
  - 事实没有探测到时，该切片判 `INVALID`。
  - 事实不满足时，该切片判 `SKIP`，原文写明所需条件与探测到的值。
  - 所需条件不满足的切片不碰开发板，只出这一行判定。

### 是否要人在场与画面内容

两个键都可写在第 1 版的顶层、第 2 版的顶层与切片里；写在顶层时是各切片的缺省。两个都是不超过 200 字符的非空字符串，写成别的类型、空串或超出长度时读入即报错，原文写出文件、切片与键。

| 键 | 内容 | 何时必写 |
|---|---|---|
| `Screen` | 屏幕上画的是什么，一句英文 | 切片的有效 `Visible` 为 `static` 或 `slow` 时必写；`none` 时不许写（不出画面却说画了什么，数据与事实不符）；`fast` 时可有可无 |
| `Attended` | 要操作者在场做的那件事（插拔线缆、看屏、断电重启），一句英文 | 需要一个动作时写；不需要时不写。有这个键的切片需操作者在开发板旁配合运行，运行开始前先核对 `Preflight` |

- 「有效」指切片自己写的值，没写时取模块的：`Visible` 与 `Screen` 都按这个次序取，所以顶层写了 `Visible = 'static'` 与 `Screen`、某个切片写 `Visible = 'none'` 时，那个切片读到的是「不出画面却有画面内容」，读入即报错。

### 包的部分与档位

切片声明它要多大的驱动包；板上实装包与它不符时切片不运行，判 `INVALID`。两个键都不写时行为与以前相同（`base` 档、不要求部分）。

| 键 | 写在哪 | 内容 |
|---|---|---|
| `Parts` | 第 1 版的顶层、第 2 版的切片里 | 包里要有的部分，`@('<部分名>', …)`。部分名只认 `tools/build.ps1` 的 `$ProfileParts`：`opencl`、`linux`、`mcdm`。读入时从那份脚本的语法树取出这张表，判据文件不另写一份；写错、写成空表或不是列表时读入报错并写出可用的名字 |
| `Package` | 第 1 版与第 2 版的顶层、第 2 版的切片里 | 要哪一种驱动包：档位表 `tools/build.ps1` 的 `$PackageVariants` 的名字（`base`、`wddm32`），或 `any` 表示两种包上都能运行。不写时为 `base`。写错时读入报错并写出可用的名字 |

- 板上带了哪些部分取事实 `package.parts`：`tools/board/board-agent.ps1` 的 `probe` 读板上实装包目录里 `build-info.txt` 的 `profile` 一行，报出 `parts` 之后、`;` 之前的列表。这一行与包里实际带的内容出自 `tools/build.ps1` 同一次 `Get-ProfileParts` 的结果，随包走、板上就有；`none` 为空表，读不到这一行或这个文件时为 `unknown`。不用 `total.inputs`（电脑上打包工作树的构建状态，下一次出包就被覆盖）与 INF（只体现 `opencl`）判断。
- 板上装的是哪一档取事实 `package.version` 的第一段，对档位表的 `DdiLevel`（`30` 为 `base`、`32` 为 `wddm32`）；对不上任何一档时为 `unknown`。版本号第一段等于接口级别是 `tools/build.ps1` 出包时就核对的规则，所以不另加板上事实。
- 判定在运行任何步骤之前，各出一行，切片判 `INVALID`、`skipped` 为真；不判 `FAIL`，也不出 `SKIP` 行（缺部分、档位不对是出包或排批错了，测不到不等于驱动坏，也不能像 `SKIP` 那样被当作「本来就不适用」而放过）。档位先核对，档位不符时不再出 `.parts` 一行：
  - `INVALID <前缀>.parts: package <版本> lacks part(s) <缺的部分> (build-info.txt profile line: parts <原值>)`
  - `INVALID <前缀>.package: needs the <档位> package (version <级别>.0.*), the board runs <版本> (<档位或 unknown>)`
- 回放时版本取事实 `package.version`，没有时取 `-PackageVersion`；两处都没有时判不出档位，不做这一项核对。要部分的切片仍按事实 `package.parts`（没有这一项时为 `unknown`）判 `INVALID`。
- 切片目录（`-List -Json`）的 `parts`、`package` 两项就是解析后的这两个值，`programs` 一项是切片运行的程序与各自的架构，`uploads` 一项是切片传的数据文件。

### 步骤的动作

步骤缺省是程序步骤（`Action = 'run'`，写 `Exe`、`Args`、`Session`、`PerArch` 等）。其余动作只写 `Name` 与下表的键。动作的输出写 `<步骤>.txt`，内核日志写 `<步骤>-klog.txt`，判据照常以 `'<步骤>'` 与 `'<步骤>:klog'` 引用。

| 动作 | 做什么 | 结果行 | 缺省取内核日志 |
|---|---|---|---|
| `restart-gpu` | 重启 GPU 设备，并核对固件重新启动（与开关的重启同一判法） | `<前缀>.<步骤>.restart` | 是 |
| `disable-enable` | `pnputil` 先停用再启用 `InstanceId`（缺省 GPU 设备 `ACPI\RKCP3005\0`），等它回到问题码 0、状态 OK，`TimeoutSec` 缺省 60。板上代理没有回答（回答里没有 `DEVICE` 一行）时判 `INVALID`、不留证据文件 | `<前缀>.<步骤>.device` | 是 |
| `pnp-check` | 读 `InstanceId`（缺省 GPU 设备）的问题码、状态与驱动版本。`Status` 缺省 `OK`（同时要求问题码 0），写别的状态时核对设备停在该状态。板上代理没有回答（回答里没有 `DEVICE` 一行，例如 ssh 一字未出）时判 `INVALID`、不留证据文件，不按空的设备状态判 `FAIL` | `<前缀>.<步骤>.device` | 否 |
| `reboot` | 整板重启，经 `tools/board/reboot-wait.sh` 等本次开机且会话 1 已登录；重启命令没有确认发出（退出码 4）或回不来时整次运行停止，写一行 `INVALID run.setup` | `<前缀>.<步骤>.reboot` | 是 |
| `verifier-oneboot` | 对 `Driver`（缺省 `rk3588gpu.sys`）打开 Driver Verifier 标准项、只对下一次开机生效，整板重启，再以 `verifier /query` 核对该驱动在受验证列表里。切片结束时（含异常退出）运行器 `verifier /reset` 并再重启一次 | `<前缀>.<步骤>.verifier`；复位一行 `<前缀>.verifier.undo` | 是 |
| `linkr-snap` | 电脑上用 Linkr 采集卡截一张 HDMI 画面，存为 `<步骤>.jpg` | `<前缀>.<步骤>.snap`，INFO（只记录） | 否 |

- `<前缀>` 是第 1 版的 `<文档号>` 或第 2 版的 `<文档号>:<切片名>`。程序步骤的结果行是 `<前缀>.<步骤>.run` 与 `.upload`。
- `KernelLog = $true|$false` 可改上表的缺省。
- 内核日志窗口（`KernelLog = $true` 的步骤，判据里 `From` 写 `<步骤>:klog`）从这一步之前的日志长度起、到这一步结束时为止。驱动按块落盘：环里没落盘的内容到 128 KB 才唤醒落盘线程，另加每秒一次的定时落盘（`driver/log.c` 文件头），所以板上在步骤进程退出后到收尾读这一段增量之间留一个收敛窗（`run-step` 的 `-KlogSettleMs`，缺省 1300 毫秒，0 关闭），末尾的行不会漏。窗口内每 200 毫秒排一次水：见到过新内容之后再连续一个窗口（200 毫秒）没有新内容就收尾，末尾的行在一个窗口内落盘时只等约两个窗口；一次新内容都没见到时等满窗口（文件里没有新字节说明不了环里没有没落盘的行）。等到的行走与运行中相同的筛法（`-KeepHex` 的 D 级行筛选与开机边界判定）。
- 任何步骤都可以写 `AfterMatch = @{ Stream = 'klog'; Pattern = '<正则>'; TimeoutSec = 30 }`：运行该步之前等内核日志出现匹配的行。读日志的起点是上一步开始时的位置；第一步从开关的 GPU 设备重启之前读起，没有重启时从该步之前读起。只看当前这次开机的行。等到时结果行 `<前缀>.<步骤>.after` 为 PASS；等不到为 FAIL，该步不运行。

### 按架构展开的步骤

`PerArch = $true` 的步骤按板上备有的探针架构（事实 `probe.arches`：包根有 `d3d12probe.exe` 记 `arm64`，每个 `probe-<架构>` 子目录记一个架构）各运行一次，实例名是 `<步骤名>-<架构>`。

- 步骤可以写 `Arches = @('arm64'|'x64'|'x86', …)` 收窄范围：实际展开的架构是它与 `probe.arches` 的交集。写成空表、写了这三个之外的名字，或写在不是 `PerArch` 的步骤上时读入即报错，原文写出文件、切片、步骤与键。
- 引用这一步的判据（`From` 里写 `<步骤名>-{arch}`，含 `:klog`）与按架构取的 `Extract`、`{#名字}` 计数只取这个交集：板上没有的架构不判 `INVALID`，也不出判据行。
- 交集为空时这一步不运行，这一步与依赖它的每条判据各出一行 `SKIP`，原文 `step <步骤名> runs on <Arches>, the package has probe architectures <事实 probe.arches>`；判据那一行的编号里的 `{arch}` 写成 `none`，切片按「没有在开发板上判过」判 `INVALID`、`skipped` 为真。
- 用处：程序只编了某几个架构时（例如 `clinterop` 没有 x86 版）写出能跑的架构；包里有 `probe-x86` 时就不会展开到跑不起来的架构上。
### 判据种类

`Kind` 取 `match`、`absent`、`info`、`klog-clean`、`probe-result`。来源文件不存在、为空，或内核日志的首行不是取日志工具写的头时，来源无效：`match`、`absent` 与 `probe-result` 判 `INVALID`，`absent` 在无效的来源上不判 PASS。

大小写：`absent` 区分大小写，`match` 与 `info` 不分。`absent` 命中一行即判 FAIL，不分大小写时驱动里一句正常的小写说明会被当成大写的结论：开发板实测的一行 `cfg_done pending … (a commit not latched yet): … latched, the read sees the state at return` 曾被 `.*NOT latched` 认成未锁存。`absent` 的 `Pattern` 照驱动或程序写出的原样大小写写，确实不分大小写时在模式里写 `(?i)`。

`probe-result` 不写 `Pattern`，来源必须是程序输出：

1. 取最后一行以 `RESULT` 开头的行。没有时判 FAIL。
2. 这一行要写成 `RESULT pass=<N> fail=<M> skip=<K>`，其后可带 `exit=<E>` 与说明字段（契约见 `mesa/tests/common/probe_result.h`）。不是这个写法时判 FAIL。
3. `fail` 为 0；带 `exit` 时 `exit` 为 0；`pass` 不少于 1。写 `AllowZeroPass = $true` 时 `pass` 可以为 0，用于只记录读数、或没有目标硬件时整体跳过的探针。`AllowZeroPass` 只能写 `$true` 或 `$false`，写成 `'false'`、`'no'`、`0` 这类值时读入判据文件即报错，原文写出取值与类型。
4. `exit` 只认十进制整数（`probe_result.h` 以 `%d` 写出）：写成 `exit=0xC0000005`、`exit=1abc` 时判 FAIL。计数超出 64 位整数时同样判 FAIL，不让整次运行停止。
5. 进程退出码：运行器的步骤脚本在程序结束后写一行 `exit=<进程退出码>`。这一行在最后一行 `RESULT` 之后、不为 0 时，按这一行 `RESULT` 自报的 `exit` 核对，判 FAIL 时原文写出两者的取值（负的退出码另写十六进制，例如 `-1073741819 (0xC0000005)`）：探针写完 `RESULT` 之后在清理阶段崩溃或出错，`RESULT` 行不能作数。
   - 自报的 `exit` 为 0 或不写 `exit`：判 FAIL。
   - 自报的 `exit` 不为 0：与进程退出码相同时不核对；不同时判 FAIL，例如自报 `exit=1`、进程以 `-1073741819` 退出。按十进制整数的数值比较，`exit=0xC0000005` 与 `-1073741819` 不算相同。
   - 自报的 `exit` 只认紧跟计数的 `exit` 字段。其后的说明字段与引号内的文字不算：`RESULT pass=3 fail=0 skip=0 reason="child exit=0"` 按不写 `exit` 核对。
   - 合乎第 2 条写法的行，`exit` 须紧跟在 `skip=<K>` 之后、中间只隔一个空格，才按字段取值；否则按不写 `exit` 核对。例如 `RESULT pass=28 fail=0 skip=0 partial=1 exit=1` 与 `skip=0` 之后隔两个空格再写 `exit=1` 的行，在进程退出码为 1 时判 FAIL。不带 `skip` 的行不合第 2 条，按下文 `match` 一段的取法，`RESULT pass=28 fail=0 partial=1 exit=1` 取到 `exit=1`。
   - `RESULT` 之后没有 `exit=<十进制整数>` 一行时（旧版运行器的证据、没有运行完的步骤）不核对。
6. 不符时判 FAIL，原文写明哪个字段、取值多少与这一行的原文。

`match` 判据命中的行里有以 `RESULT` 开头的行时，判据成立之后同样按第 5 条核对，不符时判 FAIL，原文写出命中的行数、两者的取值与最后一行 `RESULT`。核对的总是输出里最后一行 `RESULT`，不论 `Pattern` 命中的是哪一行；运行器不分析 `Pattern` 看不看 `exit`。最后一行 `RESULT` 自报的 `exit` 不为 0、且与进程退出码相同时不核对：`Pattern` 不看 `exit` 的判据（例如只要求 `pass` 不为 0、`fail=0`）对 `RESULT pass=28 fail=0 partial=1 exit=1`、进程退出码 1 的输出照旧判 PASS；进程以另一个码退出时判 FAIL。`match` 核对的 `RESULT` 行可以不合 `probe-result` 的写法（例如没有 `skip`），这时跳过开头不带等号的词（如 `summary`）与 `<名>=<十进制数>` 的计数字段，紧接其后的 `exit=<值>` 才是自报的 `exit`。

## board-run.ps1 的用法

在电脑上用 pwsh 7 运行。只有 `-Run` 连开发板。

| 命令 | 作用 |
|---|---|
| `pwsh -NoProfile -File tools\ci\board-run.ps1 -List` | 列出全部判据文件的计划 |
| `… -List -Changed <路径,…>` | 只列改动命中的模块 |
| `… -List -Plan <batch-plan.json>` | 按计划文件列出切片与分组 |
| `… -List -Json` | 打印一行 JSON 的切片目录 |
| `… -Replay <证据目录> [-Module <项,…>]` | 不运行任何程序，对已有的证据重新判定 |
| `… -Replay <证据目录> … -SummaryOut <文件>` | 同上，并把判定写成一份 `summary.json` |
| `… -Run -ProbeOnly` | 只读探测，打印事实表 |
| `… -Run -Plan <batch-plan.json> [-PackageDir <驱动包目录>]` | 按计划文件在开发板上运行 |
| `… -Run -Module <项,…> [-PackageDir <驱动包目录>]` | 按模块或切片在开发板上运行 |
| `… -Run … [-GpuWinCommit <40 位>] [-MesaCommit <40 位>]` | 只换探针、不装包的一批：两个头直接写进 `summary.json` 的 `commits`，不与 `-PackageDir` 同给 |

`-List`、`-Replay`、`-Run` 三者都不给时写一行说明，退出码 3。

### 选取

按下列次序取第一种给出的方式：

1. `-Plan <batch-plan.json>`：按计划里 `slices` 的 `module`、`slice` 选。运行器核对 `schema` 为 1、`changed_files` 是列表（可为空）、`slices` 是列表且每项的 `module`、`slice` 合法；同一切片列两次、切片不存在都以退出码 3 停止。不存在时原文写出该模块现有的切片。
2. `-Module <项,…>`：项写 `<文档号>`（该模块的全部切片）或 `<文档号>:<切片名>`。
3. `-Changed <路径,…>`：改动命中的模块的全部切片。
4. 只给 `-Map`（回放用）：对应表的 `Modules` 里有的模块与切片。
5. 都不给：全部判据文件的全部切片。

### -List 与 -List -Json

- `-List` 每个切片打一行 `PLAN <切片号> (<分钟> min, visible <档>) <- <理由>`，其下列出所需条件、开关、步骤（动作与 `AfterMatch`）与判据条数。开关一行写成 `switch <Parameters|ClassKey>\<名> = <值> (restart: <重启方式>)`，不写 `Scope` 时为 `Parameters`、不写 `Restart` 时为 `none`，与 `-List -Json` 的开关串相同；开关相同的几个切片之后另有一行 `GROUP <n> slice(s) share the switches <开关串>: …`。列出的次序就是 `-Run` 的次序。末行 `BOARD-RUN: PLAN (<n> module(s)[, <n> slice(s)], about <n> min)`，退出码 0。
- `-List -Json` 只打印一行 UTF-8 的 JSON：`{"schema": 1, "slices": [ … ]}`，按选取的次序、不分组。每个切片一项：

| 字段 | 内容 |
|---|---|
| `module`、`slice`、`key` | 文档号、切片名、`<文档号>:<切片名>` |
| `schema` | 判据文件的版本 |
| `file` | 判据文件的仓库相对路径，`/` 分隔 |
| `title`、`minutes`、`visible` | 标题、预计分钟数、画面档 |
| `attended`、`screen` | 要操作者做的那件事、屏幕上画的是什么；没有时为空串（见「是否要人在场与画面内容」） |
| `probe_source` | 切片的程序从哪里来：`package`（有程序取自 `{pkg}`，探针随包走）、`upload`（程序步骤全部经 `Upload` 传到 `{stage}` 再运行）、`none`（没有运行程序的步骤）。两者都有时为 `package` |
| `parts` | 切片要的包部分（`Parts`），没有时为空表 |
| `package` | 切片要的档位：`base`、`wddm32` 或 `any`（`Package`，不写时为 `base`） |
| `programs` | 切片运行的程序，每项 `step`（步骤名）、`name`（`Upload` 或 `Exe` 的末段去掉 `.exe`）、`source`（`upload`：经 `Upload` 从电脑传上来；`package`：取自板上包里的探针目录）、`per_arch`、`arches`（`PerArch` 的步骤是 `Arches` 或三个架构，不是 `PerArch` 时只有 `arm64`）。`Exe` 里没有 `{stage}`、`{probe}`、`{pkg}` 的是系统程序（例如 `powershell.exe`），不列；`Upload` 传数据文件的步骤也不列（见 `uploads`） |
| `uploads` | 切片经 `Upload` 传的数据文件，每项 `step`、`path`（`Upload` 原样，分隔符换成 `/`，相对电脑上的探针产物目录 `mesa\tests\out`）、`make`（判据写的 `Make`）。`Upload` 的末段不以 `.exe` 结尾的是数据文件：码流包、片源包一类，由电脑上的脚本事先生成，不经出包编出，不是程序 |
| `commands` | 切片要在板上运行的命令，每个 `run` 步骤（不写 `Action` 的步骤即 `run`）一条：`Exe` 与 `Args` 以空格相接，占位符（`{probe}`、`{stage}` 等）原样不展开；`Preflight` 与模块 `ModulePreflight` 的 `run` 步骤一并算上。没有 `run` 步骤时为空表 |
| `disturb` | 对开发板的扰动：有整板重启的开关或 `reboot`、`verifier-oneboot` 动作时为 `reboot`；否则有重启 GPU 设备的开关或 `restart-gpu`、`disable-enable` 动作时为 `gpu-device`；否则有开关时为 `switch`；都没有时为 `none` |
| `switches` | 开关串：每个开关写成 `<Parameters\|ClassKey>\<名>=<值>/<重启方式>`，按字符序排列，以 `;` 相接；没有开关时为空串 |
| `actions` | 步骤用到的动作，按出现次序去重，程序步骤记 `run` |
| `needs` | 所需条件的事实名 |
| `paths` | 该模块的源码路径（`Paths` 或 README"代码位置"表） |

### 输出行与退出码

| 行 | 含义 |
|---|---|
| `PLAN <切片号> (<分钟> min, visible <档>) <- <理由>` | 选中的切片；理由是 `plan`、`requested`、`all` 或改动命中的说明 |
| `GROUP <n> slice(s) share the switches <开关串>: …` | 开关相同、连续运行的一组（`-List` 与 `-Run`） |
| `<PASS\|FAIL\|SKIP\|INVALID\|INFO> <编号>: <原文>` | 判定行与执行行 |
| `PREFLIGHT: <哪几片没跑或整批停下、缺什么、补齐后重跑>` | 前提不过时给操作者看的一行（`-Run` 与 `-Replay`），见「次序」第 2 步 |
| `evidence: <目录>` | 只在 `-Run` 时，紧挨末行之前 |
| `BOARD-RUN: <PASS\|FAIL\|INVALID> (pass=N fail=N skip=N invalid=N)` | 末行 |

| 退出码 | 含义 |
|---|---|
| 0 | 全部通过，或没有选中切片 |
| 1 | 有 FAIL |
| 2 | 没有 FAIL 而有 INVALID |
| 3 | 参数、判据文件或计划文件有错；或 `-Run` 时运行器自身出错（`run.error`） |
| 4 | `-Run` 被 Ctrl+C 一类中断（`run.interrupted`） |

### 回放

`-Replay <证据目录>` 读证据目录里的文件，按判据文件判定，与 `-Run` 走同一条判定路径。事实取 `<证据目录>\facts.json`，或用 `-Facts` 另给。证据目录不是运行器写的布局时用 `-Map` 给一份对应表；加 `-Compare` 时另与旧上板脚本写的 `summary.txt` 逐项比对，每对一行 `SAME`、`DIFF` 或 `MISSING`，末行 `BOARD-COMPARE: same=N diff=N missing=N`，有 `DIFF` 或 `MISSING` 时退出码 1。对应表的写法见 `board-run.ps1` 的文件头。

证据目录里有 `preflight\<文档号>[\<切片名>]\` 时按其中的文件重判前提，拦法与 `-Run` 相同，被拦下的切片自己的判据不判；没有这个目录时不判前提。

切片要的包档位与部分同样按事实 `package.version`、`package.parts` 核对（缺部分、档位不符时判 `INVALID`，`skipped` 为真）；版本取事实，没有时取 `-PackageVersion`，两处都没有时判不出档位，这一项核对不做。

加 `-SummaryOut <文件>` 时，把判定照 `-Run` 的格式写成一份 `summary.json`，另加两个键：`runner` 为 `board-run-replay`，`replay_of` 为被回放的证据目录。`pkg` 取 `-PackageVersion`，没有时取事实 `package.version`，再没有时为 `unknown`；`evidence` 是 `-SummaryOut` 所在的目录；`run` 为空列表、`components` 为空表；每个选中切片的 `seconds` 为 0，FAIL 的切片照 `-Run` 写 `excerpt`。不给 `-SummaryOut` 时行为不变。运行器不在被回放的证据目录里写任何文件，所以开发板取回的证据目录可以只读地重判。

## 在开发板上运行（-Run）

### 次序

1. 把 `tools/board/board-agent.ps1` 传到板上的工作目录 `C:\rock5t\tmp\board-run\`，做前置探测：板上的包与包目录、包里带的各部分（`build-info.txt` 的 `profile` 一行）、内核日志可读、控制台会话、显示拓扑、探针架构。板上的包按装包脚本写的实装状态 `C:\rock5t\gpu\installed-state.json` 认：最近一次装包已完成（`run.state` 为 `ok`）、且记下的 GPU 内核驱动版本（`components.kmd.installed_version`）与 Mali 显示适配器正在运行的驱动版本相同时，取这次装包的包版本与包目录（`run.package`、`run.dir`）。内核驱动内容没变的包，装包时保留旧的内核驱动，适配器的驱动版本仍是上一个包的版本，所以不以它认包。实装状态缺失、读不出、装包没完成或记录与适配器不符时，退回以适配器的驱动版本认包，包目录取 `C:\rock5t\drivers\rk3588gpu\<该版本>`，并写出退回的原因。结果行 `run.probe` 写明包是从哪里认出的；显示拓扑读不出时另有一行 `INFO run.display`。读了显示拓扑时核主显示器：扩展而主显示器不是 Linkr（开发板的标准拓扑是扩展，主显示器是 Linkr，位置 (0,0)）时记一行 `INFO run.display.primary`，写明读数；Linkr 在目标 1、两条路径时，在保存拓扑之前交一次 `display-topo.ps1 -Mode extend -Targets 0,1` 放回标准并重查（只切换这一次，不重试），原先那次查询存为 `probe\topo-query-before.txt`；环境变量 `GPUWIN_PRIMARY_FIX=0` 时只记不放。事实写进 `facts.json`。
2. 前提（`Preflight`）：本批各切片的前提合在一起先跑（模块顶层的一次、每个切片自己的一次），一次列出全部不满足项，步骤与证据放在 `<证据目录>\preflight\<文档号>[\<切片名>]\`。不是 `PASS` 或 `INFO` 的一条只拦下它护着的切片：切片的前提护着那一片，模块顶层的护着本批里该模块的各片。被拦下的切片各记一行 `INVALID <前缀>.preflight`，原因写 `前提不满足：<判定项> <原文>`，不运行任何步骤；其余切片照常运行。另打印一行 `PREFLIGHT: <n> of <m> slice(s) not run on unmet premise(s): …; the other <m-n> slice(s) run; …`。本批全部切片都被拦下时整批停下，那一行写 `PREFLIGHT: the batch stopped on unmet premise(s): …`，不运行任何切片，也不做收尾。在场批次（有切片写了 `Attended`）任何一条不过即整批停下，每个切片的原因列全部不满足项：操作者在场，补齐前提后整批重跑。
3. 切片要的档位与部分与板上的包不符时只出一行 `INVALID`（`.package` 或 `.parts`，见「包的部分与档位」）；所需条件不满足的切片只出判定行。这两种切片都不碰开发板。
4. 其余切片按开关分组运行（见下文"分组"）。每组改开关、需要时重启，依次运行各切片的步骤与动作，取回证据，随即判定；组末还原开关并读回。
5. 收尾：`run.events` 核对运行开始以来没有 41、1001、6008 号系统事件；`run.device` 核对 GPU 设备问题码为 0。
6. 写 `summary.txt` 与 `summary.json`。

- `-PackageDir <驱动包目录>` 从 `build-info.txt` 的 `version` 行取期望的包版本，`component <名> <内容标识> <说明>` 行照抄进 `summary.json` 的 `components`。`-PackageVersion` 直接给期望的版本。板上的包（认法见上文第 1 步）不是期望的版本时整次 INVALID，原文写出板上的包、期望的版本与认包的来源：`the board runs package <板上的包>, expected <期望的版本> (<来源>)`。来源是 `the last install in installed-state.json; the GPU runs driver <适配器的驱动版本>`，或 `taken from the GPU driver version: <退回的原因>`。
- `-Evidence` 给证据目录，缺省是主工作树的 `logs\board\<yyyyMMdd-HHmm>-board-run\`。
- `-ProbeRoot` 是步骤 `Upload` 所相对的电脑目录。不给时：`-PackageDir` 形如 `<工作树>\out\<时间>`、且那棵工作树有 `mesa\tests\out` 时取它（传上去的程序与驱动包出自同一棵打包工作树）；否则取 `-Root` 下的 `mesa\tests\out`。从主工作树取时传上去的是那里早已过时的程序，开发板上会判出假 `FAIL`。不由出包生成的上传件（`tools\board\` 下的脚本在电脑上生成的码流包、片源包，例如 `vconf\vp9-resize.zip`、`vidapps\av1web.zip`）要放在同一个目录里。运行器在切片开跑之前逐个核对切片的数据文件（切片目录的 `uploads`），有不在的就整片不运行（不改开关、不重启 GPU 设备、不传文件），只出一行 `INVALID <前缀>.upload: missing prerequisite, the slice did not run: the data file(s) to upload are not on this computer: <完整路径> (step <步骤>; make it with: <Make>)`，切片判 `INVALID`、`skipped` 为真；同批其余切片照常运行。按步骤传的程序（`.exe`）不在时仍是那一步判 `INVALID <前缀>.<步骤>.upload`。
- `-BoardHost` 优先使用命令行参数，否则读环境变量 `RK3588GPU_BOARD_HOST`（旧名 `RK3588GPU_BOARD` 仍认）；都没有时在建证据目录、取板锁之前写一行 `board-run: no board host …`，退出码 3。给了 `-Backend` 时不连开发板，不要地址。整板重启落进 Armbian 时经环境变量 `RK3588GPU_BOARD_LINUX_HOST` 给出的主机切回 Windows，不设时不探测 Armbian（见[开发板测试 › 开发板地址](../README.md#开发板地址)）。`-Backend <脚本>` 给一份定义 `New-BoardBackend` 的脚本代替 ssh，离线验证用 `tools\ci\test\fake-board.ps1`。
- 整板重启经 `tools\board\reboot-wait.sh`，用 Git for Windows 的 `bash.exe` 运行：环境变量 `GPUWIN_BASH` 给出时用它，文件不在时报错；否则从 `git --exec-path` 给出的目录逐级上溯三级，取第一个有 `bin\bash.exe`（或 `usr\bin\bash.exe`）的目录。不退回 `PATH` 里的 `bash`：从 Git Bash 启动时它常是 WSL 的入口，不认盘符写法的路径。找不到时写一行 `INVALID run.setup`，原因写明搜索过的目录，这次运行不连开发板。

### 整次停止

下列情况无法取证，写一行 `INVALID run.<项>` 并停止：开发板连不上、包目录不在板上、板上包的版本不是期望的版本、内核日志读不出、找不到运行 `reboot-wait.sh` 的 Git Bash、重启命令没有确认发出、整板重启之后回不到 Windows。运行器或后端自身出错时写一行 `INVALID run.error`，原文写出出错的脚本与位置，退出码 3。

被 Ctrl+C 一类中断时（PowerShell 抛出 `PipelineStoppedException`，它不进任何 `catch`），运行器同样写出 `summary.txt`、`summary.json` 与末行，另写一行 `INVALID run.interrupted`，原文写明中断时运行到哪一组。没有 FAIL 的切片因此判 INVALID（见"切片的判定"第 3 条），没有跑完的切片不会判 PASS。退出码 4。

三种停止都照常写 `summary.json`，并先还原已改的开关、复位 Driver Verifier、补做上一组省去的 GPU 设备重启（见"分组"）。还原读回的值不对、或开发板已回不来时，`<前缀>.restore.<名>` 判 INVALID，原文写明要手工还原的项与原值。整板重启之后回不来时，此后的还原、复位与重启不再发命令，结果行直接写出要手工还原的项与要手工重启的设备。

### 分组

开关相同（各项的 `Scope`、`Name`、`Value`、`Restart` 全部相同，不计次序）的切片归为一组连续运行。

- 开关的 `Value` 是 -2147483648 到 4294967295 的整数：`REG_DWORD` 为 32 位，负数取其补码（`-1` 即 `0xffffffff`）。超出这个范围时读入判据文件即报错，运行器以退出码 3 停止：超出的值无法用 32 位表示，运行器转换时出错，或者写入后的值与判据不同、切片在另一个值下运行。
- 组首逐个读开关的原值，读出后改写，再核对读回的值：按 `REG_DWORD` 的 32 位无符号值与判据的 `Value` 比较（负数取其补码）。板上读出的 `REG_DWORD` 不小于 `0x80000000` 时同样按无符号值写出；该值不是 `REG_DWORD` 时读回写成 `RVAL type <类型>`，视为原值读不出。某个原值读不出、或读回的值与判据不符（写入没有生效）时不再改其余开关，结果行 `<前缀>.switch.<名>` 判 INVALID，原文写明开关名、期望值与读回值；该组的切片不运行，已改的开关在组末还原。有 `Restart = 'gpu-device'` 的开关时重启一次 GPU 设备，有 `Restart = 'reboot'` 的开关时整板重启一次。
- 组内切片之间不还原、不重启。
- 组末还原开关并逐个读回核对，再按组首的方式重启一次。驱动只在设备重启时读开关，还原的值要等到这次重启才生效。下一组也要重启 GPU 设备或整板重启时，本组末的 GPU 设备重启省去，由下一组改完开关之后的重启代替，这时先不写结果行；`<前缀>.restart.off` 等结果知道之后再写：
  - 由下一组的重启（或整板重启）生效：记 INFO，原文写明是哪一次重启（`<下一组的前缀>.restart.on` 或 `.reboot.on`）及其判定。
  - 下一组没有重启成（开关读不出、读回不符、或重启之前出错）时由它在组末补做；整次运行出错停止或被中断时由运行器在收尾之前补做。原文写 `made up (<为什么在这里补做>): <重启的结果>`，按重启的判法记 PASS 或 FAIL。
  - 开发板已回不来、补不了时判 INVALID，原文写 `not made up (<原因>)`，并写明要手工重启 GPU 设备（或整板重启）。
  - 一次重启了结几项时每项各写一行，原文都以 `one restart for the restores of <各项的编号>: ` 开头。下一组改过开关、却没有在改完之后重启成时（例如读回不符），它组末自己的重启同时了结上一组省去的那一次：这时其后不写 `made up (…)`，直接接重启的结果。
- 开关记录：组首改一个开关之前，在仓库根目录（多工作树时为主工作树）的 `tmp\board-run\switch-ledger.txt` 记一行：范围、值名、原值、设的值、重启方式与证据目录；组末还原读回等于原值时删掉这一行。同一个开关已在记录里时不再记，保留最早的原值。运行器在探测之后、第一组之前，以及收尾之前，各按记录核一次：只读记录里的开关，等于原值的删掉不报；不等的复位到原值并读回，记一行 `INFO run.switch.<值名>`，原文以 `WARN switch <Parameters|ClassKey>\<值名> left set to <当前值>` 开头，写明是哪次运行写的。复位了重启方式为 `gpu-device` 的开关时重启一次 GPU 设备（`run.switch.restart`），为 `reboot` 的写明要等下一次整板重启。复位读回不符或读不出时这一项留在记录里，原文写明要手工改回的值；开头这一次判 INVALID（板上状态不对，本次读数不能用），收尾之前这一次记 INFO。记录外的注册表值一概不读、不报。
- 没有开关的切片各自成组，按计划的次序排在最前，在开发板原有的设置下运行。有开关的组排在后面，依次是不需要重启的、重启 GPU 设备的、整板重启的，同类按开关串的字符序。
- 组的开关、重启与还原行用组内第一个切片的前缀：`<前缀>.switch.<名>`、`<前缀>.restart.on|off`、`<前缀>.reboot.on|off`、`<前缀>.restore.<名>`，归属组内每个切片。

### 切片的判定

归属一个切片的结果行包括它的判据行、步骤与动作的行，以及所在组的开关、重启与还原行。按下列次序取第一条成立的：

1. 切片没有运行（包缺部分、档位不符）：INVALID，`skipped` 为真，原文取那一行 `INVALID`。
2. 有 FAIL：FAIL。
3. 整次运行的行（`run.*`）有 FAIL 或 INVALID：INVALID，这次运行里的通过不作数（例如运行中出现意外重启或蓝屏事件）。
4. 有 INVALID：INVALID。
5. 判据行只有 SKIP，没有判出 PASS、FAIL 或 INVALID：INVALID，`skipped` 为真。
6. 有 PASS：PASS。
7. 其余（只有 INFO 或什么都没有）：INVALID。

超出时长预算（切片键 `Seconds`）只记一行 `INFO <前缀>.budget`，原文以 `OVER-BUDGET <用时>/<预算>` 开头，不参与上面的次序：判定项都通过的切片仍判 PASS。超预算说明判据慢，不说明被测功能坏了；读数写进 `summary.json` 的秒数与预算，超预算只记不判。

### summary.json

`summary.json`（UTF-8，无 BOM）写在证据目录下。

| 字段 | 内容 |
|---|---|
| `schema` | 1 |
| `pkg` | 板上探测到的包版本；没有探测到时取期望的版本，再没有时为 `unknown` |
| `started`、`finished` | ISO 8601，带时区 |
| `verdict`、`counts` | 末行的总判定与 `pass`、`fail`、`skip`、`invalid` 计数 |
| `evidence`、`plan` | 证据目录；`-Plan` 给的计划文件，没有时为空串 |
| `commits` | 这批读数对应的主仓库与 `mesa` 两个 40 位提交号。`-PackageDir` 时取自 `build-info.txt` 的提交记录行（`mesa` 取含 `arm64` 的那一行，没有 `arm64` 时取第一行），包有按组件的 `commit mesa-of <组件> <头> <架构,…>` 行时另写 `mesa_of`：组件到含 `arm64` 那一行的头；给了 `-GpuWinCommit` 与 `-MesaCommit` 时取自参数。两处都没有时不写这个键（旧包） |
| `runner`、`replay_of` | 只在 `-Replay -SummaryOut` 写的文件里：`board-run-replay` 与被回放的证据目录 |
| `components` | `-PackageDir` 的 `build-info.txt` 组件行：组件名到内容标识 |
| `run` | 整次运行的行，每项 `verdict`、`id`、`text` |
| `slices` | 每个选中的切片一项：`module`、`slice`（第 1 版为 `all`）、`verdict`（PASS、FAIL 或 INVALID）、`skipped`、`reason`、`issues`（取自计划文件）、`seconds`（实测用时）、`budget`（切片键 `Seconds`）、`evidence`（证据目录下的相对目录）、`lines`、`excerpt` |

`excerpt` 总是字符串数组，一行一项（只有一行时也是数组），只在 FAIL 的切片上有内容，最多 10 行，每个文件最多 3 行：程序输出里含 `FAIL` 或 `FAILED` 的行与最后一行 `RESULT` 行，内核日志里的 E 级行与 `tools/lib/kernel-faults.ps1` 认出的故障事件行。

切片有步骤的证据取自同一批里别的切片时（步骤键 `Share`，写法见[判据的写法](../criteria.md)第 8 节），该切片另有 `shared`：每项 `step`（本切片的步骤实例）、`share`（共享名）、`from` 与 `from_step`（运行它的切片与那一片的步骤实例）、`evidence`（那一片的证据目录）。没有这种步骤的切片不写这个键。`-Replay -SummaryOut` 从证据目录里的 `<步骤>-shared.txt` 写出同样的项。

### 证据目录

| 路径 | 内容 |
|---|---|
| `facts.json` | 前置探测的事实 |
| `probe\` | 探测的原文、内核日志尾部、显示拓扑、收尾的系统事件 |
| `<文档号>\[<切片名>\]` | 每个步骤的 `<步骤>.txt` 与 `<步骤>-klog.txt`（只含判据用得到的 D 级行，筛的结果写在 `<步骤>-klog-filter.txt`，见[板上代理 board-agent.ps1](../../helpers/board-scripts/reference.md#板上代理-board-agentps1)），组的开关与重启的日志；证据取自别的切片的步骤另有 `<步骤>-shared.txt`，一行写明取自哪个切片的哪一步；合用整板重启的切片（切片键 `RebootShare`）另有 `<重启的步骤>-boot.txt`，写明合用这次重启的切片、这一片在重启之前运行过的步骤与 `reboot-wait.sh` 给出的重启前后的开机标识 |
| `summary.txt` | 全部结果行与末行 |
| `summary.json` | 见上一节 |

同一个证据目录可以随后用 `-Replay` 重判。

## 离线验证

判据运行器与执行层的离线回放与验证覆盖见 [testing.md](testing.md#判据运行器的离线验证)。
