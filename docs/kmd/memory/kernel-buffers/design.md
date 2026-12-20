# 内核缓冲与 tiler 堆的设计

内核缓冲的内存和地址从哪里来、tiler 堆怎么长，是本模块的两条主线。表的格式与 PTE 更新见[GPU 页表与分页操作](../page-tables/README.md)。

## 概述

内核 BO 是内核自己持有的缓冲（命令环、同步对象、tiler 堆的 context 与 chunk、队列接口页、挂起缓冲）。它的物理页由驱动分配并常驻，GPU 地址来自进程的内核对象预留区或 MCU 内核窗口。tiler 堆由池、堆、chunk 三层对象组成，全部挂在 VM 上。KMD 叶表要的页来自设备级表页缓存。

## KMD-MEM-KBUF-KBO 内核 BO

### 生命周期

建一个内核 BO 的顺序固定：

1. 大小按页向上取整；标志只许 `READONLY`、`NOEXEC`、`UNCACHED` 的位。
2. 调 `RkgBoCreate` 分配 BO 对象和后备页。
3. 后备页一次分配、常驻，要求写合并和物理地址低于 2^40。
4. 内核 BO 另建写合并内核映射，供 CPU 访问。
   - 映射建好之后对这些页做一次 CPU 缓存维护（`KeFlushIoBuffers`，`RkgBoFlushAfterZero`），见下文"清零之后的缓存维护"。
5. 调 `RkgVmMapKernel` 取 GPU VA、写页表；成功后再取一个 VM 引用。
6. `RKG_KBO` 记住 BO、VM、GPU VA、CPU 指针和大小。

拆的顺序相反：先解映射（清 PTE、按需清缓存、还 VA），再放 BO，最后放 VM 引用。

- 内核 BO 没有句柄，也不能映射到用户态。
- 物理页只在最后一个引用消失时释放。BO 的引用来自 VM 映射和内核持有者。
- 放页要求 PASSIVE，`MmFreePagesFromMdl` 不能高于 APC。
- 映射和解除映射都持硬件门共享，避免与复位并发。

### 清零之后的缓存维护

系统分配后备页时清零（`MmAllocatePagesForMdlEx` 不带 `MM_DONT_ZERO_ALLOCATION`）。清零经哪种映射做、清零之后缓存里是否留有没写回的行，文档没有规定。GPU 不经 CPU 缓存读这些页。驱动因此在把页交给 GPU 之前做一次缓存维护。

参考是 panthor：内核 BO 的页由 shmem 经可缓存映射清零，映射进 GPU 之前经 `dma_map_sgtable` 做缓存维护，之后才建写合并的内核映射 [参考: linux/panthor/panthor_gem.c、panthor_mmu.c 的 `panthor_gem_get_dev_sgt`]。上游为此修过一次"脏缓存行"的缺陷。

与参考不同之处：

- 次序：本驱动先建写合并内核映射，再做缓存维护，再映射进 GPU；panthor 是先做缓存维护、映射进 GPU，再建内核映射。理由：`KeFlushIoBuffers` 的参数是 MDL，它按系统地址还是按物理页做维护没有查到，先建好映射两种情况都成立。两种次序下缓存维护都早于 GPU 映射与驱动的第一次写入，结果相同。
- 接口：panthor 用 DMA 映射接口，本驱动用 `KeFlushIoBuffers(Mdl, FALSE, TRUE)`（按 DMA 写出方向），Windows 没有与 `dma_map_sgtable` 对应的、不经 DMA 适配器对象的接口。
- 范围：只对内核 BO 做。用户分配由 VidMm 管理，规则见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md)。表页缓存的页（`RkgTpChunkAlloc`）清零之后没有做同样的维护，页表项由驱动经写合并映射逐项写入，没有读未写内容的路径。

开关 `KboInit`（注册表，[reference.md](reference.md#注册表)）：1 是缺省，即上述做法；0 不做缓存维护也不显式写块头，只供与改动之前对照；2 在 1 之上把分块堆的新块填成哨兵值，只供上板实验。

### 地址来源

`RkgKboCreate` 的 VM 参数决定 GPU 地址从哪里取：

| VM | 地址来源 | 用途 |
|---|---|---|
| 非空 | 该 VM 所属进程的内核对象预留区 | 命令环、同步对象、tiler 堆的 context 与 chunk |
| 空 | MCU 内核窗口，映射进 AS0 | 队列接口页、挂起缓冲 |

预留区内的分配按大小对齐：大于等于 2 MiB 用 2 MiB，否则用 4 KiB。预留区由分页引擎在创建进程时建立，内核 BO 只使用它。

映射后的 PTE 属性按标志决定：只读进 `AP[2]`，不可执行进 `UXN`/`PXN`，非缓存用外部共享属性。命令环、接口页、同步对象用非缓存；tiler 堆的 context 与 chunk 用可缓存。

## KMD-MEM-KBUF-HEAP tiler 堆

### 结构

三层对象，全部挂在一个 VM 上：

| 对象 | 内容 | 大小 |
|---|---|---|
| 池 | 每 VM 一个；堆表、锁、context BO、128 个堆槽 | context BO = 128 × 64 B 取整到页 = 8 KiB |
| 堆 | 一个 chunk 表、chunk 大小、上限、正在执行目标、当前块数 | chunk 大小 128 KiB～8 MiB |
| chunk | 一个内核 BO；头 64 B 由驱动清成 0，之后归固件用 | 等于堆的 chunk 大小 |

池在第一次创建堆时建立。context 步长按 L2 行大小对齐，本板 64 B。

### 创建堆

- 校验初始块数大于 0 且不超过上限；chunk 大小按 4 KiB 对齐且在 128 KiB～8 MiB 内。
- 分配初始 chunk，照 kbase 的 `init_chunk` 与 `link_chunk`：新 chunk 挂到表尾，表里原来最后一个 chunk 的 `next` 改指新 chunk，返回的首 chunk 是表头，即最早分配的那个；沿 `next` 从首 chunk 走完全部初始 chunk，最后一个的 `next` 为 0 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_tiler_heap.c:134-204] [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_tiler_heap.c:783-786]。例：开发板上 2 × 2048 KiB 的堆两块依次分在 `0x400000`、`0x600000`，首 chunk 是 `0x400000`，它的 `next` 是 `0x600200`，`0x600000` 的 `next` 是 0。
- 取最小的空 heap id，按步长清零该槽的 context（本板 64 B），返回 context 地址。context 所在的内核 BO 映射成不共享（页表项 SH = 0），照 kbase 不带 `BASE_MEM_COHERENT_LOCAL` 的分配；chunk 是内部共享。注册表 `HeapCtxShare = 1` 时 context 也映射成内部共享（panthor 的做法，上板对照用），建池时读，已建的池不变。
- 全部写完后执行一次 GPU 屏障，保证固件看到 chunk 头和清零的 context。
- 块头：新块映射好之后，经写合并映射把块头的 64 字节显式写零（kbase 的 `memset(chunk_hdr, 0, CHUNK_HDR_SIZE)`，panthor 的 `memset(hdr, 0, sizeof(*hdr))`），再改上一个初始 chunk 的 `next`。块的其余部分不写：两份参考同样只清块头，其余由分块器写入。写完执行一次屏障再把块挂进表。
- 哨兵（`KboInit = 2`，无参考）：块头之后的每个 64 位字写成 `0x00007D00_00000000 + (块序号 << 24) + 块内偏移`，再做一次缓存维护。这些值是从不映射的 GPU 地址；GPU 把块里分块器没有写过的字当作指针解引用时，页错误的地址直接给出是哪个块的哪个偏移。块序号是池内自增的号，页错误现场扫描的 `heap` 行写出每个块的序号与地址。只填分块堆的块：别的内核缓冲（环、接口页、同步对象页、挂起缓冲、堆上下文）的初始内容必须是 0。

### 增长与退回

固件在堆用完时停下，并在 CS output 写堆地址和三个游标。调度线程据此算正在执行的 render pass 数和待处理片元数。

- 正在执行数大于目标值，或块数达到上限：返回 0，固件等片元作业或走用户态异常处理。
  - 回复 0 是规定做法，与 panthor 相同，不当作错误。有片元作业待完成时固件先等它们放回 chunk；没有时固件调用户态在命令流里登记的 tiler OOM 异常处理程序（`SET_EXCEPTION_HANDLER`），先绘制完已分箱的部分（增量渲染）再回收 chunk。内核不知道用户态是否登记了处理程序。
  - 增量渲染出错时页错误紧跟在这一行之后，因此每个堆、每个原因第一次被拒时写一行 'I'：VM、堆号、原因（块数到上限 / 正在执行的 render pass 超过目标 / 两者）、已用块数与上限、正在执行的 render pass 数与目标、待完成片元数。销毁堆时写出被拒总数。待完成片元数不参与判定，只写进日志。
  - 每次被拒另写一行 'D'：序号、与上一次被拒相隔的毫秒数、正在执行的 render pass 数、待完成片元数、heap context 的 4 个 64 位字。前 4 次再写各 chunk 头的 `next`。用途：堆用满之后固件反复请求新块时，从相隔的时间与固件的堆状态有没有变化，判断用户态的增量渲染是否把块交还给了堆。
    - heap context 与 chunk 头由固件和平铺器读写，格式不公开，panthor 与 Arm 的内核驱动都只清零、不解释 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_heap.c:16-37]，日志原样写出，只用于前后对照。
    - 读到的是内存里的值。GPU 一侧对这些页的映射可缓存，GPU 缓存里尚未写回的内容读不到，取值可能比 GPU 看到的旧。
- 否则分一个新 chunk，`next = 0`，挂到表尾、不链进初始链，返回编码后的地址（kbase 的 `init_chunk(heap, chunk, false)`）。开发板实测：固件报 `vt_start 4 vt_end 3 frag_end 3`（1 个 render pass 在执行、0 个片元作业待完成），第 3 块分在 `0x800000`，回复 `0x800200`。
- 读游标时这个 CS 的 TILER_OOM 已不挂着（req 与 ack 的这一位相同）、组已不在运行或它的 VM 有过页错误时不处理：不分块、不写回复、不敲门铃，写一行 'I'（前 8 次与此后每 64 次）。照 kbase 的 `kbase_queue_oom_event`：挂起再恢复时固件把 ack 置成 req，事件随之视为已应答，固件恢复后堆还不够会重报 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2049-2076]。panthor 没有这一判。
- 游标不合理（`frag_end > vt_end` 或 `vt_end >= vt_start`）时照 kbase 的 `handle_oom_event` 按 1 个 render pass 在执行、1 个片元作业待完成申请，写一行 'W'，不判队列出错 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:1924-1936]。panthor 在这里判 `-EINVAL`、把队列置为出错；两份参考不同，照 kbase。
- 分到 chunk 但组已不在槽：退回该 chunk。
- 槽上有已发出、未确认的 CSG SUSPEND 时不回复：分到的 chunk 退回，事件位留着，随解绑作废，恢复后由固件再报。panthor 与 kbase 都在调度锁内等挂起确认、回复也要这把锁，从不在挂起在途时回复；本驱动的挂起发出即返回，所以显式判。依据与日志见[槽位调度的设计](../../scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"。
- 每次回复在队列上记下时刻、环的取出点与是不是 0 块（`RKG_QUEUE.OomReplyAt`、`OomReplyExtract`、`OomReplyNull`），挂起暂缓据此判断固件是否还在处理这次回复。

#### 到上限之后被挂起：开发板现象与处理

开发板实测（D3D11 探针 `opt_rtidx_ir` 九层强制增量渲染，堆缩小为 2048 KiB、上限 2 与 256 KiB、上限 8）：

- 堆到上限时固件报 `vt_start 28 vt_end 27 frag_end 27`，即 1 个 render pass 在执行、0 个片元作业待完成。驱动回 0 块，与 panthor（`panthor_heap_grow` 回 `-ENOMEM`，调度一侧回复 0 块 [参考: linux/panthor/panthor_heap.c 的 `panthor_heap_grow`、panthor_sched.c 的 `group_process_tiler_oom`]）、kbase（`validate_allocation_request` 回 `-ENOMEM`，组登记了 OOM 异常处理程序且没有待完成片元时回 0 块"enter incremental render" [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_tiler_heap.c:898-924] [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:1942-1948]）相同。
- 固件随后调用户态的 OOM 异常处理程序：同一批在 ARM64 上 13 次被拒，用户态报 `ran the incremental-rendering handler 13 time(s), 9 layer(s), 2 tiler descriptor(s)`；x64 上同样 13 次被拒，游标不变、相隔 1～12 ms 逐次变长，与 ARM64 一致。每次处理程序把块交还给堆，分块器才能接着画。
- 出事的两次（x64 与 x86）都是系统抢占在回 0 块之后 379 µs 与 116 µs 让驱动发了 CSG SUSPEND；挂起与 RESUME 都确认，组此后再没有 TILER_OOM、作业也不完成，约 2 s 后系统复位节点。ARM64 在回 0 块之后 1035 µs、x64 的另一组在 2476 µs 被挂起，恢复后照常继续。
- 处理：挂起暂缓，见[槽位调度的设计](../../scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"。回复的内容不变。
- 配额用尽视同内存不足，返回 `STATUS_INSUFFICIENT_RESOURCES`，让固件等片元作业。
- 纯逻辑（chunk 编码、context 步长、创建校验、正在执行数计算、是否允许增长）在 `driver/jobseq.c`，页表项的不共享属性在 `driver/mcupt.c` 的 `McuPtAttrNonShareable`，与主机单测同一份。

固件在 heap context 里自己复用已处理的 chunk，驱动看不到归还，只在销毁堆或池时统一释放。

### 池的销毁

- 销毁 VM、文件清理和进程销毁都会调 `RkgHeapPoolDestroy`；函数幂等。
- 先在 VM 的堆锁内取下池指针，放锁后再拆池。拆池要放内核 BO，而每个内核 BO 各持一个 VM 引用。
- 拆池依次销毁全部堆、销毁 context BO、把池的 VM 指针置空，再放池自己的引用。

## KMD-MEM-KBUF-TPC 表页缓存

KMD 叶表要的页从设备级缓存发放，不逐页调用 Mm：

- 一块 16 页、64 KiB，写合并，物理地址低于 2^40，一次必须拿全。
- 每块用位图记空闲页；取页时清位，释放时置位；整块空闲时还给系统。
- 发出的页先清零。写合并内存不进 CPU 缓存，清完即可见。
- 页表页与物理地址配对校验，释放时地址对不上只记错误日志。
- 设备删除时仍有页在用就保留整个缓存，不还任何块，避免释放 GPU 可能还在读的页。
- 预留区起点按 2 MiB 对齐、且预留区不跨 1 GiB 时，创建进程一次取 128 张叶表，再取 1 张自管的 level-1 表；跨 1 GiB 边界时不建 level-1 表，只记日志并退回无 level-1 的路径。叶表的内容只由驱动写，VidMm 不碰。

## 并发、IRQL 与加锁

- 本模块的函数都在 PASSIVE 调用：分页、映射和释放页都不能更高。
- tiler 堆的锁序：VM 堆锁 → 池锁 → 硬件门共享 → 进程锁。最内层是进程锁。
- 池锁是互斥量，保护堆表、各堆的 chunk 表和池的 VM 指针。
- 调度线程调用增长或退回前必须放掉调度锁。池锁内要分配内核 BO，会等硬件门。
- 表页缓存用快速互斥。向系统要页和释放整块都在锁外做。
- 内核 BO 的 CPU 访问只做对齐的 4/8 字节 volatile 读写；写合并页写后不需要 DC 清理。

## 依赖

- 依赖[进程地址空间](../process-vm/README.md)的 `RkgVmMapKernel`/`RkgVmUnmapKernel` 与预留区分配器。
- 依赖[GPU 页表与分页操作](../page-tables/README.md)的表页与 KMD 叶表。
- 依赖[硬件访问](../../hw-access/README.md)的引擎状态与 GPU 屏障。
- 被调度模块依赖：组的命令环、同步对象与 tiler 堆的增长。
- 被用户态接口依赖：tiler 堆的 Escape。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 内核 BO 的物理页由驱动分配并常驻 | 固件在槽期间异步访问，调度线程随时要读写，不能等驻留 | 用上下文分配接口建上下文分配 | 维护者决定 |
| GPU VA 从每进程预留区取 | VidMm 拥有用户 VA，驱动只能在自己预留的区间写 PTE | 驱动自建一套用户 GPU VA | 维护者决定 |
| 全部映射用写合并，无法取得就失败 | Device 属性下非对齐访问会触发对齐异常，不能退回非缓存 | 失败时退回 `MmNonCached` | 维护者决定 |
| 每 VM 一个池，池里放 128 个 context | 固件按 context 地址找堆，池地址固定后反算简单 | 每个堆一个 context BO | 维护者决定 |
| 池锁用互斥量，不设每堆锁 | 增长只在调度线程一个线程里做，读写锁的并发用不上 | 读写锁加每堆锁 | 维护者决定 |
| 分 chunk 时显式传 VM | 不在锁外读池的 VM 指针，避免池被并发销毁时取得空指针 | 在分配函数里读池的 VM 指针 | 维护者决定 |
| 增长和退回用创建时记下的 context 地址 | 池销毁后 context BO 已释放，不能再解引用 | 每次解引用池的 context 指针 | 维护者决定 |
| 拆池前先放 VM 堆锁 | 拆池会放内核 BO 的 VM 引用，持 VM 自己的锁放引用不安全 | 全程持 VM 堆锁拆池 | 维护者决定 |
| 表页一次要 64 KiB、按页发放 | 一次 Mm 调用拿 16 页，减少调用次数和碎片 | 每页调用一次 `MmAllocatePagesForMdlEx` | 维护者决定 |
| 设备删除时保留仍在用的表页块 | GPU 可能还在读这些表，释放会写坏内存 | 无条件释放全部块 | 维护者决定 |
| 到上限、0 个片元作业待完成时照旧回 0 块，改由调度一侧在回复前后暂缓 CSG SUSPEND、挂起在途时不回复 | 回复与 panthor、kbase 相同，固件确实进了增量渲染；开发板上出事的只有回 0 块之后不到 0.4 ms 被挂起的两次 | 改回复（给超出上限的块，或终止组）：参考都回 0 块，改了就不再走增量渲染 | 开发板实测、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:1942-1948]` |
| 初始 chunk 尾插、上一个链到新的一个，首 chunk 取最早分配的那个；增长的 chunk 挂表尾、不链 | panthor 与 kbase 在这里不同，Arm 的内核驱动是这颗 GPU 的厂商实现，照它写；两种链都从首 chunk 走完全部初始 chunk | 照 panthor 头插、首 chunk 取最后分配的那个 | `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_tiler_heap.c:134-204]`、`[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_heap.c:169-185]` |
| heap context 缺省映射成不共享，注册表 `HeapCtxShare = 1` 改回内部共享 | kbase 分 context 时不带 `BASE_MEM_COHERENT_LOCAL`（SH = 0），panthor 按缓存映射（内部共享）；两者不同时照 kbase。共享属性对 context 里空闲链的读写有没有影响，参考与手册里都没有写，开关留作上板对照 | 只照 panthor 一种 | `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_heap_context_alloc.c:183-184]`、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_mem.c:1133-1135]`、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_mode_aarch64.c:129-135]`、`[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_heap.c:557-560]` |
| TILER_OOM 已不挂着、组不在运行或 VM 有过页错误时不处理；游标不合理时按 1/1 申请 | 照 kbase 的 `kbase_queue_oom_event` 与 `handle_oom_event`：不在没有等待回复的固件上写回复、不白分块；不合理的游标不杀队列 | 照 panthor：不看事件位，游标不合理判队列出错 | `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:1924-1936]`、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2049-2076]` |
