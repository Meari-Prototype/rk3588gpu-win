# 编码扩展的参考

本文件写编码扩展的对外接口、QP 图的核对与拒绝、配置块与两槽的大小、0xE0A 版本 3 的出参布局、统计的掩码与日志行。设计与依据见 [design.md](design.md) 与 [platform.md](platform.md)。

表里的"日志行"是源码中格式串的原文，`%p`、`%u`、`%llu` 等按 printf 的口径解释。带"同一原因只写第一次"的行由日志模块按原因键去重，之后只计数。

## 对外接口

| 接口 | 作用 |
|---|---|
| `pfnEncodeFrame`（`_0082_0`） | 录制一帧；图像控制的 `QPMapValuesCount` 与 `pRateControlQPMap` 在这里核对并复制进命令记录，码率模式 `ABSOLUTE_QP_MAP` 与码率标志 `ENABLE_DELTA_QP` 在这里起作用 |
| `pfnResolveEncoderOutputMetadata`（`_0082_0`） | 解析的录制不变；可读元数据的 `IntraCodingUnitsCount`、`InterCodingUnitsCount` 由执行时的换算填入 |
| `pfnGetCaps` 第 36 类 | 编码器码率模式：CQP、CBR、VBR 支持，QVBR 不支持；`ABSOLUTE_QP_MAP` 在启用的视频特性版本不低于 41（或没有启用记录）时支持，否则不支持 |
| `pfnGetCaps` 第 39 类 `ENCODER_HEAP_SIZE` | `MemoryPoolL0Size` 含 ROI 配置块的两槽 |
| `pfnGetCaps` 第 34 类 | 输出分辨率的范围：64×64～4096×2304，两者的倍数要求为 2 |
| `pfnGetCaps` 第 41、45、54 类 | 报告 QP 图时支持位 0x343（`_0080_2` 为 0x43），每分辨率限值的 `QPMapRegionPixelsSize` 两种标准都报 16；不报告时支持位 0x303（`_0080_2` 为 0x03）、块边长 0，`ABSOLUTE_QP_MAP` 判验证位 0x20，`ENABLE_DELTA_QP` 判验证位 0x40。第 54 类另见 [design.md](design.md) 的能力答复表 |
| `venc_roi_size` | 一槽配置块的大小：`MapW`、`MapH`（16×16 图块的列数与行数）、`BaseBytes`、`QpBytes`、`QpStride` |
| `venc_roi_build` | 按图生成基础块与 QP 块；先清零，再按块写值 |
| `venc_roi_reason_name` | 原因码的短名：`POINTER`、`CODEC`、`WIDTH_MIN`、`WIDTH_MAX`、`HEIGHT_MIN`、`HEIGHT_MAX`、`WIDTH_ODD`、`HEIGHT_ODD`、`COUNT`、`BASE_CAP`、`QP_CAP`、`ADJUST` |
| `d3d12_video_enc_rule_qpmap_blocks` | 期望项数 `ceil(宽/16) × ceil(高/16)` |
| `d3d12_video_enc_rule_qpmap` | QP 图的核对：结论、拒绝的字段、期望与实际项数、越界项的下标与取值、绝对模式的帧 QP |
| `d3d12_video_enc_roi_layout` | 一槽的布局：图块数、两块的实际字节数、两块在槽内的偏移、槽的字节数 |
| `d3d12_video_enc_heap_bytes` | 编码器堆的 L0 字节数，含 ROI 的两槽 |
| `d3d12_video_enc_heap_roi_block`、`d3d12_video_enc_heap_roi_layout` | 只读查询：ROI 块的三个视图与布局 |
| `d3d12_video_enc_heap_roi_acquire`、`d3d12_video_enc_heap_roi_release`、`d3d12_video_enc_heap_roi_free` | 两槽的取、还与空闲数；取槽的上限 2500 ms |
| `pan_wddm_kmod_video_enc_result` | 0xE0A 取结果，出参 96 字节；内核给出 `Version` 2 或 3，原样交出 |
| `RkgpuVencResultFill`、`RkgpuVencResultEscOut` | 内核填一项结果；按出参容量交出版本 3 的 96 字节或版本 2 的 64 字节 |

纯函数与常量分在三个头文件：`d3d12_video_enc_rules.h`（支持位、码率标志、期望项数与核对）、`d3d12_video_enc_layout.h`（ROI 一槽的布局与堆的 L0）、`venc_roi.h`（配置块的大小与生成）。单测直接调用这些接口。

## QP 图的核对与拒绝

录制时的判定次序：

| 次序 | 字段 | 拒绝条件 |
|---|---|---|
| 1 | 图像控制 | 码率模式为 `ABSOLUTE_QP_MAP` 或码率标志含 `ENABLE_DELTA_QP` 时要求带图；两项都不成立时图不使用，不拒绝 |
| 2 | `QPMapValuesCount` | 要求带图时，项数不等于 `ceil(宽/16) × ceil(高/16)` |
| 3 | `pRateControlQPMap` | 项数相符但指针为空 |
| 4 | `pRateControlQPMap[下标]` | 相对图取值不在 −51～51，或绝对图取值不在 0～51 |
| 5 | 命令记录 | 通过之后复制进记录，图的部分最多 36,864 字节（每项一个 `int8_t`） |

编码库还核对一次项数：`venc_d3d12_h264_frame` 与 `venc_d3d12_hevc_frame` 收 `QPMapValuesCount` 为 0 或等于 `QPMapBlocks`，其余按 `VENC_D3D12_REJ_QP_MAP`（17）拒绝，`Field` 为 `QPMapValuesCount`、`Value` 为实际值。不使用的图交给编码库时项数为 0。

拒绝与不使用的日志行：

| 日志行（原文） | 含义 |
|---|---|
| `pfnEncodeFrame: encoder %p: QP map of %u entries (%s), values %d..%d, frame QP %u` | 图通过核对（详细日志）：项数、`relative` 或 `absolute`、取值上下界、绝对模式的帧 QP |
| `pfnEncodeFrame: encoder %p: QPMapValuesCount=%u is not used: the rate control mode is %u with Flags=0x%x, and the QP map takes effect only with ABSOLUTE_QP_MAP (mode 0) or ENABLE_DELTA_QP (0x1); the frame is encoded without it` | 带了图但本帧不使用（同一原因只写第一次），帧仍然编码 |
| `pfnEncodeFrame: invalid argument: encoder %p: %s=%u: the QP map of a %ux%u frame has ceil(width/16) x ceil(height/16) = %u entries, return E_INVALIDARG (0x80070057)` | 项数不符：字段、实际值、宽高与期望值 |
| `pfnEncodeFrame: invalid argument: encoder %p: %s=NULL: QPMapValuesCount=%u entries are declared, return E_INVALIDARG (0x80070057)` | 指针为空：字段与声明的项数 |
| `pfnEncodeFrame: invalid argument: encoder %p: %s[%u]=%d: the %s QP map takes %d..%d, return E_INVALIDARG (0x80070057)` | 取值越界：字段、下标、取值、模式与允许范围 |

## 配置块的大小

一槽的大小为基础块向 4096 取整加 QP 块向 4096 取整。项数是 `ceil(宽/16) × ceil(高/16)`。

H.264 的基础块每宏块 8 字节、QP 块每宏块 2 字节，行距取宏块列数向 4 取整、行数取宏块行数向 4 取整：

| 尺寸 | 项数 | 基础块（字节） | QP 块（字节） | QP 行距（字节） | 一槽（字节） | 两槽（字节） |
|---|---|---|---|---|---|---|
| 64×64 | 16 | 128 | 32 | 8 | 8,192 | 16,384 |
| 352×288 | 396 | 3,840 | 960 | 48 | 8,192 | 16,384 |
| 1280×720 | 3,600 | 30,720 | 7,680 | 160 | 40,960 | 81,920 |
| 1920×1080 | 8,160 | 65,280 | 16,320 | 240 | 81,920 | 163,840 |
| 4096×2304 | 36,864 | 294,912 | 73,728 | 512 | 368,640 | 737,280 |

HEVC 的基础块每 CTU 64 字节，QP 块每 CTU 行距 192 字节、按每 CTU 256 字节分配：

| 尺寸 | 项数 | 基础块（字节） | QP 块（字节） | QP 行距（字节） | 一槽（字节） | 两槽（字节） |
|---|---|---|---|---|---|---|
| 64×64 | 16 | 64 | 256 | 192 | 8,192 | 16,384 |
| 352×288 | 396 | 1,920 | 7,680 | 192 | 12,288 | 24,576 |
| 1280×720 | 3,600 | 15,360 | 61,440 | 192 | 77,824 | 155,648 |
| 1920×1080 | 8,160 | 32,640 | 130,560 | 192 | 163,840 | 327,680 |
| 4096×2304 | 36,864 | 147,456 | 589,824 | 192 | 737,280 | 1,474,560 |

表中的项数与 [design.md](design.md) 的项数算式一致：64×64 为 16、352×288 为 396、1280×720 为 3,600、1920×1080 为 8,160、4096×2304 为 36,864。

编码器堆的四块 L0 加总后，1920×1080 为 H.264 13,619,200 字节、HEVC 7,286,784 字节。

## 0xE0A 的版本 3

前 64 字节与版本 2 逐字节相同（`Size`、`Version`、`Fence`、`Verdict`、`Status`、`BsBytes`、`BsHigh`、`SseLow`、`QpSum`、`EncState`、`BsPtr`、`BusStatus`、`Slices`、`ReadOk`、`UserSeq`，逐字段见[视频编码的参考](../encoder/reference.md)）。其后追加八个分块计数：

| 偏移 | 字段 | 寄存器 | 有效位 |
|---|---|---|---|
| 64 | `PnumP64` | `0x4100` | 17 位（0x1FFFF） |
| 68 | `PnumP32` | `0x4104` | 19 位（0x7FFFF） |
| 72 | `PnumP16` | `0x4108` | 21 位（0x1FFFFF） |
| 76 | `PnumP8` | `0x410C` | 23 位（0x7FFFFF） |
| 80 | `PnumI32` | `0x4110` | 19 位（0x7FFFF） |
| 84 | `PnumI16` | `0x4114` | 21 位（0x1FFFFF） |
| 88 | `PnumI8` | `0x4118` | 23 位（0x7FFFFF） |
| 92 | `PnumI4` | `0x411C` | 23 位（0x7FFFFF） |

- 内核按寄存器原值存，不取掩码；用户态按上表取掩码。
- 出参容量不小于 96 字节时写 96 字节，`Size` 为 96、`Version` 为 3。
- 出参容量为 64～95 字节时只写前 64 字节，并把 `Size` 改为 64、`Version` 改为 2；按 64 字节取结果的调用方（探针、上游硬件 MFT 与现有 kmod）取得的字节与版本 2 逐字节相同。
- 最小出参仍是 64 字节。没有读到寄存器（`ReadOk` 为 0）时八个计数为 0。
- JPEG 编码核复用同一结构，八个计数写 0。

## 统计的掩码与换算

八个计数的次序是 P64、P32、P16、P8、I32、I16、I8、I4。换算：

| 编码标准 | `IntraCodingUnitsCount` | `InterCodingUnitsCount` |
|---|---|---|
| H.264 | `I16 + I8 + I4` | 宏块数减 `Intra` |
| HEVC | `I32 + I16 + I8 + I4` | `P64 + P32 + P16 + P8` |

`SkipCodingUnitsCount`、`AverageMotionEstimationXDirection`、`AverageMotionEstimationYDirection` 都写 0。

宏块数是编码尺寸按 16 取整后的块数（1920×1080 为 8,160，与图的项数相同）。HEVC 的 8×8 块数是 32,400，换算 `P64` 计 64 块、`P32` 计 16 块、`P16` 计 4 块、`P8` 计 1 块；帧内各级同理，`I32` 计 16 块、`I16` 计 4 块、`I8` 与 `I4` 各计 1 块。

## 日志行

| 日志行（原文） | 含义 |
|---|---|
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: ROI slot %u of %llu bytes, base 0x%08x and QP block 0x%08x, %u entr(ies) %s, area QP %u..%u` | 带图的一帧取到槽并生成两块（详细日志，带图的每帧一行）：槽号、一槽字节数、两块地址、项数、`relative` 或 `absolute`、八个区的 QP 上下限 |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: the encoder heap has no ROI configuration block, the frame metadata carries error flag 0x%x` | 堆没有 ROI 块（同一原因只写第一次） |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: ROI slot wait timed out after %u ms (the heap has %u slots), the frame metadata carries error flag 0x%x` | 两槽都忙，等到上限（同一原因只写第一次） |
| `pfnEncodeFrame: encoder %p heap %p user sequence %llu: venc_roi_build failed: code %u (%s), field %s value %d, map index %u, %ux%u with %u entries; the frame metadata carries error flag 0x%x` | 生成被拒：原因码与短名、字段与取值、图块下标、宽高与项数（同一原因只写第一次） |
| `pfnEncodeFrame: encoder %p heap %p: coding unit counts, raw 0x4100..0x411C %u %u %u %u %u %u %u %u, intra %llu, inter %llu` | 统计（详细日志）：八个原值（次序 P64、P32、P16、P8、I32、I16、I8、I4）与取掩码、换算后的帧内与帧间块数 |
| `pfnEncodeFrame: encoder %p heap %p: the kernel answered the encoding result with Version=%u Size=%u: the eight coding unit counts need version %u (96 bytes), so IntraCodingUnitsCount and InterCodingUnitsCount are 0 for this frame` | 内核只回版本 2（同一原因只写第一次） |
| `pfnEncodeFrame: encoder %p heap %p recorded: codec %u, %ux%u, frame type %u, POC %u, frame number %u, reference descriptor %u (resource %u), bitstream offset %llu, metadata offset %llu, input direct %d, QP map %u entr(ies) %s, frame QP %u, area QP %u..%u` | 一条编码记录录成；末四项是图的项数（0 时写 `absent`）、绝对或相对、帧 QP 与八个区的上下限 |

建成行的第四块一项写 `ROI slot %llu bytes (%u x %u blocks)`：一槽的字节数、16×16 图块的列数与行数。

能力查询不报告 QP 图时的原因行（行首是 `pfnGetCaps(video): Type=%lu: encode query not supported (qp-map-video-version)`，同一类型只写第一次）：

| 行尾（原文） | 含义 |
|---|---|
| ` Codec=%u RateControlMode=%u video feature version %u is below %u, the runtime rejects QP maps before the driver` | 第 36 类对 `ABSOLUTE_QP_MAP` 返回不支持：编码标准、码率模式、启用的视频特性版本与界限 41 |
| ` RateControl mode=%u flags=0x%x, video feature version %u is below %u, the runtime rejects QP maps before the driver` | 第 41、45、54 类判 `ABSOLUTE_QP_MAP`（验证位 0x20）或 `ENABLE_DELTA_QP`（验证位 0x40）不支持 |

第 54 类不支持输入图时的原因行（短词 `input-map`）的行尾：` QPMap.Enabled=%u QPMap.MapSource=%u DirtyRegions.Enabled=%u MotionSearch.Enabled=%u FrameAnalysis.Enabled=%u, only the CPU buffer QP map is supported, ValidationFlags|=0x%x`。

## 建堆的拒绝

ROI 块的创建失败时，已建的三块按相反次序拆掉，返回失败的 HRESULT（内存不足为 `E_OUTOFMEMORY`，其余为 `E_INVALIDARG`）并写原因。ROI 块的布局由编码库拒绝尺寸时经过同一路径。
