# 视频格式资源布局的设计

上级：[视频格式资源](README.md)。

## 为什么一份分配

D3D11 运行时对视频纹理与共享资源的语义要求"一资源一分配"：`CreateResource` 经 `pfnAllocateCb` 交回一个分配句柄，`OpenSharedResource` 两侧按同一模板导入同一句柄。视频格式的多个平面（亮度、色度）或打包格式的单平面都在这一个分配内按固定偏移排列，层与层首尾相接。

来源：

- 前端建共享资源经 `pfnAllocateCb` 建分配，再经 `resource_from_handle`（`WINSYS_HANDLE_TYPE_WDDM_ALLOCATION`）导入；同一分配导入多次得到同一个 BO。层距由 `pan_layout.c` 按 64 B 取整得出，调用方不能指定——显式层距扩展解决这一限制。
- 功能规范 §5.3.11：视频资源是 Texture2D 或 Texture2DArray，平面通过视图格式选亮度或色度别名。一份分配里各平面有固定偏移，视图建在对应别名上。
- NV12 暂存资源映射的 `pData` 指层起点、UV 在 `RowPitch × Height`——运行时与 MF 都按此口径读回帧。一份分配使映射与拷贝的偏移计算统一。

## 每项约束的来源

### 行距 = align(平面宽 × bpp, 256)

256 字节对齐取前端共享资源单层的口径（`pan_resource.c` 的 `panfrost_wddm_shared_linear_layout` 注释里写的旧口径），满足 VDPU381 的行距须为 16 的倍数（256 = 16 × 16，自然覆盖）。

### 对齐高度

- 带 `BIND_DECODER` 且 CPU 映射不到（`DEFAULT` 用法、没有 CPU 访问位）：`align(Height, 64)`。VDPU381 的色度起点在 `行距 × 对齐高度`，硬件要求这一起点与输出表面按 64 行对齐；VP9 的输出表面同样取 64 行（[VP9 的接口](../../decode-regs/vp9/reference.md) 第 1.1 节）。纹理建出时还不知道给哪种格式用，H.264 的寄存器库只要求 16 的倍数，64 行对它同样成立，因此两种格式共用 64。
- 其余：`Height`。映射与初始数据的口径（见上文 NV12 暂存资源的映射）。
- 能被 CPU 映射的纹理（`DYNAMIC`、`STAGING` 用法，或带 CPU 访问位）即使带 `BIND_DECODER` 也取 `Height`，判定在 `VideoFormat.h` 的 `vfmtDecoderLayout`。原因：D3D11 的 `Map` 只交出 `pData` 与 `RowPitch`，不交平面偏移，应用按 `pData + RowPitch × Height` 写 NV12 的色度。色度若在 `行距 × align(Height, 64)`，写进的色度整体错开 `(align(Height, 64) − Height) / 2` 行，最后这些行的色度读到 0，转成 RGB 是绿色。浏览器把软件解码的帧写进 `DYNAMIC`、`BIND_DECODER` 的 NV12 再交给视频处理器，走的就是这条路：开发板实测 1280×720 视频的输出底部 13% 是整条绿色，画面颜色上下错位。电脑的 NVIDIA 显卡对同样的纹理 `Map` 回 `DepthPitch = RowPitch × Height × 1.5`，色度同样在 `RowPitch × Height`（[vdecprobe 的测试](../../testing/vdecprobe/testing.md) 的 `vp_nv12_map_dec_h720`）。
- 这种纹理不能作解码输出：解码单元要求色度起点按 64 行对齐。资源记的 `is_decoder` 为假，建解码输出视图时写原因拒绝。写进 `RKG_SURF_PRIV` 的 `BindFlags` 去掉 `BIND_DECODER` 位，内核与打开共享资源的一侧按这一位计算的色度偏移与建方相同；运行时与资源槽上的 `BindFlags` 保持应用给的原值。

开发板实测，VP9 三段向量每段第一帧在 16 行对齐的高度之上、64 行对齐的高度之下被解码单元写过的行数（探针 `-vp9` 的 `rows written below the 16-row aligned height` 一行，写法为"写过的行数/这一段的行数"）：

| 段 | 亮度 | 色度 |
|---|---|---|
| `vp9-conf-lf-deltas`（352×240） | 0/16 | 0/0 |
| `vp9-conf-size-66x66` | 0/48 | 0/16 |
| `vp9-conf-10bit-yuv420`（160×90） | 0/32 | 0/16 |

解码单元没有写这些行。设计选择：对齐高度仍取 64，原因是色度起点的位置由 `行距 × 对齐高度` 决定，VP9 的寄存器库按 64 行核对它；这组读数只说明对齐出来的行没有内容，读回与拷贝不需要处理它们。

### 逻辑高度与对齐高度

一块视频纹理有两个高度，用途不同：

| 高度 | 取值 | 谁用 |
|---|---|---|
| 逻辑高度 | 应用给的 `Height` | `D3D11_TEXTURE2D_DESC.Height`；平面别名（pipe 资源）的 `height0`，色度别名为 `Height / 2`；`Resource::video` 的 `height`；拷贝、清除、映射、视图与视频处理器的范围 |
| 对齐高度 | 带 `BIND_DECODER` 且 CPU 映射不到时 `align(Height, 64)`，其余等于 `Height` | 只用于布局：色度偏移、层大小、层距、分配大小；解码器交给寄存器库的输出表面高度 |

- 平面别名的尺寸只从 `VideoFormat.h` 的 `vfmtPlaneExtent` 取，输入是资源的宽与 `Height`；布局只从 `vfmtComputeLayout` 取。对齐高度经行距、平面偏移与层距交给导入方，不写进别名的 `height0`。
- 原因：整份拷贝（`CopyResource`）要求两边的 `height0` 相同，`Resource.cpp` 的 `ResourceCopy` 对此有断言。带 `BIND_DECODER` 的纹理与同尺寸的暂存纹理对齐高度不同（320×240 时是 256 与 240），别名取对齐高度时两边对不上，进程在断言处中止。
- 建方与打开方用同一组值：建方把宽、`Height`、层数与绑定写进资源级私有数据，打开方按它重算布局、按它的 `Height` 建别名。打开方不从分配大小反推高度。
- 整份拷贝按别名的尺寸逐平面拷，即逻辑高度的行；对齐出来的行不拷。两边的色度偏移可以不同，各自的别名已带偏移。

例：320×240 单层、带 `BIND_DECODER` 的 NV12，行距 512，对齐高度 256，色度偏移 131,072，分配大小 196,608；亮度别名 320×240，色度别名 160×120。同尺寸的暂存纹理分配大小 184,320，别名尺寸相同。

### 层大小向上取整 4096

一页大小。分配按页对齐，层与层首尾相接时每层起点也自然页对齐；同时满足 `pan_layout.c` 对层距的最低对齐要求。

### 平面偏移

亮度 0，色度在 `行距 × 对齐高度`。打包格式（YUY2、AYUV）只有一个平面，无第二个偏移。

### 层距

等于层大小；单层时写 0（panfrost 的 `array_stride = 0` 表示按自然计算，本布局只有一层时不依赖它）。

### 尺寸范围 64 ～ 65520

主线 VDPU381 的 H.264 帧尺寸下限 64、上限 65520（宽步进 64、高步进 16），来自 rkvdec 内核驱动。纹理上限 16384 与之取小者。前端资源校验在 `VideoCaps.h` 里执行。

### DECODER_OUTPUT：NV12、P010 与 YUY2

带 `BIND_DECODER` 的纹理收 NV12、P010 与 YUY2，其余格式写原因拒绝（判定在 `vfmtCheckDecoder`）。NV12 由解码单元直接写两个平面。P010 不同：VDPU381 的 10 位输出只有 RK 紧凑 10 位（每 4 个样本 5 字节、中间没有空隙），寄存器里没有输出格式的选择，写不出 P010 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:295-304]。P010 解码纹理因此每层在两个 P010 平面之后另留一块紧凑区：解码单元写紧凑区，每帧解完由设备的 3D 上下文把紧凑区转成 P010 写进两个平面（做法见 [10 位输出](../ten-bit/README.md)）。

YUY2 是 rkjpegd 的第二种解码输出（JPEG 的 422 两个 profile）：一个纹素是一对像素，解码单元直接写单平面，尺寸只要求宽为偶数（高度不约束，4:2:2 的色度在水平方向两像素共用）。它的 `DECODER_OUTPUT` 位在格式表里，本设备有收 YUY2 的解码 profile 报出时给出。

紧凑区放在同一份分配的每一层里，不另建分配：表面的 32 位映射、驻留与共享两侧的布局都按资源整份分配走，紧凑区随之就位，打开共享资源的一侧按同一模板计算同一布局。代价是显存：1920×1080 单层 6,266,880 字节变为 10,444,800 字节，多约 67%。紧凑行距取 256 的倍数，与 P010 平面的行距规则相同；它满足解码寄存器库对行距的两条要求（16 的倍数、不小于 `align(字节宽, 64)`）。对齐高度与 P010 相同（64 行），8 位码流按 NV12 写进紧凑区时一行只用宽个字节，不超过紧凑行距。

AV1 不用紧凑区：VDPU981 的后处理器能直接写 NV12 与 P010，8 位码流写 NV12 纹理、10 位码流写 P010 纹理的两个平面，P010 解码纹理里的紧凑区对 AV1 闲置，结束帧之后也不做转换。

YUY2 用于视频处理器输入与 JPEG 422 解码输出，并在 `VideoFormat.h` 的 `info_yuy2` 中按与 NV12 同一口径包含 `VID_FMT_SUPPORT_VP_OUTPUT`（`0x40`）；AYUV 仅用于视频处理器输入。当 `IDXGIFactoryMedia::CreateSwapChainForCompositionSurfaceHandle` 创建包含 `DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO` 与 `DXGI_USAGE_RENDER_TARGET_OUTPUT` 的 YUY2 合成交换链时 `[SDK: shared/dxgi1_3.h:1659-1669]`、`[SDK: shared/dxgi.h:169,287]`，后备缓冲包含 `D3D10_DDI_BIND_RENDER_TARGET` `[SDK: um/d3d10umddi.h:339]`；D3D11 运行时的格式要求表将 NV12 的 `VIDEO_PROCESSOR_OUTPUT` 定为必需位，将 YUY2 的 `VIDEO_PROCESSOR_OUTPUT` 定为可选位并读取 D3D 用户态驱动的 `CheckFormatSupport` 返回值 `[SDK: um/d3d10umddi.h:431-433]`、`[SDK: um/d3d11.h:6275-6277]`。当 YUY2 未报告 `0x40` 而仅返回 `0x80` 时，系统在创建交换链资源前返回 `E_INVALIDARG`（`0x80070057`，开发板实测）。因此，YUY2 在未报告接受 YUY2 的解码 profile 时返回 `0xC0`，报告时返回 `0xE0`。限制：视频处理器枚举与输出视图校验独立读取 `VideoProcessorState.h` 的 `FormatSupportBits`，D3D12 视频格式支持读取 `vfmtIsDecoderOutputForDevice` 与 `vcore_c_vp_format_support_bits`，两者均不将 YUY2 作为视频处理器输出。当本设备未报告任何解码 profile（内核未开启视频单元）时，D3D 用户态驱动对 NV12、P010 与 YUY2 的返回结果均不包含 `DECODER_OUTPUT` 位；应用读取的 NV12 仍包含该位（D3D11 运行时按必需位置位），P010 与 YUY2 不包含，详见 [D3D11 视频能力](../caps/reference.md) 第 1 节的"CheckFormatSupport 的视频位"。`UmdPolicy.h` 的 `DxgiFormatName`（供 `Format.cpp` 的 `FormatToName` 共用）包含 `DXGI_FORMAT` 视频格式枚举名称（100～114 与 130～132，含 AYUV、NV12、P010、YUY2）`[SDK: shared/dxgiformat.h:113-132]`，使 `CheckFormatSupport` 与 `CreateResource` 日志输出枚举名称而非 `???`。

- 限制（结论：保留这一位，写进限制）：`CheckFormatSupport` 是静态入口，拿不到"这次是不是在给 YUY2 合成交换链建资源"这个上下文，所以"只在合成交换链路径报 `VIDEO_PROCESSOR_OUTPUT`"在这一层表达不出来；撤掉这一位又会让 YUY2 合成交换链在创建资源前回 `E_INVALIDARG`（`0x80070057`，板上 A/B 实测），所以这一位对所有调用都报。这一位按"合成交换链要它"读，不按"视频处理器输出能力"读：视频处理器输出枚举、输出视图校验与 D3D12 视频格式支持都不收 YUY2 作输出，与这一位不一致的地方就是这一条限制。要真正一致只剩一条路——实现 YUY2 作视频处理器输出（packed 4:2:2 的写路径，功能级、要上板）。落点：`VideoProcessorState.h` 的 `FormatTableAt` 把 YUY2 那一行改成 `kFormatInput | kFormatOutput`（枚举与输出视图校验读同一张表）、`VideoCoreVp.cpp` 的输出一趟加打包写路径（两个像素一对、色度取两列平均，可复用 NV12 输出的 RGBA16F 中间表面）、D3D12 一侧的 `src/panfrost/d3d12/d3d12_video_vp*` 与 `internal_shaders/vp_layer.comp`（D3D12 的格式支持经 `vcore_c_vp_format_support_bits` 读同一张表，改表会把 YUY2 输出一并报上去）。单测 `d3d10umd_video_format` 的 `test_vp_output_bit_consistency` 把"四种格式里除 YUY2 外两处一致、YUY2 差的就是合成交换链这一位"钉住：实现后这一条会红，提醒同步改格式表、绘制路径与两侧文档。

### 视图格式兼容表

按 D3D11.3 功能规范 §5.3.11 列出的全部合法组合。不在表里的视图格式（如 `R8G8B8A8_UNORM` 建在 NV12 上）拒绝并写原因。

## 建、毁、共享资源

### 分流点

四种视频格式（NV12、P010、YUY2、AYUV）与带 `BIND_DECODER` 的解码缓冲由 `VideoResource.cpp` 处理，建资源入口在 `CreateResource11` 内共享拒绝判定之后、平铺与布局检查之前分流过去；销毁在 `DestroyResource` 内 `pipe->flush` 之后、清属主之前收尾；打开在 `OpenResource` 内按 `RKG_SURF_PRIV` 里的格式判断是四种视频格式时分流过去，并放在格式翻译之前（格式翻译对视频格式回 `PIPE_FORMAT_NONE`，通用路径的未映射格式检查会拒绝视频共享资源）。其余资源沿用通用路径，行为不变。

### 一次分配与平面别名导入

一次 `pfnAllocateCb` 建整份分配（写法见 `Resource.cpp` 的 `CreateSharedResource`），按 `VideoFormatLayout.h` 的布局经 `resource_from_handle` 的显式层距路线把每个平面导入一个 pipe 资源：亮度平面用 `R8_UNORM`（P010 用 `R16_UNORM`）、色度平面用 `R8G8_UNORM`（P010 用 `R16G16_UNORM`）、打包格式单平面用 `R8G8B8A8_UNORM`；偏移、行距与层距都取 `VideoFormatLayout.h` 的布局，单层时层距写 0。本文件不另算这些值。同一分配句柄重复导入得到同一个 BO（`pan_kmod.c` 的 `pan_kmod_bo_import_wddm` 按句柄去重、加引用）。`Resource::video` 记格式、布局、平面别名与分配句柄；`Resource::resource` 指亮度别名，供通用路径取得有效对象；按视频格式处理的路径先判 `Resource::video`。

分配句柄记在两处，建资源与打开共享资源两条路径都同时写这两处：

- `Resource::hAllocation`：通用路径使用。
- `Resource::video` 的 `hAllocation`：视频路径使用。解码器把输出表面与参考表面映射到视频单元一侧的 32 位地址时（`VideoDecoderSurfaceMap`），只读这个字段；它为 0 时映射失败，建解码输出视图与开始帧随之失败。视频格式资源在 CPU 访问前等视频作业时，日志也写这个字段。

视频处理硬件的作业也用 `map_va` 这一份映射：资源销毁与 CPU 访问之前另等它记在资源上的最后一次作业（`VideoResource` 的 `vp_hw`），作业未完成时不解映射。

建成后写一行关键行（按调用点限频：前 3 次每次写，之后按间隔写），字段如下：

```
video: CreateResource #<序号>: fmt=<DXGI 格式值> <宽>x<高> array=<层数> decoder=<0|1> pitch=<分配的行距> size=<分配的总大小> hAllocation=0x<分配句柄> init=<0|1> src-pitch=<第 0 层的 SysMemPitch> bind=0x<DDI BindFlags> misc=0x<DDI MiscFlags> primary=<0|1> class=<plain|primary|displayable> priv=0x<分配私有标志> noscanout=<0|1>
```

`decoder` 表示带 `BIND_DECODER`；`init` 表示带初始数据，为 0 时 `src-pitch` 写 0。`primary`、`class`、`priv` 与 `noscanout` 是分配分类的结果（见下文"可显示的视频表面"）。这一行写在复制初始数据之前，复制过程中进程异常退出时日志里仍有它。

### 平面别名共用一块 BO

各平面别名由同一份分配导入，按分配句柄去重为同一块 BO（`pan_resource.c` 的 WDDM 导入，`pan_bo.c` 的 `panfrost_bo_import_wddm`）。因此驱动侧的两条判定都按整份分配算，不按单个资源对象算：

- 写：映射任一个平面别名之前，同一块 BO 上另一个别名上未交出的写批也要交出（`x64 后端` 的写者表按整份分配查，见 [panfrost 的映射路径](../../../d3d-umd/gallium/panfrost-win/design.md) 的 D3D-GAL-PANF-RES 一节）。按平面拷贝（`VideoResourceCopy`、`VideoResourceCopyRegion`）写的是色度别名，读回走的是亮度别名，两者不是同一个资源对象；只按资源对象查时读回既不交出也不等那批写，CPU 读到旧色度。
- 等：已交出的批按 BO 的访问记录等，一块 BO 上的提交对全部别名都算。

### 初始数据

初始数据的源由调用方排列，与分配的布局是两套排法，不能互相代替：

| 项 | 源（调用方的缓冲） | 目标（分配） |
|---|---|---|
| 行间隔 | 该层的 `SysMemPitch` | 行距，按 256 取整 |
| 亮度占的行数 | `Height` | 对齐高度（带 `BIND_DECODER` 时按 64 取整），其中前 `Height` 行有内容 |
| 4:2:0 的色度起点 | `SysMemPitch × Height` | `行距 × 对齐高度` |
| 4:2:0 的色度占的行数 | `Height / 2` | `对齐高度 / 2`，其中前 `Height / 2` 行有内容 |

例：64×64 的 NV12、`SysMemPitch` 为 64 时，调用方的缓冲共 6,144 字节，色度从偏移 4,096 起；分配的行距是 256，色度在分配内的偏移是 16,384。按分配的布局读源，会读到调用方缓冲之外。1920×1080 带 `BIND_DECODER` 时，分配按 1,088 行排，源只有 1,080 行亮度与 540 行色度。

写入的做法：

- 源的平面起点、行数与每行字节数只从 `VideoFormat.h` 的 `vfmtInitialDataPlane` 取，输入是格式、宽、`Height`、`SysMemPitch` 与平面号。平面 0 从偏移 0 起，共 `Height` 行；4:2:0 的平面 1 从 `SysMemPitch × Height` 起，共 `Height / 2` 行；打包格式（YUY2、AYUV）只有平面 0。每行字节数 = 平面宽 × 每像素字节数。`UpdateSubresourceUP` 的源是同样的排法（`RowPitch × Height`）。
- 逐层、逐平面映射亮度或色度别名的这一层，每行从源按 `SysMemPitch` 取、向目标按映射回的行距写，只写 `Height`（色度 `Height / 2`）行。对齐高度多出的行没有源数据，不写。
- 子资源号等于层号，平面不单独编号：`pInitialDataUP` 的第 N 项是第 N 层的整份数据，写进别名的第 N 层。
- 核对在建分配之前做，拒绝时没有要撤回的对象。任一层的 `pSysMem` 为空，或 `SysMemPitch` 为 0 或小于平面 0 每行的字节数时拒绝，日志写对象、字段、取值、层号与一行需要的字节数（`video: CreateResource #<序号>: reject object=video resource initial data field=<pSysMem|SysMemPitch> value=<取值> …`），返回的错误与本入口的其它拒绝相同（`E_OUTOFMEMORY`）。
- 映射别名失败时写 `video: CreateResource #<序号>: initial data map failed …`（平面号、层号、格式、尺寸与分配句柄），报 `E_OUTOFMEMORY`，不再写其余平面与层。

### 销毁次序与单次释放

色度别名在 `VideoResourceDestroy` 先放掉，亮度别名随 `DestroyResource` 的通用路径 `pipe_resource_reference` 放。整份分配的 `Deallocate2` 由 kmod 在该 BO 引用归零时发一次：两个平面别名经按句柄去重归并到同一个 BO，两次放各自减引用，只有最后一次触发 `Deallocate2`，不会重复释放。前提是同一句柄两个平面导入时归属一致——建方两个平面都记自有、打开方都记借来；归属混用会使销毁口径不确定，`pan_kmod_bo_import_wddm` 不防这种混用。前端收尾把色度别名指针与 `Resource::video` 置空。开发板上复核归属一致性与单次释放两项。

建资源在分配建成之后失败时同样只销毁一次：已有自有别名导入成功时只放别名，分配随最后一次放由 kmod 销毁，前端不再显式释放；一个别名都没导入成功时才由前端释放（D3D11 是 `video_unwind_imports` 发 `pfnDeallocate2Cb`，D3D9 是 `VideoCreateUnwind` 发 `pfnDeallocateCb`）。D3D9 的 Lock 暂存没有运行时资源，导入全部失败时按分配句柄收回。三处都调 `VideoResourceSlot.h` 的 `UnwindReleaseOf`（入参是归属与已导入的别名个数），打开方一律不收回。导入失败的那一次不计入已导入：BO 已建、GPU 地址映射失败时 gallium 已把这次导入的归属交还（`pan_kmod_bo_disown_wddm`），kmod 不会因它销毁分配。单测 `VideoResourceSlot_test` 的第 4 组按三种建法逐格计销毁次数。

### 打开方同一布局

打开方按同一模板（格式、宽、高、层数、绑定）重算同一布局，借来的分配记不拥有底层内存，按布局导入平面别名（别名的高度取私有数据里的 `Height`，见"逻辑高度与对齐高度"）。分配大小取创建方写进分配级私有数据 `RKG_ALLOC_PRIV2` 的 `Size`（D3D11 与 D3D9 共用 `VideoFormat.h` 的 `vfmtCheckOpenAllocSize`；“是不是完整的 `RKG_ALLOC_PRIV2`”与日志里的魔数、版本取自 `OpenAllocPriv.h` 的 `OpenedAllocPriv2Of`，两侧的通用打开同样调它）。视频格式缺分配级私有数据时只写下面的拒绝行，不写通用路径“size not cross-checked”那一行：D3D11 的 `OpenResource` 在通用路径的分配大小核对之前就把视频格式分流到 `VideoResourceOpenShared`。两种情况各写一行：

- 分配私有数据不是完整的 `RKG_ALLOC_PRIV2`（大小不够、魔数或版本不对）时拒绝打开，写 `refuse object=shared video resource field=pOpenAllocationInfo2[0].pPrivateDriverData value=<字节数> bytes magic=… version=…`。本项目建共享分配的各组件都写 `RKG_ALLOC_PRIV2`；缺它时无法得知分配大小，平面别名可能越出分配。
- 布局的总大小超过 `Size` 时拒绝，写 `refuse object=shared video resource field=RKG_ALLOC_PRIV2.Size value=<Size> (below the layout total <总大小>)`。
- 平面别名交给 panfrost 的分配大小（`winsys_handle.size`，panfrost 用作 BO 大小并核"平面偏移 + 平面数据"不越出分配）：建方是自己请求的 `RKG_ALLOC_PRIV2.Size`，打开方是创建方写的 `Size`，不交自算的布局大小。

行距取创建方写进 `RKG_SURF_PRIV.Pitch` 的值，不用打开方自己重算的行距（`VideoFormatLayout.h` 的 `vfmtLayoutWithPitch`）。两平面格式的色度起点是行距 × 对齐高度：打开方用别的行距打开，色度平面落在别处，读出的画面亮度正常、颜色错乱。本驱动建的视频格式资源写的行距就是 `vfmtComputeLayout` 的行距，这时布局不变；行距不同（别的组件按自己的规则建的共享表面）时按创建方的行距重算平面偏移、层大小、层距与总大小，对齐高度不变，并写一行 `video: OpenResource #<n>: creator pitch <p> differs from this driver's <q>; planes laid out with the creator pitch (chroma at <偏移>) …`。行距小于平面 0 一行的字节数或不是 16 的倍数时拒绝打开，写 `refuse object=shared video resource field=RKG_SURF_PRIV.Pitch value=…`。

内核按同一份私有数据描述共享的 NV12 表面（`DescribeAllocation` 回宽、高与 `'NV12'` 四字符码），色度起点与总长用同一条公式（行距 × 对齐高度，带 `BIND_DECODER` 时对齐高度为 align(高, 64)），见[分配的设计](../../../kmd/memory/allocations/design.md)的"共享表面描述"。两端的单测按同一组七种尺寸核对色度起点、行距与总长（`VideoFormat_test.cpp` 的 `test_shared_nv12_layout_matches_kernel` 与内核 `test/hosttest_core.c` 的 NV12 两平面布局一组）。

### 可显示的视频表面

共享的 NV12、YUY2 可以是可显示的分配，供 DWM 把视频平面提成叠加层。分类由 `UmdPolicy.h` 的纯函数 `VideoAllocPlanFor` 一次给出（输入、输出与 RGB 的 `SharedAllocPlanFor` 相同，格式能否扫描改按视频格式的表 `VideoFormatScanoutOk`）：

| 条件 | 分类 | 分配私有标志 | `Flags.Primary` |
|---|---|---|---|
| 共享、显示候选、格式是 NV12 或 YUY2 | `displayable` | `F_DISPLAYABLE \| F_NO_CPU_VISIBLE`（0x21） | 带非间接主表面描述时置 |
| 不共享、带非间接主表面描述 | `primary` | `F_SCANOUT`（0x8） | 置 |
| 其余 | `plain` | 0 | 带非间接主表面描述时置 |

- 显示候选是带可显示杂项位（`MISC_SHARED` + `MISC_DISPLAYABLE_SURFACE`，0x20002）或带非间接主表面描述。规则的依据与 RGB 逐条相同，见 [共享资源的设计](../../../d3d-umd/resources/shared-resources/design.md)的"共享可显示分配必须带 Primary 位"。
- `VidPnSourceId` 取描述里的源号：有效值按原样写，运行库的无效回答 `0xFFFFFFFF` 改填 0 并写一行原因（`pPrimaryDesc VidPnSourceId=<取值> is not a valid source id …`）。dxgkrnl 要求带 `Primary` 的分配的源号小于设备的源数。
- 显示候选而格式不能扫描（P010、AYUV）按普通共享建，并在主表面描述的 `DriverFlags` 置 `DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT`；`Flags.Primary` 照置，运行库对带可显示杂项位的资源仍置 `SharedDisplayable`，合取检查要求这一位。
- 0x21 与 `F_SCANOUT` 的分配没有 CPU 映射，`D3DKMTLock2` 返回 `0xC000000D`：平面别名、紧凑区与全宽取样别名导入时带 `PIPE_RESOURCE_FLAG_UNMAPPABLE`，CPU 映射、初始数据与读回都经 panfrost 的暂存资源（与 `Resource.cpp` 的 `CreateSharedResource` 同一条口径）。
- 要 CPU 访问的资源不能按 0x21 建（0x21 分配放光圈段；退役前它没有 CPU 地址）：`Usage` 是 `DYNAMIC` 或 `STAGING`、或 `MapFlags` 非 0 时改按普通共享建（私有标志 0），写一行原因（对象、字段 `Usage` 与 `MapFlags`、取值）。
- 打开方从创建方的 `RKG_ALLOC_PRIV2.Base.Flags` 得知同一份标志，平面别名按同样的方式导入。
- 可显示视频表面组成的合成交换链在每次呈现后由运行库调用 `RotateResourceIdentities`：`RotateIdentity.h` 的 `ShiftIdentities` 将 `Resource::video` 与 `resource`、`hAllocation` 同步前移，使视频处理器视图与视频资源拷贝每次都解析到当前后备缓冲的平面别名；`DestroyResource` 放掉槽当前持有的 `video` 与 `resource`；轮换时分配的销毁句柄已改成所在槽的 `hRTResource`，运行时按它销毁的正是这块分配（[flip 与合成交换链的设计](../../../d3d-umd/present/flip-swapchain/design.md)的"销毁句柄跟着运行时的轮换走"）。分配日志属主统一按 `Resource` 槽指针登记，建资源、打开共享资源、轮换身份与销毁清零四处口径一致。

### 解码缓冲

带 `BIND_DECODER` 的缓冲建成普通的 CPU 可读写缓冲，不导入平面别名，记 `DecoderBufferType`（11.1 及以上接口读这个字段）。带 `BIND_DECODER` 的纹理只收 NV12、P010 与 YUY2（YUY2 是 JPEG 422 的解码输出）；多重采样、多 mip 级、立方体、三维各写对象、字段与取值拒绝。奇数宽高按子采样核（`VideoFormat.h` 的 `vfmtCheckSize`，与拷贝框拆分 `vfmtSplitCopyBox` 同一口径）：4:2:0（NV12、P010）的宽与高须为偶数，4:2:2（YUY2）的宽须为偶数，4:4:4（AYUV）不约束；不合格时写 `odd Width for the chroma subsampling` 或 `odd Height …`。依据是子采样的定义 [推断]，本机没有 D3D11.3 规范对视频格式尺寸的原文。共享拒绝判定见 `UmdPolicy.h` 的 `SharedRejectFor`：四种视频格式与 `BIND_DECODER` 不再拒绝，其余六种 YUV 格式仍拒绝。
