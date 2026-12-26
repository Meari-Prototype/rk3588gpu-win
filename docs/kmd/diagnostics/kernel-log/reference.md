# 内核日志的开关、格式与读取入口

本文件写注册表开关、日志行格式、日志文件的位置与内容、读环的入口和工具。原理见 [design.md](design.md)。

## 注册表开关

这些值都在服务键 `Parameters` 下，路径是 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`（计算变体的服务名是 `rk3588gpuc`）。

| 名称 | 类型 | 缺省值 | 读或写 | 生效时机 |
|---|---|---|---|---|
| `LiveLog` | `REG_DWORD` | 0 | 驱动读，安装脚本写 | `DriverEntry` 里读一次，早于 `DxgkInitialize`；之后改要重载驱动 |
| `LogFileMaxMB` | `REG_DWORD` | 64 | 驱动读 | 与 `LiveLog` 同一处读一次（`GpuLogInit`）；之后改要重载驱动 |
| `LogFilesKeep` | `REG_DWORD` | 4 | 驱动读 | 同上 |
| `SavedLog` | `REG_BINARY` | 无 | 驱动写 | 启动失败、停机拆除、休眠与关机、移除设备时覆盖写入。写在持久状态键（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`），不在 `Parameters` 里 |

- `LiveLog` 为 0（发行缺省）时只写内存环，不打开也不写文件；非 0 即认为开。值缺席、类型不是 `REG_DWORD`、或 `Parameters` 子键打不开时都按 0 处理。
- 缺省为 0 的理由：每写穿一次文件要 5～21 ms（SD 卡有写负载时到秒级），一次温重启的路径上有 9 处，`stop` 的同步唤醒与 D0 温重启合计约 150 ms；运行时切换期间这 9 处只叫醒落盘线程（`GpuLogDeferSyncEnter`，见[设计](design.md)的落盘时机表与[运行时电源的参考](../../power/runtime-pm/reference.md)）。发行版不在 `C:\` 下的固定路径写文件。
- 开发板要读这个文件，安装脚本在设备启动之前显式写 1：`tools\install-gpu.ps1` 与 `tools\install-resident.ps1` 共用的 `Set-GpuLiveLogOn`（在装驱动之前写入）。两份 INF 的 `AddReg` 写 0 且带 `NOCLOBBER`，不覆盖已有的值。查现在开着没有：`reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v LiveLog`，期望 `0x1`。
- `LogFileMaxMB` 是单份日志文件的上限，单位 MiB，范围 8～512，缺省 64；`LogFilesKeep` 是轮转文件的份数，含当前正在写的那份，范围 2～8，缺省 4（当前文件与 `.log.1`～`.log.3`）。两个值只决定磁盘上的日志文件，`LiveLog` 为 0 时用不到，但照样读出来：安装脚本可以只改这两个值。
- 两个值的缺值、类型不对、`Parameters` 打不开都按缺省值，不写日志行；取值越界时写一行 `W`（写出值名、取值与范围）再按缺省值。理由：轮转的大小与份数决定留下的证据跨度，越界而不说明就按缺省值时，排障的人会以为改的取值生效了。
- 开发板上改这两个值的例子：`reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v LogFileMaxMB /t REG_DWORD /d 128 /f`，再运行 `pnputil /restart-device ACPI\RKCP3005\0` 重载驱动（`DriverEntry` 之后不再读）。改完看开机那一行 `log: live log file limit … bytes, keeping … file(s)`。
- `SavedLog` 写在持久状态键；该键由系统在服务建立时给出，驱动不拼路径。它打不开时写失败，只留内存环与日志文件。

## 日志行格式

```
[   33.999808] I cntfrq: QPC frequency 24000000 Hz, ...
```

- 行首方括号里是开机以来的秒与微秒，秒宽 5 位、右侧对齐，微秒 6 位（开发板实测）。
- 方括号后一个空格，再一个字符是级别，再一个空格，然后是消息。
- 消息全是 ASCII：经 ssh 传回的中文会乱码。
- 单行上限 512 字节，超长截断并保留结尾换行。
- 每行同时送 `DbgPrintEx`，前缀是 `rk3588gpu: `。
- 消息开头常有模块前缀，例如 `qai:`、`ddi:`、`power:`、`log:`；各级别行的含义见各模块的 `reference.md`。

| 级别 | 含义 |
|---|---|
| `D` | 调试细节 |
| `I` | 正常过程的关键节点 |
| `W` | 可以继续但要注意 |
| `E` | 失败 |

`E` 与 `W` 两个级别有两个用途：回归脚本把 `] E ` 行按白名单逐个对数，白名单外任何一条都判失败，`W` 行只计数；调度线程见到 `W`/`E` 就立即落盘。

## 日志文件

| 项 | 内容 |
|---|---|
| 路径 | 系统卷的 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`；驱动按全局名字空间的 `\GLOBAL??\C:\` 打开卷根 |
| 轮转后 | 同一目录的 `rk3588gpu-kernel.log.1`～`.log.<份数-1>`：轮转时最老的一份删除，其余依次改名为后一代，当前文件改名为 `.log.1`。缺省 4 份即 `.log.1`～`.log.3`；此前把份数调大留下的 `.log.4` 及以上不再被覆盖 |
| 目录 | 安装脚本创建，驱动不建目录 |
| 目录的访问控制 | 断开继承、属主 Administrators（`S-1-5-32-544`）、只留 SYSTEM（`S-1-5-18`）与 Administrators 两条带 (OI)(CI) 的完全控制；Users、Authenticated Users、Everyone 连读也不给。由安装脚本的 `Set-GpuLogDirAcl` 装（建目录之后逐级核对 `C:\rock5t`、`gpu`、`logs` 都不是重解析点，已有日志文件同样换表，最后读回目录的表核对上面几项）。理由：文件里有内核地址（例如 `RkgEscVmAllowed` 的拒绝行写 `process %p`），读它的都是管理员会话（ssh 进会话 0、控制台步骤由 `RunLevel Highest` 的计划任务运行）；驱动以内核句柄写文件，不核对访问权 |
| 读不出访问控制的已有文件 | 已有日志文件换表时报"文件已损坏、读不出"的（`ERROR_FILE_CORRUPT` 1392、`ERROR_DISK_CORRUPT` 1393，两者的说明都是 "... is corrupted and unreadable." [SDK: shared/winerror.h:9403]），保留原表、跳过，安装照常进行。每个文件写一行 `WARN: log directory ACL: skipped the unreadable log file <路径>: win32 1392 ERROR_FILE_CORRUPT (Method failed with unexpected error code 1392.); it keeps its old ACL`，摘要行写 `<n> unreadable file(s) skipped`。理由：这样的文件谁都读不到内容（开发板实测：`Get-Content`、`Get-Acl`、`Move-Item` 对它都报 `Method failed with unexpected error code 1392.`），不会经它泄露日志，只能修盘处理，不应挡住驱动安装。其余错误（拒绝访问等）与目录本身设不上照旧停止安装。错误码先取异常 `HResult` 的低 16 位（`0x8007xxxx` 时），否则取消息里 `unexpected error code <n>` 的数字（`Get-GpuLogFileAclVerdict`）。`install-resident.ps1 -DryRun` 只读列出真装时会跳过的文件，每个一行 `would skip the unreadable log file <路径>: win32 1392 ERROR_FILE_CORRUPT (<原文>)` |
| 路径的限制 | `rock5t`、`gpu`、`logs` 三级目录与文件本身都不能是重解析点（目录联接、符号链接、挂载点），文件不能有别的硬链接；任一条不满足时驱动不打开文件，只写内存环 |
| 打开方式 | 追加写、写穿、允许别的读与写，不共享删除 |
| 内容 | 从上一次打开时的位置接着写，不是每次重写 |
| 文件落后环多少 | 环里没落盘的内容到 128 KB 就落一次（固定阈值，不随环大小变），另有每秒一次的定时写入，因此文件最多落后半秒到一秒的日志 |
| 轮转时机 | 文件到上限就轮转（`LogFileMaxMB`，缺省 64 MiB），最多超过阈值一轮落盘的量；改名失败时接着写原文件，每多 1 MiB 再试一次 |
| 记号行 | `--- rk3588gpu: log rotated, ...` 与 `--- rk3588gpu: ... log bytes overwritten ...` 两行不带时间和级别 |

两条记号行不是 `[时间] 级别 ` 格式，按行数截段的脚本不会把它算成 `E`/`W` 行。

`overwritten` 记号行总在行首：写它之前看文件里上一个字节是不是换行，不是就在记号前补一个换行。环被覆盖时最老的内容可能停在一行中间，不补的话记号会黏在那半行后面，例如 `D pg update: process FFFF8A88436CB6--- rk3588gpu: 13037 log bytes overwritten ...`（开发板实测），按行截段的脚本会把这一行识别成 `D` 行。

文件句柄不允许别人删除，因此文件开着时用户态改不了名。安装脚本另有一条上限：文件超过 8 MB 且驱动没开着时，改名为 `rk3588gpu-kernel.<时间戳>.log`。

## 读环的入口

| 入口 | 用法 |
|---|---|
| Escape 与 IOCTL `GET_LOG`（`0x801`） | 读内存环里的日志文本；输入、输出的字段与单次文本上限见[诊断类 Escape 的 0x801 GET_LOG](../diag-escapes/reference.md#0x801%20GET_LOG) |
| 状态查询里的 `RK3588GPU_STATE_F_LIVELOG` | 文件是否打开 |
| `GpuLogTotal` | 当前结尾位置，从 0 开始递增，不回绕 |
| `RkgDxgkCollectDbgInfo` | 环尾不超过 16 KiB 与系统给的缓冲较小的那个；只填 `pExtension` 的 `BucketingKey` 与 `CurrentDmaBufferOffset` |

起点早于环里最老内容时，差额按被覆盖的字节数返回。

读环在 `PASSIVE_LEVEL` 时先拷进驱动自己的 64 KiB 非分页暂存区，放锁后再写调用者的缓冲；调用者的缓冲可以是分页内存。

一次 `GET_LOG` 最多回 64 KiB 文本：`GpuLogRead` 一次只从环里取 64 KiB，其余按返回的 `Next` 接着读。`gpudiag log` 每次取 64 KiB、最多 64 轮，一轮 `-All` 能读完 4 MB，2 MB 的环一次读得完。

## 读日志的工具

| 工具 | 用法 |
|---|---|
| `gpudiag log` | 缺省经 `GET_LOG` 打前一次之后的新内容，位置存在 `<LogDir>\.logpos`；`-All` 从最老处开始，`-Tail n` 只打末尾，`-Follow` 持续跟 |
| `gpudiag log -Saved` | 直接读服务键的子键里的 `SavedLog`（驱动写在持久状态键，参数键里没有），设备不在时也能用 |
| `gpudiag log -Kernel` | 直接读日志文件尾部，按允许删除的方式打开，不阻塞轮转 |
| `tools/recover.sh` | 停止响应或蓝屏后取文件最后 60 行 |
| `tools/board/startfail.ps1` | 启动失败实验后把 `SavedLog` 存成 `savedlog.txt` |
| `tools/fetch-logs.ps1` | 打包时带上日志文件 |

## 限频的行

按提交、围栏、中断频率出现的 `D` 行不再每次都写。理由：文明 6 加载时这些行占内核日志的大半，64 MiB 一份最快 56 秒写满，4 份只覆盖约 10 分钟，崩溃前的证据很快被轮转掉。

- 判断写成宏，在 `driver/rk3588gpu.h` 里与 `GpuLog` 放在一起：`GPU_LOG_EVERY`（1024）与 `GpuLogSampled(Nth, First)`。`Nth` 是这一类事件的累计次数（`InterlockedIncrement` 的返回值，从 1 起）。前 `First` 次都写，之后每 1024 次写一行；按 `ULONG` 比较，计数回绕成负数之后仍每 1024 次一行。
- 原来"前 32 次 `I`、之后 `D`"的行，保留前 32 次的 `I`，之后每 1024 次一行 `D`。原来每次都写 `D` 的行，改成第 1 次与每 1024 次一行。
- 每一行带这一类事件的累计数 `#n`，省掉的行只计数。前面的原文不改，新加的计数只追加在行尾，按前缀找行的脚本照样认得。
- 同一处的反常情形照常每次都写，不经限频：执行数不等于记录数、有拒绝、TLB 失效没做成、重提交、AS 命令失败、带别的位的固件事件。
- 间隔取 1024：游戏负载下这些事件每秒 100～500 次，每 64 次一行仍有每秒几行；1024 与显示输出每帧一次的行同一口径，每处每 2～10 秒一行。

| # | 行的开头 | 源（函数） | 首写 | 行尾计数 | 照常每次写的情形 |
|---|---|---|---|---|---|
| 1 | `hwq: submit to hw queue %p (group %u cs %u): … staged (submit #n)` | `hwq_exec.c`（`RkgHwqSubmitToQueue`） | 前 32 次 `I` | `submit #n`（`RkgHwqSubmits`，原有） | 无 |
| 2 | `hwq: submit to system context hw queue %p: … paging table executed inline on the CPU (system submit #n)` | `hwq_exec.c`（`RkgHwqSubmitToSystemQueue`，内联） | 前 32 次 `I` | `system submit #n`（`RkgHwqSysSubmits`，原有；与第 3 处共用） | 无 |
| 3 | `hwq: submit to system context hw queue %p: … command table copied (%u bytes), %ld staged (system submit #n)` | `hwq_exec.c`（`RkgHwqSubmitToSystemQueue`，暂存） | 前 32 次 `I` | 同上 | 无 |
| 4 | `hwq: progress fence %llu -> group %u CSG %ld CS %u: … (push #n)` | `submit.c`（`RkgQueuePushLocked`） | 前 32 次 `I` | `push #n`（`RkgHwqPushes`，原有） | 无 |
| 5 | `sched: fence %u -> group %u CSG %ld CS %u: … (push #n)` | `submit.c`（`RkgQueuePushLocked`，软件调度） | 前 32 次 `I` | `push #n`（`WStat.Pushed`，原有） | 无 |
| 6 | `ddi: submit fence %u: %u queue submission(s), … (#n)` | `ddi_submit.c`（`RkgSubmitUserLogQueued`） | 每个上下文前 32 次 `I` | `#n`（按上下文的 `C->Submits`，与同一提交的 `ddi: submit fence %u context %p (group %u, #n)` 行同一个数） | 无 |
| 7 | `hwq: system context submit fence %llu: %u/%u paging record(s) executed on the CPU, … (submissions with a stale TLB so far: %ld; run #n)` | `hwq_exec.c`（`RkgHwqRunPagingTable`） | 第 1 次 | `run #n`（函数内的 `RunNth`） | 执行数不等于记录数、有拒绝、有 TLB 失效没做成 |
| 8 | `hwq: executed no-group context submissions on %u queue(s) (round #n)` | `hwq_exec.c`（`RkgHwqRunSystemSubmits`） | 第 1 次 | `round #n`（`RkgHwqSysRounds`，执行过无组提交的轮数） | 无 |
| 9 | `ddi: paging fence %u: %u/%u record(s) executed, …%s (paging run #n)` | `ddi_submit.c`（`RkgDxgkSubmitCommandVirtual`，软件调度的分页包） | 第 1 次 | `paging run #n`（`RkgDdiPagingRuns`） | 执行数不等于记录数、有拒绝、有 TLB 失效没做成、重提交 |
| 10 | `pg update: process %p vm %u AS%ld LOCK/UNLOCK [%llx, +%llx): 0x00000000 (flush #n)`（`flush_tlb` 记录同样写法） | `paging.c`（`RkgPgAsFlush`） | 第 1 次 | `flush #n`（`RkgPgAsFlushOk`，只数成功） | AS 命令失败（`E`）、MMU 跳过、TLB 失效没做成：原文照写，不带计数 |
| 11 | `glb: events 04000000 (req %08x ack %08x), GLB_IDLE acked (idle ack #n)` | `iface.c`（`GpuIfaceGlbEvents`） | 第 1 次 | `idle ack #n`（`GpuGlbIdleAcks`，只数只带 `GLB_IDLE` 的事件） | 事件带别的位：原文照写，不计数 |
| 12 | `sched: focus present: yield check #%ld found nothing to rotate (…) (skip #n)` | `group.c`（`RkgSchedBindWaitingLocked`） | 第 1 次 | `skip #n`（`FocusSkipped`，原有，原来没写出） | 无 |
| 13 | `submit: fence %u on wddm group %u queued (not bound yet; …) (queued submit #n)` | `submit.c`（`RkgSchedLogQueued`，调用方 `RkgWddmSubmit`） | 第 1 次 | `queued submit #n`（`RkgSchedQueuedSubmits`，与第 14 处共用） | 无 |
| 14 | `submit: fence %u on wddm group %u queued on CSG %ld%s (queued submit #n)` | 同上 | 第 1 次 | 同上 | 无 |
| 15 | `hwq: signal_monitored_fence #%u from %s %p submission %llu: %llu written at %llx (…) (write #n)` | `hwq.c`（`RkgHwqFenceRecExecute`） | 第 1 次 | `write #n`（`RkgHwqFenceRecWrites`；行首的 `#%u` 是登记槽号，不是累计数） | 重放与栅栏已到位两行另写，照常每次写 |

不限频的行：

| 行 | 源 | 为什么不限频 |
|---|---|---|
| `alloc … created/open/close/destroy/freed` | `alloc.c` | GPU 地址占用按这几行逐行重建（文明 6 建 126 MiB 堆时取不到 GPU 地址的问题就是靠这几行定因的） |
| `pg upd#… queued` 与 `pg upd#… immediate`，及其后的 `pte[…]` | `paging.c`（`RkgPgLogUpdate`） | 同上；`pte` 行是同一条页表更新记录的内容，`tools/run-stage2-t4b-mem.ps1` 按 pa 逐行比对 |
| `ddi: submit fence %u context %p (group %u, #n) …`、`retire: DMA_COMPLETED fence …` | `ddi_submit.c`、`submit.c` | `docs/vulkan/wsi/hdr/board-checks.psd1` 按包核对 fence、上下文、组与时刻 |
| `hwq: kernel fence #n: write …` | `hwq.c` | `docs/kmd/hw-scheduling/suspend-reset/board-checks.psd1` 逐条读 |
| 有组队列的内核栅栏行、GDI 上下文队列的提交行、GDI 包里栅栏记录的执行行 | `hwq.c`、`hwq_exec.c` | 游戏负载下 0 行，与上一行同一族，整体不动 |
| 呈现记录 `hwq: submit to hw queue … (present record #n, submit #n)` | `hwq_exec.c` | 已是前 32 次加每 256 次 |
| `irq gpu …`、`irq job …`、`irq mmu …` | `hw.c`（`GpuIrqLogAllow`） | 已按每秒 16 行限过，下一秒补一行省略数 |
| 空提交、环满等反常行，全部 `W`/`E` 行 | 各处 | 很少，或属于反常 |

怎样取总数：

- 限频行里的 `#n` 是这一类事件的累计数，窗口内首末两行 `#n` 之差就是窗口里的事件数。硬件调度路径（第 1～4、7、8 处）的总数只有采样行的 `#n`。
- 软件调度的 `WStat` 计数：周期写的 `sched counts (persist)` 行（`submit.c` 的 `RkgWStatLog`，有变化时最多每秒一行）与停机时那一行里的 `submit`、`pushed`。
- 分页诊断计数 `executed`、`as_flush`、`as_flush_fail`（`driver/wddmif.h` 的 `RKG_PGC`）：StopDevice 开头由 `ddi.c` 的 `RkgDiagLogCounters` 打出（调用点 `device.c` 的 `RkgDxgkStopDevice`），`executed` 另进 Escape `0xE01`。

## 本模块自己写的日志行

| 日志行 | 级别 | 含义 |
|---|---|---|
| `log: cannot open the live log file C:\rock5t\gpu\logs\rk3588gpu-kernel.log: status 0x… at path component '<名字>'[ (<说明>)]; ring buffer only` | W | 文件打不开，只写环。`<名字>` 是失败的那一级：`C:\`、`rock5t`、`gpu`、`logs` 或 `rk3588gpu-kernel.log`。`0xC000050B` 表示这一级是重解析点，`0xC0000265` 表示文件有别的硬链接，这两种带一句说明。同一个失败码在同一级只写第一次 |
| `log: write to the live log file failed (status 0x…)` | W | 写失败，文件已关，下次落盘再试开 |
| `log: live log file limit N bytes, keeping M file(s) (Parameters\LogFileMaxMB = X, Parameters\LogFilesKeep = Y)` | I | 开机时（`GpuLogInit`）写一行当前的取值：`N` 是单份上限的字节数，`M` 是保留份数，`X`、`Y` 是注册表里的取值（缺值时就是缺省值本身） |
| `log: Parameters\LogFileMaxMB = N is out of range (8 to 512 MiB); using 64 MiB` | W | 注册表的取值越界，改用缺省值 |
| `log: Parameters\LogFilesKeep = N is out of range (2 to 8); using 4` | W | 同上 |
| `log: rotated at N bytes (limit M, keeping K file(s)): previous file renamed to rk3588gpu-kernel.log.1; reopen 0x…` | I | 轮转成功：`N` 是改名前的长度，`M` 是单份上限，`K` 是保留份数 |
| 上一行末尾另有 `; N earlier attempts failed (last 0x…)` | I | 轮转成功，之前有 N 次改名失败（失败行只写了第一行） |
| `log: rotation at N bytes failed at generation A to B (rename status 0x…, reopen 0x…); still appending, next attempt at M bytes (limit L, keeping K file(s)); N failure(s) of this status so far` | W | 删除或改名失败，接着写原文件。`A` 是失败那一步的来源代、`B` 是目标代：来源 0 表示当前文件，目标 0 表示删除（例如 `3 to 0` 是删除 `.log.3`）。`M` 是下一次的阈值，同一个失败码只写这一行 |
| `log: PsCreateSystemThread failed 0x…; the file is only written at risk points` | W | 落盘线程建不起来，退回只按风险点落盘 |
| `log: ObReferenceObjectByHandle(thread) failed 0x… (thread stopped and waited for)` | W | 无法获得落盘线程的对象，已把它停掉 |
| `log: the persist thread did not exit in N ms; the live log file stays open` | W | 关文件前等落盘线程退出超时，文件不关（下次再试） |
| `log: the previous persist thread has exited (its stop timed out at RemoveDevice): starting a new one` | I | 设备再次添加后，上一次等退出超时的落盘线程已经退出：放掉它的引用、新建一个 |
