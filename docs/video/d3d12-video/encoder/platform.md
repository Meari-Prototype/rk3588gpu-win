# 视频编码的平台事实

本文件写 D3D12 与 DDI 对编码的规则原文、宿主的职责、两条编码队列的用法、输入布局的事实，以及 VEPU580 的 HEVC 为什么经上游 MFT 不可用。本模块自己的设计见 [design.md](design.md)。

## 宿主的职责

参数集由调用方生成，驱动只写片 NAL [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:50]：

> Producing the full encoded bitstream based on the D3D12 API payload output and subregion (eg. slice) headers. This includes handling SEI/VUI/VPS/SPS/PPS/etc.

本模块的含义：`EncodeFrame` 的 `CompressedBitstream.Offset` 之前放参数集，驱动从 `Offset` 起写片头与片数据；元数据的字节数只算片 NAL（外部参数集入口的 `HeaderLen` 为 0）。

## 解析的要求

编码之后必须调用解析，把驱动自己的布局翻成可读布局 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/video-encoding-d3d12.md:80]：

> must also be called to resolve the encode operation's output metadata into a readable format

可读布局的成员在内存里连续 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_video_encode_resolve_output_metadata_0082_0.md]：

> the driver must position all layout information contiguously in memory

本模块因此把不透明布局的前 96 字节排成与可读布局逐字节相同，解析就是一次 96 字节的缓冲拷贝。

## 重建帧的标志

驱动不报可读重建帧时，重建帧与参考帧仍必须带只供参考标志 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_ReadableReconpic.md:22]：

> When the driver does NOT report this flag, `D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY` is still mandatory as usual.

本模块按此核对：重建帧与 P 帧的参考没有这个标志时置列表错误并写原因。

非参考帧与参考子资源数组的两条规范规则 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3347-3398]：

- `D3D12_VIDEO_ENCODE_REFERENCE_FRAMES.pSubresources`：每帧使用单独纹理（非纹理数组）时允许传入 `NULL`，规范定义 `NULL indicates that subresource 0 should be assumed for each resource`。
- `D3D12_VIDEO_ENCODER_RECONSTRUCTED_PICTURE.pReconstructedPicture`：当当前帧未置 `D3D12_VIDEO_ENCODER_PICTURE_CONTROL_FLAG_USED_AS_REFERENCE_PICTURE` 时，允许传入 `NULL`（例如 `venc_nonref` 的第 5 帧）；硬件编码核仍须写出一份 FBC 重建帧与缩略帧，此时驱动将其导向编码器堆内元数据暂存块尾部的临时重建帧区。

## 能力答复的指针描述

编码能力结构里带 `DataSize` 与指针的描述成员（图像控制的 `PictureSupport`、配置支持的 `CodecSupportLimits`，还有各版 SUPPORT 的 `SuggestedProfile`、`SuggestedLevel` 与 `pResolutionDependentSupport`），运行时在答复后按描述成员向应用侧抄回，应用再经指针读子结构：上游 mesa 把 `DataSize` 与指针一起填进查询，调用返回后经自己传入的指针读五项图像控制 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:292-295、311-321]，配置支持同样先填描述、成功后用指向的子结构 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:804-818]。WDK 头把 `PictureSupport` 与 `CodecSupportLimits` 两员标为输出 [SDK: um/d3d12umddi.h:16194、16240、16631、17131]；应用侧结构是同形的描述成员加子结构 [SDK: um/d3d12video.h:7375-7385、7415-7432]。

规则：驱动答复时把值写进指针指向的子结构，描述成员（`DataSize` 与指针）原样保留——清零或改指针都会让运行时拒绝这一次查询。运行时对 `DataSize` 只收等于结构大小的一份（`SUPPORT1` 的 184、图像控制与配置支持的 48，与板上运行时传来的值一致 [SDK: um/d3d12umddi.h:16179-16182、16204-16208、17718-17736]）。同一条规则也管 `PROFILE_LEVEL` 的 `MinSupportedLevel` 与 `MaxSupportedLevel`（应用侧 `D3D12_VIDEO_ENCODER_LEVEL_SETTING` 是 `DataSize` 加指针的联合 [SDK: um/d3d12video.h:7045-7054]）。

开发板实测（包 30.0.1120.1141，`d3d12probe -vcaps -expect-h264e on -expect-hevce on`）：本驱动把 40 与 42 号答复的描述成员清零后，两次应用的 `CheckFeatureSupport` 都回 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`（0x887A0020）并移除设备，而驱动侧两笔都回答了支持；同一序列里描述保留的 32 号（`PROFILE_LEVEL`）与 45 号（`SUPPORT1`，建议档与每分辨率限制照描述写进指向的子结构，`MaxQualityVsSpeed` 0）回 `S_OK`。[推断] 运行时拒绝描述被清零的答复时按内部错误处理并移除设备。

开发板实测（包 30.0.1121.58，`d3d12probe -vcaps -expect-h264e on -expect-hevce on -debuglayer`）：32 号对 H.264 `HIGH_10` 与 HEVC `MAIN10` 这两个不支持的档次也回 0x887A0020（`e-vcaps.txt`），同一序列的 `MAIN`、`HIGH`（H.264）与 `MAIN`（HEVC）回 `S_OK`。本驱动对不支持的档次把 Min/Max 描述清零（`memset` 之后没有写回），运行时照样按描述抄回即拒收。

本模块的做法：40、42 与 44 号答复在清零入参之后将 `CodecSupportLimits`、`PictureSupport` 与 `CodecSupport` 的描述成员按调用方原值写回；32 号对不支持的档次将 Min/Max 描述按调用方原值写回、level 仍写入指向的存储；41 与 45 号（`SUPPORT` / `SUPPORT1`）在清零输出之前先提取全量输入（含分辨率清单的最大项），再按满足规范上限的最低级别填写 `SuggestedLevel`（`d3d12_video_caps.c`）。

## `EncodeFrame` 运行时综合能力核对与 `SuggestedProfile` / `SuggestedLevel`

运行时与调试层（`D3D12Core.dll`、`D3D12SDKLayers.dll`）在每次 `EncodeFrame` 录制时组装一份 `D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT2`（DDI 侧映射为 45 号 `D3D12DDICAPS_TYPE_VIDEO_0096_ENCODER_SUPPORT1`），其中 `MaxReferenceFramesInDPB` 填写当前帧实际使用的参考帧数（开发板实测运行时在首帧 IDR 录制时对 45 号查询传入 `MaxReferenceFramesInDPB = 0`，P 帧传入 `1`）：

- 当 `SUPPORT1` 返回 `(SupportFlags & GENERAL_SUPPORT_OK) != 0 && ValidationFlags == 0` 时，运行时与调试层直接放行 `EncodeFrame` 进入驱动的 `pfnEncodeFrame`（本机 NVIDIA RTX 4070 SUPER 上 `-venc -debuglayer` 五项均为 0 条调试层消息）。
- 当 `SUPPORT1` 未置 `GENERAL_SUPPORT_OK` 或置了 `ValidationFlags` 时，调试层进入回退诊断路径：逐项发起单项能力查询拼装诊断验证位，当单项查询与综合查询结论不一致时输出 `Individual feature query calls for input arguments for D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT2 are 0x... but combined support check returned 0x...` 并在命令列表关闭时返回 `E_INVALIDARG`（`0x80070057`）。因此，驱动对 45 号查询须接受 `0..MaxDPBCapacity`（`0..1`）范围内的 `MaxReferenceFramesInDPB`，且单项查询与综合查询的各配置域结论必须一致。
- `SUPPORT`（`_0082_0` 起）与 `SUPPORT1` 的输入结构不含 `TargetProfile` [SDK: um/d3d12umddi.h:17056-17079、17707-17736]，运行时按驱动写回的 `SuggestedProfile` 查询 40 号 `CODEC_CONFIGURATION_SUPPORT` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1837-1843]。当 H.264 请求 `USE_ADAPTIVE_8x8_TRANSFORM` 时，驱动必须返回 `SuggestedProfile = HIGH`（`MAIN` 档的支持位 `0x41` 不含 8×8 变换位 `0x8`）。
- `SuggestedLevel` 定义为请求配置相配的级别（"returns the matching level for the requested configuration" [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1841-1843]）：1920×1080@30fps 4 Mbps 在 H.264 Table A-1 为 Level 4.0（枚举 11）、HEVC Table A.8/A.9 Main tier 为 Level 4.0（枚举 5）。开发板实测 45 号查询的输入与输出共用同一缓冲区，驱动须在清零输出结构之前先读取 `pResolutionList` 并选出最大分辨率，再计算最低匹配级别。

本模块统一由 `d3d12_video_enc_rules.h` 提供单项与综合能力查询、建对象及录制的判据：`SuggestedProfile` 在 H.264 请求 8×8 变换时返回 `HIGH`；`SuggestedLevel` 在清零前提取最大分辨率并结合帧率与目标码率计算满足规范上限的最低级别；综合查询对码率标志与码率参数同样调用 `d3d12_video_enc_rule_rc_cfg` 核对，保证单项或录制拒收的输入不会在综合查询中返回 `ValidationFlags == 0` 或 `GENERAL_SUPPORT_OK`。

## 综合查询的 `MaxReferenceFramesInDPB`

综合查询（第 41、45 类）不以输入 `MaxReferenceFramesInDPB` 判支持：同一组其余输入下，这个输入取任意值时的答复相同。

依据有三处：

- `MaxDPBCapacity` 是一帧的 L0 与 L1 引用的唯一参考图数的上限，本驱动报告 1 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1200-1202]。
- 规范不限制主机管理的 DPB 条目数：主机可以在 DPB 里保留多于硬件能引用的图，每帧仅引用其中的一部分 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3446-3447]。
- 综合查询的 `MaxReferenceFramesInDPB` 用于计算建议档 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1827-1828]。

上游 mesa 的 d3d12 驱动在每一次综合查询里把 `MaxReferenceFramesInDPB` 填成编码标准的上限（H.264 填 16、HEVC 填 15），与它每帧实际引用的参考数无关 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_enc.cpp:1922-1923]。开发板实测：上游 Media Foundation 编码前端设输出类型时发出的一次第 45 类查询带着 16。

当驱动按 `MaxReferenceFramesInDPB` 不超过 `MaxDPBCapacity` 判支持时，这次查询返回不支持，前端在设输出类型时返回 `E_FAIL`（`0x80004005`），无法创建编码器。因此，综合查询不以它判支持。每帧的参考数仍在录制 `EncodeFrame` 时核对：P 帧的 `List0ReferenceFramesCount` 必须是 1，`List1ReferenceFramesCount` 必须是 0（见[参考](reference.md)的"`EncodeFrame` 录制的拒绝"）。

代价：要在一帧里引用多于 `MaxDPBCapacity` 张参考图的调用方，在能力查询里得不到不支持的回答；它的 `EncodeFrame` 在录制时被拒绝，日志写出字段与取值。

限制：`SuggestedLevel` 按最大分辨率、帧率与目标码率计算，不随 `MaxReferenceFramesInDPB` 升档。

日志：`MaxReferenceFramesInDPB` 大于 `MaxDPBCapacity` 时，驱动对同一类型、同一取值写一行说明，行首是 `pfnGetCaps(video): Type=<类型>: MaxReferenceFramesInDPB=<取值> is above MaxDPBCapacity=1`；第 41、45 类的摘要行末尾包含 `dpb=<取值>`。

## 参考描述符表与 L0

`ReferenceFramesReconPictureDescriptorsCount` 是描述符表的条目数，没有上限。驱动只取 `pList0ReferenceFrames[0]` 所指的一条，用它的 `ReconstructedPictureResourceIndex` 在 `ReferenceFrames` 里取参考纹理；HEVC 的参考 POC 也取自这一条。其余条目不读，录制之后不保存。

两份数组的条目数必须相同：描述符的每一条对应参考表里的一张纹理，规范写明这个数组的大小总是等于 `ReferenceFrames.NumTexture2Ds` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3055-3064]，HEVC 同 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3290-3300]。数量不等时 `pfnEncodeFrame` 回 `E_INVALIDARG`，日志写出两个计数与各自的字段名。

- 规范的限制是 L0 与 L1 引用的唯一参考图数，主机可以在 DPB 里保留本帧不引用的图 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3446-3447]。
- 上游 Media Foundation 编码前端的 DPB 快照是之前的帧与本帧 [参考: mesa/src/mesa-26.0.8/src/gallium/frontends/mediafoundation/reference_frames_tracker_h264.cpp:226-252]，上游 d3d12 驱动把整份快照放进 P 帧的描述符表与参考表 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_encoder_references_manager_h264.cpp]：描述符 2 条、`NumTexture2Ds` 2、`pSubresources` 为空、L0 1 项。本帧的重建纹理因此同时出现在参考表与 `ReconstructedPicture` 里。IDR 帧的描述符、L0 与参考表都为空。

## 全帧内的 GOP

`GOPLength` 1 而 `PPicturePeriod` 0 的 GOP 没有 P 帧，每一帧都是帧内帧；规范的例子是 A=1、B=0 对应 IIII [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1666-1672]。编码库编 IDR、P 与非 IDR 的帧内帧三种，这一 GOP 收下；`PPicturePeriod` 为 0 而 `GOPLength` 不是 1（含无限 GOP 的 0）拒绝，`PPicturePeriod` 大于 1（B 帧）拒绝。核对的规则与帧类型见 [design.md](design.md) 的"帧类型与 GOP"。

- 上游 d3d12 驱动每轮能力查询固定送 GOP 1/0，H.264 与 HEVC 两支都把这次查询的结论并入"支持该 profile"的判定 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:1560、1891]。回答不支持时，开发板上的 HEVC 编码 MFT 在设输出类型时失败（`hr=0xC00D36B4`），H.264 编码 MFT 之后换别的 GOP 再查、正常编码（开发板实测）。
- 上游编码 MFT 实际使用的 GOP 是 30/1（`PPicturePeriod` 1），GOP 起点提交 IDR，其余是 P。

## 建编码器时的配置核对

运行时在 `CreateVideoEncoder` 里把应用给的 `D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION` 与配置支持查询（应用侧 `D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT`）返回的支持位逐位比对，不支持的标志各写一条调试层消息并回 `E_INVALIDARG` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:4152-4154：

> *CreateVideoEncoder*
>
> Validates the creation of VideoEncoder/VideoEncoderHeap based on the reported CheckFeatureSupport related cases.

配置支持的两版语义 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1069-1169]：H.264 的 `CodecSupportLimits` 是出参——"For H264, output parameter returning the supported configuration"；HEVC 的是入参加出参——"User sends the desired configuration inputs in this struct, the cap returns IsSupported=true when there's support for the configuration combination and `D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAGS` with more detailed support information"，3.1.34 结构体一节把 `SupportFlags` 标为输出。]

配置标志与支持位的对应按枚举名（H.264 的配置标志 `USE_CONSTRAINED_INTRAPREDICTION`（0x1）对支持位 `CONSTRAINED_INTRAPREDICTION_SUPPORT`（0x40，[SDK: um/d3d12umddi.h:15631]），HEVC 的配置标志 `ENABLE_SAO_FILTER`（0x4）对支持位 `SAO_FILTER_SUPPORT`（0x8）、`DISABLE_LOOP_FILTER_ACROSS_SLICES`（0x1）对 `DISABLING_LOOP_FILTER_ACROSS_SLICES_SUPPORT`（0x80））。本驱动的库三个 H.264 配置标志都收（`venc_d3d12.c` 的 `venc_d3d12_h264_ps` 把 `ConstrainedIntra` 换进写表扩展），HEVC 收跨片关闭与 SAO（同文件 `venc_d3d12_hevc_ps`），能力答复却只报告了 CABAC 与自适应 8×8 变换、HEVC 不写 `SupportFlags`——应用侧看到的是"没报支持"。

开发板实测（包 30.0.1121.58，`d3d12probe -venc -expect-h264e on -expect-hevce on -debuglayer`，`e-venc-dbg.txt`）：`venc_h264_cbr`（受限帧内预测）、`venc_hevc_cqp`（SAO）、`venc_hevc_cbr`（跨片关闭）三项的 `CreateVideoEncoder` 都被运行时在调驱动之前拒收（`step=create_encoder hr=0x80070057`），调试层各写一条 `D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION arguments are not supported`；驱动日志里同一时刻的 40 号答复都是"支持"（`codec-config support=1 (ok)`），即拒收依据是答复里缺的支持位，不是 40 号的 `IsSupported`。

电脑上两块显卡的读数可作旁证（`d3d12probe -vcaps`）：NVIDIA 的 H.264 MAIN 报 `0xf3`、HIGH 报 `0xfb`（都含受限帧内预测 0x40），HEVC 把 `0x2ff` 写进调用方的 `SupportFlags`（含 SAO 0x8 与跨片关闭 0x80）；Intel 的 H.264 MAIN 与 HIGH 报 `0x3f`（不含 0x40），同一探针的 `venc_h264_cbr` 在 Intel 上被 `ENCODER_SUPPORT1` 的 `validation=0x10`（配置位）拦下，HEVC 报 `0x1ff`、SAO 与跨片关闭的两项建编码器通过。

本模块按此改正：40 号的 H.264 支持位 MAIN 报 `0x41`（CABAC 加受限帧内预测）、HIGH 报 `0x49`（另加自适应 8×8 变换）；HEVC 支持时把支持位 `0x98`（SAO 0x8、非对称运动分割的"支持"0x10、跨片关闭 0x80）写进调用方指着的结构（`d3d12_video_caps.c` 的 `answer_encoder_codec_config`）；非对称运动分割的规则见下面"HEVC 的非对称运动分割"一节。

## 码流与解析缓冲的堆

`EncodeFrame` 的 `D3D12_VIDEO_ENCODER_COMPRESSED_BITSTREAM` 对堆有要求，调试层消息（开发板实测 30.0.1121.58，`e-venc-dbg.txt`）：

> The resource in D3D12_VIDEO_ENCODER_COMPRESSED_BITSTREAM must have heap type D3D12_HEAP_TYPE_DEFAULT, D3D12_HEAP_TYPE_UPLOAD, D3D12_HEAP_TYPE_GPU_UPLOAD, or D3D12_HEAP_TYPE_CUSTOM. For D3D12_HEAP_TYPE_CUSTOM, CPUPageProperty must not be equal to D3D12_CPU_PAGE_PROPERTY_WRITE_BACK. See D3D12_FEATURE_VIDEO_ARCHITECTURE.

`D3D12_FEATURE_VIDEO_ARCHITECTURE` 只回答一项 `IOCoherent`——"Indicates if the video engine is IO coherent with the CPU" [SDK: content/d3d12video/ne-d3d12video-d3d12_feature_video.md]。早期本驱动按视频核硬件事实在第 46 类返回 `IOCoherent = FALSE`；应用照 `GetCustomHeapProperties(D3D12_HEAP_TYPE_READBACK)` 建码流缓冲（运行时映成 CUSTOM + `WRITE_BACK`）或直接把码流与解析后元数据建在 `D3D12_HEAP_TYPE_READBACK` 堆上时，Windows 11 `D3D12Core.dll` 的 `ValidateEncodeFrame` 与 `ValidateResolveEncoderOutputMetadata` 在 `IOCoherent == FALSE` 时均以 `E_INVALIDARG`（`0x80070057`）毒化命令列表、在调驱动前即拒收。Edge 158 / Chromium 的 `D3D12VideoEncodeAccelerator` 不查询 `D3D12_FEATURE_VIDEO_ARCHITECTURE`、直接将码流与解析后元数据建在 `READBACK` 堆上，因而在原生 ARM64 开发板上于 `Close()` 报 `D3D12VEA error 32`（`kD3D12CloseCommandListFailed`）并退回 OpenH264。由于内核（`driver/gem.c`）将包括 `READBACK` / `WRITE_BACK` 在内的全部 CPU 可见堆均按写合并（`MmWriteCombined`，非缓存）映射、不存在脏 CPU 缓存行，本驱动现行第 46 类在三个架构实体均返回 `IOCoherent = TRUE`（`pfnGetCaps(video): Type=46: architecture IOCoherent=TRUE (all CPU-visible heaps are mapped write-combined)`，见[D3D12 视频接口的平台事实](../ddi/platform.md)），使 Chromium/Edge 的 `READBACK` 码流与解析缓冲通过运行时校验；同时 `d3d12probe -venc` 仍保持将码流与解析缓冲建在 DEFAULT 堆并经复制队列读写，以维持 `-debuglayer` 0 条调试层错误（避免下述 ERROR 538 / 741）。

应用侧的建法：码流缓冲建在 DEFAULT 堆，宿主的写入（参数集、预填）与读取经 UPLOAD 与 READBACK 暂存拷入拷出。`d3d12probe -venc`、`-vaux` 的码流缓冲按此建（`d3d12probe_venc.h` 的 `d12v_venc_bitstream`、`d12v_venc_bitstream_write`、`d12v_venc_bitstream_read`）。

上游 mesa 的编码器把码流缓冲建在 READBACK 堆（`d3d12_bufmgr.cpp` 按 `PIPE_USAGE_STAGING` 选 `D3D12_HEAP_TYPE_READBACK`），`EncodeFrame` 直接写它；在 IO 不一致的视频架构上这一步被运行时拒收。按上面的规则，码流的写入与读出分四步：内部码流目标建在 DEFAULT 堆、初始 COMMON，`EncodeFrame` 只写它；编码列表执行完、缓冲衰减回 COMMON 之后，由复制队列把码流整段复制到原 READBACK 缓冲；复制队列在复制之后发出帧完成栅栏；主机等这个栅栏再映射原 READBACK 缓冲。内部目标的复用与销毁不早于这个完成点。上游主线仍是 READBACK 直写。

解析缓冲（`ResolveEncoderOutputMetadata` 的 `ResolvedLayoutMetadata.pBuffer`）同受两条规则夹着：调试层要求它处于 `VIDEO_ENCODE_WRITE`（ERROR 538，实测消息原文见下），而 READBACK 堆的资源只允许 COMMON、COPY_DEST 与 RESOLVE_DEST 三个状态（ERROR 741，同一调试层）——READBACK 堆的解析缓冲两头都不能满足，解析缓冲要建在 DEFAULT 堆，CPU 读它的结果再经 READBACK 暂存拷出。本机实测的两条消息：

> ResolveEncoderOutputMetadata: Resource state (0x400: D3D12_RESOURCE_STATE_COPY_DEST) of resource … is invalid for use as a ResolvedLayoutMetadata.pBuffer. Expected State Bits (all): 0x800000: D3D12_RESOURCE_STATE_VIDEO_ENCODE_WRITE, Actual State: 0x400: D3D12_RESOURCE_STATE_COPY_DEST, Missing State: 0x800000.
>
> ResourceBarrier: Resources on D3D12_HEAP_TYPE_READBACK heaps support only D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST or D3D12_RESOURCE_STATE_RESOLVE_DEST.

`d3d12probe -venc` 的解析缓冲按此建在 DEFAULT 堆：解析前的 0xFF 预填与解析后的读出都走复制队列拷贝（`d3d12probe_venc.h` 的 `d12v_venc_md_prefill`、`d12v_venc_frame_readout`）；解析列表用 COMMON 状态隐式提升，不带显式屏障（显式转 `VIDEO_ENCODE_WRITE` 触发 ERROR 741）。DEFAULT 堆的缓冲在列表里写过之后衰减回 COMMON，拷贝队列按 COMMON 隐式提升作 COPY_SOURCE。

运行时的解析参数校验对解析缓冲另有一条堆限制：解析缓冲不能在 WRITE_BACK 的自定义堆上（与码流同一条规则，都指向 `D3D12_FEATURE_VIDEO_ARCHITECTURE` 的 IO 一致性）。上游 mesa 的编码器把这份解析缓冲建在 READBACK 堆、初始 COPY_DEST，并把解析输出直接指向它；在 IO 不一致的视频架构上，这两个条件都不能满足。

按上面的规则，解析结果的写入与读出分四步：解析目标建在 DEFAULT 堆、初始 COMMON；解析列表只写这份目标，COMMON 隐式提升到 `VIDEO_ENCODE_WRITE`，执行完衰减回 COMMON；解析队列的信号之后，同一条复制队列把整份解析结果复制到原 READBACK 缓冲（一帧一片时为 72 字节公共元数据加 24 字节子区域，共 96 字节），并在复制之后发出帧完成栅栏；主机等这个栅栏再映射 READBACK 缓冲。解析目标的复用与销毁不早于这个完成点。上游主线仍是前面那种建法。

## 两条编码队列

mesa 的 D3D12 视频前端用两条编码队列：编码队列 A 执行 `EncodeFrame` 之后在运行时的栅栏上信号 `LastSlice`，解析队列 B 等这个值再执行 `ResolveEncoderOutputMetadata`（`mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_enc.cpp`）。

本模块的含义：

- 元数据必须在编码队列 A 的"信号 `LastSlice`"之前写进应用的不透明元数据缓冲。A 的主上下文在元数据伴随段信号 Q 之后才往下走，运行时的信号排在它之后，因此次序成立。
- 解析在队列 B 上只做一次拷贝，不需要工作线程；它与 A 的先后由应用的栅栏保证，驱动不做跨队列的隐式同步。
- 单张命令列表的用法（Edge/Chromium `D3D12VideoEncodeAccelerator`）：在同一张视频编码命令列表上依次录制 `EncodeFrame`、`ResourceBarrier(opaque_md: ENCODE_WRITE -> ENCODE_READ)` 与 `ResolveEncoderOutputMetadata`。因为视频列表的 `pfnResourceBarrier` 仅做校验，解析录制在检测到复用同一已打开的伴随命令缓冲（`d3d12_video_list_companion_is_open`）时，自动在 96 字节拷贝前插入 `TRANSFER_WRITE -> TRANSFER_READ` 内存屏障，消除 Mali CSF 上同一伴随命令缓冲内的 RAW 冒险。

## 输入布局

D3D12 的 NV12 按公共层 `VideoFormatLayout.h` 的 `vfmtComputeD3d12Layout` 排：对齐高度是 `align(高, 64)`，色度起点是"行距 × 对齐高度"，每片按 4096 取整（见[视频资源](../resources/platform.md)的"Tier 1 的参考资源"与[视频资源的设计](../resources/design.md)）。

编码库的布局（`venc_h264_layout`、`venc_h265_layout`）按 16 行对齐读输入。16 对齐的高度不大于 64 对齐的高度；正常资源上编码核读到的两个平面末尾都落在资源所在 32 位映射之内，直读恒为真。1920×1080 这类高度不是 16 的倍数的尺寸，编码核会多读几行，但多读的行仍在 D3D12 的对齐高度之内，不出错。

驱动不能改 NV12 的布局：与 D3D11 经 NT 句柄共享时两者要逐字节一致。因此驱动的直读判定只看"编码核读到的末尾是否越过 32 位映射的末尾"，越过时经伴随段拷进编码器堆的输入副本面。开发板上按日志里的直读行判断是否走了副本面；"1080 行失败而 720 行通过"不能作为直读判定的证据。

## HEVC 的参数

VEPU580 只编 CTU 64、变换层次深度 0/0：

- 写表结构里没有变换深度的字段：`hal_h265e_vepu580_reg.h` 只有 CU 的 QP 差与 RDO 的 CU64、CU32 门限 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h]；技术参考手册的 VEPU580 一节同样没有（`ext-src/rk3588-trm/text/part1-ch05-vpu.txt`，搜 `depth`、`hierarch` 只有 AQ 与 CU 强制分割）。MPP 在 `h265e_ps.c` 把最大 TU 深度置 1、写 SPS 时减 1，即深度 0 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c]。
- CTU 只有 64：MPP 只对 RK3528、RK3576、RV1126B、RK3572 取 32，RK3588 取 64 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c]。

mesa 26.0.8 依次试六组 HEVC 配置 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:828-885]：CU 16～32 深度 3/3；CU 8～32 深度 3/3、0/0、2/2；CU 8～64 深度 2/2、4/4。D3D12 把这七个字段都定为输入，驱动只能回答"支持与否"，不能改写成自己的组合。CU 最大 64 的两组深度是 2/2 与 4/4，深度 0/0 的一组 CU 最大 32，没有任何一组与 VEPU580 相合。

本模块按实回答能力，六组都回"不支持"。本项目的 mesa 在六组之后补试本驱动接受的第七组（CU 8～64、TU 4～32、深度 0/0），因此 mesa 报 HEVC 编码，HEVC MFT 能设输出类型并编码：开发板上 `hmftenc` 的 HEVC 60 帧在 ARM64 与 x64 都 `PASS`（见[硬件 MFT 的测试](../../encode/hmft/testing.md)）。上游 mesa 没有第七组，用上游 mesa 的 MFT 仍会在设输出类型时失败。

## HEVC 的非对称运动分割

D3D12 用两个支持位和一个配置标志描述非对称运动分割（AMP）：

- 支持位 `ASYMETRIC_MOTION_PARTITION_SUPPORT`（0x10）与 `ASYMETRIC_MOTION_PARTITION_REQUIRED`（0x20）[SDK: um/d3d12umddi.h:18131-18132]（API 一侧同值 [SDK: um/d3d12video.h:7287-7288]）。规范的说明："If bit set, reports support for asymetric motion partition."；"If bit set, asymetric motion partition must be always enabled. If this flag is set, ..._ASYMETRIC_MOTION_PARTITION_SUPPORT is expected to also be set." [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:994-1000]
- 配置标志 `USE_ASYMETRIC_MOTION_PARTITION`（0x10）[SDK: um/d3d12umddi.h:18234]："If set, enables asymetric motion partitioning."，能力答复报告 `_REQUIRED` 时这一位必须带 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1464-1468]。`_0080` 版的配置标志与支持位枚举没有这两项 [SDK: um/d3d12umddi.h:17198-17256]。
- SPS 由宿主写：规范的 SPS 取值表写 `amp_enabled_flag | Based on D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_USE_ASYMETRIC_MOTION_PARTITION` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:2727]。上游 mesa 的前端照此写：答复报告"支持"时保留应用的选择，未报告时去掉这一位，报告"要求"时强加这一位 [参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_enc_hevc.cpp:993-1008]，再按这一位写 `amp_enabled_flag` [参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_encoder_bitstream_builder_hevc.cpp:508]。

本驱动报"支持"、不报"要求"，配置带不带 `USE_ASYMETRIC_MOTION_PARTITION` 都收，硬件的分割方式不变。`_REQUIRED` 位在规范里的定义是 "If bit set, asymetric motion partition must be always enabled" [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:998-1000]，本驱动的配置标志按应用请求取 0 或 1、不恒开，因此入参带这一位时按不支持回答并写 `am-required`，不报"恒开"：

- 驱动只写片 NAL，SPS 里的 `amp_enabled_flag` 由宿主按这一位写（见"宿主的职责"）；片头里没有与这一标志有关的语法元素。
- VEPU580 的帧间 CU 只用 `PART_2Nx2N`，硬件没有分割方式的开关；`PART_2Nx2N` 的 `part_mode` 码字在 `amp_enabled_flag` 为 0 与 1 时都是 "1"，帧内的 `part_mode` 与此标志无关。依据与 MPP 的写法见编码库 `src/rockchip/venc/venc_h265.h` 的 `VENC_H265_EXT_PS` 一段注释。
- 两种取值下硬件写出的片数据相同，按宿主写的 SPS 都能正确解。Vulkan 编码一侧收同一标志的依据相同：开发板实测 FFmpeg `hevc_vulkan` 写 `amp_enabled_flag=1`，60 帧解码 0 错误行，`psnr_y=72.99`。

## H.264 长期参考、MMCO 与 Edge/Chromium D3D12VEA 语义

- **Edge 158 / Chromium D3D12VEA 初始化要求**：`d3d12_video_encode_h264_delegate.cc` 无条件要求 `MaxLongTermReferences >= 1`（:620-623），DPB 要求 `(L1T3 ? 2 : 1) + (Intel ? 1 : 0) + 1`（:625-646），在 RK3588 上缺省 WebRTC（L1T1/L1T2）报 `MaxLongTermReferences = 1`、`MaxDPBCapacity = 2` 即通过；GOP 采用 POC 类型 2（:773），每帧均走片头改写。
- **D3D12 IDR 长期标记约定**：按 DirectX Video Encoding 规范，IDR 帧传 `adaptive_ref_pic_marking_mode_flag = 1` 并带 MMCO 6（`long_term_frame_idx = 0`）表示将当前 IDR 标为长期参考（`long_term_reference_flag = 1`）；驱动在 `venc_d3d12_h264_frame` 里将其归一化为 `LongTermReferenceFlag = 1`、`Adaptive = 0`、`MmcoCount = 0`。
- **VEPU580 片头寄存器（TRM 第 5 章 + MPP 对照）**：
  - `0x03C4`（`H264E_SLICE_REF`，TRM 第 5 章 VEPU580 寄存器表、MPP `hal_h264e_vepu580.c` 的 `vepu580_h264e_cfg_base`）：`bit 0` `rodr_pic_idx`（`idc=2` 时写 `long_term_pic_num`，`idc=0/1` 时写 `abs_diff_pic_num_minus1`）、`bit [2:1]` `list0_rodr`（`1=idc0`、`2=idc1`、`3=idc2`，0 关闭）、`bit [18:3]` `rodr_pic_num`（16 位）；高位 `bit [31:20]` 保留为去块滤镜字段，打包时按位合并。
  - `0x03C8`（`H264E_MARK0`，TRM 第 5 章、MPP `hal_h264e_vepu580.c` 的 `vepu580_h264e_cfg_base`）：`bit 0` `no_output_of_prior_pics_flag`、`bit 1` `long_term_reference_flag`、`bit 2` `adaptive_ref_pic_marking_mode_flag`、`bit [5:3]` `mmco0_op`、`bit [8:6]` `mmco1_op`、`bit [11:9]` `mmco2_op`、`bit [14:12]` `mmco4_pre`（固定写 0，MMCO 4 由通用槽写出）、`bit [31:16]` 存放 `mmco0` 首操作数。
  - `0x03CC` / `0x03D0`（`H264E_MARK1` / `H264E_MARK2`，TRM 第 5 章、MPP `hal_h264e_vepu580.c` 的 `vepu580_h264e_cfg_base`）：每槽 16 位依次存放 `mmco1` 操作数、`mmco2` 操作数以及 `op=3` 的第二操作数 `long_term_frame_idx`。
  - 典型 L1T1 序列：IDR `0x03C4 = 0x00000000`、`0x03C8 = 0x00000002`；P 帧（L0 `{idc=2, ltpn=0}` + MMCO `[4:1, 6:0]`）`0x03C4 = 0x00000006`、`0x03C8 = 0x030000C4`、`0x03CC = 0`、`0x03D0 = 0`。
- **HMFT 描述符兼容**：微软/上游 Mesa HMFT 在 `ReferenceFramesReconPictureDescriptors` 里可能附带当前帧的描述符（其 `FrameDecodingOrderNumber` 等于当前帧且不在 L0 列表里）；`venc_d3d12.c` 的参考一致性核对按当前帧跳过该条目，保证开关打开时 HMFT 路径（`record-hwenc-h264ltr`、`edge-rtc-h264-nosb`）不退化。

## 上板待读回

下列读数在开发板上由编码判据取回，写进 [testing.md](testing.md) 的验证记录。

| 编号 | 事实 | 读哪一行 | 结论 |
|---|---|---|---|
| B6 | mesa 建屏幕时的查询与栅栏共享是否都成功 | 驱动日志里 `OPTIONS`～`OPTIONS4`、`ARCHITECTURE`、`FEATURE_LEVELS` 与计算队列的答复；上游 MFT 的 `CreateSharedHandle`、`OpenSharedHandle` 之后没有失败行 | 未验证 |
| B7 | 码流缓冲的堆与 CPU 读到的片是否完整 | 探针回读解码通过；`psnr_min=` 明细行与同配置的独立编码读数相差不超过 1 dB | 码流缓冲已改在 DEFAULT 堆（见"码流与解析缓冲的堆"），CPU 读经 READBACK 暂存拷出；堆的部分不再待读回，完整性随编码判据核 |
| B8 | 描述成员写回后运行时是否还拒绝，以及 `-venc` 建编码器被运行时在调驱动之前拒绝（`hr=0x80070057`）的原因 | `d3d12probe -vcaps -venc -expect-h264e on -expect-hevce on -debuglayer` 的 `D12P-DBG` 行（调试层消息写拒绝的对象与取值） | 已读回（包 30.0.1121.58）：建编码器的拒收是运行时按配置支持答复逐位核配置标志（40 号缺受限帧内预测支持位、HEVC 没写支持位），32 号不支持的档次回了清零的描述成员；两处都已按"支持位补报与写回、描述原样保留"改正（见前两节） |
