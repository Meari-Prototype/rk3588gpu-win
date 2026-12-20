# 开发板辅助脚本的参考

本文件逐项说明常设判据运行器在开发板上的一侧 `tools/board/board-agent.ps1` 的接口：动作、输出行与步骤的合成。其余脚本的用法、职责与边界见 [README.md](README.md)。

- 文档号：`TST-HLP-SCRPT`。

常设判据的运行器 `tools/ci/board-run.ps1` 见[回归测试脚本 › 参考](../../board/regression/reference.md)与[开发板测试 › 单独运行判据](../../board/README.md#单独运行判据)。

## 板上代理 board-agent.ps1

`tools/board/board-agent.ps1` 是常设判据运行器 `board-run.ps1 -Run` 在开发板上的一侧。运行器每次运行开始时（以及每次整板重启之后）把它传到板上的工作目录 `C:\rock5t\tmp\board-run\`，之后经 ssh 调用：

```
pwsh -NoProfile -File C:\rock5t\tmp\board-run\board-agent.ps1 <动作> [参数]
```

- 参数只有名字、数字与路径，不含引号与空格，ssh 一侧不需要转义。正则与设备实例号这类任意文本由电脑按 UTF-8 写成十六进制传来（`-PatternHex`、`-InstanceIdHex`）；不含空格与引号时也可以直接写 `-Pattern`、`-InstanceId`。
- 要运行的程序与它的参数写在步骤脚本 `step-<名>.ps1` 里，由电脑生成后传上来，不经 ssh 的命令行。
- 每个动作的输出以固定的英文前缀开头，电脑一侧按前缀取值。本脚本不记录也不输出用户名。
- 整板重启不在这里做：电脑一侧经 `tools/board/reboot-wait.sh` 重启并等开机。
- 内核日志缺省读 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`，轮转出的旧文件是同目录的 `.log.1`。

只读的动作：

| 动作 | 输出 |
|---|---|
| `probe` | 每个事实一行 `FACT <名>=<值>`，末行 `FACT probe.done=yes`。事实有：`package.version` 与 `package.dir`（板上的包与包目录，认法见下文）、`package.source`（`installed-state` 或 `driver`）、`package.why`（退回以驱动版本认包的原因，单行；从实装状态认出时为空）、`kmd.version`（Mali 显示适配器的驱动版本，即正在运行的 GPU 内核驱动）、`package.dir.ok`（该目录里有 `install-resident.ps1`）、`package.glprobe`、`probe.arches`（包根有 `d3d12probe.exe` 时含 `arm64`，另加每个 `probe-<架构>` 子目录）、`boot.filetime`、`now.filetime`、`session.console`、`device.problem`、`device.status`、`klog.len`、`classkey`，以及驱动服务 `Parameters` 键下每个 DWORD 值一行 `switch.<名>` |
| `now` | `NOW <yyyy-MM-ddTHH:mm:ss>` |
| `klen` | `KLOG len=<内核日志文件的字节数> id=<NTFS 文件 ID>`；文件 ID 读不出时 `id=` 之后为空。改名（轮转）后文件 ID 不变，创建时间不能代替文件身份 |
| `kread -Off <偏移> [-Id <标记的文件 ID>]` | 首行 `KLOGR from <偏移> of <长度>`，其后是日志自该偏移起的内容。给了 `-Id` 时按文件 ID 判轮转：标记的文件是当前文件就从偏移读；是 `.log.1` 时首行 `KLOGR rotated: …`，先给 `.log.1` 自偏移起的部分，再给新文件全文；都不是（轮转两次以上或身份读不出）时首行 `KLOGR incomplete: …`，两份文件都读全文。不给 `-Id` 时只按偏移（旧行为）。行首时间戳（开机以来的秒数）比上一行小 5 秒以上时，其后的行来自下一次开机，在该行之前插一行 `KLOGR boot: …`；这一行不以 `[` 开头，判定里不算日志行。`-KeepHex <十六进制>`：要保留的 D 级行的正则组成的 JSON 数组（UTF-8 写成十六进制，可以是空数组）；给了就只留不是 D 级的行与匹配其中任一正则（不分大小写，去掉行尾回车再比）的 D 级行，末行另写 `KLOGR-FILTER dropped=<筛掉的行数> patterns=<正则个数>`；有正则编不成时一行不筛，末行 `KLOGR-FILTER off: <原因>`；不是 JSON 数组时输出 `ERROR bad -KeepHex: …`，退出码 4。开机边界只在留下的行之间判 |
| `kread-gz -Off <偏移> [-Id] [-KeepHex]` | 与 `kread` 相同的各行（含 `KLOGR-FILTER` 末行）以换行相接、GZip 压缩后 Base64 写成一行 `KLOGR-GZ <Base64>` |
| `kjudge -Off <偏移> [-Id] [-KeepHex] -SpecHex <十六进制> [-FaultsLib <路径>]` | 在板上按规格（JSON：`klog_clean`、`match`、`absent`、`max_sample`）判这一段内核日志，只回一行 `KJUDGE-JSON <结果>`；给了 `-KeepHex` 时同 `kread` 先筛 D 级行，结果另带 `filter`（`KLOGR-FILTER` 那一行） |
| `wait-klog -Off <偏移> [-Id <标记的文件 ID>] -PatternHex <十六进制> [-TimeoutSec <秒>]` | 先自偏移按标记读全（含文件 ID 的轮转判定与开机边界的处理，只看最后一个开机边界之后的行），之后每半秒只读当前日志文件新写的整行（写了一半的行等它写完）；文件比已读到的位置短（轮转）时再按标记读全。直到有一行匹配正则或到时（缺省 30 秒）：`WAITKLOG match after <秒> s: <该行>` 或 `WAITKLOG timeout after <秒> s: …` |
| `rval -Scope P\|C -Name <值名>` | `RVAL absent`、`RVAL nokey`、`RVAL 0x<十六进制>` 或 `RVAL type <类型>`。十六进制是 `REG_DWORD` 的 32 位无符号值，小写、不补前导 0（`-1` 读出 `0xffffffff`）；该值不是 `REG_DWORD` 时写 `RVAL type <类型>`，类型是读出值的 .NET 类型名（如 `Int64`、`String`、`Byte[]`）；值在而读出为空（`$null`）时写 `RVAL type null`。`P` 是驱动服务的 `Parameters` 键，`C` 是适配器的类键 |
| `devprob` | `PNPPROB <问题码\|unknown> <状态\|absent>`（GPU 设备） |
| `pnp-check -InstanceIdHex <十六进制>` | `DEVICE <实例号>`、`PNPPROB <问题码> <状态>`、`PNPVER <驱动版本\|unknown>` |
| `verifier-query -Driver <文件名>` | `verifier /query` 的前 40 行原文，末行 `VERIFIER module=<文件名> listed=yes\|no`；`listed` 看有没有 `MODULE: <文件名>` 一行，即这次开机该驱动在受验证列表里 |
| `events -SinceFt <FILETIME>` | 该时刻以来系统日志里的 41、1001、6008 号事件，每个一行 `EVENT <时刻> <编号> <来源>`；末行 `EVENTS <个数>` |
| `umdmark -Name <名> -Prefix <前缀>` | 步前的标记：首行 `NOW <yyyy-MM-ddTHH:mm:ss>`，其后每份用户态驱动日志一行 `UMDLEN <文件名> <字节数> <首行指纹>`，末行 `UMDMARK done`；同样的几行另存为工作目录下的 `umdmark-<名>.txt`（只写这一个文件）。首行指纹是文件开头到第一个换行（不含换行，至多 1024 字节）的 SHA-256 的前 16 个十六进制字符（小写），空文件为 `-`，读不出时为 `?` |
| `umdlogs -Name <名> -Prefix <前缀>` | 按 `umdmark-<名>.txt` 取这一步写的用户态驱动日志（不含桌面合成进程的一份）。每份先定切点（`Get-UmdCutFrom`，见下文），再从切点之后第一行 `<前缀> log open pid=` 起取：每份两行 `UMDTAIL <文件名> from=<起点字节> length=<文件长度> cut=<切点字节> why=<new\|shorter\|rewritten\|appended>` 与 `UMDTAIL-GZ <这一段 GZip 压缩后的 Base64>`；步内写过、切点之后却没有 open 行的一份写 `UMDSKIP <文件名> cut=… length=… why=…: <原因>`；步内没写过的不出行。末行 `UMDLOGS done files=<份数>`；没有标记文件时只有一行 `UMDLOGS nomark <路径>`；不给 `-Name` 时输出 `ERROR umdlogs needs -Name …`，退出码 4 |
| `task-poll -Name <名>` | `TASK state=<任务状态\|missing> end=<True\|False>` |

判据引用了 `<步骤名>-umd12` 的步骤，运行器（`tools\ci\lib\board-exec.ps1` 的 `Invoke-BoardRunStep`）给这一步的步骤脚本设 `RK_D3D12_VERBOSE=1`（判据的 `Env` 自己写了它时照判据），只让这一步的程序（及继承环境的子进程）写详细行，不建板上全局的开关文件；步前以这一步的板上名字调用 `umdmark -Name`，步后调用 `umdlogs -Name`，板上切好这一步的部分压缩回传，不再整份取回。取回的各段原样存进证据目录的 `<步骤名>-umd12-logs\<文件名>`，判定读的 `<步骤名>-umd12.txt` 是这几段相接；同目录的 `cut.txt` 每份一行 `<文件名> from=<起点> length=<文件长度> cut=<切点> why=<切法>`（板上跳过的一份是 `UMDSKIP` 行的原文），末行是板上的 `UMDLOGS` 行。回答里没有 `UMDLOGS done`（板上没有标记文件、旧版代理不认 `-Name` 等）时记一行 `INVALID <前缀>.<步骤名>.umd12`，写出板上回答的首行。

切点（`board-agent.ps1` 的 `Get-UmdCutFrom`）：步前没有的文件从 0 起（`new`）；文件比步前短时（这一步里删掉重建或截短过）从 0 起（`shorter`）；首行指纹两次都读到、且不同时（驱动碰上同进程号的旧文件截断重写，新进程写得比旧文件长时文件并不变短）从 0 起（`rewritten`）；其余从步前字节数起（`appended`）。指纹缺（标记出自旧版 `board-agent.ps1`）或为 `?` 时按步前字节数切。切点之后再从第一行 open 行起取：切点与 open 行之间是步前就开着这份日志的进程（例如常驻的程序）写的。

- 原因：旧版用户态驱动按进程号命名日志、以追加方式打开，进程号复用时新进程接在旧进程的行后面写，旧进程可能是几次开机以前的。整份取回时，判定会读到别的进程的行。现行驱动在这种情况下截断重写（[D3D12 用户态驱动的日志](../../../d3d12/loading/logging/README.md)），文件里只有一个进程的行，但步前已在的进程在这一步里接着写的情形仍要按步前字节数切，旧版驱动的包也要照常判。开发板实测：`-dbt -coldcache` 的探针（进程号 6580）的日志文件里，前面是同为 6580 的 `glbench.exe`（在更早的驱动包 `30.0.1205.1440` 上运行）写下的一段，8 台设备各一行 `shader cache summary: … misses=0 stores=0`，冷缓存一条按这些行判了 `FAIL`；探针自己那一行是 `lookups=34 hits=25 misses=9 stores=9`。

步骤的内核日志（`KernelLog = $true`）按判据只取用得到的 D 级行（`Save-BoardKlogForStep`）：`Get-BoardKlogKeep` 收齐读这份日志的判据与 `Extract` 的正则（`Pattern`、`After`、`Until`、`Start`、`End`、`Trigger`、`Response`；占位符放宽为 `.*`；`klog-clean` 另留 `sched counts`；共享步骤并进同批别的切片的判据），作为 `-KeepHex` 交给 `kread`、`kread-gz` 与 `kjudge`。不是 D 级的行一律留下，判定逐行读到的行与整份取回时相同。板上的 `KLOGR-FILTER` 行不进 `<步骤>-klog.txt`，写到同目录的 `<步骤>-klog-filter.txt`。不筛、整份照取的情形（该文件写 `KLOGR-FILTER off: <原因>`）：环境变量 `GPUWIN_KLOG_KEEP_ALL=1`；`SkipWhen` 读这份日志（对全文匹配，可以跨行）；判据的判法不是逐行匹配的几种；正则里有占位符又有否定的环视；正则编不成；正则写成十六进制超过 6000 个字符。旧版 `board-agent.ps1` 不认 `-KeepHex`（参数绑定报错，没有 `KLOGR-FILTER` 行）时不带它整份重取，本次运行之后不再带它；`kjudge` 同样不带它再问一次。

- 回放：证据里的内核日志只有当时判据用得到的 D 级行，改了判据（新增读 D 级行的正则）再用旧证据回放时，新判据读不到被筛掉的行；要留整份日志时运行前设 `GPUWIN_KLOG_KEEP_ALL=1`。

`probe` 认包的次序（函数 `Get-ProbePackage`）：读装包脚本写的实装状态 `C:\rock5t\gpu\installed-state.json`。它是 schema 1、最近一次装包已完成（`run.state` 为 `ok`）、记下了包版本与包目录（`run.package`、`run.dir`）、记下的 GPU 内核驱动版本（`components.kmd.installed_version`）与 `kmd.version` 相同时，`package.version`、`package.dir` 取 `run.package`、`run.dir`，`package.source` 为 `installed-state`。原因：装包按组件的内容标识决定换不换，内核驱动内容没变的包保留旧的内核驱动，`kmd.version` 仍是上一个包的版本。任一条不满足时退回旧认法：`package.version` 取 `kmd.version`，`package.dir` 取 `C:\rock5t\drivers\rk3588gpu\<该版本>`，`package.source` 为 `driver`，`package.why` 写明是哪一条不满足（文件不在、读不出、不是 JSON、不是 schema 1、没有记下包或包目录、最近一次装包不是 `ok`、没有记下内核驱动版本、记下的内核驱动版本与 `kmd.version` 不同）。

改变开发板状态的动作（由运行器按判据文件的声明调用，并由运行器还原）：

| 动作 | 输出 |
|---|---|
| `swset -Scope P\|C -Name <值名> -Value <十进制>` | 写 `REG_DWORD`，随后输出读回的 `RVAL` 行。`Value` 取 -2147483648 到 4294967295，负数取其补码，以 `0x<十六进制>` 交给 `reg.exe`（`-1` 写成 `0xffffffff`）。超出这个范围时不写，输出 `ERROR -Value <值> is outside -2147483648..4294967295 (a REG_DWORD holds 32 bits)`，退出码 4。取不到键的路径时不写，也不核对 `Value`，只输出 `RVAL nokey`：`Scope` 为 `C` 而读不到 GPU 设备的驱动键（`DEVPKEY_Device_Driver`），或 `Scope` 既不是 `P` 也不是 `C`（区分大小写）。`P` 的路径是固定的服务键，键不存在时同样调用 `reg.exe add`，随后输出读回的 `RVAL` 行 |
| `swdel -Scope P\|C -Name <值名>` | 删除该值，随后输出读回的 `RVAL` 行 |
| `restart-gpu` | `pnputil /restart-device`，输出 `RESTART <pnputil 的末行>` |
| `disable-enable -InstanceIdHex <十六进制> [-TimeoutSec <秒>]` | `pnputil /disable-device` 再 `/enable-device`（停用失败或出错时也启用），等设备回到问题码 0，缺省最多 60 秒。输出 `DEVICE <实例号>`、`DISABLE exit=<码> <末行>`、`ENABLE exit=<码> <末行>`、`PNPPROB <问题码> <状态>`。设备在本动作之内启用回来 |
| `verifier-oneboot -Driver <文件名>` | `verifier /standard /driver <文件名>` 与 `verifier /bootmode oneboot`，只对下一次开机生效。输出 `VERIFIER standard exit=<码> <末行>`（2 表示要重启才生效）与 `VERIFIER bootmode exit=<码> <末行>` |
| `verifier-reset` | `verifier /reset`，输出 `VERIFIER reset exit=<码> <末行>` |
| `verbose -On\|-Off` | 建立或删除用户态驱动的详细日志开关文件（对板上所有进程生效），输出 `VERBOSE on\|off`。运行器不调用它：要详细行的步骤由步骤脚本给本步的程序设 `RK_D3D12_VERBOSE=1` |
| `run-step -Name <名> [-TimeoutSec <秒>] [-Out <文件名>]` | 在当前会话运行 `step-<名>.ps1`：用 `Start-Process -PassThru` 起这一步的进程，进程号写进工作目录下的 `step.pid`，首行 `STEP-START pid=<进程号>`，程序的输出原样写到标准输出与 `out-<名>.txt`（给 `-Out` 时写到工作目录下的那个文件名）。给了 `-TimeoutSec` 时这一步的时限在板上执行：`WaitForExit(<时限>)` 到点仍未退出时用 `taskkill /T /F` 结束整棵进程树，再输出一行 `STEP-TIMEOUT pid=<进程号> killed=<结束的子进程数> ended=<yes\|no>`（整棵树都退掉才算 `ended=yes`；有进程退不掉时之前每个各一行 `STEP-LEFT`，见表后）。本动作的退出码是这一步进程的退出码，进程没结束成时是 1 |
| `run-steps -Bundle <文件> -Names <名,…> -Timeouts <秒,…>` | 一次运行几步，每步的脚本从 `-Bundle` 读（每段以 `#@CRIT-STEP <名>` 起头）。输出逐行写到标准输出并另存 `out-<名>.txt`，步末写一行 `CRIT-STEP <名> exit=<退出码\|timeout> ms=<毫秒>`。一步到时只停这一步，后面的照常：到时用 `PowerShell.Stop()` 停下这一步，不写 `step.pid`、不经 `taskkill`。运行器把切片里相邻、互不相干的步骤合成这一次调用（见下文"步骤的合成"） |
| `step-kill [-StepPid <进程号>]` | 电脑一侧真超时（开发板没有响应）时结束这一步记下的进程树：给了 `-StepPid` 用它，否则读工作目录下的 `step.pid`。输出 `STEPKILL pid=<进程号> killed=<结束的子进程数> ended=<yes\|no>`（之前是各留下进程的 `STEP-LEFT` 行，同 `run-step`）；进程本来就不在时 `STEPKILL gone pid=<进程号>`，并删掉 `step.pid`；没有记下的进程号时 `STEPKILL nopid` |
| `task-start -Name <名> -Minutes <限时> [-TimeoutSec <秒>]` | 在控制台会话运行 `step-<名>.ps1`：以已登录的控制台用户注册一次性的计划任务 `rock5t-boardrun-<名>` 并启动。包装脚本经 `run-step` 起这一步并带上时限（不给 `-TimeoutSec` 时取 `-Minutes` 的分钟数），到时由 `run-step` 结束整棵进程树并把一行 `STEP-TIMEOUT` 写进 `out-<名>.txt`。输出 `TASK started`、`TASK nouser` 或 `TASK nopwsh`。程序的输出写到 `out-<名>.txt`，首行 `BG-START <时刻> session <会话号>`，末行 `BG-END exit=<退出码> end <时刻>` |
| `task-clean -Name <名>` | 停止并注销计划任务，输出 `TASK cleaned` |

`step.pid` 在 agent 的工作目录（板上是 `C:\rock5t\tmp\board-run\`）：`run-step` 起步骤时写它（`task-start` 起之前先删掉上一次的），步骤结束或 `step-kill` 之后删掉。电脑一侧的 `ssh` 时限是板上时限加 60 秒，真超时时按 `STEP-START` 行或这个文件里的进程号另开一次 `ssh` 调 `step-kill` 结束整棵树。运行器存证据时去掉 `STEP-START` 一行（它不是这一步的输出），`STEP-TIMEOUT` 一行留在证据里。

结束进程树之后，根进程与开头数到的全部后代都退掉才算 `ended=yes`；5 秒后还在的逐个再 `Stop-Process` 一次，20 秒后仍在的各写一行 `STEP-LEFT pid=<进程号> name=<进程名> threads=<线程数> state=<stuck|denied> after_ms=<毫秒>`：`Stop-Process` 没有报错而进程退不掉是 `stuck`，报错（无权结束）是 `denied`。`stuck` 是开发板卡死的确证：GPU 卡住时用过 GPU 的进程线程卡在内核里，终止发出之后也退不掉。`run-steps` 里一步留下 `stuck` 进程之后，这次调用后面的步骤不再运行，各写一行 `STEP-SKIPPED` 与 `CRIT-STEP <名> exit=wedged`。运行器见到 `stuck` 即停下本次运行：之后的切片各记 `INVALID <前缀>.board.wedged`、不写开关、不重启 GPU 设备，收尾写一行 `INFO run.wedged`；调用方据此在下一批之前用 `reboot-wait.sh reboot` 重启开发板（与 `run.device` 报 problem 43 同一条路）。

`-Driver` 缺省 `rk3588gpu.sys`，`-InstanceIdHex` 不给时取 GPU 设备 `ACPI\RKCP3005\0`。

### 步骤的合成

常设判据运行器把同一个切片里相邻、互不相干的步骤合成一次调用（`tools\ci\lib\board-exec.ps1` 的 `Invoke-BoardRunSteps`）：这些步骤的脚本打成一个文件一次 `Put`，再用 `run-steps` 一次运行（一次 ssh、一次 pwsh），之后按 `CRIT-STEP` 行拆回各步的证据文件。能合成的步骤是：动作 `run`、服务会话（不是控制台会话）、不要内核日志、判据不查它的用户态驱动日志、没有 `AfterMatch`；紧跟在其后的一步要 `AfterMatch` 时它也不并进来（那一步读的内核日志起点由它自己那一次 `klen` 给出，与一步一调用时相同）。每步的脚本（`New-BoardStepScript`）与一步一调用时相同；板上每步的时限是步骤的时限加 30 秒，一步超过自己的时限时只那一步记一条 `INVALID <前缀>.<名>.run: the step did not return within <秒> s`，后面的步骤照常运行。与一步一调用的 `run-step` 不同，合成的步骤到时用 `PowerShell.Stop()` 停下：输出里没有 `STEP-START`，不按 `taskkill /T` 结束整棵进程树，也没有 `step-kill` 兜底。理由：一步一次调用时每一步要建一次连接、起一次 pwsh（开发板实测 2～6 秒）。
