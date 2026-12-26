/*
 * vdecprobe_rga3.h：`-rga3` 组的纯逻辑与设备部分（RGA3 两核二维加速的最小作业）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VDEC
 *
 * 纯逻辑（前缀 VpRga3）：一张拷贝作业的 48 个命令寄存器写值（VpRga3CopyTable）、输入图样
 * （VpRga3FillPattern）、读回的分类（VpRga3Classify）、地址条目的标志位（VpRga3AddrFlag）与
 * 提交私有数据的整表填写（VpRga3PrivInit）。写值的逐字段来源是厂商内核对 librga imcopy 请求的处理流程
 * （rga3_reg_info.c 的 rga3_set_reg 从模式分支与 rga3_req），本文件只写事实与出处结论，
 * 不复制厂商或主线代码。纯函数只用整数与共享头 RKG_VID_SUB_PRIV 的常量，由 vdecprobe_test_vpp.c
 * 定义 VDECPROBE_RGA3_PURE 后单独包含（与 vdecprobe_mcore.h 的 VDECPROBE_MCORE_PURE 同一写法）。
 *
 * 设备部分（`-rga3`、`-rga3reject` 与 `-rga3fault` 三组的组体）：按节点元数据的名字找 "RGA3"
 * 节点、建单元 7 的视频上下文、分配并驻留源与目的块（照 vdecprobe_dec.h 的 VpdBlockCreate）、
 * 提交写表、在视频上下文上等监视栅栏、读回目的块逐字节比对，并读 Escape 0xE08 第 9 版的 RGA3
 * 三段（Rg0*、Rg1*、RgMc*）判两核的同时执行、校验拒绝的计数与按核的故障隔离。-rga3reject 的
 * 五张坏表与 -rga3fault 的肇事表都以同一张好表为底只改一处（VpRga3BadBuild、VpRga3FaultBuild）。
 * 本文件不是纯逻辑，它调用 vdecprobe_kmt.h 的公用函数（OpenAdapter、QueryNode、EscSend、VidSubmit、
 * CmdSetup、CmdTeardown、Info、NtStr）与 vdecprobe_dec.h 的分配、驻留、栅栏与护栏函数，还有
 * 定义在 vdecprobe_fault.h 的 VpFindUnmapped（-rga3fault 取没有映射的地址），因此只能由
 * vdecprobe.c 在这些定义之后包含（VpFindUnmapped 以原型给出，它的定义在本头之后）。三个组都
 * 只在显式给出各自的开关时运行，单独运行、不进缺省组、彼此互斥：它们不走节点 1 的前提（适配器、
 * 设备、上下文、日志、命令缓冲都是组内自建），没有本驱动的适配器或没有 "RGA3" 节点时整组记
 * 跳过（SKIP 行），不是失败。
 */

#ifndef VDECPROBE_RGA3_H
#define VDECPROBE_RGA3_H

#include <stdint.h>
#include <string.h>

#include "../../../driver/rk3588gpu_wddm.h"

/* ============================================================================================================
 * 纯逻辑
 * ============================================================================================================ */

/* 命令段 48 个寄存器：偏移 0x100～0x1BC 步长 4（单元 7 的可写范围，driver/video_wtab.h 的
   RKG_VID_VALID_RGA3_REG_FIRST/_LAST；整表核对要求 48 个偏移每个都出现且 0x1BC 为 0）。 */
#define VP_RGA3_REG_FIRST   0x100u
#define VP_RGA3_REG_COUNT   48u

/* 目的块的填充值：作业完成而目的仍是它时分类为 UNCHANGED（写出地址或写出通道没有使能）。
   与解码探针的 VPD_FILL_BYTE 同值。 */
#define VP_RGA3_FILL_BYTE   0xCDu

/* 读回分类（VpRga3Classify 的返回值）。判据只按读回的数据判，不改写表重试。 */
#define VP_RGA3_CMP_OK          0   /* 与期望逐字节相同 */
#define VP_RGA3_CMP_UNCHANGED   1   /* 整块仍是填充值 0xCD：作业没有写出 */
#define VP_RGA3_CMP_RB_SWAPPED  2   /* 每个像素只有 R 与 B 互换：读或写一端的格式与交换位不成对 */
#define VP_RGA3_CMP_ALPHA_ZERO  3   /* 只有 A 字节不同且读到 0：OVLP_BOT_ALPHA 的透传没有生效 */
#define VP_RGA3_CMP_OTHER       4   /* 其余：*Off 写第一个不同的字节偏移 */

/* Escape 0xE08 VIDEO_STATE 第 9 版的 RGA3 三段（共享头第 8 版 1240 字节之后追加；字段次序照
   第 9 版的口径：Rg0、Rg1 各 12 个 uint32，RgMc 4 个，共 1352 字节）。探针按偏移
   取，不按字段名：共享头还在第 8 版时本组也能编译，读不到第 9 版时只判逐字节比对。
   -rga3reject 与 -rga3fault 另读两核段的 Fail、Reset、Reject、Fault 与 Node；dual 项另读核 1 段的 Submit、
   InflightMax 与 RgMc 段的 NodeInflightMax（不到 2 表示这一轮没有两笔作业同时在途，重叠不可达）。 */
#define VP_RGA3_STATE_V9_SIZE       1352u
#define VP_RGA3_STATE_V9_RG0_SUBMIT (RKGPU_VIDEO_STATE_SIZE_V8 + 0u)    /* 1240 */
#define VP_RGA3_STATE_V9_RG0_START  (RKGPU_VIDEO_STATE_SIZE_V8 + 8u)    /* 1248 */
#define VP_RGA3_STATE_V9_RG0_FAIL   (RKGPU_VIDEO_STATE_SIZE_V8 + 16u)   /* 1256 */
#define VP_RGA3_STATE_V9_RG0_RESET  (RKGPU_VIDEO_STATE_SIZE_V8 + 24u)   /* 1264 */
#define VP_RGA3_STATE_V9_RG0_REJECT (RKGPU_VIDEO_STATE_SIZE_V8 + 28u)   /* 1268 */
#define VP_RGA3_STATE_V9_RG0_FAULT  (RKGPU_VIDEO_STATE_SIZE_V8 + 32u)   /* 1272 */
#define VP_RGA3_STATE_V9_RG0_NODE   (RKGPU_VIDEO_STATE_SIZE_V8 + 40u)   /* 1280 */
#define VP_RGA3_STATE_V9_RG1_SUBMIT (RKGPU_VIDEO_STATE_SIZE_V8 + 48u)   /* 1288 */
#define VP_RGA3_STATE_V9_RG1_START  (RKGPU_VIDEO_STATE_SIZE_V8 + 56u)   /* 1296 */
#define VP_RGA3_STATE_V9_RG1_FAIL   (RKGPU_VIDEO_STATE_SIZE_V8 + 64u)   /* 1304 */
#define VP_RGA3_STATE_V9_RG1_RESET  (RKGPU_VIDEO_STATE_SIZE_V8 + 72u)   /* 1312 */
#define VP_RGA3_STATE_V9_RG1_REJECT (RKGPU_VIDEO_STATE_SIZE_V8 + 76u)   /* 1316 */
#define VP_RGA3_STATE_V9_RG1_FAULT  (RKGPU_VIDEO_STATE_SIZE_V8 + 80u)   /* 1320 */
#define VP_RGA3_STATE_V9_RG1_NODE   (RKGPU_VIDEO_STATE_SIZE_V8 + 88u)   /* 1328 */
#define VP_RGA3_STATE_V9_RG1_INFLIGHTMAX   (RKGPU_VIDEO_STATE_SIZE_V8 + 92u)   /* 1332 */
#define VP_RGA3_STATE_V9_RGMC_NODE_INFLIGHT (RKGPU_VIDEO_STATE_SIZE_V8 + 96u)  /* 1336 */
#define VP_RGA3_STATE_V9_RGMC_PAIR  (RKGPU_VIDEO_STATE_SIZE_V8 + 100u)  /* 1340 */

#ifdef RKGPU_VIDEO_STATE_SIZE_V9
/* 共享头出了第 9 版之后，本组的偏移表要跟它逐字节一致；不一致时编译期就报。 */
RKGPU_W_STATIC_ASSERT(RKGPU_VIDEO_STATE_SIZE_V9 == VP_RGA3_STATE_V9_SIZE,
                      "VIDEO_STATE version 9 size changed; update vdecprobe_rga3.h");
#endif

/* 两核各一段的读数（-rga3reject 与 -rga3fault 的判据输入；下标 0 = 核 0 的 Rg0*，1 = 核 1 的
   Rg1*。Node 为 0 表示这一核不在 "RGA3" 节点的引擎集合里）。 */
typedef struct {
  uint32_t Start[2];
  uint32_t Fail[2];
  uint32_t Reset[2];
  uint32_t Reject[2];
  uint32_t Fault[2];
  uint32_t Node[2];
} VP_RGA3_CORES;

/* 从一次 0xE08 的出参里按偏移取两核段（Buf 是第 9 版起的完整出参；版本核对由调用方做）。 */
static void
VpRga3StateCoresGet (const uint8_t *Buf, VP_RGA3_CORES *C)
{
  static const uint32_t k_start[2]  = { VP_RGA3_STATE_V9_RG0_START,  VP_RGA3_STATE_V9_RG1_START };
  static const uint32_t k_fail[2]   = { VP_RGA3_STATE_V9_RG0_FAIL,   VP_RGA3_STATE_V9_RG1_FAIL };
  static const uint32_t k_reset[2]  = { VP_RGA3_STATE_V9_RG0_RESET,  VP_RGA3_STATE_V9_RG1_RESET };
  static const uint32_t k_reject[2] = { VP_RGA3_STATE_V9_RG0_REJECT, VP_RGA3_STATE_V9_RG1_REJECT };
  static const uint32_t k_fault[2]  = { VP_RGA3_STATE_V9_RG0_FAULT,  VP_RGA3_STATE_V9_RG1_FAULT };
  static const uint32_t k_node[2]   = { VP_RGA3_STATE_V9_RG0_NODE,   VP_RGA3_STATE_V9_RG1_NODE };
  uint32_t N;

  for (N = 0u; N < 2u; N++) {
    C->Start[N]  = *(const uint32_t *)(const void *)(Buf + k_start[N]);
    C->Fail[N]   = *(const uint32_t *)(const void *)(Buf + k_fail[N]);
    C->Reset[N]  = *(const uint32_t *)(const void *)(Buf + k_reset[N]);
    C->Reject[N] = *(const uint32_t *)(const void *)(Buf + k_reject[N]);
    C->Fault[N]  = *(const uint32_t *)(const void *)(Buf + k_fault[N]);
    C->Node[N]   = *(const uint32_t *)(const void *)(Buf + k_node[N]);
  }
}

/* 两核 Reject 计数的合计增量是否正好等于 Want（-rga3reject 的判据：被拒的条数；32 位回绕由
   无符号减法吸收，两条合计是因为拒绝落在分派到的那一核、落哪一核不由探针定）。 */
static int
VpRga3RejectDelta (uint32_t Rej0B, uint32_t Rej1B, uint32_t Rej0A, uint32_t Rej1A, uint32_t Want)
{
  uint32_t Sum = (Rej0A - Rej0B) + (Rej1A - Rej1B);

  return (Sum == Want) ? 1 : 0;
}

/* 一轮故障的肇事核：只有一核的 Fault 增量非 0 时回它的核号（0 或 1）；两核都加或都不加时回
   -1（增量判定 FAIL，四个原值由调用方的失败行写出）。32 位回绕由无符号减法吸收。 */
static int
VpRga3FaultCoreOf (uint32_t F0B, uint32_t F0A, uint32_t F1B, uint32_t F1A)
{
  uint32_t D0 = F0A - F0B;
  uint32_t D1 = F1A - F1B;

  if ((D0 != 0u) && (D1 == 0u)) {
    return 0;
  }
  if ((D1 != 0u) && (D0 == 0u)) {
    return 1;
  }
  return -1;
}

/* 一轮故障隔离的判定（-rga3fault 的工作流判据）：肇事核 Core 的 Fault 与 Reset 各加 1，另一核
   的 Fail、Fault、Reset 三项都不变。Core 取 VpRga3FaultCoreOf 的结果，-1（分不出肇事核）判
   不成立。 */
static int
VpRga3RoundOk (int Core, const VP_RGA3_CORES *B, const VP_RGA3_CORES *A)
{
  uint32_t Other;

  if ((Core != 0) && (Core != 1)) {
    return 0;
  }
  Other = 1u - (uint32_t)Core;
  if ((A->Fault[Core] - B->Fault[Core]) != 1u) {
    return 0;
  }
  if ((A->Reset[Core] - B->Reset[Core]) != 1u) {
    return 0;
  }
  if ((A->Fault[Other] != B->Fault[Other]) || (A->Reset[Other] != B->Reset[Other]) ||
      (A->Fail[Other] != B->Fail[Other])) {
    return 0;
  }
  return 1;
}

/* 一张 128x64（行距 512）或 1280x720（行距 5120）的 RGBA8888 原样拷贝作业：win0 读 SrcVa，
   wr 写 DstVa，win1 关闭，不缩放、不旋转、不混色。返回 1 = Out 已写 48 个值；0 = 参数越界，
   Out 清 0。参数约束：宽高 1～8176（厂商 rga3_data 的输入上限 8176、输出 8128，两者取宽的
   一侧），行距是 4 的倍数且不小于宽度的 4 倍（行距寄存器以字为单位，vir_w 不得小于宽度）。
   逐字段的来源（括号内是偏移）：
   - 0x100 WIN0_RD_CTRL：enable=1、rd_mode=0（光栅）、pic_format=0x8（内存字节序 R,G,B,A 的
     RGBA_8888）、rd_format=2、yuv10b_compact=1（厂商无条件置位）、hor_by=ver_by=1（同尺寸
     旁路）。0x804 与 0x805 的系统段三笔与启动笔不在本表：它们由内核的作业描述写。
   - 0x104/0x108/0x10C/0x13C/0x144/0x148/0x14C/0x17C/0x1BC：厂商头文件没有这些偏移，保持 0。
   - 0x110/0x114/0x118：win0 的 Y、U、V 基址。U、V 取厂商按 YUV 平面逻辑派生的缓冲内地址
     （uv = Y + vir_w*vir_h，v = uv + vir_w*vir_h/4，单位字节），交织 RGB 不读取它们，落在
     缓冲之内即可。
   - 0x11C/0x138：行距按字（ALIGN16(行距字节)/4）；0x1A8 与它相同。
   - 0x124：源尺寸按 16 对齐（厂商 ALIGN16(act_w+xoff)/ALIGN16(act_h+yoff)）；0x12C/0x130：
     活动与目的尺寸用原值。
   - 0x140 WIN1_RD_CTRL：enable=0，格式与旁路位照 [J] 的未赋值路径（pic 0x8、rd_format 2、
     compact 1、hor_by/ver_by=1）。
   - 0x19C OVLP_BOT_ALPHA：blend_m1=1（逐像素）| alpha_cal_m1=1（不修正）= 0x14，两端带
     alpha 的 bg_alpha_pass 路径，alpha 原样透传。
   - 0x1A0 WR_CTRL：wr_mode=0、fbce_sparse_en=1、pic_format=0x6、wr_format=2、compact=1、
     pix_swap=1（写出口 32 位格式只有 0x6，光栅 RGBA 靠交换位还原）、outstanding_max=0xF。
   - 0x1AC WR_PL_VIR_STRIDE：ALIGN16(vir_w)/4（厂商光栅的色度行距公式，RGB 不使用）。
   - 0x1B0/0x1B4/0x1B8：写出的 Y、U、V 基址，派生方法与 win0 相同。 */
static int
VpRga3CopyTable (uint32_t W, uint32_t H, uint32_t StrideBytes, uint32_t SrcVa, uint32_t DstVa, uint32_t *Out)
{
  uint32_t VirW;
  uint32_t StrideWord;
  uint32_t WrPlStrideWord;
  uint32_t UvOff;
  uint32_t VOff;
  uint32_t I;
  uint32_t Align16W;
  uint32_t Align16H;

  if (Out == NULL) {
    return 0;
  }
  for (I = 0u; I < VP_RGA3_REG_COUNT; I++) {
    Out[I] = 0u;
  }
  if ((W == 0u) || (H == 0u) || (W > 8176u) || (H > 8176u)) {
    return 0;
  }
  if (((StrideBytes % 4u) != 0u) || (StrideBytes / 4u < W)) {
    return 0;
  }
  VirW = StrideBytes / 4u;
  if (VirW > 0xFFFFFFFFu / H) {
    return 0;                                    /* U、V 的派生偏移超出 32 位：表写不下 */
  }
  StrideWord = ((StrideBytes + 15u) / 16u) * 4u;
  WrPlStrideWord = ((VirW + 15u) / 16u) * 4u;
  UvOff = VirW * H;
  VOff = UvOff + (VirW * H) / 4u;
  Align16W = (W + 15u) / 16u * 16u;
  Align16H = (H + 15u) / 16u * 16u;

  Out[0]  = 0x00500681u;                         /* 0x100 WIN0_RD_CTRL */
  Out[4]  = SrcVa;                               /* 0x110 WIN0_Y_BASE */
  Out[5]  = SrcVa + UvOff;                       /* 0x114 WIN0_U_BASE */
  Out[6]  = SrcVa + VOff;                        /* 0x118 WIN0_V_BASE */
  Out[7]  = StrideWord;                          /* 0x11C WIN0_VIR_STRIDE */
  Out[9]  = (Align16H << 16) | Align16W;         /* 0x124 WIN0_SRC_SIZE */
  Out[11] = (H << 16) | W;                       /* 0x12C WIN0_ACT_SIZE */
  Out[12] = (H << 16) | W;                       /* 0x130 WIN0_DST_SIZE */
  Out[14] = StrideWord;                          /* 0x138 WIN0_UV_VIR_STRIDE */
  Out[16] = 0x00500680u;                         /* 0x140 WIN1_RD_CTRL（enable=0） */
  Out[39] = 0x00000014u;                         /* 0x19C OVLP_BOT_ALPHA */
  Out[40] = 0x0001F664u;                         /* 0x1A0 WR_CTRL */
  Out[42] = StrideWord;                          /* 0x1A8 WR_VIR_STRIDE */
  Out[43] = WrPlStrideWord;                      /* 0x1AC WR_PL_VIR_STRIDE */
  Out[44] = DstVa;                               /* 0x1B0 WR_Y_BASE */
  Out[45] = DstVa + UvOff;                       /* 0x1B4 WR_U_BASE */
  Out[46] = DstVa + VOff;                        /* 0x1B8 WR_V_BASE */
  /* Out[47]（0x1BC）保持 0：厂商的 cmd_reg_size=48 覆盖到 0x1BC，它没有定义，整表核对只收 0 */
  return 1;
}

/* [J] 的输入图样：每像素 4 字节，内存字节序 R、G、B、A；R=(2*x)&0xFF、G=(4*y)&0xFF、
   B=(x^y)&0xFF、A=0xFF。像素 (x,y) 位于 y*StrideBytes + x*4。行距大于宽度 4 倍时行尾留原值，
   本组的两块分配行距正好等于宽度 4 倍。 */
static void
VpRga3FillPattern (uint8_t *Buf, uint32_t W, uint32_t H, uint32_t StrideBytes)
{
  uint32_t X;
  uint32_t Y;

  for (Y = 0u; Y < H; Y++) {
    uint8_t *Row = Buf + (size_t)Y * StrideBytes;

    for (X = 0u; X < W; X++) {
      uint8_t *Px = Row + (size_t)X * 4u;

      Px[0] = (uint8_t)((X * 2u) & 0xFFu);
      Px[1] = (uint8_t)((Y * 4u) & 0xFFu);
      Px[2] = (uint8_t)((X ^ Y) & 0xFFu);
      Px[3] = 0xFFu;
    }
  }
}

/* 读回的分类：Expect 与 Got 都按 W×H、行距 StrideBytes 读。相等回 OK；否则依次判
   UNCHANGED（整块仍是填充值）、RB_SWAPPED（每个像素 R、B 互换且 G、A 相同）、ALPHA_ZERO
   （每个像素前三个字节相同且 A 读到 0）；都不成立时回 OTHER，*Off 写第一个不同的字节偏移
   （按行距计的线性偏移）。四个条件都在整块上判完再定类，判据与出现顺序无关。 */
static int
VpRga3Classify (const uint8_t *Expect, const uint8_t *Got, uint32_t W, uint32_t H, uint32_t StrideBytes,
                uint32_t *Off)
{
  uint32_t X;
  uint32_t Y;
  int      Same = 1;
  int      Unchanged = 1;
  int      RbSwapped = 1;
  int      AlphaZero = 1;
  int      HaveFirst = 0;

  for (Y = 0u; Y < H; Y++) {
    const uint8_t *ERow = Expect + (size_t)Y * StrideBytes;
    const uint8_t *GRow = Got + (size_t)Y * StrideBytes;

    for (X = 0u; X < W; X++) {
      const uint8_t *E = ERow + (size_t)X * 4u;
      const uint8_t *G = GRow + (size_t)X * 4u;

      if ((E[0] != G[0]) || (E[1] != G[1]) || (E[2] != G[2]) || (E[3] != G[3])) {
        Same = 0;
        if (HaveFirst == 0) {
          HaveFirst = 1;
          if (Off != NULL) {
            *Off = (uint32_t)((size_t)Y * StrideBytes + (size_t)X * 4u);
          }
        }
      }
      if ((G[0] != VP_RGA3_FILL_BYTE) || (G[1] != VP_RGA3_FILL_BYTE) ||
          (G[2] != VP_RGA3_FILL_BYTE) || (G[3] != VP_RGA3_FILL_BYTE)) {
        Unchanged = 0;
      }
      if ((G[0] != E[2]) || (G[1] != E[1]) || (G[2] != E[0]) || (G[3] != E[3])) {
        RbSwapped = 0;
      }
      if ((E[0] != G[0]) || (E[1] != G[1]) || (E[2] != G[2]) || (G[3] != 0u)) {
        AlphaZero = 0;
      }
    }
  }
  if (Same != 0) {
    return VP_RGA3_CMP_OK;
  }
  if (Unchanged != 0) {
    return VP_RGA3_CMP_UNCHANGED;
  }
  if (RbSwapped != 0) {
    return VP_RGA3_CMP_RB_SWAPPED;
  }
  if (AlphaZero != 0) {
    return VP_RGA3_CMP_ALPHA_ZERO;
  }
  return VP_RGA3_CMP_OTHER;
}

/* 分类的英文名：写进 FAIL 行与 INFO 行。 */
static const char *
VpRga3CmpName (int Cmp)
{
  switch (Cmp) {
  case VP_RGA3_CMP_OK:
    return "identical";
  case VP_RGA3_CMP_UNCHANGED:
    return "UNCHANGED";
  case VP_RGA3_CMP_RB_SWAPPED:
    return "RB_SWAPPED";
  case VP_RGA3_CMP_ALPHA_ZERO:
    return "ALPHA_ZERO";
  default:
    return "OTHER";
  }
}

/* 读回错位的定位：在源块（W×H、行距 StrideBytes）里按行优先找第一个与 Px 的 4 个字节相同的像素。找到回 1，*X、*Y
   写它的坐标；找不到回 0（Px 或出参为空时同样回 0）。copy 项判 OTHER 时用它写一行 INFO：目的的第一个不同像素等于
   源图另一处的像素时，单元是从错位的起点读，或收到了上一个作业的读应答，不是格式或交换位的问题。本组的图样在
   宽 128、高 64 以内每个像素都不同（R 随 x、G 随 y 各自单调），找到的位置唯一。 */
static int
VpRga3FindSrcPixel (const uint8_t *Src, uint32_t W, uint32_t H, uint32_t StrideBytes, const uint8_t *Px,
                    uint32_t *X, uint32_t *Y)
{
  uint32_t Xi;
  uint32_t Yi;

  if ((Src == NULL) || (Px == NULL) || (X == NULL) || (Y == NULL)) {
    return 0;
  }
  for (Yi = 0u; Yi < H; Yi++) {
    const uint8_t *Row = Src + (size_t)Yi * StrideBytes;

    for (Xi = 0u; Xi < W; Xi++) {
      const uint8_t *S = Row + (size_t)Xi * 4u;

      if ((S[0] == Px[0]) && (S[1] == Px[1]) && (S[2] == Px[2]) && (S[3] == Px[3])) {
        *X = Xi;
        *Y = Yi;
        return 1;
      }
    }
  }
  return 0;
}

/* 一条条目的标志位：寄存器在单元 7 的地址表里（driver/video_wtab.h 的 RkgVidValidRga3Address，
   win0 与写出的 Y、U、V 基址加 win1 的三条，共 9 个偏移）且取值非 0 时置 RKG_VID_REG_F_IOVA；
   取值为 0 的条目（本组的 win1）不加标志。地址表之外的寄存器带标志会被校验按"不是地址寄存器"
   拒绝，因此这里只认表内的偏移。 */
static uint16_t
VpRga3AddrFlag (uint32_t Reg, uint32_t Value)
{
  static const uint32_t k_addr[9] = {
    0x110u, 0x114u, 0x118u, 0x150u, 0x154u, 0x158u, 0x1B0u, 0x1B4u, 0x1B8u
  };
  uint32_t I;

  if (Value == 0u) {
    return 0u;
  }
  for (I = 0u; I < 9u; I++) {
    if (k_addr[I] == Reg) {
      return (uint16_t)RKG_VID_REG_F_IOVA;
    }
  }
  return 0u;
}

/* 把 48 个写值装进一张提交私有数据：头写单元 7 与格式 0x500，条目按偏移升序 48 条，地址条目
   按上面的规则加标志。校验的整表核对要求偏移升序且不重复，本函数按 I 生成即满足。 */
static void
VpRga3PrivInit (RKG_VID_SUB_PRIV *Sp, const uint32_t *Table)
{
  uint32_t I;

  memset(Sp, 0, sizeof(*Sp));
  Sp->Magic = RKG_VID_SUB_PRIV_MAGIC;
  Sp->Version = RKG_VID_SUB_PRIV_VERSION;
  Sp->Unit = RKG_VID_SUB_UNIT_RGA3;
  Sp->Format = RKG_VID_SUB_FMT_RGA3;
  Sp->Count = (uint16_t)VP_RGA3_REG_COUNT;
  Sp->Flags = 0u;
  for (I = 0u; I < VP_RGA3_REG_COUNT; I++) {
    Sp->Entry[I].Reg = (uint16_t)(VP_RGA3_REG_FIRST + I * 4u);
    Sp->Entry[I].Flags = VpRga3AddrFlag(Sp->Entry[I].Reg, Table[I]);
    Sp->Entry[I].Value = Table[I];
  }
}

/* ---- -rga3reject 与 -rga3fault 的坏表与肇事表（以好表为底，每张只改一处） ------------------------------------------- */

/* -rga3reject 的五种坏表。原因码与字段名照单元 7 的校验（driver/video_wtab.h 的
   RkgVidValidEntryRga3 与 RkgVidValidSubmit）：缺命令段的寄存器与 0x1BC 非 0 都按
   RKG_VID_REJ_FORMAT 拒、字段名 entry.cmd_regs 与 entry.reserved_1bc；头的格式号不收按同一
   原因码、单元号按 RKG_VID_REJ_UNIT；预留区里的地址按 RKG_VID_REJ_IOVA_RESV。 */
#define VP_RGA3_BAD_DROP_1BC   0u  /* 删去 0x1BC 一条（47 条）：FORMAT，字段 entry.cmd_regs */
#define VP_RGA3_BAD_RSVD_1BC   1u  /* 0x1BC 改 1：FORMAT，字段 entry.reserved_1bc */
#define VP_RGA3_BAD_FMT_501    2u  /* 头的格式改 0x501：FORMAT（头上的原因） */
#define VP_RGA3_BAD_UNIT_6     3u  /* 头的单元改 6（VEPU121）：UNIT */
#define VP_RGA3_BAD_IOVA_RESV  4u  /* 写出 Y 基址 0x1B0 取预留区里的地址：IOVA_RESV */
#define VP_RGA3_BAD_COUNT      5u
#define VP_RGA3_BAD_NO_RESV    0xFFFFFFFFu  /* ResvVa 的"本进程没有预留区"标记 */

/* 0x1B0（写出 Y 基址）在 48 条里的下标：地址表最后一个寄存器，VpRga3AddrFlag 对它置地址标志，
   值改掉之后标志仍成立，校验照第 7 步核它。 */
#define VP_RGA3_ENTRY_WR_Y     44u

/* 以一张好表为底生成 Kind 那一种坏表：除 Kind 对应的那一处之外，头的字段与全部条目都和好表
   相同。ResvVa 是本进程预留区里的一个地址（0x1B0 的新值），取 VP_RGA3_BAD_NO_RESV 或 Kind
   越界时回 0、Out 不改。 */
static int
VpRga3BadBuild (uint32_t Kind, const RKG_VID_SUB_PRIV *Good, uint32_t ResvVa, RKG_VID_SUB_PRIV *Out)
{
  if ((Out == NULL) || (Good == NULL) || (Kind >= VP_RGA3_BAD_COUNT)) {
    return 0;
  }
  *Out = *Good;
  switch (Kind) {
  case VP_RGA3_BAD_DROP_1BC:                     /* 第 48 条不再提交：命令段缺 0x1BC */
    Out->Count = (uint16_t)(VP_RGA3_REG_COUNT - 1u);
    break;
  case VP_RGA3_BAD_RSVD_1BC:                     /* 0x1BC 的值改 1（校验只收 0） */
    Out->Entry[VP_RGA3_REG_COUNT - 1u].Value = 1u;
    break;
  case VP_RGA3_BAD_FMT_501:
    Out->Format = RKG_VID_SUB_FMT_RGA3 + 1u;     /* 0x501：单元 7 只收 0x500 */
    break;
  case VP_RGA3_BAD_UNIT_6:
    Out->Unit = RKG_VID_SUB_UNIT_VEPU121;        /* 6：这个节点上是单元 7 */
    break;
  case VP_RGA3_BAD_IOVA_RESV:
    if (ResvVa == VP_RGA3_BAD_NO_RESV) {
      return 0;
    }
    Out->Entry[VP_RGA3_ENTRY_WR_Y].Value = ResvVa;
    break;
  default:
    return 0;
  }
  return 1;
}

/* -rga3fault 的肇事表：好表的写出 Y 基址（0x1B0）换成一段没有映射的 GPU 虚拟地址，头的字段与
   其余条目都不动（读端照常映射，写端出页错误，按驱动页错误的既定处理立即复位肇事核）。
   BadVa 为 0 时回 0。 */
static int
VpRga3FaultBuild (const RKG_VID_SUB_PRIV *Good, uint32_t BadVa, RKG_VID_SUB_PRIV *Out)
{
  if ((Out == NULL) || (Good == NULL) || (BadVa == 0u)) {
    return 0;
  }
  *Out = *Good;
  Out->Entry[VP_RGA3_ENTRY_WR_Y].Value = BadVa;
  return 1;
}

#ifndef VDECPROBE_RGA3_PURE
/* ============================================================================================================
 * 设备部分：-rga3 组（只在 vdecprobe.c 里编入）
 * ============================================================================================================ */

/* 两项的尺寸（工作流开发板判据第 3 步：128x64 拷贝与 1280x720 两个上下文交替提交）。行距
   等于宽度 4 倍，无行尾填充。 */
#define VP_RGA3_COPY_W        128u
#define VP_RGA3_COPY_H        64u
#define VP_RGA3_COPY_STRIDE   512u
#define VP_RGA3_DUAL_W        1280u
#define VP_RGA3_DUAL_H        720u
#define VP_RGA3_DUAL_STRIDE   5120u
#define VP_RGA3_DUAL_RUNS     8u    /* 每个上下文的作业数，共 16 个目的块要比对 */

/* 按名字找节点时的节点序上限：与 vdecprobe.c 的 VpAv1ExpectQuery 同一个量级（节点上限随
   主引擎数，当前 11，取 16 留余量）。 */
#define VP_RGA3_NODE_SCAN_MAX 16u

/* 系统已把设备置为出错（ntstatus.h 的 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE）；置位后这个
   上下文不再提交。 */
#define VP_RGA3_NT_GPU_EXCEPTION ((NTSTATUS)0xC01E0200L)

static int g_rga3Skip;                           /* 本组写出的 SKIP 行数；main 的 RESULT 行带它 */

static int VpRga3CloseApp (APP *A);              /* 先给出原型：OpenApp 的失败路径要收尾 */

/* vdecprobe_fault.h 定义（vdecprobe.c 先包含本头、后包含它），-rga3fault 用它取没有映射的地址。 */
static int
VpFindUnmapped (APP *A, uint64_t MinAddress, uint64_t *Bad, uint32_t *Flags, uint32_t *Levels);

/* 一行 SKIP：不计 pass、不计 fail（与两核组 VpmSkip 同一口径）。 */
static void
VpRga3SkipLine (const char *Text)
{
  printf("SKIP %s\n", Text);
  g_rga3Skip++;
}

/* 一项的结论行：ITEM <名>: PASS|FAIL <原因>。计数与 Test 相同（main 的 RESULT 行汇总）。 */
static void
VpRga3Item (const char *Name, int Ok, const char *Why)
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

/* 一个上下文的一份作业：源与目的两块分配（各带一页 0xA5 护栏）、这个上下文自己的监视栅栏与
   准备好的写表。 */
typedef struct {
  VPD_BLOCK        Src;
  VPD_BLOCK        Dst;
  D3DKMT_HANDLE    hFence;
  volatile UINT64 *FenceCpu;
  UINT64           FenceValue;
  RKG_VID_SUB_PRIV Sp;
} VP_RGA3_CTX;

/* 收尾一份 APP：命令缓冲、上下文、设备、适配器，次序与 main 相同。 */
static int
VpRga3CloseApp (APP *A)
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

/* 节点上的单元 7 上下文：私有数据 RKG_VID_CTX_PRIV 的 Unit 写 RKG_VID_SUB_UNIT_RGA3，其余照
   vdecprobe_kmt.h 的 CreateVideoContext（EngineAffinity 先 1、回 0xC000000D 时换 0）。 */
static NTSTATUS
VpRga3CtxCreate (APP *A, UINT NodeOrdinal)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1;

  memset(&Cp, 0, sizeof(Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = RKG_VID_SUB_UNIT_RGA3;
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
    if (Nt == (NTSTATUS)0xC000000DL && Aff == 1) {
      Aff = 0;
      continue;
    }
    break;
  }
  A->hContext = Cc.hContext;
  return Nt;
}

/* 打开一份 APP：适配器（-Luid 或枚举选本驱动的）、设备、指定节点上的单元 7 上下文与命令
   缓冲。任何一步失败时把已打开的收尾（VpRga3CloseApp）并返回 0，原因写进 Why（进 ITEM 行）。 */
static int
VpRga3OpenApp (APP *A, const char *LuidArg, DWORD TimeoutMs, UINT NodeOrdinal, char *Why, size_t Cap)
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
    VpRga3CloseApp(A);
    return 0;
  }
  A->hDevice = Cd.hDevice;
  Nt = VpRga3CtxCreate(A, NodeOrdinal);
  if ((Nt != 0) || (A->hContext == 0)) {
    snprintf(Why, Cap, "D3DKMTCreateContextVirtual(node %u, unit %u) returned %s%s", (unsigned)NodeOrdinal,
             (unsigned)RKG_VID_SUB_UNIT_RGA3, NtStr(Nt),
             (Nt == 0) ? " (the driver returned no context)" : "");
    VpRga3CloseApp(A);
    return 0;
  }
  if (CmdSetup(A) == 0) {
    snprintf(Why, Cap, "the 64 KiB command buffer could not be created, mapped or locked (see the INFO lines above)");
    VpRga3CloseApp(A);
    return 0;
  }
  return 1;
}

/* 上下文自己的监视栅栏（作业完成由视频上下文信号到下一个值，与解码探针同法）。 */
static int
VpRga3FenceCreate (APP *A, VP_RGA3_CTX *C)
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
    Info("rga3: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p",
         NtStr(Nt), (unsigned)Cf.hSyncObject, (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    return 0;
  }
  C->hFence = Cf.hSyncObject;
  C->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  return 1;
}

/* 一个上下文的源与目的两块、图样、填充与写表。Tag 写进失败时的 INFO 行。 */
static int
VpRga3CtxSetup (APP *A, VP_RGA3_CTX *C, uint32_t W, uint32_t H, uint32_t StrideBytes, uint64_t MinAddress,
                const char *Tag)
{
  uint32_t Table[VP_RGA3_REG_COUNT];

  memset(C, 0, sizeof(*C));
  if (VpRga3FenceCreate(A, C) == 0) {
    Info("%s: the monitored fence could not be created (see the INFO line above)", Tag);
    return 0;
  }
  if ((VpdBlockCreate(A, (uint64_t)StrideBytes * H, MinAddress, VPD_LABEL_SURFACE, &C->Src, "rga3 src") == 0) ||
      (VpdBlockCreate(A, (uint64_t)StrideBytes * H, MinAddress, VPD_LABEL_SURFACE, &C->Dst, "rga3 dst") == 0)) {
    Info("%s: the source or destination block could not be created (see the INFO lines above)", Tag);
    return 0;
  }
  VpRga3FillPattern((uint8_t *)C->Src.Cpu, W, H, StrideBytes);
  memset(C->Dst.Cpu, VP_RGA3_FILL_BYTE, (size_t)StrideBytes * H);
  if (VpRga3CopyTable(W, H, StrideBytes, (uint32_t)C->Src.Gpu, (uint32_t)C->Dst.Gpu, Table) == 0) {
    Info("%s: VpRga3CopyTable(%u, %u, %u) refused the parameters", Tag, (unsigned)W, (unsigned)H,
         (unsigned)StrideBytes);
    return 0;
  }
  VpRga3PrivInit(&C->Sp, Table);
  Info("%s: src va=0x%llX dst va=0x%llX (%u bytes each, one 0xA5 guard page behind); entries=%u", Tag,
       (unsigned long long)C->Src.Gpu, (unsigned long long)C->Dst.Gpu, (unsigned)(StrideBytes * H),
       (unsigned)C->Sp.Count);
  return 1;
}

/* 一个上下文的收尾：两块分配与监视栅栏。 */
static void
VpRga3CtxDown (APP *A, VP_RGA3_CTX *C)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;

  VpdBlockDestroy(A, &C->Src);
  VpdBlockDestroy(A, &C->Dst);
  if (C->hFence != 0) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = C->hFence;
    (void)D3DKMTDestroySynchronizationObject(&Ds);
    C->hFence = 0;
    C->FenceCpu = NULL;
  }
}

/* 提交一张写表并把监视栅栏信号到下一个值。Sp 通常是 C->Sp（准备好的那张表）；-rga3reject 与
   -rga3fault 传以它为底改出来的坏表与肇事表。返回 1 = 提交与信号都成功；0 = 至少一次失败
   （*NtOut 写提交的返回码，信号失败写 INFO 行）。 */
static int
VpRga3Send (APP *A, VP_RGA3_CTX *C, const RKG_VID_SUB_PRIV *Sp, NTSTATUS *NtOut)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  UINT                                      PrivSize = 0u;
  NTSTATUS                                  SigNt;

  C->FenceValue++;
  *NtOut = VidSubmit(A, Sp, VP_CMD_BYTES, &PrivSize);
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
    Info("rga3: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s",
         (unsigned long long)C->FenceValue, NtStr(SigNt));
    return 0;
  }
  return 1;
}

/* 0xE08 读一次 VIDEO_STATE 到 Buf（Cap 字节）。返回 1 = Escape 成功且出参不短于
   rkgpu_video_state；0 = 适配器没开、Escape 失败或出参太短，此时 *Version 为 0。 */
static int
VpRga3StateFetch (APP *A, uint8_t *Buf, uint32_t Cap, uint32_t *Version)
{
  const rkgpu_video_state *H = (const rkgpu_video_state *)Buf;
  uint32_t                 OutSize = 0u;
  int32_t                  Status = 0;
  NTSTATUS                 Nt;

  *Version = 0u;
  if ((A->hAdapter == 0) || (Cap < (uint32_t)sizeof(rkgpu_video_state))) {
    return 0;
  }
  memset(Buf, 0, Cap);
  Nt = EscSend(A, RKGPU_ESC_VIDEO_STATE, NULL, 0, Buf, Cap, &OutSize, &Status);
  if ((Nt != 0) || (Status != 0) || (OutSize < (uint32_t)sizeof(rkgpu_video_state))) {
    return 0;
  }
  *Version = H->Version;
  return 1;
}

/* 两核项与 dual 项用到的第 9 版读数。Version 是这次读到的版本号（读不到第 9 版时其余全 0）。
   Rg1Submit 与 Rg1Start 两档分得开驱动没把作业分给核 1（Submit +0）与作业进了核 1 却没启动
   （Submit 增而 Start +0）；RgMcNodeInflightMax 是节点在途作业数的最大值，小于 2 说明这一轮
   从来没有两笔作业同时在途，两核同时执行在时间上不可达。 */
typedef struct {
  uint32_t Version;
  uint32_t Rg0Start;
  uint32_t Rg1Submit;
  uint32_t Rg1Start;
  uint32_t Rg1InflightMax;
  uint32_t Rg1Node;
  uint32_t RgMcNodeInflightMax;
  uint32_t RgMcPairStart;
} VP_RGA3_MC_STATE;

/* 读一次 Escape 0xE08 VIDEO_STATE 第 9 版的 RGA3 三段。返回 1 = 读到第 9 版（读数已填）；
   0 = 读不到（Escape 失败、出参不够长或版本不到 9），S->Version 回读到的版本号。出参缓冲比
   第 9 版多留 64 字节：共享头出了更新的版本时仍能读到版本号与本组的 112 字节。 */
static int
VpRga3StateV9Mc (APP *A, VP_RGA3_MC_STATE *S)
{
  static uint8_t Buf[VP_RGA3_STATE_V9_SIZE + 64u];
  uint32_t       Ver = 0u;
  int            Ok;

  memset(S, 0, sizeof(*S));
  Ok = VpRga3StateFetch(A, Buf, (uint32_t)sizeof(Buf), &Ver);
  S->Version = Ver;
  if ((Ok == 0) || (Ver < 9u)) {
    return 0;
  }
  S->Rg0Start = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RG0_START);
  S->Rg1Submit = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RG1_SUBMIT);
  S->Rg1Start = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RG1_START);
  S->Rg1InflightMax = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RG1_INFLIGHTMAX);
  S->Rg1Node = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RG1_NODE);
  S->RgMcNodeInflightMax = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RGMC_NODE_INFLIGHT);
  S->RgMcPairStart = *(const uint32_t *)(const void *)(Buf + VP_RGA3_STATE_V9_RGMC_PAIR);
  return 1;
}

/* 上面那份的四个读数版本（主组开头只要这四项）。 */
static int
VpRga3StateV9 (APP *A, uint32_t *Version, uint32_t *Rg0Start, uint32_t *Rg1Start, uint32_t *Rg1Node,
               uint32_t *PairStart)
{
  VP_RGA3_MC_STATE S;
  int              Ok;

  Ok = VpRga3StateV9Mc(A, &S);
  *Version = S.Version;
  *Rg0Start = S.Rg0Start;
  *Rg1Start = S.Rg1Start;
  *Rg1Node = S.Rg1Node;
  *PairStart = S.RgMcPairStart;
  return Ok;
}

/* 读一次 0xE08 的两核段（-rga3reject 的 Reject、-rga3fault 的 Fail/Reset/Fault/Node 与两核的
   Start）。返回 1 = 读到第 9 版；0 = 读不到（*Version 仍回读到的版本号，失败行用它）。 */
static int
VpRga3StateCores (APP *A, uint32_t *Version, VP_RGA3_CORES *C)
{
  static uint8_t Buf[VP_RGA3_STATE_V9_SIZE + 64u];
  uint32_t       Ver = 0u;
  int            Ok;

  memset(C, 0, sizeof(*C));
  Ok = VpRga3StateFetch(A, Buf, (uint32_t)sizeof(Buf), &Ver);
  *Version = Ver;
  if ((Ok == 0) || (Ver < 9u)) {
    return 0;
  }
  VpRga3StateCoresGet(Buf, C);
  return 1;
}

/* copy 项：一个上下文提交一张 128x64 的拷贝表，等栅栏，查护栏，读回目的块逐字节比对。
   返回 1 = 通过；0 = 至少一条不成立，Why 写第一处不符（准备、提交返回码、栅栏、护栏或分类）。
   C 由调用方给 static 或栈存储；准备失败或判失败时两块与栅栏已在此收尾。 */
static int
VpRga3RunCopy (APP *A, VP_RGA3_CTX *C, uint64_t MinAddress, char *Why, size_t Cap)
{
  VPD_FRAME_RESULT R;
  NTSTATUS         Nt = 0;
  DWORD            Ms = 0u;
  uint32_t         Off = 0xFFFFFFFFu;
  int              GuardOk;
  int              Cmp;

  memset(&R, 0, sizeof(R));
  if (VpRga3CtxSetup(A, C, VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, MinAddress, "rga3 copy") == 0) {
    snprintf(Why, Cap, "the context could not be prepared (see the INFO lines above)");
    return 0;
  }
  if (VpRga3Send(A, C, &C->Sp, &Nt) == 0) {
    snprintf(Why, Cap, "submit returned %s%s", NtStr(Nt),
             (Nt == VP_RGA3_NT_GPU_EXCEPTION) ? " (STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE)" : "");
    VpRga3CtxDown(A, C);
    return 0;
  }
  if (VpdFenceWait(A, C->hFence, C->FenceValue, &Ms) == 0) {
    snprintf(Why, Cap, "fence %llu not reached within %u ms (signal accepted, waited %lu ms)",
             (unsigned long long)C->FenceValue, (unsigned)VPD_FRAME_MS, (unsigned long)Ms);
    VpRga3CtxDown(A, C);
    return 0;
  }
  GuardOk = VpdGuardCheck(&C->Src, "rga3 copy src", 0xFFFFFFFFu, &R) &
            VpdGuardCheck(&C->Dst, "rga3 copy dst", 0xFFFFFFFFu, &R);
  if (GuardOk == 0) {
    snprintf(Why, Cap, "a guard page changed (see the INFO line above)");
    VpRga3CtxDown(A, C);
    return 0;
  }
  Cmp = VpRga3Classify((const uint8_t *)C->Src.Cpu, (const uint8_t *)C->Dst.Cpu,
                       VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, &Off);
  Info("rga3 copy: fence %llu in %lu ms; readback %s", (unsigned long long)C->FenceValue, (unsigned long)Ms,
       VpRga3CmpName(Cmp));
  if (Cmp != VP_RGA3_CMP_OK) {
    if (Cmp == VP_RGA3_CMP_OTHER) {
      const uint8_t *E = (const uint8_t *)C->Src.Cpu + Off;
      const uint8_t *G = (const uint8_t *)C->Dst.Cpu + Off;
      uint32_t       Sx = 0u;
      uint32_t       Sy = 0u;

      snprintf(Why, Cap, "%s: first differing byte at offset %u: want %02X %02X %02X %02X, got %02X %02X %02X %02X",
               VpRga3CmpName(Cmp), (unsigned)Off, E[0], E[1], E[2], E[3], G[0], G[1], G[2], G[3]);
      /* 只多写一行 INFO，不改判定：读回的像素在源图里的位置区分"读错位或收到旧应答"与"格式、交换位不对" */
      if (VpRga3FindSrcPixel((const uint8_t *)C->Src.Cpu, VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, G,
                             &Sx, &Sy) != 0) {
        Info("rga3 copy: the pixel read at destination offset %u equals source pixel (%u,%u) at source offset %u",
             (unsigned)Off, (unsigned)Sx, (unsigned)Sy, (unsigned)(Sy * VP_RGA3_COPY_STRIDE + Sx * 4u));
      } else {
        Info("rga3 copy: the pixel read at destination offset %u equals no source pixel", (unsigned)Off);
      }
    } else if (Cmp == VP_RGA3_CMP_UNCHANGED) {
      snprintf(Why, Cap, "%s: the destination is still all 0x%02X (the job wrote nothing)", VpRga3CmpName(Cmp),
               (unsigned)VP_RGA3_FILL_BYTE);
    } else if (Cmp == VP_RGA3_CMP_RB_SWAPPED) {
      snprintf(Why, Cap, "%s: every pixel reads R and B swapped, G and A unchanged", VpRga3CmpName(Cmp));
    } else {
      snprintf(Why, Cap, "%s: only the alpha byte differs and reads 0", VpRga3CmpName(Cmp));
    }
    VpRga3CtxDown(A, C);
    return 0;
  }
  VpRga3CtxDown(A, C);
  return 1;
}

/* dual 项：两个上下文各一对 1280x720 的源与目的，交替提交（每个 8 次、不等完成），全部提交
   之后再等，16 个目的块逐字节比对；0xE08 第 9 版的 Rg1Submit、Rg1Start、Rg1InflightMax 与
   RgMcNodeInflightMax、RgMcPairStart 增量在前后两次读数都读到时一并判（Rg1Start 增量为 0 判
   失败、原因按 Rg1Submit 分档；RgMcPairStart 只在 RgMcNodeInflightMax ≥ 2 时判，轻载时这一句
   降为 INFO），读不到时只判比对并写一行 INFO。A1（第二个上下文）由 NodeOrdinal 在本函数里
   另开一份适配器、设备、上下文与命令缓冲，结束时收尾。返回 1 = 通过。 */
static int
VpRga3RunDual (APP *A0, APP *A1, const char *LuidArg, UINT NodeOrdinal, uint64_t MinAddress0, char *Why, size_t Cap)
{
  VP_RGA3_CTX  C0;
  VP_RGA3_CTX  C1;
  APP         *App[2];
  VP_RGA3_CTX *Ctx[2];
  uint64_t     ResvStart = 0u;
  uint64_t     ResvSize = 0u;
  uint64_t     MinAddress1 = MinAddress0;
  NTSTATUS     Nt0 = 0;
  NTSTATUS     Nt1 = 0;
  DWORD        Ms0 = 0u;
  DWORD        Ms1 = 0u;
  DWORD        Ms = 0u;
  VP_RGA3_MC_STATE B;
  VP_RGA3_MC_STATE A;
  int          HaveB;
  int          HaveA;
  int          Stop[2];
  int          Sent[2];
  int          GuardOk;
  int          CmpOk = 1;
  uint32_t     BadCtx = 0u;
  int          BadCmp = 0;
  uint32_t     BadOff = 0u;
  uint32_t     I;
  uint32_t     C;
  int          Rg1Delta;
  int          SubmitDelta;
  int          PairDelta;
  VPD_FRAME_RESULT R;
  size_t       Len;

  memset(&C0, 0, sizeof(C0));
  memset(&C1, 0, sizeof(C1));
  memset(&R, 0, sizeof(R));
  App[0] = A0;
  App[1] = A1;
  Ctx[0] = &C0;
  Ctx[1] = &C1;
  Stop[0] = Stop[1] = 0;
  Sent[0] = Sent[1] = 0;

  /* 第二个上下文另开一份适配器、设备、上下文与命令缓冲（与两核组的 B 设备同一写法）。 */
  if (VpRga3OpenApp(A1, LuidArg, A0->TimeoutMs, NodeOrdinal, Why, Cap) == 0) {
    return 0;
  }
  if (VpdReservation(A1, &ResvStart, &ResvSize) != 0) {
    MinAddress1 = MinAddress0;                   /* 预留区读不到时用 A0 的下界（同进程同预留区） */
  } else if (ResvSize != 0u) {
    MinAddress1 = (ResvStart + ResvSize > VPD_LOW_ADDRESS) ? (ResvStart + ResvSize) : VPD_LOW_ADDRESS;
  }
  if (VpRga3CtxSetup(A0, &C0, VP_RGA3_DUAL_W, VP_RGA3_DUAL_H, VP_RGA3_DUAL_STRIDE, MinAddress0,
                     "rga3 dual ctx0") == 0) {
    snprintf(Why, Cap, "context 0 could not be prepared (see the INFO lines above)");
    VpRga3CloseApp(A1);
    return 0;
  }
  if (VpRga3CtxSetup(A1, &C1, VP_RGA3_DUAL_W, VP_RGA3_DUAL_H, VP_RGA3_DUAL_STRIDE, MinAddress1,
                     "rga3 dual ctx1") == 0) {
    snprintf(Why, Cap, "context 1 could not be prepared (see the INFO lines above)");
    VpRga3CtxDown(A0, &C0);
    VpRga3CloseApp(A1);
    return 0;
  }

  /* 提交前的读数；读不到第 9 版时只判逐字节比对（INFO 在判定处写）。 */
  HaveB = VpRga3StateV9Mc(A0, &B);

  /* 交替提交：ctx0 一笔、ctx1 一笔，不等完成。第一个上下文的作业在途时第二个上下文的第一笔
     进另一核（docs/video/engine/multicore/design.md 的提交时选择引擎），这正是本项要证明的。 */
  for (I = 0u; I < VP_RGA3_DUAL_RUNS; I++) {
    for (C = 0u; C < 2u; C++) {
      if (Stop[C] != 0) {
        continue;
      }
      if (VpRga3Send(App[C], Ctx[C], &Ctx[C]->Sp, (C == 0u) ? &Nt0 : &Nt1) == 0) {
        Sent[C] = 0;
        Stop[C] = 1;
        if (((C == 0u) ? Nt0 : Nt1) == VP_RGA3_NT_GPU_EXCEPTION) {
          Stop[1 - C] = 1;                       /* 设备已出错：另一上下文不再提交 */
          Info("rga3 dual: the device of context %u was put into the error state (nt=%s); no further submission "
               "on either context", (unsigned)C, NtStr((C == 0u) ? Nt0 : Nt1));
        }
      } else {
        Sent[C] = 1;
      }
    }
    if ((Stop[0] != 0) && (Stop[1] != 0)) {
      break;
    }
  }

  /* 等两个上下文的最后一个栅栏：有一个没到点时整个目的块都不可信，记为这项失败。 */
  for (C = 0u; C < 2u; C++) {
    if (Ctx[C]->FenceValue == 0u) {
      continue;
    }
    Ms = 0u;
    if (VpdFenceWait(App[C], Ctx[C]->hFence, Ctx[C]->FenceValue, &Ms) == 0) {
      CmpOk = 0;
      BadCtx = C;
      BadCmp = -1;
      if (C == 0u) {
        Ms0 = Ms;
      } else {
        Ms1 = Ms;
      }
    } else if (C == 0u) {
      Ms0 = Ms;
    } else {
      Ms1 = Ms;
    }
  }

  /* 16 个目的块逐字节比对（源块里有同一份图样，直接拿它当期望）。 */
  Info("rga3 dual: fence waits %lu ms (ctx0), %lu ms (ctx1); 16 destinations are compared byte for byte",
       (unsigned long)Ms0, (unsigned long)Ms1);
  for (C = 0u; (C < 2u) && (CmpOk != 0); C++) {
    uint32_t Off = 0xFFFFFFFFu;
    int      Cmp = VpRga3Classify((const uint8_t *)Ctx[C]->Src.Cpu, (const uint8_t *)Ctx[C]->Dst.Cpu,
                                  VP_RGA3_DUAL_W, VP_RGA3_DUAL_H, VP_RGA3_DUAL_STRIDE, &Off);

    if (Cmp != VP_RGA3_CMP_OK) {
      CmpOk = 0;
      BadCtx = C;
      BadCmp = Cmp;
      BadOff = Off;
      break;
    }
  }
  GuardOk = 1;
  for (C = 0u; C < 2u; C++) {
    GuardOk = GuardOk & VpdGuardCheck(&Ctx[C]->Src, (C == 0u) ? "rga3 dual ctx0 src" : "rga3 dual ctx1 src",
                                      0xFFFFFFFFu, &R);
    GuardOk = GuardOk & VpdGuardCheck(&Ctx[C]->Dst, (C == 0u) ? "rga3 dual ctx0 dst" : "rga3 dual ctx1 dst",
                                      0xFFFFFFFFu, &R);
  }

  /* 提交后的读数与两核增量。 */
  HaveA = VpRga3StateV9Mc(A0, &A);
  Rg1Delta = 0;
  SubmitDelta = 0;
  PairDelta = 0;
  if ((HaveB != 0) && (HaveA != 0)) {
    Rg1Delta = (int)(uint32_t)(A.Rg1Start - B.Rg1Start);
    SubmitDelta = (int)(uint32_t)(A.Rg1Submit - B.Rg1Submit);
    PairDelta = (int)(uint32_t)(A.RgMcPairStart - B.RgMcPairStart);
    Info("rga3 dual: Rg0Start %u->%u, Rg1Submit %u->%u (+%d), Rg1Start %u->%u (+%d), Rg1InflightMax %u, "
         "RgMcNodeInflightMax %u, Rg1Node %u, RgMcPairStart %u->%u (+%d)",
         (unsigned)B.Rg0Start, (unsigned)A.Rg0Start, (unsigned)B.Rg1Submit, (unsigned)A.Rg1Submit, SubmitDelta,
         (unsigned)B.Rg1Start, (unsigned)A.Rg1Start, Rg1Delta, (unsigned)A.Rg1InflightMax,
         (unsigned)A.RgMcNodeInflightMax, (unsigned)A.Rg1Node, (unsigned)B.RgMcPairStart,
         (unsigned)A.RgMcPairStart, PairDelta);
    if (A.RgMcNodeInflightMax < 2u) {
      Info("rga3 dual: the load never queued two jobs at once (RgMcNodeInflightMax %u), two-core overlap was not "
           "reachable this round; RgMcPairStart is not judged", (unsigned)A.RgMcNodeInflightMax);
    }
  } else {
    Info("rga3 dual: VIDEO_STATE version %u (before) / %u (after) has no readable RGA3 sections; the two-core "
         "counters are not judged, only the byte comparison", (unsigned)B.Version, (unsigned)A.Version);
  }

  /* 收尾。 */
  VpRga3CtxDown(A0, &C0);
  VpRga3CtxDown(A1, &C1);
  VpRga3CloseApp(A1);

  /* 判定：提交与栅栏 → 逐字节比对 → 护栏 → 两核增量（读得到时）。 */
  if ((Sent[0] == 0) || (Sent[1] == 0)) {
    C = (Sent[0] == 0) ? 0u : 1u;
    if (((C == 0u) ? Nt0 : Nt1) == 0) {
      snprintf(Why, Cap, "context %u submitted no job (the other context's device was put into the error state)",
               (unsigned)C);
    } else {
      snprintf(Why, Cap, "context %u: the first submission returned %s", (unsigned)C,
               NtStr((C == 0u) ? Nt0 : Nt1));
    }
    return 0;
  }
  if (CmpOk == 0) {
    if (BadCmp < 0) {
      snprintf(Why, Cap, "the fence of context %u did not arrive; the output cannot be trusted", (unsigned)BadCtx);
    } else if (BadCmp == VP_RGA3_CMP_OTHER) {
      snprintf(Why, Cap, "context %u: %s: first differing byte at offset %u", (unsigned)BadCtx,
               VpRga3CmpName(BadCmp), (unsigned)BadOff);
    } else {
      snprintf(Why, Cap, "context %u: %s", (unsigned)BadCtx, VpRga3CmpName(BadCmp));
    }
    return 0;
  }
  if (GuardOk == 0) {
    snprintf(Why, Cap, "a guard page changed (see the INFO line above)");
    return 0;
  }
  if ((HaveB != 0) && (HaveA != 0)) {
    Len = 0u;
    Why[0] = '\0';
    if (Rg1Delta == 0) {
      /* 按 Rg1Submit 分档：提交没进核 1（分派没选它，可用性与深度看驱动侧的 dispatch 行）与
         作业进了核 1 却没启动（驱动侧）是两件事。 */
      if (SubmitDelta == 0) {
        Len += (size_t)snprintf(Why + Len, Cap - Len,
                                "Rg1Submit +0 and Rg1Start +0 (the dispatch never picked core 1: its usability and "
                                "the queue depth are in the driver's \"vdec: node <n> dispatch <k>:\" line)");
      } else {
        Len += (size_t)snprintf(Why + Len, Cap - Len,
                                "Rg1Start +0 with Rg1Submit +%d (jobs entered core 1 but none started, driver side)",
                                SubmitDelta);
      }
    }
    /* 轻载下两笔作业从没同时在途时，RgMcPairStart +0 是可达性问题、不是失败。 */
    if ((PairDelta == 0) && (A.RgMcNodeInflightMax >= 2u)) {
      Len += (size_t)snprintf(Why + Len, Cap - Len, "%sRgMcPairStart +0 (the two cores never ran at the same time, "
                              "RgMcNodeInflightMax %u)", (Len != 0u) ? "; " : "",
                              (unsigned)A.RgMcNodeInflightMax);
    }
    if (Len != 0u) {
      return 0;
    }
  }
  return 1;
}

/* 按名字找 "RGA3" 节点：A 上从节点序 1 起逐个查元数据，记下名字为 "RGA3" 的第一个与它的引擎
   类型。找到之前把已读到的节点列进 List（找不到时调用方写进 SKIP 行）。返回 1 = 找到
   （*OrdOut、*EngOut 已填）；0 = 没有这个名字的节点或适配器没开。 */
static int
VpRga3FindNode (APP *A, UINT *OrdOut, UINT *EngOut, char *List, size_t ListCap)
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
  for (Ord = 1u; Ord < VP_RGA3_NODE_SCAN_MAX; Ord++) {
    int N;

    if (QueryNode(A, Ord, Name, sizeof(Name), &Eng) == 0) {
      break;
    }
    if (strcmp(Name, RKG_VID_NODE_NAME_STR_RGA3) == 0) {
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

/* 三个 -rga3* 组共用的开头：打开适配器、按名字找 "RGA3" 节点并核对引擎类型，再按完整的次序
   （设备、单元 7 的上下文、命令缓冲）重开。返回 1 = A 已是完整的一份 APP，*NodeOrd 回找到的
   节点序；0 = 整组到此结束（SKIP 行或 ITEM 失败行已写出，原因在 Why），调用方收尾并返回。
   Group 是组名（SKIP 行与 ITEM 名的前缀）。 */
static int
VpRga3GroupOpen (APP *A, const char *LuidArg, DWORD TimeoutMs, const char *Group, UINT *NodeOrd,
                 char *Why, size_t Cap)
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
    VpRga3SkipLine(Skip);
    return 0;
  }

  /* 按名字找节点；找不到时把沿途读到的节点列进 SKIP 行。 */
  if (VpRga3FindNode(A, &Ord, &Eng, List, sizeof(List)) == 0) {
    snprintf(Skip, sizeof(Skip), "%s: no node named RGA3 (nodes: %s)", Group,
             (List[0] != '\0') ? List : "none after node 0");
    VpRga3SkipLine(Skip);
    VpRga3CloseApp(A);
    return 0;
  }
  *NodeOrd = Ord;
  Info("rga3: node %u is named \"%s\" with engine type %u (want %u = DXGK_ENGINE_TYPE_VIDEO_PROCESSING)",
       (unsigned)Ord, RKG_VID_NODE_NAME_STR_RGA3, (unsigned)Eng,
       (unsigned)DXGK_ENGINE_TYPE_VIDEO_PROCESSING);
  if (Eng != (UINT)DXGK_ENGINE_TYPE_VIDEO_PROCESSING) {
    snprintf(Why, Cap, "node %u is named RGA3 but its engine type is %u, want %u (VIDEO_PROCESSING)",
             (unsigned)Ord, (unsigned)Eng, (unsigned)DXGK_ENGINE_TYPE_VIDEO_PROCESSING);
    VpRga3Item(Item, 0, Why);
    VpRga3CloseApp(A);
    return 0;
  }
  /* 找节点的这一次打开只用了适配器：先收尾，再按完整的次序（设备、上下文、命令缓冲）重开。 */
  VpRga3CloseApp(A);
  if (VpRga3OpenApp(A, LuidArg, TimeoutMs, Ord, Why, Cap) == 0) {
    VpRga3Item(Item, 0, Why);
    VpRga3CloseApp(A);
    return 0;
  }
  return 1;
}

/* 三个 -rga3* 组共用的预留区读数：MinAddress 回分配的下界（预留区之后，照解码探针的同一
   规则）。返回 1 = 读到（ResvStart、ResvSize 已填）；0 = 0xE02 读不到，ITEM 名 Item 的失败行
   已写出（管理级的原因在行里），调用方收尾并返回。 */
static int
VpRga3Reservation (APP *A, uint64_t *ResvStart, uint64_t *ResvSize, uint64_t *MinAddress, const char *Item)
{
  if (VpdReservation(A, ResvStart, ResvSize) == 0) {
    VpRga3Item(Item, 0, "the reservation cannot be read (Escape 0xE02 is admin-level, run this elevated)");
    return 0;
  }
  *MinAddress = ((*ResvSize != 0u) && (*ResvStart + *ResvSize > VPD_LOW_ADDRESS)) ? (*ResvStart + *ResvSize)
                                                                                : VPD_LOW_ADDRESS;
  return 1;
}

/* -rga3 组：单独运行（main 保证），不依赖节点 1 的前提。返回本组的 SKIP 行数供 RESULT 行。 */
static int
VpRunRga3 (const char *LuidArg, DWORD TimeoutMs)
{
  static APP A0;
  static APP A1;
  VP_RGA3_CTX C0;
  char       Why[512];
  UINT       Rga3Ord = 0u;
  uint32_t   Ver = 0u;
  uint32_t   Rg0Start = 0u;
  uint32_t   Rg1Start = 0u;
  uint32_t   Rg1Node = 0u;
  uint32_t   PairStart = 0u;
  uint64_t   ResvStart = 0u;
  uint64_t   ResvSize = 0u;
  uint64_t   MinAddress;
  int        HaveState;
  int        CopyOk;

  memset(&A0, 0, sizeof(A0));
  memset(&A1, 0, sizeof(A1));
  memset(&C0, 0, sizeof(C0));

  if (VpRga3GroupOpen(&A0, LuidArg, TimeoutMs, "rga3", &Rga3Ord, Why, sizeof(Why)) == 0) {
    return g_rga3Skip;
  }
  Info("rga3: node %u, unit %u context 0x%X; src/dst blocks map after the reservation, before 0x%llX",
       (unsigned)Rga3Ord, (unsigned)RKG_VID_SUB_UNIT_RGA3, (unsigned)A0.hContext,
       (unsigned long long)VPD_TOP_ADDRESS);

  /* 0xE08 第 9 版的读数：Rg1Node 为 0 时两核项跳过（核 1 不在节点的引擎集合里）。 */
  HaveState = VpRga3StateV9(&A0, &Ver, &Rg0Start, &Rg1Start, &Rg1Node, &PairStart);
  if (HaveState != 0) {
    Info("rga3: VIDEO_STATE version %u: Rg0Start %u, Rg1Start %u, Rg1Node %u, RgMcPairStart %u", (unsigned)Ver,
         (unsigned)Rg0Start, (unsigned)Rg1Start, (unsigned)Rg1Node, (unsigned)PairStart);
  } else {
    Info("rga3: VIDEO_STATE has no readable RGA3 sections (version %u); the two-core counters are not judged",
         (unsigned)Ver);
  }

  /* 分配的下界：预留区之后（照解码探针的同一规则）。 */
  if (VpRga3Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "rga3 copy 128x64") == 0) {
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  /* copy 项。 */
  CopyOk = VpRga3RunCopy(&A0, &C0, MinAddress, Why, sizeof(Why));
  VpRga3Item("rga3 copy 128x64", CopyOk, Why);

  /* dual 项。 */
  if ((HaveState != 0) && (Rg1Node == 0u)) {
    VpRga3SkipLine("rga3 dual: one engine");
  } else {
    int DualOk = VpRga3RunDual(&A0, &A1, LuidArg, Rga3Ord, MinAddress, Why, sizeof(Why));

    VpRga3Item("rga3 dual 1280x720", DualOk, Why);
  }

  VpRga3CloseApp(&A0);
  return g_rga3Skip;
}

/* -rga3 -load <秒>：在 RGA3 节点上持续提交 128x64 拷贝作业 Seconds 秒（每笔完成后歇 5 ms，远小于空闲时限 100 ms，
   持续占住 RGA3 与共享域 PD_VDPU 而不占满 CPU）。第一笔提交并核对通过后立即写 `INFO load: rga3 active ...` 并刷新
   stdout；循环结束再核对一次护栏与逐字节读回。返回本组的 SKIP 行数供 RESULT 行。 */
static int
VpRunRga3Load (const char *LuidArg, DWORD TimeoutMs, uint32_t Seconds)
{
  static APP       A0;
  VP_RGA3_CTX      C0;
  VPD_FRAME_RESULT R;
  char             Why[512];
  UINT             Rga3Ord = 0u;
  uint64_t         ResvStart = 0u;
  uint64_t         ResvSize = 0u;
  uint64_t         MinAddress = 0u;
  ULONGLONG        Start;
  ULONGLONG        ElapsedMs;
  uint64_t         Jobs = 0u;
  uint64_t         FenceTotal = 0u;
  DWORD            FenceMax = 0u;
  DWORD            Ms = 0u;
  NTSTATUS         Nt = 0;
  uint32_t         Off = 0xFFFFFFFFu;
  int              GuardOk;
  int              Cmp;
  int              Ok = 1;

  memset(&A0, 0, sizeof(A0));
  memset(&C0, 0, sizeof(C0));
  memset(&R, 0, sizeof(R));
  Why[0] = '\0';

  if (VpRga3GroupOpen(&A0, LuidArg, TimeoutMs, "rga3", &Rga3Ord, Why, sizeof(Why)) == 0) {
    return g_rga3Skip;
  }
  if (VpRga3Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "rga3 load") == 0) {
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }
  if (VpRga3CtxSetup(&A0, &C0, VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, MinAddress, "rga3 load") == 0) {
    VpRga3Item("rga3 load", 0, "the context could not be prepared (see the INFO lines above)");
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  /* 第一笔提交与完整读回核对：通过即证明 RGA3 已上电且通路正常，随即打出 active 行并刷新 stdout */
  if (VpRga3Send(&A0, &C0, &C0.Sp, &Nt) == 0) {
    snprintf(Why, sizeof(Why), "initial submit returned %s%s", NtStr(Nt),
             (Nt == VP_RGA3_NT_GPU_EXCEPTION) ? " (STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE)" : "");
    Ok = 0;
  } else if (VpdFenceWait(&A0, C0.hFence, C0.FenceValue, &Ms) == 0) {
    snprintf(Why, sizeof(Why), "initial fence %llu not reached within %u ms (waited %lu ms)",
             (unsigned long long)C0.FenceValue, (unsigned)VPD_FRAME_MS, (unsigned long)Ms);
    Ok = 0;
  } else {
    Jobs = 1u;
    FenceTotal = Ms;
    FenceMax = Ms;
    GuardOk = VpdGuardCheck(&C0.Src, "rga3 load src", 0xFFFFFFFFu, &R) &
              VpdGuardCheck(&C0.Dst, "rga3 load dst", 0xFFFFFFFFu, &R);
    if (GuardOk == 0) {
      snprintf(Why, sizeof(Why), "initial guard page changed (see the INFO line above)");
      Ok = 0;
    } else {
      Cmp = VpRga3Classify((const uint8_t *)C0.Src.Cpu, (const uint8_t *)C0.Dst.Cpu,
                           VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, &Off);
      if (Cmp != VP_RGA3_CMP_OK) {
        snprintf(Why, sizeof(Why), "initial readback %s (offset %u)", VpRga3CmpName(Cmp), (unsigned)Off);
        Ok = 0;
      }
    }
  }

  if (Ok != 0) {
    printf("INFO load: rga3 active %ux%u, %u s, pid %lu\n", (unsigned)VP_RGA3_COPY_W, (unsigned)VP_RGA3_COPY_H,
           (unsigned)Seconds, (unsigned long)GetCurrentProcessId());
    fflush(stdout);
    Start = GetTickCount64();
    while ((GetTickCount64() - Start) < (ULONGLONG)Seconds * 1000ull) {
      Ms = 0u;
      if (VpRga3Send(&A0, &C0, &C0.Sp, &Nt) == 0) {
        snprintf(Why, sizeof(Why), "job %llu submit returned %s%s", (unsigned long long)(Jobs + 1u), NtStr(Nt),
                 (Nt == VP_RGA3_NT_GPU_EXCEPTION) ? " (STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE)" : "");
        Ok = 0;
        break;
      }
      if (VpdFenceWait(&A0, C0.hFence, C0.FenceValue, &Ms) == 0) {
        snprintf(Why, sizeof(Why), "job %llu fence %llu not reached within %u ms (waited %lu ms)",
                 (unsigned long long)(Jobs + 1u), (unsigned long long)C0.FenceValue, (unsigned)VPD_FRAME_MS,
                 (unsigned long)Ms);
        Ok = 0;
        break;
      }
      Jobs++;
      FenceTotal += Ms;
      if (Ms > FenceMax) {
        FenceMax = Ms;
      }
      Sleep(5u);
    }
    ElapsedMs = GetTickCount64() - Start;
    if (Ok != 0) {
      GuardOk = VpdGuardCheck(&C0.Src, "rga3 load src", 0xFFFFFFFFu, &R) &
                VpdGuardCheck(&C0.Dst, "rga3 load dst", 0xFFFFFFFFu, &R);
      if (GuardOk == 0) {
        snprintf(Why, sizeof(Why), "final guard page changed (see the INFO line above)");
        Ok = 0;
      } else {
        Off = 0xFFFFFFFFu;
        Cmp = VpRga3Classify((const uint8_t *)C0.Src.Cpu, (const uint8_t *)C0.Dst.Cpu,
                             VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, &Off);
        if (Cmp != VP_RGA3_CMP_OK) {
          snprintf(Why, sizeof(Why), "final readback %s (offset %u)", VpRga3CmpName(Cmp), (unsigned)Off);
          Ok = 0;
        }
      }
    }
    Info("load: rga3 finished %llu job(s) in %llu ms (fence total %llu ms, max %lu ms)",
         (unsigned long long)Jobs, (unsigned long long)ElapsedMs, (unsigned long long)FenceTotal,
         (unsigned long)FenceMax);
  }

  VpRga3CtxDown(&A0, &C0);
  VpRga3CloseApp(&A0);
  VpRga3Item("rga3 load", Ok, Why);
  return g_rga3Skip;
}

/* ---- -rga3reject：单元 7 校验的五张坏表 ------------------------------------------------------------------------ */

/* 五种坏表的 ITEM 名，下标与 VpRga3BadBuild 的 Kind 相同。 */
static const char *const k_vpRga3BadItem[VP_RGA3_BAD_COUNT] = {
  "rga3reject drop-1bc",     /* FORMAT，字段 entry.cmd_regs */
  "rga3reject rsvd-1bc",     /* FORMAT，字段 entry.reserved_1bc */
  "rga3reject fmt-0x501",    /* FORMAT（头的格式号） */
  "rga3reject unit-6",       /* UNIT（头的单元号） */
  "rga3reject iova-resv"     /* IOVA_RESV（0x1B0 落进本进程的预留区） */
};

/* 一张坏表加一张好表：坏表必须被拒——提交返回 SUCCESS、完成栅栏照常推进、目的块没有写出、
   0xE08 两核 Reject 的合计增量加一；随后同一上下文再提交一张好表，目的块逐字节比对仍 PASS。
   C 的源与目的块与好表（C->Sp）已在 VpRga3CtxSetup 备好。返回 1 = 全部成立；0 = 有不符，
   Why 写第一处（坏表与好表两步各带读数）。 */
static int
VpRga3RunRejectCase (APP *A, VP_RGA3_CTX *C, const RKG_VID_SUB_PRIV *Bad, char *Why, size_t Cap)
{
  VPD_FRAME_RESULT R;
  VP_RGA3_CORES    Before;
  VP_RGA3_CORES    After;
  uint32_t         VerB = 0u;
  uint32_t         VerA = 0u;
  uint32_t         Off = 0xFFFFFFFFu;
  NTSTATUS         Nt = 0;
  DWORD            Ms = 0u;
  int              HaveB;
  int              HaveA;
  int              GuardOk;
  int              Cmp;

  memset(&R, 0, sizeof(R));

  /* 坏表的一步：目的块重新填 0xCD，之后它必须仍是 0xCD（表被拒，作业没有跑）。 */
  memset(C->Dst.Cpu, VP_RGA3_FILL_BYTE, (size_t)VP_RGA3_COPY_STRIDE * VP_RGA3_COPY_H);
  HaveB = VpRga3StateCores(A, &VerB, &Before);
  if (VpRga3Send(A, C, Bad, &Nt) == 0) {
    snprintf(Why, Cap, "the bad table's submission returned %s; a refused submission must return STATUS_SUCCESS",
             NtStr(Nt));
    return 0;
  }
  if (VpdFenceWait(A, C->hFence, C->FenceValue, &Ms) == 0) {
    snprintf(Why, Cap, "fence %llu not reached within %u ms after the bad table (signal accepted, waited %lu ms)",
             (unsigned long long)C->FenceValue, (unsigned)VPD_FRAME_MS, (unsigned long)Ms);
    return 0;
  }
  Cmp = VpRga3Classify((const uint8_t *)C->Src.Cpu, (const uint8_t *)C->Dst.Cpu,
                       VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, &Off);
  if (Cmp != VP_RGA3_CMP_UNCHANGED) {
    Info("rga3reject: the destination changed although the table must be refused: %s (first differing byte at "
         "offset %u)", VpRga3CmpName(Cmp), (unsigned)Off);
    snprintf(Why, Cap, "the destination changed although the table must be refused (readback %s, first differing "
             "byte at offset %u)", VpRga3CmpName(Cmp), (unsigned)Off);
    return 0;
  }
  HaveA = VpRga3StateCores(A, &VerA, &After);
  if ((HaveB == 0) || (HaveA == 0)) {
    snprintf(Why, Cap, "VIDEO_STATE has no readable RGA3 sections (version %u before, %u after); the reject "
             "counters cannot be judged", (unsigned)VerB, (unsigned)VerA);
    return 0;
  }
  if (VpRga3RejectDelta(Before.Reject[0], Before.Reject[1], After.Reject[0], After.Reject[1], 1u) == 0) {
    snprintf(Why, Cap, "the reject counters went Rg0 %u->%u, Rg1 %u->%u; the refused table must add exactly 1 to "
             "the sum", (unsigned)Before.Reject[0], (unsigned)After.Reject[0], (unsigned)Before.Reject[1],
             (unsigned)After.Reject[1]);
    return 0;
  }

  /* 好表的一步：提交之后目的块逐字节比对、护栏不变（拷贝仍 PASS）。 */
  Nt = 0;
  if (VpRga3Send(A, C, &C->Sp, &Nt) == 0) {
    snprintf(Why, Cap, "the good table after the refused one returned %s", NtStr(Nt));
    return 0;
  }
  if (VpdFenceWait(A, C->hFence, C->FenceValue, &Ms) == 0) {
    snprintf(Why, Cap, "the good table's fence %llu not reached within %u ms", (unsigned long long)C->FenceValue,
             (unsigned)VPD_FRAME_MS);
    return 0;
  }
  GuardOk = VpdGuardCheck(&C->Src, "rga3reject good src", 0xFFFFFFFFu, &R) &
            VpdGuardCheck(&C->Dst, "rga3reject good dst", 0xFFFFFFFFu, &R);
  Cmp = VpRga3Classify((const uint8_t *)C->Src.Cpu, (const uint8_t *)C->Dst.Cpu,
                       VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, &Off);
  if (GuardOk == 0) {
    snprintf(Why, Cap, "a guard page changed (see the INFO line above)");
    return 0;
  }
  if (Cmp != VP_RGA3_CMP_OK) {
    if (Cmp == VP_RGA3_CMP_OTHER) {
      const uint8_t *E = (const uint8_t *)C->Src.Cpu + Off;
      const uint8_t *G = (const uint8_t *)C->Dst.Cpu + Off;

      snprintf(Why, Cap, "the good table after the refused one does not pass: %s: first differing byte at offset "
               "%u: want %02X %02X %02X %02X, got %02X %02X %02X %02X", VpRga3CmpName(Cmp), (unsigned)Off,
               E[0], E[1], E[2], E[3], G[0], G[1], G[2], G[3]);
    } else {
      snprintf(Why, Cap, "the good table after the refused one does not pass: %s", VpRga3CmpName(Cmp));
    }
    return 0;
  }
  return 1;
}

/* -rga3reject 组：单独运行（main 保证），照 -rga3 的先例自带适配器、设备、单元 7 的上下文与
   命令缓冲。判据是"提交被拒"（栅栏照常推进、两核 Reject 的合计增量等于被拒的条数）；内核日志
   的条目级拒绝行（字段名 entry.cmd_regs、entry.reserved_1bc 等）另在板上核对，本组不读日志。
   返回本组的 SKIP 行数供 RESULT 行。 */
static int
VpRunRga3Reject (const char *LuidArg, DWORD TimeoutMs)
{
  static APP       A0;
  VP_RGA3_CTX      C;
  RKG_VID_SUB_PRIV Bad;
  VP_RGA3_CORES    Start;
  char             Why[512];
  UINT             Rga3Ord = 0u;
  uint32_t         Ver = 0u;
  uint32_t         ResvVa = VP_RGA3_BAD_NO_RESV;
  uint64_t         ResvStart = 0u;
  uint64_t         ResvSize = 0u;
  uint64_t         MinAddress = 0u;
  uint32_t         K;
  int              HaveState;

  memset(&A0, 0, sizeof(A0));
  memset(&C, 0, sizeof(C));
  memset(&Bad, 0, sizeof(Bad));
  memset(&Start, 0, sizeof(Start));

  if (VpRga3GroupOpen(&A0, LuidArg, TimeoutMs, "rga3reject", &Rga3Ord, Why, sizeof(Why)) == 0) {
    return g_rga3Skip;
  }
  if (VpRga3Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "rga3reject prepare") == 0) {
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }
  if (ResvSize != 0u) {
    ResvVa = (uint32_t)(ResvStart + ResvSize / 2u);  /* 预留区中段：2 MiB 对齐的基址加一半长度 */
  }

  /* 0xE08 两核段的可读性：读不到时五项的判据都不成立（提交返回码与栅栏对拒绝与接受不分），
     不发坏表，整组结束。 */
  HaveState = VpRga3StateCores(&A0, &Ver, &Start);
  if (HaveState == 0) {
    snprintf(Why, sizeof(Why), "VIDEO_STATE has no readable RGA3 sections (version %u); the reject counters "
             "cannot be judged", (unsigned)Ver);
    VpRga3Item("rga3reject state", 0, Why);
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  /* 好表的一个上下文：源与目的块、栅栏与 48 条写表；五种坏表都以这份 Good 为底只改一处。 */
  Info("rga3reject: node %u, unit %u context 0x%X; reservation [%llX, %llX), iova-resv uses 0x%X; VIDEO_STATE "
       "version %u: Rg0Reject %u, Rg1Reject %u", (unsigned)Rga3Ord, (unsigned)RKG_VID_SUB_UNIT_RGA3,
       (unsigned)A0.hContext, (unsigned long long)ResvStart, (unsigned long long)(ResvStart + ResvSize),
       (unsigned)ResvVa, (unsigned)Ver, (unsigned)Start.Reject[0], (unsigned)Start.Reject[1]);
  if (VpRga3CtxSetup(&A0, &C, VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, MinAddress,
                     "rga3reject good") == 0) {
    VpRga3Item("rga3reject prepare", 0, "the context could not be prepared (see the INFO lines above)");
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  for (K = 0u; K < VP_RGA3_BAD_COUNT; K++) {
    if ((K == VP_RGA3_BAD_IOVA_RESV) && (ResvSize == 0u)) {
      VpRga3SkipLine("rga3reject iova-resv: the process has no kernel reservation (ResvSize = 0); the rule "
                     "cannot be observed");
      continue;
    }
    Why[0] = '\0';
    if ((VpRga3BadBuild(K, &C.Sp, ResvVa, &Bad) == 0) ||
        (VpRga3RunRejectCase(&A0, &C, &Bad, Why, sizeof(Why)) == 0)) {
      if (Why[0] == '\0') {
        snprintf(Why, sizeof(Why), "VpRga3BadBuild(%u) refused the build (ResvVa 0x%X)", (unsigned)K,
                 (unsigned)ResvVa);
      }
      VpRga3Item(k_vpRga3BadItem[K], 0, Why);
    } else {
      VpRga3Item(k_vpRga3BadItem[K], 1, "");
    }
  }

  VpRga3CtxDown(&A0, &C);
  VpRga3CloseApp(&A0);
  return g_rga3Skip;
}

/* ---- -rga3fault：没有映射的输出地址与按核的复位隔离 ----------------------------------------------------------- */

/* 复位是异步的：栅栏到点（作业按故障上报）时复位工作项可能还没把 Reset 计上（它在复位开始时
   计数，CRU 复位的轮询最长约 100 ms）。栅栏之后按这个间隔轮询两核段。 */
#define VP_RGA3_FAULT_POLL_MS  20u
#define VP_RGA3_FAULT_WAIT_MS  2000u

/* 一轮故障：C 在 A 上提交一张肇事表（0x1B0 指向没有映射的 BadVa），等栅栏（作业以故障或失败
   结束、不挂死），再在两秒内轮询 0xE08 两核段等复位计上，判肇事核的 Fault 与 Reset 各加 1、
   另一核的 Fail、Fault、Reset 三项不变（VpRga3RoundOk）。*Core 回肇事核号（0、1，分不出时
   -1）。返回 1 = 全部成立。 */
static int
VpRga3RunFaultRound (APP *A, VP_RGA3_CTX *C, uint32_t BadVa, int *Core, char *Why, size_t Cap)
{
  RKG_VID_SUB_PRIV Bad;
  VP_RGA3_CORES    Before;
  VP_RGA3_CORES    After;
  uint32_t         VerB = 0u;
  uint32_t         VerA = 0u;
  NTSTATUS         Nt = 0;
  DWORD            Ms = 0u;
  DWORD            Deadline;
  int              HaveB;
  int              HaveA;

  *Core = -1;
  HaveB = VpRga3StateCores(A, &VerB, &Before);
  if (VpRga3FaultBuild(&C->Sp, BadVa, &Bad) == 0) {
    snprintf(Why, Cap, "VpRga3FaultBuild refused the bad address 0x%X", (unsigned)BadVa);
    return 0;
  }
  if (VpRga3Send(A, C, &Bad, &Nt) == 0) {
    snprintf(Why, Cap, "the faulting table's submission returned %s", NtStr(Nt));
    return 0;
  }
  if (VpdFenceWait(A, C->hFence, C->FenceValue, &Ms) == 0) {
    snprintf(Why, Cap, "fence %llu not reached within %u ms after the faulting table (signal accepted, waited "
             "%lu ms): the job neither ended nor was reported", (unsigned long long)C->FenceValue,
             (unsigned)VPD_FRAME_MS, (unsigned long)Ms);
    return 0;
  }
  Deadline = GetTickCount() + VP_RGA3_FAULT_WAIT_MS;
  for (;;) {
    HaveA = VpRga3StateCores(A, &VerA, &After);
    if (HaveA != 0) {
      *Core = VpRga3FaultCoreOf(Before.Fault[0], After.Fault[0], Before.Fault[1], After.Fault[1]);
      if ((*Core >= 0) && ((After.Reset[*Core] - Before.Reset[*Core]) == 1u)) {
        break;
      }
    }
    if ((long)(Deadline - GetTickCount()) <= 0) {
      break;
    }
    Sleep(VP_RGA3_FAULT_POLL_MS);
  }
  if ((HaveB == 0) || (HaveA == 0)) {
    snprintf(Why, Cap, "VIDEO_STATE has no readable RGA3 sections (version %u before, %u after); the per-core "
             "fault counters cannot be judged", (unsigned)VerB, (unsigned)VerA);
    return 0;
  }
  if (VpRga3RoundOk(*Core, &Before, &After) == 0) {
    snprintf(Why, Cap, "fault isolation: core %s (Rg0 fault %u->%u reset %u->%u fail %u->%u, Rg1 fault %u->%u "
             "reset %u->%u fail %u->%u); want the faulting core's fault and reset +1 and the other core's fail, "
             "fault and reset unchanged",
             (*Core < 0) ? "?" : ((*Core == 0) ? "0" : "1"),
             (unsigned)Before.Fault[0], (unsigned)After.Fault[0], (unsigned)Before.Reset[0],
             (unsigned)After.Reset[0], (unsigned)Before.Fail[0], (unsigned)After.Fail[0],
             (unsigned)Before.Fault[1], (unsigned)After.Fault[1], (unsigned)Before.Reset[1],
             (unsigned)After.Reset[1], (unsigned)Before.Fail[1], (unsigned)After.Fail[1]);
    return 0;
  }
  return 1;
}

/* -rga3fault 的 round2 项：A1 的上下文先提交一个 1280x720 的好作业占住先选中的核（不等完成），
   A0 的上下文随即提交肇事作业——分派规则把在途数为 0 的上下文送进队列较短的引擎，肇事作业落在
   另一核。判 A1 的好作业完成、肇事一轮的隔离（VpRga3RunFaultRound）与肇事核和 round1 项不同
   （两核各一次）。 */
static int
VpRga3RunFaultRound2 (APP *A0, APP *A1, VP_RGA3_CTX *C0, VP_RGA3_CTX *C1, uint32_t BadVa, int Core1,
                      int *Core2, char *Why, size_t Cap)
{
  NTSTATUS Nt = 0;
  DWORD    Ms = 0u;
  int      Fence1;
  int      Ok;

  if (VpRga3Send(A1, C1, &C1->Sp, &Nt) == 0) {
    snprintf(Why, Cap, "the occupying good job returned %s", NtStr(Nt));
    return 0;
  }
  Ok = VpRga3RunFaultRound(A0, C0, BadVa, Core2, Why, Cap);
  if (Ok == 0) {
    return 0;
  }
  Fence1 = VpdFenceWait(A1, C1->hFence, C1->FenceValue, &Ms);
  Info("rga3fault round2: the occupying job's fence %llu %s after %lu ms", (unsigned long long)C1->FenceValue,
       (Fence1 != 0) ? "reached" : "not reached", (unsigned long)Ms);
  if (Fence1 == 0) {
    snprintf(Why, Cap, "the occupying good job's fence %llu did not arrive within %u ms",
             (unsigned long long)C1->FenceValue, (unsigned)VPD_FRAME_MS);
    return 0;
  }
  if (*Core2 == Core1) {
    snprintf(Why, Cap, "the faulting job landed on core %d again (want the other core; each core must fault "
             "once): the occupying job on the other context did not hold the first-selected core", *Core2);
    return 0;
  }
  return 1;
}

/* -rga3fault 组：单独运行（main 保证）。round1 项在 A0 的上下文提交肇事表；两核都在节点的引擎
   集合里时 round2 项让 A1 的好作业占住先选中的核、A0 的肇事作业落在另一核，两核各故障一次。
   每轮之后 A0 重建（页错误上报之后系统把这台设备置为出错，照 -fault 与 -mcorefault 的同一
   结论），重建后的拷贝仍 PASS。返回本组的 SKIP 行数供 RESULT 行。 */
static int
VpRunRga3Fault (const char *LuidArg, DWORD TimeoutMs)
{
  static APP    A0;
  static APP    A1;
  VP_RGA3_CTX   C0;
  VP_RGA3_CTX   C1;
  char          Why[512];
  UINT          Rga3Ord = 0u;
  uint64_t      ResvStart = 0u;
  uint64_t      ResvSize = 0u;
  uint64_t      MinAddress = 0u;
  uint64_t      BadVa = 0u;
  uint32_t      BadFlags = 0u;
  uint32_t      BadLevels = 0u;
  uint32_t      Ver = 0u;
  VP_RGA3_CORES Cores;
  int           Core1 = -1;
  int           Core2 = -1;
  int           Ok1;
  int           Ok2;
  int           CopyOk;
  int           TwoCores;

  memset(&A0, 0, sizeof(A0));
  memset(&A1, 0, sizeof(A1));
  memset(&C0, 0, sizeof(C0));
  memset(&C1, 0, sizeof(C1));
  memset(&Cores, 0, sizeof(Cores));

  if (VpRga3GroupOpen(&A0, LuidArg, TimeoutMs, "rga3fault", &Rga3Ord, Why, sizeof(Why)) == 0) {
    return g_rga3Skip;
  }
  if (VpRga3Reservation(&A0, &ResvStart, &ResvSize, &MinAddress, "rga3fault round1") == 0) {
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  /* round1 项：A0 的上下文先建好全部块（每块映射、驻留、等分页栅栏、0xE02 核对第一页与护栏页），
     再在它们之上找一段 0xE02 核实没有映射的地址（VpFindUnmapped，各故障组共用；本进程的页表根在
     第一次有映射执行之后才记下，之前每个地址都判不了），最后提交肇事表，判栅栏与按核的隔离。 */
  Ok1 = 1;
  Why[0] = '\0';
  if (VpRga3CtxSetup(&A0, &C0, VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, MinAddress,
                     "rga3fault round1") == 0) {
    Ok1 = 0;
    snprintf(Why, sizeof(Why), "the context of round 1 could not be prepared (see the INFO lines above)");
  } else if (VpFindUnmapped(&A0, MinAddress, &BadVa, &BadFlags, &BadLevels) == 0) {
    Ok1 = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK "
             "after the blocks were mapped (see the INFO line above); the faulting table was not submitted");
    VpRga3CtxDown(&A0, &C0);
  } else {
    Info("rga3fault: node %u, unit %u context 0x%X; the faulting writes go to 0x%llX (0xE02 flags 0x%08X, levels "
         "%u)", (unsigned)Rga3Ord, (unsigned)RKG_VID_SUB_UNIT_RGA3, (unsigned)A0.hContext,
         (unsigned long long)BadVa, (unsigned)BadFlags, (unsigned)BadLevels);
    Ok1 = VpRga3RunFaultRound(&A0, &C0, (uint32_t)BadVa, &Core1, Why, sizeof(Why));
    VpRga3CtxDown(&A0, &C0);
  }
  VpRga3Item("rga3fault round1", Ok1, Why);

  /* 重建 A0：页错误上报之后系统把这台设备置为出错（之后的提交回 0xC01E0200），重建换掉的就是
     它；单元的复位是驱动在故障之后自己做的，重建不等它。 */
  VpRga3CloseApp(&A0);
  if (VpRga3OpenApp(&A0, LuidArg, TimeoutMs, Rga3Ord, Why, sizeof(Why)) == 0) {
    VpRga3Item("rga3fault copy-after-1", 0, Why);
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }
  CopyOk = VpRga3RunCopy(&A0, &C0, MinAddress, Why, sizeof(Why));
  VpRga3Item("rga3fault copy-after-1", CopyOk, Why);
  if (CopyOk == 0) {
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  /* round2 项的参与条件：核 1 在节点的引擎集合里（Rg1Node 非 0）时才执行，让肇事作业落在
     另一核。 */
  if (VpRga3StateCores(&A0, &Ver, &Cores) == 0) {
    snprintf(Why, sizeof(Why), "VIDEO_STATE has no readable RGA3 sections (version %u); the per-core fault "
             "counters cannot be judged", (unsigned)Ver);
    VpRga3Item("rga3fault round2", 0, Why);
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }
  TwoCores = (Cores.Node[1] != 0u) ? 1 : 0;
  Info("rga3fault: after the reset and the copy, VIDEO_STATE version %u: Rg0Node %u, Rg1Node %u, Rg0Start %u, "
       "Rg1Start %u", (unsigned)Ver, (unsigned)Cores.Node[0], (unsigned)Cores.Node[1],
       (unsigned)Cores.Start[0], (unsigned)Cores.Start[1]);
  if (TwoCores == 0) {
    VpRga3SkipLine("rga3 fault round2: one engine");
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }

  /* round2 项：A1 占住先选中的核，A0（重建后的新设备）提交肇事作业。 */
  Ok2 = 1;
  if (VpRga3OpenApp(&A1, LuidArg, TimeoutMs, Rga3Ord, Why, sizeof(Why)) == 0) {
    Ok2 = 0;
  } else if ((VpRga3CtxSetup(&A1, &C1, VP_RGA3_DUAL_W, VP_RGA3_DUAL_H, VP_RGA3_DUAL_STRIDE, MinAddress,
                             "rga3fault round2 ctx1") == 0) ||
             (VpRga3CtxSetup(&A0, &C0, VP_RGA3_COPY_W, VP_RGA3_COPY_H, VP_RGA3_COPY_STRIDE, MinAddress,
                             "rga3fault round2 ctx0") == 0)) {
    Ok2 = 0;
    snprintf(Why, sizeof(Why), "a context of round 2 could not be prepared (see the INFO lines above)");
  } else if (VpFindUnmapped(&A0, MinAddress, &BadVa, &BadFlags, &BadLevels) == 0) {
    /* A0 已重建，是驱动里新的一份进程：地址在本轮的块建好之后重新找、重新核实。 */
    Ok2 = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK "
             "after the blocks of round 2 were mapped (see the INFO line above); the faulting table was not "
             "submitted");
  } else {
    Info("rga3fault: round 2 faulting writes go to 0x%llX (0xE02 flags 0x%08X, levels %u)",
         (unsigned long long)BadVa, (unsigned)BadFlags, (unsigned)BadLevels);
    Ok2 = VpRga3RunFaultRound2(&A0, &A1, &C0, &C1, (uint32_t)BadVa, Core1, &Core2, Why, sizeof(Why));
  }
  VpRga3CtxDown(&A1, &C1);
  VpRga3CtxDown(&A0, &C0);
  VpRga3CloseApp(&A1);
  VpRga3Item("rga3fault round2", Ok2, Why);

  /* 收尾：A0 再重建一次（round2 项的肇事设备又进了出错态），拷贝仍 PASS。 */
  VpRga3CloseApp(&A0);
  if (VpRga3OpenApp(&A0, LuidArg, TimeoutMs, Rga3Ord, Why, sizeof(Why)) == 0) {
    VpRga3Item("rga3fault copy-after-2", 0, Why);
    VpRga3CloseApp(&A0);
    return g_rga3Skip;
  }
  CopyOk = VpRga3RunCopy(&A0, &C0, MinAddress, Why, sizeof(Why));
  VpRga3Item("rga3fault copy-after-2", CopyOk, Why);
  VpRga3CloseApp(&A0);
  return g_rga3Skip;
}

#endif /* VDECPROBE_RGA3_PURE */

#endif /* VDECPROBE_RGA3_H */
