# zink 导出 GL 对象的设计

本文件写一次导出的全过程、判定次序、为什么导出时改为线性布局、换后备对象的做法、专用分配、NT 句柄仅取一次、与上游 Linux 一支的不同、提交时的处理，以及已知限制与设计选择。职责与代码位置见 [README.md](README.md)。

## 一次导出的全过程

1. OpenCL 调 `wglMesaGLInteropExportObject`（WGL 前端 `stw_ext_interop.c`），前端转给 `st_interop_export_object`。
2. `st_interop_export_object` 持共享组的锁 `ctx->Shared->Mutex`，按 GL 对象找到 pipe 资源，以句柄类型 `WINSYS_HANDLE_TYPE_FD` 调 `pipe_screen::resource_get_handle`。`winsys_handle.h` 把 `WINSYS_HANDLE_TYPE_WIN32_HANDLE` 定义为 `WINSYS_HANDLE_TYPE_FD` 的别名，取值都是 2；这个别名在所有平台上都有定义，不只在 Windows 上。
3. zink 的 `zink_resource_get_handle` 在 Windows 上直接转给 `win32_get_handle`。缓冲先关闭 threaded context 的 CPU 存储（`tc_buffer_disable_cpu_storage`），与其他平台相同。
4. `win32_get_handle` 把资源状态抄进 `struct zink_w32x_res`，交 `zink_w32x_decide` 判定，得到三种结果之一：拒绝、直接导出、先换后备对象再导出。
5. 拒绝时写原因，返回假；`st_interop` 返回 `MESA_GLINTEROP_OUT_OF_HOST_MEMORY`。
6. 需要换后备对象时，按[换成可导出的线性后备对象](#换成可导出的线性后备对象)一节换掉，内容复制到新对象。
7. 后备对象上还没有留存的 NT 句柄时，调一次 `vkGetMemoryWin32HandleKHR`（`OPAQUE_WIN32`），把句柄留在对象上。
8. 计算布局：图像取层 0、级 0 的行距与偏移，并核对行距；缓冲取后备对象的偏移。
9. 以 `DuplicateHandle` 复制留存的句柄，副本写进 `winsys_handle::handle`，同时写修饰符、偏移与行距。
10. `st_interop` 在 `out->version >= 2` 时交出 `modifier` 与 `stride`；缓冲的 `whandle.offset` 加进 `buf_offset`。

第 8 步在第 9 步之前：布局核对失败时还没有产生副本，没有要关闭的句柄。

## 判定次序

判定由 `zink_export_win32.h` 的纯函数 `zink_w32x_decide` 完成。前一条拒绝时不再看后面。

| # | 条件 | 结果 | 理由 |
|---|---|---|---|
| 1 | 句柄类型不是 `WINSYS_HANDLE_TYPE_WIN32_HANDLE`（2） | 拒绝，`handle_type` | 导出仅交 NT 句柄，`mesa_glinterop.h` 仅收这一种 |
| 2 | 窗口系统图像（后备对象带显示目标） | 拒绝，`display_target` | 内存归窗口系统所有，不能换后备对象 |
| 3 | 导入来的对象（建时携带 `winsys_handle`，含内存对象导入与 `resource_from_handle`） | 拒绝，`imported` | 换后备对象会断开与导入内存的联系；PanVK 也不把导入的内存再导出 |
| 4 | 用户内存（`resource_from_user_memory`） | 拒绝，`user_memory` | 内存归调用方所有，不能换后备对象，也不能导出 |
| 5 | 稀疏资源（`PIPE_RESOURCE_FLAG_SPARSE`） | 拒绝，`sparse` | 没有一整块可以导出的内存 |
| 6 | 图像的格式有多个平面，或后备对象是辅助平面 | 拒绝，`multi_plane` | 导出接口仅交一个平面的布局 |
| 7 | 图像的 `nr_samples` 大于 1（0 与 1 都是单采样） | 拒绝，`multisample` | Vulkan 的线性图像仅能单采样 |
| 8 | 后备对象已可导出，且是缓冲或线性图像 | 直接导出 | — |
| 9 | 后备对象已可导出，但图像不是线性 | 拒绝，`optimal_exportable` | 非线性图像取不到行距，导入方推不出布局 |
| 10 | 其余 | 先换成可导出的线性后备对象，再导出 | GL 对象的常态：按 `OPTIMAL` 建、内存不带导出类型 |

- 缓冲没有平面与采样数，第 6、7 两条仅看图像。
- 第 9 条的对象例如 Windows 上带 `ZINK_BIND_VIDEO`、没有 `winsys_handle` 的资源：这类资源按 `OPAQUE_WIN32` 建成可导出，但图像按 `OPTIMAL` 建。
- 第 3 条用 `struct zink_resource_object` 的 `imported` 字段，不用 `immutable_handle`：`immutable_handle` 仅在 `resource_from_handle` 置位，内存对象导入不置位；帧缓冲路径还按它选临时附件，改它的含义会改变渲染路径。`imported` 与 `from_user_mem` 在所有平台上置值，仅 Windows 一支读取。

## 为什么导出时改为线性布局

- 当图像按 `VK_IMAGE_TILING_OPTIMAL` 建时，Vulkan 驱动不报告行距（`vkGetImageSubresourceLayout` 仅对 `LINEAR` 与 `DRM_FORMAT_MODIFIER_EXT` 图像有效）[参考: ext-src/vulkan-docs/chapters/resources.adoc:5193-5196]。
- `OPAQUE_WIN32` 句柄的规范语义仅保证同一驱动、同样的建图参数能导入。导入方是 gallium panfrost，不是 Vulkan 驱动，只能按修饰符与行距推出布局。
- 线性布局由 `pan_mod_linear_init_slice_layout`（mesa `src/panfrost/lib/pan_mod.c`）唯一确定，PanVK 与 gallium panfrost 使用同一份布局库。
- 因此，没有建成可导出的图像在导出时换成线性的可导出后备对象，报告 `DRM_FORMAT_MOD_LINEAR`（0）与 Vulkan 驱动给出的行距。上游 zink 的 Linux 一支在同一处同样改为线性：资源没有修饰符时，`add_resource_bind` 仅给 `DRM_FORMAT_MOD_LINEAR`。
- 代价：导出过的图像此后都是线性布局，采样与渲染慢于 u-interleaved 与 AFBC。

被否决的做法：导出真实的修饰符。zink 在 Windows 上为导出改用 `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT`，报告 `vkGetImageDrmFormatModifierPropertiesEXT` 的修饰符。不采用的原因：

- zink 在 Windows 上把 `DRM_FORMAT_MOD_INVALID` 与 `DRM_FORMAT_MOD_LINEAR` 都定义成 0。要报告真实修饰符，须先改正这两个常量，这会影响 zink 在 Windows 上的全部导入判断。
- 导入侧要对 PanVK 会选的每一种 AFBC 变体与 u-interleaved 计算出与 PanVK 逐字节相同的布局。计算错误时数据静默错位，没有任何报错。
- 采用的前提：两个前端共用的 WDDM 共享布局函数覆盖 PanVK 会选的全部修饰符，OpenCL 的导入侧接受这些修饰符，且开发板上实测线性布局的性能不够用。

## 换成可导出的线性后备对象

`win32_get_handle` 判定为"先换后备对象"时，由 `win32_export_make_exportable` 执行，与上游 Linux 一支使用同一个 `add_resource_bind`：

1. 资源的 `bind` 已含 `ZINK_BIND_DMABUF` 而后备对象仍不可导出时，直接按 `no_linear_backing` 拒绝，字段写 `bind=… exportable=0`。这种状态说明此前已换过一次、结果不可导出。再换一次时 `add_resource_bind` 的断言失败（新加的绑定位必须原先未设），发布构建则每次导出都重建一次后备对象且结果相同。
2. flush 调用方的上下文。threaded context 里可能有尚未交给 zink 的写入，zink 的批次也可能尚未提交。先 flush，复制上下文中从旧对象复制内容的命令才排在这些写入之后（同一个队列按提交次序执行）。
3. 持 `zink_screen_lock_context`。屏的复制上下文 `copy_context` 为空时按 `no_linear_backing` 拒绝，字段写 `copy_context=null`。
4. 绑定位取 `ZINK_BIND_DMABUF`；资源原来不带 `PIPE_BIND_SHARED` 时一并加上。在 `copy_context` 上调 `add_resource_bind`：它按新的绑定位建后备对象，内容有效时逐级把旧对象复制到新对象，再放掉旧对象。
5. 建不成新对象（格式没有线性能力、尺寸超限）时 `add_resource_bind` 还原绑定位并返回假，原对象不变；导出按 `no_linear_backing` 拒绝，字段写尺寸与 `last_level`。
6. 资源有绑定（`res->all_binds` 非 0）时，缓冲增加屏的 `buffer_rebind_counter`，图像增加 `image_rebind_counter`。各上下文在下一次绘制或计算前比较这两个计数，变了就重新取全部绑定（`zink_rebind_all_buffers`、`zink_rebind_all_images`，图像按 `add_resource_bind` 增加的 `rebind_count` 重建视图）。
7. flush `copy_context`，解锁。
8. 核对新对象：可导出，且图像是线性。不成立时按 `no_linear_backing` 拒绝，字段末尾写 `after rebind`。这一情形说明分配一侧的 Windows 一段没有生效，属实现错误。

新对象按下面三处建成：

- `get_export_flags`：资源要导出（`ZINK_BIND_DMABUF` 或 `ZINK_BIND_VIDEO`）、没有 `winsys_handle`、不是用户内存时，`external` 与 `export_types` 都取 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT`。于是缓冲携带 `VkExternalMemoryBufferCreateInfo`，图像携带 `VkExternalMemoryImageCreateInfo`，内存携带 `VkExportMemoryAllocateInfo`，三者类型相同；Vulkan 要求三者一致（`VUID-VkBindBufferMemoryInfo-memory-02726`、`VUID-VkBindImageMemoryInfo-memory-02728`）。携带 `winsys_handle` 的导入与仅带 `PIPE_BIND_SHARED` 的资源不经过这一段。
- `add_resource_bind`：Windows 上不为图像设置修饰符列表。`init_ici` 因此按 `ZINK_BIND_DMABUF` 选 `VK_IMAGE_TILING_LINEAR`。
- `create_image`：见下一节。

`ZINK_BIND_VIDEO` 一项的后果：Windows 上带 `ZINK_BIND_VIDEO`、没有 `winsys_handle` 的资源按 `OPAQUE_WIN32` 建成可导出的对象，不再在 `get_export_flags` 处失败。

## 专用分配

- `create_image` 在 Windows 上对 `bind` 含 `ZINK_BIND_DMABUF`、没有 `winsys_handle`、`export_types` 含 `OPAQUE_WIN32` 的图像一律置 `need_dedicated`，不看 Vulkan 驱动在 `VkMemoryDedicatedRequirements` 里的偏好。屏有 `VK_KHR_dedicated_allocation` 时生效，PanVK 报告这个扩展。
- 原因：PanVK 仅在专用于图像的导出内存上，在资源级私有数据的描述块里写资源描述与布局。导入方因此能按描述核对布局，而不是仅信句柄携带的行距。
- 资源级私有数据的前 56 字节是头部：`RKG_SURF_PRIV` 格式的表面描述（宽、高、行距、DXGI 格式、用途位、级数、层数、采样数与修饰符），内核建分配时按它核对一遍；描述块接在头部之后。PanVK 仅在下列条件全部成立时写出有效的头部，否则头部 56 字节全 0（`panvk_ext_mem_win32_export_head_valid`）：
  1. 分配专用于图像，且判定为"导出成资源"（二维纹理）；
  2. 内存类型不带 `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT`，即内存不可 CPU 访问；
  3. 宽与高都不为 0；
  4. 修饰符是线性；
  5. 单级 mip、单层、单采样；
  6. DXGI 格式在 PanVK 的线性可用表之内（8 种格式，表里带每像素字节数）；
  7. 行距不小于宽 × 每像素字节数；
  8. 行距 × 高不超过分配大小。
- 头部有效与否不决定 D3D11 能否打开：D3D 用户态驱动见到描述块的魔数时按描述块打开（要求描述块置 `CROSS_API`），仅当头部标着呈现用途或可显示表面时才按头部打开（`SharedDesc.h` 的 `SourceOf`）。头部与描述块的写法见[内存的 Win32 外部句柄 › 设计](../../../vulkan/device-memory/win32-external/design.md)的"私有数据"一节。
- zink 为导出建的 GL 纹理与渲染缓冲按 `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT` 选内存：`create_image` 对非 `PIPE_USAGE_STAGING` 的图像只要求这一位，`allocate_bo` 取第一个带这一位、且在图像的 `memoryTypeBits` 内的内存类型。PanVK 的第 0 个内存类型仅带 `DEVICE_LOCAL`，图像的 `memoryTypeBits` 含全部类型，因此选到的是第 0 个类型，内存不可 CPU 访问，第 2 条成立。资源带 `PIPE_RESOURCE_FLAG_MAP_COHERENT` 时 `allocate_bo` 改选可 CPU 访问的类型，这种图像的头部全 0。
- 专用分配不再子分配，导出的内存从图像起点开始，图像的偏移为 0。
- 缓冲不改：内存携带 `VkExportMemoryAllocateInfo` 时 `zink_bo_create` 已按 `ZINK_ALLOC_NO_SUBALLOC` 单独分配。
- 代价：每个导出的图像单独占一块内存。

## D3D12 与 D3D11 怎样打开导出的分配

导出的分配打开成什么对象，由 PanVK 写的运行时私有数据决定（[内存的 Win32 外部句柄 › 设计](../../../vulkan/device-memory/win32-external/design.md)的"D3D12 怎样打开导出的分配"一节；判定函数 `panvk_ext_mem_win32_plan_opaque`）：

| 对象 | D3D12 `OpenSharedHandle` 交回 |
|---|---|
| 缓冲 | `ID3D12Heap` |
| 二维纹理、矩形纹理、渲染缓冲（格式在 PanVK 的族表里有带类型的 DXGI 格式） | `ID3D12Resource` |
| 二维数组（同上；PanVK 的判定不看层数） | `ID3D12Resource`，`DepthOrArraySize` 等于层数 |
| 三维纹理 | `ID3D12Heap` |
| 格式不在族表里的二维纹理 | `ID3D12Heap` |

- 打开成资源的二维纹理也能由 D3D11 的 `OpenSharedResource1` 打开。
- 导出不报告 mip 偏移与层距。导入方按线性布局规则计算：单级时层距等于一片的字节数，即行距 × 高向上取整到 64 的倍数。

## NT 句柄仅取一次

- Vulkan 规定：对一块内存与一种 NT 句柄类型，`vkGetMemoryWin32HandleKHR` 至多调用一次（`VUID-VkMemoryGetWin32HandleInfoKHR-handleType-00663`）[参考: ext-src/vulkan-docs/chapters/memory.adoc:2618-2621]。而 `mesa_glinterop` 每次导出都要交出一个由调用方关闭的句柄。
- 因此，第一次导出时取得的句柄留在 `struct zink_resource_object` 的 `export_handle` 上，每次导出交出它的 `DuplicateHandle` 副本（`DUPLICATE_SAME_ACCESS`）。这与 PanVK 导出一侧"留存一份、交出副本"的做法相同。
- 取得句柄之后的步骤（布局核对、复制句柄）失败时，留存的句柄不关闭，下一次导出不再取。
- `zink_destroy_resource_object` 在释放内存之前关闭 `export_handle`。`add_resource_bind` 换下的旧对象没有导出过，`export_handle` 为空，不关闭任何句柄。
- `export_handle` 不另加锁：`st_interop_export_object` 在调 `resource_get_handle` 前后持 `ctx->Shared->Mutex`，同一共享组里的资源不会被两个线程同时导出。

## 布局核对

- 图像的行距与偏移取 `zink_resource_get_param` 的 `STRIDE` 与 `OFFSET`（层 0、级 0），即 `vkGetImageSubresourceLayout` 的结果。zink 不自行计算行距。
- 行距交 `zink_w32x_stride_ok` 核对：行距为 0，或小于一行的字节数时，按 `bad_stride` 拒绝，不交出错误的布局。
- 一行的字节数 = `util_format_get_nblocksx(format, width0)` × 每块字节（`util_format_get_blocksize`）。压缩格式按块数计。
- 修饰符不读 `obj->modifier`：Windows 上它是占位的 0。图像报告 `ZINK_W32X_MOD_LINEAR`（0），缓冲报告 `ZINK_W32X_MOD_INVALID`（`0x00ffffffffffffff`，即 `drm_fourcc.h` 的 `DRM_FORMAT_MOD_INVALID` 的真实值）。导入方对缓冲不看修饰符。
- `zink_resource_get_param` 的 `NPLANES` 一项在调 `get_dmabuf_modifier_planes` 之前先核回调非空，空时报告 1。这个回调仅在有 dma-buf 时安装，Windows 上为空。

## 提交时的处理

- 可导出的图像每次被批次用到时进入 `bs->dmabuf_exports`（`zink_batch_resource_usage_set`）；缓冲不进入。
- 提交前，zink 对 `dmabuf_exports` 里的每个图像做一次转到 `VK_QUEUE_FAMILY_FOREIGN_EXT` 的屏障，下次使用前再转回本队列族。这一处在 Windows 上不变。
- 提交时，zink 原本为 `dmabuf_exports` 里的每个资源建一个 `SYNC_FD` 类型的可导出信号量，提交后仅对 dma-buf 资源导入这些信号量。Windows 上没有 `SYNC_FD`，可导出资源也都不是 dma-buf，这些信号量没有消费者。因此在 Windows 上，非 dma-buf 的资源不建这个信号量。其他平台不变。
- OpenCL 一侧的同步经 `wglMesaGLInteropFlushObjects` 给出的 `GLsync` 在 CPU 上等待，不经这些信号量。

## 与上游 Linux 一支的不同

上游 zink 的 `zink_resource_get_handle` 在 Windows 上直接对内存调 `vkGetMemoryWin32HandleKHR`，不看后备对象是否可导出 [参考: ext-src\mesa-main\src\gallium\drivers\zink\zink_resource.c:2725-2790]。普通 GL 对象的内存不带导出类型，这一调用违反 `VUID-VkMemoryGetWin32HandleInfoKHR-handleType-00662`，PanVK 拒绝；每次导出都取一次句柄，又违反 `-00663`。上游 Linux 一支在同一处先调 `add_resource_bind` 换成可导出的后备对象。Windows 一支的结构照 Linux 一支，不同之处如下，全部仅在 `_WIN32` 下生效：

| 项 | Linux 一支 | Windows 一支 | 原因 |
|---|---|---|---|
| 修饰符列表 | 有 `VK_EXT_image_drm_format_modifier` 时给图像设 `DRM_FORMAT_MOD_LINEAR` | 不设，`init_ici` 按 `ZINK_BIND_DMABUF` 选线性 | Windows 上修饰符常量是占位的 0，也没有按修饰符导入的使用方 |
| 扩展要求 | 没有 `VK_EXT_image_drm_format_modifier` 时直接失败 | 不要求 | 不使用修饰符 |
| 导出类型 | `get_export_flags` 对 `ZINK_BIND_DMABUF` 仅认 `VK_EXT_external_memory_dma_buf` | 取 `OPAQUE_WIN32` | Windows 上没有 dma-buf |
| 调用方上下文 | 不 flush，断言资源没有未提交的使用 | 换后备对象前先 flush | 复制内容的命令须排在调用方尚未提交的写入之后 |
| 重新绑定的计数 | 有绑定时一律增加 `image_rebind_counter` | 缓冲增加 `buffer_rebind_counter`，图像增加 `image_rebind_counter` | GL 缓冲同样会被导出；各上下文按 `buffer_rebind_counter` 重新取缓冲的绑定 |
| 复制上下文为空 | 不检查 | 按 `no_linear_backing` 拒绝 | 拒绝须写出原因 |
| 句柄 | 每次导出各取一个 dma-buf fd | 留存一个 NT 句柄，交出副本 | `VUID-VkMemoryGetWin32HandleInfoKHR-handleType-00663` |
| 判定与日志 | 没有 | `zink_w32x_decide` 判定，拒绝写原因 | 拒绝须写出对象、字段与取值 |

不在 `_WIN32` 内的两处改动在其他平台上行为不变：`NPLANES` 先核回调非空（有 dma-buf 时回调总已安装）；`imported` 与 `from_user_mem` 两个字段在所有平台置值，仅 Windows 一支读取。

## 已知限制

| 项 | 内容 | 依据 |
|---|---|---|
| 导出过的图像变为线性 | 换成线性后备对象之后不再变回，采样与渲染慢于 u-interleaved 与 AFBC | 本文件"为什么导出时改为线性布局" |
| 多重采样不能导出 | 按 `multisample` 拒绝 | Vulkan 的线性图像仅能单采样 [参考: ext-src/vulkan-docs/chapters/resources.adoc:1872-1883] |
| 多平面格式不能导出 | 按 `multi_plane` 拒绝；导出接口仅交一个平面的布局 | `mesa_glinterop.h` 的输出结构 |
| 没有线性能力的组合不能导出 | 深度模板格式、多级 mip、多层或三维等组合是否能建成线性图像，由 Vulkan 驱动的格式能力决定；建不成时按 `no_linear_backing` 拒绝 | Vulkan 仅保证二维、非深度模板、单级、单层、单采样的线性图像 [参考: ext-src/vulkan-docs/chapters/resources.adoc:1872-1883] |
| 不报告 mip 偏移与层距 | 导入方按线性布局规则计算层距；仅级 0 的行距被报告 | `st_interop_export_object` 仅交 `stride` 与 `modifier` |
| 仅出 NT 句柄 | 全局共享句柄（`OPAQUE_WIN32_KMT`）与按名字导出不支持，句柄类型不是 2 时按 `handle_type` 拒绝 | `mesa_glinterop.h` 仅收 NT 句柄 |
| bindless 句柄与缓冲设备地址 | 资源已有 bindless 纹理或图像句柄、或缓冲设备地址时，换后备对象之后旧的描述仍指向旧对象 | 上游 Linux 一支相同 |
| 导入来的对象不能再导出 | 按 `imported` 拒绝 | PanVK 的 `exportFromImportedHandleTypes` 为 0 |
| 每个导出的图像单独占一块内存 | 专用分配不再子分配 | 本文件"专用分配" |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 导出时换成线性的可导出后备对象，报告 `DRM_FORMAT_MOD_LINEAR` 与真实行距 | `OPTIMAL` 图像取不到行距；导入方不是 Vulkan 驱动，只能按修饰符与行距推出布局；线性布局由两个驱动共用的布局库唯一确定 | 导出真实修饰符（改正 Windows 上的修饰符常量，导入侧覆盖 PanVK 的全部修饰符） | 上游 Linux 一支的 `add_resource_bind`；[参考: ext-src/vulkan-docs/chapters/resources.adoc:5193-5196] |
| 为导出而建的图像一律专用分配 | PanVK 仅在专用于图像的导出内存上写资源描述与布局，导入方能按描述核对；偏移恒为 0 | 按 `VkMemoryDedicatedRequirements` 的偏好决定 | [内存的 Win32 外部句柄 › 设计](../../../vulkan/device-memory/win32-external/design.md)的"私有数据"一节 |
| 留存一个 NT 句柄，每次交出副本 | 同一块内存的 NT 句柄仅能取一次，而调用方每次都要一个自己关闭的句柄 | 每次导出各调一次 `vkGetMemoryWin32HandleKHR` | [参考: ext-src/vulkan-docs/chapters/memory.adoc:2618-2621] |
| 判定写成纯函数头 | 判定次序能在主机单测里逐值核对，无需 Vulkan 设备 | 判断直接写在 `zink_resource.c` | 无参考 |
| 已带 `ZINK_BIND_DMABUF` 而不可导出时直接拒绝 | 再换一次触发断言或每次导出都重建一次，结果相同 | 每次导出都再换一次 | `add_resource_bind` 的断言 |
| 换后备对象前 flush 调用方的上下文 | threaded context 里尚未交给 zink 的写入要先于复制内容的命令执行 | 仅 flush 复制上下文 | 无参考 |
| Windows 上非 dma-buf 的资源不建可导出信号量 | `SYNC_FD` 在 Windows 上不存在，建出的信号量没有消费者 | 照旧为每个导出资源建信号量 | 提交后仅对 dma-buf 资源导入信号量（`zink_batch.c`） |
| 改动仅在 `_WIN32` 下生效 | 其他平台上可导出的资源不全是 dma-buf，改动其他平台会改变它们的行为 | 让各平台共用同一套改动 | 无参考 |
| 同一原因仅写第一次拒绝行，屏销毁时汇总 | 开发板测试串行进行，日志不能被同一条重复行占满 | 每次调用都写 | 无参考 |
