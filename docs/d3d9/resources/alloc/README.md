---
id: D9-RES-ALLOC
title: 资源与分配
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoResource.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9UserMem.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9UserMem_test.cpp
  - driver/rk3588gpu_wddm.h
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 资源与分配

D3D9 的资源建在 `D3D9Resource.cpp` 的 `D3D9CreateResource`。呈现用的表面（交换链表面与可呈现的普通渲染目标）由前端自己建内核分配，并挂两级分配私有数据（资源级 `RKG_SURF_PRIV`、分配级 `RKG_ALLOC_PRIV2`）；其余要 GPU 的资源经 gallium 由 panfrost 建（kmod 建分配时自己填分配级私有数据）；纯 CPU 资源不建内核分配。打开资源按同一套私有数据还原。

## 职责

- 负责：`pfnCreateResource`、`pfnOpenResource`、`pfnDestroyResource`；D3D9 格式到 gallium 格式与绑定位的映射；呈现用表面的自建分配与两级私有数据；分配销毁归属的调用。
- 不负责：锁标志映射与上传，归[Lock 与上传](../lock/README.md)（`D9-RES-LOCK`）；资源间的拷贝与填充，归[位块传输与填充](../blt/README.md)（`D9-RES-BLT`）；`Lock2`/`Unlock2` 与 BO 生命周期，归[用户态公共层 › kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 路径分流与格式映射 | `D9-RES-ALLOC-ROUTE` | D3D9 格式到 `pipe_format` 的映射，管道目标、绑定与用途的推导，建资源形态的限频日志 | `D3D9Resource.cpp` 的 `D3D9FormatToPipe`、`D3D9PipeBind`、`D3D9PipeTarget`、`D3D9ResourceLogShape` |
| 自建分配与两级私有数据 | `D9-RES-ALLOC-OWN` | 哪些表面由前端自建分配的判定、两级私有数据的字段构建、`pfnAllocateCb` 建分配并按 WDDM 分配句柄导入 | `D3D9Alloc.h`；`D3D9Resource.cpp` 的 `D3D9CreateOwnAllocResource` |
| 打开资源 | `D9-RES-ALLOC-OPEN` | 按 `RKG_SURF_PRIV` 还原呈现用表面并按不可信输入校验；其余打开按内核资源句柄导入；判定打开的分配能不能 CPU 映射 | `D3D9Resource.cpp` 的 `D3D9OpenResource`；`D3D9Alloc.h` 的 `surf_priv_check`、`open_cpu_invisible` |
| 资源对象与建毁流程 | `D9-RES-ALLOC-LIFE` | `CreateResource` 主体、子资源几何与初始数据、销毁次序与分配收回的调用 | `D3D9Resource.cpp` 的 `D3D9CreateResource`、`D3D9CopyInitialData`、`D3D9DeallocateResource`、`D3D9DestroyResource` |

## 建资源的两条路径

| 资源 | 建法 | 分配私有数据 |
|---|---|---|
| 交换链颜色表面：`Flags.Primary` 或 `Flags.DiscardRenderTarget`，且不含 `ZBuffer` | 前端 `pfnAllocateCb` 自己建分配，`hResource` 挂运行时资源；取得分配句柄经 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` 句柄导入 panfrost（自有，携带 `hRTResource`） | 资源级 `RKG_SURF_PRIV` + 分配级 `RKG_ALLOC_PRIV2` |
| 可呈现的普通渲染目标：`Flags.RenderTarget` 且不含 `Texture`、`CubeMap`、`Volume`，单面、单 mip、无 MSAA、格式可走自建线性分配（`D3D9Alloc.h` 的 `own_alloc_format`） | 同上 | 同上 |
| 其余要 GPU 的资源（纹理、渲染目标纹理、深度模板、缓冲、多 mip、MSAA、立方体、体纹理） | `screen->resource_create`（panfrost） | kmod 的 `wddm_bo_alloc` 每块 BO 填 `RKG_ALLOC_PRIV2` |
| 纯 CPU 资源（系统内存且不参与绘制） | 不建内核分配，只用 CPU 后备 | 无 |
| 用户内存资源：`CreateResource2` 带 `Flags2.UserMemory`，SYSTEMMEM 池、单层的平面表面或二维纹理 | 不建内核分配，也不建 gallium 资源；子资源直接指向程序给出的内存，行距按 `SysMemPitch`。判定与日志见[共享资源与显存让出](../shared-offer/README.md#CreateResource2) | 无 |

- 呈现用的表面必须采用自建分配：Present 的源要交 KMT 分配句柄，屏建资源没有句柄。D3D10/11 前端按 `D3D10_DDI_BIND_PRESENT` 收窗口后备缓冲，D3D9 用同一口径。
- 窗口交换链的 `D3DSWAPEFFECT_COPY` 后备缓冲没有置 `Flags.Primary` 与 `Flags.DiscardRenderTarget`，它是普通渲染目标，因此同样采用自建分配。开发板实测 `d3d9probe -clear` 的后备缓冲就是这个形态：`D3DFMT_X8R8G8B8`（22）、256×256、单面、单 mip、无 MSAA，pipe 格式 282、bind 为 `0x100082`（`PIPE_BIND_RENDER_TARGET | PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SHARED`）。
- D3D9Ex flip 模型的后备缓冲按 `Flags.Texture` 与 `SharedResource` 到达。当它是不含立方体与体维度的共享渲染目标时，建资源加 `PIPE_BIND_DISPLAY_TARGET`：缺该位时资源建成不可扫描的 OPTIMAL 图像，内核翻页呈现黑色。加了该位后它仍是屏建资源（多 mip 与纹理用途不进自建分配），翻页经 `Flags.SharedResource` 的跨进程路径。
- 渲染目标纹理留在屏建：它要被采样，线性布局下失去 OPTIMAL 平铺的代价没有收益。代价：可呈现的普通渲染目标变成线性、CPU 可见的分配，`CreateRenderTarget` 建的离屏目标同样如此；绘制与读回都经过拷贝与映射型操作，不依赖平铺。
- 深度模板只绑 `PIPE_BIND_DEPTH_STENCIL`，置 `Texture`/`CubeMap`/`Volume` 时加采样位，不带 `PIPE_BIND_SHARED`：panfrost 提交深度任务时拒绝 `PAN_BIND_SHARED_MASK`。`own_path` 先排除 `ZBuffer`，因此 `DiscardRenderTarget|NotLockable|ZBuffer` 的深度面也走屏建，不会因 `DiscardRenderTarget` 被当成交换链颜色表面；这样也不会把 D24S8 的 DXGI 格式交给只描述颜色共享表面的 KMD 路径。autogen mip 与需读回的池对可拷贝的颜色格式加渲染目标位，供 mip 生成与读回拷贝使用。

## 视频格式资源

NV12、P010、YUY2、AYUV 四种视频格式的资源（DXVA2 的解码目标、视频处理的输入与输出、离屏表面）不分流到上面两条路径，由 `D3D9VideoResource.cpp` 单独建：一次 `pfnAllocateCb` 建整份分配，按布局把每个平面导入一个 pipe 资源（平面别名）。布局只从 `VideoFormatLayout.h` 的 `vfmtComputeLayout` 与 `VideoFormat.h` 的 `vfmtPlaneExtent` 取，与 D3D11 一侧的视频格式资源（`VideoResource.cpp`）同一个函数，两侧同尺寸资源的行距、色度偏移、层距与分配大小逐值相同；D3D9 的格式值、资源标志与用途到入参的换算在纯逻辑头 `D3D9VideoState.h`。

| 项 | 规则 |
|---|---|
| 用途与对齐高度 | 设有 `DecodeRenderTarget` 位的 NV12、P010 按 `align(Height, 64)` 排（色度起点在 `行距 × 对齐高度`），P010 另带紧凑区；离屏表面、设有 `VideoProcessRenderTarget` 位的表面与纹理按逻辑高度 `Height` 排 |
| 子资源 | 子资源数即层数，子资源号即层号；每层同宽高、单面，布局按第 0 层的几何算一次 |
| 共享 | 建方把宽、`Height`、行距、层数与绑定写进资源级 `RKG_SURF_PRIV`（格式装 DXGI 原值），打开方按同一模板重算布局、行距取创建方写的值，布局总大小不超过打开的分配大小 |
| 拒绝 | 不是四种格式、带解码位的 YUY2 与 AYUV、同时置解码位与视频处理渲染目标位、按子采样不合格的奇数宽高（`vfmtCheckSize`）、多 mip、多重采样、立方体与体纹理、层数为 0、用户内存资源；每处写对象、字段与取值，回 `E_INVALIDARG` |
| 日志 | 前 3 个资源各写一行 `d3d9ddi: video resource #<n>: fmt=… dxgi=… <宽>x<高> layers=… purpose=… pitch=… chroma=… slice=… total=… compact-pitch=… hAllocation=…`；打开共享表面的行首是 `video shared surface` |

- 平面别名按用途绑位：视频处理的渲染目标另加渲染目标位（之后经 pipe 绘制），其余只有采样位。初始数据按平面写入，源按调用方的 `SysMemPitch` 与 `Height` 排，只写逻辑高度的行。
- 销毁沿用自建分配的口径：先 `pipe->flush`，BO 最后一次释放由 kmod 按运行时资源句柄发 `Deallocate2`；第 0 个平面别名就是 `D3D9Resource::pipe_resource` 的那一份引用。
- 视频字段是 `D3D9Resource::video`（布局、别名、紧凑区与分配句柄）；`Lock` 与压缩缓冲见 [Lock 与上传](../lock/README.md)。

## 判定的原因与日志

自建分配的判定是纯逻辑（`D3D9Alloc.h` 的 `own_path`），判定结果同时供分流与形态日志使用。不采用自建分配时按原因只记一次，原因按判定顺序：

| 原因 | 条件 |
|---|---|
| `not-swapchain` | 既不是交换链表面，也不是渲染目标 |
| `sampled-render-target` | 渲染目标携带采样用途（`Texture`、`CubeMap`、`Volume`） |
| `multi-surface` | 面数多于 1 |
| `mip-chain` | mip 链或 autogen mip |
| `msaa` | 多重采样 |
| `not-2d` | 立方体或体纹理 |
| `no-dxgi-format` | 格式没有 DXGI 对应值，无法记入 `RKG_SURF_PRIV` |
| `tiled-format` | 格式可以共享（有 DXGI 对应值），但非共享的呈现表面不走自建线性分配、保留 panfrost 的平铺或 AFBC 布局；目前只有 `A16B16G16R16F`（判定在 `own_alloc_format`） |
| `depth-stencil` | 深度模板不走自建分配；优先于 `DiscardRenderTarget` 的交换链颜色表面判定 |

日志有两处，互不重复：

- 交换链表面进不了自建分配时写 `swapchain surface uses screen allocation reason=<原因>`，同一原因只写第一次（`D3D9ResourceLogOwnPathMiss`）。
- 每个建资源形态写一行 `CreateResource shape`（`D3D9ResourceLogShape`），同一形态第一次写全、之后每 256 次写一行并携带次数。行尾是采用哪条路：`-> own-allocation`，或上面的原因名，另加几个不建内核分配的形态：`no-allocate-callback`（运行时没有提供 `pfnAllocateCb`，落回屏建）、`cpu-only-plain`（纯 CPU 资源）、`user-memory`（用户内存资源）、`unsupported-format` 与 `no-screen`（格式不支持、没有屏）。形态表的 key 取 `Flags` 原值、格式、池、面数、mip 数、多采样六项；宽高与 pipe 格式只写第一次见到的值，不参与 key。表容 32 项，满了只写一行 `resource shape table full`。

## 两级分配私有数据

结构与常量在共享契约头 `driver/rk3588gpu_wddm.h`：资源级 `RKG_SURF_PRIV`（56 B）挂在 `D3DDDICB_ALLOCATE.hResource` 上，打开资源时运行时原样还回；分配级 `RKG_ALLOC_PRIV2`（48 B）携带请求尺寸，KMD 只接受 Version 2。dxgkrnl 对资源级私有数据只透传不解码，KMD 不读它。

布局约定：恒线性（`DRM_FORMAT_MOD_LINEAR`）、单 mip、单 array 元素、无 MSAA；行距按 KMD 标准分配口径 256 B 对齐，分配请求尺寸 = 行距 × 高（4 KiB 取整由 KMD 做）。

主表面（`Flags.Primary`）多置两位：分配的 `D3DDDI_ALLOCATIONINFO2.Flags.Primary` 与 `VidPnSourceId`，运行时靠这两位识别主表面；分配级私有数据同时置 `RKG_ALLOC_PRIV_F_SCANOUT`，KMD 据此只放可扫描内存段。其余呈现用表面保持 0：CPU 可见，`Lock2` 读回要用。

主表面放光圈段（段 1），光圈段是系统内存、分配报 `CpuVisible = 1`；用户态现有的不可映射处理不动。建资源时前端据此置 `D3D9Resource::cpu_invisible`（`D3D9Alloc.h` 的 `alloc_cpu_invisible`），对它的拷贝、读回、Lock 与上传都改由 GPU `blit` 经线性暂存纹理中转，见[位块传输与填充](../blt/README.md)的"CPU 映射不了的主表面"。打开别的进程建的分配时按同一条规则判定（见"打开资源"一节）：规则只看分配级私有标志，带 `F_SCANOUT` 或 `F_NO_CPU_VISIBLE` 时映射不了，判定是 `alloc_flags_cpu_invisible`。旧显示路径时的板上实测：主表面分配的 `Lock2` 被拒（0xC000000D）。

## D3D9 格式到私有数据的映射

`RKG_SURF_PRIV.Format` 按共享头约定装 DXGI_FORMAT 原值。D3D9 格式与 DXGI 的双向映射在 `D3D9Alloc.h`（纯逻辑，不引 WDK 头；值写死并注明出处，`D3D9Resource.cpp` 用 static_assert 对齐契约头与 SDK 头）。映射只收自建分配的表面格式：

| D3DDDIFORMAT | 值 | DXGI_FORMAT | 值 |
|---|---|---|---|
| `A8R8G8B8` | 21 | `B8G8R8A8_UNORM` | 87 |
| `X8R8G8B8` | 22 | `B8G8R8X8_UNORM` | 88 |
| `R5G6B5` | 23 | `B5G6R5_UNORM` | 85 |
| `A1R5G5B5` | 25 | `B5G5R5A1_UNORM` | 86 |
| `A4R4G4B4` | 26 | `B4G4R4A4_UNORM` | 115 |
| `A8` | 28 | `A8_UNORM` | 65 |
| `A2B10G10R10` | 31 | `R10G10B10A2_UNORM` | 24 |
| `D24S8` | 75 | `D24_UNORM_S8_UINT` | 45 |
| `D16` | 80 | `D16_UNORM` | 55 |
| `D32F_LOCKABLE` | 82 | `D32_FLOAT` | 40 |

- D3DDDIFORMAT 值取 [SDK: shared/d3dukmdt.h:799-852]，DXGI_FORMAT 值取自同名枚举 [SDK: shared/dxgiformat.h:13-131]。
- 走不了自建线性分配的 D3D9 格式不进自建分配（`own_alloc_format` 回假）：没有 DXGI 对应值的格式（例如 BGR 序的 `A2R10G10B10`（35）、`D24X8`（77）、`X1R5G5B5`（24）与调色板、浮点一类）回 `no-dxgi-format`；有共享与打开的对应值、但非共享的呈现表面不该放弃 panfrost 平铺的格式（目前只有 `A16B16G16R16F`）回 `tiled-format`。渲染目标纹理本来就不采用自建分配。
- 更大范围的 D3D9 格式到 `pipe_format` 映射（含浮点、压缩与深度变体）在 `D3D9Resource.cpp` 的 `D3D9FormatToPipe`，供屏建资源与拷贝路径使用。格式在这里映射不出时，资源只建 CPU 数据，纹理采样不到，体纹理之间的 `VolBlt` 也没有 pipe 拷贝可走；因此能力表报出的格式都要在这里有映射，例如 `A4R4G4B4`（26）映射到 `PIPE_FORMAT_B4G4R4A4_UNORM`（位序相同：16 位里 B 在最低 4 位，其上依次 G、R、A）。`BindFlags` 按资源类型推导：颜色目标装 `D3D10_DDI_BIND_RENDER_TARGET`，可采样的装 `D3D10_DDI_BIND_SHADER_RESOURCE`，深度模板装 `D3D10_DDI_BIND_DEPTH_STENCIL`，呈现用的表面装 `D3D10_DDI_BIND_PRESENT` [SDK: um/d3d10umddi.h:332-343]。

## 打开资源

`D3D9OpenResource` 先识别本驱动写的私有数据：`pPrivateDriverData` 是 `RKG_SURF_PRIV`（魔数 `TKGR`、版本 1）时按它还原——格式经上面的映射解码，几何与绑定从字段重建，分配句柄取打开信息里的 `hAllocation`，经 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` 导入（借来：最后一次放只 `Unlock2`）。私有数据是跨进程来的，按不可信输入核：魔数、版本、恒线性单面布局、宽高与行距上限（与 D3D10/11 前端同一套阈值）；打开的分配携带 `RKG_ALLOC_PRIV2` 时核"行距 × 高不超分配大小"，取不到只记一行、不拒。

- 校验不过返回 `E_OUTOFMEMORY`，日志写原因与各字段取值（`OpenResource rejected RKG_SURF_PRIV reason=…`），同一原因只写第一次。
- 打开的分配能不能 CPU 映射由 `D3D9Alloc.h` 的 `open_cpu_invisible` 判定，结论记进 `D3D9Resource::cpu_invisible`，两条打开路径都判。依据是首个分配的 `RKG_ALLOC_PRIV2.Base.Flags`：内核建分配时按这份标志定 `CpuVisible`，运行时把它原样交给打开方。带 `F_SCANOUT`（别的进程建的全屏主表面）或 `F_NO_CPU_VISIBLE`（D3D10/11 前端的共享可显示表面带 `F_DISPLAYABLE | F_NO_CPU_VISIBLE`）时映射不了，拷贝、读回、`Lock` 与上传与自建的主表面一样经 GPU `blit`。没有本驱动的分配级私有数据、分配不止一个时依据定不下，按映射不了处理，按依据写一次原因 `OpenResource cpu_invisible=1 basis=<依据> …`。规则的出处与依据名见 [design.md](design.md) 的"CPU 映射的判定"。
- `OpenResource exit` 行写出判定与依据：`cpu_invisible=<0|1> cpu_basis=<依据> alloc_priv_flags=0x<标志>`。开发板实测：`d3d9probe -share` 子进程打开 D3D9Ex 自建的 64×64 共享纹理时，打开行是 `allocations=1 hAllocation0=0x40000800 private=56 bytes magic=0x544b4752`，出口行是 `format=21 pool=2 flags=0x00008801 … pipe_format=105 pipe_bind=0x8a`；创建方给这类纹理写的分配级私有标志是 0，应判映射得了。
- 其余打开（D3D9Ex 的 NT 句柄共享、别的组件建的分配）按内核资源句柄经 `WINSYS_HANDLE_TYPE_WIN32_HANDLE` 导入；格式映射不出或缓冲资源返回 `E_NOTIMPL`。D3D9Ex 共享资源的完整支持见[共享资源与显存让出](../shared-offer/README.md)。

## 销毁与分配收回

销毁入口是 `D3D9DestroyResource`：自建分配的资源先 `pipe->flush` 交掉批次，再按 `D3D9Lock.h` 的 `FrontendDealloc` 判定发不发 `pfnDeallocateCb`（归属表见[Lock 与上传](../lock/README.md)的"销毁时的分配收回"）。运行时资源句柄在 `DestroyResource` 返回后失效，先 flush 保证 BO 最后一次释放发生在句柄有效期间。

建资源中途失败的清理按同一规则：自建分配导入失败按运行时资源句柄收回（`D3D9CreateOwnAllocResource` 的失败清理）。创建成功后，颜色目标在设备未绑定渲染目标时充当默认 0 号渲染目标，深度资源同样充当默认深度模板。

## 测试

判定进 PC 单测 `D3D9Alloc_test.cpp`（注册在 mesa `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）：

- D3DDDIFORMAT 0～130 全值过 DXGI 映射，正反双向各构成一次往返；SDK 头在映射外的值（含 `D3DDDIFMT_UNKNOWN` 与段间空隙）返回 0。
- 资源类型矩阵过自建分配判定：交换链表面与可呈现的普通渲染目标放行，渲染目标纹理、立方体渲染目标、多面、mip 链、autogen、MSAA、体纹理、顶点/索引缓冲、走不了自建分配的格式各有一条原因。
- 两级私有数据的字段构建：256 B 行距取整与溢出、`RKG_SURF_PRIV` 的布局字段与绑定标志、`RKG_ALLOC_PRIV2` 的 `F_SCANOUT` 与请求尺寸。
- 打开方的不可信输入校验：坏魔数、坏版本、破布局、越界几何、尺寸不足各一组。
- 开发板实测的取值：格式 `0x16`、256×256、采样数 1 的后备缓冲判为自建分配，pipe 格式 282 与 bind `0x100082` 对上 mesa 的格式枚举与绑定位；`-tex` 的渲染目标纹理（pipe 格式 105、bind `0x10000a`）判为 `sampled-render-target`。
- 打开的分配能不能 CPU 映射（第 10 组）：`d3d9probe -share` 子进程打开的共享纹理按开发板实测的打开行与出口行输入，分配级私有数据按创建方的同一份代码生成，判映射得了；`-fsblack` 的全屏共享主表面（`0x00018881`）的分配级私有数据带 `F_SCANOUT`，判映射不了，与建资源一侧的结论相同；没有分配级私有数据、不足 48 字节、魔数或版本不对、分配数不是 1 时判映射不了并核依据名；16 位私有标志全值对照参考式。

用户内存资源的形态判定与子资源布局另有单测 `D3D9UserMem_test.cpp`（同一处注册），用例见[共享资源与显存让出](../shared-offer/README.md#CreateResource2)。

视频格式资源的纯逻辑单测是 `D3D9VideoState_test.cpp`（meson test 名 `d3d10umd_d3d9_video_state`）：

- 四种格式 × 三种用途 × 七种尺寸（64×64、66×66、176×144、320×240、1920×1080、4096×2304 与超上限一档）：布局的每一字段与 D3D11 一侧同一个函数的出参逐值相同，平面尺寸与 `vfmtPlaneExtent` 相同。
- 开发板实测的 320×240 设有解码位的 NV12：行距 512、色度偏移 131,072、分配 196,608；同尺寸的离屏表面 184,320。P010 解码目标的紧凑区三点、YUY2 与 AYUV 的行距也写死。
- 子资源 1、2、17：层距等于层大小，总大小等于层距乘层数，每层的映射起点与色度偏移。
- 共享两侧同布局；创建方行距不同时色度偏移随行距走。
- 不受理的组合与原因名、子资源集合的核对、格式双向互换与共享私有数据的坏值。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp` | 建毁与打开的 DDI、格式与绑定映射、自建分配调用、形态日志，视频格式资源的三处分流调用 |
| `src/gallium/frontends/d3d10umd/video/D3D9VideoResource.cpp` | 视频格式资源的建、开、放（一次分配、平面别名、共享私有数据） |
| `src/gallium/frontends/d3d10umd/video/D3D9VideoState.h`、`D3D9VideoState_test.cpp` | 视频格式资源的纯逻辑（用途、形态与子资源集合的核对、布局与平面换算、共享私有数据的核对）及其单测 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h` | 自建分配判定、格式到 DXGI 的双向映射、两级私有数据字段构建与打开校验、建资源与打开共用的 CPU 映射判定（纯逻辑） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc_test.cpp` | 上述判定的单测 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9UserMem.h`、`D3D9UserMem_test.cpp` | 用户内存资源的形态判定、子资源布局与地址换算（纯逻辑）及其单测 |
| `driver/rk3588gpu_wddm.h` | `RKG_SURF_PRIV`、`RKG_ALLOC_PRIV2` 契约（本模块只按它读写） |
| `src/panfrost/lib/kmod/meson.build` | 单测注册（x64 主机档） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）
被依赖：[呈现与全屏](../../present/README.md)（`D9-PRES`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：两条建资源路径的原因、两级私有数据的字段与校验口径、设计选择。
- [testing.md](testing.md)：单测、开发板的切片（打开的出口与 CPU 映射的依据）与没补的项。

## 术语

| 术语 | 定义 |
|---|---|
| 自建分配 | 前端自己调 `pfnAllocateCb` 建的内核分配，挂运行时资源句柄 |
| 屏建资源 | 经 gallium `resource_create` 由 panfrost 建的资源与分配 |
| 可呈现的普通渲染目标 | 不携带采样用途的 2D 渲染目标；窗口交换链的后备缓冲属于这一类 |
| 资源级私有数据 | `RKG_SURF_PRIV`，随 `D3DDDICB_ALLOCATE.hResource` 交的表面描述 |
| 分配级私有数据 | `RKG_ALLOC_PRIV2`，每个分配一份，携带请求尺寸 |
| 形态表 | 建资源形态的限频日志表：同一形态只记一行，之后计数 |
