// ref_iep2.c：IEP2 参照的包装。编译运行时从厂商内核 mpp_iep2.c 抽取的参数类型与 iep2_run 及其五个配置函数，
//   参数照 MPP 用户态 iep2.c 的 iep2_init 初值与 iep2_set_param 的每帧设参填写，跑一次 iep2_run，把全部寄存器写
//   （含内核自管的几笔、屏障与启动笔）记进日志交给主程序。
//   抽取代码原样编译；它用到的内核对象（设备、任务、寄存器写、IOMMU 刷新、计时）在本文件按实际用到的字段给替身。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include <stdio.h>

#include "linux_shim.h"

typedef uint32_t RK_U32;   // MPP 的 rk_type.h：缺省运动表的元素类型

#pragma warning(push, 0)
#include "iep2_types.h"      // 厂商 rockchip_iep2_regs.h 与 mpp_iep2.c 的枚举、缺省运动表、iep2_params
#include "mpp_iep2_user.h"   // MPP 用户态 iep2_api.h 的枚举、iep2.c 的缺省运动表与 iep2_init 的初值
#pragma warning(pop)

// ---- iep2_run 用到的内核对象的替身 ---------------------------------------------------------------------------------
// 字段名照 ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h 与 mpp_iep2.c：
//   iep2_run 读 mpp->srv->timing_en、写 mpp->cur_task、把 mpp->iommu_info 交给 mpp_iommu_flush_tlb；iep2_config 经
//   to_iep2_dev 取 iep->roi.iova、经 to_iep_task 取 task->params。其余字段对照台用不到，不给
struct mpp_task {
  int unused;
};
struct ref_mpp_srv {
  u32 timing_en;
};
struct mpp_dev {
  struct ref_mpp_srv *srv;
  struct mpp_task    *cur_task;
  void               *iommu_info;   // 替身里指向日志：刷 TLB 记一笔
  REF_JRNL           *jrnl;         // 替身自有：寄存器写记到这里
};
struct iep_task {
  struct mpp_task     mpp_task;
  struct iep2_params  params;
};
struct ref_iep2_roi {
  dma_addr_t iova;
};
struct iep2_dev {
  struct mpp_dev      mpp;
  struct ref_iep2_roi roi;
};

// wmb() 不带参数：记到本次 RefIep2Run 的日志（单线程，调用期间有效）
static REF_JRNL *g_refIep2Jrnl;

// 厂商 mpp_write_relaxed 是 writel_relaxed，mpp_write 是 writel（写之前有 I/O 屏障）
static void
mpp_write_relaxed (struct mpp_dev *mpp, u32 reg, u32 val)
{
  RefJrnlAdd(mpp->jrnl, REF_J_RELAXED, reg, val);
}

static void
mpp_write (struct mpp_dev *mpp, u32 reg, u32 val)
{
  RefJrnlAdd(mpp->jrnl, REF_J_WRITE, reg, val);
}

#define wmb()                                    RefJrnlAdd(g_refIep2Jrnl, REF_J_BARRIER, 0u, 0u)
#define mpp_iommu_flush_tlb(info)                RefJrnlAdd((REF_JRNL *)(info), REF_J_TLB, 0u, 0u)
#define mpp_task_run_begin(task, timing, delay)  ((void)(task), (void)(timing))
#define mpp_task_run_end(task, timing)           ((void)(task), (void)(timing))
#define mpp_debug_enter()                        ((void)0)
#define mpp_debug_leave()                        ((void)0)
#define MPP_WORK_TIMEOUT_DELAY                   0

#pragma warning(push, 0)
#include "iep2_funcs.h"      // 厂商 mpp_iep2.c 的 iep2_config、iep2_osd_cfg、iep2_mtn_tab_cfg、iep2_tru_list_cfg、
                             //   iep2_comb_cfg 与 iep2_run
#pragma warning(pop)

void
RefIep2Consts (REF_IEP2_CONSTS *C)
{
  uint32_t I;

  memset(C, 0, sizeof(*C));
  C->FrmStart = IEP2_REG_FRM_START;
  C->IepConfig0 = IEP2_REG_IEP_CONFIG0;
  C->WorkMode = IEP2_REG_WORK_MODE;
  C->IntEn = IEP2_REG_INT_EN;
  C->TimeoutCfg = IEP2_REG_TIMEOUT_CFG;
  C->ResetBits = IEP2_REG_CCLK_SRESET_P | IEP2_REG_ACLK_SRESET_P | IEP2_REG_HANDSAVE_P | IEP2_REG_RST_PROTECT_EN;
  C->AclkSreset = IEP2_REG_ACLK_SRESET_P;
  C->ArstFinishDone = IEP2_REG_ARST_FINISH_DONE;
  C->ValidIntSts = IEP2_REG_RO_VALID_INT_STS(0xFFFFFFFFu);
  C->FrmDoneSts = IEP2_REG_RO_FRM_DONE_STS(0xFFFFFFFFu);
  C->TimeoutSts = IEP2_REG_RO_TIMEOUT_STS(0xFFFFFFFFu);
  C->ModeI1O1T = IEP2_DIL_MODE_I1O1T;
  C->ModeBypass = IEP2_DIL_MODE_BYPASS;
  C->KModeI1O1T = ROCKCHIP_IEP2_DIL_MODE_I1O1T;
  C->KModeBypass = ROCKCHIP_IEP2_DIL_MODE_BYPASS;
  for (I = 0u; I < 16u; I++) {
    C->KMtnTab[I] = iep2_mtn_tab[I];
    C->UMtnTab[I] = mpp_user_iep2_mtn_tab[I];
  }
}

int
RefIep2Run (const REF_IEP2_TASK *T, REF_JRNL *J, char *Why, size_t Cap)
{
  struct ref_mpp_srv Srv;
  struct iep2_dev    Dev;
  struct iep_task    Task;
  struct iep2_params *P = &Task.params;
  uint32_t           I;

  if (T->W == 0u || T->H == 0u || (T->SrcStride % 4u) != 0u || (T->DstStride % 4u) != 0u) {
    (void)snprintf(Why, Cap, "size %ux%u or stride %u/%u not usable", (unsigned)T->W, (unsigned)T->H,
                   (unsigned)T->SrcStride, (unsigned)T->DstStride);
    return 0;
  }
  memset(&Task, 0, sizeof(Task));

  // MPP iep2_init 的初值（抽取器从 iep2.c 读出的 MPP_IEP2_DEF_*，comb_osd_vld 按字节置 1，运动表取 MPP 自带的一份）
  P->src_fmt = IEP2_FMT_YUV420;
  P->src_yuv_swap = IEP2_YUV_SWAP_SP_UV;
  P->dst_fmt = IEP2_FMT_YUV420;
  P->dst_yuv_swap = IEP2_YUV_SWAP_SP_UV;
  P->md_theta = MPP_IEP2_DEF_md_theta;
  P->md_r = MPP_IEP2_DEF_md_r;
  P->md_lambda = MPP_IEP2_DEF_md_lambda;
  P->dect_resi_thr = MPP_IEP2_DEF_dect_resi_thr;
  P->osd_area_num = MPP_IEP2_DEF_osd_area_num;
  P->osd_gradh_thr = MPP_IEP2_DEF_osd_gradh_thr;
  P->osd_gradv_thr = MPP_IEP2_DEF_osd_gradv_thr;
  P->osd_pos_limit_en = MPP_IEP2_DEF_osd_pos_limit_en;
  P->osd_pos_limit_num = MPP_IEP2_DEF_osd_pos_limit_num;
  P->osd_pec_thr = MPP_IEP2_DEF_osd_pec_thr;
  P->osd_line_num = MPP_IEP2_DEF_osd_line_num;
  P->me_pena = MPP_IEP2_DEF_me_pena;
  P->mv_similar_thr = MPP_IEP2_DEF_mv_similar_thr;
  P->mv_similar_num_thr0 = MPP_IEP2_DEF_mv_similar_num_thr0;
  P->mv_bonus = MPP_IEP2_DEF_mv_bonus;
  P->me_thr_offset = MPP_IEP2_DEF_me_thr_offset;
  P->mv_left_limit = MPP_IEP2_DEF_mv_left_limit;
  P->mv_right_limit = MPP_IEP2_DEF_mv_right_limit;
  P->eedi_thr0 = MPP_IEP2_DEF_eedi_thr0;
  memset(P->comb_osd_vld, 1, sizeof(P->comb_osd_vld));
  P->comb_t_thr = MPP_IEP2_DEF_comb_t_thr;
  P->comb_feature_thr = MPP_IEP2_DEF_comb_feature_thr;
  P->comb_cnt_thr = MPP_IEP2_DEF_comb_cnt_thr;
  P->ble_backtoma_num = MPP_IEP2_DEF_ble_backtoma_num;
  P->mtn_en = MPP_IEP2_DEF_mtn_en;
  for (I = 0u; I < 16u; I++) {
    P->mtn_tab[I] = mpp_user_iep2_mtn_tab[I];
  }
  P->roi_en = MPP_IEP2_DEF_roi_en;
  P->roi_layer_num = MPP_IEP2_DEF_roi_layer_num;

  // MPP iep2_set_param 的 IEP2_PARAM_TYPE_COM：行距按字、块数按 16 × 4 向上取整、OSD 像素门限按宽度。UV 交织时 UV 行距
  //   与 Y 相同。MPP 的输出行距也取同一个 hor_stride；本对照台按任务给出的输出行距填 dst_y_stride（厂商内核按字段原样
  //   写，项目文档的 720 × 480 一例输出行距 720、源行距 768）
  P->src_y_stride = T->SrcStride / 4u;
  P->src_uv_stride = T->SrcStride / 4u;
  P->dst_y_stride = T->DstStride / 4u;
  P->tile_cols = (T->W + 15u) / 16u;
  P->tile_rows = (T->H + 3u) / 4u;
  P->osd_pec_thr = (T->W * 26u) >> 7;

  // IEP2_PARAM_TYPE_MODE：模式、逐行输出、场序
  switch (T->Mode) {
  case REF_IEP2_I5O2:   P->dil_mode = IEP2_DIL_MODE_I5O2; break;
  case REF_IEP2_I1O1T:  P->dil_mode = IEP2_DIL_MODE_I1O1T; break;
  case REF_IEP2_BYPASS: P->dil_mode = IEP2_DIL_MODE_BYPASS; break;
  default:
    (void)snprintf(Why, Cap, "mode %u not mapped", (unsigned)T->Mode);
    return 0;
  }
  P->dil_out_mode = IEP2_OUT_MODE_LINE;
  P->dil_field_order = T->Bff ? IEP2_FIELD_ORDER_BFF : IEP2_FIELD_ORDER_TFF;

  // 地址：MPP 的 set_addr 把图像的 mem_addr、uv_addr、v_addr 填进 y、cbcr、cr
  for (I = 0u; I < 3u; I++) {
    P->src[I].y = T->SrcY[I];
    P->src[I].cbcr = T->SrcUv[I];
    P->src[I].cr = T->SrcV[I];
  }
  for (I = 0u; I < 2u; I++) {
    P->dst[I].y = T->DstY[I];
    P->dst[I].cbcr = T->DstC[I];
    P->dst[I].cr = 0u;
  }
  P->md_addr = T->Md;
  P->mv_addr = T->Mv;

  memset(&Dev, 0, sizeof(Dev));
  memset(&Srv, 0, sizeof(Srv));
  memset(J, 0, sizeof(*J));
  Dev.mpp.srv = &Srv;
  Dev.mpp.iommu_info = J;
  Dev.mpp.jrnl = J;
  Dev.roi.iova = T->Roi;   // 厂商的 ROI 缓冲由内核分配；本项目由调用方给（rga-iep design.md 的 IEP2 写表一节）
  g_refIep2Jrnl = J;
  (void)iep2_run(&Dev.mpp, &Task.mpp_task);
  g_refIep2Jrnl = NULL;
  return 1;
}
