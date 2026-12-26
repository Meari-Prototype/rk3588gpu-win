# 接口与日志

- 文档号：`UMC-KMOD-SUB`。

本文件逐项列出提交层的对外接口、返回值约定与日志行。结构定义的字段含义见 [design.md](design.md) 与[上下文与提交私有数据](../../../kmd/uapi/submit-private-data/README.md)。代码路径相对 `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/`。

## 提交层接口

全部声明在 `pan_wddm_kmod.h`，句柄一律 32 位，不引入 Windows 类型。

| 接口 | 作用 | 备注 |
|---|---|---|
| `pan_wddm_kmod_group_create` | 建组（一次 `CreateContextVirtual`），出参组句柄 | 队列数 1..8（`PAN_WDDM_MAX_GROUP_QUEUES`），超界拒绝，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create` |
| `pan_wddm_kmod_group_destroy` | 拆组（一次 `DestroyContext`），失败只记日志 | 无回滚可做，见 `pan_wddm_kmod_group_destroy` |
| `pan_wddm_kmod_group_submit` | 提交一到八条流（未打开时一次 `SubmitCommand`；打开时每条流一次 `SubmitCommandToHwQueue`） | 流数组元素 `pan_wddm_queue_stream`：子队列号、64 字节对齐的流地址、流字节数、标志，见 `pan_wddm_kmod.h`。打开时进度栅栏值由 `pan_wddm_kmod_hwq_progress_submit` 在取号的同一临界区里给出 |
| `pan_wddm_kmod_group_submit_markers` | 与 `pan_wddm_kmod_group_submit` 相同，另带一次提交的标记数据（`pan_wddm_submit_markers`：日志类型、`RenderCBSequence`、批量标记数组与历史缓冲句柄） | 标记数据为空时与原入口逐字节相同。只有回调传输（D3D 与 D3D12）的提交结构里有标记字段；硬件队列一路与 KMT、dxcore、离线三个传输丢弃标记、仍然提交，写一行原因。见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit_markers` 与 `pan_wddm_markers.h` |
| `pan_wddm_kmod_group_get_state` | 查组状态与致命队列号 | 组按上下文句柄定位，不带句柄的调用内核回无效参数 |
| `pan_wddm_kmod_group_get_state_nt` | 同上，失败时另交回 NTSTATUS | 返回 `-ENOMEM` 时不写日志，由调用方首次写出、此后计数；其余失败仍然写一行。Vulkan 驱动检查队列状态时用它 |
| `pan_wddm_kmod_tiler_heap_create` / `pan_wddm_kmod_tiler_heap_destroy` | 建/拆 tiler heap | 出参为 heap 句柄、heap 上下文 GPU 地址、首块 GPU 地址 |
| `pan_wddm_kmod_group_runtime_handle` | 组句柄换回运行时上下文句柄 | 回调传输与 D3D12 的传输都有；D3D 用户态驱动拿它填呈现回调的上下文字段，D3D12 的翻页呈现同样用它，见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_runtime_handle` |
| `pan_wddm_kmod_group_hw_queue` | 取组的第 0 条硬件队列句柄；只读，不取号 | 未打开、组已拆或没有队列记录、参数无效时回 false。呈现取队列用它，见 [硬件队列的设计](../hwq-native/design.md#UMC-KMOD-HWQ-PRESENT%20呈现) |
| `pan_wddm_kmod_group_hw_queue_present` | 带进度值的呈现：在组的第 0 条硬件队列上按提交的取号规则取号，调用调用方给的呈现函数，系统接受（返回 0）后才把进度值存回计数器 | 取号、呈现与存回在设备 `hwq_lock` 的同一个临界区里，拒绝时计数器不变；呈现函数在锁内被调用，不得再调本设备的提交、栅栏或建拆组函数。未打开、组已拆或没有队列、参数无效时回 false 且不调呈现函数。见 [硬件队列的设计](../hwq-native/design.md#次选呈现的进度值) |
| `pan_wddm_kmod_dev_get_hdevice` | 取设备的 D3DKMT 句柄 | 回调传输的设备恒回 0（句柄在传输上下文里），见 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_dev_get_hdevice` |

- 两条查询都收 D3D12 的回调传输：`pan_wddm_kmod_group_runtime_handle` 按传输表的 `ctx_lookup` 槽查，D3D12 的传输经 `pan_wddm_xport_d3d12_ctx_lookup` 查内嵌回调传输的同一张组句柄表；`pan_wddm_kmod_group_hw_queue` 不按传输分派，硬件队列记录按组号索引，两条回调路线共用一套记录。呈现取两个句柄用它们，见[硬件队列的设计](../hwq-native/design.md#UMC-KMOD-HWQ-PRESENT%20呈现)。

## 传输层函数表

`struct pan_wddm_xport` 收拢本后端的全部内核调用，两个实现：`pan_wddm_xport_kmt`（直接调 `D3DKMT*`）与 `pan_wddm_xport_d3dddi`（经 D3D 运行时回调）。约定见 `pan_wddm_xport.h`：

- 参数结构按 KMT 侧定义，调用方填好、实现透传或逐字段复制；KMT 侧的适配器与设备句柄字段在回调传输下一律忽略，回调首参用传输上下文里的运行时句柄。
- 携带上下文句柄的六个入口（Escape、建组、拆组、提交、GPU 等、GPU 信号）把句柄提成 `uint64_t`：KMT 侧截断到 32 位无损失，回调侧原样传指针宽 `HANDLE`。
- 让出与收回只接受按分配句柄的调用；收回的结果数组只在返回成功时有效。
- 建传输上下文要求十九个回调非空（含建组与提交），让出与收回的五个回调可选，缺了按"不支持"处理、不挡建设备，见 `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_kmod_dev_create_from_rt`。
- 表尾另有 `submit_command_markers`（带标记的提交，可选）。回调传输把 `pan_wddm_submit_markers` 的六个字段填进 `D3DDDICB_SUBMITCOMMAND` 的标记尾部（`MarkerLogType`、`RenderCBSequence`、`BatchedMarkerDataCount`/`pBatchedMarkerData`、`NumHistoryBuffers`/`HistoryBufferArray`）后调 `pfnSubmitCommandCb`；D3D12 的传输转给它的同一实现。KMT、dxcore 与离线三个传输不填：`D3DKMT_SUBMITCOMMAND` 只有历史缓冲的两个字段，没有标记字段 `[SDK: shared/d3dkmthk.h:5212-5213]`。两项共用一份公共字段的填法，不带标记时结构与原来的 `submit_command` 逐字节相同。数组与结构由调用方持有到回调同步返回。

## 返回值与日志

- 返回值约定：`0` 成功；`-ENODEV` 设备删除；`-EACCES` 拒绝；`-ENOMEM` 内核驱动内存不足或内核对象的地址预留区用尽；其余失败 `-1`。失败都已输出日志，见 `pan_wddm_kmod.h` 的返回码定义。唯一的例外是 `pan_wddm_kmod_group_get_state_nt` 返回 `-ENOMEM` 时不写日志，原因见上表。
- 失败日志格式 `<调用> failed (nt=0x<NTSTATUS>)`，`<调用>` 是 `D3DKMTSubmitCommand`、`Escape(TILER_HEAP_CREATE)` 等，Escape 的内层状态失败时是 `Escape(…) inner status`。三个原因单独成行：设备删除 `<调用> failed: device removed (STATUS_DEVICE_REMOVED)`，拒绝 `<调用> failed: access denied`，内存不足 `<调用> failed: the kernel driver is out of memory or of kernel object address space (nt=0x<NTSTATUS>)`。见 `pan_wddm_kmod_submit.c` 的 `submit_nt_ret`。
- 打开时的队列提交失败写成自己的一行（状态码、组句柄、队列句柄、第几条流、进度值、流的地址与字节数），同一原因只写第一次；组记录在提交途中被拆组删掉时另有一行。两行的原文见[硬件队列的接口与日志](../hwq-native/reference.md#UMC-KMOD-HWQ-REF-LOG%20日志行)。
- 带标记的提交丢弃标记数据时写一行原因（`pan_wddm_kmod: marker data dropped: …`），写出对象（`hcontext`）、字段与取值、后果（仍然提交）。同一原因只写第一次全文、之后只计数，设备拆除时按类别写一次总数 `pan_wddm_kmod: marker data dropped on this device: …`。三种丢弃：
  - 标记数据不合格：`log_type` 不是 `NONE` 与 `BATCHED` 之一；`BATCHED` 而 `batch_count` 为 0、`batches` 为空、`history_buffer_count` 与 `batch_count` 不等、`history_buffers` 为空，或某项有低位序号而数组为空；`NONE` 而其余字段不全为 0。
  - 系统打开了硬件调度：硬件队列的提交入口没有标记字段。
  - 传输没有 `submit_command_markers`：日志写出传输名（`kmt`、`dxcore`、`other` 等）。
  三种都不丢 GPU 工作：本次提交仍然发出，只是不带标记。见 `pan_wddm_kmod_submit.c` 的 `group_marker_drop`。
- 回调传输遇到未映射的 `HRESULT` 时输出 `pan_wddm_xport_d3dddi: HRESULT 0x<值> not mapped, reported as STATUS_UNSUCCESSFUL`，原始值只在这一行可见，见 `pan_wddm_xport_d3dddi.c` 的 `rt_hr_to_nt`。
- 已让出 BO 相关的两行：`pan_wddm_kmod: bo=<指针> alloc=0x<句柄> is offered to VidMm and referenced by a batch, its submit will be refused`（挂点）与 `pan_wddm_kmod: submit refused, bo=<指针> alloc=0x<句柄> is offered to VidMm, reclaim it before using it again`（提交拒绝）；同一个原因只写第一次全文，之后只计数，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_note_offered_ref`。让出与收回入口自己的拒绝日志同样按原因计数，见 `pan_wddm_xport_d3dddi.c` 的 `rt_offer_allocations`、`rt_reclaim_allocations`。
