// vid_ids.h：视频引擎号与节点序——引擎号 RKG_VID_ENGINE_*（GPU_VIDEO 的 Eng 下标）、引擎数、主引擎数与引擎号上界，
//   以及节点序 RKG_VID_NODE_3D / _DECODE / _AV1 与节点序的上限。只有宏、不包含任何头：video_calc.h、
//   gpu_rtpm_calc.h 与 rk3588gpu.h（RKG_REPORT_NODES 按主引擎数定长）包含它，不必为几个编号借整个视频计算头。
//   核对引擎号次序与上界的静态断言、主引擎表与节点表在 video_calc.h；取值的含义见
//   docs\video\engine\nodes\design.md 与 docs\video\engine\multicore\design.md。
// 文档：VID-ENG-NODE、VID-ENG-MCORE
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

// ---- 引擎号 -------------------------------------------------------------------------------------------------------
// 作业队列按引擎：引擎号是 GPU_VIDEO 的 Eng 下标，每个视频引擎一套队列、锁与计数，节点表把节点序换成引擎号。
//   第二引擎（vdec1、编码核 1 与 RGA3 核 1）有自己的队列与描述，但不产生自己的节点。
#define RKG_VID_ENGINE_VDEC0       0u   // vdec0：VDPU381，节点 1 的主引擎
#define RKG_VID_ENGINE_AV1         1u   // AV1：VDPU981
#define RKG_VID_ENGINE_VENC0       2u   // 编码核 0：VEPU580
#define RKG_VID_ENGINE_VDEC1       3u   // vdec1：VDPU381 的第二个解码核（与 vdec0 同一节点 1，主引擎 vdec0）
#define RKG_VID_ENGINE_VENC1       4u   // 编码核 1：VEPU580 的第二个编码核（与编码核 0 同一编码节点，主引擎编码核 0）
#define RKG_VID_ENGINE_VDPU121     5u   // VDPU121：MPEG-1/2、MPEG-4、H.263、VP8 解码（旧格式解码单元，节点在编码节点之后）
#define RKG_VID_ENGINE_JPEGD       6u   // rkjpegd：JPEG 解码（节点接在 VDPU121 节点之后）
#define RKG_VID_ENGINE_JPEGE0      7u   // VEPU121 的核 0：JPEG 编码，主引擎是它自己（节点接在 rkjpegd 节点之后）
#define RKG_VID_ENGINE_JPEGE1      8u   // VEPU121 的核 1：与核 0 同一开关、同一 IP，每核一个引擎与一个节点
#define RKG_VID_ENGINE_JPEGE2      9u   // VEPU121 的核 2
#define RKG_VID_ENGINE_JPEGE3      10u  // VEPU121 的核 3
#define RKG_VID_ENGINE_RGA3_0      11u  // RGA3 的核 0：二维加速，"RGA3" 视频处理节点的主引擎（节点接在 VEPU121 四核之后）
#define RKG_VID_ENGINE_RGA3_1      12u  // RGA3 的核 1：同一节点的第二引擎（主引擎核 0；单独上电时不自成节点，不收作业）
#define RKG_VID_ENGINE_IEP2        13u  // IEP2：去隔行，"IEP2" 视频处理节点的主引擎（节点接在 RGA3 节点之后）
#define RKG_VID_ENGINE_COUNT       14u  // 有引擎描述（vdec.c 的指针表 vidEngDesc）的引擎数：Eng[] 的长度与按引擎号遍历的上界

// 主引擎数：有引擎描述、且自己是自己主引擎的引擎数（见 video_calc.h 的 RkgVidMcoreMaster）。第二引擎不产生自己的节点，节点上限
//   （RKG_VID_NODE_MAX）与有中断上报器的节点数（rk3588gpu.h 的 RKG_REPORT_NODES）跟随它，不再跟随 RKG_VID_ENGINE_COUNT。
//   单元的包加一个主引擎的引擎描述时把它加 1；加第二引擎（编码核 1、RGA3 核 1）的描述时不改
#define RKG_VID_ENGINE_MASTER_COUNT 11u
// 引擎号的上界：按引擎号的"已上电"数组（RkgVidNodeLayoutEng 的入参）与节点表（RKG_VID_NODE_TABLE）都按它定长，
//   已定下号的引擎都在它之内。加一个新引擎号时把它加 1
#define RKG_VID_ENGINE_SLOTS       14u

// ---- 节点序 -------------------------------------------------------------------------------------------------------
// 节点序。vdec0 排在最前、AV1 排在 vdec0 之后，两者可用时总是节点 1 与节点 2；编码核 0、VDPU121、rkjpegd 依次排在
//   其后，可用时取前面单元之后的下一个节点序（前面有哪个单元没起来就往前移）。节点序不小于 RKG_VID_NODE_COUNT_MAX 的请求一律按"超出节点数"拒绝
#define RKG_VID_NODE_3D            0u   // 节点 0：3D，不走节点表（元数据由 ddi.c 原有的分支给）
#define RKG_VID_NODE_DECODE        1u   // vdec0（VDPU381）的节点序；vdec1 在运行时是这一节点的第二引擎，不占节点序
#define RKG_VID_NODE_AV1           2u   // AV1（VDPU981）的节点序
// 视频节点的最大节点序：每个主引擎最多一个节点，因此等于主引擎数（RKG_VID_ENGINE_MASTER_COUNT）。它是上限，不是报出的
//   节点数（报出的节点数是节点表的 Count，按哪些单元在运行算出）；主引擎数加 1 时上限随之加 1，单元没有起来时报出的
//   节点数不变。第二引擎（vdec1 与编码核 1）不占节点序，加它们的描述不改这个上限
#define RKG_VID_NODE_MAX           RKG_VID_ENGINE_MASTER_COUNT
#define RKG_VID_NODE_COUNT_MAX     (RKG_VID_NODE_MAX + 1u)   // 报出的节点数上限（含节点 0）
