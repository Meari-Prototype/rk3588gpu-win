/*
 * vdecprobe_iep2.h：`-iep2` 组的纯逻辑与设备部分（IEP2 去隔行单元的最小作业）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 纯逻辑（前缀 VpIep2）：一张 I1O1T 或 BYPASS 作业的 60 个配置寄存器写值（VpIep2Table）、输入图样
 * （VpIep2FillUniform、VpIep2FillPattern）、读回的分类（VpIep2Classify）、地址条目的标志位
 * （VpIep2AddrFlag）、提交私有数据的整表填写（VpIep2PrivInit）与四张坏表、肇事表的生成
 * （VpIep2BadBuild、VpIep2FaultBuild）。写值的逐字段来源是 MPP 用户态 iep2.c 的缺省参数与每帧设参、厂商内核 mpp_iep2.c 的写入次序、手册 IEP 章
 * 的位域。本文件只写事实与出处结论，不复制厂商或主线代码。纯函数只用整数与共享头
 * RKG_VID_SUB_ENC_PRIV 的常量，由 vdecprobe_test_vpp.c 定义 VDECPROBE_IEP2_PURE 后单独包含（与
 * vdecprobe_rga3.h 的 VDECPROBE_RGA3_PURE 同一写法）。
 *
 * 设备部分（`-iep2`、`-iep2reject` 与 `-iep2fault` 三组的组体）：按节点元数据的名字找 "IEP2" 节点、
 * 建单元 8 的视频上下文、分配并驻留输入与输出、运动检测、运动向量、ROI 五类块（照 vdecprobe_dec.h
 * 的 VpdBlockCreate），提交写表、在视频上下文上等监视栅栏、读回顶场逐字节比对，并经 Escape 0xE0C
 * （RKGPU_ESC_VIDEO_IEP_RESULT）按用户序号取该作业的检测结果项。-iep2reject 的四张坏表与 -iep2fault
 * 的肇事表都以同一张好表为底只改一处（VpIep2BadBuild、VpIep2FaultBuild）。本文件不是纯逻辑，它调用
 * vdecprobe_kmt.h 的公用函数（OpenAdapter、QueryNode、EscSendCtx、VidSubmit、CmdSetup、CmdTeardown、Info、
 * NtStr）与 vdecprobe_dec.h 的分配、驻留、栅栏与护栏函数，还有定义在 vdecprobe_fault.h 的
 * VpFindUnmapped（-iep2fault 取没有映射的地址），因此只能由 vdecprobe.c 在这些定义之后包含
 * （VpFindUnmapped 以原型给出，它的定义在本头之后）。三组只在显式给出各自的开关时运行，不进缺省组：
 * 它们不走节点 1 的前提（适配器、设备、上下文、日志、命令缓冲都是组内自建），没有本驱动的适配器或
 * 没有 "IEP2" 节点时整组记跳过（SKIP 行），不是失败。与 -rga3 三组不同的是三个开关可以同时给出：
 * 每个组各自开一份适配器，没有适配器时三个组各记一行 SKIP。
 *
 * 作业的形状（[I] 第 2～4 节）：64x64 NV12 进、NV12 出，行距 64 字节；I1O1T 只配顶场输出地址，
 * 64x64 的输入与输出都在一页之内。I1O1T 下硬件会读到源缓冲末尾之后，厂商在故障地址恰为源缓冲末尾
 * 时补映射一页只读辅助页；本驱动的探针不补页（分配端保证），edge 项记下这一实际情况。
 */

#ifndef VDECPROBE_IEP2_H
#define VDECPROBE_IEP2_H

#include <stdint.h>
#include <string.h>

#include "../../../driver/rk3588gpu_wddm.h"

/* ============================================================================================================
 * 纯逻辑
 * ============================================================================================================ */

/* 配置寄存器 60 个：偏移 0x004～0x17C 的可写集合（单元 8 的写表范围，driver/video_wtab.h 的
   RkgVidValidIep2Writable；整表核对要求这 60 个偏移每个都出现）。写表按偏移升序排，Out[] 的下标
   与 k_vpIep2Regs 一一对应。 */
#define VP_IEP2_REG_COUNT   60u
#define VP_IEP2_ADDR_COUNT  18u

/* 18 个地址寄存器在写表里的次序：下标 5～22 连续（0x060～0x08C 十二个源与 ROI，0x0B0～0x0C4 六个
   输出与运动检测、运动向量的目的）。VpIep2Table 的 Addr[] 按这个次序给值。 */
#define VP_IEP2_A_SRC_CURY   0u      /* 0x060 当前场（帧）的 Y */
#define VP_IEP2_A_SRC_NXTY   1u      /* 0x064 下一场的 Y */
#define VP_IEP2_A_SRC_PREY   2u      /* 0x068 上一场的 Y */
#define VP_IEP2_A_SRC_CURUV  3u      /* 0x06C 当前场的 UV（Y + 行距 × 高） */
#define VP_IEP2_A_SRC_CURV   4u      /* 0x070 当前场的 V（三平面模式用；照 MPP 填 Y + Y 平面 × 5/4） */
#define VP_IEP2_A_SRC_NXTUV  5u      /* 0x074 */
#define VP_IEP2_A_SRC_NXTV   6u      /* 0x078 */
#define VP_IEP2_A_SRC_PREUV  7u      /* 0x07C */
#define VP_IEP2_A_SRC_PREV   8u      /* 0x080 */
#define VP_IEP2_A_SRC_MD     9u      /* 0x084 运动检测的源（与目的同一缓冲） */
#define VP_IEP2_A_SRC_MV     10u     /* 0x088 运动向量的源（与目的同一缓冲） */
#define VP_IEP2_A_ROI        11u     /* 0x08C ROI 表；roi_en=0 时给一块全零缓冲 */
#define VP_IEP2_A_DST_TOPY   12u     /* 0x0B0 顶场的 Y */
#define VP_IEP2_A_DST_BOTY   13u     /* 0x0B4 底场的 Y（I1O1T 不写出） */
#define VP_IEP2_A_DST_TOPC   14u     /* 0x0B8 顶场的 UV */
#define VP_IEP2_A_DST_BOTC   15u     /* 0x0BC 底场的 UV（I1O1T 不写出） */
#define VP_IEP2_A_DST_MD     16u     /* 0x0C0 */
#define VP_IEP2_A_DST_MV     17u     /* 0x0C4 */

/* 写表里几个被坏表与肇事表改动的条目的下标。 */
#define VP_IEP2_ENTRY_CONFIG0  0u    /* 0x004 */
#define VP_IEP2_ENTRY_CURY     5u    /* 0x060 */
#define VP_IEP2_ENTRY_DST_TOPY 17u   /* 0x0B0 */
#define VP_IEP2_ENTRY_MTN15    59u   /* 0x17C */

/* 去隔行的模式（DIL_CONFIG0 的 [3:0]，MPP 的 iep2_api.h：I1O1T = 5、BYPASS = 8）。I1O1T 只读一场、
   输出顶场并插值出缺失的行；BYPASS 不做任何去隔行运算，输出与输入逐字节相同。 */
#define VP_IEP2_MODE_I1O1T     5u
#define VP_IEP2_MODE_BYPASS    8u

/* 本组的画面：64x64 NV12、行距 64 字节（[I] 第 3 节）。Y 平面 4096 字节，UV 平面 2048 字节。 */
#define VP_IEP2_W              64u
#define VP_IEP2_H              64u
#define VP_IEP2_STRIDE         64u
#define VP_IEP2_Y_BYTES        (VP_IEP2_STRIDE * VP_IEP2_H)               /* 4096 */
#define VP_IEP2_UV_BYTES       (VP_IEP2_STRIDE * VP_IEP2_H / 2u)          /* 2048 */
#define VP_IEP2_FRAME_BYTES    (VP_IEP2_Y_BYTES + VP_IEP2_UV_BYTES)       /* 6144 */

/* 输入、输出与三块辅助缓冲的分配长度（[I] 第 3 节）：输入按页取整之后另留一页越界余量（I1O1T 会读到
   源缓冲末尾之后）；两块输出各按页取整；运动检测 1920×1088；运动向量 120×480；ROI 是厂商的
   IEP2_TILE_W_MAX × IEP2_TILE_H_MAX。VpdBlockCreate 另在数据区之后加一页护栏。 */
#define VP_IEP2_IN_BYTES       12288u      /* 8192 + 4096 */
#define VP_IEP2_EDGE_IN_BYTES  6144u       /* edge 项只请求帧长、不另留余量（数据区按页取整成 8192） */
#define VP_IEP2_OUT_BYTES      8192u
#define VP_IEP2_MD_BYTES       2088960u
#define VP_IEP2_MV_BYTES       57600u
#define VP_IEP2_ROI_BYTES      32640u

/* 输入图样与输出哨兵：I1O1T 用均匀灰（Y = 0x5A、UV = 0x80）；BYPASS 用按住标生成的图样；输出缓冲在
   作业之前整块填 0xCC，作业没有写出时整块仍是它（分类 UNCHANGED）。 */
#define VP_IEP2_GRAY_Y         0x5Au
#define VP_IEP2_GRAY_UV        0x80u
#define VP_IEP2_FILL_BYTE      0xCCu

/* 读回分类（VpIep2Classify 的返回值）。判据只按读回的数据判，不改写表重试。 */
#define VP_IEP2_CMP_OK         0   /* 与期望逐字节相同 */
#define VP_IEP2_CMP_UNCHANGED  1   /* 整块仍是填充值 0xCC：作业没有写出 */
#define VP_IEP2_CMP_OTHER      2   /* 其余：*Off 写第一个不同的字节偏移 */

/* 四张坏表（-iep2reject 的 Kind，次序与 k_vpIep2BadItem 相同）：删去 0x17C 一条（单元的整表核对要求
   60 个偏移每个都出现，按 RKG_VID_REJ_FORMAT 拒、字段 entry.cfg_regs）；0x004 置 bit21（复位位，
   同一原因码、字段 entry.config0_reset）；头的格式改 0x601（单元 8 只收 0x600）；0x060 指到本进程的
   预留区（RKG_VID_REJ_IOVA_RESV）。 */
#define VP_IEP2_BAD_DROP_17C   0u
#define VP_IEP2_BAD_RESET_21   1u
#define VP_IEP2_BAD_FMT_601    2u
#define VP_IEP2_BAD_IOVA_RESV  3u
#define VP_IEP2_BAD_COUNT      4u
#define VP_IEP2_BAD_NO_RESV    0xFFFFFFFFu  /* ResvVa 的"本进程没有预留区"标记 */

/* 60 个配置寄存器的偏移（升序；下标与 VpIep2Table 的 Out[] 一一对应）。 */
static const uint16_t k_vpIep2Regs[VP_IEP2_REG_COUNT] = {
  0x004u, 0x030u, 0x034u, 0x038u, 0x040u,
  0x060u, 0x064u, 0x068u, 0x06Cu, 0x070u, 0x074u, 0x078u, 0x07Cu, 0x080u, 0x084u, 0x088u, 0x08Cu,
  0x0B0u, 0x0B4u, 0x0B8u, 0x0BCu, 0x0C0u, 0x0C4u,
  0x0E0u, 0x0E4u,
  0x0F0u, 0x0F4u, 0x0F8u, 0x0FCu,
  0x100u, 0x104u, 0x108u, 0x10Cu, 0x110u, 0x114u, 0x118u, 0x11Cu,
  0x120u, 0x124u, 0x128u, 0x12Cu, 0x130u, 0x134u, 0x138u,
  0x140u, 0x144u, 0x148u, 0x14Cu, 0x150u, 0x154u, 0x158u, 0x15Cu,
  0x160u, 0x164u, 0x168u, 0x16Cu, 0x170u, 0x174u, 0x178u, 0x17Cu
};

/* 一页（越界余量与缓冲取整的单位，与 vdecprobe_dec.h 的 VPD_PAGE_BYTES 同值）。 */
#define VP_IEP2_PAGE_BYTES     4096u

/* 运动检测的运动程度映射表（16 个字，每个字四段各 7 位）。MPP 的缺省表与厂商内置表、手册的复位值
   相同（[I] 第 2 节的 0x140～0x17C 一行）。 */
static const uint32_t k_vpIep2MtnTab[16] = {
  0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
  0x01010000u, 0x06050302u, 0x0F0D0A08u, 0x1C191512u,
  0x2B282420u, 0x3634312Eu, 0x3D3C3A38u, 0x40403F3Eu,
  0x40404040u, 0x40404040u, 0x40404040u, 0x40404040u
};

/* 一张 64x64 NV12 的 I1O1T（Mode = VP_IEP2_MODE_I1O1T）或 BYPASS（VP_IEP2_MODE_BYPASS）写表：
   60 个值按 k_vpIep2Regs 的次序写进 Out，18 个地址按 VP_IEP2_A_* 的次序从 Addr[] 取。返回 1 = Out
   已写 60 个值；0 = 参数越界（Mode 不是两个模式之一、宽高为 0 或超上限、Addr 为空），Out 清 0。
   逐字段的来源（[I] 第 2 节，括号内是偏移）：
   - 0x004 IEP_CONFIG0：源与目的的格式都是 3（YUV420）、UV 交织（yuv_swap 0）、debug_data_en 置 1；
     bit19～22（复位与保护位）为 0。源的 Y、UV、V 地址按 MPP 的派生公式给（uv = Y + 行距 × 高、
     v = Y + Y 平面 × 5/4），交织 RGB 与 YUV420 都不读 V，落在缓冲之内即可。
   - 0x030 VIR_SRC_IMG_WIDTH 与 0x034 VIR_DST_IMG_WIDTH：行距按 32 位字（探针的行距等于宽度）。
   - 0x038 SRC_IMG_SIZE：宽 = tile_cols × 16、高 = tile_rows × 4，各减 1（手册要求 16×4 对齐）。
   - 0x040 DIL_CONFIG0：模式取参数；厂商每作业固定置 md_pre_en、ff、pd、osd、memc、eedi、ble、comb、
     mv_hist 九位，roi_en 为 0（0x08C 给全零缓冲）。
   - 0x0E0、0x0E4、0x0F0～0x0F8、0x0FC、0x120～0x138、0x140～0x17C：MPP 的缺省参数与每帧设参，其中
     0x0FC 的 osd_pec_thr 按宽度算（(宽 × 26) >> 7）、0x138 的 comb_osd_vld 八位全置。
   - 0x100～0x11C：osd_area_num 为 0，八个 OSD 区全写 0。 */
static int
VpIep2Table (uint32_t Mode, uint32_t W, uint32_t H, const uint32_t *Addr, uint32_t *Out)
{
  uint32_t StrideWords;
  uint32_t TileCols;
  uint32_t TileRows;
  uint32_t I;

  if (Out == NULL) {
    return 0;
  }
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    Out[I] = 0u;
  }
  if ((Addr == NULL) || (W == 0u) || (H == 0u)) {
    return 0;
  }
  /* 宽高字段各 11 位（减 1 之后），行距字段 16 位按字计：超出时这张表写不下。 */
  if ((W > 2048u) || (H > 2048u) || ((W % 4u) != 0u)) {
    return 0;
  }
  if ((Mode != VP_IEP2_MODE_I1O1T) && (Mode != VP_IEP2_MODE_BYPASS)) {
    return 0;
  }
  StrideWords = W / 4u;
  TileCols = (W + 15u) / 16u;
  TileRows = (H + 3u) / 4u;

  Out[0]  = 0x00010303u;                                        /* 0x004 IEP_CONFIG0 */
  Out[1]  = (StrideWords << 16) | StrideWords;                  /* 0x030 VIR_SRC_IMG_WIDTH */
  Out[2]  = StrideWords;                                        /* 0x034 VIR_DST_IMG_WIDTH */
  Out[3]  = ((TileRows * 4u - 1u) << 16) | (TileCols * 16u - 1u); /* 0x038 SRC_IMG_SIZE */
  Out[4]  = 0x0002FF00u | Mode;                                 /* 0x040 DIL_CONFIG0 */
  for (I = 0u; I < VP_IEP2_ADDR_COUNT; I++) {                    /* 0x060～0x08C、0x0B0～0x0C4 */
    Out[5u + I] = Addr[I];
  }
  Out[23] = 0x00000164u;                                        /* 0x0E0 MD_CONFIG0 */
  Out[24] = 0x3C3C001Eu;                                        /* 0x0E4 DECT_CONFIG0 */
  Out[25] = 0u;                                                 /* 0x0F0 OSD_LIMIT_CONFIG */
  Out[26] = 0u;                                                 /* 0x0F4 OSD_LIMIT_AREA0 */
  Out[27] = 0u;                                                 /* 0x0F8 OSD_LIMIT_AREA1 */
  Out[28] = (2u << 16) | ((W * 26u) >> 7);                      /* 0x0FC OSD_CONFIG0 */
  for (I = 29u; I <= 36u; I++) {                                /* 0x100～0x11C 八个 OSD 区 */
    Out[I] = 0u;
  }
  Out[37] = 0x001444A5u;                                        /* 0x120 ME_CONFIG0 */
  Out[38] = 0x00001B24u;                                        /* 0x124 ME_LIMIT_CONFIG */
  Out[39] = 0u;                                                 /* 0x128 MV_TRU_LIST0 */
  Out[40] = 0u;                                                 /* 0x12C MV_TRU_LIST1 */
  Out[41] = 0x0000000Cu;                                        /* 0x130 EEDI_CONFIG0 */
  Out[42] = 0x00000001u;                                        /* 0x134 BLE_CONFIG0 */
  Out[43] = 0x001004FFu;                                        /* 0x138 COMB_CONFIG0 */
  for (I = 0u; I < 16u; I++) {                                  /* 0x140～0x17C 运动程度表 */
    Out[44u + I] = k_vpIep2MtnTab[I];
  }
  return 1;
}

/* 一条条目的标志位：寄存器在单元 8 的地址表里（driver/video_wtab.h 的 RkgVidValidIep2Address：
   0x060～0x08C 十二个、0x0B0～0x0C4 六个）且取值非 0 时置 RKG_VID_REG_F_IOVA；取值为 0 的条目不加
   标志（roi_en=0 时 ROI 给 0、I1O1T 的底场地址给 0）。地址表之外的寄存器带标志会被校验按"不是地址
   寄存器"拒绝，因此这里只认表内的偏移。 */
static uint16_t
VpIep2AddrFlag (uint32_t Reg, uint32_t Value)
{
  if (Value == 0u) {
    return 0u;
  }
  if (((Reg >= 0x060u) && (Reg <= 0x08Cu)) || ((Reg >= 0x0B0u) && (Reg <= 0x0C4u))) {
    return (uint16_t)RKG_VID_REG_F_IOVA;
  }
  return 0u;
}

/* 把 60 个写值装进一份提交私有数据（RKG_VID_SUB_ENC_PRIV，与编码共用：写表之后接 8 字节用户序号）：
   头写单元 8 与格式 0x600，条目按偏移升序 60 条，地址条目按上面的规则加标志，UserSeq 原样写入。
   校验的整表核对要求偏移升序且不重复，本函数按 I 生成即满足。 */
static void
VpIep2PrivInit (RKG_VID_SUB_ENC_PRIV *Sp, const uint32_t *Table, uint64_t UserSeq)
{
  uint32_t I;

  memset(Sp, 0, sizeof(*Sp));
  Sp->Table.Magic = RKG_VID_SUB_PRIV_MAGIC;
  Sp->Table.Version = RKG_VID_SUB_PRIV_VERSION;
  Sp->Table.Unit = RKG_VID_SUB_UNIT_IEP2;
  Sp->Table.Format = RKG_VID_SUB_FMT_IEP2;
  Sp->Table.Count = (uint16_t)VP_IEP2_REG_COUNT;
  Sp->Table.Flags = 0u;
  for (I = 0u; I < VP_IEP2_REG_COUNT; I++) {
    Sp->Table.Entry[I].Reg = k_vpIep2Regs[I];
    Sp->Table.Entry[I].Flags = VpIep2AddrFlag(k_vpIep2Regs[I], Table[I]);
    Sp->Table.Entry[I].Value = Table[I];
  }
  Sp->UserSeq = UserSeq;
}

/* 输入图样（I1O1T）：Y 平面全 0x5A、UV 平面全 0x80，缓冲其余部分（含越界余量）也填 0x80。
   均匀输入的期望输出与输入逐字节相同：I1O1T 只读一场，缺失的行由场内插值得到，cur/nxt/pre 三组
   地址指向同一块常数缓冲，插值的权重和为 1 时结果仍是常数。 */
static void
VpIep2FillUniform (uint8_t *Buf, uint32_t AllocBytes)
{
  if (Buf == NULL) {
    return;
  }
  memset(Buf, (int)VP_IEP2_GRAY_UV, AllocBytes);
  memset(Buf, (int)VP_IEP2_GRAY_Y, VP_IEP2_Y_BYTES);
}

/* 输入图样（BYPASS）：Y 的 (x, y) 为 (x × 4 + y) & 0xFF，UV 的 (x, y) 为 (x × 2) ^ y。逐行按行距
   走，行尾（行距大于宽度时）不动。BYPASS 不做去隔行运算，输出与输入逐字节相同。 */
static void
VpIep2FillPattern (uint8_t *Buf, uint32_t W, uint32_t H, uint32_t Stride)
{
  uint32_t X;
  uint32_t Y;

  if (Buf == NULL) {
    return;
  }
  for (Y = 0u; Y < H; Y++) {
    uint8_t *Row = Buf + (size_t)Y * Stride;

    for (X = 0u; X < W; X++) {
      Row[X] = (uint8_t)(((X * 4u) + Y) & 0xFFu);
    }
  }
  for (Y = 0u; Y < (H / 2u); Y++) {
    uint8_t *Row = Buf + (size_t)VP_IEP2_Y_BYTES + (size_t)Y * Stride;

    for (X = 0u; X < W; X++) {
      Row[X] = (uint8_t)((X * 2u) ^ Y);
    }
  }
}

/* 读回的分类：Expect 与 Got 都按 Bytes 字节读。相等回 OK；否则整块仍是填充值 0xCC 时回 UNCHANGED；
   都不成立时回 OTHER，*Off 写第一个不同的字节偏移。两个条件都在整块上判完再定类，判据与出现顺序
   无关。 */
static int
VpIep2Classify (const uint8_t *Expect, const uint8_t *Got, uint32_t Bytes, uint32_t *Off)
{
  uint32_t I;
  int      Same = 1;
  int      Unchanged = 1;
  int      HaveFirst = 0;

  for (I = 0u; I < Bytes; I++) {
    if (Expect[I] != Got[I]) {
      Same = 0;
      if (HaveFirst == 0) {
        HaveFirst = 1;
        if (Off != NULL) {
          *Off = I;
        }
      }
    }
    if (Got[I] != VP_IEP2_FILL_BYTE) {
      Unchanged = 0;
    }
  }
  if (Same != 0) {
    return VP_IEP2_CMP_OK;
  }
  if (Unchanged != 0) {
    return VP_IEP2_CMP_UNCHANGED;
  }
  return VP_IEP2_CMP_OTHER;
}

/* 分类的英文名：写进 INFO 行与 FAIL 行。 */
static const char *
VpIep2CmpName (int Cmp)
{
  switch (Cmp) {
  case VP_IEP2_CMP_OK:
    return "identical";
  case VP_IEP2_CMP_UNCHANGED:
    return "UNCHANGED";
  default:
    return "OTHER";
  }
}

/* 以一张好表为底生成 Kind 那一种坏表：除 Kind 对应的那一处之外，头的字段、全部条目与用户序号都和
   好表相同。ResvVa 是本进程预留区里的一个地址（0x060 的新值），取 VP_IEP2_BAD_NO_RESV 或 Kind
   越界时回 0、Out 不改。 */
static int
VpIep2BadBuild (uint32_t Kind, const RKG_VID_SUB_ENC_PRIV *Good, uint32_t ResvVa, RKG_VID_SUB_ENC_PRIV *Out)
{
  if ((Out == NULL) || (Good == NULL) || (Kind >= VP_IEP2_BAD_COUNT)) {
    return 0;
  }
  *Out = *Good;
  switch (Kind) {
  case VP_IEP2_BAD_DROP_17C:                     /* 第 60 条不再提交：配置寄存器缺 0x17C */
    Out->Table.Count = (uint16_t)(VP_IEP2_REG_COUNT - 1u);
    break;
  case VP_IEP2_BAD_RESET_21:                     /* 0x004 的 bit21（软复位）置 1 */
    Out->Table.Entry[VP_IEP2_ENTRY_CONFIG0].Value = 0x00210303u;
    break;
  case VP_IEP2_BAD_FMT_601:
    Out->Table.Format = RKG_VID_SUB_FMT_IEP2 + 1u;  /* 0x601：单元 8 只收 0x600 */
    break;
  case VP_IEP2_BAD_IOVA_RESV:
    if (ResvVa == VP_IEP2_BAD_NO_RESV) {
      return 0;
    }
    Out->Table.Entry[VP_IEP2_ENTRY_CURY].Value = ResvVa;
    break;
  default:
    return 0;
  }
  return 1;
}

/* -iep2fault 的肇事表：好表的顶场输出 Y 地址（0x0B0）换成一段没有映射的 GPU 虚拟地址，头的字段、
   其余条目与用户序号都不动（读端照常映射，写端出页错误）。BadVa 为 0 时回 0。 */
static int
VpIep2FaultBuild (const RKG_VID_SUB_ENC_PRIV *Good, uint32_t BadVa, RKG_VID_SUB_ENC_PRIV *Out)
{
  if ((Out == NULL) || (Good == NULL) || (BadVa == 0u)) {
    return 0;
  }
  *Out = *Good;
  Out->Table.Entry[VP_IEP2_ENTRY_DST_TOPY].Value = BadVa;
  return 1;
}

/* VIDEO_STATE 第 10 版的 IEP2 段（共享头 §16e：第 9 版的 1352 字节之后 12 个 uint32，共 1400 字节）。
   探针按偏移取，不按字段名：共享头还是更老的版本时读到 Version 小于 10，本组的计数判据不成立、只判
   逐字节比对与结果项。纯逻辑部分也用这些偏移（单测核它们）。 */
#define VP_IEP2_STATE_V10_SIZE       1400u
#define VP_IEP2_STATE_V10_SUBMIT     (RKGPU_VIDEO_STATE_SIZE_V9 + 0u)    /* 1352 */
#define VP_IEP2_STATE_V10_START      (RKGPU_VIDEO_STATE_SIZE_V9 + 8u)    /* 1360 */
#define VP_IEP2_STATE_V10_DONE       (RKGPU_VIDEO_STATE_SIZE_V9 + 12u)   /* 1364 */
#define VP_IEP2_STATE_V10_RESET      (RKGPU_VIDEO_STATE_SIZE_V9 + 24u)   /* 1376 */
#define VP_IEP2_STATE_V10_REJECT     (RKGPU_VIDEO_STATE_SIZE_V9 + 28u)   /* 1380 */
#define VP_IEP2_STATE_V10_FAULT      (RKGPU_VIDEO_STATE_SIZE_V9 + 32u)   /* 1384 */
#define VP_IEP2_STATE_V10_NODE       (RKGPU_VIDEO_STATE_SIZE_V9 + 40u)   /* 1392 */

#ifdef RKGPU_VIDEO_STATE_SIZE_V10
/* 共享头出了第 10 版之后，本组的偏移表要跟它逐字节一致；不一致时编译期就报。 */
RKGPU_W_STATIC_ASSERT(RKGPU_VIDEO_STATE_SIZE_V10 == VP_IEP2_STATE_V10_SIZE,
                      "VIDEO_STATE version 10 size changed; update vdecprobe_iep2.h");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_video_state, IepStart) == VP_IEP2_STATE_V10_START &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepReset) == VP_IEP2_STATE_V10_RESET &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepReject) == VP_IEP2_STATE_V10_REJECT &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepFault) == VP_IEP2_STATE_V10_FAULT &&
                      RKGPU_W_OFFSETOF(rkgpu_video_state, IepNode) == VP_IEP2_STATE_V10_NODE,
                      "VIDEO_STATE version 10 IEP2 segment offsets changed; update vdecprobe_iep2.h");
#endif

#ifndef VDECPROBE_IEP2_PURE
/* ============================================================================================================
 * 设备部分：-iep2、-iep2reject 与 -iep2fault 三组（只在 vdecprobe.c 里编入）
 * ============================================================================================================ */

/* 按名字找节点时的节点序上限：与 vdecprobe_rga3.h 的 VP_RGA3_NODE_SCAN_MAX 同一量级（节点上限随主引擎数，
   取 16 留余量）。 */
#define VP_IEP2_NODE_SCAN_MAX 16u

/* 系统已把设备置为出错（ntstatus.h 的 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE）；置位后这个上下文
   不再提交。 */
#define VP_IEP2_NT_GPU_EXCEPTION ((NTSTATUS)0xC01E0200L)

/* 复位是异步的：栅栏到点（作业按故障或超时上报）时复位工作项可能还没把 Reset 计上。栅栏之后按这个
   间隔轮询 VIDEO_STATE 的 IEP2 段。 */
#define VP_IEP2_FAULT_POLL_MS  20u
#define VP_IEP2_FAULT_WAIT_MS  2000u

/* IEP2 段的计数（-iep2reject 与 -iep2fault 的判据输入）。 */
typedef struct {
  uint32_t Submit;
  uint32_t Start;
  uint32_t Done;
  uint32_t Reset;
  uint32_t Reject;
  uint32_t Fault;
  uint32_t Node;
} VP_IEP2_COUNTS;

static int g_iep2Skip;                           /* 本组的 SKIP 行数；main 的 RESULT 行带它 */

static int VpIep2CloseApp (APP *A);              /* 先给出原型：OpenApp 的失败路径要收尾 */

/* vdecprobe_fault.h 定义（vdecprobe.c 先包含本头、后包含它），-iep2fault 用它取没有映射的地址。 */
static int
VpFindUnmapped (APP *A, uint64_t MinAddress, uint64_t *Bad, uint32_t *Flags, uint32_t *Levels);

/* 一行 SKIP：不计 pass、不计 fail（与 -rga3 三组同一口径）。 */
static void
VpIep2SkipLine (const char *Text)
{
  printf("SKIP %s\n", Text);
  g_iep2Skip++;
}

/* 一项的结论行：ITEM <名>: PASS|FAIL <原因>。计数与 Test 相同（main 的 RESULT 行汇总）。 */
static void
VpIep2Item (const char *Name, int Ok, const char *Why)
{
  if (Ok != 0) {
    printf("ITEM %s: PASS\n", Name);
    g_pass++;
    return;
  }
  printf("ITEM %s: FAIL%s%s\n", Name, ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
         ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
  g_fail++;
}

/* 一个上下文：输入、两块输出（顶场、底场）、运动检测、运动向量、ROI 六块分配，这个上下文自己的监视
   栅栏、下一个用户序号与准备好的写表。顶场是 0，底场是 1。 */
typedef struct {
  VPD_BLOCK        In;
  VPD_BLOCK        Out[2];
  VPD_BLOCK        Md;
  VPD_BLOCK        Mv;
  VPD_BLOCK        Roi;
  D3DKMT_HANDLE    hFence;
  volatile UINT64 *FenceCpu;
  UINT64           FenceValue;
  UINT64           UserSeq;
  RKG_VID_SUB_ENC_PRIV Sp;
  uint32_t         Table[VP_IEP2_REG_COUNT];
  uint32_t         Mode;
} VP_IEP2_CTX;

/* 收尾一份 APP：命令缓冲、上下文、设备、适配器，次序与 main 相同。 */
static int
VpIep2CloseApp (APP *A)
{
  D3DKMT_DESTROYCONTEXT Dc;
  D3DKMT_DESTROYDEVICE  Dd;
  D3DKMT_CLOSEADAPTER   Ca;
  int                   Had = (A->hAdapter != 0) ? 1 : 0;

  CmdTeardown(A);
  if (A->hContext != 0) {
    memset(&Dc, 0, sizeof(Dc));
    Dc.hContext = A->hContext;
    (void)D3DKMTDestroyContext(&Dc);
    A->hContext = 0;
  }
  if (A->hDevice != 0) {
    memset(&Dd, 0, sizeof(Dd));
    Dd.hDevice = A->hDevice;
    (void)D3DKMTDestroyDevice(&Dd);
    A->hDevice = 0;
  }
  if (A->hAdapter != 0) {
    memset(&Ca, 0, sizeof(Ca));
    Ca.hAdapter = A->hAdapter;
    (void)D3DKMTCloseAdapter(&Ca);
    A->hAdapter = 0;
  }
  return Had;
}

/* 节点上的单元 8 上下文：私有数据 RKG_VID_CTX_PRIV 的 Unit 写 RKG_VID_SUB_UNIT_IEP2，其余照
   vdecprobe_kmt.h 的 CreateVideoContext（EngineAffinity 先 1、回 0xC000000D 时换 0）。 */
static NTSTATUS
VpIep2CtxCreate (APP *A, UINT NodeOrdinal)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1;

  memset(&Cp, 0, sizeof(Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = RKG_VID_SUB_UNIT_IEP2;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset(&Cc, 0, sizeof(Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = NodeOrdinal;
    Cc.EngineAffinity = Aff;
    Cc.Flags.Value = 0;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof(Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual(&Cc);
    if ((Nt == (NTSTATUS)0xC000000DL) && (Aff == 1)) {
      Aff = 0;
      continue;
    }
    break;
  }
  A->hContext = Cc.hContext;
  return Nt;
}

/* 打开一份 APP：适配器（-Luid 或枚举选本驱动的）、设备、指定节点上的单元 8 上下文与命令缓冲。任何
   一步失败时把已打开的收尾（VpIep2CloseApp）并返回 0，原因写进 Why（进 ITEM 行）。 */
static int
VpIep2OpenApp (APP *A, const char *LuidArg, DWORD TimeoutMs, UINT NodeOrdinal, char *Why, size_t Cap)
{
  D3DKMT_CREATEDEVICE Cd;
  NTSTATUS            Nt;

  memset(A, 0, sizeof(*A));
  A->TimeoutMs = TimeoutMs;
  if (OpenAdapter(A, LuidArg) == 0) {
    snprintf(Why, Cap, "no adapter of this driver could be opened (see the INFO lines above)");
    return 0;
  }
  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = A->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if ((Nt != 0) || (Cd.hDevice == 0)) {
    snprintf(Why, Cap, "D3DKMTCreateDevice returned %s", NtStr(Nt));
    VpIep2CloseApp(A);
    return 0;
  }
  A->hDevice = Cd.hDevice;
  Nt = VpIep2CtxCreate(A, NodeOrdinal);
  if ((Nt != 0) || (A->hContext == 0)) {
    snprintf(Why, Cap, "D3DKMTCreateContextVirtual(node %u, unit %u) returned %s%s", (unsigned)NodeOrdinal,
             (unsigned)RKG_VID_SUB_UNIT_IEP2, NtStr(Nt),
             (Nt == 0) ? " (the driver returned no context)" : "");
    VpIep2CloseApp(A);
    return 0;
  }
  if (CmdSetup(A) == 0) {
    snprintf(Why, Cap, "the 64 KiB command buffer could not be created, mapped or locked (see the INFO lines above)");
    VpIep2CloseApp(A);
    return 0;
  }
  return 1;
}

/* 上下文自己的监视栅栏（作业完成由视频上下文信号到下一个值，与解码探针同法）。 */
static int
VpIep2FenceCreate (APP *A, VP_IEP2_CTX *C)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  NTSTATUS                            Nt;

  memset(&Cf, 0, sizeof(Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;                      /* GPU 可访问：视频上下文信号它 */
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2(&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info("iep2: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p",
         NtStr(Nt), (unsigned)Cf.hSyncObject, (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    return 0;
  }
  C->hFence = Cf.hSyncObject;
  C->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  return 1;
}

/* 一个上下文的六块分配、图样、清零、填充与写表。Mode 是去隔行的模式，InBytes 是输入块的分配长度
   （正常项带一页越界余量，edge 项只请求帧长、由分配按页取整成 8192）；Tag 写进失败时的 INFO 行。两块输出各按页取整、各给
   一个真实地址：i1o1t 只配顶场的输出地址，判据只看顶场，底场留着哨兵。 */
static int
VpIep2CtxSetup (APP *A, VP_IEP2_CTX *C, uint32_t Mode, uint32_t InBytes, uint64_t MinAddress, const char *Tag)
{
  uint32_t Addr[VP_IEP2_ADDR_COUNT];
  uint64_t InVa;

  memset(C, 0, sizeof(*C));
  C->Mode = Mode;
  if (VpIep2FenceCreate(A, C) == 0) {
    Info("%s: the monitored fence could not be created (see the INFO line above)", Tag);
    return 0;
  }
  if ((VpdBlockCreate(A, InBytes, MinAddress, VPD_LABEL_SURFACE, &C->In, "iep2 in") == 0) ||
      (VpdBlockCreate(A, VP_IEP2_OUT_BYTES, MinAddress, VPD_LABEL_SURFACE, &C->Out[0], "iep2 out top") == 0) ||
      (VpdBlockCreate(A, VP_IEP2_OUT_BYTES, MinAddress, VPD_LABEL_SURFACE, &C->Out[1], "iep2 out bottom") == 0) ||
      (VpdBlockCreate(A, VP_IEP2_MD_BYTES, MinAddress, VPD_LABEL_SURFACE, &C->Md, "iep2 md") == 0) ||
      (VpdBlockCreate(A, VP_IEP2_MV_BYTES, MinAddress, VPD_LABEL_SURFACE, &C->Mv, "iep2 mv") == 0) ||
      (VpdBlockCreate(A, VP_IEP2_ROI_BYTES, MinAddress, VPD_LABEL_SURFACE, &C->Roi, "iep2 roi") == 0)) {
    Info("%s: one of the six blocks could not be created (see the INFO lines above)", Tag);
    return 0;
  }

  /* 输入：Y 与 UV 两种图样。两种输入都填满数据区（GuardOffset，即请求长度按页取整），因此缓冲里的
     每个字节都是确定的：正常项的请求长度已含一页越界余量，edge 项只请求帧长，数据区是帧按页取整的
     8192，6144～8191 也填成同一图样。 */
  if (Mode == VP_IEP2_MODE_BYPASS) {
    memset(C->In.Cpu, 0x00, (size_t)C->In.GuardOffset);
    VpIep2FillPattern((uint8_t *)C->In.Cpu, VP_IEP2_W, VP_IEP2_H, VP_IEP2_STRIDE);
  } else {
    VpIep2FillUniform((uint8_t *)C->In.Cpu, (uint32_t)C->In.GuardOffset);
  }
  /* 两块输出填哨兵；运动检测、运动向量与 ROI 清零（md_pre_en 会读上一帧的梯度）。 */
  memset(C->Out[0].Cpu, (int)VP_IEP2_FILL_BYTE, (size_t)C->Out[0].Bytes);
  memset(C->Out[1].Cpu, (int)VP_IEP2_FILL_BYTE, (size_t)C->Out[1].Bytes);
  memset(C->Md.Cpu, 0x00, (size_t)C->Md.Bytes);
  memset(C->Mv.Cpu, 0x00, (size_t)C->Mv.Bytes);
  memset(C->Roi.Cpu, 0x00, (size_t)C->Roi.Bytes);

  InVa = C->In.Gpu;
  Addr[VP_IEP2_A_SRC_CURY]  = (uint32_t)InVa;
  Addr[VP_IEP2_A_SRC_NXTY]  = (uint32_t)InVa;
  Addr[VP_IEP2_A_SRC_PREY]  = (uint32_t)InVa;
  Addr[VP_IEP2_A_SRC_CURUV] = (uint32_t)(InVa + VP_IEP2_Y_BYTES);
  Addr[VP_IEP2_A_SRC_NXTUV] = (uint32_t)(InVa + VP_IEP2_Y_BYTES);
  Addr[VP_IEP2_A_SRC_PREUV] = (uint32_t)(InVa + VP_IEP2_Y_BYTES);
  /* V 平面照 MPP 的公式填 Y + Y 平面 × 5/4；YUV420 不读它，落在输入缓冲之内即可。 */
  Addr[VP_IEP2_A_SRC_CURV]  = (uint32_t)(InVa + VP_IEP2_Y_BYTES + (VP_IEP2_Y_BYTES / 4u));
  Addr[VP_IEP2_A_SRC_NXTV]  = Addr[VP_IEP2_A_SRC_CURV];
  Addr[VP_IEP2_A_SRC_PREV]  = Addr[VP_IEP2_A_SRC_CURV];
  Addr[VP_IEP2_A_SRC_MD]    = (uint32_t)C->Md.Gpu;
  Addr[VP_IEP2_A_SRC_MV]    = (uint32_t)C->Mv.Gpu;
  Addr[VP_IEP2_A_ROI]       = (uint32_t)C->Roi.Gpu;      /* roi_en=0，但给一块全零缓冲（厂商同一做法） */
  Addr[VP_IEP2_A_DST_TOPY]  = (uint32_t)C->Out[0].Gpu;
  Addr[VP_IEP2_A_DST_BOTY]  = (uint32_t)C->Out[1].Gpu;
  Addr[VP_IEP2_A_DST_TOPC]  = (uint32_t)(C->Out[0].Gpu + VP_IEP2_Y_BYTES);
  Addr[VP_IEP2_A_DST_BOTC]  = (uint32_t)(C->Out[1].Gpu + VP_IEP2_Y_BYTES);
  Addr[VP_IEP2_A_DST_MD]    = (uint32_t)C->Md.Gpu;
  Addr[VP_IEP2_A_DST_MV]    = (uint32_t)C->Mv.Gpu;

  if (VpIep2Table(Mode, VP_IEP2_W, VP_IEP2_H, Addr, C->Table) == 0) {
    Info("%s: VpIep2Table(mode %u, %ux%u) refused the parameters", Tag, (unsigned)Mode, (unsigned)VP_IEP2_W,
         (unsigned)VP_IEP2_H);
    return 0;
  }
  C->UserSeq = 0u;
  VpIep2PrivInit(&C->Sp, C->Table, C->UserSeq);
  Info("%s: in va=0x%llX (%u bytes, one 0xA5 guard page behind), top out va=0x%llX, bottom out va=0x%llX, "
       "md va=0x%llX, mv va=0x%llX, roi va=0x%llX; mode %u, entries=%u", Tag,
       (unsigned long long)C->In.Gpu, (unsigned)InBytes, (unsigned long long)C->Out[0].Gpu,
       (unsigned long long)C->Out[1].Gpu, (unsigned long long)C->Md.Gpu, (unsigned long long)C->Mv.Gpu,
       (unsigned long long)C->Roi.Gpu, (unsigned)Mode, (unsigned)C->Sp.Table.Count);
  return 1;
}

/* 一个上下文的收尾：六块分配与监视栅栏。 */
static void
VpIep2CtxDown (APP *A, VP_IEP2_CTX *C)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;

  VpdBlockDestroy(A, &C->In);
  VpdBlockDestroy(A, &C->Out[0]);
  VpdBlockDestroy(A, &C->Out[1]);
  VpdBlockDestroy(A, &C->Md);
  VpdBlockDestroy(A, &C->Mv);
  VpdBlockDestroy(A, &C->Roi);
  if (C->hFence != 0) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = C->hFence;
    (void)D3DKMTDestroySynchronizationObject(&Ds);
    C->hFence = 0;
    C->FenceCpu = NULL;
  }
}

/* 提交一张写表并把监视栅栏信号到下一个值。Sp 通常是 C->Sp（准备好的那张表）；-iep2reject 与
   -iep2fault 传以它为底改出来的坏表与肇事表。返回 1 = 提交与信号都成功；0 = 至少一次失败
   （*NtOut 写提交的返回码，信号失败写 INFO 行）。 */
static int
VpIep2Send (APP *A, VP_IEP2_CTX *C, const RKG_VID_SUB_ENC_PRIV *Sp, NTSTATUS *NtOut)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  UINT                                      PrivSize = 0u;
  NTSTATUS                                  SigNt;

  C->FenceValue++;
  *NtOut = VidSubmitSized(A, Sp, (UINT)sizeof(*Sp), VP_CMD_BYTES, &PrivSize);
  if (*NtOut != 0) {
    return 0;
  }
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &C->hFence;
  Sg.MonitoredFenceValueArray = &C->FenceValue;
  SigNt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  if (SigNt != 0) {
    Info("iep2: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s",
         (unsigned long long)C->FenceValue, NtStr(SigNt));
    return 0;
  }
  return 1;
}

/* 提交一份写表并等它的栅栏。原因写进 Why：提交返回码（含系统已把设备置为出错）或栅栏未到点。
   返回 1 = 提交被受理且栅栏到点。 */
static int
VpIep2SubmitWait (APP *A, VP_IEP2_CTX *C, const RKG_VID_SUB_ENC_PRIV *Sp, char *Why, size_t Cap)
{
  NTSTATUS Nt = 0;
  DWORD    Ms = 0u;

  if (VpIep2Send(A, C, Sp, &Nt) == 0) {
    snprintf(Why, Cap, "submit returned %s%s", NtStr(Nt),
             (Nt == VP_IEP2_NT_GPU_EXCEPTION) ? " (STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE)" : "");
    return 0;
  }
  if (VpdFenceWait(A, C->hFence, C->FenceValue, &Ms) == 0) {
    snprintf(Why, Cap, "fence %llu not reached within %u ms (signal accepted, waited %lu ms)",
             (unsigned long long)C->FenceValue, (unsigned)VPD_FRAME_MS, (unsigned long)Ms);
    return 0;
  }
  return 1;
}

/* 经 Escape 0xE0C 按用户序号取该上下文的一项检测结果。返回 1 = 读到（Out 已填）；0 = 调用失败、
   信封状态非 0、出参太短或环里没有该序号（INFO 行写出原因）。 */
static int
VpIep2ResultGet (APP *A, uint64_t Seq, rkgpu_video_iep_result *Out)
{
  rkgpu_esc_video_enc_result_in In;
  uint32_t                      OutSize = 0u;
  int32_t                       St = 0;
  NTSTATUS                      Nt;

  memset(Out, 0, sizeof(*Out));
  memset(&In, 0, sizeof(In));
  In.seq = Seq;
  In.reserved = 0u;
  Nt = EscSendCtx(A, A->hContext, (uint32_t)RKGPU_ESC_VIDEO_IEP_RESULT, &In, (uint32_t)sizeof(In), Out,
                  (uint32_t)sizeof(*Out), &OutSize, &St);
  if ((Nt != 0) || (St != 0) || (OutSize < (uint32_t)sizeof(*Out))) {
    Info("iep2: Escape 0xE0C VIDEO_IEP_RESULT(seq %llu) failed: nt=%s status=0x%08lX out_size=%u (want %u); the "
         "result item cannot be read", (unsigned long long)Seq, NtStr(Nt), (unsigned long)(ULONG)St, OutSize,
         (unsigned)sizeof(*Out));
    return 0;
  }
  return 1;
}

/* 读一次 0xE08 VIDEO_STATE 到 Buf（Cap 字节）。返回 1 = Escape 成功且出参不短于版本 3 的前缀
   （*Version 是回包的版本号，*OutBytes 是回包长度）；0 = 适配器没开、Escape 失败或出参太短，此时
   *Version 为 0。驱动按请求的容量回它能给的最长版本，因此更老的共享头也能读到它的版本号。 */
static int
VpIep2StateFetch (APP *A, uint8_t *Buf, uint32_t Cap, uint32_t *Version, uint32_t *OutBytes)
{
  const rkgpu_video_state *H = (const rkgpu_video_state *)Buf;
  uint32_t                 OutSize = 0u;
  int32_t                  Status = 0;
  NTSTATUS                 Nt;

  *Version = 0u;
  *OutBytes = 0u;
  if ((A->hAdapter == 0) || (Cap < RKGPU_VIDEO_STATE_SIZE_V3)) {
    return 0;
  }
  memset(Buf, 0, Cap);
  Nt = EscSend(A, RKGPU_ESC_VIDEO_STATE, NULL, 0, Buf, Cap, &OutSize, &Status);
  if ((Nt != 0) || (Status != 0) || (OutSize < RKGPU_VIDEO_STATE_SIZE_V3)) {
    return 0;
  }
  *Version = H->Version;
  *OutBytes = OutSize;
  return 1;
}

/* 读一次 0xE08 VIDEO_STATE 第 10 版的 IEP2 段（-iep2reject 的 Reject、-iep2fault 的 Fault 与 Reset、
   以及段内的 Node）。返回 1 = 读到第 10 版（Counts 已填）；0 = 读不到（Escape 失败、出参不够长或版本
   不到 10），*Version 回读到的版本号。出参缓冲比第 10 版多留 64 字节：共享头出了更新的版本时仍能读到
   版本号与本组的 48 字节。 */
static int
VpIep2StateCounts (APP *A, uint32_t *Version, VP_IEP2_COUNTS *Counts)
{
  static uint8_t Buf[VP_IEP2_STATE_V10_SIZE + 64u];
  uint32_t       Ver = 0u;
  uint32_t       Got = 0u;
  int            Ok;

  memset(Counts, 0, sizeof(*Counts));
  *Version = 0u;
  Ok = VpIep2StateFetch(A, Buf, (uint32_t)sizeof(Buf), &Ver, &Got);
  *Version = Ver;
  if ((Ok == 0) || (Ver < 10u) || (Got < VP_IEP2_STATE_V10_SIZE)) {
    return 0;
  }
  Counts->Submit = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_SUBMIT);
  Counts->Start  = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_START);
  Counts->Done   = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_DONE);
  Counts->Reset  = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_RESET);
  Counts->Reject = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_REJECT);
  Counts->Fault  = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_FAULT);
  Counts->Node   = *(const uint32_t *)(const void *)(Buf + VP_IEP2_STATE_V10_NODE);
  return 1;
}

/* 结果项的三条判据（-iep2 的 i1o1t 与 bypass、-iep2reject 与 -iep2fault 之后的好作业都用它）：结果
   读到、判定是期望值（完成 = 1）、ReadOk 为 1、INT_STS 原值的 bit0（帧完成）为 1、用户序号对得上。
   不符时 Why 写读数。 */
static int
VpIep2ResultOk (const rkgpu_video_iep_result *Res, uint64_t WantSeq, char *Why, size_t Cap)
{
  if (Res->ReadOk != 1u) {
    snprintf(Why, Cap, "the result item of seq %llu was written with ReadOk 0 (Verdict %u, Status 0x%08X): the "
             "driver did not read the detection registers (IEP2 not running or the window not mapped)",
             (unsigned long long)WantSeq, (unsigned)Res->Verdict, (unsigned)Res->Status);
    return 0;
  }
  if (Res->Verdict != (uint32_t)RKGPU_VID_IEP_RD_DONE) {
    snprintf(Why, Cap, "the job was judged %u (want 1 = done); INT_STS 0x%08X", (unsigned)Res->Verdict,
             (unsigned)Res->Status);
    return 0;
  }
  if ((Res->Status & 0x1u) == 0u) {
    snprintf(Why, Cap, "INT_STS of the finished job reads 0x%08X; bit0 (frame done) must be 1", (unsigned)Res->Status);
    return 0;
  }
  if (Res->UserSeq != WantSeq) {
    snprintf(Why, Cap, "the result item carries user sequence %llu, want %llu", (unsigned long long)Res->UserSeq,
             (unsigned long long)WantSeq);
    return 0;
  }
  return 1;
}

/* 一个上下文的期望画面：在 Buf 里生成与输入相同的 6144 字节（两种模式都是输出顶场与输入逐字节相同；
   长度由调用方按 VP_IEP2_FRAME_BYTES 用）。 */
static void
VpIep2Expect (uint8_t *Buf, uint32_t Mode)
{
  if (Mode == VP_IEP2_MODE_BYPASS) {
    memset(Buf, 0x00, VP_IEP2_FRAME_BYTES);
    VpIep2FillPattern(Buf, VP_IEP2_W, VP_IEP2_H, VP_IEP2_STRIDE);
  } else {
    VpIep2FillUniform(Buf, VP_IEP2_FRAME_BYTES);
  }
}

/* 一项作业的完整一轮：提交 C->Sp（用户序号先加一）、等栅栏、取结果项、逐字节比对顶场、查两块输出的
   护栏。返回 1 = 全部成立；0 = 至少一条不成立，Why 写第一处（准备、提交返回码、栅栏、结果项、分类
   或护栏）。顶场的期望按 C->Mode 生成（i1o1t 与 bypass 都是输出与输入逐字节相同）。 */
static int
VpIep2RunJob (APP *A, VP_IEP2_CTX *C, char *Why, size_t Cap)
{
  static uint8_t          Expect[VP_IEP2_FRAME_BYTES];
  rkgpu_video_iep_result  Res;
  VPD_FRAME_RESULT        R;
  uint32_t                Off = 0xFFFFFFFFu;
  int                     Cmp;
  int                     GuardOk;

  memset(&R, 0, sizeof(R));
  C->UserSeq++;
  C->Sp.UserSeq = C->UserSeq;
  if (VpIep2SubmitWait(A, C, &C->Sp, Why, Cap) == 0) {
    return 0;
  }
  if (VpIep2ResultGet(A, C->UserSeq, &Res) == 0) {
    snprintf(Why, Cap, "the result item of seq %llu cannot be read (see the INFO line above)",
             (unsigned long long)C->UserSeq);
    return 0;
  }
  if (VpIep2ResultOk(&Res, C->UserSeq, Why, Cap) == 0) {
    return 0;
  }
  GuardOk = VpdGuardCheck(&C->In, "iep2 in", 0xFFFFFFFFu, &R) &
            VpdGuardCheck(&C->Out[0], "iep2 out top", 0xFFFFFFFFu, &R) &
            VpdGuardCheck(&C->Out[1], "iep2 out bottom", 0xFFFFFFFFu, &R);
  if (GuardOk == 0) {
    snprintf(Why, Cap, "a guard page changed (see the INFO line above)");
    return 0;
  }
  VpIep2Expect(Expect, C->Mode);
  Cmp = VpIep2Classify(Expect, (const uint8_t *)C->Out[0].Cpu, VP_IEP2_FRAME_BYTES, &Off);
  Info("iep2: seq %llu finished (Verdict %u, INT_STS 0x%08X); the top field reads %s", (unsigned long long)C->UserSeq,
       (unsigned)Res.Verdict, (unsigned)Res.Status, VpIep2CmpName(Cmp));
  if (Cmp != VP_IEP2_CMP_OK) {
    if (Cmp == VP_IEP2_CMP_OTHER) {
      snprintf(Why, Cap, "%s: the top field differs from the input at offset %u (want 0x%02X, read 0x%02X)",
               VpIep2CmpName(Cmp), (unsigned)Off, (unsigned)Expect[Off], (unsigned)((const uint8_t *)C->Out[0].Cpu)[Off]);
    } else {
      snprintf(Why, Cap, "%s: the top field is still all 0x%02X (the job wrote nothing)", VpIep2CmpName(Cmp),
               (unsigned)VP_IEP2_FILL_BYTE);
    }
    return 0;
  }
  return 1;
}

/* 按名字找 "IEP2" 节点：A 上从节点序 1 起逐个查元数据，记下名字为 "IEP2" 的第一个与它的引擎类型。
   找到之前把已读到的节点列进 List（找不到时调用方写进 SKIP 行）。返回 1 = 找到（*OrdOut、*EngOut
   已填）；0 = 没有这个名字的节点或适配器没开。 */
static int
VpIep2FindNode (APP *A, UINT *OrdOut, UINT *EngOut, char *List, size_t ListCap)
{
  char   Name[64];
  UINT   Ord;
  UINT   Eng;
  size_t Len = 0u;

  *OrdOut = 0u;
  *EngOut = 0u;
  if ((List != NULL) && (ListCap != 0u)) {
    List[0] = '\0';
  }
  for (Ord = 1u; Ord < VP_IEP2_NODE_SCAN_MAX; Ord++) {
    int N;

    if (QueryNode(A, Ord, Name, sizeof(Name), &Eng) == 0) {
      break;
    }
    if (strcmp(Name, RKG_VID_NODE_NAME_STR_IEP2) == 0) {
      *OrdOut = Ord;
      *EngOut = Eng;
      return 1;
    }
    if ((List != NULL) && (ListCap != 0u)) {
      N = snprintf(List + Len, ListCap - Len, "%snode %u \"%s\" type %u", (Len != 0u) ? ", " : "",
                   (unsigned)Ord, Name, (unsigned)Eng);
      Len += (N > 0) ? (size_t)N : 0u;
    }
  }
  return 0;
}

/* 三个 -iep2* 组共用的开头：打开适配器、按名字找 "IEP2" 节点并核对引擎类型，再按完整的次序
   （设备、单元 8 的上下文、命令缓冲）重开。返回 1 = A 已是完整的一份 APP，*NodeOrd 回找到的节点序；
   0 = 整组到此结束（SKIP 行或 ITEM 失败行已写出，原因在 Why），调用方收尾并返回。Group 是组名
   （SKIP 行与 ITEM 名的前缀）。 */
static int
VpIep2GroupOpen (APP *A, const char *LuidArg, DWORD TimeoutMs, const char *Group, UINT *NodeOrd, char *Why,
                 size_t Cap)
{
  char Skip[512];
  char List[512];
  char Item[64];
  UINT Ord = 0u;
  UINT Eng = 0u;

  memset(A, 0, sizeof(*A));
  A->TimeoutMs = TimeoutMs;
  *NodeOrd = 0u;
  snprintf(Item, sizeof(Item), "%s node", Group);

  /* 适配器：没有本驱动的适配器时整组跳过（开发板判据第 1 步与电脑上的运行都落在这里）。 */
  if (OpenAdapter(A, LuidArg) == 0) {
    snprintf(Skip, sizeof(Skip), "%s: no adapter of this driver was found (install the driver package)", Group);
    VpIep2SkipLine(Skip);
    return 0;
  }

  /* 按名字找节点；找不到时把沿途读到的节点列进 SKIP 行。 */
  if (VpIep2FindNode(A, &Ord, &Eng, List, sizeof(List)) == 0) {
    snprintf(Skip, sizeof(Skip), "%s: no node named IEP2 (nodes: %s)", Group,
             (List[0] != '\0') ? List : "none after node 0");
    VpIep2SkipLine(Skip);
    VpIep2CloseApp(A);
    return 0;
  }
  *NodeOrd = Ord;
  Info("iep2: node %u is named \"%s\" with engine type %u (want %u = DXGK_ENGINE_TYPE_VIDEO_PROCESSING)",
       (unsigned)Ord, RKG_VID_NODE_NAME_STR_IEP2, (unsigned)Eng, (unsigned)DXGK_ENGINE_TYPE_VIDEO_PROCESSING);
  if (Eng != (UINT)DXGK_ENGINE_TYPE_VIDEO_PROCESSING) {
    snprintf(Why, Cap, "node %u is named IEP2 but its engine type is %u, want %u (VIDEO_PROCESSING)",
             (unsigned)Ord, (unsigned)Eng, (unsigned)DXGK_ENGINE_TYPE_VIDEO_PROCESSING);
    VpIep2Item(Item, 0, Why);
    VpIep2CloseApp(A);
    return 0;
  }
  /* 找节点的这一次打开只用了适配器：先收尾，再按完整的次序（设备、上下文、命令缓冲）重开。 */
  VpIep2CloseApp(A);
  if (VpIep2OpenApp(A, LuidArg, TimeoutMs, Ord, Why, Cap) == 0) {
    VpIep2Item(Item, 0, Why);
    VpIep2CloseApp(A);
    return 0;
  }
  return 1;
}

/* 三个 -iep2* 组共用的预留区读数：MinAddress 回分配的下界（预留区之后，照解码探针的同一规则）。
   返回 1 = 读到（ResvStart、ResvSize 已填）；0 = 0xE02 读不到，ITEM 名 Item 的失败行已写出（管理级
   的原因在行里），调用方收尾并返回。 */
static int
VpIep2Reservation (APP *A, uint64_t *ResvStart, uint64_t *ResvSize, uint64_t *MinAddress, const char *Item)
{
  if (VpdReservation(A, ResvStart, ResvSize) == 0) {
    VpIep2Item(Item, 0, "the reservation cannot be read (Escape 0xE02 is admin-level, run this elevated)");
    return 0;
  }
  *MinAddress = ((*ResvSize != 0u) && (*ResvStart + *ResvSize > VPD_LOW_ADDRESS)) ? (*ResvStart + *ResvSize)
                                                                                : VPD_LOW_ADDRESS;
  return 1;
}

/* -iep2 组：四项（i1o1t、bypass、result、edge），单独运行（main 保证），不依赖节点 1 的前提。返回本组
   的 SKIP 行数供 RESULT 行。
   - i1o1t：均匀灰的输入，判顶场的 Y 与 UV 每个字节分别等于 0x5A 与 0x80（就是输入本身），结果项判定
     完成、ReadOk 1、INT_STS 的 bit0 为 1。
   - bypass：按住标生成的输入与 DIL_CONFIG0 的模式 8（不做去隔行运算），判顶场与输入逐字节相同；
     不同时写分类与第一个不同的偏移，这一项失败不影响 i1o1t 的结论。
   - result：连续提交 3 个 i1o1t 作业不等完成，再依次按 3 个用户序号取结果项，都判定完成、ReadOk 1、
     用户序号对得上（证明每上下文的 16 项结果环按序号取）。
   - edge：输入只请求帧长 6144 字节、不另留余量（数据区按页取整成 8192），记下作业的结果（完成、页错误或超时）与 VIDEO_STATE
     里 IepFault 的增量；这是记录项，不判通过与否（分配端是否要补一页由前端决定）。 */
static int
VpRunIep2 (const char *LuidArg, DWORD TimeoutMs)
{
  static APP A0;
  VP_IEP2_CTX C;
  char       Why[512];
  UINT       Iep2Ord = 0u;
  uint64_t   ResvStart = 0u;
  uint64_t   ResvSize = 0u;
  uint64_t   MinAddress = 0u;
  uint32_t   Ver = 0u;
  VP_IEP2_COUNTS Counts;
  uint64_t   Seq[3];
  UINT       K;
  int        Ok;
  int        HaveState;

  memset(&A0, 0, sizeof(A0));
  memset(&C, 0, sizeof(C));
  memset(&Counts, 0, sizeof(Counts));

  if (VpIep2GroupOpen(&A0, LuidArg, TimeoutMs, "iep2", &Iep2Ord, Why, sizeof(Why)) == 0) {
    return g_iep2Skip;
  }
  if (VpIep2Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "iep2 i1o1t") == 0) {
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }
  HaveState = VpIep2StateCounts(&A0, &Ver, &Counts);
  if (HaveState != 0) {
    Info("iep2: node %u, unit %u context 0x%X; VIDEO_STATE version %u: IepStart %u, IepDone %u, IepReject %u, "
         "IepFault %u, IepNode %u", (unsigned)Iep2Ord, (unsigned)RKG_VID_SUB_UNIT_IEP2, (unsigned)A0.hContext,
         (unsigned)Ver, (unsigned)Counts.Start, (unsigned)Counts.Done, (unsigned)Counts.Reject, (unsigned)Counts.Fault,
         (unsigned)Counts.Node);
  } else {
    Info("iep2: VIDEO_STATE version %u has no readable IEP2 segment; the group judges the result items and the top "
         "field only", (unsigned)Ver);
  }

  /* i1o1t 项：均匀灰的输入与模式 5。 */
  Ok = 1;
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_I1O1T, VP_IEP2_IN_BYTES, MinAddress, "iep2 i1o1t") == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "the context could not be prepared (see the INFO lines above)");
  } else {
    Ok = VpIep2RunJob(&A0, &C, Why, sizeof(Why));
  }
  VpIep2CtxDown(&A0, &C);
  VpIep2Item("iep2 i1o1t 64x64", Ok, Why);

  /* bypass 项：换图样与模式，其余不变（新上下文，输出缓冲重新填哨兵）。 */
  Ok = 1;
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_BYPASS, VP_IEP2_IN_BYTES, MinAddress, "iep2 bypass") == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "the context could not be prepared (see the INFO lines above)");
  } else {
    Ok = VpIep2RunJob(&A0, &C, Why, sizeof(Why));
  }
  VpIep2CtxDown(&A0, &C);
  VpIep2Item("iep2 bypass 64x64", Ok, Why);

  /* result 项：连续三个 i1o1t 作业不等完成，等最后一个栅栏之后按三个用户序号取结果项。 */
  Ok = 1;
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_I1O1T, VP_IEP2_IN_BYTES, MinAddress, "iep2 result") == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "the context could not be prepared (see the INFO lines above)");
  } else {
    for (K = 0u; K < 3u; K++) {
      NTSTATUS Nt = 0;

      C.UserSeq++;
      C.Sp.UserSeq = C.UserSeq;
      Seq[K] = C.UserSeq;
      if (VpIep2Send(&A0, &C, &C.Sp, &Nt) == 0) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "the submission of seq %llu returned %s", (unsigned long long)Seq[K], NtStr(Nt));
        break;
      }
    }
    if (Ok != 0) {
      DWORD Ms = 0u;

      if (VpdFenceWait(&A0, C.hFence, C.FenceValue, &Ms) == 0) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "the fence of the third job (%llu) not reached within %u ms",
                 (unsigned long long)C.FenceValue, (unsigned)VPD_FRAME_MS);
      }
    }
    for (K = 0u; (Ok != 0) && (K < 3u); K++) {
      rkgpu_video_iep_result Res;

      if (VpIep2ResultGet(&A0, Seq[K], &Res) == 0) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "the result item of seq %llu cannot be read (see the INFO line above)",
                 (unsigned long long)Seq[K]);
        break;
      }
      Ok = VpIep2ResultOk(&Res, Seq[K], Why, sizeof(Why));
      if (Ok != 0) {
        Info("iep2 result: seq %llu finished (Verdict %u, INT_STS 0x%08X)", (unsigned long long)Seq[K],
             (unsigned)Res.Verdict, (unsigned)Res.Status);
      }
    }
  }
  VpIep2CtxDown(&A0, &C);
  VpIep2Item("iep2 result 3 jobs", Ok, Why);

  /* edge 项：记录项。输入只请求帧长、不另留余量（数据区按页取整成 8192，6144～8191 也填成同一图样），
     提交之后记下结果与 IepFault 的增量。
     探针的分配总是在数据区之后跟一页已映射的护栏页，因此"源缓冲末尾紧贴未映射页"这一情形在探针里
     构造不出来：读越界落在护栏页上而不出错。读数写进测试文档。 */
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_I1O1T, VP_IEP2_EDGE_IN_BYTES, MinAddress, "iep2 edge") == 0) {
    Info("iep2 edge: the context could not be prepared (see the INFO lines above)");
  } else {
    VP_IEP2_COUNTS         Before;
    VP_IEP2_COUNTS         After;
    rkgpu_video_iep_result Res;
    uint32_t               VerE = 0u;
    NTSTATUS               Nt = 0;
    DWORD                  Ms = 0u;
    int                    HaveB;
    int                    HaveA;
    int                    Fence;

    memset(&Before, 0, sizeof(Before));
    memset(&After, 0, sizeof(After));
    HaveB = VpIep2StateCounts(&A0, &VerE, &Before);
    C.UserSeq++;
    C.Sp.UserSeq = C.UserSeq;
    Fence = VpIep2Send(&A0, &C, &C.Sp, &Nt);
    if (Fence != 0) {
      Fence = VpdFenceWait(&A0, C.hFence, C.FenceValue, &Ms);
    }
    memset(&Res, 0, sizeof(Res));
    if (Fence != 0) {
      (void)VpIep2ResultGet(&A0, C.UserSeq, &Res);
    }
    HaveA = VpIep2StateCounts(&A0, &VerE, &After);
    Info("iep2 edge: frame %u bytes in a %u-byte data area (the page rounding, no extra margin), fence %s after "
         "%lu ms, submit nt=%s, Verdict %u, ReadOk %u, INT_STS 0x%08X, IepFault %s",
         (unsigned)VP_IEP2_FRAME_BYTES, (unsigned)C.In.GuardOffset, (Fence != 0) ? "reached" : "not reached",
         (unsigned long)Ms, NtStr(Nt),
         (unsigned)Res.Verdict, (unsigned)Res.ReadOk, (unsigned)Res.Status,
         ((HaveB != 0) && (HaveA != 0))
             ? ((After.Fault != Before.Fault) ? "rose by 1 (a page fault was reported)" : "stayed (no page fault)")
             : "cannot be read");
    if ((HaveB != 0) && (HaveA != 0)) {
      Info("iep2 edge: VIDEO_STATE version %u: IepStart %u->%u, IepDone %u->%u, IepFault %u->%u, IepReset %u->%u",
           (unsigned)VerE, (unsigned)Before.Start, (unsigned)After.Start, (unsigned)Before.Done, (unsigned)After.Done,
           (unsigned)Before.Fault, (unsigned)After.Fault, (unsigned)Before.Reset, (unsigned)After.Reset);
    }
    Info("iep2 edge: every allocation of this probe carries one mapped 0xA5 guard page behind its data area, so a "
         "read past the end of the source lands on that page and no fault is raised; the exact overrun of I1O1T "
         "cannot be observed here (the front end decides how much margin to allocate)");
  }
  VpIep2CtxDown(&A0, &C);

  VpIep2CloseApp(&A0);
  return g_iep2Skip;
}

/* ---- -iep2reject：单元 8 校验的四张坏表 ------------------------------------------------------------------------ */

/* 四种坏表的 ITEM 名，下标与 VpIep2BadBuild 的 Kind 相同。 */
static const char *const k_vpIep2BadItem[VP_IEP2_BAD_COUNT] = {
  "iep2reject drop-17c",     /* FORMAT，字段 entry.cfg_regs */
  "iep2reject reset-bit21",  /* FORMAT，字段 entry.config0_reset */
  "iep2reject fmt-0x601",    /* FORMAT（头的格式号） */
  "iep2reject iova-resv"     /* IOVA_RESV（0x060 落进本进程的预留区） */
};

/* 一张坏表加一张好表：坏表必须被拒——提交返回 SUCCESS、完成栅栏照常推进、顶场没有写出、VIDEO_STATE
   第 10 版的 IepReject 加一；随后同一上下文再提交一张好表，顶场逐字节比对仍 PASS。C 的六块与好表
   （C->Sp）已在 VpIep2CtxSetup 备好。返回 1 = 全部成立；0 = 有不符，Why 写第一处（坏表与好表两步各带
   读数）。 */
static int
VpIep2RunRejectCase (APP *A, VP_IEP2_CTX *C, const RKG_VID_SUB_ENC_PRIV *Bad, char *Why, size_t Cap)
{
  VP_IEP2_COUNTS Before;
  VP_IEP2_COUNTS After;
  char           Why2[256];
  uint32_t       VerB = 0u;
  uint32_t       VerA = 0u;
  int            HaveB;
  int            HaveA;

  /* 坏表的一步：顶场重新填哨兵，之后它必须仍是哨兵（表被拒，作业没有跑）。 */
  memset(C->Out[0].Cpu, (int)VP_IEP2_FILL_BYTE, (size_t)C->Out[0].Bytes);
  HaveB = VpIep2StateCounts(A, &VerB, &Before);
  Why2[0] = '\0';
  if (VpIep2SubmitWait(A, C, Bad, Why2, sizeof(Why2)) == 0) {
    snprintf(Why, Cap, "the bad table's submission failed: %s (a refused submission must return STATUS_SUCCESS and "
             "advance the fence)", Why2);
    return 0;
  }
  {
    const uint8_t *P = (const uint8_t *)C->Out[0].Cpu;
    uint32_t       I;

    for (I = 0u; I < VP_IEP2_FRAME_BYTES; I++) {
      if (P[I] != VP_IEP2_FILL_BYTE) {
        snprintf(Why, Cap, "the top field changed at offset %u (read 0x%02X) although the table must be refused",
                 (unsigned)I, (unsigned)P[I]);
        return 0;
      }
    }
  }
  HaveA = VpIep2StateCounts(A, &VerA, &After);
  if ((HaveB == 0) || (HaveA == 0)) {
    snprintf(Why, Cap, "VIDEO_STATE version %u before / %u after has no readable IEP2 segment; the reject counter "
             "cannot be judged", (unsigned)VerB, (unsigned)VerA);
    return 0;
  }
  if ((After.Reject - Before.Reject) != 1u) {
    snprintf(Why, Cap, "IepReject went %u->%u; a refused table must add exactly 1", (unsigned)Before.Reject,
             (unsigned)After.Reject);
    return 0;
  }

  /* 好表的一步：提交之后顶场逐字节比对仍相同。 */
  Why2[0] = '\0';
  if (VpIep2RunJob(A, C, Why2, sizeof(Why2)) == 0) {
    snprintf(Why, Cap, "the good table after the refused one does not pass: %s", Why2);
    return 0;
  }
  return 1;
}

/* -iep2reject 组：单独运行（main 保证），照 -iep2 的先例自带适配器、设备、单元 8 的上下文与命令缓冲。
   判据是"提交被拒"（栅栏照常推进、IepReject 每项加一）；内核日志的条目级拒绝行（字段名 entry.cfg_regs、
   entry.config0_reset）另在板上核对，本组不读日志。返回本组的 SKIP 行数供 RESULT 行。 */
static int
VpRunIep2Reject (const char *LuidArg, DWORD TimeoutMs)
{
  static APP       A0;
  VP_IEP2_CTX      C;
  RKG_VID_SUB_ENC_PRIV Bad;
  char             Why[512];
  UINT             Iep2Ord = 0u;
  uint32_t         Ver = 0u;
  uint32_t         ResvVa = VP_IEP2_BAD_NO_RESV;
  uint64_t         ResvStart = 0u;
  uint64_t         ResvSize = 0u;
  uint64_t         MinAddress = 0u;
  uint32_t         K;
  VP_IEP2_COUNTS   Start;
  int              HaveState;

  memset(&A0, 0, sizeof(A0));
  memset(&C, 0, sizeof(C));
  memset(&Bad, 0, sizeof(Bad));
  memset(&Start, 0, sizeof(Start));

  if (VpIep2GroupOpen(&A0, LuidArg, TimeoutMs, "iep2reject", &Iep2Ord, Why, sizeof(Why)) == 0) {
    return g_iep2Skip;
  }
  if (VpIep2Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "iep2reject prepare") == 0) {
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }
  if (ResvSize != 0u) {
    ResvVa = (uint32_t)(ResvStart + ResvSize / 2u);   /* 预留区中段 */
  }

  /* 第 10 版的可读性：读不到时四张坏表的判据都不成立（提交返回码与栅栏对拒绝与接受不分），不发坏表，
     整组结束。 */
  HaveState = VpIep2StateCounts(&A0, &Ver, &Start);
  if (HaveState == 0) {
    snprintf(Why, sizeof(Why), "VIDEO_STATE has no readable IEP2 segment (version %u); the reject counter cannot be "
             "judged", (unsigned)Ver);
    VpIep2Item("iep2reject state", 0, Why);
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }

  Info("iep2reject: node %u, unit %u context 0x%X; reservation [%llX, %llX), iova-resv uses 0x%X; VIDEO_STATE "
       "version %u: IepReject %u", (unsigned)Iep2Ord, (unsigned)RKG_VID_SUB_UNIT_IEP2, (unsigned)A0.hContext,
       (unsigned long long)ResvStart, (unsigned long long)(ResvStart + ResvSize), (unsigned)ResvVa, (unsigned)Ver,
       (unsigned)Start.Reject);
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_I1O1T, VP_IEP2_IN_BYTES, MinAddress, "iep2reject good") == 0) {
    VpIep2Item("iep2reject prepare", 0, "the context could not be prepared (see the INFO lines above)");
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }

  for (K = 0u; K < VP_IEP2_BAD_COUNT; K++) {
    if ((K == VP_IEP2_BAD_IOVA_RESV) && (ResvSize == 0u)) {
      VpIep2SkipLine("iep2reject iova-resv: the process has no kernel reservation (ResvSize = 0); the rule cannot be "
                     "observed");
      continue;
    }
    Why[0] = '\0';
    if ((VpIep2BadBuild(K, &C.Sp, ResvVa, &Bad) == 0) ||
        (VpIep2RunRejectCase(&A0, &C, &Bad, Why, sizeof(Why)) == 0)) {
      if (Why[0] == '\0') {
        snprintf(Why, sizeof(Why), "VpIep2BadBuild(%u) refused the build (ResvVa 0x%X)", (unsigned)K, (unsigned)ResvVa);
      }
      VpIep2Item(k_vpIep2BadItem[K], 0, Why);
    } else {
      VpIep2Item(k_vpIep2BadItem[K], 1, "");
    }
  }

  VpIep2CtxDown(&A0, &C);
  VpIep2CloseApp(&A0);
  return g_iep2Skip;
}

/* ---- -iep2fault：没有映射的输出地址与页错误之后的复位 ----------------------------------------------------------- */

/* 一轮故障：C 在 A 上提交一张肇事表（0x0B0 指向没有映射的 BadVa），等栅栏（作业由硬件超时收尾、不挂死），
   再在两秒内轮询 VIDEO_STATE 的 IEP2 段等 IepFault 与 IepReset 各加一。返回 1 = 全部成立。 */
static int
VpIep2RunFaultRound (APP *A, VP_IEP2_CTX *C, uint32_t BadVa, char *Why, size_t Cap)
{
  RKG_VID_SUB_ENC_PRIV Bad;
  VP_IEP2_COUNTS       Before;
  VP_IEP2_COUNTS       After;
  char                 Why2[256];
  uint32_t             VerB = 0u;
  uint32_t             VerA = 0u;
  DWORD                Deadline;
  int                  HaveB;
  int                  HaveA;

  memset(&Before, 0, sizeof(Before));
  memset(&After, 0, sizeof(After));
  HaveB = VpIep2StateCounts(A, &VerB, &Before);
  if (HaveB == 0) {
    /* 计数读不到时判据不成立：不发肇事表，免得白白让设备进出错态。 */
    snprintf(Why, Cap, "VIDEO_STATE version %u has no readable IEP2 segment; the fault and reset counters cannot be "
             "judged, the faulting table was not submitted", (unsigned)VerB);
    return 0;
  }
  if (VpIep2FaultBuild(&C->Sp, BadVa, &Bad) == 0) {
    snprintf(Why, Cap, "VpIep2FaultBuild refused the bad address 0x%X", (unsigned)BadVa);
    return 0;
  }
  /* 肇事表由这一份上下文的好表改出，用户序号还是它的初值 0（本组不取这一轮的结果项：页错误的作业由
     复位收尾，判定不一定是完成）。 */
  Why2[0] = '\0';
  if (VpIep2SubmitWait(A, C, &Bad, Why2, sizeof(Why2)) == 0) {
    snprintf(Why, Cap, "the faulting table: %s (the job neither ended nor was reported)", Why2);
    return 0;
  }
  Deadline = GetTickCount() + VP_IEP2_FAULT_WAIT_MS;
  for (;;) {
    HaveA = VpIep2StateCounts(A, &VerA, &After);
    if ((HaveA != 0) && ((After.Fault - Before.Fault) >= 1u) && ((After.Reset - Before.Reset) >= 1u)) {
      break;
    }
    if ((long)(Deadline - GetTickCount()) <= 0) {
      break;
    }
    Sleep(VP_IEP2_FAULT_POLL_MS);
  }
  if ((HaveB == 0) || (HaveA == 0)) {
    snprintf(Why, Cap, "VIDEO_STATE version %u before / %u after has no readable IEP2 segment; the fault and reset "
             "counters cannot be judged", (unsigned)VerB, (unsigned)VerA);
    return 0;
  }
  Info("iep2fault: fence %llu reached; IepFault %u->%u, IepReset %u->%u, IepStart %u->%u, IepDone %u->%u",
       (unsigned long long)C->FenceValue, (unsigned)Before.Fault, (unsigned)After.Fault, (unsigned)Before.Reset,
       (unsigned)After.Reset, (unsigned)Before.Start, (unsigned)After.Start, (unsigned)Before.Done,
       (unsigned)After.Done);
  if ((After.Fault - Before.Fault) != 1u) {
    snprintf(Why, Cap, "IepFault went %u->%u; one page fault must add exactly 1", (unsigned)Before.Fault,
             (unsigned)After.Fault);
    return 0;
  }
  if ((After.Reset - Before.Reset) != 1u) {
    snprintf(Why, Cap, "IepReset went %u->%u; the engine reset after the page fault must add exactly 1",
             (unsigned)Before.Reset, (unsigned)After.Reset);
    return 0;
  }
  return 1;
}

/* -iep2fault 组：单独运行（main 保证）。按 -iep2 的做法建好上下文的六块（每块映射、驻留、等分页栅栏，并用
   0xE02 核对第一页与护栏页已映射），再找没有映射的地址：本进程的页表根在第一次有映射执行之后才记下，之前
   0xE02 回 levels 0，不能判定任何地址。随后提交一张肇事表判页错误与随后的复位，之后重建设备（页错误上报
   之后系统把这台设备置为出错，照 -fault 与 -rga3fault 的同一结论）再执行一个 i1o1t 作业判 PASS。
   返回本组的 SKIP 行数供 RESULT 行。 */
static int
VpRunIep2Fault (const char *LuidArg, DWORD TimeoutMs)
{
  static APP A0;
  VP_IEP2_CTX C;
  char       Why[512];
  UINT       Iep2Ord = 0u;
  uint64_t   ResvStart = 0u;
  uint64_t   ResvSize = 0u;
  uint64_t   MinAddress = 0u;
  uint64_t   BadVa = 0u;
  uint32_t   BadFlags = 0u;
  uint32_t   BadLevels = 0u;
  int        Ok;

  memset(&A0, 0, sizeof(A0));
  memset(&C, 0, sizeof(C));

  if (VpIep2GroupOpen(&A0, LuidArg, TimeoutMs, "iep2fault", &Iep2Ord, Why, sizeof(Why)) == 0) {
    return g_iep2Skip;
  }
  if (VpIep2Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "iep2fault round") == 0) {
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }

  /* 一轮：先建好六块，再在它们之上找未映射地址（VpFindUnmapped，各故障组共用），最后提交肇事表。 */
  Ok = 1;
  Why[0] = '\0';
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_I1O1T, VP_IEP2_IN_BYTES, MinAddress, "iep2fault round") == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "the context could not be prepared (see the INFO lines above)");
  } else if (VpFindUnmapped(&A0, MinAddress, &BadVa, &BadFlags, &BadLevels) == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK after "
             "the six blocks were mapped (see the INFO line above); the faulting table was not submitted");
  } else {
    Info("iep2fault: node %u, unit %u context 0x%X; the faulting top-field writes go to 0x%llX (0xE02 flags 0x%08X, "
         "levels %u)", (unsigned)Iep2Ord, (unsigned)RKG_VID_SUB_UNIT_IEP2, (unsigned)A0.hContext,
         (unsigned long long)BadVa, (unsigned)BadFlags, (unsigned)BadLevels);
    Ok = VpIep2RunFaultRound(&A0, &C, (uint32_t)BadVa, Why, sizeof(Why));
  }
  VpIep2CtxDown(&A0, &C);
  VpIep2Item("iep2fault round", Ok, Why);

  /* 重建设备：页错误上报之后系统把它置为出错（之后的提交回 0xC01E0200），重建换掉的就是它；单元的
     复位是驱动在故障之后自己做的，重建不等它。重建之后本进程在驱动里是新的一份，预留区重新读。 */
  VpIep2CloseApp(&A0);
  if (VpIep2OpenApp(&A0, LuidArg, TimeoutMs, Iep2Ord, Why, sizeof(Why)) == 0) {
    VpIep2Item("iep2fault i1o1t-after", 0, Why);
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }
  if (VpIep2Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "iep2fault i1o1t-after") == 0) {
    VpIep2CloseApp(&A0);
    return g_iep2Skip;
  }
  Ok = 1;
  if (VpIep2CtxSetup(&A0, &C, VP_IEP2_MODE_I1O1T, VP_IEP2_IN_BYTES, MinAddress, "iep2fault i1o1t-after") == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "the context could not be prepared (see the INFO lines above)");
  } else {
    Ok = VpIep2RunJob(&A0, &C, Why, sizeof(Why));
  }
  VpIep2CtxDown(&A0, &C);
  VpIep2Item("iep2fault i1o1t-after", Ok, Why);
  VpIep2CloseApp(&A0);
  return g_iep2Skip;
}

#endif /* VDECPROBE_IEP2_PURE */

#endif /* VDECPROBE_IEP2_H */
