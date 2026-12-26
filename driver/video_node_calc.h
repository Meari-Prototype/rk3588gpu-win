// video_node_calc.h：视频节点与上下文（VID-ENG-NODE，原在 video_calc.h，S5-11 按节原样搬出）——节点表、节点数、视频上下文私有
//   数据的受理、依赖引擎组、引擎状态与按节点的时钟标定（RkgVidNodeLayoutEng～RkgVidCalibrateSupported，含
//   RkgVidEngSys* 表、RkgVidRej*、RkgVidCtx*）；qai.c 与 ddi.c 调用。
//   只计算、不访问硬件；自足：只包含用到的叶子头与前置主题头，可以单独包含。驱动与主机单测照旧经 video_calc.h 取得。
// 文档：VID-ENG-NODE、VID-ENG-MCORE
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <intrin.h>           // _InterlockedExchange、_InterlockedExchangePointer、_InterlockedIncrement、_InterlockedOr：拒绝原因去重表（RkgVidRejClaim）
#include "rk3588gpu_wddm.h"   // RKG_VID_CTX_PRIV、RKG_VID_CTX_PRIV_MAGIC、RKG_VID_CTX_PRIV_VERSION、RKG_VID_NODE_NAME_STR_IEP2 等
#include "video_seq_calc.h"   // 定宽整数（内核态在这里 typedef，用户态经 <stdint.h>）
#include "vid_ids.h"          // RKG_VID_ENGINE_AV1、RKG_VID_ENGINE_COUNT、RKG_VID_ENGINE_IEP2、RKG_VID_ENGINE_JPEGD 等
#include "video_job_calc.h"   // 主题 job：RKG_VID_JOB_DESC
#include "video_valid_calc.h" // 主题 valid：RkgVidSubPrivSize
#include "video_rst_calc.h"   // 主题 rst：RkgVidMcoreMasterOf

// ---- 节点与上下文：节点表、节点数、视频上下文私有数据的受理、依赖引擎组与引擎状态 ----------------------------------------
// 依据 docs\video\engine\nodes\{design,reference}.md。视频单元不是独立的适配器，而是 GPU 适配器上的第二到第五个
//   节点：节点 0 是 3D（只计算变体报 OTHER），节点 1 起是在运行的视频单元——vdec0（VDPU381）、AV1（VDPU981）、编码核 0
//   （VEPU580）、VDPU121 与 rkjpegd，即按引擎号的次序编成连续的节点序，跳过的单元不占号。第二引擎（vdec1，与编码核 1）
//   不产生自己的节点：节点由主引擎产生（只为主引擎
//   编号），一个节点的引擎集合是主引擎与以它为主引擎、建表时在运行的引擎（RKG_VID_NODE.Set，取法 RkgVidNodeEngines）。
//   节点表（RKG_VID_NODE_TABLE）给出每个节点序对应的主引擎号、单元号、引擎类型、名字与引擎集合；它由启动设备算一次
//   （video_hw.c 的 RkgVidNodeTableBuild，由 qai.c 的 RkgVidNodesSet 在启动设备时调），停止设备清零，其间只读。本段只有判定，
//   不引用显存与寄存器的任何结构：调用点（video_hw.c 的 RkgVidNodeTableBuild 与 RkgVidNodeTablePublish、ddi.c 的四个查询入口与建上下文、vdec.c 的提交与上报）
//   负责取输入、写字段与写日志；按节点序回答的查询一律查节点表，不按节点序写死。各项都在主机单测里逐值核对。

// 引擎号（RKG_VID_ENGINE_*）与节点序（RKG_VID_NODE_3D、_DECODE、_AV1、_MAX、_COUNT_MAX）在 vid_ids.h

// 节点的引擎类型。ddi.c 把它们映射到 DXGK_ENGINE_TYPE_VIDEO_DECODE / DXGK_ENGINE_TYPE_VIDEO_ENCODE /
//   DXGK_ENGINE_TYPE_VIDEO_PROCESSING（SDK 的 DXGK_ENGINE_TYPE 枚举：VIDEO_DECODE 2、VIDEO_ENCODE 3、VIDEO_PROCESSING 4）
#define RKG_VID_NODE_TYPE_NONE     0u
#define RKG_VID_NODE_TYPE_DECODE   1u
#define RKG_VID_NODE_TYPE_ENCODE   2u
#define RKG_VID_NODE_TYPE_PROC     3u   // 视频处理节点（RGA3 的二维加速与 IEP2 的去隔行）：ddi.c 映射到 DXGK_ENGINE_TYPE_VIDEO_PROCESSING

// 节点的名字编号：经 RkgVidNodeNameText 映射为共享头的节点名串，供元数据的 FriendlyName 与日志行共用
#define RKG_VID_NODE_NAME_NONE     0u
#define RKG_VID_NODE_NAME_VDPU381  1u
#define RKG_VID_NODE_NAME_VDPU981  2u
#define RKG_VID_NODE_NAME_VEPU580  3u
#define RKG_VID_NODE_NAME_VDPU121  4u
#define RKG_VID_NODE_NAME_RKJPEGD  5u
// VEPU121 的四个节点各是一个编码核（每核一个引擎、一个节点），名字串在共享头（RKG_VID_NODE_NAME_STR_VEPU121_0～3）；
//   四个节点接在 rkjpegd 节点之后，节点序按引擎号次序（RkgVidNodeLayoutEng）
#define RKG_VID_NODE_NAME_VEPU121_0 6u
#define RKG_VID_NODE_NAME_VEPU121_1 7u
#define RKG_VID_NODE_NAME_VEPU121_2 8u
#define RKG_VID_NODE_NAME_VEPU121_3 9u
// RGA3（两核一个视频处理节点，名字串在共享头 RKG_VID_NODE_NAME_STR_RGA3）：名字编号接在 VEPU121 四个之后；节点接在
//   VEPU121 四个节点之后（RkgVidNodeLayoutEng 的同一规则，节点表的两项随两核的引擎描述一起加）
#define RKG_VID_NODE_NAME_RGA3     10u
// IEP2（去隔行，一个视频处理节点，名字串在共享头 RKG_VID_NODE_NAME_STR_IEP2）：名字编号接在 RGA3 之后；节点接在
//   RGA3 节点之后（同一规则，节点表的一项随它的引擎描述一起加）
#define RKG_VID_NODE_NAME_IEP2     11u

// 节点表的一项：节点序 → 主引擎号、单元号、引擎类型、名字与引擎集合。空项的引擎号是 RKG_VID_ENGINE_COUNT、单元号是 0，
//   查表得到的"没有引擎""没有单元"因此与越界的节点序同一个答案
typedef struct _RKG_VID_NODE {
  uint32_t EngIx;   // 主引擎的引擎号（RKG_VID_ENGINE_*）；RKG_VID_ENGINE_COUNT = 这一项不是视频节点
  uint32_t Unit;    // 提交私有数据必须写的单元号（RKG_VID_SUB_UNIT_*）；0 = 没有单元
  uint32_t Type;    // RKG_VID_NODE_TYPE_*
  uint32_t Name;    // RKG_VID_NODE_NAME_*
  uint32_t Set;     // 引擎集合：位掩码，bit E = 引擎号 E 在本节点（主引擎与建表时在运行的第二引擎）；空项为 0
} RKG_VID_NODE;

// 节点表：下标是节点序，Node[0] 不使用（节点 0 是 3D）。Count 是报给系统的节点数，含节点 0；按引擎号定长，每个已定下号
//   的引擎都有一个位置（Node[1..RKG_VID_ENGINE_SLOTS]）。调用点只给有引擎描述的引擎填"已上电"，因此 Count 不超过
//   RKG_VID_NODE_COUNT_MAX；按节点序回答的查询只认不大于 RKG_VID_NODE_MAX 的节点序。第二引擎不占位置：
//   它在主引擎那一项的 Set 里（引擎集合随表建立，停止设备随表清零）
#define RKG_VID_NODE_EMPTY  { RKG_VID_ENGINE_COUNT, 0u, RKG_VID_NODE_TYPE_NONE, RKG_VID_NODE_NAME_NONE, 0u }

typedef struct _RKG_VID_NODE_TABLE {
  uint32_t     Count;                             // 1～RKG_VID_NODE_COUNT_MAX
  RKG_VID_NODE Node[RKG_VID_ENGINE_SLOTS + 1u];   // Node[1..Count-1] 是主引擎的视频节点；Count 及之后的项是空项
} RKG_VID_NODE_TABLE;

// 节点表：按引擎号的"可用"数组与两项判定 → 节点序、主引擎号、单元号、引擎类型、名字与引擎集合，返回节点数。
//   次序是引擎号的次序：vdec0、AV1、编码核 0、vdec1、编码核 1、VDPU121、rkjpegd、四个 VEPU121 核、RGA3 两核、IEP2；
//   可用的主引擎依次编成节点 1、2、3……，跳过的单元不占号（前面没有的就前移）。可用的第二引擎（主引擎不可用时
//   它可用也一样）不占节点序，只进主引擎那一项的引擎集合。
//   UpDone[引擎号]  该引擎的单元能不能收作业（开关要求上电、且没有标为失效；是否已经上电不影响这一项——单元按需上电，
//                   报节点的时候一个单元都还没上电）。长度 RKG_VID_ENGINE_SLOTS；引擎号不小于 RKG_VID_ENGINE_COUNT
//                   的项（没有引擎描述的单元）调用点填 0。UpDone 为 NULL 按全 0。调用点照填全部引擎，不区分主引擎与
//                   第二引擎。vdec0（UpDone[0]）为 0 时 AV1 不进表：AV1 的电源域挂在 PD_VDPU 下，vdec0 不上电时它的
//                   上电链也不执行；vdec1 同理不进任何集合（VideoEnable 为 0 而它的开关为 1 的独立路径里它能上电，
//                   但节点 1 不存在）。编码核 0 走自己的电源域，与 vdec0、AV1 互不依赖；VDPU121 与 rkjpegd 挂在第二
//                   个解码核拆出的 PD_VDPU 公共段上（它们的上电链自己取用），也不看 vdec0
//   HwSchActive     硬件调度是否生效（参数 HwSch 为 1；保留参数兼容调用点与单测——WDDM 混合调度下节点 0 走硬件队列，
//                   视频节点在 GetNodeMetadata 中报 ContextSchedulingSupported = 0 仍走驱动软件调度，此标志不再抑制视频节点）
//   Mcdm            是否只计算变体（编译期 RKG_MCDM）
//   只计算变体或 UpDone 为 NULL 时不报任何视频节点，节点数为 1（只计算变体不提供 3D 与呈现的 DDI）。Out 为 NULL 时只算节点数。
static __inline uint32_t
RkgVidNodeLayoutEng (const uint32_t *UpDone, uint32_t HwSchActive, uint32_t Mcdm, RKG_VID_NODE_TABLE *Out)
{
  // 按引擎号的节点项：下标是引擎号。加一个主引擎时在这里加一项；第二引擎的项只是占位，节点表不会引用它
  //   （第二引擎只进主引擎那一项的引擎集合）
  const RKG_VID_NODE Desc[RKG_VID_ENGINE_SLOTS] = {
    { RKG_VID_ENGINE_VDEC0,   RKG_VID_SUB_UNIT_VDPU381, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU381 },
    { RKG_VID_ENGINE_AV1,     RKG_VID_SUB_UNIT_VDPU981, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU981 },
    { RKG_VID_ENGINE_VENC0,   RKG_VID_SUB_UNIT_VEPU580, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU580 },
    { RKG_VID_ENGINE_VDEC1,   RKG_VID_SUB_UNIT_VDPU381, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU381 },
    { RKG_VID_ENGINE_VENC1,   RKG_VID_SUB_UNIT_VEPU580, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU580 },
    { RKG_VID_ENGINE_VDPU121, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU121 },
    { RKG_VID_ENGINE_JPEGD,   RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_RKJPEGD },
    { RKG_VID_ENGINE_JPEGE0,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_0 },
    { RKG_VID_ENGINE_JPEGE1,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_1 },
    { RKG_VID_ENGINE_JPEGE2,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_2 },
    { RKG_VID_ENGINE_JPEGE3,  RKG_VID_SUB_UNIT_VEPU121, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_NAME_VEPU121_3 },
    { RKG_VID_ENGINE_RGA3_0,  RKG_VID_SUB_UNIT_RGA3,    RKG_VID_NODE_TYPE_PROC,   RKG_VID_NODE_NAME_RGA3 },
    { RKG_VID_ENGINE_RGA3_1,  RKG_VID_SUB_UNIT_RGA3,    RKG_VID_NODE_TYPE_PROC,   RKG_VID_NODE_NAME_RGA3 },
    { RKG_VID_ENGINE_IEP2,    RKG_VID_SUB_UNIT_IEP2,    RKG_VID_NODE_TYPE_PROC,   RKG_VID_NODE_NAME_IEP2 },
  };
  RKG_VID_NODE_TABLE T;
  RKG_VID_NODE       Empty = RKG_VID_NODE_EMPTY;
  uint32_t           NodeOf[RKG_VID_ENGINE_SLOTS];    // 已编节点的主引擎的节点序：第二引擎按它找到主引擎的那一项
  uint32_t           Ord;
  uint32_t           I;

  (void)HwSchActive;
  for (I = 0u; I <= RKG_VID_ENGINE_SLOTS; I++) {
    T.Node[I] = Empty;
  }
  T.Count = 1u;                                       // 只有节点 0
  if (Mcdm != 0u || UpDone == NULL) {
    goto Done;
  }
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    NodeOf[I] = 0u;
  }
  Ord = RKG_VID_NODE_DECODE;
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    uint32_t Master = RkgVidMcoreMasterOf(I);

    if (UpDone[I] == 0u) {
      continue;
    }
    if (Master == I) {
      if (I == RKG_VID_ENGINE_AV1 && UpDone[RKG_VID_ENGINE_VDEC0] == 0u) {
        continue;                                       // AV1 排在 vdec0 之后，vdec0 没有运行时不计
      }
      T.Node[Ord] = Desc[I];
      T.Node[Ord].Set = 1u << I;
      NodeOf[I] = Ord;
      Ord++;
    } else if (NodeOf[Master] != 0u) {
      /* 第二引擎：只进主引擎节点的引擎集合。主引擎没有节点（没有运行，或它的建表条件不成立）时它不属于任何节点，
         不收作业（提交与上报都按节点表走主引擎） */
      T.Node[NodeOf[Master]].Set |= 1u << I;
    }
  }
  T.Count = Ord;

Done:
  if (Out != NULL) {
    *Out = T;
  }
  return T.Count;
}

// 节点表的三单元写法：vdec0、AV1、编码核 0 三项填进按引擎号的数组，其余引擎（含第二引擎）填 0，结果与
//   RkgVidNodeLayoutEng 相同。PowerUpDone 是视频的上电链（GPU_VIDEO.Running），Av1UpDone、EncUpDone 是 AV1 与
//   编码核 0 的上电链。主机单测的三单元组合按这个写法核对；内核的调用点（video_hw.c 的 RkgVidNodeTableBuild，由 qai.c 的
//   RkgVidNodesSet 在启动设备时调）直接填数组
static __inline uint32_t
RkgVidNodeLayout (uint32_t PowerUpDone, uint32_t Av1UpDone, uint32_t EncUpDone, uint32_t HwSchActive, uint32_t Mcdm,
                  RKG_VID_NODE_TABLE *Out)
{
  uint32_t Up[RKG_VID_ENGINE_SLOTS] = { 0u };

  Up[RKG_VID_ENGINE_VDEC0] = PowerUpDone;
  Up[RKG_VID_ENGINE_AV1] = Av1UpDone;
  Up[RKG_VID_ENGINE_VENC0] = EncUpDone;
  return RkgVidNodeLayoutEng(Up, HwSchActive, Mcdm, Out);
}

// 节点数：RkgVidNodeLayout 的同一个结果，不建表。1 = 只有节点 0（视频不可用或只计算变体；硬件调度不再抑制视频节点）；
//   2～RKG_VID_NODE_COUNT_MAX = 节点 0 加上可用的主引擎个数（第二引擎不占号）
static __inline uint32_t
RkgVidNodeCount (uint32_t PowerUpDone, uint32_t Av1UpDone, uint32_t EncUpDone, uint32_t HwSchActive, uint32_t Mcdm)
{
  return RkgVidNodeLayout(PowerUpDone, Av1UpDone, EncUpDone, HwSchActive, Mcdm, NULL);
}

// 节点序 → 引擎号（查节点表）：节点 0、超出节点数的节点序与空项都返回 RKG_VID_ENGINE_COUNT（没有引擎）
static __inline uint32_t
RkgVidJobEngineOfNode (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (T == NULL || NodeOrdinal == RKG_VID_NODE_3D || NodeOrdinal > RKG_VID_NODE_MAX) {
    return RKG_VID_ENGINE_COUNT;
  }
  return T->Node[NodeOrdinal].EngIx;
}

// 引擎号 → 节点序（查节点表）：第二引擎没有自己的节点项，先换成它的主引擎再查；越界的引擎号与没有节点的引擎
//   返回 RKG_VID_NODE_3D（0；提交与上报只在视频节点上发生）。主引擎没有节点时，以它为主引擎的第二引擎同样返回 0——
//   vdec1 在运行而 vdec0 不在运行（VideoEnable 为 0 的独立路径）时它不收作业，提交与上报都到不了它
static __inline uint32_t
RkgVidJobNodeOfEngine (const RKG_VID_NODE_TABLE *T, uint32_t EngIx)
{
  uint32_t Ord;

  if (T == NULL) {
    return RKG_VID_NODE_3D;
  }
  EngIx = RkgVidMcoreMasterOf(EngIx);
  for (Ord = RKG_VID_NODE_DECODE; Ord <= RKG_VID_NODE_MAX; Ord++) {
    if (Ord < T->Count && T->Node[Ord].Unit != 0u && T->Node[Ord].EngIx == EngIx) {
      return Ord;
    }
  }
  return RKG_VID_NODE_3D;
}

// Escape 0xE08 VIDEO_STATE 的 Running 字段（vdec0 能否接作业）：开关要求上电、没有被判失效且节点表里有 vdec0 的节点
//   时返回 1。按需上电下单元当前未上电（开机后尚未用到或空闲下电之后）同样返回 1：用户态的能力查询按 VideoEnable 与它
//   判定要不要报解码 profile；真实的上下电状态由 0xE11 VIDEO_UNITS（gpudiag video units）读。硬件调度生效、只计算
//   变体、启动设备尚未建表或停止设备清零时 Vdec0Node 为 0（RKG_VID_NODE_3D），本函数返回 0。
static __inline uint32_t
RkgVidVdec0AcceptsJobs (uint32_t Enable, uint32_t Broken, uint32_t Vdec0Node)
{
  return (Enable != 0u && Broken == 0u && Vdec0Node != RKG_VID_NODE_3D) ? 1u : 0u;
}

// 节点序 → 该节点的引擎集合（位掩码，bit E = 引擎号 E）：主引擎与以它为主引擎、建表时在运行的第二引擎。单引擎节点
//   的集合只有主引擎一位，两引擎节点（节点 1 的 vdec0 与 vdec1、编码节点在编码核 1 接入之后）有两位。节点 0、超出
//   节点数的节点序与空项返回 0。两核调度按它判"这个节点有没有第二引擎"并把集合排成节点内引擎序（主引擎在前）；
//   集合随节点表建立，停止设备清零
static __inline uint32_t
RkgVidNodeEngines (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (T == NULL || NodeOrdinal == RKG_VID_NODE_3D || NodeOrdinal > RKG_VID_NODE_MAX) {
    return 0u;
  }
  return T->Node[NodeOrdinal].Set;
}

// 引擎号 → 提交私有数据里的单元号（查节点表）：越界的引擎号与没有节点的引擎返回 0（没有单元）
static __inline uint32_t
RkgVidJobUnitOfEngine (const RKG_VID_NODE_TABLE *T, uint32_t EngIx)
{
  uint32_t Ord = RkgVidJobNodeOfEngine(T, EngIx);

  return (Ord == RKG_VID_NODE_3D) ? 0u : T->Node[Ord].Unit;
}

// 单元号的名字（拒绝日志里写它）：1 = VDPU381、2 = VDPU981、3 = VEPU580、4 = VDPU121、5 = RKJPEGD、6 = VEPU121、
//   7 = RGA3、8 = IEP2，其余回 "?"。文字取共享头的节点名串（rk3588gpu_wddm.h）；单元 6 的四个节点名各带核号
//   后缀（"VEPU121-0"～"VEPU121-3"），单元名不带，共享头没有这一串，在这里写
static __inline const char *
RkgVidJobUnitName (uint32_t Unit)
{
  switch (Unit) {
  case RKG_VID_SUB_UNIT_VDPU381: return RKG_VID_NODE_NAME_STR_VDPU381;
  case RKG_VID_SUB_UNIT_VDPU981: return RKG_VID_NODE_NAME_STR_VDPU981;
  case RKG_VID_SUB_UNIT_VEPU580: return RKG_VID_NODE_NAME_STR_VEPU580;
  case RKG_VID_SUB_UNIT_VDPU121: return RKG_VID_NODE_NAME_STR_VDPU121;
  case RKG_VID_SUB_UNIT_RKJPEGD: return RKG_VID_NODE_NAME_STR_RKJPEGD;
  case RKG_VID_SUB_UNIT_VEPU121: return "VEPU121";
  case RKG_VID_SUB_UNIT_RGA3:    return RKG_VID_NODE_NAME_STR_RGA3;
  case RKG_VID_SUB_UNIT_IEP2:    return RKG_VID_NODE_NAME_STR_IEP2;
  default:                       return "?";
  }
}

// 视频引擎在系统接口日志里的写法（ddi.c 的 QueryEngineStatus 与 ResetEngine 两行）。每个引擎一份，引擎描述（vdec.c 与各单元文件）
//   经字段 Sys 引用，ddi.c 经 RkgVidEngSys 按引擎号取，因此不按单元号分支；行里的单元名仍按节点表的单元号取
//   （RkgVidJobUnitName）。新增一个引擎时在这里加一份
typedef struct _RKG_VID_ENG_SYS {
  const char *Kind;        // 编解码字样："decode"、"encode" 或 "process"（RGA3 的视频处理节点）
  uint32_t    StatusUnit;  // 1 = QueryEngineStatus 一行在节点序之后写单元名；0 = 不写（vdec0 的这一行先于另两个单元定型，逐字保留）
} RKG_VID_ENG_SYS;

static const RKG_VID_ENG_SYS RkgVidEngSysVdec0 = { "decode", 0u };
static const RKG_VID_ENG_SYS RkgVidEngSysAv1   = { "decode", 1u };
static const RKG_VID_ENG_SYS RkgVidEngSysVenc0 = { "encode", 1u };
static const RKG_VID_ENG_SYS RkgVidEngSysVdec1 = { "decode", 1u };   // vdec1：节点 1 的第二引擎（查询按节点取主引擎，这一份只是描述齐备）
static const RKG_VID_ENG_SYS RkgVidEngSysVenc1 = { "encode", 1u };   // 编码核 1：编码节点的第二引擎（同上）
static const RKG_VID_ENG_SYS RkgVidEngSysVdp121 = { "decode", 1u };  // VDPU121：解码节点，查询一行写单元名 VDPU121
static const RKG_VID_ENG_SYS RkgVidEngSysJpgd   = { "decode", 1u };  // rkjpegd：解码节点，查询一行写单元名 RKJPEGD
static const RKG_VID_ENG_SYS RkgVidEngSysJpege  = { "encode", 1u };  // VEPU121 四核：每核一个编码节点，四个引擎共用这一份（查询一行写单元名 VEPU121）
static const RKG_VID_ENG_SYS RkgVidEngSysRga3_0 = { "process", 1u }; // RGA3 核 0：视频处理节点（两核的引擎描述引用它）
static const RKG_VID_ENG_SYS RkgVidEngSysRga3_1 = { "process", 1u }; // RGA3 核 1：视频处理节点的第二引擎（同 vdec1、编码核 1，描述齐备）
static const RKG_VID_ENG_SYS RkgVidEngSysIep2   = { "process", 1u }; // IEP2：视频处理节点（查询一行写单元名 IEP2）

// 引擎号越界、没有描述时的写法：解码、不写单元名。ResetEngine 一行按引擎描述的 Kind 写（vdec0 一族 decode、编码核
//   encode、RGA3 两核 process），越界缺省的 decode 只在没有描述时出现
static __inline const RKG_VID_ENG_SYS *
RkgVidEngSysOr (const RKG_VID_ENG_SYS *S)
{
  return (S != NULL) ? S : &RkgVidEngSysVdec0;
}

// QueryEngineStatus 一行节点序之后的单元段：StatusUnit 为 1 时分隔符回 " "、文字回单元名；为 0 时两者都回 ""
static __inline const char *
RkgVidEngStatusUnitSep (const RKG_VID_ENG_SYS *S)
{
  return (S->StatusUnit != 0u) ? " " : "";
}

static __inline const char *
RkgVidEngStatusUnitText (const RKG_VID_ENG_SYS *S, uint32_t Unit)
{
  return (S->StatusUnit != 0u) ? RkgVidJobUnitName(Unit) : "";
}

#define RKG_VID_NODE_3D_NAME_STR   "GPU CSF"

// 按名字编号取视频节点的窄字符名字；任意 IRQL 无锁纯函数；已定义编号返回共享头的节点名串，其余返回 "?"。
//   作为视频节点名字的唯一文本表，供启动日志、元数据 FriendlyName、GetNodeMetadata 日志与电源组件名共同使用。
static __inline const char *
RkgVidNodeNameText (uint32_t Name)
{
  switch (Name) {
  case RKG_VID_NODE_NAME_VDPU381: return RKG_VID_NODE_NAME_STR_VDPU381;
  case RKG_VID_NODE_NAME_VDPU981: return RKG_VID_NODE_NAME_STR_VDPU981;
  case RKG_VID_NODE_NAME_VEPU580: return RKG_VID_NODE_NAME_STR_VEPU580;
  case RKG_VID_NODE_NAME_VDPU121: return RKG_VID_NODE_NAME_STR_VDPU121;
  case RKG_VID_NODE_NAME_RKJPEGD: return RKG_VID_NODE_NAME_STR_RKJPEGD;
  case RKG_VID_NODE_NAME_VEPU121_0: return RKG_VID_NODE_NAME_STR_VEPU121_0;
  case RKG_VID_NODE_NAME_VEPU121_1: return RKG_VID_NODE_NAME_STR_VEPU121_1;
  case RKG_VID_NODE_NAME_VEPU121_2: return RKG_VID_NODE_NAME_STR_VEPU121_2;
  case RKG_VID_NODE_NAME_VEPU121_3: return RKG_VID_NODE_NAME_STR_VEPU121_3;
  case RKG_VID_NODE_NAME_RGA3:      return RKG_VID_NODE_NAME_STR_RGA3;
  case RKG_VID_NODE_NAME_IEP2:      return RKG_VID_NODE_NAME_STR_IEP2;
  default:                        return "?";
  }
}

// 第 Nth 个失败的作业补不补写写表（1 = 补写整张表，0 = 只计数）：Nth 从 1 数起（调用点取 InterlockedIncrement 的返回值），
//   前 D->DumpFirst 个补写——解码两个引擎是前 16 个，编码核 0 是前 2 个（第 3 个起只计数）。Nth = 0 与 D 为 NULL 不补写。
//   调用点：vdec.c 的 vidJobDump，D 取引擎描述的作业描述（每个引擎各一份 VidJobDumped 计数；限次的判定只有这一处）
static __inline uint32_t
RkgVidJobDumpFull (const RKG_VID_JOB_DESC *D, uint32_t Nth)
{
  return ((D != NULL) && (Nth != 0u) && (Nth <= D->DumpFirst)) ? 1u : 0u;
}

// 拒绝原因行（校验拒绝与拒绝启动）的去重表：按（进程键，单元号）占槽。只有一种字段的原因记在每槽一张位图里（低 16 位
//   RKG_VID_REJ_*，高 16 位 RKG_VID_JOB_GO_*）；同一原因码下有几种字段的（原因码 3、7、9，字段名由 video_wtab.h 的
//   RkgVidValidRejField 给出）按（原因位，字段名）记在每槽的字段表里，每种字段名第一次各写一行。字段表满时，新的
//   字段只计数，这一槽只写一次"表已满"的行。槽满按轮换挤掉一槽，被挤的进程下次出现同一原因时再写一行。
//   vdec.c 持整个驱动一份（vidJobClaimBit），单测给自己的表。原子操作用编译器内建的 _Interlocked*（内核与主机单测
//   同一份）：已在册的进程用 _InterlockedOr 认领位图，两个 CPU 同时拒绝同一进程的同一原因时恰好一个写行；字段表的
//   一项先取下标（_InterlockedIncrement）、写原因位，最后发布字段名，两个 CPU 同时第一次遇到同一字段时可能各写一行。
//   不在册的进程占槽（找空槽、轮换、清位与字段表、发布单元号与进程键）不是原子的，并发时最坏多写或少写一行，
//   对诊断日志可以接受。
#define RKG_VID_REJ_SLOT_COUNT 16u
// 每槽的字段表项数。一槽是一个进程的一个单元，各单元都有的字段：头的格式号 1 种、原因码 9 的头与条目两源 2 种、
//   提交私有数据的原因 4 种（RkgVidSubPrivReasonName 的三种与"缓冲为空或不可读"）。各单元另有的字段：单元 1 的原因码 7
//   按种类名分 8 种（RKG_VID_KNOWN_COUNT；其余单元只有 not-writable、not-address 两种），整表齐备 1 种，共 16 种；
//   单元 6 的整表核对 5 种、整表齐备 1 种加原因码 7 的两种，共 15 种。取 24：留出余量，新增几种字段时不必同时改表长
#define RKG_VID_REJ_FIELD_WORST 16u   // 现有各单元中最多的一种（单元 1），单测按它核对不会写出"表已满"
#define RKG_VID_REJ_FIELD_COUNT 24u

// 认领的结果：0 = 已写过（只计数）；1 = 写原因行；2 = 字段表已满，写一次"表已满"的行（只在第一次满时返回 2）
#define RKG_VID_REJ_CLAIM_COUNT 0u
#define RKG_VID_REJ_CLAIM_LINE  1u
#define RKG_VID_REJ_CLAIM_FULL  2u

typedef struct _RKG_VID_REJ_FIELD {
  volatile long       BitNo;  // 原因位（与位图同一编号）
  const char *volatile Name;  // 字段名（静态字符串；NULL = 这一项还没有发布）
} RKG_VID_REJ_FIELD;

typedef struct _RKG_VID_REJ_SLOT {
  volatile long long Key;   // 占用该槽的进程键（RkgVidRejKey；0 = 空槽）
  volatile long      Unit;  // 占用该槽的单元号（RKG_VID_SUB_UNIT_*；与 Key 一起作键）
  volatile long      Shown; // 已写过的原因位（只有一种字段的原因）
  volatile long      FieldUsed;                       // 字段表已取走的项数（不超过 RKG_VID_REJ_FIELD_COUNT）
  volatile long      FieldFull;                       // 1 = "表已满"的行已写
  RKG_VID_REJ_FIELD  Field[RKG_VID_REJ_FIELD_COUNT];  // 已写过的（原因位，字段名）
} RKG_VID_REJ_SLOT;

typedef struct _RKG_VID_REJ_TABLE {
  RKG_VID_REJ_SLOT Slot[RKG_VID_REJ_SLOT_COUNT];
  volatile long    Roam;  // 槽满时的轮换计数
} RKG_VID_REJ_TABLE;

// 去重表的进程键：提交进程 VM 的 RKG_VM.Seq（全设备单调、从 1 起、不复用）。不用进程号：同一台虚拟机的来宾进程在
//   宿主上共用 vmmem 的进程号，按进程号去重会让一个来宾吞掉另一个来宾的第一行原因。没有 VM 的作业（VmSeq 为 0）
//   退回按进程号认，键的最高位置 1，与 VM 序号不相交，也不会是表示空槽的 0
#define RKG_VID_REJ_KEY_PID  0x8000000000000000ull

static __inline uint64_t
RkgVidRejKey (uint64_t VmSeq, uint32_t Pid)
{
  return (VmSeq != 0ull) ? (VmSeq & ~RKG_VID_REJ_KEY_PID) : (RKG_VID_REJ_KEY_PID | (uint64_t)Pid);
}

// 两个字段名按内容比较（同一个字段名的字面量在不同的编译单元里地址可能不同）：1 = 相同
static __inline uint32_t
RkgVidRejNameEq (const char *A, const char *B)
{
  if (A == B) {
    return 1u;
  }
  if (A == NULL || B == NULL) {
    return 0u;
  }
  while (*A != '\0' && *A == *B) {
    A++;
    B++;
  }
  return (*A == *B) ? 1u : 0u;
}

// 在一槽的字段表里认领（原因位，字段名）：已有 → 0；新的一项 → 1；表满 → 第一次返回 2，之后返回 0。
//   只读已发布的项（Name 非 NULL）；下标先取后填，读到的项数超过表长时按表长截
static __inline uint32_t
RkgVidRejFieldClaim (RKG_VID_REJ_SLOT *S, uint32_t BitNo, const char *Name)
{
  long     Used = S->FieldUsed;
  long     I;

  if (Used > (long)RKG_VID_REJ_FIELD_COUNT) {
    Used = (long)RKG_VID_REJ_FIELD_COUNT;
  }
  for (I = 0; I < Used; I++) {
    if (S->Field[I].Name != NULL && S->Field[I].BitNo == (long)BitNo &&
        RkgVidRejNameEq(S->Field[I].Name, Name) != 0u) {
      return RKG_VID_REJ_CLAIM_COUNT;
    }
  }
  if (Used >= (long)RKG_VID_REJ_FIELD_COUNT) {
    I = (long)RKG_VID_REJ_FIELD_COUNT;             // 已满：不再取下标，FieldUsed 不随拒绝次数增长
  } else {
    I = _InterlockedIncrement(&S->FieldUsed) - 1;
  }
  if (I >= (long)RKG_VID_REJ_FIELD_COUNT) {
    return (_InterlockedExchange(&S->FieldFull, 1) == 0) ? RKG_VID_REJ_CLAIM_FULL : RKG_VID_REJ_CLAIM_COUNT;
  }
  (void)_InterlockedExchange(&S->Field[I].BitNo, (long)BitNo);
  (void)_InterlockedExchangePointer((void *volatile *)&S->Field[I].Name, (void *)Name);
  return RKG_VID_REJ_CLAIM_LINE;
}

// 认领"给这个进程、这个单元第一次写这个原因（这种字段）"：Name 为 NULL 时按原因位认领（位图），非 NULL 时按
//   （原因位，字段名）认领（字段表）。返回 RKG_VID_REJ_CLAIM_*：BitNo 不小于 32 或 Key 为 0 时返回 0。
//   不在册时位图、字段表与单元号先写、进程键最后写：按（进程键，单元号）查到这一槽时位图与字段表已是新进程的
//   （前几笔是带屏障的原子交换，进程键在它们之后写）
static __inline uint32_t
RkgVidRejClaimField (RKG_VID_REJ_TABLE *T, uint64_t Key, uint32_t Unit, uint32_t BitNo, const char *Name)
{
  RKG_VID_REJ_SLOT *S;
  long              Bit;
  uint32_t          I;
  uint32_t          F;

  if ((BitNo >= 32u) || (Key == 0ull)) {
    return RKG_VID_REJ_CLAIM_COUNT;
  }
  Bit = (long)(1u << BitNo);
  for (I = 0u; I < RKG_VID_REJ_SLOT_COUNT; I++) {
    S = &T->Slot[I];
    if (((uint64_t)S->Key == Key) && (S->Unit == (long)Unit)) {
      if (Name != NULL) {
        return RkgVidRejFieldClaim(S, BitNo, Name);
      }
      return ((_InterlockedOr(&S->Shown, Bit) & Bit) == 0) ? RKG_VID_REJ_CLAIM_LINE : RKG_VID_REJ_CLAIM_COUNT;
    }
  }
  for (I = 0u; I < RKG_VID_REJ_SLOT_COUNT; I++) {
    if (T->Slot[I].Key == 0) {
      break;
    }
  }
  if (I == RKG_VID_REJ_SLOT_COUNT) {
    I = (uint32_t)_InterlockedIncrement(&T->Roam) % RKG_VID_REJ_SLOT_COUNT;
  }
  S = &T->Slot[I];
  for (F = 0u; F < RKG_VID_REJ_FIELD_COUNT; F++) {
    (void)_InterlockedExchangePointer((void *volatile *)&S->Field[F].Name, NULL);
  }
  (void)_InterlockedExchange(&S->FieldFull, 0);
  (void)_InterlockedExchange(&S->FieldUsed, 0);
  (void)_InterlockedExchange(&S->Shown, (Name != NULL) ? 0 : Bit);
  if (Name != NULL) {
    (void)RkgVidRejFieldClaim(S, BitNo, Name);     // 空表的第一项：必定返回 1
  }
  (void)_InterlockedExchange(&S->Unit, (long)Unit);
  S->Key = (long long)Key;
  return RKG_VID_REJ_CLAIM_LINE;
}

// 只按原因位认领（拒绝启动的原因与只有一种字段的校验拒绝）：1 = 写原因行，0 = 只计数
static __inline uint32_t
RkgVidRejClaim (RKG_VID_REJ_TABLE *T, uint64_t Key, uint32_t Unit, uint32_t BitNo)
{
  return RkgVidRejClaimField(T, Key, Unit, BitNo, NULL);
}

// 节点序 → 该节点的视频上下文私有数据里应填的单元号（查节点表）：节点 1、2、3 按表取。节点 0、超出节点数的节点序
//   与空项返回 0，受理按单元号不合格拒绝：节点 0 不建视频上下文，本函数只防调用点漏判。
#define RKG_VID_NODE_UNIT_NONE   0u

static __inline uint32_t
RkgVidNodeUnit (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (T == NULL || NodeOrdinal == RKG_VID_NODE_3D || NodeOrdinal > RKG_VID_NODE_MAX) {
    return RKG_VID_NODE_UNIT_NONE;
  }
  return T->Node[NodeOrdinal].Unit;
}

// 计算创建视频上下文时报告给系统的 DmaBufferPrivateDataSize；任意 IRQL 无锁纯函数；返回字节数。
//   解码节点（单元 1、2、4、5）报告 3096 字节（容纳可选的 8 字节用户序号，3088 字节的旧调用方仍在限度之内）；
//   编码节点与 IEP2（单元 3、6、8）报告 16408 字节；RGA3（单元 7）与节点表未发布时的回退路径报告 3088 字节。
static __inline uint32_t
RkgVidCtxPrivDataSize (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  uint32_t Unit = RkgVidNodeUnit(T, NodeOrdinal);

  if (RkgpuVidIsDecUnit(Unit) != 0u) {
    return RKG_VID_SUB_DEC_PRIV_SIZE;
  }
  return RkgVidSubPrivSize(Unit);
}

// 建视频上下文时该建哪一份影子页表：AV1（单元 2）用 VSI 的那一份，vdec0、编码节点、VDPU121、rkjpegd、VEPU121、RGA3
//   与 IEP2（单元 1、3、4、5、6、7、8）共用每进程第 2 版的那一份（这些单元的 IOMMU 都是第 2 版，即扣留链上的
//   RKG_VID_HELD_FMT_V2）。
//   节点不是视频节点时同样回第 2 版——那种节点在建上下文的那一步已被拒绝，这一支只防漏判。
//   调用点：ddi.c 的 RkgCreateVideoContext（建表与记 C->VidShadow）
#define RKG_VID_SHAD_PICK_V2   0u   // RkgVidShadCreate（第 2 版）
#define RKG_VID_SHAD_PICK_VSI  1u   // RkgVidShadCreateVsi（VSI）

static __inline uint32_t
RkgVidNodeShadowSet (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  return (RkgVidNodeUnit(T, NodeOrdinal) == RKG_VID_SUB_UNIT_VDPU981) ? RKG_VID_SHAD_PICK_VSI : RKG_VID_SHAD_PICK_V2;
}

// 视频节点的元数据（ddi.c 的 GetNodeMetadata 用；主机单测按同一份核对）：节点序给出引擎类型与名字，其余字段对
//   三个视频节点相同。GpuMmuSupported 为 TRUE、IoMmuSupported 为 FALSE、三个调度标志位都为 0。节点 0 走 ddi.c 原有
//   的分支（3D 或只计算变体的 OTHER），本函数对它返回 0，不改它的取值。
// 三个调度标志位在 Meta.SchedFlags 里的位置：视频节点三个都不报（报非 0 会让系统为该节点建硬件队列）
#define RKG_VID_NODE_META_SCHED_CONTEXT  0x1u   // Flags.ContextSchedulingSupported
#define RKG_VID_NODE_META_SCHED_RING     0x2u   // Flags.RingBufferFenceRelease
#define RKG_VID_NODE_META_SCHED_INFLIGHT 0x4u   // Flags.MaxInFlightHwQueueBuffers

typedef struct _RKG_VID_NODE_META {
  uint32_t Type;        // RKG_VID_NODE_TYPE_DECODE / _ENCODE / _PROC
  uint32_t Name;        // RKG_VID_NODE_NAME_*
  uint32_t GpuMmu;      // 1 = GpuMmuSupported
  uint32_t IoMmu;       // 0 = IoMmuSupported
  uint32_t SchedFlags;  // RKG_VID_NODE_META_SCHED_*；视频节点为 0
} RKG_VID_NODE_META;

static __inline uint32_t
RkgVidNodeMetaVideo (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal, RKG_VID_NODE_META *Out)
{
  RKG_VID_NODE_META M;

  M.Type = RKG_VID_NODE_TYPE_NONE;
  M.Name = RKG_VID_NODE_NAME_NONE;
  M.GpuMmu = 0u;
  M.IoMmu = 0u;
  M.SchedFlags = 0u;
  if (RkgVidNodeUnit(T, NodeOrdinal) == RKG_VID_NODE_UNIT_NONE) {
    if (Out != NULL) {
      *Out = M;
    }
    return 0u;
  }
  M.Type = T->Node[NodeOrdinal].Type;
  M.Name = T->Node[NodeOrdinal].Name;
  M.GpuMmu = 1u;
  if (Out != NULL) {
    *Out = M;
  }
  return 1u;
}

// 按节点表与节点序取节点的窄字符名字；任意 IRQL 无锁纯函数；返回以 0 结尾的 ASCII 字符串。
//   节点 0 固定返回 RKG_VID_NODE_3D_NAME_STR；视频节点经 RkgVidNodeMetaVideo 取节点表的名字编号并转成
//   RkgVidNodeNameText 的文本，不存在的视频节点或越界节点序返回 "?"。
static __inline const char *
RkgVidNodeOrdinalNameText (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  RKG_VID_NODE_META M;

  if (NodeOrdinal == RKG_VID_NODE_3D) {
    return RKG_VID_NODE_3D_NAME_STR;
  }
  if (RkgVidNodeMetaVideo(T, NodeOrdinal, &M) == 0u) {
    return "?";
  }
  return RkgVidNodeNameText(M.Name);
}

// 按节点表与节点序将节点名字写成宽字符串（填入 DXGK_NODEMETADATA.FriendlyName）；任意 IRQL 无锁纯函数；
//   返回写入的宽字符数（不含结尾 0）。
//   当 FriendlyName 与启动日志各自维护名字映射时，新增节点遗漏其中一处会导致上报给系统的节点名落入默认分支。
//   因此，直接由 RkgVidNodeOrdinalNameText 的单一窄字符串逐字节扩展为宽字符写入目标缓冲，使两侧输出始终一致。
static __inline uint32_t
RkgVidNodeFriendlyNameWrite (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal, wchar_t *Out, uint32_t Cap)
{
  const char *Src = RkgVidNodeOrdinalNameText(T, NodeOrdinal);
  uint32_t    I = 0u;

  if ((Out == NULL) || (Cap == 0u)) {
    return 0u;
  }
  while ((Src[I] != '\0') && (I + 1u < Cap)) {
    Out[I] = (wchar_t)(uint8_t)Src[I];
    I++;
  }
  Out[I] = L'\0';
  return I;
}

// 将宽字符节点名缓冲转成以 0 结尾的 ASCII 窄字符串（供日志输出与单元测试核对）；任意 IRQL 无锁纯函数；
//   返回写入的字符数（不含结尾 0）。非 ASCII 宽字符替换为 '?'。
static __inline uint32_t
RkgVidNodeFriendlyNameRead (const wchar_t *In, uint32_t InCap, char *Out, uint32_t OutCap)
{
  uint32_t I = 0u;

  if ((Out == NULL) || (OutCap == 0u)) {
    return 0u;
  }
  if ((In == NULL) || (InCap == 0u)) {
    Out[0] = '\0';
    return 0u;
  }
  while ((I < InCap) && (I + 1u < OutCap) && (In[I] != L'\0')) {
    Out[I] = ((uint32_t)In[I] < 0x80u) ? (char)(In[I] & 0x7Fu) : '?';
    I++;
  }
  Out[I] = '\0';
  return I;
}

// 视频上下文私有数据（RKG_VID_CTX_PRIV，16 字节，rk3588gpu_wddm.h）的受理原因。五项按顺序判：
//   长度 → 指针 → magic → 版本 → 单元号，第一项不合格就停，出参留着这一项的取值供调用点写日志。
//   单元号必须与节点序一致：单元号取自节点表（节点 1 收 VDPU381 或编码核 0 的单元号，视它们编在哪个节点序）。照着
//   节点序写错单元号的用户态就建不出别的节点的上下文。
//   长度排在最前面：长度不足时调用点没有把字段拷出来，本函数也不读 Priv 指向的内容。
//   Flags 目前没有定义位：非 0 时照样受理，由调用点写一行 D 记下取值——后续批次在这里加位，此时拒绝会使
//   旧用户态驱动建不出上下文。
#define RKG_VID_CTX_R_OK       0u   // 受理
#define RKG_VID_CTX_R_NULL     1u   // 没有私有数据指针
#define RKG_VID_CTX_R_SIZE     2u   // 长度小于 sizeof(RKG_VID_CTX_PRIV)
#define RKG_VID_CTX_R_MAGIC    3u   // magic 不是 'VKGR'
#define RKG_VID_CTX_R_VERSION  4u   // 版本不是 1
#define RKG_VID_CTX_R_UNIT     5u   // 单元号与节点表给的单元号不一致
#define RKG_VID_CTX_R_TOTAL    6u   // GPU_VIDEO 的 CtxRefused[] 的长度

typedef struct _RKG_VID_CTX_RES {
  uint32_t Reason;    // RKG_VID_CTX_R_*
  uint32_t Size;      // 收到的长度（Reason 为 R_SIZE 时日志要的值）
  uint32_t Magic;     // 收到的 magic（R_MAGIC 时）
  uint32_t Version;   // 收到的版本（R_VERSION 时）
  uint32_t Unit;      // 收到的单元号（R_UNIT 时）
  uint32_t Flags;     // 私有数据的标志位：受理时也回填，非 0 由调用点写一行 D
} RKG_VID_CTX_RES;

// 受理判定。Priv 为空或长度不足时连字段都不读：长度不足的那份数据里后面的字段不在调用者给的缓冲里。
//   T 是节点表，节点序决定期望的单元号（RkgVidNodeUnit）。返回 Out->Reason（Out 可为 NULL）。
static __inline uint32_t
RkgVidCtxAccept (uint32_t Size, const RKG_VID_CTX_PRIV *Priv, const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal,
                 RKG_VID_CTX_RES *Out)
{
  RKG_VID_CTX_RES R;
  uint32_t         Expected;

  R.Reason = RKG_VID_CTX_R_OK;
  R.Size = Size;
  R.Magic = 0u;
  R.Version = 0u;
  R.Unit = 0u;
  R.Flags = 0u;
  if (Size < (uint32_t)sizeof(RKG_VID_CTX_PRIV)) {
    R.Reason = RKG_VID_CTX_R_SIZE;
    goto Done;
  }
  if (Priv == NULL) {
    R.Reason = RKG_VID_CTX_R_NULL;
    goto Done;
  }
  R.Magic = Priv->Magic;
  R.Version = Priv->Version;
  R.Unit = Priv->Unit;
  R.Flags = Priv->Flags;
  if (R.Magic != (uint32_t)RKG_VID_CTX_PRIV_MAGIC) {
    R.Reason = RKG_VID_CTX_R_MAGIC;
    goto Done;
  }
  if (R.Version != (uint32_t)RKG_VID_CTX_PRIV_VERSION) {
    R.Reason = RKG_VID_CTX_R_VERSION;
    goto Done;
  }
  Expected = RkgVidNodeUnit(T, NodeOrdinal);
  if (Expected == RKG_VID_NODE_UNIT_NONE || R.Unit != Expected) {
    R.Reason = RKG_VID_CTX_R_UNIT;
    goto Done;
  }

Done:
  if (Out != NULL) {
    *Out = R;
  }
  return R.Reason;
}

// 依赖引擎组的掩码：节点 0 为 0x1，视频节点为 1 << 节点序（0x2、0x4、0x8）。复位分组与超时的处理一致——作业超时只
//   复位出事的那个视频引擎，3D 与其余视频节点的作业和状态不变（docs\video\engine\engine-reset\design.md）
static __inline uint32_t
RkgVidDepGroupMask (const RKG_VID_NODE_TABLE *T, uint32_t NodeOrdinal)
{
  if (NodeOrdinal == RKG_VID_NODE_3D || RkgVidNodeUnit(T, NodeOrdinal) == RKG_VID_NODE_UNIT_NONE) {
    return 0x1u;
  }
  return 1u << NodeOrdinal;
}

// 节点序在不在报给系统的节点里：1 = 这个节点存在，0 = 按参数无效拒绝。节点 0 恒存在（只计算变体把它报成 OTHER，
//   编号不变）。视频节点的节点序连续（1 起到节点数减一），因此判据就是"节点序小于节点数"与"不超过节点序上限"，
//   不需要查节点表。视频不可用（上电链没有完成、硬件调度生效、只计算变体）时系统拿到 1 个节点，此后对视频节点的
//   任何请求——建上下文与四个按节点的查询接口——都在这里被拒，不落到视频的代码上，也一笔视频寄存器都不读。
static __inline uint32_t
RkgVidNodeExists (uint32_t NodeOrdinal, uint32_t NodeCount)
{
  if (NodeOrdinal == RKG_VID_NODE_3D) {
    return 1u;
  }
  return (NodeOrdinal < NodeCount && NodeOrdinal <= RKG_VID_NODE_MAX) ? 1u : 0u;
}

typedef struct _RKG_VID_ENG {
  uint32_t Responsive;   // 1 = 系统认为这个节点在响应
  uint32_t StallMs;      // 有作业正在执行时该作业已执行的毫秒数；没有作业时 0
} RKG_VID_ENG;

// 视频节点的引擎状态，三个视频节点用同一份判定。调用点按节点表取该节点的"在运行"标志、引擎号与复位状态作为入参。
//   视频单元没有运行固件，无法 ping：在运行时报响应（报不响应会让系统启动整卡恢复，而视频是可选功能），复位进行中
//   报不响应。StallMs 只在"该引擎在运行且有作业在执行"时非 0，超过每作业超时的一半时系统会提前安排检查。
//   返回 Out->Responsive（Out 可为 NULL）。
static __inline uint32_t
RkgVidEngineStatus (uint32_t VideoRunning, uint32_t JobActive, uint32_t JobElapsedMs, uint32_t ResetInProgress,
                    RKG_VID_ENG *Out)
{
  RKG_VID_ENG E;

  E.Responsive = 1u;
  E.StallMs = 0u;
  if (ResetInProgress != 0u) {
    E.Responsive = 0u;
  } else if (VideoRunning != 0u && JobActive != 0u) {
    E.StallMs = JobElapsedMs;
  }
  if (Out != NULL) {
    *Out = E;
  }
  return E.Responsive;
}

// 时钟标定（DxgkDdiCalibrateGpuClock）入参判定结果。
// 视频单元自身均无按节点的时钟计数器，视频队列的时间戳由伴随的 Mali 队列写入，计数器即为节点 0 的 GPU_TIMESTAMP。
// 当节点序在当前已报告的节点范围内且引擎序为 0 时，节点 0 与所有已报告的视频节点均受理并返回节点 0 的同一组读数。
// 判定次序：设备句柄 → 输出缓冲指针 → 节点序范围（复用 RkgVidNodeExists）→ 引擎序（单物理适配器仅报告引擎 0）。
#define RKG_VID_CAL_R_OK       0u   // 受理：读取节点 0 的时钟标定读数
#define RKG_VID_CAL_R_ADAPTER  1u   // 设备句柄为空
#define RKG_VID_CAL_R_OUT      2u   // 输出结构指针为空
#define RKG_VID_CAL_R_NODE     3u   // 节点序不在当前已报告的节点范围内
#define RKG_VID_CAL_R_ENGINE   4u   // 引擎序不为 0

// 判定按节点的时钟标定请求是否可受理；任意 IRQL 无锁纯函数；返回 1 表示受理，0 表示拒绝，ReasonOut 非空时写入原因码。
static __inline uint32_t
RkgVidCalibrateSupported (uint32_t HasAdapter, uint32_t HasOut, uint32_t NodeOrdinal, uint32_t NodeCount,
                          uint32_t EngineOrdinal, uint32_t *ReasonOut)
{
  uint32_t Reason = RKG_VID_CAL_R_OK;

  if (HasAdapter == 0u) {
    Reason = RKG_VID_CAL_R_ADAPTER;
  } else if (HasOut == 0u) {
    Reason = RKG_VID_CAL_R_OUT;
  } else if (RkgVidNodeExists(NodeOrdinal, NodeCount) == 0u) {
    Reason = RKG_VID_CAL_R_NODE;
  } else if (EngineOrdinal != 0u) {
    Reason = RKG_VID_CAL_R_ENGINE;
  }
  if (ReasonOut != NULL) {
    *ReasonOut = Reason;
  }
  return (Reason == RKG_VID_CAL_R_OK) ? 1u : 0u;
}
