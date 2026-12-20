// ref_rga3.c：RGA3 参照的包装。编译运行时从厂商内核抽取的 rga.h、rga_hw_config.h、rga3_reg_info.h 与
//   rga_common.c、rga3_reg_info.c 的函数（extract_ref.py 生成到 test\out\rga3_oracle\gen\），按 librga 的请求形状填
//   struct rga_req，走厂商内核的同一条路径得到命令段的 48 个值与从模式的写序，经 ref_api.h 交给主程序。
//   抽取代码原样编译，不改一行；它用到而本对照台不编译的内核对象（作业、调度器、寄存器写、调试打印）在本文件按实际
//   用到的字段给出替身，理由逐条写在替身旁。抽取代码的告警由 #pragma warning(push, 0) 关掉：它不是本仓库的代码，
//   /W4 /WX 只约束本仓库写的部分。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include <stdio.h>

#include "linux_shim.h"

#pragma warning(push, 0)
#include "rga3_types.h"      // 厂商 rga.h、rga_hw_config.h、rga3_reg_info.h 与 rga3_data 的两项
#include "librga_tables.h"   // librga NormalRgaApi.cpp 的 sina_table、cosa_table
#pragma warning(pop)

// ---- rga3_set_reg 用到的内核对象的替身 ---------------------------------------------------------------------------
// rga3_set_reg 只读这几个字段：job->task_count、job->cmd_buf->vaddr 与 dma_addr（主模式才用）、
//   scheduler->data->mmu 与 cmd_reg_size，写 job->timestamp 与 job->session->last_active。字段名照
//   ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga_drv.h，其余字段对照台用不到，不给
struct ref_rga_cmd_buf {
  void      *vaddr;
  dma_addr_t dma_addr;
};
struct rga_session {
  ktime_t last_active;
};
struct ref_rga_job_ts {
  ktime_t hw_execute;
  ktime_t hw_recode;
};
struct rga_job {
  int                     task_count;
  struct ref_rga_cmd_buf *cmd_buf;
  struct ref_rga_job_ts   timestamp;
  struct rga_session     *session;
};
struct rga_scheduler_t {
  const struct rga_hw_data *data;
  REF_JRNL                 *jrnl;   // 替身自有：寄存器写记到这里
};

// 寄存器写：厂商 rga_write 是 writel（写之前有 I/O 屏障），按带顺序保证的写记账
static void
rga_write (int value, int offset, struct rga_scheduler_t *scheduler)
{
  RefJrnlAdd(scheduler->jrnl, REF_J_WRITE, (uint32_t)offset, (uint32_t)value);
}

// 调试打印与回读转储：DEBUGGER_EN 恒为假时厂商代码不进这些分支；打印宏仍要能展开
#define DEBUGGER_EN(name)        (false)
#define rga_err(...)             ((void)0)
#define rga_log(...)             ((void)0)
#define rga_job_log(job, ...)    ((void)(job))
#define rga_job_err(job, ...)    ((void)(job))

static void
rga3_dump_read_back_sys_reg (struct rga_job *job, struct rga_scheduler_t *scheduler)
{
  (void)job;
  (void)scheduler;
}

static void
rga3_dump_read_back_reg (struct rga_job *job, struct rga_scheduler_t *scheduler)
{
  (void)job;
  (void)scheduler;
}

static void
rga3_dump_read_back_iommu_reg (struct rga_job *job, struct rga_scheduler_t *scheduler)
{
  (void)job;
  (void)scheduler;
}

#pragma warning(push, 0)
#include "rga3_funcs.h"      // 厂商 rga_common.c 的格式判定与地址派生、rga3_reg_info.c 的命令生成与 rga3_set_reg
#pragma warning(pop)

// rga3_set_reg 只看 rga3_data 的 mmu 与 cmd_reg_size 两项，二者由抽取器从 rga_hw_config.c 的 rga3_data 读出
static const struct rga_hw_data k_refRga3Data = {
  .mmu = REF_RGA3_DATA_MMU,
  .cmd_reg_size = REF_RGA3_DATA_CMD_REG_SIZE,
};

// 中立格式 → 厂商 rga.h 的 enum rga_surf_format
static int
RefRga3Format (uint32_t Fmt, uint32_t *Out)
{
  switch (Fmt) {
  case REF_FMT_RGBA8888: *Out = RGA_FORMAT_RGBA_8888; return 1;
  case REF_FMT_BGRA8888: *Out = RGA_FORMAT_BGRA_8888; return 1;
  case REF_FMT_BGRX8888: *Out = RGA_FORMAT_BGRX_8888; return 1;
  case REF_FMT_NV12:     *Out = RGA_FORMAT_YCbCr_420_SP; return 1;
  case REF_FMT_YUYV:     *Out = RGA_FORMAT_YUYV_422; return 1;
  default:               return 0;
  }
}

void
RefRga3Consts (REF_RGA3_CONSTS *C)
{
  memset(C, 0, sizeof(*C));
  C->CmdRegSize = k_refRga3Data.cmd_reg_size;
  C->CmdRegSizeMacro = RGA3_CMD_REG_SIZE;
  C->CmdRegBase = RGA3_CMD_REG_BASE;
  C->IommuRegBase = RGA3_IOMMU_REG_BASE;
  C->MmuIsIommu = (k_refRga3Data.mmu == RGA_IOMMU) ? 1u : 0u;
  C->SysCtrl = RGA3_SYS_CTRL;
  C->CmdCtrl = RGA3_CMD_CTRL;
  C->CmdAddr = RGA3_CMD_ADDR;
  C->IntEn = RGA3_INT_EN;
  C->IntRaw = RGA3_INT_RAW;
  C->IntMsk = RGA3_INT_MSK;
  C->IntClr = RGA3_INT_CLR;
  C->RoSrst = RGA3_RO_SRST;
  C->Status0 = RGA3_STATUS0;
  C->CmdState = RGA3_CMD_STATE;
  C->VersionNum = RGA3_VERSION_NUM;
  C->IntFrmDone = m_RGA3_INT_FRM_DONE;
  C->IntCmdLineFinish = m_RGA3_INT_CMD_LINE_FINISH;
  C->IntErrorMask = m_RGA3_INT_ERROR_MASK;
  C->IntMmu = m_RGA3_INT_RGA_MMU_INTR;
  C->SysLgcClkOn = m_RGA3_SYS_CTRL_RGA_LGC_CLK_ON;
  C->SysFrmendAutoRst = m_RGA3_SYS_CTRL_FRMEND_AUTO_RSTN_EN;
  C->SysStart = m_RGA3_SYS_CTRL_RGA_SART;
  C->SysCmdMode1 = s_RGA3_SYS_CTRL_CMD_MODE(1);
  C->SysSrstReq = s_RGA3_SYS_CTRL_CCLK_SRESET(1) | s_RGA3_SYS_CTRL_ACLK_SRESET(1);
  C->RoSrstDone = m_RGA3_RO_SRST_RO_RST_DONE;
  C->RotBit90 = RGA3_ROT_BIT_ROT_90;
  C->RotBitX = RGA3_ROT_BIT_X_MIRROR;
  C->RotBitY = RGA3_ROT_BIT_Y_MIRROR;
}

uint32_t
RefRga3OffsetCount (void)
{
  return (uint32_t)ARRAY_SIZE(ref_rga3_cmd_offsets);
}

uint32_t
RefRga3OffsetAt (uint32_t I, const char **Name, uint32_t *Off)
{
  if (I >= RefRga3OffsetCount()) {
    return 0u;
  }
  *Name = ref_rga3_cmd_offsets[I].Name;
  *Off = ref_rga3_cmd_offsets[I].Off;
  return 1u;
}

// 一个表面填进 struct rga_img_info_t：基址给 yrgb_addr，再照厂商 rga_mm.c 对 IOVA 缓冲的处理（取到缓冲地址之后
//   调用 rga_convert_addr(img, false)）派生 uv_addr 与 v_addr。Swap 为 1 时宽高互换：librga NormalRga.cpp 对
//   HAL_TRANSFORM_ROT_90 与 _ROT_270 把目的矩形的宽高互换后再填 dst（dstActW = height、dstActH = width）
static int
RefRga3Img (const REF_RGA3_SURF *S, uint32_t Swap, struct rga_img_info_t *Img)
{
  uint32_t Fmt = 0u;

  if (RefRga3Format(S->Fmt, &Fmt) == 0 || S->VirW > 0xFFFFu || S->VirH > 0xFFFFu || S->W > 0xFFFFu ||
      S->H > 0xFFFFu || S->X > 0xFFFFu || S->Y > 0xFFFFu) {
    return 0;
  }
  memset(Img, 0, sizeof(*Img));
  Img->yrgb_addr = S->Iova;
  Img->format = Fmt;
  Img->act_w = (uint16_t)(Swap ? S->H : S->W);
  Img->act_h = (uint16_t)(Swap ? S->W : S->H);
  Img->x_offset = (uint16_t)S->X;
  Img->y_offset = (uint16_t)S->Y;
  Img->vir_w = (uint16_t)S->VirW;
  Img->vir_h = (uint16_t)S->VirH;
  Img->rd_mode = RGA_RASTER_MODE;
  Img->compact_mode = RGA_10BIT_COMPACT;
  rga_convert_addr(Img, false);
  return 1;
}

int
RefRga3Build (const REF_RGA3_TASK *T, uint32_t *Cmd, uint32_t CmdCap, REF_JRNL *J, char *Why, size_t Cap)
{
  struct rga_req         Req;
  struct rga3_req        R3;
  struct ref_rga_cmd_buf Buf;
  struct rga_session     Ses;
  struct rga_job         Job;
  struct rga_scheduler_t Sch;
  uint32_t               Words[REF_RGA3_CMD_MAX];
  uint32_t               Angle = 0u;
  uint32_t               Mode;
  uint32_t               Swap;
  uint32_t               I;

  if (k_refRga3Data.cmd_reg_size > REF_RGA3_CMD_MAX || CmdCap < k_refRga3Data.cmd_reg_size) {
    (void)snprintf(Why, Cap, "cmd_reg_size %u exceeds the buffer (%u)", (unsigned)k_refRga3Data.cmd_reg_size,
                   (unsigned)CmdCap);
    return 0;
  }
  memset(&Req, 0, sizeof(Req));
  Swap = (T->Rot == 90u || T->Rot == 270u) ? 1u : 0u;
  if (RefRga3Img(&T->Src, 0u, &Req.src) == 0 || RefRga3Img(&T->Dst, Swap, &Req.dst) == 0) {
    (void)snprintf(Why, Cap, "surface out of range or format %u/%u not mapped", (unsigned)T->Src.Fmt,
                   (unsigned)T->Dst.Fmt);
    return 0;
  }

  // librga NormalRga.cpp 的变换分支：HAL_TRANSFORM_FLIP_H → rotateMode 2、FLIP_V → 3、ROT_90/180/270 → 1 与
  //   orientation 90/180/270；无变换时 rotateMode = stretch（有缩放为 1）、orientation 0。NormalRgaSetBitbltMode
  //   再按 orientation 查 sina_table、cosa_table 填 sina、cosa
  if (T->Rot != 0u && T->Flip != 0u) {
    (void)snprintf(Why, Cap, "rotation %u and flip %u together (librga takes one transform)", (unsigned)T->Rot,
                   (unsigned)T->Flip);
    return 0;
  }
  if (T->Rot == 90u || T->Rot == 180u || T->Rot == 270u) {
    Mode = 1u;
    Angle = T->Rot;
  } else if (T->Rot != 0u) {
    (void)snprintf(Why, Cap, "rotation %u is not 0/90/180/270", (unsigned)T->Rot);
    return 0;
  } else if (T->Flip == 1u) {
    Mode = 2u;
  } else if (T->Flip == 2u) {
    Mode = 3u;
  } else if (T->Flip == 0u) {
    Mode = (T->Src.W != T->Dst.W || T->Src.H != T->Dst.H) ? 1u : 0u;
  } else {
    (void)snprintf(Why, Cap, "flip %u is not 0/1/2", (unsigned)T->Flip);
    return 0;
  }
  Req.render_mode = BITBLT_MODE;
  Req.rotate_mode = (uint8_t)Mode;
  Req.sina = librga_sina_table[Angle];
  Req.cosa = librga_cosa_table[Angle];

  // librga 的色彩转换编号：给定时原样用（dst->color_space_mode）；否则 YUV→RGB 置 0x1、RGB→YUV 置 0x2 << 2，
  //   目的是 YUV 时另并上 0x2 << 2（NormalRga.cpp 的 yuvToRgbMode 与其后对 yuv2rgb_mode 的补写）
  if (T->Csc != 0u) {
    Req.yuv2rgb_mode = (uint8_t)T->Csc;
  } else {
    if (rga_is_yuv_format(Req.src.format) && rga_is_rgb_format(Req.dst.format)) {
      Req.yuv2rgb_mode |= 0x1u;
    }
    if (rga_is_rgb_format(Req.src.format) && rga_is_yuv_format(Req.dst.format)) {
      Req.yuv2rgb_mode |= 0x2u << 2;
    }
    if (rga_is_yuv_format(Req.dst.format)) {
      Req.yuv2rgb_mode |= 0x2u << 2;
    }
  }

  // 厂商 rga3_init_reg 的单任务路径：清零 rga3_req → rga_cmd_to_rga3_cmd → rga3_gen_reg_info
  memset(&R3, 0, sizeof(R3));
  memset(Words, 0, sizeof(Words));
  rga_cmd_to_rga3_cmd(&Req, &R3);
  if (rga3_gen_reg_info((u8 *)Words, &R3) != 0) {
    (void)snprintf(Why, Cap, "rga3_gen_reg_info refused the request");
    return 0;
  }

  // 厂商 rga3_set_reg：单任务、IOMMU 设备走从模式，逐笔写进日志
  memset(&Buf, 0, sizeof(Buf));
  memset(&Ses, 0, sizeof(Ses));
  memset(&Job, 0, sizeof(Job));
  Buf.vaddr = Words;
  Job.task_count = 1;
  Job.cmd_buf = &Buf;
  Job.session = &Ses;
  Sch.data = &k_refRga3Data;
  Sch.jrnl = J;
  memset(J, 0, sizeof(*J));
  (void)rga3_set_reg(&Job, &Sch);

  for (I = 0u; I < k_refRga3Data.cmd_reg_size; I++) {
    Cmd[I] = Words[I];
  }
  return 1;
}
