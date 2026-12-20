# 内核缓冲与 tiler 堆的接口

tiler 堆的用户态入口是两个渲染级 Escape；内核缓冲的占用从设备信息查询。内核 BO 的创建和销毁只在驱动内部调用。

## tiler 堆的 Escape

两个码都是渲染级、Level 0、参数结构就地传入传出。

| 码 | 名称 | 入参 | 出参 |
|---|---|---|---|
| `0xC0B` | `PANTHOR_TILER_HEAP_CREATE` | `struct rkgpu_panthor_tiler_heap_create`，40 字节 | 同一结构，回填三个字段 |
| `0xC0C` | `PANTHOR_TILER_HEAP_DESTROY` | `struct rkgpu_panthor_tiler_heap_destroy`，8 字节 | 无 |

两个 Escape 的共同入口条件：

- 引擎状态必须是 READY；OFF、RESETTING、LOST 都返回 `STATUS_INVALID_DEVICE_STATE`。
- `hDevice` 必须属于本驱动，且能定位到进程和它的 VM。
- 调用期间持一个 VM 引用，返回前释放。

### 创建

| 字段 | 方向 | 取值 |
|---|---|---|
| `vm_id` | 入 | 必须为 0，否则 `STATUS_INVALID_PARAMETER` |
| `initial_chunk_count` | 入 | 大于 0，且不超过 `max_chunks` |
| `chunk_size` | 入 | 4 KiB 对齐，128 KiB～8 MiB |
| `max_chunks` | 入 | 堆的上限，达到后不再增长 |
| `target_in_flight` | 入 | 正在执行的 render pass 数超过它就不再增长 |
| `handle` | 出 | 进程内 heap id，取值 0～127 |
| `tiler_heap_ctx_gpu_va` | 出 | 堆的 context 地址，位于本进程预留区 |
| `first_heap_chunk_gpu_va` | 出 | 最早分配的初始 chunk 地址，即初始链的起点 |

- 第一次调用先建池。池的 context BO 放 128 个 context，按本板 64 B 步长算再取整到页，共 8 KiB。
- `handle` 是进程内 id，不是"VM 号左移加堆号"。头文件的注释是旧写法，代码和开发板实测都按进程内 id。
- 同一个 VM 最多 128 个堆，满了返回 `STATUS_DEVICE_BUSY`。

### 销毁

| 字段 | 方向 | 取值 |
|---|---|---|
| `handle` | 入 | 创建时返回的进程内 id |
| `pad` | 入 | 必须为 0 |

- 只销毁一个堆，不销毁池。池跟 VM 走。
- 同一个 id 第二次销毁返回 `STATUS_INVALID_PARAMETER`。
- VM 没有建过池时返回 `STATUS_NOT_FOUND`。

### 错误码

内核返回的 NTSTATUS 按共享头的对照表换算成用户态 errno。

| 返回值 | 用户态含义 | 触发条件 |
|---|---|---|
| `STATUS_INVALID_PARAMETER` | EINVAL | `vm_id` 非 0；初始块数或 chunk 大小不合法；id 越界；`pad` 非 0；找不到进程或 VM |
| `STATUS_DEVICE_BUSY` | EBUSY | 池里 128 个堆槽已满 |
| `STATUS_QUOTA_EXCEEDED` | ENOSPC | 内核 BO 总量超过配额 |
| `STATUS_INSUFFICIENT_RESOURCES` | ENOMEM | 页分配、BO 或 GPU VA 映射失败 |
| `STATUS_DEVICE_HARDWARE_ERROR` | 硬件错误 | L2 行大小推不出合法的 context 步长 |
| `STATUS_INVALID_DEVICE_STATE` | ENODEV | 引擎不在 READY |

## 设备信息

`DEVICE_INFO`（`0xC80`）的 `kernel_bo_bytes` 报全部内核 BO 的字节数。

- 计数在建内核 BO 时增加，在最后一个引用释放时减少。
- 包含命令环、队列接口页、挂起缓冲、同步对象、tiler 堆池的 context 和全部 chunk。
- 销毁全部堆后通常还留 8 KiB，那是池的 context，随 VM 或进程销毁。

## 分页计数

诊断计数 `0xE01` 报内核对象的映射次数。

| 字段 | 含义 |
|---|---|
| `kobj_map` | 内核对象成功映进进程预留区的次数 |
| `kobj_unmap` | 解除映射的次数 |
| `kobj_fail` | 映射失败的次数；原因写在日志里 |

## 注册表

| 名称 | 取值 | 缺省 | 生效时机 | 作用 |
|---|---|---|---|---|
| `BoQuotaMB` | DWORD，MiB | 物理内存的 3/4 | 启动设备时读 | 全部 BO 的字节上限，含内核 BO |
| `HeapCtxShare` | DWORD，0、1 | 0（表外的值按 0） | 启动设备时读，进程建第一个堆（建池）时生效 | heap context 所在内核 BO 的页表项共享属性。0：不共享，照 kbase。1：内部共享，照 panthor，只供上板对照。每次设备启动写一行 `start device: HeapCtxShare` |
| `KboInit` | DWORD，0、1、2 | 1（表外的值按 1） | 启动设备时读 | 内核缓冲的初始化方式。1：页清零之后做一次 CPU 缓存维护，分块堆的块头显式写零。0：两样都不做，只供对照。2：在 1 之上把分块堆每个新块的块头之后填成哨兵值 `0x00007D00_00000000 + (块序号 << 24) + 块内偏移`，只供上板实验 |

超过配额时，建堆返回 ENOSPC，增长返回 ENOMEM。

## 日志

| 级别 | 格式 | 含义 |
|---|---|---|
| `D` | `heap: vm %u pool created: contexts %llx (%u x %u B, non-shareable\|inner shareable)` | 该 VM 的堆池第一次建立；括号末尾是 context 页表项的共享属性 |
| `D` | `heap: vm %u heap %u created: %u x %u KiB (max %u, target %u), ctx %llx first chunk %llx` | 堆创建成功 |
| `D` | `heap: vm %u heap %u grew to %u chunks (in flight %u), new chunk %llx` | 固件内存不足后增长成功 |
| `D` | `heap: vm %u heap %u destroyed` | 堆销毁成功 |
| `D` | `sched: TILER_OOM group %u CSG %ld CS %u: heap %llx vt_start %u vt_end %u frag_end %u (in flight %u, pending fragment %u) -> reply chunk %llx (0x%08x); event pending\|NOT pending when replied (req %08x ack %08x)` | 每次回复固件的内存不足事件之前一行：固件上报的堆上下文地址与三个通道计数、由三个计数得到的正在执行的通道数与待执行的片元作业数、回复的块地址（0 是不给块）与出错码。`NOT pending` 说明回复时这个事件已经应答过，是对同一事件的第二次处理 |
| `I` | `sched: TILER_OOM group %u CSG %ld CS %u not replied: a SUSPEND (origin %02lx) is in flight, the event is dropped with the slot and raised again after the resume (heap %llx vt_start %u vt_end %u frag_end %u; the new chunk %llx, 0 = none, goes back to the heap; #%ld)` | 槽上有已发出、未确认的 CSG SUSPEND，这次内存不足事件不回复；分到的块还回堆。前 8 次与此后每 64 次写一行。挂起暂缓的日志见[槽位调度的接口](../../scheduling/slot-scheduling/reference.md#日志行) |
| `I` | `sched: TILER_OOM group %u CSG %ld CS %u not handled: event pending\|already acknowledged (req %08lx ack %08lx), group state %u, vm %u page fault %u; no chunk is allocated and nothing is written (#%ld)` | 读游标时事件已应答（挂起再恢复时固件把 ack 置成 req）、组不在运行（状态不是 1）或 VM 有过页错误：照 kbase 不处理。前 8 次与此后每 64 次写一行 |
| `W` | `sched: TILER_OOM group %u CSG %ld CS %u: heap statistics out of order (vt_start %u vt_end %u frag_end %u): asking for a chunk with %u render pass(es) in flight and %u fragment job(s) pending (#%ld)` | 游标不合理（`frag_end > vt_end` 或 `vt_end >= vt_start`），照 kbase 按 1/1 申请、不判队列出错。前 8 次与此后每 64 次写一行 |
| `I` | `heap: vm %u heap %u not grown (%s): %u of %u chunks, %u render pass(es) in flight (target %u), %u fragment job(s) pending; replying with no chunk, the firmware waits for fragment jobs or runs the tiler OOM exception handler (incremental rendering); later refusals of this heap are only counted` | 增长被拒。原因取 `chunk limit reached`、`render passes in flight above target` 或两者；每个堆每个原因只写第一次 |
| `D` | `heap: vm %u heap %u refusal #%u, %llu ms after the previous one: %u render pass(es) in flight, %u fragment job(s) pending; context %016llx %016llx %016llx %016llx` | 每次增长被拒各写一行：序号、与上一次被拒相隔的毫秒数（第一次为 0）、正在执行的 render pass 数、待完成片元数、heap context 的 4 个 64 位字（由固件读写，格式不公开，只用于前后对照） |
| `D` | `heap: vm %u heap %u refusal #%u chunk headers [%u..%u] (oldest first, va>>12 > next>>12): %s` | 前 4 次被拒另写各 chunk 头的 `next`：每项是 chunk 地址与 `next` 各右移 12 位的十六进制值，按分配次序从旧到新，每行 16 项 |
| `I` | `heap: vm %u heap %u destroyed after %u refused grow request(s) (%u of %u chunks, target %u)` | 销毁有被拒记录的堆时写出被拒总次数 |
| `W` | `gem: BO quota exceeded (%llu + %llu > %llu bytes)` | BO 总量超配额 |
| `I` | `gem: kernel buffers get a CPU cache flush after their pages are zeroed (KboInit %lu)` | 每次设备启动第一次给内核缓冲做缓存维护时写一行 |
| `W` | `start device: KboInit %lu (0 = …, 1 = default, 2 = …)` | `KboInit` 不是缺省值 1 时，设备启动写一行 |
| `W` | `start device: KboInit %lu is not 0, 1 or 2: using %u` | `KboInit` 在表外，按缺省处理 |
| `I`、`W` | `start device: HeapCtxShare %lu (tiler heap context pages: 0 = non-shareable as in the Arm kernel driver, 1 = inner shareable as in panthor; applied when a process creates its first tiler heap)` | 每次设备启动写一行；取对照值 1 时为 `W` |
| `W` | `start device: HeapCtxShare %lu is not 0 or 1: using %u` | `HeapCtxShare` 在表外，按缺省处理 |
| `W` | `heap: KboInit 2: every new tiler heap chunk is filled with sentinel words …` | `KboInit = 2` 时第一次填块写一行，给出哨兵的公式 |
| `E` | `gem: table page cache: MmAllocatePagesForMdlEx(64 KiB, WC) failed` | 表页缓存无法取得内存 |
| `E` | `vm: %u map kernel object (%llx bytes) into the kernel reservation of process %p failed: 0x%08x (vm %s, leaves %u, va rc %d)` | 内核对象映射失败 |
| `W` | `sched: failed to extend the tiler heap (group %u CS %u heap %016llx, 0x%08x)` | 增长返回 ENOMEM 以外的错误，队列判死 |
