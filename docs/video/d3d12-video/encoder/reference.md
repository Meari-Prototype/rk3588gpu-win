# 视频编码的参考

本文件写编码的对外接口、六个设备项与两个列表项的拒绝原因、不透明元数据的逐字段布局、工作线程的日志行、码率参数的换算表，以及提交私有数据与 0xE0A 的取结果。设计与依据见 [design.md](design.md) 与 [platform.md](platform.md)。

表里的"日志行"是源码中格式串的原文，`%p`、`%u`、`%llu` 等按 printf 的口径解释。带"同一原因只写第一次"的行由日志模块按原因键去重，之后只计数。

## 对外接口

| 接口 | 作用 |
|---|---|
| `pfnCalcPrivateVideoEncoderSize`、`pfnCreateVideoEncoder`、`pfnDestroyVideoEncoder`（`_0082_0`） | 编码器对象的大小、建与拆 |
| `pfnCalcPrivateVideoEncoderHeapSize`、`pfnCreateVideoEncoderHeap`、`pfnDestroyVideoEncoderHeap`（`_0080_2`） | 编码器堆对象的大小、建与拆 |
| `pfnEncodeFrame`（`_0082_0`） | 一帧的录制，追加一条 `ENCODE_FRAME` 记录（需要时另加两段伴随段） |
| `pfnResolveEncoderOutputMetadata`（`_0082_0`） | 解析的录制，只录一段伴随段（96 字节拷贝） |
| `pan_wddm_kmod_video_enc_result` | 按用户序号经 Escape 0xE0A 取回一帧的结果；出参核对见 `pan_wddm_kmod_video_enc_result_check` |

纯函数与常量在 `d3d12_video_enc_layout.h`（能力答复与资源模块共用）、`d3d12_video_enc_rules.h`（编码能力 15 类、建对象与录制共用的原子判定、码率参数换算与综合查询汇总）与 `d3d12_video_enc.h`（录制与执行共用）：编码器堆 L0 字节数（输入副本面、H.264 POC 类型 2 暂存、元数据暂存与临时重建帧区之和）、输入布局、重建帧每片布局、输入直读判定、码率换算、元数据大小。单测直接调用这些接口。

## 建编码器的拒绝

格式：`pfnCreateVideoEncoder: invalid argument: %s=%llu (0x%llx): %s, return E_INVALIDARG (0x80070057)`，`%s` 第一处是字段名，第二处是英文原因短语。

| 次序 | 对象或字段 | 拒绝条件 |
|---|---|---|
| 1 | `hDevice`、`pArgs`、私有内存 | 任一为空 |
| 1 | `NodeMask`、`Flags` | `NodeMask` 不是 0 或 1；`Flags` 不是 `NONE` |
| 2 | `EncodeCodec`、`EncodeProfile` | 标准不是 H.264 或 HEVC；profile 描述的大小或指针与标准不符 |
| 3 | `InputFormat` | 不是 NV12 |
| 3 | `MaxMotionEstimationPrecision` | 不是 `MAXIMUM` 或 `QUARTER_PIXEL` |
| 4 | `CodecConfiguration` | 大小或指针与标准不符；编码库的 `venc_d3d12_h264_ps` / `venc_d3d12_hevc_ps` 拒绝（原因写库的短名与原因码） |
| 5 | 能力 | `d3d12_video_classes_judge` 判该标准没有能力，原因行写出编码开关名 |

## 建编码器堆的拒绝

第 2～5 条与 39 号能力查询 `ENCODER_HEAP_SIZE` 是同一核对（`d3d12_video_enc_rule_heap`），能力查询对同一描述回 `IsSupported = FALSE`，原因行为 `pfnGetCaps(video): Type=39: encode query not supported (<原因>) <字段与取值>`，原因短词依次是 `flags`、`profile`、`level-desc`（level 描述与标准不符）、`level`（级别或 tier 不支持）、`resolution-count`、`resolution-list`（`pResolutionList` 为空）、`resolution`（尺寸不合布局）、`level-for-resolution`。每种原因的短词不同，各写第一次。建堆的 `level-for-resolution` 一行写明帧率与码率只由综合查询（第 41、45 类）核对，建堆与录制不核。

| 次序 | 对象或字段 | 拒绝条件 |
|---|---|---|
| 1 | 设备、参数、私有内存、`NodeMask` | 任一为空；`NodeMask` 不是 0 或 1 |
| 2 | `EncodeCodec`、`Flags` | 标准不是 H.264 或 HEVC；`Flags` 不是 `NONE` |
| 2 | `EncodeProfile`、`EncodeLevel` | 大小或指针与标准不符；编码库拒绝 profile；`venc_d3d12_h264_level_idc` / `venc_d3d12_hevc_level_idc` 拒绝 level；编码库的 `ps` 入口拒绝 profile、level 与 tier（填入缺省 CU、TU 与深度调用） |
| 3 | `ResolutionsListCount`、`pResolutionList` | 项数不是 1（本驱动不报 `RESOLUTION_RECONFIGURATION_AVAILABLE`）；指针为空 |
| 4 | 分辨率 | 不是 64×64～4096×2304、不是偶数、行距排不下 |
| 5 | `EncodeLevel` 与分辨率 | 请求的级别容纳不下这一项的帧大小或边长；原因行写出级别、编码标准、尺寸与该尺寸的最低级别：`pfnCreateVideoEncoderHeap: invalid argument: EncodeLevel=<级别>, Codec=<标准>, resolution=<宽>x<高>: the frame size needs level <最低级别> or higher …` |
| 6 | 能力 | 同建编码器的第 5 条 |
| 7 | 内部块 | kmod 分配失败（内存不足回 `E_OUTOFMEMORY`，其余回 `E_INVALIDARG`），已建的块按相反次序拆掉 |

## `EncodeFrame` 录制的拒绝

格式：`pfnEncodeFrame: invalid argument: %s=%llu (0x%llx): %s, return E_INVALIDARG (0x80070057)`；针对资源时行首改为 `pfnEncodeFrame: invalid argument: <资源名> %p: <字段>=…`。编码库的拒绝写库的短名与原因码。

| 次序 | 字段 | 拒绝条件 |
|---|---|---|
| 1 | `hEncoder`、`hVideoEncoderHeap` | 对象没有建出（魔数不符）；两者的编码标准或 profile 不同 |
| 1 | `pInputStreamArguments`、`pOutputStreamArguments` | 任一为空 |
| 2 | 序列控制 | 子区域方式不是 `FULL_FRAME`；目标分辨率不在堆的清单里；序列标志带 `RATE_CONTROL_CHANGE` 以外的位；帧内刷新不是 `NONE`；GOP 的大小或指针与标准不符（GOP 的取值在换算一步核） |
| 2 | 码率模式与参数 | 模式不是 `ABSOLUTE_QP_MAP`、CQP、CBR、VBR（`ABSOLUTE_QP_MAP` 按固定 QP 处理）；CQP 的三个 QP 超出 0～51；标志带 `ENABLE_QP_RANGE`、`ENABLE_INITIAL_QP`、`ENABLE_DELTA_QP` 以外的位（`FRAME_ANALYSIS`、`MAX_FRAME_SIZE`、`VBV_SIZES`、`EXTENSION1_SUPPORT`、`QUALITY_VS_SPEED` 等）；标志带 `ENABLE_DELTA_QP` 时图像控制须带 QP 图（核对见[编码扩展的参考](../encode-ext/reference.md)的"QP 图的核对与拒绝"）；码率超过 32 位；编码库的 `venc_rc_check_config` 拒绝 |
| 3 | 换算 | P 帧的 L0 下标不小于描述符个数（描述符的个数没有上限）；`venc_d3d12_h264_ps` / `venc_d3d12_hevc_ps` 或 `venc_d3d12_h264_frame` / `venc_d3d12_hevc_frame` 拒绝（`VideoEncodeH264Ltr` 缺省开，打开时拒收空指针、超过 3 条 MMCO、超过 1 条有效 L0 修改、非法 `op`/`idc` 或 L0 与描述符不一致；键里显式写非 1 关闭时 H.264 一律拒收 MMCO、L0 修改与长期参考）；HEVC 的 `slice_pic_parameter_set_id` 不是 0 |
| 4 | 输入纹理 | 没有建出；带 `VIDEO_ENCODE_REFERENCE_ONLY`（0x1000）标志（编码规范要求输入帧可供管线其他部分使用，不得带此标志；先于格式与尺寸核对，原因行写出资源指针与 `Flags` 原值）；不是 NV12 平面纹理；宽高与目标分辨率不同；子资源越界 |
| 4 | 码流缓冲 | 没有建出；不是缓冲；`Offset` 不是 8 的倍数；`Offset` 不小于缓冲宽度 |
| 4 | 重建帧 | 置有 `USED_AS_REFERENCE_PICTURE` 时未创建（未置 `USED_AS_REFERENCE_PICTURE` 的帧允许为空，导向堆内临时重建帧区）；传入资源时缺少 `VIDEO_ENCODE_REFERENCE_ONLY` 标志、每片字节数小于堆的重建帧合计或子资源越界 |
| 4 | P 帧的参考 | 参考表为空或 `hDrvTexture2Ds` 为空（`pSubresources` 允许为空，按子资源 0 计）；描述符指向表外；缺少 `VIDEO_ENCODE_REFERENCE_ONLY` 标志；每片字节数小于合计；子资源越界 |
| 4 | 不透明元数据缓冲 | 没有建出；不是缓冲；`Offset` 不是 8 的倍数；`Offset` 加 152 字节越过缓冲宽度 |
| 5 | 输入直读 | 不拒绝：不能直读时照录这一条，执行时先拷进副本面（原因行见"直读行"） |

## 解析录制的拒绝

| 次序 | 字段 | 拒绝条件 |
|---|---|---|
| 1 | 录制态、列表有设备、两个入参 | 列表不在录制态；列表没有设备；入参为空 |
| 2 | `EncoderCodec` | 不是 H.264 或 HEVC（AV1 与表外取值拒绝） |
| 3 | 不透明缓冲 | 不是缓冲；`Offset` 不是 8 的倍数；`Offset` 加 152 字节越界 |
| 4 | 可读缓冲 | 不是缓冲；`Offset` 不是 8 的倍数；`Offset` 加 96 字节越界 |

分辨率、profile 与输入格式不核，只写进详细日志。

## 不透明元数据的布局

大小 152 字节，八字节对齐。前 96 字节与可读布局逐字节相同；之后的诊断字段只进驱动日志与单测。

| 偏移 | 字段 | 字节 | 含义 |
|---|---|---|---|
| 0 | `EncodeErrorFlags` | 8 | 无错 0，否则 0x1 |
| 8 | `AverageQP` | 8 | QP 和 ÷ 块数，四舍五入；出错时 0 |
| 16 | `IntraCodingUnitsCount` | 8 | 0 |
| 24 | `InterCodingUnitsCount` | 8 | 0 |
| 32 | `SkipCodingUnitsCount` | 8 | 0 |
| 40 | `AverageMotionEstimationXDirection` | 8 | 0 |
| 48 | `AverageMotionEstimationYDirection` | 8 | 0 |
| 56 | `EncodedBitstreamWrittenBytesCount` | 8 | 本帧片 NAL 的字节数（POC 类型 2 时取改写后的长度）；出错时 0 |
| 64 | `WrittenSubregionsCount` | 8 | 1 |
| 72 | `SubregionSize` | 8 | 同字节数；出错时 0 |
| 80 | `SubregionStartOffset` | 8 | 0 |
| 88 | `SubregionHeaderSize` | 8 | 0 |
| 96 | `Verdict` | 4 | 0xE0A 的判定：1 完成、2 失败、3 超时、4 页错误 |
| 100 | `Reason` | 4 | 结果判定的原因码；片头改写的原因码从 0x100 起 |
| 104 | `Raw[9]` | 36 | 0x02C、0x4000、0x4004、0x4008、0x400C、0x4020、0x402C、0x4030、0x4034 的原值 |
| 144 | `UserSeq` | 8 | 提交时写进 `RKG_VID_SUB_ENC_PRIV` 的用户序号 |

QP 的块数取编码库的结果换算：H.264 是编码宽高按 16 取整后的宏块数，HEVC 是编码尺寸的 8×8 块数（`CodedW ÷ 8 × CodedH ÷ 8`）。

## 码率参数的换算

| D3D12 的字段 | 编码库的 `VENC_RC_CFG` | 说明 |
|---|---|---|
| `Mode = CQP` | 不写 | 三个常数 QP 直接进写表；帧内取 `ConstantQP_FullIntracodedFrame`，P 帧取 `ConstantQP_InterPredictedFrame_PrevRefOnly` |
| `Mode = CBR` | `Mode = VENC_RC_MODE_CBR`，`TargetBps = TargetBitRate` | |
| `Mode = VBR` | `Mode = VENC_RC_MODE_PEAK_VBR`，`TargetBps = TargetAvgBitRate`，`PeakBps = PeakBitRate` | |
| `TargetFrameRate` | `FpsNum`、`FpsDen` | 收 0 时拒绝 |
| 标志 `ENABLE_INITIAL_QP` 的 `InitialQP` | `QpInit` | 不带时取 `VENC_RC_QP_AUTO` |
| 标志 `ENABLE_QP_RANGE` 的 `MinQP`、`MaxQP` | `QpMinI`、`QpMaxI`、`QpMinP`、`QpMaxP` | 不带时取编码库的缺省范围 10～51 |
| — | `QpDeltaIp = 2` | I/P 差的缺省（MPP 编码工具的缺省） |
| 序列控制的 `GOPLength` | `GopLen` | 0 表示只有首帧是 I |
| 目标分辨率 | `Width`、`Height` | |

换算出错在录制时置列表错误：码率模式不是 `ABSOLUTE_QP_MAP`、CQP、CBR、VBR 之一（`ABSOLUTE_QP_MAP` 按固定 QP 处理，帧 QP 取图的均值）；标志带 `ENABLE_FRAME_ANALYSIS`、`ENABLE_MAX_FRAME_SIZE`、`ENABLE_VBV_SIZES` 之一；码率超过 32 位；编码库拒绝。QP 图本身的核对（项数、指针、取值范围）见[编码扩展的参考](../encode-ext/reference.md)。

## 提交私有数据与 0xE0A

编码作业的提交私有数据是 `RKG_VID_SUB_ENC_PRIV`，16408 字节：

- 0 起是 `RKG_VID_SUB_PRIV_VEPU580` 的写表，16400 字节（16 字节固定头加 2048 项、每项 8 字节）；
- 16400 是 8 字节用户序号，用户态每次提交前写，内核不改。

解码与视频处理的提交私有数据是 `RKG_VID_SUB_PRIV`，3088 字节（16 字节头加 384 项）；编码不用它。写表头里的格式号 H.264 编码为 0x100、HEVC 编码为 0x101；节点单元号为 3（VEPU580）。

0xE0A（`RKGPU_ESC_VIDEO_ENC_RESULT`）的入参是用户序号（`rkgpu_esc_video_enc_result_in`，16 字节：偏移 0 的 `seq` 与偏移 8 的 `reserved`，后者填 0、驱动不核），上下文句柄不在结构里，随 Escape 的独立参数给出（`pan_wddm_kmod_video_enc_result(dev, hcontext, seq, …)`，传输层把它传给 `d12_escape(ctx, args, hcontext)`）。出参是 `rkgpu_video_enc_result`（64 字节）：`Size`、`Version`、`Fence`、`Verdict`、0x02C 与八个寄存器的读数（0x4000、0x4004、0x4008、0x400C、0x4020、0x402C、0x4030、0x4034）、`ReadOk` 与用户序号。用户序号 0 表示不取结果；内核的结果环 16 项，按用户序号找回对应的一项。出参的 `Size`、`Version` 与 `UserSeq` 由 `pan_wddm_kmod_video_enc_result_check` 核对，不符时写字段与取值。

## 工作线程的日志行

| 日志行（原文） | 含义 |
|---|---|
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: frame done, %u bytes, average QP %u, verdict %u` | 一帧完成（详细日志）：字节数、平均 QP 与 0xE0A 的判定 |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: %s failed: HRESULT 0x%08lx, verdict %u, reason code %u; the frame metadata carries error flag 0x%x` | 执行的一步失败：`%s` 取 `submit`、`wait fence`、`0xE0A result`、`rate control` 等；元数据置错误位，本段仍然信号 X |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: venc_h264_build_ext failed: code %u (%s), field %s value %u; the frame metadata carries error flag 0x%x` | 写表被拒（HEVC 同一行写作 `venc_h265_build_ext`） |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: venc_h264_finish_ext failed: code %u (%s), field %s value %u, verdict %u; the frame metadata carries error flag 0x%x` | 结果判定不通过（HEVC 写作 `venc_h265_finish_ext`） |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: venc_h264_slice_poc2 failed: code %u (%s), field %s expected %u actual %u; the encoder wrote %u bytes into the %llu byte staging half, the rewritten slice capacity is %u bytes; the frame metadata carries error flag 0x%x` | 片头改写逐帧比对硬件写出的参考修改/MMCO 与请求不符（`VENC_H264_POC2_REJ_REFMARK`）：写出字段名、期望值与硬件实际值，元数据 `Reason = 0x100 + VENC_H264_POC2_REJ_REFMARK` |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: venc_h264_slice_poc2 failed: code %u (%s), field %s value %u; the encoder wrote %u bytes into the %llu byte staging half, the rewritten slice capacity is %u bytes; the frame metadata carries error flag 0x%x` | 片头改写其余原因被拒：原因短名、字段、取值、编码核写入的字节数与容量 |
| `pfnEncodeFrame: h264 refmark frame_type=%u nonref=%u templayer=%u fn=%u poc=%u l0desc=%u adaptive=%u mmco=[%s] mod=[%s] ltrflag=%u nopp=%u sessfn=%u maxlt=%u ltmask=0x%x%s` | `VideoEncodeH264Ltr` 打开时每帧一行（详细日志）：本帧请求的参考标记与本会话的长期参考状态。`sessfn` 是本会话已记过的帧数（0 = 重建之后还没有 IDR）、`maxlt` 是 `MaxLongTermFrameIdx + 1`、`ltmask` 是哪几个长期帧索引上有图；`(non-reference marking ignored)` 表示非参考帧的标记按规范忽略 |
| `pfnEncodeFrame: invalid argument: %s=%llu (0x%llx): %s (SESSION, code %u), return E_INVALIDARG (0x80070057)` | 本帧与本会话的长期参考状态对不上：字段 `FrameType`（本会话还没有 IDR 就来了 P 帧）、`long_term_pic_num`（L0 修改或 MMCO 2 指向本会话没建立的索引）、`long_term_frame_idx`（MMCO 3/6 的索引超出 `MaxLongTermFrameIdx`） |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: CPU wait timed out after %u ms, the result verdict is %u` | CPU 等提交超时（仍发一次 0xE0A） |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: %s failed, the frame is not fed into the rate control model` | 失败的一帧不进码率模型；`%s` 取 `build`、`submit`、`wait fence`、`result read`、`finish`、`result conversion`、`slice header rewrite` |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: cannot read the encoding result: kmod device %p, shadow context 0x%llx; the frame metadata carries error flag 0x%x` | 没有 kmod 设备或影子上下文句柄为 0 |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: POC type 2 slice rewritten, %u bytes from the encoder, %u bytes after the rewrite, capacity %u` | 改写通过（详细日志） |
| `pfnEncodeFrame: encoder %p heap %p: frame %u overshot target (%llu bits vs %lld target bits), re-encoding with QP %u -> %u` | 单帧首遍位数超标触发重编（详细日志）：帧序号、首遍位数、目标位数与重编前后的帧 QP |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: venc_rc_reencode rejects the result: code %u (%s), field %s value %llu; keeping the first pass` | 超标重编判定拒绝首遍结果（同一原因只写第一次），保留首遍结果 |

录制时的详细日志（不参与"同一原因只写第一次"）：

| 日志行（原文） | 含义 |
|---|---|
| `pfnEncodeFrame: encoder %p heap %p recorded: codec %u, %ux%u, frame type %u, POC %u, frame number %u, reference descriptor %u (resource %u), bitstream offset %llu, metadata offset %llu, input direct %d` | 一条编码记录录成；最后一项是本帧的直读结论 |
| `pfnEncodeFrame: the input resource %p is copied into the encoder heap: luma %llu bytes at offset 0, chroma %llu bytes at offset %llu, row pitch %llu` | 输入拷贝一段（行距相同）；行距不同时改写为 `… copied into the encoder heap row by row: source pitch %llu, destination pitch %llu, width %u, %llu luma rows, %llu chroma rows` |
| `pfnEncodeFrame: the metadata of slot %u (offset %llu) is copied to the metadata resource %p at offset %llu` | 元数据的伴随拷贝录成 |
| `pfnEncodeFrame: the POC type 2 staging half (offset %llu) is copied to the bitstream resource %p at offset %llu, %llu bytes of the staging and application capacity; the metadata carries the rewritten length` | POC 类型 2 的片拷贝录成 |

直读判定的日志行与原因短语（日志行同一原因只写第一次）：

| 日志行（原文） | 含义 |
|---|---|
| `pfnEncodeFrame: the input is copied into the encoder heap: resource %p, resource offset %llu, %ux%u, row pitch %llu (the codec reads %u aligned luma rows and half as many chroma rows), luma ends at %llu, chroma starts at %llu and ends at %llu, the mapping is %llu bytes; reason: %s` | 输入不能直读：资源指针、资源在映射里的偏移、宽高、行距、编码核按库对齐读的行数、亮度与色度读到的末尾、映射大小与原因短语。色度起点一项写资源内的平面偏移，两个末尾都含资源偏移 |

`%s` 取下面四个原因短语之一：

| 原因短语（原文） | 含义 |
|---|---|
| `the row pitch is not a multiple of the codec stride alignment` | 行距不是编码库对齐的倍数 |
| `the luma plane ends past the mapping` | 亮度读到的末尾越过映射 |
| `the chroma plane ends past the mapping` | 色度读到的末尾越过映射 |
| `the codec layout rejects the size or the row pitch` | 编码库拒绝这个宽高或行距 |

## 建成行

| 日志行（原文） | 含义 |
|---|---|
| `pfnCreateVideoEncoder: encoder %p created: codec %u, profile %u, input format %u, configuration flags 0x%x, direct %u, deblock %u, the GOP and the level are checked at record and at heap creation` | 编码器建成；GOP 与 level 的核对位置 |
| `pfnCreateVideoEncoderHeap: encoder heap %p created: codec %u, profile %u, level %u, tier %u, %u resolution(s), largest %ux%u, input face %llu bytes at stride %u, heap block %llu bytes, recon slice %llu bytes, ROI slot %llu bytes (%u x %u blocks), input block CPU %p va32 0x%llx buffer %p, POC type 2 block CPU %p va32 0x%llx buffer %p, metadata block CPU %p va32 0x%llx buffer %p, ROI block CPU %p va32 0x%llx buffer %p` | 编码器堆建成；四块内部块的三个视图、ROI 配置块一槽的字节数与图块数、重建帧每片的合计 |
