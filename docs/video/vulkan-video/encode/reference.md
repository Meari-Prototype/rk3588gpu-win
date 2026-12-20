# 视频编码的参考

本文件列本模块的对外数值与接口：能力表、覆盖表、日志行、入口与结构，以及参考脚本给出的期望值。设计与依据见 [design.md](design.md) 与 [platform.md](platform.md)。

表里的"日志行"是源码中格式串的原文，`%p`、`%u`、`%llu`、`%` PRIu64 等按 printf 的口径解释。带"同一原因只写第一次"的行由驱动按原因键去重，之后只计数。

## 能力表

两种编码格式各一份能力，数值在 `panvk_video_enc_rules.h` 的一处给出。公共项：

| 项 | H.264 | H.265 |
|---|---|---|
| `minCodedExtent` | 64×64 | 64×64 |
| `maxCodedExtent` | 4096×2304 | 4096×2304 |
| `pictureAccessGranularity` | 16×16 | 64×64 |
| 两个码流对齐 | 8、8 | 8、8 |
| `maxDpbSlots`、`maxActiveReferencePictures` | 16、1 | 16、1 |
| `stdHeaderVersion` | H.264 编码头与其版本 | H.265 编码头与其版本 |
| 编码能力 `flags` | `0x3`（`PRECEDING_EXTERNALLY_ENCODED_BYTES`、`INSUFFICIENT_BITSTREAM_BUFFER_RANGE_DETECTION`） | 同左 |
| `rateControlModes` | `0x7`（`DISABLED`、`CBR`、`VBR`） | 同左 |
| `maxRateControlLayers`、`maxBitrate`、`maxQualityLevels` | 1、800,000,000、1 | 同左 |
| `encodeInputPictureGranularity` | 与 `pictureAccessGranularity` 相同 | 同左 |
| `supportedEncodeFeedbackFlags` | `0x7`（偏移、字节数、覆盖位） | 同左 |

各格式的专用项：

| 项 | H.264 | H.265 |
|---|---|---|
| `flags` | `0x40`（`PER_PICTURE_TYPE_MIN_MAX_QP`） | `0x40` |
| `maxLevelIdc` | 5.2（枚举 15，语法值 52） | 6.0（枚举 10，语法值 180） |
| 片数 | `maxSliceCount` 1 | `maxSliceSegmentCount` 1 |
| tile | 不适用 | `maxTiles` 1×1 |
| CTB 与变换块 | 不适用 | `ctbSizes` `0x4`（64×64）；`transformBlockSizes` `0xf`（4、8、16、32） |
| L0/L1 参考数 | P 帧 1、B 帧 0、L1 0 | 同左 |
| 时域层与子层 | `maxTemporalLayerCount` 1 | `maxSubLayerCount` 1 |
| `minQp`、`maxQp` | 0、51 | 0、51 |
| `stdSyntaxFlags` | `0x3fa38` | `0x1802` |

H.264 的 `stdSyntaxFlags` 按 profile 收窄：Constrained Baseline 去掉变换 8×8（`0x200`）与 CABAC（`0x1000`）两位（`0x3fa38 & ~0x1200` = `0x3e838`）；Main 去掉变换 8×8（`0x3f838`）；High 报全值。质量级别的首选熵编码在 Constrained Baseline 改为假。

质量级别（唯一的 0 级）：

| 项 | H.264 | H.265 |
|---|---|---|
| `preferredRateControlMode` | `DEFAULT` | `DEFAULT` |
| `preferredRateControlLayerCount` | 0 | 0 |
| `preferredRateControlFlags` | 0 | 0 |
| `preferredGopFrameCount`、`preferredIdrPeriod` | 60、60 | 60、60 |
| `preferredConsecutiveBFrameCount` | 0 | 0 |
| 时域层与子层 | `preferredTemporalLayerCount` 1 | `preferredSubLayerCount` 1 |
| `preferredConstantQp` | 26、26、26 | 26、26、26 |
| `preferredMaxL0ReferenceCount`、`L1` | 1、0 | 1、0 |
| 熵编码 | `preferredStdEntropyCodingModeFlag`：Main 与 High 为真，Constrained Baseline 为假 | 不适用 |

视频格式：编码输入报 `G8_B8R8_2PLANE_420_UNORM`、`OPTIMAL`，`imageCreateFlags` 含 `MUTABLE_FORMAT`、`EXTENDED_USAGE`、`VIDEO_PROFILE_INDEPENDENT`，用途含 `ENCODE_SRC` 与取样、拷贝；编码 DPB 报同一格式、tiling `OPTIMAL`，`imageCreateFlags` 含 `MUTABLE_FORMAT`、`EXTENDED_USAGE`、不带 `VIDEO_PROFILE_INDEPENDENT`，用途只有 `ENCODE_DPB`。`ENCODE_DST` 用途一律拒绝。用途同时含解码位与编码位的查询按两边求交；`ENCODE_DPB` 与别的用途同用、或 profile 列表多于一个编码 profile 时回 0 个格式。

## 覆盖表

覆盖函数在 `panvk_video_enc_params.c`：H.264 一支（SPS、PPS）与 H.265 一支（VPS、SPS、PPS）。每项的依据是编码库自写参数集的取值（`venc_h264_ps.c`、`venc_h265_ps.c`）或外部参数集入口的核对（`VENC_H264_EXT_PS`、`VENC_H265_EXT_PS`）。

### H.264 SPS

| 字段 | 改后 | 依据 |
|---|---|---|
| `pic_order_cnt_type` | 1、2 → 0 | 硬件只写类型 0 的片头；类型 1 的偏移项与类型 0 都不写 |
| `log2_max_pic_order_cnt_lsb_minus4` | `min(12, max(应用值, log2_max_frame_num_minus4 + 1))` | 类型 0 的 LSB 要装下 `frame_num` 的完整一圈；上限 12 是外部入口的界 |
| `max_num_ref_frames` | 1 | 库只编一个参考 |
| `separate_colour_plane_flag` | 0 | 只做 4:2:0；4:2:0 时按 7.4.2.1.1 推断为 0 |
| `qpprime_y_zero_transform_bypass_flag` | 0 | 库写 0 |
| `seq_scaling_matrix_present_flag` | 0 | 库不用缩放表 |
| `frame_mbs_only_flag` | 1 | 库只编帧；隔行 SPS 在覆盖之前拒绝 |
| `mb_adaptive_frame_field_flag` | 0 | 库只编帧 |

### H.264 PPS

| 字段 | 改后 | 依据 |
|---|---|---|
| `num_ref_idx_l0_default_active_minus1` | 0 | 库只编一个参考（`NumRefIdxL0` 为 1） |
| `num_ref_idx_l1_default_active_minus1` | 0 | 同上 |
| `weighted_pred_flag` | 0 | 库不用加权预测；外部入口只收 0 |
| `weighted_bipred_idc` | 0 | 不编 B 帧 |
| `pic_scaling_matrix_present_flag` | 0 | 库写 0 |
| `redundant_pic_cnt_present_flag` | 0 | 库写 0 |
| `bottom_field_pic_order_in_frame_present_flag` | 0 | 库只编帧 |
| `transform_8x8_mode_flag` | 0（profile 不是 High 时） | 这一位只跟在 High 的 PPS 里 |
| `entropy_coding_mode_flag` | 0（profile 是 Constrained Baseline 时） | 基准档要求 CAVLC；Main 与 High 照应用值 |

**H.264 的 PPS 覆盖表没有 `deblocking_filter_control_present_flag`**：这一项透传应用的值（外部参数集入口的 `DeblockPresent` 收 0 与 1）。这一位只出现在 H.265 的 PPS 覆盖表里，见下文。

### H.265 VPS

| 字段 | 改后 | 依据 |
|---|---|---|
| `vps_max_sub_layers_minus1` | 0 | 只有一个子层 |
| `vps_max_dec_pic_buffering_minus1[0]` | 库的 `VENC_H265_MAX_DEC_PIC_BUFFERING_MINUS1` | 库留本帧、参考帧与一份余量 |
| `vps_max_num_reorder_pics[0]` | 0 | 不用 B 帧，不重排 |
| `vps_max_latency_increase_plus1[0]` | 0 | 不限延迟 |

### H.265 SPS

| 字段 | 改后 | 依据 |
|---|---|---|
| `pic_width_in_luma_samples` | 按 8 向上对齐 | 库按最小 CU 8 算布局与码流 |
| `pic_height_in_luma_samples` | 按 8 向上对齐 | 同上 |
| `conformance_window_flag` 与 `conf_win_right_offset`、`conf_win_bottom_offset` | 尺寸不齐时置 1、补的像素除以 2 加进两个偏移 | 裁剪窗的单位是 2 像素 |
| `log2_min_luma_coding_block_size_minus3` | 0 | 最小 CU 8×8 |
| `log2_diff_max_min_luma_coding_block_size` | 3 | 一个 CTU 64×64（`log2(64/8)`） |
| `log2_min_luma_transform_block_size_minus2` | 0 | 最小变换块 4×4 |
| `log2_diff_max_min_luma_transform_block_size` | 3 | 变换块最大 32×32 |
| `max_transform_hierarchy_depth_inter` | 库的 `VENC_H265_MAX_TR_DEPTH`（0） | 不分层变换 |
| `max_transform_hierarchy_depth_intra` | 同上 | 同上 |
| `long_term_ref_pics_present_flag` | 0 | 库写 0 |
| `sps_temporal_mvp_enabled_flag` | 0 | 库写 0 |
| `pcm_enabled_flag` | 0 | 库写 0 |
| `scaling_list_enabled_flag` | 0 | 库写 0 |
| `separate_colour_plane_flag` | 0 | 只做 4:2:0 |
| `sps_max_sub_layers_minus1` | 0 | 只有一个子层 |
| `sps_max_dec_pic_buffering_minus1[0]` | 库的常量 | 与 VPS 同一组（7.4.7.1 要求两份相容） |
| `sps_max_num_reorder_pics[0]` | 0 | 与 VPS 同一组 |
| `sps_max_latency_increase_plus1[0]` | 0 | 与 VPS 同一组 |
| `num_short_term_ref_pic_sets` | 0 | 硬件在片头写短期参考集 |

固定项共 18 项，另有三项只在宽高不齐时改（`conformance_window_flag` 与两个偏移）。

`amp_enabled_flag` 不覆盖，照应用的值写进参数集与编码库的 `VENC_H265_EXT_PS.AmpEnabled`（收 0 与 1）。依据：

- VEPU580 的帧间 CU 只用 `PART_2Nx2N`：每个 CTU 有 85 个 PU，正好是 CU64、4 个 CU32、16 个 CU16、64 个 CU8 各一个 PU [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt 第 5.6.8.3.1 节 ROI_FMV_STRUCT，每 CTU 85 个 PU]；`0x3A0` 的 `cu_inter_e` 是各尺寸 CU 的插值候选数，硬件没有分区方式的开关；MPP 写 `amp_enabled_flag` 0，也不把它交给编码寄存器 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:83、ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c 的 vepu580_h265_set_slice_regs]。
- `PART_2Nx2N` 的 `part_mode` 码字在 `amp_enabled_flag` 为 0 与 1 时都是 "1"，帧内的 `part_mode` 与此标志无关；硬件写出的码流在两种取值下相同 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf 第 9.3.3.7 节表 9-45]。
- 覆盖对 FFmpeg 无效：FFmpeg 的 H.265 SPS 写 1，只取回尺寸、裁剪窗、CU 与 TU 尺寸、变换深度的覆盖 [参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode_h265.c:222、vulkan_encode_h265.c:1231-1253]；驱动若覆盖成 0，FFmpeg 写出的 SPS 仍是 1。

### H.265 PPS

| 字段 | 改后 | 依据 |
|---|---|---|
| `num_ref_idx_l0_default_active_minus1` | 0 | 库只编一个参考 |
| `num_ref_idx_l1_default_active_minus1` | 0 | 同上 |
| `init_qp_minus26` | 0 | 库的片头按 QP 26 写 `slice_qp_delta` |
| `cu_qp_delta_enabled_flag` | 1 | 库按 CU 调 QP |
| `diff_cu_qp_delta_depth` | 0 | 同上 |
| `sign_data_hiding_enabled_flag` | 0 | 库写 0 |
| `cabac_init_present_flag` | 1 | 库写 1 |
| `output_flag_present_flag` | 0 | 库写 0 |
| `num_extra_slice_header_bits` | 0 | 库写 0 |
| `weighted_pred_flag` | 0 | 不用加权预测 |
| `weighted_bipred_flag` | 0 | 不编 B 帧 |
| `transquant_bypass_enabled_flag` | 0 | 库写 0 |
| `tiles_enabled_flag` | 0 | 不用 tile |
| `entropy_coding_sync_enabled_flag` | 0 | 不用 WPP |
| `dependent_slice_segments_enabled_flag` | 0 | 一帧一片 |
| `deblocking_filter_control_present_flag` | 1 | 库写 1 |
| `pps_deblocking_filter_disabled_flag` | 0 | 库写 0（父位为 1 时才读写这一项） |
| `pps_beta_offset_div2` | 0 | 库写 0 |
| `pps_tc_offset_div2` | 0 | 库写 0 |
| `deblocking_filter_override_enabled_flag` | 0 | 库写 0；PPS 寄存器只有这一个去块字段 |
| `pps_scaling_list_data_present_flag` | 0 | `scaling_list_enabled_flag` 为 0 时 7.4.3.3.1 要求为 0 |
| `log2_parallel_merge_level_minus2` | 0 | 库写 0 |
| `slice_segment_header_extension_present_flag` | 0 | 库写 0 |
| `transform_skip_enabled_flag` | 0 | 外部入口只收 0 |
| `constrained_intra_pred_flag` | 0 | 外部入口只收 0 |

去块五项（`deblocking_filter_control_present_flag` 1、`pps_deblocking_filter_disabled_flag` 0、`pps_beta_offset_div2` 0、`pps_tc_offset_div2` 0、`deblocking_filter_override_enabled_flag` 0）一起钉：7.4.3.3.1 只在父位为 1 时读写后三项，硬件固定开去块、偏移 0、片头不带去块参数；应用给合法非缺省值时，若只钉 override，解码端会按 PPS 关去块或带偏移去块，参考帧与解码端不一致。

### 不改的字段

H.264：`profile_idc`、`level_idc`、`chroma_format_idc`、`bit_depth_luma_minus8`、`bit_depth_chroma_minus8`、VUI 各项、`frame_cropping` 四项、`log2_max_frame_num_minus4`、`direct_8x8_inference_flag`、`pic_init_qp_minus26`、两个色度 QP 偏移、`constrained_intra_pred_flag`、`deblocking_filter_control_present_flag`、两个参数集编号。

H.265：`general_profile_idc`、`general_level_idc`、`chroma_format_idc`、VUI 各项、`log2_max_pic_order_cnt_lsb_minus4`、`sample_adaptive_offset_enabled_flag`、`strong_intra_smoothing_enabled_flag`、`pps_loop_filter_across_slices_enabled_flag`、`pps_slice_chroma_qp_offsets_present_flag`、`lists_modification_present_flag`、两个色度 QP 偏移、参数集编号。

`videoMaintenance2` 打开时，上面列出的字段都是规范禁止覆盖的；覆盖函数不看这个开关，单测核对这些字段在覆盖前后逐项相同。

### 覆盖位与取回

位图：H.264 SPS 32 位、PPS 256 位；H.265 VPS 16 位、SPS 16 位、PPS 64 位。`hasStdSPSOverrides` 等取该编号的位，`hasOverrides` 取几项的或。以覆盖过的参数对象作模板建新对象时位图随之复制。

真实输入的覆盖位：FFmpeg 缺省的 H.264 High 参数集里 PPS 各项已是库的取值，`hasStdPPSOverrides` 为假；SPS 的 `pic_order_cnt_type` 为 2（无 B 帧时）、`log2_max_pic_order_cnt_lsb_minus4` 与 `max_num_ref_frames` 不同，`hasStdSPSOverrides` 为真。FFmpeg 缺省的 H.265 PPS 的 `deblocking_filter_control_present_flag` 为 0（FFmpeg 不写这一位），库写 1，驱动确实改了它，**`hasStdPPSOverrides` 为真**；SPS 的 CTB、TMVP 与宽高也不同（AMP 不覆盖，见上文），`hasStdSPSOverrides` 为真。

## 日志行

| 日志行原文 | 含义 |
|---|---|
| `panvk: video command buffer %p: vkCmdEncodeVideoKHR is recorded as unqualified (object=encode record %u field=%s value=%llu); %s` | 录制时某一项被拒，记录标不合格；每类原因在一条命令缓冲上只写第一次 |
| `panvk: video command buffer %p: vkCmdEncodeVideoKHR is recorded as unqualified (object=encode record %u field=%s); %s` | 不合格但没有具体拒绝项（不在编码范围、没有换算、换算拒绝） |
| `panvk: vkCmdEncodeVideoKHR frame refused (object=encode record %p session=%p codec=%u binding=%s field=%s value=%llu frame=%u; %s)` | 执行一帧时绑定或状态不合格，帧不提交；每类原因只写第一次 |
| `panvk: vkCmdEncodeVideoKHR frame failed (object=encode record %p session=%p codec=%u binding=%s field=%s value=%llu frame=%u; %s)` | 执行的一步失败（取地址、写表、提交、等待、结果、判定） |
| `panvk: vkCmdEncodeVideoKHR: session %p user sequence %llu (frame %u, codec %u): frame done, frame type %u, %u byte(s), average QP %u, verdict %u` | 一帧完成的详细日志 |
| `panvk: vkCmdEncodeVideoKHR: session %p user sequence %llu: CPU wait timed out after %u ms, still reading the result once` | CPU 等提交超时（仍取一次结果），同一原因只写第一次 |
| `panvk: vkCmdEncodeVideoKHR: session %p user sequence %llu: frame %u overshot its target (%llu bits), re-encoding with QP %u -> %u` | 单帧首遍超标，重编一次 |
| `panvk: vkCmdEncodeVideoKHR: the bitstream range of %llu bytes at video address 0x%llx reaches past 0xFFE00000 (the encoder's address limit), so the encoder sees %llu bytes (frame %u, encode record %p)` | 码流范围越过编码核的地址上限，按越过处截短 |
| `panvk: vkCmdControlVideoCodingKHR: session %p: the recorded rate control state was refused when it was recorded (field=%s value=%llu code=%u (%s)); the session's rate control state is not changed` | 录制时已被拒的码率控制，执行时只写一行、不改状态 |
| `panvk: vkCmdControlVideoCodingKHR: session %p: the rate control parameters are refused at the session's maxCodedExtent %ux%u (field=%s value=%llu code=%u (%s)); the session's rate control state is not changed` | 按会话尺寸重算码率配置被拒 |
| `panvk: video session parameters %p: overrode %s id %u (%s)` | 参数集的某一项被改过；详细日志 |
| `panvk: video session parameters %p: %s id %u: field %s value %lld is not defined by the standard, left unchanged (count=%u)` | 枚举的"未定"取值不改，写一行 |
| `panvk: video session parameters %p: refused H.264 SPS id %u (field=frame_mbs_only_flag value=0, field=pic_height_in_map_units_minus1 value=%u); only frame coding is supported …` | 隔行 SPS 拒绝 |
| `panvk: vkCreateVideoSession: refused (object=video session field=… value=…; …)` | 建会话时某一项不合格，字段与取值随原因不同 |
| `panvk: vkBindVideoSessionMemory: ignored the bindings (object=video session %p field=memoryBindings …)` | 绑定的个数、索引、句柄或会话种类不合规，记一行后忽略并回 `VK_SUCCESS` |

## 入口与结构

### 入口

| 入口 | 实现在 | 作用 |
|---|---|---|
| `vkGetPhysicalDeviceVideoCapabilitiesKHR` | `panvk_video_physical.c` | 编码能力：profile 受理、编码能力结构与该格式能力结构 |
| `vkGetPhysicalDeviceVideoFormatPropertiesKHR` | `panvk_video_physical.c` | 编码输入与编码 DPB 的视频格式 |
| `vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR` | `panvk_video_physical.c` | 唯一质量级别的属性 |
| `vkGetPhysicalDeviceImageFormatProperties2` | `panvk_physical_device.c`、`panvk_video_image.c` | 图像用途含编码位时的核对 |
| `vkCreateVideoSessionKHR`、`vkDestroyVideoSessionKHR` | `panvk_video_session.c`、`panvk_video_enc_session.c` | 建/拆编码会话 |
| `vkGetVideoSessionMemoryRequirementsKHR`、`vkBindVideoSessionMemoryKHR` | `panvk_video_session.c`、`panvk_video_enc_session.c` | 只编帧内的会话报一项内存绑定 |
| `vkCreateVideoSessionParametersKHR`、`vkUpdateVideoSessionParametersKHR`、`vkDestroyVideoSessionParametersKHR` | `panvk_video_session.c`、`panvk_video_enc_params.c` | 先调运行时，再执行覆盖 |
| `vkGetEncodedVideoSessionParametersKHR` | `panvk_video_enc_params.c` | 写出改过的参数集与覆盖位 |
| `vkCmdBeginVideoCodingKHR`、`vkCmdControlVideoCodingKHR`、`vkCmdEncodeVideoKHR`、`vkCmdEndVideoCodingKHR` | `panvk_video_cmd.c`、`panvk_video_enc_cmd.c` | 录制；`CONTROL` 的码率与质量级别 |
| `vkBeginCommandBuffer`、`vkEndCommandBuffer` 与视频队列上允许的其余命令 | `panvk_video_layer.c` | 视频命令缓冲按本模块记录，其余转到下一层 |
| 编码队列的 `driver_submit` | `panvk_video_queue.c` | 五步提交、段号、工作线程、`ENCODE` 与 `CONTROL` 的执行分支 |
| `vkCreateQueryPool`、`vkGetQueryPoolResults` 与 3D 队列的拷贝 | `panvk_vX_query_pool.c`、`panvk_query_copy.h` | 编码反馈查询的多报告存储与读取 |

### 结构

| 结构 | 归属 |
|---|---|
| `VkVideoCapabilitiesKHR`、`VkVideoEncodeCapabilitiesKHR`、`VkVideoEncodeH264CapabilitiesKHR`、`VkVideoEncodeH265CapabilitiesKHR` | 物理设备的编码能力 |
| `VkVideoEncodeQualityLevelPropertiesKHR`、`VkVideoEncodeH264/H265QualityLevelPropertiesKHR` | 质量级别 |
| `VkVideoFormatPropertiesKHR`、`VkVideoProfileListInfoKHR` | 视频格式与图像格式查询 |
| `VkVideoSessionCreateInfoKHR`、`VkVideoEncodeH264/H265SessionCreateInfoKHR` | 建编码会话 |
| `VkVideoSessionParametersCreateInfoKHR`、`…UpdateInfoKHR`、`…AddInfoKHR` | 参数对象与参数集 |
| `VkVideoEncodeSessionParametersGetInfoKHR`、`VkVideoEncodeSessionParametersFeedbackInfoKHR` | 取回参数集与覆盖位 |
| `VkVideoEncodeInfoKHR`、`VkVideoEncodeH264/H265PictureInfoKHR`、`VkVideoEncodeH264/H265NaluSliceSegmentInfoKHR` | 一帧的录制 |
| `VkVideoEncodeH264/H265DpbSlotInfoKHR`、`StdVideoEncodeH264/H265ReferenceInfo` | 重建槽与参考槽的参考信息 |
| `VkVideoEncodeRateControlInfoKHR`、`VkVideoEncodeRateControlLayerInfoKHR`、编码专用的码率结构与层结构 | `CONTROL` 的码率 |
| `VkVideoEncodeQualityLevelInfoKHR` | `CONTROL` 的质量级别 |
| `VkQueryPoolVideoEncodeFeedbackCreateInfoKHR`、`VkVideoProfileListInfoKHR` | 编码反馈查询池 |
| `VkVideoInlineQueryInfoKHR` | 一条编码命令的内联查询 |
| `VkVideoPictureResourceInfoKHR`、`VkVideoReferenceSlotInfoKHR` | 输入、重建与参考的绑定 |
| `VENC_H264_EXT_PS`、`VENC_H265_EXT_PS`、`VENC_H264_ENCODE_EXT`、`VENC_H265_ENCODE_EXT` | 换算结果（存在命令记录的换算块里） |
| `RKG_VID_SUB_ENC_PRIV` | 提交私有数据：16400 字节写表加 8 字节用户序号 |
| `rkgpu_video_enc_result` | `0xE0A` 的出参 |

### 会话、命令缓冲与队列

- 会话：`struct panvk_video_session` 之后另分配一块编码状态（`session->enc`），含编码格式、会话锁、已初始化位、码率状态、参考状态与只编帧内时的内存绑定。参数对象是驱动的外层结构：运行时的 `vk_video_session_parameters` 之后是五张位图。
- 命令缓冲：记录链表里 `ENCODE` 与 `CONTROL` 各是一种记录。`ENCODE` 的载荷含编码格式、三个参数集编号、输入与码流的绑定、setup 与参考槽的拷贝、查询、覆盖位与换算块（换算块随记录释放）。`CONTROL` 的载荷含 `RESET` 位、码率参数的一段副本、质量级别、码率不合格的详情。
- 队列：一份队列对象按族号的种类选角色表。编码队列的角色是 `MAIN` 与 `SHADOW_ENC`，都在 VEPU580 的节点上；一帧的写表提交是 16408 字节，角色固定 `SHADOW_ENC`。用户序号是进程内的 64 位计数，从 1 起。

## 参考脚本的期望表

参考脚本按规范与编码库的常量给出八节期望值，模块的数值、覆盖与判定与之一致。

### 第 1 节：DPB 每层的四块与合计（字节）

| 编码 | 宽高 | FBC 头 | FBC 体 | 缩略帧偏移 | 缩略帧 | 同位 MV 偏移 | 同位 MV | 合计 |
|---|---|---|---|---|---|---|---|---|
| H.264 | 64×64 | 8192 | 7680 | 16384 | 8192 | 24576 | 0 | 24576 |
| H.264 | 176×144 | 8192 | 46080 | 57344 | 8192 | 65536 | 0 | 65536 |
| H.264 | 352×288 | 8192 | 175104 | 184320 | 8192 | 192512 | 0 | 192512 |
| H.264 | 640×480 | 8192 | 476160 | 487424 | 24576 | 512000 | 0 | 512000 |
| H.264 | 1280×720 | 16384 | 1413120 | 1429504 | 65536 | 1495040 | 0 | 1495040 |
| H.264 | 1366×768 | 24576 | 1655808 | 1683456 | 73728 | 1757184 | 0 | 1757184 |
| H.264 | 1920×1080 | 40960 | 3179520 | 3223552 | 139264 | 3362816 | 0 | 3362816 |
| H.264 | 2560×1440 | 65536 | 5591040 | 5656576 | 237568 | 5894144 | 0 | 5894144 |
| H.264 | 3840×2160 | 131072 | 12533760 | 12664832 | 524288 | 13189120 | 0 | 13189120 |
| H.264 | 4096×2304 | 155648 | 14254080 | 14409728 | 598016 | 15007744 | 0 | 15007744 |
| H.265 | 64×64 | 8192 | 12288 | 20480 | 512 | 24576 | 256 | 28672 |
| H.265 | 176×144 | 8192 | 73728 | 81920 | 3072 | 86016 | 1280 | 90112 |
| H.265 | 352×288 | 8192 | 221184 | 229376 | 9216 | 241664 | 3584 | 245760 |
| H.265 | 640×480 | 8192 | 552960 | 561152 | 23040 | 585728 | 8704 | 598016 |
| H.265 | 1280×720 | 24576 | 1597440 | 1622016 | 66560 | 1691648 | 25088 | 1720320 |
| H.265 | 1366×768 | 24576 | 1757184 | 1781760 | 73216 | 1855488 | 27648 | 1884160 |
| H.265 | 1920×1080 | 40960 | 3317760 | 3358720 | 138240 | 3497984 | 51968 | 3551232 |
| H.265 | 2560×1440 | 65536 | 5898240 | 5963776 | 245760 | 6209536 | 92160 | 6303744 |
| H.265 | 3840×2160 | 139264 | 12902400 | 13041664 | 537600 | 13582336 | 201728 | 13787136 |
| H.265 | 4096×2304 | 155648 | 14548992 | 14704640 | 606208 | 15310848 | 227328 | 15540224 |

合计即一份重建帧的字节数，也是只编帧内的会话内存的大小；层距是合计按 64 KiB 取整。

### 第 2 节：级别

| 诊断 | 结论 |
|---|---|
| 4096×2304、30 帧/秒的 H.264 语法值 52 | `STD_VIDEO_H264_LEVEL_IDC_5_2` = 15 |
| 同一尺寸的 H.265 语法值 180 | `STD_VIDEO_H265_LEVEL_IDC_6_0` = 10 |
| 1280×720、30 帧/秒 | H.264 语法值 31、H.265 语法值 93 |
| 1920×1080、30 帧/秒 | H.264 40、H.265 120 |
| 3840×2160、30 帧/秒 | H.264 51、H.265 150 |

### 第 3 节：能力掩码

| 项 | 值 |
|---|---|
| H.264 `stdSyntaxFlags` | `0x3fa38` |
| H.265 `stdSyntaxFlags` | `0x1802` |
| H.264 与 H.265 的 `flags` | `0x40` |
| 编码能力 `flags` | `0x3` |
| `supportedEncodeFeedbackFlags` | `0x7` |
| `rateControlModes` | `0x7` |
| `ctbSizes` | `0x4` |
| `transformBlockSizes` | `0xf` |

### 第 4 节：POC 类型 1 覆盖为 0 的解法（类型 2 不覆盖，改写片头）

| 序列 | 位宽 | `MaxPicOrderCntLsb` | 帧数 | 结论 |
|---|---|---|---|---|
| 全参考的 IPPP，GOP 30 | `log2_max_pic_order_cnt_lsb_minus4` 0 → 1 | 32 | 70 | 逐帧相同 |
| 隔帧非参考 | 0 → 1 | 32 | 70 | 逐帧相同 |
| 长 GOP 300、`log2_max_frame_num_minus4` 4 | 0 → 5 | 512 | 400 | 逐帧相同 |

推导见 [platform.md](platform.md) 的"H.264 的 POC 类型"。这三组序列当初按类型 2 的输入算；类型 2 现在不覆盖，同一解法只用于类型 1。

### 第 5 节：H.265 的尺寸覆盖

| 应用 SPS | 覆盖后 | 裁剪窗 |
|---|---|---|
| 1920×1080，窗口 0/0 | 1920×1080 | 0/0 |
| 1366×768，窗口 0/0 | 1368×768 | 右 1、下 0 |
| 1918×1078，窗口 0/0 | 1920×1080 | 右 1、下 1 |
| 1364×766，窗口 0/0 | 1368×768 | 右 2、下 1 |
| 1920×1080，窗口 0/4 | 1920×1080 | 右 0、下 4（补的部分为 0，窗口不动） |

### 第 6 节：参考核对

`ok` 表示这一帧通过，`reject` 表示不通过：

| 组 | 情形 | H.264 | H.265 |
|---|---|---|---|
| A | 参考槽交替 | ok ok ok ok | ok ok ok ok |
| B | 不作参考、给 setup 槽（不激活） | ok ok ok ok | ok ok ok ok |
| C | 陈旧参考 | ok ok reject | ok ok ok |
| D | IDR 之前有 P | reject | reject |
| E | 参考 POC 不同 | ok reject | ok reject |
| F | 往回跳一个参考 | ok ok reject ok | ok ok ok reject |

### 第 7 节：编码反馈的读取

| 池的 `encodeFeedbackFlags` | `WITH_STATUS` | 64 位 | 取值个数 | 每条查询的字节数 |
|---|---|---|---|---|
| `0x3` | 0 | 0 | 2 | 8 |
| `0x3` | 0 | 1 | 2 | 16 |
| `0x3` | 1 | 0 | 3 | 12 |
| `0x3` | 1 | 1 | 3 | 24 |
| `0x7` | 0 | 0 | 3 | 12 |
| `0x7` | 0 | 1 | 3 | 24 |
| `0x7` | 1 | 0 | 4 | 16 |
| `0x7` | 1 | 1 | 4 | 32 |
| `0x2` | 0 | 0 | 1 | 4 |
| `0x2` | 0 | 1 | 1 | 8 |
| `0x2` | 1 | 0 | 2 | 8 |
| `0x2` | 1 | 1 | 2 | 16 |

状态值：`VK_QUERY_RESULT_STATUS_INSUFFICIENT_BITSTREAM_BUFFER_RANGE_KHR` 是 -1000299000，32 位为 `0xc460a608`，64 位为 `0xffffffffc460a608`；`ERROR` 是 -1，32 位为 `0xffffffff`，64 位全 1。

### 第 8 节：码率参数到 `VENC_RC_CFG`

| 输入 | 结论 |
|---|---|
| `DEFAULT` | 固定 QP 26（`VENC_RC_CQP_DEFAULT_QP`），不进模型 |
| `DISABLED` | 取应用的 `constantQp`，不进模型 |
| `CBR` 4,000,000、30/1、GOP 60 | `Mode=CBR`、`TargetBps=4000000`、`FpsNum=30`、`FpsDen=1`、`GopLen=60`、`QpInit=AUTO`、`QpMin=10`、`QpMax=51`、`QpDeltaIp=2` |
| `VBR` 4,000,000/6,000,000、30000/1001、GOP 60 | `Mode=PEAK_VBR`、`TargetBps=4000000`、`PeakBps=6000000`、`FpsNum=30000`、`FpsDen=1001`、`GopLen=60`、其余同上 |
| `CBR` 2,000,000、30/1、GOP 0 | `Mode=CBR`、`TargetBps=2000000`、`GopLen=0`、其余同上 |
| `CBR` 999 | 拒绝，`BITRATE` |
| `VBR` 平均 4,000,000、峰值 3,000,000 | 拒绝，`PEAK` |
| `CBR` 30/70000 | 拒绝，`FPS` |
| `CBR` 800,000,001 | 拒绝，`BITRATE` |
