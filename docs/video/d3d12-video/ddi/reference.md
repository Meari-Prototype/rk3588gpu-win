# D3D12 视频接口的参考

上级：[D3D12 视频接口](README.md)。设计见 [design.md](design.md)，平台规则见 [platform.md](platform.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `d3d12_video_caps_getcaps` | 设备视频表的 `pfnGetCaps`（视频区装上） | 入：`D3D12DDI_HDEVICE`、`const D3D12DDIARG_VIDEO_GETCAPS_0020 *`。返回 `S_OK`、`E_INVALIDARG` 或 `E_NOTIMPL` | 按 `Type` 查 56 项回答表；`pArgs` 为空、设备为空、`pData` 为空或大小不符回 `E_INVALIDARG`；表外类型回 `E_NOTIMPL` |
| `d3d12_video_caps_video_feature_supported` | 扩展特性登记表 VIDEO 一行 | 入：`D3D12DDI_HDEVICE`。返回 0 或 1 | 设备的三类判定里 VIDEO 一位；设备没有适配器时回 0 |
| `d3d12_video_caps_set_test_implemented` | 单测 | 入：三个整数（解码、处理、编码）。无返回值 | 覆盖三个"已实现"常量；负数恢复常量。驱动代码不使用 |
| `d3d12_adapter_video_facts` | `pfnGetCaps` 的分派 | 入：适配器对象指针。返回事实结构或 NULL | 适配器第一次被要时读一次，之后只读 |
| `d3d12_video_facts_read` | 适配器层、单测 | 入：事实结构的存储。无返回值 | 经 `gdi32` 读节点映射、四个开关、`0xE08` 与实验开关，写一行汇总 |
| `d3d12_ddi_area_video` | `d3d12_ddi_tables_fill` | 入：`const struct d3d12_ddi_tables *`。无返回值 | 视频区的按区填表：设备视频表装能力分派、解码器与解码器堆、处理器、编码器与编码器堆的建拆项，三张列表表与视频队列表各自装上已实现的命令项 |
| `d3d12_ddi_0110_pfnCalcPrivateVideoProcessorSize` 等四个 | 设备视频表 0110 的换型项 | 入：`_0106` 或 `_0110_0` 的建立参数。出：大小或 `HRESULT` | 处理器的两项转调 `_0106` 入口，存下每路 `ConfigurationLUT` 并按其核对拒绝；编码器堆的两项把参数换成旧版后调用现有函数，多出的 `Pow2DownscaleFactor` 不是缺省值时写原因拒绝（见"表与版本"） |
| `d3d12_video_ddi_ver_fill_device_0110`、`_fill_process_0106`、`_fill_encode_0103` | `d3d12_ddi_tables_fill` | 入：新版表与按基表填好的表。无返回值 | 把基表写进启用 44 时的新版结构；三类名单由生成脚本计算 |
| `d3d12_ext_features_install` | 填表入口（表类型 27） | 入：`D3D12DDI_EXTENDED_FEATURES_FUNCS_0096 *`。无返回值 | 装扩展特性表的四个真函数 |
| `d3d12_video_enc_heap_bytes` | `pfnGetCaps` 的编码器堆回答、建堆 | 入：编码标准、profile、宽、高、输出存储。返回 0 或库的原因码 | 编码器堆三块内部块的 L0 字节数：H.264 为 `3 * face_bytes + 16 * 4096 + recon.total_bytes`，HEVC 为 `face_bytes + 16 * 4096 + recon.total_bytes`（见[视频编码的设计](../encoder/design.md)的"编码器堆的驱动自有内存"） |

`struct d3d12_video_enc_metadata` 共 152 字节，是 `RESOURCE_REQUIREMENTS` 的 `MaxEncoderOutputMetadataBufferSize`。前 96 字节与可读布局逐字节相同：九个 64 位字段 `EncodeErrorFlags`、`AverageQP`、`IntraCodingUnitsCount`、`InterCodingUnitsCount`、`SkipCodingUnitsCount`、`AverageMotionEstimationXDirection`、`AverageMotionEstimationYDirection`、`EncodedBitstreamWrittenBytesCount`、`WrittenSubregionsCount`（72 字节的输出元数据），之后是一项子区域元数据的三个 64 位字段 `SubregionSize`、`SubregionStartOffset`、`SubregionHeaderSize`。其后是诊断字段 `Verdict`、`Reason`、`Raw[9]`（九个寄存器原值）与 `UserSeq`，只进日志与单测。

`d3d12_video_enc_layout.h` 的常量：

| 常量 | 值 | 含义 |
|---|---|---|
| `D3D12_VIDEO_ENC_CODEC_H264` | 0 | 编码标准 H.264 |
| `D3D12_VIDEO_ENC_CODEC_HEVC` | 1 | 编码标准 HEVC |
| `D3D12_VIDEO_ENC_REG_STATUS` | `0x02C` | 完成与错误位 |
| `D3D12_VIDEO_ENC_REG_STREAM` | `0x4000` | 本帧写出的字节数 |
| `D3D12_VIDEO_ENC_REG_QPSUM` | `0x400C` | 各块 QP 之和 |
| `D3D12_VIDEO_ENC_REG_WRITEPTR` | `0x402C` | 码流写指针（bit0 为溢出） |
| `D3D12_VIDEO_ENC_ERROR_BITS` | `0x3F0` | `0x02C` 的错误位 |
| `D3D12_VIDEO_ENC_BITSTREAM_ALIGN` | 8 | 码流缓冲的访问对齐 |
| `D3D12_VIDEO_ENC_METADATA_ALIGN` | 8 | 元数据缓冲的访问对齐 |
| `D3D12_VIDEO_ENC_SUBREGION_BLOCK_H264` | 16 | H.264 的子区域块像素大小 |
| `D3D12_VIDEO_ENC_SUBREGION_BLOCK_HEVC` | 8 | HEVC 的子区域块像素大小 |

## 56 类的回答

类型按 `D3D12DDICAPS_TYPE_VIDEO_0020` 的值升序；枚举里没有 17。表中"可收的结构"列出该类的全部版本，回答函数按 `DataSize` 认版本。各类只写 WDK 头标为 output 的字段，入参与调用方给的存储描述（`DataSize` 与指针）不改，同一结构可以直接再查；回 `E_INVALIDARG` 的类不写 `pData`。

| 类型 | 名称 | 可收的结构 | 回答 | 出处 |
|---|---|---|---|---|
| 0 | `DECODE_SUPPORT` | `D3D12DDI_VIDEO_DECODE_SUPPORT_DATA_0020` | profile 在计划里且报出、加密为 NONE、隔行为 NONE、格式是该行的输出格式、尺寸在库界时回答支持：`SupportFlags` 置 SUPPORTED，`ConfigurationFlags` 置 `HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED` 与 `POST_PROCESSING_SUPPORTED`（0x3；后者表示解码之后可以按转换参数做直方图与格式转换），`DecodeTier` 1。否则 `SupportFlags` 0、`DecodeTier` 0，回 `S_OK` | `answer_decode_support`；profile 计划取 `VideoCaps.h` 的 `BuildProfilePlan`，尺寸界取 C 外壳的 `vcore_c_decoder_size_supported` |
| 1 | `DECODE_PROFILES` | `D3D12DDI_VIDEO_DECODE_PROFILES_DATA_0020` | 按计划次序写报出的 profile GUID，最多 `ProfileCount` 项。类没报出时一项不写 | `answer_decode_profiles` |
| 2 | `DECODE_FORMATS` | `D3D12DDI_VIDEO_DECODE_FORMATS_DATA_0020` | 报出的 profile 写该行的输出格式（AV1 两项 NV12 与 P010，其余一项），最多 `FormatCount` 项。没报出的 profile 一项不写并写一行原因 | `answer_decode_formats`；格式取 `VideoCaps.h` 的 profile 表 |
| 3 | `DECODE_CONVERSION_SUPPORT` | `D3D12DDI_VIDEO_DECODE_CONVERSION_SUPPORT_DATA_0032` | profile 报出、`DecodeSample` 的格式是该 profile 的输出格式、尺寸在库的范围内，且输入与输出的格式都是 NV12 或 P010、两侧格式与颜色空间经共用判定时回答支持：`SupportFlags` SUPPORTED，缩放范围最小 2×2、最大为解码宽高，`Flags` 为 `EVEN_DIMENSIONS_ONLY`（0x2）。否则 `SupportFlags` 0、范围与 `Flags` 全 0 | `answer_decode_conversion`；判定取 `d3d12_video_dec_post_rules.h` 的 `d3d12_video_dec_conv_check`，与录制一帧的核对同一来源。输出实际只到 NV12，见[解码直方图与解码时转换的设计](../histogram/design.md) |
| 4 | `DECODE_BITSTREAM_ENCRYPTION_SCHEMES` | `D3D12DDI_VIDEO_DECODE_BITSTREAM_ENCRYPTION_SCHEMES_DATA_0020` | 报出的 profile 写一项 `D3D12DDI_VIDEO_DECODE_BITSTREAM_ENCRYPTION_NONE`，最多 `EncryptionSchemeCount` 项 | `answer_decode_schemes` |
| 5 | `PROCESS_SUPPORT` | `D3D12DDI_VIDEO_PROCESS_SUPPORT_DATA_0032` | 输入输出格式按公共层格式表的方向位、立体为 MONO、颜色空间与转换核对通过、尺寸 1～16384 时回答支持：`SupportFlags` SUPPORTED，特性位 ALPHA_FILL、ALPHA_BLENDING、ROTATION、FLIP，去隔行默认 BOB（`IEP2` 硬件可用、输入格式 NV12 且宽高不超过 1920×1088 时另报 CUSTOM），滤镜位亮度、对比度、色调、饱和度，缩放上下界 1 与 16384。否则 `SupportFlags` 0 | `answer_process_support`；格式与转换取 `VideoProcessorState.h` 与 C 外壳的 `vcore_c_vp_*`，滤镜范围逐项取 |
| 6 | `PROCESS_MAX_INPUT_STREAMS` | `D3D12DDI_VIDEO_PROCESS_MAX_INPUT_STREAMS_DATA_0020` | 类报出时写公共层的最大输入路数（8），否则 0 | `answer_process_max_streams` |
| 7 | `PROCESS_REFERENCE_INFO` | `D3D12DDI_VIDEO_PROCESS_REFERENCE_INFO_DATA_0020` | 入参 `DeinterlaceMode` 含 `CUSTOM` 位且 `IEP2` 可用时 `PastFrames` 1、`FutureFrames` 1；其余为 0、0。含 `CUSTOM` 位而 `IEP2` 不可用时写一行原因后回答 0、0 | `answer_process_reference_info` |
| 8 | `DECODER_HEAP_SIZE` | `D3D12DDI_VIDEO_DECODER_HEAP_SIZE_DATA_0033`、`_0072`（同大小同布局） | profile 报出且格式为该行格式时 L0 是 C 外壳 `vcore_c_dec_heap_bytes` 的块和，L1 为 0。设备启用的视频扩展特性版本早于 `0072_0` 时按 `_0033` 回答，不读 `Protected` 位置上的补齐字节。受保护的堆、profile 没报出、格式不符或库拒绝尺寸时 L0 与 L1 为 0 并写一行原因。`NodeMask` 收 0 与 1 | `answer_decoder_heap_size` |
| 9 | `PROCESSOR_SIZE` | `D3D12DDI_VIDEO_PROCESSOR_SIZE_DATA_0032`、`_0043`、`_0072`（64 位下同大小同布局，32 位下旧版小 8 字节） | L0 与 L1 都写 `D3D12_VIDEO_PROCESSOR_CONST_BLOCK_BYTES`（0）。设备启用的视频扩展特性版本早于 `0072_0` 时按 `_0032`、`_0043` 回答，不读 `Protected` 位置上的补齐字节。受保护的处理器写一行原因后仍为 0。`NodeMask` 收 0 与 1 | `answer_processor_size` |
| 10 | `DECODE_PROFILE_COUNT` | `D3D12DDI_VIDEO_DECODE_PROFILE_COUNT_DATA_0032` | 解码报出时写计划报出的行数（最多 6），否则 0 | `answer_decode_profile_count` |
| 11 | `DECODE_FORMAT_COUNT` | `D3D12DDI_VIDEO_DECODE_FORMAT_COUNT_DATA_0032` | 报出的 profile 写该行的输出格式数（AV1 2，其余 1），否则 0 并写一行原因 | `answer_decode_format_count` |
| 12 | `DECODE_BITSTREAM_ENCRYPTION_SCHEME_COUNT` | `D3D12DDI_VIDEO_DECODE_BITSTREAM_ENCRYPTION_SCHEME_COUNT_DATA_0032` | 报出的 profile 写 1（只有 NONE），否则 0 并写一行原因 | `answer_decode_scheme_count` |
| 13 | `CRYPTO_SESSION_SUPPORT` | `D3D12DDI_VIDEO_CRYPTO_SESSION_SUPPORT_DATA_0030` | 回 `E_INVALIDARG`，不写 `pData`，写一行原因（扩展特性登记表没有 CONTENT_PROTECTION 行） | `answer_crypto_unavailable` |
| 14 | `CONTENT_PROTECTION_SYSTEM_COUNT` | `D3D12DDI_VIDEO_CONTENT_PROTECTION_SYSTEM_COUNT_DATA_0030` | 同 13 | `answer_crypto_unavailable` |
| 15 | `CONTENT_PROTECTION_SYSTEM_SUPPORT` | `D3D12DDI_VIDEO_CONTENT_PROTECTION_SYSTEM_SUPPORT_DATA_0030` | 同 13 | `answer_crypto_unavailable` |
| 16 | `CRYPTO_SESSION_TRANSFORM_SUPPORT` | `D3D12DDI_VIDEO_CRYPTO_SESSION_TRANSFORM_SUPPORT_DATA_0030` | 同 13 | `answer_crypto_unavailable` |
| 18 | `DECODE_HISTOGRAM` | `D3D12DDI_VIDEO_DECODE_HISTOGRAM_DATA_0041` | profile 报出、`DecodeFormat` 是该 profile 的输出格式且为 NV12 或 P010、宽高在 `DECODE_SUPPORT` 的尺寸界内时写 `Components` 0x7、`BinCount` 256、`CounterBitDepth` 32。否则三项 0，并按 `profile`、`format`、`size` 写原因 | `answer_decode_histogram`；取值取 `d3d12_video_dec_post_rules.h` 的 `d3d12_video_dec_hist_caps`，见[解码直方图与解码时转换的设计](../histogram/design.md) |
| 19 | `FEATURE_AREA_SUPPORT` | `D3D12DDI_VIDEO_FEATURE_AREA_SUPPORT_DATA_0053` | 三位是三类报出取值：解码、处理、编码。`NodeIndex` 收 0 | `answer_feature_area`；三类判定是 `d3d12_video_rules.h` 的 `d3d12_video_classes_judge` |
| 20 | `MOTION_ESTIMATOR` | `D3D12DDI_VIDEO_MOTION_ESTIMATOR_DATA_0053`、`_0060` | 不支持：`BlockSizeFlags`、`PrecisionFlags`、`DifferencesMetricFlags` 全 0，`SizeRange` 全 0 | `answer_motion_estimator` |
| 21 | `MOTION_ESTIMATOR_SIZE` | `D3D12DDI_VIDEO_MOTION_ESTIMATOR_SIZE_DATA_0053`、`_0060` | 四个池大小全 0。`NodeMask` 收 0 与 1 | `answer_motion_estimator_size` |
| 22 | `EXTENSION_COMMAND_COUNT` | `D3D12DDI_VIDEO_EXTENSION_COMMAND_COUNT_DATA_0063` | `CommandCount` 0 | `answer_ext_cmd_count` |
| 23 | `EXTENSION_COMMANDS` | `D3D12DDI_VIDEO_EXTENSION_COMMANDS_DATA_0063` | 回 `E_INVALIDARG`，不写 `pData`：没有扩展命令可查 | `answer_ext_cmds_unavailable` |
| 24 | `EXTENSION_COMMAND_PARAMETER_COUNT` | `D3D12DDI_VIDEO_EXTENSION_COMMAND_PARAMETER_COUNT_DATA_0063` | 同 23 | `answer_ext_cmds_unavailable` |
| 25 | `EXTENSION_COMMAND_PARAMETERS` | `D3D12DDI_VIDEO_EXTENSION_COMMAND_PARAMETERS_DATA_0063` | 同 23 | `answer_ext_cmds_unavailable` |
| 26 | `EXTENSION_COMMAND_CAPS` | `D3D12DDI_VIDEO_EXTENSION_COMMAND_CAPS_DATA_0063` | 同 23 | `answer_ext_cmds_unavailable` |
| 27 | `EXTENSION_COMMAND_SIZE` | `D3D12DDI_VIDEO_EXTENSION_COMMAND_SIZE_DATA_0063` | 同 23 | `answer_ext_cmds_unavailable` |
| 28 | `DECODE_PROTECTED_RESOURCES` | `D3D12DDI_VIDEO_DECODE_PROTECTED_RESOURCES_DATA_0072` | 不支持：`SupportFlags` NONE | `answer_decode_protected` |
| 29 | `PROCESS_PROTECTED_RESOURCES` | `D3D12DDI_VIDEO_PROCESS_PROTECTED_RESOURCES_DATA_0072` | 不支持：`SupportFlags` NONE | `answer_process_protected` |
| 30 | `MOTION_ESTIMATOR_PROTECTED_RESOURCES` | `D3D12DDI_VIDEO_MOTION_ESTIMATOR_PROTECTED_RESOURCES_DATA_0072` | 不支持：`SupportFlags` NONE | `answer_me_protected` |
| 31 | `ENCODER_CODEC` | `D3D12DDICAPS_VIDEO_ENCODER_CODEC_DATA_0080` | 类报出且该标准的专利开关为开时 `IsSupported` 为真；H.264 与 HEVC 之外的编码标准为假 | `answer_encoder_codec` |
| 32 | `ENCODER_PROFILE_LEVEL` | `D3D12DDICAPS_VIDEO_ENCODER_PROFILE_LEVEL_DATA_0080_2` | H.264 的 MAIN 与 HIGH、HEVC 的 MAIN 支持；支持时写 level 的上下界。H.264 是 0 与 16，HEVC 是 0 与 10 且 tier 为 MAIN | `answer_encoder_profile_level` |
| 33 | `ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT` | `D3D12DDICAPS_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT_DATA_0080_2` | `ResolutionRatiosCount` 0 | `answer_encoder_ratios_count` |
| 34 | `ENCODER_OUTPUT_RESOLUTION` | `D3D12DDICAPS_VIDEO_ENCODER_OUTPUT_RESOLUTION_DATA_0080_2` | 支持时最小 64×64、最大 4096×2304，宽与高的倍数要求都是 2。入参 `ResolutionRatiosCount` 不等于第 33 类的回答（0）时回 `E_INVALIDARG`，不写出参、不写比例数组 | `answer_encoder_output_resolution` |
| 35 | `ENCODER_INPUT_FORMAT` | `D3D12DDICAPS_VIDEO_ENCODER_INPUT_FORMAT_DATA_0080_2` | 仅收 NV12；P010 与 YUY2 为假 | `answer_encoder_input_format` |
| 36 | `ENCODER_RATE_CONTROL_MODE` | `D3D12DDICAPS_VIDEO_ENCODER_RATE_CONTROL_MODE_DATA_0080` | CQP、CBR、VBR 为真，QVBR 为假；ABSOLUTE_QP_MAP 在启用的视频特性版本不低于 41（0110_0）或没有启用记录时为真，否则为假并写原因（`qp-map-video-version`） | `answer_encoder_rc_mode`；版本判定是 `d3d12_video_enc_rule_qpmap_usable` |
| 37 | `ENCODER_INTRA_REFRESH_MODE` | `D3D12DDICAPS_VIDEO_ENCODER_INTRA_REFRESH_MODE_DATA_0080_2` | 先核 profile 与 `Level`（描述读不出或超出第 32 类的范围时不支持），再判模式：仅收 NONE | `answer_encoder_intra_refresh`；`Level` 经 `encode_level_input_ok` 与 `d3d12_video_enc_rule_level` |
| 38 | `ENCODER_FRAME_SUBREGION_LAYOUT_MODE` | `D3D12DDICAPS_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_DATA_0080_2` | 先核 profile 与 `Level`（同第 37 类），再判模式：仅收 FULL_FRAME | `answer_encoder_subregion_mode` |
| 39 | `ENCODER_HEAP_SIZE` | `D3D12DDICAPS_VIDEO_ENCODER_HEAP_SIZE_DATA_0080_2` | 堆描述经 `d3d12_video_enc_rule_heap` 核对（与建堆同一函数）：`Flags` 只收 NONE、清单只收一项、级别容纳得下这一项。支持时 L0 是 `d3d12_video_enc_heap_bytes` 的三块之和，L1 为 0；不支持时两项为 0。只写 `IsSupported` 与两个容量，`HeapDesc` 不改。`NodeMask` 收 0 与 1 | `answer_encoder_heap_size` |
| 40 | `ENCODER_CODEC_CONFIGURATION_SUPPORT` | `_0080_2`、`_0082_0`、`_0083_0` | H.264 按出参语义写支持位与去块方式：MAIN `0x41`（CABAC 加受限帧内预测）、HIGH `0x49`（另加自适应 8×8 变换）、去块 `0x7`。HEVC 按入参语义判，库收 CTU 64、CU 8×8～64×64、TU 4×4～32×32、变换层次深度 0/0，支持时把收下的支持位 `0x98` 写进调用方指着的结构；入参带非对称运动分割的“要求”`0x20` 时回答不支持并写 `am-required`（这一位表示“恒开”，本驱动不恒开）；mesa 依次试的六组都不相合。结构本身只写 `IsSupported` | `answer_encoder_codec_config` |
| 41 | `ENCODER_SUPPORT` | `D3D12DDICAPS_VIDEO_ENCODER_SUPPORT_DATA_0080_2`、`_0082_0`、`_0083_0` | 按验证位逐项判，全部通过时置 `GENERAL_SUPPORT_OK`：支持位 0x343（`_0080_2` 为 0x43）；启用的视频特性版本低于 41 时不报告 QP 图，支持位 0x303（`_0080_2` 为 0x03），`ABSOLUTE_QP_MAP` 判 0x20、`ENABLE_DELTA_QP` 判 0x40，`QPMapRegionPixelsSize` 0（45、54 类同）。`_0080_2` 另判 profile 与 level，`_0082_0` 起的版不判这两项。结构本身只写 `ValidationFlags` 与 `SupportFlags`；建议 profile、建议 level 与每分辨率限制（按清单项数逐项）经调用方给的指针写 | `answer_encoder_support`；建议级别取 `d3d12_video_enc_rule_min_level` |
| 42 | `ENCODER_CODEC_PICTURE_CONTROL_SUPPORT` | `D3D12DDICAPS_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT_DATA_0080_2` | 支持时 L0 的 P 一个参考、L0 的 B 0、L1 的 B 0；缺省仅 H.264 报长期参考 1、DPB 容量 2（适配器键 `VideoEncodeH264Ltr` 缺省开，显式写非 1 关闭时两者均为长期参考 0、DPB 容量 1），HEVC 恒为 0 与 1；`PictureSupport` 的描述合法时先清零，不支持时五项为 0 | `answer_encoder_pic_ctrl_support` |
| 43 | `ENCODER_RESOURCE_REQUIREMENTS` | `D3D12DDICAPS_VIDEO_ENCODER_RESOURCE_REQUIREMENTS_DATA_0080_2` | 码流缓冲对齐 8、元数据缓冲对齐 8、元数据缓冲大小 152 字节；支持与否按标准、profile、NV12 与尺寸判 | `answer_encoder_resource_requirements` |
| 44 | `ENCODER_FRAME_SUBREGION_LAYOUT_CONFIG` | `D3D12DDI_FEATURE_DATA_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_CONFIG_0095`（没有 `*_DATA_` 命名的一份） | H.264 与 HEVC 都 `IsSupported` 为假，回 `S_OK` | `answer_encoder_subregion_config` |
| 45 | `ENCODER_SUPPORT1` | `D3D12DDICAPS_VIDEO_ENCODER_SUPPORT1_DATA_0096` | 与 `_0083_0` 的判定同一组，另带子区域布局的输入（`SubregionFrameEncodingData` 是入参，不改）；`MaxQualityVsSpeed` 0 | `answer_encoder_support1` |
| 46 | `ARCHITECTURE` | `D3D12DDICAPS_TYPE_VIDEO_ARCHITECTURE_DATA_0098` | 三个架构实体均返回 `IOCoherent` TRUE（全部 CPU 可见堆均按写合并 `MmWriteCombined` 映射、无脏 CPU 缓存行，满足 `D3D12Core.dll` 对 `READBACK` 编码码流与解析缓冲的校验；x64 仿真进程中运行时不调用本项而直接写入 TRUE，见 [platform.md](platform.md)） | `answer_architecture` |
| 47 | `ENCODER_RESOURCE_REQUIREMENTS1` | `D3D12DDICAPS_VIDEO_ENCODER_RESOURCE_REQUIREMENTS1_DATA_0102` | 前九个字段与 43 类对同一输入的回答相同；三个元数据纹理尺寸与三个 PSNR 出参 0。入参 `OptionalMetadata` 不是 NONE 时回 `IsSupported=FALSE` 并写原因（`optional-metadata`） | `answer_encoder_resource_requirements1` |
| 48 | `ENCODER_QPMAP_INPUT` | `D3D12DDICAPS_VIDEO_ENCODER_QPMAP_INPUT_0103` | 不支持：`IsSupported` FALSE、`MapSourcePreferenceRanking` 0、`BlockSize` 0；写一行 `not supported by this driver`（每类只写第一次） | `answer_encoder_qpmap_input` |
| 49 | `ENCODER_DIRTY_REGIONS` | `D3D12DDICAPS_ENCODER_DIRTY_REGIONS_0103` | 不支持：`SupportFlags` NONE、`MapSourcePreferenceRanking` 0；写一行原因 | `answer_encoder_dirty_regions` |
| 50 | `ENCODER_MOTION_SEARCH` | `D3D12DDICAPS_VIDEO_ENCODER_MOTION_SEARCH_0107` | 不支持：`SupportFlags` NONE，`MaxMotionHints`、`MinDeviation`、`MaxDeviation`、`MapSourcePreferenceRanking` 与 `MotionUnitPrecisionSupport` 都 0；写一行原因 | `answer_encoder_motion_search` |
| 51 | `ENCODER_RESOLVE_INPUT_PARAM_LAYOUT` | `D3D12DDICAPS_VIDEO_ENCODER_RESOLVE_INPUT_PARAM_LAYOUT_0103` | 不支持：`IsSupported` FALSE、`MaxResolvedBufferAllocationSize` 0；写一行原因 | `answer_encoder_resolve_input_layout` |
| 52 | `PROCESS_SUPPORT1` | `D3D12DDI_VIDEO_PROCESS_SUPPORT1_DATA_0106` | 到 `FilterRangeSupport` 为止的字段交给 5 类的回答函数写（因此去隔行在满足 `IEP2` 可用、NV12 与 1920×1088 时与 5 类同报 `CUSTOM`；输入是 `CUSTOM` 时按复合级替换后的输入格式与输出空间计算，不触发 `CUSTOM` 去隔行）。输入颜色空间不是 `CUSTOM` 时 `SupportLUT` 的四个出参为 0、三个入参不改。是 `CUSTOM` 时先核两张表的格式（五种 RGB 格式），再把输入一侧换成 `Format3DLUT` 与 `ColorSpace3DLUTOutput`（该空间是 YCbCr 时格式取 AYUV）与输出做共用判定：通过时 `Flags` 0x7、`Native1DLUTSize` 1024、`Interpolation3DLUTFlags` 0x3、`Dimension3DLUTFlags` 0xF，否则四者 0 并按短词写原因 | `answer_process_support1`；短词与日志见[视频处理查找表的参考](../lut/reference.md) |
| 53 | `PROCESSOR_SIZE2` | `D3D12DDI_VIDEO_PROCESSOR_SIZE2_DATA_0106` | 与 9 类的 `_0072` 相同：L0、L1 都是 0；受保护的处理器写原因后仍为 0。另逐路核 `ConfigurationLUT`（与建处理器同一个函数）：`CUSTOM` 的流必须开 ENABLE 且配置有效，已定义颜色空间的流必须全 0；不合回 `E_INVALIDARG` 并写一行（流号、字段与取值）。路数超过 8 时不逐路核 | `answer_processor_size2`；短词见[视频处理查找表的参考](../lut/reference.md) |
| 54 | `ENCODER_SUPPORT2` | `D3D12DDICAPS_VIDEO_ENCODER_SUPPORT2_DATA_0107` | 到 `MaxQualityVsSpeed` 为止与 45 类对同一输入的回答相同；取 CPU 缓冲的 `QPMap` 不论 `Enabled` 都照 45 类回答；取 GPU 纹理的 `QPMap` 与 `DirtyRegions`、`MotionSearch`、`FrameAnalysis` 任一 `Enabled` 时 `SupportFlags` 回 NONE，`ValidationFlags` 在 45 类的判定位之外置 0x2000、0x4000、0x8000、0x10000 中对应的位，写原因（`input-map`）；每分辨率限制的新字段 0。运行时只在启用的视频特性版本不低于 41 时调用这一类 | `answer_encoder_support2` |
| 55 | `ENCODER_HEAP_SIZE1` | `D3D12DDICAPS_VIDEO_ENCODER_HEAP_SIZE_DATA_0110_0` | `Pow2DownscaleFactor` 为 0 时与 39 类对同一输入的回答相同（描述前缀交给 39 的回答函数，出参写进新结构的偏移）；不是 0 时 `IsSupported` FALSE、两个池容量 0，写原因（`frame-analysis`） | `answer_encoder_heap_size1` |
| 56 | `ENCODER_RATE_CONTROL_FRAME_ANALYSIS` | `D3D12DDICAPS_VIDEO_ENCODER_RATE_CONTROL_FRAME_ANALYSIS_DATA_0110_0` | 不支持：`SupportFlags` NONE；写一行原因（结构里只有这一项出参） | `answer_encoder_rc_frame_analysis` |

结构名与类型号的出处是 WDK 头 `d3d12umddi.h` 的 `D3D12DDICAPS_TYPE_VIDEO_0020` 枚举与各结构定义 [SDK: um/d3d12umddi.h:4327-4379]。解码 profile 的六个 GUID 与 D3D11 的同名 profile 逐字节相同，出处是 `dxva.h` 的 `DXVA_Mode*`。

## 表与版本

VIDEO 扩展特性报两个版本，新的在前：44（`D3D12DDI_FEATURE_VERSION_VIDEO_0113_0`）与 30（`D3D12DDI_FEATURE_VERSION_VIDEO_0099_0`）。启用的版本由 `pfnEnableExtendedFeature` 记进设备对象与适配器对象（后者一行 `adapter %p VIDEO feature version: recorded %u (previous %u)`）；填表按适配器上记下的版本取结构，启用之前就要表时按 30 装并写一行 `pfnFillDDITable: video table requested before the video feature is enabled, using the 0099_0 (30) layout`。

| 表（表类型） | 启用 30 | 启用 44 |
|---|---|---|
| 设备视频（4） | `D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0`，26 项，208 / 104 字节 | `D3D12DDI_DEVICE_FUNCS_VIDEO_0110`，26 项，208 / 104 字节 |
| 视频解码命令列表（12） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_DECODE_0094`，15 项，120 / 60 字节 | 同左 |
| 视频处理命令列表（14） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0094`，15 项，120 / 60 字节 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0106`，15 项，120 / 60 字节 |
| 视频编码命令列表（21） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0094`，18 项，144 / 72 字节 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0103`，19 项，152 / 76 字节 |
| 视频队列（11、13、22） | `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020`，5 项，40 / 20 字节 | 同左 |

设备视频表 0110 的四个换型入口（`d3d12_video_ddi_ver.c`）：

| 项 | 入口 | 新版比旧版多出的字段 | 缺省值 |
|---|---|---|---|
| 7 `pfnCalcPrivateVideoProcessorSize` | `d3d12_ddi_0110_pfnCalcPrivateVideoProcessorSize` | 每路输入的 `ConfigurationLUT`（`D3D12DDI_VIDEO_PROCESS_LUT_TRANSFORM_CONFIGURATION_0111_0`） | 全 0（`ConfigFlags` 为 NONE） |
| 8 `pfnCreateVideoProcessor` | `d3d12_ddi_0110_pfnCreateVideoProcessor` | 同上 | 同上 |
| 23 `pfnCalcPrivateVideoEncoderHeapSize` | `d3d12_ddi_0110_pfnCalcPrivateVideoEncoderHeapSize` | `Pow2DownscaleFactor` | 0 |
| 24 `pfnCreateVideoEncoderHeap` | `d3d12_ddi_0110_pfnCreateVideoEncoderHeap` | 同上 | 同上 |

设备视频表 0110 的第 7、8 项转调 `_0106` 入口（`d3d12_video_vp.c`）：建参大小与版本 30 相同，建立入口存下每路的 `ConfigurationLUT`。输入颜色空间是 `CUSTOM` 的一路必须开 `ENABLE` 且配置有效；颜色空间已定义的一路必须不带任何位；配置不合时按正常拒绝写 `pfnCreateVideoProcessor: reject field=…` 并回 `E_INVALIDARG`。版本 30 的 `_0072` 入口没有查找表一项，行为不变。处理列表 0106 的第 9 项把参数原样交给 `_0106` 录制入口（`d3d12_video_vp_record.c`），开了查找表的帧进入每帧核对。编码器堆的第 23、24 项在多出的 `Pow2DownscaleFactor` 不是缺省值时写原因拒绝：建立回 `E_INVALIDARG`，私有大小回旧参数的大小。处理列表与编码列表的换型项在同一文件（`d3d12_video_ddi_ver.c`）。

## 永久桩

21 个永久桩由 `D3D12_DDI_VIDEO_PERMANENT_STUBS` 生成，名单的生成规则是成员名含 `MotionEstimator`、`MotionVector`、`EstimateMotion`、`ExtensionCommand` 或 `ProtectedResourceSession`。其中设备视频表的 10 项保持桩，三张视频命令列表表的 11 项由视频区装上"调到即置列表错误并写成员名"的实现。运动估计、视频扩展命令与受保护会话的能力仍报"不支持"。

| 表 | 成员 | 现在的行为 |
|---|---|---|
| 设备视频表 | `pfnCalcPrivateVideoMotionEstimatorSize`、`pfnCreateVideoMotionEstimator`、`pfnDestroyVideoMotionEstimator`、`pfnCalcPrivateVideoMotionVectorHeapSize`、`pfnCreateVideoMotionVectorHeap`、`pfnDestroyVideoMotionVectorHeap`、`pfnCalcPrivateVideoExtensionCommandSize`、`pfnCreateVideoExtensionCommand`、`pfnDestroyVideoExtensionCommand`、`pfnExecuteDeviceVideoExtensionCommand` | 保持桩；能力报"不支持"，运行时不应调到 |
| 视频解码命令列表表 | `pfnSetProtectedResourceSession`、`pfnInitializeVideoExtensionCommand`、`pfnExecuteVideoExtensionCommand` | 调到时置列表错误 `E_NOTIMPL` 并把成员名写进原因行；受保护会话的空句柄接受且不写日志 |
| 视频处理命令列表表 | `pfnSetProtectedResourceSession`、`pfnInitializeVideoExtensionCommand`、`pfnExecuteVideoExtensionCommand` | 同上；处理列表的错误经 3D 列表对象自己的出错路径 |
| 视频编码命令列表表 | `pfnEstimateMotion`、`pfnSetProtectedResourceSession`、`pfnResolveVideoMotionVectorHeap`、`pfnInitializeVideoExtensionCommand`、`pfnExecuteVideoExtensionCommand` | 同上 |

视频队列表没有永久桩。列表一级的 11 项不落到通用桩：运行时调到某个成员时，列表进入出错态，经 `pfnSetCommandListErrorCb` 报一次 `E_NOTIMPL`，原因行以成员名开头。同一张列表的同一次录制只报第一次；关闭再复位之后的新一次录制仍然报告。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnGetCaps(video): invalid argument: pArgs is NULL, return E_INVALIDARG (0x80070057)` | 查询参数为空 | 仅写第一次 |
| `pfnGetCaps(video): invalid argument: hDrvDevice is NULL, return E_INVALIDARG (0x80070057)` | 设备句柄为空 | 仅写第一次 |
| `pfnGetCaps(video): unsupported Type=%lu DataSize=%u pData=%s (not in the video answer table), return E_NOTIMPL (0x80004001)` | 表外类型 | 每一类型仅写第一次 |
| `pfnGetCaps(video): invalid argument: Type=%lu DataSize=%u pData=%s (accepted DataSize=%s), return E_INVALIDARG (0x80070057)` | `pData` 为空或大小不符 | 每一类型仅写第一次 |
| `pfnGetCaps(video): invalid argument: Type=%lu NodeIndex=%u, this device answers node 0 only, return E_INVALIDARG (0x80070057)` | 带 `NodeIndex` 的类收到非 0 节点 | 每一类型仅写第一次 |
| `pfnGetCaps(video): invalid argument: Type=%lu NodeMask=%u, this device answers node 0 only, return E_INVALIDARG (0x80070057)` | 带 `NodeMask` 的类收到 0 与 1 之外的取值 | 每一类型仅写第一次 |
| `pfnGetCaps(video): Type=%lu DataSize=%u answer=%s` | 一类的首次回答摘要 | 每一类型第一次回答时一行；详细开关打开时另写每次的详细行 |
| `video: caps verdict device %p: decode=%u process=%u encode=%u video-feature=%u (implemented %d/%d/%d, experimental switch %u, facts read)` | 设备的首次三类判定 | 每台设备第一次视频查询时一行 |
| `video: caps verdict device %p: decode=0 process=0 encode=0 video-feature=0 (the device has no adapter, video facts not read)` | 设备没有适配器，三类全假 | 同上 |
| `video: caps summary <节点映射> h264-switch=<原因>(<值>) hevc-switch=<原因>(<值>) enc-h264-switch=<原因>(<值>) enc-hevc-switch=<原因>(<值>) e08=<read\|read-failed><失败字段> backfill=%u size=%u ver=%u nodes=%u video-enable=%u running=%u video-caps-switch=<on\|off>` | 视频事实的汇总 | 适配器第一次被要事实时一行 |
| `video caps switch: RK_D3D12_VIDEO_CAPS="%s": unknown value, use 0 (accepted: 0, 1)` | 实验开关的取值不被认出 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: video decode not reported (the class verdict is decode=0), answer not supported` | 解码类没报出 | 每类仅写第一次 |
| `pfnGetCaps(video): Type=%lu: decode profile %s not supported (%s)%s` | 单个 profile 没报出 | 每个类型、profile 与原因仅写第一次 |
| `pfnGetCaps(video): Type=%lu: video process not reported (the class verdict is process=0), answer not supported` | 处理类没报出 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: process sample not supported (%s)%s` | 输入输出组合不支持 | 每一类型与原因仅写第一次 |
| `pfnGetCaps(video): Type=7 DeinterlaceMode=0x%x: IEP2 is unavailable, report PastFrames=0 FutureFrames=0` | `PROCESS_REFERENCE_INFO` 入参含 `CUSTOM` 位但 `IEP2` 不可用，回退回答 0/0 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: video encode not reported (the class verdict is encode=0), answer not supported` | 编码类没报出 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: encode query not supported (%s)%s` | 编码类与 47～56 里由编码回答的类的不支持原因（标准开关关、profile、level、格式、码率模式等）。第 37、38 类的 `level` 一行写 `Codec=%u Level=%u Tier=%u, the supported range is %u..%u (Type 32)`，描述读不出时原因短词是 `level-desc`，写 `Codec=%u Level desc invalid (DataSize=%u pointer=<NULL\|non-NULL>)`。第 39、41 类同样把描述读不出（`level-desc`）与取值不支持（`level`）分开；第 41、45 类求不出级别的短词是 `level-for-rate`，清单为空是 `resolution-list`，尺寸不合布局是 `resolution`。第 47 类的统计元数据请求是 `optional-metadata`（写 `OptionalMetadata=0x%x`），第 54 类的输入映射是 `input-map`（写四个 `Enabled` 取值），第 55 类的降采样倍数不是 0 时是 `frame-analysis`（写 `Pow2DownscaleFactor=%u`） | 每一类型与原因仅写第一次；不同原因的短词不同，互不吞掉 |
| `pfnGetCaps(video): Type=%lu: not supported by this driver (this capability class is not implemented), %s=%s` | 47～56 里本驱动不实现的能力类（48、49、50、51、56）：`%s=%s` 是 `IsSupported=FALSE` 或 `SupportFlags=NONE` | 每一类只写第一次 |
| `pfnGetCaps(video): invalid argument: Type=%lu Codec=%u ResolutionRatiosCount=%u, Type 33 answers %u ratios and the two counts must match, return E_INVALIDARG (0x80070057)` | 第 34 类的比例项数与第 33 类的回答不等 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: MaxReferenceFramesInDPB=%u is above MaxDPBCapacity=%u reported by Type 42; this input is not a support criterion, the limit of one L0 entry per frame is checked when EncodeFrame is recorded` | 综合查询（41、45）收到的 `MaxReferenceFramesInDPB` 大于 `MaxDPBCapacity`；说明行，不表示不支持（规则见[视频编码的平台规则](../encoder/platform.md)的"综合查询的 `MaxReferenceFramesInDPB`"） | 每一类型与取值仅写第一次 |
| `pfnGetCaps(video): Type=%lu: decode conversion not supported (no conversion path), SupportFlags=0` | 解码转换不支持 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: decode histogram not supported (Components=0 BinCount=0 CounterBitDepth=0)` | 解码直方图不支持 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: decode protected resources not supported (SupportFlags=0)` | 解码受保护资源不支持 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: process protected resources not supported (SupportFlags=0)` | 处理受保护资源不支持 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: motion estimation not supported (BlockSizeFlags=0 PrecisionFlags=0 DifferencesMetricFlags=0 SizeRange=0)` | 运动估计不支持 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: motion estimator size not supported (all four pool sizes 0)` | 运动估计对象大小全 0 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: motion estimator protected resources not supported (SupportFlags=0)` | 运动估计受保护资源不支持 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu: no video extension commands (CommandCount=0)` | 扩展命令 0 条 | 仅写第一次 |
| `pfnGetCaps(video): Type=%lu DataSize=%u: no video extension commands to query (CommandCount is 0), return E_INVALIDARG (0x80070057)` | 扩展命令类无命令可查 | 每一类型仅写第一次 |
| `pfnGetCaps(video): Type=%lu DataSize=%u: content protection not reported (the extended feature table has no CONTENT_PROTECTION row), return E_INVALIDARG (0x80070057)` | 加密与内容保护四类 | 每一类型仅写第一次 |
| `pfnGetCaps(video): Type=%lu: architecture IOCoherent=TRUE (all CPU-visible heaps are mapped write-combined)` | 架构按写合并映射报 IO 一致 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device %p HighestAllowedFeatureNumber=%u *puFeatures in=%u: no extended feature supported, *puFeatures=0` | 上限低于 4 时报 0 个（缺省报着色器缓存一个特性，VIDEO 报出时报两个） | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device %p HighestAllowedFeatureNumber=%u *puFeatures in=%u: report %u feature(s), first=%u (count only)` | 两段式查询的第一段只写个数 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device %p HighestAllowedFeatureNumber=%u *puFeatures in=%u: wrote %u feature(s), first=%u` | 两段式查询的第二段写满数组 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatures: device %p HighestAllowedFeatureNumber=%u *puFeatures=%u is smaller than the %u supported feature(s), return E_INVALIDARG (0x80070057)` | 数组容量不足 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatureVersions: device %p Feature=%u: no extended feature supported, *puFeatureVersions=0` | 版本查询报 0 个 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatureVersions: device %p Feature=%u: %u version(s), first=%u (count only)` | 版本查询的第一段 | 仅写第一次 |
| `pfnGetSupportedExtendedFeatureVersions: device %p Feature=%u: wrote %u version(s), first=%u` | 版本查询的第二段 | 仅写第一次 |
| `pfnEnableExtendedFeature: device %p Feature=%u Version=%u: version is not one of the supported versions, return E_INVALIDARG (0x80070057)` | 版本不在版本表里 | 仅写第一次 |
| `pfnEnableExtendedFeature: device %p Feature=%u Version=%u: feature is not registered, return E_INVALIDARG (0x80070057)` | 特性不在登记表里 | 仅写第一次 |
| `pfnEnableExtendedFeature: device %p Feature=%u Version=%u: feature is not reported by this device, return E_INVALIDARG (0x80070057)` | 本设备不报该特性 | 仅写第一次 |
| `pfnEnableExtendedFeature: device %p Feature=%u Version=%u: enabled` | 启用成功 | 仅写第一次 |
| `pfnEnableExtendedFeature: video feature (2) version %u enabled on device %p, the video function tables answer from now on` | VIDEO 特性的启用函数 | 启用 VIDEO 时一行 |
| `pfnSetExtendedFeatureCallbacks: device %p Table=%d TableSize=%llu pTable=%p: no feature registers this callback table type, return E_INVALIDARG (0x80070057)` | 回调表类型没有对应的登记行（只有表类型 10 有，归着色器缓存一行） | 仅写第一次 |
| `pfnFillDDITable: filled <表名> table, TableType=%d TableSize=%llu TableNum=%u` | 一张表填好 | 每张表第一次填时一行。视频表的表名是 `video device`、`video decode list`、`video process list`、`video encode list`、`video decode queue`、`video process queue`、`video encode queue` |
| `pfnFillDDITable: video command list table number out of range: TableType=%d TableSize=%llu TableNum=%u (range 0..0), return E_INVALIDARG (0x80070057)` | 视频命令列表表的表号不是 0 | 每一表类型仅写第一次 |
| `pfnFillDDITable: video table requested before the video feature is enabled, using the 0099_0 (30) layout` | 没有 VIDEO 的启用记录就要视频表 | 仅写第一次 |
| `pfnCreateVideoProcessor: reject field=<短词> value=<取值> stream=<none\|output\|流号>, return E_INVALIDARG (0x80070057)` | 0106 版的建处理器核对每路的 `ConfigurationLUT`、格式对及其余各项，第一处不合 | 每一原因仅写第一次；短词见[视频处理查找表的参考](../lut/reference.md) |
| `pfnProcessFrame: reject field=<短词> value=<取值> stream=<output\|流号>, return E_INVALIDARG (0x80070057), the frame is not recorded` | 0106 版的一帧核对，含开了查找表的一路；这一帧不录制 | 每一原因仅写第一次；短词见[视频处理查找表的参考](../lut/reference.md) |
| `pfnCalcPrivateVideoEncoderHeapSize: Pow2DownscaleFactor=%u is not the default (0), the frame analysis downscale is not supported by this driver, the private size of the old heap description is answered` | 0110 版的编码器堆描述带降采样倍数 | 仅写第一次 |
| `pfnCreateVideoEncoderHeap: Pow2DownscaleFactor=%u is not the default (0), the frame analysis downscale is not supported by this driver, return E_INVALIDARG (0x80070057)` | 同上，建立入口 | 仅写第一次 |
| `pfnFillDDITable: invalid size: TableType=%d TableSize=%llu Expected=%s TableNum=%u, return E_INVALIDARG (0x80070057)` | 视频表大小不符 | 每一表类型仅写第一次 |
| `pfnFillDDITable: unknown table type: TableType=%d TableSize=%llu TableNum=%u, return E_NOTIMPL (0x80004001)` | 表类型不在处理范围 | 每一表类型仅写第一次 |
| `pfnSetCommandListErrorCb: video command list %p entered the error state: %s, HRESULT 0x%08lx, closed stays false` | 解码或编码列表调到列表一级的永久桩，或受保护会话收到非空句柄；`%s` 是下一行的原因 | 每张列表每次录制第一次 |
| `pfnSetCommandListErrorCb: command list %p: %s, HRESULT 0x%08lx, closed stays false` | 处理列表调到同一类入口；错误经 3D 列表对象自己的出错路径 | 每张列表每次录制第一次 |
| `%s: not implemented for a video command list` | 原因片段；`%s` 是成员名（例如 `pfnEstimateMotion`） | 同上面两行 |
| `%s: hProtectedResourceSession=%p is not supported: this driver reports no content protection` | 受保护会话收到非空句柄的原因片段；`%s` 是 `pfnSetProtectedResourceSession` | 同上面两行 |

"仅写第一次"的行由 `D3D12_LOG_ONCE` 按原因键去重，之后只计数；计数汇总由 `CloseAdapter` 写出，条目写成 `summary CloseAdapter: <调用点>:<原因键> x<次数>`。

## 实验开关

| 开关 | 位置与取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `RK_D3D12_VIDEO_CAPS` | 进程的环境变量。`0` 为关，`1` 为开；其它取值按关并写一行原因 | 0（未设） | 视频事实读取时读一次，存进适配器的事实；之后只读 |

开关为 1 时，有能力而未实现的类也报出。实验开关不放宽能力门槛：没有能力的类仍然不报。

## 适配器键的五个视频开关

| 开关 | 类型 | 作用 | 缺省 |
|---|---|---|---|
| `VideoDecodeH264` | 适配器键的 `REG_DWORD` | H.264 解码 profile 的专利开关；关时该行不报 | 关：INF 不写；没有这个值或不是 1 时为关（开发板测试由上板装包流程补写 1） |
| `VideoDecodeHevc` | 适配器键的 `REG_DWORD` | HEVC Main 与 Main10 两行共用的专利开关 | 关 |
| `VideoEncodeH264` | 适配器键的 `REG_DWORD` | H.264 编码的能力与回答 | 关 |
| `VideoEncodeHevc` | 适配器键的 `REG_DWORD` | HEVC 编码的能力与回答 | 关 |
| `VideoEncodeH264Ltr` | 适配器键的 `REG_DWORD` | H.264 编码长期参考与 MMCO：开时仅 H.264 第 42 类报 `MaxLongTermReferences=1`、`MaxDPBCapacity=2` 并接收 MMCO/L0 修改；关时两者都报 0 与 1 并拒收 MMCO/L0 修改 | 开（值不存在、非 `REG_DWORD` 或读数通道缺失都按开） |

五个开关在适配器第一次被要视频事实时读一次，之后只读。存在且值为 1 才视为开；没有这个值、类型不是 4 字节、读数通道缺失或调用失败都按关。

上板测试另用四个注册表开关改变视频单元的状态：`VideoEnable` 与 `VideoAv1` 影响节点映射与 `0xE08` 读数，`VideoEnc` 影响 VEPU580 的节点，`HwSch` 为 0 时不建硬件队列。它们不由本模块直接读取，经内核的节点表与 `0xE08` 的读数间接影响三类判定。
