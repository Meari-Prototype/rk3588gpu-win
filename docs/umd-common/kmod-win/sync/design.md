# 同步的设计

- 文档号：`UMC-KMOD-SYNC`。

本文件写监视栅栏原语、VM 时间线、分页栅栏与共享栅栏的工作原理。

- 术语：监视栅栏 = WDDM monitored fence；点 = 栅栏计数器的一个取值。
- 以下 `pan_wddm_fence.c`、`pan_wddm_fence.h`、`pan_wddm_kmod.c` 都指 `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/` 下的文件。

## UMC-KMOD-SYNC-FENCE 监视栅栏原语

### 触发条件

上层建栅栏、读当前值、发信号或等待时。

### 流程

一个监视栅栏是 dxgkrnl 的 64 位单调计数器对象。本模块建法固定为 `D3DDDI_MONITORED_FENCE` 加 `NoGPUAccess=1`：不要 GPU 虚拟地址，GPU 侧等与信号经上下文接口，不经过栅栏页，见 `pan_wddm_fence.c` 的 `pan_wddm_fence_create`。

`struct pan_wddm_fence` 是三件套快照：句柄、CPU 只读映射、GPU 地址（NoGPUAccess 建法下恒 0），见 `pan_wddm_fence.h`。按值拷贝即可传递，"等第 value 点"由快照加值共同表达；gallium 的 pipe_fence 直接存这份快照。

#### 句柄归属与生命周期

| 栅栏 | 谁建 | 谁毁 |
|---|---|---|
| Vulkan 的 vk_sync 对象 | vk_sync init 时建 | finish 时毁，见 `vk_wddm_sync.c` 的 `vk_wddm_sync_init`、`vk_wddm_sync_finish` |
| VM 时间线栅栏 | 首次使用时懒建，须持 VM 锁 | VM 毁时毁；建失败下次重试，见 `wddm_vm_sync_fence_ensure`、`wddm_vm_destroy` |
| 分页栅栏 | CreatePagingQueue 的出参，本模块不建 | 随分页队列在 VM 毁时一并销毁，见 `wddm_vm_create`、`wddm_vm_destroy` |
| 共享表面屏障栅栏 | panfrost 上下文懒建 | 上下文销毁时毁 |

时间线栅栏建成后句柄终生不换：TDR 饱和也不重建，点值快照因此始终有效，见 `wddm_vm_sync_fence_ensure`。

销毁是尽力清理，返回 NTSTATUS 原值，失败日志的措辞归调用方，见 `pan_wddm_fence.h`。

#### 错误分类

返回值约定：0 成功；-ENODEV 设备丢失；-ETIMEDOUT 超时；-ENOMEM 等待事件创建失败；-1 其它失败。NTSTATUS 折算：0xC00002B6（STATUS_DEVICE_REMOVED）与 0xC01E0200（STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE，设备在错误态）回 -ENODEV，STATUS_TIMEOUT（0x102）回 -ETIMEDOUT，其余回 -1，见 `pan_wddm_fence.c` 的 `fence_nt_ret`。

失败行由各调用点写，缺省就写，不受诊断开关控制：

- 一行写调用名、状态码与传入结构的全部字段。对象数组写前 4 项，并附写日志时从 CPU 映射读到的当前值。行格式见 [Vulkan 同步的排障手册](../../../vulkan/device-memory/sync/troubleshooting.md) 的"失败行"一节。
- 同一调用点、同一状态码只写第一次，之后只计数，次数到 2 的幂时写一行累计次数，见 `pan_wddm_fence.c` 的 `pan_wddm_fence_fail_first`。原因：主机线程或提交线程停止响应时，同一个调用会反复失败，逐次写会占满日志。
- 设备移除另由 `pan_wddm_kmod_note_nt` 写一行并把设备标成已移除。
- 毁对象返回 NTSTATUS 原值，失败行由调用方写；Vulkan 一侧写对象句柄，见 `vk_wddm_sync.c` 的 `vk_wddm_sync_finish`。
- 共享栅栏的三个原语失败时写自己的一行（调用、对象句柄、返回码），见下面"共享栅栏"一节。

#### 读当前值

读当前值直接读 CPU 映射，不进内核。映射页异常时回 0：本文件单独成库并以 /EHa 编译；clang-cl 缺 /EHa 时 __try 作用域整个不生成，栅栏页异常会直接杀进程，见 `pan_wddm_fence.c` 的 `pan_wddm_fence_read`。

#### CPU 等待与超时

`pan_wddm_fence_wait_from_cpu` 等一组点到全部或任一满足，见 `pan_wddm_fence.c`：

1. 快路径：逐个直读当前值，已满足就不进内核；等 0 的点恒满足。
2. 任一对象读到 TDR 饱和值即回 -ENODEV；等 0 的点也一样报。
3. 超时点已过（含 0）时回 -ETIMEDOUT，不进内核；超时 0 的判忙因此是纯读。
4. 不满足时建自动复位事件，WaitFromCpu 挂异步事件，WaitForSingleObject 等到点或超时。绝对 ns 换算成相对毫秒并钳制，见 `abs_ns_to_ms`。
5. 事件到了要复核：等待期间 TDR 饱和会把等待立即"满足"，WAIT_OBJECT_0 不代表真信号；重读全部进过内核等待的对象。
6. 事件句柄随即关闭：内核等待持有事件对象引用，句柄生命周期独立。

#### CPU 信号

`pan_wddm_fence_signal_from_cpu` 把单个对象推到给定值，见 `pan_wddm_fence.c`。

系统按"已排队的信号值"核对 CPU 信号：同一根栅栏上排着更大的 GPU 信号值时，发一个更小的值会被拒，返回 0xC000000D（STATUS_INVALID_PARAMETER），即使这个值大于栅栏已执行的值，规则见 [dxgkrnl 的监视栅栏规则](platform.md)。Vulkan 的时间线允许这种用法：主机发的值只要求大于当前值、小于所有未执行的信号值 `[参考: vulkan-docs/src/chapters/synchronization.adoc:4850-4855]`。一致性测试 `timeline_semaphore.device_host` 就是这样：一次提交排好"等 228、发 274"，主机线程随后发 228。

带 `AllowFenceRewind` 时系统无条件把栅栏置成要发的值，已执行的值也会被倒回（电脑实测：栅栏已执行到 274，带标志发 228 后读到 228，见 [dxgkrnl 的监视栅栏规则](platform.md)）。D3D12 运行时的 `ID3D12Fence::Signal` 每次都带这一位：`D3D12Core.dll` 的 `CFence::Signal` 把结构的 `Flags` 置为 0x4，不读当前值（反汇编：开发板 ARM64X 版 10.0.26100.9457 与 x86 版各一份，[参考: ext-src/ms-d3d12core-board/]）；D3D12 的栅栏允许 CPU 把值改小；Vulkan 的时间线只进不退，本驱动因此只在需要时带。CPU 信号按以下次序处理：

1. 读一次当前值，取对象记账的已排队最大值（下一小节）。当前值小于要发的值、且要发的值不大于已排队最大值时带 `AllowFenceRewind`（0x4）：更大的值已排进去而尚未执行，不带必被拒。其余情况不带：当前值大于等于要发的值（包括 TDR 饱和值）时系统按原规则处理（要发的值小于已执行的值或已排队的值时拒绝，等于已执行的值且没有更大的排队值时接受、栅栏不变）；要发的值大于已排队最大值时是纯前进。
2. 不带标志被拒（0xC000000D）、而重读的当前值仍小于要发的值时，带标志重发一次。共享与导入的对象上别的进程或 D3D 一侧排进去的值本驱动看不到，系统的拒绝说明有更大的值在排队。重读的值已不小于要发的值时不重发，按失败返回。被拒也可能是本进程另一个线程在第 1 条读记账之后排进了更大的值；因此重发之前重读记账，记账里有大于要发的值时，按第 3 条登记"栅栏到这个值"的等待、受理后检查并补发，与第一次就带标志相同。记账里没有更大的值（别的进程或 D3D 一侧排的）时没有可登记的值，不做第 3 条。
3. 带标志之前，先在系统里登记一个"栅栏到已排队最大值"的 CPU 等待（异步事件），受理之后检查：事件已置位而当前值小于已排队最大值，说明该值在这次信号生效之前已经执行过、又被这次信号倒回，它不会再执行一次。此时立即不带标志补发一次已排队最大值（它已执行过，补发不会提前放行任何等待），写一行原因。用户态在受理前读到的值总小于要发的值，看不到这个窗口；系统的等待登记能看到，因此不比较前后两次读数。登记失败时仍然信号，写一行原因；Linux 来宾没有事件，不登记。
4. 不带标志的补发被系统拒绝（0xC000000D）时，说明倒回之后又有更大的值排了进去；排这个值的提交可能正等着被倒回的已排队最大值（例如"等 274、发 300"），不带标志永远补不上，两边互等。此时重读当前值，仍小于已排队最大值就带标志再补发一次（该值已执行过，带标志只把栅栏推回它执行后的值），写一行原因，行内写两次补发的返回码与 `Flags`。补发因别的原因失败时只写第 3 条的原因行，行内有返回码。

`AllowFenceRewind` 的 SDK 说明是允许栅栏回到排在当前值之后的已排队值 `[SDK: shared/d3dukmdt.h:1367]` `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dddicb_signalflags]`，实际行为见上。限制：

- 第 3 条只补发已排队最大值。介于要发的值与已排队最大值之间的值在窗口里执行并被倒回时不补发：栅栏在已排队最大值执行时回到正确的值，在此之前读到的值偏小 `[推断]`。第 2 条的重试路径只在本进程的记账里有更大的值时登记；别的进程排的值看不到，不登记。
- 第 4 条带标志的补发与它之前的重读之间，若那个更大的值恰好执行完，它会被这次补发倒回到已排队最大值，等它的人等不到，后果与第 3 条要防的情形相同；这一步不再登记与补发，窗口只有一次读值与一次系统调用之间那么长。不做第 4 条时，那个更大的值等着已排队最大值的情形一定互等 `[推断]`。
- 回调传输的 `D3DDDICB_SIGNALSYNCHRONIZATIONOBJECTFROMCPU` 没有 `Flags` 字段，这一位只在 KMT 传输下生效 `[SDK: um/d3dumddi.h:3850-3857]`。CPU 信号目前只有 Vulkan 驱动调用，它走 KMT 传输。
- GPU 信号受同一条规则约束，按第 1、2 条带标志，见下面"GPU 等待与信号"一节。

补发时写一行（同一原因只写第一次，之后累计次数到 2 的幂时写一行计数）：

```
pan_wddm_fence: host signal <值> on fence 0x<句柄> rewound an executed value: current before=<受理前> after=<受理后>, the queued value <已排队最大值> executed before the signal took effect; signaled <已排队最大值> again (nt=0x<返回码> Flags=0x0); count follows
```

不带标志的补发被拒时（第 4 条）另写一行（第一次与累计次数到 2 的幂时写）：

```
pan_wddm_fence: repair signal <已排队最大值> on fence 0x<句柄> was refused without AllowFenceRewind (nt=0xC000000D): a larger value was queued after it and may wait for <已排队最大值>; current=<重读的值>, signaled it again with AllowFenceRewind (nt=0x<返回码> Flags=0x4) (<次数> times)
```

重读的值已不小于已排队最大值时，"signaled it again …"一段换成 `not signaled again (the fence has reached it)`，括号里的返回码为 0。

#### 已排队的信号值记在对象上

系统核对信号用的当前值含已排队未执行的信号值，用户态读不到。本驱动经 CPU 与 GPU 两个信号入口排进去的最大值记在 `struct pan_wddm_fence` 的 `queued_max` 指向的 64 位字里（`pan_wddm_fence.c` 的 `fence_queued_record`、`fence_queued_max`）：

- `pan_wddm_fence_create`、`pan_wddm_fence_create_shared`、`pan_wddm_fence_open_shared` 分配，`pan_wddm_fence_destroy` 释放；分配失败时建与打开回 -ENOMEM。
- 按值拷贝的副本共用这一份：gallium 的上下文栅栏是提交栅栏持有者的副本，缓存查询读持有者、信号走副本，两边看到同一个值；句柄移交（Vulkan 的 `vk_wddm_sync_move`）时记账随句柄走。不同对象互不影响，与 CPU 映射地址是否相同无关。
- 在进内核之前记，用原子比较交换只增不减，不取锁。调用失败时值没有排队、账面偏大：CPU 信号因此多带一次标志（与读到的值小于要发的值的前进信号相同），缓存查询照旧等待。
- 副本的使用期限与句柄相同，`destroy` 之后不再使用任何副本。按句柄与映射临时拼出的快照（内核模块内部的分页栅栏、视频栅栏的读值快照）`queued_max` 为 NULL，不记账；对它们的信号只靠第 2 条。
- 打开得到的是本进程的新句柄，记账从 0 起，别处排进去的值看不到，靠第 2 条。

`pan_wddm_fence_submitted_max` 读这个值，供 gallium 的缓存有界等待判一个完成点是否已提交（`pan_bo_wddm.c`）。

#### GPU 等待与信号

GPU 等待一次带全部非 0 值对象，等 0 的点跳过，见 `pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_gpu`。GPU 信号单对象，顺序纪律是先提交、后信号，见 `pan_wddm_fence.h`。

排在哪个对象上按条件分两种，由 `fence_hwq_rec` 判断：

| 条件 | 等待 | 信号 | 排序范围 |
|---|---|---|---|
| 组有硬件队列记录，且传输有队列等待/信号入口 | `D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` | `D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE`（一个广播队列） | VidSch 扣住该队列的后续提交直到满足 [推断]（见[依据与未确认项](../hwq-native/design.md#依据与未确认项)） |
| 其余（未打开、组已拆、传输没有入口） | `D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU` | `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2`（上下文经广播数组携带） | VidSch 扣住该上下文的后续提交直到满足 |

两条信号路都带 `D3DDDICB_SIGNALFLAGS`，按 CPU 信号的第 1、2 条置 `AllowFenceRewind`（`fence_rewind_needed`、`fence_rewind_retry`）：

| 当前值与要发的值、已排队的最大值 | `Flags.AllowFenceRewind` | 结果 |
|---|---|---|
| 当前值小于要发的值，且要发的值不大于已排队的最大值 | 1 | 系统接受：要发的值不大于排队值时，系统认定的当前值已被排队值抬高，不带标志会被拒；栅栏到要发的值，排队的信号随后正常执行 |
| 当前值小于要发的值，但要发的值大于已排队的最大值 | 0 | 排队里没有更大的值，纯前进，系统仍然接受；被拒（别处排着看不到的更大值）时带标志重发一次 |
| 当前值大于等于要发的值（包括 TDR 与超时恢复的饱和值） | 0 | 与不带标志时相同：已执行的值与饱和值不会被倒回；要发的值小于已执行的值或已排队的值时系统拒绝，等于已执行的值且没有更大的排队值时接受、栅栏不变 |

GPU 信号不能每次都带标志：带标志的 GPU 信号在执行时同样把栅栏置成要发的值，不带时系统保留较大的值（电脑实测：上下文 A 先排"等闸门、发 10"，上下文 B 的"发 11"先执行完，再打开闸门；A 的 10 不带标志时最终读到 11，带标志时读到 10）。Vulkan 要求信号值在执行时大于当前值，合法的提交不会让带标志的 GPU 信号倒回。GPU 信号的倒回发生在执行时，调用返回时还没有发生，不做 CPU 信号的第 3 条。

未打开时等待路径同不带硬件队列的路径，逐字节相同；信号从一版 `D3DKMTSignalSynchronizationObjectFromGpu` 换成二版 `D3DKMTSignalSynchronizationObjectFromGpu2`（一版结构没有 `Flags` 字段 `[SDK: shared/d3dkmthk.h:5067-5082、5084-5109]`），上下文句柄改经 `BroadcastContextCount=1` 与 `BroadcastContextArray[0]` 携带，由传输按参数填。打开时的进入条件与结构字段见[硬件队列的设计](../hwq-native/design.md#UMC-KMOD-HWQ-SYNC%20GPU%20侧等待与信号)与[接口与日志](../hwq-native/reference.md#UMC-KMOD-HWQ-REF-SYNC%20等待与信号)；队列信号包的 `Flags` 同样按上表置位。失败行沿用"失败行"一节的格式，上下文路的调用名是 `D3DKMTSignalSynchronizationObjectFromGpu2`，写调用名、状态码、结构的全部字段（含 `Flags` 与广播个数），同一调用点同一状态码只写第一次，之后计数。

#### 上下文时间线屏障

屏障 = 排一个软件信号包把栅栏推到指定值，再 CPU 等同一点。VidSch 按顺序处理：此前排进的等待满足之前信号包不执行，等到点就是那些等待都已满足。用途是 CPU 读写共享表面之前——运行时或 OS 为共享表面插的 GPU 等待落在提交顺序里，CPU 拷贝不排队就绕过它们。打开硬件调度时信号包排在组的硬件队列上，队列内的顺序同样让先排进的等待先满足；CPU 等待不变。屏障栅栏须专用于屏障、值由调用方单调递增，见 `pan_wddm_fence.h` 与 `pan_wddm_fence.c` 的 `pan_wddm_fence_context_barrier`。

### 并发与加锁

- 原语本身不加锁；VM 时间线栅栏的懒建须持 VM 锁。
- CPU 等待的事件句柄在等待线程内创建与关闭。

## UMC-KMOD-SYNC-TL VM 时间线

### 触发条件

VM 有活动跟踪、上层取时间线快照时。

### 流程

上游 panthor 后端每个 VM 一个内核 syncobj 时间线；Windows 后端换成懒建的监视栅栏加用户态记账，接口形状不变，见 `wddm_vm_sync_fence_ensure`。前提：一个 VM 一个提交上下文；有几个提交上下文时读数按各组的完成顺序前进，点值只说明某一组到了，不说明前序全部完成。

- 点值全在用户态记账：lock 回当前点，unlock 记回新点；内核调用只有栅栏建毁与提交层的 GPU 等、信号，见 `panthor_kmod_vm_sync_lock`、`panthor_kmod_vm_sync_unlock`。
- 上游"新点已挂栅栏"的断言不搬：GPU 信号由提交层在 unlock 前发，用户态无从查。

本后端不在 BO 上记 VM 时间线的读写点，不实现上游的 `panthor_kmod_bo_attach_sync_point`、`panthor_kmod_bo_get_sync_point`。同一 VM 上有几个提交上下文时，各组的执行顺序与提交顺序不一定相同，先执行完的组把读数推过别的组的较小的点，"到点 N"不代表"点 N 之前的提交全部完成"；按它判 BO 空闲会在 GPU 还在用时放行。BO 的空闲由 gallium 按每个上下文的提交栅栏记账（`gallium/drivers/panfrost/pan_bo_sync.h`）。op 表的 `bo_wait` 一律回 false（"没等到"），第一次写一行原因（BO、分配句柄、超时与访问类型），之后只计数，见 `wddm_bo_wait`；gallium 与 PanVK 在 Windows 上都不调它。

### 并发与加锁

- 快照拿 VM 锁，不得在 `panthor_kmod_vm_sync_lock` 到 `panthor_kmod_vm_sync_unlock` 之间调用，见 `pan_wddm_kmod_vm_sync_snapshot`。

## UMC-KMOD-SYNC-PAGE 分页栅栏

### 触发条件

VM 建立、映射或驻留回分页点，提交路径查询待同步的分页点时。

### 流程

WDDM 的 VA 空间每进程一张，`pan_kmod_vm` 退化为分页队列加栅栏簿记：VM 建立时 CreatePagingQueue，出参给分页队列句柄、分页栅栏句柄与 CPU 只读映射，见 `wddm_vm_create`。

分页完成怎样等：

1. vm_bind 的每次 Map 与首次 MakeResident 回 PagingFenceValue，取本批最大值单调记入 VM 的 `paging_pending`（cmpxchg 取 max，无锁；bind 可多线程进），见 `wddm_vm_record_paging_fence`、`wddm_vm_bind`。
2. 不在映射时 CPU 等。WDK 口径：分页栅栏是"提交使用这些资源的命令之前"要同步的点 `[SDK: shared/d3dukmdt.h:1484-1486]`。
3. 提交路径提交前用 `pan_wddm_kmod_vm_paging_point` 查询：回栅栏三件套与待同步点，调用方并进 GPU 侧等待；无点或当前值已过点回 false，不重复等，见 `pan_wddm_kmod_vm_paging_point`。gallium 把它与 VM 时间线点合成二元等待集；PanVK 的 GPU 队列单对象 GPU 等，见 `panvk_vX_gpu_queue.c`。
4. PanVK 的 bind 队列在 CPU 发信号前 CPU 等分页点：GPU 队列可先于本次绑定提交并在 GPU 侧等信号，不先等分页会在分页包执行前访问稀疏映射，见 `panvk_vX_bind_queue.c`。

失败怎么回：

- Map 或 MakeResident 回 STATUS_PENDING 也算成功，分页完成交给分页栅栏，见 `wddm_nt_ok`。
- 批次失败不记账：已成功的映射留着不回滚，但没有提交会用到它们，见 `wddm_vm_bind`。
- 查询时读到 TDR 饱和值按已过点处理，回 false；提交自身以 -ENODEV 失败，见 `pan_wddm_kmod_vm_paging_point`。
- 收回让出 BO 产生的换入分页点同样并进 `paging_pending`，提交前在 GPU 上等，见 `pan_wddm_kmod_bo_reclaim`。

### 并发与加锁

- 待同步的分页点不加锁，比较交换取最大值；映射可从多线程进，见 `wddm_vm_record_paging_fence`。

## UMC-KMOD-SYNC-SHARE 共享栅栏

### 触发条件

进程之间、或与 D3D11、D3D12 一侧交换同步对象时。

### 流程

进程之间、以及与 D3D11、D3D12 一侧交换同步对象时用 NT 句柄。共享栅栏的原语与既有的 `pan_wddm_fence_create` 分开，建法多两位：`create` 保持 `NoGPUAccess=1`、不共享（`Flags` 0x80），可共享的建法再加 `Shared=1` 与 `NtSecuritySharing=1`（`Flags` 0x83），见 `pan_wddm_fence.h`、`pan_wddm_fence.c` `[SDK: shared/d3dukmdt.h:1762-1763]`。`NtSecuritySharing` 只在 `Shared` 置位时有效，单独置位时图形内核回 0xC000000D，见 [dxgkrnl 的监视栅栏规则](platform.md)。

| 原语 | 做什么 | 依据 |
|---|---|---|
| `pan_wddm_fence_create_shared` | 建可导出的监视栅栏，初值给定 | `[SDK: shared/d3dukmdt.h:1790-1793]`、`pan_wddm_fence.c` 的 `pan_wddm_fence_create_shared` |
| `pan_wddm_fence_open_shared` | 按 NT 句柄在本设备上打开，拿回句柄与 CPU 只读映射 | `[SDK: shared/d3dkmthk.h:1695-1715]`、`pan_wddm_fence.c` 的 `pan_wddm_fence_open_shared` |
| `pan_wddm_fence_open_shared_by_name` | 按名字取本进程的 NT 句柄再打开，临时句柄在返回前关闭 | `[SDK: shared/d3dkmthk.h:6034]`、`pan_wddm_fence.c` 的 `pan_wddm_fence_open_shared_by_name` |
| `pan_wddm_fence_export_nt_handle` | 导出 NT 句柄，`D3DKMTShareObjects` 一个对象、读写全权；对象属性是只填 `Length` 的匿名结构（无对象名与安全描述符），不传 NULL——传 NULL 时系统回 0xC000000D | `[SDK: shared/d3dkmthk.h:5890-5896]`、`pan_wddm_fence.c` 的 `pan_wddm_fence_export_nt_handle` |
| `pan_wddm_fence_export_nt_handle_ex` | 同上，另带安全属性、访问位与名字。旧入口保留，现有用例逐字核对它的填法 | `pan_wddm_fence.c` 的 `pan_wddm_fence_export_nt_handle_ex` |
| `pan_wddm_fence_wait_legacy_from_gpu` | 按旧式栅栏的标量值排 GPU 等待；值为 0 时不调内核 | `[SDK: shared/d3dkmthk.h:5056-5064]` |
| `pan_wddm_fence_signal_legacy_from_gpu` | 按旧式栅栏的标量值排 GPU 信号，二版结构、`Flags` 为 0 | `[SDK: shared/d3dkmthk.h:5098-5108]` |

要点：

1. 打开一侧用二版结构：一版不回 CPU 映射，读当前值就要多一次内核往返。`Flags.NoGPUAccess` 要与建侧一致——本项目的等与信号一律经上下文的包式调用，不要栅栏页的 GPU 地址 `[SDK: shared/d3dukmdt.h:1790-1793]`。因此先按 `=1` 打开；图形内核回 `STATUS_INVALID_PARAMETER`（0xC000000D）时说明建侧带了 GPU 地址，再按 `=0` 打开一次。开发板实测：D3D12 运行时建的共享栅栏不映射 GPU 地址（硬件调度关闭），按 `=1` 一次打开、按 `=0` 回 0xC000000D；第二次是给按 `=0` 建的栅栏留的退路，两次都失败才写一行原因，两个返回码都写出。第二次成功时把交回的 GPU 地址记进 `gpu_va`；销毁与第一种打开方式相同，都是 `pan_wddm_fence_destroy`。
2. 导出的句柄归调用方，用完自己 `CloseHandle`。栅栏建时没带 `Shared` 与 `NtSecuritySharing` 时系统拒绝共享，函数写一行原因（句柄、对象属性、访问权与返回码）回 -1。
3. 共享栅栏的原语失败一律写原因：哪一次调用、对象句柄、传入的标志与返回码。老原语只对 -1 写，这里不照搬——信号量一侧的拒绝要能直接看出是哪个句柄。
4. 只采用 KMT 传输。`D3DKMTShareObjects` 与 `D3DKMTOpenSyncObjectFromNtHandle2` 没有进传输表，回调传输（D3D 用户态驱动）下三项直接拒绝，写一行原因后只计数，见 `pan_wddm_fence.c`。
5. 二值语义落在计数值上的做法见 [OpenCL 外部内存与信号量的设计](../../../compute/opencl-features/external/design.md)：信号把栅栏推到"下一次发信号的点" `next` 再自增；本进程建的信号量等最近一次信号的点 `next - 1`；按句柄导入的等应用给的点；导入时 `next` 取"当前值 + 1"。等待排在上下文上，等一个未排入信号的点会扣住同一上下文后面的全部提交，因此本进程建的信号量不能等 `next`。取点的纯函数在 gallium 一侧的 `pan_fence_sem.h`，本模块的原语只按给定的点等与发：应用给了取值时原语照用，栅栏由两侧驱动（导入的、建来导出的）的等待与信号因此都直接落在栅栏上。

消费方是 gallium panfrost 的四个回调：`semaphore_create`、`create_fence_win32`、`fence_get_win32_handle` 与 `fence_server_signal`，并把 `fence_signal` 能力置真，见 `pan_fence.c` 与 `pan_screen.c`。GPU 等仍用同一个原语：`fence_server_sync` 把等待排进本上下文，普通提交快照与导入的共享栅栏经由同一条路，见 `pan_context.c`。

建、导出与打开的参数规则在电脑上用同一个图形内核实测过，见 [dxgkrnl 的监视栅栏规则](platform.md)：

- `NoGPUAccess=1` 的栅栏带 `Shared` 与 `NtSecuritySharing` 建得出来，能导出，能在同一设备上按 NT 句柄打开。
- 打开一侧的 `NoGPUAccess` 要与建侧一致。本驱动自己建的栅栏两侧都是 `NoGPUAccess=1`。两种建法都能打开：按 `=1` 被拒时按 `=0` 再开一次；两次都被拒时写一行原因，两个返回码与各自用的 `Flags` 都写出；第一次被拒不是失败，不写行。D3D11 一侧 `ID3D11Device5::CreateFence` 建的栅栏带哪些标志、按哪种标志打开成功，开发板上没有读数——第一次被拒不写行，开发板上分辨不出它的建法；导入本身在开发板上通过，OpenCL 按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 导入 D3D11 栅栏。
- 本驱动导出的栅栏能不能被 D3D11 的 `ID3D11Device5::OpenSharedFence` 打开、打开之后能不能用 `ID3D11DeviceContext4::Signal` 与 `ID3D11DeviceContext4::Wait` 发点与等点，由 `clinterop` 的 `extsemaexp` 在开发板上判定：OpenCL 建可导出信号量、`clGetSemaphoreHandleForTypeKHR` 取 NT 句柄、D3D11 按 `IID_ID3D11Fence` 打开它，之后两个方向互发互等。微软文档只写这个入口收 `ID3D11Fence::CreateSharedHandle` 与 `ID3D12Device::CreateSharedHandle` 交出的句柄，导出走的 `D3DKMTShareObjects` 交出的句柄能不能打开没有参考 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_4/nf-d3d11_4-id3d11device5-opensharedfence]`。

### 旧式栅栏的 GPU 等待与信号

键控互斥的同步对象是旧式栅栏（`D3DDDI_FENCE`）：接受 GPU 等待与信号，不接受 CPU 等待，也没有 CPU 映射。两个原语单独实现，不复用监视栅栏的等待与信号：

- 等待填 `D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU`：`ObjectCount` 为 1，union 填标量 `FenceValue`，不填 `MonitoredFenceValueArray`。`FenceValue` 为 0 时不调内核，与现有原语等 0 跳过相同 [SDK: shared/d3dkmthk.h:5056-5064]。
- 信号填 `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2`：`BroadcastContextCount` 为 1，union 填标量 `FenceValue`，`Flags` 为 0。旧式栅栏没有 CPU 映射，不进监视栅栏的排队值记账，`AllowFenceRewind` 也不适用 [SDK: shared/d3dkmthk.h:5098-5108]。
- 硬件调度已打开时不调内核，写一行原因，回 -1：硬件队列仅收监视栅栏 [SDK: shared/d3dkmthk.h:5244、5262]。
- 内核返回非 0 时，经 `pan_wddm_fence_fail_first` 写一行（调用名、`nt`、`hContext`、对象句柄与 `FenceValue`），返回值按 `fence_nt_ret` 分类。
- `pan_wddm_fence_hw_sch_enabled` 是只读查询，交回本设备是否已打开硬件调度；提交路径用它决定要不要拒绝。

### 并发与加锁

- 共享栅栏与旧式栅栏的原语在调用方线程进行；导出与打开的句柄归调用方。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 时间线用监视栅栏加用户态记账 | WDDM 没有内核 syncobj 对应物；三件套按值传递，pipe_fence 可直接存 | 内核 syncobj 时间线 | `wddm_vm_sync_fence_ensure` |
| 建 BO 不等分页，提交前 GPU 等 | CPU 等会在 GPU 忙或挂死时拖到批结束或 TDR；分页栅栏单调，取最大值一次即可 | 映射时 CPU 等分页完成 | `wddm_vm_record_paging_fence` |
| 超时点已过直接回 -ETIMEDOUT 不进内核 | `bo_wait(…, 0)` 的缓存查找变纯读 | 一律进内核等 | `pan_wddm_fence_wait_from_cpu` |
| fence_read 单独成库加 /EHa | clang-cl 缺 /EHa 时 SEH 作用域不生成，页异常杀进程 | 与其余文件同库编译 | `pan_wddm_fence_read` |
| 屏障栅栏专用、值单调递增 | 复用时间线栅栏会把无关等待并进屏障的语义 | 复用 VM 时间线栅栏 | `pan_wddm_fence_context_barrier` |
| 等待事件到了复核饱和值 | TDR 饱和会把等待立即满足，事件不代表真信号 | 信任 WAIT_OBJECT_0 | `pan_wddm_fence_wait_from_cpu` |
| CPU 信号只在当前值小于要发的值、且要发的值不大于对象记账的已排队最大值时带 `AllowFenceRewind`；被拒时重读后重试一次，重试前记账变大时同样登记；带标志时登记已排队最大值的等待，执行过又被倒回时补发；补发被拒时带标志再补发 | 带标志时系统无条件置值，已执行的值也被倒回（电脑实测）；Vulkan 的时间线只进不退，标志只在不带必被拒时用；读当前值看不到受理前的窗口，系统的等待登记能看到；补发的值已执行过，不会提前放行；补发被拒说明更大的值排在后面，它可能正等着被倒回的值 | 照 D3D12 运行时一律带（`CFence::Signal` 的 `Flags` 恒为 0x4；时间线可被倒回、饱和值会被盖掉）；只看当前值就带（窗口里执行的已排队值被倒回后永不再来，等它的上下文停住）；比较受理前后两次读数判倒回（受理前读到的值总小于要发的值，判不出） | `pan_wddm_fence_signal_from_cpu`、`fence_rewind_watch_begin`、`fence_rewind_watch_end` |
| GPU 信号用带 `Flags` 的二版调用，规则同 CPU 信号的第 1、2 条 | 系统按已排队的信号值核对 GPU 信号，多个 GPU 队列共用一条时间线时会发比排队值小的点；一版结构没有 `Flags`，只能被拒；带标志的 GPU 信号在执行时也会倒回已执行的值（电脑实测），排队里没有更大的值时不带 | 继续用一版 `D3DKMTSignalSynchronizationObjectFromGpu`（被拒后时间线停止前进，等这个点的上下文一直等下去）；只看当前值就带标志（几个上下文按提交顺序排、按另一顺序执行时，较晚执行的小值把栅栏倒回） | `pan_wddm_fence_signal_from_gpu`、`fence_rewind_needed`、`fence_rewind_retry` |
| 已排队的信号值记在对象上（`struct pan_wddm_fence` 的 `queued_max` 指向一个 64 位字，副本共用） | 记账随句柄走，对象之间互不影响；副本共用才能让信号走的副本与查询读的持有者看到同一个值；原子更新不取锁 | 进程级定长表按 CPU 映射地址查（表满循环覆盖丢记账，同一映射的对象串在一起，查表要取全局锁）；值直接放在结构里（快照按值传递，副本各记各的） | `pan_wddm_fence.c` 的 `fence_queued_record` |
| 失败行写全部字段，同一调用点、同一状态码只写第一次 | 开发板测试串行进行，一轮日志写不出调用与字段就要多上板一轮；阻塞时同一调用反复失败，逐次写会占满日志 | 只写状态码的通用失败行 | `pan_wddm_fence_fail_first` |
| 共享栅栏另开一组原语，不给 `pan_wddm_fence_create` 加参数 | `create` 的填法被 Vulkan 驱动与单测逐字核对，加参数就动它 | 给 `create` 加一个"可共享"布尔 | `pan_wddm_fence.h`、`vk_wddm_sync.c` 的 `vk_wddm_sync_init` |
| 导出与打开直调 `D3DKMTShareObjects` / `D3DKMTOpenSyncObjectFromNtHandle2`，不进传输表 | 只有 KMT 传输需要共享栅栏，D3D 用户态驱动没有运行时的对应回调 | 扩传输表 | `pan_wddm_fence.c` 的 `pan_wddm_fence_create_shared` |
| 打开共享栅栏先按 `NoGPUAccess=1`，被拒再按 `=0` | 本驱动自己建的栅栏两侧都是 `=1`；别的组件可能按带 GPU 地址的方式建，标志不符时图形内核返回 `STATUS_INVALID_PARAMETER` | 固定按一种标志打开 | `pan_wddm_fence_open_shared` |
| 按名字打开时临时取得的 NT 句柄在返回前关闭 | 名字只是取 NT 句柄的手段，对象本身归打开得到的同步对象句柄 | 把 NT 句柄留在对象上（多一个要管的句柄） | `pan_wddm_fence_open_shared_by_name` |
| 旧式栅栏的等待与信号另开两个原语 | 监视栅栏的原语填值数组，对旧式栅栏会把指针当作值；旧式栅栏没有 CPU 映射，也不参与排队值记账 | 给现有原语加一个"旧式"分支 | `pan_wddm_fence_wait_legacy_from_gpu` |

## UMC-KMOD-SYNC-VIDEO 视频栅栏

### 触发条件

一帧解码有三个同步方向：提交解码之前等 3D 上下文的工作（3D → 视频）；提交之后
让 3D 上下文等解码完成（视频 → 3D）；CPU 访问解码输出资源之前等写它的作业
（视频 → CPU）。

### 流程

视频监视栅栏由 `pan_wddm_kmod_video_fence_create` 建（初值 0，经 `pan_wddm_fence_create`）。

每次提交时 `pan_wddm_kmod_video_submit` 在提交之后经 `pan_wddm_fence_signal_from_gpu` 在视频上下文（`hcontext` = 视频上下文句柄）上 GPU 信号栅栏到 `current + 1`，返回本次的值。信号值单调递增，`pan_wddm_kmod_video_signal_value_next` 只做 `+1`。

CPU 等：`pan_wddm_kmod_video_wait_fence` 经 `pan_wddm_fence_wait_from_cpu` 等视频栅栏到给定的点。超时、设备移除的返回码与栅栏原语一致（`-ETIMEDOUT`、`-ENODEV`）。

三个方向的等待都用同一组原语，不另建同步件：

- 3D → 视频：提交解码之前的调用方先 flush 3D 上下文的 pipe 上下文，经
  `panfrost_wddm_context_sync` 的 `QUERY` 取 VM 栅栏的最后提交点与已完成值；
  提交点在前方时在视频上下文上 `pan_wddm_fence_wait_from_gpu` 等 VM 栅栏到提交点；
  GPU 等待失败时调用方退回 `pan_wddm_kmod_video_wait_fence` 在 CPU 上等同一点。
- 视频 → 3D：提交成功之后在 3D 上下文的组句柄上 `pan_wddm_fence_wait_from_gpu`
  等视频栅栏到本帧的值。此后排进 3D 上下文的提交都排在这次等待之后；排不上时调用方
  在 CPU 上等视频栅栏到本帧的值。
- 视频 → CPU：`pan_wddm_kmod_video_wait_fence` 等视频栅栏到资源记的最后写值。上限由
  调用方给：视频解码一侧的 CPU 等待（选作业槽、拆解码器、解映射、D3D9 的 Lock 之前、
  P010 转换之后、D3D11 视频资源的 CPU 访问之前）经用户态的同一个入口
  （`VideoCoreCpuWait`）用 `OS_TIMEOUT_INFINITE`，等到作业完成或设备丢失，不设上限。

设备出错判定有两路：视频栅栏读到 `UINT64_MAX`（TDR 饱和值，`pan_wddm_fence_wait_from_cpu` 的快路径已报 `-ENODEV`）；或提交调用返回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（`0xC01E0200`）、`STATUS_DEVICE_REMOVED`（`0xC00002B6`）。`pan_wddm_kmod_video_submit` 的返回值只分成功与失败，第二路经 `out_nt` 出参把 NT 码原样交出，调用方据此上报设备丢失一次；此后有返回值的视频入口回 `DXGI_ERROR_DEVICE_REMOVED`。

### 并发与加锁

- 视频栅栏的 GPU 信号在提交线程上排进视频上下文的命令流，与提交同一线程、同一上下文上完成；不同线程之间不需要锁（一个 D3D 设备一个视频上下文，同一上下文不并发提交）。
- CPU 等是只读操作，多线程可并行调。
