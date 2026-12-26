// dispdiag.h：显示诊断的快照结构、两种读法的镜像输出结构与纯映射函数的原型。
// 文档：KMD-DIAG-DDIAG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的接口见 WDK km/dispmprt.h 的 DXGK_DISPLAY_DIAGNOSTICS_INTERFACE：非侵入读法每项
// DXGK_DISPLAYSTATE_NONINTRUSIVE 28 字节、侵入读法每项 DXGK_DISPLAYSTATE_INTRUSIVE 264 字节。本头不包含
// dispmprt.h：镜像结构按本驱动自己的写法定义，字段次序与大小与系统结构相同，内核侧（dispout_diag.c）用
// C_ASSERT 逐字段对齐；这样纯函数文件与主机单测都不依赖 Windows 头。
//
// 分两层（设计见 KMD-DIAG-DDIAG）：
//   * dispout_diag.c 的 RkgDispDiagCollect 只取本驱动已有的状态，填进 RKG_DISP_DIAG_SNAP；不做判定。
//   * dispout_diag_calc.c 的四个纯函数按快照计算两个读法要回的值；DDI 与 0xE04 第 2 版块调同一组函数。
// 快照里只有原始量：连接态、链路训练结果、开关与寄存器读数原值，取值的判定全部在纯函数里，单测才能逐行核对。
//
// 编译约束同 dispout_calc.h：不包含 ntddk.h / rk3588gpu.h，只用定宽整数，内核与主机单测（test/hosttest_disp.c
// 的 KMD-DIAG-DDIAG 组）编同一份。
#pragma once

#include "dispout_calc.h"   // uint32_t/int32_t、RKG_DISP_TGT_COUNT、RKG_DISP_TGT_DP、RKG_DISP_GAMMA_LUT_ENTRIES

// ---- 与 km/dispmprt.h 同值的取值（枚举名换成常量的原因见文件头） -----------------------------------------------------
// DXGK_DIAG_DISPLAY_CONNECTIVITY（dispmprt.h）
#define RKG_DISP_DIAG_CONN_UNINITIALIZED   0u
#define RKG_DISP_DIAG_CONN_NOT_CONNECTED   1u
#define RKG_DISP_DIAG_CONN_CONNECTED       2u

// DXGK_DIAG_BASIC_DISPLAY_TOPOLOGY（dispmprt.h）
#define RKG_DISP_DIAG_TOPO_UNINITIALIZED    0u
#define RKG_DISP_DIAG_TOPO_DIRECTLY         1u
#define RKG_DISP_DIAG_TOPO_INDIRECT_CONV    2u
#define RKG_DISP_DIAG_TOPO_INDIRECT_HUB     3u
#define RKG_DISP_DIAG_TOPO_INDIRECT         4u
#define RKG_DISP_DIAG_TOPO_UNKNOWN          5u

// DXGK_DIAG_DISPLAY_LINK_STATE（dispmprt.h）
#define RKG_DISP_DIAG_LINKSTATE_UNINITIALIZED   0u
#define RKG_DISP_DIAG_LINKSTATE_NOTAPPLICABLE   1u
#define RKG_DISP_DIAG_LINKSTATE_STABLE          2u
#define RKG_DISP_DIAG_LINKSTATE_FAILED          3u

// DXGK_DIAG_DISPLAY_MODE_SET（dispmprt.h）
#define RKG_DISP_DIAG_MODESET_UNINITIALIZED   0u
#define RKG_DISP_DIAG_MODESET_NO              1u
#define RKG_DISP_DIAG_MODESET_YES             2u

// DXGK_DIAG_DISPLAY_LID_STATE（dispmprt.h）
#define RKG_DISP_DIAG_LID_NOTAPPLICABLE   1u

// DXGK_DIAG_GETDISPLAYSTATE_SUBSTATUS_FLAGS（dispmprt.h）
#define RKG_DISP_DIAG_SUB_SUCCESS                 0x0u
#define RKG_DISP_DIAG_SUB_CAUSED_GLITCH           0x1u
#define RKG_DISP_DIAG_SUB_CHANGED_DISPLAY_STATE   0x2u
#define RKG_DISP_DIAG_SUB_MONITOR_NOT_CONNECTED   0x4u
#define RKG_DISP_DIAG_SUB_TIMEOUT                 0x8u
#define RKG_DISP_DIAG_SUB_ERROR_HARDWARE          0x10u
#define RKG_DISP_DIAG_SUB_ERROR_DRIVER            0x20u
#define RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND 0x40u

// DXGK_DIAG_MONITOR_STATE（dispmprt.h）
#define RKG_DISP_DIAG_MONITOR_UNINITIALIZED   0u
#define RKG_DISP_DIAG_MONITOR_READY           1u
#define RKG_DISP_DIAG_MONITOR_NOT_READY       2u

// DXGK_DIAG_DISPLAY_SCANOUT_STATE（dispmprt.h）
#define RKG_DISP_DIAG_SCANOUT_UNINITIALIZED   0u
#define RKG_DISP_DIAG_SCANOUT_DISABLED        1u
#define RKG_DISP_DIAG_SCANOUT_ACTIVE          2u
#define RKG_DISP_DIAG_SCANOUT_ACTIVE_BLACK    3u

// DXGK_DIAG_DISPLAY_SCANOUT_BUFFER_CRC（dispmprt.h）
#define RKG_DISP_DIAG_CRC_UNINITIALIZED   0u
#define RKG_DISP_DIAG_CRC_UNKNOWN         4u

// DXGK_DIAG_DISPLAY_HARDWARE_ERROR_STATE（dispmprt.h）
#define RKG_DISP_DIAG_ERR_UNINITIALIZED        0u
#define RKG_DISP_DIAG_ERR_NONE                 1u
#define RKG_DISP_DIAG_ERR_SCANOUT_UNDERFLOW    2u

// DXGK_DIAG_DISPLAY_HARDWARE_BANDWIDTH（dispmprt.h）
#define RKG_DISP_DIAG_BW_UNINITIALIZED   0u
#define RKG_DISP_DIAG_BW_SUFFICIENT      1u
#define RKG_DISP_DIAG_BW_LINK_LIMITED    2u
#define RKG_DISP_DIAG_BW_UNKNOWN         5u

// MAX_NUM_OF_GAMMA_SAMPLES_FOR_DIAGNOSTICS（dispmprt.h）
#define RKG_DISP_DIAG_GAMMA_SAMPLES   16u

// ---- 本驱动自己的链路种类（快照的输入，与系统的枚举无关） ------------------------------------------------------------
#define RKG_DISP_DIAG_LINK_TMDS   0u   // HDMI 的点对点 TMDS 链路：没有链路训练
#define RKG_DISP_DIAG_LINK_FRL    1u   // HDMI 2.1 的 FRL 链路（本驱动未实施，映射函数按快照的结果如实回答）
#define RKG_DISP_DIAG_LINK_DP     2u   // 目标 2 的 DP 链路

// ---- 快照（每个目标一份，由 dispout_diag.c 在 Disp->Lock 里拷贝、放锁后补寄存器读数） -------------------------------
// 字段都是原始量：连接态、训练结果、开关、寄存器与 DPCD 的读数。任何"算成枚举值"的步骤不在这里。
// 伽马 LUT 只放侵入读法要采样的原始 1024 项：非侵入读法一份都不拷。
typedef struct _RKG_DISP_DIAG_SNAP {
  uint32_t Target;            // 系统给的 VidPnTargetId；≥ RKG_DISP_TGT_COUNT 时其余字段没有意义
  uint32_t InPortMask;        // PortMask 含这个目标的那一位（目标 2 是 bit2）
  uint32_t Connected;         // Tgt[t].Connected（热插拔去抖后的连接态）
  uint32_t EdidValid;         // Tgt[t].EdidValid
  uint32_t LinkKind;          // RKG_DISP_DIAG_LINK_*
  // HDMI 一侧的链路训练结果。本驱动只实施 TMDS，这两项取 0；FRL 实施之后由训练路径填。
  uint32_t FrlTrained;        // 1 = FRL 链路训练完成
  uint32_t FrlOk;             // 1 = FRL 训练通过（通道全部就绪）
  // DP 一侧的缓存（Disp->DpTgt.Dp）
  uint32_t DpCapsValid;       // 1 = DPCD 能力已读到并解析成功
  uint32_t DpDownstreamPort;  // DPCD 0x005 的 bit0（DOWNSTREAMPORT_PRESENT）：1 = 下游是转换器
  uint32_t DpTrained;         // 1 = 当前链路训练完成
  uint32_t DpLanes;           // 当前链路通道数
  uint32_t DpRateKhz;         // 当前链路每通道速率（kHz）
  uint32_t DpClockKhz;        // 当前时序的像素时钟（kHz）
  uint32_t DpBitsPerPixel;    // 每像素位数：8 位 RGB 为 24，10 位 RGB 为 30（与 RkgDpCalcBandwidthOk 的口径相同）
  uint32_t DpStreamOn;        // 1 = 视频流已打开（与 HDMI 的 VpLit 同一含义）
  uint8_t  DpLinkStatus[6];   // 最近一次读到的 DPCD 0x202～0x207
  // 模式设置与口状态
  uint32_t SetTimingValid;    // Tgt[t].SetTimingValid
  uint32_t SetTimingActive;   // Tgt[t].SetTimingActive
  uint32_t PortPowerOff;      // Disp->Mon.PortPowerOff[口]（目标 2 为 0）
  uint32_t VpLit;             // 1 = 视频口在出图（0xE04 的 Lit 判据：RkgDispVpLit）
  uint32_t EnabledLayers;     // 本口使能的图层数；0 = 只有背景色
  uint32_t IntRaw;            // VP 的 INT_RAW 原值（bit4 = POST_BUF_EMPTY）
  uint32_t RegsRead;          // 1 = 上面两个寄存器读数已读；0 = 适配器不在 D0，没有读
  // 0xE04 已有的链路记录
  uint32_t CharRateKhz;       // 当拍生效模式的字符率（kHz）
  uint32_t LinkMaxKhz;        // 这台 EDID 算出的链路上限（kHz）
  uint32_t LinkWhy;           // 上面那个上限的来源（RKG_DISP_EDID_LINK_WHY_*）
  // 侵入读法的现场读数
  uint32_t DpcdSetPowerValid; // 1 = DPCD 0x600 读到了
  uint32_t DpcdSetPower;      // DPCD 0x600 的原值（1 = D0）
  // 颜色
  uint32_t GammaValid;        // 1 = TgtGammaCount 非 0（这个目标设过伽马）
  uint32_t Gamma[RKG_DISP_GAMMA_LUT_ENTRIES];   // 1024 项原值（每项 10 位，取低 10 位）
  uint32_t CtmValid;          // 1 = Ctm 是这个目标生效的颜色变换
  int32_t  Ctm[3][4];         // 生效的颜色变换（S15.16）；第四列是常量偏移，判定只用前 3 列
} RKG_DISP_DIAG_SNAP, *PRKG_DISP_DIAG_SNAP;

// ---- 非侵入读法的镜像（28 字节，对应 DXGK_DISPLAYSTATE_NONINTRUSIVE） -----------------------------------------------
// VidPnTargetId 由系统预填，映射函数不改它；没接显示器时映射函数也不改其后各字段。
typedef struct _RKG_DISP_DIAG_NONINTR {
  uint32_t VidPnTargetId;
  uint32_t DisplayConnectivity;
  uint32_t DisplayLidState;
  uint32_t DisplayTopology;
  uint32_t DisplayLinkState;
  uint32_t DisplayModeSet;
  uint32_t ReturnSubStatus;
} RKG_DISP_DIAG_NONINTR, *PRKG_DISP_DIAG_NONINTR;

// ---- 侵入读法的镜像（264 字节，对应 DXGK_DISPLAYSTATE_INTRUSIVE） ---------------------------------------------------
// 三个通道各 16 个采样加 3×3 颜色矩阵（228 字节，对应 DXGK_DIAG_DISPLAY_SAMPLED_GAMMA）。系统的字段是 float；
// 本驱动内核不做浮点，按 IEEE 754 单精度位型存成 uint32_t（写法同 dispout_mpo.h 的 RKG_DISP_MPO_STRETCH_8_BITS）。
typedef struct _RKG_DISP_DIAG_GAMMA {
  uint32_t Red[RKG_DISP_DIAG_GAMMA_SAMPLES];
  uint32_t Green[RKG_DISP_DIAG_GAMMA_SAMPLES];
  uint32_t Blue[RKG_DISP_DIAG_GAMMA_SAMPLES];
  uint32_t ColorMatrix[3][3];
} RKG_DISP_DIAG_GAMMA, *PRKG_DISP_DIAG_GAMMA;

// 扫描缓冲内容（12 字节，对应 DXGK_DIAG_SCANOUT_BUFFER_CONTENT）。
typedef struct _RKG_DISP_DIAG_BUFFER_CONTENT {
  uint32_t ScanoutBufferCrc;
  int32_t  MinPixelValue;
  int32_t  MaxPixelValue;
} RKG_DISP_DIAG_BUFFER_CONTENT, *PRKG_DISP_DIAG_BUFFER_CONTENT;

typedef struct _RKG_DISP_DIAG_INTR {
  uint32_t VidPnTargetId;
  uint32_t MonitorState;
  uint32_t DisplayScanoutState;
  RKG_DISP_DIAG_GAMMA DisplaySampledGamma;
  RKG_DISP_DIAG_BUFFER_CONTENT DisplayBufferContent;
  uint32_t DisplayErrorState;
  uint32_t DisplayBandwidth;
  uint32_t ReturnSubStatus;
} RKG_DISP_DIAG_INTR, *PRKG_DISP_DIAG_INTR;

// 大小与偏移都与系统的结构相同（64 位指针下的布局）。内核侧的 dispout_diag.c 另有逐字段对 dispmprt.h 的断言，
// 本头只保证自己的布局。
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DIAG_NONINTR) == 28, "RKG_DISP_DIAG_NONINTR is 28 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DIAG_GAMMA) == 228, "RKG_DISP_DIAG_GAMMA is 228 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DIAG_BUFFER_CONTENT) == 12, "RKG_DISP_DIAG_BUFFER_CONTENT is 12 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DIAG_INTR) == 264, "RKG_DISP_DIAG_INTR is 264 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_DIAG_INTR, DisplaySampledGamma) == 12,
                      "intr sampled gamma at 12");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_DIAG_INTR, DisplayBufferContent) == 240,
                      "intr buffer content at 240");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_DIAG_INTR, DisplayErrorState) == 252,
                      "intr error state at 252");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_DIAG_INTR, DisplayBandwidth) == 256, "intr bandwidth at 256");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_DIAG_INTR, ReturnSubStatus) == 260, "intr substatus at 260");

// ---- 纯映射函数（dispout_diag_calc.c） -------------------------------------------------------------------------------
// 把 V / Max 写成 float 位型：0 → 0、Max → 0x3F800000，其余按有理数就近舍入、偶数优先。Max 为 0 时返回 0。
uint32_t RkgDispDiagUnitFloatBits(uint32_t Value, uint32_t Max);

// 三个通道按同一条下标取伽马采样的位型。Lut 为空或 Entries 为 0 表示这个目标没设过伽马，按 1024 项的恒等 LUT
// 取值；否则按 Lut 的前 Entries 项取值（本驱动的 LUT 只有 1024 项，调用方只传 0 或 1024）。CtmQ16 为空表示没有
// 生效的颜色变换，写单位矩阵；非空时取 3×4 矩阵左上角的 3×3，每项按 S15.16 换算成 float 位型。
void RkgDispDiagSampleGamma(const uint32_t *Lut, uint32_t Entries, const int32_t *CtmQ16, RKG_DISP_DIAG_GAMMA *Out);

// 按 KMD-DIAG-DDIAG 的字段表填非侵入读法的一项。越界的目标号只写子状态；
// 没接显示器的目标只写连接态。
void RkgDispDiagMapNonIntrusive(const RKG_DISP_DIAG_SNAP *Snap, RKG_DISP_DIAG_NONINTR *Out);

// 按同一张字段表填侵入读法的一项。越界的目标号只写子状态；没接显示器的目标只写子状态 MONITOR_NOT_CONNECTED。
void RkgDispDiagMapIntrusive(const RKG_DISP_DIAG_SNAP *Snap, RKG_DISP_DIAG_INTR *Out);

// ---- 接口的版本与大小判定（纯函数，内核与主机单测编同一份） -----------------------------------------------------------
// 系统在每次启动适配器时以 Version = 1、Size = 48（0x30）查询 GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE。交出之后系统
// 核三项：驱动写回的 Interface->Size 必须正好是 48（"不小于"不行），两个读法的指针都非空，InterfaceDereference 非空。
// 判定的次序就是下面函数的次序：没有显示上下文 → 版本不是 1 → 接口缓冲为空或小于 48。回码与日志由 dispout_diag.c 写。
#define RKG_DISP_DIAG_IFACE_VERSION_1   1u
#define RKG_DISP_DIAG_IFACE_SIZE_V1     48u

typedef enum _RKG_DISP_DIAG_IFACE_VERDICT {
  RKG_DISP_DIAG_IFACE_OK = 0,        // 可以交出版本 1，返回 STATUS_SUCCESS
  RKG_DISP_DIAG_IFACE_NO_DISPLAY,    // 没有显示上下文（仅渲染档或 MCDM 档），返回 STATUS_NOT_SUPPORTED
  RKG_DISP_DIAG_IFACE_BAD_VERSION,   // 版本不是 1，返回 STATUS_NOT_SUPPORTED
  RKG_DISP_DIAG_IFACE_BAD_BUFFER     // 接口缓冲为空或小于 48 字节，返回 STATUS_INVALID_PARAMETER
} RKG_DISP_DIAG_IFACE_VERDICT;

// HasDisplay：适配器有显示上下文；Version、Size：系统给的两个入参；BufferNull：接口缓冲为空。四个入参都按原值比较，
// 不做范围钳位。没有显示上下文时版本与大小都不再判：没有对象的版本协商没有意义，系统也只记这一条。
static __inline RKG_DISP_DIAG_IFACE_VERDICT
RkgDispDiagIfaceVerdict (uint32_t HasDisplay, uint32_t Version, uint32_t Size, uint32_t BufferNull)
{
  if (HasDisplay == 0u) {
    return RKG_DISP_DIAG_IFACE_NO_DISPLAY;
  }
  if (Version != RKG_DISP_DIAG_IFACE_VERSION_1) {
    return RKG_DISP_DIAG_IFACE_BAD_VERSION;
  }
  if (BufferNull != 0u || Size < RKG_DISP_DIAG_IFACE_SIZE_V1) {
    return RKG_DISP_DIAG_IFACE_BAD_BUFFER;
  }
  return RKG_DISP_DIAG_IFACE_OK;
}
