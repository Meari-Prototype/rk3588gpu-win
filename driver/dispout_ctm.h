// dispout_ctm.h：色彩变换矩阵的纯函数——类型与大小核对、矩阵解成 Q16、3D 查找表与 1D 表的生成、恒等判定。
// 文档：DSP-HDR-CTM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的接口、矩阵的运算顺序与值域见 docs/display/hdr/color-transform/platform.md；
// 合成方法见同目录 design.md。
//
// 为什么放纯头：装表要访问 DMA 缓冲与 VOP2 寄存器，而"矩阵乘出来是多少、3D 表怎么打包、1D 表降到哪一项"
// 只是算术与位操作，放本头就能在电脑上核对（test/run-disp.ps1 的 hosttest_ctm）。
// 本头不包含 ntddk.h、rk3588gpu.h，可被主机自测直接包含。
#pragma once

#include "dispout_regs.h"   // uint32_t、端口号与 Gamma 表项的位布局

// ---- 结果码 ---------------------------------------------------------------------------------------------------------
// 0～6 与 dispout.h 的 RKG_DISP_RAMP_* 同值，入口按同一套说法写日志；7 是本模块新增的"值越界"。
#define RKG_DISP_CTM_OK          0u   // 核对通过，表已生成
#define RKG_DISP_CTM_DEFAULT     1u   // 类型 0、1：缺省斜坡，不算表
#define RKG_DISP_CTM_UNSUPPORTED 2u   // 类型 5：第 2 版矩阵，本批不支持
#define RKG_DISP_CTM_BAD_TYPE    3u   // 不是类型 4 的其它值
#define RKG_DISP_CTM_BAD_SIZE    4u   // DataSize 不是 49 204
#define RKG_DISP_CTM_BAD_DATA    5u   // 数据指针为空
#define RKG_DISP_CTM_BAD_ARG     6u   // 输出缓冲为空
#define RKG_DISP_CTM_BAD_VALUE   7u   // 矩阵或缩放是 NaN、无穷或超出 S15.16；1D 表里有 NaN、无穷或不在 [0, 1] 的值
// 8 起是执行层的结果码（dispout_ctm.c）。0～7 的纯函数结果码不变，日志与单测按同一张表取英文名。
#define RKG_DISP_CTM_BAD_PORT    8u   // 端口号越界
#define RKG_DISP_CTM_NO_BUFFER   9u   // 这个口没有 3D 表缓冲（分配失败或端口没报给系统）
#define RKG_DISP_CTM_NO_WINDOW   10u  // VOP2 主窗没映射
#define RKG_DISP_CTM_STANDBY     11u  // 口不在出帧（待机或没有像素时钟）：一笔不写，请求留着下一次点亮重装
#define RKG_DISP_CTM_CFG_TIMEOUT 12u  // 本口 CFG_DONE 没有在预算内自清
#define RKG_DISP_CTM_READBACK    13u  // 控制寄存器读回与写入不符
#define RKG_DISP_CTM_SWITCH_OFF  14u  // 开关 ColorTransform 不是 1：不分配、不访问 3D 表寄存器
#define RKG_DISP_CTM_SAME        15u  // 同一内容重装：没有写寄存器，只计数
#define RKG_DISP_CTM_OFF_OK      16u  // 表本来就没开，或已关掉
#define RKG_DISP_CTM_NO_MAPPING  17u  // vop_mmu 就绪，但缓冲的页没能映射到本口的自管 IOVA（页表没建或页表页分配失败）
#define RKG_DISP_CTM_REASONS     18u

// ---- 类型 4 的数据布局 -----------------------------------------------------------------------------------------------
// D3DKMDT_3x4_COLORSPACE_TRANSFORM：3×4 矩阵 48 字节、ScalarMultiplier 4 字节、LookupTable1D 4096 项各 3 个 float。
// 字段偏移与总长取自 shared/d3dukmdt.h 的结构定义，见 platform.md 的"3×4 变换的运算顺序与值域"。
#define RKG_DISP_CTM_SIZE_3X4        49204u   // 48 + 4 + 4096 × 12
#define RKG_DISP_CTM_MATRIX_FLOATS   12u      // ColorMatrix3x4[3][4]
#define RKG_DISP_CTM_SCALAR_WORD     12u      // ScalarMultiplier 在数据里的第 12 个 32 位字
#define RKG_DISP_CTM_LUT1D_WORD      13u      // LookupTable1D 在数据里的起始 32 位字（+0x34）
#define RKG_DISP_CTM_LUT1D_IN        4096u    // 系统送来 4096 项
#define RKG_DISP_CTM_LUT1D_OUT       1024u    // 现有 Gamma 表 1024 项

// ---- 3D 查找表 -------------------------------------------------------------------------------------------------------
// 网格边长按口取：第一个口是 VP2（17×17×17，4 913 项），第二个口是 VP1（9×9×9，729 项）。
// 缓冲长度 = (项数 + 1) / 2 × 16 字节，每两个表项打包成 4 个 32 位字，见 platform.md 的"VOP2 的 3D 查找表"。
#define RKG_DISP_CTM_GRID_9          9u
#define RKG_DISP_CTM_GRID_17         17u
#define RKG_DISP_CTM_ENTRIES_9       729u    // 9³
#define RKG_DISP_CTM_ENTRIES_17      4913u   // 17³
#define RKG_DISP_CTM_WORDS_9         1460u   // 729 项：365 对 × 4 字
#define RKG_DISP_CTM_WORDS_17        9828u   // 4 913 项：2 456 对 + 1 项，2 457 × 4 字

// 3D 表控制寄存器的块内偏移与两位。第一个口快照写回时这一项恒写 0（表关闭）。
#define RKG_DISP_CTM_3D_LUT_CTRL_OFF   0x10u
#define RKG_DISP_CTM_3D_LUT_MST_OFF    0x20u
#define RKG_DISP_CTM_3D_LUT_EN         0x00000001u   // cubic_lut_en，位 0
#define RKG_DISP_CTM_3D_LUT_UPDATE_EN  0x00000004u   // cubic_lut_update_en，位 2

// 12 位满量程与 Q16 的 1.0。
#define RKG_DISP_CTM_FULL12          4095u
#define RKG_DISP_CTM_ONE_Q16         65536u

// ---- 解成有符号定点的矩阵 -------------------------------------------------------------------------------------------
// Matrix 按行主序，Matrix[行][列]，第 3 列是偏移；Scalar 是 ScalarMultiplier。S15.16：1.0 = 65536，可为负、可大于 1
// （SDK 与文档没有限定值域，色域转换矩阵含负系数与大于 1 的系数）。
typedef struct _RKG_DISP_CTM_Q16 {
  int32_t Matrix[3][4];
  int32_t Scalar;
} RKG_DISP_CTM_Q16, *PRKG_DISP_CTM_Q16;

// ---- 执行层状态（dispout_ctm.c） ------------------------------------------------------------------------------------
// 每个口一块 3D 表缓冲，显示上下文建立时分配、停止与销毁时释放。缓冲由 VOP2 经 DMA 读，物理地址必须在 4 GiB 以下、
// 4 KiB 对齐；长度 = RkgDispCtmWords(Grid) × 4 字节。`3d_lut_mst` 写缓冲的扫描地址：vop_mmu 没就绪时是物理地址，
// 就绪后是本口在自管区的 IOVA（Iova 字段，缓冲的页映射进 VOP 的页表）。Matrix 是这个口最后一次装上的 Q16 矩阵，重装与"同一内容只计数"
// 都按它判。Valid = 1 表示缓存里有可装的请求；Identity = 1 表示缓存的请求是关表（口不在出帧时系统要求关表，
// 表还开着，等唤醒后关）；Pending = 1 表示上一次请求没有写进硬件（口在待机、口没有像素时钟，或提交失败），下一次
// 点亮、换模式或电源恢复再试。FailSeen/FailCount 按结果码去重与计数（位 = 1 << 结果码），同一原因只写第一次
// 日志，之后只加计数。字段只在 PASSIVE、持 Disp->Lock 时改；诊断只读。
typedef struct _RKG_DISP_CTM_PORT {
  void     *Va;                                  // 缓冲的内核虚拟地址；NULL = 没分配
  uint64_t  Pa;                                  // 缓冲的物理地址（未就绪时写 3d_lut_mst 的值）
  uint64_t  Iova;                                // 就绪后映射到的自管 IOVA（3d_lut_mst 写它）；0 = 还没映射
  uint32_t  Size;                                // 字节数
  uint32_t  Words;                               // 32 位字数
  uint32_t  Grid;                                // 网格边长：9 或 17
  uint32_t  Allocated;                           // 1 = 缓冲已分配
  uint32_t  Available;                           // 1 = 这个口的 CTM 可用（分配成功且端口在 PortMask 里）
  uint32_t  On;                                  // 1 = 3D 表使能位装着
  uint32_t  Valid;                               // 1 = Matrix 里有可装的矩阵
  uint32_t  Identity;                            // 1 = 缓存的请求是关表
  uint32_t  Pending;                             // 1 = 上一次请求没有写进硬件，等下一次事件重试
  uint32_t  StoreCount;                          // 口不在出帧时只缓存、没有写硬件的请求次数（第一次写日志）
  uint32_t  LastResult;                          // 最后一次结果码（RKG_DISP_CTM_*）
  uint32_t  InstallCount;                        // 真正写了寄存器的装表次数
  uint32_t  SameCount;                           // 同一内容、没有写寄存器的装表次数
  uint32_t  SameLogged;                          // 1 = "同一内容只计数"那一行已经写过
  uint32_t  ReinstallCount;                      // 事件触发的重装次数（内容相同也写）
  uint32_t  ReinstallLogged;                     // 1 = 事件重装的第一行已经写过
  uint32_t  FailSeen;                            // 结果码位图
  uint32_t  FailCount[RKG_DISP_CTM_REASONS];     // 每个结果码的总次数
  RKG_DISP_CTM_Q16 Matrix;                       // 最后一次装上的 Q16 矩阵
} RKG_DISP_CTM_PORT, *PRKG_DISP_CTM_PORT;

typedef struct _RKG_DISP_CTM {
  uint32_t           Enable;                     // Parameters\ColorTransform：只有 1 才分配、才访问 3D 表寄存器
  RKG_DISP_CTM_PORT  Port[RKG_DISP_PORT_COUNT];
} RKG_DISP_CTM, *PRKG_DISP_CTM;

// Check：按（类型，DataSize，数据指针）判可用与拒因，返回 RKG_DISP_CTM_*。
// 顺序固定：类型 → 数据指针 → DataSize。类型 0、1 不看数据；类型 5 不支持；类型 2、3 与其它值不是矩阵。
uint32_t RkgDispCtmCheck(uint32_t Type, uint64_t DataSize, const void *Data);

// DecodeMatrix：把 12 个矩阵元素与 ScalarMultiplier 解成 S15.16。任何一项是 NaN、无穷或绝对值不小于 32768 时返回 0，
// Out 一个字段都不写，*BadWord（可空）写第一个被拒的 32 位字下标（0～11 矩阵、12 ScalarMultiplier）。
// Data 指向类型 4 的数据缓冲，Data 或 Out 为空时返回 0（不写 *BadWord）。
uint32_t RkgDispCtmDecodeMatrix(const void *Data, RKG_DISP_CTM_Q16 *Out, uint32_t *BadWord);

// Grid：按端口给网格边长，第一个口 17、第二个口 9，其它端口返回 0。
// Words：按网格边长给 3D 表缓冲的 32 位字数；边长不是 9 或 17 时返回 0。
uint32_t RkgDispCtmGrid(uint32_t Port);
uint32_t RkgDispCtmWords(uint32_t Grid);

// Build3D：按网格边长生成整张 3D 表，写 Words(Grid) 个 32 位字。网格点按 i / (Grid − 1) 均匀划分，
// 每项按 out = Scalar × (M × [r, g, b, 1]) 有符号求值并夹到 [0, 1]，量化成每通道 12 位。
// 项索引 = b × Grid² + g × Grid + r（R 变化最快）。参数为空或边长不对时返回 0，Out 一个字节都不写。
uint32_t RkgDispCtmBuild3D(const RKG_DISP_CTM_Q16 *Matrix, uint32_t Grid, uint32_t *Out);

// Build1D：把 LookupTable1D 的 4096 项降为 1024 项 10 位表，格式与 RkgDispCalcGammaRampToLut 的输出相同。
// 第 i 项取源表的第 i × 4095 / 1023 项（整数除法）。任何被取到的分量是 NaN、无穷或不在 [0, 1] 时返回 0，
// Out 一个字节都不写，*BadWord（可空）写那个分量在数据里的 32 位字下标（13 起）。Data 或 Out 为空时返回 0。
uint32_t RkgDispCtmBuild1D(const void *Data, uint32_t *Out, uint32_t *BadWord);

// CtmMst：按 vop_mmu 是否就绪选一个口 `3d_lut_mst` 的扫描地址。Ready = 0 时写缓冲的物理地址 Pa，
// Ready = 1 时写映射到的自管 IOVA。缓冲页的映射由调用者先做。Addr 为空时返回 0，不写。
uint32_t RkgDispCalcCtmMst(uint32_t Ready, uint64_t Pa, uint64_t Iova, uint64_t *Addr);

// IsIdentity：矩阵为单位矩阵、ScalarMultiplier 为 1.0 且 1024 项 1D 表为恒等斜坡时返回 1。
// 这时两张表都可以关闭，行为与没有色彩变换时相同。指针为空时返回 0。
uint32_t RkgDispCtmIsIdentity(const RKG_DISP_CTM_Q16 *Matrix, const uint32_t *Lut1024);

// SnapCtrl：返回 3D 表控制寄存器关表时的值：清掉 cubic_lut_en 与 cubic_lut_update_en，其它位保留。第一个口的快照
// 写回（RkgDispCtmSnapForceOff）与执行层关表都用它，保留其它位是为了不访问同一寄存器里别人的字段。
uint32_t RkgDispCtmSnapCtrl(uint32_t Ctrl);

// CtrlInstall：装表那一笔的控制寄存器值：置 cubic_lut_en 与 cubic_lut_update_en，其它位保留。
// CtrlIdle：提交生效之后的值：清 cubic_lut_update_en，其它位（含 cubic_lut_en）保留。厂商在没有颜色变化的提交里
// 清这一位 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16606-16618]。
// 更新位由软件置位与清位：硬件不自清（手册按电平写，厂商只由软件清，见 RkgDispCtmCtrlCheck 的依据）。
// CtrlCheck：提交之后的读回是否合格：cubic_lut_en 与 cubic_lut_update_en 都在；位 0、位 2 与硬件置起的状态位 8
// 以外的位与写前读数 Before 相同。位 8 可能已由硬件置起，不参与比较。合格返回 1。
uint32_t RkgDispCtmCtrlInstall(uint32_t Ctrl);
uint32_t RkgDispCtmCtrlIdle(uint32_t Ctrl);
uint32_t RkgDispCtmCtrlCheck(uint32_t Before, uint32_t Readback);

// PortAction：执行层对一次请求的处置。Live = 1 表示口在出帧（RkgDispColorPortState 回 LIVE）；WantOff = 1 表示请求关表；
// On = 1 表示表开着（出帧的口按寄存器，不出帧的口按软件记录）。
//   关表请求且表关着 → NOTHING（一笔不写，撤掉缓存的请求）；
//   口不在出帧 → STORE（一笔不写，只记待装，返回 RKG_DISP_CTM_STANDBY）；
//   其余 → WRITE（按厂商写序装表，或关表并提交）。
// Gamma 表与 3D 表对"口不在出帧"按同一个判定处置：待机的口不取影子寄存器，没有像素时钟的口 CFG_DONE 不会自清。
#define RKG_DISP_CTM_ACT_WRITE     0u
#define RKG_DISP_CTM_ACT_STORE     1u
#define RKG_DISP_CTM_ACT_NOTHING   2u
uint32_t RkgDispCtmPortAction(uint32_t Live, uint32_t WantOff, uint32_t On);

// ResultClass：执行层结果码在按目标入口的归类。OK = 装上、同一内容、已关或只记待装（请求留着，口恢复出帧后生效）；
// UNSUPPORTED = 缓冲或窗口不可用、开关为 0；FAIL = 其余（提交超时、读回不一致、值越界、参数错）。
#define RKG_DISP_CTM_CLASS_OK          0u
#define RKG_DISP_CTM_CLASS_UNSUPPORTED 1u
#define RKG_DISP_CTM_CLASS_FAIL        2u
uint32_t RkgDispCtmResultClass(uint32_t Result);

// Reason：结果码的英文名（日志与单测共用）。不认识的值返回 "unknown"。
const char *RkgDispCtmReason(uint32_t Result);
