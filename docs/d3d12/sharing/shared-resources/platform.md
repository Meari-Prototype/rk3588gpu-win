# 共享堆与资源的平台规则

本文件写跨进程共享的堆与资源受哪些外部规则约束：DDI 与运行时怎样说明共享、可共享的堆与资源形状、打开入口的入参、D3D11 一侧的同时访问要求、跨 API 的格式集合，内核怎样读资源级私有数据，以及开发板实测值。驱动自己的判定与做法见 [design.md](design.md)。

## 运行时与 dwm 的规则

### DDI 不告诉驱动谁会被共享

堆标志与资源描述都没有共享位。运行时自己按 `D3D12_HEAP_FLAG_SHARED` 建可共享的内核资源。规范原文：

> "All heaps are required to be used as tile pools, and be shared without explicit driver knowledge."
>
> "The driver is required to call `AllocateCB` with the `HRTRESOURCE` handle within the call to create the heap."
>
> "D3D12-created resources must be able to be opened by DWM, using D3D11 and the 11 DDI."

[参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:923、:929、:1256]

因此驱动在创建时无法知道这个堆会不会被打开。资源级私有数据要在建分配时就写好，运行时与驱动私有数据必须在内核资源创建时已知 [参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:192]。

### 共享堆不能是 CPU 可访问堆

> "Shared heaps are not supported on CPU-accessible heaps: D3D12_HEAP_TYPE_UPLOAD, D3D12_HEAP_TYPE_READBACK, and D3D12_HEAP_TYPE_CUSTOM without D3D12_CPU_PAGE_PROPERTY_NOT_AVAILABLE."

[参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/shared-heaps.md:29]

跨适配器共享另有形状限制：

> "Cross-adapter shared resources are only supported in system memory"
>
> 提交资源只收行主序二维纹理。

[参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/shared-heaps.md:44-46]

堆标志要 `ALLOW_ALL_BUFFERS_AND_TEXTURES` 且带 `SHARED`，只有带 `ALLOW_CROSS_ADAPTER` 的资源能放在这样的堆上 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/shared-heaps.md:52-55]。

### 打开的入口

运行时在本进程打开分配之后调 `pfnCalcPrivateOpenedHeapAndResourceSizes` 与 `pfnOpenHeapAndResource`。入参是 `D3D12DDIARG_OPENHEAP_0003`：

| 字段 | 内容 |
|---|---|
| `NumAllocations` | 这次打开的分配个数 |
| `pOpenAllocationInfo` | 每项是本进程的分配句柄与分配级私有数据 |
| `hKMResource` | 内核资源句柄 |
| `pPrivateDriverData`、`PrivateDriverDataSize` | 资源级私有数据与长度 |
| `InitialResourceState` | 资源的初始状态 |

[SDK: shared/d3dukmdt.h:468-474]、[SDK: um/d3d12umddi.h:484-492]

本驱动的表版本用 `_0043` 版原型，多一个受保护资源会话参数 [SDK: um/d3d12umddi.h:6865-6866]。

没有资源描述：堆与资源都从私有数据还原。打开一个堆时运行时交下的资源私有内存可能为空（`hResource.pDrvPrivate == NULL`），这时只建堆。

开发板实测的入口次序：运行时打开共享堆与资源时先调两次 `pfnCalcPrivateOpenedHeapAndResourceSizes`，再调一次 `pfnOpenHeapAndResource`，没有另外的入口。下面这两行桩日志取自打开入口仍为桩的事实采集包；现行入口已实现，日志改成对应的登记行（见[参考](reference.md)）。早期事实采集包的子进程日志依次是两行 `ddi stub: device core pfnCalcPrivateOpenedHeapAndResourceSizes, not implemented` 与一行 `ddi stub: device core pfnOpenHeapAndResource, not implemented`。

### 同时访问

> "The D3D11 driver must treat all shared resources as D3D12 `simultaneous_access`. These resources can be opened and used within D3D12, using all the rules associated with D3D12 `simultaneous_access`."

[参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:1856]

打开 D3D 用户态驱动建的纹理时，还原的资源标志带 `SIMULTANEOUS_ACCESS`（0x8）。

### 跨 API 的格式集合

运行时自己回答 `D3D12_FEATURE_DATA_D3D12_OPTIONS4.SharedResourceCompatibilityTier`，DDI 里没有对应的能力项 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_shared_resource_compatibility_tier.md]。

| 档 | 新增格式 | DXGI 数值 |
|---|---|---|
| 0 | `R8G8B8A8_UNORM`、`_SRGB`、`B8G8R8A8_UNORM`、`_SRGB`、`B8G8R8X8_UNORM`、`_SRGB`、`R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT` | 28、29、87、91、88、93、24、10 |
| 1 | 八种无类型格式：`R16G16B16A16_TYPELESS`、`R10G10B10A2_TYPELESS`、`R8G8B8A8_TYPELESS`、`R16G16_TYPELESS`、`R8G8_TYPELESS`、`R32_TYPELESS`、`R16_TYPELESS`、`R8_TYPELESS` | 9、23、27、33、48、39、53、60 |
| 2 | `NV12` | 103 |
| 3 | `R11G11B10_FLOAT` | 26 |

文档写的 `DXGI_FORMAT_R8G8B8X8_TYPELESS` 在 `dxgiformat.h` 里没有这一项，第一档的无类型格式因此是八个数值。开发板实测的探针回答 `compat_tier=2`。

## 内核读私有数据的规则

内核建分配时由 `RkgAllocNoteSurf`（`driver/alloc.c`）读资源级私有数据：

- 长度不小于 56 字节时，把前 56 字节按 `RKG_SURF_PRIV` 交给 `RkgSurfValidate` 核。核过则记下表面描述。
- 核不过且 `Modifier` 不为 0 时返回 `STATUS_INVALID_PARAMETER`，建分配失败。
- 核不过且 `Modifier` 为 0、或长度不足 56 字节时，写一行限频的"not described"后仍然建分配。
- `RkgSurfValidate` 只描述单 mip、单层、单采样的线性、AFBC 0x51 与 NV12/P010 线性表面。

内核只读前 56 字节，不读描述块。描述块的魔数 `'D12S'` 与 `RKG_SURF_PRIV_MAGIC`、`RKG_ALLOC_PRIV_MAGIC` 都不同，不会与头部的魔数混淆。

## D3D 用户态驱动读私有数据的规则

`OpenResource`（`src/gallium/frontends/d3d10umd/Resource.cpp`）的现有路径要求 `NumAllocations == 1`、资源级私有数据长度不小于 56 字节，按 `RKG_SURF_PRIV` 逐字段核（kmod 的 `pan_wddm_kmod_shared_priv_check_d3d_open` 与前端各核一部分），修饰符只收线性与 AFBC 0x51；失败一律返回 `E_OUTOFMEMORY`。

描述块一路在长度不小于 208 字节且描述块魔数为 `'D12S'` 时走（头部有效且标着呈现用途的表面除外），描述块须通过核对。它要求 `CROSS_API` 置位，资源是二维、单采样、单平面，格式能由 `FormatTranslate` 翻译，布局交三个打开方共用的 `pan_wddm_shared_layout_check` 核对（总长按 4 KiB 取整后与描述块的图像大小相等）。规则与日志见 [D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/design.md)。

D3D9 的 `pfnOpenResource`（`src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp`）按同一组函数读描述块：来源判定、描述块逐字段核对与布局核对都复用上两段的 `SharedDesc.h` 与 `pan_wddm_shared_layout_check`，D3D9 自己的判定放在 `D3D9SharedDesc.h`。另有四条与 D3D11 一侧不同：层数必须为 1（D3D9 没有纹理数组）、描述块的格式是 D3D9 的四种视频格式时退回头部的视频路线、格式要在 D3D9 打开一侧的格式对照内（含 `R16G16B16A16_FLOAT` 与三个 `_SRGB`）、换出的 D3D9 格式不能是深度格式。规则、拒绝原因原文与日志行见 [D3D9 的共享资源与显存让出](../../../d3d9/resources/shared-offer/README.md)的"打开 D3D12 建的共享资源"一节。

## 开发板实测值

### 建堆与资源

- 带 `D3D12_HEAP_FLAG_SHARED` 的默认堆在 DDI 上是 `pfnCreateHeapAndResource: args: heap desc … ByteSize=262144 Alignment=65536 MemoryPool=0 CPUPageProperty=0 Flags=0x26 CreationNodeMask=1 VisibleNodeMask=1`；资源描述是 `ResourceType=1 Width=262144 Flags=0x90 Layout=1`。
- 不共享的默认堆在 `-mem` 等组的派出前事实里同为 `MemoryPool=0 CPUPageProperty=0 Flags=0x26`。堆描述的 `Flags` 不带共享位，DDI 不区分共享。
- 跨适配器：`heap_default` 与 `heap_custom`（`flags=0x21`）回 `0x887a0005`；带 `ALLOW_CROSS_ADAPTER` 的缓冲（`flags=0x10`）回 `0x80004005`；行主序纹理回 `0x80070057`。

### 打开

- 早期事实采集包（打开入口仍为桩）里，子进程打开堆、缓冲与四种纹理一样：先两行 `pfnCalcPrivateOpenedHeapAndResourceSizes` 的桩，再一行 `pfnOpenHeapAndResource` 的桩；探针 `D12P-SHARECHILD share_heap FAIL step=open hr=0x887a0005 diff=0`。现行入口已实现，这一行不再出现。
- D3D11 建、D3D12 打开：`open_hr=0x887a0005`，随后 `D12P-DEV a1 device removed by share11_to_12_rt reason=0x887a0020`。
- D3D12 建、D3D11 打开：`open11_hr=0x8007000e`；D3D 用户态驱动日志 `OpenResource #1: bad args (NumAllocations=1 hAlloc=0xc0001040 privSize=0 need 56)`，两个适配器各一行。D3D12 建的分配资源级私有数据长度为 0 时按"不足 56 字节"拒绝。
- `share12_to_11_uav` 与 `share12_to_11_mips` 在开发板上是 `SKIP … reason=cross_api_open open_probe_hr=0x80070057`，D3D11 运行时自己拒绝，没有到驱动。

### dwm 与应用的共享面

- dwm 的共享面：1920×1080 `B8G8R8A8_UNORM`（格式 87），`MiscFlags=0x2`、`BindFlags=0xa8`。
- 应用的翻页模型缓冲：`MiscFlags=0x20002`、`BindFlags=0xa8`，1920×1080 时行距 7680。
- 私有标志 `0x21` 的分配在内核日志里是 `seg 2 … priv flags 21`；`0x20` 单独写时 `pfnAllocateCb` 返回 `0x80070057`。
- 普通 D3D12 堆的 `RKG_ALLOC_PRIV2` 在每条分配里、48 字节；资源级私有数据为 200 字节（描述块第 1 版时的读数；现行第 2 版为 208 字节），`hResource` 是运行时堆资源句柄（实测相邻句柄 `hAllocation=0x40000740`、`hResource=0x40000741`）。
