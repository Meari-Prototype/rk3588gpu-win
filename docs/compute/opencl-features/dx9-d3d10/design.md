# D3D9 媒体表面与 D3D10 共享的设计

- 文档号：`CMP-FEAT-DX9`。

本文件写 `cl_khr_d3d10_sharing` 与 `cl_khr_dx9_media_sharing` 的内存对象、查询、取得与释放的做法、判定次序、同步与已知限制。对外接口、错误表与日志行见 [reference.md](reference.md)，开关、设备匹配与上下文见 [README.md](README.md)，外部规则与出处见 [platform.md](platform.md)，测试程序与每项的判据见 [testing.md](testing.md)。

## 范围

- 由 D3D10 的二维纹理建 OpenCL 图像对象：带共享标志、单 mip、单层的按全局共享句柄打开（零拷贝），其余形状（不带共享标志、多 mip、多层）与缓冲、三维纹理走拷贝式路径（一份 STAGING 资源，acquire 时读进、release 时写回）。
- 由 D3D9Ex 的媒体表面建 OpenCL 二维图像对象；RGB 格式整张表面一个对象，NV12 按平面分成两个对象。带共享句柄的 DEFAULT 池表面零拷贝打开，其余可读回的表面走拷贝式路径（一份 SYSTEMMEM 的暂存表面）。
- `clGetMemObjectInfo` 的 `CL_MEM_D3D10_RESOURCE_KHR`、`CL_MEM_DX9_MEDIA_ADAPTER_TYPE_KHR` 与 `CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR`，`clGetImageInfo` 的 `CL_IMAGE_D3D10_SUBRESOURCE_KHR` 与 `CL_IMAGE_DX9_MEDIA_PLANE_KHR`。
- `clEnqueueAcquire*` 与 `clEnqueueRelease*` 四个入口，同步只用事件查询；拷贝式对象的拷入与拷回排在同一条命令上。
- 七个建对象入口与四个取得、释放入口都装进 ICD 分发表，`clGetExtensionFunctionAddress` 按开关给出同名臂。

## 判定次序

建对象入口按下面的顺序判，先便宜的先判，每一步的拒绝都写对象名、字段名、取值与原因：

| 步 | 判什么 | 不通过时 |
|---|---|---|
| 1 | 上下文按 `CL_CONTEXT_D3D10_DEVICE_KHR` 建 | `CL_INVALID_D3D10_RESOURCE_KHR` |
| 2 | 资源维度与入口相符（缓冲入口收缓冲、二维入口收二维、三维入口收三维） | `CL_INVALID_D3D10_RESOURCE_KHR`，原因写是哪种资源该走哪条入口 |
| 3 | 子资源号在 `MipLevels`×`ArraySize` 之内 | `CL_INVALID_VALUE` |
| 4 | 用途不是 `D3D10_USAGE_IMMUTABLE`（缓冲、二维纹理与三维纹理都判，规范的三张错误表各有一条） | `CL_INVALID_D3D10_RESOURCE_KHR`，原因按维度写"内容只读、写不回" |
| 5 | 不是立方体纹理 | `CL_INVALID_D3D10_RESOURCE_KHR`，原因写立方体纹理是 6 层二维数组、扩展没有这个形状 |
| 6 | 资源由上下文的 D3D10 设备建（三个入口都判） | `CL_INVALID_D3D10_RESOURCE_KHR` |
| 7 | 无多重采样（多 mip、多层都收，选路决定走哪条） | `CL_INVALID_D3D10_RESOURCE_KHR`，字段名写 `sample_count` |
| 8 | DXGI 格式在导入表里 | `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` |
| 9 | 同一资源的同一子资源还没有对象 | `CL_INVALID_D3D10_RESOURCE_KHR` |
| 10 | 选路（`rusticl_d3d10_route`）：带共享标志、单 mip、单层的二维纹理走零拷贝，其余走 CPU 暂存 | 立方体与一维纹理在第 5、7 步已经拒绝，这里没有第三种结果 |
| 11 | 零拷贝时：`IDXGIResource::GetSharedHandle` 取得 32 位全局共享句柄，高 32 位为 0，按句柄导入 | `CL_INVALID_D3D10_RESOURCE_KHR`，日志带 `GetSharedHandle HRESULT`；导入失败时按导入侧的原因拒绝 |
| 12 | 拷贝式时：用上下文那台设备建一份同格式的 STAGING 资源 | `CL_INVALID_D3D10_RESOURCE_KHR`，日志带建 STAGING 的 HRESULT 与资源描述 |

判据写成只依赖标准头的纯函数（`src/gallium/frontends/rusticl/rusticl_d3d10.h`），COM 调用在 `rusticl_d3d10.c`，Rust 侧只把结果换成错误码与日志行（`core/d3d10.rs`、`api/memory.rs`）。

缓冲、三维纹理与多 mip、多层的二维纹理不走第 11 步：D3D 用户态驱动只为单 mip、单 array、无多重采样的二维纹理建共享分配，这些形状取不到共享句柄，改走拷贝式路径（第 10 步选路、第 12 步建 STAGING），见下文"资源走哪条路（拷贝式路径）"。带 `D3D10_USAGE_IMMUTABLE` 的资源（缓冲、二维纹理与三维纹理）在第 4 步按规范单写一句原因 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1904-1909]。

"同一子资源和已有对象"的登记在三种 D3D 互操作 API 共用的表里（`core/d3d_share.rs` 的 `D3D_SHARE_OBJECTS`），按 API 种类分开：同一张 D3D10 资源建过图像之后，再建同一个子资源回 `CL_INVALID_D3D10_RESOURCE_KHR`；同一份内存的 D3D11 与 D3D10 两对象互不影响。

## 共享句柄与导入

D3D10 的资源实现 `IDXGIResource`，`GetSharedHandle` 交出的是 `D3DKMT` 的 32 位全局共享句柄，不是 NT 句柄，不能 `CloseHandle` 也不能 `DuplicateHandle` [参考: ext-src\ms-sdk-api-d3d-share-interop\nf-dxgi-idxgiresource-getsharedhandle.md:74-76]。资源没带共享标志时这一步失败。

32 位的全局共享句柄经 `WINSYS_HANDLE_TYPE_SHARED` 交给 gallium 的 `resource_from_handle`，由 kmod 按全局共享句柄打开共享资源（`D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource2`），其后的两级私有数据核对、格式、行距与大小判定与 NT 句柄同一条路，见 [外部内存与同步](../external/design.md) 的"全局共享句柄"一节。导入得到的资源不拥有底层分配：最后一次放对象只关本进程这次打开得到的资源句柄，D3D 侧的分配归建侧。

句柄的位宽：`D3DKMT_HANDLE` 是 32 位，0x4000 开头是这一类句柄的常见取值，开发板实测的全局共享句柄之一为 `0x40000742`。高 32 位不为 0 的值不是这种句柄（调用方没截好），按资源不可共享拒绝；0 是空句柄，同样拒绝。

## 同步

D3D10 没有可共享的监视栅栏，acquire 与 release 只用事件查询。一个上下文的同步状态第一次 acquire 时建一次，之后复用，上下文销毁时毁：

1. 上下文属性 `CL_CONTEXT_INTEROP_USER_SYNC` 为 `CL_TRUE` 时实现不动：不 Flush、不建查询，只写一行说明。
2. 为 `CL_FALSE` 时，acquire 在应用调用它的线程上：
   - 在上下文的 D3D10 设备上取一次惰性建的 `D3D10_QUERY_EVENT`（第一次 acquire 时建，随上下文放掉）；
   - 对设备 `Flush`，把此前的 D3D10 命令交给 GPU；
   - `ID3D10Asynchronous::End` 查询，再轮询 `GetData` 到 `S_OK`。`GetData` 回 `S_FALSE` 表示未完成，不设 `D3D10_ASYNC_GETDATA_DONOTFLUSH`，让 GetData 自己冲刷；回别的值（例如设备丢失的 `DXGI_ERROR_DEVICE_REMOVED`）按失败返回 `CL_OUT_OF_RESOURCES` 并写原因。
3. release 先把 CL 队列排空（与 `clFinish` 同一条路），再返回。此后应用发出的 D3D10 命令就排在 CL 的工作之后：CL 已经做完，D3D10 不必再等，不需要在 D3D10 的设备上再排空一次。

电脑实测（WARP）：空设备上 End 之后第一次 `GetData` 回 `S_FALSE`（`0x1`），第二次回 `S_OK`，即本机需 2 次 `GetData`；代码按轮询不限次处理，一直查到 `S_OK` 或失败，因此轮询至少会有一次等待。这是这条路的代价，每 acquire 阻塞 CPU 一次。D3D 设备的调用都在应用调用 acquire 或 release 的线程上、入口返回之前完成，不进 rusticl 的队列工作线程，因为 D3D10 的设备同一时刻只许一个线程调用。

记账照 D3D11 的表，错误码换成 D3D10 的四个：不是 D3D10 对象回 `CL_INVALID_MEM_OBJECT`，重复 acquire 回 `CL_D3D10_RESOURCE_ALREADY_ACQUIRED_KHR`，未 acquire 就 release 回 `CL_D3D10_RESOURCE_NOT_ACQUIRED_KHR`，未 acquire 就交给内核命令回同一个码。设参数（`clSetKernelArg`）只绑定对象，不判取得状态。

## 与 D3D11 的差别

| 项 | D3D10 | D3D11 |
|---|---|---|
| 共享句柄 | 32 位全局共享句柄（`WINSYS_HANDLE_TYPE_SHARED`），不关句柄 | NT 句柄（`WINSYS_HANDLE_TYPE_WIN32_HANDLE`），导入后关句柄 |
| 同步 | 只用事件查询 | 优先共享栅栏，事件查询退作后备 |
| 设备上的调用 | `ID3D10Device`，查询对象自己的 End 与 GetData | 立即上下文的 `Flush`、`End`、`GetData` |
| 格式表 | 与 D3D11 共用同一张 DXGI 表 | 同一张 |

## 资源走哪条路（拷贝式路径）

选路在 `rusticl_d3d10_route`（`src/gallium/frontends/rusticl/rusticl_d3d10.h` 的纯函数），Rust 侧只在 `core/d3d10.rs` 的 `route` 里换成名字并写一行日志：

| 资源 | 走哪条 | 理由行 |
|---|---|---|
| 二维纹理，带 `D3D10_RESOURCE_MISC_SHARED`（0x2）或 `_SHARED_KEYEDMUTEX`（0x10），单 mip、单层 | 零拷贝，按 `IDXGIResource::GetSharedHandle` 的 32 位全局共享句柄打开 | `single subresource 2D texture with D3D10_RESOURCE_MISC_SHARED is opened by its global shared handle` |
| 二维纹理，没有共享标志 | CPU 暂存 | `resource has neither D3D10_RESOURCE_MISC_SHARED nor D3D10_RESOURCE_MISC_SHARED_KEYEDMUTEX, the subresource is copied through a STAGING resource on the CPU` |
| 二维纹理，多 mip 或多层 | CPU 暂存（子资源号选中其中一层） | `texture has more than one mip level or array layer, the subresource is copied through a STAGING resource on the CPU` |
| 三维纹理 | CPU 暂存 | `D3D10 shares only single-layer 2D textures, subresources of 3D textures are copied through a STAGING resource on the CPU` |
| 缓冲 | CPU 暂存 | `D3D10 shares only 2D textures, buffers are copied through a STAGING resource on the CPU` |

拷贝式路径用 `ID3D10Device` 上的两份资源：应用的子资源与一份 `D3D10_USAGE_STAGING` 的同格式副本（缓冲照字节数，纹理单 mip、单层，`CPUAccessFlags` 读写都开）。acquire 时 `CopySubresourceRegion` 进 STAGING 再 `Map(D3D10_MAP_READ)`，按 Map 的行距与层距分块搬进紧排的主机缓冲；release 时 `Map(D3D10_MAP_WRITE)` 写进 STAGING 再 `CopySubresourceRegion` 回应用的子资源。CL 一侧的读写在队列工作线程上，按队列顺序排在此后的内核之前与之前的写入之后。

拷贝计划（`rusticl_d3d10_copy_plan`）单独写成纯函数，主机单测核对行字节、行数、层数、总字节与分块数：主机缓冲按紧排，一次搬运最多 `RUSTICL_D3D10_COPY_CHUNK_ROWS`（64）行。

### 同步与等待表

D3D10 一侧的调用都在应用调用 acquire 或 release 的线程上做（设备同一时刻只许一个线程调用），所以 `Map(READ)` 与 `Map(WRITE)` 的等待也在这条线程上。

这条路上有一个坑：等待表里有"应用在 `clEnqueueRelease*` 返回之后才用 `clSetUserEventStatus` 置位的用户事件"时，应用线程等它就会自己等自己（应用在等入口返回，入口在等应用置位）。本路不等等待表：release 先把读回排成一条内部命令、排在本命令之前，只依赖本队列此前提交的工作（`Queue::last_event`），应用线程只等这条读回做完（`Map` 写进暂存表面、再拷回 D3D10 一侧），随后入口返回，release 事件在拷回之后才完成，等待表由队列自己消化。判据是纯函数 `rusticl_d3d_wait.h` 的 `rusticl_d3d_entry_wait` 与 `rusticl_d3d_copy_back`，主机单测 `rusticl_d3d10_test.c` 的 `test_entry_wait` 覆盖；D3D 一侧的调用仍只在应用线程上，理由见 [D3D11 互操作的设计 › 线程归属](../../opencl-features/d3d11-sharing/design.md#线程归属)。

## 已知限制

- 立方体纹理不导入：它是 6 层的二维数组，扩展没有这个形状，原因行写 `a cube texture is a 2D texture array with six layers, the extension has no shape for it`。
- 一维纹理不导入：`cl_d3d10.h` 没有对应的建对象入口，原因行写 `D3D10 1D textures have no clCreateFromD3D10* entry`。
- 带 `D3D10_USAGE_IMMUTABLE` 的资源不收（缓冲、二维纹理与三维纹理都判）：内容只读、写不回，原因行按维度写 `the D3D10 buffer was created with D3D10_USAGE_IMMUTABLE, its contents cannot be written back`（纹理换成 `the D3D10 2D texture` / `the D3D10 3D texture`）。
- 多重采样（`SampleDesc.Count != 1`）的二维纹理不收，原因行写 `texture is multisampled`。
- 只有本项目的 D3D 用户态驱动建的资源能按全局共享句柄导入（拷贝式路径不导入，只要资源由上下文那台设备建就行）。别的厂商的驱动不写资源级与分配级私有数据，打开时被拒。
- 零拷贝只支持 7 种格式（与 D3D11 共用 Vulkan 驱动的导入表，去掉 OpenCL 没有合法格式的 `B5G5R5A1_UNORM`），表见 [reference.md](reference.md#D3D10%20的图像格式)；拷贝式路径用的也是同一张表。
- acquire 每次等待 CPU 一次：事件查询这条路上是 Flush 加 `GetData` 轮询，拷贝式对象另有一次 `Map(READ)` 的等待；release 每次等到 CL 队列排空，拷贝式对象另有一次 `Map(WRITE)` 与 `CopySubresourceRegion`。
- CTS 的 `d3d10` 组现在能收：它按 `MiscFlags = 0` 建的非共享缓冲、二维与三维纹理都走拷贝式路径；`texture2d.cpp` 的多 mip 多层纹理只取其中一个子资源，也收。`misc.cpp` 里出界子资源号（4 mip、4 层给 16）仍按 `CL_INVALID_VALUE` 拒绝。

## D3D9 媒体表面

由 D3D9Ex 的共享媒体表面建 OpenCL 二维图像对象：RGB 格式整张表面一个对象，NV12 按平面分成两个对象。取得、释放与 D3D10 一样用事件查询同步，但查询是 D3D9 自己的 `IDirect3DQuery9`。

### 判定次序

`clCreateFromDX9MediaSurfaceKHR` 按下面的顺序判。每一步的拒绝都写对象名、字段名、取值与原因：

| 步 | 判什么 | 不通过时 |
|---|---|---|
| 1 | 上下文按 `CL_CONTEXT_ADAPTER_D3D9_KHR` 或 `CL_CONTEXT_ADAPTER_D3D9EX_KHR` 建，且 `adapter_type` 与它相同、不是 `CL_ADAPTER_DXVA_KHR` | `CL_INVALID_OPERATION`，原因写 "no devices in context that support adapter_type" |
| 2 | `surface_info` 与 `surface_info->resource` 都不为空 | `CL_INVALID_VALUE` |
| 3 | 表面由上下文那台 D3D9 设备建（`IDirect3DResource9::GetDevice`） | `CL_INVALID_DX9_MEDIA_SURFACE_KHR` |
| 4 | `D3DSURFACE_DESC` 的 `Pool` 是 `D3DPOOL_DEFAULT` 或 `D3DPOOL_SYSTEMMEM` | `CL_INVALID_DX9_MEDIA_SURFACE_KHR` |
| 5 | 格式在三个表的交集里（见下一节） | `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR`，原因分三种 |
| 6 | 平面号合法：NV12 取 0、1，其余取 0 | `CL_INVALID_VALUE` |
| 7 | `surface_info->shared_handle` 是 32 位的全局共享句柄（0 表示没有，走拷贝式路径） | 高 32 位不为 0 时 `CL_INVALID_DX9_MEDIA_SURFACE_KHR`，原因写句柄宽于 32 位 |
| 8 | 句柄高 32 位为 0（`D3DKMT_HANDLE` 是 32 位） | `CL_INVALID_DX9_MEDIA_SURFACE_KHR` |
| 9 | 同一表面的同一平面还没有对象 | `CL_INVALID_DX9_MEDIA_SURFACE_KHR` |
| 10 | 选路：带句柄的 DEFAULT 池表面按 `WINSYS_HANDLE_TYPE_SHARED` 与平面号导入（零拷贝），其余按资源走哪条路（D3D9）一节判 | 三种都不收时 `CL_INVALID_DX9_MEDIA_SURFACE_KHR`，原因写读不回来 |
| 11 | 导入得到的格式与 D3D9 格式互映一致 | 不一致时拒绝 |

次序与规范的两张错误表一致 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:4814-4843]。判据写成只依赖标准头的纯函数（`src/gallium/frontends/rusticl/rusticl_dx9.h`），COM 调用在 `rusticl_dx9.c`，Rust 侧只把结果换成错误码与日志行（`core/dx9.rs`、`api/memory.rs`）。

第 11 步在本实现里由导入侧完成：D3D9 用户态驱动把资源级私有数据 `RKG_SURF_PRIV.Format` 写成 DXGI 格式，gallium 打开时按私有数据核对——NV12 逐平面核对模板格式与平面格式，8 种线性格式核对格式在表内、行距与大小。Rust 侧不再另比一次，因为 D3D9 格式到 DXGI、再到 OpenCL 格式的映射由上面第 5 步的三张表唯一决定。

### 格式

三个表取交集：扩展的 D3D9 / FourCC 格式表、本项目 D3D9 驱动的共享格式对照表（`docs/d3d9/resources/shared-offer/README.md` 的"格式对照"一节）、gallium panfrost 的线性导入表（`src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h` 的 `pan_resource_ext_mem_win32_formats`）。剩下四行：

| D3D9 格式 | DXGI 格式 | OpenCL 图像格式 |
|---|---|---|
| `D3DFMT_A8R8G8B8` | `B8G8R8A8_UNORM`（87） | `CL_BGRA` + `CL_UNORM_INT8`，宽 × 高 |
| `D3DFMT_A8B8G8R8` | `R8G8B8A8_UNORM`（28） | `CL_RGBA` + `CL_UNORM_INT8`，宽 × 高 |
| `MAKEFOURCC('N','V','1','2')` 平面 0 | 103 | `CL_R` + `CL_UNORM_INT8`，宽 × 高 |
| `MAKEFOURCC('N','V','1','2')` 平面 1 | 103 | `CL_RG` + `CL_UNORM_INT8`，半宽 × 半高 |

其余格式按 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 拒绝，原因分三种，日志写 D3D9 格式的数值：

| 原因 | 哪些格式 | 含义 |
|---|---|---|
| 不在本驱动的共享表 | CL 格式表里的 `R32F`、`R16F`、`L16`、`L8`、`G32R32F`、`G16R16F`、`G16R16`、`A8L8`、`A32B32G32R32F`、`A16B16G16R16F`、`X8B8G8R8`，以及 `D3DFMT_UNKNOWN` | D3D9 驱动按 `no-dxgi-format` 不共享这些格式 |
| 不在 gallium 的线性导入表 | `A8`、`X8R8G8B8`（DXGI 88）、`A16B16G16R16`（DXGI 11）、`A4R4G4B4`（DXGI 115） | D3D9 驱动能共享，panfrost 不按线性布局导入这个 DXGI 格式 |
| 不在扩展的格式表 | `R5G6B5`（85）、`A1R5G5B5`（86）、`A2B10G10R10`（24） | 前两张表都有，OpenCL 规范没有对应的图像格式 |
| YV12 是三平面格式 | `MAKEFOURCC('Y','V','1','2')` | D3D9 驱动不共享 YV12；规范的 FourCC 表虽有它，本实现不收 |

### NV12 按平面导入

一个 NV12 表面在一个分配里排两个平面：亮度在前（宽 × 高），交错的色度紧随其后（半宽 × 半高）。建对象时按 `plane` 各导一次：

1. 平面 0 用 `R8_UNORM`、表面的宽高；平面 1 用 `R8G8_UNORM`、半宽半高。宽高取 `rusticl_dx9_plane_extent` 的输出，图像对象按它建。
2. 两个平面共用一份分配、一次打开：kmod 的 `pan_wddm_kmod_bo_import_shared_global_handle` 在第二个平面打开时发现句柄表命中，立即关掉这次多余打开、复用同一块 BO；gallium 层按句柄去重，两个资源引用同一块 BO，引用计数由 BO 自己管（`src/gallium/drivers/panfrost/pan_resource.c` 的全局共享句柄导入）。rusticl 侧两个平面各自导入一次，不在 `core/dx9.rs` 缓存导入结果；代价是第二个平面多一次 `D3DKMTQueryResourceInfo` 与 `OpenResource` 的打开和立即关闭，不多一份分配。
3. 色度平面的偏移 = 行距 × 对齐高度，由 gallium 从建侧私有数据算：`BindFlags` 带解码位（`D3D11_DDI_BIND_DECODER`）时对齐高度是 `align(Height, 64)`，否则是 `Height`；行距取私有数据的 `Pitch`。D3D9 视频格式资源写这一位的代码在 `D3D9VideoResource.cpp`，与 `VideoFormatLayout.h` 的 `vfmtComputeLayout` 同一规则，见 [D3D9 资源与分配 › 对齐高度的分解](../../../d3d9/resources/alloc/design.md#对齐高度的分界)。
4. 奇数宽高的 NV12 不按平面导：色度平面按半宽半高排不下，内核的 `RkgSurfValidate` 也只收偶数宽高。导入侧按这个原因拒绝并写日志。

### 共享句柄

D3D9Ex 的 `pSharedHandle` 交回的是 `D3DKMT` 的 32 位全局共享句柄，与 D3D10 的 `GetSharedHandle` 同一种，不是 NT 句柄，不能 `CloseHandle`。开发板实测：D3D9Ex 建的共享表面在 `D3DKMTQueryResourceInfo` 里看到一个分配，句柄为 `0x40000182`，运行时私有数据 88 字节、资源级私有数据 56 字节（`share: kmt d3d9-created handle=0x40000182 query nt=0x00000000 runtime=88 total=48 resource=56 allocations=1`）。电脑上 NVIDIA 的驱动交出的同一种句柄形如 `0xc0002d02`。

32 位的全局共享句柄经 `WINSYS_HANDLE_TYPE_SHARED` 交给 gallium 的 `resource_from_handle`，由 kmod 按全局共享句柄打开共享资源（`D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource2`），后面的私有数据核对、行距与大小判定与 NT 句柄同一条路，见 [外部内存与同步](../external/design.md) 的"全局共享句柄"一节。高 32 位不为 0 的值不是这种句柄；0 是空句柄。两者都按资源不可共享拒绝。

### 同步

D3D9 只有事件查询一条路，与 D3D10 的结构相同：一个上下文的同步状态第一次 acquire 时建一次，之后复用，上下文销毁时毁。

1. 上下文属性 `CL_CONTEXT_INTEROP_USER_SYNC` 为 `CL_TRUE` 时实现不动，只记账。
2. 为 `CL_FALSE` 时，acquire 在应用调用它的线程上：
   - 惰性建一个 `D3DQUERYTYPE_EVENT` 查询（第一次 acquire 时建，随上下文放掉）；
   - `IDirect3DQuery9::Issue(D3DISSUE_END)`，此前的 D3D9 命令排在这个查询点之前；
   - 轮询 `GetData`，带 `D3DGETDATA_FLUSH`。回 `S_OK` 表示完成；`S_FALSE` 表示未完成，隔 1 毫秒再次查询；`D3DERR_DEVICELOST` 等按失败返回 `CL_OUT_OF_RESOURCES` 并写 HRESULT。
3. release 先把 CL 队列排空（与 `clFinish` 同一条路），再返回。此后应用发出的 D3D9 命令就排在 CL 的工作之后。

电脑实测（NVIDIA）：空设备上 `Issue(D3DISSUE_END)` 之后本机需 2 次 `GetData` 才回 `S_OK`；代码按轮询不限次处理。D3D 设备的调用都在应用调用 acquire 或 release 的线程上、入口返回之前完成，不进 rusticl 的队列工作线程，因为 D3D9 的设备同一时刻只许一个线程调用。

依据：两个入口对同步的承诺见 [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7048-7063、7131-7145]；`D3DGETDATA_FLUSH` 与 `S_FALSE` 的取值见 `[SDK: shared/d3d9.h 的 IDirect3DQuery9Vtbl 与 D3DGETDATA_FLUSH]`；`Issue(D3DISSUE_END)` 见 [参考: ext-src\ms-sdk-api-cl-dx9-d3d10\nf-d3d9helper-idirect3dquery9-issue.md]。

### 记账

照 D3D10 的表，错误码换成 D3D9 的四个：不是 D3D9 对象回 `CL_INVALID_MEM_OBJECT`，重复 acquire 回 `CL_DX9_MEDIA_SURFACE_ALREADY_ACQUIRED_KHR`，未 acquire 就 release 回 `CL_DX9_MEDIA_SURFACE_NOT_ACQUIRED_KHR`，未 acquire 就交给内核命令回同一个码。队列的上下文没带 D3D9 适配器时两个入口回 `CL_INVALID_CONTEXT`。设参数（`clSetKernelArg`）只绑定对象，不判取得状态。

### 与 D3D10 的差别

| 项 | D3D9 | D3D10 |
|---|---|---|
| 资源种类 | 媒体表面（RGB 或 NV12 的平面），按平面导入 | 二维纹理 |
| 共享句柄 | `surface_info->shared_handle`，32 位全局共享句柄 | `IDXGIResource::GetSharedHandle`，同一种 |
| 句柄检查 | 应用交入的句柄非空、高 32 位为 0 | 取句柄失败或为空都拒绝 |
| 格式 | 三种 D3D9 格式、四行映射 | 7 种 DXGI 格式 |
| 同步 | `IDirect3DQuery9` 的事件查询 | `ID3D10Query` 的事件查询 |
| 设备上的调用 | `IDirect3DDevice9` | `ID3D10Device` |

### CTS 的调用方式与本实现的差别

CTS 的 `cl_khr_dx9_media_sharing` 组（`test_conformance/extensions/cl_khr_dx9_media_sharing/`）在 `test_functions_api.cpp` 里按下面的顺序调用：

1. 用设备查到 OpenCL 设备，按适配器类型建 D3D9 表面；`sharedHandle == ENABLED` 时表面带共享句柄，否则不带。
2. 以 `CL_CONTEXT_ADAPTER_D3D9_KHR` 或 `_D3D9EX_KHR` 建上下文，再按 `PlanesNum(surfaceFormat)` 对每个平面调 `clCreateFromDX9MediaSurfaceKHR(ctx, CL_MEM_READ_WRITE, adapterType, &surfaceInfo, planeIdx, &error)` [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/extensions/cl_khr_dx9_media_sharing/test_functions_api.cpp:100-170]。
3. 逐平面核对图像信息与取得、释放，再读写比对。平面 0 期望 `CL_R` + `CL_UNORM_INT8`、宽 × 高、行距为宽字节；NV12 平面 1 期望 `CL_RG` + `CL_UNORM_INT8`、半宽 × 半高、行距为宽字节（半宽 × 2 字节）；YV12 的平面 1、2 期望 `CL_R`、半宽 × 半高。核对在 `utils.cpp` 的 `ImageInfoVerify` 与 `test_functions_api.cpp` 的读写路径 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/extensions/cl_khr_dx9_media_sharing/utils.cpp:1059-1260、test_functions_api.cpp:290-370]。
4. 核对 `CL_MEM_DX9_MEDIA_ADAPTER_TYPE_KHR` 等于建时的 `adapterType`、`CL_MEM_DX9_MEDIA_SURFACE_INFO_KHR` 的 `resource` 与 `shared_handle` 等于交入的值、`CL_IMAGE_DX9_MEDIA_PLANE_KHR` 等于平面号 [参考: utils.cpp:1059-1260]。

本实现与 CTS 的差别只剩 YV12 一项：

- CTS 的 `sharedHandle == DISABLED` 用例建的是不带共享句柄的表面。这类表面现在走拷贝式路径（见下一节"资源走哪条路（D3D9）"）：DEFAULT 池的渲染目标用 `GetRenderTargetData` 读进一份 SYSTEMMEM 的暂存表面，`UpdateSurface` 写回；SYSTEMMEM 的表面直接 `LockRect`。所以 `sharedHandle` 的两态都能建出对象。
- CTS 的 YV12 用例要 3 个平面。本实现不收 YV12，平面 0 就按 `CL_INVALID_IMAGE_FORMAT_DESCRIPTOR` 失败。NV12 的两个平面与上面的期望一致；其中平面 1（色度）只在零拷贝这条路上收，见下一节的限制。

## 资源走哪条路（D3D9）

选路在 `rusticl_dx9_route`（`src/gallium/frontends/rusticl/rusticl_dx9.h` 的纯函数）：

| 表面 | 走哪条 | 理由行 |
|---|---|---|
| `D3DPOOL_DEFAULT`，`shared_handle` 非空 | 零拷贝，按 32 位全局共享句柄打开 | `default-pool surface with a shared handle is opened by its global shared handle` |
| `D3DPOOL_SYSTEMMEM` | CPU 暂存（表面本来就能锁） | `system-memory surface has no shared handle, its plane is copied through a system-memory staging surface on the CPU` |
| `D3DPOOL_DEFAULT`，带 `D3DUSAGE_RENDERTARGET` | CPU 暂存（`GetRenderTargetData` 读回，`UpdateSurface` 写回） | `default-pool render target without a shared handle is read back with GetRenderTargetData and written back with UpdateSurface` |
| 其余（DEFAULT 池非渲染目标、MANAGED、SCRATCH） | 不收，`CL_INVALID_DX9_MEDIA_SURFACE_KHR` | `the surface is neither a default-pool render target nor a system-memory surface, D3D9 has no way to read it back` |

拷入拷出用一份 `CreateOffscreenPlainSurface(D3DPOOL_SYSTEMMEM)` 的暂存表面，格式与大小照应用表面（不是照平面）。acquire：`GetRenderTargetData(应用表面 → 暂存表面)` 再 `LockRect(READONLY)`，按 `LockedRect::Pitch` 分块搬进紧排的主机缓冲；SYSTEMMEM 的表面直接锁自己。release：`LockRect` 写暂存表面，`UpdateSurface(暂存表面 → 应用表面)`；SYSTEMMEM 的表面直接写自己。拷贝计划（`rusticl_dx9_copy_plan`）单独写成纯函数，主机单测核对行字节、行数、总字节与分块数（一块最多 `RUSTICL_DX9_COPY_CHUNK_ROWS` 行）。

同步与等待表的做法与 D3D10 那一条相同：D3D9 一侧的调用都在应用调用 acquire 或 release 的线程上，release 的读回单独排一条命令、只依赖本队列此前提交的工作，应用线程只等它，不等本次调用的等待表；判据同 `rusticl_d3d_wait.h` 的两个纯函数（主机单测 `rusticl_dx9_test.c` 的 `test_entry_wait`）。

## 已知限制（D3D9）

- 只收 `D3DPOOL_DEFAULT` 与 `D3DPOOL_SYSTEMMEM`。`D3DPOOL_MANAGED` 与 `D3DPOOL_SCRATCH` 都拒绝，原因行分别写 `the D3D9 surface is in D3DPOOL_MANAGED; managed surfaces are neither shared nor read back by D3D9Ex` 与 `... D3DPOOL_SCRATCH; scratch surfaces are neither shared nor read back`。
- DEFAULT 池、没有共享句柄、又不是渲染目标的表面读不回来，按 `the surface is neither a default-pool render target nor a system-memory surface, D3D9 has no way to read it back` 拒绝。
- NV12 的色度平面（`plane == 1`）只在零拷贝这条路上收。拷回路径里色度平面排在亮度之后，偏移由 D3D9 运行时按自己的对齐摆放，主机侧拿不到这个值，所以拷贝式路径拒绝它，原因行写 `the chroma plane of an NV12 surface starts at an offset the system-memory staging surface does not expose, only luma (plane 0) is copied through it`。
- 只支持 `A8R8G8B8`、`A8B8G8R8` 与 NV12 的两个平面。其余格式的理由见上面的格式一节。
- 不导入 YV12；DXVA 适配器不支持；`CL_ADAPTER_D3D9_KHR` 与 `CL_ADAPTER_D3D9EX_KHR` 两种适配器都能用。
- 只有本项目的 D3D 用户态驱动建的表面能按全局共享句柄导入（拷贝式路径不导入）。
- 同一表面的两个平面各自导入一次，第二次打开在 kmod 的句柄表命中后立即关掉，复用同一块 BO；不另在 rusticl 侧缓存导入结果。
- acquire 每次等待 CPU 一次（`Issue` 加 `GetData` 轮询），拷贝式对象另有一次读回；release 每次等到 CL 队列排空，拷贝式对象另有一次写回与 `UpdateSurface`。

## 测试项与判定的对应

测试程序 `clinterop` 的九项各自压住下面这些判定，用法与逐项判据见 [testing.md](testing.md)：

| 测试项 | 压住的判定 |
|---|---|
| `d3d10dev` | `clGetDeviceIDsFromD3D10KHR` 的两种设备源与两种设备集、按适配器 LUID 对上设备（[README.md](README.md#d3d10-的设备匹配)） |
| `d3d10ctx` | `CL_CONTEXT_D3D10_DEVICE_KHR` 建上下文、与 D3D11 互操作的互斥、`CL_CONTEXT_D3D10_PREFER_SHARED_RESOURCES_KHR` 为 `CL_TRUE`（[README.md](README.md#d3d10-的上下文)） |
| `d3d10tex` | 判定次序第 1、2、5、6、7、8 步，取得之前入队被拒，取得、内核写、释放与 D3D10 读回 |
| `d3d10noshare` | 判定次序第 2、4、6 步与选路：三维纹理、缓冲与不带共享标志的二维纹理都走拷贝式路径建成对象，取得、内核写、释放与 D3D10 读回；`D3D10_USAGE_IMMUTABLE` 的二维与三维纹理、多重采样的纹理、同一子资源建第二次与另一台 D3D10 设备建的纹理都回 `CL_INVALID_D3D10_RESOURCE_KHR` |
| `d3d10args` | 取得与释放的记账：0 个对象的空调用、个数与对象表不一致、普通上下文（[design.md 的同步一节](#同步)） |
| `dx9dev` | 三种适配器类型与按 LUID 匹配；DXVA 项跳过、只有 DXVA 时 `CL_DEVICE_NOT_FOUND`（[README.md](README.md#d3d9-的适配器类型与设备匹配)） |
| `dx9rgb` | 判定次序第 1、3、4、5、7、9 步，RGB 整张表面一个对象，取得、内核、释放与 `GetRenderTargetData` 读回 |
| `dx9nv12` | 判定次序第 5、6、9 步与"NV12 按平面导入"第 1、3 条：两个平面的宽高、格式、平面号与色度偏移 |
| `dx9noshare` | 判定次序第 1、5、7 步：DXVA 的 `adapter_type`、X8R8G8B8 的格式与不带共享句柄的表面 |

