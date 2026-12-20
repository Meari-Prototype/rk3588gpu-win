# 保留资源的参考

上级：[保留资源与平铺布局](README.md)。判定次序、块号空间的换算与各段次序的理由见 [design.md](design.md)。

## 对外函数

全部声明在 `src/panfrost/d3d12/d3d12_reserved.h`。

| 函数 | 调用方 | 说明 |
|---|---|---|
| `d3d12_reserved_create` | `pfnCreateHeapAndResource` 的保留资源分支 | 校验、建稀疏对象、块号空间、绑定目标、映射表、零页与驻留表，挂上待做链表。返回 `S_OK`、`E_INVALIDARG`、`E_OUTOFMEMORY`、`E_FAIL` 或后端的返回码 |
| `d3d12_reserved_destroy` | `pfnDestroyHeapAndResource` 的保留资源分支 | 摘下待做链表、等各队列上销毁前要等的点、拆稀疏对象、减堆计数、放驻留表与零页 |
| `d3d12_reserved_run_pending` | 队列入口（经 `d3d12_queue_run_reserved_pending_locked`） | 先对别的队列未完成的初始化点记录发 GPU 等待（经后端表 `queue_gpu_wait_queue`，本队列的点随之加一），再执行待做链表上的整份绑定，最后写本队列的记录。不在 CPU 上等。调用方持本队列的提交锁 |
| `d3d12_reserved_take_init_points` | 视频执行器（`d3d12_video_exec_init_wait`） | 在 `reserved_lock` 内取出调用方这个上下文未等过的、未完成的初始化点记录，每条（后端队列，点）调一次调用方给的等待（由它在自己的上下文上 GPU 等），摘掉已完成的；调用方的序号随后取当前值。链表仍有资源时写一行原因。不在 CPU 上等 |
| `d3d12_reserved_record_zero_page_clear` | 视频列表的 `pfnWriteBufferImmediate`（命中保留缓冲时） | 层级 2 时在伴随段命令缓冲里、写入之后录屏障、各资源零页的 64 KiB 填 0 与屏障；层级 1 不录 |
| `d3d12_reserved_forget_queue` | `pfnDestroyCommandQueue` | 等指向这条队列的点并摘掉记录；记着这条队列的驻留表改为不指定队列 |
| `d3d12_reserved_device_finish` | `pfnDestroyDevice` | 摘下残留的资源，写一行个数 |
| `d3d12_reserved_residency_mark_locked` | 块映射入口、拆堆 | 映射表改写之后记"表待写"与该由哪条后端队列写；队列为空表示由执行整份重绑的队列写。调用方持 `reserved_lock` 独占 |
| `d3d12_reserved_residency_flush` | 队列入口、块映射入口、拆堆 | 在本队列上写该由本队列写（或不指定队列）的待写驻留表。调用方持本队列的提交锁；没有待写的表时不取锁 |
| `d3d12_reserved_zero_pages_clear` | `pfnExecuteCommandLists` 交出应用的批之后 | 层级 2 时把可写、有 NULL 块的资源的零页填回 0；层级 1 不做 |
| `d3d12_reserved_residency_address` | 视图 | 驻留表的 GPU 地址；不是保留资源时为 0 |
| `d3d12_reserved_is` | 各模块 | 资源对象的 `reserved` 指针非空即为保留资源 |
| `d3d12_reserved_space` | 块映射、块拷贝 | 块号空间；不是保留资源时为 NULL |
| `d3d12_reserved_mip_packing` | `pfnGetMipPacking` | 每切片打包级数与打包块数 |
| `d3d12_reserved_zero_page` | 块映射 | 零页的 PanVK 内存对象，偏移恒为 0 |
| `d3d12_reserved_object` | 资源模块、块映射 | 稀疏对象与种类（缓冲或图像） |
| `d3d12_reserved_mappings` | 块映射 | 映射表与块数；读用 `reserved_lock` 共享锁，改写用独占锁 |
| `d3d12_reserved_target` | 块映射 | 一块的绑定目标 |
| `d3d12_reserved_note_bind`、`_locked` | 块映射 | 记下一批绑定的（后端队列，完成点），销毁时等它。每条后端队列一项，同一队列只留最大的点，不覆盖别的队列尚未完成的点 |
| `d3d12_reserved_rebind_later_locked` | 拆堆（借不到队列或绑回出错时） | 已绑过的资源重新挂上待做链表；已在链表上的不重挂；正在销毁的不挂。返回真表示资源在链表上 |
| `d3d12_reserved_tiled_tier` | 本模块、格式位与零页清零 | 本设备的层级：与 `pfnGetCaps` 同一判定（`d3d12_tile_tier_verdict`），适配器的回答与按后端稀疏特性重判的结果取小，在每台设备上第一次读时定下，此后不再重判 |
| `d3d12_reserved_format_tiled` | 格式支持入口 | 能否报告 `D3D12DDI_FORMAT_SUPPORT_TILED` |
| `d3d12_reserved_tiled_quality_levels` | 质量档入口 | 平铺资源的质量档 |

队列一侧的包装实现在 `d3d12_queue.c`（队列对象对外不透明），声明在 `d3d12_reserved.h`：

| 函数 | 说明 |
|---|---|
| `d3d12_queue_run_reserved_pending_locked` | 以本队列的后端队列、最后一个信号点与已处理到的记录序号（队列对象的 `reserved_init_seen`）调 `d3d12_reserved_run_pending`，完成点写回队列。视频上下文组的队列不执行绑定，在伴随队列的上下文上 GPU 等初始化点（`d3d12_video_exec_init_wait`）。队列为空或没有建出时写原因，返回 `E_INVALIDARG` |
| `d3d12_queue_last_point_locked` | 本队列最后一个信号点（没有提交过时为 0） |
| `d3d12_queue_note_point_locked` | 页表更新的完成点写回队列，只增不减 |
| `d3d12_queue_borrow_any`、`d3d12_queue_return_borrowed` | 拆堆时借一条 3D、计算或复制队列，持队列链表共享锁与提交锁 |
| `d3d12_queue_internal_begin_locked` | 从本队列自己的命令池取一张驱动命令缓冲并开始录制；池在第一次用时建，复用 GPU 已执行完的那张。视频上下文组的队列返回 `E_INVALIDARG`，后端缺入口时逐项写出缺的入口并返回 `E_FAIL` |
| `d3d12_queue_internal_submit_locked` | 结束录制，经后端表的 `queue_submit` 交出（与 `pfnExecuteCommandLists` 同一条提交路径），完成点写回本队列 |
| `d3d12_queue_internal_cancel_locked` | 录制中途失败时结束录制、不交出，命令缓冲留给下一次复用 |

驱动命令的池在拆队列时、后端拆队列（等空闲）之后拆；等待超时时留下不拆，写一行原因。

## 结构

### struct d3d12_reserved_target

| 字段 | 内容 |
|---|---|
| `is_image` | 真：图像区域；假：不透明区间（缓冲块与 mip 尾内的块） |
| `mip_level`、`array_layer` | 图像区域的 mip 级与切片 |
| `offset_x`、`offset_y` | 图像区域的像素起点 |
| `width`、`height` | 图像区域的宽高，右下缘裁到 mip 尺寸 |
| `resource_offset`、`size` | 不透明区间在资源里的字节偏移与长度 |

### struct d3d12_reserved_mapping

| 字段 | 内容 |
|---|---|
| `heap` | 映射到的堆；NULL 表示 NULL 映射，页表指向本资源的零页 |
| `heap_tile` | 堆内块号；NULL 映射时为 0 |

映射表建立时全为 NULL，每次改写都同步加减堆的反向计数（`d3d12_heap_tiles_add`、`d3d12_heap_tiles_remove`）。

### 设备上的字段

全部在 `struct d3d12_device`（`d3d12_device.h`），除 `reserved_tier_cache` 外都在 `reserved_lock` 内改写；几个计数由队列入口先无锁读：

| 字段 | 内容 |
|---|---|
| `reserved_all_head` | 全部已建成、尚未销毁的保留资源 |
| `reserved_init_head` | 待做的整份绑定的链表头 |
| `reserved_init_busy` | 链表上的个数加初始化点记录的条数；为 0 时队列入口不取锁 |
| `reserved_init_records`、`reserved_init_count`、`reserved_init_capacity` | 初始化点的记录：执行过整份绑定、点尚未确认完成的每条后端队列一条（`struct d3d12_reserved_init_record`：队列、点、序号）。确认完成或拆那条队列时摘掉，拆设备时释放数组 |
| `reserved_init_serial` | 记录的序号计数，每写一次记录加一。队列对象的 `reserved_init_seen` 记本队列已处理到的序号，序号不大于它的记录不再重发等待 |
| `reserved_residency_dirty` | 驻留表待写的资源个数；为 0 时 `d3d12_reserved_residency_flush` 不取锁 |
| `reserved_writable` | 带渲染目标、深度模板或无序访问标志的保留资源个数；为 0 时零页清零不取锁 |
| `reserved_tier_cache` | 提交路径用的层级加 1，0 表示尚未读；原子读写，不取锁 |

锁次序：设备的队列链表锁 → 本队列的提交锁 → `reserved_lock` → 堆的块映射锁。

## 后端表的稀疏一节

后端表（`struct d3d12_device_backend`）的九项，实现在 `d3d12_tile_panvk.c`，转交 PanVK 一侧 `panvk_d3d12_sparse.c` 的同名入口。

| 项 | 说明 |
|---|---|
| `sparse_buffer_create` | 建稀疏缓冲：用途位 `0x23`（传输两个方向与存储缓冲），大小按 64 KiB 向上取整；交回 GPU 地址与块数 |
| `sparse_buffer_destroy` | 拆稀疏缓冲，整段释放预留 |
| `sparse_image_create` | 建二维、单采样、最优 tiling、不挂修饰符的稀疏驻留图像，两个稀疏位由 PanVK 一侧加上；交回 GPU 地址 |
| `sparse_image_destroy` | 拆稀疏图像，整段释放预留 |
| `sparse_image_layout` | 块粒度、是否标准形状、是否共用一段尾、尾的起点级、大小、偏移与层距 |
| `sparse_format_props` | 一个格式、采样数与用途能否建稀疏图像，块粒度 |
| `sparse_features` | `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D`、标准二维块形状、`sparseResidency4Samples`、`filterMinmaxSingleComponentFormats` |
| `sparse_bind` | 一批不透明区间与图像区域绑定，排在给定队列的同步点之后，交回完成点 |
| `sparse_bind_repeat` | 把一段区间重复绑到同一块内存（前端的保留资源与块映射不调用它） |

`d3d12_tile_panvk.c` 对空队列写原因并返回 `E_INVALIDARG`，不交给 PanVK：D3D12 传输上的 kmod 设备没有设备稀疏上下文。原因行的前缀取批里的入口名（`what`）。

PanVK 一侧给了队列就给同步点，点为 0 也给。绑定成功后，或失败而已排出一部分时，把队列的下一个信号点推进到（已排出部分的）完成点（`panvk_d3d12_internal_queue_note_sparse_done`）。

## 后端表的跨队列 GPU 等待

`queue_gpu_wait_queue(dev, queue, other, point, inout_point)`，实现在 `d3d12_device_panvk.c` 的 `d3d12_panvk_queue_gpu_wait_queue`：

1. 在 `queue` 的内核上下文上 GPU 等 `other` 的完成时间线到达 `point`（`pan_wddm_fence_wait_from_gpu`）。
2. 在同一上下文上 GPU 信号 `queue` 自己的完成时间线到 `*inout_point + 1`（`pan_wddm_fence_signal_from_gpu`），把 PanVK 队列的下一个信号点推进到它，`*inout_point` 加一。

`point` 为 0 或 `other` 已到 `point` 时不发等待与信号，回 `S_OK`。参数为空或两条队列相同回 `E_INVALIDARG`；取不到内核上下文或完成时间线回 `E_FAIL`；等待或信号发不出去时设备已移除回 `DXGI_ERROR_DEVICE_REMOVED`，其余 `E_FAIL`。监视栅栏的取法与 `panvk_d3d12_sparse.c` 的 `sparse_queue_sync_point` 相同。

## 开关

| 环境变量 | 取值 | 作用 |
|---|---|---|
| `RK_D3D12_TILED_TIER` | 未设、`3` | 不截断：本设备的层级等于判定 |
| | `0` | 层级 0：保留资源的建立拒绝，`TILED` 位不报告 |
| | `1`、`2` | 层级截到这一档：打包起点与数组限制按该层级的规则 |
| | 其余 | 按 0；原因由 `pfnGetCaps` 的同一开关写出 |

开关只向下截断，不能使层级高于判定。判定的条件与次序见[层级 2 语义的设计](../tier2/design.md)的"层级判定"；`pfnGetCaps` 的 `TiledResourcesTier` 取同一判定，见[加载与设备的能力回答](../../loading/caps/README.md)。

## 日志行

| 场合 | 行（开头部分） |
|---|---|
| 建成 | `pfnCreateHeapAndResource: reserved <buffer\|texture> <资源> created: Width=… Height=… MipLevels=… Format=… Flags=…, <n> tile(s), <m> packed mip(s) with <k> tile(s) per slice, GPU address=…, zero page … (bound at the next queue entry), residency table at 0x…` |
| 层级为 0 | `pfnCreateHeapAndResource: reserved resource … rejected: … the tiled resources tier is 0 on this device (the tier verdict, see the TiledResourcesTier line of pfnGetCaps, or RK_D3D12_TILED_TIER=0), return E_INVALIDARG (0x80070057)` |
| 后端缺稀疏一节 | `… rejected: ResourceType=… Layout=…: the backend table has no sparse section` |
| 缓冲布局 | `pfnCreateHeapAndResource: reserved buffer … rejected: Layout=…: a reserved buffer must use D3D12DDI_TL_ROW_MAJOR …` |
| 纹理布局 | `pfnCreateHeapAndResource: reserved texture … rejected: Layout=…: a reserved 2D texture must use D3D12DDI_TL_64KB_TILE_UNDEFINED_SWIZZLE …` |
| 维度 | `… rejected: ResourceType=…: only buffers and 2D textures can be reserved resources, and volume tiled resources need the standard 3D tile shapes; …` |
| 标志 | `… rejected: Flags=…: video, protected content and acceleration structure flags are not allowed on reserved resources …` |
| 块形状 | `… rejected: <字段>=<值> (<原因>); ResourceType=… Format=… SampleDesc.Count=…` |
| 采样数 | `pfnCreateHeapAndResource: reserved texture … rejected: … SampleDesc.Count=…: sparse 2D images are single-sampled` |
| 稀疏格式 | `… rejected: Format=… MipLevels=…: <原因>`；原因是 `the backend does not accept the format for sparse images`、`the sparse block shape is not the standard 2D block shape`、`the sparse block shape differs from the standard block shape` 等 |
| 数组与打包级 | `pfnCreateHeapAndResource: reserved texture … rejected: DepthOrArraySize=… with <n> packed mip level(s) (MipLevels=…, first packed level …, Width=… Height=…, tile …x…) at tiled resources tier …: <tier 1 does not allow an array size larger than 1 when any mip level is not a multiple of the standard tile size\|tier 2 does not allow an array size larger than 1 when any mip level is less than the standard tile size in any dimension>, return E_INVALIDARG (0x80070057)` |
| 稀疏对象建立 | `… sparse buffer create failed (HRESULT …)`、`… sparse image create failed (HRESULT …)`、`… sparse image layout query failed (HRESULT …)` |
| mip 尾 | `the backend mip tail starts at level …, beyond the mip chain`、`the backend reports no mip tail level … but a tail size of …`、`the backend mip tail starts at level … but has size 0`、`the backend shares one mip tail across the array layers …`、`the backend mip tail does not match the rule: …; tail first lod=…, tail offset=…, tail size=…, rule first packed lod=…, rule offset=…, rule size=…`、`the mip tail (0x… bytes, 0x… standard) has no packed bytes` |
| 零页 | `… rejected: the 64 KiB zero page was not created (HRESULT …)` |
| 驻留表建立 | `<入口>: reserved resource …: the residency table is not created: …`、`… the residency table (<h> header byte(s) and <n> tile byte(s)) was not created (HRESULT …)`、`… the residency table GPU address 0x… is not aligned to … bytes, …`、`… the residency table GPU address 0x… is not below 0x…, …` |
| 驻留表写入（第一次） | `<入口>: queue …: <n> reserved resource(s): residency table bytes written after the page table update, submitted at point …` |
| 零页清零（第一次） | `<入口>: queue …: <n> reserved resource(s): 64 KiB zero page filled with 0 after the batch, submitted at point …` |
| 驱动命令失败 | `<入口>: queue …: the driver commands that <write the residency tables of reserved resources\|clear the zero pages of writable reserved resources> failed (HRESULT …)<, the tables stay pending and are written at the next queue entry>` |
| 驱动命令缓冲 | `<入口>: queue …: no driver command buffer: the queue is <not created\|a video context group queue\|already recording a driver command buffer>, return E_INVALIDARG (0x80070057)`、`… no driver command buffer: missing <缺的入口…>, return E_FAIL (0x80004005)` |
| 点的记录 | `reserved resource …: no host memory for <n> completion point record(s); point … of queue … replaces point … of queue …, which is no longer waited before the resource is released` |
| 整份绑定执行 | `<入口>: queue …: <n> reserved resource(s) bound to their zero pages after point …, done at point … (<k> of them rebound by their mapping tables because a heap they mapped was destroyed)` |
| 整份绑定失败 | `<入口>: reserved resource …: binding <i> image region(s) and <o> opaque range(s) to … (zero page) and the mapped heaps on queue … after point … failed (HRESULT …)` |
| 跨队列 GPU 等待（第一次） | `<入口>: queue … waits on the GPU for the zero-page binding point … of queue …, its own point goes from … to …` |
| 跨队列 GPU 等待失败 | `<入口>: queue …: the GPU wait for the zero-page binding point … of queue … could not be issued (HRESULT …), this entry does not submit`；后端一侧另写 `queue GPU wait refused: …` 或 `queue GPU wait failed: …`（两条队列、内核上下文、栅栏、点与返回码） |
| 记录写不出 | `<入口>: queue …: no host memory for the zero-page binding point record (<n> record(s) in use), the pending bindings of reserved resources wait for the next entry, return E_OUTOFMEMORY (0x8007000e)` |
| 视频队列的 GPU 等待（第一次） | `<入口>: <video_decode\|video_encode\|video_process> queue … waits on the GPU on the <MAIN\|COMPANION> context for the zero-page binding point … of queue …` |
| 视频队列的 GPU 等待失败 | `<入口>: <类型> queue …: the GPU wait on the <角色> context (group …) for the zero-page binding point … of queue … could not be issued (HRESULT …), this batch is not submitted`；后端一侧另写 `video group GPU wait on a queue refused: …` 或 `video group GPU wait on a queue failed: …`（角色、内核上下文、队列、栅栏、点与返回码）；点查询失败写 `<入口>: reading the zero-page binding point … of queue … failed (HRESULT …), this video batch is not submitted` |
| 视频队列 | `<入口>: a video queue does not run the pending zero-page bindings of reserved resources (decode and encode queue points are segment numbers; a video process queue's points cover only its companion queue work, not its hardware segments, and it has no driver command buffers); they wait for a 3D, compute or copy queue, …` |
| 视频列表的零页清零失败 | `pfnWriteBufferImmediate: the zero-page clear after the write(s) to <n> reserved buffer(s) is not recorded: HRESULT …`（列表进入出错态）；保留资源一侧另写缺的后端入口、零页没有缓冲或填充失败的一行 |
| 销毁 | `pfnDestroyHeapAndResource: reserved resource … destroyed (<its zero-page binding was still pending\|after its last binding point>; the sparse object was released before the zero page)` |
| 销毁时等待超时 | `pfnDestroyHeapAndResource: reserved resource …: bind point … of queue … is not completed after 10000 ms, the resource is released anyway` |
| 拆队列 | `pfnDestroyCommandQueue: queue …: <n> reserved resource completion point record(s) up to point … cleared before the queue is released` |
| 拆设备 | `pfnDestroyDevice: device …: <n> reserved resource(s) still alive, <k> of them were still waiting for their zero-page binding; …` |
| `pfnGetMipPacking` | `pfnGetMipPacking: resource …: reserved resource, NumPackedMips=… NumTilesForPackedMips=… (per slice)` |
| 质量档 | `pfnCheckMultisampleQualityLevels: format … samples 4 flags … -> 0: PanVK reports sparseResidency4Samples=false, a 4x sparse image cannot be created` |

拒绝行按"同一原因只写第一次，此后计数"登记，去重键按原因区分：采样数、稀疏格式、mip 尾四种、打包区与数组限制各用一个键，原因行写出对象、字段与取值。`pfnExecuteCommandLists` 在整份绑定失败时另写一行 `the pending zero-page bindings of reserved resources failed (HRESULT …), <n> command buffer(s) are not submitted, <reporting|reported> … via pfnSetErrorCb`。

PanVK 一侧的拒绝行以 `panvk_d3d12: sparse …` 开头，写出对象、字段与取值。
