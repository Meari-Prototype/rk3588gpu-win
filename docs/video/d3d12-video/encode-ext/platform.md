# 编码扩展的平台事实

本文件写 VEPU580 的 ROI 寄存器与配置块格式、D3D12 规范对 QP 图与统计的规定、视频特性版本 41～43 的结构与运行时的版本界限、重建帧与 SSE 寄存器的硬件事实，以及子区域通知的运行时前提。本模块自己的设计见 [design.md](design.md)。

## ROI 的寄存器

VEPU580 的 ROI 用两组配置块，加两个使能与八个区的 QP 上下限。

| 寄存器 | 名称 | 内容 |
|---|---|---|
| `0x02C8` | `VEPU580_ADR_ROI_BASE` | 基础块的地址 |
| `0x02CC` | `VEPU580_ADR_ROI_QP` | QP 块的地址 |
| `0x02D0` | `VEPU580_ADR_ROI_AMV` | 调整运动矢量块的地址，本驱动不用 |
| `0x02D4` | `VEPU580_ADR_ROI_FMV` | 强制运动矢量块的地址，本驱动不用 |
| `0x0300` bit1 | `roi_en` | ROI 编码使能 |
| `0x0390` bit0 | `roi_qp_en` | 按 QP 调整使能 |
| `0x0390` bit1 | `roi_amv_en` | 调整运动矢量使能，本驱动不用 |
| `0x0390` bit2 | `roi_fmv_en` | 强制运动矢量使能，本驱动不用 |
| `0x1030`～`0x103C` | `ROI_QTHD0`～`ROI_QTHD3` | 八个区的 QP 下限与上限（各 7 位），`0x103C` 另含 `qpmap_mode` |

技术参考手册列出四个寄存器与它们的偏移；逐位的字段划分（八个区的下限与上限各 7 位、`qpmap_mode` 2 位）在厂商用户态的寄存器结构里：八个区各有下限与上限，`0x103C` 的 `qpmap_mode` 在 QP 图使能时为 1 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1291-1310]。寄存器地址见 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:16402-16408]；`roi_en` 见 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:18351]；三个使能见 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:18952-18966]。

## 配置块格式

两块都是编码核直接读的缓冲，格式由厂商用户态的生成代码给出，硬件手册没有逐位说明。

### H.264

- 基础块每宏块 8 字节，QP 块每宏块 2 字节。
- 宏块行距 `align(宏块列数, 4)`，行数 `align(宏块行数, 4)`，下标 `y × 行距 + x`。
- 基础块的 bit61 是 `force_intra`，bit62 是 `qp_adj_en`，bit63 是 `amv_en`，其余位是强制帧间与调整运动矢量 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:83-90]。
- 生成代码只为图内的宏块写值，图外的列与行保持 0 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:463-512]。

### HEVC

- 每 CTU 基础块 64 字节，即 512 位。四组位按 `i` 排：`force_inter` 在第 `2i` 位，`force_intra` 在第 `170 + 2i` 位，`force_split` 在第 `340 + i` 位，`qp_adj` 在第 `425 + i` 位。`i` 在 0～63 是 cu8，64～79 是 cu16，80～83 是 cu32，84 是 cu64 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:366-422]。
- QP 块每 CTU 排 96 项、每项 2 字节，即行距 192 字节；厂商的缓冲大小核对按每 CTU 256 字节 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:535-540]；[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1874]。
- 96 项的下标：0～63 是 cu8，64～79 是 cu16，80～83 是 cu32，84 是 cu64，其后 11 项不用。
- cu8 与 cu16 的项按 CTU 内的 z 序排，两张换算表是 `raster2scan8` 与 `raster2zscan16` [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:171-180、182-187]。cu8 的项由 `set_roi_cu16_split_cu8` 写，一个 cu16 的四个 cu8 子块取同一值 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:514-533]。cu16 的项按 `raster2zscan16` 换出的 z 序取项下标 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:570-580]。
- 厂商的生成代码在整 CTU 的十六个 cu16 都调整时写 cu64 与四个 cu32 的项，否则置 `force_split`；本驱动按逐块取值是否相等决定，见 [design.md](design.md) 的"设计选择"。

### QP 项

厂商的 QP 项结构为 16 位：低 4 位保留，bit4～7 区号，bit8～14 调整量（7 位有符号），bit15 模式（1 为绝对、0 为相对）[参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:100-123]。绝对模式下该值是块的最终 QP，相对模式下该值是加在帧 QP 上的调整量。

## 规范对 QP 图的原文

相对 QP 图的标志 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1937]：

> For the other rate control modes, enables the usage of D3D12_VIDEO_ENCODER_RATE_CONTROL.pRateControlQPMap to be interpreted as a delta QP map to be used for the current frame encode operation. The values provided in the map are incremented/decremented on top of the QP values decided by the rate control algorithm or the baseline QP constant set in CQP mode.

绝对 QP 图的码率模式 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:571-573]：

> Indicates no rate control budgeting. Each EncodeFrame call will interpret the the QP values in D3D12_VIDEO_ENCODER_RATE_CONTROL.pRateControlQPMap as a map of absolute QP values.

每项的覆盖范围 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1623-1625]：

> Indicates for the associated resolution, the size in pixels of the squared regions that will be affected by each of the values in the QP map buffer in absolute or delta QP modes. The resolution of the frame will be rounded up to be aligned to this value when it's partitioned in blocks for QP maps and the number of QP values in those maps will be the number of blocks of these indicated pixel size that comprise a full frame.

项数 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3109-3111]：

> Contains the number of elements present in QPMapValuesCount. This should match the number of coding blocks in the frame, rounding up the frame resolution to the closest aligned values.

结论：图的项数是 `ceil(宽 / QPMapRegionPixelsSize) × ceil(高 / QPMapRegionPixelsSize)`，宽高是本帧的编码分辨率，与编码标准无关。本驱动的块大小两种标准都报 16，因此 H.264 与 HEVC 的项数相同。规范另写明：码率范围允许负值的编码标准，绝对图的取值用该标准的原生有符号范围 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3116]。

`ENCODER_SUPPORT2` 对 CPU 缓冲 QP 图的规定 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_Texture_QPMap_DirtyMap_MotionVectors.md:587-588]：

> For `D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT2` to behave like previous caps, when `D3D12_VIDEO_ENCODER_QPMAP_CONFIGURATION.MapSource == D3D12_VIDEO_ENCODER_INPUT_MAP_SOURCE_CPU_BUFFER`, the support flag and per resolution value must be reported (if supported) disregarding the input value of `D3D12_VIDEO_ENCODER_QPMAP_CONFIGURATION.Enabled`.

同一节写明，不支持新输入图的组合时回 `SUPPORT_FLAG_NONE`，并在 `ValidationFlags` 里写出冲突的项 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_Texture_QPMap_DirtyMap_MotionVectors.md:546]。

## 运行时对 QP 图的核对

开发板上的 D3D12 运行时（Windows 11 IoT 企业版 LTSC 2024 ARM64 的 `D3D12Core.dll`）在录制 `EncodeFrame` 之前自己核对一次 QP 图能否使用。下列事实读自该文件的反汇编与公开符号 [参考: ext-src/ms-d3d12core-board/bin/system32/D3D12Core.dll，符号见同目录的 `SOURCE.md`]：

- `ValidateEncodeFrame` 装一份 `D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT2`（0xE0 字节），以 `CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_SUPPORT2 = 55)` 查询。码率模式是 `ABSOLUTE_QP_MAP`，或码率标志含 `ENABLE_DELTA_QP`（0x1）时，置 `QPMap.Enabled` 为 1；`QPMap.MapSource` 取图像控制标志的 bit1（`ENABLE_QUANTIZATION_MATRIX_INPUT`，置位时是 GPU 纹理）。
- `CDevice::CheckVideoEncoderSupport2` 先比较设备启用的视频特性版本与 41（`D3D12DDI_FEATURE_VERSION_VIDEO_0110_0`）。不低于 41 时把查询交给驱动的第 54 类。低于 41 时：四项输入图（QP 图、脏区域、运动搜索、帧分析）都没有 `Enabled` 时改调 `CheckVideoEncoderSupport1`（版本不低于 27 时即驱动的第 45 类）；任一项 `Enabled` 时不查询驱动，把结构偏移 0x6C 的标志写成 0x2000（QP 图）、0x4000、0x8000 或 0x10000，返回 `S_OK`。结果没有 `GENERAL_SUPPORT_OK`，这一帧不录，关命令表时返回错误。
- 运行时把 API 的码率参数转成 DDI 时（`ConvertToDDI`，CQP、CBR、VBR、QVBR 与 `ABSOLUTE_QP_MAP` 共用），按原样写 `Mode`、`Flags`、`TargetFrameRate` 与 `ConfigParams.DataSize`；参数指针在 CQP、CBR、VBR、QVBR 时按原样写，在 `ABSOLUTE_QP_MAP` 时只在码率标志含 `ENABLE_EXTENSION1_SUPPORT`（0x40）时按原样写，否则 DDI 结构里的指针为空。开发板实测：探针以 `DataSize` 4、指针非空查询 `ABSOLUTE_QP_MAP`，驱动的第 45 类收到 `mode=0 flags=0x0 bytes=4`，指针为空。
- 运行时按驱动报出的核心 DDI 版本定各扩展特性可收的最高版本（`InitializeMaxFeatureVersionImpl`）：核心 DDI 档 75、76、77 时视频特性（特性 2）的最高版本都是 43（`0x2B`）。驱动报出的版本高于这一界限时运行时不收。
- 本驱动报出视频特性版本 44 与 30，开发板实测运行时启用 30（`pfnEnableExtendedFeature: video feature (2) version 30 enabled`）：44 高于界限 43，运行时取下一项 30。在这一运行时上，相对与绝对 QP 图都由运行时在驱动之前拒绝：开发板实测 `venc_h264_qpmap`、`venc_hevc_qpmap` 关命令表回 `0x80070216`，驱动没有收到这一帧的第 45 类查询与 `pfnEncodeFrame`；调试层写 `CheckFeatureSupport(D3D12_FEATURE_VIDEO_ENCODER_SUPPORT2,...) returned the following flags ValidationFlags: 0x0 SupportFlags: 0x2000` 与 `Rate control optional mode D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAG_ENABLE_DELTA_QP was requested but it's not supported`。
- 调试层随后逐项查询各单项能力并写出差异（`Adaptive 8x8 transform not supported`、`No support for resolution`、`MaxDPBCapacity`），这些是失败之后的诊断。同一配置不带 QP 图的对照帧（探针的 `plain_reference`）正常录制与编码，因此这些行不是拒绝的原因 [推断]。

## 视频特性版本 41～43 的结构

本节回答三个问题：41、42、43 三版各是什么、公开 WDK 有没有这三版的结构原文、开发板运行时在哪一版下把 QP 图交给驱动。结论标"已判定"或"本机参考查不到"，推断的部分标 [推断]。

### 三版的名字与内容

已判定。三版都只要求核心 DDI `D3D12DDI_SUPPORTED_0095`：

| 版本 | 名字 | 头文件对这一版的说明 | 依据 |
|---|---|---|---|
| 41 | `D3D12DDI_FEATURE_VERSION_VIDEO_0110_0` | 新增帧分析码率控制（能力类 56）、编码器堆的 `_0110_0` 描述（能力类 55）与设备视频表 `D3D12DDI_DEVICE_FUNCS_VIDEO_0110` | [SDK: um/d3d12umddi.h:20542-20632] |
| 42 | `D3D12DDI_FEATURE_VERSION_VIDEO_0111_0` | "Revisions to 3DLUT interim DDIs"，没有新表 | [SDK: um/d3d12umddi.h:20639-20645] |
| 43 | `D3D12DDI_FEATURE_VERSION_VIDEO_0112_0` | "Revisions to 3DLUT and to ResolveInputParamLayout interim DDIs"，没有新表 | [SDK: um/d3d12umddi.h:20651-20657] |
| 44 | `D3D12DDI_FEATURE_VERSION_VIDEO_0113_0` | "Video Encode Adaptive Spatial Rate Control Quantization"，没有新表 | [SDK: um/d3d12umddi.h:20663-20669] |

本节的 [SDK: um/d3d12umddi.h:行] 都指 `ext-src\wdk-arm64-28000.2526\extracted\c\Include\10.0.28000.0\um\d3d12umddi.h`。

按头文件，41～44 的五张视频表是同一组结构：设备视频 `D3D12DDI_DEVICE_FUNCS_VIDEO_0110`（41 引入）[SDK: um/d3d12umddi.h:20604-20632]、解码列表 `_0094`、处理列表 `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0106`（37 引入）[SDK: um/d3d12umddi.h:20284-20301]、编码列表 `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0103`（34 引入）[SDK: um/d3d12umddi.h:20043-20064]、视频队列 `_0020`。表本身的成员在 42、43、44 没有增减；改动在表项的参数结构里，而且是原地改写：

- 查找表：`_0106` 一节写明 "Interim video DDI 106 edits as per video DDI 111" [SDK: um/d3d12umddi.h:20098]。处理器描述的 `ConfigurationLUT` 与一帧参数的 `LUTMode` 现在是 `_0111_0` 的类型 [SDK: um/d3d12umddi.h:20168-20198、20218、20273]，即 42 改写之后的样子；41 时这两项的布局没有留在头文件里。
- 43 对查找表与 `ResolveInputParamLayout` 的改写没有带 `_0112` 标记的类型：全文没有 `_0112_0` 的视频类型，`pfnResolveInputParamLayout` 的参数仍是 `_0103_0` 的名字 [SDK: um/d3d12umddi.h:19938-19952]。
- 44 带标记的视频改动只有三个枚举值：码率标志 `_0113_ENABLE_SPATIAL_ADAPTIVE_QP`（0x100）[SDK: um/d3d12umddi.h:17004]、支持位 `_0113_RATE_CONTROL_SPATIAL_ADAPTIVE_QP_AVAILABLE`（0x800000）[SDK: um/d3d12umddi.h:18642]、查找表支持位 `_0113_0_1DLUT_NON_MONOTONICALLY_INCREASING_CURVE`（0x4）[SDK: um/d3d12umddi.h:20105]。
- 41 的帧分析也是原地并入 34 引入的编码结构：`D3D12DDI_VIDEO_ENCODER_PICTURE_CONTROL_DESC_0103_0` 的表尾是 `FrameAnalysis`（`_0110_0` 类型）[SDK: um/d3d12umddi.h:20007-20024]。

### 公开 WDK 里有没有以 41～43 为最新版的头

已判定：没有。nuget.org 上 `Microsoft.Windows.WDK.ARM64` 与 `.x64` 的版本清单相同，共 14 版：两个 26090/26095 预览版、26100 系列八版（26100.1～26100.6584）、28000 系列四版（28000.1-rtm、28000.1761-preview、28000.1839、28000.2526）[网页: https://api.nuget.org/v3-flatcontainer/microsoft.windows.wdk.arm64/index.json]。

- 26100 系列最新的 26100.6584 以 30（`_0099_0`）为最新视频特性版本 [参考: if_re/packages/Microsoft.Windows.WDK.x64.10.0.26100.6584/c/Include/10.0.26100.0/um/d3d12umddi.h:17846-17851]，全文没有 31 以上的版本定义。
- 28000 系列四版的 `d3d12umddi.h` 逐字节相同，最新视频特性版本都是 44 [参考: ext-src/wdk-arm64-10.0.28000.1-rtm/SOURCE.md]；[参考: ext-src/wdk-arm64-10.0.28000.1761-preview/SOURCE.md]；[参考: ext-src/wdk-arm64-10.0.28000.1839/SOURCE.md]。

因此 41、42、43 三版都没有公开的结构原文：

- 41：查找表两项（`ConfigurationLUT`、`LUTMode`）在 42 之前的布局查不到。
- 42：43 改写之前的查找表布局查不到。
- 43：头文件给出的是 44 的状态。44 带标记的改动只有三个枚举值，这说明 43 的表结构与头文件相同的可能性大；但 42、43 两次改写本身都没有留下版本标记，头文件不能排除 44 也有未标记的原地改写 [推断]。

### 开发板运行时在哪一版下把 QP 图交给驱动

已判定：41 即可，42、43 与 41 没有分别。开发板运行时把设备启用的视频特性版本存在 `CDevice` 的一个成员里，所有读它之后的比较只有 41（0x29）及更低的界限（34、37、39 等），没有一处与 42（0x2A）或 43（0x2B）比较 （依据：开发板 `D3D12Core.dll` 的反汇编与公开符号）。与 41 比较的函数（ARM64X 文件里两份代码各有一处）：

| 函数 | 不低于 41 时 |
|---|---|
| `CDevice::CheckVideoEncoderSupport2` | 把 `ENCODER_SUPPORT2` 查询交给驱动的第 54 类；低于 41 时运行时自己回答，见上一节 |
| `CVideoEncodeCommandList::VersionedEncodeFrame` | 改用另一条调用驱动的分支；按头文件，41 起编码帧参数带帧分析一项 [推断] |
| `CVideoEncoderHeap::VersionedCreateVideoEncoderHeap` | 改用另一条建堆分支；按头文件，41 起建堆描述是 `_0110_0` [推断] |
| `CDevice::GetLayeredChildSize` | 改用另一条分支，用途未逐条核对 |

- 查找表一侧只与 37（0x25）比较：`CVideoProcessCommandList::VersionedProcessFrames`、`CVideoProcessor::VersionedCreateVideoProcessor`、`CDevice::VersionedCalcPrivateVideoProcessorSize`、`CDevice::CheckVideoProcessSupport1`。不低于 37 时运行时把每路参数原样交给驱动；低于 37 时逐路从 0x1B8 字节截成 0x140 字节（`_0043`）（`VersionedProcessFrames` 里的复制循环）。两者之差 0x78（120）字节，等于 28000 头的 `LUTMode`（`D3D12DDI_VIDEO_PROCESS_TRANSFORM_LUT_0111_0`）在 64 位下的大小：七个 4 字节的配置项与 `UpdateFlags` 共 32 字节，矩阵 48 字节，三个资源句柄各 8 字节、两个子资源号各 4 字节并各补 4 字节，共 120 字节。这一大小是按 [SDK: um/d3d12umddi.h:20168-20198、20264-20274] 的成员与对齐计算的 [推断]。
- 结论：这一运行时不论启用 41、42 还是 43，传给驱动的参数结构都是同一份，即它编译时的布局。每路处理参数的大小与 28000 头相符，逐字段的偏移与编码一侧的结构未核对。

### 未核对的项

- 本机参考查不到：41～43 任一版五张表的结构原文。公开 WDK 里没有以这三版为最新版的头文件。
- 未核实：开发板 `D3D12Core.dll` 的 `VersionedProcessFrames`、`VersionedCreateVideoProcessor`、`VersionedEncodeFrame` 与 `ResolveInputParamLayout` 一路读写的布局，与 28000 头的 `_0106`、`_0103` 结构是否一致。两者一致时，报 43 所依据的是运行时的实际布局，不是头文件原文。

## 规范对统计的原文

`_0083_0` 的统计结构有六项（[SDK: um/d3d12umddi.h:17141-17149]）：

| 字段 | 含义 |
|---|---|
| `AverageQP` | 全帧的平均 QP |
| `IntraCodingUnitsCount` | 帧内编码的编码单元数 |
| `InterCodingUnitsCount` | 帧间编码的编码单元数 |
| `SkipCodingUnitsCount` | 跳过的编码单元数 |
| `AverageMotionEstimationXDirection` | 运动矢量在 X 方向的均值 |
| `AverageMotionEstimationYDirection` | 运动矢量在 Y 方向的均值 |

规范对六项的定义 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3810-3830]：

> *AverageQP*：the average QP value used for encoding this frame.
> *IntraCodingUnitsCount*：the number of intra-coded coding units used in this frame.
> *InterCodingUnitsCount*：the number of inter-coded coding units used in this frame.
> *SkipCodingUnitsCount*：the number of skip coding units used in this frame.
> *AverageMotionEstimationXDirection*：the average motion vector shift in X direction.
> *AverageMotionEstimationYDirection*：the average motion vector shift in Y direction.

规范没有规定这些计数的单位（宏块还是编码单元），也没有规定跳过与运动矢量均值的算法。单位由编码核的计数寄存器决定，换算见 [design.md](design.md) 的"统计元数据"。

## 可选元数据与 PSNR 的原文

逐块 QP 图要求报出实际使用的最终 QP [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_Stats_Metadata.md:32]：

> The reported QP values by the driver must be the final QP values used to encode each block (e.g including any QP delta map added on top of the QP value calculated by the driver/hardware rate control algorithm).

帧 PSNR 按分量报 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_Stats_Metadata.md:52]：

> When user sets D3D12_VIDEO_ENCODER_OPTIONAL_METADATA_ENABLE_FLAG_FRAME_PSNR, the driver will write the PSNR of Y (and optionally U and V in that order) along with the rest of the metadata.

结论：只报 Y 是允许的，报 U、V 要先能分别计算各分量的 SSE。SSE 寄存器的分量语义见下文。

## 重建帧与可读重建帧

VEPU580 的重建帧写为 AFBC 压缩格式，开关是 `0x0300` 的 bit31（`rec_fbc_dis`，写 1 关闭压缩）[参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:18320-18323]。关闭压缩时技术参考手册没有给出重建帧的行距寄存器，布局按编码尺寸固定。

D3D12 的 NV12 行距按 256 对齐；每份重建帧另需一份缩略帧，HEVC 还需一份同位运动矢量。布局上的两处差别使重建帧不能直接作为 D3D12 的 NV12 纹理交出：行距不同，且应用创建的 NV12 纹理没有容纳缩略帧与同位运动矢量的位置。

规范要求可读重建帧只在原生可读时报告 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_ReadableReconpic.md:31]：

> Drivers must only report D3D12_VIDEO_ENCODER_SUPPORT_FLAG_READABLE_RECONSTRUCTED_PICTURE_LAYOUT_AVAILABLE when the reconstructed pictures are in a readable layout, and must not perform any conversions (e.g using shaders) within the driver that would mean a performance hit respect using resources with D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY.

关闭压缩后参考读通道能否读非压缩数据未确认：技术参考手册只写了写通道的 `rec_fbc_dis` 位。

## SSE 寄存器

两个寄存器给出编码失真 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:16956-16971]：

- `0x4008`（`VEPU580_ST_SSE_H32`）：SSE 的高 32 位。
- `0x4004`（`VEPU580_ST_SSE_BSL`）：bit16～31 是 SSE 的低 16 位，bit0～7 是码流长度的高 8 位。

厂商用户态按 `(sse_h32 << 16) + (sse_l16 & 0xffff)` 组合 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2480]。

技术参考手册只写 "encoding distortion (SSE)"，未说明它只含亮度，还是三个分量之和。该语义尚未在开发板上确认，因此帧 PSNR 与子区域 PSNR 不报告。

## 子区域通知的运行时前提

规范写明运行时的两条要求 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_SubregionNotification.md:30]：

> Please note that the runtime will require `e_DDI_12_8_0111` or higher DDI version reported by the driver and also verify DXGK_VIDSCHCAPS.No64BitAtomics is reported as FALSE by the driver in addition to D3D12DDI_VIDEO_ENCODER_SUPPORT_FLAG_0102_SUBREGION_NOTIFICATION_AVAILABLE_* to be reported by the driver, before reporting D3D12_VIDEO_ENCODER_SUPPORT_FLAG_SUBREGION_NOTIFICATION_AVAILABLE_*.

本驱动与运行时协商到核心 DDI 0110，低于要求的 0111，因此不报告这两位。通知另要多片编码与"每片完成即信号栅栏"：本驱动一帧一片，编码核的片完成中断与片长 FIFO 也没有接进内核的结果路径。

## 视频处理的可读转换

规范为不能原生交出可读重建帧的驱动留了视频处理一侧的转换（`D3D12_VIDEO_PROCESS_FEATURE_FLAG_ENCODER_READABLE_REFERENCE_CONVERSION`，0x80）。公开 WDK 的 `D3D12DDI_VIDEO_PROCESS_FEATURE_SUPPORT_FLAGS_0020` 只到 0x40，没有这一位的 DDI [参考: ext-src/wdk-arm64-28000.2526/extracted/c/Include/10.0.28000.0/um/d3d12umddi.h:4558-4569]。本驱动不按规范正文自写 DDI 声明。
