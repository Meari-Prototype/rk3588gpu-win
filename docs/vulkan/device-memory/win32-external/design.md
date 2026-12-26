# Win32 外部内存与同步的设计

本文件写导入的来源判定、导入纹理的格式与按描述重算布局、导出的私有数据与 D3D12 怎样打开导出的分配、各句柄类型的能力与互通范围、时间线信号量与栅栏的编码、键控互斥的次序，以及各项设计选择。入口、拒绝原因原文与日志行见 [reference.md](reference.md)；系统规则见 [platform.md](platform.md)。

以下 `panvk_ext_mem_win32.h`、`panvk_device_memory.c`、`panvk_image.c`、`panvk_keyed_mutex.c`、`vk_wddm_sync.c`、`vk_wddm_sync.h` 指 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/` 下的文件，`csf/panvk_vX_gpu_queue.c` 指该目录 `csf/` 下，`pan_wddm_kmod.c`、`pan_wddm_xport.h`、`pan_wddm_fence.c`、`pan_wddm_rt_priv.h` 指 `src/panfrost/lib/kmod/` 下。

## 概述

一块导入的内存是 `struct panvk_device_memory` 加一块借来的 `pan_kmod_bo`。打开由 kmod 完成：kmod 交回 BO、核对过的头部、资源级私有数据全文、分配级私有数据，以及资源带的键控互斥与同步对象两个句柄。Vulkan 一侧按句柄类型与私有数据判定来源，把来源、表面描述与两个句柄记在内存对象上。

导出的分配由本驱动自建，归属为"按资源销毁"：最后一次放 BO 时按资源句柄销毁分配，内核一并回收 GPU 地址。

三种线程或进程边界上的对象都落在 Win32 句柄上：内存按 NT 或全局共享句柄共享；时间线信号量与栅栏按可共享的监视栅栏共享，任何栅栏都能永久导入；键控互斥按 D3D11 资源上的互斥与旧式栅栏交接。NT 句柄的打开直接交回互斥与同步对象；全局句柄的打开按资源运行时私有数据里记的两个全局句柄另外打开。

## 导入的判定次序

`vkAllocateMemory` 带 `VkImportMemoryWin32HandleInfoKHR` 时按以下次序判定，一处不合格即返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`，不再看后面：

1. 句柄类型是六种之一；0、多位与表外位拒绝。
2. 导入参数：句柄与名字互斥；两者都不给时拒绝；两种 KMT 类型收的是全局共享句柄，不收名字。
3. 按来源打开共享资源（kmod）。NT 类型按 NT 句柄打开；KMT 类型按全局共享句柄打开；给了名字时先 `D3DKMTOpenNtHandleFromName` 取得本进程的 NT 句柄，再按 NT 路径打开，这个临时句柄在函数返回前关闭。
4. `NumAllocations` 为 1；分配级私有数据是长度 48 的合格 `RKG_ALLOC_PRIV2`。
5. 资源级私有数据判来源（见下节）。
6. 内存类型：`memoryTypeIndex` 要在 `vkGetMemoryWin32HandlePropertiesKHR` 报的 `memoryTypeBits` 里（见"导入内存的内存类型"一节），规范原文："the value of memoryTypeIndex must be one of those returned by vkGetMemoryWin32HandlePropertiesKHR"（`VUID-VkMemoryAllocateInfo-memoryTypeIndex-00645`，[参考: ext-src/vulkan-docs/chapters/memory.adoc:1665-1669]）。
7. 大小：`D3D11_TEXTURE`、`D3D11_TEXTURE_KMT`、`D3D12_RESOURCE` 三种句柄不看 `allocationSize`，内存对象的大小取共享分配的请求字节数按 4 KiB 页取整后的值（与 BO 相同）；`OPAQUE_WIN32`、`OPAQUE_WIN32_KMT`、`D3D12_HEAP` 三种要求 `allocationSize` 不大于分配大小，按 4 KiB 页比较，内存对象的大小取 `allocationSize`。

- 前两步由 `panvk_ext_mem_win32_check_import_info` 判定，第三步到第五步由 kmod 与 `panvk_ext_mem_win32_classify` 判定，第六步由 `panvk_ext_mem_win32_check_import_type` 判定，第七步由 `panvk_ext_mem_win32_import_size` 判定。
- 第七步的依据是规范的两处原文。`VkMemoryAllocateInfo` 一节："If the parameters define an import operation and the external handle type is `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT`, `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_KMT_BIT`, or `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT`, allocationSize is ignored. The implementation must query the size of these allocations from the OS." [参考: ext-src/vulkan-docs/chapters/memory.adoc:1416-1423]。`VkMemoryRequirements` 一节：用这三种句柄建的资源，"The value of size has no meaning and should be ignored" [参考: ext-src/vulkan-docs/chapters/resources.adoc:10549-10558]。应用照 `vkGetImageMemoryRequirements` 填的 `allocationSize` 可以大于共享分配（`OPTIMAL` 图像按 AFBC 报大小，D3D 建的纹理是线性的），不能据此拒绝。其余三种按规范由应用给出与建侧相同的大小（`VUID-VkMemoryAllocateInfo-allocationSize-01743`、`-00647`，[参考: ext-src/vulkan-docs/chapters/memory.adoc:1670-1682]），照旧核对。
- 打开得到的 BO 是借来的：`vkFreeMemory` 只关本进程这次打开得到的资源句柄，连同这次打开取得的键控互斥与同步对象句柄；不销毁 D3D 侧的分配，也不关应用给的句柄。

`vkGetMemoryWin32HandlePropertiesKHR` 走同一个打开与同一套来源判定，据此按下节的规则报告内存类型位，然后放掉这次打开。带不透明句柄调用它属于规范的使用错误，返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE` 并写原因。

### 导入内存的内存类型

一个内存类型能绑导入的分配，当且仅当它要的主机属性这块分配给得了。`vkGetMemoryWin32HandlePropertiesKHR` 的 `memoryTypeBits` 与 `vkAllocateMemory` 对 `memoryTypeIndex` 的核对调同一个判定（`panvk_ext_mem_win32_import_type_ok`）：

| 内存类型带的属性 | 不报的条件 | 依据 |
|---|---|---|
| `HOST_VISIBLE` | 描述块的 `heap_cpu_page_property` 为 `NOT_AVAILABLE`；或分配级私有数据 `RKG_ALLOC_PRIV2` 的 `Flags` 带 `NO_CPU_VISIBLE`（0x1）；或导入的 BO 带 `NO_MMAP` | D3D12 默认堆与本驱动从设备本地类型导出的内存 CPU 不可访问；内核不给带 `NO_CPU_VISIBLE` 的分配建 CPU 映射 |
| `HOST_COHERENT` | BO 带 `WB_MMAP` 而不带 `IO_COHERENT` | 与 fd 导入（`panvk_GetMemoryFdPropertiesKHR`）同一条 |
| `HOST_CACHED` | BO 不带 `WB_MMAP`，且这个类型不是"IO 一致的设备上同时带 `HOST_COHERENT` 的类型" | 主机缓存一位按本设备自己给这个类型建的 BO 判：IO 一致的设备（本平台的 kmod 报 `is_io_coherent`）上只有一个类型有主机缓存属性，它同时主机一致，本设备给它建的可导出 BO 同样不带 `WB_MMAP`（可导出的分配不做缓存映射，本平台的 kmod 也不报 `WB_MMAP`，CPU 映射恒为写合并），缓存位只是性能提示。不透明句柄的导入必须用导出时的 `memoryTypeIndex`（`VUID-VkMemoryAllocateInfo-allocationSize-01743`），导出方在这个类型上分配时导入方必须收。只有缓存而不一致的类型（本平台没有）要求导入 BO 带 `WB_MMAP` |

- 开发板实测的 D3D12 默认堆：分配级 `Flags` 为 0x1，导入后只报纯设备本地的类型。D3D12 不允许共享上传堆，`WRITE_COMBINE` 的堆只来自本驱动从主机可见类型导出的内存。
- 本平台的内存类型表是：0 设备本地；1 设备本地 + 主机可见 + 主机缓存 + 主机一致；2 设备本地 + 主机可见 + 主机一致。本驱动从类型 1 或 2 导出的内存按同一类型导入都成功。
- 头部来源（D3D 用户态驱动建的纹理）没有堆的 CPU 页属性，只按分配级 `Flags` 与 BO 标志判。
- `memoryTypeIndex` 不在其中时拒绝行写出第一处说明原因的字段与原值（`heap_cpu_page_property`、`RKG_ALLOC_PRIV2.Flags` 或 `BO flags`），返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`。
- 本平台的第 0 个内存类型是纯设备本地的，任何导入都至少报这一位。WSI 导入交换链纹理时挑第一个设备本地类型，不受影响。

## 导入的来源判定

私有数据分两级：分配级 `RKG_ALLOC_PRIV2` 是 48 字节；资源级前 56 字节是 `RKG_SURF_PRIV` 头部。D3D 用户态驱动建的共享纹理只写头部；D3D12 建的资源与本驱动导出的分配在头部之后另接 152 字节描述块（版本 2）。

| 资源级私有数据 | 来源 | 接受的句柄类型 |
|---|---|---|
| 合格描述块，且 `flags` 带 `VK_EXPORT`（0x8） | 本驱动导出 | `OPAQUE_WIN32`、`OPAQUE_WIN32_KMT` |
| 合格描述块，`flags` 不带 `VK_EXPORT` | D3D12 建的堆或资源：`D3D12_HEAP` 收下，`D3D12_RESOURCE` 要求描述块的 `HAS_RESOURCE` 置位 | `D3D12_HEAP`、`D3D12_RESOURCE` |
| 合格描述块，按 D3D11 纹理句柄交来 | 描述块来源的纹理：条件与 D3D 用户态驱动按描述块打开同一份资源相同（见下文），布局按描述块重算 | `D3D11_TEXTURE`、`D3D11_TEXTURE_KMT` |
| 没有合格描述块、仅有效头部 | D3D 用户态驱动建的共享纹理 | `D3D11_TEXTURE`、`D3D11_TEXTURE_KMT` |
| 没有合格描述块、头部全 0 或无效 | 拒绝 | — |

- 描述块的长度不小于 56 + 152，且过 `pan_wddm_shared_desc_check` 才有效（只收版本 2，`reserved` 必须为 0）。描述块比头部可信程度低，两个前端都按不可信输入逐字段核。
- 布局类别 4（D3D12 之间按同一组建图参数重建的深度模板布局）的描述块不算合格描述块：公共核对在布局一节最前按专门的原因拒绝，字段 `layout_class`、原值 4。它按上表最后一行处理——没有合格描述块、头部全 0（这类描述块不写头部），`D3D12_HEAP` 与 `D3D12_RESOURCE` 两种句柄都拒绝，拒绝行写的就是公共核对那一处的字段与原值。行为上与从前只有一处不同：从前深度模板提交纹理的描述块只写堆一段（不带资源），按 `D3D12_HEAP` 交来的句柄照堆导入，现在拒绝。把一张提交资源的句柄按 `D3D12_HEAP` 交来本来就与规范不符（`D3D12_HEAP` 只给 `ID3D12Heap` 的句柄）；按 `D3D11_TEXTURE` 句柄交来的同一种描述块照旧拒绝，D3D11 不共享深度模板。
- 不透明句柄只在本驱动内部有效，因此本驱动导出的分配在描述块的 `flags` 里带 `VK_EXPORT`；带合格描述块而又不带这一位的资源不是本驱动写的，拒绝行写 `flags` 的原值。
- `D3D12_HEAP` 不要求描述块的 `HAS_RESOURCE`：开发板上共享堆的描述块带 `HAS_RESOURCE`（运行时先在堆上放置了缓冲），两侧都按堆打开。`D3D12_RESOURCE` 要求这一位，缺了即说明资源只有堆描述。
- D3D12 只放缓冲的共享堆的句柄按 `D3D12_RESOURCE` 交来时收下，不按"类型不符"拒绝。D3D12 运行时建这种堆时交给用户态驱动的是堆加一个覆盖整个堆的缓冲资源（开发板实测 `ByteSize=65536`、资源 `ResourceType=1 Width=65536 Flags=0x90`），描述块因此带 `HAS_RESOURCE`，在内核对象与描述块上与一个提交缓冲的句柄没有区别；按资源导入得到的是整堆的缓冲内存，描述块同样要过 `pan_wddm_shared_desc_check`（堆与资源都放得进 `RKG_ALLOC_PRIV2.Size`），内存对象大小取共享分配按页取整（与 BO 相同），不会越界。句柄与 `handleType` 相符是应用的有效用法（`VUID-VkImportMemoryWin32HandleInfoKHR-handleType-00661` [参考: ext-src/vulkan-docs/chapters/memory.adoc:2544-2546]），实现只须保证导入的内存不会导致程序终止、设备丢失、队列停顿或损坏其它资源 [参考: ext-src/vulkan-docs/chapters/memory.adoc:1470-1481]。
- D3D11 能打开 D3D12 建的共享资源，应用把这样的句柄按 D3D11 纹理句柄交来是合法的。D3D11 句柄带合格描述块时调 D3D 用户态驱动按描述块打开时用的同一个判定 `pan_wddm_shared_desc_d3d11_check`（`pan_wddm_shared_desc.h`），判定次序是：`HAS_RESOURCE` 置位 → 资源类型是二维纹理 → 单采样 → 单平面 → `CROSS_API` 置位 → 资源标志不带深度模板（0x2）、跨适配器（0x4）与受保护内容（0x40）。第一处不满足即拒绝，拒绝行写这一字段与原值；`CROSS_API` 一项的原因是"建侧的布局复现不了"。`SharedDesc.h` 的 `PlanOf` 另拒 AFBC 带 UAV 的资源，这是 D3D 用户态驱动把 UAV 写进影子副本的自身限制，本驱动直接读写原 BO，不照搬。这一来源不给键控互斥（键控互斥只给 D3D 用户态驱动建的来源）。
- 头部来源另核 `MipLevels` 与 `ArraySize` 不为 0：为 0 时拒绝行写 `MipLevels` 或 `ArraySize` "is 0"，不落到绑定时的"级数不同"。
- 头部与描述块都不能说明来源时拒绝；头部有效而句柄类型为 D3D12 或 `OPAQUE_*` 时不按头部收，因为这两种句柄的来源与布局都靠描述块。

## 导入纹理的格式与布局

### 建图

带纹理句柄（`D3D11_TEXTURE`、`D3D11_TEXTURE_KMT`、`D3D12_RESOURCE`）的图像仅收二维、单平面、单采样、`OPTIMAL` 与 `LINEAR` 两种平铺、不带 `MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED` 与稀疏建图标志，格式要有对应的 DXGI 格式。`D3D12_HEAP` 与两种不透明句柄是整块内存，不限图像类型、平铺、格式与采样数。这组条件只在判定入口 `panvk_ext_mem_win32_plan` 里写一份，物理设备查询、`vkCreateImage`、绑定导入的内存三处都调它（见"各句柄类型的能力与互通范围"一节）。

三种专用句柄的图像在 `vkCreateImage` 时只判形状与格式，宽高、mip、层数与布局要到绑定时按导入描述核对。原因：`vkCreateImage` 不知道图像会绑定到哪一块内存。

`LINEAR` 平铺的图像例外：规范规定 `vkGetImageSubresourceLayout` 的结果在图像的整个生命期内不变 [参考: ext-src/vulkan-docs/chapters/resources.adoc:5174-5175]（例外只有 Android 硬件缓冲与 QNX 屏幕缓冲）。布局因此在建图时就按建侧的规则定下，绑定时不换。句柄类型决定建侧，每种建侧的线性布局只由纹理参数决定（`panvk_image_mod_rules.h` 的 `panvk_image_mod_rules_import_linear_pitch`）：

| 句柄类型 | 建侧 | 单级单层二维的第 0 级行距 | 多级或多层 |
|---|---|---|---|
| `D3D11_TEXTURE`、`D3D11_TEXTURE_KMT` | D3D 用户态驱动（带描述块的 D3D12 资源按描述块的行距绑定，与 256 字节对齐的行距不同时按"布局不同"拒绝，这种资源只能以 `OPTIMAL` 图像导入） | 一行块的字节数按 256 字节向上取整，作显式行距；与 gallium 的 `panfrost_wddm_shared_linear_layout` 调同一个 `pan_wddm_shared_linear_pitch` | 隐式线性布局 |
| `D3D12_RESOURCE` | D3D12 前端 | 一行块的字节数按 64 字节向上取整，作显式行距：行主序纹理没收到运行时的 `pRowMajorLayout` 时与按 PanVK 线性布局建的纹理都是这个值（开发板上收到的行主序 16×16 `R8G8B8A8` 行距 64） | 隐式线性布局 |

D3D12 前端收到 `pRowMajorLayout` 时行距取运行时给的 `RowPitch`，Vulkan 的建图参数定不出它；这个行距与 64 字节对齐的行距不同时，绑定按"布局不同"拒绝，这种资源只能以 `OPTIMAL` 图像导入。

格式按格式族表比较：

| 建侧的 DXGI 格式 | 图像的 pipe 格式 |
|---|---|
| 带类型格式 | 必须逐个相同 |
| 无类型母格式（例如 `R8G8B8A8_TYPELESS` 27） | 可以是同族任一 pipe 格式（27 的族含 28～32） |
| 不在族表里（0、视频格式、深度格式） | 拒绝 |

Vulkan 的 `BC1_RGB_UNORM_BLOCK` 与 `BC1_RGB_SRGB_BLOCK`（pipe 的 `DXT1_RGB`、`DXT1_SRGB`）查表前换成带透明度的 `DXT1_RGBA`、`DXT1_SRGBA`：DXGI 只有一种 BC1，两者是同一种 S3TC BC1 块，规范只以"有无透明度"区分 [参考: ext-src/vulkan-docs/appendices/compressedtex.adoc:44-47]。换算在 `panvk_ext_mem_win32_pipe_alias`，格式族、"有没有对应的 DXGI 格式"与导出时取 DXGI 格式三处共用。

深度格式不在族表里：D3D11.1 规定带 `D3D11_BIND_DEPTH_STENCIL` 的纹理即使 `ExtendedResourceSharing` 为 `TRUE` 也不能共享，可共享格式表里也没有深度格式 [参考: ext-src/ms-win32-dxgi-formats-fl111/direct3d-11-1-features.md:150-247]，查询侧对深度格式不报 `D3D11_TEXTURE` 的导入。

另收同一基础格式的 UNORM 与 sRGB 七对：D3D 把 sRGB 当视图属性，字节布局与 UNORM 相同，交换链的 `B8G8R8A8_SRGB` 图像按 `DXGI_FORMAT_B8G8R8A8_UNORM`（87）的纹理导入。族内 UINT、SINT、SNORM、FLOAT 一类的其它变体仍按族表逐个相同拒绝。

线性可用表（8 种格式，`VkFormat` 与 DXGI 格式一一对应、带每像素字节数）只给导出写有效头部用（"导出"一节的头部条件），导入不按它判。

### 绑定时核对与按描述重算布局

D3D 用户态驱动建的纹理、D3D12 建的资源与按 D3D11 句柄交来的描述块纹理，绑定时的判定次序是：偏移为 0 → 图像按判定入口可作 D3D 纹理导入（条件同上一节；建图时没带外部内存结构的图像在这里第一次核）→ 有纹理描述 → 格式与 pipe 格式相容 → 宽高相同 → mip 级数、层数与采样数相同 → 线性图像要求导入的修饰符为线性 → 行距装得下一行且满足该修饰符在可共享布局表里的对齐（线性 64、16x16 交错 4、AFBC 0x51 16 字节，`panvk_ext_mem_win32_check_desc_pitch`）→ 建侧的布局是共用布局 → `LINEAR` 图像按描述重算的布局与建图时的布局逐项相同 → 描述的修饰符与建图时选的不同时，图像按建图的条件能用这个修饰符 → 按描述重算布局 → 重算的布局与导入描述逐项核对（下面一段）→ 布局总长不大于 BO。

重算之后的核对与 D3D12 打开方、D3D 用户态驱动按描述块打开调同一组纯函数（`src/panfrost/lib/pan_wddm_shared_layout.h`，规则见 [D3D12 共享堆与资源的设计](../../../d3d12/sharing/shared-resources/design.md#打开方的核对)），`panvk_image.c` 的 `panvk_image_check_imported_layout` 只取事实、调函数、写原因：

- 图像布局的六项事实取 `panvk_image_shared_layout_facts`（`pan_wddm_shared_layout_facts_of`：修饰符、平面数、平面 0 第 0 级的 WSI 行距、层距、平面 1 起点、总长），导出写描述块取同一个函数；
- 描述块来源（D3D12 建的资源、按 D3D11 句柄交来的描述块纹理、本驱动导出的分配）：导入记录保留描述块原样（`panvk_ext_mem_win32_import_desc` 的 `block`），交 `pan_wddm_shared_layout_check`，核修饰符、平面数、行距、层距、平面 1 起点与按 4 KiB 取整后的总长；
- 头部来源（D3D 用户态驱动建的纹理）：交 `pan_wddm_shared_layout_check_head`，核修饰符、行距与总长不超过共享分配的请求字节数（头部不记层距与总长）。

第一处差异换成导入的状态（修饰符、行距、总长各有自己的状态，平面数、层距与平面 1 起点合为 `LAYOUT_DESC_MISMATCH`），原因行写出描述与图像两侧的修饰符、行距与总长，以及第一处不同的字段与原因。

布局分三种处理：

- 本驱动导出的分配不重算：规范要求导入方的建图参数与导出方相同。两个进程选出的修饰符仍可能不同（`PANVK_DEBUG=linear` 或 `noafbc` 只在一侧设置）。描述块带二维纹理时因此按图像自己的布局交上面同一组核对，不合写原因拒绝。描述块只写堆（非专用导出、退回只写堆的专用导出）时没有可核的布局，直接成功。
- `D3D12_HEAP` 是整块内存，没有纹理描述，不重算；只核绑定偏移加图像总长不大于内存对象的大小（`allocationSize`）。规范要求图像落在内存对象之内；BO 是共享分配按页取整后的大小，可能大于内存对象，不用它核。
- D3D 用户态驱动建的纹理与 D3D12 建的资源：布局一律按导入描述用两个前端共用的 `pan_wddm_shared_layout` 重算，单级单层与多级 mip、多层同一条路。

按哪一种处理由 `panvk_ext_mem_win32_bind_check_of` 按来源选。多采样渲染到单采样的图像在绑定时把各采样数的多采样子图像排在主图像内存要求的尾部（主图像的内存要求已计入它们）。子图像是驱动内部的对象，绑定时不做上面任何一种核对：描述块记的是主图像（单采样）的布局，子图像的采样数、布局与偏移都与它不同，按描述块核必然不合；主图像已按自己的来源核过。子图像绑定失败时已绑的子图像与主图像都恢复为未绑定，绑定返回这个错误码。

绑定拒绝时 `vkBindImageMemory` 与 `vkBindImageMemory2` 返回 `VK_ERROR_UNKNOWN`，建图时外部内存核对不过 `vkCreateImage` 同样返回 `VK_ERROR_UNKNOWN`，都写原因行。两个命令的错误码不含 `VK_ERROR_INVALID_EXTERNAL_HANDLE`：`vkCreateImage` 为 `VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY`、`VK_ERROR_COMPRESSION_EXHAUSTED_EXT`、`VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS_KHR`、`VK_ERROR_UNKNOWN` 与 `VK_ERROR_VALIDATION_FAILED`，两个绑定命令为 `VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY`、`VK_ERROR_UNKNOWN` 与 `VK_ERROR_VALIDATION_FAILED` [参考: ext-src/vulkan-docs/xml/vk.xml:14995、15158、16681]。这里的拒绝出自导入的描述与图像对不上，或应用给了查询不报的组合，不是内存不足，取 `VK_ERROR_UNKNOWN`。dozen 的绑定只在建放置资源失败时返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，没有布局核对 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_image.c:822-888]。

重算的属性：

| 属性 | 取值 |
|---|---|
| 修饰符 | 描述的修饰符（线性、16x16 块交错、AFBC 0x51；共用函数拒绝其它值） |
| 格式 | 图像第一个平面的 pipe 格式（已与描述的 DXGI 格式按格式族核过） |
| 宽高、层数、级数 | 图像的值（已与描述核为相同） |
| 显式行距 | 单级单层时取描述的 mip 0 行距，多级或多层时取 0（走隐式布局） |

描述的修饰符与建图时选的不同时，先按建图选修饰符的同一组条件（`panvk_image_mod_rules.h`，建图的 `panvk_image_can_use_mod` 与绑定共用）核这张图像能不能用它，用途取选修饰符时的用途（补过元操作的前置位、未补按修饰符加的存储位）。建图时排除 AFBC 的条件在绑定时同样排除：

| 条件 | 排除的修饰符 |
|---|---|
| `LINEAR` 平铺、一维图像、`PANVK_DEBUG=linear` | 线性以外的全部 |
| 用途带 `STORAGE` 或 `HOST_TRANSFER`；`PANVK_DEBUG=noafbc`；v7 及以下带 `MUTABLE_FORMAT`；多平面格式；交错深度模板且开了分开的深度模板布局；`ALIAS` 加 `DISJOINT`；`MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED` | AFBC |
| 多平面格式或可别名到 YUV 平面；`BLOCK_TEXEL_VIEW_COMPATIBLE`（块压缩图像带传输用途时建图自动加） | 16x16 交错 |
| 修饰符处理表按格式、尺寸与用途判不支持 | 该修饰符 |

不合格时写原因拒绝，原因行写对象、句柄类型、`Modifier` 的取值与不满足的那一条。不核时的后果：主机拷贝的图像按 AFBC 布局拷贝会触发断言或拷错，存储图像写进 AFBC 数据。

重算得到的布局、修饰符与修饰符处理表替换第一个平面原有的值；之后若核对不合格，平面、修饰符与记下的显式行距还原，绑定失败后应用改用另一块内存再绑时图像仍按原布局可用。全部核对通过后，用途从选修饰符时的用途起按新修饰符重新补后置位（不是 AFBC 时为 `vk_meta` 的计算拷贝加存储用途；换成 AFBC 时去掉建图时按非 AFBC 加的存储用途），图像与按这个修饰符建出的图像相同。

描述块记的总长按 4 KiB 取整后与重算的总长相等：单级单层的重算按描述里的行距走显式布局，总长不按 4 KiB 取整，建侧走隐式布局时记的是取整后的值，两者的行距、各级偏移与级大小相同（`pan_wddm_shared_layout_test` 核对）；多记或少记一页都拒绝。gallium 打开同一份描述（`pan_resource.c` 的 `panfrost_resource_from_handle`）调同一个函数。D3D 用户态驱动的头部不记布局总长，导入描述里记 0，只核共享分配：行距 × 高对块压缩格式（行距按块行，行数是块行数，比实际总长大 4 倍）与 AFBC（行距是超级块一行的载荷字节除以超级块高，见 [可共享布局表](../../../d3d12/sharing/shared-resources/design.md#可共享布局表)）都不是总长。

按描述重算成立的原因：两个建侧都按同一组属性调用同一个函数，两侧的布局逐字节相同。

- D3D 用户态驱动建共享线性纹理经 gallium 的 `panfrost_wddm_shared_linear_layout`：单级单层按 256 字节对齐的显式行距，多级或多层走隐式布局。共用函数对同一组属性给出逐字段相同的结果（`pan_wddm_shared_layout_test` 按开发板的头部核过：7 级 mip 总长 352256、mip 0 行距 1024，单级 262144），头部里的 `pitch` 就是 mip 0 行距。D3D 用户态驱动不拒块压缩格式的共享纹理（`UmdPolicy.h` 的 `SharedAllocShapeOk` 与 `SharedRejectFor` 不看格式），BC1 256x256 的行距是 512、总长 32768。
- D3D 用户态驱动建的 AFBC 0x51 可显示资源经 gallium 的 `panfrost_afbc_primary_layout`，按共用函数的隐式布局算，头部的修饰符是 AFBC、`pitch` 是 WSI 行距（1366 宽为 5504，开发板实测）。按这个行距显式重算时各级偏移、头部行距与面距与隐式布局相同，总长不按 4 KiB 取整，因此头部来源的"建侧布局是共用布局"对线性与 AFBC 都成立。
- D3D12 前端只在两个条件都成立时在描述块置 `CROSS_API`（`src/panfrost/d3d12/d3d12_shared.c` 的 `d3d12_shared_plan_finish`）：图像布局与共用函数逐项相同，且描述块自己通过 `pan_wddm_shared_desc_check`。任一条不成立时资源照样建、照样能被 D3D12 打开（D3D12 一侧按自己的布局打开），只是不置这一位并写一行原因。因此不带 `CROSS_API` 的描述块在这里写原因拒绝：按共用函数重算会与建侧的数据错位。这一位就是两侧共同认得的标志，D3D 用户态驱动按同一位拒绝（`SharedDesc.h` 第 3 步，排在"带资源、资源是二维纹理"之后：只有堆或堆加覆盖缓冲的描述块本来就不置这一位，原因行写"不带资源"或"不是二维纹理"），三方规则一致。布局一致、描述块合格的 D3D12 提交纹理 `flags` 为 0x7。
- 描述块的核对认得的堆标志与 D3D12 前端建堆时收下的已知位相同（`0x2`、`0x4`、`0x8`、`0x10`、`0x20`、`0x40` 与 DDI 0115 起的 `0115_IMPLICIT` `0x80`，`d3d12umddi.h` 的堆标志字段），D3D12 前端用编译期断言核成相同。运行时给提交资源的隐含堆带 `0x80`，开发板上提交纹理的堆标志是 `0xa6`；核对不认得这一位时，D3D12 提交的纹理全都既不能被本驱动导入（`heap_flags is 0xa6 (has unknown bits)`），也不置 `CROSS_API`。
- 参考实现的做法相同：DXVK 的 `OpenSharedResource` 按共享资源带的宽高、级数、层数与格式建纹理 [参考: ext-src/dxvk/src/d3d11/d3d11_device.cpp:1443-1530]，vkd3d-proton 的 `OpenSharedHandle` 按共享元数据建资源再导入内存 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:6873-6987]，dozen 把专用导入绑定到打开得到的 `ID3D12Resource`，只核维度、级数、宽高与层数，不比大小 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_device.c:2841-2864]。

绑定偏移只收 0：重算的布局从共享分配的起点开始；规范对专用分配同样要求 `memoryOffset` 为 0 [参考: ext-src/vulkan-docs/chapters/commonvalidity/bind_image_common.adoc:21-32]。

BO 的大小是共享分配按 4 KiB 页取整后的值，布局总长另按它比较一次。

`LINEAR` 平铺的导入图像在绑定前后布局相同：建图时已按句柄类型对应的建侧规则落位（"建图"一节的表），绑定时按描述重算的布局与它逐项比较（`panvk_image_shared_layout_diff`：总长、层距、各级偏移与字节数、第 0 级的行距与片距），不同即写原因拒绝，原因行写出两侧的修饰符、行距、总长与第一处不同的项。

## 导出

`VkExportMemoryAllocateInfo.handleTypes` 必须恰好是一位 `OPAQUE_WIN32` 或 `OPAQUE_WIN32_KMT`。两位同时给、fd 类型、D3D 的四种句柄、0 与表外位都写原因拒绝。

导出不因 D3D 表达不了而失败。规范要求查询报 `EXPORTABLE` 的组合按同一组参数建图、专用分配导出必须成功 [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:817-829]（`EXPORTABLE_BIT` 的定义在第 826～827 行），不透明句柄的主要用途是 Vulkan 之间与 GL 的互通，本来不需要 DXGI 格式。专用于图像的导出先交判定入口 `panvk_ext_mem_win32_plan`（与查询、建图同一个函数，修饰符取图像选定的）：

| 判定结果 | 条件 | 描述块 |
|---|---|---|
| 导出成资源 | 二维、单平面、单采样、非稀疏，格式在族表里有带类型的 DXGI 格式，修饰符在可共享布局表内 | 资源与布局字段（下文"私有数据"一节） |
| 只写堆 | 其余图像（一维与三维、多平面、深度格式、多重采样、表外修饰符）；按资源打包的描述块过不了 `pan_wddm_shared_desc_check`（例如宽高超过 16384、行距超过 262144）；唯一行距函数算不出行距 | 覆盖整个堆的缓冲，与非专用导出同一组字段 |

建图选修饰符时，带不透明句柄、判定入口在修饰符未定时报"导出成资源"的图像（平铺不是 `DRM_FORMAT_MODIFIER`），候选限为可共享布局表的三种（`panvk_image_mod_rules_shareable_mods`），按偏好次序为 AFBC 0x51、16x16 交错、线性；用途与 `PANVK_DEBUG` 的限制仍经修饰符规则生效。因此物理设备查询报"可导出成资源"的组合，建出的修饰符一定在表内，专用导出写成资源；AFBC 的其它变体（32x8、SPLIT、TILED 等）与 AFRC 不在表内，选到它们的图像导出只能退回只写堆。其余图像不限：`DRM_FORMAT_MODIFIER` 平铺照应用给的修饰符；判定入口报"只写堆"的图像（一维与三维、多平面、多采样、族表外格式）本来写不成资源，限制修饰符只损失性能。表内找不到能用的修饰符时写一行原因（`field modifier has no usable value in the shareable layout table`），按全部修饰符选，导出退回只写堆。

- 只写堆时分配仍然成功，写一行原因：`panvk: vkAllocateMemory export written as a heap only: export handleTypes …, VkFormat …, modifier …, field <字段> is <取值> (<原因短语>), reason: <状态>`，字段是第一处不合格的项（例如 `plane_count`、`format`、`modifier`、`samples`、`width`）。每个原因各自计数，第 1、10 次与 100 的倍数次写行。
- 只写堆的分配在 Vulkan 之间仍然互通：导入方按 `VK_EXPORT` 位判为本驱动导出，不按描述重算布局。D3D12 按 `ID3D12Heap` 打开它；D3D 用户态驱动按"不是二维纹理"拒绝打开。
- 只写堆的导出（非专用、专用于缓冲、专用图像退回只写堆）按 64 KiB 向上取整建共享分配，描述块的 `heap_byte_size` 与覆盖缓冲的大小都取取整后的值（`panvk_ext_mem_win32_export_alloc_size`）；导出成资源的分配保持 `allocationSize`。原因：D3D12 打开成堆后，应用在堆里放置资源，"HeapOffset plus the resource size must be smaller than or equal to the heap size" [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12device-createplacedresource.md:66]，不带紧密对齐标志的缓冲按 64 KiB 取整（本驱动报 `tight=0`），小于 64 KiB 的堆放不下任何缓冲；D3D12 用户态驱动打开时，按 64 KiB 取整的覆盖缓冲也大于这样的堆，按"offset plus size exceeds the heap"返回 `E_OUTOFMEMORY`。开发板实测被拒的三份：16384 字节的 GL 缓冲、8192 字节的 16x16x8 三维 RGBA8 纹理、4096 字节的 16x16 深度纹理。多出的部分不属于 Vulkan 内存对象：内存对象的大小仍是 `allocationSize`，导入时按"`allocationSize` 放得进共享分配"核对。
- 只有只写堆的描述块也打不出来（`allocationSize` 为 0）时导出失败，返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`，原因行的结果写 `rejected`。

建分配的标志与结果：

| 导出类型 | 建分配标志 | 句柄 |
|---|---|---|
| `OPAQUE_WIN32` | `CreateResource \| CreateShared \| NtSecuritySharing`（0x43） | `D3DKMTShareObjects` 得到 NT 句柄留在内存对象上，交给应用的是 `DuplicateHandle` 出的副本。`VkMemoryAllocateInfo` 带 `VkExportMemoryWin32HandleInfoKHR` 时在 `vkAllocateMemory` 里按其中的安全属性、访问位与名字共享；不带时在第一次 `vkGetMemoryWin32HandleKHR` 时按匿名、缺省安全、`GENERIC_ALL` 共享 |
| `OPAQUE_WIN32_KMT` | `CreateResource \| CreateShared`（0x3） | 建分配时内核回的全局共享句柄，每次相同，不需要关 |

分配级 `RKG_ALLOC_PRIV2`、私有标志与大小与不导出时逐字节相同。导出的 BO 归属为按资源销毁，最后一次放 BO 时按资源句柄销毁。资源级私有数据之外另交 280 字节的运行时私有数据（`pPrivateRuntimeData`），D3D12 据此判定打开成堆还是资源，见下面"D3D12 怎样打开导出的分配"一节。

### 对象名

`VkExportMemoryWin32HandleInfoKHR`、`VkImportMemoryWin32HandleInfoKHR` 以及信号量、栅栏同类结构里的 `name` 是 Win32 名字，与 `CreateEvent` 的 `lpName` 写法相同（`Local\xxx`、`Global\xxx` 或不带前缀）。`D3DKMTShareObjects`、`D3DKMTOpenNtHandleFromName` 与 `D3DKMTOpenSyncObjectNtHandleFromName` 按 `OBJECT_ATTRIBUTES` 收名字，`RootDirectory` 为 NULL 时名字必须是对象管理器的完整路径；收到相对名字时返回 `STATUS_OBJECT_PATH_SYNTAX_BAD`（0xC000003B）。

因此导出与导入两侧都先把 Win32 名字换成本进程所在会话的命名对象目录下的路径，再交给系统：

| 会话 | 目录 | `Local\vkinterop-9292` 换成 |
|---|---|---|
| 0（服务与 ssh 登录的进程） | `\BaseNamedObjects` | `\BaseNamedObjects\Local\vkinterop-9292` |
| n（n > 0，交互登录） | `\Sessions\<n>\BaseNamedObjects` | `\Sessions\<n>\BaseNamedObjects\Local\vkinterop-9292` |

- 会话号由 `ProcessIdToSessionId` 取得。目录里的 `Local` 与 `Global` 是系统建的符号链接，换算只加目录前缀，不解析名字的前缀。
- 换算函数是 `pan_wddm_nt_name.h` 的 `pan_wddm_nt_name_build`（纯函数，有主机单测）。内存的两项在 KMT 传输里换（`pan_wddm_xport_kmt.c`），共享栅栏的两项在 `pan_wddm_fence.c` 里换。
- 名字长于 260 个字符（Win32 的上限）或取不到会话号时不调系统入口，写原因拒绝。
- AppContainer 进程的命名对象目录在 `AppContainerNamedObjects` 之下，换算不覆盖。

### 私有数据

资源级私有数据总长 208 字节：前 56 字节是头部，后 152 字节是描述块。`vkGetMemoryWin32HandleKHR` 只交建时选的一位；句柄类型不是建时那一类时写原因返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`。

描述块按 `pan_wddm_shared_desc.h` 的打包函数写：

- 堆字段取 D3D12 运行时建同类堆时交给 D3D12 用户态驱动的原值（开发板实测）：`ByteSize` 取分配大小，`Alignment` 取 65536，`MemoryPool` 取 L0；内存不可 CPU 访问时 `CPUPageProperty` 取 `NOT_AVAILABLE`、`Flags` 取 `0x26`（应用建的默认堆），可 CPU 访问时取 `WRITE_COMBINE` 与 `0x2e`（上传堆）。DDI 的 `NON_RT_DS_TEXTURES`（0x2）、`BUFFERS`（0x4）、`RT_DS_TEXTURES`（0x20）三位是"允许"的意思，三位都置才允许缓冲与两类纹理；`Flags` 为 0 表示三类资源都不允许。
- 非专用分配（以及专用于缓冲的分配）另写一份覆盖整个堆的缓冲资源：`HAS_RESOURCE` 置位，资源类型缓冲、`buffer_byte_size` 取分配大小、`Width` 取它截到 4294967295 的值、`Flags` 取 `0x90`（`SHADER_RESOURCE | UNORDERED_ACCESS`）、`Layout` 取 `ROW_MAJOR`。这与 D3D12 运行时建 `ID3D12Heap` 时同一次调用连带建的那块缓冲同一组字段（开发板实测 `ResourceType=1 Width=262144 Flags=0x90 Layout=1`）。4 GiB 以上的分配同样写这块缓冲：真实大小记在 64 位的 `buffer_byte_size`，运行时私有数据的堆块与资源块也按 64 位写。
- 专用于图像、判定结果为"导出成资源"时另写资源字段与布局字段：资源类型取二维纹理，布局取 `UNDEFINED`（PanVK 的图像不按行主序建），修饰符取可共享布局表里的一种（线性、16x16 交错、AFBC 0x51，见 [可共享布局表](../../../d3d12/sharing/shared-resources/design.md#可共享布局表)），行距、层距与总长取图像布局的六项事实（`panvk_image_shared_layout_facts`，行距是唯一行距函数 `pan_wddm_shared_wsi_row_pitch`），与 D3D12 建共享资源、三个打开方核对用同一个口径。资源标志按应用在 `VkImageCreateInfo` 里给的用途（`usage` 与 stencil usage）换算，不按 `panvk_image_init` 为元操作补过位的用途：传输目的会被补上颜色附件与存储、颜色附件与传输源会被补上采样，按补过的位换算时只带 `TRANSFER_DST | SAMPLED` 的块压缩或 sRGB 图像也写上 `RENDER_TARGET` 与 `UNORDERED_ACCESS`，D3D12 打开方随之要求这两种格式做不了的颜色附件与存储用途。换算：`SAMPLED` 或 `INPUT_ATTACHMENT` → `SHADER_RESOURCE`（0x10），`COLOR_ATTACHMENT` → `RENDER_TARGET`（0x1），`STORAGE` → `UNORDERED_ACCESS`（0x80）。换算后再去掉这个 DXGI 格式做不到的位（`panvk_ext_mem_win32_dxgi_resource_flags`），去掉的位写一行原因（`written without some resource flags`），资源仍按其余用途写出：应用给的用途仍可能超出 D3D 格式的能力，例如带可变格式的块压缩或 sRGB 图像可以带存储用途。依据是 Feature Level 12.0 的格式支持表的 "RenderTarget" 与 "Typed UAV" 两行 [参考: ext-src/ms-win32-dxgi-formats/hardware-support-for-direct3d-12-0-formats.md]：标"Disallowed or not available"的格式不带该位，标 required 或 optional 的带（optional 时 Vulkan 一侧能建出这一用途的图像，说明硬件支持）。不带 `RENDER_TARGET` 与 `UNORDERED_ACCESS` 的：全部块压缩、`R9G9B9E5_SHAREDEXP`、`R8G8_B8G8`、`G8R8_G8B8`、`R10G10B10_XR_BIAS_A2`，以及表里没有的 `R1_UNORM` 与 `A4B4G4R4_UNORM`；只不带 `UNORDERED_ACCESS` 的：`R32G32B32` 三种、三种非块压缩的 sRGB 与 `B8G8R8X8_UNORM`。存储一项与 D3D12 前端的 `d3d12_layout_rules_format_usage_mask` 同口径（块压缩与 sRGB 没有存储图像用途）。D3D12 打开方按这组标志给它建的图像选用途，D3D 用户态驱动按它换算 `BindFlags`；写 0 时两侧都建出不能采样、不能渲染的资源。有效头部的 `BindFlags` 由同一组标志换算（0x10 → 0x8，0x1 → 0x20，0x80 → 0x100）。
- 布局与两个前端共用的 `pan_wddm_shared_layout` 逐项相同时置 `CROSS_API`，D3D 用户态驱动按这一位读描述块打开图像。比较按图像实际用的布局方式算：建图时给了显式行距（`VkImageDrmFormatModifierExplicitCreateInfoEXT`）才把它交给共用函数，否则交 0、按隐式布局比。D3D12 前端置这一位时用同一约定（只有运行时交了行主序布局才交显式行距）。单级图像的隐式总长按 4 KiB 取整、显式不取整，把隐式图像按显式比时大小不是 4 KiB 倍数的单级图像会误判为不同、不置 `CROSS_API`。打开方（D3D 用户态驱动经 gallium、本驱动导入 D3D12 资源）对单级单层一律按描述里的行距显式重算，总长按 4 KiB 取整后与描述记的值比，三方因此对同一份描述得出同一份行距与偏移。
- `flags` 带 `VK_EXPORT`，标"本驱动导出"；导入侧的不透明句柄分支按它判来源。`reserved` 写 0。
- 描述块先整块清零再逐项赋值：它原样交给别的进程，偏移 92～95 的对齐填充与没写的字段都是 0。

头部有效的条件：专用于线性、单级 mip、单层、单采样、内存不可 CPU 访问的图像，格式在线性可用表里，行距装得下一行且整幅放得进分配。满足时头部按 `RKG_SURF_PRIV` 写出，内核建分配时按它核一遍。其余情况头部 56 字节全 0，布局由描述块承担：CPU 可见的内存放不进 D3D12 的默认堆，族表里其它格式没有每像素字节数，无法核"行距装得下一行"。

### D3D12 怎样打开导出的分配

D3D12 的 `ID3D12Device::OpenSharedHandle` 先由运行时决定把分配打开成什么对象，再调 D3D12 用户态驱动的 `pfnCalcPrivateOpenedHeapAndResourceSizes` 与 `pfnOpenHeapAndResource`。运行时的判定只看运行时私有数据（`D3DKMT_CREATEALLOCATION.pPrivateRuntimeData`，打开时由 `D3DKMTQueryResourceInfoFromNtHandle` 报长度、`D3DKMTOpenResourceFromNtHandle` 交回原文），不看资源级与分配级私有数据。下面的判定取自开发板上的运行时（`System32\D3D12Core.dll`、`SysWOW64\D3D12Core.dll`，Windows 11 IoT 企业版 LTSC 2024 版本 26100）按微软公开符号的反汇编 [参考: ext-src/ms-d3d12core-board/SOURCE.md]：

1. `CDevice::OpenSharedHandle` 对 NT 句柄调 `CDevice::OpenResourceAndHeapImpl`，交回一个堆或一个资源，再对交回的对象 `QueryInterface` 应用要的接口；交回的是资源而应用要 `ID3D12Heap` 时返回 `E_NOINTERFACE`（0x80004002）。
2. `CDevice::QueryAndOpenSharedResource` 把运行时私有数据按"块"拷进 0x118 字节的 `SD3D12SharedResourceCreationArgs::SKernelOwnedData`。每块以 uint32 长度与 uint32 类型开头：类型 4 是 D3D11 资源描述（长度 0x68，拷到偏移 0）；类型 6、子类型 0 是 D3D12 堆（长度 0x48，拷到 0x68）；类型 6 的其余子类型是 D3D12 资源（长度 0x68，拷到 0xB0）；其余类型按旧式描述拷 0x38 字节到偏移 0。旧式与 D3D11 描述的 0x1C 非 0 时，另以 0x20、0x24 两个全局句柄调 `D3DKMTOpenKeyedMutex2` 与 `D3DKMTOpenSynchronizationObject`。
3. `CDevice::OpenResourceAndHeapImpl`：堆块存在时按堆块的 `D3D12_HEAP_DESC` 建堆、按资源块的 `D3D12_SHARED_RESOURCE::PortableResourceDesc` 还原资源描述，资源块末尾（块内偏移 0x60）的内部标志第 1 位置位时交回堆，否则交回堆上偏移 0 的资源。堆块不存在时按 D3D11 描述或旧式描述建一张二维纹理，只交回资源。
4. D3D12 自己建的共享堆与共享提交资源写的运行时私有数据是三块依次排列的 280 字节（`NDXGI::CDevice::AllocateCB_0022` 交给内核的是创建参数里的 0x118 字节；开发板实测 D3D12 建的堆与纹理 `rt_priv_bytes=280`）。

分配没有运行时私有数据时（开发板实测 `rt_priv_bytes=0`），运行时走第 3 条的最后一支：按全 0 的旧式描述建一张二维纹理。因此按 `ID3D12Heap` 打开返回 `E_NOINTERFACE`，按 `ID3D12Resource` 打开得到 `Format=0`、宽高为 0 的描述（开发板实测 `GetDesc` 的 `format=0 flags=0x21`，0x21 是运行时给这支纹理加的 `ALLOW_RENDER_TARGET | ALLOW_SIMULTANEOUS_ACCESS`）；运行时在打开之前以 `Width=0` 的二维纹理调 `pfnCheckResourceAllocationInfo`，同样出自这一支。D3D12 用户态驱动没有收到打开调用，日志里没有拒绝行。

导出时 kmod 按描述块另写 280 字节的运行时私有数据（`pan_wddm_rt_priv.h` 的 `pan_wddm_rt_priv_pack`）。取值照 D3D12 自建共享堆与共享提交资源时填创建参数的 `CDevice::CreateTestResourceAndHeap_Worker`（`CreateHeap`、`CreateCommittedResource`、`CreatePlacedResource` 都调它），缺的几项照 `CDevice::OpenExistingHeapFromAddressImpl` 就地构造的那一份；逐字段的来源与推断写在该函数的注里：

| 块 | 内容 |
|---|---|
| 旧式描述（0x68） | 二维纹理（单采样、布局 `UNDEFINED`、不是深度模板）按 D3D11 描述写，类型 4：0x08～0x14 写宽、高、格式、层数，0x38 写 3，0x3C 起是 `D3D11_TEXTURE2D_DESC`（`Usage` 0，`BindFlags` 按资源标志换算，`MiscFlags` 为 `SHARED`，NT 共享另加 `SHARED_NTHANDLE`）。排法与开发板实测 D3D11 建的共享纹理逐项对得上，`MiscFlags` 的取值是推断。其余情形类型 0。0x28 写 1、0x30 写 0（开发板实测 D3D12 自建的 12 类共享对象都是这两个值；只有"按现有内存建堆"的路径 0x30 写 1）；0x1C～0x24 为 0，不带键控互斥 |
| 堆（0x48，类型 6、子类型 0） | `SizeInBytes` 与 `Alignment` 取描述块；CPU 不可访问为 `DEFAULT`（页属性与内存池写 `UNKNOWN`），可访问为 `CUSTOM`（`WRITE_COMBINE` 或 `WRITE_BACK`，`L0`）；节点掩码 1；堆标志按描述块的三个"允许"位换成 API 的 `SHARED` 加"不允许"位（本驱动的导出三类都允许，写 `SHARED`）；内部堆标志（0x40）专用于二维纹理时写隐含堆（0x10000000，运行时换成 DDI 的 `0115_IMPLICIT`），其余写 0。D3D12 自建的对象在这里另有 0x2 与 0x100 两位，本驱动不写，理由见[打包与原文的比对](platform.md#系统约定证据表) |
| 资源（0x68，类型 6、子类型 1） | 专用于二维纹理：照描述块的类型、格式、宽高、层数、级数、采样与布局写，`Alignment` 按[资源块的对齐](#资源块的对齐)取 4096 或 0；带渲染目标的小纹理按 64 KiB 回答、可能大于分配，运行时是否按它核堆没有开发板读数（[证据表](platform.md#系统约定证据表)的"带渲染目标的小纹理的对齐"一行），资源标志换成 API 位（`RENDER_TARGET` → `ALLOW_RENDER_TARGET`，`UNORDERED_ACCESS` → `ALLOW_UNORDERED_ACCESS`，`DENY_SHADER_RESOURCE` 只与深度模板同给），内部标志 0（建提交资源时为 0，打开成 `ID3D12Resource`）。其余情形：覆盖整个堆的缓冲（`ROW_MAJOR`，资源标志 0，与 `OpenExistingHeapFromAddressImpl` 的缓冲相同），内部标志 0x2（建堆与按现有内存建堆都写 2，打开成 `ID3D12Heap`） |

- 资源块总要写：没有资源块时运行时把内部标志当作 0，会按资源打开一个空描述的资源。
- 只带头部、没有合格描述块的资源级私有数据不写运行时私有数据。
- 描述块不带资源（只建堆的描述块；本驱动导出不论大小都带资源）时不写，kmod 写一行原因：D3D12 运行时打开时仍给驱动资源私有内存，D3D12 用户态驱动按"描述块不带资源"拒绝，写了也打不开。这种分配 D3D12 打不开。
- 写法与 D3D12 自建对象的原文比对过：开发板实测的堆、提交缓冲与提交纹理三份 280 字节（ARM64 与 x64 两个进程，样本库 `pan_wddm_rt_priv_samples.h`），按同一对象的描述块打包后逐双字比，运行时用的字段除有意不同的几项外都相同（单测 `pan_wddm_rt_priv`；比对规则只写在 `pan_wddm_rt_priv.h` 的 `pan_wddm_rt_priv_cmp_skip`、`pan_wddm_rt_priv_cmp_class`、`pan_wddm_rt_priv_cmp_own`，理由见[系统约定证据表](platform.md#系统约定证据表)）。
- 系统 D3D12 运行时的版本分三档（[运行时私有数据的版本](platform.md#运行时私有数据的版本)，`pan_wddm_rt_priv_runtime_class`）：核实版本照写；同族修订号只在本进程按 NT 句柄导入 D3D12 自建对象时比对一致（`pan_wddm_rt_priv_compare`，结论记在 `pan_wddm_rt_version.c`）、且比的就是这一份系统运行时时写，首次写一行警告；表外、读不到版本，或同族而没有一致的结论时不写，kmod 写一行原因（分配大小、`D3D12Core.dll` 的路径与版本或读不到的那一步、`not in the verified table` 或同族原因与本进程的比对情形、受影响的能力）。分配仍然建出、导出仍然成功：Vulkan 之间的导入只读资源级私有数据。

D3D11 打开本驱动导出的纹理时，两处读分配带的数据：

1. D3D11 运行时读运行时私有数据，建应用看到的 `D3D11_TEXTURE2D_DESC`。D3D11 运行时（`d3d11.dll`）没有符号可查，读法 `[推断]`：类型 4 块的排法取自 D3D11 建的共享纹理（开发板实测 `km_kmt_fact` 一类原文），旧式块全 0 时宽高与格式为 0。因此二维纹理按类型 4 写。D3D12 自建的对象不写类型 4（开发板实测 12 类对象都是类型 0，含 64×64 `R8G8B8A8_UNORM` 的普通、渲染目标与 UAV 纹理），这一支与它们没有可比的原文。
2. D3D 用户态驱动的 `OpenResource` 只收 `D3D10DDIARG_OPENRESOURCE` 的资源级私有数据，不收运行时私有数据：长度不小于 208 且描述块魔数为 `'D12S'` 时按描述块打开（`SharedDesc.h` 的 `SourceOf`，要求 `CROSS_API`），头部有效与否都一样；头部有效且标着呈现用途的表面与其余情形按 `RKG_SURF_PRIV` 头部打开（`Resource.cpp` 的 `OpenResource` 与 `OpenResourceWithSharedDesc`）。

`vkinterop -ext d3d11` 的 `vk_export_image_to_d3d11` 核这条路：`OpenSharedResource1` 之后核 `GetDesc` 并逐行比对内容。
- 运行时私有数据的格式没有公开文档，取自反汇编 `[推断依据：公开符号的函数名与开发板实测的 280 字节]`。运行时以 `Portable` 命名资源描述，堆与资源字段在 x86 与 64 位上布局相同。格式只对版本表里核实过的运行时照写；同族修订号（只差修订号）凭本进程活数据的比对结论写、凭块结构读，表外的运行时不写（见上），不按"格式随版本变动的可能性低"按原样写。

D3D12 打开方（`pfnOpenHeapAndResource`）打开描述块带 `VK_EXPORT` 的分配时：

- 第一次写一行本进程装载的 `D3D12Core.dll`：路径、版本、在版本表的哪一档（在表内写所依据的那一行；同族写 `same family as <那一行> (only the revision differs)`；表外写 `not in the verified table`）（`GetModuleHandleW` 与 `GetModuleFileNameW`，读已映射模块的版本资源，不读文件）。导出方按自己的系统运行时写那份数据，打开方装载的可以是另一份（例如应用带的 Agility 运行时），这一行用来对照。
- 运行时交来的形态与描述块不符时写一行原因：本驱动给 Vulkan 导出写的运行时私有数据总带资源块，按它打开时运行时都交来资源私有内存（二维纹理按资源打开，整块内存按堆打开并连带覆盖缓冲）；`hResource` 为空说明运行时没有按这份数据打开。原因行写分配句柄、描述块的 `resource_type`、`runtime hResource=NULL` 与 `runtime private data format may differ (D3D12Core <版本>)`，同一原因只写一次。打开仍然进行，返回值不变。
- 打开入口的参数里没有运行时还原的资源描述（`D3D12DDIARG_OPENHEAP_0003` 只有私有数据与句柄 [SDK: um/d3d12umddi.h 的 `D3D12DDIARG_OPENHEAP_0003`]），"描述块是整块内存而运行时要纹理"一类不符在打开方查不出。

运行时决定打开成堆或资源之后，D3D12 用户态驱动按资源级私有数据里的描述块打开，规则不变：魔数 `'D12S'`、版本 2、堆字段完整、`flags` 的已知位；描述块带资源时在偏移 0 上建出它，不带资源而运行时给了资源私有内存时拒绝。本驱动导出非专用内存时写覆盖整个堆的缓冲（与 D3D12 建 `ID3D12Heap` 时连带建的缓冲同一组字段），D3D12 打开它与打开自己建的共享堆经过同一段代码；专用于图像时描述块另带资源与布局字段，布局与共用布局函数逐项相同时 `CROSS_API` 置位，D3D 用户态驱动也能打开这张纹理。

`VK_EXPORT` 是描述块的已知位，D3D12 与 D3D 用户态驱动的核对收下它，打开不受影响。

### 资源块的对齐

二维纹理的资源块 `Alignment` 满足下列四条时写 4096（`D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT`），否则写 0（缺省对齐：单采样 64 KiB，多重采样 4 MiB）。判定是 `pan_wddm_rt_priv.h` 的 `pan_wddm_rt_priv_small_texture`：

1. 单采样。
2. 描述块的布局为 `UNDEFINED`（API 的 `UNKNOWN`）。
3. 不带渲染目标与深度模板。
4. 第 0 级在一层、一个平面上的字节数不超过 64 KiB：宽高各按块向上取整，再乘每块字节；块压缩格式按 4x4 块计，层数与级数不计入。

依据与理由：

- 四条取自 `D3D12_RESOURCE_DESC` 的文档（原文见[平台规则](platform.md#4-kib-小资源对齐的条件)），与 vkd3d-proton 的小资源判定、D3D12 前端回答放置对齐的门槛（`d3d12_layout_rules.h` 的 `D3D12_LAYOUT_SMALL_MIP0_MAX`）同一口径。
- 运行时私有数据里的资源描述就是打开方 `GetDesc` 读到的描述。不满足条件而写 4096 的描述是无效描述，运行时的各个入口都按无效处理：`GetCopyableFootprints` 的总数回 `UINT64_MAX`，打开方拿它建回读缓冲时被拒绝（见[排障](troubleshooting.md)）。
- 满足条件时必须写 4096，不能一律写 0：运行时以资源描述的 `Alignment` 作 `pfnCheckResourceAllocationInfo` 的 `AlignmentRestriction`。按缺省 64 KiB 对齐查到的大小按 64 KiB 取整，大于 PanVK 按图像实际字节数建的分配（64x64 `R8G8B8A8_SRGB` 对齐 0 时 65536、4096 时 20480，分配 20480）。
- 第 0 级超过 64 KiB 时只能按缺省对齐。开发板实测的一例查到的大小等于分配：256x256、7 级 `R8G8B8A8_UNORM` 的 `pfnCheckExistingResourceAllocationInfo` 回 `size=360448, alignment=65536`，分配 360448。

第 0 级字节数要用格式的块几何。描述块只记 DXGI 格式值，kmod 在 `pan_wddm_shared_desc.h` 里按 DXGI 格式自己回答块宽、块高与每块字节（`pan_wddm_shared_dxgi_block_geometry`；kmod 在 D3D12 前端之下，不包含前端的头文件）。D3D12 前端的单测逐个 DXGI 取值比对它与前端的资源代表，口径因此不会分叉。以下取值回答"未知"，按不满足条件写 0：

- `DXGI_FORMAT_UNKNOWN` 与表外取值。
- 四个深度格式：只有深度模板资源用它们，而深度模板资源本来就不取 4 KiB。
- `R1_UNORM`、`R8G8_B8G8_UNORM`、`G8R8_G8B8_UNORM`、`R10G10B10_XR_BIAS_A2_UNORM`：前端同样没有资源格式，PanVK 导出写进描述块的格式由 Vulkan 格式换算而来，换算不出这几项。
- 视频格式：前端回答放置对齐时同样只按 64 KiB。

缺省对齐总是有效的对齐，写 0 之后打开仍然成功。单采样、布局 `UNDEFINED`、不带渲染目标与深度模板的二维纹理只因块几何"未知"而写 0 时，`pan_wddm_rt_priv_pack` 在返回值里置 `PAN_WDDM_RT_PRIV_PACK_FORMAT_UNKNOWN`（头文件不写日志），kmod 建共享分配的调用处写一行原因，含格式值；同一原因只写第一次，原文见[参考](reference.md)。多重采样、带渲染目标等原因已经决定写 0 时，不写这一行。

## 各句柄类型的能力与互通范围

规范对 Win32 内存句柄的互通只规定一条：两个 Vulkan 实例按任一句柄类型共享时，驱动与设备的 UUID 都要相同 [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:674-683]。D3D11、D3D12 一侧能不能打开 Vulkan 导出的句柄，规范没有规定，由 `compatibleHandleTypes` 告诉应用"同一块内存还能当作哪些类型"。参考实现 Dozen 的内存本身就是 D3D12 堆，它对 `OPAQUE_WIN32` 报 `compatibleHandleTypes` 含 `D3D12_HEAP` 与 `D3D12_RESOURCE`，并报这两种可导出 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_device.c:1725-1765]。本驱动的内存不是 D3D12 建的：D3D12 能打开本驱动导出的 `OPAQUE_WIN32` 句柄，靠的是导出时另写 D3D12 认得的运行时私有数据（上一节），这种格式取自反汇编、没有公开文档，能力表因此仍按"`OPAQUE_WIN32` 只与自身兼容、D3D 的四种句柄只导入"报，不报 D3D12 句柄可导出；应用按 `OPAQUE_WIN32` 导出再交给 D3D12 打开是本驱动额外做到的互通，开发板判据核它。

| 句柄类型 | 报告 | 导入时核 | 导出时写 | 对方怎样打开 |
|---|---|---|---|---|
| `OPAQUE_WIN32`（0x2） | 缓冲与图像（任何图像类型、格式、平铺与基础查询报的采样数）：可导出、可导入 | 描述块的 `VK_EXPORT` 位（本驱动导出）；`allocationSize` 不大于分配 | 资源级私有数据（头部与描述块）与 280 字节运行时私有数据，`NtSecuritySharing`；D3D 表达不了的专用图像只写堆（"导出"一节） | 本驱动的 Vulkan 按同一描述导入；D3D12 按运行时私有数据打开成堆（非专用、只写堆）或资源（导出成资源的二维纹理）；D3D 用户态驱动按 `CROSS_API` 打开纹理 |
| `OPAQUE_WIN32_KMT`（0x4） | 同上 | 同上 | 同上，不带 `NtSecuritySharing`，交全局共享句柄 | 本驱动的 Vulkan；D3D12 的 `OpenSharedHandle` 只收 NT 句柄，打不开全局句柄 |
| `D3D11_TEXTURE`（0x8） | 二维图像：可导入、仅专用分配；缓冲不可导入；格式要在族表里，单平面、单采样，不带 `MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED` 与稀疏建图标志 | 头部（D3D 用户态驱动建），或按 D3D 用户态驱动的条件核的描述块（D3D12 建）；绑定时按描述重算布局 | 不导出 | — |
| `D3D11_TEXTURE_KMT`（0x10） | 同上 | 同上；互斥与同步对象按运行时私有数据另外打开 | 不导出 | — |
| `D3D12_HEAP`（0x20） | 缓冲与图像（不限图像类型、格式、平铺与采样数）：可导入 | 描述块（D3D12 建）；`allocationSize` 不大于分配 | 不导出 | — |
| `D3D12_RESOURCE`（0x40） | 二维图像（条件同 `D3D11_TEXTURE`）与缓冲：可导入、仅专用分配 | 描述块带资源；不带 `CROSS_API` 的纹理绑定时拒绝 | 不导出 | — |

- 查询、建图、专用导出与绑定导入的内存都调同一个判定入口 `panvk_ext_mem_win32_plan`，入口先查这张表（`panvk_ext_mem_win32_props`），再按句柄的类别判图像：可导出的两种不透明句柄只在"导出成资源"与"只写堆"之间选，从不拒绝；三种纹理句柄按上一节的 D3D 纹理条件判，不满足即不支持；`D3D12_HEAP` 是整块内存，可导入。查询把基础查询报的采样数逐位交入口，纹理句柄只留单采样。深度格式、视频格式与族表外的格式对三种纹理句柄不报导入。
- 六种 Win32 句柄的 `maxMipLevels` 与 `maxArrayLayers` 照基础查询报，不压成 1：不透明句柄的导入方与导出方按同一组建图参数各自得到相同的布局（D3D 表达不了的退回只写堆），纹理句柄按导入描述重算多级多层的布局（上一节）。压成 1 级 1 层只对 fd、dma-buf 与 Android 硬件缓冲保留，它们按 `VkImageDrmFormatModifierExplicitCreateInfoEXT` 的显式布局导入，显式布局只给一级一层。
- `requiresDedicatedAllocation` 与 `prefersDedicatedAllocation` 取表里这一列的 `DEDICATED_ONLY`（`panvk_ext_mem_win32_requires_dedicated`，图像与缓冲按各自一列），与查询报的特性出自同一张表 [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:817-824]。缓冲一列只有 `D3D12_RESOURCE` 带它；规范规定缓冲的 `requiresDedicatedAllocation` 只在句柄类型报 `DEDICATED_ONLY` 时为真、带 `SPARSE_BINDING` 时两项都为假 [参考: ext-src/vulkan-docs/chapters/resources.adoc:11209-11230]。缓冲建时记下 `VkExternalMemoryBufferCreateInfo` 的句柄类型，`vkGetBufferMemoryRequirements2` 换成建缓冲参数时把它接回去（运行时公共代码不带这个结构）。
- 多采样渲染到单采样的图像建图时另建各采样数的多采样图像，绑在同一块内存上；D3D 纹理句柄的内存只有 D3D 的单采样纹理，因此带这个标志的纹理句柄组合不报导入、建图拒绝。多采样图像任一张无法创建时 `vkCreateImage` 销毁已建的并返回该错误码，写一行原因（格式、尺寸、标志与采样数）。以不透明句柄导入这种图像的内存时，多采样子图像绑定不按描述块核（上一节"绑定时核对与按描述重算布局"）。
- 主机单测按族表的每个格式、两种深度格式、一种多平面格式与一维、三维图像，乘四组用途、两种平铺、六种句柄与三种建图标志，交叉核对"查询报可导出 ⇒ 建图与选定任一修饰符后的专用导出不被拒、打包成功"与"查询报可导入的纹理句柄 ⇒ 建图与绑定可导入"；导出打包与纹理句柄的绑定判定各按一级一层、7 级、6 层、7 级 6 层四种形状核一次。
- 导入的内存不再导出（`exportFromImportedHandleTypes` 为 0），理由见设计选择表。

### D3D11 一侧不可共享的组合

- `bc_optimal_import` 的 BC7 一项：D3D 用户态驱动对 `BC7_UNORM` 只报 `D3D11_FORMAT_SUPPORT2_TILED`（0x200），不报 `SHAREABLE`（0x400），运行时在调用驱动之前以 `E_INVALIDARG` 拒绝建共享纹理（开发板实测 `create_hr=0x80070057 format_support2=0x200`）。块压缩格式不在 D3D11.1 保证可共享与扩展共享的格式表里，能力与行为一致，探针按"不可共享"跳过这一项。
- 带 `D3D11_BIND_DEPTH_STENCIL` 与共享标志的纹理：D3D 用户态驱动按"即使扩展共享也不能共享"拒绝创建（D3D 用户态驱动日志 `CreateResource11: shared resource rejected: … BindFlags has DEPTH_STENCIL`），经 `pfnSetErrorCb` 交 `E_OUTOFMEMORY`（`UmdPolicy.h` 的 `SharedRejectDdiError`），应用得 `create_hr=0x8007000e`，设备不移除。
  - `CreateResource` 经 `pfnSetErrorCb` 可交的码：`E_OUTOFMEMORY`、`D3DDDIERR_DEVICEREMOVED`，`DXGI_DDI_ERR_UNSUPPORTED` 另指 `BltDXGI` 的 Remarks 所述情形，其余被运行时当作致命错误、故意让设备丢失 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d11ddi_createresource.md:81；ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:15-17]。开发板实测：交 `DXGI_DDI_ERR_UNSUPPORTED`（`0x887a0005`）时运行时报设备移除，同进程的 Vulkan 设备随后读到 `UINT64_MAX` 的栅栏值。
  - 这种建法本身也不合 D3D11 的规则（上面"建图"一节的深度格式一条），探针缺省不建，只核 Vulkan 一侧不报深度格式的 `D3D11_TEXTURE` 导入，判 `SKIP`；带 `-depth-share` 时建，核对 `create_hr` 是 `0x8007000e`、设备没有被移除。

## 时间线信号量

时间线类型在 Windows 上加三个 Win32 回调，结构照 dozen 的同步类型：

| 回调 | 行为 |
|---|---|
| `set_win32_export_params` | 收下安全属性、访问位与名字，当场 `D3DKMTShareObjects` 导出 NT 句柄留在对象上。安全属性与名字的生命周期仅到 `vkCreateSemaphore` 这次调用结束，因此不能留到首次导出再解引用 |
| `export_win32_handle` | 创建时已导出时只 `DuplicateHandle` 出一份副本交给应用；创建时没给导出参数时按匿名、`GENERIC_ALL` 导出一次 |
| `import_win32_handle` | 先按名字或按句柄打开，打开成功且读数不是 `UINT64_MAX` 后才拆旧载荷、换上打开的对象；两者同时给或都不给是应用的使用错误。任何一步被拒时旧载荷原样保留，读到 `UINT64_MAX` 时销毁刚打开的对象 |

- `vk_sync_init` 收到 `VK_SYNC_IS_SHAREABLE` 时用 `pan_wddm_fence_create_shared` 建，否则照现有建法，现有建法逐字节不变。
- 带导出参数时当场导出失败即创建失败：`set_win32_export_params` 写原因（状态、名字、访问位、安全属性、`bInheritHandle`），返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，`vkCreateSemaphore`、`vkCreateFence` 随之失败（规则见 [平台规则](platform.md#句柄的所有权)）。
- 创建时没给导出参数而第一次导出时缺省导出失败，写原因、返回 `VK_ERROR_UNKNOWN`。这是运行时失败，`vkGetSemaphoreWin32HandleKHR` 与 `vkGetFenceWin32HandleKHR` 的错误码只有 `VK_ERROR_TOO_MANY_OBJECTS`、`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_UNKNOWN` [参考: ext-src/vulkan-docs/xml/vk.xml:16481、16521]。两个运行时入口把类型回调交回的其它错误码一律换成 `VK_ERROR_UNKNOWN`；`DuplicateHandle` 失败返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。
- 导入的打开失败（含打开时设备已移除）与读到 `UINT64_MAX` 都返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`：`vkImportSemaphoreWin32HandleKHR` 与 `vkImportFenceWin32HandleKHR` 的错误码不含 `VK_ERROR_DEVICE_LOST` [参考: ext-src/vulkan-docs/xml/vk.xml:16487、16527]。
- 导入时按名字先 `D3DKMTOpenSyncObjectNtHandleFromName` 取得本进程的 NT 句柄，打开后关掉它。
- 二值信号量不提供 Win32 句柄，原因见 [README](README.md#信号量句柄)。
- KMT 句柄不提供：全局共享句柄的监视栅栏无法创建。
- 运行时的两个入口在调回调之前按 `vk_semaphore.h` 的判定函数核对，不合格时写原因行、返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`：
  - 导入：句柄类型是 KMT 或非 Win32 类型；暂时导入按句柄类型选不到类型（二值信号量）；永久载荷的类型不能导入这种句柄（二值信号量，或 `D3D12_FENCE` 导入非时间线）。规范要求句柄不合格时以这个错误码拒绝 [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:4988-4999]。暂时导入进时间线信号量另按 `VUID-VkImportSemaphoreWin32HandleInfoKHR-flags-03322` 写原因、返回 `VK_ERROR_UNKNOWN`。
  - 导出：句柄类型不是 `OPAQUE_WIN32` 或 `D3D12_FENCE`；载荷的类型不能导出；载荷建时没带导出信息、也不是导入来的（`VUID-VkSemaphoreGetWin32HandleInfoKHR-handleType-01126`）。这几种情况若交给运行时公共的 `vk_sync_export_win32_handle`，会触发其中的断言。
  - `VkExportSemaphoreWin32HandleInfoKHR` 出现而 `VkExportSemaphoreCreateInfo::handleTypes` 不含 `OPAQUE_WIN32` 与 `D3D12_FENCE` 时（`VUID-VkExportSemaphoreWin32HandleInfoKHR-handleTypes-01125`），写原因行，忽略这个结构，信号量仍然建成。

## 栅栏的奇偶编码

同步类型"栅栏类型"的载荷是一个监视栅栏。计数值为奇数表示已发信号，偶数表示未发信号。特征是 `BINARY | CPU_WAIT | CPU_RESET | CPU_SIGNAL | WAIT_ANY`，不带 `GPU_WAIT` 与 `TIMELINE`：二值信号量要求 `GPU_WAIT`，时间线信号量要求 `TIMELINE`，因此信号量不会选到它。

### 类型表的次序与建法

同步类型表的次序是时间线、栅栏类型、二值包装。运行时为每个栅栏选第一个满足 `BINARY | CPU_WAIT | CPU_RESET` 的类型，不带导出信息的栅栏也选到栅栏类型。原因：

- 规范允许把 Win32 句柄永久导入任何栅栏：`VkImportFenceWin32HandleInfoKHR` 的有效用法没有"栅栏须带导出信息建"一条，`OPAQUE_WIN32` 支持暂时与永久两种导入 [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:3191-3249]。
- 运行时的永久导入只能在栅栏建时选定的类型上做；选到没有 `import_win32_handle` 的二值包装时只能拒绝。
- 无参考，本驱动的设计。dozen 的同步类型表依次是 `dzn_sync_type`、二值包装与空类型 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_device.c:1164-1167]；`dzn_sync_type` 只声明时间线特征，不带 `BINARY` 与 `CPU_RESET` [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_sync.c:311-336]，栅栏因此选到没有 Win32 导入的二值包装，dozen 的栅栏不能永久导入 Win32 句柄。本驱动另设栅栏类型并排在二值包装之前，使规范允许的永久导入对任何栅栏都成立。
- 时间线必须排第 0 项：队列的内部同步与 utrace 按 `supported_sync_types[0]` 取时间线类型（`csf/panvk_vX_gpu_queue.c`）。

建法按 `VK_SYNC_IS_SHAREABLE` 二选一，与 dozen 按同一标志选 `D3D12_FENCE_FLAG_SHARED` 相同 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_sync.c:38-56]：

| 栅栏 | `VK_SYNC_IS_SHAREABLE` | 建法 |
|---|---|---|
| `VkExportFenceCreateInfo::handleTypes` 含 `OPAQUE_WIN32` | 置位 | `pan_wddm_fence_create_shared`（可共享，`Flags=0x83`） |
| 不带导出信息；暂时导入的临时载荷 | 不置位 | `pan_wddm_fence_create`（不共享，`NoGPUAccess`），不为每个栅栏建可共享对象 |

两种建法得到的都是 `NoGPUAccess` 的监视栅栏，奇偶编码相同。永久导入时载荷整个换成打开的共享栅栏，此后等待、复位与队列信号都作用在打开的对象上，导出方与导入方读写同一个计数值。

队列以外还有两处会用到栅栏类型：

- 稀疏绑定队列在绑定完成后用 `vk_sync_signal` 在 CPU 上发提交里的信号，其中可以有栅栏。因此栅栏类型声明 `CPU_SIGNAL`，CPU 信号与 GPU 信号按同一条奇偶规则取点，已发信号时的处理也相同。
- `vkQueueWaitIdle` 的内部同步取第一个 `BINARY | CPU_WAIT` 类型，即栅栏类型，按不共享的建法建，经队列信号后按奇偶等待。

### 点的取法

| 操作 | 当前值 `v` | 目标点 |
|---|---|---|
| 建 | — | 未发信号取 0；`VK_FENCE_CREATE_SIGNALED_BIT` 取 1 |
| GPU 信号（队列提交） | 偶数 | `v + 1` |
| GPU 信号、CPU 信号 | 奇数 | 写一次原因，不排信号，返回 `VK_SUCCESS` |
| CPU 等 | 任意 | 不小于 `v` 的最小奇数（偶数则 `v + 1`） |
| 复位 | 奇数 | CPU 信号到 `v + 1` |
| 复位 | 偶数 | 不变，不排信号 |
| 信号、等待读到 `UINT64_MAX` | — | 先按设备丢失返回 `VK_ERROR_DEVICE_LOST`，不参与奇偶判断 |
| 复位读到 `UINT64_MAX` | — | 不排信号，返回 `VK_SUCCESS`；栅栏保持 `UINT64_MAX`，之后的等待与查状态仍报设备丢失 |
| 复位时 CPU 信号失败、原语返回 `-ENODEV`（设备已移除） | 奇数 | 写一次原因，返回 `VK_SUCCESS` |

- 已发信号的栅栏再提交信号是应用的使用错误（规范要求提交时栅栏未发信号且没有排队的信号）。栅栏本来就处于已发信号状态，结果与排一次信号相同，因此写一次原因、不排信号、返回 `VK_SUCCESS`。返回错误会让队列按设备丢失处理，而二值包装在同一情形下仍然发信号、不丢设备。
- 复位不报设备丢失：`vkResetFences` 的错误码只有 `VK_ERROR_OUT_OF_DEVICE_MEMORY`、`VK_ERROR_UNKNOWN` 与 `VK_ERROR_VALIDATION_FAILED` [参考: ext-src/vulkan-docs/xml/vk.xml:15040]，设备丢失后错误码里没有 `VK_ERROR_DEVICE_LOST` 的命令仍须正常工作 [参考: ext-src/vulkan-docs/chapters/devsandqueues.adoc:3489-3494]。运行时的 `vkResetFences` 另把类型回调交回的 `VK_ERROR_DEVICE_LOST` 当作复位完成。
- 原因行写出场景、`hSyncObject`、当前值与返回码。每个场景（CPU 信号跳过、GPU 信号跳过、信号被拒、复位被拒、复位时设备丢失）各用一个去重站点，同一场景、同一返回码只写第一次，之后计数，累计次数到 2 的幂时补一行 `failed again`。等待读到 `UINT64_MAX` 不写行：这不是拒绝，等待原语读到同一个值时同样只返回设备丢失。应用在设备丢失之后轮询栅栏时，日志不会被重复行占满。

计算出的目标点为 `UINT64_MAX` 时拒绝，返回 `VK_ERROR_UNKNOWN`，不排信号。成立的条件是规范对 `VkFence` 的使用规则：发信号时栅栏须未发信号且没有排队的信号，复位时须没有排队的信号。因此导入方与导出方在这两个时刻读到的计数值都是稳定的，双方无需另记状态。

### 运行时入口

`vkImportFenceWin32HandleKHR` 与 `vkGetFenceWin32HandleKHR` 在调类型回调之前按 `vk_fence.h` 的判定函数核对，不合格时写原因行、返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`：

| 入口 | 拒绝的情形 |
|---|---|
| 导入 | 句柄类型是 `OPAQUE_WIN32_KMT`（查询侧对它报 0）或不是 Win32 栅栏句柄；暂时导入按句柄类型选不到类型；永久载荷的类型没有 Win32 导入 |
| 导出 | 句柄类型不是 `OPAQUE_WIN32`；当前载荷的类型没有 Win32 导出（例如交换链取图交来的暂时载荷）；载荷建时没带 `OPAQUE_WIN32` 导出信息、也不是导入来的（`VUID-VkFenceGetWin32HandleInfoKHR-handleType-01448`） |

- 导出的第三种情形若交给运行时公共的 `vk_sync_export_win32_handle`，会触发其中的断言，因此在入口先拒绝；类型的 `export_win32_handle` 回调对同一情形另有一道拒绝。
- 永久导入成功后载荷带 `VK_SYNC_IS_SHAREABLE`，可以再导出：按缺省参数（匿名、`GENERIC_ALL`）对打开的对象 `D3DKMTShareObjects` 一次，与 dozen 导出时间线同步对象时调 `CreateSharedHandle` 的做法相同。查询侧的 `exportFromImportedHandleTypes` 报 `OPAQUE_WIN32` 与此一致。
- `VkExportFenceWin32HandleInfoKHR` 出现而 `VkExportFenceCreateInfo::handleTypes` 不含 `OPAQUE_WIN32` 时（`VUID-VkExportFenceWin32HandleInfoKHR-handleTypes-01447`），写原因行，忽略这个结构，栅栏仍然建成。
- 句柄与名字的互斥、打开失败与读到 `UINT64_MAX` 由类型的 `import_win32_handle` 判定，次序与时间线信号量相同：先打开，成功后再拆旧载荷；被拒时旧载荷原样保留，栅栏仍可等待、复位与销毁。这几种情形都返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`，打开时设备已移除也一样。
- 导出时缺省导出失败返回 `VK_ERROR_UNKNOWN`，与时间线信号量相同。
- 入口的拒绝行用 `mesa_loge` 写：`vk_errorf` 在没有调试回调时什么都不写。栅栏与信号量的入口共用一张去重表（`vk_sync_win32_reject_first`），同一原因只写第一次，之后不再写。

暂时导入照 fd 一段的做法，先建临时载荷，导入成功后再换上。导入不转移句柄的所有权，应用自己 `CloseHandle`。

## 键控互斥的次序

`VkWin32KeyedMutexAcquireReleaseInfoKHR` 可以携带在 `VkSubmitInfo` 与 `VkSubmitInfo2` 的 `pNext` 上。`vkQueueSubmit` 与 `vkQueueSubmit2` 都在入口一层包住：不携带这个结构的提交原样交给运行时，携带它的提交按项切成若干段，连续不带结构的项合成一段，带结构的项单独一段。`vkQueueSubmit` 转 `VkSubmitInfo2` 时运行时不复制 `pNext`，因此入口自己按值复制结构再交下去。

一次调用在提交第一段之前失败时不留下生效的部分。调用按阶段执行（见下文"同一次调用里换键"），只有一个阶段时就是一次全成或全不成的调用。分三步：

1. 核对：每一项的结构本身、每个对象（导入记录、来源为 D3D 用户态驱动、两个句柄非 0）、同一数组内的重复；队列的组句柄、提交模式为立即模式、硬件调度未打开。然后按项序模拟持有状态：取得的对象此前不能已被持有，释放的对象此前必须已被持有（此前的提交取得，或本次调用里更早的项取得）。任何一条不合格都不调内核，返回 `VK_ERROR_UNKNOWN`。模拟时同时定出阶段的切分。
2. CPU 取得：每个阶段开始时，按项序、项内按 `pAcquireSyncs` 的次序逐个 `D3DKMTAcquireKeyedMutex2(key, 超时)` 取得这个阶段的全部键，得到每个对象的 `FenceValue`。第一个阶段在提交任何一项之前取得。取得期间不持锁：取得可能等到超时，持锁会挡住另一个线程的释放。任何一把取得失败，这个阶段已取得的按原键、原值释放，这个阶段一项都不提交。
3. 逐项提交。带结构的项的次序：
   1. 在本次提交的队列上下文上按旧式栅栏的标量值 `FenceValue` 排 GPU 等待。`FenceValue` 为 0 时不排。
   2. 提交这一项。
   3. 按 `pReleaseSyncs` 的次序处理每个释放对象：取得在另一个队列上时，先在本队列上 GPU 等待取得队列记下的提交点（见下文"跨队列释放"）；再在本上下文上排 GPU 信号到 `FenceValue + 1`；然后 `D3DKMTReleaseKeyedMutex2(key, FenceValue + 1)`。
   4. 取得了但不在本项释放清单里的对象保持持有，等后续提交释放。

每一项的次序固定为"GPU 等 → 提交 → GPU 信号 → CPU 释放"，与 D3D11 运行时相同。释放必须排在 GPU 信号之后：释放早于信号时，对方取得的值没有信号能推到，或者在本次工作完成之前就能访问。

一个阶段的键在提交这个阶段的任何一项之前全部取得，是为了满足 `vkQueueSubmit` 的错误语义：返回 `VK_ERROR_DEVICE_LOST` 以外的错误时，调用不能留下已经生效的部分。如果边取得边提交，后一项取得超时之前前一段已经交给 GPU，无法撤回。

### 同一次调用里换键

同一次调用里，前一项按键 K 释放、后一项又按同一键 K 取得同一对象时，两步合成"继续持有"：不调内核取得与释放，前一项不排信号，后一项不排等待；两项在同一队列上按提交次序执行。后一项的取得要等前一项的释放，不能提前到提交之前做。

前一项按键 K1 释放、后一项按另一个键 K2 取得同一对象时，后一项的取得要等别的持有方在两项之间按 K1 取得、按 K2 释放，同样不能提前到提交之前做。规范不禁止这种用法 [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2873-2925]。调用在后一项之前切成一个新的阶段：

- 前一个阶段按正常次序取得、提交、GPU 信号与释放，K1 的释放在这个阶段里做完。
- 新阶段从后一项开始；开始时取得这个阶段的全部键，再逐项提交。本项之前不带结构的项留在前一个阶段，先于取得提交。
- 前一项的释放已在更早的阶段里做完时不再切。
- 切分写一行信息（`… so the call is split before submit … (phase …)`），写出对象、两个键与两项的序号，不是拒绝。
- 新阶段开始时前面的段已经提交，此后的失败（含取得超时）按"已经提交了一段之后"的规则收尾，返回 `VK_ERROR_DEVICE_LOST`。

### 跨队列释放

旧式栅栏的 GPU 信号只排在本上下文已提交的工作之后，管不到另一个上下文上的工作。规范允许在一次提交里取得、在后一次提交里释放，两次提交可以在不同的队列上，因此持有状态除了取得时的 `FenceValue`，还记取得所在队列的组号与该队列上的一个提交点：

- 调用结束时仍持有的对象，在本队列的上下文上把队列的内部时间线（每个队列一个监视栅栏）信号到下一个点，记进持有状态。这个点排在取得那次调用的全部工作之后。
- 在另一个队列上释放时，先在释放队列的上下文上 GPU 等待取得队列的内部时间线到这个点，再排 GPU 信号与 CPU 释放。
- 取得之后又在取得队列上提交的、使用同一资源的工作，不在这个点之内；这部分与释放队列之间的次序由应用用信号量保证，与没有键控互斥时相同。
- 记点的信号失败时，返回 `VK_ERROR_DEVICE_LOST`，持有状态的点为 0；之后的跨队列释放写一行原因，不排等待。

两种句柄的导入取得互斥与同步对象的方式不同，之后的次序相同：

| 导入 | 互斥与同步对象从哪里来 |
|---|---|
| NT 句柄（`D3D11_TEXTURE`） | `D3DKMTOpenResourceFromNtHandle` 的 `hKeyedMutex` 与 `hSyncObject` 两个出参 |
| 全局共享句柄（`D3D11_TEXTURE_KMT`） | `D3DKMTOpenResource2` 没有这两个出参。资源的运行时私有数据（旧式或 D3D11 描述块）偏移 0x1C 非 0 时，0x20 与 0x24 是互斥与同步对象的全局句柄，kmod 以它们调 `D3DKMTOpenKeyedMutex2`（初始私有数据不给）与 `D3DKMTOpenSynchronizationObject`。这是 D3D12 运行时打开同类资源的做法（`CDevice::QueryAndOpenSharedResource`，见"D3D12 怎样打开导出的分配"一节的第 2 条）。开发板实测：D3D11 建的带 `SHARED_KEYEDMUTEX` 的 KMT 纹理运行时私有数据 104 字节、偏移 28 为 1，偏移 32 的 0x40000482 与偏移 36 的 0x400004c2 分别被这两个入口打开成功；不带键控互斥的同类纹理三项为 0 |

- 两次打开任一失败时导入失败，已打开的互斥关掉，与 D3D12 运行时在这两步失败时让打开失败相同。
- 运行时私有数据的块长度不合格，或标了键控互斥而句柄为 0 时，写一行原因，按不带键控互斥导入；之后带键控互斥的提交按"没有键控互斥句柄"拒绝。
- 回调传输（运行在 D3D 运行时之内）没有全局句柄的打开入口，按全局句柄导入在打开之前就被拒（原因行 `not supported by this transport (the callback transport has no global-handle entry)`），走不到打开键控互斥这一步。

### 失败路径

还没有提交任何一段时，调用没有留下生效的部分：

- 核对不过：返回 `VK_ERROR_UNKNOWN`，不调内核。
- 第一个阶段的取得失败：已取得的按原键、原值释放。取得超时返回 `VK_ERROR_UNKNOWN`，原因行写内存、键、超时与 `keyed mutex acquire timed out`；设备移除返回 `VK_ERROR_DEVICE_LOST`；互斥已被遗弃与其余失败返回 `VK_ERROR_UNKNOWN`（遗弃见下文）。取得超时不返回 `VK_TIMEOUT`：它不是 `vkQueueSubmit` 的返回码，应用会把它当作提交成功。
- 第一项的 GPU 等待失败：已排进上下文的等待留在那里（它们等的是取得时交回的值，会被前一个持有方的信号满足），已取得的按原键、原值释放，返回 `VK_ERROR_UNKNOWN`（设备移除为 `VK_ERROR_DEVICE_LOST`）。
- 第一段提交失败：工作没有排进去。失败那一项取得的对象先排 GPU 信号到 `FenceValue + 1`，再按原键、`FenceValue + 1` 释放；原因：它的 GPU 等待已经排在上下文上，下一个取得方等的值要有信号推到。其余已取得的按原键、原值释放。返回提交自己的返回码。

已经提交了一段之后，已提交的段不能撤回：

- 某一段的 GPU 等待或提交失败，或后面阶段的取得失败：其后的项不再提交，它们取得的键按上面的规则释放；已提交的项里合成"继续持有"、而接手的项没有提交的，补做那次释放（GPU 信号与 CPU 释放）；返回 `VK_ERROR_DEVICE_LOST`，原因行写已提交的段数。
- 提交之后的 GPU 信号失败：按取得时的值释放，让对方不必等一个不会到的值；跨队列等待失败同样处理；CPU 释放失败（内核返回失败类状态）只写原因，持有状态写回。这三种都返回 `VK_ERROR_DEVICE_LOST`：工作已经排进，状态无法恢复 [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2405-2413]。

返回 `VK_ERROR_DEVICE_LOST` 之前（含还没有提交时的设备移除）都把队列置为设备丢失（`vk_queue_set_lost`）。原因：应用的 `VkFence` 挂在这次调用的最后一段上，那一段可能没有提交；`vk_common_WaitForFences` 只在设备已丢失时提前返回，不置丢失时应用按 `UINT64_MAX` 等这个 `VkFence` 会一直等下去（规则见[平台规则](platform.md#取得与释放的返回状态)）。返回 `VK_ERROR_UNKNOWN` 的路径不置丢失。

释放时先在锁内清掉持有状态，再调内核释放；内核释放失败时把清掉的状态写回。原因：先释放再清状态时，另一个线程可能在两步之间取得并写下自己的持有，随即被清掉。

取得遇到遗弃（内核回 0x80～0xBF：前一个持有方没有释放就退出）按取得失败处理：

- kmod 的 `pan_wddm_kmod_keyed_mutex_acquire` 返回 `-EOWNERDEAD`，不写交回值，第一次写一行原因（句柄、键、状态、内核交回的 `FenceValue`）。
- PanVK 对被遗弃的那一把不排 GPU 等待、不排 GPU 信号、不调内核释放、不置持有，也不按交回的 0 或 0 + 1 伪造等待值与信号值；写一行原因（内存、键、项号，"应用应重建共享资源与键控互斥"），同一原因只写第一次。同一阶段里其余已取得的键照取得失败的收尾按原键、原值释放。
- 返回码照上面的收尾规则，不为遗弃另设一种：遗弃发生在第一个阶段（什么都没提交）时回 `VK_ERROR_UNKNOWN`，不置设备丢失；发生在后面的阶段（已经提交了一段）时按"后面阶段的取得失败"回 `VK_ERROR_DEVICE_LOST` 并置丢失，理由同上（应用的 `VkFence` 挂在没有提交的最后一段上）。
- 遗弃之后每一次取得都回遗弃状态，因此之后每一次带这把互斥的提交都同样拒绝；本模块不设法清除遗弃状态。

理由：

- 参考实现是 D3D11 运行时。`AcquireSync` 回 `WAIT_ABANDONED` 之后它不等待、不发信号、不释放，`ReleaseSync` 回 `DXGI_ERROR_INVALID_CALL`；DXGI 文档要求应用重建共享资源与键控互斥（[平台规则](platform.md#取得与释放的返回状态)）。
- 遗弃之后内核交回的 `FenceValue` 恒为 0，不是同步对象的当前值，也没有入口能读出当前值；按 0 等待、按 1 发信号与释放会把同步对象推回低于遗弃之前的值。遗弃之后另一个句柄也能同时取得，互斥已不成立；按"已取得"提交时双方会同时访问。
- `vkQueueSubmit` 只能返回 `VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY`、`VK_ERROR_DEVICE_LOST`、`VK_ERROR_UNKNOWN`、`VK_ERROR_VALIDATION_FAILED` [参考: ext-src/vulkan-docs/xml/vk.xml:14908]，`VK_KHR_win32_keyed_mutex` 没有为取得失败另定返回码 [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2872-2925、appendices/VK_KHR_win32_keyed_mutex.adoc]。遗弃不是内存不足，也不是应用的错误用法；设备仍可用（D3D11 一侧设备没有移除），第一个阶段不回 `VK_ERROR_DEVICE_LOST`。`VK_ERROR_UNKNOWN` 的定义："will be returned by an implementation when an unexpected error occurs that cannot be attributed to valid behavior of the application and implementation." [参考: ext-src/vulkan-docs/chapters/fundamentals.adoc:1524-1528]。另一个进程持有时退出属于这一情形，与取得超时、取得失败同一个返回码。

取得各返回状态的归类见[平台规则](platform.md#取得与释放的返回状态)。

释放的返回状态分四类：

- `STATUS_SUCCESS`：已释放。
- 遗弃一段 0x80～0xBF（开发板实测持有方遗弃过的互斥回 `STATUS_ABANDONED` 0x80）：已释放，持有状态不写回，写一行警告（内存、键、状态原值、取得与释放用的 `FenceValue`、累计次数），提交仍然返回 `VK_SUCCESS`，设备不置丢失。撤回没有提交的项时释放回这一段，同样按已释放处理，不写"撤回时释放失败"一行。
- `STATUS_DEVICE_REMOVED`：设备移除。
- 其余状态：失败类状态，以及其余成功类非 0 状态（`STATUS_TIMEOUT`、`STATUS_USER_APC`、`STATUS_ALERTED`、`STATUS_PENDING` 等）。没有释放，kmod 写一行原因（含 `nt=0x…`），按上面"提交之后的 CPU 释放失败"收尾：持有状态写回，回 `VK_ERROR_DEVICE_LOST`。

理由：头文件把 0x80～0xBF 留给"等待完成、互斥对象已被遗弃"，`STATUS_ABANDONED` 只报告这把互斥曾被持有方遗弃；把它当作失败时，持有状态被写回而内核已经放开互斥，设备被置为丢失，同一设备上之后的提交与等待全部返回 `VK_ERROR_DEVICE_LOST`。其余成功类非 0 状态表示等待没有完成或操作仍未完成（`STATUS_PENDING`），不说明互斥已经放开；按已释放处理时，本进程以为已放开而内核仍持有，另一方的取得会一直等下去。依据见[平台规则](platform.md#取得与释放的返回状态)。

释放回遗弃状态的警告行前 10 次每次都写，之后每 100 次写一次，行末写本原因的累计次数 `count=`。其余原因行（含取得遇到遗弃的原因行）只写第 1、10 次与此后每 100 次。

限制：

| 情形 | 行为 | 原因 |
|---|---|---|
| 系统打开硬件调度 | 物理设备不报 `VK_KHR_win32_keyed_mutex`，写一行原因；建物理设备时状态未定的回调传输在提交时写原因拒绝 | 键控互斥的同步对象是旧式栅栏，硬件队列仅收监视栅栏，CPU 侧也不能等待它（见[平台规则](platform.md#硬件调度下的键控互斥)） |
| 提交模式不是立即模式 | 写原因拒绝 | 延迟或线程提交时运行时返回时工作可能还没有交给内核，释放会早于工作 |
| 同一次调用里按键 K 释放、再按另一个键取得同一对象 | 在后一项之前切成新阶段，写一行信息；新阶段的取得失败返回 `VK_ERROR_DEVICE_LOST` | 后一次取得要等别的持有方，不能在提交之前完成；新阶段开始时前面的段已经提交，不能撤回 |
| `vkFreeMemory` 时仍持有 | 写一行警告，不释放 | 键控互斥句柄随导入的 BO 最后一次放时关闭；关闭句柄时系统会不会放弃这把互斥没有依据 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 二值信号量不提供 Win32 句柄 | 二值对象的"等待即复位"在监视栅栏上要另记下一个点；跨进程时等待方读不到对方已排队、未执行的信号，会提前放行 | 按栅栏的同一套奇偶编码给二值信号量出句柄 | [参考: src/vulkan/runtime/vk_sync_binary.h:40-46]；[参考: src/microsoft/vulkan/dzn_device.c:1122-1128] |
| 栅栏提供 `OPAQUE_WIN32`，按计数值的奇偶编码 | 栅栏的使用规则使"已发信号"在任何时刻都能由计数值的奇偶唯一读出，双方不需要另记状态 | 不提供外部栅栏（一致性测试的相应一组全部不支持） | [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:2218-2300] |
| 栅栏类型排在二值包装之前，全部栅栏都选它；建法按 `VK_SYNC_IS_SHAREABLE` 二选一 | 规范允许 Win32 句柄永久导入任何栅栏，运行时的永久导入只能在建时选定的类型上做；不带导出信息的栅栏建不共享对象；建与等待的开销与二值包装相同，复位已发信号的栅栏多一次 `D3DKMTSignalSynchronizationObjectFromCpu`（与 dozen 复位时的 `ID3D12Fence::Signal(0)` 相同 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_sync.c:100-108]） | 不带导出信息的栅栏选二值包装（永久导入被拒）；永久导入时另建共享载荷挂在栅栏上（运行时要另记替换过的永久载荷，复位与销毁都要改，与上游结构差得远） | 无参考，本驱动的设计：dozen 的栅栏选二值包装，不能永久导入 Win32 句柄 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_device.c:1164-1167]；建法二选一与 dozen 相同 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_sync.c:38-56] |
| 导入先打开、再拆旧载荷 | 打开失败或读到 `UINT64_MAX` 时旧载荷原样保留，对象仍可等待、复位与销毁；规范要求导入失败时实现不得让对象进入会导致程序终止或设备丢失的状态 | 先拆旧载荷再打开（dozen 的写法；打开失败后对象没有可用的载荷） | [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:3147-3156] |
| 内存的两种 KMT 句柄做导入与导出，信号量与栅栏的 KMT 句柄不做 | 内存的全局共享句柄由 `CreateShared` 不带 `NtSecuritySharing` 建出；监视栅栏按同一组标志建时图形内核返回 `STATUS_INVALID_PARAMETER` | 信号量改用旧式同步对象（硬件队列上能否等待与信号没有依据） | [SDK: shared/d3dkmthk.h:1612]；`pan_wddm_fence.c` 的建法注释 |
| 本驱动的导出标记是描述块 `flags` 的 `VK_EXPORT`（0x8），描述块升到第 2 版 | 公共头写 `reserved` 为 0，把标记藏在里面是第二份私有约定；正式的位写入三个读者共用的核对 | 保留 `reserved` 第 0 位作标记；把缓冲大小放入 `reserved` | `pan_wddm_shared_desc.h` 的 `PAN_WDDM_SHARED_DESC_F_VK_EXPORT` |
| 导出私有数据按 D3D12 默认堆的口径写：堆标志取运行时原值 `0x26`（CPU 可见 `0x2e`），非专用分配另带覆盖整个堆的缓冲（`Flags 0x90`、`ROW_MAJOR`） | D3D12 的打开方要求堆字段完整；运行时建 `ID3D12Heap` 时连带建这块缓冲，按 `ID3D12Heap` 打开时给驱动资源私有内存，描述块不带资源的打开被拒；堆标志的三个类别位是"允许"，0 表示三类都不允许 | 只写头部（D3D12 与 D3D 用户态驱动都打不开）；堆标志写 0、只写堆（开发板上打开回 `E_OUTOFMEMORY`）；D3D12 前端在描述块不带资源时也收下、留一个空资源（运行时按资源调用时没有可用的对象） | 开发板实测的 `pfnCreateHeapAndResource` 参数行与 `pfnOpenHeapAndResource` 拒绝行；[SDK: um/d3d12umddi.h 的堆标志字段] |
| 导出的图像资源标志按应用给的用途换算 | D3D12 打开方按资源标志选图像用途，D3D 用户态驱动按它换算 `BindFlags`；写 0 时打开得到的资源不能采样、不能渲染；驱动为元操作补的位是内部拷贝用的 | 固定写 0；固定写 `SHADER_RESOURCE \| RENDER_TARGET`（不能渲染的格式也要求颜色附件用途，打开方建图失败）；按补过元操作位的 `vk.usage` 换算（带传输用途的块压缩与 sRGB 图像写上 `RENDER_TARGET` 与 `UNORDERED_ACCESS`，打开方同样建图失败） | `panvk_ext_mem_win32_export_resource_flags`；`src/gallium/frontends/d3d10umd/common/SharedDesc.h` 第 6 步；`src/panfrost/d3d12/d3d12_layout_rules.h` 的 `image_params` |
| 绑定时换修饰符按建图的同一组条件核 | 建图按这组条件排除的修饰符（存储与主机拷贝用途下的 AFBC 等）换上之后，主机拷贝触发断言或拷错、存储图像写进 AFBC 数据；条件抽成一个函数由建图与绑定共用 | 只要共用布局函数认得描述的修饰符就换（原做法） | `panvk_image_mod_rules.h`；`panvk_host_copy.c` 对 AFBC 的断言 |
| 描述块来源按描述重算的总长与描述记的总长按 4 KiB 取整后比相等，头部来源只核不超过共享分配 | 打开方按显式行距重算，总长不按 4 KiB 取整，建侧隐式布局记的是取整后的值；取整后比相等既容下这一差，又不放过多记或少记一页；头部的行距 × 高对块压缩格式与 AFBC 不是总长；三个打开方调同一个 `pan_wddm_shared_layout_check` | 单级单层要求总长严格相等（误拒 D3D11 的块压缩共享纹理、AFBC 可显示资源与大小不是 4 KiB 倍数的 D3D12 隐式布局资源）；只核"不超过"（少记一页也收下） | `pan_wddm_shared_layout.h`；`pan_wddm_shared_layout_test` |
| 导出置 `CROSS_API` 时只在建图给了显式行距时才按显式布局比 | 与 D3D12 前端的约定相同，比较的是图像实际用的布局方式；打开方按描述里的行距显式重算，只差总长的取整，由"按 4 KiB 取整后相等"一条覆盖 | 一律把 WSI 行距当显式行距比（大小不是 4 KiB 倍数的单级图像不置 `CROSS_API`）；单级单层一律显式、比较时容忍 4 KiB 取整（要改两个前端共用的比较函数，D3D12 一侧随之改口径） | `panvk_image_shared_layout_diff`；`src/panfrost/vulkan/panvk_d3d12_image.c` 的 `panvk_d3d12_image_explicit_row_pitch` |
| 有描述块时按描述块判来源，没有时才看头部 | 描述块携带堆、资源与布局，D3D12 与本驱动的导出都靠它；头部只能说明 D3D 用户态驱动建的线性表面 | 一律先看头部（D3D12 建的非线性纹理与导出分配的头部可能全 0） | `panvk_ext_mem_win32_classify` |
| `D3D12_HEAP` 不要求描述块的 `HAS_RESOURCE` | 开发板上共享堆的描述块带 `HAS_RESOURCE`（运行时先在堆上放置了缓冲），按句柄类型判堆与资源才正确 | 要求 `D3D12_HEAP` 的描述块不带 `HAS_RESOURCE`（会拒掉合法的共享堆） | 开发板实测的描述块 `desc_flags` |
| D3D 用户态驱动建的纹理与 D3D12 建的资源，布局一律按导入描述用共用的 `pan_wddm_shared_layout` 重算，单级单层与多级 mip、多层同一条路 | 两个建侧按同一组属性调同一个函数，布局逐字节相同；与 DXVK、vkd3d-proton 按共享资源带的描述建对象同构 | 单级单层用 PanVK 的显式布局重建、多级或多层按建图布局核对（建图按 AFBC 时多级 mip 必然被拒，与建侧的线性布局对不上） | [参考: ext-src/dxvk/src/d3d11/d3d11_device.cpp:1443-1530]；[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:6873-6987]；`panvk_image.c` 的 `panvk_image_apply_shared_layout` |
| D3D11 的两种纹理句柄与 `D3D12_RESOURCE` 导入时不看 `allocationSize`，大小取共享分配 | 规范要求这三种句柄忽略 `allocationSize`、向系统查询大小；这三种资源的内存要求大小没有意义 | 与其余句柄一样核 `allocationSize` 不大于共享分配（`OPTIMAL` 图像按 AFBC 报的大小大于线性的共享分配，导入被拒） | [参考: ext-src/vulkan-docs/chapters/memory.adoc:1416-1423]；[参考: ext-src/vulkan-docs/chapters/resources.adoc:10549-10558] |
| 描述块不带 `CROSS_API` 的 D3D12 资源绑定时拒绝 | D3D12 前端只在布局与共用函数相同、且描述块通过共用核对时置这一位，不带时按共用函数重算会与建侧的数据错位；D3D 用户态驱动按同一位拒绝，三方规则一致 | 按导入方建图时的布局核修饰符与行距（多级时不能发现各级偏移不同） | `src/panfrost/d3d12/d3d12_shared.c` 的 `d3d12_shared_plan_finish` |
| 本驱动导出的分配与 `D3D12_HEAP` 不重算布局；导出的分配带二维纹理时核修饰符、行距与总长 | 规范要求导入方与导出方的建图参数相同；修饰符还受 `PANVK_DEBUG` 影响，两个进程可能选出不同布局，不核时数据错位而不报错；堆是整块内存，没有纹理描述 | 对所有导入一律重算（本驱动导出的只写堆没有描述可依）；不核（两侧设置不同时读出错位的数据） | `panvk_image_use_imported_layout`；`panvk_image_check_panvk_import` |
| 可导出成资源的图像建图时只在可共享布局表里选修饰符 | 查询报"可导出成资源"的组合，建出的修饰符要在表内，D3D 两侧才能按描述块打开成资源；单、双通道格式按全部修饰符选时会落到表外的 AFBC 变体 | 把描述块与两个 D3D 前端扩到任意 AFBC 标志（改动跨三个前端）；不限制、导出时退回只写堆（D3D 两侧打不开成资源） | `panvk_image_mod_rules_shareable_mods`；`pan_wddm_shared_desc.h` 的可共享布局表 |
| D3D 纹理句柄的 `LINEAR` 图像建图时按建侧的共享线性行距落位，绑定时布局不同即拒绝 | `vkGetImageSubresourceLayout` 在图像生命期内不变；句柄类型决定建侧，每种建侧的线性布局只由纹理参数决定 | 绑定时换成按描述重算的布局（绑定前后行距不同，违反规范）；`D3D12_RESOURCE` 的 `LINEAR` 一律不报可导入（行主序纹理的常见情形与 PanVK 的线性布局相同，不报会丢掉能用的组合） | [参考: ext-src/vulkan-docs/chapters/resources.adoc:5174-5175]；`panvk_image_mod_rules_import_linear_pitch` |
| 时间线信号量的导出参数在创建时导出 | 安全属性与名字的生命周期仅到 `vkCreateSemaphore` 结束，留到首次导出再解引用会读到已失效的指针 | 首次导出时再读创建参数（参考实现的写法，本项目的运行时结构不同） | `vk_wddm_sync_set_win32_export_params` |
| 打开共享栅栏先按 `NoGPUAccess=1`，被拒再按 `=0` | 本驱动自己建的栅栏两侧都是 `NoGPUAccess=1`；别的组件可能按带 GPU 地址的方式建，图形内核在标志不符时返回 `STATUS_INVALID_PARAMETER` | 固定按一种标志打开（一半的建侧打不开） | 开发板实测的两种打开返回码 |
| 键控互斥的 GPU 等待与信号用旧式栅栏的标量值 | 键控互斥的同步对象是旧式栅栏，接受 GPU 等待与信号，不接受 CPU 等待；现有监视栅栏原语填的是值数组，会把指针当作值 | 复用监视栅栏的 GPU 等待与信号原语 | 开发板实测的 `wait_cpu_nt`；[SDK: shared/d3dkmthk.h:5056-5064、5098-5108] |
| 键控互斥的持有状态记在内存对象上 | 旧式栅栏没有 CPU 映射，读不到当前值；规范允许一次提交取得、后一次提交释放，状态要跨提交保留 | 每次提交按同步对象的当前值推算 | `panvk_keyed_mutex.c` 的状态读写 |
| 键控互斥的入口包住运行时提交，并在 v1 入口复制结构 | 运行时的 `struct vk_queue_submit` 不带 `pNext`；`vkQueueSubmit` 转 `VkSubmitInfo2` 时不复制 `pNext`，结构到不了运行时的入口 | 改运行时的提交路径 | `csf/panvk_vX_gpu_queue_win32.c` 的 `panvk_per_arch(QueueSubmit)` |
| 导入的分配不导出 | 打开得到的资源句柄能否再共享，文档没有写，开发板上也没有验过 | 打开后按资源句柄再 `D3DKMTShareObjects` | `panvk_ext_mem_win32_props` 的 `exportFromImportedHandleTypes` |
| 内存的导出参数在 `vkAllocateMemory` 里共享 | 规范把 `VkExportMemoryWin32HandleInfoKHR` 挂在 `VkMemoryAllocateInfo` 上，`VkMemoryGetWin32HandleInfoKHR` 不收 `pNext`；安全属性与名字只保证到这次调用结束，带名字的对象在分配后就要能被别的进程打开 | 在第一次 `vkGetMemoryWin32HandleKHR` 时读导出参数（读不到，名字被丢掉，对象成了匿名对象） | [参考: src/microsoft/vulkan/dzn_device.c 的 dzn_device_memory_create，在分配时 `CreateSharedHandle`] |
| Win32 名字按会话换成完整对象路径，会话 0 用 `\BaseNamedObjects` | D3DKMT 的三个按名字入口收 `OBJECT_ATTRIBUTES`，没有根目录时只认完整路径；Win32 API 在会话 0 也按 `\BaseNamedObjects` 打开命名对象 | 一律加 `\Sessions\<n>\BaseNamedObjects\`（DXVK 与 vkd3d-proton 的写法，会话 0 的进程打不开） | [参考: ext-src/dxvk/src/d3d11/d3d11_resource.cpp 的 CreateSharedHandle]；[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c 的 d3d12_device_CreateSharedHandle]；[SDK: shared/d3dkmthk.h 的 D3DKMT_OPENNTHANDLEFROMNAME] |
| 导出时另写 280 字节的 D3D12 运行时私有数据，格式照 D3D12 运行时自己写的那一份 | D3D12 的 `OpenSharedHandle` 只按运行时私有数据判定打开成堆还是资源；没有它时按二维纹理打开，按 `ID3D12Heap` 打开回 `E_NOINTERFACE`，按 `ID3D12Resource` 打开得到空描述 | 只写资源级私有数据（开发板上两项都失败）；能力表报 D3D12 句柄可导出（格式没有公开文档，不作为能力报告） | 开发板 `D3D12Core.dll` 公开符号的 `CDevice::OpenSharedHandle`、`CDevice::QueryAndOpenSharedResource`、`CDevice::OpenResourceAndHeapImpl`、`CDevice::OpenExistingHeapFromAddressImpl`；`pan_wddm_rt_priv.h` |
| 全局句柄导入的键控互斥按运行时私有数据里的两个全局句柄打开 | D3D11 建带键控互斥的 KMT 纹理时把互斥与同步对象的全局句柄记在运行时私有数据里，D3D12 运行时打开同类资源时按它们打开 | 按规范不报 KMT 句柄的键控互斥能力（系统提供了取法，不报就是缺口） | `CDevice::QueryAndOpenSharedResource` 对 `D3DKMTOpenKeyedMutex2` 与 `D3DKMTOpenSynchronizationObject` 的两次调用；开发板 `km_kmt_fact` 的读数 |
| kmod 核头部的"行距 × 行数"时块压缩格式按块行算 | 块压缩格式的头部行距是一行 4x4 块的字节数 | 按像素行算（误拒 D3D11 建的 BC 共享纹理，开发板 64x64 BC1 的 16384 > 4096） | `pan_wddm_shared_dxgi_block_height`；[SDK: shared/dxgiformat.h] |
| `BC1_RGB` 按 `BC1_RGBA` 查族表 | DXGI 只有一种 BC1，两者字节布局相同 | 另立一族（DXGI 没有对应格式，导入与导出都会被拒） | [参考: ext-src/vulkan-docs/appendices/compressedtex.adoc:44-47] |
| 探针缺省不建共享深度纹理，只核 Vulkan 不报深度格式的 D3D11 导入（`-depth-share` 照旧建）；D3D 用户态驱动对不可共享组合改交 `E_OUTOFMEMORY` | D3D11.1 不许共享带 `D3D11_BIND_DEPTH_STENCIL` 的纹理；开发板上这样建会让运行时报设备移除，同进程的 Vulkan 设备随后丢失 | D3D 用户态驱动改为接受共享深度纹理（D3D11 的规则不要求，Vulkan 一侧也不报深度格式的导入） | [参考: ext-src/ms-win32-dxgi-formats-fl111/direct3d-11-1-features.md:150-247] |
| 查询、建图、导出、导入共用一个判定入口；不透明句柄的专用导出在 D3D 表达不了时退回只写堆 | 规范要求查询报可导出的组合建图与专用导出必须成功；四条路径各自判定时查询对不透明句柄无条件报可导出、导出却按格式与修饰符拒绝，多采样渲染到单采样加纹理句柄查询报可导入、建图失败 | 查询按导出能否写成 D3D 资源报（不透明句柄的 Vulkan 与 GL 互通因缺少 DXGI 格式而无法使用）；导出写不出资源时失败（与查询矛盾） | [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:817-829]；`panvk_ext_mem_win32_plan` |
| 导入内存的 `memoryTypeBits` 按分配的 CPU 可见性与 BO 标志剔除，导入时核 `memoryTypeIndex` | 规范要求导入的 `memoryTypeIndex` 是查询报的类型之一；D3D12 默认堆与带 `NO_CPU_VISIBLE` 的分配映射不了，报主机可见的类型时应用映射失败 | 报全部类型（原做法；应用按主机可见类型导入后映射失败） | [参考: ext-src/vulkan-docs/chapters/memory.adoc:1665-1669]；`panvk_GetMemoryFdPropertiesKHR` 的同一套剔除 |
| D3D11 纹理句柄带合格描述块时按 D3D 用户态驱动打开描述块来源的条件收下 | D3D11 能打开 D3D12 建的共享资源，两个打开方对同一份资源的规则应当一致；D3D 用户态驱动已能按描述块打开 | 带描述块即拒（与 D3D 用户态驱动的规则不对称） | `pan_wddm_shared_desc.h` 的 `pan_wddm_shared_desc_d3d11_check`（`SharedDesc.h` 的 `PlanOf` 调同一个函数） |
| 导出资源标志去掉 DXGI 格式做不到的用途并写原因，资源仍按其余用途写出 | 打开方按资源标志选图像用途，格式做不到的用途让 D3D12 打开方建图失败；去掉后其余用途仍可用 | 带上应用的全部用途（打开失败）；格式做不到时退回只写堆（丢掉可用的采样用途） | [参考: ext-src/ms-win32-dxgi-formats/hardware-support-for-direct3d-12-0-formats.md]；`d3d12_layout_rules_format_usage_mask` |
| 键控互斥先核对、取得一个阶段的全部键，再逐项提交；同一次调用里换键时切成阶段 | `vkQueueSubmit` 返回设备丢失以外的错误时不能留下生效的部分；规范不禁止同一次调用里按 K1 释放、按 K2 取得，换键的取得只能在前一项释放之后做 | 边取得边提交（后一项取得超时时前一段已交给 GPU）；换键时写原因拒绝（规范允许的用法被拒） | `ext-src/vulkan-docs/chapters/cmdbuffers.adoc` |
| 键控互斥取得超时返回 `VK_ERROR_UNKNOWN` | 在 `vkQueueSubmit` 的返回码之内；键控互斥一节没有定义超时的返回码 | 返回 `VK_TIMEOUT`（规范之外，应用当作提交成功）；返回 `VK_ERROR_DEVICE_LOST`（与事实不符） | `ext-src/vulkan-docs/xml/vk.xml` |
| 硬件调度打开时不报 `VK_KHR_win32_keyed_mutex` | 开发板实测：旧式栅栏排不进硬件队列，CPU 侧等待与信号都返回 `0xc000000d` | 照报扩展、提交时才失败 | 开发板实测 |
| 可共享布局只有一张表（线性、16x16 交错、AFBC 0x51 三行，各行的类别与行距对齐）与一个行距函数；描述块核对、共用布局函数、本驱动建图与导出、D3D12 建共享资源、D3D 用户态驱动都引用它 | 修饰符集合与行距口径各处各写一份时互相不一致，导出方写的描述块被打开方拒绝；D3D11 与 D3D12 两个创建方只建这三种，本驱动建图时限制到这三种即覆盖全部格式 | 把描述块与两个 D3D 前端扩到任意 AFBC 标志（改动跨三个前端，收益只是少数单、双通道格式导出时仍用 AFBC） | `pan_wddm_shared_desc.h` 的可共享布局表；`pan_wddm_shared_layout.c` 的 `pan_wddm_shared_wsi_row_pitch` |
| 三个打开方（D3D12 打开方、D3D 用户态驱动按描述块打开、本驱动绑定导入的内存）调同一组"能否按布局打开"的纯函数 | 打开方各自核对时口径不对称，同一份描述块在一侧接受、另一侧拒绝；纯函数只比六项事实并交回第一处差异（字段、记录值、重算值），拒绝行三方同一格式 | 各打开方各自比较（D3D12 打开方取记录值与重算值中较大的大小，掩盖差异） | `pan_wddm_shared_layout.h` 的 `pan_wddm_shared_layout_check`、`pan_wddm_shared_layout_check_head` |
| 运行时私有数据按系统 `D3D12Core.dll` 的版本分三档：核实版本照写照读；同族修订号（只差修订号）导出凭本进程活数据的逐双字比对一致才写，按全局句柄导入凭块结构校验读、打开失败降级为不带键控互斥导入；表外不写不读 | 格式没有公开文档，取自开发板上一份运行时的反汇编；按另一份运行时写会让 D3D12 按错误的形态打开。累积更新只换修订号，精确匹配让每次系统更新都降级两项能力；同族放行时写方有活数据比对、读方有结构校验与降级兜底，不靠"可能性低" | 精确匹配（每次累积更新都降级，直到新版本进表）；按"格式随版本变动的可能性低"对任何版本都写；同族直接当核实版本（写错时 D3D12 按错误形态打开，没有证据） | `pan_wddm_rt_priv.h` 的 `pan_wddm_rt_priv_runtime_class`、`pan_wddm_rt_priv_compare`；`pan_wddm_rt_version.c` 的本进程结论；[版本表](platform.md#运行时私有数据的版本) |
| 探针不替驱动补位：不调 `SetHandleInformation`，导出用例先在 Vulkan 一侧读回，期望值按规范与本驱动的设计写 | 探针替驱动补上缺口时，驱动的缺陷在开发板上表现为通过 | 探针按已知失败补用例、在驱动缺口处自行补位 | [testing.md](testing.md) 的结果行规则 |
