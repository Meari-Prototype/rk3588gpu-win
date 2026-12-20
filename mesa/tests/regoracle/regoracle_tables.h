// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 私有表的规格：每帧由 CPU 写、硬件按地址寄存器读的表。
 *
 * 表在作业送出的时刻才完整：MPP 的 HAL 在送出之前已用 CPU 把表写进它自己的缓冲，
 * 送出之后同一块缓冲会被下一个作业改写。对照台因此在设备替身的 CMD_SEND 里按本表
 * 的规格把表拷出来，存进作业的捕获，供逐字节比较（见 design.md 的"设备替身与
 * 捕获"与"表规格"两节）。
 *
 * 规格按段的单元与格式取，不按客户端取：同一个客户端（RKVDEC）承载 H.264、HEVC
 * 与 VP9，同一个寄存器在不同格式里指向长度不同的表（0x284 在 H.264 是 12,416
 * 字节、在 HEVC 是 7,168 字节）。编码一侧同理：同一个客户端（RKVENC）承载 H.264
 * 与 HEVC 两种格式，0x2C8 与 0x2CC 在两块配置块里的长度随格式换。
 *
 * 只收每帧由 CPU 写、硬件按寄存器读的表。不收的：解码之后由硬件写回的内容（AV1 的
 * CDF 输出表、VP9 的计数区、colmv、VP8 的分段图）、两边都只在初始化时写一次的静
 * 态表（H.264 与 HEVC 的 CABAC 表、VP9 的缺省概率表），以及只有一边写了地址的表。
 *
 * 每一列：
 *   Unit      单元号（RKG_VID_SUB_UNIT_* 的数值：1 = VDPU381，2 = VDPU981，
 *             3 = VEPU580，4 = VDPU121，5 = rkjpegd）
 *   Format    格式号（HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、MPEG-4 = 0x201、
 *             MPEG-2 = 0x205、MPEG-1 = 0x206、VP8 = 0x20A、JPEG = 0x300；编码是
 *             H.264 = 0x100、HEVC = 0x101、JPEG = 0x402，与解码的格式号不同）
 *   RegOffset 指向这张表的地址寄存器的字节偏移（寄存器号 × 4）
 *   Name      表名，与解码探针 -dump -mem 的 DUMPMEM 表名逐字相同
 *   Length    规格长度：两边长度的较小者（逐字节比只比这个长度）
 *   Source    两处出处：我方常量与 MPP 的源码位置
 *   OurLength 我方一侧的长度（我方常量）
 *   MppLength MPP 一侧的长度（MPP 的常量或写法）
 *
 * 设备替身（rofake_dev.c）与比较器（regoracle_cmp.c）共用本表，两边的头不能同处
 * 一个翻译单元，因此本表单独成头、只含本项目的类型与常量，不含 MPP、SDK 与
 * driver\ 的头。 */

#ifndef REGORACLE_TABLES_H
#define REGORACLE_TABLES_H

#include <stdint.h>

/* 单元号与格式号：取驱动共享头 driver\video_wtab.h 的 RKG_VID_SUB_UNIT_* 与
 * RKG_VID_SUB_FMT_* 的数值。 */
#define RO_TBL_UNIT_VDPU381 1
#define RO_TBL_UNIT_VDPU981 2
#define RO_TBL_UNIT_VEPU580 3
#define RO_TBL_UNIT_VDPU121 4
#define RO_TBL_UNIT_RKJPEGD 5

#define RO_TBL_FMT_HEVC  0
#define RO_TBL_FMT_H264  1
#define RO_TBL_FMT_VP9   2
#define RO_TBL_FMT_AV1   17
#define RO_TBL_FMT_MPEG4 0x201
#define RO_TBL_FMT_MPEG2 0x205
#define RO_TBL_FMT_MPEG1 0x206
#define RO_TBL_FMT_VP8   0x20A
#define RO_TBL_FMT_JPEG  0x300
#define RO_TBL_FMT_ENC_H264 0x100
#define RO_TBL_FMT_ENC_HEVC 0x101

typedef struct RoTableSpec {
    int         Unit;
    int         Format;
    uint32_t    RegOffset;
    const char *Name;
    uint32_t    Length;
    const char *Source;
    uint32_t    OurLength;
    uint32_t    MppLength;
} RoTableSpec;

/* 表的次序按单元、格式、地址寄存器排。同一单元同一格式里表名唯一。 */
static const RoTableSpec k_ro_table_specs[] = {
    /* 单元 1、H.264（格式号 1）：私有表在 MPP 的信息缓冲里按 4 KiB 对齐排开，
     * 缩放表关闭时 MPP 把 0x2D0 写成 0（hal_h264d_vdpu34x.c 的 762～792 行）。 */
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_H264, 0x284u, "spspps", 12416u,
      "ours src/rockchip/vcodec/vcodec_layout.h (VCODEC_LAYOUT_SPSPPS_SIZE); "
      "mpp mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c (VDPU34X_SPSPPS_SIZE)",
      12416u, 12416u },
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_H264, 0x28Cu, "rps", 384u,
      "ours src/rockchip/vcodec/vcodec_layout.h (VCODEC_LAYOUT_RPS_SIZE); "
      "mpp mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c (VDPU34X_RPS_SIZE)",
      384u, 384u },
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_H264, 0x2D0u, "scaling", 352u,
      "ours src/rockchip/vcodec/vcodec_layout.h (VCODEC_LAYOUT_SCALING_SIZE); "
      "mpp mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c (VDPU34X_SCALING_LIST_SIZE)",
      352u, 352u },

    /* 单元 1、HEVC（格式号 0）：参考集在 MPP 侧是 RPS_SIZE（19,200 字节，81 组
     * 硬件参考），我方是 3,200 字节；缩放表在 MPP 侧是 81 组里按 pps_id 与
     * sps_id 选一组，每组 1,360 字节（hal_h265d_vdpu34x.c 的 410～428 行）。 */
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_HEVC, 0x284u, "spspps", 7168u,
      "ours src/rockchip/vcodec/vcodec_hevc.h (VCODEC_HEVC_PRIV_SPSPPS_SIZE); "
      "mpp mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c (PPS_SIZE)",
      7168u, 7168u },
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_HEVC, 0x28Cu, "rps", 3200u,
      "ours src/rockchip/vcodec/vcodec_hevc.h (VCODEC_HEVC_PRIV_RPS_SIZE); "
      "mpp mpp/hal/rkdec/h265d/hal_h265d_com.h (RPS_SIZE)",
      3200u, 19200u },
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_HEVC, 0x2D0u, "scaling", 1360u,
      "ours src/rockchip/vcodec/vcodec_hevc.h (VCODEC_HEVC_PRIV_SCALING_SIZE); "
      "mpp mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c (SCALING_LIST_SIZE per group)",
      1360u, 1360u },

    /* 单元 1、VP9（格式号 2）：差分表在 MPP 侧是 PROB_SIZE（4,864 字节），我方是
     * 8,192 字节（hal_vp9d_com.c 的 1437～1459 行、hal_vp9d_com.h 的 59 行）。 */
    { RO_TBL_UNIT_VDPU381, RO_TBL_FMT_VP9, 0x280u, "delta", 4864u,
      "ours src/rockchip/vcodec/vcodec_vp9.h (VCODEC_VP9_DELTA_SIZE); "
      "mpp mpp/hal/rkdec/vp9d/hal_vp9d_com.h (PROB_SIZE)",
      8192u, 4864u },

    /* 单元 2、AV1（格式号 17）。CDF 输入表的 MPP 一侧是按 2 KiB 取整的结构
     * sizeof(AV1CDFs)（12,256 字节，取整后 12,288）；胶片颗粒表是
     * sizeof(AV1FilmGrainMemory)（13,056 字节）。 */
    { RO_TBL_UNIT_VDPU981, RO_TBL_FMT_AV1, 0x2B4u, "cdf", 12288u,
      "ours src/rockchip/vcodec/vcodec_av1.h (VCODEC_AV1_CDF_TABLE_SIZE); "
      "mpp mpp/hal/vpu/av1d/hal_av1d_vdpu.c (MPP_ALIGN(sizeof(AV1CDFs), 2048))",
      12288u, 12288u },
    { RO_TBL_UNIT_VDPU981, RO_TBL_FMT_AV1, 0x17Cu, "film-grain", 13056u,
      "ours src/rockchip/vcodec/vcodec_av1.h (VCODEC_AV1_FG_DATA_SIZE); "
      "mpp mpp/common/av1d_common.h (sizeof(AV1FilmGrainMemory))",
      13056u, 13056u },
    { RO_TBL_UNIT_VDPU981, RO_TBL_FMT_AV1, 0x14Cu, "global-model", 224u,
      "ours src/rockchip/vcodec/vcodec_av1.h (7 * VCODEC_AV1_GM_ENTRY_SIZE); "
      "mpp mpp/hal/vpu/av1d/hal_av1d_vdpu.c (GLOBAL_MODEL_SIZE)",
      224u, 224u },
    { RO_TBL_UNIT_VDPU981, RO_TBL_FMT_AV1, 0x29Cu, "tile-info", 2048u,
      "ours src/rockchip/vcodec/vcodec_av1.h (VCODEC_AV1_TILE_INFO_SIZE); "
      "mpp mpp/hal/vpu/av1d/hal_av1d_vdpu.c (AV1_TILE_INFO_SIZE)",
      2048u, 2048u },

    /* 单元 3（VEPU580，H.264 与 HEVC 编码）：ROI 的两块配置块，0x2C8 是基础项
     * （roi_base）、0x2CC 是 QP 项（roi_qp）。长度都是 1920×1080 的常量：本库按
     * 宏块或 CTU 的行距与行数乘每项字节数算，MPP 按 MPP_ALIGN(宽, 64) 与
     * MPP_ALIGN(高, 64) 取整后算，两边相同。HEVC 的 QP 块每 CTU 分配 256 字节、
     * 表里只写前 192 字节，分配的 256 与 MPP 的 qp_cfg_size 相同。不开 ROI 的
     * 编码段把这两个寄存器写成 0，按下面的规则不记表也不记缺。 */
    { RO_TBL_UNIT_VEPU580, RO_TBL_FMT_ENC_H264, 0x2C8u, "roi_base", 65280u,
      "ours src/rockchip/venc/venc_roi.c (ROI_H264_ALIGN(120) * 68 * 8, via venc_roi_size); "
      "mpp utils/mpp_enc_roi_utils.c (MPP_ALIGN(w, 64) / 16 * MPP_ALIGN(h, 64) / 16 * 8)",
      65280u, 65280u },
    { RO_TBL_UNIT_VEPU580, RO_TBL_FMT_ENC_H264, 0x2CCu, "roi_qp", 16320u,
      "ours src/rockchip/venc/venc_roi.c (120 * 68 * 2, via venc_roi_size); "
      "mpp utils/mpp_enc_roi_utils.c (MPP_ALIGN(w, 64) / 16 * MPP_ALIGN(h, 64) / 16 * 2)",
      16320u, 16320u },
    { RO_TBL_UNIT_VEPU580, RO_TBL_FMT_ENC_HEVC, 0x2C8u, "roi_base", 32640u,
      "ours src/rockchip/venc/venc_roi.c (30 CTU * 17 CTU * 64, via venc_roi_size); "
      "mpp utils/mpp_enc_roi_utils.c (MPP_ALIGN(w, 64) / 64 * MPP_ALIGN(h, 64) / 64 * 64)",
      32640u, 32640u },
    { RO_TBL_UNIT_VEPU580, RO_TBL_FMT_ENC_HEVC, 0x2CCu, "roi_qp", 130560u,
      "ours src/rockchip/venc/venc_roi.c (30 CTU * 17 CTU * 256, via venc_roi_size); "
      "mpp utils/mpp_enc_roi_utils.c (MPP_ALIGN(w, 64) / 64 * MPP_ALIGN(h, 64) / 64 * 256)",
      130560u, 130560u },

    /* 单元 4、MPEG-2（格式号 0x205）与 MPEG-1（0x206）：两个格式号各一项，
     * 量化表在两个格式里都是 256 字节。 */
    { RO_TBL_UNIT_VDPU121, RO_TBL_FMT_MPEG2, 0x0F4u, "qtable", 256u,
      "ours src/rockchip/vcodec/vcodec_mpeg2.h (VCODEC_MPEG2_QTABLE_SIZE); "
      "mpp mpp/hal/vpu/m2vd/hal_m2vd_base.h (M2VD_BUF_SIZE_QPTAB)",
      256u, 256u },
    { RO_TBL_UNIT_VDPU121, RO_TBL_FMT_MPEG1, 0x0F4u, "qtable", 256u,
      "ours src/rockchip/vcodec/vcodec_mpeg2.h (VCODEC_MPEG2_QTABLE_SIZE); "
      "mpp mpp/hal/vpu/m2vd/hal_m2vd_base.h (M2VD_BUF_SIZE_QPTAB)",
      256u, 256u },

    /* 单元 4、MPEG-4（格式号 0x201）：量化表 128 字节。 */
    { RO_TBL_UNIT_VDPU121, RO_TBL_FMT_MPEG4, 0x0F4u, "qtable", 128u,
      "ours src/rockchip/vcodec/vcodec_mpeg4.h (VCODEC_MPEG4_QTABLE_SIZE); "
      "mpp mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c (64 * 2 * sizeof(RK_U8))",
      128u, 128u },

    /* 单元 4、VP8（格式号 0x20A）：概率表在 MPP 侧由
     * hal_vp8hw_asic_probe_update 写到偏移 0～1,207（1,208 字节）。 */
    { RO_TBL_UNIT_VDPU121, RO_TBL_FMT_VP8, 0x0F4u, "prob", 1208u,
      "ours src/rockchip/vcodec/vcodec_vp8.h (VCODEC_VP8_PROBS_SIZE); "
      "mpp mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c (hal_vp8hw_asic_probe_update)",
      1208u, 1208u },

    /* 单元 5、JPEG（格式号 0x300）：表缓冲一块 1,280 字节，量化表、霍夫曼 min
     * code 表与值表都在里面（后两块在偏移 384 与 704 处）。 */
    { RO_TBL_UNIT_RKJPEGD, RO_TBL_FMT_JPEG, 0x024u, "table", 1280u,
      "ours src/rockchip/vcodec/vcodec_jpeg.h (VCODEC_JPEG_TABLE_SIZE); "
      "mpp mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.h (RKD_TABLE_SIZE)",
      1280u, 1280u },
};

static const int RO_TABLE_SPEC_COUNT =
    (int)(sizeof(k_ro_table_specs) / sizeof(k_ro_table_specs[0]));

#endif /* REGORACLE_TABLES_H */
