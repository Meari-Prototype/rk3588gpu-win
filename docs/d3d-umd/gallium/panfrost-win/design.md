# panfrost Windows 后端的设计

本文件写七个微模块的工作原理、提交的收账与锁顺序、上下文与组的对应，以及几处与上游不同的做法及理由。

## 概述

一个 D3D 设备建一个屏，一个屏一个 kmod 设备，一个 kmod 设备一个 VM。每个上下文有自己的提交栅栏，上下文里的 `{栅栏, 点}` 记最近一次提交，`pipe_fence` 是它的快照。每块 BO 记着各上下文读写它的点，CPU 与 GPU 两侧都按这份记录等。五个微模块按数据的产生顺序配合：设备打开与建屏（DEV）产出 kmod 设备与 VM；组与 tiler heap（GRP）在上下文里建组；一次提交（SUB）用组的句柄发命令并更新 `{栅栏, 点}`；栅栏对象（FENCE）把 `{栅栏, 点}` 拷成快照供等待；BO 槽与缓存（BOC）供命令流与批私有缓冲复用显存。多层目标的清除（CLR）与前五个不在一条数据链上：它规定清除入口怎样处理层数超过一个批上限的视图。

## 依赖的原因

屏、组与提交全部经 kmod 的 Windows 后端：建屏要收下运行时建好的 kmod 设备与 VM；组与 tiler heap 经 Escape 建；一次提交经组句柄入队，并在 GPU 上等别的上下文对本批 BO 的读写点。当 kmod 的设备、提交或同步后端尚未实现时，本模块既无从实现，也无法在开发板上验证。本模块依赖 `UMC-KMOD-DEV`（设备与 VM）、`UMC-KMOD-SUB`（提交）与 `UMC-KMOD-SYNC`（栅栏与同步）。

## D3D-GAL-PANF-DEV 设备打开与建屏

### 触发条件

当前端要为一个 D3D 设备建屏时，`d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen` 先用运行时回调建好 kmod 设备，再传入 gallium。

### 流程

1. `panfrost_wddm_screen_create`（`panfrost_drm_winsys.c`）不经 fd 建屏：`u_pipe_screen_lookup_or_create` 以 fd 为缓存键，Windows 没有 fd，每个 D3D 设备一个屏，不共享。
2. `panfrost_create_screen`（`pan_screen.c`）收下 kmod 设备，分配失败时连同 kmod 设备一起销毁。
3. `panfrost_open_device`（`pan_device.c`）把 kmod 设备的所有权转入，此后无论成败都由它或 `panfrost_close_device` 销毁。WDDM 设备的 `base.fd` 恒为 -1，此处清掉 `PAN_KMOD_DEV_FLAG_OWNS_FD`，免得 `pan_kmod_dev_cleanup` 对它 close(-1)。
4. 初始化紧凑 BO 槽表 `bo_slots` 与 `bo_slot_map`，供 BOC 使用。

### 生命周期

| 对象 | 建立 | 销毁 |
|---|---|---|
| 设备 | 屏建立时收下 kmod 设备 | 屏销毁时毁 VM 与 kmod 设备（`pan_device.c` 的 `panfrost_close_device`） |

- Windows 前端不持有 GLSL 类型缓存，tgsi_to_nir 与 blitter 着色器会在 `glsl_array_type` 断言。因此每屏引用一次 glsl 类型单例（`panfrost_create_screen`），拆屏时释放（`panfrost_destroy_screen`）。
- Windows 没有 DRM fd：`panfrost_drm_screen_create`、`panfrost_drm_screen_create_renderonly`、KMS dumb 缓冲入口都返回 NULL（`panfrost_drm_winsys.c`）。
- 线性图像的两项对齐按像素计：`linear_image_pitch_alignment` 与 `linear_image_base_address_alignment` 都取 64（`pan_screen.c` 的屏能力位）。每像素至少 1 字节，64 像素换算成字节恒是 64 字节的整数倍，满足 Mali v7 起线性布局 64 字节的行距对齐，也满足 Vulkan 驱动按 NT 句柄导入线性纹理时只收 64 字节整数倍行距的要求。基址那一项由 rusticl 当字节数核对 `host_ptr` 的对齐，64 字节与 Vulkan 驱动报的缓冲内存对齐同值。OpenCL 一侧的查询项与取值见[线性图像的对齐](../../../compute/opencl-features/extensions/README.md#线性图像的对齐)。

## D3D-GAL-PANF-GRP 组与 tiler heap

### 触发条件

上下文初始化时建组（`pan_csf.c` 的 `csf_init_context`）；上下文清理时先等栅栏，再销毁组与 tiler heap（`csf_cleanup_context`）。

### 流程

1. 上游 `drm_panthor_group_create` 的三个核掩码、`max_*_cores` 与队列参数原样填入 `pan_wddm_group_params`；`csf_wddm_group_create` 建一个 WDDM 上下文当组。
2. `vm_id` 在 WDDM 没有对应：hDevice 已隐含进程 VM。
3. 优先级从 drm 枚举（LOW=0..REALTIME=3）换成单值位（`csf_wddm_group_priority`）；WDDM 只收单个允许位。
4. tiler heap 经 Escape 建，出参写回描述符与 heap 集合，后面两处与上游共用。

- 一个上下文一个组，组只有一条队列：同一上下文的提交按提交顺序执行，提交栅栏到点 N 即点 N 及之前的提交全部完成。组句柄同时充当 GPU 等与信号的上下文。
- 同一 VM 上可以有多个上下文（OpenCL 每条命令队列一个）。VM 时间线的当前值按各组的完成顺序增长，到点不代表前序全部完成，因此不用它判 BO 空闲（见 SUB 与 BOC）。
- 清理时的等待对 `-ENODEV` 容忍：组故障后设备可能已判丢，等不到也要继续拆。
- 清理先等本上下文栅栏，再销毁组，最后销毁 tiler heap。记过提交失败时等待有上限（`CSF_CLEANUP_FAILED_WAIT_NS`，5 秒），超时之后继续拆：这时在途作业可能仍在用 tiler heap。内核销毁在槽的组时发 `TERMINATE` 并等固件应答，应答之后这个组不再执行、不再访问 tiler heap；内核销毁 tiler heap 时立即释放全部块，不检查是否仍在使用。因此组必须先销毁（`pan_sync_account.h` 的 `pan_csf_teardown_run`）。上游 panthor 的清理先销毁 tiler heap，是因为那里等上下文栅栏没有时限且断言成功（GPU 已空闲），次序无关。
- 建上下文失败时（组与 tiler heap 都已建之后的任一步，含 init 批交出之后等待失败）按同一次序拆：先销毁组，再销毁 tiler heap。组已按组级失败销毁时组号为 0，销毁组一步不调内核。

### 生命周期

| 对象 | 建立 | 销毁 |
|---|---|---|
| 组与 tiler heap | 上下文初始化时建 | 上下文清理时先等栅栏，再销毁组、后销毁 tiler heap |

## D3D-GAL-PANF-SUB 一次提交

### 触发条件

`csf_submit_batch`（`pan_csf.c`）提交一个批的命令流。上下文已丢失时直接返回失败，不向已毁的组提交。

### 提交的收账

| 步骤 | 做什么 | 失败时 |
|---|---|---|
| 取快照 | `pan_wddm_kmod_vm_sync_snapshot` 取 VM 时间线栅栏的快照，在获取 VM 锁之前 | 本次提交作废，返回 -1，不用 0 句柄去信号 |
| 收集等待集合 | `csf_submit_collect_wait_ops` 扫描本批的 BO：每块 BO 先过一遍"已让出"检查（`pan_wddm_kmod_note_offered_ref`），再把别的上下文尚未到点的读写点按上下文合并成一项（`pan_bo_wddm.c` 的 `panfrost_bo_collect_gpu_waits`）。本批写的 BO 等别人的读与写，只读的 BO 只等别人的写；本上下文自己的访问不等 | 内存不足时本次提交作废 |
| 取点与驻留 | 获取 VM 锁，取 VM 时间线的当前点，本批的信号点是它加一。对本批的每块 BO 记一次驻留引用，记录点是这个信号点（`csf_submit_record_resid_refs`）；已被逐出的导入分配随即 `MakeResident`，分页栅栏值并进 VM 的分页点（`csf_submit_resolve_resid_refs`），由随后的 GPU 等覆盖 | 解锁到原点，本次提交作废 |
| GPU 等 | `csf_submit_gpu_wait` 在本组上排 `pan_wddm_fence_wait_from_gpu`：各上下文的提交栅栏与点，加分页点；一次最多 32 个对象 [SDK: shared/d3dukmdt.h:1381]，多的分几次排（分页点排在第一批的第一个；分批是 `pan_bo_sync.h` 的 `pan_bo_sync_gpu_wait_batches`） | 解锁到原点，查组状态，返回错误码 |
| 提交 | `csf_wddm_group_submit` 把一条命令流提交至组 | 不信号，解锁到原点，栅栏与点不变，查组状态 |
| GPU 信号 | `csf_wddm_submit_finish` 发两次 GPU 信号，都排在这一批之后：先把 VM 时间线信号到新点，再把本上下文的提交栅栏信号到点加一。VM 信号失败时上下文信号照发；上下文信号失败且设备未移除时在 GPU 上再发一次 | 已交出的批不回滚，按 `pan_submit_account` 记账（见下） |
| 记点 | `csf_wddm_submit_finish` 解锁到新点，写 `{栅栏, 点}`。提交成功即前进，不论两次信号成败 | 提交失败或 noop 时不动 |
| 记访问 | `csf_attach_sync_points` 给本批的 BO 与批池、命令流块池的 BO 记一次访问：本上下文在本批的完成点读或写了它（`panfrost_bo_note_access`）。批池的 BO 按写记。有平铺资源活着时同时按写记进设备的 `gpu_va_sync`（`panfrost_device_note_gpu_va_access`）。提交成功即挂点，不论两次信号成败 | 不失败；记录已满时先在 CPU 上等任一项完成 |

- 记账规则（`pan_sync_account.h` 的 `pan_submit_account`）：作业交给 GPU 之后，一次信号失败也按已提交记账。本批的 BO 记上本批的完成点，这个点必须会到：要么有排在本批之后的 GPU 信号，要么由 CPU 在确认本批执行完或组已停下之后推到。不记点时 BO 留着更早的记录，回共用缓存后在本批执行完之前就被判空闲。
- VM 信号失败、上下文信号成功：CPU 等上下文点到（上限 5 秒），再把 VM 栅栏推到本批的 VM 点。超时按组级失败处理。
- 上下文信号失败（重发也失败）：没有确切的完成标志，按组级失败处理：先销毁组，再由 CPU 把上下文栅栏推到新点、VM 栅栏推到本批的 VM 点，记上下文失败并置未知复位；本批的 BO 挂完点之后重建上下文。组级失败与重建的规则见 [Flush 与等待的设计](../flush-wait/design.md) 的"提交成功而 GPU 信号失败"一节。
- 本上下文同时记为提交失败，之后的读回映射返回失败（`pan_resource_wddm.c` 的 `panfrost_ptr_map_wait_readback`），随后交出的快照带 `error`。
- VM 时间线仍每批推进一个点（kmod 的提交约定），驱动里的空闲判定都不用它：BO 按访问记录判，平铺资源按设备的访问记录 `gpu_va_sync` 判（有平铺资源活着时每次提交都记一项，`pan_context.c` 的 `panfrost_wddm_tile_wait_idle` 逐个上下文等），提交前的 GPU 等待按等待集合。
- 分页点并进同一次 GPU 等：绑地址时不再让 CPU 等分页完成。分页栅栏是"提交使用这些资源的命令之前"要同步的点 [SDK: shared/d3dukmdt.h:1484-1486]。

### 锁的顺序

- 快照在获取 VM 锁之前取：取快照本身要获取 VM 锁，锁内再取会自锁死。
- VM 锁从取点一直持到两次 GPU 信号排进，再按记账结果解锁（作业交出为信号点，否则原点），与 Linux 分支相同。提前解锁时同一 VM 上的另一个上下文会取到同一个信号点：两批的驻留引用记在同一个点上，先完成的一批把 VM 时间线推到这个点，老化逐出就可能逐出另一批仍在使用的导入分配。解锁时先预占信号点也不行：较晚取点的批可能先排进较大的值，较早的批再发较小的值：不带 `AllowFenceRewind` 时系统回 0xC000000D（`STATUS_INVALID_PARAMETER`），带时栅栏在执行时倒回到较小的值（见 [WDDM 同步对象的平台行为](../../../umd-common/kmod-win/sync/platform.md)）。
- 锁与解锁之间只调驻留记账与重新驻留、GPU 等、提交、GPU 信号几个入口，都不获取 VM 锁。重新驻留取驻留管理的 `ops_lock` 与状态锁，锁序是 VM 锁 → `ops_lock` → 状态锁；驻留管理的回调不取 VM 锁。只有已被逐出的导入分配才在锁内调 `MakeResident`，同 VM 的其他提交在取点处等这一次内核调用。GPU 等只排队，不阻塞。
- 收集等待集合与记访问都只取各 BO 的 `sync_lock`（`pan_bo.h`），这是最内层的锁：持锁时只读栅栏值、增减栅栏持有者的引用，不等待，不取别的锁。收集在获取 VM 锁之前，记访问在解锁之后。

## D3D-GAL-PANF-FENCE 栅栏对象

### 数据结构与归属

- Windows 没有 syncobj。每个上下文有一条自己的提交栅栏（monitored fence），由栅栏持有者 `panfrost_fence_holder`（`pan_fence.h`）带引用计数管理：上下文持一个引用，每个 `pipe_fence` 快照、每条 BO 访问记录、每个提交前的等待集合与保留表的每一项各持一个。最后一个引用释放时销毁同步对象（`pan_fence.c` 的 `panfrost_fence_holder_unref`）。
- 信号量（`semaphore_create` 建的可共享栅栏）与按 NT 句柄导入的栅栏的本地句柄只属于那一份快照（`pipe_fence_handle` 的 `owns_sync`），最后一个引用放掉时关掉（`D3DKMTDestroySynchronizationObject`）。归属判定写在 `pan_fence_life.h` 的 `pan_fence_last_ref_action`。
- 排进 GPU 的等待与信号由上下文另持快照一个引用，到上下文栅栏推过排入点加一才放（`pan_fence_life.h` 的 `pan_fence_keep`）。理由与规则见 [Flush 与等待的设计](../flush-wait/design.md) 的"栅栏为什么是快照"一节。
- `pipe_fence` 存 `{栅栏, 点}`、持有者的引用与 `error` 标记。点 0 表示没提交过，等待恒满足；`error` 表示建快照时上下文已记过提交失败或已丢失，等待返回失败。交出快照时把上下文上的失败标记取走（`pan_fence_wait.h` 的 `pan_fence_snapshot_take_failure`），重建成功的 init 批不清它。

### 流程

1. 提交成功时 `panfrost_fence_create` 把上下文的 `{栅栏, 点}` 拷成快照返回。
2. 快照不能返回 NULL：`panfrost_flush` 不查空。
3. `panfrost_fence_get_fd` 返回 -1，`panfrost_fence_from_fd` 返回 NULL：sync_file 与 fd 导入在 WDDM 没有对应物。

栅栏的等待语义与前端的同步口属于 [Flush 与等待](../flush-wait/README.md)（D3D-GAL-FLUSH）；上下文里的屏障栅栏字段见 `pan_context.h`。

## D3D-GAL-PANF-BOC BO 槽与缓存

### BO 槽查找

上游的批用句柄号直接索引 `batch->bos`，Windows 的 WDDM 分配句柄约 0x40000000，会让每批的访问表约 1 GiB、每次提交耗时数秒。因此 Windows 上 `batch->bos` 按紧凑槽号索引（`pan_device.h` 的 `pan_lookup_bo_by_slot`），`bo_slot_map` 映射槽号到 BO。

### BO 缓存的复用

panfrost 的 BO 缓存在用户态按 2 的幂分桶（4096 字节起，最大桶见 `MAX_BO_CACHE_BUCKET`）。引用归零的 BO 放进桶里；`panfrost_bo_create` 先取缓存，取不中才新建。每批的 64 KB / 32 KB / 4 KB 命令流与 tile 池都经过这条路。

#### 放入条件

引用归零的 BO 按下表决定进不进缓存，见 `pan_bo.c` 的 `panfrost_bo_cache_put`。

| 情形 | 处理 |
|---|---|
| 共享的 BO，或开了不缓存的调试开关 | 不进缓存，销毁 |
| 只有 GPU 地址的 BO | 不进缓存，销毁 |
| Windows 上大小超过 `PAN_BO_CACHE_MAX_BYTES` 的 BO | 不进缓存：先等 GPU 用完，再销毁。判定是 `pan_bo.h` 的 `panfrost_bo_cache_put_action` |
| 其余 | 进缓存；WDDM 后端按让出阈值把它让出给 VidMm |

- 上限缺省 256 MiB，`0` = 不设上限。等于上限的块进缓存。
- 设上限的原因：进缓存的块会被让出，VidMm 在系统内存紧张时丢弃它的内容。被丢弃的块收回复用时，由 VidMm 在分页队列上重新驻留，这一步的失败没有返回码，系统把设备置成错误态，进程里此后的工作全部失败。新建的块每一步都有返回码。开发板实测与规则的依据见 [设备与显存 › 显存让出与收回](../../../umd-common/kmod-win/device-memory/design.md#收回与等待的规则)。
- 超过上限的块每次申请都新建。建一块这样大的分配的开销远小于对它的一次读写。

#### 取出条件

判定抽成 `pan_bo.h` 的纯函数 `panfrost_bo_cache_entry_action` / `panfrost_bo_cache_miss_from_scan`，`pan_bo.c` 的遍历与单测调用同一份。

| 桶里的情形 | 处理 | 未中原因 |
|---|---|---|
| 一个条目都没有 | 立即新建 | `bucket empty` |
| 有够大的条目，但标志不同 | 立即新建：等也等不出合适的块 | `flags` |
| 只有不够大的条目 | 立即新建 | `other` |
| 有大小、标志都合适的条目，GPU 已用完 | 取出；先收回让出过的块，再返回调用方 | 命中 |
| 有大小、标志都合适的条目，但 GPU 还在用 | Windows 上再做一次有界等待；超时或设备丢失才新建 | `busy` |
| 条目大小、标志合适但收回失败（`make_unevictable` 返回 false） | 释放这块，继续在这个桶里找 | 取决于后面的条目 |

- 尺寸条件是"条目不小于请求"，不是相等；标志必须完全相同。桶里的第一个合适但忙的条目就停下，不再看后面的（上游按插入顺序认为越新的越忙）。带 `PAN_BO_BOUNDED_REUSE` 的请求例外，见下面的"有上限的复用"。
- "忙"只表示这一刻没等到，不代表块坏了；下一个申请可能就取到它。

#### 判空闲

- 取出前调 `panfrost_bo_wait(entry, 0, true)`；只有它返回 true 才允许把块交出去。超时 0 只读栅栏值，不进内核，在 `bo_cache.lock` 内调。
- Windows 上 `panfrost_bo_wait` 按 BO 的访问记录回答（`pan_bo_sync.h`）：每块 BO 记每个上下文一项 {栅栏持有者, 读点, 写点}，最多 8 项。CPU 要读时等各项的写点，要写、释放或复用时等读点（读点含写点）。各项的栅栏都到点才算空闲，读数饱和（设备丢失）按失败。语义与 DRM 时间线 syncobj 相同：上下文的栅栏到点即该上下文此前的提交全部完成 [参考: linux/drm/dma-fence-chain.c:164-176]。批池与命令流块池的 BO 也走同一份记录，被别的上下文从缓存取出之前要等原上下文完成。
- 阻塞等待持各项持有者的引用、放掉 `sync_lock` 之后调 `pan_wddm_fence_wait_from_cpu`（`pan_wddm_fence.c`）；返回 0 而读数没到点时再等一轮（同 `panfrost_wait_context_fence`）。等到之后去掉已完成的项。
- 记访问、CPU 等待与收集 GPU 等待集合的循环在 `pan_bo_sync.h` 的驱动循环一层（`pan_bo_sync_note`、`pan_bo_sync_wait_records`、`pan_bo_sync_collect_gpu_waits`），锁、栅栏读数、引用计数与等待原语经回调表传入；`pan_bo.c` 与主机单测调同一份。缓存取出的循环同样在 `pan_bo.h` 的 `panfrost_bo_cache_fetch_core`。
- 记访问时先去掉已完成的项；仍有 8 个上下文在途时，先在 CPU 上等其中任一项完成再记，不丢记录。设备丢失而等不到时这一次不记，写一行原因（`BO access not recorded`）。
- 阻塞那趟取出在锁外等：把合适但忙的第一块从桶与 LRU 摘下、放开 `bo_cache.lock` 再等。等到且收回成功就交出；没等到放回桶头与 LRU 头；收回失败就释放（`pan_bo.h` 的 `panfrost_bo_cache_after_wait`）。等待期间别的线程的放入与取出照常进行。
- 超过上限的大块在 `bo_map_lock` 之外等 GPU 用完再释放（`panfrost_bo_unreference`）；只有 GPU 地址的 BO 不等，它不进批次的 BO 表，GPU 空闲的等待由前端在销毁资源之前完成（`panfrost_wddm_tile_wait_idle`）。`bo_map_lock` 与 `bo_cache.lock` 内都没有阻塞等待。
- 有界等待只在 Windows 上做，且只等"完成点已经提交给内核"的忙块。等待前在 `bo_cache.lock` 内读候选块访问记录里最大的读写点、该记录项的监视栅栏当前值与该时间线已提交给内核的最大点（`pan_bo_wddm.c` 的 `panfrost_bo_cache_probe_busy`；已提交的最大点查 `pan_wddm_fence.c` 的信号记账，入口 `pan_wddm_fence_submitted_max`）。点没提交（`pan_bo.h` 的 `panfrost_bo_cache_point_submitted`）时它的信号包没有排进内核，下次提交刷新之前栅栏不会到它，等到上限也只是白等：跳过等待、计数 `wait_skipped_unsubmitted` 并写一行原因，直接新建（上游在"取不中就新建"上同样不等）；点已提交才等。
- 等待上限由 `PAN_BO_CACHE_WAIT_MS` 覆盖，缺省 50 ms，`0` = 不等（回到不做有界等待的行为）；没设、空串、不是数字、尾部有杂字符或溢出都用缺省值并写一次原因。等待超时、设备丢失都回落到新建，绝不会把还在 GPU 上用的块交出去。超时那一行带三个读数：`point`（候选块最大的读写点）、`fence_now`（该时间线监视栅栏当前值）、`submitted`（该时间线已提交给内核的最大点）；读数取自等待之前，等待期间缓存可能变化，只作诊断。
- 只有"有合适的块但忙"才等；桶里没有、标志不符、大小不符都不等。Linux 后端的行为不变：非阻塞取不中就直接新建，只有分配失败才采用原来那趟无限等待。

#### 有上限的复用

适用对象：Windows 上每批的线程栈块里不小于 4 MiB 的块。`pan_job.c` 的 `panfrost_batch_get_scratchpad` 建这样的块时带 BO 标志 `PAN_BO_BOUNDED_REUSE`；判定是 `pan_batch_mem.h` 的 `pan_batch_stack_block_is_large`。其余 BO（含更小的线程栈块、工作组共享内存块）按上面的规则取，行为不变。

问题：

- 线程栈块每批取一块，批提交之后放回缓存；GPU 执行完那一批之前它一直是忙的。提交积压时，在途的每一批各占一块。
- 块的大小是每线程栈上取 2 的幂、乘每核线程数、乘核号范围（`src/panfrost/lib/pan_scratch.c` 的 `pan_get_total_stack_size`）。开发板每核 2048 个线程、核号范围 19：每线程栈 1025～2048 字节时一块是 79,691,776 字节（约 76 MiB）。
- 开发板实测（Miracast 投屏，开发板为源端）：投屏进程的每批在 GPU 上执行的时间中位约 68 ms、最大 266 ms，提交排队约 5 s。约一半的取块等满 50 ms 后新建，20 s 内新建 27 块，缓存里积到 28 块约 2.1 GB。每块的建立与销毁各约 40 个分页包（每 2 MiB 一条页表更新），分页包之前系统先抢占正在执行的提交。
- 上游在同一处遇忙就新建。Linux 上新建一块是一次 ioctl 加一次映射，没有分页包与抢占的代价。

规则（`pan_bo.c` 的 `panfrost_bo_create`，判定是 `pan_bo.h` 的 `panfrost_bo_cache_plan_busy`）：

1. 非阻塞取一次。带这个标志的请求扫完整个桶：忙块后面有空闲的同类块就取它；没有时得到桶里"标志相同、大小合适而仍忙"的块数。这类块提交之后就回缓存，在途的块都在缓存里，这个数就是在途的块数。
2. 忙块数少于上限：与普通块相同，在最早放入的忙块上等 `PAN_BO_CACHE_WAIT_MS`，没等到新建。
3. 忙块数达到上限：在最早放入的忙块上最多等 `PAN_BO_CACHE_BOUNDED_WAIT_MS`，等到就复用。等待在取块的线程上（批提交时），因此在途的批不超过上限，积压转为提交线程的等待。
4. 达到上限而没取到块时新建一块，块数超过上限，写一行 `bounded reuse goes over its limit` 并计数 `bounded_over_limit`。原因有三种：等满上限或设备丢失；最早的忙块的完成点没提交给内核；等待被关掉（开关为 0）。申请不因上限而失败，提交线程最长阻塞一个等待上限。

取值：

| 项 | 缺省值 | 依据 |
|---|---|---|
| 大块的下限 | 4 MiB（`PAN_BATCH_STACK_LARGE_BYTES`） | BO 缓存最大一个桶的起点（`pan_device.h` 的 `MAX_BO_CACHE_BUCKET`）。上游把不小于它的分配归进同一个桶，注释称为巨大的分配。 |
| 块数上限 | 4（`PAN_BO_CACHE_BOUNDED_MAX`，`0` = 不设上限） | 没有规范出处，是可调参数。来由：开发板实测抢占时硬件队列里同一进程有 2 个提交，加正在建的一批与一块余量；投屏一帧约 4 批。 |
| 达到上限时的等待 | 2000 ms（`PAN_BO_CACHE_BOUNDED_WAIT_MS`，`0` = 不等） | 取 `TdrDelay` 的缺省值 2 秒：已提交的一批执行超过它，系统按超时复位 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-registry-keys.md:55,61]。同样是可调参数：排在别的进程的提交之后的时间不计入 `TdrDelay`。 |

- 上限按块数计。总量是上限乘块的大小：79,691,776 字节的块、缺省上限时约 304 MiB。
- 带标志的块只与同类互相复用：标志参与缓存的标志比较，同样大小的普通块不会被线程栈的请求取走，反之亦然。`pan_bo.h` 用 `static_assert` 核对 `PAN_BO_BOUNDED_REUSE` 独占一位、不与其余 BO 标志重叠：重叠时别的 BO 也会按有上限的复用取块。
- 同一设备的两个线程同时判定为"少于上限"时各建一块，块数可以多出一块。
- 大小超过 `PAN_BO_CACHE_MAX_BYTES` 的线程栈块不进缓存（见放入条件），缓存里没有它的忙块，上限对它不起作用，每批新建。曲面细分四边形域的块（304 MiB）属于这种。
- 与上游不同之处有三条：遇忙且达到上限时等待而不新建；带标志的请求不在第一块忙块上停；带标志的块不与普通块互换。三条都只对带标志的块生效，原因都是本平台新建与销毁一块的代价。别的后端不带这个标志。

#### 过期淘汰

- 放入缓存时同时做过期淘汰。LRU 顺序上，最近 2 秒用过的不动（上游的 1 秒 + 2 秒整秒余量）；过期但 GPU 还在用的留下；过期且空闲的才 `panfrost_bo_free`。
- 全部淘汰分两种：设备销毁时 GPU 已经不在，忙的也释放；分配失败这条路径上 GPU 还在用，只释放空闲的。
- 释放一块仍记为已让出的分配时 VidMm 怎样收尾未验证 [推断]。

## D3D-GAL-PANF-CLR 多层目标的清除

### 层数上限的来源

- 一个批最多绑 256 层（`pan_viewport_array.h` 的 `PAN_MAX_LAYERS`）。帧缓冲描述符的层号字段（Internal layer index 与 frame_argument）只有 8 位，tiler 描述符的 Layer count 也是 8 位。
- 绑定的视图超过 256 层时，批次只绑前 256 层（`pan_job.c` 的 `panfrost_batch_init` 与 `panfrost_batch_to_fb_info`），`pan_cmdstream.c` 的 `panfrost_log_layer_limit` 每进程写一行警告。
- 三维纹理的每个切片算一层，二维数组的每个元素算一层。屏报的数组上限是 2048 层，三维纹理的深度可以更大，两者都能超过 256。

### 清除怎样走到分层绘制

1. `pipe_context::clear_texture` 用 gallium 的通用实现 `u_default_clear_texture`。屏同时报 `vs_instanceid` 与 `vs_layer_viewport` 时，它为整个层范围建一个视图，调一次 `clear_render_target` 或 `clear_depth_stencil`；屏不报 `vs_layer_viewport` 时，它逐层各调一次。
2. `panfrost_clear_render_target` 与 `panfrost_clear_depth_stencil` 把视图交给 u_blitter。视图多于一层时，u_blitter 绑定整个视图，用实例化绘制画一次，顶点着色器把实例号写成层号。
3. 屏报 `vs_layer_viewport`（顶点着色器可以写层号与视口号）之后，第 1 步由逐层变为一次绑定全部层。层数超过 256 时，第 2 步的那一次绘制只写到前 256 层，其余层保持原值。

OpenCL 的 `clEnqueueFillImage` 经 rusticl 的 `clear_texture` 进入第 1 步。开发板实测：填充深度 402、268、409 的三维图像，都只有前 256 层被填到。D3D11 的 `ClearRenderTargetView` 直接调 `clear_render_target`，从第 2 步进入。

### 分段

- `panfrost_clear_render_target` 与 `panfrost_clear_depth_stencil` 把视图的层范围按顺序切成段（`pan_clear_layers.h`）。每段保存一次状态，交给 u_blitter 清一次。各段相接、不重叠，合起来正好是原范围。
- 段长取决于能否分层绘制：屏同时报 `vs_instanceid` 与 `vs_layer_viewport` 时每段最多 256 层；否则 u_blitter 一次只清第一层 [参考: src/gallium/auxiliary/util/u_blitter.c:328-330、2424-2429]，于是每段一层、逐层清。panfrost 只在几何着色器模拟打开时报 `vs_layer_viewport`，`RK_GS=0` 时逐层清。
- 层数不超过 256 时只有一段，段的起止层是视图的原值，交给 u_blitter 的视图与不分段时逐字段相同。
- 分段放在这两个入口里，不放在 `clear_texture` 里：所有前端的视图清除都经过这两个入口，一处修改即可覆盖。
- 出现多于一段的清除时，每进程写一行 info（见 [reference.md](reference.md)）。分段后每个批都不超过 256 层，上限的警告行不再出现。

### 整帧清除

`panfrost_clear`（`pipe_context::clear`）清当前绑定的帧缓冲。帧缓冲层数（各附件层数的最小值，`pan_job.c` 的 `panfrost_fb_layer_count`）超过 256 时，批次自带的清除与全屏四边形都只写前 256 层，因此改为逐个附件调上面两个入口，每个附件清前"帧缓冲层数"层。不超过 256 层时路径不变。

### 不能分段的路径

应用自己的绘制写到超过 256 层的目标时，各层的内容由应用的着色器决定，驱动不能把一次绘制拆成几段。这类批次仍只绑前 256 层，并写上限的警告行。

### 其他会绑定多层目标的内部路径

| 路径 | 一次绑定的层数 | 结论 |
|---|---|---|
| `panfrost_blit`（u_blitter 的 `util_blitter_blit`）与 `resource_copy_region` | 目标逐层绑定，每次 1 层 | 不受上限影响 |
| mip 生成（`util_gen_mipmap`） | 逐层 blit，每次 1 层 | 不受上限影响 |
| 格式合法化与 AFBC、AFRC 转换的内部拷贝（`pan_resource_modifier_convert`） | 经 blit，目标逐层绑定 | 不受上限影响 |
| D3D11 的 `ClearView` 与按矩形清除 | 整个视图交 `clear_render_target` | 由分段覆盖 |
| D3D11 的 `ClearRenderTargetView`、`ClearDepthStencilView` | 整个视图 | 由分段覆盖 |
| D3D11 绑定超过 256 层的渲染目标后绘制 | 整个视图 | 只绑前 256 层，写警告行 |

## D3D-GAL-PANF-RES 资源的映射、拷贝与布局查询

### 映射的路径

| 资源 | 映射方式 |
|---|---|
| 线性、16x16 交错布局 | 直接映射 BO；交错布局经 CPU 中转缓冲软件转换 |
| AFBC、AFRC | 经线性暂存资源：读映射之前 GPU blit 进暂存资源，写映射在 unmap 时 blit 回去 |
| 只有 GPU 地址的平铺资源 | 经暂存资源：纹理能 blit 就 blit，blit 不了的（块压缩、不可渲染的格式）按块拷贝；缓冲用 GPU 缓冲拷贝 |
| 导入模板带 `PIPE_RESOURCE_FLAG_UNMAPPABLE` 的共享分配 | BO 置 `PAN_KMOD_BO_FLAG_NO_MMAP`，`panfrost_bo_mmap` 拒绝；经暂存资源，同上 |

- 判定在 `pan_resource_access.h` 的 `pan_map_uses_staging`。经暂存资源的资源不接受 `PIPE_MAP_DIRECTLY`。
- 交错布局的 CPU 中转缓冲用 `ralloc_size` 分配，只保证 malloc 的对齐：32 位进程 8 字节，64 位进程 16 字节（`util/ralloc.c` 的 `HEADER_ALIGN`）。软件转换（`src/panfrost/shared/pan_tiling.c`）对 16 字节的像素与压缩块（`R32G32B32A32`、BC2/BC3/BC5/BC6H/BC7、ASTC 等）假定的对齐不超过这个值（`pan_tiling.h` 的 `PAN_TILING_MAX_ASSUMED_ALIGN`）。按 16 字节假定时，编译器生成要求 16 字节对齐的 SSE 存取（`movaps`），32 位驱动映射这些格式的交错纹理时访问违例。
- 建暂存资源之前核对往返做得了（`panfrost_staging_roundtrip_ok`）：两个方向都能 blit（u_blitter 只看格式、目标与采样数，按暂存资源的模板判，不用先建），或者能按块拷贝（`pan_copy_blocks_ok`，暂存资源是线性布局）。都不行时（例如 AFBC 的不可渲染格式）映射回 NULL，写一行原因（资源、格式、修饰符、级与盒，`pan_resource_map_fail.h` 的 `PAN_MAP_FAIL_STAGING_COPY`），同一原因之后只计数；不走到 `panfrost_blit` 的 `UNREACHABLE`。`resource_copy_region` 的 CPU 回退判"能不能经 CPU 映射"用同一判据。
- `PIPE_USAGE_STAGING` 的非深度模板纹理按线性建（`pan_staging_is_linear`）：它只给 CPU 读写，交错或压缩布局每次映射都要转换 [参考: src/gallium/drivers/freedreno/freedreno_resource.c 的布局选择]。
- `PIPE_MAP_DONTBLOCK`（前端的 `D3D10_DDI_MAP_FLAG_DONOTWAIT`）在会阻塞时返回 NULL，前端报 `DXGI_DDI_ERR_WASSTILLDRAWING`。经暂存资源的写映射不等任何东西；读映射看写原资源的批：待提交的批异步交出后返回会阻塞，已提交的按原资源 BO 的访问记录判，平铺资源没有 BO，按本上下文的提交栅栏判（`panfrost_map_would_block`）。
- 16x16 交错布局的纹理整幅写入若干次后改成线性布局。线性布局比原 BO 大时先新建 BO，无法新建时保留交错布局写回，并写一行原因（`pan_resource_map_fail.h` 的 `PAN_MAP_FAIL_LINEAR_CONVERT_BO`）。
- 经暂存资源的读映射与直接映射的读回用同一判定（`panfrost_ptr_map_wait_readback`）：本上下文记过提交失败，或等暂存资源的拷贝完成失败时，暂存资源里不是结果，映射返回 NULL，按未知复位上报（来源 `read-back-refused`），写一行原因（`PAN_MAP_FAIL_READBACK_WAIT`）。
- 写者按整份分配查，不按资源对象查：一份分配被拆成几个资源对象时（视频格式资源按平面导入的 `alias[0]`/`alias[1]`、`compact[]`、`packed422` 共用一块 BO），映射其中一个别名之前，同一块 BO 上另一个别名的写批也要交出（`pan_job.c` 的 `panfrost_batch_writing_rsrc`，判定是 `pan_resource_access.h` 的 `pan_writer_is_same_alloc`；`panfrost_any_batch_writes_rsrc`、`panfrost_flush_writer` 与写批登记时的冲刷都经它）。读方本来就按 BO 判（`panfrost_batch_uses_resource`），"等"这一半边不用改。第一次按别名命中时写一行原因（映射的资源、写者资源、分配句柄与原因），之后只按 2 的幂计数；没有这一行时，读回映射是等到了别名的写批，还是恰好没有写批，日志上看不出。
- 带 `PIPE_MAP_DISCARD_RANGE` 且盖住整个资源的映射按"旧内容作废"处理，判定在 `pan_resource_access.h` 的 `pan_map_can_discard`：非同步映射、持久映射与共享 BO 不作废；没有 BO 的资源（只有 GPU 地址的平铺资源）也不作废，解除映射时按保留旧内容处理。
- 修饰符转换（`pan_resource_modifier_convert`，AFBC 转交错或线性、加 sparse 位）无法创建新的平面资源时（显存不足或设备已移除），放掉已建的平面，写一行原因（资源、格式、尺寸、平面号、新旧修饰符），原资源的布局与 BO 不变。

### 换 BO 时的属主

属主是分配日志里记的 D3D 资源句柄（`SetAllocationOwner`）：一块 BO 换上新分配时，日志里应当是一次资源重命名，旧映射报解除、新映射报建立。属主跟着旧 BO 一起消失，因此换 BO 的路径在放掉旧 BO 之前读出属主，换上新 BO 之后写回（`pan_wddm_kmod_bo_owner`、`pan_wddm_kmod_bo_set_owner`）。采用这一做法的路径：

- `panfrost_linear_convert_prepare`：16x16 交错布局改成线性布局时新建 BO。
- `pan_resource_modifier_convert` 不建影子的一支：换上新修饰符的 BO。
- `panfrost_ptr_map` 的 `PIPE_MAP_DISCARD_WHOLE_RESOURCE`：丢弃旧内容时新建 BO。

不继承时新 BO 的属主为 0，分配日志里这次重命名断成一次解除加一次新建，按资源统计的用量与生命周期随之对不上。

### resource_copy_region

`panfrost_resource_copy_region` 先走 GPU [参考: src/gallium/drivers/freedreno/freedreno_blitter.c 的 fd_resource_copy_region、src/gallium/drivers/radeonsi/si_blit.c 的 si_resource_copy_region 与 si_gfx_copy_image]：

1. 缓冲到缓冲：计算着色器拷贝。一个线程拷 16、4 或 1 字节，取两边地址与长度都能整除的最大单元（`pan_copy_buffer_unit`）；两边经全局缓冲登记进批次，按写记。地址取 `plane.base`，平铺缓冲同样可用。着色器每上下文每种单元一份，挂在上下文的 ralloc 树上，上下文释放时删除。
2. 纹理到纹理：u_blitter blit。视图格式按 `pan_copy_view_format` 取：两边同一格式族、不是浮点与 SNORM 时用去掉 sRGB 的格式；其余换同字节数的 UINT，逐位保留。深度模板只按原格式拷。
3. blit 不了的纹理（块压缩格式不能作渲染目标，96 位等格式不能渲染）：计算着色器按块拷贝（`panfrost_copy_blocks_gpu`）。一个"块"是块压缩格式的一个压缩块或非压缩格式的一个像素，一个线程拷一个块，按 4、2 或 1 字节的单元搬。两边各按自己的布局寻址（`pan_resource_layout.h` 的 `pan_block_offset`）：线性是 `by × 行距 + bx × 块字节数`；16x16 交错按微块排，微块边长块压缩 4 个块、非压缩 16 个像素，微块内的次序与 `src/panfrost/shared/pan_tiling.c` 的 `bit_duplication`、`space_4` 相同。能不能做按 `pan_resource_access.h` 的 `pan_copy_blocks_ok` 判：两边都是单平面、单采样，布局是线性或 16x16 交错，块字节数相同且是 1、2、3、4、6、8、12、16 之一。块的宽高可以不同（块压缩格式与同块字节数的非压缩格式之间），坐标各按自己的块宽高换算，盒的宽高不足一个块时向上取整。AFBC、AFRC 的块在压缩数据里，没有按块的地址，不采用这一条；它们只用于能渲染的格式，由第 2 步处理。目标这一级标为有内容，校验和作废。
   - 不按 UINT 视图 blit 的原因：16x16 交错布局里块压缩格式的微块是 4x4 个块，UINT 视图的微块是 16x16 个像素，两者寻址不同，视图与别名资源都读不对。PanVK 因此把需要 UINT 视图的块压缩图像建成线性 [参考: src/panfrost/vulkan/panvk_image.c 的 `VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT` 一段]；平铺资源的布局固定为交错，不能改成线性。radeonsi 的 `si_compute_copy_image` 靠描述符把块压缩格式按 UINT 读，Mali 没有对应的手段 [参考: src/gallium/drivers/radeonsi/si_compute_blit.c 的 si_compute_copy_image]。
4. GPU 拷贝都做不了时（采样数不同、AFBC 与块字节数不同的格式之间等）退回 `util_resource_copy_region`。两边有一边要经暂存资源映射、又不能往返（`panfrost_staging_roundtrip_ok`）时没有回退，写一行原因（两边的格式、修饰符、有没有 BO、级与盒）后不拷，之后只计数。

### 布局查询

`panfrost_resource_get_param` 按 panfrost 排出的布局给值（`pan_resource_layout.h`）：

| 参数 | 值 |
|---|---|
| `PIPE_RESOURCE_PARAM_STRIDE` | 该级一行像素（块压缩是一行块）的字节数。交错布局里一行微块的字节数是它乘微块高（非压缩 16，块压缩 4） |
| `PIPE_RESOURCE_PARAM_OFFSET` | (level, layer) 的起点相对资源起点的字节偏移：该级起点加 layer 个层距 |
| `PIPE_RESOURCE_PARAM_LAYER_STRIDE` | 数组、立方：整条 mip 链的层距；3D：该级的切片距离 |

- 级号或层号越界时返回 false。
- 建平铺纹理时逐级核对布局满足前端拆块的前提：各级逐级相接、行距按 4096 对齐、切片距离等于行距乘微块行数、层距按 64 KiB 对齐且不短于一条 mip 链、最后一层不超出预留段（`pan_gpu_va_layout_check`）。不符时拒绝建立，写出第一处不符的级、字段与取值。

## 并发与失败路径上的判定

本节收几处只在并发、失败或角落路径上执行的判定：它们不改正常路径的结果，改错了却会在开发板上表现为读到没写完的数据、崩溃或等待白等，因此单独写明做法与理由。

### 访问记录的锁

- `panfrost_bo` 的 `sync_lock` 保护各上下文的访问记录（BOC 一节的判空闲）。新建 BO 的三条路径都显式 `simple_mtx_init(&bo->sync_lock, mtx_plain)`：`panfrost_bo_alloc`、`panfrost_bo_create_gpu_va`、`panfrost_bo_attach_imported`。三处都在 BO 能被别的线程查到之前（占槽号、写进 `bo_slot_map` 之前）。
- 导入命中已存在的 BO（`panfrost_bo_track_kmod_bo` 走的那一支）不重设锁：那块 BO 可能正被别的线程持着，重设会把持有者的状态清掉。从缓存取回的 BO 不是新建，同样不重设。
- 释放路径不调 `simple_mtx_destroy`：它只在非 `NDEBUG` 构建里把值写成一个无效值，紧接着被释放路径的 `memset(bo, 0, sizeof(*bo))` 盖掉，没有意义。
- 显式初始化的原因：BO 放在稀疏数组里（零初始化），释放路径与失败路径把它 `memset` 成 0。futex 版本的 `simple_mtx_t` 只有 `val`、0 恰是未上锁；非 futex 版本（`THREAD_SANITIZER`）靠 `util_call_once` 在第一次加锁时初始化。两种实现都能用，都是零初始化的巧合，不写初始化在换实现或换构建选项时就会出问题。

### 服务器等待表满

`panfrost_server_wait_record`（`pan_fence.c`）在表满时只放弃本次一项，不清表：

1. 读各项当前值，按 `panfrost_server_wait_prune` 移出已到点的项（与映射前同一做法）。
2. 读到 TDR 饱和值：设备已丢，写原因（项数、本次的句柄与点、等待返回值），不记本次一项。映射入口读到同一个饱和值，按设备丢失失败返回。
3. 移出之后有空位：记下本次一项。
4. 仍满：在 CPU 上等**任意一项**到点（`pan_wddm_fence_wait_from_cpu` 的 `wait_any` 为真），时限 `PAN_SYNC_FALLBACK_WAIT_NS`（5 秒）；等完回到第 1 步。
5. 等待回 `-ENODEV`：同第 2 步。
6. 等过一轮仍满：写原因（项数、本次的句柄与点、等待返回值），不记本次一项。

判定是 `pan_server_wait.h` 的纯函数 `pan_server_wait_full_action`，主机单测调同一份。

- 不清表的原因：清掉未到点的项之后，映射入口（`panfrost_ptr_map`）不再等它们，CPU 读到 GPU 还没有写完的数据，而且没有记录。改前就是这样：限时等待超时或设备丢失之后清表再加，没到点的项被丢掉。
- 不改成无限等的原因：排了一个永不满足的等待的上下文（`-destroyhang` 那一类）会把命令线程挂住；时限与组级失败补救取同一份。
- 等任意一项而不是等全部：一项到点就说明服务端的进度在走，移出一项就有位置；等全部会把最慢的一项等成时限。
- 放弃的那一项没记下，它对应的等待仍排在 GPU 上（保留表持着快照），只是 CPU 路径的命令（填充、读映射、写映射）不再为它等。

### 组失败收尾：先让排着的等待失效，再销毁组

`panfrost_context_fail_group`（`pan_context.c`）的次序：

1. 把等待表（`pan_server_wait.h`）里未到点的项由 CPU 推到点，再交引用、清表（`pan_server_wait_invalidate`，推点走 `pan_wddm_fence_signal_from_cpu`）。
2. 销毁组：`D3DKMTDestroyContext` 里 dxgkrnl 先等这个上下文已交出的作业做完，再发 `TERMINATE` 等固件应答。
3. CPU 把上下文栅栏推到 `ctx->point`，`extra` 不为空时再推到它的点；记上下文失败与复位状态，由调用方重建。

- 第 1 步的理由：`fence_server_sync` 排进组里的 GPU 等待由对方进程推进；对方不再信号时它永不满足，组里被它扣住的作业永远不执行完，第 2 步要等的那段作业也就永远不完成。推点让这些等待满足，收尾之后本上下文不再留下永不满足的等待。
- 判据：收尾之后等待表已清、每一项的栅栏读数都已到点。主机单测 `pan_server_wait_test` 的 `test_invalidate_unreached`、`test_invalidate_skips_reached`、`test_invalidate_empty` 逐项断言（已到点的项不推、推过的项当前值到点、引用放掉一次）。
- 推的是别人进程的信号量：组已经按失败收场，前端按设备移除或上下文复位上报，这一侧没有别的办法让排着的等待满足。
- 第 1 步只覆盖本上下文记着的等待（`fence_server_sync` 排的跨进程等待）。作业被等别的上下文栅栏（`pan_csf.c` 的 `csf_submit_gpu_wait` 排的等待集合）或分页点扣住时没有可推的对象：销毁组是作废这些等待后返回还是一直等它们，仍未上板验证，步骤见 [testing.md](testing.md) 的"组失败收尾时不留下永不满足的等待"。

### 设备打开失败的回滚

`panfrost_open_device`（`pan_device.c`）按对象是否已初始化分三段收尾，`panfrost_close_device` 成功之后按同一次序拆：

| 标号 | 跳到这里的情形 | 拆什么 |
|---|---|---|
| `err_free_all_state` | sample positions 分配失败 | `submit_lock`、两个 BO、BO 缓存全部淘汰、`gpu_va_sync` 的引用与锁、`bo_cache.lock`、两个稀疏数组、槽位分配器 |
| `err_free_device_state` | tiler heap 分配失败（`submit_lock` 此时未初始化） | 同上，但不拆 `submit_lock` |
| `err_free_kmod_dev` | 更早的失败（认不出型号、建 VM 失败） | 解码上下文、VM、kmod 设备 |

- 两个 BO 与 BO 缓存必须在这里拆：`panfrost_bo_unreference` 放掉的 BO 进 BO 缓存，缓存不淘汰就随设备指针一起丢掉，块与它们的 kmod BO 都泄漏。
- 调用方（`pan_screen.c` 的建屏函数）在 `panfrost_open_device` 失败后只 `ralloc_free` 屏、不调 `panfrost_close_device`，所以回滚必须在这里拆全。

### 上下文的优先级掩码

`panfrost_create_context`（`pan_context.c`）读 `PAN_MESA_PRIO` 之后先清掉三位优先级再或上选项：`flags &= ~(PIPE_CONTEXT_LOW_PRIORITY | PIPE_CONTEXT_HIGH_PRIORITY | PIPE_CONTEXT_REALTIME_PRIORITY)`。选项的语义是按它给的那个优先级覆盖调用方要的优先级位、其余标志全部保留；上游这里写成不带 `~` 的与，等于把其余标志清空、留下调用方原来的优先级位，选项反而不起作用。

### 栅栏等待的收尾

`panfrost_fence_finish`（`pan_fence.c`）在有限或无限时限那一路循环等待，时限只在进入时换一次绝对时间：

1. 判定为设备丢失（`-ENODEV`、TDR 饱和值）：写原因、记复位状态与 `fence->error`，回假。
2. 判定为完成：置 `signaled`，回真。
3. 未完成而等待回了 0（读数落后于点）：时限是无限或未到时 `os_time_sleep(1000)` 再等一轮（与 `panfrost_wait_context_fence` 同一做法），时限已到回假。
4. 未完成而等待回了非 0（`-ETIMEDOUT`）：回假，不当设备丢失——有限时限的超时是正常结果。

判定是 `pan_fence_wait.h` 的纯函数 `pan_fence_wait_should_retry`。改前只等一次就按判定收尾：读数落后时回"未完成"，调用方给的是无限等待也拿到假。

### 绝对超时的饱和加

相对时限换绝对时限用 `pan_fence_wait.h` 的 `pan_abs_timeout_sat`，与 `src/util/os_time.c` 的 `os_time_get_absolute_timeout` 同一口径：时限本身是无限（`OS_TIMEOUT_INFINITE`，与头里的 `PAN_FENCE_WAIT_INFINITE` 同值）或大于 `INT64_MAX`、或者和会超过 `INT64_MAX` 时回无限。`panfrost_wddm_context_sync`（`pan_context.c`）用它。

- 直接写 `t0 + timeout_ns` 时，前端交 `OS_TIMEOUT_INFINITE` 要等空闲的那一次会回绕成 `t0 - 1`，等待当场超时，什么都没等。
- 这个头不包含 `util/`，主机单测也不链接它，所以 `OS_TIMEOUT_INFINITE` 在这里另写一份同值。

### 几何链的顶点软件变体判空

`panfrost_gs_plan_init`（`pan_gs.c`）取前置顶点着色器的软件变体之前判空：`p->vs_sw = (vs && vs->vs_sw && vs->vs_sw->bin.gpu) ? vs->vs_sw : NULL;`。

- 应用绘制那一路由 `panfrost_gs_draw_supported` 判过"没有顶点着色器就不画"，细分输入（`in->from_tess`）不经过它：那时顶点着色器可能没有绑定，也可能没有软件变体（第一段由域的软件变体代替），不判空就是空指针解引用。
- 为空时这一级的程序不派发，几何着色器读到的输入是安全页上的 0。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| kmod 设备由调用方建好传入 | WDDM 没有设备文件，D3D 前端只能经运行时回调建。因此设备传入即归 gallium，成败都由它销毁。 | 驱动自己打开设备 | `pan_device.h` 的 `panfrost_open_device` |
| 栅栏用值快照 | Windows 没有 syncobj。快照存 `{栅栏, 点}` 并持栅栏持有者的引用，可以比上下文活得久。 | 每个快照建一个内核同步对象 | `pan_fence.h` |
| BO 空闲按每上下文的读写点判 | VM 时间线由同 VM 的所有组推进，先完成的组把读数推过别的组的点，"到点"不再代表前序完成。每上下文的提交栅栏按本上下文的提交顺序完成，与 DRM 时间线 syncobj 的语义相同。 | 只等 VM 时间线；每次提交在 GPU 上先等前一个 VM 点（组间串行） | `pan_bo_sync.h`；[参考: linux/drm/dma-fence-chain.c:164-176] |
| 上下文栅栏与 `pipe_fence` 分开 | `pipe_fence` 只是快照，可活过提交。因此两者各存各的。 | 两者共用一个对象 | `pan_fence.c` 的 `panfrost_fence_create` |
| 批里按槽号查 BO | WDDM 句柄约 0x40000000，直接索引会让每批约 1 GiB。因此改按紧凑槽号索引。 | 扫描句柄地址空间 | `pan_device.h` 的 `pan_lookup_bo_by_slot` |
| 只编 v10、v12、v13 | 目标机是 Mali-G610；低架构入口在 Windows 不存在。因此 v4～v9 的屏初始化入口不编，落在 default 分支销毁屏。 | 全架构都编 | `pan_screen.c` 的架构分支 |
| 组优先级用单值位 | WDDM 只收单个允许位。因此高优先级被拒时不降级重试，与 Linux 无特权时一致。 | 失败后降级重试 | `pan_csf_wddm.c` 的 `csf_wddm_group_priority` |
| 不建 sync_file 与入向同步对象 | 两者在 WDDM 都没有对应物。因此能力位返回 false，取 fd 返回 -1，从 fd 建返回 NULL。 | 造一对假 fd | `pan_fence.c` 的 `panfrost_fence_get_fd` |
| BO 缓存取不中且忙时做有界等待，只等已提交的点 | WDDM 上分配几乎总成功，取不中就直接新建会让每批都新建块、打开表情面板要十几秒。因此先在 Windows 上最多等 `PAN_BO_CACHE_WAIT_MS`（缺省 50 ms），等到就复用；候选块的完成点未提交给内核时不等——这种点在下次提交刷新之前永远到不了，等到上限也只是白等，直接新建。 | 只有分配失败才等缓存；点没提交也照等 | 开发板实测 |
| 每批的大线程栈块设块数上限，达到上限时等最早的一块空闲 | 提交积压时在途的每一批各占一块，50 ms 等不到就新建；WDDM 上新建加销毁一块 76 MiB 约 80 个分页包并招来抢占，缓存里积到约 2.1 GB。因此忙的同类块达到上限时改为等待，最长 `PAN_BO_CACHE_BOUNDED_WAIT_MS`，之后才新建。块仍然只在 GPU 用完之后复用。 | 同一上下文的各批共用一块线程栈（硬件按各作业的每线程字节数切分同一块，不同大小的作业并发时是否互相覆盖没有参考可查）；按上下文另设一个不经缓存的块池（上限与等待要在两处各做一遍）；照上游遇忙就新建 | `pan_bo.h` 的 `panfrost_bo_cache_plan_busy`；开发板实测的读数见"有上限的复用" |
| 清除超过 256 层的视图时在驱动的清除入口分段 | 一个批最多绑 256 层，u_blitter 的分层清除一次绑定整个视图。因此入口把层范围切成每段不超过 256 层，每段清一次。 | 屏不再报 `vs_layer_viewport`（D3D11 的"任意着色器写层号与视口号"随之失效）；只在 `clear_texture` 里分段（D3D11 的视图清除不经过它） | `pan_resource.c` 的 `panfrost_clear_render_target` |
| 提交成功而信号失败仍按已提交记账 | 作业已交给 GPU，不挂点时 BO 回缓存后在本批执行完之前被判空闲。因此两次信号都发，提交成功即为本批的 BO 挂点，点由排在本批之后的信号或由 CPU 在组停下之后推到。 | 信号失败即按提交失败收账、不挂点 | `pan_sync_account.h` 的 `pan_submit_account`、`pan_csf.c` 的 `csf_wddm_submit_finish` |
| 拆上下文先销毁组、再销毁 tiler heap | 记过提交失败时等待有 5 秒上限，超时之后在途作业可能仍在用 tiler heap；内核销毁 tiler heap 时立即释放全部块。因此先销毁组（`TERMINATE` 等固件应答），再销毁 tiler heap。 | 照上游先销毁 tiler heap | `pan_sync_account.h` 的 `pan_csf_teardown_run`、`pan_csf.c` 的 `csf_cleanup_context` |
| 重建成功补记复位状态 | `csf_init_context` 成功时按上游写法清复位状态，前端就读不到这次组故障。因此重建之前记下、重建成功之后补记，由前端读走时清。 | 重建成功即清 | `panfrost_context_reinit`、`pan_sync_account.h` 的 `pan_csf_reset_note` |
| 换 BO 时继承属主 | 分配日志里换 BO 是一次资源重命名，属主跟着旧 BO 一起消失。因此在放掉旧 BO 之前读出、换上新 BO 之后写回。 | 新 BO 的属主留 0 | `pan_resource.c` 的 `panfrost_resource_modifier_convert`、`panfrost_linear_convert_prepare` |
| 服务器等待表满时只放弃本次一项 | 表满时先移出已到点的项；仍满就在 CPU 上等任意一项到点再试一轮，等不到只放弃本次一项并写原因。清表会让映射入口不再等未到点的项，CPU 读到 GPU 还没有写完的数据。 | 限时等待之后清表再加（改前的做法）；无限等 | `pan_fence.c` 的 `panfrost_server_wait_record`、`pan_server_wait.h` 的 `pan_server_wait_full_action` |
| 设备打开失败的回滚在 `panfrost_open_device` 里拆全 | 调用方建屏失败后只放屏，不调 `panfrost_close_device`；放掉的 BO 会进缓存，缓存不淘汰就随设备指针一起丢。因此按拆屏的同一次序分三段拆。 | 调用方在失败后补调 `panfrost_close_device` | `pan_device.c` 的 `err_free_all_state` 起两段 |
| 优先级选项按"覆盖优先级位、保留其余标志"实现 | 选项的语义就是覆盖；上游不带 `~` 的与会把其余标志清空并留下原来的优先级位，选项不起作用。 | 照上游的写法 | `pan_context.c` 的 `panfrost_create_context` |
| `fence_finish` 读数落后时再等一轮，绝对超时饱和加 | 等待回 0 而读数没到点时信号已排进去，落地只差一点时间；只等一次会让无限等待也拿到"未完成"。绝对时限为无限时直接相加会回绕成 `t0 - 1`。 | 只等一次；直接相加 | `pan_fence_wait.h` 的 `pan_fence_wait_should_retry`、`pan_abs_timeout_sat` |
| 写者按整份分配查，不按资源对象查 | 视频格式资源的平面别名共用一块 BO，写者表按资源对象记；只按资源对象查时，映射亮度别名既不交出也不等色度别名上的写批，CPU 读到旧色度 | 按资源对象查（改前） | `pan_job.c` 的 `panfrost_batch_writing_rsrc`、`pan_resource_access.h` 的 `pan_writer_is_same_alloc` |
| 组失败收尾先让排着的等待失效，再销毁组 | 跨进程等待永不满足时，组里被它扣住的作业永远不完成，销毁组要等的那段作业也永远不完成 | 直接销毁组，等 CPU 超时之后再推上下文栅栏（改前） | `pan_context.c` 的 `panfrost_context_fail_group`、`pan_server_wait.h` 的 `pan_server_wait_invalidate` |
