# 运行时电源的设计

本文件写视频单元的运行时电源：组件的建立与取值、两种查询的应答、节点的下电与上电、系统请求的 F 状态切换与完成协议、驱动自管的空闲下电，以及状态表、锁与 IRQL。WDDM 的外部规则与说明页原文见 [platform.md](platform.md)；开关、常量、GUID、结构与日志行见 [reference.md](reference.md)。

## 概述

运行时电源按"组件"关断视频节点。关一个节点等于按节点内的次序执行该节点各单元现有的下电链，开一个节点等于反序执行上电链；单元断电之后寄存器与 IOMMU 状态全丢，上电只能整套重做，因此复用链而不另写一套。

组件与节点一一对应：组件 0 是节点 0（3D），其后每个视频节点一个组件，组件 k 对应视频节点 k。节点表在启动设备时按当时的开关与上电结果算一次，组件表与它同处同次建立。

| 微模块 | 做什么 | 是否写寄存器 |
|---|---|---|
| `VID-PLAT-RTPM-COMP` | 开关的换算、组件表、两种查询与能力位 | 否 |
| `VID-PLAT-RTPM-NODE` | 按组件的节点下电与上电，切换期间的清队列规则 | 是（经各单元的链） |
| `VID-PLAT-RTPM-FST` | 系统请求的两个 DDI、完成协议、控制请求、与整卡复位的互斥 | 是（经节点的切换） |
| `VID-PLAT-RTPM-IDLE` | 驱动自管的空闲计时器：布置、到期、取消与停止 | 是（经节点的切换） |

## VID-PLAT-RTPM-COMP 组件表与两种查询

### 建立与生命周期

- 开关在 `RkgVidNodesSet`（`driver/qai.c`）里读一次，读完再建组件表。节点表由同一个函数按当时的开关与上电结果建好，组件表紧接其后建，两者都在发布节点数之前写好：读到节点数非 0 的调用者一定读到建好的组件表。两者在同一处、同一次建立，一次启动设备之内都不变。分处建立会在某次启动里让两者不一致。
- 开关不在每次回到 D0 时重读。组件数在一次启动设备之内不能变，D0 只调 `RkgVidLifeUp` 重做各单元的上电链，不重建节点表。
- 停止设备把节点数清零，`NUMPOWERCOMPONENTS` 此时回答 0。下一次启动设备重建节点表与组件表。
- 组件表的容量是 `RKG_VID_RTPM_COMP_MAX`（16）：节点 0、现在的五个视频节点与计划中的四个 JPEG 编码节点共 10 个，留出余量。表按容量定长，节点数不超过容量，由编译期断言核对。

### 组件项的取值

| 项 | 组件 0（节点 0） | 视频组件（节点 k ≥ 1） |
|---|---|---|
| 节点序 | 0 | k |
| 主引擎号 | `RKG_VID_ENGINE_COUNT`（没有引擎） | 节点表第 k 项的主引擎 |
| 名字 | `GPU CSF` | 节点名（`VDPU381`、`VDPU981`、`VEPU580`、`VDPU121`、`RKJPEGD`） |
| `StateCount` | 1（只有 F0） | 2（F0、F1） |
| `Flags` | 0 | `DriverCompletesFStateTransition` 与 `TransitionTo_F0_OnDx`（`0x6`） |
| `Cur` 与计数 | 0 | 启动设备建立时为 0 |

- 组件 0 只有 F0：只有 F0 的组件不会被请求 F1，节点 0 的行为因此不变。说明页只规定一个引擎至多一个组件，没有要求每个节点都必须有组件。
- 开关 `GpuRtpm` 为 1 时，组件 0 对系统报两个 F 状态与标志 `0x6`，系统对它的 F 状态请求由[运行时电源组件](../../../kmd/power/runtime-pm/README.md)处理；本表里组件 0 的表项不变（`StateCount` 1、`Flags` 0），视频组件的取值、切换与计数不变。
- 视频组件置 `DriverCompletesFStateTransition`：切换在工作项里异步执行，做完再调 `DxgkCbCompleteFStateTransition`。
- 视频组件置 `TransitionTo_F0_OnDx`：D3 之前系统先把组件带回 F0，D3 与 D0 两条链因此按"单元都在运行"写，不用为运行时电源改写法。
- `Cur`、`ToF1`、`ToF0`、`Refused`、`ArrivedInF1`、`Fail`、`LastDownUs`、`LastUpUs`、`MaxUpUs` 是每个组件自己的状态与计数，在同一张表里：建表时清零，节点的下电与上电推进它们，诊断出参拷一份。它们不参与两种查询的应答。

### 两种查询与能力位

| 查询 | 回答 |
|---|---|
| `DRIVERCAPS.SupportRuntimePowerManagement` | 报告的组件数非 0 时为真 |
| 类型 6 `NUMPOWERCOMPONENTS` | 报告的组件数；节点表没有建（启动设备之前、停止设备之后）时为 0 |
| 类型 7 `POWERCOMPONENTINFO` | 入参是组件序（`UINT`），回该组件的 `DXGK_POWER_RUNTIME_COMPONENT`；报告的组件数为 0 时落到未知类型，返回 `STATUS_NOT_SUPPORTED` |

- 报告的组件数：开关为 1 时等于建出的组件数（含组件 0），开关为 0 或 2 时为 0。
- 开关为 2 时组件表照建、不报告：驱动自管按同一张表记状态与计数，与 WDDM 组件共用一套结构与诊断。
- 类型 7 的入参：长度不足 4 字节、组件序不小于报告的组件数时回 `STATUS_INVALID_PARAMETER`，写一行 `W` 带入参长度、组件序与组件数；两个原因各只写第一次，之后只计数。出参不足结构大小时回 `STATUS_BUFFER_TOO_SMALL`。这两条入参在开发板上没有收到过，按 `UINT` 的边界值在主机单测里逐值核对。
- 应答的填写：`StateCount` 与 `States[0..StateCount-1]` 按 F 状态的取值填；`ComponentMapping.ComponentType` 为 `DXGK_POWER_COMPONENT_ENGINE`、`EngineDesc.NodeIndex` 为节点序；`Flags`、`ComponentGuid`、`ComponentName`（ASCII、以 0 结尾）；`ProviderCount` 为 0，其余成员清零。
- `DXGK_POWER_RUNTIME_COMPONENT` 的大小与偏移（336、200、208、212、228、268、272）由 `driver/qai.c` 的编译期断言固定。主机单测的编译环境没有 WDK 头，看不到这几个结构，结构的填写因此由断言与开发板的组件查询核对。

### 开关的换算与拒绝

| 读到什么 | 开关取值 | 日志 |
|---|---|---|
| `REG_DWORD` 0、1、2 | 原值 | 无 |
| `REG_DWORD` 其它值 | 2（缺省） | 一行 `W` 带取值，同一原因只写第一次 |
| 值存在但读不出来（不是 `REG_DWORD`、长度超过 4 字节） | 2（缺省） | 一行 `W` 带状态码，同一原因只写第一次 |
| 值或 `Parameters` 键不存在 | 2（缺省） | 无 |

- 换算与去重位是纯函数 `RkgVidRtpmModePlanDef` 的判定（`driver/video_rtpm_calc.h`，视频缺省取 `RKG_VID_RTPM_DEFAULT_MODE = 2`），主机单测与驱动用同一份。
- 开关为 0 时启动日志一行都不写，与没有运行时电源时逐笔相同；为 1、2 时写一行 `I` 带模式、组件清单与报告的组件数。

### 纯逻辑为什么单列一个头

`driver/video_calc.h` 已有四千余行；运行时电源是独立的小模块，纯逻辑照 `video_av1_calc.h` 等按单元分头的写法放进 `driver/video_rtpm_calc.h`，由 `video.h` 与主机单测直接包含。

### 状态与锁

| 数据 | 谁写 | 谁读 | 锁 |
|---|---|---|---|
| 开关取值、组件数、报告的组件数、组件表的对应关系与上报值 | 启动设备（`RkgVidNodesSet`，PASSIVE），一次 | 两种查询与能力位（不高于 `DISPATCH` 的 DDI） | 无：写一次之后只读 |
| 组件项的状态与计数（`Cur`、四项计数、`Fail`、三个耗时） | 节点的下电与上电、重同步（PASSIVE、持 `CtlLock`） | 诊断出参（持 `RtpmLock`）、空闲边沿的 DPC 与任意 IRQL 的忙判定（互锁读 `Cur`） | 写在 `RtpmLock` 内、DPC 与任意 IRQL 互锁读 `Cur`；`Fail` 是互锁加；锁内只赋值，拒绝行、切换行与耗时在放锁之后 |
| 两种查询拒绝行的去重位与计数 | 查询 DDI（不高于 `DISPATCH`） | 同上 | 原子操作（`InterlockedIncrement`、按位或） |

- 组件表在启动设备写完并发布节点数之后才可能被查询，写入者与读取者没有重叠的窗口。
- 一次切换的动作判定 `RkgVidRtpmPlan` 是纯函数：输入当前与目标 F 状态、本节点各引擎的队列为空、有作业在执行、复位待处理、整卡复位进行中、停止中，输出八种动作之一。判定次序固定：停止中 → 已在目标 → 要 F1 时依次看整卡复位、复位待处理、忙 → 要 F0 时整卡复位推迟。拒绝与推迟都不动硬件，也不丢作业。
- 驱动自管的空闲判定 `RkgVidRtpmIdleArm` 也是纯函数：开关为 2、组件还在 F0、本节点各引擎队列为空且没有作业在执行时才布置空闲计时器。

| 数据 | 谁写 | 谁读 | 锁 |
|---|---|---|---|
| `RtpmQueued`、`RtpmRequeue`、`RtpmStopping`、每组件的"要打开" | 提交入口（不高于 `DISPATCH`）、工作项与启动设备 | 工作项、停止一侧、提交入口 | `RtpmLock`（自旋锁）；"核对停止中、置已排队并排工作项（或置收尾再排一次）"在同一段临界区里；启动设备复用上一次留下、仍在队列里的工作项时不清 `RtpmQueued`（那一项还在队列里或正在执行，清掉之后下一次排入会重复排同一个工作项，第二次排队丢失） |
| `RtpmSwitching`、`RtpmQuiet` | 工作项（持 `CtlLock`；`RtpmSwitching` 一律经 `RkgRtpmSwitchingSet` 写，它同时维护 `GPU_DEVICE.RtpmHub.Quiet[RKG_RTPM_DOM_VID]`） | 各单元的链（`RkgVidEngPowerDownStop`、`RkgVidRstInit`、`RkgVidSeqCtxInit`，都在持 `CtlLock` 的链里） | 无：只由工作项在持 `CtlLock` 时写，链在同一个 `CtlLock` 下读 |
| 各引擎的 `RtpmOff`、`RtpmHold` | 工作项（持 `CtlLock`）与重同步 | 提交入口、两引擎节点的分派、推队列、探测的忙判定 | 原子操作；下电时 `RtpmHold` 的置与"队列为空、没有作业在执行"的判定在同一把 `VidJobLock` 下。上电时 `RtpmHold` 在链置"在运行"之前写好，不取锁：推队列在 `VidJobLock` 内先读"在运行"、再以互锁操作读两项。引擎的队列还没有建立（`VidJobReady` 为 0）时不取这把锁，按队列为空判定：锁由第一个视频上下文建立时初始化，此前没有任何作业能排队 |
| 工作项指针 `RtpmWork` | 启动设备分配、停止设备释放 | 提交入口与 DDI 排队 | `RtpmLock` |

## VID-PLAT-RTPM-NODE 节点的下电与上电

### 组件与节点

组件 `k`（`k` 不小于 1）对应视频节点 `k`，组件 0 是节点 0（只有 F0，不会被请求 F1）。节点的引擎集合取自节点表（`RkgVidNodeEngines`）：节点 1 是 vdec0 与（在运行时）vdec1，编码节点是编码核 0 与（在运行时）编码核 1，AV1、VDPU121 与 rkjpegd 各一个引擎。引擎到电源单元的对应取自引擎描述（`RkgVidUnitOfEngine`）。

### 节点内次序

下电时第二引擎的单元在前（引擎号大的在前：vdec1 在 vdec0 之前、编码核 1 在编码核 0 之前），上电反过来。这与 `RkgVidLifeDown`、`RkgVidLifeUp` 里各单元链的相对次序一致。次序换算 `RkgVidRtpmNodeOrder` 是纯函数。

### 下电

1. 在节点的每个引擎的 `VidJobLock` 下核"队列为空、没有作业在执行、没有复位待处理、没有等复位"。全部成立才在同一临界区里置这个引擎的 `RtpmHold`：此后推队列不再启动作业。任一不成立时清掉已经置上的（并按第 4 步为期间到达的作业补调度），按"忙"或"复位"记录并写一行 `W`（同一组件同一原因只写第一次）。引擎的队列还没有建立（`VidJobReady` 为 0，这个设备上还没有建过视频上下文）时不取锁，队列按空判定，其余两项照判。
2. 置 `RtpmSwitching`，按节点内次序调用各单元的 `ChainDown`（单元描述里的整条下电链）。完成的单元所属引擎置 `RtpmOff`：它的提交仍然受理、作业排队、不启动。某个单元失败时其余单元照关，该引擎不置 `RtpmOff`（提交按原有的"不在运行"拒绝），计 `Fail` 并写一行 `W`。每条 `ChainDown` 只清本单元引擎的队列，不动别的节点：别的节点此刻可能正在执行作业。
3. 清 `RtpmSwitching`，组件进 F1，记耗时与计数，写一行 `I`（前 64 次，之后只计数）。
4. 清各引擎的 `RtpmHold`，为 `RtpmHold` 期间到达的作业补一次调度。那时提交入口的受理判定是"在运行且已扣住"，只入队、不排上电，推队列也直接返回，放开之后不会再有别处推它们。对清掉之前确实置着 `RtpmHold`、此刻队列不空的引擎：已置 `RtpmOff` 的置本组件的"要打开"，由工作项把节点带回 F0；没有置 `RtpmOff` 的（第 1 步判定失败，或这个单元的下电链失败）推一次队列。先清 `RtpmHold`、再看队列，之后到达的提交自己排上电或启动。队列为空的引擎不推：推空队列是一次空闲边沿，会重新布置空闲计时器。

`ChainDown` 的返回值是单元描述的契约：TRUE = 单元已进入目标状态，即下电之后没有标为失效且已断电。vdec0 的下电链分三种情形：

- 进入时"视频在运行"为真、链全部做完：这一次断电了，算成功。
- 进入时标志已为假、单元又没有标为失效（节点已经因为运行时电源在 F1）：这一次没有单元可断电，节点下电把它当成已在目标状态，两个引擎照常置 `RtpmOff`、组件进 F1。只有单元标为失效时才算失败（该引擎不置 `RtpmOff`、计 `Fail`、写一行 `W`）。
- 进入时标志为真、vdec0 窗口已解除映射：链清掉标志但没有下电（域仍带电），按契约是失败。窗口只在停止设备释放资源时解除映射，而停止设备在取 `CtlLock` 拆硬件之前已经由 `RkgVidRtpmSuspend` 停掉运行时电源，此后不会有节点下电走到这一支。

### 上电

1. 给节点的每个引擎置 `RtpmHold`，再置 `RtpmSwitching`，按节点内次序（主引擎的单元在前）调用 `ChainUp`，记下每个单元的结果。这一步里任何引擎都不启动作业：上电链在中途置"在运行"，之后还要建立超时计时器与复位工作项、打开 IOMMU 的中断屏蔽；`RtpmHold` 在链置"在运行"之前写好，推队列读到"在运行"时一定也读到它。
2. 全部单元的链做完之后组件回 F0。先回 F0 再放开引擎：作业完成时的空闲边沿要看到 F0 才布置空闲计时器。
3. 逐个引擎清 `RtpmOff` 与 `RtpmHold`。成功的推一次队列：F1 期间与上电期间到达的作业从队首起启动。
4. 失败的引擎同样清两项，按失败清掉它的队列（作业按失败上报完成）：单元失效之后作业永远启动不了，留着会让抢占与上报停住。
5. 清 `RtpmSwitching`，记耗时与计数（`LastUpUs`、`MaxUpUs`）。

两引擎节点因此在两个单元都上电之后一起开始执行。厂商内核在运行任务之前把同一队列的全部核一起上电 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1690-1722,2201-2220]`。如果逐个单元上电、每个单元上电完即推队列，第二引擎的上电链（开发板实测 12～30 ms）还没有结束，主引擎已经把这期间到达的一整轮作业执行完，两个引擎没有同时执行的机会。代价：主引擎上排着的作业晚一条第二引擎上电链的时间启动。

### 切换期间的清队列

F1 不让任何作业失败，因此切换期间的两次清队列与起点不同：

| 位置 | 起点 | 切换期间（`RtpmSwitching` 非 0） |
|---|---|---|
| 下电链的"停单元"（`RkgVidEngPowerDownStop`） | 清本引擎的整队，被清掉的作业按失败上报 | 不清：队列里只有 F1 判定之后到达、未启动的作业，它们跨过这一次下电。`VidJobBusy` 非 0（判定与启动之间有漏洞）时退回清队列并写一行 `E` |
| 上电链的清队列（`RkgVidRstInit`） | 清"上一次下电之后才进来的作业" | 不清：那些作业正是 F1 期间到达的。进程销毁另按 `VmSeq` 清自己的作业（`RkgVidJobPurge`），留下的作业不会带着已回收的影子目录跨过上电 |

这两项由纯函数 `RkgVidRtpmDownStop` 与 `RkgVidRtpmRstInitPurge` 决定，`VideoRtpm` 为 0（`RtpmSwitching` 恒为 0）时与起点逐值相同。

### 停止设备、D3 与 D0

- 停止设备与 D3 之前（**在取 `CtlLock` 之前**）：置"停止中"，在锁外每 1 ms 读一次"已排队"，上限 1 s。此后提交与 DPC 都不再排工作项，工作项早退、不访问硬件。
- 下电链对由运行时电源关着的单元本来什么都不做（它们不在运行），因此 D3 与停止设备的链不用为 `RtpmOff` 改写法。
- 下电链之后重同步：清全部 `RtpmOff` 与 `RtpmHold`，各组件回 F0。停止设备时报告的组件数与节点数一起清零，两种查询同源回答 0。
- D0 的上电链之后重同步并重新允许排工作项。

### F1 期间到达的作业

提交入口与建上下文对"不在运行而由运行时电源关着"的节点仍然受理：作业入队、不启动，提交侧置本组件的"要打开"并排一次工作项，驱动自己把节点带回 F0。第一次受理写一行（模式 1 为 `W`：系统没有在提交之前先把组件带回 F0；模式 2 为 `I`：正常路径），并计 `ArrivedInF1`。推队列看到 `RtpmHold` 或"不在运行而 `RtpmOff`"时直接返回，不启动作业、也不按失败上报。

- 置"要打开"时工作项已经在队列里或正在执行，就置"收尾再排一次"（`RtpmRequeue`）：正在执行的那一次可能已经走过本组件的"要打开"，否则这个请求要等下一个不相干的请求才会处理。
- 下电判定置上 `RtpmHold` 之后、下电链清"在运行"之前到达的提交，受理判定是"在运行且已扣住"：作业入队，提交侧不排上电。这些作业由下电第 4 步放开 `RtpmHold` 时补调度。
- 上电第 1 步里到达的提交：链已做完的引擎受理判定是"在运行且已扣住"，链正在执行或排在后面的引擎是"不在运行而由运行时电源关着"（提交侧排的上电请求由正在执行的工作项收尾时再排一次，那时组件已在 F0，只清请求）。两种都只入队，由上电第 3 步推队列。
- 两引擎节点的分派把 `RtpmOff` 或 `RtpmHold` 为真的引擎视为可用（[两核调度](../../engine/multicore/design.md)的"提交时选择引擎"）：节点在 F1、下电或上电期间到达的上下文仍按队列深度在两个引擎之间选，作业留在选中引擎的队列里。

### 探测与其它路径

- 按需探测：探测已持有 `CtlLock`；只在运行时电源正在切换（`RtpmSwitching`）、任一引擎被 `RtpmHold` 扣着或任一视频单元仍在运行（`Running` / `EncOn` / `Enc1On`）时按"设备忙"拒绝（`STATUS_DEVICE_BUSY`），不执行任何阶段。按需上电下"组件在 F1、单元没有运行"正好满足相关域已断电的前提，放行探测；探测结束后单元仍断电，F1 与 `RtpmOff` 的记账不受影响。
- 这一条拒绝与各单元探测体里的忙拒绝分开计数（`ProbeRefused[]` 的独立一项）与去重，原因行写出触发拒绝的对象：
  - 正在切换（`RtpmSwitching`）：`video: probe refused: unit <n> mode <m> while runtime power is switching component <k> (node <n>): wait for the switch to finish -> STATUS_DEVICE_BUSY`。
  - 引擎被扣（`RtpmHold`）：`video: probe refused: unit <n> mode <m> while runtime power has engine <e> (node <n>) held before F0 was reached (RtpmHold): wait for the switch to finish -> STATUS_DEVICE_BUSY`。
  - 任一视频单元仍在运行：`video: probe refused: unit <n> mode <m> while a video unit is running (engine <e>, node <n>): wait for it to power off when idle or stop the device -> STATUS_DEVICE_BUSY`。
  - 同一原因只写第一次，之后只计数；各单元探测体自己的 `BUSY_*` 原因不受影响。
- 单引擎复位、整卡复位、慢复位对不在运行的引擎只清队列、不访问寄存器，`RtpmOff` 的引擎按同一规则处理。
- 诊断的引擎状态把 `RtpmOff` 计入"在运行"：节点仍受理提交，作业只是还没有启动。

### 日志

- 每次下电与上电一行 `I`：`video: rtpm: component <k> (node <n> <名字>) F<a> -> F<b>: <结果> in <µs> us (<来源>)`，本设备前 64 次之后只计数。`<结果>` 是这一次的真实结果：全部单元成功写 `ok`，有单元失败写 `fail <失败单元数>/<单元数>`（失败的单元另有 `W` 行，写明引擎、单元与链给出的原因）。
- 拒绝与跳过一行 `W`：组件、节点、方向、原因与各判据的取值（队列为空、有作业在执行、复位待处理、整卡复位），同一组件同一原因只写第一次。判据的取值来自这一次的判定（含"复位待处理 / 等复位"归入的原因），不是常数。
- 链里的 `D` 行从每个组件的第 2 次切换起跳过（`RkgVidSeqQuiet`，执行器的 `Quiet` 与单元链里直接写的 `D` 行同一判据）；第 1 次仍然写，用它在第一次上电挂死时指出最后一步。
- 落盘与 `D` 行解耦，另按 `RkgVidSeqSyncPersist`：运行期按需切换（含每个组件的第 1 次）只叫醒落盘线程（`GpuLogPersistAsync`），冷启动、探针、失败回退与复位同步写穿（`GpuLogPersist`）。各单元链在序列起点与第一笔访问本单元窗口之前的落盘都调 `video_hw.c` 的 `RkgVidPersistForSeq`（只此一份），执行器逐笔写前的落盘按同一判据。

## VID-PLAT-RTPM-FST 系统请求的 F 状态

### 两个 DDI

| DDI | 谁调 | IRQL | 做什么 |
|---|---|---|---|
| `DxgkDdiSetPowerComponentFState` | 系统对某个组件请求 F0 或 F1 | 不高于 `DISPATCH` | 判定入参，记目标与"完成回调未调"，排一次工作项 |
| `DxgkDdiPowerRuntimeControlRequest` | PEP 与 dxgkrnl | 不高于 `DISPATCH` | 三个电源管理 GUID 记状态，其余 GUID 返回 `STATUS_NOT_SUPPORTED` 并写原因 |

- 两个 DDI 的本体在 `driver/rtpm_hub.c`：入参判定、计数与分派在那里，视频组件的请求经 `GPU_DEVICE.RtpmHub.Sinks` 交本模块的 `RkgVidRtpmSysRequest` 执行。
- 两个 DDI 在 `DriverEntry` 无条件登记，两个变体相同。系统只在 `DRIVERCAPS.SupportRuntimePowerManagement` 为真时调用它们；能力位由报告的组件数决定。开关为 0 或 2 时报告的组件数为 0，两个 DDI 登记了但不会被调用。
- `DxgkDdiSetPowerComponentFState` 的入参：组件序不小于报告的组件数、F 状态不小于该组件的状态数时返回 `STATUS_INVALID_PARAMETER`，写一行 `W` 带入参，不调完成回调。组件 0 只有 F0：收到 F0 时返回 `STATUS_SUCCESS`，不动作、不调完成回调。开关 `GpuRtpm` 为 1 时组件 0 的请求在入参检查之前转交运行时电源组件。
- 视频组件的请求在 `RtpmLock` 下记目标（`RtpmSysTarget`）与"完成回调未调"（`RtpmSysPending`），没有排着的工作项时排一次，返回 `STATUS_SUCCESS`。DDI 不取 `CtlLock`、不访问硬件、不等待：链要 `PASSIVE` 与 `CtlLock`，这些都在工作项里做。
- 工作项没有分配（`DriverEntry` 没有登记本驱动的驱动对象，或 `ExAllocatePool2` 失败）或设备正在停止时，DDI 不动硬件，在返回之前同步调一次完成回调并写一行 `W`。说明页允许同步或异步完成。
- 控制请求：`GUID_DXGKDDI_POWER_MANAGEMENT_PREPARE_TO_START`、`_STARTED`、`_STOPPED` 各记电源管理状态 1、2、3（诊断出参的 `RtpmPmState`），`BytesReturned` 非空时写 0，返回 `STATUS_SUCCESS` 并写一行 `I`；其它 GUID 返回 `STATUS_NOT_SUPPORTED`，写一行 `W` 带 GUID 原文与两段缓冲长度，同一 GUID 只写第一次；空指针返回 `STATUS_INVALID_PARAMETER`。
- 驱动不调用 `DxgkCbSetPowerComponentActive` 与 `DxgkCbSetPowerComponentIdle`：引擎组件的空闲由系统判，驱动自己打开节点的那一支也不经这两个函数。

### 完成协议

- 每一次带 `DriverCompletesFStateTransition` 的切换请求恰好调一次完成回调：做了下电或上电、拒绝（忙、复位待处理、整卡复位）、已在目标状态都算完成；"整卡复位推迟"与"设备正在停止"两种不在这里调，前者由 `RestartFromTimeout` 之后的工作项做，后者由停止设备一侧补调。
- 完成回调在放掉 `CtlLock` 与 `RtpmLock` 之后调用。工作项先清这个组件的"未调"标记、再调回调：系统可能在回调返回之后立刻下发同一个组件的下一次切换，那时标记必须已是 0。清标记与"已排队"的先后另有约定：工作项收尾时先清"已排队"，若期间又排进来了请求（`RtpmRequeue`）就再排一次，新请求因此不会丢。
- 停止设备：停工作项之后（`RkgVidRtpmSuspend` 返回、不持任何驱动锁），对每个"完成回调未调"的组件，电源管理状态不是"已停止"时调一次完成回调并写一行 `I`；已经收到 `_STOPPED` 时只清标记并写一行 `W`——说明页规定 `STOPPED` 之后驱动不应再调电源运行时函数。
- 本模块不为组件 0 调完成回调（它在本表里只有 F0，标志为 0；`GpuRtpm` 为 1 时它的完成回调由运行时电源组件调）。标志为 0 的组件调了回调会使电源框架等一个不会再来的完成，标志为 1 的组件漏调会使它停住。

### 驱动请求与系统请求同时存在

工作项对每个组件先处理驱动自己的"要打开"（F1 期间到达的提交），再按此时的状态处理系统请求。因此系统要 F1 而同时有作业到达时，先把节点带回 F0、再判 F1：判定看到刚到达的作业，按"忙"拒绝。这一次系统请求照样完成一次（不动硬件），驱动自管在下一次空闲时重新计时。

### 与整卡复位的互斥

- 整卡复位不取 `CtlLock`（它持 `HwGate` 独占），工作项持有 `CtlLock`，两者不能靠锁互斥。用一对标志：工作项在每次节点切换之前先写"切换中"（`RtpmSwitching`），再读整卡复位进行中的 `Tdr.Active`；整卡复位在入口已置 `Tdr.Active`，随后在取 `HwGate` 独占之前经 `driver/rtpm_hub.c` 的 `RkgRtpmHubTdrQuiesce` 调本模块的 `RkgVidRtpmTdrWait`（在组件 0 一段之后）：不在切换中时直接返回，否则等静默事件 `GPU_DEVICE.RtpmHub.Quiet[RKG_RTPM_DOM_VID]`（`RtpmSwitching` 一律经 `RkgRtpmSwitchingSet` 写：置 1 先清事件，置 0 后置事件），按事件醒、不睡眠轮询，直到与组件 0 一段共用的截止时刻：本次整卡复位的 `Tdr.T0` + `RKG_TDR_RTPM_QUIESCE_MS`（3000 ms，见[运行时电源组件的设计](../../../kmd/power/runtime-pm/design.md)"与整卡复位的互斥"）。链不取 `HwGate`，在取 `HwGate` 独占之前等不会与复位相撞；`RkgVidTdrReset` 只按引擎复位，不再等。
- 两边各自先写自己的、再读对方的，读与写都用互锁操作，因此至少有一边看到对方：要么工作项看到复位进行中而不动硬件（F1 拒绝、F0 推迟），要么复位等到这一次切换做完再访问单元。到截止时刻仍不归零时写一行 `E`（组件、本段实测毫秒、共用预算）并继续；一次切换最长是一条链，远小于 TDR 的时限。
- 推迟的 F0 请求留在 `RtpmSysPending` 里；`RestartFromTimeout` 末尾（`Tdr.Active` 已清）排一次工作项，由它按当时的状态完成。

### 状态与锁

| 数据 | 谁写 | 谁读 | 锁 |
|---|---|---|---|
| `RtpmSysPending`、`RtpmSysTarget`、`RtpmRequeue`、`RtpmQueued`、`RtpmStopping` | 系统请求（`RkgVidRtpmSysRequest`，由 `driver/rtpm_hub.c` 的 F 状态 DDI 经登记表调用）、工作项、停止一侧 | 同上 | `RtpmLock`（自旋锁）；"核对停止中、置请求、置已排队、排工作项"在同一段临界区里 |
| `RtpmSwitching`、`RtpmSwitchComp` | 工作项（持 `CtlLock`；`RtpmSwitching` 经 `RkgRtpmSwitchingSet` 写，同时维护 `RtpmHub.Quiet[RKG_RTPM_DOM_VID]`） | 整卡复位一侧的工作项外入口与链 | 互锁操作；写与读的次序见上一节 |
| `GPU_DEVICE.RtpmHub.PmState`、控制请求的 GUID 去重表（`RtpmHub.CtlShown`） | 控制请求 DDI（`driver/rtpm_hub.c`） | 停止设备的补调、诊断出参 | `PmState` 用互锁交换；去重表在 `RtpmHub.Lock`（叶级自旋锁）下比较与拷贝，日志在锁外写 |
| 完成回调 | 工作项（放掉全部锁之后）、`RkgVidRtpmSysRequest` 的同步那一支、停止设备 | — | 不持任何驱动锁 |

## VID-PLAT-RTPM-IDLE 驱动自管的空闲下电

开关为 2（驱动自管）时由驱动自己判空闲，并在连续空闲达到空闲时长之后关闭节点；开关为 1 时空闲由系统判，为 0 时什么都不做。三种取值都走同一套节点下电与上电。

### 什么时候布置

- 每个视频组件一个空闲计时器，由 `KTIMER` 与一个 `KDPC` 组成，用组件的结构同时记设备与组件序：`KDPC` 的上下文只有一个指针。
- 启动设备建好组件表之后建立并布置一次；回到 D0 之后重新布置一次。此后一直不用的节点也会在空闲时长之后关闭。
- 空闲边沿：作业完成并上报之后、本节点各引擎的队列为空且没有作业在执行时布置（`driver/vdec.c` 的 `vidJobPump` 在队列空时的那一处）。一个节点的两个引擎共用一个组件，两个引擎的队列与"在执行"合成一组入参：任一引擎忙时不布置。按引擎计时会在一个引擎空闲时关掉另一个仍在用的单元。
- 节点上电时组件先回 F0、再推队列（上电第 2、3 步）：上电之后的第一个空闲边沿（作业完成，或队列本来就空）因此布置计时器。先推队列、后回 F0 时，这一次上电期间的空闲边沿都看到 F1、不布置，节点要等下一个作业完成才会再次计时。
- 判定是纯函数 `RkgVidRtpmIdleArm`：开关为 2、组件还在 F0、队列为空、没有作业在执行时返回 1。开关为 1 与 0 时返回 0，一笔都不布置。

### 到期与处理

- 到期时间每次都是 100 ms（`RKG_VID_RTPM_IDLE_DUE`，`KeSetTimer` 用负数表示相对时间，单位 100 ns）。
- 到期时 DPC 在 `RtpmLock` 下核对"停止中"，没有停止时置本组件的"要关闭"并排一次工作项。不取 `CtlLock`、不访问硬件。
- 工作项按 `RkgVidRtpmPlan`（目标 F1）处理：忙、复位待处理或整卡复位时拒绝，不重新布置——那说明刚有作业到达，作业完成之后自然有下一次空闲边沿。已在 F1 时只清请求。拒绝写与系统请求同一条 `W` 行。
- 提交入队（含 F1 期间的受理）时取消本节点的计时器并清"要关闭"：有作业到了，节点不能在下一次计时器期满时关掉。取消与到期竞争时由工作项自己的判定保底——那一刻队列不空，按"忙"拒绝。

### 停止与 D3

- 停止设备与 D3 之前（取 `CtlLock` 之前）：置"停止中"，对每个计时器 `KeCancelTimer`，`KeFlushQueuedDpcs`，再等"已排队"归 0。
- `KeFlushQueuedDpcs` 只排空当前处理器上已排队的 DPC，而计时器的 DPC 挂在设置它的处理器上。因此 DPC 一侧的"核对停止中、置已排队、排工作项"与停止一侧的"置停止中"在同一把锁的同一临界区里：置起之后不会再有新的排入，越过核对的那一次已经置了"已排队"，由上一条的等待收住。
- 停止设备与 D3 的重同步清掉全部"要关闭"；D0 之后重新布置。

### 状态与锁

| 数据 | 谁写 | 谁读 | 锁 |
|---|---|---|---|
| 每组件的"要关闭"（`RtpmWantDown`） | 计时器的 DPC | 工作项 | `RtpmLock`；"核对停止中、置要关闭、置已排队、排工作项"在同一段临界区里 |
| 计时器与 DPC 是否已建立（`RtpmTimer[].Inited`） | 启动设备（只第一次） | DPC、布置与取消 | 互锁操作；对象建好之后才发布 |
| 计时器的到期时间 | 布置（启动设备、D0、空闲边沿）与取消（提交入队、停止设备与 D3） | — | `KeSetTimer` 与 `KeCancelTimer` 自身 |
