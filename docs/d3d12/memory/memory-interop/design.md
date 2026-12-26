# 内存对象互通的设计

本文件写把运行时堆分配包成 PanVK 内存对象的做法，以及在这块内存的偏移上建缓冲与图像：三方所有权与销毁次序、导入流程、内存类型的选择、映射、缓冲与图像的建立与绑定、失败收尾。参数取值见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 概述

D3D12 前端不自己建 `VkDeviceMemory`：运行时的核心层 `pfnAllocateCb` 已经建好分配，前端从分配结果取得分配句柄 `hAllocation` 与运行时堆资源句柄 `hResource`。本模块把这块已有分配包装成 PanVK 的内存对象，再在这块内存的偏移上建缓冲与图像，供后续的 CPU 映射、视图与绘制使用。

复用 PanVK 的既有入口，不另写一套释放、映射与建缓冲代码：

- 释放调 `panvk_FreeMemory`：解除 GPU 映射、退回地址堆的范围、放 BO、销毁内存对象。
- 映射与解除映射调 `panvk_MapMemory2KHR`、`panvk_UnmapMemory2KHR`。
- 建缓冲调 `panvk_CreateBuffer`、绑定调 `panvk_BindBufferMemory2`、销毁调 `panvk_DestroyBuffer`。

这样，内存对象、缓冲的字段与地址堆、BO 的销毁次序只有一处实现，Vulkan 与 D3D12 两个驱动对同一类对象的行为不会分叉。

## 前端与后端的交界

D3D12 前端不直接调 PanVK 的函数：设备对象里有一张后端表（`struct d3d12_device_backend`，定义在 mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`，经 `d3d12_device.h` 包含）。除建设备的四步之外，这张表还有内存九项，与 PanVK 一侧的九个内存入口一一对应（让出与收回两项的行为见[让出与收回](../offer-reclaim/design.md)）：

| 后端表的项 | 转发的入口 |
|---|---|
| `memory_import` | `panvk_d3d12_internal_memory_import` |
| `memory_import_ex`（表末尾，可空） | `panvk_d3d12_internal_memory_import_ex`：自选地址按 `app_data` 选数据窗或首窗，给定地址按两本账，交回地址来自哪本账与失败原因（[GPU 地址](../gpu-va/design.md)） |
| `memory_open` | `panvk_d3d12_internal_memory_open` |
| `memory_free` | `panvk_d3d12_internal_memory_free` |
| `memory_map` | `panvk_d3d12_internal_memory_map` |
| `memory_unmap` | `panvk_d3d12_internal_memory_unmap` |
| `buffer_create` | `panvk_d3d12_internal_buffer_create` |
| `buffer_destroy` | `panvk_d3d12_internal_buffer_destroy` |
| `memory_offer` | `panvk_d3d12_internal_memory_offer` |
| `memory_reclaim` | `panvk_d3d12_internal_memory_reclaim` |

- 实现在 mesa 的 `src/panfrost/d3d12/d3d12_memory_panvk.c`。它只做两件事：把前端传来的不透明句柄经 `uintptr_t` 显式换成 `VkDeviceMemory` 与 `VkBuffer`，调对应的入口；把 `VkResult` 折算成 `HRESULT`（成功折算成 `S_OK`，内存不足折算成 `E_OUTOFMEMORY`，其余折算成 `E_FAIL`）。换算的宏与折算函数在后端各项共用的 `d3d12_panvk_backend.h`（见[内部设备的设计](../../backend/device-mode/design.md)的"后端适配层的公共头"）。具体行为与失败收尾仍在 PanVK 一侧，本文件不重复实现。
- 句柄按 `void *` 传递：`d3d12_device.h` 不引 Vulkan 头，不含 PanVK 的构建（单测、不带 Vulkan 驱动的档）也能包含它。前端只存与传句柄，不解引用。32 位目标上 `VkDeviceMemory` 与 `VkBuffer` 是 `uint64_t`，与 `void *` 之间不能隐式转换，因此两个方向都显式经 `uintptr_t`；PanVK 的句柄由对象指针转成，高 32 位为 0，换回 `void *` 不丢信息。
- 九个项在建设备之后、拆逻辑设备之前调用。内部逻辑设备为空时后端写一行原因并回 `E_FAIL`。
- 失败原因仍只由 PanVK 一侧写；后端只回返回码。单测没有本驱动的适配器，九项由[假后端](testing.md)记下调用次序与参数。

## 三方所有权

同一块分配有三方记账：

| 对象 | 谁建 | 谁拆 | 时机 |
|---|---|---|---|
| 运行时分配 | D3D12 前端调核心层 `pfnAllocateCb` | 成功路径与 BO 导入成功之后的失败由 kmod 按 `hResource` 拆；BO 导入之前的失败由前端调核心层 `pfnDeallocateCb` | 内存对象的 BO 最后一次放引用时 |
| 打开的分配（借来的） | 另一进程或另一种 API 的创建方调核心层 `pfnAllocateCb` | 创建方按运行时句柄收回；本进程放借来的 BO，D3D12 前端随后按 `hRTHeap` 调 `pfnDeallocateCb` 只关本进程的这次打开 | 打开的堆或资源销毁时 |
| kmod BO | `pan_kmod_bo_import_wddm`（owned 方式） | 内存对象最后一次 `pan_kmod_bo_put` | 释放内存对象时 |
| PanVK 内存对象 | `vk_device_memory_create` | `panvk_FreeMemory` | 前端销毁堆时 |
| GPU 地址 | 应用堆 `panvk_as_alloc_data`（数据窗，取不到退回首窗），其余 `panvk_as_alloc`（首窗），给定地址 `panvk_as_alloc_at` | `panvk_FreeMemory` 里的 `panvk_as_free`（按地址分账） | 释放内存对象时 |

- 成功路径上 BO 归内存对象，运行时分配归 kmod 的 owned 导入。内存对象最后一次放 BO 时，kmod 用导入时记下的 `hResource` 调 `D3DKMTDestroyAllocation2`，运行时分配随之拆掉。前端此后不得再调 `pfnDeallocateCb`。
- 导入失败发生在 BO 建出来之前时（参数、内存类型、内存对象、地址堆），运行时分配没有交进 kmod，管理权仍在调用方；前端用 `pfnDeallocateCb` 收回。PanVK 一侧只收回自己已经建好的内存对象与地址范围。
- 导入失败发生在 BO 建出来之后时（映射失败），PanVK 放 BO 会按 owned 归属拆掉运行时分配；前端不得再调 `pfnDeallocateCb`。导入入口用 `out_allocation_owned` 回答这两种情况：在入口处置假，BO 导入成功之后置真，失败时保持实际状态。
- kmod 按 `hAllocation` 去重：同一个分配句柄重复导入回同一个 BO 并加引用，以首次的归属为准。因此同一块堆只应导入一次；重复导入时以第一次的 `hResource` 拆分配。
- 驻留不在三方记账里：运行时建与打开的堆、着色器可见描述符堆的内嵌堆由运行时驻留，导入时带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY`，kmod 第一次映射时不驻留；驱动内部的堆由 kmod 在第一次映射时驻留（[驻留](../residency/design.md)的"驻留归属"）。
- 打开的分配经过另一条入口 `panvk_d3d12_internal_memory_open`：BO 以 `owned=false` 导入，`h_rt_resource` 为空，`no_mmap` 按分配私有标志给；分配始终归创建方，入口不回答分配管理权。成功之后的内存对象仍用 `panvk_d3d12_internal_memory_free` 销毁，最后一次放 BO 只 `Unlock2`；本进程的这次打开由 D3D12 前端随后按 `hRTHeap` 关。规则见[共享堆与资源](../../sharing/shared-resources/design.md)的"所有权与销毁"。

## 导入流程

1. 校验参数：`hAllocation` 与 `size` 非 0，地址对齐非 0 且是 2 的幂，三个输出指针有效。
2. 按调用方给的 Vulkan 属性位选内存类型，见下一节。
3. 用 `vk_device_memory_create` 建内存对象。它的 `vk.size` 与 `vk.memory_type_index` 取自参数。
4. 在逻辑设备的地址分配器里取 GPU 地址：
   - 逻辑设备的 VM 不带 `PAN_KMOD_VM_FLAG_AUTO_VA` 时（CSF 架构，开发板上的内部逻辑设备属于这一类），按调用方给的对齐取地址：`kind` 为 `PANVK_D3D12_VA_APP_DATA`（D3D12 应用堆）时用 `panvk_as_alloc_data` 从数据窗取、取不到退回首窗，`PANVK_D3D12_VA_INTERNAL`（驱动自建的堆与打开的堆）时用 `panvk_as_alloc` 从首窗取，给定地址时用 `panvk_as_alloc_at`（[GPU 地址](../gpu-va/design.md)的"两个地址堆与分界判据"）。
   - VM 带该标志时由 kmod 选地址，最初填 `PAN_KMOD_VM_MAP_AUTO_VA`，`pan_kmod_vm_bind` 之后回填实际地址。
5. 用 `pan_kmod_bo_import_wddm` 按 owned 方式导入 BO，把运行时分配句柄、大小、归属与 `hResource` 交给 kmod。BO 导入成功之后运行时分配归 kmod。
6. 用 `pan_kmod_vm_bind` 建立 BO 到地址的映射，成功后把地址填进内存对象的 `addr.dev`。

地址在 BO 导入之前取：地址堆取不到范围时 BO 还没有建出来，运行时分配仍在调用方手里。这样导入失败需要前端收回分配的情况只剩参数、内存类型、内存对象、地址堆与 BO 导入本身。

## 内存类型的选择

内存类型取第一个属性位包含调用方要求的全部位的 `VkMemoryType`：

| 属性位 | 选到的类型 | 用途 |
|---|---|---|
| `DEVICE_LOCAL` 0x1 | 0 号内存类型，只有这一位 | CPU 不可见的堆 |
| `DEVICE_LOCAL \| HOST_VISIBLE \| HOST_COHERENT` 0x7 | 第一个带这三位的类型（x86/amd64 上是 1 号带 `HOST_CACHED` 的类型） | 上传堆与回读堆 |

- x86/amd64 实体的 PanVK 多一个 IO 一致、带 `HOST_CACHED` 的类型，它也包含上面三位；取第一个满足要求的类型即可，缓存属性不影响正确性。
- 不要求 `HOST_CACHED`：本驱动的 CPU 映射只有写合并，属性位只决定能否映射，不决定缓存属性（[CPU 映射与缓存属性](../cpu-access/README.md)）。

## 映射

映射一次覆盖整块内存。`panvk_MapMemory2KHR` 用 `offset` 0、`size` 为 `VK_WHOLE_SIZE` 映射整个 BO，返回 BO 基址；缓冲的偏移由调用方在指针上自行相加。

- 重复映射、映射计数与"未映射就解除映射"的判定归 D3D12 前端（[CPU 映射与缓存属性](../cpu-access/README.md)）。本模块不在内部记账，第二次映射由 `panvk_MapMemory2KHR` 返回失败。
- 释放之前必须先解除映射；`panvk_FreeMemory` 自己也会解除留下的映射，但正常路径由前端成对调用。

## 追踪与转储模式下的解码器登记

`PANVK_DEBUG` 含 `trace`、`dump` 或 `sync` 时，逻辑设备建一个解码上下文（`device->debug.decode_ctx`）。解码器按 GPU 地址查找命令流、描述符与着色器所在的内存；地址没有登记时，解码器写 `Access to unknown memory <地址>` 并断言退出（`src/panfrost/genxml/decode.h` 的 `__pandecode_fetch_gpu_mem`，与上游相同）。因此每一处建 GPU 映射的路径都要向解码器登记，释放时解除登记。

与上游相同的部分：

- 登记放在 PanVK 建内存对象的一层，不放进 kmod。上游 PanVK 在 `panvk_AllocateMemory` 建好映射之后调 `pandecode_inject_mmap`，在 `panvk_FreeMemory` 调 `pandecode_inject_free` [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_device_memory.c:226-240, 282-288]；私有 BO 在 `panvk_priv_bo.c` 做同样的事 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_priv_bo.c:91-95, 148-151]；gallium 驱动在 `pan_bo.c` 做同样的事 [参考: ext-src/mesa-main/src/gallium/drivers/panfrost/pan_bo.c:400-406, 450-452]。`pan_kmod` 层不知道解码器，解码上下文属于逻辑设备。
- `dump` 或 `trace` 时取整块 BO 的 CPU 映射存进 `mem->debug.host_mapping`，交给解码器读内容；映射失败时写一行警告，仍按无内容登记。

本平台多出的路径：

- D3D12 前端的堆导入（`memory_import`）与打开（`memory_open`）都经过 `panvk_d3d12_memory_object_create`，它不经 `panvk_AllocateMemory`。本模块在它建好映射、填好 `addr.dev` 之后登记，登记的地址是 `addr.dev`，大小是 `pan_kmod_bo_size`。
- 释放仍走 `panvk_FreeMemory`：它在解码上下文存在时按 `addr.dev` 与 `pan_kmod_bo_size` 解除登记，`host_mapping` 不为空时拆 CPU 映射。登记与解除用同一地址与同一大小，满足 `pandecode_inject_free` 对两者相等的断言。
- 不能建 CPU 映射的分配（打开时带 `PAN_KMOD_BO_FLAG_NO_MMAP`）不取映射，按无内容登记，与 gallium 对不可见 BO 的做法相同 [参考: ext-src/mesa-main/src/gallium/drivers/panfrost/pan_bo.c:401-403]。转储时解码器跳过无内容的记录。
- 4 GiB 及以上的分配不登记，写一行原因。登记接口的大小参数是 `unsigned`，上游直接传 `pan_kmod_bo_size` 由隐式转换截断；本驱动不照做，因为截断后的大小虽与解除时一致，记录却只覆盖分配的一部分，解码器访问其余部分时断言。不登记时解除一侧按地址查不到记录，不做任何事。
- 让出（`memory_offer`）时 kmod 在 `pan_wddm_kmod_bo_mark_offered` 里立即丢掉整块 BO 的 CPU 映射，`host_mapping` 随之失效。本模块先改登记、后丢映射：在调 kmod 之前把登记改为无内容（同一地址与大小）、清空 `host_mapping`。理由：D3D12 设备可从多个线程调用，`dump` 时提交线程持解码器锁遍历全部有内容的记录并读出内容（`pandecode_dump_mappings`）；`pandecode_inject_mmap` 持同一把锁更新记录，返回之后转储不再使用旧指针。kmod 只在参数不合法、尚未丢映射时返回失败，此时记录留作无内容不影响正确性，收回时补回内容。收回（`memory_reclaim`）时重新取映射、更新登记。这一步在上游没有对应：上游 PanVK 没有让出与收回。
- 解码期间不改页保护。上游解码器在读一条记录之前把该记录的 CPU 映射设为只读，解码结束时（`pandecode_map_read_write`）恢复读写 [参考: ext-src/mesa-main/src/panfrost/genxml/decode_common.c:67-83, 124-135]。这是调试辅助：驱动在解码期间仍有 CPU 写命令内存时立即出错暴露，不影响解码结果 [推断]。推断的依据：上游源码中设只读与恢复读写的两处 `mprotect` 都没有说明用途的注释；`pandecode_map_read_write` 在每次解码结束时把设过只读的映射恢复为读写，只读只覆盖解码期间。上游 PanVK 登记给解码器的指针是 `dump` 或 `trace` 时另做的一次 `mmap`，与应用经 `vkMapMemory` 得到的映射不是同一段虚拟地址 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_device_memory.c:226-239, 373-374]，只读保护不影响应用。本平台的 WDDM 后端对同一个 BO 只缓存一个整 BO 的 Lock2 映射（`pan_wddm_kmod.c` 的 `wddm_bo_mmap`），登记给解码器的指针与应用经 `pfnMapHeap` 取得的指针相同；改成只读后，追踪期间另一线程合法写已映射的上传堆会访问违例。因此 `decode_common.c` 的 `pandecode_set_mem_prot` 在 `_WIN32` 下不做任何事，解码器正常读取。不改为解码器另取一份映射：再次 `Lock2` 同一分配不保证得到另一段虚拟地址，kmod 的缓存也按"两次 Lock2 映射同一个分配"处理；另建副本则每次解码前都要同步内容，代价高于这项调试辅助的收益。

## 缓冲的建立与绑定

缓冲是绑在内存对象偏移上的 PanVK 缓冲：

1. 校验参数：设备与内存对象有效，两个输出指针有效，大小非 0。偏移加大小不超过内存对象的大小；对齐由调用方按[缓冲描述](../buffers/README.md)（`D12-MEM-BUF`）保证。
2. 大小超过 `PANVK_MAX_BUFFER_SIZE`（`UINT32_MAX`）时写一行原因，回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`。PanVK 的建缓冲入口有同样的上限，但只回返回码；本模块先判一次，使超限的原因带着内存对象、大小与偏移写进日志。
3. 调 `panvk_CreateBuffer` 建缓冲。用途位一次给全：存储、统一、索引、顶点、间接、两向传输与设备地址。D3D12 的缓冲在建的时候不声明用途，视图与应用才决定用哪一种，这些用途位不改变缓冲的存储。
4. 调 `panvk_BindBufferMemory2` 把缓冲绑到 `memoryOffset`。PanVK 在绑定这一步把缓冲的 `vk.device_address` 置成内存对象的地址加偏移，本模块随后经输出参数交出这个地址。
5. 失败时：建缓冲失败由 `panvk_CreateBuffer` 自己拆掉；绑定失败时本模块调 `panvk_DestroyBuffer` 拆掉已经建好的缓冲，再返回失败码。

- 一个缓冲只绑一次；缓冲的销毁调 `panvk_DestroyBuffer`，它不改变绑定的内存对象。
- 销毁次序由调用方保证：先拆缓冲，再释放内存对象。本模块不在缓冲里记内存对象的引用，反过来释放也会留下悬空的缓冲。
- 缓冲引用内存对象的那一段存储：绑定按偏移切一段，不同偏移上的两个缓冲互不重叠。

## 图像的建立与绑定

图像与缓冲绑在同一个内存对象上，是 PanVK 图像的另一种用法。D3D12 的纹理入口（`d3d12_texture.c` 的放置与提交入口）经后端表的 `image_create` 调用 PanVK 一侧的 `panvk_d3d12_internal_image_create`，后者调 `panvk_CreateImage` 建图像、调 `panvk_BindImageMemory2` 把它绑到内存对象的偏移上 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_d3d12_image.c:363-452]。布局、修饰符与大小由 PanVK 决定，不在本模块重算（[图像互通的设计](../../textures/image-interop/design.md)）。

1. 校验参数：内存对象与两个输出指针有效。偏移与图像大小由纹理模块按 PanVK 交回的值核对：偏移按纹理的放置对齐，偏移加大小不超过内存对象（[纹理资源的设计](../../textures/texture-resources/design.md) 的"纹理对象"）。
2. 调 `panvk_CreateImage` 建图像，再按调用方给的偏移调 `panvk_BindImageMemory2`。绑定成功时 GPU 地址是内存对象的地址加偏移，由 PanVK 的绑定入口置进图像。绑定失败时 PanVK 一侧先销毁刚建的图像，内存对象不动。
3. 一个内存对象上可以绑多个图像，也可以同时绑缓冲；各自的偏移互不约束。图像与图像、图像与缓冲落在同一段内存上是 D3D12 的别名资源，驱动不核对它们的范围（[放置与别名](../../textures/placed-aliasing/design.md) 的"别名"）。
4. 偏移按 `d3d12_layout_rules_alignment` 得出的放置对齐（4 KiB、64 KiB 或 4 MiB，按采样数、RT/DS、mip 0 与 `AlignmentRestriction` 判定）；CPU 可见堆上的图像按线性布局建，设备相关的堆上按 PanVK 选出的布局建（[纹理布局的设计](../../textures/layouts/design.md) 的"对齐与分配信息"）。

图像不持有内存对象的引用：销毁图像调 `panvk_DestroyImage`，它不改变内存对象。销毁次序与缓冲相同，调用方保证先拆图像与缓冲，再释放内存对象；堆的销毁路径先拆资源，再拆堆（[堆的设计](../heaps/design.md) 的"销毁次序"）。同样，先释放内存对象会留下悬空的图像。

## 失败收尾与日志

导入的每一步失败时按相反次序收回已经建好的部分：

| 失败点 | 收回 | `out_allocation_owned` |
|---|---|---|
| 参数不合法、没有满足属性位的内存类型 | 没有建任何东西 | 假 |
| `vk_device_memory_create` 失败 | 没有建任何东西 | 假 |
| 地址堆取不到范围 | 销毁内存对象 | 假 |
| BO 导入失败 | 退回地址堆的范围，销毁内存对象 | 假 |
| `pan_kmod_vm_bind` 失败 | 退回地址堆的范围，放 BO（kmod 按资源句柄拆分配），销毁内存对象 | 真 |

建缓冲的失败按发生的步骤收尾：

| 失败点 | 收回 |
|---|---|
| 参数为空、大小超过 `PANVK_MAX_BUFFER_SIZE`、偏移加大小超过内存对象 | 没有建任何东西 |
| `panvk_CreateBuffer` 失败 | 它自己拆掉已经建好的缓冲对象 |
| `panvk_BindBufferMemory2` 失败 | 销毁已经建好的缓冲 |

- `out_allocation_owned` 为假时，运行时分配仍在调用方手里，由前端调 `pfnDeallocateCb` 收回；为真时分配已经由 kmod 拆掉，前端不得再调。
- 失败原因写一行日志：对象（内存导入或缓冲建立）、字段（句柄、大小、对齐、偏移、属性位、地址堆区间）与取值。同一原因只写第一次，之后只计数。
- 只有 PanVK 一侧写原因。D3D12 前端另写步名与返回码。

## 限制

- 一次只映射整块内存。D3D12 的 `pfnMapHeap` 按整块映射，不需要子区间。
- 内存类型、地址对齐、缓冲的大小与偏移由调用方决定；本模块不重算 64 KiB 取整，也不判断堆能否放进地址堆。
- 缓冲、图像与内存对象之间都没有引用计数：调用方必须先拆缓冲与图像，再释放内存对象。先释放内存对象会留下悬空的缓冲或图像。
- 本模块的入口只被 D3D12 驱动调用。Vulkan 驱动的程序不经过这些入口，行为不因本模块改变。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 已有分配由 kmod 按 owned 方式导入 | 分配归运行时，BO 归内存对象，最后一次放引用时按资源句柄拆分配，不需要前端再记一次 | 前端自己调 `Deallocate2` 拆分配 | [推断] |
| 复用 `panvk_FreeMemory`、`panvk_MapMemory2KHR`、`panvk_UnmapMemory2KHR` | 地址堆、BO 与内存对象的销毁次序只有一处实现，两个驱动不分叉 | 在 D3D12 一侧另写一套释放与映射 | [推断] |
| GPU 地址由 PanVK 的地址分配器取（应用堆数据窗、其余首窗）、对齐由调用方给 | 地址必须落在逻辑设备的首窗或数据窗里；4 MiB 对齐的堆要与堆描述一致 | 交给 kmod 选地址（只有带 `AUTO_VA` 的 VM 才这样） | [推断] |
| 内存类型取第一个属性位包含全部要求位的类型 | 满足要求即可；x86/amd64 多出的 `HOST_CACHED` 类型不影响正确性 | 要求属性位完全相等 | [推断] |
| 映射一次覆盖整块 | D3D12 按堆映射，没有子区间映射 | 按偏移分段映射 | [推断] |
| 缓冲的用途位一次给全 | D3D12 的缓冲在建的时候不声明用途，视图与应用才决定；PanVK 的绑定用途不改变存储 | 按视图逐个加用途位（缓冲已经建好，改不了） | [推断] |
| 超过 `PANVK_MAX_BUFFER_SIZE` 时在本模块先写原因 | PanVK 的建缓冲入口只回返回码，原因里需要带内存对象、大小与偏移 | 只在 PanVK 一侧写原因 | [推断] |
| 解码器登记放在本模块建内存对象处，解除沿用 `panvk_FreeMemory` | 与上游 PanVK 的登记点相同；kmod 不依赖解码器 | 在 kmod 的 WDDM 映射路径里登记 | 上游 `panvk_device_memory.c`、`panvk_priv_bo.c`、`pan_bo.c`（见"追踪与转储模式下的解码器登记"） |
| 复用 `panvk_CreateBuffer`、`panvk_BindBufferMemory2`、`panvk_DestroyBuffer` | 缓冲对象的建删与地址置法只有一处实现，两个驱动不分叉 | 在 D3D12 一侧直接建 `panvk_buffer` 对象 | [推断] |
