# 内核日志的设计

本文件写三个微模块怎样配合：内存环、写穿文件、轮转与停机留存。接口与开关见 [reference.md](reference.md)。

## 概述

`driver/log.c` 持有一块 2 MB 的静态环、一个日志文件句柄与一个落盘线程。写日志的函数只访问环：把整行环形拷进去并推进累计字节数 `mTotal`，环里没落盘的内容到 128 KB 时置位一个事件。落盘线程和风险点的调用把 `[mPersisted, mTotal)` 的一段追加进文件。停机时把环尾 16 KiB 写进注册表。

| 对象 | 大小与位置 | 归属 |
|---|---|---|
| `mRing` | 2 MB 静态数组，2 的幂 | 驱动映像内的静态内存，不用分配 |
| `mReadStage` | 64 KiB 静态数组 | 读环的暂存区：持 `mLock` 时只写它，放锁后再写调用者的缓冲 |
| `mReadMutex`、`mReadMutexReady` | `KMUTEX` 与就绪标志 | 串行使用 `mReadStage`；`GpuLogInit` 里初始化 |
| `mTotal` | 累计写入字节数 | 环里有效内容是 `[mTotal − 2 MB, mTotal)` |
| `mLock` | `KSPIN_LOCK` | 保护 `mRing`、`mTotal`、`mPersisted`、`mPersistMark` 的读写 |
| `mFile` | 落盘文件的句柄 | 只在 `mFileMutex` 下改 |
| `mPersisted` | 已写进文件的流位置 | 只在 `mFileMutex` 下改，读时短暂持 `mLock` |
| `mFileBytes`、`mRotateAt` | 当前文件长度、下一次轮转的阈值 | 只在 `mFileMutex` 下改；轮转成功后阈值回到 `mRotateLimit`，改名失败后往后推 |
| `mRotateLimit`、`mRotateKeep` | 单份文件的上限与保留份数 | `GpuLogInit` 里按 `Parameters\LogFileMaxMB` 与 `LogFilesKeep` 设一次，之后只读；越界的取值在那里夹回缺省值 |
| `mFileLineStart` | 文件里上一个字节是不是换行 | 只在 `mFileMutex` 下改；决定 `overwritten` 记号前补不补换行 |
| `mDriverObject`、`mServicePath` | 驱动对象（两处注册表键的位置由系统按它给出）与服务键本身的路径副本（读 `ImagePath` 用） | `GpuLogInit` 之后只读 |
| `mNoOpen` | 原子量 | 任意线程读写，置位期间不打开文件 |
| `mPersistEvent`、`mPersistStop`、`mPersistReady` | 两个通知事件与就绪标志 | 写日志的函数只置位 `mPersistEvent`，`GpuLogClose` 置位 `mPersistStop` |
| `mPersistThread` | 落盘线程对象 | 建在 `mFileMutex` 下；停之前先置 `mClosed`（同一把锁）定序。`RemoveDevice` 等线程退出超时时引用保留；之后每次要建线程时以 0 超时查一次这个对象，线程已退出就放掉引用、新建一个，还在退出就照旧用它 |
| `mClosed` | `GpuLogClose` 已执行过的标志 | 置上之后不再建落盘线程；与建线程同一把锁。`AddDevice` 调 `GpuLogReopen` 清掉：驱动映像没有卸载、设备再次添加时落盘线程照常重建 |
| `mLastWarnAt` | 最近一行 `W`/`E` 的行首流位置加 1（0 表示还没有） | `GpuLogWrite` 写入时在 `mLock` 下记；`GpuLogScanNew` 只读它 |
| `mPersistMark` | 前一次叫醒落盘线程时的 `mTotal` | `mLock` 保护；把叫醒限成每 128 KB 一次 |
| `mInitTime` | `GpuLogInit` 的时刻（100 ns） | 建落盘线程的最早时刻用它算 |

环是静态数组、非分页内存：任何 IRQL 都能读，中断上下文不用分配。读环用的暂存区 `mReadStage` 同样是静态、非分页的。

## KMD-DIAG-KLOG-RING 环与写一行

当调用者写一行日志时，`GpuLogWrite` 按以下顺序处理。

| 顺序 | 发生什么 |
|---|---|
| 1 | IRQL 高于 `DISPATCH_LEVEL` 时直接返回，什么都不记 |
| 2 | 取 `GpuNow100ns()`，按 `[秒.微秒] 级别 空格` 拼前缀 |
| 3 | 按调用者的格式串填消息，超长截断，留 1 字节给换行；单行上限 512 字节 |
| 4 | 结尾没有换行就补一个 |
| 5 | 同一行再送 `DbgPrintEx`，前缀是 `rk3588gpu: `，调试器和 DbgView 可见 |
| 6 | 持 `mLock` 把整行环形拷进 `mRing`，推进 `mTotal` |
| 7 | 环里没落盘的内容到了阈值就置位 `mPersistEvent`，只发信号 |

第 2 步的时间来自 `KeQueryInterruptTimePrecise`，是开机以来的时间，不是日期时间。

第 7 步只置位事件，不落盘、不分配：本函数在任何不高于 `DISPATCH_LEVEL` 的上下文里都会被调，`KeSetEvent` 是这一步唯一允许的动作。

读取有三个入口：`GpuLogRead` 从 `*From` 拷最多 `min(OutLen, 64 KiB)` 字节并回写新的结尾，起点早于环里最老内容时把差额回给调用者；`GpuLogTotal` 报当前结尾位置；`GpuLogFileOpen` 报文件是否打开。`GpuLogScanNew` 判断 `[From, 结尾)` 里有没有写入过级别为 `W`/`E` 的行：持 `mLock` 只读结尾与 `mLastWarnAt` 两个数，判定在纯函数 `GpuLogWarnSince`（`driver/logring.h`），不逐字节扫环、不读文件、不分配。两次调用之间写入量可达环的大小，逐字节扫时各 CPU 上的 `GpuLogWrite`（含 DPC）都会在同一把锁上自旋。

`GpuLogRead` 持 `mLock` 时只把内容拷进非分页的 `mReadStage`，放锁后再写调用者的缓冲。原因：`mLock` 是自旋锁，持锁期间 IRQL 是 `DISPATCH_LEVEL`，而调用者的缓冲可以是分页内存——诊断 Escape 的 `GET_LOG` 收到的是 dxgkrnl 分配的内核缓冲，其中的页可以处于 `Transition`（已从工作集移出）。在 `DISPATCH_LEVEL` 上写这种页要等换页，系统报 `0xD1`（`DRIVER_IRQL_NOT_LESS_OR_EQUAL`）。`mReadMutex` 把不高于 `APC_LEVEL` 的读环调用串起来（`APC_LEVEL` 也能等 `KMUTEX`），保证 `mReadStage` 同时只被一个调用使用；高于 `APC_LEVEL` 的调用不经过暂存区，调用者必须给非分页缓冲。`DxgkDdiCollectDbgInfo` 与 `CollectDiagnosticInfo` 因此各自先用非分页暂存区，再从暂存区写系统缓冲。

## KMD-DIAG-KLOG-FILE 落盘与轮转

落盘只在 `PASSIVE_LEVEL` 做，全程持 `mFileMutex`，因此同一时刻只有一个落盘在运行。

| 触发 | 谁调 | 条件 |
|---|---|---|
| 风险点 | 各模块调 `GpuLogPersist` | 每个风险点之前；文件没开会打开 |
| 风险点，不新开文件 | 关机、拆除调 `GpuLogPersistIfOpen`；调度线程仅在落盘线程尚未建立时调 | 文件已开才写 |
| 整卡运行时电源切换：只叫醒落盘线程 | 切换工作项在温断电、温重启前后调 `GpuLogDeferSyncEnter` / `GpuLogDeferSyncLeave`（`driver/gpu_rtpm.c` 的 `gpuRtpmDo`） | 期内本线程的 `GpuLogPersist`、`GpuLogPersistIfOpen` 在落盘入口改调 `GpuLogPersistAsync` 后返回，不拿 `mFileMutex`；落盘线程不在时什么都不做；逐步落盘打开时、别的线程、失败分支出期之后照常同步。理由与读数见[运行时电源的设计](../../power/runtime-pm/design.md)"温重启的耗时" |
| 环快满 | `GpuLogWrite` 置位 `mPersistEvent` | 没落盘的内容到 128 KB（固定值，不随环大小变），且距前一次叫醒又新写 128 KB |
| 每秒定时写入 | 落盘线程自己 | 每 1 s 醒一次，醒来调一次 `GpuLogPersistWorker(FALSE, TRUE)` |
| 见 `W`/`E` 行 | 调度线程每轮 | 有 `W`/`E` 立即，否则每秒一次。落盘线程运行时，调度线程只调 `GpuLogPersistAsync` 置位 `mPersistEvent`，不访问文件；落盘线程尚未建立（驱动加载后约 10 s 内）时才同步调 `GpuLogPersistIfOpen`（判定 `RkgSchedPersistPlan`，`driver/hwq_calc.c`） |

一次落盘做什么：

| 顺序 | 发生什么 |
|---|---|
| 1 | `LiveLog` 为 0、互斥量未初始化、IRQL 不是 PASSIVE 时直接返回；当前线程在推迟期内且逐步落盘没开时只叫醒落盘线程就返回（`GpuLogPersistDeferred`，不拿 `mFileMutex`） |
| 2 | 落盘线程未创建、且距 `GpuLogInit` 已过 10 s 时建它 |
| 3 | 文件没开且允许打开时打开（逐级打开，见下文"打开日志文件的路径核对"）；打不开时同一个失败码在同一级只记一次 `W`，之后只写环 |
| 4 | 本次加载后第一次打开：从环里最老的内容开始写 |
| 5 | 打开时就已超过阈值：先轮转再写 |
| 6 | 循环：取 `[mPersisted, mTotal)` 的一段（每块 64 KiB）写文件尾部，推进 `mPersisted`；拷块时持 `mLock`，写文件时不持 |
| 7 | 环里已被覆盖的字节数记一行 `overwritten` 记号进文件，记号总在行首 |
| 8 | 每写一块之前判一次轮转（一轮最多一次），到阈值就关文件、删除最老的一份、其余依次改名为后一代、重开 |
| 9 | 写完刷缓冲，把阈值重新从“已落盘的位置”起算 |
| 10 | 打不开文件、写失败、轮转三类结果在锁外记日志；轮转的计数在锁内更新 |

文件关过再打开时 `mPersisted` 不回到环的最老位置：再写一遍已落过盘的一个环没有意义。

### 打开日志文件的路径核对

驱动用 `ZwCreateFile` 以内核权限打开日志文件，系统不按调用者核对访问权。路径上任何一级由普通用户控制时，驱动会替他在别的目录里建文件、追加内容或覆盖文件。`GpuLogOpenNoReparse` 因此自己核对路径的每一级，首次打开、轮转时以 DELETE 打开与轮转后的重开都经过它：

| 顺序 | 做什么 | 防什么 |
|---|---|---|
| 1 | 按 `\GLOBAL??\C:\` 打开卷根 | 风险点的落盘可能在用户进程的线程里执行；`\??\` 在那里先查该登录会话自己的设备名映射，会话里可以把 `C:` 另指到别处 `[推断]` |
| 2 | `rock5t`、`gpu`、`logs` 三级目录逐级相对上一级的句柄打开，带 `FILE_OPEN_REPARSE_POINT`，再读属性；带 `FILE_ATTRIBUTE_REPARSE_POINT` 就以 `STATUS_REPARSE_POINT_ENCOUNTERED` 拒绝 | `C:\` 之下缺省允许普通用户建子目录，日志目录可能先于安装脚本被建成指向系统目录的目录联接 |
| 3 | 文件相对 `logs` 的句柄打开，同样带 `FILE_OPEN_REPARSE_POINT` 并核对属性 | 文件名本身是符号链接 |
| 4 | 读文件的硬链接数，多于 1 就以 `STATUS_TOO_MANY_LINKS` 拒绝 | 文件名是另一个文件的硬链接，追加会写进那个文件 |

- 每一级用的是上一级的句柄，不是路径：句柄指向核对过的那个目录，核对之后目录被改名或换成联接不影响已经取得的句柄。
- 轮转改名的目标只给文件名（`rk3588gpu-kernel.log.1`），`RootDirectory` 留空：系统在源文件所在的目录里改名，不再按路径解析目标。目标写成完整路径时系统会重新解析一遍，途中的重解析点会把覆盖引到别的目录。
- 拒绝时驱动不打开文件，只写内存环，并写一行 `W`（失败码与失败的那一级）。
- 目录的访问控制不归驱动管：目录由安装脚本创建，驱动不建目录，也不改它的安全描述符。脚本装的那份表（断开继承、属主 Administrators、只留 SYSTEM 与 Administrators 两条完全控制）见 [reference.md](reference.md) 的日志文件一节；重解析点的核对在脚本一侧做一次，驱动那一侧照样逐级拒绝（两层各自成立）。

常量的出处：`FILE_OPEN_REPARSE_POINT`、`FILE_ATTRIBUTE_REPARSE_POINT` 与 `FILE_TRAVERSE` 在 `[SDK: km/wdm.h]`，两个状态码在 `[SDK: shared/ntstatus.h]`。

落盘线程不新开文件（`AllowOpen = FALSE`），开文件仍由风险点的 `GpuLogPersist` 做：恢复 D0 与休眠沿途开文件会失败或阻塞。它轮转（`AllowRotate = TRUE`），因为它现在是主要写入者，不让它轮转就没有别人轮转。

线程不在 `GpuLogInit` 里建。`DriverEntry` 返回失败时驱动被直接卸下，不调 `DxgkDdiUnload`，那时还有活线程就是蓝屏；因此推迟到“距 `GpuLogInit` 已过 10 秒的第一次落盘”，那时 `DriverEntry` 早已返回成功。

`GpuLogClose(Unload)` 先持 `mFileMutex` 置 `mClosed`（此后落盘路径不再建线程），再置 `mPersistStop` 等线程退出。等待结果只认 `STATUS_SUCCESS`（`STATUS_TIMEOUT` 的 `NT_SUCCESS` 也为真）。

| 调用处 | `Unload` | 等线程 | 等不到时 |
|---|---|---|---|
| `RemoveDevice` | `FALSE` | 最多 5 秒 | 保留线程引用与文件句柄，不关文件（线程可能正卡在一次写里），写一行 `W`；留给卸载收尾 |
| `DxgkDdiUnload`、`DriverEntry` 中 `DxgkInitialize` 失败的出口 | `TRUE` | 不限时 | 不会出现：映像卸下之前线程一定已退出 |

### 环的大小与轮转

环是 2 MB，唤醒阈值是固定的 128 KB，一轮落盘取 64 KiB。阈值取环的一半时，阈值跟着环一起变，文件落后环的量也就跟着变大；改成固定值之后，文件最多落后 128 KB 加一轮落盘期间进来的量。开发板实测一次突发 0.3 s 写进 746533 字节、丢掉 75453 字节，最忙的 10 ms 约 100～120 KB；按 2 MB 的环算，最坏情况是落盘线程整段突发都被挡住，环减掉 128 KB 的阈值还有 1966080 字节，是那次突发的 2.6 倍。

一轮取 64 KiB 而不是 4 KiB：开发板上 16 ms 里运行了 12 轮、每轮取 4 KiB、丢掉 6 KB 上下，说明每轮的开销以写穿刷盘为主，与取多少字节关系不大；块加大之后每字节摊到的固定开销降到十六分之一。拷块持 `mLock`（IRQL 升到 `DISPATCH_LEVEL`），写文件不持；64 KiB 的拷贝按 4 GB/s 估约 16 µs，中断最多迟这么久 `[推断]`。

| 项 | 内容 |
|---|---|
| 阈值 | 单份上限由 `Parameters\LogFileMaxMB` 给出，缺省 64 MiB、范围 8～512；`GPU_LOG_ROTATE_RETRY` 1 MiB，只在改名失败后用 |
| 触发条件 | 文件当前长度到阈值；当次落盘允许轮转；一轮落盘最多轮转一次 |
| 触发点 | 每写一块之前判一次（环里没新内容也判）；打开文件时另判一次 |
| 谁可以轮转 | 风险点的 `GpuLogPersist` 与落盘线程；`GpuLogPersistIfOpen` 与置了 `mNoOpen` 的路径不轮转 |
| 块尾不是换行 | 还有数据就等下一块，好在行首断开；没有更多数据了就在半行处断开 |
| 保留份数 | 由 `Parameters\LogFilesKeep` 给出，缺省 4 份、范围 2～8，含当前正在写的文件；4 份即当前文件与 `.log.1`～`.log.3` |
| 轮转步骤 | 刷缓冲、关句柄、以 DELETE 打开当前文件，按 `GpuLogRotatePlan`（`driver/logring.h`）的顺序做：删除最老的一份 `.log.<份数-1>`、把 `.log.<份数-2>`～`.log.1` 依次改名为后一代、当前文件改名为 `.log.1`，最后重开；每一步的源文件都经 `GpuLogOpenNoReparse` 逐级核对路径，这一代不存在就跳过 |
| 改名失败 | 继续写原文件，阈值推到当前长度加 1 MiB 再试 |
| 新文件首行 | 写入 `--- rk3588gpu: log rotated, previous N bytes ...` 记号 |
| 轮转的日志行 | 成功写一行 `I log: rotated at …`；改名失败写一行 `W log: rotation at … failed`，写清失败码、当前长度、下一次阈值 |
| 失败只写第一次 | 同一个改名状态只写第一行，之后只累计次数；成功那一行带出累计次数 |

轮转保留的份数固定，磁盘占用因此有上界：缺省 4 份、单份上限 64 MiB，共约 256 MiB；两个值都在范围内取最大时是 8 份 512 MiB，共 4 GiB。份数决定留下的证据跨度：开发板实测调试级日志约 2.7 MiB/分钟，一块 64 MiB 约 24 分钟写满，只留一份时上一次开机的日志约半小时就没了。游戏负载下量大得多：12-26 文明 6 一局，`.log.1` 加 `.log` 是 9.06 MiB/分钟（缺省 4×64 MiB 覆盖约 28 分钟），更早一段提交更密的 `.log.3` 加 `.log.2` 是 22.26 MiB/分钟（约 11.5 分钟）。按提交频率出现的 `D` 行限频之后（见 [reference.md](reference.md) 的“限频的行”），估算分别降到 3.64 MiB/分钟（40.2%，约 70 分钟）与 6.12 MiB/分钟（27.5%，约 42 分钟）。降不到 1/5：`alloc` 五类、`pg upd#` 与 `pte[…]` 这些按原频率照写的行本身就占 37.3% 的字节（GPU 地址占用的逐行重建靠它们）；再要降只能动这些行或调大 `LogFileMaxMB`、`LogFilesKeep`。判断在写一块之前做，一轮落盘最多转一次，文件因此最多超过阈值一轮落盘的量；块尾不是换行时最多等到当次结束，不会一轮一轮拖下去。

改名失败时不换文件：接着写原文件，把阈值推到当前长度加 1 MiB。失败期间文件还在长，按当前长度起算才不会每轮都试一次改名。

## KMD-DIAG-KLOG-SAVE 注册表与停机留存

| 项 | 内容 |
|---|---|
| 服务键路径 | `GpuLogInit` 只把 `RegistryPath` 存一份（`mServicePath`，读 `ImagePath` 用，最多 512 个字符）；参数键与持久状态键不存路径，由系统按驱动对象定位，经 `IoOpenDriverRegistryKey` 打开 |
| `LiveLog` | `GpuLogInit` 里读一次，缺省 0；值缺席、值类型不是 `REG_DWORD`、子键打不开都按 0 |
| `LogFileMaxMB`、`LogFilesKeep` | `GpuLogInit` 里各读一次，缺省 64 MiB 与 4 份；缺值、类型不对、子键打不开都按缺省值；取值越界写一行 `W`（值名、取值与范围）再按缺省值。两个值夹回范围之后设 `mRotateLimit`、`mRotateAt` 与 `mRotateKeep`，并在同一处写一行开机的取值 |
| 读 DWORD | `GpuRegQueryULong`：`ZwQueryValueKey`，只认 `REG_DWORD` 且长度 4 |
| 读字符串 | `GpuRegQueryString`：`REG_SZ` 与 `REG_EXPAND_SZ` 原样取出，不展开环境变量，去掉结尾 NUL |
| IRQL 限制 | 不是 PASSIVE 一律读不了，返回“找不到” |
| 句柄 | 每次读完就关，不长期持有 |
| `SavedLog` 内容 | 环尾不超过 16 KiB，类型 `REG_BINARY`，值名 `SavedLog` |
| 写入方式 | `GpuLogSaveToRegistry` 经 `GpuRegWriteStateBinary` 打开持久状态键（`GpuRegOpenPersistentState` 调 `IoOpenDriverRegistryKey` 取 `DriverRegKeyPersistentState`），用 `ZwSetValueKey` 覆盖同名值，不强制刷盘；参数键按系统规定只读，不建键、不写 |

服务键路径没存成时（`GpuLogInit` 之前或路径过长），读 `ImagePath` 的 `GpuRegQueryServiceString` 一律失败；开关与 `SavedLog` 不受影响，因为两个键都由系统按驱动对象给出。`LiveLog` 缺省取 0 是因为每写穿一次文件要 5～21 ms（SD 卡有写负载时到秒级），一次温重启的路径上有 9 处，`stop` 的同步唤醒与 D0 温重启合计约 150 ms（运行时切换期间这 9 处只叫醒落盘线程，见上面的落盘时机表）；开发板的安装脚本在设备启动之前显式写 1（`tools\install-gpu.ps1` 与 `tools\install-resident.ps1` 共用的 `Set-GpuLiveLogOn`）。

`SavedLog` 不强制刷盘：开机早期注册表刷不了盘，强行刷会拖慢关键路径。

## 并发与 IRQL

| 操作 | IRQL 范围 | 持什么锁 |
|---|---|---|
| 写一行 | 不高于 `DISPATCH_LEVEL` | `mLock`，只包住拷入、推进和置位判断 |
| 落盘、轮转、关文件 | 只 `PASSIVE_LEVEL` | `mFileMutex`；期间短暂拿 `mLock` |
| 落盘线程等事件 | 只 `PASSIVE_LEVEL` | 不持锁 |
| 读环、扫新行 | 不高于 `DISPATCH_LEVEL` | `mLock`；不高于 `APC_LEVEL` 的读环另持 `mReadMutex`（暂存区串行），更高时调用者的缓冲必须非分页 |
| 写 `SavedLog` | 只 `PASSIVE_LEVEL` | 分配、`mLock`、注册表调用 |
| 置“不打开文件” | 任意 IRQL | 无，只写原子量 |

`mFileMutex` 是 `KMUTEX`，等它必须 `PASSIVE`；`ZwWriteFile` 也要求 `PASSIVE`。落盘线程在 `mFileMutex` 外面等事件，因此关文件不会与它互等。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 环和文件各一份 | 环给任意时刻读，文件给驱动停止响应后取；那时文件最后一行就是停止前的最后一步 | 只留内存环 | 代码 |
| 静态数组当环 | 中断前后都能用，不分配、不会失败；代价是非分页内存常驻 2 MB | 动态分配环 | 代码 |
| 文件按风险点写穿 | 每个风险点前由调用者落盘，整机停止响应时磁盘上有最后一步 | 定时批量写 | 代码 |
| 环到 128 KB 就叫醒落盘 | 落盘由日志量驱动，不再等下一次风险点或下一秒 | 只靠风险点与调度线程 | 代码 |
| 落盘用本文件自己的线程 | 调度线程会被 TDR、`HwGate`、VidMm 回调停住几秒，引擎没起时它根本不在 | 复用调度线程 | 代码 |
| 调度线程不做文件 I/O，只叫醒落盘线程 | 写穿文件的一次写入加刷盘用时没有上限（开发板实测每次约 5 ms）；调度线程等待期间不能绑槽、不能处理抢占。调度线程停住的代价见开发板上一次原因未定的现场：调度线程停约 3.3 秒，看门狗 ping 晚 1.7 秒，抢占请求晚 1.2 秒才处理，系统按超时复位引擎；这一行报出来的是不是落盘：调度线程一轮超过 500 ms 时写一行慢轮行（`RKG_SCHED_STALL_MS`、`RkgSchedRoundEnd`、判定 `RkgSchedStallPlan`），行里指出最久的一步与醒来迟了多少，落在 `log persist at the end of the round` 就是落盘或落盘线程没建时的同步写，见[槽位调度的设计](../../scheduling/slot-scheduling/design.md)。再出现时据此判定，不再只靠推断 | 调度线程每轮同步调 `GpuLogPersistIfOpen` | `RkgSchedPersistPlan`；`GpuLogPersistAsync` |
| 整卡运行时电源切换期间只叫醒落盘线程 | 切换持 `CtlLock`、提交方都在等，写穿在 SD 卡上没有上界：开发板读数（2026-12-24）写负载下 8 次上电里 7 次超过 311 ms、最长 4.92 s，过 2 s 的那次触发了整卡复位，多出来的时间 99.98% 以上在等 `mFileMutex`、写与刷盘里。推迟按线程记，判断放在落盘入口，各风险点的调用不改；失败分支、`stop`、D0、开机照常同步写穿。代价是成功路径上整机停止响应时文件可能缺最后不到 1 s 的行 | 切换路径照常同步写穿（为了停止响应时文件最后一行停在出事的那一步） | 开发板读数 |
| 落盘线程不新开文件 | 开文件要等存储栈，D0 与休眠沿途会失败或阻塞；开文件留给风险点 | 线程也试开文件 | 代码 |
| 线程推迟到加载后 10 秒建 | `DriverEntry` 失败时驱动被直接卸下，活线程就是蓝屏 | 在 `GpuLogInit` 里建 | 代码 |
| 叫醒按 128 KB 限一次 | 文件打不开时“没落盘够多”一直成立，不加限就每行都叫一次；固定值也让文件落后环的量不随环变大 | 只看没落盘的量 | 代码 |
| 环 2 MB、阈值固定 128 KB | 一次突发 746 KB，2 MB 减阈值还有 1966080 字节，2.6 倍余量 | 环 256 KB、阈值取环的一半 | 代码 |
| 一轮落盘取 64 KiB | 每轮开销以写穿刷盘为主，4 KiB 时 16 ms 只运行 12 轮、每轮丢 6 KB | 每轮 4 KiB | 代码 |
| 注册表用内核 API 开键、`Zw*` 读值 | 与其余模块一致，不经过 WDF 注册表封装；参数键与持久状态键经 `IoOpenDriverRegistryKey` 由系统定位，不拼路径 | `WdfDriverOpenParametersRegistryKey` | 代码 |
| 共享方式不含 DELETE | 驱动自己改名时不与别人抢；代价是轮转可能失败 | 允许别人删除 | 代码 |
| 日志路径逐级打开并拒绝重解析点与多硬链接的文件 | 驱动以内核权限开文件，系统不核对访问权；路径上有一级由普通用户控制时，驱动会替他写别的目录里的文件 | 按一条完整路径打开，目标交给系统解析 | 代码 |
| 轮转改名的目标只给文件名 | 改名留在核对过的目录里，系统不再解析目标路径 | 目标写完整路径 | 代码 |
| 轮转保留多代，份数与单份上限由注册表给出 | 只留一份时上一次开机的日志约 24 分钟就被覆盖；份数与上限决定证据跨度，调试期要留长、发行期要少占盘，交给注册表按需改 | 只留一代 `.log.1`；份数写死在代码里 | 开发板实测（`.log.1` 67109316 字节，约 24 分钟写满） |
| 轮转时先删最老的一份再依次后移 | 名字与代号的对应关系固定（`.log.1` 总是最近的旧文件），`gpudiag log -Kernel` 与按代取文件的脚本不用知道份数；代价是每一步都要以 DELETE 打开一次 | 每次改名时把整串文件重新编号；按时间戳命名 | 代码 |
| 改名失败继续写 | 少一份轮转文件好过丢日志 | 改名失败就停写 | 代码 |
| 轮转判断放在写一块之前 | 写入主要由线程做，判断放在写完之后时线程路径执行不到 | 只在写完一块之后判 | 代码 |
| 落盘线程也轮转 | 线程是主要写入者；不让它轮转就没有别人轮转 | 只让风险点的落盘轮转 | 代码 |
| 改名失败只写第一行 | 同一个原因不刷屏，次数留到成功那一行带出 | 每次失败都写一行 | 代码 |
| 恢复 D0 期间不开文件 | 恢复时存储栈可能未回到 D0，开文件会失败或阻塞 | 每行都试着打开 | 代码 |
| `SavedLog` 不强制刷盘 | 开机早期注册表刷不了盘，强行刷会拖慢关键路径 | 每次写完刷盘 | 代码 |
| 记号行行首补换行 | 环覆盖会把一段截在半行上，记号黏在消息后面时按行截段的脚本认错 | 记号前不补换行 | 代码 |
| 读环锁内只写非分页暂存区 | 自旋锁把 IRQL 提到 `DISPATCH_LEVEL`，调用者的缓冲可以分页（诊断 Escape 的 `GET_LOG` 用 dxgkrnl 的内核缓冲）；锁下直接写它在 IRQL 2 上缺页 | 锁下直接写调用者的缓冲 | 开发板实测（目标页 PTE 处于 `Transition`，bugcheck 第 2 个参数为 2） |
| 读环一次最多 64 KiB | 所有读取者都按块循环：`GET_LOG` 的调用工具每次取 64 KiB，`CollectDbgInfo` 与 `CollectDiagnosticInfo` 不超过 16 KiB；锁内拷贝的时长因此有上界 | 一次拷到 `OutLen`（`GET_LOG` 最大 1 MiB） | 代码 |
