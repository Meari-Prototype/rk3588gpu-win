# 内核日志的排障

本文件按“现象 → 原因 → 怎么查 → 处理”列日志本身的问题。日志内容里查到的驱动问题是别的模块的事，按消息前缀去对应模块的 `troubleshooting.md`。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `W log: cannot open the live log file …: status 0x… at path component '<名字>'`，之后只有环、没有文件 | 目录不存在、没有写权限，或文件被独占 | 看 `C:\rock5t\gpu\logs\` 是否存在；看回码，`0xC0000034` 是这一级不存在，`0xC0000022` 是权限；`<名字>` 是失败的那一级 | 目录由安装脚本创建，重新运行安装脚本；驱动不建目录 |
| 上一行的回码是 `0xC000050B`，并带 `it is a reparse point` | `<名字>` 这一级是目录联接、符号链接或挂载点。驱动以内核权限写文件，不跟随重解析点 | `fsutil reparsepoint query <路径>` 看这一级指向哪里；查是谁建的 | 删掉这一级的联接，改成普通目录，重新运行安装脚本。日志目录不能放在联接后面 |
| 上一行的回码是 `0xC0000265`，并带 `more than one hard link` | 日志文件还有别的硬链接，追加会写进另一个名字下的文件 | `fsutil hardlink list C:\rock5t\gpu\logs\rk3588gpu-kernel.log` | 删掉这个文件，驱动下一次落盘时新建 |
| 同一条打不开的警告只出现一次 | 同一个失败码在同一级只警告一次，避免每行都刷；失败码或失败的那一级变了会再写一行 | 符合预期 | 无需处理 |
| `W log: write to the live log file failed (status 0x…)` | 磁盘满、介质错误、文件被删 | 看剩余空间与文件是否还在 | 腾空间；文件已关，下一次落盘会自动重开 |
| 日志文件不存在，或文件内容停在很早的一行 | `LiveLog` 为 0（发行缺省就是 0，安装脚本应在设备启动之前写 1），驱动只写内存环、不开文件 | `reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v LiveLog`，期望 `0x1`；`gpudiag log` 仍能读到环里的内容 | 装的是发行包又没有人写这个值：重新运行安装脚本（`install-gpu.ps1` 与 `install-resident.ps1` 在装驱动之前写 1）；手写成 `REG_SZ` 不算，要 `REG_DWORD`；改完重载驱动 |
| 安装日志里有 `WARN: log directory ACL: skipped the unreadable log file <路径>: win32 1392 ERROR_FILE_CORRUPT (...)` | 日志目录里这个文件已损坏，读不出访问控制，安装脚本保留它的原表、跳过它，其余文件照常换表，安装照常进行 | `Get-Acl -LiteralPath <路径>` 与 `Get-Content -LiteralPath <路径>` 都报 `Method failed with unexpected error code 1392.`。卷不一定标记为脏：开发板实测有这样一个文件时 `fsutil dirty query C:` 仍是 `Volume - C: is NOT Dirty` | 不急于处理：只有这一个文件保留原表，其余已有文件（含 `rk3588gpu-kernel.log`）照常换表，之后建出的日志文件继承目录的表。用 `chkdsk` 修盘后删掉这个文件 [推断]；下次运行安装脚本时摘要行的跳过个数应为 0 |
| 日志目录里普通用户读得进去，或 `logs` 是一个目录联接 | 安装脚本收表之前建的目录，或有人把目录换成了联接 | `icacls C:\rock5t\gpu\logs` 看是不是只有 SYSTEM 与 Administrators 两条、继承是否断开；`fsutil reparsepoint query C:\rock5t\gpu\logs` 看是不是联接 | 重新运行安装脚本（`Set-GpuLogDirAcl`。联接的那一级会被拒绝并写出是哪一级，要人工改成普通目录） |
| 文件落后环半秒到一秒 | 正常：落盘线程每秒定时写入一次，环里没落盘的内容到 128 KB 也落一次 | 看 `gpudiag log` 与 `log -Kernel` 的末尾时间戳差 | 无需处理 |
| `W log: rotation at N bytes failed at generation A to B (…); still appending, next attempt at M bytes …` | 有别的句柄没带 `FILE_SHARE_DELETE` 打开着要改名的那一代文件，删除或改名做不了 | 看回码，`0xC0000022` 是有人开着这个文件；`A`、`B` 说明卡在哪一步：`B` 为 0 是删除 `.log.<A>`，`A` 为 0 是把当前文件改名为 `.log.1`；M 是下一次的阈值 | 关掉占用者；驱动每多 1 MiB 再试一次，同一个失败码只写这一行 |
| 轮转在超过上限之后才发生 | 正常：判断在写一块之前做，一轮落盘最多转一次，文件最多超过阈值一轮落盘的量 | 看 `log: rotated at …` 那一行的字节数与 `limit`、看开机那一行 `log: live log file limit …` 的上限（缺省 67108864）；两者之差不到一轮落盘的量（压力下约几百 KB） | 属正常路径 |
| 文件长到几百 MB、几 GB 也不轮转 | 当次的落盘不允许轮转：`GpuLogPersistIfOpen` 与置了 `mNoOpen` 的路径都不轮转 | 1）看文件大小与 `.log.1` 的修改时间；2）文件里搜 `log: rotated at`，只有一条且时间很早；3）文件里没有 `W log: rotation at … failed`（失败也会写一行） | 确认配额设置（`mNoOpen` 只在 D0 恢复期间短暂置位）；正常路径下文件不超过单份上限（缺省 64 MiB）加一轮落盘的量，`.log.1` 的修改时间在最近一次写日志的期间 |
| 文件里出现 `--- rk3588gpu: N log bytes overwritten before they reached the file` | 环里最老的内容在落盘前被覆盖：落盘线程没启动（见上面两条 `W`），或日志写入量大于磁盘写入速度 | 看文件里有没有 `log: PsCreateSystemThread failed`；比同一时段的日志量与落盘频率 | 正常情况下不该出现：没落盘的内容到 128 KB 就落一次，另有每秒一次的定时写入。仍出现时减小日志量，并确认 `LiveLog` 为 1、文件可写 |
| `W log: PsCreateSystemThread failed 0x…` | 系统线程建不起来（资源不足） | 看回码；同一时段只有按风险点落盘 | 重启设备或重载驱动；没有线程时文件只按风险点更新 |
| `W log: the persist thread did not exit in N ms; the live log file stays open` | 关文件时落盘线程卡在一次写里，5 秒没退出 | 看下一次设备启动后文件是否还在长 | 文件句柄留给线程，下一次关文件再试；这期间轮转做不了 |
| 记号行黏在一行消息后面，例如 `… process FFFF8A88436CB6--- rk3588gpu: 13037 log bytes overwritten …` | 写记号的路径没有在行首补换行 | 看记号是不是自成一行 | 记号前会补换行，总在行首；还黏着说明运行的不是当前驱动 |
| `gpudiag log -Saved` 报 `no SavedLog` | 设备没走过停机或失败路径；服务键路径太长；调用时不在 `PASSIVE` | 看有没有 `remove device`、`StopDevice` 一类行；看设备是否正常在线 | 用 `gpudiag log` 或 `log -Kernel` 取；`SavedLog` 只在特定路径写 |
| 停止响应或蓝屏后文件里没有最后一步 | 那一步在高于 `DISPATCH_LEVEL` 的上下文；或调用者没在风险点前落盘 | 看最后一行是哪一步，对着代码找下一个动作 | 在风险点前加落盘调用；中断里只改计数 |
| 某个 fence 的 `hwq: submit to hw queue …`、`(push #N)`、`submit: fence … queued`、`paging record(s) executed` 一类行找不到，前后只隔很久才有一行，行尾带 `#n` | 正常：按提交、围栏、中断频率出现的 15 类 `D` 行限频，首次（或前 32 次）与每 1024 次才写一行，省掉的只计数（`rk3588gpu.h` 的 `GpuLogSampled`） | 看两条采样行行尾的 `#n` 之差，就是这段时间的事件数；清单与怎样取总数见 [reference.md](reference.md) 的“限频的行” | 无需处理。反常情形（执行数不等于记录数、有拒绝、TLB 失效没做成、重提交、AS 命令失败、带别的位的固件事件）照常每次写；`alloc …` 与 `pg upd#…` 行按原频率照写 |
| 时间戳与实际时间对不上 | 时间是开机以来的时间，不是日期时间 | 与开机时刻相加 | 换算，不与事件日志的时间直接比 |
| 日志目录里同时有 `.log.1` 与 `rk3588gpu-kernel.<时间戳>.log` | 一个是驱动轮转，一个是安装脚本在驱动未运行时改名 | 看文件时间与首行记号 | 两者都正常，取最新的看 |
| 日志目录里只有 `.log.1`，没有 `.log.2`、`.log.3`；上一次开机的日志仍会被覆盖 | `LogFilesKeep` 是 2（或取值越界被夹回缺省值之前写成了 2），只保留当前文件与一份旧文件 | 看开机那一行 `log: live log file limit … bytes, keeping … file(s)` 的份数；`reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v LogFilesKeep` | 按需要把份数改成 3～8（与 `LogFileMaxMB` 一起决定留下的证据跨度），改完重载驱动 |
| 开机日志里有两行 `W log: Parameters\LogFileMaxMB = N is out of range …` 或 `… LogFilesKeep = N is out of range …` | 注册表的取值越出了范围（大小 8～512 MiB，份数 2～8），驱动按缺省值走 | 看那一行写出的值名、取值与范围，随后那一行 `live log file limit` 就是实际生效的值 | 改成范围内的值再重载驱动；不改也能用，按缺省值 64 MiB 与 4 份 |
| 蓝屏 `0xD1`，栈里是 `GpuLogCopyOut` ← `GpuLogRead` ← `RkgEscDiag`/`RkgLogEscape`，当前进程是读日志的工具 | 旧代码在自旋锁内（IRQL 2）直接写调用者的缓冲；诊断 Escape 的 `GET_LOG` 缓冲由 dxgkrnl 分配，页可以处于 `Transition`，在 IRQL 2 上写它缺页 | 看转储的 bugcheck 参数（第 2 个是 2、第 3 个是 1），用 `!pte` 查目标地址：PTE 显示 `not valid` 与 `Transition` | 当前驱动在 `PASSIVE_LEVEL` 时锁下只写非分页暂存区、放锁后再写调用者的缓冲；仍蓝屏说明运行的不是当前驱动 |
| `GET_LOG` 一次回的文本比请求的少，最多 64 KiB | `GpuLogRead` 一次只从环里取 64 KiB，其余按 `Next` 接着读 | 看 `Next` 与日志结尾的差 | 正常：按 `Next` 循环读，`gpudiag log` 每次取 64 KiB |
