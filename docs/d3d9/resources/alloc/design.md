# 资源与分配的设计

本文件写资源建毁与分配的设计：两条建资源路径的原因、两级私有数据的字段与校验口径，以及各微模块的流程。

## 概述

`pfnCreateResource` 按固定的次序处理：先按运行时提供的面表建出子资源几何并安置初始数据；再判定形态——纯 CPU 资源只留 CPU 后备，其余按 `D3D9Alloc.h` 的 `own_path` 分流到自建分配或屏建资源；建出 gallium 资源后逐子资源上传初始数据，并把系统内存纹理与刚建的默认池纹理按 managed 上传链接。`pfnOpenResource` 对本驱动写的私有数据按同一套契约还原，对其他来源按内核资源句柄导入。四个微模块共用资源对象 `D3D9Resource`（`D3D9Private.h`）：`pipe_resource`、每面的分配句柄与 CPU 后备、自建分配标记。

依赖：[设备创建与函数表](../../device/create/README.md)（`D9-DEV-CREAT`）。资源入口是设备函数表的成员，设备对象、运行时回调与 gallium 上下文都由建设备建出；设备没有建出时本模块的入口不存在，也无法上板验证。

## D9-RES-ALLOC-ROUTE 路径分流与格式映射

### 触发条件

每次 `pfnCreateResource` 都先经过本微模块：格式映射决定资源能否建出，绑定与用途决定 panfrost 建出什么布局。

### 流程

1. `D3D9FormatToPipe` 把 D3DDDIFORMAT 映射为 `pipe_format`；映射不出的格式按形态 `unsupported-format` 记录后返回 `E_OUTOFMEMORY`。
2. `D3D9PipeTarget` 按标志推导管道目标：缓冲、立方体（6 面）、体纹理、数组（`SurfCount` 为 mip 数的整数倍时）或 2D。
3. `D3D9PipeBind` 按用途推导绑定位：顶点/索引缓冲、深度模板（恒含 `PIPE_BIND_SHARED`）、颜色目标（渲染目标 + 共享，可呈现的加显示目标）、采样用途加采样位；autogen mip 与需读回的池对可拷贝颜色格式补渲染目标位。
4. `D3D9PipeUsage` 按池推导用途：系统内存与 staging 池用 `PIPE_USAGE_STAGING`，其余用 `PIPE_USAGE_DEFAULT`。

### 形态日志

`D3D9ResourceLogShape` 按"Flags 原值、格式、池、面数、mip 数、多采样"六项做 key，每形态第一次写全、之后每 256 次一行。分流结论（`own-allocation` 或原因名）写在行尾，与判定微模块共用 `own_path` 的结果，两处日志不重复。

## D9-RES-ALLOC-OWN 自建分配与两级私有数据

### 触发条件

`own_path` 判定资源是可呈现表面（交换链表面，或不携带采样用途的 2D 渲染目标）、单面单 mip 无 MSAA 且格式有 DXGI 对应值时，前端自己建分配。

### 流程

1. `surf_priv_fill` 组装 `RKG_SURF_PRIV` 字段集（魔数 `TKGR`、版本 1、几何、DXGI 格式、绑定标志、恒线性）；`alloc_priv2_fill` 组装 `RKG_ALLOC_PRIV2`（魔数 `AKGR`、版本 2、请求尺寸，主表面加 `F_SCANOUT`）。行距由 `pitch_for` 按 256 B 取整，溢出 32 位时返回 0 并拒绝。
2. `D3D9CreateOwnAllocResource` 调 `pfnAllocateCb`：`D3DDDICB_ALLOCATE.hResource` 挂运行时资源，主表面多置 `D3DDDI_ALLOCATIONINFO2.Flags.Primary` 与 `VidPnSourceId`。
3. 取得分配句柄后按 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` 句柄调 `resource_from_handle` 自有导入（`wddm_owned=1`，携带 `hRTResource`），panfrost 据此在 BO 最后一次释放时按资源句柄发 `Deallocate2`。
4. 导入失败时按运行时资源句柄收回刚建的分配；`CreateResource` 失败后运行时不会调 `DestroyResource`，清理必须在这里完成。

### 运行时回调缺失

自建分配要运行时提供 `pfnAllocateCb`。运行时的回调表里该槽为空时资源落回屏建并记 `no-allocate-callback`：Present 取不到源分配句柄，但资源本身建得出来，比整条资源建不成好。共享资源也在内：没有分配句柄，共享句柄同样取不到（`D3D9Resource.cpp` 的 `D3D9CreateResource` 分流，`pfnAllocateCb` 为空时不走自建分配）。

## D9-RES-ALLOC-OPEN 打开资源

### 触发条件

运行时把别的进程或本驱动此前创建的资源交给 `pfnOpenResource`。

### 流程

1. 打开信息携带 `RKG_SURF_PRIV`（单分配、私有数据长度足够）时按还原路处理：`surf_priv_check` 核魔数、版本、单 mip 单 array 单采样与恒线性，再核宽高与行距上限；分配携带 `RKG_ALLOC_PRIV2` 时核"行距 × 高不超分配大小"。
2. 格式经 DXGI 到 D3D9 的反向映射解码，绑定标志逐位翻译回 pipe 绑定，几何从字段重建；分配按 `WINSYS_HANDLE_TYPE_WDDM_ALLOCATION` 导入，`wddm_owned=0`（借来，最后一次放只 `Unlock2`）。
3. 其余打开按 `hKMResource` 经 `WINSYS_HANDLE_TYPE_WIN32_HANDLE` 导入；panfrost 的 explicit 布局不识别这种句柄时按打开失败返回。
4. 两条路径导入成功后都按下一节判定分配能不能 CPU 映射，结论记进 `D3D9Resource::cpu_invisible`。之后的拷贝、读回、`Lock` 与上传按[位块传输与填充](../blt/README.md)的拷贝路由处理，与建资源一侧的主表面相同。

### CPU 映射的判定

判定是 `D3D9Alloc.h` 的 `open_cpu_invisible`。它与建资源一侧的 `alloc_cpu_invisible` 共用 `alloc_flags_cpu_invisible`，规则只有一份：分配级私有标志带 `F_SCANOUT` 或 `F_NO_CPU_VISIBLE` 时映射不了。

内核建分配时按分配级私有标志与段选择填 `FlagsWddm2.CpuVisible`（`driver/alloc.c` 的 `RkgDxgkCreateAllocation`）。`vop_mmu` 就绪后可上屏的分配都放光圈段 1、读/写集合 `0x1`，光圈段是系统内存、分配报 `CpuVisible = 1`；`F_NO_CPU_VISIBLE` 不再改变段与可见性：

| 分配级私有标志 | 段与 `CpuVisible` | 条件 | 出处 |
|---|---|---|---|
| `F_SCANOUT`（0x8，主表面） | 光圈段 1，`CpuVisible = 1`，`AccessedPhysically = 1` | 显示打开、`vop_mmu` 就绪 | `driver/dispout_calc.c` 的 `RkgDispCalcAllocSegPlan`；`driver/ddilevel.h` 的 `RkgDdiLevelAllocCpuVisible` |
| `F_DISPLAYABLE \| F_NO_CPU_VISIBLE`（0x21，D3D10/11 前端的共享可显示表面） | 光圈段 1，`CpuVisible = 1`；换算格式可扫描的 `AccessedPhysically = 1` | 显示打开、`vop_mmu` 就绪、换算格式是 `A8R8G8B8`、`X8R8G8B8` 或 `A8B8G8R8` | `driver/dispout_calc.c` 的 `RkgDispCalcAllocSegPlan` |
| 其余，含单带 `F_NO_CPU_VISIBLE`（0x1）、单带 `F_DISPLAYABLE`（0x20） | 段集合含光圈段（第 1 段），`CpuVisible = 1` | — | `driver/alloc.c` 的 `RkgDxgkCreateAllocation`：光圈段里的分配必须报 `CpuVisible` |

旧显示路径时的板上实测：全屏主表面的分配回 `0xC000000D`（dxgkrnl 拒绝对不报 `CpuVisible` 的分配做 `Lock2`）。

打开方能看到的数据：

| 数据 | 内容 | 能否作依据 |
|---|---|---|
| 分配级 `RKG_ALLOC_PRIV2`（`D3DDDI_OPENALLOCATIONINFO.pPrivateDriverData`） | 创建方交给 dxgkrnl 的那一份，运行时原样交给打开方；内核建分配时只读不写（`driver/alloc.c` 的 `RkgAllocParsePriv` 先拷贝再校验） | 能：`Base.Flags` 就是内核选段与定 `CpuVisible` 时读的值 |
| 资源级 `RKG_SURF_PRIV` | 几何、格式、绑定与 `MiscFlags`，没有放置信息 | 不能：`BIND_PRESENT` 也出现在共享的渲染目标纹理上，不表示主表面 |
| 显示开关、`vop_mmu` 就绪与否、内核编译档 | 内核的运行状态，不在任何私有数据里 | 不能：用户态查不到 |
| 打开信息里的 `hAllocation` | 只有句柄 | 不能 |

由此定出的规则：

- 恰好一个分配、首个分配的私有数据不少于 48 字节、魔数 `AKGR`、版本 2：按 `Base.Flags` 判。带 `F_SCANOUT` 或 `F_NO_CPU_VISIBLE` 判映射不了，其余判映射得了。
- 前端不区分"显示关闭时主表面落在 CPU 可见的第 1 段"一类情况，一律按私有标志判映射不了：内核运行状态在用户态查不到，而 GPU 路径对映射得了的分配同样正确，只多一次拷贝。
- 单带 `F_NO_CPU_VISIBLE` 时内核仍报 `CpuVisible`，但创建方声明不映射这块分配。D3D10/11 前端按同一位判 CPU 映射（`UmdPolicy.h` 的 `AllocPrivCpuInvisible`），两个前端对同一块共享分配的结论相同。
- 依据定不下时判映射不了，每种依据只记一次原因（`OpenResource cpu_invisible=1 basis=<依据> …`，带资源、内核资源句柄、分配数、分配句柄、私有数据长度、魔数与版本）：
  - `multi-allocation`：分配不止一个。本驱动的共享资源只有一个分配。
  - `no-alloc-priv`：首个分配没有私有数据，或不足 48 字节。
  - `foreign-alloc-priv`：魔数或版本不是本驱动的 `RKG_ALLOC_PRIV2`。别的驱动或组件建的分配落在这一类或上一类。
- 判映射不了的资源，`blit` 不支持的拷贝组合（非 2D、多重采样、深度模板、块压缩、格式不能采样或不能作渲染目标）按拷贝路由拒绝并写原因，不退回 CPU：CPU 拷贝对映射不了的分配必然失败，gallium 的拷贝接口不回错，目的面会保持原样。
- 分配级私有数据的布局不变：判定只读已有的 `Base.Flags`。

`OpenResource exit` 行写出判定与依据：`cpu_invisible=<0|1> cpu_basis=<依据> alloc_priv_flags=0x<标志>`；依据为 `alloc-priv-flags` 表示读到了本驱动的分配级私有数据，`alloc_priv_flags` 是判定用的值，其余依据时为 0。

### 不可信输入

私有数据是跨进程来的，校验与 D3D10/11 前端 `OpenResource` 同一套阈值（最大边长 16384、行距按 16 B/像素封顶）。分配尺寸核不过返回失败；取不到 `RKG_ALLOC_PRIV2` 时只记一行、不拒——回程行为未上板核过，拒了反而挡正常打开。

## D9-RES-ALLOC-LIFE 资源对象与建毁流程

### 创建流程

1. 按面表逐项计算行距、层距与尺寸（`D3D9ResourcePitch`、`D3D9ResourceSlicePitch`、`D3D9ResourceDimensionSize`），压缩格式按 4×4 块计。
2. `D3D9CopyInitialData` 安置初始数据：不需读回的池直接借用运行时的指针（不拥有、置脏标记）；需读回的池复制一份按行距重排的系统内存副本。
3. 分流建出 gallium 资源后逐子资源 `D3D9UploadSubResource` 上传；系统内存纹理与默认池纹理几何匹配时按 managed 上传链接（`D3D9UploadManagedTextureData`），后续系统内存侧的写经 `Unlock` 同步。
4. 颜色目标在设备未绑定渲染目标时充当默认 0 号渲染目标，深度资源充当默认深度模板；系统内存纹理与缓冲记录为最近一次的 managed 上传源。

### 销毁流程

1. 自建分配的资源先 `pipe->flush`：BO 最后一次释放会按运行时资源句柄发 `Deallocate2`，而句柄在 `DestroyResource` 返回后失效，必须把批次先交掉。
2. `D3D9DeallocateResource` 按 `D3D9Lock.h` 的 `FrontendDealloc` 判定发不发 `pfnDeallocateCb`（归属表见 [Lock 与上传](../lock/README.md)）。收回失败时日志写资源、句柄与返回码，资源保留不下发（`action=retain-resource`）。
3. 清设备上的悬挂引用：默认渲染目标、深度模板、managed 上传的源与目的、顶点缓冲工作上传缓冲，之后释放资源对象。

## 视频格式资源

### 为什么另起一条建法

NV12、P010、YUY2、AYUV 的平面在一个分配内按固定偏移排列：D3D9 运行时按 `SetDecodeRenderTarget` 交给驱动一张表面，程序与视频处理入口按子资源号引用层，`Lock` 只返回一个指针与一个行距。这与呈现用表面的"一张面一个资源"不同，也与屏建资源"panfrost 自己选布局"不同，因此由 `D3D9VideoResource.cpp` 单独建：一次 `pfnAllocateCb` 建整份分配，按 `VideoFormatLayout.h` 的布局把每个平面导入一个 pipe 资源。

### 布局只有一处

行距、对齐高度、平面偏移、层大小、层距与紧凑区全部经 `VideoFormatLayout.h` 的 `vfmtComputeLayout` 取，本模块不另算偏移；平面别名的尺寸经 `VideoFormat.h` 的 `vfmtPlaneExtent` 取，输入是资源的 `Height`（逻辑高度），不是对齐高度。这与 D3D11 一侧的视频格式资源同一个函数，两侧同尺寸资源的行距、色度偏移、层距与分配大小逐值相同。D3D9 侧的换算（格式值、`DecodeRenderTarget` 与 `VideoProcessRenderTarget` 两位、子资源数）在纯逻辑头 `D3D9VideoState.h`，单测 `D3D9VideoState_test.cpp` 按两侧逐值对照。

### 对齐高度的分界

| 用途 | 对齐高度 | 色度起点 |
|---|---|---|
| 设有 `DecodeRenderTarget` 位的 NV12、P010 | `align(Height, 64)` | `行距 × 对齐高度` |
| 离屏表面、设有 `VideoProcessRenderTarget` 位的表面、纹理 | `Height` | `行距 × Height` |

VDPU381 的色度起点按 64 行对齐，解码目标按这一支排；MF 与运行时解出的帧按 `行距 × Height` 读回，因此 `Lock` 要把解码目标经暂存复制一次（见 [Lock 与上传](../lock/README.md)）。P010 的解码目标另带一块紧凑区（解码单元写 RK 紧凑 10 位，3D 上下文转成 P010），紧凑区在同一份分配的每一层里，不建第二份分配。

### 子资源即层

解码目标的表面数组按层排列：子资源数即层数，子资源号即层号，层距等于层大小（单层写 0）。每层同宽高、单面，布局按第 0 层的几何算一次并用于所有层；尺寸不一致或某一层不是单面时按原因拒绝。

### 共享两侧同一布局

建方把宽、`Height`、行距、层数与绑定写进资源级 `RKG_SURF_PRIV`（`Format` 装视频格式的 DXGI 原值），打开方按同一模板重算布局，行距取创建方写的值（`vfmtLayoutWithPitch`），布局总大小不超过打开的分配大小。打开的视频格式表面按呈现用表面的校验核对魔数、版本、布局与几何上限，唯一放宽的是层数：`surf_priv_check` 按呈现用表面的单层写，视频格式资源的解码目标层数可大于 1。

### 拒绝

不是四种格式、带解码位的 YUY2 与 AYUV（VDPU381 只写得出 NV12 与 P010）、同时置解码位与视频处理渲染目标位、按子采样不合格的奇数宽高（与 D3D11 一侧建资源同一个 `VideoFormat.h` 的 `vfmtCheckSize`：4:2:0 的 NV12、P010 核宽与高，4:2:2 的 YUY2 只核宽，4:4:4 的 AYUV 不核，拒绝原因名 `odd-size`）、多 mip、多重采样、立方体与体纹理、层数为 0、用户内存资源，每处写对象、字段与取值并回 `E_INVALIDARG`。无法建成时（分配失败、平面别名导入失败）回 `E_OUTOFMEMORY` 并写原因；布局总大小超过 32 位回 `E_INVALIDARG`，同样写原因。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 呈现用表面由前端自建分配 | Present 的源要交 KMT 分配句柄；屏建资源没有句柄，交帧失败 | 全部资源经 panfrost 屏建 | 开发板实测：Present 取不到源分配句柄，交帧失败 |
| 可呈现的普通渲染目标也进自建分配 | 窗口交换链的 `D3DSWAPEFFECT_COPY` 后备缓冲没有交换链标志，只收交换链表面时它落到屏建、交不出去 | 只收 `Flags.Primary`/`DiscardRenderTarget` 的表面 | 开发板实测：`-clear` 的后备缓冲是普通渲染目标，落在屏建时 Present 交不出去 |
| 渲染目标纹理留在屏建 | 它要被采样；线性布局失去 OPTIMAL 平铺，绘制与读回的拷贝补偿不了采样的损失 | 与其他渲染目标一致采用自建分配 | 移植代码的设计（`D3D9Alloc.h` 的 `own_path`） |
| 自建分配恒线性、256 B 行距、单 mip 单面 | KMD 标准分配口径；线性布局让 CPU 读回与 GPU 拷贝都能直接按行距访问 | 按资源携带 OPTIMAL 平铺 | 共享契约头 `driver/rk3588gpu_wddm.h` 的布局约定 |
| 私有数据分两级 | 资源级由 dxgkrnl 透传、打开时原样还回，供打开方还原；分配级由 KMD 解码控制放置，KMD 只接受 Version 2 | 只挂一级私有数据 | `driver/rk3588gpu_wddm.h` 的结构与注释 |
| 打开方按不可信输入校验私有数据 | 私有数据跨进程而来，坏值会传进几何与行距计算 | 直接采用字段 | 与 D3D10/11 前端 `OpenResource` 同一套阈值 |
| 分配尺寸核不过才拒、取不到分配私有数据只记不拒 | 回程（打开）行为未上板核过；误拒会挡正常打开 | 缺私有数据即拒 | `D3D9Resource.cpp` 的 `D3D9OpenResource` 注释 |
| 打开的分配按分配级私有标志判 CPU 映射，与建资源一侧共用一条规则 | 分配级私有数据是内核定 `CpuVisible` 时读的输入，运行时原样交给打开方；资源级私有数据没有放置信息 | 按资源级 `BIND_PRESENT` 判；在私有数据里加字段 | `driver/alloc.c` 的 `RkgDxgkCreateAllocation`、`RkgAllocParsePriv` |
| 依据定不下的打开按 CPU 映射不了处理 | GPU `blit` 对映射得了的分配同样正确，只多一次拷贝；按映射得了处理时 CPU 拷贝静默失败，目的面全 0 | 按映射得了处理 | 开发板实测：全屏主表面按映射得了处理时读回全 0 |
| 格式映射写死在纯逻辑头并配 static_assert | `D3D9Alloc.h` 不引 WDK 头即可单测；契约头的值改动时 `D3D9Resource.cpp` 先编不过 | 运行时查表换算 | `D3D9Resource.cpp` 文件头的对齐断言 |
| 视频格式资源与 D3D11 一侧共用布局函数 | 两侧的共享表面要能互开、解码目标要与 D3D11 的同一尺寸资源逐值相同；偏移多算一份就会分叉 | D3D9 自写一套行距与色度偏移 | `VideoFormatLayout.h` 的 `vfmtComputeLayout`；`D3D9VideoState_test.cpp` 逐值对照 |
| 视频格式资源不进 `own_path`，在建资源入口早分流 | `own_path` 只认呈现用表面，视频格式的共享表面带 `SharedResource` 到达，晚分流会被共享拒绝判定挡掉 | 让 `own_path` 也认视频格式 | `D3D9Resource.cpp` 的 `D3D9CreateResourceImpl` 分流位置 |
| 打开的共享视频表面放宽层数校验 | 解码目标的表面数组层数大于 1，`surf_priv_check` 按单层写；其余阈值仍与呈现用表面同一套 | 共用 `surf_priv_check` | `D3D9VideoState.h` 的 `CheckSharedPriv` |
