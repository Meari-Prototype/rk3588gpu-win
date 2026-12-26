# 资源与上传的设计

本文件写资源创建、映射、上传、拷贝与解析的工作原理、数据归属与设计选择。职责、组成与代码位置见 [README.md](README.md)，入口与日志见 [reference.md](reference.md)。

## 概述

一个资源对象（`State.h` 的 `Resource`）存格式、mip 数、子资源数、`pipe_resource`、每子资源一个 `pipe_transfer *` 槽、共享标记与 KMT 分配句柄。七个微模块按调用顺序分工：

| 微模块 | 输入 | 产出 |
|---|---|---|
| 建资源（`D3D-RES-UPLD-CREAT`） | DDI 的建资源参数 | 一个 `pipe_resource`，可选的 KMT 分配句柄 |
| 映射与去映射（`D3D-RES-UPLD-MAP`） | `DDIMap`、`Flags`、子资源号 | CPU 指针、行距与一个 `pipe_transfer` 槽 |
| 拷贝与解析入口（`D3D-RES-UPLD-COPY`） | 源与目标资源、区域 | 一次 GPU blit 或一次 CPU 拷贝 |
| 上传与销毁（`D3D-RES-UPLD-UPTD`） | 系统内存的图案、待销毁的资源 | 子资源内容；按顺序拆掉的资源 |
| panfrost 的布局选择（`D3D-RES-UPLD-TILE`） | 格式、绑定、尺寸 | 线性、AFBC 或 16x16 平铺的 modifier |
| panfrost 的映射与同步（`D3D-RES-UPLD-PMAP`） | 映射方向与同步位 | 指向可读写的 CPU 指针 |

## D3D-RES-UPLD-CREAT 建资源

### 流程

1. `CalcPrivateResourceSize` 恒返回 `sizeof(Resource)`，运行时按它分配私有数据。
2. `CreateResource` 把参数逐项翻成 `pipe_resource` 模板，翻译函数是 `translate_resource_usage`、`translate_resource_flags` 与 `translate_texture_target`。
3. 纹理在建之前向屏查询 `is_format_supported`，按格式、目标、采样数与 bind 查询。缓冲不查询。
4. 按条件选分配路线，见下面的"两条分配路线"。
5. 建好后设分配属主（`SetAllocationOwner`），供 D3D 运行时的分配日志把资源对到分配，事件的格式见 [D3D 运行时 › 用户态驱动的分配日志](../../../external/d3d-runtime/README.md#用户态驱动的分配日志)。
6. `pInitialDataUP` 非空时写入初始数据。

### 参数翻译

| DDI 字段 | 模板字段 | 规则 |
|---|---|---|
| `ResourceDimension`、`ArraySize` | `target` | 缓冲、1D、2D、3D、立方体；`ArraySize > 1` 时选数组型；立方体要求 `ArraySize % 6 == 0` |
| `Usage` | `usage` | `DEFAULT`、`IMMUTABLE`、`DYNAMIC`、`STAGING` 一一对应 |
| `BindFlags` | `bind` | 顶点、索引、常量缓冲、采样视图、渲染目标、深度模板、流输出；`BIND_PRESENT` 映成 `PIPE_BIND_DISPLAY_TARGET` |
| `pMipInfoList[0]` | `width0`、`height0`、`depth0` | 只取第 0 级 |
| `MipLevels`、`ArraySize` | `last_level`、`array_size` | `last_level = MipLevels - 1` |
| `SampleDesc.Count` | `nr_samples`、`nr_storage_samples` | 两者同值 |
| `Format` | `format` | 缓冲且格式为 `UNKNOWN` 时用 `PIPE_FORMAT_R8_UINT`，其余经 `FormatTranslate` |
| `TextureLayout`（仅接口不低于 2.0） | 布局路线 | `ROW_MAJOR` 建线性布局；`UNDEFINED` 照原路径；标准交错与设备相关布局拒绝。判定见 `UmdPolicy.h` 的 `TextureLayoutVerdictFor` |

- D3D 的缓冲不带格式，因此 `DXGI_FORMAT_UNKNOWN` 只在缓冲上合法。
- `MapFlags`（D3D 的 CPU 访问许可）不进模板，只在详细日志里写一行。映射的合法性由运行时把关，驱动不看这个字段。
- 当格式翻成 `PIPE_FORMAT_NONE` 时直接拒，返回 `E_OUTOFMEMORY`。`is_format_supported` 拦不住 `NONE`：panfrost 把它映成 `Constant`，softpipe 对它答支持。
- 当 `is_format_supported` 答不支持、`resource_create` 返回 NULL 或映射记录分配失败时也返回 `E_OUTOFMEMORY`，不带着空指针继续。
- 每种拒绝写一行 `CreateResource #n: …`，带 `hResource`、目标、格式、采样数、绑定与用途，同一原因前 8 次全写、之后每 256 次写一次（`SharedLogSlot`）。

多重采样资源的 `SampleDesc.Quality` 不进模板。`0` 与 `D3D10_1_DDIARG_STANDARD_MULTISAMPLE_PATTERN` 都是 D3D 标准样式，等于 Mali 的样式。`D3D10_1_DDIARG_CENTER_MULTISAMPLE_PATTERN` 要求所有采样落在像素中心，Mali 的光栅化做不到，驱动照标准样式建资源并记一行日志 `[SDK: um/d3d10umddi.h:1782-1790]`。采样数的支持范围见[多重采样](../../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`）。

### 两条分配路线

| 条件 | 路线 |
|---|---|
| `MiscFlags` 带 `SHARED`，或 `BindFlags` 带 `BIND_PRESENT`，或带 `pPrimaryDesc`；且形状过得了 `SharedAllocShapeOk`（二维、单采样、mip 1..15、层 1..2048）；且是硬件档、分配与释放回调齐全 | 前端自己 `pfnAllocateCb` 建分配，再经 `resource_from_handle` 导入 |
| 默认纹理的 `TextureLayout` 是 `ROW_MAJOR`（接口不低于 2.0 才有这个字段） | `screen->resource_create_with_modifiers` 只请求 `DRM_FORMAT_MOD_LINEAR` |
| 其余 | `screen->resource_create`，由 panfrost 建 BO |

- 采用共享路线的原因：窗口应用的交换链后备缓冲与 dwm 的共享面要取得 KMT 分配句柄，呈现时经 `pfnPresentCb` 交给内核。设备分配的资源没有句柄。
- 不满足条件时退回设备分配，资源仍然可用，只是无法获得共享句柄。退回时记一行日志。
- 走不走共享路线（`shared_path`）在 `CreateResourceWithLayout` 里只求一次，AFBC 主表面的计划与建分配共用这一个结论；共享与主表面分配的分类见[跨进程共享资源 › 可显示分配的格式分类与主表面的 NO_SCANOUT](../shared-resources/design.md#可显示分配的格式分类与主表面的%20NO_SCANOUT)。
- `ROW_MAJOR` 的线性布局：panfrost 的 `resource_create_with_modifiers` 按请求的修饰符列表挑，列表里只有 `DRM_FORMAT_MOD_LINEAR` 时就一定建线性布局，行距与层步长由 `pan_layout.c` 算。软件屏没有这个入口，退回 `resource_create`（它本来就建线性布局）。布局的判定与 `pfnGetResourceLayout` 见[统一内存与默认资源映射](../../../d3d11/optional/uma-map-default/README.md)（`D11-OPT-UMA`）。
- 共享路线的私有数据、句柄与打开侧校验见[跨进程共享资源](../shared-resources/README.md)（`D3D-RES-SHR`）。
- 四种视频格式（NV12、P010、YUY2、AYUV）与带 `BIND_DECODER` 的解码缓冲不进上面两条通用路线：建资源的公共实现 `CreateResourceWithLayout` 开头就把它们交给 `VideoResource.cpp`（10.x 与 11.x 入口共用这一处；10.x 入口按同名字段转一份 11.x 结构，10.x 没有的字段为 0）。`FormatTranslate` 对这四种格式回 `PIPE_FORMAT_NONE`，不经视频分流就按未映射格式拒。一次分配、平面别名导入与销毁的单次释放口径见[视频格式 › 设计](../../../video/d3d11-video/formats/design.md)。

### 初始数据

`pInitialDataUP` 非空时在 `CreateResource` 里逐子资源写入：缓冲 `buffer_map`、纹理 `texture_map`，都带 `PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED`；缓冲 `memcpy` 整块，纹理按 `SysMemPitch` 与 `SysMemSlicePitch` 逐 z 片 `util_copy_rect`。

- 映射用 `UNSYNCHRONIZED`：资源刚建好，GPU 不可能在用它。
- 初始数据是建资源语义的一部分：任一子资源映射失败时建资源失败，报码按 `MapFailed`（设备没丢 `E_OUTOFMEMORY`，此前已丢 `D3DDDIERR_DEVICEREMOVED`，本次刚判出丢失时设备丢失检查已报过、不再报），并写一行带 `hResource`、子资源号、格式、目标与是否共享的原因。
- 回滚（`CreateResourceRollback`）按 `DestroyResource` 的次序放掉映射记录与 pipe 资源：运行时在建资源失败后不调 `DestroyResource`。共享路线的资源先 `flush`，自有 BO 的最后一次放按 `hRTResource` 发 `Deallocate2`。
- CPU 映射不了的共享分配（私有标志带 `F_NO_CPU_VISIBLE` 或 `F_SCANOUT`）在导入模板上带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，由驱动经暂存资源映射，初始数据不在前端另走暂存。

## D3D-RES-UPLD-MAP 映射与去映射

### 流程

1. `ResourceMap` 按 `DDIMap` 定 `PIPE_MAP_*`，见下表。
2. `Flags` 带 `D3D10_DDI_MAP_FLAG_DONOTWAIT` 时加 `PIPE_MAP_DONTBLOCK` `[SDK: um/d3d10umddi.h:418-421]`。
3. 涉及的资源是共享资源时先做上下文时间线屏障，见[跨进程共享资源 › 跨进程同步](../shared-resources/design.md#D3D-RES-SHR-SYNC%20跨进程同步)。
4. 经 `texture_map` 或 `buffer_map` 取指针，填入这个子资源的 `transfers[]` 槽。
5. 行距与层距取自 `pipe_transfer` 的 `stride` 与 `layer_stride`。
6. `ResourceUnmap` 按资源是缓冲还是纹理分别调 `buffer_unmap` 或 `texture_unmap`，然后清槽。

| `DDIMap` | 加的位 |
|---|---|
| `D3D10_DDI_MAP_READ` | `PIPE_MAP_READ` |
| `D3D10_DDI_MAP_READWRITE` | `PIPE_MAP_READ \| PIPE_MAP_WRITE` |
| `D3D10_DDI_MAP_WRITE` | `PIPE_MAP_WRITE` |
| `D3D10_DDI_MAP_WRITE_DISCARD` | `PIPE_MAP_WRITE` 加 `DISCARD_WHOLE_RESOURCE`（单 mip 单 array）或 `DISCARD_RANGE` |
| `D3D10_DDI_MAP_WRITE_NOOVERWRITE` | `PIPE_MAP_WRITE \| PIPE_MAP_UNSYNCHRONIZED` |

一个子资源同时只能有一次映射。第二次进入时触发 `assert(!transfers[SubResource])`。

### 判忙分两层

| 层 | 条件 | 结果 |
|---|---|---|
| 跨进程共享资源的上下文屏障（本进程自建、不带共享与呈现位的资源不做，判据见[共享资源 › 跨进程同步](../shared-resources/design.md#d3d-res-shr-sync-跨进程同步)） | 屏障没立即满足 | 报告"还在画" |
| panfrost 的映射 | 要等 GPU 完成访问 | 返回 NULL，前端报告"还在画" |

判忙放在 panfrost，因为"这个资源还在被 GPU 用"的信息都在那里：待提交的批、已提交未完成的访问。只看上下文级栅栏会把无关的 GPU 工作也视为忙，轮询方一直等不到解除忙。

报"还在画"用 `DXGI_DDI_ERR_WASSTILLDRAWING`，不建 transfer，运行时不会再来 `Unmap`。

板上留证时的拷贝是 CPU 拷贝，拷贝内部就把 GPU 等完了。因此，应用随后 `Map` 时通常已经不忙，Mali 上很少看到"还在画"（开发板实测）。2D 同格式拷贝改经 GPU 后，拷贝不再占调用线程，`DONOTWAIT` 映射能看到"还在画"；同步映射按 BO 写者等 blit 写完 `[推断]`。

### 映射失败

映射返回 NULL 时先进 `MapFailed`：先按设备丢失口径查一次，再按调用方与是否 `DONOTWAIT` 决定报什么（判定是 `UmdPolicy.h` 的纯函数）。

| 调用方 | 设备状态 | 报什么 |
|---|---|---|
| 任何 | 本次刚判出丢失 | 不再报，设备丢失检查已报 `D3DDDIERR_DEVICEREMOVED` |
| `ResourceMap` | 此前已丢失 | `D3DDDIERR_DEVICEREMOVED` |
| `ResourceMap` | 没丢，带 `DONOTWAIT` | `DXGI_DDI_ERR_WASSTILLDRAWING` |
| `ResourceMap` | 没丢，不带 `DONOTWAIT` | `E_FAIL` |
| `UpdateSubresource` | 任何 | 不再报，只记日志，内容不更新 |
| 初始数据 | 此前已丢失 | `D3DDDIERR_DEVICEREMOVED`，建资源失败 |
| 初始数据 | 没丢 | `E_OUTOFMEMORY`，建资源失败 |

`ResourceMap` 返回 `E_FAIL` 时没有取得指针，调用方无法写入，资源内容不更新。

### staging 是否忙

`ResourceIsStagingBusy` 查询一次不阻塞的读映射：映不出来就是忙，映得出来立刻放掉。软件档、设备已丢失、资源还没有对象、第 0 子资源正在映射时恒返回"不忙"。

## D3D-RES-UPLD-COPY 拷贝与解析入口

### 流程

| 入口 | 路线 |
|---|---|
| `ResourceCopy` | 逐层逐级 `pipe->resource_copy_region`；两边都是视频格式纹理时按平面拆开走 `VideoResource.cpp` |
| `ResourceCopyRegion` | 同上，一次 `resource_copy_region`；源矩形由 `pSrcBox` 给，不给就是整级 |
| `ResourceResolveSubResource` | `pipe->blit`：源多采样、目标单采样即解析；资源没有 pipe 资源或格式翻不出时跳过并写一行 |
| `ResourceReadAfterWriteHazard` | 空函数，panfrost 自己管资源冲突 |

- 前端不选路：CopyResource 与 CopySubresourceRegion 按功能规范 5.6.2 原样拷贝、不做格式转换，同一 TYPELESS 族内的格式互拷由驱动处理。GPU 还是 CPU、AFBC、CPU 映射不了的资源与平铺资源都由驱动的 `resource_copy_region` 处理（驱动先走 GPU 拷贝：缓冲用 GPU 缓冲拷贝，纹理把两边视图换成同字节数的 UINT 格式再 blit，不能 blit 的才回 CPU 拷贝）。
- 拷贝排在上下文时间线上，天然在运行时插的 GPU 等待之后，不做共享资源的 CPU 屏障，与解析同做法。
- 视频格式纹理之间的拷贝在 CPU 映射后进行，源与目标各自最后一次写它们的视频作业都要先等完。
- 每进程前 8 次（之后每 256 次）写一行 `CopyEntry`，带两边的句柄、分配、子资源与区域。

## D3D-RES-UPLD-UPTD 上传与销毁

### 上传

`ResourceUpdateSubResourceUP` 经 `texture_map` 或 `buffer_map` 带 `WRITE \| DISCARD_RANGE`，逐 z 片 `util_copy_rect`。行距与层距由调用方给。写共享资源之前先做上下文时间线屏障（等到点或设备移除，设备移除时不写）；CPU 映射不了的分配由驱动经暂存资源写（`PIPE_RESOURCE_FLAG_UNMAPPABLE`）。

### 销毁

`DestroyResource` 依次：放流输出目标、去映射所有还挂着的子资源、摘掉引用本资源的视图、共享资源先 `flush`、清分配属主、放 `pipe_resource`。

- 放掉的是本槽当前持有的身份。交换链缓冲轮换过时，轮换已把 BO 的销毁句柄随运行时的前移改写，运行时按它销毁的正是这块分配；不换回轮换前的身份，理由见 [flip 与合成交换链的设计](../../present/flip-swapchain/design.md)的"销毁句柄跟着运行时的轮换走"。
- 共享资源 `flush` 之后本槽仍不是 `pipe_resource` 的最后一个持有者时写一行 `DestroyResource #n: shared resource … still has <n> reference(s) after the flush`（对象、`hAllocation`、`hRTResource`、引用数）：分配的最后一次放晚于本入口返回。
- 共享资源必须在这里 `flush`：导入 BO 的最后一次放要在本入口返回前发生，否则 `Deallocate2` 或 `Unlock2` 会打在运行时已回收的句柄上；引用本资源的作业也由此排在 `Deallocate2` 之前，显存管理器只推迟销毁请求之前已排队的作业所用的分配 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/allocation-usage-tracking.md:12]`。
- 分配属主在建、开、毁资源时设，供分配日志用。销毁前先清 0，否则解除映射那一条会报已销毁的句柄。

## D3D-RES-UPLD-TILE panfrost 的布局选择

panfrost 建资源时按格式与绑定选 modifier，入口是 `panfrost_best_modifier`，判定按 `panfrost_is_2d`、`panfrost_should_afbc`、`panfrost_should_tile_afbc`、`panfrost_should_pack_afbc`、`panfrost_should_tile`、`panfrost_should_afrc` 逐条判定。

| 资源 | 布局 | 映射路线 |
|---|---|---|
| 缓冲（顶点、索引、常量、流输出） | 线性 | 直接映射 BO 的 CPU 指针 |
| 格式可 AFBC、两个边长都大于 16、只带渲染目标与采样视图一类绑定的 2D 纹理 | AFBC | 经暂存纹理与 blit，CPU 看不到压缩数据 |
| 其余可平铺的纹理 | 16x16 平铺 | 经暂存副本，软件平铺与反平铺 |
| 共享与主表面资源 | 显式线性 | 直接映射 |

- 带顶点、索引、常量缓冲、流输出这类绑定的资源不在可平铺名单里，因此一律线性。
- 当 D3D 的 staging 资源不带绑定、格式可 AFBC 且两个边长都大于 16 时，这类资源也经 AFBC。因此，读回要经暂存 blit。

## D3D-RES-UPLD-PMAP panfrost 的映射与同步

### 流程

1. `panfrost_ptr_map` 先判这个资源是否还在被 GPU 用，带 `PIPE_MAP_DONTBLOCK` 时要等就返回 NULL。
2. `PIPE_MAP_DISCARD_WHOLE_RESOURCE` 时换一块 BO，不等内容：旧 BO 还有人在用时直接新建一块，新 BO 的属主从旧 BO 继承。
3. 其余同步映射按方向等：写映射等所有访问该资源的批，读映射只等写它的批，未同步映射不等。
4. AFBC 与平铺资源经暂存纹理与 blit 复制，去映射时 `panfrost_ptr_unmap` 把内容复制回原布局。
5. BO 建好时不建常驻 CPU 映射，第一次映射才建（`panfrost_resource_create`）。

### 并发与加锁

- 映射与去映射在调用线程上执行，等待用 BO 的栅栏，不持 panfrost 的锁跨等待。
- 判忙条件与同步分支逐条对齐：两个分支对同一个资源要给出同一个答案，否则非阻塞映射会绕开同步分支该等的批。

## 数据归属

| 数据 | 归属 | 生命周期 |
|---|---|---|
| `pipe_resource` | 资源对象 | `CreateResource` 建，`DestroyResource` 放 |
| `transfers[]` 槽 | 资源对象，每子资源一个 | `ResourceMap` 填，`ResourceUnmap` 或销毁时清 |
| 分配属主 | kmod 的 BO 登记记录 | 建、开资源时设，销毁前清 0 |
| BO | panfrost 资源 | 建资源时建，换 BO 时旧 BO 进缓存 |

- 属主记在 BO 上而不是资源上：资源换 BO 时属主要跟着移动，而资源可能在轮换身份后指向别的槽的 BO。

## 边界情况

| 情况 | 行为 |
|---|---|
| 同一个子资源重复映射 | 断言失败。运行时保证不这样调 |
| 映射进行中销毁资源 | 逐个去映射后再放 `pipe_resource` |
| 拷贝的源与目标尺寸不同 | 断言失败。运行时保证一致 |
| 解析的格式是整数格式 | 跳过并记一行。D3D 不许解析整数格式 |
| 多重采样的 `Quality` 要中心样式 | 照标准样式建资源，日志注明 |

## 依赖的原因

- 七个微模块共用一个资源对象与同一个屏，按调用顺序分工，彼此之间不算依赖。
- 建资源先经 `FormatTranslate` 把 DXGI 格式翻成 pipe 格式，翻不出时 `CreateResource` 直接返回 `E_OUTOFMEMORY`；拷贝路线里"格式能作渲染目标与采样视图"一条也取自同一次问答。当翻译与问答还没有实现时，资源建不出来，拷贝路线也判不出。因此本模块依赖[格式能力](../formats/README.md)（`D3D-RES-FMT`）；缺了它，本模块无从实现，也无法在开发板上验证。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| CopyResource 与 CopySubresourceRegion 只调驱动的 `resource_copy_region` | 按 gallium 的分工，选路属于驱动；前端曾经的三层选路（AFBC 强制 blit、GPU blit 条件、CPU 不可见中转）各自漏掉一部分情形，AFBC 强制 blit 在 UNORM 与 SRGB 之间做了格式转换，违反功能规范 5.6.2 | 前端继续按条件选 `pipe->blit` 或 CPU | `Resource.cpp` 的 `ResourceCopy`、`ResourceCopyRegion`；参考 freedreno 的 `fd_resource_copy_region`、radeonsi 的 `si_resource_copy_region` |
| CPU 映射不了的分配交驱动经暂存映射（`PIPE_RESOURCE_FLAG_UNMAPPABLE`） | gallium 已有这个标志（"implies staging transfers"），驱动一侧能据此不直接映射 BO；映射、初始数据与上传都经它，前端不必另写暂存路径 | 前端在每个 CPU 访问入口各写一份暂存（拷贝、初始数据、上传各缺一块） | `Resource.cpp` 的 `CreateSharedResource`、`OpenResource`；`src/gallium/include/pipe/p_defines.h` |
| 初始数据写不进去时建资源失败 | 初始数据是建资源语义的一部分，`IMMUTABLE` 资源之后没有写入机会；建资源入口经 `pfnSetErrorCb` 报 `E_OUTOFMEMORY` 表示失败 | 记一行、资源照样交出去（内容未定义） | `Resource.cpp` 的 `CreateResourceWithLayout`、`CreateResourceRollback`；`UmdPolicy.h` 的 `DecideMapFailReport` |
| 全屏读回的判据用交换链后备缓冲到 `STAGING` 的拷贝 | 运行库在调驱动之前就拒绝前缓冲的读回，本板无法获得前缓冲；后备缓冲是 BitBlt 模型（`MiscFlags=0x8`），按普通共享建、CPU 可见，这次拷贝走 CPU 路，判据落在五点像素上；0x21 可显示缓冲与主表面的读回由驱动的暂存映射处理，由 dwm 读回覆盖 | 只记前缓冲读回的 `hr`、不判读回（读回路径就没有板上判据）；改用桌面复制的帧（帧由运行库建，分配标志不受本驱动控制，不能保证源映射不了） | `d3d11probe.c` 的 `fsfront_backbuffer_readback` |
| 不阻塞映射的判忙放在 panfrost | 待提交的批、已提交未完成的访问都在 panfrost 内部。前端只看上下文栅栏，会把无关的 GPU 工作视为忙 | 前端按上下文栅栏判忙 | `pan_resource.c` 的 `panfrost_ptr_map` |
| 判忙条件与同步分支逐条对齐 | 两个分支对同一个资源要给出同一个答案，否则非阻塞映射会绕开同步分支该等的批 | 另写一套更宽松的条件 | `pan_resource.c` 的 `panfrost_ptr_map` |
| 忙时返回 NULL 加 `DXGI_DDI_ERR_WASSTILLDRAWING` | 映射没成功就不能给出指针，否则应用会写到没准备好的内存 | 返回成功给一个旧指针 | `Resource.cpp` 的 `MapStillDrawing`；`[SDK: um/d3d10umddi.h:418-421]` |
| 映射失败统一进 `MapFailed`，去掉 `assert(map)` | 设备移除时映射会失败。原来三处 `assert(map)` 在 dwm 里 abort，桌面跟着退出 | 保留断言 | `Resource.cpp` 的 `MapFailed` |
| 失败报什么由 `UmdPolicy.h` 的纯函数定 | 能在电脑上单测全部组合，不用上板才发现报错码不对 | 写在调用点里 | `UmdPolicy.h` 与 `UmdPolicyPresent_test.cpp` 第 14 组 |
| `DISCARD` 映射换一块 BO，不等旧内容 | 旧 BO 还有人在用时，等它会把一帧拆成两段；丢弃语义允许不保留旧内容 | 一律等旧 BO 空出来 | `pan_resource.c` 的 `panfrost_ptr_map` |
| 换 BO 时把属主抄到新 BO | 分配日志里这是一次资源重命名：旧映射报解除、新映射报建立 | 新 BO 属主留 0 | `pan_resource.c` 的 `panfrost_ptr_map` |
| 建资源失败一律返回 `E_OUTOFMEMORY` | 与既有的两个失败分支同码，不新增码型。运行时只看 HRESULT 是否失败 | 按原因分别返回 `E_INVALIDARG` 等 | `Resource.cpp` 的 `CreateResource` |
| 共享、呈现与主表面资源由前端自己 `pfnAllocateCb` 建分配 | 运行时要在 `hRTResource` 上取得 KMT 分配句柄；设备分配的资源没有句柄，呈现交不出去 | 交给运行时按设备分配建 | `Resource.cpp` 的 `CreateSharedResource` |
| `PIPE_FORMAT_NONE` 在建资源前直接拒 | panfrost 把 `NONE` 映成 `Constant`，softpipe 对它答支持，`is_format_supported` 拦不住，资源建出来也是错的 | 只依赖屏的格式问答 | `Resource.cpp` 的 `CreateResource` |
