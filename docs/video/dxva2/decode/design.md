# 解码设备与帧的设计

D3D9 的 DXVA2 解码：设备函数表里 `pfnCreateDecodeDevice` 起的 7 个成员由 `D3D9VideoDecode.cpp` 实现。能力（报哪些 profile、输出格式、压缩缓冲与配置）见[解码能力与格式](reference.md)，本文写设备与一帧的建立、拆除、状态与拒绝原因。

## 概述

运行时的调用次序由 `IDirectXVideoDecoder` 与 `IDirectXVideoDecoderService` 折到 DDI 上，驱动侧只有下面这几项可用：

| 应用层的调用 | DDI 入口 | 本文的处置 |
|---|---|---|
| `CreateVideoDecoder`（`IDirectXVideoDecoderService`） | `CreateDecodeDevice` | 核对入参，建节点上下文、解码设备的块 |
| `IDirectXVideoDecoder::BeginFrame` | `SetDecodeRenderTarget` 之后 `DecodeBeginFrame` | 记目标、选作业槽、开帧 |
| `IDirectXVideoDecoder::Execute` | `DecodeExecute` | 核对帧与缓冲数组、换算缓冲类型、逐条受理、拷进本帧状态并记账 |
| `IDirectXVideoDecoder::EndFrame` | `DecodeEndFrame` | 组库输入、提交、记目标表面的视频栅栏 |
| `IDirectXVideoDecoder::Release` | `DestroyDecodeDevice` | 等最后一个作业、放块、节点计数减一 |
| 扩展模式 | `DecodeExtensionExecute` | 不支持 |

`SetDecodeRenderTarget` 属于 `BeginFrame` 一侧，一次解码会话里每个目标表面各设一次；运行时的做法是先设目标再进入帧 [推断]。依据：`decoding-video.md` 写"设目标只能发生在开始帧与结束帧之外"。`Execute` 与 `EndFrame` 的对应关系没有原文，按[解码能力与格式](reference.md)列的各篇入口次序推出 [推断]。

## 解码设备的建立

`D3D9CreateDecodeDevice` 的步骤与拒绝原因：

1. `pGuid` 或 `pConfig` 为空：写字段名，回 `E_INVALIDARG`。
2. `GUID` 不在公共层的 profile 表（`VideoCaps.h` 的 `FindProfile`）里：写 GUID 的第一个分量，回 `E_INVALIDARG`。受理的是 H.264（`DXVA2_ModeH264_E`）、HEVC Main 与 Main10、VP9 profile 0 与 2、AV1 Main 与 VDPU121 的六种旧格式（旧格式的接线见本文"旧格式的接入"一节），与报出的 GUID 同一张表。JPEG 的六个 profile（MJPEG 与 JPEG 的 420、422、444）不在 D3D9 一侧报出：DXVA2 的缓冲类型止于胶片颗粒（`DXVA2_FilmGrainBuffer` = 8），D3DDDIFMT 的压缩缓冲止于 `D3DDDIFMT_FILMGRAINBUFFER`（158），没有霍夫曼表的缓冲格式，`dxva2api.h` 里也没有 MJPEG 与 JPEG 的 GUID——JPEG 的码流交不进 DXVA2 的解码器，建解码设备时按 `d3d9-unsupported` 拒绝。JPEG 的解码只经 D3D11 的六个 profile。
   表里有、但本适配器没有报出的 profile（节点不可用、开关关等）不建：计划取解码组回答 GUID 的同一份读数与判定（`D3D9VideoCapsAcquire` 的读数交 `D3D9VideoProfilePlanOf`，两个函数都在 `D3D9VideoCaps.cpp`，由它经 `VideoStateFromE08` 与 `BuildProfilePlan` 计算；汇总行与解码组的回答也取这个函数，判定只有一处），与 D3D11 一侧 `CreateVideoDecoder` 查报出表的做法相同。拒绝时写一行 `video: CreateDecodeDevice REJECT object=decode device guid=0x<第一个分量> field=pGuid value=<编码格式名> reason=not-reported status=<该行的状态短词> -> E_INVALIDARG`，状态短词与汇总行的相同（`lib-not-ready`、`node-unavailable`、`switch-off` 等），同一原因只写第一次。这一查排在尺寸等核对之前：没有报出的 profile 的尺寸与配置没有意义。
3. 尺寸：`DecoderSizeSupportedFor` 按该 profile 的编码格式判界（H.264 64～16384 且宽高为偶数，HEVC 与 VP9 宽 64～8192、高 64～4352，AV1 宽 64～4096、高 64～2304，VDPU121 的六种旧格式宽高 48～1920 × 48～1088）。拒绝时写 `SampleWidth`、`SampleHeight` 与该格式的界。
4. 格式：`VideoDesc.Format` 必须是该 profile 报出的解码目标（`D3D9VideoCaps.h` 的 `DecodeTargetDxgiOf` 与公共层 `ProfileAcceptsOutput`）。解码目标只有 NV12 与 P010 两种，DXGI 编号 103 与 104，D3D9 的 `D3DDDIFMT` 取值为 `0x3231564E` 与 `0x30313050`（对照表见[解码能力与格式](reference.md)）；8 位 profile 只收 NV12、HEVC Main10 与 VP9 profile 2 只收 P010、AV1 Main 两种都收。拒绝时写收到的格式值与两个格式的 `D3DDDIFMT` 取值（同一单位）。
5. 保护级别：`VideoDesc.UABProtectionLevel` 非零表示要受保护的内容，本驱动不解密，拒绝并写取值。
6. 配置：运行时的 `DXVADDI_CONFIGPICTUREDECODE` 与能力表报出的配置逐项比较（判定在 `D3D9VideoState.h` 的 `DecodeConfigFirstDiff`）：三个加密 GUID 必须都是 `DXVA_NoEncrypt`，`ConfigBitstreamRaw` 必须与 profile 相符（H.264 为 2，其余九种格式为 1），其余十一项与两个 `USHORT` 必须为 0。拒绝时写第一个不同的字段名与该字段的取值：字段是三个加密 GUID 之一时写收到的 GUID 的第一个分量（与 `pGuid` 的写法同形，应取值是 `DXVA_NoEncrypt`），其余字段写两侧的 `ConfigBitstreamRaw`。

核对次序固定为 GUID（含是否报出）→ 尺寸 → 格式 → 保护级别 → 配置，取第一个不成立的：GUID 不受理时后面几项的取值没有意义。每类拒绝各写一行，同一类只写第一次。

通过之后按视频单元取（必要时建）本设备的两份节点上下文：

- 主上下文按格式取（`VideoCaps.h` 的 `CodecHomeUnit`）：VDPU121 的六种旧格式取本单元（VDPU121）的上下文，主上下文与作业上下文是同一个对象，映射、作业槽环与输出栅栏都在同一处，不要求 VDPU381 的节点；其余格式的主上下文在 VDPU381 单元：32 位映射、作业槽环与输出栅栏都按它。作业上下文在该格式所在的单元（`VideoCaps.h` 的 `CodecUnit`）：H.264、HEVC 与 VP9 在 VDPU381，作业上下文就是主上下文；AV1 在 VDPU981。单元与节点序由 `D3D9VideoState.h` 的 `DecodeNodesOf` 给出，`DecodeNodesAcquireFor` 先取主上下文、再取作业上下文（旧格式两份是同一个，只取一次）。AV1 的作业接力到主上下文的栅栏上，输出与 3D 一侧的等待都记在主上下文上，与 D3D11 一侧同一做法；只建 AV1 解码设备的程序因此也有接力，不在应用线程上持锁 CPU 等待。
- 节点序取自打开适配器时查到的节点映射（D3D9 的视频能力读数 `D3D9VideoCaps` 按单元存的 `node_ordinal`，判定与汇总行见[解码能力与格式](reference.md)的"节点映射"）。建解码设备时经 `D3D9VideoCapsOfDevice` 取回这份读数，键是建本设备的那台适配器的运行时句柄与 LUID（建设备时从适配器对象拷进设备对象）：程序先查过解码 GUID 时取回的是已读的那一份；没有查过时现读一次，同样只取 LUID 相同的那一台本驱动适配器，多台本驱动的适配器时读数与开关取自建设备的那一台。只有打开适配器时没读到 LUID，才按本驱动在枚举中的第一台渲染侧读。视频处理设备与 DXVA-HD 处理器取读数（RGA3 开关与节点）走同一个入口。节点序不再写死：AV1 关、编码开时编码节点前移到 2，VDPU981 没有节点。
- 节点映射里没有所需单元（节点序为 0，或没有查到节点映射）时不建上下文，建解码设备回 `E_FAIL`，写一行 `video: CreateDecodeDevice REJECT object=decode device field=<单元名> value=0 (the node map has no node for unit <单元号>; …)`，与 D3D11 一侧建解码器的拒绝行同一口径；缺不同单元是不同原因，按单元号各写第一次。能力一侧在同样的映射下不报这个 profile，程序正常不会走到这里。
- 上下文经公共层的 `VideoNodeCtxCreate(dev, 节点序, 单元号, ctx)` 建（`VideoCore.h` 是薄包装，实现在 kmod 的 `src/panfrost/lib/kmod/pan_wddm_kmod_video_core.c`）：kmod 上下文、64 KiB 命令缓冲与一条视频监视栅栏，kmod 设备由屏取（`panfrost_wddm_video_kmod_dev`）；内核只受理单元号与该节点的单元一致的上下文。
- 节点表按单元存（下标 = 单元号 - 1，五项），与 D3D11 一侧的 `VideoDevice::unit_ctx` 分开存（两侧的设备结构不同），取法与日志口径相同。一台 D3D9 设备每个单元至多一份上下文，上下文随设备，与 D3D11 一侧的 `VideoDecoderCtx` 同一语义：解码器自己的缓冲随解码器（建解码设备时建，拆除时逆序放）。`refs` 记这个单元上还挂着的解码设备数，只作记账与日志：本单元第一个解码设备建上下文，上下文留到设备销毁（`D3D9VideoDecodeDestroyDevice`）。
- 无法创建：kmod 设备为空（非 CSF 或没有视频单元）或公共层建上下文失败，回 `E_FAIL`，原因已写（公共层的行带节点序与单元号）。
- 建成的一行 `video: CreateDecodeDevice ok … node=<n>` 的 `n` 是作业上下文的节点序。

下文的"节点 1""节点 2"指 VDPU381 与 VDPU981 两个单元的上下文（主上下文与 AV1 的作业上下文）；开发板现行设置（`VideoAv1` = 1、`VideoEnc` = 1）下二者的节点序就是 1 与 2。

7. 解码设备的块：按编码格式建解码器级缓冲。H.264 的块是行缓冲一块、四个作业槽各一块码流与一份私有表、每个表面号一块 colmv 块（首次用作当前帧时建）。块大小取寄存器库的 `vcodec_layout`（行距按 16 取整，行缓冲、码流块与私有表按帧编码那一份；每号 colmv 取帧编码与场编码两种布局中较大的一份，原因见[解码器状态的设计](../../d3d11-video/decoder/design.md)的"表面号"与 `H264ColmvBlockBytes` 的注释），私有表首写 `vcodec_h264_priv_init`（CABAC 表，作业期不变）。块由解码器公共层建（`src/rockchip/vcore/vcore_decode.h` 的 `VideoCoreDecBuild`，D3D11 一侧同一份），经建块接点（`VideoCoreOps::block_alloc`，D3D 一侧的实现是 `VideoCoreAllocAndMap`）在节点 1 的分页队列上映射到视频单元一侧的 32 位地址（AV1 的块同样按节点 1 映射）。任一步失败逆序退掉已建的部分、回 `E_FAIL`，原因写块名、槽号、字节数与库的原因码。HEVC 与 VP9 的块见本文的"HEVC 与 VP9"一节，AV1 的块见"AV1 与 10 位输出"一节。

建成的解码设备是 `D3D9_OBJECT_DECODE_DEVICE` 对象，私有区（`D3D9DecodeDevice`）记设备指针、编码格式、主上下文与作业上下文在节点表的下标、样本宽高、解码目标格式、帧是否打开、结束帧计数、解码目标（资源句柄与子资源号）、解码器公共层的对象（块、作业槽、表面号表与各格式的跨帧状态）、本帧的片表副本（容量按每帧片数上限；旧格式的 MPEG 系 544、VP8 恰 1，不随幅面变）、本帧的作业槽与各格式的图像参数、量化矩阵的副本（旧格式三种图像参数各一份，量化矩阵 MPEG 系与 MPEG-4 共用一份）。句柄经 `data->hDecode` 交回运行时。

## 解码设备的拆除

`D3D9DestroyDecodeDevice`：经公共层的 `VideoCoreDecDestroy` 先在 CPU 上等本解码设备作业槽环里最后一个作业（`pan_wddm_kmod_video_wait_fence` 无限上限；AV1 另等节点 2 上的在途作业），再放解码器级缓冲（逆序、解映射并放 BO），然后放片表与对象。等待失败且不是设备丢失时块的 32 位地址不释放（地址随分配销毁由系统收回），失败写一行原因。然后作业上下文与主上下文所在单元的 `refs` 各减一（H.264、HEVC、VP9 两者是同一个单元，只减一次）。上下文不在这里拆（随设备，与 D3D11 一侧 `VideoDecoderCtx` 同一语义），拆除见下一段。

`DestroyDevice` 在拆 pipe 之前调 `D3D9VideoDecodeDestroyDevice` 拆掉本设备的节点上下文：按单元号从大到小，各单元的作业上下文先拆，VDPU381 的主上下文最后拆（32 位映射在主上下文的分页队列上），与 D3D11 一侧 `VideoDecoderDestroyDeviceContext` 相同；每份上下文的各步次序为监视栅栏、命令缓冲、上下文（`VideoNodeCtxDestroy` 各步尽力清理、失败各写一行）。`refs` 归零是正常路径（运行时先拆完解码设备），不写日志；还有引用时写一行原因，带节点序、单元号与引用数。上下文只用 kmod 传输表与栅栏、不经 pipe，销毁次序因此放在拆 pipe 之前。

## 解码目标的销毁

`D3D9DestroyResource` 在交还分配之前对视频格式资源调 `D3D9VideoResourceDestroy`，与 D3D11 一侧 `VideoResourceDestroy` 先 `VideoSubmitSurfaceClear`、再 `VideoDecoderSurfaceUnmap` 的次序相同。只有解码目标会被设为目标、映射到 32 位地址，别的用途直接返回。实现在 `D3D9VideoDecode.cpp` 的 `D3D9VideoDecodeSurfaceDestroy`：

1. 沿本设备各节点上的解码设备链：`SetDecodeRenderTarget` 记着这块资源的清掉；映射过时，H.264、HEVC、VP9 的表面号表里亮度地址等于某层亮度起点的项清掉（公共层的 `VideoCoreDecSurfaceClearLuma`；P010 目标按紧凑区与平面两种起点各清一次）。地址按 `D3D9VideoState.h` 的 `DecodeSurfaceLumaAt`（32 位映射 + 层距 × 层号 + 层内偏移）算，结束帧取地址用的是同一函数，两处的地址因此逐项相等；否则后续帧会把已释放的地址当参考。旧格式（VDPU121）的表项存的是按表面号的原生缓冲地址，按亮度地址清不到：每层另按号清（公共层的 `VideoCoreDecLegacyForget`，子资源号即 DXVA 表面号；对非旧格式解码器是空操作）。AV1 的表面表只记驱动自己的内部参考面，不涉及应用的表面。
2. 映射过时，在 CPU 上等各节点已提交的最后一个作业（本表面还可能是之后某个作业的参考帧，视频上下文按提交次序执行，等到最高的已提交值即可），再在映射所在的节点上 `pan_wddm_kmod_video_unmap`。等待回设备丢失时仍然解映射；其它失败不解映射，地址留到分配销毁时由系统收回。两种都写一行原因。
3. 节点上下文已拆（设备销毁之后才放资源）时不解映射，写一行原因。

## 一帧的状态

解码设备上只有两个与帧有关的状态：帧是否打开（`frame_open`）与解码目标（`target`、`target_sub`）。

`SetDecodeRenderTarget` 核对五件事：`hDecode` 是本设备建的解码设备（与另三个帧入口同一第一项）、资源句柄非空、资源是设有 `DecodeRenderTarget` 位的视频格式资源（NV12 或 P010，判定在 `D3D9Video.h` 的 `D3D9VideoResourceIsDecodeTarget`）、子资源号小于该资源的层数、这一调用不在帧内。通过后记下资源句柄与子资源号；子资源号是解码目标表面数组的层号，即本帧写进的那一层。H.264、HEVC 与 VP9 的表面号取图像参数的 `CurrPic.Index7Bits`（见下一节"结束帧"第 4 步），AV1 的纹理号也按图像参数取（见"AV1 与 10 位输出"一节）。

`DecodeBeginFrame` 核对三件事，取第一个不成立的：

- 解码设备句柄是本设备建的（不是别的对象、不是别的设备的设备）；
- `pPVPSetKey` 为空。它非空表示运行时要求加密传输（受保护内容），本驱动不解密。运行时的约定是同一个密钥继续使用时传 NULL [网页: decoding-video.md 的 DecodeBeginFrame 一段]；非空只出现在真要加密的程序里。
- 上一帧已结束。上一帧未结束时又来 `BeginFrame`，说明调用次序坏了，不覆盖上一帧的记账。

`DecodeBeginFrame` 通过之后选作业槽：先按视频栅栏的当前值回收已完成的槽，四槽都忙时 CPU 等最早完成的那一槽（那一槽的上一帧还在被视频单元读，写码流之前必须等到），然后清本帧的状态（缓冲记账、图像参数、量化矩阵、码流字节数）。选槽与等待的做法与 D3D11 一侧的开始帧相同（`JobSlotRetire`、`JobSlotSelect`）。

`DecodeExecute` 与 `DecodeEndFrame` 的核对、换算、拷贝与提交见下一节。

帧内的拒绝与设备级拒绝分开限频：设备级按核对项各记一次，帧级按原因各记一次。

## 执行与提交

一帧的数据分两次进来：`DecodeExecute` 交压缩缓冲里的数据，`DecodeEndFrame` 交"这一帧解完了"。驱动把前者拷进自己的块，到后者才组库输入并提交。

### 压缩缓冲的锁

压缩缓冲只有一块驱动的 CPU 后备存储：建成 宽 W × 高 1 的表面（W 即字节数，见[解码能力与格式](reference.md) 第 4 节），程序 `Lock` 写入、`Unlock` 交还，`DecodeExecute` 从同一块后备按缓冲描述读。`Lock` 的实现在 `D3D9VideoResource.cpp` 的 `VideoCompressedBufferLock`，区间口径在 `D3D9VideoState.h` 的 `CompressedLockSpanOf`：

- 起点：后备存储加 `Range.Offset`。`Range` 不给时整块；给了从 `Offset` 起、长 `Size`，`Size` 为 0 表示到后备末尾；越过后备回 `E_INVALIDARG`，写一次原因（偏移、长度与后备字节数）。
- 行距与层距：`Pitch` 与 `SlicePitch` 都回本次锁出的字节数——整块锁是后备的字节数，区间锁是区间长度。出参字段是 `D3DDDIARG_LOCK` 的 `pSurfData`、`Pitch`（"pitch of memory"）与 `SlicePitch` [SDK: um/d3dumddi.h:558-564]。DXVA2 运行时按"行距 × 表面高"得 `GetBuffer` 的可读写长度（取大小的来源本机没有原文，[推断]），压缩缓冲的表面高是 1，行距即锁出的字节数；区间锁不能越过区间报出后备的长度。开发板实测：行距按 0 回时，208 字节的 VP9 图像参数缓冲整块锁成功（`offset=0 size=208`）而 `GetBuffer` 仍回 0 字节，探针报 `a decoder buffer is unavailable or too small`；行距回锁出的字节数后这条链恢复。
- 锁与解锁的分流、重复锁的拒绝与 `NotifyOnly` 的记账与通用路径同一套，见 [Lock 与上传](../../../d3d9/resources/lock/README.md) 的"视频格式表面与压缩缓冲的锁"一节。

### 执行：缓冲描述的描述与核对

每条 `DXVADDI_DECODEBUFFERDESC` 用到三项：`CompressedBufferType`、`DataOffset`、`DataSize`。`decoding-video.md` 写开始帧与结束帧之间可以收到 `DecodeExecute` 调用，一帧的缓冲因此可以分几次交齐。执行阶段只逐条受理，与 D3D11 一侧提交缓冲（`VideoSubmit.cpp` 的 `submit_buffers_common`）同一组判定；一帧的缓冲集合在结束帧按记账判。核对次序固定，一次调用里任何一条不成立都不开始拷贝，这一次的缓冲一块也不收，此前几次收下的仍留在本帧：

1. 缓冲个数不超过 32。超出按原因拒绝（不静默截断）。
2. `hBuffer` 是设有 `DecodeCompressedBuffer` 位的压缩缓冲资源：经 `D3D9VideoCompressedBufferData` 取它的 CPU 后备存储与字节数，取不到时拒绝，写句柄与格式值。
3. 类型换得出 DXVA 编号：`D3DDDIFMT` 150～158 换 1～9（值减 149，见[解码能力与格式](reference.md)的三套编号），149、159 与别的格式拒绝，写格式值。
4. 数据落在后备存储里：`DataOffset + DataSize` 不超过后备的字节数（两个 32 位值按 64 位相加）。拒绝时写偏移、大小与后备字节数。
5. 逐条受理（`D3D9VideoState.h` 的 `DecodeExecuteAcceptOf` 与 `DecodeAcceptVerdictOf`）：类型是图像参数、量化矩阵、片控制、码流四类之一（其余类型：宏块控制、残差细节、去块控制、运动矢量、胶片颗粒一律拒绝）；`DataSize` 不为 0；不超过本格式本帧的落点容量（图像参数与量化矩阵是结构的大小，片控制是每帧片数上限乘一项，码流是本帧作业槽的码流块）；本帧已收过一份码流时第二份拒绝（作业槽只有一块码流，第二份会覆盖第一份），码流份数跨调用累计。拒绝时写第几条、字段名、取值、格式值、容量、本帧已收的码流份数与编码格式。

图像参数与量化矩阵的恰好大小、各类的份数、片控制是一项的整数倍，都在结束帧按本帧的记账判（下一节第 1 步）。

核对通过的拷贝：图像参数、量化矩阵与片表进解码设备的副本，码流进本帧作业槽的码流块（映射取 `PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED`：丢弃式映射会换掉后备 BO，建块时登记的 32 位地址随之失效）。三种格式的拷贝是同一处（`D3D9VideoState.h` 的 `DecodeStoreBuffer`），差别只在落点：VP9 的片控制恰一项，直接进 `vp9_slice`。四类缓冲的份数与大小按类型记账，结束帧按同一份规则复核。

### 结束帧：库输入、提交与栅栏

结束帧与 D3D11 一侧是同一份代码：`DecodeEndFrame` 把本帧收下的缓冲与解码设备的公共层对象交给解码器公共层的 `VideoCoreDecEndFrame`（`src/rockchip/vcore/vcore_decode.h`），四种格式的骨架、库输入、写表、提交、两向等待与日志行都在那里；公共层要用的 gallium 与 kmod 入口是建解码设备时定下的接点表 `VideoCoreOps`（实现与 D3D11 侧共用一份，在 `src/gallium/frontends/d3d10umd/video/VideoCoreDecodeOps.cpp`，这里填的 `ctx` 是本设备的 3D 上下文），本文件只给 `VideoCoreFrameSink` 的三个回调（输出目标取 `SetDecodeRenderTarget` 设的资源与子资源号，在节点 1 的上下文上映射；P010 转换经 `D3D9VideoResourceB10Convert`；目标表面记栅栏值经 `D3D9VideoResourceRecordFence`）与设备丢失的上报口，结果按 D3D9 现行的出错处理换成返回码（拒绝回 `E_FAIL`，等待与提交失败、设备丢失经 `D3D9DeviceFailureResult`）。进入 `DecodeEndFrame` 时本帧先收尾（帧计数加一），不论后面哪一步失败帧都算结束。结束帧日志行的入口名是 `DecodeEndFrame`、对象名是 `decode device`，同一原因每个解码设备只写第一次。下面各步的判定与 D3D11 一侧相同，列出 D3D9 的入参从哪里来：

1. 编码尺寸不超过解码器级块的界（`CheckCodedSize`，与 D3D11 一侧同一入口）：编码宽高是图像参数的宏块数乘 16，界是解码器的样本宽高按 64 取整（行缓冲与每号 colmv 块按它建），编码宽或高超过界时解码单元会写出块的末尾；场编码与 MBAFF（`frame_mbs_only_flag` 为 0）的 colmv 不压缩，另比字节数（按编码尺寸用 `vcodec_layout_colmv_size` 算一份，与建块时两种布局取大的那一份比）。拒绝时写字段（`coded width`、`coded height`、`colmv bytes`）、取值、界、解码器尺寸与 `frame_mbs_only_flag`。这一步在取 colmv 块之前，与 HEVC、VP9 同一次序。
2. 当前帧的表面号取 `CurrPic.Index7Bits`：DXVA 用这个号指代表面，参考表 `RefFrameList` 里的每一项也是同号制的引用，与 D3D11 一侧的表面号表同一语义。地址取 `SetDecodeRenderTarget` 设的资源与子资源号；号与子资源号相等是程序按数组顺序编号时的情形，不一致时仍按号查表、地址取本帧解进的那一层，并写一行读数。
3. 判缓冲集合（公共层的结束帧按本帧各次 `DecodeExecute` 的记账判，四种格式都交 `CheckFrameBuffersFor`，H.264 的规则是 `H264BufferSetRule`，与 D3D11 一侧同一处）：图像参数、片控制、码流各恰好一份，量化矩阵可缺、至多一份，图像参数与量化矩阵恰好是结构的大小，片控制大小是 n × 一项且 1 ≤ n ≤ 片数上限。缺项、重复或大小不合按原因回 `E_FAIL`，字段名与取值由 `BufferSetFieldText` 给，与 D3D11 的日志同一口径。作业槽越界另按原因拒绝。
4. 取输出目标：解码目标这一层的 32 位亮度地址、行距与对齐高度（输出目标回调里调 `D3D9VideoResourceDecodeTargetAddress`，按节点 1 的上下文映射）。整份分配在第一次解码这一层时映射一次（`VideoCoreMap32`），之后各层按层距折算；地址超过 4 GiB 时拒绝，不静默截断。行距是 `align(宽, 256)`、对齐高度是 `align(高, 64)`，与 D3D11 的解码纹理同一套布局。当前帧的 colmv 块按第 2 步的号建或复用。
5. 组库输入（`VideoDecoderState.h` 的 `BuildH264FrameInput`，D3D11 一侧同一个纯函数）：把当前帧记进表面号表的副本（`SurfaceUpdateCurrent`），组 128 项表面表（`BuildLibrarySurfaces`，缺项与被引用的缺项各按 D3D11 的口径处理）、布局项（`BuildLibraryLayout`）与按片表改排的码流（`PackSliceData`，各片三字节起始码首尾相接，尾部按 16 字节对齐清零）。改排不成立时码流与片表原样交给库，另写一行原因（`SlicePackFieldText` 的字段、不成立的那一片与位置、本帧的码流字节数），库对码流自己也有一道拒绝。
6. 填 `VCODEC_H264_BUILD_IN`（`StreamCapacity` 取本帧映射的码流字节数）并调 `vcodec_h264_build` 出写表。库拒绝时写原因字段、取值、原因码与短名、`reg` 与 `subcode`。
   失败之后等 IDR：缓冲集合核对之后的任何失败置"等 IDR 帧"，此后非 IDR 帧（`nal_unit_type` 取第一片的 NAL 头）写取值与已拒帧数拒绝，IDR 到来时恢复；规则与日志见 [D3D11 帧提交的设计](../../d3d11-video/submit/design.md) 的 H.264 一节。
7. 提交走公共层（三段经接点表的 `sync_before`、`submit`、`sync_after` 三项）：`VideoCoreSyncBeforeDecode`（3D → 视频；GPU 等待失败时 CPU 等，都不成立或设备丢失时本帧不提交）→ `VideoCoreSubmitFrameTable`（写表、栅栏值接在已提交的最高值之后、记作业槽）→ `VideoCoreSyncAfterSubmit`（视频 → 3D；排不上时 CPU 等视频栅栏到本帧的值）。
8. 提交成功：表面号表写回并记本帧已提交（失败帧不被后续帧当参考），目标表面记下本帧的视频栅栏值（`D3D9VideoResourceRecordFence`，`D3D9VideoSurface::fence_value`）。Lock 之前与 3D 读取之前的等待取这个值，见本文的"同步与出错"一节。

设备丢失与提交失败的处置见本文的"同步与出错"一节。

日志：拒绝写对象、字段与取值，同一原因只写第一次；成功一帧写一行（槽号、帧号、栅栏值、写表条数、片数、码流字节数与改排后的字节数、亮度地址）。

## 同步与出错

解码表面有两个方向要同步：3D 上下文读它之前要等它解完（GPU 等待），CPU 读它
（`Lock`）之前也要等（CPU 等待）。等待的值是表面记的最后一次解码的视频栅栏
（`D3D9VideoSurface::fence_value`，结束帧提交成功时写），栅栏对象是本设备节点 1
（VDPU381）的监视栅栏。判定是 `D3D9VideoState.h` 的两个纯函数，挂等待与上报在
`D3D9VideoDecode.cpp`。

### 3D 读取之前

解码表面被 3D 读取的三处入口：

| 入口 | 接入点 | 读的是什么 |
|---|---|---|
| `Blt`、`TexBlt`、拷贝与读回 | `D3D9Resource.cpp` 的 `D3D9CopyRectPipe`（分流之前） | 源表面是解码目标时 |
| `Present`、`Present1` | `D3D9PresentToRuntime`（交帧前 flush 之前） | 源表面是解码目标时 |
| `SetTexture` 之后的绘制、视频处理 | 见下段 | 解码表面作输入时 |

`D3D9VideoWaitBefore3DRead` 先读栅栏当前值，`VideoSyncBefore3DRead` 按四个输入判定
（表面记的值、栅栏当前值、设备状态、这块表面上一次已排过等待的值），要等时经
`panfrost_wddm_video_context_sync` 取本设备 3D 上下文的组句柄，在它上面
`pan_wddm_fence_wait_from_gpu` 等本节点的视频栅栏到该值。此后排进 3D 上下文的工作
（含尚未 flush 的批次）都在这次等待之后。四种情形不等：设备状态不是 OK（入口已被
状态门挡下）、解没写过它（值为 0）、栅栏当前值已到点、这个值已经排过等待。

`SetTexture` 之后的绘制不另挂等待：四种格式每帧提交成功时都已经在 3D 上下文上排过
一次"视频 → 3D"的等待（`VideoCoreSyncAfterSubmit`，见[帧提交与同步的设计](../../d3d11-video/submit/design.md)
的"同步"一节；AV1 在节点 2 到节点 1 的接力之后按节点 1 的栅栏排），此后排进 3D 上下文
的工作都在那一帧解码之后。视频处理在读取源表面之前调同一个入口。

### Lock 之前

`D3D9VideoWaitBeforeLock`（`D3D9VideoResource.cpp` 在复制进暂存之前调）用
`VideoSyncBeforeCpuLock` 判同一个值，要等时经公共层的 `VideoCoreCpuWait` 在 CPU 上
等到完成或设备丢失，不设上限：到点照旧访问会读到解码之前的数据；内核对每个视频作业
有超时，被中止的作业也报完成，等待不会停住。设备丢失经 `DecodeLostReport` 推进设备
状态；其它等待失败写一行 `video: Lock wait failed (…)`，锁仍然进行。`DoNotWait` 的锁遇到未满足的点不等，调用方回
`D3DDDIERR_WASSTILLDRAWING`（与映射失败同一码）。等到之后复制进暂存，映射暂存时去掉
`PIPE_MAP_DONTBLOCK`（`D3D9VideoState.h` 的 `LockUsageKeepContents`）：复制刚排进 3D
上下文、还没有提交，panfrost（`pan_resource.c` 的 `panfrost_map_would_block`）对"有
未提交的批写这个资源"的读映射一律回会阻塞，带着它每次都回"还在画"，轮询的程序永远
等不到。

两个等待都只在"本设备建过解码设备"时才做：节点上下文随设备、栅栏对象也随它，
本设备没解过这块表面时没有可等的对象，跨设备的次序由运行时自己保。

### 提交失败与设备丢失的上报

提交的两步都在公共层，失败按 D3D9 现行的出错上报：

| 哪一步 | 公共层回的 | 本侧写的一行 | 入口返回 |
|---|---|---|---|
| 3D → 视频的等待 | `VideoCoreSyncBeforeDecode` 回 `VIDEO_SUBMIT_FAILED`（GPU 与 CPU 两种等待都不成立） | 公共层写一行 `3D->video` 的失败行；本侧写 `field=3D->video value=failed` | `E_FAIL` |
| 3D → 视频的等待 | `VideoCoreSyncBeforeDecode` 回 `VIDEO_SUBMIT_DEVICE_LOST` | 设备丢失回调已写一行、本侧不写 | `D3DDDIERR_DEVICEREMOVED` |
| 写表提交 | `VIDEO_SUBMIT_FAILED` | `DecodeEndFrame FAIL object=decode device handle=… field=Submit value=failed fence=… device=… state=… -> E_FAIL` | `E_FAIL` |
| 写表提交 | `VIDEO_SUBMIT_DEVICE_LOST` | 设备丢失回调已写一行、本侧不写 | `D3DDDIERR_DEVICEREMOVED` |
| 视频 → 3D 的等待 | `VideoCoreSyncAfterSubmit` 回 false，CPU 等也失败 | 公共层写一行 `video->3D` 的失败行；已提交的帧不回退 | `E_FAIL` |
| P010 转换 | 转换回调回非 0 | 资源一侧与公共层各写一行；已提交的帧不回退，表面号表仍然写回 | `E_FAIL` |

三步的判定是 `VideoSubmitReportOf`（结果 × 设备状态）：已提交不写；结果不是 OK 而设备
状态还是 OK 时写一行——提交失败按 `E_FAIL` 回，设备丢失按设备丢失处理。状态已经不是
OK 时不再写：进入 `LOST`/`REMOVED` 的那一次已经写过一行，之后由 `D3D9DeviceStateGate`
的计数回答。返回码统一过 `D3D9DeviceFailureResult`：设备已丢失时把它换成
`D3DDDIERR_DEVICEREMOVED`。

设备丢失的发现分五路，都经公共层的 `VideoCoreLostSink` 回调进来：`vm-fence`（3D 的
VM 栅栏读回 TDR 饱和值）、`vm-fence-wait`、`video-fence`（视频栅栏读回饱和值）、
`video-fence-wait`（某一路等待回 `-ENODEV`）与 `submit`（提交回
`STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE` 或 `STATUS_DEVICE_REMOVED`）。回调写一行
带对象（解码设备）、字段（栅栏值）、取值（饱和值、NT 码、发现路径）的原因，同一路只
写第一次，之后只计数（`D3D9Device::video_lost_mask` 的位就是限频位，无法识别的短词归
`other`）。随后调 `D3D9DeviceRecordCallback`（与运行时回调回设备移除码同一条路）推进
设备状态：之后的入口回 `D3DDDIERR_DEVICEREMOVED`，写出一行 `device removed
owner=d3d9-lost source=video-decode`。栅栏读回饱和值就是整卡被复位过，按移除处理，
运行时的 `Reset` 也清不掉。

## HEVC 与 VP9

HEVC 与 VP9 用同一个入口组，与 H.264 共用描述换算、缓冲集合核对、结束帧的收尾次序与公共层提交（上一节）。差别只在三处：解码器级缓冲的块、每帧要收的缓冲与容量、结束帧组库输入的那个纯函数（`VideoHevcState.h` 的 `PrepareHevcFrame`、`VideoVp9State.h` 的 `PrepareFrame`，与 D3D11 一侧同一份）。

编码格式在这三类之间分流（`D3D9VideoState.h` 的 `DecodeFamilyOfCodec`）：H.264、HEVC（Main 与 Main10 同一种规则）、VP9（profile 0 与 2 同一种规则）。每帧片数上限按格式取（`DecodeSliceCapOf`）：H.264 与 HEVC 按样本宽高算（能力表报的是同一个值），VP9 恰一项。

### 解码器级缓冲

| 块 | HEVC | VP9 |
|---|---|---|
| 行缓冲 | 一块（`ComputeBlockSizes`） | 一块（`vcodec_vp9_layout`） |
| 码流块 | 四个作业槽各一块 | 四个作业槽各一块 |
| 私有表 | 四个作业槽各一份，首写 `vcodec_hevc_priv_init` | 没有 |
| 上下文块 | 没有 | 一块，首写 `vcodec_vp9_ctx_init`（一张缺省表加四个帧上下文） |
| 段图块 | 没有 | 一块 |
| 每帧块 | 没有 | 四个作业槽各一块（VP9 的每帧差分表） |
| colmv 块 | 每个表面号一块，尺寸取三种 CTB 中较大的一份 | 每个表面号一块 |

块大小取寄存器库的布局函数，与 D3D11 一侧同一个入口：HEVC 的宽高先按 64 取整，三种 CTB 各算一份 colmv 取大的；VP9 以解码目标的布局为入参（行距按 256 取整、对齐高度按 64 取整）。行缓冲、码流块与私有表按帧编码那一份。位深按 profile 取（HEVC Main 与 VP9 profile 0 为 8 位，Main10 与 profile 2 为 10 位）。建块失败时逆序退掉已建的部分、回 `E_FAIL`，原因写块名、槽号、字节数与库的原因码。

跨帧状态随解码设备一份：表面号表与等 IRAP 帧（HEVC）、等关键帧（VP9）各一份，与 D3D11 一侧的 `SurfaceTable`、`RecoveryWait` 同一语义，解码设备拆除时随块一起放。

### 每帧的缓冲与容量

`DecodeExecute` 的逐条受理与 H.264 相同（类型换算、偏移与长度落在后备存储里、四类之一、大小非 0、放得进本帧的落点、每帧一份码流），结束帧判的缓冲集合按格式取：

| 缓冲 | HEVC | VP9 |
|---|---|---|
| 图像参数 | 恰好一份 `DXVA_PicParams_HEVC` | 恰好一份 `DXVA_PicParams_VP9` |
| 量化矩阵 | 可缺、至多一份 `DXVA_Qmatrix_HEVC` | 没有这一类，落点容量为 0，执行阶段拒绝 |
| 片控制 | n × `DXVA_Slice_HEVC_Short`，1 ≤ n ≤ 片数上限 | 恰一项 `DXVA_Slice_VPx_Short` |
| 码流 | 恰好一份、非空 | 恰好一份、非空 |

落点容量：图像参数按 `DXVA_PicParams_HEVC_RangeExt` 的大小为上限收，其余与 H.264 同一算式（量化矩阵一个结构、片控制不超过片数上限乘一项、码流不超过本帧作业槽的码流块）。HEVC 的图像参数按范围扩展的大小交来时，执行阶段收下公共的前缀，结束帧按"范围扩展不支持"拒绝并写 `pictureParameters.size` 与取值，与 D3D11 一侧相同。VP9 的片控制恰一项，两项超过落点容量，执行阶段拒绝；HEVC 的一份片控制带 n 项，交多份在结束帧按"缺"报。

核对通过的拷贝走同一处（`D3D9VideoState.h` 的 `DecodeStoreBuffer`）：图像参数与量化矩阵按编码格式进各自的副本，H.264 与 HEVC 的片表进解码设备的片表副本，VP9 的片控制恰一项、直接进 `vp9_slice`（结束帧组库输入读的就是它）。片控制放不进片表副本时回 `E_INVALIDARG` 并写字段名与容量，这个原因在同一次调用的逐条受理里已先拒过，正常走不到。

### 结束帧的额外步骤

收尾次序与 H.264 相同，两种格式各自在组库输入之前多几项判定：

- HEVC：当前帧的 `CurrPic.bPicEntry` 是空项时拒绝；编码尺寸不超过解码器级块（`CheckCodedSize`，宽高按宏块数乘 16 算）；`PrepareHevcFrame` 把当前帧记进表面号表、等 IRAP 帧（上一帧提交失败之后）、按 `bit_depth_luma_minus8` 判位深（大于 8 位而输出目标是 NV12 时拒绝，写字段与取值）、按片表改排码流（各片首尾相接、按 16 字节对齐）、把 SPS/PPS、参考集与缩放表写进私有表。库是 `vcodec_hevc_build`。
- VP9：位深取 `BitDepthMinus8Luma`，大于 8 位而输出目标是 NV12 时拒绝；当前帧号是空项时拒绝；编码尺寸同上；`PrepareFrame` 从片控制取这一帧的位置与字节数、等关键帧（上一帧提交失败之后）、关键帧到来时要求重写上下文块的缺省表并把跨帧状态清成初值。上下文块是已提交的帧仍在读的缓冲，重写之前 CPU 先等本设备已提交的最高栅栏。片的位置不是 0 时把这一帧移到码流块起点（寄存器库只收位置为 0 的片）。库是 `vcodec_vp9_build`，每帧的差分表写进该作业槽的每帧块。

提交走公共层同一组入口（`VideoCoreSyncBeforeDecode`、`VideoCoreSubmitFrameTable`、`VideoCoreSyncAfterSubmit`），失败帧不写回表面号表、让后续帧等 IRAP 帧或关键帧，目标表面记下本帧的视频栅栏值。HEVC 在库拒绝（仅恢复帧）与解码前的等待失败之后重新置"等 IRAP 帧"并写一行原因（`reason=build`、`reason=sync-before-decode`），与 D3D11 一侧同一口径：恢复帧的等待在组库输入时已清掉，这一帧既没提交也没写回表面号表。成功一帧各写一行日志（槽号、帧号、栅栏值、写表条数、码流字节数、表面号、位深与亮度地址；VP9 另有上下文序号、有效位、段旋转与缺参考的掩码）。

## AV1 与 10 位输出

AV1 在节点 2（VDPU981）上解码，与节点 1 的三种格式共用同一套设备对象、资源表与同步入口，区别在块、参考面与提交。10 位目标（P010）的解码单元写这一层的紧凑区，结束帧之后在 3D 上下文上由公共层把紧凑区转成 P010 的两个平面。能力表照报（见[解码能力与格式](reference.md)），AV1 Main 与 P010 解码目标在建解码设备时都在核对之后照收。

### AV1 的块与参考面

| 块 | AV1 |
|---|---|
| 解码器级块 | 一块：`DbData`、`DbCtrl`、`Cdef`、`Sr`、`Lr` 五类行缓冲，全局运动、tile 信息、胶片颗粒与 MC 同步（`vcodec_av1_layout` 的 `Dec`） |
| 每作业块 | 一块：CDF 输入表与输出表在同一块的两段（`Job`） |
| 码流块 | 四个作业槽各一块 |
| 内部参考面 | 每个纹理号一块，首次用作当前帧时建并映射（`Ref`） |
| CDF 副本 | 每个纹理号一份，64 字节对齐，初值清零 |

布局的位深取解码目标的格式（NV12 为 8、P010 为 10），最大 tile 列数按样本宽算（1～64），后处理器的输出格式与解码目标相同。内部参考面与 CDF 副本随解码设备一直用（拆除时逐个纹理号释放）；参考面的亮度、色度与运动矢量三个地址写进表面表的这一项，库在提交之前要读到当前帧的三个地址。

### AV1 的一帧

同一时刻只有一个在途作业，下一次结束帧先取回上一帧的 CDF。一帧的步骤：

1. 缓冲集合复核：一份图像参数、1～128 项 tile 表、一份码流，没有量化矩阵。
2. 位深与纹理号的取舍：8 位码流进 NV12、10 位码流进 P010，纹理号 0～127；位深与解码目标不符时拒绝。本帧的宽（超分辨率时是放大后的宽）与高不超过建解码设备时的布局（`CheckCodedSize`，界是布局的 `Width` 与 `Height`；解码器级块、每作业块与内部参考面都按它建），超出时写字段、取值、界与解码设备的尺寸拒绝。
3. 取回上一帧的 CDF：CPU 等节点 2 的栅栏到上一帧的值，再把作业块的 CDF 输出表经 `vcodec_av1_cdf_finish` 写进那一纹理号的副本（源用上一帧存下的快照，避开期间源纹理号被改写）。等待失败或读回不成功时在途作业作废，这一帧按失败处置。
4. 等关键帧；失败之后的第一个关键帧把每个纹理号的参考面与 CDF 副本作废后再收（`InvalidateSurfaces`）。
5. 输出布局：后处理器写 NV12 或 P010 的两个平面，行距与对齐高度按解码目标。
6. 内部参考面与 CDF 副本就位，CDF 的源取 primary reference 的副本或默认表。
7. 组库输入（`PrepareAv1Build`，与 D3D11 一侧同一份纯函数，建解码设备时的布局经 `DecoderLayout` 交给库）→ `vcodec_av1_build_ex` 与 `vcodec_av1_state_derive` → 提交到节点 2。
8. 表面表写回（`vcodec_av1_surface_commit`）并记下在途作业，随后做节点 2 到节点 1 的栅栏接力；作业槽环记接力到节点 1 的值。

接力在公共层的接力接点（`VideoCoreOps::chain_fence`，D3D 一侧的实现是 `VideoCoreChainFence`）：节点 1 的上下文等节点 2 的这一帧，节点 1 的栅栏随之前移，输出资源记节点 1 的值，与三种格式记在同一个栅栏上，跨节点与跨设备的次序用同一个读数；接力成功后按节点 1 的栅栏与接力的值调 `VideoCoreSyncAfterSubmit`，在 3D 上下文上排"视频 → 3D"的等待，与另三种格式的收尾同一段（解码器公共层的一帧收尾）。接力出错（不是设备丢失）时 CPU 等节点 2 的这一帧，输出资源记 0（已经完成）。

一帧失败之后不提交、不写回表面表，跨帧的参考与 CDF 副本都不可信，下一个关键帧到达时经 `InvalidateSurfaces` 作废后再收，与 D3D11 一侧同一口径。输出由后处理器直接写应用表面的两个平面（`direct` 为真，起点取 P010 的平面偏移），没有紧凑区，也没有 3D 上下文上的转换。

### 10 位输出（P010）

VDPU381 写不出 P010。P010 解码目标的解码单元写这一层末尾的紧凑区：取址入口按 `direct` 为假取紧凑区的起点与行距（`layout.compact_offset[0]`、`layout.compact_pitch`）；紧凑区的排法、行距与对齐高度按码流的位深写，10 位码流写紧凑 10 位（一行 `ceil(样本数 × 10 / 8)` 字节），8 位码流按 NV12 写（一个样本一个字节）。解码目标表面的层距、色度偏移与平面别名由视频格式资源给出。

每帧解完在设备自己的 pipe 上下文（3D 上下文）上转换：

1. 结束帧提交之后，`VideoCoreSyncAfterSubmit` 在 3D 上下文上 GPU 等本帧的视频栅栏，返回这次等待是否排上。排上之后 3D 上下文的工作都在解码完成之后执行。
2. 要不要转由公共层的结束帧判（`src/rockchip/vcore/vcore_decode.cpp` 的 `core_after_decode`）：取址入口交回的目标是紧凑区时转。H.264、HEVC、VP9 按 `direct` 为假取址，P010 目标有紧凑区；AV1 按 `direct` 为真取址，由后处理器直出；NV12 目标没有紧凑区。拆包的位深取这一帧码流的位深（HEVC 与 VP9 由图像参数给出）；位深不是 8 或 10 的帧由库先按位深拒绝并带 `code=`，不提交，也就不转换。
3. `D3D9VideoResourceB10Convert` 把资源的布局与四个平面别名换成公共层的转换读数（`VideoCoreB10Desc`），调用 `VideoCoreB10Convert`：亮度与色度各画一次，画前画后保存与还原应用的 pipe 状态，画完 flush 并取 3D 上下文 VM 栅栏的提交点。转换状态对象挂在设备上（第一次转换时建，拆设备时放），资源侧只保证已驻留、紧凑区的视频单元地址已映射。
4. 公共层回答的转换提交点不留，也不单独等这个点：P010 的 Lock 走暂存复制，复制在同一 3D 上下文上且排在转换之后；3D 读取也被同一上下文上的等待排住，两者都在转换之后执行。3D 上下文的等待没排上时 CPU 等视频栅栏到本帧的值再转换；CPU 等待也失败时不转换，写一行 `field=video->3D`，本帧的 P010 平面保持转换前的内容。

转换的算法、着色器与同步前提见公共层的说明（`VideoCore.h` 的 `VideoCoreB10Convert`、`VideoB10State.h` 的规划与 CPU 参照），本模块不另写一份。AV1 的 10 位输出不经这一节：后处理器直接写 P010 的两个平面，紧凑区闲置，参考是解码器自己的内部参考面。

### 解码目标的地址

`D3D9VideoResourceDecodeTargetAddress` 的 `direct` 决定这一帧的输出起点：为真取平面起点（AV1），为假取紧凑区起点（HEVC 与 VP9 的 P010 目标；NV12 目标没有紧凑区，仍是平面起点）。两种起点都要求落在 32 位地址以内，截断后的地址指向别的内存，越过时拒绝并写原因。`compact` 随出参交回，结束帧用它填组库输入的紧凑区标志。

## 旧格式的接入

VDPU121 的六种旧格式（MPEG-2、MPEG-1、MPEG-2 与 1、MPEG-4 Part 2 两种、VP8）经 DXVA2 解码的接线与四种已上板格式同一套骨架，差别只有格式一层，机制（原生缓冲、3D 拷贝、N-VOP、等关键帧）在解码器公共层与[旧格式解码](../../d3d11-video/legacy/design.md)同一份，本文只记 D3D9 一侧的取法：

- 主上下文按 `CodecHomeUnit` 取 VDPU121 本单元的上下文，主上下文与作业上下文是同一个对象；节点映射里没有 VDPU121 的节点时建解码设备失败并写原因，能力一侧同样的映射下也不报这六个 profile。
- 建解码设备时的片数上限与片单元按编码格式取（`D3D9VideoState.h` 的 `DecodeSliceCapForCodec`、`DecodeSliceUnitForCodec`）：MPEG 系 544 项、每项 `DXVA_SliceInfo`，VP8 恰 1 项 `DXVA_Slice_VPx_Short`；不随幅面变。
- `DecodeExecute` 的逐条受理与拷贝按编码格式（`DecodeExecuteAcceptForCodec`、`DecodeStoreBufferForCodec`）：落点容量按各格式的缓冲规则（`VideoLegacyState.h` 的 `LegacyBufferSetRule`，VP8 没有量化矩阵，交了按容量 0 拒），图像参数 MPEG 系、MPEG-4 与 VP8 各进自己的一份副本，量化矩阵 MPEG 系与 MPEG-4 共用一份，片控制都进公共的片表副本。
- `DecodeEndFrame` 按格式把本帧的副本交给公共层的旧格式结束帧（`pic`、`qm`、`slices` 按格式解释），结束帧之后的拷贝经两个回调交还本侧：`native_copy` 把当前号原生块的原生布局画进解码目标这一层的 R8、R8G8 平面别名（`D3D9VideoResource.cpp` 的 `D3D9VideoResourceNativePlanes`：多层数组按层另导一份单层别名存在资源上，单层资源交资源级别名），`block_copy` 把 MPEG-4 N-VOP 的前向参考原生块整块拷到当前号。提交点不留：Lock 的暂存复制与 3D 读取排在同一 3D 上下文上、在拷贝之后执行（P010 转换同一口径），目标表面的视频栅栏也不记。
- 解码目标销毁时旧格式的表面号表按号清（`VideoCoreDecLegacyForget`），见"解码目标的销毁"一节。

## 扩展执行

`DecodeExtensionExecute` 不实现解码扩展功能：扩展设备的三个能力类型报 0 个 GUID，程序正常不会取到扩展模式，收到时回 `E_NOTIMPL` 并写功能号、私有入参与出参的长度、缓冲个数与总字节数。同一功能号只写第一次（最多记 16 个功能号）。

## 与 D3D11 一侧的差别

| 项目 | D3D11（`VideoDecoder.cpp`） | D3D9（本文件） |
|---|---|---|
| 设备句柄 | 运行时按 `CalcPrivateVideoDecoderSize` 分配，驱动填这块内存 | 驱动自己建对象，经 `data->hDecode` 交回 |
| 上下文 | 一个设备每个视频单元至多一份（`VideoDevice::unit_ctx`），节点序取适配器的节点映射，都随设备 | 同一取法，节点表存在 D3D9 设备上；设备销毁时拆 |
| 可用性门槛 | profile 必须在本设备要报的集合里（开关、节点、库就绪都体现在集合上） | 先核 GUID 在 profile 表里、且在本适配器报出的计划里（与解码组回答 GUID 同一份读数与判定，`D3D9VideoProfilePlanOf`；开关、节点与库就绪都体现在计划上），未报出时写 `not-reported` 拒绝行；再按适配器的节点映射核所需单元有没有节点（没有时拒绝并写原因） |
| 配置 | `D3D11_1DDI_VIDEO_DECODER_CONFIG` 的四项 | `DXVADDI_CONFIGPICTUREDECODE` 的十五项，其余项必须为 0 |
| 帧 | `BeginFrame`、`Decode`、`EndFrame` 三个入口，缓冲是 D3D11 资源视图 | 同一组入口，缓冲是压缩缓冲资源的 D3D9 句柄与偏移 |
| 解码目标的地址 | 建输出视图时映射整份分配，按层与平面偏移折算 | 第一次解码这一层时映射，层号即子资源号 |
| 库输入与写表 | 解码器公共层的结束帧（`src/rockchip/vcore/vcore_decode_endframe.cpp` 分派到各格式的 `vcore_decode_<格式>.cpp`） | 同一份公共层结束帧 |

单测的组、覆盖项与真实输入见 [测试](testing.md)。
