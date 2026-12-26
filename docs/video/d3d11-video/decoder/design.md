# 解码器状态的设计

上级：[解码器与输出视图](README.md)。

## 概述

一帧 H.264 解码需要的状态判定与数据结构集中在 `VideoDecoderState.h`（纯逻辑，电脑上逐值单测 `VideoDecoderState_test.cpp`）：表面号表、由表与本帧图像参数构造库的 128 项表面表、作业槽环、一帧缓冲集合的核对。地址的取得、写表与提交在 `VideoDecoder.cpp` 与 `VideoSubmit.cpp`，它们把已经折算好的 GPU 地址交给本头的判定。

VP9 的同类判定在 `VideoVp9State.h`（纯逻辑，电脑上逐值单测 `VideoVp9State_test.cpp`）：一帧的缓冲集合核对与取帧、表面号表到库表面表的构造、各块大小与"等关键帧"。VP9 的建毁与提交在 `VideoVp9.cpp` 与 `VideoSubmit.cpp` 的 VP9 分支，本头同样不读写运行时。见下面"VP9 的一帧"一节。

HEVC 的同类判定在 `VideoHevcState.h`（纯逻辑，电脑上逐值单测 `VideoHevcState_test.cpp`）：一帧的缓冲集合、片的复制计划、表面号表到库表面表、各块大小、"等 IRAP 帧"与结束帧组出的库输入。HEVC 的建毁在 `VideoDecoder.cpp` 与 `VideoHevc.cpp`，提交在 `VideoHevc.cpp`。见下面"HEVC 的一帧"一节。

AV1 的判定在 `VideoAv1State.h`（纯逻辑，电脑上逐值单测 `VideoAv1State_test.cpp`）：一帧的缓冲集合、位深与纹理号的取舍、"等关键帧"、CDF 的源纹理号、在途作业与输出表面布局的核对。AV1 解码器的建毁与结束帧都在 `VideoAv1.cpp`，作业提交到 VDPU981 单元的视频节点（作业上下文）。见下面"AV1 解码器的建与拆"与"AV1 的一帧"两节。

各格式共用的部分只写一份：

- `VideoDecoderState.h`：表面号表的模板 `SurfaceTableOf<项>` 与查（`SurfaceFind`）、清（`SurfaceClear`）、按亮度地址清项（`SurfaceClearLuma`），项的内容由格式定（H.264 是 `SurfaceEntry`，VP9 与 HEVC 的项里直接放寄存器库的表面结构，各格式只给本格式的 `SurfaceEntryLuma`；AV1 的表面表按纹理号放在解码器里，见"AV1 的一帧"）；缓冲类型、`BufferItem` 与按规则的缓冲集合核对 `CheckBufferSet(清单, 规则)`、`CheckFrameBuffersRule(记账, 规则)`、带写日志取值的 `CheckFrameBuffersFor(记账, 规则)`（规则 `BufferSetRule` 给出图像参数与量化矩阵的结构大小、片控制一项的大小与每帧项数上限，量化矩阵 0 表示本格式没有这一类）；提交缓冲阶段的落点容量 `SubmitBufferCapacityFor`；失败之后等恢复点的状态机 `RecoveryWait`（`RecoveryWaitInit`、`RecoveryWaitMarkFailed`、`RecoveryWaitAdmit`，各格式只给"本帧是不是恢复点"：VP9 与 AV1 是关键帧，HEVC 是 IRAP 帧）。
- `src/rockchip/vcore/vcore_decode.h`、`vcore_decode.cpp`（解码器公共层，静态库 `rkvcore`，D3D11、D3D9 与 D3D12 三侧共用）：解码器对象 `VideoCoreDecoder`（块、作业槽环、H.264/HEVC/VP9 三张表面号表与 HEVC、VP9、AV1 的跨帧状态）与它的建拆 `VideoCoreDecBuild`、`VideoCoreDecDestroy`，提交绑定 `VideoCoreDecBindings`，开始帧选槽 `VideoCoreDecPickSlot`，表面号表清项 `VideoCoreDecSurfaceClearLuma`，四种格式的结束帧 `VideoCoreDecEndFrame`（入口在 `vcore_decode_endframe.cpp`，H.264、HEVC、VP9、AV1 的结束帧在 `vcore_decode_h264.cpp`、`_hevc.cpp`、`_vp9.cpp`、`_av1.cpp`）。一种格式的行缓冲、四个作业槽与 colmv 块的建法只有一份（`core_build_slots`，各格式只交块大小与私有表的首写）；VP9 的上下文块、段图块与每帧块，AV1 的解码器级块、每作业块与内部参考表面经同一个建块接点，地址超过 4 GiB 拒绝。日志行的入口名与对象名由调用方给（`VideoCoreDecNames`：D3D11 是 `CreateVideoDecoder`、`DestroyVideoDecoder`、`EndFrame` 与 `video decoder`）。
- 解码器公共层与 gallium、kmod 的接点是一张回调表 `VideoCoreOps`（`vcore_decode.h`，只有函数指针、`void *` 与 `stdint` 的类型）：建块并映射 32 位地址、放块、CPU 映射与解映射（缓冲与纹理两类照原样分成参数）、读某个节点上下文的视频栅栏当前值、CPU 等栅栏、3D → 视频与视频 → 3D 两向等待、写表提交、两个节点之间的栅栏接力、写一行与限频。表在建设备时由 `VideoCoreDecodeOps()` 取一份模板，再用本设备的 3D 上下文填 `ctx`；实现一份在 `src/gallium/frontends/d3d10umd/video/VideoCoreDecodeOps.cpp`，D3D11 与 D3D9 共用，每一项就是公共层抽出之前的那一处调用（`VideoCoreAllocAndMap`、`VideoCoreReleaseBuffer`、`pipe_buffer_map`／`pipe_texture_map`、`pan_wddm_fence_read`、`VideoCoreCpuWait`、`VideoCoreSyncBeforeDecode`、`VideoCoreSyncAfterSubmit`、`VideoCoreSubmitFrameTable`、`VideoCoreChainFence`、`DebugPrintf`、`d3d10umd_log_slot`）。公共层的两个节点句柄（`node_home`、`node_job`）与块里的分配对象是不透明的 `void *`（D3D 一侧分别是 `VideoNodeCtx *` 与 `pipe_resource *`），公共层不解释它们，也不包含 gallium 与 kmod 的头。
- 与 D3D 对象有关的三件事不在回调表里，仍由每帧由调用方交来的 `VideoCoreFrameSink` 带进来：取输出目标、P010 转换、输出资源记栅栏值（外加设备丢失的上报口 `VideoCoreLostSink`）。分工的理由：回调表是建解码器时定下、跟解码器走的资源与同步接点，`VideoCoreFrameSink` 是每帧由调用方给的 D3D 对象；合并会让 D3D9 与 D3D11 每帧多填一组不变的指针。
- `VideoKmod.h`：前端视频一侧取 kmod 与 panfrost 视频入口的入口头，只做包含（`pan_wddm_fence.h`、`pan_wddm_kmod_video.h`、`pan_wddm_kmod_video_core.h`、`pan_wddm_video.h`，都带 `extern "C"` 守卫），命令缓冲、栅栏、映射结果都用 kmod 的真类型，栅栏一律按 `struct pan_wddm_fence` 传。一个视频节点的上下文 `VideoNodeCtx`（上下文、64 KiB 命令缓冲、监视栅栏、已提交的最高栅栏值）在 `VideoCore.h`，建拆是 `VideoNodeCtxCreate(dev, 节点序, 单元号, …)` 与 `VideoNodeCtxDestroy`；每设备按单元存的 `VideoDecoderCtx` 从它派生。
- `VideoDecoder.cpp`：D3D11 一侧只核描述与配置、管本设备按单元的视频上下文、填公共层的输入；建解码器与建输出视图用的能力计划取 `VideoCaps.cpp` 的 `VideoCapsPlanFor`，与能力入口同一份读数与判定。

## 表面号的语义

DXVA 用 `DXVA_PicEntry_H264`（1 字节：`Index7Bits` 七位加一位标志）指代一个解码表面。`Index7Bits` 是应用给表面的号：`BeginFrame` 的输出视图属于哪个纹理或哪一层，由应用决定；驱动不假定这个号等于纹理层号。参考解析里运行时交来的 `RefFrameList[16]` 每一项也是同号制的引用。

- 记入：每帧 `BeginFrame` 把输出视图折算成亮度平面与这一号的 colmv 块的 GPU 地址，记到 `CurrPic.Index7Bits` 一项，同时记下本帧的解码尺寸（宏块数）与 `field_pic_flag`；这一项的"已提交"状态清零。
- 换表面：同一个号再次记入时按新表面覆盖（`SurfaceUpdate.replaced` 给出是否覆盖）。colmv 每个号一块，覆盖时不另给新块地址就沿用原块——块不随换表面重建。
- 清项：输出视图所属资源销毁或视图失效时把这号从表里去掉（`SurfaceClear`）。此后该号若被引用，按缺项处理。
- 空项：`bPicEntry = 0xFF` 是 DXVA 约定的未使用项（`Index7Bits = 127` 且标志位 1），不算缺项；寄存器库自己把空项解析成当前帧。`0x7F` 是合法的 127 号（标志位 0），与空项区分。
- `FieldCoded` 取记入时的 `field_pic_flag`（`wBitFields` 的 bit0）。
- `ColmvValid` 为该号有 colmv 块、最近一次解码已提交、且记入时的帧尺寸与本帧相同：尺寸变了，旧块里的运动矢量按旧尺寸排列，不可用。块的建立见下面"输出视图与表面的 32 位地址"的 colmv 一段。

## 两种纹理组织

运行时允许两种把表面组织成纹理的方式，两者对表面号表是同一条路径：

- 纹理数组：一个数组资源的多层装多个表面。地址 = 分配起点 + 层号 × 层大小，层大小与层内平面偏移取自 `VideoFormatLayout.h` 的布局。
- 多个单层纹理：每个表面一个独立资源，号与资源一一对应。地址 = 该资源亮度平面的起点。

表里存的都是折算之后的亮度与 colmv 的 GPU 地址；号与层（或资源）的对应关系只在折算那一步用一次，之后查表与组表不再区分来源。探针的 `dec_array` 与 `dec_separate` 两组分别覆盖这两种组织。

## 库的 128 项表面表

寄存器库按 `Index7Bits` 从一张 128 项的表里取参考与输出表面的地址（`VCODEC_H264_SURFACE`：`LumaGpu`、`ColmvGpu`、`FieldCoded`、`ColmvValid`）。本头以同布局的 `LibSurfaceEntry` 镜像该结构（不引寄存器库的头，接线代码里用 `static_assert` 核对布局，先例 `VideoCaps.cpp` 对 DDI 枚举），`BuildLibrarySurfaces` 由表面号表与本帧图像参数构造这张表：

- 表里有的号逐项填；`ColmvValid` 按上面的判定现算；当前帧那项的 `FieldCoded` 取本帧图像参数的 `field_pic_flag`。
- 当前帧的号不在表里（`BeginFrame` 没记或已被清）：组不出有输出地址的表，`ok` 为假并带出该号，提交路径拒绝这一帧并写原因。
- 表里没有的号按升序列入 `missing`，日志层对每个号只写一次原因（同一原因每对象只写第一次的限频口径）。其中被本帧 `RefFrameList` 引用的号另列 `missingRef`（去重）：按库的规则当无效参考——库按号取地址，这些号在表里填当前帧的地址，库读它们即取到当前帧。

## 作业槽

作业槽 4 个，每槽一块码流缓冲与一份私有表，一槽至多一个在途作业。码流与私有表随解码器建立与拆除，与每视频上下文一块 64 KiB 命令缓冲的关系见 [kmod 视频入口的提交设计](../../../umd-common/kmod-win/submission/design.md) 的视频上下文一节。

- 选槽：从环形游标起找第一个空闲槽；游标指向下一次提交最不可能覆盖的一格，四块缓冲轮流使用，避免刚提交的一帧在 GPU 取数前被下一帧改写。
- 四槽都忙：选栅栏值最小（最早完成）的一槽，要求提交前 CPU 等这一槽的栅栏值；等到之后复用该槽。
- 记账与回收：提交成功把该槽转忙并记本作业的栅栏信号值，游标移向下一格。信号值单调递增、从 1 起（kmod 的 `pan_wddm_kmod_video_signal_value_next`）；`0` 表示没有作业，不作信号值；`UINT64_MAX` 是设备丢失哨兵（栅栏读到它按设备丢失上报），同样拒作作业号。回收把信号值不大于已等到的完成值的忙槽置闲；完成值取 `UINT64_MAX`（饱和值）时全部回收。

## 解码器的建立与拆除

`VideoDecoder.cpp` 承担解码器对象的建与毁，以及视频上下文的挂点。运行时对每个设备可以建多个解码器，每个视频单元至多一份视频上下文，跨解码器共用；每个解码器有自己的一块行缓冲与四个作业槽。

### 一个设备每个单元一个视频上下文

视频上下文按单元存（`VideoDevice::unit_ctx`，下标 = 单元号 - 1，单元号见 `VideoCaps.h` 的 `VideoUnit`：VDPU381 为 1、VDPU981 为 2、VEPU580 为 3、VDPU121 为 4、RKJPEGD 为 5）。某单元的上下文在该单元上**第一个** `CreateVideoDecoder` 里建，留到 `DestroyDevice`。

一个解码器用两份上下文：

- 主上下文（`VideoCoreDecoder::node_home`）按格式取（`VideoCaps.h` 的 `CodecHomeUnit`）：VDPU121 的六种旧格式（MPEG-1/2、MPEG-4 Part 2、VP8）以本单元的那一份作主上下文，其余格式是 VDPU381 的那一份。32 位映射、作业槽环、提交绑定与输出资源的栅栏值都在主上下文上；该单元第一个解码器建它。旧格式的应用表面不由视频单元写（拷贝在 3D 上下文，见[旧格式解码的设计](../legacy/design.md)），不参与主上下文的 32 位映射。
- 作业上下文（`VideoCoreDecoder::node_job`）是该格式所在单元（能力表的单元列，`CodecUnit`）的那一份，作业在它上面提交。H.264、HEVC、VP9 在 VDPU381 上、旧格式在 VDPU121 上时，作业上下文就是主上下文（同一个对象）；AV1 在 VDPU981 上，另建一份。

节点序不是固定值：内核按 VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD 的次序把起来了的单元从 1 起连续编号，没起来的单元不占号（例如 AV1 关、编码开时节点 2 是编码核）。建上下文时节点序取打开适配器时按节点元数据的名字查到的节点映射（`Adapter::video_node_ordinal`，查法见[能力的设计](../caps/design.md)），单元号是静态事实，两者一起交给 `VideoNodeCtxCreate` → `pan_wddm_kmod_video_create_context_node(dev, 节点序, 单元号, …)`；kmod 只核节点序在 1～63、单元号在 1～5、私有数据整份 16 字节，不按节点序推单元号。私有数据 `RKG_VID_CTX_PRIV` 的 `Unit` 填单元号，内核按"上下文的单元与该节点在节点表里的单元一致"受理，不一致时拒绝并写原因（见[视频节点的接口](../../engine/nodes/reference.md)第 2 节）。

节点映射里没有所需单元（没有查过节点元数据，或该单元没有节点）时不建上下文，写一行 `video: CreateVideoDecoder REJECT object=video decoder field=<单元名> value=0 (the node map has no node for unit <单元号>; …)`（经 `d3d10umd_log_slot` 限频，按单元号各一个计数：缺不同单元是不同原因，各自前 3 次写出，之后按采样写），`CreateVideoDecoder` 回 `E_FAIL`。能力按同一份节点映射判定，没有节点的单元上的格式不报，应用正常不会走到这里。建上下文失败的行写节点序与单元号：`video: CreateVideoDecoder build video context failed (object=video context field=NodeOrdinal value=<n> unit=<u> ret=nonzero)`，kmod 一侧另有一行带 NT 码。

上下文经 kmod 传输表建，不经 panfrost 的组。kmod 设备指针由屏取（`panfrost_wddm_video_kmod_dev`）。随每份上下文各建一块 64 KiB 命令缓冲与一条视频监视栅栏，后续映射复用主上下文命令缓冲的分页队列。上下文的建拆与命令缓冲、栅栏的写法见 [kmod 视频入口的提交设计](../../../umd-common/kmod-win/submission/design.md) 的视频上下文一节，映射与驻留见 [设备内存设计](../../../umd-common/kmod-win/device-memory/design.md) 的视频一节。

### 建的次序

`CreateVideoDecoder` 按下面顺序做，任一前序步骤不成就不进入后续步骤：

1. 取本设备的视频对象；没有视频对象（非 panfrost 屏或接口档不够）直接拒绝并写对象与取值。
2. 描述与配置核对，全部复用 `VideoCaps.h` 的现成判定，不在这里另写规则：profile 在本设备要报的集合里（开关、视频节点可用性与库就绪都体现在这份集合上）；输出格式是该 profile 行收的格式（`ProfileAcceptsOutput`：H.264、HEVC Main、VP9 profile 0 为 NV12，HEVC Main10 与 VP9 profile 2 为 P010，AV1 Main 为 NV12 或 P010）；尺寸在该格式的界里（`DecoderSizeSupportedFor`：H.264 64～16384 且为偶数，HEVC 与 VP9 宽 64～8192、高 64～4352，AV1 宽 64～4096、高 64～2304）；配置的 `ConfigBitstreamRaw` 与三个加密 GUID 与报出的配置一致。每处拒绝写对象、字段与取值（尺寸拒绝带该格式的界）。通过后解码器记下编码格式（`VideoDecoder::codec`）与输出格式（`VideoDecoder::output_format`，AV1 按它定位深），建块与结束帧都按它们分流。
3. 由屏取 kmod 设备；取不到（非 CSF 或未建）拒绝。
4. 取主上下文（`CodecHomeUnit` 的单元那一份，本单元第一个解码器建它；VDPU381 承四种已上板格式，VDPU121 承六种旧格式），再取作业上下文（格式所在单元的那一份；与主上下文同单元时就是它）。各自建上下文、命令缓冲与监视栅栏；建不成按已建的部分逆序回退（栅栏、命令缓冲、上下文），不把半成品上下文留下。
5. 按格式算块大小：H.264 取 `vcodec_layout`（行距取按 16 对齐的宽、帧编码、码流长度取能力报的缓冲大小），colmv 块另取帧编码与场编码中较大的一份（见下面"colmv 块"一段），VP9 与 HEVC 见下面两节；得行缓冲（RCB）一块、colmv 块、码流块与私有表的大小；布局拒了写原因。
6. 建行缓冲与四个作业槽（每槽一块码流，有私有表的格式另一份私有表）：各用 `screen->resource_create` 建一块 panfrost 缓冲，句柄与大小经 `panfrost_wddm_video_resource_alloc` 取，在视频单元一侧另映射一个 32 位地址（`pan_wddm_kmod_video_map`，复用命令缓冲的分页队列与同步对象，按需驻留）；每份私有表 CPU 写一次本格式的静态部分（H.264 为 `vcodec_h264_priv_init`，HEVC 为 `vcodec_hevc_priv_init`，都是 CABAC 表，作业期不变）。这一步三种格式共用 `vd_build_slots`，格式只交一份块大小与私有表首写函数（`vd_slot_plan`），日志行带格式标记（H.264 为空，`VP9 `、`HEVC `）。
7. 初始化作业槽环（四个槽都空闲），再建格式自己的部分（VP9 的上下文块等、HEVC 的等 IRAP 帧状态）。第 6、7 步在公共层的 `VideoCoreDecBuild`；建成之后解码器挂到本设备的解码器链（`VideoDevice::decoders`），拆时摘下。

缓冲是随解码器建的（尺寸随解码器变），上下文是随设备建的——两个生命周期不混：一个解码器拆掉不动上下文，上下文要等整个设备拆。

### 拆的次序

`DestroyVideoDecoder` 只做与这个解码器有关的事：

1. 本解码器有在途作业就先 CPU 等它的栅栏值（作业槽环里信号值最大的一格；提交把槽置忙并记值在这里之前发生，没有作业时不等），等完把已完成的槽回收。
2. 解映射本解码器的行缓冲、四个作业槽的每块与已建的 colmv 块（`pan_wddm_kmod_video_unmap`，按映射起点把 32 位地址整块释放），再放掉各自的 panfrost 缓冲。第 1 步的等待失败且不是设备丢失时，不释放地址，只放缓冲并写一行原因：作业可能还在访问这些地址，地址留到分配销毁时由系统收回。释放的规则见 [设备内存设计](../../../umd-common/kmod-win/device-memory/design.md) 的"解映射"一节。
3. 本设备解码器计数减一。视频上下文不在这里拆——留到 `DestroyDevice`。

`DestroyDevice` 经 `DestroyVideoDevice` 调本文件的拆除入口（`VideoDecoderDestroyDeviceContext`），拆各单元的视频上下文本体：先按单元号从大到小拆其它单元的作业上下文，VDPU381 的主上下文最后拆（32 位映射在它的分页队列上）。每份的顺序是监视栅栏、命令缓冲、上下文，每步尽力清理、失败各写一行。运行时保证每个解码器先于设备销毁；到这一步各解码器的缓冲已解映射、已放掉。

### 灰色错误参考面

H.264 与 HEVC 的解码器各自建一块灰色的表面，作"没有可用参考"时的错误参考（reg132）：错误参考不再用当前帧——当前帧在解码之前的内容是这块表面上一次的内容，新分配的表面是全 0，两者在画面上都不如灰色接近"没有参考"的观感。灰值照 FFmpeg 软件解码的缺失参考：8 位 128、10 位 512 [参考: ext-src\ffmpeg-libavcodec\libavcodec\hevc\refs.c 的 `generate_missing_ref`]。

- 布局跟随解码器的输出格式与编码尺寸，取 `vfmtComputeLayout` 给解码纹理的同一公式：8 位是 NV12 的两个平面（行距 `align(宽, 256)`），10 位是 P010 紧凑区的两个平面（行距 `align(⌈宽 × 10 / 8⌉, 256)`，硬件读 10 位参考就是紧凑 10 位），亮度与色度在同一块里，大小为行距 × 对齐高度 × 3 / 2 再按 4096 对齐。另建一块 colmv（HEVC 的参考槽地址段要写错误参考的 colmv 地址），大小与其余 colmv 块相同。
- 随解码器建、随解码器拆，一个解码器一块，不随每帧分配；H.264 按 8 位建，HEVC 按 profile 的位深建（Main 8、Main10 10），帧的位深与建时不同时（Main10 收 8 位码流）按帧的位深重建一次。建时 CPU 映射写一次灰：8 位两个平面都填 128；10 位按 RK 紧凑 10 位的排法把每个样本的第 9 位置 1（值 512）。
- 建失败（分配、地址超过 4 GiB、映射）时解码器仍然建立：写一行原因（对象、字段与取值），解码正常进行，错误参考退回现行规则（当前帧）；下一帧不再重试建，直到位深重建的机会到来。
- 有可用参考时不看灰面：错误参考仍取选法选出的那一个（HEVC 取 POC 最接近的，H.264 按 MPP 的参考循环）。

### VP9 解码器的建与拆

`CreateVideoDecoder` 填好公共层的输入后由 `VideoCoreDecBuild` 按编码格式分到各自的块大小，建块走同一份 `core_build_slots`；VP9 独有的块也在公共层（`src/rockchip/vcore/vcore_decode.cpp`）。

- 布局：`vcodec_vp9_layout(宽, 高, 位深, 行距, 对齐高度, 码流长度)`。profile 0 位深 8、行距 `align(宽, 256)`（NV12 解码纹理的行距）；profile 2 位深 10、行距 `align(⌈宽 × 10 / 8⌉, 256)`（P010 解码纹理紧凑区的行距：按 NV12 的行距给 10 位，行距小于 `align(⌈宽 × 10 / 8⌉, 64)`，布局拒绝）。对齐高度取 `align(高, 64)`，码流长度取能力报的缓冲大小。行距与对齐高度不另算，取 `VideoFormatLayout.h` 的 `vfmtComputeLayout` 给解码纹理的布局（profile 0 取 NV12 的 `row_pitch`，profile 2 取 P010 的 `compact_pitch`，两者都取 `aligned_height`）。拒绝时写布局层的字段名与取值。
- 与 H.264 共用一套建法：行缓冲一块、四个作业槽各一块码流块，经公共层的建块接点（`VideoCoreOps::block_alloc`，D3D 一侧的实现是 `VideoCoreAllocAndMap`）建 panfrost 缓冲并映射 32 位地址。VP9 没有私有表。
- VP9 独有：公共层建上下文块（缺省表加四个帧上下文，40960 字节）、段图块（两块轮换）与四个作业槽各一份每帧块（差分表 8192 字节加计数区 16384 字节）。这些块经同一个建块接点，不走第二套映射。上下文块建成后 CPU 映射一次并按 `vcodec_vp9_ctx_init` 写缺省表；跨帧状态 `VCODEC_VP9_STATE` 放在解码器对象的 VP9 部分，用 `vcodec_vp9_state_init` 清成初值。
- 失败逆序回退：每帧块、段图块、上下文块，再是作业槽码流块与行缓冲。
- 拆除：`DestroyVideoDecoder` 先 CPU 等本解码器最后一个在途作业（与 H.264 同一段），再由 `VideoCoreDecDestroy` 解映射并放掉上下文块、段图块与每帧块，随后是行缓冲、作业槽码流块与已建的 colmv 块。四个帧上下文在作业之间按提交次序读写，同一视频上下文的作业按序执行，不需要 CPU 等。

### HEVC 解码器的建与拆

- 块大小：`VideoHevcState.h` 的 `ComputeBlockSizes(宽, 高, 位深, 码流长度)`，全部取 `vcodec_hevc_layout` 的出参，不另写算式。建解码器时还不知道编码尺寸与 CTB 大小（都在 SPS 里）：宽高按 64 向上取整（编码尺寸是最小 CB 的倍数，不超过按最大 CTB 取整的尺寸），colmv 取 CTB 16、32、64 三种布局中最大的一份；行缓冲按取整后的宽高（寄存器库每帧按编码尺寸排各类的偏移，不超过这一块）。位深按 profile：Main 8，Main10 10；码流长度取能力报的缓冲大小。宽高超出 64～8192 × 64～4352 时布局拒绝，写字段名与取值。
- 建法与 H.264 相同：行缓冲一块，每个表面号首次用作当前帧时建一块 colmv，四个作业槽各一块码流块与一份私有表（45,056 字节），私有表建好后写一次 `vcodec_hevc_priv_init`（CABAC 表，其余三段清 0）。
- HEVC 部分：解码器对象的 HEVC 部分是表面号表与"等 IRAP 帧"状态；HEVC 没有跨帧的库状态，不另持有缓冲。
- 拆除：与 H.264 同一段（`VideoCoreDecDestroy`：CPU 等最后一个在途作业，再放全部块）。
### AV1 解码器的建与拆

`CreateVideoDecoder` 对 AV1 Main 在同一处分流：主上下文（VDPU381 的那一份）照旧建（32 位映射复用它的分页队列；一个 D3D 设备一份 GPU 地址空间，各视频单元的影子页表都从它同步），四个作业槽各建一块码流块（同一份 `core_build_slots`，块计划的行缓冲大小为 0 表示没有行缓冲与 colmv 块，大小取能力报的码流缓冲大小），没有私有表；其余在公共层的 AV1 部分：

- 作业上下文：本设备第一个 AV1 解码器在 `VideoDecoder.cpp` 里经 `VideoNodeCtxCreate`（节点序取节点映射里 VDPU981 的那一项，VDPU381 与 VDPU981 都起来时是 2；单元 VDPU981）建一个视频上下文、一块 64 KiB 命令缓冲与一条监视栅栏，记在 `VideoDevice::unit_ctx` 的 VDPU981 一项，留到 `DestroyVideoDevice`（先于主上下文拆）。建成时写 `video: AV1 video context created (node <n>, hcontext=…)`。节点映射里没有 VDPU981（开关 `VideoAv1` 为 0、AV1 上电失败）时不建，写上一节的 `field=VDPU981 value=0` 一行；内核拒绝时写 `video: CreateVideoDecoder build AV1 video context failed (object=video context field=NodeOrdinal value=<n> …)`。两种情形 `CreateVideoDecoder` 都回 `E_FAIL`；能力按同一份节点映射不报 AV1，应用正常不会走到这里。公共层的 `VideoCoreDecBuild` 要求 AV1 的作业上下文非空、且不是主上下文。
- 位深与输出格式：建解码器时的 `OutputFormat` 定解码器的位深与后处理器格式（NV12 → 8 位、后处理器写 NV12；P010 → 10 位、后处理器写 P010），记在 `VideoDecoder::output_format`，交给公共层的 `VideoCoreDecoder::output_dxgi`。
- 布局：`vcodec_av1_layout(宽, 高, 位深, MaxTileCols(宽), 后处理器格式, align(宽 × 每样本字节, 256), align(高, 64), 码流长度)`，宽高取解码器描述的样本宽高；行距与对齐高度取 `vfmtComputeLayout` 给输出纹理（NV12 或 P010）的 `row_pitch` 与 `aligned_height`，10 位取 P010 的平面行距、不是紧凑区的行距；最大 tile 列数取 ⌈宽 ÷ 64⌉、不超过 64；10 位的内部参考表面与行缓冲比 8 位大，按这一位深建。拒绝时写布局层的字段名、取值、原因码短名与输出格式。
- 解码器级块（五类行缓冲、全局运动、tile 信息、颗粒、MC 同步）与每作业块（CDF 输入表与输出表）各一块，经公共层的建块接点建并映射 32 位地址（主上下文的分页队列）；地址超过 4 GiB 拒绝。
- 每个纹理号一块内部参考表面（4×4 分块的亮度、色度与 mv 区，大小取布局的 `Ref.Size`）与一份 CDF 副本（12,544 字节，按 64 字节对齐），首次用作当前帧时建；参考帧不是应用的解码表面，VDPU981 的原生输出就是这块参考。库的 128 项表面表（`VCODEC_AV1_SURFACE`）放在解码器对象的 AV1 部分，按纹理号记三个地址、CDF 副本指针与库写入的元数据。
- 拆除：`DestroyVideoDecoder` 先按主上下文的作业槽环等最后一个作业（AV1 的帧在环里记的是接力到主上下文的值，见 [帧提交与同步的设计](../submit/design.md) 的"AV1 的结束帧"），再等作业上下文上的在途作业，然后解映射并放掉内部参考表面、每作业块与解码器级块，释放 CDF 副本；作业上下文的等待失败且不是设备丢失时不释放 32 位地址（同 H.264）。

### 失败的收尾

建的过程里任何一步失败，按已完成的步骤逆序回退，不留半成品：先放本解码器已映射的缓冲（解映射再放），再放本解码器刚建的主上下文（栅栏、命令缓冲、上下文），并把本设备该主上下文单元一项的指针清回没有。已建成的作业上下文不拆，留到 `DestroyDevice`，同一单元的下一个解码器沿用。回退之后再按原因返回。设备上的视频对象本身由建设备路径管，本文件不拆它。

### 没有实现的解码器入口

`VideoDecoderExtension`、两个下采样入口（`VideoDecoderEnableDownsampling`、`VideoDecoderUpdateDownsampling`）与 `VideoDecoderGetHandle` 写原因并返回不支持：下采样在能力查询里返回不支持（见 [D3D11 视频能力](../caps/reference.md)），扩展没有实现，受保护内容属另外的模块。`VideoDecoderGetHandle` 只写原因、出参清零，不向运行时的错误回调交它认得的码。

## 输出视图与表面的 32 位地址

解码输出表面要同时出现在两处：D3D11 运行时经输出视图（`ID3D11VideoDecoderOutputView`）把一帧交给驱动，视频单元按 32 位地址读写同一份分配。输出视图与地址都由 `VideoDecoder.cpp` 管。

### 输出视图

`CreateVideoDecoderOutputView` 只接受解码器表面，逐项核对后把资源与层范围记进视图私有区，不做别的分配：

| 核对 | 不满足时 |
|---|---|
| 资源是视频格式纹理（不是解码缓冲） | 回 `E_INVALIDARG`，写资源指针 |
| `DecodeProfile` 在本设备要报的 profile 里 | 回 `E_INVALIDARG`，写 GUID 的 `Data1` 与"未报 / 未知" |
| 资源格式等于该 profile 的输出格式（H.264 为 NV12） | 回 `E_INVALIDARG`，写资源格式与期望值 |
| 资源带 `BIND_DECODER` | 回 `E_INVALIDARG`，写 `BindFlags` |
| 平面别名是二维纹理或二维数组 | 回 `E_INVALIDARG`，写纹理目标 |
| `MipSlice` 为 0 | 回 `E_INVALIDARG`，写取值 |
| `FirstArraySlice` 与 `ArraySize` 落在资源的层数内 | 回 `E_INVALIDARG`，写层范围与层数 |

视图私有区只记资源、`MipSlice`、`FirstArraySlice` 与 `ArraySize`。表面号由应用在开始帧的 `CurrPic.Index7Bits` 给出，不在视图里；同一份资源可以按不同组织（纹理数组的某一层、或独立的单层纹理）交给不同号。开始帧经 `VideoDecoderOutputViewSurface` 取资源与层范围。`DestroyVideoDecoderOutputView` 清私有区；视图不持有资源，也不对平面别名加引用（运行时保证视图先于资源销毁）。资源一侧的引用规则见下面"解码表面的共享打开与生命周期"。

旧格式（VDPU121）的原生布局拷贝以视图层的 R8 亮度与 R8G8 色度平面别名为目标（见[旧格式解码的设计](../legacy/design.md)）。多层数组资源的资源级别名是整个数组，公共层的拷贝按第 0 层画满整个别名，画不到视图指定的层；按旧格式 profile 建在多层数组上的视图在建视图时经 `VideoResourceLayerPlanes`（`VideoResource.cpp`）按层的平面偏移（平面偏移 + 层距 × 层号）另导一份层数为 1 的平面别名，记在视图私有区 `plane[]`，随视图放掉。同一分配在建资源时已导入过，按句柄去重为同一个 BO，另导不再打开分配。单层资源的资源级别名就是这一层，视图不另导；非旧格式 profile 的视图不另导（四种已上板格式不拷贝）。开始帧经 `VideoDecoderOutputViewPlanes` 取这两个别名（借用引用，只在当帧用）；多层数组而视图不是按旧格式 profile 建的取不到，旧格式拷贝在这一帧拒绝并写原因。

### 表面的 32 位地址

表面的整份分配（所有层共用一份）在视频单元一侧映射一次，地址记在 `Resource::video` 的 `map_va` / `map_size`，这是同一份分配的第二个 GPU 地址（第一个是 panfrost 的 3D 地址）。映射只发生在 VDPU381 的那一份上下文上（四种已上板格式写应用表面的单元）；旧格式的解码单元只写按表面号的原生缓冲，应用表面由 3D 上下文写，`VideoDecoderSurfaceMap` 对旧格式不映射，视图与提交路径仍调它：

- 建输出视图时映射。映射必须在建视频上下文之后：第一次建上下文时影子页表的首次填充跳过，此后的映射才由叶级同步写进影子。输出视图早于本设备第一个解码器建立时没有上下文，此时写一行"延后"，首次提交时再映射。映射失败时建视图回 `E_FAIL`，原因写分配句柄、字节数与格式。
- 映射字节数取布局的总大小并按 4096 向上取整（kmod 也按页向上取整，见 [设备内存设计](../../../umd-common/kmod-win/device-memory/design.md) 的视频一节）。
- 映射不驻留，kmod 的映射入口也没有驻留参数：映射的分配都是 panfrost 的 BO，panfrost 建 BO 与导入时即做一次 3D 映射，其 `vm_bind` 的 MAP 路径已 `MakeResident`。驻留按引用计数，这一次已使分配留在驻留名单里直到销毁，分配被让出再收回时系统按名单自动换入；视频映射不再驻留，解映射也不需要对应的 `Evict`。依据见 [设备与显存的设计](../../../umd-common/kmod-win/device-memory/design.md) 的"UMC-KMOD-DEV-VIDEO 视频 32 位地址映射与驻留"。
- 资源销毁时（`DestroyResource` 调 `VideoResourceDestroy`）先 CPU 等写这份表面的那个视频单元上已提交的最后一个作业（那一份上下文记的最高栅栏值与资源记的值中较大的一个，两者由结束帧提交写），再解映射，然后才放平面别名。等的不只是最后一次写本表面的作业（`Resource::video` 的 `fence_value`）：本表面可能是后面某个作业的参考帧，那个作业只记在它自己的输出表面上。解映射把这段 32 位地址整块释放，作业还在读写这份分配时释放，视频单元会访问到已经分给别的映射的地址。各视频单元各有一份监视栅栏，栅栏值只在它那一份上有意义；资源同时记下写它的单元（`fence_unit`），等待在那一份上做：四种已上板格式与 AV1 是 VDPU381，JPEG 类格式是 RKJPEGD。没有作业、设备丢失哨兵 `UINT64_MAX` 与未映射三种情形都不等；等待失败且不是设备丢失时不释放地址，只写一行原因。旧格式的表面未映射（不进本条）；它的两个平面最后由 3D 上下文写，CPU 访问等的是拷贝记下的 3D 提交点（`Resource::video` 的 `b10_point`，见[帧提交与同步的设计](../submit/design.md)的同步一节与[旧格式解码的设计](../legacy/design.md)）。

### colmv 块

运动矢量（colmv）按表面号一块。块由解码器持有：解码器建的时候按本格式的布局记下每块字节数，结束帧把某个号作为 `CurrPic` 第一次用到时经 `VideoDecoderColmvGpu` 建一块、映射一个 32 位地址并记下；参考帧的 colmv 地址由表面号表在 `BuildLibrarySurfaces` 填入（它们当当前帧时已建），结束帧不补建。同一号之后一直用这一块，换表面不重建。块随解码器释放（`DestroyVideoDecoder` 解映射并放掉已建的块）。`ColmvValid` 的"尺寸相同"判定在表面号表里，与本块的建立分开。

H.264 的块取帧编码与场编码两种布局中较大的一份（`VideoDecoder.cpp` 的 `vd_build_buffers_h264` 调 `VideoDecoderState.h` 的 `H264ColmvBlockBytes`）：帧编码一份是 `vcodec_layout`（帧编码参数为 1）的 `ColmvSize`，按压缩布局算；场编码与 MBAFF（`frame_mbs_only_flag` 为 0）时寄存器库关掉 colmv 压缩，一份是 `vcodec_layout_colmv_size(宽, 高, 16, 0)`，按场高的块布局再乘 2，比帧编码略大。建解码器时还不知道码流用哪种编码，按较大的建，做法与 HEVC 的 colmv 取三种 CTB 中最大的一份相同。两种布局都先把宽高按 64 取整，编码尺寸在解码器宽高按 64 取整的界以内时，两种编码都放得下。1920×1080 的解码器：帧编码 2,091,136 字节，场编码 2,211,840 字节，每号块取 2,211,840 字节（按 4 KiB 取整后分配，大小不变）。行缓冲、私有表与码流块不随 `frame_mbs_only_flag` 变（`vcodec_layout` 里这个参数只影响 colmv；`vcodec_layout.c` 的文件头写明行缓冲的基础系数已按 MBAFF 的需要取大），按帧编码那一份建。

三种格式的块都按建解码器时的宽高建，编码尺寸超过按 64 取整的宽高的帧在结束帧拒绝；H.264 场编码与 MBAFF 另比 colmv 字节数，作为最后的检查，见 [帧提交与同步的设计](../submit/design.md) 的"编码尺寸的界"。

## 解码表面的共享打开与生命周期

解码表面是视频格式资源（NV12）：一份分配，亮度与色度各导入一个 pipe 资源，称为平面别名。带 `D3D11_RESOURCE_MISC_SHARED` 的解码表面可以由同一适配器上的另一台设备经 `OpenSharedResource` 打开。建资源（`VideoResourceCreate`）与打开（`VideoResourceOpenShared`）都在 `VideoResource.cpp`，两条路径共用同一段挂接与同一段销毁，规则写在 `VideoResourceSlot.h`（纯逻辑，电脑上有单测，见 [testing.md](testing.md)）。

### 资源的槽先清零

运行时为每个资源句柄分配一块驱动私有区（下文称槽，结构是 `Resource`），字节数由 `CalcPrivateResourceSize` 或 `CalcPrivateOpenedResourceSize` 给出。槽交到驱动时内容未定，不保证为零。`DestroyResource` 的通用路径不分资源种类，读槽里的下列字段：

| 字段 | 非空或为真时通用路径的动作 |
|---|---|
| `so_target` | 当作流输出目标，减一次引用 |
| `views` | 当作还挂着的视图链，逐项摘除 |
| `tiled`、`tile_pool` | 走平铺资源的收尾 |
| `transfers` 的各项 | 当作未解除的映射，逐项解除 |

因此建与打开两条路径都由 `SlotAttach` 先把整个槽清零，然后才填其余字段。槽不清零时，这些字段是运行时内存里的旧内容：`so_target` 指向已释放的对象时，减引用把计数减到 -1，进程在 `pipe_reference` 的断言 `count != -1` 处中止；指向不可读的地址时为访问违例；旧内容恰好为零时没有现象。

### 引用规则

每个指针持有一次引用，增减成对：

| 路径 | 亮度别名 | 色度别名 | 说明 |
|---|---|---|---|
| 导入（`resource_from_handle`） | 1 | 1 | 建方 `wddm_owned = 1`，打开方 `wddm_owned = 0` |
| `SlotAttach` | +1，共 2 | 不变，共 1 | `Resource::video` 的 `alias[]` 接管导入回来的那一次；槽的 `resource` 指向亮度别名，另加一次 |
| 建解码输出视图、销毁视图 | 不变 | 不变 | 视图只记槽的指针与层范围 |
| 开始帧、结束帧 | 不变 | 不变 | 视频作业按 32 位地址访问分配，不经 pipe 资源 |
| 视频处理器的输入视图、输出视图 | 视图存续期间 +1 | 视图存续期间 +1 | 视图在用到的平面别名上建采样视图或记渲染目标，销毁视图时放掉 |
| 3D 上下文的拷贝与绘制 | 批次期间 +1 | 批次期间 +1 | 批次提交后放掉；`DestroyResource` 先 flush |
| `VideoResourceDestroy`（`SlotDetach`） | -1，余 1 | -1，余 0，别名销毁 | 放 `alias[]` 的每一次 |
| `DestroyResource` 的通用路径 | -1，余 0，别名销毁 | — | 放槽的 `resource`，这是亮度别名的最后一次 |

解码缓冲（带 `BIND_DECODER` 的缓冲）没有平面别名，槽的 `resource` 是一块普通缓冲，只有通用路径的一次增减。

### 两台设备各有一组对象

打开方与建方共用的只有分配本身。下列对象每台设备各有一份，互不引用：

- 槽与 `Resource::video`：打开方按 `RKG_SURF_PRIV` 的格式、宽、高、层数与绑定重算同一份布局，核对布局的总大小不超过分配大小。
- 平面别名：打开方用本设备的屏另行导入，是另一组 pipe 资源；两边的引用计数互不相关。打开方的槽不记 `hRTResource`。
- 32 位地址：`map_va` 记在各自的 `Resource::video` 里，属于各自设备的视频上下文。只读取、不解码的设备不建视频上下文，它打开的表面没有 32 位地址。
- 表面号表：`VideoResourceDestroy` 只清本设备各解码器里指向这份资源的号。

打开方的设备对这份表面没有可等待的视频作业：作业的栅栏属于建方设备的视频上下文。第二台设备读取之前，由应用在解码的设备上先读回一次，或用别的方式确认这一帧已经解完。

### 销毁次序

`DestroyResource` 对视频格式资源按下面的次序执行，两台设备相同：

1. 解除还在的映射，摘空视图链，身份没有轮换时不做别的。
2. flush 本设备 3D 上下文的批次，批次持有的别名引用在这里放掉。
3. `VideoResourceDestroy`：清本设备的表面号表；有 32 位地址时等视频上下文上已提交的最后一个作业再解映射（见上一节）；写一行别名计数；`SlotDetach` 放 `alias[]` 的引用并释放 `Resource::video`。
4. 通用路径清分配的属主记录，放槽的 `resource`。建方的最后一次放按 `hRTResource` 发 `Deallocate2`，打开方的最后一次放只解除借用，不销毁分配。

第 3 步的日志行是 `video: DestroyResource #<n>: fmt=… hAllocation=… opened=<0|1> luma-refs=<a> chroma-refs=<b>`（限次：前几次全写，之后按间隔写）。`opened = 1` 表示打开方的槽；正常值是 `luma-refs=2`，NV12 与 P010 的 `chroma-refs=1`，YUY2 与 AYUV 的 `chroma-refs=0`（没有色度别名）。

两台设备的销毁互不依赖：每一步只动本设备的槽、别名、32 位地址与表面号表。应用释放打开的纹理之后，运行时可以把 `DestroyResource` 推迟到该设备销毁时才调 [推断]。

## 一帧缓冲集合的核对

短片格式（`ConfigBitstreamRaw = 2`，能力见 [D3D11 视频能力](../caps/reference.md)）下 `SubmitBuffers*` 交来的缓冲描述按下述规则核对（`CheckH264BufferSet`）：

- 图像参数、片控制、码流各恰好一份；量化矩阵可缺，至多一份。
- 图像参数大小等于 `sizeof(DXVA_PicParams_H264)`（1040 字节），量化矩阵带上时等于 `sizeof(DXVA_Qmatrix_H264)`（224 字节）。
- 片控制大小等于 `n × sizeof(DXVA_Slice_H264_Short)`（短片表每项 10 字节）；`n` 为这一帧的片数，取不小于 1 且不大于每帧片数上限（`min(宏块数, 4096)`，公式在 `VideoCaps.h` 的 `SliceControlCap`，与建解码器时报的缓冲大小同一处）。核对通过后 `n` 交给库作片表项数。
- 码流非空。
- 其它类型（`UNKNOWN`、宏块控制、残差细节、去块控制、运动矢量、胶片颗粒、Huffman 表）一律拒绝：寄存器库只收短片格式，MB 控制与逐片长格式没有实现。原因带出类型值。

份数与大小的判定是三种格式共用的 `CheckBufferSet`（H.264 的规则 `H264BufferSetRule`）；入口按返回的原因字段名与取值写日志（`video:` 前缀，对象、字段、取值，同一原因每对象只写第一次）。

## VP9 的一帧

VP9 的解码配置是 `ConfigBitstreamRaw = 1`（能力见 [D3D11 视频能力](../caps/reference.md)）：每帧收图像参数、片控制与码流三类缓冲，没有量化矩阵。判定集中在 `VideoVp9State.h`（纯逻辑，电脑上逐值单测 `VideoVp9State_test.cpp`），建毁与提交在 `VideoVp9.cpp` 与 `VideoSubmit.cpp` 的 VP9 分支；本头不分配、不写日志，只在成功时改调用方给的表面号表与"等关键帧"状态。

### 缓冲集合与取帧

- 图像参数、片控制、码流各恰好一份。图像参数大小等于 `sizeof(DXVA_PicParams_VP9)`（208 字节），片控制大小恰是一项 `DXVA_Slice_VPx_Short`（10 字节），码流非空。
- 量化矩阵与其它类型一律拒绝：VP9 只交三类缓冲，量化矩阵是 H.264 的段。片控制多于一项（多个描述，或一个描述里装着两项以上）同样拒绝。原因带出类型值或大小。
- 取帧（`TakeFrame`）：片控制给这一帧在码流缓冲里的位置与字节数，两者之和越过缓冲、或 `wBadSliceChopping` 不是 0 时拒绝，原因带字段名与取值。通过后调用方把这段复制到作业槽码流块的偏移 0——寄存器库只收 `BSNALunitDataLocation` 为 0 的片。帧长为 0 的区间本身允许通过，由寄存器库按两个头大小拒绝。

### 表面号表

`DXVA_PicEntry_VPx` 的 `Index7Bits` 与 H.264 同一套语义：是应用给表面的号，驱动不假定它等于纹理层号。`CurrPic` 与 `ref_frame_map[8]` 都按这个号查表；`Index7Bits` 为 127（`bPicEntry` 为 `0xFF` 或 `0x7F`，两种写法同判）是无效号。

位深按码流取（`FrameBitDepth`：`BitDepthMinus8Luma + 8`，profile 0 为 8、profile 2 为 10）。输出目标是 P010 解码纹理时记入的是紧凑区的地址、行距与对齐高度，位深 10；NV12 输出只收 8 位（`OutputTargetAcceptsDepth`），10 位帧写原因拒绝。

- 记入：结束帧折算后，在 `PrepareFrame` 里记入（`RecordCurrentSurface`）：折算在
  结束帧做（公共层的 VP9 结束帧），把开始帧记下的输出视图折成亮度与这一号 colmv 块的
  32 位地址，连同资源的行距、对齐高度、位深与本帧宽高一起记到
  `CurrPic.Index7Bits` 一项。记入在表的一份副本上做，提交成功才写回。表项就是
  寄存器库要的 `VCODEC_VP9_SURFACE`，组表时原样交出。
- 换表面：同一个号再次记入时按新表面覆盖。colmv 每个号一块，覆盖时不另给新块地址就沿用原块。
- 清项：输出视图所属资源销毁或视图失效时把这号从表里去掉（`SurfaceClear`）。
- 无效的 `CurrPic` 没有号可记，记入返回 `SURFACE_RECORD_INVALID_CURRPIC`；提交路径拒绝这一帧并写原因。

### 库的 128 项表面表

`BuildLibrarySurfaces` 由表面号表与本帧图像参数构造 `VCODEC_VP9_SURFACE[128]`，每项的行距、对齐高度、位深与最近一次解码的宽高都来自记入时的资源布局：

- 表里有的号逐项填。当前帧的号在记入之后仍不在表里（本次没记或已被清）：组不出有输出地址的表，`ok` 为假并带出该号，提交路径拒绝这一帧。
- 本帧点名的号（`frame_refs[3]` 与 `ref_frame_map[8]`）里表里没有的按号升序列入 `missing`，日志层对每个号只写一次原因。其中被 `frame_refs` 引用的号另列 `missingRef`：按库的规则当无效参考，这些号在表里填当前帧的地址。只被 `ref_frame_map` 点名的号不填地址——库用它们匹配参考槽的编码宽高，不读它们的地址。

### 各块大小

`ComputeBlockSizes` 调 `vcodec_vp9_layout` 取它的出参，本头不另写算式：上下文块（缺省表加四个帧上下文）、段图两块、每帧块（差分表加计数区）与行缓冲块。布局层拒绝时码、字段名与取值原样透传，调用方写日志拒绝这一帧。算式见 [VP9 的接口](../../decode-regs/vp9/reference.md) 第 1 节。

### 等关键帧

提交失败或设备丢失后，这一段的上下文块与跨帧状态都不能沿用：帧上下文与段图跟着旧分配一起没了。作业槽核对之后的其余失败（输出目标、编码尺寸、地址、映射、取帧与库拒绝）也让这一帧没有解出，后续帧会引用它。`RecoveryWaitMarkFailed` 在这些原因之后都把解码器置成"等关键帧"（缓冲集合不成立与已在等待中的帧除外；同一入口，失败原因另写日志）。

- 等待中收到的非关键帧拒绝（`FRAME_ADMIT_NOT_KEYFRAME`，原因带 `frame_type` 的取值），这一帧不出表。
- 关键帧到来时清除等待，并要求调用方先调 `vcodec_vp9_ctx_init` 重写解码器级上下文块的缺省表、调 `vcodec_vp9_state_init` 把跨帧状态清成初值，然后才出这一帧的写表。恢复帧被寄存器库拒绝时重新置位——缺省表已重写、状态已清成初值，这一帧却没有解出来，下一帧帧间帧不能在初值状态下照收。
- 未等待时照收，不带恢复动作；恢复后的关键帧若提交再次失败，提交路径重新置位。

## HEVC 的一帧

HEVC 的解码配置是 `ConfigBitstreamRaw = 1`（短片格式，片控制是 `DXVA_Slice_HEVC_Short`；能力见 [D3D11 视频能力](../caps/reference.md)）：每帧收图像参数、量化矩阵（有缩放表时）、片控制与码流。判定集中在 `VideoHevcState.h`，本头不分配、不写日志，只在成功时改调用方给的表面号表与"等 IRAP 帧"状态。

### 缓冲集合

- 图像参数恰好一份，大小等于 `sizeof(DXVA_PicParams_HEVC)`（232 字节）；按范围扩展的大小（`DXVA_PicParams_HEVC_RangeExt`）交来时拒绝，并标出"范围扩展不支持"（`FrameBufferCheck::rangeExt`）。提交缓冲阶段图像参数的落点按范围扩展的大小留位，这一类原因因此在结束帧写出，不在提交缓冲时笼统地按容量拒绝。
- 量化矩阵 0 或 1 份，带上时等于 `sizeof(DXVA_Qmatrix_HEVC)`（1000 字节）。
- 片控制大小等于 `n × 10`，`1 ≤ n ≤ min(600, CTB 数)`（`VideoCaps.h` 的 `HevcSliceControlCap`，CTB 按 16 × 16 计）。
- 码流一份、非空；其它类型拒绝。规则是 `HevcBufferSetRule`，判定是共用的 `CheckBufferSet`。

### 片的复制计划

DXVA 只规定每个片段在码流缓冲里的位置（`BSNALunitDataLocation`）与字节数（`SliceBytesInBuffer`），片段之间、首个片段之前可以有别的字节；寄存器库要求片段从偏移 0 起首尾相接、覆盖整个码流长度，片外没有字节（硬件从码流起点自己按起始码解析）。`PlanSliceCopy` 按片表定计划：

- 每个片段 `wBadSliceChopping` 须为 0（1～3 表示片段不完整，拒绝，带出取值）；字节数非 0、位置加字节数不越出码流；位置不小于前一片段的终点（乱序或重叠拒绝，带出那一项与位置）。
- 通过后片段 i 的新位置是前面各片段字节数之和，片段内的字节原样保留（起始码三字节或四字节、末尾的零都不动），只去掉片段之外的字节。新片表交给库。
- `ApplySliceCopy` 按计划就地前移（新位置不大于原位置，依次 `memmove`）。片表本来就首尾相接时（探针与按 SDK 交来的应用）计划不搬一个字节，码流与直接提交 `-hevc` 的完全相同。

### 表面号表

`DXVA_PicEntry_HEVC` 的 `Index7Bits` 与 H.264 同一套语义；`CurrPic` 与 `RefPicList[15]` 都按这个号查表，`Index7Bits` 为 127（`bPicEntry` 为 `0xFF` 或 `0x7F`）是无效号。

- 记入（`RecordCurrentSurface`）：把输出目标（亮度与这一号 colmv 块的 32 位地址、行距、对齐高度）与码流位深记到 `CurrPic` 一项，连同本帧的编码尺寸（`PicWidthInMinCbsY × MinCbSizeY` 与高）；已提交清零。P010 目标记的是紧凑区。记入在副本上做，提交成功才写回并记已提交（`SurfaceMarkCommitted`）。
- 组表（`BuildLibrarySurfaces`）：表里有的号逐项交出 `VCODEC_HEVC_SURFACE`；`ColmvValid` 现算：该号最近一次解码已提交、有 colmv 块、编码尺寸与本帧相同。当前帧的号不在表里拒绝。`RefPicList` 里有效而表里没有的号列入 `missing`（写一次日志），表里这些项留空：寄存器库把缺失或 `ColmvValid` 为 0 的参考换成错误参考（POC 最近的可用参考，没有时是当前帧），在出参 `MissingRefs` 里报出。

### 位深与输出目标

位深取码流的 `bit_depth_luma_minus8 + 8`，与交给库的相同。10 位码流要 P010 解码纹理（紧凑区）；输出目标是 NV12 时拒绝（`FRAME_PREPARE_BIT_DEPTH`，带 `bit_depth_luma_minus8` 的取值）。Main10 解码器收到 8 位码流时紧凑区按 NV12 写，位深 8，转换按 8 位源拆包。

### 等 IRAP 帧

作业槽核对之后的任何失败（提交失败、设备丢失，以及输出目标、编码尺寸、地址、映射、组库输入与库拒绝；缓冲集合不成立与已在等待中的帧除外）之后，失败那一帧的表面没有解出来，引用它的后续帧会解错。`RecoveryWaitMarkFailed` 置位之后非 IRAP 帧拒绝（原因带 `IrapPicFlag` 的取值）；`IrapPicFlag` 为 1 的帧（IDR、CRA、BLA）到来时清除等待。HEVC 没有跨帧的库状态，恢复不需要别的动作；恢复帧被库拒绝时重新置位。

恢复帧是 CRA 或 BLA（`IrapPicFlag` 为 1、`IdrPicFlag` 为 0）时，它的前导图像不解：按解码次序在它之后、POC 在它之前的图像里，RASL 引用恢复点之前没有解出的图像，RADL 无法从 DXVA 的入参与 RASL 区分（DXVA 不带 `nal_unit_type` 与 `NoRaslOutputFlag`）。`VideoHevcState.h` 的 `LeadingSkip` 照 MPP 的出错处理分支记下恢复帧的 `CurrPicOrderCntVal`，此后 POC 小于它的非 IRAP 图像写原因拒绝（字段 `CurrPicOrderCntVal`，另写恢复帧的 POC 与已跳过的图像数），不再置等待；第一个 POC 大于它的图像或下一个 IDR 结束这一段 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_flow.c:1085-1107]。恢复帧是 IDR 时没有前导图像要跳过。组库输入在等待判定之后的步骤失败时，等待恢复成判定之前的状态。

### 组库输入

`PrepareHevcFrame` 依次做：缓冲集合 → 码流不超过作业槽码流块 → 等 IRAP 帧 → 位深与输出目标 → 片的复制计划 → 表面号表记入与组表；全部通过后才前移片段，填 `VCODEC_HEVC_BUILD_IN`（预留区两项 0，超时阈值 0 按像素数分档）。任一步不通过时码流块、表与等待状态都不改，出参带字段名与取值。
## AV1 的一帧

AV1 的解码配置是 `ConfigBitstreamRaw = 1`：每帧收图像参数、tile 控制与码流三类缓冲。判定集中在 `VideoAv1State.h`，建毁在解码器公共层（`src/rockchip/vcore/vcore_decode.cpp`），结束帧在 `src/rockchip/vcore/vcore_decode_av1.cpp`；本头不分配、不写日志。

### 缓冲集合

- 图像参数一份、912 字节（`DXVA_PicParams_AV1`）；tile 控制一份，大小是 n × 16 字节（`DXVA_Tile_AV1`），n 取 1～128；码流一份且非空。量化矩阵拒绝；其它类型在提交缓冲阶段已按类型拒绝。规则是 `Av1BufferSetRule`，判定与写日志的取值是各格式共用的 `CheckFrameBuffersFor`；原因的字段名取公共短词（`pictureParameters.count`、`pictureParameters.size`、`quantMatrix`（取值是类型 5）、`sliceControl.count`、`sliceControl.size`、`sliceControl.sliceCount`、`bitstream.count`、`bitstream.size`）。
- tile 数是否等于 `tiles.cols × tiles.rows`、tile 是否越出码流、重叠或乱序由寄存器库核对。tile 表的 `DataOffset` 相对码流缓冲的起点（应用交来的那一段复制到作业槽码流块的偏移 0）。

### 帧的取舍与纹理号

- `bitdepth` 与输出纹理的格式相符：NV12 纹理收 8 位码流，P010 纹理收 10 位码流（`CheckFrame(图像参数, 输出格式)`）。不符时写 `field=bitdepth value=<位深> outputFormat=<格式> … (av1: 8-bit streams go to NV12 and 10-bit streams to P010)` 拒绝；应用按码流的位深选输出格式，位深变化要重建解码器。profile、单色、子采样与 12 位由寄存器库核对。
- 输出表面的布局（`OutputLayoutFor`）：后处理器写纹理自己的两个平面（P010 解码纹理的紧凑区不用），行距取表面的行距，须是 16 的倍数且不小于亮度一行的字节数（NV12 为宽、P010 为宽 × 2）；对齐高度须是 8 的倍数且不小于 align(帧高, 8)。
- `CurrPicTextureIndex` 与 `RefFrameMapTextureIndex[8]` 是应用给的纹理号（0～127，`0xFF` 无效），与 H.264 的表面号同一套语义：驱动不假定它等于纹理层号。当前帧的号不在 0～127 时拒绝。
- 表面表按纹理号存内部参考；输出视图或资源销毁时不清这张表：内部参考属于解码器，下一帧引用这个号时读到的仍是它上一次解出的内容。

### CDF 的源

primary ref 那一帧的纹理号：`primary_ref_frame` 为 7 或越界、`frame_refs[primary_ref_frame].Index` 不在 0～7、该槽的纹理号不在 0～127、该号的表面无效（没提交过或已作废）时用默认表（`vcodec_av1_cdf_prepare` 的源为空，按 `base_qindex` 选档）。规则与寄存器库出参的 `PrimaryRefTexture`、`DefaultCdf` 相同，单测按真实码流逐帧核对。

### 在途作业

一个 AV1 解码器同一时刻只有一个在途作业：CDF 输出表要在作业完成之后才能取回，全局运动、tile 信息、颗粒缓冲与 CDF 输入表由 CPU 每帧写。结束帧开头先看作业上下文的栅栏，上一个作业未完成时 CPU 等它，再用 `vcodec_av1_cdf_finish` 把输出表取回到它的纹理号的副本，然后才组这一帧。取回用提交时存下的图像参数与源 CDF 的快照：源纹理号可能在这期间被后面的帧改写。

### 组库输入

组装是公共层的纯函数 `PrepareAv1Build`（`VideoAv1State.h`），入参与 D3D 无关，公共层的 AV1 结束帧调它（D3D11 与 D3D9 同一处）。

- 纯函数收两组入参：本帧图像参数的引用（调用方先复制成本帧的局部副本）、tile 表与 tile 数、128 项表面表，以及一份与 D3D 无关的地址记录 `BuildResources`（码流块的 32 位地址、CPU 指针、本帧字节数与容量；解码器级块的两个地址；CDF 输入表与输出表的地址；输出目标的亮度地址、行距、对齐高度与后处理器格式）。出参 `FrameBuild` 是库的输入 `VCODEC_AV1_BUILD_IN` 加这一帧的写表（`RKG_VID_SUB_PRIV`）。
- 填进库输入的：`Pp` 与 `Tiles` 指向调用方的图像参数与 tile 表，`TileCount` 是缓冲集合核对带出的 tile 数，`Surfaces` 指向表面表（内部参考的三个地址与 CDF 副本指针随它进库，胶片颗粒等每帧状态都在图像参数里），其余是码流、解码器级块、两张 CDF 表与输出目标的地址。写表清零后交给 `Priv`，预留区两项写 0（用户态读不到预留区），超时阈值 0（按像素数分档）。
- 设备侧在公共层的 AV1 结束帧：内部参考表面与 CDF 副本的建（首次用作当前帧时建，地址写进表面表的这一项）、码流与解码器级块的映射、`vcodec_av1_cdf_prepare` 把源副本组装进每作业块的 CDF 输入表、作业上下文上的提交、作业上下文 → 主上下文的栅栏接力（公共层的接力接点 `VideoCoreOps::chain_fence`，D3D 一侧的实现是 `VideoCoreChainFence`）。判定的次序不变：缓冲集合、帧的取舍、在途作业取回、等关键帧、输出布局、参考面、地址上界，全部通过之后才组装。

### 等关键帧

缓冲集合核对通过之后的任何失败（位深与纹理号的取舍、取回 CDF、输出布局、参考面、地址、映射、库拒绝与跨帧推导、提交、接力与等待；已在等待中的帧除外）之后，各纹理号的参考与 CDF 副本不再可信，解码器置"等关键帧"：此后非关键帧写 `field=frame_type` 的取值拒绝；`frame_type` = KEY 的帧（显示与否都算）刷新全部 8 个参考槽，是恢复点：清除等待，把表面表各项的 `Valid` 清 0（地址与 CDF 副本保留），再出这一帧的写表。intra-only 与 switch 帧不刷新全部槽，不算恢复点。恢复帧失败时同样重新置位。

## 单测

`VideoDecoderState_test.cpp` 登记在 `src/rockchip/vcore/meson.build` 的 `d3d10umd_video_decoder_state`（只在 x64 host 上运行）。真实输入取 `src/rockchip/vcodec/vcodec_h264_vectors_data.h` 的四段 MF 向量与两种 I_PCM：逐帧的图像参数、表面地址与片数原样输入记入、组表与缓冲核对，逐值核对当前帧与参考的地址、`FieldCoded`、`ColmvValid`、缺项数与片数。边界逐值覆盖表面号 0、1、126、127 与 `bPicEntry = 0xFF`、同号换表面、清项、两种纹理组织、被引用的缺项、作业槽四槽都忙与栅栏值 0 / 1 / `UINT64_MAX`、缓冲集合的份数与大小、其它类型 0 与 1 ～ 10。码流块里片数据的改排（直接调用与系统 H.264 解码器两种排法各一组）见 [testing.md](testing.md)。

`VideoHevcState_test.cpp` 登记在 `src/rockchip/vcore/meson.build` 的 `d3d10umd_video_hevc_state`（只在 x64 host 上运行；HEVC 的布局、CABAC、SPS/PPS、缩放表、片头、参考集、参考与入口的整组源码在寄存器库里，测试程序按 `idep_rkvcodec` 链接）。真实输入取 `src/rockchip/vcodec/vcodec_hevc_vectors_data.h` 的三段（本机两家硬件编码器出的 `hevc-main-320x240`、`hevc-main-1280x720`、`hevc-main10-320x240`，22 帧，含每帧两片与 10 位）：逐帧的图像参数与片控制原样输入编码尺寸、位深、缓冲集合与复制计划；结束帧组库输入（`PrepareHevcFrame`）用数据文件的假地址逐帧出表，写表、私有表三段与库的出参与数据文件逐字节相同，片段之间插入字节再重放一遍（计划前移后结果相同）。边界逐值覆盖 `CurrPic.bPicEntry` 为 `0xFF` 与 `0x7F`、`RefPicList` 的 `0xFF` 与 `0x7F`、保留字段与反馈号取非 0、`wBadSliceChopping` 0～3、片控制 0、1、2、600 与 601 项、片段有空隙与重叠、范围扩展的图像参数、`IrapPicFlag`/`IdrPicFlag`/`IntraPicFlag` 的组合、64×64 到 8192×4352 与超上限一档的块大小，以及"等 IRAP 帧"与组输入失败时状态不变。

`VideoVp9State_test.cpp` 登记在 `src/rockchip/vcore/meson.build` 的 `d3d10umd_video_vp9_state`（同样只在 x64 host 上运行；布局、概率表、压缩头、差分表、跨帧状态与写表入口的整组源码在寄存器库里，测试程序按 `idep_rkvcodec` 链接：各块大小调 `vcodec_vp9_layout`，结束帧组出的库输入还要调 `vcodec_vp9_build` 逐字节核对）。真实输入取 `src/rockchip/vcodec/vcodec_vp9_vectors_data.h` 的三段一致性码流：逐帧的图像参数与片控制原样输入取帧、记入与组表，当前帧核对地址与布局（行距、对齐高度、位深与宽高），参考只核对 `YAddress` 与 `ColmvAddress` 两种地址，四类块的大小与数据文件的常数逐项相同；结束帧组库输入（`PrepareFrame`）用同一份向量与假地址逐帧出表，写表与差分表与数据文件逐字节相同（54 帧）。边界逐值覆盖 `CurrPic.bPicEntry = 0xFF`、`ref_frame_map` 与 `frame_refs` 的无效号 127、保留字段与反馈号取 0 与非 0、`pred_probs` 全 255、`wBadSliceChopping` 0 ～ 3、片控制 0 ～ 2 项、位置 0 与非 0、64×64 与 8192×4352 等尺寸手算例、布局层七种拒绝（`SIZE_MIN`、`SIZE_MAX`、`BIT_DEPTH`、`STRIDE`、`STRIDE_SMALL`、`HEIGHT_ALIGN`、`HEIGHT_SMALL`）、缓冲集合的三种缺份数与量化矩阵、取帧越界，以及"等关键帧"与提交失败收尾的状态迁移。profile 2 另核：10 位一段逐帧位深为 10，按 D3D11 一侧的布局计算出的 P010 紧凑区（行距 256、对齐高度 128、色度紧接亮度）与数据文件的输出布局相同，NV12 输出收 10 位帧拒绝。

`VideoAv1State_test.cpp` 登记在 `src/rockchip/vcore/meson.build` 的 `d3d10umd_video_av1_state`（只在 x64 host 上运行，只用头里的内联函数）。真实输入取 `src/rockchip/vcodec/vcodec_av1_vectors_data.h` 的八段 libaom 码流：逐帧的图像参数与 tile 数原样输入缓冲集合核对（全部通过、tile 数原样带出）与帧的取舍（每帧按位深选的输出格式通过：8 位六段 NV12、10 位两段 P010；换成另一种输出格式按位深拒绝）；按提交次序推进一张表面表，每帧的 CDF 源纹理号与库的出参 `PrimaryRefTexture`、`DefaultCdf` 逐帧相同；真实的关键帧、帧间帧与带帧内块复制的关键帧核对等关键帧的迁移。未定取值按 SDK 逐个输入：`primary_ref_frame` 7 与 `0xFF`、槽号 8 与 `0xFF`、纹理号 `0xFF` 与无效的 127、`CurrPicTextureIndex` `0xFF` 与 128、`bitdepth` 0 与 12、`frame_type` 2 与 3；另有缓冲集合的每类拒绝（按共用的规则核对，原因与取值同其余格式）、在途作业的四种情形（没有、已完成、未完成、栅栏饱和）、tile 列数上限、NV12 与 P010 输出表面的布局（八段各按两种格式的解码表面布局核一遍）与六种拒绝（格式、行距非 16 的倍数、行距小于亮度一行、对齐高度非 8 的倍数、对齐高度不足）。结束帧的组库输入（`PrepareAv1Build`）用数据文件的假地址逐帧组一遍，与 D3D11 一侧由同一组常数组出的库输入逐字节相同（8 位与 10 位、关键帧与帧间帧、胶片颗粒各段在内；结构先填非 0，清不干净的字节会查出来），写表清零、表面表的三个地址与 CDF 副本指针原样进库，tile 数按 tile 表带出（1 项、3 项与 128 项上限）。
