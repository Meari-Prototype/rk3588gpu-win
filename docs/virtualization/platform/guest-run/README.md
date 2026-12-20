---
id: VRT-PLAT-RUN
title: 来宾内测试运行
paths:
  - tools/virt/run-in-guest.ps1
---
# 来宾内测试运行

上级：[平台与工具](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

在来宾里清点显示适配器，或者运行一个测试程序，把标准输出、退出码与驱动的日志取回宿主。

## 职责

- 清点（`-Inventory`）：列来宾的显示适配器、显示类设备与宿主驱动库目录，回答"来宾里有没有这块 GPU 的虚拟渲染设备"。
- 运行（`-Name` 加 `-Probe`）：在来宾里建工作目录，清掉输出目录里上一次的取回文件，把宿主上的程序与附带文件拷进来宾，运行，限时，取回标准输出、标准错误、退出码与 D3D 用户态驱动的日志。加 `-Limited` 时程序以不提权的令牌运行。

清点取四组取值，来宾脚本见 `tools/virt/run-in-guest.ps1` 的 `$InventoryScriptTemplate`：

| 取值 | 来源 | 一行一个 |
|---|---|---|
| 显示适配器 | `Win32_VideoController` | `ADAPTER name=<名字> status=<状态> driverversion=<驱动版本>` |
| 显示类设备 | `Get-PnpDevice -Class Display` | `PNP status=<状态> friendlyname=<名字> instance=<实例 ID>` |
| 宿主驱动库目录 | `C:\Windows\System32\HostDriverStore\FileRepository` 下的目录 | `DRIVERSTORE dir=<目录名>` |
| 用户态加载器 | `System32` 下的 `vulkan-1.dll`、`opengl32.dll`、`OpenCL.dll` | `LOADER name=<文件名> present=<0\|1> version=<文件版本或 ->` |

一段取不到数据时打 `<前缀> none`，不报错；`LOADER` 例外：文件不存在不算取不到数据，仍然打一行、`present=0`、`version=-`。因此这一段总是恰好三行。`LOADER` 三行不进末行 `RESULT` 的条数，它们是定"要不要往来宾拷加载器"用的记录。清点只记录取值，结论由测试者按输出判定。

运行模式取回四类文件，见 `tools/virt/run-in-guest.ps1` 的 `New-RunPlan`：

| 文件 | 内容 |
|---|---|
| `<输出目录>\stdout.txt` | 程序的标准输出。程序在来宾里没起来时没有这个文件 |
| `<输出目录>\stderr.txt` | 程序的标准错误。程序在来宾里没起来时没有这个文件 |
| `<输出目录>\d3d10umd-*.log` | 来宾 `C:\rock5t\tmp\` 下的日志。按来宾打的 `GUESTLOG` 清单逐条取；拷不回的一条打 `INFO` 并写原因，不算缺文件 |
| `<输出目录>\run-in-guest.ps1` | 来宾里实际执行的那份脚本 |

## 参数

| 参数 | 取值 | 缺省 | 说明 |
|---|---|---|---|
| `-Inventory` | 开关 | 关 | 清点模式 |
| `-Name` | 字母、数字、点、横线、下划线；首字符必须是字母或数字 | 空 | 运行模式的输出目录名：`<OutDir>\<名>\` |
| `-Probe` | 宿主的绝对路径 | 空 | 拷进来宾 `C:\rktest\` 后运行的程序 |
| `-ProbeArgs` | 字符串 | 空 | 原样交给 `Start-Process` 的 `-ArgumentList`。空时不传这个参数 |
| `-Files` | 绝对路径，逗号分隔或分多个参数 | 空 | 一并拷进来宾 `C:\rktest\` 的附带文件 |
| `-TimeoutSec` | 正整数 | 300 | 限时，秒。只在来宾脚本里作用于程序本身 |
| `-GuestTimeoutSec` | 非负整数 | 0 | 宿主侧每一处等来宾（建会话、`Invoke-Command`、`Copy-Item`）的上限，秒。0 表示按 `-TimeoutSec` 加 120 秒余量算；清点模式的缺省是 420 |
| `-Limited` | 开关 | 关 | 程序以会话令牌的副本运行，副本的完整性级别降为 `Medium`，见"不提权运行"。只用于运行模式 |
| `-DryRun` | 开关 | 关 | 只打印将执行的命令与将写的来宾脚本 |
| `-OutDir` | 绝对路径 | `C:\rock5t\virt\out` | 取回文件的父目录 |
| `-DirectCommand` | 脚本路径 | 空 | 自测注入：代替 PowerShell Direct。空表示真的连来宾 |

两种模式互斥：同时给 `-Inventory` 与 `-Name`、或都不给时打 `FAIL usage`，退出码 1。

> 注意：`-OutDir` 与 `-DirectCommand` 只给自测用，板上不要传。用处是在没有来宾的电脑上核对命令清单与取回清单。

## 经 PowerShell Direct 做什么

运行模式十二步，顺序与 `-DryRun` 打出的 `CMD` 行一致，见 `New-RunPlan`：

1. 建宿主输出目录 `C:\rock5t\virt\out\<名>\`。
2. 按参数生成来宾脚本，写到输出目录的 `run-in-guest.ps1`。`-DryRun` 用 `FILE` 段把全文打出来。
3. 开来宾会话：`New-PSSession -VMName rk-guest -Credential rkguest`。
4. 来宾里建 `C:\rktest\`：一条 `Invoke-Command` 执行 `New-Item -ItemType Directory -Force -Path C:\rktest`。
5. 删掉输出目录里上一次取回的 `stdout.txt` 与 `stderr.txt`。
6. 删掉输出目录里上一次取回的 `d3d10umd-*.log`。
7. 程序与每个附带文件各一条 `Copy-Item -ToSession`，拷进来宾 `C:\rktest\`。
8. `Invoke-Command -Session <会话> -FilePath <输出目录>\run-in-guest.ps1` 在来宾里执行那份脚本。
9. 取回 `stdout.txt`：一条 `Copy-Item -FromSession`。只在来宾打了 `RUN exit=` 行时执行。
10. 取回 `stderr.txt`：一条 `Copy-Item -FromSession`。只在来宾打了 `RUN exit=` 行时执行。
11. 取回日志：按来宾打的每个 `GUESTLOG` 路径各一条 `Copy-Item -FromSession`。一条失败不影响其余。
12. `Remove-PSSession` 关会话。中途失败时也关。

加 `-Limited` 时十二步不变：第 2 步写出的来宾脚本多一段 C#，程序由这段 C# 起，见"不提权运行"。

第 4 步排在第一条拷入之前：全新来宾上没有 `C:\rktest\`，先拷入会失败。来宾脚本里也建一次（`-Force` 幂等），两处都不依赖对方。

第 5 步与第 6 步清掉上一次同名的取回文件。输出目录按名字复用，不清掉时上一次的旧 `stdout.txt`、`stderr.txt` 或日志会被当成本次结果。

来宾里的 `C:\rktest\stdout.txt` 与 `stderr.txt` 也会留到下一次运行。为此设两道关：

- 来宾脚本起程序之前先删这两个文件。删不掉时（上一次留下的进程还占着文件）打 `RUN clean-failed path=<来宾路径>`，不起程序，宿主末行 `FAIL run clean-failed path=<来宾路径>`。
- 第 9 步与第 10 步只在来宾打了 `RUN exit=` 行时取文件（退出码为空的 `RUN exit=` 也算）。来宾打 `RUN start-failed`、`RUN limited-start-failed`、`RUN clean-failed` 或什么都没打时程序没起来，来宾目录里的同名文件只能是更早一次运行写的，不取。`-DryRun` 照样打这两步的 `CMD` 行。

开发板实测过不设这两道关的后果：`-Limited` 的程序 10 次都没起来，宿主每次都取回了上一次 `hang-child` 留在来宾里的 `stdout.txt`，输出里是 `hang-child start`。

第 7 步、第 9 步、第 10 步与第 11 步的源路径都按字面传（`-LiteralPath`）：程序、附带文件与日志的名字里带 `[`、`]` 或 `*` 时不算通配符。第 11 步的路径来自来宾的 `GUESTLOG` 行，一条一条拷，条数与来宾给出的日志个数相同。

来宾脚本用 `Start-Process -NoNewWindow` 启动程序（`-Limited` 时换成"不提权运行"一节的做法），两个流各写一个文件。等它结束之前先读一次进程对象的句柄把它缓存住：不缓存时程序在等到等待那一步之前就退出的话，退出码读回来是空（来宾打 `RUN exit=`，宿主只能报 `no-result`）。`WaitForExit(限时)` 到时结束程序起的整棵进程树，见下一节，退出码记成 -1。程序结束后打一行 `RUN exit=<n> timeout=<0|1> seconds=<n>`，再对每个日志打一行 `GUESTLOG <路径>`。宿主按这两行取值，并按 `GUESTLOG` 的清单逐条核对日志取回来了没有；拷不回的一条打 `INFO`，原因见"日志取回与拷不回的文件"。退出码还是空时宿主照样判 `FAIL run no-result from guest`，取值规则不放宽。

来宾脚本在起程序之前设环境变量 `RKSHIM_TRACE=1` 与 `RKVKTRACE=1`，程序与它起的子进程继承这两个值，两种运行方式都一样。用户态驱动的垫片只在 `RKSHIM_TRACE` 为 `1` 时写 `RKSHIM TRACE` 行（写进 `stderr.txt` 与来宾的 `C:\rock5t\tmp\vkshim-trace.log`），本驱动只在 `RKVKTRACE` 存在且不为 `0` 时写 `RKVKTRACE` 行（写进 `stderr.txt` 与来宾的 `<系统临时目录>\RK3588\vkshim-trace.log`）；行的含义见 [来宾里 ICD 查找的设计](../../umd-guest/icd/design.md)的"定位用的跟踪日志"。

清点模式少第 4 步到第 7 步、少第 9 步到第 11 步，来宾脚本换成 `inventory.ps1`，内容见上文四组取值。

## 限时到了结束整棵进程树

`-Probe` 常是包装脚本，例如一个 `.cmd` 先设环境变量再起真正的程序。只结束包装脚本时，它起的程序留在来宾里继续运行。开发板实测：`vkdf-vkmini-x64.cmd` 到 300 秒限时后只结束了 `cmd`，`vkmini-x64.exe` 留在来宾里单线程空转，两个这样的进程分别用掉 275 秒与 223 秒 CPU 时间。来宾只有 2 个 CPU，后面的 ARM64 `vkmini` 也到了限时，`vkcompute` 与 `clprobe` 退出 0 却没有取回输出文件。

限时到了以后，来宾脚本（函数 `Stop-ProcessTree`）结束整棵进程树：

1. 列一次 `Win32_Process`，从程序的进程号出发，按 `ParentProcessId` 找出全部子孙进程（函数 `Get-ProcessTree`）。父进程已经退出时 `ParentProcessId` 仍保留，因此包装脚本先退出时也找得到它起的程序。
2. 子进程的创建时间不能早于父进程（留 1 秒时钟误差）：Windows 会复用进程号，指向被复用进程号的旧进程不算这棵树。
3. 从根往下逐个 `Stop-Process -Force`，先父后子，被结束的父进程就不会再起新的子进程。每结束一个打一行 `RUN kill name=<进程名> pid=<进程号>`；结束失败打 `RUN kill-failed name=<进程名> pid=<进程号> type=<异常类型>`。
4. 再查一次，最多等 10 秒：结束进程的调用返回时进程不一定已经没了。被结束的每个进程都作为起点再找一遍子孙，已被结束的父进程起的孙进程也能找到。还在的每个打一行 `RUN left name=<进程名> pid=<进程号>`。
5. 末了打一行 `RUN tree killed=<结束了几个> left=<还剩几个>`。

宿主看到 `left` 大于 0 时，在末行 `FAIL timeout` 之前另打一行 `FAIL kill-tree left=<n> <进程名>:<进程号>,...`。汇总行缺了时按 `RUN left` 的行数算。

## 令牌行

来宾脚本在程序启动前与结束后各打一行令牌，两种运行方式都打：

```
RUN token when=before integrity=Medium rid=0x2000 elevated=0
RUN token when=after integrity=Medium rid=0x2000 elevated=0
```

- 取值来自 `whoami /groups /fo csv /nh` 里 `S-1-16-<rid>` 那个 SID。组名随系统语言变，不读。
- `whoami` 用的令牌与程序相同：缺省方式下 `whoami` 在来宾脚本里直接运行，用会话的令牌；`-Limited` 时 `whoami` 与程序一样以降级的令牌副本起，输出先写 `C:\rktest\token.txt`，读完即删。这一行因此写的是程序获得的令牌。
- `integrity` 是 RID 的名字：`Untrusted`（0）、`Low`（`0x1000`）、`Medium`（`0x2000`）、`MediumPlus`（`0x2100`）、`High`（`0x3000`）、`System`（`0x4000`）、`Protected`（`0x5000`），别的值写 `Other`。取不到时写 `integrity=unknown rid=- elevated=-`。
- `elevated=1` 的规则与来宾的 Vulkan 加载器 1.3.277 相同：RID 不小于 `0x3000`。来宾 `vulkan-1.dll` 1.3.277.0 的反汇编里，打 `Loader is running with elevated permissions. Environment variable <名> will be ignored` 的函数先调一个判定函数：它调 `OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_QUERY_SOURCE)`，再用 `GetTokenInformation(TokenIntegrityLevel)` 取标签 SID 的最后一个子权限，返回"不小于 `0x3000`"。判为提权时加载器不读 `VK_DRIVER_FILES` 等变量，按名字逐个打上面那一行。

经 PowerShell Direct 直接运行时令牌是 `High`、`elevated=1`：会话本身是提权的，它起的进程也是。

## 不提权运行（-Limited）

加 `-Limited` 时，程序以会话令牌的副本运行，副本的完整性级别降为 `Medium`（标签 SID `S-1-16-8192`）。加载器只看完整性级别，不再把它当成提权进程，`VK_DRIVER_FILES` 这类环境变量才生效。

试过但不能用的三种做法：

| 做法 | 结果 | 原因 |
|---|---|---|
| `runas /trustlevel:0x20000` | 开发板实测：起的进程里加载器仍写 `Loader is running with elevated permissions` | 加载器只看完整性级别（见"令牌行"）。这个信任级别把管理员组改成仅拒绝、去掉特权，但不降完整性级别，从提权会话起的进程仍是 `High` `[推断]` |
| 计划任务以 `rkguest` 的密码登记、`RunLevel Limited`，再 `Start-ScheduledTask` | 开发板实测：任务一直停在 `Queued`，`LastTaskResult` 0，程序没起来 | 未查明 |
| 计划任务以同一账户的交互令牌（`LogonType Interactive`）、`RunLevel Limited` 登记，允许用电池时启动，再 `Start-ScheduledTask` | 开发板实测：10 次都在 60 秒内没起来，每次 `state=Ready lastresult=0x00041303 battery=0 explorer=1`。`0x00041303` 是 `SCHED_S_TASK_HAS_NOT_RUN` | 未查明。来宾里有登录的桌面（`explorer.exe` 在），没有电池 |

`-Limited` 的做法。十二步不变，来宾脚本里多一段 C#，由 `Add-Type` 在会话里编译，只在 `-Limited` 时编译：

1. 来宾脚本起程序之前，先按"经 PowerShell Direct 做什么"删掉上一次的两个输出文件，再编译 C#。编译成功打 `RUN limited user=<账户> label=S-1-16-8192`。
2. `OpenProcessToken` 打开来宾脚本自己的令牌（PowerShell Direct 会话的令牌，`High`），`DuplicateTokenEx` 复制出一份主令牌。
3. `SetTokenInformation(TokenIntegrityLevel)` 把副本的完整性级别设为 `S-1-16-8192`。降级不需要特权。
4. 用继承句柄建三个标准句柄：标准输入读 `NUL`，标准输出与标准错误各写 `C:\rktest\` 下的 `stdout.txt` 与 `stderr.txt`，与缺省方式的文件相同。
5. `CreateProcessAsUserW` 以副本起程序，命令行与 `Start-Process` 拼的相同（程序路径加引号，后接 `-ProbeArgs`），不显示控制台窗口。`.cmd` 与 `.bat` 由系统经 `cmd.exe` 运行，与缺省方式相同。复制自调用方令牌的副本不需要 `SeAssignPrimaryTokenPrivilege`。依据是电脑实测：从 Medium 进程起 Low 与 Medium 的副本都成功，起 High 时 `SetTokenInformation` 返回 1314 `[推断]`。
6. 之后与缺省方式共用一段代码：等待、限时、到时结束整棵进程树、打 `RUN exit=` 行，宿主取回两个文件。

副本只换了完整性级别：账户、组与特权与会话令牌相同，管理员组仍是启用的。来宾里不登记计划任务、不新建账户、不存密码，不依赖 `rkguest` 已登录的桌面。

某一步失败时不起程序，打一行，宿主末行是 `FAIL run limited-start-failed <同样的内容>`：

| 行 | 意思 |
|---|---|
| `RUN limited-start-failed step=add-type type=<异常类型>` | C# 没编译成功 |
| `RUN limited-start-failed step=<函数名> error=<Win32 错误码>` | 这个函数失败。函数名是 `OpenProcessToken`、`DuplicateTokenEx`、`ConvertStringSidToSidW`、`SetTokenInformation`、`CreateFileW`、`CreateProcessAsUserW` 之一；`CreateFileW` 后面另有 `path=<文件>`，`CreateProcessAsUserW` 后面另有 `exe=<程序>`，降级那两步后面另有 `label=<SID>` |

电脑实测的几个错误码：程序不在是 `CreateProcessAsUserW error=2`；内容不是程序的 `.exe` 是 `error=216`，扩展名不是 `.exe` 的是 `error=193`。

宿主在 `-Limited` 下多核对一条：`RUN token when=before` 的 `elevated=1` 时末行 `FAIL limited token elevated=1`，这次结果不能当不提权的结果用。缺省方式下提权是常态，不核对。

## 日志取回与拷不回的文件

来宾脚本把 `C:\rock5t\tmp\` 下所有 `d3d10umd-*.log` 各打一行 `GUESTLOG`，不区分是本次程序写的还是别的进程写的。这个目录里常驻进程（例如 dwm）的日志也一直在。宿主按每条 `GUESTLOG` 各拷一次，源路径用 `-LiteralPath`。

一个文件打不开时，宿主打一行：

```
INFO get-log C:\rock5t\virt\out\d3d11\d3d10umd-1068.log not copied: type=IOException hresult=0x80070020
```

- 路径是宿主输出目录里的目标路径，文件名与来宾上相同。
- 原因是这一条 `Copy-Item` 的失败原因：真实运行时是异常类型与 HRESULT；自测注入的假实现是 `Copy-Item exit=<n>`。
- 这一条不进 `missing`，也不改末行 `RESULT exit=<n>` 与脚本自己的退出码。
- 拷不回时目标位置不留半截文件；下一次运行的第 6 步也会先清掉日志。
- 别的日志照旧取回并打 `OUTFILE`。一条拷不回不影响其它文件。

为什么这样处理：来宾列的是目录里的全部日志，其中有别的进程正在写的文件。开发板实测：来宾里一次运行列出了 8 条，5 条取回、3 条失败。失败的 3 条在该次启动的每次运行里都相同，其余日志的写进程已经退出。写入方还开着文件时，读取方的共享方式与写入方不兼容，失败原因因此是共享冲突（`hresult=0x80070020`）`[推断]`。原因换成别的值时按那一行查。

判据：输出里没有 `FAIL ... missing ...d3d10umd-*.log`。拷不回的日志各有一行 `INFO get-log`，行里有文件名与原因；其余日志是 `OUTFILE`。要取得这类日志，等写它的进程退出后再运行一次，或在来宾里手工复制。

## 输出与退出码

| 前缀 | 什么时候打 | 例子 |
|---|---|---|
| `MODE` | 开头 | `MODE run name=d3d11 out=C:\rock5t\virt\out\d3d11` |
| `INFO` | 需要说明时 | `INFO dry-run: no command runs, no file is written, no guest is contacted`；日志拷不回时 `INFO get-log <宿主路径> not copied: <原因>` |
| `CMD` | 执行一条命令之前 | `CMD New-PSSession -VMName rk-guest -Credential rkguest` |
| `FILE`、`\|`、`END FILE` | 写来宾脚本之前，先打路径与全文 | `FILE C:\rock5t\virt\out\d3d11\run-in-guest.ps1` |
| `GUEST` | 来宾打的每一行 | `GUEST RUN exit=0 timeout=0 seconds=3`；限时后 `GUEST RUN kill name=PING.EXE pid=38504`、`GUEST RUN tree killed=2 left=0`；令牌 `GUEST RUN token when=before integrity=High rid=0x3000 elevated=1` |
| `OUTFILE` | 取回一个文件之后 | `OUTFILE C:\rock5t\virt\out\d3d11\stdout.txt` |
| `DONE` | 做完 | `DONE run name=d3d11 exit=0 seconds=3` |
| `RESULT` | 末行 | `RESULT exit=0` |
| `FAIL` | 停下 | `FAIL timeout 300s name=d3d11` |

- 运行成功末行是 `RESULT exit=<n>`，n 是程序自己的退出码。脚本自己的退出码是 0：程序返回非 0 也视为运行结束，由测试者按输出判定。
- 清点末行是 `RESULT inventory adapters=<n> pnp=<n> driverstore=<n>`。`<前缀> none` 不计入条数。
- 失败末行是 `FAIL <步骤> <原因>`，脚本退出码 1，不打 `RESULT`。
- `-DryRun` 末行是 `DONE ... dry-run`，不建目录、不写文件、不连来宾。
- `-DryRun` 里的 `<session>` 是会话的占位符：真实运行时它是 `New-PSSession` 建的那个会话。
- 输出一律英文。来宾送来的名字、实例 ID 与日志路径先转成可打印 ASCII，别的字符换成 `?`，见 `ConvertTo-Ascii`（`tools/virt/run-in-guest.ps1`）。

`FAIL` 的步骤与处理：

| 步骤 | 原因 | 处理 |
|---|---|---|
| `usage` | 参数不合：两种模式互斥、路径不是绝对路径、名字的首字符不是字母或数字、名字含别的字符、两个输入文件重名、限时不是正数、宿主侧上限是负数 | 按行里写的要求改参数 |
| `probe` | 程序不在宿主上 | 先生成驱动包，按包里的路径给 |
| `files` | 附带文件不在宿主上 | 同上 |
| `run-step<n>` | 第 n 条命令失败。原因带退出码或异常类型与 HRESULT；宿主侧等来宾超过上限时是 `<动作> timeout=<秒>s`，前面有一行 `INFO guest-timeout` | 按行前面最后一条 `CMD` 定位。来宾没起来、PowerShell Direct 不通都落在这里；`timeout=` 时先看 `INFO guest-wait limit=` 那一行，来宾停止响应就重启它，程序本身慢就给更大的 `-GuestTimeoutSec` |
| `run` | 程序在来宾里无法启动：`start-failed type=<异常类型>`；或来宾没给 `RUN` 行、或 `RUN` 行的 `exit=` 是空：`no-result from guest` | 前者看程序路径与位数，后两者看第 8 步的 `GUEST` 行：程序多半没有执行到写文件那一步，或退出码读不回来 |
| `run`（`-Limited`） | 程序没起来：`limited-start-failed step=add-type type=<异常类型>` 或 `limited-start-failed step=<函数名> error=<Win32 错误码> ...` | 按"不提权运行"一节的表看是哪一步；`CreateProcessAsUserW` 的错误码与缺省方式的 `start-failed` 同样处理：看程序路径与位数 |
| `run` | 来宾删不掉上一次的输出文件：`clean-failed path=<来宾路径>`，程序没有起 | 上一次留下的进程还占着文件。看上一次运行的 `FAIL kill-tree` 行，在来宾里结束那个进程或重启来宾 |
| `limited` | `-Limited` 下令牌仍是提权的：`token elevated=1` | 看 `GUEST RUN token` 行；不要把这次结果记成不提权的结果 |
| `get-out`、`get-err` | 两个输出文件没取回来，行里带宿主路径 | 看第 8 步的 `GUEST` 行：程序多半没有执行到写文件那一步 |
| `kill-tree` | 限时后结束进程树，复查时还有进程：`FAIL kill-tree left=<n> <进程名>:<进程号>,...`。不是末行，末行仍是 `FAIL timeout` | 后面的运行结果先不要用。看 `GUEST RUN kill-failed` 行的异常类型；在来宾里按行里的进程号 `Stop-Process -Force`，或重启来宾 |
| `timeout` | 限时到达：`FAIL timeout <秒>s name=<名>` | 加大 `-TimeoutSec`；先看 `stdout.txt` 与日志停在哪一步 |
| `inventory`、`inventory-step<n>` | 清点没有取得来宾的任何输出，或第 n 条命令失败 | 与 `run-step<n>` 同样处理 |

日志拷不回时不出现 `FAIL get-log`：那一条打 `INFO get-log <路径> not copied: <原因>`，原因与判据见"日志取回与拷不回的文件"。

限时到达时两个输出文件与日志照样取回，`OUTFILE` 行照样打，末行是 `FAIL timeout`，退出码 1。

缺文件的 `FAIL` 只有一条：已取回的每个照样打 `OUTFILE`，全部核对完再报一条，行里按 `stdout.txt`、`stderr.txt` 的顺序列出全部缺的路径。步骤名取第一个缺的文件的步骤（`get-out` 或 `get-err`）。日志不进这条：拷不回的打 `INFO get-log`。

限时优先于缺文件。两个原因同时出现时末行是 `FAIL timeout`，缺的文件不再报：程序被结束时本来就可能没写文件，先报缺文件会盖掉真正的原因。

## 依赖的虚拟机与路径

- 虚拟机名 `rk-guest`，来宾账户 `rkguest`：与[来宾虚拟机搭建](../guest-vm/README.md)建的那台相同，取值见 `tools/virt/run-in-guest.ps1` 的 `$VmName`、`$GuestAccount`。密码不写进仓库：`-GuestPassword` 不给时读 `%LOCALAPPDATA%\gpu-win\guest-password.txt`（`tools/virt/new-guest-vm.ps1` 首次运行生成或按 `-GuestPassword` 写回的那份）；文件不在时脚本打 `FAIL` 并写出期望的路径。
- 宿主输出目录 `C:\rock5t\virt\out\<名>\`，在虚拟机硬盘所在的 `C:\rock5t\virt\` 下。清点模式的输出目录名是 `inventory`。
- 来宾工作目录 `C:\rktest\` 由第 4 步建，来宾脚本里也建一次（`-Force` 幂等），不用手工准备。
- 来宾日志目录 `C:\rock5t\tmp\` 本模块不建。日志文件由来宾里的 D3D 用户态驱动第一次写的时候创建，见[拒绝名单的开关与日志](../../../d3d-umd/loading/allowlist/reference.md#日志行)。来宾里没有这个目录或没有日志时，来宾脚本不列 `GUESTLOG` 行，宿主也就不取日志。
- 来宾的 `HostDriverStore\FileRepository` 由 `new-guest-vm.ps1 -Stage Disk` 拷入。没有它时清点只打 `DRIVERSTORE none`。
- `-Limited` 要求来宾里能用 `Add-Type` 编译 C#（Windows PowerShell 5.1 自带）。不要求 `rkguest` 已登录桌面：令牌复制自 PowerShell Direct 会话自己的令牌。
- 来宾里没有这台虚拟机、或虚拟机没启动时，第 3 步失败，打 `FAIL run-step3 hyper-v module unavailable ...` 或 `FAIL run-step3 session type=... hresult=0x...`。先运行[来宾虚拟机搭建](../guest-vm/README.md)的 `-Stage Vm`。

## 边界

- 不建虚拟机、不做来宾硬盘、不装驱动、不启停 Hyper-V 组件。这些归[来宾虚拟机搭建](../guest-vm/README.md)与[一次性启动与回退](../hv-boot/README.md)。
- 只记录程序的输出与驱动的日志，不判断来宾里 GPU 能不能用。判据由测试者按输出与宿主内核日志定。
- 不画屏幕。程序在来宾里以 `-NoNewWindow` 启动，`-Limited` 时以 `CREATE_NO_WINDOW` 启动，本模块与它都不产生可见画面。需要画面的测试程序不在本模块的范围。
- `-Limited` 只在来宾脚本的进程里编译一段 C#、复制一份令牌。不登记计划任务，不新建账户，不存密码，不改来宾的注册表。
- 程序本身的限时只在来宾脚本里（`-TimeoutSec`）；宿主侧的每一处等另有上限。来宾整体不响应（过载、蓝屏）时 `New-PSSession`、`Invoke-Command` 与 `Copy-Item` 都不会自己返回，所以每一处都按 `-GuestTimeoutSec` 限时（缺省是 `-TimeoutSec` 加 120 秒余量，清点模式 420 秒）：到时打一行 `INFO guest-timeout action=<动作> timeout=<秒>s`，超时的动作按步失败，会话随之关掉。启动时先打一行 `INFO guest-wait limit=<秒>s` 记下这次的上限。
- 限时到了才结束进程树。程序在限时内自己退出、却留下了子进程时不结束它们。蓝屏的处置见[恢复脚本](../../../install/setup/recovery/README.md)。
- 同名再次运行时先删掉输出目录里上一次取回的 `stdout.txt`、`stderr.txt` 与 `d3d10umd-*.log`，再取回这一次的。未能取回时目录里没有旧文件，两个输出文件报缺文件，日志打 `INFO get-log`，旧结果不会被当成本次结果。来宾 `C:\rktest\` 里的两个输出文件在起程序之前删掉，程序没起来时不取回。
- 一次只运行一个程序。程序之间要传数据时，用 `-Files` 把附带文件一起拷进去。

## 代码位置

- 脚本：`tools\virt\run-in-guest.ps1`。
- 来宾侧的两份脚本由脚本里的模板生成：运行模式的 `$RunScriptTemplate`（`-Limited` 时插入 `$GuestLimitedTypeTemplate` 的 C# 正文，进程树的两个函数插入 `$GuestFunctionsTemplate`），清点模式的 `$InventoryScriptTemplate`。来宾执行的是写到输出目录的那一份，与宿主上留的逐字相同。

## 本目录的文件

- `README.md`：本文。
