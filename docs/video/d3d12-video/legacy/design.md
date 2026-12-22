# 旧格式与 JPEG 解码的设计

本文件写 D3D12 视频的 VDPU121 六种旧格式与 rkjpegd 六种 JPEG 格式：队列角色、堆与参考、帧参数、原生缓冲到应用表面的拷贝、JPEG 的输出与色度填充、VDPU121 的计数口、格式能力的一致，以及设计选择。格式名、原因短词与日志行见 [reference.md](reference.md)，单测与开发板判据见 [testing.md](testing.md)。

## 概述

十二个解码 profile 分属两个视频单元：

| 单元 | profile |
|---|---|
| VDPU121 | MPEG-2、MPEG-1、MPEG-2 and 1、MPEG-4 Part 2 Simple、MPEG-4 Part 2 Advanced Simple、VP8 |
| rkjpegd | MJPEG 4:2:0、MJPEG 4:2:2、MJPEG 4:4:4、JPEG 4:2:0、JPEG 4:2:2、JPEG 4:4:4 |

MPEG-1 仅由 D3D11 与 D3D9 报告：D3D12 未定义它，报告时新的运行时不返回视频设备（见 [D3D12 视频接口的平台事实](../ddi/platform.md#清单包含-mpeg-1-时不返回视频设备)）。D3D12 下 MPEG-1 的码流使用 MPEG-2 and 1 解码。

旧格式的输出格式是 NV12。JPEG 的主输出格式是 NV12，4:2:2 的两行另收 YUY2。

两个单元与十二个格式的判定、缓冲集合、原生布局、等关键帧与复位窗口的补提在公共层 `src/rockchip/vcore/` 与寄存器库 `src/rockchip/vcodec/`。D3D11、D3D9 与 D3D12 共用这一份，D3D12 一侧仅填录制与执行两个接点：解码器与解码器堆的对象、命令记录、延后段里的整帧次序与结果码沿用[视频解码](../decoder/design.md)（`VID-D12V-DEC`）。本模块因此不改公共层与寄存器库，D3D11 与 D3D9 的行为不变。

解码单元仅写它自己按表面号的原生缓冲，应用表面由驱动在视频作业完成之后写入：旧格式经 W 专用队列上的按行拷贝，JPEG 由单元直接写输出纹理。两者都在解码队列的延后段里执行，不新增 D3D12 对象。

## 格式能力与报出

运行时在交出 `ID3D12VideoDevice` 之前，按解码器计划逐个 profile 核对它在 `DECODE_FORMATS`（`D3D12DDICAPS_TYPE_VIDEO_DECODE_FORMATS`）里报的每个输出格式的格式支持。任一个输出格式的回答缺少解码输出位（`D3D12DDI_FORMAT_SUPPORT_DECODER_OUTPUT`，0x20）时，运行时不交出视频设备，`QueryInterface(IID_ID3D12VideoDevice)` 返回 `E_NOINTERFACE`。

本设备的不变式：每个报出的解码 profile，它的每个解码输出格式在 `pfnCheckFormatSupport` 的回答里都包含解码输出位，以及运行时核对的其余视频位。

配置 A（`VideoEnable`、`VideoAv1`、`VideoLegacy`、`VideoJpeg` 都为 1，`VideoDecodeH264`、`VideoDecodeHevc` 都为 1）的节点映射是 VDPU381 = 1、VDPU981 = 2、VEPU580 没有节点、VDPU121 = 3、RKJPEGD = 4。开发板实测（D3D12 一侧报告 MPEG-1 时）：该配置下 profile 计划报告 18 个 profile，不报告 MPEG-1 时为 17 个；格式能力一侧缺 YUY2 的解码输出位时，两个适配器的 `QueryInterface(ID3D12VideoDevice)` 都返回 `E_NOINTERFACE`（`0x80004002`），驱动日志末笔格式查询是 `pfnCheckFormatSupport: format 107 -> 0x80`。107 是 `DXGI_FORMAT_YUY2`，0x80 是视频处理输入位，缺 0x20。同一查询在补齐之后应包含 0x20，运行时随后继续核对其余格式并返回视频设备。

YUY2 的位按"本设备报出的解码 profile 里有没有收 YUY2 的行"决定，判定由三段组成：

1. 三类判定的输入新增一位 `decode_yuy2_reported`。计划里任一报出的行，其第二种输出格式为 `DXGI_FORMAT_YUY2` 时置 1；仅 MJPEG 4:2:2 与 JPEG 4:2:2 两行满足（`VideoCaps.h` 的 profile 表）。
2. `d3d12_video_classes_judge` 把这一位写进 `struct d3d12_video_classes`。
3. `d3d12_format_support_video_bits` 调 `vfmtIsDecoderOutputForDevice(format, decode_reported, decode_yuy2_reported)`，两个实参都取三类判定。NV12 与 P010 仍按解码类是否报出，YUY2 另要这一位。

JPEG 与 MJPEG 的 4:2:0、4:4:4 共四行不提供 YUY2，这一位对它们没有影响。

现装开关（VDPU381 = 1、VDPU981 = 2，其余单元没有节点，两个专利开关关）下 profile 计划报 3 行：VP9 Profile 0、VP9 Profile 2、AV1。此时 VDPU121 与 RKJPEGD 都没有节点，`decode_yuy2_reported` 为 0，YUY2 不置解码输出位，与改动之前逐位相同。

十二个格式名与 `VideoCaps.h` 的 profile 表同字，见 [reference.md](reference.md) 的"格式名"。

## 队列与角色

解码队列的上下文组按有节点的解码单元建，次序即建立次序：

1. `MAIN`：VDPU381、VDPU121、RKJPEGD 中第一个有节点的单元。
2. `AUX`：VDPU981 的节点，单元 2；要求 VDPU981 与 VDPU381 都有节点。
3. `SHADOW_MAIN`：VDPU381，有节点时。
4. `SHADOW_AUX`：VDPU981，条件同 `AUX`。
5. `SHADOW_LEG`：VDPU121，有节点时。
6. `SHADOW_JPG`：RKJPEGD，有节点时。

后四项各在对应单元有节点时才有；伴随队列与工作线程专用的队列不变。三个可作 `MAIN` 的单元都没有节点时拒绝，原因短语 `no decode unit has a node`；解码类没有能力时仍然拒绝。

`MAIN` 仅承载段起点 P 与"等 X"两步，任何一个解码单元的上下文都能承载。固定在 VDPU381 会使 `VideoEnable` = 0、`VideoLegacy` 与 `VideoJpeg` 为 1 的配置建不了解码队列，而同一配置下 D3D11 能解；`MAIN` 按第一个有节点的单元取，这一配置下落在 VDPU121 或 RKJPEGD 上。

旧格式与 JPEG 的作业仅往影子上下文提交，执行器不往 VDPU121 与 RKJPEGD 直接提交。两者各要一份影子上下文，不建非影子的 `AUX` 式上下文。

角色值仅在枚举末尾追加：`SHADOW_LEG` = 6、`SHADOW_JPG` = 7。两个角色的作业栅栏、工作线程提交可收的角色与后端角色表一同增加；已有的角色值与已上板四种格式的计划逐项不变。

## 堆按格式取角色

解码器堆的 `node_home`（块建在哪个上下文的映射里）与 `node_job`（作业提交到哪个单元）按格式取：

| 格式 | `node_home` | `node_job` |
|---|---|---|
| H.264、HEVC、VP9 | `SHADOW_MAIN` | `SHADOW_MAIN` |
| AV1 | `SHADOW_MAIN` | `SHADOW_AUX` |
| 旧格式六行 | `SHADOW_LEG` | `SHADOW_LEG` |
| JPEG 六行 | `SHADOW_JPG` | `SHADOW_JPG` |

这张表是 `d3d12_video_dec_rules.h` 的纯函数 `d3d12_video_dec_roles_of(codec, &home, &job)`。堆的绑定与执行前的角色核对都查它，两处不会不一致。公共层对旧格式与 JPEG 要求两份角色相同（`VideoCoreDecBuild` 的 `node_job` 核对）：映射、作业槽环与输出栅栏都在同一个单元的上下文上。

执行前的核对在本帧绑定之前：队列的上下文组里没有所需的一个角色时，这一帧不进公共层、不绑定堆，结果记失败，写一行 `field=role` 与角色名、格式名。对应的单元没有节点、建队列时就没有那条影子上下文；能力层在这种情况下不报该格式，应用仍然提交属于调用错误。格式号在表外时写一行 `field=codec` 与格式号取值，录制已按 `codec` 拒过。

## 原生缓冲与参考

旧格式的参考与输出都是按 DXVA 表面号的私有原生缓冲。VDPU121 没有行距与色度地址寄存器，依赖隐含布局：行距 `Pitch` = 宏块宽 × 16，色度紧接亮度。原生缓冲在每一个用到的表面号第一次作当前帧时建一块驱动自有的堆（`VideoCoreDecLegacyNativeFor` 经接点表的 `block_alloc`），块记录是 `struct d3d12_video_dec_block`；一个旧格式堆至多 128 块，1080p 一块 3,133,440 字节。

- 表面号表存的 `Luma` 是原生缓冲的 32 位地址，0 表示这一号没有块。D3D12 的表面号就是参考数组的下标，同一堆里同一号一直对应同一块原生缓冲；号复用时当前帧整块重写。
- 参考不改记：`dec_relabel_refs` 对旧格式与 JPEG 直接返回，不按应用提供的参考纹理重新计算亮度地址。应用提供的参考纹理仅用来确认下标。
- 跨堆参考按 `ref-heap` 拒绝：`ReferenceFrames.hDrvVideoDecoderHeaps[i]` 非空且不是本帧的堆时，这一帧不提交。
- D3D11 一侧"销毁输出视图时按号清项"（`VideoCoreDecLegacyForget`）在 D3D12 不调用。D3D12 没有输出视图，也没有那个销毁时机；表项随解码器堆释放。
- 解绑的等待失败且不是设备丢失时，堆标成"保留地址"（`keep_va` = 1）。拆堆时公共层的块仅摘本层记录、不释放 32 位地址；驱动自有的堆也留着，不调 `unmap32`。

JPEG 没有原生缓冲、表面号与参考帧：硬件按图像参数的宽高，把 NV12 或 YUY2 直接写进输出纹理本帧那一层。

## 录制的帧参数

`pfnDecodeFrame` 按编码格式核四类帧参数的结构大小、种类与份数。录制仅核结构与种类，份数的最终判定在公共层的结束帧（`LegacyBufferSetRule`、`JpegBufferSetRule` 与 `CheckFrameBuffersRule`）。

| 格式 | 图像参数 | 量化矩阵 | 片控制 | 霍夫曼表 |
|---|---|---|---|---|
| MPEG-2、MPEG-1、MPEG-2 and 1 | `DXVA_PictureParameters` | `DXVA_QmatrixData`，可缺、至多一份 | `DXVA_SliceInfo` 的整数倍，恰好一项 | — |
| MPEG-4 Part 2 两种 | `DXVA_PicParams_MPEG4_PART2` | `DXVA_QmatrixData`，可缺、至多一份 | `DXVA_SliceInfo` 的整数倍，恰好一项 | — |
| VP8 | `DXVA_PicParams_VP8` | 不收 | `DXVA_Slice_VPx_Short` 的整数倍，恰好一项 | — |
| JPEG 六行 | `DXVA_PicParams_MJPEG` | `DXVA_QMatrix_MJPEG`，可缺、至多一份 | 不收 | `DXVA_HuffmanTable_MJPEG`，可缺、至多一份 |

JPEG 的帧参数种类：0 图像参数、1 量化矩阵、3 霍夫曼表。种类 2（片控制）按"该格式没有片控制结构"拒绝，原因短词 `slice-size`，取值是这一项的字节数；其余格式出现种类 3 时按 `arg-type` 拒绝，取值是种类。霍夫曼表的字节数不等于结构大小时按 `huff-size` 拒绝，多于一份按 `huff-count` 拒绝。

录制的命令记录包含霍夫曼表的副本：种类 3 的 `pData` 与 `Size` 按种类 1 的写法取用并复制，记录大小加霍夫曼表的字节数。应用在录制返回之后改写原件，副本不变。

MJPEG 与 JPEG 的 D3D12 帧参数用法是无参考调用方：

- D3D12 的 MJPEG 解码没有公开的 DXVA 规范文档；`ext-src/ms-dxva-specs/` 仅有 MPEG-4 Part 2 与 VPx 的规范。
- DirectX-Specs 没有 D3D12 MJPEG 解码的对应文档。
- WDK DDI 文档的帧参数类型页写明每类缓冲由该格式的 DXVA 规范定义；微软 d3d12video 文档的 `D3D12_VIDEO_DECODE_ARGUMENT_TYPE` 页同样写"the values used with the argument type are defined by the DXVA specification for a given codec"。
- D3D11 的 MJPEG 与 JPEG 解码使用同一组 DXVA 结构与份数（`DXVA_PicParams_MJPEG`、`DXVA_QMatrix_MJPEG`、`DXVA_HuffmanTable_MJPEG`，见 [JPEG 解码](../../d3d11-video/jpeg/design.md)）。

编码尺寸与宏块数按格式从图像参数的副本取：MPEG-1/2 取 `wPicWidthInMBminus1 + 1` 与 `wPicHeightInMBminus1 + 1`；MPEG-4 取 `vop_width` 与 `vop_height`；VP8 取 `width` 与 `height`；JPEG 取 `width` 与 `height`，三者按 16 向上取整。JPEG 的 `width` 为 0 时编码尺寸不可得，返回 0。失败的帧取解码器堆的样本宽高（整帧）。

结局码与解码状态：旧格式 `FAILED` 且阶段为 `native-copy` 报 `CONTINUE`（作业已解完、原生缓冲与参考有效，应用表面没有更新，与 `P010` 同一口径）；JPEG `FAILED` 且阶段为 `chroma-fill` 按"其余失败"报 `CONTINUE_SKIP_DISPLAY`（没有提交视频作业）。

### 运行时对图像参数中后处理项的核对

D3D12 运行时在 `ID3D12VideoDecodeCommandList::DecodeFrame` 里先核对图像参数，图像参数要求后处理时不把这一帧交给驱动，命令列表的 `Close` 随后返回 `E_INVALIDARG`（`0x80070057`），驱动日志里没有这一帧的录制行。调试层的说明是 `DecodeFrame: Post processing operations are not supported in D3D12 Video.`（消息号 1110）。核对的函数是 `D3D12Core.dll` 的 `ContainsPostProcessingOptions`，由 `ValidateVideoDecodeFrameArguments` 无条件调用，与驱动的能力回答无关。下表由开发板 `D3D12Core.dll`（10.0.26100，ARM64）中 `ContainsPostProcessingOptions` 的反汇编按微软公开符号读出 [参考: ext-src/ms-d3d12core-board/bin/system32/D3D12Core.dll 的 ContainsPostProcessingOptions，符号 ext-src/ms-d3d12core-board/sym/d3d12core.pdb]；MPEG-2 一行的三项与 D3D11On12 交给 D3D12 之前清掉的字段相同 [参考: ext-src/D3D12TranslationLayer/src/VideoDecode.cpp:697-728]：

| profile | 图像参数结构 | 判为要求后处理的取值 |
|---|---|---|
| `D3D12_VIDEO_DECODE_PROFILE_MPEG2`、`VC1`、`VC1_D2010` | `DXVA_PictureParameters` | `wDeblockedPictureIndex` 不是 `0xFFFF`；`bPicDeblocked & 0x2C` 不为 0；`bPicOBMC` 或 `bPicBinPB` 不为 0 |
| `D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_SIMPLE`、`MPEG4PT2_ADVSIMPLE_NOGMC` | `DXVA_PicParams_MPEG4_PART2` | `wDeblockedPictureIndex` 不是 `0xFFFF`；`unPicPostProc` 不为 0 |

- `MPEG1_AND_MPEG2` 与 MPEG-1 的 profile 不在核对之列：同一份 MPEG-2 码流与图像参数在 `MPEG1_AND_MPEG2` 下能解，在 `MPEG2` 下被拒（开发板实测）。
- D3D11On12 把 D3D11 应用的图像参数交给 D3D12 之前按同一规则改写：去块输出号写 `DXVA_INVALID_PICTURE_INDEX`（`0xFFFF`），清 `bPicDeblocked` 的第 2、3、5 位（去块、去振铃、动态范围缩减）、`bPicOBMC`、`bPicBinPB` 与 `unPicPostProc` [参考: ext-src/D3D12TranslationLayer/src/VideoDecode.cpp:697-728]。
- DXVA 1 的 `DXVA_PictureParameters` 说明页写的是"`bPicDeblocked` 为 0 时 `wDeblockedPictureIndex` 没有意义、必须为 0" [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_pictureparameters.md:64]。D3D11 一路按这一写法能解，D3D12 一路以运行时的规则为准，应用要写 `0xFFFF`。
- 驱动不读这几项：VDPU121 没有去块输出，解码结果只写当前表面号的原生缓冲。因此运行时放行的取值与 D3D11 一路的取值解出同一结果，驱动一侧不需要也不能放宽这一核对。
- `D3D12_VIDEO_DECODE_CONFIGURATION_FLAG_POST_PROCESSING_SUPPORTED` 指的是 `DecodeFrame` 输出参数里的解码时转换（`ConversionArguments`），不是 DXVA 图像参数里的去块与后处理项；两者无关。

## 原生缓冲到应用表面的拷贝

旧格式的拷贝由公共层在 CPU 等到本帧视频栅栏到点之后调 `native_copy`，D3D12 一侧在 W 专用队列上完成。拷贝用内部计算着色器 `video_copy_rows`：一维按行复制，不经过 3D 上下文，也没有状态保存问题。

推常量 32 字节，字段与偏移固定：

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `src` | 源块的 GPU 地址，本趟第一行第一个字 |
| 8 | `dst` | 目的平面的 GPU 地址，本趟第一行第一个字 |
| 16 | `src_pitch` | 源行距，字节，4 的倍数 |
| 20 | `dst_pitch` | 目的行距，字节，4 的倍数 |
| 24 | `row_words` | 每行复制的字数 |
| 28 | `rows` | 行数 |

`local_size` 是 64 × 1 × 1，组数是 `(ceil(row_words / 64), rows, 1)`；调用 `(x, y)` 在 `x < row_words` 且 `y < rows` 时写 `dst[y × dst_pitch / 4 + x] = src[y × src_pitch / 4 + x]`。

`native_copy` 一次派发两趟，两趟录进同一张命令缓冲，最后经 `d3d12_video_worker_cmdbuf_submit_wait` 一次提交并 CPU 等到完成：

- 亮度：`row_words = ceil(宽 / 4)`，`rows = 高`。源是原生块的 `gpu_va`，目的是解码原生输出的平面 0（见下文"目的与后处理的次序"）。
- 色度：`row_words = ceil(2 × ceil(宽 / 2) / 4)`，`rows = ceil(高 / 2)`。源是原生块的 `gpu_va` 加 `ChromaOffset`，目的是同一层的平面 1。

例：1920 × 1080 的亮度是 480 字 × 1080 行、组数 (8, 1080)；色度是 480 字 × 540 行、组数 (8, 540)。175 × 143 的亮度是 44 字 × 143 行，色度是 44 字 × 72 行，源需要的最大字节号 38,015 小于 FrameSize 40,960。

整字拷贝不越界，因为两边的行距都是 4 的倍数，且每行多复制的 0～3 字节落在行距余量里：

- 原生布局的行距 `Pitch` = 宏块宽 × 16，是 16 的倍数；`row_words × 4` 不超过 `Pitch`。
- D3D12 视频纹理的行距按 256 对齐（`vfmtComputeD3d12Layout`），不小于图像宽按 4 字节取整的结果；平面的起点按 4 字节对齐（NV12 的色度偏移是行距 × 对齐高度）。

拷贝之前核对：工作线程存在、源块与 `gpu_va` 非空、解码原生输出可取（资源与布局可取、子资源可拆，或堆内原生面建得出）、宽高非 0、源装得下色度末行末字的字节号、目的行距不小于两趟的 `row_words × 4`、目的的行数够用（亮度行数不大于原生输出的对齐高度，色度行数不大于它的一半，否则按 `dest-height` 拒绝，原因行写出目的行距与行数）、后端三项派发入口存在。失败时写一行原因，旧格式这一帧记 `FAILED`、阶段 `native-copy`、状态 `CONTINUE`；表面号表仍然写回，原生缓冲与参考仍然有效。

### 目的与后处理的次序

拷贝的目的是这一帧的解码原生输出，由 `d3d12_video_dec_native_output` 定，与直方图、解码时转换取的是同一份：

| 帧的输出参数 | 拷贝的目的 |
|---|---|
| 不开转换 | `hDrvOutputTexture2D` 的 `OutputSubresource` 那一层 |
| 开转换，参考纹理非空 | `ConversionArguments.hDrvReferenceTexture2D` 的 `ReferenceSubresource` 那一层 |
| 开转换，参考纹理为空 | 解码器堆自有的堆内原生面（32 位地址） |

次序与 H.264、HEVC 相同：结束帧里视频作业完成，`native_copy` 在 W 专用队列上把原生缓冲拷进原生输出并 CPU 等到完成；结束帧返回之后，后处理（[解码直方图与解码时转换](../histogram/design.md)）再在 W 专用队列上按这一份算直方图、以它为输入做转换，转换写 `hDrvOutputTexture2D`。依据：API 文档写明开转换时输出纹理"will contain the post-conversion output"，参考纹理是"the native decoding output" [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_video_decode_output_stream_arguments1.md:51] [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_video_decode_conversion_arguments.md:55]；直方图按原生输出算的依据见那一份设计的"直方图的口径"。拷贝失败时这一帧的结局不是 OK，后处理不做。

MPEG-4 的 N-VOP（`vop_coded` 为 0）在公共层不调库、不提交视频作业：它先把前向参考的原生块整块复制到当前号的原生块，再调 `native_copy`。整块复制由 `block_copy` 做：两块都是驱动自有块，在 W 专用队列上一次 `cmd_copy_buffer`（源偏移 0、目的偏移 0、字节数 = FrameSize），随后 `submit_wait`。公共层随后调 `native_copy`，次序即调用次序。前向参考没有原生块时公共层按 `REJECTED` 拒绝。

## JPEG 的输出与色度填充

JPEG 的结束帧以 `direct` = 1 取输出目标，写应用纹理本帧那一层：

- NV12：两个平面的地址（资源起点 + 层号 × 层距 + 平面偏移）、行距与对齐高度。
- YUY2：唯一平面（平面 0）的 32 位地址与行距 `row_pitch`，色度地址写 0。YUY2 是单平面打包格式，布局的平面 1 偏移为 0，公共层的输出描述对 YUY2 仅看亮度地址与行距。

YUY2 输出的布局：每行按像素对 `Y0 Cb Y1 Cr` 排，一对像素 4 字节，行距是像素宽的 2 倍按视频资源的行对齐取整；1280×720 的图解进 1280×736 的输出纹理时，驱动日志的布局行是 `format=YUY2 1280x736 layers=1 kind=plain row_pitch=2560 aligned_height=768 plane1_offset=0 slice=1966080`（开发板实测）。驱动的图像是平面 0 的取样别名 `R8G8B8A8_UNORM`（640×736），一个纹素是一对像素。应用按像素描述 YUY2 的拷贝（读回足迹 `physical=1280x736x1 pitch=2560`，开发板实测），纹理拷贝在入口把像素换成别名纹素，见[纹理拷贝的参考](../../../d3d12/draw/texture-copy/reference.md)"打包 4:2:2 格式（YUY2）的像素换算"一段。硬件写出的字节次序与 D3D11 一路相同：两路都由公共层按同一份输出描述（亮度地址与行距）交 rkjpegd [推断]。D3D12 一路的解码作业在开发板上成功（`result=0 status=0`），写出的 YUY2 内容在读回能拷出之后由 `vjpg_ticket267-yuy2` 对 WIC 的 PSNR 核对。

4:0:0 灰度图的硬件仅写亮度，色度平面要预先填成 `(0x80, 0x80)`。`chroma_fill` 在 W 专用队列上用 `CLEAR` 计算着色器把解码原生输出（与旧格式拷贝的目的同一张表：不开转换时是输出纹理那一层，开转换时是参考纹理那一层或堆内原生面；JPEG 直写的就是这一份）的平面 1 整段填 `0x80808080`：

| 项 | 取值 |
|---|---|
| `word_unit[0]` | `0x80808080` |
| `pattern_words` | 1 |
| `word_count` | `row_pitch × aligned_height / 2 / 4` |
| 目的 | 原生输出那一层的起点 + 平面 1 偏移 |

填充的范围是整段 `row_pitch × aligned_height / 2` 字节，包含对齐出来的行；应用不读这些行。227 × 149 是 6,144 字，1920 × 1080 是 278,528 字，4096 × 4096 是 2,097,152 字。

填充在视频作业之前完成：公共层在本帧提交之前调它，D3D12 一侧在 W 专用队列上派发并 CPU 等到完成之后才返回，视频作业随后才提交。填充失败时这一帧记 `FAILED`、阶段 `chroma-fill`、状态 `CONTINUE_SKIP_DISPLAY`，不提交视频作业，应用表面保持旧内容。

色度填充仅对 NV12 输出执行。YUY2 是单平面格式，公共层仅为 NV12 的灰度图调它；YUY2 输出遇到灰度图时公共层的行为不变。

## VDPU121 的计数口

旧格式每次提交之前与 CPU 等到本帧栅栏之后，各读一次 `0xE08` 的 VDPU121 计数快照，由公共层的 `LegacyV121JobJudge` 判出"复位窗口内被内核按不执行延迟完成"。判出时公共层原位重提同一份写表，最多 4 次。没有这条判定，坏码流之后紧接的新解码器首帧会被跳过，复制出的原生缓冲整帧近全 0。

D3D12 一侧的接点是 `VideoCoreOps::v121_counts`：

- 后端视频子表新增一项 `v121_counts(dev, out)`，由 `d3d12_panvk_video_v121_counts` 实现，经后端取 kmod 设备，调 `pan_wddm_kmod_video_v121_counts_read` 读 `0xE08` 的旧格式段。
- 快照有七项：`ok`（LegOk）、`start`（LegStart）、`fail`（LegFail）、`timeout`（LegTimeout）、`fault`（LegFault）、`reject`（LegReject）、`last`（LegLast）。字段序与 kmod 的结构、公共层的 `VideoCoreV121Counts` 相同，两侧各有编译期断言。
- 设备没有 kmod 设备、后端没有这一项或读失败时返回非 0 并把七项清零，公共层按"计数不可用"处理：旧格式仍然解，但识别不出复位窗口内的延迟完成。每个堆写一行 `field=v121Counts` 与原因。

## 限制

- 旧格式的原生缓冲按表面号懒建，一个堆至多 128 块；用到的号数在建堆时未知，堆大小按 128 个号的上界分配。
- 跨堆参考仅支持 VP9。旧格式与 JPEG 的跨堆参考一律拒绝；两者的参考都在本堆的块里，导入没有意义。
- JPEG 的 4:0:0 色度填充仅针对 NV12 输出。YUY2 没有独立的色度平面。
- `keep_va` 为 1 时驱动自有的堆不拆、32 位地址不解映射，由系统在分配销毁时收回。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 报出的 profile 与其输出格式的格式能力回答一致；YUY2 的解码输出位跟"报出了收 YUY2 的 profile"一位 | 运行时在交出视频设备之前逐个 profile 核对输出格式；不一致时整个 D3D12 视频接口不可用。能力回答与 D3D11 同一来源，过滤会在 D3D12 留下一处 D3D11 已有的功能缺口 | 报出的 profile 不改，由运行时拒绝 YUY2 查询；或在 `d3d12_video_caps.c` 不报 JPEG 4:2:2 两行 | 开发板实测（配置 A 报 18 个 profile、`format 107 -> 0x80`、`QueryInterface` 回 `0x80004002`）；`VideoCaps.h` 的 `Yuy2ProfileReported` |
| 解码队列的 `MAIN` 取 VDPU381、VDPU121、RKJPEGD 中第一个有节点的单元 | `MAIN` 仅承载段起点 P 与"等 X"两步，任何一个解码单元的上下文都能承载；VDPU381 关掉而旧格式或 JPEG 开着时仍能建出解码队列 | 固定在 VDPU381：该配置下建不了解码队列，而 D3D11 能解 | [D3D11 旧格式](../../d3d11-video/legacy/design.md)的"D3D11 一侧的接线"第 1 条按格式取主上下文 |
| 旧格式与 JPEG 仅建影子上下文，角色值在枚举末尾追加 | 工作线程仅往影子上下文提交，执行器不往这两个单元直接提交；已有角色值进了日志、单测与诊断，不重排 | 按 `AUX` 建非影子的上下文：没有提交方，白占上下文 | 视频队列的"影子上下文"一节 |
| 堆按格式取两个角色，写成 `d3d12_video_dec_roles_of` 一处 | 绑定与执行前的核对查同一张表，不会不一致；AV1 的一支一般化，不另写三支 | 在绑定与核对两处各写一份格式分支 | 公共层对旧格式与 JPEG 要求 `node_home` 与 `node_job` 相同 |
| 旧格式的参考按表面号读原生缓冲，不改记、不跨堆 | 与 10 位紧凑面、AV1 内部参考面同一口径；MPEG-1/2、MPEG-4 的分辨率仅在序列头或 VOL 处变、VP8 仅在关键帧处变，那时参考已经不用 | 按应用交的参考纹理改记亮度地址：表项存的是块地址，改记没有意义 | [D3D11 旧格式](../../d3d11-video/legacy/design.md)的"表面号表" |
| 原生缓冲到应用表面的拷贝用按行整字复制的计算着色器，在 W 专用队列上两趟派发 | 原生布局的色度是 Cb、Cr 交错、行距 = Pitch，与 NV12 的色度平面逐字节同形，纯按行复制即可；D3D12 没有 3D 上下文的状态保存问题 | D3D11 那样的两次绘制与取样；按行逐次派发一维拷贝着色器 1080 次 | 本文件"原生缓冲到应用表面的拷贝" |
| 拷贝与色度填充的目的取解码原生输出，与直方图、解码时转换都由 `d3d12_video_dec_native_output` 定位 | 开转换时原生输出是参考纹理或堆内原生面，应用的输出纹理是转换的结果；四处各算一遍会在参考纹理为空时分叉（拷贝找不到目的而整帧失败，能力回答却是支持） | 开转换的旧格式与 JPEG 不报直方图与转换：能力回答与 H.264、HEVC 不一致，而次序本来做得到 | 本文件"目的与后处理的次序" |
| MPEG-4 的 N-VOP 用后端 `cmd_copy_buffer` 整块复制前向参考 | 两块都是驱动自有块，后端有缓冲到缓冲的复制入口；随后仍调 `native_copy`，次序即调用次序 | 提交一个不解任何内容的占位作业；或在 CPU 上整块复制 | 寄存器库对 N-VOP 拒 `NOT_CODED` |
| JPEG 的帧参数按 DXVA 的四类结构收，片控制不收，霍夫曼表可缺、至多一份 | 与 D3D11 同一组结构与份数；D3D12 没有另定 MJPEG 的规定，按 DDI 与 API 的原文由 DXVA 规范定义 | 要求霍夫曼表必交；或交多份时取第一份 | WDK DDI 文档的帧参数类型页、微软 d3d12video 文档的 `D3D12_VIDEO_DECODE_ARGUMENT_TYPE` 页 |
| JPEG 直接写输出纹理；4:0:0 的色度平面在视频作业之前填整段 | 单元本来就能写 NV12 或 YUY2；填整段比仅填可见区简单，多写的是对齐出来的行，应用不读 | 仅填可见区：要按码流高度计算范围，边界多一处判定 | 公共层在提交之前调 `chroma_fill` |
| VDPU121 的计数口接到公共层，读失败按"不可用"处理 | 复位窗口内的延迟完成是开发板查明的必要行为；同一硬件、同一内核，D3D12 不接会重现整帧近全 0 的故障 | 不接这一项；或读失败时拒绝旧格式 | [D3D11 旧格式](../../d3d11-video/legacy/design.md)的"公共层的结束帧"末段 |
| 旧格式 `native-copy` 失败报 `CONTINUE`，JPEG `chroma-fill` 失败报 `CONTINUE_SKIP_DISPLAY` | 前者作业已解完、原生缓冲与参考有效，应用表面没有更新；后者没有提交视频作业，画面不可信 | 一律报 `CONTINUE_SKIP_DISPLAY`：应用会丢弃本来可以继续的参考帧 | 本文件"录制的帧参数"的结局码一段 |

### 与参考实现不同之处

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 旧格式的参考读按表面号的原生缓冲，不改记 | VDPU121 没有行距与色度地址寄存器，仅能读写隐含布局；应用提供的参考纹理仅用来确认下标 | D3D11On12 仅在 D3D11 一侧管参考：解码输出就是参考纹理 | [D3D11 旧格式](../../d3d11-video/legacy/design.md)的"概述"；[参考: ext-src/D3D12TranslationLayer/src/VideoDecode.cpp:48-121] |
| 视频单元写原生缓冲，W 专用队列的计算着色器复制进应用表面 | 有命令处理器的厂商由引擎直接写应用表面；本驱动的视频单元没有这条路径 | 由引擎直接写应用表面 | 无参考 |
| 一个按行整字复制的计算着色器 | D3D11 一侧的拷贝是 3D 上下文的两次绘制；D3D12 一侧没有 3D 上下文的状态保存问题 | 按 D3D11 用两次绘制与取样 | 本文件"原生缓冲到应用表面的拷贝" |
| 不清项 | D3D11 一侧销毁输出视图时按号清项；D3D12 没有输出视图，号的语义是参考数组的下标 | 按 D3D11 在销毁时按号清项 | 本文件"原生缓冲与参考" |
| `CLEAR` 计算着色器填平面 1 整段 | D3D11 的 JPEG 色度填充用 `clear_texture`；D3D12 没有 3D 上下文，`CLEAR` 已是本前端的缓冲 UAV 清除路径 | 按 D3D11 用 `clear_texture` | 本文件"JPEG 的输出与色度填充" |
| 解码队列按有节点的单元建影子上下文，`MAIN` 不固定在 VDPU381 | D3D11 的解码设备有固定的 VDPU121、RKJPEGD 上下文；D3D12 的上下文属于队列，仅能按节点建 | 按 D3D11 固定两个单元的上下文 | 本文件"队列与角色" |
