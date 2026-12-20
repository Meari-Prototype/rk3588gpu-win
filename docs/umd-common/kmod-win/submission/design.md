# 提交包与失败处理

- 文档号：`UMC-KMOD-SUB`。

本文件写提交层两个设计问题的结论：一次提交包与命令流怎样组装，内核返回的失败怎样折算与上报。接口的逐项说明见 [reference.md](reference.md)。代码路径相对 `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/`。

## UMC-KMOD-SUB-GROUP 组与提交

### 触发条件

上层建组、提交一批命令流或拆组时。

### 流程

组 = 一个 WDDM 上下文。建组时把 `RKG_CTX_PRIV`（104 字节）整块作为 `CreateContextVirtual` 的私有数据：魔数 `'XKGR'`、组优先级、三类核掩码与上限、队列数与每队列的优先级和环长。`D3DKMT_CREATECONTEXTVIRTUAL.Flags` 未打开时为 0，系统打开硬件调度时带 `HwQueueSupported`（`0x10`）；私有数据里的 `RKG_CTX_PRIV.Flags` 仍恒 0（识别系统上下文用系统的标志位，不用这个字段）。打开时上下文建成后紧接着建一个硬件队列（`CreateHwQueue`），拆组时先拆队列再拆上下文（`DestroyHwQueue`、`DestroyContext`），见[硬件队列](../hwq-native/design.md)与 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create`、`pan_wddm_kmod_group_destroy`、`driver/rk3588gpu_wddm.h` 的 `RKG_CTX_PRIV`。Vulkan 驱动建组时填三个子队列、每队列环长 64 KiB，见 `panvk_vX_gpu_queue.c` 的 `panvk_per_arch(create_gpu_queue)`。字段含义与内核侧校验见[上下文与提交私有数据](../../../kmd/uapi/submit-private-data/README.md)。

一次提交包由两层组成：

| 层 | 内容 | 填法 |
|---|---|---|
| 私有数据 `RKG_SUB_PRIV`（336 字节） | 队列数与一到八条子队列提交 | 魔数 `'SKGR'`；每条填子队列号、流地址、流字节数；`LatestFlush` 填 0（该字段位 24～30 必须为 0；0 表示用户态没有取号，内核驱动在收下提交时读 `LATEST_FLUSH` 寄存器代取刷新号，读不到时作业开始前无条件清缓存）；fence 两个字段恒 0，栅栏信号不经提交包，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit` 与 `driver/rk3588gpu_wddm.h` 的 `RKG_SUB_PRIV` |
| `D3DKMT_SUBMITCOMMAND` | 系统提交入口 | `Commands`/`CommandLength` 填第一条流的地址与长度；广播上下文由传输层填成单一上下文，见 `pan_wddm_xport_kmt.c` 的 `kmt_submit_command` |

`Commands` 字段只是给系统看的载体：系统不解释它的内容，GPU 内核驱动实际按 `RKG_SUB_QUEUE.StreamAddr` 逐条取流，见 `pan_wddm_xport_kmt.c` 与 `driver/rk3588gpu_wddm.h`。私有数据块的结构定义与校验契约见[上下文与提交私有数据](../../../kmd/uapi/submit-private-data/README.md)。

系统打开硬件调度时，一次上层提交按流拆成多条硬件队列提交（`group_submit_hwq`）：每条流的私有数据 `RKG_SUB_PRIV` 只带一个子队列项（`QueueCount = 1`，`Flags = 0`，`LatestFlush = 0`），`CommandBuffer`/`CommandLength` 是该流的地址与字节数。进度栅栏值 = 系统已推进到的值与记录里计数器的较大者加一，取号与提交在设备的 `hwq_lock` 同一个临界区内完成，同一组上的并发提交按进度值排序；进度值只前进，读到 TDR 饱和值时不再加一。一条流失败就返回，已提交的流不回滚。字段、限制与失败日志见[硬件队列](../hwq-native/reference.md#UMC-KMOD-HWQ-REF-SUBMIT%20经队列提交)。

空流同步位 `PAN_WDDM_STREAM_F_EMPTY_SYNC` 折进私有数据的 `RKG_SUB_F_EMPTY_SYNC`：流长 0 加该位表示一次不带流的同步点。Vulkan 驱动的等待与信号都改用上下文级原语后，正常路径不再用它，保留作为最后的处理，见 `pan_wddm_kmod.h` 与 `pan_wddm_kmod_group_submit`。打开时该位不生效：队列提交要求私有数据的 `Flags` 为 0 且不接受空流。

带标记的提交（`pan_wddm_markers.h`）：D3D12 的命令列表可以带 `ENABLE_MARKERS`，一次提交因此要带上各列表的 API 序号数组与历史缓冲句柄，运行时据此把 GPU 时间戳写进 ETW。**标记数据只在回调传输有字段**：只有运行时回调的 `D3DDDICB_SUBMITCOMMAND` 有 `MarkerLogType`、`RenderCBSequence`、批量标记数组与历史缓冲句柄；`D3DKMT_SUBMITCOMMAND` 只有 `NumHistoryBuffers` 与 `HistoryBufferArray`，没有标记字段 `[SDK: shared/d3dkmthk.h:5212-5213]`。因此 `pan_wddm_kmod_group_submit_markers` 只在回调传输（D3D 与 D3D12 两路经同一个实现）上经 `submit_command_markers` 填尾部后交给 `pfnSubmitCommandCb`；**硬件队列一路与其它传输丢弃**：`group_submit_hwq` 的 `D3DKMT_SUBMITCOMMANDTOHWQUEUE` 没有标记字段，KMT、dxcore 与离线三个传输也没有 `submit_command_markers`，三者都丢弃标记、仍然提交并写一行原因（不丢 GPU 工作）。markers 为空的入口与原 `pan_wddm_kmod_group_submit` 逐字节相同。kmod 只把标记数据核一遍（日志类型、批量项、历史缓冲的个数与指针自洽）就原样交给传输，不保存数组与结构：它们由调用方持有到回调同步返回。字段与返回值见 [reference.md](reference.md)。

### 等待、信号与提交的顺序

WDDM 的 GPU 等待与信号是排序点，不是提交包的一部分：未打开时等待挂在上下文上，系统扣住该上下文的所有后续提交，信号保证排在该上下文此前各次提交之后；打开时等待与信号排在组的硬件队列上，队列内的顺序同样生效 [推断]（见[同步](../sync/design.md#GPU%20等待与信号)与[依据与未确认项](../hwq-native/design.md#依据与未确认项)）。见 [dxgkrnl 的提交规则](../../../external/dxgkrnl/scheduling.md)。由此固定三个纪律：先发全部 GPU 等待，再发提交，最后发 GPU 信号；Vulkan 驱动一次提交的等待对象合并成一次等待调用，见 `panvk_vX_gpu_queue.c` 的 `panvk_per_arch(gpu_queue_submit)`。

原语的实现（监视栅栏的建立、CPU 等待）归[同步](../sync/README.md)；提交前并进 GPU 等待的分页点见[设备与显存](../device-memory/README.md)。

### 并发与加锁

- 建组、拆组、提交在调用方线程进行；组句柄由调用方持有。
- 回调传输的组句柄映射由一把锁保护，见 `pan_wddm_xport_d3dddi.c` 的 `rt_ctx_insert`、`rt_ctx_lookup`、`rt_ctx_remove`。

## UMC-KMOD-SUB-STATE 组状态与失败处理

### 触发条件

上层查组状态、建拆 tiler heap，或一次内核调用返回失败时。

### 流程

tiler heap 与组状态没有专用的系统调用，经 Escape：组状态按 `D3DKMT_ESCAPE.hContext` 定位（系统把用户态句柄换算成内核上下文指针后交给驱动），tiler heap 按设备定位，见 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_group_get_state`、`pan_wddm_kmod_tiler_heap_create`。Escape 信封与状态码的统一发送助手在 kmod 主体里，提交层与设备初始化共用，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_esc_send`。建组时 `EngineAffinity` 先填 1，系统回参数无效时改 0 重试一次；这是开发板上验证过的形态，头文件没有写明 0 是否合法，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create`。

失败处理：内核通道返回 `NTSTATUS`，Escape 的信封另带一个内层状态，两者取值同义。提交层把它们折算成约定返回值，见 `pan_wddm_kmod.h` 的返回码定义。折算只有一张表，在 `pan_wddm_kmod_submit.c` 的 `submit_nt_code`；`submit_nt_ret` 在它之上写一行日志：

| 通道返回或内层状态 | 折算 | 调用方动作 |
|---|---|---|
| `STATUS_DEVICE_REMOVED`（0xC00002B6） | `-ENODEV` | Vulkan 驱动上报 `VK_ERROR_DEVICE_LOST`，应用重建设备；设备删除后系统拒绝该设备上的一切提交与 Escape |
| `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（0xC01E0200） | `-ENODEV` | 系统已把设备置成错误态，它的上下文不再被调度。kmod 把设备标成丢失，调用方的动作与设备删除相同，见[设备与显存 › 设备进入错误态](../device-memory/design.md#设备进入错误态) |
| `STATUS_ACCESS_DENIED`（0xC0000022） | `-EACCES` | 建组时 HIGH/REALTIME 优先级被内核拒绝，Vulkan 驱动降级 MEDIUM 重试一次 |
| `STATUS_NO_MEMORY`（0xC0000017）、`STATUS_INSUFFICIENT_RESOURCES`（0xC000009A）、`STATUS_GRAPHICS_NO_VIDEO_MEMORY`（0xC01E0100） | `-ENOMEM` | 内核驱动分不出内存或内核对象的地址预留区。建队列路径上 Vulkan 驱动上报 `VK_ERROR_OUT_OF_DEVICE_MEMORY`；提交路径与下一行相同 |
| 其余 | `-1` | 提交路径按设备丢失处理；建队列路径按初始化失败处理 |

`-ENOMEM` 的来由：内核驱动把组的命令环、同步对象与 tiler 堆的块放在每个进程的内核对象地址预留区里，预留区 256 MiB。同一进程保有 25 台 Vulkan 逻辑设备、每台的 tiler 堆初始 5 块时预留区用尽，第 26 台建堆的内层状态是 0xC000009A（开发板实测）。Vulkan 驱动一侧的返回值与初始块数见 [设备枚举的设计](../../../vulkan/device-memory/enumeration/design.md)。

组状态查询有两个入口，见 `pan_wddm_kmod.h`：

- `pan_wddm_kmod_group_get_state`：每种失败都经 `submit_nt_ret` 写一行日志。
- `pan_wddm_kmod_group_get_state_nt`：失败时另把 NTSTATUS（通道返回值，或通道成功时的内层状态）交给调用方；折算为 `-ENOMEM` 时不写日志，其余失败仍然写一行。Vulkan 驱动用这个入口：它把查询得到的 `-ENOMEM` 视为状态未知、不判设备丢失，下一次检查队列状态时重新查询。内存不足持续时每次检查都会失败，日志由 Vulkan 驱动在第一次写出（带 NTSTATUS），此后只计数，见[设备丢失 › 组状态查询的判定](../../../vulkan/commands/device-lost/README.md#组状态查询的判定)。

回调传输先折算再经同一张表：回调返回 `HRESULT`，`E_PENDING` 折 `STATUS_PENDING`、`E_INVALIDARG` 折参数无效、`D3DDDIERR_DEVICEREMOVED` 折设备删除、`E_ACCESSDENIED` 按常规编码折拒绝（系统把内核拒绝折成哪个 `HRESULT` 没有资料，是推断）、其余折 `STATUS_UNSUCCESSFUL` 并把原始值写进日志，供首次运行时补表，见 `pan_wddm_xport_d3dddi.c` 的 `rt_hr_to_nt`。

上层对失败的消费，见 `panvk_vX_gpu_queue.c`：

- 队列初始化路径：设备删除报 `VK_ERROR_DEVICE_LOST`，其余报 `VK_ERROR_INITIALIZATION_FAILED`。
- 正常提交路径：任何失败都把队列置为丢失（`vk_queue_set_lost`），错误消息带上折算后的返回值。
- Gallium 批次路径：提交失败按提交失败收账，不回滚已提交的批次，见 `pan_csf.c` 的 `csf_submit_gsubmit`。

回调传输对反常输入的防御：反查不到的组句柄按参数无效拒绝；回调成功却没返回句柄时按失败处理，否则序号 0 会被当成成功；映射表满时销毁刚建的上下文并报资源不足；销毁组时先摘映射再调回调，回调失败也不回插，见 `pan_wddm_xport_d3dddi.c` 的 `rt_create_context_virtual`、`rt_destroy_context`、`rt_ctx_lookup`。

已让出（offer 给显存管理器）的 BO 被批次引用时，提交入口直接拒绝、提交包不发：BO 内容可能已被丢弃，放进 GPU 会读到垃圾或触发页错误。挂点记在同一线程的本地变量里，拒绝日志同一个原因只写第一次全文、之后只计数，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_note_offered_ref` 与 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit`。让出与收回本身见[设备与显存](../device-memory/README.md)。

### 并发与加锁

- 组状态与 tiler heap 的 Escape 在调用方线程进行。
- 拒绝日志的计数不加锁，多线程下偶有偏差，不影响判读。

## UMC-KMOD-SUB-VIDEO 视频上下文

### 触发条件

上层第一次建视频解码器时建一个视频上下文（一个 D3D 设备一个），留到设备拆除；
拆设备时拆除它。第一次建 AV1 解码器时另在节点 2 建一个视频上下文（同样一个 D3D
设备一个，留到设备拆除）。

### 流程

视频上下文与 3D 组一样经传输表建拆，不另写一套 `D3DKMT*`（见
`pan_wddm_xport.h` 的 `struct pan_wddm_xport`）：建拆入口在
`pan_wddm_kmod_video.c` 的 `pan_wddm_kmod_video_create_context_node`、
`pan_wddm_kmod_video_destroy_context`，都走 `create_context_virtual`、
`destroy_context`。与 3D 组不同的只有两点：`NodeOrdinal` = 1（3D 组恒用 0；节点 1
只在视频开关打开且未开硬件调度时存在，见[视频引擎节点](../../../video/engine/nodes/design.md)），
私有数据是 `RKG_VID_CTX_PRIV`（16 字节：魔数 `'VKGR'`、版本、单元号 VDPU381、
标志、保留，见 `driver/rk3588gpu_wddm.h` 与
[提交格式](../../../video/engine/submit-format/reference.md)）；不经 panfrost 的组。
AV1 的上下文经 `pan_wddm_kmod_video_create_context_node` 建在节点 2（VDPU981），私有
数据的单元号是 VDPU981（2）；节点序到单元号的对应是静态内联
`pan_wddm_kmod_video_node_unit`（节点 1 → 单元 1、节点 2 → 单元 2，其余回 0 不建），与
内核 `video_calc.h` 的 `RkgVidNodeUnit` 同一张表。节点 2 只在开关 `VideoAv1` 为 1 且 AV1
的上电链完成时存在。
`EngineAffinity` 的重试与 3D 组同形（先 1，系统回参数无效时改 0 再试一次）。

建上下文要核对运行时报告的 `DmaBufferPrivateDataSize` 不小于一次提交的私有数据大小
`RKG_VID_SUB_PRIV_SIZE`（3088 字节）：视频单元没有命令处理器，一次作业是一张寄存器写表，
写表走提交私有数据 `RKG_VID_SUB_PRIV`、不放进 DMA 缓冲，小了写表放不下、整次提交到不了
驱动。当前 `create_context_virtual` 的传输不出回填的运行时大小，核对的是本驱动每次提交
要交的私有数据大小；判定写成静态内联
`pan_wddm_kmod_video_backfill_size_ok`。

视频节点是否可用（`0xE08` `VIDEO_STATE` 的读数与门槛）不在本层：前端经自己的转义通道
读，判定在前端公共层（`VideoCore.h` 的 `VideoCoreParseVideoState`），节点不可用时上层不建
视频上下文（`CreateVideoDecoder` 回参数无效，见
[视频能力](../../../video/d3d11-video/caps/design.md)）。

一个视频上下文配一块 64 KiB 命令缓冲与一条视频监视栅栏。命令缓冲经传输表的
`create_paging_queue`、`create_allocation2`（`RKG_ALLOC_PRIV2` 带请求尺寸）、
`map_gpu_virtual_address`、`lock2` 建，`Lock2` 后清零；本驱动只映射、不驻留（视频单元不读
这块 DMA 缓冲，驻留归提交一侧）。映射回 `STATUS_PENDING` 时不在这里等它的分页栅栏：经这个
GPU 地址的只有此后的视频提交，`Lock2` 是 CPU 访问，不经 GPU 页表。分页点在登记分页队列的
同一段锁里记进待等表（规则见下一节），由此后本设备的视频提交等。分页队列表满、没有登记时，
在建命令缓冲时 CPU 等这个点，上限 250 ms（`PAN_WDDM_VIDEO_PAGING_CPU_WAIT_MS`，经
`pan_wddm_fence_wait_from_cpu` 带异步事件）；超时、失败，或分页队列没有同步对象而映射有分页
点时，建命令缓冲失败（回 -1），已建的对象按 `unlock2` → `destroy_allocation2` →
`destroy_paging_queue` 回退，出参清零，写一行原因。调用方已有失败处理：D3D12 的
`video_cmdbuf_locked` 回 NULL 并写一行，32 位映射因此失败；前端公共层的
`pan_wddm_kmod_video_core_ctx_create` 拆掉刚建的视频上下文，回 -1。释放按 `unlock2` → `destroy_allocation2` → `destroy_paging_queue` 逆序，
best-effort。
写法参照 `mesa/tests/vdecprobe` 的 `CmdSetup`。入口是
`pan_wddm_kmod_video_cmdbuf_create`、`pan_wddm_kmod_video_cmdbuf_destroy`。命令缓冲的
字节数随句柄交出（`pan_wddm_kmod_video_cmdbuf` 的 `size`，前端镜像 `vd_cmdbuf` 同一
布局），提交时作 `CommandLength`，调用方不另记这个值。

视频监视栅栏的建与拆只用[同步](../sync/design.md)的原语
`pan_wddm_fence_create`、`pan_wddm_fence_destroy`，不另建同步对象；建时初值 0，真正的
GPU 信号与等待在提交与同步两处接线（见[同步](../sync/design.md)）。入口是
`pan_wddm_kmod_video_fence_create`、`pan_wddm_kmod_video_fence_destroy`。

### 视频提交之前的分页同步

映射（`MapGpuVirtualAddress`）与驻留（`MakeResident`）都可能只把操作排进分页队列，回一个
分页栅栏值（`PagingFenceValue`）；分页队列的监视栅栏到这个值之前，页表项还没有写好。
WDK 的口径是在提交之前于执行作业的上下文上 GPU 等这个值："Generally the user mode
driver wants to push the synchronization as far as possible and will queue a GPU wait into
a context before that context take a dependency on a requested video memory manager
operation."
[参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\device-paging-queues.md:12-18]。
3D 提交在 3D 上下文上等进程 VM 的分页点（见[设备与显存](../device-memory/README.md)）；
视频提交在 kmod 的提交入口 `pan_wddm_kmod_video_submit` 里做同一件事。D3D11、D3D9 与
D3D12 的视频提交都经这个入口（D3D11 与 D3D9 经前端公共层 `VideoCore.cpp`，D3D12 经
`d3d12_video_queue_panvk.c`，三者都调 `pan_wddm_kmod_video_core_submit`）。等待放在这一层，
三个前端都覆盖到。

规则与纯判定在 `pan_wddm_kmod_video_paging.h`：

- 待等表：进程级，每条是（kmod 设备、分页栅栏、点）。同一设备、同一分页栅栏只留一条，
  点取较大值；不同的分页栅栏各占一条（进程 VM 的分页队列与各命令缓冲的分页队列是不同
  的栅栏，值不可比）。表容量 32 条，等于一次 GPU 等待能带的对象数上限。
- 记点的来源有三个：
  - 建视频命令缓冲：命令缓冲自身映射回的分页栅栏值，在登记它的分页队列的同一段锁里记入。
    新登记的分页队列项溢出槽是空的，待等表满时这个点总能记为溢出点。
  - 视频映射：`pan_wddm_kmod_video_map` 把映射回的分页栅栏值按命令缓冲的分页队列记入；
    受管的导入共享分配在映射时重新驻留，回的进程 VM 分页点也由映射记入。两个点都按下文
    的次序记，映射不等待。命令缓冲建成时把分页队列的同步对象与已完成值映射登记进分页
    队列表。
  - 进程 VM 的分页点：kmod 设备不知道自己的 VM，由持有 VM 的一方交进来。来源有两个：
    - gallium 的 panfrost 驱动：`pan_wddm_video.c` 的
      `panfrost_wddm_video_context_sync` 用 `pan_wddm_kmod_vm_paging_point` 取点，调
      `pan_wddm_kmod_video_note_paging` 记入。前端公共层的 `VideoCoreSyncBeforeDecode`
      每一帧提交之前都调它（不只在 3D 有未完成的点时调），建表面时排进分页队列的驻留
      因此在第一帧提交之前已经记入。
    - D3D12 视频的后端：`d3d12_video_queue_panvk.c` 的 `d3d12_panvk_video_group_submit`
      在参数校验通过之后、提交之前取点并记入，覆盖执行线程与工作线程两条提交路径（见
      [D3D12 视频队列的设计](../../../video/d3d12-video/queue/design.md)）。

    设备没有登记过命令缓冲（没有视频上下文）时不记。
- 交进来的分页点在确认完成之前，本设备的视频提交都不发出，记不下的点也一样。记点的一方
  （`pan_wddm_kmod_video_note_paging`）只取一把短锁，不等待：D3D12 视频的后端在持有队列
  提交锁时记点，这里阻塞会挡住同一队列的其它提交。次序：
  - 记进待等表；表满时先删掉表里已完成的记录（任何设备）再记。
  - 仍然记不下（同时有 32 个不同的分页栅栏没有完成）时，把这个点记为"溢出点"（栅栏句柄、
    已完成值映射、点），挂在本设备登记的分页队列项上。每一项有一个溢出槽：同一栅栏只留
    较大的点；空槽或槽里的点已完成时占用（`pan_wddm_kmod_video_paging_slot_fit`）。设备
    有分页队列项才收点，因此至少有一个溢出槽。进程 VM 的分页栅栏单调递增，持有 VM 的一方
    每次提交都交当前最大的待等点，同一栅栏在一个槽里并成一个点。
  - 交进来的栅栏没有句柄或没有已完成值映射，或本设备的溢出槽都被别的未完成栅栏占着时，
    这个点无从确认完成，本设备按设备丢失处理：在本设备的每一项分页队列上记"设备丢失"，
    新登记的分页队列项带上已有的记号。此后本设备的视频提交都回 `-ENODEV`，调用方按设备
    移除上报，应用重建设备。本设备最后一个视频命令缓冲拆除时记号随之清除（此时本设备
    没有视频提交）。
  - 视频映射的点同样按上面三步记：表满时记为溢出点，映射成功；溢出槽也记不下时本设备
    记上设备丢失，映射失败（回 -1，收回地址、解除钉住，写一行原因）。映射一侧查分页队列
    项与记点在同一段锁里做，分页队列不会在两步之间拆掉。
  - 映射有分页点而同步对象为 0 时没有可等的对象，映射失败。映射用的同步对象不是本设备
    登记的分页队列时，读不到它的已完成值，点不能交给提交之前的等待。唯一的来源是分页
    队列表满（64 项）时建的命令缓冲：它建成了，但没有登记。这时映射在返回之前 CPU 等
    两个点，上限与提交之前的退回等待相同（250 ms，`PAN_WDDM_VIDEO_PAGING_CPU_WAIT_MS`）；
    超时或失败时映射失败，收回地址、解除钉住，写一行原因。映射的调用方（D3D12 建堆与编码
    工作线程取 32 位地址、D3D11 与 D3D9 的前端公共层）都不会因此无限阻塞。
- 提交之前：取本设备的全部记录与溢出点，逐条判定。判定次序：记录的栅栏不可用 → 不等，
  计一次失败，删除，本设备记上设备丢失；点为 0 → 不等；已完成值不小于点（含设备丢失时的
  饱和值 `UINT64_MAX`）→ 不等，删除记录或清掉溢出点；其余 → 在本次提交的视频上下文上
  GPU 等齐（`pan_wddm_fence_wait_from_gpu`，每次至多 32 个对象，多出的分几次排）。
  记录只在读到已完成时删除，不在等过一次之后删除：同一设备的另一个视频上下文（节点 2）
  提交时同样要等。
- GPU 等待排不上（回 `-ENODEV` 以外的失败）时退回 CPU 等，上限 250 ms
  （`PAN_WDDM_VIDEO_PAGING_CPU_WAIT_MS`）：分页操作通常在几毫秒内完成，无限等会让一次分页
  队列的故障使解码线程一直等待。CPU 等到了点，分页操作已经完成，正常提交。
- 分页点没有确认完成时不提交：`pan_wddm_kmod_video_submit` 不调 `SubmitCommand`，回负值，
  `*out_nt` 为 0，`*out_fence_value` 不变。页表项没有写好时作业访问这些地址会出页错误；
  WDK 要求用户态驱动在使用映射之前与分页栅栏值同步："the user mode driver must ensure
  it synchronizes against the returned device paging fence value"
  [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\per-process-gpu-virtual-address-spaces.md:16]。
  没有查到允许映射未就绪时提交的规范。判定在 `pan_wddm_kmod_video_paging_status`，次序：
  - 本设备记着设备丢失、本次有记录的栅栏不可读（取点失败），或 GPU 等待、CPU 等待回
    `-ENODEV` → 回 `-ENODEV`，其余记录本次不等。取点失败的记录删除（它永远读不到已完成
    值），本设备同时记上设备丢失，此后的提交也回 `-ENODEV`，不会拒绝一次之后放行；
  - GPU 等待排不上而 CPU 等待超时 → 回 `-ETIMEDOUT`；CPU 等待以其它原因失败 → 回它的
    返回值；
  - 其余 → 0，提交。

  没有确认完成的记录与溢出点留着，下一次提交再等。上报沿用调用方已有的提交失败处理，不另设
  恢复机制：`pan_wddm_kmod_video_core_submit` 把 `-ENODEV` 按设备丢失回 `DEVICE_LOST`，其余
  回 `FAILED`。D3D12 视频的后端把两者分别折成 `DXGI_ERROR_DEVICE_REMOVED` 与 `E_FAIL`，其后
  按提交所在的路径处理（见[D3D12 视频队列的设计](../../../video/d3d12-video/queue/design.md)）。
  D3D11 与 D3D9 的前端公共层按同一个结果把这一帧报成提交失败或设备丢失；视频处理的 RGA3
  分流（`VideoCoreVpHw.cpp`）提交失败时改由 GPU 绘制，设备丢失时上报设备丢失。
- 拆命令缓冲时，拆分页队列之前删除这个分页队列的记录（拆之后已完成值映射不再可读）；
  这一项的溢出点属于别的栅栏且没有完成时，按上面的次序改记到本设备其余的分页队列项上。
  这是本设备最后一个命令缓冲时，删除本设备的全部记录。
- 拆进程 VM 时（`pan_wddm_kmod.c` 的 `wddm_vm_destroy`），拆 VM 的分页队列之前调
  `pan_wddm_kmod_video_forget_paging_fence`，删除本设备待等表里这个栅栏的记录与溢出点。
  视频命令缓冲可以比 VM 晚拆：D3D12 设备先拆内部逻辑设备（含 VM），后拆设备级的视频命令
  缓冲；不删的话，提交与删已完成记录时会读到已失效的已完成值映射。
- 销毁 kmod 设备时（`wddm_dev_destroy`，在设备内存释放之前），`pan_wddm_kmod_video_dev_paging_destroyed`
  在表锁下删除本设备的分页队列项、待等表记录与溢出点，以及本设备的视频上下文登记。三张表
  按 kmod 设备指针找设备；不删的话，同一进程里分到同一指针的下一个设备会读到已释放的已完成值
  映射，或把旧设备的上下文当成自己的。本设备还有分页队列项或视频上下文时写一行 W 级
  `video: device destroyed with <n> video command buffer paging queue(s) and <n> video context(s) still registered`。
- 视频上下文句柄按设备从 1 起编号（回调传输），同一进程的两个设备会有相同的句柄。
  解码结果读回因此有两个入口：
  - `pan_wddm_kmod_video_dec_result_dev` 取 kmod 设备，与编码、IEP2 的结果读回
    （`pan_wddm_kmod_video_enc_result`、`pan_wddm_kmod_video_iep_result`）同一形态，转义发往这台
    设备，上下文是否属于它由内核核对。持有 kmod 设备的调用方用它，D3D12 视频的解码统计
    （`d3d12_video_aux.c`）即是。设备、出参、上下文句柄或用户序号为空时拒绝、不发转义，写一行
    E 级原因（字段与取值），`*out_nt` 写 0。
  - `pan_wddm_kmod_video_dec_result` 只按上下文句柄找设备，留给不持有 kmod 设备的调用方：表里有
    两个设备登记了同一个句柄时，它拒绝读取、不发转义、不改 `*out_nt`，写一行 E 级
    `video contexts of two devices in this process have this handle, the device cannot be told apart`。
  - 三种结果读回在转义失败或内核按信封拒绝时都回 -1，`*out_nt` 带出转义的 `NTSTATUS` 或信封里的
    状态码（例如内核在上下文的结果环里找不到这个用户序号时的 `STATUS_NOT_FOUND`
    `0xC0000225`，上下文不属于这台设备时的 `STATUS_INVALID_PARAMETER` `0xC000000D`），调用方
    按它写原因。

日志：每个视频上下文计五个数（排上 GPU 等待的提交、退回 CPU 等的提交、CPU 等待超时、
不可用的记录、因分页点没有确认完成而不提交的次数），不逐次写行；拆上下文时写一行 I 级汇总：

```
video: paging waits before video submits on this context: gpu=<n> cpu-fallback=<n> cpu-timeout=<n> unusable-record=<n> not-submitted=<n> (object=video context field=hcontext value=0x<句柄>)
```

GPU 等待失败、GPU 等待发现设备丢失、CPU 等待超时、CPU 等待发现设备丢失、CPU 等待以其它
原因失败、记录不可读、点无从确认而记上设备丢失、本设备记着设备丢失而不提交各写一行 E 级
原因，写出分页栅栏的句柄或点、当前值、对象数与上下文句柄；不提交的行以
`the video job is not submitted` 说明后果。表满而记为溢出点时写一行 W 级
`video: paging point table full, the point is kept on a video paging queue of this device`。
同一原因在第 1、10 次与 100 的倍数次写；记点、建命令缓冲的点、映射的点、映射时再驻留的点
与拆命令缓冲时改记溢出点各用一组计数。建命令缓冲时 CPU 等待超时或失败的原因行以
`the video command buffer is not created` 说明后果。映射失败时另写一行 E 级 `video: map 32-bit refused`，写出分配
句柄、同步对象与两个点；经未登记的同步对象映射时写一行 W 级
`video: map 32-bit through a synchronization object that is not a registered video paging queue`。

每个失败在函数内记录一行原因：对象（video state / video
context / video cmdbuf / video fence）、字段（`escape` / `status` / `NodeOrdinal` /
`DmaBufferPrivateDataSize` / `hAllocation` / `PagingFenceValue` 等）与取值、内核返回的
`NTSTATUS`。设备删除的记账与折算同上面「组状态与失败处理」一节：设备级调用都经
`PAN_WDDM_CALL`，回 `STATUS_DEVICE_REMOVED` 时把设备标成已移除。

#### 验证

本模块没有单独的 `testing.md`，视频提交之前分页同步的单测写在这里。两个程序都在 mesa 的
`src/panfrost/lib/kmod/`，只在 x64 档编与运行，末行 `RESULT PASS`。

- `pan_wddm_kmod_paging_test` 第 20 组：建一个视频命令缓冲与一个视频上下文，用假运行时的
  GPU 等待、CPU 等待回调注入失败，经 `pan_wddm_kmod_video_submit` 核对是否调了
  `SubmitCommand`。分页点取开发板内核日志的分页栅栏序号（待等 22342，已完成 22341）。
  - 就绪：GPU 等待排上后正常提交；GPU 等待失败而 CPU 等到了点也正常提交；点已完成时不等、
    正常提交。
  - 不提交的三种情况：GPU 等待失败后 CPU 等待失败（连续两次，原因行只写一次）、CPU 等待
    到 250 ms 上限仍未到点（回 `-ETIMEDOUT`），以及下面的设备丢失；都核对了 `*out_nt`
    为 0。没有确认完成的点留在表里，GPU 等待恢复后下一次提交仍等它。
  - 记不下的点：用 32 个另造的分页栅栏填满待等表。表里有一条已完成时，新点删掉它后记入；
    没有已完成的记录时新点记为溢出点，不做 CPU 等待，提交时与表里的 32 条分两批 GPU 等
    （32 + 1），读到已完成后清掉。再建一个命令缓冲（两个溢出槽）：同一栅栏的点并入一槽，
    槽里的点完成后换成别的栅栏；两槽都被未完成的栅栏占着时再交一个点，提交回 `-ENODEV`，
    点全部完成、拆掉第二个命令缓冲之后仍回 `-ENODEV`；拆掉最后一个命令缓冲后记号清除，
    重建后正常提交；栅栏没有句柄的点不做 CPU 等待，提交回 `-ENODEV`。
  - 拆 VM 之前删掉它的分页栅栏：表里的记录与溢出点删掉之后，提交不再等它。
  - 32 位视频映射：待等表满时映射的点记为溢出点，映射成功、不做 CPU 等待，提交时第二批
    GPU 等这个点；溢出槽被别的未完成栅栏占着时映射回 -1、地址为 0、不做 CPU 等待，此后
    提交回 `-ENODEV`。经未登记的同步对象映射时 CPU 等待带异步事件：事件置位时映射成功；
    事件不置位时约 250 ms 后映射失败（2 s 内返回）；同步对象为 0 而有分页点时映射失败、
    不等。失败的映射不留登记，同一地址可以再映射。拆上下文的汇总行为 `not-submitted=8`。
  - 建视频命令缓冲时它自身映射的分页点：分页队列登记上时点记进待等表，不做 CPU 等待，下一次
    提交 GPU 等这个点；分页队列没有同步对象时建命令缓冲失败、不等；分页队列表满（再建 63 个
    填满 64 项）时 CPU 等待带异步事件，回调失败或事件不置位（约 250 ms，2 s 内返回）时建
    命令缓冲失败，事件置位时建成。失败时按计数核对回滚：建与拆分页队列、建与销毁分配、
    `Lock2` 与 `Unlock2` 各自配平，出参清零；拆掉填表的命令缓冲后再建，点记进待等表。
- `pan_wddm_kmod_paging_test` 第 21 组：两个设备（各在一台运行时设备上）各建一个视频上下文，
  回调传输给两者的句柄都是 1。按这个句柄读解码结果时拒绝、不发转义；销毁设备 A 之后，同一
  句柄的读取只找到设备 B，发一次转义。
  - 21b：编码与 IEP2 的结果读回在转义成功、信封状态非 0 时回 -1，`*out_nt` 等于信封里的码；
    取值是内核的两种拒绝 `0xC0000225`（结果环里没有这个用户序号）与 `0xC000000D`（上下文不符），
    出参先写成非 0 哨兵，核对确实被改写。
  - 21c：按设备读解码结果（`pan_wddm_kmod_video_dec_result_dev`），两个同号的上下文各发一次转义，
    转义的 `hDevice` 分别是两台运行时设备；假转义不写回结果项，读回按布局不符返回，`*out_nt`
    为 0。设备为空时拒绝、不发转义，`*out_nt` 写 0。
- `pan_wddm_kmod_video_test`：提交私有数据不足 16 字节表头（2 字节、Magic 错）时按字节数
  拒绝，字段为 `PrivateDriverDataSize`、取值 2，不读表头。
- `pan_wddm_kmod_video_test`：`pan_wddm_kmod_video_paging_status` 的全部分支（设备丢失
  记号、记录不可读与等待结果的先后），以及溢出槽的判定 `pan_wddm_kmod_video_paging_slot_fit`
  （同一栅栏并入，空槽或已完成时占用，被别的未完成栅栏占着时放不下）。
- 记录栅栏不可读的情况经公开入口造不出来（记点时已拒绝），由纯判定的用例覆盖。

### 并发与加锁

- 建拆视频上下文、命令缓冲与栅栏都在调用方线程进行；一个设备的视频上下文由上层持有，
  建拆在设备生命期内串行。
- 判定函数（`pan_wddm_kmod_video.h` 与 `pan_wddm_kmod_video_paging.h` 的静态内联）不发
  内核调用、不写日志，可在任意线程调用，单测直接逐值输入。
- 分页队列表、待等表与上下文计数表是进程级的，共用一把锁；锁只包住表的读写与已完成值
  的读取，GPU 与 CPU 等待都在锁外。

