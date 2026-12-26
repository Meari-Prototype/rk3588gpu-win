# 内部接口的参考

上级：[内部接口](README.md)。规则与理由见 [design.md](design.md)。本文件写节的划分、各节接口的调用条件与所有权，GPU 参数结构的字段，以及返回码。

## 节的划分

| 节 | 文档号 | 声明在 | 实现于 |
|---|---|---|---|
| 设备 | `D12-PVK-DEV` | `src/panfrost/vulkan/panvk_d3d12_api_device.h` | `src/panfrost/vulkan/panvk_d3d12_device.c` |
| 着色器能力 | `D12-SM6` | `src/panfrost/vulkan/panvk_d3d12_api_device.h` | `src/panfrost/vulkan/panvk_d3d12_device.c` |
| 内存 | `D12-MEM-INTOP`、`D12-MEM-OFFER` | `src/panfrost/vulkan/panvk_d3d12_api_memory.h` | `src/panfrost/vulkan/panvk_d3d12_memory.c` |
| 着色器 | `D12-DXIL-HOOK`、`D12-DXIL-LOWER` | `src/panfrost/vulkan/panvk_d3d12_api_shader.h` | `src/panfrost/vulkan/panvk_d3d12_shader.c` |
| 图形着色器 | `D12-GSH-COMP` | `src/panfrost/vulkan/panvk_d3d12_api_shader.h` | `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` |
| 管线 | `D12-INTG-TOOL` | `src/panfrost/vulkan/panvk_d3d12_api_shader.h` | `src/panfrost/vulkan/panvk_d3d12_shader.c` |
| 绑定 | `D12-BIND-HTAB` | `src/panfrost/vulkan/panvk_d3d12_api_bind.h` | `src/panfrost/vulkan/panvk_d3d12_bind.c` |
| 队列 | `D12-QUE-QUEUE`、`D12-QUE-SUB`、`D12-QUE-TS`、`D12-PRES-FLIP` | `src/panfrost/vulkan/panvk_d3d12_api_queue.h` | `src/panfrost/vulkan/panvk_d3d12_queue.c` |
| 命令 | `D12-CMD-HOOK` | `src/panfrost/vulkan/panvk_d3d12_api_cmd.h` | `src/panfrost/vulkan/panvk_d3d12_cmd.c`、`src/panfrost/vulkan/panvk_d3d12_cmd_shader.c` |
| 绘制 | `D12-RT-PASS`、`D12-RT-RSLV`、`D12-DRAW-DRAW`、`D12-DRAW-DYN`、`D12-DRAW-TCOPY`、`D12-DRAW-TUCLR` | `src/panfrost/vulkan/panvk_d3d12_api_draw.h` | `src/panfrost/vulkan/panvk_d3d12_draw.c`、`src/panfrost/vulkan/panvk_d3d12_draw_shader.c` |
| 纹理 | `D12-TEX-INTOP`、`D12-TEX-TVIEW` | `src/panfrost/vulkan/panvk_d3d12_api_texture.h` | `src/panfrost/vulkan/panvk_d3d12_image.c`、`src/panfrost/vulkan/panvk_d3d12_view.c` |
| 呈现 | `D12-PRES-DXGI` | `src/panfrost/vulkan/panvk_d3d12_api_present.h` | `src/panfrost/vulkan/panvk_d3d12_present.c` |
| Blt 类呈现的拷贝程序 | `D12-PRES-FLIP` | `src/panfrost/vulkan/panvk_d3d12_api_present.h` | `src/panfrost/vulkan/panvk_d3d12_present_kit.c` |
| 着色器缓存 | `D12-CACH` | `src/panfrost/vulkan/panvk_d3d12_api_cache.h` | `src/panfrost/vulkan/panvk_d3d12_shader_cache.c` |
| 稀疏 | `D12-TILE-RSVD`、`D12-TILE-MAP` | `src/panfrost/vulkan/panvk_d3d12_api_sparse.h` | `src/panfrost/vulkan/panvk_d3d12_sparse.c`；完成点的两个入口在 `src/panfrost/vulkan/panvk_d3d12_queue.c` |
| 光线追踪 | `D12-ADV-RT` | `src/panfrost/vulkan/panvk_d3d12_api_rt.h` | `src/panfrost/vulkan/panvk_d3d12_rt.c` |
| 光追管线 | `D12-ADV-RT` | `src/panfrost/vulkan/panvk_d3d12_api_rt.h` | `src/panfrost/vulkan/panvk_d3d12_rt_pipeline.c` |

- 路径相对 mesa 源码树的根目录。
- 子头只经伞头 `src/panfrost/vulkan/panvk_d3d12.h` 包含，调用方只包含伞头；伞头的分节总表同样写了每一节的子头。
- 各节有哪些入口以各节的子头为准。名字以 `panvk_d3d12_internal_` 开头的入口里，不能装进两份 `api` 结构的与原因列在 `src/panfrost/d3d12/tests/d3d12_panvk_api_coverage.py` 的 `NOT_IN_API` 里（[testing.md](testing.md)）。

## 设备一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_instance_create` | 任何线程；同一次建设备调一次 | 成功 `VK_SUCCESS`；`out_instance` 为空 `VK_ERROR_INITIALIZATION_FAILED`；建失败返回 PanVK 的 `VkResult` | 成功后实例归调用方 |
| `panvk_d3d12_internal_instance_destroy` | 实例上的物理设备与逻辑设备已先拆掉；指针可以为 NULL | 无 | 拆掉实例 |
| `panvk_d3d12_internal_physical_device_create` | 实例已建好 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；建失败返回 PanVK 的 `VkResult` | 成功后物理设备归调用方；预设的 kmod 设备交进物理设备后由那条销毁路径删除，本入口不回答这件事 |
| `panvk_d3d12_internal_physical_device_create_owned` | 同上 | 同上；`*out_adopted` 回答预设的 kmod 设备是否已经交出去 | `*out_adopted` 为真时 kmod 设备归物理设备，与物理设备建没建成无关；为假时管理权仍在调用方 |
| `panvk_d3d12_internal_physical_device_destroy` | 它上面的逻辑设备已先拆掉；指针可以为 NULL | 无 | 拆掉物理设备，连同它持有的 kmod 设备 |
| `panvk_d3d12_internal_enabled_features` | 建内部逻辑设备之前调用一次，结果交给建设备的特性链；`panvk_d3d12_internal_logical_device_create` 在建设备时自己调用，D3D12 前端不直接调用；`supported`（物理设备的特性报告）与 `out` 非空；纯函数，只读 `supported`，不改对象 | 成功 `VK_SUCCESS`，经 `out` 交出一百零六项特性与物理设备报告的交集（报告为真才启用）；`supported` 或 `out` 为空 `VK_ERROR_INITIALIZATION_FAILED`，写一行原因，`out` 不改 | 不改所有权；`supported` 只读 |
| `panvk_d3d12_internal_logical_device_create` | 物理设备已建好 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；建失败返回 PanVK 的 `VkResult` | 成功后逻辑设备归调用方 |
| `panvk_d3d12_internal_logical_device_destroy` | 这块设备上建出来的缓冲、上下文与同步对象已释放；指针可以为 NULL | 无 | 拆掉逻辑设备，连同它内部的队列 |
| `panvk_d3d12_internal_zero_vertex_buffer_create` | 逻辑设备已建好；`out_buffer` 非空；前端 `d3d12_panvk_logical_device_create` 在建逻辑设备后随即调用 | 成功 `VK_SUCCESS`，经 `out_buffer` 交出 64 字节内容全零、带非零 GPU 地址的 `VkBuffer`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；缓冲对象或底层私有 BO 分配失败返回对应的 `VkResult`，写一行原因 | 成功后缓冲归调用方，在拆逻辑设备之前用 `panvk_d3d12_internal_zero_vertex_buffer_destroy` 销毁 |
| `panvk_d3d12_internal_zero_vertex_buffer_destroy` | 引用该缓冲的提交已结束且逻辑设备尚未销毁；`device` 为 NULL 或 `buffer` 为 `VK_NULL_HANDLE` 时什么也不做 | 无 | 释放全零顶点缓冲对象与它的私有 BO |
| `panvk_d3d12_internal_address_reserve` | 逻辑设备已建好；起点非 0、长度非 0、末尾不回绕 | 不能扩数据窗时：预留成功真；设备为空、与地址堆没有可用的交集或裁后的一段不空闲时为假，并写一行原因。能扩数据窗时按 4 GiB 窗切段，首窗外的段先按地址开数据窗：每段占住或丢弃（开不了窗、落在首窗底部 32 MiB、整条无效）就回真，整条全被丢弃也回真；只有某段占不住或预留范围表扩不出内存才回假（[GPU 地址](../../memory/gpu-va/design.md)的"回放：首窗外按地址开数据窗"） | 不改所有权；占位与按地址开的数据窗随逻辑设备销毁一并丢弃 |
| `panvk_d3d12_internal_address_stats` | 逻辑设备已建好；`out` 非空；`with_largest_free` 为真时另遍历两个堆的空洞算最大空洞（为假时两项写 0）。D3D12 前端经设备后端表的 `address_stats` 一项调用：建堆前判容纳、每次导入之后算跨档、建设备时决定预留范围的口径 | 取到时为真，经 `out` 交出首窗与数据堆的统计（`struct panvk_d3d12_address_stats`，字段见 [GPU 地址的参考](../../memory/gpu-va/reference.md)的"统计与导入结果"）；`device` 或 `out` 为空、首窗长度为 0 时为假（与 `address_range` 同一判法），`out` 不动 | 不改所有权；统计在 `as.lock` 下一次取齐，`pan_kmod_dev_can_add_va_windows` 不在锁里调（建逻辑设备时取一次存下） |
| `panvk_d3d12_internal_address_range` | 逻辑设备已建好；两个输出指针非空 | 取到地址堆的起点与长度时为真；设备为空、输出为空或地址堆长度为 0 时为假，并写一行原因 | 不改所有权；区间只读 |
| `panvk_d3d12_internal_gpu_info` | 物理设备已建好 | 五项都取到时为真；物理设备为空、输出为空或物理设备没有 kmod 设备时为假，并写一行原因 | 不改所有权；不改 PanVK 的回答 |
| `panvk_d3d12_internal_gfx_caps` | 逻辑设备已建好；D3D12 前端经设备后端表的 `gfx_caps` 一项调用（`src/panfrost/d3d12/d3d12_device_panvk.c` 的 `d3d12_panvk_gfx_caps`）：建图形管线状态时取一次，录制纹理之间的拷贝（`CopyTextureRegion` 与 `CopyResource`）时经 `d3d12_cmd_tcopy_maintenance8` 每次取一次，仅用 `maintenance8` 一项；只读设备的启用特性表与物理设备的属性，不加锁 | 取到时为真，经 `out` 交出十三项特性（`smooth_lines` 恒为假，其余十二项取逻辑设备的启用特性表）与顶点输入的四项上限（取物理设备的属性）；`device` 或 `out` 为空时为假，写一行原因（只写第一次），`out` 不改 | 不改所有权；不改 PanVK 的回答 |
| `panvk_d3d12_internal_device_lost` | 逻辑设备已建好，拆逻辑设备之前调用；可在任意线程调用 | kmod 设备的某次内核调用回过 `STATUS_DEVICE_REMOVED` 或 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE` 之后为真，之后不再变回假；`device` 为空或逻辑设备没有 kmod 设备时为假 | 只读 kmod 设备上的标志，不进内核、不发 Escape、不改设备状态；不调 `vk_device_set_lost` |
| `panvk_d3d12_internal_device_kmod` | 逻辑设备建好之后、拆逻辑设备之前；任意线程，只读、不加锁、不进内核；两个输出各自可以为 NULL（为 NULL 的那项不写）。调用方是视频队列（`d3d12_video_queue_panvk.c`）写表提交前取进程 VM 的分页点 | 无返回值；`device` 为空时两项都写 NULL，否则写逻辑设备的 `kmod.dev` 与 `kmod.vm` | 不改所有权；两个对象归逻辑设备（或它沿用的物理设备），调用方只读、不销毁 |
| `panvk_d3d12_internal_vertex_stores_and_atomics` | 逻辑设备建好之后、拆逻辑设备之前；只读启用特性表、不加锁。调用方是从缓存读回图形着色器时填编译摘要（`d3d12_shader_panvk.c`） | 启用特性表里 `vertexPipelineStoresAndAtomics` 的取值；`device` 为空时为假 | 不改所有权 |
| `panvk_d3d12_internal_priv_bo_create` | 逻辑设备建好之后、拆逻辑设备之前；`device`、`out_bo` 非空，`size` 非 0；`size`、`scope`、`label` 原样交给 `panvk_priv_bo_create_labeled`，`flags`（`PAN_KMOD_BO_FLAG_*`）先经 `panvk_device_adjust_bo_flags` 按设备调整。调用方是视频延后段的暂存块（`d3d12_panvk_video_scratch_create`） | 成功 `VK_SUCCESS`，经 `out_bo` 交出 BO 句柄，`out_host` 与 `out_gpu_va` 非空时写 CPU 映射（没有映射时为 NULL）与 GPU 地址；参数不合法 `VK_ERROR_INITIALIZATION_FAILED`（写一行原因）；分配失败返回 `panvk_priv_bo_create_labeled` 的 `VkResult`。失败时三项输出清成 NULL 与 0 | 成功后 BO 归调用方（一份引用），在拆逻辑设备之前用 `panvk_d3d12_internal_priv_bo_unref` 放掉 |
| `panvk_d3d12_internal_priv_bo_unref` | 引用这块 BO 的提交都已完成，逻辑设备尚未拆掉；`bo` 为 NULL 时什么也不做 | 无 | 放掉一份引用（转给 `panvk_priv_bo_unref`），最后一份放掉时解映射并释放内存 |

- 所有权一栏的"归调用方"指用对应的 `destroy` 销毁。把对象交出去之后由接收方拆，交出方此后不得再拆。
- 本节的对象都不经 Vulkan 加载器，也不经适配器枚举。拆的次序与建的次序相反：逻辑设备、物理设备、实例。

## 内存一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_memory_import` | 逻辑设备已建好；`h_allocation` 与 `size` 非 0、`va_alignment` 是 2 的幂；`out_memory` 与 `out_address` 非空，`out_allocation_owned` 可为 NULL；`h_rt_resource` 是该分配的运行时堆资源句柄；`runtime_residency` 为真时这块分配的驻留归运行时，BO 带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY` 导入，kmod 第一次映射时不驻留（[驻留](../../memory/residency/design.md)的"驻留归属"） | 成功 `VK_SUCCESS`，经 `out_memory` 交出内存对象、经 `out_address` 交出 GPU 地址；参数不合法或找不到含有所要属性位的内存类型 `VK_ERROR_INITIALIZATION_FAILED`；内存对象建不成 `VK_ERROR_OUT_OF_HOST_MEMORY`；地址堆、BO 导入或映射失败 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | 成功后内存对象归调用方，用 `panvk_d3d12_internal_memory_free` 销毁；BO 归内存对象，最后一次放 BO 时 kmod 按 `h_rt_resource` 拆分配。`out_allocation_owned` 为真时运行时分配已经归 kmod，失败之后也不得再调 `pfnDeallocateCb`；为假时分配仍归调用方 |
| `panvk_d3d12_internal_memory_import_ex` | 与 `panvk_d3d12_internal_memory_import` 相同；`address` 为 0 时按 `kind` 自选地址（`PANVK_D3D12_VA_APP_DATA` 从数据堆取、取不到退回首窗，`PANVK_D3D12_VA_INTERNAL` 只从首窗取），非 0 时按给定地址从首窗或预留池取、不看 `kind`；`out_info` 可为 NULL。D3D12 前端建堆的导入一律经设备后端表的 `memory_import_ex` 走它 | 与 `panvk_d3d12_internal_memory_import` 相同；给定地址取不到 `VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS`。`out_info` 非空时写结果说明：成功时地址来自哪本账（`FIRST`、`DATA`、`POOL`），失败时原因（`PARAMS`、`MEMORY_TYPE`、`HOST_MEMORY`、`VA_HEAP`、`VA_AT`、`BO_IMPORT`、`BO_SIZE`、`VM_BIND`）、本该取址的那本账与两个地址堆的统计 | 与 `panvk_d3d12_internal_memory_import` 相同。BO 导入命中 kmod 的去重、BO 大小与取址长度不等时先还地址、再按 BO 大小从同一条路重取；重取失败按 `BO_SIZE` 失败，`out_allocation_owned` 为真（分配归已有的 BO 管）。`panvk_d3d12_internal_memory_import` 与 `_import_at` 是它的薄包装（`INTERNAL`，`out_info` 为空） |
| `panvk_d3d12_internal_memory_open` | 逻辑设备已建好；`h_allocation` 与 `size` 非 0、`va_alignment` 是 2 的幂；`out_memory` 与 `out_address` 非空；`no_mmap` 为真时不给这块分配建 CPU 映射；打开的分配的驻留归运行时，BO 一律带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY` | 成功 `VK_SUCCESS`，经 `out_memory` 交出内存对象、经 `out_address` 交出 GPU 地址；参数不合法或找不到含有所要属性位的内存类型 `VK_ERROR_INITIALIZATION_FAILED`；内存对象建不成 `VK_ERROR_OUT_OF_HOST_MEMORY`；地址堆、BO 导入或映射失败 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | 成功后内存对象归调用方，用 `panvk_d3d12_internal_memory_free` 销毁；BO 以 `owned=false` 导入，最后一次放只 `Unlock2`，分配始终归创建方，本入口不回答分配管理权 |
| `panvk_d3d12_internal_memory_set_log_owner` | 逻辑设备与内存对象已建好；`owner` 为 0（不再属于哪个对象）或运行时私有内存里那个对象的地址；在对象销毁之前、放掉内存对象之前调用 | 无返回值；设备或内存对象为空、内存对象没有 BO 时写一行原因，不动作 | 不改所有权，也不改 `Usage`、`Offset` 与 `Size`；属主有变化时 kmod 打旧值的解除与新值的映射 |
| `panvk_d3d12_internal_memory_free` | 这块内存已解除映射；指针可以为 NULL | 无 | 拆掉内存对象，连同它的 BO 与地址堆范围 |
| `panvk_d3d12_internal_memory_map` | 这块内存没有映射过；`out_ptr` 非空 | 成功 `VK_SUCCESS` 并经 `out_ptr` 交出整块的 CPU 指针；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；已经映射或映射调用失败时返回 `VK_ERROR_MEMORY_MAP_FAILED` | 不改所有权；指针在解除映射前有效 |
| `panvk_d3d12_internal_memory_unmap` | 这块内存已映射 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_memory_offer` | 逻辑设备与内存对象已建好；这块内存的映射计数为 0（前端在建堆对象时已判过） | 成功 `VK_SUCCESS`，经 `out_newly_offered` 回答这次是不是刚从"没让出"变成"已让出"（本来就让出的输出为假）；参数为空或 BO 状态更新失败 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；已让出的 BO 在收回之前不能进提交，也不能再映射 |
| `panvk_d3d12_internal_memory_reclaim` | 逻辑设备与内存对象已建好 | 成功 `VK_SUCCESS`（没让出就收回也算成功）；参数为空或 BO 状态更新失败 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；收回之后这块内存可以重新映射、进提交 |
| `panvk_d3d12_internal_buffer_create` | 逻辑设备与内存对象已建好；`size` 非 0、按 64 KiB 向上取整，`offset` 按 64 KiB 对齐，`offset` 加 `size` 不超过内存对象的大小；`out_buffer` 与 `out_address` 非空 | 成功 `VK_SUCCESS`，经 `out_buffer` 交出缓冲、经 `out_address` 交出缓冲的 GPU 地址；参数为空或偏移加大小超过内存对象 `VK_ERROR_INITIALIZATION_FAILED`；大小超过 `PANVK_MAX_BUFFER_SIZE` `VK_ERROR_OUT_OF_DEVICE_MEMORY`；建缓冲或绑定失败返回它的 `VkResult` | 成功后缓冲归调用方，用 `panvk_d3d12_internal_buffer_destroy` 销毁；缓冲引用内存对象的存储，销毁缓冲不改变内存对象 |
| `panvk_d3d12_internal_buffer_destroy` | 指针可以为 NULL | 无 | 销毁缓冲对象 |

- 内存类型、地址对齐与属性位的取值规则见[内存对象互通的设计](../../memory/memory-interop/design.md)。`size` 取按 64 KiB 向上取整后的大小，`va_alignment` 取 64 KiB 或 4 MiB。缓冲的偏移、大小与用途位见[内存对象互通的参考](../../memory/memory-interop/reference.md)。
- 设备后端表的"内存"一节多一项 `memory_set_log_owner`（`void (*)(struct d3d12_device *, void *memory, uint64_t owner)`），实现在 `src/panfrost/d3d12/d3d12_memory_panvk.c` 转给上面的入口；装表在 `d3d12_device_panvk.c`。前端在堆、提交资源、放置资源与打开的资源上调用，规则见[ETW 与标记的设计](../../integration/etw-markers/design.md)。

## 绑定一节的接口

字段、命令缓冲读哪些成员，以及参数的取值，见[硬件资源表接入](../../binding/heap-tables/design.md)与[硬件资源表接入的参考](../../binding/heap-tables/reference.md)。这里只列调用条件，避免两处各写一套限制。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_heap_set_create` | 逻辑设备已建好；布局与输出非空；地址非 0 且按 32 字节对齐；个数在布局上限内；布局不含动态缓冲 | 成功 `VK_SUCCESS`；参数不合法 `VK_ERROR_INITIALIZATION_FAILED`；主机内存不足 `VK_ERROR_OUT_OF_HOST_MEMORY` | 成功后集合归调用方。GPU 地址与映射仍归调用方 |
| `panvk_d3d12_internal_heap_set_destroy` | 设备或集合为空时什么也不做；`pool` 必须为空 | 无。`pool` 非空时不释放 | 释放集合对象。不释放 GPU 地址与映射 |
| `panvk_d3d12_internal_heap_set_query` | 只供单测；集合与输出非空 | 读到为真，否则为假 | 不改所有权 |
| `panvk_d3d12_internal_cmd_bind_heap_sets` | 命令缓冲非空；阶段为 `VK_SHADER_STAGE_COMPUTE_BIT` 或 `VK_SHADER_STAGE_ALL_GRAPHICS`；一次四套，空套可以是空句柄 | 已调用分发表时 `VK_SUCCESS`；否则 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_push_root` | 命令缓冲非空；阶段为 `VK_SHADER_STAGE_COMPUTE_BIT` 或 `VK_SHADER_STAGE_ALL_GRAPHICS`；字节数不超过 256 且是 4 的倍数 | 字节数为 0 或已调用分发表时 `VK_SUCCESS`；否则 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_compute_bindings_for_test` | 只供单测；架构须为 v10 | 读到四套句柄与推常量前缀时为真，否则为假 | 不改所有权 |
| `panvk_d3d12_internal_cmd_gfx_bindings_for_test` | 只供单测；架构须为 v10；其余与计算读回入口相同 | 读到图形描述符状态里的四套句柄与推常量前缀时为真，否则为假；推常量区与计算读回入口读到的是同一块 | 不改所有权 |

- 日志行见[硬件资源表接入的参考](../../binding/heap-tables/reference.md)。同一原因只写第一次。

## 队列一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_queue_create` | 逻辑设备已建好；`priority` 是 `VkQueueGlobalPriorityKHR` 的取值；`out_queue` 非空 | 成功 `VK_SUCCESS` 并经 `out_queue` 交出队列；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；结构分配失败 `VK_ERROR_OUT_OF_HOST_MEMORY`；建 PanVK 队列或建完成时间线失败时返回它的 `VkResult` | 成功后队列归调用方，用 `panvk_d3d12_internal_queue_destroy` 销毁；失败时按相反次序收回已建好的部分 |
| `panvk_d3d12_internal_queue_submit` | 队列已建好；`init_query_pool_count` 为 0 时 `init_query_pools` 可以为 NULL，否则非空、每项是本设备上建出的查询池（时间戳或管线统计）；`count` 为 0 时 `cmdbufs` 可以为 NULL，否则非空、每个都是这块内部逻辑设备上录好的 `VkCommandBuffer`；`out_point` 非空；同一条队列的提交由调用方串行化 | 成功 `VK_SUCCESS`，经 `out_point` 交出信号点；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；命令缓冲数组分配失败 `VK_ERROR_OUT_OF_HOST_MEMORY`；初始化命令缓冲的建池、取用、等待或录制失败时返回那一步的 `VkResult`、整批不交；提交失败返回它的 `VkResult`；失败时点不前进、`out_point` 不写 | 不改所有权；有要初始化的查询池时，队列自有的初始化命令缓冲排在 `cmdbufs` 之前（[提交的设计](../../queues/submission/design.md)）；命令缓冲在这次提交完成之前不得复位或释放 |
| `panvk_d3d12_internal_queue_submit_markers` | 与 `panvk_d3d12_internal_queue_submit` 相同，另带一次提交的标记数据 `markers`（`lib/kmod/pan_wddm_markers.h` 的 `struct pan_wddm_submit_markers`，可以为 NULL）；队列的提交模式须为 `VK_QUEUE_SUBMIT_MODE_IMMEDIATE` | 与 `panvk_d3d12_internal_queue_submit` 相同；标记不影响返回码，丢弃标记不使提交失败 | 不改所有权；`markers` 及其数组归调用方，本入口返回之后不再读；标记只挂在这次提交的最后一个提交包上 |
| `panvk_d3d12_internal_queue_wait` | 队列已建好；`point` 是之前提交得到的点；`timeout_ns` 是相对超时，`UINT64_MAX` 表示一直等 | 点已到 `VK_SUCCESS`；超时 `VK_TIMEOUT`；队列或完成时间线为空 `VK_ERROR_INITIALIZATION_FAILED`；设备丢失 `VK_ERROR_DEVICE_LOST` | 不改所有权 |
| `panvk_d3d12_internal_timestamp_info` | 逻辑设备已建好；`out_frequency` 与 `out_counter` 非空 | 两项都取到时为真，经两个输出交出频率（Hz）与当前计数；逻辑设备或 kmod 设备为空、输出为空或 kmod 报的频率为 0 时为假，并写一行原因；返回假只影响队列建成行的两项，队列仍然可用 | 不改所有权 |
| `panvk_d3d12_internal_queue_destroy` | 队列上不再有提交，且逻辑设备仍然有效；`skip_wait` 为真表示调用方已经决定不等（设备已移除、前端正在收尾）；指针可以为 NULL | `skip_wait` 为真时 `VK_SUCCESS`（不等）；`skip_wait` 为假而 kmod 设备已移除时 `VK_ERROR_DEVICE_LOST`（不等）；其余返回等待那一步的结果：`VK_SUCCESS`、`VK_TIMEOUT`（时限内没有完成）或等待本身的失败码 | 按 `skip_wait` 与 kmod 设备的移除标志决定要不要 CPU 等到最后一个提交点（最多 10 s），再销毁查询池初始化用的命令池（建过时）、拆 PanVK GPU 队列与完成时间线；超时或失败时仍然拆并写一行说明；队列为空时什么也不做 |
| `panvk_d3d12_internal_queue_present_handles` | 队列已建好且由本节建出；三个输出非空；可在任意时点调用 | 查询完成时为真，经三个输出交出运行时上下文句柄（可以为空）、硬件队列句柄与"有没有硬件队列"；队列为空、队列不是 CSF 队列（架构小于 10）、组号为 0 或输出为空时为假，三个输出清零并写一行原因 | 不改所有权；两个句柄归 kmod 设备。`out_has_hw_queue` 为假时 `out_hw_queue` 写 0 |
| `panvk_d3d12_internal_queue_group` | `vk_queue` 是 CSF 架构（v10 及以后）的 PanVK GPU 队列的 `vk` 成员 | 组号；`vk_queue` 为空时回 0 | 不改所有权；实现在带 `-DPAN_ARCH=10` 的库（`panvk_d3d12_queue_group.c`） |
| `panvk_d3d12_internal_queue_group_handle` | 队列由本节建出；供 GPU 等待与信号、组查询取队列的内核上下文 | 架构不小于 10 时按 `panvk_d3d12_internal_queue_group` 回队列的 CSF 组号；架构小于 10 或队列为空时回 0（内核组号从 1 起，0 不是合法句柄） | 不改所有权，只交出组号的取值 |
| `panvk_d3d12_internal_queue_group_for_test` | 只供单测；头文件里的 `static inline`，与 `panvk_d3d12_internal_queue_group_handle` 同一取值 | 架构不小于 10 时回队列的组号，否则或队列为空时回 0 | 不改所有权 |

- 一条 D3D12 命令队列对应内部逻辑设备上的一条 PanVK GPU 队列（一个固件组、一个内核上下文），另有一条完成时间线。队列建在内部逻辑设备上，而逻辑设备建时不建队列，因此拆队列必须早于拆逻辑设备。拆队列按 `skip_wait` 与移除标志决定要不要等最后一个提交点。
- 标记只在立即提交模式下随同一次提交交到 kmod：满足时 PanVK 一侧把 `markers` 记进队列对象，`gpu_queue_submit` 分包时只挂在这次提交的最后一个提交包上，调用返回之后清空；队列不是立即模式、或这次提交一个提交包也没有时丢弃标记、仍然提交，各写一行原因（只写第一次）。标记数据只在这次提交期间有效，PanVK 与 kmod 都不保存它们。
- 优先级原样交给 PanVK 的建队列路径；D3D12 的队列类型不参与这里的建法，三类队列都建在 GPU 族上。
- 提交点从 1 起，每次成功提交加 1；0 个命令缓冲的提交也推进一个点。提交是同步的，返回时命令已经交到队列的内核上下文。
- 本节入口不加锁。同一条队列的建、拆、等待与提交由调用方串行化；不同的队列之间没有共享状态。取句柄一项只读：查 kmod 的组句柄表与硬件队列记录（各自带锁）。设备一节的 `panvk_d3d12_internal_device_lost` 同样只读，读 kmod 设备的标志。

设备后端表的队列一节另有一项跨队列 GPU 等待 `queue_gpu_wait_queue`（`HRESULT (*)(struct d3d12_device *, void *queue, void *other, uint64_t point, uint64_t *inout_point)`），供保留资源的整份零页绑定跨队列排序（[保留资源的设计](../../tiled/reserved/design.md)的"其它队列的次序"）。它没有 PanVK 一侧的入口，由 `src/panfrost/d3d12/d3d12_device_panvk.c` 的 `d3d12_panvk_queue_gpu_wait_queue` 直接实现、装表（同一文件的 `d3d12_panvk_queue_completion_fence` 交出一条 PanVK 队列完成时间线的内核栅栏与某个点对应的值，视频子表的 `group_gpu_wait_queue` 经它取等待的对象）：

| 步骤 | 做法 |
|---|---|
| 判参数 | 设备与内部逻辑设备在；两条队列非空且不同、`inout_point` 非空，否则 `E_INVALIDARG` 并写一行原因；`point` 为 0 回 `S_OK` |
| 已到点 | `panvk_d3d12_internal_queue_wait(other, point, 0)` 成功时回 `S_OK`，不发等待与信号；回设备丢失时 `DXGI_ERROR_DEVICE_REMOVED` |
| 取对象 | `queue` 的内核上下文取 `panvk_d3d12_internal_queue_group_handle`；两条队列的完成时间线经 `panvk_d3d12_internal_queue_completion` 与 `vk_wddm_sync_resolve` 换成 WDDM 监视栅栏（与稀疏一节 `sparse_queue_sync_point` 同一取法）；取不到时 `E_FAIL` 并写一行原因 |
| GPU 等待 | `pan_wddm_fence_wait_from_gpu(kmod, 上下文, 1, other 的栅栏, point)` |
| GPU 信号 | `pan_wddm_fence_signal_from_gpu(kmod, 上下文, queue 的栅栏, *inout_point + 1)`，随后 `panvk_d3d12_internal_queue_note_sparse_done(queue, *inout_point + 1)`、`*inout_point` 加一 |
| 失败 | 等待或信号回 `-ENODEV` 时 `DXGI_ERROR_DEVICE_REMOVED`，其余 `E_FAIL`；写一行原因（两条队列、上下文、栅栏、值与返回码）；信号失败时等待已排进上下文，`*inout_point` 不变 |

信号的理由：`queue` 此后的页表更新由分页上下文执行，只等 `queue` 完成时间线上的 `FenceValue`，不经过渲染上下文里的 GPU 等待；以信号之后的点为同步点，页表更新才排在等待之后。D3D12 传输上 GPU 等待与 GPU 信号不要求在队列的建立区段内，只有建上下文要求（`pan_wddm_xport_d3d12.c` 的 `d12_create_context_virtual`）。

## 呈现一节的接口

取呈现要的两个句柄走两处 D3D12 前端一侧的接口，PanVK 一侧的入口在队列一节的接口里（`panvk_d3d12_internal_queue_present_handles`）。规则见 [design.md](design.md) 的"呈现一节"。

| 接口 | 位置 | 调用条件 | 返回 |
|---|---|---|---|
| `d3d12_queue_present_handles` | `src/panfrost/d3d12/d3d12_queue.c`，前端的只读查询 | 队列对象已建出；三个输出非空 | 成功 `S_OK`，经三个输出交出运行时上下文句柄、硬件队列句柄与"有没有硬件队列"；队列未建出、设备为空、输出为空或后端失败时 `E_FAIL`，三个输出清零 |
| `d3d12_panvk_queue_present_handles` | `src/panfrost/d3d12/d3d12_queue_panvk.c`，设备后端表"呈现"一节的 `queue_present_handles` | 设备与队列非空；三个输出非空 | 转给 PanVK 一侧：成功 `S_OK`，失败 `E_FAIL`；PanVK 一侧的失败原因由那一侧写出 |
| `d3d12_panvk_cmd_blit_image` | `src/panfrost/d3d12/d3d12_present_panvk.c`，设备后端表"呈现"一节的 `cmd_blit_image` | 设备与内部逻辑设备已建出；`cmdbuf`、两个图像、区域数组与过滤方式按下面 PanVK 一侧 blit 入口的条件交下 | 成功 `S_OK`；区域数组分配失败 `E_OUTOFMEMORY`；设备或内部逻辑设备不在、PanVK 一侧判参数不合法 `E_FAIL`（原因由 PanVK 一侧与分配处写出）；`VkResult` 按本模块的规则折算 |
| `d3d12_panvk_cmd_present_order` | `src/panfrost/d3d12/d3d12_device_panvk.c`（static），设备后端表"命令"一节的 `cmd_present_order` | 设备与内部逻辑设备已建出；`cmdbuf` 按下面 PanVK 一侧 `panvk_d3d12_internal_cmd_present_order` 的条件交下；`pfnPresent` 的 Blt 分支一进来调它 | 成功 `S_OK`；设备或内部逻辑设备不在 `E_FAIL`；`VkResult` 按本模块的规则折算。调用方失败时只写一行原因、不报运行时 |

- 设备后端表末尾的"呈现"一节有两项：`queue_present_handles` 与 `cmd_blit_image`，表项在 `src/panfrost/d3d12/d3d12_device_panvk.c` 的 `d3d12_device_backend_panvk` 里填写。
- 队列一项的三个输出先清零：失败时调用方见到的是清零后的值，不必先自己清。

呈现一节另有一个 PanVK 一侧的入口：图像的 blit。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_cmd_blit_image` | `device`、`cmdbuf` 与 `info` 非空；命令缓冲正在录制；`srcImage` 与 `dstImage` 非空，两端布局都是 `VK_IMAGE_LAYOUT_GENERAL`；`regionCount` 非 0 且 `pRegions` 非空；每个区域两端的子资源 `aspectMask` 只有一位、`layerCount` 非 0，`mipLevel` 与数组层落在图像之内；两端的矩形终点的 x 与 y 大于起点、两个角点落在该 mip 级的尺寸之内、z 取 0 与 1；`filter` 是 `VK_FILTER_NEAREST` 或 `VK_FILTER_LINEAR` | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED`，原因由日志写出（对象、区域下标与取值，见"日志行"） | 不改所有权；区域数组只在调用期间读取；区域不合并、不拆分 |

- 后端表"呈现"一节的 `cmd_blit_image` 实现在 `src/panfrost/d3d12/d3d12_present_panvk.c`：把前端的区域换成 `VkImageBlit2`，两端布局写 `GENERAL`，过滤方式按 `VkFilter` 的原值交，区域数组分配失败回 `E_OUTOFMEMORY`。区域个数与次序原样到达 PanVK 一侧。
- 本侧只核上面一栏列出的几条，尺寸取自 `vk_image`；同一图像时区域不重叠、整数与深度格式只用点采样、两端格式的 BLIT 特性与旋转由前端核对。两侧的取值相等由 `d3d12_present_panvk.c` 的编译期断言核对（aspect 位）。

## 命令一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_cmd_pool_create` | 逻辑设备已建好；`out_pool` 非空 | 成功 `VK_SUCCESS` 并经 `out_pool` 交出池；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；建池失败返回它的 `VkResult` | 成功后池归调用方，用 `panvk_d3d12_internal_cmd_pool_destroy` 销毁 |
| `panvk_d3d12_internal_cmd_pool_reset` | 逻辑设备与池已建好 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；复位失败返回它的 `VkResult` | 不改所有权；池里的全部命令缓冲退回初始状态 |
| `panvk_d3d12_internal_cmd_pool_destroy` | 池上交出的命令缓冲不再被提交引用；`pool` 可以为 NULL | 无 | 销毁 `VkCommandPool` 与池对象，连带收回全部命令缓冲 |
| `panvk_d3d12_internal_cmdbuf_acquire` | 逻辑设备与池已建好；`out_cmdbuf` 非空；`reuse` 为 NULL 时分配新的，非 NULL 时复用该句柄（须是本池交出的、已结束录制或已随池复位的句柄） | 成功 `VK_SUCCESS` 并经 `out_cmdbuf` 交出已开始录制的命令缓冲；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；复位、分配或开始失败返回它的 `VkResult`，命令缓冲不交出 | 命令缓冲属于池，归调用方使用；用 `panvk_d3d12_internal_cmdbuf_end` 结束录制，由池的销毁收回 |
| `panvk_d3d12_internal_cmdbuf_end` | `device` 与 `cmdbuf` 非空；这张命令缓冲正在录制 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；结束失败（含录制中记下的错误）返回它的 `VkResult` | 不改所有权 |
| `panvk_d3d12_internal_cmd_barrier` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；四个掩码是 `VkPipelineStageFlagBits2`、`VkAccessFlagBits2` 对应位的取值 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_copy_buffer` | `device` 与 `cmdbuf` 非空，两个缓冲已建成；`size` 非 0 | 成功 `VK_SUCCESS`；参数为空或 `size` 为 0 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_update_buffer` | 同上；`data` 非空；`size` 非 0、不大于 65536、按 4 字节对齐；`offset` 按 4 字节对齐 | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；`data` 只读，返回之后调用方即可释放 |
| `panvk_d3d12_internal_cmd_fill_buffer` | `device` 与 `cmdbuf` 非空，缓冲已建成；`size` 非 0 且按 4 字节对齐；`offset` 按 4 字节对齐 | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_query_pool_create` | 逻辑设备已建好；`query_type` 是时间戳、遮挡、管线统计三种之一；`count` 非 0；`statistics` 在管线统计时非 0、其余类型为 0；统计池要求逻辑设备启用了 `pipelineStatisticsQuery`；`out_pool` 非空 | 成功 `VK_SUCCESS` 并经 `out_pool` 交出查询池；参数为空、类型不在三种里、统计位与类型不配或统计查询没有启用时 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因；建池失败返回它的 `VkResult` | 成功后池归调用方，用 `panvk_d3d12_internal_query_pool_destroy` 销毁 |
| `panvk_d3d12_internal_query_pool_destroy` | 池上没有等待解析的查询；`pool` 可以为 NULL | 无 | 销毁 `VkQueryPool` 与池对象；NULL 什么也不做 |
| `panvk_d3d12_internal_query_pool_reset` | 逻辑设备与池非空；`first` 加 `count` 不越过池的下标范围；这些下标上没有在执行或等待解析的查询；逻辑设备启用了 `hostQueryReset` | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；主机一侧的 `vkResetQueryPool` |
| `panvk_d3d12_internal_cmd_init_query_pool` | `device`、`cmdbuf` 与 `pool` 非空；命令缓冲正在录制、不在渲染通道里 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；整池复位后按池的类型逐下标写一次时间戳，或空开空关一次；只由队列一节的提交入口调用 |
| `panvk_d3d12_internal_cmd_write_timestamp` | `device`、`cmdbuf` 与 `pool` 非空；命令缓冲正在录制；`index` 是池内下标（越界由调用方核对） | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；先复位这一个查询再写，阶段固定 ALL_COMMANDS |
| `panvk_d3d12_internal_cmd_begin_query` | `device`、`cmdbuf` 与 `pool` 非空；池是遮挡池或统计池；命令缓冲正在录制；`index` 是池内下标 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；`precise` 置精确位，`reset` 为真时先复位这一个槽再开始 |
| `panvk_d3d12_internal_cmd_end_query` | 同上；`index` 在同一张命令缓冲里刚刚开始过 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_copy_query_results` | 同上；`count` 非 0；`offset` 按 8 字节对齐；`stride` 是 8 的倍数且不小于该池一项结果的字节数（时间戳与遮挡 8，统计一项是启用的统计位个数乘以 8）；越界由调用方按 64 位核算。每条结果 64 位、等待 | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_bind_compute_shader` | `device`、`cmdbuf` 与 `shader` 非空；`shader` 是着色器一节的编译入口在本设备上编出的；命令缓冲正在录制 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；着色器归编译入口的调用方，本入口只记下指针 |
| `panvk_d3d12_internal_cmd_dispatch` | `device` 与 `cmdbuf` 非空；三维组数都非 0（0 维由 D3D12 一侧跳过）；已绑好计算着色器 | 成功 `VK_SUCCESS`；参数不合条件 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_dispatch_indirect` | 同上；`buffer` 非空；`offset` 按 4 字节对齐 | 成功 `VK_SUCCESS`；参数不合条件 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_dispatch_indirect_state` | `device`、`cmdbuf`、`args_buffer`、`buffer` 与 `desc` 非空；命令缓冲正在录制；四个偏移与两个步长按 4 字节对齐；项数不超过 128，每项的源偏移对齐、加该项的字节数不超过步长；推常量与递增常量的目的双字号小于 64，顶点槽小于 `MAX_VBS`，索引缓冲项不超过一个；本入口不接受顶点与索引缓冲项；`max_count` 为 0 时什么也不录 | 成功 `VK_SUCCESS`；参数不合条件写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；描述与补丁表只在调用期间读取；派发参数从 `args_buffer` 的 `args_offset` 加 i × `args_stride` 读，状态值从 `buffer` 的 `offset` 加 i × `stride` 读 |
| `panvk_d3d12_internal_cmd_trace_rays_indirect_state` | `device`、`cmdbuf`、`args_buffer`、`buffer` 与 `desc` 非空；命令缓冲正在录制；四个偏移与两个步长按 4 字节对齐；项数不超过 128，每项的源偏移对齐、加该项的字节数不超过步长；推常量与递增常量的目的双字号小于 64；本入口不接受顶点与索引缓冲项；逻辑设备启用了 `VK_KHR_ray_tracing_maintenance1` 与它的 `rayTracingPipelineTraceRaysIndirect2`，分发表里的 `CmdTraceRaysIndirect2KHR` 非空，两个缓冲都能取到设备地址；`max_count` 为 0 时什么也不录 | 成功 `VK_SUCCESS`；参数不合条件写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；描述与补丁表只在调用期间读取；动作参数从 `args_buffer` 的 `args_offset` 加 i × `args_stride` 读（104 字节），状态值从 `buffer` 的 `offset` 加 i × `stride` 读；每条命令先补推常量再录一次 `vkCmdTraceRaysIndirect2KHR` |
| `panvk_d3d12_internal_cmd_set_predicate` | 逻辑设备与命令缓冲非空；命令缓冲正在录制；`buffer` 为空即清状态；非空时逻辑设备启用了 `conditionalRendering`、`offset` 按 4 字节对齐、缓冲有 GPU 地址 | 成功 `VK_SUCCESS`；参数不合条件 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因（含运行中的设备不是 v10） | 不改所有权；D3D12 的谓词区间据此设与清，只读 v10 的命令缓冲状态 |
| `panvk_d3d12_internal_cmd_set_forced_sample_count` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；运行中的架构是 v10（本入口读 v10 的命令缓冲布局）；`count` 是 0、1、4、8、16 之一，其余取值按 0 记并写一行原因；同一个渲染通道里只接受与通道已用取值相同的值，不同时写一行原因并保留通道里的取值，改取值要先结束通道并重开（由前端负责） | 成功 `VK_SUCCESS`；参数为空或架构不是 v10 时写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；取值记在命令缓冲的状态里，绘制时按它写帧缓冲描述符的 `force_samples`、采样位置表、绘制描述符的 `multisample_enable` 与 `sample_mask`。一个渲染通道只有一个取值 |
| `panvk_d3d12_internal_cmd_present_order` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制、是主命令缓冲；运行中的架构是 v10（本入口写 v10 的命令缓冲布局）；重复调只在第一次生效 | 成功 `VK_SUCCESS`；参数为空或架构不是 v10 时写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；把命令缓冲切到三流模式（`state.force_all_streams`）：屏障源侧不收窄、对空的顶点与分块/片元子队列的等待不推迟也不丢、结尾三条流都发结束指令，切的那一刻已推迟的等待当场落地。D3D12 的 Blt 呈现在 `pfnPresent` 里调它，内核排在子队列 0 流之后的 Blt 因此等齐计算与片元（[呈现的执行次序](../../present/flip-present/design.md)）。后端表的 `cmd_present_order` 转到这里（`d3d12_device_panvk.c`） |
| `panvk_d3d12_internal_cmd_predicate_for_test` | 只供单测；命令缓冲非空，三个输出非空 | 读到为真，交出是否开着（含继承）、地址与 `cover_meta`；参数为空或架构不是 v10 为假 | 不改所有权 |

- 一个 D3D12 命令分配器对应本节的一个命令池；命令缓冲属于池，池的复位与销毁是命令缓冲仅有的两个回收点。本节入口都不加锁，同一个池的取用、结束与复位由调用方串行化。
- 本节不提交命令缓冲：提交归队列一节。做法与归属模型见[命令缓冲接入的设计](../../commands/cmdbuf-hook/design.md)。
- 绑定计算着色器的入口单独编（`panvk_d3d12_cmd_shader.c`，按 `PAN_ARCH` 编译），原因见 [命令缓冲接入的设计](../../commands/cmdbuf-hook/design.md)的"绑定计算着色器"。强制采样数的入口同在这个文件，按运行中的架构核对 v10 之后再写命令缓冲的状态。

## 绘制一节的接口

通道推断的职责划分与参数核对见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)；绑定与设状态的设计见[绘制与输入装配的设计](../../draw/draws/design.md)。这里只列调用条件与返回值。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_cmd_begin_rendering` | `device`、`cmdbuf` 与 `info` 非空；命令缓冲正在录制；颜色附件不超过 8 个，个数非 0 时颜色附件数组非空（个数 0 配空数组与深度、模板的 NULL 是合法的无附件）；渲染区域宽与高非 0；层数不小于 1；`viewMask` 与 contents 一类 renderPass 语义的字段为 0。附件视图是纹理一节建出的 | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；`info` 与它指到的附件结构只在调用期间读取 |
| `panvk_d3d12_internal_cmd_end_rendering` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；开与关的配平由调用方记账 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_clear_attachments` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制且通道已开；`count` 非 0 且 `attachments` 非空，`rect_count` 非 0 且 `rects` 非空 | 成功 `VK_SUCCESS`；参数为空或个数为 0 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；两个数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_copy_image_to_buffer` | `device`、`cmdbuf` 与 `info` 非空；命令缓冲正在录制；`srcImage` 与 `dstBuffer` 非空；`regionCount` 非 0 且 `pRegions` 非空；`srcImageLayout` 是 `VK_IMAGE_LAYOUT_GENERAL`；每个区域的 `aspectMask` 只有一位、`layerCount` 非 0 | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；`info` 与区域数组只在调用期间读取；区域不合并、不拆分 |
| `panvk_d3d12_internal_cmd_copy_buffer_to_image` | 同上；`srcBuffer` 与 `dstImage` 非空，`dstImageLayout` 是 `VK_IMAGE_LAYOUT_GENERAL` | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_copy_image` | 同上；`srcImage` 与 `dstImage` 非空，两端布局都是 `VK_IMAGE_LAYOUT_GENERAL`，每个区域两端的子资源各按 `aspectMask` 一位与层数非 0 核对 | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_resolve_image` | `device`、`cmdbuf` 与 `info` 非空；命令缓冲正在录制且不在渲染通道里；`srcImage` 与 `dstImage` 非空，两端布局都是 `VK_IMAGE_LAYOUT_GENERAL`；`regionCount` 非 0 且 `pRegions` 非空；每个区域两端的 `aspectMask` 相同、只有一位，`layerCount` 非 0；源图像采样数大于 1、目的图像采样数为 1；`pNext` 上可挂 `VkResolveImageModeInfoKHR`：`resolveMode` 取 `SAMPLE_ZERO`、`AVERAGE`、`MIN`、`MAX` 之一，`stencilResolveMode` 取 `NONE`、`SAMPLE_ZERO`、`MIN`、`MAX` 之一，`flags` 只可带 `SKIP_TRANSFER_FUNCTION`，源是整数格式时 `resolveMode` 不得是 `AVERAGE` | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；`info` 与区域数组只在调用期间读取；读两端图像的 `samples` 与源图像的 `format`，只用于核对 |
| `panvk_d3d12_internal_cmd_bind_gfx_shaders` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`vertex` 非空，`fragment` 可为空；两段是图形着色器一节的编译入口在本设备上编出的 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；两段着色器归编译入口的调用方，本入口只把指针记进命令缓冲 |
| `panvk_d3d12_internal_cmd_set_gfx_state` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`info` 非空且 `renderPass` 为空、`pNext` 带 `VkPipelineRenderingCreateInfo`、动态状态表恰好列出十二项且数组非空（个数非 0 配空数组列不出这十二项）、`pStages` 至少一项顶点段、`pRasterizationState` 非空 | 成功 `VK_SUCCESS`；参数为空或取值不合约束 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；`info` 与它指到的状态结构只在调用期间读取，不建 `VkPipeline` |
| `panvk_d3d12_internal_cmd_gfx_state_for_test` | 只供单测；`device` 与 `cmdbuf` 非空，`out` 非空 | 读到为真并填好剔除、填充、正面、深度测试与写入、附件 0 的混合使能、采样数、视口、拓扑、模板写掩码，以及动态顶点输入的有效属性掩码、32 个属性格式与偏移及 32 个绑定步长；参数为空为假，`out` 不写 | 不改所有权 |
| `panvk_d3d12_internal_cmd_bind_vertex_buffers` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`count` 非 0 且四个数组非空；`first` 加 `count` 不超过设备的顶点输入绑定上限（PanVK 是 16）；缓冲项可以是 `VK_NULL_HANDLE`（解除该槽位，PanVK 按地址 0、大小 0 处理） | 成功 `VK_SUCCESS`；参数为空、个数为 0 或区间超出上限 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；四个数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_set_vertex_attribute_formats` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`formats` 与 `offsets` 按位置号下标各给出 32 项（项数固定，没有个数参数）；`location_mask` 的每一位是一个要改写的属性位置号，每个位置号都在当前顶点输入的属性有效掩码里、对应格式不是 `VK_FORMAT_UNDEFINED`；仅供 D3D12 前端在设过图形状态之后调用 | 成功 `VK_SUCCESS`，逐个改写属性的格式与字节偏移并置顶点输入的置位与脏位（下一次绘制前重建顶点着色器的驱动集）；参数为空或 `location_mask` 为 0 `VK_ERROR_INITIALIZATION_FAILED`；位置号不在有效掩码里或格式是 `VK_FORMAT_UNDEFINED` 时写一行原因（位置号、格式与有效掩码）返回同一错误，不改任何字段 | 不改所有权；`formats` 与 `offsets` 只在调用期间读取；绑定号与绑定步长不动 |
| `panvk_d3d12_internal_cmd_bind_index_buffer` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`index_type` 只收 `VK_INDEX_TYPE_UINT16` 与 `VK_INDEX_TYPE_UINT32`；`buffer` 可以是 `VK_NULL_HANDLE`（解除索引缓冲），非空时 `size` 非 0 | 成功 `VK_SUCCESS`；参数为空、索引类型表外或非空缓冲配 0 大小 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_set_topology` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`topology` 是合法的 Vulkan 拓扑枚举（`PATCH_LIST` 及以下） | 成功 `VK_SUCCESS`；参数为空或拓扑表外 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_set_patch_control_points` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`count` 在 1 到物理设备报告的 `maxTessellationPatchSize`（PanVK 报 32）之间 | 成功 `VK_SUCCESS`；参数为空或 `count` 在范围之外（写一行原因）`VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_set_viewports` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`count` 非 0 且 `viewports` 非空，`count` 不超过运行时动态状态数组的容量（16）；每个视口的宽度非负，高度为负时 `y` 加高不小于 0 | 成功 `VK_SUCCESS`；参数为空、个数为 0 或超出容量、取值不合法 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_set_scissors` | 同上；`count` 非 0 且 `scissors` 非空，`count` 不超过容量（16） | 成功 `VK_SUCCESS`；参数为空、个数为 0 或超出容量 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_set_blend_constants` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`blend_constants` 非空（四个浮点） | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_set_stencil_reference` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；正反两面取同一个值 |
| `panvk_d3d12_internal_cmd_set_depth_stencil_write` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`depth_write_enable` 非 0 为开 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；模板写掩码正反两面取同一个值 |
| `panvk_d3d12_internal_cmd_draw` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制且通道已开 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_cmd_draw_indexed` | 同上 | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_draw_indirect` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制且通道已开；`buffer` 非空；`max_count` 为 0 时什么也不录；`max_count` 大于 1 要求内部逻辑设备启用 `multiDrawIndirect`，`count_buffer` 非空要求启用 `drawIndirectCount`；参数偏移与计数偏移按 4 字节对齐；带计数或 `max_count` 大于 1 时步长按 4 字节对齐且不小于一条命令的结构（16 或 20 字节） | 成功 `VK_SUCCESS`；参数不合上述条件 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因 | 不改所有权；按带不带索引、有没有计数缓冲选定四个 Vulkan 间接绘制入口之一，参数缓冲的区间与用途位由前端保证 |
| `panvk_d3d12_internal_cmd_draw_indirect_state` | `device`、`cmdbuf`、`buffer` 与 `desc` 非空；命令缓冲正在录制；偏移、步长与动作偏移按 4 字节对齐，带计数缓冲时计数偏移也按 4 字节对齐（计数从 32 位字读取）；动作偏移加一条动作参数的字节数（16 或 20）不超过步长；项数不超过 128，每项的源偏移对齐、加该项的字节数不超过步长；推常量与递增常量的目的双字号小于 64，顶点槽小于 `MAX_VBS`，索引缓冲项不超过一个，有索引缓冲项时 `indexed` 为真；`max_count` 为 0 时什么也不录 | 成功 `VK_SUCCESS`；参数不合上述条件写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；描述与补丁表只在调用期间读取；每条命令录一次只含一条命令的间接绘制，带索引缓冲项时按 16 位与 32 位各录一遍 |
| `panvk_d3d12_internal_cmd_clear_color_image` | `device` 与 `cmdbuf` 非空；命令缓冲正在录制；`image` 非空、`clear_value` 数组非空、`range` 非空 | 成功 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权；整张清一张颜色图像，布局写 `GENERAL` |
| `panvk_d3d12_internal_cmd_bind_xfb_buffers` | `device`、`cmdbuf` 与三个数组非空；命令缓冲正在录制；内部逻辑设备启用了 `transformFeedback`；变换反馈在这张命令缓冲上没有活动。空句柄换成内部设备的 16 字节空缓冲、偏移 0、大小 0 | 成功 `VK_SUCCESS`；参数为空、能力没有启用或偏移不是 4 的倍数 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因 | 不改所有权；三个数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_begin_xfb` | 同上；四个计数缓冲一次给全，空计数缓冲按 Vulkan 的约定从 0 计数 | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_end_xfb` | 同上；把四个流的偏移槽写回计数缓冲 | 同上 | 同上 |
| `panvk_d3d12_internal_xfb_null_buffer` | 逻辑设备已建好 | 建好的 16 字节空缓冲；设备为空或建设备时没有建出时 `VK_NULL_HANDLE` | 不改所有权；句柄随设备销毁失效 |

- 本节入口只往正在录制的命令缓冲里写：开通道经 `CmdBeginRendering`、结束经 `CmdEndRendering`、清除经 `CmdClearAttachments`，拷贝经 `CmdCopyImageToBuffer2`、`CmdCopyBufferToImage2` 与 `CmdCopyImage2`，解析经 `CmdResolveImage2`，绑定经设备的 `shader_ops`，设状态折成动态状态后经 `shader_ops` 交给命令缓冲，输入装配经 `CmdBindVertexBuffers2` 与 `CmdBindIndexBuffer2` 绑定，动态状态经 `CmdSetPrimitiveTopology`、`CmdSetPrimitiveRestartEnable`、`CmdSetPatchControlPointsEXT`、`CmdSetViewportWithCount`、`CmdSetScissorWithCount`、`CmdSetBlendConstants`、`CmdSetStencilReference`、`CmdSetDepthWriteEnable` 与 `CmdSetStencilWriteMask` 写进命令缓冲，两类绘制经 `CmdDraw` 与 `CmdDrawIndexed` 录制，间接绘制经 `CmdDrawIndirect`、`CmdDrawIndexedIndirect`、`CmdDrawIndirectCount` 或 `CmdDrawIndexedIndirectCount` 之一录制，整张清颜色图像经 `CmdClearColorImage` 录制，改写属性格式的入口直接写命令缓冲的动态顶点输入（不经过 Vulkan 分发表），不建 `VkRenderPass`、`VkFramebuffer` 与 `VkPipeline`。
- 拷贝三项的图像布局一律 `VK_IMAGE_LAYOUT_GENERAL`，区域由前端按 D3D12 的足迹换算好（行距按纹素、图像高度按行、0 表示紧凑排布），12 字节纹素的行距不能整除时前端按行拆成多段，PanVK 一侧收到的区域个数就是段数。足迹换算与拆行的规则见[纹理拷贝的设计](../../draw/texture-copy/design.md)。
- 解析一项的区域、方式与转换位由前端换算好（规则在 `src/panfrost/d3d12/d3d12_resolve_rules.h`）。后端表"绘制"一节的 `cmd_resolve_image` 实现在 `src/panfrost/d3d12/d3d12_draw_panvk.c` 的 `d3d12_panvk_cmd_resolve_image`：把 `struct d3d12_draw_image_resolve` 换成一个 `VkImageResolve2`，两端布局写 `GENERAL`，`pNext` 挂 `VkResolveImageModeInfoKHR`；设备或内部逻辑设备缺席回 `E_FAIL`，区域为空回 `E_INVALIDARG`，`VkResult` 按"返回码"一节折算。`vk_meta` 只认 `SKIP_TRANSFER_FUNCTION`、平均只对浮点成立，两条拒绝的理由见 [design.md](design.md) 的"解析一项"。
- 后端表"绘制"一节的 `cmd_` 成员与本节入口一一对应，只供单测的读回图形状态与不录命令的变换反馈空缓冲查询除外；改写属性格式的一项经 `cmd_set_vertex_attribute_formats`（`src/panfrost/d3d12/d3d12_draw_panvk.c` 的 `d3d12_panvk_cmd_set_vertex_attribute_formats`）转接，格式按 `uint32_t` 传、转接里换回 `VkFormat`。间接绘制一项见 `d3d12_cmd_backend.h` 的"绘制"一节与[间接绘制的参考](../../queries-indirect/draw-indirect/reference.md)，变换反馈三项见 `d3d12_cmd_backend.h` 同名一项与[流输出的参考](../../gs-tess-so/stream-output/reference.md)。
- 本节入口不加锁，同一命令缓冲的调用由调用方串行化。

## 间接执行的补丁表

三个改列表状态的入口共用一份描述。补丁表的一项：

| 字段 | 含义 |
|---|---|
| `kind` | `D3D12_ISTAT_PUSH32`（1）、`INCR`（2）、`VB`（3）、`IB`（4） |
| `src_offset` | 这一项的参数在一条命令里的字节偏移 |
| `dst` | 推常量的双字号（`PUSH32` 与 `INCR`）、顶点缓冲的槽号（`VB`）；`IB` 不用 |
| `reserved` | 写 0 |

描述 `struct d3d12_istat_desc`：项数与项数组（最多 128 项）、`restart16` 与 `restart32`（签名改索引缓冲时两遍的图元重启开关）、`zero_vb` 与 `zero_vb_size`（设备级全零顶点缓冲与字节数）、`zero_formats`（按属性位置号的取零格式，`VkFormat` 的原值按 32 位传）。

PanVK 一侧的同名结构在 `panvk_d3d12_core.h`（由 `panvk_d3d12.h` 包含）。前端不引 Vulkan 头，`zero_vb` 按不透明指针传。

补丁表的一项按指针整体交给 PanVK，两份逐字节相同。描述在转接处经 `d3d12_panvk_istat_desc`（`src/panfrost/d3d12/d3d12_panvk_backend.h`）逐字段换算成 `struct panvk_d3d12_istat_desc`，两份不要求布局相同。编译期断言的清单见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md#补丁表的四种项)。

## 纹理一节的接口

修饰符的路线（五个掩码各一条）、可建判定与子资源口径的细节见[图像互通的设计](../../textures/image-interop/design.md)。可显示资源的两个掩码另见[布局规则的设计](../../textures/layouts/design.md)的"可显示路线"。这里只列调用条件与返回值。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_image_query` | 逻辑设备已建好；`create_info` 与 `out_info` 非空；`layout_mask` 是七个标准掩码之一；可显示线性掩码还要求 `pNext` 链上有显式线性修饰符（修饰符是线性、平面数为 1、行距非 0），视频线性掩码要求显式修饰符描述两个平面（多层时每个平面有层距），显式修饰符掩码要求 `pNext` 链上有一个带行距的线性显式修饰符或一个只含一个修饰符的列表 | 成功 `VK_SUCCESS` 并填好大小、对齐（4096）、布局类别、平面数、修饰符与"布局与共用函数相同"；参数不合法（含可显示线性掩码的显式修饰符不合要求）`VK_ERROR_INITIALIZATION_FAILED`；PanVK 判不可建（格式、尺寸、mip、层数或采样数）或可显示、视频与显式修饰符路线的形状、格式不合要求时 `VK_ERROR_FORMAT_NOT_SUPPORTED`；建布局失败返回 `panvk_image_init` 的 `VkResult` | 不改所有权，不建 Vulkan 对象 |
| `panvk_d3d12_internal_image_create` | 逻辑设备与内存对象已建好；`create_info`、`out_image` 与 `out_address` 非空；`layout_mask` 同上；`offset` 加图像大小不超过内存对象 | 成功 `VK_SUCCESS`，经 `out_image` 交出图像、经 `out_address` 交出 GPU 地址（内存对象的地址加偏移）；参数不合法（含可显示线性掩码的显式修饰符不合要求）或超界 `VK_ERROR_INITIALIZATION_FAILED`；判不可建或可显示与视频路线的形状、格式不合要求 `VK_ERROR_FORMAT_NOT_SUPPORTED`；建图像或绑定失败返回它的 `VkResult`。绑定失败先销毁图像 | 成功后图像归调用方，用 `panvk_d3d12_internal_image_destroy` 销毁；图像引用内存对象的存储，销毁图像不改变内存对象 |
| `panvk_d3d12_internal_image_destroy` | device 或 image 为空时什么也不做 | 无 | 销毁图像对象 |
| `panvk_d3d12_internal_image_subresource` | `image` 是本节建立的；`out_info` 非空；`plane`、`mip_level` 与 `array_layer` 各在平面数、mip 级数与层数之内；平面 0 是颜色或深度，模板平面在末位；三维图像只有一层 | 成功 `VK_SUCCESS` 并填好偏移、大小、行距、片距、层距与 AFBC 头部区间；参数为空或下标越界 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权 |
| `panvk_d3d12_internal_format_features` | 逻辑设备已建好；`out` 非空；`format` 是 Vulkan 格式，没有对应项时传 `VK_FORMAT_UNDEFINED` | 成功 `VK_SUCCESS` 并填好三组特性位与采样数掩码；参数为空 `VK_ERROR_INITIALIZATION_FAILED`。格式不受支持不是失败：四组量都为 0 | 不改所有权，不建对象 |
| `panvk_d3d12_internal_image_view_create` | 逻辑设备与图像已建好；`params`、`out_view` 与 `out_descs` 非空，`image` 非空；视图维度与图像类型相容（二维看三维图像要有 `2D_ARRAY_COMPATIBLE` 位，立方要有 `CUBE_COMPATIBLE` 位）；`aspects` 非 0 且都在图像的 aspect 里，`format` 带这些 aspect；mip 与层的范围不超出图像、两个个数非 0（三维图像的层按 z 片数）；视图用途取图像在所看 aspect 上的用途，不另设核对 | 成功 `VK_SUCCESS`，经 `out_view` 交出视图、经 `out_descs` 交出两份 32 字节描述（`texture` 是 SRV 用的纹理描述，`storage` 是 UAV 用的存储描述；图像没有存储用途时 `storage` 为全 0）；参数不合法 `VK_ERROR_INITIALIZATION_FAILED`；建视图失败返回它的 `VkResult` | 成功后视图归调用方，用 `panvk_d3d12_internal_image_view_destroy` 销毁；视图引用图像的存储，销毁视图不改变图像 |
| `panvk_d3d12_internal_image_view_destroy` | 拆视图先于拆它引用的图像；device 或 view 为空时什么也不做 | 无 | 销毁视图对象 |

`layout_mask` 的七个标准取值：三个布局类别集合、两个可显示资源路线、一个视频平面格式路线与一个显式修饰符路线（数值同前端 `d3d12_layout_rules.h` 的 `D3D12_IMAGE_LAYOUT_*`，前端适配文件用 `static_assert` 核对）：

| 掩码 | 含义 | 修饰符路线 |
|---|---|---|
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_ALL`（7） | 线性、u-interleaved 与 AFBC 都允许 | `VK_IMAGE_TILING_OPTIMAL`，PanVK 按缺省路线挑，可以是 AFBC |
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_NO_AFBC`（3） | 不允许 AFBC（不带 RT、DS 的放置纹理） | 修饰符列表 `{u-interleaved, 线性}` |
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_LINEAR_ONLY`（1） | 只允许线性（CPU 可见堆与行主序描述） | `VK_IMAGE_TILING_LINEAR` |
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_DISPLAYABLE_AFBC`（8） | 可显示资源的 AFBC 路线 | 修饰符列表仅含 AFBC 16×16、SPARSE、YTR（`0x0800000000000051`）；格式须是显示控制器能按 AFBC 扫描的 8 位或 10 位 RGB |
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_DISPLAYABLE_LINEAR`（16） | 可显示资源的线性路线 | 显式线性修饰符，行距取 `create_info` 的 `pNext` 链上 `VkImageDrmFormatModifierExplicitCreateInfoEXT` 的 `pPlaneLayouts[0].rowPitch` |
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_VIDEO_LINEAR`（32） | 视频平面格式（NV12、P010）的唯一一条路线 | 显式线性修饰符描述两个平面：`pPlaneLayouts` 两项，各带该平面在层内的偏移与两个平面共用的行距，多层时给层距（`arrayPitch`）；三项由前端按公共层布局转交 |
| `PANVK_D3D12_IMAGE_LAYOUT_MASK_EXPLICIT_MODIFIER`（64） | 跨 API 共享的纹理按描述块或头部的修饰符重建 | 线性带行距时按显式线性修饰符（单 mip 单层）；其余按只含这一个修饰符的列表。只收线性、AFBC 0x51 与 16x16 交错 |

- 两个可显示掩码是整值比较的路线，不是类别集合：它们要求描述是二维、单 mip、单层、单采样、颜色格式。形状、AFBC 的扫描格式或 PanVK 的 AFBC 资格不合时返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`；显式修饰符不合要求时返回 `VK_ERROR_INITIALIZATION_FAILED`（[布局规则](../../textures/layouts/design.md) 的"可显示路线"）。线性掩码的显式修饰符由前端适配文件转交（建图像参数的 `row_pitch`），本侧不自己计算行距。
- 视频线性掩码同样整值比较：要求 `pNext` 链上有显式线性修饰符且描述两个平面（平面数等于格式的平面数、行距非 0、多层时每个平面有层距），形状是二维、单 mip、单采样、多平面颜色格式；不合时按原因登记一次并返回 `VK_ERROR_INITIALIZATION_FAILED` 或 `VK_ERROR_FORMAT_NOT_SUPPORTED`。可建按线性 tiling 判：它建的显式线性图像与线性 tiling 是同一份布局（[布局规则](../../textures/layouts/design.md) 的"视频线性路线"）。
- 显式修饰符掩码同样整值比较：`pNext` 链上要么是带行距的线性显式修饰符（单 mip 单层），要么是只含一个修饰符的列表；修饰符只收线性、AFBC 0x51 与 16x16 交错。修饰符与形状或格式不配时按原因登记一次并返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`；参数缺失返回 `VK_ERROR_INITIALIZATION_FAILED`（[布局规则](../../textures/layouts/design.md) 的"显式修饰符路线"）。
- 单个类别位的取值：`PANVK_D3D12_IMAGE_LAYOUT_LINEAR` 1、`PANVK_D3D12_IMAGE_LAYOUT_U_INTERLEAVED` 2、`PANVK_D3D12_IMAGE_LAYOUT_AFBC` 4。
- `struct panvk_d3d12_image_info`：`size` 是各平面合起来的总字节数（与 `panvk_GetImageMemoryRequirements2` 非稀疏大小同口径）、`alignment` 是 4096、`layout` 是单个类别位、`plane_count` 是平面数；`modifier` 是 PanVK 选出的 64 位修饰符原值；`shared_layout_match` 回答这个图像的布局与两个前端共用的 `pan_wddm_shared_layout` 按同一组属性计算出的布局是否逐级逐平面相同，为假时 `shared_layout_diff` 是第一处不同的字段名。
- `struct panvk_d3d12_subresource_info`：`offset` 相对图像起点；`row_pitch` 在 AFBC 时按超级块；`afbc_header_offset` 与 `afbc_header_size` 只在 AFBC 时非 0，区间从子资源起点到载荷起点，三维按第一个 Z 片。
- `struct panvk_d3d12_format_features`：`optimal_tiling` 与 `linear_tiling` 是最优与线性 tiling 的特性位（PanVK 对两种 tiling 写同一份回答，两组总相等），`buffer` 是缓冲的特性位，三者取值同 `VkFormatFeatureFlags2`；`sample_counts` 是二维最优图像的采样数掩码，取值同 `VkSampleCountFlags`。格式不受支持时四组量都为 0。各量的来历见[格式表的设计](../../textures/formats/design.md)的"能力来源"。
- `struct panvk_d3d12_image_view_params`：视图的图像、格式、维度、aspect 与 mip、层的范围，加 `VkComponentMapping`。视图用途不作为参数：取图像在所看 aspect 上的用途。
- `struct panvk_d3d12_image_view_descs`：两份 32 字节的 Valhall 纹理描述，字节布局，头文件不引 genxml 的类型。`texture` 取视图 `descs.tex[0]`，`storage` 取 `descs.storage_tex[0]`；图像在所看 aspect 上没有存储用途时 `storage` 为全 0。描述就是 PanVK 为这个视图写下的字节；`Surfaces` 字段指向视图自己的描述表，同一图像上另建的视图只在这一字段上不同。架构核对见[纹理视图的设计](../../textures/texture-views/design.md)的"编码"。

## 光线追踪一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_rt_build_sizes` | 任何时点；`desc` 与 `out_sizes` 非空 | 取到三项大小时为真；参数为空、内部逻辑设备没有启用加速结构、类型不是顶层与底层、基数排序或公共查询失败时为假，`out_sizes` 写三个 0 | 不改所有权，`desc` 与几何数组只在调用期间读取 |
| `panvk_d3d12_internal_cmd_rt_build` | 命令缓冲正在录制；`info_count` 非 0（多份时整组一次录进一次 `vkCmdBuildAccelerationStructuresKHR`） | 全部录完 `VK_SUCCESS`；参数不合法 `VK_ERROR_INITIALIZATION_FAILED`；公共构建的录制失败返回它的 `VkResult` | 不改所有权；栈上对象在返回前拆除 |
| `panvk_d3d12_internal_cmd_rt_copy` | 同上 | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_rt_postbuild_info` | 同上 | 同上 | 同上 |
| `panvk_d3d12_internal_rt_driver_identifier` | 任何时点；`out` 是 32 字节的数组 | 取到标识时为真；设备为空、没有 kmod 设备或没有启用加速结构时为假 | 不改所有权，写出的标识归调用方 |
| `panvk_d3d12_internal_rt_omm_build_sizes` | 任何时点；`desc` 与 `out_sizes` 非空，`desc` 的项数等于 26 组之和 | 取到三项大小时为真（结果大小是微贴图的压缩后大小、构建草稿是 26 个组计数器、更新草稿为 0）；参数为空或内部逻辑设备没有启用加速结构时为假，`out_sizes` 写三个 0 | 不改所有权，`desc` 只在调用期间读取 |
| `panvk_d3d12_internal_cmd_rt_omm_build` | 命令缓冲正在录制；`info` 与 `info->desc` 非空，目标与草稿缓冲非空且偏移在缓冲之内 | 录完 `VK_SUCCESS`；参数不合法 `VK_ERROR_INITIALIZATION_FAILED`；构建一遍的录制失败返回它的 `VkResult` | 不改所有权；栈上对象与管线在返回前拆除 |
| `panvk_d3d12_internal_rt_omm_driver_identifier` | 任何时点；`out` 是 32 字节的数组 | 取到标识时为真（`driverUUID` 与微贴图格式的兼容 UUID）；参数为空或没有启用加速结构时为假 | 不改所有权，写出的标识归调用方 |

- 不透明度微图的三项按地址收 OMM 数组，不建 `VkMicromapEXT` 对象；三角形几何的 OMM 链接（OMM 数组地址、下标缓冲地址与步长、下标格式、`BaseLocation`）随构建的中立描述一起交，不另设入口。见[光线追踪的设计](../../advanced/raytracing/design.md)的"不透明度微图"。
- 前端结构 `panvk_d3d12_rt_omm_build_desc` 与 `panvk_d3d12_rt_omm_build_args` 的前一半由本接口定义（`panvk_d3d12.h` 的子头 `panvk_d3d12_api_rt.h`），D3D12 一侧的同形结构在 `d3d12_rt_rules.h` 与 `d3d12_device.h`。
- 前端结构 `d3d12_rt_build_desc` 在 `d3d12_rt_rules.h`，`d3d12_rt_build_loc`、`d3d12_rt_build_sizes`、`d3d12_rt_build_args`、`d3d12_rt_copy_args`、`d3d12_rt_postbuild_info`、`d3d12_rt_postbuild_args` 在 `d3d12_device.h`；PanVK 一侧的 `panvk_d3d12_rt_*` 与它们同形。
- 中立编号的取值与 Vulkan 的同名枚举相同：加速结构类型、几何类型、顶点格式、索引类型与拷贝模式由后端在编译期断言核对后直接取值。拷贝模式有五个取值，其中 4 是工具可视化（DDI 的 `VISUALIZATION_DECODE_FOR_TOOLS`）：它不是 Vulkan 的取值，克隆、压缩、序列化与反序列化分别取 0～3。模式 4 仍走 `panvk_d3d12_internal_cmd_rt_copy` 一个入口，前端与 PanVK 之间不另加表入口；解码由 PanVK 一侧的 `src/panfrost/vulkan/bvh/decode.comp` 按架构编译、分两遍计算派发完成（[光线追踪的参考](../../advanced/raytracing/reference.md)）。
- 模式 4 的目的地既交原地址又交"缓冲、偏移与缓冲从偏移起的余下字节数"：解码大小只有加速结构头部知道，写不写得下由 PanVK 一侧按它判。
- 五个入口的前提相同：内部逻辑设备启用了 `VK_KHR_acceleration_structure`。没有启用时写原因并失败。入口之间的取值约定与日志行见[光线追踪的参考](../../advanced/raytracing/reference.md)。

## 光追管线一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_rt_pipeline_create` | 逻辑设备已建好，内部逻辑设备启用了 `VK_KHR_ray_tracing_pipeline` 与 `VK_KHR_pipeline_library`；`desc` 与 `out_pipeline` 非空 | 建成 `VK_SUCCESS`；参数不合法、扩展没有启用或取值不合 `VK_ERROR_INITIALIZATION_FAILED`；分配失败 `VK_ERROR_OUT_OF_HOST_MEMORY` 或 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | 建成的管线或管线库归调用方，用销毁入口拆；`desc` 的数组与四套布局只在调用期间读取 |
| `panvk_d3d12_internal_rt_pipeline_group_handles` | 同上；`data_size` 不小于组数乘 32 | `VK_SUCCESS`；同上两类失败 | 写出调用方的缓冲，不改管线 |
| `panvk_d3d12_internal_rt_pipeline_group_stack_size` | 同上；组号小于组数 | 返回该组的字节数，取不到时为 0 | 不改所有权 |
| `panvk_d3d12_internal_rt_pipeline_destroy` | 引用这条管线的最终管线已拆 | 无返回值 | 交出管线即收回 |
| `panvk_d3d12_internal_cmd_bind_rt_pipeline` | 命令缓冲正在录制；管线是本节的建立入口交回的那一个 | `VK_SUCCESS`；参数不合法或扩展没有启用 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权，命令缓冲只写命令行 |
| `panvk_d3d12_internal_cmd_set_rt_stack_size` | 同上；栈大小不小于 1 | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_trace_rays` | 同上；`desc` 非空 | 同上 | 同上 |
| `panvk_d3d12_internal_cmd_trace_rays_indirect2` | 同上；`buffer` 非空、`offset` 按 4 字节对齐；逻辑设备启用了 `VK_KHR_ray_tracing_maintenance1` 与它的 `rayTracingPipelineTraceRaysIndirect2`；`buffer` 的设备地址取得到；分发表里的 `CmdTraceRaysIndirect2KHR` 非空 | `VK_SUCCESS`；参数不合法、扩展或特性没有启用、入口为空或地址取不到 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因 | 不改所有权；缓冲句柄只在录制期间存进命令流 |

- 前端结构 `d3d12_rt_stage`、`d3d12_rt_group`、`d3d12_rt_pipeline_desc`、`d3d12_rt_region` 与 `d3d12_rt_trace_rays` 在 `d3d12_device.h`；PanVK 一侧的 `panvk_d3d12_rt_*` 与它们同形。
- 命令的几项走 Vulkan 的光追绑定点。四套描述符集与推常量经绑定的两个入口交下来，阶段位是六个光追阶段之或；PanVK 的分发表按这些位把集合写进命令缓冲的光追一组。
- 间接光追派发一项把缓冲的设备地址加偏移原样交给 `vkCmdTraceRaysIndirect2KHR`：那一份 `VkTraceRaysIndirectCommand2KHR` 只在 GPU 上读，驱动既不另写一份也不回写；地址只要求 4 字节对齐。三个维度为 0 的那一条由 PanVK 的换算着色器按"组数为 0"处理，不在本入口判。
- 带计数缓冲的光追派发由前端的内部计算着色器 `indirect_rays_count`（`src/panfrost/d3d12/internal_shaders/indirect_rays_count.comp`，编成 `d3d12_internal_spirv.h`）先按计数把命令整份改写进命令池的临时缓冲，再由本节的入口逐条派发。这只内部着色器不属于本接口：它由 D3D12 前端的派发助手经"命令"一节的绑定计算着色器、推常量与派发三项送进命令缓冲。
- 命令的几项都不做 D3D12 的规范核对，只核参数非空、扩展与特性已启用；表的对齐与步长、三维之积的上限、没有设光追管线时不录由前端判断。
- 取值约定、日志行与返回码折算见[光线追踪的参考](../../advanced/raytracing/reference.md)的"后端表的光追管线与命令入口"与"日志行"。

## 视频一节的接口

视频子表装在设备后端表的 `video` 一项（`struct d3d12_video_backend`，定义在 `src/panfrost/d3d12/d3d12_video_backend.h`），把堆的分配映射到 32 位视频地址与把映射解掉；前端不认 kmod，映射要的分页队列与同步对象由本节的命令缓冲提供。映射以堆的分配为单位、按堆缓存（[堆的设计](../../memory/heaps/design.md)的"32 位视频映射"）。映射两项之后依次是上下文组的三项、执行器的五项、延后段的四项、W 专用队列的两项、跨队列 GPU 等待一项、VDPU121 计数一项，以及前端库按表调用的编码执行两项与 IEP2 四项。后续只向表尾追加，不改已有项的签名。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `map32`（`d3d12_panvk_video_backend.map32`） | `dev` 非空、内部物理设备已建好；`allocation` 是堆的核心层分配句柄（已由运行时或 kmod 驻留，本项不再驻留）；`bytes` 是分配大小；`out_va32` 非空 | 成功 `S_OK` 并把映射到的地址写 `*out_va32`（0 不是合法地址，交回 0 按失败处理）；参数为空 `E_INVALIDARG`；物理设备不在、命令缓冲无法创建或内核映射失败 `E_FAIL`，原因写一行（对象、分配句柄与字节数）。失败不改变调用方的状态，下一次调用重试 | 不改所有权；映射的登记归内核，解映射由 `unmap32` 整块放掉 |
| `unmap32`（`d3d12_panvk_video_backend.unmap32`） | 没有返回值。`va32` 是 `map32` 交回的地址、`bytes` 是映射时的字节数；调用前提是视频单元不再访问这段地址（D3D12 规定应用在 GPU 用完之前不得拆堆），调用点在释放堆的内存对象之前。`va32` 为 0 时什么都不做 | 无 | 不改所有权 |
| `d3d12_panvk_video_cmdbuf_destroy` | 释放一台设备的视频命令缓冲：在拆物理设备（连同它持有的 kmod 设备）之前调用，其余时刻不调；命令缓冲没有建过或设备为空时什么都不做 | 无 | 命令缓冲归设备对象（`dev` 存指针），本入口释放 |

内核的一步在 kmod 的视频一层（`pan_wddm_kmod_video_core_map32` 与 `pan_wddm_kmod_video_unmap`）；命令缓冲在 `map32` 的第一次调用时按设备建一块（`pan_wddm_kmod_video_cmdbuf_create`），只为映射的分页队列与同步对象，不用于提交。

上下文组、执行器与延后段的追加项：

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `group_create`（`d3d12_panvk_video_group_create`） | 解码与编码队列在建队列的区段内调用一次。`dev` 是设备，`h_rt_command_queue` 是运行时命令队列句柄（区段按它登记上下文），`plan` 非空且至少一项或要伴随队列，`priority` 是交给 PanVK 的队列优先级 | 成功 `S_OK` 并交出组；计划为空或输出指针为空 `E_INVALIDARG`；内部逻辑设备或 kmod 设备不在、内核建上下文或栅栏失败、PanVK 建伴随队列失败 `E_FAIL` 或 VkResult 折算的码。失败时按相反次序拆掉已建的部分，原因行写出步名、角色、节点序、单元号与返回码 | 组归调用方，用 `group_destroy` 拆 |
| `group_destroy`（`d3d12_panvk_video_group_destroy`） | 组不再被提交引用；`group` 可以为空。`skip_wait` 为真时不 CPU 等栅栏 | 无 | 拆伴随队列、三条组栅栏与视频上下文；次序与建立相反 |
| `group_info`（`d3d12_panvk_video_group_info`） | 只读查询；`group` 与 `info` 非空 | 真：每个角色的节点序、单元号、上下文句柄与建成耗时，以及三条组栅栏的当前值写入 `info`；假：`info` 清零 | 不改所有权 |
| `group_submit`（`d3d12_panvk_video_group_submit`） | 在 `role` 的上下文上提交一张写表；`table` 是 `RKG_VID_SUB_PRIV`，`table_bytes` 是它的字节数，`frame` 与 `tag` 只进日志 | 成功 `S_OK` 并交出这次提交的作业值；组为空、角色没有上下文或表为空 `E_INVALIDARG`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；其余 `E_FAIL` | 不改所有权 |
| `group_gpu_wait`、`group_gpu_signal`（`d3d12_panvk_video_group_gpu_wait`、`_gpu_signal`） | 在 `role` 的上下文上 GPU 等或信号 `which_fence` 到 `value`。`which_fence` 取三条组栅栏或某个角色的作业栅栏；等待的栅栏可以不是 `role` 自己的（接力在 `MAIN` 上等 `AUX` 的作业栅栏）。`role` 为 `COMPANION` 时取伴随队列的内核上下文 | 成功 `S_OK`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；其余 `E_FAIL`。等的 `value` 为 0 时是空操作，信号照发 | 不改所有权 |
| `group_fence_read`（`d3d12_panvk_video_group_fence_read`） | 读一条组栅栏的当前值；`which_fence` 不是三条组栅栏或组为空 | 栅栏值；不接受时返回 0 | 不改所有权 |
| `companion_submit`（`d3d12_panvk_video_companion_submit`） | 一段伴随段：先在伴随队列的上下文上 GPU 等 `which_wait_fence` 到 `wait_value`（0 时不等），再经 PanVK 的内部提交入口交出 `count` 条命令缓冲，最后把 `companion_done` 信号到 `signal_value` | 成功 `S_OK`；等待、提交与信号失败按上面两项折算；组没有伴随队列、命令缓冲为空或等的栅栏不是组栅栏 `E_INVALIDARG` | 命令缓冲归命令分配器，本项只提交、不释放 |
| `group_cpu_signal`（`d3d12_panvk_video_group_cpu_signal`） | 工作线程把一条组栅栏 CPU 信号到 `value`；只接受三条组栅栏 | 成功 `S_OK`；组为空、栅栏不是组栅栏 `E_INVALIDARG`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；其余 `E_FAIL` | 不改所有权 |
| `group_cpu_wait`（`d3d12_panvk_video_group_cpu_wait`） | 工作线程 CPU 等一条组栅栏或某个角色的作业栅栏到 `value`。`timeout_ms` 取 `D3D12_VIDEO_CPU_WAIT_INFINITE` 时不设上限 | 成功 `S_OK`（0 或已经到点也算）；超时 `DXGI_ERROR_WAIT_TIMEOUT`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；其余 `E_FAIL`。等的 `value` 为 0 时不进内核 | 不改所有权 |
| `scratch_create`（`d3d12_panvk_video_scratch_create`） | 给一条队列建一块 CPU 可见的内部缓冲，`bytes` 是字节数；参数为空、组为空或分配失败 | 成功 `S_OK` 并交出 CPU 指针、GPU 地址与句柄；`E_INVALIDARG`、`E_FAIL` 或 `E_OUTOFMEMORY`，原因写一行（字节数与返回码） | 句柄归调用方，用 `scratch_destroy` 拆 |
| `scratch_destroy`（`d3d12_panvk_video_scratch_destroy`） | GPU 不再访问这块缓冲（拆队列时工作线程已经结束）；`handle` 可以为空 | 无 | 释放暂存块 |
| `worker_queue_submit`（`d3d12_panvk_video_worker_queue_submit`） | 工作线程在组里那条专用队列上交一批命令缓冲：`group` 是组，`cmdbufs` 至少一条，`out_point` 非空；只在工作线程内调用，同一条队列的提交由调用方串行化（本项不加锁），不访问任何组栅栏 | 成功 `S_OK` 并交出完成时间线上的点（从 1 起每次加 1）；组为空、组里没有这条队列、命令缓冲为空或输出为空 `E_INVALIDARG`；内存不足 `E_OUTOFMEMORY`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；其余 `E_FAIL`。失败时点不前进 | 命令缓冲归调用方，本项只提交 |
| `worker_queue_wait`（`d3d12_panvk_video_worker_queue_wait`） | CPU 等这条专用队列的完成时间线到达 `point`；`timeout_ms` 取 `D3D12_VIDEO_CPU_WAIT_INFINITE` 时不设上限；`point` 为 0 时不进内核；只由工作线程调用 | 成功 `S_OK`；超时 `DXGI_ERROR_WAIT_TIMEOUT`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；组为空或没有这条队列 `E_INVALIDARG`；其余 `E_FAIL` | 不改所有权 |
| `group_gpu_wait_queue`（`d3d12_panvk_video_group_gpu_wait_queue`） | 在 `role` 的上下文上 GPU 等一条 PanVK 队列 `backend_queue` 的完成时间线到达 `point`，供视频执行器在开段之前等保留资源的初始化点；由视频执行器在队列提交锁与 `reserved_lock` 内调用（拆那条 PanVK 队列之前，记录已在同一把锁内清掉）。栅栏与值经 `d3d12_panvk_queue_completion_fence` 取得，与 `queue_gpu_wait_queue` 同一做法；`role` 为 `COMPANION` 时取伴随队列的内核上下文。只等不信号 | 成功 `S_OK`（`point` 为 0 或按 0 超时查得已到点时不进内核等待）；组、kmod 设备或队列为空、角色没有上下文 `E_INVALIDARG`；设备丢失 `DXGI_ERROR_DEVICE_REMOVED`；取不到栅栏或等待失败 `E_FAIL`，原因写一行 | 不改所有权 |

上下文组的三项在建队列与拆队列时调用；执行器的五项由 `d3d12_video_exec.c` 在队列提交锁内调用；延后段的四项由 `d3d12_video_deferred.c` 的工作线程调用；`group_gpu_wait_queue` 由 `d3d12_video_exec.c` 在开段之前调用。设计见[视频队列与执行的设计](../../../video/d3d12-video/queue/design.md)。

前端库按表调用的六项（实现在 PanVK 一侧的库里，前端库不点名直调；表项为空按不带 PanVK 的档处理）：

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `enc_encode_frame`（`d3d12_video_enc_exec_encode_frame`） | 执行器表 `ENCODE_FRAME` 一行（`d3d12_video_exec_table.c`）；`ex` 是本批的执行器，`payload` 是编码记录的载荷 | 成功 `S_OK`（记录交给延后段，工作线程在影子上下文上编一帧）；执行器、组、设备或载荷为空 `E_INVALIDARG`，组查询失败、没有影子上下文或交延后段失败 `E_FAIL`，各写一行原因。表项为空时执行器表按未实现处理（`E_NOTIMPL`，写种类名）；执行器或设备为空时执行器表写一行原因、回 `E_INVALIDARG` | 载荷由执行器表复制进延后段，本项不持有 |
| `enc_resolve_metadata`（`d3d12_video_enc_exec_resolve_metadata`） | 执行器表 `RESOLVE_ENCODER_METADATA` 一行；载荷是 `struct d3d12_video_enc_resolve_cmd` | 同上一行（交一段延后段，工作线程判定谓词后拷元数据） | 同上 |
| `iep2_proc_destroy`（`d3d12_vp_iep2_proc_destroy`） | 拆视频处理器时（`d3d12_video_vp.c` 的 `d3d12_video_vp_destroy`）；不带 `dev` | 无返回值；等在途作业后拆掉全部 IEP2 流会话并置空槽位 | 会话归视频处理器，本项释放 |
| `iep2_session_get`（`d3d12_vp_iep2_session_get`） | 录制视频处理（`d3d12_video_vp_record.c`），`dev`、`proc`、流号与宽高 | 会话指针；建不成时写一行原因、回空 | 会话归视频处理器 |
| `iep2_session_get_resources`（`d3d12_vp_iep2_session_get_resources`） | 同上；不带 `dev`；不要的输出传空 | 无返回值；交出两张 NV12 输出纹理与 MD、MV、ROI 三块缓冲 | 资源归会话 |
| `iep2_seg_begin`（`d3d12_video_vp_iep2_seg_begin`） | 同上；收 `D3D12DDI_HCOMMANDLIST` 与 `D3D12DDIARG_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS_0043` | 成功 `S_OK` 并经 `out_cmdbuf` 交出退回路径的命令缓冲；参数或参考帧下标不合法 `E_INVALIDARG`；开段失败返回失败码并经 `d3d12_cmd_list_backend_failed` 上报 | 命令缓冲归命令列表 |

录制只在 `iep2_session_get`、`iep2_session_get_resources` 与 `iep2_seg_begin` 三项都在时才走 IEP2，缺一项按无 PanVK 档退回 bob。单测的假子表（`tests/d3d12_fake_backend_video.c`）直接装这六个真函数。

## 前端库按表调用的设备表项

前端库（`libd3d12umd_fe`）不点名调用 PanVK 侧两份静态库（`d3d12_panvk_dev`、`d3d12_panvk_dev_shader`）的函数，一律经 `dev->backend` 或它的 `video` 子表。设备后端表为此有五项：序列化两项在 shader 子表末尾（`d3d12_shader_backend.h`），另三项在主表末尾（`d3d12_device_backend.h`）；调用点先判 `dev->backend != NULL && dev->backend->X != NULL`，序列化两项写成 `dev->backend->shader->shader_serialize != NULL`（子表指针在每份表里都非空，不另判），表项为空时走原来"不带 PanVK 的档"那一支。

| 表项 | 签名 | 真后端装什么 | 假后端装什么 | 前端调用点 |
|---|---|---|---|---|
| `shader_serialize` | `HRESULT (*)(struct d3d12_device *dev, void *shader, struct blob *out)` | `d3d12_shader_panvk.c` 的薄包装 `d3d12_panvk_shader_serialize`：先过 `D3D12_PANVK_HAS_DEVICE`，再调 `panvk_d3d12_shader_serialize`，返回码经 `d3d12_panvk_hr` 折算 | 静态转发函数，转给 `d3d12_device_backend_panvk.shader->shader_serialize` | `d3d12_shader_cache.c` 的存入、`d3d12_pipeline_library.c` 的条目序列化 |
| `shader_deserialize` | `HRESULT (*)(struct d3d12_device *dev, const void *data, size_t size, void **out_shader)` | 薄包装 `d3d12_panvk_shader_deserialize`（同上） | 静态转发函数，转给 `d3d12_device_backend_panvk.shader->shader_deserialize` | `d3d12_shader_cache.c` 的两条查找、`d3d12_pipeline.c` 与 `d3d12_pipeline_gfx.c` 的管线库命中 |
| `kmod_device_get` | `struct pan_kmod_dev *(*)(struct d3d12_device *dev)` | `d3d12_present_panvk.c` 的 `d3d12_panvk_kmod_device` | 只回 `dev->kmod_device`（假物理设备是占位字节，不能按 PanVK 的结构读） | `d3d12_dxgi.c` 的呈现时长查询、`d3d12_video_aux.c` 的解码结果读取 |
| `binding_layouts_get` | `bool (*)(struct d3d12_device *dev, struct panvk_d3d12_binding_layouts *out)` | `d3d12_shader_panvk.c` 的 `d3d12_panvk_layouts_get` | 同一个函数 | `d3d12_rt_state_object.c` 建光追管线 |
| `vertex_input_translate` | 与 `d3d12_vertex_input_translate` 的 8 个参数和返回值逐字相同（纯函数，不带 `dev`） | `d3d12_vertex_input_translate` | 同一个函数 | `d3d12_pipeline_gfx.c` 建图形管线状态（表项为空时写一行原因、返回 `E_FAIL`） |

- 序列化两项的原因行由前端按自己的对象写，返回码按 `HRESULT 0x%08lx` 打印；薄包装在逻辑设备为空时多写一行 `cannot use the internal PanVK device`。
- `d3d12_panvk_kmod_device` 与 `d3d12_panvk_layouts_get` 仍被 PanVK 一侧库内的文件直调（视频队列、视频资源、编码执行、IEP2、绑定与着色器桥），那是库内调用。
- 同类的先例是两侧各定义一份、在桥里核对：`PANVK_D3D12_STATIC_SAMPLER_BINDINGS`、`PANVK_D3D12_MAX_SHADER_VISIBLE_*`（`d3d12_shader_panvk.c` 的 `static_assert`）与上面管线一节的段表结构。

## 稀疏一节的接口

供 D3D12 的保留资源与块映射使用。保留资源在 PanVK 一侧是带 `SPARSE_BINDING` 与 `SPARSE_RESIDENCY` 两位的缓冲，或带同两位的二维最优 tiling 图像；块映射是它们的稀疏绑定，绑定的内存是 D3D12 堆的 PanVK 内存对象与 64 KiB 偏移。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_sparse_buffer_create` | 逻辑设备已建好；`size` 非 0；两个输出非空；`usage` 是 `VkBufferUsageFlags` 的位 | 成功 `VK_SUCCESS`，交出缓冲与段起点（64 KiB 对齐）；对象大小取 `size` 按 64 KiB 向上取整；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；建缓冲失败返回它的 `VkResult` | 成功后缓冲归调用方 |
| `panvk_d3d12_internal_sparse_buffer_destroy` | 最后一次绑定的完成点已到 | 无 | 按预留起点整段释放预留，段里的映射随之放掉；调用方不先解除绑定 |
| `panvk_d3d12_internal_sparse_image_create` | 逻辑设备已建好；二维、单采样、最优 tiling、`pNext` 为空、单 aspect 格式；`mipLevels` 与 `extent` 非 0 | 成功 `VK_SUCCESS`，交出图像与段起点；取值不合条件 `VK_ERROR_INITIALIZATION_FAILED`；格式不支持 `VK_ERROR_FORMAT_NOT_SUPPORTED`；其余返回建图像的 `VkResult` | 成功后图像归调用方；两个稀疏位由本入口加上 |
| `panvk_d3d12_internal_sparse_image_destroy` | 同稀疏缓冲；早于绑定它的内存对象 | 无 | 同稀疏缓冲 |
| `panvk_d3d12_internal_sparse_image_layout` | 图像由上一项建出、带驻留位 | 成功 `VK_SUCCESS`，填块形状、是否标准、mip 尾的起点级、大小、偏移、层距、`SINGLE_MIPTAIL` 位与每切片打包块数；图像不带驻留位或 PanVK 不回答任何一项时 `VK_ERROR_INITIALIZATION_FAILED` | 不建对象 |
| `panvk_d3d12_internal_sparse_format_props` | 逻辑设备已建好；查询按二维、最优 tiling、带驻留位的图像做 | 查询完成时 `VK_SUCCESS`，`supported` 回答支持与否，支持时填块形状；采样数不为 1、格式没有 Vulkan 对应项或用途不被接受时 `supported` 为假，不算失败 | 不建对象 |
| `panvk_d3d12_internal_sparse_features` | 物理设备已建好；只读，不加锁 | 取到时为真，交出物理设备报告的六项原值（`sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D`、`residencyStandard2DBlockShape`、`sparseResidency4Samples`、`filterMinmaxSingleComponentFormats`）；参数或物理设备为空时为假并写一行原因 | 不改所有权 |
| `panvk_d3d12_internal_sparse_bind` | 一次一个对象（缓冲与图像恰好一个）的一批操作：缓冲只用不透明区间，图像的 mip 尾用不透明区间、其余用图像区域；同步点规则见下 | 成功 `VK_SUCCESS`，交出完成点（没有操作时等于给定的点）；参数不合、取不到队列的监视栅栏或页表更新失败时 `VK_ERROR_UNKNOWN`、`VK_ERROR_DEVICE_LOST` 或 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，PanVK 一侧写原因；同一次调用里已完成的块不回滚；失败而交出的完成点不为 0 时，至少一块页表更新已排出（全部排出而 GPU 等待发不出去，或中途一块回错而前面的块已排出、已对其完成点发过 GPU 等待），完成点是已排出部分的完成点，队列的下一个信号点照样推进到它；为 0 时一块都没排出，队列的点不动 | 两个数组只在调用期间读取 |
| `panvk_d3d12_internal_sparse_bind_repeat` | 同上；把一个对象的整段重复映射到一块内存的同一区间，区间是 64 KiB 的整数倍且整除段长；内存对象不能为空 | 同上 | 同上 |
| `panvk_d3d12_internal_queue_completion` | 队列由队列一节建出 | 队列完成时间线的句柄；队列为空时 `VK_NULL_HANDLE` | 不改所有权 |
| `panvk_d3d12_internal_queue_note_sparse_done` | 稀疏绑定排出之后由稀疏一节调用（成功时，或失败而完成点不为 0 时） | 无 | 把队列的下一个提交信号点推进到完成点（只增不减）；队列为空时不动作 |

- 同步点：给了队列就给同步点，点为 0 也给。绑定排在这条队列完成时间线到达给定点之后（点为 0 表示立即执行），排出之后把队列的下一个信号点推进到完成点，下一次提交的信号值从完成点加一。队列为空而点为 0 时用设备稀疏上下文，只在有它的设备上可用；D3D12 传输上的 kmod 设备没有设备稀疏上下文（页表更新由调用方排序），这种调用被拒绝。队列为空而点不为 0 时写原因并拒绝。
- D3D12 前端不再以空队列调绑定入口：后端表的稀疏一节（`d3d12_tile_panvk.c`）收到空队列时写原因并返回 `E_INVALIDARG`。
- 给了队列的绑定只排队、不在 CPU 上等完成点：页表更新以 `Flags.DoNotWait` 为 0 交出（系统在 GPU 上等同步点），排出之后在队列的内核上下文上 GPU 等完成时间线到达完成点，此后交到这个上下文的提交与运行时的 `Signal`、`Wait` 都排在页表更新之后（PanVK 稀疏一节的 `PANVK_SPARSE_BIND_QUEUED`，见[稀疏绑定与驻留的设计](../../../vulkan/device-memory/sparse/design.md)的"两种排序方式"）。队列上排着应用的 GPU 等待时，入口因此不阻塞；系统节流（排队的更新超过 128 项时阻塞调用线程）除外。队列为空（设备稀疏上下文）时返回前 CPU 已看到完成点。
- 块的大小按 D3D12 的 64 KiB（`PANVK_D3D12_SPARSE_TILE_BYTES`）；操作个数不设上限，传输按 128 项分块。
- 调用方把缓冲、图像、内存对象与队列当作不透明指针，不读写它们的字段。
- 销毁逻辑设备之前先拆全部稀疏对象。

## 内存一节的取值

| 参数 | 取值 |
|---|---|
| `vk_memory_properties` | `DEVICE_LOCAL` 0x1；能 CPU 映射的堆另加 `HOST_VISIBLE` 0x2 与 `HOST_COHERENT` 0x4。数值同 `VkMemoryPropertyFlagBits` |
| `va_alignment` | 65536（64 KiB）或 4194304（4 MiB） |
| `size` | 按 64 KiB 向上取整后的大小（见内存堆的规则），非 0 |
| `offset`（建缓冲） | 缓冲在内存对象里的偏移，按 64 KiB 对齐；`offset` 加 `size` 不超过内存对象的大小 |
| 缓冲用途位 | 建缓冲时一次给全：存储、统一、索引、顶点、间接、两向传输与设备地址 |
| `out_allocation_owned` | 导入入口的输出：`true` 时运行时分配已经归 kmod（含 BO 导入成功之后的失败），`false` 时仍在调用方手里。可以为 NULL |
| 内存类型 | 取第一个属性位包含所要求的全部位的 `VkMemoryType`；x86/amd64 实体上带 `HOST_CACHED` 的类型也满足可映射的一组 |

## 着色器一节的接口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_binding_layouts_create` | 逻辑设备已建好；`device`、`out_layouts` 非空 | 成功 `VK_SUCCESS`，经 `out_layouts` 交出四套布局的句柄；参数为空或 PanVK 不支持其中一套 `VK_ERROR_INITIALIZATION_FAILED`（日志写出套号、类型与个数）；建布局失败返回它的 `VkResult`。失败时不留下句柄 | 成功后四套布局归调用方，用 `panvk_d3d12_internal_binding_layouts_destroy` 销毁 |
| `panvk_d3d12_internal_binding_layouts_destroy` | 四套布局不再被任何管线状态或描述符集引用；指针可以为 NULL | 无 | 拆掉四套布局，把结构里的句柄清成 `VK_NULL_HANDLE` |
| `panvk_d3d12_internal_shader_compile` | 逻辑设备已建好；`device`、`spirv`、`entry_point`、`binding_layouts`、`out_shader`、`out_info` 非空，`binding_layouts` 里四个句柄都已建出；`stage` 为 `VK_SHADER_STAGE_COMPUTE_BIT`；`spirv_size` 不小于 20、是 4 的倍数、首字为 `0x07230203`；`capture_ir`（在 `push_constant_size` 之后）为真时带 `VK_SHADER_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_MESA` 多留一份反汇编，取值由调用方给（桥按前端的反汇编快照传），本入口不读前端的状态 | 成功 `VK_SUCCESS`，经 `out_shader` 交出着色器对象、经 `out_info` 交出五个量；参数不合法或阶段不是计算 `VK_ERROR_INITIALIZATION_FAILED`；SPIR-V 译成 NIR 失败 `VK_ERROR_UNKNOWN`；编译失败返回编译器的 `VkResult` | 成功后着色器对象归调用方，用 `panvk_d3d12_internal_shader_destroy` 销毁。SPIR-V 码流与四套布局只读，返回之后调用方即可释放码流。失败时不交出对象 |
| `panvk_d3d12_internal_shader_destroy` | 着色器不再被任何提交引用；指针可以为 NULL | 无 | 拆掉着色器对象，连同它的代码块与描述符内存 |
| `panvk_d3d12_internal_shader_summary` | `shader` 是编译、图形编译或反序列化入口交出、尚未销毁的着色器对象（任何阶段）；任意线程，只读、不加锁 | 无返回值；`out` 为 NULL 时什么也不做，`shader` 为 NULL 时把 `out` 整份清零，否则先清零再按下面"着色器摘要"一节填；阶段不对不报错，调用方按 `stage` 判 | 不改所有权；`out` 是调用方的副本 |

- 本节只有计算阶段。图形阶段、阶段链接与几何着色器的多段拆分归图形着色器（`D12-GSH`）。
- 第 0、1 套布局的个数取本头的 `PANVK_D3D12_MAX_SHADER_VISIBLE_VIEWS`（1000000）与 `PANVK_D3D12_MAX_SHADER_VISIBLE_SAMPLERS`（4080）。它们与前端 `d3d12_bind_layout.h` 的 `D3D12_BIND_MAX_SHADER_VISIBLE_*` 同值，相等由桥 `d3d12_shader_panvk.c` 的 `static_assert` 核对；PanVK 一侧不包含前端的头。
- 编译在内部逻辑设备上进行，传的是 SPIR-V：D3D12 前端先把 DXIL 译成 SPIR-V（[DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)）。编译步骤、越界行为与入口名的来历见[编译接入的设计](../../shaders/compile-hook/design.md)。
- `binding_layouts` 是四套描述符集布局：第 0 套是 CBV/SRV/UAV 堆，第 1 套是采样器堆，第 2 套是与堆同下标的辅助数组，第 3 套是当前根签名的静态采样器集合（2032 个绑定，绑定 i 是 1 个采样器）。四套的取值、第 3 套绑定 i 的描述符位置、辅助数组的字节位置与范围映射见[资源访问降低的设计](../../shaders/resource-lowering/design.md)。
- 入口名是 SPIR-V 模块里的那个，翻译库产出的一律是 `main`；DXIL 的入口名由翻译入口另报，用在日志与管线状态里。
- 越界行为固定，调用方不选择：存储缓冲与统一缓冲按 `robustBufferAccess`、图像按 `robustImageAccess`。
- 推常量按一条范围交：阶段即本次阶段、偏移 0、长度是调用方给的字节数；0 表示没有推常量。
- 销毁要先于拆内部逻辑设备：代码块在逻辑设备的执行内存池里；布局同样要在拆逻辑设备之前销毁。
- 降级回调的登记：`panvk_d3d12_shader_nir_lowering_register` 为一台内部逻辑设备登记回调（类型 `panvk_d3d12_nir_lower_fn`，前端的实现是 `d3d12_nir_lower_tiled`）。登记之后这台设备的计算与图形两个编译入口在能力核对时另放行 `SparseResidency`（41）与 `MinLod`（42），并在 `vk_spirv_to_nir` 之后、`preprocess_nir` 之前调用回调；没有登记的设备照旧拒绝这两项。返回 `VK_SUCCESS`；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；分配登记项失败 `VK_ERROR_OUT_OF_HOST_MEMORY`。登记表按设备指针记、由一把进程内的锁保护；拆逻辑设备之前调 `panvk_d3d12_shader_nir_lowering_unregister` 撤销。Vulkan 应用经 Vulkan 入口编译，不经过这里。做法见[层级 2 语义的设计](../../tiled/tier2/design.md)的"着色器降级"。

## 着色器一节的信息结构

`struct panvk_d3d12_shader_info`，大小 20 字节，五个 `uint32_t`：

| 字段 | 偏移 | 含义 | 取值来源 |
|---|---|---|---|
| `binary_size` | 0 | Mali 二进制的字节数 | 变体的 `bin_size`。空程序为 0 |
| `workgroup_x` | 4 | 工作组第一维 | 变体的 `cs.local_size.x` |
| `workgroup_y` | 8 | 工作组第二维 | 同上 `.y` |
| `workgroup_z` | 12 | 工作组第三维 | 同上 `.z` |
| `shared_size` | 16 | 共享内存（workgroup 变量）字节数 | 变体 `info` 的 `wls_size` |

- 二进制本身在着色器对象里，结构只给长度。空程序（一条指令也没有）的长度是 0：Mesa 的 Valhall 打包器让空程序保持零字节，PanVK 这时不上传代码块。
- 两个 api 单测核对结构的大小是 20 字节。

## 着色器摘要

`struct panvk_d3d12_shader_summary`，大小 636 字节（POD）。D3D12 前端从缓存读回的着色器取编译摘要、判两段能否配对时（`d3d12_shader_panvk.c` 的 `d3d12_panvk_shader_cache_info`、`d3d12_panvk_gfx_shader_cache_info` 与 `d3d12_panvk_gfx_shader_pair_interface`）一律经 `panvk_d3d12_internal_shader_summary` 取这份副本，前端不包含 `panvk_shader.h`，也不按某个架构的布局读着色器对象。

| 字段 | 取值来源 |
|---|---|
| `stage` | `shader->vk.stage`（`mesa_shader_stage` 原值） |
| `binary_size`、`shared_size`、`used_set_mask`、`writes_global` | 硬件变体 `variants[0]` 的 `bin_size`、`info.wls_size`、`desc_info.used_set_mask`、`info.writes_global`（计算阶段即唯一的变体） |
| `workgroup_x/y/z` | 仅计算阶段：变体的 `cs.local_size`；其余阶段为 0 |
| `vertex_writes_point_size`、`vertex_software_binary_size` | 仅顶点阶段：`info.vs.writes_point_size` 与软件变体 `variants[PANVK_VS_VARIANT_SW]` 的 `bin_size`（没有多编时为 0）；其余阶段为假与 0 |
| `fragment_writes_depth`、`_stencil`、`_coverage`、`fragment_sample_shading`、`fragment_early_fragment_tests` | 仅片元阶段：`info.fs` 的同名五位；其余阶段为假 |
| `varyings_input`、`varyings_output`、`varyings_noperspective` | `info.varyings` 的输入表、输出表（各 37 项 = `PAN_MAX_VARYINGS`，每项 `location` 与 `format` 两个 `uint32_t`，整表复制、不按个数截）与 noperspective 位 |

- 实现在带 `-DPAN_ARCH=10` 的库（`panvk_d3d12_shader.c`），按 v10 的布局读。读的偏移在 v10、v12、v13 上相同，由 `src/panfrost/vulkan/panvk_vX_d3d12_layout_check.c` 在每个架构的 PanVK 库里用 `static_assert` 核对；软件变体 `variants[1]` 的偏移例外（变体大小 v10 是 2584 字节，v12、v13 是 2568），只在 v10 上对。
- 两个 api 单测核对结构的大小与 `writes_global`、两张表的偏移（36、44、340）。

## 图形着色器一节的接口

编译状态子集、编译摘要的字段与一至五段链接的做法见[图形阶段编译的设计](../../gfx-shaders/stage-compile/design.md)。这里只列调用条件与返回值。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_gfx_shader_compile` | 逻辑设备已建好；`device`、`vertex_spirv`、`vertex_entry_point`、`binding_layouts`、`state`、`out_vertex_shader`、`out_hull_shader`、`out_domain_shader`、`out_geometry_shader`、`out_fragment_shader` 与 `out_info` 非空，`binding_layouts` 里四个句柄都已建出；给出的每份码流都满足着色器一节的长度与魔数规则；外壳与域两段同时给出或同时为空，几何段与片元段各自的两项同时给出或同时为空（入口名为空表示没有这一段，此时对应的码流指针为空且长度为 0）；`state` 的拓扑是点列表至三角形扇之一（外壳与域两段给出时是补丁列表）、渲染目标不超过 8 个、采样数是 1、2、4、8 或 16、`forced_sample_count` 是 0、1、4、8 或 16；`xfb` 是流输出表，可以为空（空表与项数为 0 的表都表示这条管线没有流输出），非空时在最后一个光栅化前的阶段建 `nir_xfb_info`（[流输出的参考](../../gs-tess-so/stream-output/reference.md)）；`capture_ir`（在 `spec_info` 之后）为真时给出的每一段都带 `VK_SHADER_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_MESA`，规则同计算入口 | 成功 `VK_SUCCESS`，经各段的输出交出给出的各段着色器对象（缺席的阶段对应的输出交出空指针），经 `out_info` 交出编译摘要；参数或状态不合法 `VK_ERROR_INITIALIZATION_FAILED`（流输出表与 NIR 不符、裁剪与剔除个数不符同样回它并写原因）；码流声明了设备不报告的能力 `VK_ERROR_FEATURE_NOT_PRESENT`；SPIR-V 译成 NIR 失败 `VK_ERROR_UNKNOWN`；编译或链接失败返回编译器的 `VkResult`。失败时写一行原因（同一种原因只写第一次），各段对象都不交出 | 成功后给出的各段对象归调用方，用 `panvk_d3d12_internal_gfx_shader_destroy` 一起销毁；码流、四套布局与流输出表只读，返回之后调用方即可释放码流 |
| `panvk_d3d12_internal_gfx_shader_destroy` | 各段着色器不再被任何提交引用；`device` 为空时什么也不做；除顶点段外各段可以为空 | 无 | 拆掉给出的各段着色器对象，连同它们占的 GPU 内存；按片元段、几何段、域段、外壳段、顶点段的次序收回 |

- 两个入口都在建逻辑设备之后、拆逻辑设备之前调用；各段着色器对象要先于逻辑设备收回。
- 编译所用的启用特性是逻辑设备的启用特性表，与绘制读的是同一份。
- `state->forced_sample_count` 大于 1 且 `render_target_formats` 里至少有一个非空颜色格式时，片元段的覆盖掩码加宽到全部采样（`pan_compile_inputs::widen_fs_coverage`），编出的程序按"着色器改写覆盖"处理。着色器自己写 `SV_Coverage` 时不加宽，并写一行说明。取值 0 与 1 时编出的程序不变。

## 管线一节的接口

着色器注释的段表与文本格式见[抓帧与回放的参考](../../integration/capture-replay/reference.md)。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_pipeline_describe` | 逻辑设备已建好；`device`、`pipeline`（`struct panvk_d3d12_comment_pipeline`）、`sink`（`struct panvk_d3d12_comment_sink`）非空；段数不小于 1，段表非空，sink 的三个回调非空；每段的 `shader` 是编译入口交出的 PanVK 着色器对象 | 成功 `VK_SUCCESS`，逐段经 sink 交回段名、散列、统计与反汇编（反汇编只在编译时 `capture_ir` 为真时有）；参数为空、某一段的着色器对象为空、取统计或内部表示失败 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因；数组分配失败 `VK_ERROR_OUT_OF_HOST_MEMORY` | 段表与 sink 只在本次调用期间读取；本入口不分配前端的内存，只临时分配统计与内部表示的数组，返回前释放 |

- 设备后端表的"管线"一节多一项 `pipeline_describe`（`HRESULT (*)(struct d3d12_device *, void *pipeline, struct d3d12_shader_comment_sink *sink)`，收前端的结构），实现在 `src/panfrost/d3d12/d3d12_device_panvk.c` 的 `d3d12_panvk_pipeline_describe`：先过设备检查，再把前端的段表逐字段换算到栈上的 `struct panvk_d3d12_comment_stage` 数组（长度 `D3D12_SHADER_COMMENT_STAGES`，定义在 `d3d12_shader_comment.h`），sink 的 `context` 与三个回调直接赋值（签名不一致时编译失败），再转给上面的入口；段表、sink 为空或段数为 0 时原样转给 PanVK，由它写参数拒绝行；段数超过 `D3D12_SHADER_COMMENT_STAGES` 时桥写一行原因、返回 `E_FAIL`。装表在同一文件的 `d3d12_device_backend_panvk`。
- 两侧各有一份同形结构：前端的 `struct d3d12_shader_comment_stage` / `_pipeline` / `_sink` 在 `src/panfrost/d3d12/d3d12_shader_comment.h`，PanVK 一侧的 `struct panvk_d3d12_comment_stage` / `_pipeline` / `_sink` 在本头，逐项同名同型，只用标准 C 类型。PanVK 一侧不包含前端的头。段名由前端的段表给出，PanVK 一侧没有取 `vkGetPipelineExecutablePropertiesKHR`。
- 统计取第 0 个可执行文件；反汇编取内部表示里名为 `Assembly` 的一项，没留时给 sink 传空指针。日志行见[抓帧与回放的参考](../../integration/capture-replay/reference.md)的"日志行"。

## GPU 参数结构的字段

| 字段 | 类型 | 含义 | 取值来源 |
|---|---|---|---|
| `gpu_id` | `uint32_t` | GPU 号，32 位原值，含 rev 位 | kmod 设备的 `props.gpu_id` |
| `variant` | `uint32_t` | 变体号 | `props.gpu_variant` |
| `core_mask` | `uint64_t` | 计算核心掩码 | 物理设备的 `compute_core_mask` |
| `l2_slices` | `uint32_t` | L2 切片数 | `props.mem_features` 的 L2 切片字段 |
| `address_bits` | `uint32_t` | GPU 地址位数 | `props.mmu_features` 的地址位数字段 |

- `gpu_id` 与型号表用的 16 位产品号不是同一个量，对照方法见[内部设备的设计](../device-mode/design.md)的"建成之后的一行 GPU 参数"。
- 结构的大小是 24 字节，`core_mask` 在偏移 8。两个单测按这两个取值核对，C 与 C++ 的取值相同。

## 返回码

| PanVK 一侧的返回 | D3D12 前端折算成 | 出现条件 |
|---|---|---|
| `VK_SUCCESS` | `S_OK` | 这一步建成 |
| `VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY` | `E_OUTOFMEMORY` | 主机或设备内存不足 |
| `VK_ERROR_INITIALIZATION_FAILED` | `E_FAIL` | 参数为空、参数取值不合规 |
| `VK_ERROR_UNKNOWN` | `E_FAIL` | SPIR-V 译成 NIR 失败 |
| `VK_TIMEOUT` | `DXGI_ERROR_WAIT_TIMEOUT` | 只来自队列一节的 `queue_submit` 与 `queue_destroy`：等到时限内没有完成 |
| `VK_ERROR_DEVICE_LOST` | `DXGI_ERROR_DEVICE_REMOVED` | 只来自队列一节的 `queue_submit` 与 `queue_destroy`：设备丢失 |
| 其余 `VkResult` | `E_FAIL` | 物理设备查不到型号、逻辑设备建不成、编译失败等 |

- 折算由 `d3d12_panvk_hr`（`src/panfrost/d3d12/d3d12_panvk_backend.h`，后端各项共用这一份，`VK_SUCCESS` 折成 `S_OK`）进行，判据见[设备创建与销毁的参考](../../loading/device/reference.md)的"接口"一节。队列表两项的 `VK_TIMEOUT` 与 `VK_ERROR_DEVICE_LOST` 另由 `d3d12_queue_panvk.c` 的 `d3d12_panvk_queue_hr` 折成两个 DXGI 码，前端据此把设备标成已移除。
- 失败原因由 PanVK 一侧写进日志（对象、字段与取值），调用方另写一行步名与返回码。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panvk_d3d12: internal instance create failed (VkResult <值>)` | 内部实例建失败 | 每次失败 |
| `panvk_d3d12: internal physical device ready: <名称>, <核数> cores, kmod device <来源>` | 内部物理设备建好；来源是 `preset` 或 `created by LUID` | 每次建成 |
| `panvk_d3d12: internal physical device init failed (VkResult <值>, kmod device <来源>)` | 物理设备初始化失败 | 每次失败 |
| `panvk_d3d12: internal logical device ready: no queue, device extensions:<清单> (no window system interface), enabled features: <…>` | 逻辑设备按 0 个队列建好；行里列出启用的设备扩展与特性 | 每次建成 |
| `panvk_d3d12: internal logical device (no queue, <n> device extensions) failed: VkResult <值>, enabled features: <…>` | 按 0 个队列建失败 | 每次失败 |
| `panvk_d3d12: zero vertex buffer create rejected: logical device is <NULL 或 valid>, out_buffer is <NULL 或 valid>, size <字节数>` | 建设备级全零顶点缓冲的参数为空 | 只写第一次 |
| `panvk_d3d12: zero vertex buffer create failed: logical device <地址>, size <字节数>: <原因> (VkResult <值>)` | 全零顶点缓冲的对象或底层私有 BO 分配失败 | 每类原因只写第一次 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x<16 位> SizeInBytes=0x<16 位>: <原因>` | 预留地址范围失败，原因写在行末（与地址堆没有可用的交集、裁后的一段不空闲） | 每种原因写第一次 |
| `panvk_d3d12: GPU address range StartAddress=0x<16 位> SizeInBytes=0x<16 位> clipped to 0x<16 位> + 0x<16 位>: the device's GPU address heap is 0x<16 位> + 0x<16 位>, the part outside the heap is not reserved` | 预留范围被地址堆裁剪，只预留裁后的一段 | 只写第一次 |
| `panvk_d3d12: cannot read the GPU address heap: device is <NULL 或 valid>, out_start is <NULL 或 valid>, out_size is <NULL 或 valid>, the heap size is 0x<16 位>` | 读不到地址堆区间 | 只写第一次 |
| `panvk_d3d12: GPU parameters: physical device is <NULL 或 valid>, out_info is <NULL 或 valid>, kmod device is <NULL 或 valid>` | 取不到 GPU 参数 | 只写第一次 |
| `panvk_d3d12: binding layouts create rejected: device is <NULL 或 valid>, out_layouts is <NULL 或 valid>; the call needs non-null objects` | 建绑定布局的参数不合法 | 只写第一次 |
| `panvk_d3d12: binding layout set <套号> rejected: descriptor type 0x<十六进制>, descriptor count <个数>; support reports supported <0 或 1>, max variable count <个数>` | PanVK 不接受这一套布局 | 每个套号只写第一次 |
| `panvk_d3d12: binding layout set <套号> create failed: descriptor type 0x<十六进制>, descriptor count <个数>, VkResult <值>` | 建布局失败 | 每个套号只写第一次 |
| `panvk_d3d12: shader compile rejected: device is <NULL 或 valid>, spirv is <NULL 或 valid>, entry_point is <NULL 或 valid>, binding_layouts is <…> (set layouts <valid 或 incomplete>), out_shader is <NULL 或 valid>, out_info is <NULL 或 valid>; the call needs non-null objects and four built set layouts` | 编译入口的参数不合法 | 只写第一次 |
| `panvk_d3d12: shader compile rejected: stage 0x<n>; only VK_SHADER_STAGE_COMPUTE_BIT (0x20) is supported` | 阶段不是计算 | 只写第一次 |
| `panvk_d3d12: shader compile rejected: spirv_size <n>, first word 0x<8 位>; the stream needs at least 20 bytes, a multiple of 4 and the SPIR-V magic 0x07230203` | 码流头不合法 | 只写第一次 |
| `panvk_d3d12: shader compile rejected: stage 0x<n>, spirv_size <n>, entry_point "<名字>": translating SPIR-V to NIR failed` | SPIR-V 译不成 NIR | 只写第一次 |
| `panvk_d3d12: shader compile failed: stage 0x<n>, entry_point "<名字>", compiler returned <n>` | 编译器返回失败，行末是 `VkResult` 的数值 | 只写第一次 |
| `panvk_d3d12: queue create rejected: logical device is <NULL 或 valid>, kmod device is <NULL 或 valid>, out_queue is <NULL 或 valid>` | 建队列的参数为空 | 只写第一次 |
| `panvk_d3d12: queue create: step 1 of 2 (create GPU queue) failed (VkResult <值>), no object was built` | 建 PanVK GPU 队列失败 | 每次失败 |
| `panvk_d3d12: queue create: step 2 of 2 (create completion timeline) failed (VkResult <值>), tearing down 1 built step in reverse order: GPU queue` | 建完成时间线失败，已拆掉 GPU 队列 | 每次失败 |
| `panvk_d3d12: queue wait rejected: queue is <NULL 或 valid>, completion timeline is <NULL 或 valid>, point <值>` | 等待的参数为空 | 只写第一次 |
| `panvk_d3d12: queue submit rejected: queue is <NULL 或 valid>, completion timeline is <NULL 或 valid>, out_point is <NULL 或 valid>, <n> command buffer(s), command buffer array is <NULL 或 valid>` | 提交的参数为空 | 只写第一次 |
| `panvk_d3d12: queue <地址>: submit of <n> command buffer(s) failed (VkResult <值>), point stays at <值>` | 提交失败 | 每次失败 |
| `panvk_d3d12: queue <地址>: submit of <n> command buffer(s) failed: no host memory for the command buffer array` | 命令缓冲超过 8 条且堆分配失败 | 每次失败 |
| `panvk_d3d12: queue <地址>: CPU wait for point <值> timed out after 10 s, destroying the queue anyway` | 拆队列时等最后一个提交点超时 | 每次超时 |
| `panvk_d3d12: queue <地址>: CPU wait for point <值> failed (VkResult <值>), destroying the queue anyway` | 拆队列时等最后一个提交点失败 | 每次失败 |
| `panvk_d3d12: command pool create rejected: logical device is <NULL 或 valid>, out_pool is <NULL 或 valid>` | 建命令池的参数为空 | 只写第一次 |
| `panvk_d3d12: command pool create failed (VkResult <值>), no object was built` | 建 `VkCommandPool` 失败 | 每次失败 |
| `panvk_d3d12: command pool create: no host memory for the pool object, destroying the VkCommandPool` | 池对象的内存分配失败，已销毁建好的 `VkCommandPool` | 每次失败 |
| `panvk_d3d12: command pool reset rejected: logical device is <NULL 或 valid>, command pool is <NULL 或 valid>` | 复位命令池的参数为空 | 只写第一次 |
| `panvk_d3d12: command pool <地址>: reset failed (VkResult <值>)` | 复位命令池失败 | 只写第一次 |
| `panvk_d3d12: command buffer acquire rejected: logical device is <NULL 或 valid>, command pool is <NULL 或 valid>, out_cmdbuf is <NULL 或 valid>` | 取用命令缓冲的参数为空 | 只写第一次 |
| `panvk_d3d12: command buffer acquire: reusing handle <地址> failed (VkResult <值>)` | 复用句柄的复位失败 | 每次失败 |
| `panvk_d3d12: command pool <地址>: allocating a command buffer failed (VkResult <值>)` | 分配命令缓冲失败 | 每次失败 |
| `panvk_d3d12: command buffer <地址>: begin failed (VkResult <值>)` | 开始录制失败；新取的命令缓冲交回池里 | 每次失败 |
| `panvk_d3d12: command buffer end rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>` | 结束录制的参数为空 | 只写第一次 |
| `panvk_d3d12: command buffer <地址>: end failed (VkResult <值>)` | 结束录制失败 | 只写第一次 |
| `panvk_d3d12: command barrier rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, src stages 0x<16 位>, dst stages 0x<16 位>` | 屏障的参数为空 | 只写第一次 |
| `panvk_d3d12: command buffer copy rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, dst buffer is <NULL 或 valid>, src buffer is <NULL 或 valid>, dst offset 0x<16 位>, src offset 0x<16 位>, size 0x<16 位>; the call needs non-null objects and a non-zero size` | 拷贝的参数为空或长度为 0 | 只写第一次 |
| `panvk_d3d12: command buffer update rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, buffer is <NULL 或 valid>, data is <NULL 或 valid>, offset 0x<16 位>, size 0x<16 位>; the call needs non-null objects, a non-zero size of at most 65536 and 4-byte alignment` | 更新的参数为空、大小越过 65536 或未按 4 字节对齐 | 只写第一次 |
| `panvk_d3d12: command buffer fill rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, buffer is <NULL 或 valid>, offset 0x<16 位>, size 0x<16 位>, value 0x<8 位>; the call needs non-null objects, a non-zero 4-byte aligned size and a 4-byte aligned offset` | 填充的参数为空、大小为 0 或未按 4 字节对齐 | 只写第一次 |
| `panvk_d3d12: begin rendering rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, rendering info is <NULL 或 valid>` | 开通道的参数为空 | 只写第一次 |
| `panvk_d3d12: begin rendering rejected: render area <宽>x<高>, layers <n>, color attachments <n>, color attachment array is <NULL 或 valid>; the render area has to be non-empty, the layer count at least 1, at most 8 color attachments and a non-empty color attachment array when the count is non-zero` | 渲染区域为空、层数为 0、颜色附件超过 8 个，或个数非 0 而颜色附件数组为空 | 只写第一次 |
| `panvk_d3d12: begin rendering rejected: flags 0x<十六进制>, view mask 0x<十六进制>; the multiview mask and the render-pass contents flags are not used` | 开通道带了 renderPass 一类的字段 | 只写第一次 |
| `panvk_d3d12: end rendering rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>` | 结束通道的参数为空 | 只写第一次 |
| `panvk_d3d12: clear attachments rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, <n> attachment(s), attachment array is <NULL 或 valid>, <n> rect(s), rect array is <NULL 或 valid>; the call needs non-null objects and non-zero counts` | 清除附件的参数为空或个数为 0 | 只写第一次 |
| `panvk_d3d12: resolve image rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, resolve info is <NULL 或 valid>` | 解析的三个必填指针有空 | 只写第一次 |
| `panvk_d3d12: resolve image rejected: source image is 0x<16 位>, destination image is 0x<16 位>` | 两个图像有一个为空 | 只写第一次 |
| `panvk_d3d12: resolve image rejected: source image layout is <号>, destination image layout is <号>, both layouts have to be <号> (VK_IMAGE_LAYOUT_GENERAL)` | 两端布局不是 `VK_IMAGE_LAYOUT_GENERAL` | 只写第一次 |
| `panvk_d3d12: resolve image rejected: <n> region(s), region array is <NULL 或 valid>; the call needs at least one region` | 区域个数为 0 或区域数组为空 | 与下一行合用一个原因，只写第一次 |
| `panvk_d3d12: resolve image rejected: region <下标> has source aspect mask 0x<十六进制> with layer count <n> and destination aspect mask 0x<十六进制> with layer count <n>; both ends need the same single aspect bit and a non-zero layer count` | 某个区域两端的 aspect 不同、不止一位，或层数为 0 | 与上一行合用一个原因，只写第一次 |
| `panvk_d3d12: resolve image rejected: source image has <n> sample(s) and destination image has <n> sample(s); the source has to be multisampled and the destination single-sampled` | 源是单采样或目的是多采样 | 与下一行合用一个原因，只写第一次 |
| `panvk_d3d12: resolve image rejected: resolve mode 0x<十六进制>, stencil resolve mode 0x<十六进制>, flags 0x<十六进制>, source format <号>; the mode has to be SAMPLE_ZERO, AVERAGE, MIN or MAX, the stencil mode NONE, SAMPLE_ZERO, MIN or MAX, the flags at most SKIP_TRANSFER_FUNCTION, and an integer source cannot be averaged` | 方式、模板方式或转换位不在允许的取值内，或整数格式取平均 | 与上一行合用一个原因，只写第一次 |
| `panvk_d3d12: image query rejected: device is <NULL 或 valid>, create_info is <NULL 或 valid>, out_info is <NULL 或 valid>, layout mask 0x<十六进制>: the call needs a valid device, a create info, an output pointer and one of the seven standard layout masks` | 查询入口的参数不合法；与建立入口的同类原因共用一个计数 | 只写第一次 |
| `panvk_d3d12: image create rejected: device is <NULL 或 valid>, create_info is <NULL 或 valid>, out_image is <NULL 或 valid>, out_address is <NULL 或 valid>, memory is 0x<十六进制>, layout mask 0x<十六进制>: the call needs a valid device, a create info, both output pointers, a memory object and one of the seven standard layout masks` | 建立入口的参数不合法；与查询入口的同类原因共用一个计数 | 只写第一次 |
| `panvk_d3d12: image query rejected: layout mask 0x<掩码>, format <号>, extent <宽>x<高>x<深>, mips <n>, layers <n>, samples 0x<十六进制>: <原因>` | 可显示线性掩码的显式修饰符不合要求：缺显式修饰符、修饰符不是线性、平面数不是 1、平面数组为空、行距为 0 | 可显示路线的四行共用一个计数，只写第一次 |
| `panvk_d3d12: image create rejected: layout mask 0x<掩码>, format <号>, extent <宽>x<高>x<深>, mips <n>, layers <n>, samples 0x<十六进制>: <原因>` | 同上，建立入口 | 同上 |
| `panvk_d3d12: image query rejected: layout mask 0x<掩码>, format <号>, extent <宽>x<高>x<深>, mips <n>, layers <n>, samples 0x<十六进制>, usage 0x<十六进制>, flags 0x<十六进制>: <原因>` | 可显示路线的形状不是二维单 mip 单层单采样或不是颜色格式，格式不在显示控制器能按 AFBC 扫描的名单里，或 PanVK 的 AFBC 资格不成立 | 同上 |
| `panvk_d3d12: image create rejected: layout mask 0x<掩码>, format <号>, extent <宽>x<高>x<深>, mips <n>, layers <n>, samples 0x<十六进制>, usage 0x<十六进制>, flags 0x<十六进制>: <原因>` | 同上，建立入口 | 同上 |
| `panvk_d3d12: image not buildable: layout mask 0x<掩码> (<linear 或 optimal> tiling), format <号>, type <号>, usage 0x<十六进制>, flags 0x<十六进制>: panvk_GetPhysicalDeviceImageFormatProperties2 returned VkResult <值>` | PanVK 的格式查询判这一描述不可建；两条线性路线（仅线性掩码 `0x1` 与可显示线性掩码 `0x10`）按线性 tiling 查，其余掩码按最优 tiling 查 | 仅线性掩码与其余掩码分开计数，各写第一次；可显示线性掩码的失败计入其余掩码 |
| `panvk_d3d12: image not buildable: layout mask 0x<掩码> (<linear 或 optimal> tiling), extent <宽>x<高>x<深>, mips <n>, layers <n>, samples 0x<十六进制>: the image exceeds PanVK's answer extent <宽>x<高>x<深>, mips <n>, layers <n>, samples 0x<十六进制>` | 取值超过 PanVK 查询回答的上限或采样数不在掩码里（线性 tiling 只回答 1 采样） | 仅线性掩码与其余掩码分开计数，各写第一次 |
| `panvk_d3d12: image init failed: format <号>, extent <宽>x<高>x<深>, mips <n>: panvk_image_init returned VkResult <值>` | PanVK 的布局建立失败 | 只写第一次 |
| `panvk_d3d12: image create rejected: format <号>, extent <宽>x<高>x<深>, mips <n>: panvk_CreateImage failed (VkResult <值>)` | 建图像失败（含超过 UINT32_MAX 字节的 `VK_ERROR_OUT_OF_DEVICE_MEMORY`） | 只写第一次 |
| `panvk_d3d12: image create rejected: memory is 0x<十六进制>, offset <十进制>, image size <十进制>, the memory object is <十进制> bytes: the offset plus the image size exceeds the memory object` | 偏移加图像大小超过内存对象 | 只写第一次 |
| `panvk_d3d12: image create rejected: memory is 0x<十六进制>, offset <十进制>, image size <十进制>: panvk_BindImageMemory2 failed (VkResult <值>), destroying the image` | 绑定失败，图像已销毁 | 只写第一次 |
| `panvk_d3d12: image subresource rejected: device is <NULL 或 valid>, image is 0x<十六进制>, out_info is <NULL 或 valid>` | 子资源入口的参数为空 | 只写第一次 |
| `panvk_d3d12: image subresource rejected: plane <n>, mip <n>, layer <n>: the image has <n> planes, <n> mips and <n> layers` | 子资源下标越界 | 只写第一次 |
| `panvk_d3d12: format features rejected: device is <NULL 或 valid>, out is <NULL 或 valid>: the call needs a valid device and an output pointer` | 格式能力入口的参数为空 | 只写第一次 |
| `panvk_d3d12: image view create rejected: device is <NULL 或 valid>, params is <NULL 或 valid>, out_view is <NULL 或 valid>, out_descs is <NULL 或 valid>, image is 0x<十六进制>: the call needs a valid device, params, both output pointers and an image` | 建视图入口的参数为空 | 只写第一次 |
| `panvk_d3d12: image view create rejected: view type <号> on image type <号>, flags 0x<十六进制>: the view type has to match the image type (a 2D view of a 3D image needs the 2D array compatible flag, a cube view needs the cube compatible flag)` | 视图维度与图像类型不相容 | 只写第一次 |
| `panvk_d3d12: image view create rejected: aspects 0x<十六进制>, format <号>, image aspects 0x<十六进制>: the aspects have to be non-zero, inside the image's aspects and covered by the view format's aspects` | aspect 为 0、越出图像的 aspect 或视图格式不覆盖所看 aspect | 只写第一次 |
| `panvk_d3d12: image view create rejected: view usage 0x<十六进制>, image usage 0x<十六进制> on aspects 0x<十六进制>: the view usage has to be inside the image's usage` | 视图用途不在图像在所看 aspect 上的用途里 | 只写第一次 |
| `panvk_d3d12: image view create rejected: view type <号>, mips <n>+<n>, layers <n>+<n>: the image has <n> mips and <n> layers at this mip, both counts have to be non-zero and a 2D view of a 3D image has 1 mip` | mip 或层的范围越界、个数为 0，或二维视图看三维图像时不止一级 mip（三维图像的二维视图按这一级的 z 片数核层） | 只写第一次 |
| `panvk_d3d12: image view create rejected: view type <号>, z slices <n>+<n> at mip <n>: a z slice range needs a 3D view and has to fit in the mip's depth <n>` | z 片范围带在非三维视图上，或越过这一级 mip 的深度 | 只写第一次 |
| `panvk_d3d12: image view create rejected: min LOD <值> on mips <n>+<n>: the min LOD has to be a number from 0 to the view's last mip level <n>` | 最小 LOD 是 NaN、负数或高过视图最后一级 | 只写第一次 |
| `panvk_d3d12: image view create rejected: format <号>, type <号>, aspects 0x<十六进制>: CreateImageView failed (VkResult <值>), no object was built` | 经分发表建视图失败 | 只写第一次 |
| `panvk_d3d12: blit rejected: logical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, blit info is <NULL 或 valid>` | blit 的三个必填指针有空 | 只写第一次 |
| `panvk_d3d12: blit rejected: source image is 0x<16 位>, destination image is 0x<16 位>` | 两个图像有一个为空 | 只写第一次 |
| `panvk_d3d12: blit rejected: source image layout is <号>, destination image layout is <号>, both layouts have to be <号> (VK_IMAGE_LAYOUT_GENERAL)` | 两端布局不是 `VK_IMAGE_LAYOUT_GENERAL` | 只写第一次 |
| `panvk_d3d12: blit rejected: <n> region(s), region array is <NULL 或 valid>; the call needs at least one region` | 区域个数为 0 或区域数组为空 | 只写第一次 |
| `panvk_d3d12: blit rejected: region <下标> has source aspect mask 0x<十六进制> with layer count <n> and destination aspect mask 0x<十六进制> with layer count <n>; every subresource needs exactly one aspect bit and a non-zero layer count` | 某个区域两端的子资源 aspect 不是一位或层数为 0 | 只写第一次 |
| `panvk_d3d12: blit rejected: region <下标> has <source 或 destination> rect (<x>, <y>, <z>) to (<x>, <y>, <z>); the rect needs the second corner beyond the first in x and y and z from 0 to 1` | 某个区域的矩形为空、倒置或 z 不是 0 与 1 | 两端共用一个计数，只写第一次 |
| `panvk_d3d12: blit rejected: filter <号>; the filter has to be VK_FILTER_NEAREST (0) or VK_FILTER_LINEAR (1)` | 过滤方式不是点采样或线性 | 只写第一次 |

- 可显示路线的四行日志的 `<原因>` 是下列英文串之一。显式修饰符一类是 `the create info carries no explicit DRM format modifier`、`the explicit DRM format modifier is not linear`、`the explicit DRM format modifier describes one plane`、`the explicit DRM format modifier has no row pitch`；形状、格式与资格一类是 `a displayable image is 2D`、`a displayable image has 1 mip level`、`a displayable image has 1 array layer`、`a displayable image is single-sampled`、`a displayable image has a color format`、`the display controller scans AFBC only for the 8-bit and 10-bit RGB formats`、`this format, usage or create flag set cannot use AFBC`。
- 每一行都以 `panvk_d3d12:` 开头，与 PanVK 自己的日志区分。
- 同一原因仅写第一次，之后只计数，说明见 [design.md](design.md) 的"日志的分工"。
