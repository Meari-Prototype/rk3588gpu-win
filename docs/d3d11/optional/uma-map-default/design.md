# 统一内存与默认资源映射 › 设计

本文写三件事的设计：类型 145 的应答、带 CPU 访问标志的默认缓冲的收下与映射次序，以及默认纹理的布局与 `pfnGetResourceLayout`。

## 类型 145：内存统一、缓存不一致

Mali-G610 的 GPU 与 CPU 共用同一份物理内存，但两者不缓存一致：`GPU_COHERENCY_PROTOCOL` 是 31（`NONE`），写页表与写资源之后都要做一次缓存维护，GPU 的写才对 CPU 可见 `[参考: docs/external/mali-g610/paging.md:57-63]`。D3D12 一侧的用户态驱动对同一个硬件同样回答 `UMA=TRUE`、`CacheCoherent=FALSE` `[参考: docs/d3d12/loading/caps/reference.md:44]`。

应答结构是 `{BOOL UMA; BOOL CacheCoherent;}` `[SDK: um/d3d10umddi.h:7386-7390]`，两个 32 位字。`Wddm20CapsAnswer` 写 `UMA=1`、`CacheCoherent=0`，返回的字数按 `DataSize` 折算并夹到两个：`DataSize` 为 4 时只拷第一个字，为 0 或 3 时什么都不写（`GetCaps` 已按 `DataSize` 清零整个缓冲区）。类型 145 只在接口不低于 2.0 时回答，判据在 `Adapter.cpp` 的 `GetCaps`（与 143、146～157 同一段）。

## 带 CPU 访问标志的默认缓冲

### 运行时送什么

`MapOnDefaultBuffers` 不由驱动单独回答：运行时按接口档自己置 1（接口报到 WDDM 1.3 之后放行）。驱动看到的是建资源参数：`Usage` 仍是 `D3D10_DDI_USAGE_DEFAULT`，CPU 访问位放在 `MapFlags`（`D3D10_DDI_CPU_ACCESS`，`WRITE=0x1`、`READ=0x2`）里 `[SDK: um/d3d10umddi.h:2167、:316-322]`。

电脑上 `-swdll 13` 运行探针的 `opt_map_buf` 时，运行时送的两份参数是（驱动日志的 `CreateResource11` 行，电脑实测）：

| 资源 | `Usage` | `BindFlags` | `MapFlags` | `MiscFlags` | 维度 | 采样数 |
|---|---|---|---|---|---|---|
| 输入缓冲 | 0（`DEFAULT`） | 0x8（`SHADER_RESOURCE`） | 0x1（CPU 写） | 0 | 1（`BUFFER`） | 1 |
| 输出缓冲 | 0（`DEFAULT`） | 0x100（`UNORDERED_ACCESS`） | 0x2（CPU 读） | 0 | 1（`BUFFER`） | 1 |

开发板实测（Edge 157 的 WebGPU D3D11 后端）送来第三份参数：`Usage=0`、`BindFlags=0x100`（`UNORDERED_ACCESS`）、`MapFlags=0x3`（CPU 读写）、`MiscFlags=0x20`（`BUFFER_ALLOW_RAW_VIEWS`）、维度 1（`BUFFER`）、单采样。运行库把它交给驱动，改前被驱动的判定拒绝。

### 收下的规则

规则取自 D3D11.3 功能规格 5.6.1.3 "Map() on DEFAULT Buffers used as SRVs or UAVs" `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:4044]`：

- 只有 `D3D11_BIND_SHADER_RESOURCE` 与 `D3D11_BIND_UNORDERED_ACCESS` 两种绑定位可以用；
- `MiscFlags` 只放行 `BUFFER_ALLOW_RAW_VIEWS`（`0x20`）与 `BUFFER_STRUCTURED`（`0x40`），其余位拒绝。功能规格的原文是缓冲"can have MiscFlags BUFFER_ALLOW_RAW_VIEWS, BUFFER_STRUCTURED or nothing"。微软文档的 "Mappable default buffers" 一段写"不能带任何 `D3D11_RESOURCE_MISC_FLAG`" `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_feature_data_d3d11_options1]`，比功能规格与运行库的实际放行范围窄，以功能规格与开发板实测为准。两位的 DDI 名是 `D3D11_DDI_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS` 与 `D3D11_DDI_RESOURCE_MISC_BUFFER_STRUCTURED`，值相同 `[SDK: um/d3d10umddi.h:380-381]`，API 侧的同名枚举值见 `[SDK: um/d3d11.h:1254-1255]`；
- 缓冲走本节的规则；默认纹理还多一道 `TextureLayout`，规则也不同（不带绑定标志），见下一节。

判定是纯函数 `MappableDefaultVerdictFor`（`UmdPolicy.h`），只对缓冲调用，输入是 `Usage`、`BindFlags`、`MiscFlags`、维度、采样数与 `MapFlags`，输出五档：

| 结果 | 条件 |
|---|---|
| `MAPPABLE_DEFAULT_NONE` | `MapFlags` 没有 CPU 访问位；或 `Usage` 不是 `DEFAULT`（`DYNAMIC` / `STAGING` 本来就可映射） |
| `MAPPABLE_DEFAULT_OK` | 缓冲、单采样、`MiscFlags` 为 0 或只含 `0x20` / `0x40`、绑定位只含上面两位 |
| `MAPPABLE_DEFAULT_REJECT_DIMENSION` | 不是缓冲 |
| `MAPPABLE_DEFAULT_REJECT_MISC` | `MiscFlags` 含 `0x20` / `0x40` 以外的位 |
| `MAPPABLE_DEFAULT_REJECT_BIND` | 绑定位含别的位 |
| `MAPPABLE_DEFAULT_REJECT_SAMPLES` | 多重采样 |

判定次序即上表拒绝四行的次序：一个请求命中几条时，日志写排在前面的那条。`NONE` 时 `CreateResource11` 照原路径建，改前的资源逐行不变。

### 为什么这样选

- 不改资源的建法。这类缓冲在驱动里就是普通的 `PIPE_USAGE_DEFAULT` 缓冲：panfrost 与软件屏都能建、都能当 SRV / UAV 用，映射也走 `buffer_map`。要补的只有建立时的判定与拒绝时的原因。
- `MISC` 位只放行 `BUFFER_ALLOW_RAW_VIEWS` 与 `BUFFER_STRUCTURED`。这两位只影响视图的建法：原始视图按 `RAW` 标志折算、结构化视图按 `ByteStride` 折算，资源的建法与普通默认缓冲相同。运行库只在 `Map()` 用于 SRV / UAV 的默认缓冲上放行这两位；其余位（共享、平铺、受保护内容等）带 CPU 访问时运行库不送到驱动，送到时按 `E_OUTOFMEMORY` 拒并写原因。
- 拒绝按 `E_OUTOFMEMORY`。建资源入口只报这一个码（运行时把别的码当致命错误，口径同未映射格式与共享路径）。

## 默认纹理：`TextureLayout`、`ROW_MAJOR` 与 `pfnGetResourceLayout`

### 运行时送什么

`MapOnDefaultTextures` 与 `MapOnDefaultBuffers` 一样不由驱动单独回答：运行时在接口报到 WDDM 2.0 之后自己置 1。带 CPU 访问标志的默认纹理的建资源参数里，`Usage` 仍是 `DEFAULT`，CPU 访问位在 `MapFlags`，另有一项 `TextureLayout`。

`TextureLayout` 的类型是 `D3DWDDM2_0DDI_TEXTURE_LAYOUT` `[SDK: um/d3d10umddi.h:2150-2156]`，字段在结构尾部，只在接口不低于 2.0 时存在 `[SDK: um/d3d10umddi.h:2186-2188]`。低接口下运行时传的 `D3D11DDIARG_CREATERESOURCE` 没有这一段，读它就会读到结构之外。因此：

- 2.0、2.1、2.2、2.6 四张设备函数表把 `pfnCreateResource` 换成 `CreateResource11Wddm2_0`，由它读 `TextureLayout` 后转进公共实现；
- 11.x 与 10.x 的表仍用 `CreateResource11` / `CreateResource`，按"结构里没有这个字段"处理（传 `DDI_TL_NOT_PRESENT`）。

`opt_map_tex` 的建资源参数（WARP 参照）：`Usage=0`、`BindFlags=0`、`MapFlags=0x3`、`MiscFlags=0`、维度 3（`TEXTURE2D`）、单采样，探针请求 `TextureLayout=1`（`ROW_MAJOR`）。运行时在这里只放行不带绑定标志的请求：`CreateTexture2D1` 上带任一绑定标志都回 `0x80070057`（`E_INVALIDARG`，运行时自己拒绝，驱动收不到）。探针因此经一份不带 CPU 访问的副本采样。

### 分流的规则

判定是纯函数 `TextureLayoutVerdictFor`（`UmdPolicy.h`），输入是 `TextureLayout`、`Usage`、`BindFlags`、`MiscFlags`、维度、采样数与 `MapFlags`：

| 结果 | 条件 | 建法 |
|---|---|---|
| `TEXTURE_LAYOUT_NONE` | 接口低于 2.0（`DDI_TL_NOT_PRESENT`）；或缓冲；或 `UNDEFINED` 且没有 CPU 访问位 | 照原路径，panfrost 按格式与绑定选布局 |
| `TEXTURE_LAYOUT_LINEAR` | `ROW_MAJOR` | `resource_create_with_modifiers` 指定 `DRM_FORMAT_MOD_LINEAR` |
| `TEXTURE_LAYOUT_STAGING` | `UNDEFINED` 且带 CPU 访问位 | 照原路径，映射走 panfrost 的暂存副本 |
| `TEXTURE_LAYOUT_REJECT_SWIZZLE` | 标准 64 KiB 交错（3）、设备相关布局（0x100 起）与表外值 | 回 `E_OUTOFMEMORY` 并写原因 |
| `TEXTURE_LAYOUT_REJECT_CPU_MISC` | 带 CPU 访问位且 `MiscFlags` 非 0 | 同上 |
| `TEXTURE_LAYOUT_REJECT_CPU_BIND` | 带 CPU 访问位且 `BindFlags` 非 0 | 同上 |
| `TEXTURE_LAYOUT_REJECT_CPU_SAMPLES` | 带 CPU 访问位且多重采样 | 同上 |

判定次序：先看接口与维度，再看布局，最后看带 CPU 访问标志时的 `MISC`、绑定与采样数。一个请求命中几条时，日志写排在前面的那条。

### 为什么这样选

- `ROW_MAJOR` 只把 `DRM_FORMAT_MOD_LINEAR` 交给屏。panfrost 的 `resource_create_with_modifiers` 按请求的修饰符列表挑，列表里只有线性时就一定建线性布局，行距与层步长由 `pan_layout.c` 算（`row_align_B` 为 64）。软件屏没有这个入口，退回 `resource_create`，它本来就建线性布局。
- `UNDEFINED` 带 CPU 访问标志不改建法。panfrost 的 `panfrost_ptr_map` 对平铺与压缩布局建一块线性暂存资源，映射返回暂存副本的指针，解除映射时再 blit 回去；这条路径已经用于 AFBC 与 16×16 平铺资源，直接复用。
- 标准交错与设备相关布局拒绝。能力类型 156 回全 0，表示没有设备相关布局、不支持标准 64 KiB 交错；运行时不会送这两种取值，送到说明报告与表不一致，按建资源入口的口径回 `E_OUTOFMEMORY` 并写原因。
- 带 CPU 访问标志时只收不带绑定标志的请求。电脑实测运行时在 API 层就拒了带绑定标志的组合，驱动侧这一条是最后一道检查，日志写明字段与取值。

### `pfnGetResourceLayout`

`pfnGetResourceLayout` 是 WDDM 2.0 新增的入口 `[SDK: um/d3d10umddi.h:5406-5412]`，运行时在需要把资源的布局交给另一个进程时调用（共享句柄的元数据）。本驱动按 panfrost 的实际布局回答：

- 修饰符是 `DRM_FORMAT_MOD_LINEAR` 的资源（`ROW_MAJOR` 建出来的默认纹理，以及共享路线导入的资源）报 `ROW_MAJOR`，并逐子资源填 `BaseOffset`、`RowPitch`、`DepthPitch`。三个值取自屏的 `resource_get_param`：`PIPE_RESOURCE_PARAM_OFFSET` 是 panfrost 的 `pan_image_get_wsi_offset`，`PIPE_RESOURCE_PARAM_STRIDE` 是 `pan_image_get_wsi_row_pitch`；层间偏移按 panfrost 的层步长（`pan_layout.c` 的 `array_stride_B`，整条 mip 链的大小向上取 64 字节）加。
- 其余资源（16×16 平铺、AFBC、软件屏）报 `UNDEFINED` 与全 0：没有 D3D 认识的布局，运行时也不会拿它做跨进程共享。
- 分配句柄取资源上记的 KMT 句柄。只有共享路线（前端自建分配）有，设备分配的资源为 0。
- 标准交错不支持，`pMipLevelSwizzleTransition` 恒 0。

## 映射的次序

D3D11 要求 `Map` 返回时 GPU 的写已经可见、CPU 的写排在后面的绘制之前。`DYNAMIC` / `STAGING` 资源的次序由运行时的使用约定保证（应用不会在 GPU 用它的时候映射），默认资源没有这个约定，由驱动的映射自己等。

映射仍走 `ResourceMap`，没有新增入口，也没有改它的行为。次序由 gallium 的映射入口负责：

- panfrost 的 `panfrost_ptr_map` 在 `PIPE_MAP_READ` 时先 `panfrost_flush_writer` 再 `panfrost_bo_wait`，在 `PIPE_MAP_WRITE` 时按批次引用决定换 BO 或 flush 加等待。资源解绑之后也等得到，因为 panfrost 按批次记引用，不看当前绑定的状态。
- 软件屏（llvmpipe）上，计算着色器的写确实落到资源上，但 `Map(READ)` 看不到这次写；在 `ResourceMap` 里加一次 `pipe->flush` 加 `fence_finish` 也不改变结果（加栅栏无效），确切原因未定。这一项上板判，见 [测试](testing.md) 的"映射的次序"与"已知限制"。

`DONOTWAIT` 时不阻塞：交给驱动的映射自己报忙（panfrost 的 `PIPE_MAP_DONTBLOCK`），与共享资源的判忙口径相同。
