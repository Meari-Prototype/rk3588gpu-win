---
id: D9-RES-SHR
title: 共享资源与显存让出
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - driver/surfdesc.h
  - mesa:src/panfrost/lib/pan_afbc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9SharedDesc_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Offer.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Offer_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DxgiOffer.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9UserMem.h
---
# 共享资源与显存让出

D3D9Ex 的共享资源与显存让出：跨进程共享句柄（WPF 与 D3D11 互操作）与资源让出、收回。共享资源的建立与打开、显存让出与收回、`CreateResource2` 都已实现。

## 职责

- 负责（目标范围）：`CreateResource` 共享标志下的共享句柄创建、按 NT 句柄打开跨进程资源、显存让出与收回、`CreateResource2` 的 `Flags2` 判定与转交。
- 已实现：带 `Flags.SharedResource` 的建资源走自建分配并写两级私有数据（运行时据此建共享句柄）；按 `RKG_SURF_PRIV` 打开、按 D3D12 描述块打开与 NT 句柄导入；`pfnOfferResources` 与 `pfnReclaimResources` 交 panfrost 的资源级让出与收回；`pfnCreateResource2` 转交建资源路径，带 `Flags2.UserMemory` 的收下为以程序内存为存储的 SYSTEMMEM 资源。
- 不负责：打开方按 `RKG_SURF_PRIV` 还原本驱动表面，归[资源与分配](../alloc/README.md)（`D9-RES-ALLOC`）的"打开资源"一节；BO 的让出前解除映射与 BO 级让出，归[用户态公共层 › kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）与[D3D 用户态驱动 › 显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)。

## 共享资源的建立

带 `Flags.SharedResource`（0x800，[SDK: shared/d3dukmdt.h:1240]）的建资源按 D3D10/11 前端共享资源的做法走自建分配：前端自己 `pfnAllocateCb` 建分配挂到运行时资源，资源级 `RKG_SURF_PRIV` 加分配级 `RKG_ALLOC_PRIV2`，私有数据的 `MiscFlags` 装 `MISC_SHARED`（0x2，[SDK: um/d3d10umddi.h:375]），运行时据此为 `GetSharedHandle` 建共享句柄。判定在 `D3D9Alloc.h` 的 `own_path`（纯判定，单测 `D3D9Alloc_test.cpp` 第 3b 组）。

带共享标志但驱动做不到的组合按 DDI 回 `E_INVALIDARG`，不退回屏建——退回会让运行时"建成了、取不到共享句柄"（D3D10/11 前端 SharedRejectFor 的同一立场）。唯一的例外是运行时没提供 `pfnAllocateCb`：形态可共享也落回屏建，警告行写 `reason=missing-pfnAllocateCb`（分流在 `D3D9Resource.cpp` 的 `D3D9CreateResource`，`pfnAllocateCb` 为空时不走自建分配）。这时资源建得出，但没有 KMT 分配句柄，共享句柄与 Present 源都取不到。拒绝写一行原因（`CreateResource shared resource rejected reason=…`，带资源句柄、标志、格式、池、面数、mip 数与多采样数，同一原因只写第一次）。命中的组合与原因：

| 组合 | 拒绝原因（reason=） |
|---|---|
| 顶点/索引缓冲 | `shared-buffer` |
| 深度模板 | `depth-stencil` |
| 池是 SYSTEMMEM / STAGING | `systemmem-pool` |
| 立方体、体纹理 | `not-2d` |
| 多面（mip 链或交换链多缓冲） | `multi-surface` |
| mip 链或 autogen mip | `mip-chain` |
| 多重采样 | `msaa` |
| 格式不在共享格式对照内（`X8B8G8R8`、`A2R10G10B10` 的 BGR 序、`L8` 一类） | `no-dxgi-format` |

判定次序就是上表次序。可以共享的形态：单面、单 mip、无 MSAA 的 2D 表面与纹理，格式在共享格式对照内；`A16B16G16R16F` 可以共享，`RKG_SURF_PRIV.Format` 写 DXGI 10（`R16G16B16A16_FLOAT`），D3D11 打开方按这个值认出 FP16（格式对照见下一节）；共享的渲染目标纹理（D3D9Ex FLIPEX 后备缓冲的形态）也采用这条路，并按显示目标绑定建（内核翻页要可扫描）。主表面加共享的组合不置分配的 Primary 位，主表面身份留在资源级。带 Primary 的共享分配在本驱动上系统接受：dxgkrnl 对带 `SharedDisplayable` 的建分配反而要求这一位；dxgmms2 只在旧模式设备拒绝 Shareable 加 Primary 内部位（位 30）的组合，本驱动的设备不是旧模式（开发板实测带 Primary 的共享可显示分配建得出）。判读依据见[可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md)。

`Flags.Dynamic`（0x4，[SDK: shared/d3dukmdt.h:1232]）的共享资源不进拒绝表，照走自建分配（`D3D9Alloc.h` 的 `own_path`，判定不含 Dynamic 位）。D3D10/11 前端把可映射用法（IMMUTABLE / DYNAMIC / STAGING）的共享请求拒掉（`UmdPolicy.h` 的 `SharedRejectFor`）[参考: src/gallium/frontends/d3d10umd/common/UmdPolicy.h:1553-1554、:1589-1592]。D3D9 的 Dynamic 资源本身可锁写，与共享分配的恒线性不冲突，拦下只会挡掉动态共享纹理的形态 [推断]。

## 格式对照

`RKG_SURF_PRIV.Format` 按 SDK 约定装 DXGI_FORMAT 原值。`D3D9Alloc.h` 里一张 16 行的对照表既是建资源一侧写入的值，也是打开一侧解回的值。每行带用途位，三个函数各取其中几行（单测 `D3D9Alloc_test.cpp` 第 1、2、2b 组全值遍历）：

| D3D9 格式 | DXGI_FORMAT | 用途 |
|---|---|---|
| `A8R8G8B8` | `B8G8R8A8_UNORM`（87） | 建共享与打开，非共享呈现表面可走自建分配 |
| `X8R8G8B8` | `B8G8R8X8_UNORM`（88） | 同上 |
| `A8B8G8R8` | `R8G8B8A8_UNORM`（28） | 同上 |
| `A16B16G16R16` | `R16G16B16A16_UNORM`（11） | 同上 |
| `R5G6B5` | `B5G6R5_UNORM`（85） | 同上 |
| `A1R5G5B5` | `B5G5R5A1_UNORM`（86） | 同上 |
| `A4R4G4B4` | `B4G4R4A4_UNORM`（115） | 同上 |
| `A8` | `A8_UNORM`（65） | 同上 |
| `A2B10G10R10` | `R10G10B10A2_UNORM`（24） | 同上 |
| `D24S8` | `D24_UNORM_S8_UINT`（45） | 同上 |
| `D16` | `D16_UNORM`（55） | 同上 |
| `D32F_LOCKABLE` | `D32_FLOAT`（40） | 同上 |
| `A16B16G16R16F` | `R16G16B16A16_FLOAT`（10） | 建共享与打开 |
| `A8B8G8R8` | `R8G8B8A8_UNORM_SRGB`（29） | 只打开 |
| `A8R8G8B8` | `B8G8R8A8_UNORM_SRGB`（91） | 只打开 |
| `X8R8G8B8` | `B8G8R8X8_UNORM_SRGB`（93） | 只打开 |

- `format_to_dxgi`（D3D9 → DXGI）取"建共享与打开"的 13 行：带 `Flags.SharedResource` 的建资源按它写 `RKG_SURF_PRIV.Format`。
- `dxgi_to_format`（DXGI → D3D9）取"建共享与打开"与"只打开"的 16 个 DXGI 值：描述块与头部两条打开路径都按它解回格式。
- `own_alloc_format` 取"非共享呈现表面可走自建分配"的 12 行：只给 `own_path` 的非共享一支用，回答"非共享的呈现表面能不能走自建线性分配"（见[资源与分配](../alloc/README.md)的判定原因表）。

`A16B16G16R16F ↔ R16G16B16A16_FLOAT` 只用于建共享与打开：D3D9Ex 建共享纹理时写 DXGI 10，D3D11 打开方按它认出 FP16 [参考: ext-src/ms-sdk-api-d3d-share-interop/nf-d3d11-id3d11device-opensharedresource.md:130-139]。非共享的 FP16 渲染目标不在那 12 行里：自建分配恒线性、256 字节行距，屏建时 panfrost 按用途选 AFBC 或平铺，而 D3D9 的后备缓冲与显示模式格式里没有 FP16，非共享 FP16 渲染目标不会被呈现，没有理由放弃平铺。它落回屏建，日志原因 `tiled-format`。

三个 `_SRGB` 只解回、不写入：D3D9 没有 sRGB 格式，sRGB 只是采样状态 `D3DSAMP_SRGBTEXTURE` 与渲染状态 `D3DRS_SRGBWRITEENABLE`，所以 D3D9 自建的共享资源永远写 UNORM 的 DXGI 值（`A8B8G8R8` 写 28、`A8R8G8B8` 写 87）。打开别的 API 建的 sRGB 纹理时，三个 `_SRGB` 值解回对应的 UNORM D3D9 格式（29 → `A8B8G8R8`、91 → `A8R8G8B8`、93 → `X8R8G8B8`），与运行时自己的换算表、内核 `driver/surfdesc.h` 的 `RkgSurfDxgiToD3dddi` 相同。导入时按这个 UNORM 的 pipe 格式重算布局：sRGB 只改解释、不改像素格式，AFBC 按 `pan_afbc.h` 的 `pan_afbc_format` 归到同一个模式（sRGB 与 UNORM 共用一份压缩格式），线性与 16x16 交错只看每像素字节数，所以算出的行距、层距与总长与创建方按 sRGB 写的描述块逐项相同。打开后采样与写出按上面两个状态换算：`D3D9Draw.cpp` 用 `util_format_srgb` 换采样视图与帧缓冲视图的格式，布局不变，也不触发修饰符转换（转换会给共享资源换掉 BO，打开方就不再读同一块内存）。三对 sRGB/UNORM 在三种修饰符与三种形状下的布局相同，由 `D3D9SharedDesc_test.cpp` 的布局相同矩阵逐格核对。

X8B8G8R8、A2R10G10B10 这类没有通道语义一致的 DXGI 对应值的格式不在对照表里，打开时按下面的拒绝原因拒。本表与运行时表、内核表的两处差别：`D16_UNORM`（55）在运行时表里第一项是 `D16_LOCKABLE`（70），驱动与内核都用 `D16`（80）；`B4G4R4A4_UNORM`（115）在内核表里没有对应值。这两个值都在运行时一侧被拒（见"运行时在调驱动之前的核对"），驱动一侧不跟着改。

## 显存让出与收回

`pfnOfferResources` 与 `pfnReclaimResources` 是 D3D9 DDI 在 WIN8 块（编译档 WDDM1_3 起可见）才有的入口，已在设备函数表里，现为真实现。做法照 D3D10/11 前端的资源级让出：逐个句柄解析资源，有 gallium 资源的交 panfrost 的 `panfrost_resource_offer` 与 `panfrost_resource_reclaim`（kmod 的 BO 级让出与收回已有，见[D3D 用户态驱动 › 显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)）。逐个遍历与三种解析结果的判定在纯判定头 `D3D9Offer.h`（单测 `D3D9Offer_test.cpp`）。

让出的优先级只收 1～4（`D3DDDI_OFFER_PRIORITY` 的 LOW～AUTO）：0（NONE，表示不让出）与 5 起越界时 VidMm 回 0xC000000D，驱动提前回 `E_INVALIDARG` 并写原因（字段 `Priority`、取值与区间），一块 BO 都不动。区间与 D3D10/11 前端的 `DxgiOffer.h` 相同。

每个句柄有三种结果：

| 句柄解析到的状态 | 让出 | 收回 |
|---|---|---|
| 空句柄 | 记无效，整单回 `E_INVALIDARG`（写下标、句柄与原因 `reason=null-handle`），其余句柄已经处理 | 同一口径，`pDiscarded` 该项写 `FALSE` |
| 资源有效但没有 gallium 资源（纯 CPU 资源，例如 SYSTEMMEM 的普通表面） | 没有 GPU 分配可让，计 no-gpu，不算错误 | `pDiscarded` 写 `FALSE`（没让出过，内容不会丢） |
| 有 gallium 资源 | 交 panfrost 的资源级让出；共享 BO（导入的跨进程资源）由 panfrost 按共享拒绝 | 交 panfrost 收回，结果写 `pDiscarded`（内容完好 `FALSE`、已丢弃 `TRUE`） |

让出是尽力而为：一块资源被资源级入口拒不影响其余资源，请求照回 `S_OK`（与 D3D10/11 前端同一立场）；只有空句柄回 `E_INVALIDARG`。收回时每一块有分配的资源都收回——不收回，分配会一直停在已让出的状态。

软件屏（`RK_D3D10_SW=1`，`screen_cookie` 为空）与没有 panfrost 的构建没有资源级让出：请求照收、什么都不动，`pDiscarded` 逐个 `FALSE`，写一行原因。日志：每次让出与收回写一行汇总（前 3 次每次一行，之后按日志采样口限频，行首 `d3d9ddi: OfferResources #…` 与 `ReclaimResources #…`），拒绝各写一次原因。

板上未收到过让出与收回调用（探针不发这两个入口），优先级与句柄形态按 SDK 逐值输入；板上首次实收后补进单测。

## CreateResource2

`pfnCreateResource2` 与 `pfnCreateResource` 的入参只差尾部一个 `Flags2`（`D3DDDI_RESOURCEFLAGS2`，[SDK: shared/d3dukmdt.h:1338-1354]）。`Flags2` 为 0 时驱动把入参按 `D3DDDIARG_CREATERESOURCE` 读、转交现有的建资源路径（自建分配、共享资源与屏建分流都照旧）；`hResource` 的出参写回同一块内存。

`Flags2` 的各位按下表处理。拒绝时驱动回 `E_INVALIDARG`，写对象、字段与取值，同一原因只写第一次。判定与原因名在 `D3D9Offer.h`，单测 `D3D9Offer_test.cpp` 逐位取值：

| Flags2 位 | 值 | 处理 | 拒绝原因（reason=） | 为什么 |
|---|---|---|---|---|
| VideoEncoder | 0x1 | 拒绝 | `video-encoder` | 视频编码器表面随视频功能暂缓 |
| UserMemory | 0x2 | 收下，形态另判（见下面"用户内存资源"） | — | 程序把自己的内存交给 D3D9 建 SYSTEMMEM 资源，WPF 经这条路交软件栅格化的位图 |
| CrossAdapter | 0x4 | 拒绝 | `cross-adapter` | 跨适配器共享，本驱动只有一个适配器 |
| 0x8 与更高位 | — | 拒绝 | `reserved-bit` | IsDisplayable 只在 WDDM2_0 档定义；本驱动报 0x4002，运行时不送 |

组合位按上表次序取第一条拒绝原因；UserMemory 与其余位同时出现时按其余位判。

### 用户内存资源

Windows Vista 起的 D3D9 允许程序把自己的内存指针经 `pSharedHandle` 交给 `CreateTexture`，资源的存储就是这块内存。限制是池必须为 `D3DPOOL_SYSTEMMEM`、只有一层 mip、行距等于宽度乘每像素字节数、内存在资源用完之前不得释放 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9lh 的 "Texture Creation in System Memory"]。运行时以 `Flags2.UserMemory` 交给驱动，每个子资源的内存在 `D3DDDI_SURFACEINFO.pSysMem`，行距在 `SysMemPitch` [SDK: shared/d3dukmdt.h:1266-1274、:1311-1318]。离屏平面表面文档没有写，开发板实测 WPF（ILSpy）交来的正是这一形态：`Flags2=0x2`、`flags=0x00000000`、`pool=1`、`format=21`、单面单层的平面表面。WPF 把位图像素所在的内存直接建成表面，再经 `UpdateSurface`（DDI 的 `TexBlt`/`Blt`）拷进显存纹理；回读时方向相反。

文档没有禁止程序在资源存续期间直接改这块内存，驱动不能在建资源时拷一份就算数。因此：

- 不建内核分配，也不建 gallium 资源；子资源的数据指针直接指向程序的内存，不归驱动释放。
- 作拷贝源时每次从这块内存现读；作回读目标时直接写进这块内存；`Lock` 返回的就是这块内存，不扩驱动自己的 CPU 后备（见[Lock 与上传](../lock/README.md)）。
- 不作托管上传的源：那条路径假定刚建的 SYSTEMMEM 纹理归驱动所有，是下一张默认池纹理的初始数据；用户内存的内容只在程序显式拷贝（`UpdateTexture`/`UpdateSurface`）时读。

形态与布局的判定在纯判定头 `D3D9UserMem.h`，入口按 DDI 回 `E_INVALIDARG` 并写对象、字段与取值，原因名都以 `user-memory` 开头，同一原因只写第一次：

| 判定 | 不合时的原因（reason=） | 日志行 |
|---|---|---|
| 池不是 SYSTEMMEM | `user-memory-not-systemmem-pool` | `CreateResource2 refused resource=… field=Flags2 value=0x… reason=… format=… pool=… surfaces=… levels=… flags=0x…` |
| `SurfCount` 为 0 或 `pSurfList` 为空 | `user-memory-no-surfaces` | 同上 |
| 缓冲、立方体、体积、渲染目标、深度模板或共享资源 | `user-memory-unsupported-shape` | 同上 |
| 多于一层（mip 链或多面） | `user-memory-mip-chain` | 同上 |
| 某个子资源的 `pSysMem` 为空 | `user-memory-null-pointer` | `CreateResource2 refused resource=… field=pSurfList[<i>] sysmem=… pitch=… slice_pitch=… reason=… format=… size=…x…x… row_bytes=… rows=…` |
| `SysMemPitch` 小于一行像素的字节数，或 `SysMemSlicePitch` 放不下一片 | `user-memory-pitch-too-small` | 同上 |

- 行距取 `SysMemPitch`；为 0 时按文档取一行像素的字节数（宽度乘每像素字节数），不用驱动缺省的 4 字节对齐行距。
- 子资源的跨度取程序内存里实际会被读写的部分，不越过最后一行像素的末尾；拷贝与 `Lock` 都不越过它。
- 收下时每个进程第一次写一行 `CreateResource2 user-memory resource=… format=… pool=… flags=0x… size=…x… pitch=… span=… sysmem=… -> cpu-only application memory`；形态日志的行尾是 `user-memory`。
- 单测 `D3D9UserMem_test.cpp`：开发板实测的 ILSpy 形态必须收下，宽高取 37×5 以覆盖行距不按 4 对齐的情形，行距按文档、`SysMemPitch` 为 0 与带填充三种各输入一遍；`D3DDDI_POOL` 的每个取值与枚举外的 0 只有 SYSTEMMEM 收；写入后读回按 `Lock` 写、作拷贝源读、回读写进程序内存三条访问路径逐字节核对，行尾填充字节不被改写。
- 开发板验证：`d3d9probe -usermem`（见[d3d9probe](../../testing/d3d9probe/README.md)）；ILSpy 收下后主区域画出程序集树（开发板实测）。

## 已接入的入口

| 入口 | 现状 | 代码 |
|---|---|---|
| `CreateResource` 的 `Flags.SharedResource` 分流 | 可共享形态走自建分配（两级私有数据，`MiscFlags` 装 `MISC_SHARED`）；不可共享组合回 `E_INVALIDARG` 并写原因 | `D3D9Resource.cpp` 的 `D3D9CreateResource`；`D3D9Alloc.h` 的 `own_path` |
| `pfnOpenResource` 的入参检查与出口 | 设备或入参为空、`NumAllocations` 为 0、`pOpenAllocationInfo` 为空、设备没有屏或屏没有 `resource_from_handle` 时回 `E_INVALIDARG`，写 `OpenResource rejected reason=null-device\|null-args\|no-allocations\|null-allocation-info\|no-screen\|no-resource-from-handle device=… resource=… km=… allocations=…`（同一原因只写第一次）。前 3 次打开各写一行入参 `d3d9ddi: OpenResource #n: km=… allocations=… hAllocation0=… private=… bytes magic=…`；所有出口统一经过 `OpenResource exit`，写 HRESULT、运行时/驱动句柄，成功时还写格式、池、flags、面数、mip 数、几何、行距、分配句柄、pipe target/format/bind，以及 CPU 映射的判定与依据 `cpu_invisible=<0\|1> cpu_basis=<依据> alloc_priv_flags=0x<标志>`，末尾写走过的路径 `source=description\|head\|video\|km-handle\|none`；运行时在调驱动之前就拒掉的打开没有这些行 | `D3D9Resource.cpp` 的 `D3D9OpenResource` |
| `pfnOpenResource` 的 CPU 映射判定 | 两条打开路径都按首个分配的 `RKG_ALLOC_PRIV2.Base.Flags` 判：带 `F_SCANOUT` 或 `F_NO_CPU_VISIBLE` 时映射不了，对它的拷贝、读回、`Lock` 与上传经 GPU `blit`；没有本驱动的分配级私有数据或分配不止一个时按映射不了处理，按依据写一次原因（`OpenResource cpu_invisible=1 basis=multi-allocation\|no-alloc-priv\|foreign-alloc-priv …`）。规则与出处见[资源与分配](../alloc/design.md)的"CPU 映射的判定" | `D3D9Resource.cpp` 的 `D3D9OpenCpuDecisionFor`；`D3D9Alloc.h` 的 `open_cpu_invisible` |
| `pfnOpenResource` 的描述块分支 | 私有数据够 208 字节且 56 字节头部之后的描述块魔数为 `'D12S'` 时按描述块还原格式、宽高、级数与布局（规则见“打开 D3D12 建的共享资源”一节）；头部有效的呈现用途表面、四种视频格式与描述块不合格而头部有效的退回头部一路；每处拒绝写字段、取值与原因并回 `E_OUTOFMEMORY`，成功时前 3 次各写一行 | `D3D9Resource.cpp` 的 `D3D9OpenResourceWithSharedDesc`；`D3D9SharedDesc.h` 的 `SourceOfOpen`、`PlanOf`、`LevelOf`；`SharedDesc.h` 的 `PlanOf` |
| `pfnOpenResource` 的 `RKG_SURF_PRIV` 分支 | 按私有数据还原（校验口径与 D3D10/11 前端同一套），格式经打开一侧的格式对照解回；还回的 `SharedResource` 位置 1 | `D3D9Resource.cpp` 的 `D3D9OpenResource` |
| `pfnOpenResource` 的 NT 句柄分支 | 非`RKG`私有数据的打开按 `WINSYS_HANDLE_TYPE_WIN32_HANDLE` 导入；导入失败、格式对照不出或缓冲资源拒绝时写原因（`reason=no-km-resource` / `resource-from-handle-refused` / `no-d3d9-format` / `buffer-resource`） | 同上 |
| `pfnResolveSharedResource` | 对携带 gallium 资源的资源执行一次携带标签的 flush（日志行 `d3d9 flush label=D3D9 resolve shared resource`），作为跨 API 读取前的一致性点 | `D3D9Resource.cpp` 的 `D3D9ResolveSharedResource` |
| `pfnQueryResourceResidency` | 校验句柄数组后恒返回 `S_OK`：统一内存架构上资源不会变为不可驻留 | `D3D9Resource.cpp` 的 `D3D9QueryResourceResidency` |
| `pfnGetCaptureAllocationHandle` | 返回 0 号子资源的 D3DKMT 分配句柄，供运行时的截图与捕获路径使用；资源没有分配句柄时返回 `E_INVALIDARG` | `D3D9Resource.cpp` 的 `D3D9GetCaptureAllocationHandle` |
| `pfnOfferResources` | 优先级 1～4；逐个句柄交资源级让出；空句柄回 `E_INVALIDARG`，纯 CPU 资源按 no-gpu 计 | `D3D9Resource.cpp` 的 `D3D9OfferResources`；`D3D9Offer.h` 的 `OfferAll` |
| `pfnReclaimResources` | 逐个收回并回填 `pDiscarded`；空句柄回 `E_INVALIDARG` | `D3D9Resource.cpp` 的 `D3D9ReclaimResources`；`D3D9Offer.h` 的 `ReclaimAll` |
| `pfnCreateResource2` | `Flags2` 为 0 转交建资源路径；`UserMemory` 按形态判定后收下；其余位按原因拒 | `D3D9Resource.cpp` 的 `D3D9CreateResource2`、`D3D9CreateResourceImpl`；`D3D9Offer.h` 的 `Flags2ReasonFor`；`D3D9UserMem.h` 的 `Plan`、`SurfaceLayout` |

## 打开 D3D12 建的共享资源

D3D12 用户态驱动建的共享资源，资源级私有数据是 56 字节的 `RKG_SURF_PRIV` 头部之后 152 字节的 D3D12 描述块（魔数 `'D12S'`、版本 2，字段见[描述块字段](../../../d3d12/sharing/shared-resources/reference.md)）。D3D9 的 `pfnOpenResource` 读到描述块时按它还原格式、宽高、mip 级数与布局，经 panfrost 借来这块分配（`WINSYS_HANDLE_TYPE_WDDM_ALLOCATION`），建出 D3D9 纹理。走这一路的只有旧式全局句柄（`CreateTexture` 的打开），来源有两种：经映射层（D3D11On12 等）以 `NON_NT_HANDLE` 共享的资源，以及 PanVK 以 `OPAQUE_WIN32_KMT` 导出的二维纹理。D3D12 自己的 `CreateSharedHandle` 只给 NT 句柄，那一种走 D3D9Ex 的 NT 句柄共享、不经描述块。

判定与换算的纯函数在 `D3D9SharedDesc.h`（命名空间 `d3d10umd_d9shared`，单测 `D3D9SharedDesc_test.cpp`）；描述块逐字段的核对与"能不能按描述块打开"复用 D3D10/11 前端的 `SharedDesc.h`，不另写一份。

来源判定（`SourceOfOpen`）的次序：

1. 私有数据长度小于 208 字节，或描述块魔数不是 `'D12S'`：走 `RKG_SURF_PRIV` 头部一路。D3D9 自建的共享面与 D3D11 建的共享面都只有 56 字节头部。
2. 描述块一路，但头部有效、且标着呈现用途（`BindFlags` 带 `PRESENT`、`MiscFlags` 带 `DISPLAYABLE_SURFACE`，或头部 `flags` 非 0）：走头部一路。D3D12 建的交换链缓冲属于这一类，它的呈现属性与立体右眼偏移只记在头部。
3. 描述块一路，但描述块的格式是 D3D9 的四种视频格式（`NV12`、`P010`、`YUY2`、`AYUV`）：走头部一路的视频路线。`YUY2` 与 `AYUV` 是单平面，D3D10/11 一侧的判定会把它们判给描述块，而 D3D9 的视频表面只有头部一路的视频路线建得出平面别名，所以 D3D9 在描述块一路之前先把它们退回头部。
4. 描述块一路，但描述块核对不合格、头部魔数有效且取得了分配 `Size`：退回头部一路，写一行退回的原因（见下面的日志行）。
5. 其余走描述块一路。

描述块一路的拒绝次序（第一处不合格即返回）：先要打开分配的分配级私有数据（它记的 `Size` 同时是描述块核对与布局核对的输入），再按 `SharedDesc.h` 逐字段核描述块；D3D9 自己的四条紧随其后，次序固定；最后是格式换 pipe 格式、屏收绑定、导入与记录子资源。

| 字段 | 条件 | 原因短语原文 |
|---|---|---|
| `RKG_ALLOC_PRIV2` | 打开的分配没有合格的分配级私有数据 | `the opened allocation carries no allocation private data` |
| 描述块各字段 | 描述块自身的核对不合格（`SharedDesc.h` 的 `PlanOf`：字段范围、二维单采样单平面、`CROSS_API`、不含深度模板资源标志、AFBC 族带 UAV） | 由共用描述块头给出 |
| `depth_or_array_size` | 不是 1 | `is not 1, D3D9 has no texture arrays` |
| `format` | 是四种视频格式之一 | `is a D3D9 video format, which opens through the RKG_SURF_PRIV head only` |
| `format` | 打开一侧的格式对照解不出（`dxgi_to_format` 回 0，例如无类型格式与块压缩格式） | `is not a format the D3D9 driver translates` |
| `format` | 换出的 D3D9 格式是深度格式（`D24S8`、`D16`、`D32F_LOCKABLE`） | `is a depth format, D3D9 does not share depth-stencil surfaces` |
| `format` | 换不出 pipe 格式 | `has no pipe format in the D3D9 driver` |
| `bind_flags` | 屏不支持这个格式与这组绑定 | `the screen does not support this format with these bind flags` |
| `hAllocation` | 导入被 panfrost 拒（panfrost 已写第一处差异的字段与取值） | `the import rejected the shared layout, see the panfrost log line for the field and values` |
| `mip_levels` | 记录子资源时内存不足 | `out of memory for the D3D9 resource records` |

层数一条的理由是 D3D9 没有纹理数组，运行时自己也只放过数组长为 1；深度一条与建资源一侧对称——共享的深度模板按 `depth-stencil` 拒绝（见"共享资源的建立"一节），它挡的是不带深度模板资源标志、格式却是深度格式（DXGI 40、45、55）的描述块。

描述块的布局类别为 4（D3D12 深度模板重建布局，描述块里记的取值是 4）时按描述块核对的专门原因拒绝：字段 `layout_class`、取值 4、原因 `is the D3D12 depth-stencil rebuild layout, only the D3D12 driver opens it`。D3D9 不按建图参数重建这个布局，与 D3D10/11 前端共用同一份核对，不另写判定；单测 `D3D9SharedDesc_test.cpp` 钉住这一例（类别 4、开发板实测的 `D32_FLOAT` 形态）。

导入交给 panfrost 的 `winsys_handle`：类型 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION`，句柄取打开的分配；行距取描述块的 `row_pitch`，总长取 `image_size`，修饰符取描述块；`wddm_owned = 0`（这块分配归运行时资源管，最后一次放只 `Unlock2`）；`wddm_shared_desc` 指向私有数据偏移 56 处，panfrost 据此用三个打开方共用的 `pan_wddm_shared_layout_check` 重算布局并逐项核对；`wddm_scanout_only` 按创建方的分配私有标志取 `AllocPrivScanoutOnly`（只能放在扫描段的分配，驻留宽限期固定 1 s）。模板是二维、单层、单采样，`last_level` 取级数减一，宽高取描述块；绑定只换两位——资源标志带 `SHADER_RESOURCE` 给 `PIPE_BIND_SAMPLER_VIEW`、带 `RENDER_TARGET` 给 `PIPE_BIND_RENDER_TARGET`（D3D9 没有 UAV，`UNORDERED_ACCESS` 不换；导入的布局只由格式、维度、尺寸、级数、修饰符与行距决定，与绑定无关）。创建方的分配私有标志带 `F_NO_CPU_VISIBLE` 或 `F_SCANOUT` 时模板加 `PIPE_RESOURCE_FLAG_UNMAPPABLE`。各级子资源的宽、高、行距与片距按 `LevelOf` 算，每级一个子资源，分配句柄取打开的那个。

CPU 映射的判定沿用 `D3D9OpenCpuDecisionFor`：打开的资源按规范不能被打开方锁，读回经 `GetRenderTargetData`（`Blt`）。

成功的行，前 3 次打开各写一行（关键行，缺省落盘），此后不再写：

```
d3d9ddi: OpenResource #1: opened D3D12 shared description 64x64 mips 1 dxgi=87 format=21 pitch 256 size 16384 modifier 0x0 layout_class=0 hAllocation=0x… cpu_invisible=0
```

拒绝的行，按"字段|原因"分桶，同一原因只写第一次、之后只计数；桶数 16，表满时写一次说明。所有拒绝都回 `E_OUTOFMEMORY`，与头部一路的核对失败、D3D10/11 前端相同：

```
OpenResource D3D12 shared description rejected: format=10 (is not a format the D3D9 driver translates) resource=0x… km=0x… hAllocation=0x… -> E_OUTOFMEMORY
```

退回头部一路的行，同一"字段|原因"只写第一次：

```
OpenResource D3D12 shared description not usable: sample_count=2 (is not one sample, the D3D11 driver opens single-sampled textures only) hAllocation=0x…; the valid RKG_SURF_PRIV head is used
```

`OpenResource exit` 行的末尾带 `source=description|head|video|km-handle|none`：分别是描述块一路、头部一路、头部的视频路线、按内核资源句柄导入，`none` 表示在选定路径之前就被拒（入参不全或状态门）。拒绝出口的 `description=not-returned` 行同样带 `source=`。

## 打开后的运行时行为

`D3DDDIARG_OPENRESOURCE` 对驱动只有 `hResource` 一个出参；格式、池与资源类型不是运行时从驱动私有结构体读回的字段 [SDK: um/d3dumddi.h:671-688]。电脑上 x64 `d3d9.dll` 10.0.26100.9711 的 `OpenResourceLH` 在驱动调用后先检查 HRESULT，成功时保存驱动句柄；后面的内部 `0x8000` 标志分支只补抄标志，不增加格式或用途检查。因此不能用“没有拒绝行”推断驱动已返回 `S_OK`，先看 `OpenResource exit` 的 HRESULT 与句柄。

电脑上的 NVIDIA 成功对照还表明：D3D11 源纹理只带 `D3D11_BIND_RENDER_TARGET` 也能由 D3D9 以 `D3DUSAGE_RENDERTARGET` 打开——这只在内核驱动声明了可显示分配能力的适配器上成立（NVIDIA 声明了，本驱动现也声明，开关 `Displayable` 非 0 时，见"D3D11 运行时什么时候写宽、高与格式"一节）；D3D11 设备的功能等级 11_0、10_1、10_0、9_3，绑定只有渲染目标或渲染目标加着色器资源，D3D9 以纹理（用途 `RENDERTARGET` 或 0）或渲染目标面打开，全部 `S_OK`（电脑实测）。打开后的 SYSTEMMEM 读回序列是 `CreateResource2` → NotifyOnly 写锁/解锁 → `Blt(dst=SYSTEMMEM, src=打开纹理)` → NotifyOnly 读锁/解锁；没有固定调用 `GetPitch`、`ResolveSharedResource`、`GetCaptureAllocationHandle` 或 `QueryResourceResidency`。本驱动的 `Blt` 拷贝失败另写 `Blt failed reason=copy-rect-pipe`，带源/目的句柄、子资源、格式、池与源 pipe 描述，供区分打开失败与后续镜像读返回失败。

### 打开别的 API 建的共享资源：运行时在调驱动之前的核对

D3D9 运行时打开共享句柄的顺序是：`D3DKMTQueryResourceInfo` 取各段大小 → `D3DKMTOpenResource` 在内核里打开 → 按运行时私有数据核对 → 合格才调驱动的 `pfnOpenResource`。核对不合格时运行时关掉刚打开的资源、回 `E_INVALIDARG`，驱动一个入口都收不到。依据是电脑上 x64 `d3d9.dll` 10.0.26100.9549 的 `OpenResourceLH`（公开符号）反汇编与实机断点：

| 运行时私有数据的字段 | 核对 |
|---|---|
| 总长 | 不小于 0x38 字节；D3D9 建的是 88 字节，DXGI（D3D11）建的是 104 字节 |
| +0x04 | 建资源的一方：1 是 D3D9，4 是 DXGI；DXGI 的资源走下面几项 |
| +0x08、+0x0C | 宽、高，与 `CreateTexture` 请求的相同 |
| +0x10 | DXGI 格式。运行时先按自己映像里的 95 项 `{DXGI, D3DFORMAT}` 表把它换成 D3D9 格式（取第一项匹配），再按一张跳转表分两支：只有 DXGI 10、24、28、29、87、88 往下核对，其余值与越界值落到同一个出错点 |
| +0x14 | 不大于 1 |
| +0x1C | 为 0 |

+0x10 的放行集合是 `R16G16B16A16_FLOAT`（10）、`R10G10B10A2_UNORM`（24）、`R8G8B8A8_UNORM`（28）、`R8G8B8A8_UNORM_SRGB`（29）、`B8G8R8A8_UNORM`（87）、`B8G8R8X8_UNORM`（88）；11、65、85、86、91、93、115 与三种深度格式都不在里面。放行分支逐项比应用请求的宽（对 +0x08）、高（对 +0x0C）与格式（对换出的 D3D9 格式），不等即出错；所以应用打开 FP16 要给 `D3DFMT_A16B16G16R16F`（113），打开 `R8G8B8A8_UNORM_SRGB` 要给 `D3DFMT_A8B8G8R8`（32）。换算表对上本节关心的值：10 → 113、29 → 32、91 → 21、93 → 22，与内核 `RkgSurfDxgiToD3dddi` 相同。这一段的依据是电脑上 x64 `d3d9.dll` 10.0.26100.9818 的反汇编（该版本没有公开符号，这段代码与 9549 版 `OpenResourceLH` 相同）。

所有不合格的分支都落到同一个出错点，之后调 `D3DKMTDestroyAllocation`。DXGI 运行时私有数据（`d3d11.dll` 的 `D3D11_DXGI_SHARED_RESOURCE`，共 0x68 字节）+0x1C 是 keyed mutex 位，+0x28 是 NT 句柄位，+0x38 是资源维度（3 = 二维纹理），+0x3C 起是一份 `D3D11_TEXTURE2D_DESC`（宽、高、mip 数、数组长、格式、采样数、质量、用途、绑定、CPU 访问、杂项）。

开发板实测（三个架构相同）：D3D9 打开 D3D11 建的、只绑 `RENDER_TARGET` 的纹理回 `0x80070057`；打开的那个进程的用户态日志里没有 `OpenResource` 行，内核日志里该 D3D9 设备打开 D3D11 那块分配后约 0.1 ms 就关掉。因此这一次是运行时在上表的核对里拒的，不是驱动的 `OpenResource` 或之后的读回；不合格的是 +0x08、+0x0C（见下两节）。同一轮日志里 `OpenResource exit hr=0x00000000` 那一行属于 `-share` 的子进程：它打开的是 D3D9 自建的共享纹理，读回正确（`sh_child` PASS）。

电脑实测（NVIDIA，缺省模式）：D3D9Ex 打开 D3D11On12 与 D3D11 建的 `R16G16B16A16_FLOAT` 共享纹理（`CreateTexture` 的格式给 `A16B16G16R16F`）读回逐字节相同，与上表的放行集合一致；DXGI 91、93 两张共享纹理的打开都回 `0x80070057`，同样在放行集合之外。`R8G8B8A8_UNORM_SRGB` 两项在 D3D9 一侧就被挡：`CheckDeviceFormat` 回 `0x8876086a`（`D3DERR_NOTAVAILABLE`，NVIDIA 的 D3D9 不收 `A8B8G8R8` 作渲染目标纹理），探针仍打开一次、回 `0x8876086c`（`D3DERR_INVALIDCALL`），所以 sRGB 采样与写出两步在电脑上没有运行过，第一次在开发板上。D3D9Ex 自建的共享 `A16B16G16R16F` 交 D3D11 打开，读回也逐字节相同。

### D3D11 运行时什么时候写宽、高与格式

+0x08～+0x14（宽、高、格式、数组长）是专给别的 API 打开用的描述，D3D11 运行时只在纹理"可跨 API 共享"时写；不写时这四项为 0，D3D9 按上表的 +0x08、+0x0C 核对不过，回 `E_INVALIDARG`。依据是电脑上 x64 `d3d11.dll` 10.0.26100.9711（公开符号）的 `CDevice::InitSharedResource2DCreationParams`：先由 `FillNonCrossShareableResourceStruct<D3D11_TEXTURE2D_DESC>` 填长度、建资源方、维度与整份描述，前部清 0；再调 `CDevice::IsCrossApiShareableTexture2D`，返回真才写前部四项。该函数的条件（全部满足才为真）：

| 项 | 条件 |
|---|---|
| 格式 | `R16G16B16A16_FLOAT`、`R10G10B10A2_UNORM`、`R8G8B8A8_UNORM`、`R8G8B8A8_UNORM_SRGB`、`B8G8R8A8_UNORM`、`B8G8R8X8_UNORM` 与两个 `_SRGB`；另有几种格式只在设备的扩展条件下算 |
| mip 数 | 不大于 1 |
| 绑定 | 恰好是 `RENDER_TARGET \| SHADER_RESOURCE`（0x28）；或者设备的"扩展跨 API 共享"标志为真，这时绑定只要在 `SHADER_RESOURCE`、`RENDER_TARGET`、`UNORDERED_ACCESS`、`DECODER`、`VIDEO_ENCODER` 之内即可（只带 `RENDER_TARGET` 也算） |
| 用途、CPU 访问、纹理布局 | `DEFAULT`、0、0 |
| 杂项 | `SHARED`、`SHARED_KEYEDMUTEX`、`GDI_COMPATIBLE` 及其与 `SHARED_NTHANDLE` 等的几种组合之一 |
| 采样 | 1 个采样、质量 0 |

设备的"扩展跨 API 共享"标志在建设备时定：运行时用 `D3DKMTQueryAdapterInfo` 查 `KMTQAITYPE_DRIVERVERSION` 与 `KMTQAITYPE_WDDM_3_0_CAPS`，内核驱动版本不低于 WDDM 2.7、且 `D3DKMT_WDDM_3_0_CAPS.DisplayableSupported`（第 3 位）为 1 时置真（AMD 的适配器另要求 WDDM 3.1）`[SDK: shared/d3dkmthk.h:2456；shared/d3dkmdt.h:2185-2199]`。这一位来自内核驱动在 `DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport` 的声明 `[SDK: shared/d3dkmddi.h:2478]`。用户态驱动的能力报告与建资源路径都改变不了这两项：运行时私有数据由运行时在调驱动之前写好。

本驱动的内核驱动现声明 `DisplayableSupport = 1`（显示打开、`vop_mmu` 就绪即光圈段可用、注册表开关 `Displayable` 非 0 时；开关设 0 回到不声明），D3D11 运行时对只绑 `RENDER_TARGET` 的共享纹理也写宽、高与格式，D3D9 打得开。探针 `-share` 判定的那一项（`sh_d3d9`）按 `RENDER_TARGET | SHADER_RESOURCE` 建 D3D11 纹理；只带 `RENDER_TARGET` 的另建一张交 D3D9 打开，D3D11 设备查到 `DisplayableTexture=1` 时计入 pass/fail（判据 `sh_rt_only`，见 [d3d9probe](../../testing/d3d9probe/README.md)），否则只打一行 `share: record` 记录（绑定、返回码与运行时私有数据前 6 个双字）。声明前的板上记录：只带 `RENDER_TARGET` 的纹理 D3D9 打开回 `0x80070057`（开发板实测，三个架构相同；声明后的板上行为由 `sh_rt_only` 判据核对）。电脑上的对照（NVIDIA，电脑实测）：该标志在 NVIDIA 设备上为 1；用调试器在 `IsCrossApiShareableTexture2D` 入口把它改成 0 后，功能等级 11_0、10_1、10_0、9_3 下只带 `RENDER_TARGET` 的纹理 D3D9 打开全部回 `0x80070057`，`RENDER_TARGET | SHADER_RESOURCE` 的全部 `S_OK`，与声明前的板上失败相同。

### 板上与电脑的运行时私有数据对照

运行时私有数据由运行时自己写，驱动写的是资源级与分配级私有数据。电脑上 NVIDIA 的 D3D11 共享纹理资源级私有数据 0 字节、分配私有数据合计 586 字节、1 个分配；本驱动的 D3D11 共享纹理资源级私有数据是 56 字节的 `RKG_SURF_PRIV`、分配级 48 字节。探针 `-share` 的 `share: kmt …` 行（见 [d3d9probe](../../testing/d3d9probe/README.md)）在 D3D9 打开之前用 D3DKMT 读出这几段的大小与运行时私有数据。下面两段对照行里的 `d3d11-created` 都是只带 `RENDER_TARGET`（绑定 0x20）的 D3D11 纹理；探针现在的 `kmt d3d11-created` 行是 `RENDER_TARGET | SHADER_RESOURCE` 的纹理，描述里的绑定是 0x28，只带 `RENDER_TARGET` 的纹理的前 6 个双字在 `share: record` 一行。电脑上的对照行（NVIDIA，电脑实测，每行 26 个双字）：

```
share: kmt d3d11-created handle=0x80001dc2 query nt=0x00000000 runtime=104 total=586 resource=0 allocations=1
share: kmt d3d11-created runtime[104 B]: 00000068 00000004 00000040 00000040 00000057 00000001 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000003 00000040 00000040 00000001 00000001 00000057 00000001 00000000 00000000 00000020 00000000 00000002
share: kmt d3d9-created runtime[88 B]: 00000058 00000001 00000040 00000040 00000057 00000001 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000015 00000003 08000001 00000000 00000040 00000040 00000001 00000000
```

板上本驱动的同一行（开发板实测，三个架构相同）：

```
share: kmt d3d11-created handle=0x40000142 query nt=0x00000000 runtime=104 total=48 resource=56 allocations=1
share: kmt d3d11-created runtime[104 B]: 00000068 00000004 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000003 00000040 00000040 00000001 00000001 00000057 00000001 00000000 00000000 00000020 00000000 00000002
```

两行只差 +0x08～+0x14 四个双字：板上是 0，电脑上是宽 64、高 64、格式 0x57 与数组长 1。维度与描述的位置相同（+0x38、+0x3C）；描述里的绑定是 0x20（只有 `RENDER_TARGET`）。原因是上一节的"扩展跨 API 共享"标志：电脑上为 1；板上的 0 是能力声明前的实测，现在的内核驱动声明了该能力，开关 `Displayable` 非 0 时板上也为 1。D3D9 一侧建的共享纹理（`d3d9-created`）两边相同。

打开方对 `RKG_SURF_PRIV` 的校验（魔数、版本、单 mip 单 array 单采样、恒线性、几何上限）与分配级 `RKG_ALLOC_PRIV2` 的尺寸核对在[资源与分配](../alloc/README.md)的"打开资源"一节，两边共用同一套私有数据。板上实收的私有数据字段来自 D3D10/11 侧共享面（dwm 建的 `B8G8R8A8` 1024x832，`MiscFlags=0x2`、`BindFlags=0xa8`）（开发板实测）；D3D9 侧 `SharedResource` 的建资源未上过板，单测按 SDK 逐值并注明，上板后回填。探针 `-share` 见 [d3d9probe](../../testing/d3d9probe/README.md)：电脑的缺省模式与 `-warp` 都四路全过（D3D9Ex 自建与自读回、子进程跨进程打开、D3D11 打开 D3D9Ex 纹理、D3D9Ex 打开 D3D11 纹理）。D3D11 一侧要与 D3D9 设备在同一块 GPU 上：开发板上 D3D9 设备与 D3D11 设备都落在 WARP 适配器时，D3D9 打开 D3D11 纹理回 `0x80070057`，本驱动的日志里没有 `OpenResource` 行（开发板实测）。限制（能力声明前的开发板实测）：板上本 GPU 两侧（`match=vendor+device`）时，D3D9 打开只带 `RENDER_TARGET` 的 D3D11 纹理回 `0x80070057`，是运行时在调驱动之前拒的，原因见"D3D11 运行时什么时候写宽、高与格式"一节。声明能力后这一限制解除（D3D11 运行时对只绑 `RENDER_TARGET` 的纹理也写宽、高与格式），探针的 `sh_rt_only` 在查到 `DisplayableTexture=1` 时把这一种计入 pass/fail（见 [d3d9probe](../../testing/d3d9probe/README.md)）；按 `RENDER_TARGET | SHADER_RESOURCE` 建的纹理在板上的打开与读回未上板验证。

## 未实现的部分

- `D3D9_FMT_X8B8G8R8` 等无 DXGI 对应值的格式不能共享：格式对照收不了，按 `no-dxgi-format` 拒。
- 无类型格式（`R8G8B8A8_TYPELESS` 等）与块压缩格式（BC1 等）的共享纹理按格式拒：打开一侧的格式对照解不出（`format` 字段、`is not a format the D3D9 driver translates`）。
- 格式对照里的 `R16G16B16A16_UNORM`（11）、`A8_UNORM`（65）、`B5G6R5_UNORM`（85）、`B5G5R5A1_UNORM`（86）、`B4G4R4A4_UNORM`（115）、`B8G8R8A8_UNORM_SRGB`（91）、`B8G8R8X8_UNORM_SRGB`（93）与三种深度格式（40、45、55）都不在 D3D9 运行时的放行集合里（10、24、28、29、87、88），实际在调驱动之前就被运行时拒（`0x80070057`）；驱动照常按格式对照打开，深度格式在驱动一侧按 `depth-stencil` 拒，不另设判定。
- 共享的跨 API 同步照[资源与分配](../alloc/README.md)的打开路径走，没有单独的屏障；生产端与消费端的读写次序由应用的 `pfnResolveSharedResource` 与 flush 保证（未验证）。
- 让出与收回的板上行为未验证：入口在 WIN8 块里；板上首次实收后回填单测（见"显存让出与收回"一节）。
- D3D9 打开本驱动上 D3D11 建的、绑定只有 `RENDER_TARGET`（或其它不等于 `RENDER_TARGET | SHADER_RESOURCE` 的组合）的共享纹理，在内核驱动声明 `DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport`（WDDM 3.0 的可显示分配能力）之前：D3D11 运行时不写给别的 API 用的宽、高与格式，D3D9 运行时在调驱动之前回 `0x80070057`（D3D10/11 前端与 D3D9 前端都改变不了，见"D3D11 运行时什么时候写宽、高与格式"一节）。本驱动现已声明该能力（开关 `Displayable` 非 0 时），这一条只适用于开关设 0 的对照；绑定为 `RENDER_TARGET | SHADER_RESOURCE` 的不受开关影响。

依赖（原因按未完成模块写在这里）：

- [设备创建与函数表](../../device/create/README.md)（`D9-DEV-CREAT`）：本模块的入口是设备函数表的成员；让出与收回入口在高档块里（编译档 WDDM1_3 起可见），处置为 REAL。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）
被依赖：[呈现与全屏](../../present/README.md)（`D9-PRES`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `README.md`：本文件。
- [testing.md](testing.md)：本模块的源码范围与验证判据表。
- `board-checks.psd1`：本模块的上板判据，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。切片 `share-d3d12` 判 `d3d9probe -share` 的 `RESULT` 行、`sh_child`、`sh_d3d9` 与 ARM64、x64 的 `sh_d3d12`（`sh_d3d12` 在 x86 上只记录），另记 D3D12 用户态驱动日志里的共享计划行与内核日志是否干净。切片 `share-formats` 判 FP16 与 sRGB 五项：`sh_d11_f16`、`sh_d11_srgb`、`sh_d9_f16` 三个架构都判，`sh_d12_f16`、`sh_d12_srgb` 与 sRGB 采样、写出两条子判只在 ARM64、x64 上判（x86 只记录），并记 DXGI 91、93 的记录行、五组 `share: kmt …-created` 行与内核日志。D3D9 用户态驱动的日志不在切片的取数范围内（运行器只取 `d3d12umd` 前缀），另取 `d3d10umd` 前缀的日志核对 `OpenResource #<n>: opened D3D12 shared description …` 与 `OpenResource exit … source=description` 两行，以及共享 FP16 的 `CreateResource shape … -> own-allocation` 与非共享 FP16 渲染目标的 `… -> tiled-format` 两行（探针见 [d3d9probe](../../testing/d3d9probe/README.md)）。
