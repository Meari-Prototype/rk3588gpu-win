// ref_api.h：对照台主程序与三份参照包装源文件之间的中立接口。
//   参照包装（ref_rga3.c、ref_iep2.c、ref_iommu.c）各自编译运行时抽取的 Linux 厂商内核、MPP 用户态与 librga 代码，
//   对外只交出本文件里的整数结构与函数；主程序（rga3_oracle.c）只包含本仓库的驱动头与本文件，看不到参照的类型与宏，
//   两边的同名常量因此不会互相遮盖，比较全部经本接口显式进行。
//   本文件只用 C 标准头，不含任何参照代码。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stddef.h>
#include <stdint.h>

// ---- 寄存器写日志 ------------------------------------------------------------------------------------------------
// 参照代码的每一笔寄存器写由垫片记进日志，主程序再与驱动的作业步骤逐笔比较。
//   REF_J_WRITE：带顺序保证的写（Linux 的 writel、mpp_write：写之前有 I/O 屏障）
//   REF_J_RELAXED：不带顺序保证的写（mpp_write_relaxed）
//   REF_J_BARRIER：内存屏障（wmb）
//   REF_J_TLB：刷 IOMMU 的 TLB（mpp_iommu_flush_tlb）
#define REF_J_WRITE      0u
#define REF_J_RELAXED    1u
#define REF_J_BARRIER    2u
#define REF_J_TLB        3u
#define REF_JRNL_MAX     160u   // 一个作业最多 IEP2 的 70 笔、RGA3 的 53 笔，留余量

typedef struct _REF_JRNL_ENT {
  uint32_t Kind;   // REF_J_*
  uint32_t Off;    // 单元窗口内的偏移
  uint32_t Val;
} REF_JRNL_ENT;

typedef struct _REF_JRNL {
  uint32_t     N;
  uint32_t     Overflow;   // 超过 REF_JRNL_MAX 的笔数：非 0 即判失败，不截断比较
  REF_JRNL_ENT E[REF_JRNL_MAX];
} REF_JRNL;

static __inline void
RefJrnlAdd (REF_JRNL *J, uint32_t Kind, uint32_t Off, uint32_t Val)
{
  if (J->N >= REF_JRNL_MAX) {
    J->Overflow++;
    return;
  }
  J->E[J->N].Kind = Kind;
  J->E[J->N].Off = Off;
  J->E[J->N].Val = Val;
  J->N++;
}

// ---- RGA3（厂商内核 rga3_reg_info.c，经 librga 的请求形状）--------------------------------------------------------
// 格式：中立编号，由 ref_rga3.c 换成厂商 rga.h 的 RGA_FORMAT_* 枚举
#define REF_FMT_RGBA8888   0u   // 内存字节序 R、G、B、A（librga RK_FORMAT_RGBA_8888，DXGI R8G8B8A8）
#define REF_FMT_BGRA8888   1u   // 内存字节序 B、G、R、A（DXGI B8G8R8A8）
#define REF_FMT_BGRX8888   2u   // 同上，X 不是 alpha（DXGI B8G8R8X8）
#define REF_FMT_NV12       3u   // YCbCr 4:2:0 半平面（RGA_FORMAT_YCbCr_420_SP）
#define REF_FMT_YUYV       4u   // YUYV 4:2:2 交错（RGA_FORMAT_YUYV_422，DXGI YUY2）
#define REF_FMT_COUNT      5u

// 一个表面：Iova 是整幅表面（Y 或 RGB 平面）的起点；VirW、VirH 是以像素计的虚拟宽高（行距 = VirW × 每像素字节数）；
//   X、Y、W、H 是本次读或写的矩形。目的矩形按输出方向写（与 librga 的 im_rect 相同）
typedef struct _REF_RGA3_SURF {
  uint32_t Fmt;      // REF_FMT_*
  uint32_t Iova;
  uint32_t VirW;
  uint32_t VirH;
  uint32_t X;
  uint32_t Y;
  uint32_t W;
  uint32_t H;
} REF_RGA3_SURF;

// 一次处理：Rot 取 0、90、180、270（librga 的 HAL_TRANSFORM_ROT_*），Flip 取 0、1 水平、2 垂直
//   （HAL_TRANSFORM_FLIP_H、_V），两者不同时给出（librga 的单一变换）；Csc 是 librga 的 yuv2rgb_mode，0 表示按
//   librga 由源与目的格式推出缺省值（YUV→RGB 为 1、RGB→YUV 为 2 << 2）
typedef struct _REF_RGA3_TASK {
  REF_RGA3_SURF Src;
  REF_RGA3_SURF Dst;
  uint32_t      Rot;
  uint32_t      Flip;
  uint32_t      Csc;
} REF_RGA3_TASK;

#define REF_RGA3_CMD_MAX   64u   // 命令段寄存器数的上限（厂商 rga3_data.cmd_reg_size 为 48）

// 厂商的常量：偏移与位。名字照厂商宏名，便于在源码里查
typedef struct _REF_RGA3_CONSTS {
  uint32_t CmdRegSize;        // rga3_data.cmd_reg_size
  uint32_t CmdRegSizeMacro;   // RGA3_CMD_REG_SIZE
  uint32_t CmdRegBase;        // RGA3_CMD_REG_BASE
  uint32_t IommuRegBase;      // RGA3_IOMMU_REG_BASE
  uint32_t MmuIsIommu;        // rga3_data.mmu == RGA_IOMMU
  uint32_t SysCtrl;           // RGA3_SYS_CTRL
  uint32_t CmdCtrl;           // RGA3_CMD_CTRL
  uint32_t CmdAddr;           // RGA3_CMD_ADDR
  uint32_t IntEn;             // RGA3_INT_EN
  uint32_t IntRaw;            // RGA3_INT_RAW
  uint32_t IntMsk;            // RGA3_INT_MSK
  uint32_t IntClr;            // RGA3_INT_CLR
  uint32_t RoSrst;            // RGA3_RO_SRST
  uint32_t Status0;           // RGA3_STATUS0
  uint32_t CmdState;          // RGA3_CMD_STATE
  uint32_t VersionNum;        // RGA3_VERSION_NUM
  uint32_t IntFrmDone;        // m_RGA3_INT_FRM_DONE
  uint32_t IntCmdLineFinish;  // m_RGA3_INT_CMD_LINE_FINISH
  uint32_t IntErrorMask;      // m_RGA3_INT_ERROR_MASK
  uint32_t IntMmu;            // m_RGA3_INT_RGA_MMU_INTR
  uint32_t SysLgcClkOn;       // m_RGA3_SYS_CTRL_RGA_LGC_CLK_ON
  uint32_t SysFrmendAutoRst;  // m_RGA3_SYS_CTRL_FRMEND_AUTO_RSTN_EN
  uint32_t SysStart;          // m_RGA3_SYS_CTRL_RGA_SART
  uint32_t SysCmdMode1;       // s_RGA3_SYS_CTRL_CMD_MODE(1)
  uint32_t SysSrstReq;        // s_RGA3_SYS_CTRL_CCLK_SRESET(1) | s_RGA3_SYS_CTRL_ACLK_SRESET(1)
  uint32_t RoSrstDone;        // m_RGA3_RO_SRST_RO_RST_DONE
  uint32_t RotBit90;          // RGA3_ROT_BIT_ROT_90
  uint32_t RotBitX;           // RGA3_ROT_BIT_X_MIRROR
  uint32_t RotBitY;           // RGA3_ROT_BIT_Y_MIRROR
} REF_RGA3_CONSTS;

void RefRga3Consts(REF_RGA3_CONSTS *C);

// 命令段偏移宏的个数与第 I 个（名字、相对命令段起点的偏移）；越界返回 0
uint32_t RefRga3OffsetCount(void);
uint32_t RefRga3OffsetAt(uint32_t I, const char **Name, uint32_t *Off);

// 按厂商路径生成一次处理：librga 的请求形状 → rga_convert_addr → rga_cmd_to_rga3_cmd → rga3_gen_reg_info 得到
//   Cmd[0..CmdRegSize)；再以单任务调用 rga3_set_reg，把写序记进 J。返回 1 = 成功；0 = 参数不受理，Why 写原因
int RefRga3Build(const REF_RGA3_TASK *T, uint32_t *Cmd, uint32_t CmdCap, REF_JRNL *J, char *Why, size_t Cap);

// ---- IEP2（厂商内核 mpp_iep2.c，参数取 MPP 用户态 iep2.c 的初值与每帧设参）------------------------------------
#define REF_IEP2_I5O2      0u
#define REF_IEP2_I1O1T     1u
#define REF_IEP2_BYPASS    2u

// 地址按角色给：三帧源（下标 0 当前、1 下一帧、2 上一帧，照厂商 iep2_params.src 的注释 "current, previous, next"
//   之外的实际用法：iep2_config 把 src[0] 写 CUR、src[1] 写 NXT、src[2] 写 PRE）、两场输出、MD、MV 与 ROI
typedef struct _REF_IEP2_TASK {
  uint32_t Mode;          // REF_IEP2_*
  uint32_t Bff;           // 1 = 底场优先（IEP2_FIELD_ORDER_BFF）
  uint32_t W;
  uint32_t H;
  uint32_t SrcStride;     // 字节
  uint32_t DstStride;     // 字节
  uint32_t SrcY[3];
  uint32_t SrcUv[3];
  uint32_t SrcV[3];
  uint32_t DstY[2];
  uint32_t DstC[2];
  uint32_t Md;
  uint32_t Mv;
  uint32_t Roi;
} REF_IEP2_TASK;

typedef struct _REF_IEP2_CONSTS {
  uint32_t FrmStart;        // IEP2_REG_FRM_START
  uint32_t IepConfig0;      // IEP2_REG_IEP_CONFIG0
  uint32_t WorkMode;        // IEP2_REG_WORK_MODE
  uint32_t IntEn;           // IEP2_REG_INT_EN
  uint32_t TimeoutCfg;      // IEP2_REG_TIMEOUT_CFG
  uint32_t ResetBits;       // CCLK_SRESET_P | ACLK_SRESET_P | HANDSAVE_P | RST_PROTECT_EN
  uint32_t AclkSreset;      // IEP2_REG_ACLK_SRESET_P
  uint32_t ArstFinishDone;  // IEP2_REG_ARST_FINISH_DONE
  uint32_t ValidIntSts;     // IEP2_REG_RO_VALID_INT_STS(0xFFFFFFFF)
  uint32_t FrmDoneSts;      // IEP2_REG_RO_FRM_DONE_STS(0xFFFFFFFF)
  uint32_t TimeoutSts;      // IEP2_REG_RO_TIMEOUT_STS(0xFFFFFFFF)
  uint32_t ModeI1O1T;       // MPP 用户态 IEP2_DIL_MODE_I1O1T
  uint32_t ModeBypass;      // MPP 用户态 IEP2_DIL_MODE_BYPASS
  uint32_t KModeI1O1T;      // 厂商内核 ROCKCHIP_IEP2_DIL_MODE_I1O1T
  uint32_t KModeBypass;     // 厂商内核 ROCKCHIP_IEP2_DIL_MODE_BYPASS
  uint32_t KMtnTab[16];     // 厂商内核的缺省运动表 iep2_mtn_tab
  uint32_t UMtnTab[16];     // MPP 用户态的缺省运动表 iep2_mtn_tab
} REF_IEP2_CONSTS;

void RefIep2Consts(REF_IEP2_CONSTS *C);

// 按厂商 iep2_run 生成一个作业的全部寄存器写（含内核自管的几笔与启动笔）。返回 1 = 成功；0 = 参数不受理
int RefIep2Run(const REF_IEP2_TASK *T, REF_JRNL *J, char *Why, size_t Cap);

// ---- IOMMU 第 2 版（厂商内核 rockchip-iommu.c）--------------------------------------------------------------------
typedef struct _REF_IOMMU_CONSTS {
  uint32_t DteAddr, Status, Command, PageFaultAddr, ZapOneLine, IntRawstat, IntClear, IntMask, IntStatus,
           AutoGating;                                          // RK_MMU_* 寄存器偏移
  uint32_t CmdEnablePaging, CmdDisablePaging, CmdEnableStall, CmdDisableStall, CmdZapCache, CmdPageFaultDone,
           CmdForceReset;                                       // RK_MMU_CMD_*
  uint32_t IrqPageFault, IrqBusError;                           // RK_MMU_IRQ_*
  uint32_t DteAddrMaskV2;                                       // (u32)RK_DTE_PT_ADDRESS_MASK_V2
  uint32_t DummyWritten;                                        // (u32)rk_dte_pt_address_v2(DTE_ADDR_DUMMY)
  uint32_t PteValid, PteReadable, PteWritable;                  // RK_PTE_PAGE_*
} REF_IOMMU_CONSTS;

void RefIommuConsts(REF_IOMMU_CONSTS *C);
uint32_t RefRkMkDteV2(uint64_t PtPa);
uint32_t RefRkMkPteV2(uint64_t Pa, uint32_t Read, uint32_t Write);
uint64_t RefRkDtePtAddressV2(uint32_t Dte);
uint32_t RefRkIovaDteIndex(uint32_t Iova);
uint32_t RefRkIovaPteIndex(uint32_t Iova);
