// kmtsmoke.c：原生提交链冒烟（经 D3DKMT* 直接提交，不经 D3D 运行时）。
// 单可执行，ARM64（上板）+ x64（PC 自测）。一条链走到底：
//   OpenAdapterFromLuid → CreateDevice → Escape 0xC00 DEV_QUERY(GPU_INFO) + 0xE01 快照 → CreatePagingQueue →
//   CreateAllocation2 ×2（CS 流页、数据页；私有数据 RKG_ALLOC_PRIV2）→ MapGpuVirtualAddress ×2（VidMm 缺省 VA，核 < 1 GiB）→
//   MakeResident + 等分页 fence → Lock2 写 CS 流 / 数据页清 0 → CreateContextVirtual（RKG_CTX_PRIV，QueueCount 1）→
//   CreateSynchronizationObject2（monitored fence，NoGPUAccess）→ SubmitCommand（RKG_SUB_PRIV）→ SignalSynchronizationObjectFromGpu(1)
//   → WaitForSynchronizationObjectFromCpu（-Timeout）+ 核 fence 值 == 1 → Lock2 读数据页核对 → 反序拆除（拆到 DestroyDevice 前
//   再取一次 0xE01，打增量）。
// 缺省各模式（不带 -hwqueue 的每一轮，含 -Fault / -Hang / -Contexts / -GroupState）先读 WDDM_2_7_CAPS 定路径：
//   系统对这块适配器打开了硬件调度（HwSchEnabled=1）时，上下文带 HwQueueSupported 建出，每个上下文再建一条硬件队列，
//   提交走 SubmitCommandToHwQueue，等待走该队列的进度栅栏（监视栅栏照建但这条路上不用；-LongMs / -FatalPreempt 的包
//   提交同走这一条 LpSubmit，完成看进度栅栏；-Wbs 的提交链仍自己 signal 它）；HwSchEnabled=0 或能力查询失败时走上面
//   那条软件链，逐位不变。本次走哪条路由 `step=chain_path`
//   一行写明，建上下文与提交的每一行也带 path=。不带 HwQueueSupported 的上下文在系统打开硬件调度时会被系统在调驱动
//   之前拒掉（0xC0000001），所以这条分路是必需的，不是可选优化。
// -Submits N / -Contexts K 压驱动的调度路径（多提交：fence 连续性、退役表；多上下文：多 CSG 槽、乱序完成），
// 各轮的判据见 docs/testing/board/kmt-tools/README.md。
// -Fault / -Hang 两条观察链：把 CS 流换成会触发 GPU 页错误 / 永远等不到的同步
//   等待的版本，对应驱动侧 19a §3-15 写了但一次没跑过的两条路（MMU IRQ → RkgSchedHandleMmuFaults 杀组 → 锁外报
//   DMA_PAGE_FAULTED；VidSch TDR → ResetFromTimeout / RestartFromTimeout）。观察型：等待 NTSTATUS、耗时、fence 当前值、
//   数据页读回、拆除各步 NTSTATUS、重开设备的存活探测全部照打，判定主要靠人工看 KMD 日志；工具只对"明显没按预期
//   出事"判 FAIL（数据页被写坏 = 流没按设计的地址走）。
// -Kill N [-KillDelay ms]：父进程模式，测"进程在 CS 在飞时被 TerminateProcess"
//   的驱动拆除路径。每轮起一个子进程 `-Child <ppid> <轮次>`（透传 -Adapter/-Timeout/-Contexts/-Submits/-DryRun），子进程
//   照常跑全链，只多一件事：第一次 SubmitCommand SUCCESS 后 SetEvent 命名事件 Local\kmtsmoke-submitted-<ppid>-<i>
//   （-DryRun 子进程：计划行之后 SetEvent 并睡眠等被杀，链一步不走）。父进程等事件 → 延迟 KillDelay + (轮次 − 1) ×
//   60 ms（缺省 20 起步：20/80/140/200/260…）→ TerminateProcess(0xDEAD) → 收退出码 → settle（先等 300 ms，再照
//   kmtprobe M12 读 0xE01 到两次相同，上限 2 s）→ 父进程自己跑一条 -Contexts 2 -Submits 4 正常链作"设备还活着"判定。
//   判据：子进程退出码 == 0xDEAD（先自然退 = INFO finished before kill，汇总报没杀到的轮数，不判 FAIL）；每轮正常链
//   PASS；整个运行的 0xE01 增量 create_context == destroy_context、kobj_map == kobj_unmap、alloc created == destroyed ==
//   freed，不平衡 → FAIL 报差值。父子做法照 kmtprobe 的 -Procs/-Kill；-Kill
//   与 -Fault/-Hang/-Child 互斥（用法错退出 2）。
// -KillSharedCounters（只配 -Kill）——0xE01 是设备全局计数。新显示路径上 dwm 在 GPU 上合成，回归中途的超时恢复
//   会让它重建设备与分配，-Kill 窗口里的建毁差值因此被带偏（开发板实测：dwm 在 GPU 上合成时 -Kill 窗口的 create/destroy 差值被带偏）。带此开关
//   时 create_context/kobj/alloc 的建毁差值只记 INFO（打出各差值并写明原因），alloc destroyed == freed 仍判；不带时判据不变。
// -Hang -HoldMs N [-Resubmit]：挂死后**不拆任何东西**先保持 N ms——开发板实测三次
//   `-Hang` 都是 `pre-reset (reason 8): 0 groups lost`（kmtsmoke 在 fence 置 UINT64_MAX 后 ~0.23 s 就 DestroyContext，抢在
//   ResetFromTimeout 前把组收掉，31 §2 新事实②），TDR ②"槽上有挂着的组时 TERMINATE"踩不到。hold 期间每 250 ms 用**另开的
//   监测 adapter/device**（监测设备在整个运行期间保持打开）读一次 0xE01，
//   盯 ddi{preempt, reset_engine, collect_dbg_info, reset_from_timeout, restart_from_timeout, destroy_context}，有变化才打
//   `SMOKE-30 step=hold t_ms=…`。时序：读数据页与 18 判定保持 原时序（fence 刚置位、设备还答得了 Lock2 的时刻——
//   hold 后再读，挂死的 hDevice 可能已 DEVICE_REMOVED，判定会掉成 hang_unconfirmed）；hold 插在 18 判定之后（读不是拆，
//   "不拆任何东西"指 Destroy* 一律推迟到 hold 结束）；hold 结束→（-Resubmit 时）**同一个被判丢失的上下文**上再
//   SubmitCommand 一次正常 CS（MOVE48/SYNC_ADD64，建 CS 页时预写在槽 1，数据目标是 [D+64] 不碰判定用的 [D]）+
//   SignalFromGpu(fence, Target+1)，两个 NTSTATUS 只记不判；Submit 成功则等 fence ≤ 1 s 并读 [D+64] 看流跑没跑；再在
//   同一 hDevice 上 CreateContextVirtual 一次（成功即毁）。然后 alive_probe + 照常拆除。hold / resubmit 全 INFO；hold
//   模式下 alive_probe 的 open/create device/0xE01 必须 SUCCESS 否则 FAIL。互斥（退出 2）：-HoldMs 不带 -Hang、
//   -Resubmit 不带 -HoldMs、与 -Kill/-Fault 同用；-HoldMs 范围 0..60000（缺省 0 或不带 = 不 hold，现状）。
// -Hang -Contexts K（hang_multi）与 -GroupState。-Hang 放开与 -Contexts 的互斥（-Fault 仍
//   单上下文，-Submits 仍互斥，-Hang -Contexts 1 = 照单上下文链走）：上下文 1..K-1 各提交一次正常流（槽 j / 数据
//   [D+64j]）并等 fence、读回判定（SMOKE-14/15/17，判 PASS/FAIL——"无辜上下文在 TDR 前完成"），然后上下文 0 提交挂死流
//   （SMOKE-14/18 同判据）；配 -HoldMs 时 K 个上下文全不拆，ResetFromTimeout 应撞上 K 个在槽上的组（驱动日志 pre-reset
//   (reason 8): K groups lost）。RESULT mode=hang_multi（带 hold = hang_multi_hold）。-GroupState（只配 -Fault/-Hang，否则
//   用法错退出 2）：18 判定之后、hold 之前发 0xC0A（hContext = 上下文句柄；SMOKE-32）：-Fault 判 PASS/FAIL（通道 0
//   且 state&FATAL_FAULT 且 fatal_queues!=0——页错误杀组不 TDR，确定性）；-Hang 只记 INFO（含无辜；DEVICE_REMOVED 也只
//   记——判丢窗口 < 250 ms，31 §2）；再不带 hContext 发一次 → 期望通道 0 + 信封 EINVAL（-Hang 通道非 0 = 设备已丢，记 INFO）。
// 四个开关（用来在板上回答提交路径的几个未知行为；都与 -Timeout 合用、与 -Fault/-Hang/-Kill 互斥，
//   用法错退出 2；-DryRun 下只打计划行）：-Queues K（一次 SubmitCommand 携带 K 条独立流，SMOKE-33，未知数②）、-MapAt [va]
//   （第 3 个 allocation 2 页只映第 2 页到指定 VA 当数据页，SMOKE-34，未知数①前半）、-DualMap（数据页 allocation 再映一个
//   VA，流经第二 VA 写、Lock2 读回同一物理页，SMOKE-35，未知数①后半）、-Wbs（先 WaitFromGpu 后 signal，SMOKE-36，WBS 的
//   VidSch 行为 + SignalFromCpu/FromGpu 两种放行路）。GPU_INFO 后加发一次 0xC00 CSIF_INFO（cs_slot_count = -Queues 的上限）。
// -Children K [-HoldMs N] [-Submits S]——K 个子进程
//   **同时常驻**（-Kill 每轮一个串行；-Contexts K 单进程 1 VM 只压槽不压 AS）。子进程各建 1 设备 1 上下文、提交 S 次
//   正常链（超时记 FAIL 照常拆除——挂起不等于失败），链走完在拆除前报到（Local\kmtsmoke-arrived-<ppid>-<i>）；父进程
//   收齐 K 个"报到或已退"（上限 120 s + timeout + hold）才放行 go（Local\kmtsmoke-holdgo-<ppid>，手动复位）——"都到齐
//   了"的同步点；hold N ms 后按现有顺序拆除，父进程汇总退出码（RESULT pass=… fail=…）+ settle + 平衡（复用现有
//   KillBalance/KillSettle，process/leaf 补判）。互斥（退出 2）：-Kill/-Fault/-Hang/-Child/-Contexts > 1/四开关。
// -BusyMs N / -Duration S——每次提交的 CS 先在共享"放行"fence（monitored
//   fence，GPU 可见）上 SYNC_WAIT64 有界等待，主机 N ms 后 SignalFromCpu 写同一页放行，放行后照常 SYNC_ADD64 与读回校验；-Duration
//   按秒折成轮数，每轮一段 64 B 建页时全预写（fence 值只增，段不能复用），压"活跃组 > 槽、无空闲组可换"给驱动的时间片轮转。
// -VaReuse [-Rounds N]——同设备作业在飞时 DestroyAllocation2(Flags 0) 后，AUTO VA 会不会立刻发给新 MAP（见 VaReuseRun；
//   行 vareuse / vareuse_summary，RESULT PASS/FAIL/INCONCLUSIVE，退出码 0/1/3）。
// -Share 跨进程共享分配冒烟——父进程建 CreateResource|CreateShared|
//   NtSecuritySharing 共享分配（F_UNCACHED、无 F_EXCLUSIVE）、CPU 写源图样、D3DKMTShareObjects 出 NT 句柄；子进程（内部角色
//   -ShareChild，句柄继承）自己建设备/上下文，OpenResourceFromNtHandle → MapGpuVirtualAddress → GPU 流（SYNC_WAIT64 读源图样、
//   SYNC_ADD64 写同一分配另一半）→ 等 fence → 关闭；父进程跨进程读回比对。行 SMOKE-40，RESULT mode=share / share_child。
// -LongMs N 长任务中途抢占测试（N = 长包目标时长 500..60000 ms，板上用 3000：要大于 TdrDelay 2 s、
//   小于驱动的在槽作业超时 5 s）。两个上下文：上下文 0 先交几个与长包同形的校准包折算速率，再交一个约 N ms 的长包——校准与长包
//   都在上下文 1 的短包洪泛之下进行，同一份抢占负载把长包与短包分槽的时间计入速率（见 LongRun 第 1 步）；长包是纯命令流
//   循环（ADD_IMMEDIATE32 / BRANCH，不派着色器、不靠 SYNC_WAIT 等放行），开头 [D] += 1、每外圈 [D+32] += 1（256 圈）、
//   结尾 [D+16] += 1；上下文 1 同时保持 4 个短包在途，每个短包把自己的序号加进数据页的格数组（(序号-1) % 236 格，格内是该格
//   分到的序号累加和 + iter status），并记每个短包从提交到 fence 完成的时间与两端的抢占 DDI 计数，直到长包完成。
//   判定行 SMOKE-41 long_summary：long_done（长包 fence 到达）、exactly_once（[D] == [D+16] == 1 且 [D+32] == 外圈数）、job_timeout
//   （长包被驱动的作业超时杀掉：fence 到了但结束计数没写、在槽约 5 s）、每格累加和完整（short_missing = 0：缺格先在 100 ms 后
//   复读，还在才算缺，写一行 step=short_missing——序号、栅栏值、提交与完成的时刻、提交到完成之间抢占计数是否变化；消失的缺口
//   是读回偏早，不算 GPU 丢写）、短包最大 / 平均延迟、latency_ok（最大延迟 × 4 < 长包实测时长）、device_lost（fence 被 TDR 置
//   最大值或 D3DKMT 回 DEVICE_REMOVED）；全满足才 PASS。另记 long_ms 与 target_ms 的比 ratio 与 ratio_ok（允许 ±15%），超出时之前
//   有一行 step=long_target_miss 写原因（对象 long_packet、字段 long_ms、取值）。
//   末行 RESULT PASS|FAIL mode=longpreempt。与其余模式开关、-Contexts、-Submits、-DryRun 互斥（用法错退出 2）。
// -Hang -Bystanders K——旁观者轮。`-Contexts K` 的 K 个上下文共用一个设备，
//   肇事包让整个设备丢失，测不出旁观者能不能保住；改用 K 个子进程（`-BystanderChild <ppid> <i>`，内部），各建自己的设备与
//   上下文：挂死前各提交一条正常流并等完（报到），父进程随后在自己的设备上跑 -Hang 的挂死链，在 3 s 内部保持窗口里等 TDR
//   收尾（0xE01 轮询看复位走到），再拆除、放行（手动复位事件）；各在同一设备、同一上下文上再提交一条正常流并等 fence。每个
//   旁观者一行 SMOKE-42（alive=1|0 与原因），汇总一行
//   SMOKE-43 `bystanders_alive=n/K`，RESULT 行同带该字段。工具不替回归选判据：开关 `EngineReset` 关时全体 DEVICE_REMOVED 是
//   预期。退出码：0 = 全部旁观者活过恢复；1 = 有旁观者丢设备（开关关时即预期，或工具自身有 FAIL）；2 = 用法错。-DryRun 只打
//   计划行，不起子进程。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 驱动接口：只用共享契约头 driver/rk3588gpu_wddm.h 的现行定义（§1 信封、§2 码表、§6 0xE01、§8～§11、§13）与
// driver/rk3588gpu_uapi.h 的 struct rkgpu_panthor_dev_query / rkgpu_panthor_gpu_info（共享头不带它们；kmtprobe.c 同样包含）。
// D3DKMT 样板（结构填法、EnumAdapters3 运行时取址、Escape 信封、Lock2 的 SEH 包裹、分页 fence 的事件等待、一行一次 WriteFile）
// 抄自 tools/kmtprobe.c（只读引用，不改它）；D3DKMT* 经 gdi32.lib 链接（SDK 26100 的 gdi32.lib 没有 EnumAdapters3，运行时取地址）。
//
// 用法：kmtsmoke.exe [-DryRun] [-Adapter <luid-hex>] [-Timeout <ms>] [-Submits <n>] [-Contexts <k>] [-Fault | -Hang
//       [-Contexts <k>] [-HoldMs <ms> [-Resubmit]] [-GroupState]] [-Kill <n> [-KillDelay <ms> [-KillSharedCounters]]]（-Child 内部用；-Hang
//       可带 -Contexts K=2..16（hang_multi），-GroupState 只配 -Fault/-Hang；[-Queues <k>] [-MapAt [<va>]] [-DualMap] [-Wbs]
//       ——四开关走正常链、与 -Fault/-Hang/-Kill 互斥（用法错退出 2），判据行 SMOKE-33..36，详见 Usage）
//       [-Children <k> [-HoldMs <ms>]]（K 个子进程同时常驻，SMOKE-37/38；-ChildHold 内部用，详见 Usage ）
//       [-LongMs <ms>]（长任务中途抢占：上下文 0 一个长包、上下文 1 持续短包，SMOKE-41，详见上文 -LongMs 段与 Usage）
//       [-Hang -Bystanders <k>]（旁观者轮：k 个独立设备/上下文的子进程，SMOKE-42/43，详见上文 -Bystanders 段与 Usage）
//       [-FatalPreempt]（自调用 CALL 流触发 CS_FATAL，同时另一个设备上的上下文用阻塞长任务让 VidSch 发抢占请求，SMOKE-44）
//       [-UpdateVa]（预留 GPU VA、六项页表更新与渲染次序，每项一行 TEST updva_*，详见 Usage 与 tile-gpuva/testing.md）
//       [-TestContext]（建一个 Flags.TestContext = 1 的上下文；期望按驱动版本分两种：WDDM 3.2 起期望被拒，低于 3.2
//       期望按普通上下文建成并能销毁；之后再建一个普通上下文核设备仍可用，行 TESTCTX 与 TEST testctx_*，
//       详见 Usage 与 kmd/lifecycle/ddi-upgrade/testing.md）
//   -DryRun           走到 CreateContextVirtual（含）为止，不建 fence、不提交，然后拆除（板上先跑它，验路 A 的 CreateContext）。
//   -Adapter <luid>    64 位十六进制（可带 0x）或 "<high>:<low>"；缺省自动找本驱动（EnumAdapters3 含 compute-only，失败退回
//                      EnumAdapters2；判法照 kmtprobe enum：QAI(UMDRIVERPRIVATE) 应答 magic 'QKGR'，退回描述含 RK3588/Mali）。
//                      自动选择跳过 ADAPTERTYPE render=0（display-only，如 rk3588disp）与 soft=1 的适配器，qai-magic 优先
//                      （开发板实测，同 kmtprobe）。找不到 → 列出全部适配器、`SMOKE-00 INFO … adapter=none`、`RESULT INFO`，退出码 0。
//                      指向别人的适配器：只走到 CreateAllocation2（预期被拒，记 INFO），不发私有 Escape、绝不提交，`RESULT INFO`。
//   -Timeout <ms>      等 monitored fence 的上限（缺省 5000，1..600000；-Fault/-Hang 模式下缺省 10000）。分页 fence 固定 10 s（kmtprobe KMP_FENCE_TIMEOUT_MS 同值）。
//   -Submits <n>       同一（组）上下文连续提交次数（1..64，缺省 1）。每次都是那条 24 B（SYNC_ADD64 累加，n 次后 [D] == n）；
//                      第 i 次提交后 SignalSynchronizationObjectFromGpu(fence, i)，全部提交完 CPU 等 fence == n。每次 SubmitCommand
//                      的返回值记 INFO，任一非 SUCCESS 记 FAIL 并停止继续提交（已提交的仍等待）。
//   -Contexts <k>      上下文数（1..16，缺省 1），各自 RKG_CTX_PRIV（QueueCount 1），共用 CS 页与数据页：上下文 j 的流在 CS 页
//                      偏移 64·j（64 B 对齐——KMD 要求 stream_addr 64 B（缓存行）对齐，submit.c 的流地址对齐要求，校验结果不回 UMD，
//                      24 B 内容同但 r0 ← D+64·j；数据页每上下文
//                      独占 64 B（[D+64j] 计数、[D+64j+8] iter status）；每上下文一个 monitored fence。轮流提交：第 i 轮依次
//                      上下文 0..k−1 各提交一次（每上下文共 n 次），最后各等自己的 fence == n。第 j ≥ 1 个 CreateContextVirtual
//                      被拒（CSG 槽/AS/簿记用尽）：记 INFO、缩到已建好的 j 个继续，RESULT 记 INFO 不判 FAIL。
//   两者可组合（k 个上下文各 n 次）。
//   -Fault             观察链：CS 流往没映射的 VA 写（BAD = 数据页 VA + 1 MiB，同一张 2 MiB 叶表内；打出来）→ MMU 页错误
//                      → 杀组 → DMA_PAGE_FAULTED。单上下文单提交，与 -Hang/-Submits/-Contexts 互斥（用法错退出 2），此模式
//                      -Timeout 缺省 10000。SMOKE-18 判定：[D]==0 且（等待调用非 SUCCESS 或 fence==UINT64_MAX）→ PASS
//                      fault_observed；等待正常返回且 [D]!=0 → FAIL（没出页错误，写到数据页去了：流/编码错）；超时且 fence
//                      未变 → INFO fault_not_reported（驱动没报上去）；等待正常返回且 [D]==0 → INFO fault_unconfirmed（页错误
//                      发生了但 KMD 把带错作业照常报完 vs BAD 其实有映射，用户态分不出来，看 KMD 日志）。打开硬件调度时
//                      驱动按设计把进度栅栏写成作业的值（不是 UINT64_MAX），SMOKE-18 只看到一次正常完成；这一路的判定
//                      改看肇事组自己：0xC0A 读到 state&FATAL_FAULT 且 fatal_queues != 0 → PASS fault_observed，否则记
//                      INFO fault_unconfirmed。
//   -Hang              观察链：CS 流是永远等不到的 SYNC_WAIT64（[D] >= 0x1000，D 提交前清 0 且无人再写）→ 预期 2～5 s 内
//                      VidSch TDR。缺省超时同 -Fault；互斥同 -Fault 唯独 -Contexts 例外（K=2..16 → hang_multi，无
//                      辜 1..K-1 先各跑一条正常流并判 PASS/FAIL，上下文 0 最后挂死；K=1 = 照单上下文链走）。
//                      SMOKE-18 判定：等待调用非 SUCCESS 或 fence==UINT64_MAX → PASS
//                      hang_observed（打 submit_to_wait_ms = 实测 TDR 时延）；等待正常返回但耗时 >= 1 s → PASS hang_observed
//                      （TDR 后 KMD 的 RestartFromTimeout 补报会把 fence 推到已提交值——看 'tdr:' 日志确认）；等待正常返回且
//                      < 1 s → FAIL（SYNC_WAIT64 没挂住：编码被固件拒 / CS fatal 杀组）；超时 → INFO tdr_not_seen。
//                      等待在超时之前返回、耗时 >= 1 s，但 0xE01 的复位计数（reset_engine / reset_from_timeout /
//                      restart_from_timeout / collect_dbg_info）都没增加 → 驱动按自己的 5 s 作业超时杀了组，没有 TDR。
//                      驱动按原因上报杀组之后，系统把这个设备置错（fence 饱和或执行状态不是 ACTIVE）→ PASS
//                      job_timeout_observed device_removed=1；设备没被置错 → FAIL job_timeout_unreported。这一判定排在
//                      "fence==UINT64_MAX → hang_observed" 之前；同一进程的其他设备不受影响（SMOKE-19 存活探测）。
//                      -HoldMs N（0..60000，缺省 0 = 不 hold）等待返回、读回与 18 判定之后、拆除之前
//                      保持上下文不拆 N ms（SMOKE-30 轮询 0xE01，让 ResetFromTimeout 碰到槽上挂着的组）；-Resubmit（须配
//                      -Hang -HoldMs）hold 后同上下文再提交一次正常 CS + 等 ≤ 1 s + 同设备再建一次上下文（SMOKE-31，全 INFO 观察）。
//   -Children <k>      父进程起 k 个子进程（1..16）同时常驻——每个各建 1 设备 1 上下文（= 1 VM 1 组），提交
//                      -Submits 次（缺省 1）正常链、等 fence、读回校验后在拆除前经命名事件报到；父进程收齐 k 个"报到或
//                      已退"才放行 go，k 个子进程一起 hold -HoldMs（0..60000，缺省 0 = 到齐即拆）再各自按现有顺序拆除
//                      （挂起不等于失败：等 fence 有上限，超时记 FAIL 照常拆除，工具必须能收场）。父进程汇总退出码（RESULT
//                      打 pass=/fail=），全退后 settle + 平衡（SMOKE-29 复用 + 38 补判 process/leaf）；互斥（退出 2）：
//                      -Kill/-Fault/-Hang/-Child/-Contexts > 1/四开关；-ChildHold 内部用；PC 无本驱动时子进程在 open
//                      adapter 处各打一条 FAIL（本模式的任务就是常驻），父进程照常汇总，RESULT FAIL。
//   两模式各自结束前做一次存活探测（SMOKE-19：重开 adapter/device + Escape 0xE01 + 拆掉；hold 模式下 open/create
//   device/0xE01 必须 SUCCESS 否则 FAIL，其余情形各 NTSTATUS 全记 INFO 不判）；观察模式下拆除段（20～27）也全 INFO
//   不判（出错状态下 Destroy* 可能回 STATUS_GRAPHICS_*，就是要观察的东西）。
// 输出：每步一行 `SMOKE-<nn> <PASS|FAIL|INFO> step=<名> … nt=0x…(名字) [note=…]`，末行 `RESULT <PASS|FAIL|INFO> mode=<full|dryrun|fault|hang|hang_hold|hang_multi|hang_multi_hold|kill|children|children_child|bystanders|bystander_child> fails=<n>`（-Children 父进程另带 pass=<n>/<k> fail=<n>；旁观者轮带 bystanders_alive=n/K）。
//   步骤：16（多提交汇总，每上下文一行，仅 -Submits > 1 时出现）、17（多上下文汇总，仅 -Contexts > 1 时出现）；
//   步骤 18（-Fault/-Hang 的判定行）、19（存活探测，仅观察模式出现）；
//   步骤 28（-Kill 每轮：起/等/杀/收/settle/存活链）、29（-Kill 汇总与 0xE01 建毁平衡判定）；
//   步骤 30（-HoldMs 保持窗口的 0xE01 轮询，有变化才打）、31（-Resubmit：hold 后同上下文再提交/再建上下文）；
//   32（-GroupState 的 0xC0A 探测）、37（-Children 每子报到/hold + 父进程起/收齐/收退）、38（汇总与 0xE01 五组平衡）；
//   42（每个旁观者的结果，子进程打 step=bystander_check、父进程按退出码打 step=bystander）、43（汇总 bystanders_alive=n/K）。
// 退出码：0 = 无 FAIL（PASS 或 INFO）；1 = 有 FAIL；2 = 参数错。
// 超时：monitored fence 超时 → 记 FAIL，照样 Lock2 读数据页打出来，再按序拆除；分页 fence 超时 → 打诊断
// 后不拆除、直接结束进程（kmtprobe WaitPagingFence 同做法：分页没完成时 Destroy* 可能跟着挂住）。
//
// CS 流（3 条 × 8 B = 24 B；早先板上验证过的"计数器加 1"）：
//   [0] MOVE48 r0:r1 ← 数据页 GPU VA D   [1] MOVE48 r2:r3 ← 1   [2] SYNC_ADD64.system.propagate_err [r0:r1] += r2:r3
//   期望：数据页先清 0；执行后 [D] == 1、[D+8]（iter status，u32）== 0（NO_FAULT）。编码来源逐条见 CsBuild 上方注释。
//   流末不写 seqno：KMD 推入时在 CALL 返回后自己追加（driver/jobseq.c 的作业序列）；用户流不碰 KMD 的 r92..r95。
// 文档：TST-BRD-KMT
#define _CRT_SECURE_NO_WARNINGS 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>      // NTSTATUS（d3dkmthk.h 用它但自己不定义；kmtprobe.c 同）
#include <d3dkmthk.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../driver/rk3588gpu_wddm.h"   // 共享契约头
#include "../driver/rk3588gpu_uapi.h"   // struct rkgpu_panthor_dev_query / rkgpu_panthor_gpu_info

#define KS_TOOL              "kmtsmoke"
#define KS_LINE              2048
#define KS_PAGE              4096u
#define KS_VA_1G             0x40000000ull     // CS/数据页要落在 [0, 1 GiB)（预留区所在的那张 level-1 表；kmtprobe KMP_VA_1G）
#define KS_PAGING_TIMEOUT_MS 10000u            // 分页 fence（kmtprobe KMP_FENCE_TIMEOUT_MS）
#define KS_DEFAULT_TIMEOUT   5000u             // monitored fence
#define KS_NT_PENDING        ((NTSTATUS)0x00000103L)
#define KS_FENCE_TDR         0xFFFFFFFFFFFFFFFFull   // TDR 后 dxgkrnl 把 fence 置最大值（NoSignalMaxValueOnTdr 缺省 0，18c §9-8）
#define KS_MAX_CONTEXTS      16u               // -Contexts 上限
#define KS_MAX_SUBMITS       64u               // -Submits 上限
#define KS_CTX_STRIDE        64u               // 每上下文 CS/数据段步长 64 B：CS 侧须 64 B（缓存行）对齐（submit.c 的流地址对齐要求），
                                               // 数据侧按每上下文 64 B（[D+64k] 计数、[D+64k+8] 状态）。K·64 ≤ 1024 B，都在一页内
#define KS_OBS_TIMEOUT_MS    10000u            // -Fault/-Hang 缺省等待上限
#define KS_FAULT_VA_OFF      0x100000ull       // BAD = 数据页 VA + 1 MiB（板上数据页落 0x10000 起 → BAD 与 D 同在
                                               // [0, 2 MiB) 这张叶表内，表项无映射）
#define KS_HANG_WAIT_VALUE   0x1000ull         // -Hang 的等待值（数据页清 0 且无人再写 → 永远等不到）
#define KS_HANG_TDR_MIN_MS   1000u             // 等待正常返回时，耗时至少这么多才按"TDR + KMD 补报"判 hang_observed
                                               // （VidSch TdrDelay 2 s、KMD 作业超时 5 s，都远大于此）
#define KS_KMD_RESV_BASE     0x200000ull       // 预留区（KMD 叶表）[2 MiB, 2 MiB + 256 MiB)（开发板日志实测；
#define KS_KMD_RESV_END      0x10200000ull     //  BAD 落进去 = 写的是 KMD 页表而不是页错误 → 拒绝提交）

// GPU_INFO 取不到时的退路 = 本板事实（RK3588 Mali-G610 MP4）：shader_present 0x50005、tiler_present 0x1
// （上面两个值是开发板实测）
#define KS_SHADER_PRESENT_BOARD 0x50005ull
#define KS_TILER_PRESENT_BOARD  0x1ull
#define KS_RING_SIZE         0x1000u           // 4 KiB（JsRingSizeValid 下限，jobseq.h）

// -Kill N 父子进程（做法照 kmtprobe -Procs/-Kill）
#define KS_KILL_MAX          64u               // -Kill 轮数上限（每轮一个子进程）
#define KS_KILL_EXIT         0xDEADu           // TerminateProcess 给被结束子进程的退出码（kmtprobe KMP_KILL_EXIT 同值）
#define KS_KILL_DELAY_MS     20u               // -KillDelay 缺省
#define KS_KILL_STEP_MS      60u               // 轮次步长，覆盖"刚提交"到"快结束"
#define KS_KILL_EVENT_WAIT_MS 120000u          // 父进程等子进程第一次提交成功的上限（kmtprobe KMP_KEEP_WAIT_MS 同值）
#define KS_KILL_REAP_WAIT_MS 30000u            // 杀后等子进程退出的上限（TerminateProcess 不等任何东西；超时 = 挂死）
#define KS_SETTLE_FIRST_MS   300u              // 每轮杀后先等这么多再读 0xE01
#define KS_SETTLE_STEP_MS    250u              // settle 轮询间隔（kmtprobe KMP_SETTLE_STEP_MS 同值）
#define KS_SETTLE_MAX_MS     2000u             // settle 轮询上限
#define KS_CHILD_DRYSLEEP_MS 120000u           // -DryRun 子进程 SetEvent 后等被杀的上限（防父进程先死留下孤儿）

// -Hang -HoldMs N [-Resubmit]
#define KS_HOLD_MAX_MS       60000u            // -HoldMs 上限（板上用 3000；TDR 全程 ~0.3 s 足够盖住）
#define KS_HOLD_STEP_MS      250u              // hold 期间 0xE01 轮询间隔
#define KS_RESUB_WAIT_MS     1000u             // -Resubmit：再提交成功后等 fence 推进的上限
#define KS_RESUB_SLOT        1u                // 正常 CS 预写在 CS 页槽 1（观察链 K=1，槽 1 空着；数据目标 [D+64] 不碰 [D]）

// 四个开关的定值
#define KS_QSLOT_STRIDE      16u               // -Queues 数据槽间距：计数 8 B + iter status 8 B（SYNC_ADD64 的 status 写
                                               // [addr+8]，v10.xml:825——8 B 间距会让队列 i 的 status 打掉队列 i+1 的计数）
#define KS_MAPAT_VA          0x40000000ull     // -MapAt 缺省 VA（1 GiB 整：避开 KMD 预留区 [2,258) MiB 与 VidMm 缺省区
                                               // [0x10000,1G)——dxgkrnl 对两处都不会给；CS 页仍落缺省区，"落在 1 GiB 以下"的核对不受影响）
#define KS_WBS_BLOCK_MS      300u              // -Wbs ③：证明"等待扣住提交"的轮询窗口（300 ms）
#define KS_WBS_POLL_MS       50u               // -Wbs：③ 轮询间隔 / ⑤ Lock2 完成轮询间隔
#define KS_WBS_WAIT_MS       1000u             // -Wbs ⑤：信号后等完成的上限

// -Children K（K 个子进程同时常驻）：同步点 = 每子一个报到事件 + 父进程一个手动复位 go 事件
#define KS_CHILDREN_MAX      16u               // -Children 上限（压"组 > 8、VM > 7"要能过 8）
#define KS_CHILD_SYNC_MS     120000u           // 父进程收齐"报到或已退"/子进程等 go 的固定底数（kmtprobe KMP_KEEP_WAIT_MS
                                               // 同值）；实际上限 = 它 + -Timeout + -HoldMs（子进程链的最坏耗时）

// -BusyMs / -Duration（忙流等待由主机放行；JobTimeoutMs 5 s 靠 SYNC_WAIT 续期兜底）
#define KS_BUSY_MAX_MS       60000u            // -BusyMs 上限
#define KS_BUSY_WORDS        6u                // 忙流 6 条指令（48 B ≤ 64 B 段；正常流 3 条 = KS_CS_WORDS）
#define KS_VR_MAX_ROUNDS     32u               // -VaReuse 的 -Rounds 上限：2 个大小 × N 段 × 64 B ≤ CS 页 4 KiB
#define KS_VR_START_MS       300u              // 起跑标记轮询上限（标记到 = 忙作业已在 GPU 上、卡在 SYNC_WAIT64）
#define KS_VR_CAP_MS         800u              // 看门狗——提交后最迟这么久自己放行（作业在飞 < 1 s，离 TdrDelay 2 s 远）
#define KS_VR_MAP2_MS        200u              // 忙时 A2 分页 fence 轮询上限（看 PTE 是否在作业在飞时就写了）

// -Share 共享页图样与超时（父 CPU 写 [D]，子 GPU 读 [D]、写 [D+16]，iter status 落 [D+24]；[D+32] = 子退后父再提交的槽）
#define KS_SHARE_SRC         0x5A5AC3C35A5AC3C3ull   // 源图样（父 CPU 写；子进程 SYNC_WAIT64 的条件值）
#define KS_SHARE_RES         0x3C3C5A5A3C3C5A5Aull   // 结果图样（子进程 SYNC_ADD64 加进 [D+16]）
#define KS_SHARE_PARENT      0x1111C0DEC0DE1111ull   // 子进程退出后父进程再提交一次加进 [D+32] 的值
#define KS_SHARE_REAP_MS     60000u                  // 父进程等子进程退出上限（超时 = 挂死，杀掉收场）
#define KS_SHARE_CS_MAX      8u                      // -Share 流的最多指令数（三个图样都 ≥ 2^48，各占两条 MOVE32）
// -LongMs（长任务中途抢占）。编码出处：mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml（下称 v10m）
#define KS_LP_MIN_MS         500u              // -LongMs 范围
#define KS_LP_MAX_MS         60000u
#define KS_LP_INFLIGHT       4u                // 短包同时在途上限：VidSch 一次只交 2 个包，多出来的排在 VidSch 队列里 → 它要抢占长包
#define KS_LP_OUTER          256u              // 长流外层循环圈数（每圈 [D+32] += 1，跑完应恰为它；不够装时翻倍）
#define KS_LP_CAL_MIN_MS     150u              // 带载校准包至少跑这么久才拿来折算速率。校准与长包在同一份短包洪泛下进行
                                               // （LongRun 第 1 步），样本里要含几次抢占循环：开发板一次抢占循环约 30 ms
                                               // （同一批运行的内核日志里相邻两条 `I preempt: request` 的间隔），150 ms 覆盖约 5 次。
                                               // Inner = 4096 的包空载约 31 ms，带载按上面的偏差约 43 ms，先放大 4 倍再取样本。最长的校准包仍远低于 TdrDelay 2 s
#define KS_LP_CAL_SAMPLES    3u                // 同一 Inner 上取几份校准样本，取中位数折算速率。单份样本的偏差可达数倍
                                               // （首包冷启动、等待里落进调度延迟、GPU 时钟还没升到工作档），中位数把单份排除
#define KS_LP_RATIO_LIMIT    0.15              // long_ms 与 target_ms 的允许偏差。超出时 long_summary 记 ratio_ok=0，并在它之前
                                               // 写一行 step=long_target_miss，写明对象、字段与取值
#define KS_LP_JOB_TIMEOUT_MS 5000u             // 驱动的在槽作业超时（RKG_JOB_TIMEOUT_MS 缺省值，注册表 Parameters\JobTimeoutMs
                                               // 可改）：长包在槽累计超过它就按 STATUS_IO_TIMEOUT 被杀，判 job_timeout
#define KS_LP_WORDS          13u               // 长流 / 校准流指令数（104 B）
// CS 页偏移：每条提交的流各自占一个独立的 64 B 段。驱动的提交校验要求 StreamAddr 按 64 B 对齐，
// 不齐返回 STATUS_INVALID_PARAMETER（driver/ddi.c 的 SubmitFence）；4 条短流按在途槽轮转，因此各占 64 B，
// 不能连续排布。校准流让到 384，整组仍在同一页（4 KiB）之内，分配与常驻映射不变
#define KS_LP_CS_LONG        0u
#define KS_LP_CS_SHORT       128u
#define KS_LP_CS_SHORT_STRIDE 64u
#define KS_LP_CS_CAL         384u
#define KS_LP_D_LONG         0u                // 数据页偏移：长流 [+0] 起跑、[+16] 结束、[+32] 外层圈数（各 8 B 计数 + 8 B iter status）
#define KS_LP_D_CAL          256u              // 校准流计数（布局同长流）
#define KS_LP_D_SLOTS        320u              // 数据页偏移：短包序号格数组（校准区之后到页尾）
#define KS_LP_SLOTS          236u              // 格数：320 + 16×236 = 4096 正好排满一页。每格 16 B：+0 是序号累加和（SYNC_ADD64，每个
                                               // 短包把自己的序号加进去）、+8 是该指令写的 iter status（v10m:825 紧跟值写，格与格因此隔 16 B）。
                                               // 格 k 分到的序号是 k+1、k+1+N、…（N = KS_LP_SLOTS），格里的值应等于这些序号之和；
                                               // 缺一次写，缺口就是缺的那个序号（多格都缺时缺口是它们的和，定不出单个序号）
#define KS_LP_REC_MAX        65536u            // 每短包一条记录（时刻与抢占计数）的上限：开发板实测带载约 2300～2990 包/s
                                               // （-LongMs 3000 的运行里 short_done/short_counter 为 7131/7130、7350/7349、
                                               // 8042/8041），长包正常完成时约 0.7～0.9 万条；只有长包卡满 4×target+10 s
                                               // （22 s）才按速率到约 5.1～6.6 万条，可能超出上限。超出后仍然计数与核对，
                                               // 缺格行打不出超出部分的时刻与抢占计数
#define KS_LP_SLOT_LINES     8u                // 缺格行至多打几格：再多属灾难场面，计数进 long_summary，不打满屏明细
#define KS_LP_RECHECK_MS     100u              // 缺格后的复读间隔：fence 完成在先、SYNC_ADD64 是同步指令（wait_mask = 0），写入
                                               // 早于 fence 可见；复读后仍在的缺口才是真缺，消失的说明第一次读回偏早
#define KS_LP_T_NONE         0xFFFFFFFFu       // 记录里"时刻没取到"的记号（0.1 ms 单位到 0xFFFFFFFE，实际到不了）
#define KS_LP_PR_NONE        0xFFFFFFFFu       // 记录里"抢占计数没取到"的记号（0xE01 快照失败时记；真计数到不了这里）
#define KS_LP_START_MS       2000u             // 等长包起跑（[D] == 1）的上限
#define CS_OP_ADD_IMM32      16u               // v10m:521 ADD_IMMEDIATE32；字段 v10m:642-647（Immediate [31:0]、Source [47:40]、Destination [55:48]）
#define CS_OP_BRANCH         22u               // v10m:526 BRANCH；字段 v10m:679-684（Offset [15:0]、Condition [30:28]、Value [47:40]）
#define KS_CS_COND_NEQUAL    3u                // v10m:470 Nequal = 3：BRANCH 比较 Value 寄存器与 0（mesa cs_builder.h cs_match 同法）

// -Hang -Bystanders K（旁观者轮）
#define KS_BYSTANDERS_MAX      16u             // -Bystanders 上限（与 -Children 同额）
#define KS_BYSTANDER_EXIT_LOST 10u             // 旁观者子进程退出码：设备被拔掉（开关 EngineReset 关时的预期）
#define KS_BYSTANDER_REAP_MS   30000u          // 父进程放行后等旁观者退出的底数（另加 -Timeout；超时 = 挂死，杀掉收场）
#define KS_BYSTANDER_HOLD_MS   3000u           // 内部保持窗口：-Bystanders 与 -HoldMs 互斥，但肇事设备必须留到复位跑过——
                                               // 不保持时 DestroyContext 抢在 ResetFromTimeout 前 ~0.01 s 收掉组，
                                               // pre-reset 恒 0 groups lost；TDR 全程 ~0.3 s，3 s 足够盖住

// -FatalPreempt（CS 致命错误与挂起请求同时发生）。做法与查证结论见
// docs/kmd/scheduling/preemption/design.md 第 10 节；判据主要在 KMD 日志，本模式只负责把现场造出来
#define KS_FP_CS_FATAL       0u                // CS 页偏移：自调用 CALL 流（3 条指令，24 B）
#define KS_FP_CS_BLOCK       128u              // CS 页偏移：竞争组的阻塞包（64 B 段）
#define KS_FP_CS_POST        192u              // CS 页偏移：放行后证明竞争组还能用的正常流（24 B）
#define KS_FP_BLOCK_WORDS    8u                // 阻塞包 8 条指令：起跑标记 → 等放行字 → 完成计数
#define KS_FP_BLOCKERS       4u                // 竞争组同时在途的阻塞包数（VidSch 一次只交 2 个，4 个保证有排队的）
#define KS_FP_CS_BYTES       24u               // 自调用流 3 条指令
#define KS_FP_ADDR_REG       92u               // 内核环序言的地址寄存器（jobseq.c 的环序言：地址寄存器 92、值寄存器 94）
#define KS_FP_START_MS       500u              // 等竞争组起跑标记（[D+64] != 0）的上限（按墙钟计）。阻塞包从起跑到放行
                                               // ≈ 这段等待 + KS_FP_RELEASE_MS，两者之和要明显小于 TdrDelay 2 s
#define KS_FP_WINDOW_MS      3000u             // 交完肇事流后的观察窗口：量子到期、100 ms 挂起超时、TdrDelay 2 s 与随后整卡复位
#define KS_FP_DRAIN_MS       3000u             // 放行后等竞争组各包完成的上限
// 测试钩子的时间线。不推迟时挂起请求每次都落在别的组上、致命错误与挂起从没在同一轮相遇
// 所以第一个阻塞包提交之前用 ENGINE_CTL op 5 设推迟：
#define KS_FP_DEFER_MS       300u              // 推迟毫秒数（1..500）：> VidSch 量子 + 100 ms 挂起确认上限，竞争组在被压住的
                                               // 致命错误上撞出挂起等待；到时还没遇挂起就按原路径处理
#define KS_FP_RELEASE_MS     1000u             // 肇事流提交后多久写放行字：> KS_FP_DEFER_MS + 100 ms 挂起确认上限（收尾先落定），
                                               // < TdrDelay 2 s（竞争组挂起期间的 fence 不算超时）

// CS 指令（Mali v10 CSF；opcode 在 [63:56]）
#define CS_OP_MOVE48         1u                // mesa genxml/v10.xml:511；driver/jobseq.h JS_OP_MOV48
#define CS_OP_MOVE32         2u                // v10.xml:512；driver/jobseq.h JS_OP_MOV32（KMD 作业序列每个作业都发）
#define CS_OP_SYNC_ADD64     51u               // v10.xml:546；driver/jobseq.h JS_OP_SYNC_ADD64
#define CS_OP_SYNC_WAIT64    53u               // v10.xml:548（driver/jobseq.c 不发这条，出处只有 mesa genxml）
#define CS_OP_CALL           32u               // driver/jobseq.h JS_OP_CALL；字段见 v10.xml CALL（Address [47:40]、Length [39:32]）
#define KS_CS_COND_GEQUAL    5u                // v10.xml:466-474 CS Condition：Gequal = 5（[31:28]）
#define KS_CS_COND_GREATER   1u                // Greater = 1；mesa cs_builder.h 的 SYNC_WAIT 只许 LEQUAL/GREATER
#define KS_CS_WORDS          3u                // 24 B
#define KS_REG_ADDR          0u                // r0:r1 = 数据页 VA（64 位寄存器对取偶数号）
#define KS_REG_VAL           2u                // r2:r3 = 1

// 行号（SMOKE-nn）
enum {
  KS_N_PLAN = 0, KS_N_OPEN = 1, KS_N_DEVICE = 2, KS_N_QUERY = 3, KS_N_PQUEUE = 4, KS_N_ALLOC = 5, KS_N_MAP = 6, KS_N_RESIDENT = 7,
  KS_N_PFENCE = 8, KS_N_LOCK = 9, KS_N_CONTEXT = 10, KS_N_FENCE = 11, KS_N_SUBMIT = 12, KS_N_SIGNAL = 13, KS_N_WAIT = 14,
  KS_N_VERIFY = 15, KS_N_SUBSUM = 16, KS_N_CTXSUM = 17, KS_N_OBSSUM = 18, KS_N_PROBE = 19,
  KS_N_D_FENCE = 20, KS_N_D_CONTEXT = 21, KS_N_D_FREEVA = 22, KS_N_D_ALLOC = 23, KS_N_D_PQUEUE = 24, KS_N_D_COUNTERS = 25,
  KS_N_D_DEVICE = 26, KS_N_D_ADAPTER = 27, KS_N_KILL = 28, KS_N_KILLSUM = 29, KS_N_HOLD = 30, KS_N_RESUB = 31,
  KS_N_GSTATE = 32, KS_N_QUEUES = 33, KS_N_MAPAT = 34, KS_N_DUALMAP = 35, KS_N_WBS = 36, KS_N_CHILD = 37, KS_N_CHILDSUM = 38,
  KS_N_VAREUSE = 39, KS_N_SHARE = 40, KS_N_LONG = 41, KS_N_BYSTANDER = 42, KS_N_BYSTANDERSUM = 43, KS_N_FATAL = 44,
  KS_N_PC = 45,                    // 电源循环（-powercycle / -coldcycle）
  KS_N_HWQ = 46,                   // 硬件队列能力、提交汇总与优先级次序
  KS_N_UPVA = 47,                  // -UpdateVa：预留、页表更新与读回
  KS_N_TESTCTX = 48,               // -TestContext：带 TestContext 标志的上下文与其后的普通上下文
  KS_N_IDLEGAP = 49                // -IdleGap：每轮一个作业、之后空闲一段时间（运行时电源）
};

static int   g_fail;            // FAIL 行数
static int   g_dryRun;
static DWORD g_timeoutMs = KS_DEFAULT_TIMEOUT;
static DWORD g_submits = 1;     // -Submits（1..64）
static DWORD g_contexts = 1;    // -Contexts（1..16）
static char  g_adapterArg[128];
static int   g_faultMode;       // -Fault（与 -Hang 互斥）
static int   g_hangMode;        // -Hang
static int   g_observe;         // g_faultMode || g_hangMode（等待/读回/拆除/探测全走"只记不判"的观察形态）
static int   g_updateVa;        // -UpdateVa：预留 GPU VA、更新页表并读回（独立模式）
static int   g_testCtx;         // -TestContext：建一次带 TestContext 标志的上下文（独立模式）
static int   g_submitsGiven;    // -Submits 是否显式给过（观察模式与它互斥，用法错退出 2）
static int   g_contextsGiven;   // -Contexts 同上
static int   g_timeoutGiven;    // -Timeout 是否显式给过（观察模式缺省改 10000，显式值优先）
static int   g_kill;            // -Kill 轮数（父进程模式；0 = 不起子进程）
static DWORD g_killDelay = KS_KILL_DELAY_MS; // -KillDelay 起步延迟（第 i 轮 = 它 + (i−1) × KS_KILL_STEP_MS）
static int   g_killDelayGiven;  // -KillDelay 是否显式给过（不带 -Kill 时用法错）
static int   g_killSharedCounters; // -KillSharedCounters（只配 -Kill；建毁差值只记 INFO，destroyed == freed 仍判）
static DWORD g_childPpid;       // -Child 的父进程 pid（内部参数；0 = 不是子进程）
static int   g_childIndex;      // -Child 的轮次序号（1..KS_KILL_MAX；0 = 不是子进程）
static int   g_killSignaled;    // 子进程已 SetEvent（只在第一次提交成功后一次）
static DWORD g_holdMs;          // -HoldMs（0..60000；须配 -Hang，缺省 0 = 不 hold）
static int   g_holdMsGiven;     // -HoldMs 是否显式给过（-Resubmit 要求它给过）
static int   g_resubmit;        // -Resubmit（hold 结束后在同上下文再提交一次正常 CS + 同设备再建上下文）
static int   g_groupState;      // -GroupState（18 判定之后发 0xC0A GROUP_GET_STATE；只配 -Fault/-Hang）
static DWORD g_queues = 1;      // -Queues（1..8；> 板上 cs_slot_count 时 CreateContextVirtual 应被拒——判据之一）
static int   g_queuesGiven;    // -Queues 是否显式给过（> 1 时固定单上下文，与 -Contexts/-Wbs 互斥）
static const char *const KS_PRIORITY_NAMES[4] = {"low", "medium", "high", "realtime"};   // -Priority 档名（下标 = RKG_CTX_PRIO_*）
static DWORD g_priority = RKG_CTX_PRIO_MEDIUM;   // -Priority（RKG_CTX_PRIV.GroupPriority；-Children 子进程继承）
static int   g_mapAt;          // -MapAt [va]（缺省 KS_MAPAT_VA；第 3 个 allocation 2 页只映第 2 页到指定 VA）
static uint64_t g_mapAtVa = KS_MAPAT_VA;   // -MapAt 的指定 BaseAddress
static int   g_dualMap;        // -DualMap（数据页 allocation 再映一个 VA，流经第二 VA 写）
static int   g_wbs;            // -Wbs（WAIT_BEFORE_SIGNAL：先 WaitFromGpu 后 signal；自动 -Contexts 2）
static int   g_children;       // -Children 子进程数（父进程模式；0 = 不起子进程；每个子进程 1 设备 1 上下文 1 VM）
static DWORD g_childHoldMs;    // -ChildHold 的 hold 毫秒数（内部参数，-Children 父进程起子进程时带 = 用户 -HoldMs）
static int   g_childHoldGiven; // 是否 -Children 子进程（-ChildHold 给过即是；与 -Kill 的 -Child 子进程区分开）
static DWORD g_busyMs, g_durationS;      // -BusyMs ms（0 = 关）/ -Duration 秒（0 = 照 -Submits 轮数）
static int   g_busyGiven, g_durationGiven;
static D3DKMT_HANDLE g_relFence = 0;     // 共享放行 fence（忙流的 SYNC_WAIT64 轮询它的 GPU VA；主机 SignalFromCpu 放行）
static UINT64        g_relGpuVa = 0;     // 拆除时清 0（AliveRound 等非忙流路径不碰）
static int           g_waitGt, g_waitOpGiven;   // -WaitOp gt（GREATER，比较值 r−1）；给过 -WaitOp 就打放行读回探针
static int           g_relViaFence, g_relViaGiven;   // -ReleaseVia fence（旧的 monitored fence 对照；缺省 alloc = 数据页里的放行字）
#define KS_REL_OFF           (KS_PAGE - 64u)   // 放行字在数据页（F_UNCACHED：GPU NC、CPU WC）的偏移，独占最后一个 64 B 行
#define KS_PROBE             (g_waitOpGiven || g_relViaGiven)   // 探针行只在给了 -WaitOp 或 -ReleaseVia 时打
static volatile UINT64 *g_relCpu;        // 放行 fence 的 CPU 只读映射（读回探针用）
static unsigned      g_csBytes = KS_PAGE;// CS 页分配大小（忙流按轮数放大；非忙流 = 1 页，逐位不变）
static int           g_vaReuse, g_vrRoundsGiven, g_vrVerdict;   // -VaReuse；判定 0 = 实验没跑到，1 PASS，2 FAIL，3 INCONCLUSIVE
static DWORD         g_vrRounds = 20;    // -Rounds（每个大小的轮数）
static int           g_share;            // -Share（跨进程共享分配冒烟；父进程模式）
static uint64_t      g_shareNt;          // -ShareChild 继承到的 NT 共享句柄值（内部参数；0 = 不是子进程）
static DWORD         g_longMs;           // -LongMs 长包目标时长（0 = 不跑长任务模式）
static int           g_lpVerdict;        // 0 = 没跑到判定，1 = PASS，2 = FAIL
static int           g_fatalPreempt;     // -FatalPreempt（自调用 CALL 致命错误 + 竞争组的长任务）
static int           g_fpVerdict;        // 0 = 没跑到判定，1 = 竞争上下文的设备与组都还在，2 = 竞争上下文的设备已丢
static int           g_pcRounds;         // -powercycle N / -coldcycle [N]（0 = 不用这个模式）
static int           g_pcCold;           // 1 = 冷模式（-coldcycle）
static int           g_pcPass, g_pcFail; // 末行 RESULT 的 pass= / fail= 计数
static DWORD         g_igMs;             // -IdleGap <ms>：每轮作业之后的空闲毫秒数（0 = 不用这个模式）
static int           g_igPass, g_igFail; // -IdleGap 末行 RESULT 的 pass= / fail= 计数
static int           g_hwQueue;          // -hwqueue（两个硬件上下文，各一个硬件队列）
static int           g_hwPrio;           // -prio（LOW 先等、HIGH 先完成的次序判据）
static int           g_hwSkip;           // 系统未打开硬件调度（RESULT INFO，退出 2）

// -Hang -Bystanders K 的父 / 子进程状态
typedef struct KSBYSTANDER {
  PROCESS_INFORMATION Pi;      // 子进程（句柄一直留到收退）
  HANDLE              Ready;   // 报到事件 Local\kmtsmoke-bystand-ready-<ppid>-<i>
  int                 Arrived; // 报到过（首条正常流完成）
  DWORD               Code;    // 退出码（0 = 活过恢复，KS_BYSTANDER_EXIT_LOST = 设备被拔掉）
} KSBYSTANDER;
static int          g_bystanders;      // -Bystanders K（父进程模式；0 = 不起子进程）
static int          g_bystanderIdx;    // -BystanderChild 的子序号（内部参数；0 = 不是旁观者子进程）
static int          g_bsAlive = -1;    // 子进程：1 = 第二次提交完成，0 = 丢设备，-1 = 没判定（自己的链失败 / 没放行）
static HANDLE       g_bsGo;            // 父进程放行旁观者的手动复位事件（超时恢复收尾后才置位）
static KSBYSTANDER  g_bs[KS_BYSTANDERS_MAX];
static int          g_bsSpawned;       // 父进程已起的旁观者数（收退按它走）

// RESULT 行的 mode 字段
static const char *
ModeStr (void)
{
  if (g_updateVa) {                                    // -UpdateVa：独立模式（含 DryRun 的计划-only 形态）
    return "updateva";
  }
  if (g_testCtx) {                                     // -TestContext：独立模式（含 DryRun 的计划-only 形态）
    return "testcontext";
  }
  if (g_hwQueue) {                                     // 独立硬件队列链（含跳过与 DryRun）
    return g_hwPrio ? "hwqueue_prio" : "hwqueue";
  }
  if (g_bystanders > 0) {                              // 旁观者轮的父进程
    return "bystanders";
  }
  if (g_bystanderIdx > 0) {                            // 旁观者子进程（RESULT 行区分开）
    return "bystander_child";
  }
  if (g_vaReuse) {                                     // 独立模式（与其余模式开关互斥）
    return "vareuse";
  }
  if (g_longMs != 0) {                                 // 独立模式（与其余模式开关互斥）
    return "longpreempt";
  }
  if (g_fatalPreempt) {                                // 独立模式（与其余模式开关互斥）
    return "fatalpreempt";
  }
  if (g_pcRounds > 0) {                                // 独立模式（与其余模式开关互斥）
    return g_pcCold ? "coldcycle" : "powercycle";
  }
  if (g_igMs != 0) {                                   // 独立模式（与其余模式开关互斥）
    return "idlegap";
  }
  if (g_shareNt != 0 || g_share) {                     // -Share 子 / 父进程（RESULT 行区分开）
    return g_shareNt != 0 ? "share_child" : "share";
  }
  if (g_kill > 0) {
    return "kill";
  }
  if (g_children > 0 || g_childHoldGiven) {            // -Children 父 / 子进程（RESULT 行区分开）
    return g_children > 0 ? "children" : "children_child";
  }
  if (g_dryRun) {
    return "dryrun";
  }
  if (g_faultMode) {
    return "fault";
  }
  if (g_hangMode) {
    if (g_contexts > 1u) {
      return (g_holdMsGiven || g_resubmit) ? "hang_multi_hold" : "hang_multi";   // K 个上下文的挂死链
    }
    return (g_holdMsGiven || g_resubmit) ? "hang_hold" : "hang";   // RESULT 行可区分"带保持窗口的 hang"
  }
  if (g_wbs) {                                         // 四个新开关（与观察/kill 模式互斥，取一个代表名）
    return "wbs";
  }
  if (g_dualMap) {
    return "dualmap";
  }
  if (g_mapAt) {
    return "mapat";
  }
  if (g_queues > 1u) {
    return "queues";
  }
  return "full";
}

// ---- 输出（kmtprobe.c EmitLine 的做法：一整行一次 WriteFile，不经 CRT stdout） --------------------------------------

static void
EmitLine (const char *Line)
{
  char   Buf[KS_LINE + 2];
  size_t L = strlen(Line);
  HANDLE Out = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD  Written = 0;

  if (L > KS_LINE) {
    L = KS_LINE;
  }
  memcpy(Buf, Line, L);
  if (g_childHoldGiven && g_childIndex > 0 && L + 16u <= KS_LINE) {   // -Children 的 K 个子进程行彼此交错，行尾带 child=<i> 认行
    L += (size_t)snprintf(Buf + L, sizeof(Buf) - L, " child=%d", g_childIndex);
  } else if (g_bystanderIdx > 0 && L + 24u <= KS_LINE) {   // 旁观者的 K 个子进程同样交错，行尾带 bystander=<i>
    L += (size_t)snprintf(Buf + L, sizeof(Buf) - L, " bystander=%d", g_bystanderIdx);
  }
  Buf[L] = '\r';
  Buf[L + 1] = '\n';
  if (Out != NULL && Out != INVALID_HANDLE_VALUE) {
    WriteFile(Out, Buf, (DWORD)(L + 2), &Written, NULL);
  }
}

static void
Say (const char *Fmt, ...)
{
  char    Line[KS_LINE];
  va_list Ap;

  va_start(Ap, Fmt);
  vsnprintf(Line, sizeof(Line), Fmt, Ap);
  va_end(Ap);
  EmitLine(Line);
}

static void
LineV (int Nn, const char *Verdict, const char *Fmt, va_list Ap)
{
  char Line[KS_LINE];
  int  N = snprintf(Line, sizeof(Line), "SMOKE-%02d %s ", Nn, Verdict);

  if (N > 0 && N < (int)sizeof(Line)) {
    vsnprintf(Line + N, sizeof(Line) - (size_t)N, Fmt, Ap);
  }
  EmitLine(Line);
}

static void
Info (int Nn, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Nn, "INFO", Fmt, Ap);
  va_end(Ap);
}

static void
Pass (int Nn, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Nn, "PASS", Fmt, Ap);
  va_end(Ap);
}

static void
Fail (int Nn, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  LineV(Nn, "FAIL", Fmt, Ap);
  va_end(Ap);
  g_fail++;
}

// D3DKMT 返回值 / 信封 status 短名（kmtprobe.c KtName/StName 的并集里本链会见到的）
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
  case 0xC0000010UL: return "INVALID_DEVICE_REQUEST";
  case 0xC0000017UL: return "NO_MEMORY";
  case 0xC0000022UL: return "ACCESS_DENIED";
  case 0xC0000023UL: return "BUFFER_TOO_SMALL";
  case 0xC000009AUL: return "INSUFFICIENT_RESOURCES";
  case 0xC00000A3UL: return "DEVICE_NOT_READY";
  case 0xC00000BBUL: return "NOT_SUPPORTED";
  case 0xC0000184UL: return "INVALID_DEVICE_STATE";
  case 0xC0000059UL: return "REVISION_MISMATCH";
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

// Map/MakeResident：0 或 STATUS_PENDING（要等分页 fence）都算成功（kmtprobe KtOk）
static int
KtOk (NTSTATUS Nt)
{
  return Nt == 0 || Nt == KS_NT_PENDING;
}

static const char *
LuidStr (LUID L)
{
  static char Buf[4][24];
  static int  Slot;

  Slot = (Slot + 1) & 3;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX:0x%08lX", (unsigned long)(ULONG)L.HighPart, (unsigned long)L.LowPart);
  return Buf[Slot];
}

static const char *
HexBytes (const void *Src, size_t N)
{
  static char    Buf[2][2 * 128 + 1];
  static int     Slot;
  const uint8_t *B = (const uint8_t *)Src;
  size_t         I;

  Slot = (Slot + 1) & 1;
  Buf[Slot][0] = '\0';
  for (I = 0; I < N && I < 128; I++) {
    snprintf(Buf[Slot] + 2 * I, sizeof(Buf[Slot]) - 2 * I, "%02X", B[I]);
  }
  return Buf[Slot];
}

static unsigned
Popcount64 (uint64_t V)
{
  unsigned N = 0;

  while (V != 0) {
    V &= V - 1;
    N++;
  }
  return N;
}

// SEH 包裹的读（只读映射页异常时返回 0，不崩）
static int
ReadU64 (volatile const uint64_t *P, uint64_t *Out)
{
  int Ok = 1;

  __try {
    *Out = *P;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Ok = 0;
    *Out = 0;
  }
  return Ok;
}

static uint64_t
ReadFenceCpu (volatile const UINT64 *P)
{
  uint64_t V = 0;

  if (P != NULL) {
    ReadU64((volatile const uint64_t *)P, &V);
  }
  return V;
}

// ---- 适配器：枚举与"是不是本驱动"（kmtprobe.c EnumAdapters / QueryAdapterDetails 的子集） -------------------------------

typedef struct AINFO {
  LUID               Luid;
  NTSTATUS           NtOpen;
  NTSTATUS           NtType;
  D3DKMT_ADAPTERTYPE Type;
  NTSTATUS           NtDesc;
  char               Desc[256];
  NTSTATUS           NtPriv;
  int                Ours;
  int                OursDisplay;   // 1 = 本驱动家族的 display-only 适配器（rk3588disp：desc-match、render=0；不答 QKGR）
  const char        *How;
} AINFO;

// 开发板实测：rk3588disp 按 desc-match 也认成 ours 且枚举排第一，自动选择选中它 → SMOKE-05 全 FAIL（它没有 Escape）。
// 自动选择只要渲染适配器：ADAPTERTYPE 查得到时 render=0 或 soft=1 不选（同 kmtprobe IsRenderPick）
static int
IsRenderPick (const AINFO *Ai)
{
  return Ai->Ours && !(Ai->NtType == 0 && (Ai->Type.RenderSupported == 0 || Ai->Type.SoftwareDevice != 0));
}

#define KS_QAI_BUF 256u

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

static void
WToUtf8 (const WCHAR *W, char *Dst, size_t DstBytes)
{
  Dst[0] = '\0';
  if (W != NULL && WideCharToMultiByte(CP_UTF8, 0, W, -1, Dst, (int)DstBytes - 1, NULL, NULL) <= 0) {
    Dst[0] = '\0';
  }
}

// 本驱动判法照 kmtprobe enum：QAI(UMDRIVERPRIVATE) 应答头 magic = RKG_QAI_PRIV_MAGIC（共享头 §7），否则描述含 RK3588/Mali
static void
QueryAdapter (LUID Luid, AINFO *Ai)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CLOSEADAPTER        C;
  D3DKMT_DRIVER_DESCRIPTION  DescBuf;
  uint8_t                    Priv[KS_QAI_BUF];
  RKG_QAI_PRIV_HDR           H;

  memset(Ai, 0, sizeof(*Ai));
  Ai->Luid = Luid;
  Ai->How = "";
  memset(&O, 0, sizeof(O));
  O.AdapterLuid = Luid;
  Ai->NtOpen = D3DKMTOpenAdapterFromLuid(&O);
  if (Ai->NtOpen != 0) {
    Ai->NtType = Ai->NtDesc = Ai->NtPriv = Ai->NtOpen;
    return;
  }
  Ai->NtType = Qai(O.hAdapter, KMTQAITYPE_ADAPTERTYPE, &Ai->Type, (UINT)sizeof(Ai->Type));
  memset(&DescBuf, 0, sizeof(DescBuf));    // 缓冲必须是整个 D3DKMT_DRIVER_DESCRIPTION
  Ai->NtDesc = Qai(O.hAdapter, KMTQAITYPE_DRIVER_DESCRIPTION, &DescBuf, (UINT)sizeof(DescBuf));
  WToUtf8(DescBuf.DriverDescription, Ai->Desc, sizeof(Ai->Desc));
  memset(Priv, 0, sizeof(Priv));
  memset(&H, 0, sizeof(H));
  H.Magic = RKG_QAI_PRIV_MAGIC;
  H.Version = (uint16_t)RKG_QAI_PRIV_VERSION;
  H.Type = (uint16_t)RKG_QAI_VERSION;
  memcpy(Priv, &H, sizeof(H));
  Ai->NtPriv = Qai(O.hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, KS_QAI_BUF);
  memcpy(&H, Priv, sizeof(H));
  if (Ai->NtPriv == 0 && H.Magic == RKG_QAI_PRIV_MAGIC) {
    Ai->Ours = 1;
    Ai->How = "qai-magic";
  } else if (strstr(Ai->Desc, "RK3588") != NULL || strstr(Ai->Desc, "Mali") != NULL) {
    Ai->Ours = 1;
    Ai->How = "desc-match";
    Ai->OursDisplay = (Ai->NtType == 0 && Ai->Type.RenderSupported == 0);   // display-only 同族（不答 QKGR 才算）
  }
  memset(&C, 0, sizeof(C));
  C.hAdapter = O.hAdapter;
  D3DKMTCloseAdapter(&C);
}

// EnumAdapters3（含 compute-only / display-only：板上是 MCDM，不在 EnumAdapters2 的缺省枚举里，开发板实测）→ 失败退回 EnumAdapters2。
// 返回 0 = 成功（*Arr 调用方 free，各 hAdapter 调用方关）
static NTSTATUS
EnumAdapters (D3DKMT_ADAPTERINFO **Arr, ULONG *Count, const char **Via)
{
  typedef NTSTATUS (APIENTRY *PFN_EnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);
  PFN_EnumAdapters3    Enum3 = (PFN_EnumAdapters3)(void *)GetProcAddress(GetModuleHandleA("gdi32.dll"), "D3DKMTEnumAdapters3");
  D3DKMT_ADAPTERINFO  *A;
  NTSTATUS             Nt;

  *Arr = NULL;
  *Count = 0;
  if (Enum3 != NULL) {
    D3DKMT_ENUMADAPTERS3 E3;

    memset(&E3, 0, sizeof(E3));
    E3.Filter.IncludeComputeOnly = 1;
    E3.Filter.IncludeDisplayOnly = 1;
    Nt = Enum3(&E3);
    if ((Nt == 0 || Nt == (NTSTATUS)0xC0000023L || Nt == (NTSTATUS)0x80000005L) && E3.NumAdapters != 0) {
      A = (D3DKMT_ADAPTERINFO *)calloc(E3.NumAdapters, sizeof(*A));
      if (A == NULL) {
        return (NTSTATUS)0xC000009AL;
      }
      E3.pAdapters = A;
      Nt = Enum3(&E3);
      if (Nt == 0) {
        *Arr = A;
        *Count = E3.NumAdapters;
        *Via = "EnumAdapters3(computeonly+displayonly)";
        return 0;
      }
      free(A);
    }
  }
  {
    D3DKMT_ENUMADAPTERS2 E;

    memset(&E, 0, sizeof(E));
    Nt = D3DKMTEnumAdapters2(&E);
    if ((Nt != 0 && Nt != (NTSTATUS)0xC0000023L && Nt != (NTSTATUS)0x80000005L) || E.NumAdapters == 0) {
      return Nt;
    }
    A = (D3DKMT_ADAPTERINFO *)calloc(E.NumAdapters, sizeof(*A));
    if (A == NULL) {
      return (NTSTATUS)0xC000009AL;
    }
    E.pAdapters = A;
    Nt = D3DKMTEnumAdapters2(&E);
    if (Nt != 0) {
      free(A);
      return Nt;
    }
    *Arr = A;
    *Count = E.NumAdapters;
    *Via = "EnumAdapters2(default)";
    return 0;
  }
}

static void
PrintAdapter (ULONG Index, const AINFO *Ai)
{
  Info(KS_N_PLAN, "step=adapter index=%lu luid=%s open_nt=%s type_nt=%s render=%u display=%u computeonly=%u soft=%u desc=\"%s\" "
       "priv_nt=%s ours=%d ours_display=%d how=%s", (unsigned long)Index, LuidStr(Ai->Luid), Ktx(Ai->NtOpen), Ktx(Ai->NtType),
       Ai->Type.RenderSupported, Ai->Type.DisplaySupported, Ai->Type.ComputeOnly, Ai->Type.SoftwareDevice, Ai->Desc,
       Ktx(Ai->NtPriv), Ai->Ours, Ai->OursDisplay, Ai->How);
}

// "0x1234567812345678" / "1234" / "0x1:0x2C1C"（kmtprobe ParseLuid）
static int
ParseLuid (const char *S, LUID *Out)
{
  unsigned long long Hi = 0, Lo = 0;
  const char        *Colon = strchr(S, ':');
  char              *End;

  if (Colon != NULL) {
    char Head[64];

    if ((size_t)(Colon - S) >= sizeof(Head) || Colon == S) {
      return 0;
    }
    memcpy(Head, S, (size_t)(Colon - S));
    Head[Colon - S] = '\0';
    Hi = strtoull(Head, &End, 16);
    if (*End != '\0') {
      return 0;
    }
    Lo = strtoull(Colon + 1, &End, 16);
    if (*End != '\0' || Colon[1] == '\0') {
      return 0;
    }
  } else {
    unsigned long long V = strtoull(S, &End, 16);

    if (*End != '\0' || End == S) {
      return 0;
    }
    Hi = V >> 32;
    Lo = V & 0xFFFFFFFFull;
  }
  Out->HighPart = (LONG)(ULONG)Hi;
  Out->LowPart = (ULONG)Lo;
  return 1;
}

// 解析目标：1 = 有目标（*Luid、*Ours）；0 = 失败（FAIL 已记）；2 = 自动路径没找到本驱动（INFO 结束）
static int
AcquireTarget (LUID *Luid, int *Ours)
{
  D3DKMT_ADAPTERINFO *Arr = NULL;
  AINFO              *Infos;
  ULONG               N = 0, I;
  const char         *Via = "";
  NTSTATUS            Nt;
  int                 Found = -1, Pass;
  ULONG               Skipped = 0;

  if (g_adapterArg[0] != '\0') {
    AINFO Ai;

    if (!ParseLuid(g_adapterArg, Luid)) {
      Fail(KS_N_PLAN, "step=adapter arg=\"%s\" note=bad -Adapter value (hex luid or high:low)", g_adapterArg);
      return 0;
    }
    QueryAdapter(*Luid, &Ai);
    if (Ai.NtOpen != 0) {
      Fail(KS_N_PLAN, "step=adapter mode=manual luid=%s open_nt=%s note=OpenAdapterFromLuid failed for -Adapter", LuidStr(*Luid),
           Ktx(Ai.NtOpen));
      return 0;
    }
    PrintAdapter(0, &Ai);
    *Ours = Ai.Ours;
    Info(KS_N_PLAN, "step=adapter mode=manual luid=%s ours=%d how=%s desc=\"%s\"", LuidStr(*Luid), Ai.Ours, Ai.How, Ai.Desc);
    return 1;
  }
  Nt = EnumAdapters(&Arr, &N, &Via);
  if (Nt != 0) {
    Fail(KS_N_PLAN, "step=enum_adapters nt=%s", Ktx(Nt));
    return 0;
  }
  Infos = (AINFO *)calloc(N != 0 ? N : 1, sizeof(*Infos));
  if (Infos == NULL) {
    free(Arr);
    Fail(KS_N_PLAN, "step=enum_adapters note=out of memory");
    return 0;
  }
  for (I = 0; I < N; I++) {
    D3DKMT_CLOSEADAPTER C;

    QueryAdapter(Arr[I].AdapterLuid, &Infos[I]);
    memset(&C, 0, sizeof(C));
    C.hAdapter = Arr[I].hAdapter;           // 枚举给的是已打开的句柄：逐个关掉
    D3DKMTCloseAdapter(&C);
    Skipped += (Infos[I].Ours && !IsRenderPick(&Infos[I])) ? 1u : 0u;
  }
  free(Arr);
  // 两趟：先 qai-magic，再 desc-match；只在渲染适配器里选（IsRenderPick）
  for (Pass = 0; Pass < 2 && Found < 0; Pass++) {
    for (I = 0; I < N && Found < 0; I++) {
      if (IsRenderPick(&Infos[I]) && (Pass == 1 || strcmp(Infos[I].How, "qai-magic") == 0)) {
        Found = (int)I;
      }
    }
  }
  Info(KS_N_PLAN, "step=enum_adapters via=%s count=%lu skipped_nonrender=%lu", Via, (unsigned long)N, (unsigned long)Skipped);
  if (Found < 0) {
    for (I = 0; I < N; I++) {
      PrintAdapter(I, &Infos[I]);
    }
    Info(KS_N_PLAN, "step=adapter adapter=none note=no RK3588/Mali (rk3588gpu) render adapter on this machine (display-only / "
         "software ones are skipped); pass -Adapter <luid> to target one explicitly");
    free(Infos);
    return 2;
  }
  for (I = 0; I < N; I++) {
    if (Infos[I].Ours && !IsRenderPick(&Infos[I])) {
      PrintAdapter(I, &Infos[I]);           // 跳过的同族适配器（display-only / 软件）也打一行，便于对照
    }
  }
  *Luid = Infos[Found].Luid;
  *Ours = 1;
  PrintAdapter((ULONG)Found, &Infos[Found]);
  Info(KS_N_PLAN, "step=adapter mode=auto luid=%s how=%s", LuidStr(*Luid), Infos[Found].How);
  free(Infos);
  return 1;
}

// ---- Escape（共享头 §1 信封；本工具只发两个 Level 0 渲染级码：0xC00 INPLACE、0xE01 第 0 段风格；kmtprobe EscAlloc/EscSend 的子集）

// 填信封 → D3DKMTEscape(DRIVERPRIVATE, hDevice, HardwareAccess = 0)。hContext：0 = 不带（现行 0xC00/0xE01 调用点全部如此）；
// 非 0 = D3DKMT 侧上下文句柄，dxgkrnl 换算成驱动句柄再进 DDI（0xC0A 按它定位组）。返回通道 NTSTATUS；
// 为 0 时 *Status = 信封 status。0xCC0 ENGINE_CTL 要 Level 2（HardwareAccess = 1），走下面的 EscSendL2。
static NTSTATUS
EscSendCtx (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hContext, uint32_t Code, uint32_t ArgsSize,
            void *Buf, uint32_t Total, int32_t *Status)
{
  rkgpu_esc_hdr *H = (rkgpu_esc_hdr *)Buf;
  D3DKMT_ESCAPE  E;
  NTSTATUS       Nt;

  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->args_size = ArgsSize;
  H->status = 0;
  H->code = Code;
  H->user_tag = 0x4B4D534Bull ^ Code;        // 'KSMK' ^ code，工具私用（内核原样回写）
  memset(&E, 0, sizeof(E));
  E.hAdapter = hAdapter;
  E.hDevice = hDevice;
  E.hContext = hContext;
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.HardwareAccess = 0;                // 除 0xCC0（Level 2，走 EscSendL2）外本工具发的码都是 Level 0
  E.pPrivateDriverData = Buf;
  E.PrivateDriverDataSize = Total;
  Nt = D3DKMTEscape(&E);
  *Status = (Nt == 0) ? H->status : 0;
  return Nt;
}

// Level 2 版（0xCC0 ENGINE_CTL 的码表属性是 ADMIN | LEVEL2；LEVEL2 = 调用方必须按 HardwareAccess = 1 发，
// 驱动按属性位校验）。调用方还须以管理员跑（ADMIN 位在 CreateDevice 时记下，分发层核）。其余同 EscSend。
static NTSTATUS
EscSendL2 (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t Code, uint32_t ArgsSize, void *Buf, uint32_t Total,
           int32_t *Status)
{
  rkgpu_esc_hdr *H = (rkgpu_esc_hdr *)Buf;
  D3DKMT_ESCAPE  E;
  NTSTATUS       Nt;

  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->args_size = ArgsSize;
  H->status = 0;
  H->code = Code;
  H->user_tag = 0x4B4D534Bull ^ Code;
  memset(&E, 0, sizeof(E));
  E.hAdapter = hAdapter;
  E.hDevice = hDevice;
  E.hContext = 0;
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.HardwareAccess = 1;                // Level 2（0xCC0 码表行 RKGPU_ESCF_LEVEL2）
  E.pPrivateDriverData = Buf;
  E.PrivateDriverDataSize = Total;
  Nt = D3DKMTEscape(&E);
  *Status = (Nt == 0) ? H->status : 0;
  return Nt;
}

static NTSTATUS
EscSend (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t Code, uint32_t ArgsSize, void *Buf, uint32_t Total,
         int32_t *Status)
{
  return EscSendCtx(hAdapter, hDevice, 0, Code, ArgsSize, Buf, Total, Status);
}

// 0xC00 PANTHOR_DEV_QUERY(GPU_INFO)：INPLACE，参数结构 16 B 在偏移 32，输出区放在偏移 48（>= 32 + args_size、8 对齐；
// pointer = 缓冲内偏移，共享头 §1/§5、驱动 uapi 的 pointer 字段；内核 UreqSetObj 写入该字段）。返回 1 = 拿到
static int
QueryGpuInfo (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, struct rkgpu_panthor_gpu_info *Gi, NTSTATUS *Nt, int32_t *St)
{
  enum { OFF = RKGPU_ESC_ARGS_OFFSET + (uint32_t)sizeof(struct rkgpu_panthor_dev_query),
         TOTAL = OFF + (uint32_t)sizeof(struct rkgpu_panthor_gpu_info) };
  uint64_t                        Buf[(TOTAL + 7) / 8];
  struct rkgpu_panthor_dev_query  Q;

  memset(Buf, 0, sizeof(Buf));
  memset(&Q, 0, sizeof(Q));
  Q.type = RKGPU_PANTHOR_DEV_QUERY_GPU_INFO;
  Q.size = (uint32_t)sizeof(*Gi);
  Q.pointer = OFF;
  memcpy((uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET, &Q, sizeof(Q));
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_PANTHOR_DEV_QUERY, (uint32_t)sizeof(Q), Buf, (uint32_t)sizeof(Buf), St);
  if (*Nt != 0 || *St != 0) {
    return 0;
  }
  memcpy(Gi, (const uint8_t *)Buf + OFF, sizeof(*Gi));
  return 1;
}

// 0xE01 DIAG_COUNTERS：第 0 段风格，无入参（args_size = 0），出参 rkgpu_diag_counters 从偏移 32 写起（共享头 §6）。返回 1 = 拿到
static int
CountersSnap (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, rkgpu_diag_counters *C, NTSTATUS *Nt, int32_t *St)
{
  uint64_t Buf[(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_diag_counters) + 7) / 8];

  memset(Buf, 0, sizeof(Buf));
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_DIAG_COUNTERS, 0, Buf, (uint32_t)sizeof(Buf), St);
  if (*Nt != 0 || *St != 0) {
    return 0;
  }
  memcpy(C, (const uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*C));
  return C->magic == RKGPU_DIAG_MAGIC && C->size == (uint32_t)sizeof(*C);
}

// 0xC00 PANTHOR_DEV_QUERY(CSIF_INFO)——cs_slot_count = 每组 CS 槽数上限，-Queues 超过它时 KMD 应拒（12 第 12.2 节第
// 7 条，group.c 的 CS 槽上限）。板上实测值就从这行看（G610 不是 8）。返回 1 = 拿到
static int
QueryCsif (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, struct rkgpu_panthor_csif_info *Ci, NTSTATUS *Nt, int32_t *St)
{
  enum { OFF = RKGPU_ESC_ARGS_OFFSET + (uint32_t)sizeof(struct rkgpu_panthor_dev_query),
         TOTAL = OFF + (uint32_t)sizeof(struct rkgpu_panthor_csif_info) };
  uint64_t                        Buf[(TOTAL + 7) / 8];
  struct rkgpu_panthor_dev_query  Q;

  memset(Buf, 0, sizeof(Buf));
  memset(&Q, 0, sizeof(Q));
  Q.type = RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO;
  Q.size = (uint32_t)sizeof(*Ci);
  Q.pointer = OFF;
  memcpy((uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET, &Q, sizeof(Q));
  *Nt = EscSend(hAdapter, hDevice, RKGPU_ESC_PANTHOR_DEV_QUERY, (uint32_t)sizeof(Q), Buf, (uint32_t)sizeof(Buf), St);
  if (*Nt != 0 || *St != 0) {
    return 0;
  }
  memcpy(Ci, (const uint8_t *)Buf + OFF, sizeof(*Ci));
  return 1;
}

// ---- CS 流 ------------------------------------------------------------------------------------------------------------
// 早先板上跑过的 24 B 流（CS_MOV48 / CS_SYNC_ADD64 两条；
// "加 1 读回 1、1000/1000"，开发板实测）。字段位置对 mesa
// src/panfrost/genxml/v10.xml（mesa 树 mesa/src/mesa-26.0.8/），驱动现成指令族对 driver/jobseq.c：
//   [0] MOVE48 r0:r1 ← D：v10.xml:561-565（Immediate [47:0]、Destination [55:48]、opcode 1 = :511）
//       = jobseq.c 的 MOV48 写法 "(1ull << 56) | (reg << 48) | imm"。
//   [1] MOVE48 r2:r3 ← 1：同上 = jobseq.c 的 MOV48 立即数编码 "MOV48 rX+2, #1"。
//   [2] SYNC_ADD64 [r0:r1] += r2:r3：v10.xml:824-834（Error propagate [0] = 1、Scope [2:1] = 0 System（:500-503）、
//       Wait mask [31:16] = 0、Data [39:32] = 2、Address [47:40] = 0、Signal slot [51:48] = 0、opcode 51 = :546）
//       = jobseq.c 的 CALL 编码 "(51ull << 56) | (0ull << 48) | (addr << 40) | (val << 32) | (0 << 16) | 1"。
//       wait_mask = 0 → 同步执行（mesa genxml/cs_builder.h）；iter status 写 [addr + 8]（v10.xml:825）。
//   PC 上已用 mesa 生成的 v10_pack.h（mesa/build/x64/src/panfrost/genxml）打包同样字段逐字比对一致（19b §3.2）。
//   寄存器 r0..r3：KMD 作业序列用 r92..r95（cs_reg 96 − unpreserved 4，见 driver/jobseq.c）。
//   CS 页可缓存：LatestFlush = 0 时 KMD 在 CALL 前的 FLUSH_CACHE2.clean_inv_all 必然执行（jobseq.c 的 FLUSH_CACHE2；panvk 也用 flush id 0
//   强制冲，panvk 的 flush 用法）。数据页 UNCACHED：GPU 写直达内存，CPU 用 Lock2（WC）读，不必冲缓存（18c §8.2）。

// 只装 48 位、零扩展到寄存器对：Imm ≥ 2^48 时高 16 位会丢（开发板上出现过），这类常量用下面的 CsMove64
static uint64_t
CsMove48 (unsigned Reg, uint64_t Imm)
{
  return ((uint64_t)CS_OP_MOVE48 << 56) | ((uint64_t)(Reg & 0xFFu) << 48) | (Imm & 0x0000FFFFFFFFFFFFull);
}

// MOVE32 Reg ← Imm（32 位寄存器；v10.xml:567-571：Immediate [31:0]、Destination [55:48]、opcode 2 = :512）
// = driver/jobseq.c 的 "MOV32 rX+2"。
static uint64_t
CsMove32 (unsigned Reg, uint32_t Imm)
{
  return ((uint64_t)CS_OP_MOVE32 << 56) | ((uint64_t)(Reg & 0xFFu) << 48) | (uint64_t)Imm;
}

// 把 64 位常量装进寄存器对 Reg:Reg+1，写进 W[]，返回写了几条（1 或 2）。MOVE48 只装 48 位、零扩展
// （v10.xml:561-565），≥ 2^48 的常量会丢高 16 位——.2333 板上 -Share 的结果 / 父再提交槽正是这样错的。照 mesa
// genxml/cs_builder.h cs_move64_to：< 2^48 仍一条 MOVE48（与 CsMove48 逐位相同），否则 MOVE32 Reg ← 低 32 位、
// MOVE32 Reg+1 ← 高 32 位。其它模式的立即数（GPU VA ≤ 48 位、小计数）都 < 2^48，不走这里，编码不变。
static unsigned
CsMove64 (uint64_t *W, unsigned Reg, uint64_t Imm)
{
  if (Imm < (1ull << 48)) {
    W[0] = CsMove48(Reg, Imm);
    return 1u;
  }
  W[0] = CsMove32(Reg, (uint32_t)Imm);
  W[1] = CsMove32(Reg + 1u, (uint32_t)(Imm >> 32));
  return 2u;
}

static uint64_t
CsSyncAdd64 (unsigned AddrReg, unsigned ValReg)
{
  return ((uint64_t)CS_OP_SYNC_ADD64 << 56) |
         (0ull << 48) |                                  // signal slot 0（同步时忽略）
         ((uint64_t)(AddrReg & 0xFFu) << 40) |
         ((uint64_t)(ValReg & 0xFFu) << 32) |
         (0ull << 16) |                                  // wait mask 0 = 同步
         (0ull << 1) |                                   // scope = System（v10.xml:501）
         1ull;                                           // error propagate（同 jobseq.c 的 CALL 编码）
}

// SYNC_WAIT64 [AddrReg] >= ValReg（Condition = Gequal）。字段：v10.xml:847-853——Error reject [0]、Condition [31:28]、
// Data（值寄存器）[39:32]、Address（地址寄存器）[47:40]、opcode 53 [63:56]（v10.xml:548）；Gequal = 5 见 v10.xml:466-474。
// driver/jobseq.c 不发这条指令（KMD 序列用 WAIT(all) 等计分板，不发内存栅栏等待），三方比对只剩 mesa genxml 一方 + 字段
// 定义，没有驱动侧的现成编码可对——板上第一次跑就是本工具的编码验证（这就是 -Hang 有"等待正常返回且 < 1 s → FAIL"判据
// 的原因：编码被固件拒会立刻 CS fatal 杀组，作业带错完成，等待很快正常返回）。
// Error reject = 0：出错不提前退出这条指令，就让等待挂住（等 VidSch TDR）。
static uint64_t
CsSyncWait64Ge (unsigned AddrReg, unsigned ValReg)
{
  return ((uint64_t)CS_OP_SYNC_WAIT64 << 56) |
         ((uint64_t)(AddrReg & 0xFFu) << 40) |
         ((uint64_t)(ValReg & 0xFFu) << 32) |
         ((uint64_t)KS_CS_COND_GEQUAL << 28);
}

// CALL 目标寄存器对 Reg:Reg+1、长度寄存器 LenReg。字段照 driver/jobseq.c 的环序言 CALL：
// (32 << 56) | (AddrReg << 40) | (ValReg << 32)
static uint64_t
CsCall (unsigned Reg, unsigned LenReg)
{
  return ((uint64_t)CS_OP_CALL << 56) | ((uint64_t)(Reg & 0xFFu) << 40) | ((uint64_t)(LenReg & 0xFFu) << 32);
}

static void
CsBuild (uint64_t Cs[KS_CS_WORDS], uint64_t DataVa)
{
  Cs[0] = CsMove48(KS_REG_ADDR, DataVa);
  Cs[1] = CsMove48(KS_REG_VAL, 1ull);
  Cs[2] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
}

// 观察链的流（仍是 3 × 8 B = 24 B）：
//   -Fault：MOVE48 r0 ← BAD（= D + 1 MiB，无映射）、MOVE48 r2 ← 1、SYNC_ADD64 [r0] += r2 —— SYNC_ADD64 与正常链逐位相同，
//           只有 r0 的内容换成 BAD，编码风险为零；预期 MMU 页错误。
//   -Hang ：MOVE48 r0 ← D、MOVE48 r2 ← 0x1000、SYNC_WAIT64 [r0] >= r2 —— D 已清 0 且无人再写，等待永远不满足；预期挂住
//           到 VidSch TDR（TdrDelay 2 s）。
static void
CsBuildObs (uint64_t Cs[KS_CS_WORDS], int Fault, uint64_t DataVa)
{
  if (Fault) {
    Cs[0] = CsMove48(KS_REG_ADDR, DataVa + KS_FAULT_VA_OFF);
    Cs[1] = CsMove48(KS_REG_VAL, 1ull);
    Cs[2] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
  } else {
    Cs[0] = CsMove48(KS_REG_ADDR, DataVa);
    Cs[1] = CsMove48(KS_REG_VAL, KS_HANG_WAIT_VALUE);
    Cs[2] = CsSyncWait64Ge(KS_REG_ADDR, KS_REG_VAL);
  }
}

static void
CsPrint (const uint64_t Cs[KS_CS_WORDS], uint64_t CsVa)
{
  unsigned I;

  for (I = 0; I < KS_CS_WORDS; I++) {
    uint64_t W = Cs[I];
    unsigned Op = (unsigned)(W >> 56);

    if (Op == CS_OP_MOVE48) {
      Info(KS_N_LOCK, "step=cs_instr i=%u gpu_va=0x%llX word=0x%016llX op=%u(MOVE48) dst=r%u:r%u imm=0x%012llX", I,
           (unsigned long long)(CsVa + 8ull * I), (unsigned long long)W, Op, (unsigned)((W >> 48) & 0xFF),
           (unsigned)((W >> 48) & 0xFF) + 1u, (unsigned long long)(W & 0x0000FFFFFFFFFFFFull));
    } else if (Op == CS_OP_SYNC_WAIT64) {
      Info(KS_N_LOCK, "step=cs_instr i=%u gpu_va=0x%llX word=0x%016llX op=%u(SYNC_WAIT64) addr=r%u:r%u data=r%u:r%u cond=%u(gequal) "
           "error_reject=%u", I, (unsigned long long)(CsVa + 8ull * I), (unsigned long long)W, Op,
           (unsigned)((W >> 40) & 0xFF), (unsigned)((W >> 40) & 0xFF) + 1u, (unsigned)((W >> 32) & 0xFF),
           (unsigned)((W >> 32) & 0xFF) + 1u, (unsigned)((W >> 28) & 0xF), (unsigned)(W & 1));
    } else {
      Info(KS_N_LOCK, "step=cs_instr i=%u gpu_va=0x%llX word=0x%016llX op=%u(SYNC_ADD64) addr=r%u:r%u data=r%u:r%u slot=%u "
           "wait=0x%04X scope=%u(system) propagate=%u", I, (unsigned long long)(CsVa + 8ull * I), (unsigned long long)W, Op,
           (unsigned)((W >> 40) & 0xFF), (unsigned)((W >> 40) & 0xFF) + 1u, (unsigned)((W >> 32) & 0xFF),
           (unsigned)((W >> 32) & 0xFF) + 1u, (unsigned)((W >> 48) & 0xF), (unsigned)((W >> 16) & 0xFFFF),
           (unsigned)((W >> 1) & 3), (unsigned)(W & 1));
    }
  }
}

// ---- 链 ---------------------------------------------------------------------------------------------------------------

typedef struct KSALLOC {
  const char            *Name;      // "cs" / "data" / "mapat"
  uint16_t               PrivFlags; // RKG_ALLOC_PRIV_F_*
  uint64_t               DrvProt;   // MapGpuVirtualAddress.DriverProtection（RKG_PROT_*）
  RKG_ALLOC_PRIV2        Priv;
  D3DKMT_HANDLE          h;
  D3DKMT_HANDLE          hRes;      // 所属 D3DKMT 资源句柄（-Share 的建侧/开侧；非 0 时 Teardown 按资源销毁）
  D3DGPU_VIRTUAL_ADDRESS Va;
  int                    Mapped;
  D3DGPU_VIRTUAL_ADDRESS Va2;       // -DualMap 的第二个 VA（同一 allocation；拆除时两个都 Free）
  int                    Mapped2;
} KSALLOC;

// 每上下文的状态（单上下文就是 K=1 的特例，走同一条代码路径）
typedef struct KSCTX {
  D3DKMT_HANDLE    hContext;    // CreateContextVirtual（各自 RKG_CTX_PRIV，QueueCount 1）
  D3DKMT_HANDLE    hHwContext;  // CreateHwContext（普通链为 0）
  D3DKMT_HANDLE    hHwQueue;    // CreateHwQueue（普通链为 0）
  D3DKMT_HANDLE    hFence;      // monitored fence（NoGPUAccess）；硬件队列时是系统给的进度栅栏
  volatile UINT64 *FenceCpu;    // fence 的 CPU 映射值
  int              HwFence;     // 1 = hFence 随 DestroyHwQueue 回收，不单独 DestroySynchronizationObject
  D3DKMT_HANDLE    hHwqFence;   // 门开时缺省各模式经硬件队列提交，等的是这条队列的进度栅栏（门关为 0）
  volatile UINT64 *HwqFenceCpu; // 进度栅栏的 CPU 映射值（与 hFence 的监视栅栏分开：辅助模式仍自己 signal 监视栅栏）
  uint64_t         Cs[KS_CS_WORDS];   // 该上下文的 24 B（[0] 的 imm = D + 64·k）
  uint64_t         CsVa;        // CS 页 VA + 64·k（64 B 对齐）
  uint64_t         DataVa;      // D + 64·k
  UINT64           FenceTarget; // 实际 signal 到的最后一个值（= 成功轮数；提前停时 < N）
  unsigned         SubmitsOk;   // dxgkrnl 收下的 SubmitCommand 次数
  int              WaitOk;      // 等到且 fence_now == Target 且 Target == N
  int              DataOk;      // [D+64k] == N 且 status == 0
} KSCTX;

typedef struct SMOKE {
  LUID                   Luid;
  int                    Ours;
  D3DKMT_HANDLE          hAdapter, hDevice, hQueue, hQueueSync;
  D3DKMT_HANDLE          hDevice2;   // -FatalPreempt：肇事上下文 0 单独所在的设备（CtxDevice）；其余模式为 0
  KSCTX                  C[KS_MAX_CONTEXTS];
  unsigned               K;          // 实际上下文数（建组被拒时会缩小）
  unsigned               N;          // 每上下文提交次数
  int                    KReduced;   // 有上下文建组被拒（RESULT 记 INFO）
  unsigned               Q;          // -Queues（每上下文队列数；> 1 时固定单上下文）
  int                    QRejected;  // QueueCount 被 KMD 拒（cs_slot_count 上限 / 旧驱动）→ RESULT 记 INFO
  unsigned               DataIdx;    // 数据页分配下标（1；-MapAt 时 2。0 = 缺省，按 1 处理）
  uint64_t               DataWriteVa;// 流的目标 VA（= 数据页 VA；-DualMap 时 = 第二个 VA）
  int                    HwqCapsOk;   // WDDM_2_7_CAPS 查询是否成功（缺省各模式与 -hwqueue 都在建上下文之前读一次）
  unsigned long          HwqCapsRaw;  // 同一查询的原值，按位取 HwSchSupported=bit0、HwSchEnabled=bit1
  int                    HwqPath;     // 1 = 本次走硬件队列（系统对这块适配器打开了硬件调度）；0 = 软件提交链
  volatile UINT64       *QueueFenceCpu;
  KSALLOC                A[3];      // [0] = CS 流页，[1] = 数据页，[2] = -MapAt 的 2 页分配（只映第 2 页）
  uint64_t               ShaderPresent, TilerPresent;
  int                    HaveBefore;
  rkgpu_diag_counters    Before;
  ULONGLONG              SubmitT0;   // 观察链从 SubmitCommand 起计时（-Hang 打出的 submit_to_wait_ms = 实测 TDR 时延）
  int                    ObsVerdict; // 0 = 没观察到（RESULT INFO），1 = fault/hang_observed（RESULT PASS）
  char                   ObsNote[48];// 没观察到时的 RESULT note（fault_not_reported / tdr_not_seen / …）
  unsigned               ResubSlot;  // -Resubmit 的预写槽（K=1 → KS_RESUB_SLOT；hang_multi → K 避开无辜 1；建页时定死）
} SMOKE;

static NTSTATUS RelWrite(SMOKE *S, UINT64 V);   // 放行字写数据页（定义在 LockRw 之后；Teardown 补放行要用）

// 缺省各模式建上下文、提交与等待走哪条路（ChainPath 的取值）
#define KS_PATH_SOFTWARE 0
#define KS_PATH_HWQUEUE  1

// 本次运行该等哪一条栅栏：门开时等硬件队列的进度栅栏（提交时给的 HwQueueProgressFenceId 由驱动在跑完时写进去），
// 门关时等每上下文的监视栅栏。步 14 的等待与观察链（-Fault / -Hang）的等待都从这里取，两处口径只有一份。
static D3DKMT_HANDLE
WaitSyncOf (const SMOKE *S, unsigned K)
{
  return (S->HwqPath == KS_PATH_HWQUEUE) ? S->C[K].hHwqFence : S->C[K].hFence;
}

static volatile UINT64 *
WaitCpuOf (const SMOKE *S, unsigned K)
{
  return (S->HwqPath == KS_PATH_HWQUEUE) ? S->C[K].HwqFenceCpu : S->C[K].FenceCpu;
}

// 上下文 K 与它的监视栅栏建在哪个设备上。-FatalPreempt 的肇事上下文 0 单独一个设备：杀组上报之后（软件调度
// DMA_PAGE_FAULTED、硬件调度 GPU_ENGINE_TIMEOUT）系统把出错作业所属的设备置错，竞争上下文 1、分配、分页队列、
// 放行字与 0xE01 快照都留在 S->hDevice 上，不跟着被置错。其余模式恒为 S->hDevice。
static D3DKMT_HANDLE
CtxDevice (const SMOKE *S, unsigned K)
{
  return (K == 0 && S->hDevice2 != 0) ? S->hDevice2 : S->hDevice;
}

// RKG_ALLOC_PRIV2（共享头 §13，48 B，Version 2；kmtprobe AllocPrivFill 同填法）。Alignment 0 = 4 KiB；-MapAt 的
// 第 3 个分配 Size = 2 × KS_PAGE（只映第 2 页）
static void
AllocPrivFill (RKG_ALLOC_PRIV2 *P, uint16_t Flags, unsigned Index, uint32_t Size)
{
  memset(P, 0, sizeof(*P));
  P->Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P->Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P->Base.Flags = Flags;
  P->Base.BoFlags = 0;
  P->Base.ExclusiveVmSeq = 0;
  P->Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | 0x534D0000u | Index;   // 'SM' + 序号（仅诊断）
  P->Size = Size;
  P->Alignment = 0;
  P->Reserved = 0;
}

// RKG_CTX_PRIV（共享头 §9，104 B）：18c §8.1 #9 的取值——GroupPriority MEDIUM、mask = present、Max* = popcount；
// Queues[0..K) = {Priority 0, RingSize 4 KiB}（K = -Queues，不再固定 1）
static void
CtxPrivFill (RKG_CTX_PRIV *P, uint64_t ShaderPresent, uint64_t TilerPresent, unsigned Queues)
{
  unsigned i;

  memset(P, 0, sizeof(*P));
  P->Magic = RKG_CTX_PRIV_MAGIC;
  P->Version = (uint16_t)RKG_CTX_PRIV_VERSION;
  P->Flags = 0;                                          // UMD 恒 0
  P->GroupPriority = (uint8_t)g_priority;                    // -Priority（缺省 MEDIUM）
  P->MaxCompute = (uint8_t)Popcount64(ShaderPresent);
  P->MaxFragment = (uint8_t)Popcount64(ShaderPresent);
  P->MaxTiler = (uint8_t)Popcount64(TilerPresent);
  P->QueueCount = (uint8_t)Queues;
  P->ComputeMask = ShaderPresent;
  P->FragmentMask = ShaderPresent;
  P->TilerMask = TilerPresent;
  for (i = 0; i < Queues && i < 8u; i++) {
    P->Queues[i].Priority = 0;
    P->Queues[i].RingSize = KS_RING_SIZE;
  }
}

// -Queues 的一次多队列提交（板上要回答：一次提交能否携带多条流）：QueueCount = K，Queues[i] = 队列 i 的独立流——CS 页内按 64 B 分段
//（StreamAddr 64 B 对齐，ddi.c 提交侧核），段内 24 B；LatestFlush 0、做法 A 的 FenceGpuVa/FenceValue 恒 0
static void
SubPrivFillQ (RKG_SUB_PRIV *P, unsigned Q, uint64_t CsBaseVa)
{
  unsigned i;

  memset(P, 0, sizeof(*P));
  P->Magic = RKG_SUB_PRIV_MAGIC;
  P->Version = (uint16_t)RKG_SUB_PRIV_VERSION;
  P->Flags = 0;
  P->QueueCount = Q;
  for (i = 0; i < Q && i < 8u; i++) {
    P->Queues[i].QueueIndex = (uint8_t)i;
    P->Queues[i].LatestFlush = 0;
    P->Queues[i].StreamAddr = CsBaseVa + (uint64_t)i * KS_CTX_STRIDE;
    P->Queues[i].StreamSize = KS_CS_WORDS * 8u;
    P->Queues[i].FenceGpuVa = 0;
    P->Queues[i].FenceValue = 0;
  }
}

// RKG_SUB_PRIV（共享头 §10，336 B，整块传）：QueueCount 1，Queues[0] = CS 流；LatestFlush 0；FenceGpuVa/FenceValue 0（做法 A）
static void
SubPrivFill (RKG_SUB_PRIV *P, uint64_t StreamVa, uint32_t StreamBytes)
{
  memset(P, 0, sizeof(*P));
  P->Magic = RKG_SUB_PRIV_MAGIC;
  P->Version = (uint16_t)RKG_SUB_PRIV_VERSION;
  P->Flags = 0;
  P->QueueCount = 1;
  P->Queues[0].QueueIndex = 0;
  P->Queues[0].LatestFlush = 0;
  P->Queues[0].StreamAddr = StreamVa;
  P->Queues[0].StreamSize = StreamBytes;
  P->Queues[0].FenceGpuVa = 0;
  P->Queues[0].FenceValue = 0;
}

// CreateHwQueue 的驱动私有数据。RingSize 与普通链一致；Priority 是 CS 队列内优先级，不是上下文档位。
static void
HwqPrivFill (RKG_HWQ_PRIV *P)
{
  memset(P, 0, sizeof(*P));
  P->Magic = RKG_HWQ_PRIV_MAGIC;
  P->Version = (uint16_t)RKG_HWQ_PRIV_VERSION;
  P->Priority = 0;
  P->RingSize = KS_RING_SIZE;
}

// 在一个上下文上建硬件队列，把队列句柄、进度栅栏句柄与栅栏的 CPU 映射记进该上下文。-hwqueue 与门开时的缺省各模式
// 都调这一处，建法与记法只有一份。句柄与地址一律先记下（含失败的情形），拆除时按句柄回收；*OutBad = 回成功但出参
// 不合格（队列句柄、进度栅栏句柄或栅栏 CPU 地址为空），由调用方连同状态码交给准入判定。Out 可给 NULL，给了就带上
// 系统的出参（-hwqueue 的建队列行要打进度栅栏的 GPU 地址）。
static NTSTATUS
HwqCreateOnCtx (SMOKE *S, unsigned K, D3DKMT_CREATEHWQUEUE *Out, int *OutBad)
{
  D3DKMT_CREATEHWQUEUE Cq;
  RKG_HWQ_PRIV         Qp;
  NTSTATUS             Nt;

  HwqPrivFill(&Qp);
  memset(&Cq, 0, sizeof(Cq));
  Cq.hHwContext = S->C[K].hContext;
  Cq.pPrivateDriverData = &Qp;
  Cq.PrivateDriverDataSize = (UINT)sizeof(Qp);
  Nt = D3DKMTCreateHwQueue(&Cq);
  S->C[K].hHwQueue = Cq.hHwQueue;
  S->C[K].hHwqFence = Cq.hHwQueueProgressFence;
  S->C[K].HwqFenceCpu = (volatile UINT64 *)Cq.HwQueueProgressFenceCPUVirtualAddress;
  *OutBad = (Cq.hHwQueue == 0 || Cq.hHwQueueProgressFence == 0 || Cq.HwQueueProgressFenceCPUVirtualAddress == NULL) ? 1 : 0;
  if (Out != NULL) {
    *Out = Cq;
  }
  return Nt;
}

// -hwqueue 的准入判定。Stage 0 = 能力查询之后，1 = 建上下文（D3DKMTCreateContextVirtual 带 HwQueueSupported），
// 2 = D3DKMTCreateHwQueue；CapsOk/Supported/Enabled 是 WDDM_2_7_CAPS 查询的结果，Ok 是该步本身是否成功。规则：
// 只有能力成功报 HwSchSupported=0 或 HwSchEnabled=0 才跳过（退出码 2）；能力报 1 却建不出上下文/队列记 FAIL，不记跳过。
// 能力查询失败时无法证明为 0，同样记 FAIL——查不到不等于关着。
// 建法改用 D3DKMTCreateContextVirtual 的依据：本系统 D3DKMTCreateHwContext 是常量桩，恒回 0xC0000002 [反汇编:
// dxgkrnl.sys]，走不到任何驱动；带 HwQueueSupported 的上下文经 CreateContextVirtual 才到驱动。
#define HWQ_GATE_GO   0
#define HWQ_GATE_SKIP 1
#define HWQ_GATE_FAIL 2

static int
HwqGate (int CapsOk, int HwSchSupported, int HwSchEnabled, int Stage, int Ok)
{
  if (Stage == 0) {
    if (!CapsOk) {
      return HWQ_GATE_FAIL;
    }
    if (!HwSchSupported || !HwSchEnabled) {
      return HWQ_GATE_SKIP;
    }
    return HWQ_GATE_GO;
  }
  if (Stage == 1 || Stage == 2) {
    return Ok ? HWQ_GATE_GO : HWQ_GATE_FAIL;            // 门已经开过：建不出来是失败，不是跳过
  }
  return HWQ_GATE_FAIL;
}

// 上面那条判定的原值入口，供建上下文与建队列两步在生产点直接调用（tasks/process.md 第 4 节"单测要使用
// 真实输入"）。CapsRaw 是 D3DKMT_WDDM_2_7_CAPS 的整个 UINT，按位取：HwSchSupported=bit0、HwSchEnabled=bit1、
// HwSchEnabledByDefault=bit2 [SDK: shared/d3dkmdt.h]。Nt 是该步原样返回的状态码（0 = 成功）。
// OutBad = 该步回成功但出参不合格：建上下文成功而 hContext 为 0，建队列成功而队列句柄、进度栅栏句柄或栅栏 CPU 地址为空。
// 不合格与失败同样记 FAIL，调用点不各写一份条件，交给同一条判定。
static int
HwqGateRaw (int CapsOk, unsigned long CapsRaw, int Stage, unsigned long Nt, int OutBad)
{
  return HwqGate(CapsOk, (int)(CapsRaw & 1ul), (int)((CapsRaw >> 1) & 1ul), Stage, (Nt == 0) && (OutBad == 0));
}

// 隐藏自测入口（-selftest-hwqgate）。判定全部是纯函数，上板之前在本机把表跑一遍；不改已有 CLI
// 语义与已有输出行。两张表：下面这组按板上收到的原值输入（能力整个 UINT、状态码原值），上面那组按拆好的位输入。
// 三步（能力、建上下文、建队列）在生产点都调 HwqGateRaw，所以单测覆盖的分支就是实际走的分支；SKIP 只在能力那一步
// 成立，Stage 1/2 的返回值只可能是 GO 或 FAIL，表里的 SKIP 期望值不适用于这两步。
static int
HwqGateSelftest (void)
{
  // 板上原样值一组。能力值与状态码一律用板上收到的原值，按位与按原码判，不预先拆成 0/1。
  // raw=0x00000003 与 nt=0xC0000002 是开发板实测值（HwSchSupported=1、HwSchEnabled=1、
  // HwSchEnabledByDefault=0；D3DKMTCreateHwContext 回 0xC0000002）；nt=0xC0000001 是
  // D3DKMTCreateContextVirtual(group) 失败的实测值；raw=0x00000000 是删掉 HwSch 后同一次查询的形态（两位都 0）。
  static const struct {
    const char *  Name;
    int           CapsOk;
    unsigned long CapsRaw;
    int           Stage;
    unsigned long Nt;
    int           OutBad;
    int           Expect;
  } RawCases[] = {
    { "raw-caps-board-enabled",       1, 0x00000003ul, 0, 0x00000000ul, 0, HWQ_GATE_GO },   // 板上原值：门开
    { "raw-caps-both-zero",           1, 0x00000000ul, 0, 0x00000000ul, 0, HWQ_GATE_SKIP }, // 删 HwSch 后：两位都 0 → 跳过
    { "raw-caps-supported-only",      1, 0x00000001ul, 0, 0x00000000ul, 0, HWQ_GATE_SKIP }, // HwSchEnabled=0 → 跳过
    { "raw-caps-query-failed",        0, 0x00000000ul, 0, 0xC00000BBul, 0, HWQ_GATE_FAIL }, // 查询失败：不能证明为 0
    { "raw-create-board-notimpl",     1, 0x00000003ul, 1, 0xC0000002ul, 0, HWQ_GATE_FAIL }, // 板上建上下文原码 → FAIL
    { "raw-create-board-unsuccessful",1, 0x00000003ul, 1, 0xC0000001ul, 0, HWQ_GATE_FAIL }, // dwm 的原码 0xC0000001 → FAIL
    { "raw-create-null-handle",       1, 0x00000003ul, 1, 0x00000000ul, 1, HWQ_GATE_FAIL }, // 回成功但 hContext=0
    { "raw-queue-board-notimpl",      1, 0x00000003ul, 2, 0xC0000002ul, 0, HWQ_GATE_FAIL }, // 建队列回同一原码 → FAIL
    { "raw-queue-board-ok",           1, 0x00000003ul, 2, 0x00000000ul, 0, HWQ_GATE_GO },
    { "raw-queue-no-fence-cpu",       1, 0x00000003ul, 2, 0x00000000ul, 1, HWQ_GATE_FAIL }, // 栅栏 CPU 地址为空
  };
  static const struct {
    const char *Name;
    int         CapsOk;
    int         Supported;
    int         Enabled;
    int         Stage;
    int         Ok;
    int         Expect;
  } Cases[] = {
    { "caps-enabled",                       1, 1, 1, 0, 1, HWQ_GATE_GO },
    { "caps-enabled-by-default-only",       1, 1, 0, 0, 1, HWQ_GATE_SKIP },   // HwSchEnabled=0：跳过
    { "caps-unsupported",                   1, 0, 0, 0, 1, HWQ_GATE_SKIP },   // HwSchSupported=0：跳过
    { "caps-query-failed",                  0, 0, 0, 0, 0, HWQ_GATE_FAIL },   // 查不到不能证明为 0
    { "caps-enabled-create-not-implemented",1, 1, 1, 1, 0, HWQ_GATE_FAIL },   // 门已开、建上下文（CreateContextVirtual）失败 → FAIL
    { "caps-enabled-create-ok",             1, 1, 1, 1, 1, HWQ_GATE_GO },
    { "caps-enabled-queue-not-implemented", 1, 1, 1, 2, 0, HWQ_GATE_FAIL },   // 门已开、建队列（CreateHwQueue）失败 → FAIL
    { "caps-enabled-queue-ok",              1, 1, 1, 2, 1, HWQ_GATE_GO },
  };
  const char *Names[3] = { "GO", "SKIP", "FAIL" };
  unsigned    I;
  int         Bad = 0;
  int         BadRaw = 0;

  // 原值一组先跑，拆位一组的 HWQ-GATE-SELFTEST 行保持在末行（tools/test/cases/tools/02-stage2-plan.ps1 按这一行的用例数断言）
  for (I = 0; I < sizeof(RawCases) / sizeof(RawCases[0]); I++) {
    int Got = HwqGateRaw(RawCases[I].CapsOk, RawCases[I].CapsRaw, RawCases[I].Stage, RawCases[I].Nt, RawCases[I].OutBad);

    Say("HWQ-GATE-RAW %s caps_ok=%d caps_raw=0x%08lX stage=%d nt=0x%08lX out_bad=%d expect=%s got=%s", RawCases[I].Name,
        RawCases[I].CapsOk, RawCases[I].CapsRaw, RawCases[I].Stage, RawCases[I].Nt, RawCases[I].OutBad,
        Names[RawCases[I].Expect], Names[Got]);
    if (Got != RawCases[I].Expect) {
      BadRaw++;
    }
  }
  Say("HWQ-GATE-RAW-SELFTEST: %s (%u case(s), %d bad)", (BadRaw == 0) ? "PASS" : "FAIL",
      (unsigned)(sizeof(RawCases) / sizeof(RawCases[0])), BadRaw);

  for (I = 0; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    int Got = HwqGate(Cases[I].CapsOk, Cases[I].Supported, Cases[I].Enabled, Cases[I].Stage, Cases[I].Ok);

    Say("HWQ-GATE %s caps_ok=%d supported=%d enabled=%d stage=%d ok=%d expect=%s got=%s", Cases[I].Name, Cases[I].CapsOk,
        Cases[I].Supported, Cases[I].Enabled, Cases[I].Stage, Cases[I].Ok, Names[Cases[I].Expect], Names[Got]);
    if (Got != Cases[I].Expect) {
      Bad++;
    }
  }
  Say("HWQ-GATE-SELFTEST: %s (%u case(s), %d bad)", (Bad == 0) ? "PASS" : "FAIL", (unsigned)(sizeof(Cases) / sizeof(Cases[0])), Bad);
  return ((Bad + BadRaw) == 0) ? 0 : 1;
}

// 缺省各模式（不带 -hwqueue 的每一轮，含 -Fault、-Hang、-Contexts、-GroupState）建上下文与提交走哪条路。
// 系统对这块适配器打开了硬件调度时，建上下文必须带 HwQueueSupported：不带 0x10 而节点声明了上下文调度，系统在调驱动
// 之前就回 0xC0000001，驱动日志里没有这行 [反汇编: dxgkrnl.sys]。打开以后提交与等待同样要经
// 硬件队列与它的进度栅栏。判断只看 HwSchEnabled：节点声明的是上下文调度，与驱动的开关取值无关；能力查询失败时无法
// 证明为 0，按软件链走（与改前逐字相同）。
static int
ChainPath (int CapsOk, unsigned long CapsRaw)
{
  return (CapsOk && ((CapsRaw >> 1) & 1ul) != 0ul) ? KS_PATH_HWQUEUE : KS_PATH_SOFTWARE;
}

static const char *
ChainPathName (int Path)
{
  return (Path == KS_PATH_HWQUEUE) ? "hwqueue" : "software";
}

// 隐藏自测入口（-selftest-chainpath）：上面那条判定是纯函数，上板之前在本机把板上收到的原值跑一遍。
// 0x00000003 是 HwSch=2 的读数（三位 1/1/0）；0x00000001 是 HwSch=3 的读数（驱动只询问系统，系统没打开）；
// 0x00000000 是不设开关时的读数（三位都 0）。CapsOk=0 是查询本身失败。
static int
ChainPathSelftest (void)
{
  static const struct {
    const char *  Name;
    int           CapsOk;
    unsigned long CapsRaw;
    int           Expect;
  } Cases[] = {
    { "board-hwsch-on",       1, 0x00000003ul, KS_PATH_HWQUEUE },   // 打开硬件调度：走硬件队列
    { "board-ask-only",       1, 0x00000001ul, KS_PATH_SOFTWARE },  // 只询问过系统：软件链不变
    { "board-no-switch",      1, 0x00000000ul, KS_PATH_SOFTWARE },  // 不设开关：软件链不变
    { "caps-query-failed",    0, 0x00000000ul, KS_PATH_SOFTWARE },  // 查不到：按软件链走，不改行为
  };
  unsigned I;
  int      Bad = 0;

  for (I = 0; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    int Got = ChainPath(Cases[I].CapsOk, Cases[I].CapsRaw);

    Say("CHAIN-PATH %s caps_ok=%d caps_raw=0x%08lX expect=%s got=%s", Cases[I].Name, Cases[I].CapsOk, Cases[I].CapsRaw,
        ChainPathName(Cases[I].Expect), ChainPathName(Got));
    if (Got != Cases[I].Expect) {
      Bad++;
    }
  }
  Say("CHAIN-PATH-SELFTEST: %s (%u case(s), %d bad)", (Bad == 0) ? "PASS" : "FAIL",
      (unsigned)(sizeof(Cases) / sizeof(Cases[0])), Bad);
  return (Bad == 0) ? 0 : 1;
}

static void
HwqSkip (const char *Where, NTSTATUS Nt)
{
  g_hwSkip = 1;
  Info(KS_N_HWQ, "step=hwqueue_skip where=%s nt=%s reason=the OS has not enabled hardware scheduling for this adapter; "
       "nothing was submitted (exit 2)", Where, Ktx(Nt));
}

// 等一个 monitored fence 到 Value（WaitForSynchronizationObjectFromCpu + 事件，kmtprobe WaitPagingFence 的形态）。
// 返回 1 = 等到；0 = 调用被拒（FAIL 已记）；-1 = 超时（FAIL 由调用方记）
static int
WaitFence (int Nn, const char *Step, D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hSync, UINT64 Value, DWORD TimeoutMs, DWORD *Ms)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE    Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  NTSTATUS  Nt;
  ULONGLONG T0;
  DWORD     Wr;

  *Ms = 0;
  if (Ev == NULL) {
    Fail(Nn, "step=%s note=CreateEvent failed gle=%lu", Step, GetLastError());
    return 0;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &hSync;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    Fail(Nn, "step=%s fence=%llu nt=%s note=WaitForSynchronizationObjectFromCpu refused", Step, (unsigned long long)Value, Ktx(Nt));
    CloseHandle(Ev);
    return 0;
  }
  Wr = WaitForSingleObject(Ev, TimeoutMs);
  *Ms = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    CloseHandle(Ev);
    return 1;
  }
  if (Wr == WAIT_FAILED) {
    Fail(Nn, "step=%s fence=%llu note=WaitForSingleObject failed gle=%lu", Step, (unsigned long long)Value, GetLastError());
    return 0;
  }
  return -1;                                             // 超时：事件不关（内核那次异步等待还挂着它；kmtprobe 同）
}

// 分页 fence 超时后的结束：打 RESULT FAIL，不拆除，直接结束进程（dxgkrnl 进程退出路径回收；kmtprobe 同做法）
static __declspec(noreturn) void
AbortNoTeardown (int Nn, const char *Why)
{
  Info(Nn, "step=teardown skipped=1 note=%s: leaving every object to the dxgkrnl process-exit cleanup (Destroy* could hang behind "
       "an unfinished paging fence); grab the KMD log now", Why);
  Say("RESULT FAIL mode=%s fails=%d", ModeStr(), g_fail);
  ExitProcess(1);
}

// 拆除前的 0xE01 快照与增量（18c §8.3-4 的项；只记 INFO，不判——Destroy 侧计数可能晚于用户态返回到 KMD，kmtprobe KMP_SETTLE_MS 注）
static void
CountersDelta (SMOKE *S)
{
  rkgpu_diag_counters A;
  NTSTATUS            Nt;
  int32_t             St;

  if (!S->HaveBefore) {
    return;
  }
  if (!CountersSnap(S->hAdapter, S->hDevice, &A, &Nt, &St)) {
    Info(KS_N_D_COUNTERS, "step=counters_after nt=%s esc_status=0x%08lX note=0xE01 snapshot failed; no delta", Ktx(Nt),
         (unsigned long)(ULONG)St);
    return;
  }
#define KS_D(f) (unsigned)(A.f - S->Before.f)
  Info(KS_N_D_COUNTERS, "step=counters_delta ddi{create_context=%u destroy_context=%u submit_virtual=%u preempt=%u set_root_pt=%u "
       "build_paging=%u create_alloc=%u destroy_alloc=%u query_engine_status=%u} isr{job=%u mmu=%u gpu=%u} dpc=%u "
       "notify_interrupt=%u note=record only; the device/adapter teardown comes after this snapshot",
       KS_D(ddi[RKGPU_DIAG_DDI_CREATECONTEXT]), KS_D(ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT]),
       KS_D(ddi[RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL]), KS_D(ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND]),
       KS_D(ddi[RKGPU_DIAG_DDI_SETROOTPAGETABLE]), KS_D(ddi[RKGPU_DIAG_DDI_BUILDPAGINGBUFFER]),
       KS_D(ddi[RKGPU_DIAG_DDI_CREATEALLOCATION]), KS_D(ddi[RKGPU_DIAG_DDI_DESTROYALLOCATION]),
       KS_D(ddi[RKGPU_DIAG_DDI_QUERYENGINESTATUS]), KS_D(isr_claimed[0]), KS_D(isr_claimed[1]), KS_D(isr_claimed[2]), KS_D(dpc),
       KS_D(notify_interrupt));
  Info(KS_N_D_COUNTERS, "step=counters_delta paging{records=%u executed=%u reserved_hits=%u set_root=%u evict_notify=%u resv_fail=%u} "
       "ext{resv_rewrite=%u resv_unlink=%u kobj_map=%u kobj_unmap=%u kobj_fail=%u as_flush=%u as_flush_fail=%u root_as_update=%u "
       "proc_gone=%u} alloc{created=%u destroyed=%u freed=%u opened=%u closed=%u rejected=%u null_submits=%u}",
       KS_D(paging.records), KS_D(paging.executed), KS_D(paging.reserved_hits), KS_D(paging.set_root), KS_D(paging.evict_notify),
       KS_D(paging.resv_fail), KS_D(paging_ext.resv_rewrite), KS_D(paging_ext.resv_unlink), KS_D(paging_ext.kobj_map),
       KS_D(paging_ext.kobj_unmap), KS_D(paging_ext.kobj_fail), KS_D(paging_ext.as_flush), KS_D(paging_ext.as_flush_fail),
       KS_D(paging_ext.root_as_update), KS_D(paging_ext.proc_gone), KS_D(alloc.created), KS_D(alloc.destroyed), KS_D(alloc.freed),
       KS_D(alloc.opened), KS_D(alloc.closed), KS_D(alloc.rejected), KS_D(alloc.null_submits));
#undef KS_D
}

// 拆除步的一行：正常模式 NT = 0 → PASS、非 0 → FAIL；观察模式（-Fault/-Hang）一律 INFO 不判——出错状态下
// Destroy* 可能回 STATUS_GRAPHICS_* / DEVICE_REMOVED，这些 NTSTATUS 本身就是要观察的东西（调用脚本接着会再跑一次正常
// kmtsmoke 看能否恢复）
static void
TdStep (int Nn, NTSTATUS Nt, const char *Fmt, ...)
{
  char    Head[KS_LINE - 64];
  va_list Ap;

  va_start(Ap, Fmt);
  vsnprintf(Head, sizeof(Head), Fmt, Ap);
  va_end(Ap);
  if (g_observe) {
    Info(Nn, "%s nt=%s", Head, Ktx(Nt));
  } else if (Nt != 0) {
    Fail(Nn, "%s nt=%s", Head, Ktx(Nt));
  } else {
    Pass(Nn, "%s nt=%s", Head, Ktx(Nt));
  }
}

static void
Teardown (SMOKE *S)
{
  NTSTATUS Nt;
  int      I;
  unsigned k;

  // 逆序拆 K 个 fence 与 K 个上下文
  for (k = KS_MAX_CONTEXTS; k-- > 0; ) {
    D3DKMT_DESTROYSYNCHRONIZATIONOBJECT D;

    if (S->C[k].hFence == 0 || S->C[k].HwFence != 0) {
      continue;
    }
    memset(&D, 0, sizeof(D));
    D.hSyncObject = S->C[k].hFence;
    Nt = D3DKMTDestroySynchronizationObject(&D);
    TdStep(KS_N_D_FENCE, Nt, "step=destroy_sync_object index=%u hsync=0x%X", k, S->C[k].hFence);
  }
  if (g_relFence != 0) {                             // 补放行（出错路径——每个等待都必须被放行）+ 拆共享放行 fence
    D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU Sr;
    D3DKMT_DESTROYSYNCHRONIZATIONOBJECT D;
    UINT64 Rv = S->N;

    memset(&Sr, 0, sizeof(Sr)); Sr.hDevice = S->hDevice; Sr.ObjectCount = 1; Sr.ObjectHandleArray = &g_relFence; Sr.FenceValueArray = &Rv;
    (VOID)D3DKMTSignalSynchronizationObjectFromCpu(&Sr);
    memset(&D, 0, sizeof(D)); D.hSyncObject = g_relFence;
    TdStep(KS_N_D_FENCE, D3DKMTDestroySynchronizationObject(&D), "step=destroy_sync_object release_fence");
    g_relFence = 0; g_relGpuVa = 0; g_relCpu = NULL;   // g_csBytes 留给下面的 free_gpu_va 用（拆除后再复位无意义：下次运行自己会设）
  } else if (g_relGpuVa != 0) {                      // 放行字在数据页时同样补放行（数据页此时还在）
    (VOID)RelWrite(S, S->N);
    g_relGpuVa = 0;
  }
  for (k = KS_MAX_CONTEXTS; k-- > 0; ) {                 // 先拆硬件队列，再拆其硬件上下文
    D3DKMT_DESTROYHWQUEUE Dq;

    if (S->C[k].hHwQueue == 0) {
      continue;
    }
    memset(&Dq, 0, sizeof(Dq));
    Dq.hHwQueue = S->C[k].hHwQueue;
    Nt = D3DKMTDestroyHwQueue(&Dq);
    TdStep(KS_N_D_CONTEXT, Nt, "step=destroy_hw_queue index=%u hhwqueue=0x%X", k, S->C[k].hHwQueue);
  }
  for (k = KS_MAX_CONTEXTS; k-- > 0; ) {
    D3DKMT_DESTROYHWCONTEXT Dc;

    if (S->C[k].hHwContext == 0) {
      continue;
    }
    memset(&Dc, 0, sizeof(Dc));
    Dc.hHwContext = S->C[k].hHwContext;
    Nt = D3DKMTDestroyHwContext(&Dc);
    TdStep(KS_N_D_CONTEXT, Nt, "step=destroy_hw_context index=%u hhwcontext=0x%X", k, S->C[k].hHwContext);
  }
  for (k = KS_MAX_CONTEXTS; k-- > 0; ) {
    D3DKMT_DESTROYCONTEXT D;

    if (S->C[k].hContext == 0) {
      continue;
    }
    memset(&D, 0, sizeof(D));
    D.hContext = S->C[k].hContext;
    Nt = D3DKMTDestroyContext(&D);
    TdStep(KS_N_D_CONTEXT, Nt, "step=destroy_context index=%u hcontext=0x%X", k, S->C[k].hContext);
  }
  if (S->hDevice2 != 0) {                              // -FatalPreempt 肇事上下文的设备：它的上下文与栅栏上面已拆
    D3DKMT_DESTROYDEVICE Dd;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = S->hDevice2;
    Nt = D3DKMTDestroyDevice(&Dd);
    TdStep(KS_N_D_DEVICE, Nt, "step=destroy_device which=culprit hdevice=0x%X", S->hDevice2);
    S->hDevice2 = 0;
  }
  for (I = 2; I >= 0; I--) {                            // 下标 2 = -MapAt 的第 3 个分配（未建时 Mapped=0 直接跳过）
    D3DKMT_FREEGPUVIRTUALADDRESS F;

    if (S->A[I].Mapped2) {                             // -DualMap 的第二个 VA 先拆（与建立顺序相反）
      memset(&F, 0, sizeof(F));
      F.hAdapter = S->hAdapter;
      F.BaseAddress = S->A[I].Va2;
      F.Size = KS_PAGE;
      Nt = D3DKMTFreeGpuVirtualAddress(&F);
      TdStep(KS_N_D_FREEVA, Nt, "step=free_gpu_va alloc=%s va2=0x%llX", S->A[I].Name, (unsigned long long)F.BaseAddress);
    }
    if (!S->A[I].Mapped) {
      continue;
    }
    memset(&F, 0, sizeof(F));
    F.hAdapter = S->hAdapter;
    F.BaseAddress = S->A[I].Va;
    F.Size = (I == 0) ? g_csBytes : KS_PAGE;         // 忙流 CS 页按轮数放大
    Nt = D3DKMTFreeGpuVirtualAddress(&F);
    TdStep(KS_N_D_FREEVA, Nt, "step=free_gpu_va alloc=%s va=0x%llX", S->A[I].Name, (unsigned long long)F.BaseAddress);
  }
  for (I = 2; I >= 0; I--) {
    D3DKMT_DESTROYALLOCATION2 Da;

    if (S->A[I].h == 0) {
      continue;
    }
    memset(&Da, 0, sizeof(Da));
    Da.hDevice = S->hDevice;
    Da.hResource = S->A[I].hRes;                       // 资源句柄非 0 → 按资源放（phAllocationList 须 NULL，learn D3DKMT_DESTROYALLOCATION2）
    Da.phAllocationList = (S->A[I].hRes != 0) ? NULL : &S->A[I].h;
    Da.AllocationCount = (S->A[I].hRes != 0) ? 0u : 1u;
    Nt = D3DKMTDestroyAllocation2(&Da);
    if (S->A[I].hRes != 0) {                           // 其余模式 hRes 恒 0：走下面按分配销毁的路
      TdStep(KS_N_D_ALLOC, Nt, "step=destroy_allocation alloc=%s halloc=0x%X hresource=0x%X", S->A[I].Name, S->A[I].h, S->A[I].hRes);
    } else {
      TdStep(KS_N_D_ALLOC, Nt, "step=destroy_allocation alloc=%s halloc=0x%X", S->A[I].Name, S->A[I].h);
    }
  }
  if (S->hQueue != 0) {
    D3DDDI_DESTROYPAGINGQUEUE Dq;

    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = S->hQueue;
    Nt = D3DKMTDestroyPagingQueue(&Dq);
    TdStep(KS_N_D_PQUEUE, Nt, "step=destroy_paging_queue");
  }
  CountersDelta(S);
  if (S->hDevice != 0) {
    D3DKMT_DESTROYDEVICE Dd;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = S->hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    TdStep(KS_N_D_DEVICE, Nt, "step=destroy_device");
  }
  if (S->hAdapter != 0) {
    D3DKMT_CLOSEADAPTER C;

    memset(&C, 0, sizeof(C));
    C.hAdapter = S->hAdapter;
    Nt = D3DKMTCloseAdapter(&C);
    TdStep(KS_N_D_ADAPTER, Nt, "step=close_adapter");
  }
}

// Lock2 一个分配：Fill = 1 时整页清 0 并写 Words[0..N)（读回核对）；Fill = 0 时读出前 N 个 u64 与"其余非 0 的字数"。Unlock2。
// 返回 1 = 成功（行由调用方打）；0 = 失败（FAIL 已记）
static int
LockRw (SMOKE *S, int Index, int Fill, uint64_t *Words, unsigned N, unsigned *OtherNonZero, void **CpuVa)
{
  D3DKMT_LOCK2       L;
  D3DKMT_UNLOCK2     U;
  volatile uint64_t *P;
  NTSTATUS           Nt;
  int                Fault = 0, Bad = 0;
  DWORD              Code = 0;
  unsigned           J;
  UINT               Off = 0;

  if (Index == 1 && S->DataIdx == 2u) {                 // -MapAt 下数据页 = A[2] 的第 2 页（Lock2 锁整分配，偏移一页读）
    Index = 2;
    Off = KS_PAGE;
  }
  *CpuVa = NULL;
  memset(&L, 0, sizeof(L));
  L.hDevice = S->hDevice;
  L.hAllocation = S->A[Index].h;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    // 观察模式下 Lock2 失败（ALLOCATION_BUSY / 设备出错）是要观察的现象，不判
    if (g_observe) {
      Info(KS_N_LOCK, "step=lock2 alloc=%s mode=%s nt=%s pdata=%p note=observational: Lock2 failed after the error", S->A[Index].Name,
           Fill ? "write" : "read", Ktx(Nt), L.pData);
    } else {
      Fail(KS_N_LOCK, "step=lock2 alloc=%s mode=%s nt=%s pdata=%p", S->A[Index].Name, Fill ? "write" : "read", Ktx(Nt), L.pData);
    }
    return 0;
  }
  P = (volatile uint64_t *)((uint8_t *)L.pData + Off);
  *CpuVa = L.pData;
  if (KS_PROBE && Fill) {                               // 对照组——本驱动 Cached=0 的分配，Lock2 映射应是 WC；
    MEMORY_BASIC_INFORMATION Mb = {0};                  // 这里若也只见 0x4（无 0x400），VirtualQuery 就看不出缓存属性，fence 探针 0x2 不作数

    Info(KS_N_LOCK, "step=lock2_probe alloc=%s cpu_va=%p protect=0x%lX", S->A[Index].Name, L.pData,
         VirtualQuery(L.pData, &Mb, sizeof(Mb)) ? (unsigned long)Mb.Protect : 0ul);
  }
  if (OtherNonZero != NULL) {
    *OtherNonZero = 0;
  }
  __try {
    if (Fill) {
      for (J = 0; J < KS_PAGE / 8u; J++) {
        P[J] = 0;
      }
      for (J = 0; J < N; J++) {
        P[J] = Words[J];
      }
      MemoryBarrier();
      for (J = 0; J < N; J++) {
        if (P[J] != Words[J]) {
          Bad++;
        }
      }
    } else {
      for (J = 0; J < N; J++) {
        Words[J] = P[J];
      }
      for (J = N; J < KS_PAGE / 8u && OtherNonZero != NULL; J++) {
        if (P[J] != 0) {
          (*OtherNonZero)++;
        }
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Fault = 1;
    Code = GetExceptionCode();
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = S->hDevice;
  U.hAllocation = S->A[Index].h;
  Nt = D3DKMTUnlock2(&U);
  if (Fault || Bad != 0) {
    if (g_observe) {
      Info(KS_N_LOCK, "step=lock2_access alloc=%s mode=%s cpu_va=%p exception=0x%08lX mismatched_words=%d note=observational",
           S->A[Index].Name, Fill ? "write" : "read", L.pData, (unsigned long)Code, Bad);
    } else {
      Fail(KS_N_LOCK, "step=lock2_access alloc=%s mode=%s cpu_va=%p exception=0x%08lX mismatched_words=%d", S->A[Index].Name,
           Fill ? "write" : "read", L.pData, (unsigned long)Code, Bad);
    }
    return 0;
  }
  if (Nt != 0) {
    if (g_observe) {
      Info(KS_N_LOCK, "step=unlock2 alloc=%s nt=%s note=observational", S->A[Index].Name, Ktx(Nt));
    } else {
      Fail(KS_N_LOCK, "step=unlock2 alloc=%s nt=%s", S->A[Index].Name, Ktx(Nt));
    }
    return 0;
  }
  return 1;
}

// -BusyMs 的放行——经 Lock2（本驱动 Cached=0 = WC，板上 lock2_probe protect=0x404）写数据页偏移 KS_REL_OFF 的
// 放行字，MemoryBarrier（ARM64 = DMB SY）后解锁。数据页 F_UNCACHED 在 GPU 侧 NC（driver/paging.c），写直达内存，KMD 卡住时敲门铃 0 让固件重评。
static NTSTATUS
RelWrite (SMOKE *S, UINT64 V)
{
  D3DKMT_LOCK2   L;
  D3DKMT_UNLOCK2 U;
  NTSTATUS       Nt;

  memset(&L, 0, sizeof(L)); L.hDevice = S->hDevice; L.hAllocation = S->A[1].h;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  *(volatile UINT64 *)((UCHAR *)L.pData + KS_REL_OFF) = V;
  MemoryBarrier();
  memset(&U, 0, sizeof(U)); U.hDevice = S->hDevice; U.hAllocation = S->A[1].h;
  return D3DKMTUnlock2(&U);
}

// ---- 观察模式：-Fault / -Hang 的等待、判定（SMOKE-18）与存活探测（SMOKE-19） ------------------------------------------------

// 观察模式的 fence 等待：把 D3DKMT 调用的 NTSTATUS、事件结果、耗时原样记回，不记任何 FAIL——页错误/TDR 之后"等待调用被
// 拒 / 超时 / 正常返回"都是合法观察结果（正常模式的 WaitFence 会把调用被拒记 FAIL，这里不能）。EventState：1 = 事件到、
// 0 = 超时、-1 = WaitForSingleObject 失败、-2 = CreateEvent 失败
static NTSTATUS
ObsWaitFence (D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hSync, UINT64 Value, DWORD TimeoutMs, int *EventState, DWORD *Ms)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE    Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  NTSTATUS  Nt;
  ULONGLONG T0;
  DWORD     Wr;

  *EventState = -2;
  *Ms = 0;
  if (Ev == NULL) {
    return (NTSTATUS)0xC0000001L;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &hSync;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    *Ms = (DWORD)(GetTickCount64() - T0);
    CloseHandle(Ev);                                   // 内核没登记等待，事件句柄可关
    return Nt;
  }
  Wr = WaitForSingleObject(Ev, TimeoutMs);
  *Ms = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    *EventState = 1;
    CloseHandle(Ev);
  } else if (Wr == WAIT_FAILED) {
    *EventState = -1;                                  // 事件不关：内核那次异步等待还挂着它（kmtprobe 同）
  } else {
    *EventState = 0;
  }
  return Nt;
}

// ---- -Hang -HoldMs N [-Resubmit] ------------------------------------------------

static NTSTATUS CreateCtx (SMOKE *S, RKG_CTX_PRIV *Cp, UINT *Aff, D3DKMT_HANDLE *hOut, int HwQueueSupported);   // 定义在 RunSmoke 前

// hold 窗口盯的 6 个 DDI 计数（0xE01 的 ddi[]）：TDR 开场（preempt）+ TDR 四步 + destroy_context（hold 期间应不动——
// 不动才证明"组没被提前拆"）。不盯 ddi[ESCAPE]（轮询自己打拍，永远在变，同教训）
typedef struct KSHOLD {
  uint32_t Preempt;        // ddi[PREEMPTCOMMAND]
  uint32_t ResetEngine;    // ddi[RESETENGINE]
  uint32_t CollectDbg;     // ddi[COLLECTDBGINFO]
  uint32_t ResetFrom;      // ddi[RESETFROMTIMEOUT]（+1 = 真复位走到，② pre-reset 在这里面）
  uint32_t RestartFrom;    // ddi[RESTARTFROMTIMEOUT]（+1 = TDR 走完）
  uint32_t DestroyCtx;     // ddi[DESTROYCONTEXT]
} KSHOLD;

static void
HoldFill (const rkgpu_diag_counters *C, KSHOLD *H)
{
  H->Preempt = C->ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND];
  H->ResetEngine = C->ddi[RKGPU_DIAG_DDI_RESETENGINE];
  H->CollectDbg = C->ddi[RKGPU_DIAG_DDI_COLLECTDBGINFO];
  H->ResetFrom = C->ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT];
  H->RestartFrom = C->ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT];
  H->DestroyCtx = C->ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT];
}

// hold 窗口（g_hangMode 且窗口 > 0 时由 ObserveAfterSubmit 在 18 判定之后、拆除之前调；-HoldMs 用它的毫秒数，-Bystanders
// 内部用 KS_BYSTANDER_HOLD_MS）：什么都不拆，先保持窗口毫秒，让 VidSch TDR 的 ResetFromTimeout 碰到槽上挂着的组（31 §2：
// 不保持时 DestroyContext 抢在 ResetFromTimeout 前 ~0.01 s 收掉组，pre-reset 恒 0 groups lost）。监测 adapter/device 另开
// 每 250 ms 读一次 0xE01，盯的
// 计数有变化才打（首行 = 基线必打），从行序看出 TDR 在 hold 窗口的哪个时刻走完。监测开不了 / 快照失败只记 INFO，hold 照常睡满。
static void
HoldWatch (SMOKE *S)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CREATEDEVICE        Cd;
  KSHOLD        Prev;
  NTSTATUS      Nt = 0, NtOpen, NtDev = 0;
  int32_t       St = 0;
  D3DKMT_HANDLE hA = 0, hD = 0;
  ULONGLONG     T0;
  DWORD         Span = (g_bystanders > 0) ? KS_BYSTANDER_HOLD_MS : g_holdMs;   // 旁观者轮内部保持到复位跑过
  int           HavePrev = 0, SnapBad = 0;

  Info(KS_N_HOLD, "step=hold begin hold_ms=%lu poll_ms=%u contexts=%u note=keeping the hung context(s)/device/adapter open so "
       "the timeout recovery's ResetFromTimeout meets the group(s) still on their CSG slots (the pre-reset line should report "
       "'pre-reset (reason 8): %u groups lost')", (unsigned long)Span, KS_HOLD_STEP_MS, S->K, S->K);
  memset(&O, 0, sizeof(O));
  O.AdapterLuid = S->Luid;
  NtOpen = D3DKMTOpenAdapterFromLuid(&O);
  if (NtOpen == 0) {
    memset(&Cd, 0, sizeof(Cd));
    Cd.hAdapter = O.hAdapter;
    NtDev = D3DKMTCreateDevice(&Cd);
    if (NtDev == 0) {
      hA = O.hAdapter;
      hD = Cd.hDevice;
    }
  }
  Info(KS_N_HOLD, "step=hold_monitor hadapter=0x%X hdevice=0x%X open_nt=%s create_nt=%s note=%s", hA, hD, Ktx(NtOpen),
       NtOpen == 0 ? Ktx(NtDev) : "n/a",
       hD != 0 ? "separate monitor device (kill_monitor form); the hung hDevice answers DEVICE_REMOVED after the TDR"
               : "monitor unavailable; holding without 0xE01 telemetry");
  T0 = GetTickCount64();
  for (;;) {
    DWORD Ms = (DWORD)(GetTickCount64() - T0);

    if (hD != 0) {
      rkgpu_diag_counters C;
      KSHOLD              H;

      if (CountersSnap(hA, hD, &C, &Nt, &St)) {
        HoldFill(&C, &H);
        if (!HavePrev || memcmp(&Prev, &H, sizeof(H)) != 0 || SnapBad) {
          Info(KS_N_HOLD, "step=hold t_ms=%lu ddi{preempt=%u reset_engine=%u collect_dbg_info=%u reset_from_timeout=%u "
               "restart_from_timeout=%u destroy_context=%u}%s", (unsigned long)Ms, H.Preempt, H.ResetEngine, H.CollectDbg,
               H.ResetFrom, H.RestartFrom, H.DestroyCtx,
               !HavePrev ? " note=baseline" : (SnapBad ? " note=snapshot recovered" : ""));
          Prev = H;
          HavePrev = 1;
        }
        SnapBad = 0;
      } else if (!SnapBad) {
        Info(KS_N_HOLD, "step=hold t_ms=%lu nt=%s esc_status=0x%08lX note=0xE01 snapshot failed on the monitor device "
             "(further identical failures not printed)", (unsigned long)Ms, Ktx(Nt), (unsigned long)(ULONG)St);
        SnapBad = 1;
      }
    }
    if (Ms >= Span) {
      break;
    }
    Sleep((Span - Ms < KS_HOLD_STEP_MS) ? Span - Ms : KS_HOLD_STEP_MS);
  }
  if (hD != 0) {
    D3DKMT_DESTROYDEVICE Dd;
    D3DKMT_CLOSEADAPTER  Ca;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = hD;
    Nt = D3DKMTDestroyDevice(&Dd);
    Info(KS_N_HOLD, "step=hold_monitor call=destroy_device nt=%s", Ktx(Nt));
    memset(&Ca, 0, sizeof(Ca));
    Ca.hAdapter = hA;
    Nt = D3DKMTCloseAdapter(&Ca);
    Info(KS_N_HOLD, "step=hold_monitor call=close_adapter nt=%s", Ktx(Nt));
  }
  Info(KS_N_HOLD, "step=hold end t_ms=%lu note=hold elapsed; %s", (unsigned long)(GetTickCount64() - T0),
       g_resubmit ? "data readback + verdict, then resubmit (SMOKE-31)"
                  : (g_bystanders > 0 ? "teardown follows, then the bystanders are released (SMOKE-42/43)"
                                      : "data readback/verdict/alive_probe/teardown follow"));
}

// -Resubmit（hold 结束后、拆除前，ObserveAfterSubmit 在数据读回与 18 判定之后调）：在**同一个已被 OS 判丢失的**上下文上
// 再 SubmitCommand 一次正常 CS（建 CS 页时预写在槽 KS_RESUB_SLOT 的 MOVE48/SYNC_ADD64，数据目标 [D+64·slot]，不碰判定
// 用的 [D]）+ SignalFromGpu(fence, Target+1)，两个 NTSTATUS 只记不判（预期 DEVICE_REMOVED / GRAPHICS_CONTEXT_LOST 一类；
// SUCCESS 也只记）；Submit 成功则等 fence ≤ 1 s 并 Lock2 读槽 slot 的计数看流跑没跑（fence 已被 TDR 置 UINT64_MAX 时等待
// 会立即返回，读回才是"跑没跑"的真凭据）；再在同一 hDevice 上 CreateContextVirtual 一次（成功即毁）。全 INFO。
static void
ResubmitAfterHold (SMOKE *S)
{
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                              Sp;
  RKG_CTX_PRIV                              Cp;
  NTSTATUS        NtSub, NtSig, NtCc;
  uint64_t        CsVa = S->A[0].Va + (uint64_t)S->ResubSlot * KS_CTX_STRIDE;   // 槽位建页时定死（K>1 → K）
  UINT64          Val = S->C[0].FenceTarget + 1;
  UINT            Aff = 1;
  D3DKMT_HANDLE   hNew = 0;

  if (S->C[0].hContext == 0) {
    Info(KS_N_RESUB, "step=resubmit skip=no_context note=the hung context was never created; nothing to resubmit on");
    return;
  }
  SubPrivFill(&Sp, CsVa, KS_CS_WORDS * 8u);
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = CsVa;
  Sc.CommandLength = KS_CS_WORDS * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = S->C[0].hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Sc.NumPrimaries = 0;
  Sc.NumHistoryBuffers = 0;
  NtSub = D3DKMTSubmitCommand(&Sc);
  Info(KS_N_RESUB, "step=resubmit call=submit_command hcontext=0x%X commands=0x%llX length=%u stream=normal@slot%u data=D+%u "
       "nt=%s note=observational: expect DEVICE_REMOVED / GRAPHICS_CONTEXT_LOST on the TDR-lost context; SUCCESS is recorded, "
       "not judged", S->C[0].hContext, (unsigned long long)CsVa, Sc.CommandLength, S->ResubSlot,
       S->ResubSlot * KS_CTX_STRIDE, Ktx(NtSub));
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = S->C[0].hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S->C[0].hFence;
  Sg.MonitoredFenceValueArray = &Val;
  NtSig = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  Info(KS_N_RESUB, "step=resubmit call=signal_from_gpu hsync=0x%X value=%llu nt=%s%s", S->C[0].hFence, (unsigned long long)Val,
       Ktx(NtSig), NtSub != 0 ? " note=submit already failed; the signal was still tried for its own NTSTATUS" : "");
  if (NtSub == 0) {
    int       Ev = -2;
    DWORD     Ms = 0;
    NTSTATUS  NtW = ObsWaitFence(S->hDevice, S->C[0].hFence, Val, KS_RESUB_WAIT_MS, &Ev, &Ms);
    uint64_t  Fn = ReadFenceCpu(S->C[0].FenceCpu);
    uint64_t  Page[KS_PAGE / 8u];
    void     *Cpu = NULL;

    Info(KS_N_RESUB, "step=resubmit call=wait_from_cpu value=%llu wait_nt=%s event=%s wait_ms=%lu fence_now=0x%llX%s "
         "timeout_ms=%u note=a fence saturated at UINT64_MAX by the TDR returns the wait at once; the slot-%u readback below "
         "is the real did-it-run check", (unsigned long long)Val, Ktx(NtW),
         Ev == 1 ? "signaled" : (Ev == 0 ? "timeout" : (Ev == -1 ? "wait_failed" : "no_event")), (unsigned long)Ms,
         (unsigned long long)Fn, Fn == KS_FENCE_TDR ? "(UINT64_MAX)" : "", KS_RESUB_WAIT_MS, S->ResubSlot);
    if (LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
      uint64_t D1 = Page[S->ResubSlot * (KS_CTX_STRIDE / 8u)];
      uint64_t S1 = Page[S->ResubSlot * (KS_CTX_STRIDE / 8u) + 1];

      Info(KS_N_RESUB, "step=resubmit call=read_data slot=%u data=0x%016llX status=0x%016llX note=%s", S->ResubSlot,
           (unsigned long long)D1, (unsigned long long)S1,
           D1 != 0 ? "the resubmitted stream RAN (post-TDR submission on this context works)"
                   : "slot counter still 0: the resubmitted stream never ran");
    }
  }
  CtxPrivFill(&Cp, S->ShaderPresent, S->TilerPresent, 1u);   // 观察链恒单队列（-Queues 等四个开关与 -Fault/-Hang 互斥）
  NtCc = CreateCtx(S, &Cp, &Aff, &hNew, 0);   // 门开时这个探测上下文会被系统拒；本模式对它的结果只记 INFO
  Info(KS_N_RESUB, "step=resubmit call=create_context_virtual hdevice=0x%X affinity=%u nt=%s hcontext=0x%X note=fresh context "
       "on the same post-TDR device", S->hDevice, Aff, Ktx(NtCc), hNew);
  if (NtCc == 0 && hNew != 0) {
    D3DKMT_DESTROYCONTEXT Dc;

    memset(&Dc, 0, sizeof(Dc));
    Dc.hContext = hNew;
    NtCc = D3DKMTDestroyContext(&Dc);
    Info(KS_N_RESUB, "step=resubmit call=destroy_context hcontext=0x%X nt=%s note=tearing down the probe context", hNew,
         Ktx(NtCc));
  }
}

// ---- -Hang -Contexts K（hang_multi）与 -GroupState ------------------------------------------------

// 0xC0A 的 state 位 → 文字（TIMEDOUT|FATAL_FAULT|INNOCENT；无位 = "0"）
static const char *
GroupStateText (uint32_t State)
{
  static char Buf[2][40];
  static int  Slot;
  char       *P = Buf[Slot = (Slot + 1) & 1];

  P[0] = '\0';
#define KS_GS(Bit, Name)  if ((State & (Bit)) != 0) { if (P[0] != '\0') strcat(P, "|"); strcat(P, Name); }
  KS_GS(RKGPU_PANTHOR_GROUP_STATE_TIMEDOUT, "TIMEDOUT")
  KS_GS(RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT, "FATAL_FAULT")
  KS_GS(RKGPU_PANTHOR_GROUP_STATE_INNOCENT, "INNOCENT")
#undef KS_GS
  if (P[0] == '\0') strcpy(P, "0");
  return P;
}

// 0xC0A GROUP_GET_STATE 一次（INPLACE 16 B；入参 group_handle/pad 恒 0——非 0 拒；出参 state/fatal_queues）。hContext：0 =
// 不带（期望信封 EINVAL）；非 0 = 该上下文的 D3DKMT 句柄。返回 1 = 通道 0 且信封 0（出参已读进 *G）；0 = 通道或信封非 0
static int
GroupGetStateEsc (SMOKE *S, D3DKMT_HANDLE hContext, struct rkgpu_panthor_group_get_state *G, NTSTATUS *Nt, int32_t *St)
{
  enum { ARGS = (uint32_t)sizeof(struct rkgpu_panthor_group_get_state) };
  uint64_t                              Buf[(RKGPU_ESC_ARGS_OFFSET + ARGS + 7) / 8];
  struct rkgpu_panthor_group_get_state *A = (struct rkgpu_panthor_group_get_state *)((uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET);

  memset(Buf, 0, sizeof(Buf));                            // 入参 group_handle/pad 恒 0（uapi：非 0 拒）
  *Nt = EscSendCtx(S->hAdapter, S->hDevice, hContext, RKGPU_ESC_GROUP_GET_STATE, ARGS, Buf, (uint32_t)sizeof(Buf), St);
  if (*Nt != 0 || *St != 0) {
    return 0;
  }
  memcpy(G, A, sizeof(*G));
  return 1;
}

// -Fault 在硬件队列路径上的判定：驱动按设计把进度栅栏写成作业要的值（不是 UINT64_MAX），所以 SMOKE-18
// 看到的是一次正常完成的等待——判不出故障。这时再看那个组自己：0xC0A 读到 state&FATAL_FAULT 且 fatal_queues != 0，
// 说明页错误确实发生了、驱动把组杀掉了，判 fault_observed。返回 1 = 判到（*State / *FatalQueues 已填供日志）。
static int
FaultGroupStateKilled (SMOKE *S, uint32_t *State, uint32_t *FatalQueues)
{
  struct rkgpu_panthor_group_get_state G;
  NTSTATUS                             Nt = 0;
  int32_t                              St = 0;

  *State = 0;
  *FatalQueues = 0;
  memset(&G, 0, sizeof(G));
  if (!GroupGetStateEsc(S, S->C[0].hContext, &G, &Nt, &St)) {
    return 0;
  }
  *State = G.state;
  *FatalQueues = G.fatal_queues;
  return ((G.state & RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT) != 0 && G.fatal_queues != 0) ? 1 : 0;
}

// SMOKE-32（-GroupState）：18 判定之后、hold 之前发 0xC0A。肇事（0）：-Fault 判 PASS/FAIL（页错误走 vm.c → RkgGroupKillVm →
// group.c FatalQueues |= 全部队列 + Fatal，设备不 TDR 还活着——通道 0 + state&FATAL_FAULT + fatal_queues!=0 确定性）；-Hang
// 只记 INFO（5 s 作业超时多半未到；DEVICE_REMOVED 也只记——判丢窗口 < 250 ms）。hang_multi
// 再给无辜 1..K-1 各一次（INFO）。不带 hContext → 期望通道 0 + 信封 EINVAL（-Hang 通道非 0 = 设备已丢，记 INFO）
static void
GroupStateProbe (SMOKE *S)
{
  struct rkgpu_panthor_group_get_state G;
  NTSTATUS Nt;
  int32_t  St = 0;
  unsigned Ki;

  if (GroupGetStateEsc(S, S->C[0].hContext, &G, &Nt, &St)) {
    if (g_faultMode) {
      if ((G.state & RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT) != 0 && G.fatal_queues != 0) {
        Pass(KS_N_GSTATE, "step=group_state which=culprit hcontext=0x%X nt=%s esc_status=%s state=0x%X(%s) fatal_queues=0x%X "
             "note=FATAL_FAULT with a fatal-queue bitmap: the page fault killed exactly this group (RkgGroupKillVm), device "
             "still alive", S->C[0].hContext, Ktx(Nt), Ktx((NTSTATUS)St), G.state, GroupStateText(G.state), G.fatal_queues);
      } else {
        Fail(KS_N_GSTATE, "step=group_state which=culprit hcontext=0x%X nt=%s esc_status=%s state=0x%X(%s) fatal_queues=0x%X "
             "note=want state&FATAL_FAULT(0x%X) and fatal_queues!=0 after the page fault", S->C[0].hContext, Ktx(Nt),
             Ktx((NTSTATUS)St), G.state, GroupStateText(G.state), G.fatal_queues, RKGPU_PANTHOR_GROUP_STATE_FATAL_FAULT);
      }
    } else {
      Info(KS_N_GSTATE, "step=group_state which=culprit hcontext=0x%X nt=%s esc_status=%s state=0x%X(%s) fatal_queues=0x%X "
           "note=hang: record only (the KMD's 5 s job timeout has likely not fired at wait-return)", S->C[0].hContext, Ktx(Nt), Ktx((NTSTATUS)St), G.state, GroupStateText(G.state),
           G.fatal_queues);
    }
  } else if (g_faultMode) {
    Fail(KS_N_GSTATE, "step=group_state which=culprit hcontext=0x%X nt=%s esc_status=%s note=want channel 0 + envelope 0 + "
         "FATAL_FAULT after the page fault (the device stays alive on the fault path)", S->C[0].hContext, Ktx(Nt),
         Ktx((NTSTATUS)St));
  } else {
    Info(KS_N_GSTATE, "step=group_state which=culprit hcontext=0x%X nt=%s esc_status=%s note=hang: record only (channel or "
         "envelope nonzero - device likely already DEVICE_REMOVED: < 250 ms window from wait-return)", S->C[0].hContext,
         Ktx(Nt), Ktx((NTSTATUS)St));
  }
  for (Ki = 1; Ki < S->K; Ki++) {                           // hang_multi 的无辜上下文（-Fault 恒 K=1，循环不进）
    memset(&G, 0, sizeof(G));
    if (S->C[Ki].hContext != 0) {
      (void)GroupGetStateEsc(S, S->C[Ki].hContext, &G, &Nt, &St);
      Info(KS_N_GSTATE, "step=group_state which=innocent%u hcontext=0x%X nt=%s esc_status=%s state=0x%X(%s) fatal_queues=0x%X "
           "note=record only (INNOCENT needs the TDR-time culprit marking; state fields read as 0 when the call "
           "failed - device removed / envelope error)", Ki, S->C[Ki].hContext, Ktx(Nt), Ktx((NTSTATUS)St), G.state,
           GroupStateText(G.state), G.fatal_queues);
    }
  }
  GroupGetStateEsc(S, 0, &G, &Nt, &St);                     // 不带 hContext：期望通道 0 + 信封 EINVAL
  if (Nt == 0 && St == RKGPU_ST_EINVAL) {
    Pass(KS_N_GSTATE, "step=group_state hcontext=none nt=%s esc_status=0x%08lX(EINVAL) note=NULL context handle refused: "
         "the group cannot be located without a context", Ktx(Nt),
         (unsigned long)(ULONG)St);
  } else if (Nt != 0 && g_hangMode) {
    Info(KS_N_GSTATE, "step=group_state hcontext=none nt=%s esc_status=0x%08lX note=hang: channel failed (device removed?) "
         "before the EINVAL contract could be exercised; record only", Ktx(Nt), (unsigned long)(ULONG)St);
  } else {
    Fail(KS_N_GSTATE, "step=group_state hcontext=none nt=%s esc_status=%s note=want channel 0 + envelope EINVAL for a NULL "
         "context handle", Ktx(Nt), Ktx((NTSTATUS)St));
  }
}

// hang_multi 的无辜段：上下文 1..K-1 各提交一次正常流（槽 j / 数据 [D+64j]，每上下文 64 B 布局，建页时已写好），逐个等 fence、
// 整页读回判定（SMOKE-14/15/17，判 PASS/FAIL——挂死流还没提交、设备健康，无辜上下文必须在 TDR 前完成；提交被拒 → FAIL
// + 停止后续，已 signal 的照等）。判完才轮到上下文 0 的挂死流（回 RunSmoke 的 12/13 循环）
static void
HangMultiInnocents (SMOKE *S)
{
  unsigned K = S->K, Ki;
  NTSTATUS Nt;
  DWORD    Ms;
  int      W, DataRead;

  for (Ki = 1; Ki < K; Ki++) {
    D3DKMT_SUBMITCOMMAND                     Sc;
    D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
    RKG_SUB_PRIV                              Sp;
    UINT64                                    Val = 1;

    SubPrivFill(&Sp, S->C[Ki].CsVa, KS_CS_WORDS * 8u);
    if (S->HwqPath == KS_PATH_HWQUEUE) {
      /* 门开：无辜上下文也经它自己的硬件队列提交，进度值 1，跑完时驱动把它写到进度栅栏，不另发信号 */
      D3DKMT_SUBMITCOMMANDTOHWQUEUE Sq;

      memset(&Sq, 0, sizeof(Sq));
      Sq.hHwQueue = S->C[Ki].hHwQueue;
      Sq.HwQueueProgressFenceId = Val;
      Sq.CommandBuffer = S->C[Ki].CsVa;
      Sq.CommandLength = KS_CS_WORDS * 8u;
      Sq.pPrivateDriverData = &Sp;
      Sq.PrivateDriverDataSize = (UINT)sizeof(Sp);
      Nt = D3DKMTSubmitCommandToHwQueue(&Sq);
      if (Nt != 0) {
        Fail(KS_N_SUBMIT, "step=submit_to_hwqueue i=1 ctx=%u role=innocent path=hwqueue hhwqueue=0x%X commands=0x%llX length=%u "
             "progress=%llu nt=%s note=refused by dxgkrnl; no further innocent submits", Ki, Sq.hHwQueue,
             (unsigned long long)Sq.CommandBuffer, Sq.CommandLength, (unsigned long long)Val, Ktx(Nt));
        break;
      }
      S->C[Ki].SubmitsOk = 1;
      S->C[Ki].FenceTarget = Val;
      Info(KS_N_SUBMIT, "step=submit_to_hwqueue i=1 ctx=%u role=innocent path=hwqueue hhwqueue=0x%X commands=0x%llX length=%u "
           "progress=%llu nt=%s note=normal stream on slot %u (data [D+%u]); must finish before the culprit hang submit", Ki,
           Sq.hHwQueue, (unsigned long long)Sq.CommandBuffer, Sq.CommandLength, (unsigned long long)Val, Ktx(Nt), Ki,
           Ki * KS_CTX_STRIDE);
      continue;
    }
    memset(&Sc, 0, sizeof(Sc));
    Sc.Commands = S->C[Ki].CsVa;
    Sc.CommandLength = KS_CS_WORDS * 8u;
    Sc.BroadcastContextCount = 1;
    Sc.BroadcastContext[0] = S->C[Ki].hContext;
    Sc.pPrivateDriverData = &Sp;
    Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
    Sc.NumPrimaries = 0;
    Sc.NumHistoryBuffers = 0;
    Nt = D3DKMTSubmitCommand(&Sc);
    if (Nt != 0) {
      Fail(KS_N_SUBMIT, "step=submit_command i=1 ctx=%u role=innocent commands=0x%llX length=%u nt=%s note=refused by dxgkrnl; "
           "no further innocent submits", Ki, (unsigned long long)Sc.Commands, Sc.CommandLength, Ktx(Nt));
      break;
    }
    S->C[Ki].SubmitsOk = 1;
    Info(KS_N_SUBMIT, "step=submit_command i=1 ctx=%u role=innocent commands=0x%llX length=%u hcontext=0x%X nt=%s note=normal "
         "stream on slot %u (data [D+%u]); must finish before the culprit hang submit", Ki, (unsigned long long)Sc.Commands,
         Sc.CommandLength, S->C[Ki].hContext, Ktx(Nt), Ki, Ki * KS_CTX_STRIDE);
    memset(&Sg, 0, sizeof(Sg));
    Sg.hContext = S->C[Ki].hContext;
    Sg.ObjectCount = 1;
    Sg.ObjectHandleArray = &S->C[Ki].hFence;
    Sg.MonitoredFenceValueArray = &Val;
    Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
    if (Nt != 0) {
      Fail(KS_N_SIGNAL, "step=signal_from_gpu i=1 ctx=%u role=innocent value=%llu nt=%s note=no further innocent submits", Ki,
           (unsigned long long)Val, Ktx(Nt));
      break;
    }
    S->C[Ki].FenceTarget = Val;
    Info(KS_N_SIGNAL, "step=signal_from_gpu i=1 ctx=%u role=innocent hcontext=0x%X hsync=0x%X value=%llu nt=%s", Ki,
         S->C[Ki].hContext, S->C[Ki].hFence, (unsigned long long)Val, Ktx(Nt));
  }
  for (Ki = 1; Ki < K; Ki++) {                              // 14：等无辜 fence（判 PASS/FAIL）
    UINT64 Target = S->C[Ki].FenceTarget, Now;

    if (Target == 0) {
      Info(KS_N_WAIT, "step=wait_from_cpu ctx=%u role=innocent note=no signal was issued (submit/signal failed above)", Ki);
      continue;
    }
    W = WaitFence(KS_N_WAIT, "wait_from_cpu", S->hDevice, WaitSyncOf(S, Ki), Target, g_timeoutMs, &Ms);
    Now = ReadFenceCpu(WaitCpuOf(S, Ki));
    S->C[Ki].WaitOk = (W > 0 && Now == Target);
    if (S->C[Ki].WaitOk) {
      Pass(KS_N_WAIT, "step=wait_from_cpu ctx=%u role=innocent value=%llu fence_now=%llu ms=%lu", Ki, (unsigned long long)Target,
           (unsigned long long)Now, (unsigned long)Ms);
    } else {
      Fail(KS_N_WAIT, "step=wait_from_cpu ctx=%u role=innocent value=%llu fence_now=0x%llX ms=%lu timeout_ms=%lu note=innocent "
           "context did not complete before the culprit hang submit", Ki, (unsigned long long)Target, (unsigned long long)Now,
           (unsigned long)Ms, (unsigned long)g_timeoutMs);
    }
  }
  DataRead = 0;                                             // 15：读回判定（[D+64j]==1 且 status 0；slot 0 应仍 0）
  {
    uint64_t Page[KS_PAGE / 8u];
    void    *Cpu = NULL;

    if (LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
      DataRead = 1;
      for (Ki = 1; Ki < K; Ki++) {
        uint64_t D0 = Page[Ki * (KS_CTX_STRIDE / 8u)];
        uint64_t D8 = Page[Ki * (KS_CTX_STRIDE / 8u) + 1];

        S->C[Ki].DataOk = (D0 == 1ull && (D8 & 0xFFFFFFFFull) == 0);
        if (S->C[Ki].DataOk) {
          Pass(KS_N_VERIFY, "step=verify ctx=%u role=innocent cpu_va=%p data0=0x%016llX data8=0x%016llX expect{data0=1 "
               "status=0} match=1", Ki, Cpu, (unsigned long long)D0, (unsigned long long)D8);
        } else {
          Fail(KS_N_VERIFY, "step=verify ctx=%u role=innocent cpu_va=%p data0=0x%016llX data8=0x%016llX expect{data0=1 "
               "status=0} note=innocent stream did not land [D+%u]==1 before the hang", Ki, Cpu, (unsigned long long)D0,
               (unsigned long long)D8, Ki * KS_CTX_STRIDE);
        }
      }
    } else {
      Info(KS_N_VERIFY, "step=verify ctx=1..%u note=Lock2 could not read the data page before the hang submit; innocent data "
           "verify skipped (fence verdicts above are still judged)", K - 1u);
    }
  }
  {                                                         // 17：无辜汇总（照相应步骤；fence 与数据都过才 PASS）
    unsigned FO = 0, DO = 0;

    for (Ki = 1; Ki < K; Ki++) {
      FO += (S->C[Ki].WaitOk != 0);
      DO += (S->C[Ki].DataOk != 0);
    }
    if (!DataRead) {
      Info(KS_N_CTXSUM, "step=multi_context_summary innocent_contexts=%u of %u total fences_ok=%u data_ok=%u note=data page "
           "unreadable (Lock2): judged on fences only", K - 1u, K, FO, DO);
    } else if (FO == K - 1u && DO == K - 1u) {
      Pass(KS_N_CTXSUM, "step=multi_context_summary innocent_contexts=%u of %u total fences_ok=%u data_ok=%u note=all innocent "
           "contexts finished before the culprit hang submit", K - 1u, K, FO, DO);
    } else {
      Fail(KS_N_CTXSUM, "step=multi_context_summary innocent_contexts=%u of %u total fences_ok=%u data_ok=%u note=some innocent "
           "context did not finish/verify before the hang", K - 1u, K, FO, DO);
    }
  }
}


// 19：出错后的廉价存活探测：重开一套 adapter/device，发一次 Escape 0xE01（照现有 counters 步），拆掉。默认全 INFO
// 不判——出错状态下这些 NTSTATUS 本身就是观察数据；调用脚本会紧接着跑一次正常 kmtsmoke 看能否恢复。
// hold 模式（-HoldMs > 0）下 open_adapter / create_device / 0xE01 三步**必须 SUCCESS**（hold 就是为了让 TDR 走完，
// 走完设备就该活着），任一失败 → FAIL；全过 → 一行 PASS verdict=alive。destroy/close 仍只记 INFO。
static void
LivenessProbe (SMOKE *S)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CREATEDEVICE        Cd;
  rkgpu_diag_counters        Cnt;
  NTSTATUS                   Nt;
  int32_t                    St = 0;
  int                        Judge = (g_holdMs > 0);
  int                        Alive = 0;

  if (!S->Ours) {
    return;
  }
  memset(&O, 0, sizeof(O));
  O.AdapterLuid = S->Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Judge && Nt != 0) {
    Fail(KS_N_PROBE, "step=alive_probe call=open_adapter nt=%s note=device did not survive the held TDR window", Ktx(Nt));
  } else {
    Info(KS_N_PROBE, "step=alive_probe call=open_adapter nt=%s", Ktx(Nt));
  }
  if (Nt != 0) {
    return;
  }
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = O.hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Judge && Nt != 0) {
    Fail(KS_N_PROBE, "step=alive_probe call=create_device nt=%s note=device did not survive the held TDR window", Ktx(Nt));
  } else {
    Info(KS_N_PROBE, "step=alive_probe call=create_device nt=%s hdevice=0x%X", Ktx(Nt), Cd.hDevice);
  }
  if (Nt == 0) {
    if (CountersSnap(O.hAdapter, Cd.hDevice, &Cnt, &Nt, &St)) {
      Info(KS_N_PROBE, "step=alive_probe call=counters code=0xE01 nt=%s ddi{create_context=%u submit_virtual=%u} "
           "notify_interrupt=%u note=adapter still serves open+device+escape after the run", Ktx(Nt),
           Cnt.ddi[RKGPU_DIAG_DDI_CREATECONTEXT], Cnt.ddi[RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL], Cnt.notify_interrupt);
      Alive = 1;
    } else if (Judge) {
      Fail(KS_N_PROBE, "step=alive_probe call=counters code=0xE01 nt=%s esc_status=0x%08lX note=0xE01 failed on the fresh "
           "device after the held TDR window", Ktx(Nt), (unsigned long)(ULONG)St);
    } else {
      Info(KS_N_PROBE, "step=alive_probe call=counters code=0xE01 nt=%s esc_status=0x%08lX note=0xE01 failed on the fresh device",
           Ktx(Nt), (unsigned long)(ULONG)St);
    }
    {
      D3DKMT_DESTROYDEVICE Dd;

      memset(&Dd, 0, sizeof(Dd));
      Dd.hDevice = Cd.hDevice;
      Nt = D3DKMTDestroyDevice(&Dd);
      Info(KS_N_PROBE, "step=alive_probe call=destroy_device nt=%s", Ktx(Nt));
    }
  }
  {
    D3DKMT_CLOSEADAPTER C;

    memset(&C, 0, sizeof(C));
    C.hAdapter = O.hAdapter;
    Nt = D3DKMTCloseAdapter(&C);
    Info(KS_N_PROBE, "step=alive_probe call=close_adapter nt=%s", Ktx(Nt));
  }
  if (Judge && Alive) {
    Pass(KS_N_PROBE, "step=alive_probe verdict=alive note=open+create_device+0xE01 all succeeded after the held TDR window");
  }
}

// ---- 出错设备是否被系统置错（-Hang 的作业超时收尾与 -FatalPreempt 的肇事设备共用） ------------------------------
//
// 驱动杀组一律按原因上报：软件调度报 DMA_PAGE_FAULTED（地址 0、厂商码），硬件调度报
// GPU_ENGINE_TIMEOUT 并在 ResetHwEngine 里作废硬件上下文（driver/killplan.h 文件头）。WDK 对类型 9 的规定：GPU 出了
// 需要系统做恢复动作的错误时报它，恢复动作举的例子是把正在运行的包所在的设备置错，或复位 GPU
// [ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_interrupt_type.md:91]。
// 系统据此把出错作业所属的 D3DKMT 设备置错，同一进程的其他设备不受影响。
// 用户态看得到两样，任一成立即算置错：该设备的栅栏被信号到 UINT64_MAX（开发板实测：-Fault 的页错误上报之后 16 ms
// fence_now=0xFFFFFFFFFFFFFFFF，test/data/board/20261027-pkg0034/3-t4b-s1-0034.txt:1998）；D3DKMTGetDeviceState
// 的执行状态不再是 ACTIVE（开发板实测：页错误之后为 7 = ERROR_DMAPAGEFAULT，docs/d3d-umd/gallium/device-lost/platform.md）。

// 设备的执行状态（D3DKMT_DEVICESTATE_EXECUTION）。查询失败时 *State = 0，返回值是查询本身的 NTSTATUS
static NTSTATUS
DevExecState (D3DKMT_HANDLE hDevice, int *State)
{
  D3DKMT_GETDEVICESTATE G;
  NTSTATUS              Nt;

  *State = 0;
  if (hDevice == 0) {
    return (NTSTATUS)0xC0000008L;                      // STATUS_INVALID_HANDLE：没有设备可查
  }
  memset(&G, 0, sizeof(G));
  G.hDevice = hDevice;
  G.StateType = D3DKMT_DEVICESTATE_EXECUTION;
  Nt = D3DKMTGetDeviceState(&G);
  if (Nt == 0) {
    *State = (int)G.ExecutionState;
  }
  return Nt;
}

static const char *
DevExecName (int State)
{
  switch (State) {
  case D3DKMT_DEVICEEXECUTION_ACTIVE:              return "active";
  case D3DKMT_DEVICEEXECUTION_RESET:               return "reset";
  case D3DKMT_DEVICEEXECUTION_HUNG:                return "hung";
  case D3DKMT_DEVICEEXECUTION_STOPPED:             return "stopped";
  case D3DKMT_DEVICEEXECUTION_ERROR_OUTOFMEMORY:   return "error_outofmemory";
  case D3DKMT_DEVICEEXECUTION_ERROR_DMAFAULT:      return "error_dmafault";
  case D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT:  return "error_dmapagefault";
  default:                                         return "unknown";
  }
}

// 纯函数：栅栏已饱和，或执行状态查到了且不是 ACTIVE → 1（设备已被系统置错）
static int
DevRemoved (UINT64 FenceNow, NTSTATUS ExecNt, int ExecState)
{
  return (FenceNow == KS_FENCE_TDR) || (ExecNt == 0 && ExecState != (int)D3DKMT_DEVICEEXECUTION_ACTIVE);
}

// -Hang 的 SMOKE-18：等待在超时之前返回（事件到）、耗时 >= KS_HANG_TDR_MIN_MS，且 0xE01 的四个复位计数（reset_engine /
// reset_from_timeout / restart_from_timeout / collect_dbg_info）取到了、都没动 → 不是超时恢复，是驱动自己的作业超时
// 杀了组。再按肇事设备分：被置错 → KS_HANG_JT_REMOVED（PASS job_timeout_observed）；没被置错 → KS_HANG_JT_UNREPORTED
// （FAIL job_timeout_unreported：杀组没有上报，应用拿到的移除原因是 S_OK，即按原因上报之前的旧驱动的现象）。其余 → KS_HANG_JT_NONE，
// 由调用方按超时恢复（hang_observed）或别的分支判。纯函数，-selftest-devstate 用板上读数核。
#define KS_HANG_JT_NONE       0
#define KS_HANG_JT_REMOVED    1
#define KS_HANG_JT_UNREPORTED 2

static int
HangJtVerdict (int Ev, DWORD Ms, int HaveCnt, int ResetMoved, int Removed)
{
  if (Ev != 1 || Ms < KS_HANG_TDR_MIN_MS || !HaveCnt || ResetMoved) {
    return KS_HANG_JT_NONE;
  }
  return Removed ? KS_HANG_JT_REMOVED : KS_HANG_JT_UNREPORTED;
}

// 隐藏自测入口（-selftest-devstate）：上面两条判定按板上读数跑一遍。读数出处：
//  - 作业超时杀组、按原因上报之前的驱动：fence_now=0x1、wait_ms=5031、四个复位计数与基线相同（关闭硬件调度的整套回归，
//    tools/test/cases/tools/04-stage2-rounds.ps1 的 $board2337）；设备仍可用（应用拿到 S_OK），执行状态按 ACTIVE 记。
//  - 超时恢复：fence_now=UINT64_MAX、wait_ms=2266（3g）与 2031（3i），TDR 后旧设备的快照取不到
//    （test/data/board/20261027-pkg0034/3-t4b-s1-0034.txt:2099、:2227）。
//  - 页错误上报：fence_now=UINT64_MAX、wait_ms=16（同一文件 :1998）；执行状态 7（device-lost/platform.md）。
//  - -FatalPreempt 两个上下文共用一个设备、按原因上报之前的驱动：fences{ctx0=1 ctx1=4}（同一文件 :6292）。
static int
DevStateSelftest (void)
{
  static const struct {
    const char *Name;
    UINT64      Fence;
    NTSTATUS    ExecNt;
    int         ExecState;
    int         Expect;
  } Rm[] = {
    { "fault-board-saturated",         KS_FENCE_TDR, 0,                    D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT, 1 },
    { "fault-saturated-query-failed",  KS_FENCE_TDR, (NTSTATUS)0xC00002B6L, 0,                                        1 },
    { "hwqueue-progress-not-saturated",0x1ull,       0,                    D3DKMT_DEVICEEXECUTION_RESET,              1 },
    { "fp-board-0034-culprit-ctx0",    0x1ull,       0,                    D3DKMT_DEVICEEXECUTION_ACTIVE,             0 },
    { "fp-board-0034-competing-ctx1",  0x4ull,       0,                    D3DKMT_DEVICEEXECUTION_ACTIVE,             0 },
    { "fence-only-query-failed",       0x1ull,       (NTSTATUS)0xC0000008L, 0,                                        0 },
  };
  static const struct {
    const char *Name;
    int         Ev;
    DWORD       Ms;
    int         HaveCnt;
    int         ResetMoved;
    UINT64      Fence;
    int         ExecState;
    int         Expect;
  } Jt[] = {
    { "board-job-timeout-before-report", 1, 5031u,  1, 0, 0x1ull,       D3DKMT_DEVICEEXECUTION_ACTIVE,             KS_HANG_JT_UNREPORTED },
    { "job-timeout-dma-page-fault",    1, 5031u,  1, 0, KS_FENCE_TDR, D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT, KS_HANG_JT_REMOVED },
    { "job-timeout-hwqueue-reset",     1, 5031u,  1, 0, 0x1ull,       D3DKMT_DEVICEEXECUTION_RESET,              KS_HANG_JT_REMOVED },
    { "board-tdr-3g-no-snapshot",      1, 2266u,  0, 0, KS_FENCE_TDR, D3DKMT_DEVICEEXECUTION_RESET,              KS_HANG_JT_NONE },
    { "board-tdr-3i-reset-counted",    1, 2031u,  1, 1, KS_FENCE_TDR, D3DKMT_DEVICEEXECUTION_RESET,              KS_HANG_JT_NONE },
    { "board-fault-16ms",              1, 16u,    1, 0, KS_FENCE_TDR, D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT, KS_HANG_JT_NONE },
    { "wait-timeout",                  0, 10000u, 1, 0, 0x0ull,       D3DKMT_DEVICEEXECUTION_ACTIVE,             KS_HANG_JT_NONE },
  };
  const char *JtNames[3] = { "none", "job_timeout_observed", "job_timeout_unreported" };
  unsigned    I;
  int         Bad = 0;

  for (I = 0; I < sizeof(Rm) / sizeof(Rm[0]); I++) {
    int Got = DevRemoved(Rm[I].Fence, Rm[I].ExecNt, Rm[I].ExecState);

    Say("DEV-REMOVED %s fence=0x%llX exec_nt=0x%08lX exec_state=%d(%s) expect=%d got=%d", Rm[I].Name,
        (unsigned long long)Rm[I].Fence, (unsigned long)Rm[I].ExecNt, Rm[I].ExecState, DevExecName(Rm[I].ExecState),
        Rm[I].Expect, Got);
    if (Got != Rm[I].Expect) {
      Bad++;
    }
  }
  for (I = 0; I < sizeof(Jt) / sizeof(Jt[0]); I++) {
    int Rv = DevRemoved(Jt[I].Fence, 0, Jt[I].ExecState);
    int Got = HangJtVerdict(Jt[I].Ev, Jt[I].Ms, Jt[I].HaveCnt, Jt[I].ResetMoved, Rv);

    Say("HANG-JT %s event=%d wait_ms=%lu counters=%d reset_moved=%d fence=0x%llX exec_state=%d(%s) expect=%s got=%s", Jt[I].Name,
        Jt[I].Ev, (unsigned long)Jt[I].Ms, Jt[I].HaveCnt, Jt[I].ResetMoved, (unsigned long long)Jt[I].Fence, Jt[I].ExecState,
        DevExecName(Jt[I].ExecState), JtNames[Jt[I].Expect], JtNames[Got]);
    if (Got != Jt[I].Expect) {
      Bad++;
    }
  }
  Say("DEV-STATE-SELFTEST: %s (%u case(s), %d bad)", (Bad == 0) ? "PASS" : "FAIL",
      (unsigned)(sizeof(Rm) / sizeof(Rm[0]) + sizeof(Jt) / sizeof(Jt[0])), Bad);
  return (Bad == 0) ? 0 : 1;
}

// 观察链的等待 → Lock2 读回 → 判定（SMOKE-18）→ 存活探测（SMOKE-19），随后由调用方走拆除（观察模式下拆除行全 INFO）。
// 判定矩阵（一行一条，详见判定矩阵：
//   共同：数据页被写（[D] != 0）→ FAIL——流没按设计的地址走（BAD 没用上 / 编码错），这次观察作废。
//   -Fault：[D]==0 且（等待调用非 SUCCESS 或 fence==UINT64_MAX）→ PASS fault_observed；等待正常返回且 [D]==0 → INFO
//           fault_unconfirmed（页错误发生了但 KMD 把带错作业照常按序报完 vs BAD 其实有映射，用户态分不出来）；超时且
//           fence 未变 → INFO fault_not_reported（驱动没报上去）。打开硬件调度（chain_path=hwqueue）时等待必然正常
//           返回：驱动按设计把进度栅栏写成作业的值。这一路改看组的状态（0xC0A）：state&FATAL_FAULT 且 fatal_queues
//           不为 0 → PASS fault_observed，否则 INFO fault_unconfirmed。关闭硬件调度时的判法不变。
//   -Hang ：先看是不是作业超时收尾（HangJtVerdict）：等待在超时之前返回、耗时 >= KS_HANG_TDR_MIN_MS，且 0xE01 的复位
//           计数（reset_engine / reset_from_timeout / restart_from_timeout / collect_dbg_info）取到了、都没增加 → 驱动按
//           自己的 5 s 作业超时杀了组，没有走 TDR。杀组上报之后系统把这个设备置错（fence 饱和或执行状态不是
//           ACTIVE，DevRemoved）→ PASS job_timeout_observed device_removed=1；设备没被置错 → FAIL job_timeout_unreported
//           （杀组没有上报，旧驱动的现象）。两行都带等待时长、基线计数与执行状态。
//           其余：等待调用非 SUCCESS 或 fence==UINT64_MAX → PASS hang_observed（submit_to_wait_ms = 实测 TDR 时延）；
//           等待正常返回且耗时 >= KS_HANG_TDR_MIN_MS → PASS hang_observed（TDR 后 KMD 的 RestartFromTimeout 补报会把
//           fence 推到已提交值，靠时延区分）；等待正常返回且更快 → FAIL（SYNC_WAIT64 没挂住）；超时 → INFO tdr_not_seen。
static void
ObserveAfterSubmit (SMOKE *S)
{
  const char *Mode = g_faultMode ? "fault" : "hang";
  UINT64    Target = S->C[0].FenceTarget;
  NTSTATUS  WaitNt = 0;
  UINT64    FenceNow = 0;
  uint64_t  D0 = 0, Other = 0;
  int       Ev = -2, Marked, DataRead = 0;
  DWORD     Ms = 0;
  ULONGLONG Done = 0;
  rkgpu_diag_counters Cnt;
  NTSTATUS  CNt = 0;
  int32_t   CSt = 0;
  int       HaveCnt = 0;
  NTSTATUS  ExecNt = (NTSTATUS)0xC0000008L;            // -Hang 才查执行状态；没查时按"查询失败"记
  int       ExecSt = 0, ResetMoved = 0, Removed = 0, Jt = KS_HANG_JT_NONE;

  S->ObsVerdict = 0;
  snprintf(S->ObsNote, sizeof(S->ObsNote), "%s_not_run", Mode);
  if (Target == 0) {
    Info(KS_N_WAIT, "step=wait_from_cpu mode=%s note=no signal was issued for this context (submit/signal failed above); nothing "
         "to wait for", Mode);
  } else {
    const char *EvName;

    WaitNt = ObsWaitFence(S->hDevice, WaitSyncOf(S, 0), Target, g_timeoutMs, &Ev, &Ms);
    Done = GetTickCount64();
    FenceNow = ReadFenceCpu(WaitCpuOf(S, 0));
    // 判定之后要区分"超时恢复"与"驱动按作业超时杀组"。TDR 后旧设备可能已 DEVICE_REMOVED，那时快照失败，
    // 按原判据走 hang_observed；没有 TDR 时设备还活着，可以拿到计数。
    if (S->HaveBefore && CountersSnap(S->hAdapter, S->hDevice, &Cnt, &CNt, &CSt)) {
      HaveCnt = 1;
    }
    EvName = (Ev == 1) ? "signaled" : ((Ev == 0) ? "timeout" : ((Ev == -1) ? "wait_failed" : "no_event"));
    Info(KS_N_WAIT, "step=wait_from_cpu mode=%s value=%llu call_nt=%s event=%s fence_now=0x%llX%s wait_ms=%lu "
         "submit_to_wait_ms=%llu timeout_ms=%lu note=observational: no verdict from this line", Mode, (unsigned long long)Target,
         Ktx(WaitNt), EvName, (unsigned long long)FenceNow, FenceNow == KS_FENCE_TDR ? "(UINT64_MAX)" : "", (unsigned long)Ms,
         (S->SubmitT0 != 0) ? (unsigned long long)(Done - S->SubmitT0) : 0ull, (unsigned long)g_timeoutMs);
  }
  // Lock2 读数据页（观察版）：[D] 预期 0；Lock2 失败时它自己已打过 INFO（不判）
  {
    uint64_t Page[KS_PAGE / 8u];
    void    *Cpu = NULL;
    unsigned J;

    if (LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
      DataRead = 1;
      D0 = Page[0];
      for (J = 2; J < KS_PAGE / 8u; J++) {
        if (((J >> 3) > 0 && (J >> 3) < S->K && (J & 7u) <= 1u) || Page[J] == 0) {
          continue;                       // 无辜 j 的 [D+64j]/[D+64j+8] 完成后非 0 是预期；其余非 0 字才算异常
        }
        Other++;
      }
      Info(KS_N_VERIFY, "step=read_data mode=%s cpu_va=%p data0=0x%016llX data8=0x%016llX other_nonzero_words=%llu "
           "expect{data0=0 status=0} note=observational", Mode, Cpu, (unsigned long long)D0, (unsigned long long)Page[1],
           (unsigned long long)Other);
    }
  }
  Marked = (Target != 0) && (WaitNt != 0 || FenceNow == KS_FENCE_TDR);
  // -Hang：作业超时收尾（四个复位计数取到了且都没动）时再看这个设备是否被系统置错（DevRemoved）
  if (g_hangMode && Target != 0) {
    ExecNt = DevExecState(S->hDevice, &ExecSt);
    ResetMoved = HaveCnt &&
                 ((uint32_t)(Cnt.ddi[RKGPU_DIAG_DDI_RESETENGINE] - S->Before.ddi[RKGPU_DIAG_DDI_RESETENGINE]) != 0 ||
                  (uint32_t)(Cnt.ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT] - S->Before.ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT]) != 0 ||
                  (uint32_t)(Cnt.ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT] - S->Before.ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT]) != 0 ||
                  (uint32_t)(Cnt.ddi[RKGPU_DIAG_DDI_COLLECTDBGINFO] - S->Before.ddi[RKGPU_DIAG_DDI_COLLECTDBGINFO]) != 0);
    Removed = DevRemoved(FenceNow, ExecNt, ExecSt);
    Jt = HangJtVerdict(Ev, Ms, HaveCnt, ResetMoved, Removed);
  }
  if (Target == 0) {
    Info(KS_N_OBSSUM, "step=%s_unconfirmed note=no signal was issued (submit/signal failed above); the fault/hang stream may never "
         "have run; the FAIL lines above carry the cause", Mode);
  } else if (!DataRead) {
    snprintf(S->ObsNote, sizeof(S->ObsNote), "%s_unconfirmed", Mode);
    Info(KS_N_OBSSUM, "step=%s_unconfirmed note=Lock2 could not read the data page after the error; decide from the KMD log", Mode);
  } else if (D0 != 0) {
    Fail(KS_N_OBSSUM, "step=%s_not_triggered data0=0x%016llX other_nonzero_words=%llu fence_now=0x%llX wait_nt=%s event=%d "
         "wait_ms=%lu note=no %s: the stream touched the data page (BAD not used / wrong encoding - this observation is void)", Mode,
         (unsigned long long)D0, (unsigned long long)Other, (unsigned long long)FenceNow, Ktx(WaitNt), Ev, (unsigned long)Ms,
         g_faultMode ? "page fault" : "hang");
  } else if (Jt != KS_HANG_JT_NONE) {
    // 等待在超时之前返回、但 0xE01 的复位计数（ResetEngine / ResetFromTimeout / RestartFromTimeout /
    // CollectDbgInfo）都没动 → 不是 TDR，是驱动自己的作业超时杀了组。单引擎复位（EngineReset=1）只加 ResetEngine，
    // 所以四个都要查。杀组按原因上报之后，系统把这个设备置错：栅栏被信号到 UINT64_MAX（所以这一支要排在
    // Marked 之前，否则会被当成 TDR），执行状态不再是 ACTIVE；页错误上报置错的设备照样答 Escape，计数可用
    // （开发板实测：-Fault 之后同一设备的 0xC0A 成功）。TDR 之后旧设备通常已 DEVICE_REMOVED，快照失败时走下面的
    // hang_observed。同一进程新建的设备不受影响，由 SMOKE-19 的存活探测看。
    uint32_t E0 = S->Before.ddi[RKGPU_DIAG_DDI_RESETENGINE];
    uint32_t E1 = Cnt.ddi[RKGPU_DIAG_DDI_RESETENGINE];
    uint32_t F0 = S->Before.ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT];
    uint32_t F1 = Cnt.ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT];
    uint32_t R0 = S->Before.ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT];
    uint32_t R1 = Cnt.ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT];
    uint32_t C0 = S->Before.ddi[RKGPU_DIAG_DDI_COLLECTDBGINFO];
    uint32_t C1 = Cnt.ddi[RKGPU_DIAG_DDI_COLLECTDBGINFO];
    uint32_t P0 = S->Before.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND];
    uint32_t P1 = Cnt.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND];
    uint32_t D0c = S->Before.ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT];
    uint32_t D1c = Cnt.ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT];
    char     Body[768];

    snprintf(Body, sizeof(Body), "data0=0 fence_now=0x%llX%s wait_nt=%s event=1 wait_ms=%lu submit_to_wait_ms=%llu "
             "device_removed=%d exec_state=%d(%s) exec_nt=%s ddi{reset_engine=%u baseline_reset_engine=%u reset_from_timeout=%u "
             "baseline_reset_from_timeout=%u restart_from_timeout=%u baseline_restart_from_timeout=%u collect_dbg_info=%u "
             "baseline_collect_dbg_info=%u preempt=%u baseline_preempt=%u destroy_context=%u baseline_destroy_context=%u}",
             (unsigned long long)FenceNow, FenceNow == KS_FENCE_TDR ? "(UINT64_MAX)" : "", Ktx(WaitNt), (unsigned long)Ms,
             (S->SubmitT0 != 0) ? (unsigned long long)(Done - S->SubmitT0) : 0ull, Removed, ExecSt, DevExecName(ExecSt),
             Ktx(ExecNt), E1, E0, F1, F0, R1, R0, C1, C0, (uint32_t)(P1 - P0), P0, (uint32_t)(D1c - D0c), D0c);
    if (Jt == KS_HANG_JT_REMOVED) {
      S->ObsVerdict = 1;
      Pass(KS_N_OBSSUM, "step=job_timeout_observed %s note=the wait ended after %lu ms with no timeout recovery: the KMD's own "
           "job timeout killed the blocked group and reported it, and the system put this device in error (other devices "
           "are not affected, see alive_probe); confirm 'sched: job timeout: group ... waited ... ms, deadline ...' in the "
           "KMD log", Body, (unsigned long)Ms);
    } else {
      snprintf(S->ObsNote, sizeof(S->ObsNote), "job_timeout_unreported");
      Fail(KS_N_OBSSUM, "step=job_timeout_unreported %s note=the wait ended after %lu ms with no timeout recovery, but this "
           "device is still active and its fence is not saturated: the KMD killed the group without reporting it "
           "(DMA_PAGE_FAULTED with software scheduling, GPU_ENGINE_TIMEOUT with hardware scheduling), so the application "
           "sees S_OK; check the 'killed (... cause ..., report ...)' line in the KMD log", Body, (unsigned long)Ms);
    }
  } else if (Marked) {
    S->ObsVerdict = 1;
    Pass(KS_N_OBSSUM, "step=%s_observed data0=0 fence_now=0x%llX%s wait_nt=%s event=%d wait_ms=%lu submit_to_wait_ms=%llu%s", Mode,
         (unsigned long long)FenceNow, FenceNow == KS_FENCE_TDR ? "(UINT64_MAX)" : "", Ktx(WaitNt), Ev, (unsigned long)Ms,
         (S->SubmitT0 != 0) ? (unsigned long long)(Done - S->SubmitT0) : 0ull,
         g_hangMode ? " note=submit_to_wait_ms is the measured TDR latency" : "");
  } else if (g_hangMode && Ev == 1 && Ms >= KS_HANG_TDR_MIN_MS) {
    S->ObsVerdict = 1;
    Pass(KS_N_OBSSUM, "step=hang_observed data0=0 fence_now=0x%llX wait_nt=%s event=1 wait_ms=%lu submit_to_wait_ms=%llu "
         "note=fence reached the signaled value after %lu ms: timeout recovery (ResetFromTimeout/RestartFromTimeout advanced, or "
         "the counter snapshot failed after the old device was removed). A finish with neither counter advancing is reported as "
         "job_timeout_observed above; confirm from 'tdr:' vs 'sched: job timeout' in the KMD log",
         (unsigned long long)FenceNow, Ktx(WaitNt), (unsigned long)Ms,
         (S->SubmitT0 != 0) ? (unsigned long long)(Done - S->SubmitT0) : 0ull, (unsigned long)Ms);
  } else if (Ev == 1) {
    if (g_faultMode && S->HwqPath == KS_PATH_HWQUEUE) {
      // 硬件队列路径上驱动按设计把栅栏写成作业的值（不是 UINT64_MAX），SMOKE-18 的等待必然正常返回；
      // 故障要从组的状态上看：页错误已经把这个组杀掉（FATAL_FAULT + 非 0 的 fatal_queues）。
      uint32_t GState = 0, GFatal = 0;

      if (FaultGroupStateKilled(S, &GState, &GFatal)) {
        S->ObsVerdict = 1;
        snprintf(S->ObsNote, sizeof(S->ObsNote), "fault_observed");
        Pass(KS_N_OBSSUM, "step=fault_observed data0=0 fence_now=0x%llX wait_ms=%lu chain_path=hwqueue state=0x%X(%s) "
             "fatal_queues=0x%X note=the progress fence reached %llu with the data page untouched (the driver writes the job's "
             "value on the hardware queue path by design) and the group reads back FATAL_FAULT with a fatal-queue bitmap: the "
             "page fault happened and the driver killed that group", (unsigned long long)FenceNow, (unsigned long)Ms, GState,
             GroupStateText(GState), GFatal, (unsigned long long)Target);
      } else {
        snprintf(S->ObsNote, sizeof(S->ObsNote), "fault_unconfirmed");
        Info(KS_N_OBSSUM, "step=fault_unconfirmed data0=0 fence_now=0x%llX wait_ms=%lu chain_path=hwqueue state=0x%X(%s) "
             "fatal_queues=0x%X note=fence reached %llu with the data page untouched and the group is not marked killed: either "
             "BAD was actually mapped or the fault was not attributed; decide from 'vm: unhandled page fault' / 'pagefault:' in "
             "the KMD log", (unsigned long long)FenceNow, (unsigned long)Ms, GState, GroupStateText(GState), GFatal,
             (unsigned long long)Target);
      }
    } else if (g_faultMode) {
      snprintf(S->ObsNote, sizeof(S->ObsNote), "fault_unconfirmed");
      Info(KS_N_OBSSUM, "step=fault_unconfirmed data0=0 fence_now=0x%llX wait_ms=%lu note=fence reached %llu with the data page "
           "untouched: either the fault happened and the KMD still retired the faulted fence in order, or BAD was "
           "actually mapped; decide from 'vm: unhandled page fault' / 'pagefault:' in the KMD log", (unsigned long long)FenceNow,
           (unsigned long)Ms, (unsigned long long)Target);
    } else {
      Fail(KS_N_OBSSUM, "step=hang_not_triggered data0=0 fence_now=0x%llX wait_ms=%lu note=the wait returned within %u ms without "
           "TDR: SYNC_WAIT64 did not block (encoding rejected by the firmware / CS fatal killed the group); check the KMD log",
           (unsigned long long)FenceNow, (unsigned long)Ms, KS_HANG_TDR_MIN_MS);
    }
  } else {
    snprintf(S->ObsNote, sizeof(S->ObsNote), "%s", g_faultMode ? "fault_not_reported" : "tdr_not_seen");
    Info(KS_N_OBSSUM, "step=%s data0=0 fence_now=0x%llX wait_nt=%s event=%d wait_ms=%lu timeout_ms=%lu note=%s",
         g_faultMode ? "fault_not_reported" : "tdr_not_seen", (unsigned long long)FenceNow, Ktx(WaitNt), Ev, (unsigned long)Ms,
         (unsigned long)g_timeoutMs, g_faultMode ? "nothing reached user mode within the timeout (the driver did not report the "
         "fault upward); check the KMD log" : "no TDR within the timeout (firmware counts SYNC_WAIT64 as progress? VidSch quiet?); "
         "check the KMD log");
  }
  if (g_groupState) {
    GroupStateProbe(S);                                    // SMOKE-32，18 判定之后、hold 之前（越早越可能赶在判丢前）
  }
  // hold 窗口插在 18 判定之后、拆除之前——读回/判定保持 原时序（fence 刚置 UINT64_MAX、设备还答得了 Lock2 的
  // 时刻；hold 后再读，挂死的 hDevice 可能已 DEVICE_REMOVED，判定会掉成 hang_unconfirmed）。hold 期间什么都不拆
  //（读不是拆），让 ResetFromTimeout 碰到槽上挂着的组（TDR 全程 ~0.3 s，板上用 3000 足够盖住）。没提交成功过
  //（Target==0）时保持没意义，跳过。hang_multi 下 K 个上下文全在槽上，pre-reset 应报 K groups lost
  // -Bystanders 与 -HoldMs 互斥，旁观者轮在这里用 KS_BYSTANDER_HOLD_MS 的内部窗口同样保持到复位跑过，
  // 否则父进程一拆除就放行，子进程的第二次提交落在复位之前或途中
  if (g_hangMode && (g_holdMs > 0 || g_bystanders > 0)) {
    if (Target != 0) {
      HoldWatch(S);
    } else {
      Info(KS_N_HOLD, "step=hold skip=no_submit note=nothing was submitted/signaled; holding the context is pointless");
    }
  }
  if (g_hangMode && g_resubmit) {
    ResubmitAfterHold(S);                              // hold 结束之后，alive_probe 与拆除之前
  }
  LivenessProbe(S);
}

// ---- -Queues / -Wbs ------------------------------------------------

// -Wbs 的无判定 Lock2 读：只读数据页里的一个 u64（轮询用，不记 FAIL——LockRw 的失败路径会判，轮询不能）。
// 数据页重定向同 LockRw（-MapAt 下 A[2] 第 2 页）。返回 1 = 读到
static int
WbsPeekSlot (SMOKE *S, unsigned Word, uint64_t *Out)
{
  D3DKMT_LOCK2   L;
  D3DKMT_UNLOCK2 U;
  unsigned       Idx = (S->DataIdx == 2u) ? 2u : 1u, Off = (S->DataIdx == 2u) ? KS_PAGE : 0u;
  NTSTATUS       Nt;
  int            Ok = 0;

  memset(&L, 0, sizeof(L));
  L.hDevice = S->hDevice;
  L.hAllocation = S->A[Idx].h;
  Nt = D3DKMTLock2(&L);
  if (Nt == 0 && L.pData != NULL) {
    __try {
      *Out = *(volatile uint64_t *)((uint8_t *)L.pData + Off + 8ull * Word);
      Ok = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Ok = 0;
    }
  }
  if (Nt == 0) {
    memset(&U, 0, sizeof(U));
    U.hDevice = S->hDevice;
    U.hAllocation = S->A[Idx].h;
    D3DKMTUnlock2(&U);
  }
  return Ok;
}

// -Wbs ⑤：Lock2 轮询等数据页某字到 Val（每 KS_WBS_POLL_MS 一次，上限 KS_WBS_WAIT_MS = 1 s）。返回 1 = 到了；*Ms = 耗时
static int
WbsWaitSlot (SMOKE *S, unsigned Word, uint64_t Val, DWORD *Ms)
{
  ULONGLONG T0 = GetTickCount64();
  uint64_t  V = 0;

  for (;;) {
    if (WbsPeekSlot(S, Word, &V) && V == Val) {
      *Ms = (DWORD)(GetTickCount64() - T0);
      return 1;
    }
    if (GetTickCount64() - T0 >= KS_WBS_WAIT_MS) {
      break;
    }
    Sleep(KS_WBS_POLL_MS);
  }
  *Ms = (DWORD)(GetTickCount64() - T0);
  return 0;
}

// -Wbs 主序列（SMOKE-36）。上下文 A = C[0]（等待者）、B = C[1]（信号者，-Contexts 2 自动置），
// F = A 的 monitored fence（做法 A，NoGPUAccess），当前值 N（= 0）。① A 发 WaitFromGpu(F, N+1)——被拒本身就是要回答的
// 答案（FAIL + nt 进 Note）；② A 提交正常 CS（写 [D]，值 1）；③ 轮询 KS_WBS_BLOCK_MS 证明提交没完成（fence 直读 + 一次
// Lock2 读 [D]）；④ 轮 1 SignalFromCpu(F, N+1)，轮 2 B 先提交正常 CS（写 [D+64]，守"先提交后 signal"）再
// SignalFromGpu(hContext=B, F, N+1)；⑤ 每轮后 Lock2 轮询等槽位（≤ 1 s）。全程没有超过 1 s 的等待：⑤ 超时也走正常拆除
//（DestroyContext 收掉等待中的提交，开发板实测），绝不 hold 超过 Timeout，不会造成整卡 TDR。
static int
WbsRun (SMOKE *S)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU Wg;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU  Sc;
  D3DKMT_SUBMITCOMMAND                      Su;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                              Sp;
  UINT64   Val, Fn = 0, N0 = ReadFenceCpu(S->C[0].FenceCpu);
  NTSTATUS Nt;
  DWORD    AMs = 0, BMs = 0;
  int      BlockOk = 1, ADone, BDone, I;
  uint64_t D0 = 0;

  Val = N0 + 1;
  memset(&Wg, 0, sizeof(Wg));                          // ① 等待先于信号（WAIT_BEFORE_SIGNAL 的关键序）
  Wg.hContext = S->C[0].hContext;
  Wg.ObjectCount = 1;
  Wg.ObjectHandleArray = &S->C[0].hFence;
  Wg.MonitoredFenceValueArray = &Val;
  Nt = D3DKMTWaitForSynchronizationObjectFromGpu(&Wg);
  if (Nt != 0) {
    Fail(KS_N_WBS, "step=wbs_wait call=wait_from_gpu hcontext=0x%X hsync=0x%X value=%llu nt=%s note=refused: dxgkrnl would not "
         "take a GPU wait on this monitored fence (NoGPUAccess fence? d3dkmthk.h:5048) - this refusal is the answer",
         S->C[0].hContext, S->C[0].hFence, (unsigned long long)Val, Ktx(Nt));
    return 0;
  }
  Info(KS_N_WBS, "step=wbs_wait call=wait_from_gpu hcontext=0x%X hsync=0x%X value=%llu nt=%s note=accepted; VidSch holds this "
       "context's later submissions until the fence reaches the value", S->C[0].hContext, S->C[0].hFence,
       (unsigned long long)Val, Ktx(Nt));
  SubPrivFill(&Sp, S->C[0].CsVa, KS_CS_WORDS * 8u);    // ② A 的正常 CS（[D] += 1）
  memset(&Su, 0, sizeof(Su));
  Su.Commands = S->C[0].CsVa;
  Su.CommandLength = KS_CS_WORDS * 8u;
  Su.BroadcastContextCount = 1;
  Su.BroadcastContext[0] = S->C[0].hContext;
  Su.pPrivateDriverData = &Sp;
  Su.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Su);
  if (Nt != 0) {
    Fail(KS_N_WBS, "step=wbs_submit ctx=0(A) commands=0x%llX nt=%s note=submit behind the wait refused; tearing down (the wait "
         "itself is reaped by DestroyContext)", (unsigned long long)Su.Commands, Ktx(Nt));
    return 0;
  }
  Info(KS_N_WBS, "step=wbs_submit ctx=0(A) commands=0x%llX length=%u nt=%s note=this submission must stay held while the fence "
       "is below the wait value", (unsigned long long)Su.Commands, Su.CommandLength, Ktx(Nt));
  for (I = 0; I < (int)(KS_WBS_BLOCK_MS / KS_WBS_POLL_MS); I++) {   // ③ 300 ms 内不得完成
    Sleep(KS_WBS_POLL_MS);
    Fn = ReadFenceCpu(S->C[0].FenceCpu);
    if (Fn != N0) {
      BlockOk = 0;
      break;
    }
  }
  if (WbsPeekSlot(S, 0, &D0) && D0 != 0) {
    BlockOk = 0;                                       // [D] 已被写：流在信号前就跑了
  }
  Info(KS_N_WBS, "step=wbs_block poll_ms=%u fence_now=%llu slot0=0x%llX note=%s", KS_WBS_BLOCK_MS,
       (unsigned long long)Fn, (unsigned long long)D0,
       BlockOk ? "the waiter's submission stayed held before the signal" : "PREMATURE: it completed before any signal");
  memset(&Sc, 0, sizeof(Sc));                          // ④ 轮 1：CPU 信号（hDevice 级，不挂任何上下文）
  Sc.hDevice = S->hDevice;
  Sc.ObjectCount = 1;
  Sc.ObjectHandleArray = &S->C[0].hFence;
  Sc.FenceValueArray = &Val;
  Nt = D3DKMTSignalSynchronizationObjectFromCpu(&Sc);
  Info(KS_N_WBS, "step=wbs_signal round=1 call=signal_from_cpu hdevice=0x%X hsync=0x%X value=%llu nt=%s%s", S->hDevice,
       S->C[0].hFence, (unsigned long long)Val, Ktx(Nt), Nt != 0 ? " note=refused; round 2's GPU signal is the fallback" : "");
  ADone = (Nt == 0) ? WbsWaitSlot(S, 0, 1ull, &AMs) : 0;
  Info(KS_N_WBS, "step=wbs_done round=1 ctx=0(A) done=%d ms=%lu note=%s", ADone, (unsigned long)AMs,
       ADone ? "the CPU signal released the GPU wait" : "A not complete after round 1 (or the signal was refused)");
  SubPrivFill(&Sp, S->C[1].CsVa, KS_CS_WORDS * 8u);    // ④ 轮 2：B 先提交（[D+64] += 1）再从 B 信号（先提交后 signal）
  memset(&Su, 0, sizeof(Su));
  Su.Commands = S->C[1].CsVa;
  Su.CommandLength = KS_CS_WORDS * 8u;
  Su.BroadcastContextCount = 1;
  Su.BroadcastContext[0] = S->C[1].hContext;
  Su.pPrivateDriverData = &Sp;
  Su.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Su);
  Info(KS_N_WBS, "step=wbs_submit ctx=1(B) commands=0x%llX nt=%s note=B's normal stream precedes its signal (discipline)",
       (unsigned long long)Su.Commands, Ktx(Nt));
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = S->C[1].hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S->C[0].hFence;              // B 信号 A 的 fence：跨上下文 signal（与 signal_many 同一条路）
  Sg.MonitoredFenceValueArray = &Val;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  Info(KS_N_WBS, "step=wbs_signal round=2 call=signal_from_gpu hcontext=0x%X(B) hsync=0x%X value=%llu nt=%s note=recorded, "
       "not judged (a same-value GPU signal after the CPU one already fired is allowed to be a no-op)", S->C[1].hContext,
       S->C[0].hFence, (unsigned long long)Val, Ktx(Nt));
  BDone = WbsWaitSlot(S, KS_CTX_STRIDE / 8u, 1ull, &BMs);
  if (!ADone) {
    ADone = WbsWaitSlot(S, 0, 1ull, &AMs);             // ⑤ A 若轮 1 没放行，该被 B 的信号放行
  }
  Fn = ReadFenceCpu(S->C[0].FenceCpu);
  if (BlockOk && ADone && BDone) {
    Pass(KS_N_WBS, "step=wbs_summary block_ok=1 a{done=1 ms=%lu} b{done=1 ms=%lu} fence=%llu note=WAIT_BEFORE_SIGNAL holds on "
         "this stack: the wait kept A's submission held until the signal, and the fence signal (FromCpu / B's FromGpu) releases "
         "it", (unsigned long)AMs, (unsigned long)BMs, (unsigned long long)Fn);
  } else {
    Fail(KS_N_WBS, "step=wbs_summary block_ok=%d a{done=%d ms=%lu} b{done=%d ms=%lu} fence=%llu note=%s", BlockOk, ADone,
         (unsigned long)AMs, BDone, (unsigned long)BMs, (unsigned long long)Fn,
         !BlockOk ? "the submission completed BEFORE the signal (the wait did not hold it)" : (ADone ? "B's stream did not "
         "complete after its own signal" : "A was never released by either signal path (WBS unsupported here)"));
  }
  return (g_fail == 0);
}

// -Queues 的等待 / 读回 / 判定（SMOKE-33）。槽位编码：队列 i 的流把 i+1 加进 [D + 16·i]——
// 16 B 间距容纳 SYNC_ADD64 的 iter status（写 [addr+8]，v10.xml:825），i+1 让队列 0 的"跑过"可辨（写 0 分不清）。N 次
// 提交后槽 i == N·(i+1)。随后一发"只提交到最后一个队列"（QueueCount 1、QueueIndex = Q−1）证明 QueueIndex 不恒 0 也通
static int
QueuesVerify (SMOKE *S)
{
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                              Sp;
  UINT64   Target = S->C[0].FenceTarget, Val;
  uint64_t Page[KS_PAGE / 8u], Prev = 0;
  unsigned Q = S->Q, i, OkSlots = 0;
  DWORD    Ms;
  int      W, DataRead, ProbeAdv = 0;
  void    *Cpu = NULL;
  NTSTATUS Nt;

  if (Target == 0) {
    Info(KS_N_QUEUES, "step=queues_summary queues=%u note=no signal was issued (a submit/signal failed above); nothing judged "
         "here", Q);
    return 0;
  }
  W = WaitFence(KS_N_WAIT, "wait_from_cpu", S->hDevice, S->C[0].hFence, Target, g_timeoutMs, &Ms);
  if (W > 0 && ReadFenceCpu(S->C[0].FenceCpu) == Target) {
    Pass(KS_N_WAIT, "step=wait_from_cpu value=%llu fence_now=%llu ms=%lu note=the multi-queue submission completed",
         (unsigned long long)Target, (unsigned long long)ReadFenceCpu(S->C[0].FenceCpu), (unsigned long)Ms);
  } else {
    Fail(KS_N_WAIT, "step=wait_from_cpu value=%llu fence_now=0x%llX ms=%lu timeout_ms=%lu note=the multi-queue submission did "
         "not complete (some queue never ran? KMD log has the per-queue push)", (unsigned long long)Target,
         (unsigned long long)ReadFenceCpu(S->C[0].FenceCpu), (unsigned long)Ms, (unsigned long)g_timeoutMs);
  }
  DataRead = LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu);
  if (DataRead) {
    for (i = 0; i < Q; i++) {
      uint64_t D0 = Page[i * (KS_QSLOT_STRIDE / 8u)];
      uint64_t D8 = Page[i * (KS_QSLOT_STRIDE / 8u) + 1];
      uint64_t Exp = (uint64_t)S->N * (uint64_t)(i + 1u);

      if (D0 == Exp && (D8 & 0xFFFFFFFFull) == 0) {
        OkSlots++;
        Pass(KS_N_VERIFY, "step=verify q=%u slot_off=%u data=0x%016llX status=0x%016llX expect{data0=%llu status=0} match=1", i,
             i * KS_QSLOT_STRIDE, (unsigned long long)D0, (unsigned long long)D8, (unsigned long long)Exp);
      } else {
        Fail(KS_N_VERIFY, "step=verify q=%u slot_off=%u data=0x%016llX status=0x%016llX expect{data0=%llu status=0} note=queue "
             "%u never ran (0), faulted (status!=0) or ran short of N passes", i, i * KS_QSLOT_STRIDE, (unsigned long long)D0,
             (unsigned long long)D8, (unsigned long long)Exp, i);
      }
    }
    Prev = Page[(Q - 1u) * (KS_QSLOT_STRIDE / 8u)];
  }
  SubPrivFill(&Sp, S->A[0].Va + (uint64_t)(Q - 1u) * KS_CTX_STRIDE, KS_CS_WORDS * 8u);   // 尾队列探针
  Sp.Queues[0].QueueIndex = (uint8_t)(Q - 1u);
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = S->A[0].Va + (uint64_t)(Q - 1u) * KS_CTX_STRIDE;
  Sc.CommandLength = KS_CS_WORDS * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = S->C[0].hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Sc);
  Info(KS_N_SUBMIT, "step=submit_command probe=last_queue queue_count=1 queue_index=%u commands=0x%llX nt=%s note=QueueIndex "
       "must not have to be 0", Q - 1u, (unsigned long long)Sc.Commands, Ktx(Nt));
  Val = Target + 1;
  if (Nt == 0) {
    memset(&Sg, 0, sizeof(Sg));
    Sg.hContext = S->C[0].hContext;
    Sg.ObjectCount = 1;
    Sg.ObjectHandleArray = &S->C[0].hFence;
    Sg.MonitoredFenceValueArray = &Val;
    Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
    if (Nt == 0) {
      W = WaitFence(KS_N_WAIT, "wait_probe", S->hDevice, S->C[0].hFence, Val, g_timeoutMs, &Ms);
      if (W > 0 && LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
        ProbeAdv = (Page[(Q - 1u) * (KS_QSLOT_STRIDE / 8u)] == Prev + (uint64_t)Q);
      }
    }
  }
  if (Nt != 0) {
    Fail(KS_N_QUEUES, "step=queues_summary queues=%u submits=%u slots_ok=%u/%u probe{queue_index=%u nt=%s} note=last-queue-only "
         "submit/signal refused", Q, S->N, OkSlots, Q, Q - 1u, Ktx(Nt));
  } else if (!DataRead) {
    Info(KS_N_QUEUES, "step=queues_summary queues=%u submits=%u note=data page unreadable (Lock2): judged on the fence only", Q,
         S->N);
  } else if (OkSlots == Q && ProbeAdv) {
    Pass(KS_N_QUEUES, "step=queues_summary queues=%u submits=%u slots_ok=%u/%u probe{queue_index=%u advanced=%u} note=create_"
         "context(%u queues) + one SubmitCommand carrying %u independent streams + QueueIndex!=0 all work", Q, S->N, OkSlots, Q, Q - 1u, ProbeAdv ? 1u : 0u, Q, Q);
  } else {
    Fail(KS_N_QUEUES, "step=queues_summary queues=%u submits=%u slots_ok=%u/%u probe{queue_index=%u advanced=%u} note=%s", Q, S->N,
         OkSlots, Q, Q - 1u, ProbeAdv ? 1u : 0u, OkSlots != Q ? "some queue's slot did not verify" : "the last-queue probe did "
         "not advance slot Q-1 by Q");
  }
  return (g_fail == 0);
}

// ---- -VaReuse [-Rounds N]（回答：AUTO VA 是推迟后的真正销毁时才收回，还是 DestroyAllocation2 调用当时） ------------
// 64 KiB、2 MiB 各 N 轮，每轮先忙组后对照组。忙组：A1 建 + AUTO 映射 + 驻留 → 提交段 g（[D+64] += 1 起跑标记；等数据页放行字
//   [D+0xFC0] >= g，同一个字；[D] += 1）+ SignalFromGpu(g) → 起跑标记到（≤ 300 ms = started）→ 计时 DestroyAllocation2(A1，
//   Flags 0，不先 Free）→ 立刻 A2 映射 → 轮询 A2 分页 fence ≤ 200 ms（map2_done）→ inflight = [D] 没动且 fence < g → 放行（看门狗线程
//   写数据页常驻 Lock2 映射：主线程叫它放，或提交后 800 ms 自放，DestroyAllocation2 阻塞到作业完成也不死锁）→ 等 fence ≤ 1 s → A3 映射。
//   对照组 = 去掉忙作业。判定：忙轮 overlap 且 inflight → FAIL；否则忙轮全 started 且每个大小对照组都有复用 → PASS；其余 INCONCLUSIVE。
typedef struct KSVRDOG { volatile UINT64 *Rel; UINT64 Val; HANDLE Go; } KSVRDOG;   // 看门狗：放行字、放行值 g、主线程放行事件

static DWORD WINAPI
VrDog (LPVOID Arg)
{
  KSVRDOG *D = (KSVRDOG *)Arg;

  WaitForSingleObject(D->Go, KS_VR_CAP_MS);            // 超时 = 自己放行
  *D->Rel = D->Val;
  MemoryBarrier();                                     // WC 写出（RelWrite 同做法）
  return 0;
}

// 建 Sz 字节分配（Flags 0）→ AUTO 映射（BaseAddress 0）→ MakeResident；Wait 时等分页 fence（超时照 AbortNoTeardown 不拆除直接结束）
static NTSTATUS
VrMap (SMOKE *S, uint32_t Sz, int Wait, D3DKMT_HANDLE *h, UINT64 *Va, UINT64 *Fence)
{
  D3DKMT_CREATEALLOCATION     Ca = {0};
  D3DDDI_ALLOCATIONINFO2      Ai = {0};
  D3DDDI_MAPGPUVIRTUALADDRESS M = {0};
  D3DDDI_MAKERESIDENT         Mr = {0};
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;
  DWORD                       Ms = 0;
  int                         W = 1;

  AllocPrivFill(&P, 0, 3u, Sz);
  Ai.pPrivateDriverData = &P; Ai.PrivateDriverDataSize = (UINT)sizeof(P);
  Ca.hDevice = S->hDevice; Ca.NumAllocations = 1; Ca.pAllocationInfo2 = &Ai;
  if ((Nt = D3DKMTCreateAllocation2(&Ca)) != 0 || (*h = Ai.hAllocation) == 0) {
    return Nt ? Nt : (NTSTATUS)0xC0000001L;
  }
  M.hPagingQueue = S->hQueue; M.hAllocation = *h; M.SizeInPages = Sz / KS_PAGE; M.Protection.Write = 1; M.DriverProtection = RKG_PROT_NOEXEC;
  if (!KtOk(Nt = D3DKMTMapGpuVirtualAddress(&M)) || (*Va = M.VirtualAddress) == 0) {
    return KtOk(Nt) ? (NTSTATUS)0xC0000001L : Nt;
  }
  Mr.hPagingQueue = S->hQueue; Mr.NumAllocations = 1; Mr.AllocationList = h;
  if (!KtOk(Nt = D3DKMTMakeResident(&Mr))) {
    return Nt;
  }
  *Fence = (Mr.PagingFenceValue > M.PagingFenceValue) ? Mr.PagingFenceValue : M.PagingFenceValue;
  if (Wait && (W = WaitFence(KS_N_VAREUSE, "vareuse_paging_fence", S->hDevice, S->hQueueSync, *Fence, KS_PAGING_TIMEOUT_MS, &Ms)) < 0) {
    Fail(KS_N_VAREUSE, "step=vareuse_paging_fence fence=%llu ms=%lu note=timeout; no teardown", *Fence, (unsigned long)Ms);
    Say("RESULT INCONCLUSIVE mode=vareuse fails=%d note=paging fence timeout", g_fail);
    ExitProcess(3);                                    // 调用点都没有忙作业卡着
  }
  return (W > 0) ? 0 : (NTSTATUS)0xC0000001L;
}

static int
VaReuseRun (SMOKE *S)
{
  uint64_t                  Cs[KS_PAGE / 8u] = {0}, D = S->A[1].Va;
  D3DKMT_LOCK2              L = {0};
  D3DKMT_UNLOCK2            U = {0};
  D3DKMT_DESTROYALLOCATION2 Da = {0};                  // Flags 全 0（AssumeNotInUse = 0）；从不先 FreeGpuVirtualAddress（方案 B 口径）
  LARGE_INTEGER             Qf, T0, T1;
  volatile UINT64          *P;
  void                     *Cpu;
  unsigned                  N = g_vrRounds, Si, R, Mo, k, Haz = 0, StT = 0, IdleAll = 1, Bad = 0;
  UINT64                    G;

  for (G = 0; G < 2ull * N; G++) {                     // 段 g = G+1 在 CS 页 64·G，8 条 = 64 B（r0 地址、r2 = 1、r4 = g）
    uint64_t *W = &Cs[G * 8u];

    W[0] = CsMove48(0, D + 64); W[1] = CsMove48(2, 1); W[2] = CsSyncAdd64(0, 2);                 // [D+64] += 1：起跑标记
    W[3] = CsMove48(0, D + KS_REL_OFF); W[4] = CsMove48(4, G + 1u); W[5] = CsSyncWait64Ge(0, 4);    // 等放行字 >= g
    W[6] = CsMove48(0, D); W[7] = CsSyncAdd64(0, 2);                                               // [D] += 1：完成计数
  }
  L.hDevice = U.hDevice = Da.hDevice = S->hDevice; L.hAllocation = U.hAllocation = S->A[1].h; Da.AllocationCount = 1;
  if (!LockRw(S, 0, 1, Cs, 2u * N * 8u, NULL, &Cpu) || D3DKMTLock2(&L) != 0 || L.pData == NULL) {   // 数据页常驻映射
    Fail(KS_N_VAREUSE, "step=vareuse_setup note=CS page write or the persistent data-page Lock2 failed");
    return 0;
  }
  P = (volatile UINT64 *)L.pData;                      // P[0] = [D] 完成计数，P[8] = [D+64] 起跑标记，P[KS_REL_OFF/8] = 放行字
  QueryPerformanceFrequency(&Qf);
  for (Si = 0; Si < 2u && !Bad; Si++) {
    uint32_t  Sz = Si ? 0x200000u : 0x10000u;
    unsigned  C[7] = {0};                              // 忙 reuse / 忙 overlap 且 inflight / 闲 reuse / after_reuse / started / inflight / map2_done
    ULONGLONG Dm[2] = {0, 0};                          // destroy_us 最大值：忙 / 闲

    for (R = 1; R <= N && !Bad; R++) {
      for (Mo = 0; Mo < 2u && !Bad; Mo++) {            // Mo 0 = 忙组；1 = 对照组（闲时：上一个忙作业已完成、fence 已到）
        D3DKMT_HANDLE h[3] = {0, 0, 0};
        UINT64        V[3] = {0, 0, 0}, F[3] = {0, 0, 0}, Gv = (UINT64)Si * N + R;
        ULONGLONG     Us = 0, T;
        KSVRDOG       Dog;
        HANDLE        Th = NULL;
        NTSTATUS      Nt;
        DWORD         Ms = 0;
        int           Started = 0, Inflight = 0, Map2 = 0, Ov, W;
        const char   *What = "a1";

        Dog.Rel = &P[KS_REL_OFF / 8u]; Dog.Val = Gv; Dog.Go = NULL;
        if ((Nt = VrMap(S, Sz, 1, &h[0], &V[0], &F[0])) == 0 && Mo == 0) {   // 忙组：起看门狗 → 提交段 g + SignalFromGpu(g) → 等起跑标记
          D3DKMT_SUBMITCOMMAND                      Sc = {0};
          D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg = {0};
          RKG_SUB_PRIV                              Sp;

          What = "submit";
          SubPrivFill(&Sp, S->A[0].Va + (Gv - 1u) * KS_CTX_STRIDE, KS_CTX_STRIDE);
          Sc.Commands = Sp.Queues[0].StreamAddr; Sc.CommandLength = KS_CTX_STRIDE; Sc.BroadcastContextCount = 1;
          Sc.BroadcastContext[0] = S->C[0].hContext; Sc.pPrivateDriverData = &Sp; Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
          Sg.hContext = S->C[0].hContext; Sg.ObjectCount = 1; Sg.ObjectHandleArray = &S->C[0].hFence; Sg.MonitoredFenceValueArray = &Gv;
          Dog.Go = CreateEventA(NULL, TRUE, FALSE, NULL);
          Th = (Dog.Go != NULL) ? CreateThread(NULL, 0, VrDog, &Dog, 0, NULL) : NULL;
          Nt = (Th == NULL) ? (NTSTATUS)0xC0000001L : D3DKMTSubmitCommand(&Sc);
          Nt = (Nt != 0) ? Nt : D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
          for (T = GetTickCount64(); Nt == 0 && P[8] < Gv && GetTickCount64() - T < KS_VR_START_MS; ) {
            Sleep(1);
          }
          Started = (Nt == 0 && P[8] == Gv);
        }
        if (Nt == 0) {                                 // 计时销毁 A1，立刻 A2 映射（忙组不等 A2 的分页 fence，只轮询看它到没到）
          What = "swap";
          Da.phAllocationList = &h[0];
          QueryPerformanceCounter(&T0); Nt = D3DKMTDestroyAllocation2(&Da); QueryPerformanceCounter(&T1);
          h[0] = 0;
          Us = (ULONGLONG)(T1.QuadPart - T0.QuadPart) * 1000000ull / (ULONGLONG)Qf.QuadPart;
          Nt = (Nt != 0) ? Nt : VrMap(S, Sz, (int)Mo, &h[1], &V[1], &F[1]);
          for (T = GetTickCount64(); Mo == 0 && Nt == 0 && ReadFenceCpu(S->QueueFenceCpu) < F[1] && GetTickCount64() - T < KS_VR_MAP2_MS; ) {
            Sleep(1);
          }
          Map2 = (ReadFenceCpu(S->QueueFenceCpu) >= F[1]);
          Inflight = (Mo == 0 && P[0] == Gv - 1u && ReadFenceCpu(S->C[0].FenceCpu) < Gv);
        }
        if (Th != NULL) {                              // 放行（看门狗已超时自放时只收线程）→ 等 fence ≤ 1 s → A3 映射
          SetEvent(Dog.Go);
          WaitForSingleObject(Th, INFINITE);
          CloseHandle(Th);
          if (Nt == 0) {
            W = WaitFence(KS_N_VAREUSE, "vareuse_fence", S->hDevice, S->C[0].hFence, Gv, 1000u, &Ms);
            What = (W > 0) ? "a3" : "fence";
            Nt = (W > 0) ? VrMap(S, Sz, 1, &h[2], &V[2], &F[2]) : (NTSTATUS)((W < 0) ? 0x00000102L : 0xC0000001L);
          }
        }
        if (Dog.Go != NULL) {
          CloseHandle(Dog.Go);
        }
        if (Nt != 0) {
          Fail(KS_N_VAREUSE, "step=vareuse_%s mode=%s size=%u round=%u nt=%s ms=%lu", What, Mo ? "idle" : "busy", Sz, R, Ktx(Nt),
               (unsigned long)Ms);
          Bad = 1;
        }
        if (V[1] != 0) {                               // A2 拿到 VA 就记（含之后出错的轮：危险一旦出现就要算上）
          Ov = (V[0] < V[1] + Sz && V[1] < V[0] + Sz);
          C[Mo ? 2 : 0] += (V[1] == V[0]);
          Dm[Mo] = (Us > Dm[Mo]) ? Us : Dm[Mo];
          if (Mo == 0) {
            C[1] += (Ov && Inflight); C[3] += (V[2] == V[0]); C[4] += Started; C[5] += Inflight; C[6] += Map2;
            Say("vareuse size=%u round=%u mode=busy va1=0x%llX va2=0x%llX reuse=%d overlap=%d destroy_us=%llu va3=0x%llX reuse_after=%d "
                "started=%d inflight=%d map2_done=%d", Sz, R, V[0], V[1], V[1] == V[0], Ov, Us, V[2], V[2] == V[0], Started, Inflight, Map2);
          } else {
            Say("vareuse size=%u round=%u mode=idle va1=0x%llX va2=0x%llX reuse=%d overlap=%d destroy_us=%llu", Sz, R, V[0], V[1],
                V[1] == V[0], Ov, Us);
          }
        }
        for (k = 0; k < 3u; k++) {                     // 清 A1（出错时还在）/ A2 / A3
          Da.phAllocationList = &h[k];
          if (h[k] != 0 && (Nt = D3DKMTDestroyAllocation2(&Da)) != 0) {
            Fail(KS_N_VAREUSE, "step=vareuse_cleanup mode=%s size=%u round=%u alloc=a%u nt=%s", Mo ? "idle" : "busy", Sz, R, k + 1u, Ktx(Nt));
            Bad = 1;
          }
        }
      }
    }
    Say("vareuse_summary size=%u busy_reuse=%u/%u busy_overlap=%u/%u idle_reuse=%u/%u after_reuse=%u/%u destroy_us_max=%llu "
        "started=%u/%u inflight=%u/%u map2_done=%u/%u idle_destroy_us_max=%llu", Sz, C[0], N, C[1], N, C[2], N, C[3], N, Dm[0], C[4], N,
        C[5], N, C[6], N, Dm[1]);
    Haz += C[1]; StT += C[4]; IdleAll &= (C[2] > 0u);
  }
  (VOID)D3DKMTUnlock2(&U);
  g_vrVerdict = Haz ? 2 : ((!Bad && StT == 2u * N && IdleAll) ? 1 : 3);
  return (g_fail == 0);
}

// ---- -LongMs 长任务中途抢占 -----------------------------------------------------------------
//
// 长包 = 一段纯命令流循环（CS 自己执行 ADD_IMMEDIATE32 / BRANCH，不派着色器、不靠 SYNC_WAIT 等主机放行）：CS 一直在执行指令，固件
// 要真把正在运行的 CS 停下、存现场（指令位置 + 寄存器）才挂得起来，与着色器负载的命令流走同一条 CSG SUSPEND / RESUME 路径（panvk
// 的命令流里同样有这种循环，mesa cs_builder.h cs_while）。圈数由先跑的几个短校准包折算。副作用：开头 [D] += 1、每外圈 [D+32] += 1、
// 结尾 [D+16] += 1——包被从头重跑会让 [D] / [D+32] 超出，现场没保住（寄存器丢失）会让 [D+32] 对不上或页错误。

// ADD_IMMEDIATE32 Dst ← Src + Imm（v10m:642-647）
static uint64_t
CsAddImm32 (unsigned Dst, unsigned Src, int32_t Imm)
{
  return ((uint64_t)CS_OP_ADD_IMM32 << 56) | ((uint64_t)(Dst & 0xFFu) << 48) | ((uint64_t)(Src & 0xFFu) << 40) | (uint64_t)(uint32_t)Imm;
}

// BRANCH：寄存器 Reg != 0 时跳到"本条 + 1 + Off"条（v10m:679-684；偏移算法照 mesa cs_builder.h）
static uint64_t
CsBranchNe (unsigned Reg, int Off)
{
  return ((uint64_t)CS_OP_BRANCH << 56) | ((uint64_t)(Reg & 0xFFu) << 40) | ((uint64_t)KS_CS_COND_NEQUAL << 28) | (uint64_t)(uint16_t)Off;
}

// 13 条：[D] += 1；r5 = Outer；{ r4 = Inner；{ r4 -= 1 } while r4；[D+32] += 1；r5 -= 1 } while r5；[D+16] += 1。寄存器 r0..r7（KMD 序列用 r92..r95）
static void
CsBuildLoop (uint64_t W[KS_LP_WORDS], uint64_t D, uint32_t Outer, uint32_t Inner)
{
  W[0] = CsMove48(0, D);                               // r0:r1 = 起跑计数地址
  W[1] = CsMove48(2, 1ull);                            // r2:r3 = 1
  W[2] = CsSyncAdd64(0, 2);                            // [D] += 1
  W[3] = CsMove48(6, D + 32u);                         // r6:r7 = 外圈计数地址
  W[4] = CsMove32(5, Outer);                           // r5 = 外圈数
  W[5] = CsMove32(4, Inner);                           // [5] 外圈体：r4 = 内圈数
  W[6] = CsAddImm32(4, 4, -1);                         // [6] 内圈体：r4 -= 1
  W[7] = CsBranchNe(4, -2);                            // r4 != 0 → [6]
  W[8] = CsSyncAdd64(6, 2);                            // [D+32] += 1
  W[9] = CsAddImm32(5, 5, -1);                         // r5 -= 1
  W[10] = CsBranchNe(5, -6);                           // r5 != 0 → [5]
  W[11] = CsMove48(0, D + 16u);                        // r0:r1 = 结束计数地址
  W[12] = CsSyncAdd64(0, 2);                           // [D+16] += 1
}

// 上下文 K 交一个包（StreamVa、Bytes）：软件链 SubmitCommand + SignalFromGpu(监视栅栏, V)；硬件队列链一次
// SubmitCommandToHwQueue（进度值 V，命令流跑完时驱动把它写到该队列的进度栅栏，不另发信号）。缺省链与 -hwqueue 模式
// 的同一路提交见 RunSmoke 步 12/13 的 HwqPath 分支；带硬件队列的上下文走旧的 SubmitCommand + SignalFromGpu 被
// dxgkrnl 拒 0xC000000D（板上一轮 -FatalPreempt 与 -LongMs 都停在这一步），所以这里按路径选接口
static NTSTATUS
LpSubmit (SMOKE *S, unsigned K, uint64_t StreamVa, uint32_t Bytes, UINT64 V)
{
  D3DKMT_SUBMITCOMMAND                      Sc = {0};
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg = {0};
  RKG_SUB_PRIV                              Sp;
  NTSTATUS                                  Nt;

  SubPrivFill(&Sp, StreamVa, Bytes);
  if (S->HwqPath == KS_PATH_HWQUEUE) {
    /* 门开：提交与信号合成一次 SubmitCommandToHwQueue，完成由驱动写进度栅栏表示，监视栅栏在这条路上不参与 */
    D3DKMT_SUBMITCOMMANDTOHWQUEUE Sq;

    memset(&Sq, 0, sizeof(Sq));
    Sq.hHwQueue = S->C[K].hHwQueue;
    Sq.HwQueueProgressFenceId = V;
    Sq.CommandBuffer = StreamVa;
    Sq.CommandLength = Bytes;
    Sq.pPrivateDriverData = &Sp;
    Sq.PrivateDriverDataSize = (UINT)sizeof(Sp);
    return D3DKMTSubmitCommandToHwQueue(&Sq);
  }
  Sc.Commands = StreamVa; Sc.CommandLength = Bytes; Sc.BroadcastContextCount = 1; Sc.BroadcastContext[0] = S->C[K].hContext;
  Sc.pPrivateDriverData = &Sp; Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  if ((Nt = D3DKMTSubmitCommand(&Sc)) != 0) {
    return Nt;
  }
  Sg.hContext = S->C[K].hContext; Sg.ObjectCount = 1; Sg.ObjectHandleArray = &S->C[K].hFence; Sg.MonitoredFenceValueArray = &V;
  return D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
}

// LpSubmit 本次实际走的提交接口名（提交被拒的 FAIL 行 api= 字段：两条链的接口不同，排障要看清拒的是哪一条）
static const char *
LpSubmitApi (const SMOKE *S)
{
  return (S->HwqPath == KS_PATH_HWQUEUE) ? "SubmitCommandToHwQueue" : "SubmitCommand";
}

// 上下文 K 的完成栅栏到 V 时置 Ev（异步等待；已到则立即置）：软件链等监视栅栏，硬件队列链等该队列的进度栅栏
// （WaitSyncOf 按路径取，等待写法与 -hwqueue 模式的步 14 同一份）
static NTSTATUS
LpWaitAsync (SMOKE *S, unsigned K, UINT64 V, HANDLE Ev)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W = {0};
  D3DKMT_HANDLE                              hSync = WaitSyncOf(S, K);

  W.hDevice = S->hDevice; W.ObjectCount = 1; W.ObjectHandleArray = &hSync; W.FenceValueArray = &V; W.hAsyncEvent = Ev;
  return D3DKMTWaitForSynchronizationObjectFromCpu(&W);
}

static double
LpMs (LARGE_INTEGER A, LARGE_INTEGER B, LARGE_INTEGER F)
{
  return (double)(B.QuadPart - A.QuadPart) * 1000.0 / (double)F.QuadPart;
}

typedef struct KSLPSH { HANDLE Ev; LARGE_INTEGER T; } KSLPSH;   // 一个在途短包：完成事件、提交时刻

// 一个短包的记录：时刻（距 LongRun 入口的 0.1 ms 数）与两端的抢占计数。缺格时由这条记录给出缺格行的序号、时刻与抢占计数
typedef struct KSLPREP {
  unsigned    T0, T1;                            // 提交、完成（fence 事件被观察到）的时刻；KS_LP_T_NONE = 没取到
  unsigned    Pr0, Pr1;                          // 0xE01 的 ddi[PREEMPTCOMMAND]（VidSch 发来的抢占请求次数）：提交前、完成时的读数；
                                                 // KS_LP_PR_NONE = 没取到
} KSLPREP;

// -LongMs 短包洪泛的共享状态：校准与长包两段共用同一份负载与统计，进出函数不再传八个指针
typedef struct KSLPCTX {
  SMOKE             *S;
  volatile uint64_t *Pcs;                        // CS 页常驻映射：每次提交前改写对应在途槽的短流（LatestFlush = 0，KMD 每个
                                                 // 作业前执行 FLUSH_CACHE2.clean_inv_all，CPU 的改写必然可见）
  KSLPSH             Sh[KS_LP_INFLIGHT];         // 在途短包：完成事件、提交时刻
  KSLPREP           *Prep;                       // 每个短包一条记录（下标 = 序号 - 1；NULL = 分配失败，缺格行打不出时刻与抢占计数）
  LARGE_INTEGER      Qf, Tstart;                 // 计时频率、记录时刻的基准（LongRun 入口取一次）
  unsigned           Sub, Done;                  // 已提交、已完成的短包数
  double             MaxLat, SumLat;             // 短包提交到完成的最大 / 累计延迟
  int                Lost;                       // 设备已丢（DEVICE_REMOVED 或 fence 被 TDR 置最大值）
} KSLPCTX;

static int g_lpPreemptWarned;                    // LpPreempt 的 0xE01 快照失败只写一行原因，不刷屏

// 0xE01 的抢占计数（ddi[PREEMPTCOMMAND]）。拿不到回 KS_LP_PR_NONE。这是提交路径之外的独立 escape：一个短包提交前、完成时
// 各读一次，两次读数之间是否变化 = 该短包的提交到完成之间内核驱动是否收到过抢占请求
static unsigned
LpPreempt (KSLPCTX *X)
{
  rkgpu_diag_counters C;
  NTSTATUS            Nt;
  int32_t             St;

  if (CountersSnap(X->S->hAdapter, X->S->hDevice, &C, &Nt, &St)) {
    return C.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND];
  }
  if (!g_lpPreemptWarned) {
    g_lpPreemptWarned = 1;
    Info(KS_N_LONG, "step=short_preempt nt=%s esc_status=0x%08lX note=0xE01 snapshot failed; preempt fields read unknown",
         Ktx(Nt), (unsigned long)(ULONG)St);
  }
  return KS_LP_PR_NONE;
}

// 经常驻映射写 CS 页 OffW 起的 N 条指令并读回核对。返回 1 = 成功；0 = 失败（FAIL 已记）
static int
LpCsWords (volatile uint64_t *Pcs, unsigned OffW, const uint64_t *W, unsigned N)
{
  unsigned J;
  int      Bad = 0;

  __try {
    for (J = 0; J < N; J++) {
      Pcs[OffW + J] = W[J];
    }
    MemoryBarrier();
    for (J = 0; J < N; J++) {
      if (Pcs[OffW + J] != W[J]) {
        Bad++;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Bad = -1;
  }
  if (Bad > 0) {
    Fail(KS_N_LONG, "step=long_cs_write off=%u words=%u mismatched=%d note=CS page write did not read back", OffW, N, Bad);
    return 0;
  }
  if (Bad < 0) {
    Fail(KS_N_LONG, "step=long_cs_write off=%u words=%u note=CS page access faulted", OffW, N);
    return 0;
  }
  return 1;
}

// 时刻折成距段起点的 0.1 ms 数（u32 到约 4.97 天，够；超出记 KS_LP_T_NONE）
static unsigned
LpTenths (KSLPCTX *X, LARGE_INTEGER T)
{
  double Ms = LpMs(X->Tstart, T, X->Qf);

  return (Ms >= 4294967294.0) ? KS_LP_T_NONE : (unsigned)(Ms * 10.0 + 0.5);
}

// 交一个短包（序号 Seq = 已提交数 + 1）：先把对应在途槽的短流改写成"把 Seq 加进格 (Seq-1) % KS_LP_SLOTS"再提交并挂 fence 事件。
// 4 条短流按序号轮转（在途槽 i 用第 i 条，在途上限 4）：改写第 (Seq-1)%4 条时它的上一个用户（序号 Seq-5）早已完成
// （完成数 > Seq-5 才会补交），改写不会冲掉还在执行的流。每条短流占 CS 页一个独立的 64 B 段（KS_LP_CS_SHORT_STRIDE），
// 提交的流地址才按 64 B 对齐。记录提交时刻与当时的抢占计数。返回 1 = 已交出；0 = 失败（FAIL 已记）
static int
LpShortSubmit (KSLPCTX *X, unsigned Seq)
{
  unsigned Si = (Seq - 1u) % KS_LP_INFLIGHT;
  KSLPSH  *Xs = &X->Sh[Si];
  uint64_t W[KS_CS_WORDS];
  NTSTATUS Nt;

  W[0] = CsMove48(0, X->S->DataWriteVa + KS_LP_D_SLOTS + (uint64_t)((Seq - 1u) % KS_LP_SLOTS) * 16u);
  W[1] = CsMove48(2, (uint64_t)Seq);
  W[2] = CsSyncAdd64(0, 2);
  if (!LpCsWords(X->Pcs, (KS_LP_CS_SHORT + Si * KS_LP_CS_SHORT_STRIDE) / 8u, W, KS_CS_WORDS)) {
    return 0;
  }
  ResetEvent(Xs->Ev);
  QueryPerformanceCounter(&Xs->T);
  if (X->Prep != NULL && Seq <= KS_LP_REC_MAX) {
    X->Prep[Seq - 1u].T0 = KS_LP_T_NONE;
    X->Prep[Seq - 1u].Pr0 = LpPreempt(X);
    X->Prep[Seq - 1u].Pr1 = KS_LP_PR_NONE;
  }
  Nt = LpSubmit(X->S, 1, X->S->A[0].Va + KS_LP_CS_SHORT + (UINT64)Si * KS_LP_CS_SHORT_STRIDE, KS_CS_WORDS * 8u,
                (UINT64)Seq);
  if (Nt == 0) {
    Nt = LpWaitAsync(X->S, 1, (UINT64)Seq, Xs->Ev);
  }
  if (Nt != 0) {
    X->Lost |= (Nt == (NTSTATUS)0xC00002B6L);           // DEVICE_REMOVED
    Fail(KS_N_LONG, "step=short_submit i=%u path=%s api=%s nt=%s note=no further short submits", Seq,
         ChainPathName(X->S->HwqPath), LpSubmitApi(X->S), Ktx(Nt));
    return 0;
  }
  if (X->Prep != NULL && Seq <= KS_LP_REC_MAX) {
    X->Prep[Seq - 1u].T0 = LpTenths(X, Xs->T);
  }
  return 1;
}

// 上下文 1 补满在途短包，使 VidSch 对上下文 0 正在跑的包发抢占请求。校准包与长包都用这一份负载：
// 上下文 1 保持 KS_LP_INFLIGHT 个短包在途，超出的排在 VidSch 队列里。返回 0 = 提交被拒或设备已丢（FAIL 已记）。
static int
LpTopUp (KSLPCTX *X)
{
  while (X->Sub - X->Done < KS_LP_INFLIGHT) {
    if (!LpShortSubmit(X, X->Sub + 1u)) {
      return 0;
    }
    X->Sub++;
  }
  return 1;
}

// 一个短包的 fence 事件被观察到：记完成时刻与当时的抢占计数，计入延迟统计，完成数前进。校准、长包与收尾三处共用
static void
LpRecDone (KSLPCTX *X, LARGE_INTEGER Now)
{
  double Lat = LpMs(X->Sh[X->Done % KS_LP_INFLIGHT].T, Now, X->Qf);

  X->MaxLat = (Lat > X->MaxLat) ? Lat : X->MaxLat;
  X->SumLat += Lat;
  if (X->Prep != NULL && X->Done < KS_LP_REC_MAX) {
    X->Prep[X->Done].T1 = LpTenths(X, Now);
    if (X->Prep[X->Done].Pr0 != KS_LP_PR_NONE) {
      X->Prep[X->Done].Pr1 = LpPreempt(X);
    }
  }
  X->Done++;
}

// 上下文 0 的一个包在跑时保持短包洪泛，直到该上下文的 fence 到 Target、设备丢失或超过 LimitMs。这一段的短包完成计入
// MaxLat / SumLat（与后面的长包阶段共用同一份统计）。返回 1 = 上下文 0 的包完成；0 = 出错停下（FAIL 已记）。
static int
LpFloodTo (KSLPCTX *X, HANDLE Ev0, UINT64 Target, LARGE_INTEGER T0, double LimitMs)
{
  HANDLE        H[2];
  LARGE_INTEGER Now = {0};
  UINT64        V0, V1;
  unsigned      NH, W;

  for (;;) {
    if (!LpTopUp(X)) {
      return 0;
    }
    NH = 0;
    if (X->Done < X->Sub) {
      H[NH++] = X->Sh[X->Done % KS_LP_INFLIGHT].Ev;
    }
    H[NH++] = Ev0;
    W = WaitForMultipleObjects(NH, H, FALSE, 100u);
    QueryPerformanceCounter(&Now);
    V0 = ReadFenceCpu(WaitCpuOf(X->S, 0));             // 先看上下文 0：它的完成栅栏一到就返回，不再等这一轮短包
    V1 = ReadFenceCpu(WaitCpuOf(X->S, 1));
    if (V0 == KS_FENCE_TDR || V1 == KS_FENCE_TDR) {
      X->Lost = 1;                                     // TDR：dxgkrnl 把 fence 置最大值，所有等待都满足
      return 0;
    }
    if (V0 >= Target) {
      return 1;
    }
    if (NH == 2u && W == WAIT_OBJECT_0) {
      LpRecDone(X, Now);
    }
    if (LpMs(T0, Now, X->Qf) > LimitMs) {
      Fail(KS_N_LONG, "step=long_wait elapsed_ms=%.0f fence=%llu note=the packet on context 0 did not finish within %.0f ms",
           LpMs(T0, Now, X->Qf), (unsigned long long)V0, LimitMs);
      return 0;
    }
  }
}

// 一格的核对结果：格 k 分到的序号（k+1、k+1+KS_LP_SLOTS、…）之和应等于格里的值，iter status 应为 0；对不上或非 0 都是异常格
typedef struct KSLPSLOT {
  unsigned    K;
  UINT64      Expect, Got;
  unsigned    Status;
} KSLPSLOT;

// 扫格数组：算每格的期望和（等差数列）。返回异常格总数；前 BadMax 个异常格按格号递增记进 Bad，*NDetail 记存了几个。
// 总数与明细分开：总数用于判定与汇总，明细只存前 BadMax 个供打印。*Faults 记 status 非 0 的格数，*SumGot 记全部格的实有和
static unsigned
LpSlotScan (const UINT64 *R, unsigned Sub, KSLPSLOT *Bad, unsigned BadMax, unsigned *NDetail, unsigned *Faults,
            UINT64 *SumGot)
{
  unsigned K, NTotal = 0;

  *NDetail = 0;
  *Faults = 0;
  *SumGot = 0;
  for (K = 0; K < KS_LP_SLOTS; K++) {
    UINT64   First = (UINT64)K + 1u;
    UINT64   M = 0, Expect = 0, Got = R[KS_LP_D_SLOTS / 8u + 2u * K];
    unsigned St = (unsigned)(R[KS_LP_D_SLOTS / 8u + 2u * K + 1u] & 0xFFFFFFFFull);

    *SumGot += Got;
    if ((UINT64)Sub >= First) {
      M = ((UINT64)Sub - First) / KS_LP_SLOTS + 1u;
      Expect = M * First + (UINT64)KS_LP_SLOTS * (M * (M - 1u) / 2u);
    }
    if (St != 0) {
      (*Faults)++;
    }
    if (Got != Expect) {
      if (*NDetail < BadMax) {
        Bad[*NDetail].K = K;
        Bad[*NDetail].Expect = Expect;
        Bad[*NDetail].Got = Got;
        Bad[*NDetail].Status = St;
        (*NDetail)++;
      }
      NTotal++;
    }
  }
  return NTotal;
}

// 缺格一行：格号、缺口对应的序号（唯一异常格、缺口恰为一个序号且它确实分到这一格时才定得出，否则 0）、栅栏值（短包的
// fence 值就是它的序号）、提交与完成的时刻、提交到完成之间抢占计数是否变化。Late = 1 = 第一次读回的缺口在复读后消失
// （写入迟落，第一次读回偏早，不是 GPU 丢写），此时 expected/got 取第一次读回的值、序号取当时的缺口
static void
LpMissingLine (KSLPCTX *X, const KSLPSLOT *B, int Late, unsigned Sub, UINT64 SumShort, unsigned Done)
{
  INT64       Deficit = (INT64)B->Expect - (INT64)B->Got;   // 正 = 缺写的序号和；负 = 多写（包被重执行过）
  UINT64      Seq = 0;
  unsigned    Pr0 = KS_LP_PR_NONE, Pr1 = KS_LP_PR_NONE;
  char        Ts[24], Tc[24], Ps[64];
  const char *Note;

  // 序号定得出：缺口为正、等于全表缺口（只缺这一个序号的写入），且这个数确实分到本格（≡ 格号 + 1，模格数）
  if (Deficit > 0 && SumShort == (UINT64)Deficit && Deficit >= (INT64)B->K + 1 && (UINT64)Deficit <= (UINT64)Sub &&
      ((UINT64)Deficit - ((UINT64)B->K + 1u)) % KS_LP_SLOTS == 0) {
    Seq = (UINT64)Deficit;
  }
  if (Seq != 0 && X->Prep != NULL && Seq <= KS_LP_REC_MAX) {
    Pr0 = X->Prep[Seq - 1u].Pr0;
    Pr1 = X->Prep[Seq - 1u].Pr1;
  }
  if (Pr0 == KS_LP_PR_NONE || Pr1 == KS_LP_PR_NONE) {
    strcpy(Ps, "not_sampled");
  } else {
    snprintf(Ps, sizeof(Ps), "changed=%d pr0=%u pr1=%u", (Pr1 != Pr0), Pr0, Pr1);
  }
  if (Seq == 0 || X->Prep == NULL || Seq > KS_LP_REC_MAX ||
      X->Prep[Seq - 1u].T0 == KS_LP_T_NONE || X->Prep[Seq - 1u].T1 == KS_LP_T_NONE) {
    strcpy(Ts, "n/a");
    strcpy(Tc, "n/a");
  } else {
    snprintf(Ts, sizeof(Ts), "%.1f", (double)X->Prep[Seq - 1u].T0 / 10.0);
    snprintf(Tc, sizeof(Tc), "%.1f", (double)X->Prep[Seq - 1u].T1 / 10.0);
  }
  // 先判收尾是否走完：排空超时或长包未完时 Done < Sub，缺口可能是这个包还没跑，不能按"缺写"或"读回偏早"下结论。
  // 收尾走完后再看复读（late）与缺口符号（负 = 多写）
  if (Done < Sub) {
    Note = "the run stopped before this packet completed (short_done < short_submitted), so the slot may still be waiting on it";
  } else if (Late) {
    Note = "the deficit was gone at the recheck: the write landed after the first readback, so the fence ran ahead of the write "
           "(probe read too early, not a lost write)";
  } else if (Deficit < 0) {
    Note = "the deficit is negative (got > expected): the slot holds more than the sequences assigned to it, so a packet ran "
           "twice; this is not a lost write";
  } else {
    Note = "the deficit survived the recheck and this packet's fence was signaled (short_done == short_submitted): the packet "
           "was reported complete without its write";
  }
  Info(KS_N_LONG, "step=short_missing slot=%u seq=%llu fence=%llu expected=%llu got=%llu deficit=%lld submitted_ms=%s "
       "completed_ms=%s preempt{%s} late=%d note=%s", B->K, (unsigned long long)Seq, (unsigned long long)Seq,
       (unsigned long long)B->Expect, (unsigned long long)B->Got, (long long)Deficit, Ts, Tc, Ps, Late, Note);
}

// 上下文 0 校准后交长包；上下文 1 保持 KS_LP_INFLIGHT 个短包在途：每个短包把自己的序号加进数据页的格数组，记录提交与完成的
// 时刻与两端的抢占计数；长包完成后收完短包、读数据页核对格数组与长包副作用（SMOKE-41）。返回 1 = 走完（判定在 g_lpVerdict），
// 0 = 工具出错停下（FAIL 已记）。
static int
LongRun (SMOKE *S)
{
  uint64_t          Cs[KS_LP_WORDS] = {0};
  uint64_t          Z[KS_PAGE / 8u] = {0};
  uint64_t          D = S->DataWriteVa, CsVa = S->A[0].Va;
  uint64_t          R[KS_PAGE / 8u] = {0};
  D3DKMT_LOCK2      L = {0}, Lc = {0};
  D3DKMT_UNLOCK2    U = {0}, Uc = {0};
  volatile UINT64  *P;
  volatile uint64_t *Pcs;
  KSLPCTX           X = {0};
  KSLPSLOT          Bad1[KS_LP_SLOT_LINES], Bad2[KS_LP_SLOT_LINES];
  HANDLE            EvL, EvC, H[2];
  LARGE_INTEGER     T0, T1, Tl0, Tl1 = {0}, Now = {0};
  UINT64            F0 = 0, LongTarget, V0, V1;
  UINT64            SumGot1 = 0, SumGot2 = 0, SumGot = 0, ExpectTotal;
  NTSTATUS          Nt;
  double            CalMs = 0.0, CalMin = 0.0, CalMax = 0.0, Tmp, Total, LongMs = 0.0;
  double            Cal[KS_LP_CAL_SAMPLES] = {0};
  DWORD             Wr;
  unsigned          I, J, Samp = 0, Inner = 1u << 12, Runs = 0, CalShorts = 0, Outer = KS_LP_OUTER, InnerL, NH, F2;
  unsigned          NBad1 = 0, NBad2 = 0, NDet1 = 0, NDet2 = 0, Fault1 = 0, Fault2 = 0, NBad, Faults;
  int               LongDone = 0, Started = 0, Stop = 0, Once = 0, ShortOk = 0, LatOk = 0, Exc = 0, Exc2 = 0, W;
  int               Killed = 0, JobTimeout = 0, RatioOk = 0, Rechecked = 0;
  double            Ratio = 1.0;

  QueryPerformanceFrequency(&X.Qf);
  QueryPerformanceCounter(&X.Tstart);
  X.S = S;
  L.hDevice = U.hDevice = Lc.hDevice = Uc.hDevice = S->hDevice;
  L.hAllocation = U.hAllocation = S->A[1].h;
  if (D3DKMTLock2(&L) != 0 || L.pData == NULL) {       // 数据页常驻映射（WC；数据页 UNCACHED，GPU 写直达内存）
    Fail(KS_N_LONG, "step=long_setup note=persistent data-page Lock2 failed");
    return 0;
  }
  P = (volatile UINT64 *)L.pData;
  for (I = 0; I < KS_LP_INFLIGHT; I++) {
    X.Sh[I].Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  }
  EvL = CreateEventA(NULL, TRUE, FALSE, NULL);
  EvC = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (EvL == NULL || EvC == NULL || X.Sh[KS_LP_INFLIGHT - 1u].Ev == NULL) {
    Fail(KS_N_LONG, "step=long_setup note=CreateEvent failed gle=%lu", GetLastError());
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  // 每短包一条记录：进程内只跑一条 -LongMs 链，一次分配随进程回收（失败路径不回收，与完成事件同）
  X.Prep = (KSLPREP *)calloc(KS_LP_REC_MAX, sizeof(KSLPREP));
  if (X.Prep == NULL) {
    Info(KS_N_LONG, "step=long_setup note=short record calloc failed (%u x %u B); missing-slot lines will lack times and "
         "preempt counts", KS_LP_REC_MAX, (unsigned)sizeof(KSLPREP));
  }
  // CS 页常驻映射：整轮持有。短流每次提交前改写对应在途槽的 3 条指令，长流 / 校准流在各自提交前写一次，整页先清 0
  Lc.hAllocation = S->A[0].h;
  if (D3DKMTLock2(&Lc) != 0 || Lc.pData == NULL) {
    Fail(KS_N_LONG, "step=long_setup note=persistent CS-page Lock2 failed");
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  Pcs = (volatile uint64_t *)Lc.pData;
  X.Pcs = Pcs;
  if (!LpCsWords(Pcs, 0, Z, KS_PAGE / 8u)) {
    (VOID)D3DKMTUnlock2(&Uc);
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }

  // 1. 校准：上下文 0 交与长包同形（外 KS_LP_OUTER 圈 × 内 Inner 圈）的校准包，同时上下文 1 保持 KS_LP_INFLIGHT 个短包在途——
  //    与长包运行期间同一份抢占负载。空载校准只量到 GPU 独占时的速率，长包运行时要与短包分槽、每次切换还要挂起和恢复，
  //    开发板上按空载速率折算的 3000 ms 目标跑出 4098～4595 ms；带载样本把这段分摊计入速率，圈数才落在目标附近。
  //    校准包用异步等待（EvC），等待期间同一线程维持短包洪泛。不到 KS_LP_CAL_MIN_MS 的包算预热，不计入样本，并把 Inner 放大
  //    重来；到了以后在同一 Inner 上再取 KS_LP_CAL_SAMPLES 份，取中位数折算速率——单份样本的偏差可达数倍，中位数把单份排除。
  if (!LpTopUp(&X)) {
    (VOID)D3DKMTUnlock2(&Uc);
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  for (;;) {
    CsBuildLoop(Cs, D + KS_LP_D_CAL, KS_LP_OUTER, Inner);
    if (!LpCsWords(Pcs, KS_LP_CS_CAL / 8u, Cs, KS_LP_WORDS)) {
      (VOID)D3DKMTUnlock2(&Uc);
      (VOID)D3DKMTUnlock2(&U);
      return 0;
    }
    ResetEvent(EvC);
    QueryPerformanceCounter(&T0);
    Nt = LpSubmit(S, 0, CsVa + KS_LP_CS_CAL, KS_LP_WORDS * 8u, ++F0);
    if (Nt == 0) {
      Nt = LpWaitAsync(S, 0, F0, EvC);
    }
    W = (Nt == 0) ? LpFloodTo(&X, EvC, F0, T0, 5000.0) : 0;
    QueryPerformanceCounter(&T1);
    CalMs = LpMs(T0, T1, X.Qf);
    Runs++;
    Info(KS_N_LONG, "step=long_calibrate run=%u outer=%u inner=%u ms=%.2f fence=%llu nt=%s", Runs, KS_LP_OUTER, Inner, CalMs,
         (unsigned long long)ReadFenceCpu(WaitCpuOf(S, 0)), Ktx(Nt));
    if (Nt != 0 || W != 1 || ReadFenceCpu(WaitCpuOf(S, 0)) != F0) {
      Fail(KS_N_LONG, "step=long_calibrate run=%u path=%s api=%s nt=%s wait=%d fence=0x%llX note=calibration packet did not "
           "complete", Runs, ChainPathName(S->HwqPath), LpSubmitApi(S), Ktx(Nt), W,
           (unsigned long long)ReadFenceCpu(WaitCpuOf(S, 0)));
      (VOID)D3DKMTUnlock2(&Uc);
      (VOID)D3DKMTUnlock2(&U);
      return 0;
    }
    if (CalMs >= (double)KS_LP_CAL_MIN_MS) {
      Cal[Samp++] = CalMs;
      if (Samp >= KS_LP_CAL_SAMPLES) {
        break;
      }
    } else {
      Samp = 0;                                        // 换 Inner 后重新取样本
      if (Inner >= 0x80000000u) {
        break;
      }
      Inner = (Inner > 0x80000000u / 8u) ? 0x80000000u : Inner * ((CalMs < 4.0) ? 8u : 4u);
    }
  }
  if (Samp != 0) {                                     // 中位数；样本只有两份时取较大的那份（宁可短一点，避免作业超时）
    for (I = 0; I < Samp; I++) {
      for (J = I + 1u; J < Samp; J++) {
        if (Cal[J] < Cal[I]) {
          Tmp = Cal[I]; Cal[I] = Cal[J]; Cal[J] = Tmp;
        }
      }
    }
    CalMs = Cal[Samp / 2u];
    CalMin = Cal[0];
    CalMax = Cal[Samp - 1u];
  } else {
    CalMin = CalMax = CalMs;
  }
  Total = (double)KS_LP_OUTER * (double)Inner / CalMs * (double)g_longMs;   // 目标时长折成内圈总数
  while (Total / Outer > 4294967295.0) {
    Outer *= 2u;
  }
  InnerL = (Total / Outer < 1.0) ? 1u : (unsigned)(Total / Outer);

  // 目标时长超过作业超时时，先写明后果：校准再准也跑不完，长包会在在槽约 5 s 时被杀，这次运行量不到中途抢占。
  if (g_longMs > KS_LP_JOB_TIMEOUT_MS) {
    Info(KS_N_LONG, "step=long_target target_ms=%lu job_timeout_ms=%u note=the target is above the driver's in-slot job timeout: the "
         "KMD kills the packet after about %u ms in slot (log \"W sched: job timeout ... killing the group\"), so the loop cannot finish "
         "and the run is judged job_timeout, not a preemption failure; keep the target above 2000 ms (TdrDelay) and below %u ms",
         (unsigned long)g_longMs, KS_LP_JOB_TIMEOUT_MS, KS_LP_JOB_TIMEOUT_MS, KS_LP_JOB_TIMEOUT_MS);
  }

  // 2. 长包：上下文 0，fence = LongTarget；异步等待挂上 EvL；等它起跑（[D] == 1）
  CsBuildLoop(Cs, D + KS_LP_D_LONG, Outer, InnerL);
  if (!LpCsWords(Pcs, KS_LP_CS_LONG / 8u, Cs, KS_LP_WORDS)) {
    (VOID)D3DKMTUnlock2(&Uc);
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  LongTarget = ++F0;
  CalShorts = X.Sub;                                   // 提交长包时已交出的短包数 = 校准阶段的负载；miss 行按它比较
  QueryPerformanceCounter(&Tl0);
  Nt = LpSubmit(S, 0, CsVa + KS_LP_CS_LONG, KS_LP_WORDS * 8u, LongTarget);
  if (Nt == 0) {
    Nt = LpWaitAsync(S, 0, LongTarget, EvL);
  }
  Info(KS_N_LONG, "step=long_submit fence=%llu outer=%u inner=%u target_ms=%lu job_timeout_ms=%u rate_per_ms=%.0f "
       "cal{ms=%.2f min=%.2f max=%.2f runs=%u shorts=%u} cs_va=0x%llX data_va=0x%llX nt=%s",
       (unsigned long long)LongTarget, Outer, InnerL, (unsigned long)g_longMs, KS_LP_JOB_TIMEOUT_MS,
       (double)KS_LP_OUTER * (double)Inner / CalMs, CalMs, CalMin, CalMax, Runs, X.Sub,
       (unsigned long long)(CsVa + KS_LP_CS_LONG), (unsigned long long)(D + KS_LP_D_LONG), Ktx(Nt));
  if (Nt != 0) {
    Fail(KS_N_LONG, "step=long_submit path=%s api=%s nt=%s note=refused", ChainPathName(S->HwqPath), LpSubmitApi(S), Ktx(Nt));
    (VOID)D3DKMTUnlock2(&Uc);
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  for (QueryPerformanceCounter(&Now); !Started && LpMs(Tl0, Now, X.Qf) < (double)KS_LP_START_MS; QueryPerformanceCounter(&Now)) {
    Started = (P[KS_LP_D_LONG / 8u] != 0);
    if (!Started) {
      Sleep(1);
    }
  }
  Info(KS_N_LONG, "step=long_started started=%d after_ms=%.1f", Started, LpMs(Tl0, Now, X.Qf));

  // 3. 短包：上下文 1 保持 KS_LP_INFLIGHT 个在途，直到长包完成 / 设备丢失 / 超时（4 × 目标 + 10 s）
  while (!LongDone && !X.Lost) {
    if (!Stop && !LpTopUp(&X)) {
      Stop = 1;                                        // 短包交不出去：不再加量，长包的等待照常进行
    }
    NH = 0;
    if (X.Done < X.Sub) {
      H[NH++] = X.Sh[X.Done % KS_LP_INFLIGHT].Ev;
    }
    H[NH++] = EvL;
    Wr = WaitForMultipleObjects(NH, H, FALSE, 100u);
    QueryPerformanceCounter(&Now);
    V0 = ReadFenceCpu(WaitCpuOf(S, 0));
    V1 = ReadFenceCpu(WaitCpuOf(S, 1));
    if (V0 == KS_FENCE_TDR || V1 == KS_FENCE_TDR) {
      X.Lost = 1;                                      // TDR：dxgkrnl 把 fence 置最大值，所有等待都满足
      break;
    }
    if (NH == 2u && Wr == WAIT_OBJECT_0) {
      LpRecDone(&X, Now);
    } else if (Wr == WAIT_OBJECT_0 + NH - 1u && V0 >= LongTarget) {
      LongDone = 1;
      Tl1 = Now;
    }
    if (!LongDone && LpMs(Tl0, Now, X.Qf) > 4.0 * g_longMs + 10000.0) {
      Fail(KS_N_LONG, "step=long_wait elapsed_ms=%.0f fence=%llu note=long packet not finished within 4 x target + 10 s",
           LpMs(Tl0, Now, X.Qf), (unsigned long long)V0);
      break;
    }
  }
  LongMs = LongDone ? LpMs(Tl0, Tl1, X.Qf) : LpMs(Tl0, Now, X.Qf);

  // 4. 收在途短包（长包后完成的也算延迟）
  while (!X.Lost && X.Done < X.Sub) {
    if (WaitForSingleObject(X.Sh[X.Done % KS_LP_INFLIGHT].Ev, g_timeoutMs) != WAIT_OBJECT_0) {
      Fail(KS_N_LONG, "step=short_drain i=%u timeout_ms=%lu note=short packet not completed", X.Done + 1u,
           (unsigned long)g_timeoutMs);
      break;
    }
    QueryPerformanceCounter(&Now);
    if (ReadFenceCpu(WaitCpuOf(S, 1)) == KS_FENCE_TDR) {
      X.Lost = 1;
      break;
    }
    LpRecDone(&X, Now);
  }

  // 5. 读数据页判定：整页读进 R（长包副作用在 R[0..5]、校准计数在 R[32..36]、格数组在 KS_LP_D_SLOTS 之后）。格数组的核对在
  //    下一步：SYNC_ADD64 是同步指令（wait_mask = 0），写入先于 fence 完成，fence 全部到达后仍有的缺口才是真缺；缺口先在
  //    KS_LP_RECHECK_MS 后复读一遍，消失的是第一次读回偏早（探针侧计时，不是 GPU 丢写），还在的写 step=short_missing 一行。
  __try {
    for (I = 0; I < KS_PAGE / 8u; I++) {
      R[I] = P[I];
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Exc = 1;
  }
  if (!Exc) {
    NBad1 = LpSlotScan(R, X.Sub, Bad1, KS_LP_SLOT_LINES, &NDet1, &Fault1, &SumGot1);
    if (NBad1 != 0) {
      Sleep(KS_LP_RECHECK_MS);
      __try {
        for (I = 0; I < KS_PAGE / 8u; I++) {
          R[I] = P[I];
        }
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        Exc2 = 1;
      }
      if (!Exc2) {
        Rechecked = 1;
        NBad2 = LpSlotScan(R, X.Sub, Bad2, KS_LP_SLOT_LINES, &NDet2, &Fault2, &SumGot2);
      }
    }
  }
  NBad = (Rechecked) ? NBad2 : NBad1;                  // 复读成功取复读后的那份，否则取第一次的
  Faults = (Rechecked) ? Fault2 : Fault1;
  SumGot = (Rechecked) ? SumGot2 : SumGot1;
  ExpectTotal = (UINT64)X.Sub * ((UINT64)X.Sub + 1u) / 2u;
  (VOID)D3DKMTUnlock2(&Uc);
  (VOID)D3DKMTUnlock2(&U);
  // 6. 缺格一行：异常格总数在行数上限之内才打明细（再多属灾难场面，总数进 long_summary 与 long_counters，不打明细）。
  //    明细遍历第一次读回的 Bad1：第一次读回正常、复读才变坏的格不在 Bad1 里，只进总数。同一格复读后还在的打复读后的
  //    取值（late=0），复读后消失的打第一次读回的取值（late=1）
  if (!Exc && !X.Lost && NBad1 != 0 && NBad1 <= KS_LP_SLOT_LINES && !(Rechecked && NBad2 > KS_LP_SLOT_LINES)) {
    for (I = 0; I < NDet1; I++) {
      int Late = 0;

      if (Rechecked) {
        for (F2 = 0; F2 < NDet2; F2++) {
          if (Bad2[F2].K == Bad1[I].K) {
            break;
          }
        }
        Late = (F2 >= NDet2);
        if (Late) {
          LpMissingLine(&X, &Bad1[I], 1, X.Sub, ExpectTotal - SumGot1, X.Done);
        } else {
          LpMissingLine(&X, &Bad2[F2], 0, X.Sub, ExpectTotal - SumGot2, X.Done);
        }
      } else {
        LpMissingLine(&X, &Bad1[I], 0, X.Sub, ExpectTotal - SumGot1, X.Done);
      }
    }
  }
  Once = (!Exc && R[0] == 1u && R[2] == 1u && R[4] == Outer && ((R[1] | R[3] | R[5]) & 0xFFFFFFFFull) == 0);
  ShortOk = (!Exc && X.Sub != 0 && X.Done == X.Sub && NBad == 0 && Faults == 0 && SumGot == ExpectTotal);
  LatOk = (X.Done != 0 && X.MaxLat * 4.0 < LongMs);   // 判据"短包最大延迟远小于长包时长"：取 1/4
  // 包被杀：长包 fence 到了（驱动把被杀作业按完成上报，见 retire 行的 "reported as completed so the node keeps moving"），
  // 但循环没有运行完毕——结束计数 [D+16] 没写、外圈计数不到 Outer。探针读不到错误码：监视 fence 只带值，0xC00000B5 在驱动的
  // retire 行里；数据页的 status 字由 CS 自己写，包被杀时没有写。作业超时只在在槽累计时间超过 KS_LP_JOB_TIMEOUT_MS 时杀组，
  // 挂起的时间不计入在槽，long_ms 只会计入挂起时间、不会小于在槽时间；因此以 5000 ms 为下限，比它小的不算作业超时。
  Killed = (LongDone && !X.Lost && !Exc && !Once && R[2] == 0 && R[4] < Outer);
  JobTimeout = (Killed && LongMs >= (double)KS_LP_JOB_TIMEOUT_MS);
  Ratio = (g_longMs != 0) ? LongMs / (double)g_longMs : 1.0;   // 实测在槽时长与目标的比
  RatioOk = (Ratio >= 1.0 - KS_LP_RATIO_LIMIT && Ratio <= 1.0 + KS_LP_RATIO_LIMIT);
  g_lpVerdict = (LongDone && !X.Lost && Once && ShortOk && LatOk && g_fail == 0) ? 1 : 2;
  Info(KS_N_LONG, "step=long_counters start=%llu end=%llu outer=%llu/%u status=%llX/%llX/%llX slots_sum=%llu slots_expect=%llu "
       "slots_bad=%u slots_faults=%u recheck=%d calibration{runs=%u start=%llu end=%llu outer=%llu} readback_exception=%d "
       "killed=%d job_timeout=%d", R[0], R[2], R[4], Outer, R[1], R[3], R[5], (unsigned long long)SumGot,
       (unsigned long long)ExpectTotal, NBad, Faults, Rechecked, Runs, R[32], R[34], R[36], Exc, Killed, JobTimeout);
  // 在槽时长没落在目标 ±15% 时写明原因：对象是长包、字段是 long_ms、取值与目标之比同比率。比率偏差只随这次运行出现一次，
  // 因此只写这一行。校准比较用提交长包时保存的 CalShorts（校准阶段交出的短包数）：长包阶段的短包率是
  // (short_submitted - cal{shorts}) / long_ms，与校准短包率 cal{shorts} / cal{ms} 相比；长包正常跑完时才在 note 写偏差方向。
  if (!RatioOk) {
    Info(KS_N_LONG, "step=long_target_miss object=long_packet field=long_ms value=%.0f target_ms=%lu ratio=%.2f limit=%.2f "
         "cal{rate_per_ms=%.0f ms=%.2f shorts=%u} note=%s", LongMs, (unsigned long)g_longMs, Ratio, KS_LP_RATIO_LIMIT,
         (double)KS_LP_OUTER * (double)Inner / CalMs, CalMs, CalShorts,
         (!LongDone || X.Lost || JobTimeout || Killed)
           ? "the run did not complete normally (long_done / device_lost / killed / job_timeout), so the ratio does not measure the "
             "calibration; see step=long_summary and the KMD log"
           : ((LongMs > (double)g_longMs)
              ? "the run lost a larger share of the slot than the calibration samples: more preemption cycles per second than the "
                "samples saw (compare (short_submitted - cal{shorts}) / long_ms with cal{shorts} / cal{ms}), or the samples ran "
                "before the GPU clock settled"
              : "the run lost a smaller share of the slot than the calibration samples: fewer preemption cycles per second, so the "
                "calibrated loop count was too small"));
  }
  (g_lpVerdict == 1 ? Pass : Fail)(KS_N_LONG, "step=long_summary long_done=%d long_ms=%.0f target_ms=%lu ratio=%.2f ratio_ok=%d "
       "exactly_once=%d job_timeout=%d short_submitted=%u short_done=%u short_sum=%llu short_sum_expect=%llu short_missing=%u "
       "short_faults=%u short_max_ms=%.1f short_avg_ms=%.1f latency_ok=%d device_lost=%d%s", LongDone,
       LongMs, (unsigned long)g_longMs, Ratio, RatioOk, Once, JobTimeout, X.Sub, X.Done, (unsigned long long)SumGot,
       (unsigned long long)ExpectTotal, NBad, Faults, X.MaxLat, (X.Done != 0) ? X.SumLat / X.Done : 0.0,
       LatOk, X.Lost,
       X.Lost ? " note=device lost (TDR)"
            : (JobTimeout ? " note=job timeout: the KMD killed the long packet at its in-slot job timeout (JobTimeoutMs, 5000 ms by default; "
                             "the log has \"W sched: job timeout ... killing the group\" and \"W retire: fence ... error 0xc00000b5\"): the loop "
                             "stopped before the end counter, the fence still reached the target, so this run did not measure mid-packet "
                             "preemption - use a target above 2000 ms and below 5000 ms"
            : (Killed ? " note=the long packet was killed before its loop finished (the fence still arrived); the KMD log has the reason"
            : (!LatOk && LongDone ? " note=short packets waited behind the long one (no mid-packet preemption?)" : ""))));
  if (X.Lost) {
    g_observe = 1;                                     // 设备已丢：拆除各步只记 INFO（Destroy* 回 DEVICE_REMOVED 是预期）
  } else if (LongDone && X.Done == X.Sub) {            // 内核那边的异步等待都已满足，事件可关（否则留给进程退出回收，kmtprobe 同）
    for (I = 0; I < KS_LP_INFLIGHT; I++) {
      CloseHandle(X.Sh[I].Ev);
    }
    CloseHandle(EvL);
    CloseHandle(EvC);
  }
  return 1;
}

// ---- -FatalPreempt（CS 致命错误与挂起请求落在同一轮） -----------------------------------------------------------------
//
// 现场：上下文 1 先交 KS_FP_BLOCKERS 个阻塞包（原地等数据页的放行字），第一个占住 GPU、其余排在 VidSch 里，VidSch 因此要对
// 当前组发抢占请求；上下文 0 随后交自调用 CALL 流：CALL 的目标就是流首，每层再 CALL 一次 → 调用栈溢出 → CS_FATAL（0x4a，
// 早期的交帧流在板上就是这样）。抢占请求落在致命错误前后时，驱动当前把"CSG 挂起不 ack"判成固件不可信，升级整卡复位。
// 第一个阻塞包提交之前先用 ENGINE_CTL op 5（DEFER_FATAL，管理级 + Level 2）设 300 ms 推迟：调度线程读到的
// 下一个 CS 致命错误先不处理（事件位保持未确认），推迟期间这个 CSG 进了挂起等待就由驱动的挂起检查按致命错误收尾；不推迟
// 的话挂起请求每次都落在别的组上，两者从没在同一轮相遇（板上 4 次都没碰上）。设推迟必须在阻塞包上 GPU 之前：Level 2
// （HardwareAccess = 1）的 escape 要等 GPU 空闲才送进驱动，阻塞包不放行 GPU 就不空闲，escape 一直等到 2 s 超时复位
// 。放行字在提交后约 1 s 写（大于推迟 300 ms 加 100 ms 挂起确认上限、
// 小于 TdrDelay 2 s），观察窗口总长仍 3 s。本模式只把现场造出来并记录事实（SMOKE-44）：
// 是不是真的碰上，看 KMD 日志里的 "deferred by the test hook" 与 "CSG n suspend ended ... pending fatal error on CS"。
// 两个上下文分属两个设备（CtxDevice）：驱动按原因上报杀组之后，这次杀组也要上报（软件调度 DMA_PAGE_FAULTED、
// 硬件调度 GPU_ENGINE_TIMEOUT），系统把肇事作业所属的设备置错；共用一个设备时竞争上下文跟着被置错，device_alive、
// drained、post_ok 都不再成立。肇事上下文 0 单独一个设备，竞争上下文 1 与分配、分页队列、
// 放行字、0xE01 快照留在主设备上：竞争设备的期望不变，肇事设备另记 culprit_removed（fatal_culprit 一行）。

// 自调用 CALL：r92:r93 = 本流地址、r94 = 本流长度，CALL 回到流首。92:93/94 是内核环序言的地址 / 值寄存器
// （jobseq.c 的环序言），序言 CALL 之后它们就是可丢的临时寄存器；两条 MOV 与序言写的值相同，保留是为了流自身可读。
static void
CsBuildFatalCall (uint64_t W[3], uint64_t StreamVa)
{
  W[0] = CsMove48(KS_FP_ADDR_REG, StreamVa);
  W[1] = CsMove32(KS_FP_ADDR_REG + 2u, KS_FP_CS_BYTES);
  W[2] = CsCall(KS_FP_ADDR_REG, KS_FP_ADDR_REG + 2u);
}

// 竞争组的阻塞包：起跑标记 [D+64] += 1 → 等放行字 [D+KS_REL_OFF] >= 1 → 完成计数 [D] += 1。等放行期间组一直在 CS 上，
// 主机不写放行字它就不让出，等于一个没有校准误差的长任务（放行字由 RelWrite 写，与 -BusyMs 同一个字）。
static void
CsBuildBlocker (uint64_t W[KS_FP_BLOCK_WORDS], uint64_t D)
{
  W[0] = CsMove48(0, D + 64u);
  W[1] = CsMove48(2, 1ull);
  W[2] = CsSyncAdd64(0, 2);
  W[3] = CsMove48(0, D + KS_REL_OFF);
  W[4] = CsMove48(4, 1ull);
  W[5] = CsSyncWait64Ge(0, 4);
  W[6] = CsMove48(0, D);
  W[7] = CsSyncAdd64(0, 2);
}

// 轮询上下文 K 的完成栅栏（软件链监视栅栏 / 硬件队列链进度栅栏，WaitCpuOf 按路径取）到 V：1 = 到了，0 = 超时，
// -1 = 设备已丢（TDR 把 fence 置最大值）
static int
FpPollFence (SMOKE *S, unsigned K, UINT64 V, DWORD Ms)
{
  ULONGLONG T0 = GetTickCount64();
  UINT64    Cur;

  for (;;) {
    Cur = ReadFenceCpu(WaitCpuOf(S, K));
    if (Cur == KS_FENCE_TDR) {
      return -1;
    }
    if (Cur >= V) {
      return 1;
    }
    if (GetTickCount64() - T0 >= Ms) {
      return 0;
    }
    Sleep(1);
  }
}

// 返回 1 = 走完（判定在 g_fpVerdict），0 = 工具出错停下（FAIL 已记）
static int
FatalPreemptRun (SMOKE *S)
{
  uint64_t           Cs[KS_FP_CS_POST / 8u + KS_CS_WORDS] = {0};
  uint64_t           D = S->DataWriteVa, CsVa = S->A[0].Va;
  D3DKMT_LOCK2       L = {0};
  D3DKMT_UNLOCK2     U = {0};
  rkgpu_diag_counters After;
  volatile UINT64   *P;
  NTSTATUS           Nt, NtF, NtR, NtX;
  int32_t            St = 0;
  void              *Cpu;
  UINT64             V0, V1;
  LARGE_INTEGER      Qf, TArm0, TArm, TSub = {0}, TStart, TFatal, TRel;   // fatal_timeline 的各时刻（QPC）
  unsigned           I, Blocked = 0, Drained = 0;
  int                Started = 0, Alive = 0, PostOk = 0, HaveAfter = 0, Xs = 0, Removed = 0;

  L.hDevice = U.hDevice = S->hDevice;
  L.hAllocation = U.hAllocation = S->A[1].h;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    Fail(KS_N_FATAL, "step=fatal_setup alloc=%s page=data nt=%s pdata=%p note=persistent data-page Lock2 failed", S->A[1].Name, Ktx(Nt),
         L.pData);
    return 0;
  }
  P = (volatile UINT64 *)L.pData;

  // CS 页：0 处自调用 CALL；128 处竞争组的阻塞包；192 处善后提交用的正常流。LockRw 先清整页再写前 N 条
  CsBuildFatalCall(&Cs[KS_FP_CS_FATAL / 8u], CsVa + KS_FP_CS_FATAL);
  CsBuildBlocker(&Cs[KS_FP_CS_BLOCK / 8u], D);
  CsBuild(&Cs[KS_FP_CS_POST / 8u], D + 128u);
  if (!LockRw(S, 0, 1, Cs, KS_FP_CS_POST / 8u + KS_CS_WORDS, NULL, &Cpu)) {
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  Info(KS_N_FATAL, "step=fatal_stream cs_va=0x%llX fatal_va=0x%llX words=0x%016llX,0x%016llX,0x%016llX note=\"MOVE48 r92:r93,this; "
       "MOVE32 r94,24; CALL r92:r93,r94\" - the CALL targets the stream itself, so the CS call stack overflows (exception 0x4a); "
       "blocker_va=0x%llX words=%u", (unsigned long long)CsVa, (unsigned long long)(CsVa + KS_FP_CS_FATAL),
       (unsigned long long)Cs[0], (unsigned long long)Cs[1], (unsigned long long)Cs[2],
       (unsigned long long)(CsVa + KS_FP_CS_BLOCK), KS_FP_BLOCK_WORDS);
  Info(KS_N_FATAL, "step=fatal_devices culprit_ctx=0 culprit_device=0x%X competing_ctx=1 competing_device=0x%X note=the kill "
       "of the CS-fatal group is reported (DMA_PAGE_FAULTED with software scheduling, GPU_ENGINE_TIMEOUT with hardware "
       "scheduling) and the system puts the culprit's device in error; the competing context, the allocations, the release "
       "word and the 0xE01 snapshots stay on the other device", CtxDevice(S, 0), CtxDevice(S, 1));

  // 1. 第一个阻塞包提交之前设测试钩子（ENGINE_CTL op 5，管理级 + Level 2）：调度线程读到的下一个 CS 致命错误
  //    先不处理（事件位保持未确认），最多 KS_FP_DEFER_MS 毫秒——不推迟的话挂起请求每次都落在别的组上、
  //    致命错误与挂起从没在同一轮相遇（板上 4 次都没碰上）。必须赶在本进程的工作上 GPU 之前发：Level 2 escape 要等
  //    GPU 空闲才送进驱动，放在阻塞包之后会一直等到阻塞包超时复位、设备丢失 。
  //    设定一直保留到下一个 CS 致命错误（驱动不按时间作废，只在设备停止与整卡复位时清掉）。
  //    设定失败 = 现场造不出来，记 FAIL 停下（退出 1）
  QueryPerformanceFrequency(&Qf);
  QueryPerformanceCounter(&TArm0);
  {
    enum { FP_TOTAL = RKGPU_ESC_ARGS_OFFSET + (uint32_t)sizeof(struct rkgpu_engine_ctl) };
    uint64_t                 Buf[(FP_TOTAL + 7) / 8];
    struct rkgpu_engine_ctl *Ec = (struct rkgpu_engine_ctl *)((uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET);
    NTSTATUS                 NtD;
    int32_t                  StD = 0;

    memset(Buf, 0, sizeof(Buf));
    Ec->op = RKGPU_ENGINE_OP_DEFER_FATAL;
    Ec->timeout_ms = KS_FP_DEFER_MS;
    NtD = EscSendL2(S->hAdapter, S->hDevice, RKGPU_ESC_ENGINE_CTL, (uint32_t)sizeof(*Ec), Buf, (uint32_t)sizeof(Buf),
                    &StD);
    QueryPerformanceCounter(&TArm);
    if (NtD == 0 && StD == 0) {
      Info(KS_N_FATAL, "step=fatal_defer armed_ms=%u nt=%s note=ENGINE_CTL op 5 (admin, Level 2): the scheduler thread "
           "holds the next CS fatal up to %u ms, so the competing group's suspend request can meet it", KS_FP_DEFER_MS,
           Ktx(0), KS_FP_DEFER_MS);
    } else {
      Fail(KS_N_FATAL, "step=fatal_defer armed_ms=%u nt=%s note=could not arm the driver test hook (is this elevated and "
           "the driver a build with op 5?); without it the fatal and the suspend request do not meet, stopping",
           KS_FP_DEFER_MS, Ktx((NtD != 0) ? NtD : (NTSTATUS)StD));
      (VOID)D3DKMTUnlock2(&U);
      return 0;
    }
  }

  // 2. 竞争组：上下文 1 交 KS_FP_BLOCKERS 个阻塞包（每个 fence = i+1），等第一个起跑。等待按墙钟封顶：Sleep(1) 实际
  //    可能睡一个时钟节拍（约 15.6 ms），按循环次数计会远超上限，而这段等待也算在阻塞包的 2 s 超时里
  for (I = 0; I < KS_FP_BLOCKERS; I++) {
    Nt = LpSubmit(S, 1, CsVa + KS_FP_CS_BLOCK, KS_FP_BLOCK_WORDS * 8u, (UINT64)I + 1u);
    if (I == 0) {
      QueryPerformanceCounter(&TSub);
    }
    if (Nt != 0) {
      Fail(KS_N_FATAL, "step=fatal_blocker_submit index=%u fence=%u path=%s api=%s nt=%s note=no more blocker submits; continuing "
           "with %u", I, I + 1u, ChainPathName(S->HwqPath), LpSubmitApi(S), Ktx(Nt), Blocked);
      break;
    }
    Blocked++;
  }
  for (QueryPerformanceCounter(&TStart); ; QueryPerformanceCounter(&TStart)) {
    Started = (P[64u / 8u] != 0);
    if (Started || LpMs(TSub, TStart, Qf) >= (double)KS_FP_START_MS) {
      break;
    }
    Sleep(1);
  }
  Info(KS_N_FATAL, "step=fatal_blocker_start submitted=%u started=%d start_marker=%llu note=the first blocker occupies the GPU and "
       "waits for the release word; the rest queue in VidSch, which is what makes it preempt the running group",
       Blocked, Started, (unsigned long long)P[64u / 8u]);

  // 3. 肇事组：上下文 0 交自调用 CALL 流（fence = 1）
  NtF = LpSubmit(S, 0, CsVa + KS_FP_CS_FATAL, KS_FP_CS_BYTES, 1ull);
  QueryPerformanceCounter(&TFatal);
  (NtF != 0 ? Fail : Info)(KS_N_FATAL, "step=fatal_submit ctx=0 fence=1 path=%s api=%s stream=0x%llX bytes=%u nt=%s note=expect CS_FATAL "
       "exception 0x4a for this group", ChainPathName(S->HwqPath), LpSubmitApi(S), (unsigned long long)(CsVa + KS_FP_CS_FATAL),
       KS_FP_CS_BYTES, Ktx(NtF));

  // 4. 观察窗口（总长仍 KS_FP_WINDOW_MS = 3 s）：VidSch 的量子到期后发抢占请求，挂起等待上限 100 ms，判固件后
  //    TdrDelay 2 s 与整卡复位都在这段里。放行字在提交后 KS_FP_RELEASE_MS ≈ 1 s 写：大于推迟 300 ms 加 100 ms
  //    挂起确认上限（致命错误的收尾先落定），小于 TdrDelay 2 s（竞争组挂起期间的 fence 不被判超时）；放行后
  //    继续等 KMD 日志落盘
  Sleep(KS_FP_RELEASE_MS);
  NtR = RelWrite(S, KS_FP_BLOCKERS);
  QueryPerformanceCounter(&TRel);
  // 时间线：各时刻都相对第一个阻塞包起跑（起跑标记被看到；没起跑时是起跑等待结束），都取调用返回时。上板直接核对
  // release_ms 是否明显小于 TdrDelay 2 s，以及设推迟（defer_ms）是否早于起跑
  Info(KS_N_FATAL, "step=fatal_timeline defer_ms=%.1f defer_call_ms=%.1f blocker_submit_ms=%.1f blocker_start_ms=0.0 "
       "fatal_submit_ms=%.1f release_ms=%.1f started=%d note=ms relative to the first blocker start (the end of the start wait "
       "when started=0); the release must come well before the 2000 ms TdrDelay, otherwise VidSch resets the engine before "
       "the fatal stream can meet a suspend request", -LpMs(TArm, TStart, Qf), LpMs(TArm0, TArm, Qf), -LpMs(TSub, TStart, Qf),
       LpMs(TStart, TFatal, Qf), LpMs(TStart, TRel, Qf), Started);
  Sleep(KS_FP_WINDOW_MS - KS_FP_RELEASE_MS);
  V0 = ReadFenceCpu(WaitCpuOf(S, 0));
  V1 = ReadFenceCpu(WaitCpuOf(S, 1));
  HaveAfter = CountersSnap(S->hAdapter, S->hDevice, &After, &Nt, &St);
  // device_alive 只看竞争上下文 1 的设备：肇事上下文 0 的栅栏在它的设备被置错后饱和是预期（下面 fatal_culprit 另记）；
  // 整卡复位时两个设备的栅栏都饱和，device_alive=0
  Alive = (V1 != KS_FENCE_TDR);
  Info(KS_N_FATAL, "step=fatal_window window_ms=%u fences{ctx0=%llu ctx1=%llu} device_alive=%d counters=%s note=device_alive is "
       "the competing context's device (ctx1)", KS_FP_WINDOW_MS, (unsigned long long)V0, (unsigned long long)V1, Alive,
       HaveAfter ? "ok" : "unavailable");
  if (HaveAfter && S->HaveBefore) {
    Info(KS_N_FATAL, "step=fatal_ddi ddi{preempt=+%u reset_engine=+%u reset_from_timeout=+%u restart_from_timeout=+%u "
         "destroy_context=+%u} preempt_in_window=%d note=preempt=0 means VidSch never asked to preempt this run, so the fatal and the "
         "suspend request did not meet (the KMD log is the judge either way)",
         After.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND] - S->Before.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND],
         After.ddi[RKGPU_DIAG_DDI_RESETENGINE] - S->Before.ddi[RKGPU_DIAG_DDI_RESETENGINE],
         After.ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT] - S->Before.ddi[RKGPU_DIAG_DDI_RESETFROMTIMEOUT],
         After.ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT] - S->Before.ddi[RKGPU_DIAG_DDI_RESTARTFROMTIMEOUT],
         After.ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT] - S->Before.ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT],
         (After.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND] != S->Before.ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND]) ? 1 : 0);
  }

  // 5. 收竞争组的各阻塞包（放行字已在窗口内写过），再做一次正常提交证明这个组还能用
  for (I = 0; I < Blocked; I++) {
    int R = FpPollFence(S, 1, (UINT64)I + 1u, KS_FP_DRAIN_MS);

    if (R != 1) {
      Info(KS_N_FATAL, "step=fatal_drain index=%u fence=%u result=%d note=%s", I, I + 1u, R,
           R < 0 ? "device lost (fence is UINT64_MAX)" : "blocker did not complete before the timeout");
      break;
    }
    Drained++;
  }
  if (Drained == Blocked && Blocked != 0) {
    UINT64 V = (UINT64)Blocked + 1u;

    Nt = LpSubmit(S, 1, CsVa + KS_FP_CS_POST, KS_CS_WORDS * 8u, V);
    if (Nt == 0) {
      PostOk = (FpPollFence(S, 1, V, KS_FP_DRAIN_MS) == 1);
    }
    (Nt != 0 ? Fail : Info)(KS_N_FATAL, "step=fatal_post ctx=1 fence=%llu path=%s api=%s nt=%s post_submit_ok=%d note=the competing "
         "group still runs after the CS fatal", (unsigned long long)V, ChainPathName(S->HwqPath), LpSubmitApi(S), Ktx(Nt), PostOk);
  }
  Info(KS_N_FATAL, "step=fatal_release rel_write=%s blockers=%u drained=%u", Ktx(NtR), Blocked, Drained);
  (VOID)D3DKMTUnlock2(&U);

  // 6. 肇事设备：杀组上报之后系统把它置错（栅栏饱和或执行状态不是 ACTIVE，DevRemoved）。软件调度下要等这个提交到
  //    退役表头才报（driver/killplan.h 的 RKG_KILL_REPORT_DMA_FAULT），所以放在收包与善后提交之后读，给上报留足时间
  V0 = ReadFenceCpu(WaitCpuOf(S, 0));
  NtX = DevExecState(CtxDevice(S, 0), &Xs);
  Removed = DevRemoved(V0, NtX, Xs);
  Info(KS_N_FATAL, "step=fatal_culprit ctx=0 hdevice=0x%X fence=0x%llX%s exec_state=%d(%s) exec_nt=%s culprit_removed=%d note=%s",
       CtxDevice(S, 0), (unsigned long long)V0, V0 == KS_FENCE_TDR ? "(UINT64_MAX)" : "", Xs, DevExecName(Xs), Ktx(NtX), Removed,
       Removed ? "the system put the culprit's device in error after the kill was reported"
               : "the culprit's device is still active: the kill was not reported to the system, or the CS fatal never happened");

  g_fpVerdict = Alive ? 1 : 2;
  (g_fpVerdict == 1 ? Pass : Info)(KS_N_FATAL, "step=fatal_summary fatal_nt=%s device_alive=%d blockers=%u drained=%u post_ok=%d "
       "culprit_removed=%d verdict=%d note=%s", Ktx(NtF), Alive, Blocked, Drained, PostOk, Removed, g_fpVerdict,
       g_fpVerdict == 1 ? "the competing device and group survived; the KMD log says whether the suspend request met the fatal"
                        : "the competing device was lost after the CS fatal; the KMD log says whether the suspend request met the fatal");
  if (!Alive) {
    g_observe = 1;                                     // 设备已丢：拆除各步只记 INFO
  }
  return 1;
}

// ---- -Kill N 父子进程（做法照 kmtprobe 的 -Procs/-Kill） -----------------------------------------

static int RunSmoke (SMOKE *S);   // AliveRound 要用（定义在下方）

// 子进程：第一次 SubmitCommand SUCCESS 后（-DryRun：计划行之后、链一步不走，见 main）SetEvent 通知父进程。事件由父进程建，
// 名字 = Local\kmtsmoke-submitted-<ppid>-<i>；父进程据此在 KillDelay + (轮次 − 1) × 60 ms 后 TerminateProcess(0xDEAD)
static void
KillSignal (void)
{
  char   Name[96];
  HANDLE Ev;

  if (g_childIndex <= 0 || g_childPpid == 0 || g_killSignaled || g_childHoldGiven) {   // -Children 子进程不走 kill 的事件
    return;
  }
  g_killSignaled = 1;
  snprintf(Name, sizeof(Name), "Local\\kmtsmoke-submitted-%lu-%d", (unsigned long)g_childPpid, g_childIndex);
  Ev = OpenEventA(EVENT_MODIFY_STATE, FALSE, Name);
  if (Ev == NULL) {
    Info(KS_N_KILL, "step=kill_signal event=%s gle=%lu note=parent event not found (parent gone?)", Name, GetLastError());
    return;
  }
  SetEvent(Ev);
  CloseHandle(Ev);
  Info(KS_N_KILL, "step=kill_signal event=%s note=%s", Name,
       g_dryRun ? "dryrun child signaled before the chain; now sleeping to be killed"
                : "first SubmitCommand succeeded; the parent kills this process after its per-round delay");
}

// settle 盯的字段（前后两次读全同 = dxgkrnl 进程退出拆除落定）：建毁平衡三项 + 进程建毁 + 叶表 + DDI 分配/上下文建毁。
// 不盯 ddi[] 全组（ESCAPE 计数被 settle 读自己打拍）也不 memcmp 整段（reserved 字段口径不定）
static int
KillCountersSame (const rkgpu_diag_counters *A, const rkgpu_diag_counters *B)
{
  return A->ddi[RKGPU_DIAG_DDI_CREATECONTEXT] == B->ddi[RKGPU_DIAG_DDI_CREATECONTEXT] &&
         A->ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT] == B->ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT] &&
         A->ddi[RKGPU_DIAG_DDI_CREATEALLOCATION] == B->ddi[RKGPU_DIAG_DDI_CREATEALLOCATION] &&
         A->ddi[RKGPU_DIAG_DDI_DESTROYALLOCATION] == B->ddi[RKGPU_DIAG_DDI_DESTROYALLOCATION] &&
         A->paging_ext.kobj_map == B->paging_ext.kobj_map && A->paging_ext.kobj_unmap == B->paging_ext.kobj_unmap &&
         A->paging_ext.leaf_alloc == B->paging_ext.leaf_alloc && A->paging_ext.leaf_free == B->paging_ext.leaf_free &&
         A->alloc.created == B->alloc.created && A->alloc.destroyed == B->alloc.destroyed && A->alloc.freed == B->alloc.freed &&
         A->paging.process_created == B->paging.process_created && A->paging.process_destroyed == B->paging.process_destroyed;
}

// 杀后 settle（kmtprobe MonSnapSettled 的形态）：先等 300 ms，再每 250 ms 读 0xE01 直到盯着的字段两次相同，轮询上限 2 s。
// 返回 1 = 读数可用（*Cur = 末次快照、*Stable = 是否落定、*Ms = 含头 300 ms 的总耗时）；0 = 快照读不到（INFO，不判）
static int
KillSettle (D3DKMT_HANDLE hA, D3DKMT_HANDLE hD, const char *Tag, rkgpu_diag_counters *Cur, int *Stable, DWORD *Ms)
{
  rkgpu_diag_counters Prev;
  NTSTATUS            Nt = 0;
  int32_t             St = 0;
  ULONGLONG           T0;

  *Stable = 0;
  Sleep(KS_SETTLE_FIRST_MS);
  T0 = GetTickCount64();
  if (!CountersSnap(hA, hD, &Prev, &Nt, &St)) {
    Info(KS_N_KILL, "step=kill_settle tag=%s nt=%s esc_status=0x%08lX note=0xE01 snapshot failed; settle/balance not judged "
         "(same policy as counters_before)", Tag, Ktx(Nt), (unsigned long)(ULONG)St);
    return 0;
  }
  for (;;) {
    Sleep(KS_SETTLE_STEP_MS);
    if (!CountersSnap(hA, hD, Cur, &Nt, &St)) {
      Info(KS_N_KILL, "step=kill_settle tag=%s nt=%s esc_status=0x%08lX note=0xE01 snapshot failed mid-settle; balance not "
           "judged", Tag, Ktx(Nt), (unsigned long)(ULONG)St);
      return 0;
    }
    if (KillCountersSame(&Prev, Cur)) {
      *Stable = 1;
      break;
    }
    Prev = *Cur;
    if (GetTickCount64() - T0 >= KS_SETTLE_MAX_MS) {
      break;
    }
  }
  *Ms = (DWORD)(GetTickCount64() - T0) + KS_SETTLE_FIRST_MS;
  Info(KS_N_KILL, "step=kill_settle tag=%s settle_ms=%lu stable=%d", Tag, (unsigned long)*Ms, *Stable);
  return 1;
}

// 整个 -Kill 运行的 0xE01 增量判平衡：context 建==毁、kobj map==unmap、
// alloc created==destroyed==freed；任一不平衡 → FAIL 报差值。进程/叶表/提交/AS 刷新增量只记（INFO）。
// g_killSharedCounters（新显示路径，dwm 在 GPU 上合成）时前两对与 created/destroyed 的差值只记 INFO——0xE01 是
// 设备全局计数，dwm 的设备/分配重建会带偏它；destroyed == freed 仍判：被杀的子进程不可能销毁比自己创建还多的分配。
static void
KillBalance (const rkgpu_diag_counters *B, const rkgpu_diag_counters *A, DWORD Ms, int Stable)
{
  uint32_t CC = A->ddi[RKGPU_DIAG_DDI_CREATECONTEXT] - B->ddi[RKGPU_DIAG_DDI_CREATECONTEXT];
  uint32_t CD = A->ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT] - B->ddi[RKGPU_DIAG_DDI_DESTROYCONTEXT];
  uint32_t KM = A->paging_ext.kobj_map - B->paging_ext.kobj_map, KU = A->paging_ext.kobj_unmap - B->paging_ext.kobj_unmap;
  uint32_t Cr = A->alloc.created - B->alloc.created, De = A->alloc.destroyed - B->alloc.destroyed,
           Fr = A->alloc.freed - B->alloc.freed;

  if (g_killSharedCounters) {
    Info(KS_N_KILLSUM, "step=kill_balance context{create=%u destroy=%u diff=%d} kobj{map=%u unmap=%u diff=%d} "
         "alloc{created=%u destroyed=%u diff=%d freed=%u} settle_ms=%lu stable=%d note=INFO only: dwm composes on the GPU, so "
         "the 0xE01 counters are device-global and include its device/allocation rebuilds; a killed child cannot destroy more than "
         "it created; alloc destroyed == freed is still judged", CC, CD, (int)(CC - CD), KM, KU, (int)(KM - KU), Cr, De,
         (int)(Cr - De), Fr, (unsigned long)Ms, Stable);
    if (De == Fr) {
      Pass(KS_N_KILLSUM, "step=kill_balance_freed destroyed=%u freed=%u note=destroyed == freed (the create/destroy deltas above "
           "are INFO only: dwm composes on the GPU)", De, Fr);
    } else {
      Fail(KS_N_KILLSUM, "step=kill_balance_freed destroyed=%u freed=%u diff=%d note=destroyed != freed: the killed children's "
           "allocations were not fully freed (dwm's rebuilds move the create/destroy deltas, not this pair)", De, Fr, (int)(De - Fr));
    }
  } else if (CC == CD && KM == KU && Cr == De && De == Fr) {
    Pass(KS_N_KILLSUM, "step=kill_balance context{create=%u destroy=%u} kobj{map=%u unmap=%u} alloc{created=%u destroyed=%u "
         "freed=%u} settle_ms=%lu stable=%d", CC, CD, KM, KU, Cr, De, Fr, (unsigned long)Ms, Stable);
  } else {
    Fail(KS_N_KILLSUM, "step=kill_balance context{create=%u destroy=%u diff=%d} kobj{map=%u unmap=%u diff=%d} alloc{created=%u "
         "destroyed=%u freed=%u} settle_ms=%lu stable=%d note=imbalance across the -Kill run: the killed children's teardown "
         "leaked (group TERMINATE / CSG slot unbind / kobj unmap / alloc destroy+free)", CC, CD, (int)(CC - CD), KM, KU,
         (int)(KM - KU), Cr, De, Fr, (unsigned long)Ms, Stable);
  }
  Info(KS_N_KILLSUM, "step=kill_delta process{created=%u destroyed=%u} leaf{alloc=%u free=%u} submit_virtual=%u preempt=%u "
       "as_flush=%u note=record only", A->paging.process_created - B->paging.process_created,
       A->paging.process_destroyed - B->paging.process_destroyed, A->paging_ext.leaf_alloc - B->paging_ext.leaf_alloc,
       A->paging_ext.leaf_free - B->paging_ext.leaf_free,
       A->ddi[RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL] - B->ddi[RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL],
       A->ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND] - B->ddi[RKGPU_DIAG_DDI_PREEMPTCOMMAND],
       A->paging_ext.as_flush - B->paging_ext.as_flush);
}

// 子进程命令行：同一个 exe + -Child <本pid> <轮次>；透传 -Adapter（父进程解析好的 LUID）/-Timeout/-Contexts/-Submits/-DryRun
static void
BuildKillChildCmd (char *Cmd, size_t Cap, int Round, const char *AdapterArg)
{
  char Exe[MAX_PATH], One[MAX_PATH + 32];

  if (GetModuleFileNameA(NULL, Exe, (DWORD)sizeof(Exe)) == 0) {
    snprintf(Exe, sizeof(Exe), "kmtsmoke.exe");
  }
  snprintf(Cmd, Cap, "\"%s\" -Child %lu %d -Contexts %lu -Submits %lu -Timeout %lu", Exe,
           (unsigned long)GetCurrentProcessId(), Round, (unsigned long)g_contexts, (unsigned long)g_submits,
           (unsigned long)g_timeoutMs);
  if (AdapterArg[0] != '\0') {
    snprintf(One, sizeof(One), " -Adapter %s", AdapterArg);
    strncat(Cmd, One, Cap - strlen(Cmd) - 1);
  }
  if (g_dryRun) {
    strncat(Cmd, " -DryRun", Cap - strlen(Cmd) - 1);
  }
}

// 每轮 settle 后父进程自己跑一条 -Contexts 2 -Submits 4 正常链（"设备还活着"判定；FAIL 走全局 g_fail）。g_contexts/g_submits
// 临时换成 2/4 让 SMOKE-16/17 汇总行的口径对，返回后还原
static void
AliveRound (const LUID *Luid, unsigned Round)
{
  SMOKE S;
  DWORD SaveC = g_contexts, SaveN = g_submits;

  memset(&S, 0, sizeof(S));
  S.Luid = *Luid;
  S.Ours = 1;
  S.K = 2;
  S.N = 4;
  S.Q = 1;                                               // AliveRound 必须填 Q：RKG_CTX_PRIV.QueueCount 为 0 时被 KMD 拒
  S.A[0].Name = "cs";
  S.A[1].Name = "data";
  S.A[1].PrivFlags = (uint16_t)RKG_ALLOC_PRIV_F_UNCACHED;
  S.A[1].DrvProt = RKG_PROT_UNCACHED | RKG_PROT_NOEXEC;
  g_contexts = 2;
  g_submits = 4;
  Info(KS_N_KILL, "step=alive_chain round=%u contexts=2 submits=4 note=parent liveness run after the kill", Round);
  RunSmoke(&S);
  g_contexts = SaveC;
  g_submits = SaveN;
}

// -Kill N 父进程：N 轮，每轮起 `-Child <本pid> <轮次>` → 等它第一次提交成功（命名事件，上限 120 s）→ 延迟
// KillDelay + (轮次 − 1) × 60 ms → TerminateProcess(0xDEAD) → 收退出码 → settle → 父进程存活链。末尾判 0xE01 增量平衡。
// 退出码 == 0xDEAD = 真杀到（PASS）；0 = 自然先退（INFO finished before kill，汇总报轮数，不判 FAIL——说明 KillDelay
// 偏大）；其它 = 子进程带着自己的 FAIL 先退（FAIL，根因在它自己的行里）
static int
RunKillParent (void)
{
  LUID                Luid;
  rkgpu_diag_counters Before, After;
  D3DKMT_HANDLE       hMonA = 0, hMonD = 0;
  HANDLE              OutDup = NULL, ErrDup = NULL, Self = GetCurrentProcess();
  char                Ad[128], Cmd[4096], Name[96];
  int                 HaveMon = 0, Ours = 0, Killed = 0, Early = 0, R;
  DWORD               Sms = 0;
  int                 Stable = 0;

  Ad[0] = '\0';
  Info(KS_N_PLAN, "step=kill_plan rounds=%d killdelay_ms=%lu step_ms=%u contexts=%lu submits=%lu timeout_ms=%lu dryrun=%d "
       "shared_counters=%d event=\"Local\\kmtsmoke-submitted-<pid>-<round>\" note=per round: spawn a child, wait for its first "
       "successful submit, kill it after killdelay+(round-1)*step ms, settle, then the parent reruns a 2-context/4-submit chain as "
       "liveness; the 0xE01 deltas across the whole run must balance (shared_counters: create/destroy deltas are INFO, destroyed == "
       "freed is still judged)", g_kill, (unsigned long)g_killDelay, KS_KILL_STEP_MS,
       (unsigned long)g_contexts, (unsigned long)g_submits, (unsigned long)g_timeoutMs, g_dryRun, g_killSharedCounters);
  if (!g_dryRun) {
    int Have = AcquireTarget(&Luid, &Ours);

    if (Have == 2 || (Have == 1 && !Ours)) {
      Say("RESULT INFO mode=kill fails=0 note=%s", Have == 2 ? "adapter=none" : "foreign adapter");
      return 0;
    }
    if (Have != 1) {
      Say("RESULT FAIL mode=kill fails=%d", g_fail);
      return 1;
    }
    snprintf(Ad, sizeof(Ad), "0x%lX:0x%lX", (unsigned long)(ULONG)Luid.HighPart, (unsigned long)Luid.LowPart);
    // 监测设备：整个运行保持打开，运行前取一次 0xE01（kmtprobe -Procs 的 Mon 同形态）；开不了只记 INFO，平衡不判
    {
      D3DKMT_OPENADAPTERFROMLUID O;
      D3DKMT_CREATEDEVICE        Cd;
      NTSTATUS                   Nt;
      int32_t                    St = 0;

      memset(&O, 0, sizeof(O));
      O.AdapterLuid = Luid;
      Nt = D3DKMTOpenAdapterFromLuid(&O);
      memset(&Cd, 0, sizeof(Cd));
      Cd.hAdapter = O.hAdapter;
      if (Nt == 0) {
        Nt = D3DKMTCreateDevice(&Cd);
      }
      if (Nt == 0 && CountersSnap(O.hAdapter, Cd.hDevice, &Before, &Nt, &St)) {
        hMonA = O.hAdapter;
        hMonD = Cd.hDevice;
        HaveMon = 1;
        Info(KS_N_PLAN, "step=kill_monitor hadapter=0x%X hdevice=0x%X note=snapshot device, open across the whole run; 0xE01 "
             "deltas judged at the end", hMonA, hMonD);
      } else {
        Info(KS_N_PLAN, "step=kill_monitor nt=%s esc_status=0x%08lX note=monitor device unavailable; settle/balance not judged",
             Ktx(Nt), (unsigned long)(ULONG)St);
      }
    }
  } else {
    Info(KS_N_PLAN, "step=kill_monitor skip=dryrun note=children signal before the chain and sleep; only spawn/kill/reap is "
         "exercised; 0xE01 settle/balance not judged");
  }
  // 子进程继承本进程 stdout/stderr（可继承地复制一份；kmtprobe 同）
  {
    HANDLE Out = GetStdHandle(STD_OUTPUT_HANDLE), Err = GetStdHandle(STD_ERROR_HANDLE);

    if (Out != NULL && Out != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Out, Self, &OutDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
    if (Err != NULL && Err != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Err, Self, &ErrDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
  }
  for (R = 1; R <= g_kill; R++) {
    STARTUPINFOA        Si;
    PROCESS_INFORMATION Pi;
    HANDLE              Ev, Two[2];
    DWORD               Pid = 0, Code = 0, Wr, Delay = g_killDelay + (DWORD)(R - 1) * KS_KILL_STEP_MS, EventMs = 0;
    ULONGLONG           T0;
    int                 DidKill = 0;

    snprintf(Name, sizeof(Name), "Local\\kmtsmoke-submitted-%lu-%d", (unsigned long)GetCurrentProcessId(), R);
    Ev = CreateEventA(NULL, TRUE, FALSE, Name);
    BuildKillChildCmd(Cmd, sizeof(Cmd), R, Ad);
    memset(&Si, 0, sizeof(Si));
    Si.cb = sizeof(Si);
    if (OutDup != NULL) {
      Si.dwFlags = STARTF_USESTDHANDLES;
      Si.hStdOutput = OutDup;
      Si.hStdError = ErrDup != NULL ? ErrDup : OutDup;
    }
    memset(&Pi, 0, sizeof(Pi));
    if (Ev == NULL || !CreateProcessA(NULL, Cmd, NULL, NULL, TRUE, 0, NULL, NULL, &Si, &Pi)) {
      Fail(KS_N_KILL, "step=kill_spawn round=%d gle=%lu cmd=%s", R, GetLastError(), Cmd);
      if (Ev != NULL) {
        CloseHandle(Ev);
      }
      continue;
    }
    CloseHandle(Pi.hThread);
    Pid = Pi.dwProcessId;
    Info(KS_N_KILL, "step=kill_spawn round=%d pid=%lu delay_ms=%lu cmd=%s", R, (unsigned long)Pid, (unsigned long)Delay, Cmd);
    Two[0] = Ev;
    Two[1] = Pi.hProcess;
    T0 = GetTickCount64();
    Wr = WaitForMultipleObjects(2, Two, FALSE, KS_KILL_EVENT_WAIT_MS);
    EventMs = (DWORD)(GetTickCount64() - T0);
    if (Wr == WAIT_OBJECT_0) {
      Sleep(Delay);
      // 延迟期间子进程可能已自然跑完（finished before kill）；还活着才杀
      if (WaitForSingleObject(Pi.hProcess, 0) != WAIT_OBJECT_0 && TerminateProcess(Pi.hProcess, KS_KILL_EXIT)) {
        DidKill = 1;
      }
    } else if (Wr != WAIT_OBJECT_0 + 1) {
      Fail(KS_N_KILL, "step=kill_round round=%d pid=%lu wait=0x%lX note=child did not signal its first submit within %u ms "
           "(hung before submitting? see its lines); terminating", R, (unsigned long)Pid, (unsigned long)Wr,
           KS_KILL_EVENT_WAIT_MS);
      TerminateProcess(Pi.hProcess, KS_KILL_EXIT);
    }
    // 收：杀后 30 s 内必退（TerminateProcess 不等任何东西）；超时 = 挂死 FAIL 再杀一次
    Wr = WaitForSingleObject(Pi.hProcess, KS_KILL_REAP_WAIT_MS);
    if (Wr != WAIT_OBJECT_0) {
      Fail(KS_N_KILL, "step=kill_reap round=%d pid=%lu wait=0x%lX note=child still running %u ms after the kill (hung?); "
           "terminating again", R, (unsigned long)Pid, (unsigned long)Wr, KS_KILL_REAP_WAIT_MS);
      TerminateProcess(Pi.hProcess, KS_KILL_EXIT);
      WaitForSingleObject(Pi.hProcess, 5000);
    }
    GetExitCodeProcess(Pi.hProcess, &Code);
    CloseHandle(Pi.hProcess);
    CloseHandle(Ev);
    if (DidKill && Code == KS_KILL_EXIT) {
      Killed++;
      Pass(KS_N_KILL, "step=kill_round round=%d pid=%lu event_ms=%lu delay_ms=%lu exit=0x%lX killed=1", R, (unsigned long)Pid,
           (unsigned long)EventMs, (unsigned long)Delay, (unsigned long)Code);
    } else if (Code == 0) {
      Early++;
      Info(KS_N_KILL, "step=kill_round round=%d pid=%lu event_ms=%lu delay_ms=%lu exit=0x0 killed=0 note=finished before kill "
           "(the chain completed inside the delay; consider a smaller -KillDelay)", R, (unsigned long)Pid,
           (unsigned long)EventMs, (unsigned long)Delay);
    } else if (Code != KS_KILL_EXIT) {
      Fail(KS_N_KILL, "step=kill_round round=%d pid=%lu exit=0x%lX note=child exited with its own FAIL lines before the kill "
           "landed (see its lines)", R, (unsigned long)Pid, (unsigned long)Code);
    } else {
      Info(KS_N_KILL, "step=kill_round round=%d pid=%lu exit=0x%lX killed=0 note=terminated without a first submit (see the FAIL "
           "above)", R, (unsigned long)Pid, (unsigned long)Code);
    }
    if (HaveMon) {
      rkgpu_diag_counters Tmp;
      char                Tag[16];

      snprintf(Tag, sizeof(Tag), "round%d", R);
      KillSettle(hMonA, hMonD, Tag, &Tmp, &Stable, &Sms);
    }
    if (!g_dryRun && Ours) {
      AliveRound(&Luid, (unsigned)R);
    }
  }
  if (OutDup != NULL) {
    CloseHandle(OutDup);
  }
  if (ErrDup != NULL) {
    CloseHandle(ErrDup);
  }
  if (HaveMon) {
    D3DKMT_DESTROYDEVICE Dd;
    D3DKMT_CLOSEADAPTER  Ca;

    if (KillSettle(hMonA, hMonD, "final", &After, &Stable, &Sms)) {
      KillBalance(&Before, &After, Sms, Stable);
    }
    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = hMonD;
    D3DKMTDestroyDevice(&Dd);
    memset(&Ca, 0, sizeof(Ca));
    Ca.hAdapter = hMonA;
    D3DKMTCloseAdapter(&Ca);
  } else if (!g_dryRun) {
    Info(KS_N_KILLSUM, "step=kill_balance skip=no_monitor note=0xE01 snapshot unavailable; balance not judged");
  } else {
    Info(KS_N_KILLSUM, "step=kill_balance skip=dryrun note=DryRun children never touch the GPU; balance not judged");
  }
  if (g_fail == 0) {
    Pass(KS_N_KILLSUM, "step=kill_summary rounds=%d killed=%d finished_before_kill=%d%s", g_kill, Killed, Early,
         Early > 0 ? " note=some rounds were not killed: -KillDelay is too big for this chain" : "");
  } else {
    Info(KS_N_KILLSUM, "step=kill_summary rounds=%d killed=%d finished_before_kill=%d fails=%d", g_kill, Killed, Early, g_fail);
  }
  if (g_fail != 0) {
    Say("RESULT FAIL mode=kill fails=%d", g_fail);
    return 1;
  }
  if (Killed == 0) {
    Say("RESULT INFO mode=kill fails=0 killed=0 of %d note=no round was actually killed (the kill path was not exercised); "
        "lower -KillDelay", g_kill);
    return 0;
  }
  Say("RESULT PASS mode=kill fails=0 killed=%d of %d%s", Killed, g_kill, Early > 0 ? " (some rounds finished before kill)" : "");
  return 0;
}

// ---- -Children K（K 个子进程同时常驻） ----------------------------------------------------------

// -Children 子进程的"到齐"门（RunSmoke 的 Out: 处、Teardown 之前调——成功与失败路径都汇到这里）：SetEvent 报到
// （Local\kmtsmoke-arrived-<ppid>-<i>），等父进程的 go（Local\kmtsmoke-holdgo-<ppid>，收齐 K 个才置位）——K 组 K VM
// 同时常驻的窗口由此保证；go 上限与父进程收齐上限同式（超时记 INFO 照常拆除，防父进程先死留孤儿）；hold = 睡 N ms
static void
ChildrenGate (void)
{
  char   Arr[96], Go[96];
  HANDLE Ea, Eg;
  DWORD  Cap = KS_CHILD_SYNC_MS + g_timeoutMs + g_childHoldMs, Wr;

  if (!g_childHoldGiven || g_childPpid == 0) {
    return;
  }
  snprintf(Arr, sizeof(Arr), "Local\\kmtsmoke-arrived-%lu-%d", (unsigned long)g_childPpid, g_childIndex);
  Ea = OpenEventA(EVENT_MODIFY_STATE, FALSE, Arr);
  if (Ea != NULL) {
    SetEvent(Ea);
    CloseHandle(Ea);
  }
  Info(KS_N_CHILD, "step=child_arrived index=%d event=%s set=%d note=chain finished, teardown pending; waiting for the go",
       g_childIndex, Arr, Ea != NULL ? 1 : 0);
  snprintf(Go, sizeof(Go), "Local\\kmtsmoke-holdgo-%lu", (unsigned long)g_childPpid);
  Eg = OpenEventA(SYNCHRONIZE, FALSE, Go);
  if (Eg == NULL) {
    Info(KS_N_CHILD, "step=child_hold index=%d event=%s gle=%lu note=go event not found (parent gone?); tearing down now",
         g_childIndex, Go, GetLastError());
    return;
  }
  Wr = WaitForSingleObject(Eg, Cap);
  if (Wr == WAIT_OBJECT_0 && g_childHoldMs != 0) {
    Sleep(g_childHoldMs);
  }
  Info(KS_N_CHILD, "step=child_hold index=%d hold_ms=%lu wait=0x%lX note=%s; tearing down in the usual order", g_childIndex,
       (unsigned long)g_childHoldMs, (unsigned long)Wr, Wr == WAIT_OBJECT_0 ? "go seen, held" : "go not seen within the cap");
  CloseHandle(Eg);
}

// -Children K 父进程：①同时起 K 个子进程（`-Child <pid> <i> -ChildHold <holdMs>`，透传 -Submits/-Timeout/-Adapter/
// -DryRun）；②逐个等"报到或先退"（上限 120 s + timeout + hold，等不到 FAIL 照样放行——工具必须能收场）；③SetEvent(go)
// ——"都到齐了"的同步点；④收退（上限 timeout + hold + 30 s，超时 = 挂死 FAIL 再杀）；⑤退出码汇总 + settle + 平衡
static int
RunChildrenParent (void)
{
  LUID                Luid;
  rkgpu_diag_counters Before, After;
  D3DKMT_HANDLE       hMonA = 0, hMonD = 0;
  HANDLE              OutDup = NULL, ErrDup = NULL, Self = GetCurrentProcess(), Ev[KS_CHILDREN_MAX], EvGo;
  PROCESS_INFORMATION Pi[KS_CHILDREN_MAX];
  char                Ad[128], Cmd[4096], Extra[96], Name[96], Exe[MAX_PATH], Pre[512];
  int                 Arrived[KS_CHILDREN_MAX], HaveMon = 0, Ours = 0, PassCnt = 0, FailCnt = 0, I;
  DWORD               Code[KS_CHILDREN_MAX], Sms = 0;
  int                 Stable = 0;
  ULONGLONG           Deadline;

  memset(Pi, 0, sizeof(Pi));
  memset(Ev, 0, sizeof(Ev));
  memset(Arrived, 0, sizeof(Arrived));
  memset(Code, 0, sizeof(Code));
  Ad[0] = '\0';
  Info(KS_N_CHILD, "step=children_plan children=%d hold_ms=%lu submits=%lu timeout_ms=%lu dryrun=%d sync{arrive=\"Local\\kmtsmoke-"
       "arrived-<pid>-<i>\" go=\"Local\\kmtsmoke-holdgo-<pid>\"} note=go released only after EVERY child arrived or exited",
       g_children, (unsigned long)g_holdMs, (unsigned long)g_submits, (unsigned long)g_timeoutMs, g_dryRun);
  if (!g_dryRun) {
    int Have = AcquireTarget(&Luid, &Ours);

    if (Have == 1 && !Ours) {
      Say("RESULT INFO mode=children fails=0 note=foreign adapter");
      return 0;
    }
    if (Have == 0) {
      Say("RESULT FAIL mode=children fails=%d", g_fail);
      return 1;
    }
    if (Ours) {
      D3DKMT_OPENADAPTERFROMLUID O;              // 监测设备整个运行保持打开，起子进程前取 0xE01
      D3DKMT_CREATEDEVICE        Cd;
      NTSTATUS                   Nt;
      int32_t                    St = 0;

      snprintf(Ad, sizeof(Ad), "0x%lX:0x%lX", (unsigned long)(ULONG)Luid.HighPart, (unsigned long)Luid.LowPart);
      memset(&O, 0, sizeof(O));
      O.AdapterLuid = Luid;
      Nt = D3DKMTOpenAdapterFromLuid(&O);
      memset(&Cd, 0, sizeof(Cd));
      Cd.hAdapter = O.hAdapter;
      if (Nt == 0) {
        Nt = D3DKMTCreateDevice(&Cd);
      }
      if (Nt == 0 && CountersSnap(O.hAdapter, Cd.hDevice, &Before, &Nt, &St)) {
        hMonA = O.hAdapter;
        hMonD = Cd.hDevice;
        HaveMon = 1;
      } else {
        Info(KS_N_CHILD, "step=children_monitor nt=%s esc_status=0x%08lX note=monitor device unavailable; settle/balance not "
             "judged", Ktx(Nt), (unsigned long)(ULONG)St);
      }
    }
    // PC 无本驱动（Have==2）：子进程照起（不带 -Adapter、各自自动选），每个在自己的 open adapter 处 FAIL
  }
  {   // 子进程继承本进程 stdout/stderr（可继承地复制一份；-Kill / kmtprobe -Procs 同）
    HANDLE Out = GetStdHandle(STD_OUTPUT_HANDLE), Err = GetStdHandle(STD_ERROR_HANDLE);

    if (Out != NULL && Out != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Out, Self, &OutDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
    if (Err != NULL && Err != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Err, Self, &ErrDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
  }
  snprintf(Name, sizeof(Name), "Local\\kmtsmoke-holdgo-%lu", (unsigned long)GetCurrentProcessId());
  EvGo = CreateEventA(NULL, TRUE, FALSE, Name);   // 手动复位：放行一次、全体可见；先建好再起子进程
  if (GetModuleFileNameA(NULL, Exe, (DWORD)sizeof(Exe)) == 0) {
    snprintf(Exe, sizeof(Exe), "kmtsmoke.exe");
  }
  snprintf(Pre, sizeof(Pre), "\"%s\" -Child %lu", Exe, (unsigned long)GetCurrentProcessId());
  Extra[0] = '\0';                                     // 子进程继承 -BusyMs / -Duration（板判据 ② 的 AS 轮转）
  if (g_busyMs != 0) { snprintf(Extra + strlen(Extra), sizeof(Extra) - strlen(Extra), " -BusyMs %lu", (unsigned long)g_busyMs); }
  if (g_durationS != 0) { snprintf(Extra + strlen(Extra), sizeof(Extra) - strlen(Extra), " -Duration %lu", (unsigned long)g_durationS); }
  if (g_waitOpGiven) { snprintf(Extra + strlen(Extra), sizeof(Extra) - strlen(Extra), " -WaitOp %s", g_waitGt ? "gt" : "ge"); }
  if (g_relViaGiven) { snprintf(Extra + strlen(Extra), sizeof(Extra) - strlen(Extra), " -ReleaseVia %s", g_relViaFence ? "fence" : "alloc"); }
  for (I = 0; I < g_children; I++) {
    STARTUPINFOA Si;

    snprintf(Name, sizeof(Name), "Local\\kmtsmoke-arrived-%lu-%d", (unsigned long)GetCurrentProcessId(), I + 1);
    Ev[I] = CreateEventA(NULL, TRUE, FALSE, Name);
    // 子进程继承优先级档。-Priority 要放在子序号之后（-Child 吃紧跟的两个参数 ppid + 序号）
    snprintf(Cmd, sizeof(Cmd), "%s %d -ChildHold %lu -Submits %lu -Timeout %lu -Priority %s%s%s%s%s", Pre, I + 1, (unsigned long)g_holdMs,
             (unsigned long)g_submits, (unsigned long)g_timeoutMs, KS_PRIORITY_NAMES[g_priority], Ad[0] != '\0' ? " -Adapter " : "", Ad,
             Extra, g_dryRun ? " -DryRun" : "");
    memset(&Si, 0, sizeof(Si));
    Si.cb = sizeof(Si);
    if (OutDup != NULL) {
      Si.dwFlags = STARTF_USESTDHANDLES;
      Si.hStdOutput = OutDup;
      Si.hStdError = ErrDup != NULL ? ErrDup : OutDup;
    }
    if (Ev[I] == NULL || EvGo == NULL || !CreateProcessA(NULL, Cmd, NULL, NULL, TRUE, 0, NULL, NULL, &Si, &Pi[I])) {
      Fail(KS_N_CHILD, "step=children_spawn child=%d gle=%lu cmd=%s", I + 1, GetLastError(), Cmd);
      continue;
    }
    CloseHandle(Pi[I].hThread);
    Info(KS_N_CHILD, "step=children_spawn child=%d pid=%lu cmd=%s", I + 1, (unsigned long)Pi[I].dwProcessId, Cmd);
  }
  if (OutDup != NULL) {
    CloseHandle(OutDup);
  }
  if (ErrDup != NULL) {
    CloseHandle(ErrDup);
  }
  // ②收齐：逐个等"报到或先退"（先退 = 链早期失败，也算收齐）
  Deadline = GetTickCount64() + (ULONGLONG)KS_CHILD_SYNC_MS + g_timeoutMs + g_holdMs + (ULONGLONG)g_durationS * 1000u;   // 子进程跑完 -Duration 才报到
  for (I = 0; I < g_children; I++) {
    HANDLE    Two[2];
    DWORD     Wr;
    ULONGLONG Now = GetTickCount64();   // 验收修：钟只读一次（两次读跨过截止点会下溢成 INFINITE）；过点仍以 0 轮询，已报到的照记

    if (Pi[I].hProcess == NULL) {
      continue;
    }
    Two[0] = Ev[I];
    Two[1] = Pi[I].hProcess;
    Wr = WaitForMultipleObjects(2, Two, FALSE, Deadline > Now ? (DWORD)(Deadline - Now) : 0);
    if (Wr == WAIT_OBJECT_0) {
      Arrived[I] = 1;                            // 报到：等 go 中，拆除未开始
    } else if (Wr != WAIT_OBJECT_0 + 1) {
      Fail(KS_N_CHILD, "step=children_arrive child=%d note=no arrival within %lu ms (hung? see its lines); go released anyway",
           I + 1, (unsigned long)(KS_CHILD_SYNC_MS + g_timeoutMs + g_holdMs + g_durationS * 1000u));
    }
  }
  // ③放行 + ④收退：go 之后子进程还需 hold + 拆除；超时 = 挂死 FAIL 再杀（5 s 内必退，-Kill 同做法）
  SetEvent(EvGo);
  Deadline = GetTickCount64() + (ULONGLONG)g_timeoutMs + g_holdMs + KS_KILL_REAP_WAIT_MS;   // -Duration 挪到上面收齐那步（go 之后只剩 hold + 拆除）
  for (I = 0; I < g_children; I++) {
    DWORD     Wr;
    ULONGLONG Now = GetTickCount64();   // 验收修：同上，钟只读一次

    if (Pi[I].hProcess == NULL) {
      continue;
    }
    Wr = WaitForSingleObject(Pi[I].hProcess, Deadline > Now ? (DWORD)(Deadline - Now) : 0);
    if (Wr == WAIT_OBJECT_0) {
      GetExitCodeProcess(Pi[I].hProcess, &Code[I]);
    } else {
      Fail(KS_N_CHILD, "step=children_reap child=%d note=still running %lu ms after the go (hung? see its last line); terminating",
           I + 1, (unsigned long)(g_timeoutMs + g_holdMs + KS_KILL_REAP_WAIT_MS));
      TerminateProcess(Pi[I].hProcess, KS_KILL_EXIT);
      WaitForSingleObject(Pi[I].hProcess, 5000);
      GetExitCodeProcess(Pi[I].hProcess, &Code[I]);
    }
  }
  // ⑤汇总：0 且报过到 = PASS；非 0（自己的 FAIL）/ 0xDEAD（被杀）= FAIL；没起来的已在 spawn 处 FAIL
  for (I = 0; I < g_children; I++) {
    if (Ev[I] != NULL) {
      CloseHandle(Ev[I]);
    }
    if (Pi[I].hProcess == NULL) {
      FailCnt++;
      continue;
    }
    if (Code[I] == 0 && Arrived[I]) {
      PassCnt++;
    } else {
      FailCnt++;
      Fail(KS_N_CHILD, "step=children_child child=%d pid=%lu exit=0x%lX arrived=%d note=%s", I + 1, (unsigned long)Pi[I].dwProcessId,
           (unsigned long)Code[I], Arrived[I], Code[I] == 0 ? "exited 0 without reporting arrival in time" : (Code[I] ==
           KS_KILL_EXIT ? "hung past the reap deadline; terminated" : (Code[I] == STILL_ACTIVE ? "still alive 5 s after "
           "TerminateProcess (stuck in a kernel call?)" : "the child failed in its own chain (see its lines)")));
    }
    CloseHandle(Pi[I].hProcess);
    Pi[I].hProcess = NULL;
  }
  if (EvGo != NULL) {
    CloseHandle(EvGo);
  }
  if (HaveMon) {   // 子进程全退后 settle + 平衡：复用现有 KillBalance（SMOKE-29，判 context/kobj/alloc 三组、process/leaf
    D3DKMT_DESTROYDEVICE Dd;   // 与 submit/preempt/as_flush 只记）+ 本模式补判 process/leaf——K 个子进程 = K 个 VM（SMOKE-38）
    D3DKMT_CLOSEADAPTER  Ca;
    uint32_t             PC, PD, LA, LF;

    if (KillSettle(hMonA, hMonD, "final", &After, &Stable, &Sms)) {
      KillBalance(&Before, &After, Sms, Stable);
      PC = After.paging.process_created - Before.paging.process_created;
      PD = After.paging.process_destroyed - Before.paging.process_destroyed;
      LA = After.paging_ext.leaf_alloc - Before.paging_ext.leaf_alloc;
      LF = After.paging_ext.leaf_free - Before.paging_ext.leaf_free;
      if (PC == PD && LA == LF) {
        Pass(KS_N_CHILDSUM, "step=children_vm_balance process{created=%u destroyed=%u} leaf{alloc=%u free=%u} note=the K child VMs "
             "fully torn down", PC, PD, LA, LF);
      } else {
        Fail(KS_N_CHILDSUM, "step=children_vm_balance process{created=%u destroyed=%u} leaf{alloc=%u free=%u} note=some child's VM "
             "leaked (AS release / leaf free)", PC, PD, LA, LF);
      }
    } else {
      HaveMon = 0;   // 验收修：settle 读不到 0xE01（kill_settle 行已记 INFO）→ RESULT 不写 balance=pass
    }
    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = hMonD;
    D3DKMTDestroyDevice(&Dd);
    memset(&Ca, 0, sizeof(Ca));
    Ca.hAdapter = hMonA;
    D3DKMTCloseAdapter(&Ca);
  } else {
    Info(KS_N_CHILDSUM, "step=children_balance skip=%s note=balance not judged",
         g_dryRun ? "dryrun" : (Ours ? "no_monitor" : "adapter=none"));
  }
  if (FailCnt > 0 || g_fail != 0) {
    Say("RESULT FAIL mode=children pass=%d/%d fail=%d fails=%d", PassCnt, g_children, FailCnt, g_fail);
    return 1;
  }
  Say("RESULT PASS mode=children pass=%d/%d fail=0 fails=0%s", PassCnt, g_children,
      HaveMon ? " balance=pass" : " note=balance not judged");
  return 0;
}

// ---- -Hang -Bystanders K（旁观者轮） ---------------------------------------------

// 旁观者的第二次提交：父进程放行后（超时恢复已收尾），在同一台设备、同一条上下文上再交一次正常流（CS 页槽 0，[D] 1 → 2），
// fence 推到 2 并等它。返回 1 = 设备还在（提交被收下、fence 与数据都推进）；0 = 没保住（提交/信号被拒，或收下了但没跑完）。
// 提交/信号被拒时不读数据页：设备已拔掉时 Lock2 也会失败，那是同一条事实的第二次记账（会多出无用的 FAIL 行）。
static int
BystanderResubmit (SMOKE *S)
{
  D3DKMT_SUBMITCOMMAND                     Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                             Sp;
  NTSTATUS                                 NtSub, NtSig = 0;
  UINT64                                   Val, Fn;
  int                                      Ev = -2;
  DWORD                                    Ms = 0;
  uint64_t                                 Page[KS_PAGE / 8u];
  uint64_t                                 D0 = 0, D8 = 0;
  void                                    *Cpu = NULL;
  int                                      Have = 0;

  if (S->C[0].hContext == 0 || S->C[0].FenceTarget == 0) {
    Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=no_context note=the first normal stream never completed; "
         "there is nothing to resubmit", g_bystanderIdx);
    return 0;
  }
  Val = S->C[0].FenceTarget + 1;
  SubPrivFill(&Sp, S->C[0].CsVa, KS_CS_WORDS * 8u);
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = S->C[0].CsVa;
  Sc.CommandLength = KS_CS_WORDS * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = S->C[0].hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  if (S->HwqPath == KS_PATH_HWQUEUE) {
    /* 门开：超时恢复之后仍要经这条上下文自己的硬件队列提交，进度值接着上一次的进度往后加一 */
    D3DKMT_SUBMITCOMMANDTOHWQUEUE Sq;

    memset(&Sq, 0, sizeof(Sq));
    Sq.hHwQueue = S->C[0].hHwQueue;
    Sq.HwQueueProgressFenceId = Val;
    Sq.CommandBuffer = S->C[0].CsVa;
    Sq.CommandLength = KS_CS_WORDS * 8u;
    Sq.pPrivateDriverData = &Sp;
    Sq.PrivateDriverDataSize = (UINT)sizeof(Sp);
    NtSub = D3DKMTSubmitCommandToHwQueue(&Sq);
    if (NtSub != 0) {
      Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=submit_refused path=hwqueue hdevice=0x%X hhwqueue=0x%X "
           "commands=0x%llX progress=%llu nt=%s note=the device is gone (expected when EngineReset is off: the whole-adapter reset "
           "rebuilds every device)", g_bystanderIdx, S->hDevice, Sq.hHwQueue, (unsigned long long)Sq.CommandBuffer,
           (unsigned long long)Val, Ktx(NtSub));
      return 0;
    }
  } else {
    NtSub = D3DKMTSubmitCommand(&Sc);
    if (NtSub != 0) {
      Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=submit_refused hdevice=0x%X hcontext=0x%X commands=0x%llX "
           "nt=%s note=the device is gone (expected when EngineReset is off: the whole-adapter reset rebuilds every device)",
           g_bystanderIdx, S->hDevice, S->C[0].hContext, (unsigned long long)Sc.Commands, Ktx(NtSub));
      return 0;
    }
  }
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = S->C[0].hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S->C[0].hFence;
  Sg.MonitoredFenceValueArray = &Val;
  if (S->HwqPath != KS_PATH_HWQUEUE) {                     // 门开时进度值由驱动在跑完时写，不再另发信号
    NtSig = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
    if (NtSig != 0) {
      Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=signal_refused hsync=0x%X value=%llu nt=%s note=the submit "
           "was accepted but the fence signal was not", g_bystanderIdx, S->C[0].hFence, (unsigned long long)Val, Ktx(NtSig));
      return 0;
    }
  }
  {
    NTSTATUS NtW = ObsWaitFence(S->hDevice, WaitSyncOf(S, 0), Val, g_timeoutMs, &Ev, &Ms);

    Fn = ReadFenceCpu(WaitCpuOf(S, 0));
    if (LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
      D0 = Page[0];
      D8 = Page[1];
      Have = 1;
    }
    if (NtW == 0 && Ev == 1 && Fn == Val && Have && D0 == Val && (D8 & 0xFFFFFFFFull) == 0) {
      Pass(KS_N_BYSTANDER, "step=bystander_check index=%d alive=1 value=%llu fence_now=%llu ms=%lu data0=0x%016llX data8=0x%016llX "
           "note=the device survived the timeout recovery: the second submit ran to completion", g_bystanderIdx,
           (unsigned long long)Val, (unsigned long long)Fn, (unsigned long)Ms, (unsigned long long)D0, (unsigned long long)D8);
      return 1;
    }
    Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=no_progress value=%llu wait_nt=%s event=%s ms=%lu "
         "fence_now=0x%llX readback=%d data0=0x%016llX data8=0x%016llX note=the submit was accepted but nothing ran; the device "
         "is not usable after the recovery", g_bystanderIdx, (unsigned long long)Val, Ktx(NtW),
         Ev == 1 ? "signaled" : (Ev == 0 ? "timeout" : (Ev == -1 ? "wait_failed" : "no_event")), (unsigned long)Ms,
         (unsigned long long)Fn, Have, (unsigned long long)D0, (unsigned long long)D8);
    return 0;
  }
}

// 旁观者子进程：首条正常流完成后报到、等父进程在超时恢复收尾后放行，再做第二次提交。挂在 RunSmoke 的 Out（Teardown 之前），
// 设备、上下文与 fence 都还在。自己的链已经 FAIL 时不再等放行：父进程按退出码记这一位，等下去只会拖住收尾。
static void
BystanderGate (SMOKE *S)
{
  char   Name[96];
  HANDLE E;
  DWORD  Wr, Cap;

  if (g_bystanderIdx <= 0 || g_childPpid == 0) {
    return;
  }
  snprintf(Name, sizeof(Name), "Local\\kmtsmoke-bystand-ready-%lu-%d", (unsigned long)g_childPpid, g_bystanderIdx);
  E = OpenEventA(EVENT_MODIFY_STATE, FALSE, Name);
  if (E != NULL) {
    SetEvent(E);
    CloseHandle(E);
  }
  Info(KS_N_BYSTANDER, "step=bystander_ready index=%d event=%s set=%d fails=%d note=first normal stream done, teardown pending; "
       "waiting for the parent to release the second submit after the timeout recovery", g_bystanderIdx, Name, E != NULL ? 1 : 0,
       g_fail);
  if (g_fail != 0) {
    return;
  }
  snprintf(Name, sizeof(Name), "Local\\kmtsmoke-bystand-go-%lu", (unsigned long)g_childPpid);
  E = OpenEventA(SYNCHRONIZE, FALSE, Name);
  if (E == NULL) {
    Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=no_go_event event=%s gle=%lu note=the parent is gone; the "
         "second submit was not tried", g_bystanderIdx, Name, GetLastError());
    return;
  }
  Cap = KS_CHILD_SYNC_MS + g_timeoutMs;
  Wr = WaitForSingleObject(E, Cap);
  CloseHandle(E);
  if (Wr != WAIT_OBJECT_0) {
    Info(KS_N_BYSTANDER, "step=bystander_check index=%d alive=0 reason=no_go wait=0x%lX cap_ms=%lu note=the parent did not release "
         "within the cap; the second submit was not tried", g_bystanderIdx, (unsigned long)Wr, (unsigned long)Cap);
    return;
  }
  g_bsAlive = BystanderResubmit(S);
}

// 父进程起 K 个旁观者并等它们报到（首条正常流跑完）。子进程命令照 -Children 的形态，只换成 -BystanderChild。
// -DryRun 不起子进程（计划行已在 main 打过）；外来适配器也不起（链在 CreateAllocation2 就停）。
static void
BystanderStart (const SMOKE *S)
{
  char        Ad[128], Args[1024], Exe[MAX_PATH], Name[96];
  HANDLE      OutDup = NULL, ErrDup = NULL, Self = GetCurrentProcess();
  ULONGLONG   Deadline;
  int         I;

  if (g_dryRun || !S->Ours) {
    return;
  }
  snprintf(Ad, sizeof(Ad), "0x%lX:0x%lX", (unsigned long)(ULONG)S->Luid.HighPart, (unsigned long)(ULONG)S->Luid.LowPart);
  if (GetModuleFileNameA(NULL, Exe, (DWORD)sizeof(Exe)) == 0) {
    snprintf(Exe, sizeof(Exe), "kmtsmoke.exe");
  }
  {   // 子进程继承本进程 stdout/stderr（-Children 同做法：可继承地复制一份）
    HANDLE Out = GetStdHandle(STD_OUTPUT_HANDLE), Err = GetStdHandle(STD_ERROR_HANDLE);

    if (Out != NULL && Out != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Out, Self, &OutDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
    if (Err != NULL && Err != INVALID_HANDLE_VALUE) {
      DuplicateHandle(Self, Err, Self, &ErrDup, 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
  }
  snprintf(Name, sizeof(Name), "Local\\kmtsmoke-bystand-go-%lu", (unsigned long)GetCurrentProcessId());
  g_bsGo = CreateEventA(NULL, TRUE, FALSE, Name);   // 手动复位：放行一次、全体可见；先建好再起子进程
  for (I = 0; I < g_bystanders; I++) {
    STARTUPINFOA Si;

    snprintf(Name, sizeof(Name), "Local\\kmtsmoke-bystand-ready-%lu-%d", (unsigned long)GetCurrentProcessId(), I + 1);
    g_bs[I].Ready = CreateEventA(NULL, TRUE, FALSE, Name);
    snprintf(Args, sizeof(Args), "\"%s\" -BystanderChild %lu %d -Timeout %lu -Adapter %s", Exe,
             (unsigned long)GetCurrentProcessId(), I + 1, (unsigned long)g_timeoutMs, Ad);
    memset(&Si, 0, sizeof(Si));
    Si.cb = sizeof(Si);
    if (OutDup != NULL) {
      Si.dwFlags = STARTF_USESTDHANDLES;
      Si.hStdOutput = OutDup;
      Si.hStdError = ErrDup != NULL ? ErrDup : OutDup;
    }
    if (g_bs[I].Ready == NULL || g_bsGo == NULL ||
        !CreateProcessA(NULL, Args, NULL, NULL, TRUE, 0, NULL, NULL, &Si, &g_bs[I].Pi)) {
      Fail(KS_N_BYSTANDER, "step=bystanders_spawn index=%d gle=%lu cmd=%s", I + 1, GetLastError(), Args);
      continue;
    }
    CloseHandle(g_bs[I].Pi.hThread);
    g_bsSpawned++;
    Info(KS_N_BYSTANDER, "step=bystanders_spawn index=%d pid=%lu cmd=%s", I + 1, (unsigned long)g_bs[I].Pi.dwProcessId, Args);
  }
  if (OutDup != NULL) {
    CloseHandle(OutDup);
  }
  if (ErrDup != NULL) {
    CloseHandle(ErrDup);
  }
  // 等"报到或先退"：先退 = 它自己的链早期失败，也算收齐（工具必须能收场）；等不到就 FAIL，挂死链照跑
  Deadline = GetTickCount64() + KS_CHILD_SYNC_MS + g_timeoutMs;
  for (I = 0; I < g_bystanders; I++) {
    HANDLE    Two[2];
    DWORD     Wr;
    ULONGLONG Now = GetTickCount64();

    if (g_bs[I].Pi.hProcess == NULL) {
      continue;
    }
    Two[0] = g_bs[I].Ready;
    Two[1] = g_bs[I].Pi.hProcess;
    Wr = WaitForMultipleObjects(2, Two, FALSE, Deadline > Now ? (DWORD)(Deadline - Now) : 0);
    if (Wr == WAIT_OBJECT_0) {
      g_bs[I].Arrived = 1;
    } else if (Wr == WAIT_OBJECT_0 + 1) {
      Info(KS_N_BYSTANDER, "step=bystanders_ready index=%d note=the child exited before reporting; its own chain failed (see its "
           "lines)", I + 1);
    } else {
      Fail(KS_N_BYSTANDER, "step=bystanders_ready index=%d note=no report within %lu ms (hung? see its lines); the culprit hang "
           "chain runs anyway", I + 1, (unsigned long)(KS_CHILD_SYNC_MS + g_timeoutMs));
    }
  }
}

// 父进程收尾：放行旁观者、收退、每个旁观者一行结果（SMOKE-42）、汇总（SMOKE-43 bystanders_alive=n/K）、RESULT。
// 放行在 RunSmoke 返回之后：肇事设备与上下文先在内部保持窗口（KS_BYSTANDER_HOLD_MS）里活过复位，再拆除、放行。
// 退出码按本次会话的约定：有旁观者丢设备时非 0（开关 EngineReset 关时这是预期结果，判据由回归脚本按开关选）。
static int
BystanderFinish (int ChainOk)
{
  int   I, Alive = 0, ToolFail = 0, Total = g_bystanders;
  DWORD Wr;

  if (g_dryRun) {
    Say("RESULT INFO mode=bystanders bystanders_alive=0/%d fails=0 note=dry run: plan only, no child spawned, nothing submitted",
        Total);
    return 0;
  }
  if (g_bsSpawned == 0) {
    if (g_fail != 0) {
      Say("RESULT FAIL mode=bystanders bystanders_alive=0/%d fails=%d note=no bystander was spawned (see the lines above)", Total,
          g_fail);
      return 1;
    }
    Say("RESULT INFO mode=bystanders bystanders_alive=0/%d fails=0 note=no bystander was spawned (see the lines above)", Total);
    return 0;
  }
  if (g_bsGo != NULL) {
    SetEvent(g_bsGo);                               // 肇事设备已在内部保持窗口里活过复位、拆除完毕：放行第二次提交
  }
  for (I = 0; I < g_bystanders; I++) {
    if (g_bs[I].Pi.hProcess == NULL) {
      ToolFail++;
      continue;
    }
    Wr = WaitForSingleObject(g_bs[I].Pi.hProcess, g_timeoutMs + KS_BYSTANDER_REAP_MS);
    if (Wr != WAIT_OBJECT_0) {
      Fail(KS_N_BYSTANDER, "step=bystanders_reap index=%d note=still running %lu ms after the release (hung? see its last line); "
           "terminating", I + 1, (unsigned long)(g_timeoutMs + KS_BYSTANDER_REAP_MS));
      TerminateProcess(g_bs[I].Pi.hProcess, KS_KILL_EXIT);
      WaitForSingleObject(g_bs[I].Pi.hProcess, 5000);
    }
    GetExitCodeProcess(g_bs[I].Pi.hProcess, &g_bs[I].Code);
    CloseHandle(g_bs[I].Pi.hProcess);
    CloseHandle(g_bs[I].Ready);
    g_bs[I].Pi.hProcess = NULL;
    g_bs[I].Ready = NULL;
    if (g_bs[I].Code == 0) {
      Alive++;
      Pass(KS_N_BYSTANDER, "step=bystander index=%d pid=%lu exit=0 alive=1 note=survived the timeout recovery and completed the "
           "second submit", I + 1, (unsigned long)g_bs[I].Pi.dwProcessId);
    } else if (g_bs[I].Code == KS_BYSTANDER_EXIT_LOST) {
      Info(KS_N_BYSTANDER, "step=bystander index=%d pid=%lu exit=%lu alive=0 reason=device_removed note=its device is gone after the "
           "recovery (expected with EngineReset off; the regression script picks the verdict by the switch)", I + 1,
           (unsigned long)g_bs[I].Pi.dwProcessId, (unsigned long)g_bs[I].Code);
    } else {
      ToolFail++;
      Fail(KS_N_BYSTANDER, "step=bystander index=%d pid=%lu exit=0x%lX alive=0 reason=%s note=not a device-removed result (see the "
           "child's own lines)", I + 1, (unsigned long)g_bs[I].Pi.dwProcessId, (unsigned long)g_bs[I].Code,
           g_bs[I].Code == KS_KILL_EXIT ? "hung past the reap deadline, terminated"
                                        : (g_bs[I].Code == STILL_ACTIVE ? "still alive 5 s after TerminateProcess"
                                                                        : "the child failed in its own chain"));
    }
  }
  if (g_bsGo != NULL) {
    CloseHandle(g_bsGo);
    g_bsGo = NULL;
  }
  if (ToolFail == 0 && Alive == Total) {
    Pass(KS_N_BYSTANDERSUM, "step=bystanders_summary bystanders_alive=%d/%d note=every bystander kept its device across the timeout "
         "recovery", Alive, Total);
  } else {
    Info(KS_N_BYSTANDERSUM, "step=bystanders_summary bystanders_alive=%d/%d lost=%d tool_fails=%d culprit_chain_ok=%d note=the tool "
         "reports the count; the expected count depends on the EngineReset switch", Alive, Total, Total - Alive, ToolFail, ChainOk);
  }
  if (ToolFail != 0 || g_fail != 0) {
    Say("RESULT FAIL mode=bystanders bystanders_alive=%d/%d fails=%d", Alive, Total, g_fail);
    return 1;
  }
  if (Alive == Total) {
    Say("RESULT PASS mode=bystanders bystanders_alive=%d/%d fails=0", Alive, Total);
    return 0;
  }
  Say("RESULT INFO mode=bystanders bystanders_alive=%d/%d fails=0 note=%d of %d bystander(s) lost the device after the timeout "
      "recovery (expected with EngineReset off)", Alive, Total, Total - Alive, Total);
  return 1;
}

// 在 hDevice 上 CreateContextVirtual 一次（NodeOrdinal 0、ClientHint UNKNOWN、RKG_CTX_PRIV 整块）。Flags 由调用方定：系统没对这块
// 适配器打开硬件调度时为 0；打开了必须带 HwQueueSupported（0x10），不带时系统在调驱动之前就回 0xC0000001。
// EngineAffinity 先 0x1（系统上下文实测值，29 §6-8、18c §8.1 #9），回 INVALID_PARAMETER 且还是 1 时换 0 再试一次
// （头文件没说 0 合不合法）
static NTSTATUS
CreateCtxOn (D3DKMT_HANDLE hDevice, RKG_CTX_PRIV *Cp, UINT *Aff, D3DKMT_HANDLE *hOut, int HwQueueSupported)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  NTSTATUS                     Nt;

  for (;;) {
    memset(&Cc, 0, sizeof(Cc));
    Cc.hDevice = hDevice;
    Cc.NodeOrdinal = 0;
    Cc.EngineAffinity = *Aff;
    Cc.Flags.HwQueueSupported = (HwQueueSupported != 0) ? 1u : 0u;   // 0x10：与节点声明的上下文调度一致才收
    Cc.pPrivateDriverData = Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof(*Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual(&Cc);
    if (Nt == (NTSTATUS)0xC000000DL && *Aff == 1) {
      Info(KS_N_CONTEXT, "step=create_context_virtual affinity=1 nt=%s note=retrying with EngineAffinity 0", Ktx(Nt));
      *Aff = 0;
      continue;
    }
    break;
  }
  *hOut = Cc.hContext;
  return Nt;
}

// 同上，建在 S 的主设备上（除 -FatalPreempt 的肇事上下文外，各处都建在这里）
static NTSTATUS
CreateCtx (SMOKE *S, RKG_CTX_PRIV *Cp, UINT *Aff, D3DKMT_HANDLE *hOut, int HwQueueSupported)
{
  return CreateCtxOn(S->hDevice, Cp, Aff, hOut, HwQueueSupported);
}

// ---- -Share 跨进程共享分配 ------------------------------------

// 公共开场：开适配器 → 设备 → 分页队列 → GPU_INFO（取不到退板上常量，RunSmoke 同）。返回 1 = 成功；0 = 已 FAIL（Teardown 收场）
static int
ShareOpenBase (SMOKE *S)
{
  D3DKMT_OPENADAPTERFROMLUID    O;
  D3DKMT_CREATEDEVICE           Cd;
  D3DKMT_CREATEPAGINGQUEUE      Pq;
  struct rkgpu_panthor_gpu_info Gi;
  NTSTATUS                      Nt;
  int32_t                       St = 0;

  memset(&O, 0, sizeof(O));
  O.AdapterLuid = S->Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Nt != 0) { Fail(KS_N_SHARE, "step=open_adapter luid=%s nt=%s", LuidStr(S->Luid), Ktx(Nt)); return 0; }
  S->hAdapter = O.hAdapter;
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = S->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0) { Fail(KS_N_SHARE, "step=create_device nt=%s", Ktx(Nt)); return 0; }
  S->hDevice = Cd.hDevice;
  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = S->hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0) { Fail(KS_N_SHARE, "step=create_paging_queue nt=%s", Ktx(Nt)); return 0; }
  S->hQueue = Pq.hPagingQueue;
  S->hQueueSync = Pq.hSyncObject;
  S->QueueFenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;
  Pass(KS_N_SHARE, "step=open_base hadapter=0x%X hdevice=0x%X hqueue=0x%X nt=%s", S->hAdapter, S->hDevice, S->hQueue, Ktx(Nt));
  S->ShaderPresent = KS_SHADER_PRESENT_BOARD;
  S->TilerPresent = KS_TILER_PRESENT_BOARD;
  if (QueryGpuInfo(S->hAdapter, S->hDevice, &Gi, &Nt, &St) && Gi.shader_present != 0 && Gi.tiler_present != 0) {
    S->ShaderPresent = Gi.shader_present;
    S->TilerPresent = Gi.tiler_present;
  }
  return 1;
}

// 建一个分配（-Share 的 CS 页 / 共享页共用；Shared = 1 时 Flags = CreateResource|CreateShared|NtSecuritySharing——NtSecuritySharing
// 是 D3DKMTShareObjects 的前提 [learn: D3DKMTShareObjects Remarks]；NT 共享下 hGlobalShare 恒 0）。返回 1 = 建成；0 = 已 FAIL
static int
ShareCreateAlloc (SMOKE *S, unsigned I, int Shared)
{
  D3DKMT_CREATEALLOCATION Ca;
  D3DDDI_ALLOCATIONINFO2  Ai;
  uint32_t                 Sz = (I == 0) ? g_csBytes : KS_PAGE;
  NTSTATUS                 Nt;

  AllocPrivFill(&S->A[I].Priv, S->A[I].PrivFlags, I, Sz);
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &S->A[I].Priv;
  Ai.PrivateDriverDataSize = (UINT)sizeof(S->A[I].Priv);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = S->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  if (Shared) { Ca.Flags.CreateResource = 1;  Ca.Flags.CreateShared = 1;  Ca.Flags.NtSecuritySharing = 1; }
  Nt = D3DKMTCreateAllocation2(&Ca);
  if (Nt != 0 || Ai.hAllocation == 0) {
    Fail(KS_N_SHARE, "step=create_allocation alloc=%s shared=%d size=%u priv_flags=0x%04X nt=%s halloc=0x%X", S->A[I].Name, Shared,
         Sz, S->A[I].Priv.Base.Flags, Ktx(Nt), Ai.hAllocation);
    return 0;
  }
  S->A[I].h = Ai.hAllocation;
  S->A[I].hRes = Ca.hResource;                       // CreateResource 时回资源句柄——ShareObjects 共享的是它、Teardown 按它放
  if (Shared && Ca.hResource == 0) {
    Fail(KS_N_SHARE, "step=create_allocation alloc=%s halloc=0x%X hresource=0 note=CreateResource returned no resource handle",
         S->A[I].Name, S->A[I].h);
    return 0;
  }
  Pass(KS_N_SHARE, "step=create_allocation alloc=%s shared=%d flags{resource=%u shared=%u ntsec=%u} hglobal=0x%X hresource=0x%X "
       "halloc=0x%X nt=%s", S->A[I].Name, Shared, Ca.Flags.CreateResource, Ca.Flags.CreateShared, Ca.Flags.NtSecuritySharing,
       Ca.hGlobalShare, Ca.hResource, S->A[I].h, Ktx(Nt));
  return 1;
}

// 映一个分配（VidMm 缺省 VA + below-1GiB 核对，照 RunSmoke 步 6；分页 fence 累进 *MaxFence）。返回 1 = 映上；0 = 已 FAIL
static int
ShareMapAlloc (SMOKE *S, unsigned I, UINT64 *MaxFence)
{
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  NTSTATUS                    Nt;

  memset(&M, 0, sizeof(M));
  M.hPagingQueue = S->hQueue;
  M.BaseAddress = 0;
  M.hAllocation = S->A[I].h;
  M.OffsetInPages = 0;
  M.SizeInPages = (I == 0) ? g_csBytes / KS_PAGE : 1u;
  M.Protection.Write = 1;
  M.Protection.Execute = (S->A[I].DrvProt & RKG_PROT_NOEXEC) ? 0u : 1u;
  M.DriverProtection = S->A[I].DrvProt;
  Nt = D3DKMTMapGpuVirtualAddress(&M);
  if (!KtOk(Nt) || M.VirtualAddress == 0) {
    Fail(KS_N_SHARE, "step=map_gpu_va alloc=%s drvprot=0x%llX nt=%s va=0x%llX", S->A[I].Name, (unsigned long long)M.DriverProtection,
         Ktx(Nt), (unsigned long long)M.VirtualAddress);
    return 0;
  }
  S->A[I].Mapped = 1;
  S->A[I].Va = M.VirtualAddress;
  if (M.PagingFenceValue > *MaxFence) { *MaxFence = M.PagingFenceValue; }
  if (S->A[I].Va + KS_PAGE > KS_VA_1G) {
    Fail(KS_N_SHARE, "step=va_check alloc=%s va=0x%llX below_1g=0 note=below-1-GiB precondition not met", S->A[I].Name,
         (unsigned long long)S->A[I].Va);
    return 0;
  }
  Pass(KS_N_SHARE, "step=map_gpu_va alloc=%s va=0x%llX below_1g=1 fence=%llu nt=%s", S->A[I].Name, (unsigned long long)S->A[I].Va,
       (unsigned long long)M.PagingFenceValue, Ktx(Nt));
  return 1;
}

// MakeResident + 等分页 fence（超时走 AbortNoTeardown：分页没收时 Destroy* 可能挂住，kmtprobe 同做法）。返回 1 = 驻留落定
static int
ShareResident (SMOKE *S, D3DKMT_HANDLE *List, unsigned N, UINT64 *MaxFence)
{
  D3DDDI_MAKERESIDENT Mr;
  DWORD               Ms;
  NTSTATUS            Nt;
  int                 W;

  memset(&Mr, 0, sizeof(Mr));
  Mr.hPagingQueue = S->hQueue;
  Mr.NumAllocations = N;
  Mr.AllocationList = List;
  Nt = D3DKMTMakeResident(&Mr);
  if (!KtOk(Nt)) { Fail(KS_N_SHARE, "step=make_resident n=%u nt=%s", N, Ktx(Nt)); return 0; }
  if (Mr.PagingFenceValue > *MaxFence) { *MaxFence = Mr.PagingFenceValue; }
  Pass(KS_N_SHARE, "step=make_resident n=%u num_out=%u fence=%llu nt=%s", N, Mr.NumAllocations,
       (unsigned long long)Mr.PagingFenceValue, Ktx(Nt));
  W = WaitFence(KS_N_SHARE, "wait_paging_fence", S->hDevice, S->hQueueSync, *MaxFence, KS_PAGING_TIMEOUT_MS, &Ms);
  if (W == 0) { return 0; }
  if (W < 0) {
    Fail(KS_N_SHARE, "step=wait_paging_fence fence=%llu ms=%lu note=paging fence not reached within %u ms",
         (unsigned long long)*MaxFence, (unsigned long)Ms, KS_PAGING_TIMEOUT_MS);
    AbortNoTeardown(KS_N_SHARE, "paging fence timeout");
  }
  Pass(KS_N_SHARE, "step=wait_paging_fence fence=%llu ms=%lu", (unsigned long long)*MaxFence, (unsigned long)Ms);
  return 1;
}

// -Share 子进程（内部角色 -ShareChild <nt-handle>，句柄经 CreateProcess 继承）：自己建设备/分页队列/上下文 →
// D3DKMTQueryResourceInfoFromNtHandle → D3DKMTOpenResourceFromNtHandle（pOpenAllocationInfo2[].hAllocation 出参由内核回填；创建期
// 私有数据经 pTotalPrivateDriverDataBuffer 回来）→ MapGpuVirtualAddress（自己 VM 的 VA）→ MakeResident → GPU 流：SYNC_WAIT64 读
// 父进程 CPU 写的 [D] 源图样、SYNC_ADD64 把结果写进同一分配 [D+16]（iter status 落 [D+24]）→ 等 fence → Lock2 校验 →
// DestroyAllocation2 放自己打开的 hAllocation（= 开侧的关法，dxgkrnl 对 KMD 发 CloseAllocation；共享分配的生命周期路）
static int
RunShareChild (void)
{
  SMOKE                                     S;
  D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE      Qr;
  D3DKMT_OPENRESOURCEFROMNTHANDLE           Or;
  D3DDDI_OPENALLOCATIONINFO2                Oi;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2       Cf;
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  D3DKMT_HANDLE                             List[2];
  RKG_CTX_PRIV                              Cp;
  RKG_SUB_PRIV                              Sp;
  uint8_t                                   PrivBuf[128];
  uint64_t                                  Cs[KS_SHARE_CS_MAX], Rd[6];
  UINT64                                    MaxFence = 0, Val = 1;
  NTSTATUS                                  Nt;
  DWORD                                     Ms;
  void                                     *Cpu = NULL;
  UINT                                      Aff = 1, Other = 0;
  unsigned                                  Nw = 0;     // 流的实际指令数（64 位常量各占两条 MOVE32）
  int                                       W, Have;

  memset(&S, 0, sizeof(S));
  Info(KS_N_SHARE, "step=child_plan nt_handle=0x%llX timeout_ms=%lu note=own device+context, then open -> map -> GPU wait(src)+"
       "add(dst) -> fence -> verify -> close", (unsigned long long)g_shareNt, (unsigned long)g_timeoutMs);
  Have = AcquireTarget(&S.Luid, &S.Ours);
  if (Have != 1 || !S.Ours) {   // 防御：PC 无本驱动时父进程先退（adapter=none INFO），子进程本来不会起
    Fail(KS_N_SHARE, "step=child_open_adapter note=%s", Have == 2 ? "adapter=none" : (Have == 1 ? "foreign adapter" : "adapter error"));
    Say("RESULT FAIL mode=share_child fails=%d", g_fail);
    return 1;
  }
  if (!ShareOpenBase(&S)) { goto Out; }
  CtxPrivFill(&Cp, S.ShaderPresent, S.TilerPresent, 1);
  Nt = CreateCtx(&S, &Cp, &Aff, &S.C[0].hContext, 0);   // -Share 另有建法（跨进程），不走硬件队列链
  if (Nt != 0 || S.C[0].hContext == 0) {
    Fail(KS_N_SHARE, "step=create_context_virtual priv_size=%u nt=%s hcontext=0x%X", (unsigned)sizeof(Cp), Ktx(Nt), S.C[0].hContext);
    goto Out;
  }
  Pass(KS_N_SHARE, "step=create_context_virtual hcontext=0x%X nt=%s", S.C[0].hContext, Ktx(Nt));
  memset(&Qr, 0, sizeof(Qr));
  Qr.hDevice = S.hDevice;
  Qr.hNtHandle = (HANDLE)(uintptr_t)g_shareNt;
  Nt = D3DKMTQueryResourceInfoFromNtHandle(&Qr);
  if (Nt != 0 || Qr.NumAllocations != 1) {         // 验收：父只建 1 个分配；Oi 是单个结构，> 1 时内核会写出界
    Fail(KS_N_SHARE, "step=query_resource_info nt=%s nalloc=%u total_priv=%u note=handle 0x%llX not resolvable", Ktx(Nt),
         Qr.NumAllocations, Qr.TotalPrivateDriverDataSize, (unsigned long long)g_shareNt);
    goto Out;
  }
  Pass(KS_N_SHARE, "step=query_resource_info nalloc=%u total_priv=%u res_priv=%u nt=%s", Qr.NumAllocations, Qr.TotalPrivateDriverDataSize,
       Qr.ResourcePrivateDriverDataSize, Ktx(Nt));
  memset(&Oi, 0, sizeof(Oi));
  memset(PrivBuf, 0, sizeof(PrivBuf));
  memset(&Or, 0, sizeof(Or));
  Or.hDevice = S.hDevice;
  Or.hNtHandle = Qr.hNtHandle;
  Or.NumAllocations = Qr.NumAllocations;
  Or.pOpenAllocationInfo2 = &Oi;
  Or.TotalPrivateDriverDataBufferSize = (Qr.TotalPrivateDriverDataSize != 0 && Qr.TotalPrivateDriverDataSize <= sizeof(PrivBuf)) ?
                                       Qr.TotalPrivateDriverDataSize : (UINT)sizeof(PrivBuf);
  Or.pTotalPrivateDriverDataBuffer = PrivBuf;
  Nt = D3DKMTOpenResourceFromNtHandle(&Or);
  if (Nt != 0 || Oi.hAllocation == 0) {
    Fail(KS_N_SHARE, "step=open_resource_from_nt_handle nt=%s halloc=0x%X hresource=0x%X", Ktx(Nt), Oi.hAllocation, Or.hResource);
    goto Out;
  }
  S.A[2].h = Oi.hAllocation;                        // Teardown Free 它的 VA，再按 hResource 放开侧资源（D3D 运行时的关法）
  S.A[2].hRes = Or.hResource;
  S.A[2].Name = "shared-open";
  S.A[2].DrvProt = RKG_PROT_UNCACHED | RKG_PROT_NOEXEC;
  {   // 创建期私有数据核对（两处之一有 RKG_ALLOC_PRIV2 即算回程；KMD 的 OpenAllocation 不读它，alloc.c 只记尺寸）
    RKG_ALLOC_PRIV2 *P2 = (Oi.pPrivateDriverData != NULL && Oi.PrivateDriverDataSize >= sizeof(RKG_ALLOC_PRIV2)) ?
                          (RKG_ALLOC_PRIV2 *)Oi.pPrivateDriverData : (RKG_ALLOC_PRIV2 *)PrivBuf;

    if (Or.TotalPrivateDriverDataBufferSize >= sizeof(*P2) && P2->Base.Magic == RKG_ALLOC_PRIV_MAGIC &&
        P2->Base.Version == RKG_ALLOC_PRIV_VERSION_2) {
      Pass(KS_N_SHARE, "step=open_resource_from_nt_handle halloc=0x%X hresource=0x%X priv{magic=0x%08X version=%u flags=0x%04X "
           "label=0x%llX} note=creation private data round-tripped", Oi.hAllocation, Or.hResource, P2->Base.Magic, P2->Base.Version,
           P2->Base.Flags, (unsigned long long)P2->Base.Label);
    } else {
      Info(KS_N_SHARE, "step=open_resource_from_nt_handle halloc=0x%X hresource=0x%X priv{ptr=%p size=%u/%u} note=private data not in "
           "the expected form (recorded only)", Oi.hAllocation, Or.hResource, Oi.pPrivateDriverData, Oi.PrivateDriverDataSize,
           Or.TotalPrivateDriverDataBufferSize);
    }
  }
  S.A[0].Name = "cs";
  if (!ShareCreateAlloc(&S, 0, 0) || !ShareMapAlloc(&S, 0, &MaxFence) || !ShareMapAlloc(&S, 2, &MaxFence)) { goto Out; }
  List[0] = S.A[0].h;
  List[1] = S.A[2].h;
  if (!ShareResident(&S, List, 2, &MaxFence)) { goto Out; }
  memset(&Cf, 0, sizeof(Cf));
  Cf.hDevice = S.hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.NoGPUAccess = 1;
  Cf.Info.MonitoredFence.InitialFenceValue = 0;
  Cf.Info.MonitoredFence.EngineAffinity = 0;
  Nt = D3DKMTCreateSynchronizationObject2(&Cf);
  if (Nt != 0 || Cf.hSyncObject == 0) { Fail(KS_N_SHARE, "step=create_sync_object nt=%s hsync=0x%X", Ktx(Nt), Cf.hSyncObject); goto Out; }
  S.C[0].hFence = Cf.hSyncObject;
  S.C[0].FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  // 两个图样都 ≥ 2^48，经 CsMove64 各装成两条 MOVE32（一条 MOVE48 会丢高 16 位：WAIT 比较值被截短仍放行，
  // 结果字写成 0x00005A5A3C3C5A5A）。共 8 条 = 64 B，在本进程自己的 CS 页偏移 0（KMD 只要求 64 B 对齐、8 B 倍数）
  Cs[Nw++] = CsMove48(KS_REG_ADDR, S.A[2].Va);      // GPU 读父进程 CPU 写的源图样（等不到 = 父写没到 / 映的不是同一页）
  Nw += CsMove64(&Cs[Nw], KS_REG_VAL, KS_SHARE_SRC);
  Cs[Nw++] = CsSyncWait64Ge(KS_REG_ADDR, KS_REG_VAL);
  Cs[Nw++] = CsMove48(KS_REG_ADDR, S.A[2].Va + 16u); // 结果写同一分配的另一半（iter status 落 [D+24]）
  Nw += CsMove64(&Cs[Nw], KS_REG_VAL, KS_SHARE_RES);
  Cs[Nw++] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
  if (!LockRw(&S, 0, 1, Cs, Nw, NULL, &Cpu)) { goto Out; }
  Pass(KS_N_SHARE, "step=write_cs gpu_va=0x%llX words=%u stream=\"WAIT [D]>=%llX; ADD64 [D+16]+=%llX\" imm64=move32x2 readback=match",
       (unsigned long long)S.A[0].Va, Nw, (unsigned long long)KS_SHARE_SRC, (unsigned long long)KS_SHARE_RES);
  SubPrivFill(&Sp, S.A[0].Va, Nw * 8u);
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = S.A[0].Va;
  Sc.CommandLength = Nw * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = S.C[0].hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Sc);
  if (Nt != 0) { Fail(KS_N_SHARE, "step=submit_command commands=0x%llX nt=%s", (unsigned long long)Sc.Commands, Ktx(Nt)); goto Out; }
  Info(KS_N_SHARE, "step=submit_command hcontext=0x%X commands=0x%llX nt=%s", S.C[0].hContext, (unsigned long long)Sc.Commands, Ktx(Nt));
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = S.C[0].hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S.C[0].hFence;
  Sg.MonitoredFenceValueArray = &Val;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  if (Nt != 0) { Fail(KS_N_SHARE, "step=signal_from_gpu value=1 nt=%s", Ktx(Nt)); goto Out; }
  W = WaitFence(KS_N_SHARE, "wait_fence", S.hDevice, S.C[0].hFence, 1, g_timeoutMs, &Ms);
  if (W < 0) {
    Fail(KS_N_SHARE, "step=wait_fence note=GPU stream did not complete within %lu ms (the wait on the source never passed?)",
         (unsigned long)g_timeoutMs);
  }
  if (W <= 0) { goto Out; }
  Pass(KS_N_SHARE, "step=wait_fence value=1 ms=%lu", (unsigned long)Ms);
  if (!LockRw(&S, 2, 0, Rd, 6, &Other, &Cpu)) { goto Out; }   // Lock2 读自己打开的共享分配
  if (Rd[0] == KS_SHARE_SRC && Rd[2] == KS_SHARE_RES && Rd[3] == 0 && Other == 0) {
    Pass(KS_N_SHARE, "step=child_verify src=match res=match status=0 note=the GPU read the parent's CPU-written pattern and wrote "
         "the result into the same allocation");
  } else {
    Fail(KS_N_SHARE, "step=child_verify src=0x%llX(want 0x%llX) res=0x%llX(want 0x%llX) status=0x%llX other_nonzero=%u",
         (unsigned long long)Rd[0], (unsigned long long)KS_SHARE_SRC, (unsigned long long)Rd[2], (unsigned long long)KS_SHARE_RES,
         (unsigned long long)Rd[3], Other);
  }
Out:
  Teardown(&S);
  if (g_fail != 0) { Say("RESULT FAIL mode=share_child fails=%d", g_fail); return 1; }
  Say("RESULT PASS mode=share_child fails=0");
  return 0;
}

// -Share 父进程：CS 页 + 共享分配（不带 F_EXCLUSIVE → 独占不符计数 excl_mismatch 不该涨）→ 上下文 + CPU 写源图样与再提交流 →
// D3DKMTShareObjects 出 NT 句柄 → DuplicateHandle 出可继承副本（CreateProcess bInheritHandles = TRUE 时继承句柄保值，子进程直接
// 用命令行上的值）→ 起子进程收退 → Lock2 读回比对 → 子进程退出后再提交一次（设备/分配仍可用）→ 拆除 + 0xE01 判 Open/Close 成对
static int
RunShareParent (void)
{
  SMOKE                                     S;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2       Cf;
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  D3DKMT_HANDLE                             List[2], hMonA = 0, hMonD = 0;
  RKG_CTX_PRIV                              Cp;
  RKG_SUB_PRIV                              Sp;
  OBJECT_ATTRIBUTES                         Oa;
  rkgpu_diag_counters                       Before = {0}, After = {0};
  HANDLE                                    hNt = NULL, hNtInh = NULL, hProc = NULL, OutDup = NULL, ErrDup = NULL,
                                            Self = GetCurrentProcess();
  uint64_t                                  Cs[KS_SHARE_CS_MAX], Rd[6];
  UINT64                                    MaxFence = 0, Val = 1;
  NTSTATUS                                  Nt;
  DWORD                                     Ms, Code = 0, Wr;
  void                                     *Cpu = NULL;
  UINT                                      Aff = 1, Other = 0;
  unsigned                                  Nw = 0;     // 再提交流的实际指令数（KS_SHARE_PARENT 占两条 MOVE32）
  int                                       W, Have, HaveMon = 0, Stable = 0;
  int32_t                                   St = 0;
  char                                      Ad[128], Cmd[4096], Exe[MAX_PATH];
  const char                               *ShVia = "hresource";   // 验收：ShareObjects 实际用的句柄形态
  STARTUPINFOA                              Si;
  PROCESS_INFORMATION                       Pi;

  memset(&S, 0, sizeof(S));
  memset(&Pi, 0, sizeof(Pi));
  Have = AcquireTarget(&S.Luid, &S.Ours);
  if (Have == 2) { Say("RESULT INFO mode=share fails=0 note=adapter=none"); return 0; }
  if (Have == 1 && !S.Ours) { Say("RESULT INFO mode=share fails=0 note=foreign adapter"); return 0; }
  if (Have != 1) { Say("RESULT FAIL mode=share fails=%d", g_fail); return 1; }
  {   // 监测设备整个运行保持打开，起子进程前取 0xE01
    D3DKMT_OPENADAPTERFROMLUID O;
    D3DKMT_CREATEDEVICE        Cd;

    memset(&O, 0, sizeof(O));
    O.AdapterLuid = S.Luid;
    Nt = D3DKMTOpenAdapterFromLuid(&O);
    if (Nt == 0) {
      memset(&Cd, 0, sizeof(Cd));
      Cd.hAdapter = O.hAdapter;
      Nt = D3DKMTCreateDevice(&Cd);
      if (Nt == 0 && CountersSnap(O.hAdapter, Cd.hDevice, &Before, &Nt, &St)) {
        hMonA = O.hAdapter;
        hMonD = Cd.hDevice;
        HaveMon = 1;
      }
    }
    if (!HaveMon) { Info(KS_N_SHARE, "step=share_monitor nt=%s note=monitor device unavailable; balance not judged", Ktx(Nt)); }
  }
  if (!ShareOpenBase(&S)) { goto Out; }
  if (CountersSnap(S.hAdapter, S.hDevice, &S.Before, &Nt, &St)) {
    S.HaveBefore = 1;                               // 拆除时 CountersDelta 顺带打出 alloc{opened closed} 增量
  }
  S.A[0].Name = "cs";
  S.A[1].Name = "share";
  S.A[1].PrivFlags = (uint16_t)RKG_ALLOC_PRIV_F_UNCACHED;   // 共享页 NC（与数据页相同）；不带 F_EXCLUSIVE
  S.A[1].DrvProt = RKG_PROT_UNCACHED | RKG_PROT_NOEXEC;
  if (!ShareCreateAlloc(&S, 0, 0) || !ShareCreateAlloc(&S, 1, 1) || !ShareMapAlloc(&S, 0, &MaxFence) ||
      !ShareMapAlloc(&S, 1, &MaxFence)) { goto Out; }
  List[0] = S.A[0].h;
  List[1] = S.A[1].h;
  if (!ShareResident(&S, List, 2, &MaxFence)) { goto Out; }
  CtxPrivFill(&Cp, S.ShaderPresent, S.TilerPresent, 1);     // 父进程的上下文
  Nt = CreateCtx(&S, &Cp, &Aff, &S.C[0].hContext, 0);   // -Share 的父进程上下文同上，不走硬件队列链
  memset(&Cf, 0, sizeof(Cf));
  Cf.hDevice = S.hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.NoGPUAccess = 1;
  Cf.Info.MonitoredFence.InitialFenceValue = 0;
  if (Nt != 0 || S.C[0].hContext == 0 || D3DKMTCreateSynchronizationObject2(&Cf) != 0 || Cf.hSyncObject == 0) {
    Fail(KS_N_SHARE, "step=create_context_virtual nt=%s note=parent device/context + monitored fence", Ktx(Nt));
    goto Out;
  }
  S.C[0].hFence = Cf.hSyncObject;
  S.C[0].FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  Pass(KS_N_SHARE, "step=create_context_virtual hcontext=0x%X hsync=0x%X nt=%s", S.C[0].hContext, S.C[0].hFence, Ktx(Nt));
  Cs[Nw++] = CsMove48(KS_REG_ADDR, S.A[1].Va + 32u); // 子进程退出后父进程再提交的目标（[D+32]，不碰判定用的 [D]/[D+16]）
  Nw += CsMove64(&Cs[Nw], KS_REG_VAL, KS_SHARE_PARENT); // ≥ 2^48，两条 MOVE32（原 MOVE48 丢高 16 位）
  Cs[Nw++] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
  Rd[0] = KS_SHARE_SRC;                             // 源图样：整页清 0 后写 [D]（子进程 GPU 的 SYNC_WAIT64 读它）
  if (!LockRw(&S, 0, 1, Cs, Nw, NULL, &Cpu) || !LockRw(&S, 1, 1, Rd, 1, NULL, &Cpu)) { goto Out; }
  Pass(KS_N_SHARE, "step=write_src gpu_va=0x%llX src=0x%llX note=CPU-written via Lock2 (F_UNCACHED: the GPU reads it NC directly)",
       (unsigned long long)S.A[1].Va, (unsigned long long)KS_SHARE_SRC);
  InitializeObjectAttributes(&Oa, NULL, 0, NULL, NULL);      // 匿名对象（跨进程只经句柄传递，不占名字空间）
  // 验收：先共享 D3DKMT 资源句柄（CreateResource 回的 hResource；DXGI CreateSharedHandle 同做法，Linux dxgkrnl 的 share_objects
  // 只收 resource / syncobject【推断，Windows 未实测】）；被拒再退回分配句柄（learn Remarks 字面写"an allocation"），行里记哪种成了
  Nt = D3DKMTShareObjects(1, &S.A[1].hRes, &Oa, SHARED_ALLOCATION_ALL_ACCESS, &hNt);
  if (Nt != 0 || hNt == NULL) {
    NTSTATUS NtRes = Nt;

    Info(KS_N_SHARE, "step=share_objects via=hresource hresource=0x%X nt=%s note=refused; retrying with the allocation handle",
         S.A[1].hRes, Ktx(NtRes));
    hNt = NULL;
    ShVia = "halloc";
    Nt = D3DKMTShareObjects(1, &S.A[1].h, &Oa, SHARED_ALLOCATION_ALL_ACCESS, &hNt);
    if (Nt != 0 || hNt == NULL) {
      Fail(KS_N_SHARE, "step=share_objects hresource=0x%X nt_res=%s halloc=0x%X nt_alloc=%s note=both handle forms refused", S.A[1].hRes,
           Ktx(NtRes), S.A[1].h, Ktx(Nt));
      goto Out;
    }
  }
  Pass(KS_N_SHARE, "step=share_objects cObjects=1 via=%s hresource=0x%X halloc=0x%X access=0x%lX nt_handle=%p nt=%s", ShVia,
       S.A[1].hRes, S.A[1].h, (unsigned long)SHARED_ALLOCATION_ALL_ACCESS, hNt, Ktx(Nt));
  if (!DuplicateHandle(Self, hNt, Self, &hNtInh, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
    Fail(KS_N_SHARE, "step=share_objects_inherit gle=%lu note=making the NT handle inheritable failed", GetLastError());
    goto Out;
  }
  {   // 子进程继承 stdout/stderr（-Children 同款）+ 可继承 NT 句柄
    HANDLE Out = GetStdHandle(STD_OUTPUT_HANDLE), Err = GetStdHandle(STD_ERROR_HANDLE);

    if (Out != NULL && Out != INVALID_HANDLE_VALUE) { DuplicateHandle(Self, Out, Self, &OutDup, 0, TRUE, DUPLICATE_SAME_ACCESS); }
    if (Err != NULL && Err != INVALID_HANDLE_VALUE) { DuplicateHandle(Self, Err, Self, &ErrDup, 0, TRUE, DUPLICATE_SAME_ACCESS); }
  }
  snprintf(Ad, sizeof(Ad), "0x%lX:0x%lX", (unsigned long)(ULONG)S.Luid.HighPart, (unsigned long)S.Luid.LowPart);
  if (GetModuleFileNameA(NULL, Exe, (DWORD)sizeof(Exe)) == 0) { snprintf(Exe, sizeof(Exe), "kmtsmoke.exe"); }
  snprintf(Cmd, sizeof(Cmd), "\"%s\" -ShareChild 0x%llX -Timeout %lu -Adapter %s", Exe, (unsigned long long)(uintptr_t)hNtInh,
           (unsigned long)g_timeoutMs, Ad);
  memset(&Si, 0, sizeof(Si));
  Si.cb = sizeof(Si);
  if (OutDup != NULL) { Si.dwFlags = STARTF_USESTDHANDLES;  Si.hStdOutput = OutDup;  Si.hStdError = ErrDup != NULL ? ErrDup : OutDup; }
  if (!CreateProcessA(NULL, Cmd, NULL, NULL, TRUE, 0, NULL, NULL, &Si, &Pi)) {
    Fail(KS_N_SHARE, "step=child_spawn gle=%lu cmd=%s", GetLastError(), Cmd);
    goto Out;
  }
  CloseHandle(Pi.hThread);
  hProc = Pi.hProcess;
  Info(KS_N_SHARE, "step=child_spawn pid=%lu inherit_handle=0x%llX cmd=%s", (unsigned long)Pi.dwProcessId,
       (unsigned long long)(uintptr_t)hNtInh, Cmd);
  Wr = WaitForSingleObject(hProc, g_timeoutMs + KS_SHARE_REAP_MS);
  if (Wr == WAIT_OBJECT_0) {
    GetExitCodeProcess(hProc, &Code);
  } else {
    Fail(KS_N_SHARE, "step=child_reap note=still running %lu ms after the spawn (hung? see its last line); terminating",
         (unsigned long)(g_timeoutMs + KS_SHARE_REAP_MS));
    TerminateProcess(hProc, KS_KILL_EXIT);
    WaitForSingleObject(hProc, 5000);
    GetExitCodeProcess(hProc, &Code);
  }
  if (Code == 0) {
    Pass(KS_N_SHARE, "step=child_exit pid=%lu exit=0", (unsigned long)Pi.dwProcessId);
  } else {
    Fail(KS_N_SHARE, "step=child_exit pid=%lu exit=0x%lX note=%s", (unsigned long)Pi.dwProcessId, (unsigned long)Code,
         Code == KS_KILL_EXIT ? "hung past the reap deadline; terminated" : "the child failed in its own chain (see its lines)");
  }
Out:
  if (hProc != NULL) { CloseHandle(hProc); }
  if (OutDup != NULL) { CloseHandle(OutDup); }
  if (ErrDup != NULL) { CloseHandle(ErrDup); }
  if (hNtInh != NULL) { CloseHandle(hNtInh); }
  if (hNt != NULL) { CloseHandle(hNt); }
  if (hProc == NULL) { goto Out2; }   // 子进程没起来（建/共享/起进程任一步早退）：读回/再提交无从谈起（验收：免连带 FAIL 行）
  if (!LockRw(&S, 1, 0, Rd, 6, &Other, &Cpu)) { goto Out2; } // 子进程退出后 CPU 读回比对（源没被写坏 + 结果落进同一分配）
  if (Rd[0] == KS_SHARE_SRC && Rd[2] == KS_SHARE_RES && Rd[3] == 0 && Rd[4] == 0 && Other == 0) {
    Pass(KS_N_SHARE, "step=parent_verify src=match res=match status=0 parent_slot=0 note=the child's GPU write landed in the parent's "
         "allocation");
  } else {
    Fail(KS_N_SHARE, "step=parent_verify src=0x%llX(want 0x%llX) res=0x%llX(want 0x%llX) status=0x%llX parent_slot=0x%llX "
         "other_nonzero=%u", (unsigned long long)Rd[0], (unsigned long long)KS_SHARE_SRC, (unsigned long long)Rd[2],
         (unsigned long long)KS_SHARE_RES, (unsigned long long)Rd[3], (unsigned long long)Rd[4], Other);
  }
  SubPrivFill(&Sp, S.A[0].Va, Nw * 8u);             // 子进程退出后再提交一次：父进程的分配/设备/上下文仍可用
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = S.A[0].Va;
  Sc.CommandLength = Nw * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = S.C[0].hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = S.C[0].hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S.C[0].hFence;
  Sg.MonitoredFenceValueArray = &Val;
  Nt = D3DKMTSubmitCommand(&Sc);
  if (Nt != 0) { Fail(KS_N_SHARE, "step=parent_submit nt=%s note=one more submit AFTER the child exited", Ktx(Nt)); goto Out2; }
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  W = (Nt == 0) ? WaitFence(KS_N_SHARE, "wait_fence", S.hDevice, S.C[0].hFence, 1, g_timeoutMs, &Ms) : 0;
  if (W <= 0) { Fail(KS_N_SHARE, "step=parent_submit note=signal/wait after the child exited failed (nt=%s)", Ktx(Nt)); goto Out2; }
  if (!LockRw(&S, 1, 0, Rd, 6, &Other, &Cpu)) { goto Out2; }
  if (Rd[4] == KS_SHARE_PARENT && Rd[0] == KS_SHARE_SRC && Rd[2] == KS_SHARE_RES && Other == 0) {
    Pass(KS_N_SHARE, "step=parent_post_submit slot=match note=the parent's allocation/device still work after the child's "
         "open->map->write->close");
  } else {
    Fail(KS_N_SHARE, "step=parent_post_submit slot=0x%llX(want 0x%llX) src=0x%llX res=0x%llX other_nonzero=%u",
         (unsigned long long)Rd[4], (unsigned long long)KS_SHARE_PARENT, (unsigned long long)Rd[0], (unsigned long long)Rd[2], Other);
  }
Out2:
  Teardown(&S);
  if (HaveMon) {   // 板判据：0xE01 里 OpenAllocation/CloseAllocation 成对、created=destroyed=freed（settle 后判）
    if (KillSettle(hMonA, hMonD, "final", &After, &Stable, &Ms)) {
      uint32_t Cr = After.alloc.created - Before.alloc.created, De = After.alloc.destroyed - Before.alloc.destroyed,
               Fr = After.alloc.freed - Before.alloc.freed, Op = After.alloc.opened - Before.alloc.opened,
               Cl = After.alloc.closed - Before.alloc.closed,
               Ex = After.paging_ext.excl_mismatch - Before.paging_ext.excl_mismatch,   // 独占不符计数与坏句柄也机判
               Bh = After.alloc.bad_handle - Before.alloc.bad_handle;

      if (Cr == De && De == Fr && Op == Cl && Ex == 0 && Bh == 0) {
        Pass(KS_N_SHARE, "step=share_balance alloc{created=%u destroyed=%u freed=%u} open{opened=%u closed=%u} excl_mismatch=0 "
             "bad_handle=0 stable=%d note=cross-process Open/Close paired (0xE01); the shared allocation carries no F_EXCLUSIVE", Cr, De,
             Fr, Op, Cl, Stable);
      } else {
        Fail(KS_N_SHARE, "step=share_balance alloc{created=%u destroyed=%u freed=%u} open{opened=%u closed=%u} excl_mismatch=%u "
             "bad_handle=%u stable=%d note=imbalance / exclusive VM mismatch / unknown handle across the share run", Cr, De, Fr, Op, Cl, Ex, Bh, Stable);
      }
    }
    {
      D3DKMT_DESTROYDEVICE Dd;
      D3DKMT_CLOSEADAPTER  Ca;

      memset(&Dd, 0, sizeof(Dd));
      Dd.hDevice = hMonD;
      D3DKMTDestroyDevice(&Dd);
      memset(&Ca, 0, sizeof(Ca));
      Ca.hAdapter = hMonA;
      D3DKMTCloseAdapter(&Ca);
    }
  }
  if (g_fail != 0) { Say("RESULT FAIL mode=share fails=%d", g_fail); return 1; }
  Say("RESULT PASS mode=share fails=0");
  return 0;
}

// ---- 平铺资源的 GPU 地址更新（-UpdateVa） -------------------------------------------------------------------------------
//
// 文档：D11-OPT-TGVA
// 用途：验证预留 GPU 地址、页表更新与渲染次序的六条路径。每项自建一段预留与 64 KiB 分配，先经 D3DKMTUpdateGpuVirtualAddress
// 建立映射，再提交 CS 经预留地址读写，最后经 D3DKMTLock2 读回分配核对。
// 限制：一次调用里的目的地址必须属于同一段预留，COPY 的源地址另属一段预留；页表更新在上下文把监视栅栏信号到 FenceValue
// 之后执行，完成时栅栏推进到 FenceValue + 1，因此每项都等这一格再提交读回或下一次更新 [网页:
// https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb]。
#define KS_UPVA_BLOCK       0x10000ull   // 1 个平铺块 = 64 KiB
#define KS_UPVA_BUF_BYTES   0x20000u     // 每个缓冲两个 64 KiB 块：updva_map 用第 2 块，其余项用第 1 块
#define KS_UPVA_RESERVE     0x100000ull  // 每项预留 1 MiB
#define KS_UPVA_ROWS        8u           // updva_rows 的段数
#define KS_UPVA_ROW_BYTES   0x2000u      // 每段 8 KiB
#define KS_UPVA_ROW_STRIDE  0x100000ull  // updva_rows 的行距
#define KS_UPVA_REPEAT_SPAN 0x80000ull   // updva_repeat 的重复映射范围
#define KS_UPVA_LONG_OUTER  8u           // updva_fence 长 CS 的外圈数（约 0.24 s，足以落在更新调用之前）
#define KS_UPVA_LONG_INNER  4096u        // updva_fence 长 CS 的内圈数

typedef struct KSUPVA {
  SMOKE  *S;
  UINT64  Cur;                             // 监视栅栏的当前值
} KSUPVA;

typedef struct KSUPVAINIT {
  UINT64   Offset;
  uint64_t Value;
} KSUPVAINIT;

// 一项的结果行。格式固定为 `TEST updva_<名字> PASS|FAIL nt=0x<值>`，其后写对象、字段与取值；失败计入 g_fail。
static void
UpdTest (const char *Name, int Ok, NTSTATUS Nt, const char *Fmt, ...)
{
  char    Detail[KS_LINE - 128];
  va_list Ap;

  va_start(Ap, Fmt);
  vsnprintf(Detail, sizeof(Detail), Fmt, Ap);
  va_end(Ap);
  if (!Ok) {
    g_fail++;
  }
  Say("TEST updva_%s %s nt=0x%08lX%s%s", Name, Ok ? "PASS" : "FAIL", (unsigned long)(ULONG)Nt,
      Detail[0] != '\0' ? " " : "", Detail);
}

// 开场失败时六项都没有执行。仍按每项一行输出，写明未能执行的阶段与该阶段的对象、字段与取值。
static void
UpdAllFail (NTSTATUS Nt, const char *Why, const char *Fmt, ...)
{
  static const char *const Names[] = { "map", "rows", "repeat", "unmap", "copy", "fence" };
  char    Detail[KS_LINE - 128];
  va_list Ap;
  unsigned I;

  va_start(Ap, Fmt);
  vsnprintf(Detail, sizeof(Detail), Fmt, Ap);
  va_end(Ap);
  for (I = 0; I < (unsigned)(sizeof(Names) / sizeof(Names[0])); I++) {
    UpdTest(Names[I], 0, Nt, "stage=setup reason=%s%s%s", Why, Detail[0] != '\0' ? " " : "", Detail);
  }
}

// 预留一段 GPU 地址（系统选址）。使用 hAdapter 入口；hPagingQueue 等字段在 SDK 结构里已标为过时，不做退路。
static NTSTATUS
UpdReserve (SMOKE *S, UINT64 Size, UINT64 *Base, const char **Via)
{
  D3DDDI_RESERVEGPUVIRTUALADDRESS R;
  NTSTATUS                        Nt;

  memset(&R, 0, sizeof(R));
  R.hAdapter = S->hAdapter;
  R.Size = Size;
  R.ReservationType = D3DDDIGPUVIRTUALADDRESS_RESERVE_NO_ACCESS;
  Nt = D3DKMTReserveGpuVirtualAddress(&R);
  *Via = "hadapter";
  *Base = R.VirtualAddress;
  if (Nt == 0 && (R.VirtualAddress == 0 || Size > 0x100000000ull - R.VirtualAddress)) {
    Nt = (NTSTATUS)0xC0000001L;
    *Base = 0;
  }
  Info(KS_N_UPVA, "step=reserve size=0x%llX base=0x%llX type=no_access via=%s nt=%s", (unsigned long long)Size,
       (unsigned long long)*Base, *Via, Ktx(Nt));
  return Nt;
}

// 释放一段预留。失败仅记 INFO：地址范围在本次进程剩余时间里保持预留，不影响本项已经得出的结论。
static void
UpdFree (SMOKE *S, UINT64 Base, UINT64 Size)
{
  D3DKMT_FREEGPUVIRTUALADDRESS F;
  NTSTATUS                        Nt;

  if (Base == 0) {
    return;
  }
  memset(&F, 0, sizeof(F));
  F.hAdapter = S->hAdapter;
  F.BaseAddress = Base;
  F.Size = Size;
  Nt = D3DKMTFreeGpuVirtualAddress(&F);
  Info(KS_N_UPVA, "step=free_va base=0x%llX size=0x%llX nt=%s%s", (unsigned long long)Base, (unsigned long long)Size, Ktx(Nt),
       Nt != 0 ? " reason=the range stays reserved for the rest of this run" : "");
}

// 页表更新一次。调用方已经把上下文信号到 FenceValue；这里只提交操作，等待另做（updva_fence 要在读 CS 之前看到 N+1）。
static NTSTATUS
UpdCall (SMOKE *S, D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION *Ops, UINT Num, UINT64 FenceValue)
{
  D3DKMT_UPDATEGPUVIRTUALADDRESS Up;

  memset(&Up, 0, sizeof(Up));
  Up.hDevice = S->hDevice;
  Up.hContext = S->C[0].hContext;
  Up.hFenceObject = S->C[0].hFence;
  Up.NumOperations = Num;
  Up.Operations = Ops;
  Up.FenceValue = FenceValue;
  return D3DKMTUpdateGpuVirtualAddress(&Up);
}

// 等监视栅栏到 Value。返回 1 = 等到；0 = 注册被拒或超时（原因写 INFO，判定由调用方写 TEST 行）。
static int
UpdWait (SMOKE *S, UINT64 Value, DWORD *Ms)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE                                    Ev;
  NTSTATUS                                  Nt;
  DWORD                                     Wr;
  ULONGLONG                                 T0;

  *Ms = 0;
  Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info(KS_N_UPVA, "step=wait_fence value=%llu note=CreateEvent failed gle=%lu", (unsigned long long)Value, GetLastError());
    return 0;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = S->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &S->C[0].hFence;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    Info(KS_N_UPVA, "step=wait_fence value=%llu nt=%s note=WaitForSynchronizationObjectFromCpu refused",
         (unsigned long long)Value, Ktx(Nt));
    CloseHandle(Ev);
    return 0;
  }
  Wr = WaitForSingleObject(Ev, g_timeoutMs);
  *Ms = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    CloseHandle(Ev);
    return 1;
  }
  Info(KS_N_UPVA, "step=wait_fence value=%llu fence_now=%llu ms=%lu note=not reached within %lu ms",
       (unsigned long long)Value, (unsigned long long)ReadFenceCpu(S->C[0].FenceCpu), (unsigned long)*Ms,
       (unsigned long)g_timeoutMs);
  return 0;
}

// CPU 侧信号监视栅栏（页表更新的前置值由 CPU 推进；updva_fence 另用 GPU 侧信号）。
static NTSTATUS
UpdSignalCpu (SMOKE *S, UINT64 Value)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU Sg;

  memset(&Sg, 0, sizeof(Sg));
  Sg.hDevice = S->hDevice;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S->C[0].hFence;
  Sg.FenceValueArray = &Value;
  return D3DKMTSignalSynchronizationObjectFromCpu(&Sg);
}

// 硬件队列链上本模式最后交出的进度值：进度值在一个队列上只许递增，updva_fence 的长 CS 还没跑完就交下一条，
// 不能按进度栅栏的当前值推算，所以自己计数（UpdateVaRun 建好队列后按进度栅栏的初值置起点）
static UINT64 g_updHwqSeq;

// 一次 CS 提交，随后发 GPU 侧信号 Target。信号排在这条提交之后，栅栏到达 Target 表示 CS 已执行完。
// 软件链：SubmitCommand + SignalSynchronizationObjectFromGpu。硬件队列链：带硬件队列的上下文走这两个调用被 dxgkrnl
// 拒 0xC000000D，改为 SubmitCommandToHwQueue（进度值本模式自己递增）+ SubmitSignalSyncObjectsToHwQueue（在同一队列
// 上给监视栅栏发 Target，排在这条提交之后），等待与页表更新的前置值仍用同一个监视栅栏，两条链其余步骤相同。
static NTSTATUS
UpdSubmit (SMOKE *S, UINT64 CsVa, UINT32 Len, UINT64 Target)
{
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                              Sp;
  NTSTATUS                                  Nt;

  SubPrivFill(&Sp, CsVa, Len);
  if (S->HwqPath == KS_PATH_HWQUEUE) {
    D3DKMT_SUBMITCOMMANDTOHWQUEUE           Sq;
    D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE Ss;
    D3DKMT_HANDLE                           Q = S->C[0].hHwQueue;

    memset(&Sq, 0, sizeof(Sq));
    Sq.hHwQueue = Q;
    Sq.HwQueueProgressFenceId = ++g_updHwqSeq;
    Sq.CommandBuffer = CsVa;
    Sq.CommandLength = Len;
    Sq.pPrivateDriverData = &Sp;
    Sq.PrivateDriverDataSize = (UINT)sizeof(Sp);
    Nt = D3DKMTSubmitCommandToHwQueue(&Sq);
    if (Nt != 0) {
      return Nt;
    }
    memset(&Ss, 0, sizeof(Ss));
    Ss.BroadcastHwQueueCount = 1;
    Ss.BroadcastHwQueueArray = &Q;
    Ss.ObjectCount = 1;
    Ss.ObjectHandleArray = &S->C[0].hFence;
    Ss.FenceValueArray = &Target;
    return D3DKMTSubmitSignalSyncObjectsToHwQueue(&Ss);
  }
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = CsVa;
  Sc.CommandLength = Len;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = S->C[0].hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Sc);
  if (Nt != 0) {
    return Nt;
  }
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = S->C[0].hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &S->C[0].hFence;
  Sg.MonitoredFenceValueArray = &Target;
  return D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
}

// 信号栅栏到 Cur+1、提交一次页表更新、等到 Cur+2。目标值取 Cur+1 是因为完成时栅栏推进到 FenceValue+1。
// *Why 非空表示失败阶段；返回值为该阶段调用的 NTSTATUS（等待失败时为 0）。
static NTSTATUS
UpdApply (KSUPVA *U, D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION *Ops, UINT Num, const char **Why, DWORD *Ms)
{
  NTSTATUS Nt;
  UINT64   Target, Done;

  *Why = NULL;
  *Ms = 0;
  Target = U->Cur + 1u;
  Done = Target + 1u;
  Nt = UpdSignalCpu(U->S, Target);
  if (Nt != 0) {
    *Why = "signal_from_cpu";
    return Nt;
  }
  U->Cur = Target;                                   // 信号已发出：即使后续步骤失败，下一项也从更大的值开始
  Nt = UpdCall(U->S, Ops, Num, Target);
  if (Nt != 0) {
    *Why = "update_gpu_va";
    return Nt;
  }
  U->Cur = Done;                                     // 分页上下文在完成后把栅栏推进到 Done
  if (!UpdWait(U->S, Done, Ms)) {
    *Why = "wait_fence_n_plus_1";
    return 0;
  }
  Info(KS_N_UPVA, "step=vm_update ops=%u fence_value=%llu done_fence=%llu wait_ms=%lu nt=0x00000000", Num, Target, Done, *Ms);
  return 0;
}

// 提交一条 CS 并等它完成（GPU 侧信号），Cur 推进到该信号值。
static NTSTATUS
UpdSubmitWait (KSUPVA *U, UINT64 CsVa, UINT32 Len, const char **Why, DWORD *Ms)
{
  NTSTATUS Nt;
  UINT64   Target;

  *Why = NULL;
  *Ms = 0;
  Target = U->Cur + 1u;
  Nt = UpdSubmit(U->S, CsVa, Len, Target);
  if (Nt != 0) {
    *Why = "submit_or_signal";
    return Nt;
  }
  U->Cur = Target;
  if (!UpdWait(U->S, Target, Ms)) {
    *Why = "wait_render_fence";
    return 0;
  }
  return 0;
}

// 写 CS 页（LockRw 整页清 0 后写 N 个 u64，读回核对）。失败已由 LockRw 记 FAIL。
static NTSTATUS
UpdWriteCs (SMOKE *S, uint64_t *Cs, unsigned N)
{
  void *Cpu = NULL;

  return LockRw(S, 0, 1, Cs, N, NULL, &Cpu) ? 0 : (NTSTATUS)0xC0000001L;
}

// 把一个分配的指定位置清零并写若干字，供 CPU 侧准备核对用的初值。Size 是分配大小。
static NTSTATUS
UpdBufInit (SMOKE *S, D3DKMT_HANDLE h, UINT32 Size, const KSUPVAINIT *Init, unsigned N)
{
  D3DKMT_LOCK2       L;
  D3DKMT_UNLOCK2     U;
  NTSTATUS           Nt = 0;
  NTSTATUS           Un;
  unsigned           I;

  memset(&L, 0, sizeof(L));
  L.hDevice = S->hDevice;
  L.hAllocation = h;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  __try {
    memset(L.pData, 0, Size);
    for (I = 0; I < N; I++) {
      if (Init[I].Offset + 8ull > (UINT64)Size) {
        Nt = (NTSTATUS)0xC000000DL;
        break;
      }
      *(uint64_t *)((uint8_t *)L.pData + Init[I].Offset) = Init[I].Value;
    }
    MemoryBarrier();
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Nt = (NTSTATUS)GetExceptionCode();
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = S->hDevice;
  U.hAllocation = h;
  Un = D3DKMTUnlock2(&U);
  return (Nt != 0) ? Nt : Un;
}

// 经 Lock2 读回分配的一段。Offset 与 N 由调用方按分配大小给出。
static NTSTATUS
UpdBufRead (SMOKE *S, D3DKMT_HANDLE h, UINT32 Size, UINT64 Offset, uint64_t *Words, unsigned N)
{
  D3DKMT_LOCK2       L;
  D3DKMT_UNLOCK2     U;
  NTSTATUS           Nt = 0;
  NTSTATUS           Un;

  if (Offset + (UINT64)N * 8ull > (UINT64)Size) {
    return (NTSTATUS)0xC000000DL;
  }
  memset(&L, 0, sizeof(L));
  L.hDevice = S->hDevice;
  L.hAllocation = h;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  __try {
    memcpy(Words, (uint8_t *)L.pData + Offset, (SIZE_T)N * 8u);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Nt = (NTSTATUS)GetExceptionCode();
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = S->hDevice;
  U.hAllocation = h;
  Un = D3DKMTUnlock2(&U);
  return (Nt != 0) ? Nt : Un;
}

// updva_map：预留 1 MiB，把分配的第 2 个 64 KiB 映到预留的第 3 个 64 KiB，CS 经预留地址写，Lock2 读分配核对。
// 回答：回调路径是否通、页表是否写在目标位置。第 0 个 64 KiB 的哨兵值不变，说明写没有落到别的块。
static void
UpdItemMap (KSUPVA *U)
{
  SMOKE                                      *S = U->S;
  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION    Op;
  KSUPVAINIT                                  Init[2];
  uint64_t                                    Base = 0, Read[3] = { 0, 0, 0 }, Cs[KS_CS_WORDS];
  UINT64                                      Addr;
  DWORD                                       Ms = 0, WaitMs = 0;
  NTSTATUS                                    Nt;
  const char                                 *Via = NULL, *Why = NULL;
  int                                         Ok;

  Nt = UpdReserve(S, KS_UPVA_RESERVE, &Base, &Via);
  if (Nt != 0) {
    UpdTest("map", 0, Nt, "stage=reserve size=0x%llX via=%s", (unsigned long long)KS_UPVA_RESERVE, Via != NULL ? Via : "none");
    return;
  }
  Init[0].Offset = 0;
  Init[0].Value = 0x1000ull;
  Init[1].Offset = KS_UPVA_BLOCK;
  Init[1].Value = 0x2000ull;
  Nt = UpdBufInit(S, S->A[1].h, KS_UPVA_BUF_BYTES, Init, 2);
  if (Nt != 0) {
    UpdTest("map", 0, Nt, "stage=init_buf reserve=0x%llX", (unsigned long long)Base);
    goto Out;
  }
  Addr = Base + 2ull * KS_UPVA_BLOCK;
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = Addr;
  Op.Map.SizeInBytes = KS_UPVA_BLOCK;
  Op.Map.hAllocation = S->A[1].h;
  Op.Map.AllocationOffsetInBytes = KS_UPVA_BLOCK;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  Nt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("map", 0, Nt, "stage=update reason=%s reserve=0x%llX va=0x%llX alloc_off=0x10000 wait_ms=%lu",
            Why != NULL ? Why : "none", (unsigned long long)Base, (unsigned long long)Addr, (unsigned long)Ms);
    goto Out;
  }
  CsBuild(Cs, Addr);
  Nt = UpdWriteCs(S, Cs, KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("map", 0, Nt, "stage=write_cs va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_CS_WORDS * 8u, &Why, &WaitMs);
  if (Nt != 0 || Why != NULL) {
    UpdTest("map", 0, Nt, "stage=cs reason=%s va=0x%llX fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long long)U->Cur, (unsigned long)WaitMs);
    goto Out;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, 0, Read, 1);
  if (Nt == 0) {
    Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, KS_UPVA_BLOCK, &Read[1], 2);
  }
  if (Nt != 0) {
    UpdTest("map", 0, Nt, "stage=read_buf va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Ok = (Read[0] == 0x1000ull && Read[1] == 0x2001ull && Read[2] == 0);
  UpdTest("map", Ok, 0, "reserve=0x%llX va=0x%llX alloc_off=0x10000 sentinel=0x%llX read=0x%llX status=0x%llX expect=0x2001 "
          "fence=%llu", (unsigned long long)Base, (unsigned long long)Addr, (unsigned long long)Read[0],
          (unsigned long long)Read[1], (unsigned long long)Read[2], (unsigned long long)U->Cur);
Out:
  UpdFree(S, Base, KS_UPVA_RESERVE);
}

// updva_rows：同一 64 KiB 分成 8 段、每段 8 KiB，映到行距 1 MiB 的地址。CS 对每段的首字加一，Lock2 读回八个值。
// 回答：平铺块能否按行拆成不连续的地址段，各段是否落在各自的分配偏移。
static void
UpdItemRows (KSUPVA *U)
{
  SMOKE                                      *S = U->S;
  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION    Op[KS_UPVA_ROWS];
  KSUPVAINIT                                  Init[KS_UPVA_ROWS];
  uint64_t                                    Base = 0, Cs[KS_UPVA_ROWS * KS_CS_WORDS];
  uint64_t                                    Read[2] = { 0, 0 };
  UINT64                                      Addr, Size = (UINT64)KS_UPVA_ROWS * KS_UPVA_ROW_STRIDE;
  DWORD                                       Ms = 0;
  NTSTATUS                                    Nt;
  const char                                 *Via = NULL, *Why = NULL;
  unsigned                                    I, Bad = 0;

  Nt = UpdReserve(S, Size, &Base, &Via);
  if (Nt != 0) {
    UpdTest("rows", 0, Nt, "stage=reserve size=0x%llX rows=%u via=%s", (unsigned long long)Size, KS_UPVA_ROWS,
            Via != NULL ? Via : "none");
    return;
  }
  for (I = 0; I < KS_UPVA_ROWS; I++) {
    Init[I].Offset = (UINT64)I * KS_UPVA_ROW_BYTES;
    Init[I].Value = 0x8000ull + I;
  }
  Nt = UpdBufInit(S, S->A[1].h, KS_UPVA_BUF_BYTES, Init, KS_UPVA_ROWS);
  if (Nt != 0) {
    UpdTest("rows", 0, Nt, "stage=init_buf reserve=0x%llX", (unsigned long long)Base);
    goto Out;
  }
  memset(Op, 0, sizeof(Op));
  for (I = 0; I < KS_UPVA_ROWS; I++) {
    Op[I].OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
    Op[I].Map.BaseAddress = Base + (UINT64)I * KS_UPVA_ROW_STRIDE;
    Op[I].Map.SizeInBytes = KS_UPVA_ROW_BYTES;
    Op[I].Map.hAllocation = S->A[1].h;
    Op[I].Map.AllocationOffsetInBytes = (UINT64)I * KS_UPVA_ROW_BYTES;
    Op[I].Map.AllocationSizeInBytes = KS_UPVA_ROW_BYTES;
  }
  Nt = UpdApply(U, Op, KS_UPVA_ROWS, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("rows", 0, Nt, "stage=update reason=%s reserve=0x%llX rows=%u stride=0x%llX wait_ms=%lu",
            Why != NULL ? Why : "none", (unsigned long long)Base, KS_UPVA_ROWS, (unsigned long long)KS_UPVA_ROW_STRIDE,
            (unsigned long)Ms);
    goto Out;
  }
  memset(Cs, 0, sizeof(Cs));
  for (I = 0; I < KS_UPVA_ROWS; I++) {
    Addr = Base + (UINT64)I * KS_UPVA_ROW_STRIDE;
    Cs[I * KS_CS_WORDS + 0] = CsMove48(KS_REG_ADDR, Addr);
    Cs[I * KS_CS_WORDS + 1] = CsMove48(KS_REG_VAL, 1ull);
    Cs[I * KS_CS_WORDS + 2] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
  }
  Nt = UpdWriteCs(S, Cs, KS_UPVA_ROWS * KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("rows", 0, Nt, "stage=write_cs rows=%u", KS_UPVA_ROWS);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_UPVA_ROWS * KS_CS_WORDS * 8u, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("rows", 0, Nt, "stage=cs reason=%s fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)U->Cur, (unsigned long)Ms);
    goto Out;
  }
  for (I = 0; I < KS_UPVA_ROWS; I++) {
    Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, (UINT64)I * KS_UPVA_ROW_BYTES, Read, 2);
    if (Nt != 0) {
      break;
    }
    if (Read[0] != 0x8001ull + I || Read[1] != 0) {
      Bad++;
    }
  }
  if (Nt != 0) {
    UpdTest("rows", 0, Nt, "stage=read_buf row=%u", I);
    goto Out;
  }
  UpdTest("rows", Bad == 0, 0, "reserve=0x%llX rows=%u row_bytes=0x%X stride=0x%llX mismatched=%u expect_first=0x8001 fence=%llu",
          (unsigned long long)Base, KS_UPVA_ROWS, KS_UPVA_ROW_BYTES, (unsigned long long)KS_UPVA_ROW_STRIDE, Bad,
          (unsigned long long)U->Cur);
Out:
  UpdFree(S, Base, Size);
}

// updva_repeat：AllocationSizeInBytes 为 64 KiB、SizeInBytes 为 512 KiB，CS 对第 5 个 64 KiB 加一，Lock2 读分配首字。
// 回答：同一个 64 KiB 分配能否在更大的地址范围内重复映射。
static void
UpdItemRepeat (KSUPVA *U)
{
  SMOKE                                      *S = U->S;
  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION    Op;
  KSUPVAINIT                                  Init;
  uint64_t                                    Base = 0, Read[2] = { 0, 0 }, Cs[KS_CS_WORDS];
  UINT64                                      Addr;
  DWORD                                       Ms = 0, WaitMs = 0;
  NTSTATUS                                    Nt;
  const char                                 *Via = NULL, *Why = NULL;
  int                                         Ok;

  Nt = UpdReserve(S, KS_UPVA_RESERVE, &Base, &Via);
  if (Nt != 0) {
    UpdTest("repeat", 0, Nt, "stage=reserve size=0x%llX via=%s", (unsigned long long)KS_UPVA_RESERVE, Via != NULL ? Via : "none");
    return;
  }
  Init.Offset = 0;
  Init.Value = 0x77ull;
  Nt = UpdBufInit(S, S->A[1].h, KS_UPVA_BUF_BYTES, &Init, 1);
  if (Nt != 0) {
    UpdTest("repeat", 0, Nt, "stage=init_buf reserve=0x%llX", (unsigned long long)Base);
    goto Out;
  }
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = Base;
  Op.Map.SizeInBytes = KS_UPVA_REPEAT_SPAN;
  Op.Map.hAllocation = S->A[1].h;
  Op.Map.AllocationOffsetInBytes = 0;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  Addr = Base + 4ull * KS_UPVA_BLOCK;
  Nt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("repeat", 0, Nt, "stage=update reason=%s reserve=0x%llX span=0x%llX alloc=0x%X wait_ms=%lu",
            Why != NULL ? Why : "none", (unsigned long long)Base, (unsigned long long)KS_UPVA_REPEAT_SPAN,
            (unsigned)KS_UPVA_BLOCK, (unsigned long)Ms);
    goto Out;
  }
  CsBuild(Cs, Addr);
  Nt = UpdWriteCs(S, Cs, KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("repeat", 0, Nt, "stage=write_cs va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_CS_WORDS * 8u, &Why, &WaitMs);
  if (Nt != 0 || Why != NULL) {
    UpdTest("repeat", 0, Nt, "stage=cs reason=%s va=0x%llX fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long long)U->Cur, (unsigned long)WaitMs);
    goto Out;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, 0, Read, 2);
  if (Nt != 0) {
    UpdTest("repeat", 0, Nt, "stage=read_buf va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Ok = (Read[0] == 0x78ull && Read[1] == 0);
  UpdTest("repeat", Ok, 0, "reserve=0x%llX span=0x%llX alloc=0x%X read=0x%llX status=0x%llX expect=0x78 fence=%llu",
          (unsigned long long)Base, (unsigned long long)KS_UPVA_REPEAT_SPAN, (unsigned)KS_UPVA_BLOCK,
          (unsigned long long)Read[0], (unsigned long long)Read[1], (unsigned long long)U->Cur);
Out:
  UpdFree(S, Base, KS_UPVA_RESERVE);
}

// updva_unmap：先 UNMAP（NoAccess）该块，再 MAP 到分配的另一个 64 KiB。两次写经同一预留地址，Lock2 读两个偏移。
// 回答：解除映射与重新映射是否都被接受；重映射后的写落在新的分配偏移，旧偏移保持第一次写的值。
static void
UpdItemUnmap (KSUPVA *U)
{
  SMOKE                                      *S = U->S;
  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION    Op;
  KSUPVAINIT                                  Init[2];
  uint64_t                                    Base = 0, Read[2] = { 0, 0 }, Cs[KS_CS_WORDS];
  UINT64                                      Addr;
  DWORD                                       Ms = 0, WaitMs = 0;
  NTSTATUS                                    Nt, UnmapNt;
  const char                                 *Via = NULL, *Why = NULL;
  int                                         Ok = 1;

  Nt = UpdReserve(S, KS_UPVA_RESERVE, &Base, &Via);
  if (Nt != 0) {
    UpdTest("unmap", 0, Nt, "stage=reserve size=0x%llX via=%s", (unsigned long long)KS_UPVA_RESERVE, Via != NULL ? Via : "none");
    return;
  }
  Init[0].Offset = 0;
  Init[0].Value = 0;
  Init[1].Offset = KS_UPVA_BLOCK;
  Init[1].Value = 0;
  Nt = UpdBufInit(S, S->A[1].h, KS_UPVA_BUF_BYTES, Init, 2);
  if (Nt != 0) {
    UpdTest("unmap", 0, Nt, "stage=init_buf reserve=0x%llX", (unsigned long long)Base);
    goto Out;
  }
  Addr = Base + 2ull * KS_UPVA_BLOCK;
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = Addr;
  Op.Map.SizeInBytes = KS_UPVA_BLOCK;
  Op.Map.hAllocation = S->A[1].h;
  Op.Map.AllocationOffsetInBytes = KS_UPVA_BLOCK;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  Nt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("unmap", 0, Nt, "stage=map1 reason=%s reserve=0x%llX va=0x%llX wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Base, (unsigned long long)Addr, (unsigned long)Ms);
    goto Out;
  }
  CsBuild(Cs, Addr);
  Nt = UpdWriteCs(S, Cs, KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("unmap", 0, Nt, "stage=write_cs1 va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_CS_WORDS * 8u, &Why, &WaitMs);
  if (Nt != 0 || Why != NULL) {
    UpdTest("unmap", 0, Nt, "stage=cs1 reason=%s va=0x%llX fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long long)U->Cur, (unsigned long)WaitMs);
    goto Out;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, KS_UPVA_BLOCK, Read, 1);
  if (Nt != 0 || Read[0] != 1) {
    UpdTest("unmap", 0, Nt, "stage=read_old va=0x%llX read=0x%llX expect=0x1", (unsigned long long)Addr,
            (unsigned long long)Read[0]);
    goto Out;
  }
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_UNMAP;
  Op.Unmap.BaseAddress = Addr;
  Op.Unmap.SizeInBytes = KS_UPVA_BLOCK;
  Op.Unmap.Protection.NoAccess = 1;
  UnmapNt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (UnmapNt != 0 || Why != NULL) {
    UpdTest("unmap", 0, UnmapNt, "stage=unmap reason=%s va=0x%llX wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long)Ms);
    goto Out;
  }
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = Addr;
  Op.Map.SizeInBytes = KS_UPVA_BLOCK;
  Op.Map.hAllocation = S->A[1].h;
  Op.Map.AllocationOffsetInBytes = 0;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  Nt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("unmap", 0, Nt, "stage=map2 reason=%s va=0x%llX wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long)Ms);
    goto Out;
  }
  CsBuild(Cs, Addr);
  Nt = UpdWriteCs(S, Cs, KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("unmap", 0, Nt, "stage=write_cs2 va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_CS_WORDS * 8u, &Why, &WaitMs);
  if (Nt != 0 || Why != NULL) {
    UpdTest("unmap", 0, Nt, "stage=cs2 reason=%s va=0x%llX fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long long)U->Cur, (unsigned long)WaitMs);
    goto Out;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, 0, Read, 2);
  if (Nt != 0) {
    UpdTest("unmap", 0, Nt, "stage=read_new va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  if (Read[0] != 1) {
    Ok = 0;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, KS_UPVA_BLOCK, &Read[1], 1);
  if (Nt != 0) {
    UpdTest("unmap", 0, Nt, "stage=read_old2 va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  if (Read[1] != 1) {
    Ok = 0;
  }
  UpdTest("unmap", Ok, 0, "reserve=0x%llX va=0x%llX unmap_nt=0x%08lX remap_read=0x%llX old_read=0x%llX expect=0x1 fence=%llu",
          (unsigned long long)Base, (unsigned long long)Addr, (unsigned long)UnmapNt, (unsigned long long)Read[0],
          (unsigned long long)Read[1], (unsigned long long)U->Cur);
Out:
  UpdFree(S, Base, KS_UPVA_RESERVE);
}

// updva_copy：一段预留里的映射用 COPY 拷到另一段预留，CS 经目的地址加一，Lock2 读两个分配。
// 回答：CopyTileMappings 能否用系统的拷贝；拷贝得到的映射是否与源映射指向同一物理页（两个分配都随之改变）。
static void
UpdItemCopy (KSUPVA *U)
{
  SMOKE                                      *S = U->S;
  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION    Op;
  KSUPVAINIT                                  Init;
  uint64_t                                    Src = 0, Dst = 0, Read[2] = { 0, 0 }, Cs[KS_CS_WORDS];
  UINT64                                      SrcAddr, DstAddr;
  DWORD                                       Ms = 0, WaitMs = 0;
  NTSTATUS                                    Nt, CopyNt = 0;
  const char                                 *ViaSrc = NULL, *ViaDst = NULL, *Why = NULL;
  int                                         Ok;

  Nt = UpdReserve(S, KS_UPVA_RESERVE, &Src, &ViaSrc);
  if (Nt != 0) {
    UpdTest("copy", 0, Nt, "stage=reserve_src size=0x%llX via=%s", (unsigned long long)KS_UPVA_RESERVE,
            ViaSrc != NULL ? ViaSrc : "none");
    return;
  }
  Nt = UpdReserve(S, KS_UPVA_RESERVE, &Dst, &ViaDst);
  if (Nt != 0) {
    UpdTest("copy", 0, Nt, "stage=reserve_dst size=0x%llX src=0x%llX via=%s", (unsigned long long)KS_UPVA_RESERVE,
            (unsigned long long)Src, ViaDst != NULL ? ViaDst : "none");
    UpdFree(S, Src, KS_UPVA_RESERVE);
    return;
  }
  SrcAddr = Src + 2ull * KS_UPVA_BLOCK;
  DstAddr = Dst + 2ull * KS_UPVA_BLOCK;
  Init.Offset = KS_UPVA_BLOCK;
  Init.Value = 0x1234ull;
  Nt = UpdBufInit(S, S->A[1].h, KS_UPVA_BUF_BYTES, &Init, 1);
  if (Nt == 0) {
    Init.Offset = KS_UPVA_BLOCK;
    Init.Value = 0;
    Nt = UpdBufInit(S, S->A[2].h, KS_UPVA_BUF_BYTES, &Init, 1);
  }
  if (Nt != 0) {
    UpdTest("copy", 0, Nt, "stage=init_buf src=0x%llX dst=0x%llX", (unsigned long long)SrcAddr, (unsigned long long)DstAddr);
    goto Out;
  }
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = SrcAddr;
  Op.Map.SizeInBytes = KS_UPVA_BLOCK;
  Op.Map.hAllocation = S->A[1].h;
  Op.Map.AllocationOffsetInBytes = KS_UPVA_BLOCK;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  Nt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("copy", 0, Nt, "stage=map_src reason=%s src=0x%llX wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)SrcAddr, (unsigned long)Ms);
    goto Out;
  }
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_COPY;
  Op.Copy.SourceAddress = SrcAddr;
  Op.Copy.SizeInBytes = KS_UPVA_BLOCK;
  Op.Copy.DestAddress = DstAddr;
  CopyNt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (CopyNt != 0 || Why != NULL) {
    UpdTest("copy", 0, CopyNt, "stage=copy reason=%s src=0x%llX dst=0x%llX wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)SrcAddr, (unsigned long long)DstAddr, (unsigned long)Ms);
    goto Out;
  }
  CsBuild(Cs, DstAddr);
  Nt = UpdWriteCs(S, Cs, KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("copy", 0, Nt, "stage=write_cs dst=0x%llX", (unsigned long long)DstAddr);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_CS_WORDS * 8u, &Why, &WaitMs);
  if (Nt != 0 || Why != NULL) {
    UpdTest("copy", 0, Nt, "stage=cs reason=%s dst=0x%llX fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)DstAddr, (unsigned long long)U->Cur, (unsigned long)WaitMs);
    goto Out;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, KS_UPVA_BLOCK, &Read[0], 1);
  if (Nt == 0) {
    Nt = UpdBufRead(S, S->A[2].h, KS_UPVA_BUF_BYTES, KS_UPVA_BLOCK, &Read[1], 1);
  }
  if (Nt != 0) {
    UpdTest("copy", 0, Nt, "stage=read_buf src=0x%llX dst=0x%llX", (unsigned long long)SrcAddr, (unsigned long long)DstAddr);
    goto Out;
  }
  Ok = (Read[0] == 0x1235ull && Read[1] == 0);
  UpdTest("copy", Ok, 0, "src_reserve=0x%llX dst_reserve=0x%llX src_va=0x%llX dst_va=0x%llX read_src=0x%llX read_dst_own=0x%llX "
          "expect_src=0x1235 expect_dst_own=0 copy_nt=0x%08lX fence=%llu", (unsigned long long)Src, (unsigned long long)Dst,
          (unsigned long long)SrcAddr, (unsigned long long)DstAddr, (unsigned long long)Read[0],
          (unsigned long long)Read[1], (unsigned long)CopyNt, (unsigned long long)U->Cur);
Out:
  UpdFree(S, Dst, KS_UPVA_RESERVE);
  UpdFree(S, Src, KS_UPVA_RESERVE);
}

// updva_fence：先映射到分配 A，提交较长的 CS 并向栅栏发 N；以 N 调页表更新把同一地址改映到分配 B；等到 N+1 后提交
// 一条读 CS。若次序正确，长 CS 的 10 次加一（起始 1 次、外圈 8 次、结束 1 次）落在 A，读 CS 的一次加一落在 B。
// 回答：页表更新是否在上下文信号到 N 之后、N+1 之前执行，读 CS 是否仅看到更新后的映射。
static void
UpdItemFence (KSUPVA *U)
{
  SMOKE                                      *S = U->S;
  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION    Op;
  KSUPVAINIT                                  Init[2];
  uint64_t                                    Base = 0;
  uint64_t                                    ReadA[5] = { 0, 0, 0, 0, 0 }, ReadB[5] = { 0, 0, 0, 0, 0 };
  uint64_t                                    Cs[KS_LP_WORDS], CsRead[KS_CS_WORDS];
  UINT64                                      Addr, Target, LongLen = (UINT64)KS_LP_WORDS * 8ull;
  DWORD                                       Ms = 0, WaitMs = 0;
  NTSTATUS                                    Nt, UpdateNt = 0;
  const char                                 *Via = NULL, *Why = NULL;
  int                                         Ok;

  Nt = UpdReserve(S, KS_UPVA_RESERVE, &Base, &Via);
  if (Nt != 0) {
    UpdTest("fence", 0, Nt, "stage=reserve size=0x%llX via=%s", (unsigned long long)KS_UPVA_RESERVE, Via != NULL ? Via : "none");
    return;
  }
  Init[0].Offset = 0;
  Init[0].Value = 0;
  Nt = UpdBufInit(S, S->A[1].h, KS_UPVA_BUF_BYTES, Init, 1);
  if (Nt == 0) {
    Nt = UpdBufInit(S, S->A[2].h, KS_UPVA_BUF_BYTES, Init, 1);
  }
  if (Nt != 0) {
    UpdTest("fence", 0, Nt, "stage=init_buf reserve=0x%llX", (unsigned long long)Base);
    goto Out;
  }
  Addr = Base + 2ull * KS_UPVA_BLOCK;
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = Addr;
  Op.Map.SizeInBytes = KS_UPVA_BLOCK;
  Op.Map.hAllocation = S->A[1].h;
  Op.Map.AllocationOffsetInBytes = 0;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  Nt = UpdApply(U, &Op, 1, &Why, &Ms);
  if (Nt != 0 || Why != NULL) {
    UpdTest("fence", 0, Nt, "stage=map_a reason=%s reserve=0x%llX va=0x%llX wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Base, (unsigned long long)Addr, (unsigned long)Ms);
    goto Out;
  }
  CsBuildLoop(Cs, Addr, KS_UPVA_LONG_OUTER, KS_UPVA_LONG_INNER);
  Nt = UpdWriteCs(S, Cs, KS_LP_WORDS);
  if (Nt != 0) {
    UpdTest("fence", 0, Nt, "stage=write_long_cs va=0x%llX outer=%u inner=%u", (unsigned long long)Addr, KS_UPVA_LONG_OUTER,
            KS_UPVA_LONG_INNER);
    goto Out;
  }
  Target = U->Cur + 1u;
  Nt = UpdSubmit(S, S->A[0].Va, (UINT32)LongLen, Target);
  if (Nt != 0) {
    UpdTest("fence", 0, Nt, "stage=submit_long_cs va=0x%llX fence=%llu", (unsigned long long)Addr, (unsigned long long)Target);
    goto Out;
  }
  U->Cur = Target;
  memset(&Op, 0, sizeof(Op));
  Op.OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
  Op.Map.BaseAddress = Addr;
  Op.Map.SizeInBytes = KS_UPVA_BLOCK;
  Op.Map.hAllocation = S->A[2].h;
  Op.Map.AllocationOffsetInBytes = 0;
  Op.Map.AllocationSizeInBytes = KS_UPVA_BLOCK;
  UpdateNt = UpdCall(S, &Op, 1, Target);
  if (UpdateNt != 0) {
    UpdTest("fence", 0, UpdateNt, "stage=update reason=update_gpu_va va=0x%llX fence_value=%llu", (unsigned long long)Addr,
            (unsigned long long)Target);
    goto Out;
  }
  U->Cur = Target + 1u;
  if (!UpdWait(S, Target + 1u, &Ms)) {
    UpdTest("fence", 0, 0, "stage=wait_n_plus_1 reason=wait_fence_n_plus_1 va=0x%llX fence_value=%llu fence_now=%llu wait_ms=%lu",
            (unsigned long long)Addr, (unsigned long long)Target, (unsigned long long)ReadFenceCpu(S->C[0].FenceCpu),
            (unsigned long)Ms);
    goto Out;
  }
  CsBuild(CsRead, Addr);
  Nt = UpdWriteCs(S, CsRead, KS_CS_WORDS);
  if (Nt != 0) {
    UpdTest("fence", 0, Nt, "stage=write_read_cs va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Nt = UpdSubmitWait(U, S->A[0].Va, KS_CS_WORDS * 8u, &Why, &WaitMs);
  if (Nt != 0 || Why != NULL) {
    UpdTest("fence", 0, Nt, "stage=read_cs reason=%s va=0x%llX fence=%llu wait_ms=%lu", Why != NULL ? Why : "none",
            (unsigned long long)Addr, (unsigned long long)U->Cur, (unsigned long)WaitMs);
    goto Out;
  }
  Nt = UpdBufRead(S, S->A[1].h, KS_UPVA_BUF_BYTES, 0, ReadA, 5);
  if (Nt == 0) {
    Nt = UpdBufRead(S, S->A[2].h, KS_UPVA_BUF_BYTES, 0, ReadB, 5);
  }
  if (Nt != 0) {
    UpdTest("fence", 0, Nt, "stage=read_buf va=0x%llX", (unsigned long long)Addr);
    goto Out;
  }
  Ok = (ReadA[0] == 1 && ReadA[2] == 1 && ReadA[4] == KS_UPVA_LONG_OUTER &&
        ReadB[0] == 1 && ReadB[2] == 0 && ReadB[4] == 0);
  UpdTest("fence", Ok, 0, "reserve=0x%llX va=0x%llX long{outer=%u inner=%u} old{start=0x%llX end=0x%llX outer=0x%llX} "
          "new{start=0x%llX end=0x%llX outer=0x%llX} expect_old{1,1,%u} expect_new{1,0,0} n_plus_1=0x%llX fence=%llu",
          (unsigned long long)Base, (unsigned long long)Addr, KS_UPVA_LONG_OUTER, KS_UPVA_LONG_INNER,
          (unsigned long long)ReadA[0], (unsigned long long)ReadA[2], (unsigned long long)ReadA[4],
          (unsigned long long)ReadB[0], (unsigned long long)ReadB[2], (unsigned long long)ReadB[4], KS_UPVA_LONG_OUTER,
          (unsigned long long)(Target + 1u), (unsigned long long)U->Cur);
Out:
  UpdFree(S, Base, KS_UPVA_RESERVE);
}

// 独立模式的主体：开设备与分页队列 → 一个 4 KiB 的 CS 页与两个 128 KiB 缓冲 → 映 CS 页、驻留 → 上下文、硬件队列
// （系统打开硬件调度时）与可被 GPU 信号到的监视栅栏 → 六项依次执行 → 拆除。返回 1 = 六项全部 PASS。
static int
UpdateVaRun (SMOKE *S)
{
  D3DKMT_OPENADAPTERFROMLUID       O;
  D3DKMT_CREATEDEVICE              Cd;
  D3DKMT_CREATEPAGINGQUEUE         Pq;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  D3DKMT_WDDM_2_7_CAPS             Caps;
  D3DDDI_MAPGPUVIRTUALADDRESS      M;
  D3DDDI_MAKERESIDENT              Mr;
  D3DKMT_HANDLE                    List[3];
  RKG_CTX_PRIV                     Cp;
  NTSTATUS                         Nt, QNt;
  UINT                             Aff = 1;
  UINT64                           MaxFence = 0;
  DWORD                            Ms = 0;
  KSUPVA                           U;
  unsigned                         I;
  int                              W, Bad = 0, Fail0, Ok = 0, Safe = 1;

  memset(&U, 0, sizeof(U));
  U.S = S;
  memset(&O, 0, sizeof(O));
  O.AdapterLuid = S->Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Nt != 0) {
    UpdAllFail(Nt, "open_adapter", "luid=%s", LuidStr(S->Luid));
    return 0;
  }
  S->hAdapter = O.hAdapter;
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = S->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0) {
    UpdAllFail(Nt, "create_device", "adapter=0x%X", (unsigned)S->hAdapter);
    goto Out;
  }
  S->hDevice = Cd.hDevice;
  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = S->hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0) {
    UpdAllFail(Nt, "create_paging_queue", "device=0x%X priority=%u physical_adapter=%u", (unsigned)S->hDevice,
               (unsigned)Pq.Priority, (unsigned)Pq.PhysicalAdapterIndex);
    goto Out;
  }
  S->hQueue = Pq.hPagingQueue;
  S->hQueueSync = Pq.hSyncObject;
  S->QueueFenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;

  // 系统是否打开了硬件调度决定上下文是否带 HwQueueSupported、是否要建硬件队列。
  // 提交与信号仍用 D3DKMTSubmitCommand 与 D3DKMTSignalSynchronizationObjectFromGpu，等待用监视栅栏。
  memset(&Caps, 0, sizeof(Caps));
  QNt = Qai(S->hAdapter, KMTQAITYPE_WDDM_2_7_CAPS, &Caps, sizeof(Caps));
  S->HwqCapsOk = (QNt == 0) ? 1 : 0;
  if (S->HwqCapsOk) {
    S->HwqCapsRaw = (unsigned long)Caps.Value;
  }
  S->HwqPath = ChainPath(S->HwqCapsOk, S->HwqCapsRaw);
  Info(KS_N_UPVA, "step=chain_path path=%s caps_ok=%d HwSchSupported=%u HwSchEnabled=%u nt=%s", ChainPathName(S->HwqPath),
       S->HwqCapsOk, (unsigned)Caps.HwSchSupported, (unsigned)Caps.HwSchEnabled, Ktx(QNt));

  // 分配：CS 页 4 KiB（可缓存、可执行），两个缓冲各 128 KiB（F_UNCACHED、不可执行）。缓冲不映到缺省 VA，
  // 仅经预留地址访问，Lock2 直接锁分配。
  for (I = 0; I < 3; I++) {
    D3DKMT_CREATEALLOCATION Ca;
    D3DDDI_ALLOCATIONINFO2  Ai;
    uint32_t                 Sz = (I == 0) ? KS_PAGE : KS_UPVA_BUF_BYTES;

    AllocPrivFill(&S->A[I].Priv, S->A[I].PrivFlags, I, Sz);
    memset(&Ai, 0, sizeof(Ai));
    Ai.pPrivateDriverData = &S->A[I].Priv;
    Ai.PrivateDriverDataSize = (UINT)sizeof(S->A[I].Priv);
    memset(&Ca, 0, sizeof(Ca));
    Ca.hDevice = S->hDevice;
    Ca.NumAllocations = 1;
    Ca.pAllocationInfo2 = &Ai;
    Nt = D3DKMTCreateAllocation2(&Ca);
    if (Nt != 0 || Ai.hAllocation == 0) {
      UpdAllFail(Nt, "create_allocation", "index=%u size=0x%X flags=0x%X", I, Sz, (unsigned)S->A[I].PrivFlags);
      goto Out;
    }
    S->A[I].h = Ai.hAllocation;
  }
  memset(&M, 0, sizeof(M));
  M.hPagingQueue = S->hQueue;
  M.hAllocation = S->A[0].h;
  M.SizeInPages = 1;
  M.Protection.Write = 1;
  M.Protection.Execute = 1;
  M.DriverProtection = S->A[0].DrvProt;
  Nt = D3DKMTMapGpuVirtualAddress(&M);
  if (!KtOk(Nt) || M.VirtualAddress == 0 || M.VirtualAddress + KS_PAGE > KS_VA_1G) {
    UpdAllFail(KtOk(Nt) ? (NTSTATUS)0xC0000001L : Nt, "map_cs_page", "alloc=0x%X size=0x%X write=1 execute=1 va=0x%llX",
               (unsigned)S->A[0].h, (unsigned)KS_PAGE, (unsigned long long)M.VirtualAddress);
    goto Out;
  }
  S->A[0].Mapped = 1;
  S->A[0].Va = M.VirtualAddress;
  MaxFence = M.PagingFenceValue;
  memset(&Mr, 0, sizeof(Mr));
  Mr.hPagingQueue = S->hQueue;
  Mr.NumAllocations = 3;
  List[0] = S->A[0].h;
  List[1] = S->A[1].h;
  List[2] = S->A[2].h;
  Mr.AllocationList = List;
  Nt = D3DKMTMakeResident(&Mr);
  if (!KtOk(Nt)) {
    UpdAllFail(Nt, "make_resident", "allocs=3 cs=0x%X buf=0x%X buf2=0x%X", (unsigned)S->A[0].h, (unsigned)S->A[1].h,
               (unsigned)S->A[2].h);
    goto Out;
  }
  if (Mr.PagingFenceValue > MaxFence) {
    MaxFence = Mr.PagingFenceValue;
  }
  W = WaitFence(KS_N_UPVA, "wait_paging_fence", S->hDevice, S->hQueueSync, MaxFence, KS_PAGING_TIMEOUT_MS, &Ms);
  if (W <= 0) {
    Safe = 0;
    UpdAllFail(0, "paging_fence_timeout", "fence=%llu ms=%lu wait=%d", (unsigned long long)MaxFence,
               (unsigned long)KS_PAGING_TIMEOUT_MS, W);
    goto Out;
  }

  CtxPrivFill(&Cp, KS_SHADER_PRESENT_BOARD, KS_TILER_PRESENT_BOARD, 1);
  Nt = CreateCtx(S, &Cp, &Aff, &S->C[0].hContext, S->HwqPath);
  if (Nt != 0 || S->C[0].hContext == 0) {
    UpdAllFail(Nt, "create_context_virtual", "node=0 affinity=0x%X hwqueue_supported=%d path=%s", (unsigned)Aff, S->HwqPath,
               ChainPathName(S->HwqPath));
    goto Out;
  }
  if (S->HwqPath == KS_PATH_HWQUEUE) {
    Nt = HwqCreateOnCtx(S, 0, NULL, &Bad);
    if (Nt != 0 || Bad != 0) {
      UpdAllFail(Nt, "create_hw_queue", "context=0 hw_context=0x%X path=%s bad=%d", (unsigned)S->C[0].hContext,
                 ChainPathName(S->HwqPath), Bad);
      goto Out;
    }
    g_updHwqSeq = (S->C[0].HwqFenceCpu != NULL) ? *S->C[0].HwqFenceCpu : 0;
  }
  memset(&Cf, 0, sizeof(Cf));
  Cf.hDevice = S->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0;                       // GPU 可访问：页表更新由分页上下文信号这条栅栏
  Cf.Info.MonitoredFence.InitialFenceValue = 0;
  Cf.Info.MonitoredFence.EngineAffinity = 0;
  Nt = D3DKMTCreateSynchronizationObject2(&Cf);
  if (Nt != 0 || Cf.hSyncObject == 0 || Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL) {
    UpdAllFail(Nt, "create_fence", "device=0x%X type=monitored gpu_access=1 initial=0", (unsigned)S->hDevice);
    goto Out;
  }
  S->C[0].hFence = Cf.hSyncObject;
  S->C[0].FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  Info(KS_N_UPVA, "step=fence hsync=0x%X cpu_va=%p gpu_va=0x%llX value=%llu note=the paging context signals this fence to "
       "FenceValue+1 after the page table updates", S->C[0].hFence, (void *)S->C[0].FenceCpu,
       (unsigned long long)Cf.Info.MonitoredFence.FenceValueGPUVirtualAddress,
       (unsigned long long)ReadFenceCpu(S->C[0].FenceCpu));
  U.Cur = ReadFenceCpu(S->C[0].FenceCpu);

  Fail0 = g_fail;
  UpdItemMap(&U);
  UpdItemRows(&U);
  UpdItemRepeat(&U);
  UpdItemUnmap(&U);
  UpdItemCopy(&U);
  UpdItemFence(&U);
  Ok = (g_fail == Fail0);
Out:
  if (Safe) {
    Teardown(S);
  } else {
    Info(KS_N_UPVA, "step=teardown skipped=1 note=the paging fence did not complete; objects are left to the dxgkrnl "
         "process-exit cleanup");
  }
  return Ok;
}

// ---- 带 TestContext 标志的上下文（-TestContext） ------------------------------------------------------------------
// D3DDDI_CREATECONTEXTFLAGS 的 TestContext（0x40）是用户态可以填的建上下文标志。系统不替驱动拒绝它，而是把它放进
// 内核结构 DXGK_CREATECONTEXTFLAGS 的 0x20 位交给驱动。内核结构从 WDDM 3.2 起才把 0x20 位定义为 TestContext，
// 低于 3.2 时同一位属 Reserved [WDK: shared/d3dkmddi.h，DXGK_CREATECONTEXTFLAGS]，所以期望按驱动的接口版本分两种。
// 版本由本工具经 KMTQAITYPE_DRIVERVERSION 自己查（不由命令行给），保证期望与所装的驱动一致；查询失败判 FAIL，不猜档位。
// 判定次序：
//   1) 查驱动版本，失败 → FAIL 并结束。
//   2) 版本 >= KMT_DRIVERVERSION_WDDM_3_2：本驱动不支持测试上下文，RkgDxgkCreateContext 拒绝并写原因行。
//      带标志的上下文建成 → testctx_refused FAIL（销毁它）并结束；建失败 → testctx_refused PASS。
//   3) 版本 < KMT_DRIVERVERSION_WDDM_3_2：驱动按规范不读 Reserved 位，带标志的上下文按普通上下文建成。
//      testctx_refused 记 SKIP（不计失败）；建成且能销毁 → testctx_accepted_as_normal PASS，否则 FAIL。
//   4) 2) 建失败或 3) 之后：同一设备上建一个不带标志的普通上下文并销毁，两步都成功 → testctx_device_usable PASS。
// 返回 1 = 没有 FAIL 行。
static NTSTATUS
TestCtxDestroy (D3DKMT_HANDLE hContext)
{
  D3DKMT_DESTROYCONTEXT D;

  memset(&D, 0, sizeof(D));
  D.hContext = hContext;
  return D3DKMTDestroyContext(&D);
}

static int
TestCtxRun (SMOKE *S)
{
  D3DKMT_OPENADAPTERFROMLUID    O;
  D3DKMT_CREATEDEVICE           Cd;
  D3DKMT_CREATECONTEXTVIRTUAL   Cc;
  D3DKMT_WDDM_2_7_CAPS          Caps;
  struct rkgpu_panthor_gpu_info Gi;
  RKG_CTX_PRIV                  Cp;
  D3DKMT_DRIVERVERSION          Ver = (D3DKMT_DRIVERVERSION)0;
  D3DKMT_HANDLE                 hNormal = 0;
  NTSTATUS                      Nt, QNt, NtNormal, NtDestroy;
  UINT                          Aff = 1;
  int32_t                       St = 0;
  int                           Fail0 = g_fail, Usable, Wddm32 = 0, Accepted;

  memset(&O, 0, sizeof(O));
  O.AdapterLuid = S->Luid;
  Nt = D3DKMTOpenAdapterFromLuid(&O);
  if (Nt != 0) {
    Fail(KS_N_TESTCTX, "step=open_adapter luid=%s nt=%s", LuidStr(S->Luid), Ktx(Nt));
    return 0;
  }
  S->hAdapter = O.hAdapter;

  // 驱动的接口版本决定期望：3.2 起内核结构才有 TestContext 位
  Nt = Qai(S->hAdapter, KMTQAITYPE_DRIVERVERSION, &Ver, sizeof(Ver));
  if (Nt != 0) {
    Fail(KS_N_TESTCTX, "step=driver_version adapter=0x%X nt=%s note=the expectation depends on the driver version; "
         "nothing was created", (unsigned)S->hAdapter, Ktx(Nt));
    goto Close;
  }
  Wddm32 = ((unsigned)Ver >= (unsigned)KMT_DRIVERVERSION_WDDM_3_2) ? 1 : 0;
  Info(KS_N_TESTCTX, "step=driver_version version=%u nt=%s expect=%s", (unsigned)Ver, Ktx(Nt),
       Wddm32 ? "refused" : "accepted_as_normal");

  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = S->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0 || Cd.hDevice == 0) {
    Fail(KS_N_TESTCTX, "step=create_device adapter=0x%X nt=%s", (unsigned)S->hAdapter, Ktx(Nt));
    goto Close;
  }
  S->hDevice = Cd.hDevice;

  // 其余参数与普通模式建上下文相同：系统打开硬件调度时带 HwQueueSupported；私有数据按 GPU_INFO 填，取不到用板上常量
  memset(&Caps, 0, sizeof(Caps));
  QNt = Qai(S->hAdapter, KMTQAITYPE_WDDM_2_7_CAPS, &Caps, sizeof(Caps));
  S->HwqPath = ChainPath(QNt == 0, (unsigned long)Caps.Value);
  Info(KS_N_TESTCTX, "step=chain_path path=%s caps_ok=%d HwSchEnabled=%u nt=%s", ChainPathName(S->HwqPath), QNt == 0 ? 1 : 0,
       (unsigned)Caps.HwSchEnabled, Ktx(QNt));
  S->ShaderPresent = KS_SHADER_PRESENT_BOARD;
  S->TilerPresent = KS_TILER_PRESENT_BOARD;
  if (QueryGpuInfo(S->hAdapter, S->hDevice, &Gi, &Nt, &St) && Gi.shader_present != 0 && Gi.tiler_present != 0) {
    S->ShaderPresent = Gi.shader_present;
    S->TilerPresent = Gi.tiler_present;
  } else {
    Info(KS_N_TESTCTX, "step=gpu_info code=0xC00 nt=%s esc_status=0x%08lX note=falling back to the board constants "
         "shader_present=0x%llX tiler_present=0x%llX", Ktx(Nt), (unsigned long)(ULONG)St,
         (unsigned long long)S->ShaderPresent, (unsigned long long)S->TilerPresent);
  }
  CtxPrivFill(&Cp, S->ShaderPresent, S->TilerPresent, 1);

  memset(&Cc, 0, sizeof(Cc));
  Cc.hDevice = S->hDevice;
  Cc.NodeOrdinal = 0;
  Cc.EngineAffinity = Aff;
  Cc.Flags.HwQueueSupported = (S->HwqPath == KS_PATH_HWQUEUE) ? 1u : 0u;
  Cc.Flags.TestContext = 1;
  Cc.pPrivateDriverData = &Cp;
  Cc.PrivateDriverDataSize = (UINT)sizeof(Cp);
  Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
  Nt = D3DKMTCreateContextVirtual(&Cc);
  Say("TESTCTX status=0x%08lX", (unsigned long)(ULONG)Nt);
  Info(KS_N_TESTCTX, "step=create_test_context device=0x%X node=0 affinity=0x%X flags=0x%08X hcontext=0x%X nt=%s",
       (unsigned)S->hDevice, (unsigned)Aff, (unsigned)Cc.Flags.Value, (unsigned)Cc.hContext, Ktx(Nt));
  if (Wddm32) {
    if (Nt == 0) {
      NtDestroy = (Cc.hContext != 0) ? TestCtxDestroy(Cc.hContext) : 0;
      g_fail++;
      Say("TEST testctx_refused FAIL the context with TestContext=1 was created (hcontext=0x%X flags=0x%08X, destroy nt=%s)",
          (unsigned)Cc.hContext, (unsigned)Cc.Flags.Value, Ktx(NtDestroy));
      goto Destroy;
    }
    Say("TEST testctx_refused PASS status=0x%08lX", (unsigned long)(ULONG)Nt);
  } else {
    // 低于 3.2：拒绝无从验证，只记 SKIP；带标志的上下文应按普通上下文建成并能销毁
    Say("TEST testctx_refused SKIP reason=driver_below_wddm_3_2 driver_version=%u (DXGK_CREATECONTEXTFLAGS defines "
        "TestContext from WDDM 3.2; the system passed the request to the driver)", (unsigned)Ver);
    if (Nt == 0 && Cc.hContext != 0) {
      NtDestroy = TestCtxDestroy(Cc.hContext);
      Accepted = (NtDestroy == 0);
      if (!Accepted) {
        g_fail++;
      }
      Say("TEST testctx_accepted_as_normal %s create nt=%s hcontext=0x%X destroy nt=%s", Accepted ? "PASS" : "FAIL",
          Ktx(Nt), (unsigned)Cc.hContext, Ktx(NtDestroy));
    } else {
      g_fail++;
      Say("TEST testctx_accepted_as_normal FAIL create nt=%s hcontext=0x%X", Ktx(Nt), (unsigned)Cc.hContext);
    }
  }

  // 设备仍应可用：同一设备上建一个不带标志的普通上下文并销毁
  NtNormal = CreateCtx(S, &Cp, &Aff, &hNormal, S->HwqPath == KS_PATH_HWQUEUE);
  NtDestroy = (NtNormal == 0 && hNormal != 0) ? TestCtxDestroy(hNormal) : (NTSTATUS)0xC0000001L;
  Usable = (NtNormal == 0 && hNormal != 0 && NtDestroy == 0);
  if (!Usable) {
    g_fail++;
  }
  Say("TEST testctx_device_usable %s create nt=%s hcontext=0x%X affinity=0x%X destroy nt=%s", Usable ? "PASS" : "FAIL",
      Ktx(NtNormal), (unsigned)hNormal, (unsigned)Aff, (NtNormal == 0 && hNormal != 0) ? Ktx(NtDestroy) : "not_run");
Destroy:
  {
    D3DKMT_DESTROYDEVICE Dd;

    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = S->hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    if (Nt != 0) {
      Fail(KS_N_TESTCTX, "step=destroy_device device=0x%X nt=%s", (unsigned)S->hDevice, Ktx(Nt));
    }
    S->hDevice = 0;
  }
Close:
  {
    D3DKMT_CLOSEADAPTER Ca;

    memset(&Ca, 0, sizeof(Ca));
    Ca.hAdapter = S->hAdapter;
    Nt = D3DKMTCloseAdapter(&Ca);
    if (Nt != 0) {
      Fail(KS_N_TESTCTX, "step=close_adapter adapter=0x%X nt=%s", (unsigned)S->hAdapter, Ktx(Nt));
    }
    S->hAdapter = 0;
  }
  return g_fail == Fail0;
}

// ---- 电源循环（-powercycle N / -coldcycle [N]） --------------------------------------------------------------
// 一个线程持续提交现有命令流作业（CS 页里预写的 24 B：MOVE48 r0,D; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2；每条完成数据页
// [D] 加 1），两次提交之间隔 KS_PC_SUBMIT_GAP_MS；主线程每 2 s 发一次 Escape 0x813（电源循环测试）。每轮核三件事：
//   1) 同步对象序号单调：提交线程每交一条把 fence 目标 +1（序号 = 目标值），读回的 CPU 侧 fence 值不许回退；
//   2) 作业结果正确：序号都等到了，数据页 [D] == 已完成的作业数（每完成一条恰加 1）；
//   3) 设备没有移除：Escape 之后 0xE01 快照还取得到（取不到 = DEVICE_REMOVED）。
// 温模式另核：断电后 HwState = OFF_KEPT（5，内存保留），挂起保留的组 >= 1。启动时先等提交线程交完一条，
// 所以从首轮起提交线程的组就在槽上，首轮不需要放宽。
// 冷模式另核：组全部终止（GroupsSuspended 0、GroupsTerminated >= 1）；旧上下文失效——提交、信号或等待失败，或 fence
// 读到 UINT64_MAX（KMD 报冷丢失故障后 dxgkrnl 会把 fence 饱和）；之后在同一个适配器上新建一个设备，建起整条提交链
// （分页队列、两个分配、映射、驻留、上下文、同步对象），建立写入计数基线后再提交，核数据页 == 基线 + 1。
// 驱动不删自己的设备对象（移除只由 PnP 发起），所以"设备消失"不是这条链的判据。
// 输出：每轮一行 `TEST powercycle <i> PASS|FAIL ...`；末行 `RESULT pass=<n> fail=<n> exit=<n>`。
#define KS_PC_INTERVAL_MS   2000u   // 两轮 Escape 的间隔
#define KS_PC_OFF_MS        100u    // OffMs：断电停留 100 ms，连同挂起与重启仍在 TDR 的 2 s 以内
// 提交线程两次提交之间的间隔。驱动每次提交写 4..5 行 D 级日志（`ddi: submit fence` 两行、`sched: fence`、
// `submit: fence`、`retire: DMA_COMPLETED`，每行连时间戳 100..200 B，合计约 1 KB），日志环只有 2 MB
// （GPU_LOG_RING_SIZE）。板上一轮 22984..54246 次提交写掉几十 MB，首轮温重启中途就丢了 968563 字节（开发板实测），
// 三轮的结束行只剩最后一轮。50 ms 时一轮 2000/50 = 40 次提交、约 40 KB，是环的 2%，也小于 128 KB 的落盘阈值；
// 每轮仍有 1..2 次提交落在断电那 100 ms 里，组的判据（GroupsSuspended >= 1）不变。
#define KS_PC_SUBMIT_GAP_MS 50u
#define KS_PC_MAX_ROUNDS    64
#define KS_PC_POLL_MS       20u     // 提交线程的轮询间隔（等轮次边界 / 等新上下文）
#define KS_PC_WAIT_MS       3000u   // 等一条作业完成、等旧上下文失败的上限
#define KS_PC_OLDCTX_MS     1000u   // 冷模式旧上下文那一次探针的等待上限

// 提交线程与主线程共享的状态。所有字段在主线程改时持 Lock；提交线程只在 Lock 内读 / 写计数。
typedef struct KSPC {
  CRITICAL_SECTION Lock;
  volatile LONG    Stop;      // 1 = 提交线程退出
  volatile LONG    Pause;     // 1 = 提交线程停在轮次边界（主线程改上下文、读共享计数）
  volatile LONG    Idle;      // 1 = 没有在飞的提交
  D3DKMT_HANDLE    hDevice;
  D3DKMT_HANDLE    hContext;  // 当前提交用的上下文（冷模式重建后换新）
  D3DKMT_HANDLE    hFence;    // 当前同步对象（monitored fence）
  volatile UINT64 *FenceCpu;
  uint64_t         CsVa;      // 命令流的 GPU VA（CS 页偏移 0）
  UINT64           Target;    // 已发出去的最大序号（每提交一次 +1）
  UINT64           LastValue; // 上次读到的 CPU 侧 fence 值（不许回退）
  ULONG            Submits;   // SubmitCommand 成功次数
  ULONG            Completed; // 等到 fence 的作业数（= 数据页应到的值）
  ULONG            Errors;    // 提交 / 信号 / 等待失败次数
  ULONG            NonMono;   // fence 值回退次数
  unsigned         Gen;       // 上下文代号（冷模式每重建一次 +1）
  char             Err[160];  // 第一次失败的原因原文
} KSPC;

// 0x813 电源循环（Level 2 + 管理级，同 0xCC0；须管理员跑）：填信封 → 入参在偏移 32 → 出参也从偏移 32 写起
static int
PcEscape (D3DKMT_HANDLE hAdapter, D3DKMT_HANDLE hDevice, uint32_t OffMs, uint32_t Mode,
          rkgpu_esc_power_cycle_out *Out, NTSTATUS *Nt, int32_t *St)
{
  enum { ARGS = (uint32_t)sizeof(rkgpu_esc_power_cycle_in),
         TOTAL = RKGPU_ESC_ARGS_OFFSET + (uint32_t)sizeof(rkgpu_esc_power_cycle_out) };
  uint64_t                  Buf[(TOTAL + 7) / 8];
  rkgpu_esc_power_cycle_in  In;

  memset(Buf, 0, sizeof(Buf));
  memset(&In, 0, sizeof(In));
  In.OffMs = OffMs;
  In.Mode = Mode;
  memcpy((uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET, &In, sizeof(In));
  *Nt = EscSendL2(hAdapter, hDevice, RKGPU_ESC_POWER_CYCLE, ARGS, Buf, (uint32_t)sizeof(Buf), St);
  // 信封到了驱动，出参就可能已填（开关为 0 被拒时 Result.Status/Step 也在这里）。不成功也拷回，
  // 否则 TEST 行打出全 0，看不出拒绝原因。成败仍按 NTSTATUS 判（出参只用于判据与打印）。
  memcpy(Out, (const uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*Out));
  return (*Nt == 0 && *St == 0) ? 1 : 0;
}

// 等一个 monitored fence 到 Value（不打印：提交线程里跑）。1 = 等到；0 = 超时；-1 = 事件或调用失败
static int
PcWait (D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hSync, UINT64 Value, DWORD TimeoutMs)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE                                    Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  NTSTATUS                                  Nt;
  DWORD                                     Wr;
  int                                       Rc;

  if (Ev == NULL) {
    return -1;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &hSync;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    CloseHandle(Ev);
    return -1;
  }
  Wr = WaitForSingleObject(Ev, TimeoutMs);
  Rc = (Wr == WAIT_OBJECT_0) ? 1 : ((Wr == WAIT_FAILED) ? -1 : 0);
  if (Rc != 0) {
    CloseHandle(Ev);                                  // 超时那次内核的异步等待还挂着事件，不关（WaitFence 同法）
  }
  return Rc;
}

// 交一条命令流作业并把 fence 推到 Val，等到该序号。1 = 完成；0 = 失败（*Why 写原因，不打印：提交线程里跑）
static int
PcSubmitOne (D3DKMT_HANDLE hDevice, uint64_t CsVa, D3DKMT_HANDLE hContext, D3DKMT_HANDLE hFence, UINT64 Val,
             DWORD Ms, char *Why, size_t Cap)
{
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                              Sp;
  NTSTATUS                                  Nt;
  int                                       W;

  Why[0] = '\0';
  SubPrivFill(&Sp, CsVa, KS_CS_WORDS * 8u);
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = CsVa;
  Sc.CommandLength = KS_CS_WORDS * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Sc);
  if (Nt != 0) {
    snprintf(Why, Cap, "submit_command nt=0x%08lX", (unsigned long)(ULONG)Nt);
    return 0;
  }
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &hFence;
  Sg.MonitoredFenceValueArray = &Val;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  if (Nt != 0) {
    snprintf(Why, Cap, "signal_from_gpu value=%llu nt=0x%08lX", (unsigned long long)Val, (unsigned long)(ULONG)Nt);
    return 0;
  }
  W = PcWait(hDevice, hFence, Val, Ms);
  if (W == 1) {
    return 1;
  }
  snprintf(Why, Cap, "%s value=%llu (waited %lu ms)", (W == 0) ? "fence timeout" : "wait_from_cpu refused",
           (unsigned long long)Val, (unsigned long)Ms);
  return 0;
}

// 提交线程：交一条、等一条，直到 Stop。失败一次就停在这个坏上下文上（等主线程换新或叫停），免得刷屏。
static DWORD WINAPI
PcThread (LPVOID Param)
{
  KSPC          *P = (KSPC *)Param;
  D3DKMT_HANDLE  hCtx, hFence;
  volatile UINT64 *FenceCpu;
  unsigned       Gen;
  UINT64         Val, Now;
  ULONGLONG      T0;
  char           Why[160];
  int            Rc;

  for (;;) {
    if (InterlockedCompareExchange(&P->Stop, 0, 0) != 0) {
      break;
    }
    EnterCriticalSection(&P->Lock);
    if (P->Stop) {
      LeaveCriticalSection(&P->Lock);
      break;
    }
    if (P->Pause) {
      LeaveCriticalSection(&P->Lock);
      InterlockedExchange(&P->Idle, 1);
      Sleep(KS_PC_POLL_MS);
      continue;
    }
    hCtx = P->hContext;
    hFence = P->hFence;
    FenceCpu = P->FenceCpu;
    Gen = P->Gen;
    Val = ++P->Target;
    InterlockedExchange(&P->Idle, 0);
    LeaveCriticalSection(&P->Lock);

    Rc = PcSubmitOne(P->hDevice, P->CsVa, hCtx, hFence, Val, g_timeoutMs, Why, sizeof(Why));
    Now = ReadFenceCpu(FenceCpu);
    EnterCriticalSection(&P->Lock);
    if (Rc == 1) {
      P->Submits++;
      P->Completed++;
    } else {
      P->Errors++;
      if (P->Err[0] == '\0') {
        snprintf(P->Err, sizeof(P->Err), "%s", Why);
      }
    }
    if (Now < P->LastValue) {
      P->NonMono++;
    }
    if (Now > P->LastValue) {
      P->LastValue = Now;
    }
    LeaveCriticalSection(&P->Lock);
    if (Rc != 1) {                                     // 坏上下文：停在这里等重建（冷模式）或收场
      T0 = GetTickCount64();
      while (!P->Stop && GetTickCount64() - T0 < KS_PC_WAIT_MS) {
        if (P->Gen != Gen || InterlockedCompareExchange(&P->Pause, 1, 1) == 1) {
          break;
        }
        Sleep(KS_PC_POLL_MS);
      }
    }
    Sleep(KS_PC_SUBMIT_GAP_MS);                        // 放慢节奏，算式见 KS_PC_SUBMIT_GAP_MS
  }
  InterlockedExchange(&P->Idle, 1);
  return 0;
}

// 让提交线程停在轮次边界：等 Idle（它在飞的作业最长 g_timeoutMs）。1 = 已停；0 = 没停（主线程照常往下判）
static int
PcQuiesce (KSPC *P, DWORD Ms)
{
  ULONGLONG T0;

  InterlockedExchange(&P->Pause, 1);
  T0 = GetTickCount64();
  while (GetTickCount64() - T0 < Ms) {
    if (InterlockedCompareExchange(&P->Idle, 1, 1) == 1) {
      return 1;
    }
    Sleep(KS_PC_POLL_MS);
  }
  return 0;
}

// 读数据页 [D]（Lock2）。1 = 读到；0 = 读失败（LockRw 已记 FAIL）
static int
PcReadData (SMOKE *S, UINT64 *Data)
{
  void *Cpu = NULL;

  *Data = 0;
  if (!LockRw(S, 1, 0, Data, 1, NULL, &Cpu)) {
    return 0;
  }
  return 1;
}

// 冷模式的新链：同一个适配器上新建一个设备，并把整条提交链建起来。旧设备在冷循环里丢了上下文，之后进入错误状态，
// 不能复用（KMD 在旧组上只登记提交、不执行）。链的组成与 RunSmoke 步 4～11 相同：分页队列 → 两个分配 → 映射 →
// 驻留 → 写 CS 与数据页 → 上下文 → 同步对象。全部在本结构里，收场由 PcColdChainClose 按相反顺序拆。
typedef struct KSPCC {
  D3DKMT_HANDLE    hDevice;
  D3DKMT_HANDLE    hQueue;
  D3DKMT_HANDLE    hQueueSync;
  D3DKMT_HANDLE    hContext;
  D3DKMT_HANDLE    hFence;
  volatile UINT64 *FenceCpu;
  D3DKMT_HANDLE    hAlloc[2];   // 0 = CS 流页，1 = 数据页
  UINT64           Va[2];       // 0 = CS 流页，1 = 数据页
  UINT64           Baseline;    // 建立链之后读到的数据页值（写入计数基线）
  UINT64           Data;        // 提交并等待之后读到的数据页值
  UINT64           Completed;   // 等到的 fence 值
} KSPCC;

// 在指定设备上 Lock2 一个分配：Fill = 1 时整页清 0 并写 Words[0..N)，Fill = 0 时读第一个字。返回 1 = 成功。
static int
PcLock (D3DKMT_HANDLE hDevice, D3DKMT_HANDLE hAlloc, int Fill, const uint64_t *Words, unsigned N, UINT64 *First)
{
  D3DKMT_LOCK2       L;
  D3DKMT_UNLOCK2     U;
  volatile uint64_t *P;
  NTSTATUS           Nt;
  unsigned           i;

  memset(&L, 0, sizeof(L));
  L.hDevice = hDevice;
  L.hAllocation = hAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    return 0;
  }
  P = (volatile uint64_t *)L.pData;
  __try {
    if (Fill) {
      for (i = 0; i < KS_PAGE / 8u; i++) {
        P[i] = 0;
      }
      for (i = 0; i < N; i++) {
        P[i] = Words[i];
      }
      MemoryBarrier();
    } else if (First != NULL) {
      *First = P[0];
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    memset(&U, 0, sizeof(U));
    U.hDevice = hDevice;
    U.hAllocation = hAlloc;
    (VOID)D3DKMTUnlock2(&U);
    return 0;
  }
  memset(&U, 0, sizeof(U));
  U.hDevice = hDevice;
  U.hAllocation = hAlloc;
  Nt = D3DKMTUnlock2(&U);
  return (Nt == 0) ? 1 : 0;
}

// 冷模式：在同一个适配器上新建设备并建整条提交链。1 = 建成（C 里的句柄可收场）；0 = 失败（*Why 写原因）
static int
PcColdChainOpen (SMOKE *S, KSPCC *C, char *Why, size_t Cap)
{
  D3DKMT_CREATEDEVICE                  Cd;
  D3DKMT_CREATEPAGINGQUEUE             Pq;
  RKG_ALLOC_PRIV2                      Priv[2];
  RKG_CTX_PRIV                         Cp;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2  CsObj;
  uint64_t                             CsPage[KS_PAGE / 8u];
  D3DKMT_HANDLE                        List[2];
  UINT64                               MaxFence = 0;
  UINT                                 Aff = 1;
  unsigned                             I;
  NTSTATUS                             Nt;
  int                                  W;

  memset(C, 0, sizeof(*C));
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = S->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt != 0 || Cd.hDevice == 0) {
    snprintf(Why, Cap, "new device: create_device nt=0x%08lX", (unsigned long)(ULONG)Nt);
    return 0;
  }
  C->hDevice = Cd.hDevice;
  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = C->hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0 || Pq.hPagingQueue == 0) {
    snprintf(Why, Cap, "new device: create_paging_queue nt=0x%08lX", (unsigned long)(ULONG)Nt);
    return 0;
  }
  C->hQueue = Pq.hPagingQueue;
  C->hQueueSync = Pq.hSyncObject;
  for (I = 0; I < 2; I++) {                          // 0 = CS 流页（可缓存），1 = 数据页（UNCACHED）
    D3DKMT_CREATEALLOCATION Ca;
    D3DDDI_ALLOCATIONINFO2  Ai;
    uint16_t                Flags = (I == 0) ? 0u : RKG_ALLOC_PRIV_F_UNCACHED;

    AllocPrivFill(&Priv[I], Flags, I, KS_PAGE);
    memset(&Ai, 0, sizeof(Ai));
    Ai.pPrivateDriverData = &Priv[I];
    Ai.PrivateDriverDataSize = (UINT)sizeof(Priv[I]);
    memset(&Ca, 0, sizeof(Ca));
    Ca.hDevice = C->hDevice;
    Ca.NumAllocations = 1;
    Ca.pAllocationInfo2 = &Ai;
    Nt = D3DKMTCreateAllocation2(&Ca);
    if (Nt != 0 || Ai.hAllocation == 0) {
      snprintf(Why, Cap, "new device: create_allocation %u nt=0x%08lX", I, (unsigned long)(ULONG)Nt);
      return 0;
    }
    C->hAlloc[I] = Ai.hAllocation;
  }
  for (I = 0; I < 2; I++) {
    D3DDDI_MAPGPUVIRTUALADDRESS M;

    memset(&M, 0, sizeof(M));
    M.hPagingQueue = C->hQueue;
    M.hAllocation = C->hAlloc[I];
    M.SizeInPages = 1;
    M.Protection.Write = 1;
    M.Protection.Execute = (I == 0) ? 1u : 0u;
    M.DriverProtection = (I == 0) ? 0ull : (RKG_PROT_NOEXEC | RKG_PROT_UNCACHED);
    Nt = D3DKMTMapGpuVirtualAddress(&M);
    if (!KtOk(Nt) || M.VirtualAddress == 0 || M.VirtualAddress + KS_PAGE > KS_VA_1G) {
      snprintf(Why, Cap, "new device: map_gpu_va %u nt=0x%08lX va=0x%llX", I, (unsigned long)(ULONG)Nt,
               (unsigned long long)M.VirtualAddress);
      return 0;
    }
    C->Va[I] = M.VirtualAddress;
    if (M.PagingFenceValue > MaxFence) {
      MaxFence = M.PagingFenceValue;
    }
  }
  List[0] = C->hAlloc[0];
  List[1] = C->hAlloc[1];
  {
    D3DDDI_MAKERESIDENT Mr;

    memset(&Mr, 0, sizeof(Mr));
    Mr.hPagingQueue = C->hQueue;
    Mr.NumAllocations = 2;
    Mr.AllocationList = List;
    Nt = D3DKMTMakeResident(&Mr);
    if (!KtOk(Nt)) {
      snprintf(Why, Cap, "new device: make_resident nt=0x%08lX", (unsigned long)(ULONG)Nt);
      return 0;
    }
    if (Mr.PagingFenceValue > MaxFence) {
      MaxFence = Mr.PagingFenceValue;
    }
  }
  W = PcWait(C->hDevice, C->hQueueSync, MaxFence, KS_PAGING_TIMEOUT_MS);
  if (W != 1) {
    snprintf(Why, Cap, "new device: paging fence %llu (%s)", (unsigned long long)MaxFence,
             (W == 0) ? "timeout" : "wait refused");
    return 0;
  }
  memset(CsPage, 0, sizeof(CsPage));
  {
    uint64_t Cs[KS_CS_WORDS];

    CsBuild(Cs, C->Va[1]);
    memcpy(CsPage, Cs, sizeof(Cs));
  }
  if (!PcLock(C->hDevice, C->hAlloc[0], 1, CsPage, KS_PAGE / 8u, NULL)) {
    snprintf(Why, Cap, "new device: write_cs failed: allocation 0x%X va=0x%llX size=%u", C->hAlloc[0],
             (unsigned long long)C->Va[0], KS_PAGE);
    return 0;
  }
  if (!PcLock(C->hDevice, C->hAlloc[1], 1, NULL, 0u, NULL)) {
    snprintf(Why, Cap, "new device: zero_data failed: allocation 0x%X va=0x%llX size=%u", C->hAlloc[1],
             (unsigned long long)C->Va[1], KS_PAGE);
    return 0;
  }
  CtxPrivFill(&Cp, S->ShaderPresent, S->TilerPresent, 1);
  {
    D3DKMT_CREATECONTEXTVIRTUAL Cc;

    memset(&Cc, 0, sizeof(Cc));
    Cc.hDevice = C->hDevice;
    Cc.NodeOrdinal = 0;
    Cc.EngineAffinity = Aff;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof(Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual(&Cc);
    if (Nt != 0 || Cc.hContext == 0) {
      snprintf(Why, Cap, "new device: create_context_virtual nt=0x%08lX", (unsigned long)(ULONG)Nt);
      return 0;
    }
    C->hContext = Cc.hContext;
  }
  memset(&CsObj, 0, sizeof(CsObj));
  CsObj.hDevice = C->hDevice;
  CsObj.Info.Type = D3DDDI_MONITORED_FENCE;
  CsObj.Info.Flags.NoGPUAccess = 1;
  CsObj.Info.MonitoredFence.InitialFenceValue = 0;
  Nt = D3DKMTCreateSynchronizationObject2(&CsObj);
  if (Nt != 0 || CsObj.hSyncObject == 0) {
    snprintf(Why, Cap, "new device: create_sync_object nt=0x%08lX", (unsigned long)(ULONG)Nt);
    return 0;
  }
  C->hFence = CsObj.hSyncObject;
  C->FenceCpu = (volatile UINT64 *)CsObj.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  if (!PcLock(C->hDevice, C->hAlloc[1], 0, NULL, 0u, &C->Baseline)) {   // 写入计数基线
    snprintf(Why, Cap, "new device: read baseline failed: allocation 0x%X va=0x%llX", C->hAlloc[1],
             (unsigned long long)C->Va[1]);
    return 0;
  }
  return 1;
}

// 冷模式：在新链上提交一条作业、等它完成，再读数据页。核"写入计数 = 完成计数"：数据页应恰为基线 + 1，fence 应为 1
// （这一轮只提交一次）。1 = 一致；0 = 不一致或调用失败（*Why 写原因）
static int
PcColdChainRun (KSPCC *C, DWORD Ms, char *Why, size_t Cap)
{
  D3DKMT_SUBMITCOMMAND                      Sc;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  RKG_SUB_PRIV                              Sp;
  NTSTATUS                                  Nt;
  UINT64                                    Val = 1;

  Why[0] = '\0';
  SubPrivFill(&Sp, C->Va[0], KS_CS_WORDS * 8u);
  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = C->Va[0];
  Sc.CommandLength = KS_CS_WORDS * 8u;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = C->hContext;
  Sc.pPrivateDriverData = &Sp;
  Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
  Nt = D3DKMTSubmitCommand(&Sc);
  if (Nt != 0) {
    snprintf(Why, Cap, "new device: submit_command nt=0x%08lX (context 0x%X, cs va=0x%llX)", (unsigned long)(ULONG)Nt, C->hContext,
             (unsigned long long)C->Va[0]);
    return 0;
  }
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = C->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &C->hFence;
  Sg.MonitoredFenceValueArray = &Val;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  if (Nt != 0) {
    snprintf(Why, Cap, "new device: signal_from_gpu value=%llu nt=0x%08lX (context 0x%X, fence 0x%X)",
             (unsigned long long)Val, (unsigned long)(ULONG)Nt, C->hContext, C->hFence);
    return 0;
  }
  if (PcWait(C->hDevice, C->hFence, Val, Ms) != 1) {
    snprintf(Why, Cap, "new device: fence %llu not reached in %lu ms (fence 0x%X, context 0x%X)", (unsigned long long)Val,
             (unsigned long)Ms, C->hFence, C->hContext);
    return 0;
  }
  C->Completed = ReadFenceCpu(C->FenceCpu);
  // 这一轮只提交一次：fence 初值 0，唯一一次信号推到 1，读到的必须是 1。比 1 大说明还有别的作业用了这条 fence，
  // "写入计数 = 完成计数"就不再是一次提交对一个 +1，判据失效。
  if (C->Completed != Val) {
    snprintf(Why, Cap, "new device: fence value %llu after one submit, expected %llu (fence 0x%X, context 0x%X)",
             (unsigned long long)C->Completed, (unsigned long long)Val, C->hFence, C->hContext);
    return 0;
  }
  if (!PcLock(C->hDevice, C->hAlloc[1], 0, NULL, 0u, &C->Data)) {
    snprintf(Why, Cap, "new device: read data failed: allocation 0x%X va=0x%llX", C->hAlloc[1], (unsigned long long)C->Va[1]);
    return 0;
  }
  if (C->Data != C->Baseline + 1u) {
    snprintf(Why, Cap, "new device: data %llu, baseline %llu (writes != completions)", (unsigned long long)C->Data,
             (unsigned long long)C->Baseline);
    return 0;
  }
  return 1;
}

// 冷模式：拆新链（与建立顺序相反）。失败只记 INFO，不影响判据——判据已经在上一步取完。
static void
PcColdChainClose (SMOKE *S, KSPCC *C, unsigned Round)
{
  D3DKMT_DESTROYCONTEXT               Dc;
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  D3DKMT_FREEGPUVIRTUALADDRESS        F;
  D3DKMT_DESTROYALLOCATION2           Da;
  D3DDDI_DESTROYPAGINGQUEUE           Dq;
  D3DKMT_DESTROYDEVICE                Dd;
  NTSTATUS                            Nt;
  unsigned                            I;

  if (C->hContext != 0) {
    memset(&Dc, 0, sizeof(Dc));
    Dc.hContext = C->hContext;
    Nt = D3DKMTDestroyContext(&Dc);
    if (Nt != 0) {
      Info(KS_N_PC, "step=cold_chain_close round=%u object=context nt=%s", Round, Ktx(Nt));
    }
  }
  if (C->hFence != 0) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = C->hFence;
    (VOID)D3DKMTDestroySynchronizationObject(&Ds);
  }
  for (I = 0; I < 2; I++) {
    if (C->Va[I] != 0) {
      memset(&F, 0, sizeof(F));
      F.hAdapter = S->hAdapter;
      F.BaseAddress = C->Va[I];
      F.Size = KS_PAGE;
      (VOID)D3DKMTFreeGpuVirtualAddress(&F);
    }
  }
  for (I = 0; I < 2; I++) {
    if (C->hAlloc[I] != 0) {
      memset(&Da, 0, sizeof(Da));
      Da.hDevice = C->hDevice;
      Da.phAllocationList = &C->hAlloc[I];
      Da.AllocationCount = 1;
      (VOID)D3DKMTDestroyAllocation2(&Da);
    }
  }
  if (C->hQueue != 0) {
    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = C->hQueue;
    (VOID)D3DKMTDestroyPagingQueue(&Dq);
  }
  if (C->hDevice != 0) {
    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = C->hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    if (Nt != 0) {
      Info(KS_N_PC, "step=cold_chain_close round=%u object=device nt=%s", Round, Ktx(Nt));
    }
  }
}

// 把一条失败项加到 TEST 行的 note（逗号分隔，不重复写理由）
static void
PcNote (char *Note, size_t Cap, const char *Item)
{
  size_t L = strlen(Note);

  if (L != 0 && L + 2 < Cap) {
    Note[L++] = ',';
    Note[L] = '\0';
  }
  if (L + strlen(Item) + 1 < Cap) {
    strncat(Note, Item, Cap - L - 1);
  }
}

// -powercycle / -coldcycle 的主循环。返回 1 = 链走完（每轮的 PASS/FAIL 在 g_pcPass/g_pcFail）；0 = 没跑成
static int
PowerCycleRun (SMOKE *S)
{
  KSPC          P;
  HANDLE        Th;
  DWORD         Tid = 0;
  ULONGLONG     T0, TDue, TStart, Elapsed;
  unsigned      Round;
  char          Note[256];
  char          Why[160];
  UINT64        Comp0, Data, Pre;
  ULONG         Err0;
  int           Ok, Alive, Reached, OldOk, NewOk;
  UINT64        OldFence = 0;      // 旧上下文探针读到的 fence（UINT64_MAX = 已饱和）
  int           OldInvalid = 0;    // 1 = 旧上下文失效（提交/信号/等待失败，或 fence 饱和）
  UINT64        ColdData = 0;      // 新链上读到的数据页值（写入计数）
  KSPCC         Cc;                // 冷模式新建设备上的整条提交链
  D3DKMT_HANDLE hProbe;            // 这一轮查计数与 GPU 信息用的设备（冷模式 = 新设备）
  rkgpu_esc_power_cycle_out Out;
  NTSTATUS      Nt = 0;
  int32_t       St = 0;
  rkgpu_diag_counters Cnt;

  memset(&Cc, 0, sizeof(Cc));

  memset(&P, 0, sizeof(P));
  InitializeCriticalSection(&P.Lock);
  P.hDevice = S->hDevice;
  P.hContext = S->C[0].hContext;
  P.hFence = S->C[0].hFence;
  P.FenceCpu = S->C[0].FenceCpu;
  P.CsVa = S->C[0].CsVa;
  P.Gen = 1;
  Info(KS_N_PC, "step=powercycle_begin rounds=%d mode=%s off_ms=%u interval_ms=%u submit_gap_ms=%u cs_va=0x%llX data_va=0x%llX "
       "hcontext=0x%X hsync=0x%X timeout_ms=%lu note=one thread submits the 24 B stream in a loop with a %u ms gap between "
       "submits (each completion adds 1 to [D]; the gap keeps the per-round D-level log far below the 2 MB ring); the main "
       "thread sends escape 0x813 every %u ms; %s", g_pcRounds, g_pcCold ? "cold" : "warm", KS_PC_OFF_MS, KS_PC_INTERVAL_MS,
       KS_PC_SUBMIT_GAP_MS, (unsigned long long)P.CsVa, (unsigned long long)S->C[0].DataVa, P.hContext, P.hFence,
       (unsigned long)g_timeoutMs, KS_PC_SUBMIT_GAP_MS, KS_PC_INTERVAL_MS,
       g_pcCold ? "cold: the submitting thread is held at each round boundary (its group is terminated)"
                : "warm: the thread keeps submitting while the GPU is down and back up");

  Th = CreateThread(NULL, 0, PcThread, &P, 0, &Tid);
  if (Th == NULL) {
    Fail(KS_N_PC, "step=create_thread gle=%lu note=cannot run the power cycle without the submitting thread", GetLastError());
    DeleteCriticalSection(&P.Lock);
    return 0;
  }
  T0 = GetTickCount64();
  while (GetTickCount64() - T0 < KS_PC_WAIT_MS) {      // 先让它交完一条，首轮才有在飞的组
    EnterCriticalSection(&P.Lock);
    Reached = (P.Completed != 0);
    LeaveCriticalSection(&P.Lock);
    if (Reached) {
      break;
    }
    Sleep(KS_PC_POLL_MS);
  }

  for (Round = 1; Round <= (unsigned)g_pcRounds; Round++) {
    TDue = T0 + (ULONGLONG)Round * KS_PC_INTERVAL_MS;
    while (GetTickCount64() < TDue) {
      Sleep(KS_PC_POLL_MS);
    }
    Note[0] = '\0';
    Ok = 1;
    TStart = GetTickCount64();
    memset(&Out, 0, sizeof(Out));

    EnterCriticalSection(&P.Lock);
    Comp0 = P.Completed;
    Err0 = P.Errors;
    LeaveCriticalSection(&P.Lock);

    if (g_pcCold) {
      // 冷模式：先把提交线程停在边界（组会被全部终止，在飞的作业必然被丢，数据页就对不上已完成数）
      if (!PcQuiesce(&P, g_timeoutMs + KS_PC_OLDCTX_MS)) {
        PcNote(Note, sizeof(Note), "submitter_did_not_stop");
        Ok = 0;
      }
    } else {
      // 温模式：Escape 期间照常提交（引擎挂起后的提交入待发队列，恢复后推下去）
      while (GetTickCount64() - TStart < KS_PC_WAIT_MS) {
        EnterCriticalSection(&P.Lock);
        Reached = (P.Completed != Comp0);
        LeaveCriticalSection(&P.Lock);
        if (Reached) {
          break;
        }
        Sleep(KS_PC_POLL_MS);
      }
    }

    Why[0] = '\0';
    if (!PcEscape(S->hAdapter, S->hDevice, KS_PC_OFF_MS, g_pcCold ? RKGPU_ESC_PC_MODE_COLD : RKGPU_ESC_PC_MODE_WARM,
                  &Out, &Nt, &St)) {
      snprintf(Why, sizeof(Why), "escape nt=0x%08lX esc_status=0x%08lX", (unsigned long)(ULONG)Nt, (unsigned long)(ULONG)St);
      PcNote(Note, sizeof(Note), Why);
      Ok = 0;
    }
    if (Out.Result.Status != 0) {
      PcNote(Note, sizeof(Note), "cycle_status");
      Ok = 0;
    }
    if (Out.Result.Step != RKGPU_ESC_PC_STEP_DONE) {
      PcNote(Note, sizeof(Note), "cycle_step");
      Ok = 0;
    }
    if (Out.Mode != (g_pcCold ? RKGPU_ESC_PC_MODE_COLD : RKGPU_ESC_PC_MODE_WARM)) {
      PcNote(Note, sizeof(Note), "mode_echo");
      Ok = 0;
    }
    if (Out.HwStateAfterResume != RKGPU_ESC_HW_FW_RUNNING) {
      PcNote(Note, sizeof(Note), "hw_not_running");
      Ok = 0;
    }
    if (!g_pcCold && Out.HwStateAfterSuspend != RKGPU_ESC_HW_OFF_KEPT) {
      PcNote(Note, sizeof(Note), "hw_not_off_kept");         // 没落到 OFF_KEPT = 电没断，温循环是伪成功
      Ok = 0;
    }

    if (g_pcCold) {
      if (Out.GroupsSuspended != 0 || Out.GroupsTerminated == 0) {
        PcNote(Note, sizeof(Note), "groups_not_terminated");
        Ok = 0;
      }
      // 旧上下文：暂停期间不会自己提交，这里直接探一次。提交、信号或等待失败，或 fence 读到 UINT64_MAX，都算旧上下文失效
      // （KMD 报冷丢失故障后，dxgkrnl 会让这个设备进入错误状态，并把 fence 饱和成 UINT64_MAX）。三者都正常才是"仍能用"。
      EnterCriticalSection(&P.Lock);
      Pre = P.Target;
      LeaveCriticalSection(&P.Lock);
      OldOk = PcSubmitOne(P.hDevice, P.CsVa, S->C[0].hContext, S->C[0].hFence, Pre + 1, KS_PC_OLDCTX_MS, Why, sizeof(Why));
      OldFence = ReadFenceCpu(S->C[0].FenceCpu);
      OldInvalid = (OldOk && OldFence != UINT64_MAX) ? 0 : 1;
      if (!OldInvalid) {
        // 旧上下文还能提交、fence 也正常前进：KMD 在旧组上重建了执行，判失效失败
        EnterCriticalSection(&P.Lock);
        P.Target = Pre + 1;
        P.Completed++;
        LeaveCriticalSection(&P.Lock);
        PcNote(Note, sizeof(Note), "old_context_reused");
        Ok = 0;
      }
      Info(KS_N_PC, "step=cold_old_context round=%u submit=%s fence=0x%llX invalid=%d note=%s (expected: the cold teardown "
           "terminated its group; a submit that still works means the KMD rebuilt a group on the same context)", Round,
           OldOk ? "ok" : "failed", (unsigned long long)OldFence, OldInvalid,
           OldInvalid ? ((OldOk ? "fence saturated" : Why)) : "reused");
      // 拆旧：旧设备已经失效，上下文与同步对象照样要放
      {
        D3DKMT_DESTROYCONTEXT              Dc;
        D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;

        memset(&Dc, 0, sizeof(Dc));
        Dc.hContext = S->C[0].hContext;
        Nt = D3DKMTDestroyContext(&Dc);
        if (Nt != 0) {
          Info(KS_N_PC, "step=cold_destroy old_context=0x%X nt=%s note=INFO: the cold teardown already terminated its group",
               S->C[0].hContext, Ktx(Nt));
        }
        memset(&Ds, 0, sizeof(Ds));
        Ds.hSyncObject = S->C[0].hFence;
        (VOID)D3DKMTDestroySynchronizationObject(&Ds);
        // 已释放：清掉共享链上的句柄，免得收尾的 Teardown 再放一次（第二次回 INVALID_HANDLE，会多记两条 FAIL）
        S->C[0].hContext = 0;
        S->C[0].hFence = 0;
        S->C[0].FenceCpu = NULL;
      }
      // 新建设备与整条提交链：旧设备进入错误状态，不能复用（提交只登记、不执行）。建立写入计数基线后再提交。
      memset(&Cc, 0, sizeof(Cc));
      NewOk = PcColdChainOpen(S, &Cc, Why, sizeof(Why));
      if (!NewOk) {
        PcNote(Note, sizeof(Note), "new_device_chain");
        Ok = 0;
        Info(KS_N_PC, "step=cold_new_device round=%u result=failed note=%s", Round, Why);
      } else {
        NewOk = PcColdChainRun(&Cc, g_timeoutMs, Why, sizeof(Why));
        if (!NewOk) {
          PcNote(Note, sizeof(Note), "new_device_submit");
          Ok = 0;
        }
        Info(KS_N_PC, "step=cold_new_device round=%u result=%s baseline=%llu data=%llu completed=%llu cs_va=0x%llX data_va=0x%llX "
             "note=%s", Round, NewOk ? "ok" : "failed", (unsigned long long)Cc.Baseline, (unsigned long long)Cc.Data,
             (unsigned long long)Cc.Completed, (unsigned long long)Cc.Va[0], (unsigned long long)Cc.Va[1],
             NewOk ? "new device, whole submit chain, data == baseline + 1 and fence == 1" : Why);
        ColdData = Cc.Data;                        // 新链的写入计数（收场放在查计数之后）
      }
    } else {
      if (Out.GroupsTerminated != 0) {
        PcNote(Note, sizeof(Note), "groups_terminated");
        Ok = 0;
      }
      if (Out.GroupsSuspended < 1) {
        PcNote(Note, sizeof(Note), "groups_not_suspended"); // 提交线程的组应在槽上，0 说明组没被保留
        Ok = 0;
      }
      // 收尾：暂停提交线程，等它已发的序号全部完成，再读数据页
      if (!PcQuiesce(&P, g_timeoutMs + KS_PC_OLDCTX_MS)) {
        PcNote(Note, sizeof(Note), "submitter_did_not_stop");
        Ok = 0;
      }
      EnterCriticalSection(&P.Lock);
      Pre = P.Target;
      LeaveCriticalSection(&P.Lock);
      Reached = PcWait(P.hDevice, P.hFence, Pre, g_timeoutMs);
      if (Reached == 1) {
        EnterCriticalSection(&P.Lock);
        P.Completed = (ULONG)Pre;
        LeaveCriticalSection(&P.Lock);
      } else {
        PcNote(Note, sizeof(Note), "issued_seq_not_completed");
        Ok = 0;
      }
    }

    // 冷模式：旧设备在报了冷丢失故障之后进入错误状态，它的分配不再读得到；写入与完成计数改在新链上核
    // （PcColdChainRun 已经核过 data == baseline + 1）。温模式照旧读旧链的数据页。
    if (g_pcCold) {
      Data = ColdData;
    } else if (!PcReadData(S, &Data)) {
      PcNote(Note, sizeof(Note), "data_read");
      Ok = 0;
    }
    hProbe = (g_pcCold && Cc.hDevice != 0) ? Cc.hDevice : S->hDevice;
    if (!CountersSnap(S->hAdapter, hProbe, &Cnt, &Nt, &St) || Nt != 0 || St != 0) {
      PcNote(Note, sizeof(Note), "device_removed");
      Alive = 0;
    } else {
      Alive = 1;
    }
    // 每轮结束后再查一次 GPU 信息。温重启恢复的引擎状态不对时这个查询回 0xC0000184，Vulkan 与 D3D 随后
    // 都建不出设备——循环本身"成功"也不算过。判据与 SMOKE-03 的 step=gpu_info 相同：取到且两个字段非 0。
    {
      struct rkgpu_panthor_gpu_info Gi;

      if (!QueryGpuInfo(S->hAdapter, hProbe, &Gi, &Nt, &St) || Gi.shader_present == 0 || Gi.tiler_present == 0) {
        Info(KS_N_PC, "step=dev_query_after_resume round=%u code=0xC00 nt=%s esc_status=0x%08lX note=DEV_QUERY(GPU_INFO) failed "
             "after the cycle; the KMD refused the engine entry, see its escape refusal line for the reason", Round, Ktx(Nt),
             (unsigned long)(ULONG)St);
        PcNote(Note, sizeof(Note), "dev_query_after_resume");
        Ok = 0;
      }
    }
    EnterCriticalSection(&P.Lock);
    if (P.Errors != Err0 && !g_pcCold) {
      PcNote(Note, sizeof(Note), "submit_failed");
      Ok = 0;
    }
    if (P.NonMono != 0) {
      PcNote(Note, sizeof(Note), "seq_went_back");
      Ok = 0;
    }
    if (!g_pcCold && Data != P.Completed) {
      PcNote(Note, sizeof(Note), "data_mismatch");
      Ok = 0;
    }
    if (!g_pcCold && P.Err[0] != '\0' && strstr(Note, "submit_failed") != NULL) {
      PcNote(Note, sizeof(Note), P.Err);               // 提交线程记下的第一次失败原因
    }
    Elapsed = GetTickCount64() - TStart;
    Say("TEST powercycle %u %s mode=%s seq=%llu completed=%llu data=%llu groups=%u/%u status=0x%08lX step=%u hw=%u/%u "
        "alive=%d errors=%u nonmono=%u ms=%llu%s%s", Round, Ok ? "PASS" : "FAIL", g_pcCold ? "cold" : "warm",
        (unsigned long long)P.Target, (unsigned long long)P.Completed, (unsigned long long)Data, Out.GroupsSuspended,
        Out.GroupsTerminated, (unsigned long)(ULONG)Out.Result.Status, Out.Result.Step, Out.HwStateAfterSuspend,
        Out.HwStateAfterResume, Alive, P.Errors, P.NonMono, (unsigned long long)Elapsed,
        Note[0] != '\0' ? " note=" : "", Note);
    LeaveCriticalSection(&P.Lock);
    if (g_pcCold && Cc.hDevice != 0) {
      PcColdChainClose(S, &Cc, Round);                 // 判据已取完，按相反顺序拆新链
      memset(&Cc, 0, sizeof(Cc));
    }
    InterlockedExchange(&P.Pause, 0);                  // 下一轮之前放行提交线程（数据页已读完）
    if (Ok) {
      g_pcPass++;
    } else {
      g_pcFail++;
    }
  }

  InterlockedExchange(&P.Stop, 1);
  WaitForSingleObject(Th, g_timeoutMs + KS_PC_WAIT_MS);
  CloseHandle(Th);
  DeleteCriticalSection(&P.Lock);
  Info(KS_N_PC, "step=powercycle_end rounds=%d pass=%d fail=%d note=the chain tears the device down below (allocations, device; "
       "warm mode also its contexts and fences)", g_pcRounds, g_pcPass, g_pcFail);
  return 1;
}

// ---- 空闲间隔（-IdleGap <ms> [-Rounds N]） ----------------------------------------------------------------------------
// 用途：给整个 GPU 的运行时电源（驱动自管时空闲 200 ms 后温断电，作业到达时温重启）造出"一个作业，再空闲 <ms> 毫秒"的
// 节奏。每轮在上下文 0 上交一条现有的 24 B 命令流（CS 页里预写的 MOVE48 r0,D; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2，每条
// 完成数据页 [D] 加 1），等它完成，核数据页 == 已完成的作业数、完成序号不回退，再睡 <ms> 毫秒。提交与等待按本次链的
// 路径走（LpSubmit / LpWaitAsync：硬件调度打开时经硬件队列与进度栅栏，否则 SubmitCommand 加监视栅栏），作业的序号
// 就是轮次。wait_ms 是这一轮的作业从提交到完成的毫秒数：空闲够长时 GPU 已断电，这一项包含温重启的耗时。
// 是否断电、何时断电由内核日志判（本工具不读驱动状态）。不绘制，只写控制台。
// 输出：每轮一行 `TEST idlegap <i> PASS|FAIL seq=<n> data=<n> wait_ms=<n> errors=<n>`（seq 是等待之后读回的完成序号，
// errors 是到这一轮为止判为 FAIL 的轮数，累计；FAIL 行另带 note=，逗号分隔写出各个原因）；末行 `RESULT pass=<p> fail=<f> exit=<e>`。
#define KS_IG_MIN_MS         1u      // -IdleGap 的下限
#define KS_IG_MAX_MS         10000u  // -IdleGap 的上限：10 轮 × 10 s 仍在几分钟之内
#define KS_IG_DEFAULT_ROUNDS 10u     // 不给 -Rounds 时的轮数

// -IdleGap 的主循环。返回 1 = 跑完全部轮次（每轮的 PASS/FAIL 在 g_igPass/g_igFail）
static int
IdleGapRun (SMOKE *S)
{
  unsigned      Rounds = g_vrRoundsGiven ? (unsigned)g_vrRounds : KS_IG_DEFAULT_ROUNDS;
  unsigned      Round;
  ULONG         Errors = 0;
  ULONG         Completed = 0;
  UINT64        Last = 0;
  UINT64        Now;
  UINT64        Data;
  LARGE_INTEGER F, T0, T1;
  char          Note[160];
  char          Why[96];

  QueryPerformanceFrequency(&F);
  Info(KS_N_IDLEGAP, "step=idlegap_begin rounds=%u idle_ms=%lu path=%s api=%s cs_va=0x%llX data_va=0x%llX timeout_ms=%lu "
       "note=one job per round on context 0 (each completion adds 1 to [D]), then %lu ms idle; the kernel log tells whether "
       "the GPU powered off in the gap", Rounds, (unsigned long)g_igMs, ChainPathName(S->HwqPath), LpSubmitApi(S),
       (unsigned long long)S->C[0].CsVa, (unsigned long long)S->C[0].DataVa, (unsigned long)g_timeoutMs,
       (unsigned long)g_igMs);
  for (Round = 1; Round <= Rounds; Round++) {
    HANDLE   Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    NTSTATUS Nt;
    DWORD    Wr = WAIT_FAILED;
    int      Ok = 1;
    unsigned long WaitMs;

    Note[0] = '\0';
    QueryPerformanceCounter(&T0);
    if (Ev == NULL) {
      snprintf(Why, sizeof(Why), "create_event gle=%lu", GetLastError());
      PcNote(Note, sizeof(Note), Why);
      Ok = 0;
    } else if ((Nt = LpSubmit(S, 0, S->C[0].CsVa, KS_CS_WORDS * 8u, (UINT64)Round)) != 0) {
      snprintf(Why, sizeof(Why), "submit api=%s nt=0x%08lX", LpSubmitApi(S), (unsigned long)(ULONG)Nt);
      PcNote(Note, sizeof(Note), Why);
      Ok = 0;
    } else if ((Nt = LpWaitAsync(S, 0, (UINT64)Round, Ev)) != 0) {
      snprintf(Why, sizeof(Why), "wait_from_cpu nt=0x%08lX", (unsigned long)(ULONG)Nt);
      PcNote(Note, sizeof(Note), Why);
      Ok = 0;
    } else {
      Wr = WaitForSingleObject(Ev, g_timeoutMs);
      if (Wr == WAIT_OBJECT_0) {
        Completed++;
      } else {
        snprintf(Why, sizeof(Why), "fence_timeout value=%u waited_ms=%lu", Round, (unsigned long)g_timeoutMs);
        PcNote(Note, sizeof(Note), Why);
        Ok = 0;
      }
    }
    QueryPerformanceCounter(&T1);
    WaitMs = (unsigned long)(LpMs(T0, T1, F) + 0.5);
    if (Ev != NULL && (Wr == WAIT_OBJECT_0 || Wr == WAIT_FAILED)) {
      CloseHandle(Ev);                                  // 超时那次内核的异步等待还挂着事件，不关（PcWait 同法）
    }
    Now = ReadFenceCpu(WaitCpuOf(S, 0));
    if (Now < Last) {
      snprintf(Why, sizeof(Why), "seq_went_back from=%llu to=%llu", (unsigned long long)Last, (unsigned long long)Now);
      PcNote(Note, sizeof(Note), Why);
      Ok = 0;
    } else {
      Last = Now;
    }
    if (!PcReadData(S, &Data)) {
      PcNote(Note, sizeof(Note), "data_read");
      Ok = 0;
    } else if (Data != (UINT64)Completed) {
      snprintf(Why, sizeof(Why), "data_mismatch want=%lu", (unsigned long)Completed);
      PcNote(Note, sizeof(Note), Why);
      Ok = 0;
    }
    if (!Ok) {
      Errors++;
      g_igFail++;
    } else {
      g_igPass++;
    }
    Say("TEST idlegap %u %s seq=%llu data=%llu wait_ms=%lu errors=%lu%s%s", Round, Ok ? "PASS" : "FAIL",
        (unsigned long long)Now, (unsigned long long)Data, WaitMs, (unsigned long)Errors,
        Note[0] != '\0' ? " note=" : "", Note);
    Sleep(g_igMs);
  }
  Info(KS_N_IDLEGAP, "step=idlegap_end rounds=%u pass=%d fail=%d", Rounds, g_igPass, g_igFail);
  return 1;
}

// 两个硬件队列各提交 N 条流。普通模式轮转提交；-prio 先交 LOW 的等待流，再交 HIGH 的正常流，
// HIGH 必须在放行 LOW 之前完成。随后等待两个进度栅栏并读回各自计数，全程离屏。
static int
HwQueueRun (SMOKE *S)
{
  unsigned K = S->K, N = S->N, Ki, Ni, I, FO = 0, DO = 0;
  int      Stop = 0, HighFirst = -1;

  if (g_hwPrio) {                                       // LOW：等数据页末行的 1，再对自己的计数加一；HIGH：直接加一
    uint64_t CsPage[KS_PAGE / 8u];
    void    *Cpu = NULL;

    memset(CsPage, 0, sizeof(CsPage));
    for (Ki = 0; Ki < K; Ki++) {
      uint64_t *W = &CsPage[Ki * (KS_CTX_STRIDE / 8u)];

      if (Ki == 0) {
        W[0] = CsMove48(KS_REG_ADDR, S->DataWriteVa + KS_REL_OFF);
        W[1] = CsMove48(KS_REG_VAL, 1ull);
        W[2] = CsSyncWait64Ge(KS_REG_ADDR, KS_REG_VAL);
        CsBuild(&W[3], S->C[Ki].DataVa);
        S->C[Ki].CsVa = S->A[0].Va + (uint64_t)Ki * KS_CTX_STRIDE;
        Info(KS_N_HWQ, "step=hwqueue_layout ctx=%u priority=LOW cs_va=0x%llX stream=\"SYNC_WAIT64 release>=1; SYNC_ADD64 "
             "[D]+=1\" release_va=0x%llX", Ki, (unsigned long long)S->C[Ki].CsVa,
             (unsigned long long)(S->DataWriteVa + KS_REL_OFF));
      } else {
        CsBuild(W, S->C[Ki].DataVa);
        Info(KS_N_HWQ, "step=hwqueue_layout ctx=%u priority=HIGH cs_va=0x%llX stream=\"SYNC_ADD64 [D+64]+=1\"",
             Ki, (unsigned long long)S->C[Ki].CsVa);
      }
    }
    if (!LockRw(S, 0, 1, CsPage, KS_PAGE / 8u, NULL, &Cpu)) {
      goto Verify;
    }
  }

  // -prio 的顺序是 LOW×N → HIGH×N；普通模式按轮次在两个队列间轮转。
  for (I = 0; I < K * N && !Stop; I++) {
    D3DKMT_SUBMITCOMMANDTOHWQUEUE Sc;
    RKG_SUB_PRIV                  Sp;
    uint32_t                      Bytes;
    NTSTATUS                      Nt;

    if (g_hwPrio) {
      Ki = I / N;
      Ni = I % N + 1u;
    } else {
      Ki = I % K;
      Ni = I / K + 1u;
    }
    Bytes = (g_hwPrio && Ki == 0) ? 6u * 8u : KS_CS_WORDS * 8u;
    SubPrivFill(&Sp, S->C[Ki].CsVa, Bytes);
    memset(&Sc, 0, sizeof(Sc));
    Sc.hHwQueue = S->C[Ki].hHwQueue;
    Sc.HwQueueProgressFenceId = Ni;
    Sc.CommandBuffer = S->C[Ki].CsVa;
    Sc.CommandLength = Bytes;
    Sc.pPrivateDriverData = &Sp;
    Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
    Nt = D3DKMTSubmitCommandToHwQueue(&Sc);
    if (Nt != 0) {
      Fail(KS_N_SUBMIT, "step=submit_to_hwqueue ctx=%u i=%u hhwqueue=0x%X commands=0x%llX length=%u progress=%llu nt=%s",
           Ki, Ni, Sc.hHwQueue, (unsigned long long)Sc.CommandBuffer, Sc.CommandLength,
           (unsigned long long)Sc.HwQueueProgressFenceId, Ktx(Nt));
      Stop = 1;
      break;
    }
    S->C[Ki].SubmitsOk++;
    S->C[Ki].FenceTarget = Ni;
    Info(KS_N_SUBMIT, "step=submit_to_hwqueue ctx=%u i=%u hhwqueue=0x%X commands=0x%llX length=%u progress=%llu nt=%s",
         Ki, Ni, Sc.hHwQueue, (unsigned long long)Sc.CommandBuffer, Sc.CommandLength,
         (unsigned long long)Sc.HwQueueProgressFenceId, Ktx(Nt));
  }

  if (g_hwPrio) {
    UINT64 LowNow, HighNow;
    DWORD  Ms = 0;
    int    W = 0;

    if (S->C[1].FenceTarget == N) {
      DWORD Cap = (g_timeoutMs < 2000u) ? g_timeoutMs : 2000u;
      W = WaitFence(KS_N_WAIT, "wait_high_before_release", S->hDevice, S->C[1].hFence, N, Cap, &Ms);
    }
    LowNow = ReadFenceCpu(S->C[0].FenceCpu);
    HighNow = ReadFenceCpu(S->C[1].FenceCpu);
    HighFirst = (HighNow >= N && LowNow < N) ? 1 : 0;
    if (HighFirst) {
      Pass(KS_N_HWQ, "step=priority_order high_first=1 low_fence=%llu high_fence=%llu wait_ms=%lu note=HIGH completed before "
           "the LOW wait was released", (unsigned long long)LowNow, (unsigned long long)HighNow, (unsigned long)Ms);
    } else {
      Fail(KS_N_HWQ, "step=priority_order high_first=0 low_fence=%llu high_fence=%llu wait_result=%d wait_ms=%lu note=HIGH did "
           "not finish before LOW; releasing LOW now so both queues can drain", (unsigned long long)LowNow,
           (unsigned long long)HighNow, W, (unsigned long)Ms);
    }
    {
      NTSTATUS Nt = RelWrite(S, 1);
      if (Nt != 0) {
        Fail(KS_N_HWQ, "step=priority_release value=1 nt=%s", Ktx(Nt));
      } else {
        Info(KS_N_HWQ, "step=priority_release value=1 nt=%s note=the LOW wait is released; both queues can finish", Ktx(Nt));
      }
    }
  }

Verify:
  for (Ki = 0; Ki < K; Ki++) {
    UINT64 Target = S->C[Ki].FenceTarget;
    UINT64 Now = ReadFenceCpu(S->C[Ki].FenceCpu);
    DWORD  Ms = 0;
    int    W;

    if (Target == 0) {
      Info(KS_N_WAIT, "step=wait_hwqueue ctx=%u note=no command was accepted for this queue", Ki);
      continue;
    }
    W = WaitFence(KS_N_WAIT, "wait_hwqueue", S->hDevice, S->C[Ki].hFence, Target, g_timeoutMs, &Ms);
    Now = ReadFenceCpu(S->C[Ki].FenceCpu);
    if (W > 0 && Now == Target) {
      Pass(KS_N_WAIT, "step=wait_hwqueue ctx=%u value=%llu fence_now=%llu ms=%lu", Ki, (unsigned long long)Target,
           (unsigned long long)Now, (unsigned long)Ms);
    } else {
      Fail(KS_N_WAIT, "step=wait_hwqueue ctx=%u value=%llu fence_now=0x%llX wait_result=%d ms=%lu", Ki,
           (unsigned long long)Target, (unsigned long long)Now, W, (unsigned long)Ms);
    }
    S->C[Ki].WaitOk = (W > 0 && Now == Target && Target == N);
  }
  {
    uint64_t Page[KS_PAGE / 8u];
    void    *Cpu = NULL;

    if (LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
      for (Ki = 0; Ki < K; Ki++) {
        UINT64 D0 = Page[Ki * (KS_CTX_STRIDE / 8u)];
        UINT64 D8 = Page[Ki * (KS_CTX_STRIDE / 8u) + 1];

        S->C[Ki].DataOk = (D0 == N && (D8 & 0xFFFFFFFFull) == 0);
        if (S->C[Ki].DataOk) {
          Pass(KS_N_VERIFY, "step=verify_hwqueue ctx=%u data0=%llu data8=0x%llX expect=%u match=1", Ki,
               (unsigned long long)D0, (unsigned long long)D8, N);
        } else {
          Fail(KS_N_VERIFY, "step=verify_hwqueue ctx=%u data0=%llu data8=0x%llX expect=%u match=0", Ki,
               (unsigned long long)D0, (unsigned long long)D8, N);
        }
      }
    }
  }
  for (Ki = 0; Ki < K; Ki++) {
    FO += (S->C[Ki].WaitOk != 0);
    DO += (S->C[Ki].DataOk != 0);
  }
  if (FO == K && DO == K && (!g_hwPrio || HighFirst == 1)) {
    Pass(KS_N_HWQ, "step=hwqueue_summary queues=%u submits_per_queue=%u fences_ok=%u data_ok=%u priority_order=%s", K, N, FO, DO,
         g_hwPrio ? "high_first" : "not_requested");
  } else {
    Fail(KS_N_HWQ, "step=hwqueue_summary queues=%u submits_per_queue=%u fences_ok=%u data_ok=%u priority_order=%s", K, N, FO, DO,
         g_hwPrio ? (HighFirst == 1 ? "high_first" : "not_high_first") : "not_requested");
  }
  return (g_fail == 0);
}

// 返回 1 = 链（或 DryRun 段）走完无 FAIL；0 = 有 FAIL 或别人的适配器上提前停（已拆除）
static int
RunSmoke (SMOKE *S)
{
  NTSTATUS Nt;
  UINT64   MaxFence = 0;
  DWORD    Ms;
  int      I, W, Ok = 0;
  unsigned K = S->K, N = S->N, Ki, Ni;

  if (g_busyMs != 0) {                                 // 忙流轮数（-Duration 按秒折、+1 覆盖边界轮；墙钟 ≈ S 秒）与 CS 页大小
    N = (g_durationS != 0) ? (unsigned)((g_durationS * 1000u + g_busyMs - 1u) / g_busyMs) + 1u : N;
    S->N = N;                                          // 拆除的补放行值（Teardown 读 S->N）要跟实际轮数走，否则 -Duration 时放不开
    g_csBytes = (unsigned)(((K * (unsigned long long)N * KS_CTX_STRIDE) + KS_PAGE - 1u) / KS_PAGE * KS_PAGE);
    if ((unsigned long long)K * N > 131072u) {
      Fail(KS_N_LOCK, "step=busy_slots slots=%llu cap=131072 note=raise -BusyMs or lower -Duration/-Contexts", K * (unsigned long long)N);
      return 0;
    }
  }

  // 1. 打开适配器
  {
    D3DKMT_OPENADAPTERFROMLUID O;

    memset(&O, 0, sizeof(O));
    O.AdapterLuid = S->Luid;
    Nt = D3DKMTOpenAdapterFromLuid(&O);
    if (Nt != 0) {
      Fail(KS_N_OPEN, "step=open_adapter luid=%s nt=%s", LuidStr(S->Luid), Ktx(Nt));
      return 0;
    }
    S->hAdapter = O.hAdapter;
    Pass(KS_N_OPEN, "step=open_adapter luid=%s hadapter=0x%X nt=%s", LuidStr(S->Luid), S->hAdapter, Ktx(Nt));
  }

  // 2. 设备
  {
    D3DKMT_CREATEDEVICE Cd;

    memset(&Cd, 0, sizeof(Cd));
    Cd.hAdapter = S->hAdapter;
    Nt = D3DKMTCreateDevice(&Cd);
    if (Nt != 0) {
      Fail(KS_N_DEVICE, "step=create_device nt=%s", Ktx(Nt));
      goto Out;
    }
    S->hDevice = Cd.hDevice;
    Pass(KS_N_DEVICE, "step=create_device hdevice=0x%X nt=%s", S->hDevice, Ktx(Nt));
    if (g_fatalPreempt) {                              // 肇事上下文 0 的设备（CtxDevice）：杀组上报后被置错的只是它
      memset(&Cd, 0, sizeof(Cd));
      Cd.hAdapter = S->hAdapter;
      Nt = D3DKMTCreateDevice(&Cd);
      if (Nt != 0) {
        Fail(KS_N_DEVICE, "step=create_device which=culprit nt=%s", Ktx(Nt));
        goto Out;
      }
      S->hDevice2 = Cd.hDevice;
      Pass(KS_N_DEVICE, "step=create_device which=culprit hdevice=0x%X nt=%s note=context 0 (the CS fatal) runs on this device "
           "only", S->hDevice2, Ktx(Nt));
    }
  }

  // 先读系统能力。-hwqueue 用它决定跳过还是故障；缺省各模式用它定本次建上下文、提交与等待走硬件队列
  // 还是不带硬件队列的软件链。两条路都要读，所以这一块不再只对 -hwqueue 执行。查询失败时 -hwqueue 记 FAIL（查不到不等于
  // 关着），缺省各模式按软件链走（与改前逐字相同）。
  {
    D3DKMT_WDDM_2_7_CAPS Caps;
    NTSTATUS              QNt;

    memset(&Caps, 0, sizeof(Caps));
    QNt = Qai(S->hAdapter, KMTQAITYPE_WDDM_2_7_CAPS, &Caps, sizeof(Caps));
    S->HwqCapsOk = (QNt == 0) ? 1 : 0;
    if (S->HwqCapsOk) {
      S->HwqCapsRaw = (unsigned long)Caps.Value;
    }
    if (g_hwQueue) {
      if (!S->HwqCapsOk) {
        Info(KS_N_HWQ, "step=hwqueue_caps nt=%s note=the caps query failed; a missing answer cannot prove HwSchEnabled=0, "
             "so this mode is not skipped", Ktx(QNt));
      } else {
        Info(KS_N_HWQ, "step=hwqueue_caps HwSchSupported=%u HwSchEnabled=%u HwSchEnabledByDefault=%u raw=0x%08lX",
             (unsigned)Caps.HwSchSupported, (unsigned)Caps.HwSchEnabled, (unsigned)Caps.HwSchEnabledByDefault,
             (unsigned long)Caps.Value);
      }
      switch (HwqGateRaw(S->HwqCapsOk, S->HwqCapsRaw, 0, (unsigned long)QNt, 0)) {
      case HWQ_GATE_SKIP:
        HwqSkip("D3DKMTQueryAdapterInfo(WDDM_2_7_CAPS)", (NTSTATUS)0xC00000BBL);
        goto Out;
      case HWQ_GATE_FAIL:
        Fail(KS_N_HWQ, "step=hwqueue_gate stage=caps nt=%s reason=the WDDM_2_7_CAPS query failed, so HwSchEnabled=0 cannot be "
             "proven; recorded as FAIL instead of a skip (only a successful answer with HwSchSupported=0 or HwSchEnabled=0 skips)",
             Ktx(QNt));
        goto Out;
      default:
        break;
      }
    } else {
      S->HwqPath = ChainPath(S->HwqCapsOk, S->HwqCapsRaw);
      if (S->HwqCapsOk) {
        // note 按实际选中的路径分别写：caps_ok=1 有两个取值，共用一份门开的说明会让 path=software 那行自相矛盾
        if (S->HwqPath == KS_PATH_HWQUEUE) {
          Info(KS_N_CONTEXT, "step=chain_path path=hwqueue caps_ok=1 HwSchSupported=%u HwSchEnabled=%u HwSchEnabledByDefault=%u "
               "raw=0x%08lX note=HwSchEnabled=1 means the OS opened hardware scheduling for this adapter, so the contexts carry "
               "HwQueueSupported and the work goes through hardware queues and their progress fences",
               (unsigned)Caps.HwSchSupported, (unsigned)Caps.HwSchEnabled, (unsigned)Caps.HwSchEnabledByDefault,
               (unsigned long)Caps.Value);
        } else {
          Info(KS_N_CONTEXT, "step=chain_path path=software caps_ok=1 HwSchSupported=%u HwSchEnabled=%u HwSchEnabledByDefault=%u "
               "raw=0x%08lX note=the OS has not opened hardware scheduling for this adapter (HwSchEnabled=0, or HwSchSupported=0), "
               "so the software chain is kept unchanged: the contexts carry no HwQueueSupported, D3DKMTSubmitCommand submits and "
               "the per-context monitor fence is waited",
               (unsigned)Caps.HwSchSupported, (unsigned)Caps.HwSchEnabled, (unsigned)Caps.HwSchEnabledByDefault,
               (unsigned long)Caps.Value);
        }
      } else {
        Info(KS_N_CONTEXT, "step=chain_path path=software caps_ok=0 nt=%s note=the WDDM_2_7_CAPS query failed, so "
             "HwSchEnabled=1 cannot be proven; the software chain is kept unchanged (a context without HwQueueSupported is "
             "refused by the OS when the node declares context scheduling)", Ktx(QNt));
      }
    }
  }

  // 3. GPU_INFO（Escape 0xC00；UMDRIVERPRIVATE 在 WDDM 2.6 下拿不到入参头，见 driver/qai.c）+ 0xE01 前快照。
  //    只对本驱动发私有 Escape；取不到 GPU_INFO 就退回板上常量（INFO，不判）
  S->ShaderPresent = KS_SHADER_PRESENT_BOARD;
  S->TilerPresent = KS_TILER_PRESENT_BOARD;
  if (S->Ours) {
    struct rkgpu_panthor_gpu_info Gi;
    int32_t                       St = 0;

    if (QueryGpuInfo(S->hAdapter, S->hDevice, &Gi, &Nt, &St) && Gi.shader_present != 0 && Gi.tiler_present != 0) {
      S->ShaderPresent = Gi.shader_present;
      S->TilerPresent = Gi.tiler_present;
      Pass(KS_N_QUERY, "step=gpu_info code=0xC00 nt=%s esc_status=0x%08lX gpu_id=0x%08X shader_present=0x%llX tiler_present=0x%llX "
           "l2_present=0x%llX as_present=0x%X coherency=%u", Ktx(Nt), (unsigned long)(ULONG)St, Gi.gpu_id,
           (unsigned long long)Gi.shader_present, (unsigned long long)Gi.tiler_present, (unsigned long long)Gi.l2_present,
           Gi.as_present, Gi.selected_coherency);
    } else {
      Info(KS_N_QUERY, "step=gpu_info code=0xC00 nt=%s esc_status=0x%08lX note=DEV_QUERY(GPU_INFO) failed; falling back to the board "
           "constants shader_present=0x%llX tiler_present=0x%llX (design/03-board-reference.md:12)", Ktx(Nt), (unsigned long)(ULONG)St,
           (unsigned long long)S->ShaderPresent, (unsigned long long)S->TilerPresent);
    }
    if (CountersSnap(S->hAdapter, S->hDevice, &S->Before, &Nt, &St)) {
      S->HaveBefore = 1;
      Pass(KS_N_QUERY, "step=counters_before code=0xE01 nt=%s abi=%u size=%u ddi{create_context=%u submit_virtual=%u} "
           "notify_interrupt=%u", Ktx(Nt), S->Before.abi, S->Before.size, S->Before.ddi[RKGPU_DIAG_DDI_CREATECONTEXT],
           S->Before.ddi[RKGPU_DIAG_DDI_SUBMITCOMMANDVIRTUAL], S->Before.notify_interrupt);
    } else {
      Info(KS_N_QUERY, "step=counters_before code=0xE01 nt=%s esc_status=0x%08lX note=0xE01 snapshot failed; no delta at the end",
           Ktx(Nt), (unsigned long)(ULONG)St);
    }
    {
      struct rkgpu_panthor_csif_info Ci;               // cs_slot_count = 每组 CS 槽数上限（-Queues 的拒收边界，G610 非 8）
      if (QueryCsif(S->hAdapter, S->hDevice, &Ci, &Nt, &St)) {
        Pass(KS_N_QUERY, "step=csif_info code=0xC00 nt=%s esc_status=0x%08lX csg_slots=%u cs_slots=%u regs=%u scoreboards=%u "
             "unpreserved=%u note=cs_slots caps -Queues (the KMD must refuse QueueCount above it, group.c:1133)", Ktx(Nt),
             (unsigned long)(ULONG)St, Ci.csg_slot_count, Ci.cs_slot_count, Ci.cs_reg_count, Ci.scoreboard_slot_count,
             Ci.unpreserved_cs_reg_count);
      } else {
        Info(KS_N_QUERY, "step=csif_info code=0xC00 nt=%s esc_status=0x%08lX note=CSIF_INFO failed; the -Queues refusal "
             "boundary is not visible from user mode (read the KMD engine-start CSIF log instead)", Ktx(Nt),
             (unsigned long)(ULONG)St);
      }
    }
  } else {
    Info(KS_N_QUERY, "step=gpu_info skip=foreign note=no private escapes to a foreign KMD");
  }

  // 4. 分页队列（Map/MakeResident 的同步对象）
  {
    D3DKMT_CREATEPAGINGQUEUE Pq;

    memset(&Pq, 0, sizeof(Pq));
    Pq.hDevice = S->hDevice;
    Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
    Pq.PhysicalAdapterIndex = 0;
    Nt = D3DKMTCreatePagingQueue(&Pq);
    if (Nt != 0) {
      Fail(KS_N_PQUEUE, "step=create_paging_queue nt=%s", Ktx(Nt));
      goto Out;
    }
    S->hQueue = Pq.hPagingQueue;
    S->hQueueSync = Pq.hSyncObject;
    S->QueueFenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;
    Pass(KS_N_PQUEUE, "step=create_paging_queue hqueue=0x%X hsync=0x%X cpu_fence=%llu nt=%s", S->hQueue, S->hQueueSync,
         (unsigned long long)ReadFenceCpu(S->QueueFenceCpu), Ktx(Nt));
  }

  // 5. 两个分配（-MapAt 时第 3 个，2 页），私有数据 = RKG_ALLOC_PRIV2（共享头 §13）。CS 页 Flags 0（可缓存）；数据页
  //    F_UNCACHED（18c §8.1 #4）；mapat 分组同数据页（它就是这次链的数据页）
  {
    int NA = g_mapAt ? 3 : 2;

    for (I = 0; I < NA; I++) {
      D3DKMT_CREATEALLOCATION Ca;
      D3DDDI_ALLOCATIONINFO2  Ai;
      uint32_t                 Sz = (I == 0) ? g_csBytes : ((I == 2) ? 2u * KS_PAGE : KS_PAGE);

      AllocPrivFill(&S->A[I].Priv, S->A[I].PrivFlags, (unsigned)I, Sz);
      memset(&Ai, 0, sizeof(Ai));
      Ai.pPrivateDriverData = &S->A[I].Priv;
      Ai.PrivateDriverDataSize = (UINT)sizeof(S->A[I].Priv);
      memset(&Ca, 0, sizeof(Ca));
      Ca.hDevice = S->hDevice;
      Ca.NumAllocations = 1;
      Ca.pAllocationInfo2 = &Ai;
      Nt = D3DKMTCreateAllocation2(&Ca);
      if (Nt != 0 || Ai.hAllocation == 0) {
        if (S->Ours) {
          Fail(KS_N_ALLOC, "step=create_allocation alloc=%s size=%u priv_size=%u priv_flags=0x%04X nt=%s halloc=0x%X", S->A[I].Name,
               Sz, (unsigned)sizeof(S->A[I].Priv), S->A[I].Priv.Base.Flags, Ktx(Nt), Ai.hAllocation);
        } else {
          Info(KS_N_ALLOC, "step=create_allocation alloc=%s nt=%s note=foreign KMD refused RKG_ALLOC_PRIV2 as expected; stopping "
               "(nothing is submitted to a foreign adapter)", S->A[I].Name, Ktx(Nt));
        }
        goto Out;
      }
      S->A[I].h = Ai.hAllocation;
      Pass(KS_N_ALLOC, "step=create_allocation alloc=%s size=%u priv_size=%u priv_flags=0x%04X halloc=0x%X nt=%s", S->A[I].Name, Sz,
           (unsigned)sizeof(S->A[I].Priv), S->A[I].Priv.Base.Flags, S->A[I].h, Ktx(Nt));
      if (!S->Ours) {
        Info(KS_N_ALLOC, "step=foreign_stop note=foreign adapter accepted the allocation; stopping here anyway (no context / "
             "submission on a foreign KMD)");
        goto Out;
      }
    }
  }

  // 6. 映射：BaseAddress = 0 让 VidMm 选（板上缺省落 0x10000 起），打印并核 < 1 GiB（VidMm 才会建出预留区所在的
  //    level-1 表）。CS 页 Write|Execute、DriverProtection 0；数据页 Write、不可执行、UNCACHED|NOEXEC（数据页同做法）
  for (I = 0; I < 2; I++) {
    D3DDDI_MAPGPUVIRTUALADDRESS M;

    memset(&M, 0, sizeof(M));
    M.hPagingQueue = S->hQueue;
    M.BaseAddress = 0;
    M.hAllocation = S->A[I].h;
    M.OffsetInPages = 0;
    M.SizeInPages = (I == 0) ? g_csBytes / KS_PAGE : 1u;
    M.Protection.Write = 1;
    M.Protection.Execute = (S->A[I].DrvProt & RKG_PROT_NOEXEC) ? 0u : 1u;   // 通用位与 RKG_PROT_* 同向（kmtprobe 同）
    M.DriverProtection = S->A[I].DrvProt;
    Nt = D3DKMTMapGpuVirtualAddress(&M);
    if (!KtOk(Nt) || M.VirtualAddress == 0) {
      Fail(KS_N_MAP, "step=map_gpu_va alloc=%s pages=1 protection=0x%llX drvprot=0x%llX nt=%s va=0x%llX", S->A[I].Name,
           (unsigned long long)M.Protection.Value, (unsigned long long)M.DriverProtection, Ktx(Nt),
           (unsigned long long)M.VirtualAddress);
      goto Out;
    }
    S->A[I].Mapped = 1;
    S->A[I].Va = M.VirtualAddress;
    if (M.PagingFenceValue > MaxFence) {
      MaxFence = M.PagingFenceValue;
    }
    Pass(KS_N_MAP, "step=map_gpu_va alloc=%s va=0x%llX pages=1 protection=0x%llX drvprot=0x%llX fence=%llu nt=%s", S->A[I].Name,
         (unsigned long long)S->A[I].Va, (unsigned long long)M.Protection.Value, (unsigned long long)M.DriverProtection,
         (unsigned long long)M.PagingFenceValue, Ktx(Nt));
    if (S->A[I].Va + KS_PAGE > KS_VA_1G) {
      Fail(KS_N_MAP, "step=va_check alloc=%s va=0x%llX below_1g=0 note=below-1-GiB precondition not met: VidMm may never build the level-1 "
           "table over the KMD leaf-table reservation, so the group may stay Pending; continuing to see what happens", S->A[I].Name,
           (unsigned long long)S->A[I].Va);
    } else {
      Pass(KS_N_MAP, "step=va_check alloc=%s va=0x%llX below_1g=1", S->A[I].Name, (unsigned long long)S->A[I].Va);
    }
  }
  // -MapAt（SMOKE-34）：第 3 个分配共 2 页，只把第 2 页映到指定 BaseAddress——判 VirtualAddress
  //    恰等于它（任何非 0 NTSTATUS 或不等 → FAIL，Note 记 nt 与返回 VA）；此后这条链的数据页就是这个 VA（读回走
  //    Lock2 偏移一页）。它在 1 GiB 整（避开 KMD 预留区 [2,258) MiB 与 VidMm 缺省区 [0x10000,1G)），va_check 不按
  //    below_1g 判——"落在 1 GiB 以下"的核对由仍落缺省区的 CS 页承担
  if (g_mapAt) {
    D3DDDI_MAPGPUVIRTUALADDRESS M;

    memset(&M, 0, sizeof(M));
    M.hPagingQueue = S->hQueue;
    M.BaseAddress = g_mapAtVa;
    M.hAllocation = S->A[2].h;
    M.OffsetInPages = 1;
    M.SizeInPages = 1;
    M.Protection.Write = 1;
    M.Protection.Execute = 0;
    M.DriverProtection = S->A[2].DrvProt;
    Nt = D3DKMTMapGpuVirtualAddress(&M);
    if (!KtOk(Nt) || M.VirtualAddress != g_mapAtVa) {
      Fail(KS_N_MAPAT, "step=map_at base=0x%llX offset_pages=1 size_pages=1 nt=%s va=0x%llX note=dxgkrnl refused the explicit "
           "BaseAddress or returned a different VA (specified-BaseAddress mapping)", (unsigned long long)g_mapAtVa,
           Ktx(Nt), (unsigned long long)M.VirtualAddress);
      goto Out;
    }
    S->A[2].Mapped = 1;
    S->A[2].Va = M.VirtualAddress;
    if (M.PagingFenceValue > MaxFence) {
      MaxFence = M.PagingFenceValue;
    }
    Pass(KS_N_MAPAT, "step=map_at base=0x%llX va=0x%llX pages=1 offset_pages=1 fence=%llu nt=%s note=page 2 of a 2-page "
         "allocation at the requested VA; the chain's data page moves here", (unsigned long long)g_mapAtVa,
         (unsigned long long)M.VirtualAddress, (unsigned long long)M.PagingFenceValue, Ktx(Nt));
    Info(KS_N_MAP, "step=va_check alloc=mapat va=0x%llX below_1g=0 note=by design: the explicit VA sits at/above 1 GiB (the "
         "below-1-GiB precondition is carried by the CS page)", (unsigned long long)S->A[2].Va);
    S->DataIdx = 2;
  }
  // -DualMap（SMOKE-35）：数据页 allocation 再映一次（BaseAddress 0 让 VidMm 选，-MapAt 合用时
  //    映同一分配的第 2 页），流全部经第二个 VA 写，CPU 经 Lock2 读回 = 同一物理页
  if (g_dualMap) {
    D3DDDI_MAPGPUVIRTUALADDRESS M;
    unsigned                      Di = S->DataIdx ? S->DataIdx : 1u;

    memset(&M, 0, sizeof(M));
    M.hPagingQueue = S->hQueue;
    M.BaseAddress = 0;
    M.hAllocation = S->A[Di].h;
    M.OffsetInPages = (Di == 2u) ? 1u : 0u;
    M.SizeInPages = 1;
    M.Protection.Write = 1;
    M.Protection.Execute = (S->A[Di].DrvProt & RKG_PROT_NOEXEC) ? 0u : 1u;
    M.DriverProtection = S->A[Di].DrvProt;
    Nt = D3DKMTMapGpuVirtualAddress(&M);
    if (!KtOk(Nt) || M.VirtualAddress == 0 || M.VirtualAddress == S->A[Di].Va) {
      Fail(KS_N_DUALMAP, "step=dual_map alloc=%s second nt=%s va2=0x%llX va1=0x%llX note=second mapping of one allocation "
           "refused", S->A[Di].Name, Ktx(Nt), (unsigned long long)M.VirtualAddress,
           (unsigned long long)S->A[Di].Va);
      goto Out;
    }
    S->A[Di].Va2 = M.VirtualAddress;
    S->A[Di].Mapped2 = 1;
    if (M.PagingFenceValue > MaxFence) {
      MaxFence = M.PagingFenceValue;
    }
    Info(KS_N_DUALMAP, "step=dual_map alloc=%s va1=0x%llX va2=0x%llX offset_pages=%u fence=%llu nt=%s note=streams will write "
         "via va2; the Lock2 readback on the allocation proves both VAs hit the same physical page (verdict at SMOKE-35)",
         S->A[Di].Name, (unsigned long long)S->A[Di].Va, (unsigned long long)M.VirtualAddress, M.OffsetInPages,
         (unsigned long long)M.PagingFenceValue, Ktx(Nt));
  }
  if (S->DataIdx == 0u) {
    S->DataIdx = 1;                                    // memset 过的调用方（AliveRound）缺省数据页 = A[1]
  }
  S->DataWriteVa = (g_dualMap && S->A[S->DataIdx].Mapped2 != 0) ? S->A[S->DataIdx].Va2 : S->A[S->DataIdx].Va;

  // 7. 驻留（-MapAt 时带上第 3 个分配）
  {
    D3DDDI_MAKERESIDENT Mr;
    D3DKMT_HANDLE       List[3];
    UINT                NA = g_mapAt ? 3u : 2u;

    List[0] = S->A[0].h;
    List[1] = S->A[1].h;
    List[2] = S->A[2].h;
    memset(&Mr, 0, sizeof(Mr));
    Mr.hPagingQueue = S->hQueue;
    Mr.NumAllocations = NA;
    Mr.AllocationList = List;
    Nt = D3DKMTMakeResident(&Mr);
    if (!KtOk(Nt)) {
      Fail(KS_N_RESIDENT, "step=make_resident n=%u nt=%s num_out=%u bytes_to_trim=%llu", NA, Ktx(Nt), Mr.NumAllocations,
           (unsigned long long)Mr.NumBytesToTrim);
      goto Out;
    }
    if (Mr.PagingFenceValue > MaxFence) {
      MaxFence = Mr.PagingFenceValue;
    }
    Pass(KS_N_RESIDENT, "step=make_resident n=%u num_out=%u fence=%llu nt=%s", NA, Mr.NumAllocations,
         (unsigned long long)Mr.PagingFenceValue, Ktx(Nt));
  }

  // 8. 等分页 fence（Map + MakeResident 的最大值）
  W = WaitFence(KS_N_PFENCE, "wait_paging_fence", S->hDevice, S->hQueueSync, MaxFence, KS_PAGING_TIMEOUT_MS, &Ms);
  if (W == 0) {
    goto Out;
  }
  if (W < 0) {
    Fail(KS_N_PFENCE, "step=wait_paging_fence fence=%llu cpu_fence=%llu ms=%lu note=paging fence not reached within %u ms "
         "(paging submission not completed / VidSch hang / TDR?)", (unsigned long long)MaxFence,
         (unsigned long long)ReadFenceCpu(S->QueueFenceCpu), (unsigned long)Ms, KS_PAGING_TIMEOUT_MS);
    AbortNoTeardown(KS_N_PFENCE, "paging fence timeout");
  }
  Pass(KS_N_PFENCE, "step=wait_paging_fence fence=%llu cpu_fence=%llu ms=%lu", (unsigned long long)MaxFence,
       (unsigned long long)ReadFenceCpu(S->QueueFenceCpu), (unsigned long)Ms);

  // 9. Lock2：CS 页整页清 0 后写 K 段（上下文 k 的 24 B 在偏移 64·k，64 B 对齐，读回核对）→ Unlock2；数据页整页清 0
  //    （每上下文 [D+64k] = 0、[D+64k+8] = 0）→ Unlock2
  {
    uint64_t CsPage[KS_PAGE / 8u];
    void    *Cpu = NULL;
    unsigned k;

    if (g_busyMs != 0) {                 // 放行字+ 忙流全预写
      D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cr;
      uint64_t *Big;
      uint64_t  Bs[KS_BUSY_WORDS];
      unsigned  r;

      if (!g_relViaFence) {                              // 不用 dxgkrnl 的 fence 页（CPU 侧可缓存、平台非一致）
        g_relGpuVa = S->DataWriteVa + KS_REL_OFF;
        if (KS_PROBE) {
          Info(KS_N_FENCE, "step=release_word via=alloc gpu_va=0x%llX note=data page +0x%X (F_UNCACHED: GPU NC, CPU WC via Lock2) "
               "wait_op=%s", (unsigned long long)g_relGpuVa, KS_REL_OFF, g_waitGt ? "gt" : "ge");
        }
      } else {
        memset(&Cr, 0, sizeof(Cr));                        // 放行 fence：monitored fence，GPU 可访问（不加 NoGPUAccess）
        Cr.hDevice = S->hDevice;
        Cr.Info.Type = D3DDDI_MONITORED_FENCE;
        Nt = D3DKMTCreateSynchronizationObject2(&Cr);
        if (Nt != 0 || Cr.hSyncObject == 0 || Cr.Info.MonitoredFence.FenceValueGPUVirtualAddress == 0 ||   // VA 0 也拒（否则 CS 等在 VA 0 = 页错误）
            (Cr.Info.MonitoredFence.FenceValueGPUVirtualAddress >> 48) != 0) {
          Fail(KS_N_FENCE, "step=create_sync_object release_fence nt=%s hsync=0x%X gpu_va=0x%llX note=need a GPU-visible fence page",
               Ktx(Nt), Cr.hSyncObject, (unsigned long long)Cr.Info.MonitoredFence.FenceValueGPUVirtualAddress);
          goto Out;
        }
        g_relFence = Cr.hSyncObject;
        g_relGpuVa = Cr.Info.MonitoredFence.FenceValueGPUVirtualAddress;
        Pass(KS_N_FENCE, "step=create_sync_object release_fence hsync=0x%X gpu_va=0x%llX nt=%s", g_relFence,
             (unsigned long long)g_relGpuVa, Ktx(Nt));
        g_relCpu = (volatile UINT64 *)Cr.Info.MonitoredFence.FenceValueCPUVirtualAddress;
        if (KS_PROBE) {                                  // CPU 映射属性（PAGE_NOCACHE 0x200 / WRITECOMBINE 0x400）+ 等待编码
          MEMORY_BASIC_INFORMATION Mb = {0};
          SIZE_T                   Mq = (g_relCpu != NULL) ? VirtualQuery((LPCVOID)g_relCpu, &Mb, sizeof(Mb)) : 0;

          Info(KS_N_FENCE, "step=release_fence_probe cpu_va=%p protect=0x%lX value=%llu wait_op=%s cond=%u ref=%s", (void *)g_relCpu,
               Mq ? (unsigned long)Mb.Protect : 0ul, g_relCpu ? (unsigned long long)*g_relCpu : 0ull, g_waitGt ? "gt" : "ge",
               g_waitGt ? KS_CS_COND_GREATER : KS_CS_COND_GEQUAL, g_waitGt ? "round-1" : "round");
        }
      }
      Big =(uint64_t *)calloc((SIZE_T)g_csBytes / 8u, sizeof(uint64_t));   // 每段 64 B = "等放行 fence >= r; ADD64 [D+64k] += 1"
      if (Big == NULL) { Fail(KS_N_LOCK, "step=write_cs bytes=%u note=calloc failed", g_csBytes); goto Out; }
      for (k = 0; k < K; k++) {
        S->C[k].CsVa = S->A[0].Va + (uint64_t)k * N * KS_CTX_STRIDE;   // 该上下文第 1..N 轮的首段（轮 r 的段 = CsVa + (r-1)*64）
        S->C[k].DataVa = S->DataWriteVa + (uint64_t)k * KS_CTX_STRIDE;  // 原先只在非忙流分支赋值 → 忙流 MOVE48 r0,0 → 放行后 SYNC_ADD64 [0] 页错误
        for (r = 1; r <= N; r++) {
          Bs[0] = CsMove48(KS_REG_ADDR, g_relGpuVa); Bs[1] = CsMove48(KS_REG_VAL, r); Bs[2] = CsSyncWait64Ge(KS_REG_ADDR, KS_REG_VAL);
          if (g_waitGt) {                                // [fence] > r−1 ⇔ [fence] >= r，换成 mesa 认可的 GREATER
            Bs[1] = CsMove48(KS_REG_VAL, r - 1u); Bs[2] = (Bs[2] & ~(0xFull << 28)) | ((uint64_t)KS_CS_COND_GREATER << 28);
          }
          Bs[3] = CsMove48(KS_REG_ADDR, S->C[k].DataVa); Bs[4] = CsMove48(KS_REG_VAL, 1ull); Bs[5] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
          memcpy(&Big[((uint64_t)k * N + (r - 1u)) * (KS_CTX_STRIDE / 8u)], Bs, sizeof(Bs));
        }
      }
      if (!LockRw(S, 0, 1, Big, g_csBytes / 8u, NULL, &Cpu)) { free(Big); goto Out; }
      free(Big);
      Pass(KS_N_LOCK, "step=write_cs busy cpu_va=%p gpu_va=0x%llX contexts=%u rounds=%u bytes=%u readback=match", Cpu,
           (unsigned long long)S->A[0].Va, K, N, g_csBytes);
    } else {
    memset(CsPage, 0, sizeof(CsPage));
    for (k = 0; k < K; k++) {
      if (g_observe && (g_faultMode || k == 0)) {
        CsBuildObs(S->C[k].Cs, g_faultMode, S->DataWriteVa + (uint64_t)k * KS_CTX_STRIDE);   // 观察流只给肇事上下文 0（-Fault 恒 K=1）
      } else {
        CsBuild(S->C[k].Cs, S->DataWriteVa + (uint64_t)k * KS_CTX_STRIDE);                   // hang_multi 的无辜 j>=1 用正常流
      }
      memcpy(&CsPage[k * (KS_CTX_STRIDE / 8u)], S->C[k].Cs, sizeof(S->C[k].Cs));
      S->C[k].CsVa = S->A[0].Va + (uint64_t)k * KS_CTX_STRIDE;
      S->C[k].DataVa = S->DataWriteVa + (uint64_t)k * KS_CTX_STRIDE;
    }
    // -Queues：队列 i 的独立流（i>=1；i=0 就是上面 k 循环给上下文 0 的那条——槽 [D+16·0]、值 1，逐位相同）。
    // CS 页按 64 B 分段（StreamAddr 对齐，ddi.c 的流地址对齐），段内 24 B；槽位编码 = 队列号 i 写 i+1 进 [D+16i]
    if (S->Q > 1u) {
      unsigned Qi;

      for (Qi = 1; Qi < S->Q; Qi++) {
        uint64_t Cs[KS_CS_WORDS];

        Cs[0] = CsMove48(KS_REG_ADDR, S->DataWriteVa + (uint64_t)Qi * KS_QSLOT_STRIDE);
        Cs[1] = CsMove48(KS_REG_VAL, (uint64_t)Qi + 1ull);
        Cs[2] = CsSyncAdd64(KS_REG_ADDR, KS_REG_VAL);
        memcpy(&CsPage[Qi * (KS_CTX_STRIDE / 8u)], Cs, sizeof(Cs));
      }
      for (Qi = 0; Qi < S->Q; Qi++) {
        Info(KS_N_LOCK, "step=q_layout q=%u cs_off=%u cs_va=0x%llX slot_off=%u slot_va=0x%llX stream=\"MOVE48 r0,slot%u; MOVE48 "
             "r2,%u; SYNC_ADD64 [r0]+=r2\" expect_after{slot%u=%u*%u status=0}", Qi, Qi * KS_CTX_STRIDE,
             (unsigned long long)(S->A[0].Va + (uint64_t)Qi * KS_CTX_STRIDE), Qi * KS_QSLOT_STRIDE,
             (unsigned long long)(S->DataWriteVa + (uint64_t)Qi * KS_QSLOT_STRIDE), Qi, Qi + 1u, Qi, S->N, Qi + 1u);
      }
    }
    // -Resubmit：正常 CS 现在就预写进槽（hold 后的再提交直接提交它，不必在 TDR 之后再 Lock2 改写——那时设备可能
    // 已 DEVICE_REMOVED；数据目标 [D+64·slot]，不碰判定用的 [D]）。槽位建页时定死——K=1 用槽 1，hang_multi 用 K
    S->ResubSlot = (K > 1u) ? K : KS_RESUB_SLOT;
    if (g_hangMode && g_resubmit) {
      uint64_t Nrm[KS_CS_WORDS];

      CsBuild(Nrm, S->DataWriteVa + (uint64_t)S->ResubSlot * KS_CTX_STRIDE);
      memcpy(&CsPage[S->ResubSlot * (KS_CTX_STRIDE / 8u)], Nrm, sizeof(Nrm));
      Info(KS_N_LOCK, "step=resubmit_stream slot=%u cs_va=0x%llX data_va=0x%llX stream=\"MOVE48 r0,D+%u; MOVE48 r2,1; "
           "SYNC_ADD64 [r0]+=r2\" note=pre-written for the post-hold resubmit (no Lock2 rewrite needed after the TDR)",
           S->ResubSlot, (unsigned long long)(S->A[0].Va + (uint64_t)S->ResubSlot * KS_CTX_STRIDE),
           (unsigned long long)(S->A[1].Va + (uint64_t)S->ResubSlot * KS_CTX_STRIDE), S->ResubSlot * KS_CTX_STRIDE);
    }
    if (!LockRw(S, 0, 1, CsPage, KS_PAGE / 8u, NULL, &Cpu)) {
      goto Out;
    }
    Pass(KS_N_LOCK, "step=write_cs cpu_va=%p gpu_va=0x%llX streams=%u stride=%u stream_bytes=%u words=%u bytes=%u readback=match", Cpu,
         (unsigned long long)S->A[0].Va, K, KS_CTX_STRIDE, KS_CS_WORDS * 8u, KS_PAGE / 8u, KS_PAGE);
    // 观察链的目标行（BAD / 等待值在拿到 VA 后才能算，这里打出来；-DryRun 在无本驱动的 PC 上只能看 plan 行的公式）
    if (g_faultMode) {
      uint64_t BadVa = S->DataWriteVa + KS_FAULT_VA_OFF;
      int      SameLeaf = (int)((BadVa >> 21) == (S->DataWriteVa >> 21));
      int      InResv = (int)(BadVa >= KS_KMD_RESV_BASE && BadVa < KS_KMD_RESV_END);

      Info(KS_N_LOCK, "step=fault_target data_va=0x%llX bad_va=0x%llX offset=0x%llX same_2mi_leaf=%d in_kmd_reservation=%d",
           (unsigned long long)S->DataWriteVa, (unsigned long long)BadVa, (unsigned long long)KS_FAULT_VA_OFF, SameLeaf, InResv);
      if (InResv) {
        Fail(KS_N_LOCK, "step=fault_target bad_va=0x%llX note=BAD landed inside the KMD leaf-table reservation "
             "[0x%llX,0x%llX): the write would corrupt KMD page tables instead of faulting; refusing to submit",
             (unsigned long long)BadVa, (unsigned long long)KS_KMD_RESV_BASE, (unsigned long long)KS_KMD_RESV_END);
        goto Out;
      }
      if (!SameLeaf) {
        Info(KS_N_LOCK, "step=fault_target note=BAD is in a different 2 MiB leaf than the data page: the walk faults at a higher "
             "level (PageTableLevel in the KMD report will differ); still a page fault");
      }
    } else if (g_hangMode) {
      Info(KS_N_LOCK, "step=hang_target data_va=0x%llX wait_value=0x%llX note=[D] is zeroed below and nothing writes it again; "
           "the SYNC_WAIT64 [D] >= 0x1000 can never pass", (unsigned long long)S->DataWriteVa,
           (unsigned long long)KS_HANG_WAIT_VALUE);
    }
    if (K == 1) {
      CsPrint(S->C[0].Cs, S->C[0].CsVa);
    } else {
      for (k = 0; k < K; k++) {
        if (g_observe && k == 0) {                     // hang_multi 的槽 0 是观察流（挂死/页错误），不是 SYNC_ADD64
          Info(KS_N_LOCK, "step=ctx_layout ctx=%u role=culprit cs_off=%u cs_va=0x%llX data_va=0x%llX stream=\"%s\" "
               "note=observational stream, see the target line above", k, k * KS_CTX_STRIDE, (unsigned long long)S->C[k].CsVa,
               (unsigned long long)S->C[k].DataVa, g_faultMode ? "MOVE48 r0,BAD; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2"
               : "MOVE48 r0,D; MOVE48 r2,0x1000; SYNC_WAIT64 [r0]>=r2");
        } else {
          Info(KS_N_LOCK, "step=ctx_layout ctx=%u cs_off=%u cs_va=0x%llX data_off=%u data_va=0x%llX stream=\"MOVE48 r0,D+%u; MOVE48 "
               "r2,1; SYNC_ADD64 [r0]+=r2\" expect_after{data0=%u status=0}", k, k * KS_CTX_STRIDE, (unsigned long long)S->C[k].CsVa,
               k * KS_CTX_STRIDE, (unsigned long long)S->C[k].DataVa, k * KS_CTX_STRIDE, N);
        }
      }
    }
    }
    if (!LockRw(S, 1, 1, NULL, 0, NULL, &Cpu)) {
      goto Out;
    }
    Pass(KS_N_LOCK, "step=zero_data cpu_va=%p gpu_va=0x%llX bytes=%u expect_after{data0=%u status=0}", Cpu,
         (unsigned long long)S->A[S->DataIdx].Va, KS_PAGE, g_observe ? 0u : N);
  }

  // 10. 普通链建 CreateContextVirtual（Flags 0）；硬件队列链用同一个 CreateContextVirtual，但 Flags 带
  //     HwQueueSupported（0x10），拿到上下文句柄后在其上 D3DKMTCreateHwQueue、提交、等进度栅栏，拆除走
  //     D3DKMTDestroyHwQueue + D3DKMTDestroyContext。本系统 D3DKMTCreateHwContext / DestroyHwContext 是常量桩（恒回
  //     0xC0000002 [反汇编: dxgkrnl.sys]），走不到任何驱动，不能用。用户态
  //     D3DDDI_CREATECONTEXTFLAGS 没有 VirtualAddressing 位（NullRendering/InitialData/DisableGpuTimeout/
  //     SynchronizationOnly/HwQueueSupported/NoKmdAccess/TestContext）[SDK: shared/d3dukmdt.h]，VirtualAddressing
  //     由系统转成 DXGKARG_CREATECONTEXT 时自己补，工具侧只带 HwQueueSupported。能走到这里 ⟺ 门已开（HwSchEnabled=1，
  //     能力失败/关着都在上面 goto Out），而系统此时节点声明了上下文调度，带 0x10 与节点声明一致 [反汇编: dxgkrnl.sys]。
  if (g_hwQueue) {
    RKG_CTX_PRIV Cp;
    UINT         Aff = 1;
    unsigned     k;

    CtxPrivFill(&Cp, S->ShaderPresent, S->TilerPresent, 1u);
    for (k = 0; k < K; k++) {
      D3DKMT_CREATECONTEXTVIRTUAL Cc;
      D3DKMT_CREATEHWQUEUE        Cq;
      NTSTATUS                    Nc;
      int                         Gate, Bad = 0;

      Cp.GroupPriority = g_hwPrio ? ((k == 0) ? RKG_CTX_PRIO_LOW : RKG_CTX_PRIO_HIGH) : (uint8_t)g_priority;
      for (;;) {
        memset(&Cc, 0, sizeof(Cc));
        Cc.hDevice = S->hDevice;
        Cc.NodeOrdinal = 0;
        Cc.EngineAffinity = Aff;
        Cc.Flags.HwQueueSupported = 1;               // 0x10：门开时必带，与节点声明的一致性判定见上面的注释
        Cc.pPrivateDriverData = &Cp;
        Cc.PrivateDriverDataSize = (UINT)sizeof(Cp);
        Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
        Nc = D3DKMTCreateContextVirtual(&Cc);
        if (Nc == (NTSTATUS)0xC000000DL && Aff == 1) {   // INVALID_PARAMETER：与 CreateCtx 同款，换 EngineAffinity 0 再试
          Info(KS_N_CONTEXT, "step=create_hw_context ctx=%u affinity=1 flags=0x%X nt=%s note=retrying with EngineAffinity 0",
               k, (unsigned)Cc.Flags.Value, Ktx(Nc));
          Aff = 0;
          continue;
        }
        break;
      }
      Gate = HwqGateRaw(S->HwqCapsOk, S->HwqCapsRaw, 1, (unsigned long)Nc, (Cc.hContext == 0) ? 1 : 0);
      if (Gate != HWQ_GATE_GO) {
        /* 建不出上下文走与 -selftest-hwqgate 同一判定（Stage 1）——门已经开过（能力报
           HwSchEnabled=1），这一步的返回值只可能是 GO 或 FAIL，不是跳过 */
        Fail(KS_N_CONTEXT, "step=create_hw_context ctx=%u node=0 affinity=%u priority=%u priv_size=%u flags=0x%X nt=%s "
             "hcontext=0x%X note=D3DKMTCreateContextVirtual with HwQueueSupported; the caps gate was passed, so this is a "
             "failure not a skip (D3DKMTCreateHwContext is a constant stub on this OS and is not called)", k, Aff,
             Cp.GroupPriority, (unsigned)sizeof(Cp), (unsigned)Cc.Flags.Value, Ktx(Nc), Cc.hContext);
        goto Out;
      }
      S->C[k].hContext = Cc.hContext;                 // 句柄存普通链字段：拆除走 D3DKMTDestroyContext，不走 DestroyHwContext
      Pass(KS_N_CONTEXT, "step=create_hw_context ctx=%u node=0 affinity=%u priority=%u priv_size=%u flags=0x%X nt=%s "
           "hcontext=0x%X note=D3DKMTCreateContextVirtual with HwQueueSupported", k, Aff, Cp.GroupPriority,
           (unsigned)sizeof(Cp), (unsigned)Cc.Flags.Value, Ktx(Nc), Cc.hContext);
      Nt = HwqCreateOnCtx(S, k, &Cq, &Bad);
      Gate = HwqGateRaw(S->HwqCapsOk, S->HwqCapsRaw, 2, (unsigned long)Nt, Bad);
      if (Gate != HWQ_GATE_GO) {
        /* 与建上下文同款，判定走同一条（Stage 2）——能力已报开着时建不出队列是 FAIL，不是跳过 */
        Fail(KS_N_CONTEXT, "step=create_hw_queue ctx=%u hhwcontext=0x%X priv_size=%u ring=%u nt=%s hhwqueue=0x%X "
             "progress_sync=0x%X progress_cpu=%p note=the caps gate was passed, so this is a failure, not a skip", k,
             Cc.hContext, (unsigned)sizeof(RKG_HWQ_PRIV), (unsigned)KS_RING_SIZE, Ktx(Nt), S->C[k].hHwQueue,
             S->C[k].hHwqFence, S->C[k].HwqFenceCpu);
        goto Out;
      }
      S->C[k].hFence = S->C[k].hHwqFence;             // 本模式只等进度栅栏，监视栅栏不另建
      S->C[k].FenceCpu = S->C[k].HwqFenceCpu;
      S->C[k].HwFence = 1;
      Pass(KS_N_CONTEXT, "step=create_hw_queue ctx=%u priority=%u hhwcontext=0x%X hhwqueue=0x%X progress_sync=0x%X "
           "progress_cpu=%p progress_gpu=0x%llX initial=%llu nt=%s", k, Cp.GroupPriority, Cc.hContext, S->C[k].hHwQueue,
           S->C[k].hHwqFence, S->C[k].HwqFenceCpu,
           (unsigned long long)Cq.HwQueueProgressFenceGPUVirtualAddress,
           (unsigned long long)ReadFenceCpu(S->C[k].FenceCpu), Ktx(Nt));
    }
  } else {
    RKG_CTX_PRIV Cp;
    UINT         Aff = 1;
    unsigned     k;

    CtxPrivFill(&Cp, S->ShaderPresent, S->TilerPresent, S->Q);
    Info(KS_N_CONTEXT, "step=ctx_priv bytes=%u magic=0x%08X version=%u prio=%u max_c/f/t=%u/%u/%u queues=%u masks=0x%llX/0x%llX/0x%llX "
         "q0{prio=%u ring=%u} hex=%s", (unsigned)sizeof(Cp), Cp.Magic, Cp.Version, Cp.GroupPriority, Cp.MaxCompute, Cp.MaxFragment,
         Cp.MaxTiler, Cp.QueueCount, (unsigned long long)Cp.ComputeMask, (unsigned long long)Cp.FragmentMask,
         (unsigned long long)Cp.TilerMask, Cp.Queues[0].Priority, Cp.Queues[0].RingSize, HexBytes(&Cp, sizeof(Cp)));
    for (k = 0; k < K; k++) {
      NTSTATUS Nc;
      int      Bad = 0;

      Nc = CreateCtxOn(CtxDevice(S, k), &Cp, &Aff, &S->C[k].hContext, S->HwqPath);
      if (Nc != 0 || S->C[k].hContext == 0) {
        if (k == 0 && S->Q > 1u) {
          Info(KS_N_CONTEXT, "step=create_context_virtual index=0 queues=%u nt=%s note=QueueCount refused by the KMD (group.c "
               "rejects above cs_slot_count -> STATUS_INVALID_PARAMETER; an older driver takes exactly 1 -> "
               "STATUS_NOT_SUPPORTED): the expected board answer for -Queues past the per-group CS slot count - INFO, not FAIL",
               S->Q, Ktx(Nc));
          S->QRejected = 1;
          Ok = 1;                                       // 预期答案：链算走完（RESULT 由 main 记 INFO + nt 的 note）
          goto Out;
        }
        if (k == 0) {
          Fail(KS_N_CONTEXT, "step=create_context_virtual node=0 affinity=%u path=%s priv_size=%u nt=%s hcontext=0x%X note=%s",
               Aff, ChainPathName(S->HwqPath), (unsigned)sizeof(Cp), Ktx(Nc), S->C[k].hContext,
               S->HwqPath == KS_PATH_HWQUEUE
                 ? "the OS opened hardware scheduling, so flags carry HwQueueSupported; see the KMD log 'create context'"
                 : "see KMD log 'create context' (ContextInfo / RKG_CTX_PRIV check)");
          goto Out;
        }
        Info(KS_N_CONTEXT, "step=create_context_virtual index=%u path=%s nt=%s note=context create refused (CSG slot / AS / "
             "bookkeeping limit?); continuing with %u of %u context(s); the result will be INFO, not FAIL", k,
             ChainPathName(S->HwqPath), Ktx(Nc), k, g_contexts);
        S->K = K = k;
        S->KReduced = 1;
        break;
      }
      Pass(KS_N_CONTEXT, "step=create_context_virtual index=%u node=0 affinity=%u path=%s priv_size=%u hcontext=0x%X nt=%s", k,
           Aff, ChainPathName(S->HwqPath), (unsigned)sizeof(Cp), S->C[k].hContext, Ktx(Nc));
      if (S->HwqPath == KS_PATH_HWQUEUE) {
        /* 门开时每个上下文都要有一条硬件队列：本次运行经它提交，等它的进度栅栏。建不出队列记 FAIL 并写原因——
           系统已经报了 HwSchEnabled=1，这里的失败是真故障，不是可跳过的情形。 */
        Nt = HwqCreateOnCtx(S, k, NULL, &Bad);
        if (Nt != 0 || Bad != 0) {
          Fail(KS_N_CONTEXT, "step=create_hw_queue ctx=%u path=hwqueue hhwcontext=0x%X priv_size=%u ring=%u nt=%s "
               "hhwqueue=0x%X progress_sync=0x%X progress_cpu=%p note=the OS reports HwSchEnabled=1, so the queue is required; "
               "a missing handle or progress fence is a failure, not a skip", k, S->C[k].hContext, (unsigned)sizeof(RKG_HWQ_PRIV),
               (unsigned)KS_RING_SIZE, Ktx(Nt), S->C[k].hHwQueue, S->C[k].hHwqFence, S->C[k].HwqFenceCpu);
          goto Out;
        }
        Pass(KS_N_CONTEXT, "step=create_hw_queue ctx=%u path=hwqueue hhwcontext=0x%X hhwqueue=0x%X progress_sync=0x%X "
             "progress_cpu=%p initial=%llu nt=%s", k, S->C[k].hContext, S->C[k].hHwQueue, S->C[k].hHwqFence, S->C[k].HwqFenceCpu,
             (unsigned long long)ReadFenceCpu(S->C[k].HwqFenceCpu), Ktx(Nt));
      }
    }
  }
  if (g_dryRun) {
    Info(KS_N_CONTEXT, "step=dryrun_stop note=-DryRun: no fence, no SubmitCommand; tearing down");
    Ok = (g_fail == 0);
    goto Out;
  }
  if (g_hwQueue) {
    Ok = HwQueueRun(S);
    goto Out;
  }

  // 11. monitored fence ×K，每上下文一个（初值 0；Flags.NoGPUAccess = 1：做法 A 不要 GPU VA，也就没有 fence 页映射的
  //     分页包，18c §8.1 #7）
  for (Ki = 0; Ki < K; Ki++) {
    D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cs;

    memset(&Cs, 0, sizeof(Cs));
    Cs.hDevice = CtxDevice(S, Ki);                     // 与上下文同一个设备（-FatalPreempt 的上下文 0 在另一个设备上）
    Cs.Info.Type = D3DDDI_MONITORED_FENCE;
    Cs.Info.Flags.Value = 0;
    Cs.Info.Flags.NoGPUAccess = 1;
    Cs.Info.MonitoredFence.InitialFenceValue = 0;
    Cs.Info.MonitoredFence.EngineAffinity = 0;
    Nt = D3DKMTCreateSynchronizationObject2(&Cs);
    if (Nt != 0 || Cs.hSyncObject == 0) {
      Fail(KS_N_FENCE, "step=create_sync_object ctx=%u type=monitored_fence flags=0x%X nt=%s hsync=0x%X", Ki, Cs.Info.Flags.Value,
           Ktx(Nt), Cs.hSyncObject);
      goto Out;
    }
    S->C[Ki].hFence = Cs.hSyncObject;
    S->C[Ki].FenceCpu = (volatile UINT64 *)Cs.Info.MonitoredFence.FenceValueCPUVirtualAddress;
    Pass(KS_N_FENCE, "step=create_sync_object ctx=%u type=monitored_fence flags=0x%X(no_gpu_access) hsync=0x%X cpu_va=%p "
         "gpu_va=0x%llX value=%llu nt=%s", Ki, Cs.Info.Flags.Value, S->C[Ki].hFence, (void *)S->C[Ki].FenceCpu,
         (unsigned long long)Cs.Info.MonitoredFence.FenceValueGPUVirtualAddress,
         (unsigned long long)ReadFenceCpu(S->C[Ki].FenceCpu), Ktx(Nt));
  }

  // -Wbs 的 ①～⑤ 全序列（SMOKE-36）——不等 12/13 的常规提交，跑完直接拆除
  if (g_wbs) {
    Ok = WbsRun(S);
    goto Out;
  }
  if (g_vaReuse) {                                     // 上下文 0 + 它的 fence；CS 页由它重写；跑完照常拆除
    Ok = VaReuseRun(S);
    goto Out;
  }
  if (g_longMs != 0) {                                 // 上下文 0 长包、上下文 1 短包；CS 页由它重写；跑完照常拆除
    Ok = LongRun(S);
    goto Out;
  }
  if (g_fatalPreempt) {                                // 上下文 0 自调用 CALL、上下文 1 阻塞长任务；CS 页由它重写
    Ok = FatalPreemptRun(S);
    goto Out;
  }
  if (g_pcRounds > 0) {                                // 电源循环（温 / 冷），跑完照常拆除
    Ok = PowerCycleRun(S);
    goto Out;
  }
  if (g_igMs != 0) {                                   // 空闲间隔，跑完照常拆除
    Ok = IdleGapRun(S);
    goto Out;
  }

  // 12+13. 提交 + GPU 侧信号：第 i 轮依次上下文 0..K−1 各提交一次，共 N 轮。每次提交后 signal 该上下文的 fence = i
  //        （不进 KMD：dxgkrnl 把 (context, fence, i) 挂在前序提交之后，做法 A——fence 单调，等 == N 即全完成）。
  //        每次提交整块 RKG_SUB_PRIV（336 B → pDmaBufferPrivateData 开头，DmaBufferUmdPrivateDataSize = 336；18c §8.1 #10），
  //        第 k 上下文的 StreamAddr = CS 页 VA + 64k。每次 SubmitCommand 的返回值记 INFO；任一非 SUCCESS 记 FAIL 并停止继续
  //        提交（已提交的仍等待）。环 4 KiB / 每作业 128 B = 32 在飞，满环时作业在 KMD 侧排队（submit.c 的环排队），提交不会失败。
  //        门开时这一轮换成 SubmitCommandToHwQueue：进度值就是轮次 Ni，命令流跑完时驱动把它写到该队列的进度栅栏，
  //        因此不再另发 SignalSynchronizationObjectFromGpu（监视栅栏只建不用，步 14 也等进度栅栏）
  {
    int      Stop = 0;
    unsigned KSub = K;    // hang_multi 的无辜 1..K-1 已在 HangMultiInnocents 提交完并判定，这里只提交肇事 0 的挂死流

    if (g_hangMode && K > 1u) {
      HangMultiInnocents(S);
      KSub = 1u;
    }
    for (Ni = 1; Ni <= N && !Stop; Ni++) {
      for (Ki = 0; Ki < KSub && !Stop; Ki++) {
        D3DKMT_SUBMITCOMMAND                     Sc;
        D3DKMT_SUBMITCOMMANDTOHWQUEUE            Sq;
        D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
        RKG_SUB_PRIV                             Sp;
        UINT64                                   Val = Ni;
        uint32_t                                 Bytes = (g_busyMs != 0) ? KS_BUSY_WORDS * 8u : KS_CS_WORDS * 8u;
        uint64_t                                 StreamVa = S->C[Ki].CsVa + ((g_busyMs != 0) ? (uint64_t)(Ni - 1u) * KS_CTX_STRIDE : 0ull);
        uint64_t                                 Commands;
        uint32_t                                 Length;

        if (S->Q > 1u) {
          SubPrivFillQ(&Sp, S->Q, S->A[0].Va);         // 一次 SubmitCommand 携带 Q 条独立流（K 恒 1）
        } else {
          SubPrivFill(&Sp, StreamVa, Bytes);           // 忙流 = 第 Ni 轮的段（正常链 = CsVa，逐位不变）
        }
        if (S->C[Ki].SubmitsOk == 0) {
          Info(KS_N_SUBMIT, "step=sub_priv ctx=%u bytes=%u magic=0x%08X version=%u flags=0x%04X queue_count=%u q0{index=%u "
               "latest_flush=%u stream_addr=0x%llX stream_size=%u fence_gpu_va=0x%llX fence_value=%llu} hex=%s", Ki, (unsigned)sizeof(Sp),
               Sp.Magic, Sp.Version, Sp.Flags, Sp.QueueCount, Sp.Queues[0].QueueIndex, Sp.Queues[0].LatestFlush,
               (unsigned long long)Sp.Queues[0].StreamAddr, Sp.Queues[0].StreamSize, (unsigned long long)Sp.Queues[0].FenceGpuVa,
               (unsigned long long)Sp.Queues[0].FenceValue, HexBytes(&Sp, 56));
        }
        Commands = (S->Q > 1u) ? S->A[0].Va : StreamVa;   // 多队列时 Commands 覆盖 Q 段跨度（KMD 只记不校）
        Length = (S->Q > 1u) ? S->Q * KS_CTX_STRIDE : Bytes;
        if (g_observe) {
          S->SubmitT0 = GetTickCount64();               // 从提交起计时（-Hang 的 submit_to_wait_ms = 实测 TDR 时延）
        }
        if (S->HwqPath == KS_PATH_HWQUEUE) {
          /* 门开：提交与信号合成一次 SubmitCommandToHwQueue——进度值由队列自己递增，命令流跑完时驱动把这个值写到
             进度栅栏，因此不再另发 SignalSynchronizationObjectFromGpu，监视栅栏在这条路上也不参与等待。 */
          memset(&Sq, 0, sizeof(Sq));
          Sq.hHwQueue = S->C[Ki].hHwQueue;
          Sq.HwQueueProgressFenceId = Val;
          Sq.CommandBuffer = Commands;
          Sq.CommandLength = Length;
          Sq.pPrivateDriverData = &Sp;
          Sq.PrivateDriverDataSize = (UINT)sizeof(Sp);
          Nt = D3DKMTSubmitCommandToHwQueue(&Sq);
          if (Nt != 0) {
            Fail(KS_N_SUBMIT, "step=submit_to_hwqueue i=%u ctx=%u path=hwqueue hhwqueue=0x%X commands=0x%llX length=%u "
                 "priv_size=%u progress=%llu nt=%s note=refused by dxgkrnl; no further submits, already-submitted work is still "
                 "waited", Ni, Ki, Sq.hHwQueue, (unsigned long long)Commands, Length, Sq.PrivateDriverDataSize,
                 (unsigned long long)Val, Ktx(Nt));
            Stop = 1;
            break;
          }
          S->C[Ki].SubmitsOk++;
          S->C[Ki].FenceTarget = Val;
          KillSignal();
          Info(KS_N_SUBMIT, "step=submit_to_hwqueue i=%u ctx=%u path=hwqueue hhwqueue=0x%X commands=0x%llX length=%u priv_size=%u "
               "progress=%llu nt=%s", Ni, Ki, Sq.hHwQueue, (unsigned long long)Commands, Length, Sq.PrivateDriverDataSize,
               (unsigned long long)Val, Ktx(Nt));
          continue;                                     // 本条已提交并等进度栅栏，不走下面的软件提交
        }
        memset(&Sc, 0, sizeof(Sc));
        Sc.Commands = Commands;
        Sc.CommandLength = Length;
        Sc.BroadcastContextCount = 1;
        Sc.BroadcastContext[0] = S->C[Ki].hContext;
        Sc.pPrivateDriverData = &Sp;
        Sc.PrivateDriverDataSize = (UINT)sizeof(Sp);
        Sc.NumPrimaries = 0;
        Sc.NumHistoryBuffers = 0;
        Nt = D3DKMTSubmitCommand(&Sc);
        if (Nt != 0) {
          Fail(KS_N_SUBMIT, "step=submit_command i=%u ctx=%u commands=0x%llX length=%u priv_size=%u nt=%s note=refused by dxgkrnl "
               "(the KMD's SubmitCommandVirtual result never reaches the UMD); no further submits, already-submitted "
               "work is still waited", Ni, Ki, (unsigned long long)Sc.Commands, Sc.CommandLength, Sc.PrivateDriverDataSize, Ktx(Nt));
          Stop = 1;
          break;
        }
        S->C[Ki].SubmitsOk++;
        KillSignal();                                       // -Child 第一次提交成功后 SetEvent（非 -Child 无操作）
        Info(KS_N_SUBMIT, "step=submit_command i=%u ctx=%u commands=0x%llX length=%u priv_size=%u hcontext=0x%X nt=%s", Ni, Ki,
             (unsigned long long)Sc.Commands, Sc.CommandLength, Sc.PrivateDriverDataSize, S->C[Ki].hContext, Ktx(Nt));
        memset(&Sg, 0, sizeof(Sg));
        Sg.hContext = S->C[Ki].hContext;
        Sg.ObjectCount = 1;
        Sg.ObjectHandleArray = &S->C[Ki].hFence;
        Sg.MonitoredFenceValueArray = &Val;
        Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
        if (Nt != 0) {
          Fail(KS_N_SIGNAL, "step=signal_from_gpu i=%u ctx=%u value=%llu nt=%s note=no further submits; already-submitted work is "
               "still waited", Ni, Ki, (unsigned long long)Val, Ktx(Nt));
          Stop = 1;
          break;
        }
        S->C[Ki].FenceTarget = Val;
        Info(KS_N_SIGNAL, "step=signal_from_gpu i=%u ctx=%u hcontext=0x%X hsync=0x%X value=%llu nt=%s", Ni, Ki, S->C[Ki].hContext,
             S->C[Ki].hFence, (unsigned long long)Val, Ktx(Nt));
      }
      if (g_busyMs != 0) {                           // 本轮全部上下文已提交——睡满 BusyMs 再放行（一次放行解除全体的等待）
        D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU Sr;
        UINT64 Rv = Ni;

        if (!Stop) {                                 // 本轮中途停提交也当场放行（原写法留到拆除：步 14 先等满 -Timeout，早已 TDR）
          Sleep(g_busyMs);
        }
        memset(&Sr, 0, sizeof(Sr)); Sr.hDevice = S->hDevice; Sr.ObjectCount = 1; Sr.ObjectHandleArray = &g_relFence; Sr.FenceValueArray = &Rv;
        Nt = g_relViaFence ? D3DKMTSignalSynchronizationObjectFromCpu(&Sr) : RelWrite(S, Rv);   // 缺省写数据页放行字
        Info(KS_N_SIGNAL, "step=busy_release round=%u value=%llu busy_ms=%lu nt=%s", Ni, (unsigned long long)Rv, (unsigned long)g_busyMs, Ktx(Nt));
        if (KS_PROBE && g_relCpu != NULL) {              // 放行后经 dxgkrnl 的 CPU 只读映射读回（只 -ReleaseVia fence）
          Info(KS_N_SIGNAL, "step=busy_release_readback round=%u cpu_value=%llu", Ni, (unsigned long long)*g_relCpu);
        }
        if (Nt != 0) {                               // 放行被拒：停提交，拆除前的补放行兜底（每个等待都必须被放行）
          Fail(KS_N_SIGNAL, "step=busy_release round=%u value=%llu nt=%s note=refused; no further submits", Ni, (unsigned long long)Rv, Ktx(Nt));
          Stop = 1;
        }
      }
    }
    // 16. 多提交汇总（每上下文一行；只在 N > 1 时出现）
    if (N > 1) {
      for (Ki = 0; Ki < K; Ki++) {
        if (S->C[Ki].SubmitsOk == N && S->C[Ki].FenceTarget == N) {
          Pass(KS_N_SUBSUM, "step=multi_submit_summary ctx=%u submits=%u ok=%u signaled=%llu", Ki, N, S->C[Ki].SubmitsOk,
               (unsigned long long)S->C[Ki].FenceTarget);
        } else {
          Fail(KS_N_SUBSUM, "step=multi_submit_summary ctx=%u submits=%u ok=%u signaled=%llu note=submits stopped early (a submit or "
               "signal was refused above)", Ki, N, S->C[Ki].SubmitsOk, (unsigned long long)S->C[Ki].FenceTarget);
        }
      }
    }
  }

  // -Queues 的等待 / 读回 / 尾队列探针 / 判定（SMOKE-33）——不走下面的 14/15（那是每上下文单流口径）
  if (S->Q > 1u) {
    Ok = QueuesVerify(S);
    goto Out;
  }

  // 14+15+18+19：等待与读回只记不判，SMOKE-18 出判定，SMOKE-19 存活探测，然后照常拆除（观察模式下
  // 拆除行全 INFO）。RESULT 由 main 按 ObsVerdict/ObsNote 决定（观察到 → PASS，没观察到 → INFO，有 FAIL → FAIL）
  if (g_observe) {
    ObserveAfterSubmit(S);
    Ok = (g_fail == 0);
    goto Out;
  }

  // 14. CPU 等待（-Timeout）：每上下文等自己的 fence 到实际 signal 到的值（正常就是 N）；返回后核 fence 值恰好等于它
  //     （TDR 会把它置最大值，等待照样返回，18c §8.1 #12）。超时记 FAIL，照样走 15 读数据页
  for (Ki = 0; Ki < K; Ki++) {
    UINT64 Target = S->C[Ki].FenceTarget;
    UINT64 Now;

    if (Target == 0) {
      Info(KS_N_WAIT, "step=wait_from_cpu ctx=%u note=no signal was issued for this context (submit/signal failed above); skipping "
           "the wait", Ki);
      continue;
    }
    W = WaitFence(KS_N_WAIT, "wait_from_cpu", S->hDevice, WaitSyncOf(S, Ki), Target, g_timeoutMs, &Ms);
    Now = ReadFenceCpu(WaitCpuOf(S, Ki));
    if (W > 0 && Now == Target) {
      Pass(KS_N_WAIT, "step=wait_from_cpu ctx=%u path=%s value=%llu fence_now=%llu ms=%lu", Ki, ChainPathName(S->HwqPath),
           (unsigned long long)Target, (unsigned long long)Now, (unsigned long)Ms);
    } else if (W > 0) {
      Fail(KS_N_WAIT, "step=wait_from_cpu ctx=%u value=%llu fence_now=0x%llX ms=%lu note=%s", Ki, (unsigned long long)Target,
           (unsigned long long)Now, (unsigned long)Ms,
           Now == KS_FENCE_TDR ? "fence = UINT64_MAX: dxgkrnl TDR'ed the context (look for 'tdr:' / ResetFromTimeout in the KMD log)"
                               : "wait returned but the fence did not reach the signaled value");
    } else if (W < 0) {
      Fail(KS_N_WAIT, "step=wait_from_cpu ctx=%u value=%llu fence_now=0x%llX ms=%lu timeout_ms=%lu note=fence not signaled; reading "
           "the data page next, then tearing down", Ki, (unsigned long long)Target, (unsigned long long)Now, (unsigned long)Ms,
           (unsigned long)g_timeoutMs);
    }
    S->C[Ki].WaitOk = (W > 0 && Now == Target && Target == N);
  }

  // 15. Lock2 读数据页核对（等待失败/超时也读，板上定位用）：每上下文 [D+64k] == 已收下的提交数（全程即 N）且
  //     [D+64k+8] 低 32 位（iter status）== 0；各段 2 个字之外应仍是 0（只记）
  {
    uint64_t Page[KS_PAGE / 8u];
    unsigned Other = 0, J;
    void    *Cpu = NULL;

    if (!LockRw(S, 1, 0, Page, KS_PAGE / 8u, NULL, &Cpu)) {
      goto Out;
    }
    for (J = 0; J < KS_PAGE / 8u; J++) {
      if (Page[J] == 0 || ((J >> 3) < K && (J & 7u) <= 1u) || (g_busyMs != 0 && !g_relViaFence && J == KS_REL_OFF / 8u)) {
        continue;                                       // 各段的计数/状态字之外都应仍是 0（数据页里的放行字除外）
      }
      Other++;
    }
    for (Ki = 0; Ki < K; Ki++) {
      uint64_t D0 = Page[Ki * (KS_CTX_STRIDE / 8u)];
      uint64_t D8 = Page[Ki * (KS_CTX_STRIDE / 8u) + 1];
      unsigned Exp = S->C[Ki].SubmitsOk;

      if (D0 == (uint64_t)Exp && (D8 & 0xFFFFFFFFull) == 0) {
        Pass(KS_N_VERIFY, "step=verify ctx=%u cpu_va=%p data0=0x%016llX data8=0x%016llX other_nonzero_words=%u "
             "expect{data0=%u status=0} match=1", Ki, Cpu, (unsigned long long)D0, (unsigned long long)D8, Other, Exp);
        S->C[Ki].DataOk = (Exp == N);
      } else {
        Fail(KS_N_VERIFY, "step=verify ctx=%u cpu_va=%p data0=0x%016llX data8=0x%016llX other_nonzero_words=%u "
             "expect{data0=%u status=0} note=%s", Ki, Cpu, (unsigned long long)D0, (unsigned long long)D8, Other, Exp,
             D0 == 0 ? "GPU never ran the stream (job still Pending - level-1 table over the reservation not built? - not pushed, or CS fault before SYNC_ADD64)"
                     : (D0 < (uint64_t)Exp ? "counter below the submit count (some jobs never ran: KMD-side rejection, or still "
                       "pending when read)"
                                           : (D0 == (uint64_t)Exp ? "counter matches the submit count but iter status != 0 (CS fault "
                                             "/ error propagated)"
                                                                  : "unexpected counter value (stream ran more than once? stale "
                                                                    "page?)")));
      }
    }
  }

  // -MapAt（SMOKE-34）与 -DualMap（SMOKE-35）的判定——映射本身在步 6 已判（拒收即 FAIL），这里把"数据页真的
  // 经指定 VA / 第二 VA 走通了正常链"绑进判据（data_verified 取 15 步的 DataOk）
  if (g_mapAt || g_dualMap) {
    unsigned DO = 0, Di = S->DataIdx;

    for (Ki = 0; Ki < K; Ki++) {
      DO += (S->C[Ki].DataOk != 0);
    }
    if (g_mapAt) {
      if (S->A[2].Mapped && DO == K) {
        Pass(KS_N_MAPAT, "step=mapat_summary base=0x%llX va=0x%llX match=1 data_verified=%u/%u note=dxgkrnl accepted the "
             "explicit BaseAddress and the page-2 sub-range mapping carried the chain end to end",
             (unsigned long long)g_mapAtVa, (unsigned long long)S->A[2].Va, DO, K);
      } else {
        Fail(KS_N_MAPAT, "step=mapat_summary base=0x%llX va=0x%llX mapped=%d data_verified=%u/%u", (unsigned long long)g_mapAtVa,
             (unsigned long long)S->A[2].Va, S->A[2].Mapped, DO, K);
      }
    }
    if (g_dualMap) {
      if (S->A[Di].Mapped2 && S->A[Di].Va2 != S->A[Di].Va && DO == K) {
        Pass(KS_N_DUALMAP, "step=dualmap_summary alloc=%s va1=0x%llX va2=0x%llX distinct=1 data_verified=%u/%u note=one "
             "allocation, two VAs: streams wrote via va2 and Lock2 read the same physical page",
             S->A[Di].Name, (unsigned long long)S->A[Di].Va, (unsigned long long)S->A[Di].Va2, DO, K);
      } else {
        Fail(KS_N_DUALMAP, "step=dualmap_summary alloc=%s va1=0x%llX va2=0x%llX mapped2=%d distinct=%d data_verified=%u/%u",
             S->A[Di].Name, (unsigned long long)S->A[Di].Va, (unsigned long long)S->A[Di].Va2, S->A[Di].Mapped2,
             S->A[Di].Va2 != S->A[Di].Va, DO, K);
      }
    }
  }

  // 17. 多上下文汇总（只在 K > 1 时出现；有上下文建组被拒时整行 INFO，不判）
  if (K > 1) {
    unsigned FO = 0, DO = 0;

    for (Ki = 0; Ki < K; Ki++) {
      FO += (S->C[Ki].WaitOk != 0);
      DO += (S->C[Ki].DataOk != 0);
    }
    if (S->KReduced) {
      Info(KS_N_CTXSUM, "step=multi_context_summary contexts=%u of %u requested submits_per_ctx=%u total_submits=%u fences_ok=%u "
           "data_ok=%u note=partial run: a context create was refused", K, g_contexts, N, K * N, FO, DO);
    } else if (FO == K && DO == K) {
      Pass(KS_N_CTXSUM, "step=multi_context_summary contexts=%u submits_per_ctx=%u total_submits=%u fences_ok=%u data_ok=%u", K, N,
           K * N, FO, DO);
    } else {
      Fail(KS_N_CTXSUM, "step=multi_context_summary contexts=%u submits_per_ctx=%u total_submits=%u fences_ok=%u data_ok=%u note=%s",
           K, N, K * N, FO, DO, FO != K ? "some fence did not reach its target" : "some data segment did not verify");
    }
  }
  Ok = (g_fail == 0);

Out:
  ChildrenGate();                                            // -Children 子进程在拆除前"报到 → 等齐 → hold"（其余模式无操作）
  BystanderGate(S);                                           // 旁观者子进程"报到 → 等放行 → 第二次提交"（其余模式无操作）
  Teardown(S);
  return Ok;
}

// KMD 的 HIGH 特权门是 SeSinglePrivilegeCheck（只认"已启用"），管理员令牌里该特权缺省 Disabled：-Priority high/realtime
// 先在本进程令牌里启用（启不了照常往下跑，KMD 拒 = 非管理员的期望结果；realtime 启用了也必须被拒）
#pragma comment(lib, "advapi32.lib")
static void
EnableIncBasePriority (void)
{
  HANDLE           Tok;
  TOKEN_PRIVILEGES Tp = {1, {{{0, 0}, SE_PRIVILEGE_ENABLED}}};
  BOOL             Ok = FALSE;

  if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Tok)) {
    Ok = LookupPrivilegeValueA(NULL, "SeIncreaseBasePriorityPrivilege", &Tp.Privileges[0].Luid) &&
         AdjustTokenPrivileges(Tok, FALSE, &Tp, 0, NULL, NULL) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(Tok);
  }
  Info(KS_N_PLAN, "step=priority prio=%s privilege=%s", KS_PRIORITY_NAMES[g_priority], Ok ? "enabled" : "not_enabled");
}

static void
Usage (void)
{
  Say("usage: %s [-DryRun] [-Adapter <luid-hex | high:low>] [-Timeout <ms, default %u>] [-Submits <n, default 1>] "
      "[-Contexts <k, default 1>] [-Fault | -Hang [-Contexts <k>] [-HoldMs <ms> [-Resubmit]] [-GroupState]] "
      "[-Kill <n> [-KillDelay <ms> [-KillSharedCounters]]] [-Children <k> [-HoldMs <ms>]] [-Queues <k>] [-MapAt [<va>]] [-DualMap] [-Wbs] "
      "[-Priority <low|medium|high|realtime>] [-BusyMs <ms> [-Duration <s>] [-WaitOp ge|gt] [-ReleaseVia alloc|fence]] [-VaReuse [-Rounds <n>]] "
      "[-LongMs <ms>] [-FatalPreempt] [-Hang -Bystanders <k>] [-hwqueue [-prio]]", KS_TOOL, KS_DEFAULT_TIMEOUT);
  Say("  -hwqueue  two CreateContextVirtual contexts (Flags.HwQueueSupported when HwSchEnabled), one CreateHwQueue each, N SubmitCommandToHwQueue calls per queue");
  Say("            (N = -Submits, default 4), wait each queue's progress fence and verify its offscreen SYNC_ADD64 count.");
  Say("            Requires HwSchEnabled=1; otherwise prints the English reason, RESULT INFO and exits 2 (skip). No window.");
  Say("  -prio     with -hwqueue: context 0 is LOW and context 1 is HIGH. LOW submits N wait-then-add streams first;");
  Say("            HIGH must finish its N normal streams before the tool releases LOW, then both results are verified.");
  Say("            Run as administrator so the tool can enable SeIncreaseBasePriorityPrivilege for the HIGH context.");
  Say("  -DryRun   stop after CreateContextVirtual (no fence, no SubmitCommand), then tear down");
  Say("  -UpdateVa reserve GPU VA ranges and update page tables through D3DKMTUpdateGpuVirtualAddress:");
  Say("            updva_map (1 MiB reserve, alloc block 2 -> reserved block 3, CS write), updva_rows (8 rows of 8 KiB");
  Say("            at 1 MiB stride), updva_repeat (64 KiB allocation repeated over 512 KiB, CS touches block 5),");
  Say("            updva_unmap (UNMAP NoAccess then MAP again), updva_copy (COPY one reservation's mapping into");
  Say("            another), updva_fence (a longer CS signals fence N, the update uses N, the read CS runs after N+1).");
  Say("            Every item submits a CS and verifies the allocation through D3DKMTLock2. One line per item:");
  Say("            'TEST updva_<name> PASS|FAIL nt=0x...'; the last line is RESULT. -DryRun prints the plan only.");
  Say("  -TestContext create one context with Flags.TestContext=1 (node 0, otherwise the same as the default chain) and");
  Say("            print 'TESTCTX status=0x<NTSTATUS>'. The expectation follows the driver version (KMTQAITYPE_DRIVERVERSION,");
  Say("            a failed query is FAIL). WDDM 3.2 and later: refused -> 'TEST testctx_refused PASS status=0x...';");
  Say("            created -> the context is destroyed and 'TEST testctx_refused FAIL ...'. Below WDDM 3.2 the kernel flag");
  Say("            bit is Reserved: 'TEST testctx_refused SKIP ...' (not a failure) and the context must be created and");
  Say("            destroyed: 'TEST testctx_accepted_as_normal PASS|FAIL'. Except after testctx_refused FAIL, a normal");
  Say("            context is then created and destroyed: 'TEST testctx_device_usable PASS|FAIL'. The last line is RESULT;");
  Say("            excludes every other mode (usage error, exit 2).");
  Say("  -Submits  n consecutive SubmitCommand calls per context (1..64); SYNC_ADD64 accumulates, so [D] == n afterwards");
  Say("  -Contexts k contexts sharing the CS/data pages, round-robin submits, one monitored fence each (1..16)");
  Say("  -Kill n   parent mode: n rounds; each spawns a `-Child <pid> <round>` running the chain, kills it");
  Say("            (TerminateProcess 0xDEAD) killdelay+(round-1)*%u ms after its first successful submit, settles", KS_KILL_STEP_MS);
  Say("            (300 ms + 0xE01 reads until two equal, max %u ms), then reruns a 2-context/4-submit chain as", KS_SETTLE_MAX_MS);
  Say("            liveness; the 0xE01 deltas across the whole run must balance, or only destroyed == freed with");
  Say("            -KillSharedCounters (the create/destroy deltas become INFO: dwm composes on the GPU)");
  Say("  -KillDelay base kill delay in ms (default %u, 0..60000); -Child <ppid> <i> is internal (spawned by -Kill)", KS_KILL_DELAY_MS);
  Say("  -KillSharedCounters  -Kill only: the 0xE01 counters are device-global. dwm composes on the GPU on the new display path,");
  Say("            so its device/allocation rebuilds after a timeout recovery move the create/destroy deltas of the whole run. With");
  Say("            this switch the context/kobj/alloc create-destroy deltas are INFO (each diff printed, with this reason) and");
  Say("            alloc destroyed == freed is still judged; without it all three pairs plus destroyed == freed must balance");
  Say("  -Children k parent mode: k children (1..16) RESIDENT AT ONCE via `-Child <pid> <i> -ChildHold <ms>` - each opens");
  Say("            the adapter, creates 1 device + 1 context (its own VM), submits, waits the fence, verifies the readback (a");
  Say("            fence timeout = FAIL + clean teardown) and reports; the go is released only after EVERY child arrived or");
  Say("            exited, so all k hold -HoldMs together then tear down in the usual order; exit codes summarized (RESULT");
  Say("            pass=/fail=) and the 0xE01 balance judged after all exit (kill_balance + process/leaf, SMOKE-37/38); excludes");
  Say("            -Kill/-Fault/-Hang/-Child/-Contexts > 1 (exit 2); -ChildHold internal; no adapter: each child FAILs at open");
  Say("  -Bystanders k  -Hang: k bystander processes (1..16, `-BystanderChild <pid> <i>` internal), each with its OWN device and");
  Say("            context: one normal stream + fence before the culprit hangs; the culprit device/context stay open in a 3 s");
  Say("            internal hold (0xE01 polled) so the reset reaches its group; after teardown the go is released and each does a");
  Say("            second normal stream post-recovery; SMOKE-42 per bystander, SMOKE-43 prints bystanders_alive=n/k, the RESULT");
  Say("            line carries the same count; exit 0 = every bystander survived, 1 = at least one lost its device (expected");
  Say("            with EngineReset off); -DryRun prints the plan only; excludes -Contexts/-HoldMs/-Children/-Kill/-GroupState");
  Say("            and the other mode switches (exit 2)");
  Say("  -Share    cross-process shared allocation. The parent creates a");
  Say("            CreateResource|CreateShared|NtSecuritySharing allocation (F_UNCACHED, no F_EXCLUSIVE), CPU-writes a source pattern,");
  Say("            D3DKMTShareObjects -> NT handle, spawns one child (internal -ShareChild, handle inherited) that opens it on its OWN");
  Say("            device/context, maps its own GPU VA and has the GPU read the source / write the result half (SMOKE-40). Judged:");
  Say("            child exit, parent readback, one more parent submit after the child exits, 0xE01 open/close balance; excludes the");
  Say("            other mode switches (exit 2)");
  Say("  -Fault    observational: the stream writes an unmapped VA (data page VA + 1 MiB) -> MMU page fault ->");
  Say("            group killed -> DMA_PAGE_FAULTED; single submit; -Timeout defaults to %u in this mode", KS_OBS_TIMEOUT_MS);
  Say("            with hardware scheduling the driver posts the job's own value to the progress fence, so SMOKE-18");
  Say("            judges from the culprit group instead: 0xC0A reads state&FATAL_FAULT with fatal_queues != 0 -> PASS");
  Say("            step=fault_observed, else INFO step=fault_unconfirmed");
  Say("  -Hang     observational: the stream is a never-satisfiable SYNC_WAIT64 -> expect a VidSch TDR within 2..5 s;");
  Say("            with the desktop busy the KMD's own 5 s job timeout may finish it first: SMOKE-18 PASS");
  Say("            step=job_timeout_observed then (wait_ms >= 1 s, 0xE01 reset_engine/reset_from_timeout/restart_from_timeout/");
  Say("            collect_dbg_info unchanged, and the kill was reported so the system put this device in error:");
  Say("            device_removed=1 = fence UINT64_MAX or D3DKMTGetDeviceState not ACTIVE; a device still active is");
  Say("            FAIL step=job_timeout_unreported); other devices are not affected (alive_probe);");
  Say("            -Fault/-Hang exclude each other and -Submits (usage error, exit 2); -Contexts is hang-only:");
  Say("            k=2..16 -> hang_multi (innocents 1..k-1 each run ONE normal stream first, SMOKE-14/15/17 judged; context 0");
  Say("            hangs last, SMOKE-18 judged as for a single context); k=1 = the plain single-context chain (same as not passing -Contexts)");
  Say("  -HoldMs n  -Hang: after the wait/verdict (fence UINT64_MAX) and before teardown, keep the hung");
  Say("            context/device open for n ms (0..%u, default 0 = no hold) so the TDR's ResetFromTimeout meets", KS_HOLD_MAX_MS);
  Say("            the group still on its slot; a separate monitor device polls 0xE01 every %u ms (SMOKE-30,", KS_HOLD_STEP_MS);
  Say("            printed on change); in hold mode the alive_probe open/create/0xE01 must succeed, otherwise FAIL;");
  Say("            hang_multi keeps all k contexts up: expect 'pre-reset (reason 8): k groups lost' in the KMD log;");
  Say("            -Children: the k children hold together for n ms after the go (no 0xE01 polling - the parent settles)");
  Say("  -Resubmit  -Hang -HoldMs only: after the hold, one normal SubmitCommand + signal on the SAME lost");
  Say("            context, a fence wait <= %u ms + slot readback if accepted, then one CreateContextVirtual", KS_RESUB_WAIT_MS);
  Say("            on the same device (SMOKE-31, all INFO; the prewritten slot is %u, or k in hang_multi)", KS_RESUB_SLOT);
  Say("  -GroupState  -Fault/-Hang only (else usage error, exit 2): after SMOKE-18, before the hold, send 0xC0A with the");
  Say("            context's hContext (SMOKE-32): -Fault judged (channel 0 + state&FATAL_FAULT + fatal_queues!=0 -> PASS,");
  Say("            else FAIL); -Hang records only (incl. innocents 1..k-1, DEVICE_REMOVED); a final call WITHOUT hContext");
  Say("            must return envelope EINVAL (judged)");
  Say("  -Queues k  one context with k queues (1..8, default 1; forces single context): RKG_CTX_PRIV.QueueCount=k, ONE");
  Say("            SubmitCommand per round carrying k independent streams (CS page segment i*64 B; queue i adds i+1 to");
  Say("            [D+16i]); slot i == n*(i+1) after -Submits n; plus one last-queue-only submit (QueueIndex=k-1); k above");
  Say("            the board cs_slot_count (printed by the csif_info step) must be refused by the KMD: INFO, not FAIL;");
  Say("            combines with -Submits/-Timeout; excludes -Contexts/-Fault/-Hang/-Kill (SMOKE-33)");
  Say("  -MapAt [va] third allocation of 2 pages, page 2 mapped at the explicit BaseAddress va (default 0x40000000 = 1 GiB,");
  Say("            clear of the KMD reservation [2,258) MiB and VidMm's default [0x10000,1G) region); the chain then uses");
  Say("            that VA as its data page; refused or VA mismatch -> FAIL with nt + returned VA (SMOKE-34)");
  Say("  -DualMap   map the data-page allocation a SECOND time (VidMm picks the VA): streams write via the second VA,");
  Say("            Lock2 reads the allocation - same physical page; teardown frees both VAs; combinable with -MapAt (SMOKE-35)");
  Say("  -Wbs       WAIT_BEFORE_SIGNAL: forces -Contexts 2; A=C0 issues WaitFromGpu(F,N+1) then a normal CS; a 300 ms poll");
  Say("            must show it NOT completed; then F=N+1 is signaled - round 1 SignalFromCpu, round 2 B's normal CS + its");
  Say("            SignalFromGpu; A must complete within 1 s (SMOKE-36). Every wait <= 1 s: no wait can outlive TdrDelay,");
  Say("            and the teardown (DestroyContext reaps the waiting submission) always runs");
  Say("  -BusyMs n  every submit's stream first waits (SYNC_WAIT64) on a shared release word (see -ReleaseVia); the host");
  Say("            sleeps n ms (1..%u) and writes the round number to release all waiters, then the stream does its ADD64 - keeps", KS_BUSY_MAX_MS);
  Say("            the groups busy (long jobs under VidSch preemption); needs the KMD's stall kick (StallKickMs); -Children inherit it");
  Say("  -Duration s keep submitting whole rounds for ~s seconds (1..3600) instead of -Submits rounds; one 64 B stream slot");
  Say("            per round per context is prewritten at build time (the fence value only grows, slots cannot be reused)");
  Say("  -WaitOp ge|gt (diag, needs -BusyMs) busy-wait condition: ge = Gequal(5) >= r (default), gt = Greater(1) > r-1");
  Say("  -ReleaseVia alloc|fence (needs -BusyMs) where the release word lives: alloc (default) = data page +0x%X of the", KS_REL_OFF);
  Say("            tool's own F_UNCACHED allocation (GPU NC, CPU WC; written via Lock2 + MemoryBarrier); fence = the old shared");
  Say("            monitored fence (dxgkrnl page, CPU-cached on this platform: release latency is random); giving -WaitOp or");
  Say("            -ReleaseVia also prints probes (Lock2/fence CPU-map protect, release word, per-release fence readback)");
  Say("  -VaReuse [-Rounds n] AUTO-VA reuse after DestroyAllocation2 (flags 0) with a busy job in flight vs idle, 64 KiB and");
  Say("            2 MiB, n rounds each (1..%u, default 20); RESULT PASS|FAIL|INCONCLUSIVE, exit 0/1/3; excludes the other modes", KS_VR_MAX_ROUNDS);
  Say("  -LongMs n mid-packet preemption test (%u..%u ms, e.g. 3000): context 0 runs ONE long packet - a pure command-stream", KS_LP_MIN_MS, KS_LP_MAX_MS);
  Say("            loop (ADD_IMMEDIATE32/BRANCH, no shader, no SYNC_WAIT) calibrated to ~n ms by %u same-shape packets (median rate) taken", KS_LP_CAL_SAMPLES);
  Say("            under the same preemption load as the run: context 1 already keeps its %u short packets in flight while the packets", KS_LP_INFLIGHT);
  Say("            are timed (an idle-GPU rate overruns the target by more than a third on the board); context 1 then keeps those");
  Say("            short SYNC_ADD64 packets in flight and times each one (submit -> fence). Side effects prove");
  Say("            exactly-once: [D] start +1, [D+16] end +1, [D+32] +1 per outer loop (%u); each short packet adds its own", KS_LP_OUTER);
  Say("            sequence number to slot ((seq-1) mod %u) of the data-page slot array (16 B per slot: the sum of the seqs", KS_LP_SLOTS);
  Say("            assigned to it + the ADD's iter status). A slot sum short of its seqs means a lost GPU write: one");
  Say("            step=short_missing line per bad slot (slot, seq, fence, submit/complete times, preempt-counter delta");
  Say("            between them) after a 100 ms recheck - a deficit that survives the recheck is a lost write, one that");
  Say("            disappears means the first readback was too early. SMOKE-41");
  Say("            prints long_done, exactly_once, job_timeout, short max/avg latency, device_lost, plus ratio (long_ms / target_ms)");
  Say("            and ratio_ok (within +-%u%%); out of range prints one step=long_target_miss line with object, field and value.", (unsigned)(KS_LP_RATIO_LIMIT * 100.0));
  Say("            ratio and ratio_ok are recorded only, not PASS conditions. PASS needs long_done=1, exactly_once=1,");
  Say("            job_timeout=0, short_submitted = short_done with every slot sum complete (short_missing=0), device_lost=0,");
  Say("            and short_max*4 < long_ms");
  Say("            (latency_ok); keep n above the 2000 ms TdrDelay and below the %u ms in-slot job timeout (above it the KMD", KS_LP_JOB_TIMEOUT_MS);
  Say("            kills the packet and the run is judged job_timeout); the last line is RESULT PASS|FAIL. Excludes the other mode");
  Say("            switches, -Contexts, -Submits and -DryRun");
  Say("  -FatalPreempt CS fatal error meets a preemption request: context 0 submits a self-calling CALL stream (MOVE48 r92:r93");
  Say("            = the stream itself, MOVE32 r94 = 24, CALL r92:r93,r94 -> CS_FATAL exception 0x4a); context 1 first submits %u", KS_FP_BLOCKERS);
  Say("            blockers that wait on the data-page release word, so one occupies the GPU and the rest queue in VidSch -> VidSch");
  Say("            preempts the running group. Before the first blocker submit (a Level 2 escape waits for an idle GPU) the");
  Say("            tool arms the ENGINE_CTL op 5 test hook (admin) so the scheduler thread holds the next CS fatal for %u ms; the", KS_FP_DEFER_MS);
  Say("            fatal stream follows the blocker start (waited for up to %u ms), the release word is written %u ms after the", KS_FP_START_MS, KS_FP_RELEASE_MS);
  Say("            fatal submit (> defer + the 100 ms suspend cap, < the 2 s TdrDelay) and the %u ms window still covers the quantum,", KS_FP_WINDOW_MS);
  Say("            the suspend timeout and a whole-adapter reset; one normal submit then proves the competing group still works.");
  Say("            fatal_timeline prints each step in ms relative to the blocker start. Context 0 runs on a device of its own");
  Say("            (the kill is reported and the system puts that device in error: fatal_culprit culprit_removed=1); context 1,");
  Say("            the allocations and the release word stay on the main device.");
  Say("            SMOKE-44 prints the facts; the KMD log is the judge ('deferred by the test hook' + 'suspend ended ... pending");
  Say("            fatal error'). PASS = the competing device and group survived, INFO = that device lost. Excludes the other");
  Say("            mode switches, -Contexts/-Submits/-DryRun");
  Say("  -powercycle <N> escape 0x813 (warm) N times, one round every %u ms, while one thread keeps", KS_PC_INTERVAL_MS);
  Say("            submitting the 24 B stream with a %u ms gap between submits (each completion adds 1 to the data page;", KS_PC_SUBMIT_GAP_MS);
  Say("            the gap keeps the per-round D-level log far below the 2 MB ring). Per round: the sync-object sequence");
  Say("            stays monotonic, the job result is correct ([D] == completed), the device is still there (0xE01 readable).");
  Say("            Sends OffMs %u. Needs the PowerCycleTest switch = 1 (StartDevice reads it) and admin. One 'TEST powercycle", KS_PC_OFF_MS);
  Say("            <i> PASS|FAIL ...' line per round, last line 'RESULT pass=<n> fail=<n> exit=<n>'");
  Say("  -coldcycle one cold round; a round count is not accepted (N > 1 is a usage error, see below). Every group is");
  Say("            terminated, so the submitting thread is held at the round boundary; the round also checks that every group was");
  Say("            terminated and that the old context is invalid (submit/signal/wait fails, or the fence reads UINT64_MAX). It");
  Say("            then builds a new device with a whole submit chain on the same adapter, submits one job, and checks");
  Say("            data == baseline + 1 and the fence value 1. The driver cannot remove its own device (only PnP does), so");
  Say("            'device gone' is not part of this chain. The round leaves the calling device in the error state, so run one");
  Say("            round per process. Excludes the other mode switches, -Contexts/-Submits/-Queues>1/-MapAt/-DualMap/-Wbs/");
  Say("            -HoldMs/-Resubmit");
  Say("  -idlegap <ms> [-Rounds <N>] exercise runtime power: one job, then <ms> ms idle, per round (%u..%u ms; default %u",
      KS_IG_MIN_MS, KS_IG_MAX_MS, KS_IG_DEFAULT_ROUNDS);
  Say("            rounds, -Rounds 1..%u). Each round submits the 24 B stream on context 0 (hardware queue when the OS", KS_VR_MAX_ROUNDS);
  Say("            enabled hardware scheduling), waits for it and checks [D] == completed jobs. One 'TEST idlegap <i>");
  Say("            PASS|FAIL seq=<n> data=<n> wait_ms=<n> errors=<n>' line per round (wait_ms = submit to completion, it");
  Say("            includes the GPU power-on when the gap powered it off), last line 'RESULT pass=<p> fail=<f> exit=<e>'.");
  Say("            Offscreen; the kernel log tells whether the GPU powered off. Excludes the other mode switches");
  Say("  -Priority low|medium|high|realtime: RKG_CTX_PRIV.GroupPriority (default medium); high needs the");
  Say("            SeIncreaseBasePriorityPrivilege (admin; the tool enables it), realtime must fail ACCESS_DENIED; -Children inherit it");
  Say("  output    SMOKE-<nn> PASS|FAIL|INFO step=... lines (16/17 = stress summaries, 18 = fault/hang verdict,");
  Say("            19 = alive probe, 28/29 = kill round/summary, 30 = hold poll, 31 = resubmit, 32 = group state,");
  Say("            33 = queues, 34 = mapat, 35 = dualmap, 36 = wbs, 37 = children round, 38 = children summary, 41 = long,");
  Say("            42 = bystander, 43 = bystanders summary, 44 = fatal preempt, 45 = power cycle, 47 = updateva,");
  Say("            49 = idle gap), power cycle and idle gap rounds print 'TEST powercycle|idlegap <i> PASS|FAIL ...' and");
  Say("            RESULT pass=/fail=/exit=;");
  Say("            last line RESULT PASS|FAIL|INFO; exit 0 = no FAIL, 1 = FAIL, 2 = usage");
}

int
main (int Argc, char **Argv)
{
  SMOKE S;
  int   I, Have, Ok;

  for (I = 1; I < Argc; I++) {
    if (_stricmp(Argv[I], "-DryRun") == 0) {
      g_dryRun = 1;
    } else if (_stricmp(Argv[I], "-UpdateVa") == 0) {
      g_updateVa = 1;
    } else if (_stricmp(Argv[I], "-TestContext") == 0) {
      g_testCtx = 1;
    } else if (_stricmp(Argv[I], "-selftest-hwqgate") == 0) {   // 隐藏自测入口，不进用法
      return HwqGateSelftest();
    } else if (_stricmp(Argv[I], "-selftest-chainpath") == 0) {  // 缺省各模式的路径判定，隐藏自测入口，不进用法
      return ChainPathSelftest();
    } else if (_stricmp(Argv[I], "-selftest-devstate") == 0) {   // 出错设备的置错判定与 -Hang 作业超时收尾，隐藏自测入口
      return DevStateSelftest();
    } else if (_stricmp(Argv[I], "-hwqueue") == 0) {
      g_hwQueue = 1;
    } else if (_stricmp(Argv[I], "-prio") == 0) {
      g_hwPrio = 1;
    } else if (_stricmp(Argv[I], "-Fault") == 0) {
      g_faultMode = 1;
    } else if (_stricmp(Argv[I], "-Hang") == 0) {
      g_hangMode = 1;
    } else if (_stricmp(Argv[I], "-Adapter") == 0 && I + 1 < Argc) {
      strncpy(g_adapterArg, Argv[++I], sizeof(g_adapterArg) - 1);
      g_adapterArg[sizeof(g_adapterArg) - 1] = '\0';
    } else if (_stricmp(Argv[I], "-Timeout") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > 600000ul) {
        Say("%s: bad -Timeout \"%s\" (1..600000 ms)", KS_TOOL, Argv[I]);
        return 2;
      }
      g_timeoutMs = (DWORD)V;
      g_timeoutGiven = 1;
    } else if (_stricmp(Argv[I], "-Submits") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_MAX_SUBMITS) {
        Say("%s: bad -Submits \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_MAX_SUBMITS);
        return 2;
      }
      g_submits = (DWORD)V;
      g_submitsGiven = 1;
    } else if (_stricmp(Argv[I], "-Contexts") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_MAX_CONTEXTS) {
        Say("%s: bad -Contexts \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_MAX_CONTEXTS);
        return 2;
      }
      g_contexts = (DWORD)V;
      g_contextsGiven = 1;
    } else if (_stricmp(Argv[I], "-Kill") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_KILL_MAX) {
        Say("%s: bad -Kill \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_KILL_MAX);
        return 2;
      }
      g_kill = (int)V;
    } else if (_stricmp(Argv[I], "-KillDelay") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V > 60000ul) {
        Say("%s: bad -KillDelay \"%s\" (0..60000 ms)", KS_TOOL, Argv[I]);
        return 2;
      }
      g_killDelay = (DWORD)V;
      g_killDelayGiven = 1;
    } else if (_stricmp(Argv[I], "-KillSharedCounters") == 0) {   // -Kill 的平衡判据放宽（全局计数含 dwm）
      g_killSharedCounters = 1;
    } else if (_stricmp(Argv[I], "-Child") == 0 && I + 2 < Argc) {
      char         *End;
      unsigned long P = strtoul(Argv[++I], &End, 0);
      long          C;

      if (End == Argv[I] || *End != '\0' || P == 0) {
        Say("%s: bad -Child ppid \"%s\"", KS_TOOL, Argv[I]);
        return 2;
      }
      C = strtol(Argv[++I], &End, 0);
      if (End == Argv[I] || *End != '\0' || C < 1 || C > (long)KS_KILL_MAX) {
        Say("%s: bad -Child index \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_KILL_MAX);
        return 2;
      }
      g_childPpid = (DWORD)P;
      g_childIndex = (int)C;
    } else if (_stricmp(Argv[I], "-Children") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_CHILDREN_MAX) {
        Say("%s: bad -Children \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_CHILDREN_MAX);
        return 2;
      }
      g_children = (int)V;
    } else if (_stricmp(Argv[I], "-Bystanders") == 0 && I + 1 < Argc) {   // 旁观者轮（要 -Hang）
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_BYSTANDERS_MAX) {
        Say("%s: bad -Bystanders \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_BYSTANDERS_MAX);
        return 2;
      }
      g_bystanders = (int)V;
    } else if (_stricmp(Argv[I], "-BystanderChild") == 0 && I + 2 < Argc) {   // 内部参数（父进程起子进程时带）
      char         *End;
      unsigned long P = strtoul(Argv[++I], &End, 0);
      long          C;

      if (End == Argv[I] || *End != '\0' || P == 0) {
        Say("%s: bad -BystanderChild ppid \"%s\"", KS_TOOL, Argv[I]);
        return 2;
      }
      C = strtol(Argv[++I], &End, 0);
      if (End == Argv[I] || *End != '\0' || C < 1 || C > (long)KS_BYSTANDERS_MAX) {
        Say("%s: bad -BystanderChild index \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_BYSTANDERS_MAX);
        return 2;
      }
      g_childPpid = (DWORD)P;
      g_bystanderIdx = (int)C;
    } else if (_stricmp(Argv[I], "-ChildHold") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V > KS_HOLD_MAX_MS) {
        Say("%s: bad -ChildHold \"%s\" (0..%u ms)", KS_TOOL, Argv[I], KS_HOLD_MAX_MS);
        return 2;
      }
      g_childHoldMs = (DWORD)V;
      g_childHoldGiven = 1;
    } else if (_stricmp(Argv[I], "-HoldMs") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V > KS_HOLD_MAX_MS) {
        Say("%s: bad -HoldMs \"%s\" (0..%u ms)", KS_TOOL, Argv[I], KS_HOLD_MAX_MS);
        return 2;
      }
      g_holdMs = (DWORD)V;
      g_holdMsGiven = 1;
    } else if ((_stricmp(Argv[I], "-BusyMs") == 0 || _stricmp(Argv[I], "-Duration") == 0) && I + 1 < Argc) {
      int            Busy = (_stricmp(Argv[I], "-BusyMs") == 0);
      char          *End;
      unsigned long  V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > (Busy ? KS_BUSY_MAX_MS : 3600u)) {
        Say("%s: bad %s \"%s\" (1..%u)", KS_TOOL, Busy ? "-BusyMs" : "-Duration", Argv[I], Busy ? KS_BUSY_MAX_MS : 3600u);
        return 2;
      }
      if (Busy) { g_busyMs = (DWORD)V; g_busyGiven = 1; } else { g_durationS = (DWORD)V; g_durationGiven = 1; }
    } else if (_stricmp(Argv[I], "-WaitOp") == 0 && I + 1 < Argc) {   // 忙流 SYNC_WAIT64 的条件（缺省 ge = 现状）
      ++I;
      if (_stricmp(Argv[I], "ge") != 0 && _stricmp(Argv[I], "gt") != 0) {
        Say("%s: bad -WaitOp \"%s\" (ge|gt)", KS_TOOL, Argv[I]);
        return 2;
      }
      g_waitGt = (_stricmp(Argv[I], "gt") == 0);
      g_waitOpGiven = 1;
    } else if (_stricmp(Argv[I], "-ReleaseVia") == 0 && I + 1 < Argc) {   // 放行字放哪（缺省 alloc）
      ++I;
      if (_stricmp(Argv[I], "alloc") != 0 && _stricmp(Argv[I], "fence") != 0) {
        Say("%s: bad -ReleaseVia \"%s\" (alloc|fence)", KS_TOOL, Argv[I]);
        return 2;
      }
      g_relViaFence = (_stricmp(Argv[I], "fence") == 0);
      g_relViaGiven = 1;
    } else if (_stricmp(Argv[I], "-Resubmit") == 0) {
      g_resubmit = 1;
    } else if (_stricmp(Argv[I], "-GroupState") == 0) {
      g_groupState = 1;
    } else if (_stricmp(Argv[I], "-Queues") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > 8ul) {
        Say("%s: bad -Queues \"%s\" (1..8)", KS_TOOL, Argv[I]);
        return 2;
      }
      g_queues = (DWORD)V;
      g_queuesGiven = 1;
    } else if (_stricmp(Argv[I], "-Priority") == 0 && I + 1 < Argc) {
      I++;
      for (g_priority = 0; g_priority < 4u && _stricmp(Argv[I], KS_PRIORITY_NAMES[g_priority]) != 0; g_priority++) {
      }
      if (g_priority == 4u) {
        Say("%s: bad -Priority \"%s\" (low|medium|high|realtime)", KS_TOOL, Argv[I]);
        return 2;
      }
    } else if (_stricmp(Argv[I], "-MapAt") == 0) {
      g_mapAt = 1;
      if (I + 1 < Argc && Argv[I + 1][0] != '\0' && Argv[I + 1][0] != '-') {   // 可选值：下一参数整个是十六进制数才吃掉
        char              *End;
        unsigned long long V = strtoull(Argv[I + 1], &End, 16);

        if (End != Argv[I + 1] && *End == '\0' && V != 0) {
          g_mapAtVa = V;
          I++;
        } else if (*End == '\0' && End != Argv[I + 1]) {
          Say("%s: bad -MapAt va \"%s\" (nonzero hex)", KS_TOOL, Argv[I + 1]);
          return 2;
        }
      }
    } else if (_stricmp(Argv[I], "-DualMap") == 0) {
      g_dualMap = 1;
    } else if (_stricmp(Argv[I], "-Wbs") == 0) {
      g_wbs = 1;
    } else if (_stricmp(Argv[I], "-VaReuse") == 0) {   // 地址复用轮
      g_vaReuse = 1;
    } else if (_stricmp(Argv[I], "-Rounds") == 0 && I + 1 < Argc) {
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_VR_MAX_ROUNDS) {
        Say("%s: bad -Rounds \"%s\" (1..%u)", KS_TOOL, Argv[I], KS_VR_MAX_ROUNDS);
        return 2;
      }
      g_vrRounds = (DWORD)V;
      g_vrRoundsGiven = 1;
    } else if (_stricmp(Argv[I], "-LongMs") == 0 && I + 1 < Argc) {   // 长任务中途抢占
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < KS_LP_MIN_MS || V > KS_LP_MAX_MS) {
        Say("%s: bad -LongMs \"%s\" (%u..%u ms)", KS_TOOL, Argv[I], KS_LP_MIN_MS, KS_LP_MAX_MS);
        return 2;
      }
      g_longMs = (DWORD)V;
    } else if (_stricmp(Argv[I], "-FatalPreempt") == 0) {   // CS 致命错误与挂起请求同时发生
      g_fatalPreempt = 1;
    } else if (_stricmp(Argv[I], "-PowerCycle") == 0 && I + 1 < Argc) {   // 温电源循环 N 次
      char         *End;
      unsigned long V = strtoul(Argv[++I], &End, 0);

      if (End == Argv[I] || *End != '\0' || V < 1 || V > KS_PC_MAX_ROUNDS) {
        Say("%s: bad -powercycle \"%s\" (1..%u rounds)", KS_TOOL, Argv[I], KS_PC_MAX_ROUNDS);
        return 2;
      }
      g_pcRounds = (int)V;
      g_pcCold = 0;
    } else if (_stricmp(Argv[I], "-IdleGap") == 0) {   // 每轮一个作业、之后空闲 <ms>；缺值与越界都是用法错
      char         *End;
      unsigned long V = 0;

      if (I + 1 >= Argc) {
        Say("%s: -idlegap needs a value (%u..%u ms)", KS_TOOL, KS_IG_MIN_MS, KS_IG_MAX_MS);
        return 2;
      }
      V = strtoul(Argv[++I], &End, 0);
      if (End == Argv[I] || *End != '\0' || V < KS_IG_MIN_MS || V > KS_IG_MAX_MS) {
        Say("%s: bad -idlegap \"%s\" (%u..%u ms)", KS_TOOL, Argv[I], KS_IG_MIN_MS, KS_IG_MAX_MS);
        return 2;
      }
      g_igMs = (DWORD)V;
    } else if (_stricmp(Argv[I], "-ColdCycle") == 0) {   // 冷模式；轮数可省（缺省 1）
      unsigned long V = 1;

      if (I + 1 < Argc && Argv[I + 1][0] != '-' && Argv[I + 1][0] != '\0') {
        char *End;

        V = strtoul(Argv[++I], &End, 0);
        if (End == Argv[I] || *End != '\0' || V < 1) {
          Say("%s: bad -coldcycle \"%s\" (1 round)", KS_TOOL, Argv[I]);
          return 2;
        }
      }
      // 冷模式只跑 1 轮。每轮都会终止全部组并让调用设备进入错误状态，同一进程里的下一轮既没有活着的旧链
      // 可终止，也没有能发 0x813 的设备，判据只能是假通过。按"拒绝要写原因"写出项、取值与理由。
      if (V > 1) {
        Say("%s: -coldcycle %lu refused: rounds=%lu, the cold mode runs 1 round per process; each round terminates every group "
            "and the cold-lost faults put the calling device into the error state, so a second round would have no live old "
            "chain and no device left to send 0x813 (run one round per invocation)", KS_TOOL, V, V);
        return 2;
      }
      g_pcRounds = (int)V;
      g_pcCold = 1;
    } else if (_stricmp(Argv[I], "-Share") == 0) {   // 跨进程共享分配冒烟（父进程模式）
      g_share = 1;
    } else if (_stricmp(Argv[I], "-ShareChild") == 0 && I + 1 < Argc) {   // 内部参数（-Share 父进程起子进程时带）
      char              *End;
      unsigned long long V = strtoull(Argv[++I], &End, 16);

      if (End == Argv[I] || *End != '\0' || V == 0) {
        Say("%s: bad -ShareChild nt handle \"%s\" (nonzero hex)", KS_TOOL, Argv[I]);
        return 2;
      }
      g_shareNt = (uint64_t)V;
    } else if (_stricmp(Argv[I], "-?") == 0) {
      Usage();
      return 0;
    } else {
      Usage();
      return 2;
    }
  }

  // 硬件队列链固定两个上下文、各一个队列。-Submits 控制每队列的串长（缺省 4），其余改链形的开关不组合。
  if (g_hwPrio && !g_hwQueue) {
    Say("%s: -prio only makes sense with -hwqueue (it compares LOW against HIGH context completion order)", KS_TOOL);
    return 2;
  }
  if (g_hwQueue && (g_faultMode || g_hangMode || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_bystanders > 0 ||
      g_bystanderIdx > 0 || g_share || g_shareNt != 0 || g_vaReuse || g_longMs != 0 || g_fatalPreempt || g_pcRounds > 0 ||
      g_contextsGiven || g_queuesGiven || g_mapAt || g_dualMap || g_wbs || g_busyGiven || g_durationGiven || g_groupState ||
      g_holdMsGiven || g_resubmit)) {
    Say("%s: -hwqueue runs its own two-context chain; exclude fault/hang/process/share/other queue modes, -Contexts and busy options",
        KS_TOOL);
    return 2;
  }
  if (g_hwQueue) {
    g_contexts = 2;
    if (!g_submitsGiven) {
      g_submits = 4;
    }
    if (g_hwPrio) {
      g_priority = RKG_CTX_PRIO_HIGH;                     // 触发既有的 SeIncreaseBasePriorityPrivilege 启用；LOW 在创建时单独填
    }
  }

  // 观察模式的互斥与缺省。两模式互斥；观察链固定每上下文单提交（-Submits 给了就用法错）；缺省等待上限放宽到
  // 10 s。-Hang 可带 -Contexts（K=2..16 → hang_multi；K=1 = 照单上下文链走）；-Fault 仍只许单上下文
  if (g_faultMode && g_hangMode) {
    Say("%s: -Fault and -Hang are mutually exclusive (one fault injection per run)", KS_TOOL);
    Usage();
    return 2;
  }
  g_observe = g_faultMode || g_hangMode;
  // -UpdateVa 自建一条 VM 链：预留、页表更新、提交与读回都按固定步骤走，其他模式或改动链形的开关一律不组合。
  // 与 -Fault 的互斥一致（-Hang/-Submits/-Contexts），另排除所有独立模式与链形开关。
  if (g_updateVa && (g_faultMode || g_hangMode || g_submitsGiven || g_contextsGiven || g_kill > 0 || g_children > 0 ||
      g_childIndex > 0 || g_bystanders > 0 || g_bystanderIdx > 0 || g_share || g_shareNt != 0 || g_vaReuse || g_longMs != 0 ||
      g_fatalPreempt || g_pcRounds > 0 || g_queuesGiven || g_mapAt || g_dualMap || g_wbs || g_busyGiven || g_durationGiven ||
      g_groupState || g_holdMsGiven || g_resubmit || g_hwQueue || g_hwPrio || g_vrRoundsGiven)) {
    Say("%s: -UpdateVa runs its own VM chain; exclude -Fault/-Hang/-Submits/-Contexts and every other mode or chain-shape switch",
        KS_TOOL);
    Usage();
    return 2;
  }
  // -TestContext 只建两个上下文、不提交，任何其他模式或改动链形的开关都不组合（-DryRun、-Adapter、-Priority 可带）。
  if (g_testCtx && (g_updateVa || g_faultMode || g_hangMode || g_submitsGiven || g_contextsGiven || g_kill > 0 ||
      g_children > 0 || g_childIndex > 0 || g_bystanders > 0 || g_bystanderIdx > 0 || g_share || g_shareNt != 0 || g_vaReuse ||
      g_longMs != 0 || g_fatalPreempt || g_pcRounds > 0 || g_queuesGiven || g_mapAt || g_dualMap || g_wbs || g_busyGiven ||
      g_durationGiven || g_groupState || g_holdMsGiven || g_resubmit || g_hwQueue || g_hwPrio || g_vrRoundsGiven ||
      g_killDelayGiven || g_killSharedCounters || g_childHoldGiven || g_waitOpGiven || g_relViaGiven)) {
    Say("%s: -TestContext creates one context with Flags.TestContext=1 and nothing else; exclude -Fault/-Hang/-Submits/-Contexts "
        "and every other mode or chain-shape switch", KS_TOOL);
    Usage();
    return 2;
  }
  if (g_observe) {
    if (g_submitsGiven) {
      Say("%s: -Fault/-Hang run a single submit per context; do not pass -Submits with them", KS_TOOL);
      Usage();
      return 2;
    }
    if (g_contextsGiven && g_faultMode) {
      Say("%s: -Fault stays single-context (one fault injection per run); do not pass -Contexts with it", KS_TOOL);
      Usage();
      return 2;
    }
    g_submits = 1;
    if (!g_timeoutGiven) {
      g_timeoutMs = KS_OBS_TIMEOUT_MS;
    }
  }

  // -GroupState 只配 -Fault/-Hang（0xC0A 探测挂在观察链的 18 判定之后；-Kill 被 !g_observe 一并挡掉）
  if (g_groupState && !g_observe) {
    Say("%s: -GroupState only makes sense with -Fault/-Hang (it probes the culprit group's 0xC0A state after SMOKE-18)", KS_TOOL);
    Usage();
    return 2;
  }

  // -Kill 的互斥（用法错退出 2）：子进程由父进程自己起；-KillDelay 只对 -Kill 有意义；杀的是正常链，不与观察链组合
  if (g_kill > 0 && g_childIndex > 0) {
    Say("%s: -Child is spawned by the -Kill parent itself; do not combine them", KS_TOOL);
    return 2;
  }
  if (g_killDelayGiven && g_kill == 0) {
    Say("%s: -KillDelay only makes sense with -Kill", KS_TOOL);
    return 2;
  }
  if (g_killSharedCounters && g_kill == 0) {
    Say("%s: -KillSharedCounters only makes sense with -Kill (it relaxes the kill_balance create/destroy deltas)", KS_TOOL);
    return 2;
  }
  if (g_kill > 0 && g_observe) {
    Say("%s: -Kill excludes -Fault/-Hang (kill testing uses the normal chain)", KS_TOOL);
    return 2;
  }

  // -Children 的互斥（用法错退出 2）：子进程跑"1 设备 1 上下文的普通正常链"；-ChildHold 只由父进程随 -Child 带
  if (g_children > 0 && (g_childIndex > 0 || g_observe || g_kill > 0 || (g_contextsGiven && g_contexts > 1u))) {
    Say("%s: -Children excludes -Kill/-Fault/-Hang/-Child and -Contexts > 1 (each child runs a plain single-context normal chain)",
        KS_TOOL);
    return 2;
  }
  if (g_childHoldGiven && g_childIndex <= 0) {
    Say("%s: -ChildHold is passed by the -Children parent together with -Child", KS_TOOL);
    return 2;
  }

  // -Bystanders 只看 -Hang 链（肇事流是挂死流），子进程由父进程自己起。与 -Children/-Kill 的父子做法、-Contexts 的多
  // 上下文、-HoldMs 的保持窗口都不组合：旁观者轮要的是"K 台独立设备"，这些开关压的是同一个设备或同一个进程。
  if (g_bystanders > 0 && (!g_hangMode || g_childIndex > 0 || g_bystanderIdx > 0 || g_children > 0 || g_kill > 0 ||
      g_contextsGiven || g_holdMsGiven || g_groupState || g_resubmit)) {
    Say("%s: -Bystanders needs -Hang and excludes -Contexts/-HoldMs/-Children/-Kill/-GroupState/-Resubmit (each bystander is its "
        "own process with its own device; the culprit runs the plain single-context hang chain)", KS_TOOL);
    return 2;
  }
  if (g_bystanderIdx > 0 && (g_bystanders > 0 || g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 ||
      g_childHoldGiven || g_dryRun || g_share || g_shareNt != 0 || g_vaReuse || g_longMs != 0 || g_groupState || g_resubmit ||
      g_holdMsGiven || g_contextsGiven || g_queuesGiven || g_mapAt || g_dualMap || g_wbs || g_busyGiven || g_durationGiven)) {
    Say("%s: -BystanderChild is spawned by the -Bystanders parent itself; do not combine it with other mode switches", KS_TOOL);
    return 2;
  }

  // -HoldMs 配 -Hang或 -Children；-Resubmit 只配 -Hang -HoldMs；不与 -Kill 同用
  if (g_kill > 0 && (g_holdMsGiven || g_resubmit)) {
    Say("%s: -Kill excludes -HoldMs/-Resubmit (kill testing uses the normal chain)", KS_TOOL);
    return 2;
  }
  if (g_holdMsGiven && !g_hangMode && g_children == 0) {
    Say("%s: -HoldMs only makes sense with -Hang (the hold window keeps the hung context from being torn down before the TDR's "
        "ResetFromTimeout) or -Children (the K children stay resident together for that long)", KS_TOOL);
    return 2;
  }
  if (g_resubmit && (!g_hangMode || !g_holdMsGiven)) {
    Say("%s: -Resubmit requires -Hang -HoldMs (it resubmits on the still-held, TDR-lost context after the hold)", KS_TOOL);
    return 2;
  }

  // 四个新开关的互斥（用法错退出 2）：都走正常链，不与 -Fault/-Hang/-Kill 组合；-Queues>1 固定单上下文（CS 页
  // 布局按队列分段），也不与 -Wbs（要 -Contexts 2）组合；-Wbs 自动置 -Contexts 2（A 等待 / B 信号），用户另给值只改写并记一行
  if ((g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap || g_wbs) {
    if (g_observe) {
      Say("%s: -Queues/-MapAt/-DualMap/-Wbs run the normal chain; exclude -Fault/-Hang", KS_TOOL);
      Usage();
      return 2;
    }
    if (g_kill > 0 || g_children > 0) {                    // -Children 同样只跑普通正常链，四开关不透传
      Say("%s: -Queues/-MapAt/-DualMap/-Wbs exclude -Kill/-Children (both use the plain normal chain)", KS_TOOL);
      Usage();
      return 2;
    }
  }
  if (g_queuesGiven && g_queues > 1u && (g_contextsGiven || g_wbs)) {
    Say("%s: -Queues %lu stays single-context (the CS page is laid out per queue); exclude -Contexts/-Wbs with it", KS_TOOL,
        (unsigned long)g_queues);
    return 2;
  }
  // -BusyMs / -Duration 走正常链（忙流有自己的 CS 页布局与共享放行 fence），排除观察 / -Kill / 四个开关；-Children 继承两者
  if (g_durationGiven && !g_busyGiven) {
    Say("%s: -Duration needs -BusyMs (the rounds are folded from the duration by the busy interval)", KS_TOOL);
    return 2;
  }
  if ((g_waitOpGiven || g_relViaGiven) && !g_busyGiven) {   // 诊断 / 放行方式
    Say("%s: -WaitOp/-ReleaseVia need -BusyMs (they only change the busy stream's SYNC_WAIT64 / its release word)", KS_TOOL);
    return 2;
  }
  if ((g_busyGiven || g_durationGiven) &&
      (g_observe || g_kill > 0 || (g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap || g_wbs)) {
    Say("%s: -BusyMs/-Duration exclude -Fault/-Hang/-Kill/-Queues>1/-MapAt/-DualMap/-Wbs (they have their own CS-page layout)", KS_TOOL);
    return 2;
  }
  if ((g_vrRoundsGiven && !g_vaReuse && g_igMs == 0) || (g_vaReuse && (g_observe || g_kill > 0 || g_children > 0 ||
      g_childIndex > 0 || g_contextsGiven || g_submitsGiven || g_queuesGiven || g_mapAt || g_dualMap || g_wbs || g_busyGiven ||
      g_durationGiven))) {
    Say("%s: -Rounds needs -VaReuse or -IdleGap; -VaReuse runs its own single-context chain and excludes every other mode switch",
        KS_TOOL);
    return 2;                                          // -VaReuse 用法错
  }
  // -Share 跑自己的父子链（共享分配 + 子进程开/映/写/关），排除其余模式开关（-DryRun 的"停在 CreateContextVirtual"
  // 语义在这条父子链上没有对应形态，一并排除）；-ShareChild 只由父进程随继承句柄带
  if (g_share && (g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_shareNt != 0 || g_dryRun || g_vaReuse ||
      g_contextsGiven || g_submitsGiven || (g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap || g_wbs || g_busyGiven ||
      g_durationGiven)) {
    Say("%s: -Share runs its own parent/child chain; exclude -Fault/-Hang/-Kill/-Children/-Child/-DryRun/-VaReuse/-Contexts/-Submits/"
        "-Queues>1/-MapAt/-DualMap/-Wbs/-BusyMs and do not pass -ShareChild yourself", KS_TOOL);
    return 2;
  }
  if (g_shareNt != 0 && (g_share || g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_dryRun || g_vaReuse ||
      (g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap || g_wbs || g_busyGiven || g_durationGiven)) {
    Say("%s: -ShareChild is passed by the -Share parent only", KS_TOOL);
    return 2;
  }
  // -LongMs 跑自己的两上下文链（上下文 0 长包、上下文 1 短包），排除其余模式开关与 -DryRun / -Contexts / -Submits
  if (g_longMs != 0 && (g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_share || g_shareNt != 0 || g_dryRun ||
      g_vaReuse || g_contextsGiven || g_submitsGiven || (g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap || g_wbs ||
      g_busyGiven || g_durationGiven)) {
    Say("%s: -LongMs runs its own two-context chain; exclude -Fault/-Hang/-Kill/-Children/-Child/-Share/-DryRun/-VaReuse/-Contexts/"
        "-Submits/-Queues>1/-MapAt/-DualMap/-Wbs/-BusyMs", KS_TOOL);
    return 2;
  }
  if (g_longMs != 0) {
    g_contexts = 2;                                    // 上下文 0 = 长包，上下文 1 = 短包
  }
  // -FatalPreempt 跑自己的两上下文链（上下文 0 自调用 CALL、上下文 1 阻塞长任务），排除其余模式开关、
  // -DryRun（它的语义是停在 CreateContextVirtual，这条链上没有对应形态）与 -Contexts / -Submits
  if (g_fatalPreempt && (g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_share || g_shareNt != 0 || g_dryRun ||
      g_vaReuse || g_longMs != 0 || g_contextsGiven || g_submitsGiven || (g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap ||
      g_wbs || g_busyGiven || g_durationGiven || g_groupState || g_holdMsGiven || g_resubmit)) {
    Say("%s: -FatalPreempt runs its own two-context chain; exclude -Fault/-Hang/-Kill/-Children/-Child/-Share/-DryRun/-VaReuse/"
        "-LongMs/-Contexts/-Submits/-Queues>1/-MapAt/-DualMap/-Wbs/-BusyMs/-GroupState/-HoldMs/-Resubmit", KS_TOOL);
    return 2;
  }
  // -powercycle / -coldcycle 跑单上下文、单同步对象的普通链，自己起提交线程；排除其余模式开关与所有改动链形态的
  // 开关。-DryRun 可以组合（只打计划、不建上下文、不提交）。
  if (g_pcRounds > 0 && (g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_bystanders > 0 ||
      g_bystanderIdx > 0 || g_share || g_shareNt != 0 || g_vaReuse || g_longMs != 0 || g_fatalPreempt || g_contextsGiven ||
      g_submitsGiven || (g_queuesGiven && g_queues > 1u) || g_mapAt || g_dualMap || g_wbs || g_busyGiven || g_durationGiven ||
      g_groupState || g_holdMsGiven || g_resubmit)) {
    Say("%s: -powercycle/-coldcycle run their own single-context chain; exclude -Fault/-Hang/-Kill/-Children/-Bystanders/"
        "-Share/-VaReuse/-LongMs/-FatalPreempt/-Contexts/-Submits/-Queues>1/-MapAt/-DualMap/-Wbs/-BusyMs/-GroupState/-HoldMs/"
        "-Resubmit", KS_TOOL);
    return 2;
  }
  // -IdleGap 跑单上下文、单同步对象的普通链（与 -powercycle 同一条链），排除其余模式开关与所有改动链形态的开关。
  // -DryRun 可以组合（只打计划、不建上下文、不提交）。-Rounds 给轮数（缺省 KS_IG_DEFAULT_ROUNDS）
  if (g_igMs != 0 && (g_observe || g_kill > 0 || g_children > 0 || g_childIndex > 0 || g_bystanders > 0 ||
      g_bystanderIdx > 0 || g_share || g_shareNt != 0 || g_vaReuse || g_longMs != 0 || g_fatalPreempt || g_pcRounds > 0 ||
      g_updateVa || g_testCtx || g_hwQueue || g_hwPrio || g_contextsGiven || g_submitsGiven || (g_queuesGiven && g_queues > 1u) ||
      g_mapAt || g_dualMap || g_wbs || g_busyGiven || g_durationGiven || g_groupState || g_holdMsGiven || g_resubmit)) {
    Say("%s: -idlegap runs its own single-context chain; exclude -Fault/-Hang/-Kill/-Children/-Bystanders/-Share/-VaReuse/"
        "-LongMs/-FatalPreempt/-powercycle/-coldcycle/-UpdateVa/-TestContext/-hwqueue/-prio/-Contexts/-Submits/-Queues>1/-MapAt/"
        "-DualMap/-Wbs/-BusyMs/-GroupState/-HoldMs/-Resubmit", KS_TOOL);
    return 2;
  }
  if (g_pcRounds > 0 || g_igMs != 0) {
    g_contexts = 1;
    g_submits = 1;
  }
  if (g_wbs) {
    if (g_contextsGiven && g_contexts != 2u) {
      Say("%s: -Wbs forces -Contexts 2 (context A waits, context B signals); overriding the given -Contexts %lu", KS_TOOL,
          (unsigned long)g_contexts);
    }
    g_contexts = 2;
  }
  if (g_fatalPreempt) {
    g_contexts = 2;                                    // 上下文 0 = 自调用 CALL，上下文 1 = 竞争组的阻塞长任务
  }

  Info(KS_N_PLAN, "step=plan tool=%s arch=%s pid=%lu mode=%s dryrun=%d timeout_ms=%lu adapter_arg=\"%s\" contexts=%u submits=%u abi=%u "
       "sizeof{alloc_priv2=%u ctx_priv=%u sub_priv=%u diag=%u} cs_bytes=%u", KS_TOOL,
#if defined(_M_ARM64)
       "arm64",
#elif defined(_M_X64)
       "x64",
#else
       "other",
#endif
       (unsigned long)GetCurrentProcessId(), ModeStr(), g_dryRun, (unsigned long)g_timeoutMs, g_adapterArg, g_contexts, g_submits,
       RKGPU_WDDM_ABI_VERSION, (unsigned)sizeof(RKG_ALLOC_PRIV2), (unsigned)sizeof(RKG_CTX_PRIV), (unsigned)sizeof(RKG_SUB_PRIV),
       (unsigned)sizeof(rkgpu_diag_counters), KS_CS_WORDS * 8u);
  if (g_priority >= RKG_CTX_PRIO_HIGH) {
    EnableIncBasePriority();                                 // 特权门只认已启用的特权
  }

  // -hwqueue 计划（无本驱动的电脑上也能看到；DryRun 不提交）
  if (g_hwQueue) {
    Info(KS_N_PLAN, "step=hwqueue_plan contexts=2 queues_per_context=1 submits_per_queue=%u priority=%s stream=\"%s\" "
         "fence=queue_progress result=offscreen_data_readback skip=exit_2_when_HwSchEnabled_is_0 note=CreateContextVirtual"
         "(HwQueueSupported) + CreateHwQueue + SubmitCommandToHwQueue; no window and no visible image", g_submits,
         g_hwPrio ? "ctx0=LOW,ctx1=HIGH; HIGH must complete before the LOW release" : "both=MEDIUM",
         g_hwPrio ? "LOW waits for release then SYNC_ADD64; HIGH SYNC_ADD64" : "SYNC_ADD64 per queue");
  }

  // 观察计划（-DryRun 在无本驱动的 PC 上也要能看到这份计划；BAD 的具体值要等 Map 之后才打）
  if (g_faultMode) {
    Info(KS_N_PLAN, "step=fault_plan stream=\"MOVE48 r0,BAD; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2\" bad=\"D + 0x100000 (data page VA + "
         "1 MiB, same 2 MiB leaf table, unmapped; printed after Map)\" timeout_ms=%lu note=observational: expect MMU IRQ -> group "
         "killed -> DMA_PAGE_FAULTED; verdict mostly from the KMD log", (unsigned long)g_timeoutMs);
  } else if (g_hangMode) {
    Info(KS_N_PLAN, "step=hang_plan stream=\"MOVE48 r0,D; MOVE48 r2,0x1000; SYNC_WAIT64 [r0]>=r2\" wait_value=0x1000 "
         "expect{data0=0} timeout_ms=%lu note=observational: D is zeroed and never written again, the wait can never pass; expect "
         "a VidSch TDR within 2..5 s (TdrDelay 2 s; the KMD's own 5 s job timeout is second in line)", (unsigned long)g_timeoutMs);
  } else if (g_fatalPreempt) {
    Info(KS_N_PLAN, "step=fatal_plan ctx0=\"MOVE48 r92:r93,stream; MOVE32 r94,24; CALL r92:r93,r94\" (the CALL targets the stream "
         "itself -> CS_FATAL exception 0x4a) ctx1=\"%u blockers waiting on the data-page release word\" window_ms=%u watch=ddi{preempt,"
         "reset_engine,reset_from_timeout,restart_from_timeout} note=the KMD log is the judge: the suspend request for the fatal group "
         "and the CS_FATAL must land in the same scheduler round", KS_FP_BLOCKERS, KS_FP_WINDOW_MS);
  }
  // 电源循环计划（-DryRun 在无本驱动的 PC 上也要能看到这份计划）
  if (g_pcRounds > 0) {
    Info(KS_N_PLAN, "step=powercycle_plan rounds=%d mode=%s code=0x813 off_ms=%u interval_ms=%u submit_gap_ms=%u "
         "switch=PowerCycleTest note=one thread submits the 24 B stream in a loop with a %u ms gap between submits (each "
         "completion adds 1 to [D]); the main thread sends escape 0x813 every %u ms; per round: sync-object sequence "
         "monotonic, job result correct ([D] == completed), device not removed (0xE01 still readable); cold adds: every group "
         "terminated, the old context is invalid (submit/signal/wait fails or the fence reads UINT64_MAX), then a new device "
         "with a whole submit chain is built on the same adapter, one job is submitted there, and data == baseline + 1 with the "
         "fence value 1; the cold mode runs 1 round per process", g_pcRounds,
         g_pcCold ? "cold" : "warm", KS_PC_OFF_MS, KS_PC_INTERVAL_MS, KS_PC_SUBMIT_GAP_MS,
         KS_PC_SUBMIT_GAP_MS, KS_PC_INTERVAL_MS);
  }
  if (g_igMs != 0) {
    Info(KS_N_PLAN, "step=idlegap_plan rounds=%u idle_ms=%lu note=per round: one 24 B stream job on context 0, wait for it, "
         "check [D] == completed jobs and that the completion sequence does not go back, then %lu ms idle; offscreen",
         g_vrRoundsGiven ? (unsigned)g_vrRounds : KS_IG_DEFAULT_ROUNDS, (unsigned long)g_igMs, (unsigned long)g_igMs);
  }

  // 保持窗口计划（-DryRun 在无本驱动的 PC 上也要能看到这份计划）
  if (g_hangMode && g_holdMsGiven) {
    Info(KS_N_PLAN, "step=hold_plan hold_ms=%lu poll_ms=%u watch=ddi{preempt,reset_engine,collect_dbg_info,reset_from_timeout,"
         "restart_from_timeout,destroy_context} note=after the wait returns and the data readback/verdict (timing unchanged), "
         "nothing is torn down for hold_ms; a separate monitor adapter/device polls 0xE01 every %u ms (SMOKE-30, printed on "
         "change) so the TDR's ResetFromTimeout meets the hung group still on its slot; resubmit/hold-end, alive_probe "
         "(open/create/0xE01 must succeed or FAIL) and teardown come after the hold%s", (unsigned long)g_holdMs, KS_HOLD_STEP_MS,
         KS_HOLD_STEP_MS, g_holdMs == 0 ? "; hold_ms=0: no hold window (same as not passing -HoldMs)" : "");
    if (g_resubmit) {
      unsigned RSlot = (g_contexts > 1u) ? g_contexts : KS_RESUB_SLOT;   // hang_multi 的槽 1 起是无辜上下文
      Info(KS_N_PLAN, "step=resubmit_plan slot=%u stream=\"MOVE48 r0,D+%u; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2\" signal=fence "
           "target+1 wait_ms=%u note=after the hold: one normal SubmitCommand + SignalFromGpu on the SAME TDR-lost context "
           "(both NTSTATUS recorded, not judged); if the submit succeeds, a fence wait <= %u ms plus the slot-%u data readback; "
           "then one CreateContextVirtual on the same device (destroyed on success). All INFO (SMOKE-31)", RSlot,
           RSlot * KS_CTX_STRIDE, KS_RESUB_WAIT_MS, KS_RESUB_WAIT_MS, RSlot);
    }
  }

  // hang_multi 与 -GroupState 计划（-DryRun 在无本驱动的 PC 上也要能看到这份计划）
  if (g_hangMode && g_contexts > 1u) {
    Info(KS_N_PLAN, "step=hang_multi_plan contexts=%lu culprit=0 innocents=1..%lu order=innocents_first note=contexts 1..K-1 "
         "each submit ONE normal stream (slot j, data [D+64j]), are waited <= timeout and verified (SMOKE-14/15/17, "
         "judged); then context 0 submits the hang stream (SMOKE-14/18 judged as for a single context); with -HoldMs all K contexts stay up so "
         "ResetFromTimeout meets K groups on their slots - expect 'pre-reset (reason 8): K groups lost' in the KMD log",
         (unsigned long)g_contexts, (unsigned long)(g_contexts - 1u));
  }
  if (g_groupState) {
    Info(KS_N_PLAN, "step=group_state_plan code=0xC0A when=after_SMOKE-18_before_hold verdict{fault=%s hang=%s} "
         "no_hcontext=expect_channel_0_plus_envelope_EINVAL note=each probe carries the context's D3DKMT hContext (dxgkrnl "
         "swaps in the driver handle to locate the group); culprit ctx 0 first%s; DEVICE_REMOVED under -Hang is "
         "recorded as INFO only (wait-return to device-lost window < 250 ms)",
         g_faultMode ? "PASS_if channel_0 AND state&FATAL_FAULT AND fatal_queues!=0, else FAIL" : "none",
         g_faultMode ? "same EINVAL check" : "record_only(5 s job timeout likely not fired)",
         (g_hangMode && g_contexts > 1u) ? ", then innocents 1..K-1 (record only)" : "");
  }

  // -Queues / -MapAt / -DualMap / -Wbs 计划（-DryRun 在无本驱动的 PC 上也要能看到这份计划）
  if (g_queues > 1u) {
    Info(KS_N_PLAN, "step=queues_plan queues=%lu submits=%lu seg_bytes=%u slot_stride=%u encoding{queue_i_adds=i+1_to_[D+16i]} "
         "expect_after{slot_i=%lu*(i+1)} probe{queue_count=1 queue_index=%lu value=%lu} note=one CreateContextVirtual with "
         "QueueCount=%lu (csif_info step prints the board cap; above it the KMD must refuse -> INFO not FAIL), one "
         "SubmitCommand per round carrying %lu independent streams", (unsigned long)g_queues,
         (unsigned long)g_submits, KS_CTX_STRIDE, KS_QSLOT_STRIDE, (unsigned long)g_submits, (unsigned long)(g_queues - 1u),
         (unsigned long)g_queues, (unsigned long)g_queues, (unsigned long)g_queues);
  }
  if (g_mapAt) {
    Info(KS_N_PLAN, "step=mapat_plan va=0x%llX alloc{pages=2 offset_pages=1 size_pages=1 prot=UNCACHED|NOEXEC} note=page 2 of "
         "a fresh 2-page allocation mapped at the explicit BaseAddress; the chain's data page then lives there (Lock2 reads "
         "offset one page); KMD reservation is [0x200000,0x10200000), VidMm default region [0x10000,0x40000000) - the default "
         "1 GiB VA clears both; refusal or VA mismatch -> FAIL", (unsigned long long)g_mapAtVa);
  }
  if (g_dualMap) {
    Info(KS_N_PLAN, "step=dualmap_plan second_map{base=0 offset_pages=%u size_pages=1} note=the data-page allocation gets a "
         "second VA (VidMm picks); streams write via it, Lock2 reads the allocation - same physical page; teardown frees both "
         "VAs%s", g_mapAt ? 1u : 0u, g_mapAt ? "; combined with -MapAt the second mapping targets the same "
         "page 2" : "");
  }
  if (g_wbs) {
    Info(KS_N_PLAN, "step=wbs_plan contexts=2 roles{A=waiter C0 B=signaller C1} fence_value=N+1 sequence=WaitFromGpu(A) -> "
         "A_CS -> %u ms block poll -> signal{round1=FromCpu round2=B_CS+FromGpu} -> <=%u ms completion waits note=WBS on a "
         "VidSch-held context plus both signal paths; every wait stays <= %u ms so nothing can outlive "
         "TdrDelay 2 s and the teardown always runs", KS_WBS_BLOCK_MS, KS_WBS_WAIT_MS, KS_WBS_WAIT_MS);
  }

  if (g_busyMs != 0 || g_durationS != 0) {             // 计划（-DryRun 在无本驱动的 PC 上也要能看到）
    Info(KS_N_PLAN, "step=busy_plan busy_ms=%lu duration_s=%lu release_via=%s note=each round submits every context, sleeps busy_ms, "
         "then releases %s from the CPU; the CS waits on it (SYNC_WAIT64) before its SYNC_ADD64 - the groups stay busy; the KMD rings "
         "doorbell 0 while a queue is stalled (StallKickMs) so the firmware re-evaluates the wait", (unsigned long)g_busyMs,
         (unsigned long)g_durationS, g_relViaFence ? "fence" : "alloc", g_relViaFence ? "a shared monitored fence (dxgkrnl page, "
         "CPU-cached: may lag)" : "a word at data page +0xFC0 (own F_UNCACHED allocation: GPU NC, CPU WC via Lock2)");
  }
  // -Share 计划（-DryRun 在无本驱动的 PC 上也要能看到）
  if (g_share) {
    Info(KS_N_PLAN, "step=share_plan src=0x%llX res=0x%llX layout{d0=src d16=res d24=status d32=parent_post} "
         "share{flags=CreateResource|CreateShared|NtSecuritySharing access=SHARED_ALLOCATION_ALL_ACCESS child=-ShareChild(inherited "
         "NT handle)} note=cross-process Open -> MapGpuVirtualAddress -> GPU write -> Close lifecycle (keyed mutex / sync "
         "objects stay with dxgkrnl)", (unsigned long long)KS_SHARE_SRC, (unsigned long long)KS_SHARE_RES);
  }
  if (g_longMs != 0) {                                 // -LongMs 计划
    Info(KS_N_PLAN, "step=long_plan long_ms=%lu job_timeout_ms=%u short_inflight=%u outer=%u layout{cs_long=0x%X cs_short=0x%X "
         "short_stride=0x%X cs_cal=0x%X d_long=+0x%X d_slots=+0x%X d_cal=+0x%X} long_stream=\"[D]+=1; r5=outer; { r4=inner; { r4-=1 } while r4; "
         "[D+32]+=1; r5-=1 } while r5; "
         "[D+16]+=1\" verdict{long_done exactly_once(start=end=1 outer=n) job_timeout=0 short_slots_complete short_max*4<long_ms "
         "no_device_lost} record{long_ms/target_ms ratio and ratio_ok} note=context 0 runs the CS loop calibrated under the same %u-short-packet "
         "load it runs with, so VidSch must preempt the long one; each short packet adds its own sequence number to slot "
         "((seq-1) mod %u) of the data-page slot array, a missing slot prints one step=short_missing line (seq, fence, submit/complete "
         "times, preempt-counter delta) after a 100 ms recheck; a bad slot count above 8 prints no detail lines%s",
         (unsigned long)g_longMs, KS_LP_JOB_TIMEOUT_MS, KS_LP_INFLIGHT, KS_LP_OUTER, KS_LP_CS_LONG,
         KS_LP_CS_SHORT, KS_LP_CS_SHORT_STRIDE, KS_LP_CS_CAL, KS_LP_D_LONG, KS_LP_D_SLOTS, KS_LP_D_CAL, KS_LP_INFLIGHT, KS_LP_SLOTS,
         (g_longMs > KS_LP_JOB_TIMEOUT_MS) ? "; the target is above the in-slot job timeout: the KMD kills the packet at about 5000 ms, "
         "the loop cannot finish and the run is judged job_timeout (not a preemption failure)" : "");
  }
  if (g_bystanders > 0) {                              // 旁观者轮计划（-DryRun 在无本驱动的 PC 上也要能看到这份计划）
    Info(KS_N_PLAN, "step=bystanders_plan bystanders=%d culprit=parent order=ready_then_hang_then_release "
         "sync{ready=\"Local\\kmtsmoke-bystand-ready-<pid>-<i>\" go=\"Local\\kmtsmoke-bystand-go-<pid>\"} note=each bystander is a "
         "child process with its OWN device and context: one normal stream + fence before the culprit hangs; the culprit "
         "device/context stay open for %u ms (0xE01 polled) so the reset reaches its group; after teardown the go is released "
         "and each runs a second stream; SMOKE-42 per bystander, SMOKE-43 prints bystanders_alive=n/K; dryrun=%d", g_bystanders,
         KS_BYSTANDER_HOLD_MS, g_dryRun);
  }
  // 压力计划：K、N、每上下文的 CS/数据偏移（-DryRun 在无本驱动的 PC 上也要能看到这份计划；观察模式有
  // 自己的 hang_multi/fault/hang 计划行，这里不重复打）
  if (!g_hwQueue && !g_observe && g_longMs == 0 && (g_contexts > 1u || g_submits > 1u)) {
    unsigned k;

    Info(KS_N_PLAN, "step=stress_plan contexts=%u submits=%u cs_stride=%u data_stride=%u stream_bytes=%u total_submits=%u "
         "page_span=%u ring_bytes_per_job=128 ring_in_flight=%u note=ring-full queues jobs KMD-side (submit.c:311), submits do "
         "not fail", g_contexts, g_submits, KS_CTX_STRIDE, KS_CTX_STRIDE, KS_CS_WORDS * 8u, g_contexts * g_submits,
         g_contexts * KS_CTX_STRIDE, KS_RING_SIZE / 128u);
    for (k = 0; k < g_contexts; k++) {
      Info(KS_N_PLAN, "step=stress_ctx ctx=%u cs_off=%u data_off=%u stream=\"MOVE48 r0,D+%u; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2\" "
           "expect_after{data0=%u status=0 fence=%u}", k, k * KS_CTX_STRIDE, k * KS_CTX_STRIDE, k * KS_CTX_STRIDE, g_submits,
           g_submits);
    }
  }

  // -UpdateVa 计划（-DryRun 在无本驱动的电脑上也要能看到这份计划）
  if (g_updateVa) {
    Info(KS_N_PLAN, "step=updateva_plan items=updva_map,updva_rows,updva_repeat,updva_unmap,updva_copy,updva_fence "
         "block=0x%llX alloc=0x%X reserve=0x%llX fence=monitored_with_gpu_access "
         "note=each item reserves its own VA range through D3DKMTReserveGpuVirtualAddress, updates page tables through "
         "D3DKMTUpdateGpuVirtualAddress, submits a CS and verifies the allocation through D3DKMTLock2; one TEST line per item",
         (unsigned long long)KS_UPVA_BLOCK, KS_UPVA_BUF_BYTES, (unsigned long long)KS_UPVA_RESERVE);
    Info(KS_N_PLAN, "step=updateva_plan_map map{alloc_block=2,reserved_block=3,size=0x%llX} rows{%u rows,0x%X bytes each,stride=0x%llX} "
         "repeat{alloc=0x%X,span=0x%llX,block=5} unmap{NoAccess then MAP} copy{source=reservation A,dest=reservation B} "
         "fence{long_cs{outer=%u,inner=%u},signal=N,update=N,wait=N+1,then the read CS}",
         (unsigned long long)KS_UPVA_BLOCK, 8u, KS_UPVA_ROW_BYTES, (unsigned long long)KS_UPVA_ROW_STRIDE,
         (unsigned)KS_UPVA_BLOCK, (unsigned long long)KS_UPVA_REPEAT_SPAN, KS_UPVA_LONG_OUTER, KS_UPVA_LONG_INNER);
  }
  if (g_updateVa && g_dryRun) {
    Say("RESULT INFO mode=updateva fails=0 note=dry run: the plan above; nothing was reserved, mapped or submitted");
    return 0;
  }
  if (g_testCtx) {                                     // -TestContext 计划（-DryRun 在无本驱动的电脑上也要能看到）
    Info(KS_N_PLAN, "step=testcontext_plan items{driver>=wddm3.2: testctx_refused,testctx_device_usable; driver<wddm3.2: "
         "testctx_refused=SKIP,testctx_accepted_as_normal,testctx_device_usable} flags{TestContext=0x40 "
         "HwQueueSupported=when_HwSchEnabled} node=0 note=the driver version is read through KMTQAITYPE_DRIVERVERSION; "
         "from WDDM 3.2 a context with TestContext=1 must be refused; below WDDM 3.2 the kernel flag bit is Reserved and "
         "the context must be created as a normal one and destroyed; then a normal context on the same device must be "
         "created and destroyed; nothing is submitted");
    if (g_dryRun) {
      Say("RESULT INFO mode=testcontext fails=0 note=dry run: the plan above; no context was created");
      return 0;
    }
  }

  // -Kill 父进程模式（计划行已打；kill_plan 在 RunKillParent 里）
  if (g_kill > 0) {
    return RunKillParent();
  }
  // -Children 父进程模式（children_plan 在 RunChildrenParent 里）
  if (g_children > 0) {
    return RunChildrenParent();
  }
  // -Share 父 / 子进程
  if (g_shareNt != 0) {
    return RunShareChild();
  }
  if (g_share) {
    return RunShareParent();
  }
  // -DryRun 子进程：计划行之后 SetEvent 并睡眠等被杀（链一步不走：PC 上没有本驱动也走得到这里，起/杀/收能练到）。
  // -Children 的 -DryRun 子进程不走这条（照常进链，DryRun 停在 CreateContextVirtual，报到/等齐/hold 照走）
  if (g_childIndex > 0 && g_dryRun && !g_childHoldGiven) {
    Info(KS_N_KILL, "step=kill_child ppid=%lu index=%d note=-DryRun child: signaling the parent, then sleeping up to %u ms to "
         "be killed", (unsigned long)g_childPpid, g_childIndex, KS_CHILD_DRYSLEEP_MS);
    KillSignal();
    Sleep(KS_CHILD_DRYSLEEP_MS);
    Info(KS_N_KILL, "step=kill_child note=not killed within %u ms (parent gone?); exiting", KS_CHILD_DRYSLEEP_MS);
    Say("RESULT INFO mode=dryrun fails=0 note=child kill-wait elapsed");
    return 0;
  }

  memset(&S, 0, sizeof(S));
  S.K = g_contexts;
  S.N = g_submits;
  S.Q = g_queues;                                       // -Queues（1 = 现状，逐位不变）
  S.A[0].Name = "cs";
  S.A[0].PrivFlags = 0;                                             // 可缓存（18c §8.2"CS 页可以缓存"）
  S.A[0].DrvProt = 0;
  S.A[1].Name = "data";
  S.A[1].PrivFlags = (uint16_t)RKG_ALLOC_PRIV_F_UNCACHED;           // NC（板上 M11 证实 AttrIdx 0 / SH 2）
  S.A[1].DrvProt = RKG_PROT_UNCACHED | RKG_PROT_NOEXEC;             // 数据页同做法（UNCACHED | NOEXEC）
  if (g_mapAt) {                                                    // 第 3 个分配（2 页，映第 2 页到指定 VA 当数据页）
    S.A[2].Name = "mapat";
    S.A[2].PrivFlags = (uint16_t)RKG_ALLOC_PRIV_F_UNCACHED;
    S.A[2].DrvProt = RKG_PROT_UNCACHED | RKG_PROT_NOEXEC;
  }
  if (g_updateVa) {                                                 // -UpdateVa：两个 128 KiB 缓冲，CS 页另有名字
    S.A[1].Name = "buf";
    S.A[2].Name = "buf2";
    S.A[2].PrivFlags = (uint16_t)RKG_ALLOC_PRIV_F_UNCACHED;
    S.A[2].DrvProt = RKG_PROT_UNCACHED | RKG_PROT_NOEXEC;
  }
  Have = AcquireTarget(&S.Luid, &S.Ours);
  if (Have != 1 && g_vaReuse) {                        // 没有目标适配器 = 实验没跑
    Say("RESULT INCONCLUSIVE mode=vareuse fails=%d note=%s", g_fail, Have == 2 ? "adapter=none" : "adapter error");
    return 3;
  }
  if (Have != 1 && g_longMs != 0) {                    // 长任务模式末行只有 PASS / FAIL
    Say("RESULT FAIL mode=longpreempt fails=%d note=%s", g_fail, Have == 2 ? "adapter=none" : "adapter error");
    return 1;
  }
  if (Have == 2) {
    if (g_pcRounds > 0 || g_igMs != 0) {   // 末行按 pass=/fail=/exit= 格式；没有适配器 = 一轮都没跑，退出码 0
      Say("RESULT pass=0 fail=%d exit=%d note=adapter=none: nothing was submitted", g_fail, (g_fail != 0) ? 1 : 0);
      return (g_fail != 0) ? 1 : 0;
    }
    if (g_childHoldGiven) {   // -Children 子进程没有适配器无从常驻——FAIL（其余模式保持 INFO）
      Fail(KS_N_OPEN, "step=open_adapter note=adapter=none; a -Children child must stay resident on the rk3588gpu adapter - nothing "
           "to be resident on");
      Say("RESULT FAIL mode=children_child fails=%d", g_fail);
      return 1;
    }
    if (g_bystanderIdx > 0) {   // 旁观者子进程同理——它存在的意义就是在设备上旁观
      Fail(KS_N_OPEN, "step=open_adapter note=adapter=none; a bystander must hold a device of its own on the rk3588gpu adapter");
      Say("RESULT FAIL mode=bystander_child bystanders_alive=0/1 fails=%d", g_fail);
      return 1;
    }
    if (g_bystanders > 0) {
      Say("RESULT INFO mode=bystanders bystanders_alive=0/%d fails=0 note=adapter=none: no bystander was spawned, nothing was "
          "submitted", g_bystanders);
      return 0;
    }
    Say("RESULT INFO mode=%s fails=0 note=adapter=none", ModeStr());
    return 0;
  }
  if (Have != 1) {
    Say("RESULT FAIL mode=%s fails=%d", ModeStr(), g_fail);
    return 1;
  }
  if (g_testCtx) {                                     // 独立模式：只在本驱动的适配器上判
    if (!S.Ours) {
      Say("RESULT INFO mode=testcontext fails=0 note=foreign adapter: the TestContext refusal is not tried");
      return 0;
    }
    Ok = TestCtxRun(&S);
    Say("RESULT %s mode=testcontext fails=%d", (Ok && g_fail == 0) ? "PASS" : "FAIL", g_fail);
    return (Ok && g_fail == 0) ? 0 : 1;
  }
  if (!S.Ours && !g_updateVa) {
    Info(KS_N_PLAN, "step=foreign luid=%s note=not the rk3588gpu adapter: the chain stops at CreateAllocation2, no private escapes, "
         "nothing is submitted; result is INFO", LuidStr(S.Luid));
  }
  if (g_updateVa) {                                    // 独立模式：预留与页表更新只在本驱动的设备上测试
    if (!S.Ours) {
      Say("RESULT INFO mode=updateva fails=0 note=foreign adapter: the allocation private data and the VM chain are not tried");
      return 0;
    }
    Ok = UpdateVaRun(&S);
    Say("RESULT %s mode=updateva fails=%d", (Ok && g_fail == 0) ? "PASS" : "FAIL", g_fail);
    return (Ok && g_fail == 0) ? 0 : 1;
  }
  if (g_bystanders > 0) {
    BystanderStart(&S);                                // 先起 K 个旁观者并等它们跑完首条正常流（-DryRun 不起）
  }
  Ok = RunSmoke(&S);   // 子进程的关键行（建上下文/提交/读回/拆除）= 它自己的 SMOKE 行 + RESULT，pid 由 children_spawn 映射
  if (g_bystanders > 0) {
    return BystanderFinish(Ok);                        // 放行第二次提交、收退、逐位结果 + bystanders_alive=n/K
  }
  if (g_bystanderIdx > 0) {                            // 旁观者子进程的末行与退出码给父进程读
    if (g_bsAlive == 1 && g_fail == 0) {
      Say("RESULT PASS mode=bystander_child bystanders_alive=1/1 fails=0");
      return 0;
    }
    if (g_bsAlive == 0) {
      Say("RESULT INFO mode=bystander_child bystanders_alive=0/1 fails=%d note=the device is gone after the timeout recovery "
          "(expected when EngineReset is off)", g_fail);
      return KS_BYSTANDER_EXIT_LOST;
    }
    Say("RESULT FAIL mode=bystander_child bystanders_alive=0/1 fails=%d note=not judged: its own chain failed or the parent never "
        "released the second submit", g_fail);
    return 1;
  }
  if (g_vaReuse) {     // PASS 0 / FAIL 1 / INCONCLUSIVE 3；工具自身出错（有 FAIL 行）不判 PASS
    int V = (g_vrVerdict == 2) ? 2 : ((g_vrVerdict == 1 && g_fail == 0) ? 1 : 3);

    Say("RESULT %s mode=vareuse fails=%d%s", V == 1 ? "PASS" : (V == 2 ? "FAIL" : "INCONCLUSIVE"), g_fail, V != 3 ? "" :
        (g_vrVerdict == 0 ? " note=experiment not reached" : (g_fail ? " note=tool errors" : " note=no idle reuse or busy job unseen")));
    return V == 1 ? 0 : (V == 2 ? 1 : 3);
  }
  if (g_pcRounds > 0) {   // 每轮的 PASS/FAIL 在 TEST 行里；末行按
    int PcFail = g_fail + g_pcFail;

    Say("RESULT pass=%d fail=%d exit=%d%s", g_pcPass, PcFail, (PcFail != 0) ? 1 : 0,
        (g_pcPass == 0 && PcFail == 0) ? (g_dryRun ? " note=dry run: plan only, nothing submitted"
                                                     : " note=the chain did not reach the power cycle")
                                        : "");
    return (PcFail != 0) ? 1 : 0;
  }
  if (g_igMs != 0) {      // 每轮的 PASS/FAIL 在 TEST 行里；末行与电源循环同一格式（exit = 有没有 FAIL）
    int IgFail = g_fail + g_igFail;

    Say("RESULT pass=%d fail=%d exit=%d%s", g_igPass, IgFail, (IgFail != 0) ? 1 : 0,
        (g_igPass == 0 && IgFail == 0) ? (g_dryRun ? " note=dry run: plan only, nothing submitted"
                                                   : " note=the chain did not reach the idle-gap rounds")
                                       : "");
    return (IgFail != 0) ? 1 : 0;
  }
  if (g_fatalPreempt) {   // 竞争上下文的设备与组都还在 = PASS；它的设备已丢 = INFO（判据在 KMD 日志，见 design.md 第 10 节）
    if (g_fail != 0) {
      Say("RESULT FAIL mode=fatalpreempt fails=%d", g_fail);
      return 1;
    }
    if (!S.Ours || !Ok || g_fpVerdict == 0) {
      Say("RESULT INFO mode=fatalpreempt fails=0 note=%s", S.Ours ? "stopped early" : "foreign adapter");
      return 0;
    }
    if (g_fpVerdict == 1) {
      Say("RESULT PASS mode=fatalpreempt fails=0 note=the competing device and group survived the CS fatal");
      return 0;
    }
    Say("RESULT INFO mode=fatalpreempt fails=0 note=the competing device was lost after the CS fatal; the KMD log says whether the "
        "suspend request met it");
    return 0;
  }
  if (g_longMs != 0) { // 末行只有 PASS / FAIL（别人的适配器、链中途停下都算 FAIL）
    int Pv = (g_lpVerdict == 1 && g_fail == 0 && S.Ours && Ok);

    Say("RESULT %s mode=longpreempt fails=%d%s", Pv ? "PASS" : "FAIL", g_fail, (g_lpVerdict == 0) ? " note=long-packet test not reached" : "");
    return Pv ? 0 : 1;
  }
  if (g_hwSkip && g_fail == 0) {
    Say("RESULT INFO mode=%s fails=0 exit=2 note=hardware scheduling is unavailable; skipped without submitting", ModeStr());
    return 2;
  }
  if (g_fail != 0) {
    Say("RESULT FAIL mode=%s fails=%d", ModeStr(), g_fail);
    return 1;
  }
  if (!S.Ours || !Ok) {
    Say("RESULT INFO mode=%s fails=0 note=%s", ModeStr(), S.Ours ? "stopped early" : "foreign adapter");
    return 0;
  }
  // -Queues 超板上 cs_slot_count（或旧驱动只收 1）→ CreateContextVirtual 被拒是预期答案，RESULT 记 INFO
  if (S.QRejected) {
    Say("RESULT INFO mode=%s fails=0 note=QueueCount %lu refused by the KMD (cs_slot_count cap or an older driver); see "
        "the SMOKE-10 line for the nt", ModeStr(), (unsigned long)g_queues);
    return 0;
  }
  // 观察模式按 SMOKE-18 的结论收口——观察到（fault_observed / hang_observed）→ PASS；没观察到
  // （fault_not_reported / tdr_not_seen / *_unconfirmed）→ INFO（判定主要靠人工看 KMD 日志）
  if (g_observe && !g_dryRun) {
    if (S.ObsVerdict == 1) {
      Say("RESULT PASS mode=%s fails=0 note=observed", ModeStr());
    } else {
      Say("RESULT INFO mode=%s fails=0 note=%s", ModeStr(), S.ObsNote);
    }
    return 0;
  }
  if (S.KReduced) {
    Say("RESULT INFO mode=%s fails=0 note=context create refused: ran %u of %u context(s)", ModeStr(), S.K,
        g_contexts);
    return 0;
  }
  Say("RESULT PASS mode=%s fails=0", ModeStr());
  return 0;
}
