# 稀疏绑定与驻留的设计

本文件写稀疏对象的段与预留、页表更新的路径、黑洞与重复映射、64 KiB 交错布局、稀疏驻留图像的修饰符规则、块与 mip 尾、设备稀疏上下文与建对象上下文、`vkQueueBindSparse` 的排程、供 D3D12 调用的入口与次序、失败处理，以及 `RK_VK_SPARSE` 开关。

术语见 [稀疏绑定与驻留](README.md)（`VK-DEV-SPARS`）的术语表。以下 `panvk_sparse.c`、`panvk_sparse.h`、`panvk_sparse_ops.h`、`panvk_buffer.c`、`panvk_image.c`、`panvk_image_mod_rules.h`、`panvk_device.h`、`panvk_vX_device.c`、`panvk_vX_physical_device.c`、`panvk_physical_device.c` 指 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/` 下的文件，`csf/panvk_vX_bind_queue.c` 指该目录 `csf/` 下，`pan_wddm_kmod.c` 指 `src/panfrost/lib/kmod/` 下。

## 概述

- 一个稀疏对象是一个 `panvk_buffer` 或 `panvk_image`。本模块为它向 VidMm 预留一段 GPU 地址，并保存与这段一一对应的身份 BO（缓冲的 `sparse_bo`、图像的 `sparse.bo`）。
- 对象的 Vulkan 地址就是段起点。绑定不改 Vulkan 对象，只改这一段地址的页表。
- 绑定的换算由 `panvk_sparse_ops.h` 的纯函数做：把 `VkSparseMemoryBind` 与 `VkSparseImageMemoryBind` 换成相对段起点的若干段，每段写明页表里的目的地址、内存偏移与重复映射的单位。
- 换算结果换成 `struct pan_kmod_va_update_op`，一次调用仅含一个对象的段，经 `pan_kmod_vm_update_va` 落到页表。
- 每个逻辑设备有两个按需建立的稀疏上下文（内核上下文加监视栅栏）与各自的当前点：设备稀疏上下文只给绑定队列用；建对象上下文给没有调用方提供同步点的页表更新（建稀疏驻留对象时的黑洞映射）用，这类更新都排在它的当前点之后。
- 黑洞 BO 是一块 2 MiB 的分配。内存为空的绑定整段或按 2 MiB 重复映射到它。

黑洞 BO 只在第一次用到时建一次，失败的原因记在 `struct panvk_device` 的 `sparse_mem.blackhole_error`，此后每次用到都返回同一个错误码。这与 [显存与地址映射](../memory/design.md) 的空洞 BO 一节相同。

## 每个稀疏对象一段自己的预留

| 项 | 做法 | 原因 |
|---|---|---|
| 段长 | 对象大小按 GPU 页大小（4 KiB）取整，再按 64 KiB 向上取整 | 预留起点要 64 KiB 对齐，一段不跨资源 |
| 段起点 | 调 `pan_wddm_kmod_bo_alloc_gpu_va`，向 VidMm 预留时 `BaseAddress` 为 0，由 VidMm 选址 | 起点不落在设备的 4 GiB 窗里；稀疏对象只承载数据，不受混合着色器与 WLS 的同一 4 GiB 约束 |
| 身份 BO | 同一调用建一块置 `NO_MMAP` 与 `PAN_KMOD_BO_FLAG_GPU_VA_ONLY` 的分配，长度等于段长 | 只承载段的身份，不占显存内容；页表更新要一块分配作目的 |
| 建立时的映射 | 置 `SPARSE_RESIDENCY_BIT`、或 `PANVK_DEBUG(FORCE_BLACKHOLE)` 为真时：页表更新不由调用方排序的设备，整段按黑洞拆分后经页表更新映到黑洞，排在建对象上下文上，返回前 CPU 等到完成；页表更新由调用方排序的设备（见"设备稀疏上下文"）不映射，段保持预留时的状态，第一次写一行说明，由调用方在 GPU 首次访问之前带自己队列的同步点绑定整段。判定是 `panvk_sparse_ops_create_map` | 未绑定的块读到确定的字节，与上游 Linux 的实现相同；由调用方排序的设备在建立时没有能排页表更新的上下文。未置驻留位时整段保持预留的不可访问态 |
| 销毁 | `pan_kmod_bo_put` 放身份 BO：分配先销毁，再按预留起点整段放掉预留，段里的映射随之放掉 | Vulkan 要求销毁时对象不在使用中；销毁时不逐个解除映射 |
| Linux 分支 | 仍从设备的地址堆取地址、按立即模式映射 | Windows 的页表更新约束只在 Windows 上成立 |

一次调用的目的地址必须同属一段预留，这是系统的要求："The range of graphics processing unit (GPU) virtual addresses in all operations (except for the source address of copy operations) must belong to a single virtual address range that was obtained by calling `pfnReserveGpuVirtualAddressCb`." [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:51]

设备的地址堆建在一段整窗预留里，窗里已有普通分配的显式映射。在这样一段里做页表更新没有依据，因此稀疏对象不从地址堆取地址，每个对象单独预留一段。`Map.BaseAddress` 与 `Map.SizeInBytes` 都要求 4 KiB 对齐，目的区间必须处于预留或已映射态 [参考: ext-src/ms-ddi-updategpuva/ns-d3dukmdt-_d3dddi_updategpuvirtualaddress_operation.md:63]。

`sparseAddressSpaceSize` 不改，仍是后端报告的整窗大小（Windows 上 4 GiB）。这一项是应用可用的保守上限，不是本模块实际预留的总量。

## 页表更新的路径

`struct pan_kmod_va_update` 包含操作数组、目的地址所属的段、COPY 源地址所属的段、上下文句柄、监视栅栏句柄与当前值、栅栏值的 CPU 只读映射，以及 `no_cpu_wait` 与 `do_not_wait` 两项（含义见下一节"两种排序方式"）。

- 操作类型用 `PAN_KMOD_VA_UPDATE_MAP`。内存为空的绑定也换成 `MAP`，目的分配是黑洞 BO。
- 目的地址按 4 KiB 对齐，落在段内；内存偏移同样按 4 KiB 对齐；分配范围长度为 0 时与目的长度相同，不为 0 时目的长度必须是它的整数倍。
- kmod 每 128 项做一次系统调用，第 k 块（从 0 起）以同步点的值加 k 为 `FenceValue`。每一块完成后分页上下文把栅栏信号到下一个值，下一块排在它之后。缺省模式下块与块之间 CPU 等前一块完成，最后 CPU 等完成点；`no_cpu_wait` 与 `do_not_wait` 置位时都不在 CPU 上等。
- 成功时交回完成点，值等于同步点的值加上块数；没有操作时等于同步点的值。
- 传输层没有更新入口、或系统调用返回失败时，缺省模式下 kmod 先 CPU 等到最后完成的点，再退回立即映射，并把这一批的映射记成分页点。`no_cpu_wait` 或 `do_not_wait` 置位时不能退回（立即映射要求 GPU 空闲），写原因并直接返回失败；已交出的块留在队列里，返回失败时仍交回已交出部分的完成点（第 k+1 块回错时为同步点的值加 k，一块都没交出时等于同步点的值），调用方此后的信号值要从它加一。两项同时置位时拒绝，不调传输层。拒绝与失败的原因行按模式分开计数：同一原因在三种模式下各写第一次。

系统对完成点的约定是"When the page table updates are finished, the paging context signals the monitored fence object to `FenceValue`+1" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:53]；`hContext` 是"the context against which the map operation will be synchronized against"，`hFenceObject` 通常取该上下文用来跟踪进度的栅栏 [参考: ext-src/ms-ddi-updategpuva/ns-d3dumddi-_d3dddicb_updategpuvirtualaddress.md:57] [参考: ext-src/ms-ddi-updategpuva/ns-d3dumddi-_d3dddicb_updategpuvirtualaddress.md:61]。因此调用方在这块栅栏上的下一次信号必须从完成点加一，否则等它的一方看不到这批更新完成。

## 两种排序方式

页表更新排在调用方给的同步点（渲染上下文、它的监视栅栏与点 N）之后执行，完成后分页上下文把栅栏信号到完成点。"返回前完成点由谁接住"有两种做法，由 `panvk_sparse_update` 与两个绑定入口的 `flags` 选择：

| `flags` | kmod 的模式 | `Flags.DoNotWait` | 返回时 | 用于 |
|---|---|---|---|---|
| 0 | 缺省 | 0 | CPU 已看到栅栏到达完成点 | 建对象时映黑洞（建对象上下文） |
| `PANVK_SPARSE_BIND_QUEUED` | `no_cpu_wait` | 0 | CPU 没有等；同步点的上下文上已排了一次 GPU 等待，等这块栅栏到达完成点 | D3D12 前端带队列的全部绑定；`vkQueueBindSparse`（同步点取设备稀疏上下文与它的当前点） |

- `PANVK_SPARSE_BIND_QUEUED` 的依据是页表更新回调的说明："executed on the GPU only after the associated rendering context signaled **FenceValue** ... the paging context signals the monitored fence object to **FenceValue**+1, allowing the rendering context to do tight interlocking with the page table updates" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:53]。排出之后的那次 GPU 等待（`pan_wddm_fence_wait_from_gpu`，上下文与栅栏取同步点的）让此后进入这个上下文的全部工作——调用方自己的提交与运行时在该上下文上发的信号与等待——都排在页表更新之后。
- 这一位只对给了同步点的调用成立：同步点为空时写原因并返回 `VK_ERROR_UNKNOWN`。`vkQueueBindSparse` 用这一位时自己持设备稀疏上下文的锁，把上下文、栅栏与当前点作为同步点传下（见"vkQueueBindSparse 的排程"）。
- 页表更新已排出而 GPU 等待发不出去时，写原因（上下文、栅栏、完成点、返回码），按 kmod 的设备状态返回 `VK_ERROR_DEVICE_LOST` 或 `VK_ERROR_OUT_OF_DEVICE_MEMORY`；`*out_done` 仍写完成点，调用方按失败处理，但知道更新已排出，信号值仍要从完成点加一。
- kmod 在第 k+1 块回错、前 k 块已排出时，同样在同步点的上下文上 GPU 等前 k 块的完成点，`*out_done` 写这个点，再按页表更新失败返回。一块都没排出时 `*out_done` 为 0，调用方的点不动；D3D12 的两个入口按"失败而 `*out_done` 不为 0 时推进队列的点"处理。
- `PANVK_SPARSE_BIND_DO_NOT_WAIT`（kmod 的 `do_not_wait`）对应 `Flags.DoNotWait` 为 1："When set to 1, there will be no wait for the sync objects before executing the operations." [参考: ext-src/ms-ddi-updategpuva/ns-d3dumddi-_d3dddicb_updategpuvirtualaddress.md:87]。这一位让更新不再排在同步点之后，不能用来去掉 CPU 等待；与 `PANVK_SPARSE_BIND_QUEUED` 同时给出时拒绝。
- 两种方式都可能被系统节流阻塞："When the number of queued update operations exceeds 128, the calling thread will be blocked until the previous operations are processed by the video memory manager." [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:82]。这是系统行为。
- 与上游的不同：上游 Linux 的 `VM_BIND` 异步模式把等待与信号都交给内核的同步对象 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_async_bind.c:127]；WDDM 没有"页表更新完成后信号任意同步对象"的参数，页表更新回调只把同步点的栅栏信号到 `FenceValue`+1 [参考: ext-src/ms-ddi-updategpuva/ns-d3dumddi-_d3dddicb_updategpuvirtualaddress.md:81]，因此由渲染上下文的 GPU 等待接住完成点，照页表更新回调写的用法。

## 黑洞与重复映射

一段内存为空的绑定按黑洞的大小拆分，最多两段：

| 段长 | 拆法 |
|---|---|
| 不超过黑洞 | 一段，分配范围长度 0，映射到黑洞起点 |
| 超过且是黑洞的整数倍 | 一段，分配范围长度为黑洞大小，段里每黑洞大小重复映射到同一块 |
| 其余 | 两段：整数倍部分按重复映射，余下部分分配范围长度 0 |

重复映射是系统的能力："`AllocationSizeInBytes` ... must be less than `Map.SizeInBytes`. If this value is zero, `Map.SizeInBytes` is used." 不为 0 时，"`Map.SizeInBytes` must be a multiple of it. In this case `Map.SizeInBytes`/`Map.AllocationSizeInBytes` virtual address ranges will be mapped to the same allocation range." [参考: ext-src/ms-ddi-updategpuva/ns-d3dukmdt-_d3dddi_updategpuvirtualaddress_operation.md:81]

黑洞的大小取 VM 页大小位图里不超过 2 MiB 的最大页。Windows 后端报的是 4 KiB 与 2 MiB 两档，取到 2 MiB；Linux 常见的取值是 64 KiB。

`sparseResidencyNonResidentStrict` 仍报假，与上游相同：未绑定的块映到黑洞，黑洞被写过之后读回的不是 0，因此不能保证未驻留块读回全零。

## 64 KiB 交错布局

`DRM_FORMAT_MOD_ARM_INTERLEAVED_64K` 是 Mali v10 及以后的一种纹理布局：平面分成 64 KiB 的块，块在平面内按行线性排列；块内再分成 16×16 个纹素块的小块，小块之内按 U 序排列。与 16×16 交错的 U 形布局不同，"the layout does not change depending on whether a format is compressed or not" [参考: ext-src/mesa-main/include/drm-uapi/drm_fourcc.h:1435]。本驱动的定义与注释按上游原文写，在 `include/drm-uapi/drm_fourcc.h`。

### 块的宽高与每级的字节数

块的宽高只按纹素块的字节数取（`pan_layout.h` 的 `pan_interleaved_64k_tile_size_el`，照上游 [参考: ext-src/mesa-main/src/panfrost/lib/pan_layout.h:263]），单位是纹素块：

| 纹素块字节数 | 块宽×高（纹素块） | 例 |
|---|---|---|
| 1 | 256×256 | `R8_UNORM` |
| 2 | 256×128 | `R8G8_UNORM` |
| 4 | 128×128 | `R8G8B8A8_UNORM` |
| 8 | 128×64 | `R16G16B16A16_FLOAT`；BC1（4×4 像素的块，即 512×256 像素） |
| 16 | 64×64 | `R32G32B32A32_FLOAT`；BC3 |

其余字节数（例如 12 字节的 `R32G32B32_FLOAT`）没有块形状，函数回 0 尺寸，修饰符处理表据此拒绝。块压缩格式与块字节数相同的非压缩视图格式（BC1 与 `R32G32_UINT`）块宽高相同，小块与 U 序也相同，两者寻址一致。

每级的布局（`pan_mod.c` 的 `pan_mod_interleaved_64k_init_slice_layout`，照上游 [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:674]）：

- 宽方向块数 `nx` = ⌈该级像素宽 ÷ 块像素宽⌉，高方向块数 `ny` = ⌈该级像素高 ÷ 块像素高⌉；
- 行距 = `nx` × 65536，面距 = `ny` × 行距，该级字节数 = 深度 × 面距；
- 级起点接在前一级之后（`pan_layout.c` 的 `pan_image_layout_init`），层距是各级字节数之和按 64 B 向上取整。

各级的起点、字节数、行距、面距与层距因此都是 64 KiB 的整数倍，第 `(x, y)` 块的起点是"级起点 + y × 行距 + x × 65536"，一块是一段 64 KiB 的连续内存。例：BC1 2048×2048、12 级，第 0 级 4×8 块、行距 0x40000、字节数 0x200000；第 1 级起点 0x200000、2×4 块；第 2 级起点 0x280000、1×2 块；第 3～11 级各 1 块，起点 0x2a0000～0x320000；层距 0x330000。

显式行距（导入时的 `wsi_row_pitch_B`）必须是 65536 的整数倍且不小于 `nx` × 65536，否则拒绝并写原因行。行距、面距与字节数还要放得进描述符的字段（与其余修饰符共用 `MAX_SLICE_STRIDE_B`、`MAX_SIZE_B` 两个上限），超出时拒绝并写原因行。

### 修饰符处理表的判定

处理表项只在 v10 及以后编译（照上游 [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:1034]）。`test_props` 先按 `pan_image.h` 的 `pan_interleaved_64k_check` 拒绝下列图像。第 2～7 条第一次写一行原因（修饰符、格式、尺寸、采样数、`crc`、`standard_sparse_mapping_granularity`、主机拷贝与 WSI 两项用途），同一原因之后不再写。第 1 条不写日志：非稀疏图像选修饰符时逐项试处理表，64K 对它们本来就不用，回"不支持"只是把这一候选滤掉、选择落到下一个修饰符，不是对调用方的拒绝；写日志会使正常路径的每个进程多一行 warning。

| 次序 | 条件 | 依据 |
|---|---|---|
| 1 | 用途不带 `standard_sparse_mapping_granularity`，或没有给用途（`NULL`） | 本驱动的规则，与上游不同，见下一小节 |
| 2 | YUV 格式（`pan_format_is_yuv`） | 上游能力位函数对 YUV 回 0 [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:739] |
| 3 | 纹素块字节数不是 1、2、4、8、16 | 上游拒绝块字节数不是 2 的幂的格式 [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:743]；块宽高表只有这五档 |
| 4 | 多重采样 | 上游能力位不含 `PAN_MOD_FORMAT_CAP_MSAA` [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:747] |
| 5 | `crc` 为真 | 本树 `pan_layout.c` 在每一级后面接一段 CRC 区，其后各级的起点不再是 64 KiB 的整数倍（上游只在第 0 级后面接） |
| 6 | 用途含主机拷贝 | 上游能力位不含 `PAN_MOD_FORMAT_CAP_HOST_COPY` |
| 7 | 用途含 WSI | 上游能力位不含 `PAN_MOD_FORMAT_CAP_WSI` |

通过之后，宽或高小于块像素尺寸的一半时回"非最优"，否则回"最优"（照上游 [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:768]）。

与上游不同：上游的处理表有格式能力位接口（`get_format_caps`），由 `pan_image_test_props` 按能力位统一判；本树的处理表没有这个接口，上面这组条件写成 `pan_interleaved_64k_check` 一个函数，由 64K 的 `test_props` 调用，稀疏驻留的格式查询也调它，查询与建图同一判定。

### 描述符

genxml 的 `Block Format` 与 `Clump Ordering` 两个枚举各有 `Interleaved 64k` = 8（`v10.xml`、`v12.xml`、`v13.xml`，照上游 [参考: ext-src/mesa-main/src/panfrost/genxml/v10.xml:398] [参考: ext-src/mesa-main/src/panfrost/genxml/v10.xml:1202]）。处理表项的四个发射函数照上游写，按本树的入参（`pan_fb_info`、目标号、层号）：

| 发射函数 | 描述符 | 写入的布局字段 |
|---|---|---|
| `pan_texture.c` 的 `pan_tex_emit_interleaved_64k_payload_entry` | 纹理平面（`GENERIC_PLANE`，ASTC 为 `ASTC_2D_PLANE`） | `clump_ordering` = 8；指针、大小、行距、层距与宽高与线性、16×16 交错同一种取法（`get_linear_or_u_tiled_plane_props`） |
| `pan_desc.c` 的 `pan_emit_interleaved_64k_color_attachment` | 颜色目标（`RGB_RENDER_TARGET`） | `writeback_block_format` = 8；基址、行距、面距取该级的布局值 |
| `pan_desc.c` 的 `pan_emit_interleaved_64k_zs_attachment` | 深度目标（`ZS_TARGET`） | `block_format` = 8；基址、行距、面距同上 |
| `pan_desc.c` 的 `pan_emit_interleaved_64k_s_attachment` | 模板目标（`S_TARGET`） | `block_format` = 8；基址、行距、面距同上 |

`decode.c` 按 `PAN_ARCH >= 10` 认这一块格式，渲染目标、深度与模板目标按非 AFBC 的结构解出。

三平面 YUV 的纹理平面（`emit_interleaved_64k_chroma_2p_plane`）照上游写作 `UNREACHABLE`，到不了这里：PanVK 逐平面判修饰符，每个平面的格式是 `R8` 一类，`pan_format_is_yuv` 对它回假，`test_props` 不因 YUV 拒绝；实际的原因是 64K 只给用途带 `standard_sparse_mapping_granularity` 的图像（只有稀疏驻留图像置这一位），而 `panvk_physical_device.c` 的稀疏驻留只收单一 aspect 的格式，多平面格式不报稀疏驻留。
颜色目标不设 YUV 分支，理由相同；单平面的 subsampled YUV 格式由 `test_props` 按 `pan_format_is_yuv` 拒绝。

描述符字段的值在电脑上按打包结构解包核对过（`test-desc-64k.cpp`）；硬件按这些字段寻址的结果由开发板上的 `vkcompute -sparse` 稀疏图像一项与 `d3d12probe -tile` 的读回验证，两项都通过（开发板实测，见 [testing.md](testing.md#验证记录)）。

### 用途位 `standard_sparse_mapping_granularity`

`pan_image.h` 的 `struct pan_image_usage` 带上游的 `standard_sparse_mapping_granularity` 一项，表示图像要按标准稀疏块的粒度映射内存 [参考: ext-src/mesa-main/src/panfrost/lib/pan_image.h:322]。上游 PanVK 对带 `VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT` 的图像置这一位 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_image.c:73]；gallium 从不置这一位。两侧的判定：

- 置位时只收 64K：`pan_image_test_props` 先调 `pan_image_sparse_mapping_refusal_reason`，修饰符不是 64K（16×16 交错、线性、AFBC、AFRC）时回"不支持"，第一次写一行原因（修饰符、格式、尺寸）。依据：上游 `pan_image_test_props` 对置位的用途要求能力位 `PAN_MOD_FORMAT_CAP_SPARSE_MAP`，上游只有 64K 带这一能力位 [参考: ext-src/mesa-main/src/panfrost/lib/pan_image.h:376] [参考: ext-src/mesa-main/src/panfrost/lib/pan_mod.c:753]。本树没有能力位接口，判定按修饰符的值写在 `pan_image_test_props` 这一公共入口，各处理表项的 `test_props` 不重复判。
- 不置位时不收 64K：`pan_interleaved_64k_check` 的第 1 条。与上游不同，上游对非稀疏图像也开放 64K。

不置位时拒绝 64K 的理由：

- 本驱动的 64K 只给稀疏驻留图像。非稀疏图像（含 gallium 的全部资源与 PanVK 的非稀疏图像）的修饰符选择保持原样，不因 64K 排在 16×16 交错之后、线性之前而改选 64K。例如 PanVK 中 16×16 交错被挡掉的非稀疏图像（带传输用途的块压缩图像、可以别名到 YUV 平面的图像）按处理表的次序会先遇到 64K，这条判定使它们照旧落到线性。
- 上游 PanVK 给非稀疏 64K 图像的内存对齐仍是 4096 字节，虚拟地址只在分配不小于 64 KiB 时按 64 KiB 对齐 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_image.c:1087] [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_device_memory.c:171]，块的起点不一定落在 64 KiB 边界上。
- 判定放在 pan lib 一层，gallium 与 PanVK 的非稀疏图像都选不到 64K，不依赖各使用者自己的修饰符规则。

PanVK 的 `get_iusage`（`panvk_image.c`）照上游，对带 `VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT` 的图像置这一位，其余图像（含只带 `SPARSE_BINDING` 的）不置；PanVK 一侧的修饰符规则见"稀疏驻留图像的修饰符规则"一节。

### 修饰符列表与各使用者

64K 在 `pan_format.h` 的 `PAN_SUPPORTED_MODIFIERS` 里排在 16×16 交错之后、线性之前，与上游相同 [参考: ext-src/mesa-main/src/panfrost/lib/pan_format.h:54]。本驱动没有实现 64K 的 WSI 与显式修饰符导出，遍历这张表的几处对外报修饰符或照应用列表选修饰符时跳过它：

| 使用者 | 做法 |
|---|---|
| gallium `pan_screen.c` 查询修饰符 | 跳过，照上游 [参考: ext-src/mesa-main/src/gallium/drivers/panfrost/pan_screen.c:421]；WSI 因此不会用到它 |
| gallium `pan_resource.c` 按应用给的修饰符列表建资源（`panfrost_resource_create_with_modifiers`） | 跳过。不带修饰符建资源时由 `panfrost_best_modifier` 选，它只在 AFRC、AFBC、16×16 交错与线性之间选，不遍历这张表 |
| PanVK `panvk_physical_device.c` 的 DRM 修饰符属性列表 | 跳过 |
| 可共享布局表（`pan_wddm_shared_desc.h`，线性、16×16 交错与 AFBC 0x51） | 不含 64K，64K 的图像不能写成 D3D 共享资源 |

## 稀疏驻留图像的块与 mip 尾

### 稀疏驻留图像的修饰符规则

稀疏驻留图像只用 64 KiB 交错布局（`DRM_FORMAT_MOD_ARM_INTERLEAVED_64K`，见"64 KiB 交错布局"一节）；不带稀疏驻留位的图像不用它。建图选修饰符时按 `PAN_SUPPORTED_MODIFIERS` 的次序、先只取最优再放宽，逐个交 `panvk_image_mod_rules_check` 判，规则交处理表再判的修饰符再交 `pan_image_test_props`（用途带 `standard_sparse_mapping_granularity` 时 pan lib 同样只收 64K）。`panvk_image_mod_rules.h` 的规则：

| 图像 | 规则 | 原因字符串 |
|---|---|---|
| 带 `VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT` | 64K 以外的修饰符（16×16 交错、线性、AFBC、AFRC）一律拒绝 | `a sparse residency image takes only the 64 KiB interleaved modifier` |
| 不带 `VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT`（含只带 `SPARSE_BINDING` 的） | 64K 拒绝 | `the 64 KiB interleaved modifier is used only for sparse residency images` |
| 多平面格式，或可别名到 YUV 平面（`vk_image_can_be_aliased_to_yuv_plane`） | 64K 拒绝，照上游 `panvk_image_can_use_mod` [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_image.c:235] | `a multi-plane format or an image aliasable to a YUV plane does not use the 64 KiB interleaved modifier` |
| 带 `VK_IMAGE_CREATE_SPARSE_BINDING_BIT` | AFBC 拒绝，与格式查询一侧的 `panvk_image_can_use_afbc` 相同 | `a sparse image does not use AFBC` |

- 64K 不受 `BLOCK_TEXEL_VIEW_COMPATIBLE` 限制：64K 的块宽高只按块字节数取，块压缩格式与 vk_meta 拷贝用的同字节数 UINT 视图寻址相同。带传输用途的块压缩图像在建图时仍补 `MUTABLE_FORMAT` 与 `BLOCK_TEXEL_VIEW_COMPATIBLE`（`panvk_image_pre_mod_select_meta_adjustments` 不变），稀疏驻留的这种图像照样选 64K。
- 宽或高不到一块一半的稀疏驻留图像，64K 处理表报"非最优"；第一轮（只取最优）选不到，第二轮放宽后选 64K。
- 处理表拒绝 64K 时（多重采样一类，原因由处理表写出）没有可选的修饰符：`panvk_image_get_mod` 先按线性排出一份布局，供不检查返回值的查询入口读取。`panvk_image_init` 在算完布局之后核对：稀疏驻留图像选出的不是 64K 时（这种情形，以及 `PANVK_DEBUG=linear`）写一次原因行（对象、格式、尺寸、采样数、创建标志、用途与修饰符），`vkCreateImage` 回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`。格式查询对这些组合不报稀疏驻留（见"不报稀疏驻留的组合"），按查询建图的应用走不到这里。
- 与上游不同：上游对非稀疏图像也开放 64K，本驱动不开放，理由见"用途位 `standard_sparse_mapping_granularity`"一节。非稀疏图像的修饰符选择与 64K 加入之前相同：带传输用途的非稀疏块压缩图像仍是线性，非稀疏 `R8G8B8A8_UNORM` 仍是 AFBC 或 16×16 交错，只带 `SPARSE_BINDING` 的图像仍是 16×16 交错或线性。

建图像时布局另加一条约束：层距按块大小 64 KiB 对齐（`panvk_image_init_layouts` 的 `array_align_B`）。64K 的行距本身是 64 KiB 的整数倍，不设 16×16 交错专用的行距对齐（`u_tiled.row_align_B`）。

### 布局与按块绑定

64K 布局里一个标准块正好是一个 64 KiB 的块：块的像素宽高（64K 布局一块的纹素块数乘以格式的压缩块宽高）与 Vulkan 标准块形状相同，块在地址上连续。绑定一块是一段 64 KiB（`panvk_sparse_ops.h` 的 `panvk_sparse_ops_image_block`，公式照上游 `panvk_async_bind.c` 的 `image_to_mem_bind` [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_async_bind.c:273]）：

- 资源偏移 = 层号 × 层距 + 该级起点 + z × 切片距 + 块行号 × 块行距 + 块列号 × 65536，长度 65536；块行号与块列号是块左上角的纹素坐标除以块的像素宽高。
- 内存偏移是这一块在内存里的起点；一个区域绑定按块切开（`panvk_sparse_ops_region_blocks`，次序 z、y、x），内存偏移按 64 KiB 依次递增。mip 边缘不足一块的区域也按整块映射。
- 块的起点不是块宽高的整数倍，或块坐标越过该级的块网格（列数 = ⌈该级像素宽 ÷ 块像素宽⌉，行数同理）时，整批拒绝，原因行写对象、字段（`x`、`y`、`z`）与取值、绑定与块的下标、级、层、块尺寸与块网格。

例：BC1 2048×2048、12 级，第 0 级块 (3,7) 的资源偏移是 7 × 0x40000 + 3 × 0x10000 = 0x1f0000；第 2 级块 (0,1) 是 0x280000 + 0x10000 = 0x290000；第 0 级块 (4,0) 越过 4×8 的块网格，拒绝。`R8G8B8A8_UNORM` 512×512、1 级，纹素 (256,128) 的块 (2,1) 是 1 × 0x40000 + 2 × 0x10000 = 0x60000。

Windows 的页表更新以 4 KiB 为单位，一段的起点与长度必须是 4 KiB 的整数倍（`panvk_sparse_ops_check` 在提交前对每段核对，不合时整批拒绝并写原因行）。64K 布局下各级起点、块行距与层距都是 64 KiB 的整数倍，每段都满足这一核对。内存为空的块按黑洞拆分（见"黑洞与重复映射"一节）。

两条路径都只认 64K：

- Windows（`panvk_sparse.c` 的 `panvk_sparse_bind_after`）：带图像区域的绑定先核对修饰符，不是 64K 时写原因行（`field=modifier`）并拒绝整批。
- 非 Windows（`csf/panvk_vX_bind_queue.c` 的 `panvk_bind_queue_submit_sparse_block_memory_bind`）：上游在这一步断言修饰符是 64K、块尺寸等于一块；本驱动不按断言结束，修饰符不是 64K 或块尺寸不是一块时写一次原因行并返回失败，调用方把队列标成丢失。
- 建图时已拒绝修饰符不是 64K 的稀疏驻留图像（见"稀疏驻留图像的修饰符规则"一节），这两处在正常使用中走不到。

### mip 尾的规则

Vulkan 规范的定义：每层里"the set of mip levels that have a smaller size than the sparse block size in bytes are grouped together into a _mip tail region_" [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:330]；格式属性带 `VK_SPARSE_IMAGE_FORMAT_ALIGNED_MIP_SIZE_BIT` 时，"any mip level which has dimensions that are not integer multiples of the corresponding dimensions of the sparse image block, and all subsequent mip levels, are also included in the mip tail region" [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:334]。这一位只能在物理设备报 `residencyAlignedMipSize` 时返回 [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:827]。mip 尾按不透明区间绑定，大小是块大小的整数倍 [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:345]；不透明绑定的 `resourceOffset` 必须是图像内存需求 `alignment` 的整数倍 [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:1462]。

本驱动的做法（`panvk_sparse_ops.h` 的 `panvk_sparse_ops_mip_tail`，由 `panvk_GetImageSparseMemoryRequirements2` 调用）：

- 各格式的稀疏属性都带 `VK_SPARSE_IMAGE_FORMAT_ALIGNED_MIP_SIZE_BIT`，物理设备报 `sparseResidencyAlignedMipSize` 为真。
- 起点（`imageMipTailFirstLod`）是第一个宽或高不是块形状（`imageGranularity`）整数倍的级；比块小的级必然不是整数倍，因此同时满足"比块小的级进尾"。
- 有 mip 尾时，`imageMipTailOffset` 是起点级的偏移，`imageMipTailSize` 是层距减去该偏移，`imageMipTailStride` 是层距（层距按 64 KiB 对齐，偏移与大小因此是块的整数倍）；不报 `VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT`，每层一个 mip 尾。
- 没有 mip 尾（各级都是块形状的整数倍）时，`imageMipTailFirstLod` 等于级数，另三项为 0，与 RADV 的报法相同 [参考: ext-src/mesa-main/src/amd/vulkan/radv_formats.c:1508] [参考: ext-src/mesa-main/src/amd/vulkan/radv_formats.c:1521]。

例（读数由脚本按 64K 布局规则计算，主机单测逐项核对）：

| 图像 | 起点 | 偏移 | 大小 | 步长 |
|---|---|---|---|---|
| BC1 2048×2048、12 级（第 3 级 256×256 起） | 3 | 0x2a0000 | 0x90000（9 块） | 0x330000 |
| `R8G8B8A8_UNORM` 512×512、1 级（开发板 `vkcompute -sparse` 的图像） | 1 | 0 | 0 | 0 |
| `R8G8B8A8_UNORM` 1024×1024、11 级（第 4 级 64×64 起） | 4 | 85 × 0x10000 | 7 × 0x10000 | 0x5c0000 |
| `R8G8B8A8_UNORM` 512×512、3 级、2 层 | 3 | 0 | 0 | 0 |
| `R8G8B8A8_UNORM` 200×200、1 级（不是 128 的整数倍，整幅进尾） | 0 | 0 | 0x40000 | 0x40000 |

起点与 D3D12 平铺层级 1 的打包起点（第一个有一边不是块尺寸整数倍的级）相同，D3D12 一侧按它换算块号空间。

与上游不同：上游把"最后一个起点按 64 KiB 对齐的级"当作 mip 尾的第一级，且 64K 下不报 `ALIGNED_MIP_SIZE` [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_image.c:1272]。64K 布局下每级起点都按 64 KiB 对齐，尾因此总是最后一级：单级的图像整幅成为 mip 尾，应用无法做区域绑定；多级图像中比块小的级（例如 BC1 2048×2048 的第 3～10 级）不进尾，与规范"比块小的级进尾"不符。本驱动照规范的定义算。

### 不报稀疏驻留的组合

稀疏驻留的格式查询按建图选 64K 的同一组条件判（`panvk_physical_device.c` 的 `sparse_residency_layout_refusal`），查询回答支持的组合建图一定选得出 64K。不支持时图像格式查询回 `VK_ERROR_FORMAT_NOT_SUPPORTED`、稀疏格式查询不返回属性，并按原因各写一次原因行（查询名、格式、创建标志、用途、采样数与原因），同一原因之后不再写：

| 次序 | 组合 | 依据 |
|---|---|---|
| 1 | 带 `VK_IMAGE_CREATE_ALIAS_BIT`，且格式能别名到 YUV 平面（`vk_image_can_be_aliased_to_yuv_plane`：1、2、4 字节的非深度、非 alpha、1×1 纹素块格式） | 修饰符规则对这种图像拒绝 64K |
| 2 | YUV 格式 | `pan_interleaved_64k_check`（64K 处理表项的 `test_props` 调同一个函数） |
| 3 | 块字节数不是 1、2、4、8、16 | 同上 |
| 4 | 多重采样 | 同上。图像格式查询不带采样数，按单采样判；稀疏格式查询按它的 `samples` 判 |
| 5 | 用途含 `HOST_TRANSFER` | 同上；稀疏绑定一侧也先拒绝这一用途 |

调用 `pan_interleaved_64k_check` 时用途置 `standard_sparse_mapping_granularity`（与 `get_iusage` 对稀疏驻留图像置的相同），WSI 与 CRC 取假（稀疏图像不是 WSI 图像，PanVK 不用 CRC）。`BLOCK_TEXEL_VIEW_COMPATIBLE` 不限制 64K，带传输用途的块压缩格式照样报稀疏驻留。开发板实测的组合 `format=133`（`VK_FORMAT_BC1_RGBA_UNORM_BLOCK`）、`flags=0x3`、`usage=0x7` 因此报稀疏驻留，块形状 512×256×1，带 `VK_SPARSE_IMAGE_FORMAT_ALIGNED_MIP_SIZE_BIT`。

格式查询没有挡住、建图时仍选不到 64K 的情形只剩 `PANVK_DEBUG=linear`（调试开关），这时 `vkCreateImage` 按"稀疏驻留图像的修饰符规则"一节写原因并拒绝。

## 设备稀疏上下文

页表更新回调必须提供一个渲染上下文与它的监视栅栏。建立稀疏对象时没有可用的队列（应用可以只建一条绑定队列），绑定队列本身也不是 GPU 队列，因此本驱动在第一次需要时建专用的内核上下文。每个逻辑设备有两个，结构相同、互不共用：

| 名称 | 字段 | 用途 | 上面排的工作 |
|---|---|---|---|
| 设备稀疏上下文 | `sparse_mem.ctx` | 只给绑定队列（`vkQueueBindSparse`）用 | 应用等待信号量的 GPU 等待、稀疏栅栏的 GPU 信号、只排队的页表更新与它们完成点的 GPU 等待、信号对象的 GPU 信号（见"vkQueueBindSparse 的排程"） |
| 建对象上下文 | `sparse_mem.create_ctx` | 没有调用方提供同步点的页表更新：建稀疏驻留对象时的黑洞映射（`panvk_sparse_map_blackhole_segment`），以及 `after` 为空时的 `panvk_sparse_update` 与两个绑定入口 | 只有缺省模式的页表更新，没有 GPU 等待 |

每个上下文的各项：

| 项 | 取值 |
|---|---|
| 上下文 | `pan_wddm_kmod_group_create`，一条队列，命令环 4 KiB，优先级取中档，计算与片元的核掩码、核数取物理设备报出的值，分块一份 |
| 监视栅栏 | `pan_wddm_fence_create`，初值 0 |
| 当前点 | 排在这块栅栏上的工作让它到达的最高值，初值 0。设备稀疏上下文的值来自页表更新的完成点与绑定队列在这个上下文上 GPU 信号的点；建对象上下文的值只来自页表更新的完成点 |
| 保护 | 各自的 `lock`（`sparse_mem.ctx.lock`、`sparse_mem.create_ctx.lock`）。设备由 `vk_zalloc` 清零，锁的零值即初始状态 |
| 建立 | 第一次用到时建，两个分别建。建成之后不重试。失败时已建的部分先拆掉，返回码按"失败"一节；内存不足不缓存，"已建"标志保持为假，下一次用到时重建；其余错误码缓存在该上下文的 `error`，此后每次用到它都返回同一错误码 |

建对象上下文的用法：没有调用方提供同步点时，持它的锁，取当前点为 `fence_value`，调 `pan_kmod_vm_update_va`（缺省模式，CPU 等到完成点），成功后把当前点改为交回的完成点，再放锁。失败时把这个上下文标成不可用：错误码缓存在该上下文的 `update_error`（设备已移除为 `VK_ERROR_DEVICE_LOST`，其余为 `VK_ERROR_OUT_OF_DEVICE_MEMORY`），写一行原因（上下文名、当前点、kmod 返回码，只写第一次），此后没有同步点的调用（含没有操作的）直接返回同一错误码，不再排更新。原因：缺省模式下 `pan_kmod_vm_update_va` 返回 -1 时不写完成点（`pan_wddm_kmod.c` 的 `wddm_vm_update_va`），无法得知前面已排出的块把栅栏推到了哪一点。例如已排出一块、最后的 CPU 等待失败时，栅栏到达当前点加一而当前点没有变；若继续使用，下一次更新以这个当前点为 `FenceValue`、CPU 等当前点加一，这个等待会被已有的信号满足，函数在映射完成前返回。这类失败多为设备已移除。标成不可用的上下文仍持有组与栅栏，`panvk_sparse_device_cleanup` 仍然先等当前点、再拆掉它们。没有操作（`count` 为 0）且没有同步点时，持锁读它的当前点作完成点，没建过时为 0。有调用方提供同步点时原样传下，两个上下文都不访问，也不持它们的锁。

设备稀疏上下文的用法：绑定队列经 `panvk_sparse_ctx_acquire` 持它的锁取上下文、栅栏与当前点，排完一次提交后经 `panvk_sparse_ctx_release` 交回新的当前点并放锁（见"vkQueueBindSparse 的排程"）。持锁期间只排队、不在 CPU 上等 GPU。

分开两个上下文的原因：

- 设备稀疏上下文上排着应用等待信号量的 GPU 等待。时间线信号量允许先提交等待、后提交或由主机发出信号："wait-before-signal behavior is well-defined and applications can: submit work via fname:vkQueueSubmit defining a timeline semaphore wait operation before submitting a corresponding semaphore signal operation" [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:3108-3112]。这类等待可以持续任意长。
- 建对象时的黑洞映射要在 `vkCreateBuffer`、`vkCreateImage` 返回前完成（缺省模式，CPU 等完成点）。若排在设备稀疏上下文的当前点之后，栅栏要等前面的等待满足、绑定队列信号之后才到达它，建对象就要等到应用的信号量信号；持锁时还会挡住别的线程的 `vkQueueBindSparse`。应用若在同一线程上先建对象、后信号，这一等待不会结束。
- 绑定是队列操作："fname:vkQueueBindSparse is a queue submission command" [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:1730-1732]；队列操作与宿主之间没有隐含的次序："There are no implicit ordering constraints between queue operations on different queues, or between queues and the host" [参考: ext-src/vulkan-docs/chapters/fundamentals.adoc:109-110]。建对象是宿主命令，规范没有让它排在绑定队列的等待之后。
- 页表更新"are executed on a paging context, dedicated to the rendering context specified" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:53]。分页操作"needs to be queued behind a graphics processing unit (GPU) wait that will be signaled by a specific rendering context" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:21]，系统为此给每个上下文另建一个分页伴随上下文："we're introducing the notion of a per-context paging companion context" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:25]。两个渲染上下文各有自己的分页上下文，建对象上下文上的更新不排在设备稀疏上下文上仍在等待的更新之后。

锁的次序：两把锁从不同时持有。绑定队列持设备稀疏上下文的锁期间调 `panvk_sparse_bind_after` 时总是给同步点，不取建对象上下文的锁；建对象路径只取建对象上下文的锁，不取设备稀疏上下文的锁；销毁时依次各持各的锁。

建对象上下文持锁期间的 CPU 等待只等这批更新本身由分页上下文执行完；并发建稀疏驻留对象的线程在这把锁上依次进行。

### 哪类设备没有设备稀疏上下文

页表更新由调用方排序的设备没有设备稀疏上下文，也没有建对象上下文：物理设备的 kmod 设备由 D3D12 前端交入（`kmod.preset`），且建在 D3D12 的回调传输上（`pan_wddm_kmod_dev_xport_kind` 回 `PAN_WDDM_KMOD_XPORT_D3D12`）。判定是 `panvk_sparse_caller_orders_updates`。

- 原因：这条传输只在 D3D12 命令队列的区段内建得出上下文，区段外回 `STATUS_INVALID_PARAMETER`（见 [D3D12 传输的设计](../../../d3d12/backend/transport/design.md)）。建保留资源的 `pfnCreateHeapAndResource` 不带队列 [SDK: if_re WDK um/d3d12umddi.h:13438-13441]，应用可以在建任何队列之前建保留资源。设备自己因此没有可用的排序上下文。
- 这类设备上，没有同步点、且有操作的 `panvk_sparse_update` 直接拒绝（`VK_ERROR_UNKNOWN`），不尝试建建对象上下文，也不建黑洞；原因行指明调用方没有给同步点。建对象时不映射黑洞（`panvk_sparse_ops_create_map` 回"留给调用方"），因此不走到这一步。`panvk_sparse_ctx_acquire` 同样拒绝，`vkQueueBindSparse` 因此在这台设备上失败；D3D12 前端按 0 个队列建逻辑设备，不建绑定队列，它的绑定都带自己队列的同步点。两个上下文在这类设备上都不会建立，逻辑设备销毁时也就没有要拆的。
- 前提：调用方在 GPU 首次访问稀疏对象之前绑定整段。D3D12 前端建保留资源时把整份资源绑到零页。段在绑定之前是 `NO_ACCESS` 预留，GPU 访问会页错误。规范只规定未映射块被访问时的结果（"The initial contents of the page table are NULL for all entries." [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:4841]），不要求驱动在建立时写页表。
- 编译设备（D3D12 前端的离线编译）同样由 D3D12 前端交入，但建在离线传输上。离线传输随时能建上下文，编译设备因此在第一次用到时建这两个上下文。Vulkan 程序的设备建在 KMT 传输上，同样在第一次用到时建。
- 判据只用物理设备上已定的两项，不按对象区分：建对象的参数里没有能合法携带"由谁排序"的字段，自造 `pNext` 结构属于私有扩展。
- 与上游的不同：上游在建立时同步映射黑洞 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_buffer.c:122]，没有"建对象时没有任何排序上下文"的设备。vkd3d-proton 也不在建立时显式初始化页表，"the consensus is that sparse page tables should be initialized to 'unbound' by driver" [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3590]；需要显式初始化时排在内部队列上，并让其它队列此后的提交等它 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3800]。本驱动把这一步交给 D3D12 前端。

逻辑设备销毁时（`panvk_sparse_device_cleanup`）先拆设备稀疏上下文，再拆建对象上下文。每个建过的上下文先 CPU 等它的当前点（上限 10 秒），再拆栅栏、拆上下文。这一步排在放黑洞与拆 VM 之前：页表更新排在这两个上下文上，拆掉之后没有更新；应用的内存对象已先于设备释放，页表也不指向它们。Vulkan 要求销毁设备之前队列上的工作都已完成，正常情况下这一等待立即返回；上限用于设备已移除或应用没有等完队列的情形。建对象上下文上的映射都在建对象返回前完成，它的等待总是立即返回。

代价：每个用到稀疏的设备最多多两个不提交命令的内核上下文（只建稀疏驻留对象、不提交绑定的设备只建建对象上下文；只用绑定队列、不建驻留对象的设备只建设备稀疏上下文）。

## vkQueueBindSparse 的排程

`vkQueueBindSparse` 是队列提交命令，每个 `VkBindSparseInfo` 是一批："Batches begin execution in the order they appear in pname:pBindInfo, but may: complete out of order." [参考: ext-src/vulkan-docs/chapters/sparsemem.adoc:1733]。运行时把每批换成一次 `vk_queue_submit`（前一批没有信号、后一批没有等待时合成一次），交给 `csf/panvk_vX_bind_queue.c` 的提交入口。Windows 上一次提交的等待、页表更新与信号全部排在设备稀疏上下文上，提交线程不在 CPU 上等。次序由 `panvk_sparse_ops.h` 的 `panvk_sparse_queue_run` 决定：

1. 有等待信号量时，在稀疏上下文上 GPU 等全部等待对象（`vk_wddm_sync_gpu_wait`，一次调用带全部对象）。
2. 有等待信号量且有要绑定的对象时，在同一上下文上 GPU 信号稀疏上下文自己的栅栏到下一个点 N（当前点加一）。
3. 每个 `VkSparseBufferMemoryBindInfo`、`VkSparseImageOpaqueMemoryBindInfo`、`VkSparseImageMemoryBindInfo` 各组成一个 `panvk_sparse_bind_batch`，按这个次序调 `panvk_sparse_bind_after`，同步点是（稀疏上下文，它的栅栏，当前点），带 `PANVK_SPARSE_BIND_QUEUED`：页表更新只排队（`Flags.DoNotWait` 为 0、不在 CPU 上等），排出之后在同一上下文上 GPU 等栅栏到达完成点 D。下一个对象以 D 为同步点。
4. 有信号对象时，在同一上下文上逐个 GPU 信号（`vk_wddm_sync_gpu_signal`）。栅栏的目标值在信号时按奇偶编码计算（`vk_wddm_fence_parity_signal`）；规范保证发信号时栅栏未发信号且没有排队的信号。

理由：

- 第 2 步：页表更新由分页上下文执行，只排在同步点的栅栏到达 `FenceValue` 之后："executed on the GPU only after the associated rendering context signaled **FenceValue** for the specified monitored fence object" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:53]。渲染上下文里的 GPU 等待挡不住分页上下文。等待之后先信号一个点、页表更新以它为 `FenceValue`，页表更新才排在等待之后。没有页表更新时不需要这个点。D3D12 一侧的队列间 GPU 等待（`d3d12_panvk_queue_gpu_wait_queue`）同样先等、再信号自己的时间线。
- 第 3 步之后的 GPU 等待接住了原先"发信号前 CPU 等分页点"的用途：信号量在 D 之后才被 GPU 信号，在 GPU 侧先提交、等这些信号量的计算队列（PanVK 是原生时间线加立即提交）看到信号时，页表更新已经执行完。
- 信号与栅栏的范围："Fence signal operations that are defined by ... flink:vkQueueBindSparse additionally include in the first synchronization scope any semaphore and fence signal operations that occur earlier in signal operation order" [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:2790-2796]。同一上下文按排入的次序执行，每批都以完成点的 GPU 等待结束；后排入的信号（含 `vkQueueWaitIdle` 发的信号）因此都在此前全部批次之后。各批因此按提交次序完成，比规范要求的更严。
- 上游 Linux 把等待挂在第一个 `VM_BIND` 操作上、信号挂在最后一个上，以异步模式交给内核，提交线程不等 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_async_bind.c:127-139]。这里的四步是同一次序在 WDDM 上的写法。

只有信号、没有等待与绑定的提交（`vkQueueWaitIdle`、只带栅栏的 `vkQueueBindSparse`），在设备稀疏上下文从未建立时直接在 CPU 上发信号：那时上下文上没有任何工作，不为这次信号建内核上下文。建过之后照第 4 步在上下文上 GPU 信号。

等待与信号对象都必须是 `vk_wddm_sync`。到提交入口时运行时已把二值信号量换成底层时间线与点、把 `vk_sync_dummy` 的等待去掉（`vk_queue_submit_final` 调 `vk_sync_wait_unwrap` 与 `vk_sync_signal_unwrap`），物理设备登记的类型只有 `vk_wddm_sync` 时间线、栅栏类型与二值包装，因此其它类型不会出现。出现时入口写一行原因（下标、类型名、特征）并按失败返回，一个操作都不排。

失败时已排出的部分不回滚（与 D3D12 一侧相同），写一行原因（失败的一步、对象、点、上下文、栅栏、当前点、返回码），队列标成丢失。当前点仍推进到已排出部分让栅栏到达的值，此后的信号从它加一。

## 供 D3D12 调用的两个入口

两个入口仅使用 PanVK 与 kmod 的类型，签名与语义见 [reference.md](reference.md)。要点：

- 一次调用仅含一个对象（缓冲与图像恰好一个非空）。同一个对象的绑定由调用方串行化；不同对象可以在不同线程上调用。
- 同步点为空时用建对象上下文；不为空时原样用调用方提供的上下文、栅栏与值。
- 成功时交回完成点。`flags` 为 0 时函数返回时 CPU 已看到栅栏到达完成点；置 `PANVK_SPARSE_BIND_QUEUED` 时 CPU 没有等，完成点由同步点上下文里的 GPU 等待接住（见"两种排序方式"）。D3D12 一侧给了队列的绑定一律置这一位。
- 调用方此后在这块栅栏上的信号值必须从完成点加一。D3D12 一侧要在自己的队列上把下一个信号点设为这个值，否则等它的一方看不到这批更新完成。
- 调用方在稀疏对象销毁之前，必须已经等到最后一次绑定的完成点（置 `QUEUED` 或 `DO_NOT_WAIT` 时入口没有等，由调用方在销毁路径上等）以及用到这个对象的提交完成。`vkDestroyBuffer` 与 `vkDestroyImage` 不等。

`panvk_sparse_bind_repeat_after` 把整个段重复映射到一块内存的 `[memory_offset, memory_offset + range)`，分配范围长度取 `range`。用途是 D3D12 建保留资源时把整份资源绑到零页：`range` 是 64 KiB 的整数倍且整除段长。内存为 `VK_NULL_HANDLE` 时拒绝，这条路径没有黑洞的意义。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每个稀疏对象一段自己的预留，不从设备地址堆取地址 | 设备的地址堆建在一段整窗预留里、已有普通分配的显式映射，在这样一段里做页表更新没有依据；稀疏对象只承载数据，不受混合着色器与 WLS 的 4 GiB 窗约束 | 从设备地址堆取地址 | DDI 页表更新要求目的区间属于一次预留 |
| 内存为空的绑定映到 2 MiB 黑洞 BO，按重复映射填满段 | 未绑定的块读到确定的字节，与上游 Linux 的实现相同；黑洞取 VM 页大小位图里不超过 2 MiB 的最大页 | 留不可访问态：未驻留块读到页错误 | DDI 的重复映射说明；`panvk_sparse.c` |
| 建对象时映黑洞由 CPU 等到完成点，绑定队列用 `PANVK_SPARSE_BIND_QUEUED` 让 GPU 等待接住 | 建对象时没有调用方能接住完成点；绑定路径要让此后进入该上下文的工作都排在页表更新之后 | 全部在 CPU 上等：绑定队列的提交被阻塞；全交给调用方：建对象路径没有同步点 | `panvk_sparse_update` |
| 完成点由同步点上下文的 GPU 等待接住 | WDDM 的页表更新只把同步点栅栏信号到 `FenceValue`+1，没有"完成后信号任意同步对象"的参数 | 用内核同步对象接住（上游 Linux 的 `VM_BIND` 异步模式） | DDI 页表更新文档 |
| `sparseAddressSpaceSize` 仍报整窗 4 GiB | 这一项是应用可用的保守上限，不是本模块实际预留的总量 | 按实际预留总量报：与上游报告不一致 | `panvk_vX_physical_device.c` |

## 失败

| 位置 | 返回码 | 日志 |
|---|---|---|
| 入口参数不合（`out_done` 为空、两个对象都传入或都不传、对象未置稀疏绑定位、缓冲含图像区域、图像不是二维、图像区域不是驻留图像） | `VK_ERROR_UNKNOWN` | 一行原因，写对象、字段与取值，整批不提交 |
| 绑定含 `VK_SPARSE_MEMORY_BIND_METADATA_BIT` | `VK_ERROR_UNKNOWN` | 一行原因；驱动不报元数据方面 |
| 换算出的段没通过 4 KiB 对齐或越界核对 | `VK_ERROR_UNKNOWN` | 写对象、绑定下标、段下标、字段与取值，整批不提交 |
| 操作数组或块数组分不出主机内存 | `VK_ERROR_OUT_OF_HOST_MEMORY` | 写对象、字段与操作数 |
| 黑洞 BO 无法创建 | 建它时记下的错误码 | 一行原因 |
| 页表更新失败 | 设备已移除时 `VK_ERROR_DEVICE_LOST`，其余 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | kmod 写段、操作下标、字段与取值、状态码；本模块补一行对象、绑定下标与操作数 |
| 段预留失败 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` | kmod 写预留或分配失败的原因；本模块补对象种类与段长 |
| 设备稀疏上下文或建对象上下文无法创建 | 内核设备已移除或 `ret` 为 `-ENODEV`：`VK_ERROR_DEVICE_LOST`（逻辑设备标成丢失），缓存；`ret` 为 `-ENOMEM`：`VK_ERROR_OUT_OF_DEVICE_MEMORY`，不缓存，下一次重建；其余（`-EACCES`、`-1` 与约定以外的值）：`VK_ERROR_UNKNOWN`，缓存。判定是 `panvk_sparse_ops_ctx_fail` | 写哪个上下文（`bind queue` 或 `object creation`）、建组或建栅栏、`ret`、是否已移除、交回的 `VkResult`、缓存还是重建；NTSTATUS 在它前一行的 kmod 日志里。每个上下文的每一步的每种 `ret` 只写第一次；缓存的错误码此后直接返回，不再写 |
| 页表更新由调用方排序的设备上，没有同步点的更新 | `VK_ERROR_UNKNOWN` | 写段、`field=after value=NULL` 与操作数；不建上下文 |
| 置 `PANVK_SPARSE_BIND_QUEUED` 而同步点为空，或与 `DO_NOT_WAIT` 同时置位 | `VK_ERROR_UNKNOWN` | 写段、字段（`after` 或 `flags`）、取值、`flags` 与操作数；不提交 |
| 置 `PANVK_SPARSE_BIND_QUEUED` 时页表更新已排出、GPU 等待发不出去 | 设备已移除时 `VK_ERROR_DEVICE_LOST`，其余 `VK_ERROR_OUT_OF_DEVICE_MEMORY`；`*out_done` 仍是完成点 | 写上下文、栅栏、完成点、返回码、段与操作数 |
| 置 `PANVK_SPARSE_BIND_QUEUED` 时 kmod 中途一块回错、前面的块已排出 | 同"页表更新失败"；已对已排出部分的完成点发 GPU 等待，`*out_done` 是这个点 | 同"页表更新失败"；GPU 等待发不出去时另写上下文、栅栏、完成点与返回码 |

绑定队列另有三种失败，原因行见 [reference.md](reference.md)：等待或信号对象不是 `vk_wddm_sync`（`VK_ERROR_UNKNOWN`，一个操作都不排）；设备稀疏上下文取不到（建立失败的返回码同上表；页表更新由调用方排序的设备上 `VK_ERROR_UNKNOWN`）；排程中的一步失败（GPU 等待、稀疏栅栏的信号、页表更新或信号对象的信号；原语回 `-ENODEV` 时 `VK_ERROR_DEVICE_LOST`，页表更新按上表，其余 `VK_ERROR_UNKNOWN`）。三种都把队列标成丢失，`vkQueueBindSparse` 返回 `VK_ERROR_DEVICE_LOST`。

页表更新失败时同一次调用里已完成的块不回滚，调用方按失败处理整个对象：`vkQueueBindSparse` 把队列标成丢失，D3D12 一侧按设备移除处理。原因：已完成的块留在页表里，回滚需要另一批更新，而失败本身可能说明设备已不可用。

同一原因只写第一次，此后只计数。绑定的调用可能每秒上千次，每条都写会把日志占满。

## 开关

`RK_VK_SPARSE` 只决定稀疏三项与绑定队列族报不报，不改变已建对象的行为。Windows 上按以下次序判定：

| 次序 | 条件 | 结果 |
|---|---|---|
| 1 | 架构小于 10 | 不报，原因 `v<架构号> is below v10` |
| 2 | `RK_VK_SPARSE` 为 `0` | 不报，原因 `RK_VK_SPARSE=0` |
| 3 | 传输层没有 `reserve_gpu_virtual_address` 入口 | 不报，原因写传输层没有预留入口 |
| 4 | 页表更新由调用方排序（见"哪类设备没有设备稀疏上下文"） | 报 `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D`，原因写页表更新由调用方带同步点排序、`vkQueueBindSparse` 没有设备稀疏上下文 |
| 5 | 其余 | 报同上三项，原因写页表更新排在设备稀疏上下文上（第一次用到时建） |

- 环境变量不设、或取 `0` 以外的值时按条件报出。读法与其它 `RK_VK_*` 开关相同，用 `os_get_option`。判定是 `panvk_sparse_ops_report`。
- 原因行在物理设备初始化处写一次，并写设备名与原因；报出时原因写在 `advertised (v<架构号>)` 之后。
- 第 4 条照样报出：这类设备上 D3D12 前端的建立与绑定都带同步点，稀疏缓冲与二维驻留图像都能用；按"设备稀疏上下文能否建成"回答会使 D3D12 的平铺资源层级降为 0。绑定队列族照旧报出。
- 第 3 条的理由：稀疏对象每段都要一段预留，没有预留入口就无法创建段，也就做不了页表更新。回调传输在运行时没有提供 `pfnReserveGpuVirtualAddressCb` 时表项仍非空，由入口自身返回"入口缺失"；因此在 Windows 上这一条通常为真，失败要在建预留时按日志追查。
- 只报这三项：三维、多重采样、`sparseResidencyAliased`、`residencyNonResidentStrict` 与 `sparseAddressSpaceSize` 不变。

非 Windows 平台仍按上游的"架构不小于 10 就报"，不进这段判定。
