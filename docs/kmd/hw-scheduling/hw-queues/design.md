# 硬件上下文与硬件队列的设计

本文件写硬件上下文与硬件队列的对象模型、建毁流程、无组队列的分路、进度栅栏映射的建立与释放，以及这样做的理由。

## 概述

两个驱动对象对应系统交给驱动的两种句柄。

| 对象 | 魔数 | 对应什么 | 关键字段 |
|---|---|---|---|
| `RKG_HWCTX` | `0x48474B52` | `CreateHwContext` 回的硬件上下文句柄 | `Group`（有预留时是一个 WDDM 组）、`System`（只建簿记）、`HwQList`、`DevLink` |
| `RKG_HWQ` | `0x51474B52` | `CreateHwQueue` 回的硬件队列句柄 | `OwnerKind`（属于硬件上下文还是普通上下文）、`CsIndex`（组里的 CS 号）、`QueuePath`（有组、系统、GDI）、`Queue`、`SubLock` 与 `Subs`、进度栅栏三样 |

- 硬件上下文与普通上下文都能挂硬件队列。归属按句柄的魔数分辨（`RkgHwqOwnerResolve`），不靠调用方约定。普通上下文必须是在 `CreateContext` 时带了 `HwQueueSupported` 的那个。
- 有组的归属占组里一个 CS 队列号，环、接口页与同步对象照组的规则分配。无组的归属（系统上下文、GDI 空上下文）不占 CS 号，也不访问硬件。
- 同步对象在组建立时按 8 个队列一次分好（`RKG_GROUP` 的 `Syncobjs`，大小是 `RKG_MAX_CS_PER_CSG` 乘以 `JS_SYNCOBJ_STRIDE`），因此建组之后再占队列号也有同步对象可用，固件与 CPU 都按队列号在块内定位。
- 私有数据长度分四档：0 表示没有私有数据，采用缺省；正好够一个结构表示按字段建；短一字节拒绝；超长取前缀。判定是两个纯函数（`RkgHwCtxPlan`、`RkgHwQueuePrivPlan`），内核与主机单测编同一份。

## KMD-HWS-HWQ-CTX 硬件上下文

### 触发条件

当系统调 `CreateHwContext`（PASSIVE）、`DestroyHwContext`（PASSIVE），或 `DestroyDevice` 发现还有硬件上下文没有销毁时，进入这一节。

### 流程

1. 核对首参是不是本驱动的设备对象。首参是适配器句柄或空指针时返回 `STATUS_INVALID_PARAMETER` 并写原因：适配器启动期为系统设备建硬件上下文的路径不在本驱动实现。
2. 按长度把私有数据拷到栈上的 `RKG_CTX_PRIV`，不可读时拒绝。随后 `RkgHwqCreateHwContextEntry` 依次核对空指针、非设备句柄、空入参、节点序号、私有数据长度与字段、队列数；节点序号不是 0 拒绝（单节点驱动）。
3. 引擎不在 `READY` 或 `RESETTING` 时返回 `STATUS_DEVICE_NOT_READY`。
4. 查所在进程有没有内核对象预留区（`P->Vm` 非空且 `P->LeafCount` 等于 `RKG_RESV_LEAVES`）。有预留时数一遍 WDDM 组，到门上限 `RKG_WDDM_GROUP_LIMIT`（64）返回 `STATUS_DEVICE_BUSY`；否则调 `RkgGroupCreateWddmEx` 建组，私有数据是长度 0 时先填缺省（1 个队列、MEDIUM 档、全核 mask、环 64 KiB）。
5. 分配 `RKG_HWCTX`，挂设备链，回填系统句柄，`ContextCaps.UseIoMmu` 报 1（GPU 用自己的 MMU 取址 `[推断]`）。有组时把系统传入的运行时句柄记到组上（`G->hHwContext`，引擎复位后作废用），把驱动句柄记到 `G->SchedLogContext`（调度日志条目用）。
6. 销毁：`RkgHwCtxDestroy` 逐个摘下 `HwQList` 上的队列，交 `RkgHwqDestroyOne` 拆（下文"队列号的拆除与回收"）。随后摘设备链、`RkgGroupDestroyWddm` 放组引用、释放对象。
7. `DestroyDevice` 的路径（`RkgHwCtxCleanupDevice`）对每个还挂着的硬件上下文调同一个销毁函数，日志的原因写 `(by DestroyDevice)`。

### 并发与加锁

- IRQL：两个 DDI 与设备拆除都在 `PASSIVE`。
- 设备链 `HwCtxList`、`HwContexts` 计数与每个上下文的 `HwQList` 由 `Dev->DevListLock`（自旋锁）保护。
- 数组与组状态在 `SchedLock`（`KMUTEX`）下读写：数 WDDM 组、`RkgGroupCreateWddmEx`、`RkgGroupDestroyWddm` 各自取锁。
- 组的引用按建组函数的约定转移：成功时组持有进程 VM 的引用，销毁时随组放掉。

## KMD-HWS-HWQ-QADD 硬件队列的建立

### 触发条件

当系统在有组的归属上（硬件上下文，或带 `HwQueueSupported` 的普通上下文）调 `CreateHwQueue` 时，进入这一节。

### 流程

1. 解析归属，核归属属于本适配器。私有数据按 `RKG_HWQ_PRIV` 判定：`Magic` 为 `'HKGR'`、`Version` 为 1、`Flags` 为 0、`Priority` 为 0..15、`RingSize` 是 4 KiB..64 KiB 的 2 的幂。长度 0 时取优先级 0、环 64 KiB。
2. `RkgGroupAddHwQueue` 在锁外建两个内核缓冲：环建在进程的内核对象预留区，接口页建在 MCU 窗口，两者都不执行、不缓存。随后在 `HwGate` 共享与 `SchedLock` 内占号：号是当前的 `QueueCount`，上限是 `min(CsSlotCount, 8)`；占号时初始化待发链与未完成链。调度线程看到的新队列一定已经带着环与接口页。
3. 分配 `RKG_HWQ`，填归属、`CsIndex`、进度栅栏三样与 `Queue`，挂归属对象的 `HwQList`，回填系统句柄。
4. 组在槽上且 `ACTIVE`、硬件可用时，按 kbase 的 `onslot_csg_add_new_queue` 当场编程这个 CS 槽：环参数、门铃号（槽号 + 1）、`START`，翻该 CS 的 `doorbell_req` 并写 CSG 门铃寄存器 `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1832-1905]`。组不在槽上时门铃号为 0，等下一次绑槽的全量编程；门铃号为 0 的队列不推环（0 号是全局门铃）。日志写明组当前的槽号与是否已编程。
5. 内核缓冲建立失败或归属在占号时已经不可用时，释放已建的缓冲并返回失败，日志写原因。

### 并发与加锁

- IRQL：`PASSIVE`（内核缓冲的建立与映射不能在更高 IRQL 做）。
- 占号、`QueueCount` 与 CS 槽的编程在 `HwGate` 共享与 `SchedLock` 下做；内核缓冲的建立与销毁在锁外做，避免在锁内做慢活。
- 归属对象的队列计数与链在 `DevListLock` 下改。
- 提交路径在 `DISPATCH` 下只读 `RKG_HWQ.Queue`，不拿 `SchedLock`；队列在挂进归属对象的链之前对提交路径不可见。

## KMD-HWS-HWQ-QFREE 队列号的拆除与回收

### 触发条件

当系统调 `DestroyHwQueue`，或拆硬件上下文、拆上下文、拆设备要收掉残留队列时，进入这一节。

### 流程

三个入口（`RkgDxgkDestroyHwQueue`、`RkgHwCtxDestroy`、`RkgHwqTeardownContextQueues`）只负责把 `RKG_HWQ` 从各自的链上摘下，再交同一个 `RkgHwqDestroyOne`。它返回前同步了结这条队列的全部作业，再放簿记；系统随后回收进度栅栏，驱动不再写它。依据：panthor 拆组时作业以错误收尾 `[参考: linux/panthor/panthor_sched.c:3789-3820]`；`DXGKDDI_DESTROYHWQUEUE` 只有单参，没有写驱动可以拒绝 `[SDK: shared/d3dkmddi.h:1335-1343]`。`DestroyHwQueue` 一律返回 `STATUS_SUCCESS`。

1. 两种队列都先持 `SysRunLock` 作废尚未交给调度线程的提交（进度栅栏按序推进）；无组队列（系统、GDI 上下文）随后放驱动建的栅栏映射。
2. 有组队列随后由 `RkgGroupRemoveHwQueue` 了结组里的作业。判定在纯函数 `RkgHwqDestroyPlan`（`driver/hwq_calc.c`）：

| 现场 | 结果 | 做法 |
|---|---|---|
| 组不在槽上执行 | `OFF` | 这条队列的待发与未完成作业带错退役，按序写进度栅栏 |
| 组在槽且 `ACTIVE`，按 kbase `halt_stream_sync` 停这个 CS 后 `CS_ACK` 状态域为 `STOP` | `STOPPED` | 先收一次完成，其余作业带错退役 `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1357-1420]` |
| 等待上限内 `CS_ACK` 没有到 `START` 或 `STOP`，或固件不可用 | `KILL` | 终止所在组，全部作业带错退役；`TERMINATE` 也不确认时组留在槽上等复位 |

   进入拆除时这个号先标为废弃（`RKG_QUEUE.Dead`）：之后不推环，组离槽再回槽时全量编程对这个 CS 只写 `STOP`。下面放锁等待期间，这个 CS 因此不会被重新启动。

   停 CS 之前先看组的挂起请求：`SUSPEND` 已发出、还在等确认时，固件在挂起完成之前不确认同一 CSG 上的其它请求，这时写 `STOP` 只会等到超时、误判为停不下。所以先放锁轮询（每 1 ms 推进一次全部挂起请求），挂起确认后组离槽就按"组不在槽上执行"了结；挂起升级为终止时同样离槽。kbase 也只在槽处于运行态时停 CS `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1430-1560]`。

   停 CS 的序列：`CS_REQ` 状态域是 `START` 而 `CS_ACK` 还不是时先等到 `START`；`CS_REQ` 状态域置 `STOP`，翻该 CS 的 `doorbell_req`，写 CSG 门铃寄存器，等 `CS_ACK`。

   两次等待各取一份上限，取值照 kbase `halt_stream_sync` 用的 `CSF_FIRMWARE_TIMEOUT`（纯函数 `RkgHwqFwTimeoutMs`，`driver/hwq_calc.c`）：
   - 周期数取 `CSF_FIRMWARE_TIMEOUT_CYCLES`（7.5e9）与 `CSF_FIRMWARE_PING_TIMEOUT_CYCLES`（6e8）的小者 `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h:180、236]` `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/backend/gpu/mali_kbase_time.c:45-46]`。
   - 除以频率表最低一档的频率（kHz）得毫秒。kbase 取设备树频率表的最低项，没有频率表时取参考频率 100 MHz `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_core_linux.c:3442-3474]` `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/backend/gpu/mali_kbase_time.c:215-226、255-293]`。本驱动的最低档是 `driver/gpuclk.h` 频率表的第一项 198 MHz。
   - 不低于 `MAX_TIMEOUT_MS`（4500 ms）时取 4500 ms `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h:305]`。
   - 结果为 3030 ms。

   上限是数秒，持锁等这么久会挡住调度线程与复位。等待因此先持锁忙等约 2 ms，之后每 1 ms 放开 `SchedLock` 与 `HwGate` 共享再取回。每次取回后复核组仍在原槽、状态为 `ACTIVE`、硬件可用；不满足时（组在期间被挂起、终止或复位）不再看这个槽，组已离开原槽就按"组不在槽上执行"了结，仍在原槽而硬件不可用时按 `KILL` 了结。

   等待期间调用方仍持 `SysRunLock`，系统上下文队列的执行随之推迟，推迟的时长是挂起确认与 STOP 确认的时长（挂起确认开发板实测 41～255 ms，上限是固件确认上限）。拆除完成的日志行 `sched: wddm group … queue … removed (hw queue)` 写出 `start_wait_us`（等 `START` 的时长）与 `stop_ack_us`（写 `STOP` 到确认的时长）；作业数只数带错退役的，`STOP` 之前已正常完成的作业按正常完成上报、不计入。
3. CS 号的收回由 `RkgHwqIndexPlan` 判：末位的号缩回 `QueueCount`；中间的号保持废弃，不再编程、不推环，环与接口页随组释放。同步对象与环指针按号定位，不重排。

   缩号时末尾连续的废弃号一并收回（`RkgHwqQueueCountAfter`）：建队列只取 `QueueCount` 这个号，先拆中间、再拆末位之后留在末尾的废弃号不收回的话，号只增不减，反复建拆会用完 8 个号。收回的废弃号的环与接口页在组仍在槽上时挂保留链，不在槽上时当场释放。
4. 环与接口页（纯函数 `RkgHwqDestroyKeepBo`）：组不占槽，或组在槽上 `ACTIVE` 且这个 CS 的 `STOP` 已确认时，在锁外当场释放；其余情形挂组的保留链（`ZombieBo`），由调度线程在组离槽之后摘下销毁，组销毁时一并收尾。要留的有两种：`KILL` 之后组仍留在槽上；进来时组已经终止而留在槽上（此前杀组的 `TERMINATE` 没有确认、等复位）——这时了结方式是 `OFF`、没有发过 `STOP`，固件仍可能访问这条队列的环与接口页。
5. 组离开 `ACTIVE` 时复位全部 CS 槽（`0..CsSlotCount-1`），没有活队列的 CS 槽只写 `STOP`、不做记账：固件在下一次 CSG `START` 时读各 CS 槽的请求，留着旧的 `START` 会让它去跑已释放的环 `[参考: linux/panthor/panthor_sched.c:1397-1410]`。全量编程同样只编程活队列，其余 CS 槽写 `STOP`。

### 并发与加锁

- IRQL：`PASSIVE`。
- 锁序：`SysRunLock` → `HwGate` 共享 → `SchedLock`（两种队列相同）；内核缓冲的释放在锁外。`ResetHwEngine` 读栅栏现场时同样持 `SysRunLock`，拆除与它互斥。保留链的摘取由调度线程在 `SchedLock` 下做，一次一对。
- 停 CS 与作业退役在同一段 `SchedLock` 里做，调度线程看不到半拆的队列；拆号前先作废待发表上的提交（见[硬件队列提交与进度栅栏](../hwq-submit/design.md#KMD-HWS-SUB-STAGE%20提交入队与作业交接)）。

## KMD-HWS-HWQ-PATH 无组队列与上下文标志

### 触发条件

当 `CreateContext` 或 `CreateNullContext` 带着 `HwQueueSupported` 来，或系统在系统上下文、GDI 空上下文上调 `CreateHwQueue`，或这两种上下文被销毁、设备被拆除时，进入这一节。

### 流程

1. 接受判定：`RkgHwqAcceptHwQueueSupported(HwSchActive, DDI 已挂)` 只在两项都成立时回接受。开关为 1 但系统不允许时，DDI 表虽然挂着，普通上下文仍按改动前拒绝。
2. 普通上下文：`RkgCreateUserContext` 接受时置 `RKG_CONTEXT.HwQueueSupported`，日志写 `ddi: context <p>: HwQueueSupported accepted …`；此后这个上下文可以挂硬件队列，队列沿用它自己的任务组。
3. 系统上下文：`RkgCreateUserContext` 的 `System` 分支同样接受，只建簿记，不建组。它的队列由 CPU 执行分页命令表。
4. GDI 空上下文：`RkgHwqNullCtxPlan` 分三档：标志没有这一位时按原样建（与改动前相同）；有这一位且硬件调度生效时接受并置 `RKG_CONTEXT.HwQueueSupported`；有这一位但没生效时返回 `STATUS_NOT_SUPPORTED` 并写原因。它的队列由 CPU 执行至多一条 blt/fill 记录。
5. 队列分路：`RkgHwqQueuePath(归属种类, 有没有组, 是不是空上下文)` 给出有组、系统、GDI、拒绝四种结果。无组队列的 `CsIndex` 记 `RKG_HWQ_NO_INDEX`、`Queue` 为 NULL，另挂 `Dev->SysHwQList`，供调度线程执行延后的提交。
6. 拆上下文时，`RkgHwqTeardownContextQueues` 把挂在这个上下文上的队列全部摘掉：有组的先作废未执行的提交再拆 CS 号；无组的在 `SysRunLock` 下作废提交、放驱动映射、摘两条链。
7. 设备拆除时，`DestroyDevice` 先按 `CtxList` 逐个销毁残留的上下文（系统上下文与 GDI 空上下文都挂在上面，销毁时拆它们的硬件队列，同时摘 `Link` 与 `SysLink`），再代为销毁还挂着的硬件上下文。每条队列都挂在一个上下文或硬件上下文上，`SysHwQList` 上不会剩下本设备的队列，因此不另按 `SysHwQList` 清理。

### 用户态建上下文的系统条件

用户态驱动建上下文有两条 API。`pfnCreateContextVirtualCb`（内部是 `D3DKMTCreateContextVirtual`）能到驱动：系统把它转成 `CreateContext`，带 `VirtualAddressing`，硬件调度生效时再带 `HwQueueSupported`。`D3DKMTCreateContext` 也能到驱动，但带 `HwQueueSupported` 时在系统侧就被拒。

- `D3DKMTCreateHwContext` 在本系统（Windows 11 26100，构建号 10.0.26100.9444）到不了任何驱动：`dxgkrnl.sys` 的同名导出是常量桩，直接返回 `0xC0000002`，不读适配器、设备或驱动的任何状态。开发板上的 `kmtsmoke -hwqueue` 取得 `nt=0xC0000002`，内核日志里除挂表行外没有硬件上下文行，与这条一致。
- `D3DKMTCreateContextVirtual` 的判定都在调驱动之前，失败一律返回 `0xC0000001`：

| 条件 | 不满足时 |
|---|---|
| `Flags` 没有 `HwQueueSupported`（bit4，`0x10`）而节点声明了上下文调度 | 返回 `0xC0000001` |
| `Flags` 有 `0x10` 而节点没有声明上下文调度 | 返回 `0xC0000001` |
| `Flags` 有 `0x10` 而系统的 WDDM 版本低于 2.5 | 返回 `0xC0000001` |
| 上面三条都满足，但这次建上下文不是虚拟上下文 | 返回 `0xC0000001` |
| `Flags` 的保留位非 0（整份 `Flags` 不小于 `0x80`）又带 `0x10` | 返回 `0xC0000001` |

- 只有 `D3DKMTCreateContextVirtual` 这条路能带 `0x10`：上表第四行要求上下文对象上的“虚拟上下文”标志字节非 0，这个字节只有经虚拟上下文那条入口才置 1。
- 条件通过后，系统在 DDI 的 `DXGKARG_CREATECONTEXT.Flags` 上补 `0x10`，再调驱动的 `CreateContext`。驱动侧就是 `RkgCreateUserContext` 接受 `HwQueueSupported` 的那条路。
- 因此这部分条件在用户态驱动一侧：驱动对带 `HwQueueSupported` 的上下文与它的硬件队列已经接得住，系统拒绝发生在调到驱动之前。用户态驱动要按 `D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS)` 的 `HwSchEnabled` 给 `D3DKMT_CREATECONTEXTVIRTUAL.Flags` 补 `0x10`；`HwSchEnabled` 为 0 时保持 `Flags.Value` 为 0，与没有打开硬件调度时相同。改法在 D3D 用户态驱动与 mesa 的文档里，不在本模块。

### 并发与加锁

- IRQL：建上下文、建队列、拆上下文、拆设备都在 `PASSIVE`。
- `SysRunLock`（`KMUTEX`）串行化无组队列的执行与拆除。锁序是 `SysRunLock` → `PagingLock` → `HwGate` → `SchedLock` → `DevListLock`，见 `driver/wddmif.h`。
- `Dev->SysHwQList` 与每个队列的 `Link`、`SysLink` 由 `DevListLock` 保护；摘链在锁内，作废提交与放映射在锁外（持 `SysRunLock`）。
- 接受判定的两个纯函数不带锁：调用者在入口拿当次读到的 `HwSchActive` 与挂表状态传入。

## KMD-HWS-HWQ-MAP 进度栅栏的内核映射

### 触发条件

当 `CreateHwQueue` 收到进度栅栏的句柄、CPU 地址与 GPU 地址，或拆队列、拆上下文、拆设备需要放掉驱动建的映射时，进入这一节。

### 流程

建队列给的 CPU 地址是只读映射（"Read-only mapping of the fence value for the CPU" `[SDK: shared/d3dkmddi.h:1655]`），驱动只把它写进日志，不读不写。写地址只有两个来源：每笔提交给的内核地址（"Kernel mode CPU VA of the fence being signaled" `[SDK: shared/d3dkmddi.h:5259]`）与驱动自己建的映射。`RkgHwqCreateFencePlan` 按队列路径与 GPU 地址选出两档之一：

| 档 | 条件 | 做法 |
|---|---|---|
| 建驱动映射 | 系统上下文、GPU 地址非 0 | 在 `PASSIVE` 经分页进程页表，把栅栏页换成物理地址并按页映射到系统空间（`RkgPagingFenceMap`）。页表尚未描述这一页时记 `FencePending`，队列仍然建成，完成路径补建 |
| 由每次提交提供写地址 | 其余（有组队列、GDI 队列、GPU 地址为 0 的系统队列） | 不建映射，`FencePending` 为 0；无组队列的每次提交必须给非空且 8 字节对齐的 CPU 地址 |

- GDI 空上下文的 GPU 地址在 GDI 进程的地址空间里，不是分页进程的地址空间。驱动不拿分页进程的页表去映射它，按"等提交给写地址"处理，并在建队列日志里写明原因。
- 映射的生命周期只覆盖驱动建的那一种。拆队列、拆上下文或设备拆除时，在作废未执行的提交之后调 `RkgHwqFenceMapRelease`；它释放 MDL 并清 `FencePending`。三条路都持 `SysRunLock`，只有 `DestroyHwQueue` 的设备已失效防御分支例外，那时没有并发的提交与补建。
- 写值本身归[硬件队列提交与进度栅栏](../hwq-submit/README.md)：完成时把 64 位值原子写到生效的地址，先写值后报中断。

### 并发与加锁

- IRQL：建映射与放映射都在 `PASSIVE`。页表遍历与 MDL 建立不能在 `DISPATCH` 做。
- 补建在完成路径做，持 `SysRunLock`；建队列时的映射在 `SysRunLock` 之外，那时队列还没有挂进 `SysHwQList`，没有并发的提交。
- `FenceMapVa`、`FenceMdl`、`FencePending` 只在上述两条路与拆除路径改，读写都在 `SysRunLock` 或队列对提交路径不可见的窗口内。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 第一阶段只做 WDDM 2.7 的硬件调度，原生栅栏与用户态直接提交留到第二、三阶段 | 当系统未开放用户态直接提交时，做门铃建毁与用户态写环没有可测的对象；原生栅栏还要求升接口版本并改用户态驱动。因此先做 2.7 的上下文、队列、提交与栅栏 | 一次做完三个阶段 | 维护者决定 |
| 硬件上下文映射成一个 WDDM 任务组 | 组已经带环、接口页、同步对象与绑槽逻辑，硬件上下文复用它就不必另建一套队列与门限 | 为硬件上下文另建一套队列对象 | `driver/hwq.c` 的 `RkgDxgkCreateHwContext` |
| 没有内核对象预留区的进程只建簿记 | 组的环与同步对象要放进程 VM 的预留区，没有预留就无处放。这种上下文上的建队列请求拒绝并写原因 | 在内核空间挤一块给无预留的进程 | `driver/hwq.c` 的 `RkgDxgkCreateHwContext`、`RkgDxgkCreateHwQueue` |
| 系统与 GDI 上下文不建组、队列不占 CS 号 | 分页命令表与 GDI 的 blt/fill 记录由 CPU 执行，不进 GPU 的调度队列；占 CS 号反而要在组里排一个永远不写环的位置 | 给分页进程也建一个组 | `driver/hwq_calc.c` 的 `RkgHwqQueuePath` |
| 中间的号废弃、不重排 | 同步对象地址与环指针都按队列号引用，拆中间的号要整体重排 | 支持任意号拆除并重排；拆不了就拒绝 `DestroyHwQueue` | `driver/hwq_calc.c` 的 `RkgHwqIndexPlan` |
| 拆在槽的队列先停这个 CS，停不下才终止组 | WDDM 按队列调 `DestroyHwQueue`，kbase 也按队列停（`halt_stream_sync`）；终止整组会丢掉同组别的队列的作业 | 有未完成作业就终止整组 | `driver/group.c` 的 `RkgGroupRemoveHwQueue`、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:1357-1420]` |
| 停不下、组留槽时环与接口页留到组离槽 | 固件可能还在引用它们，立即释放会让固件写已经释放的映射。因此挂保留链，等组离槽后释放 | 立即释放 | `driver/group.c` 的 `RkgGroupRemoveHwQueue`、`RkgGroupZombieTakeLocked` |
| 同步对象按 8 个队列预分 | 建组时不知道之后会占几个硬件队列号，按上限一次分好，建组后再占号也有同步对象可用 | 每建一个队列再扩容一块 | `driver/group.c` 的 `RkgGroupCreateWddmEx` |
| 系统上下文的栅栏按分页进程页表映射 | 系统上下文与分页进程是同一个地址空间，栅栏的 GPU VA 可以经它的页表换成内核可写地址；这样建队列时可以只给 GPU 地址 | 要求系统在建队列时给 CPU 地址 | `driver/paging.c` 的 `RkgPagingFenceMap` |
| GDI 上下文的栅栏不映射，等提交给写地址 | GDI 的 GPU VA 在 GDI 进程的地址空间里，拿分页进程的页表映射会写到别的进程去 | 按分页进程页表映射 GDI 的栅栏 | `driver/hwq.c` 的 `RkgDxgkCreateHwQueue` |
| 拒绝日志按具体原因分开限频 | 上板时同一原因可能每秒出现上万次，只写结论会让日志看不出对象与取值；按原因分开后第一次写全，之后每 64 次一行计数 | 每次拒绝都写全 | `driver/hwq.c` 的 `RkgHwqRejectGate`、`driver/hwq_calc.c` 的 `RkgHwqRejectAction` |
