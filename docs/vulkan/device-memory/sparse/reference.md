# 稀疏绑定与驻留的参考

本文件列两个绑定入口的签名与语义、页表更新入口、日志行的格式与字段、`RK_VK_SPARSE` 开关，以及稀疏的特性与限值。

## 绑定入口

声明在 `src/panfrost/vulkan/panvk_sparse.h`，在 `PAN_WDDM` 内有定义。`struct panvk_buffer`、`struct panvk_image` 与 `struct panvk_device` 是 PanVK 的类型。

### 同步点

```c
struct panvk_sparse_sync_point {
   uint64_t hcontext;             /* kmod 上下文：回调传输为组号，KMT 传输为 D3DKMT 上下文句柄 */
   struct pan_wddm_fence fence;   /* 该上下文的监视栅栏（句柄与 CPU 只读映射） */
   uint64_t value;                /* 本上下文已提交工作在这块栅栏上信号到的点 */
};
```

页表更新排在 `fence` 到达 `value` 之后执行。`hcontext` 或栅栏句柄为 0 时 kmod 拒绝。

### 标志

| 标志 | 含义 |
|---|---|
| `PANVK_SPARSE_BIND_DO_NOT_WAIT` | `Flags.DoNotWait` 置 1：页表更新不排在同步点之后，入口也不等完成。退回立即映射需要 GPU 空闲，置这一位时 kmod 不会退回，没有更新入口就直接失败 |
| `PANVK_SPARSE_BIND_QUEUED` | 页表更新以同步点排队（`Flags.DoNotWait` 为 0），入口不在 CPU 上等完成点；排出之后在同步点的上下文上 GPU 等这块栅栏到达完成点。同步点为空或与 `DO_NOT_WAIT` 同时置位时拒绝；不退回立即映射，原因同上 |

### `panvk_sparse_bind_after`

```c
VkResult panvk_sparse_bind_after(struct panvk_device *dev,
                                 const struct panvk_sparse_bind_batch *batch,
                                 const struct panvk_sparse_sync_point *after,
                                 uint32_t flags, uint64_t *out_done);
```

`batch` 描述一个稀疏对象的一批绑定：

```c
struct panvk_sparse_bind_batch {
   struct panvk_buffer *buffer;
   struct panvk_image *image;
   const VkSparseMemoryBind *opaque;
   uint32_t opaque_count;
   const VkSparseImageMemoryBind *image_binds;
   uint32_t image_bind_count;
};
```

语义：

- `buffer` 与 `image` 恰好一个非空；缓冲只接受不透明绑定，图像的不透明区间（含 mip 尾）用 `opaque`，图像区域用 `image_binds`。对象必须分别置 `VK_BUFFER_CREATE_SPARSE_BINDING_BIT` 与 `VK_IMAGE_CREATE_SPARSE_BINDING_BIT`。
- 图像区域只对置 `VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT` 的图像成立；图像必须是 `VK_IMAGE_TYPE_2D`，区域绑定与不透明绑定都如此。
- `VkSparseMemoryBind` 与 `VkSparseImageMemoryBind` 的字段含义与 Vulkan 相同；`memory` 为 `VK_NULL_HANDLE` 时映到黑洞。
- 图像区域只接受单层、单切片（`offset.z` 为 0、`extent.depth` 为 1），`mipLevel` 与 `arrayLayer` 必须在范围内。
- 含 `VK_SPARSE_MEMORY_BIND_METADATA_BIT` 的绑定一律拒绝：驱动不报元数据方面。
- `after` 为空时用建对象上下文（`sparse_mem.create_ctx`），函数持它的锁并在成功后推进当前点；不为空时原样传下，不访问设备的两个稀疏上下文。页表更新由调用方排序的设备没有这两个上下文，`after` 为空时返回 `VK_ERROR_UNKNOWN`（见 `panvk_sparse_update`）。
- 一次调用仅含一个对象的段，整批换成一次 `pan_kmod_vm_update_va`。
- 成功时 `*out_done` 是这块栅栏在全部更新完成后到达的点：`after->value` 加上分块数（每 128 项一块）；没有操作时等于 `after->value`。`flags` 为 0 时函数返回时 CPU 已看到栅栏到达 `*out_done`；置 `QUEUED` 时 CPU 没有等，同步点的上下文上已排了一次 GPU 等待接住 `*out_done`；置 `DO_NOT_WAIT` 时两者都没有。置 `QUEUED` 时失败返回的 `*out_done`：为 0 表示一块都没排出；不为 0 表示至少一块已排出（全部排出而 GPU 等待发不出去，或中途一块回错而前面的块已排出、已对其完成点发过 GPU 等待），值是已排出部分的完成点。
- 调用方此后在这块栅栏上的信号值必须从 `*out_done` 的下一个值起。
- 同一个对象的绑定由调用方串行化；不同对象可以在不同线程上调用。函数不持有调用方的对象。
- 参数不合或换算核对不通过时返回 `VK_ERROR_UNKNOWN`，整批不提交；操作数组分不出主机内存时返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。
- 页表更新失败时返回 `VK_ERROR_DEVICE_LOST`（设备已移除）或 `VK_ERROR_OUT_OF_DEVICE_MEMORY`（其余）。同一次调用里已完成的块不回滚。
- 调用方在对象销毁之前必须已经等到最后一次绑定的完成点，以及用到这个对象的提交完成。`vkDestroyBuffer` 与 `vkDestroyImage` 不等。

### `panvk_sparse_bind_repeat_after`

```c
VkResult panvk_sparse_bind_repeat_after(
   struct panvk_device *dev, struct panvk_buffer *buffer,
   struct panvk_image *image, VkDeviceMemory memory, uint64_t memory_offset,
   uint64_t range, const struct panvk_sparse_sync_point *after, uint32_t flags,
   uint64_t *out_done);
```

把整个对象的段重复映射到 `memory` 的 `[memory_offset, memory_offset + range)`：

- `range` 是 64 KiB 的整数倍且整除段长；`memory_offset + range` 不越过内存大小。
- 一项 `MAP` 覆盖整段，分配范围长度取 `range`。
- `memory` 为 `VK_NULL_HANDLE` 时拒绝：这条路径用来把整份资源绑到一块内存，不指向黑洞。
- 同步点、完成点、串行化与销毁前提与 `panvk_sparse_bind_after` 相同。
- 除上述 `range`、内存条件以及缓冲与图像恰好一个非空、对象的段非空外，入口不核对对象的创建标志。

### `panvk_sparse_update`

原始入口，上面两个入口与建立时的黑洞映射都经它提交：

```c
VkResult panvk_sparse_update(struct panvk_device *dev,
                             struct pan_kmod_va_range segment,
                             const struct pan_kmod_va_update_op *ops,
                             uint32_t count,
                             const struct panvk_sparse_sync_point *after,
                             uint32_t flags, uint64_t *out_done);
```

- `count` 为 0 时直接交回完成点：`after` 非空时取 `after->value`，为空时取建对象上下文的当前点（没建成时为 0）。
- 页表更新由调用方排序的设备（`panvk_sparse_caller_orders_updates` 为真，见 [design.md](design.md) 的"哪类设备没有设备稀疏上下文"）上，`after` 为空且 `count` 不为 0 时返回 `VK_ERROR_UNKNOWN`：不取锁、不建上下文、不建黑洞。
- 其余设备上 `after` 为空时用建对象上下文：持它的锁，以它的当前点为同步点，CPU 等到完成点，成功后推进当前点。它与绑定队列的设备稀疏上下文分开，上面没有等应用信号量的 GPU 等待；持它的锁时不取设备稀疏上下文的锁。第一次调用建这个上下文。建立失败的返回码（设备稀疏上下文的建立与此相同）：

  | 原因 | 返回码 | 缓存 |
  |---|---|---|
  | 内核设备已移除，或 `ret` 为 `-ENODEV` | `VK_ERROR_DEVICE_LOST`，逻辑设备标成丢失 | 是 |
  | `ret` 为 `-ENOMEM` | `VK_ERROR_OUT_OF_DEVICE_MEMORY` | 否，下一次没有同步点的更新重建 |
  | 其余（`-EACCES`、`-1` 与约定以外的值） | `VK_ERROR_UNKNOWN` | 是 |

  缓存的错误码此后每次直接返回。D3D12 前端把 `VK_ERROR_UNKNOWN` 折成 `E_FAIL`（`0x80004005`）。
- 页表更新本身失败时返回 `VK_ERROR_DEVICE_LOST`（设备已移除）或 `VK_ERROR_OUT_OF_DEVICE_MEMORY`（其余）。
- 判定函数在 `panvk_sparse_ops.h`，不依赖设备对象：`panvk_sparse_ops_create_map`（建立时不映射、映到黑洞、留给调用方）、`panvk_sparse_ops_ctx_fail`（上下文建立失败的归类与是否缓存）、`panvk_sparse_ops_report`（稀疏能力报不报与原因）。
- 建对象时调 `panvk_sparse_map_buffer_at_create`、`panvk_sparse_map_image_at_create`：按 `panvk_sparse_ops_create_map` 决定是否经本入口把整段映到黑洞。
- "由调用方排序"的判据之一来自 kmod：`pan_wddm_kmod_dev_xport_kind` 回设备建在哪种传输上（`KMT`、`DXCORE`、`D3DDDI`、`D3D12`；调用方自带的传输表，例如离线传输与主机单测的假传输，回 `OTHER`）。
- 另有两个取段与建段的函数：`panvk_sparse_segment_of_buffer`、`panvk_sparse_segment_of_image` 按对象交出 `struct pan_kmod_va_range`；`panvk_sparse_reserve` 向 VidMm 预留一段并建身份 BO。逻辑设备销毁时调 `panvk_sparse_device_cleanup` 依次拆设备稀疏上下文与建对象上下文。

### 绑定队列取设备稀疏上下文

```c
VkResult panvk_sparse_ctx_acquire(struct panvk_device *dev, bool create,
                                  struct panvk_sparse_sync_point *out);
void panvk_sparse_ctx_release(struct panvk_device *dev, uint64_t point);
```

- 设备稀疏上下文（`sparse_mem.ctx`）只给绑定队列用。`panvk_sparse_ctx_acquire` 持它的锁，`*out` 是上下文、栅栏与当前点。`create` 为真时没建过就建（返回码同上表）；为假时没建过返回 `VK_NOT_READY`。已缓存的建立错误原样返回。页表更新由调用方排序的设备上写原因并返回 `VK_ERROR_UNKNOWN`。返回 `VK_SUCCESS` 以外的值时不持锁。
- `panvk_sparse_ctx_release` 交回这次排出的工作让栅栏到达的最高值并放锁；当前点只增不减。
- 持锁期间只排队、不在 CPU 上等 GPU，也不取建对象上下文的锁；只有别的 `vkQueueBindSparse` 等这把锁。建对象（`vkCreateBuffer`、`vkCreateImage`）用建对象上下文与它自己的锁，不等这把锁。

### `panvk_sparse_queue_run`

`panvk_sparse_ops.h` 里绑定队列一次提交的排程，经回调表调用，不依赖设备对象：

```c
int panvk_sparse_queue_run(const struct panvk_sparse_queue_ops *ops, void *data,
                           uint32_t wait_count, uint32_t bind_count,
                           uint32_t signal_count, uint64_t *inout_point,
                           enum panvk_sparse_queue_step *out_step,
                           uint32_t *out_index);
```

- 回调表四项：`wait_all`（GPU 等全部等待对象）、`signal_ctx`（GPU 信号稀疏上下文的栅栏到 N）、`bind`（第 `index` 个对象的页表更新，同步点值 `after`，`*done` 交回完成点）、`signal_all`（GPU 信号全部信号对象）。回调返回 0 为成功。
- 次序与省略规则见 [design.md](design.md) 的"vkQueueBindSparse 的排程"。
- 成功时返回 0、`*out_step` 为 `PANVK_SPARSE_QUEUE_STEP_NONE`。失败时返回回调的非 0 值，当前点已到上限 `PANVK_SPARSE_QUEUE_POINT_MAX`（`UINT64_MAX` 减 2^32）时返回 `-ERANGE`；`*out_step` 是失败的一步，`*out_index` 是页表更新失败的对象下标。`*inout_point` 在失败时同样写回已排出部分让栅栏到达的值。
- `panvk_sparse_queue_step_name` 交出每一步的英文名，写进原因行。

## 日志行

行经 mesa 日志写到标准错误。同一原因只写第一次，此后只计数。建上下文失败的两行按"哪一步 × 哪种返回值"去重。缓存说明是 `the result is cached and later sparse binds without a sync point on this device fail with the same code` 或 `the result is not cached, the next sparse bind without a sync point builds the context again`。

| 用途 | 行的格式 |
|---|---|
| 段预留失败 | `panvk: sparse <对象种类> reservation failed (object=<对象种类> field=size value=<字节数>); the object is not created` |
| 建上下文失败（内核上下文） | `panvk: sparse page table updates need a context, pan_wddm_kmod_group_create failed (object=<bind queue\|object creation> context field=ret value=<返回值> queues=1 ringbuf=4096 device_removed=<0\|1>); returning VkResult <返回码>, <缓存说明>; the NTSTATUS is in the pan_wddm_kmod line before this one` |
| 建上下文失败（监视栅栏） | `panvk: sparse page table updates need a context, pan_wddm_fence_create failed (object=<bind queue\|object creation> context monitored fence field=ret value=<返回值> group=<组号> initial=0 device_removed=<0\|1>); the context is destroyed; returning VkResult <返回码>, <缓存说明>; the NTSTATUS is in the pan_wddm_kmod line before this one` |
| 页表更新入口的参数为空 | `panvk: sparse page table update refused (object=call field=<字段> value=NULL ops=<操作数> segment=[<段起点>, +<段长>])` |
| 由调用方排序的设备上没有同步点 | `panvk: sparse page table update refused (object=segment [<段起点>, +<段长>] field=after value=NULL ops=<操作数>): page table updates on this device are ordered by the caller; there is no object creation sparse context` |
| 建立时不映射黑洞（缓冲与图像各写第一次） | `panvk: sparse <buffer\|image> segment [<段起点>, +<段长>]: the creation-time blackhole mapping is left to the caller, which binds the whole segment with its queue sync point before GPU use (page table updates on this device are ordered by the caller)` |
| 页表更新失败 | `panvk: sparse page table update failed (object=segment [<段起点>, +<段长>] field=ops value=<操作数> context=<上下文> fence=<栅栏句柄> value=<点> do_not_wait=<0\|1> queued=<0\|1>)` |
| 排队的页表更新之后 GPU 等待发不出去 | `panvk: sparse page table update is queued but the GPU wait for its completion could not be issued (object=context <上下文> field=fence <栅栏句柄> value=<完成点> ret=<返回码> segment=[<段起点>, +<段长>] ops=<操作数>); later work on this context is not ordered after the update` |
| `QUEUED` 的参数不合 | `panvk: sparse page table update refused (object=segment [<段起点>, +<段长>] field=<after\|flags> value=<NULL\|QUEUED\|DO_NOT_WAIT> flags=0x<标志> ops=<操作数>): <原因>` |
| 绑定入口参数不合 | `panvk: sparse bind refused (object=<对象或 call> field=<字段> value=<取值> detail=<原因>); nothing is submitted` |
| 绑定含元数据位 | `panvk: sparse bind refused (object=<对象> field=flags value=<标志> bind=<绑定下标> resourceOffset=<偏移> size=<长度>); the driver reports no metadata aspect, nothing is submitted` |
| 图像区域含元数据位 | `panvk: sparse bind refused (object=image field=flags value=<标志> bind=<绑定下标> offset=(<x>,<y>,<z>) extent=<宽>x<高>x<深>); the driver reports no metadata aspect, nothing is submitted` |
| 段的 4 KiB 核对不通过 | `panvk: sparse bind segment refused (object=<对象> [<段起点>, +<段长>] field=<字段> value=<取值> bind=<绑定下标> seg=<段下标> offset=<偏移> size=<长度> alloc_size=<重复单位> null=<0\|1>); the batch is not submitted` |
| 缺黑洞 BO | `panvk: sparse bind needs the blackhole BO but it does not exist (object=blackhole field=size value=0); the batch is not submitted` |
| 操作表或块表分不出主机内存 | `panvk: sparse bind needs host memory (object=<对象> [<段起点>, +<段长>] field=<ops 或 blocks> value=<需要的项数> bind=<绑定下标>); the batch is not submitted` |
| 图像块不在该级的 64 KiB 块网格上（起点不是块宽高的整数倍，或越过块网格、切片数） | `panvk: sparse bind image block refused (object=<对象> [<段起点>, +<段长>] field=<x\|y\|z> value=<取值> bind=<绑定下标> block=<块下标> level=<级> layer=<层> tile=<块宽>x<块高> grid=<列数>x<行数>): the block is not on the level's 64 KiB tile grid, the batch is not submitted` |
| 图像区域绑定到不是 64K 的图像（Windows 路径，`panvk_sparse_bind_after`） | `panvk: sparse bind refused (object=image field=modifier value=<修饰符> detail=only the 64 KiB interleaved layout is bound per sparse block); nothing is submitted` |
| 图像区域绑定到不是 64K 的图像（非 Windows 路径，`csf/panvk_vX_bind_queue.c`） | `panvk: sparse image block bind refused (object=image format=<VkFormat> field=modifier value=0x<修饰符>): only the 64 KiB interleaved layout is bound per sparse block` |
| 图像区域的尺寸不是一个 64 KiB 块（非 Windows 路径，`csf/panvk_vX_bind_queue.c`） | `panvk: sparse image block bind refused (object=image format=<VkFormat> field=extent value=<宽>x<高>x<深>): the sparse block is not one <块宽>x<块高> 64 KiB tile` |
| 绑定提交的页表更新失败 | `panvk: sparse bind page table update failed (object=<对象> [<段起点>, +<段长>] field=ops value=<操作数> bind=<绑定下标> bind_count=<绑定数>); kmod writes the failing operation, the batch is not rolled back` |
| 绑定队列的等待对象不是 `vk_wddm_sync` | `panvk: sparse bind queue submit refused (object=wait semaphore index=<下标> field=sync type value=<类型名> features=0x<特征> wait_value=<点>): the device sparse context can only GPU-wait for vk_wddm_sync objects; nothing is queued` |
| 绑定队列的信号对象不是登记的 `vk_wddm_sync` 类型 | `panvk: sparse bind queue submit refused (object=signal semaphore or fence index=<下标> field=sync type value=<类型名> features=0x<特征> signal_value=<点>): the device sparse context can only GPU-signal vk_wddm_sync objects; nothing is queued` |
| 由调用方排序的设备上绑定队列取上下文 | `panvk: sparse bind queue submit refused (object=device field=sparse context value=none create=<0\|1>): page table updates on this device are ordered by the caller; there is no device sparse context for the bind queue` |
| 绑定队列取不到设备稀疏上下文（每次失败都写） | `panvk: sparse bind queue submit failed (object=device sparse context field=VkResult value=<返回码> waits=<等待数> binds=<对象数> signals=<信号数>): the context could not be acquired, nothing is queued` |
| 绑定队列排程中的一步失败（每次失败都写，之后队列已丢失） | `panvk: sparse bind queue submit failed at the <一步的名字> (object=<对象指针> index=<对象下标> field=point value=<该步的点> context=<上下文> fence=<栅栏句柄> point=<当前点> ret=<返回码> VkResult=<返回码> waits=<等待数> binds=<对象数> signals=<信号数>); the queued part is not rolled back`。一步的名字：`GPU wait for the wait semaphores`、`next point of the sparse context fence`、`GPU signal of the sparse context fence`、`queued page table update`、`GPU signal of the signal semaphores and fence` |
| 设备稀疏上下文没建过时 CPU 发信号失败 | `panvk: sparse bind queue CPU signal failed (object=<类型名> index=<下标> field=signal_value value=<点> VkResult=<返回码>); the device sparse context was never built, so nothing is ordered before this signal` |
| 拆上下文前等当前点超时（两个上下文各写第一次） | `panvk: sparse context did not reach its last point before teardown (object=<bind queue\|object creation> context monitored fence field=FenceValue value=<点> ret=<返回值>); the fence and the context are destroyed anyway` |
| 报出稀疏三项 | `panvk: <设备名>: sparse binding, sparse buffer and 2D image residency advertised (v<架构号>): <页表更新由谁排序>`，原因为 `page table updates are ordered by the caller with its sync points; vkQueueBindSparse has no device sparse context` 或 `page table updates are ordered on the device sparse context, built on first use` |
| 不报稀疏 | `panvk: <设备名>: sparse binding not advertised: <第一处不满足的条件>` |

本模块的失败之外，kmod 另写自己的原因：段、操作下标、字段与取值、状态码。与本模块的稀疏路径有关的几种：

| 行的片段 | 含义 |
|---|---|
| `pan_wddm_kmod: page table update refused (object=call ...)` | 上下文或栅栏为 0、操作数组为空、指针参数为空、完成点会回绕 |
| `pan_wddm_kmod: page table update refused (object=operation index=<n> ...)` | 第几个操作不合法，字段与取值见同一行 |
| `pan_wddm_kmod: page table update failed (object=segment [...] field=Operations ... nt=<状态码>)` | 系统调用失败；同一行写是否退回立即映射 |
| `pan_wddm_kmod: transport has no page table update entry (...); falling back to immediate mappings` | 传输层没有更新入口，这一批采用立即映射 |
| `pan_wddm_kmod: page table update refused (object=entry field=update_gpu_virtual_address value=NULL, Flags.DoNotWait=1)` | 没有更新入口又置了不等待，直接失败 |
| `pan_wddm_kmod: GPU-address-only allocation refused (...)` | 入口参数不合：`out_va` 为空、不是 WDDM 设备、`size` 为 0、传输层没有预留入口 |
| `pan_wddm_kmod: D3DKMTReserveGpuVirtualAddress for a GPU-address-only allocation failed (...)` | VidMm 拒绝预留，写长度、对齐、状态码与返回地址 |
| `pan_wddm_kmod: GPU-address-only allocation failed to create the WDDM allocation (...)` | 分配的建立失败，写长度与段起点；预留已放掉 |

`pan_wddm_kmod_bo_alloc_gpu_va` 的段按 64 KiB 向上取整，身份 BO 的长度等于这个值。段的长度因此不小于对象大小，页表更新的目的一律按段长核对。

## 开关 `RK_VK_SPARSE`

| 项 | 取值 |
|---|---|
| 读法 | `os_get_option("RK_VK_SPARSE")` |
| 关闭 | 取值恰为 `0` |
| 打开 | 不设，或取其它值（与其它 `RK_VK_*` 开关同口径） |

判定次序与原因行见 [design.md](design.md) 的"开关"一节。原因行每个物理设备写一次，并写设备名。

## 特性与限值

| 项 | Windows 上的取值 | 说明 |
|---|---|---|
| `sparseBinding` | 条件满足时为真 | 架构不小于 10、`RK_VK_SPARSE` 不为 `0`、传输层有预留入口 |
| `sparseResidencyBuffer` | 同上 | 稀疏缓冲按 4 KiB 的粒度绑定 |
| `sparseResidencyImage2D` | 同上 | 仅二维、单平面、单采样 |
| `sparseResidencyImage3D` | 假 | 上游未实现 |
| `sparseResidency2Samples`～`16Samples` | 假 | 上游未实现 |
| `sparseResidencyAliased` | 假 | 上游未实现 |
| `sparseResidencyNonResidentStrict` | 假 | 未绑定的块映到黑洞，读回不保证全零 |
| `sparseResidencyStandard2DBlockShape` | 真 | 标准块形状为 64 KiB 一块 |
| `sparseResidencyAlignedMipSize` | 真 | 宽高不是块形状整数倍的级进 mip 尾；各格式的稀疏属性都带 `VK_SPARSE_IMAGE_FORMAT_ALIGNED_MIP_SIZE_BIT`，规则见 [design.md](design.md) 的"稀疏驻留图像的块与 mip 尾" |
| `shaderResourceResidency`、`shaderResourceMinLod` | 假 | 上游未实现 |
| `sparseAddressSpaceSize` | 后端报告的整窗大小（4 GiB） | 应用可用的保守上限 |
| 绑定队列族 | 稀疏打开时多一个仅置 `VK_QUEUE_SPARSE_BINDING_BIT` 的族，一条队列 | 稀疏关闭时不报；页表更新由调用方排序的设备上照旧报出，但它的 `vkQueueBindSparse` 没有设备稀疏上下文，被拒绝 |

限值：

- 稀疏图像只支持二维、单平面、单采样、单切片区域绑定；块形状取标准形状（按纹素块大小查表，一块 64 KiB）。
- 稀疏驻留图像只用 64 KiB 交错布局（`DRM_FORMAT_MOD_ARM_INTERLEAVED_64K`），不带稀疏驻留位的图像不用它；稀疏图像（含只带稀疏绑定位的）不用 AFBC。
- 稀疏驻留不收选不到 64K 的组合：带 `VK_IMAGE_CREATE_ALIAS_BIT` 且格式能别名到 YUV 平面；YUV 格式；块字节数不是 1、2、4、8、16；多重采样；用途含 `HOST_TRANSFER`（[design.md](design.md) 的"不报稀疏驻留的组合"）。`BLOCK_TEXEL_VIEW_COMPATIBLE` 与块压缩格式带传输用途不在其中。格式查询按原因各写第一次：`panvk: sparse residency not reported (object=<image format query\|sparse image format query> format=<VkFormat> flags=0x<创建标志> usage=0x<用途> samples=<采样数>): <原因>`。
- 建图时稀疏驻留图像最后选出的修饰符不是 64K（格式查询已挡住的组合，以及 `PANVK_DEBUG=linear`）时，`vkCreateImage` 回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，第一次写一行 `panvk: sparse residency image refused (object=image format=<VkFormat> extent=<宽>x<高> samples=<采样数> flags=0x<创建标志> usage=0x<用途> field=modifier value=0x<修饰符>): only the 64 KiB interleaved layout can be bound per sparse block`。
- mip 尾每层一个，不报 `VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT`；没有 mip 尾时 `imageMipTailFirstLod` 等于级数，另三项为 0。
- 稀疏图像不收 `VK_IMAGE_USAGE_HOST_TRANSFER_BIT`：主机拷贝不支持稀疏图像。
- `VK_SPARSE_MEMORY_BIND_METADATA_BIT` 不支持，含这一位的绑定被拒。
- 页表更新的目的地址与长度按 4 KiB 对齐；块映射的内存偏移也按 4 KiB 对齐。64 KiB 交错布局的级起点、块行距与层距都是 64 KiB 的整数倍，按块单独绑定的级都满足这一条。驱动内部给出不合的段时仍在提交前被核对拒绝，日志写字段与取值。
- `vkQueueBindSparse` 不在 CPU 上等：返回时等待、页表更新与信号都已排在设备稀疏上下文上，执行与否取决于等待的信号量。应用要知道绑定完成，等它的信号信号量或栅栏。
- 建稀疏驻留对象时的黑洞映射在 CPU 上等完成点，排在建对象上下文上，与绑定队列的设备稀疏上下文分开：绑定队列在等应用尚未信号的信号量时，另一线程的 `vkCreateBuffer` 与 `vkCreateImage` 不等这些信号量即返回，也不挡住别的 `vkQueueBindSparse`（[design.md](design.md) 的"设备稀疏上下文"）。
