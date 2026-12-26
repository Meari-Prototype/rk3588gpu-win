# 硬件队列的设计

- 文档号：`UMC-KMOD-HWQ`。

本文件写系统打开硬件调度时，kmod 后端的上下文如何带硬件队列标志、硬件队列如何随上下文建毁、提交与 GPU 侧等待如何经硬件队列、D3D 用户态驱动如何呈现，以及这些做法的理由与依据。

- 术语：打开 = 系统为这个适配器打开了硬件调度；未打开 = 系统没有为这个适配器打开硬件调度，或查询失败。硬件队列 = dxgkrnl 的硬件队列对象，每个组里的每条 CS 队列一个。进度栅栏 = 硬件队列的监视栅栏，队列上的提交完成时由内核推进。
- 两条路径：直接调用 `D3DKMT*` 的路径（Vulkan、OpenCL）与经 D3D 运行时回调的路径（D3D 用户态驱动）。两条路径取得"是否打开"的方式不同，其余设计相同。

## UMC-KMOD-HWQ-CAPS 能力发现

### 触发条件

当 kmod 设备建立完成，或 D3D 用户态驱动第一次创建上下文时，进入这一节。

### 直接调用 D3DKMT 的路径

打开适配器得到的句柄可以查询 `D3DKMT_QUERYADAPTERINFO`：`Type = KMTQAITYPE_WDDM_2_7_CAPS`，缓冲区是 `D3DKMT_WDDM_2_7_CAPS`，读 `HwSchEnabled` [SDK: shared/d3dkmthk.h:2444、2470-2476；shared/d3dkmdt.h:2128-2142]。KMT 传输在 `pan_wddm_kmod_dev_create_with_xport` 里查询一次，结果存在 `pan_wddm_kmod_dev` 上，供本设备的全部上下文使用。

| 查询结果 | 设备的结论 | 做法 |
|---|---|---|
| `HwSchEnabled = 1` | 打开 | 建上下文带 `HwQueueSupported` |
| `HwSchEnabled = 0` | 未打开 | 建上下文不带该位 |
| 查询失败 | 未打开 | 按未打开处理，写一行日志（返回码与适配器句柄），此后不再查询 |

这条路径的设备状态只有"打开"与"未打开"两态，建设备时写定。回调传输的设备状态在探测完成前是"未确定"，共享的建组代码把"未确定"与"未打开"一样处理。传输表没有建队列入口时同样按"未打开"处理，见下文"组的硬件队列记录"。

`HwSchEnabled` 是系统按适配器给出的结论。GPU 内核驱动没有打开硬件调度时，节点不声明上下文调度，系统为这个适配器报告 `HwSchEnabled = 0`。因此该值也说明"系统会不会接受带 `HwQueueSupported` 的上下文"，见本文"探测的代价与等价性"。

### D3D 运行时回调的路径

这条路径无法查询同一个值。

- `D3D10DDIARG_OPENADAPTER` 没有适配器 LUID：输入侧只有运行时适配器句柄、接口版本与回调表，出参是 `hAdapter` 与 `pAdapterFuncs`（或 `pAdapterFuncs_2`）[SDK: um/d3d10umddi.h:7637-7651]。
- 适配器查询回调的参数 `D3DDDICB_QUERYADAPTERINFO` 仅有私有数据指针与长度，没有查询类型字段 [SDK: um/d3dumddi.h:3399-3403]。因此无法发出 `KMTQAITYPE_WDDM_2_7_CAPS`。
- GPU 内核驱动有 `HwSchOsAllows` 与 `HwSchActive`，但没有向用户态返回这两个值的 Escape 或查询入口。

因此这条路径改用建上下文的结果判断：

1. 本设备的状态是"未确定"时，先按 `Flags.Value = 0` 创建上下文。结构逐字段同不带硬件队列的路径。
2. 返回 `0xC0000001` 时，把 `Flags.Value` 置 `0x10`（`HwQueueSupported`，`D3DDDI_CREATECONTEXTFLAGS` 的 bit4 [SDK: shared/d3dukmdt.h:686]）再创建一次。运行时拒绝时回什么 HRESULT 未上板验证；[推断] 回 `E_FAIL`，经 `rt_hr_to_nt` 落进缺省分支折成 `0xC0000001`。折成其它码时（`E_ACCESSDENIED` → `0xC0000022`、`E_INVALIDARG` → `0xC000000D`）不重试，按第一次的错误码返回。
3. 第二次成功：把本设备记为"打开"，此后创建上下文直接带 `0x10`。
4. 第一次成功：把本设备记为"未打开"，此后创建上下文仍按 `Flags.Value = 0`。
5. 第二次也失败：返回第一次的错误码；设备状态保持"未确定"，下一次创建上下文再判断。

失败日志写对象（设备、上下文创建请求）、结构的 `Flags.Value`、`NodeOrdinal`、`EngineAffinity`、私有数据长度与两个返回码。同一原因仅写第一次，此后仅计数。已有的 `EngineAffinity` 重试（返回 `0xC000000D` 且当前为 1 时换 0 再试一次）保持不变；探测在它之后进行。

运行时的硬件队列回调（建队列、拆队列、经队列提交、队列上的等与信号）缺任一项时，建设备时就把设备定为未打开，不进入探测：建上下文不带 `HwQueueSupported`、不建队列，调用同未打开路径。日志写出五项各自的 1/0 与设备地址。实现只按指针是否为 NULL 判断，不看运行时接口版本；[推断] 运行时接口版本低于 WDDM 2.2.1 时这些槽位不存在，指针为 NULL，按缺项处理。

### 探测的代价与等价性

未打开时的字段值与私有数据同不带硬件队列的路径逐字节相同：第一次调用的结构、字段与私有数据完全相同，且第一次成功就结束，不产生第二次调用。D3D 路径的 `D3DDDICB_CREATECONTEXTVIRTUAL` 先清零再填字段，结构里的填充字节为 0；运行时只读这些字段，不读填充字节。

打开时多一次失败的调用：第一次返回 `0xC0000001`，第二次才带 `0x10`。这次失败不创建任何对象，代价是每设备一次额外的内核往返，不在提交路径上。并发首次创建按下面的原子状态只由一个线程探测，正常路径仍是每设备一次。

探测之所以能判断，依据是 `D3DKMTCreateContextVirtual` 在调用驱动之前的五条判定，其中与本探测有关的三条如下；另外两条（这次建上下文必须是虚拟上下文、`Flags` 的保留位为 0）由这条入口与 `Flags.Value` 只取 0 或 `0x10` 自动满足：

| 条件 | 结果 |
|---|---|
| `Flags` 没有 `0x10`，而节点声明了上下文调度 | 返回 `0xC0000001` |
| `Flags` 有 `0x10`，而节点没有声明上下文调度 | 返回 `0xC0000001` |
| `Flags` 有 `0x10`，而系统的 WDDM 版本低于 2.5 | 返回 `0xC0000001` |

因此 `Flags.Value = 0` 返回 `0xC0000001` 时，节点一定声明了上下文调度；带 `0x10` 成功时结论相同。依据见[硬件上下文与硬件队列的设计](../../../kmd/hw-scheduling/hw-queues/design.md#用户态建上下文的系统条件)的"用户态建上下文的系统条件"表。

限制：`0xC0000001` 是通用失败码。第一次返回它也可能来自其它原因（例如设备句柄无效）。此时第二次同样失败，返回第一次的错误码，设备状态仍是"未确定"；错误处理同未打开路径，仅多一次失败的调用。

### 并发与加锁

- 直接调用 D3DKMT 的路径在设备建立时写一次结论，设备建立完成之后仅读。
- D3D 路径用原子变量保存状态：`未确定 → 探测中 → 打开` 或 `未确定 → 探测中 → 未打开`。建组路径发现状态不是结论（"未确定"或另一个线程正在"探测中"）时先取设备专有的 `hw_sch_lock`，再确认一次状态：仍是"未确定"的线程把它改成"探测中"并发起探测，其余线程在 `PASSIVE` 等这把锁（探测结束即释放），拿到结论后按结论建上下文。因此正常路径每设备只有一次探测。两次都失败时状态回到 `未确定`，之后的一次创建再探测。探测不持 `hwq_lock`、不在提交路径上：栅栏与提交路径只读原子状态。

## UMC-KMOD-HWQ-CTX 建上下文与硬件队列

### 触发条件

当上层创建一个组（`pan_wddm_kmod_group_create`），或拆除一个组（`pan_wddm_kmod_group_destroy`）时，进入这一节。

### 直接调用 D3DKMT 的路径

创建：

1. 填 `RKG_CTX_PRIV`。字段与未打开时相同：`Magic`、`Version`、组优先级、三类核掩码与上限、`QueueCount`、每个队列的优先级与环大小。
2. 填 `D3DKMT_CREATECONTEXTVIRTUAL`。未打开时 `Flags.Value = 0`；打开时 `Flags.Value = 0x10`。其余字段同不带硬件队列的路径（`NodeOrdinal = 0`、`EngineAffinity`、私有数据指针与长度、`ClientHint`）[SDK: shared/d3dkmthk.h:5174-5184]。
3. 调 `D3DKMTCreateContextVirtual`。返回 `0xC000000D` 且 `EngineAffinity` 为 1 时换 0 重试一次。
4. 打开时紧接着按组建参数的队列数 N 逐条建硬件队列：`D3DKMT_CREATEHWQUEUE`，`hHwContext` = 刚得到的 `hContext`，`Flags.Value = 0`，私有数据是 `RKG_HWQ_PRIV` [SDK: shared/d3dkmthk.h:5460-5472；shared/d3dukmdt.h:717-734]。第 i 条（i = 0..N-1）的 `Priority` 与 `RingSize` 取 `params->queues[i]`，不取第 0 条的值。内核把每条新队列追加到组的队尾（`driver/group.c` 的 `RkgGroupAddHwQueue`），它们占 CS N..2N-1。结构见 [reference.md](reference.md#UMC-KMOD-HWQ-REF-QUEUE%20硬件队列的结构)。
5. 每条队列各存队列句柄、进度栅栏句柄、CPU 地址与 GPU 地址；进度值各从 0 开始记账。
6. 第 i 条队列创建失败时，按逆序拆掉已建成的 i 条队列（后建的 CS 号大；内核 `RkgGroupRemoveHwQueue` 拆末位的号时缩回队列数，拆中间的号只记为废弃，逆序拆不留废弃号），再 `D3DKMTDestroyContext` 拆掉刚建的上下文，返回失败。日志写组参数的关键字段（`QueueCount`、第 i 条的优先级与环大小）、私有数据长度、`hHwContext`、失败的那一条的序号与总数、返回码。

组句柄（出参 `out_hcontext`）只在成功返回前写出。参数检查之后的任何失败（建上下文失败、建队列失败、记录表满）返回时出参为 0：后两种失败时上下文已经拆掉，出参不能留下它的句柄。两条路径相同。

`D3DKMTCreateHwContext` 在本系统是常量桩，返回 `0xC0000002`，本后端不调用它。开发板实测：调用该入口返回 `0xC0000002`，内核日志没有对应的硬件上下文行。

### D3D 运行时回调的路径

创建：

1. 填 `RKG_CTX_PRIV`，与上面相同。
2. 填 `D3DDDICB_CREATECONTEXTVIRTUAL`，`Flags` 按本文"能力发现"的探测规则填；其余字段同不带硬件队列的路径（`NodeOrdinal`、`EngineAffinity`、私有数据指针与长度）[SDK: um/d3dumddi.h:3976-3984]。
3. 调 `pfnCreateContextVirtualCb`（WDDM 2.0 起）。返回的 `hContext` 是运行时上下文句柄，指针宽度，不截断。
4. 打开时紧接着按队列数 N 逐条调用 `pfnCreateHwQueueCb`（WDDM 2.2.1 起）：`D3DDDICB_CREATEHWQUEUE` 的 `hHwContext` = 运行时上下文句柄，`Flags.Value = 0`，私有数据是 `RKG_HWQ_PRIV`，第 i 条的优先级与环长取 `params->queues[i]` [SDK: um/d3dumddi.h:4117-4129、4461-4462]。
5. 每条队列各保存 `hHwQueue`、`hHwQueueProgressFence`、`HwQueueProgressFenceCPUVirtualAddress`、`HwQueueProgressFenceGPUVirtualAddress`。`hHwQueue` 是 `HANDLE`，指针宽度，本后端按 `uint64_t` 保存与传递，不截断。
6. 第 i 条队列创建失败时，按逆序拆掉已建成的 i 条队列，再调用 `pfnDestroyContextCb` 拆掉上下文，返回失败。日志同上。

回调是否可用按指针是否为 NULL 判断，不看接口版本。本系统（Windows 11 26100）的回调表包含 WDDM 2.2.1 与 2.5.2 的成员 [SDK: um/d3dumddi.h:4571-4581]。[推断] 运行时按自身的 WDDM 版本填满该前缀，指针在本系统非 NULL；为 NULL 时按未打开处理。

### 组的硬件队列记录

两条路径在设备上按组句柄保存一份记录；一份记录里最多 `PAN_WDDM_MAX_GROUP_QUEUES`（8）条队列：

| 字段 | 含义 |
|---|---|
| 组句柄 | 记录属于哪个组；0 = 空位 |
| 队列数 | 本组建成的硬件队列数，= 组的基础 `QueueCount` |
| 队列已建 | 拆除时据此决定是否先拆队列 |
| 每条队列的队列句柄 | `D3DKMT_HANDLE` 或运行时 `HANDLE`，按 64 位保存 |
| 每条队列的进度栅栏句柄 | 监视栅栏对象句柄 |
| 每条队列的进度栅栏 CPU 地址 | 只读映射，读当前值不进内核 |
| 每条队列的进度栅栏 GPU 地址 | 本后端不写栅栏页，仅记日志 |
| 每条队列的进度值计数器 | 记录这条队列最近一次发出的进度值；取号规则见"经硬件队列提交" |

记录的生存期与组相同。组句柄在两条路径上都是本后端的 32 位组号（回调侧是运行时句柄的映射序号）。

表是设备上的一张固定大小的数组（64 项 = 最多 64 个组，与回调传输的上下文序号上限相同），按组句柄线性查找：建组时占用第一个空位，拆组时清空。表满时按逆序拆掉刚建的队列、再拆上下文，返回失败，日志写出组句柄、容量与队列数。记录的写入与删除在组建立与拆除时完成，两者由上层串行调用；表本身用一把锁保护，后续的提交与呈现取进度值时也用这把锁。

两条查询都收 D3D12 的回调传输：D3D12 的传输叠在回调传输之上，按组号经 `pan_wddm_xport_d3d12_ctx_lookup` 查内嵌回调传输的同一张组句柄表取运行时上下文；硬件队列记录按组号索引、与传输无关，因此 D3D12 的组用同一个组号取同一套记录。D3D12 的翻页呈现填出参时用这两项。

传输表的建队列入口为 NULL 时（只有自定义传输会出现；两条正式路径都已接上）设备即使结论为打开也按未打开处理：建上下文不带 `HwQueueSupported`，不建队列。

### 组的 CS 队列数

`RKG_CTX_PRIV.QueueCount` 按调用方给的队列数建组（基础 CS 队列 0..N-1）。打开时紧接着建 N 条硬件队列，内核把它们追加到组的队尾（`driver/group.c` 的 `RkgGroupAddHwQueue`），一个组共占 `2*N` 个 CS 队列号（硬队列占 N..2N-1）。上限是 `min(CsSlotCount, 8)`；开发板实测 `CsSlotCount = 8`，因此 PanVK（N = 3）的组占 6 个号，D3D 与 OpenCL（N = 1）的组占 2 个号。

限制：`2*N` 超过上限时，建到某一条队列时返回 `STATUS_DEVICE_BUSY`，已建的队列逆序拆掉、上下文一并拆除，组创建失败。日志写出队列数、第几条失败、上限相关的返回码。

### 并发与加锁

- 建上下文与建队列都在 `PASSIVE`，同一个线程顺序执行。
- 组的记录在创建时写入，销毁时删除；提交路径仅读记录中的队列句柄与进度值。
- 提交与次选呈现（2.4.2）从取号、调用系统入口到存回计数器持同一把锁，保证同一队列上的进度值按提交与呈现的顺序递增；主选呈现（2.5.2）不带号，由系统推进栅栏。

## UMC-KMOD-HWQ-SUBMIT 经硬件队列提交

### 触发条件

当上层提交一个组（`pan_wddm_kmod_group_submit`）时，进入这一节。

### 流程

打开时：

1. 对调用方给的每一条流做一次提交，并按流的 `QueueIndex` 选该组的第 `QueueIndex` 条硬件队列（不是固定第 0 条）。一次提交仅带一条流：私有数据 `RKG_SUB_PRIV` 的 `QueueCount = 1`，`Queues[0]` 填该流的 `QueueIndex`、`StreamAddr`、`StreamSize`，`LatestFlush = 0`，`Flags = 0`。硬件队列的提交入口要求私有数据正好一个子队列项、`Flags` 为 0，见 `driver/hwq_calc.c` 的 `RkgHwqSubmitPlan`。内核按队列句柄的 `W->Queue` 路由（`driver/hwq_exec.c` 的 `RkgHwqSubmitToQueue`），不看 `Queues[0].QueueIndex`，选对句柄是关键。空流同步位（`RKG_SUB_F_EMPTY_SYNC`）在这一入口不可用：`Flags` 必须为 0，而流长为 0 也会被拒（`DMA_ZERO`）。该位只属于未打开的上下文提交路径。
2. 取号：读该队列的进度栅栏 CPU 地址得到系统已推进到的值，取 `max(该值, 该队列的计数器) + 1`，填进 `HwQueueProgressFenceId`。系统接受这次提交（返回 0）之后才把这个值存回该队列的计数器；系统拒绝时计数器保持原值，下一次提交重新取号。原因：系统拒绝的提交不会把进度栅栏推进到这个值，计数器若已记下它，之后的 GPU 信号在汇合等待里等的就是一个永远到不了的值，CPU 一侧等到超时。每条队列各自记账，进度值互不影响。读到的值已是 TDR 饱和值时不再加一（会回绕到 0），按原值提交，是否被系统拒绝未验证 [推断]；进程随后按设备丢失处理。取号、提交与存回计数器在同一个临界区（设备的 `hwq_lock`）内完成，同一队列上的并发提交按进度值排序。次选呈现（2.4.2）带进度值，与提交用同一条规则、同一个临界区：取号、调用呈现回调、系统接受之后存回计数器，见下文"呈现"一节。主选呈现（2.5.2）不带进度栅栏值、由系统推进，其后第一次取号按这条规则跟上栅栏当前值。
3. 填 `D3DKMT_SUBMITCOMMANDTOHWQUEUE`：`hHwQueue`、`HwQueueProgressFenceId`、`CommandBuffer` = 该流的地址、`CommandLength` = 该流的字节数、`pPrivateDriverData` 与 `PrivateDriverDataSize`、`NumPrimaries = 0`、`WrittenPrimaries = NULL` [SDK: shared/d3dkmthk.h:5218-5236]。
4. 调 `D3DKMTSubmitCommandToHwQueue`。回调路径填 `D3DDDICB_SUBMITCOMMANDTOHWQUEUE` 的对应字段，`Flags.Value = 0`，调 `pfnSubmitCommandToHwQueueCb` [SDK: um/d3dumddi.h:4148-4164、4467-4468]。
5. 一条流失败时不再提交其余流，返回该错误。已提交的流继续执行并推进进度栅栏，不回滚。上层按现有的提交失败处理。
6. 失败写一行原因：状态码、组句柄、流的队列序号、队列句柄、第几条流、这次取到的进度值、流的地址与字节数，并写明该队列的计数器仍小于这个进度值；同一原因只写第一次，之后只计数，设备拆除时写总数。流的队列序号超出组里的队列数、或取号时发现组记录已被拆组删掉（提交与拆组并发）时同样写一行原因并拒绝，不退回上下文路径——组已经拆掉，上下文提交必然失败。见 `pan_wddm_kmod_submit.c` 的 `group_submit_hwq`、`pan_wddm_kmod_hwq_progress_submit`。

未打开时：一次 `D3DKMT_SUBMITCOMMAND`（回调路径 `pfnSubmitCommandCb`），结构、私有数据与字段同不带硬件队列的路径逐字节相同。

### 并行度

打开时一次上层提交变成多条硬件队列提交，每条流进自己 `QueueIndex` 对应的队列，各队列并行执行，与未打开时组内多个 CS 队列并行的结构相同。PanVK 的三条子队列之间用共享内存里的同步对象互相等待与推进（`panvk_vX_cmd_buffer.c` 的 `emit_barrier_insert_waits` 与 `emit_barrier`）：等待值 = 该子队列的进度序号 + 相对同步点，推进者是子队列流里的 `sync64_add`。只有各子队列在各自队列上并行时，先提交的流等后提交的流才能被推进；把一次组提交的全部流放进同一个硬件队列会让先提交的流占住队列死等，见"设计选择"表。

### 并发与加锁

- 提交路径不等待、不分配分页内存；每条队列的进度值取号用设备的 `hwq_lock`，提交调用在同一个临界区内完成。
- 进度值仅前进。内核按序推进进度栅栏，乱序完成不写入倒退的值，见[硬件队列提交与进度栅栏](../../../kmd/hw-scheduling/hwq-submit/design.md#KMD-HWS-SUB-FENCE%20进度栅栏与故障上报)。

## UMC-KMOD-HWQ-SYNC GPU 侧等待与信号

### 触发条件

当上层在组上排 GPU 侧等待或信号（`pan_wddm_fence_wait_from_gpu`、`pan_wddm_fence_signal_from_gpu`、`pan_wddm_fence_context_barrier`）时，进入这一节。

### 流程

打开时，等待与信号排在组的硬件队列上，不排在上下文上：

- 等待：同一次等待（同一组对象与值）广播到组里的每一条硬件队列，每条队列一次 `D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE`，`hHwQueue` = 该条队列的句柄，`ObjectCount` 与两个数组照旧；一次带全部非 0 值的对象 [SDK: shared/d3dkmthk.h:5238-5249]。每条流都在自己的队列上，只有广播才能保证任何一条流的执行都被这个等待挡住。回调路径用 `D3DDDICB_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` 与 `pfnSubmitWaitForSyncObjectsToHwQueueCb` [SDK: um/d3dumddi.h:4166-4177]。
- 信号：选最后一条队列（`index = 队列数 - 1`）做信号队列。队列数大于 1 时，先在该队列上排一个等待，等其余每条队列的进度栅栏到它最近一次提交的进度值（进度值为 0 的队列没有提交过，不等；句柄是 `D3DKMT_CREATEHWQUEUE` 返回的 `hHwQueueProgressFence`），再在同一个队列上排用户栅栏的信号。信号因此在"本次提交的所有流都完成"之后才发生，与 N=1 时"信号排在同一队列的提交之后"的语义相同。信号包用 `D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE`，`BroadcastHwQueueCount = 1`，`BroadcastHwQueueArray` = 信号队列，`ObjectCount = 1`，`Flags.Value = 0` [SDK: shared/d3dkmthk.h:5251-5267]。回调路径用 `D3DDDICB_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE` 与 `pfnSubmitSignalSyncObjectsToHwQueueCb` [SDK: um/d3dumddi.h:4179-4195]。
- 上下文时间线屏障：先在信号队列上排信号包，再由 CPU 等同一个监视栅栏到点。队列内的顺序保证此前排进该队列的等待先满足。
- 队列数为 1 时，等待只有一次、信号只有一次，结构同不带硬件队列的路径逐字节相同。

队列路径的选用条件是"组有硬件队列记录，且传输有队列等待/信号入口"，由 `pan_wddm_fence.c` 的 `fence_hwq_rec` 判断；任一不满足就在上下文上做，结构与调用同不带硬件队列的路径逐字节相同。队列上的失败各写一行原因（状态码、组句柄、队列序号与句柄、对象与取值），同一原因只写第一次，之后只计数。进度值与队列句柄在同一个 `hwq_lock` 临界区里读出并排包，避免与并发提交取号错位。

各栅栏的分工：

| 等待对象 | 栅栏 | 等待方式 |
|---|---|---|
| 提交完成 | 组的进度栅栏 | CPU 读 CPU 地址，或 `D3DKMTWaitForSynchronizationObjectFromCpu` 等进度栅栏句柄 |
| 应用栅栏、VM 时间线 | 本后端自建的监视栅栏 | GPU 侧等待与信号排在组的硬件队列上；CPU 侧等待不变 |
| 分页栅栏 | 分页队列的监视栅栏 | CPU 侧等待不变；GPU 侧等待按上一条排进组的硬件队列 |
| 共享表面屏障 | 上下文懒建的监视栅栏 | 信号排进组的硬件队列，CPU 等该栅栏 |

未打开时，全部调用同不带硬件队列的路径：`D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU` 与 `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU`，`hContext` 由传输填；CPU 等待不变。

### 依据与未确认项

本驱动的内核侧没有实现同步对象的 GPU 等与信号 DDI。`DriverEntry` 在 `HwSch = 1` 时设置五个硬件队列 DDI：`DxgkDdiCreateHwContext`、`DxgkDdiDestroyHwContext`、`DxgkDdiCreateHwQueue`、`DxgkDdiDestroyHwQueue`、`DxgkDdiSubmitCommandToHwQueue`；等与信号两个 DDI `DxgkDdiSubmitWaitForSyncObjectsToHwQueue`、`DxgkDdiSubmitSignalSyncObjectsToHwQueue` 未设置，见 `driver/ddi.c` 的 `DriverEntry`。CPU 等待监视栅栏由 dxgkrnl 实现，开发板上已通过 `kmtsmoke -hwqueue` 验证进度栅栏的 CPU 等待。队列上的 GPU 等与信号由 dxgkrnl 的 GPU 调度在队列上排队，与提交同序生效；开发板上 `d3d11probe`（N = 1 的组）在打开时通过，日志没有 `wait/signal on hw queue failed` 行。

未验证的项：

- 在一条队列上等另一条队列的进度栅栏（信号前的汇合等待）还没有在开发板上验证。结构与普通队列等待相同，对象句柄是 `hHwQueueProgressFence`；`[推断]` dxgkrnl 接受并只在该队列的前序提交完成、且被等的进度栅栏到点之后放行。若系统拒绝（返回 `STATUS_INVALID_PARAMETER` 等），不能靠退回单队列绕过（会重现跨子队列死等），要记下返回值另行处理。
- 三条队列各自推进进度栅栏、乱序完成时的值不回退，主机单测只核对结构与顺序，真实推进只能上板核对。
- 一次组提交的流分布在三条队列上时的完成顺序与上层信号时机，同样只能上板核对。

## UMC-KMOD-HWQ-PRESENT 呈现

### 触发条件

当 D3D 用户态驱动把一帧交给运行时（`_Present`，`DxgiFns.cpp` 的 `PresentCbSubmit`，Flip、BitBlt GPU 交帧与合成三条路共用）时，进入这一节。直接调用 D3DKMT 的路径不呈现：Vulkan 与 OpenCL 的呈现由应用经 D3D 或显示组件完成。

### 两套同名回调

硬件队列的两个呈现回调各有两份，参数结构不同：

| 回调表 | 两个成员 | 结构里有没有 `pDXGIContext` | 依据 |
|---|---|---|---|
| DXGI 回调表 `DXGI_DDI_BASE_CALLBACKS`（`pDXGIBaseCallbacks`） | `pfnSubmitPresentBltToHwQueueCb`（WDDM 2.4.2）、`pfnSubmitPresentToHwQueueCb`（WDDM 2.5.2） | 有，按 `DXGI_DDI_ARG_PRESENT.pDXGIContext` 原样填 | [SDK: um/dxgiddi.h:912-955、989-1008]；微软文档把这两个列为 DXGI 回调 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/supporting-the-dxgi-ddi.md:48] |
| 设备回调表 `D3DDDI_DEVICECALLBACKS`（`KTCallbacks`） | 同名两项 | 没有 | [SDK: um/d3dumddi.h:4201-4241、4578、4581] |

`pDXGIContext` 是运行时认出"这一帧属于哪条交换链、哪种呈现模型"的依据 [SDK: um/dxgiddi.h:91]。BitBlt 模型交换链的帧要由运行时变成对窗口重定向面的 Blt，只能交给带 `pDXGIContext` 的 DXGI 那一份；设备表那一份无法识别交换链 [推断]。三条呈现路都只用 DXGI 表，设备表的同名两项不用。

DXGI 表的两项在结构末尾，分别由 WDDM 2.4.2 与 2.5.2 的守卫包裹 [SDK: um/dxgiddi.h:1001-1007]。设备按建设备时收下的接口判断能不能读：`pfnSubmitPresentBltToHwQueueCb` 要求接口不低于 `0x000b0025`（WDDM 2.4），`pfnSubmitPresentToHwQueueCb` 要求不低于 `0x000b0026`（WDDM 2.5）[SDK: um/d3d10umddi.h:7897-7910]；接口更低时按指针为 NULL 处理。接口版本与表长的对应关系没有文档写明 [推断]。缺省的 WDDM 2.6 接口 `0x000b0027` 两项都读。

### 选择逻辑

选择由 `PresentHwq.h` 的纯函数 `SelectPresentHwqCallback` 给出，调用与日志在 `DxgiFns.cpp` 的 `PresentHwqCb`：

| 设备结论 | 呈现路 | 回调的次序 |
|---|---|---|
| 未打开或未确定（组没有队列记录） | 三条路 | `pfnPresentCb` |
| 打开 | Flip、BitBlt GPU 交帧与合成三条路 | DXGI 表的 `pfnSubmitPresentToHwQueueCb` → DXGI 表的 `pfnSubmitPresentBltToHwQueueCb` → `pfnPresentCb` |

选择每帧判断一次指针，不缓存。取队列的顺序是：先按运行时上下文 HANDLE 查有没有组的队列记录，再判断 DXGI 表的两个指针；两个都不可用时用 `pfnPresentCb`。交队列回调之前与交 `pfnPresentCb` 之前一样先写呈现前的同步诊断（`PresentSyncBeforePresentCb`）。

每台设备、每条呈现路第一次呈现时写一行路径说明（`Present path` 行，见 [reference.md](reference.md#UMC-KMOD-HWQ-REF-LOG%20日志行)），写明选中的回调与原因、上下文、队列、设备的接口值，以及 DXGI 表两个回调的可用性。未打开时同样写这一行（`cb=PresentCb`），上板据此确认走到的路径。

队列句柄的取法：呈现回调只拿得到运行时上下文 HANDLE（`panfrost_wddm_context_runtime_hcontext`）。回调传输在建设备成功时把传输上下文登记进进程内的表，设备拆除时摘掉；`pan_wddm_xport_d3dddi_group_hw_queue` 按 HANDLE 找到传输上下文与 32 位组号，再调 `pan_wddm_kmod_group_hw_queue` 取记录里的队列句柄，只读，不取号。次选回调经 `pan_wddm_xport_d3dddi_group_hw_queue_present` 与 `pan_wddm_kmod_group_hw_queue_present` 调用，见下文"次选呈现的进度值"。登记表按进程最多 16 个回调设备（`PAN_WDDM_RT_MAX_DEVS`）；表满时该设备不登记，呈现查不到记录，按未打开静默回退 `pfnPresentCb`，并写一行原因（设备指针与容量），同一原因只写第一次。

指针非 NULL 不等于可用：本系统的 `DxgkSubmitPresentBltToHwQueue` 是常量桩，恒回 `0xC0000002`（`STATUS_NOT_IMPLEMENTED`），[推断] 次选回调经同一个入口，指针非 NULL 也可能失败，见[内核测试工具](../../../testing/board/kmt-tools/README.md#hwqueue（硬件队列提交与优先级）)。两个队列呈现回调任一返回失败时，本帧改用 `pfnPresentCb`；同一原因只写一次日志。

### 调用序列

`pfnSubmitPresentToHwQueueCb`：

1. 填结构：`BroadcastSrcAllocations` 指向源的分配句柄数组，`BroadcastDstAllocations` 指向目的分配句柄数组（没有目的时传 NULL），`hHwQueues` 指向本组队列句柄的数组，`BroadcastHwQueueCount = 1`，私有数据长度与指针为 0 与 NULL，`SyncIntervalOverrideValid = 0`。结构是 DXGI 表的 `DXGIDDICB_SUBMITPRESENTTOHWQUEUE`，另填 `pDXGIContext` [SDK: um/dxgiddi.h:929-955]。
2. 调用回调。`bOptimizeForComposition` 是出参，调用方不填。

`pfnSubmitPresentBltToHwQueueCb`：

1. 前端调 `pan_wddm_xport_d3dddi_group_hw_queue_present`，传入自己的呈现函数（`DxgiFns.cpp` 的 `PresentBltHwqSubmit`）。kmod 在设备的 `hwq_lock` 内按提交的取号规则取号（读栅栏当前值，取 `max(当前值, 计数器) + 1`），不复用下一次提交的号，把第 0 条队列的句柄与这个值交给呈现函数。
2. 呈现函数填 DXGI 表的 `DXGIDDICB_SUBMITPRESENTBLTTOHWQUEUE`：`hSrcAllocation`、`hDstAllocation`（没有目的时为 0）、`hHwQueue` = 本组队列句柄、`HwQueueProgressFenceId` = 交来的值、`pDXGIContext` = `DXGI_DDI_ARG_PRESENT.pDXGIContext` 原样，私有数据长度与指针为 0 与 NULL [SDK: um/dxgiddi.h:912-923]；调用回调，回调成功（`SUCCEEDED(hr)`）时返回 0，失败时返回 HRESULT 原值。
3. kmod 在同一个临界区里按返回值处理计数器：0 时把进度值存回第 0 条队列的计数器，非 0 时计数器保持原值。

`pfnPresentCb` 的填法不变。它是 DXGI DDI 的 `pDXGIBaseCallbacks->pfnPresentCb`，不是设备回调表里的同名入口。

### 次选呈现的进度值

次选呈现带进度值，计数器规则与提交相同：系统接受这一帧之后才把进度值存回该队列的计数器，拒绝时计数器保持原值，下一次提交或呈现仍从栅栏的当前值取号。

- 原因：系统拒绝的呈现不会把进度栅栏推进到这个值。计数器若已记下它，之后在这条队列上等它的 GPU 信号等的就是一个到不了的值：组有多条队列时，最后一条队列上的信号先在汇合等待里等第 0 条队列的计数器（见"GPU 侧等待与信号"），这个值要等到第 0 条队列下一次提交被接受并执行完、栅栏越过它时才到；若那次提交本身排在这个信号之后，就等不到，CPU 一侧等到超时。
- 本系统的次选回调每帧都被拒绝（底层入口恒回 `0xC0000002`，见上文"选择逻辑"），本帧改用 `pfnPresentCb`。按本节的规则，失败的每一帧都不改变计数器，下一次提交取到的号与没有这一帧时相同。
- 取号、调用回调与存回计数器在设备的 `hwq_lock` 的同一个临界区里，与提交互斥：同一队列上的提交与次选呈现按进度值的次序进入系统。呈现回调在这把锁内调用，回调里不得再调本设备的提交、栅栏或建拆组函数。回调传输的登记表锁（`rt_devs_lock`）是进程内所有 D3D 设备共用的，回调不在它之内调用：`pan_wddm_xport_d3dddi_group_hw_queue_present` 在这把锁内找到设备与组号、给设备记一次进行中的呈现，放锁之后才调 `pan_wddm_kmod_group_hw_queue_present`；拆除设备时先摘掉登记，再等进行中的呈现返回，设备内存在这之后才释放（`pan_wddm_xport_d3dddi.c` 的 `rt_devs_remove`）。[推断] 运行时的呈现回调在返回之前不调用用户态驱动的 DDI，不会在锁内重入。
- D3D 用户态驱动的组只有一条队列（N = 1），汇合等待不发生：最后一条队列就是第 0 条队列。这一节的规则对 N = 1 的组保持计数器与栅栏一致，组的队列数大于 1 时同样成立。

呈现用到的分配句柄是资源的 KMT 分配句柄 `Resource::hAllocation`；队列句柄取自渲染所用 pipe 上下文对应的组记录。

### 选择理由

- `pfnSubmitPresentToHwQueueCb` 是 WDDM 2.5.2 的呈现入口，支持一次向多个队列广播；本设计只广播组里的第 0 条队列，广播数恒为 1（D3D 的组为 N = 1）。
- `pfnSubmitPresentBltToHwQueueCb` 是 2.4.2 的入口，仅支持一个队列，因此作为次选。
- 两者都是把呈现排进硬件队列，与打开时的提交路径一致；`pfnPresentCb` 经上下文排队，在硬件队列上下文的呈现顺序与渲染顺序之间没有本设计给出的保证。
- Blt 路改用 DXGI 表的两项：打开硬件调度时，BitBlt 模型交换链的帧经 `pfnPresentCb` 交到带 `HwQueueSupported` 的上下文上，应用的每次 `Present` 都返回 `DXGI_STATUS_OCCLUDED`（`0x087A0001`），内核驱动收不到这一帧的 `DdiPresent`，窗口一直是初始底色（开发板实测：600 帧都是 `0x087A0001`，内核日志没有 Blt 类 `Present` 行；不打开时同一程序 600 帧都是 `S_OK`）。运行时为什么丢弃这一帧未查到。DXGI 表的回调带 `pDXGIContext`，运行时据它找到交换链与窗口 [推断]。
- DXGI 表的广播入口在系统里落到 `DdiPresentToHwQueue`。内核驱动不挂这个 DDI，系统读到空槽后回到旧的 `DdiPresent` 路，内核驱动按上下文里登记的拷贝程序写这一帧，见[硬件队列提交与进度栅栏](../../../kmd/hw-scheduling/hwq-submit/README.md)的"未上板与未查到"。这一条对 BitBlt 帧是否成立未上板验证 [推断]。

依据等级：[推断]。微软文档没有写两个回调的选用条件；上述理由由结构字段与 WDDM 版本推出。

### 风险与上板验证项

| 风险 | 上板核对 |
|---|---|
| 运行时接受"普通上下文 + 硬件队列"上的呈现 | dwm 的 Flip 帧、Blt 帧、合成交换链帧各出画面；不再重新启动 |
| `pfnSubmitPresentToHwQueueCb` 不带进度栅栏值，由系统推进栅栏 | 连续呈现 60 秒无 `0x117`、`0x116`；进度栅栏单调前进，其后提交的号大于栅栏当前值 |
| 多队列广播仅用一个队列时的顺序 | 一个窗口的渲染与呈现顺序正确；多显示器时各窗口正常 |
| DXGI 表两个回调在本系统的指针可用性 | 每台设备每条路第一次呈现的 `Present path` 行写出两个回调的可用性；两个都不可用时改用 `pfnPresentCb` |
| DXGI 表的广播入口把 BitBlt 帧送进窗口（[推断]，未上板验证） | 打开硬件调度时 `d3d11probe -window` 的 `window_frames` 通过；`Present path blt` 行是 `cb=dxgi.SubmitPresentToHwQueue`；内核日志有这一帧的 Blt 类 `Present` 行 |
| 次选回调的底层入口是常量桩：本系统的 `DxgkSubmitPresentBltToHwQueue` 恒回 `0xC0000002`，指针非 NULL 也可能失败 | 日志有一行 `Present(hwq) <路径> FAILED #1: cb=dxgi.SubmitPresentBltToHwQueue hr=0x...`，同一路径只有这一行；随后回退 `pfnPresentCb`，画面正常；连续呈现期间与之后没有 CPU 等栅栏超时或失败的行（`D3DKMTWaitForSynchronizationObjectFromCpu failed`、`pan_wddm_fence: CPU wait stopped`、`pan_wddm_fence: join on hw queue failed`） |
| 系统拒绝 `HwQueueSupported` 时运行时回的 HRESULT 经 `rt_hr_to_nt` 折成 `0xC0000001`（[推断]，未上板验证） | 打开硬件调度后首次建组的内核日志有探测重试行（`Flags=0x0` 与 `0xC0000001`），随后 `Flags=0x10` 建成 |

## UMC-KMOD-HWQ-TEARDOWN 拆除顺序

### 触发条件

当上层拆除一个组，或设备拆除时，进入这一节。

### 流程

组拆除（`pan_wddm_kmod_group_destroy`）：

1. 打开时先按逆序逐条拆硬件队列：`D3DKMTDestroyHwQueue` / `pfnDestroyHwQueueCb`。D3D12 传输里由核心层 `pfnCreateHwQueueCb` 建出的队列拆入口直接返回成功、不转发 `pfnDestroyHwQueueCb`（生命周期归运行时，核心层没有拆回调）；核心层建队列缺失时经设备回调表建的旧式回落队列仍真拆。内核拆任意一条都返回成功：返回前这条队列的作业已全部了结；末位的 CS 号缩回，中间的号废弃，随组释放。逆序拆让 CS 号依次缩回。
2. 全部队列拆完后清掉组记录，再拆上下文：`D3DKMTDestroyContext` / `pfnDestroyContextCb`。组拆除不拆监视栅栏：`pan_wddm_kmod_group_destroy` 只调拆上下文，见 `mesa/src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` 的该函数。

设备拆除：

1. 先拆组与队列，再拆设备。栅栏由各自所有者最后拆：VM 时间线随 VM 销毁（`pan_wddm_kmod.c` 的 `pan_wddm_kmod_vm_destroy`），应用栅栏随 BO 释放，屏障栅栏由调用方拆；本后端不在组拆除或设备拆除中销毁这三类栅栏。

进度栅栏不单独销毁：它随硬件队列回收。开发板实测 `kmtsmoke -hwqueue` 的拆除未对进度栅栏调用销毁入口；队列拆除后是否残留没有单独验证，回收依据是[队列号的拆除与回收](../../../kmd/hw-scheduling/hw-queues/design.md#KMD-HWS-HWQ-QFREE%20队列号的拆除与回收)。

拆除失败仅写一行日志，不重试，不影响后续步骤。设备拆除时残留的队列由内核随上下文终止处理。

### 并发与加锁

- 拆除在 `PASSIVE`，由上层串行调用。
- 先拆队列使提交路径不再看到队列；此后到达的提交按"组没有队列"处理并返回失败，日志写出原因（同一原因仅写第一次）。

## 打开与未打开时的调用点

| 调用点 | 文件与函数 | 打开时 | 未打开时 |
|---|---|---|---|
| 能力查询 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_dev_create_with_xport` | 查询一次 `KMTQAITYPE_WDDM_2_7_CAPS`，结果存设备 | 同样查询一次；结果 0 |
| 建上下文 | `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create` | `Flags.Value` 带 `0x10`；回调路径按探测规则 | `Flags.Value = 0`，同不带硬件队列的路径 |
| 建队列 | 同上 | 上下文建成后按基础队列数 N 逐条建 N 个硬件队列，第 i 条的优先级与环长取 `params->queues[i]`；第 i 条失败时逆序拆已建的 i 条并拆上下文 | 不建 |
| 拆组 | `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_destroy` | 按队列序号逆序拆全部队列，清记录，再拆上下文 | 仅拆上下文 |
| 提交 | `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit` | 每条流一次 `D3DKMTSubmitCommandToHwQueue`，按流的 `QueueIndex` 选队列，各队列独立取号 | 一次 `D3DKMTSubmitCommand` |
| GPU 等待 | `pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_gpu` | 同一个等待广播到组里的每一条队列（每条一次 `D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE`） | `WaitForSynchronizationObjectFromGpu`，`hContext` |
| GPU 信号 | `pan_wddm_fence.c` 的 `pan_wddm_fence_signal_from_gpu` | 最后一条队列上先等其余队列的进度栅栏，再 `D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE`；N=1 时一次信号 | `SignalSynchronizationObjectFromGpu`，`hContext` |
| 上下文屏障 | `pan_wddm_fence.c` 的 `pan_wddm_fence_context_barrier` | 信号排进最后一条队列（含汇合等待），CPU 等同一栅栏 | 同不带硬件队列的路径 |
| CPU 等待 | `pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_cpu` | 不变 | 不变 |
| 分页队列 | `pan_wddm_kmod.c` 的 `wddm_vm_create`、`wddm_vm_destroy` | 不变 | 不变 |
| 呈现 | `DxgiFns.cpp` 的 `PresentCbSubmit`、`PresentHwqCb`；选择在 `PresentHwq.h` 的 `SelectPresentHwqCallback` | 按上表选择，三条路都用 DXGI 表 | `pfnPresentCb` |
| 传输表（KMT） | `pan_wddm_xport_kmt.c` 的 `pan_wddm_xport_kmt`、`kmt_create_context_virtual` | 建队列、拆队列、经队列提交、经队列等与信号五项直通 `D3DKMT*` | 不可达（未打开不经过这些入口） |
| 传输表（回调） | `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_xport_d3dddi`、`rt_create_context_virtual`、`rt_submit_command`、`rt_create_hw_queue`、`rt_destroy_hw_queue`、`rt_submit_command_to_hw_queue`、`rt_submit_wait_for_sync_objects_to_hw_queue`、`rt_submit_signal_sync_objects_to_hw_queue`、`rt_wait_for_synchronization_object_from_gpu`、`rt_signal_synchronization_object_from_gpu` | 五项接上并原样传指针宽句柄；缺任一项时设备按未打开处理 | `Flags.Value = 0`，同不带硬件队列的路径 |
| 呈现回调表前缀 | `pan_wddm_xport_d3dddi.c` 的 `D3DDDI_DEVICECALLBACKS` | 抄到 `pfnSubmitPresentToHwQueueCb`：补齐 `pfnAcquireResourceCb`、`pfnReleaseResourceCb`、两个硬件上下文成员与硬件队列成员，偏移与运行时表一致（呈现的两个成员也占位，前端读它自己的表副本；DXGI 表的同名两项由前端从 `pDXGIBaseCallbacks` 读） | 不读取这些成员 |
| 呈现取队列 | `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_xport_d3dddi_group_hw_queue`、`pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_hw_queue` | 按进程登记传输上下文，由运行时上下文 HANDLE 反查组号与队列，只读 | 不登记，呈现只用 `pfnPresentCb` |
| 次选呈现取号 | `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_xport_d3dddi_group_hw_queue_present`、`pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_hw_queue_present`；前端 `DxgiFns.cpp` 的 `PresentBltHwqSubmit` | 在 `hwq_lock` 内取号、调用 DXGI 表的 `pfnSubmitPresentBltToHwQueueCb`，系统接受后才存回计数器 | 不调用 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力发现按路径分开 | 直接调用 D3DKMT 的路径能查询 `HwSchEnabled`；D3D 路径既没有 LUID 也没有查询类型 | 两条路径都查询；两条路径都探测 | 维护者决定；`[SDK: um/d3d10umddi.h:7637-7651]`、`[SDK: um/d3dumddi.h:3399-3403]` |
| D3D 路径按建上下文的结果探测 | 系统的判定规则把"节点是否声明上下文调度"与两个标志值一一对应，探测结果等同于查询 | 用 `pfnQueryAdapterInfoCb` 查私有数据；要求内核驱动加查询入口 | 维护者决定；[硬件上下文与硬件队列的设计](../../../kmd/hw-scheduling/hw-queues/design.md#用户态建上下文的系统条件) |
| 探测的第一调用同不带硬件队列的路径 | 未打开时第一次就成功，调用与结构不变；打开时每设备仅多一次失败的调用 | 先带 `0x10`，失败后再按 0 创建 | 维护者决定 |
| 每个组的每条 CS 队列一个硬件队列 | 一次组提交的流回到各自的队列并行，PanVK 子队列之间的前向等待才能被后提交的流推进；内核把每条新队列追加到组的队尾，CS 号模型支持 | 每个组一个硬件队列：一次组提交的全部流在同一队列上串行，先提交的流等后提交的流时占住队列死等（组 4107 的第 7 个包停在 `SYNC_WAIT`，第 8 个包不开始，5 s 后作业超时） | 开发板实测（组 4107 的日志与超时）；`panvk_vX_cmd_buffer.c` 的 `emit_barrier_insert_waits`、`emit_barrier`；`driver/group.c` 的 `RkgGroupAddHwQueue` 与 `driver/hwq_exec.c` 的 `RkgHwqSubmitToQueue` |
| 一次上层提交拆成多条硬件队列提交 | 硬件队列的提交入口要求私有数据正好一个子队列项 | 一个提交包带多条流 | `driver/hwq_calc.c` 的 `RkgHwqSubmitPlan` |
| 呈现按回调可用性与调用结果依次选择 | 2.5.2 的入口支持广播，2.4.2 的入口仅支持单队列，最后改用现状；选中的回调失败时本帧回退 | 仅用 `pfnPresentCb`；仅用 2.4.2 入口；失败后不回退 | 维护者决定；`[SDK: um/d3dumddi.h:4480-4489]`，选用理由 `[推断]` |
| 三条呈现路都用 DXGI 回调表的两项 | DXGI 表的结构带 `pDXGIContext`，运行时据它认出交换链；BitBlt 帧经 `pfnPresentCb` 交到硬件队列上下文时被运行时丢弃（每帧 `DXGI_STATUS_OCCLUDED`）；三条路共用一个交帧函数，回调表只取一张 | Flip 路与合成路用设备回调表（结构没有 `pDXGIContext`）；Blt 路继续用设备表 | `[SDK: um/dxgiddi.h:912-955、989-1008]`；开发板实测；改用 DXGI 表能出画面 `[推断]` |
| 进度栅栏随队列回收，不单独销毁 | 栅栏由系统随队列创建；队列拆除后由内核回收，残留没有单独验证 | 单独对进度栅栏调销毁入口 | 内核的[队列号的拆除与回收](../../../kmd/hw-scheduling/hw-queues/design.md#KMD-HWS-HWQ-QFREE%20队列号的拆除与回收)；开发板实测只确认未单独调用销毁入口 |
| 组拆除先队列、后上下文 | 提交路径按队列句柄取队列；先拆队列使后续提交立即失败，不会访问已释放的上下文；栅栏不归组所有 | 先拆上下文；在组拆除里拆栅栏 | `driver/hwq.c` 的 `RkgHwqOwnerResolve` 与 `driver/hwq.h` 的归属说明 |
