# 内存对象互通的参考

上级：[内存对象互通](README.md)。设计原理与所有权见 [design.md](design.md)。九个内部入口的完整签名、调用条件与所有权见[内部接口的参考](../../backend/internal-api/reference.md)的"内存一节的接口"。

## 九个内部入口

| 接口 | 用途 | 关键参数 | 返回 |
|---|---|---|---|
| `panvk_d3d12_internal_memory_import` | 由运行时分配建内存对象 | 分配句柄、运行时堆资源句柄、大小、GPU 地址对齐、Vulkan 属性位、驻留是否归运行时、分配管理权的输出 | 成功时交出内存对象与 GPU 地址；失败见下面"返回值" |
| `panvk_d3d12_internal_memory_open` | 打开别的进程或另一种 API 的分配，按借来的分配导入 | 分配句柄、大小、GPU 地址对齐、Vulkan 属性位、`no_mmap`、两个输出 | 成功时交出内存对象与 GPU 地址；分配不归本进程 |
| `panvk_d3d12_internal_memory_free` | 销毁内存对象 | 内存对象 | 无 |
| `panvk_d3d12_internal_memory_map` | 映射整块内存 | 内存对象、输出指针 | 成功时交出 CPU 指针 |
| `panvk_d3d12_internal_memory_unmap` | 解除映射 | 内存对象 | 无（除参数为空） |
| `panvk_d3d12_internal_buffer_create` | 在内存对象的偏移上建缓冲并绑定 | 内存对象、偏移、大小、缓冲与 GPU 地址的输出 | 成功时交出缓冲与 GPU 地址 |
| `panvk_d3d12_internal_buffer_destroy` | 销毁缓冲 | 缓冲 | 无（除参数为空） |
| `panvk_d3d12_internal_memory_offer` | 把 BO 记为已让出 | 内存对象、这次是否刚变成已让出的输出 | 成功 `VK_SUCCESS` 并交出该位；失败 `VK_ERROR_INITIALIZATION_FAILED`，见[让出与收回](../offer-reclaim/reference.md) |
| `panvk_d3d12_internal_memory_reclaim` | 把 BO 记为未让出 | 内存对象 | 成功 `VK_SUCCESS`；失败 `VK_ERROR_INITIALIZATION_FAILED` |

## 打开借来的分配

签名是 `panvk_d3d12_internal_memory_open(struct panvk_device *device, uint32_t h_allocation, uint64_t size, uint64_t va_alignment, uint32_t vk_memory_properties, bool no_mmap, VkDeviceMemory *out_memory, uint64_t *out_address)`。

- 入参：`h_allocation`、`size` 与 `va_alignment` 同导入入口，`va_alignment` 是 2 的幂；`out_memory` 与 `out_address` 非空。`no_mmap` 为真时不给这块分配建 CPU 映射，导入标志带 `PAN_KMOD_BO_FLAG_NO_MMAP`。导入标志一律带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY`：打开的堆由运行时驻留，kmod 第一次映射时不驻留（[驻留](../residency/design.md)的"驻留归属"）。

导入入口的签名是 `panvk_d3d12_internal_memory_import(struct panvk_device *device, uint32_t h_allocation, void *h_rt_resource, uint64_t size, uint64_t va_alignment, uint32_t vk_memory_properties, bool runtime_residency, VkDeviceMemory *out_memory, uint64_t *out_address, bool *out_allocation_owned)`。`runtime_residency` 为真时导入标志带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY`；为假时（驱动内部的堆）kmod 第一次映射时驻留。
- 语义：用 `h_allocation` 与 `size` 建内存对象，BO 以 `owned=false` 导入，`h_rt_resource` 为空；分配始终归创建方，本入口不回答分配管理权。成功之后的 GPU 地址与导入入口同口径，落在逻辑设备的地址堆里。
- 失败收尾：参数不合法、找不到属性位、内存对象建不成、地址堆取不到范围、BO 导入或映射失败时返回对应 `VkResult`，由 `panvk_d3d12_memory_object_create` 按相反次序收回已建好的部分；BO 没有被 kmod 接管，分配不拆。释放仍调 `panvk_d3d12_internal_memory_free`，最后一次放 BO 只 `Unlock2`。

## 后端表的九项

函数指针在 `struct d3d12_device_backend`（mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`），实现在 `src/panfrost/d3d12/d3d12_memory_panvk.c`，由 `d3d12_device_panvk.c` 填进 `d3d12_device_backend_panvk`。签名与九个内部入口对应，只有句柄类型不同：内存对象与缓冲按 `void *` 传递，前端只存与传；后端经 `d3d12_panvk_backend.h` 的 `D3D12_PANVK_TO_VK` 与 `D3D12_PANVK_FROM_VK` 显式换算（32 位目标上句柄是 `uint64_t`）。

| 项 | 入参要点 | 交出 | 返回 |
|---|---|---|---|
| `memory_import` | 分配句柄、运行时堆资源句柄、大小、GPU 地址对齐、Vulkan 属性位、`runtime_residency`、三个输出 | 内存对象、GPU 地址、分配管理权 | 成功 `S_OK`；内存不足 `E_OUTOFMEMORY`；其余失败 `E_FAIL` |
| `memory_import_ex`（表末尾） | 同 `memory_import`，在大小之后加 `address`（0 表示自选），末尾加 `bool app_data` 与 `struct d3d12_memory_import_info *out_info`（可空） | 内存对象、GPU 地址、分配管理权；`out_info` 非空时另交地址来自哪本账、失败原因与两个地址堆的统计 | 同 `memory_import`；给定地址取不到（PanVK 回 `VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS`）折成 `E_INVALIDARG`。转发 `panvk_d3d12_internal_memory_import_ex`，`app_data` 为真时交 `PANVK_D3D12_VA_APP_DATA`（地址从数据窗取），否则交 `PANVK_D3D12_VA_INTERNAL`（首窗） |
| `memory_open` | 分配句柄、大小、GPU 地址对齐、Vulkan 属性位、`no_mmap`、两个输出 | 内存对象、GPU 地址 | 成功 `S_OK`；内存不足 `E_OUTOFMEMORY`；其余失败 `E_FAIL` |
| `memory_free` | 内存对象 | 无 | 无 |
| `memory_map` | 内存对象、输出指针 | CPU 指针 | 成功 `S_OK`；参数为空 `E_FAIL`；映射失败 `E_FAIL` |
| `memory_unmap` | 内存对象 | 无 | 成功 `S_OK`；参数为空 `E_FAIL` |
| `buffer_create` | 内存对象、偏移、大小、两个输出 | 缓冲、GPU 地址 | 成功 `S_OK`；内存不足 `E_OUTOFMEMORY`；参数不合法或绑定失败 `E_FAIL` |
| `buffer_destroy` | 缓冲 | 无 | 无 |
| `memory_offer` | 内存对象、输出 | 这次是否刚刚让出 | 成功 `S_OK`；其余失败 `E_FAIL` |
| `memory_reclaim` | 内存对象 | 无 | 成功 `S_OK`；其余失败 `E_FAIL` |

- 返回码经 `d3d12_panvk_backend.h` 的 `d3d12_panvk_hr` 折算：`VK_SUCCESS` 折算成 `S_OK`，`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，其余非 `VK_SUCCESS` 折算成 `E_FAIL`。
- 内部逻辑设备为空时写一行 `d3d12_panvk_<入口>: cannot use the internal PanVK device: …` 并回 `E_FAIL`；同一入口只写第一次。其余拒绝的日志行由 PanVK 一侧写出，见下面"日志行"。
- 后端表另有 `address_range` 一项，不属于内存九项：读出逻辑设备的地址堆区间，建堆前判定堆放不放得下，实现在 `d3d12_device_panvk.c`，见 [GPU 地址的参考](../gpu-va/reference.md)的"实现位置"。
- 后端表另有 `address_stats` 一项（表末尾），同样不属于内存九项：读出首窗与数据堆的统计（`struct d3d12_address_stats`），建堆前按它决定应用堆的容纳口径，导入失败行与跨档行写它的水位，建设备时按 `data_window_size` 决定预留范围的口径；实现在 `d3d12_device_panvk.c`，转发 `panvk_d3d12_internal_address_stats`，见 [GPU 地址的参考](../gpu-va/reference.md)的"统计与导入结果"。表项为空或返回假时前端走首窗口径。
- `d3d12_heap_allocate` 在 `memory_import_ex` 非空时自选地址与给定地址两种导入都经它；为空（单测自带的后端表、编译设备）时照旧分 `memory_import` 与 `memory_import_at`，失败行只写 `reason=unknown`。

### BO 大小与取址长度不等

导入时 kmod 对同一个分配句柄去重：同进程打开自己建的分配时运行时可能回同一个 `hAllocation`，`pan_kmod_bo_import` 交回已有的 BO 并加引用，这块 BO 的大小可以与本次的 `size` 不同。新建的 BO 大小就等于调用方给的 `size`，所以只在去重命中时两者才可能不等。

`panvk_d3d12_memory_object_create` 在 BO 导入之后比较 `pan_kmod_bo_size(bo)` 与取址长度，不等时：

1. 先按原长度把刚取的地址还回原来那本账（`panvk_as_free`）。
2. 再按 BO 大小从同一条路重取一次：自选地址按原来的 `kind`（应用堆走数据窗、其余走首窗），给定地址按 BO 大小重新 `panvk_as_alloc_at`。
3. 重取成功就照常映射，取址、映射与归还（`panvk_FreeMemory` 按 BO 大小）三处都是 BO 大小。
4. 重取失败按失败处理：原因 `BO_SIZE`，写一行 `the kmod BO import returned an existing BO of 0x… bytes for a 0x…-byte request, and the GPU address range taken for the request could not be taken again at the BO size`；收尾放掉这次加的 BO 引用，`out_allocation_owned` 照旧为真，前端不调 `pfnDeallocateCb`（分配归已有的 BO 管）。

不再无条件用 BO 大小覆盖映射长度而不重取：取址、映射、归还三处必须同一长度，否则数据堆会被按错误长度归还、把别人的地址还回去。也不采用"长度不等就失败"：打开入口在同进程打开自己建的分配时正常命中去重，一律失败会让共享资源的打开回归。

## 复用的 PanVK 入口

| 入口 | 本模块怎样调用 | 作用 |
|---|---|---|
| `panvk_FreeMemory` | 释放入口直接调用，分配器传 NULL | 解除 GPU 映射、退回地址堆的范围、放 BO、销毁内存对象 |
| `panvk_MapMemory2KHR` | 偏移 0、大小为 `VK_WHOLE_SIZE` | 映射整个 BO，返回 BO 基址 |
| `panvk_UnmapMemory2KHR` | 只填内存对象 | 解除整个 BO 的映射 |
| `panvk_CreateBuffer` | 建缓冲入口直接调用，分配器传 NULL | 建 PanVK 缓冲对象，用途位一次给全 |
| `panvk_BindBufferMemory2` | 一条绑定：缓冲、内存对象、偏移 | 把缓冲的 GPU 地址置成内存对象的地址加偏移 |
| `panvk_DestroyBuffer` | 销毁缓冲，以及绑定失败时拆掉已建好的缓冲 | 销毁缓冲对象，不改变内存对象 |

## 参数取值

| 参数 | 取值 |
|---|---|
| `h_allocation` | 运行时核心层 `pfnAllocateCb` 回的 `D3DKMT` 分配句柄，非 0 |
| `h_rt_resource` | 同一次分配的运行时堆资源句柄；owned 导入时传给 kmod，最后一次放 BO 时按它拆分配。打开入口传空 |
| `no_mmap`（打开） | 真时不给这块分配建 CPU 映射，导入标志带 `PAN_KMOD_BO_FLAG_NO_MMAP`；分配不是 CPU 可访问的堆时用 |
| `size` | 按 64 KiB 向上取整后的大小，非 0 |
| `va_alignment` | 65536（64 KiB）或 4194304（4 MiB），2 的幂 |
| `vk_memory_properties` | `DEVICE_LOCAL` 0x1；能 CPU 映射的堆另加 `HOST_VISIBLE` 0x2 与 `HOST_COHERENT` 0x4 |
| `out_address` | 成功时为 GPU 地址，落在逻辑设备的地址堆里；建缓冲时是内存对象的地址加偏移 |
| `out_allocation_owned` | 运行时的分配管理权：入口处置假；BO 导入成功之后置真，失败时保持实际状态 |
| `size`（建缓冲） | 按 64 KiB 向上取整的缓冲大小，非 0，不超过 `PANVK_MAX_BUFFER_SIZE`（`UINT32_MAX`） |
| `offset` | 缓冲在内存对象里的偏移；按 64 KiB 对齐，offset 加 size 不超过内存对象的大小 |
| 缓冲用途位 | `STORAGE_BUFFER`、`UNIFORM_BUFFER`、`INDEX_BUFFER`、`VERTEX_BUFFER`、`INDIRECT_BUFFER`、`TRANSFER_SRC`、`TRANSFER_DST` 与 `SHADER_DEVICE_ADDRESS` |

## 分配的管理权

- `out_allocation_owned` 为假：运行时分配仍在调用方手里。参数、内存类型、内存对象、地址堆或 BO 导入失败之后，前端调 `pfnDeallocateCb` 收回。
- `out_allocation_owned` 为真：分配已经归 kmod。导入成功之后再拆内存对象由 `panvk_FreeMemory` 放 BO，kmod 按 `hResource` 拆分配；映射失败的收尾也按这一条处理，前端不得再调 `pfnDeallocateCb`。
- 打开的分配（`memory_open`）没有 `out_allocation_owned`：分配始终归创建方。释放内存对象时只放借来的 BO（最后一次 `Unlock2`），本文件不调 `pfnDeallocateCb`，也不拆分配；本进程的这次打开由 D3D12 前端在 `memory_free` 之后按 `hRTHeap` 关。
- 该参数可以为 NULL；不需要判断时省略。

## 返回值

| 返回 | 出现条件 |
|---|---|
| `VK_SUCCESS` | 导入或打开成功；建缓冲成功；映射或解除映射成功 |
| `VK_ERROR_INITIALIZATION_FAILED` | 导入或打开的参数不合法；没有含有所要求属性位的内存类型；映射或解除映射的参数为空；建缓冲的参数为空；偏移加大小超过内存对象 |
| `VK_ERROR_OUT_OF_HOST_MEMORY` | 内存对象建不成；建缓冲对象时主机内存不足 |
| `VK_ERROR_OUT_OF_DEVICE_MEMORY` | BO 导入失败；地址堆取不到范围（应用堆是数据堆与首窗都取不到）；自选地址时 BO 大小与取址长度不等、按 BO 大小重取失败；`pan_kmod_vm_bind` 失败；缓冲大小超过 `PANVK_MAX_BUFFER_SIZE` |
| `VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS` | 只在按给定地址导入（`_import_at`、`_import_ex` 的 `address` 非 0）时：给定地址取不到，或 BO 大小与取址长度不等时按 BO 大小在原地址重取失败；前端折成 `E_INVALIDARG` |
| `VK_ERROR_MEMORY_MAP_FAILED` | 映射失败（已映射、映射调用失败） |
| 建缓冲或绑定失败的原 `VkResult` | 原样返回，不折算成别的码 |

- `VkResult` 原样返回，折算成 `HRESULT` 由 D3D12 前端完成，规则见[内部接口的参考](../../backend/internal-api/reference.md)的"返回码"。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panvk_d3d12: memory import rejected: device is <…>, out_memory is <…>, out_address is <…>, hAllocation <值>, size <值>, alignment <值>, the call needs a non-zero allocation handle and size and a power-of-two alignment` | 导入参数不合法 | 每种原因写第一次 |
| `panvk_d3d12: memory open rejected: device is <…>, out_memory is <…>, out_address is <…>, hAllocation <值>, size <值>, alignment <值>, the call needs a non-zero allocation handle and size and a power-of-two alignment` | 打开参数不合法 | 每种原因写第一次 |
| `panvk_d3d12: memory allocation rejected: hAllocation <值> size <值>: no memory type has property bits 0x<值>` | 没有含有所要求属性位的内存类型 | 同上 |
| `panvk_d3d12: memory allocation rejected: hAllocation <值> size <值> memory type <值>: creating the memory object failed` | 内存对象建不成 | 同上 |
| `panvk_d3d12: memory allocation rejected: hAllocation <值> size <值> hResource <指针> owned <0\|1> flags 0x<值>: the kmod BO import failed` | BO 导入失败 | 同上 |
| `panvk: out of device memory: D3D12 heap import needs 0x<字节数> bytes (align 0x<值>): GPU VA heap has no free block that large (util_vma_heap_alloc returned 0); GPU VA used 0x<值> of 0x<值> [0x<起点>, 0x<终点>), largest free block 0x<值>; first va_heap failure on this device, later ones are counted; data VA heap used 0x<值> of 0x<值> (<n> window(s)), largest free 0x<值>` | 自选地址取不到范围：应用堆先数据堆后首窗都取不到，驱动自建的堆首窗取不到（`panvk_report_alloc_failure`，计入设备的 `alloc_diag`；数据堆一段只在开过数据窗时写）。前端的导入失败行另写每一次的 `reason=va_heap` 与两个地址堆的水位（[GPU 地址的参考](../gpu-va/reference.md)） | 每台设备第一次，之后只计数 |
| `panvk_d3d12: memory allocation rejected: hAllocation <值> hResource <指针>: the kmod BO import returned an existing BO of 0x<值> bytes for a 0x<值>-byte request, and the GPU address range taken for the request could not be taken again at the BO size (<given address\|application data heap, then the first window\|first window>, address 0x<16 位>)` | kmod 对同一个 hAllocation 去重、交回大小不同的已有 BO，按 BO 大小从同一条路重取地址失败（原因 `BO_SIZE`，见上面"BO 大小与取址长度不等"一节第 4 条） | 第一次 |
| `panvk_d3d12: memory allocation rejected: hAllocation <值> size <值> va 0x<地址>: pan_kmod_vm_bind failed (ret <值>)` | 映射失败 | 同上 |
| `panvk_d3d12: memory map rejected: device is <…>, memory is 0x<值>, out_ptr is <…>` | 映射参数为空 | 第一次 |
| `panvk_d3d12: memory unmap rejected: device is <…>, memory is 0x<值>` | 解除映射参数为空 | 第一次 |
| `panvk_d3d12: buffer create rejected: device is <…>, memory is 0x<值>, out_buffer is <…>, out_address is <…>, size <值>, offset <值>, the call needs a valid device, a memory object, both output pointers and a non-zero size` | 建缓冲参数为空 | 每种原因写第一次 |
| `panvk_d3d12: buffer create rejected: memory is 0x<值>, size <值>, offset <值>: size exceeds PANVK_MAX_BUFFER_SIZE (<上限>)` | 缓冲大小超过上限 | 同上 |
| `panvk_d3d12: buffer create rejected: memory is 0x<值>, size <值>, offset <值>, the memory object is <值> bytes: the offset plus the size exceeds the memory object` | 偏移加大小超过内存对象 | 同上 |
| `panvk_d3d12: buffer create rejected: memory is 0x<值>, size <值>, offset <值>: panvk_CreateBuffer failed (VkResult <值>)` | 建缓冲失败 | 同上 |
| `panvk_d3d12: buffer create rejected: memory is 0x<值>, size <值>, offset <值>: panvk_BindBufferMemory2 failed (VkResult <值>)` | 绑定失败 | 同上 |
| `panvk_d3d12: memory hAllocation <值> va 0x<地址> size <值>: the CPU mapping for dump or trace failed; the memory is registered with the decoder without contents` | 追踪或转储模式下取 CPU 映射失败，内存仍按无内容登记给解码器（警告） | `PANVK_DEBUG` 含 `trace` 或 `dump`；第一次 |
| `panvk_d3d12: memory hAllocation <值> va 0x<地址> size <值> is not registered with the trace decoder: the decoder takes a 32-bit size (max 4294967295)` | 4 GiB 及以上的分配不向解码器登记（警告） | 解码上下文存在；第一次 |

- 每一行都以 `panvk_d3d12:` 开头。同一原因仅写第一次，之后只计数，说明见[内部接口的设计](../../backend/internal-api/design.md)的"日志的分工"。
