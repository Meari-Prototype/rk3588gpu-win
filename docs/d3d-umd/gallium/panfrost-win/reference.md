# panfrost Windows 后端的参考

## 计数

计数在 `pan_bo_wddm.h` 的 `struct panfrost_bo_cache_stats`（实例 `bo_cache_stats` 仍在 `pan_bo.c`），由 `panfrost_bo_cache_log_stats` 写累计计数行：设备销毁时（`pan_device.c` 调 `panfrost_bo_cache_log_stats("device destroy")`）、本库卸载或进程正常退出时、每新建 1,000 块 BO 时（只写前 10 行，第 1000～10000 块），三种来源见日志行一节。逐次行只写前 8 条。正常往返用 info（缺省可见），等待超时用 error。

| 计数 | 含义 |
|---|---|
| `put` | 放进缓存的块数 |
| `fetch_hit` | 取出命中 |
| `miss_bucket_empty` / `miss_busy` / `miss_flags` / `miss_other` | 取出未中，按原因分 |
| `evict_stale` / `evict_stale_busy` | 过期淘汰释放的块数 / 过期但仍忙而留下的块数 |
| `evict_all` / `evict_all_busy` | 全部淘汰释放的块数 / 全部淘汰时因仍忙而留下的块数 |
| `new_bo` | 新建 BO 总数 |
| `new_4k` / `new_32k` / `new_64k` / `new_0x22000` / `new_other` | 新建 BO 按大小分档：`0x1000`、`0x8000`、`0x10000`、`0x22000`、其余 |
| `batch_submits` | 真正提交的命令流批次数（`pan_job.c` 的 `panfrost_batch_submit` 在 `submit_batch` 前调一次，空批不计） |
| `wait` / `wait_hit` / `wait_timeout` | 有界等待次数 / 等到了 / 等到超时 |
| `wait_skipped_unsubmitted` | 候选块的完成点没提交给内核、连一次等待都没做的次数 |
| `bounded_at_limit` | 带 `PAN_BO_BOUNDED_REUSE` 的块取不中时，缓存里忙的同类块达到 `PAN_BO_CACHE_BOUNDED_MAX` 的次数 |
| `bounded_over_limit` | 其中没取到块、超过上限新建的次数；等到并复用的次数是两项之差 |

## 日志行

| 日志行（原文） | 级别与次数 |
|---|---|
| `panfrost: BO cache put, size=%zu flags=0x%x (put %llu)` | info，前 8 条 |
| `panfrost: BO cache put skipped, size=%zu flags=0x%x alloc=0x%zx exceeds PAN_BO_CACHE_MAX_BYTES=%llu; destroyed instead of cached and offered (large %llu)` | info，前 8 条；超过缓存上限的块不进缓存 |
| `panfrost: BO create failed (object=BO label="%s" size=%zu flags=0x%x; live allocations made by this device: %u, %llu bytes; device_lost=%u) (%u times)` | error，第 1、10 次与 100 的倍数次；缓存取不出、新建也失败。其后跟一行来源为 `BO create failed` 的累计计数 |
| `panfrost: PAN_BO_CACHE_MAX_BYTES="%s" is not a size, using the default %llu-byte BO cache limit` | error，只写一次 |
| `panfrost: BO cache fetch hit, size=%zu flags=0x%x (hit %llu)` | info，前 8 条 |
| `panfrost: BO cache fetch miss, size=%zu flags=0x%x reason=%s (miss %llu)` | info，前 8 条；`reason` 是 `bucket empty` / `busy` / `flags` / `other` |
| `panfrost: BO cache waits for a busy BO, size=%zu flags=0x%x timeout_ms=%lld (wait %llu)` | info，前 8 条。带 `PAN_BO_BOUNDED_REUSE` 的块达到上限时行尾另有 `; bounded reuse is at its limit`，`timeout_ms` 是 `PAN_BO_CACHE_BOUNDED_WAIT_MS` 的值 |
| `panfrost: BO cache bounded reuse goes over its limit: label="%s" size=%zu flags=0x%x, %u busy blocks in the cache, limit PAN_BO_CACHE_BOUNDED_MAX=%llu, PAN_BO_CACHE_BOUNDED_WAIT_MS=%lld: %s; allocating a new block (over limit %llu), point=%llu fence_now=%llu submitted=%llu` | error，前 8 条，之后只计数 `bounded_over_limit`。达到上限而没取到块，新建的一块超过上限。`%s` 是原因：`the wait timed out or the device is lost`、`the point of the oldest busy block is not submitted`、`waiting is disabled`。行尾三个读数的含义同等待超时行 |
| `panfrost: %s="%s" is not a non-negative integer, using the default %lld` | error，只写一次；`PAN_BO_CACHE_BOUNDED_MAX` 或 `PAN_BO_CACHE_BOUNDED_WAIT_MS` 的取值不是非负整数 |
| `panfrost: BO cache skips waiting for a busy BO whose point is not submitted, size=%zu flags=0x%x point=%llu fence_now=%llu submitted=%llu (skip %llu)` | info，前 8 条；等待前的判定发现候选块的完成点没有提交给内核，一次等待都不做 |
| `panfrost: BO cache wait timed out, size=%zu flags=0x%x timeout_ms=%lld, allocating a new BO (timeout %llu), point=%llu fence_now=%llu submitted=%llu` | error，前 8 条；行尾三个读数（候选块最大的读写点、该时间线监视栅栏当前值、已提交给内核的最大点）由调用方等待前读出，等待与读数之间缓存可能变化，只作诊断。读数只在有界等待那一趟追加，分配失败后的回退趟写不带读数的同款行 |
| `panfrost: BO cache keeps a busy stale BO, size=%zu age=%llds (kept %llu)` | info，前 8 条 |
| `panfrost: BO cache evict stale, size=%zu age=%llds (stale %llu)` | info，前 8 条 |
| `panfrost: BO cache keeps a busy BO during evict all, size=%zu (kept %llu)` | info，前 8 条 |
| `panfrost: BO cache evict all, size=%zu teardown=%s (all %llu)` | info，前 8 条；`teardown` 是 `yes`（设备销毁）或 `no`（分配失败） |
| `panfrost: BO cache stats (<来源>): put=… fetch_hit=… miss_bucket_empty=… miss_busy=… miss_flags=… miss_other=… evict_stale=… evict_stale_busy=… evict_all=… evict_all_busy=… new_bo=… new_4k=… new_32k=… new_64k=… new_0x22000=… new_other=… batch_submits=… wait=… wait_hit=… wait_timeout=… wait_skipped_unsubmitted=… bounded_at_limit=… bounded_over_limit=… put_skip_large=… sync_full_waits=… sync_dropped=… gpu_va_sync_full=… gpu_va_sync_dropped=… tile_idle_wait_failed=… push_const_unmapped=… push_const_map_failed=… push_const_same_batch=… push_const_wait_failed=…` | info，累计计数，三个来源写同一格式（见本表下的说明）。`put_skip_large` 是超过缓存上限、没进缓存的块数；`sync_full_waits` 是记访问时 8 项记录已满、先等一项完成的次数；`sync_dropped` 是设备丢失而没记下访问的次数。其后七项是驱动别处只在第一次写原因行的事件的总次数（`pan_bo.h` 的 `panfrost_bo_stat_event`）：平铺资源的设备级访问记录已满与没记下、平铺资源等空闲失败，推送常量的缓冲没有 CPU 映射、映射失败、读本批要写的缓冲与等 GPU 写失败；对应的原因行末尾写 `later occurrences are counted in the BO cache stats line (<项名>)` |
| `panfrost: BO access record full (bo=%p alloc=0x%zx size=%zu, %u contexts in flight, slots=%u); waiting for one of them before recording point %llu (wait %llu)` | info，前 8 条 |
| `panfrost: BO access not recorded (bo=%p alloc=0x%zx, point %llu write=%u): waiting for a slot returned %d, device_removed=%u (dropped %llu)` | error，前 8 条 |

提交收尾与重建的日志行：

| 日志行（原文） | 级别与次数 |
|---|---|
| `panfrost: VM fence GPU signal refused after a successful submit (ret=%d, group %u, fence 0x%x point %llu value %llu); the context fence signal is still sent` | error，第一次写全行，之后计数，次数到 2 的幂时写一行累计次数 |
| `panfrost: context fence GPU signal refused after a successful submit (ret=%d, VM signal ret=%d, group %u, fence 0x%x point %llu value %llu); the batch is accounted as submitted and the group is stopped` | 同上 |
| `panfrost: VM fence GPU signal refused after a successful submit (group %u); waiting on the CPU for context fence 0x%x point %llu (at most %llu ms), then pushing VM fence 0x%x to %llu` | info，第一次写全行，之后计数 |
| `panfrost: VM fence CPU fallback failed (wait ret=%d, push ret=%d, group %u, context fence 0x%x point %llu value %llu, VM fence 0x%x point %llu value %llu); a wait timeout stops the group, a lost device ends the waits by saturation` | error，第一次写全行，之后计数 |
| `csf_cleanup_context: ctx fence wait failed (ret=%d, group %u, point %llu, fence value %llu, submit_failed %d); tearing down anyway` | error，每次；等不到在途批也继续拆，先销毁组、再销毁 tiler heap |
| `panfrost_context_reinit: group %u, is_init %d, context point %llu, fence 0x%x value %llu` | info，每次重建一行 |
| `panfrost_context_reinit failed (ret=%d), group %u, context point %llu; the context is lost` | error，每次；此后建批与交批入口早退，前端按设备移除上报 |

服务器等待表满之后的三行（`pan_fence.c` 的 `panfrost_server_wait_record`，做法见 [设计](design.md#服务器等待表满)）：

| 日志行（原文） | 级别与次数 |
|---|---|
| `panfrost: server wait table full (%u point(s)), waited on the CPU (ret=%d) until a recorded point arrived, then recorded hSyncObject=%u point=%llu (wait %u)` | info，第 1 次与之后次数为 2 的幂时。表满之后等任意一项到点，移出已到点的项之后记下了本次一项；`%u point(s)` 是等之前表里的项数 |
| `panfrost: server wait not recorded, the table is still full after waiting on any recorded point (object=server wait table, %u point(s) recorded, wait ret=%d, hSyncObject=%u point=%llu) (%u times)` | error，同上。等待超时（或回了别的错误）而表仍满，本次一项没记下，映射入口不会为它等；表里其余项照旧等 |
| `panfrost: server wait not recorded, the device is lost (object=server wait table, %u point(s) recorded, saturated=%u, wait ret=%d, hSyncObject=%u point=%llu) (%u times)` | error，同上。读到 TDR 饱和值或等待回 `-ENODEV`，本次一项没记下；映射入口读到同一个饱和值按设备丢失失败返回 |

清除分段与层数上限的日志行：

| 日志行（原文） | 级别与次数 |
|---|---|
| `panfrost: clear of layers [%u, %u] (%u layers) of a %s view is split into %u draws of at most %u layers each (layered clear %s; logged once per process)` | info，每进程一行；清除分成了几段。字段依次是视图的起止层、层数、格式、段数、每段的层数上限（能分层绘制时 256，不能时 1），以及能否分层绘制（`available` 或 `unavailable`） |
| `panfrost: render target layers [%u, %u] (%u layers) exceed the %u-layer limit of the tiler descriptor layer fields; only the first %u layers are bound (logged once per process)` | warning，每进程一行；应用的绘制绑定了超过 256 层的目标，只有前 256 层被写到。清除不再产生这一行 |

资源转换、绘制与建批的拒绝：

| 日志行（原文） | 级别与次数 |
|---|---|
| `panfrost: resource modifier conversion failed: resource %p %s %ux%ux%u, plane %d of %u, modifier 0x%llx -> 0x%llx (%s): plane resource not created; the resource keeps its old layout (#%u of this kind)` | error，头 4 次与之后次数为 2 的幂时；修饰符转换无法创建新的平面资源（显存不足或设备已移除），括号里是调用方给的原因 |
| `panfrost: draw skipped: no compiled %s shader bound (vertex %p, fragment %p), mode %s, %u vertices x %u instances (#%u of this kind)` | warning，头 4 次与之后每 1024 次；直接绘制时顶点或片元槽为空（删掉仍绑着的着色器之后没有重绑），这一笔不画 |
| `panfrost_batch_init failed (group %u, context point %llu, is_init %d)` | error，每次；随后一行 `context marked failed (batch init)`，这次绘制或派发丢了，之后的等待报错 |
| `failed to allocate scratch-pad memory for stack` | error，每次；线程栈块取不到，本批不提交，随后一行 `context marked failed (thread local storage block)` |

`context marked failed` 一行的格式见 [Flush 与等待的参考](../flush-wait/reference.md)。

累计计数行的 `<来源>` 有三种，同一进程里累计值与上一行完全相同时不再写：

| 来源 | 什么时候写 |
|---|---|
| `new BO milestone` | 每新建 1,000 块 BO 写一行，最多前 10 行 |
| `device destroy` | 设备销毁时。D3D 用户态驱动在进程退出前销毁设备 |
| `BO create failed` | 缓存取不出、新建也失败时，跟在 `BO create failed` 一行之后 |

- 进程退出与本库卸载时不写：卸载回调在 `DLL_PROCESS_DETACH` 里执行，`mesa_logi` 经 `util/log.c` 的 `fprintf` 与 `fflush` 取 CRT 的流锁，被终止的线程若正持有这把锁，这一行写不出来，其后的卸载回调也不执行。OpenCL 前端（rusticl）在进程退出时不销毁设备，整个进程的总数取最后一行 `new BO milestone`。
- 一行内各项取自计数器的同一份拷贝。与上一行比较的比较权取不到时仍然写出，最坏多出一行重复的计数。

## 环境变量

| 名称 | 取值 | 缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `PAN_BO_CACHE_WAIT_MS` | 有界等待的上限（毫秒）；`0` = 不等 | 50 | 每次取缓存前读一次 | 只在 Windows 生效；没设、空串、不是数字、尾部有杂字符或溢出都用缺省值并写一次原因 |
| `PAN_BO_CACHE_BOUNDED_MAX` | 每批的大线程栈块（不小于 4 MiB）在缓存里同时忙的块数上限；`0` = 不设上限 | 4 | 每次取这类块未中时读一次 | 只在 Windows 生效；达到上限时取块的线程等最早的一块空闲。没设或空串用缺省值；不是非负整数也用缺省值并写一次原因。规则见 [设计](design.md#有上限的复用) |
| `PAN_BO_CACHE_BOUNDED_WAIT_MS` | 达到上述上限时等待的上限（毫秒）；`0` = 不等，直接新建 | 2000 | 同上 | 只在 Windows 生效；等满之后新建一块并写一行 `bounded reuse goes over its limit`。取值的处理同上 |
| `PAN_BO_CACHE_MAX_BYTES` | 进缓存的 BO 的大小上限（字节），十进制或 `0x` 开头的十六进制；`0` = 不设上限 | 268435456 | 每次放入缓存前读一次 | 只在 Windows 生效；超过上限的块引用归零时销毁，不进缓存、不让出。没设或空串用缺省值；不是数字、尾部有杂字符或溢出也用缺省值并写一次原因 |
