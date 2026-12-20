# H.264 的参数集格、缩放表与参考表

本文件写 SPS/PPS 格的位布局、缩放表的布局、初始参考表（RPS）的打包与图像级寄存器写表：每格 48 字节，256 格内容相同，硬件按片头里的 `pps_id` 取一格；缩放表按光栅次序排八张表；RPS 段先打包 16 个 frame_num 折算值，再打包 P、B0、B1 三张初始参考表；写表按五段填满可写偏移，共 164 条。位表里的"位"从格或段的首字节低位起数，第 0 位是第 0 字节的 bit0。设计理由见 [design.md](design.md)。

## 1. 位置与大小

- 参数集段是私有表的第二段，段偏移 4096 字节，大小 12416 字节：256 格、每格 48 字节，段尾另有 128 字节保留 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:43][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:73-78]。
- 格的基址写 reg161（偏移 `0x284`），段偏移由布局模块给出，见 [common/reference.md](../common/reference.md) 第 3.4 节。
- 一格里 SPS 占前 32 字节（位 0～255），PPS 占后 16 字节（位 256～383）[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:18-70]。
- 位序与 MPP 的位写入器一致：字段的取值从低位先写，同一字节内从 bit0 数起 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:145-220]。
- 256 格写同一份内容，片头取哪一格都一样。段尾 128 字节清 0。

## 2. SPS 的位表

| 位 | 宽度 | 内容 | DXVA 字段 | 依据 |
|---|---|---|---|---|
| 0～3 | 4 | `seq_parameter_set_id`，固定全 1 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:145] |
| 4～11 | 8 | `profile_idc`，固定全 1 | — | 同上 |
| 12 | 1 | `constraint_set3_flag`，固定写 1 | — | 同上 |
| 13～14 | 2 | `chroma_format_idc`，收 0（4:0:0）与 1（4:2:0），原样写入 | `chroma_format_idc` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:146][SDK: um\dxva.h:739] |
| 15～17 | 3 | `bit_depth_luma_minus8`，收 0（8 位）与 2（10 位），原样写入 | `bit_depth_luma_minus8` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:147][SDK: um\dxva.h:753] |
| 18～20 | 3 | `bit_depth_chroma_minus8`，收 0 与 2，须与亮度位深相同，原样写入 | `bit_depth_chroma_minus8` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:148][SDK: um\dxva.h:754] |
| 21 | 1 | `qpprime_y_zero_transform_bypass_flag`，固定写 0 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:149] |
| 22～25 | 4 | `log2_max_frame_num_minus4` | `log2_max_frame_num_minus4` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:150][SDK: um\dxva.h:779] |
| 26～30 | 5 | `max_num_ref_frames` | `num_ref_frames` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:151][SDK: um\dxva.h:731] |
| 31～32 | 2 | `pic_order_cnt_type` | `pic_order_cnt_type` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:152][SDK: um\dxva.h:780] |
| 33～36 | 4 | `log2_max_pic_order_cnt_lsb_minus4` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:153][SDK: um\dxva.h:781] |
| 37 | 1 | `delta_pic_order_always_zero_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:154][SDK: um\dxva.h:782] |
| 38～49 | 12 | `pic_width_in_mbs`，取 `wFrameWidthInMbsMinus1 + 1` | `wFrameWidthInMbsMinus1` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:155][SDK: um\dxva.h:728] |
| 50～61 | 12 | `pic_height_in_mbs`，写 PicHeightInMapUnits：`frame_mbs_only_flag` 为 1 时取 `wFrameHeightInMbsMinus1 + 1`，为 0 时取它的一半 | `wFrameHeightInMbsMinus1`、`frame_mbs_only_flag` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:156][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:135][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:128-136][SDK: um\dxva.h:729] |
| 62 | 1 | `frame_mbs_only_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:157][SDK: um\dxva.h:746] |
| 63 | 1 | `mb_adaptive_frame_field_flag`，取 `MbaffFrameFlag` | `MbaffFrameFlag` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:158][SDK: um\dxva.h:736] |
| 64 | 1 | `direct_8x8_inference_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:159][SDK: um\dxva.h:784] |
| 65 | 1 | `mvc_extension_enable`，固定写 1 | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:125] |
| 66～67 | 2 | `num_views`，MVC 关时写 1 | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:126] |
| 68～255 | 188 | 保留，全 0。MVC 关时 MPP 在这里写的 `view_id` 与四个参考列表也为 0 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:161-189][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:39-40] |

## 3. PPS 的位表

位从 PPS 的首字节（整格的第 32 字节）算起。

| 位 | 宽度 | 内容 | DXVA 字段 | 依据 |
|---|---|---|---|---|
| 0～7 | 8 | `pic_parameter_set_id`，固定全 1 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:191] |
| 8～12 | 5 | `seq_parameter_set_id`，固定全 1 | — | 同上 |
| 13 | 1 | `entropy_coding_mode_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:192][SDK: um\dxva.h:785] |
| 14 | 1 | `pic_order_present_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:193][SDK: um\dxva.h:786] |
| 15～19 | 5 | `num_ref_idx_l0_default_active_minus1` | `num_ref_idx_l0_active_minus1` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:194][SDK: um\dxva.h:770] |
| 20～24 | 5 | `num_ref_idx_l1_default_active_minus1` | `num_ref_idx_l1_active_minus1` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:195][SDK: um\dxva.h:771] |
| 25 | 1 | `weighted_pred_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:196][SDK: um\dxva.h:743] |
| 26～27 | 2 | `weighted_bipred_idc` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:197][SDK: um\dxva.h:744] |
| 28～34 | 7 | `pic_init_qp_minus26` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:198][SDK: um\dxva.h:769] |
| 35～40 | 6 | `pic_init_qs_minus26` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:199][SDK: um\dxva.h:763] |
| 41～45 | 5 | `chroma_qp_index_offset` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:200][SDK: um\dxva.h:764] |
| 46 | 1 | `deblocking_filter_control_present_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:201][SDK: um\dxva.h:790] |
| 47 | 1 | `constrained_intra_pred_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:202][SDK: um\dxva.h:741] |
| 48 | 1 | `redundant_pic_cnt_present_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:203][SDK: um\dxva.h:791] |
| 49 | 1 | `transform_8x8_mode_flag` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:204][SDK: um\dxva.h:747] |
| 50～54 | 5 | `second_chroma_qp_index_offset` | 同名 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:205][SDK: um\dxva.h:765] |
| 55 | 1 | `scaling_list_enable_flag`，由调用方给出 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:206] |
| 56～87 | 32 | `scaling_list_address`，写缩放表的 GPU 地址 | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:61][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:171-178] |
| 88～103 | 16 | 长期参考位图，见第 4 节 | `RefFrameList` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:210-213][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:62] |
| 104～119 | 16 | 层号位图，DXVA 没有 MVC 层号，写 0 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:214-217] |
| 120～127 | 8 | 补齐到 16 字节，写 0 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:219-220] |

- SPS 的高度：硬件要 PicHeightInMapUnits（`pic_height_in_map_units_minus1 + 1`）。MPP 的私有填法把这个值放进 `wFrameHeightInMbsMinus1`，HAL 原样写入；主线写 `pic_height_in_map_units_minus1 + 1`，注释写明场编码时是场高。标准 DXVA 的 `wFrameHeightInMbsMinus1` 是"包含这一图像的帧"的宏块行数减 1，即 `(2 − frame_mbs_only_flag) × PicHeightInMapUnits − 1`（H.264 第 7.4.2.1.1 节 FrameHeightInMbs 的定义），本库按 `frame_mbs_only_flag` 折半。`frame_mbs_only_flag` 为 0 而帧的宏块行数为奇数时不成立，返回 `FIELD_HEIGHT`（第 6 节）。
- 缺省参考数：DXVA 的 `num_ref_idx_l0_active_minus1`、`num_ref_idx_l1_active_minus1` 是 PPS 的 `num_ref_idx_l0/l1_default_active_minus1`，不是片头覆盖后的值，本库原样写进位 15～24；片头的覆盖与场图的有效个数由硬件解片头时自己推 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:151-152][参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:146-147][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:176-177]。

## 4. 固定值与位图

- SPS 与 PPS 的起头 13 位写全 1。硬件不检查 `sps_id`、`profile_idc`、`constraint_set3_flag` 与 `pps_id`、`sps_id`，写全 1 是 MPP 的做法 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:145][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:191]。
- `qpprime_y_zero_transform_bypass_flag` 固定写 0：DXVA 结构没有这个字段 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:149]。
- MVC 关闭：`mvc_extension_enable` 写 1，`num_views` 写 1，扩展区全 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:125-126]。
- 长期参考位图：第 i 位对应 `RefFrameList[i]`。`bPicEntry` 不是 `0xFF`（非空项）且 `AssociatedFlag` 为 1 时置位，否则为 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:210-213]。
- 层号位图：MPP 从 `RefPicLayerIdList` 取，标准的 DXVA 结构没有这个字段，写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:214-217]。
- 缩放表地址：MPP 在这一格写 0，缩放表地址另由 reg180 给出；主线写缩放表地址，理由是有时硬件会用格里的地址。本库写地址，与 reg180 恒写地址的做法一致 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:207][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:171-178]。
- 缩放表使能位由调用方给出：缩放表全为 16 时写 0，否则写 1，见 `vcodec_h264_spspps_write` 的 `ScalingEnable`。

## 5. 缩放表

硬件按光栅次序读八张缩放表：4×4 的六张在前，每张 16 个字节；8×8 的两张在后，每张 64 个字节；段尾 128 字节保留。标准 DXVA 的 `DXVA_Qmatrix_H264` 按之字形次序给出，本库逐元素换回光栅次序 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:291-310][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.c:103-124][SDK: um\dxva.h:801-805]。

| 内容 | 段内偏移 | 大小（字节） | DXVA 字段 | 依据 |
|---|---|---|---|---|
| 4×4 第 0～5 张 | 0～95 | 6×16 | `bScalingLists4x4[6][16]` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:291-300][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.c:103-113][SDK: um\dxva.h:802] |
| 8×8 第 0～1 张 | 96～223 | 2×64 | `bScalingLists8x8[2][64]` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:301-305][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.c:114-124][SDK: um\dxva.h:803] |
| 保留，全 0 | 224～351 | 128 | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:42-64][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:307] |

- 段是私有表的第四段，偏移 24576 字节，大小 352 字节。基址写 reg180（`0x2D0`），PPS 格的位 56～87 另写同一个地址，见第 3 节 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:171-178][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:351-364]。
- 之字形到光栅的换算：源表的第 j 个元素写到光栅位置 `zigzag[j]`。`zigzag` 是 H.264 规范的扫描次序，4×4 为 `0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15`，8×8 为 `0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63` [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_scalist.c:25-31][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_scalist.c:182-193]。
- DXVA 结构为空时按平坦 16：八张表全写 16，使能位写 0。八张表全为 16 时也使能位写 0，否则写 1；使能位是 PPS 格的位 55，见第 3 节。
- 表的取值 1～255 原样写入。本库不检查取值是否合乎 H.264 的缩放表语法，解析器给出的是按该语法解出的合法表 [推断]。

## 6. 不支持的取值

各段写之前按下面的次序检查，遇到第一个不支持的取值就返回原因码，出参给出字段名与取值。

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 0 | `OK` | 通过 | — | 0 |
| 1 | `PRIV_SIZE` | 某一段缓冲小于该段的大小，按段与函数见下 | 段名加 `.size` | 传入的大小 |
| 2 | `PRIV_NULL` | 某个指针为空，按段与函数见下 | 段名加 `.cpu` 或出参名 | 0 |
| 3 | `PIC_NULL` | 图像参数结构为空 | `pic` | 0 |
| 4 | `CHROMA` | `chroma_format_idc` 大于 1（4:2:2、4:4:4） | `chroma_format_idc` | 该取值 |
| 5 | `LUMA_DEPTH` | `bit_depth_luma_minus8` 不是 0 或 2，或 4:0:0 而位深不是 8 | `bit_depth_luma_minus8` | 该取值 |
| 6 | `CHROMA_DEPTH` | `bit_depth_chroma_minus8` 与亮度位深不同 | `bit_depth_chroma_minus8` | 该取值 |
| 7 | `SLICE_GROUPS` | `num_slice_groups_minus1` 不是 0（FMO） | `num_slice_groups_minus1` | 该取值 |
| 8 | `CONTINUATION` | `ContinuationFlag` 是 0 | `ContinuationFlag` | 0 |
| 20 | `FIELD_HEIGHT` | `frame_mbs_only_flag` 为 0 而 `wFrameHeightInMbsMinus1 + 1` 是奇数 | `wFrameHeightInMbsMinus1` | 该取值 |

`PRIV_SIZE` 与 `PRIV_NULL` 按段与函数分开写。入口 `vcodec_h264_build` 调这些函数时原样返回它们的字段名与取值，因此在入口看到的是同一组名字与对应段的界：

| 函数 | 段或对象 | 码 | 条件 | `Err.Field` | 段的大小（字节） |
|---|---|---|---|---|---|
| `vcodec_h264_priv_init` | 整份私有表 | `PRIV_NULL` | `Cpu` 为空 | `priv.cpu` | — |
| `vcodec_h264_priv_init` | 整份私有表 | `PRIV_SIZE` | `Size` 小于 28672 | `priv.size` | 28672 |
| `vcodec_h264_scaling_write` | 缩放表段 | `PRIV_NULL` | `Cpu` 为空 | `scaling.cpu` | — |
| `vcodec_h264_scaling_write` | 缩放表段 | `PRIV_SIZE` | `Size` 小于 352 | `scaling.size` | 352 |
| `vcodec_h264_spspps_write` | SPS/PPS 格段 | `PRIV_NULL` | `Cpu` 为空 | `spspps.cpu` | — |
| `vcodec_h264_spspps_write` | SPS/PPS 格段 | `PRIV_SIZE` | `Size` 小于 12416 | `spspps.size` | 12416 |
| `vcodec_h264_rps_lists` | 参考表出参 | `PRIV_NULL` | `Out` 为空 | `rps.lists` | — |
| `vcodec_h264_rps_write` | RPS 段 | `PRIV_NULL` | `Cpu` 为空 | `rps.cpu` | — |
| `vcodec_h264_rps_write` | RPS 段 | `PRIV_SIZE` | `Size` 小于 384 | `rps.size` | 384 |
| `vcodec_h264_build` | 写表出参 | `PRIV_NULL` | `Priv` 为空 | `priv` | — |
| `vcodec_h264_build` | 整份私有表 | `PRIV_NULL` | `In->PrivCpu` 为空 | `priv.cpu` | — |

`vcodec_h264_build` 只在 `Priv` 与 `In->PrivCpu` 两处自己判空；各段的指针与大小仍由被调函数返回上面的字段名。段的大小取自布局层给出的 `VCODEC_LAYOUT_*_SIZE`，见 [common/reference.md](../common/reference.md) 第 3.4 节。

判定的先后：空指针、段大小，然后是色度、两个位深、FMO、继续标志、场编码的帧高。4:2:2、4:4:4 与 FMO 不在本模块的能力之内，返回原因码后由调用方拒绝这一帧；4:0:0（单色）与 10 位收，单色只在 8 位（H.264 7.3.2.1.1 的 `chroma_format_idc` 为 0 只出现在 profile_idc 66、77、88、100，Main10 是 110、4:2:2 是 122）。

10 位码流的输出表面按紧凑 10 位核：亮度一行的字节数是 `ceil(编码宽 × 10 / 8)`（4 个样本占 5 字节，与 MPP 的 `MPP_FMT_YUV420SP_10BIT` 同一排法，`mpp_buf_slot.c` 用 `hor_stride × 8 / 10` 反算像素数），行距小于 `align(该值, 64)` 时按 `STRIDE` 拒绝；这一条同时拦住 10 位码流配 8 位表面。

## 7. 初始参考表与 RPS

RPS 是私有表的第三段，偏移 20480 字节，大小 384 字节；打包只用前 128 字节，其余清 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:45][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:782]。硬件读三张初始参考表：P 给 P 与 SP 片，B0、B1 给 B 片。表是参考表修改之前的结果：修改命令与有效个数由硬件从片头读，三张表都写满 32 项，不按 `num_ref_idx_active_minus1` 截断 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:225-289][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.c:72-100]。

### 7.1 打包

位从段的首字节低位起数。

| 位 | 宽度 | 内容 | 依据 |
|---|---|---|---|
| 0～255 | 16×16 | 16 个 DPB 下标（0～15）的 frame_num 折算值，见 7.2 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.h:42][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:241-255] |
| 256～271 | 16 | 固定 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:257] |
| 272～287 | 16 | 层号位图；DXVA 没有 MVC 层号，写 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:258-263] |
| 288～959 | 3×32×7 | P、B0、B1 三张表；每项 7 位：bit0～3 是 DPB 下标，bit4 有效，bit5 底场，bit6 层号 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.h:43-45][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:265-287] |
| 960～1023 | 64 | 补齐到 128 位（16 字节），写 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-h264-common.h:47] |

- 有效位为 0 的项，下标、底场与层号都写 0。
- 三张表的打包次序是 P、B0、B1，与主线的 `reflists.p`、`b0`、`b1` 相同。
- 整份打包 120 字节，补齐到 128 字节；段里其后的 256 字节不写。

### 7.2 frame_num 折算值

- 长期参考：写 `FrameNumList` 原值。标准 DXVA 把长期参考的 `FrameNumList` 填成 `LongTermFrameIdx` [SDK: um\dxva.h:768-769]。
- 短期参考（含 `NonExistingFrameFlags` 置位的帧）：`FrameNum` 大于当前 `frame_num` 时减 `MaxFrameNum`（`2^(log2_max_frame_num_minus4 + 4)`），否则写原值，即 FrameNumWrap [参考: H.264 8.2.4.1 式 8-27；ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:245-254]。
- 参考项为空（`bPicEntry` 为 `0xFF`）时写 0。
- non-existing 帧写真实的 FrameNumWrap，不写 0：写 0 会与 frame_num 为 0 的参考同号，硬件按 picNum 执行片头的修改命令时会选错。MPP 的 HAL 对 non-existing 帧写 0，但 MPP 的解析层把 `NonExistingFrameFlags` 恒填 0，实际运行时这些帧走普通短期参考的算式，写的也是真实值 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:241-242][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:110]。

### 7.3 帧的 P

短期参考（`RefFrameList` 存在、`AssociatedFlag` 为 0、该帧的两个场都参与参考，含 non-existing 帧）按 PicNum 降序，长期参考（`AssociatedFlag` 为 1）按 LongTermPicNum 升序，长期参考接在短期参考之后。依据 H.264 8.2.4.2.1 与 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:1103-1124]。

### 7.4 帧的 B

- L0：POC 不大于当前 POC 的短期参考按 POC 降序，接大于当前的按 POC 升序，再接长期参考（LongTermPicNum 升序）。
- L1：POC 大于当前的短期参考按 POC 升序，接不大于当前的按 POC 降序，再接长期参考。
- L1 与 L0 逐项相同且项数大于 1 时，交换 L1 的前两项。
- POC 等于当前 POC 的短期参考归入前一组，与 MPP 的填法相同 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:1208-1250]。
- 帧的 POC：两个场都参与参考时取两场 POC 的较小值；只有一场参与参考时取那一场。依据 H.264 8.2.4.2.3 与 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:320-331]。

### 7.5 场图

先把参考帧排成有序帧表，再按 H.264 8.2.4.2.5 交替取场 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:879-935][SDK: um\dxva.h:749（FieldOrderCntList）]:

- 短期帧表：P 按 FrameNumWrap 降序（含 non-existing 帧，8.2.4.2.2）；B 的 L0 按 7.4 的 POC 规则，L1 按 7.4 的规则。只有一场参与参考的帧也进帧表。
- 场对参考：一个参考帧的顶场与底场都参与参考时，取场后是三张表里同一个 DPB 下标的两项，底场位（打包的 bit5）不同；只有一场参与参考时只取那一项。
- 长期帧表：按 LongTermFrameIdx 升序。短期场排在长期场之前。
- 取场：从与当前场同奇偶的场开始，同奇偶与异奇偶交替。某一帧缺这个奇偶的场时跳过，取帧表里下一个有这个奇偶的场的帧；一侧取完后，另一侧剩下的场按帧表次序接上。
- 当前场的奇偶取 `CurrPic.AssociatedFlag`：0 是顶场，1 是底场。当前场的 POC 取 `CurrFieldOrderCnt` 对应的那一项。
- B 的 L1 与 L0 相同且项数大于 1 时，交换 L1 的前两项。交换在取场之后进行，与 MPP 相同 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:1300-1313]。

### 7.6 结构限制

- `NonExistingFrameFlags` 置位的参考项是 frame_num 跳号时按 H.264 8.2.5.2 生成的帧，标为短期参考。P 的帧表与场表仍然收入（8.2.4.2.1、8.2.4.2.2）；B 的 L0、L1 只在 `pic_order_cnt_type` 为 0 时不收（8.2.4.2.3、8.2.4.2.4：这时它们没有推出的 POC），其余 POC 类型按 `FieldOrderCntList` 给的 POC 正常排序。
- DXVA 的 `RefFrameList` 每项只有一个 `AssociatedFlag`，它标记整个参考帧是长期还是短期。一场长期、一场短期的参考帧表达不出来，本模块把该帧的两个场按同一个标记处理。
- `UsedForReferenceFlags` 每帧两位，标记顶场与底场是否参与参考；两位都为 0 的项不参考，不进任何一张表，与参数段的参考信息位（第 8.3 节）按同一组原始位理解。MPP 也只按 `is_used` 逐位置位 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:118-123]。

## 8. 图像级寄存器与写表

`vcodec_h264_build` 是这一层的入口，每帧调用一次：先把 SPS/PPS 格、RPS 与缩放表写进这一帧的私有表，再把五段的每个可写偏移写进 `RKG_VID_SUB_PRIV`，按偏移升序排好，最后按内核的规则核对一遍。输入、出参与拒绝见 [README.md](README.md) 的代码位置表与头文件 `vcodec_h264.h`。

### 8.1 条数

写表共 164 条，其中地址条目 51 条。按段分：公共 23、参数 49、地址 70、POC 高位 5、统计 17。计划按约 165 条估计，实际少的一条来自统计段：寄存器 256～277 共 22 个，内核自管 `0x41C` 与 `0x424`～`0x430` 五个偏移，剩下 17 个；加上公共 23、参数 49、地址 70 与 POC 高位 5，合计 164。

- 内核自管的 `0x028`、`0x02C`、`0x380`、`0x41C` 与 `0x424`～`0x430` 不出现在写表里 [参考: driver/video_calc.h:2569-2602]。
- 地址条目（`Flags` 的 bit0 为 1）一律带 bit0；用不到的地址寄存器写值为 0 的地址条目，内核放行 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:296-364]。
- 每个可写偏移都写一遍，值可以为 0；内核只写条目里的偏移，不靠寄存器的缺省值。

### 8.2 公共段（寄存器 8～32）

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x020` | reg008 | 0（字节序与交换都关） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:48-60] |
| `0x024` | reg009 | 1（H.264） | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:232] |
| `0x030` | reg012 | bit1 `colmv_compress_en` = `frame_mbs_only_flag`（帧编码为 1，场与 MBAFF 为 0），bit7 `wait_reset_en` = 1，bit8 `scanlist_addr_valid_en` = 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:323][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:460][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:786] |
| `0x034` | reg013 | bit0 `timeout_mode`、bit9 `h26x_streamd_error_mode`、bit15 `colmv_error_mode`、bit18 `h26x_error_mode` 各 1；bit24 `cur_pic_is_idr` 取第一个片的 NAL 头 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:322][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:461-463][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:109-137][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:246-248] |
| `0x038` | reg014 | 0（不做 FBC） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:139-148] |
| `0x03C` | reg015 | 0（`rlc_mode` 为 0，起始位为 0） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:452] |
| `0x040` | reg016 | 码流长度按 16 字节向上对齐 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:251] |
| `0x044` | reg017 | `0x3fff` | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:254] |
| `0x048` | reg018 | 行距 / 16 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:348] |
| `0x04C` | reg019 | 行距 / 16（色度与亮度同一行距） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:171-174] |
| `0x050` | reg020 | 行距 × 对齐高度 / 16；reg018～020 取公共表面核对 `vcodec_layout_surface`（输入 `OutputStride`、`OutputHeight`）的结果，经字段宽度截取 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:350] |
| `0x054` | reg021 | bit0 `inter_error_prc_mode` 0，bit2 `error_deb_en` 1，bit1 `error_intra_mode` 每帧判定，见 reg132 一条的错误参考：选中错误参考且 `weighted_pred_flag` 为 0 时为 0（值 `0x4`），没有选中而给了灰色表面时同为 0，否则为 1（值 `0x6`） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:417-424][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:464-466] |
| `0x058` | reg022 | 0（不用错误 ROI） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:203-215] |
| `0x05C` | reg023 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:210-215] |
| `0x060` | reg024 | 0（RK3588 的 CABAC 错误使能） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:468-470] |
| `0x064` | reg025 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:221-224] |
| `0x068` | reg026 | `0x800FFFEF`：低 20 位块门控 `0xfffef`，bit31 `reg_cfg_gating_en` 为 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:471-477] |
| `0x06C` | reg027 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:233-238] |
| `0x070` | reg028 | 0（`sw_poc_arb_flag` 为 0） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:324] |
| `0x074` | reg029 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:259-264] |
| `0x078` | reg030 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:266-274] |
| `0x07C` | reg031 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:271-274] |
| `0x080` | reg032 | 超时阈值，见 8.6 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:281-290] |

### 8.3 参数段（寄存器 64～112）

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x100` | reg064 | 0（整帧、非片模式） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:280-296] |
| `0x104` | reg065 | `CurrFieldOrderCnt[0]` | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:293] |
| `0x108` | reg066 | `CurrFieldOrderCnt[1]` | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:294] |
| `0x10C`～`0x188` | reg067～098 | 十六个参考的 `FieldOrderCntList[i][0]` 与 `[1]`，每参考两个 32 位 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:328-331] |
| `0x18C`～`0x198` | reg099～102 | 每参考 8 位：bit0 该表面按场编码，bit1 顶场使用，bit2 底场使用，bit3 colmv 有效 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:394-397][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:445-628] |
| `0x19C`～`0x1C0` | reg103～112 | 0；reg112 是错误参考的场信息，本库不填 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:630-731] |

- 场图时 DXVA 只填当前场的 `CurrFieldOrderCnt`，另一项为 0（顶场图只有 `[0]`、底场图只有 `[1]`），`0x104`、`0x108` 两寄存器原样写入 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:133-140][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:160-167]。场图的初始参考表只用当前场那一项（第 7.5 节）。
- 顶场、底场使用位取 `UsedForReferenceFlags` 的两位；`FieldCoded` 与 `ColmvValid` 取表面表 [SDK: um\dxva.h:775][SDK: um\dxva.h:759]。
- 参考的 field 位与当前图是帧、顶场还是底场无关，都取表面表的 `FieldCoded`：按场编码、两场都参与参考的场对写 1。场对的两个场在初始参考表里是同一 DPB 下标的两项，底场位不同，见第 7.5 节。
- 帧编码的参考被 MMCO 撤掉一场、只剩一场参与参考时，field 位仍写 0，与 MPP、主线相同：
  - MPP 的 `field_flag` 按帧存储里已解出几场（`is_used`）分支，不按参考标记分支。`is_used` 为 3 时取该帧是否按场编码；只有 `is_used` 为 1 或 2（只解出一场：未配对的场，或正解第二场时的第一场）时写 1 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:1597-1631]。`field_flag` 经 `RefPicFiledFlags` 写进 reg099～102 的 bit0 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:208-216][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:388,394]。
  - 帧编码的图进 DPB 时 `is_used` 直接置 3 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_dpb.c:1710-1726]。场图的 MMCO 撤掉一场时清该场的 `used_for_reference`、清帧存储 `is_reference` 里该场的一位，`is_used` 为 3 时另清整帧的 `used_for_reference`，不改 `is_used` [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_dpb.c:280-300]。因此帧编码的参考只剩一场时，MPP 仍取 `iCodingType == FIELD_CODING`，即 0。
  - 主线取 DPB 项的 `V4L2_H264_DPB_ENTRY_FLAG_FIELD` [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:319-320]，本库取表面的 `FieldCoded`，帧编码的表面都是 0。
  - 只解出一场的参考是场图，表面的 `FieldCoded` 为 1，本库也写 1，与 MPP 相同。
  - 这一情形没有码流实测：本机带 MMCO 的 H.264 一致性码流（`MR2_TANDBERG_E`、`MR3_TANDBERG_B`、`MR4_TANDBERG_C`、`MR5_TANDBERG_C`、`MR2_MW_A`、`FRExt_MMCO4_Sony_B`、`FRExt2_Panasonic`，以及 `MR6_BT_B`～`MR9_BT_B`）都在探针 `-scan -h264` 的片头一步按 `parser code 5`（MMCO 与 DPB 状态不一致一类）拒绝，探针的 H.264 解析器不处理 MMCO，对照台无法获得这些码流的写表。上面三条是按源码得出的结论。
  - 不带 MMCO 的场、PAFF 与 MBAFF 码流上两边的 reg099～102 相同：`Sharp_MP_Field_2_B`、`Sharp_MP_Field_3_B`、`Sharp_MP_PAFF_1r2`、`CVMP_MOT_FLD_L30_B`、`cvmp_mot_fld0_full_B`、`CAPA1_TOSHIBA_B`、`CVFI2_Sony_H`、`CVNLFI2_Sony_H`、`CAFI1_SVA_C`、`CVSEFDFT3_Sony_E`、`CVMAPAQP3_Sony_E`、`HCAMFF1_HHI`、`FRExt4_Panasonic` 共 13 份，对照台 `-ours … -codec h264` 的末行都是 `unknown=0 mem_unknown=0 addroff_unknown=0`。
- 这 8 位只描述有效的参考：`RefFrameList[i]` 为空（`bPicEntry` 为 `0xFF`）时全写 0，不描述最近一个有效参考 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:388-398][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:316-326]。
- 参考槽填最近一个有效参考的规则（第 8.4 节）只用于地址寄存器 reg164～179 与 colmv 的 reg181～196，不适用于参考信息位。

### 8.4 地址段（寄存器 128～197）

| 偏移 | 寄存器 | 内容 | 标志 |
|---|---|---|---|
| `0x200`、`0x204` | reg128、129 | 码流起点（两处同值） | 地址 |
| `0x208` | reg130 | 当前帧输出表面 | 地址 |
| `0x20C` | reg131 | 当前帧 colmv | 地址 |
| `0x210` | reg132 | 错误参考的表面，选法见下 | 地址 |
| `0x214`～`0x238` | reg133～142 | 行缓冲十类的起点，块地址加该类的块内偏移 | 地址 |
| `0x23C`～`0x27C` | reg143～159 | 0（保留） | 普通 |
| `0x280` | reg160 | 0（仅 VP9 用） | 普通 |
| `0x284` | reg161 | SPS/PPS 格段 | 地址 |
| `0x288` | reg162 | 0（仅 VP9 用） | 普通 |
| `0x28C` | reg163 | RPS 段 | 地址 |
| `0x290`～`0x2CC` | reg164～179 | 十六个参考帧的表面 | 地址 |
| `0x2D0` | reg180 | 缩放表段，恒写地址 | 地址 |
| `0x2D4`～`0x310` | reg181～196 | 十六个参考的 colmv | 地址 |
| `0x314` | reg197 | CABAC 表段 | 地址 |

- 地址段的参考槽填法：`RefFrameList[i]` 非空时用 `Index7Bits`；为空时用已扫描过的最近一个有效参考；前面没有有效参考时用 `CurrPic.Index7Bits`，不填 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:399-404][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:301-308]。这条规则只用于 reg164～179 与 reg181～196，参考信息位 reg099～102 的空槽写 0（第 8.3 节）。
- 错误参考：出错的宏块由硬件从 reg132 的表面隐藏。选法照 MPP 的参考循环：十六个参考槽里取 `FrameNumList` 小于当前 `frame_num`、且大于已选值的一项，已选值从 0 起；`FrameNumList` 为 0 的参考与空槽因此都不会被选中；长期参考同样按 `FrameNumList`（即 LongTermFrameIdx）比较。MPP 另要求该帧本身没有解码错误（`errinfo`）；本库没有逐帧的错误信息，以"有效参考且不是 non-existing 帧"代替，non-existing 帧没有解码内容，不能用来隐藏 [推断]。没有选中时，错误参考取调用方在输入的 `GrayErrorSurface` 里给的灰色表面（解码器自有的一块灰色表面，可为 NULL，见 [D3D11 视频解码器的设计](../../d3d11-video/decoder/design.md)），没有给时是当前帧。reg021 的 `error_intra_mode` 随之判定（第 8.2 节）。出参 `VCODEC_H264_BUILD_OUT` 的 `ErrorGray` 与 `ErrorIsCurrent` 区分错误参考是灰色表面、当前帧还是选中的参考。每帧重新判定：MPP 只在初始化时把 `error_intra_mode` 置 1、清 0 后不再恢复，是跨帧残留，本库不照搬 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:367][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:414-424][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:466]。
- 地址不能为 0：当前帧的亮度与 colmv、每个有效参考的亮度、`ColmvValid` 为 1 的参考的 colmv 为 0 时返回 `ADDR`（第 8.8 节）。内核与写表核对层都放行地址 0，地址为 0 时硬件会读写 IOVA 0；MPP 在参考缺失时不提交这一帧 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:728-731]。
- 行缓冲的十类偏移与大小由 `vcodec_layout` 给出，见 [common/reference.md](../common/reference.md) 第 3.3 节 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:57-111]。
- 缩放表地址恒写，与 PPS 格里的缩放表地址一致；MPP 只在缩放表打开时写 reg180，本库取主线的写法 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:363-364][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:787-793]。

### 8.5 POC 高位段与统计段

POC 高位段是寄存器 200～204，每参考的顶场与底场各 4 位：

- 帧图：参考槽被替换成当前帧（`RefFrameList[i]` 为空且没有更早的有效参考）时，该槽的两位都写 3；其余写 0。当前图写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:406-412]。
- 场图：三十二个参考位按场排，2i 是第 i 个参考的顶场、2i+1 是底场；顶场位写 0，底场位写 1，与 MPP 的填法相同。当前图写 `CurrPic.AssociatedFlag`（0 顶场、1 底场）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:369-376][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:406-408]。
- MBAFF 是帧图（`field_pic_flag` 为 0）：三十二个参考位按帧的两场排，槽位按帧图的规则写 3 或 0，当前图写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:369-376][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:406-412]。
- IDR 的参考表全空：帧图（`field_pic_flag` 为 0）的十六个槽都用当前帧，四个寄存器都是 `0x33333333`，当前图写 0；场图（`field_pic_flag` 为 1）的四个寄存器按场排都是 `0x10101010`，当前图写 `CurrPic.AssociatedFlag` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:369-376][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:406-412]。
- IDR 与 MPP 的不同：DXVA 前端在 IDR 片到达时先清参考再填 DXVA（FFmpeg 的 `idr()` 调 `ff_h264_remove_all_refs`）[参考: ext-src/ffmpeg-libavcodec/libavcodec/h264dec.c:436-445][参考: ext-src/ffmpeg-libavcodec/libavcodec/h264dec.c:690-699]，IDR 的 `RefFrameList` 全空，本库因此把参考 POC（reg067～098）、参考信息位（reg099～102）与 RPS 段的 frame_num 折算值写 0，帧图的 POC 高位十六槽写 3。MPP 的解析器对基础层的 IDR 在解码之后才清 DPB（`store_picture_in_dpb` 里调 `idr_memory_management`，填 DXVA 之前只对 MVC 第二层调用）[参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_dpb.c:1447-1448][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:2076-2111]，这一帧仍列着上一段的参考：参考 POC、参考信息位与 frame_num 折算值是那些参考的值，POC 高位写 0。IDR 图像只有 I 片，不引用参考（H.264 8.2.5.1），两种写法对解码没有影响 [推断]。

统计段写 17 个可写偏移，与 H.264、HEVC、VP9 共用同一份（`vcodec_regs.c` 的 `vdpu381_write_stat`，取值与依据见 [common/reference.md](../common/reference.md) 第 1.1 节）：

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x400` | reg256 | `0xB`：`axi_perf_work_e`、`axi_perf_clr_e`、`axi_cnt_type` 各 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:183-185] |
| `0x404` | reg257 | 1：`addr_align_type` 为 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:187] |
| `0x408`、`0x40C`、`0x410`、`0x414`、`0x418` | reg258～262 | 0 | — |
| `0x420` | reg264 | 0 | — |
| `0x434` | reg269 | 0 | — |
| `0x438` | reg270 | `0x311300FF`：`bus2mc_buffer_qos_level` 255、`axi_rd_hurry_level` 3、`axi_wr_qos` 1、`axi_wr_hurry_level` 1、`axi_rd_qos` 3，按字段拼出 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:189-194][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:972-983] |
| `0x43C` | reg271 | 0（`wr_wait_cycle_qos`） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:195] |
| `0x440`～`0x454` | reg272～277 | 0 | — |

### 8.6 超时阈值与 IDR

- 超时阈值取主线的四档（公共的 `vdpu381_timeout_threshold`），像素数是 `align(编码宽, 64) × align(编码高, 16)`，编码宽高为 `(wFrameWidthInMbsMinus1 + 1) × 16` 与 `(wFrameHeightInMbsMinus1 + 1) × 16`：小于 1920×1088 写 `0xefffff`，小于 4096×2304 写 `0x2cfffff`，小于 7680×4320 写 `0x4ffffff`，其余写 `0xffffffff` [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:281-290][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.h:28-30]。
- 对齐口径与主线相同：主线的像素数取解码格式的宽高，解码格式按编码格式的步长（宽 64、高 16）向上取整 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:513-546]。显示高 1080 的帧 SPS 高是 1088，1920×1088 恰等于第一档的上界，按"小于"落在 4K 档，写 `0x2cfffff`。宏块宽不是 64 的倍数时宽向上取整：1904×1088 按 1920×1088 判，同样写 `0x2cfffff`。
- 调用方给出非 0 的 `TimeoutThreshold` 时原样写入，故障用例写 1。
- DXVA 结构没有 IDR 位。本库从第一个片的 NAL 头取：`Slices[0].BSNALunitDataLocation` 指向片，跳过三字节或四字节起始码后取一字节，低 5 位为 5 即 IDR [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:322]。
- 每个片的 `wBadSliceChopping` 必须是 0；1～3 表示片被切开，本库返回原因码 `SLICE_CHOP`，字段名 `wBadSliceChopping`。

### 8.7 码流缓冲

- 一帧的码流缓冲只放当前图像的片。每片以三字节起始码 `00 00 01` 开头，各片按片表次序首尾相接，`BSNALunitDataLocation` 是片在缓冲里的位置；最后一片之后补零到 16 字节的倍数 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_parse.c:494-507][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:53][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:386-387]。
- 本库不改码流：调用方交来的缓冲必须已是上一条的排法。DXVA 允许片与片之间有别的字节（Media Foundation 的系统 H.264 解码器把每片各自补零到 128 字节的倍数），D3D11 前端在调本库之前按片表改排，见 [帧提交与同步的设计](../../d3d11-video/submit/design.md) 的"片数据的改排"一节。
- reg016 是这一帧码流的长度按 16 字节向上对齐，reg128 与 reg129 是缓冲起点 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_com.c:602][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:321][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:437-438]。
- 填充段：硬件读到 `align(StreamLength, 16)`，`[StreamLength, align(StreamLength, 16))` 这至多 15 个字节必须为 0，否则残留的 `00 00 01` 与 NAL 头会被当成一个片解析。MPP 在对齐时把这一段清 0 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:386-387]。本库的 `StreamCpu` 是只读指针，改为核对：调用方给出 `StreamCapacity`（缓冲字节数）时，对齐后的长度不能超过它（`STREAM_CAP`），填充段必须全为 0（`STREAM_PAD`，取值是第一个非 0 字节的偏移）。`StreamCapacity` 为 0 时库不知道 `StreamLength` 之后有几个字节可读，不读填充段，由调用方保证它为 0。
- 解码单元从 reg128 起按起始码自己逐个解析 NAL，直到 reg016 为止，不读片表的位置。把含多帧的一段码流整段提交、只用片表指向其中一帧时，单元解出的是缓冲里的第一帧：开发板上这样提交的 P 帧与 B 帧，输出的 CRC32 都与同一段的关键帧相同。
- 库查片表覆盖范围之前与之后两段（覆盖范围从最小的片起点到最大的"片起点加 `SliceBytesInBuffer`"，至少算到起始码与 NAL 头之后），出现 `00 00 01` 且其后 NAL 类型为 1 或 5 时返回 `STREAM_EXTRA`，字段名 `stream.extra_slice`，取值是那个 `00 00 01` 的偏移。片之前的参数集、AUD 与 SEI 不是片，不拒绝；片之间的空隙不查。片的 NAL 内部不会出现 `00 00 01`（防竞争字节），`SliceBytesInBuffer` 偏小也不会误判。

### 8.8 入口的拒绝

除第 6 节的参数集检查外，入口还按下面的次序检查，遇到第一个不通过就返回，出参给出字段名与取值：

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 9 | `STREAM_NULL` | 码流的 CPU 指针为空 | `stream.cpu` |
| 10 | `STREAM_RANGE` | 第一个片的位置或 NAL 头超出码流 | `slice[0].BSNALunitDataLocation` |
| 11 | `SLICE_NULL` | 片数组为空或片数为 0 | `slices` |
| 12 | `SLICE_CHOP` | `wBadSliceChopping` 不是 0 | `wBadSliceChopping` |
| 13 | `SURFACE_NULL` | 表面表为空 | `surfaces` |
| 14 | `STRIDE` | 公共表面核对（`vcodec_layout_surface`）拒绝了行距：行距不是 16 的倍数、行距 / 16 超过 `0xFFFF`，或行距小于 `align(编码宽, 64)`（含行距为 0） | `output.stride` |
| 15 | `HEIGHT` | 公共表面核对拒绝了对齐高度：对齐高度不是 16 的倍数、小于编码高度（含为 0），或 `行距 × 对齐高度 / 16` 不小于 `2^28` | `output.height` |
| 16 | `LAYOUT` | 布局拒绝了宽或高，字段名与取值来自布局层。输出表面在布局之前只核对一次，行距与对齐高度的拒绝都是码 14、15 | 布局层的字段名 |
| 17 | `WTAB` | 写表的本地核对不通过，字段名与取值来自核对层 | 核对层的字段名 |
| 18 | `INPUT_NULL` | 输入结构为空 | `in` |
| 19 | `STREAM_EXTRA` | 片表覆盖范围之外还有片的起始码（别的图像的片），见第 8.7 节 | `stream.extra_slice` |
| 21 | `ADDR` | 当前帧的亮度或 colmv、有效参考的亮度、`ColmvValid` 为 1 的参考的 colmv 地址为 0；取值是该表面的 `Index7Bits` | `surfaces[].luma` 或 `surfaces[].colmv` |
| 22 | `STREAM_CAP` | `StreamCapacity` 非 0 且小于 `align(StreamLength, 16)`；取值是容量 | `stream.capacity` |
| 23 | `STREAM_PAD` | `StreamCapacity` 非 0 时填充段里有非 0 字节；取值是第一个非 0 字节相对码流起点的偏移 | `stream.pad` |

- 判定的先后：输入结构、图像参数、私有表与表面表、片表、码流、行距与高度、`wBadSliceChopping`、表面地址、码流容量与填充段、布局、第一个片的 NAL 头、片表之外的片、私有表三段（SPS/PPS 格的 `FIELD_HEIGHT` 在这一步）、写表五段、本地核对。
- 本地核对用调用方给的预留区 `[ResvStart, ResvStart + ResvSize)`；开发板上预留区是 `[0x200000, 0x10200000)`，落在其中的地址返回 `WTAB`，字段名 `entry.value` [参考: driver/video_calc.h:1940-1955]。

### 8.9 片头核对

`vcodec_h264_check_slices(Pic, Slices, SliceCount, Stream, StreamLength, &Out)` 逐片核对，返回错误位的组合（0 为没有错误）；`Out` 写第一条错误的片序号、字段与取值，以及已知没有片数据的宏块数。只读 `Stream` 的前 `StreamLength` 字节。

| 位 | 名字 | 条件 | 依据 |
|---|---|---|---|
| `0x001` | `RANGE` | 片的位置不在码流内 | `DXVA_Slice_H264_Short` 的 `BSNALunitDataLocation` 是片在码流缓冲里的位置 [SDK: um/dxva.h:808-812] |
| `0x002` | `START` | 片里没有起始码（至少两个 0 之后的 01），或起始码之后没有 NAL | 解码核按起始码找片（8.7） |
| `0x004` | `NAL` | `forbidden_zero_bit` 不为 0，或 `nal_unit_type` 不是 1、5。片的范围以 SEI、参数集或 AUD（类型 6～9）开头时，先跳到范围内第一个类型 1、5 的 NAL 再核对：解码核按起始码自己找片，这样的排法解得出 | H.264 7.4.1 |
| `0x008` | `HEADER` | `first_mb_in_slice`、`slice_type`、`pic_parameter_set_id` 有一个读不出，或 `pic_parameter_set_id` 大于 255 | H.264 7.3.3、7.4.3 |
| `0x010` | `FIRST_MB` | `first_mb_in_slice`（MBAFF 乘 2）不小于图像的宏块数（场图是帧的一半） | H.264 7.4.3 |
| `0x020` | `TYPE` | `slice_type` 大于 9、是 SP 或 SI（Extended 档，MPP 同样拒绝 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_slice.c:479-484]），或 `nal_unit_type` 为 5 而不是 I | H.264 7.4.3 |
| `0x040` | `MISSING` | 第一片的 `first_mb_in_slice` 不为 0：之前的宏块没有片数据 | 不允许 ASO 时 `first_mb_in_slice` 不减（H.264 7.4.3），主编码图像覆盖全部宏块 [推断] |
| `0x080` | `ORDER` | 后一片的 `first_mb_in_slice` 不大于前一片；`redundant_pic_cnt_present_flag` 为 1 时不核对 | 同上 |
| `0x100` | `CUT` | 片的终点（位置加 `SliceBytesInBuffer`）越过码流末尾 | 同 `RANGE` |

- 不允许 ASO 的依据：本库只收 `DXVA_ModeH264_VLD_NoFGT`（`DXVA_ModeH264_E`），带 FMO 与 ASO 的格式是另一个 GUID `DXVA_ModeH264_VLD_WithFMOASO_NoFGT` [SDK: um/dxva.h:73-75]。
- `VCODEC_H264_SLICE_ERR_MINOR` 是较轻的一类（`ORDER`、`CUT`）。其余各位都表示有整片解不出或有宏块没有片数据。
- 位读出与防竞争字节的去除在 `vcodec_rbsp.h`，与 HEVC 的片头解析共用一份。

### 8.10 出错检测的各位与 MPP 的对照

H.264 一帧里与出错检测、隐藏有关的寄存器。MPP 一列是 RK3588 上的写值 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:445-489]；reg011 由内核在启动序列里写（值 `0x01000062`，见[作业执行与完成的接口](../../engine/jobs/reference.md)）。

| 寄存器与位 | MPP | 本驱动 |
|---|---|---|
| reg011 bit1 `dec_clkgate_e` | 1 | 1 |
| reg011 bit2 `dec_e_strmd_clkgate_dis` | 0 | 0 |
| reg011 bit5 `dec_timeout_e` | 1 | 1 |
| reg011 bit6 `buf_empty_en` | 1 | 1 |
| reg011 bit24 `pix_range_detection_e` | 1（`vdpu34x_setup_statistic`） | 1 |
| reg012 bit5 `error_info_en`、bit10 `error_cfg_wr_disable` | 0、0 | 0、0 |
| reg012 bit7 `wait_reset_en` | 1 | 1 |
| reg013 bit0 `timeout_mode` | 1 | 1 |
| reg013 bit6 `stmerror_waitdecfifo_empty` | 0 | 0 |
| reg013 bit9 `h26x_streamd_error_mode` | 1 | 1 |
| reg013 bit15 `colmv_error_mode` | 1 | 1 |
| reg013 bit18 `h26x_error_mode` | 1 | 1 |
| reg013 bit27 `frame_end_err_rst_flag` | 0 | 0 |
| reg016 码流长度 | `MPP_ALIGN(片字节数之和, 16)`，补的字节清 0 | 同左 |
| reg017 `slice_num` | `0x3fff` | `0x3fff` |
| reg021 bit0 `inter_error_prc_mode` | 0 | 0 |
| reg021 bit1 `error_intra_mode` | 初始化为 1，选中错误参考后清 0，此后不恢复 | 每帧判定：MPP 的不恢复是跨帧残留，不照搬 |
| reg021 bit2 `error_deb_en` | 1 | 1 |
| reg021 bit8 `error_spread_e`、bit12 `error_inter_pred_cross_slice`、bit24 `roi_error_ctu_cal_en` | 0 | 0 |
| reg022、reg023（出错 ROI） | 0 | 0 |
| reg024、reg025（CABAC 出错检测使能） | 0、0（只有 RK3588；其余 SoC 为 `0xffffffff`、`0x3ff3ffff`） | 0、0 |
| reg026 | `0x800fffef` | `0x800fffef` |
| reg032（超时阈值） | 固定 `0x3ffff` | 按像素数分档，取主线的四档（8.6） |
| reg064（片流模式） | 0 | 0 |
| reg132（错误参考） | 选中的参考，没有时为当前帧 | 同左；没有选中而调用方给了灰色表面时用灰色表面 |

判坏帧的条件：MPP 的六条中，`dec_error_sta` 与"没有 `dec_rdy_sta`"在本驱动使作业判定为失败或超时，其余四条（`buf_empty_sta`、`strmd_error_status`、`colmv_error_ref_picidx`、`strmd_detect_error_flag`）归成结果项的码流错误位 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:930-935]。厂商内核的出错掩码 `0xf0`（bit4～bit7）[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:82] 中，bit4、bit5、bit7 在本驱动使判定为失败或超时，bit6 是缓冲空。
