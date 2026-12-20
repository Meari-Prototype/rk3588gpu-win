# 时间戳查询的测试

本文件写时间戳查询的查询堆与命令列表表三项在电脑上的单测与上板时要核对的项。判定与校验规则见 [design.md](design.md)，表项与日志行见 [reference.md](reference.md)。同一个程序也运行遮挡与两类管线统计的用例，那些分组写在[遮挡查询的测试](../../queries-indirect/occlusion/testing.md)与[查询解析的测试](../../queries-indirect/query-resolve/testing.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-CMD-TSQ (query heap)` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| 能力单测 | 同单测与 x64 驱动（`D12-LOAD-CAPS` 一行） | 1006 的 `CopyQueueTimestampQueriesSupported` 在含该字段的版本（0031 及以后）按驱动等级回答（核心级与普通级为假并写一行原因，11_0 为真）、`WriteBufferImmediateQueueFlags` 在 0032 及以后为 0x77（3D、COMPUTE、COPY 三位加三类视频各一位，视频三位按三类的"已实现"常量报），其余字节为 0 |

`D12-CMD-TSQ (query heap)`（`src/panfrost/d3d12/tests/d3d12_query_heap_test.c`）经 `d3d12_ddi_area_memory`、`d3d12_ddi_area_command_lists`、`d3d12_ddi_area_queries` 与 `d3d12_ddi_area_queues` 装表，设备用假后端与假运行时建出，适配器经假运行时打开（建列表的选表回调要表句柄），录制中的列表经命令池、录制器与命令列表三区建出，解析的目的缓冲用提交缓冲经内存区建出。按下面的分组逐组核对。

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | 三个设备核心表项与命令列表表三项非空；未实现的项（`pfnDispatch`）保持空 |
| 建拆 | TIMESTAMP（Count 64）与 COPY_QUEUE_TIMESTAMP（Count 1）各建出（堆记 Type 与 Count，建成行与销毁行；建堆后内联缓冲的内部堆多一项分配、拆堆后回到原值）；COPY_QUEUE_TIMESTAMP 另按探针 `cmd_ts` 的取值（Count 2、NodeMask 1）核大小与建拆；建成行与销毁行两类堆各写第一次（先建过 TIMESTAMP 堆之后 COPY_QUEUE_TIMESTAMP 堆仍写，同一类的第二个堆不再写）；后端建查询池与拆查询池各一次、次序成对；两个堆并存时建、建、拆、拆；五类未释放计数不动 |
| 堆参数与两类内联堆 | Type 3（流输出统计）建出（`Count × 16` 字节的内联缓冲、建堆时清零、不建查询池、不需要初始化），图形能力 `xfb_queries` 为假时回 `E_NOTIMPL` 并写对象、类型、计数与取值；Type 4（视频解码统计）建出（`Count × 32` 字节的内联缓冲，同一建法）；表外 6、8、9、0x80000000、0xFFFFFFFF 回 `E_INVALIDARG`；Count 0、NodeMask 2 拒绝；同一原因只写第一次、之后计数 |
| Count 与 NodeMask | 1、65536 建出且后端按原值收到；NodeMask 0、1 收下 |
| 失败注入 | 后端建查询池失败回它的 HRESULT，随后拆池一次，建与拆次数相等，内联缓冲同样拆掉；内联缓冲映射失败回 `E_OUTOFMEMORY`，不建查询池；销毁没有建出的对象只写原因 |
| 空参数 | 设备、堆私有内存、描述指针各为空一次 |
| EndQuery | 录制中的列表写时间戳（后端 `cmd:write_timestamp` 收到堆的池与下标，随后 `cmd:copy_query_results` 把这一项复制进这个堆自己的内联缓冲、一道 `cmd:barrier`；两类堆都写）；下标等于 Count 与更大各拒绝（同一原因只写第一次）；查询类型 0、1、3～10 与表外 0x80000000、0xFFFFFFFF 各拒绝一次（归 `D12-QRY`）；堆句柄为空与对象没有建出各写原因、跳过 |
| BeginQuery | 时间戳写原因（没有开始阶段）、忽略，后端不被调到；时间戳堆上的其它查询类型（遮挡、二值遮挡、两类管线统计与四种流输出统计）走 `is not a timestamp query type (D12-QRY)` 的原因，同一原因只写第一次 |
| ResolveQueryData | 偏移 0、8 与区间末端（偏移加 8×个数恰等于缓冲大小）各录一次，后端 `cmd:copy_buffer` 收到内联缓冲与源偏移 8×起始下标、大小 8×个数、目的缓冲与偏移（加资源的放置偏移），随后一道传输读到传输写的 `cmd:barrier`，不录 `cmd:copy_query_results`；偏移 4 不对齐、偏移加 8×个数越过缓冲（含取值接近 2^64 的溢出）、起始下标加个数越过堆（含 0xFFFFFFFF+2 的 64 位和）、目的句柄为空与对象没有建出各写原因、跳过；目的是建出的 16×16 纹理时写 `ResourceType=3 is not BUFFER (1)`、跳过，列表仍在录制，随后的合法解析仍然录下；个数 0 什么也不录 |
| 状态转换表 | 已建（没有命令缓冲）与已关闭的列表各写一行原因、跳过，后端不被调到 |
| 后端缺失 | 报 `E_FAIL` 一次并进入出错态；出错态的三个入口按"忽略"接受，不再报、不写日志行、后端不被调到 |
| 未结束的下标解析为 0（开发板实测序列） | 上游 `test_resolve_non_issued_query_data` 的输入：四项 TIMESTAMP 堆，只对 0、3 号 `EndQuery`，解析 0～3 到目的偏移 0。建堆：内联缓冲 32 字节，假后端先把新内存填成 0xCD，映射后 32 字节全 0；建一个 4 项的时间戳池。两次 `EndQuery` 各录三条：`cmd:write_timestamp`（池、下标）、`cmd:copy_query_results`（池、下标、1 项、步长 8，目的为内联缓冲的偏移 0 与 24）、`cmd:barrier`（传输写 → 传输读写）；列表不记这个堆。解析录两条：`cmd:copy_buffer`（源偏移 0、32 字节，目的偏移 0）、`cmd:barrier`（传输读 → 传输写），不录 `cmd:copy_query_results`；日志有一行 `range [0, 4) includes index 1 that has never been ended in this process; it resolves to 0`。"已结束"位图的查找：`[0, 4)` 得 1、`[2, 4)` 得 2、`[3, 4)` 与 `[0, 1)` 没有。`needs_init`：时间戳两类为假，管线统计两类为真 |
| 提交时初始化（管线统计堆） | 8 项的堆只查下标 0、解析 0～7、关闭、提交：列表只记一次这个堆；第一次提交的后端 `queue:submit` 带一个要初始化的池（堆的后端池）与一条命令缓冲，第二次提交不再带；复位之后再录的列表不再记这个堆 |
| 从未写过的下标被复制（管线统计堆） | 只解析、不结束查询的列表（count 2 的堆）同样记下堆；同一批两张列表引用同一个堆，提交只带一个要初始化的池 |
| 两条队列并发提交（管线统计堆） | 两个线程各在自己的队列上交引用同一个堆（Count 64）的列表 50 次：100 次提交合计只带一个要初始化的池 |
| 初始化失败（管线统计堆） | 后端提交注入 `E_OUTOFMEMORY`：`pfnSetErrorCb` 收到 `E_OUTOFMEMORY` 一次，日志有 `1 query heap(s) were not initialized: <地址> (8); the batch failed` 与 `returned HRESULT 0x8007000e, the claims are released`；认领撤回，恢复后的下一次提交初始化一次，再交不再初始化。另注入 `E_FAIL`：日志写 `the heaps stay claimed`，之后的提交不再初始化 |
| 记账 | 全部用例走完之后未释放计数回到基线，拆设备后未释放行三类为 0 |

同一份录制由另外三个程序从各自的入口核对：`d3d12_video_aux_test`（视频列表的 `EndQuery` 录写时间戳、复制进内联缓冲与屏障，解析从内联缓冲复制；同一个堆在解码列表上结束下标 2、在处理列表上解析下标 2，两边的源与目的都是内联缓冲的偏移 16）、`d3d12_cmd_pass_test`（开着的通道里 `EndQuery` 先结束通道，再录写时间戳、复制与一道屏障）与 `d3d12_vp_hw_test`（视频处理列表的查询堆登记与首次提交初始化改用管线统计堆核对）。

PanVK 一侧的初始化命令缓冲由 `D12-PVK-DEV` 的队列用例核对（`src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c` 的第 13 组，真实的 PanVK 与假 kmod）：建 64 项的查询池，只带初始化、不带命令缓冲连交 17 次，点从 3 递增到 19，16 条命令缓冲轮完一圈后第 17 次先等第 1 条的点再重录；初始化数组为空而个数非 0 时拒绝、点不前进。

`D12-LOAD-CAPS` 的用例 9 另核 1006 各版大小下的取值（40 字节的 0031 只有复制队列时间戳，44 字节起的版本两个都有；124 是开发板实测的查询大小）。

## 开发板上的检查

上板另核对（`d3d12probe -cmd` 的 `cmd_ts` 子测试）：

- `cmd_ts` 的复制队列一轮：探针按 `D3D12_FEATURE_D3D12_OPTIONS3` 的 `CopyQueueTimestampQueriesSupported` 决定要不要在复制队列上用 COPY_QUEUE_TIMESTAMP 堆再做一次。核心级与普通级的设备上本驱动报假，复制队列一轮打 `SKIP`（行内 `copy_ts=0`），驱动日志有一行 `pfnGetCaps: Type=1006 CopyQueueTimestampQueriesSupported=FALSE: driver level …`。驱动报 11_0 及以上时报真（不设 `RK_D3D12_LEVEL` 时开发板上报 11_1，`RK_D3D12_LEVEL=11_0` 时报 11_0），复制队列一轮应为 `qheap_hr=0x00000000` 且 `t1` 大于 `t0`，驱动日志有 `pfnCreateQueryHeap: query heap <地址> created: type 5, count 2`。
- 用户态驱动日志里除探针有意的反例之外不应出现本模块的拒绝行；同一原因只写第一次。
- 时间基与队列的时间戳同源：`cmd_ts` 折算出的拷贝时长合理（16 MiB 的拷贝在毫秒量级），两个时间戳的差为正且不溢出。
- 没有结束过的下标：`d3d12probe -cmd` 的 `cmd_ts_unwritten` 子测试建 8 项的 `TIMESTAMP` 堆，只 `EndQuery` 下标 0，解析 0～7 到预先填满 0xCD 的回读缓冲。程序判定建出、5 s 内完成、设备没有被移除、下标 0 不是填充值（`TEST cmd_ts_unwritten PASS`）。上板另核对：没有引擎复位、没有页错误；`stage=resolve` 一行的 `unwritten_cd=0`（下标 1～7 读回 0，不是填充值 0xCDCDCDCDCDCDCDCD）；驱动日志有一行 `range [0, 8) includes index 1 that has never been ended in this process; it resolves to 0`，不再有时间戳堆的 `initialized at the front of submission point` 行。D3D12 对从未写过的下标不作规定，WARP 上 `unwritten_cd` 的取值只打印、不判。
- 上游回归 `test_resolve_non_issued_query_data`（`d12-regress.ps1 -Modules D12-QRY`）：四项堆只结束 0、3，解析 0～3，Windows 上要求下标 1、2 为 0，应为 `Pass`。

验证记录：

| 日期 | 驱动包 | 结果 |
|---|---|---|
| 2026-11-12 | 30.0.1112.204 | 核心级设备（`fl=1_0_core`），这一包的 1006 仍报 `CopyQueueTimestampQueriesSupported=TRUE`。计算队列一轮：`TIMESTAMP` 堆建出（`qheap_hr=0x00000000 qheap_type=1`，驱动日志 `created: type 1, count 2`），`t0=0 t1=0`（这一包提交命令列表的入口没有把命令交到 GPU）。复制队列一轮：`qheap_hr=0x80070057 qheap_type=5`，驱动日志没有类型 5 的建成行与拒绝行，原因是运行时在核心级设备上不让建这类堆（[design.md](design.md)"本驱动收哪些查询堆"）。此后核心级与普通级改报假 |
