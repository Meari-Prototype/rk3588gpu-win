# JPEG 解码的参考

上级：[JPEG 解码](README.md)。

本文件写 JPEG 解码器状态（`src/rockchip/vcore/VideoJpegState.h`）的判定值与取值：一帧的缓冲规则、DXVA 结构大小、六个 profile 的采样与输出、输出的布局与对齐要求、库的原因码与组库输入的取值。判定逻辑的设计与理由见 [design.md](design.md)；寄存器映像与量化表、霍夫曼表的算式见[解码寄存器库：JPEG 的参考](../../decode-regs/jpeg/reference.md)。

## 1. 缓冲规则与结构大小

六个解码 profile 共用一套规则（`VideoJpegState.h` 的 `JpegBufferSetRule`；判定用 `VideoDecoderState.h` 的 `CheckBufferSet`）：

| 缓冲 | 类型值（DDI） | 结构 | 字节数 | 份数 |
|---|---|---|---|---|
| 图像参数 | 1 | `DXVA_PicParams_MJPEG` | 64 | 恰好一份 |
| 量化矩阵 | 5 | `DXVA_QMatrix_MJPEG` | 512 | 可缺、至多一份 |
| 码流 | 7 | — | — | 恰好一份、非空 |
| 霍夫曼表 | 10 | `DXVA_HuffmanTable_MJPEG` | 2,176 | 可缺、至多一份 |

三个结构都在 dxva.h 的 `#pragma pack(1)` 区内 `[SDK: um/dxva.h]`：64 = 8（宽、高）+ 4（分量数、位深与保留字）+ 4（量化表选择子）+ 32（两处扫描偏移与大小）+ 4（分量号）+ 4（重启间隔与保留字）+ 8（保留字与反馈号）；512 = 4 × 64 × UINT16；2,176 = 2 × 4 × (16 + 256) × UINT8。三个字节数由单测按 `sizeof` 锁定。

类型值取自 DDI 的 `D3D11_1DDI_VIDEO_DECODER_BUFFER_TYPE` `[SDK: um/d3d10umddi.h]`；API 一侧的霍夫曼表类型是 9 `[SDK: um/d3d11.h]`，运行时换算成 DDI 的 10，驱动按 10 收。

没有片控制：本格式的规则 `noSlice` 为真，带了按不收的类型拒（`bufferType`，取值 6）。量化矩阵与霍夫曼表可缺：DXVA 说明页写明主机不给时加速器用 T.81 附录 K 的缺省表 `[参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_huffmantable_mjpeg.md]`。拒绝行的字段名：

| 原因 | 字段 | 取值 |
|---|---|---|
| 图像参数不是恰好一份 / 大小不符 | `pictureParameters.count` / `pictureParameters.size` | 份数 / 给定大小 |
| 量化矩阵多于一份 / 大小不符 | `quantMatrix.count` / `quantMatrix.size` | 份数 / 给定大小 |
| 霍夫曼表多于一份 / 大小不符 | `huffmanTable.count` / `huffmanTable.size` | 份数 / 给定大小 |
| 码流不是恰好一份 / 为空 | `bitstream.count` / `bitstream.size` | 份数 / 0 |
| 不收的类型（片控制 6、宏块层等） | `bufferType` | 类型值 |

## 2. 六个 profile 的采样与输出

采样格式由 profile 定（`JpegSampling`）；输出格式取 profile 行的主输出与第二种输出。

| profile 名 | 采样 | 主输出 | 第二种输出 |
|---|---|---|---|
| `MJPEG 4:2:0` | `VCODEC_JPEG_SAMP_420`（0） | NV12（103） | — |
| `MJPEG 4:2:2` | `VCODEC_JPEG_SAMP_422`（1） | NV12 | YUY2（107） |
| `MJPEG 4:4:4` | `VCODEC_JPEG_SAMP_444`（2） | NV12 | — |
| `JPEG 4:2:0` | `VCODEC_JPEG_SAMP_420`（0） | NV12 | — |
| `JPEG 4:2:2` | `VCODEC_JPEG_SAMP_422`（1） | NV12 | YUY2 |
| `JPEG 4:4:4` | `VCODEC_JPEG_SAMP_444`（2） | NV12 | — |

DXVA 的图像参数没有采样因子，库从码流的 SOF 段读采样比并与 profile 定的值核对：4:2:0 要求第一个分量 H、V 为 2、2，4:2:2 为 2、1，4:4:4 为 1、1，其余两个分量为 1、1；不符按 `SOF` 拒。YUY2 要求三分量与 4:2:2 采样。

宽高的受理范围是两个方向各 16～4096（像素）。

## 3. 输出布局与对齐要求

解码直接写应用的输出表面。NV12 的行距按宽向 256 向上取整，对齐高度按高向 64 向上取整，色度偏移是行距 × 对齐高度；YUY2 的行距是像素宽 × 2 向 256 向上取整。几何关系：

```
NV12:  Pitch = align(宽, 256)，AlignedHeight = align(高, 64)，ChromaOffset = Pitch × AlignedHeight
YUY2:  Pitch = align(宽 × 2, 256)，色度偏移 0
```

常用尺寸的取值（由参考脚本按上面两式计算，单测逐值锁定）：

| 宽 × 高 | NV12 行距 | 对齐高度 | NV12 色度偏移 | YUY2 行距 |
|---|---|---|---|---|
| 16 × 16 | 256 | 64 | 16384 | 256 |
| 227 × 149 | 256 | 192 | 49152 | 512 |
| 807 × 538 | 1024 | 576 | 589824 | 1792 |
| 999 × 749 | 1024 | 768 | 786432 | 2048 |
| 4096 × 4096 | 4096 | 4096 | 16777216 | 8192 |

库对输出的要求（`vcodec_jpeg.c` 的入口核对）：

| 项 | 要求 | 拒绝行的字段名 |
|---|---|---|
| 输出格式 | NV12 或 YUY2；YUY2 另要求三分量与 4:2:2 | `outputFormat` |
| 亮度地址 | 64 字节对齐 | `outputGpu` |
| 行距 | 16 的倍数、不小于 `align(宽, 16)`（YUY2 乘 2）、行距 / 16 不超过 0xFFFF | `outputPitch` |
| 色度偏移 | NV12：16 的倍数且不小于行距 × `align(高, 16)`；YUY2：为 0 | `outputChromaOffset` |

`JpegOutputDesc` 按资源布局的取值先核同样的四项，门槛用对齐高度（不小于库的 `align(高, 16)`）；拒绝时的字段名与库相同，取值是本帧的地址、行距或色度偏移。

## 4. 库的原因码

`vcodec_jpeg_build` 的拒绝码在 `vcodec_jpeg.h`，短名是去掉前缀的码名（`vcodec_jpeg_reason_name`）：

| 码 | 短名 | 含义 |
|---|---|---|
| 1 | `POINTER` | 入参或其中必需的指针为空 |
| 2 | `COMPONENTS` | `numComponents` 不是 1 或 3 |
| 3 | `BIT_DEPTH` | `bitDepth` 不是 8 |
| 4 | `SIZE` | 宽或高不在 16～4096 |
| 5 | `SAMPLING` | 采样格式不是 `VCODEC_JPEG_SAMP_*` |
| 6 | `OUTPUT` | 输出格式、地址、行距或色度偏移不合要求 |
| 7 | `MULTI_SCAN` | `scanSize[1..3]` 有非 0：多扫描 |
| 8 | `ALIGN` | 码流或表缓冲的 GPU 地址未按要求对齐 |
| 9 | `SCAN` | `scanOffset[0]` 处读不出完整的 SOS 段 |
| 10 | `SOS_PARAM` | SOS 的分量数、分量号、Ss/Se/Ah/Al 或表号不支持 |
| 11 | `SOF` | 码流的 SOF 不是基线 8 位，或分量数、采样因子与输入不符 |
| 12 | `QTABLE` | 量化表选择子越界，或选中的量化表全为 0 |
| 13 | `HUFFMAN` | 选中的霍夫曼表 BITS 全为 0 或码字数越界 |
| 14 | `STREAM_TAIL` | 码流缺 EOI 且补不进去 |
| 15 | `WTAB` | 写表的本地核对不通过（另给 `Reg`、`SubCode`） |

拒绝结构同时给 `Field`（出错的字段名）与 `Value`（取值），日志按这两项写。码流与表缓冲的地址要求：码流块 16 字节对齐、表缓冲 64 字节对齐；表缓冲 1,280 字节，量化区在偏移 0、min code 区在 384、值区在 704。

## 5. 组库输入的取值

真实输入是 libjpeg-turbo 的 `testorig.jpg`（227 × 149，4:2:0，基线 8 位），单测用它组一帧。DXVA 输入的取值：

| 字段 | 取值 |
|---|---|
| `width`、`height` | 227、149 |
| `numComponents` | 3 |
| `bitDepth` | 8 |
| `quantizationTableSelector[0..2]` | 0、1、1 |
| `componentIdentifier[0..2]` | 1、2、3 |
| `scanOffset[0]` | 609（SOS 标记在文件里的偏移） |
| `scanSize[0]` | 5161（文件长 5,770 减 SOS 偏移） |

量化矩阵取文件的两张 DQT（Z 字形次序，表号 0、1）。组库输入成功后库给出的熵编码段起点是 623（SOS 段末），码流末尾是 EOI 时 `EoiAppended` 为 0、`Gray` 为 0。

作业槽的块：码流块取缓冲信息报的码流大小（4096 × 4096 时为 25,559,040 字节）再加 16 字节，作为库补 EOI 的余量；辅助块 4,096 字节，1,280 字节的表缓冲放偏移 0。

## 6. 公共层的块与日志行

建解码器的块（`vcore_decode.cpp` 的 `core_build_jpeg`）：四个作业槽各一块码流（缓冲信息报的 25,559,040 字节加 16，即 25,559,056）与一块 4,096 字节辅助块，块合计 102,252,608 字节（解码器堆的同一值）；建块没有静态首写，没有行缓冲、colmv 与原生缓冲。码流块与辅助块的 32 位地址都按 64 字节对齐，辅助块的起点即表缓冲的地址。

结束帧的各行，格式标记为 ` (jpeg)`；同一原因每个解码器只写第一次：

| 情形 | 行 |
|---|---|
| 建解码器成功 | `video: CreateVideoDecoder jpeg <宽>x<高> sampling=<0\|1\|2> stream=<字节数> aux=4096` |
| 尺寸越界 | `video: CreateVideoDecoder jpeg size rejected (object=<对象> field=size value=<宽>x<高> min=16x16 max=4096x4096)` |
| 作业上下文不是主上下文 | `video: CreateVideoDecoder build refused (object=<对象> field=node_job value=<指针>; jpeg formats decode on the home context)` |
| 回调表缺色度填充 | `video: EndFrame REJECT object=<对象> field=chroma_fill value=NULL frame=<帧> slot=<槽> (a 4:0:0 image's chroma plane is filled through the 3D context) (jpeg)` |
| 作业槽不成立 | `video: EndFrame REJECT object=<对象> field=jobSlot value=<槽> slotCount=<数> bitstream=<指针> aux=<指针> frame=<帧> (jpeg)` |
| 缓冲集合不成立 | `video: EndFrame REJECT object=<对象> field=<字段> value=<取值> counts=<图像参数>/<量化矩阵>/<片控制>/<码流>/<霍夫曼表> frame=<帧> slot=<槽> (…) (jpeg)` |
| 输出描述不成立 | `video: EndFrame REJECT object=<对象> field=<字段> value=0x<取值> outputFormat=<DXGI> outputGpu=0x<亮度> outputChroma=0x<色度> outputPitch=<行距> alignedHeight=<对齐高> frame=<帧> slot=<槽> (…) (jpeg)` |
| 码流比码流块大 | `video: EndFrame REJECT object=<对象> field=stream value=<字节数> capacity=<块的大小> frame=<帧> slot=<槽> (…) (jpeg)` |
| 辅助块放不下表缓冲 | `video: EndFrame REJECT object=<对象> field=table capacity=<字节数> required=1280 frame=<帧> slot=<槽> (…) (jpeg)` |
| 映射失败 | `video: EndFrame FAIL object=<对象> field=<stream.cpu\|table.cpu> value=NULL frame=<帧> slot=<槽> (jpeg)` |
| 库拒绝 | `video: EndFrame FAIL object=<对象> field=<库的字段> value=<取值> code=<原因码> (<短名>) reg=0x<偏移> subcode=<子码> frame=<帧> slot=<槽> entries=<写表条目数> stream=<字节数> (jpeg)` |
| 码流缺 EOI、库已补 | `video: EndFrame jpeg appends the end-of-image marker (object=<对象> field=stream.eoi value=1 frame=<帧> slot=<槽> length=<码流字节数>) (jpeg)` |
| 色度填充失败 | `video: EndFrame FAIL object=<对象> field=chromaFill value=failed frame=<帧> slot=<槽> (the 4:0:0 image's chroma plane is not filled; the frame is not submitted) (jpeg)` |
| 一帧完成 | `video: EndFrame jpeg decoder slot=<槽> frame=<帧> fence=<栅栏值> entries=<写表条目数> stream=<字节数> outputFormat=<DXGI> gray=<0\|1>` |

库拒绝行的 `field` 与 `value` 取自 `VCODEC_JPEG_ERROR`，`reg` 与 `subcode` 只在原因为 `WTAB` 时非 0；其它拒绝填 0。补 EOI 的行是诊断行（不是失败），它在灰度图的色度填充之前写。

## 7. D3D11 接线的取值

| 项 | 取值 |
|---|---|
| 收的缓冲类型（DDI） | 1 图像参数、5 量化矩阵、7 码流、10 霍夫曼表；片控制 6 不收 |
| 落点 | 三个 DXVA_MJPEG 结构各一块（64、512、2,176 字节），与其余格式的落点分开 |
| 输出视图的格式 | NV12；4:2:2 的两行另收 YUY2 |
| 输出目标 | NV12：亮度与色度平面的地址、行距；YUY2：唯一平面的地址与行距、色度地址 0 |
| 4:0:0 的色度填充 | 输出视图那一层的 R8G8 色度别名，`pipe->clear_texture` 清成 `(0x80, 0x80)`，清完 flush 并记 3D 的提交点 |
| 输出资源记的栅栏 | 本帧视频栅栏的值与写它的单元（JPEG 为 `RKJPEGD`） |

YUY2 的行距按第 3 节的 `align(宽 × 2, 256)`，一定是 16 的倍数；亮度地址是整份分配的 32 位地址加层距乘层号，映射按页对齐，满足库的 64 字节要求。

色度填充的前置不成立时写一行原因，取第一次。设备没有 pipe 上下文或没有 `clear_texture` 时写：

```
video: chroma fill REJECT object=video decoder field=pipe value=<pipe> clear=<clear_texture> (the fill runs on the 3D context)
```

输出不是 NV12 或色度别名为空时写：

```
video: chroma fill REJECT object=video decoder field=chromaPlane value=<别名> fmt=<DXGI> layer=<层> (a 4:0:0 image fills the chroma plane of an NV12 output surface)
```

这两行由提交路径写；公共层的 `chroma-fill` 失败行（第 6 节）在它们之后写。
