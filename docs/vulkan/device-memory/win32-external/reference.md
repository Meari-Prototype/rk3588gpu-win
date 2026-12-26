# Win32 外部内存与同步的参考

本文件列本模块的入口与返回码、拒绝原因原文、日志行、kmod 新增的函数与常量。做法与次序见 [design.md](design.md)，系统规则见 [platform.md](platform.md)。

## 入口与返回码

| 入口 | 行为 | 失败时返回 |
|---|---|---|
| `vkAllocateMemory`（带 `VkImportMemoryWin32HandleInfoKHR`） | 按六种句柄导入；句柄类型、导入参数、打开、来源、内存类型、大小依次判定。`memoryTypeIndex` 要在 `vkGetMemoryWin32HandlePropertiesKHR` 报的位里。D3D11 的两种纹理句柄与 `D3D12_RESOURCE` 不看 `allocationSize`，内存对象大小取共享分配按页取整；其余三种核 `allocationSize` 不大于共享分配 | `VK_ERROR_INVALID_EXTERNAL_HANDLE`；设备移除时 `VK_ERROR_DEVICE_LOST` |
| `vkAllocateMemory`（带 `VkExportMemoryAllocateInfo`） | 恰好一位 `OPAQUE_WIN32` 或 `OPAQUE_WIN32_KMT` 时建可共享分配并写私有数据 | `VK_ERROR_INVALID_EXTERNAL_HANDLE`；建分配失败时 `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| `vkGetMemoryWin32HandleKHR` | NT：交留存句柄的 `DuplicateHandle` 副本（继承位按导出参数的 `bInheritHandle`）；分配时带导出参数的已在 `vkAllocateMemory` 里共享，不带的在第一次调用时按匿名、缺省安全、`GENERIC_ALL` 共享并留存；KMT：交全局共享句柄 | `VK_ERROR_INVALID_EXTERNAL_HANDLE`；`DuplicateHandle` 失败时 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `vkGetMemoryWin32HandlePropertiesKHR` | 打开一次、核对来源，按分配的 CPU 可见性（描述块的堆 CPU 页属性、分配级 `NO_CPU_VISIBLE`）与 BO 标志报告内存类型位，再放掉这次打开 | `VK_ERROR_INVALID_EXTERNAL_HANDLE` |
| `vkGetBufferMemoryRequirements2`、`vkGetDeviceBufferMemoryRequirements` | 缓冲带 `D3D12_RESOURCE` 句柄类型（且不带 `SPARSE_BINDING`）时 `requiresDedicatedAllocation` 与 `prefersDedicatedAllocation` 为真，其余为假 | 无返回值 |
| `vkCreateImage`（带 `VkExternalMemoryImageCreateInfo`） | 六种句柄都收；带纹理句柄的仅收二维、单采样、`OPTIMAL` 与 `LINEAR`；格式要有 DXGI 对应 | `VK_ERROR_UNKNOWN`（`vkCreateImage` 的错误码不含 `VK_ERROR_INVALID_EXTERNAL_HANDLE`） |
| `vkBindImageMemory`（绑定到已导入的分配） | D3D 用户态驱动建的纹理与 D3D12 建的资源：核对偏移为 0 与导入描述，布局按描述用 `pan_wddm_shared_layout` 重算（单级、多级与多层同一条路），再交三个打开方共用的 `pan_wddm_shared_layout_check`（头部来源 `pan_wddm_shared_layout_check_head`）；`D3D12_HEAP` 只核偏移加总长；本驱动导出的不重算，描述块带纹理时按图像自己的布局交同一个核对；多采样渲染到单采样的多采样子图像不核 | `VK_ERROR_UNKNOWN`（`vkBindImageMemory`、`vkBindImageMemory2` 的错误码不含 `VK_ERROR_INVALID_EXTERNAL_HANDLE`） |
| `vkGetPhysicalDeviceImageFormatProperties2`、`vkGetPhysicalDeviceExternalBufferProperties` | 按属性表报告句柄类型与特性；表外类型回落现有的 fd 规则 | 图像查询对不支持的句柄类型返回 `VK_ERROR_FORMAT_NOT_SUPPORTED` |
| `vkGetPhysicalDeviceExternalSemaphoreProperties` | 由运行时的同步类型回调计算；时间线类型报告 `OPAQUE_WIN32` 与 `D3D12_FENCE` | 成功 |
| `vkImportSemaphoreWin32HandleKHR`、`vkGetSemaphoreWin32HandleKHR` | 时间线类型的 Win32 句柄导入导出；暂时导入先建临时载荷；句柄类型或载荷不合格时写原因拒绝，不断言 | 导入：`VK_ERROR_INVALID_EXTERNAL_HANDLE`（含打开时设备已移除与读到饱和值）；暂时导入进时间线信号量时 `VK_ERROR_UNKNOWN`。导出：使用错误 `VK_ERROR_INVALID_EXTERNAL_HANDLE`；缺省导出失败 `VK_ERROR_UNKNOWN`；`DuplicateHandle` 失败 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `vkCreateSemaphore`、`vkCreateFence`（带 `VkExport*Win32HandleInfoKHR`） | 当场按其中的安全属性、访问位与名字共享 | 共享失败时 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，对象不建出 |
| `vkGetPhysicalDeviceExternalFenceProperties` | 报告 `OPAQUE_WIN32`（不带导出信息的栅栏同一类型） | 成功 |
| `vkImportFenceWin32HandleKHR`、`vkGetFenceWin32HandleKHR` | 仅收 `OPAQUE_WIN32`；任何栅栏都能永久导入；暂时导入照 fd 一段；导出要求载荷按可共享建或是导入来的 | 导入：`VK_ERROR_INVALID_EXTERNAL_HANDLE`（含打开时设备已移除与读到饱和值）。导出：使用错误 `VK_ERROR_INVALID_EXTERNAL_HANDLE`；导出失败 `VK_ERROR_UNKNOWN`；`DuplicateHandle` 失败 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `vkQueueSubmit`、`vkQueueSubmit2`（带 `VkWin32KeyedMutexAcquireReleaseInfoKHR`） | 核对、取得全部键，再逐项 GPU 等待、提交、GPU 信号、释放；一段都没提交时失败不留下生效的部分；前项按一个键释放、后项按另一个键取得同一对象时在后项之前切成新阶段，新阶段开始时再取得 | `VK_ERROR_UNKNOWN`（核对不过、第一个阶段的取得超时与其余取得失败、未提交时的 GPU 等待失败）；`VK_ERROR_DEVICE_LOST`（取得时设备移除；已提交一段之后的任何失败，含后面阶段的取得失败；提交之后的 GPU 信号、跨队列等待、记点或释放失败），返回前把队列置为设备丢失；第一段提交失败时返回提交自己的返回码 |
| `vkFreeMemory` | 关留存的一份 NT 句柄；导入的分配只关本进程打开的句柄 | 无返回值 |

- 同一原因第一次写全文，之后仅计数，计数到 10 与 100 的倍数时再写一行带次数。来源判定与绑定时的核对按每个原因（`panvk_ext_mem_win32_status_name` 的每个短语）各一个计数；建图时的句柄类型、格式与行距各一组；导入参数一组；大小单独一组；导出单独一组。
- 导入的参数不合格时不调内核；打开失败由 kmod 写调用名、句柄或名字与返回码。

## 拒绝原因原文

### 来源判定

`panvk_ext_mem_win32_status_name` 交回的短语：

| 状态 | 原因短语 |
|---|---|
| 句柄类型不对 | `handle type is not exactly one of the six Win32 memory handle types` |
| 行距不满足对齐（头部按 64 字节；描述块按修饰符在可共享布局表里那一行的对齐：线性 64、16x16 交错 4、AFBC 0x51 16） | `row pitch is 0 or not aligned as its layout requires (the field reason names the alignment)`；字段原因写实际的对齐，例如 `is 0 or not a multiple of 16 bytes, the row pitch alignment of its modifier`，头部为 `is not a non-zero multiple of 64 bytes` |
| 行距装不下一行 | `row pitch is smaller than one row of pixels` |
| 大小不够（不透明句柄与 `D3D12_HEAP` 的 `allocationSize`，或绑定时的布局总长） | `allocationSize is larger than the shared allocation` |
| DXGI 格式未知或在族表外 | `DXGI_FORMAT_UNKNOWN or not in the format family table` |
| 格式不在族里 | `image format is not in the DXGI format family` |
| 不透明句柄不接受查询 | `handle type is opaque` |
| 不是单采样 | `imported D3D texture must be single-sampled` |
| 没有有效头部；或头部的 `MipLevels`、`ArraySize` 为 0（字段是这两项之一，短语 `is 0 in the RKG_SURF_PRIV header`） | `the resource has no valid RKG_SURF_PRIV header` |
| 没有合格描述块 | `the resource has no valid D3D12 shared description block` |
| 来源与句柄类型不符；D3D11 纹理句柄带的描述块不合 D3D 用户态驱动的打开条件（字段 `flags`、`resource_type`、`sample_count`、`plane_count`、`resource_flags`，短语例如 `is not a 2D texture, a D3D11 shared texture is one`、`has a depth stencil, cross adapter or protected content flag, which a D3D11 texture cannot share`） | `the handle type does not match the resource that was shared` |
| 描述块没有资源字段 | `the description block has no resource description` |
| DXGI 格式没有 pipe 格式 | `the DXGI format has no pipe format in the format family table` |
| 句柄与名字同时给出 | `both handle and name are given` |
| 两者都不给 | `neither handle nor name is given` |
| KMT 类型给了名字 | `a global share handle (KMT) does not take a name` |
| 图像不是二维 | `an imported D3D texture needs a 2D image` |
| 平铺不支持 | `an imported D3D texture or resource needs OPTIMAL or LINEAR tiling` |
| 没有纹理描述 | `the imported allocation has no texture (buffer or heap only)` |
| 宽高不同 | `the image extent differs from the imported surface` |
| mip、层或采样不同 | `the image mip levels, layers or samples differ from the imported surface` |
| 线性图像遇非线性导入 | `a linearly tiled image cannot use a non-linear imported layout` |
| 共用布局函数算不出布局 | `the shared layout function cannot lay out the imported description` |
| 修饰符不同（描述块来源字段 `modifier`，头部来源字段 `Modifier`，短语 `differs from the modifier of the layout this process uses`；修饰符不在可共享布局表内时短语 `is not in the shareable layout table`） | `the image layout modifier differs from the imported modifier` |
| 行距不同（字段 `row_pitch` 或 `Pitch`，短语 `differs from the mip 0 WSI row pitch of the layout this process uses`） | `the image row pitch differs from the imported row pitch` |
| 总长按 4 KiB 取整后与描述块记的不同（字段 `image_size`，短语 `differs from the size of the layout this process uses (both rounded up to 4 KiB)`），或头部来源的总长大于共享分配（字段 `Size`，短语 `the layout this process uses is larger than the shared allocation`） | `the image size differs from the imported layout size or is larger than the shared allocation` |
| 平面数、层距或平面 1 起点与描述块不同（字段 `plane_count`、`slice_pitch` 或 `plane1_offset`） | `the image plane count, layer pitch or plane 1 start differs from the imported description block` |
| 描述的修饰符与建图时选的不同，而图像按建图的条件不能用它（字段 `Modifier`，短语是不满足的那一条，例如 `the image has STORAGE or HOST_TRANSFER usage, which AFBC does not support`） | `the imported modifier cannot be used for this image` |
| 不是本驱动导出 | `the description block has no this-driver export marker` |
| 导出类型同时含两种 | `both OPAQUE_WIN32 and OPAQUE_WIN32_KMT are requested` |
| 导出类型不可导出 | `the handle type is not OPAQUE_WIN32 or OPAQUE_WIN32_KMT` |
| 导出图像格式无 DXGI 对应 | `the image format has no DXGI format in the format family table` |
| 导出图像不是单平面、单采样、非稀疏的二维纹理 | `the image is not a single-plane, single-sampled, non-sparse 2D texture` |
| 带纹理句柄的图像不是单平面 | `a D3D texture has one plane` |
| 带纹理句柄的图像带多采样渲染到单采样或稀疏建图标志 | `a D3D texture cannot carry multisampled-render-to-single-sampled or sparse images` |
| 导出图像修饰符不可携带 | `the image modifier is not linear, u-interleaved or AFBC 0x51` |
| 打包的描述块过不了核对 | `the export description block fails the shared description check` |
| Win32 句柄创建失败 | `the Win32 handle could not be created` |
| 按描述布局的图像绑定偏移不是 0 | `an image laid out from the imported description must be bound at offset 0 of the dedicated allocation` |
| 描述块不带 `CROSS_API`（绑定时；或 D3D11 纹理句柄导入时，字段 `flags`，短语 `has no CROSS_API bit, the creator's layout differs from the shared layout and cannot be reproduced`） | `the creator's layout is not the shared layout (CROSS_API is clear)` |
| 导入时选的内存类型这块分配给不了（字段 `heap_cpu_page_property`、`RKG_ALLOC_PRIV2.Flags`、`BO flags` 或越界的 `memoryTypeIndex`） | `the memory type needs host access the shared allocation does not give` |
| 导出的资源标志去掉了格式做不到的用途（只作降级原因，字段 `resource_flags` 的原值是去掉的位） | `the resource flags drop usages the DXGI format does not support` |

### 描述块逐字段核对

描述块由 `pan_wddm_shared_desc_check` 按不可信输入逐字段核，第一处不合格即返回。原因短语的写法与 [D3D12 共享堆与资源](../../../d3d12/sharing/shared-resources/reference.md)的字段表同一组，例如 `is not the D3D12 shared description block ('D12S')`、`is not 2`（版本）、`has unknown bits`、`is zero`、`is larger than the allocation`、`is not 0, 65536 or 4194304`、`texture width is 0 or above 16384`、`is more than the full mip chain`、`is not in the shareable layout table`、`is not a multiple of the row pitch alignment of its modifier`。

### kmod 的打开

| 字段 | 原因短语或日志内容 |
|---|---|
| `NumAllocations` | `D3DKMTQueryResourceInfo: global=0x… NumAllocations=…, only single-allocation resources import` |
| 资源级私有数据长度 | `ResourcePrivateDriverDataSize=…, expected 56..4096` |
| 分配级私有数据长度 | `TotalPrivateDriverDataSize=…, expected 48..4096` |
| 运行时私有数据长度 | `PrivateRuntimeDataSize=…, expected 0..…` |
| 头部（`VK_IMPORT` 档、无描述块） | `RKG_SURF_PRIV.Magic=…, expected …`、`Version=…`、`size WxH, expected both non-zero`、`Pitch=…, expected a non-zero multiple of 256`、`SampleCount=…, expected 1`、`Modifier=…, expected 0` |
| 头部的尺寸放不进分配 | `RKG_SURF_PRIV pitch=… x rows=… (height=…, format=…, block height …) = … > RKG_ALLOC_PRIV2.Size=…`；块压缩格式（DXGI 70～84、94～99）的行数按 4 行一块的块行算 |
| 分配级 `RKG_ALLOC_PRIV2` | `RKG_ALLOC_PRIV2 too short`、`Base.Magic=…`、`Base.Version=…`、`Size=0` |

## 日志行

以下各行除标明级别者外都用 `mesa_loge` 输出，带 `MESA: error:` 前缀。导入失败与拒绝行的计数规则见上文。

| 触发 | 日志行关键内容 |
|---|---|
| 导入的句柄类型、格式或行距被拒 | `panvk: vkAllocateMemory import rejected: handleType 0x8 (D3D11_TEXTURE_BIT), VkFormat 28, DXGI_FORMAT 0, row pitch 0, reason: … (this reason 3 times)` |
| 导入的来源被拒（按句柄） | `panvk: vkAllocateMemory import rejected: handleType 0x20 (D3D12_HEAP_BIT), handle 0x…, field ResourcePrivateDriverDataSize is 0x… (…), reason: … (this reason N times)` |
| 导入的来源被拒（按名字） | 同上，`handle` 换成 `name "<对象名>"` |
| 绑定时被拒 | `panvk: vkBindImageMemory imported memory rejected: handleType 0x8 (D3D11_TEXTURE_BIT), handle 0x0, field memoryOffset is 0x1000 (is not 0, but the imported texture starts at offset 0 of its dedicated allocation), reason: … (this reason N times)`；字段还有 `CROSS_API`、`Modifier`（共用布局函数算不出时，共用函数另写一行 `pan_wddm_shared_layout: …`）、共用核对报的 `modifier`、`plane_count`、`row_pitch`、`slice_pitch`、`plane1_offset`、`image_size`（头部来源为 `Modifier`、`Pitch`、`Size`）与建图核对的各字段 |
| 导入参数被拒 | `panvk: … rejected: handleType 0x4 (OPAQUE_WIN32_KMT_BIT), field handle is given, field name is NULL, reason: a global share handle (KMT) does not take a name` |
| 大小不够（导入时只对 `OPAQUE_WIN32`、`OPAQUE_WIN32_KMT`、`D3D12_HEAP`；绑定时对象写 `vkBindImageMemory imported memory`，字节数是布局总长） | `panvk: vkAllocateMemory import rejected: handleType 0x20 (D3D12_HEAP_BIT), 8192 bytes wanted, the shared allocation is 64x64 pitch 256 DXGI_FORMAT 28 with 4096 bytes requested (4096 in 4 KiB pages), reason: allocationSize is larger than the shared allocation` |
| 导入的内存类型被拒 | `panvk: vkAllocateMemory import rejected: handleType 0x20 (D3D12_HEAP_BIT), handle 0x…, field heap_cpu_page_property is 0x0 (is NOT_AVAILABLE, the shared heap is not CPU visible), reason: the memory type needs host access the shared allocation does not give (this reason N times)` |
| 导出被拒 | `panvk: vkAllocateMemory export rejected: export handleTypes 0x6, 1048576 bytes, VkFormat 0, modifier 0x…, field handleTypes is 0x6 (both OPAQUE_WIN32 and OPAQUE_WIN32_KMT are requested), reason: …` |
| 导出资源标志去位 | `panvk: vkAllocateMemory export written without some resource flags: export handleTypes 0x2, 65536 bytes, VkFormat 43, modifier 0x…, field resource_flags is 0x80 (are not supported by the DXGI format (RENDER_TARGET 0x1, UNORDERED_ACCESS 0x80)), reason: the resource flags drop usages the DXGI format does not support (this reason N times)` |
| 导出时取句柄类型不符 | `panvk: vkGetMemoryWin32HandleKHR rejected: … field handleType is 0x… (is not the handle type this memory was allocated for)` |
| 全局共享句柄为 0 | `panvk: vkGetMemoryWin32HandleKHR rejected: … field hGlobalShare is 0x0 (is 0, the allocation has no global share handle)` |
| `vkFreeMemory` 时仍持有键控互斥 | `panvk: VK_KHR_win32_keyed_mutex: memory 0x… is still held at vkFreeMemory (fence=…); the keyed mutex handle is closed with the imported BO` |
| 信号量的导出参数用在不可共享的对象上 | `vk_wddm_sync: set_win32_export_params on a sync created without VK_SYNC_IS_SHAREABLE: fence=0x…` |
| 信号量或栅栏创建时的导出失败（创建随之失败） | `vk_wddm_sync: the Win32 export at creation failed, the object is not created: status=… name=… dwAccess=0x… pAttributes=… bInheritHandle=… fence=0x… (VK_ERROR_OUT_OF_DEVICE_MEMORY)` |
| 信号量或栅栏导入同时给句柄与名字 | `vk_wddm_sync: import rejected: both handle=… and name=… are given (only one may be given), the payload hSyncObject=0x… is kept` |
| 信号量或栅栏导入两者都不给 | `vk_wddm_sync: import rejected: neither a handle nor a name is given, the payload hSyncObject=0x… is kept` |
| 信号量或栅栏导入读到饱和值 | `vk_wddm_sync: import rejected: the opened fence reads UINT64_MAX (TDR saturation = device lost), hSyncObject=0x…; the payload hSyncObject=0x… is kept (VK_ERROR_INVALID_EXTERNAL_HANDLE)` |
| 信号量或栅栏缺省导出失败 | `vk_wddm_sync: export_win32_handle: the default export failed: status=… fence=0x… (creation info had no Win32 export params)` |
| 栅栏导出时载荷不可共享（类型回调的一道） | `vk_wddm_sync: export_win32_handle on a sync created without VK_SYNC_IS_SHAREABLE: fence=0x…` |
| 栅栏入口拒绝 | `vkImportFenceWin32HandleKHR rejected: VkFence=… handleType=0x… flags=0x… sync type features=0x… sync flags=0x…, reason: … (later cases with this reason are not logged)`；`vkGetFenceWin32HandleKHR` 同格式，`flags` 为 0 |
| 信号量入口拒绝 | `vkImportSemaphoreWin32HandleKHR rejected: VkSemaphore=… semaphoreType=BINARY\|TIMELINE handleType=0x… flags=0x… sync type features=0x… sync flags=0x…, reason: … (…)`；`vkGetSemaphoreWin32HandleKHR` 同格式 |
| 暂时导入进时间线信号量 | `vkImportSemaphoreWin32HandleKHR rejected: VkSemaphore=… semaphoreType=TIMELINE handleType=0x… flags=0x…, reason: a timeline semaphore cannot take a temporary import (VK_ERROR_UNKNOWN; …)` |
| 建时导出参数结构多余 | `vkCreateFence: VkExportFenceWin32HandleInfoKHR ignored: handleTypes=0x…, reason: …`；`vkCreateSemaphore` 同格式 |
| 信号量导出复制失败 | `vk_wddm_sync: DuplicateHandle of the export handle failed: handle=… gle=…` |
| 栅栏的奇偶原因行 | `vk_wddm_fence: <场景>: hSyncObject=0x… current=… code=…`；场景有 `CPU signal skipped, already signaled`、`GPU signal skipped, already signaled`（已发信号时再发，不排信号，返回 `VK_SUCCESS`）、`CPU signal rejected`、`GPU signal rejected`（读到饱和值或目标点会算成饱和值）、`reset rejected`、`reset skipped, device lost (the fence keeps its value, waits report device lost)`（复位时 CPU 信号回 `-ENODEV`，`code=-19`）。每个场景、每个返回码只写第一次，累计次数到 2 的幂时写 `<场景> failed again: nt=0x…, N times so far` |
| 拆同步对象失败 | `D3DKMTDestroySynchronizationObject failed: nt=0x… hSyncObject=0x…` |

信号量与栅栏入口拒绝行的 `reason` 取自 `vk_fence.h`、`vk_semaphore.h` 的判定函数；两组入口共用一张去重表，同一原因只写第一次，之后不再写：

| 判定 | 原因短语 |
|---|---|
| 句柄类型是 KMT | `OPAQUE_WIN32_KMT is not supported (the driver's sync objects have no global share handle)` |
| 导入的句柄类型不是 Win32 类型 | `handleType is not a Win32 fence handle type`；信号量为 `handleType is not a Win32 semaphore handle type` |
| 暂时导入选不到类型 | `no fence sync type can import OPAQUE_WIN32`；信号量为 `no semaphore sync type of this semaphore type can import the handle type` |
| 永久载荷的类型不能导入 | `the fence sync type has no Win32 import`；信号量为 `the semaphore sync type cannot import this handle type (binary semaphores have no Win32 handle; D3D12_FENCE needs a timeline)` |
| 导出的句柄类型不对 | `handleType is not OPAQUE_WIN32`；信号量为 `handleType is not OPAQUE_WIN32 or D3D12_FENCE` |
| 载荷类型不能导出 | `the payload's sync type has no Win32 export`；信号量为 `the payload's sync type cannot export this handle type` |
| 载荷不可共享 | `the payload was created without OPAQUE_WIN32 in VkExportFenceCreateInfo::handleTypes and was not imported`；信号量为 `the payload was created without this handle type in VkExportSemaphoreCreateInfo::handleTypes and was not imported` |
| 建时导出参数结构多余 | `VkExportFenceWin32HandleInfoKHR is given but VkExportFenceCreateInfo::handleTypes has no OPAQUE_WIN32`；信号量为 `VkExportSemaphoreWin32HandleInfoKHR is given but VkExportSemaphoreCreateInfo::handleTypes has no OPAQUE_WIN32 or D3D12_FENCE` |

### 键控互斥

`mesa_logd` 的两行只在调试级输出。

| 触发 | 日志行关键内容 |
|---|---|
| 取得成功 | `panvk: VK_KHR_win32_keyed_mutex: acquire memory 0x… key=0x… fence=…`（调试级） |
| 释放成功 | `panvk: VK_KHR_win32_keyed_mutex: release memory 0x… key=0x… fence=…`（调试级） |
| 结构数组为空 | `pAcquireSyncs, pAcquireKeys or pAcquireTimeouts is NULL while acquireCount=…` |
| 同一对象出现两次 | `memory 0x… appears twice in pAcquireSyncs (indices … and …)`（释放清单一同） |
| 不是 Win32 导入 | `memory 0x… is not a Win32 import, so it has no keyed mutex` |
| 来源不是 D3D11 纹理 | `memory 0x… is not a D3D11 texture import (source …), which is the only source with a keyed mutex` |
| 没有键控互斥句柄 | `memory 0x… in pAcquireSyncs\|pReleaseSyncs has no keyed mutex handle: <原因> (handleType 0x…, h_keyed_mutex=0x… h_sync_object=0x…)`。`<原因>` 按导入时记下的三种写：资源不带 `the shared resource was not created with a keyed mutex`；系统运行时版本不在表内（或同族修订号上打开失败而降级）`the shared resource has a keyed mutex, but the import did not open it because the version of the system D3D12 runtime is not in the verified table of the runtime private data format (the import log line gives the version)`；运行时私有数据不合格 `the shared resource marks a keyed mutex, but the import did not open it because the runtime private data that carries its handles is malformed (the import log line gives the offset)`。三种各自只写第一次 |
| 已持有再取得 | `memory 0x… is already held, so submit … cannot acquire it again (key=0x…)` |
| 未持有却释放 | `memory 0x… is not held, so submit … cannot release it (key=0x…)` |
| 同一次调用里按一个键释放、再按另一个键取得同一对象（信息级，不是拒绝） | `memory 0x… is released with key=0x… by submit … and acquired with key=0x… by submit … of the same call; the acquire waits for another owner, so the call is split before submit … (phase …): earlier submits are made first, and a failure from here on returns VK_ERROR_DEVICE_LOST` |
| 后面阶段的取得失败 | `acquire for phase … (submits …..…) failed (…) after … segment(s) were submitted`，随后是"已提交一段之后失败"一行 |
| 队列没有组句柄 | `the queue has no WDDM group handle, so a keyed mutex wait cannot be queued on its context` |
| 提交模式不是立即模式 | `queue submit mode is …, not VK_QUEUE_SUBMIT_MODE_IMMEDIATE` |
| 硬件调度已打开 | `keyed mutex sync object is a legacy fence; hardware queues accept monitored fences only (hcontext=0x…)` |
| 取得超时 | `keyed mutex acquire timed out on memory 0x…: key=0x… timeout=… ms; submit … and the rest of the call are not submitted` |
| 取得失败 | `acquire failed on memory 0x…: key=0x… timeout=… ms ret=…; submit … and the rest of the call are not submitted` |
| 取得遇到遗弃（kmod 回 `-EOWNERDEAD`；错误级，按取得失败处理，同一原因只写第一次） | `memory 0x… key=0x…: keyed mutex was abandoned by its previous owner and is no longer consistent; the application should recreate the shared resource and keyed mutex; submit … and the rest of the call are not submitted` |
| GPU 等待失败 | `GPU wait failed on the legacy fence of memory 0x…: h_sync_object=0x… FenceValue=… ret=…` |
| 提交失败 | `submit … failed (…) after its keyed mutexes were acquired`；不带结构的一段为 `submit of items …..… failed (…)` |
| 已提交一段之后失败 | `a submit failed (…) after … segment(s) of this call were submitted; they cannot be withdrawn, so submits from … on are not made, their keyed mutexes are released and the call returns VK_ERROR_DEVICE_LOST` |
| GPU 信号失败 | `GPU signal failed on the legacy fence of memory 0x…: h_sync_object=0x… FenceValue=… ret=…` |
| 跨队列释放的 GPU 等待失败 | `GPU wait for the acquiring queue failed: memory 0x… acquired on context 0x… point=…, released on context 0x… ret=…` |
| 记提交点失败 | `cannot signal the internal timeline of context 0x… after a submit that keeps keyed mutexes held (ret=…); a later release on another queue cannot wait for this work` |
| 释放失败（内核返回失败类状态） | `release failed on memory 0x…: key=0x… fence=… ret=…` |
| 释放返回遗弃一段的状态 0x80～0xBF（警告级，按已释放处理；开发板实测持有方遗弃过的互斥回 0x80；`count=` 是累计次数） | `memory 0x… key=0x… released with status 0x… (the keyed mutex was abandoned by a previous owner; it is released), acquired FenceValue=… released FenceValue=… count=…` |

### kmod

| 触发 | 日志行关键内容 |
|---|---|
| 按全局句柄查询失败 | `D3DKMTQueryResourceInfo failed (global=0x…, nt=0x…)` |
| 按全局句柄打开失败 | `D3DKMTOpenResource2 failed (global=0x…, nt=0x…; query out: NumAllocations=… runtime=… resource=… total=…; open in: …; open out: hResource=0x… hAllocation=0x… total written=…) (N times)` |
| 按全局句柄打开成功 | `OpenResource2: imported WxH pitch P size S format F (global=0x…, hResource=0x… hAllocation=0x…, runtime=… resource=… total=… of … bytes) (N times)`（信息级） |
| 按全局句柄打开带键控互斥的资源时打开互斥失败（只写第一次） | `D3DKMTOpenKeyedMutex2 failed (resource global=0x…, keyed mutex global=0x…, nt=0x…, hKeyedMutex=0x…; later cases are not logged)`；导入失败。同族修订号时行末接 `; the runtime revision is not verified, so the resource is imported without a keyed mutex`，降级为不带键控互斥导入（导入成功） |
| 同上，打开同步对象失败（只写第一次） | `D3DKMTOpenSynchronizationObject failed (resource global=0x…, sync object global=0x…, nt=0x…, hSyncObject=0x…); closing the keyed mutex opened before it (later cases are not logged)`；导入失败。同族修订号时同上一行：行末接同一句，降级为不带键控互斥导入 |
| 同上，传输没有两个打开入口（只写第一次） | `OpenResource2: global=0x… carries a keyed mutex (global keyed mutex=0x… sync object=0x…) but this transport has no entry to open it (later cases are not logged)`；导入失败。同族修订号时同上：行末接同一句，降级为不带键控互斥导入 |
| 运行时私有数据的块不合格（只写第一次） | `OpenResource2: global=0x… runtime private data (… bytes) is malformed at offset …: …; the resource is imported without a keyed mutex (later cases are not logged)` |
| 可共享分配不写运行时私有数据（只写第一次） | `pan_wddm_kmod: shared allocation size=… gets no D3D12 runtime private data: its description block carries no resource (flags=0x…, heap … bytes), so D3D12 cannot open it (later cases are not logged)` |
| 可共享分配不写运行时私有数据：系统 D3D12 运行时表外、读不到版本，或同族修订号而本进程没有一致的比对结论（只写第一次） | `pan_wddm_kmod: shared allocation size=… gets no D3D12 runtime private data: the system D3D12 runtime "<路径>" <版本> (ms=0x… ls=0x…) is not in the verified table of the runtime private data format; this <32\|64>-bit process checks the runtime of its own bitness, and the opening process may be of the other bitness: D3D12 processes of the other bitness load "<另一份的路径>" <版本> (in the verified table\|same family, revision not verified\|not in the verified table); D3D12 OpenSharedHandle of this allocation returns E_NOINTERFACE for ID3D12Heap and an empty description for ID3D12Resource, Vulkan imports are not affected (later cases are not logged)`；读不到时第一个分号前为 `the version of the system D3D12 runtime "<路径>" cannot be read (<函数> failed, error=…)`，另一份读不到时为 `the runtime of the other bitness "<路径>" cannot be read (<函数> failed, error=…)`；同族修订号时第一个分号前为 `the system D3D12 runtime "<路径>" <版本> (ms=0x… ls=0x…) is same family as <表内一行的名字>, revision not verified`，另一种位数那一段之后再接本进程的情形：`; no D3D12-created shared object has been compared in this process yet`、`; a D3D12-created <buffer\|texture> compared different at 0x… (mine=0x… runtime=0x…)` 或 `; a D3D12-created <buffer\|texture> compared equal on system runtime <版本>, not on this one`；分配仍然建出 |
| 按全局句柄导入带键控互斥的资源，系统 D3D12 运行时表外或读不到版本（只写第一次） | `OpenResource2: global=0x… runtime private data (… bytes) is not read for a keyed mutex: <同上的版本原因>; the resource is imported without a keyed mutex and submits that acquire it are rejected (later cases are not logged)`；导入成功 |
| 可共享分配写运行时私有数据：系统 D3D12 运行时是同族修订号，本进程比对一致（警告级，只写第一次） | `pan_wddm_kmod: shared allocations get D3D12 runtime private data for an unverified revision: <同族原因>; a D3D12-created <buffer\|texture> imported in this process compared equal (<n> dwords) (logged once)`；之后照常写下一行的信息级行 |
| 按全局句柄导入带键控互斥的资源，系统 D3D12 运行时是同族修订号（警告级，只写第一次） | `OpenResource2: global=0x… keyed mutex handles are read from the runtime private data of an unverified revision (<同族原因>): unverified revision, structure check passed (later cases are not logged)`；块合格时才写，之后照常打开两个句柄 |
| 按 NT 句柄导入 D3D12 自建的共享对象之后的比对（本进程第一个可比对象，只写一次） | 一致（信息级）`pan_wddm_kmod: runtime private data compare: D3D12-created <buffer\|texture> hAllocation=0x… system runtime <版本> class=<verified\|same-family> result=equal compared=<n> (logged once)`；不同（错误级）同一行写 `result=different compared=<n> off=0x… mine=0x… runtime=0x…`。按比对规则不可比（不是 D3D12 自建、不在缓冲类与纹理类、长度不是 280）或系统运行时表外时不比、不写；比出的结论记作本进程的结论（`pan_wddm_rt_family_record`），同族修订号的导出按它取舍 |
| 可共享分配带运行时私有数据（信息级，只写第一次） | `pan_wddm_kmod: shared allocation size=… carries 280 bytes of D3D12 runtime private data (heap … bytes, D3D12 opens it as an ID3D12Heap\|an ID3D12Resource; later cases are not logged)` |
| 可共享二维纹理的 DXGI 格式块几何未知，运行时私有数据资源块的 `Alignment` 写 0（警告级，只写第一次） | `pan_wddm_kmod: shared texture size=… WxH DXGI format F: block geometry unknown, D3D12 runtime private data writes resource Alignment=0 (default alignment) instead of 4096 (later cases are not logged)`；只在单采样、布局 `UNDEFINED`、不带渲染目标与深度模板时写；分配与打开仍然成功 |
| 按名字取 NT 句柄失败 | `D3DKMTOpenNtHandleFromName failed (name="…", session=…, desired_access=0x10000000, nt=0x…, hNtHandle=…)`；`session` 是把名字换成对象路径时用的会话号 |
| 可共享分配的资源私有数据不合法 | `pan_wddm_kmod_bo_alloc_shared: size=… resource private data=… size=…, expected 56..4096 bytes (RKG_SURF_PRIV header plus an optional description)` |
| 建分配没有回资源句柄 | `D3DKMTCreateAllocation2 returned no resource handle for a shared allocation (…)` |
| 导出 NT 句柄的分配不是按 NT 建的 | `pan_wddm_kmod_bo_share_nt: bo=… handle=… hResource=… origin=… shared_nt=…, the allocation was not created with CreateResource\|CreateShared\|NtSecuritySharing (a global-handle allocation cannot be exported as an NT handle)` |
| `D3DKMTShareObjects` 失败 | `D3DKMTShareObjects failed (hResource=…, nt=0x…, cObjects=1 name=… session=… dwDesiredAccess=0x… SecurityAttributes=… nt_handle=…)` |
| 取得键控互斥失败 | `D3DKMTAcquireKeyedMutex2 failed (hKeyedMutex=…, key=…, timeout=… ms, nt=0x…)` |
| 取得遇到遗弃（内核回 `0x80`～`0xBF`，没有取得，返回 `-EOWNERDEAD`；只写第一次） | `D3DKMTAcquireKeyedMutex2 (hKeyedMutex=…, key=…, nt=0x…, FenceValue=…): keyed mutex abandoned by its previous owner; not acquired (later cases are not logged)` |
| 释放键控互斥失败（失败类状态；成功类非 0 状态不写这一行，由 PanVK 写警告） | `D3DKMTReleaseKeyedMutex2 failed (hKeyedMutex=…, key=…, FenceValue=…, nt=0x…)` |
| 关闭打开的键控互斥与同步对象（信息级） | `pan_wddm_kmod: closed the keyed mutex of the opened shared resource (hKeyedMutex=…, hResource=…)`，同步对象同格式 |
| 打开共享栅栏的两种标志都失败 | `D3DKMT_OpenSyncObjectFromNtHandle2 failed: handle=… nt_nogpu(Flags=0x80)=0x… nt_gpuaccess(Flags=0x0)=0x… hDevice=0x… hSyncObject=… (NoGPUAccess must match the creator's flags)` |
| 共享栅栏的打开或导出在本传输缺席 | `pan_wddm_fence_open_shared refused: … D3DKMTOpenSyncObjectFromNtHandle2 is a Windows D3D interop path …` |
| 硬件调度下拒绝旧式栅栏 | `pan_wddm_fence: legacy fence wait refused: the device uses hardware queues (hcontext=0x… handle=0x… FenceValue=…)`，信号原语同格式 |
| 旧式栅栏的等待或信号失败 | `D3DKMTWaitForSynchronizationObjectFromGpu failed: nt=0x… hContext=0x… ObjectCount=1 ObjectHandleArray=[0x…] FenceValue=…`；二版信号另写 `BroadcastContextCount`、`Flags` |

### 探针 `vkinterop`

D3D12 打开 Vulkan 导出的图像（`x_d3d12_*` 各格）与另两处取 `GetCopyableFootprints` 的子测试（`d3d12_tex`、`vk_export_image_to_d3d12`）写下列行。行首都是 `test=<子测试> item=<形状>`：

| 触发 | 行的其余内容 |
|---|---|
| 按 `ID3D12Resource` 打开之后、核对 `GetDesc` 之前（`x_d3d12_*`） | `desc dim=<Dimension> align=<Alignment> w=<Width> h=<Height> array=<DepthOrArraySize> mips=<MipLevels> format=<Format> samples=<SampleDesc.Count> quality=<SampleDesc.Quality> layout=<Layout> flags=0x<Flags>`；其后照旧一行 `GetDesc … match=<0\|1>` |
| `GetCopyableFootprints` 的总数为 `UINT64_MAX`（描述无效） | `footprints invalid total=0xffffffffffffffff subresources=<n>`，再逐子资源一行 `footprint sub=<s> offset=0x<Offset> width=<Width> height=<Height> row_pitch=<RowPitch> rows=<行数> row_bytes=0x<行字节>`（调用前数组清成 0，描述无效时运行时把它们填成全 1） |

总数为 `UINT64_MAX` 时探针不建回读或上传缓冲，失败原因写 `<形状> footprints invalid total=0xffffffffffffffff`（`d3d12_tex` 只写上面的行，结果为 0）。总数为 0 的原有判断保留。

键控互斥被遗弃的两项（`-ext d3d11`）写下列字段。状态值写 `0x%08x`，没有运行的一步写 `n/a`：

| 行 | 字段 |
|---|---|
| `test=s_km_holder_exit device_lost_before=0 …` | `vk_submit`、`vk_submit_again`：两次提交（`after_holder_exit`、`second_acquire`）的返回码，期望 `VK_ERROR_UNKNOWN`（`expected=VK_ERROR_UNKNOWN`）；`device_lost_after`：两次提交之后以 `vkQueueWaitIdle` 核的设备是否丢失（0 或 1，没有运行时为 -1）；`d3d11_acq_hr`、`d3d11_rel_hr`：两次提交之后本进程的 D3D11 设备按同一 NT 句柄打开纹理，对键 0 `AcquireSync`（2000 ms）与 `ReleaseSync` 的 `HRESULT` |
| `INFO test=km_abandon_fact …` | 原有字段之后加 `abandon_second_acq_nt`：遗弃之后第一个 D3DKMT 句柄取得、尚未释放时，按同一 NT 句柄另开的第二个句柄按键 0 取得的状态；`abandon_second_rel_nt`：第二个句柄取得时按交回值释放的状态 |

## kmod 新增的函数

声明在 `pan_wddm_xport.h`，实现在 `pan_wddm_kmod.c` 与 `pan_wddm_fence.c`。

| 函数 | 用途 | 返回 |
|---|---|---|
| `pan_wddm_kmod_bo_import_shared(dev, src, expected_size, mode, out)` | 按 NT 句柄、全局共享句柄或名字打开共享资源；交回 BO、表面描述、头部是否有效、资源级私有数据全文、分配级私有数据副本与两个键控互斥句柄 | BO 或空指针 |
| `pan_wddm_kmod_bo_import_shared_nt_handle(dev, nt_handle, expected_size, out_surf)` | 旧入口，改为上面函数的包装，口径为 NT 导入档 | BO 或空指针 |
| `pan_wddm_kmod_bo_close_keyed_mutex(dev, bo)` | 显式关掉导入资源带的两个句柄，此后最后一次放 BO 不再关 | 无 |
| `pan_wddm_kmod_bo_alloc_shared(dev, size, flags, nt, res_priv, res_priv_size, out_global_share)` | 建可共享分配；`nt` 为真时另置 `NtSecuritySharing`；`res_priv` 带合格描述块时另交 280 字节运行时私有数据 | BO 或空指针 |
| `pan_wddm_kmod_bo_share_nt(dev, bo, security_attributes, name, access, out_nt_handle)` | `D3DKMTShareObjects` 导出一个 NT 句柄 | 0、-1 |
| `pan_wddm_kmod_keyed_mutex_acquire(dev, h_keyed_mutex, key, timeout_ms, out_fence)` | 取得键控互斥，交回 GPU 同步对象当前值；返回状态按 `pan_wddm_keyed_mutex_status.h` 归类 | 0；内核回遗弃一段 `0x80`～`0xBF`（前一个持有方没有释放就退出）时没有取得，返回 `-EOWNERDEAD`，不写交回值；`-ETIMEDOUT`、`-ENODEV`、-1 |
| `pan_wddm_kmod_keyed_mutex_release(dev, h_keyed_mutex, key, fence)` | 释放键控互斥并把 GPU 同步对象推到 `fence`；返回状态按 `pan_wddm_keyed_mutex_status.h` 归类 | 0；内核回 0 以外的成功类状态（例如 `0x80`）时已释放，返回状态原值（正数）；`-ENODEV`；失败类状态 -1（仍持有） |
| `pan_wddm_fence_open_shared(dev, nt_handle, out)` | 打开共享栅栏：先 `NoGPUAccess=1`，回 `STATUS_INVALID_PARAMETER` 再按 `=0` | 0、`-ENODEV`、-1 |
| `pan_wddm_fence_open_shared_by_name(dev, name, out)` | 按名字取 NT 句柄并打开，临时句柄在返回前关闭 | 同上 |
| `pan_wddm_fence_export_nt_handle_ex(dev, fence, security_attributes, access, name, out)` | 带安全属性、访问位与名字导出栅栏的 NT 句柄；旧入口保留 | 0、-1 |
| `pan_wddm_fence_wait_legacy_from_gpu(dev, hcontext, handle, value)` | 按旧式栅栏的标量值排 GPU 等待；值为 0 时不调内核 | 0、`-ENODEV`、-1 |
| `pan_wddm_fence_signal_legacy_from_gpu(dev, hcontext, handle, value)` | 按旧式栅栏的标量值排 GPU 信号 | 同上 |
| `pan_wddm_fence_hw_sch_enabled(dev)` | 只读查询本设备是否已打开硬件调度 | 真或假 |

运行时私有数据的打包与解析是 `pan_wddm_rt_priv.h` 的两个纯函数：`pan_wddm_rt_priv_pack(desc, nt, out, out_size)` 按描述块写 280 字节（不写回 0；写了回 `PAN_WDDM_RT_PRIV_PACKED`，资源块 `Alignment` 因格式的块几何未知写 0 时另或上 `PAN_WDDM_RT_PRIV_PACK_FORMAT_UNKNOWN`；`nt` 为真时按 NT 句柄共享写），`pan_wddm_rt_priv_keyed_mutex(data, size, out_keyed_mutex, out_sync_object, bad_offset)` 取键控互斥与同步对象的全局句柄（回 `NONE`、`FOUND`、`MALFORMED`）。资源块 `Alignment` 的取法由同一文件的两个纯函数回答：`pan_wddm_rt_priv_mip0_bytes(desc)` 回第 0 级在一层、一个平面上的字节数（块几何"未知"时回 0），`pan_wddm_rt_priv_small_texture(desc)` 回能否写 4096（见 [design.md](design.md#资源块的对齐)）。第 0 级字节数用 `pan_wddm_shared_desc.h` 的 `pan_wddm_shared_dxgi_block_geometry(dxgi_format, out)`：按 DXGI 格式交回块宽、块高与每块字节，已知回 1，"未知"回 0 并交回 1x1、0 字节；`pan_wddm_shared_dxgi_block_height` 由它导出。

版本三档与比对规则也是 `pan_wddm_rt_priv.h` 的纯函数：`pan_wddm_rt_priv_runtime_row(i)` 交回版本表第 i 行（越界回空，唯一的一张表），`pan_wddm_rt_priv_runtime_known(ms, ls)` 在它上面精确匹配，`pan_wddm_rt_priv_runtime_class(ms, ls, ref)` 回 `VERIFIED`、`SAME_FAMILY` 或 `UNKNOWN` 并交回所依据的那一行；`pan_wddm_rt_priv_cmp_skip(off)` 回这个偏移的双字是否不比，`pan_wddm_rt_priv_cmp_class(desc)` 把描述块分成缓冲类、纹理类或不可比，`pan_wddm_rt_priv_cmp_own(cls, off, why)` 回这一类在这个偏移上是否有意不同，`pan_wddm_rt_priv_compare(desc, runtime_data, size, out)` 把描述块的打包与运行时的原文按这些规则逐双字比，回 `EQUAL`、`DIFFERENT`（`out` 交回第一个不同的偏移与两边的值）或 `NOT_COMPARABLE`（`out->why_not` 写原因）。本进程的比对结论在 `pan_wddm_rt_version.h`：`pan_wddm_rt_family_record(note)` 记下第一个结论（已有结论或结论为 `PENDING` 时回假，不改），`pan_wddm_rt_family_get()` 交回一份拷贝（还没有时 `verdict` 为 `PENDING`），`pan_wddm_rt_family_reset_for_test()` 供单测清掉。

传输层新增的入口：`query_resource_info`、`open_resource2`、`open_nt_handle_from_name`、`share_objects`、`acquire_keyed_mutex2`、`release_keyed_mutex2`、`open_keyed_mutex2`、`open_synchronization_object`；`destroy_keyed_mutex` 是原有入口。回调传输没有全局句柄与按名字的入口，调用时写原因拒绝。

## 常量

| 名称 | 值 |
|---|---|
| `PANVK_EXT_MEM_WIN32_OPAQUE_WIN32_BIT` | 0x2 |
| `PANVK_EXT_MEM_WIN32_OPAQUE_WIN32_KMT_BIT` | 0x4 |
| `PANVK_EXT_MEM_WIN32_D3D11_TEXTURE_BIT` | 0x8 |
| `PANVK_EXT_MEM_WIN32_D3D11_TEXTURE_KMT_BIT` | 0x10 |
| `PANVK_EXT_MEM_WIN32_D3D12_HEAP_BIT` | 0x20 |
| `PANVK_EXT_MEM_WIN32_D3D12_RESOURCE_BIT` | 0x40 |
| `PANVK_EXT_MEM_WIN32_PITCH_ALIGN_B` | 64 |
| `PANVK_EXT_MEM_WIN32_PAGE_B` | 4096 |
| `PAN_WDDM_SHARED_DESC_F_VK_EXPORT`（本驱动导出的标记，描述块 `flags`） | 0x8 |
| `PANVK_EXT_MEM_WIN32_EXPORT_HEAP_ALIGN` | 65536 |
| 导出的堆标志（CPU 不可见／可见） | 0x26／0x2e |
| `PANVK_EXT_MEM_WIN32_EXPORT_BUFFER_FLAGS`（覆盖整个堆的缓冲的资源标志） | 0x90 |
| `PANVK_EXT_MEM_WIN32_ALLOC_PRIV_FLAGS_OFFSET`（`RKG_ALLOC_PRIV2` 里 `Base.Flags` 的偏移） | 6 |
| `PANVK_EXT_MEM_WIN32_ALLOC_PRIV_F_NO_CPU_VISIBLE` | 0x1 |
| `PAN_WDDM_SHARED_RF_D3D11_UNOPENABLE`（`pan_wddm_shared_desc.h`；D3D11 一侧按描述块打开时不收的资源标志） | 0x46（深度模板、跨适配器、受保护内容） |
| `PAN_WDDM_SHARED_HEAP_FLAGS_KNOWN`（描述块核对认得的堆标志） | 0xFE（WDK 28000 `d3d12umddi.h` 的 `0x2`～`0x80` 七位） |
| `PAN_WDDM_SHARED_RESOURCE_FLAGS_KNOWN` | 0x3FFF（`0x1`～`0x2000`） |
| 图像用途到资源标志 | `SAMPLED`、`INPUT_ATTACHMENT` → 0x10；`COLOR_ATTACHMENT` → 0x1；`STORAGE` → 0x80；再按 DXGI 格式去掉做不到的位（design.md"私有数据"一节的格式清单） |
| `PAN_WDDM_SHARED_PRIV_MAX` | 4096 |
| `PAN_WDDM_SHARED_ALLOC_PRIV_BYTES` | 48 |
| 导出建分配标志（NT／KMT） | 0x43／0x3 |
| 全局共享句柄的访问位缺省值 | `GENERIC_ALL`（0x10000000） |
