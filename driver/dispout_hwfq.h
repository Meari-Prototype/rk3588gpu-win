// dispout_hwfq.h：硬件翻转队列的纯函数——开关、声明、到时、简单判定、提交、帧开始时的选择、取消、
// 翻页日志的环、已显示一笔的分类与上报。文档：DSP-SCAN-HWFQ
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的规则见微软的 hardware-flip-queue.md、querying-wddm-feature-support-and-enablement.md 与
// d3dkmddi.h 的 DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3、DXGK_SETVIDPNSOURCEADDRESS_OUTPUT_FLAGS、
// DXGK_FLIPQUEUE_LOG_ENTRY；VOP2 只能深一级排队，队列由驱动维护。
// 本头只用 stdint.h 的类型，不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h，因此能进主机自测（test/run-disp.ps1 的
// hosttest_hwfq）。内核侧的队列与寄存器访问在 dispout_hwfq.c，不在这里声明。
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
// 本头不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h：主机自测与内核都能直接包含。
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 常量 -------------------------------------------------------------------------------------------------------------
// 声明 = 判定结果且 Ready 为 1。Ready 为 0 时判定仍然做，但不向系统报告 MaxHwQueuedFlips：构建到一半的驱动包
// 因此不会收到带目标时刻的翻页。五个 DDI、队列、回放、翻页日志、类型 18 的上报与取消都已就绪，这里取 1。
#define RKG_HWFQ_READY       1u
#define RKG_HWFQ_DEPTH       8u    // 每源每层的队列深度，也是声明的 MaxHwQueuedFlips
#define RKG_HWFQ_LAYERS      3u    // 每源三层：桌面层与两个叠加层
#define RKG_HWFQ_SOURCES     3u    // 两个 HDMI 源与目标 2 的源
#define RKG_HWFQ_POOL        24u   // 每源的项目池：每层深度 × 层数
#define RKG_HWFQ_MAX_PUSH    16u   // 下一次帧起点落在现在之前时，最多按整帧往后推的帧数
#define RKG_HWFQ_UNKNOWN     0u    // 帧起点未知
#define RKG_HWFQ_KNOWN       1u    // 帧起点已知

// 下一次帧起点、到时的取值：0 表示未知。时刻的单位是 KeQueryPerformanceCounter 的计数，
// 系统用它传 TargetFlipTime 并按它读回实际帧时刻（hardware-flip-queue.md 的"时刻单位"一节）。
#define RKG_HWFQ_TIME_UNKNOWN 0ull

// ---- 性能计数的单位 ---------------------------------------------------------------------------------------------------
// 系统的 TargetFlipTime、帧开始计数与帧长都是 KeQueryPerformanceCounter 的计数（开发板上 24 MHz，1 个计数约 41.7 ns）；
// 垂直同步的时钟与扫描行估算另用 100 ns 的中断时间（KeQueryInterruptTimePrecise），是另一把尺子。纯函数的时间参数
// 一律用下面这个只含一个 64 位成员的结构，取值一律经 RkgHwfqQpc 写明单位：把裸的 uint64_t（例如 100 ns 的取值）
// 直接传给这些参数编译不过，两种单位因此不会混用。
typedef struct _RKG_HWFQ_QPC {
  uint64_t Count;   // 计数；0 表示未知（RKG_HWFQ_TIME_UNKNOWN）
} RKG_HWFQ_QPC, *PRKG_HWFQ_QPC;

static __inline RKG_HWFQ_QPC
RkgHwfqQpc (uint64_t Count)
{
  RKG_HWFQ_QPC Qpc;

  Qpc.Count = Count;
  return Qpc;
}

// 中断目标的 UINT64_MAX：此后不需要中断。内核态没有 <stdint.h> 的 UINT64_MAX，用取反写。
#define RKG_HWFQ_TARGET_NONE (~(uint64_t)0)

// 清空时"全部源"的源号：三个源的队列一起清。与源的取值（0～2）不重叠。
#define RKG_HWFQ_FLUSH_ALL 0xFFFFFFFFu

// DXGK_SETVIDPNSOURCEADDRESS_OUTPUT_FLAGS 的取值（d3dkmddi.h，WDDM 3.0 起）：PrePresentNeeded 位 0、
// HwFlipQueueDrainNeeded 位 1、HwFlipQueueDrainAllPlanes 位 2、HwFlipQueueDrainAllSources 位 3。
// 本模块只写三个值：0、0x2（翻转队列要清空）、0x6（要清空全部平面）。
#define RKG_HWFQ_FLAGS_NONE   0x0u
#define RKG_HWFQ_FLAGS_FULL   0x2u
#define RKG_HWFQ_FLAGS_BUSY   0x6u

// ---- 开关 -------------------------------------------------------------------------------------------------------------
// 开关只在驱动加载时读一次。返回 0 或 1；Invalid（可空）置 1 表示给了 0、1 以外的值，调用方按 0 处理并写一行 W。
uint32_t RkgHwfqCalcSwitch(uint32_t Present, uint32_t Value, uint32_t *Invalid);

// ---- 声明与挂表 -------------------------------------------------------------------------------------------------------
// 声明的原因码。判定按下面的次序给第一个不成立的原因；全部成立时为 NONE，函数返回 RKG_HWFQ_DEPTH，
// 否则返回 0。
#define RKG_HWFQ_DECLARE_NONE    0u   // 声明
#define RKG_HWFQ_DECLARE_LEVEL   1u   // 级别低于 3.0
#define RKG_HWFQ_DECLARE_SWITCH  2u   // 开关不是 1
#define RKG_HWFQ_DECLARE_HWSCH   3u   // 硬件调度没有生效
#define RKG_HWFQ_DECLARE_OS      4u   // 系统不允许 DXGK_FEATURE_HWFLIPQUEUE
#define RKG_HWFQ_DECLARE_MPO     5u   // 没有多平面叠加能力
#define RKG_HWFQ_DECLARE_DISP    6u   // 没有显示上下文
#define RKG_HWFQ_DECLARE_READY   7u   // 本模块尚未就绪（RKG_HWFQ_READY 为 0）
#define RKG_HWFQ_DECLARE_REASONS 8u

// 声明判定：六项条件都成立且 Ready 为 1 时回 8，否则返回 0。Reason（可空）写原因码。
uint32_t RkgHwfqCalcDeclare(uint32_t Level, uint32_t Switch, uint32_t HwSchActive, uint32_t OsAllows,
                            uint32_t MpoCapsOn, uint32_t HaveDisp, uint32_t Ready, uint32_t *Reason);

// 原因码的英文名（日志与单测共用）。NONE 回 "declared"，不认识的值返回 "unknown"。
const char *RkgHwfqCalcDeclareName(uint32_t Reason);

// 挂表判定：级别不低于 30 且开关为 1 时挂本模块的五个 DDI。
uint32_t RkgHwfqCalcHook(uint32_t Level, uint32_t Switch);

// ---- 帧起点与到时 -----------------------------------------------------------------------------------------------------
// 下一次帧起点 = 上一次帧起点 + 帧长。落在现在之前时按整帧往后推，最多推 RKG_HWFQ_MAX_PUSH 帧。
// 帧长未知（0）、上一次帧起点未知（0）或相加回绕时返回 RKG_HWFQ_UNKNOWN，*NextFs 写 RKG_HWFQ_TIME_UNKNOWN。
// 推 RKG_HWFQ_MAX_PUSH 帧之后仍不晚于现在时按计算的值返回：调用方据此判到时，不把队列停止响应。
uint32_t RkgHwfqCalcNextFs(RKG_HWFQ_QPC LastFs, RKG_HWFQ_QPC Period, RKG_HWFQ_QPC Now, RKG_HWFQ_QPC *NextFs);

// 一项是否到时。帧起点已知时 TargetFlipTime ≤ 下一次帧起点；帧起点未知时 TargetFlipTime ≤ 现在。
// 理由：现在写进影子寄存器的一笔在下一次帧起点生效，生效时刻不早于目标时刻即满足"可以在目标时刻之后显示"。
uint32_t RkgHwfqCalcDue(RKG_HWFQ_QPC Target, RKG_HWFQ_QPC LastFs, RKG_HWFQ_QPC Period, RKG_HWFQ_QPC Now);

// ---- 简单与复杂 -------------------------------------------------------------------------------------------------------
typedef struct _RKG_HWFQ_RECT {
  uint32_t Left;
  uint32_t Top;
  uint32_t Right;
  uint32_t Bottom;
} RKG_HWFQ_RECT, *PRKG_HWFQ_RECT;

// 一层平面的配置快照。简单翻页的判定只比这些字段；分配的标识（AllocId）与地址不在其中：
// 换成另一块形状相同的分配仍是简单翻页。
typedef struct _RKG_HWFQ_PLANE_CFG {
  uint32_t      PlaneCount;        // 本次调用的平面数
  uint32_t      Enabled;           // 平面 InputFlags 的 Enabled 位
  uint32_t      InputFlags;        // 平面 InputFlags 的原值
  uint32_t      AttrFlags;         // PlaneAttributes.Flags
  RKG_HWFQ_RECT SrcRect;
  RKG_HWFQ_RECT DstRect;
  RKG_HWFQ_RECT ClipRect;
  uint32_t      Rotation;          // D3DKMDT_ROTATION 的原值
  uint32_t      Blend;             // D3DKMDT_COMPOSITION_BLEND 的原值
  uint32_t      ColorSpaceType;    // D3DDDI_COLOR_SPACE_TYPE 的原值
  uint32_t      StretchQuality;    // D3DKMDT_STRETCH_QUALITY 的原值
  uint32_t      SdrWhiteLevel;     // DXGK_PLANE_ATTRIBUTES 的 SDRWhiteLevel
  uint32_t      AllocId;           // 分配标识，仅供日志；判定不比它
  uint32_t      AllocWidth;        // 分配的宽、高、行距、格式与布局（RkgAllocQueryFlip 的只读快照）
  uint32_t      AllocHeight;
  uint32_t      AllocPitch;
  uint32_t      AllocFormat;
  uint32_t      AllocLayout;
  uint32_t      Duration;          // 调用的 Duration，0 表示系统没有给
  uint32_t      PostComposition;   // 1 = 调用带 pPostComposition
  uint32_t      HdrMetaData;       // 1 = 调用带 pHDRMetaData
} RKG_HWFQ_PLANE_CFG, *PRKG_HWFQ_PLANE_CFG;

// 简单翻页：只有一个平面、平面开着，且与这一层最后收下的配置逐项相同（矩形、旋转、混合、颜色空间、
// 拉伸质量、白电平、属性标志、平面输入标志、分配的形状、Duration），没有合成后参数与 HDR 元数据。
// Prev 与 Cur 为空时返回 0。
uint32_t RkgHwfqCalcSimple(const RKG_HWFQ_PLANE_CFG *Prev, const RKG_HWFQ_PLANE_CFG *Cur);

// ---- 第 3 版入口的判定 -------------------------------------------------------------------------------------------------
// 入口的处置。PASS_THROUGH 交本体，入口与没有声明时逐字相同；IMMEDIATE 立即交本体；
// ENQUEUE 入队；RETRY_BUSY 与 RETRY_FULL 返回 STATUS_RETRY。
#define RKG_HWFQ_ACT_PASS_THROUGH 0u
#define RKG_HWFQ_ACT_IMMEDIATE    1u
#define RKG_HWFQ_ACT_ENQUEUE      2u
#define RKG_HWFQ_ACT_RETRY_BUSY   3u
#define RKG_HWFQ_ACT_RETRY_FULL   4u

// 判定的原因码，用于日志（每源每原因只写第一次）与单测。
#define RKG_HWFQ_WHY_NONE        0u
#define RKG_HWFQ_WHY_NOT_DECLARED 1u
#define RKG_HWFQ_WHY_TABLE       2u
#define RKG_HWFQ_WHY_FROZEN      3u
#define RKG_HWFQ_WHY_QUEUE_BUSY  4u
#define RKG_HWFQ_WHY_QUEUE_FULL  5u
#define RKG_HWFQ_WHY_REASONS     6u

// 判定的输入。TableOk 为 0 表示读不出平面表（空表、空平面指针、超过 3 个平面、源号越界）；
// QueueBusy 表示本源任一层的队列不空；InvolvedEmpty 表示本次涉及的各层队列都空；
// LayerQueued 是简单翻页涉及的那一层的项数。
typedef struct _RKG_HWFQ_SUBMIT_IN {
  uint32_t Declared;
  uint32_t TableOk;
  uint32_t Frozen;
  uint32_t Complex;
  uint32_t QueueBusy;
  uint32_t InvolvedEmpty;
  uint32_t LayerQueued;
  uint32_t Due;
} RKG_HWFQ_SUBMIT_IN, *PRKG_HWFQ_SUBMIT_IN;

typedef struct _RKG_HWFQ_SUBMIT_OUT {
  uint32_t Action;
  uint32_t OutputFlags;
  uint32_t Reason;
} RKG_HWFQ_SUBMIT_OUT, *PRKG_HWFQ_SUBMIT_OUT;

// 提交判定，次序见 design.md 的"DSP-SCAN-HWFQ-SUB"：未声明、读不出平面表、冻结都交本体；复杂翻页而
// 本源某层队列不空时回重试（0x6）；简单翻页而该层队列已满时回重试（0x2）；涉及的各层队列都空且到时
// 立即交本体；其余入队。In 为空时按交本体处理。返回值与 Out->Action 相同，Out 可空。
uint32_t RkgHwfqCalcSubmit(const RKG_HWFQ_SUBMIT_IN *In, RKG_HWFQ_SUBMIT_OUT *Out);

// 处置与原因码的英文名（日志与单测共用）。
const char *RkgHwfqCalcActionName(uint32_t Action);
const char *RkgHwfqCalcReasonName(uint32_t Reason);

// ---- 入队时保存的一次调用 -----------------------------------------------------------------------------------------------
// VOP2 只能深一级排队：系统提前送来的未来帧由驱动留到目标时刻，进队列时把整次调用存成下面这份定长数据，回放时
// 再按它搭回系统结构与平面表。快照里的指针一律换成"有没有"与所指的内容，因此能放进非分页的池，也能进主机自测。
#define RKG_HWFQ_HDR_MAX 64u    // HDR 元数据内容的上限（已知的 HDR10 与静态元数据都在这以内）

// 一份 DXGK_PRIMARYCONTEXTDATA 的原值：上下文与分配句柄、段号与段地址。MMU 那一支的 MmuId 与虚拟地址与后两个
// 字段共用同一段存储，按原值保存即能原值交回。
typedef struct _RKG_HWFQ_CTX {
  uint64_t hContext;
  uint64_t hAllocation;
  uint32_t SegmentId;           // SegmentId / MmuId 的原值（16 位）
  uint64_t SegmentAddress;      // SegmentAddress / VirtualAddress 的原值
} RKG_HWFQ_CTX, *PRKG_HWFQ_CTX;

// 一份 DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3 的原值。脏矩形两项本体不读，快照里恒为 0。
typedef struct _RKG_HWFQ_ATTR {
  uint32_t      Flags;
  RKG_HWFQ_RECT SrcRect;
  RKG_HWFQ_RECT DstRect;
  RKG_HWFQ_RECT ClipRect;
  uint32_t      Rotation;
  uint32_t      Blend;
  uint32_t      ColorSpaceType;
  uint32_t      StretchQuality;
  uint32_t      SdrWhiteLevel;
  uint32_t      DirtyRectCnt;
  uint64_t      DirtyRects;
} RKG_HWFQ_ATTR, *PRKG_HWFQ_ATTR;

// 一份 DXGK_MULTIPLANE_OVERLAY_PLANE3 的原值，外加分配的形状（入口按分配记录取的只读快照）：简单翻页的判定要
// 比形状，分配取不到时 AllocValid 为 0，这一笔按复杂翻页处理。
typedef struct _RKG_HWFQ_PLANE_SNAP {
  uint64_t      PresentId;
  uint32_t      LayerIndex;
  uint32_t      InputFlags;
  uint32_t      OutputFlags;
  uint32_t      MaxImmediateFlipLine;
  uint32_t      ContextCount;    // 入队时的原值；重建时按本体的用法写 0 或 1
  uint32_t      CtxValid;        // 1 = ppContextData[0] 非空，Ctx 是那一份的原值
  RKG_HWFQ_CTX  Ctx;
  RKG_HWFQ_ATTR Attr;
  uint32_t      AllocValid;
  uint32_t      AllocId;         // 分配标识，仅供日志；简单判定不比它
  uint32_t      AllocWidth;
  uint32_t      AllocHeight;
  uint32_t      AllocPitch;
  uint32_t      AllocFormat;
  uint32_t      AllocLayout;
} RKG_HWFQ_PLANE_SNAP, *PRKG_HWFQ_PLANE_SNAP;

// 一份 DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION 的原值。
typedef struct _RKG_HWFQ_POST {
  uint32_t      Flags;
  RKG_HWFQ_RECT SrcRect;
  RKG_HWFQ_RECT DstRect;
  uint32_t      Rotation;
} RKG_HWFQ_POST, *PRKG_HWFQ_POST;

// 一份 DXGK_HDR_METADATA：类型、字节数与内容（最多 RKG_HWFQ_HDR_MAX 字节）。
typedef struct _RKG_HWFQ_HDR {
  uint32_t Type;
  uint32_t Size;
  uint8_t  Bytes[RKG_HWFQ_HDR_MAX];
} RKG_HWFQ_HDR, *PRKG_HWFQ_HDR;

// 一次调用的快照。TargetFlipTime 与 Duration 照系统给的原值；PostValid / HdrValid 记调用带不带这两项。
typedef struct _RKG_HWFQ_SNAP {
  uint64_t               TargetFlipTime;
  uint32_t               Source;
  uint32_t               InputFlags;
  uint32_t               PlaneCount;
  uint32_t               Duration;
  uint32_t               PostValid;
  RKG_HWFQ_POST          Post;
  uint32_t               HdrValid;
  RKG_HWFQ_HDR           Hdr;
  RKG_HWFQ_PLANE_SNAP    Plane[RKG_HWFQ_LAYERS];
} RKG_HWFQ_SNAP, *PRKG_HWFQ_SNAP;

// 收进快照：平面数超过 RKG_HWFQ_LAYERS、或 HDR 元数据超过 RKG_HWFQ_HDR_MAX 字节时返回 0（这一笔装不进定长存储，
// 调用方按复杂翻页立即交本体），其余返回 1。脏矩形的两项清 0：本体不读它们。指针与内容由调用方按系统结构填好。
uint32_t RkgHwfqCalcSnapTake(RKG_HWFQ_SNAP *Snap);

// 由快照重建一次调用的取值：ContextCount 按本体的用法写 0（没有上下文数据）或 1（有），脏矩形两项写 0，其余
// 字段不动。平面数超过 RKG_HWFQ_LAYERS 时返回 0。回放调它与本体同一个函数，所以"仿佛系统在目标时刻提交"。
uint32_t RkgHwfqCalcSnapBuild(RKG_HWFQ_SNAP *Snap);

// 快照里某一层的配置（简单翻页判定与"最近一次执行的配置"用）：这一层不在调用里时返回 0。PlaneCount 取调用的
// 平面数（关全部平面的调用为 0），Enabled 取该平面的输入标志。
uint32_t RkgHwfqCalcSnapCfg(const RKG_HWFQ_SNAP *Snap, uint32_t Layer, RKG_HWFQ_PLANE_CFG *Cfg);

// ---- 帧开始时的选择 ---------------------------------------------------------------------------------------------------
// 一项在队列里的样子。LayerMask 的位 L 表示该层参与；PresentId 按层记（未参与的层为 0），成组的复杂项
// 各层编号不同。编号与系统一致用 64 位（DXGK_FLIPQUEUE_LOG_ENTRY 与 DXGK_MULTIPLANE_OVERLAY_PLANE3 的
// PresentId 都是 64 位），驱动内部一路不截断。
typedef struct _RKG_HWFQ_ITEM {
  uint64_t TargetFlipTime;
  uint32_t LayerMask;
  uint32_t Complex;
  uint64_t PresentId[RKG_HWFQ_LAYERS];
} RKG_HWFQ_ITEM, *PRKG_HWFQ_ITEM;

// 一项在本帧的处置。
#define RKG_HWFQ_DEC_KEEP   0u   // 留在队列里
#define RKG_HWFQ_DEC_REPLAY 1u   // 本帧回放
#define RKG_HWFQ_DEC_CANCEL 2u   // 本帧记成已取消

// 帧开始时的选择。返回本帧回放的项目数。Decisions 由调用方给出，长度至少 Count。规则见 design.md 的
// "DSP-SCAN-HWFQ-EXEC"：
//   - Frozen 非 0 或 PendingTag 非 0（本源还有未生效的一笔）：全部 KEEP，本帧不回放；
//   - 队首是复杂项：到时且它涉及的每一层后面都有已到时的项时整项 CANCEL，其余项照第 3 步；
//     到时但不满足时本帧只回放它；没到时本帧不回放任何项；
//   - 每层取最后一项已到时的项回放，同层更早的已到时项 CANCEL；没到时的项 KEEP。
uint32_t RkgHwfqCalcSelect(const RKG_HWFQ_ITEM *Items, uint32_t Count, uint64_t NextFs,
                           uint32_t PendingTag, uint32_t Frozen, uint32_t *Decisions);

// ---- 记账与日志 -------------------------------------------------------------------------------------------------------
// 一笔记账要写的日志条目：每层一条。Timestamp 为 0 表示已取消（这一笔没有显示），非 0 是已显示的时间戳。
typedef struct _RKG_HWFQ_LOG_RET {
  uint32_t Layer;
  uint64_t PresentId;
  uint64_t Timestamp;
} RKG_HWFQ_LOG_RET, *PRKG_HWFQ_LOG_RET;

// 列出这一笔记账要写的日志条目：Mask 的每一层，编号非 0 的列一条（编号 0 的层是第 1 版翻页与模式切换，系统没有为
// 它们建翻页项）。Shown 为 0 时条目是已取消（Timestamp 0），否则 Timestamp 写 ShownAt。返回条数，至多 Max 条。
uint32_t RkgHwfqCalcRetire(uint32_t Mask, const uint64_t *Ids, uint32_t Shown, uint64_t ShownAt,
                           RKG_HWFQ_LOG_RET *Out, uint32_t Max);

// ---- 已显示一笔的判定 -------------------------------------------------------------------------------------------------
// 一笔已显示的翻页晚没晚、晚在哪一侧。两项各自成立，结果按位或：
//   - 系统交来晚（RKG_HWFQ_LATE_OS）：写入之后的第一次帧开始 FirstFs 晚于目标之后的第一次帧开始 Vt，即这一笔
//     到达时目标所在的那次帧开始已经过去，最早只能在 FirstFs 显示。系统按自己推算的节拍给目标时刻、又在上一笔的
//     完成上报之后才交来下一笔时就是这样，驱动无从提前。
//   - 驱动侧晚（RKG_HWFQ_LATE_DRIVER）：确认的那次帧开始晚于最早可以显示的那一帧（Vt 与 FirstFs 中较晚的一次）
//     半帧以上，即驱动没在可以显示的那一帧显示。统计行的 late 只计这一项。
// 判不了时返回 0（不计任何一项）：目标时刻、下一次帧开始或确认时刻不知道；帧长不知道或不在名义帧长的 ±1% 内；
// 目标远得算不出帧开始（回绕域）。判据与开发板实测见 docs/display/scanout/hw-flip-queue/design.md 的
// "DSP-SCAN-HWFQ-LATE" 一节。
#define RKG_HWFQ_LATE_DRIVER 1u   // 驱动侧晚
#define RKG_HWFQ_LATE_OS     2u   // 系统交来晚

// 名义帧长的容忍度：分子取 100，允许 99%～101%。
#define RKG_HWFQ_PERIOD_TOLERANCE 100u

// Target 目标时刻；FirstFs 写影子寄存器那一刻计算的下一次帧开始；Shown 生效确认那一次帧开始的计数；Period 节拍口
// 的帧长；Nominal 按正在扫的时序折算的名义帧长（0 = 不知道）。
uint32_t RkgHwfqCalcLate(RKG_HWFQ_QPC Target, RKG_HWFQ_QPC FirstFs, RKG_HWFQ_QPC Shown, RKG_HWFQ_QPC Period,
                         RKG_HWFQ_QPC Nominal);

// ---- 节拍口 -----------------------------------------------------------------------------------------------------------
// 节拍口：按源的目标位图，按端口 0、端口 1、目标 2 的次序取第一个就绪且没关停的目标。源的帧长与下一次帧起点按它
// 记的帧开始计数算。没有时返回 RKG_HWFQ_PACE_NONE。
#define RKG_HWFQ_PACE_NONE 0xFFFFFFFFu
uint32_t RkgHwfqCalcPacePort(uint32_t TargetMask, uint32_t ReadyMask, uint32_t OffMask);

// 帧开始时刻的取值（生效记账与回放两处用）：节拍口记的那一次帧开始优先，没有节拍口（PacePort 不在口号范围）
// 或它还没记下（PortFs 为 0）时取全局那一个。两个口与目标 2 的帧起点不同相，判晚要求写入时刻与已显示时刻与
// FirstFs 同一个相位，都经这里取。
RKG_HWFQ_QPC RkgHwfqCalcStamp(uint32_t PacePort, RKG_HWFQ_QPC PortFs, RKG_HWFQ_QPC Global);

// ---- 取消 -------------------------------------------------------------------------------------------------------------
// 一层一条取消请求：从编号不小于 PresentId 的那一项起，取消到这一层的队尾。编号 64 位，与系统一致。
typedef struct _RKG_HWFQ_CANCEL_REQ {
  uint32_t Layer;
  uint64_t PresentId;
} RKG_HWFQ_CANCEL_REQ, *PRKG_HWFQ_CANCEL_REQ;

typedef struct _RKG_HWFQ_CANCEL_OUT {
  uint64_t PresentIdCancelled[RKG_HWFQ_LAYERS];   // 每层被取走的第一项的编号，没有时为 0
  uint32_t Remove[RKG_HWFQ_POOL];                 // 每项是否移除（1 = 移除）；Count 不超过池
} RKG_HWFQ_CANCEL_OUT, *PRKG_HWFQ_CANCEL_OUT;

// 取消判定，返回移除的项数。已经写进影子寄存器、不在 Items 里的编号不受影响：请求的编号不大于它时，
// 只取消它后面那些项。成组的复杂项要求组内每一层都在请求里、且每层请求的编号不大于组内该层的编号，
// 才整组取消；否则整组保留，各层只取消组后面的项。层号不小于 RKG_HWFQ_LAYERS 的请求被忽略。
uint32_t RkgHwfqCalcCancel(const RKG_HWFQ_ITEM *Items, uint32_t Count,
                           const RKG_HWFQ_CANCEL_REQ *Req, uint32_t ReqCount,
                           RKG_HWFQ_CANCEL_OUT *Out);

// 平面指针为空的那一项在 Layers 里写这个值：核对据它认出"数组里有一项为空"。
#define RKG_HWFQ_LAYER_NONE 0xFFFFFFFFu

// 两个取消 DDI 的参数核对（CancelQueuedFlips 按一个平面调用：PlaneCount = 1、层号在 Layers[0]）。按下面的次序给
// 第一个不成立的原因码，BadLayer 写原因涉及的层号（与某一层无关时为 RKG_HWFQ_LAYER_NONE）。返回 1 = 参数可用。
#define RKG_HWFQ_CANCEL_WHY_NONE   0u   // 可用
#define RKG_HWFQ_CANCEL_WHY_ARGS   1u   // 入参结构为空（没有对象可写）
#define RKG_HWFQ_CANCEL_WHY_SOURCE 2u   // 源号越界
#define RKG_HWFQ_CANCEL_WHY_PLANES 3u   // 平面数为 0 或超过 3
#define RKG_HWFQ_CANCEL_WHY_ARRAY  4u   // 平面指针数组为空，或数组里某一项为空
#define RKG_HWFQ_CANCEL_WHY_LAYER  5u   // 层号越界
#define RKG_HWFQ_CANCEL_WHY_COUNT  6u

// 参数核对：Layers 是前 PlaneCount 个平面的层号（指针为空的项写 RKG_HWFQ_LAYER_NONE）；PlanesNull 非 0 表示
// ppPlanes 本身为空（此时不读 Layers）。Why 与 BadLayer 可空。
uint32_t RkgHwfqCalcCancelCheck(uint32_t Source, uint32_t PlaneCount, uint32_t PlanesNull,
                                const uint32_t *Layers, uint32_t *Why, uint32_t *BadLayer);

// 参数异常原因码的英文名（原因行与单测共用）。NONE 回 "none"，不认识的值返回 "unknown"。
const char *RkgHwfqCalcCancelWhyName(uint32_t Why);

// 取消日志的限频：前 RKG_HWFQ_CANCEL_LOG_FIRST 次逐条，此后每 RKG_HWFQ_CANCEL_LOG_EVERY 次一行（次数按源计）。
#define RKG_HWFQ_CANCEL_LOG_FIRST 8u
#define RKG_HWFQ_CANCEL_LOG_EVERY 256u

// 第 Calls 次（从 1 起）取消是否写一行。0 返回 0。
uint32_t RkgHwfqCalcCancelLogDue(uint32_t Calls);

// ---- 翻页日志 ---------------------------------------------------------------------------------------------------------
// 翻页日志是一个环形缓冲：写进当前下标，下标加一，等于项数时取 0。Entries 为 0 时返回 0。
uint32_t RkgHwfqCalcLogNext(uint32_t Index, uint32_t Entries);

// 日志缓冲核对的处置与原因码。
#define RKG_HWFQ_LOGBUF_ACCEPT 0u   // 收下新的缓冲
#define RKG_HWFQ_LOGBUF_RELEASE 1u  // 指针为空：释放（成功）
#define RKG_HWFQ_LOGBUF_REJECT 2u   // 拒绝：STATUS_INVALID_PARAMETER

#define RKG_HWFQ_LOGBUF_WHY_NONE    0u
#define RKG_HWFQ_LOGBUF_WHY_SOURCE  1u
#define RKG_HWFQ_LOGBUF_WHY_LAYER   2u
#define RKG_HWFQ_LOGBUF_WHY_ENTRIES 3u
#define RKG_HWFQ_LOGBUF_WHY_ARGS    4u   // 入参结构为空，没有对象可写
#define RKG_HWFQ_LOGBUF_WHY_REASONS 5u

// 日志缓冲核对：源号或层号不小于 3 时拒绝；指针为空时释放；指针非空而项数为 0 时拒绝；其余接受。
// Reason（可空）写原因码。
uint32_t RkgHwfqCalcLogBufferCheck(uint32_t Source, uint32_t Layer, uint32_t Entries, uint32_t PtrNull,
                                   uint32_t *Reason);

// 更新日志 DDI 的越界判定：源号或层号不小于 3 时返回 0（出参写 0 并写原因），否则返回 1。
uint32_t RkgHwfqCalcLogIndexOk(uint32_t Source, uint32_t Layer);

// 日志缓冲拒绝原因的名字（拒绝行与单测共用）。不认识的值返回 "unknown"。
const char *RkgHwfqCalcLogBufWhyName(uint32_t Reason);

// 一层的日志环：系统给的缓冲指针（内核侧是 DXGK_FLIPQUEUE_LOG_ENTRY*，纯侧按 64 位存）、项数、下一条要写的
// 下标，以及这一层自显示上下文建立以来给过没有可用的缓冲（Given）。指针为 0 表示没有缓冲：Given 为 0 时系统
// 还没给过；为 1 时给过、之后被释放（系统交来空指针，或清空时丢弃一支清掉了指针）。显示上下文在启动设备时
// 重建，所以 Given 按设备实例计。
typedef struct _RKG_HWFQ_LOGRING {
  uint64_t Buffer;
  uint32_t Entries;
  uint32_t Index;
  uint32_t Given;
} RKG_HWFQ_LOGRING, *PRKG_HWFQ_LOGRING;

// 写入一条的处置。WRITE：*Index 是这一条要写的下标、*Next 写完之后的下标。另两种是丢弃，Ring 与出参都不动：
// DROP 是这一层从没给过缓冲；RELEASED 是给过的缓冲已被释放。
#define RKG_HWFQ_LOGPUT_DROP     0u
#define RKG_HWFQ_LOGPUT_WRITE    1u
#define RKG_HWFQ_LOGPUT_RELEASED 2u

// 取下一条要写的下标：有缓冲时回 WRITE 并写出这一条的下标与写完之后的下标；没有缓冲时按 Given 回 DROP 或
// RELEASED。调用方先写条目的两个字段，再把下标换成 *Next：读侧看到新下标时条目已经可见。
uint32_t RkgHwfqCalcLogPut(const RKG_HWFQ_LOGRING *Ring, uint32_t *Index, uint32_t *Next);

// 换缓冲：指针非空时下标从 0 起、项数取 Entries，项数也非 0 时记下给过；指针为空时项数与下标清 0（释放），
// 给过的记录保留。
void RkgHwfqCalcLogSet(RKG_HWFQ_LOGRING *Ring, uint64_t Buffer, uint32_t Entries);

// ---- 完成上报 ---------------------------------------------------------------------------------------------------------
// 这一次帧开始要不要上报类型 18（DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3）。
// VsyncOn 为镜像的 FS_FIELD 位：关着时不上报。开着时，只要有一层的中断目标不是 UINT64_MAX 就每次帧开始都上报；
// 三层都是 UINT64_MAX（系统按两段式关垂直同步）时不上报。目标编号还没到的那几次帧开始也报：系统的垂直同步计数
// 每收一次上报加 1，少报一次就少数一次刷新，帧统计的刷新次数随之偏小（依据见 design.md 的
// "DSP-SCAN-HWFQ-RPT"）。Layers 大于 RKG_HWFQ_LAYERS 时只取三层。
uint32_t RkgHwfqCalcNotify(uint32_t VsyncOn, const uint64_t *Targets, uint32_t Layers);

// ---- 合计（Escape 0xE0E DISP_PORTS） -----------------------------------------------------------------------------------
// 所有源所有层加在一起的七项计数，与停设备时写的 "disp hwfq counts:" 合计行同源（同一份每层十三项计数）。
// 只在声明之后才有意义；未声明时各项为 0（Layers 也为 0）。字段口径见 reference.md 的"计数器"一节。
typedef struct _RKG_HWFQ_TOTALS {
  uint32_t Queued;      // 入队（Queued 一项的和）
  uint32_t Shown;       // 按时显示（翻页日志确认的笔数，Shown 一项的和）
  uint32_t Late;        // 驱动侧晚的笔数
  uint32_t Cancelled;   // 取消的笔数
  uint32_t Flushed;     // 清空的笔数（整卡复位等）
  uint32_t OsLate;      // 系统交来晚的笔数
  uint32_t Layers;      // 有任一计数非 0 的层数
} RKG_HWFQ_TOTALS, *PRKG_HWFQ_TOTALS;
