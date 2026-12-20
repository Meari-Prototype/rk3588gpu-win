/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_hevcdpb.h：HEVC 的参考图像标记、DPB 移除与本帧参考表。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 解码探针有两处按码流推 DXVA_PicParams_HEVC：一致性码流路径（vdecprobe_conffile.h 的
 * VcfHevcPrepare，-scan 与 -file 用）与内置向量的生成器（vdecvecgen_hevc.h）。两处每帧解码
 * 前做同一件事，规则只在本文件写一份：
 *   - 8.3.2 的有序几步：先按长期两组（LtCurr、LtFoll）在 DPB 的全部参考图里找图，不带 MSB
 *     的项比 POC 低位，带 MSB 的项比完整 POC（口径见 vdecprobe_hevc.h 的 HpheSliceLtPoc）；
 *     找到的图标成长期参考。再按短期三组（StCurrBefore、StCurrAfter、StFoll）只在没有标成
 *     长期的图里按完整 POC 找。当前图解完后由调用方以短期参考加入 DPB。
 *   - 8.3.3：五组都没有找到的图移出 DPB。去留按图判断，不按 POC 值：按低位找到的长期参考
 *     留下，与它的完整 POC 是否出现在本帧的 POC 列表里无关。
 *   - DXVA 的 RefPicList 只收"用于本帧"的三组（StCurrBefore、StCurrAfter、LtCurr）找到的
 *     图，两组 Foll 留在 DPB 里等后续帧取用。MPP 的解析器同样只放这三组
 *     （h265d_syntax.c 的 fill_picture_parameters）。RefPicList[i].AssociatedFlag 取 DPB 的
 *     长期标记（vdecprobe_hevc.h 的 HpheFillPicParams），与 FFmpeg dxva2_hevc.c 相同。
 *   - DPB 是定位置的表（vdecprobe_hevc.h 的 HPHE_DPB）：留下的图不挪位置，新图填最前面的
 *     空项，RefPicList 按项序排。MPP 的 DPB 数组同样给新图取第一个空位、按数组下标填
 *     RefPicList，寄存器对照台因此能逐槽比较参考 POC 与有效位。
 *
 * 语义按 ITU-T H.265 (01/2026) 的 7.4.7.1、8.3.2 与 8.3.3；结构与 FFmpeg hevc/refs.c 的
 * ff_hevc_frame_rps 相同（一处函数按本帧的 POC 列表在 DPB 里找图并改标记）。本文件只有纯
 * 函数：不调系统接口、不分配内存、不写日志，函数写成 static inline；DPB、表面池与参考集的
 * 结构见 vdecprobe_hevc.h。
 */

#ifndef VDECPROBE_HEVCDPB_H
#define VDECPROBE_HEVCDPB_H

#include <stdint.h>
#include <string.h>

#include "vdecprobe_hevc.h"

/* DPB 每一项在本帧 RPS 里属于哪一组（8.3.2 的五个 RefPicSet 列表）。VCF_RPS_NONE 表示五组
   都没有找到它，8.3.3 移出。 */
#define VCF_RPS_NONE      0u
#define VCF_RPS_ST_BEFORE 1u
#define VCF_RPS_ST_AFTER  2u
#define VCF_RPS_ST_FOLL   3u
#define VCF_RPS_LT_CURR   4u
#define VCF_RPS_LT_FOLL   5u

/*
 * 8.3.2：按本帧片头的五组在 DPB 里找图，结果按 DPB 下标写进 Group（VCF_RPS_*，HPHE_MAX_DPB
 * 项），不改 DPB。次序按规范的有序几步：长期两组先找（任一参考图都可以被找到，短期的也算），
 * 短期三组只在长期两组没有找到、且没有标成长期的图里找。拒绝：
 *   - 不带 MSB 的长期项按低位找到多于一张：7.4.7.1 要求此时 delta_poc_msb_present_flag 为 1，
 *     按码流错误拒绝（HPHE_ERR_SYNTAX，字段 PocLsbLt，取值为低位）。
 *   - "用于本帧"的三组有一项找不到：HPHE_ERR_STATE，字段 RefPicSetStCurrBefore、
 *     RefPicSetStCurrAfter 或 RefPicSetLtCurr，取值为要找的 POC（长期项按口径写低位或完整
 *     POC）。三组按这个次序报第一处，与 vdecprobe_hevc.h 的 HpheRpsDerive 相同。
 *   - 两组 Foll 找不到不报错：8.3.2 允许 "no reference picture"，这些图不进 RefPicList。
 */
static inline int
VcfHevcRpsMatch (const HPHE_SPS *Sps, const HPHE_SLICE *Slice, int32_t CurrPoc,
                 const HPHE_DPB *Dpb, uint8_t *Group, HPHE_ERR *Err)
{
  int64_t     MaxPocLsb;
  uint32_t    Total = Slice->NumLongTermSps + Slice->NumLongTermPics;
  const char *MissField = NULL;
  uint32_t    MissValue = 0u;
  uint32_t    LtMiss = 0u;
  uint32_t    LtMissValue = 0u;
  uint32_t    Side;
  uint32_t    I;
  uint32_t    J;

  HpheErrClear (Err);
  memset (Group, VCF_RPS_NONE, HPHE_MAX_DPB);
  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                Sps->Log2MaxPocLsbMinus4);
    return HPHE_ERR_RANGE;
  }
  if (Dpb->Count > HPHE_MAX_DPB) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "DPB.Count", Dpb->Count);
    return HPHE_ERR_RANGE;
  }
  if (Total > HPHE_MAX_LT_PICS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_long_term_sps + num_long_term_pics", Total);
    return HPHE_ERR_RANGE;
  }
  MaxPocLsb = (int64_t)1 << (Sps->Log2MaxPocLsbMinus4 + 4u);

  /* 第 1、2 步：长期两组。找到的图在第 3 步之前就算作长期，短期一步不再找它。 */
  for (I = 0u; I < Total; I++) {
    int32_t  PocLt = 0;
    uint32_t UseMsb = 0u;
    uint32_t Index = 0u;
    uint32_t Found;
    int      Rc;

    Rc = HpheSliceLtPoc (Sps, Slice, CurrPoc, I, &PocLt, &UseMsb, Err);
    if (Rc != HPHE_OK) {
      return Rc;
    }
    Found = HpheDpbFindLt (Dpb, MaxPocLsb, PocLt, UseMsb, 0u, &Index);
    if ((UseMsb == 0u) && (Found > 1u)) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "PocLsbLt", (uint32_t)PocLt);
      return HPHE_ERR_SYNTAX;
    }
    if (Found == 0u) {
      if ((Slice->UsedByCurrPicLt[I] != 0u) && (LtMiss == 0u)) {
        LtMiss = 1u;
        LtMissValue = (uint32_t)PocLt;
      }
      continue;
    }
    Group[Index] = (uint8_t)((Slice->UsedByCurrPicLt[I] != 0u) ? VCF_RPS_LT_CURR : VCF_RPS_LT_FOLL);
  }

  /* 第 3 步：短期三组，只找长期两组没有找到、也没有标成长期的图。S0 一侧 used 的项是
     StCurrBefore，S1 一侧 used 的项是 StCurrAfter，两侧 used 为 0 的项是 StFoll。 */
  for (Side = 0u; Side < 2u; Side++) {
    uint32_t Num = (Side == 0u) ? Slice->ShortTermRps.NumNegative : Slice->ShortTermRps.NumPositive;

    for (I = 0u; (I < Num) && (I < HPHE_MAX_RPS_PICS); I++) {
      int32_t  Delta = (Side == 0u) ? Slice->ShortTermRps.DeltaPocS0[I]
                                    : Slice->ShortTermRps.DeltaPocS1[I];
      uint32_t Used = (Side == 0u) ? Slice->ShortTermRps.UsedS0[I] : Slice->ShortTermRps.UsedS1[I];
      int64_t  Poc = (int64_t)CurrPoc + Delta;
      uint32_t Hit = HPHE_MAX_DPB;

      for (J = 0u; (J < Dpb->Count) && (Poc >= -2147483648ll) && (Poc <= 2147483647ll); J++) {
        if ((Dpb->Pic[J].Valid != 0u) && (Dpb->Pic[J].LongTerm == 0u) &&
            (Group[J] == VCF_RPS_NONE) && ((int64_t)Dpb->Pic[J].Poc == Poc)) {
          Hit = J;
          break;
        }
      }
      if (Hit < HPHE_MAX_DPB) {
        Group[Hit] = (uint8_t)((Used == 0u) ? VCF_RPS_ST_FOLL
                                            : ((Side == 0u) ? VCF_RPS_ST_BEFORE : VCF_RPS_ST_AFTER));
      } else if ((Used != 0u) && (MissField == NULL)) {
        MissField = (Side == 0u) ? "RefPicSetStCurrBefore" : "RefPicSetStCurrAfter";
        MissValue = (uint32_t)Poc;
      }
    }
  }
  if (MissField != NULL) {
    HpheErrSet (Err, HPHE_ERR_STATE, MissField, MissValue);
    return HPHE_ERR_STATE;
  }
  if (LtMiss != 0u) {
    HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetLtCurr", LtMissValue);
    return HPHE_ERR_STATE;
  }
  return HPHE_OK;
}

/*
 * 8.3.3 的移除：Keep 按 DPB 下标给出每一项的去留（非 0 为留下；为 NULL 时全部移出）。移出的
 * 项变成空项，留下的图不挪位置，表尾的空项从 Count 里去掉（DPB 的定位置规则见
 * vdecprobe_hevc.h 的 HPHE_DPB）。Release 不为 0 时一并释放表面（扫描与假地址只有 DPB 占着
 * 表面）；为 0 时只移表（文件解码的表面还可能被一张等待输出的图像占着，表面由调用方在它
 * 离开 DPB 与待输出表之后释放）。
 */
static inline void
VcfHevcDpbPrune (HPHE_DPB *Dpb, HPHE_SURFACES *Pool, const uint8_t *Keep, uint32_t Release)
{
  uint32_t I;

  for (I = 0u; I < Dpb->Count; I++) {
    if ((Dpb->Pic[I].Valid == 0u) || ((Keep != NULL) && (Keep[I] != 0u))) {
      continue;
    }
    if (Release != 0u) {
      HpheSurfaceRelease (Pool, Dpb->Pic[I].Surface);
    }
    memset (&Dpb->Pic[I], 0, sizeof (Dpb->Pic[I]));
  }
  while ((Dpb->Count > 0u) && (Dpb->Pic[Dpb->Count - 1u].Valid == 0u)) {
    Dpb->Count--;
  }
}

/*
 * 一帧解码前的 DPB 维护，两处调用方共用：
 *   1. VcfHevcRpsMatch 按 8.3.2 在 DPB 里找出五组的图。拒绝时 DPB 不变、RefDpb 为空，原因
 *      写进 Err，返回它的错误码。
 *   2. 长期两组找到的图 LongTerm 置 1；短期三组找到的图保持短期。
 *   3. 8.3.3：五组都没有找到的图移出 DPB（Release 的含义同 VcfHevcDpbPrune；为 0 时 Pool
 *      可以为 NULL）。
 *   4. "用于本帧"三组的图按 DPB 的项序紧排成 RefDpb，作为 HpheRpsDerive 与 DXVA RefPicList
 *      的来源（DXVA 的参考表只放本帧用到的参考；留给后续帧的项进表会让库把它们的 POC 当成
 *      多余的参考而拒绝）。RefDpb 不在这里截到 15 项：多于 15 张时由 HpheRpsDerive 按
 *      RefPicList 放不下拒绝，原因写有效项数。
 * 返回 HPHE_OK 或错误码。
 */
static inline int
VcfHevcDpbForFrame (const HPHE_SPS *Sps, const HPHE_SLICE *Slice, int32_t CurrPoc, HPHE_DPB *Dpb,
                    HPHE_SURFACES *Pool, uint32_t Release, HPHE_DPB *RefDpb, HPHE_ERR *Err)
{
  uint8_t  Group[HPHE_MAX_DPB];
  uint32_t I;
  int      Rc;

  memset (RefDpb, 0, sizeof (*RefDpb));
  Rc = VcfHevcRpsMatch (Sps, Slice, CurrPoc, Dpb, Group, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  for (I = 0u; I < Dpb->Count; I++) {
    if ((Group[I] == VCF_RPS_LT_CURR) || (Group[I] == VCF_RPS_LT_FOLL)) {
      Dpb->Pic[I].LongTerm = 1u;
    }
  }
  VcfHevcDpbPrune (Dpb, Pool, Group, Release);
  for (I = 0u; I < Dpb->Count; I++) {
    if ((Dpb->Pic[I].Valid != 0u) &&
        ((Group[I] == VCF_RPS_ST_BEFORE) || (Group[I] == VCF_RPS_ST_AFTER) ||
         (Group[I] == VCF_RPS_LT_CURR)) &&
        (RefDpb->Count < HPHE_MAX_DPB)) {
      RefDpb->Pic[RefDpb->Count] = Dpb->Pic[I];
      RefDpb->Count++;
    }
  }
  return HPHE_OK;
}

#endif /* VDECPROBE_HEVCDPB_H */
