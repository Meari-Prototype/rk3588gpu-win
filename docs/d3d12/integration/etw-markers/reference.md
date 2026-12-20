# ETW 与标记的参考

本文件写注册与属主的接口、属主与用途的取值、1071 与 `pfnSetMarker` 的回答、后端表与 PanVK 一侧的签名，以及日志行。流程与取舍见 [design.md](design.md)，系统规则见 [platform.md](platform.md)。

## 注册与注销

| 接口 | 参数与返回值 | 说明 |
|---|---|---|
| `pan_wddm_umdetw_register` | 无参数，无返回值 | 注册计数加一；从 0 到 1 时 `EventRegister` |
| `pan_wddm_umdetw_unregister` | 无参数，无返回值 | 注册计数减一；从 1 到 0 时 `EventUnregister`；多余的调用写一行日志，不减少计数 |
| `pan_wddm_umdetw_register_count` | 返回当前计数 | 调用方据此判断这一次是不是第一次注册 |

- 声明与实现在 mesa 的 `src/panfrost/lib/kmod/pan_wddm_umdetw.h` 与 `pan_wddm_umdetw.c`。头是纯 C 头，不引 Vulkan 与 kmod 的私有结构。
- 前端在 `OpenAdapter12` 的最后一步调 `register`，在适配器对象的最后一个引用释放之前调 `unregister`。

## 属主与放置记录

| 接口 | 签名 | 说明 |
|---|---|---|
| 设备后端表的 `memory_set_log_owner` | `void (*)(struct d3d12_device *dev, void *memory, uint64_t owner)` | 把内存对象背后 BO 的属主改成 `owner`；0 表示不再是哪个对象。表项为空时前端不动作 |
| PanVK 一侧的 `panvk_d3d12_internal_memory_set_log_owner` | `void panvk_d3d12_internal_memory_set_log_owner(struct panvk_device *device, VkDeviceMemory memory, uint64_t owner)` | 取内存对象的 BO 调 `pan_wddm_kmod_bo_set_owner`；设备或内存对象为空、内存对象没有 BO 时写一行原因，不动作 |
| `pan_wddm_kmod_bo_set_owner` | `void pan_wddm_kmod_bo_set_owner(struct pan_kmod_dev *dev, struct pan_kmod_bo *bo, uint64_t h_d3d, bool renamed)` | 属主、`Usage` 与 `Semantic` 有变化时打旧值的解除与新值的映射；没有变化不出事件。D3D12 一律传 `renamed=false` |
| `pan_wddm_umdetw_map` | `void pan_wddm_umdetw_map(struct pan_wddm_umdetw_rec *rec, uint64_t h_d3d, uint64_t h_dxg, uint64_t offset, uint64_t size, uint32_t usage, uint32_t semantic)` | 新建映射；放置资源用它挂 `Packed` 记录。同一条记录再调会触发断言 |
| `pan_wddm_umdetw_unmap` | `void pan_wddm_umdetw_unmap(struct pan_wddm_umdetw_rec *rec)` | 按记录里的值打解除，再从表里摘掉；没登记时不动作 |
| `pan_wddm_umdetw_rec_init` | `void pan_wddm_umdetw_rec_init(struct pan_wddm_umdetw_rec *rec)` | 清零成未登记状态；嵌进资源对象时先调它 |

- `memory_set_log_owner` 只改属主，不改 `Usage`、`Offset` 与 `Size`。
- 属主非 0 时 `Semantic` 恒 0；属主为 0 时 `Semantic` 按 BO 的标签取。标签与取值的对照见"用途"一节。

## 属主与用途的取值

| 名称 | 值 | 用于 |
|---|---|---|
| `PAN_UMDETW_USAGE_PACKED` | `0x1` | 放置资源：资源打包进堆的一块分配 |
| `PAN_UMDETW_USAGE_RENAMED` | `0x2` | D3D 资源重命名出来的新实例；D3D12 不置 |
| `PAN_UMDETW_SEMANTIC_NONE` | 0 | 有属主的资源；内部分配若属主为 0 则不使用 0 |
| `PAN_UMDETW_SEMANTIC_BO_CACHE` | 5 | BO 缓存（驱动的内部分配） |
| `PAN_UMDETW_SEMANTIC_TILER_HEAP` | 6 | tiler 堆 |
| `PAN_UMDETW_SEMANTIC_INTERNAL_OTHER` | 7 | 其它内部（池、临时 BO） |
| `PAN_UMDETW_SEMANTIC_RESOURCE_UNOWNED` | 8 | 资源尚未设属主 |

- 5～`0xFFFF` 是驱动自定的范围，0～4 是系统定义值（资源、DMA 缓冲、上传暂存、只下载暂存、上下文保存区）。
- 属主为 0 的分配在 `Semantic` 里写用途，读者据此区分内部分配的种类。

## 标记能力与 `pfnSetMarker`

| 项 | 取值 | 说明 |
|---|---|---|
| `D3D12DDICAPS_TYPE_0073_SUPPORT_BATCHED_MARKERS` | 1071 | 能力类型号 [SDK: um/d3d12umddi.h] |
| 回答 | `BOOL`，4 字节；`SupportedBatchedMarkers=TRUE` 或 `FALSE` | 取 `d3d12_caps_batched_markers`：开关 `RK_D3D12_MARKERS` 打开且内核 VERSION 载荷置历史缓冲能力位时为 `TRUE`，否则 `FALSE`（[loading/caps 的设计](../../loading/caps/design.md)的"等级上限"一节）。`DataSize` 不是 4 时按大小规则回 `E_INVALIDARG`，与改动前相同。命令列表的建资源、`pfnSetMarker` 与提交一侧的带标记路径都按这一结论走 |
| `pfnSetMarker` | `void (APIENTRY *)(D3D12DDI_HCOMMANDLIST, UINT64)` | 命令列表表下标 49；`UINT64` 的低 32 位是 API 序号，高 32 位是 `FirstAPISequenceNumberHigh` [SDK: um/d3d12umddi.h:1883]。本次录制记标记的列表记下低位并写时间戳；否则写一行后忽略 |
| `CommandListFlags` | `ENABLE_MARKERS` 0x1、`ENABLE_FULLPIPELINE_MARKERS` 0x2 | 运行时在建列表与复位时给出；只有 0x1 参与判定，只带 0x2 按不带标记处理 [SDK: um/d3d12umddi.h:790-794] |
| `D3DDDI_BATCHEDMARKERDATA` | `hRTCommandListHandle`、`FirstAPISequenceNumberHigh`、低 32 位数组 | 批量标记模式每个列表一项 |
| `HistoryBuffer` 标志 | `RKG_ALLOC_PRIV_F_HISTORY_BUFFER` `0x0040` | 历史缓冲的内嵌堆按这个私有标志报告给内核；内核据此置 `HistoryBuffer` 与 `CpuVisible`、段集合 `0x1` 并并入 `F_UNCACHED`（`driver/rk3588gpu_wddm.h` 的 `RKG_ALLOC_PRIV_F_*`） |
| 时间戳下标 | 1024 个：0 开始、1 结束、2 起依次是标记 | 一张列表一次录制最多记 1022 个标记；超出的只计数并写一行原因 |
| 历史缓冲大小 | `16 + 8 × 1024 = 8208` 字节 | 头 16 字节（`RenderCbSequence`、`NumTimestamps`、`PrivateDataSize`、`Reserved`）；内嵌堆按 64 KiB 取整，实际分配 65536 字节 |
| 建失败的重试间隔 | 1000 ms | `RK_D3D12_MARKERS` 为开但系统没有会话时建分配失败，设备进入"不可用"并在 1000 ms 后重试；期间录制的列表只计数标记 |
| 驻留次数 | 2 | 内嵌堆由 kmod 第一次映射时驻留一次，前端另经核心层的驻留回调驻留一次；dxgmms2 的 `VidMmValidateHistoryBuffers` 要求不小于 2 |

- 列表一侧的纯函数与状态在 `src/panfrost/d3d12/d3d12_marker.h`，资源与计数在 `d3d12_marker.c`：
  - `d3d12_marker_record(状态, UINT64)` 回"记下（下标 2 + 已记个数）/ 已满 / 高位不同"，第一个标记定下高 32 位；
  - `d3d12_marker_retry_due(现在, 不可用截止)` 回是否已到重试时刻（相等算到）；
  - `d3d12_marker_header(RenderCbSequence, 标记数, 16 字节输出)` 写出历史缓冲头；
  - `d3d12_marker_now_ms` 取时钟，单测经 `d3d12_marker_set_clock_for_test` 换掉。
- 列表对象只持 `struct d3d12_marker_list_state *`：第一次带 `ENABLE_MARKERS` 进入录制时分配，里面是查询池、缓冲、映射、分配句柄、驻留位与本次录制的计数、低位数组（1022 个 `UINT32`）。提交一侧经 `d3d12_cmd_list_marker_view(const struct d3d12_cmd_list *, struct d3d12_cmd_list_marker_view *)` 取运行时命令列表句柄、高位、个数、低位数组、分配句柄、映射与"本次录制带历史缓冲"。
- 内嵌堆经核心层的 `pfnAllocateCb` 建（`hResource` 为空），前端不调 `pfnCreateHeapAndResource`。驻留经核心层的 D3DDDI 回调（`pfnCreatePagingQueueCb` 建一个驱动自有分页队列、`pfnMakeResidentCb` 带 `MustSucceed`），参考实现见 `ext-src/graphics-driver-samples/compute-only-sample/cosumd12` 的 `CosUmd12Heap.cpp` 与 `CosUmd12Device.cpp`；驱逐经 `pfnEvictCb`（不收分页队列）。
- 历史缓冲的布局、分配标志与时间戳取值见[历史缓冲的布局与分配](../../../kmd/diagnostics/perf-data/reference.md)。

## 提交一侧的接口

| 接口 | 签名 | 说明 |
|---|---|---|
| 设备后端表的 `queue_submit_markers` | `HRESULT (*)(struct d3d12_device *dev, void *queue, void *const *init_query_pools, uint32_t init_query_pool_count, void *const *cmdbufs, uint32_t count, const struct pan_wddm_submit_markers *markers, uint64_t *out_point)` | 入参与 `queue_submit` 相同，另带标记数据；`markers` 为空时与 `queue_submit` 逐字节相同。实现在 `d3d12_queue_panvk.c`，转 `panvk_d3d12_internal_queue_submit_markers` |
| `struct pan_wddm_submit_markers` | `log_type`、`render_cb_sequence`、`batch_count`、`batches`、`history_buffer_count`、`history_buffers` | 定义在 `src/panfrost/lib/kmod/pan_wddm_markers.h`，字段同 `D3DDDICB_SUBMITCOMMAND` 的标记尾部；批量模式 `log_type` 取 `PAN_WDDM_MARKER_LOG_BATCHED`（3）。数组与结构由前端在队列的提交锁内建，`pfnSubmitCommandCb` 同步返回前有效 |
| `struct pan_wddm_batched_marker` | `rt_command_list`、`apiseq_high`、`apiseq_low_count`、`apiseq_low` | 一项对应一张列表与一块历史缓冲；`rt_command_list` 取建列表时运行时的 `D3D12DDI_HRTCOMMANDLIST` |
| `d3d12_marker_next_render_cb_sequence` | `UINT32 d3d12_marker_next_render_cb_sequence(struct d3d12_device *dev)` | 每台设备一个计数，从 1 起、每次带标记的提交取一个、回绕跳过 0；同一个值写进本次每块历史缓冲的 `RenderCbSequence` 与提交数据。计数在 `struct d3d12_marker_device` 里，原子比较交换 |
| `d3d12_marker_header` | `void d3d12_marker_header(uint32_t render_cb_sequence, uint32_t marker_count, unsigned char out[16])` | 提交前写进历史缓冲的 CPU 映射：四字 `RenderCbSequence`、`NumTimestamps`（2 + 标记数）、`PrivateDataSize` 0、`Reserved` 0 |
| `d3d12_cmd_list_marker_view` | `bool d3d12_cmd_list_marker_view(const struct d3d12_cmd_list *list, struct d3d12_cmd_list_marker_view *out)` | 提交一侧按它取运行时命令列表句柄、第一个标记的高 32 位、标记数、低位数组、历史缓冲的分配句柄与映射指针、本次录制是否带历史缓冲 |

- 收集只取本次调用里带历史缓冲、且第一次出现的 DIRECT 列表；同一张列表出现两次只算一项。一项也没有时调原来的 `queue_submit`；视频处理队列的硬件段一路丢弃标记、照原样提交（各写一行原因，只写第一次）。
- 标记数据只挂在这次提交的最后一个提交包上（`queue_submit_markers` 不会拆分标记数据；分包与挂包在 PanVK 一侧）。
- `RK_D3D12_MARKERS=0`、列表不带 `ENABLE_MARKERS` 或没有历史缓冲时，提交走原来的 `queue_submit`，`D3DDDICB_SUBMITCOMMAND` 的标记尾部全 0（模块文档 [design.md](design.md) 的"提交一侧"）。

## 运行时给 `ENABLE_MARKERS` 的条件

运行时在建设备时查询 1071（`D3D12DDICAPS_TYPE_0073_SUPPORT_BATCHED_MARKERS`，`DataSize` 4）。查询成功且回答非 0 时，运行时把设备对象上的“批量标记”字节置 1；回答为 0 或查询失败时保持 0。这一位只由驱动对 1071 的回答决定，与 ETW 会话打开的提供程序、关键字无关。置 1 之后，运行时的提交路径读这一位：为 1 时采用驱动按批量标记提交的一路，为 0 时采用运行时的后备路径。

- 依据：开发板上 `D3D12Core.dll` 的反汇编（建设备时查询 1071，回答非 0 时写这个字节；ARM64EC 视图含同型代码）；读这一位的提交路径有四处，写法都是"非 0 则跳过运行时的后备循环"。
- 同一函数里相邻的 1069（`EXECUTECOMMANDLISTS_PARALLELISM`）决定设备对象上的另一个字节。
- 判读：1071 回答为假时运行时不建带 `ENABLE_MARKERS` 的列表，`pfnSetMarker` 也不会被调用；开发板实测开不开 WPR 两次都是 `flags 0x0`（[testing.md](testing.md) 的验证记录）。答案现在按判定给出：`RK_D3D12_MARKERS=0` 或内核没有历史缓冲能力位时为假，其余为真。为真之后运行时才会建带 `ENABLE_MARKERS` 的列表，标记与提交一侧的路径随之在开发板上走得到（判据见 [testing.md](testing.md) 的"上板时要核对的项"）。
- 以上是静态反汇编，未上板。

## 日志行

程序输出的字符串用英文。

| 日志行（原文） | 含义 | 频次 |
|---|---|---|
| `OpenAdapter12: allocation logging provider Microsoft-Windows-D3DUmdLogging registered (register count %u)` | 本进程第一次注册 provider | 每进程一次 |
| `adapter %p: allocation logging provider Microsoft-Windows-D3DUmdLogging unregistered (register count %u)` | 最后一个适配器对象释放时注销 | 详细开关打开时，每个适配器对象一次 |
| `pfnGetCaps: Type=1071 DataSize=<字节数> answer=SupportedBatchedMarkers=<TRUE/FALSE>` | 批量标记能力的回答（判定见 [loading/caps](../../loading/caps/design.md)） | 第一次，之后只在详细开关下写 |
| `pfnSetMarker: command list %p: marker 0x%llx ignored` | 本次录制不记标记（判定为关、列表不带 `ENABLE_MARKERS`），标记收下后忽略 | 每进程第一次；之后只在详细开关下写 |
| `markers: command list %p: history buffer created: allocation 0x%x, %u timestamp slots` | 一张带 `ENABLE_MARKERS` 的列表建成了自己的历史缓冲 | 第一次写关键行，之后只在详细开关下写 |
| `markers: device %p: history buffer unavailable: %s failed 0x%08x, retry after %u ms` | 建历史缓冲的某一步失败（步名、返回码），设备进入"不可用"，到时刻前不再尝试 | 第一次，之后只计数 |
| `markers: command list %p: marker 0x%llx dropped: %u markers already recorded, capacity %u` | 一张列表本次录制的标记已到 1022 个，之后只计数 | 每张列表第一次 |
| `markers: command list %p: marker 0x%llx dropped: its high 0x%08x differs from 0x%08x recorded first` | 同一张列表里标记的高 32 位与第一个不同，这个与之后的只计数 | 每张列表第一次 |
| `markers: queue %p: submit RenderCBSequence %u: %u command list(s), %u history buffer(s), %u marker(s)` | 一次带标记的提交：序号、带历史缓冲的列表数（与历史缓冲数相同）、标记总数 | 第一次写关键行，之后只在详细开关下写 |
| `markers: queue %p: the backend table has no queue_submit_markers entry, the %u command list(s) with a history buffer are submitted without the marker data` | 后端表没有带标记的提交项，退回原来的 `queue_submit` | 第一次，之后只计数 |
| `markers: queue %p: %u command list(s) carry a history buffer, the video hardware segment path submits without the marker data` | 视频处理队列的硬件段一路丢弃标记、照原样提交 | 第一次，之后只计数 |
| `markers: %u command list(s) carry a history buffer but there is no host memory for the marker data (%llu bytes); the batch is submitted without the marker data` | 标记数据的数组取不到主机内存，退回原来的提交 | 第一次，之后只计数 |
| `panvk_d3d12: setting the allocation log owner rejected: device is %s, memory is 0x%<十六进制>, owner 0x%<十六进制>` | 设备或内存对象为空 | 第一次 |
| `panvk_d3d12: setting the allocation log owner rejected: memory is 0x%<十六进制> owner 0x%<十六进制>: the memory object has no BO` | 内存对象没有 BO | 第一次 |

- 设备后端表的两项在 `src/panfrost/d3d12/d3d12_device_panvk.c` 的 `d3d12_device_backend_panvk` 里填写：`memory_set_log_owner` 与 `pipeline_describe`（后者见[抓帧与回放的参考](../capture-replay/reference.md)）。
