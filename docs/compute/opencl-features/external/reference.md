# 外部内存与信号量的参考

- 文档号：`CMP-FEAT-EXTM`。

本文件写 rusticl 在 Windows 上按 NT 句柄导入外部内存与导入导出外部信号量的实现：报的扩展、句柄类型、接口、判定规则与拒绝原因的日志行。代码在 mesa 源码树的 `src/gallium/frontends/rusticl/`：`api/memory.rs` 与 `api/semaphore.rs` 收属性表与设备列表，`core/memory.rs` 与 `core/semaphore.rs` 解析句柄并输出拒绝原因，`core/context.rs` 按设备打开 gallium 资源，判定本身是 `rusticl_ext_mem_win32.h` 里的纯函数。

## 报的扩展

| 扩展 | 版本 | 报的条件 |
|---|---|---|
| `cl_khr_external_memory` | 1.0.1 | 设备的屏提供 `resource_from_handle`（导入用的入口）与 `get_device_luid`（屏在 WDDM 适配器上，NT 句柄指向的分配要在适配器上打开） |
| `cl_khr_external_memory_win32` | 1.1.0 | 与上一项同条件。NT 句柄只在 Windows 上存在 |

两项都加进 `CL_DEVICE_EXTENSIONS` 与 `CL_DEVICE_EXTENSIONS_WITH_VERSION`，判据是 `DeviceBase::are_external_memories_supported()`：Windows 上取屏的 `supports_external_memory_import()`，其它平台恒为假。板上的 panfrost 两个回调都有，报这两项；panfrost 只在内核接口层走 WDDM 后端时装 `get_device_luid`。x64 档的 llvmpipe 有 `resource_from_handle`、没有 `get_device_luid`，不报：它在 Windows 上用 null 软件 winsys，`displaytarget_from_handle` 恒回空，按 NT 句柄导入必失败。

- 非 Windows 构建不报，`clEnqueueAcquireExternalMemObjectsKHR` 与 `clEnqueueReleaseExternalMemObjectsKHR` 返回 `CL_INVALID_OPERATION`。
- 屏不提供入口时也不报，此时设备列表里的设备被拒，见[拒绝原因的日志行](#拒绝原因的日志行)。

## 三项查询

三者的返回值都是 `cl_external_memory_handle_type_khr` 数组，元素个数为 1 或 0。

| 查询项 | 查询对象 | 返回内容 |
|---|---|---|
| `CL_PLATFORM_EXTERNAL_MEMORY_IMPORT_HANDLE_TYPES_KHR` | 平台 | 平台上每台设备都能导入时是 `{0x2061}`，否则是空表 |
| `CL_DEVICE_EXTERNAL_MEMORY_IMPORT_HANDLE_TYPES_KHR` | 设备 | `{0x2061}` |
| `CL_DEVICE_EXTERNAL_MEMORY_IMPORT_ASSUME_LINEAR_IMAGES_HANDLE_TYPES_KHR` | 设备 | `{0x2061}`。按这个句柄类型导入的图像一律按线性布局解释，不再单独协商 |

## 句柄类型

| 取值 | 名字 | 收不收 | 说明 |
|---|---|---|---|
| `0x2061` | `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` | 收 | NT 句柄。D3D11 的共享资源经 `IDXGIResource1::CreateSharedHandle` 得到它 |
| `0x2062` | `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KMT_KHR` | 不收 | 旧式全局句柄 |
| `0x2069` | `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_NAME_KHR` | 不收 | 按名字打开，名字空间不归驱动管 |
| `0x2060` | `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_FD_KHR` | 不收 | fd 方式，Windows 上不存在 |
| `0x2067` | `CL_EXTERNAL_MEMORY_HANDLE_DMA_BUF_KHR` | 不收 | 同上 |

D3D11 纹理句柄与 D3D12 的堆、资源句柄属于另外的扩展（`cl_khr_external_memory_d3d11`、`cl_khr_external_memory_d3d12`），本实现不报这两项扩展，也不收这两种句柄。

四个不收的取值在 `clCreateBufferWithProperties` 与 `clCreateImageWithProperties` 里各有一个分支接住：分支调 `rusticl_ext_mem_win32_check_handle_type` 取回拒绝码，再按 `handle type is not CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` 写一行原因，最后回 `CL_INVALID_PROPERTY`。表里"不收"的四行都落到[拒绝原因的日志行](#拒绝原因的日志行)的第一行原因上，不静默。

## 接口

| 入口 | 作用 |
|---|---|
| `clCreateBufferWithProperties` | 属性表里带句柄类型键时按句柄导入缓冲，不再建分配 |
| `clCreateImageWithProperties` | 同上，导入成线性二维图像 |
| `clEnqueueAcquireExternalMemObjectsKHR` | 把对象交给 CL 使用。入队时把对象状态改为“由 CL 持有” |
| `clEnqueueReleaseExternalMemObjectsKHR` | 把对象交回另一侧。入队时把状态改回“不归 CL 持有” |

属性表：

| 属性 | 取值 | 说明 |
|---|---|---|
| `CL_MEM_DEVICE_HANDLE_LIST_KHR` | 设备表 | 可选。不给时句柄用于上下文里的每台设备，与 `cl_khr_external_semaphore` 相同。可以只列上下文的一部分设备，见[只列一部分设备](#只列一部分设备) |
| `CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` | 一个句柄值 | 一次只收一个。多设备上下文里同一个 NT 句柄用于设备表里的每台设备 |

句柄的所有权不随导入转移：导入成功后 NT 句柄仍归应用，应用不再需要时自己 `CloseHandle`。实现在导入时按句柄打开本进程的对象，之后不再用应用的句柄。规则与 Vulkan 的 Windows 句柄导入相同 `[参考: ext-src/vulkan-docs/chapters/memory.adoc:2496-2500]`；OpenCL 扩展规范原文本机没有，未核对条款。

两条入口都要求 `host_ptr` 为空：外部分配的布局由句柄那一侧定，本进程不给主机指针。带句柄类型键的调用上给 `host_ptr` 时按[拒绝原因](#拒绝原因的日志行)里的 `host pointer is given for an imported allocation` 拒绝。

## 导入的路径

1. `api/memory.rs` 认出属性表里的句柄类型键，把这一次调用标成导入；有设备列表却没有句柄类型键时拒绝。
2. `core/memory.rs` 的 `ext_mem_import_handles` 取出句柄，收一个句柄值，核设备列表里的每台设备：是有效设备、在上下文里、没有重复、屏能导入。
3. 标志、缓冲大小、图像形状与对象个数交给 `rusticl_ext_mem_win32.h` 的纯函数判，拒绝时写日志行。
4. `core/context.rs` 的 `import_buffer` 与 `import_texture` 按上下文的设备顺序，对设备表里的每台设备调 `PipeScreen::resource_import_win32_handle`，句柄类型是 `WINSYS_HANDLE_TYPE_WIN32_HANDLE`，modifier 为 0。
5. gallium 的 `resource_from_handle` 打开资源。回来的资源不拥有底层分配：最后一次释放只关本进程这次打开得到的句柄，D3D 侧的分配归建侧。

资源形状：

| 对象 | 目标与格式 | 尺寸 |
|---|---|---|
| 缓冲 | `PIPE_BUFFER`，`PIPE_FORMAT_NONE`，绑定 `PIPE_BIND_GLOBAL` | 宽度取调用方给的大小 |
| 图像 | 二维纹理，格式取 `cl_image_format`，绑定 `PIPE_BIND_SAMPLER_VIEW`，可写时加 `PIPE_BIND_SHADER_IMAGE` | 宽高取 `cl_image_desc`，深度与 array 各 1 |

## 只列一部分设备

多设备上下文里设备表可以只列上下文的一部分设备：

- 导入只在列出的设备上打开分配、建资源。没列出的设备上对象没有存储。
- `clEnqueueAcquireExternalMemObjectsKHR` 与 `clEnqueueReleaseExternalMemObjectsKHR` 的队列所在设备不在某个对象的设备表里时，回 `CL_INVALID_COMMAND_QUEUE` 并写原因 `device of the command queue is not in the CL_MEM_DEVICE_HANDLE_LIST_KHR the memory object was imported for` `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6088-6091、6186-6189]`。
- 其余命令（内核参数、读写、映射）排在没列出的设备上时，取资源失败回 `CL_OUT_OF_HOST_MEMORY`，并写原因 `the memory object has no storage on this device, it was imported with a CL_MEM_DEVICE_HANDLE_LIST_KHR that leaves this device out`，对象名 `memory object`，字段 `device of the command queue`，取值为设备对象的地址。
- 带 `CL_MEM_DEVICE_PRIVATE_ADDRESS_EXT` 的缓冲只为列出的设备取设备地址。

开发板与 x64 档的电脑上一个适配器只有一台 OpenCL 设备，这条路径只在同时启用多个驱动的多设备上下文里走到。

## 只收线性图像

导入的图像描述要同时满足：

- 类型是 `CL_MEM_OBJECT_IMAGE2D`。
- `num_mip_levels` 不超过 1。
- `image_array_size` 不超过 1。
- `num_samples` 为 0。
- `image_row_pitch` 与 `image_slice_pitch` 都为 0：布局由建侧定，导入方不按应用给的值重算。判的是应用给的原值：`clCreateImageWithProperties` 的入口在 `host_ptr` 为空时会把这两个值按宽高补齐，补齐后的值不参与这一判定，否则"应用传 0"会被误判成"带了行距"。
- 宽高都不为 0。

缓冲的大小要非 0，且装得进 32 位行宽：gallium 资源的宽度是 32 位。

## 拒绝原因的日志行

拒绝时向 stderr 写一行，格式固定：

```
rusticl: <对象>: <字段> = <取值> rejected: <原因> (count <次数>)
```

同一对象、同一字段、同一原因只在第一次出现时写全，之后只计数，第 1000 次、第 2000 次这类整千次再写一行。样例：

```
rusticl: clCreateBufferWithProperties: size = 0 rejected: buffer size is zero (count 1)
rusticl: clCreateBufferWithProperties: flags = 32 rejected: mem flags ask for a host pointer on an imported allocation (count 1)
rusticl: clCreateImageWithProperties: image_desc = 4342 rejected: image type is not CL_MEM_OBJECT_IMAGE2D (count 1)
rusticl: clCreateImageWithProperties: image_desc num_mip_levels = 4 rejected: image has more than one mip level (count 1)
rusticl: clEnqueueAcquireExternalMemObjectsKHR: memory object = 140723106439296 rejected: memory object was not created from an external handle (count 1)
rusticl: clEnqueueAcquireExternalMemObjectsKHR: memory object = 140723106439296 rejected: memory object was created from a D3D11 resource, use the cl_khr_d3d11_sharing acquire and release (count 1)
```

对象名取调用方入口的名字，字段名取被拒的那一项，取值按有符号 64 位整数写（句柄、指针、地址也按整数写）。

原因文字分两组。判定头里的一组随拒绝码返回：

| 原因文字 | 什么情况 |
|---|---|
| `handle type is not CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR` | 句柄类型不是 NT 句柄 |
| `handle is null` | 句柄为空 |
| `mem flags ask for a host pointer on an imported allocation` | 标志带了 `CL_MEM_USE_HOST_PTR`、`CL_MEM_ALLOC_HOST_PTR` 或 `CL_MEM_COPY_HOST_PTR` |
| `buffer size is zero` | 缓冲大小为 0 |
| `buffer size does not fit a 32 bit resource width` | 缓冲大小超过 32 位行宽 |
| `image type is not CL_MEM_OBJECT_IMAGE2D` | 图像类型不是二维 |
| `image is not single mip, single array layer and multisample free` | 图像描述不是单 mip、单 array、无多重采样，或者宽高为 0 |
| `image row or slice pitch is set, the layout comes from the importer` | 图像带了行距或层距 |
| `number of memory objects is zero while the object list is not NULL` | acquire 或 release 的对象个数为 0，对象表却不为 NULL，`CL_INVALID_VALUE`（D3D11 的 acquire 与 release 同用这一判定） |
| `object list is NULL while the number of memory objects is not zero` | 对象个数大于 0，对象表却为 NULL，`CL_INVALID_VALUE`（同上） |
| `memory object was not created from an external handle` | 对象不是按句柄导入来的，`CL_INVALID_MEM_OBJECT` |
| `memory object was created from a D3D11 resource, use the cl_khr_d3d11_sharing acquire and release` | 对象由 `clCreateFromD3D11Texture2DKHR` 建，`CL_INVALID_MEM_OBJECT`。它在内部也走按句柄导入的路径，但句柄由实现取，不是应用按外部句柄导入的；取得与释放归 `clEnqueueAcquireD3D11ObjectsKHR` 与 `clEnqueueReleaseD3D11ObjectsKHR`：这两个入口做 D3D11 一侧的同步，外部内存的入口不做，收下它会把两组入口共用的"已由 CL 持有"置真，内核入队的取得检查随之放行 |
| `device of the command queue is not in the CL_MEM_DEVICE_HANDLE_LIST_KHR the memory object was imported for` | acquire 或 release 的队列所在设备不在对象导入时的设备表里，`CL_INVALID_COMMAND_QUEUE` |

属性表与状态机的一组由 `core/memory.rs` 与 `api/memory.rs` 直接写：

| 原因文字 | 什么情况 |
|---|---|
| `device list is given without a handle type property` | 给了 `CL_MEM_DEVICE_HANDLE_LIST_KHR` 却没有句柄类型键 |
| `more than one handle is given for the device list` | 一次给了不止一个句柄值 |
| `the handle type property takes exactly one handle` | 句柄类型键的值个数不是 1 |
| `device is not a valid device` | 设备列表里不是有效设备 |
| `device is not one of the devices in the context, or is listed more than once` | 设备不在上下文里，或者重复出现 |
| `device cannot import an external memory handle` | 该设备的屏不能导入 |
| `host pointer is given for an imported allocation` | 导入的调用给了 `host_ptr` |
| `image has more than one mip level` | 图像给了不止一级 mip |
| `the memory object array holds a value which is not a memory object` | 对象表里有一项不是内存对象，`CL_INVALID_MEM_OBJECT` |
| `memory object belongs to a context that does not contain the device of the command queue` | 对象所属的上下文不含队列的设备，`CL_INVALID_COMMAND_QUEUE` |
| `memory object is not from the context of the command queue` | 对象属于另一个含队列设备的上下文，`CL_INVALID_CONTEXT`（规范的错误表没有这一条，照对象与队列上下文不符时的通常做法） |
| `memory object is already acquired, or is listed more than once` | acquire 重复，或同一对象列了两次，`CL_INVALID_VALUE` |
| `memory object is not acquired, or is listed more than once` | release 一个不归 CL 持有的对象，或同一对象列了两次，`CL_INVALID_VALUE` |
| `the memory object has no storage on this device, it was imported with a CL_MEM_DEVICE_HANDLE_LIST_KHR that leaves this device out` | 命令排在对象导入时设备表没列出的设备上，`CL_OUT_OF_HOST_MEMORY` |

## acquire 与 release 的参数

`clEnqueueAcquireExternalMemObjectsKHR` 与 `clEnqueueReleaseExternalMemObjectsKHR` 的判定，错误码取自两个入口的错误表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6084-6100、6182-6198]`：

| 情况 | 结果 |
|---|---|
| `num_mem_objects` 为 0 且 `mem_objects` 为 NULL | `CL_SUCCESS`：排一条空命令，等事件表里的事件做完后完成，更新完成事件 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6078-6080、6176-6178]` |
| `num_mem_objects` 为 0 而 `mem_objects` 不为 NULL，或大于 0 而为 NULL | `CL_INVALID_VALUE` |
| 对象表里有一项不是内存对象 | `CL_INVALID_MEM_OBJECT` |
| 对象所属的上下文不含队列的设备 | `CL_INVALID_COMMAND_QUEUE` |
| 对象属于另一个含队列设备的上下文 | `CL_INVALID_CONTEXT`（规范没有这一条） |
| 对象不是应用按外部句柄导入的（含由 D3D11 资源建的对象） | `CL_INVALID_MEM_OBJECT` |
| 队列所在设备不在对象导入时的 `CL_MEM_DEVICE_HANDLE_LIST_KHR` 里 | `CL_INVALID_COMMAND_QUEUE` |
| 重复 acquire、未 acquire 就 release，或同一对象在表里出现两次 | `CL_INVALID_VALUE`。规范把重复 acquire 与重复 release 定为由实现决定的行为 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:6060-6062、6157-6159]`，本实现拒绝 |

每种拒绝都写一行原因，原因文字见上面"拒绝原因的日志行"。

## 同步

acquire 与 release 只把一条命令排进队列，不导入栅栏：等待外部栅栏的入口在 `cl_khr_external_semaphore` 一侧。acquire 排在它之前的命令之后，release 排在它之前的 CL 命令之后，两侧的先后由队列顺序与完成事件表达。

因此外部写入的数据可见性不由这两个入口保证：队列顺序只把 CL 自己的命令串起来，另一侧在 CL 队列之外写的字节什么时候落进同一份分配，队列看不见。要按"另一侧写完、CL 才读"用，得两侧各走一次栅栏：D3D11 那一侧在写完的命令后把可导出的监视栅栏推到点 v，CL 这一侧在 acquire 之前的队列里等这块栅栏，提交才排在点上；反过来 release 之后要把 CL 的命令落完，由 CL 这一侧把同一块栅栏推到点 w，D3D11 一侧在后续命令前等 w。栅栏的建法、导法与二值语义见 [design.md › 测试程序一侧怎么建共享栅栏](design.md#测试程序一侧怎么建共享栅栏) 与 [design.md › 二值信号量怎么落到计数值上](design.md#二值信号量怎么落到计数值上)。

这一条在开发板上没有判据：CL 这一侧能按 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）导入 NT 句柄信号量，接口与日志行见[信号量](#信号量)；`clinterop` 的 `extsema` 只判两侧信号与等待的先后，不判另一侧写入的数据对 CL 可见。`extsema` 四遍与 `NULL` 一步的判法见 [testing.md › 每项的判据](testing.md#每项的判据)，记录见 [testing.md › 验证记录](testing.md#验证记录)。

开发板上能判的是 `clinterop` 的 `extmem` 项：D3D11 建一张 64×64 `R8G8B8A8_UNORM` 纹理、带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`，同一个 NT 句柄导入两次（按缓冲、按线性图像），内核各改一遍后 D3D11 拷到暂存纹理读回比对。它判的是内容与偏移对不对，不判两侧谁先谁后，因此它过了也只说明导入路径通，不能当作上面那条可见性的判据。判法见 [testing.md › 每项的判据](testing.md#每项的判据) 里 `extmem` 那一行。

## 信号量

信号量对象是一块监视栅栏，等待与信号按应用给的取值落到栅栏的点上，做法见 [README › 信号量](README.md#信号量)。本文件写 CL 侧收哪种句柄、接口怎么用、拒绝时写哪一行。

报三项扩展：`cl_khr_semaphore` 1.0.1、`cl_khr_external_semaphore` 1.0.1、`cl_khr_external_semaphore_dx_fence` 0.9.0。不报 `cl_khr_external_semaphore_win32`（三种不透明句柄都不收）与 `cl_khr_external_semaphore_sync_fd`（Windows 上没有 fd 那条路）。

| 入口 | 作用 | 要点 |
|---|---|---|
| `clCreateSemaphoreWithPropertiesKHR` | 建二值信号量。属性表里带 NT 句柄时按句柄导入 | 导入不转移句柄的所有权：导入成功后句柄仍归应用，用完由应用 `CloseHandle`，与外部内存的导入相同 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13961-13998]` |
| `clEnqueueSignalSemaphoresKHR` | 在队列里把信号量推到应用给的点 | 信号量要在队列所在上下文里。按 D3D12 栅栏导入的项要在 `sema_payload_list` 里给取值；建来导出的项给了取值表时也用表里的取值 |
| `clEnqueueWaitSemaphoresKHR` | 在队列里等信号量到达应用给的点 | 同上 |
| `clGetSemaphoreHandleForTypeKHR` | 导出一个 NT 句柄，句柄归调用方 | 句柄占一个指针宽，用完 `CloseHandle` |

属性表：

| 属性 | 取值 | 说明 |
|---|---|---|
| `CL_SEMAPHORE_TYPE_KHR` | `CL_SEMAPHORE_TYPE_BINARY_KHR` | 必填，只有二值一种 |
| `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` | `{0x2059}` | 建一个能导出的信号量 |
| `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059） | 一个 NT 句柄 | 导入。与上一项不能同时给 |
| `CL_SEMAPHORE_DEVICE_HANDLE_LIST_KHR` | 设备表 | 可选，不给时用上下文里那台设备 |

`clGetSemaphoreInfoKHR` 的两个查询项：`CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` 回建时声明的那一种，`CL_SEMAPHORE_EXPORTABLE_KHR` 回导入来的信号量是假、建来导出的信号量是真。

句柄类型只收 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059），导入与导出都用这一种。平台与设备的四张句柄类型表（导入、导出各两张）都回这一个值。这一种指 `ID3D12Device::CreateSharedHandle` 给出的 D3D12 栅栏句柄，或 `ID3D11Fence::CreateSharedHandle` 给出的 D3D11 栅栏句柄 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13904-13907]`。不收的类型：

| 取值 | 名字 | 不收的原因 |
|---|---|---|
| `0x2055` | `CL_SEMAPHORE_HANDLE_OPAQUE_FD_KHR` | fd 方式，Windows 上不存在 |
| `0x2056` | `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR` | 不能表达栅栏的取值 `[推断]`：规范只说这种句柄"在 OpenCL 与兼容 API 之外用处有限" `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13936-13937]`；在时间线上模拟二值同步对象又要另记下一个点，不能支持共享接口 `[参考: src/vulkan/runtime/vk_sync_binary.h:40-46]` |
| `0x2057` | `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KMT_KHR` | 不能表达栅栏的取值 `[推断]`：规范只说这种句柄是全局共享句柄，"在 OpenCL 与兼容 API 之外用处有限"，且不与任何原生 API 兼容 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13943-13946]`；在时间线上模拟二值同步对象又要另记下一个点，不能支持共享接口 `[参考: src/vulkan/runtime/vk_sync_binary.h:40-46]` |
| `0x2058` | `CL_SEMAPHORE_HANDLE_SYNC_FD_KHR` | fd 方式，同上 |
| `0x2068` | `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_NAME_KHR` | 按名字打开，名字空间不归驱动管 |

导入与导出落到屏的两个回调上：

- 导入走 `create_fence_win32`：按句柄打开共享栅栏，读一次当前值判 TDR 饱和值，并加一作为 `next`。点不在这里取：按这一种句柄导入的信号量的等待与信号由应用给取值。
- 导出走 `fence_get_win32_handle`：用 `D3DKMTShareObjects` 出一个 NT 句柄。导出不改信号量的状态，同一块栅栏导出几次就有几个句柄。

四张句柄类型表只在 `DeviceBase::are_external_semaphores_supported()` 为真时回值。这个函数在 Windows 上要求屏同时有 `semaphore_create`、`create_fence_win32`、`fence_get_win32_handle` 三个回调与 `fence_signal` 能力。panfrost 四样都有；llvmpipe 没有栅栏的两个回调，因此 x64 档不报这三项扩展，四张表回空。

### 取值与等待、信号

- 按 D3D12 栅栏导入的信号量，等待与信号都要由应用给取值 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13910-13913]`。取值经 `PipeFence::gpu_wait_point` 与 `gpu_signal_point` 传给驱动，驱动在 `value != 0` 时照用。
- 列表里混有要取值与不要取值的项时，`sema_payload_list` 要给全长，不要取值的项照规范忽略应用给的取值 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13915-13920]`。
- 没有项要取值时，`sema_payload_list` 可以给 `NULL`，给了一张表时表里的取值照规范忽略 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:14019-14021、14116-14119]`。
- 有项要取值而 `sema_payload_list` 为 `NULL` 时返回 `CL_INVALID_VALUE`，原因行见下表 `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13922-13925、14087-14089、14188-14190]`。
- 取值为 0：规范没有写（无参考）。本实现不排这一次 GPU 等待或信号，理由见 [design.md › 二值信号量怎么落到计数值上](design.md#二值信号量怎么落到计数值上)。
- 本进程建的信号量不要取值：点由驱动按自己的计数取，应用给的取值照规范忽略。
- 建来导出的信号量：应用给了 `sema_payload_list` 时用表里的取值当点（对方按应用给的值等与发，驱动自己的计数与那些值对不上）；表为 `NULL` 时不拒绝，点回落到驱动自己的计数。判定在 `rusticl_ext_mem_win32.h` 的 `rusticl_ext_mem_win32_semaphore_payload_is_point`。
- 栅栏由两侧驱动的信号量（按 D3D12 栅栏导入的、建来导出的）的等待与信号不按本进程的"已发信号"状态排队：对方的等待与信号不经过本进程。

### 信号量拒绝原因的日志行

格式与外部内存相同：`rusticl: <对象>: <字段> = <取值> rejected: <原因> (count <次数>)`。同一原因只写第一次。

| 对象 | 字段 | 原因文字 | 什么情况 |
|---|---|---|---|
| `clCreateSemaphoreWithPropertiesKHR` | `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` | `the shared fence could not be opened from the handle` | 句柄打不开。驱动另写一行，写是哪一次 `D3DKMT` 调用与返回码 |
| `clCreateSemaphoreWithPropertiesKHR` | `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` | `the handle type property takes exactly one handle` | 导入给的句柄不是一个 |
| `clCreateSemaphoreWithPropertiesKHR` | `CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR` 等三种 | `handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR, import with that handle type` | 应用按不透明句柄导入 |
| `clCreateSemaphoreWithPropertiesKHR` | `CL_SEMAPHORE_HANDLE_SYNC_FD_KHR` | `sync fd handles are not supported on Windows` | Windows 上传了 fd |
| `clCreateSemaphoreWithPropertiesKHR` | `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` | `handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` | 声明了不收的句柄类型 |
| `clEnqueueWaitSemaphoresKHR`、`clEnqueueSignalSemaphoresKHR` | `sema_payload_list` | `sema_payload_list is NULL while a semaphore created from CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059) requires a payload, the value is the index of the first such semaphore` | 有项要取值而取值表为 `NULL`。取值是第一个要取值的项的序号 |
| `clReImportSemaphoreSyncFdKHR` | `semaphore object` | `the semaphore was not created from a sync fd handle` | 对不是 fd 导入的信号量重新导入 fd |

```
rusticl: clCreateSemaphoreWithPropertiesKHR: CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR = 255 rejected: the shared fence could not be opened from the handle (count 1)
panfrost: fence open failed (handle=00000000000000FF, type=0, ret=-1)
D3DKMT_OpenSyncObjectFromNtHandle2 failed: handle=00000000000000FF nt=0xC0000034 hSyncObject=0
rusticl: clCreateSemaphoreWithPropertiesKHR: CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR = 255 rejected: handle type is not CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR, import with that handle type (count 1)
rusticl: clEnqueueWaitSemaphoresKHR: sema_payload_list = 0 rejected: sema_payload_list is NULL while a semaphore created from CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR (0x2059) requires a payload, the value is the index of the first such semaphore (count 1)
```

导出失败时 `clGetSemaphoreHandleForTypeKHR` 回 `CL_INVALID_OPERATION`，原因由驱动写，例如栅栏建时没带 `NtSecuritySharing`。

## 单测

判定头里的纯函数有主机单测 `rusticl_ext_mem_win32`，源文件 `rusticl_ext_mem_win32_test.c`，只包含判定头与 CL 的两个头，不建屏、不访问 WDDM，因此不链驱动。meson 只在主机是 x86_64 时注册它：ARM64 的产物不能在本机运行。

传入的句柄类型是 `cl_ext.h` 的五种内存句柄：`0x2061` 收，`0x2062`、`0x2069`、`0x2060`、`0x2067` 拒；另加信号量的几种句柄类型（`0x2055`、`0x2056`、`0x2057`、`0x2058`、`0x2059`、`0x2068`）、`0` 与 `UINT64_MAX`。句柄、标志、大小、图像形状、对象个数与原因文字各有自己的用例。acquire 与 release 收哪些对象（`rusticl_ext_mem_win32_check_object`）按"是否按句柄导入"与"是否由 D3D11 资源建"的四种组合各输入一遍：只有按句柄导入、且不是由 D3D11 资源建的对象收下。acquire 与 release 收哪个队列（`rusticl_ext_mem_win32_check_queue_device`）按"队列所在设备在不在对象的设备表里"两种取值各输入一遍：在表里的收，不在的回 `device of the command queue is not in the CL_MEM_DEVICE_HANDLE_LIST_KHR the memory object was imported for`。

信号量的句柄类型另有自己的一组用例：`0x2059` 收，`0x2055`、`0x2056`、`0x2057`、`0x2058`、`0x2068`、`0`、`UINT64_MAX` 拒。判定的纯函数是 `rusticl_ext_mem_win32_check_semaphore_handle_type`，只有导出声明（`CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR`）的检查调它；导入按属性键匹配：`CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 走收下句柄的那一条，三种不透明句柄走拒绝的那一条。另有三组用例：按类型判要不要取值（只有 `0x2059` 要），取值表为 `NULL` 时的拒绝与原因文字，取值为 0 时不排 GPU 等待或信号。

运行方法：先编出 x64 档，单测的 exe 与 DLL 同属这个构建目录；编完在构建目录里只运行这一项。

```
pwsh -File mesa\build-opencl.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir mesa\build\opencl-x64

cd mesa\build\opencl-x64
meson test rusticl_ext_mem_win32
```

实际运行的结果：

```
1/1 rusticl - mesa:rusticl_ext_mem_win32 OK              0.24s

Ok:                1
Fail:              0
```

末行给出测试日志的路径，即构建目录下的 `meson-logs\testlog.txt`；日志里 `result: exit status 0`，被测程序 stdout 是 `rusticl_ext_mem_win32_test: PASS`。

第一步的 `build-opencl.ps1` 只编 DLL、不运行 `meson test`；这条单测的结果只由 `meson test rusticl_ext_mem_win32` 给出。
