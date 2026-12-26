// dispout_wb.h：画面回读的纯函数与常量——出图尺寸、缩放因子、写回寄存器写值、x 缩放极性的两种读法与
//   校准结论、取帧尾段的哨兵核对、拒绝原因码。纯头，不含内核头，驱动、dispout_wb_calc.c 与主机单测共用。
//   文档：DSP-SCAN-WB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 写回把一个视频端口混合后的画面写进内存，供诊断 Escape 取帧。这里只算，不分配、不访问寄存器；执行在
//   dispout_wb.c；纯函数实现在 dispout_wb_calc.c。寄存器偏移与位见 dispout_regs.h 的"写回通道"一节。
#pragma once

#include "dispout_regs.h"   // uint32_t 与写回寄存器常量（经 rk3588gpu_wddm.h）

// 写回输出的几何上限：厂商内核的 max_output 是 1920×1080，ARGB888 一像素 4 字节，所以一帧最多
//  1920 * 1080 * 4 = 8,294,400 字节 = 2025 页。
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4459-4481；同文件:1180（fifo_depth = 1920*4/16）]
#define RKG_DISP_WB_MAX_WIDTH        1920u
#define RKG_DISP_WB_MAX_HEIGHT       1080u
#define RKG_DISP_WB_BYTES_PER_PIXEL  4u

// CbCr 通道（WB_CBR_MST）的停放处：取帧缓冲里最大一帧之后的那一段，偏移 8,294,400（0x7E9000）起到缓冲末尾，
//   8 MiB 缓冲里是 23 页、94,208 字节。ARGB888 本不用 CbCr 通道，但寄存器复位值 0 落在 vop_mmu 自管区的保护区
//   [0, 4 MiB)（目录项无效）：这个通道只要写一笔就是页错误，组被停住，写回 FIFO 顶满，本口出图欠载
//   （开发板实测 `last iova 0x00000000 (write access)`）。厂商每次提交都写 uv_mst。
//   停在这里：任何一帧的 YRGB 都写不到这一段；常规取帧与校准的尾段都不含它，取帧之后单独数它被写的字节。
#define RKG_DISP_WB_UV_GUARD_OFF     (RKG_DISP_WB_MAX_WIDTH * RKG_DISP_WB_MAX_HEIGHT * RKG_DISP_WB_BYTES_PER_PIXEL)

// x 缩放位（WB_CTRL0 bit7）的极性。厂商内核把 bit7 当 scale_x_en，缩小时写 1；TRM 写"0 打开缩放、1 关闭
//  缩放"。校准之前按 UNKNOWN 拒绝一切取帧，因为 1:1 时两种读法要写不同的值。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5835-5840；
//  ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1163-1164；
//  ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4583、4799]
#define RKG_DISP_WB_POL_VENDOR       0u   // 厂商读法：缩放 1、不缩放 0
#define RKG_DISP_WB_POL_TRM          1u   // TRM 读法：缩放 0、不缩放 1
#define RKG_DISP_WB_POL_UNKNOWN      2u   // 还没有校准结论

// 校准结论（RkgDispCalcWbCalibVerdict 的返回值）：请求输出宽度的一半，写入之后看"半宽帧之后"到"整帧末尾"
//  这一段是仍是哨兵还是被写满。厂商读法把 bit7 当缩放使能（请求写 1，于是缩放），只写半宽帧，尾段仍是哨兵；
//  TRM 读法把 bit7 当关闭缩放（请求写 1，于是不缩放），按源宽写出整帧，尾段全部被写。
#define RKG_DISP_WB_CALIB_VENDOR     0u
#define RKG_DISP_WB_CALIB_TRM        1u
#define RKG_DISP_WB_CALIB_NEITHER    2u   // 尾段一部分被写：两种读法都不是

// 拒绝原因码。0 是成功，其余每个码都有一条固定的英文名（RkgDispCalcWbWhyName）。
// 前五个由 RkgDispCalcWbPlan 产生；其余由执行层的门禁产生，码与名字只此一份。
#define RKG_DISP_WB_OK               0u
#define RKG_DISP_WB_BAD_ARG          1u   // 出参为空
#define RKG_DISP_WB_BAD_PORT         2u   // 显示口号不在 0～1（端口表只有两个口）
#define RKG_DISP_WB_POLARITY         3u   // x 缩放极性还没有校准结论
#define RKG_DISP_WB_CALIB_WIDE       4u   // 校准口的源宽超过 1920
#define RKG_DISP_WB_SIZE             5u   // 输出宽或高为 0、丢行后仍超过 1080，或因子超过 14 位
#define RKG_DISP_WB_PORT_OFF         6u   // 端口没有点亮
#define RKG_DISP_WB_NO_LAYER         7u   // 端口没有打开的图层（写回不工作）
#define RKG_DISP_WB_NOT_D0           8u   // 适配器不在 D0
#define RKG_DISP_WB_MMU_NOT_READY    9u   // vop_mmu 分页未就绪
#define RKG_DISP_WB_PHYS_ACCESS_OFF  10u  // 开关 DiagPhysAccess 不是 1
#define RKG_DISP_WB_FS_TIMEOUT       11u  // 等帧开始超时
#define RKG_DISP_WB_FIFO_FULL        12u  // 取帧期间写回 FIFO 满位置位
#define RKG_DISP_WB_TAIL_DIRTY       13u  // 期望字节数之后被写，尾段核不过
// 执行层与 Escape 0xE10 的门禁原因。同样一个码一条固定英文名，日志与出参共用。
#define RKG_DISP_WB_NO_CONTEXT       14u  // 显示上下文不在
#define RKG_DISP_WB_CALIB_BAD        15u  // 校准尾段一部分被写：厂商读法与 TRM 读法都不是
#define RKG_DISP_WB_BAD_OP           16u  // Escape 的 Op 不在 1～4
#define RKG_DISP_WB_READ_RANGE       17u  // 读出的 Offset 或 Bytes 越界（越出缓冲、非 4 对齐或为 0）
#define RKG_DISP_WB_READ_NONE        18u  // 还没有成功的取帧，没有可读的缓冲内容
#define RKG_DISP_WB_READ_SIZE        19u  // 读出的字节数超过信封余量
#define RKG_DISP_WB_ALLOC            20u  // 取帧缓冲取不到页或映射失败
#define RKG_DISP_WB_NOT_LATCHED      21u  // 写回寄存器没有装上写入值：预装填之后地址、打开之后使能或关闭之后使能
#define RKG_DISP_WB_NO_WRITE         22u  // 使能已生效、关闭已生效，帧区却全是哨兵：写回一个字也没写

// 一次取帧的输出几何与寄存器写值（RkgDispCalcWbPlan 的输出）。
//   OutW / OutH 是硬件写出的宽度与高度；Stride 是行距（OutW * 4）；Bytes 是一帧的字节数。
//   ScaleX / ThrowY 是 WB_CTRL0 的 bit7 与 bit8 的语义（1 = 这一项生效）；ThrowMode 是 bit9，本驱动取 0，
//   丢奇数行。Factor 是 WB_XSPD_FACTOR 的 factor 字段；FifoThold 是同一寄存器的阈值字段。
//   WbCtrl0 与 XspdFactor 就是写进寄存器的整字；LutPortSel / LutPortSelMask 是 LUT_PORT_SEL [9:8] 的值
//   （未移位）与掩码，写时读改写保留其余位。
typedef struct _RKG_DISP_WB_PLAN {
  uint32_t Vp;              // 写回取哪个视频端口（LUT_PORT_SEL [9:8]）
  uint32_t OutW;
  uint32_t OutH;
  uint32_t Stride;
  uint32_t Bytes;
  uint32_t ScaleX;
  uint32_t ThrowY;
  uint32_t ThrowMode;
  uint32_t Factor;
  uint32_t FifoThold;
  uint32_t WbCtrl0;
  uint32_t XspdFactor;
  uint32_t LutPortSel;
  uint32_t LutPortSelMask;
} RKG_DISP_WB_PLAN, *PRKG_DISP_WB_PLAN;

// 尾段核对要核的字节区间（RkgDispCalcWbTailCheck 的输出）：从 Offset 起、长 Bytes，按 32 位字核。
//   执行层把它换成起始下标与字个数，读内存在执行层。
typedef struct _RKG_DISP_WB_TAIL {
  uint32_t Offset;
  uint32_t Bytes;
} RKG_DISP_WB_TAIL, *PRKG_DISP_WB_TAIL;

// 算出一次取帧的输出几何与写值。
//   OutW = min(SrcW, 1920) 向下取 16 的倍数（硬件把不是 16 倍数的宽度向下对齐）；SrcH 超过 1080 时隔行丢，
//   OutH = SrcH / 2，否则 OutH = SrcH。Calib 为 1 时请求校准：OutW = (SrcW / 2) 向下取 16 的倍数，要求
//   SrcW 不超过 1920；校准只用于宽度不超过 1920 的已点亮口。
//   Polarity 为 UNKNOWN 时拒绝（RKG_DISP_WB_POLARITY），因为 1:1 与缩放时 bit7 都要按结论写。
//   返回 0 = 成功；非 0 = 原因码，Plan 的字段已清零。
uint32_t RkgDispCalcWbPlan (uint32_t VpId, uint32_t SrcW, uint32_t SrcH, uint32_t Polarity, uint32_t Calib,
                            RKG_DISP_WB_PLAN *Plan);

// 把 LUT_PORT_SEL 的 [9:8] 写为 VpId，其余 30 位原样保留。VpId 大于 3 时原样返回 Old。
uint32_t RkgDispCalcWbLutPortSel (uint32_t Old, uint32_t VpId);

// 写回寄存器的提交值（DSP-SCAN-WB-COMMIT），预装填与打开用。两种写法：
//   RKG_DISP_WB_COMMIT_PORT     = RKG_DISP_VOP2_CFG_DONE_WB | 本口提交位（BIT(vp) | BIT(vp) << 16）：厂商打开写回时
//                                 vop2_wb_commit 之后那一笔 rk3588_vop2_cfg_done 与 vop2_wb_cfg_done 的并集；VP2 是 0x4004C004。
//                                 缺省只试这一种。
//   RKG_DISP_WB_COMMIT_PORT_SYS = 上一种再加本口 sys 提交位（BIT(4 + vp) | BIT(20 + vp)）；VP2 是 0x4044C044。这不是厂商的
//                                 写法：厂商只在平面留给另一个系统的模式里写 sys 位，先写 SYS_WIN_REG_CFG_DONE，再写
//                                 GLB | bit14 | sys 位，不带端口位（rockchip_drm_vop2.c:2250-2256）。TRM 对这一位只写了
//                                 "system2 register"，在正在出图的口上写它会不会黑屏没有排除，所以只是诊断备用：
//                                 只在注册表 Parameters\DiagWbCommitSys 为 REG_DWORD 1 时（RKG_DISP_WB_RUN_TRY_SYS）才试。
//   开发板只写 0x4000C000 时只有 WB_CTRL0 的 bit0 生效（dispout_regs.h 的 RKG_DISP_VOP2_CFG_DONE_WB 一节）。
//   VpId 大于 3 或 Mode 不认识时返回 0：0 不是合法的提交值，调用方一笔都不写。
#define RKG_DISP_WB_COMMIT_PORT      0u
#define RKG_DISP_WB_COMMIT_PORT_SYS  1u
#define RKG_DISP_WB_COMMIT_MODES     2u
// 每次写表之后最多等几个帧开始再核对一次（预装填核地址、打开核使能、关闭核使能都用它；第一个帧开始没生效时再等一个，
//   分开"晚一帧生效"与"这样写不生效"）。
#define RKG_DISP_WB_LATCH_FS         2u
uint32_t RkgDispCalcWbCommit (uint32_t VpId, uint32_t Mode);

// 一次取帧的装填写表（DSP-SCAN-WB-ARM），执行层按次序逐笔整字写（Mask 恒为 RKG_DISP_LAYER_ANY），整表在中断同步里写，
//   与翻页串行（提交值带本口提交位）。次序照厂商 vop2_wb_commit 再接 vop2_cfg_done（rockchip_drm_vop2.c:4793-4851、16630-16631）：
//   [0] LUT_PORT_SEL（SelOld 只改 [9:8]，厂商注明 vp_id 立即生效，所以最先写）、[1] WB_YRGB_MST（缓冲 IOVA）、
//   [2] WB_CBR_MST（缓冲 IOVA + RKG_DISP_WB_UV_GUARD_OFF）、[3] WB_XSPD_FACTOR（阈值与因子）、[4] WB_CTRL0（格式、缩放、
//   丢行与使能）、[5] VAR_FREQ_CTRL（wb_dma_finish_and_en），最后 [6] CFG_DONE = RkgDispCalcWbCommit(Plan->Vp, Mode)。
//   厂商分几笔读改写 WB_CTRL0，本驱动整字写一笔，取的是厂商最后一笔（enable）之后的整字。
//   Enable = 0 是预装填：WB_CTRL0 清 bit0，VAR_FREQ_CTRL 写原值 FreqOld；等帧开始核对装上了才打开，写回还关着。
//   Enable = 1 才打开：WB_CTRL0 照计划，VAR_FREQ_CTRL 置 bit3。
//   回笔数 RKG_DISP_WB_ARM_WRITES；Plan 或 Out 为空、Max 不够、计划是空的（WbCtrl0 为 0）、Mode 不认识时返回 0，一笔都不写。
#define RKG_DISP_WB_ARM_WRITES       7u
uint32_t RkgDispCalcWbArmWrites (const RKG_DISP_WB_PLAN *Plan, uint32_t SelOld, uint32_t FreqOld, uint32_t Enable,
                                 uint32_t Mode, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// 关闭写表（DSP-SCAN-WB-OFF），照厂商 vop2_wb_disable（rockchip_drm_vop2.c:17248-17256）的三笔：[0] WB_CTRL0 清 bit0、
//   [1] VAR_FREQ_CTRL 的 bit3 换回取帧之前的原值 FreqOld（其余位取当前值 FreqNow）、[2] CFG_DONE = RKG_DISP_VOP2_CFG_DONE_WB
//   （只有 bit14，开发板实测它能装载 bit0）。回笔数 RKG_DISP_WB_OFF_WRITES；入参为空、Max 不够或计划是空的时返回 0。
#define RKG_DISP_WB_OFF_WRITES       3u
uint32_t RkgDispCalcWbOffWrites (const RKG_DISP_WB_PLAN *Plan, uint32_t FreqNow, uint32_t FreqOld,
                                 RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// 取帧期间 AUTO_GATING_CTRL_IMD（0x008）的写值：Hold = 1 时把 bit31 auto_gating_en 与 bit11 wb_aclk_gating_en 清 0，
//   Hold = 0 时把这两位换回取帧之前的原值 Old。其余 30 位一律取当前值 Now（别处的改动不被盖掉）。
#define RKG_DISP_WB_GATING_MASK      (RKG_DISP_VOP2_AUTO_GATING_EN | RKG_DISP_VOP2_AUTO_GATING_WB_ACLK)
uint32_t RkgDispCalcWbAutoGating (uint32_t Now, uint32_t Old, uint32_t Hold);

// 打开写回之前的核对：预装填生效（等到帧开始）之后，生效寄存器读回的 WB_YRGB_MST、WB_CBR_MST、WB_XSPD_FACTOR 都等于
//   预装填写表（RkgDispCalcWbArmWrites）里的那一笔、WB_CTRL0 的 [9:1]（格式、抖动、转 YUV、x 缩放、丢行与丢行方式）等于写入值
//   才回 OK；否则返回 RKG_DISP_WB_NOT_LATCHED，调用方不打开写回。地址没装上就打开，写回按上电值 0 写到 vop_mmu 保护区里的
//   iova 0（开发板实测的写缺页，之后本口出图欠载）；只装上地址、没装上 x 缩放位或因子时，4K 源会按 3840 宽写，越出 8 MiB
//   缓冲。WB_CTRL0 的两个 AXI id 不参与核对（上电值 0xC/0xD 与写入值 0xD/0xE 不同，只影响缺页时的主设备号），bit0 是使能，
//   预装填时为 0。写表为空、笔数不够或缺其中任一笔时同样回 NOT_LATCHED。
#define RKG_DISP_WB_CTRL0_LATCH_MASK 0x000003FEu
uint32_t RkgDispCalcWbLatched (const RKG_DISP_WIN_WRITE *Prime, uint32_t N, uint32_t YrgbNow, uint32_t CbrNow,
                               uint32_t Ctrl0Now, uint32_t XspdNow);

// 校准结论。TailWords 是尾段要核的字数，TailWritten 是其中已不是哨兵的字数：
//   全为哨兵（Written == 0）→ 厂商读法；全被写（Written == TailWords）→ TRM 读法；其余（含 TailWords 为 0）
//   → 两种都不是。
uint32_t RkgDispCalcWbCalibVerdict (uint32_t TailWords, uint32_t TailWritten);

// 尾段区间：从 ExpectedBytes 起、到 EndBytes 为止，按 4 字节字核。EndBytes 在校准请求时取整帧末尾
//   （SrcW * OutH * 4），在常规取帧时取 CbCr 停放处的起点 RKG_DISP_WB_UV_GUARD_OFF；两处用途不同。停放处
//   本身另按同一函数从 RKG_DISP_WB_UV_GUARD_OFF 核到缓冲末尾，只写日志、不判 TAIL_DIRTY。ExpectedBytes 与 EndBytes 都是 4 的倍数、
//   ExpectedBytes 小于或等于 EndBytes 时返回 1 并填 Out；否则返回 0 并清零（没有可核的尾段）。
uint32_t RkgDispCalcWbTailCheck (uint32_t ExpectedBytes, uint32_t EndBytes, RKG_DISP_WB_TAIL *Out);

// ---- 取帧序列（DSP-SCAN-WB-RUN）：纯函数加钩子，驱动接 VOP2 寄存器，主机单测接假寄存器 ------------------------------
// 钩子。Read / Write 是 VOP2 窗内偏移的整字读写；WriteSync 把一张写表按次序整字写完（驱动里在中断同步里写，与翻页串行），
//   回写完立刻读到的 CFG_DONE；WaitFs 等该口一个帧开始，返回 1 = 等到、0 = 超时，Failsafe = 1 时用失败收尾的独立预算
//   （主预算超时之后关写回那一段）；Trace 在每一步之后记一份读数（可空），Step 是 RKG_DISP_WB_TRACE_*。
typedef struct _RKG_DISP_WB_HOOKS {
  uint32_t (*Read)(void *Ctx, uint32_t Off);
  void     (*Write)(void *Ctx, uint32_t Off, uint32_t Val);
  uint32_t (*WriteSync)(void *Ctx, const RKG_DISP_WIN_WRITE *W, uint32_t N);
  uint32_t (*WaitFs)(void *Ctx, uint32_t Failsafe);
  void     (*Trace)(void *Ctx, uint32_t Step);
} RKG_DISP_WB_HOOKS;

// 逐步记录的步：填完哨兵之后、预装填写完、预装填最后一次核对、打开写完、打开最后一次核对、关闭写完、关闭最后一次核对。
#define RKG_DISP_WB_TRACE_START      0u
#define RKG_DISP_WB_TRACE_PRIME      1u
#define RKG_DISP_WB_TRACE_FS1        2u
#define RKG_DISP_WB_TRACE_ARM        3u
#define RKG_DISP_WB_TRACE_FS2        4u
#define RKG_DISP_WB_TRACE_OFF        5u
#define RKG_DISP_WB_TRACE_FS3        6u
#define RKG_DISP_WB_TRACE_STEPS      7u

// 序列的开关：缺省 0。RKG_DISP_WB_RUN_TRY_SYS = 第一种提交写法装不上时再试 PORT_SYS（诊断开关 DiagWbCommitSys）。
#define RKG_DISP_WB_RUN_TRY_SYS      0x00000001u

// 系统中断 0 的写回三位（INTR_RAW_STATUS0 / INTR_CLR0 的 bit5 写回 DMA 完成、bit4 与 bit3 两个 FIFO 满）。
#define RKG_DISP_WB_INTR_BITS        (RKG_DISP_VOP2_WB_INTR_DMA_FINISH | RKG_DISP_VOP2_WB_INTR_YRGB_FIFO_FULL | \
                                      RKG_DISP_VOP2_WB_INTR_UV_FIFO_FULL)

// 一个帧开始之后的读数：dsp_vcnt、CFG_DONE 与四个写回寄存器的生效值。
typedef struct _RKG_DISP_WB_FS_READ {
  uint32_t Vcnt;
  uint32_t Done;
  uint32_t Ctrl0;
  uint32_t Xspd;
  uint32_t Yrgb;
  uint32_t Cbr;
} RKG_DISP_WB_FS_READ;

// 一次写表（预装填的每种写法、打开）：提交值、写前与写完立刻的 CFG_DONE、写前的 dsp_vcnt，以及之后每个帧开始的读数。
//   Latched = 1 表示第 Seen 个帧开始核对通过（预装填核地址、因子与 [9:1]，打开另要 bit0 = 1）。
typedef struct _RKG_DISP_WB_TRY {
  uint32_t            Commit;
  uint32_t            DoneBefore;
  uint32_t            DoneAfter;
  uint32_t            VcntWrite;
  uint32_t            Seen;
  uint32_t            Latched;
  RKG_DISP_WB_FS_READ Fs[RKG_DISP_WB_LATCH_FS];
} RKG_DISP_WB_TRY;

// 序列的结果与全部读数（日志与单测用）。
typedef struct _RKG_DISP_WB_RUN {
  uint32_t        Why;            // 原因码：OK、NOT_LATCHED、FS_TIMEOUT 或 BAD_ARG
  uint32_t        Step;           // 失败停在哪一步（RKGPU_DISP_WB_STEP_*）；成功时是 RESTORE
  uint32_t        Waited;         // 等到的帧开始个数
  uint32_t        SelOld;         // LUT_PORT_SEL、VAR_FREQ_CTRL、AUTO_GATING_CTRL 的原值
  uint32_t        FreqOld;
  uint32_t        GateOld;
  uint32_t        GateHeld;       // 清 bit31 与 bit11 之后的读回
  uint32_t        GateEnd;        // 两位换回原值之后的读回
  uint32_t        RawBefore;      // 系统中断 0 的写回三位与该口 POST_BUF_EMPTY：开始时、打开前清位之后、结束时
  uint32_t        VpRawBefore;
  uint32_t        RawBase;
  uint32_t        VpRawBase;
  uint32_t        RawAfter;
  uint32_t        VpRawAfter;
  uint32_t        NewBits;        // 写回打开期间新置起的两个 FIFO 满位与 POST_BUF_EMPTY
  uint32_t        Wrote[4];       // 预装填写的 WB_CTRL0/XSPD_FACTOR/YRGB_MST/CBR_MST
  uint32_t        Mode;           // 装上地址的提交写法（打开沿用它）
  uint32_t        Tries;          // 预装填写过几种提交写法
  RKG_DISP_WB_TRY Try[RKG_DISP_WB_COMMIT_MODES];
  uint32_t        ArmWritten;     // 1 = 写过打开表（带 bit0）
  RKG_DISP_WB_TRY On;             // 打开那一次写表与之后的核对
  uint32_t        OffWritten;     // 1 = 写过关闭表
  uint32_t        OffSeen;        // 关闭表之后等到的帧开始个数
  uint32_t        Closed;         // 1 = 收尾时 WB_CTRL0 的生效 bit0 为 0（写回已关）
  uint32_t        SelRestored;    // 1 = LUT_PORT_SEL 写回了原值（只在 Closed 时）
} RKG_DISP_WB_RUN;

// 跑一次取帧的寄存器序列（调用方持显示锁、已填哨兵）：
//   1. 读 LUT_PORT_SEL、VAR_FREQ_CTRL、AUTO_GATING_CTRL 与中断原值；AUTO_GATING_CTRL 清 bit31 与 bit11。
//   2. 预装填（Enable = 0）用 PORT 写，每个帧开始之后核对（RkgDispCalcWbLatched），最多 RKG_DISP_WB_LATCH_FS 个；
//      Flags 带 RKG_DISP_WB_RUN_TRY_SYS 时才再试 PORT_SYS。装不上就不写打开表，按 NOT_LATCHED 收尾。
//   3. 打开（Enable = 1，同一种提交写法），每个帧开始之后核对 WB_CTRL0 的生效 bit0 = 1 与地址、因子、[9:1]，最多
//      RKG_DISP_WB_LATCH_FS 个；没生效按 NOT_LATCHED 关闭并拒绝。
//   4. 关闭表（RkgDispCalcWbOffWrites）在写过打开表、超时或 bit0 读到 1 时写；写完 bit0 仍读到 1 就等帧开始直到读到 0，
//      最多 RKG_DISP_WB_LATCH_FS 个（这一帧随之写完）。主预算超时之后改用失败收尾的预算。两个帧开始都没关上按
//      NOT_LATCHED。
//   5. 复原：WB_CTRL0 的生效 bit0 读到 0（写回已关）才把 LUT_PORT_SEL 写回原值——vp_id 立即生效，写回还开着时改它，
//      写回会转去别的口接着写；VAR_FREQ_CTRL 只换回 bit3，AUTO_GATING_CTRL 只换回 bit31 与 bit11。
//   参数不全（钩子、计划为空、空计划、口号大于 3）时回 BAD_ARG，一笔都不写。回 R->Why。
uint32_t RkgDispCalcWbRun (const RKG_DISP_WB_HOOKS *H, void *Ctx, const RKG_DISP_WB_PLAN *Plan, uint32_t Flags,
                           RKG_DISP_WB_RUN *R);

// 一次序列最多等几个帧开始：预装填每种写法 RKG_DISP_WB_LATCH_FS 个、打开与关闭各 RKG_DISP_WB_LATCH_FS 个。
#define RKG_DISP_WB_RUN_WAITS(Flags) \
  (RKG_DISP_WB_LATCH_FS * (((((Flags) & RKG_DISP_WB_RUN_TRY_SYS) != 0u) ? RKG_DISP_WB_COMMIT_MODES : 1u) + 2u))

// 等帧开始的总预算（100 ns）：2 × Waits × (帧长 + 睡眠粒度)。一次等待在一帧之内看到回绕，再迟一个睡眠粒度才看到
//   （1 ms 的睡眠按时钟中断取整，缺省 15.625 ms）；留 2 倍余量。Period 或 Tick 为 0 时按 60 Hz 与 15.625 ms 算。
#define RKG_DISP_WB_TICK_100NS_DEFAULT   156250u
#define RKG_DISP_WB_PERIOD_100NS_DEFAULT 166667u
uint64_t RkgDispCalcWbBudget (uint32_t Period100ns, uint32_t Tick100ns, uint32_t Waits);

// 取帧之后的判定（DSP-SCAN-WB-JUDGE）。FrameWritten 是帧区 [0, Plan->Bytes) 里不是哨兵的字数（执行层数到一个即可停，
//   只分 0 与非 0）；TailWords / TailWritten 是尾段的字数与其中被写的字数；NewBits 是写回打开期间新置起的位。
//   次序：帧区全是哨兵 → NO_WRITE（写回没写，不能当厂商读法）；有新置起的位 → FIFO_FULL；校准按
//   RkgDispCalcWbCalibVerdict 定读法，两种都不是 → CALIB_BAD；常规取帧尾段被写 → TAIL_DIRTY；其余 OK。
//   *Polarity 是可以记下的极性结论：只在校准且回 OK 时为 VENDOR 或 TRM，其余一律 UNKNOWN（不记）。
uint32_t RkgDispCalcWbJudge (uint32_t Calib, uint32_t FrameWritten, uint32_t TailWords, uint32_t TailWritten,
                             uint32_t NewBits, uint32_t *Polarity);

// 原因码 → 固定英文名（日志用，不分配内存）；不认识的码返回 "unknown"。
const char *RkgDispCalcWbWhyName (uint32_t Why);

// ---- 执行层的门禁与参数核对（纯函数，主机单测同一份） ---------------------------------------------------------

// Escape 0xE10 的 Op 与显示口号（0 是第一个口、1 是第二个口）的核对。Op 不在 1～4 返回 RKG_DISP_WB_BAD_OP；
//   Port 越出端口表返回 RKG_DISP_WB_BAD_PORT；其余回 OK。入参结构的大小由码表在分发层核对，不在这里。
uint32_t RkgDispCalcWbArg (uint32_t Op, uint32_t Port);

// 取帧（与校准）的前提，按文档的次序逐个核对：适配器在 D0、显示上下文在、端口在出帧、该口至少一个图层打开、
//   vop_mmu 分页就绪、x 缩放极性已定。任一项不成立时回对应的原因码，全部成立回 OK。Port 越界回 BAD_PORT。
uint32_t RkgDispCalcWbGate (uint32_t Port, uint32_t InD0, uint32_t HasDisp, uint32_t PortLit, uint32_t LayerOn,
                            uint32_t MmuReady, uint32_t Polarity);

// 读出（Op 3）的区间核对：Offset 与 Bytes 都按 4 字节、Offset + Bytes 不越过缓冲、Bytes 不为 0，否则回
//   RKG_DISP_WB_READ_RANGE；Bytes 超过信封能装下的字节数（MaxBytes）时返回 RKG_DISP_WB_READ_SIZE；其余回 OK。
uint32_t RkgDispCalcWbReadRange (uint32_t Offset, uint32_t Bytes, uint32_t BufferBytes, uint32_t MaxBytes);
