// video_wtab.h：视频寄存器写表的核对——八个视频单元（VDPU381、VDPU981、VEPU580、VDPU121、rkjpegd、VEPU121、RGA3、IEP2）按格式的可写表、
//   按格式的地址表、按单元的整表核对与一条提交的逐条核对。内核的提交入口（vdec.c 的 RkgVidSubmit）与用户态的寄存器写表库都包含本文件，用同一份表、同一份
//   判定：用户态先按它核对自己生成的写表，内核再按它核对收到的写表，两边的结论因此相同。
//   本文件只依赖 rk3588gpu_wddm.h（写表的条目与头、单元号与格式号）与 C 标准头，不含内核类型与内核头，用户态的 C
//   编译器可以直接包含。只计算：不写日志、不计数、不分配内存、不访问硬件。
//   判定顺序、原因码与日志行见 docs\video\engine\validation\{design,reference}.md；编码核的寄存器与来源见
//   docs\video\encode\h264-regs\reference.md（H.264）与 docs\video\encode\hevc-regs\reference.md（HEVC）。
//   模型照厂商内核：内核按单元、按格式持有可写的寄存器集合与地址寄存器的集合，地址寄存器的集合不由用户态的标志决定
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:105-123]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:201-209]。
// 文档：VID-ENG-VALID
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu_wddm.h"   // RKG_VID_REG_ENTRY、RKG_VID_SUB_PRIV、RKG_VID_SUB_UNIT_*、RKG_VID_SUB_FMT_*、RKG_VID_REG_F_*

// 通过：与 12 个原因码都不冲突
#define RKG_VID_VALID_OK          0xFFFFFFFFu
// 出参 Entry 的"原因不在某一条条目上"：头的字段（含头的 Flags）用它
#define RKG_VID_VALID_NO_ENTRY    0xFFFFFFFFu

// 原因码。顺序与判定表一致：头四项、条目数与范围两项、白名单与重复两项、标志位一项、地址两项。
//   地址的判定里只有两条在这里（不在预留区、小于 0xFFE00000）：Value 是 32 位，"4 GiB 以下"由字段宽度满足，不为它设原因码。
//   第三条（影子页表里有没有映射）要看内核侧的影子页表，由提交入口判：原因码 12 只由它填，本文件永不返回
#define RKG_VID_REJ_MAGIC         0u    // 头的 magic 不是 'WKGR'
#define RKG_VID_REJ_VERSION       1u    // 头的版本不是 1
#define RKG_VID_REJ_UNIT          2u    // 头的单元号不是本节点的单元（调用者给的期望单元号）
#define RKG_VID_REJ_FORMAT        3u    // 格式号不是本单元收的格式：单元 1 收 0（HEVC）、1（H.264）、2（VP9），单元 2 收
                                        //   17（AV1），单元 3 收 0x100（H.264 编码）与 0x101（HEVC 编码），单元 4 收 0x201、
                                        //   0x202、0x205、0x206、0x20A，单元 5 收 0x300（JPEG），单元 6 收 0x402（JPEG 编码），
                                        //   单元 7 收 0x500（RGA3），单元 8 收 0x600（IEP2）；或单元 4 写表里 0x0D4 的
                                        //   dec_mode 缺失、与格式号的低 4 位不符（这时 Field 为 "entry.dec_mode"），或单元 6
                                        //   的四个控制寄存器缺失、位域不符，或单元 7 缺命令段的某个寄存器、0x1BC 不为 0，
                                        //   或单元 8 缺某个配置寄存器、0x004 的 bit19～22 不为 0
#define RKG_VID_REJ_COUNT         4u    // 条目数为 0（命令缓冲非 0、写表为空），或大于本单元的条目上限：单元 1、2、4、
                                        //   5、6、7、8 是 384，单元 3 是 2048
#define RKG_VID_REJ_ALIGN         5u    // Reg 不是 4 的倍数
#define RKG_VID_REJ_RANGE         6u    // Reg 越过本单元的范围：单元 1 大于 0x458，单元 2 小于 0x008 或大于 0x628，单元 4
                                        //   在 0x0C8～0x278 之外，单元 5 在 0x004～0x044 之外，单元 6 大于 0x2DC，
                                        //   单元 7 在 0x100～0x1BC 之外，单元 8 在 0x004～0x17C 之外。
                                        //   单元 3 没有范围，段外的偏移按"不在可写表里"拒绝
#define RKG_VID_REJ_KERNEL        7u    // Reg 不在本单元的可写表里（单元 1 的内核自管寄存器按种类命名），或条目标了地址而
                                        //   Reg 不在本格式的地址表里
#define RKG_VID_REJ_DUP           8u    // 同一 Reg 出现两次
#define RKG_VID_REJ_FLAGS         9u    // 标志位的保留位非 0（条目的 bit1～bit15，或头的 Flags）
#define RKG_VID_REJ_IOVA_HI       10u   // 地址不小于 0xFFE00000
#define RKG_VID_REJ_IOVA_RESV     11u   // 地址落在本进程的预留区
#define RKG_VID_REJ_IOVA_MAP      12u   // 地址在本进程的影子页表里没有映射：单元只能按影子那张 4 GiB 的目录寻址，这一笔会读到
                                        //   没映射的页。只有提交入口能判（要看内核侧的影子页表，本文件拿不到），
                                        //   RkgVidValidSubmit 因此永不返回它；判定见 video_calc.h 的 RkgVidShadUnmapped
#define RKG_VID_REJ_TOTAL         13u   // 原因码的个数（内核按引擎计数的数组长度）

// RKG_VID_REJ_KERNEL 的种类（拒绝行的 %s 列）。0～5 是单元 1 里有名字的内核自管寄存器（都在 0x458 以内；
//   清 cache 的六个寄存器与 0x518 在 0x458 以上，按范围拒绝）；单元 4 的 0x0DC、0x0E8 借用 3（interrupt）与
//   2（soft-reset）；6 是"不在可写表里"的其余偏移（三个单元都用，含 AV1
//   的 64 位地址高半与未具名的偏移）；7 是"标了地址却不在地址表里"
#define RKG_VID_KNOWN_PRODUCT_ID   0u    // 0x000：产品号在 [31:16]，只读（开发板实测 0x53813F05）
#define RKG_VID_KNOWN_START        1u    // 0x028：bit0 写 1 单元立即开始解码
#define RKG_VID_KNOWN_SOFT_RESET   2u    // 0x02C：中断使能与软复位（bit20）所在的寄存器，由内核在启动与复位时写
#define RKG_VID_KNOWN_INTERRUPT    3u    // 0x380：ISR 认领时读、清源时写 0
#define RKG_VID_KNOWN_WORK_COUNT   4u    // 0x41C：只读，完成时读它作统计
#define RKG_VID_KNOWN_PERF_SELECT  5u    // 0x424～0x430：诊断时由内核写
#define RKG_VID_KNOWN_NOT_WRITABLE 6u    // 不在本单元的可写表里
#define RKG_VID_KNOWN_NOT_ADDRESS  7u    // 条目标了地址，但 Reg 不在本格式的地址表里
#define RKG_VID_KNOWN_COUNT        8u

// 性能选择的四个寄存器占一个连续区间（写错时表现为整机停止响应，不是解码失败）
#define RKG_VID_KNOWN_PERF_FIRST   0x424u
#define RKG_VID_KNOWN_PERF_LAST    0x430u

// 地址字段的上限：最上面 2 MiB 留给 SRAM 行缓冲。开发板实测 vdec0 的行缓冲固定映射在 0xFFF00000、vdec1 在
//   0xFFE00000，各 1 MiB。内核的影子页表按同一上限只同步这之下的映射
#define RKG_VID_VALID_IOVA_LIMIT   0xFFE00000u

// 地址的两条范围条件，作业校验与内核的影子页表共用：同一地址在提交时判为合法、在执行时却没有映射，用户态就无法理解
//   失败的原因。1 = 小于 0xFFE00000
static __inline uint32_t
RkgVidShadTopOk (uint64_t Va)
{
  return (Va < (uint64_t)RKG_VID_VALID_IOVA_LIMIT) ? 1u : 0u;
}

// 1 = 不在预留区 [ResvStart, ResvStart + ResvSize)（ResvSize 为 0 时没有预留区，任何地址都在外面）
static __inline uint32_t
RkgVidShadResvOk (uint64_t Va, uint64_t ResvStart, uint64_t ResvSize)
{
  if (ResvSize == 0ull) {
    return 1u;
  }
  return (Va >= ResvStart && Va - ResvStart < ResvSize) ? 0u : 1u;
}

// ---- 表的两种写法与查询 ----------------------------------------------------------------------------------------------
// 可写集合连续成段时用段表（单元 1、3），零散时用偏移表（单元 2 与全部地址表）。两种表都按偏移升序排列、互不重叠

typedef struct _RKG_VID_VALID_SEG {
  uint16_t First;   // 段的首个偏移（含），4 的倍数
  uint16_t Last;    // 段的末个偏移（含），4 的倍数，不小于 First
} RKG_VID_VALID_SEG;

// 偏移表里有没有 Reg。表最多 218 条、一条提交最多 2048 条，线性查找足够（提交路径不在中断里）。1 = 在表里
static __inline uint32_t
RkgVidValidTableHas (const uint16_t *Tab, uint32_t TabCount, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < TabCount; I++) {
    if ((uint32_t)Tab[I] == Reg) {
      return 1u;
    }
  }
  return 0u;
}

// 段表里有没有 Reg：读到第一个起点大于 Reg 的段即可返回。1 = 落在某一段里
static __inline uint32_t
RkgVidValidSegHas (const RKG_VID_VALID_SEG *Seg, uint32_t SegCount, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < SegCount; I++) {
    if (Reg < (uint32_t)Seg[I].First) {
      return 0u;
    }
    if (Reg <= (uint32_t)Seg[I].Last) {
      return 1u;
    }
  }
  return 0u;
}

// 段表里 4 字节偏移的个数（段的首末都含）。单测用它核对表的条数
static __inline uint32_t
RkgVidValidSegCount (const RKG_VID_VALID_SEG *Seg, uint32_t SegCount)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = 0u; I < SegCount; I++) {
    N += ((uint32_t)Seg[I].Last - (uint32_t)Seg[I].First) / 4u + 1u;
  }
  return N;
}

// ---- 单元 1（VDPU381，H.264、HEVC、VP9 解码） --------------------------------------------------------------------
// 可写表按 MPP 的寄存器结构 Vdpu34xRegSet 的分组：reg8～32（通用）、64～112（参数）、128～197（地址）、200～204（高位
//   POC）、256～277（统计）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h]；另加厂商地址表里
//   的 reg198、199（不在 MPP 的地址组里，地址表要求它们可写）。去掉内核自管的 reg10（0x028 启动）、reg11（0x02C 中断使能
//   与软复位）、reg263（0x41C 工作计数）与 reg265～268（0x424～0x430 性能选择）。中断与状态组 reg224～237（0x380 起）
//   由硬件写、ISR 读，不在表里。共 7 段、166 个偏移。
//   寄存器号 × 4 是单元内的字节偏移；条目的 Reg 就是这个偏移（vdec0 的 function 段在窗口 0x100 起，前缀由内核加）。
#define RKG_VID_VALID_VDPU381_WRITABLE_SEGS  7u
#define RKG_VID_VALID_VDPU381_WRITABLE_COUNT 166u

static const RKG_VID_VALID_SEG RkgVidValidVdpu381Writable[RKG_VID_VALID_VDPU381_WRITABLE_SEGS] = {
  { 0x020u, 0x024u },   // reg8～9：格式与使能
  { 0x030u, 0x080u },   // reg12～32：通用配置（含超时阈值、行距与 cache 控制）
  { 0x100u, 0x1C0u },   // reg64～112：码流与帧的参数
  { 0x200u, 0x330u },   // reg128～204：地址组、reg198～199 与高位 POC
  { 0x400u, 0x418u },   // reg256～262：统计的使能与配置
  { 0x420u, 0x420u },   // reg264
  { 0x434u, 0x454u },   // reg269～277：像素范围检测与错误扩散统计
};

// 单元 1 的范围上界：厂商作业寄存器表 279 个 × 4 − 4。范围外的偏移按 RKG_VID_REJ_RANGE 拒绝（含清 cache 的六个寄存器
//   与 0x518），范围内而不在可写表里的按 RKG_VID_REJ_KERNEL 拒绝
#define RKG_VID_VALID_VDPU381_REG_LAST 0x458u

// 整表齐备（第 8 步）的必需集合：可写表去掉 reg198、199（0x318、0x31C）后的 164 个偏移。这两条不在 MPP 的寄存器组里，
//   用户态库从不写，六份真实写表都缺。0x2D0（reg180，缩放表地址）只在 0x030（reg12）的 bit8 scanlist_addr_valid_en 为 1
//   时必需：为 0 时单元不读 reg180，不写不会让单元按上一个作业的地址访存。三份真实写表的 0x030：H.264 0x182（bit8 = 1，
//   表里有 0x2D0）、HEVC 0x083（bit8 = 0，表里没有，163 条）、VP9 0x082（bit8 = 0，表里有 0x2D0）
//   [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h]
#define RKG_VID_VALID_VDPU381_REG_ENABLE   0x030u
#define RKG_VID_VALID_VDPU381_REG_SCANLIST 0x2D0u
#define RKG_VID_VALID_VDPU381_FULL_SKIP    2u
#define RKG_VID_VALID_VDPU381_FULL_NEED    (RKG_VID_VALID_VDPU381_WRITABLE_COUNT - RKG_VID_VALID_VDPU381_FULL_SKIP)

// 单元 1 的地址表，按格式取：厂商内核的 trans_tbl_h264d（HEVC 的 trans_tbl_h265d 与它逐项相同）与 trans_tbl_vp9d，
//   寄存器号 × 4 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:105-123]
#define RKG_VID_VALID_VDPU381_ADDR_H264_COUNT 53u
#define RKG_VID_VALID_VDPU381_ADDR_VP9_COUNT  46u

static const uint16_t RkgVidValidVdpu381AddrH264[RKG_VID_VALID_VDPU381_ADDR_H264_COUNT] = {
  0x200, 0x204, 0x208, 0x20C, 0x210, 0x214, 0x218, 0x21C,   // reg128～142
  0x220, 0x224, 0x228, 0x22C, 0x230, 0x234, 0x238, 0x284,   // reg161
  0x28C, 0x290, 0x294, 0x298, 0x29C, 0x2A0, 0x2A4, 0x2A8,   // reg163～199
  0x2AC, 0x2B0, 0x2B4, 0x2B8, 0x2BC, 0x2C0, 0x2C4, 0x2C8,
  0x2CC, 0x2D0, 0x2D4, 0x2D8, 0x2DC, 0x2E0, 0x2E4, 0x2E8,
  0x2EC, 0x2F0, 0x2F4, 0x2F8, 0x2FC, 0x300, 0x304, 0x308,
  0x30C, 0x310, 0x314, 0x318, 0x31C,
};

static const uint16_t RkgVidValidVdpu381AddrVp9[RKG_VID_VALID_VDPU381_ADDR_VP9_COUNT] = {
  0x200, 0x204, 0x208, 0x20C, 0x210, 0x214, 0x218, 0x21C,   // reg128～142
  0x220, 0x224, 0x228, 0x22C, 0x230, 0x234, 0x238, 0x280,   // reg160
  0x288, 0x290, 0x294, 0x298, 0x29C, 0x2A0, 0x2A4, 0x2A8,   // reg162、164～172
  0x2AC, 0x2B0, 0x2D0, 0x2D4, 0x2D8, 0x2DC, 0x2E0, 0x2E4,   // reg180～199
  0x2E8, 0x2EC, 0x2F0, 0x2F4, 0x2F8, 0x2FC, 0x300, 0x304,
  0x308, 0x30C, 0x310, 0x314, 0x318, 0x31C,
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVdpu381AddrH264) / sizeof(RkgVidValidVdpu381AddrH264[0]) ==
                      RKG_VID_VALID_VDPU381_ADDR_H264_COUNT, "unit 1 H.264/HEVC address table has 53 offsets");
RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVdpu381AddrVp9) / sizeof(RkgVidValidVdpu381AddrVp9[0]) ==
                      RKG_VID_VALID_VDPU381_ADDR_VP9_COUNT, "unit 1 VP9 address table has 46 offsets");

// 单元 1 里有名字的内核自管寄存器：返回 1 = Reg 是其中之一（Kind 填种类），0 = 不是
static __inline uint32_t
RkgVidValidKnownKind (uint32_t Reg, uint32_t *Kind)
{
  uint32_t K;

  switch (Reg) {
  case 0x000u:
    K = RKG_VID_KNOWN_PRODUCT_ID;
    break;
  case 0x028u:
    K = RKG_VID_KNOWN_START;
    break;
  case 0x02Cu:
    K = RKG_VID_KNOWN_SOFT_RESET;
    break;
  case 0x380u:
    K = RKG_VID_KNOWN_INTERRUPT;
    break;
  case 0x41Cu:
    K = RKG_VID_KNOWN_WORK_COUNT;
    break;
  default:
    if (Reg < RKG_VID_KNOWN_PERF_FIRST || Reg > RKG_VID_KNOWN_PERF_LAST) {
      return 0u;
    }
    K = RKG_VID_KNOWN_PERF_SELECT;
    break;
  }
  if (Kind != NULL) {
    *Kind = K;
  }
  return 1u;
}

// ---- 单元 2（VDPU981，AV1 解码） ---------------------------------------------------------------------------------
// 范围 0x008～0x628：下界排除内核自管的 swreg0（产品号）与 swreg1（启动与中断状态），上界是主线在该单元上用到的最大号
//   swreg394 的字节偏移
#define RKG_VID_VALID_VDPU981_REG_FIRST 0x008u
#define RKG_VID_VALID_VDPU981_REG_LAST  0x628u

// 可写表：MPP 的寄存器结构里 swreg2～394 中具名的寄存器，去掉只装 64 位地址高半的 73 个，共 218 条，按偏移升序
//   [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h]。高半由内核在启动序列写 0，用户条目里出现时按
//   "不在可写表里"拒绝；号 118～131、148～165、180～181、205～222、239～256、267～297 与 316 未具名，同样不在表里。
//   0x53C、0x594、0x5D8、0x61C 是 pp0～pp3 的 crop2 寄存器：MPP 没有定义它们的色度下行基址（结构里被注释掉），因此
//   它们不是地址高半，留在表里。条数小于 384 条的条目上限
#define RKG_VID_VALID_VDPU981_WRITABLE_COUNT 218u

static const uint16_t RkgVidValidVdpu981Writable[RKG_VID_VALID_VDPU981_WRITABLE_COUNT] = {
  0x008, 0x00C, 0x010, 0x014, 0x018, 0x01C, 0x020, 0x024,
  0x028, 0x02C, 0x030, 0x034, 0x038, 0x03C, 0x040, 0x044,
  0x048, 0x04C, 0x050, 0x054, 0x058, 0x05C, 0x060, 0x064,
  0x068, 0x06C, 0x070, 0x074, 0x078, 0x07C, 0x080, 0x084,
  0x088, 0x08C, 0x090, 0x094, 0x098, 0x09C, 0x0A0, 0x0A4,
  0x0A8, 0x0AC, 0x0B0, 0x0B4, 0x0B8, 0x0BC, 0x0C0, 0x0C4,
  0x0C8, 0x0CC, 0x0D0, 0x0D4, 0x0D8, 0x0DC, 0x0E0, 0x0E4,
  0x0E8, 0x0EC, 0x0F0, 0x0F4, 0x0F8, 0x0FC, 0x104, 0x10C,
  0x114, 0x11C, 0x124, 0x12C, 0x134, 0x13C, 0x144, 0x14C,
  0x154, 0x15C, 0x164, 0x16C, 0x174, 0x17C, 0x184, 0x18C,
  0x194, 0x19C, 0x1A4, 0x1AC, 0x1B4, 0x1BC, 0x1C4, 0x1CC,
  0x1D4, 0x214, 0x21C, 0x224, 0x22C, 0x234, 0x23C, 0x244,
  0x24C, 0x29C, 0x2A4, 0x2AC, 0x2B4, 0x2BC, 0x2C4, 0x2CC,
  0x2DC, 0x2E0, 0x2E4, 0x2E8, 0x2EC, 0x2F0, 0x2F8, 0x300,
  0x308, 0x310, 0x318, 0x320, 0x328, 0x330, 0x380, 0x388,
  0x390, 0x398, 0x3A0, 0x3A8, 0x3B0, 0x3B8, 0x404, 0x408,
  0x40C, 0x410, 0x414, 0x418, 0x41C, 0x420, 0x424, 0x428,
  0x4A8, 0x4AC, 0x4B0, 0x4B4, 0x4B8, 0x4BC, 0x4C0, 0x4C4,
  0x4C8, 0x4CC, 0x4D0, 0x4D4, 0x4D8, 0x4DC, 0x4E0, 0x4E4,
  0x4E8, 0x4EC, 0x4F4, 0x4F8, 0x4FC, 0x500, 0x504, 0x508,
  0x50C, 0x510, 0x518, 0x520, 0x524, 0x528, 0x52C, 0x530,
  0x538, 0x53C, 0x540, 0x544, 0x54C, 0x554, 0x558, 0x55C,
  0x560, 0x564, 0x568, 0x570, 0x578, 0x57C, 0x580, 0x584,
  0x588, 0x590, 0x594, 0x598, 0x59C, 0x5A0, 0x5A4, 0x5A8,
  0x5AC, 0x5B4, 0x5BC, 0x5C0, 0x5C4, 0x5C8, 0x5CC, 0x5D4,
  0x5D8, 0x5DC, 0x5E0, 0x5E4, 0x5E8, 0x5EC, 0x5F0, 0x5F8,
  0x600, 0x604, 0x608, 0x60C, 0x610, 0x618, 0x61C, 0x620,
  0x624, 0x628,
};

// 地址表：厂商内核 trans_tbl_av1_vcd 里落在 0x628 以内的 65 条（505、507 在范围外），寄存器号 × 4
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:201-209]，另加后处理器 pp2、pp3 的
//   亮度与色度输出基址低半 0x5B4、0x5BC、0x5F8、0x600（swreg365、367、382、384）
//   [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h]，共 69 条，按偏移升序。
//   这四个在可写表里，厂商的转换表不含它们（厂商只靠 IOMMU 域限制访问）；本驱动对地址另核上限 0xFFE00000 与本进程的内核预留区，
//   可写的地址寄存器不在本表里就绕过这两项核对，因此与其余输出基址同样列入。每条都是 64 位地址的低半，高半是它的前一个
//   寄存器（低半 − 4，见 MPP 寄存器结构里成对的 *_msb 与 *_lsb）；高半不在可写表里，由内核在启动序列按本表写 0
//   （VSI 的 IOVA 是 32 位）
#define RKG_VID_VALID_VDPU981_ADDRESS_COUNT  69u

static const uint16_t RkgVidValidVdpu981Address[RKG_VID_VALID_VDPU981_ADDRESS_COUNT] = {
  0x104, 0x10C, 0x114, 0x11C, 0x124, 0x12C, 0x134, 0x13C,   // 当前帧与参考 0～6 的亮度、段图、全局运动
  0x144, 0x14C, 0x154, 0x15C, 0x164, 0x16C, 0x174, 0x17C,   // CDEF、左列、superres、LR、颗粒
  0x184, 0x18C, 0x194, 0x19C, 0x1A4, 0x1AC, 0x1B4, 0x1BC,   // 当前帧与参考的色度
  0x1C4, 0x1CC, 0x1D4, 0x214, 0x21C, 0x224, 0x22C, 0x234,   // 左列；当前帧与参考的运动矢量
  0x23C, 0x244, 0x24C, 0x29C, 0x2A4, 0x2AC, 0x2B4, 0x2BC,   // tile、码流、CDF 输出与输入、MC 同步
  0x2C4, 0x2CC, 0x2DC, 0x2F8, 0x300, 0x308, 0x310, 0x318,   // db_data、db_ctrl；当前帧与参考的亮度 tile 缓冲
  0x320, 0x328, 0x330, 0x380, 0x388, 0x390, 0x398, 0x3A0,   // 当前帧与参考的色度 tile 缓冲
  0x3A8, 0x3B0, 0x3B8, 0x518, 0x520, 0x54C, 0x554, 0x570,   // 后处理器的输入与 pp0、pp1 两路输出
  0x578, 0x5B4, 0x5BC, 0x5F8, 0x600,                         // pp1 色度；pp2、pp3 两路输出
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVdpu981Writable) / sizeof(RkgVidValidVdpu981Writable[0]) ==
                      RKG_VID_VALID_VDPU981_WRITABLE_COUNT, "unit 2 writable table has 218 offsets");
RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVdpu981Address) / sizeof(RkgVidValidVdpu981Address[0]) ==
                      RKG_VID_VALID_VDPU981_ADDRESS_COUNT, "unit 2 address table has 69 offsets");

// ---- 单元 3（VEPU580，H.264 与 HEVC 编码） ------------------------------------------------------------------------
// 可写表按格式各一张：七段寄存器结构（控制、基础、码率、参数、RDO、缩放、OSD）里具名、非保留的偏移，去掉内核自管的
//   八个——产品号 0x000、启动 0x010、安全清除 0x014、中断使能 0x020、中断屏蔽 0x024、中断清除 0x028、状态 0x02C、
//   双核握手 0x304。状态段（0x4000 起）与调试段（0x5000 起）不在这七段之内，因此不可写；看门狗 0x038 在表里，由用户态
//   按一帧的像素数换算时限。MPP 经 MPP_DEV_REG_WR 发给内核的段：H.264 七段（hal_h264e_vepu580.c 的 wr_cfg），HEVC 六段
//   （hal_h265e_vepu580.c 的 hal_h265e_v580_send_regs：ctl、base、rc_klut、wgt、rdo、osd_cfg；缩放表在 vepu580_rdo_cfg
//   里，没有单独的 scl 段）。
//   H.264（格式号 0x100）：偏移共 1341 个，29 段，从 0x030 到 0x347C。寄存器与来源见 docs\video\encode\h264-regs\reference.md
#define RKG_VID_VALID_VEPU580_WRITABLE_COUNT 1341u
#define RKG_VID_VALID_VEPU580_WRITABLE_SEGS  29u

static const RKG_VID_VALID_SEG RkgVidValidVepu580Writable[RKG_VID_VALID_VEPU580_WRITABLE_SEGS] = {
  { 0x0030u, 0x005Cu },   //  1 控制：总线映射、看门狗、QoS、空闲与功能使能、RDO 门控、核号
  { 0x0280u, 0x02DCu },   //  2 基础：输入、重建写、参考读、码流、滤波、ROI、错误缓冲地址
  { 0x0300u, 0x0300u },   //  3 基础：语法、QP、当前帧作参考
  { 0x0310u, 0x0338u },   //  4 基础：尺寸、填充、输入格式、颜色转换、图片偏移与行距
  { 0x0350u, 0x0358u },   //  5 基础：码率开关、QP 范围、块的目标位数
  { 0x0360u, 0x0368u },   //  6 基础：片切分
  { 0x0370u, 0x0370u },   //  7 基础：运动搜索范围
  { 0x0374u, 0x0378u },   //  8 基础：运动搜索配置与缓存
  { 0x0380u, 0x0380u },   //  9 基础：全局运动矢量
  { 0x0390u, 0x0390u },   // 10 基础：ROI 使能
  { 0x03A0u, 0x03A4u },   // 11 基础：RDO 配置与帧内代价
  { 0x03B0u, 0x03DCu },   // 12 基础：NAL、SPS、PPS、片头与参考标记
  { 0x03F0u, 0x03F4u },   // 13 基础：片配置与片位置
  { 0x1000u, 0x1028u },   // 14 码率：QP 调整与阈值
  { 0x1030u, 0x1060u },   // 15 码率：ROI 的 QP 阈值、AQ 阈值与步进
  { 0x1070u, 0x1074u },   // 16 码率：模式判决的 SAD 与 MADI 阈值
  { 0x1080u, 0x10E0u },   // 17 码率：色度 KLUT 偏移与权重
  { 0x1700u, 0x1728u },   // 18 参数：帧内代价阈值与权重
  { 0x1730u, 0x1730u },   // 19 参数：量化偏置
  { 0x1740u, 0x1758u },   // 20 参数：ATR 阈值与权重
  { 0x1760u, 0x177Cu },   // 21 参数：运动搜索的 SQI 阈值与权重
  { 0x1800u, 0x18CCu },   // 22 参数：帧内预测的逐 QP 权重
  { 0x1900u, 0x19CCu },   // 23 参数：RDO 的逐 QP 权重
  { 0x2000u, 0x21E4u },   // 24 RDO：模式判决的阈值与代价
  { 0x2200u, 0x2C98u },   // 25 缩放：缩放矩阵、量化与反量化表
  { 0x3000u, 0x3008u },   // 26 OSD：反色与配置
  { 0x3010u, 0x304Cu },   // 27 OSD：八个区域的位置
  { 0x3050u, 0x306Cu },   // 28 OSD：八个区域的地址
  { 0x3080u, 0x347Cu },   // 29 OSD：256 色调色板
};

// 地址表：基础段的 24 个地址寄存器（0x280～0x2DC：输入三个、重建写的头与体、参考读的头与体、cmvw/cmvr、缩略帧写与读、
//   meiw、码流 bsbt/bsbb/bsbr/bsbs、lpfw/lpfr、四个 ROI、ebuft/ebufb）与 OSD 的 8 个（0x3050～0x306C，八个区域各一个）。
//   两个区间内的偏移全是地址寄存器、逐 4 字节连续，因此用段表示；共 32 个。两种格式共用这一张：这些寄存器都在
//   vepu580_common.h 的 Vepu580BaseCommon 与 Vepu580OsdReg 里，两种格式的基础段与 OSD 段都嵌入这两个结构
#define RKG_VID_VALID_VEPU580_ADDR_BASE_FIRST 0x0280u
#define RKG_VID_VALID_VEPU580_ADDR_BASE_LAST  0x02DCu
#define RKG_VID_VALID_VEPU580_ADDR_OSD_FIRST  0x3050u
#define RKG_VID_VALID_VEPU580_ADDR_OSD_LAST   0x306Cu
#define RKG_VID_VALID_VEPU580_ADDR_SEGS       2u
#define RKG_VID_VALID_VEPU580_ADDRESS_COUNT   32u

static const RKG_VID_VALID_SEG RkgVidValidVepu580Address[RKG_VID_VALID_VEPU580_ADDR_SEGS] = {
  { RKG_VID_VALID_VEPU580_ADDR_BASE_FIRST, RKG_VID_VALID_VEPU580_ADDR_BASE_LAST },   // 基础段的 24 个
  { RKG_VID_VALID_VEPU580_ADDR_OSD_FIRST, RKG_VID_VALID_VEPU580_ADDR_OSD_LAST },     // OSD 的 8 个
};

RKGPU_W_STATIC_ASSERT(((RKG_VID_VALID_VEPU580_ADDR_BASE_LAST - RKG_VID_VALID_VEPU580_ADDR_BASE_FIRST) / 4u + 1u) +
                      ((RKG_VID_VALID_VEPU580_ADDR_OSD_LAST - RKG_VID_VALID_VEPU580_ADDR_OSD_FIRST) / 4u + 1u) ==
                      RKG_VID_VALID_VEPU580_ADDRESS_COUNT, "unit 3 address table has 24 base and 8 osd registers");

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVepu580Writable) / sizeof(RkgVidValidVepu580Writable[0]) ==
                      RKG_VID_VALID_VEPU580_WRITABLE_SEGS, "unit 3 writable table has 29 segments");

// HEVC（格式号 0x101）的可写表：同一口径从 MPP 的 HEVC 段结构算（hevc_vepu580_control_cfg、hevc_vepu580_base、
//   Vepu580RcKlut、hevc_vepu580_wgt、vepu580_rdo_cfg、vepu580_osd_cfg），偏移共 1419 个，31 段；1419 少于 2048 条的
//   条目上限。与 H.264 一张的差别只有三处：HEVC 把 0x1710～0x1718（H.264 的 8×8 帧内代价阈值）与 0x1734～0x175C
//   （H.264 的 ATR 阈值与权重）写成保留，参数段里少 10 个偏移；HEVC 另有两个具名段 0x1B00～0x1B84（帧内预分析的分类表
//   pre_intra_cla）与 0x1C00～0x1CD4（帧内 Sobel 代价的阈值与逐 QP 权重 intra_*_sobel_*），多 88 个偏移。
//   寄存器与来源见 docs\video\encode\hevc-regs\reference.md（参数集与调优的包交回后补全）
#define RKG_VID_VALID_VEPU580_H265_WRITABLE_COUNT 1419u
#define RKG_VID_VALID_VEPU580_H265_WRITABLE_SEGS  31u

static const RKG_VID_VALID_SEG RkgVidValidVepu580H265Writable[RKG_VID_VALID_VEPU580_H265_WRITABLE_SEGS] = {
  { 0x0030u, 0x005Cu },   //  1 控制：总线映射、看门狗、QoS、空闲与功能使能、RDO 门控、核号
  { 0x0280u, 0x02DCu },   //  2 基础：输入、重建写、参考读、码流、滤波、ROI、错误缓冲地址
  { 0x0300u, 0x0300u },   //  3 基础：语法、QP、当前帧作参考
  { 0x0310u, 0x0338u },   //  4 基础：尺寸、填充、输入格式、颜色转换、图片偏移与行距
  { 0x0350u, 0x0358u },   //  5 基础：码率开关、QP 范围、块的目标位数
  { 0x0360u, 0x0368u },   //  6 基础：片切分
  { 0x0370u, 0x0370u },   //  7 基础：运动搜索范围
  { 0x0374u, 0x0378u },   //  8 基础：运动搜索配置与缓存
  { 0x0380u, 0x0380u },   //  9 基础：全局运动矢量
  { 0x0390u, 0x0390u },   // 10 基础：ROI 使能
  { 0x03A0u, 0x03A4u },   // 11 基础：RDO 配置与帧内代价
  { 0x03B0u, 0x03DCu },   // 12 基础：NAL、SPS、PPS、片头与参考标记（synt_nal/sps/pps/sli/refm）
  { 0x03F0u, 0x03F4u },   // 13 基础：片配置与片位置
  { 0x1000u, 0x1028u },   // 14 码率：QP 调整与阈值
  { 0x1030u, 0x1060u },   // 15 码率：ROI 的 QP 阈值、AQ 阈值与步进
  { 0x1070u, 0x1074u },   // 16 码率：模式判决的 SAD 与 MADI 阈值
  { 0x1080u, 0x10E0u },   // 17 码率：色度 KLUT 偏移与权重
  { 0x1700u, 0x170Cu },   // 18 参数：帧内代价阈值（0x1710～0x1718 是 H.264 的 8×8 阈值，HEVC 写成保留）
  { 0x171Cu, 0x1728u },   // 19 参数：帧内代价权重
  { 0x1730u, 0x1730u },   // 20 参数：量化偏置
  { 0x1760u, 0x177Cu },   // 21 参数：运动搜索的 SQI 阈值与权重（0x1734～0x175C 是 H.264 的 ATR 段，HEVC 写成保留）
  { 0x1800u, 0x18CCu },   // 22 参数：帧内预测的逐 QP 权重
  { 0x1900u, 0x19CCu },   // 23 参数：RDO 的逐 QP 权重
  { 0x1B00u, 0x1B84u },   // 24 参数：帧内预分析的分类表 pre_intra_cla（HEVC 特有，H.264 是保留）
  { 0x1C00u, 0x1CD4u },   // 25 参数：帧内 Sobel 代价的阈值与逐 QP 权重 intra_*_sobel_*（HEVC 特有，H.264 是保留）
  { 0x2000u, 0x21E4u },   // 26 RDO：模式判决的阈值与代价
  { 0x2200u, 0x2C98u },   // 27 缩放：缩放矩阵、量化与反量化表
  { 0x3000u, 0x3008u },   // 28 OSD：反色与配置
  { 0x3010u, 0x304Cu },   // 29 OSD：八个区域的位置
  { 0x3050u, 0x306Cu },   // 30 OSD：八个区域的地址
  { 0x3080u, 0x347Cu },   // 31 OSD：256 色调色板
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVepu580H265Writable) / sizeof(RkgVidValidVepu580H265Writable[0]) ==
                      RKG_VID_VALID_VEPU580_H265_WRITABLE_SEGS, "unit 3 HEVC writable table has 31 segments");

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVepu580Address) / sizeof(RkgVidValidVepu580Address[0]) ==
                      RKG_VID_VALID_VEPU580_ADDR_SEGS, "unit 3 address table has 2 segments");

// ---- 单元 4（VDPU121，MPEG-1/2、MPEG-4、H.263、VP8 解码） ---------------------------------------------------------
// 范围是解码段的寄存器 50～158（0x0C8～0x278，109 个）：0x000～0x0C4 是同一窗口里后处理器的寄存器，用户态与内核都不写，
//   按范围拒绝。范围内除两个内核自管的寄存器外全部可写（107 个）：0x0DC（寄存器 55，中断与状态，ISR 读、清源时写）与
//   0x0E8（寄存器 58，软复位，作业前由内核写）。用户态每帧把 107 个寄存器全部写出（未用到的写 0），不依赖上一帧的值
#define RKG_VID_VALID_VDPU121_REG_FIRST      0x0C8u
#define RKG_VID_VALID_VDPU121_REG_LAST       0x278u
#define RKG_VID_VALID_VDPU121_REG_INTERRUPT  0x0DCu
#define RKG_VID_VALID_VDPU121_REG_SOFT_RESET 0x0E8u
#define RKG_VID_VALID_VDPU121_WRITABLE_COUNT 107u

// 寄存器 53（0x0D4）的 [3:0] 是 dec_mode，硬件按它选解码格式：写表里这一条必须存在，且低 4 位等于头里格式号的低 4 位
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:40-41]（两处都只取低 4 位）
#define RKG_VID_VALID_VDPU121_REG_DEC_MODE   0x0D4u
#define RKG_VID_VALID_FIELD_DEC_MODE         "entry.dec_mode"

// 地址表按格式取（整字地址寄存器，寄存器号 × 4，按偏移升序）：
//   MPEG 系（MPEG-1/2、MPEG-4、H.263）8 个：量化表 61、MPEG-4 直接模式运动矢量 62、输出 63、码流 64、参考 131、134、135、148；
//   VP8 15 个：概率表 61、输出 63、DCT 分区 0 64、上一帧 131、黄金帧 136、替代帧 137、DCT 分区 1～5 与控制分区续读处
//   140～145、DCT 分区 6、7 146～147、分段图 149。136、137 的 bit0 是符号偏置、149 的 bit0、bit1 是分段使能与更新：
//   这几位跟着地址写进同一个字，校验按整字的值判范围（页对齐的地址加这几位仍落在同一页里）
#define RKG_VID_VALID_VDPU121_ADDR_MPEG_COUNT 8u
#define RKG_VID_VALID_VDPU121_ADDR_VP8_COUNT  15u

static const uint16_t RkgVidValidVdpu121AddrMpeg[RKG_VID_VALID_VDPU121_ADDR_MPEG_COUNT] = {
  0x0F4, 0x0F8, 0x0FC, 0x100, 0x20C, 0x218, 0x21C, 0x250,
};

static const uint16_t RkgVidValidVdpu121AddrVp8[RKG_VID_VALID_VDPU121_ADDR_VP8_COUNT] = {
  0x0F4, 0x0FC, 0x100, 0x20C, 0x220, 0x224, 0x230, 0x234,
  0x238, 0x23C, 0x240, 0x244, 0x248, 0x24C, 0x254,
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVdpu121AddrMpeg) / sizeof(RkgVidValidVdpu121AddrMpeg[0]) ==
                      RKG_VID_VALID_VDPU121_ADDR_MPEG_COUNT, "unit 4 MPEG address table has 8 offsets");
RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVdpu121AddrVp8) / sizeof(RkgVidValidVdpu121AddrVp8[0]) ==
                      RKG_VID_VALID_VDPU121_ADDR_VP8_COUNT, "unit 4 VP8 address table has 15 offsets");
RKGPU_W_STATIC_ASSERT((RKG_VID_VALID_VDPU121_REG_LAST - RKG_VID_VALID_VDPU121_REG_FIRST) / 4u + 1u - 2u ==
                      RKG_VID_VALID_VDPU121_WRITABLE_COUNT, "unit 4: 109 registers in range, 107 writable");

// ---- 单元 5（rkjpegd，JPEG 解码） ---------------------------------------------------------------------------------
// 范围是寄存器 1～17（0x004～0x044，17 个），全部可写：寄存器 1 是启动寄存器，用户态写使能与图像位、启动位写 0，内核在
//   最后一笔按掩码取用户位再置启动位。范围外按范围拒绝：0x000（产品号，只读）、0x048（低延迟状态，只读）、0x04C～0x074
//   （用途未查到，MPP 只写 0）、0x078～0x07C（性能统计控制）、0x080 以上（只读的状态与统计）
#define RKG_VID_VALID_RKJPEGD_REG_FIRST      0x004u
#define RKG_VID_VALID_RKJPEGD_REG_LAST       0x044u
#define RKG_VID_VALID_RKJPEGD_WRITABLE_COUNT 17u

// 地址表：量化表 9、霍夫曼 min code 表 10、霍夫曼值表 11、码流 12、输出 13，寄存器号 × 4
#define RKG_VID_VALID_RKJPEGD_ADDRESS_COUNT  5u

static const uint16_t RkgVidValidRkjpegdAddress[RKG_VID_VALID_RKJPEGD_ADDRESS_COUNT] = {
  0x024, 0x028, 0x02C, 0x030, 0x034,
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidRkjpegdAddress) / sizeof(RkgVidValidRkjpegdAddress[0]) ==
                      RKG_VID_VALID_RKJPEGD_ADDRESS_COUNT, "unit 5 address table has 5 offsets");
RKGPU_W_STATIC_ASSERT((RKG_VID_VALID_RKJPEGD_REG_LAST - RKG_VID_VALID_RKJPEGD_REG_FIRST) / 4u + 1u ==
                      RKG_VID_VALID_RKJPEGD_WRITABLE_COUNT, "unit 5: 17 registers in range, all writable");

// ---- 单元 6（VEPU121，JPEG 编码） ----------------------------------------------------------------------------------
// 每帧写全部 184 个寄存器（0x000～0x2DC），范围内没有内核自管的偏移：启动 0x19C 由内核按掩码取用户位，0x1B4 的
//   中断控制由整表核对限定。0xC10 清缓存与 +0x800 的 IOMMU 都在范围之外，用户写不到
#define RKG_VID_VALID_VEPU121_REG_FIRST       0x000u
#define RKG_VID_VALID_VEPU121_REG_LAST        0x2DCu
#define RKG_VID_VALID_VEPU121_WRITABLE_COUNT  184u
#define RKG_VID_VALID_VEPU121_REG_ENC_FORMAT  0x19Cu
#define RKG_VID_VALID_VEPU121_REG_DATA_ENDIAN 0x1A4u
#define RKG_VID_VALID_VEPU121_REG_RST_CTRL    0x1ACu
#define RKG_VID_VALID_VEPU121_REG_INT_CTRL    0x1B4u
#define RKG_VID_VALID_FIELD_ENC_FORMAT        "entry.enc_format"
#define RKG_VID_VALID_FIELD_MB_SIZE           "entry.mb_size"
#define RKG_VID_VALID_FIELD_DATA_ENDIAN       "entry.data_endian.test"
#define RKG_VID_VALID_FIELD_INT_CTRL          "entry.int_ctrl"
#define RKG_VID_VALID_FIELD_RST_CTRL          "entry.rst_ctrl"

// 厂商 JPEG 模式的 trans_tbl_default，寄存器号 48、49、50、56、57、63、64、77、78、81 乘 4
#define RKG_VID_VALID_VEPU121_ADDRESS_COUNT   10u
static const uint16_t RkgVidValidVepu121Address[RKG_VID_VALID_VEPU121_ADDRESS_COUNT] = {
  0x0C0, 0x0C4, 0x0C8, 0x0E0, 0x0E4, 0x0FC, 0x100, 0x134, 0x138, 0x144,
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidVepu121Address) / sizeof(RkgVidValidVepu121Address[0]) ==
                      RKG_VID_VALID_VEPU121_ADDRESS_COUNT, "unit 6 address table has 10 offsets");
RKGPU_W_STATIC_ASSERT((RKG_VID_VALID_VEPU121_REG_LAST - RKG_VID_VALID_VEPU121_REG_FIRST) / 4u + 1u ==
                      RKG_VID_VALID_VEPU121_WRITABLE_COUNT, "unit 6: 184 registers in range, all writable");

// ---- 单元 7（RGA3，两核二维加速） ----------------------------------------------------------------------------------
// 每作业写满命令段的 48 个寄存器（0x100～0x1BC），范围内没有内核自管的偏移：系统段 0x000～0x04C（模式与启动位、
//   版本号、中断四个寄存器）与 +0xF00 的 IOMMU 都在范围之外，用户写不到 [参考:
//   ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h]
//   0x1BC 是命令段最后一个 4 字节偏移，厂商的寄存器表与写循环只用到 0x0B8（= 0x1B8）为止，没有定义它：整表核对只收 0
#define RKG_VID_VALID_RGA3_REG_FIRST       0x100u
#define RKG_VID_VALID_RGA3_REG_LAST        0x1BCu
#define RKG_VID_VALID_RGA3_WRITABLE_COUNT  48u
#define RKG_VID_VALID_RGA3_REG_RESERVED    0x1BCu
#define RKG_VID_VALID_FIELD_CMD_REGS       "entry.cmd_regs"
#define RKG_VID_VALID_FIELD_RESERVED_1BC   "entry.reserved_1bc"

// 地址表：win0 的 Y、U、V 基址、win1 的三条与写出的三条，寄存器名与主线、厂商的头同名。0x120（WIN0_FBC_OFF）是
//   相对基址的偏移而不是地址，按普通值处理 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.h]
#define RKG_VID_VALID_RGA3_ADDRESS_COUNT 9u
static const uint16_t RkgVidValidRga3Address[RKG_VID_VALID_RGA3_ADDRESS_COUNT] = {
  0x110, 0x114, 0x118, 0x150, 0x154, 0x158, 0x1B0, 0x1B4, 0x1B8,
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidRga3Address) / sizeof(RkgVidValidRga3Address[0]) ==
                      RKG_VID_VALID_RGA3_ADDRESS_COUNT, "unit 7 address table has 9 offsets");
RKGPU_W_STATIC_ASSERT((RKG_VID_VALID_RGA3_REG_LAST - RKG_VID_VALID_RGA3_REG_FIRST) / 4u + 1u ==
                      RKG_VID_VALID_RGA3_WRITABLE_COUNT, "unit 7: 48 registers in range, all writable");

// ---- 单元 8（IEP2，去隔行） ----------------------------------------------------------------------------------------
// 范围 0x004～0x17C：0x000 帧启动与 0x008 工作模式在内核手里，小于 0x004 的偏移写不到；0x180 以上是保留区与只读的
//   性能计数（0x600 起），按范围拒绝。可写集合是 60 个配置寄存器，分成 10 段（0x004 的复位与保护位寄存器、源与目的
//   行距与尺寸、18 个地址、检测与 OSD、运动估计、去隔行表）。0x010 门控、0x020～0x02C 的四个中断寄存器、0x050～0x05C
//   的超时与调试计数都在范围内的空档里，不写进可写表即按"不在可写表里"拒绝 [参考:
//   ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h]
#define RKG_VID_VALID_IEP2_REG_FIRST       0x004u
#define RKG_VID_VALID_IEP2_REG_LAST        0x17Cu
#define RKG_VID_VALID_IEP2_WRITABLE_SEGS   10u
#define RKG_VID_VALID_IEP2_WRITABLE_COUNT  60u
#define RKG_VID_VALID_IEP2_REG_CONFIG0     0x004u
// 0x004 的 bit19～22 是复位与保护位（厂商名 RST_PROTECT_EN、HANDSAVE_P、ACLK_SRESET_P、CCLK_SRESET_P）：内核在
//   作业之间复位单元时写这些位，用户值里出现任何一个都拒绝，否则一个作业就能把整个单元复位或关闭保护
#define RKG_VID_VALID_IEP2_CONFIG0_RESET   0x00780000u
#define RKG_VID_VALID_FIELD_CFG_REGS       "entry.cfg_regs"
#define RKG_VID_VALID_FIELD_CONFIG0_RESET  "entry.config0_reset"

static const RKG_VID_VALID_SEG RkgVidValidIep2Writable[RKG_VID_VALID_IEP2_WRITABLE_SEGS] = {
  { 0x004u, 0x004u },   // IEP_CONFIG0：输出与输入的格式、分量次序、调试数据使能
  { 0x030u, 0x038u },   // 源与目的的行距、源画面的尺寸
  { 0x040u, 0x040u },   // DIL_CONFIG0：去隔行模式与各路检测的使能
  { 0x060u, 0x08Cu },   // 三帧源的 Y、UV、V（各三组）与运动检测、运动向量、ROI 的地址
  { 0x0B0u, 0x0C4u },   // 两场输出的 Y、C 与运动检测、运动向量的目的地址
  { 0x0E0u, 0x0E4u },   // 运动检测与场序检测的阈值
  { 0x0F0u, 0x0FCu },   // OSD 的区数与阈值、每区的门限
  { 0x100u, 0x11Cu },   // OSD 的八个区
  { 0x120u, 0x138u },   // 运动估计与运动向量表、边界消除与帧合并
  { 0x140u, 0x17Cu },   // 去隔行的 16 个运动表寄存器
};

// 地址表：三帧源的 Y、UV、V 与运动检测、运动向量、ROI 的源地址，两场输出的 Y、C 与运动检测、运动向量的目的地址。
//   18 个都是 GPU 虚拟地址 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h]
#define RKG_VID_VALID_IEP2_ADDRESS_COUNT 18u
static const uint16_t RkgVidValidIep2Address[RKG_VID_VALID_IEP2_ADDRESS_COUNT] = {
  0x060, 0x064, 0x068, 0x06C, 0x070, 0x074, 0x078, 0x07C, 0x080, 0x084, 0x088, 0x08C,
  0x0B0, 0x0B4, 0x0B8, 0x0BC, 0x0C0, 0x0C4,
};

RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidIep2Writable) / sizeof(RkgVidValidIep2Writable[0]) ==
                      RKG_VID_VALID_IEP2_WRITABLE_SEGS, "unit 8 writable table has 10 segments");
RKGPU_W_STATIC_ASSERT(sizeof(RkgVidValidIep2Address) / sizeof(RkgVidValidIep2Address[0]) ==
                      RKG_VID_VALID_IEP2_ADDRESS_COUNT, "unit 8 address table has 18 offsets");

// ---- 一条提交的核对结果 -------------------------------------------------------------------------------------------

// 出参。Value 是日志里写出的取值：头的原因填头的字段（magic / 版本 / 单元号 / 格式号 / 条目数 / 头的 Flags），
//   RKG_VID_REJ_FLAGS 填条目的 Flags，地址的两项填地址，其余条目原因填条目的 Value；按单元的条目核对（EntryCheck）
//   要求的条目缺失时填 0xFFFFFFFF。Field 是按单元的条目核对拒绝时的字段名（静态字符串，拒绝行原样写出），其余原因
//   为 NULL。本结构只是纯函数的出参，不进任何跨进程或持久的结构，因此可以带指针
typedef struct _RKG_VID_VALID_RES {
  uint32_t    Code;      // RKG_VID_VALID_OK 或 RKG_VID_REJ_*（与返回值相同）
  uint32_t    Entry;     // 出错的条目下标；原因在头上、或要求的条目缺失时为 RKG_VID_VALID_NO_ENTRY
  uint32_t    Entry2;    // RKG_VID_REJ_DUP：同一寄存器第二次出现的下标；其它原因时为 RKG_VID_VALID_NO_ENTRY
  uint32_t    Reg;       // 出错的寄存器号；原因在头上时为 0
  uint32_t    Value;     // 出错的取值（见上）
  uint32_t    Kind;      // RKG_VID_REJ_KERNEL 的种类 RKG_VID_KNOWN_*；其它原因为 0
  const char *Field;     // 按单元的条目核对拒绝时的字段名（例如 "entry.dec_mode"）；其它原因为 NULL
} RKG_VID_VALID_RES;

// 记下第一个不通过的条目并返回原因码（Field 不动：只有按单元的条目核对另填它）
static __inline uint32_t
RkgVidValidFail (RKG_VID_VALID_RES *R, uint32_t Code, uint32_t Entry, uint32_t Reg, uint32_t Value)
{
  R->Code = Code;
  R->Entry = Entry;
  R->Reg = Reg;
  R->Value = Value;
  return Code;
}

// ---- 按单元的描述 -------------------------------------------------------------------------------------------------
// 一条提交的逐条核对只有一份（RkgVidValidSubmit），按单元不同的部分都在这张描述里：范围、条目上限、收哪些格式、
//   可写判定与地址判定。可写与地址两项是回调，都带格式号（可写集合与地址表一样随格式变：单元 3 的 H.264 与 HEVC
//   各有一张可写表，单元 1、2 的回调忽略格式号）：单元 1、3 的表是段表，单元 2 的是偏移表；地址表按格式选（单元 1 的
//   H.264、HEVC 与 VP9 各有地址表，单元 4 的 MPEG 系与 VP8 各有地址表）。整张写表的性质（例如单元 4 的 0x0D4 与格式号
//   一致、单元 7 与 8 的整表）不是单条的可写性，放在可选的 EntryCheck 里，在逐条的可写判定之后调用；逐条可写之后的
//   整表齐备（单元 1～6：必需的可写寄存器都在）放在可选的 FullCheck 里，在整条提交的最后调用。拒绝行里随单元变化的
//   说法也放在这里，内核按它写行，不再按单元号分支
typedef struct _RKG_VID_VALID_UNIT {
  uint32_t     Unit;         // RKG_VID_SUB_UNIT_*
  uint32_t     RegFirst;     // 范围的下界（含）
  uint32_t     RegLast;      // 范围的上界（含）；单元 3 没有范围，取 0xFFFF
  uint32_t     MaxEntries;   // 条目上限（RKG_VID_SUB_MAX_ENTRIES、RKG_VID_SUB_MAX_ENTRIES_VEPU580 或
                             //   RKG_VID_SUB_MAX_ENTRIES_VEPU121）
  uint32_t   (*FormatOk)(uint32_t Format);                          // 1 = 本单元收这个格式号
  uint32_t   (*Writable)(uint32_t Format, uint32_t Reg, uint32_t *Kind);   // 1 = Reg 在这个格式的可写表里；
                                                                          //   0 = 不可写，Kind 填 RKG_VID_KNOWN_*
  uint32_t   (*Address)(uint32_t Format, uint32_t Reg);             // 1 = Reg 在这个格式的地址表里
  const char  *FormatText;   // 格式号拒绝行里 "format <值>" 之后的说明
  const char  *RangeText;    // 范围拒绝行里 "reg <值>" 之后的说明
  // 按单元的整表核对（可为 NULL = 没有）：1 = 通过；0 = 不通过，R 的 Code、Entry、Reg、Value、Field 由它填
  uint32_t   (*EntryCheck)(uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R);
  // 第 8 步的整表齐备（可为 NULL = 不做）：1 = 通过；0 = 不通过，R 的 Code、Entry、Reg、Value、Field 由它填。
  //   单元 1～6 各有一个（必需集合见各自的 RkgVidValidFull*），单元 7、8 为 NULL——它们的整表核对在 EntryCheck 里
  uint32_t   (*FullCheck)(uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R);
} RKG_VID_VALID_UNIT;

static __inline uint32_t
RkgVidValidFmtVdpu381 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_HEVC || Format == RKG_VID_SUB_FMT_H264 || Format == RKG_VID_SUB_FMT_VP9) ? 1u : 0u;
}

static __inline uint32_t
RkgVidValidFmtVdpu981 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_AV1) ? 1u : 0u;
}

static __inline uint32_t
RkgVidValidFmtVepu580 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_H264E || Format == RKG_VID_SUB_FMT_H265E) ? 1u : 0u;
}

// 单元 1 的可写判定：不在可写表里时，有名字的内核自管寄存器报它的种类，其余报 not-writable。可写集合与格式无关，
//   格式号忽略
static __inline uint32_t
RkgVidValidWrVdpu381 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  (void)Format;
  if (RkgVidValidSegHas(RkgVidValidVdpu381Writable, RKG_VID_VALID_VDPU381_WRITABLE_SEGS, Reg) != 0u) {
    return 1u;
  }
  if (RkgVidValidKnownKind(Reg, Kind) == 0u && Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

static __inline uint32_t
RkgVidValidWrVdpu981 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  (void)Format;
  if (RkgVidValidTableHas(RkgVidValidVdpu981Writable, RKG_VID_VALID_VDPU981_WRITABLE_COUNT, Reg) != 0u) {
    return 1u;
  }
  if (Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

// 单元 3 的可写判定按格式选表：0x101 选 HEVC 一张，其余选 H.264 一张（格式号已在校验第 1 步核过，只会出现这两个值）
static __inline uint32_t
RkgVidValidWrVepu580 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  if (Format == RKG_VID_SUB_FMT_H265E) {
    if (RkgVidValidSegHas(RkgVidValidVepu580H265Writable, RKG_VID_VALID_VEPU580_H265_WRITABLE_SEGS, Reg) != 0u) {
      return 1u;
    }
  } else {
    if (RkgVidValidSegHas(RkgVidValidVepu580Writable, RKG_VID_VALID_VEPU580_WRITABLE_SEGS, Reg) != 0u) {
      return 1u;
    }
  }
  if (Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

// 单元 1 的地址判定：VP9 用 trans_tbl_vp9d，H.264 与 HEVC 用 trans_tbl_h264d（两张厂商表逐项相同）
static __inline uint32_t
RkgVidValidAddrVdpu381 (uint32_t Format, uint32_t Reg)
{
  if (Format == RKG_VID_SUB_FMT_VP9) {
    return RkgVidValidTableHas(RkgVidValidVdpu381AddrVp9, RKG_VID_VALID_VDPU381_ADDR_VP9_COUNT, Reg);
  }
  return RkgVidValidTableHas(RkgVidValidVdpu381AddrH264, RKG_VID_VALID_VDPU381_ADDR_H264_COUNT, Reg);
}

static __inline uint32_t
RkgVidValidAddrVdpu981 (uint32_t Format, uint32_t Reg)
{
  (void)Format;
  return RkgVidValidTableHas(RkgVidValidVdpu981Address, RKG_VID_VALID_VDPU981_ADDRESS_COUNT, Reg);
}

static __inline uint32_t
RkgVidValidAddrVepu580 (uint32_t Format, uint32_t Reg)
{
  (void)Format;
  return RkgVidValidSegHas(RkgVidValidVepu580Address, RKG_VID_VALID_VEPU580_ADDR_SEGS, Reg);
}

static __inline uint32_t
RkgVidValidFmtVdpu121 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_MPEG4 || Format == RKG_VID_SUB_FMT_H263 || Format == RKG_VID_SUB_FMT_MPEG2 ||
          Format == RKG_VID_SUB_FMT_MPEG1 || Format == RKG_VID_SUB_FMT_VP8) ? 1u : 0u;
}

static __inline uint32_t
RkgVidValidFmtRkjpegd (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_JPEG) ? 1u : 0u;
}

static __inline uint32_t
RkgVidValidFmtVepu121 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_JPEGE) ? 1u : 0u;
}

// 单元 4 的可写判定：范围内除 0x0DC（中断）、0x0E8（软复位）外全部可写；可写集合与格式无关，格式号忽略
static __inline uint32_t
RkgVidValidWrVdpu121 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  uint32_t K = RKG_VID_KNOWN_NOT_WRITABLE;

  (void)Format;
  if (Reg == RKG_VID_VALID_VDPU121_REG_INTERRUPT) {
    K = RKG_VID_KNOWN_INTERRUPT;
  } else if (Reg == RKG_VID_VALID_VDPU121_REG_SOFT_RESET) {
    K = RKG_VID_KNOWN_SOFT_RESET;
  } else if (Reg >= RKG_VID_VALID_VDPU121_REG_FIRST && Reg <= RKG_VID_VALID_VDPU121_REG_LAST) {
    return 1u;
  }
  if (Kind != NULL) {
    *Kind = K;
  }
  return 0u;
}

// 单元 5 的可写判定：范围内全部可写，格式号忽略
static __inline uint32_t
RkgVidValidWrRkjpegd (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  (void)Format;
  if (Reg >= RKG_VID_VALID_RKJPEGD_REG_FIRST && Reg <= RKG_VID_VALID_RKJPEGD_REG_LAST) {
    return 1u;
  }
  if (Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

// 单元 6 的可写判定：范围内全部可写，格式号忽略；越界已由第 3 步拒绝
static __inline uint32_t
RkgVidValidWrVepu121 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  (void)Format;
  if (Reg <= RKG_VID_VALID_VEPU121_REG_LAST) {
    return 1u;
  }
  if (Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

// 单元 4 的地址判定：VP8 用 VP8 一张，MPEG 系（0x201、0x202、0x205、0x206）用 MPEG 一张
static __inline uint32_t
RkgVidValidAddrVdpu121 (uint32_t Format, uint32_t Reg)
{
  if (Format == RKG_VID_SUB_FMT_VP8) {
    return RkgVidValidTableHas(RkgVidValidVdpu121AddrVp8, RKG_VID_VALID_VDPU121_ADDR_VP8_COUNT, Reg);
  }
  return RkgVidValidTableHas(RkgVidValidVdpu121AddrMpeg, RKG_VID_VALID_VDPU121_ADDR_MPEG_COUNT, Reg);
}

static __inline uint32_t
RkgVidValidAddrRkjpegd (uint32_t Format, uint32_t Reg)
{
  (void)Format;
  return RkgVidValidTableHas(RkgVidValidRkjpegdAddress, RKG_VID_VALID_RKJPEGD_ADDRESS_COUNT, Reg);
}

static __inline uint32_t
RkgVidValidAddrVepu121 (uint32_t Format, uint32_t Reg)
{
  (void)Format;
  return RkgVidValidTableHas(RkgVidValidVepu121Address, RKG_VID_VALID_VEPU121_ADDRESS_COUNT, Reg);
}

// 单元 4 的整表核对：0x0D4（dec_mode）的条目必须存在，且 [3:0] 等于格式号的低 4 位。硬件只按 0x0D4 选解码格式，头里的
//   格式号又决定地址表：两者不一致时，校验按一种格式的地址表放行的地址，会被硬件按另一种格式的寄存器含义使用。
//   缺这一条时 Entry 填 RKG_VID_VALID_NO_ENTRY、Value 填 0xFFFFFFFF；不一致时填这一条的下标与原值
static __inline uint32_t
RkgVidValidEntryVdpu121 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if ((uint32_t)Ent[I].Reg != RKG_VID_VALID_VDPU121_REG_DEC_MODE) {
      continue;
    }
    if ((Ent[I].Value & 0xFu) == (Format & 0xFu)) {
      return 1u;
    }
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, I, RKG_VID_VALID_VDPU121_REG_DEC_MODE, Ent[I].Value);
    R->Field = RKG_VID_VALID_FIELD_DEC_MODE;
    return 0u;
  }
  (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, RKG_VID_VALID_VDPU121_REG_DEC_MODE, 0xFFFFFFFFu);
  R->Field = RKG_VID_VALID_FIELD_DEC_MODE;
  return 0u;
}

// 单元 6 的整表核对：四个控制条目都必须存在。依次核格式与宏块尺寸、数据交换测试位、中断控制、分段复位控制，
//   只报第一条不符；缺条目与单元 4 一样用 NO_ENTRY 与 0xFFFFFFFF。中断超时使能不能关，片完成使能必须与段末 RST
//   一致，否则完成判定会把段中途的片中断当成作业结束
static __inline uint32_t
RkgVidValidEntryVepu121 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  uint32_t I;
  uint32_t EncIx = RKG_VID_VALID_NO_ENTRY;
  uint32_t EndianIx = RKG_VID_VALID_NO_ENTRY;
  uint32_t RstIx = RKG_VID_VALID_NO_ENTRY;
  uint32_t IntIx = RKG_VID_VALID_NO_ENTRY;
  uint32_t Enc = 0xFFFFFFFFu;
  uint32_t Endian = 0xFFFFFFFFu;
  uint32_t Rst = 0xFFFFFFFFu;
  uint32_t Int = 0xFFFFFFFFu;

  (void)Format;
  for (I = 0u; I < Count; I++) {
    switch ((uint32_t)Ent[I].Reg) {
    case RKG_VID_VALID_VEPU121_REG_ENC_FORMAT:
      EncIx = I;
      Enc = Ent[I].Value;
      break;
    case RKG_VID_VALID_VEPU121_REG_DATA_ENDIAN:
      EndianIx = I;
      Endian = Ent[I].Value;
      break;
    case RKG_VID_VALID_VEPU121_REG_RST_CTRL:
      RstIx = I;
      Rst = Ent[I].Value;
      break;
    case RKG_VID_VALID_VEPU121_REG_INT_CTRL:
      IntIx = I;
      Int = Ent[I].Value;
      break;
    default:
      break;
    }
  }
  if (EncIx == RKG_VID_VALID_NO_ENTRY || ((Enc >> 4) & 3u) != 2u) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, EncIx, RKG_VID_VALID_VEPU121_REG_ENC_FORMAT, Enc);
    R->Field = RKG_VID_VALID_FIELD_ENC_FORMAT;
    return 0u;
  }
  if (((Enc >> 8) & 0x1FFu) == 0u || ((Enc >> 20) & 0x1FFu) == 0u) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, EncIx, RKG_VID_VALID_VEPU121_REG_ENC_FORMAT, Enc);
    R->Field = RKG_VID_VALID_FIELD_MB_SIZE;
    return 0u;
  }
  if (EndianIx == RKG_VID_VALID_NO_ENTRY || (Endian & 0x03FFFFFFu) != 0u) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, EndianIx, RKG_VID_VALID_VEPU121_REG_DATA_ENDIAN, Endian);
    R->Field = RKG_VID_VALID_FIELD_DATA_ENDIAN;
    return 0u;
  }
  if (IntIx == RKG_VID_VALID_NO_ENTRY || (Int & ~0x00011400u) != 0u || (Int & 0x00000400u) == 0u) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, IntIx, RKG_VID_VALID_VEPU121_REG_INT_CTRL, Int);
    R->Field = RKG_VID_VALID_FIELD_INT_CTRL;
    return 0u;
  }
  if (RstIx == RKG_VID_VALID_NO_ENTRY || (Rst & 0x00FF0000u) != 0u ||
      ((Int >> 16) & 1u) != ((Rst >> 24) & 1u)) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RstIx, RKG_VID_VALID_VEPU121_REG_RST_CTRL, Rst);
    R->Field = RKG_VID_VALID_FIELD_RST_CTRL;
    return 0u;
  }
  return 1u;
}

// 单元 7 的格式号：只收 0x500
static __inline uint32_t
RkgVidValidFmtRga3 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_RGA3) ? 1u : 0u;
}

// 单元 7 的可写判定：范围内全部可写，格式号忽略；越界已由第 3 步拒绝
static __inline uint32_t
RkgVidValidWrRga3 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  (void)Format;
  if (Reg >= RKG_VID_VALID_RGA3_REG_FIRST && Reg <= RKG_VID_VALID_RGA3_REG_LAST) {
    return 1u;
  }
  if (Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

static __inline uint32_t
RkgVidValidAddrRga3 (uint32_t Format, uint32_t Reg)
{
  (void)Format;
  return RkgVidValidTableHas(RkgVidValidRga3Address, RKG_VID_VALID_RGA3_ADDRESS_COUNT, Reg);
}

// 单元 7 的整表核对：命令段 48 个寄存器必须每个都出现（按偏移升序找第一个缺的），且 0x1BC 的值为 0。
//   寄存器在作业之间保持上一次的值，少写一个就继承上一个作业（可能是别的进程）的配置，例如 win1 的使能位留着、
//   按旧地址读；厂商的从模式每作业逐个写满 48 个，整表写入与它一致。0x1BC 没有定义，厂商不写它，只收 0 不影响合法写表
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2184-2185]
static __inline uint32_t
RkgVidValidEntryRga3 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  uint32_t Off;
  uint32_t I;
  uint32_t Found;
  uint32_t RsvIx = RKG_VID_VALID_NO_ENTRY;
  uint32_t Rsv = 0xFFFFFFFFu;

  (void)Format;
  for (Off = RKG_VID_VALID_RGA3_REG_FIRST; Off <= RKG_VID_VALID_RGA3_REG_LAST; Off += 4u) {
    Found = 0u;
    for (I = 0u; I < Count; I++) {
      if ((uint32_t)Ent[I].Reg == Off) {
        Found = 1u;
        if (Off == RKG_VID_VALID_RGA3_REG_RESERVED) {
          RsvIx = I;
          Rsv = Ent[I].Value;
        }
      }
    }
    if (Found == 0u) {
      (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, Off, 0xFFFFFFFFu);
      R->Field = RKG_VID_VALID_FIELD_CMD_REGS;
      return 0u;
    }
  }
  if (Rsv != 0u) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RsvIx, RKG_VID_VALID_RGA3_REG_RESERVED, Rsv);
    R->Field = RKG_VID_VALID_FIELD_RESERVED_1BC;
    return 0u;
  }
  return 1u;
}

// 单元 8 的格式号：只收 0x600
static __inline uint32_t
RkgVidValidFmtIep2 (uint32_t Format)
{
  return (Format == RKG_VID_SUB_FMT_IEP2) ? 1u : 0u;
}

// 单元 8 的可写判定：只认可写表里的 60 个配置寄存器，格式号忽略。0x004 在表里，它的复位与保护位由整表核对单独核
static __inline uint32_t
RkgVidValidWrIep2 (uint32_t Format, uint32_t Reg, uint32_t *Kind)
{
  (void)Format;
  if (RkgVidValidSegHas(RkgVidValidIep2Writable, RKG_VID_VALID_IEP2_WRITABLE_SEGS, Reg) != 0u) {
    return 1u;
  }
  if (Kind != NULL) {
    *Kind = RKG_VID_KNOWN_NOT_WRITABLE;
  }
  return 0u;
}

static __inline uint32_t
RkgVidValidAddrIep2 (uint32_t Format, uint32_t Reg)
{
  (void)Format;
  return RkgVidValidTableHas(RkgVidValidIep2Address, RKG_VID_VALID_IEP2_ADDRESS_COUNT, Reg);
}

// 单元 8 的整表核对：① 60 个配置寄存器每个都要出现（按偏移升序找第一个缺的）；② 0x004 的 bit19～22 为 0。
//   寄存器在作业之间保持上一次的值，缺一个就继承上一个作业（可能是别的进程）的配置，例如去隔行模式与源尺寸，输出的
//   画面因此不可预测；厂商每作业按结构体逐个写满整张配置表，与整表写入一致。0x004 的复位与保护位由内核在复位时写，
//   用户值里出现时拒绝：一个作业就能复位整个单元，或关闭写保护。
//   两条都按 RKG_VID_REJ_FORMAT 拒绝，字段名分别是 "entry.cfg_regs" 与 "entry.config0_reset"
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h]
static __inline uint32_t
RkgVidValidEntryIep2 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  uint32_t Seg;
  uint32_t Off;
  uint32_t I;
  uint32_t Found;
  uint32_t CfgIx = RKG_VID_VALID_NO_ENTRY;
  uint32_t Cfg = 0xFFFFFFFFu;

  (void)Format;
  for (Seg = 0u; Seg < RKG_VID_VALID_IEP2_WRITABLE_SEGS; Seg++) {
    for (Off = (uint32_t)RkgVidValidIep2Writable[Seg].First; Off <= (uint32_t)RkgVidValidIep2Writable[Seg].Last;
         Off += 4u) {
      Found = 0u;
      for (I = 0u; I < Count; I++) {
        if ((uint32_t)Ent[I].Reg == Off) {
          Found = 1u;
          if (Off == RKG_VID_VALID_IEP2_REG_CONFIG0) {
            CfgIx = I;
            Cfg = Ent[I].Value;
          }
        }
      }
      if (Found == 0u) {
        (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, Off, 0xFFFFFFFFu);
        R->Field = RKG_VID_VALID_FIELD_CFG_REGS;
        return 0u;
      }
    }
  }
  if ((Cfg & RKG_VID_VALID_IEP2_CONFIG0_RESET) != 0u) {
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, CfgIx, RKG_VID_VALID_IEP2_REG_CONFIG0, Cfg);
    R->Field = RKG_VID_VALID_FIELD_CONFIG0_RESET;
    return 0u;
  }
  return 1u;
}

// ---- 第 8 步：整表齐备（单元 1～6） -----------------------------------------------------------------------------
// 单元 1～6 的写表必须含本单元（单元 3 按格式）全部必需的可写寄存器：寄存器在作业之间保持上一次的值，少写一条就继承上一个
//   作业（可能是别的进程）的配置。单元 7、8 的整表核对在各自的 EntryCheck 里（命令段的 48 个、配置表的 60 个），这里不做。
//   必需集合就是本单元（按格式）的可写集合，单元 1 为例外（0x318、0x31C 不算必需，0x2D0 按 0x030 的 bit8 定，见
//   RKG_VID_VALID_VDPU381_FULL_NEED）。
//   第 3～5 步已保证每条在范围内、可写、不重复，因此"必需的都在"等价于"属于必需集合的条目数等于必需集合的条数"：先按
//   条目计数（O(Count)），不通过时再按偏移升序找第一个缺失的偏移（只在拒绝时发生，与第 5 步的重复核对同阶）。
//   出参：Code = RKG_VID_REJ_FORMAT、Entry = RKG_VID_VALID_NO_ENTRY、Reg = 首个缺失的偏移、Value = 0xFFFFFFFF、
//   Field = "entry.full_table"
#define RKG_VID_VALID_FIELD_FULL_TABLE "entry.full_table"

// 写表里有没有 Reg：1 = 有。整表齐备的快速路径不查它，找首个缺失的偏移时才用
static __inline uint32_t
RkgVidValidEntHas (const RKG_VID_REG_ENTRY *Ent, uint32_t Count, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if ((uint32_t)Ent[I].Reg == Reg) {
      return 1u;
    }
  }
  return 0u;
}

// 段表型单元的必需集合：条目里落在段表内的条数等于段表的条数即齐备；不通过时报第一个缺失的偏移
static __inline uint32_t
RkgVidValidFullSeg (const RKG_VID_REG_ENTRY *Ent, uint32_t Count, const RKG_VID_VALID_SEG *Seg, uint32_t SegCount,
                    RKG_VID_VALID_RES *R)
{
  uint32_t Hits = 0u;
  uint32_t S;
  uint32_t Off;
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (RkgVidValidSegHas(Seg, SegCount, (uint32_t)Ent[I].Reg) != 0u) {
      Hits++;
    }
  }
  if (Hits == RkgVidValidSegCount(Seg, SegCount)) {
    return 1u;
  }
  for (S = 0u; S < SegCount; S++) {
    for (Off = (uint32_t)Seg[S].First; Off <= (uint32_t)Seg[S].Last; Off += 4u) {
      if (RkgVidValidEntHas(Ent, Count, Off) != 0u) {
        continue;
      }
      (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, Off, 0xFFFFFFFFu);
      R->Field = RKG_VID_VALID_FIELD_FULL_TABLE;
      return 0u;
    }
  }
  return 0u;                                       // 条数不足时上面必定找到一条缺失，走不到这里
}

// 偏移表型单元（单元 2）的必需集合：与 RkgVidValidFullSeg 同一判定，按偏移表查
static __inline uint32_t
RkgVidValidFullTab (const RKG_VID_REG_ENTRY *Ent, uint32_t Count, const uint16_t *Tab, uint32_t TabCount,
                    RKG_VID_VALID_RES *R)
{
  uint32_t Hits = 0u;
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (RkgVidValidTableHas(Tab, TabCount, (uint32_t)Ent[I].Reg) != 0u) {
      Hits++;
    }
  }
  if (Hits == TabCount) {
    return 1u;
  }
  for (I = 0u; I < TabCount; I++) {
    if (RkgVidValidEntHas(Ent, Count, (uint32_t)Tab[I]) != 0u) {
      continue;
    }
    (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, (uint32_t)Tab[I], 0xFFFFFFFFu);
    R->Field = RKG_VID_VALID_FIELD_FULL_TABLE;
    return 0u;
  }
  return 0u;                                       // 同上
}

// 单元 1 的必需集合：可写表里去掉 0x318、0x31C；0x2D0 只在 Scanlist（0x030 的 bit8）为 1 时必需
static __inline uint32_t
RkgVidValidVdpu381FullNeed (uint32_t Reg, uint32_t Scanlist)
{
  if (Reg == 0x318u || Reg == 0x31Cu) {
    return 0u;
  }
  if (Reg == RKG_VID_VALID_VDPU381_REG_SCANLIST && Scanlist == 0u) {
    return 0u;
  }
  return RkgVidValidSegHas(RkgVidValidVdpu381Writable, RKG_VID_VALID_VDPU381_WRITABLE_SEGS, Reg);
}

static __inline uint32_t
RkgVidValidFullVdpu381 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  uint32_t Scanlist = 0u;
  uint32_t Need;
  uint32_t Hits = 0u;
  uint32_t Seg;
  uint32_t Off;
  uint32_t I;

  (void)Format;
  for (I = 0u; I < Count; I++) {
    if ((uint32_t)Ent[I].Reg == RKG_VID_VALID_VDPU381_REG_ENABLE) {
      Scanlist = ((uint32_t)Ent[I].Value >> 8) & 1u;
    }
  }
  Need = RKG_VID_VALID_VDPU381_FULL_NEED - ((Scanlist != 0u) ? 0u : 1u);
  for (I = 0u; I < Count; I++) {
    if (RkgVidValidVdpu381FullNeed((uint32_t)Ent[I].Reg, Scanlist) != 0u) {
      Hits++;
    }
  }
  if (Hits == Need) {
    return 1u;
  }
  for (Seg = 0u; Seg < RKG_VID_VALID_VDPU381_WRITABLE_SEGS; Seg++) {
    for (Off = (uint32_t)RkgVidValidVdpu381Writable[Seg].First; Off <= (uint32_t)RkgVidValidVdpu381Writable[Seg].Last;
         Off += 4u) {
      if (RkgVidValidVdpu381FullNeed(Off, Scanlist) == 0u || RkgVidValidEntHas(Ent, Count, Off) != 0u) {
        continue;
      }
      (void)RkgVidValidFail(R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, Off, 0xFFFFFFFFu);
      R->Field = RKG_VID_VALID_FIELD_FULL_TABLE;
      return 0u;
    }
  }
  return 0u;                                       // 同上
}

static __inline uint32_t
RkgVidValidFullVdpu981 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  (void)Format;
  return RkgVidValidFullTab(Ent, Count, RkgVidValidVdpu981Writable, RKG_VID_VALID_VDPU981_WRITABLE_COUNT, R);
}

static __inline uint32_t
RkgVidValidFullVepu580 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  if (Format == RKG_VID_SUB_FMT_H265E) {
    return RkgVidValidFullSeg(Ent, Count, RkgVidValidVepu580H265Writable, RKG_VID_VALID_VEPU580_H265_WRITABLE_SEGS, R);
  }
  return RkgVidValidFullSeg(Ent, Count, RkgVidValidVepu580Writable, RKG_VID_VALID_VEPU580_WRITABLE_SEGS, R);
}

// 单元 4 的必需集合：范围 0x0C8～0x278 去掉 0x0DC（中断）与 0x0E8（软复位），三段共 107 个
static const RKG_VID_VALID_SEG RkgVidValidVdpu121Full[3] = {
  { RKG_VID_VALID_VDPU121_REG_FIRST, RKG_VID_VALID_VDPU121_REG_INTERRUPT - 4u },
  { RKG_VID_VALID_VDPU121_REG_INTERRUPT + 4u, RKG_VID_VALID_VDPU121_REG_SOFT_RESET - 4u },
  { RKG_VID_VALID_VDPU121_REG_SOFT_RESET + 4u, RKG_VID_VALID_VDPU121_REG_LAST },
};

RKGPU_W_STATIC_ASSERT(((RKG_VID_VALID_VDPU121_REG_INTERRUPT - 4u - RKG_VID_VALID_VDPU121_REG_FIRST) / 4u + 1u) +
                      ((RKG_VID_VALID_VDPU121_REG_SOFT_RESET - 4u - RKG_VID_VALID_VDPU121_REG_INTERRUPT - 4u) / 4u + 1u) +
                      ((RKG_VID_VALID_VDPU121_REG_LAST - RKG_VID_VALID_VDPU121_REG_SOFT_RESET - 4u) / 4u + 1u) ==
                      RKG_VID_VALID_VDPU121_WRITABLE_COUNT, "unit 4 required set: three segments, 107 offsets");

static __inline uint32_t
RkgVidValidFullVdpu121 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  (void)Format;
  return RkgVidValidFullSeg(Ent, Count, RkgVidValidVdpu121Full, 3u, R);
}

// 单元 5、6 的必需集合：范围内全部可写偏移（各一段）
static const RKG_VID_VALID_SEG RkgVidValidRkjpegdFull[1] = {
  { RKG_VID_VALID_RKJPEGD_REG_FIRST, RKG_VID_VALID_RKJPEGD_REG_LAST },
};

static const RKG_VID_VALID_SEG RkgVidValidVepu121Full[1] = {
  { RKG_VID_VALID_VEPU121_REG_FIRST, RKG_VID_VALID_VEPU121_REG_LAST },
};

RKGPU_W_STATIC_ASSERT(((RKG_VID_VALID_RKJPEGD_REG_LAST - RKG_VID_VALID_RKJPEGD_REG_FIRST) / 4u + 1u) ==
                      RKG_VID_VALID_RKJPEGD_WRITABLE_COUNT, "unit 5 required set: 17 offsets in one segment");
RKGPU_W_STATIC_ASSERT(((RKG_VID_VALID_VEPU121_REG_LAST - RKG_VID_VALID_VEPU121_REG_FIRST) / 4u + 1u) ==
                      RKG_VID_VALID_VEPU121_WRITABLE_COUNT, "unit 6 required set: 184 offsets in one segment");

static __inline uint32_t
RkgVidValidFullRkjpegd (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  (void)Format;
  return RkgVidValidFullSeg(Ent, Count, RkgVidValidRkjpegdFull, 1u, R);
}

static __inline uint32_t
RkgVidValidFullVepu121 (uint32_t Format, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_VALID_RES *R)
{
  (void)Format;
  return RkgVidValidFullSeg(Ent, Count, RkgVidValidVepu121Full, 1u, R);
}

#define RKG_VID_VALID_UNITS 8u

static const RKG_VID_VALID_UNIT RkgVidValidUnits[RKG_VID_VALID_UNITS] = {
  { RKG_VID_SUB_UNIT_VDPU381, 0x000u, RKG_VID_VALID_VDPU381_REG_LAST, RKG_VID_SUB_MAX_ENTRIES, RkgVidValidFmtVdpu381,
    RkgVidValidWrVdpu381, RkgVidValidAddrVdpu381, "(HEVC = 0, H.264 = 1, VP9 = 2)", "> 0x458", NULL,
    RkgVidValidFullVdpu381 },
  { RKG_VID_SUB_UNIT_VDPU981, RKG_VID_VALID_VDPU981_REG_FIRST, RKG_VID_VALID_VDPU981_REG_LAST, RKG_VID_SUB_MAX_ENTRIES,
    RkgVidValidFmtVdpu981, RkgVidValidWrVdpu981, RkgVidValidAddrVdpu981, "!= 17 (AV1)", "outside 0x008..0x628", NULL,
    RkgVidValidFullVdpu981 },
  { RKG_VID_SUB_UNIT_VEPU580, 0x000u, 0xFFFFu, RKG_VID_SUB_MAX_ENTRIES_VEPU580, RkgVidValidFmtVepu580,
    RkgVidValidWrVepu580, RkgVidValidAddrVepu580, "!= 0x100 / 0x101 (H.264/HEVC encoder)", "(no range)", NULL,
    RkgVidValidFullVepu580 },
  { RKG_VID_SUB_UNIT_VDPU121, RKG_VID_VALID_VDPU121_REG_FIRST, RKG_VID_VALID_VDPU121_REG_LAST, RKG_VID_SUB_MAX_ENTRIES,
    RkgVidValidFmtVdpu121, RkgVidValidWrVdpu121, RkgVidValidAddrVdpu121,
    "(MPEG-4 = 0x201, H.263 = 0x202, MPEG-2 = 0x205, MPEG-1 = 0x206, VP8 = 0x20A)", "outside 0x0C8..0x278",
    RkgVidValidEntryVdpu121, RkgVidValidFullVdpu121 },
  { RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_VALID_RKJPEGD_REG_FIRST, RKG_VID_VALID_RKJPEGD_REG_LAST, RKG_VID_SUB_MAX_ENTRIES,
    RkgVidValidFmtRkjpegd, RkgVidValidWrRkjpegd, RkgVidValidAddrRkjpegd, "!= 0x300 (JPEG)", "outside 0x004..0x044",
    NULL, RkgVidValidFullRkjpegd },
  { RKG_VID_SUB_UNIT_VEPU121, RKG_VID_VALID_VEPU121_REG_FIRST, RKG_VID_VALID_VEPU121_REG_LAST,
    RKG_VID_SUB_MAX_ENTRIES_VEPU121, RkgVidValidFmtVepu121, RkgVidValidWrVepu121, RkgVidValidAddrVepu121,
    "!= 0x402 (JPEG encoder)", "> 0x2DC", RkgVidValidEntryVepu121, RkgVidValidFullVepu121 },
  { RKG_VID_SUB_UNIT_RGA3, RKG_VID_VALID_RGA3_REG_FIRST, RKG_VID_VALID_RGA3_REG_LAST, RKG_VID_SUB_MAX_ENTRIES,
    RkgVidValidFmtRga3, RkgVidValidWrRga3, RkgVidValidAddrRga3, "!= 0x500 (RGA3)", "outside 0x100..0x1BC",
    RkgVidValidEntryRga3, NULL },
  { RKG_VID_SUB_UNIT_IEP2, RKG_VID_VALID_IEP2_REG_FIRST, RKG_VID_VALID_IEP2_REG_LAST, RKG_VID_SUB_MAX_ENTRIES,
    RkgVidValidFmtIep2, RkgVidValidWrIep2, RkgVidValidAddrIep2, "!= 0x600 (IEP2)", "outside 0x004..0x17C",
    RkgVidValidEntryIep2, NULL },
};

// 单元号 → 描述；没有这个单元时返回 NULL
static __inline const RKG_VID_VALID_UNIT *
RkgVidValidUnitOf (uint32_t Unit)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_VALID_UNITS; I++) {
    if (RkgVidValidUnits[I].Unit == Unit) {
      return &RkgVidValidUnits[I];
    }
  }
  return NULL;
}

// 种类名：拒绝行里填 %s（product-id、start、soft-reset、interrupt、work-count、perf-select、
//   not-writable、not-address）
static __inline const char *
RkgVidValidKnownName (uint32_t Kind)
{
  switch (Kind) {
  case RKG_VID_KNOWN_PRODUCT_ID:   return "product-id";
  case RKG_VID_KNOWN_START:        return "start";
  case RKG_VID_KNOWN_SOFT_RESET:   return "soft-reset";
  case RKG_VID_KNOWN_INTERRUPT:    return "interrupt";
  case RKG_VID_KNOWN_WORK_COUNT:   return "work-count";
  case RKG_VID_KNOWN_PERF_SELECT:  return "perf-select";
  case RKG_VID_KNOWN_NOT_WRITABLE: return "not-writable";
  case RKG_VID_KNOWN_NOT_ADDRESS:  return "not-address";
  default:                         return "?";
  }
}

// 拒绝原因的字段名：同一个原因码下有几种不同字段时，拒绝行按（原因码，字段名）限次，每种字段名第一次各写一行。
//   原因码 3 的整表核对用出参的 Field；头里的格式号不收时出参的 Field 为 NULL，字段名取 header.format。原因码 9 分头与
//   条目两源。原因码 7 按种类名分（product-id、soft-reset、not-writable、not-address 等是不同的拒绝原因）。其余原因码
//   只有一种字段，返回 NULL：按原因码限次，条目下标、寄存器号与取值不同也不再写行
#define RKG_VID_VALID_FIELD_HEADER_FORMAT  "header.format"
#define RKG_VID_VALID_FIELD_HEADER_FLAGS   "header.flags"
#define RKG_VID_VALID_FIELD_ENTRY_FLAGS    "entry.flags"

static __inline const char *
RkgVidValidRejField (uint32_t Code, const RKG_VID_VALID_RES *R)
{
  if (R == NULL) {
    return NULL;
  }
  switch (Code) {
  case RKG_VID_REJ_FORMAT:
    return (R->Field != NULL) ? R->Field : RKG_VID_VALID_FIELD_HEADER_FORMAT;
  case RKG_VID_REJ_FLAGS:
    return (R->Entry == RKG_VID_VALID_NO_ENTRY) ? RKG_VID_VALID_FIELD_HEADER_FLAGS : RKG_VID_VALID_FIELD_ENTRY_FLAGS;
  case RKG_VID_REJ_KERNEL:
    return RkgVidValidKnownName(R->Kind);
  default:
    return NULL;
  }
}

// ---- 一条提交的核对 -----------------------------------------------------------------------------------------------

// 核对一条提交。Priv 是写表的 16 字节头（RKG_VID_SUB_PRIV 与 RKG_VID_SUB_PRIV_VEPU580 的头逐字段相同），Entry 是接在
//   头之后的条目数组（Count 大于 0 时必须非空），MaxEntries 是调用者那份副本能放下的条目数（再按单元的上限收一次，不越界
//   读数组）。ExpectedUnit 是这条提交所在节点的单元号：头里的单元号必须等于它，之后的范围、格式、可写表与地址表一律按
//   它选。ResvStart / ResvSize 是本进程的内核预留区（0 长度 = 没有预留区）。返回 RKG_VID_VALID_OK 或原因码，出参 Res
//   可省（NULL）。遇到第一个不通过就返回：整条提交一条寄存器都不写。
//   八步：
//     1 头：magic、版本、单元号、格式号、头的标志位
//     2 条目数：0 条拒绝（命令缓冲非 0 的空写表会让单元按上一个作业留下的寄存器执行），超过上限的整条失败、不截断
//       （截断会启动一个缺寄存器的作业）
//     3 每条 4 字节对齐、在本单元的范围里（全部条目先过这一步，再看可写表）
//     4 可写表（单元 3 的表按头里的格式号选）：不论写的是什么值；之后是本单元的整表核对（EntryCheck，没有时跳过；
//       单元 4 核 0x0D4 与格式号一致，单元 6 核格式、尺寸、数据交换、中断与分段复位控制，单元 7 核命令段的
//       48 个寄存器都在且 0x1BC 为 0，单元 8 核 60 个配置寄存器都在且 0x004 的 bit19～22 为 0；不通过按
//       RKG_VID_REJ_FORMAT 拒绝并填 Field）
//     5 重复：硬件以最后一次写为准，接受重复则错在哪一条无法从结果看出；报第一次重复（按第二次出现的先后）
//     6 条目的标志位只用 bit0
//     7 地址：标了地址的条目，Reg 必须在本格式的地址表里；标了地址的值，与落在地址表里、没标地址而值非 0 的值，都判
//       "不在本进程的预留区"与"小于 0xFFE00000"。地址没有映射不在这里判，由页错误路径处理
//     8 整表齐备（单元 1～6）：必需的可写寄存器每条都在，不通过按 RKG_VID_REJ_FORMAT 拒绝并填 Field。放在最后：地址的
//       拒绝表都只有一两条，放在前面会把原因码 8、9、10、11 的提交全部改判为原因码 3
//   每一条判定都只看输入的值，同一个输入永远得到同一个原因码
static __inline uint32_t
RkgVidValidSubmit (const RKG_VID_SUB_PRIV *Priv, const RKG_VID_REG_ENTRY *Entry, uint32_t MaxEntries,
                   uint32_t ExpectedUnit, uint64_t ResvStart, uint64_t ResvSize, RKG_VID_VALID_RES *Res)
{
  const RKG_VID_VALID_UNIT *U;
  RKG_VID_VALID_RES         R;
  uint32_t                  Count;
  uint32_t                  Reg;
  uint32_t                  Kind;
  uint32_t                  I;
  uint32_t                  J;
  uint64_t                  Va;

  R.Code = RKG_VID_VALID_OK;
  R.Entry = RKG_VID_VALID_NO_ENTRY;
  R.Entry2 = RKG_VID_VALID_NO_ENTRY;
  R.Reg = 0u;
  R.Value = 0u;
  R.Kind = 0u;
  R.Field = NULL;                                  // 调用者复用同一个出参时，上一次的字段名不留到这一次

  // 第 1 步：头。空指针按 magic 不合格处理：提交入口先核对私有数据的长度，这里只为不让纯函数解引用空指针
  if (Priv == NULL) {
    R.Code = RKG_VID_REJ_MAGIC;
    goto Done;
  }
  if (Priv->Magic != RKG_VID_SUB_PRIV_MAGIC) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_MAGIC, RKG_VID_VALID_NO_ENTRY, 0u, Priv->Magic);
    goto Done;
  }
  if (Priv->Version != RKG_VID_SUB_PRIV_VERSION) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_VERSION, RKG_VID_VALID_NO_ENTRY, 0u, Priv->Version);
    goto Done;
  }
  U = RkgVidValidUnitOf(ExpectedUnit);
  if (U == NULL || Priv->Unit != ExpectedUnit) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_UNIT, RKG_VID_VALID_NO_ENTRY, 0u, Priv->Unit);
    goto Done;
  }
  if (U->FormatOk(Priv->Format) == 0u) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_FORMAT, RKG_VID_VALID_NO_ENTRY, 0u, Priv->Format);
    goto Done;
  }
  if (Priv->Flags != 0u) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_FLAGS, RKG_VID_VALID_NO_ENTRY, 0u, Priv->Flags);   // 头的标志位都没有定义
    goto Done;
  }

  // 第 2 步：条目数。0 条先拒：命令缓冲非 0、写表为空时单元会按上一个作业（可能是别的进程）留下的寄存器执行
  if (MaxEntries > U->MaxEntries) {
    MaxEntries = U->MaxEntries;
  }
  Count = Priv->Count;
  if (Count == 0u) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_COUNT, RKG_VID_VALID_NO_ENTRY, 0u, 0u);
    goto Done;
  }
  if (Count > MaxEntries) {
    (void)RkgVidValidFail(&R, RKG_VID_REJ_COUNT, RKG_VID_VALID_NO_ENTRY, 0u, Count);
    goto Done;
  }

  // 第 3 步：对齐与范围。0x022（不对齐）与 0x028（内核自管）同时出现时返回 RKG_VID_REJ_ALIGN
  for (I = 0u; I < Count; I++) {
    Reg = Entry[I].Reg;
    if ((Reg & 3u) != 0u) {
      (void)RkgVidValidFail(&R, RKG_VID_REJ_ALIGN, I, Reg, Entry[I].Value);
      goto Done;
    }
    if (Reg < U->RegFirst || Reg > U->RegLast) {
      (void)RkgVidValidFail(&R, RKG_VID_REJ_RANGE, I, Reg, Entry[I].Value);
      goto Done;
    }
  }

  // 第 4 步：可写表（单元 3 的可写集合随格式变，按头里的格式号选表；单元 1、2 忽略格式号）
  for (I = 0u; I < Count; I++) {
    Kind = RKG_VID_KNOWN_NOT_WRITABLE;
    if (U->Writable(Priv->Format, Entry[I].Reg, &Kind) == 0u) {
      (void)RkgVidValidFail(&R, RKG_VID_REJ_KERNEL, I, Entry[I].Reg, Entry[I].Value);
      R.Kind = Kind;
      goto Done;
    }
  }

  // 第 4 步之后：按单元的整表核对（单元 4 的 0x0D4 与格式号一致；单元 6 的四个控制寄存器）。不通过时由回调填原因码与字段名
  if (U->EntryCheck != NULL && U->EntryCheck(Priv->Format, Entry, Count, &R) == 0u) {
    goto Done;
  }

  // 第 5 步：重复。Entry 是首次的下标、Entry2 是重复的下标
  for (I = 1u; I < Count; I++) {
    for (J = 0u; J < I; J++) {
      if (Entry[J].Reg == Entry[I].Reg) {
        (void)RkgVidValidFail(&R, RKG_VID_REJ_DUP, J, Entry[I].Reg, Entry[I].Value);
        R.Entry2 = I;
        goto Done;
      }
    }
  }

  // 第 6 步：条目的标志位
  for (I = 0u; I < Count; I++) {
    if ((Entry[I].Flags & RKG_VID_REG_F_RSVD) != 0u) {
      (void)RkgVidValidFail(&R, RKG_VID_REJ_FLAGS, I, Entry[I].Reg, Entry[I].Flags);
      goto Done;
    }
  }

  // 第 7 步：地址
  for (I = 0u; I < Count; I++) {
    Reg = Entry[I].Reg;
    if (U->Address(Priv->Format, Reg) == 0u) {
      if ((Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
        (void)RkgVidValidFail(&R, RKG_VID_REJ_KERNEL, I, Reg, Entry[I].Value);
        R.Kind = RKG_VID_KNOWN_NOT_ADDRESS;
        goto Done;
      }
      continue;                                    // 不是地址寄存器：值不参与判定
    }
    if ((Entry[I].Flags & RKG_VID_REG_F_IOVA) == 0u && Entry[I].Value == 0u) {
      continue;                                    // 地址寄存器写 0、没标地址：这一路缓冲不用
    }
    Va = (uint64_t)Entry[I].Value;
    if (RkgVidShadTopOk(Va) == 0u) {
      (void)RkgVidValidFail(&R, RKG_VID_REJ_IOVA_HI, I, Reg, Entry[I].Value);
      goto Done;
    }
    if (RkgVidShadResvOk(Va, ResvStart, ResvSize) == 0u) {
      (void)RkgVidValidFail(&R, RKG_VID_REJ_IOVA_RESV, I, Reg, Entry[I].Value);
      goto Done;
    }
  }

  // 第 8 步：整表齐备（单元 1～6；单元 7、8 的整表核对已在上面的 EntryCheck 里做过）
  if (U->FullCheck != NULL && U->FullCheck(Priv->Format, Entry, Count, &R) == 0u) {
    goto Done;
  }

Done:
  if (Res != NULL) {
    *Res = R;
  }
  return R.Code;
}
