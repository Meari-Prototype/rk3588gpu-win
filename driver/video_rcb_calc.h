// video_rcb_calc.h：SRAM 行缓冲（SRAM row buffer）——两个窗口、固定放置表、放置与替换的计算，以及把窗口写进影子页表。
//   片上 SRAM 由两个解码核各用一段（syssram 节点的两个子节点），视频单元经影子页表按窗口 IOVA 读写。每一类的行缓冲
//   大小由用户态库按系数与图像尺寸算出；内核不信任用户态给的地址与大小，按本文件的固定表一次算定（与厂商硬件 CCU
//   路径按设备树固定表写定同形），放不下本核 SRAM 的类保留用户态给的块。
//   窗口、固定表的取值依据，以及与本模块相关的映射时机与日志行见 docs\video\iommu\sram-rcb\{design,platform,reference}.md。
//   只计算，不访问硬件：窗口的页表项写进 video_calc.h 的影子页表，表页由调用者给的 RKG_VID_SHAD_OPS 分配；
//   test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，纯函数一律放头文件）。
// 文档：VID-MMU-RCB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"    // RKG_VID_SHAD / RkgVidShadPut / RkgVidShadEnt / RKG_VID_SHAD_TOP / RKG_VID_REG_ENTRY

// ---- 两个窗口 ----------------------------------------------------------------------------------------------------------
// 每个解码核一段 SRAM，映射进本进程的第 2 版影子（两份影子共用一张目录）。IOVA 是厂商设备树的 rockchip,rcb-iova，
// 物理地址与长度是 syssram 的两个子节点；开发板实测同值：vdec0 sram_start 0xff001000、sram_size 491520、
// rcb_iova 0xfff00000；vdec1 sram_start 0xff079000、sram_size 487424、rcb_iova 0xffe00000。映射只到长度为止，
// 窗口之后到下一个窗口（vdec1 之后到 vdec0、vdec0 之后到 4 GiB）不映射：行缓冲越界写先遇到没有映射的页，
// 按页错误复位本核，写不进另一个核的 SRAM。
// 依据 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:8021-8034、:5070-5076、:5124-5130]
//   （开发板实测）。
#define RKG_VID_RCB_VDEC0_IOVA    0xFFF00000ull
#define RKG_VID_RCB_VDEC0_PA      0xFF001000ull
#define RKG_VID_RCB_VDEC0_SIZE    0x78000ull              // 491520；120 页
#define RKG_VID_RCB_VDEC1_IOVA    0xFFE00000ull
#define RKG_VID_RCB_VDEC1_PA      0xFF079000ull
#define RKG_VID_RCB_VDEC1_SIZE    0x77000ull              // 487424；119 页

// 窗口跨度：每个窗口占 1 MiB 的 IOVA 空间（厂商设备树的 rcb-iova 就是 1 MiB），只用于页错误的归属判定；
//   映射只到窗口长度为止
#define RKG_VID_RCB_WIN_SPAN      0x100000ull

// 一个窗口：映射进影子的 IOVA 与物理地址、长度（字节）与日志里的名字
typedef struct _RKG_VID_RCB_WIN {
  uint64_t    Iova;
  uint64_t    Pa;
  uint64_t    Size;
  const char *Name;
} RKG_VID_RCB_WIN;

static const RKG_VID_RCB_WIN RkgVidRcbWinVdec0 = {
  RKG_VID_RCB_VDEC0_IOVA, RKG_VID_RCB_VDEC0_PA, RKG_VID_RCB_VDEC0_SIZE, "vdec0"
};

static const RKG_VID_RCB_WIN RkgVidRcbWinVdec1 = {
  RKG_VID_RCB_VDEC1_IOVA, RKG_VID_RCB_VDEC1_PA, RKG_VID_RCB_VDEC1_SIZE, "vdec1"
};

// 编译期核对：两个窗口都在影子允许的范围之内（不小于 0xFFE00000、跨度不越过 4 GiB、页对齐、长度不超过跨度）、
//   互不重叠。窗口的顺序在 IOVA 上也必须与之相符（vdec1 在前）
RKGPU_W_STATIC_ASSERT(RKG_VID_RCB_VDEC0_IOVA >= RKG_VID_SHAD_TOP &&
                      RKG_VID_RCB_VDEC1_IOVA >= RKG_VID_SHAD_TOP,
                      "both SRAM row buffer windows start at or above the shadow table limit");
RKGPU_W_STATIC_ASSERT(RKG_VID_RCB_VDEC0_IOVA + RKG_VID_RCB_WIN_SPAN <= RKG_VID_SHAD_LIMIT &&
                      RKG_VID_RCB_VDEC1_IOVA + RKG_VID_RCB_WIN_SPAN <= RKG_VID_SHAD_LIMIT,
                      "neither window span reaches 4 GiB");
RKGPU_W_STATIC_ASSERT((RKG_VID_RCB_VDEC0_IOVA & (RKG_VID_SHAD_PAGE - 1ull)) == 0ull &&
                      (RKG_VID_RCB_VDEC0_PA & (RKG_VID_SHAD_PAGE - 1ull)) == 0ull &&
                      (RKG_VID_RCB_VDEC0_SIZE & (RKG_VID_SHAD_PAGE - 1ull)) == 0ull &&
                      (RKG_VID_RCB_VDEC1_IOVA & (RKG_VID_SHAD_PAGE - 1ull)) == 0ull &&
                      (RKG_VID_RCB_VDEC1_PA & (RKG_VID_SHAD_PAGE - 1ull)) == 0ull &&
                      (RKG_VID_RCB_VDEC1_SIZE & (RKG_VID_SHAD_PAGE - 1ull)) == 0ull,
                      "both windows are page aligned in iova, physical address and size");
RKGPU_W_STATIC_ASSERT(RKG_VID_RCB_VDEC0_SIZE <= RKG_VID_RCB_WIN_SPAN &&
                      RKG_VID_RCB_VDEC1_SIZE <= RKG_VID_RCB_WIN_SPAN,
                      "neither window is longer than its 1 MiB span");
RKGPU_W_STATIC_ASSERT(RKG_VID_RCB_VDEC1_IOVA + RKG_VID_RCB_WIN_SPAN <= RKG_VID_RCB_VDEC0_IOVA,
                      "the vdec1 window is below the vdec0 window and their spans do not overlap");
RKGPU_W_STATIC_ASSERT(RKG_VID_RCB_VDEC0_PA + RKG_VID_RCB_VDEC0_SIZE == RKG_VID_RCB_VDEC1_PA,
                      "the two SRAM segments are adjacent (vdec0 then vdec1)");

// ---- 固定放置表 ----------------------------------------------------------------------------------------------------------
// 九类（去掉 INTER_ROW：库把 INTER_ROW 放进 SRAM 会与 DDR 中的其他行缓冲冲突、降低解码性能，见
//   vdpu34x_set_rcbinfo 的注释）。次序取 MPP 用户态的优先次序模式（vdpu34x_set_rcbinfo 的 rcb_priority，
//   去掉 INTER_ROW）：DBLK_ROW、INTRA_ROW、SAO_ROW、FBC_ROW、TRANSD_ROW、STRMD_ROW、INTER_COL、FILT_COL、
//   TRANSD_COL。Reg 是单元内偏移（vdec0 的 0x214～0x238 十条），Size 是 ALIGN(系数 × 维度, 64)。
//   维度取库对 HEVC、VP9 的尺寸上界：行类 8192，列类 4352。系数取 MPP 的 rcb_coeff，与厂商设备树 rockchip,rcb-info
//   的同号项逐个相同。Coef 与 Dim 留着是为了按别的尺寸重算（RkgVidRcbNeed、RkgVidRcbFrameFits 判一张帧放不放得下），
//   Size 就是按 RKG_VID_RCB_MAX_W / RKG_VID_RCB_MAX_H 算出来的那个值，由单测锁定。
// 依据 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:31-42、:56-73、:113-171]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5070-5076]
typedef struct _RKG_VID_RCB_SLOT {
  uint32_t Reg;      // 单元内偏移（vdec0 的 function 段之后）
  uint32_t Coef;     // 系数：这一类的字节数是 ALIGN(系数 × 维度, 64)
  uint32_t Dim;      // 作用维度：RKG_VID_RCB_DIM_W 随帧宽，RKG_VID_RCB_DIM_H 随帧高
  uint32_t Size;     // 这一类放进 SRAM 时占的字节数（按 RKG_VID_RCB_MAX_W / RKG_VID_RCB_MAX_H 算得）
} RKG_VID_RCB_SLOT;

#define RKG_VID_RCB_DIM_W   0u   // 行类：随帧宽
#define RKG_VID_RCB_DIM_H   1u   // 列类：随帧高

// 固定表按这一对尺寸算定（行类看宽、列类看高），也是这张表能覆盖的最大帧。
#define RKG_VID_RCB_MAX_W   8192u
#define RKG_VID_RCB_MAX_H   4352u

#define RKG_VID_RCB_SLOTS 9u

static const RKG_VID_RCB_SLOT RkgVidRcbSlots[RKG_VID_RCB_SLOTS] = {
  { 0x22Cu, 22u, RKG_VID_RCB_DIM_W, 180224u },   // DBLK_ROW  （139）：22 × 8192
  { 0x214u,  6u, RKG_VID_RCB_DIM_W,  49152u },   // INTRA_ROW （133）： 6 × 8192
  { 0x230u,  6u, RKG_VID_RCB_DIM_W,  49152u },   // SAO_ROW   （140）： 6 × 8192
  { 0x234u, 11u, RKG_VID_RCB_DIM_W,  90112u },   // FBC_ROW   （141）：11 × 8192
  { 0x218u,  1u, RKG_VID_RCB_DIM_W,   8192u },   // TRANSD_ROW（134）： 1 × 8192
  { 0x220u,  3u, RKG_VID_RCB_DIM_W,  24576u },   // STRMD_ROW （136）： 3 × 8192
  { 0x228u,  3u, RKG_VID_RCB_DIM_H,  13056u },   // INTER_COL （138）： 3 × 4352
  { 0x238u, 67u, RKG_VID_RCB_DIM_H, 291584u },   // FILT_COL  （142）：67 × 4352；两个核都放不下，保留用户态给的地址
  { 0x21Cu,  1u, RKG_VID_RCB_DIM_H,   4352u },   // TRANSD_COL（135）： 1 × 4352
};

// 一类行缓冲在给定维度下需要的字节数：ALIGN(系数 × 维度, 64)，与用户态库、MPP 的 MPP_ALIGN(len*coef, 64) 同一算式
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:44-56]
static __inline uint64_t
RkgVidRcbNeed (uint32_t Coef, uint32_t Dim)
{
  return (((uint64_t)Coef * (uint64_t)Dim + 63ull) & ~(uint64_t)63ull);
}

// 固定表能不能装下 W×H 的一帧要用的行缓冲：1 = 能（表里九类的实际需要都不超过这一类的段长），0 = 不能（某一行类的宽、
//   或某一列类的高超出表的尺寸：硬件的写入越过那一类的段尾，落进后续类只错这一帧，越过窗口末尾就按页错误复位本核）。
//   INTER_ROW 不在表里、也不放进 SRAM，不参与判定；九项逐个判，任一超出即返回 0
static __inline uint32_t
RkgVidRcbFrameFits (uint32_t W, uint32_t H)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_RCB_SLOTS; I++) {
    uint32_t D = (RkgVidRcbSlots[I].Dim == RKG_VID_RCB_DIM_H) ? H : W;

    if (RkgVidRcbNeed(RkgVidRcbSlots[I].Coef, D) > (uint64_t)RkgVidRcbSlots[I].Size) {
      return 0u;
    }
  }
  return 1u;
}

// ---- 格式的尺寸上界 ----------------------------------------------------------------------------------------------------
// 内核没有帧宽高：RKG_VID_JOB_DESC 与提交私有数据（RKG_VID_SUB_PRIV）里都没有这两个字段，H.264 的宽高按位打包在参数集
//   段里（reg161 指向的那块，见 docs\video\decode-regs\h264\reference.md 的 SPS 位表第 38～61 位），不在寄存器写表里；
//   厂商内核另开了一条按会话的 codec-info 通道才拿到宽（DEC_INFO_WIDTH）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:387-397、:885-915]。
//   因此能不能用 SRAM 行缓冲只能按"格式能受理的最大帧"判：HEVC 与 VP9 的界是 8192×4352，与固定表同值；H.264 的界是
//   16384×16384（纹理上限 RKG_SURF_MAX_DIM 与寄存器库允许的 65520 取小者），宽与高都可能超出固定表，宽 8193 起的行类、
//   高 4353 起的列类都会写穿自己的段。依据 docs\video\d3d11-video\caps\reference.md 的"尺寸核对"一节
typedef struct _RKG_VID_RCB_FMT {
  uint32_t    Fmt;      // RKG_VID_SUB_FMT_*
  uint32_t    MaxW;     // 这个格式能受理的最大宽度
  uint32_t    MaxH;     // 这个格式能受理的最大高度
  const char *Name;
} RKG_VID_RCB_FMT;

static const RKG_VID_RCB_FMT RkgVidRcbFmts[] = {
  { RKG_VID_SUB_FMT_HEVC,  8192u,  4352u,  "HEVC"  },
  { RKG_VID_SUB_FMT_H264, 16384u, 16384u,  "H.264" },
  { RKG_VID_SUB_FMT_VP9,   8192u,  4352u,  "VP9"   },
};

#define RKG_VID_RCB_FMTS   (sizeof(RkgVidRcbFmts) / sizeof(RkgVidRcbFmts[0]))

// 格式号对应的上界项；表里没有这个格式号时返回 NULL
static __inline const RKG_VID_RCB_FMT *
RkgVidRcbFmtOf (uint32_t Fmt)
{
  uint32_t I;

  for (I = 0u; I < (uint32_t)RKG_VID_RCB_FMTS; I++) {
    if (RkgVidRcbFmts[I].Fmt == Fmt) {
      return &RkgVidRcbFmts[I];
    }
  }
  return NULL;
}

// 这个格式的作业能不能用 SRAM 行缓冲：1 = 能（它受理的最大帧都在固定表之内），0 = 不能（表里没有这个格式号，或最大帧
//   超出固定表）。H.264 的九类全部超出（见上），因此它整帧留在系统内存：不替换任何一笔，与没有本模块时逐笔相同
static __inline uint32_t
RkgVidRcbFmtFits (uint32_t Fmt)
{
  const RKG_VID_RCB_FMT *F = RkgVidRcbFmtOf(Fmt);

  return (F != NULL) ? RkgVidRcbFrameFits(F->MaxW, F->MaxH) : 0u;
}

// 格式的名字（日志用）；表里没有这个格式号时返回 NULL，调用者改写格式号本身
static __inline const char *
RkgVidRcbFmtName (uint32_t Fmt)
{
  const RKG_VID_RCB_FMT *F = RkgVidRcbFmtOf(Fmt);

  return (F != NULL) ? F->Name : NULL;
}

// 一类行缓冲在本核 SRAM 里的块内偏移。按固定表的次序从 0 起累加；某类放进去会超过本核 SRAM 长度时跳过这一类、
//   偏移不前进，继续下一类（与厂商 mpp_set_rcbbuf 同一规则）。返回 1 = 这一类在表里且放得下、*Off 是块内偏移；
//   0 = 不在表里或放不下。
static __inline uint32_t
RkgVidRcbPlace (const RKG_VID_RCB_WIN *W, uint32_t Reg, uint64_t *Off)
{
  uint64_t At = 0ull;
  uint32_t I;

  if (W == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_VID_RCB_SLOTS; I++) {
    if (At + (uint64_t)RkgVidRcbSlots[I].Size > W->Size) {
      continue;                                  // 放不进本核 SRAM：这一类保留用户态给的块
    }
    if (RkgVidRcbSlots[I].Reg == Reg) {
      if (Off != NULL) {
        *Off = At;
      }
      return 1u;
    }
    At += (uint64_t)RkgVidRcbSlots[I].Size;
  }
  return 0u;
}

// 一条用户条目替换后的写值：1 = 这一条替换，*Val 是窗口 IOVA 加这一类的块内偏移；0 = 不替换（*Val 不变）。
//   条件依次是：条目带地址标志、寄存器在固定表里（0x214～0x238 之外的寄存器与 INTER_ROW 的 0x224 不在表里）、
//   这一类在本核窗口里放得下。用户态的原值与校验都不看：作业校验已经在提交时核对了原值。
static __inline uint32_t
RkgVidRcbValue (const RKG_VID_RCB_WIN *W, const RKG_VID_REG_ENTRY *Entry, uint32_t *Val)
{
  uint64_t Off = 0ull;

  if (W == NULL || Entry == NULL) {
    return 0u;
  }
  if ((Entry->Flags & RKG_VID_REG_F_IOVA) == 0u) {
    return 0u;
  }
  if (RkgVidRcbPlace(W, (uint32_t)Entry->Reg, &Off) == 0u) {
    return 0u;
  }
  if (Val != NULL) {
    *Val = (uint32_t)(W->Iova + Off);
  }
  return 1u;
}

// 一笔启动步骤要不要换成 SRAM 窗口里的地址：1 = 已替换（St->Val 是窗口 IOVA 加这一类的块内偏移），0 = 不替换。
//   只改这一笔的写值，笔数、笔序与偏移都不变。条件依次是：窗口不为 NULL、这一笔是用户条目（固定笔、地址高半、屏障与
//   启动位都不动，跳过笔本来就不写）、条目的寄存器在固定表里且这一类在本核窗口里放得下（由 RkgVidRcbValue 判，它同时
//   要求条目带地址标志）。写表里没有行缓冲条目是合法的：一个作业可以一笔都不替换
static __inline uint32_t
RkgVidRcbStep (const RKG_VID_JOB_DESC *D, const RKG_VID_RCB_WIN *W, uint32_t Index,
               const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_JOB_STEP *St)
{
  uint32_t User;
  uint32_t Val = 0u;

  if (D == NULL || W == NULL || Ent == NULL || St == NULL) {
    return 0u;
  }
  User = D->FixedCount + D->HighCount;
  if ((Index < User) || (Index >= User + Count)) {
    return 0u;                                    // 用户条目一段之外：固定笔、地址高半、屏障、启动位
  }
  if (St->Kind != RKG_VID_JOB_ST_WRITE) {
    return 0u;                                    // 跳过笔（启动寄存器的用户条目）不写，值已并进启动笔
  }
  if (RkgVidRcbValue(W, &Ent[Index - User], &Val) == 0u) {
    return 0u;
  }
  St->Val = Val;
  return 1u;
}

// 故障地址是否落在某个窗口的 IOVA 跨度之内：1 = 在窗口里，0 = 不在。判定按 1 MiB 的跨度（RKG_VID_RCB_WIN_SPAN）而不是
//   映射的长度：行缓冲越过 SRAM 末尾之后仍落在这个跨度里，按本核的窗口报出；跨度之外的地址是用户态给了越界的地址。
//   W 为 NULL（本单元没有 SRAM）时返回 0
static __inline uint32_t
RkgVidRcbInWin (const RKG_VID_RCB_WIN *W, uint64_t Iova)
{
  if (W == NULL) {
    return 0u;
  }
  return ((Iova >= W->Iova) && ((Iova - W->Iova) < RKG_VID_RCB_WIN_SPAN)) ? 1u : 0u;
}

// 把一个窗口按页写进影子：第 i 页的 IOVA 映到物理地址 Pa + i × 4 KiB。全部成功返回页数，任一页失败返回 0
//   （失败的那一页由 RkgVidShadPut 计数并记下原因，调用者据此写一行 W）。窗口的页表项在影子的整个生命期内不变，
//   之后不需要清 TLB：切换页目录的第 5 步已清除整个 TLB。
static __inline uint32_t
RkgVidRcbShadMap (RKG_VID_SHAD *S, const RKG_VID_RCB_WIN *W, RKG_VID_SHAD_RES *Res)
{
  uint32_t Pages;
  uint32_t I;

  if (S == NULL || W == NULL || Res == NULL) {
    return 0u;
  }
  Pages = (uint32_t)(W->Size >> RKG_VID_SHAD_PAGE_SHIFT);
  for (I = 0u; I < Pages; I++) {
    uint64_t Iova = W->Iova + (uint64_t)I * RKG_VID_SHAD_PAGE;
    uint64_t Pa = W->Pa + (uint64_t)I * RKG_VID_SHAD_PAGE;

    if (RkgVidShadPut(S, Iova, RkgVidShadEnt(S, Pa), Res) == 0u) {
      return 0u;
    }
  }
  return Pages;
}
