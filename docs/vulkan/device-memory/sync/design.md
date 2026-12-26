# 同步对象的设计

本文件写同步类型的注册与存放、时间线与二值对象的 ops、CPU 等待与超时的处理，以及一次提交里的等待与信号顺序。

术语见 [同步对象](README.md)（`VK-DEV-SYNC`）的术语表。以下 `vk_wddm_sync.c`、`vk_wddm_sync.h`、`panvk_wddm_sync_glue.c`、`panvk_physical_device.c` 指 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/` 下的文件，`panvk_vX_gpu_queue.c`、`panvk_vX_bind_queue.c` 指该目录 `csf/` 下，`pan_wddm_fence.c` 指 `src/panfrost/lib/kmod/` 下。

## 概述

一个同步对象是 `struct vk_wddm_sync`：`vk_sync base`、逻辑设备的 `pan_kmod_dev *kmod_dev`、以及监视栅栏的三件套快照 `struct pan_wddm_fence fence`。类型是 `struct vk_wddm_sync_type`：`vk_sync_type base` 加一个 `get_kmod_dev` 回调。

五个微模块的分工：

- 类型注册与胶水（`VK-DEV-SYNC-GLUE`）建出类型，并把逻辑设备的 `pan_kmod_dev` 提供给同步对象。原语层的每个内核调用都要从它取传输表与设备句柄，而 GPU 等与信号的入口没有 `vk_device` 入参。
- 时间线与二值 ops（`VK-DEV-SYNC-TLOP`）定义时间线类型的特征与 ops，并把二值对象换算成时间线上的一个点。
- CPU 等待与超时（`VK-DEV-SYNC-WAIT`）把原语返回值折成 `VkResult`，并处理 TDR 饱和值。
- 提交中的等待与信号顺序（`VK-DEV-SYNC-SUBM`）在队列提交里排定顺序。
- Win32 句柄与共享栅栏（`VK-DEV-SYNC-W32`）把时间线类型与共享栅栏类型接到 Win32 句柄上，按计数值的奇偶表达栅栏的两态。

依赖 [kmod Windows 后端 › 同步](../../../umd-common/kmod-win/sync/README.md)（`UMC-KMOD`）：监视栅栏的建、毁、读值、CPU 与 GPU 等待、分页点查询都在该模块的原语里。原因是原语决定错误分类、超时换算与日志措辞，本模块只做 `vk_sync` 面。

## VK-DEV-SYNC-GLUE 类型注册与胶水

### 触发条件

`vkCreateDevice` 经 `get_device_sync_types` 时注册一次，每个逻辑设备一次。

### 流程

1. `panvk_wddm_sync_glue_create` 分配 `struct panvk_wddm_sync_glue`：用 `vk_wddm_sync_get_type` 填时间线类型，用 `vk_sync_binary_get_type` 以时间线为内层填二值类型，Windows 档再用 `vk_wddm_fence_get_type` 填栅栏类型。
2. 出参按时间线、栅栏类型、二值包装的次序返回三个类型的地址（非 Windows 档没有栅栏类型，二值包装排第 1 项）。`get_device_sync_types` 把它们填进 `device->sync_types[0]`、`[1]`、`[2]`，`[3]` 置空。时间线必须排第 0 项：队列的内部同步与 utrace 按 `supported_sync_types[0]` 取时间线类型。栅栏类型排在二值包装之前的原因见 [Win32 外部内存与同步的设计](../win32-external/design.md#类型表的次序与建法)。
3. 同步对象 `init` 时 `panvk_wddm_sync_get_kmod_dev` 被调用，返回 `to_panvk_device(device)->kmod.dev`；结果记进对象的 `kmod_dev`，之后的内核调用都用它。
4. 拆逻辑设备时 `panvk_wddm_sync_glue_destroy` 释放结构。`get_device_sync_types` 之后失败的路径（例如 WSI 初始化失败）也调一次，因此类型对不会留下无人释放的分配。

### 为什么单独一个编译单元

`vk_wddm_sync.h` 包含 `windows.h`、`winternl.h` 和 `d3dkmthk.h`，并且引入 Windows 的宏。`panvk_physical_device.h` 是全驱动共享头，不能被这些头与宏污染。因此物理设备只保存不透明指针 `struct panvk_wddm_sync_glue *wddm_sync_glue`，分配、填充与销毁全在 `panvk_wddm_sync_glue.c`。`WIN32_LEAN_AND_MEAN` 与 `NOMINMAX` 在包含 Windows 头之前定义，用来压住 `min`/`max` 一类宏。

### 时间戳校准入口

Windows 的 `vkGetPhysicalDeviceCalibrateableTimeDomainsKHR` 与 `vkGetCalibratedTimestampsKHR` 也在这个编译单元，因为实现要调 `QueryPerformanceCounter`，同样需要 Windows 头。

- runtime 的通用实现只把 `CLOCK_MONOTONIC` 与 `CLOCK_MONOTONIC_RAW` 当作主机域，Windows 上一个都取不到，`vk_device_init` 的断言会失败。因此 `panvk_physical_device.c` 在 `vk_device_init` 之前不注册这两个扩展，由这里接管两个入口。
- 主机域报告 `VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR`，取值为 `QueryPerformanceCounter` 的原始刻度；设备域沿用 `device->vk.get_timestamp`，即 `panvk_device_get_timestamp` 经 WDDM 的 `RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO` escape 取时间戳，escape 失败返回 0。
- `pMaxDeviation` 按 runtime 的口径计算：首尾两次 QPC 的区间换成 ns，加一个 QPC 刻度覆盖采样误差，再加设备域的最大时钟周期。

### 并发与加锁

无锁。类型对在建设备时填一次，之后只读。同步对象自身的字段由调用方按 Vulkan 的外部同步规则保护。

## VK-DEV-SYNC-TLOP 时间线与二值 ops

### 特征与 ops

时间线类型声明 `TIMELINE`、`GPU_WAIT`、`CPU_WAIT`、`CPU_SIGNAL`、`WAIT_ANY`、`WAIT_BEFORE_SIGNAL` 六个特征。`reset` 不挂：监视栅栏单调，没有复位语义。`import_export` 一族的 fd 入口全为空：Windows 关闭 fd 方式的外部同步；Win32 的三个回调由 [Win32 句柄与共享栅栏](#VK-DEV-SYNC-W32%20Win32%20句柄与共享栅栏)一节实现。其余 ops 是 `init`、`finish`、`signal`、`signal_many`、`get_value`、`move`、`wait_many`，逐项说明见 [参考](reference.md)。

- `signal_many` 循环逐个 CPU 信号，遇到第一个失败即返回该结果。
- `signal` 在对象不是时间线时把值改成 1。这是防御写法，本类型恒为时间线，二值对象经包装层。
- `move` 为源对象建一个初值 0 的新栅栏，目标对象取得源的旧句柄。销毁旧对象失败只写一行日志、不阻止移动，因为移动的语义只要求两边都获得有效栅栏。

### 二值换算

`vk_wddm_sync_resolve` 把一次等待或信号换算成底层时间线对象与点：

| 输入对象 | 换算结果 |
|---|---|
| 二值包装（内层是本类型） | 底层时间线对象，点取 `binary->next_point` |
| 本类型的时间线 | 原对象，点原样传入 |
| 其它类型，或二值包装的内层不是本类型 | 返回 `VK_ERROR_UNKNOWN`，并写一行日志 |

二值是上游的 `vk_sync_binary` 包装同一条时间线：信号落到 `next_point`，复位只把 `next_point` 加一，不进入内核 `[参考: src/vulkan/runtime/vk_sync_binary.c:64-85]`。包装类型在时间线的特征上补 `BINARY`、`CPU_RESET`、`WAIT_PENDING`，二值 `VkSemaphore` 的类型选择因此落到它 `[参考: src/vulkan/runtime/vk_fence.c:74-95]`。这是上游机制，本项目没有改。Windows 档的 `VkFence` 选排在二值包装之前的栅栏类型（下文 Win32 一节），其余档的 `VkFence` 选二值包装。

### 原生时间线与提交模式

类型声明 `WAIT_BEFORE_SIGNAL`，runtime 据此选原生时间线模式，并接着选立即提交模式，因此没有提交线程，也没有延迟提交的队列 `[参考: src/vulkan/runtime/vk_device.c:66-67、:195-201]`。

### 并发与加锁

无锁。`init`、`finish`、`move` 独占该对象；`signal` 与 `wait_many` 由调用方按 Vulkan 的同步规则串行。

## VK-DEV-SYNC-WAIT CPU 等待与超时

### 触发条件

应用调 `vkWaitForFences`、`vkWaitSemaphores`、`vkGetFenceStatus` 或 `vkGetSemaphoreCounterValue` 时，runtime 调到本模块的 `wait_many` 或 `get_value`。

### 流程

1. `vk_wddm_sync_wait_many` 逐个解析等待对象，得到监视栅栏快照与点；等待数为 0 时直接返回成功。
2. 交原语 `pan_wddm_fence_wait_from_cpu`：快路径直读 CPU 映射，已满足时不进内核；不满足时创建一个异步事件交内核等待，之后在 CPU 侧等该事件。
3. 原语返回码经 `fence_st_to_vkresult` 折成 `VkResult`，对照表见 [参考](reference.md)。
4. `vk_wddm_sync_get_value` 直读 CPU 映射，不进内核。读到 TDR 饱和值 `UINT64_MAX` 时按设备丢失返回 `VK_ERROR_DEVICE_LOST`，值仍然传给调用方，供调用方写日志用。

- 超时是绝对 ns，由原语换算成相对毫秒并钳制；无限等待传 `OS_TIMEOUT_INFINITE`。
- `VK_SYNC_WAIT_ANY` 原样传给原语，由它按"任一满足"判定。
- GPU 等与 GPU 信号的包装 `vk_wddm_sync_gpu_wait`、`vk_wddm_sync_gpu_signal` 也在这里：先解析成快照数组，再一次交原语；等 0 的点由原语跳过。

### 并发与加锁

无锁。CPU 等待可由多个线程对同一对象同时进行；监视栅栏是单调计数器，读值与等待都不需要锁。

## VK-DEV-SYNC-SUBM 提交中的等待与信号顺序

### 触发条件

应用调 `vkQueueSubmit`（GPU 队列），或调绑定队列的提交（稀疏绑定与宿主内存绑定）。两种队列的顺序不同：GPU 队列把等待与信号放到 GPU 侧执行，绑定队列在 CPU 侧完成。

### GPU 队列的流程

1. `panvk_queue_submit_init_storage` 准备本次提交的数组（流、分包标记、等待的同步对象与点值、utrace 数据）。每种不超过 8 项时用栈上的数组，超过时从堆上分配。任一分配失败时这次提交不发出：退回本次提高的子队列资源申请掩码（否则后续提交以为资源已经申请过），写一行原因（队列、流数、等待数与 utrace 掩码；第一次写全文，之后每 1024 次写一行），返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。这一步失败不把队列标成丢失。
2. `panvk_queue_submit_init_waits` 把 `vk_submit->waits` 拆成同步对象指针与点值两个数组。Windows 没有 syncobj，不需要把等待翻成内核同步操作。
3. `panvk_queue_submit_ioctl` 先调 `vk_wddm_sync_gpu_wait`，一次传入全部等待对象与点。
4. 再调 `panvk_gpu_queue_wait_paging`：查询本 VM 的待同步分页点，有则并进同一上下文的 GPU 等待。原因是本批命令流引用的缓冲刚经 `vm_bind` 映射，映射生效以分页点为准。
5. 一次 `SubmitCommand` 至多 8 条流，多于 8 条按顺序分多次调 `pan_wddm_kmod_group_submit`。
6. `panvk_queue_submit_process_signals` 在提交之后逐个调 `vk_wddm_sync_gpu_signal`。调试模式（`PANVK_DEBUG(TRACE)` 或 `PANVK_DEBUG(SYNC)`）下先向队列内部时间线发一个新点并 CPU 等到点，确认本批已执行，再发用户信号。utrace 的时间戳点也在这一步发出。
7. 等待、分页点等待、提交、信号任一步失败，队列被标成设备丢失，同一队列的后续提交直接返回 `VK_ERROR_DEVICE_LOST`。

先于信号提交的 GPU 等待是安全的：系统会暂缓该上下文的后续提交，直到等待满足。这一条属于系统行为，见 [dxgkrnl 的 monitored fence 对象](../../../external/dxgkrnl/scheduling.md#monitored%20fence%20对象)。

### 本队列自己先发后等的等待

本队列先发过、之后又等自己的点（例如一致性测试 `timeline_semaphore.device_host` 里读操作等写操作刚发的点 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/synchronization/vktSynchronizationTimelineSemaphoreTests.cpp:1038]`），照旧挂成上下文级 GPU 等，不做特殊处理。

不能把这条等待摘掉：

- 信号量等待是两次提交之间唯一的屏障。一次提交的命令流分到同一组的几条 CS 上，系统把下一次提交交给驱动后，驱动直接推进各条 CS（开发板实测：一笔提交的流同时落在 CS 0、1、2）。摘掉等待，写操作（片元子队列）与读操作（计算子队列）可以同时执行，规范要求的内存依赖就没有了 `[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:4442-4447]`。
- 队列台账不能摘掉这类等待：那组用例仍全部超时。

这组用例里主机线程发的点小于本队列已排队的信号值。系统把已排队的 GPU 信号值计入栅栏的当前值，主机发的值比它小时，不带 `AllowFenceRewind` 的 CPU 信号被拒，GPU 上等这个点的提交永远等不到，用例停止响应。CPU 信号的规则见 [监视栅栏原语的设计](../../../umd-common/kmod-win/sync/design.md) 的"CPU 信号"一节，系统行为见 [平台事实](../../../umd-common/kmod-win/sync/platform.md)。

- 设 `PANVK_DEBUG=sync` 时用例通过：这个类别让每笔提交在 CPU 上等到执行完（上面 GPU 队列流程第 6 步），主机发信号时栅栏上没有排队的更大值。
- 另一个上下文在 GPU 上发的值小于已排队的值时同样被拒；GPU 信号与 CPU 信号用同一条规则带 `AllowFenceRewind`。

#### 已排队的信号值

`AllowFenceRewind` 只在需要时带：带了它，系统无条件把栅栏置成要发的值，已执行的值也会被倒回（电脑实测），而 Vulkan 的时间线只进不退。判断"需要"要知道同一根栅栏上排进去的最大信号值，这个值系统不给用户态。监视栅栏原语把本驱动经 CPU 与 GPU 两个信号入口排进去的最大值记在栅栏对象上（`struct pan_wddm_fence` 的 `queued_max`），规则与限制见 [监视栅栏原语的设计](../../../umd-common/kmod-win/sync/design.md) 的"CPU 信号"与"已排队的信号值记在对象上"两节。本模块与它的关系：

- 载荷 `struct vk_wddm_sync` 的 `fence` 持有记账。`vk_wddm_sync_move` 把句柄连同记账交给目标对象，源对象换上的新载荷带自己的记账；源对象带 `VK_SYNC_IS_SHAREABLE` 时新载荷按可共享的建法建，移动之后仍能导出。`finish` 释放记账并清掉指针。
- 等待、提交与导出读的 `struct pan_wddm_fence` 都是载荷的按值副本，副本与载荷共用记账；副本只在调用期间使用，不比载荷活得久。
- 导入（`vk_wddm_sync_import_win32_handle`）换上的打开对象记账从 0 起：导出方或 D3D 一侧排进去的值看不到。主机信号与 GPU 信号遇到系统按这些值拒绝时，原语带标志重发一次。
- 主机信号带标志时，若已排队的最大值恰在信号生效之前执行，会被倒回；原语在信号前登记"栅栏到已排队最大值"的等待，受理后发现这种情形即补发该值，写一行原因（排障见 [同步的排障手册](troubleshooting.md)）。不带标志被拒后重发时，若本进程另一个线程在此期间排进了更大的值，同样登记并补发；补发本身被拒（之后又排了更大的值，它可能正等着被倒回的值）时带标志再补发一次。

### 绑定队列的流程

绑定队列在 CPU 侧分三步 `panvk_per_arch(bind_queue_submit)`：

1. 用 `vk_sync_wait_many` 把全部等待在 CPU 侧等完。无限超时下不会超时返回，失败只可能是同步层上报设备丢失一类问题。
2. 把绑定操作攒成 `pan_kmod_vm_op` 批，按立即模式刷出。批失败时整批反向解映射，随后把队列标成设备丢失。
3. 有信号时，先 `panvk_bind_queue_wait_paging` 在 CPU 侧等本 VM 的分页点（上限 10 秒），再逐个 `vk_sync_signal`。

第 3 步先等分页点的原因：设备是原生时间线加立即提交，GPU 队列可以先于本次绑定提交，并在 GPU 侧等本次要发的信号量。GPU 队列查分页点时本次绑定的分页包仍在队列中，CPU 一发信号，GPU 就可能在分页包执行前访问稀疏映射。代价：绑定队列在 CPU 侧多等一次分页完成；绑定队列本来就在 CPU 侧等全部等待，且不在提交与刷新路径上。

### 队列内部时间线

每个 GPU 队列一条独立的内部时间线（裸监视栅栏），用来在建队列与调试时确认队列可用。

- 每条子队列的初始化命令流提交后，`init_subqueue` 向内部时间线发一个新点并 CPU 等到点。等到即说明该子队列的初始化命令流已执行完。
- 初始化路径的分页点先于提交等待；初始化失败时，设备移除类失败原样返回 `VK_ERROR_DEVICE_LOST`（`vkCreateDevice` 允许返回它，应用据此重建设备），其它失败返回 `VK_ERROR_INITIALIZATION_FAILED`。
- utrace 的时间戳缓冲用每队列一个时间线，提交收尾时在 GPU 侧发点，取时间戳的回调在 CPU 侧等这个点。

### 并发与加锁

一次提交在 runtime 的队列同步内进行，本模块没有自己的锁。内部时间线的点值由提交路径独占更新。

## VK-DEV-SYNC-W32 Win32 句柄与共享栅栏

### 触发条件

应用建带导出句柄类型的信号量、导入或导出 Win32 句柄，或建带导出句柄类型的栅栏时。

本节的规则只在 [Win32 外部内存与同步的设计](../win32-external/design.md)（`VK-DEV-W32X`）完整书写：时间线类型的三个 Win32 回调见其"时间线信号量"一节，栅栏类型与奇偶编码见其"栅栏的奇偶编码"一节。本模块所用的结论：

- 时间线类型带 `set_win32_export_params`、`export_win32_handle`、`import_win32_handle` 三个回调；二值包装类型没有，因此二值信号量不能共享。
- 带导出参数的对象在创建时当场导出，导出失败时创建失败；导入先打开、再换下旧载荷，被拒时旧载荷保留。
- 栅栏类型的载荷是一个监视栅栏，计数值为奇数表示已发信号。特征是 `BINARY | CPU_WAIT | CPU_RESET | CPU_SIGNAL | WAIT_ANY`，不带 `GPU_WAIT` 与 `TIMELINE`，因此信号量不会选到它；Windows 档的全部 `VkFence` 都选它。

### 并发与加锁

无锁。导出与导入在调用方线程进行，句柄归调用方；共享栅栏的读值与 CPU 等待由调用方按 Vulkan 的同步规则串行。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 时间线落在 D3DKMT 的监视栅栏上 | WDDM 没有 fd 与 syncobj；监视栅栏是系统原生的时间线计数器，CPU 与 GPU 都能推进和等待 | 用 CPU 事件模拟时间线，GPU 侧等待无处落地 | `vk_wddm_sync.c`、`pan_wddm_fence.c` |
| 声明 `WAIT_BEFORE_SIGNAL`、采用原生时间线 | 板上验证过系统接受先于信号的 GPU 等待；省掉提交线程与延迟提交 | 用 `vk_sync_timeline` 在二值对象上模拟时间线 | `vk_wddm_sync.c` 的 `vk_wddm_sync_get_type`；`panvk_vX_gpu_queue.c` 的提交路径 |
| 二值对象复用上游 `vk_sync_binary` 包装 | 复位不进内核，`VkFence` 的 CPU 复位要求由包装层自动满足 | 自己实现一套二值 ops | `[参考: src/vulkan/runtime/vk_sync_binary.c:64-85]` |
| D3DKMT 细节下沉到 kmod 的监视栅栏原语 | Gallium 的 `pipe_fence` 与 PanVK 共用同一底座，错误分类、超时换算与日志措辞只有一份 | PanVK 自己持有 D3DKMT 调用 | `pan_wddm_fence.c` |
| 类型对按值存放，放在单独编译单元 | `vk_wddm_sync.h` 会引入 `windows.h` 与 Windows 宏；共享头 `panvk_physical_device.h` 不能被污染 | 把类型放共享头里 | `panvk_wddm_sync_glue.c` 的文件头注释 |
| 绑定队列在 CPU 发信号前等分页点 | 设备是原生时间线加立即提交，不先等分页点就可能让 GPU 在分页包执行前访问稀疏映射 | 只在 GPU 队列里等分页点 | `panvk_vX_bind_queue.c` 的 `panvk_bind_queue_wait_paging` |
| 建 BO 不再让 CPU 等分页，改为提交前在 GPU 侧等 | CPU 等会把提交拖到批结束或 TDR；分页点单调，取最大值等一次即可 | 映射时 CPU 等分页完成 | `csf/panvk_vX_gpu_queue_wddm.c` 的 `panvk_gpu_queue_wait_paging` |
| 本队列自己先发后等的等待照旧挂上下文级 GPU 等 | 信号量等待是两次提交之间唯一的屏障，摘掉会让前后两次提交的命令流在不同 CS 上同时执行，丢掉内存依赖；摘掉之后那块用例也照样停止响应 | 用队列台账摘掉这类等待（实测无效，已撤回） | `panvk_vX_gpu_queue.c` 的 `panvk_queue_submit_init_waits` |
| 时间线类型带三个 Win32 回调，二值包装不带 | 时间线信号量的点由应用给出，跨进程能对上；二值对象的"等待即复位"在监视栅栏上要另记下一个点，跨进程时等待方读不到对方已排队的信号，会提前放行 | 二值信号量也按同一套编码给 Win32 句柄 | [参考: src/vulkan/runtime/vk_sync_binary.h:40-46]；[参考: src/microsoft/vulkan/dzn_device.c:1122-1128] |
| 时间线的导出参数在创建时导出，导出入口只复制副本 | 安全属性与名字的生命周期仅到 `vkCreateSemaphore` 结束，留到首次导出再解引用会读到失效的指针 | 首次导出时再读创建参数 | `vk_wddm_sync_set_win32_export_params` |
| 栅栏用单独的栅栏类型，按奇偶编码，排在二值包装之前 | 栅栏的使用规则使"已发信号"在任何时刻都能由计数值的奇偶唯一读出，双方不需要另记状态；不带 GPU_WAIT 使信号量不会选到它；排在二值包装之前使任何栅栏都能永久导入 Win32 句柄（无参考：dozen 的栅栏选二值包装，不能永久导入） | 不给栅栏提供 Win32 句柄（一致性测试的相应一组全部不支持） | [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:2218-2300] |
| 栅栏仅收 `OPAQUE_WIN32` | KMT 句柄不持引用，本驱动的同步对象给不出全局句柄；`D3D12_FENCE` 由运行时按栅栏类型自己的两个回调计算，不在可导出的类型里 | 报告并实现 KMT 与 `D3D12_FENCE` | `vk_fence.c` 的 Win32 一段 |
| 已排队的信号值记在每个监视栅栏对象上（`struct pan_wddm_fence` 的 `queued_max`），随句柄移交 | 判断要不要带 `AllowFenceRewind` 需要同一根栅栏上排进去的最大信号值，系统不给用户态；按对象记账时对象之间互不影响 | 进程级定长表按 CPU 映射地址查（表满循环覆盖丢记账，同一映射的对象串在一起） | `pan_wddm_fence.c`；[监视栅栏原语的设计](../../../umd-common/kmod-win/sync/design.md) |
| `AllowFenceRewind` 只在当前值小于要发的值、且要发的值不大于已排队最大值时带；不带而被拒、当前值仍小于要发的值时带标志重发一次 | 带这一位时系统无条件把栅栏置成要发的值，已执行的值也会倒回（电脑实测），Vulkan 的时间线只进不退；D3D12 运行时每次信号都带它 | 每次 CPU 信号都带（与 D3D12 运行时相同，已执行的值会被倒回）；从不带（主机信号小于已排队值时被拒，用例停止响应） | `D3D12Core.dll` 的 `CFence::Signal` 反汇编；[平台规则的证据表](../win32-external/platform.md#系统约定证据表) |
