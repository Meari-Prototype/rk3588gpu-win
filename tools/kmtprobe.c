// kmtprobe.c：用户态接口探针。在板上（或 PC 上做通用路径自测）验证：
//   dxgkrnl 枚举到我们的适配器、标志正确、OpenAdapterFromLuid 与 QueryAdapterInfo 正常、Escape 回环与缓冲上限、
//   三个中断各自计数、dxgkrnl 问过哪些 QAI/DDI、分页引擎是否被调用（经 Escape 0xE01 的诊断计数块读出）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-BRD-KMT
//
// 驱动接口：tools/kmtprobe_abi.h = driver/rk3588gpu_wddm.h（共享契约头）。
//   Escape 码、每个码的 Level/权限/入出参大小一律查共享头的 RKGPU_ESC_ATTR_LIST，本文件不自拟任何接口常量；
//   QAI VERSION 载荷 struct rkgpu_version 来自 driver/rk3588gpu_uapi.h（共享头不带它）。
//   只经 gdi32 的 D3DKMT*（D3DKMT* 是 gdi32 的导出，不用 LoadLibrary/GetProcAddress）。
// 发送规矩（共享头 §1 + 28 §7.1）：
//   * 渲染级（0xC00 段、0xE01）与管理级（0x800 段、0xCC0）码一律 D3DKMTCreateDevice 后带 hDevice 发；只有 0xE00 回环不带
//     （驱动按此校验）。管理级码要以 elevated 管理员运行，否则驱动回 status = EACCES。
//   * Level 2 码（属性位 RKGPU_ESCF_LEVEL2）置 D3DKMT_ESCAPE.Flags.HardwareAccess = 1（否则 status = EINVAL）。
//   * 第 0 段风格码（0x800 段、0xE01）：缓冲 = 32 + max(入参, 出参) 向上取 8，args_size 入 = 入参大小，出 = 写出字节数；
//     1 段风格码（INPLACE：0xC00 段、0xE00）：args_size = 结构大小，返回后不变。
//   * Level 2 码在驱动里等 CtlLock 最多 2 s，取不到回 DEVICE_BUSY：irqtest 记每次 Escape 的耗时，超过 2 s 打观察行。
//
// 用法：kmtprobe.exe <enum|open|loopback|escctx|irqtest|counters|scanseg|histbuf|alloc|walk|heap|shapetest|balancetest|state|offer|segpower|wddm27caps|wddmcaps|features|dispresume|protsess|escmatrix|clock|ctm|hwcnt|bstor|cpuevent|miracast|pfn|scanline> [-Log <path>] [-Adapter <luid-hex>] [-All] [-v]
//   enum                枚举全部适配器，打印 LUID / ADAPTERTYPE 各位 / NumOfSources / DRIVERVERSION /
//                      DRIVER_DESCRIPTION / UMDRIVERNAME（失败也打印 NTSTATUS），并探测哪个是我们的。
//   open                OpenAdapterFromLuid → CreateDevice → QAI(ADAPTERTYPE/DRIVERVERSION/
//                      DRIVER_DESCRIPTION/UMDRIVERNAME/UMDRIVERPRIVATE) → DestroyDevice → CloseAdapter，每步 NTSTATUS。
//                      UMDRIVERPRIVATE 发 RKG_QAI_PRIV_HDR{Type = RKG_QAI_VERSION}，应答 = 同一个头（magic 'QKGR'）+ 紧跟的
//                      struct rkgpu_version（共享头 §7）。
//   loopback <n>...     Escape 0xE00 回环（公开级，不建设备），逐档逐字节比对。档位 = 载荷字节数；
//                      档位恰为 1 MiB（1048576）时按 1 MiB 信封上限收成 1048540 B 载荷（36 B 头 + 载荷 = 1 MiB）。
//   escctx              Escape 0xE01，读回 dxgkrnl 调 Escape 时的进程/线程 ID、IRQL、调用形态位。
//   irqtest             job/mmu/gpu 三路各：读 0xE01 → 发 0x808 IRQ_TEST → 再读 0xE01；判据 = 该路 isr_claimed
//                      增量 ≥ 1 且操作结果成功（驱动不因引擎在运行而拒绝，也不屏蔽其它路）且
//                      LatencyUs ≤ 50 ms。NotOurs 是适配器级计数（下标 0），三路之外单独报一行，
//                      增量 > 4 记 WARN、不判 FAIL。管理级。
//   enum/open 对我们的适配器另判形态（render-only、WDDM 2.7 及以上、描述含 RK3588）。
//   两者读服务键 Parameters\GpuDisplay；为 1 时改判 display=1，即 GPU 内核驱动出显示的形态。
//   新显示路径不写 GpuDisplay，改看本次开机的启动项有没有 RKGPUDISPLAY（驱动在 DriverEntry 读同一个值：
//   见 dispout_core.c 的启动显示判定）。两者任一为真即按"有显示"判，旧路径的预期不变。来源进 INFO 行
//   （from=boot_option / registry / forced / none）；-GpuDisplay 0|1 强制预期，电脑上测两条路径用。
//   源数（NumOfSources）不进预期，只打 INFO（enum 取枚举结果，open 按 LUID 从枚举结果取）。依据：系统在
//   所有适配器上都报 0，两条路径都一样——旧路径上正在出画面的 rk3588disp 也是 sources=0
//   新路径上 display=1 的我们的适配器是 sources=0
//   。形态只看 render / display / soft / 版本。
//   shapetest           enum / open 的形态判据自测（电脑上跑，不需要开发板）：把板上实测的适配器数值喂进 enum / open 共用的
//                      判断函数，逐条核对接受与拒绝（含新路径 display=1 而 sources=0）。
//   balancetest         alloc 的对象判据自测（电脑上跑）：板上全局差值配本进程 4/4，另含本进程不平衡与 -Procs 反例。
//   wddmcaps            读 2.7、2.9、3.0、3.1 四代能力结构（KMTQAITYPE_WDDM_2_7/2_9/3_0/3_1_CAPS）并逐位打印；
//                      2.7 查不到判 FAIL，更高代查不到只记 INFO。
//   features            D3DKMTIsFeatureEnabled 查驱动类特性 0～5、31～37，打印版本、enabled、known、drv、cfg。
//   protsess            试建一个受保护会话——OpenAdapterFromLuid → CreateDevice → 建监控栅栏
//                       （D3DDDI_MONITORED_FENCE，初值 0）→ D3DKMTCreateProtectedSession（设备 + 栅栏，不带私有数据）。
//                       驱动不挂受保护会话 DDI，应用的调用由 dxgkrnl 直接回失败；判据：建失败 = PASS、建成功 = FAIL、
//                       没认到我们的适配器 = SKIP。万一建成功：先 D3DKMTQueryProtectedSessionStatus 再
//                       D3DKMTDestroyProtectedSession。系统在驱动没挂会话 DDI 时回哪个码没有文档约定，PROTSESS 行
//                       的取值由板上定。
//   escmatrix           逐码只读探针——建设备后对只读码各发一次参数合法的请求（0x800/0xE00/0xE01/0xE03/
//                       0xE04/0xE08/0xC00/0xC04/0xC40/0xC80、0xC0B+0xC0C 成对、码表外的 0xD00、带 DriverKnownEscape
//                       的 0xE00），每码一行 `ESC code=… nt=… status=…`，末行 RESULT 带 codes=<n>。只记录
//                       不判：宿主与来宾各跑一次，来宾一侧按码表的来宾属性（RKGPU_ESCF_GUEST）判，预期表在
//                       docs\virtualization\kmd-pv\escape-policy\testing.md。没有本驱动的适配器时打原因、非 0 退出。
//   clock <mhz>...      Escape 0xE06 GPU_CLOCK——运行中切换 GPU 频率（管理级 + Level 2）。位置参数是逐档
//                      的目标 MHz（198/297/396/594/750），按顺序循环，两次切换之间停 50 ms；-Rounds N 循环整串 N 轮，
//                       -Seconds N 至少跑 N 秒（板上 10 分钟轮换：`clock 198 594 750 -Seconds 600`）。每档一行
//                       `CLOCK PASS|FAIL request_mhz=… applied_mhz=… sel=… div_first=…`，末行 `CLOCK INFO switches=…`；
//                       750 档 CPLL 核对不过时驱动回落到 594，记 INFO。切换不关门控。0 是"清除工具设定"：驱动清掉
//                       0xE06 设定的档、恢复按负载选档，不换档；工具记一行 CLOCK INFO（清掉测试留下的工具档不必重启
//                       GPU 设备）。-Unchecked 跳过本地五档检查，
//                       把目标频率原样交给驱动（只用于在板上检查内核驱动对表外频率的拒绝分支；驱动拒绝时
//                       记一行 `W`，工具报 CLOCK FAIL、末行 fail=1、非 0 退出；CLOCK INFO 首行多 unchecked=1）。
//   counters            读 0xE01，打印 QAI 类型计数（未知类型也打印）、DDI 计数、三路中断、DPC、分页引擎计数；
//                      另打 paging_ext、适配器 alloc_counts 与本进程 process_alloc_counts。
//   scanseg             光圈段（段 1）的测试分配探针。先读 0xE03 DISP_STATE：光圈大小 0（vop_mmu
//                      未就绪、光圈段不可用）只打 INFO。光圈可用时 CreateAllocation2（8 MiB，
//                      RKG_ALLOC_PRIV_F_SCANOUT_TEST）→ MakeResident + 分页 fence → 复读 0xE03 核 MAP +1、TestAllocSeg=1、
//                      段内地址落在光圈内 → Lock2 全 8 MiB 写样式、读回、重锁再比对 → Evict 换出、MakeResident 换入，
//                      复读 0xE03 核 UNMAP/MAP 各 +1、再读回同一组样式 → 销毁分配与分页队列。验收行 `T4B-M13`～`T4B-M19`。
//                      0xE03 布局见共享头 §16。
//   alloc               显存探针：CreateAllocation2（私有数据 = 共享头的 RKG_ALLOC_PRIV2）
//                      → [ReserveGpuVirtualAddress] → MapGpuVirtualAddress → MakeResident + 分页 fence → Lock2 往返 → Evict →
//                      再驻留 → 逐个销毁；验收行 `T4B-M<nn> …`（nn = M 项编号），0xE01 前后差值。参数：
//                      [-Sizes a,b,…] [-Flags nocpu,uncached,exclusive] [-Prot ro,noexec,uncached] [-Va default|low|high]
//                      [-Rounds N] [-Keep ms] [-DryRun] [-Procs N [-Kill k]] [-Evict] [-Pressure MiB]（-Child/-Ppid 内部用）。
//                      [-Protection write,execute] 直接填 D3DDDI_MAPGPUVIRTUALADDRESS.Protection 的
//                      Write/Execute 位（缺省 write,execute = 0x3；"none" = 两位全清 → 退出 64：这是本工具定的
//                      工具侧记号约束，不是 KMD 拒绝——paging.c 的 Protection 译法只把 Protection 0x0 译成 READONLY|NOEXEC
//                      （只读不可执行页），-Prot ro,noexec 合并后同为 0x0 也不拦）；-Procs 下经 BuildChildCmd 转发给子进程；
//                      walk 的 M03 行补 xn= 列，新 M20 行 step=xn_bit 按 KMD 位定义（mcupt.c McuPtAttr：NOEXEC → UXN|PXN，
//                      mcupt.h MCUPT_PTE_XN）端到端判 Protection.Execute。
//                      详见下文 alloc 段与 tools/README.md。open 的 qai_umdrivername 期望按 ComputeOnly 分流。
//                      映射与驻留之后自动走表（0xE02，M3/M4/M11）；M12 按 0xE01 的对象计数判。
//                      -Evict 在"Evict → 再驻留"之间插 M05 段（页表驱逐：落定 → Free 全部映射 → 0xE01 差值 →
//                      重 Map → 判定）；-Pressure <MiB> 在 Evict 前造内存压力（64 MiB 块建 + 驻留，失败/被拒就停记 INFO）。
//   histbuf             历史缓冲的分配探针：能力位 rkgpu_version.caps 有 RKGPU_CAP_HISTORY_BUFFER 时才继续（没有时
//                      打 SKIP、退出 0）；建 4 KiB、私有数据带 RKG_ALLOC_PRIV_F_HISTORY_BUFFER 的分配 → Lock2 写头与
//                      3 个时间戳、读回相同（解锁重锁再比对）→ 同一标志再带 F_SCANOUT、以及建成共享资源都应被内核拒。
//                      每步一行 `histbuf: <step> ok|FAIL - …`。
//   walk -Va <va>[,…]   0xE02 PT_WALK——在本进程的 GPU 地址空间里走表，打印各级表 PA、描述符原值、是否落 KMD 叶表、
//                      叶描述符属性（AttrIdx/SH/AP/XN）。叶表属性按描述符原值判；与内核日志的比对由板上脚本做。管理级。
//   heap                0xC0B TILER_HEAP_CREATE / 0xC0C DESTROY——create {vm_id 0, initial 2,
//                      chunk 2 MiB, max 4, target 1}，判 handle（进程内 heap id）、两个出参 VA 落本进程的内核预留区，
//                      0xE02 走表 ctx/chunk（管理级，非管理员降 INFO）、0xC80 kernel_bo_bytes 四点、0xE01 kobj_map/unmap
//                      平衡、错误路径（max_chunks=0 / chunk 非页对齐 / vm_id≠0 → EINVAL）；`T4B-H<nn>` 行；-DryRun 只打计划。
//   state               0xC04 VM_GET_STATE / 0xC0A GROUP_GET_STATE——vm_id=0 → status 0 且
//                      state == USABLE；vm_id=3 → EINVAL；0xC0A 不带 hContext → 驱动收到 NULL → EINVAL；带伪造
//                      hContext（hDevice 的值）→ dxgkrnl 层或驱动拒（记录返回码，INFO）。真实上下文的语义验证
//                      （-Fault 后 FATAL_FAULT、-Hang 后 TIMEDOUT）要 CreateContextVirtual，在 kmtsmoke（-GroupState）。
//                      出参发送前预置哨兵 0xFFFFFFFF，S01 核被改写且在枚举内，
//                      S02/S03 拒绝路径核哨兵原样（防止"没写回 / 偏移错也 PASS"）。
//                      `T4B-S<nn>` 行；-DryRun 只打计划。板上对 MCDM 适配器一律 -All（缺省枚举看不到 compute-only）。
//   offer               显存让出与收回：段 1 建 3 个 32 MiB 分配、写图样——0 号保持 Lock2 映射去让出（看在用计数），
//                      1 号解锁后 Flags 0 让出、2 号解锁后 OfferImmediately 让出；再按 -OfferPressure <MiB> 建 32 MiB 块压力
//                      （缺省 384、上限 512，段 1 额度 256 MiB），一次 ReclaimAllocations2 收回、等分页 fence、逐个读回
//                      （DISCARDED / NOT_COMMITTED 先重写再读）；前后各取一次 0xE01。`T4B-O<nn>` 行；让出 / 收回的返回码与
//                      pResults 是记录，不是判据——建分配 / 驻留 / Lock2 失败才 FAIL。故障注入开关要改注册表，不试，
//                      只打 not tried (registry)。没认到我们的适配器 / 外来适配器 → INFO、退出码 0。
//   segpower            用 D3DKMTQueryStatistics 读适配器的段数与每个段的 PowerFlags（待机 / 休眠 / 部分休眠
//                      三个保留位），一个段一行 `SEGPOWER`。三个保留位不是 1/1/0、1/0/1、1/0/0、0/0/0 之一 → FAIL。
//                      板上判据：两个段都是 1/1/0，与 `start device` 的段日志相符。
//   dispresume          Escape 0x814 模拟固件接管一次——第一个口写回接管时记下的固件帧缓冲与时序、第二个口
//                      待机、停 1 s（固定，不做参数）、再调 RkgDispAdapterPowerUp 接管回来。画面：桌面 → 开机画面约
//                      1 s → 桌面，只切换一次。每步一行 `DISPRESUME`；驱动只在 PowerCycleTest = 1 时受理。
//   hwcnt [-Samples N] [-IntervalMs M]
//                      Escape 0x815：按间隔取 N 次 Mali 硬件性能计数器样本（缺省 5 次、1000 ms），打印环的位置、每块的块头与
//                      非零计数器（名字按 Mali-G710 硬件布局）。管理级 + Level 2；驱动的 HwCounters 不是 1 时判 FAIL、非 0 退出。
//   bstor               共享后备存储的测试入口（Escape 0x816）：建一块 64 KiB、段 1、共享、私有数据带
//                      RKG_ALLOC_PRIV_F_SHARE_KMD 与随机 Label 的分配，Lock2 取用户态地址，经 0x816 读 16 字节、
//                      再带 Flags bit0 写图样 B 并读回，核对用户态地址看到 B；Offset 65528 期望 INVALID_PARAMETER，
//                      不存在的 Label 与销毁后的原 Label 期望 found=0（按资源句柄同步销毁：AssumeNotInUse +
//                      SynchronousDestroy，否则系统推迟销毁、查询时驱动还没摘链）。管理级 + Level 2；适配器没有
//                      RKGPU_CAP_SHARE_BACKING_STORE 时打 SKIP 行并以 0 退出。每步一行 `bstor:`。
//   cpuevent            KMD CPU 事件的用户态验证（文档 KMD-UAPI-CPUEV）：建一个自动复位的 Win32 事件与带 SignalByKmd
//                      的 D3DDDI_CPU_NOTIFICATION 同步对象（带 hDevice，系统随即调 CreateCpuEvent），发已知 Escape
//                      CPUEVENTUSAGE（类型 2）把用途报给驱动（Usage[0] = DEBUG | RESET），再发一次 0x817 CPUEV_FIRE
//                      让驱动置位一次；之后核对只置位一次、Usage[0] 的保留位被拒、销毁同步对象之后不再置位。
//                      -reset 另发一次 0xCC0 的 RESET（手动复位引擎也置位一次），不带时跳过并打一行说明。
//                      适配器没有 RKGPU_CAP_KMD_CPU_EVENT 时打 SKIP 行并以 0 退出。每步一行 `cpuevent:`。
//                      不画任何画面。
//   miracast [-Want <NOT_SUPPORTED|IHV|MS>]
//                      投屏判定的读数工具：对每个适配器查询系统给的 Miracast 驱动类型
//                      （KMTQAITYPE_QUERY_MIRACAST_DRIVER_TYPE）与配套驱动名（KMTQAITYPE_MIRACASTCOMPANIONDRIVERNAME），
//                      每个适配器一行 `MIRACAST`。不带 -Want 时只读、只记录：查询失败原样记 NTSTATUS，不判 PASS/FAIL，
//                      末行 pass 恒为 0、退出码 0。带 -Want 时另判本驱动那一行（ours=1）：相符记一项 PASS，不符写一行
//                      ERR（带开关 PostComp 的读数）并记 FAIL；没有本驱动的适配器时写 ENV 行，整次记 skip。
//                      不依赖无线网卡，输出行含义见 docs/display/miracast/inbox-stack/reference.md。
//   pfn [-Target <0|1|2>] [-Time <100ns>] [-Frames <n>] [-Source <0|1|2>]
//                      周期帧通知（周期监控栅栏）的间隔与提前量：先按 QueryDisplayConfig 查目标所接的源（-Source
//                      覆盖，只供排查），目标没有活动路径时打 SKIP 行并以 0 退出；再建一个
//                      D3DDDI_PERIODIC_MONITORED_FENCE（缺省目标 0、Time 20000 = 2 ms、120 帧），一个线程从建好时的
//                      栅栏值起逐次等下一次通知，另一个线程同时等该源的垂直
//                      同步，两次到达的 QPC 差就是通知相对垂直同步的提前量。打印通知数与两面间隔、提前量的均值与
//                      极值，判据：建成功、通知数等于帧数、两面平均间隔相差不超过 1%、平均提前量与 Time 相差不超过
//                      500 µs。再试一次 Time 为两帧（333334），只记录是否被拒。不开窗口、不画任何东西。
//                      判据门槛的由来见 docs/testing/board/kmt-tools/README.md。
//   scanline [-Target <0|1|2>] [-Source <0|1|2>] [-Samples <n>]
//                      扫描行查询：对本适配器的每条活动路径（或只对 -Target 给的目标）按 QueryDisplayConfig 取源号与
//                      时序，在该源上连续调 D3DKMTGetScanLine（缺省 400 次，上限 20000，两次之间按 QPC 自旋约 250 µs），
//                      每个目标判 calls、range、vblank、monotonic、wraps 五项，行速只记录。目标没有活动路径时打 SKIP 行。
//                      复制拓扑时一个源只取样一次，读数属于哪个目标按消隐时的行号判定，其余目标不取样。
//                      -Source 只随 -Target，只供排查。不画任何东西。
//   -Log <path>         全部输出同时写到该文件（SSH 抓回）。用 CreateFile(FILE_APPEND_DATA) + 每行一次 WriteFile：
//                      CRT 的追加是"写前 seek 到末尾再写"，多进程写同一文件不原子，可能互相覆盖（ucrt lowio/write.cpp）。
//   -GpuDisplay 0|1     强制 enum / open 的显示预期（1 = 有显示：display=1；源数只打 INFO），
//                       不读注册表与启动项。
//                      电脑上测两条路径的预期用；板上不给，按本机现状判。
//   -Adapter <luid-hex> 指定适配器：64 位十六进制（可带 0x），或 "<high>:<low>"。缺省自动认我们的适配器：
//                      先试 QAI(UMDRIVERPRIVATE) 应答的 RKG_QAI_PRIV_MAGIC，失败退回 DRIVER_DESCRIPTION 含 "RK3588"/"Mali"；
//                      自动选择跳过 ADAPTERTYPE render=0（display-only，如 rk3588disp）与 soft=1 的适配器，同等条件下
//                      qai-magic 优先于 desc-match（开发板实测）；都没有就列出所有适配器并以 INFO 结束（退出码 0）。
//   -v                  打印每次 D3DKMT Escape 的细节。
// 末行：除用法错外，每个子命令最后都打一行 `RESULT pass=<n> fail=<n> skip=<n> exit=<退出码>`，格式与判定契约见
// mesa/tests/common/probe_result.h。pass 是通过的检查项（PASS / ok 行），fail 是 FAIL 行数，skip 是 SKIP 行与未核对的
// 读数；子命令没走到判据就以 INFO 结束（没认到我们的适配器、-DryRun）或只记录不判时 pass 为 0、skip 至少为 1。
// escmatrix 另带 codes=<n>，-Procs 子进程另带 proc=<i>。
// 退出码：0 = 无 FAIL（含 INFO 结束）；1 = 有 FAIL；2 = 参数/用法错；64 = alloc -Protection none（两位全清；
// 记号约束：本工具的约定，不是 KMD 拒绝——KMD 把 0x0 映成只读不可执行页；按用法错处理但给独立码以便区分）。
// -Procs 子进程另有：3 = FAIL 全是 CreateAllocation2
// 被拒；0x20000000 | 位掩码 = 有别的 FAIL，位 0..20 = M00..M20、位 21 = T4A 行（父进程据此把"子进程自己的
// FAIL"与 M12 分开；M20 = xn_bit）；被父进程结束 = 0xDEAD。输出每行一次 WriteFile（见 EmitLine）。
//
// PC（x64，别人的 GPU）上只自测 enum / open / loopback 的通用路径；escctx / irqtest / counters 与
// "我们的适配器"判定依赖 WDDM 版驱动，逻辑按共享头写、电脑上只保证编译通过。
#define _CRT_SECURE_NO_WARNINGS 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>      // NTSTATUS（d3dkmthk.h 用它但自己不定义；windows.h 也不给）
#include <d3dkmthk.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kmtprobe_abi.h"                // = driver/rk3588gpu_wddm.h
#include "../driver/rk3588gpu_uapi.h"    // struct rkgpu_version（= RKG_QAI_VERSION_OUT）、RKGPU_ST_*
#include "../mesa/tests/common/probe_result.h"   // 末行 RESULT 的格式（PROBE_RESULT_FMT）与判定契约

#define KMP_TOOL        "kmtprobe"
#define KMP_MAX_SIZES   16        // loopback 一次最多传的档数
#define KMP_SLOW_ESC_MS 2000u     // Level 2 Escape 超过它打观察行（CtlLock 等待有上限；TdrDdiDelay 缺省 5 s）

static HANDLE g_log;            //  = CreateFile(FILE_APPEND_DATA) 的句柄（NULL = 没开；之前是 FILE* "abN"，见 EmitLine）
static int   g_fail;            // FAIL 行计数
static int   g_pass;            // 通过的检查项数（末行 RESULT 的 pass）：LinePass 自动计入；自己用 Say 打结论行
                                // （ok、PASS）的子命令在通过处计入
static int   g_skip;            // 没有判定的项数（末行 RESULT 的 skip）：SKIP 行、未核对的读数各记一项。打 SKIP 行后
                                // 整个子命令就此结束的分支返回 2，main 按 INFO 结束换算（退出码 0，末行 pass 记 0）
static int   g_allocRefused;    // 本进程 CreateAllocation2 被拒（M09 FAIL）的次数；-Procs 子进程的 FAIL 全是这一类时以
                                // KMP_CHILD_EXIT_REFUSED 退出，父进程据此不把它的早退算 M12 FAIL（M09 的后果）
static uint32_t g_failMask;     // FAIL 行的 M 位掩码（位 0..20 = M00..M20，位 21 = T4A 行；LineFail 里置位）。
                                // -Procs 子进程以 KMP_CHILD_EXIT_MFAIL | g_failMask 退出，父进程据此知道是哪几个 M
static int   g_verbose;
static char  g_adapterArg[128]; // -Adapter 的原文
static char  g_logPath[MAX_PATH]; // -Log 的原文（alloc -Procs 把它转给子进程，所有进程的行落同一个文件）
static int   g_childIndex;      // alloc -Procs 的子进程序号（1..N；0 = 不是子进程）：子进程的验收行带 proc=<i>

// Item ≥ KMP_M_BASE 的验收行打成 `T4B-M<nn>`（nn = M 项编号；M00 = 计划/准备/收尾等不属于任何 M 项的行；
// M20 = step=xn_bit），其余打成 `T4A-<nn>`
#define KMP_M_BASE  1000
#define KMP_M(n)    (KMP_M_BASE + (n))
// heap 子命令的验收行打成 `T4B-H<nn>`（H 编号见 CmdHeap 的头注释；不在 M 编号体系里，
// FAIL 的退出码掩码归 T4A 位——heap 不参与 -Procs 子进程）
#define KMP_H_BASE  2000
#define KMP_H(n)    (KMP_H_BASE + (n))
// state 子命令的验收行打成 `T4B-S<nn>`（S 编号见 CmdState 的头注释；同 H——不在 M 编号体系里，
// FAIL 的退出码掩码归 T4A 位，不参与 -Procs 子进程）
#define KMP_S_BASE  3000
#define KMP_S(n)    (KMP_S_BASE + (n))
// offer 子命令的验收行打成 `T4B-O<nn>`（同 H/S——不在 M 编号体系里，FAIL 的退出码掩码归 T4A 位）
#define KMP_O_BASE  4000
#define KMP_O(n)    (KMP_O_BASE + (n))
#define KMP_LINE    4096        // 一行的上限（超出截断；现有最长的行是 enum 的适配器行，约 500 B）

// -Procs 子进程"有 FAIL 且不全是被拒"时的退出码 = KMP_CHILD_EXIT_MFAIL | 位掩码（位 0..20 = M00..M20 的 FAIL，
// 位 21 = T4A 行的 FAIL；含 M20 位）。取值避开：0（无 FAIL）、1（旧版"有 FAIL"；新子进程不再回 1）、2（用法错）、
// 3、0xDEAD（被父进程结束）、259（STILL_ACTIVE）、NTSTATUS 错误/警告段（0xC…/0x8…）、调试器终止码 0x40010004。
#define KMP_CHILD_EXIT_MFAIL  0x20000000ul
#define KMP_CHILD_MBIT_T4A    (1ul << 21)
#define KMP_CHILD_MASK_BITS   0x003FFFFFul

// ---- 输出 ------------------------------------------------------------------------------------------------------------

// 一整行一次系统写（Line 不带换行，这里补 \r\n）。UCRT 的 _IONBF 仍可能把行拆成两次写：缓冲区大小 2（setvbuf.cpp），
// fwrite 对剩余 ≥ 2 字节的部分一次 _write 写"剩余 − 剩余 % 2"个字节，最后 1 个字节另一次 _write（ucrt lowio/write.cpp）——
// 正文为偶数的行（连 \n 是奇数）正好分两次写。因此这里不经 CRT stdout，直接对句柄一次 WriteFile（行 ≤ 4 KiB，
// 读取方持续排空管道时不会与别的进程的行交错）。
static void
EmitLine (const char *Line)
{
  char   Buf[KMP_LINE + 2];
  size_t L = strlen(Line);
  HANDLE Out;

  if (L > KMP_LINE) {   // 超长行截断（Say/LineV 已经截在 KMP_LINE − 1，这里只是兜底），行尾仍是 \r\n
    L = KMP_LINE;
  }
  memcpy(Buf, Line, L);
  Buf[L] = '\r';
  Buf[L + 1] = '\n';
  Out = GetStdHandle(STD_OUTPUT_HANDLE);
  if (Out != NULL && Out != INVALID_HANDLE_VALUE) {
    DWORD Written = 0;

    WriteFile(Out, Buf, (DWORD)(L + 2), &Written, NULL);    // 失败（如管道已断）忽略：行内容尽力而为
  }
  if (g_log != NULL && g_log != INVALID_HANDLE_VALUE) {
    DWORD Written = 0;

    WriteFile(g_log, Buf, (DWORD)(L + 2), &Written, NULL);  // FILE_APPEND_DATA 打开：每次写原子地落在当时的文件末尾
  }
}

// 逐行输出（stdout 无缓冲 + 可选 -Log 文件），验收行 = `T4A-<nn> <PASS|FAIL|INFO> <k=v ...>`（
// 另有 WARN = 观察项超阈值，不计 FAIL）；另有 `T4B-M<nn> …`（alloc）
static void
Say (const char *Fmt, ...)
{
  char    Line[KMP_LINE];
  va_list Ap;

  va_start(Ap, Fmt);
  vsnprintf(Line, sizeof(Line), Fmt, Ap);
  va_end(Ap);
  EmitLine(Line);
}

static void
LineV (int Item, const char *Verdict, const char *Fmt, va_list Ap)
{
  char Line[KMP_LINE];
  int  N;

  if (Item >= KMP_O_BASE) {
    N = snprintf(Line, sizeof(Line), "T4B-O%02d %s ", Item - KMP_O_BASE, Verdict);
  } else if (Item >= KMP_S_BASE) {
    N = snprintf(Line, sizeof(Line), "T4B-S%02d %s ", Item - KMP_S_BASE, Verdict);
  } else if (Item >= KMP_H_BASE) {
    N = snprintf(Line, sizeof(Line), "T4B-H%02d %s ", Item - KMP_H_BASE, Verdict);
  } else if (Item >= KMP_M_BASE) {
    N = snprintf(Line, sizeof(Line), "T4B-M%02d %s ", Item - KMP_M_BASE, Verdict);
  } else {
    N = snprintf(Line, sizeof(Line), "T4A-%02d %s ", Item, Verdict);
  }
  if (g_childIndex > 0 && N > 0 && N < (int)sizeof(Line)) {
    N += snprintf(Line + N, sizeof(Line) - (size_t)N, "proc=%d ", g_childIndex);
  }
  if (N > 0 && N < (int)sizeof(Line)) {
    vsnprintf(Line + N, sizeof(Line) - (size_t)N, Fmt, Ap);
  }
  EmitLine(Line);
}

static void
LineInfo (int Item, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Item, "INFO", Fmt, Ap);
  va_end(Ap);
}

static void
LinePass (int Item, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Item, "PASS", Fmt, Ap);
  va_end(Ap);
  g_pass++;
}

static void
LineFail (int Item, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Item, "FAIL", Fmt, Ap);
  va_end(Ap);
  g_fail++;
  // 记下 FAIL 属于哪个 M（位 0..20 = M00..M20）或 T4A（位 21），-Procs 子进程的退出码带上它
  if (Item >= KMP_M_BASE && Item - KMP_M_BASE <= 20) {
    g_failMask |= 1u << (Item - KMP_M_BASE);
  } else {
    g_failMask |= KMP_CHILD_MBIT_T4A;
  }
}

// 观察项超阈值只记 WARN，不计 FAIL、不影响 RESULT 与退出码
static void
LineWarn (int Item, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Item, "WARN", Fmt, Ap);
  va_end(Ap);
}

// NTSTATUS 转十六进制字符串（环形 8 槽：一条消息里可以放多个）
static const char *
Ntx (LONG St)
{
  static char Buf[8][12];
  static int  Slot;

  Slot = (Slot + 1) & 7;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX", (unsigned long)(ULONG)St);
  return Buf[Slot];
}

// 信封 status / 通道 NTSTATUS 的短名（RKGPU_ST_* 的 errno 名，rk3588gpu_uapi.h；其余是常见的通道级失败）
static const char *
StName (LONG St)
{
  switch ((ULONG)St) {
  case (ULONG)RKGPU_ST_OK:          return "OK";
  case (ULONG)RKGPU_ST_EACCES:      return "EACCES";
  case (ULONG)RKGPU_ST_EINVAL:      return "EINVAL";
  case (ULONG)RKGPU_ST_EOPNOTSUPP:  return "EOPNOTSUPP";
  case (ULONG)RKGPU_ST_ENODEV:      return "ENODEV";
  case (ULONG)RKGPU_ST_EBUSY:       return "EBUSY";
  case (ULONG)RKGPU_ST_ETIME:       return "ETIME";
  case (ULONG)RKGPU_ST_EIO:         return "EIO";
  case (ULONG)RKGPU_ST_ENOMEM:      return "ENOMEM";
  case (ULONG)RKGPU_IRP_ST_REVISION_MISMATCH: return "REVISION_MISMATCH";
  case 0xC0000010UL:                return "INVALID_DEVICE_REQUEST";
  case 0xC0000023UL:                return "BUFFER_TOO_SMALL";
  case 0xC0000001UL:                return "UNSUCCESSFUL";
  case 0xC0000206UL:                return "INVALID_BUFFER_SIZE";
  default:                          return "?";
  }
}

// "0xXXXXXXXX(名字)"
static const char *
Nts (LONG St)
{
  static char Buf[8][48];
  static int  Slot;

  Slot = (Slot + 1) & 7;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX(%s)", (unsigned long)(ULONG)St, StName(St));
  return Buf[Slot];
}

static const char *
U64x (unsigned long long V)
{
  static char Buf[4][20];
  static int  Slot;

  Slot = (Slot + 1) & 3;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%016llX", V);
  return Buf[Slot];
}

static const char *
LuidStr (LUID L)
{
  return U64x(((unsigned long long)(ULONG)L.HighPart << 32) | (ULONG)L.LowPart);
}

static uint32_t
Align8 (uint32_t V)
{
  return (V + 7u) & ~7u;
}

// wchar → UTF-8（描述串打印用；失败给空串）
static void
WToUtf8 (const WCHAR *W, char *Dst, size_t DstBytes)
{
  int N;

  Dst[0] = '\0';
  if (W == NULL) {
    return;
  }
  N = WideCharToMultiByte(CP_UTF8, 0, W, -1, Dst, (int)DstBytes - 1, NULL, NULL);
  if (N <= 0) {
    Dst[0] = '\0';
  }
}

// 本进程是否 elevated（管理级 Escape 码的前提；与 0xE01 esc_flags 的 ADMIN 位对照）
static int
SelfElevated (void)
{
  HANDLE          Tok = NULL;
  TOKEN_ELEVATION El;
  DWORD           Len = 0;
  int             Yes = 0;

  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Tok)) {
    if (GetTokenInformation(Tok, TokenElevation, &El, (DWORD)sizeof(El), &Len)) {
      Yes = (El.TokenIsElevated != 0);
    }
    CloseHandle(Tok);
  }
  return Yes;
}

// ---- Escape 码表（共享头 RKGPU_ESC_ATTR_LIST 投影；内核分发表与本表同源） -------------------------------------

typedef struct ESCINFO {
  const char *Name;
  uint32_t    Code;
  uint32_t    Flags;    // RKGPU_ESCF_*
  uint32_t    InSize;   // 入 args_size（INPLACE = 结构大小；第 0 段风格 = 入参大小，无入参 = 0）
  uint32_t    OutMin;   // 出参容量（total_size − 32）下限
} ESCINFO;

#define KMP_ESC_ROW(name, code, flags, in_size, out_min) \
  { #name, (uint32_t)(code), (uint32_t)(flags), (uint32_t)(in_size), (uint32_t)(out_min) },
static const ESCINFO EscTable[] = {
  RKGPU_ESC_ATTR_LIST(KMP_ESC_ROW)
};
#undef KMP_ESC_ROW
RKGPU_W_STATIC_ASSERT(sizeof(EscTable) / sizeof(EscTable[0]) == RKGPU_ESC_COUNT, "kmtprobe escape table rows");

static const ESCINFO *
EscFind (uint32_t Code)
{
  size_t I;

  for (I = 0; I < sizeof(EscTable) / sizeof(EscTable[0]); I++) {
    if (EscTable[I].Code == Code) {
      return &EscTable[I];
    }
  }
  return NULL;
}

// ---- 枚举与 QAI ------------------------------------------------------------------------------------------------------

typedef struct AINFO {
  LUID                Luid;
  ULONG               Sources;
  NTSTATUS            NtType;
  D3DKMT_ADAPTERTYPE  Type;
  NTSTATUS            NtVer;
  UINT                Ver;                 // KMTQAITYPE_DRIVERVERSION 的值：1300 = WDDM 1.3、2600 = 2.6、2700 = 2.7、3200 = 3.2
  NTSTATUS            NtDesc;
  char                Desc[256];
  NTSTATUS            NtUmd;
  char                Umd[MAX_PATH];
  NTSTATUS            NtPriv;              // QAI(UMDRIVERPRIVATE) 的探测结果
  int                 Ours;                // 1 = 认出是我们的适配器
  int                 OursDisplay;         // 1 = 我们家的 display-only 适配器（rk3588disp：desc-match、render=0；不答 QKGR）
  const char         *How;                 // 识别或排除依据：qai-magic / desc-match / excluded-indirect
} AINFO;

// 开发板实测：rk3588disp（"RK3588 display (display-only skeleton)"，type 0x102）按 desc-match
// 也认成 ours 且枚举排第一，自动选择选中它 → open/escctx/... 全 FAIL（它没有 Escape / QKGR）。自动选择只要渲染适配器：
// ADAPTERTYPE 查得到时 render=0 或 soft=1 一律不选（查不到的照旧可选，open 再判）。MCDM（0x901）与 wddm 变体（Display 类 render-only）都过。
static int
IsRenderPick (const AINFO *Ai)
{
  return Ai->Ours && !(Ai->NtType == 0 && (Ai->Type.RenderSupported == 0 || Ai->Type.SoftwareDevice != 0));
}

// QAI(UMDRIVERPRIVATE) 的请求/应答缓冲（共享头 §7）：[0,20) RKG_QAI_PRIV_HDR，载荷紧跟在偏移 20（不是 8 对齐的 24——
// 所以只按字节缓冲 + memcpy 取，不拿"头 + 结构"的复合结构去套）。256 B ≥ 20 + 152（VERSION 载荷）。
#define KMP_QAI_BUF       256u
#define KMP_QAI_PAYLOAD   ((uint32_t)RKG_QAI_PRIV_PAYLOAD_OFFSET)   // 共享头 §7 的常量（09 R2-a）

static void
QaiPrivRequest (uint8_t *Buf)
{
  RKG_QAI_PRIV_HDR H;

  memset(Buf, 0, KMP_QAI_BUF);
  memset(&H, 0, sizeof(H));
  H.Magic = RKG_QAI_PRIV_MAGIC;
  H.Version = (uint16_t)RKG_QAI_PRIV_VERSION;
  H.Type = (uint16_t)RKG_QAI_VERSION;
  memcpy(Buf, &H, sizeof(H));
}

static NTSTATUS
Qai (D3DKMT_HANDLE hAdapter, KMTQUERYADAPTERINFOTYPE Type, void *Buf, UINT Size)
{
  D3DKMT_QUERYADAPTERINFO Q;

  memset(&Q, 0, sizeof(Q));
  Q.hAdapter = hAdapter;
  Q.Type = Type;
  Q.pPrivateDriverData = Buf;
  Q.PrivateDriverDataSize = Size;
  return D3DKMTQueryAdapterInfo(&Q);
}

// -All：改用 D3DKMTEnumAdapters3 并把 compute-only / display-only 适配器也列进来（MCDM 变体不在 EnumAdapters2 的
// 缺省枚举里；接口探针回归的"缺省枚举不含我们"一项用不带 -All 的 enum 验，"EnumAdapters3 能列出"用 -All 验）
static int g_enumAll = 0;

// D3DKMTEnumAdapters2 两段式：先拿个数（pAdapters = NULL），再拿数组（调用方 free）
static NTSTATUS
EnumAdapters (D3DKMT_ADAPTERINFO **Arr, ULONG *Count)
{
  D3DKMT_ENUMADAPTERS2 E;
  D3DKMT_ENUMADAPTERS3 E3;
  D3DKMT_ADAPTERINFO  *A;
  NTSTATUS             Nt;

  *Arr = NULL;
  *Count = 0;
  if (g_enumAll) {
    // SDK 26100 的 gdi32.lib 没有导出 D3DKMTEnumAdapters3（LNK2019），gdi32.dll 里有：运行时取地址
    typedef NTSTATUS (APIENTRY *PFN_EnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);
    PFN_EnumAdapters3 Enum3 = (PFN_EnumAdapters3)(void *)GetProcAddress(GetModuleHandleA("gdi32.dll"), "D3DKMTEnumAdapters3");

    if (Enum3 == NULL) {
      return (NTSTATUS)0xC00000BBL;   // STATUS_NOT_SUPPORTED：这台机器的 gdi32 没有 EnumAdapters3
    }
    memset(&E3, 0, sizeof(E3));
    E3.Filter.IncludeComputeOnly = 1;
    E3.Filter.IncludeDisplayOnly = 1;
    Nt = Enum3(&E3);
    if ((Nt != 0 && Nt != (NTSTATUS)0xC0000023L && Nt != (NTSTATUS)0x80000005L) || E3.NumAdapters == 0) {
      return Nt;
    }
    A = (D3DKMT_ADAPTERINFO *)calloc(E3.NumAdapters, sizeof(*A));
    if (A == NULL) {
      return (NTSTATUS)0xC000009AL;
    }
    E3.pAdapters = A;
    Nt = Enum3(&E3);
    if (Nt != 0) {
      free(A);
      return Nt;
    }
    *Arr = A;
    *Count = E3.NumAdapters;
    return 0;
  }
  memset(&E, 0, sizeof(E));
  Nt = D3DKMTEnumAdapters2(&E);
  if ((Nt != 0 && Nt != (NTSTATUS)0xC0000023L && Nt != (NTSTATUS)0x80000005L) || E.NumAdapters == 0) {
    return Nt;
  }
  A = (D3DKMT_ADAPTERINFO *)calloc(E.NumAdapters, sizeof(*A));
  if (A == NULL) {
    return (NTSTATUS)0xC000009AL; // STATUS_INSUFFICIENT_RESOURCES
  }
  E.pAdapters = A;
  Nt = D3DKMTEnumAdapters2(&E);
  if (Nt != 0) {
    free(A);
    return Nt;
  }
  *Arr = A;
  *Count = E.NumAdapters;
  return 0;
}

// 纯识别函数：间接显示适配器会转发渲染驱动的 QAI，应先排除，再看 magic 与描述。
// IDD type=0x342、priv_nt=0，旧代码命中 qai-magic。
static void
IdentifyAdapter (AINFO *Ai, uint32_t ReplyMagic)
{
  Ai->Ours = 0;
  Ai->OursDisplay = 0;
  Ai->How = "";
  if (Ai->NtType == 0 && Ai->Type.IndirectDisplayDevice) {
    Ai->How = "excluded-indirect";
    return;
  }
  if (Ai->NtPriv == 0 && ReplyMagic == RKG_QAI_PRIV_MAGIC) {
    Ai->Ours = 1;
    Ai->How = "qai-magic";
  } else if (strstr(Ai->Desc, "RK3588") != NULL || strstr(Ai->Desc, "Mali") != NULL) {
    Ai->Ours = 1;
    Ai->How = "desc-match";
    // rk3588disp 不答 QKGR；答 QKGR 却 render=0 仍是渲染驱动错误，不能绕过形态判据。
    Ai->OursDisplay = (Ai->NtType == 0 && Ai->Type.RenderSupported == 0);
  }
}

// 一个适配器的全部静态信息 + "是不是我们的"探测（打开→查→关；UMDRIVERPRIVATE 请求 = RKG_QAI_PRIV_HDR{Type = VERSION}）
static void
QueryAdapterDetails (LUID Luid, AINFO *Ai)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CLOSEADAPTER        C;
  D3DKMT_UMDFILENAMEINFO     U;
  D3DKMT_DRIVER_DESCRIPTION  DescBuf;
  uint8_t                    Priv[KMP_QAI_BUF];
  RKG_QAI_PRIV_HDR           Reply;
  NTSTATUS                   Nt;

  memset(Ai, 0, sizeof(*Ai));
  Ai->Luid = Luid;
  Ai->NtType = (NTSTATUS)0xC0000001L; // STATUS_UNSUCCESSFUL：还没查到
  Ai->NtVer = Ai->NtType;
  Ai->NtDesc = Ai->NtType;
  Ai->NtUmd = Ai->NtType;
  Ai->NtPriv = Ai->NtType;
  Ai->How = "";

  memset(&O, 0, sizeof(O));
  O.AdapterLuid = Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Nt != 0) {
    Ai->NtType = Ai->NtVer = Ai->NtDesc = Ai->NtUmd = Ai->NtPriv = Nt;
    return;
  }

  memset(&Ai->Type, 0, sizeof(Ai->Type));
  Ai->NtType = Qai(O.hAdapter, KMTQAITYPE_ADAPTERTYPE, &Ai->Type, sizeof(Ai->Type));

  Ai->Ver = 0;
  Ai->NtVer = Qai(O.hAdapter, KMTQAITYPE_DRIVERVERSION, &Ai->Ver, sizeof(Ai->Ver));

  // DRIVER_DESCRIPTION 的缓冲必须是整个 D3DKMT_DRIVER_DESCRIPTION（8192 B），给小了 dxgkrnl 回 0xC000000D
  memset(&DescBuf, 0, sizeof(DescBuf));
  Ai->NtDesc = Qai(O.hAdapter, KMTQAITYPE_DRIVER_DESCRIPTION, &DescBuf, sizeof(DescBuf));
  WToUtf8(DescBuf.DriverDescription, Ai->Desc, sizeof(Ai->Desc));

  memset(&U, 0, sizeof(U));
  U.Version = KMTUMDVERSION_DX11;
  Ai->NtUmd = Qai(O.hAdapter, KMTQAITYPE_UMDRIVERNAME, &U, sizeof(U));
  if (Ai->NtUmd == 0) {
    WToUtf8(U.UmdFileName, Ai->Umd, sizeof(Ai->Umd));
  }

  // 我们的标识：应答头 magic = RKG_QAI_PRIV_MAGIC（'QKGR' = 0x514B4752，共享头 §7）；只看 NTSTATUS 不够（WARP 回成功但清零）
  QaiPrivRequest(Priv);
  Ai->NtPriv = Qai(O.hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, KMP_QAI_BUF);
  memcpy(&Reply, Priv, sizeof(Reply));
  IdentifyAdapter(Ai, Reply.Magic);

  memset(&C, 0, sizeof(C));
  C.hAdapter = O.hAdapter;
  D3DKMTCloseAdapter(&C);
}

static void
PrintAdapter (int Item, ULONG Index, const AINFO *Ai)
{
  if (Ai->NtType != 0) {
    LineFail(Item, "adapter=%lu luid=%s qai_adaptertype_nt=%s", (unsigned long)Index, LuidStr(Ai->Luid), Ntx(Ai->NtType));
    return;
  }
  LineInfo(Item, "adapter=%lu luid=%s sources=%lu type=0x%lX render=%u display=%u soft=%u post=%u "
           "hybrid_d=%u hybrid_i=%u indirect=%u para=%u acg=%u settimings=%u detach=%u computeonly=%u proto=%u "
           "runtimepm=%u wddm=%u.%u drvver=%u ours_display=%u desc=\"%s\"",
           (unsigned long)Index, LuidStr(Ai->Luid), (unsigned long)Ai->Sources, (unsigned long)Ai->Type.Value,
           Ai->Type.RenderSupported, Ai->Type.DisplaySupported, Ai->Type.SoftwareDevice, Ai->Type.PostDevice,
           Ai->Type.HybridDiscrete, Ai->Type.HybridIntegrated, Ai->Type.IndirectDisplayDevice,
           Ai->Type.Paravirtualized, Ai->Type.ACGSupported, Ai->Type.SupportSetTimingsFromVidPn,
           Ai->Type.Detachable, Ai->Type.ComputeOnly, Ai->Type.Prototype, Ai->Type.RuntimePowerManagement,
           Ai->Ver / 100u, (Ai->Ver / 10u) % 10u, Ai->Ver, (unsigned)Ai->OursDisplay, Ai->Desc);
  // ours= 只对渲染侧记 1（run-stage2-t4a.ps1 按 "ours=1" 判缺省枚举含不含我们）；display-only 同族记 ours_display=1
  Say("      ver_nt=%s desc_nt=%s umd_nt=%s umd=\"%s\" priv_nt=%s ours=%u ours_display=%u how=%s",
      Ntx(Ai->NtVer), Ntx(Ai->NtDesc), Ntx(Ai->NtUmd), Ai->Umd, Ntx(Ai->NtPriv), (unsigned)(Ai->Ours && !Ai->OursDisplay),
      (unsigned)Ai->OursDisplay, Ai->How);
}

// ---- Escape ----------------------------------------------------------------------------------------------------------

// 按码表分配一块 Escape 缓冲并放好 args_size：
//   第 0 段风格：total = align8(32 + max(入参, 出参下限, OutCap))，args_size = 入参大小（IRQ_TEST = 8，不是出参 32）；
//   INPLACE：    total = align8(32 + 结构大小 + Extra)（Extra = 回环载荷等变长尾），args_size = 结构大小。
static uint8_t *
EscAlloc (uint32_t Code, uint32_t OutCap, uint32_t Extra, uint32_t *TotalOut)
{
  const ESCINFO *Info = EscFind(Code);
  uint32_t       Body;
  uint32_t       Total;
  uint8_t       *Buf;

  *TotalOut = 0;
  if (Info == NULL) {
    return NULL;
  }
  if (Info->Flags & RKGPU_ESCF_INPLACE) {
    Body = Info->InSize + Extra;
  } else {
    Body = Info->InSize;
    if (Info->OutMin > Body) {
      Body = Info->OutMin;
    }
    if (OutCap > Body) {
      Body = OutCap;
    }
  }
  Total = Align8(RKGPU_ESC_ARGS_OFFSET + Body);
  Buf = (uint8_t *)calloc(1, Total);
  if (Buf != NULL) {
    ((rkgpu_esc_hdr *)Buf)->args_size = Info->InSize;
    *TotalOut = Total;
  }
  return Buf;
}

// Escape 发送：填信封其余字段 → D3DKMTEscape(Type = DRIVERPRIVATE, HardwareAccess = 码的 LEVEL2 位)。
// hContext：0 = 不带（缺省——dxgkrnl 给驱动的 pEscape->hContext = NULL）；非 0 = D3DKMT 侧上下文句柄，dxgkrnl 换算成
// CreateContext 回给它的驱动句柄（RKG_CONTEXT*）再进 DDI（GROUP_GET_STATE 的组定位用）。
// 返回通道 NTSTATUS（非 0 = DDI 没收/信封坏）；为 0 时真结果在 *Inner（信封 status），*Ms = 往返毫秒。
static NTSTATUS
EscSendFull (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hContext, uint32_t Code, void *Buf,
             uint32_t Total, int32_t *Inner, DWORD *Ms)
{
  const ESCINFO *Info = EscFind(Code);
  rkgpu_esc_hdr *H = (rkgpu_esc_hdr *)Buf;
  D3DKMT_ESCAPE  E;
  NTSTATUS       Nt;
  ULONGLONG      T0;
  uint32_t       ArgsIn = H->args_size;
  DWORD          Elapsed;

  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->status = 0;
  H->code = Code;
  H->user_tag = 0x54414B34ULL ^ Code; // '4KAT' ^ code，纯探针私用（内核原样回写）

  memset(&E, 0, sizeof(E));
  E.hAdapter = hAdapter;
  E.hDevice = hDevice;
  E.hContext = hContext;
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.HardwareAccess = (Info != NULL && (Info->Flags & RKGPU_ESCF_LEVEL2) != 0) ? 1u : 0u;
  E.pPrivateDriverData = Buf;
  E.PrivateDriverDataSize = Total;
  T0 = GetTickCount64();
  Nt = D3DKMTEscape(&E);
  Elapsed = (DWORD)(GetTickCount64() - T0);
  *Inner = (Nt == 0) ? H->status : 0;
  if (Ms != NULL) {
    *Ms = Elapsed;
  }
  if (g_verbose) {
    Say("      esc %s code=0x%X hw=%u hdevice=%u hcontext=%u total=%u args_in=%u nt=%s status=%s args_out=%u ms=%lu",
        Info != NULL ? Info->Name : "?", Code, E.Flags.HardwareAccess, hDevice != 0 ? 1u : 0u, hContext != 0 ? 1u : 0u,
        Total, ArgsIn, Ntx(Nt), Nts(*Inner), H->args_size, (unsigned long)Elapsed);
  }
  return Nt;
}

// 不带 hContext 的常用形态（heap/state 之外的全部现有调用点）
static NTSTATUS
EscSend (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t Code, void *Buf, uint32_t Total, int32_t *Inner,
         DWORD *Ms)
{
  return EscSendFull(hAdapter, hDevice, 0, Code, Buf, Total, Inner, Ms);
}

// 通道级失败的提示（DDI 返回值，共享头 §1"校验与结果"）
static const char *
ChannelHint (LONG Nt)
{
  switch ((ULONG)Nt) {
  case 0xC0000010UL: return "code not in the driver's table (not our KMD, or a code the driver no longer has)";
  case 0xC000000DUL: return "envelope refused (not our KMD, or size/args_size does not match the code table)";
  case (ULONG)RKGPU_IRP_ST_REVISION_MISMATCH: return "envelope abi differs (tool and driver from different packages)";
  case 0xC00000BBUL: return "adapter does not take DRIVERPRIVATE escapes (not our KMD)";
  default:           return "escape rejected (channel-level)";
  }
}

// 信封 status 的提示
static const char *
StatusHint (uint32_t Code, int32_t Inner)
{
  const ESCINFO *Info = EscFind(Code);

  switch ((ULONG)Inner) {
  case (ULONG)RKGPU_ST_EACCES:
    return (Info != NULL && (Info->Flags & RKGPU_ESCF_ADMIN) != 0) ?
           "admin-level code: needs hDevice created by an elevated administrator process" :
           "render-level code: needs hDevice";
  case (ULONG)RKGPU_ST_EINVAL:
    return "Level 2 code without Flags.HardwareAccess, or the arguments were refused";
  case (ULONG)RKGPU_ST_EOPNOTSUPP:
    return "reserved code";     // EOPNOTSUPP 只用于保留号段
  case (ULONG)RKGPU_ST_ENODEV:
    return "refused by device/engine state";
  default:
    return "driver-level failure";
  }
}

// 返回后的信封核对：magic/abi/total/code 原样；INPLACE 码 args_size 不变（第 0 段风格的出 args_size 由调用方按码核对）
static int
CheckEnvelope (int Item, const rkgpu_esc_hdr *H, uint32_t Total, uint32_t Code)
{
  const ESCINFO *Info = EscFind(Code);

  if (H->magic != RKGPU_ESC_MAGIC || H->abi != RKGPU_WDDM_ABI_VERSION || H->total_size != Total || H->code != Code) {
    LineFail(Item, "envelope_bad magic=0x%X abi=%u total=%u want_total=%u code=0x%X want_code=0x%X",
             H->magic, H->abi, H->total_size, Total, H->code, Code);
    return 0;
  }
  if (Info != NULL && (Info->Flags & RKGPU_ESCF_INPLACE) != 0 && H->args_size != Info->InSize) {
    LineFail(Item, "envelope_bad args_size=%u want=%u note=in-place codes keep args_size (shared header s1)",
             H->args_size, Info->InSize);
    return 0;
  }
  return 1;
}

// 0xE01 读一次计数快照（渲染级：必须带 hDevice；第 0 段风格：入 0、出 sizeof(rkgpu_diag_counters)，出 args_size = 同值；
// 本工具用 ABI 5 = 1064 B；驱动对 ABI 4 旧工具仍回 1048 B，不含 process_alloc）。
// 返回 1 = 成功；失败时 *Nt/*Inner 带原因，*Why 指一句说明。
static int
ReadCounters (int Item, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, rkgpu_diag_counters *Out, NTSTATUS *Nt,
              int32_t *Inner, const char **Why)
{
  uint32_t       Total;
  uint8_t       *Buf = EscAlloc(RKGPU_ESC_DIAG_COUNTERS, 0, 0, &Total);
  rkgpu_esc_hdr *H;
  int            Ok = 0;

  *Why = "";
  *Inner = 0;
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    *Why = "out of memory";
    return 0;
  }
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DIAG_COUNTERS, Buf, Total, Inner, NULL);
  H = (rkgpu_esc_hdr *)Buf;
  if (*Nt != 0) {
    *Why = ChannelHint(*Nt);
  } else if (*Inner != 0) {
    *Why = StatusHint(RKGPU_ESC_DIAG_COUNTERS, *Inner);
  } else if (CheckEnvelope(Item, H, Total, RKGPU_ESC_DIAG_COUNTERS)) {
    memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*Out));
    if (H->args_size != (uint32_t)sizeof(*Out)) {
      *Why = "out args_size is not sizeof(rkgpu_diag_counters) (this tool uses ABI 5: 1064; an ABI 4 driver writes 1048)";
    } else if (Out->magic != RKGPU_DIAG_MAGIC || Out->abi != RKGPU_WDDM_ABI_VERSION || Out->size != (uint32_t)sizeof(*Out)) {
      *Why = "counter block magic/abi/size mismatch";
    } else {
      Ok = 1;
    }
  } else {
    *Why = "envelope mismatch";
  }
  free(Buf);
  return Ok;
}

// 0xE03 DISP_STATE 读一次（公开级、只读；第 0 段风格：入 0、出 sizeof(rkgpu_disp_state)，出 args_size = 同值）。
// 信封与结构字段的核对照 ReadCounters；scanseg 只用光圈与测试分配字段，其余字段随布局一起打印。
// 返回 1 = 成功；失败时 *Nt/*Inner 带原因，*Why 指一句说明。
static int
ReadDispState (int Item, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, rkgpu_disp_state *Out, NTSTATUS *Nt, int32_t *Inner,
               const char **Why)
{
  uint32_t       Total;
  uint8_t       *Buf = EscAlloc(RKGPU_ESC_DISP_STATE, 0, 0, &Total);
  rkgpu_esc_hdr *H;
  int            Ok = 0;

  *Why = "";
  *Inner = 0;
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    *Why = "out of memory";
    return 0;
  }
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DISP_STATE, Buf, Total, Inner, NULL);
  H = (rkgpu_esc_hdr *)Buf;
  if (*Nt != 0) {
    *Why = ChannelHint(*Nt);
  } else if (*Inner != 0) {
    *Why = StatusHint(RKGPU_ESC_DISP_STATE, *Inner);
  } else if (CheckEnvelope(Item, H, Total, RKGPU_ESC_DISP_STATE)) {
    memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*Out));
    if (H->args_size != (uint32_t)sizeof(*Out)) {
      *Why = "out args_size is not sizeof(rkgpu_disp_state) (200)";
    } else if (Out->Size != (uint32_t)sizeof(*Out) ||
               (Out->Version != RKGPU_DISP_STATE_VERSION && Out->Version != RKGPU_DISP_STATE_VERSION_1)) {
      // 这里只读前缀字段，两版相同；Reserved 的含义两版不同，本工具不读它
      *Why = "DISP_STATE block size/version mismatch (want size 200, version 1 or 2)";
    } else {
      Ok = 1;
    }
  } else {
    *Why = "envelope mismatch";
  }
  free(Buf);
  return Ok;
}

// ---- 名字表 ----------------------------------------------------------------------------------------------------------

// DXGKQAITYPE_* 名字（WDK 26100 shared/d3dkmddi.h；计数按 DDI 侧类型值计；32 未定义）
#define KMP_QAI_NAMES 49u
static const char *const QaiNames[KMP_QAI_NAMES] = {
  "UMDRIVERPRIVATE",      "DRIVERCAPS",               "QUERYSEGMENT",            "RESERVED",
  "QUERYSEGMENT2",        "QUERYSEGMENT3",            "NUMPOWERCOMPONENTS",      "POWERCOMPONENTINFO",
  "PREFERREDGPUNODE",     "POWERCOMPONENTPSTATEINFO", "HISTORYBUFFERPRECISION",  "QUERYSEGMENT4",
  "SEGMENTMEMORYSTATE",   "GPUMMUCAPS",               "PAGETABLELEVELDESC",      "PHYSICALADAPTERCAPS",
  "DISPLAY_DRIVERCAPS_EXTENSION", "INTEGRATED_DISPLAY_DESCRIPTOR", "UEFIFRAMEBUFFERRANGES", "QUERYCOLORIMETRYOVERRIDES",
  "DISPLAYID_DESCRIPTOR", "FRAMEBUFFERSAVESIZE",      "HARDWARERESERVEDRANGES",  "INTEGRATED_DISPLAY_DESCRIPTOR2",
  "NODEPERFDATA",         "ADAPTERPERFDATA",          "ADAPTERPERFDATA_CAPS",    "GPUVERSION",
  "DEVICE_TYPE_CAPS",     "WDDMDEVICECAPS",           "GPUPCAPS",                "QUERYTARGETGAMMACAPS",
  "",                     "SCANOUT_CAPS",             "PHYSICAL_MEMORY_CAPS",    "IOMMU_CAPS",
  "HARDWARERESERVEDRANGES2", "NATIVE_FENCE_CAPS",     "USERMODESUBMISSION_CAPS", "DIRTYBITTRACKINGCAPS",
  "DIRTYBITTRACKINGSEGMENTCAPS", "SCATTER_RESERVE",   "QUERYPAGINGBUFFERINFO",   "QUERYSEGMENTCOUNT",
  "QUERYSEGMENT5",        "QUERYMMUCOUNT",            "QUERYMMUS",               "64BITONLYCAPS",
  "PAGINGPROCESSGPUVASIZE",
};

static const char *
QaiName (uint32_t Type)
{
  if (Type < KMP_QAI_NAMES && QaiNames[Type][0] != '\0') {
    return QaiNames[Type];
  }
  return "unknown";
}

// DDI 计数下标名（共享头 RKGPU_DIAG_DDI_LIST = wddmif.h RKG_DDI_* 顺序）
#define KMP_DDI_NAME(name) #name,
static const char *const DdiNames[] = {
  RKGPU_DIAG_DDI_LIST(KMP_DDI_NAME)
};
#undef KMP_DDI_NAME
RKGPU_W_STATIC_ASSERT(sizeof(DdiNames) / sizeof(DdiNames[0]) == RKGPU_DIAG_DDI_COUNT, "ddi name table");

// 分页操作名（DXGK_BUILDPAGINGBUFFER_OPERATION 值，WDK d3dkmddi.h）
#define KMP_PG_NAMES 23u
static const char *const PagingOpNames[KMP_PG_NAMES] = {
  "TRANSFER", "FILL", "DISCARD_CONTENT", "READ_PHYSICAL", "WRITE_PHYSICAL", "MAP_APERTURE_SEGMENT",
  "UNMAP_APERTURE_SEGMENT", "SPECIAL_LOCK_TRANSFER", "VIRTUAL_TRANSFER", "VIRTUAL_FILL", "INIT_CONTEXT_RESOURCE",
  "UPDATE_PAGE_TABLE", "FLUSH_TLB", "UPDATE_CONTEXT_ALLOCATION", "COPY_PAGE_TABLE_ENTRIES", "NOTIFY_RESIDENCY",
  "SIGNAL_MONITORED_FENCE", "MAP_APERTURE_SEGMENT2", "NOTIFY_FENCE_RESIDENCY", "MAP_MMU", "UNMAP_MMU",
  "NOTIFY_RESIDENCY2", "NOTIFY_ALLOC",
};

// rkgpu_esc_result.Step 名（共享头 RKGPU_ESC_STEP_*）
static const char *const StepNames[16] = {
  "DONE", "STATE", "ACPI", "PRECHECK", "FIRST_READ", "RESET", "L2", "IRQ", "FW_PARSE", "FW_ALLOC", "FW_MAP",
  "AS_ENABLE", "MCU_BOOT", "GLB_IFACE", "PING", "MCU_HALT",
};

static const char *
StepName (uint32_t Step)
{
  return Step < 16u ? StepNames[Step] : "?";
}

// esc_flags（RKGPU_ESCCTX_F_*）→ "hw_access|hdevice|..."
static const char *
EscCtxFlags (uint32_t F)
{
  static char Buf[96];

  Buf[0] = '\0';
  if (F & RKGPU_ESCCTX_F_HW_ACCESS) {
    strcat(Buf, "|hw_access");
  }
  if (F & RKGPU_ESCCTX_F_HDEVICE) {
    strcat(Buf, "|hdevice");
  }
  if (F & RKGPU_ESCCTX_F_HCONTEXT) {
    strcat(Buf, "|hcontext");
  }
  if (F & RKGPU_ESCCTX_F_HKMDPROCESS) {
    strcat(Buf, "|hkmdprocess");
  }
  if (F & RKGPU_ESCCTX_F_ADMIN) {
    strcat(Buf, "|admin");
  }
  return Buf[0] != '\0' ? Buf + 1 : "-";
}

// ---- -Adapter 解析与目标解析 -----------------------------------------------------------------------------------------

// 形如 "0x1234567812345678" / "1234" / "0x1:0x2C1C"。解析失败返回 0。
static int
ParseLuid (const char *S, LUID *Out)
{
  unsigned long long Hi = 0, Lo = 0;
  const char        *Colon = strchr(S, ':');
  char              *End;

  if (Colon != NULL) {
    char Head[64];

    if ((size_t)(Colon - S) >= sizeof(Head)) {
      return 0;
    }
    memcpy(Head, S, (size_t)(Colon - S));
    Head[Colon - S] = '\0';
    Hi = strtoull(Head, &End, 16);
    if (*End != '\0') {
      return 0;
    }
    Lo = strtoull(Colon + 1, &End, 16);
    if (*End != '\0') {
      return 0;
    }
  } else {
    unsigned long long V = strtoull(S, &End, 16);

    if (*End != '\0') {
      return 0;
    }
    Hi = V >> 32;
    Lo = V & 0xFFFFFFFFULL;
  }
  Out->HighPart = (LONG)(ULONG)Hi;
  Out->LowPart = (ULONG)Lo;
  return 1;
}

// 枚举 + 逐个查详情（enum 打印与目标解析共用）。返回 0 = 枚举成功。
static int
ProbeAll (AINFO **Infos, ULONG *Count)
{
  D3DKMT_ADAPTERINFO *Arr;
  AINFO              *A;
  ULONG               N, I;
  NTSTATUS            Nt = EnumAdapters(&Arr, &N);

  if (Nt != 0) {
    LineFail(3, "enum_adapters2_nt=%s", Ntx(Nt));
    return 1;
  }
  A = (AINFO *)calloc(N != 0 ? N : 1, sizeof(*A));
  if (A == NULL) {
    free(Arr);
    LineFail(3, "out_of_memory");
    return 1;
  }
  for (I = 0; I < N; I++) {
    D3DKMT_CLOSEADAPTER C;

    QueryAdapterDetails(Arr[I].AdapterLuid, &A[I]);
    A[I].Sources = Arr[I].NumOfSources;
    // EnumAdapters2 给的是已打开的适配器句柄：逐个关掉（不在探针整个生命周期里持有，含我们自己的适配器）
    memset(&C, 0, sizeof(C));
    C.hAdapter = Arr[I].hAdapter;
    D3DKMTCloseAdapter(&C);
  }
  free(Arr);
  *Infos = A;
  *Count = N;
  return 0;
}

// 在 -Adapter 给出时：找同 LUID 的适配器（Luid 已由调用方解析好）；缺省：找"我们的"。找到返回 1。
// Item0 = 这几行的前缀（接口子命令 0 → T4A-00；alloc → T4B-M00）
static int
ResolveTarget (int Item0, AINFO *Infos, ULONG Count, LUID *Luid, int *Ours)
{
  ULONG I;

  if (g_adapterArg[0] != '\0') {
    for (I = 0; I < Count; I++) {
      if (Infos[I].Luid.HighPart == Luid->HighPart && Infos[I].Luid.LowPart == Luid->LowPart) {
        *Ours = Infos[I].Ours;
        LineInfo(Item0, "adapter=manual luid=%s ours=%u how=%s", LuidStr(*Luid), *Ours, Infos[I].How);
        return 1;
      }
    }
    // 开发板实测：MCDM（Compute Accelerator 类）适配器不在 D3DKMTEnumAdapters2 的缺省枚举里，
    // 但 D3DKMTOpenAdapterFromLuid 照样能开——-Adapter 给了 LUID 就直接按 LUID 走，不再当 FAIL；
    // 是不是我们的由后面的 QAI UMDRIVERPRIVATE magic 判（open 的检查）。
    LineInfo(Item0, "adapter=manual luid=%s not in default enumeration (MCDM / compute-only?); opening by LUID", LuidStr(*Luid));
    *Ours = 1;
    return 1;
  }
  // 自动：只在渲染适配器里选（IsRenderPick），两趟——先 qai-magic，再 desc-match；跳过的同族适配器计数打在 auto 行上
  {
    ULONG Skipped = 0;
    int   Pass;

    for (I = 0; I < Count; I++) {
      Skipped += (Infos[I].Ours && !IsRenderPick(&Infos[I])) ? 1u : 0u;
    }
    for (Pass = 0; Pass < 2; Pass++) {
      for (I = 0; I < Count; I++) {
        if (IsRenderPick(&Infos[I]) && (Pass == 1 || strcmp(Infos[I].How, "qai-magic") == 0)) {
          *Ours = 1;
          *Luid = Infos[I].Luid;
          LineInfo(Item0, "adapter=auto luid=%s how=%s index=%lu skipped_nonrender=%lu", LuidStr(*Luid), Infos[I].How,
                   (unsigned long)I, (unsigned long)Skipped);
          return 1;
        }
      }
    }
  }
  return 0;
}

// 解析目标：返回 1 = 拿到 LUID；0 = 失败（FAIL 已计）；对没有我们的适配器的自动路径，列出全部并返回 2（INFO 结束）
static int
AcquireTarget (int Item, AINFO **InfosOut, ULONG *CountOut, LUID *Luid, int *Ours)
{
  AINFO *Infos;
  ULONG  Count = 0;
  int    Have;

  if (ProbeAll(&Infos, &Count) != 0) {
    return 0;
  }
  if (g_adapterArg[0] != '\0') {
    if (!ParseLuid(g_adapterArg, Luid)) {
      LineFail(Item >= KMP_M_BASE ? KMP_M(0) : 0, "bad -Adapter value \"%s\"", g_adapterArg);
      free(Infos);
      return 0;
    }
    Have = ResolveTarget(Item >= KMP_M_BASE ? KMP_M(0) : 0, Infos, Count, Luid, Ours);
    if (!Have) {
      free(Infos);
      return 0;
    }
  } else {
    Have = ResolveTarget(Item >= KMP_M_BASE ? KMP_M(0) : 0, Infos, Count, Luid, Ours);
    if (!Have) {
      ULONG I;

      LineInfo(Item, "adapter=none note=no RK3588/Mali render adapter (display-only / software ones are skipped); pass -Adapter "
               "<luid> to target any adapter");
      for (I = 0; I < Count; I++) {
        PrintAdapter(Item, I, &Infos[I]);
      }
      free(Infos);
      return 2;
    }
  }
  *InfosOut = Infos;
  *CountOut = Count;
  return 1;
}

static int
OpenTarget (int Item, LUID Luid, D3DKMT_HANDLE *hAdapter, D3DKMT_HANDLE *hDevice, int NeedDevice)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CREATEDEVICE        Cd;
  NTSTATUS                   Nt;

  memset(&O, 0, sizeof(O));
  O.AdapterLuid = Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Nt != 0) {
    LineFail(Item, "open_adapter_nt=%s", Ntx(Nt));
    return 0;
  }
  *hAdapter = O.hAdapter;
  *hDevice = 0;
  if (!NeedDevice) {
    return 1;
  }
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = O.hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0) {
    D3DKMT_CLOSEADAPTER C;

    LineFail(Item, "create_device_nt=%s", Ntx(Nt));
    memset(&C, 0, sizeof(C));
    C.hAdapter = O.hAdapter;
    D3DKMTCloseAdapter(&C);
    return 0;
  }
  *hDevice = Cd.hDevice;
  return 1;
}

static void
CloseTarget (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice)
{
  if (hDevice != 0) {
    D3DKMT_DESTROYDEVICE Dd;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = hDevice;
    D3DKMTDestroyDevice(&Dd);
  }
  if (hAdapter != 0) {
    D3DKMT_CLOSEADAPTER C;

    memset(&C, 0, sizeof(C));
    C.hAdapter = hAdapter;
    D3DKMTCloseAdapter(&C);
  }
}

// -GpuDisplay 强制预期（-1 = 没给，按本机现状判）。
static int g_gpuDisplayForce = -1;

// 启动选项按词匹配：空白分词，词首去掉一个 '/'，ASCII 不分大小写；标记只是别的词的一部分不算
// （与驱动同口径：见 dispout_calc.c 的缩放计算）。
static int
OptHasWord (const char *Text, const char *Word)
{
  const char *P = Text;
  size_t      WL = strlen(Word);

  while (*P != '\0') {
    const char *S;
    size_t      L = 0;

    while (*P == ' ' || *P == '\t' || *P == '\r' || *P == '\n') {
      P++;
    }
    if (*P == '\0') {
      break;
    }
    S = (*P == '/') ? P + 1 : P;
    while (S[L] != '\0' && S[L] != ' ' && S[L] != '\t' && S[L] != '\r' && S[L] != '\n') {
      L++;
    }
    if (L == WL && _strnicmp(S, Word, WL) == 0) {
      return 1;
    }
    P = S + L;
  }
  return 0;
}

// 本次开机的 SystemStartOptions 里有没有显示标记。内核把本次开机启动项的 loadoptions 放在
// HKLM\SYSTEM\CurrentControlSet\Control（驱动 dispout_core.c 读同一个值）。读不到按"没有"。
static int
ReadBootOptionMark (void)
{
  HKEY   Key;
  WCHAR  W[1024];
  char   A[sizeof(W) * 2];
  DWORD  Size = sizeof(W), Type = 0;
  LONG   Rc;
  int    N;

  Rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", 0, KEY_QUERY_VALUE, &Key);
  if (Rc != ERROR_SUCCESS) {
    return 0;
  }
  Rc = RegQueryValueExW(Key, L"SystemStartOptions", NULL, &Type, (LPBYTE)W, &Size);
  RegCloseKey(Key);
  // 超过缓冲（ERROR_MORE_DATA）时 Size 是需要的字节数：启动选项只有几十个字符，这里按读不到处理
  if (Rc != ERROR_SUCCESS || (Type != REG_SZ && Type != REG_EXPAND_SZ) || Size < sizeof(WCHAR) ||
      Size > sizeof(W)) {
    return 0;
  }
  W[(sizeof(W) / sizeof(W[0])) - 1] = L'\0';
  N = WideCharToMultiByte(CP_UTF8, 0, W, -1, A, sizeof(A), NULL, NULL);
  if (N <= 0) {
    return 0;
  }
  return OptHasWord(A, "RKGPUDISPLAY");   // = driver\dispout.h:40 RKG_DISP_BOOT_MARKER
}

// GpuDisplay 决定适配器形态。为 1 时 StartDevice 报 1 个源、ADAPTERTYPE.DisplaySupported = 1，
// 旧的 render-only 预期会把正确形态判成 ours_mismatch。按服务键读同一个开关切换预期。
// 新显示路径不写这个开关，改为本次开机的启动项标记；两者任一为真 = 有显示。来源写进 *From（判读用）。
// 都读不到按 0：PC 上没有这个键，未设开关的驱动也报 render-only。
static int
ReadGpuDisplay (const char **From)
{
  HKEY  Key;
  DWORD Val = 0, Size = sizeof(Val), Type = 0;
  LONG  Rc;

  if (g_gpuDisplayForce >= 0) {
    *From = "forced";
    return g_gpuDisplayForce;
  }
  if (ReadBootOptionMark()) {
    *From = "boot_option";
    return 1;
  }
  Rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\rk3588gpu\\Parameters", 0,
                     KEY_QUERY_VALUE, &Key);
  if (Rc != ERROR_SUCCESS) {
    *From = "none";
    return 0;
  }
  Rc = RegQueryValueExW(Key, L"GpuDisplay", NULL, &Type, (LPBYTE)&Val, &Size);
  RegCloseKey(Key);
  if (Rc != ERROR_SUCCESS || Type != REG_DWORD || Size != sizeof(Val)) {
    *From = "none";
    return 0;
  }
  *From = (Val != 0) ? "registry" : "none";
  return Val != 0;
}

// ---- 子命令 ----------------------------------------------------------------------------------------------------------

// enum / open 的形态判据（enum 的 ours_mismatch 与 open 的 adaptertype_mismatch 共用，shapetest 也用它）。
// 源数不判——系统在两条路径的所有适配器上都报 0（文件头有板上证据），判它只会把正确形态判成失败。
// 驱动版本另判：enum 与 open 各有一处 driverversion 检查。
static int
ShapeBad (NTSTATUS NtType, const D3DKMT_ADAPTERTYPE *T, int GpuDisp)
{
  return NtType != 0 || T->RenderSupported != 1 || T->DisplaySupported != (UINT)(GpuDisp ? 1 : 0) ||
         T->SoftwareDevice != 0;
}

static int
CmdEnum (void)
{
  AINFO      *Infos;
  ULONG       Count = 0, I, NDisp = 0;
  int         Ours = 0, GpuDisp;
  const char *From = "none";

  if (ProbeAll(&Infos, &Count) != 0) {
    return 1;
  }
  LinePass(3, "adapters=%lu", (unsigned long)Count);
  GpuDisp = ReadGpuDisplay(&From);
  LineInfo(3, "gpu_display=%d from=%s expect=render=1 display=%d note=sources are INFO only (0 on every adapter, both "
           "paths)", GpuDisp, From, GpuDisp ? 1 : 0);
  for (I = 0; I < Count; I++) {
    const AINFO *Ai = &Infos[I];

    PrintAdapter(3, I, Ai);
    if (Ai->OursDisplay) {
      // rk3588disp 这类 display-only 同族适配器不是 enum 形态判据的对象（也不被自动选择选中）
      NDisp++;
      LineInfo(3, "adapter=%lu ours_display=1 note=display-only RK3588 adapter (no QKGR, render=0): not a render target, "
               "shape not judged", (unsigned long)I);
    } else if (Ai->Ours) {
      Ours = 1;
      // enum 的通过标准：render-only（无显示源、render=1、display=0、非软件设备）、WDDM 2.7 及以上。
      // DRIVERVERSION 是 D3DKMT_DRIVERVERSION 枚举值，2.7 = KMT_DRIVERVERSION_WDDM_2_7 = 十进制 2700（不是 0x2700）；判下限不判等值，以后升版本不必改这里。
      // QAI(ADAPTERTYPE) 失败时 PrintAdapter 已记 FAIL，这里不重复判。
      // GpuDisplay = 1 时合法形态是 display=1，不再要求 render-only 的 0。
      // 源数只在行里打出来，不进判据（ShapeBad 不看它）。
      if (ShapeBad(Ai->NtType, &Ai->Type, GpuDisp) || Ai->NtVer != 0 || Ai->Ver < 2700u) {
        LineFail(3, "adapter=%lu ours_mismatch render=%u want=1 display=%u want=%d soft=%u want=0 drvver=%u want>=2700 "
                 "ver_nt=%s sources=%lu (INFO only, not judged) note=want a WDDM 2.7+ adapter (gpu_display=%d "
                 "from=%s)", (unsigned long)I, Ai->Type.RenderSupported, Ai->Type.DisplaySupported, GpuDisp,
                 Ai->Type.SoftwareDevice, Ai->Ver, Ntx(Ai->NtVer), (unsigned long)Ai->Sources, GpuDisp, From);
      }
    }
  }
  if (!Ours) {
    LineInfo(3, "ours=0 ours_display=%lu note=no RK3588/Mali render adapter; ending with INFO, not a failure",
             (unsigned long)NDisp);
  } else if (Count != 3u + NDisp) {
    // "适配器数 = 3"只记 INFO（板上实际个数可能不同，由人核对）；
    // 每个 display-only 同族适配器（rk3588disp）多算一个（板上装 disp 后 = 4）
    LineInfo(3, "adapters=%lu want=%lu ours_display=%lu note=3 adapters are expected on the board, +1 per "
             "display-only RK3588 adapter; informational only", (unsigned long)Count, (unsigned long)(3u + NDisp),
             (unsigned long)NDisp);
  }
  free(Infos);
  return Ours ? 0 : 2; // 2 = INFO 结束（main 换算成退出码 0，末行 pass=0、skip=1）
}

// 形态判据自测（电脑上跑）。电脑上没有我们的适配器，enum / open 的真路径走不到 ShapeBad，所以把板上实测的
// 适配器数值原样喂进 ShapeBad，逐条核对"该接受"与"该拒绝"。前两条的数值取自板上日志原文。
static int
CmdShapeTest (void)
{
  static const struct {
    const char *What;
    int         GpuDisp, Sources, Render, Display, Soft, NtBad, WantBad;   // WantBad 1 = 该判 ours_mismatch / adaptertype_mismatch
  } Cases[] = {
    // 旧路径、正在出渲染的那个适配器
    { "legacy board row (render=1 display=0 soft=0 sources=0)",         0, 0, 1, 0, 0, 0, 0 },
    // 新路径、display=1，源数仍是 0——这条必须判过
    { "new-path board row (render=1 display=1 soft=0 sources=0)",       1, 0, 1, 1, 0, 0, 0 },
    // 源数不进判据：给非 0 也不改结论（两条路径各一条）
    { "sources are not judged: legacy row with sources=3",              0, 3, 1, 0, 0, 0, 0 },
    { "sources are not judged: new-path row with sources=2",            1, 2, 1, 1, 0, 0, 0 },
    // 该拒绝的：display 与路径不符、render=0、软件设备、形态查询失败
    { "new path but display=0",                                         1, 0, 1, 0, 0, 0, 1 },
    { "legacy but display=1",                                           0, 0, 1, 1, 0, 0, 1 },
    { "render=0",                                                       0, 0, 0, 0, 0, 0, 1 },
    { "soft=1 (Microsoft Basic Render Driver shape)",                   0, 0, 1, 0, 1, 0, 1 },
    { "adapter type query failed",                                      0, 0, 1, 0, 0, 1, 1 }
  };
  static const struct {
    const char *What, *Desc;
    UINT        Type, Ver;
    int         NtTypeBad, NtPrivBad;
    uint32_t    Magic;
    int         Ours, OursDisplay, Pick;
    const char *How;
  } IdentityCases[] = {
    // 三条原值：，sources 均为 0。
    { "board GPU", "RK3588 Mali-G610 GPU (WDDM render-only)", 0x10B, 2600, 0, 0, RKG_QAI_PRIV_MAGIC, 1, 0, 1, "qai-magic" },
    { "board IDD with forwarded magic", "RK3588 Virtual Monitor", 0x342, 3200, 0, 0, RKG_QAI_PRIV_MAGIC, 0, 0, 0, "excluded-indirect" },
    { "board WARP", "Microsoft Basic Render Driver", 0x105, 3200, 0, 0, 0, 0, 0, 0, "" },
    { "IDD desc-match without magic", "RK3588 Virtual Monitor", 0x342, 3200, 0, 1, 0, 0, 0, 0, "excluded-indirect" },
    // 旧 HDMI 适配器仍归 display-only 同族。
    { "legacy rk3588disp", "RK3588 display (display-only skeleton)", 0x102, 1300, 0, 0, 0, 1, 1, 0, "desc-match" },
    { "GPU desc-match fallback", "RK3588 Mali-G610 GPU (WDDM render-only)", 0x10B, 2600, 0, 1, 0, 1, 0, 1, "desc-match" },
    { "Mali desc-match fallback", "Mali-G610", 0x101, 2600, 0, 1, 0, 1, 0, 1, "desc-match" },
    { "magic with render=0 must still face shape check", "RK3588 GPU", 0x102, 2600, 0, 0, RKG_QAI_PRIV_MAGIC, 1, 0, 0, "qai-magic" },
    // 查询失败时位域无效，不能据其 IndirectDisplayDevice 位排除；保留原识别行为，形态查询另报错。
    { "failed type query with magic", "RK3588 GPU", 0x342, 2600, 1, 0, RKG_QAI_PRIV_MAGIC, 1, 0, 1, "qai-magic" },
    { "failed type query with desc", "RK3588 GPU", 0x342, 2600, 1, 1, 0, 1, 0, 1, "desc-match" },
    { "zero type and empty identity", "", 0, 0, 0, 1, 0, 0, 0, 0, "" },
    { "failed private query cannot use request magic", "Other GPU", 0x101, 2600, 0, 1, RKG_QAI_PRIV_MAGIC, 0, 0, 0, "" },
    { "indirect wins even with render=1", "Mali indirect", 0x343, 3200, 0, 0, RKG_QAI_PRIV_MAGIC, 0, 0, 0, "excluded-indirect" },
    // driver/rk3588gpu.inf 现行的设备说明 "RK3588 GPU"；类型 0x30B 与驱动版本 3000 是开发板实测的
    // GPU 适配器取值 。
    // 应答头与说明两条认法都认得出。
    { "GPU with the current INF description", "RK3588 GPU", 0x30B, 3000, 0, 0, RKG_QAI_PRIV_MAGIC, 1, 0, 1, "qai-magic" },
    { "current INF description, desc-match fallback", "RK3588 GPU", 0x30B, 3000, 0, 1, 0, 1, 0, 1, "desc-match" }
  };
  const int N = (int)(sizeof(Cases) / sizeof(Cases[0]));
  const int NI = (int)(sizeof(IdentityCases) / sizeof(IdentityCases[0]));
  int       I, Bad = 0;

  Say("%s: shape self-test (enum and qai shape rules; board rows replayed from logs/board/20261022-s11104)", KMP_TOOL);
  for (I = 0; I < N; I++) {
    D3DKMT_ADAPTERTYPE T;
    int                Got;

    memset(&T, 0, sizeof(T));
    T.RenderSupported = (UINT)Cases[I].Render;
    T.DisplaySupported = (UINT)Cases[I].Display;
    T.SoftwareDevice = (UINT)Cases[I].Soft;
    Got = ShapeBad(Cases[I].NtBad ? (NTSTATUS)0xC0000001L : 0, &T, Cases[I].GpuDisp);
    Say("SHAPE-%02d %s gpu_display=%d render=%d display=%d soft=%d sources=%d (INFO only) -> shape %s, want %s — %s",
        I + 1, Got == Cases[I].WantBad ? "PASS" : "FAIL", Cases[I].GpuDisp, Cases[I].Render, Cases[I].Display,
        Cases[I].Soft, Cases[I].Sources, Got ? "rejected" : "accepted", Cases[I].WantBad ? "rejected" : "accepted",
        Cases[I].What);
    if (Got != Cases[I].WantBad) {
      Bad++;
    } else {
      g_pass++;
    }
  }
  for (I = 0; I < NI; I++) {
    AINFO Ai;
    int   Pick, Ok;

    memset(&Ai, 0, sizeof(Ai));
    Ai.Type.Value = IdentityCases[I].Type;
    Ai.Ver = IdentityCases[I].Ver;
    Ai.NtType = IdentityCases[I].NtTypeBad ? (NTSTATUS)0xC0000001L : 0;
    Ai.NtPriv = IdentityCases[I].NtPrivBad ? (NTSTATUS)0xC0000001L : 0;
    strcpy_s(Ai.Desc, sizeof(Ai.Desc), IdentityCases[I].Desc);
    IdentifyAdapter(&Ai, IdentityCases[I].Magic);
    Pick = IsRenderPick(&Ai);
    Ok = Ai.Ours == IdentityCases[I].Ours && Ai.OursDisplay == IdentityCases[I].OursDisplay &&
         Pick == IdentityCases[I].Pick && strcmp(Ai.How, IdentityCases[I].How) == 0;
    Say("IDENTITY-%02d %s type=0x%X drvver=%u sources=%lu type_nt=%s priv_nt=%s magic=0x%08X "
        "ours=%d ours_display=%d pick=%d how=%s desc=\"%s\" - %s",
        I + 1, Ok ? "PASS" : "FAIL", Ai.Type.Value, Ai.Ver, (unsigned long)Ai.Sources,
        Ntx(Ai.NtType), Ntx(Ai.NtPriv), (unsigned)IdentityCases[I].Magic,
        Ai.Ours, Ai.OursDisplay, Pick, Ai.How, Ai.Desc, IdentityCases[I].What);
    if (!Ok) {
      Bad++;
    } else {
      g_pass++;
    }
  }
  if (Bad != 0) {
    LineFail(3, "shapetest %d of %d case(s) mismatched: shape / identity and the tables disagree", Bad, N + NI);
    return 1;
  }
  return 0;
}

// UMDRIVERPRIVATE 应答（我们的适配器）：头 + 紧跟的 struct rkgpu_version。返回 1 = 形态全对（open 的"magic/版本对"）。
static int
CheckPrivReply (int Item, const uint8_t *Priv, NTSTATUS NtPriv)
{
  RKG_QAI_PRIV_HDR      H;
  struct rkgpu_version  V;
  uint32_t              At = KMP_QAI_PAYLOAD;
  int                   Ok;

  memcpy(&H, Priv, sizeof(H));
  if (NtPriv != 0 || H.Magic != RKG_QAI_PRIV_MAGIC) {
    LineFail(Item, "step=qai_umdriverprivate nt=%s magic=0x%08X want=0x%08X note=want RKG_QAI_PRIV_HDR ('QKGR')",
             Ntx(NtPriv), H.Magic, (unsigned)RKG_QAI_PRIV_MAGIC);
    return 0;
  }
  Ok = (H.Version == RKG_QAI_PRIV_VERSION && H.Type == RKG_QAI_VERSION && H.PayloadSize >= (uint32_t)sizeof(V));
  // 载荷位置：共享头 §7 说"payload 紧跟"= 偏移 20。若驱动按"头 + 8 对齐结构"放在 24，这里认出来并判 FAIL（不静默错读）
  memcpy(&V, Priv + At, sizeof(V));
  if (strncmp(V.name, RKGPU_PANTHOR_NAME, sizeof(V.name)) != 0) {
    struct rkgpu_version V24;

    memcpy(&V24, Priv + 24, sizeof(V24));
    if (strncmp(V24.name, RKGPU_PANTHOR_NAME, sizeof(V24.name)) == 0) {
      LineFail(Item, "step=qai_umdriverprivate payload_offset=24 want=20 note=shared header s7: payload follows the 20-byte "
               "header directly");
      V = V24;
      At = 24;
    }
    Ok = 0;
  }
  V.name[sizeof(V.name) - 1] = '\0';
  V.date[sizeof(V.date) - 1] = '\0';
  V.desc[sizeof(V.desc) - 1] = '\0';
  V.driver_version[sizeof(V.driver_version) - 1] = '\0';
  if (Ok) {
    LinePass(Item, "step=qai_umdriverprivate nt=0x00000000 magic=0x%08X version=%u type=%u payload=%u",
             H.Magic, H.Version, H.Type, H.PayloadSize);
  } else {
    LineFail(Item, "step=qai_umdriverprivate magic=0x%08X version=%u want=%u type=%u want=%u payload=%u want>=%u",
             H.Magic, H.Version, RKG_QAI_PRIV_VERSION, H.Type, RKG_QAI_VERSION, H.PayloadSize, (unsigned)sizeof(V));
  }
  LineInfo(Item, "step=qai_version payload_at=%u panthor=%d.%d.%d uapi_abi=%u caps=%s name=\"%s\" date=\"%s\" desc=\"%s\" "
           "driver_version=\"%s\"", At, V.version_major, V.version_minor, V.version_patchlevel, V.uapi_abi,
           U64x(V.caps), V.name, V.date, V.desc, V.driver_version);
  // 适配器的硬件事实（struct rkgpu_adapter_hw，载荷偏移 152）：只在 PayloadSize 不小于 168 时有。在应答缓冲里不按 8 对齐，
  // 按字节拷出。flags 没有 VALID 时其余字段为 0（驱动还没读到硬件）。
  if (H.PayloadSize >= RKG_QAI_VERSION_BYTES_HW && At + RKG_QAI_VERSION_BYTES_HW <= KMP_QAI_BUF) {
    struct rkgpu_adapter_hw Hw;
    uint64_t                Mask;
    unsigned                Cores = 0;

    memcpy(&Hw, Priv + At + RKG_QAI_VERSION_HW_OFFSET, sizeof(Hw));
    for (Mask = Hw.shader_present; Mask != 0; Mask &= Mask - 1u) {
      Cores++;
    }
    LineInfo(Item, "step=qai_adapter_hw payload=%u flags=0x%08X valid=%d gpu_id=0x%08X cores=%s (%u)", H.PayloadSize,
             Hw.flags, (Hw.flags & RKGPU_ADAPTER_HW_F_VALID) ? 1 : 0, Hw.gpu_id, U64x(Hw.shader_present), Cores);
    // 适配器 LUID（载荷偏移 168）：只在 PayloadSize 不小于 176 时有；flags 带 F_LUID 时是系统在 StartDevice 给的值
    if (H.PayloadSize >= RKG_QAI_VERSION_BYTES && At + RKG_QAI_VERSION_BYTES <= KMP_QAI_BUF) {
      uint32_t LuidLow;
      int32_t  LuidHigh;

      memcpy(&LuidLow, Priv + At + RKG_QAI_VERSION_LUID_OFFSET, sizeof(LuidLow));
      memcpy(&LuidHigh, Priv + At + RKG_QAI_VERSION_LUID_OFFSET + 4u, sizeof(LuidHigh));
      LineInfo(Item, "step=qai_adapter_luid payload=%u luid_valid=%d luid=%08X:%08X", H.PayloadSize,
               (Hw.flags & RKGPU_ADAPTER_HW_F_LUID) ? 1 : 0, (unsigned)LuidHigh, LuidLow);
    } else {
      LineInfo(Item, "step=qai_adapter_luid payload=%u note=no adapter LUID in the reply (need %u)", H.PayloadSize,
               (unsigned)RKG_QAI_VERSION_BYTES);
    }
  } else {
    LineInfo(Item, "step=qai_adapter_hw payload=%u note=the driver returned only struct rkgpu_version (%u bytes), no "
             "hardware facts (need %u)", H.PayloadSize, (unsigned)RKG_QAI_VERSION_BYTES_V1, (unsigned)RKG_QAI_VERSION_BYTES_HW);
  }
  if (strstr(V.desc, "KMDF") != NULL) {
    LineInfo(Item, "step=qai_version note=desc still says KMDF (s2k/08 R1-9 asks engine.c to say WDDM)");
  }
  return Ok;
}

// open 的 qai_umdrivername 的期望按 ADAPTERTYPE.ComputeOnly 分流——
//   ComputeOnly = 1（MCDM，rk3588gpu-mcdm.inf 不写 UserModeDriverName）：期望查询失败或空串；
//   ComputeOnly = 0（Display 类）：期望成功且文件名 = INF 占位名 rk3588gpu_umd.dll（driver/rk3588gpu.inf 的 UserModeDriverName）。
//   两种都打印实际值；只有不匹配才 FAIL。别人的适配器不判。返回 1 = 无 FAIL。
#define KMP_UMD_PLACEHOLDER "rk3588gpu_umd.dll"

static int
CheckUmdName (int Ours, int TypeOk, const D3DKMT_ADAPTERTYPE *Type, NTSTATUS Nt, const char *Umd)
{
  const char *Base = strrchr(Umd, '\\');

  Base = (Base != NULL) ? Base + 1 : Umd;   // 若 dxgkrnl 回的是全路径，只比文件名
  if (!Ours) {
    LinePass(4, "step=qai_umdrivername nt=%s umd=\"%s\" note=foreign adapter, not judged", Ntx(Nt), Umd);
    return 1;
  }
  if (!TypeOk) {
    LineInfo(4, "step=qai_umdrivername nt=%s umd=\"%s\" note=ADAPTERTYPE query failed (FAIL above): the UserModeDriverName expectation "
             "(ComputeOnly) cannot be chosen", Ntx(Nt), Umd);
    return 1;
  }
  if (Type->ComputeOnly) {
    if (Nt != 0 || Umd[0] == '\0') {
      LinePass(4, "step=qai_umdrivername nt=%s umd=\"%s\" computeonly=1 expect=empty note=MCDM has no UserModeDriverName", Ntx(Nt), Umd);
      return 1;
    }
    LineFail(4, "step=qai_umdrivername nt=%s umd=\"%s\" computeonly=1 expect=empty note=the MCDM INF writes no "
             "UserModeDriverName", Ntx(Nt), Umd);
    return 0;
  }
  if (Nt == 0 && _stricmp(Base, KMP_UMD_PLACEHOLDER) == 0) {
    LinePass(4, "step=qai_umdrivername nt=%s umd=\"%s\" computeonly=0 expect=%s note=Display-class INF placeholder",
             Ntx(Nt), Umd, KMP_UMD_PLACEHOLDER);
    return 1;
  }
  LineFail(4, "step=qai_umdrivername nt=%s umd=\"%s\" computeonly=0 expect=%s note=the Display-class INF must carry the "
           "placeholder UMD name", Ntx(Nt), Umd, KMP_UMD_PLACEHOLDER);
  return 0;
}

static int
CmdOpen (void)
{
  AINFO  *Infos;
  ULONG   Count = 0, I, Sources = 0;
  LUID    Luid;
  int     Ours = 0, Ok = 1, Have, GpuDisp;
  const char *From = "none";
  D3DKMT_HANDLE hAdapter = 0, hDevice = 0;
  NTSTATUS Nt;

  Have = AcquireTarget(4, &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  // 源数只在枚举结果里（NumOfSources），free 前按 LUID 取；open 与 enum 同口径。
  for (I = 0; I < Count; I++) {
    if (Infos[I].Luid.HighPart == Luid.HighPart && Infos[I].Luid.LowPart == Luid.LowPart) {
      Sources = Infos[I].Sources;
    }
  }
  free(Infos);
  GpuDisp = ReadGpuDisplay(&From);

  // open 的步骤：每一步 NTSTATUS，非 0 打 FAIL
  if (!OpenTarget(4, Luid, &hAdapter, &hDevice, 1)) {
    return 1;
  }
  LinePass(4, "step=open_adapter nt=0x00000000");
  LinePass(4, "step=create_device nt=0x00000000");

  {
    D3DKMT_ADAPTERTYPE  Type;
    UINT                Ver = 0;
    D3DKMT_DRIVER_DESCRIPTION DescBuf;
    char                Desc[256];
    D3DKMT_UMDFILENAMEINFO U;
    char                Umd[MAX_PATH];
    uint8_t             Priv[KMP_QAI_BUF];
    NTSTATUS            NtType;

    memset(&Type, 0, sizeof(Type));
    Nt = Qai(hAdapter, KMTQAITYPE_ADAPTERTYPE, &Type, sizeof(Type));
    NtType = Nt;
    if (Nt == 0) {
      // display 的期望随 GpuDisplay（为 1 时 adaptertype 要 display=1）。源数只打 INFO。
      LinePass(4, "step=qai_adaptertype nt=0x00000000 render=%u display=%u soft=%u computeonly=%u gpu_display=%d from=%s "
               "sources=%lu (INFO only)", Type.RenderSupported, Type.DisplaySupported, Type.SoftwareDevice,
               Type.ComputeOnly, GpuDisp, From, (unsigned long)Sources);
      if (Ours && ShapeBad(NtType, &Type, GpuDisp)) {
        LineFail(4, "adaptertype_mismatch render=%u want=1 display=%u want=%d soft=%u want=0 sources=%lu (INFO only, not "
                 "judged) note=want render=1 display=%d soft=0 (gpu_display=%d from=%s)",
                 Type.RenderSupported, Type.DisplaySupported, GpuDisp, Type.SoftwareDevice, (unsigned long)Sources,
                 GpuDisp, GpuDisp, From);
      }
    } else {
      LineFail(4, "step=qai_adaptertype nt=%s", Ntx(Nt));
      Ok = 0;
    }

    Nt = Qai(hAdapter, KMTQAITYPE_DRIVERVERSION, &Ver, sizeof(Ver));
    if (Nt == 0) {
      LinePass(4, "step=qai_driverversion nt=0x00000000 value=%u wddm=%u.%u", Ver, Ver / 100u, (Ver / 10u) % 10u);
      if (Ours && Ver < 2700u) {
        LineFail(4, "driverversion_mismatch note=want >=2700 (WDDM 2.7+), got %u", Ver);
      }
    } else {
      LineFail(4, "step=qai_driverversion nt=%s", Ntx(Nt));
      Ok = 0;
    }

    memset(&DescBuf, 0, sizeof(DescBuf));
    Nt = Qai(hAdapter, KMTQAITYPE_DRIVER_DESCRIPTION, &DescBuf, sizeof(DescBuf));
    if (Nt == 0) {
      WToUtf8(DescBuf.DriverDescription, Desc, sizeof(Desc));
      LinePass(4, "step=qai_driver_description nt=0x00000000 desc=\"%s\"", Desc);
      // 我们的适配器的描述串必须含 "RK3588"（只看 NTSTATUS 不够；别人的适配器不判）
      if (Ours && strstr(Desc, "RK3588") == NULL) {
        LineFail(4, "driver_description_mismatch desc=\"%s\" note=want our description to contain \"RK3588\"", Desc);
      }
    } else {
      LineFail(4, "step=qai_driver_description nt=%s", Ntx(Nt));
      Ok = 0;
    }

    memset(&U, 0, sizeof(U));
    U.Version = KMTUMDVERSION_DX11;
    Nt = Qai(hAdapter, KMTQAITYPE_UMDRIVERNAME, &U, sizeof(U));
    Umd[0] = '\0';
    if (Nt == 0) {
      WToUtf8(U.UmdFileName, Umd, sizeof(Umd));
    }
    // 期望按 ADAPTERTYPE.ComputeOnly 分流（MCDM 期望空/失败，Display 类期望 INF 占位名）
    if (!CheckUmdName(Ours, NtType == 0, &Type, Nt, Umd)) {
      Ok = 0;
    }

    QaiPrivRequest(Priv);
    Nt = Qai(hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, KMP_QAI_BUF);
    if (Ours) {
      if (!CheckPrivReply(4, Priv, Nt)) {
        Ok = 0;
      }
    } else {
      LineInfo(4, "step=qai_umdriverprivate nt=%s note=not our adapter, informational only", Ntx(Nt));
    }
  }

  if (hDevice != 0) {
    D3DKMT_DESTROYDEVICE Dd;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    if (Nt == 0) {
      LinePass(4, "step=destroy_device nt=0x00000000");
    } else {
      LineFail(4, "step=destroy_device nt=%s", Ntx(Nt));
      Ok = 0;
    }
  }
  {
    D3DKMT_CLOSEADAPTER C;

    memset(&C, 0, sizeof(C));
    C.hAdapter = hAdapter;
    Nt = D3DKMTCloseAdapter(&C);
    if (Nt == 0) {
      LinePass(4, "step=close_adapter nt=0x00000000");
    } else {
      LineFail(4, "step=close_adapter nt=%s", Ntx(Nt));
      Ok = 0;
    }
  }
  return Ok ? 0 : 1;
}

// xorshift32：回环内容随机化（只要每次运行不同即可，不是密码学）
static uint32_t
Prng (uint32_t *State)
{
  uint32_t X = *State;

  X ^= X << 13;
  X ^= X >> 17;
  X ^= X << 5;
  *State = X;
  return X;
}

static int
CmdLoopback (const unsigned long long *Sizes, int NSizes)
{
  AINFO        *Infos;
  ULONG         Count = 0;
  LUID          Luid;
  int           Ours = 0, Have, Ret = 0, I;
  D3DKMT_HANDLE hAdapter = 0, hDevice = 0;
  const uint32_t MaxPayload = RKGPU_ESC_MAX_SIZE - RKGPU_ESC_LOOPBACK_DATA_OFFSET;   // 1 MiB − 36 = 1048540

  Have = AcquireTarget(5, &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  free(Infos);

  // LOOPBACK 公开级：唯一可以不带 hDevice 的码，不建 D3DKMT 设备
  if (!OpenTarget(5, Luid, &hAdapter, &hDevice, 0)) {
    return 1;
  }

  for (I = 0; I < NSizes; I++) {
    unsigned long long N = Sizes[I];
    uint32_t Total, J, Payload;
    uint8_t  *Buf, *Mirror;
    rkgpu_esc_hdr *H;
    rkgpu_esc_loopback *Args;
    uint32_t State;
    NTSTATUS Nt;
    int32_t  Inner = 0;
    int      Clamped = 0;
    int      Match;

    if (N == 0 || N > (unsigned long long)RKGPU_ESC_MAX_SIZE) {
      LineFail(5, "size=%llu note=out of range (1..%u; the KMD limits the whole envelope to 1 MiB)", N,
               RKGPU_ESC_MAX_SIZE);
      Ret = 1;
      continue;
    }
    Payload = (uint32_t)N;
    if (Payload > MaxPayload) {
      Payload = MaxPayload;   // 1 MiB 档 = 整个信封 1 MiB（36 B 头 + 载荷）
      Clamped = 1;
    }
    Buf = EscAlloc(RKGPU_ESC_LOOPBACK, 0, Payload, &Total);
    Mirror = (uint8_t *)malloc(Payload);
    if (Buf == NULL || Mirror == NULL) {
      free(Buf);
      free(Mirror);
      LineFail(5, "size=%llu note=out of memory", N);
      Ret = 1;
      continue;
    }
    State = GetTickCount() ^ (GetCurrentProcessId() << 16) ^ Payload;
    if (State == 0) {
      State = 0x9E3779B9u;
    }
    for (J = 0; J < Payload; J++) {
      if ((J & 3u) == 0) {
        Prng(&State);
      }
      Mirror[J] = (uint8_t)(State >> ((J & 3u) * 8u));
    }
    memcpy(Buf + RKGPU_ESC_LOOPBACK_DATA_OFFSET, Mirror, Payload);
    H = (rkgpu_esc_hdr *)Buf;
    Args = (rkgpu_esc_loopback *)(Buf + RKGPU_ESC_ARGS_OFFSET);
    Args->size = Payload;   // args_size = 4 已由 EscAlloc 按码表放好（共享头 §3）

    Nt = EscSend(hAdapter, 0, RKGPU_ESC_LOOPBACK, Buf, Total, &Inner, NULL);
    if (Nt != 0) {
      // 通道失败：对方驱动拒绝/不支持（PC 上对别人的适配器就是这条路径）——报 FAIL 不崩溃，继续下一档
      LineFail(5, "size=%llu payload=%u total=%u nt=%s note=%s", N, Payload, Total, Ntx(Nt), ChannelHint(Nt));
      Ret = 1;
    } else if (Inner != 0) {
      LineFail(5, "size=%llu payload=%u nt=0x00000000 esc_status=%s note=%s", N, Payload, Nts(Inner),
               StatusHint(RKGPU_ESC_LOOPBACK, Inner));
      Ret = 1;
    } else if (!CheckEnvelope(5, H, Total, RKGPU_ESC_LOOPBACK)) {
      Ret = 1;
    } else {
      Match = (Args->size == Payload) && (memcmp(Buf + RKGPU_ESC_LOOPBACK_DATA_OFFSET, Mirror, Payload) == 0);
      if (Match) {
        LinePass(5, "size=%llu payload=%u total=%u clamped=%d nt=0x00000000 esc_status=0x00000000 match=1",
                 N, Payload, Total, Clamped);
      } else {
        LineFail(5, "size=%llu payload=%u nt=0x00000000 esc_status=0x00000000 match=0 echoed_size=%u note=byte mismatch",
                 N, Payload, Args->size);
        Ret = 1;
      }
    }
    free(Buf);
    free(Mirror);
  }

  CloseTarget(hAdapter, hDevice);
  return Ret;
}

// escctx / counters 共用：本次 Escape 的执行上下文
static void
PrintEscCtx (int Item, const rkgpu_diag_counters *Dc)
{
  unsigned long Pid = (unsigned long)GetCurrentProcessId();
  unsigned long Tid = (unsigned long)GetCurrentThreadId();

  LineInfo(Item, "esc_ctx esc_pid=%llu our_pid=%lu same_process=%u esc_tid=%llu our_tid=%lu same_thread=%u irql=%u "
           "esc_flags=0x%X(%s)", (unsigned long long)Dc->esc_process_id, Pid,
           Dc->esc_process_id == (unsigned long long)Pid ? 1u : 0u, (unsigned long long)Dc->esc_thread_id, Tid,
           Dc->esc_thread_id == (unsigned long long)Tid ? 1u : 0u, Dc->esc_irql, Dc->esc_flags,
           EscCtxFlags(Dc->esc_flags));
}

// 三路中断、DPC、NotifyInterrupt、按段 Escape 计数
static void
PrintIrqSummary (int Item, const rkgpu_diag_counters *Dc)
{
  LineInfo(Item, "irq job{claimed=%u notours=%u whileoff=%u} mmu{claimed=%u notours=%u whileoff=%u} "
           "gpu{claimed=%u notours=%u whileoff=%u} dpc=%u notify_interrupt=%u escapes{diag=%u render=%u wddm=%u}",
           Dc->isr_claimed[0], Dc->isr_not_ours[0], Dc->isr_while_off[0],
           Dc->isr_claimed[1], Dc->isr_not_ours[1], Dc->isr_while_off[1],
           Dc->isr_claimed[2], Dc->isr_not_ours[2], Dc->isr_while_off[2],
           Dc->dpc, Dc->notify_interrupt, Dc->escape_by_seg[0], Dc->escape_by_seg[1], Dc->escape_by_seg[2]);
}

// counters 的全表：QAI（含未知表）、DDI、分页引擎
static void
PrintCounterTables (int Item, const rkgpu_diag_counters *Dc)
{
  const rkgpu_diag_paging *P = &Dc->paging;
  uint32_t I;
  int      N;

  LineInfo(Item, "block magic=0x%08X abi=%u size=%u qai_slots=%u ddi_slots=%u ddi_count=%u irq_lines=%u",
           Dc->magic, Dc->abi, Dc->size, Dc->qai_slots, Dc->ddi_slots, Dc->ddi_count, Dc->irq_lines);
  if (Dc->ddi_count != (uint32_t)RKGPU_DIAG_DDI_COUNT) {
    LineInfo(Item, "note=driver ddi_count=%u, this tool knows %u DDI names (indices past it print as ddi[n])",
             Dc->ddi_count, (unsigned)RKGPU_DIAG_DDI_COUNT);
  }
  N = 0;
  for (I = 0; I < RKGPU_DIAG_QAI_SLOTS; I++) {
    if (Dc->qai[I] != 0) {
      Say("      qai[%u]=%u %s", I, Dc->qai[I], QaiName(I));
      N++;
    }
  }
  LineInfo(Item, "qai_table nonzero=%d note=unknown types are counted and printed too", N);
  N = 0;
  for (I = 0; I < RKGPU_DIAG_UNKNOWN_QAI; I++) {
    if (Dc->unknown_qai[I].type != 0xFFFFFFFFu && Dc->unknown_qai[I].count != 0) {
      Say("      unknown_qai type=%u count=%u %s", Dc->unknown_qai[I].type, Dc->unknown_qai[I].count,
          QaiName(Dc->unknown_qai[I].type));
      N++;
    }
  }
  LineInfo(Item, "unknown_qai total=%u listed=%d slots=%u note=types the KMD answered NOT_SUPPORTED (for the 29 report)",
           Dc->unknown_qai_total, N, Dc->unknown_qai_slots);
  N = 0;
  for (I = 0; I < RKGPU_DIAG_DDI_SLOTS; I++) {
    if (Dc->ddi[I] != 0) {
      Say("      ddi[%u]=%u %s", I, Dc->ddi[I], I < (uint32_t)RKGPU_DIAG_DDI_COUNT ? DdiNames[I] : "?");
      N++;
    }
  }
  LineInfo(Item, "ddi_table nonzero=%d", N);
  for (I = 0; I < RKGPU_DIAG_PAGING_OPS; I++) {
    if (P->op[I] != 0) {
      Say("      paging.op[%u]=%u %s", I, P->op[I], I < KMP_PG_NAMES ? PagingOpNames[I] : "?");
    }
  }
  LineInfo(Item, "paging update_page_table=%u flush_tlb=%u copy_pte=%u virtual_fill=%u virtual_transfer=%u immediate=%u "
           "records=%u executed=%u insufficient=%u pte_written=%u bad=%u reserved_hits=%u evict_notify=%u "
           "process_created=%u process_destroyed=%u resv_ok=%u resv_fail=%u set_root=%u dc_clean=%u",
           P->op[11], P->op[12], P->op[14], P->op[9], P->op[8], P->immediate, P->records, P->executed, P->insufficient,
           P->pte_written, P->bad, P->reserved_hits, P->evict_notify, P->process_created, P->process_destroyed,
           P->resv_ok, P->resv_fail, P->set_root, P->dc_clean);
  // 分页扩展与分配计数（共享头的 paging_ext / alloc；键名与驱动 StopDevice 的 'paging counts' / 'alloc counts' 行相同）
  LineInfo(Item, "paging_ext resv_rewrite=%u resv_unlink=%u resv_leaf_write=%u leaf_alloc=%u leaf_free=%u leaf_fail=%u excl_mismatch=%u "
           "halloc_ours=%u halloc_foreign=%u halloc_null=%u as_flush=%u as_flush_fail=%u root_as_update=%u proc_gone=%u kobj_map=%u "
           "kobj_unmap=%u kobj_fail=%u resv_relink_l2=%u", Dc->paging_ext.resv_rewrite, Dc->paging_ext.resv_unlink, Dc->paging_ext.resv_leaf_write,
           Dc->paging_ext.leaf_alloc, Dc->paging_ext.leaf_free, Dc->paging_ext.leaf_fail, Dc->paging_ext.excl_mismatch,
           Dc->paging_ext.halloc_ours, Dc->paging_ext.halloc_foreign, Dc->paging_ext.halloc_null, Dc->paging_ext.as_flush,
           Dc->paging_ext.as_flush_fail, Dc->paging_ext.root_as_update, Dc->paging_ext.proc_gone, Dc->paging_ext.kobj_map,
           Dc->paging_ext.kobj_unmap, Dc->paging_ext.kobj_fail, Dc->paging_ext.resv_relink_l2);   // 内核对象映射与预留项重链接计数
  LineInfo(Item, "alloc_counts created=%u destroyed=%u freed=%u opened=%u closed=%u rejected=%u bad_handle=%u resident_on=%u "
           "resident_off=%u residency_foreign=%u null_submits=%u", Dc->alloc.created, Dc->alloc.destroyed, Dc->alloc.freed,
           Dc->alloc.opened, Dc->alloc.closed, Dc->alloc.rejected, Dc->alloc.bad_handle, Dc->alloc.resident_on,
           Dc->alloc.resident_off, Dc->alloc.residency_foreign, Dc->alloc.null_submits);
  LineInfo(Item, "process_alloc_counts created=%u destroyed=%u opened=%u closed=%u note=allocation DDI objects initiated by the "
           "calling process (adapter-global alloc_counts above)", Dc->process_alloc.created, Dc->process_alloc.destroyed,
           Dc->process_alloc.opened, Dc->process_alloc.closed);
  LineInfo(Item, "paging_called=%u note=evidence that dxgkrnl drives the paging engine (s2k/08 R3-6); driver log keywords: "
           "'pg upd#', 'pg create_process', 'pg resv:', 'pg set_root'",
           (P->op[11] != 0 || P->immediate != 0 || P->records != 0) ? 1u : 0u);
}

// 打开目标（要建设备：0xE01 渲染级）。返回：1 成功；0 失败；2 = 没有我们的适配器（INFO 结束）
static int
PrepareCounters (int Item, LUID *Luid, int *Ours, D3DKMT_HANDLE *hAdapter, D3DKMT_HANDLE *hDevice)
{
  AINFO *Infos;
  ULONG  Count = 0;
  int    Have = AcquireTarget(Item, &Infos, &Count, Luid, Ours);

  if (Have != 1) {
    return Have;
  }
  free(Infos);
  if (!OpenTarget(Item, *Luid, hAdapter, hDevice, 1)) {
    return 0;
  }
  return 1;
}

static int
CmdEscCtx (void)
{
  LUID                Luid;
  int                 Ours = 0, Prep, Ok = 1, Elevated;
  D3DKMT_HANDLE       hAdapter = 0, hDevice = 0;
  rkgpu_diag_counters Dc;
  NTSTATUS            Nt;
  int32_t             Inner = 0;
  const char         *Why;
  uint32_t            AdminBit;

  Prep = PrepareCounters(6, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  memset(&Dc, 0, sizeof(Dc));
  if (!ReadCounters(6, hAdapter, hDevice, &Dc, &Nt, &Inner, &Why)) {
    LineFail(6, "esc_counters nt=%s esc_status=%s note=0xE01 round trip failed: %s", Ntx(Nt), Nts(Inner), Why);
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  LinePass(6, "esc_counters nt=0x00000000 esc_status=0x00000000 magic=0x%08X abi=%u size=%u", Dc.magic, Dc.abi, Dc.size);
  PrintEscCtx(6, &Dc);
  PrintIrqSummary(6, &Dc);
  // 一致性：DxgkDdiEscape 文档是 PASSIVE；我们带了 hDevice，驱动应当看到（RKGPU_ESCCTX_F_HDEVICE）
  if (Dc.esc_irql != 0) {
    LineFail(6, "irql=%u note=DxgkDdiEscape is documented PASSIVE_LEVEL", Dc.esc_irql);
    Ok = 0;
  }
  if ((Dc.esc_flags & RKGPU_ESCCTX_F_HDEVICE) == 0) {
    LineFail(6, "esc_flags=0x%X note=the driver did not see our hDevice (the admin and render checks need it)", Dc.esc_flags);
    Ok = 0;
  }
  Elevated = SelfElevated();
  AdminBit = (Dc.esc_flags & RKGPU_ESCCTX_F_ADMIN) ? 1u : 0u;
  LineInfo(6, "admin_bit=%u self_elevated=%d match=%u note=%s", AdminBit, Elevated,
           AdminBit == (uint32_t)Elevated ? 1u : 0u,
           AdminBit == (uint32_t)Elevated ? "CreateDevice cached the administrator bit as expected" :
           "mismatch: admin-level escapes will be judged differently than this token suggests (the driver uses the admin bit cached at CreateDevice)");
  LineInfo(6, "note=records the Escape context; same_process=0 is a finding, not a failure");
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

static int
CmdCounters (void)
{
  LUID                Luid;
  int                 Ours = 0, Prep, Ok = 1;
  D3DKMT_HANDLE       hAdapter = 0, hDevice = 0;
  rkgpu_diag_counters Dc;
  NTSTATUS            Nt;
  int32_t             Inner = 0;
  const char         *Why;
  // counters 的必问项：DRIVERCAPS/QUERYSEGMENT4/GPUMMUCAPS/PAGETABLELEVELDESC（+ PHYSICALADAPTERCAPS 15）。
  // 开发板实测 dxgkrnl 不问 NUMPOWERCOMPONENTS（DRIVERCAPS 没声明运行时电源管理），所以它不是必问项。
  static const uint32_t MustAsk[] = { 1, 11, 13, 14, 15 };
  size_t              I;

  Prep = PrepareCounters(8, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  memset(&Dc, 0, sizeof(Dc));
  if (!ReadCounters(8, hAdapter, hDevice, &Dc, &Nt, &Inner, &Why)) {
    LineFail(8, "esc_counters nt=%s esc_status=%s note=0xE01 round trip failed: %s", Ntx(Nt), Nts(Inner), Why);
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  LinePass(8, "esc_counters nt=0x00000000 esc_status=0x00000000 magic=0x%08X abi=%u size=%u", Dc.magic, Dc.abi, Dc.size);
  PrintEscCtx(8, &Dc);
  PrintIrqSummary(8, &Dc);
  PrintCounterTables(8, &Dc);
  if (Ours) {
    for (I = 0; I < sizeof(MustAsk) / sizeof(MustAsk[0]); I++) {
      if (Dc.qai[MustAsk[I]] == 0) {
        LineFail(8, "must_ask_missing type=%u %s note=want >=1", MustAsk[I], QaiName(MustAsk[I]));
        Ok = 0;
      }
    }
    if (Ok) {
      LinePass(8, "must_ask all >=1 (DRIVERCAPS/QUERYSEGMENT4/GPUMMUCAPS/PAGETABLELEVELDESC/PHYSICALADAPTERCAPS)");
    }
  } else {
    LineInfo(8, "note=not our adapter; must-ask check skipped");
  }
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// 本路触发到本路 ISR 认领的延迟上限（真正本路触发是微秒级；超过多半是别路中断顺带认领了本路 STAT。
// 取值可按开发板实测调整）
#define KMP_IRQ_MAX_LATENCY_US   50000ull
// 适配器级 NotOurs 增量的观察阈值（> 4 记 WARN，不判 FAIL；工具自定）
#define KMP_IRQ_NOTOURS_WARN     4u

static int
CmdIrqtest (void)
{
  LUID          Luid;
  int           Ours = 0, Prep, Ret = 0, Line, Elevated;
  D3DKMT_HANDLE hAdapter = 0, hDevice = 0;
  int           LinePassed[RKGPU_ESC_IRQ_COUNT] = { 0, 0, 0 };
  static const uint32_t Lines[RKGPU_ESC_IRQ_COUNT] = { RKGPU_ESC_IRQ_JOB, RKGPU_ESC_IRQ_MMU, RKGPU_ESC_IRQ_GPU };
  static const char  *const Names[RKGPU_ESC_IRQ_COUNT] = { "job", "mmu", "gpu" };
  // NotOurs 是适配器级计数（单入口 ISR、线中断 MessageNumber 恒 0，全记下标 0）：取三路之前第一次读数与
  // 三路之后最后一次读数的下标 0 之差，在三路之外单独报一行，不按路判
  int           HaveFirst = 0, HaveLast = 0;
  uint32_t      NotOursFirst = 0, NotOursLast = 0;

  Prep = PrepareCounters(7, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  Elevated = SelfElevated();
  LineInfo(7, "elevated=%d note=IRQ_TEST 0x808 is admin-level + Level 2: sent with hDevice and HardwareAccess=1; "
           "criterion per line = isr_claimed delta of that line >= 1 + op status 0 + latency <= %llu us; NotOurs is "
           "adapter-level, reported once", Elevated, KMP_IRQ_MAX_LATENCY_US);

  for (Line = 0; Line < (int)RKGPU_ESC_IRQ_COUNT; Line++) {
    rkgpu_diag_counters     Before, After;
    rkgpu_esc_irq_test_in  *In;
    rkgpu_esc_irq_test_out  Out;
    rkgpu_esc_hdr          *H;
    uint32_t                Total;
    uint8_t                *Buf;
    NTSTATUS                EscNt, Nt;
    int32_t                 EscInner = 0, Inner = 0;
    DWORD                   Ms = 0;
    uint32_t                DClaim;
    const char             *Why;

    memset(&Before, 0, sizeof(Before));
    if (!ReadCounters(7, hAdapter, hDevice, &Before, &Nt, &Inner, &Why)) {
      LineFail(7, "line=%s step=counters_before nt=%s esc_status=%s note=%s", Names[Line], Ntx(Nt), Nts(Inner), Why);
      Ret = 1;
      continue;
    }
    if (!HaveFirst) {
      HaveFirst = 1;
      NotOursFirst = Before.isr_not_ours[0];
    }

    Buf = EscAlloc(RKGPU_ESC_IRQ_TEST, 0, 0, &Total);   // args_size = 8（入参），total = 32 + 32 = 64
    if (Buf == NULL) {
      LineFail(7, "line=%s note=out of memory", Names[Line]);
      Ret = 1;
      continue;
    }
    In = (rkgpu_esc_irq_test_in *)(Buf + RKGPU_ESC_ARGS_OFFSET);
    In->Which = Lines[Line];
    In->TimeoutMs = 0;   // 0 = 驱动上限 500 ms（RKGPU_ESC_IRQ_TEST_MAX_MS）
    EscNt = EscSend(hAdapter, hDevice, RKGPU_ESC_IRQ_TEST, Buf, Total, &EscInner, &Ms);
    H = (rkgpu_esc_hdr *)Buf;
    memcpy(&Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(Out));
    if (Ms >= KMP_SLOW_ESC_MS) {
      LineInfo(7, "line=%s esc_ms=%lu note=slow Level 2 escape (the driver waits up to 2 s for CtlLock and up to "
               "500 ms for the ISR; TdrDdiDelay is 5 s): record it in the test report", Names[Line], (unsigned long)Ms);
    }
    if (EscNt != 0) {
      LineFail(7, "line=%s step=irq_test nt=%s note=%s", Names[Line], Ntx(EscNt), ChannelHint(EscNt));
      free(Buf);
      Ret = 1;
      continue;
    }
    if (EscInner != 0) {
      LineFail(7, "line=%s step=irq_test esc_status=%s note=%s", Names[Line], Nts(EscInner),
               StatusHint(RKGPU_ESC_IRQ_TEST, EscInner));
      free(Buf);
      Ret = 1;
      continue;
    }
    if (!CheckEnvelope(7, H, Total, RKGPU_ESC_IRQ_TEST) || H->args_size != (uint32_t)sizeof(Out)) {
      LineFail(7, "line=%s step=irq_test args_out=%u want=%u note=out args_size = written bytes (shared header s1)",
               Names[Line], H->args_size, (unsigned)sizeof(Out));
      free(Buf);
      Ret = 1;
      continue;
    }
    free(Buf);
    Sleep(100);   // IRQ_TEST 内部已等到 ISR（≤500 ms）；再给 DPC 一点时间落计数

    memset(&After, 0, sizeof(After));
    if (!ReadCounters(7, hAdapter, hDevice, &After, &Nt, &Inner, &Why)) {
      LineFail(7, "line=%s step=counters_after nt=%s esc_status=%s note=%s", Names[Line], Ntx(Nt), Nts(Inner), Why);
      Ret = 1;
      continue;
    }
    HaveLast = 1;
    NotOursLast = After.isr_not_ours[0];
    DClaim = After.isr_claimed[Line] - Before.isr_claimed[Line];     // u32 计数，回绕按模算
    // 判据：该路 isr_claimed 增量 ≥ 1 且操作成功（引擎在跑时 job 路本来就有固件中断，单看增量会误判）；
    // 再加 LatencyUs ≤ 50 ms 为必要条件（单入口 ISR 每次读三个 INT_STAT 分别认领，别路中断可能顺带认领
    // 本路 STAT；真正本路触发的延迟是微秒级）。NotOurs 不按路判（见循环后的适配器级一行）
    if (Out.Result.Status == 0 && DClaim >= 1u && Out.LatencyUs <= KMP_IRQ_MAX_LATENCY_US) {
      LinePassed[Line] = 1;
      LinePass(7, "line=%s op_status=0x00000000 step=DONE fired=%u d_isr_claimed=%u latency_us=%llu esc_ms=%lu%s",
               Names[Line], Out.Fired, DClaim, (unsigned long long)Out.LatencyUs, (unsigned long)Ms,
               Out.Fired == 1u ? "" : " note=fired=0 but isr_claimed grew (judged by the isr_claimed delta)");
    } else {
      LineFail(7, "line=%s op_status=%s step=%s fired=%u d_isr_claimed=%u latency_us=%llu esc_ms=%lu note=%s",
               Names[Line], Nts(Out.Result.Status), StepName(Out.Result.Step), Out.Fired, DClaim,
               (unsigned long long)Out.LatencyUs, (unsigned long)Ms,
               Out.Result.Step == RKGPU_ESC_STEP_STATE
                 ? "refused by hw.c GpuOpIrqTest: HwState is not ON, FW_LOADED or FW_RUNNING, or HwGate is held by a "
                   "single-engine reset (STATUS_DEVICE_BUSY); the kernel log has the reason line" :
               Out.Result.Step == RKGPU_ESC_STEP_IRQ ? "the interrupt did not reach our ISR" :
               Out.Result.Status != 0 ? "IRQ_TEST operation failed" :
               DClaim == 0u ? "no isr_claimed increase on this line" :
               "latency over 50 ms: possibly claimed on the back of another line's interrupt");
      Ret = 1;
    }
  }
  if (LinePassed[0] && !LinePassed[1] && !LinePassed[2]) {
    LineInfo(7, "note=only the job line works: MMU and GPU interrupts did not reach the ISR; waits on those two lines "
             "complete by RAWSTAT polling (kernel log: seen in RAWSTAT but the ISR never claimed them)");
  }
  // 适配器级 NotOurs（下标 0）在三路之外单独报一次；增量 > 4 记 WARN，不影响 PASS/FAIL
  if (HaveFirst && HaveLast) {
    uint32_t DNotOurs = NotOursLast - NotOursFirst;   // u32 计数，回绕按模算

    if (DNotOurs > KMP_IRQ_NOTOURS_WARN) {
      LineWarn(7, "adapter_notours d_notours=%u threshold=%u note=adapter-level count (index 0, single-entry ISR); "
               "more ISR entries with all three INT_STAT = 0 than expected during the test; not a failure", DNotOurs,
               KMP_IRQ_NOTOURS_WARN);
    } else {
      LineInfo(7, "adapter_notours d_notours=%u threshold=%u note=adapter-level count (index 0, single-entry ISR)",
               DNotOurs, KMP_IRQ_NOTOURS_WARN);
    }
  }

  CloseTarget(hAdapter, hDevice);
  return Ret;
}

// ---- alloc：显存的分配 / GPU VA / 驻留 / Lock2 探针 --------------------------
//
// 一轮（-Rounds 轮）= OpenAdapterFromLuid → CreateDevice → CreatePagingQueue → 每个尺寸一次 CreateAllocation2（私有数据 =
// RKG_ALLOC_PRIV2 Version 2，共享头 §13；Flags.CreateResource = 0）→（-Va low/high）ReserveGpuVirtualAddress → MapGpuVirtualAddress
// （DriverProtection = RKG_PROT_*，共享头 §11）→ MakeResident → 等分页 fence（10 s 上限，M2）→ 非 nocpu 的分配：Lock2 /
// VirtualQuery / 读回是否全 0 / 写模式 / Unlock2 / 再 Lock2 比对（M10）→ -Keep 停留 → Evict（M5）→ 再 MakeResident + 等 fence
// （18 附录 A 需求 1"Evict / 再 MakeResident"）→ FreeGpuVirtualAddress → DestroyAllocation2 → DestroyPagingQueue →
// DestroyDevice → CloseAdapter。每步一行 `T4B-M<nn> <PASS|FAIL|INFO> step=<名> … nt=0x…(名字)`，nn 为 M 项编号。
// 任一步失败：本轮 FAIL，已建对象按逆序销毁；分页 fence 超时：不再收尾（收尾调用可能跟着挂住），打印后直接结束进程，
// 由 dxgkrnl 的进程退出路径回收（M2 的卡死本身是结果）。
// 0xE01 快照：另开一个只做快照的设备（不随轮建毁），每轮前后各读一次，打印差值。0xE01 带分页扩展计数（paging_ext：
// 预留项改写、叶表、叶级越界、halloc_*；alloc：分配对象建/毁/放/开/关、空包），M4/M12/M17/M19 按它们判。只对认出是我们的适配器发 0xE01
// （不给别人的 KMD 发私有 Escape）；-Child 子进程不取快照（由父进程取）。
// -Procs N [-Kill k]：父进程起 N 个子 `alloc … -Child i`（各自独立进程、同一参数、缺省 -Keep 3000），第 k 个进 -Keep 后被
// TerminateProcess（DestroyProcess 由 dxgkrnl 收尾）；全部退出后父进程核子进程退出码与 0xE01 的进程/分配/设备建毁平衡（M12）。
// -Evict 在每轮"Evict（M5）→ 再驻留"之间插 M05 段（页表驱逐）：落定（D3DKMTEvict / FreeGpuVirtualAddress 都不回
// 分页 fence——SDK d3dkmthk.h 的 D3DKMT_EVICT 只有 NumBytesToTrim 输出——轮询 0xE01 代替）→ FreeGpuVirtualAddress 全部映射
//（[0, 1 GiB) 不再有用户 PTE，装预留项的 level-1 表才可被 VidMm 驱逐）→ 再落定读 0xE01 → 重 Map →（原"再驻留"）→ 0xE01
// 判定；-Pressure <MiB> 在 Evict 前造内存压力（64 MiB 块建 + 驻留，失败/被拒就停记 INFO，收尾销毁）。M05 判据：
// d_evict_notify ≥ 1 且 d_resv_unlink ≥ 1 → PASS；都 0 → INFO（VidMm 没驱逐上级表，不判 FAIL）；unlink ≥ 1 而再驻留后
// resv_rewrite 没 +1 → FAIL（重链接没发生）。

#define KMP_MAX_PROCS         16
#define KMP_FENCE_TIMEOUT_MS  10000u          // M2：分页 fence 等不到 10 s 判 FAIL
#define KMP_CHILD_KEEP_MS     3000u           // -Procs 子进程缺省 -Keep
#define KMP_KEEP_WAIT_MS      120000u         // 父进程等被结束的子进程进 -Keep 的上限
#define KMP_CHILD_WAIT_MS     300000u         // 父进程等每个子进程退出的上限（超时 = 挂死：FAIL 并结束它）
#define KMP_SETTLE_MS         5000u           // 收尾计数落定的轮询上限（DestroyAllocation/DestroyProcess 可能晚于用户态返回到 KMD【推断】）
#define KMP_SETTLE_STEP_MS    250u
#define KMP_KILL_EXIT         0xDEADu         // TerminateProcess 给被结束子进程的退出码
#define KMP_CHILD_EXIT_REFUSED 3u             // 子进程的 FAIL 行全是 CreateAllocation2 被拒（M09）时的退出码（其余 FAIL = KMP_CHILD_EXIT_MFAIL | 掩码）
#define KMP_VA_1G             0x40000000ull   // 1 GiB = 一张 Level 1 表（叶 = 0 口径）的覆盖；内核预留区 [0x200000, 0x4200000) 在第 0 张里
// -Va high 的窗口 = [1 GiB, 不设上限)：MaximumAddress = 0 = 不限（PC 实测：NVIDIA/Intel 上 Min = 1 GiB、Max = 0
// 都成功（落 8 GiB / 2^47），而有上限的 [1 GiB, 5 GiB) 等窗口因各家 VA 布局回 UNSUCCESSFUL）。M4 只要求"不落第 0 张 Level 1 表"
#define KMP_VA_HIGH_END       0ull
#define KMP_M6_BYTES          (32ull << 20)   // M6：一次映射 ≥ 32 MiB = ≥ 16 张满叶表、超 64 KiB 私有区（18 附录 A M6）
#define KMP_LEAF_SPAN         (2ull << 20)    // 一张叶表覆盖 2 MiB（4 KiB 页 × 512）
#define KMP_WALK_MAX_EXTRA    520             // 起点之外的走表点上限（1 GiB 分配 = 512 张叶表 → 511 个叶表点 + 末页）
#define KMP_NT_PENDING        ((NTSTATUS)0x00000103L)   // STATUS_PENDING：Map/Reserve/MakeResident 成功、要等分页 fence
#define KMP_PRESSURE_BLOCK_BYTES (64ull << 20)  // -Pressure 每块 64 MiB
#define KMP_PRESSURE_MAX_MB      65536ul        // -Pressure 解析上限（MiB；块数 ≤ 1024）

enum { KMP_VA_DEFAULT = 0, KMP_VA_LOW = 1, KMP_VA_HIGH = 2 };
static const char *const VaNames[3] = { "default", "low", "high" };

typedef struct ALLOCOPT {
  unsigned long long Sizes[KMP_MAX_SIZES];   // -Sizes（缺省 4096,65536,2097152,33554432：含 32 MiB 档，M6）
  int                NSizes;
  uint16_t           PrivFlags;              // -Flags → RKG_ALLOC_PRIV.Flags（RKG_ALLOC_PRIV_F_*）
  uint64_t           DrvProt;                // -Prot  → MapGpuVirtualAddress.DriverProtection（RKG_PROT_*）
  int                ProtWrite;              // -Protection → MapGpuVirtualAddress.Protection.Write（缺省 1）
  int                ProtExec;               // -Protection → MapGpuVirtualAddress.Protection.Execute（缺省 1）
  int                Va;                     // -Va    → KMP_VA_*
  int                Rounds;                 // -Rounds
  DWORD              KeepMs;                 // -Keep
  int                KeepGiven;
  int                DryRun;                 // -DryRun：只打印调用计划，不开适配器
  int                Procs;                  // -Procs：子进程数（0 = 单进程）
  int                Kill;                   // -Kill：被结束的子进程序号（1..Procs；0 = 不结束）
  int                Child;                  // -Child：内部，子进程序号
  unsigned long      Ppid;                   // -Ppid：内部，父进程 pid（拼"已进 -Keep"事件名）
  int                InjectFail;             // -InjectFail：内部测试缝：DryRun 时打一条
                                             // T4B-M<nn> FAIL（note=injected (test seam)）后照常走 -Keep/收尾
  int                Evict;                  // -Evict：每轮在 Evict 与再驻留之间插 M05 段（页表驱逐）
  unsigned long      PressureMb;             // -Pressure <MiB>：Evict 前的内存压力（0 = 不做）
} ALLOCOPT;

static ALLOCOPT g_ao;

static void
AllocOptDefaults (void)
{
  memset(&g_ao, 0, sizeof(g_ao));
  g_ao.Sizes[0] = 4096ull;
  g_ao.Sizes[1] = 65536ull;
  g_ao.Sizes[2] = 2097152ull;
  g_ao.Sizes[3] = 33554432ull;
  g_ao.NSizes = 4;
  g_ao.Va = KMP_VA_DEFAULT;
  g_ao.Rounds = 1;
  g_ao.ProtWrite = 1;             // 缺省 write,execute = Protection 0x3
  g_ao.ProtExec = 1;
}

// 记号表（-Flags / -Prot / -Protection）：名字 ↔ 共享头的位
static const char *const FlagNames[3] = { "nocpu", "exclusive", "uncached" };
static const uint64_t    FlagBits[3]  = { RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE, RKG_ALLOC_PRIV_F_EXCLUSIVE, RKG_ALLOC_PRIV_F_UNCACHED };
static const char *const ProtNames[3] = { "ro", "noexec", "uncached" };
static const uint64_t    ProtBits[3]  = { RKG_PROT_READONLY, RKG_PROT_NOEXEC, RKG_PROT_UNCACHED };
// -Protection 的授予位（方向与 -Prot 相反：write/execute = 允许；ParseTokens 的 "none" = 两位全清）
#define KMP_XPROT_WRITE    0x1ull
#define KMP_XPROT_EXECUTE  0x2ull
static const char *const XProtNames[2] = { "write", "execute" };
static const uint64_t    XProtBits[2] = { KMP_XPROT_WRITE, KMP_XPROT_EXECUTE };

// -Protection（授予记号，直接进 D3DDDI_MAPGPUVIRTUALADDRESS.Protection）与 -Prot（限制记号，RKG_PROT_* 进
// DriverProtection）的合并口径：KMD 侧是 "In->ReadOnly || (DriverProtection & RKG_PROT_READONLY)"、
// "In->NoExecute || (DriverProtection & RKG_PROT_NOEXEC)" 的或（driver/paging.c BuildPagingBuffer 的 285-289 行），
// 用户态等价成与——两通道任一不许，位就清 0。缺省（-Protection 不给，ProtWrite=ProtExec=1）= 现状 0x3 不变。
#define ALLOC_PROT_WRITE()  ((g_ao.ProtWrite && !(g_ao.DrvProt & RKG_PROT_READONLY)) ? 1u : 0u)
#define ALLOC_PROT_EXEC()   ((g_ao.ProtExec  && !(g_ao.DrvProt & RKG_PROT_NOEXEC))  ? 1u : 0u)

// "a,b,c" → 位（"none" = 0）；未知记号返回 0（用法错）
static int
ParseTokens (const char *S, const char *const *Names, const uint64_t *Bits, int N, uint64_t *Out)
{
  const char *P = S;

  *Out = 0;
  if (_stricmp(S, "none") == 0) {
    return 1;
  }
  while (*P != '\0') {
    char   Tok[32];
    size_t L = strcspn(P, ",");
    int    I, Hit = 0;

    if (L == 0 || L >= sizeof(Tok)) {
      return 0;
    }
    memcpy(Tok, P, L);
    Tok[L] = '\0';
    for (I = 0; I < N; I++) {
      if (_stricmp(Tok, Names[I]) == 0) {
        *Out |= Bits[I];
        Hit = 1;
        break;
      }
    }
    if (!Hit) {
      return 0;
    }
    P += L;
    if (*P == ',') {
      P++;
      if (*P == '\0') {
        return 0;
      }
    }
  }
  return 1;
}

// 位 → "a,b"（空 = "none"）
static void
TokenStr (uint64_t V, const char *const *Names, const uint64_t *Bits, int N, char *Buf, size_t Cap)
{
  int I;

  Buf[0] = '\0';
  for (I = 0; I < N; I++) {
    if (V & Bits[I]) {
      if (Buf[0] != '\0') {
        strncat(Buf, ",", Cap - strlen(Buf) - 1);
      }
      strncat(Buf, Names[I], Cap - strlen(Buf) - 1);
    }
  }
  if (Buf[0] == '\0') {
    snprintf(Buf, Cap, "none");
  }
}

// -Sizes "4096,65536,…"：每档 1 B..1 GiB，最多 KMP_MAX_SIZES 档
static int
ParseSizes (const char *S)
{
  const char *P = S;
  int         N = 0;

  while (*P != '\0') {
    char              *End;
    unsigned long long V = strtoull(P, &End, 0);

    if (End == P || V == 0 || V > (1ull << 30) || N >= KMP_MAX_SIZES || (*End != ',' && *End != '\0')) {
      return 0;
    }
    g_ao.Sizes[N++] = V;
    P = End;
    if (*P == ',') {
      P++;
      if (*P == '\0') {
        return 0;
      }
    }
  }
  if (N == 0) {
    return 0;
  }
  g_ao.NSizes = N;
  return 1;
}

static void
SizesStr (char *Buf, size_t Cap)
{
  int I;

  Buf[0] = '\0';
  for (I = 0; I < g_ao.NSizes; I++) {
    char One[32];

    snprintf(One, sizeof(One), "%s%llu", I ? "," : "", g_ao.Sizes[I]);
    strncat(Buf, One, Cap - strlen(Buf) - 1);
  }
}

// D3DKMT 返回值的短名（D3DKMT 级 NTSTATUS；信封 status 另用 Nts）
static const char *
KtName (NTSTATUS Nt)
{
  switch ((ULONG)Nt) {
  case 0x00000000UL: return "SUCCESS";
  case 0x00000102UL: return "TIMEOUT";
  case 0x00000103UL: return "PENDING";
  case 0xC0000001UL: return "UNSUCCESSFUL";
  case 0xC0000002UL: return "NOT_IMPLEMENTED";
  case 0xC0000008UL: return "INVALID_HANDLE";
  case 0xC000000DUL: return "INVALID_PARAMETER";
  case 0xC0000017UL: return "NO_MEMORY";
  case 0xC0000022UL: return "ACCESS_DENIED";
  case 0xC000009AUL: return "INSUFFICIENT_RESOURCES";
  case 0xC00000BBUL: return "NOT_SUPPORTED";
  case 0xC00002B6UL: return "DEVICE_REMOVED";
  case 0xC01E0001UL: return "GRAPHICS_INSUFFICIENT_DMA_BUFFER";
  case 0xC01E0100UL: return "GRAPHICS_NO_VIDEO_MEMORY";
  case 0xC01E0102UL: return "GRAPHICS_ALLOCATION_BUSY";
  case 0xC01E0106UL: return "GRAPHICS_ALLOCATION_INVALID";
  case 0xC01E0114UL: return "GRAPHICS_INVALID_ALLOCATION_HANDLE";
  case 0xC01E0200UL: return "GRAPHICS_GPU_EXCEPTION_ON_DEVICE";
  default:           return "?";
  }
}

static const char *
Ktx (NTSTATUS Nt)
{
  static char Buf[8][64];
  static int  Slot;

  Slot = (Slot + 1) & 7;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX(%s)", (unsigned long)(ULONG)Nt, KtName(Nt));
  return Buf[Slot];
}

// Map/Reserve/MakeResident：0 或 STATUS_PENDING（要等分页 fence）都算成功
static int
KtOk (NTSTATUS Nt)
{
  return Nt == 0 || Nt == KMP_NT_PENDING;
}

typedef struct KALLOC {
  unsigned long long     Req;      // -Sizes 原值
  unsigned long long     Bytes;    // 4 KiB 取整（Map 的 SizeInPages × 4096）
  RKG_ALLOC_PRIV2        Priv;     // CreateAllocation2 的 pPrivateDriverData（共享头 §13，Version 2，48 B）
  D3DKMT_HANDLE          hAlloc;
  int                    Resv;     // -Va low/high：已 ReserveGpuVirtualAddress
  D3DGPU_VIRTUAL_ADDRESS ResvVa;
  int                    Mapped;
  D3DGPU_VIRTUAL_ADDRESS Va;
} KALLOC;

// RKG_ALLOC_PRIV2（共享头 §13，48 B，Version 2；KMD 只收 Version 2，Version 1 回 INVALID_PARAMETER）。
// 由来：§8 的 RKG_ALLOC_PRIV（Version 1）没有"请求尺寸"字段，而 KMD 的 DXGK_ALLOCATIONINFO.Size 是输出（WDK d3dkmddi.h），
// 只能从私有数据得知 UMD 要多大（开发板实测）。Size = -Sizes 原值（KMD 按 4 KiB 向上取整）；Alignment = 0 = 4 KiB
// （§13 注释）。ExclusiveVmSeq：F_EXCLUSIVE 时填 1【假设：ABI 2 没有把进程 VM 代号告诉 UMD 的通道】；Label = pid<<32 | 序号。
static void
AllocPrivFill (RKG_ALLOC_PRIV2 *P, int Index, unsigned long long Size)
{
  memset(P, 0, sizeof(*P));
  P->Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P->Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P->Base.Flags = g_ao.PrivFlags;
  P->Base.BoFlags = 0;
  P->Base.ExclusiveVmSeq = (g_ao.PrivFlags & RKG_ALLOC_PRIV_F_EXCLUSIVE) ? 1ull : 0ull;
  P->Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | (uint32_t)Index;
  P->Size = Size;
  P->Alignment = 0;
  P->Reserved = 0;
}

static const char *
HexBytes (const void *Src, size_t N)
{
  static char    Buf[2 * 64 + 1];
  const uint8_t *B = (const uint8_t *)Src;
  size_t         I;

  Buf[0] = '\0';
  for (I = 0; I < N && I < 64; I++) {
    snprintf(Buf + 2 * I, sizeof(Buf) - 2 * I, "%02X", B[I]);
  }
  return Buf;
}

// 子进程：进 -Keep 时通知父进程（父进程据此 TerminateProcess；事件由父进程建，名字 = Local\kmtprobe-keep-<ppid>-<i>）
static void
KeepSignal (void)
{
  char   Name[96];
  HANDLE Ev;

  if (g_ao.Child <= 0 || g_ao.Ppid == 0) {
    return;
  }
  snprintf(Name, sizeof(Name), "Local\\kmtprobe-keep-%lu-%d", g_ao.Ppid, g_ao.Child);
  Ev = OpenEventA(EVENT_MODIFY_STATE, FALSE, Name);
  if (Ev == NULL) {
    LineInfo(KMP_M(12), "step=keep_signal event=%s gle=%lu note=parent event not found (parent gone?)", Name, GetLastError());
    return;
  }
  SetEvent(Ev);
  CloseHandle(Ev);
}

static void
PrintAllocPlan (void)
{
  char Sz[KMP_MAX_SIZES * 24], Fl[64], Pr[64];
  RKG_ALLOC_PRIV2 P;

  SizesStr(Sz, sizeof(Sz));
  TokenStr(g_ao.PrivFlags, FlagNames, FlagBits, 3, Fl, sizeof(Fl));
  TokenStr(g_ao.DrvProt, ProtNames, ProtBits, 3, Pr, sizeof(Pr));
  LineInfo(KMP_M(0), "step=plan mode=%s dryrun=%d sizes=%s flags=0x%04X(%s) prot=0x%llX(%s) va=%s rounds=%d keep_ms=%lu "
           "procs=%d kill=%d pid=%lu evict=%d pressure_mb=%lu", g_ao.Child > 0 ? "child" : (g_ao.Procs > 0 ? "parent" : "single"),
           g_ao.DryRun, Sz, g_ao.PrivFlags, Fl, (unsigned long long)g_ao.DrvProt, Pr, VaNames[g_ao.Va], g_ao.Rounds,
           (unsigned long)g_ao.KeepMs, g_ao.Procs, g_ao.Kill, (unsigned long)GetCurrentProcessId(), g_ao.Evict, g_ao.PressureMb);
  AllocPrivFill(&P, 0, g_ao.Sizes[0]);
  LineInfo(KMP_M(9), "step=priv_layout bytes=%u magic=0x%08X version=%u flags=0x%04X exclusive_vm_seq=%llu alignment=%u abi=%u "
           "note=RKG_ALLOC_PRIV2 (shared header s13): Size = the requested size of each allocation; the KMD takes version 2 only",
           (unsigned)sizeof(P), P.Base.Magic, P.Base.Version, P.Base.Flags, (unsigned long long)P.Base.ExclusiveVmSeq, P.Alignment,
           RKGPU_WDDM_ABI_VERSION);
  if (g_ao.PrivFlags & RKG_ALLOC_PRIV_F_EXCLUSIVE) {
    LineInfo(KMP_M(9), "step=priv_exclusive exclusive_vm_seq=1 note=assumption: no ABI 2/3 channel tells the UMD its VM sequence "
             "number; a KMD 'E' log for a mismatch is then expected, not a probe bug");
  }
}

// M10：一个分配的 Lock2 往返（读/写都包在 SEH 里：映射比请求小或不可写时报 FAIL，不崩）。返回 1 = 无 FAIL
static uint32_t
KmpPattern (SIZE_T J, uint32_t Seed)
{
  return 0xA5C30000u ^ ((uint32_t)J * 2654435761u) ^ Seed;
}

static int
LockCheck (int Round, int Index, D3DKMT_HANDLE hDevice, KALLOC *K)
{
  D3DKMT_LOCK2             L;
  D3DKMT_UNLOCK2           U;
  MEMORY_BASIC_INFORMATION Mbi;
  NTSTATUS                 Nt;
  volatile uint32_t       *P;
  SIZE_T                   Bytes = (SIZE_T)K->Bytes, Words, J;
  SIZE_T                   FirstNz = (SIZE_T)-1, Bad = 0, FirstBad = 0;
  uint32_t                 Seed = ((uint32_t)Round << 8) ^ (uint32_t)Index;
  int                      Fault = 0;
  DWORD                    Code = 0;

  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = K->hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    LineFail(KMP_M(10), "step=lock2 round=%d alloc=%d nt=%s pdata=%p note=Lock2 failed (CPU host aperture?)", Round,
             Index, Ktx(Nt), L.pData);
    return 0;
  }
  memset(&Mbi, 0, sizeof(Mbi));
  if (VirtualQuery(L.pData, &Mbi, sizeof(Mbi)) == 0) {
    LineInfo(KMP_M(10), "step=virtualquery round=%d alloc=%d gle=%lu", Round, Index, GetLastError());
  } else if (Mbi.RegionSize < Bytes) {
    LineInfo(KMP_M(10), "step=lock2_region round=%d alloc=%d region=%zu want=%zu note=the CPU view is smaller than the requested "
             "size (KMD Size?); only the region is touched", Round, Index, (size_t)Mbi.RegionSize, (size_t)Bytes);
    Bytes = Mbi.RegionSize;
  }
  LinePass(KMP_M(10), "step=lock2 round=%d alloc=%d nt=%s cpu_va=%p protect=0x%lX(base=0x%lX writecombine=%u nocache=%u) "
           "state=0x%lX type=0x%lX region=%zu", Round, Index, Ktx(Nt), L.pData, (unsigned long)Mbi.Protect,
           (unsigned long)(Mbi.Protect & 0xFFu), (Mbi.Protect & PAGE_WRITECOMBINE) ? 1u : 0u,
           (Mbi.Protect & PAGE_NOCACHE) ? 1u : 0u, (unsigned long)Mbi.State, (unsigned long)Mbi.Type, (size_t)Mbi.RegionSize);
  P = (volatile uint32_t *)L.pData;
  Words = Bytes / 4u;
  __try {
    for (J = 0; J < Words; J++) {
      if (P[J] != 0u) {
        FirstNz = J * 4u;
        break;
      }
    }
    for (J = 0; J < Words; J++) {
      P[J] = KmpPattern(J, Seed);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Fault = 1;
    Code = GetExceptionCode();
  }
  if (Fault) {
    LineFail(KMP_M(10), "step=lock2_access round=%d alloc=%d exception=0x%08lX note=CPU access to the Lock2 view faulted", Round,
             Index, (unsigned long)Code);
  } else {
    LineInfo(KMP_M(10), "step=lock2_readback round=%d alloc=%d bytes=%zu all_zero=%u first_nonzero=%lld note=new allocation "
             "content (who zeroes system memory is undocumented; record only)", Round, Index, (size_t)Bytes,
             FirstNz == (SIZE_T)-1 ? 1u : 0u, FirstNz == (SIZE_T)-1 ? -1ll : (long long)FirstNz);
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = K->hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Nt != 0) {
    LineFail(KMP_M(10), "step=unlock2 round=%d alloc=%d nt=%s", Round, Index, Ktx(Nt));
    return 0;
  }
  LinePass(KMP_M(10), "step=unlock2 round=%d alloc=%d nt=%s", Round, Index, Ktx(Nt));
  if (Fault) {
    return 0;
  }
  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = K->hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    LineFail(KMP_M(10), "step=relock2 round=%d alloc=%d nt=%s pdata=%p", Round, Index, Ktx(Nt), L.pData);
    return 0;
  }
  P = (volatile uint32_t *)L.pData;
  __try {
    for (J = 0; J < Words; J++) {
      if (P[J] != KmpPattern(J, Seed)) {
        if (Bad == 0) {
          FirstBad = J * 4u;
        }
        Bad++;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Fault = 1;
    Code = GetExceptionCode();
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = K->hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Fault) {
    LineFail(KMP_M(10), "step=relock2_compare round=%d alloc=%d exception=0x%08lX cpu_va=%p", Round, Index, (unsigned long)Code,
             L.pData);
  } else if (Bad != 0) {
    LineFail(KMP_M(10), "step=relock2_compare round=%d alloc=%d cpu_va=%p bytes=%zu mismatched_words=%zu first_bad=%zu "
             "note=write -> Unlock2 -> Lock2 did not read back the pattern", Round, Index, L.pData, (size_t)Bytes, (size_t)Bad,
             (size_t)FirstBad);
  } else {
    LinePass(KMP_M(10), "step=relock2_compare round=%d alloc=%d cpu_va=%p bytes=%zu match=1", Round, Index, L.pData,
             (size_t)Bytes);
  }
  if (Nt != 0) {
    LineFail(KMP_M(10), "step=unlock2_again round=%d alloc=%d nt=%s", Round, Index, Ktx(Nt));
    return 0;
  }
  return (!Fault && Bad == 0) ? 1 : 0;
}

// M2：等分页 fence（WaitForSynchronizationObjectFromCpu + 事件，KMP_FENCE_TIMEOUT_MS 上限，不用无限等的 NULL 事件形态）。
// 返回 1 = 等到；0 = 调用失败（FAIL 已记）；-1 = 超时（FAIL 已记；调用方不再收尾、直接结束进程）
static int
WaitPagingFence (const char *Step, int Round, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hSync, volatile UINT64 *FenceCpu,
                 UINT64 Fence)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE    Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  NTSTATUS  Nt;
  DWORD     Wr, Ms;
  ULONGLONG T0;

  if (Ev == NULL) {
    LineFail(KMP_M(2), "step=wait_%s round=%d note=CreateEvent failed gle=%lu", Step, Round, GetLastError());
    return 0;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &hSync;
  W.FenceValueArray = &Fence;
  W.hAsyncEvent = Ev;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    LineFail(KMP_M(2), "step=wait_%s round=%d fence=%llu nt=%s note=WaitForSynchronizationObjectFromCpu refused", Step, Round,
             (unsigned long long)Fence, Ktx(Nt));
    CloseHandle(Ev);
    return 0;
  }
  Wr = WaitForSingleObject(Ev, KMP_FENCE_TIMEOUT_MS);
  Ms = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    LinePass(KMP_M(2), "step=wait_%s round=%d fence=%llu cpu_fence=%llu ms=%lu", Step, Round, (unsigned long long)Fence,
             FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull, (unsigned long)Ms);
    CloseHandle(Ev);
    return 1;
  }
  // 事件不关：内核那次异步等待还挂着它
  LineFail(KMP_M(2), "step=wait_%s round=%d fence=%llu cpu_fence=%llu ms=%lu wait=0x%lX note=paging fence not reached within "
           "%u ms (M2: paging submission not completed / VidSch hang / TDR? see KMD log and System events)", Step, Round,
           (unsigned long long)Fence, FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull, (unsigned long)Ms,
           (unsigned long)Wr, KMP_FENCE_TIMEOUT_MS);
  return -1;
}

// ReserveGpuVirtualAddress：D3DDDI_RESERVEGPUVIRTUALADDRESS 的 hPagingQueue / hAdapter 是同一个联合（d3dukmdt.h），
// 头文件没说 D3DKMT 入口用哪一个：先按 hAdapter（与 FreeGpuVirtualAddress 对称），INVALID_PARAMETER/INVALID_HANDLE 再按
// hPagingQueue 重试一次，打印实际用的是哪个（PC 实测：NVIDIA/Intel 上两种都被接受）
static NTSTATUS
ReserveVa (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hQueue, UINT64 Size, UINT64 Min, UINT64 Max, D3DGPU_VIRTUAL_ADDRESS *Va,
           const char **Via)
{
  D3DDDI_RESERVEGPUVIRTUALADDRESS R;
  NTSTATUS                        Nt;

  memset(&R, 0, sizeof(R));
  R.hAdapter = hAdapter;
  R.MinimumAddress = Min;
  R.MaximumAddress = Max;
  R.Size = Size;
  R.ReservationType = D3DDDIGPUVIRTUALADDRESS_RESERVE_NO_ACCESS;
  Nt = D3DKMTReserveGpuVirtualAddress(&R);
  *Via = "hadapter";
  if (Nt == (NTSTATUS)0xC000000DL || Nt == (NTSTATUS)0xC0000008L) {
    memset(&R, 0, sizeof(R));
    R.hPagingQueue = hQueue;
    R.MinimumAddress = Min;
    R.MaximumAddress = Max;
    R.Size = Size;
    R.ReservationType = D3DDDIGPUVIRTUALADDRESS_RESERVE_NO_ACCESS;
    Nt = D3DKMTReserveGpuVirtualAddress(&R);
    *Via = "hpagingqueue(retry)";
  }
  *Va = R.VirtualAddress;
  return Nt;
}

// ---- 0xE02 走表（M3/M4/M11；共享头 §12） ----
// LPAE 描述符位：与 driver/mcupt.h 同值（工具不 include 驱动内部头；属性的取法见 driver/mcupt.c 的 McuPtAttr）
#define KMP_LPAE_TYPE_MASK   0x3ull
#define KMP_LPAE_TABLE       0x3ull                    // L0～L2：下一级表；L3：页
#define KMP_LPAE_BLOCK       0x1ull                    // L0～L2：块（GPUMMUCAPS 不报大页，不该出现）
#define KMP_LPAE_PA_MASK     0x0000FFFFFFFFF000ull
#define KMP_LPAE_ATTRIDX(d)  ((unsigned)(((d) >> 2) & 7u))    // [4:2]：0 = NC（MAIR 0x44），1 = WB（MAIR 0xFF）
#define KMP_LPAE_AP_RO(d)    ((unsigned)(((d) >> 7) & 1u))    // AP[2]
#define KMP_LPAE_SH(d)       ((unsigned)(((d) >> 8) & 3u))    // 2 = 外部共享（NC 用），3 = 内部共享（WB 用）
#define KMP_LPAE_AF(d)       ((unsigned)(((d) >> 10) & 1u))
#define KMP_LPAE_NG(d)       ((unsigned)(((d) >> 11) & 1u))
#define KMP_LPAE_XN(d)       ((unsigned)(((d) >> 53) & 3u))   // UXN|PXN
enum { KMP_WALK_ANY = 0, KMP_WALK_MAPPED = 1 };        // 期望：任意 / 必须已映射（Map + MakeResident 之后）

// 0xE02 走一次（管理级：hDevice 须由 elevated 进程建；第 0 段风格：入 16、出 144 = 写出字节数）。返回 1 = 拿到出参
static int
WalkVa (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint64_t Va, rkgpu_pt_walk_out *Out, NTSTATUS *Nt, int32_t *Inner,
        const char **Why)
{
  uint32_t         Total;
  uint8_t         *Buf = EscAlloc(RKGPU_ESC_PT_WALK, 0, 0, &Total);
  rkgpu_esc_hdr   *H;
  rkgpu_pt_walk_in In;
  int              Ok = 0;

  *Why = "";
  *Inner = 0;
  *Nt = 0;
  memset(Out, 0, sizeof(*Out));
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    *Why = "out of memory";
    return 0;
  }
  memset(&In, 0, sizeof(In));
  In.va = Va;
  memcpy(Buf + RKGPU_ESC_ARGS_OFFSET, &In, sizeof(In));
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_PT_WALK, Buf, Total, Inner, NULL);
  H = (rkgpu_esc_hdr *)Buf;
  if (*Nt != 0) {
    *Why = ChannelHint(*Nt);
  } else if (*Inner != 0) {
    *Why = StatusHint(RKGPU_ESC_PT_WALK, *Inner);
  } else if (!CheckEnvelope(KMP_M(3), H, Total, RKGPU_ESC_PT_WALK)) {
    *Why = "envelope mismatch";
  } else if (H->args_size != (uint32_t)sizeof(*Out)) {
    *Why = "out args_size is not sizeof(rkgpu_pt_walk_out) (shared header s12)";
  } else {
    memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*Out));
    Ok = 1;
  }
  free(Buf);
  return Ok;
}

static const char *
WalkFlagStr (uint32_t F)
{
  static char Buf[128];

  Buf[0] = '\0';
  if (F & RKGPU_PT_WALK_F_ROOT)          strcat(Buf, "|root");
  if (F & RKGPU_PT_WALK_F_ROOT_OBSERVED) strcat(Buf, "|root_observed");
  if (F & RKGPU_PT_WALK_F_IN_RESV)       strcat(Buf, "|in_resv");
  if (F & RKGPU_PT_WALK_F_KMD_LEAF)      strcat(Buf, "|kmd_leaf");
  if (F & RKGPU_PT_WALK_F_LINKED)        strcat(Buf, "|linked");
  if (F & RKGPU_PT_WALK_F_AS_BOUND)      strcat(Buf, "|as_bound");
  if (F & RKGPU_PT_WALK_F_READ_FAIL)     strcat(Buf, "|read_fail");
  if (F & RKGPU_PT_WALK_F_MAPPED)        strcat(Buf, "|mapped");
  return Buf[0] != '\0' ? Buf + 1 : "-";
}

// 4 个 u64 → "0x…,0x…,0x…,0x…"（只打 levels 个；脚本按这个格式取 table_pa 与 'pg upd#' 日志比对）
static void
Hex4 (const uint64_t *V, uint32_t N, char *Buf, size_t Cap)
{
  uint32_t I;

  Buf[0] = '\0';
  for (I = 0; I < N && I < RKGPU_PT_WALK_LEVELS; I++) {
    char One[24];

    snprintf(One, sizeof(One), "%s0x%llX", I ? "," : "", (unsigned long long)V[I]);
    strncat(Buf, One, Cap - strlen(Buf) - 1);
  }
  if (Buf[0] == '\0') {
    snprintf(Buf, Cap, "-");
  }
}

// M3（表描述符的 PA）+ M11（AttrIdx）+ M20（xn_bit）。kmtprobe 能自己判的只有下面这一条：
// 表描述符写错时表描述符里的 PA 是错的，下一级表读不了
// （flags 带 READ_FAIL）或读到的不是表描述符（块/保留编码）→ FAIL。R1 (a)（table_pa[i+1] 对照 'pg upd#' 的 "pt … (pa X)"）与
// (c)（out_pa 页框对照 'pg upd#' 的 as-byte 列）要驱动日志，本行把 table_pa/out_pa 原值打出来，由板上脚本或人工比对。
// Expect = KMP_WALK_MAPPED：Map + 驻留 fence 之后走，叶级必须有效。ExpProt ≥ 0 时另判叶描述符的属性：缓存（AttrIdx 1 + 内部共享）
// 或 NC（RKG_PROT_UNCACHED / F_UNCACHED：AttrIdx 0 + 外部共享），ro → AP[2]、noexec → UXN|PXN（driver/mcupt.c 的 McuPtAttr）。
// M03 walk 行带 xn= 列（叶描述符 bit53..54 的 UXN|PXN，mcupt.h MCUPT_PTE_XN / mcupt.c McuPtAttr 的 NoExec）；
// ExpProt ≥ 0（alloc 路径）再打 M20 step=xn_bit——期望 XN 由 -Protection 与 -Prot 的合并口径派生（ALLOC_PROT_EXEC 的反义），
// xn 不符 → FAIL（ Protection.Execute 位没有端到端落到页表）。
static void
PrintWalk (const char *Ctx, int Round, uint64_t Va, const rkgpu_pt_walk_out *W, int Expect, int WantUncached, long long ExpProt)
{
  char        Tp[4 * 24], Ds[4 * 24];
  const char *V = "INFO", *Note = "";
  uint32_t    L = W->levels;
  uint64_t    Last = L != 0 ? W->desc[L - 1] : 0;
  unsigned    LastXn = (L != 0) ? KMP_LPAE_XN(Last) : 0u;   // 最后一级描述符的 XN（xn= 列）

  Hex4(W->table_pa, L, Tp, sizeof(Tp));
  Hex4(W->desc, L, Ds, sizeof(Ds));
  if ((W->flags & RKGPU_PT_WALK_F_ROOT) == 0) {
    Note = "no root table PA (no SetRootPageTable and no observed root-level UPDATE): nothing walked";
  } else if (W->flags & RKGPU_PT_WALK_F_READ_FAIL) {
    V = "FAIL";
    Note = L == 0 ? "root table PA not readable as RAM (SetRootPageTable SegmentOffset taken as PA?)" :
           "a table PA taken from a descriptor is not readable RAM: PTE address unit suspect (RKG_DXGK_PTE_PA)";
  } else if (L == 0) {
    Note = "no level read";
  } else if (L < RKGPU_PT_WALK_LEVELS && (Last & KMP_LPAE_TYPE_MASK) == KMP_LPAE_BLOCK) {
    V = "FAIL";
    Note = "block descriptor above the leaf level (GPUMMUCAPS reports no large pages): PTE address unit or table write suspect";
  } else if ((W->flags & RKGPU_PT_WALK_F_MAPPED) != 0) {
    V = "PASS";
    Note = "every table PA was readable RAM and the leaf descriptor is a valid page (R1 b); compare table_pa / out_pa with the "
           "'pg upd#' log (R1 a/c)";
  } else if (L == RKGPU_PT_WALK_LEVELS && (Last & KMP_LPAE_TYPE_MASK) == KMP_LPAE_BLOCK) {
    V = "FAIL";
    Note = "reserved encoding (0b01) in the leaf table";
  } else if (Expect == KMP_WALK_MAPPED) {
    V = "FAIL";
    Note = "not mapped (invalid descriptor) although Map + MakeResident completed";
  } else {
    Note = "not mapped at this VA (invalid descriptor)";
  }
  if (strcmp(V, "FAIL") == 0) {
    LineFail(KMP_M(3), "step=walk ctx=%s round=%d va=0x%llX levels=%u flags=0x%X(%s) root_pa=0x%llX root_entries=%u table_pa=%s "
             "desc=%s out_pa=0x%llX xn=%u note=%s", Ctx, Round, (unsigned long long)Va, L, W->flags, WalkFlagStr(W->flags),
             (unsigned long long)W->root_pa, W->root_entries, Tp, Ds, (unsigned long long)W->out_pa, LastXn, Note);
  } else if (strcmp(V, "PASS") == 0) {
    LinePass(KMP_M(3), "step=walk ctx=%s round=%d va=0x%llX levels=%u flags=0x%X(%s) root_pa=0x%llX root_entries=%u table_pa=%s "
             "desc=%s out_pa=0x%llX xn=%u note=%s", Ctx, Round, (unsigned long long)Va, L, W->flags, WalkFlagStr(W->flags),
             (unsigned long long)W->root_pa, W->root_entries, Tp, Ds, (unsigned long long)W->out_pa, LastXn, Note);
  } else {
    LineInfo(KMP_M(3), "step=walk ctx=%s round=%d va=0x%llX levels=%u flags=0x%X(%s) root_pa=0x%llX root_entries=%u table_pa=%s "
             "desc=%s out_pa=0x%llX xn=%u note=%s", Ctx, Round, (unsigned long long)Va, L, W->flags, WalkFlagStr(W->flags),
             (unsigned long long)W->root_pa, W->root_entries, Tp, Ds, (unsigned long long)W->out_pa, LastXn, Note);
  }
  if ((W->flags & RKGPU_PT_WALK_F_MAPPED) != 0) {
    uint64_t D = W->desc[RKGPU_PT_WALK_LEVELS - 1];
    unsigned Ai = KMP_LPAE_ATTRIDX(D), Sh = KMP_LPAE_SH(D), Ro = KMP_LPAE_AP_RO(D), Xn = KMP_LPAE_XN(D);
    unsigned WantAi = WantUncached ? 0u : 1u, WantSh = WantUncached ? 2u : 3u;

    if (ExpProt < 0) {
      LineInfo(KMP_M(11), "step=walk_attr ctx=%s round=%d va=0x%llX desc=0x%llX attridx=%u(%s) sh=%u ap_ro=%u xn=%u af=%u ng=%u",
               Ctx, Round, (unsigned long long)Va, (unsigned long long)D, Ai, Ai == 0u ? "NC" : (Ai == 1u ? "WB" : "?"), Sh, Ro, Xn,
               KMP_LPAE_AF(D), KMP_LPAE_NG(D));
    } else {
      // 期望按 -Protection 与 -Prot 的合并口径派生（KMD 位定义：mcupt.c McuPtAttr 的 ReadOnly → AP[2]、
      // PT_FLAG_NOEXEC → UXN|PXN；缺省与旧派生一致）
      unsigned WantRo = !ALLOC_PROT_WRITE(), WantXn = !ALLOC_PROT_EXEC() ? 3u : 0u;

      if (Ai == WantAi && Sh == WantSh && Ro == WantRo && Xn == WantXn) {
        LinePass(KMP_M(11), "step=walk_attr ctx=%s round=%d va=0x%llX desc=0x%llX attridx=%u(%s) sh=%u ap_ro=%u xn=%u af=%u ng=%u "
                 "expect=attridx%u/sh%u/ro%u/xn%u", Ctx, Round, (unsigned long long)Va, (unsigned long long)D, Ai,
                 Ai == 0u ? "NC" : "WB", Sh, Ro, Xn, KMP_LPAE_AF(D), KMP_LPAE_NG(D), WantAi, WantSh, WantRo, WantXn);
      } else {
        LineFail(KMP_M(11), "step=walk_attr ctx=%s round=%d va=0x%llX desc=0x%llX attridx=%u sh=%u ap_ro=%u xn=%u af=%u ng=%u "
                 "expect=attridx%u/sh%u/ro%u/xn%u note=leaf attributes differ from RkgLpaeAttr (only "
                 "RKG_PROT_UNCACHED / F_UNCACHED make it NC; F_UNCACHED needs hAllocation = ours, M19)", Ctx, Round,
                 (unsigned long long)Va, (unsigned long long)D, Ai, Sh, Ro, Xn, KMP_LPAE_AF(D), KMP_LPAE_NG(D), WantAi, WantSh,
                 WantRo, WantXn);
      }
      // M20：Protection.Execute 位端到端（0xC00 段 protection → KMD 叶描述符 UXN|PXN）。
      // M11 已把整套属性一起判，这行单独把 Execute 位拎出来，四轮上板踩的 bug ②（UMD 写反 Execute）回归时一眼定位。
      if (Xn == WantXn) {
        LinePass(KMP_M(20), "step=xn_bit ctx=%s round=%d va=0x%llX xn=%u expect_xn=%u note=Protection.Execute honored by the KMD "
                 "leaf descriptor (UXN|PXN = bit53..54, driver/mcupt.c McuPtAttr)", Ctx, Round, (unsigned long long)Va, Xn, WantXn);
      } else {
        LineFail(KMP_M(20), "step=xn_bit ctx=%s round=%d va=0x%llX xn=%u expect_xn=%u note=Protection.Execute did not reach the KMD "
                 "leaf descriptor (UXN|PXN = bit53..54, driver/mcupt.c McuPtAttr; regression)", Ctx, Round,
                 (unsigned long long)Va, Xn, WantXn);
      }
    }
  }
  if (W->flags & RKGPU_PT_WALK_F_IN_RESV) {
    LineInfo(KMP_M(4), "step=walk_in_resv ctx=%s round=%d va=0x%llX resv=[0x%llX,+0x%llX) kmd_leaf_pa=0x%llX kmd_leaf_pte=0x%llX "
             "linked_mask=0x%X", Ctx, Round, (unsigned long long)Va, (unsigned long long)W->resv_start,
             (unsigned long long)W->resv_size, (unsigned long long)W->kmd_leaf_pa, (unsigned long long)W->kmd_leaf_pte,
             W->linked_mask);
  }
}

// M4（预留项改写）：走本进程内核预留区起点，看 Level 1（LPAE 第 3 步，desc[2]）是否指向本进程的 KMD 叶表（F_KMD_LEAF）。
// Judge = 1（-Va low：本进程在第 0 张 Level 1 表里映射过）→ 没指向 KMD 叶表判 FAIL；其余 INFO。
static void
PrintWalkResv (int Round, const rkgpu_pt_walk_out *W, int Judge)
{
  char        Ds[4 * 24];
  const char *Note;
  int         Verdict;   // 1 PASS, 0 FAIL, -1 INFO

  Hex4(W->desc, W->levels, Ds, sizeof(Ds));
  if ((W->flags & RKGPU_PT_WALK_F_IN_RESV) == 0) {
    Verdict = -1;
    Note = "va not in the reservation (no KMD leaf-table reservation?)";
  } else if (W->flags & RKGPU_PT_WALK_F_KMD_LEAF) {
    Verdict = 1;
    Note = "the level-1 entry over the reservation points at our KMD leaf table (reservation rewrite in effect)";
  } else if ((W->flags & RKGPU_PT_WALK_F_ROOT) == 0) {
    Verdict = -1;
    Note = "no root table PA: the level-1 entry cannot be read (kmd_leaf_* still shown)";
  } else if (W->flags & RKGPU_PT_WALK_F_READ_FAIL) {
    Verdict = Judge ? 0 : -1;
    Note = "a table PA was not readable RAM before reaching the level-1 entry";
  } else {
    Verdict = Judge ? 0 : -1;
    Note = W->levels < 3 ? "the level-1 table over the reservation is not present (walk stopped above it)" :
           "the level-1 entry over the reservation does not point at our KMD leaf table (reservation rewrite missing)";
  }
  if (Verdict == 1) {
    LinePass(KMP_M(4), "step=walk_resv round=%d va=0x%llX resv=[0x%llX,+0x%llX) levels=%u flags=0x%X(%s) desc=%s kmd_leaf_pa=0x%llX "
             "kmd_leaf_pte=0x%llX linked_mask=0x%X note=%s", Round, (unsigned long long)W->va, (unsigned long long)W->resv_start,
             (unsigned long long)W->resv_size, W->levels, W->flags, WalkFlagStr(W->flags), Ds, (unsigned long long)W->kmd_leaf_pa,
             (unsigned long long)W->kmd_leaf_pte, W->linked_mask, Note);
  } else if (Verdict == 0) {
    LineFail(KMP_M(4), "step=walk_resv round=%d va=0x%llX resv=[0x%llX,+0x%llX) levels=%u flags=0x%X(%s) desc=%s kmd_leaf_pa=0x%llX "
             "kmd_leaf_pte=0x%llX linked_mask=0x%X note=%s", Round, (unsigned long long)W->va, (unsigned long long)W->resv_start,
             (unsigned long long)W->resv_size, W->levels, W->flags, WalkFlagStr(W->flags), Ds, (unsigned long long)W->kmd_leaf_pa,
             (unsigned long long)W->kmd_leaf_pte, W->linked_mask, Note);
  } else {
    LineInfo(KMP_M(4), "step=walk_resv round=%d va=0x%llX resv=[0x%llX,+0x%llX) levels=%u flags=0x%X(%s) desc=%s kmd_leaf_pa=0x%llX "
             "kmd_leaf_pte=0x%llX linked_mask=0x%X note=%s", Round, (unsigned long long)W->va, (unsigned long long)W->resv_start,
             (unsigned long long)W->resv_size, W->levels, W->flags, WalkFlagStr(W->flags), Ds, (unsigned long long)W->kmd_leaf_pa,
             (unsigned long long)W->kmd_leaf_pte, W->linked_mask, Note);
  }
}

// alloc 的自动走表：映射与驻留 fence 都完成之后，每个已映射分配走一次起点（M3 + M11）
// 另走：分配跨到的每张叶表里落在分配内的最低一页，以及分配的末页（只走起点时，32 MiB 分配只落在 16 张
// 叶表的第 1 张，其余 15 张只有日志与 CPU 读回作证）；再走一次本进程内核预留区起点（M4）。只对认出
// 是我们的适配器走（g_allocOurs；不给别人的 KMD 发私有 Escape）。管理级码：没以管理员运行时驱动回 EACCES → INFO 不判
//（板上脚本以管理员跑）。
static int g_allocOurs;

// 起点之外的走表点（纯函数，输入 Va / Bytes，输出新增点列表；与起点重合的不算）：
// 分配跨到的每张叶表（KMP_LEAF_SPAN = 2 MiB）里落在分配内的最低一页 = 该叶表的底（起点所在的第一张叶表的那一页就是起点
// 本身，跳过）；再加分配的末页 Va + Bytes − 4096（Bytes 已按 4 KiB 取整），与已有各点按值去重。Pts 只装前 Cap 个，
// 返回值是实际个数（调用方按 min(返回, Cap) 走）。示例（VA 0x4400000，2 MiB 对齐）：4 KiB → 0、64 KiB → 1（末页）、
// 2 MiB → 1（末页）、32 MiB → 16（15 张后续叶表各一 + 末页），即总走表点 1/2/2/17。
static int
AllocWalkPoints (uint64_t Va, uint64_t Bytes, uint64_t *Pts, int Cap)
{
  uint64_t FirstLeaf = Va / KMP_LEAF_SPAN;
  uint64_t LastLeaf  = (Va + Bytes - 1) / KMP_LEAF_SPAN;
  uint64_t Last      = Va + Bytes - 4096ull;
  uint64_t L;
  int      N = 0, I, Dup;

  for (L = FirstLeaf + 1; L <= LastLeaf; L++) {
    if (N < Cap) {
      Pts[N] = L * KMP_LEAF_SPAN;
    }
    N++;
  }
  if (Last != Va) {
    Dup = 0;
    for (I = 0; I < N && I < Cap; I++) {
      if (Pts[I] == Last) {
        Dup = 1;
        break;
      }
    }
    if (!Dup) {
      if (N < Cap) {
        Pts[N] = Last;
      }
      N++;
    }
  }
  return N;
}

static void
AllocWalks (int Round, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, const KALLOC *K, int N)
{
  rkgpu_pt_walk_out W;
  NTSTATUS          Nt;
  int32_t           Inner;
  const char       *Why;
  int               I, HaveResv = 0;
  uint64_t          ResvStart = 0;
  int               WantUnc = ((g_ao.DrvProt & RKG_PROT_UNCACHED) != 0 || (g_ao.PrivFlags & RKG_ALLOC_PRIV_F_UNCACHED) != 0) ? 1 : 0;

  if (!g_allocOurs) {
    LineInfo(KMP_M(3), "step=walk round=%d skip=foreign note=not our adapter: no 0xE02 to a foreign KMD", Round);
    return;
  }
  for (I = 0; I < N; I++) {
    char     Ctx[24];
    uint64_t Pts[KMP_WALK_MAX_EXTRA];
    int      Pn, P, Leafs;

    if (!K[I].Mapped) {
      continue;
    }
    snprintf(Ctx, sizeof(Ctx), "alloc%d", I);
    if (!WalkVa(hAdapter, hDevice, K[I].Va, &W, &Nt, &Inner, &Why)) {
      if (Nt == 0 && (ULONG)Inner == (ULONG)RKGPU_ST_EACCES) {
        LineInfo(KMP_M(3), "step=walk round=%d esc_status=%s note=%s (not judged)", Round, Nts(Inner), Why);
      } else {
        LineFail(KMP_M(3), "step=walk ctx=%s round=%d va=0x%llX nt=%s esc_status=%s note=0xE02 round trip failed: %s", Ctx, Round,
                 (unsigned long long)K[I].Va, Ntx(Nt), Nts(Inner), Why);
      }
      return;
    }
    PrintWalk(Ctx, Round, K[I].Va, &W, KMP_WALK_MAPPED, WantUnc, (long long)g_ao.DrvProt);
    if (!HaveResv && W.resv_size != 0) {
      HaveResv = 1;
      ResvStart = W.resv_start;
    }
    // 起点之外，逐叶表的最低页（ctx=alloc<i>.leaf<k>，k 从 1 起 = 分配跨到的第 2 张叶表）与末页
    //（ctx=alloc<i>.last）。判据与起点相同（PrintWalk 的 R1 (b) / M11）；往返失败/未提权与起点同法：本轮不再走
    Pn = AllocWalkPoints(K[I].Va, K[I].Bytes, Pts, KMP_WALK_MAX_EXTRA);
    Leafs = (int)((K[I].Va + K[I].Bytes - 1) / KMP_LEAF_SPAN - K[I].Va / KMP_LEAF_SPAN);
    for (P = 0; P < Pn && P < KMP_WALK_MAX_EXTRA; P++) {
      snprintf(Ctx, sizeof(Ctx), P < Leafs ? "alloc%d.leaf%d" : "alloc%d.last", I, P + 1);
      if (!WalkVa(hAdapter, hDevice, Pts[P], &W, &Nt, &Inner, &Why)) {
        if (Nt == 0 && (ULONG)Inner == (ULONG)RKGPU_ST_EACCES) {
          LineInfo(KMP_M(3), "step=walk round=%d esc_status=%s note=%s (not judged)", Round, Nts(Inner), Why);
        } else {
          LineFail(KMP_M(3), "step=walk ctx=%s round=%d va=0x%llX nt=%s esc_status=%s note=0xE02 round trip failed: %s", Ctx, Round,
                   (unsigned long long)Pts[P], Ntx(Nt), Nts(Inner), Why);
        }
        return;
      }
      PrintWalk(Ctx, Round, Pts[P], &W, KMP_WALK_MAPPED, WantUnc, (long long)g_ao.DrvProt);
      if (!HaveResv && W.resv_size != 0) {
        HaveResv = 1;
        ResvStart = W.resv_start;
      }
    }
  }
  if (!HaveResv) {
    LineInfo(KMP_M(4), "step=walk_resv round=%d note=the walk reported no KMD leaf-table reservation for this process (resv_size = 0)", Round);
    return;
  }
  if (!WalkVa(hAdapter, hDevice, ResvStart, &W, &Nt, &Inner, &Why)) {
    LineFail(KMP_M(4), "step=walk_resv round=%d va=0x%llX nt=%s esc_status=%s note=0xE02 round trip failed: %s", Round,
             (unsigned long long)ResvStart, Ntx(Nt), Nts(Inner), Why);
    return;
  }
  PrintWalkResv(Round, &W, g_ao.Va == KMP_VA_LOW);
}

typedef struct MON MON;   // M05Settle / AllocRound 用；struct MON 的定义在"0xE01 快照"段

// 0xE01 快照段的函数（定义在 AllocRound 之后）
static int MonSnap (MON *Mon, rkgpu_diag_counters *Out);

// M05 段的"等它回的分页 fence"。D3DKMTEvict / D3DKMTFreeGpuVirtualAddress 都不回分页 fence（SDK d3dkmthk.h：
// D3DKMT_EVICT 只有 NumBytesToTrim 输出），驱逐的页表改写（含页表驱逐的 NotifyEviction UPDATE）何时过分页引擎无从同步，
// 只能轮询 0xE01：records == executed（分页引擎队列已空）且本段关心的计数（records/executed/evict_notify/resv_unlink/
// resv_rewrite）相邻两次读不变，连续稳定 2 次收工，上限 KMP_SETTLE_MS。读失败不记 FAIL（等计数不该把轮打出 FAIL）：
// 每次失败重试到上限；到上限都没有一次成功读才返回 0（调用方把 M05 降级为 INFO）。Out = 最后一次成功读。
static int
M05Settle (MON *Mon, int Round, const char *Stage, rkgpu_diag_counters *Out);

// 一轮。返回 1 = 本轮无 FAIL；0 = 有 FAIL（已收尾）；-1 = 分页 fence 超时（没收尾，调用方结束进程）
static int
AllocRound (int Round, LUID Luid, int *MappedAny, int *MappedBig, MON *Mon)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CREATEDEVICE        Cd;
  D3DKMT_CREATEPAGINGQUEUE   Pq;
  KALLOC                     K[KMP_MAX_SIZES];
  D3DKMT_HANDLE              hAdapter, hDevice = 0, hQueue = 0, hSync = 0, List[KMP_MAX_SIZES];
  D3DKMT_HANDLE             *PrH = NULL;             // -Pressure 的压力分配句柄（64 MiB × NPr；malloc）
  volatile UINT64           *FenceCpu = NULL;
  UINT64                     MaxFence = 0;
  NTSTATUS                   Nt;
  rkgpu_diag_counters        S0, S1, S2;             // M05 段的三点快照（Evict 前 / Free+落定后 / 重 Map+再驻留+落定后）
  char                       Fl[64], Pr[64];
  int                        I, N = 0, Ok = 1, W;
  int                        NPr = 0;                // 压力分配实际驻留的块数
  int                        AnyLow = 0;             // 本轮有映射落在 [0, 1 GiB)（M05 的前提）
  int                        M05Ok = 0;              // M05 的三点快照都读到（0 = 降级：只做机制、不判计数）

  memset(K, 0, sizeof(K));
  memset(&S0, 0, sizeof(S0));   // C4701——M05 快照在声明处就置好（条件块里的 memset 挡不住 /W4 的流分析）
  memset(&S1, 0, sizeof(S1));
  memset(&S2, 0, sizeof(S2));
  TokenStr(g_ao.PrivFlags, FlagNames, FlagBits, 3, Fl, sizeof(Fl));
  TokenStr(g_ao.DrvProt, ProtNames, ProtBits, 3, Pr, sizeof(Pr));
  memset(&O, 0, sizeof(O));
  O.AdapterLuid = Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Nt != 0) {
    LineFail(KMP_M(0), "step=open_adapter round=%d luid=%s nt=%s", Round, LuidStr(Luid), Ktx(Nt));
    return 0;
  }
  hAdapter = O.hAdapter;
  LinePass(KMP_M(0), "step=open_adapter round=%d luid=%s nt=%s", Round, LuidStr(Luid), Ktx(Nt));

  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0) {
    LineFail(KMP_M(0), "step=create_device round=%d nt=%s", Round, Ktx(Nt));
    Ok = 0;
    goto Close;
  }
  hDevice = Cd.hDevice;
  LinePass(KMP_M(0), "step=create_device round=%d nt=%s", Round, Ktx(Nt));

  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0) {
    LineFail(KMP_M(0), "step=create_paging_queue round=%d nt=%s", Round, Ktx(Nt));
    Ok = 0;
    goto Close;
  }
  hQueue = Pq.hPagingQueue;
  hSync = Pq.hSyncObject;
  FenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;
  LinePass(KMP_M(0), "step=create_paging_queue round=%d nt=%s hqueue=0x%X hsync=0x%X cpu_fence=%llu", Round, Ktx(Nt), hQueue,
           hSync, FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull);

  // 分配（M9：段号与填值看 KMD 的 'I' 日志，18 §1.1；尺寸经 RKG_ALLOC_PRIV2.Size 传，见 AllocPrivFill）
  for (I = 0; I < g_ao.NSizes; I++) {
    D3DKMT_CREATEALLOCATION Ca;
    D3DDDI_ALLOCATIONINFO2  Ai;

    K[I].Req = g_ao.Sizes[I];
    K[I].Bytes = (K[I].Req + 0xFFFull) & ~0xFFFull;
    AllocPrivFill(&K[I].Priv, I, K[I].Req);
    memset(&Ai, 0, sizeof(Ai));
    Ai.pPrivateDriverData = &K[I].Priv;
    Ai.PrivateDriverDataSize = (UINT)sizeof(K[I].Priv);
    memset(&Ca, 0, sizeof(Ca));
    Ca.hDevice = hDevice;
    Ca.NumAllocations = 1;
    Ca.pAllocationInfo2 = &Ai;
    Nt = D3DKMTCreateAllocation2(&Ca);
    if (Nt != 0 || Ai.hAllocation == 0) {
      LineFail(KMP_M(9), "step=create_allocation round=%d alloc=%d size=%llu version=%u priv_size=%u priv_flags=0x%04X(%s) nt=%s "
               "halloc=0x%X note=CreateAllocation2 refused (a foreign KMD on a PC is expected to refuse RKG_ALLOC_PRIV2)", Round, I,
               K[I].Req, K[I].Priv.Base.Version, (unsigned)sizeof(K[I].Priv), K[I].Priv.Base.Flags, Fl, Ktx(Nt), Ai.hAllocation);
      g_allocRefused++;
      Ok = 0;
      goto Teardown;
    }
    K[I].hAlloc = Ai.hAllocation;
    N++;
    LinePass(KMP_M(9), "step=create_allocation round=%d alloc=%d size=%llu version=%u priv_size=%u priv_flags=0x%04X(%s) nt=%s "
             "halloc=0x%X gpu_va_out=0x%llX", Round, I, K[I].Req, K[I].Priv.Base.Version, (unsigned)sizeof(K[I].Priv),
             K[I].Priv.Base.Flags, Fl, Ktx(Nt), K[I].hAlloc, (unsigned long long)Ai.GpuVirtualAddress);
  }

  // VA（M4 的落点）+ 映射（M1：分页引擎的触发点；M3/M11 的走表另由走表步骤完成）
  for (I = 0; I < N; I++) {
    D3DDDI_MAPGPUVIRTUALADDRESS M;
    D3DGPU_VIRTUAL_ADDRESS      Base = 0;

    if (g_ao.Va != KMP_VA_DEFAULT) {
      const char *Via = "";
      UINT64      Lo = (g_ao.Va == KMP_VA_LOW) ? 0ull : KMP_VA_1G;
      UINT64      Hi = (g_ao.Va == KMP_VA_LOW) ? KMP_VA_1G : KMP_VA_HIGH_END;

      Nt = ReserveVa(hAdapter, hQueue, K[I].Bytes, Lo, Hi, &K[I].ResvVa, &Via);
      if (!KtOk(Nt) || K[I].ResvVa == 0) {
        LineFail(KMP_M(4), "step=reserve_va round=%d alloc=%d va_mode=%s window=[0x%llX,0x%llX) size=%llu via=%s nt=%s va=0x%llX",
                 Round, I, VaNames[g_ao.Va], (unsigned long long)Lo, (unsigned long long)Hi, K[I].Bytes, Via, Ktx(Nt),
                 (unsigned long long)K[I].ResvVa);
        Ok = 0;
        goto Teardown;
      }
      K[I].Resv = 1;
      Base = K[I].ResvVa;
      if (K[I].ResvVa < Lo || (Hi != 0 && K[I].ResvVa + K[I].Bytes > Hi)) {   // Hi = 0：不设上限
        LineFail(KMP_M(4), "step=reserve_va round=%d alloc=%d va_mode=%s window=[0x%llX,0x%llX) va=0x%llX size=%llu via=%s "
                 "nt=%s note=VidMm returned a range outside the requested window", Round, I, VaNames[g_ao.Va],
                 (unsigned long long)Lo, (unsigned long long)Hi, (unsigned long long)K[I].ResvVa, K[I].Bytes, Via, Ktx(Nt));
        Ok = 0;
      } else {
        LinePass(KMP_M(4), "step=reserve_va round=%d alloc=%d va_mode=%s window=[0x%llX,0x%llX) va=0x%llX size=%llu via=%s nt=%s",
                 Round, I, VaNames[g_ao.Va], (unsigned long long)Lo, (unsigned long long)Hi, (unsigned long long)K[I].ResvVa,
                 K[I].Bytes, Via, Ktx(Nt));
      }
    }
    memset(&M, 0, sizeof(M));
    M.hPagingQueue = hQueue;
    M.BaseAddress = Base;
    M.hAllocation = K[I].hAlloc;
    M.OffsetInPages = 0;
    M.SizeInPages = K[I].Bytes / 4096ull;
    // 通用保护位与 RKG_PROT_* 同向【推断：VidMm 把 Write/Execute 译成 DXGK_PTE.ReadOnly/NoExecute，见驱动的 RkgLpaeAttr】。
    // 由 -Protection（-Prot 合并，见 ALLOC_PROT_* 的口径注释）填，缺省 = write,execute = 0x3
    M.Protection.Write = ALLOC_PROT_WRITE();
    M.Protection.Execute = ALLOC_PROT_EXEC();
    M.DriverProtection = g_ao.DrvProt;
    Nt = D3DKMTMapGpuVirtualAddress(&M);
    if (!KtOk(Nt) || M.VirtualAddress == 0) {
      LineFail(KMP_M(1), "step=map_gpu_va round=%d alloc=%d base=0x%llX pages=%llu protection=0x%llX drvprot=0x%llX(%s) nt=%s",
               Round, I, (unsigned long long)Base, (unsigned long long)M.SizeInPages, (unsigned long long)M.Protection.Value,
               (unsigned long long)M.DriverProtection, Pr, Ktx(Nt));
      Ok = 0;
      goto Teardown;
    }
    K[I].Mapped = 1;
    K[I].Va = M.VirtualAddress;
    if (M.PagingFenceValue > MaxFence) {
      MaxFence = M.PagingFenceValue;
    }
    *MappedAny = 1;
    LinePass(KMP_M(1), "step=map_gpu_va round=%d alloc=%d va=0x%llX end=0x%llX gib=%llu pages=%llu protection=0x%llX "
             "drvprot=0x%llX(%s) fence=%llu nt=%s", Round, I, (unsigned long long)K[I].Va,
             (unsigned long long)(K[I].Va + K[I].Bytes), (unsigned long long)(K[I].Va >> 30),
             (unsigned long long)M.SizeInPages, (unsigned long long)M.Protection.Value, (unsigned long long)M.DriverProtection,
             Pr, (unsigned long long)M.PagingFenceValue, Ktx(Nt));
    if (K[I].Bytes >= KMP_M6_BYTES) {
      *MappedBig = 1;
      LineInfo(KMP_M(6), "step=map_big round=%d alloc=%d bytes=%llu leaf_tables=%llu note=M6: judged by insufficient / records / "
               "executed deltas and the continuation offsets of 'pg upd#' in the KMD log", Round, I, K[I].Bytes,
               (unsigned long long)((K[I].Bytes + KMP_LEAF_SPAN - 1) / KMP_LEAF_SPAN));
    }
  }

  // 驻留 + 分页 fence（M2）
  for (I = 0; I < N; I++) {
    List[I] = K[I].hAlloc;
  }
  {
    D3DDDI_MAKERESIDENT Mr;

    memset(&Mr, 0, sizeof(Mr));
    Mr.hPagingQueue = hQueue;
    Mr.NumAllocations = (UINT)N;
    Mr.AllocationList = List;
    Nt = D3DKMTMakeResident(&Mr);
    if (!KtOk(Nt)) {
      LineFail(KMP_M(2), "step=make_resident round=%d n=%d nt=%s num_out=%u bytes_to_trim=%llu", Round, N, Ktx(Nt),
               Mr.NumAllocations, (unsigned long long)Mr.NumBytesToTrim);
      Ok = 0;
      goto Teardown;
    }
    LinePass(KMP_M(2), "step=make_resident round=%d n=%d nt=%s num_out=%u fence=%llu", Round, N, Ktx(Nt), Mr.NumAllocations,
             (unsigned long long)Mr.PagingFenceValue);
    if (Mr.PagingFenceValue > MaxFence) {
      MaxFence = Mr.PagingFenceValue;
    }
  }
  W = WaitPagingFence("make_resident", Round, hDevice, hSync, FenceCpu, MaxFence);
  if (W < 0) {
    return -1;
  }
  if (W == 0) {
    Ok = 0;
    goto Teardown;
  }

  // 走表（M3/M4/M11）：映射与驻留 fence 都完成之后，每个分配的首页 + 内核预留区起点
  AllocWalks(Round, hAdapter, hDevice, K, N);

  // Lock2（M10）
  for (I = 0; I < N; I++) {
    if (g_ao.PrivFlags & RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE) {
      LineInfo(KMP_M(10), "step=lock2 round=%d alloc=%d skipped=nocpu note=RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE -> CpuVisible = 0", Round,
               I);
      continue;
    }
    if (!LockCheck(Round, I, hDevice, &K[I])) {
      Ok = 0;
      goto Teardown;
    }
  }

  if (g_ao.KeepMs > 0) {
    LineInfo(KMP_M(0), "step=keep round=%d ms=%lu note=allocations mapped and resident: grab the KMD log / counters now", Round,
             (unsigned long)g_ao.KeepMs);
    KeepSignal();
    Sleep(g_ao.KeepMs);
  }

  // -Pressure（M05 的前置）：Evict 之前先加内存压力——64 MiB 一块地 CreateAllocation2 + MakeResident，累计到
  // -Pressure <MiB>（向上取整块数）；任一失败/被拒就停（记 INFO 不算 FAIL：压力是"尽量"，不是判据）。fence 收起来一次等。
  if (g_ao.PressureMb > 0) {
    unsigned long long PrFence = 0;
    int                Want = (int)((((unsigned long long)g_ao.PressureMb << 20) + KMP_PRESSURE_BLOCK_BYTES - 1) /
                                    KMP_PRESSURE_BLOCK_BYTES);
    int                K9;

    PrH = (D3DKMT_HANDLE *)malloc((SIZE_T)Want * sizeof(D3DKMT_HANDLE));
    if (PrH == NULL) {
      LineInfo(KMP_M(5), "step=pressure round=%d plan_mb=%lu note=out of memory for the handle array: no pressure applied", Round,
               g_ao.PressureMb);
    } else {
      LineInfo(KMP_M(5), "step=pressure round=%d plan_mb=%lu block_bytes=%llu blocks=%d note=memory pressure for M05: 64 MiB "
               "blocks created + made resident before the evict segment, destroyed at teardown", Round, g_ao.PressureMb,
               (unsigned long long)KMP_PRESSURE_BLOCK_BYTES, Want);
      for (K9 = 0; K9 < Want; K9++) {
        D3DKMT_CREATEALLOCATION Ca;
        D3DDDI_ALLOCATIONINFO2  Ai;
        RKG_ALLOC_PRIV2         P;
        D3DDDI_MAKERESIDENT     Mr;
        D3DKMT_HANDLE           One;

        AllocPrivFill(&P, 0x100 + K9, KMP_PRESSURE_BLOCK_BYTES);   // Label 序号 256+k：与主分配的 0..NSizes-1 区分开
        memset(&Ai, 0, sizeof(Ai));
        Ai.pPrivateDriverData = &P;
        Ai.PrivateDriverDataSize = (UINT)sizeof(P);
        memset(&Ca, 0, sizeof(Ca));
        Ca.hDevice = hDevice;
        Ca.NumAllocations = 1;
        Ca.pAllocationInfo2 = &Ai;
        Nt = D3DKMTCreateAllocation2(&Ca);
        if (Nt != 0 || Ai.hAllocation == 0) {
          LineInfo(KMP_M(5), "step=pressure_stop round=%d block=%d of=%d nt=%s note=pressure allocation refused; going on with "
                   "the %d block(s) already resident", Round, K9, Want, Ktx(Nt), NPr);
          break;
        }
        PrH[NPr++] = Ai.hAllocation;
        One = Ai.hAllocation;
        memset(&Mr, 0, sizeof(Mr));
        Mr.hPagingQueue = hQueue;
        Mr.NumAllocations = 1;
        Mr.AllocationList = &One;
        Nt = D3DKMTMakeResident(&Mr);
        if (!KtOk(Nt)) {
          LineInfo(KMP_M(5), "step=pressure_stop round=%d block=%d of=%d nt=%s num_out=%u bytes_to_trim=%llu note=MakeResident "
                   "refused; going on with the %d block(s) already resident", Round, K9, Want, Ktx(Nt), Mr.NumAllocations,
                   (unsigned long long)Mr.NumBytesToTrim, NPr - 1);
          break;
        }
        if (Mr.PagingFenceValue > PrFence) {
          PrFence = Mr.PagingFenceValue;
        }
      }
      if (NPr > 0) {
        LineInfo(KMP_M(5), "step=pressure_done round=%d resident_blocks=%d resident_bytes=%llu", Round, NPr,
                 (unsigned long long)NPr * KMP_PRESSURE_BLOCK_BYTES);
      }
      if (PrFence != 0) {
        W = WaitPagingFence("pressure", Round, hDevice, hSync, FenceCpu, PrFence);
        if (W < 0) {
          return -1;
        }
        if (W == 0) {
          Ok = 0;
          goto Teardown;
        }
      }
    }
  }

  // M05 段的起点快照 S0（Evict 之前；AnyLow = 本轮有没有映射落在装预留项的第 0 张 level-1 表的覆盖里）
  if (g_ao.Evict) {
    for (I = 0; I < N; I++) {
      if (K[I].Mapped && K[I].Va < KMP_VA_1G) {
        AnyLow = 1;
      }
    }
    M05Ok = (Mon != NULL);
    if (M05Ok && !MonSnap(Mon, &S0)) {
      M05Ok = 0;                                 // MonSnap 已记 M01 FAIL；M05 降级：照走机制、不判计数
    }
  }

  // 驱逐（M5）与再驻留（每次重新驻留都要改写预留项）
  {
    D3DKMT_EVICT Ev;

    memset(&Ev, 0, sizeof(Ev));
    Ev.hDevice = hDevice;
    Ev.NumAllocations = (UINT)N;
    Ev.AllocationList = List;
    Nt = D3DKMTEvict(&Ev);
    if (Nt != 0) {
      LineFail(KMP_M(5), "step=evict round=%d n=%d nt=%s", Round, N, Ktx(Nt));
      Ok = 0;
      goto Teardown;
    }
    LinePass(KMP_M(5), "step=evict round=%d n=%d nt=%s bytes_to_trim=%llu note=the reservation evict hook needs page-table eviction; evicting allocations "
             "alone may not trigger it (see evict_notify)", Round, N, Ktx(Nt), (unsigned long long)Ev.NumBytesToTrim);
  }

  // -Evict 的 M05 段：Evict（上面的 step=evict）之后——落定 → Free 全部映射（[0, 1 GiB) 里不再有用户 PTE，装预留项的
  // level-1 表变空、才可被 VidMm 驱逐）→ 再落定读 0xE01（S1）→ 重 Map（下面接原"再驻留"，重驻留后读 S2 判定）。
  if (g_ao.Evict) {
    if (M05Ok && !M05Settle(Mon, Round, "evict", &S1)) {   // 只要落定；读数被下一步覆盖
      M05Ok = 0;
    }
    for (I = 0; I < N; I++) {
      D3DKMT_FREEGPUVIRTUALADDRESS F;

      if (!K[I].Mapped) {
        continue;
      }
      memset(&F, 0, sizeof(F));
      F.hAdapter = hAdapter;
      F.BaseAddress = K[I].Va;
      F.Size = K[I].Bytes;
      Nt = D3DKMTFreeGpuVirtualAddress(&F);
      if (Nt != 0) {
        LineFail(KMP_M(5), "step=m05_free_va round=%d alloc=%d va=0x%llX size=%llu nt=%s", Round, I,
                 (unsigned long long)K[I].Va, K[I].Bytes, Ktx(Nt));
        Ok = 0;
        goto Teardown;
      }
      LinePass(KMP_M(5), "step=m05_free_va round=%d alloc=%d va=0x%llX size=%llu nt=%s note=no user PTE left in this range: "
               "the level-1 table may now be evictable", Round, I, (unsigned long long)K[I].Va, K[I].Bytes, Ktx(Nt));
      K[I].Mapped = 0;
      if (K[I].Resv && K[I].Va == K[I].ResvVa) {   // 预留区与映射同址同长：一次 Free 全放（与 Teardown 同口径），重 Map 前要重 Reserve
        K[I].Resv = 0;
      }
    }
    if (M05Ok && !M05Settle(Mon, Round, "free", &S1)) {
      M05Ok = 0;
    }
    // 重 Map（-Va low/high：预留区已随 Free 一起放的先重新 Reserve；预留区没放掉的（Va != ResvVa，不该发生）直接复用 ResvVa）
    for (I = 0; I < N; I++) {
      D3DDDI_MAPGPUVIRTUALADDRESS M;
      D3DGPU_VIRTUAL_ADDRESS      Base = 0;

      if (g_ao.Va != KMP_VA_DEFAULT && !K[I].Resv) {
        const char *Via = "";
        UINT64      Lo = (g_ao.Va == KMP_VA_LOW) ? 0ull : KMP_VA_1G;
        UINT64      Hi = (g_ao.Va == KMP_VA_LOW) ? KMP_VA_1G : KMP_VA_HIGH_END;

        Nt = ReserveVa(hAdapter, hQueue, K[I].Bytes, Lo, Hi, &K[I].ResvVa, &Via);
        if (!KtOk(Nt) || K[I].ResvVa == 0) {
          LineFail(KMP_M(5), "step=m05_reserve_va round=%d alloc=%d va_mode=%s window=[0x%llX,0x%llX) size=%llu via=%s nt=%s",
                   Round, I, VaNames[g_ao.Va], (unsigned long long)Lo, (unsigned long long)Hi, K[I].Bytes, Via, Ktx(Nt));
          Ok = 0;
          goto Teardown;
        }
        K[I].Resv = 1;
        LinePass(KMP_M(5), "step=m05_reserve_va round=%d alloc=%d va_mode=%s va=0x%llX size=%llu via=%s nt=%s", Round, I,
                 VaNames[g_ao.Va], (unsigned long long)K[I].ResvVa, K[I].Bytes, Via, Ktx(Nt));
      }
      if (K[I].Resv) {
        Base = K[I].ResvVa;
      }
      memset(&M, 0, sizeof(M));
      M.hPagingQueue = hQueue;
      M.BaseAddress = Base;
      M.hAllocation = K[I].hAlloc;
      M.OffsetInPages = 0;
      M.SizeInPages = K[I].Bytes / 4096ull;
      M.Protection.Write = ALLOC_PROT_WRITE();      // 与主路 map_gpu_va 同口径
      M.Protection.Execute = ALLOC_PROT_EXEC();
      M.DriverProtection = g_ao.DrvProt;
      Nt = D3DKMTMapGpuVirtualAddress(&M);
      if (!KtOk(Nt) || M.VirtualAddress == 0) {
        LineFail(KMP_M(5), "step=m05_remap round=%d alloc=%d base=0x%llX pages=%llu drvprot=0x%llX nt=%s", Round, I,
                 (unsigned long long)Base, (unsigned long long)M.SizeInPages, (unsigned long long)g_ao.DrvProt, Ktx(Nt));
        Ok = 0;
        goto Teardown;
      }
      K[I].Mapped = 1;
      K[I].Va = M.VirtualAddress;
      if (M.PagingFenceValue > MaxFence) {
        MaxFence = M.PagingFenceValue;
      }
      LinePass(KMP_M(5), "step=m05_remap round=%d alloc=%d va=0x%llX gib=%llu pages=%llu fence=%llu nt=%s", Round, I,
               (unsigned long long)K[I].Va, (unsigned long long)(K[I].Va >> 30), (unsigned long long)M.SizeInPages,
               (unsigned long long)M.PagingFenceValue, Ktx(Nt));
    }
  }
  {
    D3DDDI_MAKERESIDENT Mr;

    memset(&Mr, 0, sizeof(Mr));
    Mr.hPagingQueue = hQueue;
    Mr.NumAllocations = (UINT)N;
    Mr.AllocationList = List;
    Nt = D3DKMTMakeResident(&Mr);
    if (!KtOk(Nt)) {
      LineFail(KMP_M(5), "step=make_resident_again round=%d n=%d nt=%s num_out=%u", Round, N, Ktx(Nt), Mr.NumAllocations);
      Ok = 0;
      goto Teardown;
    }
    LinePass(KMP_M(5), "step=make_resident_again round=%d n=%d nt=%s num_out=%u fence=%llu", Round, N, Ktx(Nt), Mr.NumAllocations,
             (unsigned long long)Mr.PagingFenceValue);
    W = WaitPagingFence("make_resident_again", Round, hDevice, hSync, FenceCpu, Mr.PagingFenceValue);
    if (W < 0) {
      return -1;
    }
    if (W == 0) {
      Ok = 0;
    }
  }

  // -Evict 的 M05 判定：S2 = 重 Map + 再驻留 + 落定之后。evict_notify / resv_unlink / resv_rewrite 各一行 INFO
  //（总量 S0→S2 + 分段：evict 段 = S0→S1、rehome 段 = S1→S2），判定一行。判据：d_evict_notify ≥ 1 且
  // d_resv_unlink ≥ 1 → PASS；都 0 → INFO（VidMm 没驱逐上级表，不判 FAIL）；unlink ≥ 1 而 rehome 段 resv_rewrite 没 +1 →
  // FAIL（重链接没发生）；notify ≥ 1 而 unlink = 0 → WARN（有驱逐通知但不含装预留项的上级表，页表驱逐的钩子没打到）。
  if (g_ao.Evict) {
    if (M05Ok && !M05Settle(Mon, Round, "rehome", &S2)) {
      M05Ok = 0;
    }
    if (M05Ok) {
      uint32_t dNe = S1.paging.evict_notify - S0.paging.evict_notify, dNr = S2.paging.evict_notify - S1.paging.evict_notify;
      uint32_t dUe = S1.paging_ext.resv_unlink - S0.paging_ext.resv_unlink, dUr = S2.paging_ext.resv_unlink - S1.paging_ext.resv_unlink;
      uint32_t dWe = S1.paging_ext.resv_rewrite - S0.paging_ext.resv_rewrite, dWr = S2.paging_ext.resv_rewrite - S1.paging_ext.resv_rewrite;
      uint32_t dN = dNe + dNr, dU = dUe + dUr, dW = dWe + dWr;

      LineInfo(KMP_M(5), "step=m05_evict_notify round=%d d_evict_notify=%u evict_phase=%u rehome_phase=%u note=M05 (reservation evict hook): all "
               "NotifyEviction UPDATE_PAGE_TABLE ops", Round, dN, dNe, dNr);
      LineInfo(KMP_M(5), "step=m05_resv_unlink round=%d d_resv_unlink=%u evict_phase=%u rehome_phase=%u note=NotifyEviction ops "
               "covering the upper table that holds the KMD leaf-table reservation (linked bits cleared; KMD 'W' log 'pg resv evict:')",
               Round, dU, dUe, dUr);
      LineInfo(KMP_M(5), "step=m05_resv_rewrite round=%d d_resv_rewrite=%u evict_phase=%u rehome_phase=%u note=reservation rewrites; "
               "rehome_phase >= 1 = the reservation was re-linked after re-residency", Round, dW, dWe, dWr);
      if (!AnyLow) {
        LineInfo(KMP_M(5), "step=resv_evict round=%d verdict=skip va_mode=%s note=no user mapping below 1 GiB this round: the level-1 "
                 "table holding the reservation was not involved; M05 not judged", Round, VaNames[g_ao.Va]);
      } else if (dN == 0 && dU == 0) {
        LineInfo(KMP_M(5), "step=resv_evict round=%d verdict=not_triggered d_evict_notify=0 d_resv_unlink=0 note=VidMm did not evict "
                 "the upper page table (Evict + Free is not enough to trigger it; try -Pressure <MiB>)", Round);
      } else if (dU >= 1) {
        if (dWr >= 1) {
          LinePass(KMP_M(5), "step=resv_evict round=%d verdict=PASS d_evict_notify=%u d_resv_unlink=%u d_resv_rewrite_rehome=%u "
                   "note=page table holding the KMD leaf-table reservation was evicted (linked bits cleared) and re-linked on re-residency",
                   Round, dN, dU, dWr);
        } else {
          LineFail(KMP_M(5), "step=resv_evict round=%d d_evict_notify=%u d_resv_unlink=%u d_resv_rewrite_rehome=0 note=unlink happened "
                   "but resv_rewrite did not grow after re-residency: the reservation re-link did not happen", Round, dN, dU);
          Ok = 0;
        }
      } else {
        LineWarn(KMP_M(5), "step=resv_evict round=%d verdict=partial d_evict_notify=%u d_resv_unlink=0 note=evictions notified but "
                 "none covered the reservation's upper table(s): the reservation evict hook was not hit; check the 'W' log levels / "
                 "use -Pressure", Round, dN);
      }
    } else {
      LineInfo(KMP_M(5), "step=resv_evict round=%d verdict=skip note=no 0xE01 snapshots (%s): counters not judged; the KMD 'W' log "
               "'pg resv evict:' is the evidence", Round, Mon == NULL ? "no snapshot device (child or foreign adapter)" :
               "a snapshot read failed");
    }
  }

Teardown:
  // -Pressure 的压力分配收尾（没映射过，直接 Destroy；在 M05 段之后释放 = 整个 M05 窗口里压力都在）
  if (NPr > 0) {
    int PrOk = 0;

    for (I = NPr - 1; I >= 0; I--) {
      D3DKMT_DESTROYALLOCATION2 Da;

      memset(&Da, 0, sizeof(Da));
      Da.hDevice = hDevice;
      Da.phAllocationList = &PrH[I];
      Da.AllocationCount = 1;
      Nt = D3DKMTDestroyAllocation2(&Da);
      if (Nt != 0) {
        LineFail(KMP_M(12), "step=pressure_destroy round=%d idx=%d halloc=0x%X nt=%s", Round, I, PrH[I], Ktx(Nt));
        Ok = 0;
      } else {
        PrOk++;
      }
    }
    LineInfo(KMP_M(5), "step=pressure_release round=%d destroyed=%d of=%d", Round, PrOk, NPr);
  }
  free(PrH);
  // 收尾（M12）：逆序 FreeGpuVirtualAddress（预留区连同其中的映射一起放）→ DestroyAllocation2 → 分页队列
  for (I = N - 1; I >= 0; I--) {
    D3DKMT_FREEGPUVIRTUALADDRESS F;

    if (!K[I].Resv && !K[I].Mapped) {
      continue;
    }
    memset(&F, 0, sizeof(F));
    F.hAdapter = hAdapter;
    F.BaseAddress = K[I].Resv ? K[I].ResvVa : K[I].Va;
    F.Size = K[I].Bytes;
    Nt = D3DKMTFreeGpuVirtualAddress(&F);
    if (Nt != 0) {
      LineFail(KMP_M(12), "step=free_gpu_va round=%d alloc=%d va=0x%llX size=%llu nt=%s", Round, I,
               (unsigned long long)F.BaseAddress, (unsigned long long)F.Size, Ktx(Nt));
      Ok = 0;
    } else {
      LinePass(KMP_M(12), "step=free_gpu_va round=%d alloc=%d va=0x%llX size=%llu nt=%s", Round, I,
               (unsigned long long)F.BaseAddress, (unsigned long long)F.Size, Ktx(Nt));
    }
  }
  for (I = N - 1; I >= 0; I--) {
    D3DKMT_DESTROYALLOCATION2 Da;

    memset(&Da, 0, sizeof(Da));
    Da.hDevice = hDevice;
    Da.phAllocationList = &K[I].hAlloc;
    Da.AllocationCount = 1;
    Nt = D3DKMTDestroyAllocation2(&Da);
    if (Nt != 0) {
      LineFail(KMP_M(12), "step=destroy_allocation round=%d alloc=%d halloc=0x%X nt=%s", Round, I, K[I].hAlloc, Ktx(Nt));
      Ok = 0;
    } else {
      LinePass(KMP_M(12), "step=destroy_allocation round=%d alloc=%d halloc=0x%X nt=%s", Round, I, K[I].hAlloc, Ktx(Nt));
    }
  }
  if (hQueue != 0) {
    D3DDDI_DESTROYPAGINGQUEUE Dq;

    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = hQueue;
    Nt = D3DKMTDestroyPagingQueue(&Dq);
    if (Nt != 0) {
      LineFail(KMP_M(12), "step=destroy_paging_queue round=%d nt=%s", Round, Ktx(Nt));
      Ok = 0;
    } else {
      LinePass(KMP_M(12), "step=destroy_paging_queue round=%d nt=%s", Round, Ktx(Nt));
    }
  }

Close:
  if (hDevice != 0) {
    D3DKMT_DESTROYDEVICE Dd;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    if (Nt != 0) {
      LineFail(KMP_M(12), "step=destroy_device round=%d nt=%s", Round, Ktx(Nt));
      Ok = 0;
    } else {
      LinePass(KMP_M(12), "step=destroy_device round=%d nt=%s", Round, Ktx(Nt));
    }
  }
  {
    D3DKMT_CLOSEADAPTER C;

    memset(&C, 0, sizeof(C));
    C.hAdapter = hAdapter;
    Nt = D3DKMTCloseAdapter(&C);
    if (Nt != 0) {
      LineFail(KMP_M(12), "step=close_adapter round=%d nt=%s", Round, Ktx(Nt));
      Ok = 0;
    } else {
      LinePass(KMP_M(12), "step=close_adapter round=%d nt=%s", Round, Ktx(Nt));
    }
  }
  return Ok;
}

// ---- 0xE01 快照（另一个设备，不随轮建毁）与差值 ----

struct MON {              // 前置 typedef 在 AllocRound 之前（M05Settle / AllocRound 的形参）
  D3DKMT_HANDLE hAdapter;
  D3DKMT_HANDLE hDevice;
  int           Ok;
};

static int
MonSnap (MON *Mon, rkgpu_diag_counters *Out)
{
  NTSTATUS    Nt;
  int32_t     Inner = 0;
  const char *Why;

  memset(Out, 0, sizeof(*Out));
  if (!ReadCounters(KMP_M(1), Mon->hAdapter, Mon->hDevice, Out, &Nt, &Inner, &Why)) {
    LineFail(KMP_M(1), "step=counters nt=%s esc_status=%s note=0xE01 round trip failed: %s", Ntx(Nt), Nts(Inner), Why);
    return 0;
  }
  return 1;
}

// M05Settle 的定义（前置声明与口径注释在 AllocRound 之前）
static int
M05Settle (MON *Mon, int Round, const char *Stage, rkgpu_diag_counters *Out)
{
  rkgpu_diag_counters Prev, Cur;
  NTSTATUS            Nt = 0;
  int32_t             Inner = 0;
  const char         *Why = "";
  ULONGLONG           T0 = GetTickCount64();
  DWORD               Ms;
  int                 Stable = 0, Reads = 0, Fails = 0, HavePrev = 0, HaveCur = 0;

  memset(&Prev, 0, sizeof(Prev));
  memset(&Cur, 0, sizeof(Cur));
  for (;;) {
    if (ReadCounters(KMP_M(5), Mon->hAdapter, Mon->hDevice, &Cur, &Nt, &Inner, &Why)) {
      Reads++;
      HaveCur = 1;
      if (HavePrev && Cur.paging.records == Cur.paging.executed && Cur.paging.records == Prev.paging.records &&
          Cur.paging.executed == Prev.paging.executed && Cur.paging.evict_notify == Prev.paging.evict_notify &&
          Cur.paging_ext.resv_unlink == Prev.paging_ext.resv_unlink &&
          Cur.paging_ext.resv_rewrite == Prev.paging_ext.resv_rewrite) {
        if (++Stable >= 2) {
          break;
        }
      } else {
        Stable = 0;
      }
      Prev = Cur;
      HavePrev = 1;
    } else {
      Fails++;
      HavePrev = 0;
      Stable = 0;
    }
    if ((DWORD)(GetTickCount64() - T0) >= KMP_SETTLE_MS) {
      break;
    }
    Sleep(KMP_SETTLE_STEP_MS);
  }
  Ms = (DWORD)(GetTickCount64() - T0);
  if (!HaveCur) {
    LineInfo(KMP_M(5), "step=m05_settle round=%d stage=%s ms=%lu reads=0 fails=%d note=no 0xE01 read succeeded (last nt=%s "
             "esc_status=%s: %s); M05 counters degraded to INFO", Round, Stage, (unsigned long)Ms, Fails, Ntx(Nt), Nts(Inner),
             Why);
    return 0;
  }
  LineInfo(KMP_M(5), "step=m05_settle round=%d stage=%s ms=%lu reads=%d fails=%d settled=%d records=%u executed=%u", Round, Stage,
           (unsigned long)Ms, Reads, Fails, Stable >= 2 ? 1 : 0, Cur.paging.records, Cur.paging.executed);
  *Out = Cur;
  return 1;
}

static uint32_t
DDdi (const rkgpu_diag_counters *B, const rkgpu_diag_counters *A, int Index)
{
  return A->ddi[Index] - B->ddi[Index];   // u32 计数，回绕按模算
}

// 两次快照之间的对象/进程/分页差值（ABI 3 的 alloc / paging_ext 块；ABI 5 的 process_alloc 块）
typedef struct OBJD {
  uint32_t Cr, De, Fr, Op, Cl, Rej, Bad;       // 适配器分配对象（alloc.created … bad_handle）
  uint32_t PCr, PDe, POp, PCl;                  // 调用进程的建 / 毁 / 打开 / 关闭（process_alloc）
  uint32_t LeafA, LeafF, LeafFail, KMap, KUnmap, KFail;
  uint32_t Pc, Pd;                              // 进程 created / destroyed
  uint32_t Rec, Exe;                            // 分页记录 生成 / 执行（R10）
  uint32_t DCa, DDa, DOa, DCl, DCd, DDd;        // DDI 调用次数
} OBJD;

static void
ObjDelta (const rkgpu_diag_counters *B, const rkgpu_diag_counters *A, OBJD *D)
{
  D->Cr = A->alloc.created - B->alloc.created;
  D->De = A->alloc.destroyed - B->alloc.destroyed;
  D->Fr = A->alloc.freed - B->alloc.freed;
  D->Op = A->alloc.opened - B->alloc.opened;
  D->Cl = A->alloc.closed - B->alloc.closed;
  D->Rej = A->alloc.rejected - B->alloc.rejected;
  D->Bad = A->alloc.bad_handle - B->alloc.bad_handle;
  D->PCr = A->process_alloc.created - B->process_alloc.created;
  D->PDe = A->process_alloc.destroyed - B->process_alloc.destroyed;
  D->POp = A->process_alloc.opened - B->process_alloc.opened;
  D->PCl = A->process_alloc.closed - B->process_alloc.closed;
  D->LeafA = A->paging_ext.leaf_alloc - B->paging_ext.leaf_alloc;
  D->LeafF = A->paging_ext.leaf_free - B->paging_ext.leaf_free;
  D->LeafFail = A->paging_ext.leaf_fail - B->paging_ext.leaf_fail;
  D->KMap = A->paging_ext.kobj_map - B->paging_ext.kobj_map;
  D->KUnmap = A->paging_ext.kobj_unmap - B->paging_ext.kobj_unmap;
  D->KFail = A->paging_ext.kobj_fail - B->paging_ext.kobj_fail;
  D->Pc = A->paging.process_created - B->paging.process_created;
  D->Pd = A->paging.process_destroyed - B->paging.process_destroyed;
  D->Rec = A->paging.records - B->paging.records;
  D->Exe = A->paging.executed - B->paging.executed;
  D->DCa = DDdi(B, A, RKGPU_DIAG_DDI_CREATEALLOCATION);
  D->DDa = DDdi(B, A, RKGPU_DIAG_DDI_DESTROYALLOCATION);
  D->DOa = DDdi(B, A, RKGPU_DIAG_DDI_OPENALLOCATION);
  D->DCl = DDdi(B, A, RKGPU_DIAG_DDI_CLOSEALLOCATION);
  D->DCd = DDdi(B, A, RKGPU_DIAG_DDI_CREATEDEVICE);
  D->DDd = DDdi(B, A, RKGPU_DIAG_DDI_DESTROYDEVICE);
}

// 普通 alloc 判本进程的四项；父进程的 process_alloc 看不到 -Procs 子进程，所以 WantProc 仍判适配器对象（含 freed）。
static int
ObjectsBalanced (const OBJD *D, int WantProc)
{
  if (!WantProc) {
    return D->PCr == D->PDe && D->POp == D->PCl;
  }
  return D->Cr == D->De && D->De == D->Fr && D->Op == D->Cl;
}

static int
OtherProcessActivity (const OBJD *D)
{
  return D->Cr != D->PCr || D->De != D->PDe || D->Op != D->POp || D->Cl != D->PCl;
}

static int
DdiCallsFail (const OBJD *D, int WantProc)
{
  return WantProc && (D->DDa > D->DCa || D->DCl > D->DOa);
}

// 落定条件复用同一对象判据；CreateDevice == DestroyDevice（单句柄 DDI），分页记录 records == executed。
// WantProc 另要进程 created == destroyed、叶表 leaf_alloc == leaf_free、内核对象 kobj_map == kobj_unmap。
static int
Balanced (const rkgpu_diag_counters *B, const rkgpu_diag_counters *A, int WantProc)
{
  OBJD D;

  ObjDelta(B, A, &D);
  if (!ObjectsBalanced(&D, WantProc) || D.DCd != D.DDd || D.Rec != D.Exe) {
    return 0;
  }
  if (WantProc && (D.Pc != D.Pd || D.LeafA != D.LeafF || D.KMap != D.KUnmap)) {
    return 0;
  }
  return 1;
}

// 收尾后的快照：没平衡就每 250 ms 再读，最多 KMP_SETTLE_MS（落定时间打出来）
static int
MonSnapSettled (MON *Mon, const rkgpu_diag_counters *B, rkgpu_diag_counters *A, int WantProc, DWORD *Waited)
{
  ULONGLONG T0 = GetTickCount64();

  for (;;) {
    if (!MonSnap(Mon, A)) {
      return 0;
    }
    *Waited = (DWORD)(GetTickCount64() - T0);
    if (Balanced(B, A, WantProc) || *Waited >= KMP_SETTLE_MS) {
      return 1;
    }
    Sleep(KMP_SETTLE_STEP_MS);
  }
}

// 非零的 op[] 差值 → "11:UPDATE_PAGE_TABLE=3,…"
static void
OpDeltaList (const rkgpu_diag_paging *Pb, const rkgpu_diag_paging *Pa, char *Buf, size_t Cap)
{
  uint32_t I;

  Buf[0] = '\0';
  for (I = 0; I < RKGPU_DIAG_PAGING_OPS; I++) {
    uint32_t D = Pa->op[I] - Pb->op[I];

    if (D != 0) {
      char One[64];

      snprintf(One, sizeof(One), "%s%u:%s=%u", Buf[0] ? "," : "", I, I < KMP_PG_NAMES ? PagingOpNames[I] : "?", D);
      strncat(Buf, One, Cap - strlen(Buf) - 1);
    }
  }
  if (Buf[0] == '\0') {
    snprintf(Buf, Cap, "none");
  }
}

// 全部差值（INFO；Tag = round=<n> / run / procs）
static void
PrintDeltaAll (const char *Tag, const rkgpu_diag_counters *B, const rkgpu_diag_counters *A)
{
  const rkgpu_diag_paging     *Pb = &B->paging, *Pa = &A->paging;
  const rkgpu_diag_paging_ext *Eb = &B->paging_ext, *Ea = &A->paging_ext;
  const rkgpu_diag_alloc      *Ab = &B->alloc, *Aa = &A->alloc;
  char                         Ops[1024];

  OpDeltaList(Pb, Pa, Ops, sizeof(Ops));
  LineInfo(KMP_M(0), "step=counters_delta_all %s ops=%s d_immediate=%u d_records=%u d_executed=%u d_insufficient=%u "
           "d_pte_written=%u d_bad=%u d_reserved_hits=%u d_evict_notify=%u d_process_created=%u d_process_destroyed=%u "
           "d_resv_ok=%u d_resv_fail=%u d_set_root=%u d_dc_clean=%u", Tag, Ops, Pa->immediate - Pb->immediate,
           Pa->records - Pb->records, Pa->executed - Pb->executed, Pa->insufficient - Pb->insufficient,
           Pa->pte_written - Pb->pte_written, Pa->bad - Pb->bad, Pa->reserved_hits - Pb->reserved_hits,
           Pa->evict_notify - Pb->evict_notify, Pa->process_created - Pb->process_created,
           Pa->process_destroyed - Pb->process_destroyed, Pa->resv_ok - Pb->resv_ok, Pa->resv_fail - Pb->resv_fail,
           Pa->set_root - Pb->set_root, Pa->dc_clean - Pb->dc_clean);
  LineInfo(KMP_M(0), "step=paging_ext_delta_all %s d_resv_rewrite=%u d_resv_unlink=%u d_resv_leaf_write=%u d_leaf_alloc=%u "
           "d_leaf_free=%u d_leaf_fail=%u d_excl_mismatch=%u d_halloc_ours=%u d_halloc_foreign=%u d_halloc_null=%u d_as_flush=%u "
           "d_as_flush_fail=%u d_root_as_update=%u d_proc_gone=%u d_kobj_map=%u d_kobj_unmap=%u d_kobj_fail=%u d_resv_relink_l2=%u", Tag,
           Ea->resv_rewrite - Eb->resv_rewrite, Ea->resv_unlink - Eb->resv_unlink, Ea->resv_leaf_write - Eb->resv_leaf_write,
           Ea->leaf_alloc - Eb->leaf_alloc, Ea->leaf_free - Eb->leaf_free, Ea->leaf_fail - Eb->leaf_fail,
           Ea->excl_mismatch - Eb->excl_mismatch, Ea->halloc_ours - Eb->halloc_ours, Ea->halloc_foreign - Eb->halloc_foreign,
           Ea->halloc_null - Eb->halloc_null, Ea->as_flush - Eb->as_flush, Ea->as_flush_fail - Eb->as_flush_fail,
           Ea->root_as_update - Eb->root_as_update, Ea->proc_gone - Eb->proc_gone, Ea->kobj_map - Eb->kobj_map,
           Ea->kobj_unmap - Eb->kobj_unmap, Ea->kobj_fail - Eb->kobj_fail, Ea->resv_relink_l2 - Eb->resv_relink_l2);   // 内核对象映射与预留项重链接计数
  LineInfo(KMP_M(0), "step=alloc_delta_all %s d_created=%u d_destroyed=%u d_freed=%u d_opened=%u d_closed=%u d_rejected=%u "
           "d_bad_handle=%u d_resident_on=%u d_resident_off=%u d_residency_foreign=%u d_null_submits=%u", Tag,
           Aa->created - Ab->created, Aa->destroyed - Ab->destroyed, Aa->freed - Ab->freed, Aa->opened - Ab->opened,
           Aa->closed - Ab->closed, Aa->rejected - Ab->rejected, Aa->bad_handle - Ab->bad_handle, Aa->resident_on - Ab->resident_on,
           Aa->resident_off - Ab->resident_off, Aa->residency_foreign - Ab->residency_foreign, Aa->null_submits - Ab->null_submits);
  LineInfo(KMP_M(0), "step=process_alloc_delta_all %s proc_created=%u proc_destroyed=%u proc_opened=%u proc_closed=%u", Tag,
           A->process_alloc.created - B->process_alloc.created, A->process_alloc.destroyed - B->process_alloc.destroyed,
           A->process_alloc.opened - B->process_alloc.opened, A->process_alloc.closed - B->process_alloc.closed);
  LineInfo(KMP_M(0), "step=ddi_delta_all %s create_allocation=%u destroy_allocation=%u open_allocation=%u close_allocation=%u "
           "describe_allocation=%u get_standard_allocation_driver_data=%u create_device=%u destroy_device=%u create_process=%u "
           "destroy_process=%u build_paging_buffer=%u submit_command_virtual=%u set_root_page_table=%u "
           "get_root_page_table_size=%u", Tag,
           DDdi(B, A, RKGPU_DIAG_DDI_CREATEALLOCATION), DDdi(B, A, RKGPU_DIAG_DDI_DESTROYALLOCATION),
           DDdi(B, A, RKGPU_DIAG_DDI_OPENALLOCATION), DDdi(B, A, RKGPU_DIAG_DDI_CLOSEALLOCATION),
           DDdi(B, A, RKGPU_DIAG_DDI_DESCRIBEALLOCATION), DDdi(B, A, RKGPU_DIAG_DDI_GETSTANDARDALLOCATIONDRIVERDATA),
           DDdi(B, A, RKGPU_DIAG_DDI_CREATEDEVICE), DDdi(B, A, RKGPU_DIAG_DDI_DESTROYDEVICE),
           DDdi(B, A, RKGPU_DIAG_DDI_CREATEPROCESS), DDdi(B, A, RKGPU_DIAG_DDI_DESTROYPROCESS),
           DDdi(B, A, RKGPU_DIAG_DDI_BUILDPAGINGBUFFER), DDdi(B, A, RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL),
           DDdi(B, A, RKGPU_DIAG_DDI_SETROOTPAGETABLE), DDdi(B, A, RKGPU_DIAG_DDI_GETROOTPAGETABLESIZE));
}

// M12：普通 alloc 的 step=objects 判本进程四项，适配器差值和 DDI 调用次数只记 INFO。-Procs 的父进程看不到各子进程的
// process_alloc，保留适配器对象（含 freed）与 DDI 判据；另判进程、叶表和内核对象。DestroyDevice 是单句柄 DDI，两种模式都判。
static void
PrintBalance (const char *Tag, const OBJD *D, int WantProc, int Started, DWORD SettleMs)
{
  if (!WantProc) {
    LineInfo(KMP_M(12), "step=adapter_objects %s d_created=%u d_destroyed=%u d_freed=%u d_opened=%u d_closed=%u d_rejected=%u "
             "d_bad_handle=%u note=adapter-global allocation objects (INFO only)", Tag, D->Cr, D->De, D->Fr, D->Op, D->Cl, D->Rej,
             D->Bad);
    if (OtherProcessActivity(D)) {
      LineInfo(KMP_M(12), "step=other_process_alloc %s note=adapter and process deltas differ; other processes "
               "created/destroyed/opened/closed allocations in the same window", Tag);
    }
    if (ObjectsBalanced(D, WantProc)) {
      LinePass(KMP_M(12), "step=objects %s proc_created=%u proc_destroyed=%u proc_opened=%u proc_closed=%u settle_ms=%lu", Tag,
               D->PCr, D->PDe, D->POp, D->PCl, (unsigned long)SettleMs);
    } else {
      LineFail(KMP_M(12), "step=objects %s proc_created=%u proc_destroyed=%u proc_opened=%u proc_closed=%u settle_ms=%lu "
               "note=process allocation objects unbalanced (check this process DestroyAllocation / CloseAllocation)", Tag, D->PCr,
               D->PDe, D->POp, D->PCl, (unsigned long)SettleMs);
    }
  } else if (ObjectsBalanced(D, WantProc)) {
    LinePass(KMP_M(12), "step=objects %s d_created=%u d_destroyed=%u d_freed=%u d_opened=%u d_closed=%u d_rejected=%u "
             "d_bad_handle=%u settle_ms=%lu", Tag, D->Cr, D->De, D->Fr, D->Op, D->Cl, D->Rej, D->Bad, (unsigned long)SettleMs);
  } else {
    LineFail(KMP_M(12), "step=objects %s d_created=%u d_destroyed=%u d_freed=%u d_opened=%u d_closed=%u d_rejected=%u "
             "d_bad_handle=%u settle_ms=%lu note=allocation objects unbalanced (check DestroyAllocation / CloseAllocation "
             "and the reference counts)", Tag, D->Cr, D->De, D->Fr, D->Op, D->Cl, D->Rej, D->Bad, (unsigned long)SettleMs);
  }
  if (D->DCd == D->DDd) {
    LinePass(KMP_M(12), "step=devices %s ddi{create_device=%u destroy_device=%u}", Tag, D->DCd, D->DDd);
  } else {
    LineFail(KMP_M(12), "step=devices %s ddi{create_device=%u destroy_device=%u} note=DestroyDevice is a single-handle DDI: "
             "a missing call is a leak", Tag, D->DCd, D->DDd);
  }
  if (!WantProc) {
    LineInfo(KMP_M(12), "step=ddi_calls %s ddi{create_allocation=%u destroy_allocation=%u open_allocation=%u close_allocation=%u} "
             "note=adapter-global calls include other processes; INFO only, process-local objects are judged above", Tag, D->DCa,
             D->DDa, D->DOa, D->DCl);
  } else if (DdiCallsFail(D, WantProc)) {
    LineFail(KMP_M(12), "step=ddi_calls %s ddi{create_allocation=%u destroy_allocation=%u open_allocation=%u close_allocation=%u} "
             "note=more Destroy/Close calls than Create/Open calls", Tag, D->DCa, D->DDa, D->DOa, D->DCl);
  } else if (D->DDa < D->DCa || D->DCl < D->DOa) {
    LineWarn(KMP_M(12), "step=ddi_calls %s ddi{create_allocation=%u destroy_allocation=%u open_allocation=%u close_allocation=%u} "
             "note=fewer Destroy/Close calls than Create/Open: teardown may batch handles; judged by the object counts above", Tag, D->DCa, D->DDa, D->DOa, D->DCl);
  } else {
    LineInfo(KMP_M(12), "step=ddi_calls %s ddi{create_allocation=%u destroy_allocation=%u open_allocation=%u close_allocation=%u}",
             Tag, D->DCa, D->DDa, D->DOa, D->DCl);
  }
  if (!WantProc) {
    LineInfo(KMP_M(12), "step=leaf_tables %s d_leaf_alloc=%u d_leaf_free=%u d_leaf_fail=%u d_kobj_map=%u d_kobj_unmap=%u "
             "d_process_created=%u d_process_destroyed=%u note=this process stays alive (snapshot device): judged in -Procs runs "
             "and by the stop-device counters", Tag, D->LeafA, D->LeafF, D->LeafFail, D->KMap, D->KUnmap, D->Pc, D->Pd);
    return;
  }
  if (D->Pc == D->Pd) {
    LinePass(KMP_M(12), "step=process_balance %s d_process_created=%u d_process_destroyed=%u started=%d settle_ms=%lu%s", Tag, D->Pc,
             D->Pd, Started, (unsigned long)SettleMs, D->Pc == (uint32_t)Started ? "" : " note=created != started (KMD process "
             "per OS process? check the 'pg create_process' log)");
  } else {
    LineFail(KMP_M(12), "step=process_balance %s d_process_created=%u d_process_destroyed=%u started=%d settle_ms=%lu note=a "
             "DestroyProcess is missing (check DestroyProcess / CloseAllocation order)", Tag, D->Pc, D->Pd, Started,
             (unsigned long)SettleMs);
  }
  if (D->LeafA == D->LeafF) {
    LinePass(KMP_M(12), "step=leaf_tables %s d_leaf_alloc=%u d_leaf_free=%u d_leaf_fail=%u settle_ms=%lu", Tag, D->LeafA, D->LeafF,
             D->LeafFail, (unsigned long)SettleMs);
  } else {
    LineFail(KMP_M(12), "step=leaf_tables %s d_leaf_alloc=%u d_leaf_free=%u d_leaf_fail=%u settle_ms=%lu note=KMD leaf tables not "
             "freed after the processes exited (VM reference not dropped?)", Tag, D->LeafA, D->LeafF, D->LeafFail,
             (unsigned long)SettleMs);
  }
  if (D->KMap == D->KUnmap) {
    LinePass(KMP_M(12), "step=kernel_objects %s d_kobj_map=%u d_kobj_unmap=%u d_kobj_fail=%u", Tag, D->KMap, D->KUnmap, D->KFail);
  } else {
    LineFail(KMP_M(12), "step=kernel_objects %s d_kobj_map=%u d_kobj_unmap=%u d_kobj_fail=%u note=kernel-object mappings left in "
             "the reservation", Tag, D->KMap, D->KUnmap, D->KFail);
  }
}

// 电脑上回放对象差值，经 ObjDelta 与正式判据核对普通 alloc 和 -Procs 的不同口径，不需要适配器。
static int
CmdBalanceTest (void)
{
  static const struct {
    const char *What;
    uint32_t    Cr, De, Fr, Op, Cl;
    uint32_t    PCr, PDe, POp, PCl;
    uint32_t    DCa, DDa, DOa, DCl;
    int         WantProc, WantObjects, WantOther, WantDdiFail;
  } Cases[] = {
    // 适配器 25/23；本进程 4/4 按实际四次操作构造。
    { "adapter 25/23, local 4/4", 25, 23, 23, 25, 23, 4, 4, 4, 4, 4, 4, 4, 4, 0, 1, 1, 0 },
    // 反向 9/25，DDI 也是 9/25。
    { "adapter and DDI 9/25, local 4/4", 9, 25, 25, 9, 25, 4, 4, 4, 4, 9, 25, 9, 25, 0, 1, 1, 0 },
    { "local destroy missing under balanced adapter", 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4, 4, 4, 0, 0, 1, 0 },
    { "local close missing under balanced adapter", 4, 4, 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4, 0, 0, 1, 0 },
    { "-Procs child imbalance is not hidden by zero parent deltas", 4, 3, 3, 4, 3, 0, 0, 0, 0, 4, 3, 4, 3, 1, 0, 0, 0 },
    { "-Procs balanced adapter still passes", 4, 4, 4, 4, 4, 0, 0, 0, 0, 4, 4, 4, 4, 1, 1, 0, 0 },
    { "-Procs keeps excessive Destroy/Close DDI failure", 4, 4, 4, 4, 4, 0, 0, 0, 0, 4, 5, 4, 5, 1, 1, 0, 1 }
  };
  const int N = (int)(sizeof(Cases) / sizeof(Cases[0]));
  int       I, Bad = 0;

  Say("%s: allocation balance self-test (board deltas from logs/board/20261024-s1172)", KMP_TOOL);
  for (I = 0; I < N; I++) {
    rkgpu_diag_counters Z, A;
    OBJD                D;
    int                 Objects, Other, DdiFail, Ok;

    memset(&Z, 0, sizeof(Z));
    memset(&A, 0, sizeof(A));
    A.alloc.created = Cases[I].Cr;
    A.alloc.destroyed = Cases[I].De;
    A.alloc.freed = Cases[I].Fr;
    A.alloc.opened = Cases[I].Op;
    A.alloc.closed = Cases[I].Cl;
    A.process_alloc.created = Cases[I].PCr;
    A.process_alloc.destroyed = Cases[I].PDe;
    A.process_alloc.opened = Cases[I].POp;
    A.process_alloc.closed = Cases[I].PCl;
    A.ddi[RKGPU_DIAG_DDI_CREATEALLOCATION] = Cases[I].DCa;
    A.ddi[RKGPU_DIAG_DDI_DESTROYALLOCATION] = Cases[I].DDa;
    A.ddi[RKGPU_DIAG_DDI_OPENALLOCATION] = Cases[I].DOa;
    A.ddi[RKGPU_DIAG_DDI_CLOSEALLOCATION] = Cases[I].DCl;
    ObjDelta(&Z, &A, &D);
    Objects = ObjectsBalanced(&D, Cases[I].WantProc);
    Other = Cases[I].WantProc ? 0 : OtherProcessActivity(&D);
    DdiFail = DdiCallsFail(&D, Cases[I].WantProc);
    Ok = Objects == Cases[I].WantObjects && Other == Cases[I].WantOther && DdiFail == Cases[I].WantDdiFail;
    Say("BALANCE-%02d %s mode=%s objects=%s other_process=%d ddi_fail=%d global=%u/%u/%u/%u/%u process=%u/%u/%u/%u "
        "ddi=%u/%u/%u/%u; %s", I + 1, Ok ? "PASS" : "FAIL", Cases[I].WantProc ? "procs" : "run",
        Objects ? "PASS" : "FAIL", Other, DdiFail, D.Cr, D.De, D.Fr, D.Op, D.Cl, D.PCr, D.PDe, D.POp, D.PCl,
        D.DCa, D.DDa, D.DOa, D.DCl, Cases[I].What);
    if (!Ok) {
      Bad++;
    } else {
      g_pass++;
    }
  }
  if (Bad != 0) {
    LineFail(KMP_M(12), "balancetest %d of %d case(s) mismatched", Bad, N);
    return 1;
  }
  return 0;
}

// 每轮 M1：映射成功了，分页引擎就必须见到 UPDATE_PAGE_TABLE（op[11] / immediate / records 至少一个非 0）
static void
PrintRoundDelta (int Round, const rkgpu_diag_counters *B, const rkgpu_diag_counters *A, int Mapped, DWORD SettleMs)
{
  const rkgpu_diag_paging *Pb = &B->paging, *Pa = &A->paging;
  uint32_t                 dUpd = Pa->op[11] - Pb->op[11], dImm = Pa->immediate - Pb->immediate;
  uint32_t                 dRec = Pa->records - Pb->records, dExe = Pa->executed - Pb->executed;
  char                     Tag[32];

  snprintf(Tag, sizeof(Tag), "round=%d", Round);
  if (!Mapped) {
    LineInfo(KMP_M(1), "step=counters_delta round=%d d_update_page_table=%u d_immediate=%u d_records=%u d_executed=%u "
             "settle_ms=%lu note=nothing was mapped this round: M1 not judged", Round, dUpd, dImm, dRec, dExe,
             (unsigned long)SettleMs);
  } else if (dUpd != 0 || dImm != 0 || dRec != 0) {
    LinePass(KMP_M(1), "step=counters_delta round=%d d_update_page_table=%u d_immediate=%u d_records=%u d_executed=%u "
             "settle_ms=%lu paging_called=1", Round, dUpd, dImm, dRec, dExe, (unsigned long)SettleMs);
  } else {
    LineFail(KMP_M(1), "step=counters_delta round=%d d_update_page_table=0 d_immediate=0 d_records=0 d_executed=%u "
             "settle_ms=%lu paging_called=0 note=mappings succeeded but the paging engine saw no UPDATE_PAGE_TABLE",
             Round, dExe, (unsigned long)SettleMs);
  }
  PrintDeltaAll(Tag, B, A);
}

// 整次运行（首轮之前到末轮之后）的判据：M4 / M6 / M8 / M12 / M17 / M19 判，
// M5 / M7 / M9 / M13～M16 记录；M3 / M11 由每轮的走表行判（AllocWalks）
static void
PrintRunSummary (const rkgpu_diag_counters *B, const rkgpu_diag_counters *A, int Mapped, int MappedBig, DWORD SettleMs)
{
  const rkgpu_diag_paging     *Pb = &B->paging, *Pa = &A->paging;
  const rkgpu_diag_paging_ext *Eb = &B->paging_ext, *Ea = &A->paging_ext;
  const rkgpu_diag_alloc      *Ab = &B->alloc, *Aa = &A->alloc;
  uint32_t dHits = Pa->reserved_hits - Pb->reserved_hits, dEvict = Pa->evict_notify - Pb->evict_notify;
  uint32_t dIns = Pa->insufficient - Pb->insufficient, dRec = Pa->records - Pb->records, dExe = Pa->executed - Pb->executed;
  uint32_t dCopy = Pa->op[14] - Pb->op[14], dFill = Pa->op[9] - Pb->op[9], dXfer = Pa->op[8] - Pb->op[8];
  uint32_t dRewrite = Ea->resv_rewrite - Eb->resv_rewrite, dUnlink = Ea->resv_unlink - Eb->resv_unlink;
  uint32_t dLeafWrite = Ea->resv_leaf_write - Eb->resv_leaf_write;
  uint32_t dOurs = Ea->halloc_ours - Eb->halloc_ours, dForeign = Ea->halloc_foreign - Eb->halloc_foreign;
  uint32_t dNull = Ea->halloc_null - Eb->halloc_null;
  OBJD     D;
  uint32_t I;
  int      N;

  PrintDeltaAll("run", B, A);
  // M4：预留项改写（reserved_hits = VidMm 写预留项所在上级表；resv_rewrite = KMD 把预留项改写成 KMD 叶表描述符）。resv_fail / leaf_fail 用
  // 驱动加载以来的绝对值（本进程的预留与叶表分配发生在第一次快照之前，差值看不到）
  if (Pa->resv_fail != 0 || Ea->leaf_fail != 0) {
    LineFail(KMP_M(4), "step=resv va_mode=%s d_reserved_hits=%u d_resv_rewrite=%u resv_ok=%u resv_fail=%u leaf_fail=%u note=resv_fail "
             "and leaf_fail must stay 0", VaNames[g_ao.Va], dHits, dRewrite, Pa->resv_ok, Pa->resv_fail, Ea->leaf_fail);
  } else if (g_ao.Va == KMP_VA_LOW && Mapped) {
    if (dHits > 0 && dRewrite > 0) {
      LinePass(KMP_M(4), "step=resv va_mode=low d_reserved_hits=%u d_resv_rewrite=%u resv_ok=%u resv_fail=0 leaf_fail=0 note=user "
               "mapping in the first 1 GiB made the level-1 table holding the reservation resident and the KMD rewrote it", dHits,
               dRewrite, Pa->resv_ok);
    } else {
      LineFail(KMP_M(4), "step=resv va_mode=low d_reserved_hits=%u d_resv_rewrite=%u resv_ok=%u resv_fail=0 leaf_fail=0 note=%s",
               dHits, dRewrite, Pa->resv_ok, dHits == 0 ? "no level-1 update over the KMD leaf-table reservation although this process mapped "
               "inside the first 1 GiB" : "reserved_hits > 0 but no rewrite executed");
    }
  } else {
    LineInfo(KMP_M(4), "step=resv va_mode=%s d_reserved_hits=%u d_resv_rewrite=%u resv_ok=%u resv_fail=0 leaf_fail=0 note=%s",
             VaNames[g_ao.Va], dHits, dRewrite, Pa->resv_ok, g_ao.Va == KMP_VA_HIGH ? "high-only round: 0 = the reservation rewrite depends on a "
             "user mapping in the same 1 GiB (report to the orchestrator)" : "default VA: recorded only");
  }
  LineInfo(KMP_M(5), "step=evict_notify d_evict_notify=%u d_resv_unlink=%u note=the reservation evict hook needs page-table eviction (memory pressure); "
           "allocation Evict alone may leave it 0; KMD 'W' log 'pg resv evict:' has Level/FirstPteVirtualAddress/StartIndex/N", dEvict,
           dUnlink);
  if (!MappedBig) {
    LineInfo(KMP_M(6), "step=multipass note=no mapping >= 32 MiB in this run: M6 not exercised");
  } else if (dRec == dExe) {
    LinePass(KMP_M(6), "step=multipass d_insufficient=%u d_records=%u d_executed=%u settle_ms=%lu note=records == executed%s", dIns,
             dRec, dExe, (unsigned long)SettleMs, dIns == 0 ? "; insufficient = 0: the 32 MiB map fit in one paging buffer "
             "(MultipassOffset not exercised)" : "");
  } else {
    LineFail(KMP_M(6), "step=multipass d_insufficient=%u d_records=%u d_executed=%u settle_ms=%lu note=records != executed after "
             "the settle wait (%u ms max): records still in flight or lost (check whether dxgkrnl resets "
             "MultipassOffset)", dIns, dRec, dExe, (unsigned long)SettleMs, KMP_SETTLE_MS);
  }
  LineInfo(KMP_M(7), "step=copy_pte d_copy_page_table_entries=%u note=non-zero: read the KMD 'pg copy' log (Src/Dst kernel VA?)", dCopy);
  if (dFill == 0 && dXfer == 0) {
    LinePass(KMP_M(8), "step=fill_transfer d_virtual_fill=0 d_virtual_transfer=0");
  } else {
    LineWarn(KMP_M(8), "step=fill_transfer d_virtual_fill=%u d_virtual_transfer=%u note=non-zero: report to the orchestrator "
             "(shadow tables not implemented)", dFill, dXfer);
  }
  LineInfo(KMP_M(9), "step=segment d_rejected=%u note=segment id / PA range of the allocations: KMD 'I' create-allocation and "
           "'pg upd#' logs", Aa->rejected - Ab->rejected);
  ObjDelta(B, A, &D);
  PrintBalance("run", &D, 0, 0, SettleMs);
  LineInfo(KMP_M(13), "step=other_ops d_map_aperture=%u d_unmap_aperture=%u d_init_context_resource=%u "
           "d_update_context_allocation=%u d_notify_residency=%u d_signal_monitored_fence=%u d_resident_on=%u d_resident_off=%u "
           "d_residency_foreign=%u", Pa->op[5] - Pb->op[5], Pa->op[6] - Pb->op[6], Pa->op[10] - Pb->op[10],
           Pa->op[13] - Pb->op[13], Pa->op[15] - Pb->op[15], Pa->op[16] - Pb->op[16], Aa->resident_on - Ab->resident_on,
           Aa->resident_off - Ab->resident_off, Aa->residency_foreign - Ab->residency_foreign);
  LineInfo(KMP_M(14), "step=root_page_table d_set_root=%u d_root_as_update=%u ddi{set_root_page_table=%u "
           "get_root_page_table_size=%u} note=NumEntries in the KMD 'pg set_root' log (512 expected)",
           Pa->set_root - Pb->set_root, Ea->root_as_update - Eb->root_as_update, DDdi(B, A, RKGPU_DIAG_DDI_SETROOTPAGETABLE),
           DDdi(B, A, RKGPU_DIAG_DDI_GETROOTPAGETABLESIZE));
  N = 0;
  for (I = 0; I < RKGPU_DIAG_UNKNOWN_QAI; I++) {
    if (A->unknown_qai[I].type != 0xFFFFFFFFu && A->unknown_qai[I].count != 0) {
      Say("      unknown_qai type=%u count=%u %s", A->unknown_qai[I].type, A->unknown_qai[I].count, QaiName(A->unknown_qai[I].type));
      N++;
    }
  }
  LineInfo(KMP_M(15), "step=unknown_qai d_unknown_qai_total=%u listed=%d note=new types -> orchestrator",
           A->unknown_qai_total - B->unknown_qai_total, N);
  LineInfo(KMP_M(16), "step=submissions d_null_submits=%u ddi{submit_command_virtual=%u} note=null packets are expected; the "
           "KMD 'W' log keyword 'non-paging submission' marks new Flags", Aa->null_submits - Ab->null_submits,
           DDdi(B, A, RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL));
  if (dLeafWrite == 0) {
    LinePass(KMP_M(17), "step=leaf_range d_resv_leaf_write=0");
  } else {
    LineFail(KMP_M(17), "step=leaf_range d_resv_leaf_write=%u note=VidMm wrote leaf entries inside the KMD-owned leaf-table reservation "
             "(leaf-table ownership conflict; KMD 'E' log 'falls into its KMD leaf-table reservation')", dLeafWrite);
  }
  // M19（halloc_* 只计 Level 0 的 UPDATE）：本进程的映射全是自己的分配 → ours > 0；foreign 非 0 记 WARN
  if (!Mapped) {
    LineInfo(KMP_M(19), "step=update_hallocation d_halloc_ours=%u d_halloc_foreign=%u d_halloc_null=%u note=nothing mapped", dOurs,
             dForeign, dNull);
  } else if (dOurs == 0) {
    LineFail(KMP_M(19), "step=update_hallocation d_halloc_ours=0 d_halloc_foreign=%u d_halloc_null=%u note=no level-0 UPDATE carried "
             "our RKG_ALLOC*: the hAllocation inputs never match (change how hAllocation is taken)", dForeign, dNull);
  } else if (dForeign != 0) {
    LineWarn(KMP_M(19), "step=update_hallocation d_halloc_ours=%u d_halloc_foreign=%u d_halloc_null=%u note=some level-0 UPDATEs "
             "carry a foreign hAllocation", dOurs, dForeign, dNull);
  } else {
    LinePass(KMP_M(19), "step=update_hallocation d_halloc_ours=%u d_halloc_foreign=0 d_halloc_null=%u", dOurs, dNull);
  }
  LineInfo(KMP_M(0), "step=excl_mismatch d_excl_mismatch=%u note=exclusive VM mismatch; non-zero only expected with -Flags exclusive",
           Ea->excl_mismatch - Eb->excl_mismatch);
}

// -DryRun：只打印调用计划（不开适配器）；子进程在 -Keep 处照样通知父进程并停留，好让 -Procs/-Kill 的起/杀/收在 PC 上走一遍
static int
AllocDryRun (void)
{
  char Pr[64];
  int  I;

  TokenStr(g_ao.DrvProt, ProtNames, ProtBits, 3, Pr, sizeof(Pr));
  LineInfo(KMP_M(0), "step=dryrun note=no adapter is opened; every line below is a call one round would make");
  LineInfo(KMP_M(0), "step=open_adapter call=D3DKMTOpenAdapterFromLuid adapter=%s", g_adapterArg[0] ? g_adapterArg : "(auto)");
  LineInfo(KMP_M(1), "step=counters_before call=D3DKMTEscape(0xE01, separate snapshot device) skip=%s",
           g_ao.Child > 0 ? "child (the parent takes them)" : "only for our adapter");
  LineInfo(KMP_M(0), "step=create_device call=D3DKMTCreateDevice");
  LineInfo(KMP_M(0), "step=create_paging_queue call=D3DKMTCreatePagingQueue priority=NORMAL physical_adapter=0");
  for (I = 0; I < g_ao.NSizes; I++) {
    RKG_ALLOC_PRIV2    P;
    unsigned long long Bytes = (g_ao.Sizes[I] + 0xFFFull) & ~0xFFFull;

    AllocPrivFill(&P, I, g_ao.Sizes[I]);
    LineInfo(KMP_M(9), "step=create_allocation call=D3DKMTCreateAllocation2 alloc=%d size=%llu bytes=%llu num_allocations=1 "
             "create_resource=0 version=%u priv_size=%u priv=%s", I, g_ao.Sizes[I], Bytes, P.Base.Version, (unsigned)sizeof(P),
             HexBytes(&P, sizeof(P)));
  }
  for (I = 0; I < g_ao.NSizes; I++) {
    unsigned long long Bytes = (g_ao.Sizes[I] + 0xFFFull) & ~0xFFFull;

    if (g_ao.Va != KMP_VA_DEFAULT) {
      LineInfo(KMP_M(4), "step=reserve_va call=D3DKMTReserveGpuVirtualAddress alloc=%d window=[0x%llX,0x%llX) size=%llu "
               "type=NO_ACCESS%s", I, g_ao.Va == KMP_VA_LOW ? 0ull : KMP_VA_1G, g_ao.Va == KMP_VA_LOW ? KMP_VA_1G : KMP_VA_HIGH_END,
               Bytes, g_ao.Va == KMP_VA_HIGH ? " max0=no_upper_bound" : "");
    }
    LineInfo(KMP_M(1), "step=map_gpu_va call=D3DKMTMapGpuVirtualAddress alloc=%d base=%s pages=%llu protection{write=%u "
             "execute=%u} drvprot=0x%llX(%s)", I, g_ao.Va == KMP_VA_DEFAULT ? "0(VidMm picks)" : "reserved_va", Bytes / 4096ull,
             ALLOC_PROT_WRITE(), ALLOC_PROT_EXEC(),
             (unsigned long long)g_ao.DrvProt, Pr);
    if (Bytes >= KMP_M6_BYTES) {
      LineInfo(KMP_M(6), "step=map_big alloc=%d bytes=%llu leaf_tables=%llu", I, Bytes,
               (Bytes + KMP_LEAF_SPAN - 1) / KMP_LEAF_SPAN);
    }
  }
  LineInfo(KMP_M(2), "step=make_resident call=D3DKMTMakeResident n=%d", g_ao.NSizes);
  LineInfo(KMP_M(2), "step=wait_make_resident call=D3DKMTWaitForSynchronizationObjectFromCpu+event timeout_ms=%u",
           KMP_FENCE_TIMEOUT_MS);
  LineInfo(KMP_M(3), "step=walk call=D3DKMTEscape(0xE02 PT_WALK) per mapped allocation: the first page (ctx alloc<i>) + the lowest "
           "in-allocation page of every 2 MiB leaf table it spans (ctx alloc<i>.leaf<k>) + its last page (ctx alloc<i>.last); "
           "then the KMD leaf-table reservation start (M3/M4/M11; admin-level; only for our adapter)");
  {
    // DryRun 下按示例 VA 0x4400000（第五次上板 32 MiB 分配的真实起点，2 MiB 对齐）对每个尺寸打一行走表点数
    int Wi;

    for (Wi = 0; Wi < g_ao.NSizes; Wi++) {
      unsigned long long Bytes = (g_ao.Sizes[Wi] + 0xFFFull) & ~0xFFFull;
      uint64_t           Pts[KMP_WALK_MAX_EXTRA];
      int                Pn = AllocWalkPoints(0x4400000ull, Bytes, Pts, KMP_WALK_MAX_EXTRA);

      LineInfo(KMP_M(3), "step=walk_points alloc=%d example_va=0x4400000 bytes=%llu points=%d note=start + %d extra (leaf-table "
               "floors / last page); example VA = the 5th board run's 32 MiB allocation start, 2 MiB aligned", Wi, Bytes, Pn + 1, Pn);
    }
  }
  if (g_ao.PrivFlags & RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE) {
    LineInfo(KMP_M(10), "step=lock2 skipped=nocpu");
  } else {
    LineInfo(KMP_M(10), "step=lock2 call=D3DKMTLock2+VirtualQuery+zero-check+write pattern, D3DKMTUnlock2, D3DKMTLock2+compare, "
             "D3DKMTUnlock2 n=%d", g_ao.NSizes);
  }
  if (g_ao.InjectFail > 0) {
    // 内部测试缝（只在 -DryRun 下生效）：打一条指定 M 的 FAIL，让 -Procs 的"子进程自己的 FAIL"归因路径在 PC 上走到
    LineFail(KMP_M(g_ao.InjectFail), "step=injected note=injected (test seam: -InjectFail %d is honored only under -DryRun)",
             g_ao.InjectFail);
  }
  if (g_ao.KeepMs > 0) {
    LineInfo(KMP_M(0), "step=keep ms=%lu%s", (unsigned long)g_ao.KeepMs, g_ao.Child > 0 ? " (child: signals the parent and sleeps)" :
             " (not slept in a single-process dry run)");
    if (g_ao.Child > 0) {
      KeepSignal();
      Sleep(g_ao.KeepMs);
    }
  }
  if (g_ao.PressureMb > 0) {
    LineInfo(KMP_M(5), "step=pressure call=D3DKMTCreateAllocation2(%llu B) + D3DKMTMakeResident x %d block(s), stop at the first "
             "refusal (INFO), then wait the paging fence; kept resident until teardown",
             (unsigned long long)KMP_PRESSURE_BLOCK_BYTES,
             (int)((((unsigned long long)g_ao.PressureMb << 20) + KMP_PRESSURE_BLOCK_BYTES - 1) / KMP_PRESSURE_BLOCK_BYTES));
  }
  LineInfo(KMP_M(5), "step=evict call=D3DKMTEvict n=%d flags=0", g_ao.NSizes);
  if (g_ao.Evict) {
    LineInfo(KMP_M(5), "step=m05_settle call=poll D3DKMTEscape(0xE01) every %u ms until records==executed and the watched "
             "counters are stable x2 (cap %u ms): D3DKMTEvict / FreeGpuVirtualAddress return no paging fence",
             (unsigned)KMP_SETTLE_STEP_MS, (unsigned)KMP_SETTLE_MS);
    LineInfo(KMP_M(5), "step=m05_free_va call=D3DKMTFreeGpuVirtualAddress n=%d note=all mappings freed: no user PTE left in "
             "[0,1 GiB); the level-1 table holding the KMD leaf-table reservation becomes evictable", g_ao.NSizes);
    LineInfo(KMP_M(5), "step=m05_counters call=D3DKMTEscape(0xE01) -> T4B-M05 delta lines: evict_notify / resv_unlink / "
             "resv_rewrite (total + evict/rehome phase split)");
    LineInfo(KMP_M(5), "step=m05_remap call=%sD3DKMTMapGpuVirtualAddress n=%d (re-map everything)",
             g_ao.Va != KMP_VA_DEFAULT ? "D3DKMTReserveGpuVirtualAddress + " : "", g_ao.NSizes);
  }
  LineInfo(KMP_M(5), "step=make_resident_again call=D3DKMTMakeResident n=%d (+ wait)", g_ao.NSizes);
  if (g_ao.Evict) {
    LineInfo(KMP_M(5), "step=resv_evict note=verdict rule: PASS = d_evict_notify>=1 and d_resv_unlink>=1 and "
             "d_resv_rewrite(rehome)>=1; both 0 = INFO (VidMm did not evict the upper page table); unlink>=1 but no rewrite = "
             "FAIL (the re-link did not happen)");
  }
  LineInfo(KMP_M(12), "step=free_gpu_va call=D3DKMTFreeGpuVirtualAddress n=%d (reverse order)", g_ao.NSizes);
  LineInfo(KMP_M(12), "step=destroy_allocation call=D3DKMTDestroyAllocation2 n=%d (reverse order)", g_ao.NSizes);
  LineInfo(KMP_M(12), "step=destroy_paging_queue call=D3DKMTDestroyPagingQueue");
  LineInfo(KMP_M(12), "step=destroy_device call=D3DKMTDestroyDevice");
  LineInfo(KMP_M(12), "step=close_adapter call=D3DKMTCloseAdapter");
  LineInfo(KMP_M(1), "step=counters_after call=D3DKMTEscape(0xE01) + deltas (M1 per round; M4/M5/M6/M7/M8/M12..M17 per run)");
  LineInfo(KMP_M(0), "step=dryrun_done rounds=%d note=the steps above repeat per round", g_ao.Rounds);
  return 2;   // INFO 结束（退出码 0）
}

// 单进程（含 -Child 子进程）
static int
CmdAllocSingle (void)
{
  AINFO              *Infos;
  ULONG               Count = 0;
  LUID                Luid;
  int                 Ours = 0, Have, R, Rr, Ok = 1, MappedAny = 0, MappedBig = 0, RoundMapped, RoundBig, HaveFirst = 0;
  MON                 Mon;
  rkgpu_diag_counters First, Before, After;
  DWORD               SettleMs = 0;

  if (g_ao.DryRun) {
    return AllocDryRun();
  }
  Have = AcquireTarget(KMP_M(0), &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  free(Infos);
  g_allocOurs = Ours;                                 // 自动走表只对我们的适配器
  memset(&Mon, 0, sizeof(Mon));
  memset(&First, 0, sizeof(First));
  memset(&Before, 0, sizeof(Before));
  memset(&After, 0, sizeof(After));
  if (g_ao.Child > 0) {
    LineInfo(KMP_M(1), "step=counters skip=child note=the parent takes the 0xE01 snapshots");
  } else if (!Ours) {
    LineInfo(KMP_M(1), "step=counters skip=foreign note=not our adapter: no private escapes to a foreign KMD; deltas not judged");
  } else if (OpenTarget(KMP_M(1), Luid, &Mon.hAdapter, &Mon.hDevice, 1)) {
    Mon.Ok = 1;
    LinePass(KMP_M(1), "step=counters_device note=separate device for 0xE01 snapshots (lives across rounds)");
  }
  for (R = 1; R <= g_ao.Rounds; R++) {
    if (Mon.Ok && !MonSnap(&Mon, &Before)) {
      Mon.Ok = 0;
    }
    if (Mon.Ok && !HaveFirst) {
      First = Before;
      HaveFirst = 1;
    }
    RoundMapped = 0;
    RoundBig = 0;
    Rr = AllocRound(R, Luid, &RoundMapped, &RoundBig, Mon.Ok ? &Mon : NULL);   // Mon 给 M05 段的三点快照（NULL = 不判计数）
    MappedAny |= RoundMapped;
    MappedBig |= RoundBig;
    if (Rr < 0) {
      LineInfo(KMP_M(2), "step=abandon round=%d note=paging fence timed out: no teardown (it could hang as well); the process "
               "exits now and dxgkrnl reclaims everything", R);
      return 1;
    }
    if (Rr == 0) {
      Ok = 0;
    }
    if (Mon.Ok) {
      if (MonSnapSettled(&Mon, &Before, &After, 0, &SettleMs)) {
        PrintRoundDelta(R, &Before, &After, RoundMapped, SettleMs);
      } else {
        Mon.Ok = 0;
      }
    }
  }
  if (Mon.Ok && HaveFirst) {
    PrintRunSummary(&First, &After, MappedAny, MappedBig, SettleMs);
  }
  CloseTarget(Mon.hAdapter, Mon.hDevice);
  return Ok ? 0 : 1;
}

// 子进程退出码低 22 位（KMP_CHILD_EXIT_MFAIL 的掩码）→ "M03,M09" / "T4A" 列表（父进程的注记用）
static void
MMaskStr (uint32_t Mask, char *Buf, size_t Cap)
{
  int I;

  Buf[0] = '\0';
  for (I = 0; I <= 20; I++) {
    if (Mask & (1u << I)) {
      char One[8];

      snprintf(One, sizeof(One), "%sM%02d", Buf[0] != '\0' ? "," : "", I);
      strncat(Buf, One, Cap - strlen(Buf) - 1);
    }
  }
  if (Mask & KMP_CHILD_MBIT_T4A) {
    strncat(Buf, Buf[0] != '\0' ? ",T4A" : "T4A", Cap - strlen(Buf) - 1);
  }
  if (Buf[0] == '\0') {
    snprintf(Buf, Cap, "M??");
  }
}

// 子进程命令行：同一个 exe、同一组 alloc 参数（含 -Protection）+ -Child i -Ppid <本进程>；-Adapter 用解析好的 LUID
//（MCDM 不在缺省枚举里）
static void
BuildChildCmd (char *Cmd, size_t Cap, int Index, const char *AdapterArg, DWORD KeepMs)
{
  char Exe[MAX_PATH], Sz[KMP_MAX_SIZES * 24], Tok[64], One[MAX_PATH + 32];

  if (GetModuleFileNameA(NULL, Exe, (DWORD)sizeof(Exe)) == 0) {
    snprintf(Exe, sizeof(Exe), "kmtprobe.exe");
  }
  SizesStr(Sz, sizeof(Sz));
  snprintf(Cmd, Cap, "\"%s\" alloc -Child %d -Ppid %lu -Sizes %s -Va %s -Rounds %d -Keep %lu", Exe, Index,
           (unsigned long)GetCurrentProcessId(), Sz, VaNames[g_ao.Va], g_ao.Rounds, (unsigned long)KeepMs);
  if (g_ao.PrivFlags != 0) {
    TokenStr(g_ao.PrivFlags, FlagNames, FlagBits, 3, Tok, sizeof(Tok));
    snprintf(One, sizeof(One), " -Flags %s", Tok);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (g_ao.DrvProt != 0) {
    TokenStr(g_ao.DrvProt, ProtNames, ProtBits, 3, Tok, sizeof(Tok));
    snprintf(One, sizeof(One), " -Prot %s", Tok);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (!g_ao.ProtWrite || !g_ao.ProtExec) {            // -Protection 转发（缺省 write,execute 不写；none 已在 main 退 64）
    TokenStr((g_ao.ProtWrite ? KMP_XPROT_WRITE : 0) | (g_ao.ProtExec ? KMP_XPROT_EXECUTE : 0), XProtNames, XProtBits, 2, Tok,
             sizeof(Tok));
    snprintf(One, sizeof(One), " -Protection %s", Tok);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (AdapterArg[0] != '\0') {
    snprintf(One, sizeof(One), " -Adapter %s", AdapterArg);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (g_enumAll) {
    strncat(Cmd, " -All", Cap - strlen(Cmd) - 1);
  }
  if (g_ao.DryRun) {
    strncat(Cmd, " -DryRun", Cap - strlen(Cmd) - 1);
  }
  if (g_ao.InjectFail > 0) {
    snprintf(One, sizeof(One), " -InjectFail %d", g_ao.InjectFail);   // 测试缝转发给子进程（仅 -DryRun，见 main 的检查）
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (g_ao.Evict) {
    strncat(Cmd, " -Evict", Cap - strlen(Cmd) - 1);                   // M05 段转发给子进程（同一参数）
  }
  if (g_ao.PressureMb > 0) {
    snprintf(One, sizeof(One), " -Pressure %lu", g_ao.PressureMb);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (g_verbose) {
    strncat(Cmd, " -v", Cap - strlen(Cmd) - 1);
  }
  if (g_logPath[0] != '\0') {
    snprintf(One, sizeof(One), " -Log \"%s\"", g_logPath);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
}

// -Procs N [-Kill k]：起 N 个子进程 → 第 k 个进 -Keep 后 TerminateProcess → 等全部退出 → 退出码 + 0xE01 建毁平衡（M12）
static int
CmdAllocParent (void)
{
  HANDLE              Proc[KMP_MAX_PROCS], Ev[KMP_MAX_PROCS], OutDup = NULL, ErrDup = NULL, Self = GetCurrentProcess();
  DWORD               Pid[KMP_MAX_PROCS], KeepMs = g_ao.KeepGiven ? g_ao.KeepMs : KMP_CHILD_KEEP_MS;
  uint32_t            Mask[KMP_MAX_PROCS];            // 每个子进程带回的 FAIL 位掩码（子进程自己的 M）
  char                Cmd[4096], Name[96], AdapterArg[128];
  MON                 Mon;
  LUID                Luid;
  int                 Ours = 0, I, Started = 0, Killed = 0, Refused = 0, OwnFail = 0;
  rkgpu_diag_counters Before, After;
  DWORD               SettleMs = 0;

  memset(Proc, 0, sizeof(Proc));
  memset(Ev, 0, sizeof(Ev));
  memset(Pid, 0, sizeof(Pid));
  memset(Mask, 0, sizeof(Mask));
  memset(&Mon, 0, sizeof(Mon));
  memset(&Luid, 0, sizeof(Luid));
  memset(&Before, 0, sizeof(Before));
  memset(&After, 0, sizeof(After));
  snprintf(AdapterArg, sizeof(AdapterArg), "%s", g_adapterArg);
  if (!g_ao.DryRun) {
    AINFO *Infos;
    ULONG  Count = 0;
    int    Have = AcquireTarget(KMP_M(0), &Infos, &Count, &Luid, &Ours);

    if (Have != 1) {
      return Have == 2 ? 2 : 1;
    }
    free(Infos);
    snprintf(AdapterArg, sizeof(AdapterArg), "0x%lX:0x%lX", (unsigned long)(ULONG)Luid.HighPart, (unsigned long)Luid.LowPart);
    if (!Ours) {
      LineInfo(KMP_M(12), "step=counters skip=foreign note=not our adapter: no private escapes to a foreign KMD; balance not judged");
    } else if (OpenTarget(KMP_M(12), Luid, &Mon.hAdapter, &Mon.hDevice, 1) && MonSnap(&Mon, &Before)) {
      Mon.Ok = 1;
    }
  } else {
    LineInfo(KMP_M(12), "step=counters skip=dryrun note=children run -DryRun; only spawn / kill / reap are exercised");
  }

  // 子进程继承本进程的 stdout/stderr（可继承地复制一份；-Log 文件以 N 模式打开，不被继承）
  {
    HANDLE Out = GetStdHandle(STD_OUTPUT_HANDLE), Err = GetStdHandle(STD_ERROR_HANDLE);

    if (Out != NULL && Out != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Out, Self, &OutDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
    if (Err != NULL && Err != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Err, Self, &ErrDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
  }
  for (I = 0; I < g_ao.Procs; I++) {
    STARTUPINFOA        Si;
    PROCESS_INFORMATION Pi;

    snprintf(Name, sizeof(Name), "Local\\kmtprobe-keep-%lu-%d", (unsigned long)GetCurrentProcessId(), I + 1);
    Ev[I] = CreateEventA(NULL, TRUE, FALSE, Name);
    BuildChildCmd(Cmd, sizeof(Cmd), I + 1, AdapterArg, KeepMs);
    memset(&Si, 0, sizeof(Si));
    Si.cb = sizeof(Si);
    if (OutDup != NULL) {
      Si.dwFlags = STARTF_USESTDHANDLES;
      Si.hStdInput = NULL;
      Si.hStdOutput = OutDup;
      Si.hStdError = ErrDup != NULL ? ErrDup : OutDup;
    }
    memset(&Pi, 0, sizeof(Pi));
    if (!CreateProcessA(NULL, Cmd, NULL, NULL, TRUE, 0, NULL, NULL, &Si, &Pi)) {   // g_log 是无缓冲的句柄写，起子进程前不用 flush
      LineFail(KMP_M(12), "step=spawn proc=%d gle=%lu cmd=%s", I + 1, GetLastError(), Cmd);
      continue;
    }
    CloseHandle(Pi.hThread);
    Proc[I] = Pi.hProcess;
    Pid[I] = Pi.dwProcessId;
    Started++;
    LinePass(KMP_M(12), "step=spawn proc=%d pid=%lu keep_ms=%lu cmd=%s", I + 1, (unsigned long)Pid[I], (unsigned long)KeepMs, Cmd);
  }
  if (OutDup != NULL) {
    CloseHandle(OutDup);
  }
  if (ErrDup != NULL) {
    CloseHandle(ErrDup);
  }

  // 结束第 k 个：等它进 -Keep（命名事件）或它先退出
  if (g_ao.Kill > 0 && Proc[g_ao.Kill - 1] != NULL) {
    HANDLE    Two[2];
    DWORD     Wr;
    ULONGLONG T0 = GetTickCount64();

    Two[0] = Ev[g_ao.Kill - 1];
    Two[1] = Proc[g_ao.Kill - 1];
    Wr = WaitForMultipleObjects(2, Two, FALSE, KMP_KEEP_WAIT_MS);
    if (Wr == WAIT_OBJECT_0) {
      Sleep(KeepMs / 3u);   // 进 -Keep 后稍等，确保在停留期间结束（分配已映射、已驻留）
      if (TerminateProcess(Proc[g_ao.Kill - 1], KMP_KILL_EXIT)) {
        Killed = 1;
        LinePass(KMP_M(12), "step=kill proc=%d pid=%lu after_ms=%lu exit_code=0x%X note=terminated during -Keep (allocations "
                 "mapped and resident; DestroyProcess is left to dxgkrnl)", g_ao.Kill, (unsigned long)Pid[g_ao.Kill - 1],
                 (unsigned long)(GetTickCount64() - T0), KMP_KILL_EXIT);
      } else {
        LineFail(KMP_M(12), "step=kill proc=%d pid=%lu gle=%lu", g_ao.Kill, (unsigned long)Pid[g_ao.Kill - 1], GetLastError());
      }
    } else if (Wr == WAIT_OBJECT_0 + 1) {
      DWORD Code = 0;

      GetExitCodeProcess(Proc[g_ao.Kill - 1], &Code);
      if (Code == KMP_CHILD_EXIT_REFUSED) {
        // 子进程 CreateAllocation2 被拒后自己收尾退出——M09 的后果，不算 M12 FAIL；"-Keep 期间被结束"这条路径本次没测到
        LineWarn(KMP_M(12), "step=kill proc=%d pid=%lu exit=%lu note=children exited early: CreateAllocation2 refused in the child, "
                 "see M09; not killed, the kill-during-Keep path was not exercised", g_ao.Kill, (unsigned long)Pid[g_ao.Kill - 1],
                 (unsigned long)Code);
      } else if ((Code & ~KMP_CHILD_MASK_BITS) == KMP_CHILD_EXIT_MFAIL) {
        // 子进程带着自己的别的 M 的 FAIL 提前退出——与 CreateAllocation2 被拒的情形同口径记 WARN 并列出 M 号，失败由下面的
        // step=children_reported 汇总行归到那些 M 上（父进程 RESULT/退出码仍是 FAIL），不算 M12 FAIL
        char Ml[96];

        MMaskStr(Code & KMP_CHILD_MASK_BITS, Ml, sizeof(Ml));
        Mask[g_ao.Kill - 1] |= Code & KMP_CHILD_MASK_BITS;
        OwnFail++;
        LineWarn(KMP_M(12), "step=kill proc=%d pid=%lu exit=0x%lX note=the child exited before reaching -Keep with its own FAIL "
                 "lines in %s (see them; not an M12 failure); not killed, the kill-during-Keep path was not exercised", g_ao.Kill,
                 (unsigned long)Pid[g_ao.Kill - 1], (unsigned long)Code, Ml);
      } else {
        LineFail(KMP_M(12), "step=kill proc=%d pid=%lu exit=%lu note=the child exited before reaching -Keep (see its lines); not "
                 "killed", g_ao.Kill, (unsigned long)Pid[g_ao.Kill - 1], (unsigned long)Code);
      }
    } else {
      LineFail(KMP_M(12), "step=kill proc=%d pid=%lu wait=0x%lX note=the child did not reach -Keep within %u ms; terminating it",
               g_ao.Kill, (unsigned long)Pid[g_ao.Kill - 1], (unsigned long)Wr, KMP_KEEP_WAIT_MS);
      TerminateProcess(Proc[g_ao.Kill - 1], KMP_KILL_EXIT);
      Killed = 1;
    }
  }

  // 收：每个子进程最多等 KMP_CHILD_WAIT_MS；退出码 = 0（被结束的 = KMP_KILL_EXIT）
  for (I = 0; I < g_ao.Procs; I++) {
    DWORD Wr, Code = 0, Want;

    if (Proc[I] == NULL) {
      continue;
    }
    Wr = WaitForSingleObject(Proc[I], KMP_CHILD_WAIT_MS);
    if (Wr != WAIT_OBJECT_0) {
      LineFail(KMP_M(12), "step=reap proc=%d pid=%lu note=still running after %u ms (hung? see its last line); terminating it", I + 1,
               (unsigned long)Pid[I], KMP_CHILD_WAIT_MS);
      TerminateProcess(Proc[I], KMP_KILL_EXIT);
      WaitForSingleObject(Proc[I], 5000);
    }
    GetExitCodeProcess(Proc[I], &Code);
    Want = (Killed && I + 1 == g_ao.Kill) ? KMP_KILL_EXIT : 0u;
    if (Wr == WAIT_OBJECT_0 && Code == Want) {
      LinePass(KMP_M(12), "step=reap proc=%d pid=%lu exit=0x%lX want=0x%lX", I + 1, (unsigned long)Pid[I], (unsigned long)Code,
               (unsigned long)Want);
    } else if (Wr == WAIT_OBJECT_0 && Code == KMP_CHILD_EXIT_REFUSED) {
      Refused++;   // 只因 CreateAllocation2 被拒而 FAIL 的子进程：M12 记 INFO，失败归 M09（下面汇总一行）
      LineInfo(KMP_M(12), "step=reap proc=%d pid=%lu exit=0x%lX want=0x%lX note=children exited early: CreateAllocation2 refused in the "
               "child, see M09 (not an M12 failure)", I + 1, (unsigned long)Pid[I], (unsigned long)Code, (unsigned long)Want);
    } else if (Wr == WAIT_OBJECT_0 && (Code & ~KMP_CHILD_MASK_BITS) == KMP_CHILD_EXIT_MFAIL) {
      // 子进程自己的别的 M 有 FAIL——记 INFO 并列出 M 号（退出码的掩码段），不算 M12 FAIL；失败由下面的
      // step=children_reported 汇总行归到那些 M 上（父进程 RESULT/退出码仍是 FAIL）
      char Ml[96];

      MMaskStr(Code & KMP_CHILD_MASK_BITS, Ml, sizeof(Ml));
      Mask[I] |= Code & KMP_CHILD_MASK_BITS;
      OwnFail++;
      LineInfo(KMP_M(12), "step=reap proc=%d pid=%lu exit=0x%lX want=0x%lX note=the child reported its own FAIL lines in %s (see them; "
               "not an M12 failure)", I + 1, (unsigned long)Pid[I], (unsigned long)Code, (unsigned long)Want, Ml);
    } else if (Wr == WAIT_OBJECT_0) {
      LineFail(KMP_M(12), "step=reap proc=%d pid=%lu exit=0x%lX want=0x%lX note=%s", I + 1, (unsigned long)Pid[I],
               (unsigned long)Code, (unsigned long)Want, Code == 1u ? "the child reported FAIL lines (exit 1 without an M mask: "
               "an older kmtprobe exe?)" : "unexpected exit code");
    }
    CloseHandle(Proc[I]);
    Proc[I] = NULL;
  }
  for (I = 0; I < g_ao.Procs; I++) {
    if (Ev[I] != NULL) {
      CloseHandle(Ev[I]);
    }
  }
  if (Refused > 0) {
    // 子进程的失败仍要落到父进程的 RESULT / 退出码（板上脚本读的是父进程那行 RESULT），归 M09 而不是 M12
    LineFail(KMP_M(9), "step=children_create_allocation refused=%d of %d note=children exited early: CreateAllocation2 refused in %d "
             "child process(es), see their M09 lines; M12 kill/reap not judged for them", Refused, Started, Refused);
  }
  if (OwnFail > 0) {
    // 同上，但归子进程自己的 M——每个 M 一行汇总 FAIL（约定：汇总行用子进程的 M 号；被结束的那个子进程
    // 退出码固定 0xDEAD，拿不到它的掩码，它的 FAIL 由它自己的行体现）
    int M, I2;

    for (M = 0; M <= 21; M++) {
      uint32_t Bit = (M <= 20) ? (1u << M) : KMP_CHILD_MBIT_T4A;
      char     Pl[96];
      int      Pn = 0;

      Pl[0] = '\0';
      for (I2 = 0; I2 < g_ao.Procs; I2++) {
        if (Mask[I2] & Bit) {
          char One[12];

          snprintf(One, sizeof(One), "%s%d", Pn ? "," : "", I2 + 1);
          strncat(Pl, One, sizeof(Pl) - strlen(Pl) - 1);
          Pn++;
        }
      }
      if (Pn == 0) {
        continue;
      }
      if (M <= 19) {
        LineFail(KMP_M(M), "step=children_reported procs=%s note=children reported their own M%02d FAIL lines (see their lines); "
                 "M12 kill/reap not affected", Pl, M);
      } else {
        LineFail(KMP_M(0), "step=children_reported procs=%s note=children reported T4A FAIL lines (unexpected in alloc; see their "
                 "lines); M12 kill/reap not affected", Pl);
      }
    }
  }
  LineInfo(KMP_M(12), "step=children started=%d of %d killed=%d refused=%d ownfail=%d%s", Started, g_ao.Procs, Killed, Refused,
           OwnFail, (g_ao.Kill > 0 && !Killed) ? " note=the kill-during-Keep path was not exercised" : "");

  // 建毁平衡（M12，按对象计数判）：子进程全退出后，进程 / 分配对象 / 叶表 / 内核对象 / 设备平衡；DDI 调用次数只作
  // 观察（偏多 FAIL、偏少 WARN）
  if (Mon.Ok && MonSnapSettled(&Mon, &Before, &After, 1, &SettleMs)) {
    OBJD D;

    PrintDeltaAll("procs", &Before, &After);
    ObjDelta(&Before, &After, &D);
    PrintBalance("procs", &D, 1, Started, SettleMs);
  }
  CloseTarget(Mon.hAdapter, Mon.hDevice);
  return g_ao.DryRun ? 2 : 0;   // DryRun：INFO 结束；否则由 FAIL 行定（main 看 g_fail）
}

static int
CmdAlloc (void)
{
  PrintAllocPlan();
  if (g_ao.Procs > 0 && g_ao.Child == 0) {
    return CmdAllocParent();
  }
  return CmdAllocSingle();
}

// ---- walk：0xE02 走表子命令（M3/M4/M11） ----
// kmtprobe walk -Va <va>[,<va>…]：在本进程（新建的设备所属进程）的 GPU 地址空间里逐个走表，打印各级表 PA、描述符原值、
// 是否落 KMD 叶表、叶描述符属性（AttrIdx/SH/AP/XN）。注意 0xE02 走的是"创建 hDevice 的进程"的地址空间：新起的 kmtprobe 进程
// 自己没有映射，所以单独跑时多半只能看到内核预留区一侧（kmd_leaf_*、linked_mask），用户分配的走表请看 alloc 的自动走表。
// 只对认出是我们的适配器发（不给别人的 KMD 发私有 Escape）；管理级，要以管理员运行。
static uint64_t g_walkVa[KMP_MAX_SIZES];
static int      g_walkN;

static int
CmdWalk (void)
{
  AINFO            *Infos;
  ULONG             Count = 0;
  LUID              Luid;
  int               Ours = 0, Have, I, Ok = 1;
  D3DKMT_HANDLE     hAdapter = 0, hDevice = 0;
  rkgpu_pt_walk_out W;
  NTSTATUS          Nt;
  int32_t           Inner;
  const char       *Why;

  Have = AcquireTarget(KMP_M(3), &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  free(Infos);
  if (!Ours) {
    LineInfo(KMP_M(3), "step=walk skip=foreign note=not our adapter: no 0xE02 to a foreign KMD");
    return 2;
  }
  if (!OpenTarget(KMP_M(3), Luid, &hAdapter, &hDevice, 1)) {
    return 1;
  }
  LineInfo(KMP_M(3), "step=walk_plan n=%d elevated=%d note=walks the address space of this kmtprobe process (0xE02 uses the "
           "process that created hDevice); admin-level code", g_walkN, SelfElevated());
  for (I = 0; I < g_walkN; I++) {
    if (!WalkVa(hAdapter, hDevice, g_walkVa[I], &W, &Nt, &Inner, &Why)) {
      LineFail(KMP_M(3), "step=walk ctx=cli va=0x%llX nt=%s esc_status=%s note=0xE02 round trip failed: %s",
               (unsigned long long)g_walkVa[I], Ntx(Nt), Nts(Inner), Why);
      Ok = 0;
      continue;
    }
    PrintWalk("cli", 0, g_walkVa[I], &W, KMP_WALK_ANY, 0, -1);
    if (W.flags & RKGPU_PT_WALK_F_IN_RESV) {
      PrintWalkResv(0, &W, 0);
    } else if (I == 0 && W.resv_size != 0) {
      LineInfo(KMP_M(4), "step=walk_resv_hint resv=[0x%llX,+0x%llX) note=pass the reservation start with -Va to see the KMD "
               "leaf-table side", (unsigned long long)W.resv_start, (unsigned long long)W.resv_size);
    }
  }
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// -Va 的值：alloc = default|low|high；walk = 逗号分隔的 GPU VA 列表（十进制或 0x），最多 KMP_MAX_SIZES 个
static int
ParseWalkVas (const char *S)
{
  const char *P = S;
  int         N = 0;

  while (*P != '\0') {
    char              *End;
    unsigned long long V = strtoull(P, &End, 0);

    if (End == P || N >= KMP_MAX_SIZES || (*End != ',' && *End != '\0')) {
      return 0;
    }
    g_walkVa[N++] = V;
    P = End;
    if (*P == ',') {
      P++;
      if (*P == '\0') {
        return 0;
      }
    }
  }
  if (N == 0) {
    return 0;
  }
  g_walkN = N;
  return 1;
}

// ---- scanseg：光圈段（段 1）的 F_SCANOUT_TEST 测试分配 ------------------------------------------------
// 判据行（T4B-M13～M19）：
//   M13 0xE03 预读：光圈基址/大小、已映射字节、MAP/UNMAP/故障计数、最近一次测试分配段号与段内地址；
//       光圈大小 0（vop_mmu 未就绪、光圈段不可用）只打 INFO，不记 FAIL。
//   M14 分页队列 + CreateAllocation2：8 MiB，私有标志 F_SCANOUT_TEST（KMD 只放光圈段，AccessedPhysically +
//       ExplicitResidencyNotification）；驻留即映射：MakeResident 成功后就有一条 MAP_APERTURE_SEGMENT。
//   M15 驻留后复读 0xE03：MapCount 比预读多 1；TestAllocSeg = 1；TestAllocAddr 4 KiB 对齐且
//       [addr, addr+8 MiB) 落在光圈内（段内偏移，光圈起点在 ApertureBase）。
//   M16 Lock2 全 8 MiB 写样式、读回，Unlock 后重锁再比对；Evict 换出、MakeResident 换入，再读回同一组样式。
//   M17 换入后复读 0xE03：UnmapCount、MapCount 各比 M15 那次多 1。
//   M18/M19 销毁分配、分页队列。
// "连续"的判据：VidMm 把一个分配整体放进光圈段，[TestAllocAddr, +8 MiB) 就是一段连续偏移；Lock2 覆盖并写读整段
// 则证明 CPU 映射也完整。工具不逐页走表：0xE02 要管理员，且这里只需要 0xE03 的段号与段内地址两个字段。

#define KMP_TEST_BYTES      (8ull << 20)      // 8 MiB 测试分配
#define KMP_APERTURE_SEG    1u                // RKG_SEG_APERTURE（driver/vopmmu.h；工具不引内核头）
#define KMP_TEST_PAGE       0x1000ull         // 段与页表项都按 4 KiB
#define KMP_TEST_SEED       0x5EA11u          // 固定种子：板上抓回的日志可以复核

// 只读核对（与 ScanSegPatternCheck 的第二段相同）：Lock2 → 逐字比对样式 → Unlock2。
// 用于 Unlock 后重锁，以及换出再换入之后。返回 1 = 全对。
static int
ScanSegReadCheck (int Item, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hAlloc, uint64_t Bytes, const char *Step)
{
  D3DKMT_LOCK2             L;
  D3DKMT_UNLOCK2           U;
  NTSTATUS                 Nt;
  volatile uint32_t       *P;
  SIZE_T                   Words = (SIZE_T)(Bytes / 4u), J, Bad = 0, FirstBad = 0;
  int                      Fault = 0;
  DWORD                    Code = 0;

  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    LineFail(Item, "step=%s_lock2 nt=%s pdata=%p note=Lock2 failed", Step, Ktx(Nt), L.pData);
    return 0;
  }
  P = (volatile uint32_t *)L.pData;
  __try {
    for (J = 0; J < Words; J++) {
      if (P[J] != KmpPattern(J, KMP_TEST_SEED)) {
        if (Bad == 0) {
          FirstBad = J * 4u;
        }
        Bad++;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Fault = 1;
    Code = GetExceptionCode();
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Fault) {
    LineFail(Item, "step=%s_compare exception=0x%08lX cpu_va=%p note=CPU access to the Lock2 view faulted", Step,
             (unsigned long)Code, L.pData);
    return 0;
  }
  if (Bad != 0) {
    LineFail(Item, "step=%s_compare bytes=%llu mismatched_words=%zu first_bad=%zu note=the pattern did not survive", Step,
             (unsigned long long)Bytes, (size_t)Bad, (size_t)FirstBad);
    return 0;
  }
  LinePass(Item, "step=%s_compare bytes=%llu match=1", Step, (unsigned long long)Bytes);
  if (Nt != 0) {
    LineFail(Item, "step=%s_unlock2 nt=%s", Step, Ktx(Nt));
    return 0;
  }
  return 1;
}

// Lock2 全量写样式读回：同一映射里写完再读，Unlock 后重新 Lock2 再比对，证明映射覆盖整个分配且内容留在分配里。
// CPU 访问包在 SEH 里：映射比请求小或不可写时记 FAIL，不崩。返回 1 = 全对。
static int
ScanSegPatternCheck (int Item, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hAlloc, uint64_t Bytes)
{
  D3DKMT_LOCK2             L;
  D3DKMT_UNLOCK2           U;
  MEMORY_BASIC_INFORMATION Mbi;
  NTSTATUS                 Nt;
  volatile uint32_t       *P;
  SIZE_T                   Words = (SIZE_T)(Bytes / 4u), J, Bad, FirstBad;
  int                      Fault, Ok = 1;
  DWORD                    Code;

  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    LineFail(Item, "step=lock2 nt=%s pdata=%p note=Lock2 failed (no CPU view of the test allocation)", Ktx(Nt), L.pData);
    return 0;
  }
  memset(&Mbi, 0, sizeof(Mbi));
  if (VirtualQuery(L.pData, &Mbi, sizeof(Mbi)) == 0 || Mbi.RegionSize < (SIZE_T)Bytes) {
    LineFail(Item, "step=lock2_region cpu_va=%p region=%zu want=%llu note=the CPU view does not cover the whole test allocation",
             L.pData, Mbi.RegionSize, (unsigned long long)Bytes);
    Ok = 0;
  } else {
    LinePass(Item, "step=lock2 cpu_va=%p region=%zu want=%llu protect=0x%lX(base=0x%lX writecombine=%u)",
             L.pData, (size_t)Mbi.RegionSize, (unsigned long long)Bytes, (unsigned long)Mbi.Protect,
             (unsigned long)(Mbi.Protect & 0xFFu), (Mbi.Protect & PAGE_WRITECOMBINE) ? 1u : 0u);
  }
  P = (volatile uint32_t *)L.pData;
  if (Ok) {
    Bad = 0;
    FirstBad = 0;
    Fault = 0;
    Code = 0;
    __try {
      for (J = 0; J < Words; J++) {
        P[J] = KmpPattern(J, KMP_TEST_SEED);
      }
      for (J = 0; J < Words; J++) {
        if (P[J] != KmpPattern(J, KMP_TEST_SEED)) {
          if (Bad == 0) {
            FirstBad = J * 4u;
          }
          Bad++;
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Fault = 1;
      Code = GetExceptionCode();
    }
    if (Fault) {
      LineFail(Item, "step=lock2_rw exception=0x%08lX cpu_va=%p bytes=%llu note=CPU access to the Lock2 view faulted",
               (unsigned long)Code, L.pData, (unsigned long long)Bytes);
      Ok = 0;
    } else if (Bad != 0) {
      LineFail(Item, "step=lock2_rw bytes=%llu words=%zu mismatched_words=%zu first_bad=%zu note=write then read in the same "
               "mapping did not match", (unsigned long long)Bytes, (size_t)Words, (size_t)Bad, (size_t)FirstBad);
      Ok = 0;
    } else {
      LinePass(Item, "step=lock2_rw bytes=%llu words=%zu match=1", (unsigned long long)Bytes, (size_t)Words);
    }
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Nt != 0) {
    LineFail(Item, "step=unlock2 nt=%s", Ktx(Nt));
    return 0;
  }
  LinePass(Item, "step=unlock2 nt=%s", Ktx(Nt));
  if (!Ok) {
    return 0;
  }
  return ScanSegReadCheck(Item, hDevice, hAlloc, Bytes, "relock2");
}

// M16：把测试分配从光圈段换出，再换入。D3DKMTEvict 不回分页 fence（SDK d3dkmthk.h），
// 紧接的 MakeResident 把它排进分页队列，等这一条 fence 就覆盖两步。
// 返回 1 = 成功；0 = 失败；-1 = 分页提交挂住（不要收尾）。
static int
ScanSegEvictReload (int Item, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hQueue, D3DKMT_HANDLE hSync,
                    volatile UINT64 *FenceCpu, D3DKMT_HANDLE hAlloc)
{
  D3DKMT_EVICT        Ev;
  D3DDDI_MAKERESIDENT Mr;
  NTSTATUS            Nt;
  int                 W;

  memset(&Ev, 0, sizeof(Ev));
  Ev.hDevice = hDevice;
  Ev.NumAllocations = 1;
  Ev.AllocationList = &hAlloc;
  Ev.Flags.Value = 0;                                // 不设 EvictOnlyIfNecessary：无条件换出
  Nt = D3DKMTEvict(&Ev);
  if (Nt != 0) {
    LineFail(Item, "step=evict nt=%s note=D3DKMTEvict refused: the probe cannot force the aperture (segment 1) eviction", Ktx(Nt));
    return 0;
  }
  LinePass(Item, "step=evict nt=%s bytes_to_trim=%llu note=the test allocation leaves the aperture segment (segment 1) for system memory",
           Ktx(Nt), (unsigned long long)Ev.NumBytesToTrim);

  memset(&Mr, 0, sizeof(Mr));
  Mr.hPagingQueue = hQueue;
  Mr.NumAllocations = 1;
  Mr.AllocationList = &hAlloc;
  Nt = D3DKMTMakeResident(&Mr);
  if (!KtOk(Nt)) {
    LineFail(Item, "step=make_resident_again nt=%s num_out=%u bytes_to_trim=%llu", Ktx(Nt), Mr.NumAllocations,
             (unsigned long long)Mr.NumBytesToTrim);
    return 0;
  }
  LinePass(Item, "step=make_resident_again nt=%s num_out=%u fence=%llu", Ktx(Nt), Mr.NumAllocations,
           (unsigned long long)Mr.PagingFenceValue);
  W = WaitPagingFence("scanseg_evict", 0, hDevice, hSync, FenceCpu, Mr.PagingFenceValue);
  return W;
}

// M14/M15：建一个 8 MiB 的 F_SCANOUT_TEST 分配并等它驻留。
// 返回 1 = 成功，0 = 失败（*hAllocOut 可能是刚建好的分配，调用者负责销毁），-1 = 分页提交挂住（不要收尾）。
static int
ScanSegCreateResident (int CreateItem, int ResidentItem, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hQueue,
                       D3DKMT_HANDLE hSync, volatile UINT64 *FenceCpu, const char *Step, D3DKMT_HANDLE *hAllocOut)
{
  D3DKMT_CREATEALLOCATION Ca;
  D3DDDI_ALLOCATIONINFO2  Ai;
  RKG_ALLOC_PRIV2         Priv;
  D3DDDI_MAKERESIDENT     Mr;
  NTSTATUS                Nt;
  D3DKMT_HANDLE           hAlloc;
  int                     W;

  *hAllocOut = 0;
  // 固定填 F_SCANOUT_TEST：本命令只验证光圈段的测试分配，不读 alloc 的 -Flags/-Prot/-Va。
  memset(&Priv, 0, sizeof(Priv));
  Priv.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  Priv.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  Priv.Base.Flags = RKG_ALLOC_PRIV_F_SCANOUT_TEST;
  Priv.Base.Label = ((uint64_t)GetCurrentProcessId() << 32);
  Priv.Size = KMP_TEST_BYTES;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &Priv;
  Ai.PrivateDriverDataSize = (UINT)sizeof(Priv);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2(&Ca);
  if (Nt != 0 || Ai.hAllocation == 0) {
    LineFail(CreateItem, "step=%s size=%llu priv_bytes=%u priv_flags=0x%04X nt=%s halloc=0x%X note=CreateAllocation2 "
             "refused (the KMD accepts F_SCANOUT_TEST only while the aperture segment exists)", Step,
             (unsigned long long)KMP_TEST_BYTES, (unsigned)sizeof(Priv), Priv.Base.Flags, Ktx(Nt), Ai.hAllocation);
    return 0;
  }
  hAlloc = Ai.hAllocation;
  *hAllocOut = hAlloc;
  LinePass(CreateItem, "step=%s size=%llu priv_bytes=%u priv_flags=0x%04X nt=%s halloc=0x%X gpu_va_out=0x%llX", Step,
           (unsigned long long)KMP_TEST_BYTES, (unsigned)sizeof(Priv), Priv.Base.Flags, Ktx(Nt), hAlloc,
           (unsigned long long)Ai.GpuVirtualAddress);

  memset(&Mr, 0, sizeof(Mr));
  Mr.hPagingQueue = hQueue;
  Mr.NumAllocations = 1;
  Mr.AllocationList = &hAlloc;
  Nt = D3DKMTMakeResident(&Mr);
  if (!KtOk(Nt)) {
    LineFail(ResidentItem, "step=make_resident nt=%s num_out=%u bytes_to_trim=%llu", Ktx(Nt), Mr.NumAllocations,
             (unsigned long long)Mr.NumBytesToTrim);
    return 0;
  }
  LinePass(ResidentItem, "step=make_resident nt=%s num_out=%u fence=%llu", Ktx(Nt), Mr.NumAllocations,
           (unsigned long long)Mr.PagingFenceValue);
  W = WaitPagingFence("scanseg_resident", 0, hDevice, hSync, FenceCpu, Mr.PagingFenceValue);
  if (W <= 0) {
    return W;                    // -1 = 挂住（不再收尾）；0 = 超时（分配还在，调用者销毁）
  }
  return 1;
}

// M18：销毁一个分配并记一行。返回 1 = 成功。
static int
ScanSegDestroy (int Item, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hAlloc, const char *Step)
{
  D3DKMT_DESTROYALLOCATION2 Da;
  NTSTATUS                  Nt;

  memset(&Da, 0, sizeof(Da));
  Da.hDevice = hDevice;
  Da.phAllocationList = &hAlloc;
  Da.AllocationCount = 1;
  Nt = D3DKMTDestroyAllocation2(&Da);
  if (Nt != 0) {
    LineFail(Item, "step=%s halloc=0x%X nt=%s", Step, hAlloc, Ktx(Nt));
    return 0;
  }
  LinePass(Item, "step=%s halloc=0x%X nt=%s", Step, hAlloc, Ktx(Nt));
  return 1;
}

static int
CmdScanSeg (void)
{
  AINFO                     *Infos;
  ULONG                      Count = 0;
  LUID                       Luid;
  int                        Ours = 0, Have, Ok = 1, W, Ret = 0;
  D3DKMT_HANDLE              hAdapter = 0, hDevice = 0, hQueue = 0, hSync = 0, hAlloc = 0;
  D3DKMT_CREATEPAGINGQUEUE   Pq;
  rkgpu_disp_state           Ds0, Ds1, Ds2;
  NTSTATUS                   Nt;
  int32_t                    Inner = 0;
  const char                *Why;
  volatile UINT64           *FenceCpu = NULL;
  uint64_t                   End;
  int                        InAperture;

  memset(&Ds0, 0, sizeof(Ds0));
  memset(&Ds1, 0, sizeof(Ds1));
  memset(&Ds2, 0, sizeof(Ds2));
  Have = AcquireTarget(KMP_M(0), &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  free(Infos);
  if (!Ours) {
    LineInfo(KMP_M(1), "step=scanseg skip=foreign note=0xE03 belongs to our KMD; a foreign adapter has no aperture segment");
    return 2;
  }
  if (!OpenTarget(KMP_M(1), Luid, &hAdapter, &hDevice, 1)) {
    return 1;
  }

  // M13：预读 0xE03。光圈大小 0 是 vop_mmu 未就绪、光圈段不可用的降级路径，只打 INFO，不记 FAIL。
  if (!ReadDispState(KMP_M(13), hAdapter, hDevice, &Ds0, &Nt, &Inner, &Why)) {
    LineFail(KMP_M(13), "step=disp_state nt=%s esc_status=%s note=0xE03 round trip failed: %s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
    goto Close;
  }
  LinePass(KMP_M(13), "step=disp_state size=%u version=%u gpu_display=%u aperture_base=0x%llX aperture_size=0x%llX mapped=%llu "
           "map=%llu unmap=%llu faults=%llu test_alloc_seg=%u test_alloc_addr=0x%llX", Ds0.Size, Ds0.Version, Ds0.GpuDisplay,
           (unsigned long long)Ds0.ApertureBase, (unsigned long long)Ds0.ApertureSize, (unsigned long long)Ds0.MappedBytes,
           (unsigned long long)Ds0.MapCount, (unsigned long long)Ds0.UnmapCount, (unsigned long long)Ds0.FaultCount,
           Ds0.TestAllocSeg, (unsigned long long)Ds0.TestAllocAddr);
  if (Ds0.ApertureSize == 0) {
    LineInfo(KMP_M(13), "step=aperture state=none note=vop_mmu not ready: aperture segment unavailable; no test allocation; "
             "this is the documented fallback and ends with pass=0 skip=1");
    Ret = 2;
    goto Close;
  }

  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0) {
    LineFail(KMP_M(14), "step=create_paging_queue nt=%s note=MakeResident needs a paging queue", Ktx(Nt));
    Ok = 0;
    goto Close;
  }
  hQueue = Pq.hPagingQueue;
  hSync = Pq.hSyncObject;
  FenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;
  LinePass(KMP_M(14), "step=create_paging_queue nt=%s hqueue=0x%X hsync=0x%X cpu_fence=%llu", Ktx(Nt), hQueue, hSync,
           FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull);

  // M14/M15：固定填 F_SCANOUT_TEST，不读 alloc 的 -Flags/-Prot/-Va：本命令只验证光圈段的测试分配。
  W = ScanSegCreateResident(KMP_M(14), KMP_M(15), hDevice, hQueue, hSync, FenceCpu, "create_allocation", &hAlloc);
  if (W < 0) {
    // 分页提交挂住：与 alloc 同法不再收尾（销毁也可能挂），进程退出时由 dxgkrnl 清
    Ret = 1;
    goto Close;
  }
  if (W == 0) {
    Ok = 0;
    goto Destroy;
  }

  // M15：驻留即映射。复读 0xE03：MapCount 比预读多 1；段号 1；段内地址落在光圈内。
  if (!ReadDispState(KMP_M(15), hAdapter, hDevice, &Ds1, &Nt, &Inner, &Why)) {
    LineFail(KMP_M(15), "step=disp_state nt=%s esc_status=%s note=second 0xE03 round trip failed: %s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
    goto Destroy;
  }
  if (Ds1.MapCount != Ds0.MapCount + 1) {
    LineFail(KMP_M(15), "step=map_count before=%llu after=%llu delta=%lld note=resident maps one aperture segment: want map +1",
             (unsigned long long)Ds0.MapCount, (unsigned long long)Ds1.MapCount,
             (long long)(Ds1.MapCount - Ds0.MapCount));
    Ok = 0;
  }
  End = Ds1.TestAllocAddr + KMP_TEST_BYTES;
  InAperture = (Ds1.TestAllocSeg == KMP_APERTURE_SEG) && ((Ds1.TestAllocAddr & (KMP_TEST_PAGE - 1u)) == 0) &&
               Ds1.TestAllocAddr < Ds1.ApertureSize && KMP_TEST_BYTES <= Ds1.ApertureSize - Ds1.TestAllocAddr;
  if (Ds1.TestAllocSeg == 0) {
    LineFail(KMP_M(15), "step=test_alloc seg=0 addr=0x%llX note=0xE03 recorded no test allocation after MakeResident "
             "(NOTIFY_RESIDENCY did not run or did not record the segment)", (unsigned long long)Ds1.TestAllocAddr);
    Ok = 0;
  } else if (!InAperture) {
    LineFail(KMP_M(15), "step=test_alloc seg=%u addr=0x%llX end=0x%llX aperture_size=0x%llX note=want segment %u and a 4 KiB "
             "aligned range inside the aperture", Ds1.TestAllocSeg, (unsigned long long)Ds1.TestAllocAddr,
             (unsigned long long)End, (unsigned long long)Ds1.ApertureSize, KMP_APERTURE_SEG);
    Ok = 0;
  } else {
    LinePass(KMP_M(15), "step=test_alloc seg=%u addr=0x%llX end=0x%llX aperture_size=0x%llX in_aperture=1 aligned=1 contiguous=1",
             Ds1.TestAllocSeg, (unsigned long long)Ds1.TestAllocAddr, (unsigned long long)End,
             (unsigned long long)Ds1.ApertureSize);
  }

  if (!ScanSegPatternCheck(KMP_M(16), hDevice, hAlloc, KMP_TEST_BYTES)) {
    Ok = 0;
  }

  // M16：换出再换入，读回同一组样式。
  W = ScanSegEvictReload(KMP_M(16), hDevice, hQueue, hSync, FenceCpu, hAlloc);
  if (W < 0) {
    Ret = 1;                                         // 分页提交挂住：不销毁，进程退出时由 dxgkrnl 清
    goto Close;
  }
  if (W == 0) {
    Ok = 0;
  } else if (!ScanSegReadCheck(KMP_M(16), hDevice, hAlloc, KMP_TEST_BYTES, "evict_reload")) {
    Ok = 0;
  }

  // M17：换入后复读 0xE03：UNMAP、MAP 各比 M15 那次多 1。
  if (!ReadDispState(KMP_M(17), hAdapter, hDevice, &Ds2, &Nt, &Inner, &Why)) {
    LineFail(KMP_M(17), "step=disp_state nt=%s esc_status=%s note=third 0xE03 round trip failed: %s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
    goto Destroy;
  }
  if (Ds2.UnmapCount != Ds1.UnmapCount + 1) {
    LineFail(KMP_M(17), "step=unmap_count before=%llu after=%llu delta=%lld note=evict unmaps one aperture segment: want "
             "unmap +1", (unsigned long long)Ds1.UnmapCount, (unsigned long long)Ds2.UnmapCount,
             (long long)(Ds2.UnmapCount - Ds1.UnmapCount));
    Ok = 0;
  }
  if (Ds2.MapCount != Ds1.MapCount + 1) {
    LineFail(KMP_M(17), "step=map_count before=%llu after=%llu delta=%lld note=reload maps one aperture segment: want map +1",
             (unsigned long long)Ds1.MapCount, (unsigned long long)Ds2.MapCount,
             (long long)(Ds2.MapCount - Ds1.MapCount));
    Ok = 0;
  }
  LineInfo(KMP_M(17), "step=test_alloc after_reload seg=%u addr=0x%llX faults=%llu", Ds2.TestAllocSeg,
           (unsigned long long)Ds2.TestAllocAddr, (unsigned long long)Ds2.FaultCount);

Destroy:
  if (hAlloc != 0) {
    if (!ScanSegDestroy(KMP_M(18), hDevice, hAlloc, "destroy_allocation")) {
      Ok = 0;
    }
    hAlloc = 0;
  }
  if (hQueue != 0) {
    D3DDDI_DESTROYPAGINGQUEUE Dq;

    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = hQueue;
    Nt = D3DKMTDestroyPagingQueue(&Dq);
    if (Nt != 0) {
      LineFail(KMP_M(19), "step=destroy_paging_queue nt=%s", Ktx(Nt));
      Ok = 0;
    } else {
      LinePass(KMP_M(19), "step=destroy_paging_queue nt=%s", Ktx(Nt));
    }
    hQueue = 0;
  }

Close:
  CloseTarget(hAdapter, hDevice);
  if (Ret != 0) {
    return Ret;
  }
  return Ok ? 0 : 1;
}

// ---- heap：0xC0B TILER_HEAP_CREATE / 0xC0C TILER_HEAP_DESTROY 子命令 --------------------------------
// 骨架照 walk/escctx：AcquireTarget → OpenTarget（建设备：渲染级码要 hDevice）→ 判据 → CloseTarget。
// 进程定位在 KMD 侧做（hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS.Vm），工具只发信封；create 参数固定
// {vm_id 0, initial_chunk_count 2, chunk_size 2 MiB, max_chunks 4, target_in_flight 1}（vm_id 由调用方填 0）。
// 判据行编号（T4B-H<nn>）：
//   H00 计划 / 准备 / 收尾（-DryRun 只打计划，不开适配器）
//   H01 create#1：信封 status 0、handle < KMP_HEAP_MAX_HANDLES、tiler_heap_ctx_gpu_va 与 first_heap_chunk_gpu_va
//       都落在本进程的内核预留区（区间优先用 0xE02 读回的 resv_start/resv_size；非管理员时退回固定期望
//       [0x200000, +256 MiB)，行里注明）
//   H02 0xE02 走表 ctx / chunk 两个 VA（管理级，非管理员降 INFO 不判）：F_IN_RESV + KMD 叶描述符低 2 位 0b11——
//       heap 的内存就映射在 KMD 叶表里；F_MAPPED / F_KMD_LEAF 还要 VidMm 上级表链（本进程没建过用户映射时不通），
//       打观察不判
//   H03 create#2（handle 不同于 #1，xa_alloc 取最小空位）→ destroy#1（status 0）→ 再 destroy#1（EINVAL）
//   H04 DEVICE_INFO(0xC80) kernel_bo_bytes 四点：create#1 后增量 ≥ 2×2 MiB + 池 ctx（8 KiB）、create#2 后再
//       ≥ 2×2 MiB、两个 heap 都 destroy 后回到起点（余量 ≤ 池 ctx：池随 VM 活着，进程未销毁不拆）
//   H05 0xE01：kobj_map 差值非 0，且 == kobj_unmap 差值或恰好多 1（多的 1 = heap 池上下文页，随 VM/进程拆除，
//       与 H04 d_after_destroy 允许的 8192 B 同口径；板上实测 5/4）；leaf_alloc/leaf_free 是进程级计数
//       （CreateProcess 一次性分配），本进程内差值恒 0，打观察
//   H06 错误路径：max_chunks=0 → EINVAL；chunk_size 非 4 KiB 对齐 → EINVAL
//       照 panthor 只查页对齐 + [128 KiB, 8 MiB]，3 MiB 这类非 2 的幂会成功，按现有校验口径改用非页对齐值，22a 报告）；
//       vm_id ≠ 0 → EINVAL（调用方必须填 0）
#define KMP_HEAP_MAX_HANDLES  128u        // = JS_HEAP_MAX_PER_POOL（driver/jobseq.h；，见 22a 报告）
#define KMP_HEAP_CHUNK        (2u << 20)  // 2 MiB
#define KMP_HEAP_INITIAL      2u
#define KMP_HEAP_MAX_CHUNKS   4u
#define KMP_HEAP_TARGET       1u
#define KMP_HEAP_CTX_BYTES    8192u       // 池 ctx BO：128 heap × 64 B stride 取整到页 = 8 KiB（heap.c RkgHeapPoolCreate）

// 0xC0B 发一次。返回 1 = 通道 0 且信封原样（出参读进 *Out；真结果在 *Inner）
static int
HeapEscCreate (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t VmId, uint32_t Initial, uint32_t ChunkSize,
            uint32_t MaxChunks, uint32_t Target, struct rkgpu_panthor_tiler_heap_create *Out, NTSTATUS *Nt, int32_t *Inner)
{
  uint32_t Total;
  uint8_t *Buf = EscAlloc(RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE, 0, 0, &Total);
  struct rkgpu_panthor_tiler_heap_create *Args;
  int Ok = 0;

  *Inner = 0;
  memset(Out, 0, sizeof(*Out));
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    return 0;
  }
  Args = (struct rkgpu_panthor_tiler_heap_create *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  Args->vm_id = VmId;
  Args->initial_chunk_count = Initial;
  Args->chunk_size = ChunkSize;
  Args->max_chunks = MaxChunks;
  Args->target_in_flight = Target;
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE, Buf, Total, Inner, NULL);
  if (*Nt == 0 && CheckEnvelope(KMP_H(1), (rkgpu_esc_hdr *)Buf, Total, RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE)) {
    memcpy(Out, Args, sizeof(*Out));
    Ok = 1;
  }
  free(Buf);
  return Ok;
}

// 0xC0C 发一次（INPLACE 8 B）。返回 1 = 通道 0 且信封原样；真结果在 *Inner
static int
HeapEscDestroy (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t Handle, NTSTATUS *Nt, int32_t *Inner)
{
  uint32_t Total;
  uint8_t *Buf = EscAlloc(RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY, 0, 0, &Total);
  struct rkgpu_panthor_tiler_heap_destroy *Args;
  int Ok = 0;

  *Inner = 0;
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    return 0;
  }
  Args = (struct rkgpu_panthor_tiler_heap_destroy *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  Args->handle = Handle;
  Args->pad = 0;
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY, Buf, Total, Inner, NULL);
  if (*Nt == 0 && CheckEnvelope(KMP_H(3), (rkgpu_esc_hdr *)Buf, Total, RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY)) {
    Ok = 1;
  }
  free(Buf);
  return Ok;
}

// 0xC80 DEVICE_INFO 读一次（渲染级 INPLACE 176）。返回 1 = 拿到出参
static int
ReadDeviceInfo (int Item, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, struct rkgpu_device_info *Out, NTSTATUS *Nt,
                int32_t *Inner, const char **Why)
{
  uint32_t Total;
  uint8_t *Buf = EscAlloc(RKGPU_ESC_DEVICE_INFO, 0, 0, &Total);
  rkgpu_esc_hdr *H;
  int Ok = 0;

  *Why = "";
  *Inner = 0;
  memset(Out, 0, sizeof(*Out));
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    *Why = "out of memory";
    return 0;
  }
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DEVICE_INFO, Buf, Total, Inner, NULL);
  H = (rkgpu_esc_hdr *)Buf;
  if (*Nt != 0) {
    *Why = ChannelHint(*Nt);
  } else if (*Inner != 0) {
    *Why = StatusHint(RKGPU_ESC_DEVICE_INFO, *Inner);
  } else if (!CheckEnvelope(Item, H, Total, RKGPU_ESC_DEVICE_INFO)) {
    *Why = "envelope mismatch";
  } else {
    memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*Out));
    Ok = 1;
  }
  free(Buf);
  return Ok;
}

// H02：对一个 heap 的 GPU VA 走一次表。判 F_IN_RESV + KMD 叶描述符有效；返回 1 = PASS 或已降级 INFO，0 = FAIL
static int
HeapWalkVa (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, const char *What, uint64_t Va, int Degraded)
{
  rkgpu_pt_walk_out W;
  NTSTATUS Nt;
  int32_t Inner;
  const char *Why;

  if (!WalkVa(hAdapter, hDevice, Va, &W, &Nt, &Inner, &Why)) {
    if (Degraded) {
      LineInfo(KMP_H(2), "step=walk_%s va=0x%llX note=admin-level 0xE02 unavailable (not elevated); not judged",
               What, (unsigned long long)Va);
      return 1;
    }
    LineFail(KMP_H(2), "step=walk_%s va=0x%llX nt=%s esc_status=%s note=0xE02 round trip failed: %s",
             What, (unsigned long long)Va, Ntx(Nt), Nts(Inner), Why);
    return 0;
  }
  if ((W.flags & RKGPU_PT_WALK_F_IN_RESV) != 0 && (W.kmd_leaf_pte & KMP_LPAE_TYPE_MASK) == KMP_LPAE_TABLE) {
    LinePass(KMP_H(2), "step=walk_%s va=0x%llX levels=%u flags=0x%X(%s) kmd_leaf_pa=0x%llX kmd_leaf_pte=0x%llX out_pa=0x%llX "
             "note=KMD leaf PTE is a valid page descriptor (heap memory mapped in this process's KMD leaf-table reservation)",
             What, (unsigned long long)Va, W.levels, W.flags, WalkFlagStr(W.flags), (unsigned long long)W.kmd_leaf_pa,
             (unsigned long long)W.kmd_leaf_pte, (unsigned long long)W.out_pa);
    return 1;
  }
  LineFail(KMP_H(2), "step=walk_%s va=0x%llX levels=%u flags=0x%X(%s) kmd_leaf_pa=0x%llX kmd_leaf_pte=0x%llX out_pa=0x%llX "
           "note=not in the reservation, or the KMD leaf PTE is not a valid page descriptor",
           What, (unsigned long long)Va, W.levels, W.flags, WalkFlagStr(W.flags), (unsigned long long)W.kmd_leaf_pa,
           (unsigned long long)W.kmd_leaf_pte, (unsigned long long)W.out_pa);
  return 0;
}

static int
CmdHeap (void)
{
  AINFO                                     *Infos;
  ULONG                                      Count = 0;
  LUID                                       Luid;
  int                                        Ours = 0, Have, Ok = 1, ResvKnown = 0, WalkDegraded = 0;
  D3DKMT_HANDLE                              hAdapter = 0, hDevice = 0;
  struct rkgpu_panthor_tiler_heap_create     C1, C2;
  struct rkgpu_device_info                   Base, Aft1, Aft2, AftD;
  rkgpu_diag_counters                        Before, After;
  rkgpu_pt_walk_out                          W;
  uint64_t                                   ResvStart = 0x200000ull, ResvSize = (256ull << 20);
  NTSTATUS                                   Nt;
  int32_t                                    Inner;
  const char                                *Why;
  int64_t                                    D1, D2, Dd;
  uint32_t                                   dKMap, dKUnmap;

  LineInfo(KMP_H(0), "step=heap_plan create={vm_id 0, initial_chunk_count %u, chunk_size 0x%X, max_chunks %u, "
           "target_in_flight %u} steps=0xE02-walk(ctx,chunk) 0xC80-device_info 0xE01-counters dry_run=%d elevated=%d "
           "note=handle = per-process heap id (< %u); the KMD locates the process via hDevice",
           KMP_HEAP_INITIAL, KMP_HEAP_CHUNK, KMP_HEAP_MAX_CHUNKS, KMP_HEAP_TARGET, g_ao.DryRun, SelfElevated(),
           KMP_HEAP_MAX_HANDLES);
  if (g_ao.DryRun) {
    return 2;                                           // 只打印计划，INFO 结束（main 换算退出码 0）
  }
  Have = AcquireTarget(KMP_H(0), &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  free(Infos);
  if (!Ours) {
    LineInfo(KMP_H(0), "step=heap skip=foreign note=not our adapter: no 0xC0B/0xC0C to a foreign KMD");
    return 2;
  }
  if (!OpenTarget(KMP_H(0), Luid, &hAdapter, &hDevice, 1)) {
    return 1;
  }

  // 基线：0xE01 计数 + 0xC80 kernel_bo_bytes
  memset(&Before, 0, sizeof(Before));
  if (!ReadCounters(KMP_H(0), hAdapter, hDevice, &Before, &Nt, &Inner, &Why)) {
    LineFail(KMP_H(0), "step=counters_before nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner), Why);
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  if (!ReadDeviceInfo(KMP_H(4), hAdapter, hDevice, &Base, &Nt, &Inner, &Why)) {
    LineFail(KMP_H(4), "step=device_info_before nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner), Why);
    CloseTarget(hAdapter, hDevice);
    return 1;
  }

  // 本进程的内核预留区区间：0xE02 任意 VA 都带回 resv_start/resv_size（管理级；非管理员 → WalkDegraded，走表段降 INFO）
  if (WalkVa(hAdapter, hDevice, 0x200000ull, &W, &Nt, &Inner, &Why)) {
    if (W.resv_size != 0) {
      ResvStart = W.resv_start;
      ResvSize = W.resv_size;
      ResvKnown = 1;
    }
  } else if (Nt == 0 && (ULONG)Inner == (ULONG)RKGPU_ST_EACCES) {
    WalkDegraded = 1;
  }
  LineInfo(KMP_H(1), "step=resv resv=[0x%llX,+0x%llX) source=%s note=%s", (unsigned long long)ResvStart,
           (unsigned long long)ResvSize, ResvKnown ? "0xE02" : "fixed",
           WalkDegraded ? "0xE02 needs an elevated administrator; fixed expectation [0x200000,+256 MiB) used" :
                          "this kmtprobe process's KMD leaf-table reservation (256 MiB)");

  // H01：create#1
  if (!HeapEscCreate(hAdapter, hDevice, 0, KMP_HEAP_INITIAL, KMP_HEAP_CHUNK, KMP_HEAP_MAX_CHUNKS, KMP_HEAP_TARGET, &C1, &Nt,
                  &Inner) || Inner != 0) {
    LineFail(KMP_H(1), "step=create1 nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner),
             StatusHint(RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE, Inner));
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  if (C1.handle < KMP_HEAP_MAX_HANDLES && C1.tiler_heap_ctx_gpu_va >= ResvStart &&
      C1.tiler_heap_ctx_gpu_va < ResvStart + ResvSize && C1.first_heap_chunk_gpu_va >= ResvStart &&
      C1.first_heap_chunk_gpu_va < ResvStart + ResvSize) {
    LinePass(KMP_H(1), "step=create1 handle=%u ctx=%s chunk=%s note=handle is a per-process heap id; both VAs inside "
             "the reservation", C1.handle, U64x(C1.tiler_heap_ctx_gpu_va), U64x(C1.first_heap_chunk_gpu_va));
  } else {
    LineFail(KMP_H(1), "step=create1 handle=%u want<%u ctx=%s chunk=%s resv=[0x%llX,+0x%llX) note=%s", C1.handle,
             KMP_HEAP_MAX_HANDLES, U64x(C1.tiler_heap_ctx_gpu_va), U64x(C1.first_heap_chunk_gpu_va),
             (unsigned long long)ResvStart, (unsigned long long)ResvSize,
             C1.handle >= KMP_HEAP_MAX_HANDLES ? "handle out of range" : "a returned VA is outside the reservation");
    Ok = 0;
  }
  if (!ReadDeviceInfo(KMP_H(4), hAdapter, hDevice, &Aft1, &Nt, &Inner, &Why)) {
    LineFail(KMP_H(4), "step=device_info_after1 nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
  }

  // H02：ctx / chunk 两个 VA 各走一次表
  if (!HeapWalkVa(hAdapter, hDevice, "ctx", C1.tiler_heap_ctx_gpu_va, WalkDegraded)) {
    Ok = 0;
  }
  if (!HeapWalkVa(hAdapter, hDevice, "chunk", C1.first_heap_chunk_gpu_va, WalkDegraded)) {
    Ok = 0;
  }

  // H03：create#2 → destroy#1 → 再 destroy#1
  if (!HeapEscCreate(hAdapter, hDevice, 0, KMP_HEAP_INITIAL, KMP_HEAP_CHUNK, KMP_HEAP_MAX_CHUNKS, KMP_HEAP_TARGET, &C2, &Nt,
                  &Inner) || Inner != 0) {
    LineFail(KMP_H(3), "step=create2 nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner),
             StatusHint(RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE, Inner));
    Ok = 0;
    C2.handle = 0xFFFFFFFFu;                            // 标记无效：后面的 destroy#2 跳过
  } else if (C2.handle != C1.handle && C2.handle < KMP_HEAP_MAX_HANDLES) {
    LinePass(KMP_H(3), "step=create2 handle=%u handle1=%u note=distinct ids (xa_alloc takes the lowest free slot)",
             C2.handle, C1.handle);
  } else {
    LineFail(KMP_H(3), "step=create2 handle=%u handle1=%u want<%u note=ids must differ (per-process heap id)",
             C2.handle, C1.handle, KMP_HEAP_MAX_HANDLES);
    Ok = 0;
  }
  if (!ReadDeviceInfo(KMP_H(4), hAdapter, hDevice, &Aft2, &Nt, &Inner, &Why)) {
    LineFail(KMP_H(4), "step=device_info_after2 nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
  }
  if (!HeapEscDestroy(hAdapter, hDevice, C1.handle, &Nt, &Inner) || Inner != 0) {
    LineFail(KMP_H(3), "step=destroy1 handle=%u nt=%s esc_status=%s note=%s", C1.handle, Ntx(Nt), Nts(Inner),
             StatusHint(RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY, Inner));
    Ok = 0;
  } else {
    LinePass(KMP_H(3), "step=destroy1 handle=%u nt=0x00000000 esc_status=0x00000000", C1.handle);
  }
  if (!HeapEscDestroy(hAdapter, hDevice, C1.handle, &Nt, &Inner)) {
    LineFail(KMP_H(3), "step=destroy1_again handle=%u nt=%s note=channel-level failure", C1.handle, Ntx(Nt));
    Ok = 0;
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
    LinePass(KMP_H(3), "step=destroy1_again handle=%u esc_status=EINVAL note=destroying a freed id is refused", C1.handle);
  } else {
    LineFail(KMP_H(3), "step=destroy1_again handle=%u esc_status=%s note=want EINVAL (double destroy)", C1.handle, Nts(Inner));
    Ok = 0;
  }
  if (C2.handle != 0xFFFFFFFFu) {
    if (!HeapEscDestroy(hAdapter, hDevice, C2.handle, &Nt, &Inner) || Inner != 0) {
      LineFail(KMP_H(0), "step=destroy2_cleanup handle=%u nt=%s esc_status=%s note=cleanup destroy failed (leak until "
               "process exit)", C2.handle, Ntx(Nt), Nts(Inner));
      Ok = 0;
    } else {
      LineInfo(KMP_H(0), "step=destroy2_cleanup handle=%u esc_status=0x00000000 note=kernel_bo_bytes back to the base line",
               C2.handle);
    }
  }
  if (!ReadDeviceInfo(KMP_H(4), hAdapter, hDevice, &AftD, &Nt, &Inner, &Why)) {
    LineFail(KMP_H(4), "step=device_info_after_destroy nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
  }

  // H04：kernel_bo_bytes 四点
  D1 = (int64_t)(Aft1.kernel_bo_bytes - Base.kernel_bo_bytes);
  D2 = (int64_t)(Aft2.kernel_bo_bytes - Aft1.kernel_bo_bytes);
  Dd = (int64_t)(AftD.kernel_bo_bytes - Base.kernel_bo_bytes);
  if (D1 >= (int64_t)2 * (int64_t)KMP_HEAP_CHUNK + (int64_t)KMP_HEAP_CTX_BYTES) {
    LinePass(KMP_H(4), "step=kernel_bo_bytes d_create1=%lld want>=%lld (2 chunks x 2 MiB + pool ctx %u B)", (long long)D1,
             (long long)(2 * (int64_t)KMP_HEAP_CHUNK + (int64_t)KMP_HEAP_CTX_BYTES), KMP_HEAP_CTX_BYTES);
  } else {
    LineFail(KMP_H(4), "step=kernel_bo_bytes d_create1=%lld want>=%lld note=2 chunks x 2 MiB + pool ctx %u B expected",
             (long long)D1, (long long)(2 * (int64_t)KMP_HEAP_CHUNK + (int64_t)KMP_HEAP_CTX_BYTES), KMP_HEAP_CTX_BYTES);
    Ok = 0;
  }
  if (D2 >= (int64_t)2 * (int64_t)KMP_HEAP_CHUNK) {
    LinePass(KMP_H(4), "step=kernel_bo_bytes d_create2=%lld want>=%lld (2 more chunks; pool ctx not re-allocated)",
             (long long)D2, (long long)(2 * (int64_t)KMP_HEAP_CHUNK));
  } else {
    LineFail(KMP_H(4), "step=kernel_bo_bytes d_create2=%lld want>=%lld note=second heap adds 2 more chunks",
             (long long)D2, (long long)(2 * (int64_t)KMP_HEAP_CHUNK));
    Ok = 0;
  }
  if (Dd >= 0 && Dd <= (int64_t)KMP_HEAP_CTX_BYTES) {
    LinePass(KMP_H(4), "step=kernel_bo_bytes d_after_destroy=%lld want 0..%lld note=back to the base line; only the pool "
             "ctx may remain (torn down with the VM/process)", (long long)Dd, (long long)KMP_HEAP_CTX_BYTES);
  } else {
    LineFail(KMP_H(4), "step=kernel_bo_bytes d_after_destroy=%lld want 0..%lld note=chunks leaked or pool accounting off "
             "(pool ctx %u B is the allowed remainder)", (long long)Dd, (long long)KMP_HEAP_CTX_BYTES, KMP_HEAP_CTX_BYTES);
    Ok = 0;
  }

  // H05：0xE01 计数。d_kobj_map − d_kobj_unmap 允许 1（heap 池上下文页，RkgHeapPoolCreate 的内核 BO，
  // 随 VM / 进程拆除——同一子命令 H04 的 d_after_destroy 已允许它留 8192 B，两个判据同口径）或 0
  // （将来池随最后一个 heap 拆时不改这里）；其它值 FAIL。
  memset(&After, 0, sizeof(After));
  if (!ReadCounters(KMP_H(5), hAdapter, hDevice, &After, &Nt, &Inner, &Why)) {
    LineFail(KMP_H(5), "step=counters_after nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner), Why);
    Ok = 0;
  } else {
    dKMap = After.paging_ext.kobj_map - Before.paging_ext.kobj_map;
    dKUnmap = After.paging_ext.kobj_unmap - Before.paging_ext.kobj_unmap;
    if (dKMap != 0 && (dKMap == dKUnmap || dKMap - dKUnmap == 1u)) {
      LinePass(KMP_H(5), "step=kobj_balance d_kobj_map=%u d_kobj_unmap=%u d_kobj_fail=%u note=chunks unmapped; %s",
               dKMap, dKUnmap, After.paging_ext.kobj_fail - Before.paging_ext.kobj_fail,
               dKMap == dKUnmap ? "fully balanced" :
               "one mapping stays: the heap pool context page (8 KiB, torn down with the VM/process; "
               "H04 d_after_destroy allows the same 8192 B)");
    } else {
      LineFail(KMP_H(5), "step=kobj_balance d_kobj_map=%u d_kobj_unmap=%u note=want non-zero and equal, or exactly one "
               "left (the pool context page)", dKMap, dKUnmap);
      Ok = 0;
    }
    LineInfo(KMP_H(5), "step=leaf_balance d_leaf_alloc=%u d_leaf_free=%u note=per-process leaf tables are allocated with "
             "the process (CreateProcess); deltas stay 0 while this process lives",
             After.paging_ext.leaf_alloc - Before.paging_ext.leaf_alloc,
             After.paging_ext.leaf_free - Before.paging_ext.leaf_free);
  }

  // H06：错误路径（失败的 create 不分配内存、不动计数）
  if (!HeapEscCreate(hAdapter, hDevice, 0, KMP_HEAP_INITIAL, KMP_HEAP_CHUNK, 0, KMP_HEAP_TARGET, &C2, &Nt, &Inner)) {
    LineFail(KMP_H(6), "step=bad_max_chunks nt=%s note=channel-level failure", Ntx(Nt));
    Ok = 0;
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
    LinePass(KMP_H(6), "step=bad_max_chunks max_chunks=0 esc_status=EINVAL note=initial_chunk_count > max_chunks refused");
  } else {
    LineFail(KMP_H(6), "step=bad_max_chunks max_chunks=0 esc_status=%s note=want EINVAL", Nts(Inner));
    Ok = 0;
  }
  if (!HeapEscCreate(hAdapter, hDevice, 0, KMP_HEAP_INITIAL, 0x20008u, KMP_HEAP_MAX_CHUNKS, KMP_HEAP_TARGET, &C2, &Nt, &Inner)) {
    LineFail(KMP_H(6), "step=bad_chunk_size nt=%s note=channel-level failure", Ntx(Nt));
    Ok = 0;
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
    LinePass(KMP_H(6), "step=bad_chunk_size chunk_size=0x20008 esc_status=EINVAL note=not 4 KiB aligned refused "
             "(heap.c checks page alignment + [128 KiB, 8 MiB])");
  } else {
    LineFail(KMP_H(6), "step=bad_chunk_size chunk_size=0x20008 esc_status=%s note=want EINVAL", Nts(Inner));
    Ok = 0;
  }
  if (!HeapEscCreate(hAdapter, hDevice, 5, KMP_HEAP_INITIAL, KMP_HEAP_CHUNK, KMP_HEAP_MAX_CHUNKS, KMP_HEAP_TARGET, &C2, &Nt,
                  &Inner)) {
    LineFail(KMP_H(6), "step=bad_vm_id nt=%s note=channel-level failure", Ntx(Nt));
    Ok = 0;
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
    LinePass(KMP_H(6), "step=bad_vm_id vm_id=5 esc_status=EINVAL note=reserved input must be 0");
  } else {
    LineFail(KMP_H(6), "step=bad_vm_id vm_id=5 esc_status=%s note=want EINVAL", Nts(Inner));
    Ok = 0;
  }

  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- state：0xC04 VM_GET_STATE / 0xC0A GROUP_GET_STATE 子命令 ------------------------------------
// 骨架照 heap：AcquireTarget → OpenTarget（建设备：渲染级码要 hDevice）→ 判据 → CloseTarget。
// 进程定位在 KMD 侧（0xC04：hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS.Vm；0xC0A：hContext → RKG_CONTEXT.Group，
// 由驱动定位），工具只发信封；hContext 缺省不带（EscSend 的 0 形态），伪造一次 = hDevice 的 D3DKMT 句柄值。
// 判据行编号（T4B-S<nn>）：
//   S00 计划 / 准备 / 收尾（-DryRun 只打计划，不开适配器）
//   S01 vm_get_state {vm_id 0}：信封 status 0 且 state == USABLE（本进程 VM 刚随 CreateDevice 的进程建好，无未处理故障）
//   S02 vm_get_state {vm_id 3}：EINVAL（vm_id 保留字段，非 0 拒）
//   S03 group_get_state 不带 hContext：通道 0 且信封 EINVAL（dxgkrnl 把缺省 hContext 传成 NULL，驱动核不到组）
//   S04 group_get_state 带伪造 hContext（hDevice 的值）：期望 dxgkrnl 层或驱动拒——记录返回码，INFO 不判
//       （dxgkrnl 的句柄换算/校验先拦则驱动侧 magic 核法到不了，这是已知的观察点）；意外成功才 FAIL
// 回读哨兵（防止"驱动没写回出参也判 PASS"）：两个出参 state（0xC0A 另加 fatal_queues）发送前预置
// KMP_STATE_SENTINEL。USABLE == 0，旧写法预置 0 时 KMD 没写回 / 写错偏移 / 读错偏移（如从信封偏移 0 读，读到的是
// hdr.abi）照样 PASS。S01 核"已被改写且落在 {USABLE, UNUSABLE}"；S02/S03 是拒绝路径，KMD 在写出参之前就返回
// （vm.c RkgVmEscGetState / escape.c 0xC0A 块），核"哨兵原样"。0xC0A 的成功路径要真 hContext（CreateContextVirtual），
// 不在本探针（kmtsmoke -Fault 的 SMOKE-32 要求 FATAL_FAULT 位与 fatal_queues 非 0，零预置下同样抓得到没写回）。
#define KMP_STATE_SENTINEL  0xFFFFFFFFu   // 不是任何合法的 vm state 枚举值，也越出 group state 的三位位域

// 0xC04 发一次（INPLACE 8 B）。返回 1 = 通道 0 且信封原样（出参读进 *Out；真结果在 *Inner）
static int
VmGetStateEsc (int Item, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t VmId,
               struct rkgpu_panthor_vm_get_state *Out, NTSTATUS *Nt, int32_t *Inner)
{
  uint32_t Total;
  uint8_t *Buf = EscAlloc(RKGPU_ESC_VM_GET_STATE, 0, 0, &Total);
  struct rkgpu_panthor_vm_get_state *Args;
  int Ok = 0;

  *Inner = 0;
  memset(Out, 0, sizeof(*Out));
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    return 0;
  }
  Args = (struct rkgpu_panthor_vm_get_state *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  Args->vm_id = VmId;
  Args->state = KMP_STATE_SENTINEL;                      // 回读哨兵（见上；旧值 0 == USABLE 抓不到没写回）
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_VM_GET_STATE, Buf, Total, Inner, NULL);
  if (*Nt == 0 && CheckEnvelope(Item, (rkgpu_esc_hdr *)Buf, Total, RKGPU_ESC_VM_GET_STATE)) {
    memcpy(Out, Args, sizeof(*Out));
    Ok = 1;
  }
  free(Buf);
  return Ok;
}

// 0xC0A 发一次（INPLACE 16 B）。hContext：0 = 不带；非 0 = 伪造值（没有 CreateContextVirtual 的探针没有真句柄）。
// 返回 1 = 通道 0 且信封原样（出参读进 *Out；真结果在 *Inner）
static int
GroupGetStateEsc (int Item, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hContext,
                  struct rkgpu_panthor_group_get_state *Out, NTSTATUS *Nt, int32_t *Inner)
{
  uint32_t Total;
  uint8_t *Buf = EscAlloc(RKGPU_ESC_GROUP_GET_STATE, 0, 0, &Total);
  struct rkgpu_panthor_group_get_state *Args;
  int Ok = 0;

  *Inner = 0;
  memset(Out, 0, sizeof(*Out));
  if (Buf == NULL) {
    *Nt = (NTSTATUS)0xC000009AL;
    return 0;
  }
  Args = (struct rkgpu_panthor_group_get_state *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  Args->group_handle = 0;                                // 保留字段：调用方填 0（pad 同，EscAlloc 已清 0）
  Args->state = KMP_STATE_SENTINEL;                      // 出参回读哨兵（KMD 只核 group_handle/pad，出参预置不影响判定）
  Args->fatal_queues = KMP_STATE_SENTINEL;
  *Nt = EscSendFull(hAdapter, hDevice, hContext, RKGPU_ESC_GROUP_GET_STATE, Buf, Total, Inner, NULL);
  if (*Nt == 0 && CheckEnvelope(Item, (rkgpu_esc_hdr *)Buf, Total, RKGPU_ESC_GROUP_GET_STATE)) {
    memcpy(Out, Args, sizeof(*Out));
    Ok = 1;
  }
  free(Buf);
  return Ok;
}

static int
CmdState (void)
{
  AINFO                                 *Infos;
  ULONG                                  Count = 0;
  LUID                                   Luid;
  int                                    Ours = 0, Have, Ok = 1;
  D3DKMT_HANDLE                          hAdapter = 0, hDevice = 0;
  struct rkgpu_panthor_vm_get_state      V;
  struct rkgpu_panthor_group_get_state   G;
  NTSTATUS                               Nt;
  int32_t                                Inner;

  LineInfo(KMP_S(0), "step=state_plan steps=0xC04(vm_get_state vm_id=0,vm_id=3) 0xC0A(group_get_state no-hcontext, "
           "forged-hcontext=hdevice-value) readback=sentinel(0x%08X: S01 must be rewritten to USABLE/UNUSABLE, S02/S03 "
           "reject paths must leave it) dry_run=%d elevated=%d note=the KMD locates the VM via "
           "hDevice and the group via hContext; real-context semantics (FATAL_FAULT/TIMEDOUT) are kmtsmoke's "
           "(needs CreateContextVirtual)", KMP_STATE_SENTINEL, g_ao.DryRun, SelfElevated());
  if (g_ao.DryRun) {
    return 2;                                           // 只打印计划，INFO 结束（main 换算退出码 0）
  }
  Have = AcquireTarget(KMP_S(0), &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    return Have == 2 ? 2 : 1;
  }
  free(Infos);
  if (!Ours) {
    LineInfo(KMP_S(0), "step=state skip=foreign note=not our adapter: no 0xC04/0xC0A to a foreign KMD");
    return 2;
  }
  if (!OpenTarget(KMP_S(0), Luid, &hAdapter, &hDevice, 1)) {
    return 1;
  }

  // S01：vm_id = 0 → status 0 且 USABLE
  if (!VmGetStateEsc(KMP_S(1), hAdapter, hDevice, 0, &V, &Nt, &Inner)) {
    LineFail(KMP_S(1), "step=vm_get_state vm_id=0 nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner),
             StatusHint(RKGPU_ESC_VM_GET_STATE, Inner));
    Ok = 0;
  } else if (Inner == 0 && V.state == RKGPU_PANTHOR_VM_STATE_USABLE) {
    LinePass(KMP_S(1), "step=vm_get_state vm_id=0 esc_status=0x00000000 state=%u(USABLE) preset=0x%08X(rewritten) note=the "
             "KMD keeps no unusable flag on the VM (removed); state is always USABLE and the KMD wrote it back at "
             "buf+%u (args offset guard)", V.state, KMP_STATE_SENTINEL, RKGPU_ESC_ARGS_OFFSET);
  } else if (Inner == 0 && V.state > RKGPU_PANTHOR_VM_STATE_UNUSABLE) {
    // 回读哨兵：没被改写或越出枚举 = KMD 没写回 / 写错偏移 / 读错偏移
    LineFail(KMP_S(1), "step=vm_get_state vm_id=0 esc_status=0x00000000 state=0x%08X preset=0x%08X(%s) note=args offset "
             "regression: KMD did not write back or args offset wrong (want state USABLE(%u) written at buf+%u)", V.state,
             KMP_STATE_SENTINEL, V.state == KMP_STATE_SENTINEL ? "not rewritten" : "outside enum USABLE/UNUSABLE",
             RKGPU_PANTHOR_VM_STATE_USABLE, RKGPU_ESC_ARGS_OFFSET);
    Ok = 0;
  } else {
    LineFail(KMP_S(1), "step=vm_get_state vm_id=0 esc_status=%s state=%u note=want status 0 and state USABLE(%u)",
             Nts(Inner), V.state, RKGPU_PANTHOR_VM_STATE_USABLE);
    Ok = 0;
  }

  // S02：vm_id = 3 → EINVAL（保留字段非 0）
  if (!VmGetStateEsc(KMP_S(2), hAdapter, hDevice, 3, &V, &Nt, &Inner)) {
    LineFail(KMP_S(2), "step=vm_get_state vm_id=3 nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner),
             StatusHint(RKGPU_ESC_VM_GET_STATE, Inner));
    Ok = 0;
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL && V.state == KMP_STATE_SENTINEL) {
    LinePass(KMP_S(2), "step=vm_get_state vm_id=3 esc_status=EINVAL state=untouched note=reserved input must be 0; "
             "the reject path left the preset 0x%08X intact", KMP_STATE_SENTINEL);
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
    LineFail(KMP_S(2), "step=vm_get_state vm_id=3 esc_status=EINVAL state=0x%08X preset=0x%08X note=the reject path wrote the "
             "output (vm.c refuses before touching args; args written at the wrong place?)", V.state, KMP_STATE_SENTINEL);
    Ok = 0;
  } else {
    LineFail(KMP_S(2), "step=vm_get_state vm_id=3 esc_status=%s note=want EINVAL", Nts(Inner));
    Ok = 0;
  }

  // S03：0xC0A 不带 hContext → 通道 0、信封 EINVAL（驱动收到 NULL 上下文句柄）
  if (!GroupGetStateEsc(KMP_S(3), hAdapter, hDevice, 0, &G, &Nt, &Inner)) {
    LineFail(KMP_S(3), "step=group_get_state hcontext=none nt=%s esc_status=%s note=%s", Ntx(Nt), Nts(Inner),
             StatusHint(RKGPU_ESC_GROUP_GET_STATE, Inner));
    Ok = 0;
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL && G.state == KMP_STATE_SENTINEL && G.fatal_queues == KMP_STATE_SENTINEL) {
    LinePass(KMP_S(3), "step=group_get_state hcontext=none esc_status=EINVAL state=untouched note=driver got a NULL context "
             "handle and refused it (a context is mandatory to locate the group); the reject path left the preset "
             "0x%08X intact", KMP_STATE_SENTINEL);
  } else if ((ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
    LineFail(KMP_S(3), "step=group_get_state hcontext=none esc_status=EINVAL state=0x%08X fatal_queues=0x%08X preset=0x%08X "
             "note=the reject path wrote the output (escape.c refuses before touching args; args written at the wrong place?)",
             G.state, G.fatal_queues, KMP_STATE_SENTINEL);
    Ok = 0;
  } else {
    LineFail(KMP_S(3), "step=group_get_state hcontext=none esc_status=%s note=want EINVAL (NULL context handle)", Nts(Inner));
    Ok = 0;
  }

  // S04：0xC0A 带伪造 hContext（hDevice 的 D3DKMT 句柄值）→ 期望被拒；只记录（dxgkrnl 的句柄换算/校验可能先拦，
  // 驱动侧 magic 核法不一定测得到）；意外成功才 FAIL
  if (!GroupGetStateEsc(KMP_S(4), hAdapter, hDevice, hDevice, &G, &Nt, &Inner)) {
    LineInfo(KMP_S(4), "step=group_get_state hcontext=forged(0x%X) nt=%s note=rejected above the driver (dxgkrnl handle "
             "validation); driver-side magic check not exercised", (unsigned)hDevice, Ntx(Nt));
  } else if (Inner != 0) {
    LineInfo(KMP_S(4), "step=group_get_state hcontext=forged(0x%X) esc_status=%s note=rejected by the driver (context "
             "magic/owner check)", (unsigned)hDevice, Nts(Inner));
  } else {
    LineFail(KMP_S(4), "step=group_get_state hcontext=forged(0x%X) esc_status=0x00000000 state=0x%08X fatal_queues=0x%08X "
             "preset=0x%08X note=want a rejection (dxgkrnl or driver), got success", (unsigned)hDevice, G.state, G.fatal_queues,
             KMP_STATE_SENTINEL);
    Ok = 0;
  }

  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- offer：显存让出与收回-----------------------------------------------------------------------------------
// 在段 1 建 3 个 32 MiB 分配、驻留、Lock2 写图样：
//   0 号保持 Lock2 映射去让出——验证 VidMm 的在用计数（预期 0xC000000D，实测什么是本命令的目的）；
//   1 号解锁后按 Flags 0 让出；2 号解锁后按 OfferImmediately 让出。
// 然后建 -OfferPressure <MiB> 的压力分配（缺省 384、上限 512、块 32 MiB；段 1 额度 256 MiB），一次
// D3DKMTReclaimAllocations2 收回并取 pResults 与分页 fence，等 fence 后逐个读回；DISCARDED / NOT_COMMITTED
// 的先重写图样再读。前后各取一次 0xE01；故障注入开关要改注册表，不改，只打 "not tried (registry)"。
// 行编号 T4B-O<nn>：O00 计划 / 适配器 / 收尾，O01 分配 / 驻留 / 写图样，O02 让出，O03 收回与读回，O04 计数差值，
// O05 压力。让出与收回的返回码、pResults 是记录，不是判据：基础设施（建分配 / 驻留 / Lock2）失败才记 FAIL。
#define KMP_OFFER_ALLOCS        3
#define KMP_OFFER_ALLOC_BYTES   (32ull << 20)
#define KMP_OFFER_BLOCK_BYTES   (32ull << 20)
#define KMP_OFFER_PRESSURE_MB   384ul
#define KMP_OFFER_PRESSURE_MAX  512ul
#define KMP_OFFER_MAX_BLOCKS    ((int)(KMP_OFFER_PRESSURE_MAX / 32ul))

static unsigned long g_offerPressureMb = KMP_OFFER_PRESSURE_MB;
static int           g_offerPressureGiven;
// escmatrix 发过几个码（末行 RESULT 的 codes=<n>）
static int           g_escMatrixCodes;

typedef struct OALLOC {
  int           Index;
  D3DKMT_HANDLE hAlloc;
  int           Offered;
  int           Locked;
  uint32_t      Seed;
} OALLOC;

// 只用段 1 的普通分配：不受 alloc 的 -Flags 影响（flags 0 = KMD 的缺省段 1）
static void
OfferPrivFill (RKG_ALLOC_PRIV2 *P, int Index, unsigned long long Size)
{
  AllocPrivFill(P, Index, Size);
  P->Base.Flags = 0;
  P->Base.ExclusiveVmSeq = 0;
  P->Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | (uint32_t)(0x300 + Index);
}

static const char *
OfferResultName (D3DDDI_RECLAIM_RESULT R)
{
  switch (R) {
  case D3DDDI_RECLAIM_RESULT_OK:            return "ok";
  case D3DDDI_RECLAIM_RESULT_DISCARDED:     return "discarded";
  case D3DDDI_RECLAIM_RESULT_NOT_COMMITTED: return "not_committed";
  }
  return "unknown";
}

// Lock2 → 写满 KmpPattern；KeepLocked = 1 时把视图留着（0 号反例），否则立刻 Unlock2
static int
OfferLockWrite (int Item, D3DKMT_HANDLE hDevice, OALLOC *A, int KeepLocked)
{
  D3DKMT_LOCK2       L;
  D3DKMT_UNLOCK2     U;
  NTSTATUS           Nt;
  volatile uint32_t *P;
  SIZE_T             J, Words = (SIZE_T)(KMP_OFFER_ALLOC_BYTES / 4ull);
  int                Fault = 0;
  DWORD              Code = 0;

  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = A->hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    LineFail(Item, "step=lock2 alloc=%d nt=%s pdata=%p note=Lock2 failed (CPU host aperture?)", A->Index, Ktx(Nt), L.pData);
    return 0;
  }
  P = (volatile uint32_t *)L.pData;
  __try {
    for (J = 0; J < Words; J++) {
      P[J] = KmpPattern(J, A->Seed);
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Fault = 1;
    Code = GetExceptionCode();
  }
  if (Fault) {
    LineFail(Item, "step=write alloc=%d cpu_va=%p exception=0x%08lX", A->Index, L.pData, (unsigned long)Code);
  } else {
    LineInfo(Item, "step=write alloc=%d bytes=%llu seed=0x%08lX", A->Index, (unsigned long long)KMP_OFFER_ALLOC_BYTES, A->Seed);
  }
  if (KeepLocked && !Fault) {
    A->Locked = 1;
    LineInfo(Item, "step=lock2_hold alloc=%d cpu_va=%p note=the mapping stays live when OfferAllocations runs", A->Index, L.pData);
    return 1;
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = A->hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Nt != 0) {
    LineFail(Item, "step=unlock2 alloc=%d nt=%s", A->Index, Ktx(Nt));
    return 0;
  }
  return !Fault;
}

static int
OfferUnlock (int Item, D3DKMT_HANDLE hDevice, OALLOC *A)
{
  D3DKMT_UNLOCK2 U;
  NTSTATUS       Nt;

  if (!A->Locked) {
    return 1;
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = A->hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Nt != 0) {
    LineFail(Item, "step=unlock2 alloc=%d nt=%s", A->Index, Ktx(Nt));
    return 0;
  }
  A->Locked = 0;
  LineInfo(Item, "step=unlock2 alloc=%d nt=%s", A->Index, Ktx(Nt));
  return 1;
}

// Lock2 → 逐字比对图样 → Unlock2。返回 1 = 一致，0 = 不一致（行里给首个坏字），-1 = 锁 / 访问 / 解锁失败
static int
OfferLockCheck (int Item, D3DKMT_HANDLE hDevice, OALLOC *A, const char *Stage)
{
  D3DKMT_LOCK2       L;
  D3DKMT_UNLOCK2     U;
  NTSTATUS           Nt;
  volatile uint32_t *P;
  SIZE_T             J, Words = (SIZE_T)(KMP_OFFER_ALLOC_BYTES / 4ull), Bad = 0, FirstBad = 0;
  int                Fault = 0;
  DWORD              Code = 0;

  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = A->hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    LineFail(Item, "step=readback_lock alloc=%d stage=%s nt=%s pdata=%p", A->Index, Stage, Ktx(Nt), L.pData);
    return -1;
  }
  P = (volatile uint32_t *)L.pData;
  __try {
    for (J = 0; J < Words; J++) {
      if (P[J] != KmpPattern(J, A->Seed)) {
        if (Bad == 0) {
          FirstBad = J * 4u;
        }
        Bad++;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Fault = 1;
    Code = GetExceptionCode();
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = A->hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (Fault) {
    LineFail(Item, "step=readback alloc=%d stage=%s exception=0x%08lX cpu_va=%p", A->Index, Stage, (unsigned long)Code, L.pData);
    return -1;
  }
  if (Nt != 0) {
    LineFail(Item, "step=readback_unlock alloc=%d stage=%s nt=%s", A->Index, Stage, Ktx(Nt));
    return -1;
  }
  if (Bad != 0) {
    LineInfo(Item, "step=readback alloc=%d stage=%s pattern=mismatch mismatched_words=%zu first_bad=%zu bytes=%llu", A->Index,
             Stage, Bad, FirstBad, (unsigned long long)KMP_OFFER_ALLOC_BYTES);
    return 0;
  }
  LineInfo(Item, "step=readback alloc=%d stage=%s pattern=match bytes=%llu", A->Index, Stage,
           (unsigned long long)KMP_OFFER_ALLOC_BYTES);
  return 1;
}

static NTSTATUS
OfferOne (int Item, D3DKMT_HANDLE hDevice, OALLOC *A, int Immediately)
{
  D3DKMT_OFFERALLOCATIONS O;
  D3DKMT_HANDLE           H = A->hAlloc;
  NTSTATUS                Nt;

  (void)Item;
  memset(&O, 0, sizeof(O));
  O.hDevice = hDevice;
  O.HandleList = &H;
  O.NumAllocations = 1;
  O.Priority = D3DKMT_OFFER_PRIORITY_LOW;
  O.Flags.OfferImmediately = Immediately ? 1u : 0u;
  Nt = D3DKMTOfferAllocations(&O);
  A->Offered = (Nt == 0);
  return Nt;
}

// 只等收回给的分页 fence（WaitPagingFence 的行号写死 M02，这里要 O03）
static int
OfferWaitFence (int Item, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hSync, volatile UINT64 *FenceCpu, UINT64 Fence)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE    Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  NTSTATUS  Nt;
  DWORD     Wr, Ms;
  ULONGLONG T0;

  if (Ev == NULL) {
    LineFail(Item, "step=wait_reclaim note=CreateEvent failed gle=%lu", GetLastError());
    return 0;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &hSync;
  W.FenceValueArray = &Fence;
  W.hAsyncEvent = Ev;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    LineFail(Item, "step=wait_reclaim fence=%llu nt=%s note=WaitForSynchronizationObjectFromCpu refused", (unsigned long long)Fence,
             Ktx(Nt));
    CloseHandle(Ev);
    return 0;
  }
  Wr = WaitForSingleObject(Ev, KMP_FENCE_TIMEOUT_MS);
  Ms = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    LinePass(Item, "step=wait_reclaim fence=%llu cpu_fence=%llu ms=%lu", (unsigned long long)Fence,
             FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull, (unsigned long)Ms);
    CloseHandle(Ev);
    return 1;
  }
  LineFail(Item, "step=wait_reclaim fence=%llu cpu_fence=%llu ms=%lu wait=0x%lX note=paging fence not reached within %u ms",
           (unsigned long long)Fence, FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull, (unsigned long)Ms,
           (unsigned long)Wr, KMP_FENCE_TIMEOUT_MS);
  return -1;
}

static int
OfferSnap (int Item, D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, const char *Stage, rkgpu_diag_counters *Out)
{
  NTSTATUS    Nt = 0;
  int32_t     Inner = 0;
  const char *Why = "";

  memset(Out, 0, sizeof(*Out));
  if (!ReadCounters(Item, hAdapter, hDevice, Out, &Nt, &Inner, &Why)) {
    LineInfo(Item, "step=counters stage=%s read=0 nt=%s esc_status=%s note=0xE01 failed: %s", Stage, Ntx(Nt), Nts(Inner), Why);
    return 0;
  }
  LineInfo(Item, "step=counters stage=%s read=1 abi=%u alloc_created=%u alloc_destroyed=%u alloc_freed=%u resident_on=%u "
           "resident_off=%u paging_records=%u paging_executed=%u op5=%u op6=%u", Stage, Out->abi, Out->alloc.created,
           Out->alloc.destroyed, Out->alloc.freed, Out->alloc.resident_on, Out->alloc.resident_off, Out->paging.records,
           Out->paging.executed, Out->paging.op[5], Out->paging.op[6]);
  return 1;
}

static int
CmdOffer (void)
{
  AINFO                     *Infos;
  ULONG                      Count = 0;
  LUID                       Luid;
  int                        Ours = 0, Have, Ok = 1, Ret = 0, W, I, J;
  D3DKMT_HANDLE              hAdapter = 0, hDevice = 0, hQueue = 0, hSync = 0;
  D3DKMT_CREATEPAGINGQUEUE   Pq;
  OALLOC                     A[KMP_OFFER_ALLOCS];
  D3DKMT_HANDLE              PrH[KMP_OFFER_MAX_BLOCKS];
  int                        PrN = 0, PrWant;
  volatile UINT64           *FenceCpu = NULL;
  NTSTATUS                   Nt;
  rkgpu_diag_counters        C0, C1;
  D3DDDI_RECLAIM_RESULT      Res[KMP_OFFER_ALLOCS];
  int                        NRes = 0, ReclaimOk = 0;

  memset(A, 0, sizeof(A));
  memset(PrH, 0, sizeof(PrH));
  memset(&C0, 0, sizeof(C0));
  memset(&C1, 0, sizeof(C1));
  memset(Res, 0, sizeof(Res));

  Have = AcquireTarget(KMP_O(0), &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    if (Have == 2) {
      LineInfo(KMP_O(0), "step=offer skip=no_adapter note=no RK3588/Mali render adapter: nothing was offered (no FAIL, exit 0)");
    }
    return Have == 2 ? 2 : 1;
  }
  free(Infos);
  if (!Ours) {
    LineInfo(KMP_O(0), "step=offer skip=foreign note=0xE01 and RKG_ALLOC_PRIV2 belong to our KMD; a foreign adapter cannot run offer");
    return 2;
  }

  LineInfo(KMP_O(0), "step=plan allocs=%d alloc_mib=%llu pressure_mb=%lu pressure_default_mb=%lu pressure_max_mb=%lu "
           "fault_injection=not tried (registry)", KMP_OFFER_ALLOCS, (unsigned long long)(KMP_OFFER_ALLOC_BYTES >> 20),
           g_offerPressureMb, KMP_OFFER_PRESSURE_MB, KMP_OFFER_PRESSURE_MAX);
  LineInfo(KMP_O(0), "step=fault_injection AlwaysDiscardOfferedAllocation=not tried (registry) note=changing the registry is out "
           "of scope; pressure above the 256 MiB segment quota is used instead");

  if (!OpenTarget(KMP_O(0), Luid, &hAdapter, &hDevice, 1)) {
    return 1;
  }
  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0) {
    LineFail(KMP_O(1), "step=create_paging_queue nt=%s note=MakeResident and ReclaimAllocations2 need a paging queue", Ktx(Nt));
    Ok = 0;
    goto Teardown;
  }
  hQueue = Pq.hPagingQueue;
  hSync = Pq.hSyncObject;
  FenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;
  LinePass(KMP_O(1), "step=create_paging_queue nt=%s hqueue=0x%X hsync=0x%X cpu_fence=%llu", Ktx(Nt), hQueue, hSync,
           FenceCpu != NULL ? (unsigned long long)*FenceCpu : 0ull);

  OfferSnap(KMP_O(4), hAdapter, hDevice, "before", &C0);

  for (I = 0; I < KMP_OFFER_ALLOCS; I++) {
    D3DKMT_CREATEALLOCATION Ca;
    D3DDDI_ALLOCATIONINFO2  Ai;
    RKG_ALLOC_PRIV2         P;

    OfferPrivFill(&P, I, KMP_OFFER_ALLOC_BYTES);
    memset(&Ai, 0, sizeof(Ai));
    Ai.pPrivateDriverData = &P;
    Ai.PrivateDriverDataSize = (UINT)sizeof(P);
    memset(&Ca, 0, sizeof(Ca));
    Ca.hDevice = hDevice;
    Ca.NumAllocations = 1;
    Ca.pAllocationInfo2 = &Ai;
    Nt = D3DKMTCreateAllocation2(&Ca);
    if (Nt != 0 || Ai.hAllocation == 0) {
      LineFail(KMP_O(1), "step=create_alloc alloc=%d bytes=%llu nt=%s halloc=0x%X note=CreateAllocation2 refused (priv flags "
               "forced to 0 = segment 1)", I, KMP_OFFER_ALLOC_BYTES, Ktx(Nt), Ai.hAllocation);
      g_allocRefused++;
      Ok = 0;
      goto Teardown;
    }
    A[I].Index = I;
    A[I].hAlloc = Ai.hAllocation;
    A[I].Seed = 0x51C40000u ^ (uint32_t)I;
    LinePass(KMP_O(1), "step=create_alloc alloc=%d bytes=%llu halloc=0x%X nt=%s", I, KMP_OFFER_ALLOC_BYTES, A[I].hAlloc,
             Ktx(Nt));
  }

  {
    D3DDDI_MAKERESIDENT Mr;
    D3DKMT_HANDLE       List[KMP_OFFER_ALLOCS];

    for (I = 0; I < KMP_OFFER_ALLOCS; I++) {
      List[I] = A[I].hAlloc;
    }
    memset(&Mr, 0, sizeof(Mr));
    Mr.hPagingQueue = hQueue;
    Mr.NumAllocations = KMP_OFFER_ALLOCS;
    Mr.AllocationList = List;
    Nt = D3DKMTMakeResident(&Mr);
    if (!KtOk(Nt)) {
      LineFail(KMP_O(1), "step=make_resident n=%d nt=%s num_out=%u bytes_to_trim=%llu", KMP_OFFER_ALLOCS, Ktx(Nt), Mr.NumAllocations,
               (unsigned long long)Mr.NumBytesToTrim);
      Ok = 0;
      goto Teardown;
    }
    LinePass(KMP_O(1), "step=make_resident n=%d nt=%s fence=%llu", KMP_OFFER_ALLOCS, Ktx(Nt),
             (unsigned long long)Mr.PagingFenceValue);
    if (Mr.PagingFenceValue != 0) {
      W = OfferWaitFence(KMP_O(1), hDevice, hSync, FenceCpu, Mr.PagingFenceValue);
      if (W <= 0) {
        Ok = 0;
        goto Teardown;
      }
    }
  }

  for (I = 0; I < KMP_OFFER_ALLOCS; I++) {
    const int Keep = (I == 0);

    if (!OfferLockWrite(KMP_O(1), hDevice, &A[I], Keep)) {
      Ok = 0;
      goto Teardown;
    }
  }

  // 0 号：映射还在就让出（反例，记录实际返回码）
  Nt = OfferOne(KMP_O(2), hDevice, &A[0], 0);
  LineInfo(KMP_O(2), "step=offer alloc=0 mapped=1 priority=LOW flags=none nt=%s offered=%d note=expected 0xC000000D: VidMm "
           "refuses an allocation with a live in-use count; the actual code is the result we want", Ktx(Nt),
           A[0].Offered);
  if (!OfferUnlock(KMP_O(2), hDevice, &A[0])) {
    Ok = 0;
    goto Teardown;
  }
  Nt = OfferOne(KMP_O(2), hDevice, &A[1], 0);
  LineInfo(KMP_O(2), "step=offer alloc=1 mapped=0 priority=LOW flags=none nt=%s offered=%d", Ktx(Nt), A[1].Offered);
  Nt = OfferOne(KMP_O(2), hDevice, &A[2], 1);
  LineInfo(KMP_O(2), "step=offer alloc=2 mapped=0 priority=LOW flags=OfferImmediately nt=%s offered=%d", Ktx(Nt), A[2].Offered);

  // 压力：32 MiB 一块的普通分配 + MakeResident，累计超过段 1 的 256 MiB 额度。失败就停在已有块数（INFO，不是判据）。
  PrWant = (int)((((unsigned long long)g_offerPressureMb << 20) + KMP_OFFER_BLOCK_BYTES - 1) / KMP_OFFER_BLOCK_BYTES);
  if (PrWant > KMP_OFFER_MAX_BLOCKS) {
    PrWant = KMP_OFFER_MAX_BLOCKS;
  }
  if (g_offerPressureMb == 0) {
    LineInfo(KMP_O(5), "step=pressure plan_mb=0 note=no pressure: the segment stays under its 256 MiB quota");
  } else {
    UINT64 PrFence = 0;

    LineInfo(KMP_O(5), "step=pressure plan_mb=%lu block_mib=%llu blocks=%d note=segment 1 quota is 256 MiB; the %d offered "
             "allocations (%llu MiB) plus this pressure exceed it", g_offerPressureMb, (unsigned long long)(KMP_OFFER_BLOCK_BYTES >> 20),
             PrWant, KMP_OFFER_ALLOCS, (unsigned long long)((KMP_OFFER_ALLOCS * KMP_OFFER_ALLOC_BYTES) >> 20));
    for (I = 0; I < PrWant; I++) {
      D3DKMT_CREATEALLOCATION Ca;
      D3DDDI_ALLOCATIONINFO2  Ai;
      RKG_ALLOC_PRIV2         P;
      D3DDDI_MAKERESIDENT     Mr;
      D3DKMT_HANDLE           One;

      OfferPrivFill(&P, 0x100 + I, KMP_OFFER_BLOCK_BYTES);
      memset(&Ai, 0, sizeof(Ai));
      Ai.pPrivateDriverData = &P;
      Ai.PrivateDriverDataSize = (UINT)sizeof(P);
      memset(&Ca, 0, sizeof(Ca));
      Ca.hDevice = hDevice;
      Ca.NumAllocations = 1;
      Ca.pAllocationInfo2 = &Ai;
      Nt = D3DKMTCreateAllocation2(&Ca);
      if (Nt != 0 || Ai.hAllocation == 0) {
        LineInfo(KMP_O(5), "step=pressure_stop block=%d of=%d nt=%s note=pressure allocation refused; going on with %d block(s)",
                 I, PrWant, Ktx(Nt), PrN);
        break;
      }
      One = Ai.hAllocation;
      memset(&Mr, 0, sizeof(Mr));
      Mr.hPagingQueue = hQueue;
      Mr.NumAllocations = 1;
      Mr.AllocationList = &One;
      Nt = D3DKMTMakeResident(&Mr);
      if (!KtOk(Nt)) {
        LineInfo(KMP_O(5), "step=pressure_stop block=%d of=%d nt=%s num_out=%u bytes_to_trim=%llu note=MakeResident refused; "
                 "going on with %d block(s)", I, PrWant, Ktx(Nt), Mr.NumAllocations, (unsigned long long)Mr.NumBytesToTrim, PrN);
        // 这一块已经建好但没驻留，记进 PrH 让收尾销毁
        PrH[PrN++] = One;
        break;
      }
      PrH[PrN++] = One;
      if (Mr.PagingFenceValue > PrFence) {
        PrFence = Mr.PagingFenceValue;
      }
    }
    LineInfo(KMP_O(5), "step=pressure_done resident_blocks=%d resident_mib=%llu", PrN,
             (unsigned long long)PrN * (KMP_OFFER_BLOCK_BYTES >> 20));
    if (PrFence != 0) {
      W = OfferWaitFence(KMP_O(5), hDevice, hSync, FenceCpu, PrFence);
      if (W <= 0) {
        Ok = 0;
        goto Teardown;
      }
    }
  }

  // 一次收回所有成功让出的分配，取 pResults 与分页 fence
  {
    D3DKMT_RECLAIMALLOCATIONS2 R;
    D3DKMT_HANDLE              Handles[KMP_OFFER_ALLOCS];

    for (I = 0; I < KMP_OFFER_ALLOCS; I++) {
      if (A[I].Offered) {
        Handles[NRes++] = A[I].hAlloc;
      }
    }
    if (NRes == 0) {
      LineInfo(KMP_O(3), "step=reclaim n=0 note=no allocation was offered successfully; nothing to reclaim");
    } else {
      memset(&R, 0, sizeof(R));
      R.hPagingQueue = hQueue;
      R.NumAllocations = (UINT)NRes;
      R.HandleList = Handles;
      R.pResults = Res;
      Nt = D3DKMTReclaimAllocations2(&R);
      if (Nt != 0) {
        LineFail(KMP_O(3), "step=reclaim nt=%s n=%d note=D3DKMTReclaimAllocations2 refused", Ktx(Nt), NRes);
        Ok = 0;
      } else {
        LinePass(KMP_O(3), "step=reclaim nt=%s n=%d fence=%llu", Ktx(Nt), NRes, (unsigned long long)R.PagingFenceValue);
        ReclaimOk = 1;
        if (R.PagingFenceValue != 0) {
          W = OfferWaitFence(KMP_O(3), hDevice, hSync, FenceCpu, R.PagingFenceValue);
          if (W <= 0) {
            Ok = 0;
            ReclaimOk = 0;
          }
        }
      }
    }
  }

  if (ReclaimOk) {
    J = 0;
    for (I = 0; I < KMP_OFFER_ALLOCS; I++) {
      D3DDDI_RECLAIM_RESULT Rr;
      const char            *Rb;
      int                    M;

      if (!A[I].Offered) {
        continue;
      }
      Rr = Res[J++];
      if (Rr == D3DDDI_RECLAIM_RESULT_OK) {
        M = OfferLockCheck(KMP_O(3), hDevice, &A[I], "reclaim");
        Rb = M == 1 ? "match" : M == 0 ? "mismatch" : "failed";
      } else if (!OfferLockWrite(KMP_O(3), hDevice, &A[I], 0)) {
        Rb = "rewrite-failed";
      } else {
        M = OfferLockCheck(KMP_O(3), hDevice, &A[I], "rewrite");
        Rb = M == 1 ? "rewrite-ok" : M == 0 ? "rewrite-mismatch" : "rewrite-failed";
      }
      LineInfo(KMP_O(3), "step=reclaim_done alloc=%d result=%s readback=%s", A[I].Index, OfferResultName(Rr), Rb);
    }
  }
  if (!A[0].Offered) {
    const int M = OfferLockCheck(KMP_O(3), hDevice, &A[0], "not_offered");

    LineInfo(KMP_O(3), "step=not_offered alloc=0 result=n/a readback=%s note=the mapped offer was refused; its content must be "
             "unchanged", M == 1 ? "match" : M == 0 ? "mismatch" : "failed");
  }

  {
    rkgpu_diag_counters Before = C0;
    int                 HaveC1 = OfferSnap(KMP_O(4), hAdapter, hDevice, "after", &C1);

    if (Before.magic == C0.magic && C0.magic != 0 && HaveC1) {
      LineInfo(KMP_O(4), "step=counters_delta alloc_created=%u alloc_destroyed=%u alloc_freed=%u resident_on=%u resident_off=%u "
               "paging_records=%u paging_executed=%u op5=%u op6=%u note=resident_on/off are NOTIFY_RESIDENCY counts; op5/op6 are "
               "DXGK_BUILDPAGINGBUFFER_OPERATION 5/6 (see the KMD 'pg operation' lines)", C1.alloc.created - C0.alloc.created,
               C1.alloc.destroyed - C0.alloc.destroyed, C1.alloc.freed - C0.alloc.freed, C1.alloc.resident_on - C0.alloc.resident_on,
               C1.alloc.resident_off - C0.alloc.resident_off, C1.paging.records - C0.paging.records,
               C1.paging.executed - C0.paging.executed, C1.paging.op[5] - C0.paging.op[5], C1.paging.op[6] - C0.paging.op[6]);
    } else {
      LineInfo(KMP_O(4), "step=counters_delta delta=n/a note=before/after 0xE01 snapshots are not both available");
    }
  }

Teardown:
  for (I = KMP_OFFER_ALLOCS - 1; I >= 0; I--) {
    if (A[I].Locked && !OfferUnlock(KMP_O(0), hDevice, &A[I])) {
      Ok = 0;
    }
  }
  for (I = PrN - 1; I >= 0; I--) {
    D3DKMT_DESTROYALLOCATION2 Da;

    memset(&Da, 0, sizeof(Da));
    Da.hDevice = hDevice;
    Da.phAllocationList = &PrH[I];
    Da.AllocationCount = 1;
    Nt = D3DKMTDestroyAllocation2(&Da);
    if (Nt != 0) {
      LineFail(KMP_O(0), "step=pressure_destroy idx=%d halloc=0x%X nt=%s", I, PrH[I], Ktx(Nt));
      Ok = 0;
    }
  }
  for (I = KMP_OFFER_ALLOCS - 1; I >= 0; I--) {
    D3DKMT_DESTROYALLOCATION2 Da;

    if (A[I].hAlloc == 0) {
      continue;
    }
    memset(&Da, 0, sizeof(Da));
    Da.hDevice = hDevice;
    Da.phAllocationList = &A[I].hAlloc;
    Da.AllocationCount = 1;
    Nt = D3DKMTDestroyAllocation2(&Da);
    if (Nt != 0) {
      LineFail(KMP_O(0), "step=destroy_alloc alloc=%d halloc=0x%X nt=%s", I, A[I].hAlloc, Ktx(Nt));
      Ok = 0;
    }
  }
  if (hQueue != 0) {
    D3DDDI_DESTROYPAGINGQUEUE Dq;

    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = hQueue;
    Nt = D3DKMTDestroyPagingQueue(&Dq);
    if (Nt != 0) {
      LineFail(KMP_O(0), "step=destroy_paging_queue nt=%s", Ktx(Nt));
      Ok = 0;
    }
    hQueue = 0;
  }

  CloseTarget(hAdapter, hDevice);
  if (Ret != 0) {
    return Ret;
  }
  return Ok ? 0 : 1;
}

// ---- segpower ----------------------------------------------------------------------------------------------
// 读 VidMm 记的段属性，核对驱动的两个段都带了待机与休眠保留位。D3DKMT_QUERYSTATISTICS 用 AdapterLuid 定位适配器：
// 先 ADAPTER 取 NbSegments，再对每个段号发 SEGMENT。PowerFlags 在 WDDM3.2 头里是三个 64 位位域
// [SDK: shared/d3dkmthk.h]，位值同 DXGK_SEGMENTFLAGS [SDK: shared/d3dkmddi.h]。
// 段号从 0 起；段 0 是光圈段，段 1 是可扫描内存段。保留位不是四种合法组合之一时判 FAIL 并写取值。
static int
CmdSegPower (void)
{
  LUID                         Luid;
  int                          Ours = 0, Prep, Ok = 1;
  D3DKMT_HANDLE                hAdapter = 0, hDevice = 0;
  D3DKMT_QUERYSTATISTICS       Qs;
  NTSTATUS                     Nt;
  ULONG                        Seg, Segments;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  memset(&Qs, 0, sizeof(Qs));
  Qs.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
  Qs.AdapterLuid = Luid;
  Nt = D3DKMTQueryStatistics(&Qs);
  if (Nt != 0) {
    Say("SEGPOWER FAIL adapter=0x%08lX:0x%08lX ours=%d nt=%s note=D3DKMTQueryStatistics(ADAPTER) failed; no segment read",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, Ntx(Nt));
    g_fail++;                                       // 末行的 fail 按 g_fail 计，只把 Ok 置 0 时 fail 仍是 0
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Segments = Qs.QueryResult.AdapterInformation.NbSegments;
  Say("SEGPOWER adapter=0x%08lX:0x%08lX ours=%d segments=%lu note=PowerFlags read back from D3DKMTQueryStatistics(SEGMENT)",
      (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, (unsigned long)Segments);
  for (Seg = 0; Seg < Segments; Seg++) {
    const D3DKMT_QUERYSTATISTICS_SEGMENT_INFORMATION *Si;
    ULONG64 Standby, Hibernate, Partial;
    uint32_t Bits;

    memset(&Qs, 0, sizeof(Qs));
    Qs.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
    Qs.AdapterLuid = Luid;
    Qs.QuerySegment.SegmentId = Seg;
    Nt = D3DKMTQueryStatistics(&Qs);
    if (Nt != 0) {
      Say("SEGPOWER FAIL seg=%lu nt=%s note=D3DKMTQueryStatistics(SEGMENT) failed", (unsigned long)Seg, Ntx(Nt));
      Ok = 0;
      g_fail++;
      continue;
    }
    Si        = &Qs.QueryResult.SegmentInformation;
    Standby   = (ULONG64)Si->PowerFlags.PreservedDuringStandby;
    Hibernate = (ULONG64)Si->PowerFlags.PreservedDuringHibernate;
    Partial   = (ULONG64)Si->PowerFlags.PartiallyPreservedDuringHibernate;
    Bits      = (uint32_t)(Standby | (Hibernate << 1) | (Partial << 2));
    Say("SEGPOWER seg=%lu aperture=%lu retain=%llu/%llu/%llu (standby/hibernate/partial) legal=%u commit_limit=0x%llX "
        "bytes_committed=0x%llX bytes_resident=0x%llX",
        (unsigned long)Seg, (unsigned long)Si->Aperture, (unsigned long long)Standby, (unsigned long long)Hibernate,
        (unsigned long long)Partial,
        (unsigned)(Bits == 0u || Bits == 1u || Bits == 3u || Bits == 5u) ? 1u : 0u,
        (unsigned long long)Si->CommitLimit, (unsigned long long)Si->BytesCommitted,
        (unsigned long long)Si->BytesResident);
    if (!(Bits == 0u || Bits == 1u || Bits == 3u || Bits == 5u)) {
      Say("SEGPOWER FAIL seg=%lu retain=%llu/%llu/%llu note=not one of 1/1/0, 1/0/1, 1/0/0, 0/0/0 (both hibernate bits "
          "need standby)", (unsigned long)Seg, (unsigned long long)Standby, (unsigned long long)Hibernate,
          (unsigned long long)Partial);
      Ok = 0;
      g_fail++;
    } else {
      g_pass++;                                     // 这个段的保留位是合法组合之一
    }
  }
  if (Segments == 0) {
    Say("SEGPOWER INFO segments=0 note=the adapter reported no segments; nothing to read");
  }
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- dispresume --------------------------------------------------------------------------------------------
// 调 Escape 0x814 让驱动模拟一次固件接管：第一个口写回接管时记下的固件帧缓冲与时序、第二个口待机、停 1 s、
// 再调 RkgDispAdapterPowerUp 接管回来。画面是桌面 → 开机画面约 1 s → 桌面，只切换一次；不做循环、没有参数。
// 需要管理员 + Level 2；驱动只在注册表 PowerCycleTest = 1 时受理（缺省 0 拒绝，原因在内核日志）。
// 每步一行 DISPRESUME，通过时打 DISPRESUME PASS。失败判据：Escape 通道 / 信封 / 内部 status 失败，
// 或驱动报的 Step 不是 0（写回失败、模拟没生效或接管没恢复两个口）。
static const char *
DispResumeClassName (uint32_t Class)
{
  switch (Class) {
    case 0u: return "unchanged";
    case 1u: return "port 0 rewritten by the firmware";
    case 2u: return "port 1 lost";
    case 3u: return "port 0 rewritten by the firmware, port 1 lost";
    default: return "unknown";
  }
}

static int
CmdDispResume (void)
{
  LUID                       Luid;
  int                        Ours = 0, Prep, Ok = 1;
  D3DKMT_HANDLE              hAdapter = 0, hDevice = 0;
  uint8_t                   *Buf;
  uint32_t                   Total = 0;
  int32_t                    Inner = 0;
  DWORD                      Ms = 0;
  NTSTATUS                   Nt;
  rkgpu_esc_hdr             *H;
  rkgpu_esc_disp_resume_out  Out;
  uint32_t                   Expected;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  Buf = EscAlloc(RKGPU_ESC_DISP_RESUME, 0, 0, &Total);
  if (Buf == NULL) {
    Say("DISPRESUME FAIL note=cannot allocate the escape buffer for 0x814");
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }

  Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DISP_RESUME, Buf, Total, &Inner, &Ms);
  H = (rkgpu_esc_hdr *)Buf;
  memset(&Out, 0, sizeof(Out));
  memcpy(&Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(Out));

  if (Nt != 0) {
    Say("DISPRESUME FAIL escape_nt=%s note=D3DKMTEscape(0x814) did not reach the driver (%s)", Ntx(Nt), ChannelHint(Nt));
    Ok = 0;
    g_fail++;
  } else if (Inner != 0) {
    Say("DISPRESUME FAIL inner=%s note=the driver refused the escape (%s); PowerCycleTest must be 1 and the display "
        "context must be up, the reason is in the kernel log", Nts(Inner), StatusHint(RKGPU_ESC_DISP_RESUME, Inner));
    Ok = 0;
    g_fail++;
  } else if (!CheckEnvelope(0, H, Total, RKGPU_ESC_DISP_RESUME) || H->args_size != (uint32_t)sizeof(Out)) {
    Say("DISPRESUME FAIL note=envelope or args_size mismatch after 0x814 (args_out=%u, want %u)", H->args_size,
        (unsigned)sizeof(Out));
    Ok = 0;
    g_fail++;
  } else {
    Expected = ((Out.Port0Wanted != 0u) ? 1u : 0u) | ((Out.Port1Wanted != 0u) ? 2u : 0u);
    Say("DISPRESUME escape ms=%lu status=%s step=%u elapsed_us=%llu", (unsigned long)Ms, Nts(Out.Result.Status),
        (unsigned)Out.Result.Step, (unsigned long long)Out.Result.ElapsedUs);
    Say("DISPRESUME prepare_us=%llu hold_us=%llu powerup_us=%llu prepare_status=%s",
        (unsigned long long)Out.PrepareUs, (unsigned long long)Out.HoldUs, (unsigned long long)Out.PowerUpUs,
        Nts(Out.PrepareStatus));
    Say("DISPRESUME class before=0x%X (%s) after=0x%X (%s) up=0x%X (%s)", (unsigned)Out.ClassBefore,
        DispResumeClassName(Out.ClassBefore), (unsigned)Out.ClassAfter, DispResumeClassName(Out.ClassAfter),
        (unsigned)Out.ClassUp, DispResumeClassName(Out.ClassUp));
    Say("DISPRESUME ports lit=0x%X wanted=0x%X firmware_fb=0x%016llX timing=0x%08X/0x%08X/0x%08X/0x%08X",
        (unsigned)Out.PortsLit, (unsigned)Expected, (unsigned long long)Out.FwScanPa, (unsigned)Out.TimingHTotalHsEnd,
        (unsigned)Out.TimingHactStEnd, (unsigned)Out.TimingVTotalVsEnd, (unsigned)Out.TimingVactStEnd);
    if (Out.Result.Status != 0 || Out.Result.Step != RKGPU_ESC_DISP_RESUME_STEP_DONE) {
      Say("DISPRESUME FAIL step=%u note=steps: 1 = refused (PowerCycleTest or the takeover records), 2 = the firmware "
          "write did not take, 3 = the takeover did not restore the ports; see `escape DISP_RESUME` and `disp.resume:` "
          "in the kernel log", (unsigned)Out.Result.Step);
      Ok = 0;
      g_fail++;
    } else if (Out.PortsLit != Expected) {
      Say("DISPRESUME FAIL ports lit=0x%X wanted=0x%X note=a wanted port is not lit after the takeover",
          (unsigned)Out.PortsLit, (unsigned)Expected);
      Ok = 0;
      g_fail++;
    } else {
      Say("DISPRESUME PASS note=the screen switched once: desktop -> boot picture for about 1 s -> desktop");
      g_pass++;
    }
  }

  free(Buf);
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- wddm27caps --------------------------------------------------------------------------------------------
// 用 D3DKMTQueryAdapterInfo 读 D3DKMT_WDDM_2_7_CAPS 的三个位，判系统一侧的硬件调度状态：
// HwSchSupported = 驱动报的节点支持硬件调度；HwSchEnabled = 当前对这块适配器打开了；
// HwSchEnabledByDefault = 系统的缺省策略是打开 [SDK: shared/d3dkmdt.h、shared/d3dkmthk.h]。
// 只读，不改任何开关。查询失败判 FAIL：驱动报 2.7 及以上，系统应当答这个类型。
static int
CmdWddm27Caps (void)
{
  LUID                  Luid;
  int                   Ours = 0, Prep;
  D3DKMT_HANDLE         hAdapter = 0, hDevice = 0;
  D3DKMT_WDDM_2_7_CAPS  Caps;
  NTSTATUS              Nt;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  memset(&Caps, 0, sizeof(Caps));
  Nt = Qai(hAdapter, KMTQAITYPE_WDDM_2_7_CAPS, &Caps, sizeof(Caps));
  if (Nt != 0) {
    Say("WDDM27 FAIL adapter=0x%08lX:0x%08lX ours=%d nt=%s note=D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS) failed; "
        "the driver reports WDDM 2.7 or above, so the OS should answer this type",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, Ntx(Nt));
    g_fail++;                                       // 末行的 fail 按 g_fail 计
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Say("WDDM27 adapter=0x%08lX:0x%08lX ours=%d HwSchSupported=%u HwSchEnabled=%u HwSchEnabledByDefault=%u raw=0x%08lX "
      "note=read back with D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS)",
      (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, (unsigned)Caps.HwSchSupported,
      (unsigned)Caps.HwSchEnabled, (unsigned)Caps.HwSchEnabledByDefault, (unsigned long)Caps.Value);
  g_pass++;                                         // 判据只有一项：系统答了 2.7 的能力结构
  // driver=1 不表示节点元数据报了 ContextSchedulingSupported（开发板实测）：
  // HwSchSupported 跟驱动在 StartDevice 里问没问过系统走，与节点元数据无关。
  Say("WDDM27 INFO driver=1 means the driver asked the OS for hardware scheduling in StartDevice (switch HwSch 1 or 2), not "
      "the node metadata; enabled=1 means the OS has hardware scheduling on for this adapter (Parameters\\HwSch of the driver "
      "is a separate switch)");
  CloseTarget(hAdapter, hDevice);
  return 0;
}

// ---- wddmcaps ----------------------------------------------------------------------------------------------
// 读系统一侧四代能力结构：2.7、2.9、3.0、3.1 各一次 D3DKMTQueryAdapterInfo，逐位打印。2.7 的硬件调度是三个布尔位，
// 2.9 起换成 2 位的支持状态（DXGK_FEATURE_SUPPORT_*）[SDK: shared/d3dkmdt.h]。只读，不改注册表、不改驱动开关。
// 判据：2.7 必须有答案（驱动报 3.2、系统是 26100）——查询失败判 FAIL；2.9 以上查不到只记 INFO：系统给不给这一代的
// 结构本身就是这一单要看的东西。
static int
CmdWddmCaps (void)
{
  LUID                  Luid;
  int                   Ours = 0, Prep;
  D3DKMT_HANDLE         hAdapter = 0, hDevice = 0;
  D3DKMT_WDDM_2_7_CAPS  C27;
  D3DKMT_WDDM_2_9_CAPS  C29;
  D3DKMT_WDDM_3_0_CAPS  C30;
  D3DKMT_WDDM_3_1_CAPS  C31;
  NTSTATUS              Nt;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  memset(&C27, 0, sizeof(C27));
  Nt = Qai(hAdapter, KMTQAITYPE_WDDM_2_7_CAPS, &C27, sizeof(C27));
  if (Nt != 0) {
    LineFail(9, "caps=2.7 nt=%s adapter=0x%08lX:0x%08lX ours=%d note=D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS) failed; "
             "the driver reports WDDM 3.2, so the OS should answer this type",
             Ntx(Nt), (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours);
  } else {
    Say("WDDMCAPS 2.7 adapter=0x%08lX:0x%08lX ours=%d HwSchSupported=%u HwSchEnabled=%u HwSchEnabledByDefault=%u "
        "IndependentVidPnVSyncControl=%u raw=0x%08lX",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, (unsigned)C27.HwSchSupported,
        (unsigned)C27.HwSchEnabled, (unsigned)C27.HwSchEnabledByDefault, (unsigned)C27.IndependentVidPnVSyncControl,
        (unsigned long)C27.Value);
    g_pass++;                                       // 判据只有 2.7 这一项；2.9 以上只记录
  }
  memset(&C29, 0, sizeof(C29));
  Nt = Qai(hAdapter, KMTQAITYPE_WDDM_2_9_CAPS, &C29, sizeof(C29));
  if (Nt != 0) {
    LineInfo(9, "caps=2.9 nt=%s adapter=0x%08lX:0x%08lX ours=%d note=only INFO: the OS may not answer a level above the "
             "driver's own; nothing was changed", Ntx(Nt), (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours);
  } else {
    Say("WDDMCAPS 2.9 adapter=0x%08lX:0x%08lX ours=%d HwSchSupportState=%u HwSchEnabled=%u SelfRefreshMemorySupported=%u "
        "raw=0x%08lX",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, (unsigned)C29.HwSchSupportState,
        (unsigned)C29.HwSchEnabled, (unsigned)C29.SelfRefreshMemorySupported, (unsigned long)C29.Value);
  }
  memset(&C30, 0, sizeof(C30));
  Nt = Qai(hAdapter, KMTQAITYPE_WDDM_3_0_CAPS, &C30, sizeof(C30));
  if (Nt != 0) {
    LineInfo(9, "caps=3.0 nt=%s adapter=0x%08lX:0x%08lX ours=%d note=only INFO: the OS may not answer a level above the "
             "driver's own; nothing was changed", Ntx(Nt), (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours);
  } else {
    Say("WDDMCAPS 3.0 adapter=0x%08lX:0x%08lX ours=%d HwFlipQueueSupportState=%u HwFlipQueueEnabled=%u "
        "DisplayableSupported=%u raw=0x%08lX",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, (unsigned)C30.HwFlipQueueSupportState,
        (unsigned)C30.HwFlipQueueEnabled, (unsigned)C30.DisplayableSupported, (unsigned long)C30.Value);
  }
  memset(&C31, 0, sizeof(C31));
  Nt = Qai(hAdapter, KMTQAITYPE_WDDM_3_1_CAPS, &C31, sizeof(C31));
  if (Nt != 0) {
    LineInfo(9, "caps=3.1 nt=%s adapter=0x%08lX:0x%08lX ours=%d note=only INFO: the OS may not answer a level above the "
             "driver's own; nothing was changed", Ntx(Nt), (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours);
  } else {
    Say("WDDMCAPS 3.1 adapter=0x%08lX:0x%08lX ours=%d NativeGpuFenceSupported=%u raw=0x%08lX",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, (unsigned)C31.NativeGpuFenceSupported,
        (unsigned long)C31.Value);
  }
  CloseTarget(hAdapter, hDevice);
  return 0;
}

// ---- features ----------------------------------------------------------------------------------------------
// 用 D3DKMTIsFeatureEnabled 逐个问系统：驱动类特性 0～5、31～37（值等于 DXGK_DRIVER_FEATURE_*，见 d3dukmdt.h 的
// DXGK_FEATURE_ID：高 4 位类别，驱动类为 0）。结果结构 DXGK_ISFEATUREENABLED_RESULT 有版本与四个位
// [SDK: shared/d3dukmdt.h；shared/d3dkmthk.h]。只读。调用失败判 FAIL：这是 3.2 特性接口在系统
// 一侧的入口，26100 对本驱动应当答得出来；答不出来正是这一单要查的。
typedef struct FEATNAME {
  unsigned    Id;     // DXGK_DRIVER_FEATURE_* 的数值（= DXGK_FEATURE_ID 的驱动类取值）
  const char *Name;
} FEATNAME;

static const FEATNAME FeatNames[] = {
  {  0, "HWSCH" },
  {  1, "HWFLIPQUEUE" },
  {  2, "LDA_GPUPV" },
  {  3, "KMD_SIGNAL_CPU_EVENT" },
  {  4, "USER_MODE_SUBMISSION" },
  {  5, "SHARE_BACKING_STORE_WITH_KMD" },
  { 31, "SAMPLE" },
  { 32, "PAGE_BASED_MEMORY_MANAGER" },
  { 33, "KERNEL_MODE_TESTING" },
  { 34, "64K_PT_DEMOTION_FIX" },
  { 35, "GPUPV_PRESENT_HWQUEUE" },
  { 36, "GPUVAIOMMU" },
  { 37, "NATIVE_FENCE" },
};

static int
CmdFeatures (void)
{
  LUID                    Luid;
  int                     Ours = 0, Prep, I;
  D3DKMT_HANDLE           hAdapter = 0, hDevice = 0;
  D3DKMT_ISFEATUREENABLED Q;
  NTSTATUS                Nt;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  for (I = 0; I < (int)(sizeof(FeatNames) / sizeof(FeatNames[0])); I++) {
    memset(&Q, 0, sizeof(Q));
    Q.hAdapter = hAdapter;
    Q.FeatureId = (DXGK_FEATURE_ID)FeatNames[I].Id;
    Nt = D3DKMTIsFeatureEnabled(&Q);
    if (Nt != 0) {
      LineFail(10, "id=%u name=%s nt=%s adapter=0x%08lX:0x%08lX ours=%d note=D3DKMTIsFeatureEnabled failed; the driver "
               "reports WDDM 3.2, so the OS should answer every driver feature",
               FeatNames[I].Id, FeatNames[I].Name, Ntx(Nt), (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours);
      continue;
    }
    Say("FEATURE id=%u name=%s version=%u enabled=%u known=%u drv=%u cfg=%u raw=0x%04X",
        FeatNames[I].Id, FeatNames[I].Name, (unsigned)Q.Result.Version, (unsigned)Q.Result.Enabled,
        (unsigned)Q.Result.KnownFeature, (unsigned)Q.Result.SupportedByDriver, (unsigned)Q.Result.SupportedOnCurrentConfig,
        (unsigned)Q.Result.Value);
    g_pass++;                                       // 每个特性一项：系统答了这一问
  }
  CloseTarget(hAdapter, hDevice);
  return 0;
}

// ---- protsess -----------------------------------------------------------------------------------------
// 受保护会话探针：沿用找适配器与 -Adapter 的做法（PrepareCounters = 枚举认适配器 → OpenAdapterFromLuid → CreateDevice），
// D3DKMTCreateSynchronizationObject2 建监控栅栏（D3DDDI_MONITORED_FENCE，初值 0），再 D3DKMTCreateProtectedSession
// （设备 + 栅栏，不带私有数据）。驱动不挂 DxgkDdiCreateProtectedSession / DestroyProtectedSession，应用的调用由
// dxgkrnl 直接回失败；驱动没挂会话 DDI 时系统回哪个码没有文档约定，PROTSESS 行的取值由板上定。
// 判据：建失败 = PASS；建成功 = FAIL（先 D3DKMTQueryProtectedSessionStatus 再 D3DKMTDestroyProtectedSession，系统
// 一侧的会话状态与拆除结果只记录）；没认到我们的适配器 = SKIP（AcquireTarget 返回 2，末行 pass=0、skip=1，退出 0）。
// 只读：不发诊断 Escape、不改注册表、不开窗口。
// [SDK: shared/d3dkmthk.h（会话三个结构）、:139-143（同步对象）、:6084-6086（gdi32 导出）、
//  shared/d3dukmdt.h（D3DDDI_MONITORED_FENCE）、:1837-1900（SYNCHRONIZATIONOBJECTINFO2）]

// D3DKMTCreateProtectedSession 可能回的 NTSTATUS 名（ntstatus.h 的常见项；表外的写 "?"，板上拿到新码再补）
static const char *
PsStName (LONG St)
{
  switch ((ULONG)St) {
  case 0x00000000UL: return "OK";
  case 0xC0000002UL: return "NOT_IMPLEMENTED";
  case 0xC0000008UL: return "INVALID_HANDLE";
  case 0xC000000DUL: return "INVALID_PARAMETER";
  case 0xC0000010UL: return "INVALID_DEVICE_REQUEST";
  case 0xC0000017UL: return "NO_MEMORY";
  case 0xC0000022UL: return "ACCESS_DENIED";
  case 0xC000009AUL: return "INSUFFICIENT_RESOURCES";
  case 0xC00000BBUL: return "NOT_SUPPORTED";
  default:           return "?";
  }
}

static int
CmdProtSess (void)
{
  LUID                                Luid;
  int                                 Ours = 0, Prep, HaveSession, Ret;
  D3DKMT_HANDLE                       hAdapter = 0, hDevice = 0;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 So;
  D3DKMT_CREATEPROTECTEDSESSION       Ps;
  D3DKMT_QUERYPROTECTEDSESSIONSTATUS  Qs;
  D3DKMT_DESTROYPROTECTEDSESSION      Dp;
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  NTSTATUS                            Nt;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep == 2) {
    // 没认到我们的适配器：SKIP（枚举行与原因 AcquireTarget 已打）
    Say("TEST protsess_rejected SKIP note=no RK3588/Mali render adapter; nothing was created");
    g_skip++;
    return 2;
  }
  if (Prep != 1) {
    return 1;                               // 枚举或打开失败：FAIL 行已记（T4A-03 / T4A-00）
  }

  // 监控栅栏：受保护会话必须挂一个（D3DKMT_CREATEPROTECTEDSESSION.hSyncObject），初值 0
  memset(&So, 0, sizeof(So));
  So.hDevice = hDevice;
  So.Info.Type = D3DDDI_MONITORED_FENCE;
  So.Info.MonitoredFence.InitialFenceValue = 0;
  Nt = D3DKMTCreateSynchronizationObject2(&So);
  if (Nt != 0) {
    LineFail(11, "create_fence_nt=%s adapter=0x%08lX:0x%08lX note=the monitored fence for the protected session could not "
             "be created; the session itself was not attempted", Ntx(Nt),
             (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart);
    CloseTarget(hAdapter, hDevice);
    return 1;
  }

  // 受保护会话：设备 + 栅栏，不带私有数据；预期 dxgkrnl 直接回失败
  memset(&Ps, 0, sizeof(Ps));
  Ps.hDevice = hDevice;
  Ps.hSyncObject = So.hSyncObject;
  Nt = D3DKMTCreateProtectedSession(&Ps);
  Say("PROTSESS adapter=0x%08lX:0x%08lX ours=%d create=%s (%s) handle=0x%08lX",
      (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, Ours, Ntx(Nt), PsStName(Nt),
      (unsigned long)Ps.hHandle);
  HaveSession = (Nt == 0);
  if (HaveSession) {
    // 预期之外建成功了：先问状态再拆会话（顺序照，取值只记录
    memset(&Qs, 0, sizeof(Qs));
    Qs.hHandle = Ps.hHandle;
    Nt = D3DKMTQueryProtectedSessionStatus(&Qs);
    Say("PROTSESS query=%s (%s) status=%u", Ntx(Nt), PsStName(Nt), (unsigned)Qs.Status);
    memset(&Dp, 0, sizeof(Dp));
    Dp.hHandle = Ps.hHandle;
    Nt = D3DKMTDestroyProtectedSession(&Dp);
    Say("PROTSESS destroy=%s (%s)", Ntx(Nt), PsStName(Nt));
  }

  // 拆栅栏（创建成功就拆，无论会话建没建成），设备与适配器经 CloseTarget 拆
  memset(&Ds, 0, sizeof(Ds));
  Ds.hSyncObject = So.hSyncObject;
  Nt = D3DKMTDestroySynchronizationObject(&Ds);
  if (Nt != 0) {
    LineInfo(11, "destroy_fence_nt=%s note=the monitored fence could not be destroyed", Ntx(Nt));
  }
  CloseTarget(hAdapter, hDevice);

  if (HaveSession) {
    Say("TEST protsess_rejected FAIL adapter=0x%08lX:0x%08lX handle=0x%08lX note=the protected session was created; the "
        "driver must not provide it (no video protected region, no hardware DRM); see the kernel log",
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, (unsigned long)Ps.hHandle);
    g_fail++;
    Ret = 1;
  } else {
    Say("TEST protsess_rejected PASS note=create failed as expected: the driver provides no protected session DDIs, "
        "dxgkrnl refused the call");
    g_pass++;
    Ret = 0;
  }
  return Ret;
}

// escmatrix：在本驱动的适配器上建设备，对只读的码逐个发一次参数合法的请求，记录每码的
// DDI 返回值（nt）与信封 status。宿主与来宾各跑一次，两份记录供对照（来宾属性 RKGPU_ESCF_GUEST 的判据按
// docs\virtualization\kmd-pv\escape-policy\testing.md 的预期表判，本子命令只记录，不判 PASS/FAIL）。
// 只发只读的码：0x800、0xE00、0xE01、0xE03、0xE04、0xE08、0xC00、0xC04、0xC40、0xC80；0xC0B 与 0xC0C 成对发
// （建了马上毁）；另发一个码表外的码（0xD00）与一次带 DriverKnownEscape 标志的 0xE00。写寄存器（0x802/0x803）、
// 写物理内存（0x812）、电源、复位、ENGINE_CTL、DISP_RESUME、DISP_HDCP 一律不发。
// 只读请求表里两个码的补注：
//   0x816 BSTOR_PEEK 是只读请求，本子命令不发（它的入参要带一块已建共享分配的 Label，参数合法的做法在 bstor 里）；
//     带 Flags 的 bit0 时它会先写后备存储 16 字节，不算只读——只读的用法是 Flags = 0。
//   0x817 CPUEV_FIRE 会置位调用者的 CPU 事件（进待报环，工作项随后异步置位一次），跳过不发；它的验证在 cpuevent 里。
// 0x800 与 0xE04 是管理级：非管理员跑时信封回 EACCES，同样是记录。没有本驱动的适配器时打原因、非 0 退出。
static void
EscMatrixRow (uint32_t Code, const char *Name, NTSTATUS Nt, int32_t Inner, const char *Note)
{
  if (Note[0] != '\0') {
    Say("ESC code=0x%03X name=%s nt=%s status=0x%08X %s", Code, Name, Ntx(Nt), (unsigned)(uint32_t)Inner, Note);
  } else {
    Say("ESC code=0x%03X name=%s nt=%s status=0x%08X", Code, Name, Ntx(Nt), (unsigned)(uint32_t)Inner);
  }
}

static int
CmdEscMatrix (void)
{
  AINFO        *Infos;
  ULONG         Count = 0;
  LUID          Luid;
  int           Ours = 0, Have, N = 0, I;
  D3DKMT_HANDLE hAdapter = 0, hDevice = 0;
  // 只读单码（0xC0B/0xC0C 的成对发送、码表外的码与带 DriverKnownEscape 的 0xE00 在下面单独走）
  static const uint32_t Codes[] = {
    RKGPU_ESC_GET_STATE, RKGPU_ESC_LOOPBACK, RKGPU_ESC_DIAG_COUNTERS, RKGPU_ESC_DISP_STATE,
    RKGPU_ESC_DISP_LINK, RKGPU_ESC_VIDEO_STATE, RKGPU_ESC_PANTHOR_DEV_QUERY, RKGPU_ESC_VM_GET_STATE,
    RKGPU_ESC_VERSION, RKGPU_ESC_DEVICE_INFO,
  };

  Have = AcquireTarget(0, &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    // 判定不出本驱动的适配器是这一行的硬失败：判据输入缺一份，静默 INFO 会把误配当成记录
    Say("ESC note=no RK3588/Mali render adapter: check the driver install in the guest, or pass -Adapter <luid>");
    g_fail++;
    return 1;
  }
  free(Infos);
  if (!OpenTarget(0, Luid, &hAdapter, &hDevice, 1)) {
    g_fail++;
    return 1;
  }

  for (I = 0; I < (int)(sizeof(Codes) / sizeof(Codes[0])); I++) {
    uint32_t       Code = Codes[I];
    const ESCINFO *Info = EscFind(Code);
    uint32_t       Total, Extra = 0, J;
    uint8_t       *Buf;
    NTSTATUS       Nt;
    int32_t        Inner = 0;

    if (Code == RKGPU_ESC_LOOPBACK) {
      Extra = 16;                                        // 回环码要带一小段载荷，参数才合法
    }
    Buf = EscAlloc(Code, 0, Extra, &Total);
    if (Buf == NULL) {
      Say("ESC code=0x%03X name=%s nt=0xC000009A status=0x00000000 note=out of memory", Code,
          Info != NULL ? Info->Name : "none");
      g_fail++;
      break;
    }
    if (Code == RKGPU_ESC_LOOPBACK) {
      uint8_t State = 0x5A;

      ((rkgpu_esc_loopback *)(Buf + RKGPU_ESC_ARGS_OFFSET))->size = Extra;
      for (J = 0; J < Extra; J++) {
        Buf[RKGPU_ESC_LOOPBACK_DATA_OFFSET + J] = (uint8_t)(State + J);
      }
    } else if (Code == RKGPU_ESC_PANTHOR_DEV_QUERY) {
      // 只问大小：pointer = 0 时内核只回写结构大小（rk3588gpu_uapi.h 的注释），参数合法
      struct rkgpu_panthor_dev_query *Q = (struct rkgpu_panthor_dev_query *)(Buf + RKGPU_ESC_ARGS_OFFSET);

      Q->type = RKGPU_PANTHOR_DEV_QUERY_GPU_INFO;
      Q->size = 0;
      Q->pointer = 0;
    }
    // 其余码的合法入参全 0：0xC04 vm_id=0（本进程的 VM）、0xC40/0xC80/0x800/0xE01/0xE03/0xE04/0xE08 无入参
    Nt = EscSend(hAdapter, hDevice, Code, Buf, Total, &Inner, NULL);
    EscMatrixRow(Code, Info != NULL ? Info->Name : "none", Nt, Inner, "");
    N++;
    free(Buf);
  }

  // 0xC0B 与 0xC0C 成对：建了马上毁。建失败（含非管理员被拒）就不发毁：没有 handle 可毁
  {
    struct rkgpu_panthor_tiler_heap_create HC;
    NTSTATUS                               Nt = 0;
    int32_t                                Inner = 0;

    if (HeapEscCreate(hAdapter, hDevice, 0, KMP_HEAP_INITIAL, KMP_HEAP_CHUNK, KMP_HEAP_MAX_CHUNKS, KMP_HEAP_TARGET, &HC,
                      &Nt, &Inner)) {
      EscMatrixRow(RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE, "PANTHOR_TILER_HEAP_CREATE", Nt, Inner, "");
      N++;
      HeapEscDestroy(hAdapter, hDevice, HC.handle, &Nt, &Inner);
      EscMatrixRow(RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY, "PANTHOR_TILER_HEAP_DESTROY", Nt, Inner, "");
      N++;
    } else {
      EscMatrixRow(RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE, "PANTHOR_TILER_HEAP_CREATE", Nt, Inner, "note=create failed, destroy not sent");
    }
  }

  // 码表外的码：信封只有 32 B 头。驱动按码拒绝（ChannelHint 的"code not in the driver's table"），记录 nt
  {
    uint32_t       Total = Align8(RKGPU_ESC_ARGS_OFFSET);
    uint8_t       *Buf = (uint8_t *)calloc(1, Total);
    NTSTATUS       Nt;
    int32_t        Inner = 0;

    if (Buf == NULL) {
      Say("ESC code=0xD00 name=none nt=0xC000009A status=0x00000000 note=out of memory");
      g_fail++;
    } else {
      Nt = EscSend(hAdapter, hDevice, 0xD00, Buf, Total, &Inner, NULL);
      EscMatrixRow(0xD00, "none", Nt, Inner, "note=code outside the table");
      N++;
      free(Buf);
    }
  }

  // 带 DriverKnownEscape 标志的 0xE00：EscSend 不带这个标志，这里单发一次。数据仍是 0xE00 的回环信封
  // （系统对带标志的数据有自己的解释，见到什么记什么，供 T4 的安全虚拟机基线对照）
  {
    uint32_t       Total, J;
    uint8_t       *Buf = EscAlloc(RKGPU_ESC_LOOPBACK, 0, 16, &Total);
    rkgpu_esc_hdr *H;
    D3DKMT_ESCAPE  E;
    NTSTATUS       Nt;
    int32_t        Inner = 0;

    if (Buf == NULL) {
      Say("ESC code=0xE00 name=LOOPBACK nt=0xC000009A status=0x00000000 note=out of memory");
      g_fail++;
    } else {
      uint8_t State = 0xA5;

      H = (rkgpu_esc_hdr *)Buf;
      H->magic = RKGPU_ESC_MAGIC;
      H->abi = RKGPU_WDDM_ABI_VERSION;
      H->total_size = Total;
      H->status = 0;
      H->code = RKGPU_ESC_LOOPBACK;
      ((rkgpu_esc_loopback *)(Buf + RKGPU_ESC_ARGS_OFFSET))->size = 16;
      for (J = 0; J < 16; J++) {
        Buf[RKGPU_ESC_LOOPBACK_DATA_OFFSET + J] = (uint8_t)(State + J);
      }
      memset(&E, 0, sizeof(E));
      E.hAdapter = hAdapter;
      E.hDevice = hDevice;
      E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
      E.Flags.DriverKnownEscape = 1;                     // d3dukmdt.h：0x40，私有数据按系统已知结构解释
      E.pPrivateDriverData = Buf;
      E.PrivateDriverDataSize = Total;
      Nt = D3DKMTEscape(&E);
      Inner = (Nt == 0) ? H->status : 0;
      EscMatrixRow(RKGPU_ESC_LOOPBACK, "LOOPBACK", Nt, Inner, "note=driver_known_escape=1");
      N++;
      free(Buf);
    }
  }

  CloseTarget(hAdapter, hDevice);
  g_escMatrixCodes = N;
  return 0;
}

// ---- hwcnt：Mali 硬件性能计数器（Escape 0x815，文档 KMD-DIAG-HWC） --------------------------------------------------
// 按 -Samples 次数、-IntervalMs 间隔发 0x815。每次驱动采一个样本，并把环形缓冲里上次之后的全部样本原样返回；
// 本工具把同一次返回的样本按块相加（固件每次采样后清零计数器，样本里是增量），打印块头与非零计数器。
// 需要管理员 + Level 2；驱动只在 Parameters\HwCounters 为 1 时取到样本，否则返回原因 switch-off，本工具判 FAIL。
// 计数器名按下标取自 Arm 的 Mali-G710 硬件布局（libGPUCounters 的 hardwarelayout/Mali-G710.xml，MIT，Copyright Arm Limited）；
// mesa 把 G610 的性能计数器归到 G710 这一份布局。没有名字的下标打印为 c<下标>。
#define KMP_HWC_SAMPLES_DEF   5ul
#define KMP_HWC_SAMPLES_MAX   1000ul
#define KMP_HWC_INTERVAL_DEF  1000ul
#define KMP_HWC_INTERVAL_MAX  60000ul
#define KMP_HWC_SAMPLE_MAX    8192u    // 本工具接受的单个样本上限（字节）；本板 6400
#define KMP_HWC_OUT_CAP       ((uint32_t)sizeof(rkgpu_esc_hwc_out) + RKGPU_HWC_RING_MAX * KMP_HWC_SAMPLE_MAX)
#define KMP_HWC_LINE_SOFT     3500u    // 一行写到这么长就换行续写（KMP_LINE 是硬上限）

static unsigned long g_hwcSamples = KMP_HWC_SAMPLES_DEF;
static unsigned long g_hwcIntervalMs = KMP_HWC_INTERVAL_DEF;
static int           g_hwcGiven;       // 给了 -IntervalMs：别的子命令不接受（-Samples 另由 main 按子命令核）

static const char *const HwcFeNames[RKGPU_HWC_BLOCK_VALUES] = {   // 前端，35 个
  [4] = "GPU_ACTIVE", [5] = "MCU_ACTIVE", [6] = "GPU_ITER_ACTIVE", [7] = "MMU_FLUSH_COUNT", [10] = "GPU_IRQ_ACTIVE",
  [11] = "GPU_IRQ_COUNT", [12] = "CACHE_FLUSH_CYCLES", [13] = "CACHE_FLUSH", [16] = "ITER_TILER_ACTIVE",
  [17] = "ITER_TILER_JOB_COMPLETED", [18] = "ITER_TILER_IDVS_TASK_COMPLETED", [20] = "ITER_TILER_IRQ_ACTIVE",
  [22] = "ITER_TILER_READY_BLOCKED", [23] = "ITER_TILER_EP_DRAIN", [24] = "ITER_COMP_ACTIVE",
  [25] = "ITER_COMP_JOB_COMPLETED", [26] = "ITER_COMP_TASK_COMPLETED", [28] = "ITER_COMP_IRQ_ACTIVE",
  [30] = "ITER_COMP_READY_BLOCKED", [31] = "ITER_COMP_EP_DRAIN", [32] = "ITER_FRAG_ACTIVE",
  [33] = "ITER_FRAG_JOB_COMPLETED", [34] = "ITER_FRAG_TASK_COMPLETED", [36] = "ITER_FRAG_IRQ_ACTIVE",
  [38] = "ITER_FRAG_READY_BLOCKED", [40] = "CEU_ACTIVE", [45] = "LSU_ACTIVE", [48] = "CSHWIF0_ENABLED",
  [51] = "CSHWIF0_WAIT_BLOCKED", [52] = "CSHWIF1_ENABLED", [55] = "CSHWIF1_WAIT_BLOCKED", [56] = "CSHWIF2_ENABLED",
  [59] = "CSHWIF2_WAIT_BLOCKED", [60] = "CSHWIF3_ENABLED", [63] = "CSHWIF3_WAIT_BLOCKED",
};
static const char *const HwcTilerNames[RKGPU_HWC_BLOCK_VALUES] = {   // tiler，23 个
  [4] = "TILER_ACTIVE", [6] = "TRIANGLES", [7] = "LINES", [8] = "POINTS", [9] = "FRONT_FACING", [10] = "BACK_FACING",
  [11] = "PRIM_VISIBLE", [12] = "PRIM_CULLED", [13] = "PRIM_CLIPPED", [14] = "PRIM_SAT_CULLED", [17] = "BUS_READ",
  [18] = "BUS_WRITE_UTLB0", [19] = "BUS_WRITE_UTLB1", [21] = "IDVS_POS_SHAD_REQ", [22] = "IDVS_POS_SHAD_WAIT",
  [23] = "IDVS_POS_SHAD_STALL", [24] = "IDVS_POS_FIFO_FULL", [26] = "VCACHE_HIT", [27] = "VCACHE_MISS",
  [34] = "IDVS_VBU_HIT", [35] = "IDVS_VBU_MISS", [37] = "IDVS_VAR_SHAD_REQ", [38] = "IDVS_VAR_SHAD_STALL",
};
static const char *const HwcMemsysNames[RKGPU_HWC_BLOCK_VALUES] = {   // L2 与 MMU，45 个
  [4] = "MMU_REQUESTS", [5] = "MMU_TABLE_READS_L3", [6] = "MMU_TABLE_READS_L2", [7] = "MMU_HIT_L3", [8] = "MMU_HIT_L2",
  [12] = "L2_RD_MSG_IN_EVICT", [13] = "L2_RD_MSG_IN_CU", [16] = "L2_RD_MSG_IN", [17] = "L2_RD_MSG_IN_STALL",
  [18] = "L2_WR_MSG_IN", [19] = "L2_WR_MSG_IN_STALL", [20] = "L2_SNP_MSG_IN", [21] = "L2_SNP_MSG_IN_STALL",
  [22] = "L2_RD_MSG_OUT", [23] = "L2_RD_MSG_OUT_STALL", [24] = "L2_WR_MSG_OUT", [25] = "L2_ANY_LOOKUP",
  [26] = "L2_READ_LOOKUP", [27] = "L2_WRITE_LOOKUP", [28] = "L2_EXT_SNOOP_LOOKUP", [29] = "L2_EXT_READ",
  [30] = "L2_EXT_READ_NOSNP", [31] = "L2_EXT_READ_UNIQUE", [32] = "L2_EXT_READ_BEATS", [33] = "L2_EXT_AR_STALL",
  [34] = "L2_EXT_AR_CNT_Q1", [35] = "L2_EXT_AR_CNT_Q2", [36] = "L2_EXT_AR_CNT_Q3", [37] = "L2_EXT_RRESP_0_127",
  [38] = "L2_EXT_RRESP_128_191", [39] = "L2_EXT_RRESP_192_255", [40] = "L2_EXT_RRESP_256_319",
  [41] = "L2_EXT_RRESP_320_383", [42] = "L2_EXT_WRITE", [43] = "L2_EXT_WRITE_NOSNP_FULL", [44] = "L2_EXT_WRITE_NOSNP_PTL",
  [45] = "L2_EXT_WRITE_SNP_FULL", [46] = "L2_EXT_WRITE_SNP_PTL", [47] = "L2_EXT_WRITE_BEATS", [48] = "L2_EXT_W_STALL",
  [49] = "L2_EXT_AW_CNT_Q1", [50] = "L2_EXT_AW_CNT_Q2", [51] = "L2_EXT_AW_CNT_Q3", [52] = "L2_EXT_SNOOP",
  [53] = "L2_EXT_SNOOP_STALL",
};
static const char *const HwcShaderNames[RKGPU_HWC_BLOCK_VALUES] = {   // 着色器核心，57 个
  [4] = "FRAG_ACTIVE", [5] = "FRAG_PRIMITIVES_OUT", [6] = "FRAG_PRIM_RAST", [7] = "FRAG_FPK_ACTIVE", [9] = "FRAG_WARPS",
  [10] = "FRAG_PARTIAL_QUADS_RAST", [11] = "FRAG_QUADS_RAST", [12] = "FRAG_QUADS_EZS_TEST", [13] = "FRAG_QUADS_EZS_UPDATE",
  [14] = "FRAG_QUADS_EZS_KILL", [15] = "FRAG_LZS_TEST", [16] = "FRAG_LZS_KILL", [17] = "WARP_REG_SIZE_64",
  [18] = "FRAG_PTILES", [19] = "FRAG_TRANS_ELIM", [20] = "QUAD_FPK_KILLER", [21] = "FULL_QUAD_WARPS",
  [22] = "COMPUTE_ACTIVE", [23] = "COMPUTE_TASKS", [24] = "COMPUTE_WARPS", [26] = "EXEC_CORE_ACTIVE",
  [27] = "EXEC_INSTR_FMA", [28] = "EXEC_INSTR_CVT", [29] = "EXEC_INSTR_SFU", [31] = "EXEC_INSTR_DIVERGED",
  [32] = "EXEC_ICACHE_MISS", [33] = "EXEC_STARVE_ARITH", [34] = "CALL_BLEND_SHADER", [35] = "TEX_MSGI_NUM_FLITS",
  [36] = "TEX_DFCH_CLK_STALLED", [37] = "TEX_TFCH_CLK_STALLED", [38] = "TEX_TFCH_STARVED_PENDING_DATA_FETCH",
  [39] = "TEX_FILT_NUM_OPERATIONS", [40] = "TEX_FILT_NUM_FXR_OPERATIONS", [41] = "TEX_FILT_NUM_FST_OPERATIONS",
  [42] = "TEX_MSGO_NUM_MSG", [43] = "TEX_MSGO_NUM_FLITS", [44] = "LS_MEM_READ_FULL", [45] = "LS_MEM_READ_SHORT",
  [46] = "LS_MEM_WRITE_FULL", [47] = "LS_MEM_WRITE_SHORT", [48] = "LS_MEM_ATOMIC", [49] = "VARY_INSTR",
  [50] = "VARY_SLOT_32", [51] = "VARY_SLOT_16", [52] = "ATTR_INSTR", [53] = "SHADER_CORE_ACTIVE", [54] = "BEATS_RD_FTC",
  [55] = "BEATS_RD_FTC_EXT", [56] = "BEATS_RD_LSC", [57] = "BEATS_RD_LSC_EXT", [58] = "BEATS_RD_TEX",
  [59] = "BEATS_RD_TEX_EXT", [60] = "BEATS_RD_OTHER", [61] = "BEATS_WR_LSC_OTHER", [62] = "BEATS_WR_TIB",
  [63] = "BEATS_WR_LSC_WB",
};

static const char *
HwcBlockName (uint32_t Type)
{
  switch (Type) {
    case RKGPU_HWC_BLK_FE:     return "fe";
    case RKGPU_HWC_BLK_TILER:  return "tiler";
    case RKGPU_HWC_BLK_MEMSYS: return "memsys";
    case RKGPU_HWC_BLK_SHADER: return "shader";
    default:                   return "none";
  }
}

static const char *
HwcCounterName (uint32_t Type, uint32_t Index)
{
  const char *const *T = NULL;

  switch (Type) {
    case RKGPU_HWC_BLK_FE:     T = HwcFeNames;     break;
    case RKGPU_HWC_BLK_TILER:  T = HwcTilerNames;  break;
    case RKGPU_HWC_BLK_MEMSYS: T = HwcMemsysNames; break;
    case RKGPU_HWC_BLK_SHADER: T = HwcShaderNames; break;
    default:                   break;
  }
  return (T != NULL && Index < RKGPU_HWC_BLOCK_VALUES) ? T[Index] : NULL;
}

static const char *
HwcReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKGPU_HWC_R_OK:         return "ok";
    case RKGPU_HWC_R_SWITCH_OFF: return "switch-off (Parameters\\HwCounters is not 1)";
    case RKGPU_HWC_R_BAD_ARGS:   return "bad-args (flags must be 0)";
    case RKGPU_HWC_R_BUSY:       return "busy (bring-up, reset or power transition in progress)";
    case RKGPU_HWC_R_NOT_READY:  return "not-ready (GPU off or firmware not running)";
    case RKGPU_HWC_R_NOT_ACTIVE: return "not-active (switch is 1 but enabling failed; see the hwc: lines in the kernel log)";
    case RKGPU_HWC_R_TIMEOUT:    return "timeout (PERFCNT_SAMPLE not acknowledged)";
    default:                     return "unknown";
  }
}

// 一行写到 KMP_HWC_LINE_SOFT 就输出并以 Head 开新的一行，使一个块的计数器分成几行而不被 KMP_LINE 截断
static void
HwcAppend (char *Line, size_t *Len, const char *Head, const char *Item)
{
  size_t Add = strlen(Item);

  if (*Len + Add > KMP_HWC_LINE_SOFT) {
    Say("%s", Line);
    *Len = (size_t)snprintf(Line, KMP_LINE, "%s cont", Head);
  }
  *Len += (size_t)snprintf(Line + *Len, KMP_LINE - *Len, " %s", Item);
}

// 一次返回的样本按块相加并打印。返回前端块的 GPU_ACTIVE 之和（没有数据时为 0）。
static uint64_t
HwcPrintSamples (unsigned long Round, const rkgpu_esc_hwc_out *Out, const uint8_t *Samples, const rkgpu_hwc_layout *L)
{
  uint64_t Acc[RKGPU_HWC_BLOCK_VALUES];
  uint64_t GpuActive = 0;
  uint32_t B;

  for (B = 0; B < L->block_count; B++) {
    uint32_t Inst;
    uint32_t Type = RkgpuHwcBlockOf(L, B, &Inst);
    uint32_t WithData = 0;
    uint32_t EnOr = 0;
    uint64_t Ts = 0;
    uint32_t S;
    uint32_t C;
    char     Head[64];
    char     Line[KMP_LINE];
    char     Item[160];
    size_t   Len;

    memset(Acc, 0, sizeof(Acc));
    for (S = 0; S < Out->sample_count; S++) {
      const uint32_t *Blk = (const uint32_t *)(Samples + (size_t)S * Out->sample_bytes) + (size_t)B * RKGPU_HWC_BLOCK_VALUES;
      uint32_t        En = Blk[RKGPU_HWC_HDR_ENABLE];

      if ((En & RKGPU_HWC_EN_HAS_DATA) == 0u) {
        continue;                                    // 这一块在这个样本里没有数据（核下电或没有这个核）
      }
      WithData++;
      EnOr |= En;
      Ts = (uint64_t)Blk[RKGPU_HWC_HDR_TS_LO] | ((uint64_t)Blk[RKGPU_HWC_HDR_TS_HI] << 32);
      for (C = RKGPU_HWC_HDR_WORDS; C < RKGPU_HWC_BLOCK_VALUES; C++) {
        if (RkgpuHwcValueEnabled(En, C) != 0u) {
          Acc[C] += Blk[C];
        }
      }
    }
    if (WithData == 0u) {
      continue;
    }
    if (Type == RKGPU_HWC_BLK_FE) {
      GpuActive = Acc[4];                            // 前端块下标 4 = GPU_ACTIVE（GPU 有任意工作在排队的周期数）
    }
    (void)snprintf(Head, sizeof(Head), "HWCNT sample=%lu block=%s%u", Round, HwcBlockName(Type), Inst);
    Len = (size_t)snprintf(Line, sizeof(Line), "%s ts=0x%llX enable=0x%X data_samples=%u/%u", Head, (unsigned long long)Ts,
                           EnOr, WithData, Out->sample_count);
    for (C = RKGPU_HWC_HDR_WORDS; C < RKGPU_HWC_BLOCK_VALUES; C++) {
      const char *Name = HwcCounterName(Type, C);

      if (Acc[C] == 0u) {
        continue;
      }
      if (Name != NULL) {
        (void)snprintf(Item, sizeof(Item), "%s=%llu", Name, (unsigned long long)Acc[C]);
      } else {
        (void)snprintf(Item, sizeof(Item), "c%u=%llu", C, (unsigned long long)Acc[C]);
      }
      HwcAppend(Line, &Len, Head, Item);
    }
    Say("%s", Line);
  }
  return GpuActive;
}

static int
CmdHwcnt (void)
{
  LUID               Luid;
  int                Ours = 0, Prep;
  D3DKMT_HANDLE      hAdapter = 0, hDevice = 0;
  uint8_t           *Buf;
  uint32_t           Total = 0;
  int32_t            Inner = 0;
  DWORD              Ms = 0;
  NTSTATUS           Nt;
  rkgpu_esc_hdr     *H;
  rkgpu_esc_hwc_in   In;
  rkgpu_esc_hwc_out  Out;
  rkgpu_hwc_layout   L;
  unsigned long      Round;
  unsigned long      Ok = 0;
  char               Active[1024];
  size_t             ActiveLen = 0;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  Buf = EscAlloc(RKGPU_ESC_HWC_SAMPLE, KMP_HWC_OUT_CAP, 0, &Total);
  if (Buf == NULL) {
    Say("HWCNT FAIL note=cannot allocate the escape buffer for 0x815 (%u bytes)", (unsigned)KMP_HWC_OUT_CAP);
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Active[0] = '\0';
  Say("HWCNT config samples=%lu interval_ms=%lu timeout_ms=%u names=Mali-G710 hardware layout (Arm libGPUCounters)",
      g_hwcSamples, g_hwcIntervalMs, (unsigned)RKGPU_ESC_HWC_MAX_MS);
  for (Round = 1; Round <= g_hwcSamples; Round++) {
    const uint8_t *Samples = Buf + RKGPU_ESC_ARGS_OFFSET + sizeof(Out);
    uint32_t       Want;
    uint32_t       Lrc;
    uint64_t       GpuActive;

    if (Round > 1) {
      Sleep((DWORD)g_hwcIntervalMs);
    }
    memset(Buf + RKGPU_ESC_ARGS_OFFSET, 0, Total - RKGPU_ESC_ARGS_OFFSET);
    memset(&In, 0, sizeof(In));
    In.timeout_ms = RKGPU_ESC_HWC_MAX_MS;
    memcpy(Buf + RKGPU_ESC_ARGS_OFFSET, &In, sizeof(In));
    ((rkgpu_esc_hdr *)Buf)->args_size = (uint32_t)sizeof(In);   // 驱动返回时把它写成出参字节数，每次发送前重设
    Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_HWC_SAMPLE, Buf, Total, &Inner, &Ms);
    H = (rkgpu_esc_hdr *)Buf;
    memcpy(&Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(Out));
    if (Nt != 0) {
      Say("HWCNT sample=%lu FAIL escape_nt=%s note=D3DKMTEscape(0x815) did not reach the driver (%s)", Round, Ntx(Nt),
          ChannelHint(Nt));
      g_fail++;
      break;
    }
    if (Inner != 0) {
      Say("HWCNT sample=%lu FAIL inner=%s note=%s", Round, Nts(Inner), StatusHint(RKGPU_ESC_HWC_SAMPLE, Inner));
      g_fail++;
      break;
    }
    Want = (uint32_t)sizeof(Out) + Out.sample_count * Out.sample_bytes;
    if (!CheckEnvelope(0, H, Total, RKGPU_ESC_HWC_SAMPLE) || H->args_size != Want ||
        (Out.sample_count != 0u && (Out.sample_bytes == 0u || Out.sample_bytes > KMP_HWC_SAMPLE_MAX))) {
      Say("HWCNT sample=%lu FAIL note=envelope or size mismatch after 0x815 (args_out=%u, want %u; sample_bytes=%u, "
          "sample_count=%u)", Round, H->args_size, Want, Out.sample_bytes, Out.sample_count);
      g_fail++;
      break;
    }
    if (Out.result != 0) {
      Say("HWCNT sample=%lu FAIL status=%s reason=%s refusals=%u wait_us=%u req=0x%08X ack=0x%08X extract=%u insert=%u->%u "
          "perfcnt_status=0x%X", Round, Nts(Out.result), HwcReasonName(Out.reason), Out.refusals, Out.wait_us, Out.glb_req,
          Out.glb_ack, Out.extract, Out.insert_before, Out.insert_after, Out.perfcnt_status);
      g_fail++;
      if (Out.reason == RKGPU_HWC_R_SWITCH_OFF || Out.reason == RKGPU_HWC_R_NOT_ACTIVE || Out.reason == RKGPU_HWC_R_BAD_ARGS) {
        Say("HWCNT FAIL note=hardware counters are not enabled; set Parameters\\HwCounters = 1 and restart the GPU device, "
            "the driver writes the reason into the kernel log once");
        break;                                       // 这三种原因不会在下一次自己消失
      }
      continue;
    }
    Lrc = RkgpuHwcLayout(Out.sample_bytes, 0u, Out.shader_present, Out.l2_slices, &L);
    Say("HWCNT sample=%lu ms=%lu ring_samples=%u dropped=%u extract=%u insert=%u->%u wait_us=%u req=0x%08X ack=0x%08X "
        "perfcnt_status=0x%X perfcnt_size=0x%X sample_bytes=%u ring=%u l2=%u shader_present=0x%llX enable=0x%X "
        "ring_gva=0x%llX layout=%u blocks=%u", Round, (unsigned long)Ms, Out.sample_count, Out.dropped, Out.extract,
        Out.insert_before, Out.insert_after, Out.wait_us, Out.glb_req, Out.glb_ack, Out.perfcnt_status, Out.perfcnt_size,
        Out.sample_bytes, Out.ring_count, Out.l2_slices, (unsigned long long)Out.shader_present, Out.enable_mask,
        (unsigned long long)Out.ring_gva, Lrc, L.block_count);
    if (Lrc != RKGPU_HWC_L_OK) {
      Say("HWCNT sample=%lu FAIL note=sample layout check %u: %u blocks, expected %u (1 fe + 1 tiler + %u memsys + %u shader)",
          Round, Lrc, L.block_count, L.expected_blocks, L.memsys_count, L.shader_count);
      g_fail++;
      continue;
    }
    GpuActive = HwcPrintSamples(Round, &Out, Samples, &L);
    ActiveLen += (size_t)snprintf(Active + ActiveLen, sizeof(Active) - ActiveLen, "%s%llu", (ActiveLen != 0) ? "," : "",
                                  (unsigned long long)GpuActive);
    if (ActiveLen >= sizeof(Active)) {
      ActiveLen = sizeof(Active) - 1;                // 样本多时只截断摘要行，逐次的行已完整输出
    }
    Ok++;
    g_pass++;                                        // 每个取样一项：取到了、版式核对通过
  }
  Say("HWCNT summary ok=%lu of %lu gpu_active=%s note=GPU_ACTIVE is the front-end cycles with any work queued; it should "
      "stay near 0 on an idle desktop and rise while a GPU workload runs", Ok, g_hwcSamples, Active);

  free(Buf);
  CloseTarget(hAdapter, hDevice);
  return (g_fail == 0) ? 0 : 1;
}

// ---- bstor：共享后备存储的 16 字节往返（Escape 0x816，文档 KMD-MEM-BSTOR） -----------------------------------------
// 建一块 64 KiB、段 1、共享、私有数据带 RKG_ALLOC_PRIV_F_SHARE_KMD 与随机 Label 的分配，Lock2 取用户态地址，
// 经 0x816 读写后备存储，再核对用户态地址看到同一份内容、Offset 越界被拒、换 Label 与销毁后都找不到。
// caps 没有 RKGPU_CAP_SHARE_BACKING_STORE 时建分配预期失败：打 SKIP 行并以 0 退出（末行 skip=1）。
// 每步一行 `bstor: <步骤> ok|FAIL ...`，ok 行计入末行的 pass。不画任何画面。
#define KMP_BSTOR_BYTES        65536u                    // 64 KiB，4 KiB 对齐
#define KMP_BSTOR_CHUNK        16u                       // Escape 一次读写的字节数（入参 Write[16]）
#define KMP_BSTOR_LABEL_MASK   0xB5705EEDull             // 随机 Label 的扰动值（板上日志可以复核）
#define KMP_BSTOR_OFFSET_GUARD (KMP_BSTOR_BYTES - 8u)    // 让 Offset + 16 越过分配末尾


// QAI(UMDRIVERPRIVATE) 取 VERSION 载荷的 caps（struct rkgpu_version，共享头 §7）。返回 1 = 读到。
// bstor 与 cpuevent 都用它判能力位。
static int
QaiCaps (D3DKMT_HANDLE hAdapter, uint64_t *Caps, NTSTATUS *Nt, const char **Note)
{
  uint8_t             Priv[KMP_QAI_BUF];
  RKG_QAI_PRIV_HDR    H;
  struct rkgpu_version V;

  *Caps = 0;
  *Note = "";
  QaiPrivRequest(Priv);
  *Nt = Qai(hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, KMP_QAI_BUF);
  if (*Nt != 0) {
    *Note = "D3DKMTQueryAdapterInfo(KMTQAITYPE_UMDRIVERPRIVATE) failed";
    return 0;
  }
  memcpy(&H, Priv, sizeof(H));
  if (H.Magic != RKG_QAI_PRIV_MAGIC || H.PayloadSize < (uint32_t)sizeof(V)) {
    *Note = "reply is not ours (header magic or payload size)";
    return 0;
  }
  memcpy(&V, Priv + KMP_QAI_PAYLOAD, sizeof(V));
  *Caps = V.caps;
  return 1;
}

// 发一次 0x816。Flags 的 bit0 置位时把 Write[16] 先写进 Offset 处。返回：
//   3 = 通道成功、信封核对通过、驱动回了成功（Out 有效）；2 = 通道成功、信封通过、驱动回失败（Inner 非 0）；
//   1 = 信封核对失败（Note 写原因）；0 = D3DKMTEscape 失败（Nt 有效）；-1 = 缓冲分不到。
static int
BstorPeekSend (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint64_t Label, uint32_t Offset, uint32_t Flags,
               const uint8_t *Write, rkgpu_esc_bstor_out *Out, NTSTATUS *Nt, int32_t *Inner, char *Note, size_t NoteCap)
{
  uint32_t            Total;
  uint8_t            *Buf = EscAlloc(RKGPU_ESC_BSTOR_PEEK, 0, 0, &Total);
  rkgpu_esc_bstor_in *In;
  rkgpu_esc_hdr      *H;

  *Nt = (NTSTATUS)0xC000009A;
  *Inner = 0;
  Note[0] = '\0';
  memset(Out, 0, sizeof(*Out));
  if (Buf == NULL) {
    snprintf(Note, NoteCap, "cannot allocate the escape buffer for 0x816");
    return -1;
  }
  In = (rkgpu_esc_bstor_in *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  In->Label = Label;
  In->Offset = Offset;
  In->Flags = Flags;
  if (Write != NULL) {
    memcpy(In->Write, Write, KMP_BSTOR_CHUNK);
  }
  H = (rkgpu_esc_hdr *)Buf;
  H->args_size = (uint32_t)sizeof(*In);                  // 驱动返回时写成出参字节数；失败为 0
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_BSTOR_PEEK, Buf, Total, Inner, NULL);
  if (*Nt != 0) {
    free(Buf);
    return 0;
  }
  memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*Out));
  if (H->magic != RKGPU_ESC_MAGIC || H->abi != RKGPU_WDDM_ABI_VERSION || H->total_size != Total ||
      H->code != RKGPU_ESC_BSTOR_PEEK ||
      (*Inner == 0 && H->args_size != (uint32_t)sizeof(rkgpu_esc_bstor_out)) ||
      (*Inner != 0 && H->args_size != 0u)) {
    snprintf(Note, NoteCap, "envelope mismatch (magic=0x%X abi=%u args_out=%u want=%u)", H->magic, H->abi, H->args_size,
             (uint32_t)sizeof(rkgpu_esc_bstor_out));
    free(Buf);
    return 1;
  }
  free(Buf);
  return (*Inner == 0) ? 3 : 2;
}

static int
CmdBstor (void)
{
  AINFO                 *Infos;
  ULONG                  Count = 0;
  LUID                   Luid;
  int                    Ours = 0, Have, I, Ok = 1;
  D3DKMT_HANDLE          hAdapter = 0, hDevice = 0, hAlloc = 0, hResource = 0;
  D3DKMT_CREATEALLOCATION Ca;
  D3DDDI_ALLOCATIONINFO2  Ai;
  RKG_ALLOC_PRIV2         Priv;
  D3DKMT_LOCK2            Lock;
  D3DKMT_UNLOCK2          Unlock;
  D3DKMT_DESTROYALLOCATION2 Da;
  uint64_t               Label, Other;
  uint8_t                A[KMP_BSTOR_CHUNK], B[KMP_BSTOR_CHUNK];
  rkgpu_esc_bstor_out    Out;
  NTSTATUS               Nt;
  int32_t                Inner;
  char                   Note[192];
  int                    Rc;
  uint64_t               Caps = 0;
  const char            *CapsNote = "";

  Have = AcquireTarget(0, &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    if (Have == 2) {
      Say("SKIP: no rk3588gpu adapter (nothing to test)");
      g_skip++;
      return 2;
    }
    return 1;
  }
  free(Infos);
  memset(&Lock, 0, sizeof(Lock));
  if (!Ours) {
    Say("bstor: FAIL adapter=0x%08lX:0x%08lX note=the adapter resolved is not the RK3588 GPU KMD; bstor needs its private "
        "escape and allocation private data", (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart);
    g_fail++;
    return 1;
  }
  if (!OpenTarget(0, Luid, &hAdapter, &hDevice, 1)) {
    Say("bstor: FAIL step=open note=D3DKMTOpenAdapterFromLuid or D3DKMTCreateDevice failed (see the lines above)");
    g_fail++;
    return 1;
  }
  Say("bstor: open ok adapter=0x%08lX:0x%08lX hdevice=0x%X", (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, hDevice);
  g_pass++;

  Rc = QaiCaps(hAdapter, &Caps, &Nt, &CapsNote);
  if (Rc) {
    Say("bstor: caps ok caps=0x%llX share_backing_store=%u", (unsigned long long)Caps,
        (Caps & RKGPU_CAP_SHARE_BACKING_STORE) ? 1u : 0u);
    g_pass++;
  } else {
    Say("bstor: caps FAIL nt=%s note=%s; the allocation below decides whether the test can run", Ntx(Nt), CapsNote);
    g_fail++;
  }

  // 建分配：64 KiB、段 1（不带 F_SCANOUT/F_DISPLAYABLE 等位时按光圈段）、共享、私有数据带 F_SHARE_KMD 与随机 Label。
  Label = (((uint64_t)GetCurrentProcessId() << 32) | (uint32_t)GetTickCount64()) ^ KMP_BSTOR_LABEL_MASK;
  if (Label == 0) {
    Label = KMP_BSTOR_LABEL_MASK;
  }
  memset(&Priv, 0, sizeof(Priv));
  Priv.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  Priv.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  Priv.Base.Flags = RKG_ALLOC_PRIV_F_SHARE_KMD;
  Priv.Base.Label = Label;
  Priv.Size = KMP_BSTOR_BYTES;
  Priv.Alignment = 0;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &Priv;
  Ai.PrivateDriverDataSize = (UINT)sizeof(Priv);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Ca.Flags.CreateResource = 1;                           // 共享分配：CreateShared 必带 CreateResource
  Ca.Flags.CreateShared = 1;                             // 驱动侧按 Flags.Resource 判"共享"
  Nt = D3DKMTCreateAllocation2(&Ca);
  if (Nt == 0) {
    hResource = Ca.hResource;                            // 带 CreateResource 建的分配随资源销毁，收尾要用这个句柄
  }
  if (Nt != 0 || Ai.hAllocation == 0) {
    if ((Caps & RKGPU_CAP_SHARE_BACKING_STORE) == 0) {
      // 预期：特性没打开时驱动拒绝带新位的分配
      Say("bstor: create skip nt=%s halloc=0x%X caps=0x%llX note=expected: share backing store is not enabled",
          Ktx(Nt), Ai.hAllocation, (unsigned long long)Caps);
      Say("SKIP: share backing store not enabled (caps 0x%llX)", (unsigned long long)Caps);
      g_skip++;
      CloseTarget(hAdapter, hDevice);
      return 2;
    }
    Say("bstor: create FAIL nt=%s halloc=0x%X bytes=%u label=0x%llX caps=0x%llX note=CreateAllocation2 refused a shared "
        "aperture allocation with RKG_ALLOC_PRIV_F_SHARE_KMD", Ktx(Nt), Ai.hAllocation, KMP_BSTOR_BYTES,
        (unsigned long long)Label, (unsigned long long)Caps);
    g_fail++;
    Ok = 0;
  } else {
    hAlloc = Ai.hAllocation;
    Say("bstor: create ok bytes=%u halloc=0x%X label=0x%llX flags=0x%04X caps=0x%llX", KMP_BSTOR_BYTES, hAlloc,
        (unsigned long long)Label, RKG_ALLOC_PRIV_F_SHARE_KMD, (unsigned long long)Caps);
    g_pass++;
    if ((Caps & RKGPU_CAP_SHARE_BACKING_STORE) == 0) {
      Say("bstor: caps note=cap bit is not set but CreateAllocation2 accepted (continuing; only INFO)");
    }
  }
  if (Ok) {
    for (I = 0; I < (int)KMP_BSTOR_CHUNK; I++) {
      A[I] = (uint8_t)(0xA0 + I);                          // 图样 A
      B[I] = (uint8_t)(0xB0 + I);                          // 图样 B
    }

    // Lock2 取用户态地址，写图样 A；这一步也把分配驻留起来
    memset(&Lock, 0, sizeof(Lock));
    Lock.hDevice = hDevice;
    Lock.hAllocation = hAlloc;
    Nt = D3DKMTLock2(&Lock);
    if (Nt != 0 || Lock.pData == NULL) {
      Say("bstor: lock2 FAIL nt=%s pdata=%p note=D3DKMTLock2 gave no CPU view", Ktx(Nt), Lock.pData);
      g_fail++;
      Ok = 0;
    } else {
      volatile uint8_t *P = (volatile uint8_t *)Lock.pData;
      int               Fault = 0;

      __try {
        for (I = 0; I < (int)KMP_BSTOR_CHUNK; I++) {
          P[I] = A[I];
        }
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault = 1;
      }
      if (Fault) {
        Say("bstor: lock2 FAIL cpu_va=%p note=writing pattern A to the CPU view faulted", Lock.pData);
        g_fail++;
        Ok = 0;
      } else {
        Say("bstor: fill ok cpu_va=%p bytes=%u pattern=0x%02X", Lock.pData, KMP_BSTOR_CHUNK, A[0]);
        g_pass++;
      }
    }
  }

  // 读一次（Flags 0）：Found = 1，Read 等于图样 A
  if (Ok) {
    Rc = BstorPeekSend(hAdapter, hDevice, Label, 0, 0, NULL, &Out, &Nt, &Inner, Note, sizeof(Note));
    if (Rc == 3 && Out.Found == 1u && memcmp(Out.Read, A, KMP_BSTOR_CHUNK) == 0) {
      Say("bstor: read_back ok found=1 size=%u read=%s", Out.Size, HexBytes(Out.Read, KMP_BSTOR_CHUNK));
      g_pass++;
    } else {
      Say("bstor: read_back FAIL rc=%d nt=%s status=%s found=%u size=%u read=%s %s", Rc, Ntx(Nt), Nts(Inner),
          Out.Found, Out.Size, HexBytes(Out.Read, KMP_BSTOR_CHUNK), Note);
      g_fail++;
      Ok = 0;
    }
  }

  // 写图样 B 再读（Flags bit0）：Read 等于 B，用户态地址处也读到 B
  if (Ok) {
    Rc = BstorPeekSend(hAdapter, hDevice, Label, 0, RKGPU_ESC_BSTOR_F_WRITE, B, &Out, &Nt, &Inner, Note, sizeof(Note));
    if (Rc == 3 && Out.Found == 1u && memcmp(Out.Read, B, KMP_BSTOR_CHUNK) == 0) {
      Say("bstor: write_through ok found=1 size=%u read=%s", Out.Size, HexBytes(Out.Read, KMP_BSTOR_CHUNK));
      g_pass++;
    } else {
      Say("bstor: write_through FAIL rc=%d nt=%s status=%s found=%u size=%u read=%s %s", Rc, Ntx(Nt), Nts(Inner),
          Out.Found, Out.Size, HexBytes(Out.Read, KMP_BSTOR_CHUNK), Note);
      g_fail++;
      Ok = 0;
    }
  }
  if (Ok) {
    volatile uint8_t *P = (volatile uint8_t *)Lock.pData;
    int               Fault = 0, Bad = 0, First = 0;

    __try {
      for (I = 0; I < (int)KMP_BSTOR_CHUNK; I++) {
        if (P[I] != B[I]) {
          if (Bad == 0) {
            First = I;
          }
          Bad++;
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Fault = 1;
    }
    if (Fault) {
      Say("bstor: user_view FAIL cpu_va=%p note=reading the CPU view faulted", Lock.pData);
      g_fail++;
      Ok = 0;
    } else if (Bad != 0) {
      Say("bstor: user_view FAIL mismatched=%d first=%d read=0x%02X want=0x%02X note=the driver's write is not visible in "
          "the CPU view", Bad, First, P[First], B[First]);
      g_fail++;
      Ok = 0;
    } else {
      Say("bstor: user_view ok cpu_va=%p bytes=%u match=1", Lock.pData, KMP_BSTOR_CHUNK);
      g_pass++;
    }
  }

  // Offset 越界：65536 - 8 + 16 > 65536，期望信封 status = STATUS_INVALID_PARAMETER（args_size = 0）
  if (Ok) {
    Rc = BstorPeekSend(hAdapter, hDevice, Label, KMP_BSTOR_OFFSET_GUARD, 0, NULL, &Out, &Nt, &Inner, Note, sizeof(Note));
    if (Rc == 2 && (ULONG)Inner == (ULONG)RKGPU_ST_EINVAL) {
      Say("bstor: offset_guard ok offset=%u status=%s (Offset + 16 exceeds the allocation)", KMP_BSTOR_OFFSET_GUARD, Nts(Inner));
      g_pass++;
    } else {
      Say("bstor: offset_guard FAIL rc=%d nt=%s status=%s offset=%u note=expected STATUS_INVALID_PARAMETER %s", Rc, Ntx(Nt),
          Nts(Inner), KMP_BSTOR_OFFSET_GUARD, Note);
      g_fail++;
      Ok = 0;
    }
  }

  // 换一个不存在的 Label：Found = 0、信封 status 成功
  if (Ok) {
    Other = Label ^ 0xFFFFFFFFull;
    Rc = BstorPeekSend(hAdapter, hDevice, Other, 0, 0, NULL, &Out, &Nt, &Inner, Note, sizeof(Note));
    if (Rc == 3 && Inner == 0 && Out.Found == 0u) {
      Say("bstor: unknown_label ok label=0x%llX found=0", (unsigned long long)Other);
      g_pass++;
    } else {
      Say("bstor: unknown_label FAIL rc=%d nt=%s status=%s label=0x%llX found=%u %s", Rc, Ntx(Nt), Nts(Inner),
          (unsigned long long)Other, Out.Found, Note);
      g_fail++;
      Ok = 0;
    }
  }

  // 收尾：Unlock2 → DestroyAllocation2 → 用原 Label 再问一次（Found = 0）
  if (Lock.pData != NULL) {
    memset(&Unlock, 0, sizeof(Unlock));
    Unlock.hDevice = hDevice;
    Unlock.hAllocation = hAlloc;
    Nt = D3DKMTUnlock2(&Unlock);
    if (Nt != 0) {
      Say("bstor: unlock FAIL nt=%s halloc=0x%X", Ktx(Nt), hAlloc);
      g_fail++;
      Ok = 0;
    } else {
      Say("bstor: unlock ok halloc=0x%X", hAlloc);
      g_pass++;
    }
  }
  // 分配建时带了资源（CreateResource），销毁时传资源句柄、不给分配列表：分配随资源一起销毁。只给分配句柄时
  // 运行时回 STATUS_INVALID_PARAMETER。WDK d3dumddi.h 的 D3DDDICB_DEALLOCATE2 注明 hResource 非空时
  // NumAllocations 与 HandleList 被忽略；D3DKMT_DESTROYALLOCATION2 是同一调用的内核态入口，字段一一对应。
  // Flags 为 0 时显存管理器异步推迟销毁，调用返回时系统还没有调驱动的 DxgkDdiDestroyAllocation（驱动在那里摘链），
  // 紧接着的查询仍会找到原 Label。本探针没有提交过任何命令，置 AssumeNotInUse 不等排队命令；置 SynchronousDestroy
  // 让调用等到系统回收完这块分配再返回。依据：WDK d3dukmdt.h 的 D3DDDICB_DESTROYALLOCATION2FLAGS 与
  // pfnDeallocate2Cb 说明页的 Remarks。
  if (hAlloc != 0 || hResource != 0) {
    memset(&Da, 0, sizeof(Da));
    Da.hDevice = hDevice;
    Da.hResource = hResource;
    Da.Flags.AssumeNotInUse = 1;
    Da.Flags.SynchronousDestroy = 1;
    if (hResource == 0) {
      Da.phAllocationList = &hAlloc;                     // 运行时没有回资源句柄时退回按分配句柄销毁
      Da.AllocationCount = 1;
    }
    Nt = D3DKMTDestroyAllocation2(&Da);
    if (Nt != 0) {
      Say("bstor: destroy FAIL nt=%s halloc=0x%X hres=0x%X flags=0x%X", Ktx(Nt), hAlloc, hResource, Da.Flags.Value);
      g_fail++;
      Ok = 0;
    } else {
      Say("bstor: destroy ok halloc=0x%X hres=0x%X flags=0x%X", hAlloc, hResource, Da.Flags.Value);
      g_pass++;
      Rc = BstorPeekSend(hAdapter, hDevice, Label, 0, 0, NULL, &Out, &Nt, &Inner, Note, sizeof(Note));
      if (Rc == 3 && Inner == 0 && Out.Found == 0u) {
        Say("bstor: after_destroy ok label=0x%llX found=0 note=the entry leaves the list on destroy", (unsigned long long)Label);
        g_pass++;
      } else {
        Say("bstor: after_destroy FAIL rc=%d nt=%s status=%s label=0x%llX found=%u note=the destroy was synchronous "
            "(flags 0x%X), so the driver's DestroyAllocation should have run before this query; check the kernel log order %s",
            Rc, Ntx(Nt), Nts(Inner), (unsigned long long)Label, Out.Found, Da.Flags.Value, Note);
        g_fail++;
        Ok = 0;
      }
    }
  }

  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- cpuevent：KMD CPU 事件的用户态验证（已知 Escape 类型 2 与 0x817，文档 KMD-UAPI-CPUEV） -----------------------------
// 建一个自动复位的 Win32 事件与 D3DDDI_CPU_NOTIFICATION + SignalByKmd 的同步对象（带 hDevice，系统随即调
// CreateCpuEvent），发已知 Escape CPUEVENTUSAGE 把用途报给驱动（Usage[0] = DEBUG | RESET），再发一次 0x817
// CPUEV_FIRE 让驱动置位一次。之后核对三件事：只置位一次（自动复位事件再等 200 ms 应当是超时）、Usage[0] 的保留位
// 被驱动拒绝、销毁同步对象（系统随即调 DestroyCpuEvent）之后 0x817 不再置位。
// -reset 另发一次 0xCC0 的 RESET：手动复位引擎也置位一次（与 gpudiag engine reset 同一路径）；不带时跳过并打一行说明。
// caps 没有 RKGPU_CAP_KMD_CPU_EVENT 时打 SKIP 行并以 0 退出（末行 skip=1）。
// 每步一行 `cpuevent: <步骤> ok|FAIL ...`，ok 行计入末行的 pass。不画任何画面。
#define KMP_CPUEV_WAIT_MS       2000u   // 等事件置位的上限（驱动在 PASSIVE 的工作项里置位，板上远小于这个值）
#define KMP_CPUEV_QUIET_MS       200u   // 第一次等到之后再等这么久：应当是超时，证明只置位一次
#define KMP_CPUEV_KINDS         ((uint32_t)(RKG_CPUEV_KIND_DEBUG | RKG_CPUEV_KIND_RESET))   // 0xC
#define KMP_CPUEV_RESERVED_BIT  0x20u   // Usage[0] 的保留位（拒绝一行的反例；0x1F 起是五个种类位）

static int g_cpuevReset;                                // -reset：多一步 0xCC0 的手动复位（只给 cpuevent）

// 发一次已知 Escape CPUEVENTUSAGE（D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE，类型 2，48 字节）。
// hKmdCpuEvent 填 0：系统在转给驱动之前把它换成建对象时驱动写回的对象指针（见 cpu-event 的 platform.md）。
// Flags 用 Type = DRIVERPRIVATE、DriverKnownEscape = 1；说明页的示例还置 NoAdapterSynchronization，本驱动不看这一位，
// 这里不置（带这一位的 Level 2 码在驱动里会被拒，但这一个码不是信封码，不经过那段）。
// 返回 D3DKMTEscape 的 NTSTATUS：0 = 驱动接受；负值 = 驱动拒绝（原样是 DDI 的返回值）。
static NTSTATUS
CpuevUsageSend (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hSyncObject, uint32_t Usage0, uint32_t Usage1)
{
  D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE U;
  D3DKMT_ESCAPE                     E;

  memset(&U, 0, sizeof(U));
  U.EscapeType = D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE;
  U.hSyncObject = hSyncObject;
  U.hKmdCpuEvent = 0;
  U.Usage[0] = Usage0;
  U.Usage[1] = Usage1;
  memset(&E, 0, sizeof(E));
  E.hAdapter = hAdapter;
  E.hDevice = hDevice;                       // 说明页：系统把建同步对象时用的那个设备交给驱动
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.DriverKnownEscape = 1;
  E.pPrivateDriverData = &U;
  E.PrivateDriverDataSize = sizeof(U);
  return D3DKMTEscape(&E);
}

// 发一次 0x817 CPUEV_FIRE（Kind = RKG_CPUEV_KIND_DEBUG，Reserved = 0）并核对信封。返回：
//   3 = 信封核对通过、驱动回了成功（*Matched 有效）；2 = 信封通过、驱动回失败（Inner 非 0）；
//   1 = 信封核对失败（Note 写原因）；0 = D3DKMTEscape 失败（Nt 有效）；-1 = 缓冲分不到。
static int
CpuevFireSend (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t *Matched, NTSTATUS *Nt, int32_t *Inner,
               char *Note, size_t NoteCap)
{
  uint32_t                  Total;
  uint8_t                  *Buf = EscAlloc(RKGPU_ESC_CPUEV_FIRE, 0, 0, &Total);
  rkgpu_esc_cpuev_fire_in  *In;
  rkgpu_esc_cpuev_fire_out *Out;
  rkgpu_esc_hdr            *H;

  *Nt = (NTSTATUS)0xC000009A;
  *Inner = 0;
  *Matched = 0;
  Note[0] = '\0';
  if (Buf == NULL) {
    snprintf(Note, NoteCap, "cannot allocate the escape buffer for 0x817");
    return -1;
  }
  In = (rkgpu_esc_cpuev_fire_in *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  In->Kind = RKG_CPUEV_KIND_DEBUG;
  In->Reserved = 0;
  H = (rkgpu_esc_hdr *)Buf;
  H->args_size = (uint32_t)sizeof(*In);                   // 驱动返回时写成出参字节数；失败为 0
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_CPUEV_FIRE, Buf, Total, Inner, NULL);
  if (*Nt != 0) {
    free(Buf);
    return 0;
  }
  Out = (rkgpu_esc_cpuev_fire_out *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  *Matched = Out->Matched;
  if (H->magic != RKGPU_ESC_MAGIC || H->abi != RKGPU_WDDM_ABI_VERSION || H->total_size != Total ||
      H->code != RKGPU_ESC_CPUEV_FIRE ||
      (*Inner == 0 && H->args_size != (uint32_t)sizeof(rkgpu_esc_cpuev_fire_out)) ||
      (*Inner != 0 && H->args_size != 0u)) {
    snprintf(Note, NoteCap, "envelope mismatch (magic=0x%X abi=%u args_out=%u want=%u)", H->magic, H->abi, H->args_size,
             (uint32_t)sizeof(rkgpu_esc_cpuev_fire_out));
    free(Buf);
    return 1;
  }
  free(Buf);
  return (*Inner == 0) ? 3 : 2;
}

// 发一次 0xCC0 ENGINE_CTL 的 RESET（手动复位）。取值照 gpudiag 的 `engine reset`：op = RKGPU_ENGINE_OP_RESET、
// flags = 0（驱动只让 STOP 带 FORCE，其余子操作非 0 一律回 INVALID_PARAMETER）、timeout_ms = 0（驱动按上限
// RKGPU_ESC_ENGINE_CTL_MAX_MS 夹取）、reason 由驱动回填 RKGPU_RESET_MANUAL。返回码同 CpuevFireSend。
static int
CpuevResetSend (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, struct rkgpu_engine_ctl *Out, int32_t *Inner, char *Note,
                size_t NoteCap)
{
  uint32_t                 Total;
  uint8_t                 *Buf = EscAlloc(RKGPU_ESC_ENGINE_CTL, 0, 0, &Total);
  struct rkgpu_engine_ctl *Ctl;
  rkgpu_esc_hdr           *H;
  NTSTATUS                 Nt;

  *Inner = 0;
  Note[0] = '\0';
  if (Buf == NULL) {
    snprintf(Note, NoteCap, "cannot allocate the escape buffer for 0xCC0");
    return -1;
  }
  Ctl = (struct rkgpu_engine_ctl *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  Ctl->op = RKGPU_ENGINE_OP_RESET;
  Ctl->flags = 0;
  Ctl->timeout_ms = 0;
  Ctl->reason = 0;
  H = (rkgpu_esc_hdr *)Buf;
  H->args_size = (uint32_t)sizeof(*Ctl);                  // INPLACE：返回后不变
  Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_ENGINE_CTL, Buf, Total, Inner, NULL);
  memcpy(Out, Ctl, sizeof(*Out));
  if (Nt != 0) {
    snprintf(Note, NoteCap, "D3DKMTEscape failed, no envelope status");
    free(Buf);
    return 0;
  }
  if (H->magic != RKGPU_ESC_MAGIC || H->abi != RKGPU_WDDM_ABI_VERSION || H->total_size != Total ||
      H->code != RKGPU_ESC_ENGINE_CTL || H->args_size != (uint32_t)sizeof(*Ctl)) {
    snprintf(Note, NoteCap, "envelope mismatch (magic=0x%X abi=%u args=%u want=%u)", H->magic, H->abi, H->args_size,
             (uint32_t)sizeof(*Ctl));
    free(Buf);
    return 1;
  }
  free(Buf);
  return (*Inner == 0) ? 3 : 2;
}

static int
CmdCpuevent (void)
{
  AINFO                              *Infos;
  ULONG                               Count = 0;
  LUID                                Luid;
  int                                 Ours = 0, Have, Ok = 1, Rc;
  D3DKMT_HANDLE                       hAdapter = 0, hDevice = 0, hSync = 0;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Co;
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Do;
  HANDLE                              hEvent = NULL;
  uint64_t                            Caps = 0;
  const char                         *CapsNote = "";
  NTSTATUS                            Nt;
  int32_t                             Inner;
  uint32_t                            Matched;
  struct rkgpu_engine_ctl             Ctl;
  char                                Note[192];
  DWORD                               W, Ms;

  Have = AcquireTarget(0, &Infos, &Count, &Luid, &Ours);
  if (Have != 1) {
    if (Have == 2) {
      Say("SKIP: no rk3588gpu adapter (nothing to test)");
      g_skip++;
      return 2;
    }
    return 1;
  }
  free(Infos);
  if (!Ours) {
    Say("cpuevent: FAIL adapter=0x%08lX:0x%08lX note=the adapter resolved is not the RK3588 GPU KMD; cpuevent needs its "
        "known escape and its CPU event DDI", (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart);
    g_fail++;
    return 1;
  }
  if (!OpenTarget(0, Luid, &hAdapter, &hDevice, 1)) {
    Say("cpuevent: FAIL step=open note=D3DKMTOpenAdapterFromLuid or D3DKMTCreateDevice failed (see the lines above)");
    g_fail++;
    return 1;
  }
  Say("cpuevent: open ok adapter=0x%08lX:0x%08lX hdevice=0x%X", (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart,
      hDevice);
  g_pass++;

  Rc = QaiCaps(hAdapter, &Caps, &Nt, &CapsNote);
  if (Rc) {
    Say("cpuevent: caps ok caps=0x%llX kmd_cpu_event=%u", (unsigned long long)Caps,
        (Caps & RKGPU_CAP_KMD_CPU_EVENT) ? 1u : 0u);
    g_pass++;
  } else {
    Say("cpuevent: caps FAIL nt=%s note=%s", Ntx(Nt), CapsNote);
    g_fail++;
    Ok = 0;
  }
  if (Ok && (Caps & RKGPU_CAP_KMD_CPU_EVENT) == 0) {
    // 特性没打开：驱动在 CreateCpuEvent 上回不支持，建出来的对象拿不到 CPU 事件可置位
    Say("SKIP: kmd cpu event not enabled (caps 0x%llX)", (unsigned long long)Caps);
    g_skip++;
    CloseTarget(hAdapter, hDevice);
    return 2;
  }
  if (!Ok) {
    CloseTarget(hAdapter, hDevice);
    return 1;
  }

  // 自动复位的 Win32 事件：驱动每置位一次，等待消费一次（第二次等到的是"没有再置位"）
  hEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
  if (hEvent == NULL) {
    Say("cpuevent: event FAIL gle=%lu note=CreateEventA(auto-reset, initially nonsignaled) failed",
        (unsigned long)GetLastError());
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Say("cpuevent: event ok handle=%p auto_reset=1 initial=nonsignaled", hEvent);
  g_pass++;

  // 同步对象：Type = D3DDDI_CPU_NOTIFICATION（4）+ SignalByKmd。hDevice 非空时系统才调 CreateCpuEvent；
  // Shared 与 CrossAdapter 必须为 0（系统对这两个组合回 INVALID_PARAMETER）。
  memset(&Co, 0, sizeof(Co));
  Co.hDevice = hDevice;
  Co.Info.Type = D3DDDI_CPU_NOTIFICATION;
  Co.Info.Flags.SignalByKmd = 1;
  Co.Info.CPUNotification.Event = hEvent;
  Nt = D3DKMTCreateSynchronizationObject2(&Co);
  if (Nt != 0 || Co.hSyncObject == 0) {
    Say("cpuevent: syncobject FAIL nt=%s hsyncobject=0x%X note=the system refused the CPU notification sync object "
        "(SignalByKmd needs Type 4 with Shared and CrossAdapter 0, and a device)", Ntx(Nt), Co.hSyncObject);
    g_fail++;
    Ok = 0;
  } else {
    hSync = Co.hSyncObject;
    Say("cpuevent: syncobject ok hsyncobject=0x%X type=4 signal_by_kmd=1", hSync);
    g_pass++;
  }

  // 用途：DEBUG | RESET。驱动按系统填进来的 hKmdCpuEvent 认对象，把 Usage[0] 存进对象的种类位
  if (Ok) {
    Nt = CpuevUsageSend(hAdapter, hDevice, hSync, KMP_CPUEV_KINDS, 0);
    if (Nt == 0) {
      Say("cpuevent: usage ok usage0=0x%X usage1=0 note=DEBUG|RESET stored on the object", KMP_CPUEV_KINDS);
      g_pass++;
    } else {
      Say("cpuevent: usage FAIL nt=%s usage0=0x%X note=the CPUEVENTUSAGE known escape was refused %s", Ntx(Nt),
          KMP_CPUEV_KINDS, Nts((LONG)Nt));
      g_fail++;
      Ok = 0;
    }
  }

  // 0x817 置位一次：等待应当是 WAIT_OBJECT_0
  if (Ok) {
    Rc = CpuevFireSend(hAdapter, hDevice, &Matched, &Nt, &Inner, Note, sizeof(Note));
    if (Rc == 3) {
      ULONGLONG T0 = GetTickCount64();

      W = WaitForSingleObject(hEvent, KMP_CPUEV_WAIT_MS);
      Ms = (DWORD)(GetTickCount64() - T0);
      if (W == WAIT_OBJECT_0) {
        Say("cpuevent: fire ok matched=%u wait=signal wait_ms=%lu note=the KMD signaled the CPU event once", Matched,
            (unsigned long)Ms);
        g_pass++;
      } else {
        Say("cpuevent: fire FAIL matched=%u wait=%s wait_ms=%lu note=no signal within %u ms after 0x817 CPUEV_FIRE",
            Matched, (W == WAIT_TIMEOUT) ? "timeout" : "error", (unsigned long)Ms, KMP_CPUEV_WAIT_MS);
        g_fail++;
        Ok = 0;
      }
    } else {
      Say("cpuevent: fire FAIL rc=%d nt=%s status=%s matched=%u %s", Rc, Ntx(Nt), Nts(Inner), Matched, Note);
      g_fail++;
      Ok = 0;
    }
  }

  // 只置位一次：自动复位事件已经消费掉那一次，再等 200 ms 应当是超时
  if (Ok) {
    ULONGLONG T0 = GetTickCount64();

    W = WaitForSingleObject(hEvent, KMP_CPUEV_QUIET_MS);
    Ms = (DWORD)(GetTickCount64() - T0);
    if (W == WAIT_TIMEOUT) {
      Say("cpuevent: single ok wait=timeout wait_ms=%lu note=the auto-reset event was signaled once and not again",
          (unsigned long)Ms);
      g_pass++;
    } else {
      Say("cpuevent: single FAIL wait=%s wait_ms=%lu note=the event was signaled a second time (a post should reach the "
          "object only once per fire)", (W == WAIT_OBJECT_0) ? "signal" : "error", (unsigned long)Ms);
      g_fail++;
      Ok = 0;
    }
  }

  // 保留位：Usage[0] 的 bit 5 不是定义的种类位（0x1F 是五个种类位），驱动应当拒绝
  if (Ok) {
    Nt = CpuevUsageSend(hAdapter, hDevice, hSync, KMP_CPUEV_KINDS | KMP_CPUEV_RESERVED_BIT, 0);
    if ((ULONG)Nt == 0xC000000DUL) {
      Say("cpuevent: reserved_usage ok usage0=0x%X nt=%s note=bit 5 of Usage[0] is reserved; the driver refused it and "
          "left the kinds unchanged", KMP_CPUEV_KINDS | KMP_CPUEV_RESERVED_BIT, Ntx(Nt));
      g_pass++;
    } else {
      Say("cpuevent: reserved_usage FAIL usage0=0x%X nt=%s note=want STATUS_INVALID_PARAMETER from the driver %s",
          KMP_CPUEV_KINDS | KMP_CPUEV_RESERVED_BIT, Ntx(Nt), Nts((LONG)Nt));
      g_fail++;
      Ok = 0;
    }
  }

  // 手动复位：一次 0xCC0 的 RESET 走的是引擎复位路径，也置位一次（RESET 种类位已经在用途里打开了）
  if (Ok) {
    if (!g_cpuevReset) {
      Say("cpuevent: reset skipped note=pass -reset to run one 0xCC0 engine reset as well; that resets the GPU engine "
          "once and the desktop pauses briefly");
    } else {
      Rc = CpuevResetSend(hAdapter, hDevice, &Ctl, &Inner, Note, sizeof(Note));
      // Inner = STATUS_TIMEOUT（0x102，成功类状态）= 复位还在调度线程里做，不当失败（与 gpudiag engine reset 同口径）
      if (Rc == 3 || (Rc == 2 && (ULONG)Inner == 0x00000102UL)) {
        ULONGLONG T0 = GetTickCount64();

        W = WaitForSingleObject(hEvent, KMP_CPUEV_WAIT_MS);
        Ms = (DWORD)(GetTickCount64() - T0);
        if (W == WAIT_OBJECT_0) {
          Say("cpuevent: reset ok status=%s engine_state=%u hw_state=%u reason=%u elapsed_us=%llu wait_ms=%lu "
              "note=the engine reset signaled the CPU event", Nts(Inner), Ctl.engine_state, Ctl.hw_state, Ctl.reason,
              (unsigned long long)Ctl.elapsed_us, (unsigned long)Ms);
          g_pass++;
        } else {
          Say("cpuevent: reset FAIL status=%s engine_state=%u wait=%s wait_ms=%lu note=the reset was accepted but the CPU "
              "event was not signaled within %u ms", Nts(Inner), Ctl.engine_state,
              (W == WAIT_TIMEOUT) ? "timeout" : "error", (unsigned long)Ms, KMP_CPUEV_WAIT_MS);
          g_fail++;
          Ok = 0;
        }
      } else {
        Say("cpuevent: reset FAIL rc=%d status=%s engine_state=%u hw_state=%u note=want STATUS_SUCCESS (a READY engine is "
            "required for a manual reset) %s", Rc, Nts(Inner), Ctl.engine_state, Ctl.hw_state, Note);
        g_fail++;
        Ok = 0;
      }
    }
  }

  // 销毁同步对象：系统随即调 DestroyCpuEvent，对象离开适配器的链
  if (hSync != 0) {
    memset(&Do, 0, sizeof(Do));
    Do.hSyncObject = hSync;
    Nt = D3DKMTDestroySynchronizationObject(&Do);
    if (Nt != 0) {
      Say("cpuevent: destroy FAIL nt=%s hsyncobject=0x%X note=the system did not destroy the sync object (DestroyCpuEvent "
          "may have been refused)", Ntx(Nt), hSync);
      g_fail++;
    } else {
      Say("cpuevent: destroy ok hsyncobject=0x%X", hSync);
      g_pass++;
      hSync = 0;
    }
  }

  // 销毁之后不再置位：同一个 0x817 仍然成功，但链上没有对象可置位
  if (Ok) {
    Rc = CpuevFireSend(hAdapter, hDevice, &Matched, &Nt, &Inner, Note, sizeof(Note));
    if (Rc == 3) {
      ULONGLONG T0 = GetTickCount64();

      W = WaitForSingleObject(hEvent, KMP_CPUEV_WAIT_MS);
      Ms = (DWORD)(GetTickCount64() - T0);
      if (W == WAIT_TIMEOUT) {
        Say("cpuevent: after_destroy ok matched=%u wait=timeout wait_ms=%lu note=the object left the adapter chain; a fire "
            "after destroy signals nothing", Matched, (unsigned long)Ms);
        g_pass++;
      } else {
        Say("cpuevent: after_destroy FAIL matched=%u wait=%s wait_ms=%lu note=the event was signaled after the object was "
            "destroyed", Matched, (W == WAIT_OBJECT_0) ? "signal" : "error", (unsigned long)Ms);
        g_fail++;
        Ok = 0;
      }
    } else {
      Say("cpuevent: after_destroy FAIL rc=%d nt=%s status=%s matched=%u %s", Rc, Ntx(Nt), Nts(Inner), Matched, Note);
      g_fail++;
      Ok = 0;
    }
  }

  CloseHandle(hEvent);
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- miracast ----------------------------------------------------------------------------------------------------------
// 投屏判定的读数工具：对每个适配器查询系统给的 Miracast 驱动类型与配套驱动名，每个适配器一行 MIRACAST。
//   类型 = QAI 33（KMTQAITYPE_QUERY_MIRACAST_DRIVER_TYPE，结构 D3DKMT_QUERY_MIRACAST_DRIVER_TYPE，
//   取值 NOT_SUPPORTED = 0 / IHV = 1 / MS = 2 [SDK: shared/d3dkmthk.h]）；
//   配套驱动名 = QAI 29（KMTQAITYPE_MIRACASTCOMPANIONDRIVERNAME，WCHAR[MAX_PATH] [SDK: shared/d3dkmthk.h]）。
// 不带 -Want 时只读、只记录：两个查询的 NTSTATUS 原样打印，不判 PASS/FAIL，末行 pass 恒为 0、退出码 0。它不依赖无线网卡，
// 是"显卡一侧的判定"在无网卡机器上的读法（docs/display/miracast/inbox-stack/platform.md）；行含义见同目录 reference.md。
// 识别"是不是本 GPU"与 enum 共用一套（QueryAdapterDetails → IdentifyAdapter）；识别失败时 ours=0，查询仍执行。
// -Want 给出期望类型时另判 ours=1 的那一行：系统的判定只取决于驱动在类型 16 应答里报不报 VirtualModeSupport，
// 本驱动只在开关 PostComp 为 1 时报（platform.md"显卡一侧的判定"），所以不符的那一行带上 PostComp 的读数。
static int g_miraWant = -1;     // -Want：期望的 D3DKMT_MIRACAST_DRIVER_TYPE（-1 = 只记录不判）

// -Want 的取值：只认三个名字（与 MIRACAST 行的 type= 同名），其余返回 -1
static int
MiracastTypeParse (const char *Name)
{
  if (strcmp(Name, "NOT_SUPPORTED") == 0) return (int)D3DKMT_MIRACAST_DRIVER_NOT_SUPPORTED;
  if (strcmp(Name, "IHV") == 0)           return (int)D3DKMT_MIRACAST_DRIVER_IHV;
  if (strcmp(Name, "MS") == 0)            return (int)D3DKMT_MIRACAST_DRIVER_MS;
  return -1;
}

// 开关 PostComp 的读数：服务键 Parameters 下的 DWORD，写成十进制；没有该值（或类型不对）时写 absent
static void
ReadPostComp (char *Buf, size_t Bytes)
{
  HKEY  Key;
  DWORD Val = 0, Size = sizeof(Val), Type = 0;
  LONG  Rc;

  snprintf(Buf, Bytes, "absent");
  Rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\rk3588gpu\\Parameters", 0,
                     KEY_QUERY_VALUE, &Key);
  if (Rc != ERROR_SUCCESS) {
    return;
  }
  Rc = RegQueryValueExW(Key, L"PostComp", NULL, &Type, (LPBYTE)&Val, &Size);
  RegCloseKey(Key);
  if (Rc == ERROR_SUCCESS && Type == REG_DWORD && Size == sizeof(Val)) {
    snprintf(Buf, Bytes, "%lu", (unsigned long)Val);
  }
}

static const char *
MiracastTypeName (UINT Type, char *Buf, size_t Bytes)
{
  switch (Type) {
    case D3DKMT_MIRACAST_DRIVER_NOT_SUPPORTED: return "NOT_SUPPORTED";
    case D3DKMT_MIRACAST_DRIVER_IHV:           return "IHV";
    case D3DKMT_MIRACAST_DRIVER_MS:            return "MS";
    default:                                   // 未定义取值按十进制原样打印
      snprintf(Buf, Bytes, "%u", Type);
      return Buf;
  }
}

// -Want 时判一行 ours=1 的读数。符合记 PASS；不符写 ERR 并记 FAIL：支持与否不同时按驱动一侧的根因写
// VirtualModeSupport（报 1 = 支持），同为支持而类型不同时写 MiracastDriverType；查询失败时写 rc。
static void
MiracastJudge (LUID Luid, NTSTATUS NtType, UINT Type)
{
  char        WantBuf[16], GotBuf[16], PostComp[16];
  const char *WantName = MiracastTypeName((UINT)g_miraWant, WantBuf, sizeof(WantBuf));
  const char *GotName;
  int         WantOn, GotOn;

  ReadPostComp(PostComp, sizeof(PostComp));
  if (NtType != 0) {
    Say("ERR kmtprobe case=miracast obj=adapter field=MiracastDriverType want=%s got=unknown rc=0x%08lX "
        "ctx=\"PostComp=%s,adapter=0x%08lX:0x%08lX\"", WantName, (unsigned long)NtType, PostComp,
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart);
    g_fail++;
    return;
  }
  GotName = MiracastTypeName(Type, GotBuf, sizeof(GotBuf));
  if (Type == (UINT)g_miraWant) {
    Say("MIRACAST PASS adapter=0x%08lX:0x%08lX want=%s got=%s PostComp=%s", (unsigned long)Luid.HighPart,
        (unsigned long)Luid.LowPart, WantName, GotName, PostComp);
    g_pass++;
    return;
  }
  WantOn = g_miraWant != (int)D3DKMT_MIRACAST_DRIVER_NOT_SUPPORTED;
  GotOn = Type != (UINT)D3DKMT_MIRACAST_DRIVER_NOT_SUPPORTED;
  if (WantOn != GotOn) {
    Say("ERR kmtprobe case=miracast obj=adapter field=VirtualModeSupport want=%d got=%d "
        "ctx=\"PostComp=%s,type=%s,adapter=0x%08lX:0x%08lX\"", WantOn, GotOn, PostComp, GotName,
        (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart);
  } else {
    Say("ERR kmtprobe case=miracast obj=adapter field=MiracastDriverType want=%s got=%s "
        "ctx=\"PostComp=%s,adapter=0x%08lX:0x%08lX\"", WantName, GotName, PostComp, (unsigned long)Luid.HighPart,
        (unsigned long)Luid.LowPart);
  }
  g_fail++;
}

static int
CmdMiracast (void)
{
  D3DKMT_ADAPTERINFO *Arr = NULL;
  ULONG               Count = 0, I;
  NTSTATUS            Nt;
  unsigned            Ours = 0, Errs;

  Nt = EnumAdapters(&Arr, &Count);
  if (Nt != 0 || Count == 0) {
    Say("MIRACAST INFO nt=%s adapters=%lu note=no adapters listed (nt is the enum status); nothing to query "
        "(read-only record, exit 0)", Ntx(Nt), (unsigned long)Count);
    if (g_miraWant >= 0) {
      Say("ENV kmtprobe case=miracast obj=adapter field=ours want=1 got=0 ctx=\"adapters=%lu,nt=%s\"",
          (unsigned long)Count, Ntx(Nt));
      Say("ERRSUM kmtprobe err=0 env=1 skip=0 repeats=0");
      g_skip++;
      return 2;
    }
    return 0;
  }
  for (I = 0; I < Count; I++) {
    AINFO                              Ai;
    D3DKMT_OPENADAPTERFROMLUID         O;
    D3DKMT_CLOSEADAPTER                C;
    D3DKMT_QUERY_MIRACAST_DRIVER_TYPE  Mt;
    D3DKMT_MIRACASTCOMPANIONDRIVERNAME Cn;
    NTSTATUS                           NtOpen, NtType, NtName;
    char                               TypeBuf[16], Name[MAX_PATH * 2];
    const char                        *TypeName;

    QueryAdapterDetails(Arr[I].AdapterLuid, &Ai);   // 打开→查→关一遍，ours= 按 enum 的识别规则
    memset(&O, 0, sizeof(O));
    O.AdapterLuid = Arr[I].AdapterLuid;
    NtOpen = D3DKMTOpenAdapterFromLuid(&O);
    NtType = NtName = NtOpen;                       // 打不开时两个查询都记这个码
    memset(&Mt, 0, sizeof(Mt));
    memset(&Cn, 0, sizeof(Cn));
    if (NtOpen == 0) {
      NtType = Qai(O.hAdapter, KMTQAITYPE_QUERY_MIRACAST_DRIVER_TYPE, &Mt, sizeof(Mt));
      NtName = Qai(O.hAdapter, KMTQAITYPE_MIRACASTCOMPANIONDRIVERNAME, &Cn, sizeof(Cn));
      memset(&C, 0, sizeof(C));
      C.hAdapter = O.hAdapter;
      D3DKMTCloseAdapter(&C);
    }
    // 查询失败时 Mt / Cn 的内容无意义：type 记 unknown、name 记空串，真结果在 nt_type / nt_name 里
    TypeName = (NtType == 0) ? MiracastTypeName((UINT)Mt.MiracastDriverType, TypeBuf, sizeof(TypeBuf)) : "unknown";
    Name[0] = '\0';
    if (NtName == 0) {
      WToUtf8(Cn.MiracastCompanionDriverName, Name, sizeof(Name));
    }
    Say("MIRACAST adapter=0x%08lX:0x%08lX ours=%u type=%s nt_type=%s nt_name=%s name=\"%s\"",
        (unsigned long)Arr[I].AdapterLuid.HighPart, (unsigned long)Arr[I].AdapterLuid.LowPart,
        (unsigned)(Ai.Ours && !Ai.OursDisplay), TypeName, Ntx(NtType), Ntx(NtName), Name);
    if (g_miraWant >= 0 && Ai.Ours && !Ai.OursDisplay) {
      Ours++;
      MiracastJudge(Arr[I].AdapterLuid, NtType, (UINT)Mt.MiracastDriverType);
    }
  }
  free(Arr);
  if (g_miraWant < 0) {
    return 0;
  }
  if (Ours == 0) {
    // 这台机器上没有本驱动的适配器：前提不满足，不是失败
    Say("ENV kmtprobe case=miracast obj=adapter field=ours want=1 got=0 ctx=\"adapters=%lu\"", (unsigned long)Count);
    Say("ERRSUM kmtprobe err=0 env=1 skip=0 repeats=0");
    g_skip++;
    return 2;
  }
  Errs = (unsigned)g_fail;
  Say("ERRSUM kmtprobe err=%u env=0 skip=0 repeats=0", Errs);
  return 0;
}

// ---- main ------------------------------------------------------------------------------------------------------------

// 0xE06 GPU_CLOCK——运行中切换 GPU 频率（管理级 + Level 2）。板上判据在压力负载下逐档轮换，因此这个
// 子命令自己循环：每档发一次 Escape，两次之间停 50 ms（约 3 帧，与选档周期相同）。
// 判据：信封 status 0、Result.Status 0、AppliedMhz 等于请求值、SelAfter & 0x40FF 等于该档的源与分频编码。
// 750 档的 CPLL 核对不过时驱动按设计回落到 594（AppliedMhz = 594），记 INFO、不算 FAIL。
#define KMP_CLOCK_INTERVAL_MS  50u
static unsigned long g_clockSeconds;   // clock -Seconds：> 0 时至少跑这么多秒（板上 10 分钟轮换用）
static int g_clockUnchecked;           // clock -Unchecked：非 0 时跳过本地五档检查，表外频率原样交给驱动（只用于检查内核驱动的拒绝分支）

// 各档的 CLKSEL_CON158 低 16 位（板上实测 0x1F05 = GPLL ÷6、0x1F01 = GPLL ÷2、0x1F21 = CPLL ÷2；
// 297 与 396 按选频表的分频推出：GPLL ÷4 = 3、÷3 = 2）
static const struct {
  unsigned Mhz;
  uint32_t Want;
} KmpClockCodes[] = {
  { 198u, 0x0005u },
  { 297u, 0x0003u },
  { 396u, 0x0002u },
  { 594u, 0x0001u },
  { 750u, 0x0021u },
};

static uint32_t
KmpClockWant (unsigned long long Mhz)
{
  size_t I;

  for (I = 0; I < sizeof(KmpClockCodes) / sizeof(KmpClockCodes[0]); I++) {
    if ((unsigned long long)KmpClockCodes[I].Mhz == Mhz) {
      return KmpClockCodes[I].Want;
    }
  }
  return 0xFFFFFFFFu;
}

static int
CmdClock (const unsigned long long *MhzList, int N, int Rounds, int Seconds, int Unchecked)
{
  LUID          Luid;
  int           Ours = 0, Prep, Ret = 0, Round, I, Sent = 0, Done = 0;
  D3DKMT_HANDLE hAdapter = 0, hDevice = 0;
  uint8_t      *Buf;
  uint32_t      Total;
  ULONGLONG     Start = GetTickCount64();

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  Buf = EscAlloc(RKGPU_ESC_GPU_CLOCK, 0, 0, &Total);
  if (Buf == NULL) {
    Say("CLOCK FAIL cmd=clock note=out of memory");
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Say("CLOCK INFO cmd=clock targets=%d rounds=%d (0 = no round limit) seconds=%d interval_ms=%u elevated=%d%s note=0xE06 "
      "switches the GPU clock without gating it: envelope status 0, result status 0, applied == requested, "
      "sel & 0x40ff == the step's code", N, Rounds, Seconds, KMP_CLOCK_INTERVAL_MS, SelfElevated(),
      Unchecked ? " unchecked=1" : "");

  for (Round = 0; (Rounds == 0 || Round < Rounds) && Ret == 0 && !Done; Round++) {
    for (I = 0; I < N && Ret == 0; I++) {
      rkgpu_esc_gpu_clock_out *Out = (rkgpu_esc_gpu_clock_out *)(Buf + RKGPU_ESC_ARGS_OFFSET);
      unsigned long long       Req = MhzList[I];
      uint32_t                 Want = KmpClockWant(Req);
      NTSTATUS                 Nt;
      int32_t                  Inner = 0;
      DWORD                    Ms = 0;

      // 缓冲在整轮里复用：上一次调用的出参（32 B）盖写入参并把信封 args_size 置为 32，每次发送前必须重填，
      // 否则下一次被信封校验拒成 0xC000000D（开发板实测：轮换到第二次 594 MHz 时即此原因）
      rkgpu_esc_gpu_clock_refill(Buf, (uint32_t)Req);
      Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_GPU_CLOCK, Buf, Total, &Inner, &Ms);
      Sent++;
      if (Nt != 0 || Inner != 0) {
        Say("CLOCK FAIL request_mhz=%llu nt=%s status=%s note=%s", Req, Ntx(Nt), Nts(Inner),
            Nt != 0 ? ChannelHint(Nt) : StatusHint(RKGPU_ESC_GPU_CLOCK, Inner));
        g_fail++;
        Ret = 1;
        break;
      }
      if (Out->Result.Status != 0) {
        Say("CLOCK FAIL request_mhz=%llu result_status=%s step=%u applied_mhz=%u note=the switch was refused; the KMD 'W' "
            "line names the object, field and value", Req, Ntx((NTSTATUS)Out->Result.Status), Out->Result.Step, Out->AppliedMhz);
        g_fail++;
        Ret = 1;
        break;
      }
      if (Req == 0) {
        // 0 = 清除 0xE06 设定的工具档：驱动不换档，恢复按负载选档；没有可核对的那一档编码。
        Say("CLOCK INFO round=%d request_mhz=0 applied_mhz=%u sel=0x%08X div_first=%u note=the tool setting is cleared, "
            "the governor picks the clock from the load again", Round, Out->AppliedMhz, Out->SelAfter, Out->DivFirst);
        g_skip++;
      } else if (Want == 0xFFFFFFFFu) {
        // -Unchecked 的表外频率没有本地期望编码，无从核对 sel；按驱动现状（GpuClkFind 不认表外频率）
        // 成功返回走不到这里，真走到说明驱动行为变了，如实记录回读值供对照，不判 PASS/FAIL
        Say("CLOCK INFO round=%d request_mhz=%llu applied_mhz=%u sel=0x%08X div_first=%u note=no local expected code (-Unchecked), sel not verified",
            Round, Req, Out->AppliedMhz, Out->SelAfter, Out->DivFirst);
        g_skip++;
      } else if ((Out->SelAfter & 0x40FFu) != Want) {
        if (Out->AppliedMhz == 594u && Req == 750u) {
          Say("CLOCK INFO round=%d request_mhz=750 applied_mhz=594 sel=0x%08X (&0x40ff = 0x%04X want 0x%04X) div_first=%u "
              "note=the driver's CPLL check failed and it fell back to 594 MHz by design", Round, Out->SelAfter,
              Out->SelAfter & 0x40FFu, Want, Out->DivFirst);
          g_skip++;                                 // 750 档没有核对成：按设计回落，不算通过也不算失败
        } else {
          Say("CLOCK FAIL round=%d request_mhz=%llu applied_mhz=%u sel=0x%08X (&0x40ff = 0x%04X want 0x%04X) div_first=%u",
              Round, Req, Out->AppliedMhz, Out->SelAfter, Out->SelAfter & 0x40FFu, Want, Out->DivFirst);
          g_fail++;
          Ret = 1;
          break;
        }
      } else {
        Say("CLOCK PASS round=%d request_mhz=%llu applied_mhz=%u sel=0x%08X (&0x40ff = 0x%04X) div_first=%u esc_us=%llu ms=%lu",
            Round, Req, Out->AppliedMhz, Out->SelAfter, Out->SelAfter & 0x40FFu, Out->DivFirst, Out->Result.ElapsedUs,
            (unsigned long)Ms);
        g_pass++;
      }
      if (Seconds > 0 && (GetTickCount64() - Start) >= (ULONGLONG)Seconds * 1000ull) {
        Done = 1;
        break;
      }
      if ((Rounds == 0 || Round != Rounds - 1) || I != N - 1) {
        Sleep(KMP_CLOCK_INTERVAL_MS);
      }
    }
  }
  free(Buf);
  CloseTarget(hAdapter, hDevice);
  Say("CLOCK INFO switches=%d elapsed_ms=%llu%s", Sent, GetTickCount64() - Start, Done ? " (time limit reached)" : "");
  return Ret;
}

// ---- ctm --------------------------------------------------------------------------------------------------
// 按预设造 3×4 结构，经 Escape 0xE09 DISP_CTM 走与类型 4 同一个按目标入口，打印一行结果与读回。
// 预设 0 = 恒等并关表，1 = 通道轮换（R←G、G←B、B←R），2 = 全通道 × 0.5。需要 ColorTransform = 1、管理级 + Level 2。
static int
CmdCtm (uint32_t Target, uint32_t Preset)
{
  LUID                 Luid;
  int                  Ours = 0, Prep, Ok = 1;
  D3DKMT_HANDLE        hAdapter = 0, hDevice = 0;
  uint8_t             *Buf;
  uint32_t             Total = 0;
  int32_t              Inner = 0;
  DWORD                Ms = 0;
  NTSTATUS             Nt;
  rkgpu_esc_hdr       *H;
  rkgpu_esc_disp_ctm_in  *In;
  rkgpu_esc_disp_ctm_out *Out;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  Buf = EscAlloc(RKGPU_ESC_DISP_CTM, 0, 0, &Total);
  if (Buf == NULL) {
    Say("CTM FAIL target=%u preset=%u note=cannot allocate the escape buffer for 0xE09", Target, Preset);
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  In = (rkgpu_esc_disp_ctm_in *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  In->target = Target;
  In->preset = Preset;
  Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DISP_CTM, Buf, Total, &Inner, &Ms);
  H = (rkgpu_esc_hdr *)Buf;
  Out = (rkgpu_esc_disp_ctm_out *)(Buf + RKGPU_ESC_ARGS_OFFSET);

  if (Nt != 0) {
    Say("CTM FAIL target=%u preset=%u escape_nt=%s note=D3DKMTEscape(0xE09) did not reach the driver (%s)", Target,
        Preset, Ntx(Nt), ChannelHint(Nt));
    Ok = 0;
    g_fail++;
  } else if (Inner != 0) {
    Say("CTM FAIL target=%u preset=%u inner=%s note=the driver refused the escape (%s); ColorTransform must be 1, "
        "the caller needs admin and Level 2, and the target must be 0 or 1 with preset 0..3", Target, Preset, Nts(Inner),
        StatusHint(RKGPU_ESC_DISP_CTM, Inner));
    Ok = 0;
    g_fail++;
  } else if (!CheckEnvelope(0, H, Total, RKGPU_ESC_DISP_CTM) || H->args_size != (uint32_t)sizeof(*Out) ||
             Out->size != (uint32_t)sizeof(*Out)) {
    Say("CTM FAIL target=%u preset=%u note=envelope or args_size mismatch after 0xE09 (args_out=%u, size=%u, want %u)",
        Target, Preset, H->args_size, Out->size, (unsigned)sizeof(*Out));
    Ok = 0;
    g_fail++;
  } else {
    Say("CTM target=%u preset=%u status=%s port=%u vp=%u ctm=0x%08X ctrl=0x%08X table_on=%u readback=%s",
        Target, Preset, Nts(Out->status), Out->port, Out->vp, Out->ctm_result, Out->ctrl, Out->table_on,
        Out->readback ? "ok" : "mismatch");
    if (Preset == 3u) {
      // 判据读法（docs/display/hdr/color-transform/testing.md 的"3D 表与 1D 表的先后"）：同一份矩阵与 1D 表在两种
      // 次序下给出的纯色不同，屏幕读到哪一组就是哪一种次序。这一行只写出期望值，屏幕读数由人在场判。
      Say("CTM ORDER preset=3 solid=0x00FFFF 1d-first=FF 00 00 red 3d-first=FF FF 00 yellow now=1d-first "
          "note=read the main colour on the screen; red means the 1D gamma table acts before the 3D table "
          "(the tables this driver builds), yellow means the 3D table acts first");
    }
    if (Out->status != 0 || Out->readback == 0u) {
      Ok = 0;
      g_fail++;
    } else {
      g_pass++;                                     // 驱动受理且读回与写入相同
    }
  }

  free(Buf);
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- link：0xE04 DISP_LINK 的两种出参长度（共享头 §16b）---------------------------------------------------------
// 共享头 §16b：出参容量 272～391 B 时驱动只写第 1 版（rkgpu_disp_link，块头 Size = 272、Version = 1，逐字节与加入
// 第 2 版之前相同）；容量不小于 392 B 时写第 2 版（rkgpu_disp_link2，块头 Size = 392、Version = 2，前 272 B 之后接
// rkgpu_disp_diag_tgt Tgt[3]，目标 0、1、2 各 40 B）。gpudiag link 的 -OutLen 两档与这里同口径。
// 用法 `link [272] [392]`：位置参数是要的出参容量，只认 272 与 392，可给一档或两档；不给时缺省一档 = 自动先要 392，
// 驱动只回 272 时按第 1 版判 PASS 并注一行（旧包）。钉死容量时块头或回写的 args_size 对不上就逐项打一行
// obj=/field=/want=/got=，该档计 FAIL。需要管理级 + Level 2。
#define KMP_LINK_V1_BYTES   ((uint32_t)sizeof(rkgpu_disp_link))       // 272
#define KMP_LINK_V2_BYTES   ((uint32_t)sizeof(rkgpu_disp_link2))      // 392

static int
CmdLink (const unsigned long long *Lens, int Count)
{
  LUID          Luid;
  int           Ours = 0, Prep, Ok = 1, Round, Rounds = Count > 0 ? Count : 1;
  D3DKMT_HANDLE hAdapter = 0, hDevice = 0;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }
  for (Round = 0; Round < Rounds; Round++) {
    uint32_t         Ask = Count > 0 ? (uint32_t)Lens[Round] : 0u;     // 0 = 自动：先要第 2 版的 392 B
    uint32_t         Cap = Ask != 0u ? Ask : KMP_LINK_V2_BYTES;
    uint8_t         *Buf;
    uint32_t         Total = 0;
    int32_t          Inner = 0;
    DWORD            Ms = 0;
    NTSTATUS         Nt;
    rkgpu_esc_hdr   *H;
    rkgpu_disp_link *L;
    int              Bad = 0, V1 = 0, V2 = 0, T;

    Buf = EscAlloc(RKGPU_ESC_DISP_LINK, Cap, 0, &Total);
    if (Buf == NULL) {
      Say("LINK FAIL out_len=%u note=cannot allocate the escape buffer for 0xE04", Cap);
      g_fail++;
      Ok = 0;
      break;
    }
    Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DISP_LINK, Buf, Total, &Inner, &Ms);
    H = (rkgpu_esc_hdr *)Buf;
    L = (rkgpu_disp_link *)(Buf + RKGPU_ESC_ARGS_OFFSET);
    if (Nt != 0) {
      Say("LINK FAIL out_len=%u escape_nt=%s note=D3DKMTEscape(0xE04) did not reach the driver (%s)", Cap, Ntx(Nt),
          ChannelHint(Nt));
      Bad = 1;
    } else if (Inner != 0) {
      Say("LINK FAIL out_len=%u inner=%s note=the driver refused the escape (%s); 0xE04 needs admin and Level 2", Cap,
          Nts(Inner), StatusHint(RKGPU_ESC_DISP_LINK, Inner));
      Bad = 1;
    } else if (!CheckEnvelope(0, H, Total, RKGPU_ESC_DISP_LINK)) {
      Bad = 1;
    } else {
      // 块头：钉死容量时按容量定期望（272 → 第 1 版、392 → 第 2 版）；自动档两版都收，回第 1 版时注一行旧包
      V1 = (L->Size == KMP_LINK_V1_BYTES && L->Version == RKGPU_DISP_LINK_VERSION);
      V2 = (L->Size == KMP_LINK_V2_BYTES && L->Version == RKGPU_DISP_LINK_VERSION_2);
      if (Ask == 0u) {
        if (!V1 && !V2) {
          Say("LINK FAIL out_len=%u obj=rkgpu_disp_link field=Size|Version want=%u/%u or %u/%u got=%u/%u", Cap,
              KMP_LINK_V1_BYTES, RKGPU_DISP_LINK_VERSION, KMP_LINK_V2_BYTES, RKGPU_DISP_LINK_VERSION_2, L->Size,
              L->Version);
          Bad = 1;
        }
      } else {
        uint32_t ExpSize = Ask >= KMP_LINK_V2_BYTES ? KMP_LINK_V2_BYTES : KMP_LINK_V1_BYTES;
        uint32_t ExpVer = Ask >= KMP_LINK_V2_BYTES ? RKGPU_DISP_LINK_VERSION_2 : RKGPU_DISP_LINK_VERSION;

        if (L->Size != ExpSize) {
          Say("LINK FAIL out_len=%u obj=rkgpu_disp_link field=Size want=%u got=%u", Cap, ExpSize, L->Size);
          Bad = 1;
        }
        if (L->Version != ExpVer) {
          Say("LINK FAIL out_len=%u obj=rkgpu_disp_link field=Version want=%u got=%u note=out_len %u B asks for "
              "version %u; a package without the version 2 block answers version 1", Cap, ExpVer, L->Version, Cap,
              ExpVer);
          Bad = 1;
        }
      }
      if (Bad == 0) {
        // 回写的 args_size = 驱动实际写出的字节数：第 1 版 272、第 2 版 392，必须与块头同值
        uint32_t ExpWrite = V2 ? KMP_LINK_V2_BYTES : KMP_LINK_V1_BYTES;

        if (H->args_size != ExpWrite) {
          Say("LINK FAIL out_len=%u obj=rkgpu_esc_hdr field=args_size want=%u got=%u", Cap, ExpWrite, H->args_size);
          Bad = 1;
        }
      }
      if (Bad == 0) {
        Say("LINK PASS out_len=%u size=%u version=%u gpu_display=%u port_mask=0x%X lit=%u/%u pixel_khz=%u/%u "
            "char_khz=%u/%u targets=%u ms=%lu", Cap, L->Size, L->Version, L->GpuDisplay, L->PortMask, L->Lit[0],
            L->Lit[1], L->PixelKhz[0], L->PixelKhz[1], L->CharRateKhz[0], L->CharRateKhz[1],
            V2 ? RKGPU_DISP_LINK_TGT_COUNT : 0u, (unsigned long)Ms);
        for (T = 0; V2 && T < (int)RKGPU_DISP_LINK_TGT_COUNT; T++) {
          const rkgpu_disp_diag_tgt *G = &((const rkgpu_disp_link2 *)L)->Tgt[T];

          Say("LINK target=%d connectivity=%u topology=%u link=%u modeset=%u monitor=%u scanout=%u error=%u "
              "bandwidth=%u crc=%u substatus=0x%X", T, G->Connectivity, G->Topology, G->LinkState, G->ModeSet,
              G->MonitorState, G->ScanoutState, G->ErrorState, G->Bandwidth, G->BufferCrc, G->SubStatus);
        }
        if (V1 && Ask == 0u) {
          Say("LINK INFO out_len=%u note=the driver answered version 1: this package has no display diagnostics "
              "section; pass 392 to require version 2", Cap);
        }
      }
    }
    free(Buf);
    if (Bad) {
      g_fail++;
      Ok = 0;
    } else {
      g_pass++;
    }
  }
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- histbuf：历史缓冲的分配与 CPU 读写 ----------------------------------------------------------------------
// 判据：rkgpu_version.caps 有 RKGPU_CAP_HISTORY_BUFFER 时才继续，没有时打 SKIP 并以 0 退出（旧内核没有这一位）。
//   有这一位时先开系统的历史缓冲开关（见下面 HistBufEtwStart 前的说明）：开一个只在内存里的私有 ETW 会话，打开
//   Microsoft-Windows-DxgKrnl 的 0x4000（HistoryBuffer）与 0x1 两个关键字，再以 D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS
//   询问本设备，应回 Enabled = 1。之后 CreateAllocation2（4 KiB，私有数据 = RKG_ALLOC_PRIV2 的 Base.Flags 带
//   RKG_ALLOC_PRIV_F_HISTORY_BUFFER）应成功；Lock2 写 16 字节头与 3 个时间戳后读回相同；同一私有标志再带
//   F_SCANOUT、以及按 CreateResource|CreateShared|NtSecuritySharing 建成共享资源时都应被内核拒
//   （STATUS_INVALID_PARAMETER，规则见 docs/kmd/diagnostics/perf-data/reference.md）。每步一行
//   `histbuf: <step> ok|FAIL - …`，ok 步计入末行的 pass。只读写内存，不画任何东西。
#define KMP_HIST_BYTES       0x1000ull        // 历史缓冲的分配大小：4 KiB（一个头加 3 个时间戳远小于它）
#define KMP_HIST_HDR_BYTES   16u              // DXGK_HISTORY_BUFFER_HEADER：四个 32 位字段
#define KMP_HIST_TS_COUNT    3u               // 头里报 3 个时间戳：开始、结束与一个标记
#define KMP_HIST_TS_BYTES    8u
#define KMP_HIST_CB_SEQ      0x1234u          // 写进 RenderCbSequence 的值（本命令不提交，只是标记）

// 与 shared/d3dkmddi.h 的 DXGK_HISTORY_BUFFER_HEADER 同布局（工具不引内核头，这里自己声明四个 32 位字段）。
typedef struct KMP_HIST_HDR {
  uint32_t RenderCbSequence;
  uint32_t NumTimestamps;
  uint32_t PrivateDataSize;
  uint32_t Reserved;
} KMP_HIST_HDR;
RKGPU_W_STATIC_ASSERT(sizeof(KMP_HIST_HDR) == KMP_HIST_HDR_BYTES, "the history buffer header is four 32-bit fields");


// 一行 `histbuf: <step> ok|FAIL - <细节>`；同时维护 pass/fail 与工具的 g_fail（退出码）。
static int
HistBufStep (const char *Step, int Ok, const char *Fmt, ...)
{
  char    Detail[480];
  va_list Ap;

  Detail[0] = '\0';
  if (Fmt != NULL) {
    va_start(Ap, Fmt);
    vsnprintf(Detail, sizeof(Detail), Fmt, Ap);
    va_end(Ap);
  }
  if (Detail[0] != '\0') {
    Say("histbuf: %s %s - %s", Step, Ok ? "ok" : "FAIL", Detail);
  } else {
    Say("histbuf: %s %s", Step, Ok ? "ok" : "FAIL");
  }
  if (Ok) {
    g_pass++;
  } else {
    g_fail++;
  }
  return Ok;
}

// 建一个 4 KiB 的历史缓冲分配，或期望被拒的同组合：PrivFlags 原样进 RKG_ALLOC_PRIV2.Base.Flags。
// Shared = 1 时按 CreateResource|CreateShared|NtSecuritySharing 建（内核只看到 Flags.Resource）。
// 回 D3DKMTCreateAllocation2 的 NTSTATUS；*hAlloc 是它回的分配句柄（失败时 0）。
static NTSTATUS
HistBufCreate (D3DKMT_HANDLE hDevice, uint32_t PrivFlags, int Shared, D3DKMT_HANDLE *hAlloc)
{
  D3DKMT_CREATEALLOCATION Ca;
  D3DDDI_ALLOCATIONINFO2  Ai;
  RKG_ALLOC_PRIV2         Priv;
  NTSTATUS                Nt;

  *hAlloc = 0;
  memset(&Priv, 0, sizeof(Priv));
  Priv.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  Priv.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  Priv.Base.Flags = (uint16_t)PrivFlags;
  Priv.Base.BoFlags = 0;
  Priv.Base.ExclusiveVmSeq = 0;
  Priv.Base.Label = (uint64_t)GetCurrentProcessId() << 32;
  Priv.Size = KMP_HIST_BYTES;
  Priv.Alignment = 0;
  Priv.Reserved = 0;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &Priv;
  Ai.PrivateDriverDataSize = (UINT)sizeof(Priv);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  if (Shared) {
    Ca.Flags.CreateResource = 1;
    Ca.Flags.CreateShared = 1;
    Ca.Flags.NtSecuritySharing = 1;
  }
  Nt = D3DKMTCreateAllocation2(&Ca);
  *hAlloc = Ai.hAllocation;
  return Nt;
}

// Lock2 取 CPU 视图；映射留在 L->pData（为空表示没有视图）。
static NTSTATUS
HistBufLock (D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hAlloc, D3DKMT_LOCK2 *L)
{
  memset(L, 0, sizeof(*L));
  L->hDevice = hDevice;
  L->hAllocation = hAlloc;
  return D3DKMTLock2(L);
}

// 写 16 字节头与 Count 个时间戳：头的四个字段是 RenderCbSequence、NumTimestamps、PrivateDataSize 0、Reserved 0，
//   头之后每 8 字节一个时间戳。返回 1 = 写完；0 = CPU 访问抛异常（*Code 是异常码）。
static int
HistBufWrite (volatile void *View, uint32_t CbSequence, uint32_t Count, const uint64_t *Ts, DWORD *Code)
{
  volatile uint32_t *W32 = (volatile uint32_t *)View;
  volatile uint64_t *W64 = (volatile uint64_t *)View;
  uint32_t           I;

  *Code = 0;
  __try {
    W32[0] = CbSequence;              // RenderCbSequence
    W32[1] = Count;                   // NumTimestamps
    W32[2] = 0u;                      // PrivateDataSize（本项目不用私有数据）
    W32[3] = 0u;                      // Reserved
    for (I = 0u; I < Count; I++) {
      W64[2u + I] = Ts[I];            // 头之后（偏移 16）起的时间戳数组
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *Code = GetExceptionCode();
    return 0;
  }
  return 1;
}

// 只读比对同一个映射里的头与 Count 个时间戳。返回 0 = 相同；1 = 不同（*Bad 是第一个不同的字节偏移）；
//   2 = CPU 访问抛异常（*Code 是异常码）。
static int
HistBufCompare (volatile void *View, uint32_t CbSequence, uint32_t Count, const uint64_t *Ts, uint32_t *Bad, DWORD *Code)
{
  volatile uint32_t *W32 = (volatile uint32_t *)View;
  volatile uint64_t *W64 = (volatile uint64_t *)View;
  uint32_t           I;

  *Bad = 0u;
  *Code = 0;
  __try {
    if (W32[0] != CbSequence) {
      *Bad = 0u;
      return 1;
    }
    if (W32[1] != Count) {
      *Bad = 4u;
      return 1;
    }
    if (W32[2] != 0u) {
      *Bad = 8u;
      return 1;
    }
    if (W32[3] != 0u) {
      *Bad = 12u;
      return 1;
    }
    for (I = 0u; I < Count; I++) {
      if (W64[2u + I] != Ts[I]) {
        *Bad = KMP_HIST_HDR_BYTES + KMP_HIST_TS_BYTES * I;
        return 1;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *Code = GetExceptionCode();
    return 2;
  }
  return 0;
}

// 销毁一个分配（收尾用；失败只忽略——进程退出时由 dxgkrnl 清）。
static void
HistBufDestroy (D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hAlloc)
{
  D3DKMT_DESTROYALLOCATION2 Da;

  if (hAlloc == 0) {
    return;
  }
  memset(&Da, 0, sizeof(Da));
  Da.hDevice = hDevice;
  Da.phAllocationList = &hAlloc;
  Da.AllocationCount = 1;
  (VOID)D3DKMTDestroyAllocation2(&Da);
}

// 系统建历史缓冲分配的前提（dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444 的反汇编，规则写在
//   docs/kmd/diagnostics/perf-data/platform.md 的"历史缓冲"）：
//   * 驱动在 DxgkDdiCreateAllocation 里报 HistoryBuffer 的分配，dxgkrnl 在 DXGDEVICE::CreateVidMmAllocations 里核
//     设备上的"允许建历史缓冲"标志与物理适配器的精度数组；标志为 0 时回滚驱动已建的分配、回 STATUS_UNSUCCESSFUL
//     （0xC0000001），驱动日志里只看到同一毫秒内的建、开、关、毁。
//   * 这个标志只由 D3DKMTEscape(Type = D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS, hDevice) 写：dxgkrnl 在 Escape 那一刻看
//     DxgKrnl 提供者的关键字，MatchAnyKeyword 含 0x4000 且与 0x461C8ED7 有交集、MatchAllKeyword 是 0x461C8ED7 的子集，
//     并且有一个物理适配器有精度数组时写 1，否则写 0；同时把结果回给 D3DKMT_HISTORY_BUFFER_STATUS.Enabled。
//   所以本命令开一个私有会话（只缓冲在内存，不写文件，不读事件），打开 0x4000 与 0x1（0x1 在 0x461C8ED7 里），
//   再对本设备发这个 Escape。会话名带进程号；命令结束时关掉。要管理员权限。
#include <evntrace.h>   // StartTraceW / EnableTraceEx2 / ControlTraceW（advapi32.lib，构建脚本已链）

static const GUID KmpDxgKrnlGuid ={ 0x802ec45a, 0x1e99, 0x4b83, { 0x99, 0x20, 0x87, 0xc9, 0x82, 0x77, 0xba, 0x9d } };
#define KMP_HIST_ETW_KEYWORDS  0x4001ull   // 0x4000 HistoryBuffer | 0x1
#define KMP_HIST_ETW_NAME_CHARS 64u

typedef struct KMP_HIST_ETW {
  EVENT_TRACE_PROPERTIES Props;
  WCHAR                  Name[KMP_HIST_ETW_NAME_CHARS];
} KMP_HIST_ETW;

static void
HistBufEtwProps (KMP_HIST_ETW *S)
{
  WCHAR Name[KMP_HIST_ETW_NAME_CHARS];

  memcpy(Name, S->Name, sizeof(Name));
  memset(S, 0, sizeof(*S));
  memcpy(S->Name, Name, sizeof(Name));
  S->Props.Wnode.BufferSize = (ULONG)sizeof(*S);
  S->Props.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
  S->Props.Wnode.ClientContext = 1;                  // QPC 时间戳
  S->Props.LogFileMode = EVENT_TRACE_BUFFERING_MODE;  // 只在内存里循环，不写文件、不要消费者
  S->Props.BufferSize = 64;                          // KiB
  S->Props.MinimumBuffers = 4;
  S->Props.MaximumBuffers = 4;
  S->Props.LoggerNameOffset = (ULONG)FIELD_OFFSET(KMP_HIST_ETW, Name);
}

// 开会话并打开 DxgKrnl 的两个关键字。回 Win32 错误码（0 = 成功）；*Step 是失败的那一步名。同名会话还在（上一次
//   被中途结束）时先关掉再开一次。
static ULONG
HistBufEtwStart (KMP_HIST_ETW *S, TRACEHANDLE *h, const char **Step)
{
  ULONG Err;

  *h = 0;
  memset(S->Name, 0, sizeof(S->Name));
  _snwprintf_s(S->Name, KMP_HIST_ETW_NAME_CHARS, _TRUNCATE, L"kmtprobe-histbuf-%lu", GetCurrentProcessId());
  HistBufEtwProps(S);
  *Step = "StartTraceW";
  Err = StartTraceW(h, S->Name, &S->Props);
  if (Err == ERROR_ALREADY_EXISTS) {
    HistBufEtwProps(S);
    (VOID)ControlTraceW(0, S->Name, &S->Props, EVENT_TRACE_CONTROL_STOP);
    HistBufEtwProps(S);
    Err = StartTraceW(h, S->Name, &S->Props);
  }
  if (Err != ERROR_SUCCESS) {
    *h = 0;
    return Err;
  }
  *Step = "EnableTraceEx2";
  Err = EnableTraceEx2(*h, &KmpDxgKrnlGuid, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION,
                       KMP_HIST_ETW_KEYWORDS, 0, 0, NULL);
  return Err;
}

static void
HistBufEtwStop (KMP_HIST_ETW *S, TRACEHANDLE h)
{
  if (h == 0) {
    return;
  }
  HistBufEtwProps(S);
  (VOID)ControlTraceW(h, NULL, &S->Props, EVENT_TRACE_CONTROL_STOP);
}

// 问系统本设备能不能建历史缓冲（同时让系统按此刻的 ETW 关键字写设备上的标志）。
static NTSTATUS
HistBufStatus (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, D3DKMT_HISTORY_BUFFER_STATUS *S)
{
  D3DKMT_ESCAPE E;

  memset(S, 0, sizeof(*S));
  memset(&E, 0, sizeof(E));
  E.hAdapter = hAdapter;
  E.hDevice = hDevice;
  E.Type = D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS;
  E.pPrivateDriverData = S;
  E.PrivateDriverDataSize = (UINT)sizeof(*S);
  return D3DKMTEscape(&E);
}

static int
CmdHistBuf (void)
{
  static const uint64_t Ts[KMP_HIST_TS_COUNT] = { 0x1000ull, 0x2000ull, 0x2100ull };   // 开始、结束与一个标记
  LUID                      Luid;
  int                       Ours = 0, Prep, Ok = 1, Rc;
  D3DKMT_HANDLE             hAdapter = 0, hDevice = 0, hAlloc = 0, hExtra = 0;
  D3DKMT_LOCK2              L, L2;
  D3DKMT_UNLOCK2            U;
  MEMORY_BASIC_INFORMATION  Mbi;
  RKG_QAI_PRIV_HDR          H;
  struct rkgpu_version      V;
  uint8_t                   Buf[KMP_QAI_BUF];
  SIZE_T                    Region;
  uint32_t                  Bad = 0u;
  DWORD                     Code = 0;
  NTSTATUS                  Nt;
  KMP_HIST_ETW              Etw;
  TRACEHANDLE               hEtw = 0;
  D3DKMT_HISTORY_BUFFER_STATUS Hs;
  const char               *EtwStep = "";
  ULONG                     EtwErr;
  int                       EtwBefore = -1;      // 开会话之前 Escape 回的 Enabled（-1 = Escape 失败）

  memset(&Etw, 0, sizeof(Etw));
  memset(&L, 0, sizeof(L));
  memset(&L2, 0, sizeof(L2));
  memset(&H, 0, sizeof(H));
  memset(&V, 0, sizeof(V));
  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep != 1) {
    return Prep == 2 ? 2 : 1;
  }

  // 1. 能力位：旧内核没有这一位时 SKIP（用户态据此决定建不建带时间标记的命令列表的历史缓冲）
  QaiPrivRequest(Buf);
  Nt = Qai(hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Buf, KMP_QAI_BUF);
  memcpy(&H, Buf, sizeof(H));
  if (Nt != 0 || H.Magic != RKG_QAI_PRIV_MAGIC || H.PayloadSize < (uint32_t)sizeof(V)) {
    HistBufStep("caps", 0, "nt=%s magic=0x%08X payload=%u note=UMDRIVERPRIVATE did not return struct rkgpu_version",
                Ktx(Nt), H.Magic, H.PayloadSize);
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  memcpy(&V, Buf + KMP_QAI_PAYLOAD, sizeof(V));
  if ((V.caps & RKGPU_CAP_HISTORY_BUFFER) == 0ull) {
    Say("SKIP: history buffer not supported by this driver (caps 0x%016llX)", (unsigned long long)V.caps);
    g_skip++;
    CloseTarget(hAdapter, hDevice);
    return 2;
  }
  HistBufStep("caps", 1, "caps 0x%016llX has RKGPU_CAP_HISTORY_BUFFER (0x%llX)", (unsigned long long)V.caps,
              (unsigned long long)RKGPU_CAP_HISTORY_BUFFER);

  // 2. 系统的历史缓冲开关：先记下开会话之前的回答（只打印），再开会话、重问，应回 Enabled = 1
  Nt = HistBufStatus(hAdapter, hDevice, &Hs);
  EtwBefore = (Nt == 0) ? (int)Hs.Enabled : -1;
  Say("histbuf: status_before - escape=HISTORY_BUFFER_STATUS nt=%s enabled=%d note=1 only while an ETW session has "
      "Microsoft-Windows-DxgKrnl keyword 0x4000 on", Ktx(Nt), EtwBefore);
  EtwErr = HistBufEtwStart(&Etw, &hEtw, &EtwStep);
  if (!HistBufStep("etw", EtwErr == ERROR_SUCCESS, "session=%ls provider=Microsoft-Windows-DxgKrnl keywords=0x%llX "
                   "mode=buffering call=%s win32=%lu%s", Etw.Name, (unsigned long long)KMP_HIST_ETW_KEYWORDS, EtwStep,
                   (unsigned long)EtwErr, (EtwErr == ERROR_ACCESS_DENIED) ? " note=run as administrator" : "")) {
    Ok = 0;
    goto Close;
  }
  Nt = HistBufStatus(hAdapter, hDevice, &Hs);
  if (!HistBufStep("status", Nt == 0 && Hs.Enabled != 0,
                   "escape=HISTORY_BUFFER_STATUS nt=%s enabled=%u want 1 note=without it the system rolls a history "
                   "buffer allocation back with 0xC0000001 after the driver built it", Ktx(Nt), (unsigned)Hs.Enabled)) {
    Ok = 0;
    goto Close;
  }

  // 3. 建 4 KiB、私有标志带历史缓冲位的分配
  Nt = HistBufCreate(hDevice, RKG_ALLOC_PRIV_F_HISTORY_BUFFER, 0, &hAlloc);
  if (!HistBufStep("create", Nt == 0 && hAlloc != 0, "bytes=%llu priv_flags=0x%04X nt=%s halloc=0x%X want success",
                   (unsigned long long)KMP_HIST_BYTES, (unsigned)RKG_ALLOC_PRIV_F_HISTORY_BUFFER, Ktx(Nt), hAlloc)) {
    // 失败时补一行入参：D3DKMT_CREATEALLOCATION.Flags 全 0（设备分配，不是资源），分配数 1，私有数据大小
    Say("histbuf: create args - bytes=%llu priv_flags=0x%04X priv_bytes=%u create_flags=0x00000000 allocations=1 "
        "history_buffer_status=%u (before the session %d) nt=0x%08lX", (unsigned long long)KMP_HIST_BYTES,
        (unsigned)RKG_ALLOC_PRIV_F_HISTORY_BUFFER, (unsigned)sizeof(RKG_ALLOC_PRIV2), (unsigned)Hs.Enabled, EtwBefore,
        (unsigned long)Nt);
    Ok = 0;
    goto Close;
  }

  // 4. Lock2：CPU 视图要覆盖整个分配
  Nt = HistBufLock(hDevice, hAlloc, &L);
  memset(&Mbi, 0, sizeof(Mbi));
  Region = (Nt == 0 && L.pData != NULL && VirtualQuery(L.pData, &Mbi, sizeof(Mbi)) != 0) ? Mbi.RegionSize : 0;
  if (!HistBufStep("lock2", Nt == 0 && L.pData != NULL && Region >= (SIZE_T)KMP_HIST_BYTES,
                   "nt=%s cpu_va=%p region=%zu want=%llu note=Lock2 must give a CPU view of the whole allocation", Ktx(Nt),
                   L.pData, (size_t)Region, (unsigned long long)KMP_HIST_BYTES)) {
    Ok = 0;
    goto Destroy;
  }

  // 5. 写头与 3 个时间戳。CPU 映射是写合并的，同一个映射里立刻读回不一定看得到写入，读完放在重锁之后。
  if (HistBufWrite(L.pData, KMP_HIST_CB_SEQ, KMP_HIST_TS_COUNT, Ts, &Code)) {
    HistBufStep("write", 1, "header 16 bytes (render_cb_seq=0x%X, num_timestamps=%u, private_data_size=0), %u timestamps",
                (unsigned)KMP_HIST_CB_SEQ, (unsigned)KMP_HIST_TS_COUNT, (unsigned)KMP_HIST_TS_COUNT);
  } else {
    HistBufStep("write", 0, "exception=0x%08lX cpu_va=%p note=CPU access to the Lock2 view faulted", (unsigned long)Code,
                L.pData);
    Ok = 0;
  }

  // 6. 解锁、重锁、再读回比对：内容留在分配里
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = hAlloc;
  Nt = D3DKMTUnlock2(&U);
  if (!HistBufStep("unlock2", Nt == 0, "nt=%s", Ktx(Nt))) {
    Ok = 0;
  }
  if (Ok) {
    Nt = HistBufLock(hDevice, hAlloc, &L2);
    if (!HistBufStep("relock2", Nt == 0 && L2.pData != NULL, "nt=%s cpu_va=%p", Ktx(Nt), L2.pData)) {
      Ok = 0;
    } else {
      Rc = HistBufCompare(L2.pData, KMP_HIST_CB_SEQ, KMP_HIST_TS_COUNT, Ts, &Bad, &Code);
      if (Rc == 0) {
        HistBufStep("readback", 1, "header and %u timestamps read back equal after a new Lock2",
                    (unsigned)KMP_HIST_TS_COUNT);
      } else if (Rc == 1) {
        HistBufStep("readback", 0, "first_bad_offset=%u note=the values read back differ after a new Lock2",
                    (unsigned)Bad);
        Ok = 0;
      } else {
        HistBufStep("readback", 0, "exception=0x%08lX note=CPU access to the Lock2 view faulted", (unsigned long)Code);
        Ok = 0;
      }
      memset(&U, 0, sizeof(U));
      U.hDevice = hDevice;
      U.hAllocation = hAlloc;
      Nt = D3DKMTUnlock2(&U);
      if (!HistBufStep("unlock2_again", Nt == 0, "nt=%s", Ktx(Nt))) {
        Ok = 0;
      }
    }
  }

  // 7. 两种期望被拒的组合：内核的 'W' 行写出私有标志与原因，工具只记返回码
  Nt = HistBufCreate(hDevice, RKG_ALLOC_PRIV_F_HISTORY_BUFFER | RKG_ALLOC_PRIV_F_SCANOUT, 0, &hExtra);
  if (!HistBufStep("scanout_rejected", Nt != 0 && hExtra == 0,
                   "priv_flags=0x%04X nt=%s halloc=0x%X want a refusal (a history buffer cannot also ask for scanout)",
                   (unsigned)(RKG_ALLOC_PRIV_F_HISTORY_BUFFER | RKG_ALLOC_PRIV_F_SCANOUT), Ktx(Nt), hExtra)) {
    Ok = 0;
  }
  HistBufDestroy(hDevice, hExtra);
  hExtra = 0;
  Nt = HistBufCreate(hDevice, RKG_ALLOC_PRIV_F_HISTORY_BUFFER, 1, &hExtra);
  if (!HistBufStep("shared_rejected", Nt != 0 && hExtra == 0,
                   "priv_flags=0x%04X shared=1 nt=%s halloc=0x%X want a refusal (a history buffer cannot be built as a "
                   "shared resource)", (unsigned)RKG_ALLOC_PRIV_F_HISTORY_BUFFER, Ktx(Nt), hExtra)) {
    Ok = 0;
  }
  HistBufDestroy(hDevice, hExtra);
  hExtra = 0;

Destroy:
  HistBufDestroy(hDevice, hAlloc);
Close:
  HistBufEtwStop(&Etw, hEtw);
  CloseTarget(hAdapter, hDevice);
  return Ok ? 0 : 1;
}

// ---- 目标到源与目标时序：QueryDisplayConfig（pfn 与 scanline 共用） ------------------------------------------
// 驱动的源与目标不一定同号（复制、单目标 1 时源 0 接目标 1），所以按系统当前的拓扑取：只取活动路径，按适配器
// LUID 与 targetInfo.id 找路径，取 sourceInfo.id 与该路径目标模式的时序。这是系统公开的显示配置接口，不经驱动
// 私有通道。不带 QDC_VIRTUAL_MODE_AWARE，因此 targetInfo.modeInfoIdx 是模式数组的下标（或 ..._IDX_INVALID）。
// 显示配置按会话各自一份：从会话 0（ssh）调用时读到的是会话 0 的配置，调用方把会话号写进输出，供判读。
#define KMP_DC_MAX_TARGETS     16u                    // 一个适配器最多记几个活动目标（SKIP 行列出）

typedef struct
{
  int      Found;                                     // 1 = 本适配器有以该目标为终点的活动路径
  uint32_t Source;                                    // 该路径的 sourceInfo.id
  int      ModeFound;                                 // 1 = 路径带目标模式；0 时下面四项为 0
  uint32_t Active;                                    // 目标模式 activeSize.cy（有效行数）
  uint32_t Total;                                     // 目标模式 totalSize.cy（含消隐的总行数）
  uint32_t RefreshNum;                                // 目标模式 vSyncFreq 的分子
  uint32_t RefreshDen;                                // 目标模式 vSyncFreq 的分母
  uint32_t AllPaths;                                  // 所有适配器的活动路径数
  uint32_t NumPaths;                                  // 本适配器的活动路径数
  uint32_t NumTargets;                                // Targets[] 里记下的个数（不超过 KMP_DC_MAX_TARGETS）
  uint32_t Targets[KMP_DC_MAX_TARGETS];               // 本适配器活动路径的目标号
} KMP_TARGET_PATH;

// 查目标 Target 在适配器 Luid 上的活动路径。返回 Win32 错误码（ERROR_SUCCESS = 查询成功，不论找没找到）。
// 两次调用之间配置变了时 QueryDisplayConfig 回 ERROR_INSUFFICIENT_BUFFER，按新大小重取一次。
static LONG
KmpQueryTargetPath (LUID Luid, uint32_t Target, KMP_TARGET_PATH *Out)
{
  DISPLAYCONFIG_PATH_INFO *Paths = NULL;
  DISPLAYCONFIG_MODE_INFO *Modes = NULL;
  UINT32                   NumPaths = 0, NumModes = 0, I;
  LONG                     Rc = ERROR_SUCCESS;
  int                      Try;

  memset(Out, 0, sizeof(*Out));
  for (Try = 0; Try < 2; Try++) {
    Rc = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &NumPaths, &NumModes);
    if (Rc != ERROR_SUCCESS) {
      return Rc;
    }
    free(Paths);
    free(Modes);
    // 两个数组至少各分配一项：calloc(0) 可能回 NULL，与分配失败分不开
    Paths = (DISPLAYCONFIG_PATH_INFO *)calloc(NumPaths != 0u ? NumPaths : 1u, sizeof(*Paths));
    Modes = (DISPLAYCONFIG_MODE_INFO *)calloc(NumModes != 0u ? NumModes : 1u, sizeof(*Modes));
    if (Paths == NULL || Modes == NULL) {
      free(Paths);
      free(Modes);
      return ERROR_NOT_ENOUGH_MEMORY;
    }
    Rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &NumPaths, Paths, &NumModes, Modes, NULL);
    if (Rc != ERROR_INSUFFICIENT_BUFFER) {
      break;
    }
  }
  if (Rc != ERROR_SUCCESS) {
    free(Paths);
    free(Modes);
    return Rc;
  }
  Out->AllPaths = NumPaths;
  for (I = 0; I < NumPaths; I++) {
    const DISPLAYCONFIG_PATH_TARGET_INFO *T = &Paths[I].targetInfo;
    UINT32                                Mi;

    if (T->adapterId.LowPart != Luid.LowPart || T->adapterId.HighPart != Luid.HighPart) {
      continue;
    }
    if (Out->NumTargets < KMP_DC_MAX_TARGETS) {
      Out->Targets[Out->NumTargets++] = T->id;
    }
    Out->NumPaths++;
    if (T->id != Target || Out->Found) {
      continue;
    }
    Out->Found = 1;
    Out->Source = Paths[I].sourceInfo.id;
    Mi = T->modeInfoIdx;
    if (Mi != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && Mi < NumModes &&
        Modes[Mi].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
      const DISPLAYCONFIG_VIDEO_SIGNAL_INFO *S = &Modes[Mi].targetMode.targetVideoSignalInfo;

      Out->ModeFound = 1;
      Out->Active = S->activeSize.cy;
      Out->Total = S->totalSize.cy;
      Out->RefreshNum = S->vSyncFreq.Numerator;
      Out->RefreshDen = S->vSyncFreq.Denominator;
    }
  }
  free(Paths);
  free(Modes);
  return ERROR_SUCCESS;
}

// 活动目标列表写成 "0,1"；一个也没有时写 "none"。
static void
KmpFormatTargets (const KMP_TARGET_PATH *P, char *Buf, size_t Cap)
{
  size_t   Used = 0;
  uint32_t I;

  if (Cap == 0u) {
    return;
  }
  Buf[0] = '\0';
  if (P->NumTargets == 0u) {
    snprintf(Buf, Cap, "none");
    return;
  }
  for (I = 0; I < P->NumTargets && Used < Cap; I++) {
    const int N = snprintf(Buf + Used, Cap - Used, I == 0u ? "%u" : ",%u", P->Targets[I]);

    if (N < 0) {
      break;
    }
    Used += (size_t)N;
  }
}

// QueryDisplayConfig 的返回码写成名字与常见原因（winerror.h；原因取自显示配置接口的返回值说明）。
static const char *
KmpDisplayConfigRcText (LONG Rc)
{
  switch (Rc) {
  case ERROR_ACCESS_DENIED:       return "ERROR_ACCESS_DENIED: the process has no access to the console session";
  case ERROR_NOT_SUPPORTED:       return "ERROR_NOT_SUPPORTED: no WDDM display driver in this session";
  case ERROR_INVALID_PARAMETER:   return "ERROR_INVALID_PARAMETER: the flags or the buffers were rejected";
  case ERROR_INSUFFICIENT_BUFFER: return "ERROR_INSUFFICIENT_BUFFER: the configuration changed twice during the query";
  case ERROR_NOT_ENOUGH_MEMORY:   return "ERROR_NOT_ENOUGH_MEMORY: the path or mode array could not be allocated";
  case ERROR_GEN_FAILURE:         return "ERROR_GEN_FAILURE";
  default:                        return "unlisted Win32 error";
  }
}

// 本进程的会话号；取不到时回 0xFFFFFFFF。
static unsigned long
KmpSessionId (void)
{
  DWORD Sid = 0;

  if (!ProcessIdToSessionId(GetCurrentProcessId(), &Sid)) {
    return 0xFFFFFFFFUL;
  }
  return (unsigned long)Sid;
}

// ---- pfn：周期帧通知的间隔与相对垂直同步的提前量 ------------------------------------------------------------
// 做法：
//   1. 先按 QueryDisplayConfig 查目标所接的源与时序。目标没有活动路径时打 SKIP 行退出 0：系统在调驱动之前就拒绝
//      建栅栏（dxgkrnl 的 CreatePeriodicMonitoredFenceNotificationInternal 先把目标映射到源，映射不到即回
//      STATUS_INVALID_PARAMETER），这一结果不反映驱动。-Source 覆盖查到的源号，只供没有活动路径时排查。
//   2. 建周期监控栅栏（D3DDDI_PERIODIC_MONITORED_FENCE）：设备句柄用来等栅栏，hAdapter、VidPnTargetId 与 Time
//      （100 ns）交给 dxgkrnl，由驱动在 DxgkDdiCreatePeriodicFrameNotification 里换成行标志中断；出参是两个地址。
//   3. 栅栏值由系统写：每次通知，dxgmms2 写入"该源的垂直同步计数 + 0/1/2"（即这次通知所对的帧号），只增不减，
//      与上次相同的值不写。所以栅栏值不从 0 开始，也不是每次通知加 1。探针建好之后读一次当前值作基值，第一次
//      等"基值 + 1"，之后每次等"上次醒来读到的值 + 1"，第 i 次醒来就对应第 i 次通知；每次醒来读一次当前值，
//      相邻两次读数之差大于 1 说明其间有帧没有通知（或等待线程漏了一次）。
//   4. 一个线程按第 3 步等通知，每次拿到通知记 QPC；另一个线程同时 D3DKMTWaitForVerticalBlankEvent2（第 1 步查到
//      的源号作 VidPnSourceId）记 QPC。
//   5. 间隔 = 相邻两次到达的 QPC 差。提前量 = 每个通知之后第一次垂直同步的 QPC 减去该通知的 QPC，因此落在
//      [0, 一个垂直同步周期) 内，与 Time 同量级。
//   6. 判据：建成功、通知数等于帧数、两面平均间隔相差不超过 1%、平均提前量与 Time 相差不超过 500 µs。
//      后两个门槛是本探针的取值，上板实测之后按实测值修正 docs/testing/board/kmt-tools/README.md 的判据。
// 只读：不发 Escape、不开窗口、不画任何画面。栅栏与垂直同步的等待都限时，等不到时写原因并判失败，不无限等。
#define KMP_PFN_MAX_FRAMES     6000u                  // 一次最多等的帧数（2 s 一帧时也够用）
#define KMP_PFN_WAIT_MS        10000u                 // 单次等栅栏的上限
#define KMP_PFN_JOIN_MS        180000u                // 两个等待线程的收尾上限
#define KMP_PFN_TWO_FRAMES     333334ull              // 60 Hz 下两帧的 100 ns 数（Time 超过一帧，期望被拒）
#define KMP_PFN_TIME_MAX       10000000u              // -Time 的上限（1 s）
#define KMP_PFN_INTERVAL_PCT   1u                     // 两面平均间隔允许的相对差（百分比）
#define KMP_PFN_LEAD_US        500.0                  // 平均提前量与 Time 允许的差（微秒）

static unsigned long g_pfnTarget;                     // -Target：视频呈现目标 0..2
static unsigned long long g_pfnTime = 20000ull;       // -Time：垂直同步之前的提前量（100 ns）
static int g_pfnTargetGiven;                          // 给过 -Target（只随 pfn）
static int g_pfnTimeGiven;                            // 给过 -Time（只随 pfn）
static unsigned long g_pfnFrames = 120;               // -Frames：等多少次通知（同时等多少次垂直同步）
static int g_pfnFramesGiven;                          // 给过 -Frames（只随 pfn）
static unsigned long g_pfnSource;                     // -Source：覆盖 QueryDisplayConfig 查到的源号 0..2
static int g_pfnSourceGiven;                          // 给过 -Source（只随 pfn）

// QPC 差换算成微秒。频率只在第一次调用时取，取不到时按 1（只影响输出的小数位）。
static double
PfnUs (LONGLONG Ticks)
{
  static LARGE_INTEGER Freq;

  if (Freq.QuadPart == 0) {
    QueryPerformanceFrequency(&Freq);
    if (Freq.QuadPart == 0) {
      Freq.QuadPart = 1;
    }
  }
  return (double)Ticks * 1000000.0 / (double)Freq.QuadPart;
}

// 一串到达时刻的相邻间隔统计。少于两次到达时 N 为 0，其余字段不填。
typedef struct
{
  int    N;
  double Mean;
  double Min;
  double Max;
} PFN_STATS;

static void
PfnIntervalStats (const LARGE_INTEGER *Ts, uint32_t Count, PFN_STATS *St)
{
  uint32_t I;
  double   Sum = 0.0;

  memset(St, 0, sizeof(*St));
  if (Count < 2u) {
    return;
  }
  for (I = 1; I < Count; I++) {
    const double D = PfnUs(Ts[I].QuadPart - Ts[I - 1u].QuadPart);

    Sum += D;
    if (St->N == 0) {
      St->Min = D;
      St->Max = D;
    } else if (D < St->Min) {
      St->Min = D;
    } else if (D > St->Max) {
      St->Max = D;
    }
    St->N++;
  }
  St->Mean = Sum / (double)St->N;
}

// 两个等待线程共用：任何一路失败时置 Abort，另一路在下一次循环开头退出，不让收尾等满整段。
typedef struct
{
  volatile LONG Abort;
} PFN_CTRL;

// 等栅栏：第一次等"基值 + 1"，之后每次等"上次醒来读到的值 + 1"（栅栏值的语义见本节开头第 3 步）。
// 带事件与超时，等不到时记下第几次与原因。
typedef struct
{
  D3DKMT_HANDLE          hDevice;
  D3DKMT_HANDLE          hSyncObject;
  uint32_t               Frames;
  HANDLE                 Ev;
  PFN_CTRL              *Ctl;
  volatile const UINT64 *Value;   // FenceValueCPUVirtualAddress：系统写，探针只读
  UINT64                 Base;    // 建好之后、开等之前读到的值
  UINT64                 First;   // 第一次醒来读到的值
  UINT64                 Last;    // 最后一次醒来读到的值
  UINT64                 MaxStep; // 相邻两次醒来读数之差的最大值（少于两次醒来时为 0）
  uint32_t               Signals;
  uint32_t               FailAt;  // 第几次等待失败（0 = 没有）
  NTSTATUS               FailNt;
  LARGE_INTEGER         *Ts;
} PFN_FENCE;

static DWORD WINAPI
PfnFenceThread (LPVOID Param)
{
  PFN_FENCE *W = (PFN_FENCE *)Param;
  uint32_t   I;
  UINT64     Want = W->Base + 1u;

  for (I = 1; I <= W->Frames; I++) {
    D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU Wait;
    UINT64                                   Fv = Want;
    UINT64                                   Now;
    DWORD                                    Wr;

    if (InterlockedCompareExchange(&W->Ctl->Abort, 0, 0) != 0) {
      return 0;
    }
    ResetEvent(W->Ev);
    memset(&Wait, 0, sizeof(Wait));
    Wait.hDevice = W->hDevice;
    Wait.ObjectCount = 1;
    Wait.ObjectHandleArray = &W->hSyncObject;
    Wait.FenceValueArray = &Fv;
    Wait.hAsyncEvent = W->Ev;
    W->FailNt = D3DKMTWaitForSynchronizationObjectFromCpu(&Wait);
    if ((ULONG)W->FailNt >= 0x80000000UL) {
      W->FailAt = I;
      InterlockedExchange(&W->Ctl->Abort, 1);
      return 0;
    }
    Wr = WaitForSingleObject(W->Ev, KMP_PFN_WAIT_MS);
    if (Wr != WAIT_OBJECT_0) {
      // STATUS_IO_TIMEOUT：这一次没有等到通知
      W->FailAt = I;
      W->FailNt = (NTSTATUS)0xC00000B5UL;
      InterlockedExchange(&W->Ctl->Abort, 1);
      return 0;
    }
    QueryPerformanceCounter(&W->Ts[W->Signals]);
    Now = *W->Value;
    if (W->Signals == 0u) {
      W->First = Now;
    } else if (Now > W->Last && Now - W->Last > W->MaxStep) {   // 系统只增不减；减小时不计步长
      W->MaxStep = Now - W->Last;
    }
    W->Last = Now;
    W->Signals++;
    // 醒来时读数不小于等待值；两者取大，读数异常时也不会回头等已经过去的值
    Want = (Now > Want ? Now : Want) + 1u;
  }
  return 0;
}

// 等垂直同步：与栅栏线程同时开跑，等同样多次。
typedef struct
{
  D3DKMT_HANDLE   hAdapter;
  D3DKMT_HANDLE   hDevice;
  uint32_t        Source;
  uint32_t        Frames;
  PFN_CTRL       *Ctl;
  uint32_t        Signals;
  uint32_t        FailAt;
  NTSTATUS        FailNt;
  LARGE_INTEGER  *Ts;
} PFN_VBLANK;

static DWORD WINAPI
PfnVblankThread (LPVOID Param)
{
  PFN_VBLANK *V = (PFN_VBLANK *)Param;
  uint32_t    I;

  for (I = 1; I <= V->Frames; I++) {
    D3DKMT_WAITFORVERTICALBLANKEVENT2 Wait;

    if (InterlockedCompareExchange(&V->Ctl->Abort, 0, 0) != 0) {
      return 0;
    }
    memset(&Wait, 0, sizeof(Wait));
    Wait.hAdapter = V->hAdapter;
    Wait.hDevice = V->hDevice;
    Wait.VidPnSourceId = (D3DDDI_VIDEO_PRESENT_SOURCE_ID)V->Source;
    Wait.NumObjects = 0;
    V->FailNt = D3DKMTWaitForVerticalBlankEvent2(&Wait);
    if ((ULONG)V->FailNt >= 0x80000000UL) {
      V->FailAt = I;
      InterlockedExchange(&V->Ctl->Abort, 1);
      return 0;
    }
    QueryPerformanceCounter(&V->Ts[V->Signals]);
    V->Signals++;
  }
  return 0;
}

static int
CmdPfn (void)
{
  LUID                               Luid;
  int                                Ours = 0, Prep, Ret = 0;
  D3DKMT_HANDLE                      hAdapter = 0, hDevice = 0;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 So;
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  NTSTATUS                           Nt;
  uint32_t                           Target = (uint32_t)g_pfnTarget;
  UINT64                             Time = (UINT64)g_pfnTime;
  uint32_t                           Frames = (uint32_t)g_pfnFrames;
  uint32_t                           Source = 0;
  KMP_TARGET_PATH                    Tp;
  LONG                               Rc;
  char                               TList[KMP_DC_MAX_TARGETS * 11u + 8u];
  PFN_CTRL                           Ctl;
  PFN_FENCE                          Fence;
  PFN_VBLANK                         Vb;
  HANDLE                             hFenceThread = NULL, hVblankThread = NULL;
  LARGE_INTEGER                     *FenceTs = NULL, *VbTs = NULL;
  HANDLE                             FenceEv = NULL;
  PFN_STATS                          FenceSt, VbSt;
  double                             LeadMean = 0.0, LeadMin = 0.0, LeadMax = 0.0, LeadSum = 0.0, Expect;
  int                                NLead = 0, Stuck = 0, Created = 0, IntervalOk = 0, LeadOk = 0;

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep == 2) {
    // 没认到我们的适配器：SKIP（枚举行与原因 AcquireTarget 已打）
    Say("SKIP: no rk3588gpu adapter (nothing to test)");
    g_skip++;
    return 2;
  }
  if (Prep != 1) {
    return 1;
  }
  if (!Ours) {
    Say("pfn: FAIL adapter=0x%08lX:0x%08lX note=the adapter resolved is not the RK3588 GPU KMD; a periodic notification "
        "needs its DxgkDdiCreatePeriodicFrameNotification", (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart);
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Say("pfn: open ok adapter=0x%08lX:0x%08lX hdevice=0x%X target=%u time=%llu frames=%u",
      (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart, hDevice, Target, (unsigned long long)Time, Frames);

  // 1. 目标在当前拓扑里接哪个源。查询失败时没有 -Source 就无从等垂直同步，判失败并写原因。
  Rc = KmpQueryTargetPath(Luid, Target, &Tp);
  KmpFormatTargets(&Tp, TList, sizeof(TList));
  if (Rc != ERROR_SUCCESS) {
    // 给了 -Source 时照常测下去，这一行只是记录，不写 FAIL
    Say("pfn: QueryDisplayConfig %s rc=%ld (%s) session=%lu target=%u note=the source of the target is unknown; "
        "-Source <n> runs with a given source", g_pfnSourceGiven ? "failed" : "FAIL", (long)Rc,
        KmpDisplayConfigRcText(Rc), KmpSessionId(), Target);
    if (!g_pfnSourceGiven) {
      g_fail++;
      CloseTarget(hAdapter, hDevice);
      return 1;
    }
  } else {
    Say("pfn: display config session %lu: %u active path(s) on all adapters, %u on this adapter (targets %s)",
        KmpSessionId(), Tp.AllPaths, Tp.NumPaths, TList);
    if (!Tp.Found && !g_pfnSourceGiven) {
      // 系统在调驱动之前就拒绝没有活动路径的目标，这一结果不反映驱动；不建栅栏
      Say("SKIP: target %u has no active path (QueryDisplayConfig: %u active path(s) on this adapter, targets %s)",
          Target, Tp.NumPaths, TList);
      g_skip++;
      CloseTarget(hAdapter, hDevice);
      return 2;
    }
    if (Tp.Found) {
      Source = Tp.Source;
      Say("pfn: target %u source %u active %u total %u refresh %u/%u (QueryDisplayConfig)", Target, Tp.Source,
          Tp.Active, Tp.Total, Tp.RefreshNum, Tp.RefreshDen);
    }
  }
  if (g_pfnSourceGiven) {
    if (Rc != ERROR_SUCCESS) {
      Say("pfn: -Source %lu overrides the source (QueryDisplayConfig failed, rc=%ld)", g_pfnSource, (long)Rc);
    } else if (Tp.Found) {
      Say("pfn: -Source %lu overrides the source (QueryDisplayConfig: source %u)", g_pfnSource, Tp.Source);
    } else {
      Say("pfn: -Source %lu overrides the source (QueryDisplayConfig: target %u has no active path)", g_pfnSource,
          Target);
    }
    Source = (uint32_t)g_pfnSource;
  }

  // 2. 建周期监控栅栏。Time 是垂直同步之前的提前量（100 ns），交给驱动换成行标志中断。
  memset(&So, 0, sizeof(So));
  So.hDevice = hDevice;
  So.Info.Type = D3DDDI_PERIODIC_MONITORED_FENCE;
  So.Info.PeriodicMonitoredFence.hAdapter = hAdapter;
  So.Info.PeriodicMonitoredFence.VidPnTargetId = (D3DDDI_VIDEO_PRESENT_TARGET_ID)Target;
  So.Info.PeriodicMonitoredFence.Time = Time;
  Nt = D3DKMTCreateSynchronizationObject2(&So);
  if ((unsigned long)Nt == 0xC000000DUL && Rc == ERROR_SUCCESS && Tp.Found && !g_pfnSourceGiven) {
    // 复制拓扑：一个源喂几个目标时，系统对其中共用源的目标在调驱动之前就以 STATUS_INVALID_PARAMETER 拒绝
    // （开发板实测：目标 1、0 同接源 0，目标 1 建成，目标 0 回 0xC000000D，驱动的 disp.pfn 计数里目标 0 的
    // created 与 rejected 都是 0）。这一结果不反映驱动，写明原因并按 SKIP 结束；要测这个目标，换成扩展桌面。
    KMP_TARGET_PATH Other;
    uint32_t        J;
    for (J = 0; J < Tp.NumTargets; J++) {
      if (Tp.Targets[J] == Target) {
        continue;
      }
      if (KmpQueryTargetPath(Luid, Tp.Targets[J], &Other) == ERROR_SUCCESS && Other.Found && Other.Source == Source) {
        Say("pfn: target %u shares source %u with target %u (clone): create 0x%08lX, the system refuses a periodic "
            "frame notification on a target that shares its source before the driver is called (the driver's "
            "disp.pfn counts for this target stay at created 0, rejected 0); not measured, use an extended desktop",
            Target, Source, Tp.Targets[J], (unsigned long)Nt);
        Say("SKIP: target %u shares source %u with target %u (clone), periodic frame notification refused by the "
            "system with 0x%08lX", Target, Source, Tp.Targets[J], (unsigned long)Nt);
        g_skip++;
        CloseTarget(hAdapter, hDevice);
        return 2;
      }
    }
  }
  if (Nt != 0) {
    Say("pfn target %u time %llu: create 0x%08lX (the fence was not created, so nothing was measured; a refusal here "
        "means the target has no active path or Time is longer than one frame of the source mode (both refused by the "
        "system before the driver is called), or the driver refused DxgkDdiCreatePeriodicFrameNotification)", Target,
        (unsigned long long)Time, (unsigned long)Nt);
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Created = 1;
  g_pass++;
  Say("pfn: create ok target=%u time=%llu handle=0x%X cpu=%p gpu=0x%llX", Target, (unsigned long long)Time,
      So.hSyncObject, So.Info.PeriodicMonitoredFence.FenceValueCPUVirtualAddress,
      (unsigned long long)So.Info.PeriodicMonitoredFence.FenceValueGPUVirtualAddress);

  // 3. 两个等待线程同时开跑。开跑之前读一次栅栏的当前值作基值；时间戳数组按帧数分配，失败时按原因收尾。
  memset(&Fence, 0, sizeof(Fence));
  memset(&Vb, 0, sizeof(Vb));
  Fence.hDevice = hDevice;
  Fence.hSyncObject = So.hSyncObject;
  Fence.Frames = Frames;
  Fence.Ctl = &Ctl;
  Fence.Value = (volatile const UINT64 *)So.Info.PeriodicMonitoredFence.FenceValueCPUVirtualAddress;
  Fence.Ts = NULL;
  Vb.hAdapter = hAdapter;
  Vb.hDevice = hDevice;
  Vb.Source = Source;                      // 第 1 步查到的源号（或 -Source）
  Vb.Frames = Frames;
  Vb.Ctl = &Ctl;
  Vb.Ts = NULL;
  if (Fence.Value != NULL) {
    Fence.Base = *Fence.Value;
    Say("pfn: fence base %llu", (unsigned long long)Fence.Base);
  }
  FenceTs = (LARGE_INTEGER *)calloc(Frames, sizeof(*FenceTs));
  VbTs = (LARGE_INTEGER *)calloc(Frames, sizeof(*VbTs));
  FenceEv = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (Fence.Value == NULL) {
    Say("pfn: FAIL step=fence_base cpu=NULL handle=0x%X note=the system returned no FenceValueCPUVirtualAddress, so the "
        "fence value cannot be read and no wait target can be set", So.hSyncObject);
    g_fail++;
  } else if (FenceTs == NULL || VbTs == NULL || FenceEv == NULL) {
    Say("pfn: FAIL step=alloc note=cannot allocate the timestamps or the wait event");
    g_fail++;
  } else {
    Ctl.Abort = 0;
    Fence.Ev = FenceEv;
    Fence.Ts = FenceTs;
    Vb.Ts = VbTs;
    hFenceThread = CreateThread(NULL, 0, PfnFenceThread, &Fence, 0, NULL);
    hVblankThread = CreateThread(NULL, 0, PfnVblankThread, &Vb, 0, NULL);
    if (hFenceThread == NULL || hVblankThread == NULL) {
      Say("pfn: FAIL step=thread note=CreateThread failed (gle=%lu)", (unsigned long)GetLastError());
      g_fail++;
    } else {
      if (WaitForSingleObject(hFenceThread, KMP_PFN_JOIN_MS) != WAIT_OBJECT_0) {
        Say("pfn: FAIL step=fence_wait note=the fence thread did not finish within %u ms (signals %u of %u frames); the "
            "adapter and device are left open and the process exits", KMP_PFN_JOIN_MS, Fence.Signals, Frames);
        g_fail++;
        Stuck = 1;
      }
      if (!Stuck && WaitForSingleObject(hVblankThread, KMP_PFN_JOIN_MS) != WAIT_OBJECT_0) {
        Say("pfn: FAIL step=vblank_wait note=the vertical blank thread did not finish within %u ms (signals %u of %u "
            "frames); the adapter and device are left open and the process exits", KMP_PFN_JOIN_MS, Vb.Signals, Frames);
        g_fail++;
        Stuck = 1;
      }
    }
    if (Stuck) {
      // 线程还停在 D3DKMT 调用里；此时拆设备会让它们拿到无效句柄，直接结束进程
      Ret = 1;
      goto out;
    }
  }

  // 4. 统计：两面各自的相邻间隔，以及每个通知之后第一次垂直同步的提前量。
  PfnIntervalStats(FenceTs, Fence.Signals, &FenceSt);
  PfnIntervalStats(VbTs, Vb.Signals, &VbSt);
  if (FenceSt.N > 0) {
    int J = 0, I;

    for (I = 0; I < (int)Fence.Signals; I++) {
      double D;

      while (J < (int)Vb.Signals && VbTs[J].QuadPart < FenceTs[I].QuadPart) {
        J++;
      }
      if (J >= (int)Vb.Signals) {
        break;                             // 后面的通知没有对应的垂直同步
      }
      D = PfnUs(VbTs[J].QuadPart - FenceTs[I].QuadPart);
      LeadSum += D;
      if (NLead == 0) {
        LeadMin = D;
        LeadMax = D;
      } else if (D < LeadMin) {
        LeadMin = D;
      } else if (D > LeadMax) {
        LeadMax = D;
      }
      NLead++;
    }
    if (NLead > 0) {
      LeadMean = LeadSum / (double)NLead;
    }
  }
  Expect = (double)Time / 10.0;

  if (Fence.FailAt != 0) {
    Say("pfn: fence_wait FAIL at=%u nt=0x%08lX frames=%u note=the notification for this fence value was not signalled "
        "within %u ms or the wait call failed", Fence.FailAt, (unsigned long)Fence.FailNt, Frames, KMP_PFN_WAIT_MS);
    g_fail++;
  }
  if (Vb.FailAt != 0) {
    Say("pfn: vblank_wait FAIL at=%u nt=0x%08lX note=D3DKMTWaitForVerticalBlankEvent2 failed for VidPnSourceId %u; the "
        "lead cannot be measured", Vb.FailAt, (unsigned long)Vb.FailNt, Vb.Source);
    g_fail++;
  }

  // 主输出行：通知数、间隔与提前量。建失败时已在上面单独写原因。
  Say("pfn target %u time %llu: create 0x%08lX, signals %u, interval mean %.1f us min %.1f us max %.1f us, lead to "
      "vblank mean %.1f us min %.1f us max %.1f us (expect %.0f us)",
      Target, (unsigned long long)Time, (unsigned long)Nt, Fence.Signals, FenceSt.Mean, FenceSt.Min, FenceSt.Max,
      LeadMean, LeadMin, LeadMax, Expect);
  Say("pfn: vblank source %u signals %u interval mean %.1f us min %.1f us max %.1f us", Vb.Source, Vb.Signals, VbSt.Mean,
      VbSt.Min, VbSt.Max);
  // 栅栏读数只记录：每次通知系统写一次帧号，max step 大于 1 说明相邻两次醒来之间有帧没有通知
  Say("pfn: fence values base %llu first %llu last %llu wakes %u max step %llu", (unsigned long long)Fence.Base,
      (unsigned long long)Fence.First, (unsigned long long)Fence.Last, Fence.Signals,
      (unsigned long long)Fence.MaxStep);

  if (Fence.Signals == Frames) {
    g_pass++;
  } else {
    Say("pfn: signals FAIL got=%u want=%u note=the periodic notification fired a different number of times than frames "
        "were waited for", Fence.Signals, Frames);
    g_fail++;
  }

  // 两面平均间隔：相差不超过 1%。垂直同步没等满时这一项无从比较，判失败并写原因。
  if (FenceSt.N > 0 && VbSt.N > 0) {
    const double Diff = FenceSt.Mean - VbSt.Mean;
    const double Pct = (VbSt.Mean > 0.0) ? (100.0 * (Diff < 0.0 ? -Diff : Diff) / VbSt.Mean) : 100.0;

    IntervalOk = (Pct <= (double)KMP_PFN_INTERVAL_PCT);
    if (!IntervalOk) {
      Say("pfn: interval FAIL fence_mean=%.1f us vblank_mean=%.1f us diff=%.2f%% note=the notification interval and the "
          "vertical blank interval differ by more than %u%%", FenceSt.Mean, VbSt.Mean, Pct, KMP_PFN_INTERVAL_PCT);
      g_fail++;
    }
  } else {
    Say("pfn: interval FAIL fence_samples=%d vblank_samples=%d note=one side has fewer than two arrivals, so the two "
        "intervals cannot be compared", FenceSt.N, VbSt.N);
    g_fail++;
  }
  if (IntervalOk) {
    g_pass++;
  }

  // 平均提前量与 Time：相差不超过 500 µs。
  if (NLead > 0) {
    const double Diff = LeadMean - Expect;

    LeadOk = ((Diff < 0.0 ? -Diff : Diff) <= KMP_PFN_LEAD_US);
    if (!LeadOk) {
      Say("pfn: lead FAIL mean=%.1f us expect=%.0f us diff=%.1f us note=the mean lead differs from Time by more than "
          "%.0f us", LeadMean, Expect, Diff, KMP_PFN_LEAD_US);
      g_fail++;
    }
  } else {
    Say("pfn: lead FAIL samples=0 note=no notification could be paired with a later vertical blank");
    g_fail++;
  }
  if (LeadOk) {
    g_pass++;
  }

  // 拆栅栏：创建成功就拆，设备与适配器经 CloseTarget 拆
  memset(&Ds, 0, sizeof(Ds));
  Ds.hSyncObject = So.hSyncObject;
  Nt = D3DKMTDestroySynchronizationObject(&Ds);
  if (Nt != 0) {
    Say("pfn: destroy FAIL nt=0x%08lX handle=0x%X note=the periodic monitored fence could not be destroyed",
        (unsigned long)Nt, So.hSyncObject);
    g_fail++;
  }
  Created = 0;

  // 5. Time 为两帧：期望建失败。dxgkrnl 的 CreatePeriodicMonitoredFenceNotificationInternal 拿 Time 与源模式的
  //    一帧时长比，超过即回 STATUS_INVALID_PARAMETER，不调驱动。只记录不判。
  memset(&So, 0, sizeof(So));
  So.hDevice = hDevice;
  So.Info.Type = D3DDDI_PERIODIC_MONITORED_FENCE;
  So.Info.PeriodicMonitoredFence.hAdapter = hAdapter;
  So.Info.PeriodicMonitoredFence.VidPnTargetId = (D3DDDI_VIDEO_PRESENT_TARGET_ID)Target;
  So.Info.PeriodicMonitoredFence.Time = KMP_PFN_TWO_FRAMES;
  Nt = D3DKMTCreateSynchronizationObject2(&So);
  Say("pfn target %u time %llu: create 0x%08lX (%s; recorded only, a Time longer than one frame of the source mode is "
      "expected to be refused by the system before the driver is called)", Target, (unsigned long long)KMP_PFN_TWO_FRAMES, (unsigned long)Nt,
      Nt == 0 ? "created" : "refused");
  if (Nt == 0) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = So.hSyncObject;
    D3DKMTDestroySynchronizationObject(&Ds);
  }

out:
  if (Created) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = So.hSyncObject;
    D3DKMTDestroySynchronizationObject(&Ds);
  }
  if (hFenceThread != NULL) {
    CloseHandle(hFenceThread);
  }
  if (hVblankThread != NULL) {
    CloseHandle(hVblankThread);
  }
  if (FenceEv != NULL) {
    CloseHandle(FenceEv);
  }
  free(FenceTs);
  free(VbTs);
  if (!Stuck) {
    CloseTarget(hAdapter, hDevice);
  }
  return Ret;
}

// ---- scanline：D3DKMTGetScanLine 的连续取样 ----------------------------------------------------------------
// 做法：
//   1. 按 QueryDisplayConfig 取每个要测的目标所接的源、有效行数 H、总行数 T 与刷新率（与 pfn 共用 KmpQueryTargetPath）。
//      不给 -Target 时测本适配器的每条活动路径；给了只测该目标，没有活动路径时打 SKIP 行。
//   2. 每个目标按源号连续调 D3DKMTGetScanLine，两次之间按 QPC 自旋约 250 µs。不用 Sleep：Sleep 的粒度（约 1 ms 以上）
//      大于一个消隐期（1080p60 约 667 µs），会整段跳过消隐。
//      复制拓扑时几个目标接在同一个源上，而这个接口只带源号：一个源只取样一次，读数属于哪个目标按消隐时的行号判定
//      （见 SlRunTarget），TEST 行写判定出的目标号；同一个源的其余目标各打一行说明，不取样、不计通过或失败。
//   3. 只用系统公开的出参（ScanLine、InVerticalBlank）与显示配置给出的时序判定：
//      calls     全部返回 0；有失败时其余各项不判。
//      range     ScanLine 都小于 H。
//      vblank    至少一次 InVerticalBlank 为真，且为真时 ScanLine 都等于 H - 1。"消隐时报最后一个有效行"是本驱动的
//                约定（docs/display/scanout/scanline/testing.md），不是系统的规定。
//      monotonic 相邻两次非消隐取样之间行号减小，只允许发生在其间有消隐取样、或两次相隔不短于一个消隐期时
//                （消隐期 = (T - H) / T × 帧长，帧长由 vSyncFreq 算）：此时扫描已经越过一次帧尾。相隔取两次读行号
//                可能的最长间隔：前一次调用之前到后一次调用返回。线程在调用里（读完行号、还没返回）被抢占几毫秒时，
//                只看两次返回之间的时长会把越过了帧尾的一对判成倒退（12000 次取样里碰得上）。
//      wraps     行号回绕（相邻两次取样后一次的行号更小）至少一次，证明行号在走。
//      平均行速与按 T × 刷新率算出的期望值之比只记录：门槛没有出处。
// 只读：不发 Escape、不开窗口、不画任何画面。驱动每口每 2 秒最多写一行 disp.flip: scanline 日志（时间限频，
// driver\dispout_flip.c 的 RKG_DISP_SCAN_LOG_GAP_MS），所以开 KernelLog 的上板步骤取的次数要够长：缺省 400 次约 0.1 秒
// 比间隔短，DSP-SCAN-SLINE 的切片取 12000 次（约 3 秒），本步窗口里才必有一行。
#define KMP_SL_SAMPLES_DEF     400u                   // -Samples 的缺省（60 Hz 下约 6 帧）
#define KMP_SL_SAMPLES_MAX     20000u                 // -Samples 的上限
#define KMP_SL_SPIN_US         250.0                  // 两次取样之间自旋的时长

static unsigned long g_slSamples = KMP_SL_SAMPLES_DEF; // -Samples：每个目标取样多少次

typedef struct
{
  LONGLONG Qpc0;                                      // 调用之前的 QPC
  LONGLONG Qpc;                                       // 调用返回后的 QPC
  NTSTATUS Nt;
  UINT     Line;
  BOOLEAN  Blank;
} SL_SAMPLE;

// D3DKMTGetScanLine 常见的拒绝码写成名字与本驱动的含义（driver/dispout_flip.c 的 RkgDispGetScanLine）。
static const char *
SlNtText (NTSTATUS Nt)
{
  switch ((unsigned long)Nt) {
  case 0xC00000A3UL: return "STATUS_DEVICE_NOT_READY: the driver has no scan position for this target yet (port not lit or "
                            "taken over, no vertical sync seen, or no committed mode; see the disp.flip: scanline not "
                            "available line)";
  case 0xC0000002UL: return "STATUS_NOT_IMPLEMENTED: the driver display path is off (GpuDisplay = 0)";
  case 0xC000000DUL: return "STATUS_INVALID_PARAMETER: the system or the driver refused the source or target";
  case 0xC00000BBUL: return "STATUS_NOT_SUPPORTED: the system does not route this query to the driver";
  default:           return "unlisted NTSTATUS";
  }
}

// 接在同一个源上的一个活动目标与它的时序。Timed = 0 表示没有目标模式（只在 -Source 排查时出现）。
typedef struct
{
  uint32_t Target;
  uint32_t Source;
  int      Timed;
  uint32_t H;                                         // 有效行数
  uint32_t T;                                         // 总行数
  uint32_t RefNum;
  uint32_t RefDen;
} SL_CAND;

// 由一条路径填一个候选。时序可用：有目标模式、总行数大于有效行数、刷新率分子分母都不为 0。
static void
SlFillCand (SL_CAND *C, uint32_t Target, const KMP_TARGET_PATH *Tp)
{
  memset(C, 0, sizeof(*C));
  C->Target = Target;
  C->Source = Tp->Source;
  C->Timed = Tp->Found && Tp->ModeFound && Tp->Active > 0u && Tp->Total > Tp->Active && Tp->RefreshNum != 0u &&
             Tp->RefreshDen != 0u;
  C->H = Tp->Active;
  C->T = Tp->Total;
  C->RefNum = Tp->RefreshNum;
  C->RefDen = Tp->RefreshDen;
}

// 一个源的取样与判定。Cand[0] 是要测的目标，其后是接在同一个源上的其它活动目标（复制拓扑时才有）。
// D3DKMT_GETSCANLINE 只带源号，不带目标号：复制时一个源接多个目标，系统把查询转给其中一个目标，读数属于
// 哪一个目标由系统决定。所以候选多于一个时先按读数判定目标，再按那个目标的时序判：取第一次消隐取样的行号，
// 它等于哪个候选的有效行数减一，读数就属于哪个候选（"消隐时报最后一个有效行"是本驱动的约定）。没有消隐取样、
// 或与哪个候选都不符时按 Cand[0] 判。候选的有效行数相同时分不出，取排在前面的一个。
// Timed = 0 时 range、vblank、monotonic 与行速不判。
static void
SlRunTarget (D3DKMT_HANDLE hAdapter, uint32_t Source, const SL_CAND *Cand, uint32_t NCand)
{
  SL_SAMPLE    *S;
  uint32_t      Target = Cand[0].Target, H = Cand[0].H, T = Cand[0].T, RefNum = Cand[0].RefNum;
  uint32_t      RefDen = Cand[0].RefDen, Pick = 0, K;
  int           Timed = Cand[0].Timed, Matched = 0;
  uint32_t      N = (uint32_t)g_slSamples, Got = 0, I, FailAt = 0, NBlank = 0, Wraps = 0, Bad = 0;
  NTSTATUS      FailNt = 0;
  LARGE_INTEGER Freq, Now, Until;
  LONGLONG      Spin;
  UINT          Min = 0xFFFFFFFFu, Max = 0;
  double        FrameUs = 0.0, BlankUs = 0.0, LineSum = 0.0, UsSum = 0.0;
  int           BadSeen = 0, BlankBadSeen = 0, PrevIdx = -1, BlankBetween = 0;
  uint32_t      BadA = 0, BadB = 0, BlankBadAt = 0;
  UINT          BlankBadLine = 0;
  double        BadUs = 0.0, BadMaxUs = 0.0;

  S = (SL_SAMPLE *)calloc(N, sizeof(*S));
  if (S == NULL) {
    Say("TEST scanline.t%u.calls FAIL note=cannot allocate %u samples", Target, N);
    g_fail++;
    return;
  }
  QueryPerformanceFrequency(&Freq);
  Spin = (LONGLONG)((double)Freq.QuadPart * KMP_SL_SPIN_US / 1000000.0);

  // 取样：第一次失败即停，失败码与序号写进 calls 一项
  for (I = 0; I < N; I++) {
    D3DKMT_GETSCANLINE Gs;

    memset(&Gs, 0, sizeof(Gs));
    Gs.hAdapter = hAdapter;
    Gs.VidPnSourceId = (D3DDDI_VIDEO_PRESENT_SOURCE_ID)Source;
    QueryPerformanceCounter(&Now);
    S[I].Qpc0 = Now.QuadPart;
    S[I].Nt = D3DKMTGetScanLine(&Gs);
    QueryPerformanceCounter(&Now);
    S[I].Qpc = Now.QuadPart;
    S[I].Line = Gs.ScanLine;
    S[I].Blank = Gs.InVerticalBlank;
    Got++;
    if (S[I].Nt != 0) {
      FailAt = I + 1u;
      FailNt = S[I].Nt;
      break;
    }
    Until.QuadPart = Now.QuadPart + Spin;
    do {
      YieldProcessor();
      QueryPerformanceCounter(&Now);
    } while (Now.QuadPart < Until.QuadPart);
  }
  if (NCand > 1u && FailAt == 0u) {
    // 复制：按第一次消隐取样的行号判定读数属于哪个目标
    char   List[KMP_DC_MAX_TARGETS * 11u + 8u];
    size_t Used = 0;
    UINT   BlankLine = 0;
    int    HaveBlank = 0;

    for (I = 0; I < Got && !HaveBlank; I++) {
      if (S[I].Blank) {
        HaveBlank = 1;
        BlankLine = S[I].Line;
      }
    }
    for (K = 0; K < NCand && HaveBlank && !Matched; K++) {
      if (Cand[K].Timed && Cand[K].H - 1u == BlankLine) {
        Matched = 1;
        Pick = K;
      }
    }
    List[0] = '\0';
    for (K = 0; K < NCand && Used < sizeof(List); K++) {
      const int Len = snprintf(List + Used, sizeof(List) - Used, K == 0u ? "%u" : ",%u", Cand[K].Target);

      if (Len < 0) {
        break;
      }
      Used += (size_t)Len;
    }
    if (Matched) {
      Say("scanline: source %u feeds targets %s (clone): D3DKMTGetScanLine names a source and the system picks the "
          "target; the samples are judged as target %u (line %u in vertical blank = its active %u - 1)", Source, List,
          Cand[Pick].Target, BlankLine, Cand[Pick].H);
    } else if (HaveBlank) {
      Say("scanline: source %u feeds targets %s (clone): D3DKMTGetScanLine names a source and the system picks the "
          "target; line %u in vertical blank matches the active height of none of them, judged as target %u", Source,
          List, BlankLine, Cand[0].Target);
    } else {
      Say("scanline: source %u feeds targets %s (clone): D3DKMTGetScanLine names a source and the system picks the "
          "target; no sample in vertical blank to tell which, judged as target %u", Source, List, Cand[0].Target);
    }
    Target = Cand[Pick].Target;
    Timed = Cand[Pick].Timed;
    H = Cand[Pick].H;
    T = Cand[Pick].T;
    RefNum = Cand[Pick].RefNum;
    RefDen = Cand[Pick].RefDen;
  }
  Say("scanline: target %u source %u samples %u span %.1f us (spin %.0f us between calls)", Target, Source, Got,
      Got > 1u ? PfnUs(S[Got - 1u].Qpc - S[0].Qpc) : 0.0, KMP_SL_SPIN_US);

  if (FailAt != 0u) {
    Say("TEST scanline.t%u.calls FAIL first=%u of %u nt=0x%08lX (%s) note=range, vblank, monotonic and wraps are not "
        "judged", Target, FailAt, N, (unsigned long)FailNt, SlNtText(FailNt));
    g_fail++;
    free(S);
    return;
  }
  Say("TEST scanline.t%u.calls PASS calls=%u nt=0x00000000", Target, Got);
  g_pass++;

  if (Timed) {
    FrameUs = 1000000.0 * (double)RefDen / (double)RefNum;
    BlankUs = (double)(T - H) / (double)T * FrameUs;
  }
  for (I = 0; I < Got; I++) {
    if (S[I].Line < Min) {
      Min = S[I].Line;
    }
    if (S[I].Line > Max) {
      Max = S[I].Line;
    }
    if (I > 0u && S[I].Line < S[I - 1u].Line) {
      Wraps++;
    }
    if (S[I].Blank) {
      NBlank++;
      if (Timed && S[I].Line != H - 1u && !BlankBadSeen) {
        BlankBadSeen = 1;
        BlankBadAt = I + 1u;
        BlankBadLine = S[I].Line;
      }
      BlankBetween = 1;
      continue;
    }
    // 非消隐取样：与上一次非消隐取样比
    if (PrevIdx >= 0) {
      const SL_SAMPLE *P = &S[PrevIdx];
      const double     Us = PfnUs(S[I].Qpc - P->Qpc);
      const double     MaxUs = PfnUs(S[I].Qpc - P->Qpc0); // 两次读行号可能的最长间隔

      if (S[I].Line < P->Line) {
        if (Timed && !BlankBetween && MaxUs < BlankUs) {
          Bad++;
          if (!BadSeen) {
            BadSeen = 1;
            BadA = P->Line;
            BadB = S[I].Line;
            BadUs = Us;
            BadMaxUs = MaxUs;
          }
        }
      } else if (!BlankBetween) {
        // 同一帧有效区里的一段：累计行数与时长，算平均行速
        LineSum += (double)(S[I].Line - P->Line);
        UsSum += Us;
      }
    }
    PrevIdx = (int)I;
    BlankBetween = 0;
  }

  if (!Timed) {
    Say("TEST scanline.t%u.range NOTJUDGED min=%u max=%u note=no target mode from QueryDisplayConfig", Target, Min, Max);
    Say("TEST scanline.t%u.vblank NOTJUDGED in_vblank=%u note=no target mode from QueryDisplayConfig", Target, NBlank);
    Say("TEST scanline.t%u.monotonic NOTJUDGED note=no target mode from QueryDisplayConfig", Target);
  } else {
    if (Max < H) {
      Say("TEST scanline.t%u.range PASS min=%u max=%u active=%u", Target, Min, Max, H);
      g_pass++;
    } else {
      Say("TEST scanline.t%u.range FAIL min=%u max=%u active=%u note=a ScanLine is not below the active height", Target,
          Min, Max, H);
      g_fail++;
    }
    if (NBlank == 0u) {
      Say("TEST scanline.t%u.vblank FAIL in_vblank=0 of %u note=no sample reported InVerticalBlank", Target, Got);
      g_fail++;
    } else if (BlankBadSeen) {
      Say("TEST scanline.t%u.vblank FAIL in_vblank=%u first_bad=%u line=%u want=%u note=in vertical blank this driver "
          "reports the last active line (driver convention)", Target, NBlank, BlankBadAt, BlankBadLine, H - 1u);
      g_fail++;
    } else {
      Say("TEST scanline.t%u.vblank PASS in_vblank=%u line=%u (the last active line in vertical blank is a driver "
          "convention)", Target, NBlank, H - 1u);
      g_pass++;
    }
    if (Bad == 0u) {
      Say("TEST scanline.t%u.monotonic PASS wraps=%u vblank_period=%.1f us", Target, Wraps, BlankUs);
      g_pass++;
    } else {
      Say("TEST scanline.t%u.monotonic FAIL wraps=%u decreases=%u first=%u->%u apart %.1f us (at most %.1f us between the "
          "two reads) vblank_period=%.1f us note=the line went back between two active samples with no vertical blank "
          "between them", Target, Wraps, Bad, BadA, BadB, BadUs, BadMaxUs, BlankUs);
      g_fail++;
    }
  }
  if (Wraps >= 1u) {
    Say("TEST scanline.t%u.wraps PASS wraps=%u", Target, Wraps);
    g_pass++;
  } else {
    Say("TEST scanline.t%u.wraps FAIL wraps=0 min=%u max=%u note=the line never wrapped, so it is not moving", Target,
        Min, Max);
    g_fail++;
  }
  if (Timed) {
    const double Want = (double)T * (double)RefNum / (double)RefDen / 1000000.0;

    if (UsSum > 0.0) {
      Say("scanline: target %u rate %.5f lines/us expect %.5f (total %u x refresh %u/%u) ratio %.3f (recorded only)",
          Target, LineSum / UsSum, Want, T, RefNum, RefDen, LineSum / UsSum / Want);
    } else {
      Say("scanline: target %u rate n/a expect %.5f (no two active samples in one frame; recorded only)", Target, Want);
    }
  }
  free(S);
}

static int
CmdScanline (void)
{
  LUID            Luid;
  int             Ours = 0, Prep;
  D3DKMT_HANDLE   hAdapter = 0, hDevice = 0;
  KMP_TARGET_PATH All, Tp;
  LONG            Rc;
  char            TList[KMP_DC_MAX_TARGETS * 11u + 8u];
  uint32_t        Targets[KMP_DC_MAX_TARGETS], NTargets = 0, I, J;
  SL_CAND         Act[KMP_DC_MAX_TARGETS], Cand[KMP_DC_MAX_TARGETS], One;
  uint32_t        NAct = 0, NCand, DoneSrc[KMP_DC_MAX_TARGETS], NDone = 0;
  unsigned long   Sid = KmpSessionId();

  Prep = PrepareCounters(0, &Luid, &Ours, &hAdapter, &hDevice);
  if (Prep == 2) {
    Say("SKIP: no rk3588gpu adapter (nothing to test)");
    g_skip++;
    return 2;
  }
  if (Prep != 1) {
    return 1;
  }
  if (!Ours) {
    Say("scanline: FAIL adapter=0x%08lX:0x%08lX note=the adapter resolved is not the RK3588 GPU KMD", (unsigned long)Luid.HighPart,
        (unsigned long)Luid.LowPart);
    g_fail++;
    CloseTarget(hAdapter, hDevice);
    return 1;
  }
  Say("scanline: open ok adapter=0x%08lX:0x%08lX samples=%lu", (unsigned long)Luid.HighPart, (unsigned long)Luid.LowPart,
      g_slSamples);

  // 先取本适配器的活动目标列表（目标号用一个不会出现的值，只要列表）
  Rc = KmpQueryTargetPath(Luid, 0xFFFFFFFFu, &All);
  KmpFormatTargets(&All, TList, sizeof(TList));
  if (Rc != ERROR_SUCCESS) {
    // 给了 -Target 与 -Source 时照常按给的源测（没有时序，只判 calls 与 wraps）；否则判失败
    Say("scanline: QueryDisplayConfig %s rc=%ld (%s) session=%lu note=the source and the timing of the target are "
        "unknown; run in the interactive session (session 1), or give -Target <t> -Source <s>",
        g_pfnSourceGiven ? "failed" : "FAIL", (long)Rc, KmpDisplayConfigRcText(Rc), Sid);
    if (!g_pfnSourceGiven) {
      g_fail++;
      CloseTarget(hAdapter, hDevice);
      return 1;
    }
    Say("scanline: -Source %lu overrides the source (QueryDisplayConfig failed, rc=%ld)", g_pfnSource, (long)Rc);
    memset(&One, 0, sizeof(One));
    One.Target = (uint32_t)g_pfnTarget;
    One.Source = (uint32_t)g_pfnSource;
    SlRunTarget(hAdapter, One.Source, &One, 1u);
    CloseTarget(hAdapter, hDevice);
    return g_fail > 0 ? 1 : 0;
  }
  Say("scanline: display config session %lu: %u active path(s) on all adapters, %u on this adapter (targets %s)", Sid,
      All.AllPaths, All.NumPaths, TList);

  if (g_pfnTargetGiven) {
    Targets[NTargets++] = (uint32_t)g_pfnTarget;
  } else {
    for (I = 0; I < All.NumTargets; I++) {
      Targets[NTargets++] = All.Targets[I];
    }
    if (NTargets == 0u) {
      Say("SKIP: no target has an active path (QueryDisplayConfig: %u active path(s) on this adapter, targets %s, "
          "session %lu)", All.NumPaths, TList, Sid);
      g_skip++;
      CloseTarget(hAdapter, hDevice);
      return 2;
    }
  }

  // 本适配器每个活动目标的源号与时序：用来找出接在同一个源上的目标（复制拓扑）。查不到的目标不进表。
  for (I = 0; I < All.NumTargets; I++) {
    if (KmpQueryTargetPath(Luid, All.Targets[I], &Tp) == ERROR_SUCCESS && Tp.Found) {
      SlFillCand(&Act[NAct++], All.Targets[I], &Tp);
    }
  }

  for (I = 0; I < NTargets; I++) {
    const uint32_t Target = Targets[I];
    uint32_t       Source;
    int            Timed, Seen = 0;

    Rc = KmpQueryTargetPath(Luid, Target, &Tp);
    if (Rc != ERROR_SUCCESS) {
      Say("scanline: QueryDisplayConfig FAIL rc=%ld (%s) session=%lu target=%u", (long)Rc, KmpDisplayConfigRcText(Rc), Sid,
          Target);
      g_fail++;
      continue;
    }
    if (!Tp.Found && !g_pfnSourceGiven) {
      // 系统没有为这个目标建路径：查询不反映驱动，接线恢复后再测
      KmpFormatTargets(&Tp, TList, sizeof(TList));
      Say("SKIP: target %u has no active path (QueryDisplayConfig: %u active path(s) on this adapter, targets %s, "
          "session %lu)", Target, Tp.NumPaths, TList, Sid);
      g_skip++;
      continue;
    }
    if (Tp.Found) {
      Say("scanline: target %u source %u active %u total %u refresh %u/%u (QueryDisplayConfig)", Target, Tp.Source,
          Tp.Active, Tp.Total, Tp.RefreshNum, Tp.RefreshDen);
    }
    Source = Tp.Source;
    if (g_pfnSourceGiven) {
      if (Tp.Found) {
        Say("scanline: -Source %lu overrides the source (QueryDisplayConfig: source %u)", g_pfnSource, Tp.Source);
      } else {
        Say("scanline: -Source %lu overrides the source (QueryDisplayConfig: target %u has no active path)", g_pfnSource,
            Target);
      }
      Source = (uint32_t)g_pfnSource;
    }
    SlFillCand(&Cand[0], Target, &Tp);
    Cand[0].Source = Source;
    Timed = Cand[0].Timed;
    if (Tp.Found && !Timed) {
      Say("scanline: target %u timing not usable (mode %d active %u total %u refresh %u/%u) note=range, vblank and "
          "monotonic are not judged", Target, Tp.ModeFound, Tp.Active, Tp.Total, Tp.RefreshNum, Tp.RefreshDen);
    }
    NCand = 1u;
    if (Tp.Found && !g_pfnSourceGiven) {
      // 一个源只取样一次：复制时再取一遍得到的还是系统选的那个目标的读数，不是这个目标的
      for (J = 0; J < NDone; J++) {
        if (DoneSrc[J] == Source) {
          Seen = 1;
        }
      }
      if (Seen) {
        Say("scanline: target %u shares source %u with a target sampled above (clone): not sampled again, "
            "D3DKMTGetScanLine cannot name the target", Target, Source);
        continue;
      }
      DoneSrc[NDone++] = Source;
      for (J = 0; J < NAct; J++) {
        if (Act[J].Source == Source && Act[J].Target != Target && NCand < KMP_DC_MAX_TARGETS) {
          Cand[NCand++] = Act[J];
        }
      }
    }
    SlRunTarget(hAdapter, Source, Cand, NCand);
  }
  CloseTarget(hAdapter, hDevice);
  return g_fail > 0 ? 1 : 0;
}

static void
Usage (void)
{
  Say("usage: %s <enum|open|loopback <size>...|escctx|irqtest|counters|scanseg|histbuf|alloc|walk|heap|shapetest|balancetest|state|offer|segpower|wddm27caps|wddmcaps|features|dispresume|protsess|escmatrix|clock|ctm|hwcnt|bstor|cpuevent|miracast|pfn|scanline> "
      "[-Log <path>] [-Adapter <luid-hex>] [-All] [-v]", KMP_TOOL);
  Say("       every subcommand ends with RESULT pass=<n> fail=<n> skip=<n> exit=<code> (a usage error prints no RESULT); "
      "pass=0 with skip>=1 means nothing was judged: no adapter of ours, -DryRun, or a subcommand that only records");
  Say("       %s enum|open [-GpuDisplay 0|1]   (force the display expectation: 1 = display=1; sources are INFO only; "
      "default: the RKGPUDISPLAY boot option or Parameters\\GpuDisplay of this machine)", KMP_TOOL);
  Say("       %s shapetest                     (PC only: replay board adapter rows through the enum / qai shape rules)",
      KMP_TOOL);
  Say("       %s balancetest                   (PC only: replay board allocation deltas through the M12 object rules)",
      KMP_TOOL);
  Say("       %s alloc [-Sizes 4096,65536,2097152,33554432] [-Flags nocpu,uncached,exclusive|none] [-Prot ro,noexec,uncached|none]",
      KMP_TOOL);
  Say("             [-Protection write,execute|none] [-Va default|low|high] [-Rounds N] [-Keep ms] [-DryRun] [-Procs N [-Kill k]]");
  Say("             [-Evict] [-Pressure MiB]");
  Say("             (-Protection = MapGpuVirtualAddress.Protection.Write/Execute, default write,execute; \"none\" exits 64)");
  Say("       %s walk -Va <gpu va>[,<gpu va>...]   (0xE02 PT_WALK in this process's GPU address space; admin)", KMP_TOOL);
  Say("       %s scanseg                           (aperture probe: 8 MiB F_SCANOUT_TEST -> MakeResident maps one "
      "aperture segment -> Lock2 pattern -> evict/reload, unmap+1 map+1 -> destroy; ends with pass=0 skip=1 when the aperture is unavailable)",
      KMP_TOOL);
  Say("       %s histbuf                           (KMD-DIAG-PERF: caps RKGPU_CAP_HISTORY_BUFFER -> create a 4 KiB history "
      "buffer (F_HISTORY_BUFFER) -> Lock2 writes the header and 3 timestamps, unlock and a new Lock2 reads them back -> "
      "the same flags with F_SCANOUT and as a shared resource must be refused; one histbuf line per step; SKIP "
      "and exit 0 when the caps lack the bit)", KMP_TOOL);
  Say("       %s heap [-DryRun]                    (0xC0B/0xC0C tiler heap create/destroy + 0xE02 walk + 0xC80/0xE01; "
      "walk part needs admin)", KMP_TOOL);
  Say("       %s state [-DryRun]                    (0xC04 VM_GET_STATE + 0xC0A GROUP_GET_STATE incl. no/forged hContext)",
      KMP_TOOL);
  Say("       %s offer [-OfferPressure <MiB>]       (3 x 32 MiB segment-1 allocations -> offer (one still Lock2-mapped, one "
      "Flags 0, one OfferImmediately) -> pressure in 32 MiB blocks (default %lu, max %lu) -> one ReclaimAllocations2 + paging "
      "fence -> read back; offer/reclaim results are INFO, not pass/fail; 0 = no pressure)", KMP_TOOL, KMP_OFFER_PRESSURE_MB,
      KMP_OFFER_PRESSURE_MAX);
  Say("       %s segpower                      (D3DKMTQueryStatistics(SEGMENT) -> one SEGPOWER line per segment with "
      "the standby/hibernate/partial preserve bits; a legal combination must be 1/1/0, 1/0/1, 1/0/0 or 0/0/0)", KMP_TOOL);
  Say("       %s wddm27caps                    (D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS) -> HwSchSupported, "
      "HwSchEnabled, HwSchEnabledByDefault; read-only, changes no switch)", KMP_TOOL);
  Say("       %s wddmcaps                      (D3DKMTQueryAdapterInfo of KMTQAITYPE_WDDM_2_7 / 2_9 / 3_0 / 3_1_CAPS, "
      "every bit printed; read-only, changes no switch)", KMP_TOOL);
  Say("       %s features                      (D3DKMTIsFeatureEnabled for driver features 0-5 and 31-37 -> version, "
      "enabled, known, drv, cfg per feature; read-only)", KMP_TOOL);
  Say("       %s dispresume                    (escape 0x814 simulates the firmware takeover once: the first port is "
      "written back to the firmware framebuffer and timing, port 1 goes to standby, 1 s hold, then the driver re-takes the "
      "display; the screen switches once, desktop -> boot picture about 1 s -> desktop; needs PowerCycleTest = 1)", KMP_TOOL);
  Say("       %s protsess                     (try to create a protected session on our adapter: monitored "
      "fence (initial value 0) -> D3DKMTCreateProtectedSession; create failure = PASS, success = FAIL, no adapter of ours "
      "= SKIP; on success query the status, destroy the session, then the fence)", KMP_TOOL);
  Say("       %s escmatrix                    (create a device on our adapter, send one valid read-only "
      "request per code - 0x800 0xE00 0xE01 0xE03 0xE04 0xC00 0xC04 0xC40 0xC80, the 0xC0B/0xC0C pair, one code outside "
      "the table, and 0xE00 with DriverKnownEscape; one ESC line per code, the RESULT line "
      "ends with codes=<n>; records only, no pass/fail; exits non-zero when no adapter of ours)", KMP_TOOL);
  Say("       %s clock <mhz>... [-Rounds N] [-Seconds N] [-Unchecked]   (escape 0xE06 switches the GPU clock at runtime "
      "to each target in turn, 198/297/396/594/750 MHz, %u ms apart, no clock gating; one CLOCK PASS|FAIL line per "
      "switch and a final CLOCK INFO summary; -Seconds runs for at least that long, e.g. `clock 198 594 750 -Seconds 600`; "
      "0 clears the tool setting (the KMD drops the tier set by 0xE06 and picks the clock from the load again; one CLOCK INFO "
      "line, no restart needed); "
      "-Unchecked skips the local five-step table check and passes the target to the KMD as is, to exercise the KMD's "
      "rejection branch on the board: the KMD refuses an out-of-table target, logs a 'W' line and kmtprobe reports CLOCK FAIL, "
      "fail=1 in the RESULT line and a non-zero exit; CLOCK INFO then carries unchecked=1)",
      KMP_TOOL, KMP_CLOCK_INTERVAL_MS);
  Say("       %s ctm <target> <preset>          (escape 0xE09 DISP_CTM builds a 3x4 matrix from preset 0 = "
      "identity and both tables off, 1 = channel rotation, 2 = all channels x 0.5, 3 = channel rotation with a 1D "
      "table that keeps R and G and zeroes B (the A15.2 order probe: a solid cyan 0x00FFFF turns red FF 00 00 when "
      "the 1D table acts first and yellow FF FF 00 when the 3D table acts first), installs it through the type 4 target "
      "entry and prints the install result and the 3D LUT control register readback; needs ColorTransform = 1, "
      "admin and Level 2)", KMP_TOOL);
  Say("       %s link [272] [392]               (escape 0xE04 DISP_LINK: with no length it asks for version 2 "
      "(392 B) first; each positional length pins the output capacity - 272 gives the version-1 block only "
      "(Size 272, Version 1, no diagnostics sections), 392 requires version 2 (Size 392, Version 2 plus the three "
      "rkgpu_disp_diag_tgt sections). The block header and the written args_size are checked against the capacity; "
      "a mismatch prints obj=/field=/want=/got= and the run FAILs. One LINK PASS|FAIL line per length, one LINK "
      "target= line per diagnostics section; needs admin and Level 2)", KMP_TOOL);
  Say("       %s hwcnt [-Samples N] [-IntervalMs M]   (escape 0x815: take N Mali hardware counter samples, M ms apart "
      "(default 5 and 1000); per sample one line with the ring indexes and one line per block with the header and the "
      "non-zero counters summed over the returned ring samples; needs admin and Parameters\\HwCounters = 1, otherwise FAIL)",
      KMP_TOOL);
  Say("       %s bstor                            (KMD-MEM-BSTOR: create one 64 KiB shared segment-1 allocation whose "
      "private data carries F_SHARE_KMD and a random label, Lock2 its CPU view, then read and write 16 bytes through "
      "escape 0x816 at offset 0 (bit 0 writes first), check the CPU view sees the write, that offset 65528 is refused with "
      "STATUS_INVALID_PARAMETER, and that an unknown label and the same label after destroy report found=0; one bstor: "
      "line per step; SKIP when the adapter has no SHARE_BACKING_STORE capability; "
      "needs admin and Level 2)", KMP_TOOL);
  Say("       %s cpuevent [-reset]               (KMD-UAPI-CPUEV: create an auto-reset event and a CPU notification sync "
      "object (Type 4 + SignalByKmd, with hDevice), send the known escape CPUEVENTUSAGE (type 2) with Usage[0] = DEBUG | "
      "RESET, fire 0x817 CPUEV_FIRE and wait for the event; then check it was signaled once, that a reserved bit in "
      "Usage[0] is refused, and that a fire after destroying the sync object signals nothing; -reset also sends one 0xCC0 "
      "engine reset (the GPU engine is reset once, the desktop pauses briefly); one cpuevent: line per step; "
      "SKIP when the adapter has no KMD_CPU_EVENT capability; needs admin and Level 2)",
      KMP_TOOL);
  Say("       %s miracast [-All] [-Want <NOT_SUPPORTED|IHV|MS>]   (one MIRACAST line per adapter with the OS Miracast "
      "driver type (QAI 33) and the companion driver name (QAI 29); without -Want it records only, always pass=0 and "
      "exit 0; with -Want the line of this driver's adapter is judged: PASS when it matches, else an ERR line with the "
      "PostComp switch and FAIL; ENV and skip when this driver's adapter is absent)",
      KMP_TOOL);
  Say("       %s pfn [-Target <0|1|2>] [-Time <100ns>] [-Frames <n>] [-Source <0|1|2>]   (DSP-SCAN.T8: create a periodic "
      "monitored fence on video present target T with the lead Time before the vertical sync (defaults target 0, Time "
      "20000 = 2 ms, 120 frames); the source of T comes from QueryDisplayConfig (-Source overrides it, for diagnosis "
      "only); a target without an active path prints SKIP and exits 0; one thread waits for each next notification "
      "(the fence base read after create + 1, then the last value read + 1), another waits for the vertical blank of "
      "that source at the same time; prints "
      "the number of signals, the interval mean/min/max on both sides and the lead to the vertical blank mean/min/max; "
      "judged: create succeeds, signals equal frames, the two mean intervals differ by at most 1%%, the mean lead differs "
      "from Time by at most 500 us; then one more create with Time for two frames (333334) is recorded, not judged; no "
      "window, nothing is drawn)", KMP_TOOL);
  Say("       %s scanline [-Target <0|1|2>] [-Source <0|1|2>] [-Samples <n>]   (DSP-SCAN-SLINE: for every active path "
      "of the adapter (or only target T), take the source, active and total lines and refresh from QueryDisplayConfig, "
      "then call D3DKMTGetScanLine on that source n times (default 400, at most 20000), spinning about 250 us between "
      "calls; judged per target: calls all return 0, ScanLine below the active height, at least one InVerticalBlank "
      "and then ScanLine = active - 1 (a driver convention), no line decrease between two active samples without a "
      "vertical blank between them, at least one wrap; the line rate against total x refresh is recorded only; a target "
      "without an active path prints SKIP; -Source needs -Target and is for diagnosis only; nothing is drawn)",
      KMP_TOOL);
}

// alloc 的整数选项：十进制或 0x 十六进制，落在 [Min, Max] 里；否则用法错
static int
ParseUInt (const char *Name, const char *S, unsigned long Min, unsigned long Max, unsigned long *Out)
{
  char         *End;
  unsigned long V = strtoul(S, &End, 0);

  if (End == S || *End != '\0' || V < Min || V > Max) {
    Say("%s: bad %s \"%s\" (%lu..%lu)", KMP_TOOL, Name, S, Min, Max);
    return 0;
  }
  *Out = V;
  return 1;
}

int
main (int Argc, char **Argv)
{
  const char      *Cmd = NULL;
  const char      *LogPath = NULL;
  unsigned long long Sizes[KMP_MAX_SIZES];
  int              NSizes = 0, I, Ret, InfoEnd = 0, UsageErr = 0, Exit, Pass, Skip;
  unsigned long    V;
  uint64_t         Bits;
  const char      *VaArg = NULL;
  const char      *SamplesArg = NULL;   // -Samples 的原文，子命令定下之后再解析

  setvbuf(stdout, NULL, _IONBF, 0);   //  EmitLine 不经 CRT stdout（每行一次 WriteFile）；留着只是为防库代码写 stdout
  AllocOptDefaults();
  for (I = 1; I < Argc; I++) {
    if (strcmp(Argv[I], "-Log") == 0 && I + 1 < Argc) {
      LogPath = Argv[++I];
    } else if (strcmp(Argv[I], "-Adapter") == 0 && I + 1 < Argc) {
      strncpy(g_adapterArg, Argv[++I], sizeof(g_adapterArg) - 1);
      g_adapterArg[sizeof(g_adapterArg) - 1] = '\0';
    } else if (strcmp(Argv[I], "-v") == 0) {
      g_verbose = 1;
    } else if (strcmp(Argv[I], "-All") == 0) {
      g_enumAll = 1;                          // EnumAdapters3 含 compute-only / display-only（MCDM）
    } else if (strcmp(Argv[I], "-GpuDisplay") == 0 && I + 1 < Argc) {
      if (!ParseUInt("-GpuDisplay", Argv[++I], 0, 1, &V)) {   // 强制 enum/open 的显示预期
        return 2;
      }
      g_gpuDisplayForce = (int)V;
    // ---- alloc 的选项（其它子命令忽略它们） ----
    } else if (strcmp(Argv[I], "-Sizes") == 0 && I + 1 < Argc) {
      if (!ParseSizes(Argv[++I])) {
        Say("%s: bad -Sizes \"%s\" (comma list, each 1..1073741824, at most %u)", KMP_TOOL, Argv[I], (unsigned)KMP_MAX_SIZES);
        return 2;
      }
    } else if (strcmp(Argv[I], "-Flags") == 0 && I + 1 < Argc) {
      if (!ParseTokens(Argv[++I], FlagNames, FlagBits, 3, &Bits)) {
        Say("%s: bad -Flags \"%s\" (nocpu,exclusive,uncached or none)", KMP_TOOL, Argv[I]);
        return 2;
      }
      g_ao.PrivFlags = (uint16_t)Bits;
    } else if (strcmp(Argv[I], "-Prot") == 0 && I + 1 < Argc) {
      if (!ParseTokens(Argv[++I], ProtNames, ProtBits, 3, &Bits)) {
        Say("%s: bad -Prot \"%s\" (ro,noexec,uncached or none)", KMP_TOOL, Argv[I]);
        return 2;
      }
      g_ao.DrvProt = Bits;
    } else if (strcmp(Argv[I], "-Protection") == 0 && I + 1 < Argc) {   // D3DDDI_MAPGPUVIRTUALADDRESS.Protection
      if (!ParseTokens(Argv[++I], XProtNames, XProtBits, 2, &Bits)) {
        Say("%s: bad -Protection \"%s\" (write,execute or none)", KMP_TOOL, Argv[I]);
        return 2;
      }
      g_ao.ProtWrite = (Bits & KMP_XPROT_WRITE) ? 1 : 0;
      g_ao.ProtExec = (Bits & KMP_XPROT_EXECUTE) ? 1 : 0;
    } else if (strcmp(Argv[I], "-Va") == 0 && I + 1 < Argc) {
      VaArg = Argv[++I];                      // alloc = default|low|high；walk = VA 列表（命令解析完再按子命令解释）
    } else if (strcmp(Argv[I], "-Rounds") == 0 && I + 1 < Argc) {
      if (!ParseUInt("-Rounds", Argv[++I], 1, 1000, &V)) {
        return 2;
      }
      g_ao.Rounds = (int)V;
    } else if (strcmp(Argv[I], "-Seconds") == 0 && I + 1 < Argc) {
      if (!ParseUInt("-Seconds", Argv[++I], 1, 3600, &V)) {
        return 2;
      }
      g_clockSeconds = V;
    } else if (strcmp(Argv[I], "-Target") == 0 && I + 1 < Argc) {   // pfn：视频呈现目标 0..2
      if (!ParseUInt("-Target", Argv[++I], 0, 2, &V)) {
        return 2;
      }
      g_pfnTarget = V;
      g_pfnTargetGiven = 1;
    } else if (strcmp(Argv[I], "-Time") == 0 && I + 1 < Argc) {     // pfn：垂直同步之前的提前量，100 ns
      if (!ParseUInt("-Time", Argv[++I], 1, KMP_PFN_TIME_MAX, &V)) {
        return 2;
      }
      g_pfnTime = (unsigned long long)V;
      g_pfnTimeGiven = 1;
    } else if (strcmp(Argv[I], "-Frames") == 0 && I + 1 < Argc) {   // pfn：等多少次通知
      if (!ParseUInt("-Frames", Argv[++I], 1, KMP_PFN_MAX_FRAMES, &V)) {
        return 2;
      }
      g_pfnFrames = V;
      g_pfnFramesGiven = 1;
    } else if (strcmp(Argv[I], "-Source") == 0 && I + 1 < Argc) {   // pfn：覆盖查到的源号（只供排查）
      if (!ParseUInt("-Source", Argv[++I], 0, 2, &V)) {
        return 2;
      }
      g_pfnSource = V;
      g_pfnSourceGiven = 1;
    } else if (strcmp(Argv[I], "-Unchecked") == 0) {
      g_clockUnchecked = 1;                   // clock 带它时跳过本地五档检查，表外频率原样交给驱动
                                              // （只用于在板上检查内核驱动的拒绝分支，见 clock 的位置参数检查）
    } else if (strcmp(Argv[I], "-Keep") == 0 && I + 1 < Argc) {
      if (!ParseUInt("-Keep", Argv[++I], 0, 3600000, &V)) {
        return 2;
      }
      g_ao.KeepMs = (DWORD)V;
      g_ao.KeepGiven = 1;
    } else if (strcmp(Argv[I], "-DryRun") == 0) {
      g_ao.DryRun = 1;
    } else if (strcmp(Argv[I], "-reset") == 0) {                        // cpuevent：多发一次 0xCC0 的 RESET
      g_cpuevReset = 1;
    } else if (strcmp(Argv[I], "-Want") == 0 && I + 1 < Argc) {         // miracast：期望的驱动类型，判本驱动那一行
      g_miraWant = MiracastTypeParse(Argv[++I]);
      if (g_miraWant < 0) {
        Say("%s: bad -Want \"%s\" (NOT_SUPPORTED, IHV or MS)", KMP_TOOL, Argv[I]);
        return 2;
      }
    } else if (strcmp(Argv[I], "-Evict") == 0) {                        // 每轮 Evict 与再驻留之间插 M05 段（页表驱逐）
      g_ao.Evict = 1;
    } else if (strcmp(Argv[I], "-Pressure") == 0 && I + 1 < Argc) {     // Evict 前的内存压力（MiB；0 = 不做）
      if (!ParseUInt("-Pressure", Argv[++I], 0, KMP_PRESSURE_MAX_MB, &V)) {
        return 2;
      }
      g_ao.PressureMb = V;
    } else if (strcmp(Argv[I], "-OfferPressure") == 0 && I + 1 < Argc) { // offer 的段 1 压力（MiB；0 = 不压）
      if (!ParseUInt("-OfferPressure", Argv[++I], 0, KMP_OFFER_PRESSURE_MAX, &V)) {
        return 2;
      }
      g_offerPressureMb = V;
      g_offerPressureGiven = 1;
    } else if (strcmp(Argv[I], "-Procs") == 0 && I + 1 < Argc) {
      if (!ParseUInt("-Procs", Argv[++I], 1, KMP_MAX_PROCS, &V)) {
        return 2;
      }
      g_ao.Procs = (int)V;
    } else if (strcmp(Argv[I], "-Kill") == 0 && I + 1 < Argc) {
      if (!ParseUInt("-Kill", Argv[++I], 0, KMP_MAX_PROCS, &V)) {
        return 2;
      }
      g_ao.Kill = (int)V;
    } else if (strcmp(Argv[I], "-Child") == 0 && I + 1 < Argc) {        // 内部：-Procs 的子进程
      if (!ParseUInt("-Child", Argv[++I], 1, KMP_MAX_PROCS, &V)) {
        return 2;
      }
      g_ao.Child = (int)V;
    } else if (strcmp(Argv[I], "-Ppid") == 0 && I + 1 < Argc) {         // 内部：父进程 pid
      if (!ParseUInt("-Ppid", Argv[++I], 1, 0xFFFFFFFFul, &V)) {
        return 2;
      }
      g_ao.Ppid = V;
    } else if (strcmp(Argv[I], "-InjectFail") == 0 && I + 1 < Argc) {   // 内部测试缝：打一条该 M 的 FAIL
      if (!ParseUInt("-InjectFail", Argv[++I], 0, 19, &V)) {
        return 2;
      }
      g_ao.InjectFail = (int)V;
    } else if (strcmp(Argv[I], "-Samples") == 0 && I + 1 < Argc) {        // hwcnt 与 scanline：取样次数
      // 两个子命令的范围不同：这里只记下原文，子命令定下之后再按各自的范围解析
      SamplesArg = Argv[++I];
    } else if (strcmp(Argv[I], "-IntervalMs") == 0 && I + 1 < Argc) {     // hwcnt：两次取样的间隔
      if (!ParseUInt("-IntervalMs", Argv[++I], 0, KMP_HWC_INTERVAL_MAX, &V)) {
        return 2;
      }
      g_hwcIntervalMs = V;
      g_hwcGiven = 1;
    } else if (strcmp(Argv[I], "-dispresume") == 0) {
      // 板上判据写作 `kmtprobe -dispresume`，与不带横线的子命令同义
      if (Cmd == NULL) {
        Cmd = "dispresume";
      } else {
        Usage();
        return 2;
      }
    } else if (strcmp(Argv[I], "-wddm27caps") == 0) {
      // 板上判据写作 `kmtprobe -wddm27caps`，与不带横线的子命令同义
      if (Cmd == NULL) {
        Cmd = "wddm27caps";
      } else {
        Usage();
        return 2;
      }
    } else if (strcmp(Argv[I], "-wddmcaps") == 0) {
      // 板上判据写作 `kmtprobe -wddmcaps`，与不带横线的子命令同义
      if (Cmd == NULL) {
        Cmd = "wddmcaps";
      } else {
        Usage();
        return 2;
      }
    } else if (strcmp(Argv[I], "-features") == 0) {
      // 板上判据写作 `kmtprobe -features`，与不带横线的子命令同义
      if (Cmd == NULL) {
        Cmd = "features";
      } else {
        Usage();
        return 2;
      }
    } else if (Argv[I][0] == '-') {
      Usage();
      return 2;
    } else if (Cmd == NULL) {
      Cmd = Argv[I];
    } else if (NSizes < KMP_MAX_SIZES) {
      char *End;

      Sizes[NSizes] = strtoull(Argv[I], &End, 0);
      // ctm 与 clock 的位置参数允许 0：ctm 的 0 是"恒等并关表"，clock 的 0 是"清除工具设定"。
      if (*End != '\0' || (Sizes[NSizes] == 0 && strcmp(Cmd, "ctm") != 0 && strcmp(Cmd, "clock") != 0)) {
        Say("%s: bad size \"%s\"", KMP_TOOL, Argv[I]);
        return 2;
      }
      NSizes++;
    } else {
      Usage();
      return 2;
    }
  }
  if (Cmd == NULL) {
    Usage();
    return 2;
  }
  if (strcmp(Cmd, "ctm") == 0) {
    if (NSizes != 2 || Sizes[0] > 1 || Sizes[1] > 3) {
      Say("%s: ctm takes <target 0|1> <preset 0|1|2|3>", KMP_TOOL);
      return 2;
    }
  }
  // link 的出参长度：只认共享头 §16b 的两档块大小（第 1 版 272、第 2 版 392），最多两档（一次跑两种长度）
  if (strcmp(Cmd, "link") == 0) {
    const unsigned long long V1Len = (unsigned long long)KMP_LINK_V1_BYTES;
    const unsigned long long V2Len = (unsigned long long)KMP_LINK_V2_BYTES;

    if (NSizes > 2 || (NSizes >= 1 && Sizes[0] != V1Len && Sizes[0] != V2Len) ||
        (NSizes >= 2 && Sizes[1] != V1Len && Sizes[1] != V2Len)) {
      Say("%s: link takes at most two output lengths, each 272 (version 1 only) or 392 (version 2); no length = "
          "auto (asks 392 first and accepts the version-1 answer of an older package)", KMP_TOOL);
      return 2;
    }
  }
  // -OfferPressure 是 offer 自己的选项，别让别的子命令悄悄忽略它
  if (g_offerPressureGiven && strcmp(Cmd, "offer") != 0) {
    Say("%s: -OfferPressure only goes with offer", KMP_TOOL);
    return 2;
  }
  if (g_hwcGiven && strcmp(Cmd, "hwcnt") != 0) {
    Say("%s: -IntervalMs only goes with hwcnt", KMP_TOOL);
    return 2;
  }
  // -Samples 只随 hwcnt 与 scanline，各按自己的范围（越界时提示写该子命令的范围）
  if (SamplesArg != NULL) {
    if (strcmp(Cmd, "hwcnt") == 0) {
      if (!ParseUInt("-Samples", SamplesArg, 1, KMP_HWC_SAMPLES_MAX, &V)) {
        return 2;
      }
      g_hwcSamples = V;
    } else if (strcmp(Cmd, "scanline") == 0) {
      if (!ParseUInt("-Samples", SamplesArg, 1, KMP_SL_SAMPLES_MAX, &V)) {
        return 2;
      }
      g_slSamples = V;
    } else {
      Say("%s: -Samples only goes with hwcnt and scanline", KMP_TOOL);
      return 2;
    }
  }
  // -reset 是 cpuevent 自己的选项
  if (g_cpuevReset && strcmp(Cmd, "cpuevent") != 0) {
    Say("%s: -reset only goes with cpuevent", KMP_TOOL);
    return 2;
  }
  // -Want 是 miracast 自己的选项
  if (g_miraWant >= 0 && strcmp(Cmd, "miracast") != 0) {
    Say("%s: -Want only goes with miracast", KMP_TOOL);
    return 2;
  }
  // alloc 选项的组合约束
  if (strcmp(Cmd, "alloc") == 0) {
    if (NSizes != 0) {
      Say("%s: alloc takes its sizes as -Sizes a,b,c (no positional sizes)", KMP_TOOL);
      return 2;
    }
    if (g_ao.ProtWrite == 0 && g_ao.ProtExec == 0) {
      // -Protection none（两位全清）退出 64——记号约束：本工具的约定，不是 KMD 拒绝（driver/paging.c 的映射路径
      // 只把 Protection 0x0 译成 READONLY|NOEXEC 只读不可执行页；-Prot ro,noexec 合并后同为 0x0，这里也不拦）。给独立退出码 64，
      // 好让 test-tools / 板上脚本把它与一般用法错（2）分开
      Say("%s: alloc -Protection none leaves the page neither writable nor executable; drop -Protection or pass write/execute",
          KMP_TOOL);
      return 64;
    }
    if ((g_ao.Kill > 0 && g_ao.Procs == 0) || g_ao.Kill > g_ao.Procs) {
      Say("%s: -Kill k needs -Procs N with 1 <= k <= N", KMP_TOOL);
      return 2;
    }
    if (g_ao.Child > 0 && (g_ao.Procs > 0 || g_ao.Ppid == 0)) {
      Say("%s: -Child is internal (set by -Procs together with -Ppid)", KMP_TOOL);
      return 2;
    }
    if (g_ao.InjectFail > 0 && !g_ao.DryRun) {
      Say("%s: -InjectFail is an internal test seam honored only under -DryRun", KMP_TOOL);
      return 2;
    }
    g_childIndex = g_ao.Child;
    if (VaArg != NULL) {
      if (_stricmp(VaArg, "default") == 0) {
        g_ao.Va = KMP_VA_DEFAULT;
      } else if (_stricmp(VaArg, "low") == 0) {
        g_ao.Va = KMP_VA_LOW;
      } else if (_stricmp(VaArg, "high") == 0) {
        g_ao.Va = KMP_VA_HIGH;
      } else {
        Say("%s: bad -Va \"%s\" for alloc (default|low|high)", KMP_TOOL, VaArg);
        return 2;
      }
    }
  }
  // walk 的 -Va = 要走的 GPU VA（逗号分隔，十进制或 0x）
  if (strcmp(Cmd, "walk") == 0 && (VaArg == NULL || !ParseWalkVas(VaArg))) {
    Say("%s: walk needs -Va <gpu va>[,<gpu va>...] (decimal or 0x, at most %u)", KMP_TOOL, (unsigned)KMP_MAX_SIZES);
    return 2;
  }
  // clock 的位置参数 = 逐档的目标 MHz，只认选频表里的五档；-Unchecked 跳过本表（把表外
  // 频率原样交给驱动，用于在板上检查内核驱动的拒绝分支），但仍要求至少一个目标
  if (strcmp(Cmd, "clock") == 0) {
    if (NSizes == 0) {
      Say("%s: clock needs at least one target (198, 297, 396, 594, 750)", KMP_TOOL);
      return 2;
    }
    if (g_clockUnchecked == 0) {
      for (I = 0; I < NSizes; I++) {
        if (Sizes[I] == 0) continue;                 // 0 = 清除工具设定，不是一档频率
        if (KmpClockWant(Sizes[I]) == 0xFFFFFFFFu) {
          Say("%s: bad clock target %llu (198, 297, 396, 594, 750, or 0 to clear)", KMP_TOOL, Sizes[I]);
          return 2;
        }
      }
    }
  }
  // -Seconds 是 clock 自己的选项
  if (g_clockSeconds != 0 && strcmp(Cmd, "clock") != 0) {
    Say("%s: -Seconds only goes with clock", KMP_TOOL);
    return 2;
  }
  // -Unchecked 是 clock 自己的选项
  if (g_clockUnchecked != 0 && strcmp(Cmd, "clock") != 0) {
    Say("%s: -Unchecked only goes with clock", KMP_TOOL);
    return 2;
  }
  // -Time / -Frames 是 pfn 自己的选项；-Target / -Source 随 pfn 与 scanline
  if ((g_pfnTimeGiven || g_pfnFramesGiven) && strcmp(Cmd, "pfn") != 0) {
    Say("%s: -Time and -Frames only go with pfn", KMP_TOOL);
    return 2;
  }
  if ((g_pfnTargetGiven || g_pfnSourceGiven) && strcmp(Cmd, "pfn") != 0 && strcmp(Cmd, "scanline") != 0) {
    Say("%s: -Target and -Source only go with pfn and scanline", KMP_TOOL);
    return 2;
  }
  // scanline 不给 -Target 时测每条活动路径，各自的源号由显示配置给出；一个 -Source 不能覆盖多个目标
  if (g_pfnSourceGiven && !g_pfnTargetGiven && strcmp(Cmd, "scanline") == 0) {
    Say("%s: scanline -Source needs -Target", KMP_TOOL);
    return 2;
  }
  if (LogPath != NULL) {
    // 改用 CreateFile(FILE_APPEND_DATA)——CRT "ab" 的追加是每次写前 seek 到末尾再写（ucrt lowio/write.cpp），
    // 多进程写同一文件不原子、可能互相覆盖行；FILE_APPEND_DATA 让每次 WriteFile 原子地落在当时的文件末尾。
    // 句柄缺省不被子进程继承（SECURITY_ATTRIBUTES  NULL；旧写法用 "abN" 的 N 也是这个目的：CreateProcess(bInheritHandles=TRUE)
    // 只想交出 stdout/stderr）。EmitLine 对它每行一次 WriteFile。
    g_log = CreateFileA(LogPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                        NULL);
    if (g_log == INVALID_HANDLE_VALUE) {
      g_log = NULL;
      fprintf(stderr, "%s: cannot open -Log %s (gle %lu); continuing without log file\n", KMP_TOOL, LogPath, GetLastError());
    } else {
      snprintf(g_logPath, sizeof(g_logPath), "%s", LogPath);
    }
  }

  Say("%s: user-mode probe, shared header rk3588gpu_wddm.h abi %u pid=%lu cmd=%s adapter=%s%s",
      KMP_TOOL, RKGPU_WDDM_ABI_VERSION, (unsigned long)GetCurrentProcessId(), Cmd,
      g_adapterArg[0] != '\0' ? g_adapterArg : "(auto)", g_childIndex > 0 ? " (child of -Procs)" : "");

  if (strcmp(Cmd, "enum") == 0) {
    Ret = CmdEnum();
  } else if (strcmp(Cmd, "open") == 0) {
    Ret = CmdOpen();
  } else if (strcmp(Cmd, "loopback") == 0) {
    if (NSizes == 0) {
      Say("%s: loopback needs at least one size (e.g. `loopback 4096 65536 262144 1048576`)", KMP_TOOL);
      UsageErr = 1;
      Ret = 2;
    } else {
      Ret = CmdLoopback(Sizes, NSizes);
    }
  } else if (strcmp(Cmd, "escctx") == 0) {
    Ret = CmdEscCtx();
  } else if (strcmp(Cmd, "irqtest") == 0) {
    Ret = CmdIrqtest();
  } else if (strcmp(Cmd, "counters") == 0) {
    Ret = CmdCounters();
  } else if (strcmp(Cmd, "scanseg") == 0) {
    Ret = CmdScanSeg();                       // 光圈段（段 1）的 F_SCANOUT_TEST 探针
  } else if (strcmp(Cmd, "histbuf") == 0) {
    Ret = CmdHistBuf();                       // 历史缓冲的分配与 CPU 读写探针
  } else if (strcmp(Cmd, "alloc") == 0) {
    Ret = CmdAlloc();                         // 显存探针
  } else if (strcmp(Cmd, "walk") == 0) {
    Ret = CmdWalk();                          // 0xE02 走表
  } else if (strcmp(Cmd, "heap") == 0) {
    Ret = CmdHeap();                          // 0xC0B/0xC0C tiler heap
  } else if (strcmp(Cmd, "shapetest") == 0) {
    Ret = CmdShapeTest();                     // 形态判据自测（电脑上跑）
  } else if (strcmp(Cmd, "balancetest") == 0) {
    Ret = CmdBalanceTest();                   // 分配对象判据自测（电脑上跑）
  } else if (strcmp(Cmd, "state") == 0) {
    Ret = CmdState();                         // 0xC04/0xC0A VM/group get_state
  } else if (strcmp(Cmd, "offer") == 0) {
    Ret = CmdOffer();                         // 段 1 的让出与收回探针
  } else if (strcmp(Cmd, "segpower") == 0) {
    Ret = CmdSegPower();                      // 段的保留标志（PowerFlags）
  } else if (strcmp(Cmd, "wddm27caps") == 0) {
    Ret = CmdWddm27Caps();                    // D3DKMT_WDDM_2_7_CAPS 的三个硬件调度位
  } else if (strcmp(Cmd, "wddmcaps") == 0) {
    Ret = CmdWddmCaps();                      // 2.7 / 2.9 / 3.0 / 3.1 四代能力结构逐位打印
  } else if (strcmp(Cmd, "features") == 0) {
    Ret = CmdFeatures();                      // D3DKMTIsFeatureEnabled 查 13 个驱动类特性
  } else if (strcmp(Cmd, "dispresume") == 0) {
    Ret = CmdDispResume();                    // Escape 0x814 模拟固件接管显示
  } else if (strcmp(Cmd, "protsess") == 0) {
    Ret = CmdProtSess();                      // 受保护会话试建（预期被拒）
  } else if (strcmp(Cmd, "escmatrix") == 0) {
    Ret = CmdEscMatrix();                     // 逐码只读探针（宿主与来宾各记一份）
  } else if (strcmp(Cmd, "clock") == 0) {
    // 有 -Seconds 时只按时间停（不限轮数），否则按 -Rounds 的轮数停
    Ret = CmdClock(Sizes, NSizes, g_clockSeconds > 0 ? 0 : g_ao.Rounds, (int)g_clockSeconds, g_clockUnchecked);
  } else if (strcmp(Cmd, "ctm") == 0) {
    Ret = CmdCtm((uint32_t)Sizes[0], (uint32_t)Sizes[1]);   // Escape 0xE09 按预设装 3×4 矩阵
  } else if (strcmp(Cmd, "link") == 0) {
    Ret = CmdLink(Sizes, NSizes);             // Escape 0xE04 两种出参长度：块头 Size/Version 与三目标段
  } else if (strcmp(Cmd, "hwcnt") == 0) {
    Ret = CmdHwcnt();                         // Escape 0x815：Mali 硬件性能计数器取样
  } else if (strcmp(Cmd, "bstor") == 0) {
    Ret = CmdBstor();                         // Escape 0x816：共享后备存储的 16 字节读写
  } else if (strcmp(Cmd, "cpuevent") == 0) {
    Ret = CmdCpuevent();                      // 已知 Escape 类型 2 与 0x817：KMD CPU 事件
  } else if (strcmp(Cmd, "miracast") == 0) {
    Ret = CmdMiracast();                      // Miracast 驱动类型与配套驱动名的读数；带 -Want 时判本驱动那一行
  } else if (strcmp(Cmd, "pfn") == 0) {
    Ret = CmdPfn();                           // 周期帧通知的间隔与相对垂直同步的提前量
  } else if (strcmp(Cmd, "scanline") == 0) {
    Ret = CmdScanline();                      // D3DKMTGetScanLine 的连续取样：范围、消隐、单调与回绕
  } else {
    Usage();
    UsageErr = 1;
    Ret = 2;
  }

  if (UsageErr) {
    // 用法错：退出码 2，不打 RESULT 行
    if (g_log != NULL) {
      CloseHandle(g_log);
      g_log = NULL;
    }
    return 2;
  }
  if (Ret == 2 && g_fail == 0) {
    InfoEnd = 1; // 没有 FAIL、只是没认到我们的适配器（或 alloc -DryRun）：INFO 结束，退出码 0
    Ret = 0;
  } else if (Ret == 2) {
    Ret = 1;
  }
  // 退出码先定下来，末行 RESULT 的 exit= 与进程退出码相同
  if (g_childIndex > 0 && g_fail > 0 && g_fail == g_allocRefused) {
    Exit = (int)KMP_CHILD_EXIT_REFUSED;     // -Procs 子进程只因 CreateAllocation2 被拒而 FAIL（父进程记 M09，不记 M12 FAIL）
  } else if (g_childIndex > 0 && g_fail > 0) {
    // 子进程的 FAIL 行属于哪些 M 编进退出码（位 0..20 = M00..M20、位 21 = T4A；含 M20 位），父进程据此把
    // "子进程自己的 FAIL"与 M12 的 kill/reap 分开，并按那些 M 打汇总 FAIL 行（父进程 RESULT / 退出码仍 FAIL）
    Exit = (int)(KMP_CHILD_EXIT_MFAIL | (g_failMask & KMP_CHILD_MASK_BITS));
  } else {
    Exit = g_fail > 0 ? 1 : Ret;
  }
  // 末行按 probe_result.h 的契约写计数，所有子命令同一种写法。子命令没走到判据就以 INFO 结束（没认到我们的适配器、
  // -DryRun 与只打计划、光圈段不可用）时整次运行算跳过：pass 记 0，此前的 PASS 行只是枚举、打开一类准备步骤，
  // 计进去会让"目标没测到"读成通过。一项都没判时（含只记录不判的 escmatrix、不带 -Want 的 miracast 与 walk）skip 至少记 1
  Pass = InfoEnd ? 0 : g_pass;
  Skip = g_skip;
  if (Skip == 0 && (InfoEnd || (Pass == 0 && g_fail == 0))) {
    Skip = 1;
  }
  if (g_childIndex > 0) {
    // 子进程的 RESULT 带 proc=<i>（父进程的 RESULT 最后打，板上脚本取最后一行 RESULT）
    Say(PROBE_RESULT_FMT " proc=%d", (unsigned)Pass, (unsigned)g_fail, (unsigned)Skip, Exit, g_childIndex);
  } else if (strcmp(Cmd, "escmatrix") == 0) {
    // escmatrix 只记录不判：发过几个码写在说明里
    Say(PROBE_RESULT_FMT " codes=%d", (unsigned)Pass, (unsigned)g_fail, (unsigned)Skip, Exit, g_escMatrixCodes);
  } else {
    Say(PROBE_RESULT_FMT, (unsigned)Pass, (unsigned)g_fail, (unsigned)Skip, Exit);
  }
  if (g_log != NULL) {
    CloseHandle(g_log);
    g_log = NULL;
  }
  return Exit;
}
