# 日志的参考

上级：[日志](README.md)。

## 接口

| 接口 | 调用方 | 说明 |
|---|---|---|
| `d3d12_log(fmt, ...)` | 全部模块 | 写一行关键行；打开日志文件后的第一行或距前一次写盘满 250 ms 时写盘（`d3d12_log_rules.h` 的 `d3d12_log_flush_due`） |
| `d3d12_log_error(fmt, ...)` | 全部模块 | 写一行错误行，立即写盘；走余量（上限写满后仍可再写 256 KiB） |
| `d3d12_log_verbose(fmt, ...)` | 全部模块 | 详细开关打开时写一行详细行 |
| `D3D12_LOG_ONCE(key, fmt, ...)` | 全部模块 | 同一调用点（展开处的函数名）、同一 `key` 只写第一次，之后计数；`key` 按内容比较，登记时复制，可以是运行时拼出的串；首行走余量 |
| `d3d12_log_once(func, key, fmt, ...)` | 全部模块 | 与 `D3D12_LOG_ONCE` 相同，调用点名由调用方给出（例如运行时的入口名）；`func` 同样按内容比较、登记时复制；首行走余量 |
| `d3d12_log_first_wanted(func, key, &key_line)` | 组织参数代价大的行（堆与资源两个入口的入参行把整份描述写成文本） | `d3d12_log_first` 的"先判、再格式化"形式：登记一次，回这次要不要写；要写时 `key_line` 为真写关键行（`d3d12_log`）、为假写详细行（`d3d12_log_verbose`）。回 0 时调用方不组织参数 |
| `d3d12_log_first(func, key, fmt, ...)` | 建立行、销毁行与答复行一类反复出现的行（命令列表、命令池、录制器、查询堆、命令签名、栅栏、屏障、资源的两种答复） | 与 `d3d12_log_once` 共用登记表：第一次（或登记失败）写关键行，之后详细开关打开时写详细行、关闭时只计数，汇总行仍列出次数。应用会建大量同类对象，这类行只在第一次写成关键行；首行不走余量 |
| `d3d12_log_first_n(func, key, fmt, ...)` | 游戏一局建几百上千个的对象的建成行（图形与计算管线状态、根签名、静态采样器集合）与着色器缓存逐阶段的命中行 | 与 `d3d12_log_once` 共用登记表：前 8 次（或登记失败）写关键行；之后累计次数到 16、32、64……时先写一行计数行（见日志行一节），再按详细开关写详细行（打开）或只计数（关闭）；汇总行仍列出次数。都不走余量。`key` 不要含判据与单测按子串匹配的原文（例如 `created:`），计数行会把它多带一次 |
| `d3d12_log_first_n_wanted(func, key, &key_line)` | 一组几行要一起判定、或组织参数代价大的行（blend 状态一组、图形管线状态的建成行） | `d3d12_log_first_n` 的"先判、再格式化"形式，写法同 `d3d12_log_first_wanted`：登记与计数行在日志模块里做，回这次要不要写；要写时 `key_line` 为真写关键行、为假写详细行，一组几行按同一级别写。回 0 时调用方不组织参数 |
| `d3d12_process_basename(out, size, err)` | 日志模块、开关与放行 | 本进程 exe 的文件名：`GetModuleFileNameW` 换成 ANSI 代码页，`\` 与 `/` 都算分隔符。成功返回 1；取不到、超过 `MAX_PATH` 或换不成 ANSI 时写 `unknown`、返回 0，`err` 不为空时写出错误码 |
| `d3d12_log_verbose_enabled()` | 全部模块 | 返回详细开关的当前值，供调用方决定是否组织详细行的参数 |
| `d3d12_log_summary(where)` | 适配器入口 | 写计数汇总；`where` 是汇总的名字，不是写出的位置：适配器一侧固定为 `CloseAdapter`，在适配器放掉最后一个引用、且进程里没有存活设备时调用（可能在 `CloseAdapter` 里，也可能在 `pfnDestroyDevice` 里）；一行装不下时拆成续行（见日志行一节）；只走上限，不走余量 |
| `d3d12_log_count(func, key)` | 全部模块 | 只登记、不写行（键的比较与复制同上）：同一调用点与同一原因的次数加一，返回含本次在内的累计次数，汇总中仍然列出；登记失败（内存分配失败）时返回 0，调用方按"未计数"处理并仍然写出全文。用于"前 N 次写全文，之后只计数"一类的调用方 |
| `d3d12_log_side_path(out, size, suffix)` | 全部模块 | 生成与日志文件同目录的旁路文件路径 `C:\rock5t\tmp\d3d12umd-<进程号>-<suffix>`，只生成路径字符串，不建文件；装不下时返回 0 并置空串 |

- 格式串按 `printf` 的规则。单行超过 1024 字节时截断，并在行末写 `...`。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_D3D12_VERBOSE` | 进程的环境变量 | `1` 为开，其它值不算 | 不设 | 第一次写日志时读，之后每 5 s 复核 |
| `rk_d3d12_verbose.txt` | `C:\rock5t\tmp\` | 文件存在且不是目录即开 | 不存在 | 同上 |

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `d3d12umd log open pid=<进程号> start=<进程创建时刻> exe=<进程名> verbose=<0\|1> cap=<字节数>` | 日志文件的第一行。`start` 是 `GetProcessTimes` 的创建时刻（`FILETIME`，100 ns 为单位，十进制），与进程号一起认出文件是不是本进程写的 | 本进程第一次写日志；驱动 DLL 重新装载后再写一行（接在末尾） |
| `verbose switch <on\|off> (source <env\|file\|none>), cap=<字节数>` | 详细开关变化 | 每 5 s 复核时发现开关变化 |
| `log cap reached (<字节数> bytes), further key and verbose lines dropped` | 达到大小上限：同一上限下，其后的关键行、详细行与汇总行丢弃；`<字节数>` 是当时的上限 | 关键行、详细行或汇总行写入会超过当前上限时。每个上限值写一次：运行中打开详细开关、上限抬高后恢复写入，新上限也写满时再写一次；关掉开关、上限回到写过说明的那个值时不再写 |
| `log reserve reached (<字节数> bytes), further lines dropped` | 余量也用尽：同一上限下，其后的 open 行、开关变化行、登记表说明行、错误行与"只写一次"的首行也丢弃；`<字节数>` 是上限加 256 KiB 余量 | 走余量的行写入会超过"上限 + 余量"时，每个上限值写一次 |
| `<函数名>:<key> x<次数> so far, only the first 8 are written as key lines (the verbose switch writes each one)` | `d3d12_log_first_n` 的计数行：这个键到目前为止的累计次数 | 累计次数过了 8、且是 2 的幂（16、32、64……）时，排在这一次的详细行之前；详细开关关着时同样写 |
| `log once registry: out of memory registering <函数名>:<key> with <n> keys registered; lines with keys that are not registered are written every time and not counted` | "只写一次再计数"的登记表分配内存失败，这个键没有登记；`<n>` 是已登记的键数 | 同一进程只写一次 |
| `summary <where>: <调用点> x<次数>; ...` | 计数汇总的第一行 | `d3d12_log_summary` 被调用且有计数大于 1 的调用点；适配器一侧（`summary CloseAdapter:`）在适配器放掉最后一个引用、且进程里没有存活设备时调用 |
| `summary <where> (continued): <调用点> x<次数>; ...` | 计数汇总的续行 | 一行的正文预算装不下下一条时，先写出本行，再开续行接着列；每条只出现在一行里，不截断 |

- `<调用点>` 写成 `<函数名>:<key>`，例如 `d3d12_get_caps:unknown type`。

## 关键通道

关键级独立通道（`pan_wddm_keylog.h`）把建堆/拆堆与 PanVK 内部私有 BO 的申请/释放写成另一份文件，主日志的 64 MiB 详细上限写满后仍然写出。

| 项 | 内容 |
|---|---|
| 文件 | `C:\rock5t\tmp\d3d12umd-<进程号>-key.log`，第一次有事件时打开，两遍打开：先用临时可写句柄 `GENERIC_READ\|GENERIC_WRITE`（共享模式 `FILE_SHARE_READ\|FILE_SHARE_WRITE`）读第一行，按 `keylog log open` 的进程号与 `start=` 认出是否本进程写的，只有不是本进程写的才截断，随后关掉该句柄；再以 `GENERIC_READ\|FILE_APPEND_DATA` 纯追加句柄、同一共享模式重开作写句柄（系统原子追加到文件末尾，不会按旧指针覆盖别处写入的内容；同一进程的另一个 DLL 可同时打开同一文件，不再因共享冲突丢掉整通道）；每行写出前按 `GetFileSizeEx` 的真实文件长度刷新字节账（同一进程里两个 DLL 各有一份静态状态与文件指针，按同一份文件长度判上限） |
| 行格式 | 与主日志相同：`<时:分:秒.毫秒> t<线程号> K <正文>` |
| 上限 | 4 MiB，另有 256 KiB 余量给首行、`keylog summary`、`retire-summary` 与环形缓冲；余量用尽时写 `key log reserve reached (<字节数> bytes), further key lines dropped` |
| 开关 | 始终开；环境变量 `RK_D3D12_KEYLOG=0` 关闭。主日志的 `RK_D3D12_VERBOSE` 不影响本通道 |
| 预算 | 每类首行详写（走余量），其后 heap 类至多 4096 条、BO 类至多 1024 条紧凑明细（含首行），再往后只写每秒至多一行 per-sec 汇总；每类另有最后 64 条明细的环形缓冲 |
| 收尾 | 适配器最后释放（无存活设备）时写 `keylog summary <where>: ...` 与每类 `keylog summary <tag>: ...`；设备移除时再倾出 `keylog ring <tag>: ...`（每类最后至多 64 条）；PanVK 设备销毁时写 `retire-summary: ...` |
| 写盘 | 同主日志关键行：首次与距上次满 250 ms 时 `FlushFileBuffers`，说明行、收尾行写完即写盘 |

事件类与首行（`<tag>` 为 `heap-create`、`heap-destroy`、`bo-alloc`、`bo-free`；`#<序号>` 是同类第几次事件，从 1 起）：

| 日志行（原文） | 含义 |
|---|---|
| `heap-create first: n=1 dev=<指针> heap=<指针> size=<字节>(0x<十六进制>) pool=<u> cpu_page=<u> flags=0x<x> hAllocation=0x<8位> hResource=<指针> owned=<yes\|no> residency=<kmod\|runtime> address=0x<16位> heap_name=<first\|data\|pool\|data+first\|none\|unknown> create_at=<0\|1>` | 第一块堆建成（详写，走余量；含原 `pfnCreateHeapAndResource` 建成行的全部字段） |
| `heap-create #<n>: heap=<指针> size=<字节>(0x<十六进制>) address=0x<16位> owned=<yes\|no> residency=<kmod\|runtime>` | 其后预算内的建堆明细 |
| `heap-create per-sec sec=<时:分:秒> n=<数> bytes=<数> min=<字节> max=<字节> kmod=<数> runtime=<数>` | 有建堆事件的每秒一行汇总 |
| `heap-destroy first: n=1 heap=<指针> size=<字节>(0x<十六进制>) address=0x<16位> hAllocation=0x<8位> opened=<yes\|no> residency=<kmod\|runtime> live_alloc=<u> reason=<app\|device-teardown\|create-rollback\|address-mismatch> wait_fence=<n\|none> wait_queue=<n\|none>` | 第一块堆销毁（详写，走余量）。`wait_fence` / `wait_queue` 是释放前等待的栅栏值；目前拆堆前已等设备全部非视频队列的最后提交点（最多 10 秒，超时写一行 ONCE 原因行后继续拆），这两个字段固定记 `none`。`live_alloc` 是原销毁行的 `allocations` |
| `heap-destroy #<n>: heap=<指针> size=<字节>(0x<十六进制>) address=0x<16位> hAllocation=0x<8位> opened=<yes\|no> residency=<kmod\|runtime> reason=<...> wait_fence=<n\|none>` | 其后预算内的拆堆明细 |
| `heap-destroy per-sec sec=<时:分:秒> n=<数> bytes=<数> min=<字节> max=<字节> by_reason={app:<数> device:<数> rollback:<数> mismatch:<数>}` | 有拆堆事件的每秒一行汇总 |
| `bo-alloc first: n=1 dev=<指针> va=0x<16位> size=<字节>(0x<十六进制>) handle=0x<x> flags=0x<x> label=<标签> live=<数>` | 第一块 PanVK 内部私有 BO 申请（详写，走余量）。`va` 是 GPU VA，`label` 是 `panvk_priv_bo_create_labeled` 的池/对象标签，`live` 是当前在册数 |
| `bo-alloc #<n>: va=0x<16位> size=<字节>(0x<十六进制>) handle=0x<x> flags=0x<x> label=<标签>` | 其后预算内的 BO 申请明细 |
| `bo-alloc per-sec sec=<时:分:秒> n=<数> bytes=<数> min=<字节> max=<字节> by_size={0x4000:<数> 0x5000:<数> 0x17000:<数> 0x1d000:<数> other:<数>}` | 有 BO 申请事件的每秒一行汇总（尺寸分桶） |
| `bo-free first: n=1 va=0x<16位> size=<字节>(0x<十六进制>) handle=0x<x> flags=0x<x> label=<标签> reason=<immediate\|retired\|aged\|device-teardown> dev=<指针> wait_fence=<n[,n...]\|none> points=<数> waited_ms=<毫秒>` | 第一块内部私有 BO 释放（详写，走余量）。`reason`：`immediate` 当场销毁（无未完成点、未取快照或快照点当时都已到点，固定写 `wait_fence=none`、`points=0`、`waited_ms=0`）；`retired` 进过延迟释放表、等到点后回收；`aged` 超龄强制回收；`device-teardown` 设备销毁或队列拆除时强制回收。`wait_fence` 是释放前等待的各队列栅栏点值，`waited_ms` 是从进表到回收的毫秒数 |
| `bo-free #<n>: va=0x<16位> size=<字节>(0x<十六进制>) handle=0x<x> label=<标签> reason=<...> wait_fence=<...> waited_ms=<毫秒>` | 其后预算内的 BO 释放明细 |
| `bo-free per-sec sec=<时:分:秒> n=<数> bytes=<数> min=<字节> max=<字节> by_reason={immediate:<数> retired:<数> aged:<数> device:<数> other:<数>}` | 有 BO 释放事件的每秒一行汇总 |
| `retire-summary: dev=<指针> added=<数> immediate=<数> later=<数> aged=<数> device=<数> freed_on_fini=<数> left=<数>` | PanVK 设备销毁时延迟释放表的整局汇总（与 `panvk: private BO retire` 的 `mesa_logi` 行同一组计数）。`aged` 只算在场内超过最大留存时间的强制回收；`device` 是设备销毁/队列拆除时强制回收（`reclaim_all`）；`freed_on_fini` 是表销毁时剩下的条目 |
| `keylog summary <where>: lines=<数> bytes_written=<数> cap=<字节> reserve=<字节>` | 关键通道收尾的全局行；`<where>` 是 `CloseAdapter`、`device-removed` 或 `panvk-device` |
| `keylog summary <tag>: n=<数> bytes=<数> min=<字节> max=<字节> by_...={...} detail_lines=<数> sec_buckets=<数>` | 每类事件的收尾 totals；`bytes/min/max` 是事件尺寸的合计、最小、最大，`detail_lines` 含首行，`sec_buckets` 是有事件的秒数 |
| `keylog ring <tag>: <紧凑明细>` | 设备移除时倾出的环形缓冲（每类最后至多 64 条，旧到新） |
