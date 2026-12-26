// test_vid_node.c：hosttest_core 的用例之一，覆盖视频节点——节点表与节点序、建上下文的受理、引擎集合与上限、
//   各单元作主引擎的组合。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// VID-ENG-NODE（节点与上下文，header-only video_calc.h）：视频单元报告成 GPU 适配器上的节点 1（vdec0 = VDPU381）、
//   节点 2（AV1 = VDPU981），编码核 0（VEPU580）可用时排在它们之后（节点 3、2 或 1，见下一节 VID-ENG-NODE venc）。
//   这一节的用例都按 VideoEnc 为 0 的节点表（g_vidNodes：只有节点 1 与节点 2）回答，期望值与并入编码之前逐值相同。
//   覆盖节点数的判定（两条上电链都完成才报 3；AV1 不可用报 2；视频不可用、硬件调度生效、只计算变体各报 1）、视频节点
//   的元数据（类型、名字、GpuMmu / IoMmu 与三个调度标志位）、视频上下文私有数据的受理与按节点的单元号分流（单元号必须
//   等于节点表给这个节点序的单元号）、依赖引擎组的掩码、引擎状态的四种判定与按节点的时钟标定。
//   真实输入：产品号与单测的设想值照其余视频用例；单元号按 rk3588gpu_wddm.h 取 1（VDPU381）、2（VDPU981）、
//   0（未指定）、3 与 0xFFFF（超出已定义的单元）；私有数据取 length 12（短于结构）与 magic 'XKGR'（3D 上下文那一份，
//   真实的误用）。节点数的四项取开发板判据的配置：缺省不设 VideoEnable（上电链没走）、VideoEnable = 2 且视频上电链
//   完成、VideoAv1 = 2 且 AV1 上电链完成、HwSch = 1（第五项 EncUpDone 在这一节一律取 0）。

// 节点表：VideoEnc 为 0（编码节点不报告）的布局——节点 1 = vdec0、节点 2 = AV1，与并入编码之前的节点序相同。
//   现有用例按它核对，期望值与对照表逐值相同。表是手写的：下面第 2 段有一例把它与 RkgVidNodeLayout(1, 1, 0, 0, 0)
//   的结果逐字段比较，两处改一处而忘了另一处时那一例失败
RKG_VID_NODE_TABLE g_vidNodes = {
  3u,
  {
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },
    { RKG_VID_ENGINE_VDEC0,  RKG_VID_SUB_UNIT_VDPU381, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU381 },
    { RKG_VID_ENGINE_AV1,    RKG_VID_SUB_UNIT_VDPU981, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_NAME_VDPU981 },
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 3：编码核没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 4：VDPU121 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 5：rkjpegd 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 6：核 0 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 7：核 1 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 8：核 2 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 9：核 3 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 10：RGA3 核 0 没上电
    { RKG_VID_ENGINE_COUNT,  0u,                     RKG_VID_NODE_TYPE_NONE,   RKG_VID_NODE_NAME_NONE   },   // 节点 11：IEP2 没上电
  }
};

// 造一份合格的视频上下文私有数据（magic 'VKGR'、版本 1、单元号 1、标志位 0）
static void
VidCtxMake (RKG_VID_CTX_PRIV *P)
{
  memset(P, 0, sizeof(*P));
  P->Magic = (uint32_t)RKG_VID_CTX_PRIV_MAGIC;
  P->Version = (uint16_t)RKG_VID_CTX_PRIV_VERSION;
  P->Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU381;
}

void
TestVidNode (void)
{
  RKG_VID_CTX_PRIV P;
  RKG_VID_CTX_RES  R;
  RKG_VID_ENG      E;
  RKG_VID_NODE_META M;
  uint32_t         Code;
  uint32_t         I;

  Section("VID-ENG-NODE");

  // 1. 常量：节点序、节点数上限、单元号与私有数据的长度与原因个数。视频节点的最大节点序等于主引擎数（rkjpegd 之后的
  //    四个 VEPU121 核、RGA3 核 0 与 IEP2 各是一个主引擎，主引擎数 11），报出的节点数上限含节点 0 是 12
  Check(RKG_VID_NODE_3D == 0u && RKG_VID_NODE_DECODE == 1u && RKG_VID_NODE_AV1 == 2u && RKG_VID_NODE_MAX == 11u &&
        RKG_VID_NODE_COUNT_MAX == 12u,
        "node 0 is 3D, node 1 is vdec0, node 2 is AV1, node 3 can be the encoder; at most eleven nodes");
  Check(RKG_VID_SUB_UNIT_VDPU381 == 1u && RKG_VID_SUB_UNIT_VDPU981 == 2u &&
        RKG_VID_NODE_AV1 == RKG_VID_SUB_UNIT_VDPU981,
        "the unit number equals the node ordinal: VDPU381 = 1 (node 1), VDPU981 = 2 (node 2)");
  Check(sizeof(RKG_VID_CTX_PRIV) == 16u && RKG_VID_CTX_R_TOTAL == 6u && RKG_VID_CTX_R_OK != RKG_VID_CTX_R_TOTAL,
        "RKG_VID_CTX_PRIV is 16 bytes and there are six acceptance reasons; \"accepted\" is outside them");

  // 2. 节点数的十六种组合（编码核不报告）：视频上电链没完成或只计算变体 → 1；硬件调度不再抑制视频节点
  //    （混合调度下节点 0 走硬件队列，视频节点仍走软件调度）；视频可用而 AV1 没起来 → 2；两条都可用 → 3
  {
    uint32_t Up, Av1, Hw, Mc;
    uint32_t Want;

    for (I = 0u; I < 16u; I++) {
      Up = (I & 1u) ? 1u : 0u;
      Av1 = (I & 2u) ? 1u : 0u;
      Hw = (I & 4u) ? 1u : 0u;
      Mc = (I & 8u) ? 1u : 0u;
      Want = ((Up == 0u) || (Mc != 0u)) ? 1u : ((Av1 != 0u) ? 3u : 2u);
      Check(RkgVidNodeCount(Up, Av1, 0u, Hw, Mc) == Want,
            "node count combination %u: video up=%u, AV1 up=%u, HwSch=%u, compute-only=%u -> %u node(s)",
            I, Up, Av1, Hw, Mc, Want);
    }
  }
  Check(RkgVidNodeCount(1u, 1u, 0u, 0u, 0u) == 3u && RkgVidNodeCount(1u, 1u, 0u, 1u, 0u) == 3u,
        "both video units enabled under HwSch=0 and HwSch=1 -> three nodes (VDPU381 and VDPU981)");
  Check(RkgVidNodeCount(1u, 0u, 0u, 0u, 0u) == 2u && RkgVidNodeCount(1u, 0u, 0u, 1u, 0u) == 2u,
        "vdec0 only (AV1 off) under HwSch=0 and HwSch=1 -> two nodes: node 2 is not reported");
  Check(RkgVidNodeCount(0u, 1u, 0u, 0u, 0u) == 1u && RkgVidNodeCount(0u, 1u, 0u, 1u, 0u) == 1u,
        "vdec0 disabled -> one node under HwSch=0 and HwSch=1: AV1 alone cannot report node 2");
  Check(RkgVidNodeCount(1u, 1u, 0u, 1u, 1u) == 1u,
        "compute-only variant (with HwSch=1) -> one node, never zero and never more than three");

  // 3. 视频节点的元数据：节点 1 与节点 2 的类型相同（ddi.c 映射到 DXGK_ENGINE_TYPE_VIDEO_DECODE），名字不同；
  //    GpuMmuSupported 为 TRUE、IoMmuSupported 为 FALSE、三个调度标志位为 0。节点 0 与超出范围的节点序不归本函数
  Check(RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_DECODE, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VDPU381 &&
        M.GpuMmu == 1u && M.IoMmu == 0u && M.SchedFlags == 0u,
        "node 1 metadata: VDPU381 (video decode), GPU MMU yes, IOMMU no, scheduling flags 0");
  Check(RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_AV1, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VDPU981 &&
        M.GpuMmu == 1u && M.IoMmu == 0u && M.SchedFlags == 0u,
        "node 2 metadata: VDPU981 (video decode), the rest the same as node 1");
  Check(RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_AV1, NULL) == 1u,
        "no out parameter: node 2 is still a video node and gets the same answer");
  Check(RKG_VID_NODE_NAME_VDPU381 != RKG_VID_NODE_NAME_VDPU981,
        "the two video nodes have different names: the AV1 unit is not named like vdec0");
  Check((RKG_VID_NODE_META_SCHED_CONTEXT | RKG_VID_NODE_META_SCHED_RING | RKG_VID_NODE_META_SCHED_INFLIGHT) == 0x7u &&
        RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_AV1, &M) == 1u && M.SchedFlags == 0u,
        "the three scheduling bits are defined and none is set: the system does not create a hardware queue for them");
  Check(RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_3D, &M) == 0u && RkgVidNodeMetaVideo(&g_vidNodes, 3u, &M) == 0u &&
        M.Name == RKG_VID_NODE_NAME_NONE && M.GpuMmu == 0u,
        "node 0 and out-of-range ordinals are not video nodes: node 0 keeps its existing metadata path");

  // 4. 私有数据合格（magic 'VKGR'、版本 1、单元号与节点序一致、标志位 0）
  VidCtxMake(&P);
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_OK && R.Reason == RKG_VID_CTX_R_OK && R.Flags == 0u && R.Magic == 0x564B4752u,
        "node 1: a 16-byte RKG_VID_CTX_PRIV ('VKGR', version 1, unit 1, flags 0) is accepted");
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, NULL) == RKG_VID_CTX_R_OK,
        "no out parameter: the same private data is still accepted");
  P.Flags = 0xFFFFFFFFu;
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_OK && R.Flags == 0xFFFFFFFFu,
        "flags 0xffffffff are accepted (no bit is defined yet) and echoed so the caller can log them");

  // 5. 长度与指针：长度排在指针前面判——长度不足时连字段都不读
  VidCtxMake(&P);
  Code = RkgVidCtxAccept(12u, &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_SIZE && R.Size == 12u && R.Magic == 0u,
        "size 12 < 16 -> code 2 and no field is read (the copy did not happen)");
  Code = RkgVidCtxAccept(0u, &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_SIZE && R.Size == 0u, "size 0 -> code 2 (an empty private data block)");
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), NULL,&g_vidNodes,  RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_NULL, "no private data pointer with a 16-byte size -> code 1");
  Code = RkgVidCtxAccept(15u, &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_SIZE && R.Size == 15u, "one byte short (15) -> code 2");

  // 6. magic：'XKGR' 是 3D 上下文的魔数（真实的误用），0 是没填
  VidCtxMake(&P);
  P.Magic = (uint32_t)RKG_CTX_PRIV_MAGIC;
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(RKG_CTX_PRIV_MAGIC == 0x584B4752u && Code == RKG_VID_CTX_R_MAGIC && R.Magic == 0x584B4752u,
        "magic 'XKGR' (the 3D context magic) -> code 3, the offending value is reported");
  P.Magic = 0u;
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_MAGIC && R.Magic == 0u && R.Version == 1u,
        "magic 0 (not filled in) -> code 3; the version is still reported and the unit is not judged");
  VidCtxMake(&P);
  P.Magic = (uint32_t)RKG_VID_SUB_PRIV_MAGIC;
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_MAGIC && R.Magic == 0x574B4752u,
        "magic 'WKGR' (the video submit magic) -> code 3: a submit block does not build a context");

  // 7. 版本：0 是未定，2 是下一版
  VidCtxMake(&P);
  P.Version = 0u;
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_VERSION && R.Version == 0u, "version 0 (unset) -> code 4");
  P.Version = 2u;
  Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R);
  Check(Code == RKG_VID_CTX_R_VERSION && R.Version == 2u, "version 2 (a later revision) -> code 4");
  Check(RkgVidCtxAccept(12u, &P, &g_vidNodes, RKG_VID_NODE_DECODE, &R) == RKG_VID_CTX_R_SIZE,
        "size wins over the fields: 12 bytes with a wrong version still reports code 2");

  // 8. 建上下文的分流表：单元号必须与节点序一致，两个方向、未指定、别的单元与超出已定义的值都拒绝
  {
    static const struct {
      uint32_t Node;
      uint32_t Unit;
      uint32_t Want;
    } Cases[] = {
      { RKG_VID_NODE_DECODE, RKG_VID_SUB_UNIT_VDPU381, RKG_VID_CTX_R_OK },
      { RKG_VID_NODE_AV1,    RKG_VID_SUB_UNIT_VDPU981, RKG_VID_CTX_R_OK },
      { RKG_VID_NODE_DECODE, RKG_VID_SUB_UNIT_VDPU981, RKG_VID_CTX_R_UNIT },
      { RKG_VID_NODE_AV1,    RKG_VID_SUB_UNIT_VDPU381, RKG_VID_CTX_R_UNIT },
      { RKG_VID_NODE_DECODE, 0u,                      RKG_VID_CTX_R_UNIT },
      { RKG_VID_NODE_AV1,    0u,                      RKG_VID_CTX_R_UNIT },
      { RKG_VID_NODE_3D,     RKG_VID_SUB_UNIT_VDPU381, RKG_VID_CTX_R_UNIT },
      { 3u,                  RKG_VID_SUB_UNIT_VDPU981, RKG_VID_CTX_R_UNIT },
      { RKG_VID_NODE_DECODE, 3u,                      RKG_VID_CTX_R_UNIT },
      { RKG_VID_NODE_AV1,    0xFFFFu,                 RKG_VID_CTX_R_UNIT },
    };

    for (I = 0u; I < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); I++) {
      VidCtxMake(&P);
      P.Unit = (uint16_t)Cases[I].Unit;
      Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &g_vidNodes, Cases[I].Node, &R);
      Check(Code == Cases[I].Want && R.Unit == Cases[I].Unit,
            "context dispatch table row %u: node %u receives unit %u -> code %u",
            I, Cases[I].Node, Cases[I].Unit, Cases[I].Want);
    }
  }

  // 9. 节点在不在报出的节点里：节点 1 在 2 / 3 个节点时存在，节点 2 只在 3 个节点时存在；视频不可用时两个都拒绝
  Check(RkgVidNodeExists(RKG_VID_NODE_3D, 1u) == 1u && RkgVidNodeExists(RKG_VID_NODE_3D, 2u) == 1u &&
        RkgVidNodeExists(RKG_VID_NODE_3D, 3u) == 1u,
        "node 0 always exists (the compute-only variant reports it as OTHER, the ordinal does not change)");
  Check(RkgVidNodeExists(RKG_VID_NODE_DECODE, 1u) == 0u,
        "node 1 with one reported node (video not available) -> refused: no video register is read for it either");
  Check(RkgVidNodeExists(RKG_VID_NODE_DECODE, 2u) == 1u && RkgVidNodeExists(RKG_VID_NODE_DECODE, 3u) == 1u,
        "node 1 with two or three reported nodes -> exists");
  Check(RkgVidNodeExists(RKG_VID_NODE_AV1, 1u) == 0u && RkgVidNodeExists(RKG_VID_NODE_AV1, 2u) == 0u,
        "node 2 with one or two reported nodes (AV1 not available) -> refused");
  Check(RkgVidNodeExists(RKG_VID_NODE_AV1, 3u) == 1u, "node 2 with three reported nodes -> exists");
  Check(RkgVidNodeExists(3u, 3u) == 0u && RkgVidNodeExists(5u, 3u) == 0u && RkgVidNodeExists(3u, 4u) == 1u &&
        RkgVidNodeExists(4u, 4u) == 0u,
        "node 3 exists only when four nodes are reported (the encoder); node 4 and above never exist");

  // 10. NODEPERFDATA 按报出的节点受理：dxgkrnl 逐节点轮询，视频节点的询问必须答（频率取 GPU 的所选频率，两个视频
  //     节点与 GPU 共用 GPLL）；节点数不够时对应的节点仍被拒
  Check(RkgVidNodeExists(RKG_VID_NODE_3D, RkgVidNodeCount(1u, 1u, 0u, 0u, 0u)) == 1u &&
        RkgVidNodeExists(RKG_VID_NODE_DECODE, RkgVidNodeCount(1u, 1u, 0u, 0u, 0u)) == 1u &&
        RkgVidNodeExists(RKG_VID_NODE_AV1, RkgVidNodeCount(1u, 1u, 0u, 0u, 0u)) == 1u,
        "NODEPERFDATA answers nodes 0, 1 and 2 once three nodes are reported: their frequency is the GPU one");
  Check(RkgVidNodeExists(RKG_VID_NODE_AV1, RkgVidNodeCount(1u, 0u, 0u, 0u, 0u)) == 0u,
        "NODEPERFDATA: node 2 refused while only two nodes are reported (AV1 not available)");
  Check(RkgVidNodeExists(RKG_VID_NODE_DECODE, RkgVidNodeCount(1u, 1u, 0u, 1u, 0u)) == 1u &&
        RkgVidNodeExists(RKG_VID_NODE_AV1, RkgVidNodeCount(1u, 1u, 0u, 1u, 0u)) == 1u,
        "NODEPERFDATA: both video nodes are still answered under HwSch=1 (mixed scheduling reports video nodes)");
  Check(RkgVidNodeExists(RKG_VID_NODE_DECODE, RkgVidNodeCount(1u, 1u, 0u, 0u, 1u)) == 0u &&
        RkgVidNodeExists(RKG_VID_NODE_AV1, RkgVidNodeCount(1u, 1u, 0u, 0u, 1u)) == 0u,
        "NODEPERFDATA: both video nodes refused while only one node is reported (compute-only), the same predicate as "
        "the four query interfaces");

  // 11. 依赖引擎组：三个节点各成一组，一个视频节点的复位不牵动 3D 与另一个视频节点
  Check(RkgVidDepGroupMask(&g_vidNodes, RKG_VID_NODE_3D) == 0x1u && RkgVidDepGroupMask(&g_vidNodes, RKG_VID_NODE_DECODE) == 0x2u &&
        RkgVidDepGroupMask(&g_vidNodes, RKG_VID_NODE_AV1) == 0x4u,
        "dependent engine group: node 0 -> 0x1, node 1 -> 0x2, node 2 -> 0x4 (each reset touches only its own node)");

  // 12. 引擎状态：视频节点在运行时恒报响应；复位进行中报不响应；StallMs 只在有作业时非 0
  Check(RkgVidEngineStatus(1u, 0u, 0u, 0u, &E) == 1u && E.Responsive == 1u && E.StallMs == 0u,
        "running, queue idle -> responsive, stall 0 ms");
  Check(RkgVidEngineStatus(1u, 1u, 900u, 0u, &E) == 1u && E.Responsive == 1u && E.StallMs == 900u,
        "running with a job that has been executing for 900 ms -> responsive, stall 900 ms");
  Check(RkgVidEngineStatus(0u, 0u, 0u, 0u, &E) == 1u && E.Responsive == 1u && E.StallMs == 0u,
        "a video node that is off (power-on chain failed, VideoEnable or VideoAv1 unset) -> still responsive: the node "
        "is optional, an unresponsive node would start an adapter reset");
  Check(RkgVidEngineStatus(1u, 1u, 900u, 1u, &E) == 0u && E.Responsive == 0u && E.StallMs == 0u,
        "a video node with a reset in progress -> not responsive, no stall");
  Check(RkgVidEngineStatus(0u, 1u, 900u, 0u, &E) == 1u && E.StallMs == 0u,
        "a job without a running unit is not reported as a stall (defensive: the queue is only fed while running)");
  Check(RkgVidEngineStatus(1u, 1u, 900u, 0u, NULL) == 1u, "no out parameter: the same answer");
  Check(RkgVidEngineStatus((uint32_t)0u, 0u, 0u, 0u, &E) == 1u && E.StallMs == 0u,
        "node 2 before its job queue is connected: AV1 not running yet, no stall, still responsive");

  // 13. 时钟标定：已报告的节点在引擎序为 0 时均返回节点 0 的读数；超出已报告节点范围、引擎序非 0 与空指针按各自原因拒绝。
  //     开发板实测输入：Nodes 取 1（VideoEnable=0 或只计算变体）、2（VideoEnable=1 仅 VDPU381）、3（VideoEnable=1 且打开
  //     VEPU580 或 VDPU981，d3d12probe -vaux 实测覆盖节点 0 direct/video_process、节点 1 video_decode、节点 2 video_encode），
  //     EngineOrdinal 取 0（非链接显示适配器的合法值）及 1、2、0xFFFFFFFF（越界值）。
  {
    uint32_t Why = 0xFFFFFFFFu;
    uint32_t N3 = RkgVidNodeCount(1u, 0u, 1u, 0u, 0u);

    Check(RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_3D, 1u, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_DECODE, 1u, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE &&
          RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_AV1, 1u, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "CalibrateGpuClock with 1 reported node (VideoEnable=0 or compute-only): node 0 ok, nodes 1 and 2 refused as bad node");
    Check(RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_3D, 2u, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_DECODE, 2u, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_AV1, 2u, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "CalibrateGpuClock with 2 reported nodes (board VideoEnable=1): nodes 0 and 1 ok, node 2 refused");
    Check(N3 == 3u &&
          RkgVidCalibrateSupported(1u, 1u, 0u, N3, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 1u, N3, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 2u, N3, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 3u, N3, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "CalibrateGpuClock with 3 reported nodes (board d3d12probe -vaux: 3D, VDPU381, VEPU580): nodes 0..2 ok, node 3 refused");
    Check(RkgVidCalibrateSupported(1u, 1u, 0u, N3, 1u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE &&
          RkgVidCalibrateSupported(1u, 1u, 1u, N3, 1u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE &&
          RkgVidCalibrateSupported(1u, 1u, 2u, N3, 2u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE &&
          RkgVidCalibrateSupported(1u, 1u, 0u, N3, 0xFFFFFFFFu, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE,
          "CalibrateGpuClock with non-zero EngineOrdinal (1, 2, 0xFFFFFFFF): refused on both 3D and video nodes");
    Check(RkgVidCalibrateSupported(0u, 0u, 99u, 0u, 5u, &Why) == 0u && Why == RKG_VID_CAL_R_ADAPTER &&
          RkgVidCalibrateSupported(1u, 0u, 99u, N3, 5u, &Why) == 0u && Why == RKG_VID_CAL_R_OUT &&
          RkgVidCalibrateSupported(1u, 1u, 3u, N3, 5u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "CalibrateGpuClock precedence: null adapter -> R_ADAPTER, null output -> R_OUT, bad node before bad engine -> R_NODE");
    Check(RkgVidCalibrateSupported(1u, 1u, 0u, 0u, 0u, NULL) == 1u &&
          RkgVidCalibrateSupported(1u, 1u, 1u, 0u, 0u, NULL) == 0u &&
          RkgVidCalibrateSupported(1u, 1u, 2u, N3, 0u, NULL) == 1u,
          "CalibrateGpuClock with NULL ReasonOut and unset NodeCount=0: node 0 ok, node 1 refused, valid video node ok");
  }
}

// =====================================================================================================================
// VID-ENG-NODE venc（节点表与编码节点，header-only video_calc.h）：三个视频单元按 vdec0、AV1、编码核 0 的固定次序编成
//   连续的节点序，节点表给出每个节点序的引擎号、单元号、引擎类型与名字；按节点序回答的查询（引擎换算、单元号、元数据、
//   依赖引擎组、建上下文的分流与影子页表的选择）一律查这张表。VideoEnc 为 0 时节点序、节点数与元数据与并入编码之前
//   逐值相同（上面 VID-ENG-NODE 的现有用例按 g_vidNodes 原样通过）。
//   真实输入：三个开关的取值——VideoEnable、VideoAv1 与 VideoEnc 各取 0（缺省，上电链没走）、1（上电链完成）与 2
//   （一次性 1），组合出八种"单元在不在运行"；编码核的单元号按 rk3588gpu_wddm.h 取 3（VEPU580），另取 0
//   （未指定）、1、2 与 0xFFFF（超出已定义的单元）作拒绝一侧的输入；私有数据用 VidCtxMake 造的合格一份。
// =====================================================================================================================

// 系统接口日志按单元号分三档的写法（QueryEngineStatus、ResetEngine 两行）：参照用，逐字抄自 ddi.c 的同一段。
static void
VidSysOldStatusLine (char *Buf, size_t Cap, uint32_t Unit, uint32_t Node, uint32_t Engine, uint32_t Resp, uint32_t Stall)
{
  if (Unit == RKG_VID_SUB_UNIT_VDPU381) {
    snprintf(Buf, Cap, "ddi: QueryEngineStatus node %u engine %u (video decode, node %u): responsive %u, stall %u ms; "
             "the video unit runs no firmware (no ping), the job queue reports the running job",
             Node, Engine, Node, Resp, Stall);
  } else if (Unit == RKG_VID_SUB_UNIT_VDPU981) {
    snprintf(Buf, Cap, "ddi: QueryEngineStatus node %u engine %u (video decode, node %u VDPU981): responsive %u, stall "
             "%u ms; the video unit runs no firmware (no ping), the job queue reports the running job",
             Node, Engine, Node, Resp, Stall);
  } else {
    snprintf(Buf, Cap, "ddi: QueryEngineStatus node %u engine %u (video encode, node %u VEPU580): responsive %u, stall "
             "%u ms; the video unit runs no firmware (no ping), the job queue reports the running job",
             Node, Engine, Node, Resp, Stall);
  }
}

// 现行写法：格式串与实参与 ddi.c 的 RkgDxgkQueryEngineStatus 相同
static void
VidSysNewStatusLine (char *Buf, size_t Cap, const RKG_VID_ENG_SYS *Sys, uint32_t Unit, uint32_t Node, uint32_t Engine,
                     uint32_t Resp, uint32_t Stall)
{
  snprintf(Buf, Cap, "ddi: QueryEngineStatus node %u engine %u (video %s, node %u%s%s): responsive %u, stall %u ms; "
           "the video unit runs no firmware (no ping), the job queue reports the running job",
           Node, Engine, Sys->Kind, Node, RkgVidEngStatusUnitSep(Sys), RkgVidEngStatusUnitText(Sys, Unit), Resp, Stall);
}

// 引擎号 → 引擎描述的 Sys 字段（各单元文件的描述对象填的同三份，vdec.c 经指针表 vidEngDesc 取）；越界回 NULL（同 RkgVidEngSys）
static const RKG_VID_ENG_SYS *
VidSysOfEngine (uint32_t EngIx)
{
  switch (EngIx) {
  case RKG_VID_ENGINE_VDEC0: return &RkgVidEngSysVdec0;
  case RKG_VID_ENGINE_AV1:   return &RkgVidEngSysAv1;
  case RKG_VID_ENGINE_VENC0: return &RkgVidEngSysVenc0;
  default:                   return NULL;
  }
}

// 三种节点布局（三个单元都在、没有 AV1、编码核独自在节点 1）的每个视频节点：QueryEngineStatus 一行与对照行逐字相同、
//   ResetEngine 一行的编解码字样相同、建上下文的 VSI 失败行（按影子表的选择判）与按 VDPU981 判的结果相同
static void
TestVidEngSysLines (void)
{
  static const struct {
    uint32_t Up, Av1, Enc;
  } Lay[3] = { { 1u, 1u, 1u }, { 1u, 0u, 1u }, { 0u, 0u, 1u } };
  static const uint32_t Resp[2] = { 0u, 1u };
  static const uint32_t Stall[2] = { 0u, 2000u };
  RKG_VID_NODE_TABLE Tab;
  char               Old[512];
  char               New[512];
  uint32_t           L;
  uint32_t           N;
  uint32_t           K;
  uint32_t           Seen[RKG_VID_ENGINE_COUNT] = { 0u, 0u, 0u };

  for (L = 0u; L < 3u; L++) {
    uint32_t Count = RkgVidNodeLayout(Lay[L].Up, Lay[L].Av1, Lay[L].Enc, 0u, 0u, &Tab);

    for (N = 1u; N < Count; N++) {
      uint32_t               Unit = RkgVidNodeUnit(&Tab, N);
      uint32_t               Eng = RkgVidJobEngineOfNode(&Tab, N);
      const RKG_VID_ENG_SYS *Sys = RkgVidEngSysOr(VidSysOfEngine(Eng));
      int                    Same = 1;

      if (Eng < RKG_VID_ENGINE_COUNT) {
        Seen[Eng] = 1u;
      }
      for (K = 0u; K < 2u; K++) {
        VidSysOldStatusLine(Old, sizeof(Old), Unit, N, 0u, Resp[K], Stall[K]);
        VidSysNewStatusLine(New, sizeof(New), Sys, Unit, N, 0u, Resp[K], Stall[K]);
        Same = Same && (strcmp(Old, New) == 0);
      }
      Check(Same, "layout %u%u%u node %u (engine %u, unit %u %s): the QueryEngineStatus line is the same as before",
            Lay[L].Up, Lay[L].Av1, Lay[L].Enc, N, Eng, Unit, RkgVidJobUnitName(Unit));
      Check(strcmp(Sys->Kind, (Unit == RKG_VID_SUB_UNIT_VEPU580) ? "encode" : "decode") == 0 &&
            (RkgVidNodeShadowSet(&Tab, N) == RKG_VID_SHAD_PICK_VSI) == (Unit == RKG_VID_SUB_UNIT_VDPU981),
            "layout %u%u%u node %u: the ResetEngine line says %s; the VSI shadow failure line is chosen as before",
            Lay[L].Up, Lay[L].Av1, Lay[L].Enc, N, Sys->Kind);
    }
  }
  Check(Seen[RKG_VID_ENGINE_VDEC0] != 0u && Seen[RKG_VID_ENGINE_AV1] != 0u && Seen[RKG_VID_ENGINE_VENC0] != 0u,
        "the three layouts cover all three engines");

  /* 三个引擎各锁一行原文（节点 1 = vdec0、节点 2 = AV1、节点 3 = 编码核，三个单元都在时） */
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  VidSysNewStatusLine(New, sizeof(New), RkgVidEngSysOr(VidSysOfEngine(RkgVidJobEngineOfNode(&Tab, 1u))),
                      RkgVidNodeUnit(&Tab, 1u), 1u, 0u, 1u, 0u);
  Check(strcmp(New, "ddi: QueryEngineStatus node 1 engine 0 (video decode, node 1): responsive 1, stall 0 ms; the video "
                    "unit runs no firmware (no ping), the job queue reports the running job") == 0,
        "vdec0 line: no unit name after the node ordinal");
  VidSysNewStatusLine(New, sizeof(New), RkgVidEngSysOr(VidSysOfEngine(RkgVidJobEngineOfNode(&Tab, 2u))),
                      RkgVidNodeUnit(&Tab, 2u), 2u, 0u, 1u, 0u);
  Check(strcmp(New, "ddi: QueryEngineStatus node 2 engine 0 (video decode, node 2 VDPU981): responsive 1, stall 0 ms; the "
                    "video unit runs no firmware (no ping), the job queue reports the running job") == 0,
        "AV1 line: decode, unit name VDPU981");
  VidSysNewStatusLine(New, sizeof(New), RkgVidEngSysOr(VidSysOfEngine(RkgVidJobEngineOfNode(&Tab, 3u))),
                      RkgVidNodeUnit(&Tab, 3u), 3u, 0u, 0u, 2000u);
  Check(strcmp(New, "ddi: QueryEngineStatus node 3 engine 0 (video encode, node 3 VEPU580): responsive 0, stall 2000 ms; "
                    "the video unit runs no firmware (no ping), the job queue reports the running job") == 0,
        "encoder line: encode, unit name VEPU580");

  /* 引擎号越界（节点表里有单元而没有引擎，实际不出现）：回落到解码、不写单元名 */
  Check(RkgVidEngSysOr(NULL) == &RkgVidEngSysVdec0 && VidSysOfEngine(RKG_VID_ENGINE_COUNT) == NULL &&
        strcmp(RkgVidEngStatusUnitSep(&RkgVidEngSysVdec0), "") == 0 &&
        strcmp(RkgVidEngStatusUnitText(&RkgVidEngSysVdec0, RKG_VID_SUB_UNIT_VDPU381), "") == 0 &&
        strcmp(RkgVidEngStatusUnitText(&RkgVidEngSysAv1, RKG_VID_SUB_UNIT_VDPU981), "VDPU981") == 0 &&
        strcmp(RkgVidEngStatusUnitSep(&RkgVidEngSysVenc0), " ") == 0,
        "no descriptor: decode without a unit name; the unit segment is empty for vdec0 and ' <name>' for the others");
}

void
TestVidNodeVenc (void)
{
  static const struct {
    uint32_t Up;
    uint32_t Av1;
    uint32_t Enc;
    uint32_t Count;
    uint32_t Unit[RKG_VID_NODE_MAX + 1u];    // 期望的节点序 → 单元号（0 = 这个节点序没有视频节点）
  } Combos[8] = {
    /* 0: 三个单元都没有在运行 */ { 0u, 0u, 0u, 1u, { 0u, 0u, 0u, 0u } },
    /* 1: 只有 vdec0 在运行   */ { 1u, 0u, 0u, 2u, { 0u, 1u, 0u, 0u } },
    /* 2: 只有 AV1 在运行     */ { 0u, 1u, 0u, 1u, { 0u, 0u, 0u, 0u } },   // AV1 的上电依赖 vdec0：不计
    /* 3: vdec0 与 AV1        */ { 1u, 1u, 0u, 3u, { 0u, 1u, 2u, 0u } },
    /* 4: 只有编码核在运行     */ { 0u, 0u, 1u, 2u, { 0u, 3u, 0u, 0u } },
    /* 5: vdec0 与编码核       */ { 1u, 0u, 1u, 3u, { 0u, 1u, 3u, 0u } },
    /* 6: AV1 与编码核         */ { 0u, 1u, 1u, 2u, { 0u, 3u, 0u, 0u } },   // AV1 不计，编码核是节点 1
    /* 7: 三个单元都在运行     */ { 1u, 1u, 1u, 4u, { 0u, 1u, 2u, 3u } },
  };
  RKG_VID_NODE_TABLE Tab;
  RKG_VID_NODE_META  M;
  RKG_VID_CTX_PRIV   P;
  RKG_VID_CTX_RES    R;
  uint32_t           Code;
  uint32_t           Bad;
  uint32_t           I;
  uint32_t           Ord;

  Section("VID-ENG-NODE venc");

  // 1. 常量：节点类型、名字、编码核的单元号与节点表的长度。单元号 3 与提交私有数据的单元号是同一个值
  Check(RKG_VID_NODE_TYPE_NONE == 0u && RKG_VID_NODE_TYPE_DECODE == 1u && RKG_VID_NODE_TYPE_ENCODE == 2u &&
        RKG_VID_NODE_NAME_VEPU580 == 3u && RKG_VID_SUB_UNIT_VEPU580 == 3u && RKG_VID_ENGINE_VENC0 == 2u &&
        RKG_VID_NODE_MAX == 11u && RKG_VID_NODE_COUNT_MAX == 12u,
        "node types are 0 none, 1 decode, 2 encode; the encoder is name 3, unit 3, engine 2; at most twelve nodes");
  Check(strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VDPU381), "VDPU381") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VDPU981), "VDPU981") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU580), "VEPU580") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_NONE), "?") == 0 &&
        strcmp(RkgVidNodeNameText(0xFFFFFFFFu), "?") == 0,
        "node name text: 1 VDPU381, 2 VDPU981, 3 VEPU580, everything else '?'");
  Check(strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU580), "VEPU580") == 0,
        "the unit name used by the refusal lines knows unit 3 (VEPU580)");

  // 2. 缺省表与 RkgVidNodeLayout(1, 1, 0, 0, 0) 逐字段相同：VideoEnc 为 0 时现有用例按 g_vidNodes 核对，
  //    表是手写的，这一例把它与纯函数的结果锁在一起
  (void)RkgVidNodeLayout(1u, 1u, 0u, 0u, 0u, &Tab);
  Bad = 0u;
  if (Tab.Count != g_vidNodes.Count) {
    Bad++;
  }
  for (Ord = 0u; Ord <= RKG_VID_NODE_MAX; Ord++) {
    if (Tab.Node[Ord].EngIx != g_vidNodes.Node[Ord].EngIx || Tab.Node[Ord].Unit != g_vidNodes.Node[Ord].Unit ||
        Tab.Node[Ord].Type != g_vidNodes.Node[Ord].Type || Tab.Node[Ord].Name != g_vidNodes.Node[Ord].Name) {
      Bad++;
    }
  }
  Check(Bad == 0u && Tab.Count == 3u && Tab.Node[RKG_VID_NODE_DECODE].Name == RKG_VID_NODE_NAME_VDPU381 &&
        Tab.Node[RKG_VID_NODE_AV1].Name == RKG_VID_NODE_NAME_VDPU981 && Tab.Node[RKG_VID_NODE_MAX].Unit == 0u,
        "the hand written table for VideoEnc=0 equals RkgVidNodeLayout(1, 1, 0, 0, 0): three nodes, node 3 empty");

  // 3. 八种组合：节点序、节点数、引擎号、单元号与类型。跳过的单元不占号；AV1 要有 vdec0 才计；编码核与两者无关
  for (I = 0u; I < 8u; I++) {
    uint32_t Want = 1u + ((Combos[I].Up != 0u) ? 1u : 0u) + ((Combos[I].Up != 0u && Combos[I].Av1 != 0u) ? 1u : 0u) +
                    ((Combos[I].Enc != 0u) ? 1u : 0u);
    uint32_t N;

    N = RkgVidNodeLayout(Combos[I].Up, Combos[I].Av1, Combos[I].Enc, 0u, 0u, &Tab);
    Check(N == Combos[I].Count && Want == Combos[I].Count &&
          RkgVidNodeCount(Combos[I].Up, Combos[I].Av1, Combos[I].Enc, 0u, 0u) == Combos[I].Count,
          "combination %u (vdec0 %u, AV1 %u, encoder %u): %u node(s), the same from RkgVidNodeCount",
          I, Combos[I].Up, Combos[I].Av1, Combos[I].Enc, Combos[I].Count);
    Bad = 0u;
    for (Ord = 1u; Ord <= RKG_VID_NODE_MAX; Ord++) {
      if (Tab.Node[Ord].Unit != Combos[I].Unit[Ord]) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "combination %u: node 1 unit %u, node 2 unit %u, node 3 unit %u (0 = that node does not exist)",
          I, Tab.Node[1].Unit, Tab.Node[2].Unit, Tab.Node[3].Unit);
    /* 每个报出的节点：引擎号、名字与元数据（解码或编码）与单元号一致；没报出的节点序按"没有视频节点"回答 */
    Bad = 0u;
    for (Ord = 1u; Ord <= RKG_VID_NODE_MAX; Ord++) {
      uint32_t Unit = Combos[I].Unit[Ord];

      if (Unit != 0u) {
        uint32_t Type = (Unit == RKG_VID_SUB_UNIT_VEPU580) ? RKG_VID_NODE_TYPE_ENCODE : RKG_VID_NODE_TYPE_DECODE;
        uint32_t Name = (Unit == RKG_VID_SUB_UNIT_VDPU381) ? RKG_VID_NODE_NAME_VDPU381
                        : ((Unit == RKG_VID_SUB_UNIT_VDPU981) ? RKG_VID_NODE_NAME_VDPU981 : RKG_VID_NODE_NAME_VEPU580);
        uint32_t Eng = (Unit == RKG_VID_SUB_UNIT_VDPU381) ? RKG_VID_ENGINE_VDEC0
                        : ((Unit == RKG_VID_SUB_UNIT_VDPU981) ? RKG_VID_ENGINE_AV1 : RKG_VID_ENGINE_VENC0);

        if (RkgVidJobEngineOfNode(&Tab, Ord) != Eng || RkgVidJobUnitOfEngine(&Tab, Eng) != Unit ||
            RkgVidJobNodeOfEngine(&Tab, Eng) != Ord ||
            RkgVidNodeMetaVideo(&Tab, Ord, &M) != 1u || M.Type != Type || M.Name != Name || M.GpuMmu != 1u ||
            M.IoMmu != 0u || M.SchedFlags != 0u || RkgVidNodeUnit(&Tab, Ord) != Unit ||
            RkgVidDepGroupMask(&Tab, Ord) != (1u << Ord)) {
          Bad++;
        }
      } else if (RkgVidJobEngineOfNode(&Tab, Ord) != RKG_VID_ENGINE_COUNT ||
                 RkgVidNodeMetaVideo(&Tab, Ord, &M) != 0u || M.Name != RKG_VID_NODE_NAME_NONE ||
                 RkgVidNodeUnit(&Tab, Ord) != 0u) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "combination %u: every reported node answers its engine, unit, type, name, metadata and dependent group; "
          "the nodes that are not reported have no engine, no unit and no metadata", I);
  }

  // 4. 编码节点在三种位置时的元数据：单元号 3 的节点报 VIDEO_ENCODE 的类型与 VEPU580 的名字，其余字段与解码节点相同；
  //    ddi.c 按 RKG_VID_NODE_TYPE_ENCODE 映射到 DXGK_ENGINE_TYPE_VIDEO_ENCODE
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  Check(RkgVidNodeMetaVideo(&Tab, 3u, &M) == 1u && M.Type == RKG_VID_NODE_TYPE_ENCODE &&
        M.Name == RKG_VID_NODE_NAME_VEPU580 && M.GpuMmu == 1u && M.IoMmu == 0u && M.SchedFlags == 0u,
        "the encoder is node 3 when both decoders run: video encode, VEPU580, gpu mmu yes, iommu no, no hw queue");
  (void)RkgVidNodeLayout(1u, 0u, 1u, 0u, 0u, &Tab);
  Check(Tab.Count == 3u && RkgVidNodeMetaVideo(&Tab, 2u, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VEPU580 &&
        RkgVidNodeMetaVideo(&Tab, 1u, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VDPU381,
        "without AV1 the encoder is node 2 and vdec0 is still node 1");
  (void)RkgVidNodeLayout(0u, 0u, 1u, 0u, 0u, &Tab);
  Check(Tab.Count == 2u && RkgVidNodeMetaVideo(&Tab, 1u, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VEPU580 &&
        RkgVidNodeMetaVideo(&Tab, 2u, &M) == 0u,
        "the encoder alone is node 1: its power-on chain does not need vdec0");

  // 5. 建上下文的分流：单元号必须等于节点表给这个节点序的单元号。编码节点收单元 3，收到 1 或 2 按单元号拒绝；
  //    节点 1、2 收到 3 也拒绝。单元 0（未指定）与 0xFFFF 一律拒绝
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  {
    static const struct {
      uint32_t Node;
      uint32_t Unit;
      uint32_t Want;
    } Cases[] = {
      { 1u, RKG_VID_SUB_UNIT_VDPU381,   RKG_VID_CTX_R_OK   },
      { 2u, RKG_VID_SUB_UNIT_VDPU981,   RKG_VID_CTX_R_OK   },
      { 3u, RKG_VID_SUB_UNIT_VEPU580,  RKG_VID_CTX_R_OK   },
      { 3u, RKG_VID_SUB_UNIT_VDPU381,   RKG_VID_CTX_R_UNIT },
      { 3u, RKG_VID_SUB_UNIT_VDPU981,   RKG_VID_CTX_R_UNIT },
      { 1u, RKG_VID_SUB_UNIT_VEPU580,  RKG_VID_CTX_R_UNIT },
      { 2u, RKG_VID_SUB_UNIT_VEPU580,  RKG_VID_CTX_R_UNIT },
      { 3u, 0u,                         RKG_VID_CTX_R_UNIT },
      { 3u, 0xFFFFu,                    RKG_VID_CTX_R_UNIT },
      { 0u, RKG_VID_SUB_UNIT_VEPU580,  RKG_VID_CTX_R_UNIT },
    };

    for (I = 0u; I < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); I++) {
      VidCtxMake(&P);
      P.Unit = (uint16_t)Cases[I].Unit;
      Code = RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, Cases[I].Node, &R);
      Check(Code == Cases[I].Want && R.Unit == Cases[I].Unit,
            "encoder dispatch row %u: node %u receives unit %u -> code %u", I, Cases[I].Node, Cases[I].Unit,
            Cases[I].Want);
    }
  }
  /* 编码核编在节点 2（AV1 没有起来）时，节点 2 收单元 3、不收单元 2；节点 1 仍是 vdec0 的单元 1 */
  (void)RkgVidNodeLayout(1u, 0u, 1u, 0u, 0u, &Tab);
  VidCtxMake(&P);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 2u, &R) == RKG_VID_CTX_R_OK &&
        RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 1u, &R) == RKG_VID_CTX_R_UNIT,
        "the encoder is node 2 without AV1: node 2 takes unit 3, node 1 still takes unit 1 only");
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU981;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 2u, &R) == RKG_VID_CTX_R_UNIT && R.Unit == 2u,
        "node 2 no longer takes unit 2 (VDPU981) when the encoder sits there: the reported unit is echoed");
  /* 编码核独自在节点 1：节点 1 收单元 3，不收单元 1（那时 vdec0 没有在运行，没有单元 1 的视频节点） */
  (void)RkgVidNodeLayout(0u, 0u, 1u, 0u, 0u, &Tab);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 1u, &R) == RKG_VID_CTX_R_OK,
        "the encoder alone on node 1 takes unit 3");
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU381;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 1u, &R) == RKG_VID_CTX_R_UNIT,
        "the encoder on node 1 does not take unit 1 (vdec0 is not running, so no node has unit 1)");

  // 6. 影子页表的选择：AV1 用 VSI 的那一份，vdec0 与编码节点共用第 2 版的那一份（编码核也是第 2 版的 IOMMU）
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  Check(RkgVidNodeShadowSet(&Tab, 1u) == RKG_VID_SHAD_PICK_V2 && RkgVidNodeShadowSet(&Tab, 2u) == RKG_VID_SHAD_PICK_VSI &&
        RkgVidNodeShadowSet(&Tab, 3u) == RKG_VID_SHAD_PICK_V2,
        "shadow table: vdec0 and the encoder share the v2 table, AV1 uses the vsi one");
  (void)RkgVidNodeLayout(1u, 0u, 1u, 0u, 0u, &Tab);
  Check(RkgVidNodeShadowSet(&Tab, 1u) == RKG_VID_SHAD_PICK_V2 && RkgVidNodeShadowSet(&Tab, 2u) == RKG_VID_SHAD_PICK_V2 &&
        RkgVidNodeShadowSet(&Tab, 3u) == RKG_VID_SHAD_PICK_V2,
        "without AV1 every video node builds the v2 shadow table (the encoder is the second user of it)");

  // 7. 依赖引擎组：每个视频节点自成一组（1 << 节点序），节点 0 是 0x1；越界与空项回 0x1
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  Check(RkgVidDepGroupMask(&Tab, 0u) == 0x1u && RkgVidDepGroupMask(&Tab, 1u) == 0x2u &&
        RkgVidDepGroupMask(&Tab, 2u) == 0x4u && RkgVidDepGroupMask(&Tab, 3u) == 0x8u &&
        RkgVidNodeExists(3u, Tab.Count) == 1u && RkgVidNodeExists(4u, Tab.Count) == 0u,
        "four nodes: dependent groups 0x1, 0x2, 0x4, 0x8; node 4 does not exist");
  Check(RkgVidDepGroupMask(&Tab, 4u) == 0x1u && RkgVidDepGroupMask(NULL, 1u) == 0x1u,
        "an ordinal outside the table and a null table fall back to the node 0 group");

  // 8. 硬件调度生效与只计算变体：混合调度下 HwSch=1 仍报出全部视频节点（编码节点在内），只计算变体仍只报节点 0
  Check(RkgVidNodeLayout(1u, 1u, 1u, 1u, 0u, &Tab) == 4u && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VDPU381 &&
        Tab.Node[2].Unit == RKG_VID_SUB_UNIT_VDPU981 && Tab.Node[3].Unit == RKG_VID_SUB_UNIT_VEPU580 &&
        RkgVidNodeLayout(1u, 1u, 1u, 0u, 1u, &Tab) == 1u && Tab.Node[1].Unit == 0u,
        "HwSch=1 still reports all video nodes (4 nodes, encoder included); compute-only variant keeps node 0 only");

  // 9. VideoEnc 为 0（编码节点不报告）：节点序、引擎号、单元号与元数据与并入编码之前逐值相同——现有用例按 g_vidNodes
  //    原样通过的那一组取值，这里再单独锁一次
  Check(g_vidNodes.Count == 3u && RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_DECODE) == RKG_VID_ENGINE_VDEC0 &&
        RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_AV1) == RKG_VID_ENGINE_AV1 &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_DECODE &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_NODE_AV1 &&
        RkgVidNodeUnit(&g_vidNodes, RKG_VID_NODE_DECODE) == RKG_VID_SUB_UNIT_VDPU381 &&
        RkgVidNodeUnit(&g_vidNodes, RKG_VID_NODE_AV1) == RKG_VID_SUB_UNIT_VDPU981 &&
        RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_DECODE, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VDPU381 &&
        RkgVidNodeMetaVideo(&g_vidNodes, RKG_VID_NODE_AV1, &M) == 1u && M.Name == RKG_VID_NODE_NAME_VDPU981,
        "VideoEnc=0: node 1 is vdec0 (engine 0, unit 1, VDPU381) and node 2 is AV1 (engine 1, unit 2, VDPU981), "
        "as before the encoder was added");
  /* 空表（还没算过节点数）：只有节点 0 存在，视频节点一笔寄存器都不读 */
  Check(RkgVidJobEngineOfNode(NULL, 1u) == RKG_VID_ENGINE_COUNT && RkgVidJobNodeOfEngine(NULL, 0u) == RKG_VID_NODE_3D &&
        RkgVidJobUnitOfEngine(NULL, 0u) == 0u && RkgVidNodeUnit(NULL, 1u) == RKG_VID_NODE_UNIT_NONE &&
        RkgVidNodeMetaVideo(NULL, 1u, NULL) == 0u && RkgVidNodeShadowSet(NULL, 2u) == RKG_VID_SHAD_PICK_V2,
        "no node table yet: no video node has an engine, a unit or metadata");

  // 10. 系统接口的两行日志与建上下文的两项判定（ddi.c）：按引擎描述取（RKG_VID_ENG_SYS、"在运行"、结果环）之后，
  //     同样的输入写出与改为按描述之前逐字相同的行，判定也相同
  TestVidEngSysLines();

  // 11. 时钟标定：编码节点及全部 9 个主引擎（含双核节点 vdec0+vdec1、venc0+venc1 与四个 VEPU121 核）上电时，
  //     节点 0～9 在 EngineOrdinal 为 0 时均受理，第二引擎不暴露 EngineOrdinal 1，越界节点序一律拒绝
  {
    uint32_t UpAll[RKG_VID_ENGINE_SLOTS];
    uint32_t Why = 0xFFFFFFFFu;
    uint32_t AllCount;

    (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
    Check(Tab.Count == 4u &&
          RkgVidCalibrateSupported(1u, 1u, 3u, Tab.Count, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 4u, Tab.Count, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "CalibrateGpuClock with 4 nodes (vdec0, AV1, VEPU580): encoder node 3 ok, node 4 refused");
    for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
      UpAll[I] = 1u;
    }
    AllCount = RkgVidNodeLayoutEng(UpAll, 0u, 0u, &Tab);
    Check(AllCount == RKG_VID_NODE_COUNT_MAX, "all 13 engine slots up produce %u reported nodes", AllCount);
    for (Ord = 0u; Ord < AllCount; Ord++) {
      Why = 0xFFFFFFFFu;
      Check(RkgVidCalibrateSupported(1u, 1u, Ord, AllCount, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK,
            "CalibrateGpuClock all-up node %u (%s) engine 0 -> supported",
            Ord, (Ord == 0u) ? "GPU CSF" : RkgVidNodeNameText(Tab.Node[Ord].Name));
    }
    Check(Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)) &&
          Tab.Node[3].Set == ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1)) &&
          Tab.Node[10].Set == ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)) &&
          RkgVidCalibrateSupported(1u, 1u, 1u, AllCount, 1u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE &&
          RkgVidCalibrateSupported(1u, 1u, 3u, AllCount, 1u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE &&
          RkgVidCalibrateSupported(1u, 1u, 9u, AllCount, 1u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE &&
          RkgVidCalibrateSupported(1u, 1u, 10u, AllCount, 1u, &Why) == 0u && Why == RKG_VID_CAL_R_ENGINE,
          "dual-engine video nodes (vdec0+vdec1, venc0+venc1, RGA3 core 0+core 1) still report only engine 0: "
          "EngineOrdinal 1 refused");
    Check(RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_COUNT_MAX, AllCount, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE &&
          RkgVidCalibrateSupported(1u, 1u, 63u, AllCount, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE &&
          RkgVidCalibrateSupported(1u, 1u, 0xFFFFFFFFu, AllCount, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE &&
          RkgVidCalibrateSupported(1u, 1u, RKG_VID_NODE_MAX + 1u, 16u, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "node ordinals past RKG_VID_NODE_MAX (11, 63, 0xFFFFFFFF, even with NodeCount=16) are refused as bad node");
    UpAll[RKG_VID_ENGINE_AV1] = 0u;
    UpAll[RKG_VID_ENGINE_VDPU121] = 0u;
    AllCount = RkgVidNodeLayoutEng(UpAll, 0u, 0u, &Tab);
    Check(AllCount == 10u &&
          RkgVidCalibrateSupported(1u, 1u, 7u, AllCount, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 8u, AllCount, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 9u, AllCount, 0u, &Why) == 1u && Why == RKG_VID_CAL_R_OK &&
          RkgVidCalibrateSupported(1u, 1u, 10u, AllCount, 0u, &Why) == 0u && Why == RKG_VID_CAL_R_NODE,
          "sparse layout (10 reported nodes with AV1 and VDPU121 off: VEPU121-3 is node 7, RGA3 node 8 and IEP2 "
          "node 9): nodes 7, 8 and 9 ok, node 10 refused");
  }
}

// =====================================================================================================================
// VID-ENG-NODE eng（按引擎号的节点表与上限）：节点表按引擎号的"已上电"数组建（RkgVidNodeLayoutEng），次序是引擎号的
//   次序 vdec0、AV1、编码核 0、vdec1、编码核 1、VDPU121、rkjpegd；主引擎依次编节点序，第二引擎（vdec1、编码核 1）不占
//   节点序、只进主引擎节点的引擎集合；节点上限与上报节点数的上限跟随主引擎数；按子单元号的纯函数收单元 4、5。
//   VDPU121 与 rkjpegd 是各自的主引擎（引擎号 5、6），这里把全部引擎的"已上电"填 1 模拟它们都起来，
//   核对节点表能直接容纳它们。引擎号与名字按常量名核对、不按数字：别的工作流可能先占下一个引擎号。
//   输入：引擎数、主引擎数与节点上限取本头的现值（引擎数 14、主引擎数 11）；单元号取 rk3588gpu_wddm.h 的 4、5
//   与超出已定义范围的 6。节点表的输入是驱动自己的上电结果，不是系统或硬件传入的结构。
void
TestVidNodeEngSlots (void)
{
  static const char *const WantName[RKG_VID_ENGINE_SLOTS] = {
    RKG_VID_NODE_NAME_STR_VDPU381, RKG_VID_NODE_NAME_STR_VDPU981, RKG_VID_NODE_NAME_STR_VEPU580,
    RKG_VID_NODE_NAME_STR_VDPU381, RKG_VID_NODE_NAME_STR_VEPU580, RKG_VID_NODE_NAME_STR_VDPU121,
    RKG_VID_NODE_NAME_STR_RKJPEGD, RKG_VID_NODE_NAME_STR_VEPU121_0, RKG_VID_NODE_NAME_STR_VEPU121_1,
    RKG_VID_NODE_NAME_STR_VEPU121_2, RKG_VID_NODE_NAME_STR_VEPU121_3,
    RKG_VID_NODE_NAME_STR_RGA3, RKG_VID_NODE_NAME_STR_RGA3, RKG_VID_NODE_NAME_STR_IEP2,
  };
  static const uint32_t WantUnit[RKG_VID_ENGINE_SLOTS] = {
    RKG_VID_SUB_UNIT_VDPU381, RKG_VID_SUB_UNIT_VDPU981, RKG_VID_SUB_UNIT_VEPU580, RKG_VID_SUB_UNIT_VDPU381,
    RKG_VID_SUB_UNIT_VEPU580, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_SUB_UNIT_RKJPEGD,
    RKG_VID_SUB_UNIT_VEPU121, RKG_VID_SUB_UNIT_VEPU121, RKG_VID_SUB_UNIT_VEPU121, RKG_VID_SUB_UNIT_VEPU121,
    RKG_VID_SUB_UNIT_RGA3, RKG_VID_SUB_UNIT_RGA3, RKG_VID_SUB_UNIT_IEP2,
  };
  static const uint32_t WantType[RKG_VID_ENGINE_SLOTS] = {
    RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_TYPE_DECODE,
    RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_TYPE_DECODE, RKG_VID_NODE_TYPE_DECODE,
    RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_TYPE_ENCODE, RKG_VID_NODE_TYPE_ENCODE,
    RKG_VID_NODE_TYPE_PROC, RKG_VID_NODE_TYPE_PROC, RKG_VID_NODE_TYPE_PROC,
  };
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  RKG_VID_NODE_TABLE Tab;
  RKG_VID_NODE_TABLE Old;
  RKG_VID_RST_RUN    Run;
  RKG_VID_NODE_META  M2;
  uint32_t           Bad;
  uint32_t           I;
  uint32_t           Ord;
  uint32_t           N;

  Section("VID-ENG-NODE eng");

  // 1. 引擎号与节点名：vdec1 与编码核 1 依次接在编码核 0、vdec1 之后（两个第二引擎），VDPU121、rkjpegd 顺延到编码核 1
  //    之后，四个 VEPU121 核顺延到 rkjpegd 之后（此后没有预留的引擎号），引擎号的上界恰好容纳它们；四个新节点名接在
  //    RKJPEGD 之后。节点上限跟随主引擎数，不再跟随引擎数
  Check(RKG_VID_ENGINE_VDEC1 == RKG_VID_ENGINE_VENC0 + 1u && RKG_VID_ENGINE_VENC1 == RKG_VID_ENGINE_VDEC1 + 1u &&
        RKG_VID_ENGINE_VDPU121 == RKG_VID_ENGINE_VENC1 + 1u &&
        RKG_VID_ENGINE_JPEGD == RKG_VID_ENGINE_VDPU121 + 1u &&
        RKG_VID_ENGINE_JPEGE0 == RKG_VID_ENGINE_JPEGD + 1u && RKG_VID_ENGINE_JPEGE3 == RKG_VID_ENGINE_JPEGE0 + 3u &&
        RKG_VID_ENGINE_RGA3_0 == RKG_VID_ENGINE_JPEGE3 + 1u && RKG_VID_ENGINE_RGA3_1 == RKG_VID_ENGINE_RGA3_0 + 1u &&
        RKG_VID_ENGINE_IEP2 == RKG_VID_ENGINE_RGA3_1 + 1u &&
        RKG_VID_ENGINE_SLOTS == RKG_VID_ENGINE_IEP2 + 1u && RKG_VID_ENGINE_COUNT <= RKG_VID_ENGINE_SLOTS,
        "engine numbers: vdec1 %u follows encoder core 0 (%u) and encoder core 1 %u follows vdec1; VDPU121 %u, "
        "rkjpegd %u and the four VEPU121 cores %u..%u follow encoder core 1 in order, the RGA3 cores %u and %u and "
        "IEP2 %u follow them; the engine number bound is %u",
        RKG_VID_ENGINE_VDEC1, RKG_VID_ENGINE_VENC0, RKG_VID_ENGINE_VENC1, RKG_VID_ENGINE_VDPU121,
        RKG_VID_ENGINE_JPEGD, RKG_VID_ENGINE_JPEGE0, RKG_VID_ENGINE_JPEGE3, RKG_VID_ENGINE_RGA3_0,
        RKG_VID_ENGINE_RGA3_1, RKG_VID_ENGINE_IEP2, RKG_VID_ENGINE_SLOTS);
  Check(RKG_VID_NODE_NAME_VDPU121 == RKG_VID_NODE_NAME_VEPU580 + 1u &&
        RKG_VID_NODE_NAME_RKJPEGD == RKG_VID_NODE_NAME_VDPU121 + 1u &&
        RKG_VID_NODE_NAME_VEPU121_0 == RKG_VID_NODE_NAME_RKJPEGD + 1u &&
        RKG_VID_NODE_NAME_VEPU121_3 == RKG_VID_NODE_NAME_VEPU121_0 + 3u,
        "node names: VDPU121 is %u, RKJPEGD %u and the four VEPU121 names %u..%u, after VEPU580 (%u)",
        RKG_VID_NODE_NAME_VDPU121, RKG_VID_NODE_NAME_RKJPEGD, RKG_VID_NODE_NAME_VEPU121_0,
        RKG_VID_NODE_NAME_VEPU121_3, RKG_VID_NODE_NAME_VEPU580);

  // 2. 上限跟随主引擎数：节点序上限等于主引擎数（第二引擎不占节点），节点数上限多一个节点 0，可抢占的视频节点上限
  //    （wddmif.h 的字面量）与它相等。主引擎数为 3 时三者仍是 3、4、3——报给系统的节点数不变
  Check(RKG_VID_NODE_MAX == RKG_VID_ENGINE_MASTER_COUNT &&
        RKG_VID_NODE_COUNT_MAX == RKG_VID_ENGINE_MASTER_COUNT + 1u &&
        RKG_PREEMPT_VIDEO_NODE_MAX == RKG_VID_NODE_MAX && RKG_VID_ENGINE_MASTER_COUNT <= RKG_VID_ENGINE_COUNT &&
        (RKG_VID_ENGINE_MASTER_COUNT != 3u || (RKG_VID_NODE_MAX == 3u && RKG_VID_NODE_COUNT_MAX == 4u)),
        "limits follow the master engine count %u (described engines %u): node ordinal limit %u, node count limit %u, "
        "preemptable video node limit %u",
        RKG_VID_ENGINE_MASTER_COUNT, RKG_VID_ENGINE_COUNT, RKG_VID_NODE_MAX, RKG_VID_NODE_COUNT_MAX,
        RKG_PREEMPT_VIDEO_NODE_MAX);

  // 3. 十四个引擎都起来（合成）：节点 1～11 依次是 vdec0、AV1、编码核 0、VDPU121、rkjpegd、VEPU121 四核、RGA3 核 0 与 IEP2
  //    的主引擎节点，名字是共享头的十一个串；vdec1 是节点 1 的第二引擎、编码核 1 是编码节点的第二引擎、RGA3 核 1 是
  //    "RGA3" 节点的第二引擎，都不占节点序（集合的用例见 VID-ENG-NODE mcore 一节）。四个 VEPU121 节点的单元号是 6，
  //    私有数据 16408；"RGA3" 节点的单元号是 7，私有数据 3088
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Bad = 0u;
  Ord = 1u;
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    if (RkgVidMcoreMasterOf(I) != I) {
      continue;                                      // 第二引擎没有自己的节点项
    }
    if (Tab.Node[Ord].EngIx != I || Tab.Node[Ord].Unit != WantUnit[I] || Tab.Node[Ord].Type != WantType[I] ||
        strcmp(RkgVidNodeNameText(Tab.Node[Ord].Name), WantName[I]) != 0) {
      Bad++;
    }
    Ord++;
  }
  Check(N == 12u && Tab.Count == 12u && Bad == 0u && Ord == 12u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE2) == 8u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_JPEGE2) == RKG_VID_SUB_UNIT_VEPU121 &&
        RkgVidCtxPrivDataSize(&Tab, 8u) == 16408u && RkgVidNodeShadowSet(&Tab, 8u) == RKG_VID_SHAD_PICK_V2 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1) == 10u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1) == RKG_VID_SUB_UNIT_RGA3 &&
        RkgVidCtxPrivDataSize(&Tab, 10u) == 3088u && RkgVidNodeShadowSet(&Tab, 10u) == RKG_VID_SHAD_PICK_V2 &&
        Tab.Node[10].Set == ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)) &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == 11u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == RKG_VID_SUB_UNIT_IEP2 &&
        RkgVidCtxPrivDataSize(&Tab, 11u) == 16408u && RkgVidNodeShadowSet(&Tab, 11u) == RKG_VID_SHAD_PICK_V2 &&
        Tab.Node[11].Set == (1u << RKG_VID_ENGINE_IEP2) && Tab.Node[11].Type == RKG_VID_NODE_TYPE_PROC,
        "all fourteen engines up: %u nodes; nodes 1-5 are %s, %s, %s, %s, %s (units 1-5), nodes 6-9 are %s, %s, %s, %s "
        "(unit 6, 16408 bytes each), node 10 is %s (unit 7, 3088 bytes) and node 11 is %s (unit 8, 16408 bytes); vdec1 "
        "is node 1's second engine, encoder core 1 the encoder node's second engine and RGA3 core 1 the RGA3 node's "
        "second engine (set 0x%x); JPEGE2 answers node 8 and unit 6, RGA3 core 1 answers node 10 and unit 7, IEP2 "
        "answers node 11 and unit 8", N,
        RkgVidNodeNameText(Tab.Node[1].Name), RkgVidNodeNameText(Tab.Node[2].Name),
        RkgVidNodeNameText(Tab.Node[3].Name), RkgVidNodeNameText(Tab.Node[4].Name),
        RkgVidNodeNameText(Tab.Node[5].Name), RkgVidNodeNameText(Tab.Node[6].Name),
        RkgVidNodeNameText(Tab.Node[7].Name), RkgVidNodeNameText(Tab.Node[8].Name),
        RkgVidNodeNameText(Tab.Node[9].Name), RkgVidNodeNameText(Tab.Node[10].Name),
        RkgVidNodeNameText(Tab.Node[11].Name), Tab.Node[10].Set);

  // 4. 同上但 AV1 没有起来：VDPU121、rkjpegd 前移一位（节点 3、4），四个 VEPU121 核是节点 5～8，"RGA3" 是节点 9，
  //    "IEP2" 是节点 10
  Up[RKG_VID_ENGINE_AV1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 11u && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VDPU381 && Tab.Node[2].Unit == RKG_VID_SUB_UNIT_VEPU580 &&
        Tab.Node[3].EngIx == RKG_VID_ENGINE_VDPU121 && Tab.Node[3].Unit == RKG_VID_SUB_UNIT_VDPU121 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_VDPU121 && Tab.Node[4].EngIx == RKG_VID_ENGINE_JPEGD &&
        Tab.Node[4].Unit == RKG_VID_SUB_UNIT_RKJPEGD && Tab.Node[4].Name == RKG_VID_NODE_NAME_RKJPEGD &&
        Tab.Node[5].EngIx == RKG_VID_ENGINE_JPEGE0 && Tab.Node[5].Name == RKG_VID_NODE_NAME_VEPU121_0 &&
        Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_1 && Tab.Node[7].Name == RKG_VID_NODE_NAME_VEPU121_2 &&
        Tab.Node[8].Name == RKG_VID_NODE_NAME_VEPU121_3 &&
        Tab.Node[9].EngIx == RKG_VID_ENGINE_RGA3_0 && Tab.Node[9].Unit == RKG_VID_SUB_UNIT_RGA3 &&
        Tab.Node[9].Name == RKG_VID_NODE_NAME_RGA3 &&
        Tab.Node[10].EngIx == RKG_VID_ENGINE_IEP2 && Tab.Node[10].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        Tab.Node[10].Name == RKG_VID_NODE_NAME_IEP2 &&
        Tab.Node[11].EngIx == RKG_VID_ENGINE_COUNT && Tab.Node[11].Unit == 0u && Tab.Node[11].Name == RKG_VID_NODE_NAME_NONE,
        "AV1 down: %u nodes; VDPU121 moves to node 3 (unit %u), rkjpegd to node 4 (unit %u), the four VEPU121 cores "
        "to nodes 5-8, RGA3 to node 9 and IEP2 to node 10, node 11 is empty", N, Tab.Node[3].Unit, Tab.Node[4].Unit);
  /* 节点 3 在节点序上限之内：按节点表回答的查询认出 VDPU121，影子表取第 2 版。节点 5（VEPU121-0）同样在第 2 版，
     节点 9（RGA3）的元数据是 PROC 与 RGA3 的名字 */
  Check(RkgVidNodeUnit(&Tab, 3u) == RKG_VID_SUB_UNIT_VDPU121 && RkgVidNodeShadowSet(&Tab, 3u) == RKG_VID_SHAD_PICK_V2 &&
        RkgVidCtxPrivDataSize(&Tab, 3u) == 3096u &&
        RkgVidNodeUnit(&Tab, 5u) == RKG_VID_SUB_UNIT_VEPU121 && RkgVidNodeShadowSet(&Tab, 5u) == RKG_VID_SHAD_PICK_V2 &&
        RkgVidCtxPrivDataSize(&Tab, 5u) == 16408u &&
        RkgVidNodeMetaVideo(&Tab, 9u, &M2) == 1u && M2.Type == RKG_VID_NODE_TYPE_PROC &&
        M2.Name == RKG_VID_NODE_NAME_RGA3 && M2.GpuMmu == 1u && M2.IoMmu == 0u && M2.SchedFlags == 0u,
        "AV1 down: node 3 answers unit %u (VDPU121), the second-version shadow table and 3096 bytes; node 5 answers "
        "unit %u (VEPU121-0) with the same shadow table and 16408 bytes; node 9 (RGA3) is a video-processing node",
        RkgVidNodeUnit(&Tab, 3u), RkgVidNodeUnit(&Tab, 5u));

  // 5. vdec0 也没有起来：AV1 不计（它挂在 vdec0 之下），编码核 0、VDPU121、rkjpegd、四个 VEPU121 核、RGA3 核 0 与
  //    IEP2 是节点 1～9
  Up[RKG_VID_ENGINE_AV1] = 1u;
  Up[RKG_VID_ENGINE_VDEC0] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 10u && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VEPU580 && Tab.Node[2].Unit == RKG_VID_SUB_UNIT_VDPU121 &&
        Tab.Node[3].Unit == RKG_VID_SUB_UNIT_RKJPEGD && Tab.Node[4].Unit == RKG_VID_SUB_UNIT_VEPU121 &&
        Tab.Node[4].Name == RKG_VID_NODE_NAME_VEPU121_0 && Tab.Node[7].Name == RKG_VID_NODE_NAME_VEPU121_3 &&
        Tab.Node[8].EngIx == RKG_VID_ENGINE_RGA3_0 && Tab.Node[8].Unit == RKG_VID_SUB_UNIT_RGA3 &&
        Tab.Node[9].EngIx == RKG_VID_ENGINE_IEP2 && Tab.Node[9].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        Tab.Node[10].Unit == 0u,
        "vdec0 down: AV1 is not counted; nodes 1-3 are units %u, %u, %u, nodes 4-7 are the four VEPU121 cores, "
        "node 8 is %s (unit %u) and node 9 is IEP2 (unit %u); node 10 is empty", Tab.Node[1].Unit, Tab.Node[2].Unit,
        Tab.Node[3].Unit, RkgVidNodeNameText(Tab.Node[8].Name), Tab.Node[8].Unit, Tab.Node[9].Unit);

  // 6. 硬件调度生效、只计算变体与没有数组：HwSch=1 仍报出全部 12 个节点；只计算变体与没有数组仍只报节点 0
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  Check(RkgVidNodeLayoutEng(Up, 1u, 0u, &Tab) == 12u && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VDPU381 &&
        Tab.Node[11].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        RkgVidNodeLayoutEng(Up, 0u, 1u, &Tab) == 1u && Tab.Node[1].Unit == 0u &&
        RkgVidNodeLayoutEng(Up, 1u, 1u, &Tab) == 1u && Tab.Node[1].Unit == 0u &&
        RkgVidNodeLayoutEng(NULL, 0u, 0u, &Tab) == 1u && RkgVidNodeLayoutEng(NULL, 1u, 0u, &Tab) == 1u &&
        RkgVidNodeLayoutEng(Up, 0u, 0u, NULL) == 12u && RkgVidNodeLayoutEng(Up, 1u, 0u, NULL) == 12u,
        "HwSch=1 reports all 12 nodes; compute-only variant or null array keeps node 0 only; null out still counts");

  // 7. 三单元写法与数组写法逐项相同：八种组合，后两个引擎填 0，整张表（含引擎号上界之内的空项）逐字段比较
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    uint32_t U[RKG_VID_ENGINE_SLOTS] = { 0u };
    uint32_t Na;
    uint32_t Nb;

    U[RKG_VID_ENGINE_VDEC0] = I & 1u;
    U[RKG_VID_ENGINE_AV1] = (I >> 1) & 1u;
    U[RKG_VID_ENGINE_VENC0] = (I >> 2) & 1u;
    Na = RkgVidNodeLayout(U[RKG_VID_ENGINE_VDEC0], U[RKG_VID_ENGINE_AV1], U[RKG_VID_ENGINE_VENC0], 0u, 0u, &Old);
    Nb = RkgVidNodeLayoutEng(U, 0u, 0u, &Tab);
    if (Na != Nb || Na > RKG_VID_NODE_COUNT_MAX || Old.Count != Tab.Count) {
      Bad++;
    }
    for (Ord = 0u; Ord <= RKG_VID_ENGINE_SLOTS; Ord++) {
      if (Old.Node[Ord].EngIx != Tab.Node[Ord].EngIx || Old.Node[Ord].Unit != Tab.Node[Ord].Unit ||
          Old.Node[Ord].Type != Tab.Node[Ord].Type || Old.Node[Ord].Name != Tab.Node[Ord].Name) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u,
        "the three-unit form equals the per-engine array with VDPU121 and rkjpegd at 0 in all eight combinations, "
        "and never exceeds %u nodes (%u differences)", RKG_VID_NODE_COUNT_MAX, Bad);

  // 8. 名字的文本：两个名字与共享头的窄字符串相同；四个 VEPU121 的名字接在它们之后，RGA3 与 IEP2 再接在后面，最后
  //    一个名字之后没有名字；PROC 与已有的三种节点类型都不同（ddi.c 的元数据映射改按类型三选一随两核的引擎描述一起做）
  Check(strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VDPU121), "VDPU121") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_RKJPEGD), "RKJPEGD") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VDPU121), RKG_VID_NODE_NAME_STR_VDPU121) == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_RKJPEGD), RKG_VID_NODE_NAME_STR_RKJPEGD) == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_IEP2 + 1u), "?") == 0,
        "node name text: %s and %s, the same as the shared header strings; the name after the last one is ?",
        RkgVidNodeNameText(RKG_VID_NODE_NAME_VDPU121), RkgVidNodeNameText(RKG_VID_NODE_NAME_RKJPEGD));
  Check(strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_RGA3), "RGA3") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_RGA3), RKG_VID_NODE_NAME_STR_RGA3) == 0,
        "the RGA3 node name is %s, character for character the shared header string",
        RkgVidNodeNameText(RKG_VID_NODE_NAME_RGA3));
  Check(RKG_VID_NODE_TYPE_PROC != RKG_VID_NODE_TYPE_NONE && RKG_VID_NODE_TYPE_PROC != RKG_VID_NODE_TYPE_DECODE &&
        RKG_VID_NODE_TYPE_PROC != RKG_VID_NODE_TYPE_ENCODE,
        "the process node type differs from none, decode and encode");
  Check(strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_0), "VEPU121-0") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_1), "VEPU121-1") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_2), "VEPU121-2") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_3), "VEPU121-3") == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_0), RKG_VID_NODE_NAME_STR_VEPU121_0) == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_1), RKG_VID_NODE_NAME_STR_VEPU121_1) == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_2), RKG_VID_NODE_NAME_STR_VEPU121_2) == 0 &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_3), RKG_VID_NODE_NAME_STR_VEPU121_3) == 0,
        "the four VEPU121 node names are %s, %s, %s and %s, character for character the shared header strings",
        RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_0), RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_1),
        RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_2), RkgVidNodeNameText(RKG_VID_NODE_NAME_VEPU121_3));

  // 9. 按子单元号的纯函数：单元 4、5 是解码的那一份（3088 字节、384 条），单元名 VDPU121、RKJPEGD；单元 6（VEPU121）
  //    用编码的那一份（16408 字节：写表之后接 8 字节的用户序号），条目上限按校验收 384，单元名 VEPU121；
  //    单元 7（RGA3）照解码的那一份收（一张写表 48 条），单元名 RGA3；单元 8（IEP2 的单元号，节点还没有接入）是
  //    名字表里还没有的下一个单元号：长度与条目上限照编码的那一份，名字照单元号不认识的现有写法回 ?
  Check(RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VDPU121) == 3088u && RkgVidSubPrivSize(RKG_VID_SUB_UNIT_RKJPEGD) == 3088u &&
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VDPU121) == 384u && RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_RKJPEGD) == 384u &&
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VDPU121) == RKG_VID_SUB_PRIV_SIZE &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_RKJPEGD, 3088u, 3088u) == 3088u,
        "units 4 and 5: private data %u and %u bytes, entry limits %u and %u",
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VDPU121), RkgVidSubPrivSize(RKG_VID_SUB_UNIT_RKJPEGD),
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VDPU121), RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_RKJPEGD));
  Check(strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VDPU121), "VDPU121") == 0 &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_RKJPEGD), "RKJPEGD") == 0,
        "unit names: unit 4 is %s, unit 5 is %s", RkgVidJobUnitName(RKG_VID_SUB_UNIT_VDPU121),
        RkgVidJobUnitName(RKG_VID_SUB_UNIT_RKJPEGD));
  Check(RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VEPU121) == 16408u && RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VEPU121) == RKG_VID_SUB_ENC_PRIV_SIZE &&
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VEPU121) == 384u &&
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VEPU121) == RKG_VID_SUB_MAX_ENTRIES_VEPU121 &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU121), "VEPU121") == 0 &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_VEPU121, 16408u, 16408u) == 16408u &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_VEPU121, 3088u, 16408u) == 0u,
        "unit 6 (VEPU121): %u bytes (the encoder layout, the write table plus the user sequence), %u entries "
        "(the entry check limit), name %s; it copies 16408 bytes and nothing for a decoder-sized part",
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VEPU121), RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VEPU121),
        RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU121));
  Check(RkgVidSubPrivSize(RKG_VID_SUB_UNIT_RGA3) == RKG_VID_SUB_PRIV_SIZE &&
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_RGA3) == RKG_VID_SUB_MAX_ENTRIES &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_RGA3), RKG_VID_NODE_NAME_STR_RGA3) == 0 &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_RGA3, 3088u, 3088u) == 3088u &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_RGA3, 16u, 3088u) == 0u,
        "unit 7 (RGA3): %u bytes, %u entries, name %s; it copies a full 3088-byte part and nothing for a short one",
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_RGA3), RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_RGA3),
        RkgVidJobUnitName(RKG_VID_SUB_UNIT_RGA3));
  Check(RkgVidSubPrivSize(9u) == RKG_VID_SUB_PRIV_SIZE && RkgVidSubMaxEntries(9u) == RKG_VID_SUB_MAX_ENTRIES &&
        strcmp(RkgVidJobUnitName(9u), "?") == 0,
        "unit 9 (no such unit): %u bytes, %u entries, name %s, as for any unit without a node name yet",
        RkgVidSubPrivSize(9u), RkgVidSubMaxEntries(9u), RkgVidJobUnitName(9u));
  {
    /* 影子页表按单元选：单元 6 与单元 7 的 IOMMU 是第 2 版，回第 2 版。引擎接入之前节点表里不会有单元 6、7 的节点，
       这里按节点表将要填的单元号构造两项核对 */
    RKG_VID_NODE_TABLE T6;

    (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &T6);
    T6.Node[RKG_VID_NODE_AV1].Unit = RKG_VID_SUB_UNIT_VEPU121;
    Check(RkgVidNodeShadowSet(&T6, RKG_VID_NODE_AV1) == RKG_VID_SHAD_PICK_V2 &&
          RkgVidNodeShadowSet(&T6, RKG_VID_NODE_DECODE) == RKG_VID_SHAD_PICK_V2 &&
          RkgVidNodeShadowSet(&T6, 0u) == RKG_VID_SHAD_PICK_V2,
          "shadow tables by unit: a unit-6 node (simulated before the engines are wired) and the video node 0 case "
          "both take the version-2 tables, as any unit except AV1 does");
    T6.Node[RKG_VID_NODE_DECODE].Unit = RKG_VID_SUB_UNIT_RGA3;
    Check(RkgVidNodeShadowSet(&T6, RKG_VID_NODE_DECODE) == RKG_VID_SHAD_PICK_V2,
          "a unit-7 node (RGA3, simulated the same way) also takes the version-2 tables");
  }

  // 10. 复位动作清单跟随引擎数：引擎数之内的最后一个引擎（编码核 1）是整张清单（6 步），引擎数本身越界（3 步）；
  //     VDPU121 没有引擎描述时同样按越界答
  Check(RkgVidRstActionsEng(RKG_VID_ENGINE_COUNT - 1u, RKG_VID_RST_WHY_TIMEOUT, &Run) == 6u &&
        RkgVidRstActionsEng(RKG_VID_ENGINE_COUNT, RKG_VID_RST_WHY_TIMEOUT, &Run) == 3u &&
        RkgVidRstActionsEng(RKG_VID_ENGINE_VDPU121, RKG_VID_RST_WHY_TIMEOUT, &Run) ==
          ((RKG_VID_ENGINE_VDPU121 < RKG_VID_ENGINE_COUNT) ? 6u : 3u),
        "reset actions follow the engine count: engine %u has six steps, engine %u three",
        RKG_VID_ENGINE_COUNT - 1u, RKG_VID_ENGINE_COUNT);
}

// =====================================================================================================================
// VID-ENG-NODE mcore（节点的引擎集合，header-only video_calc.h）：节点由主引擎产生，第二引擎（vdec1、编码核 1）不占
//   节点序，只进主引擎节点的引擎集合（RKG_VID_NODE.Set，位掩码，bit = 引擎号；取法 RkgVidNodeEngines）。覆盖：主引擎表
//   （RkgVidMcoreMasterOf：vdec1 的主引擎是 vdec0、编码核 1 的主引擎是编码核 0，其余引擎是它们自己）；已上电数组里
//   第二引擎起没起来的几档布局（节点数与集合、第二引擎不占节点序、主引擎没有运行时第二引擎不属于任何节点）；第二
//   引擎的节点序与单元号反查（RkgVidJobNodeOfEngine / RkgVidJobUnitOfEngine 先换成主引擎）；上限跟随主引擎数
//   （主引擎数不变时上报节点数、节点序上限、节点数上限与可抢占上限和起点相同）。
//   两个第二引擎的引擎描述（RkgVidEngDescVdec1、RkgVidEngDescVenc1）在 driver/video_vdec1_hw.c、video_venc_hw.c 里，
//   主机单测不链接它们：子单元号与作业描述同主引擎、
//   窗口与组表换第二引擎的由单文件编译与开发板判据核对。
//   真实输入：引擎的"已上电"取驱动自己的上电结果（0/1），不是系统或硬件传入的结构；引擎号、集合的位与上限取本头
//   的常量现值（引擎数 5、主引擎数 3）。
// =====================================================================================================================
void
TestVidNodeMcore (void)
{
  RKG_VID_NODE_TABLE Tab;
  RKG_VID_NODE_TABLE NoDec1;
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  uint32_t           I;
  uint32_t           N;

  Section("VID-ENG-NODE mcore");

  // 1. 主引擎表：vdec0、AV1、编码核 0、VDPU121 与 rkjpegd 的主引擎是它们自己，vdec1 的主引擎是 vdec0、编码核 1 的
  //    主引擎是编码核 0；引擎号越界回它自己（越界的号没有"第二引擎"可言）
  Check(RkgVidMcoreMasterOf(RKG_VID_ENGINE_VDEC0) == RKG_VID_ENGINE_VDEC0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_AV1) == RKG_VID_ENGINE_AV1 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_VENC0) == RKG_VID_ENGINE_VENC0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_VDPU121) == RKG_VID_ENGINE_VDPU121 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_JPEGD) == RKG_VID_ENGINE_JPEGD &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_VDEC1) == RKG_VID_ENGINE_VDEC0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_VENC1) == RKG_VID_ENGINE_VENC0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_SLOTS) == RKG_VID_ENGINE_SLOTS,
        "the master engine table: engines %u, %u, %u, %u and %u are their own master, vdec1 (%u) is mastered by "
        "vdec0 and encoder core 1 (%u) by encoder core 0; an out-of-range ordinal answers itself",
        RKG_VID_ENGINE_VDEC0, RKG_VID_ENGINE_AV1, RKG_VID_ENGINE_VENC0, RKG_VID_ENGINE_VDPU121,
        RKG_VID_ENGINE_JPEGD, RKG_VID_ENGINE_VDEC1, RKG_VID_ENGINE_VENC1);

  // 2. 已上电数组：vdec0、AV1、编码核 0 与 vdec1 都为 1（VDPU121、rkjpegd 还没有引擎描述、编码核 1 不在这一档，照
  //    调用点填 0）。节点数与 vdec1 为 0 时相同（第二引擎不占节点序）；节点 1 的集合是 vdec0 与 vdec1 两位，节点 2、
  //    3 各只有主引擎
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Up[RKG_VID_ENGINE_VDEC1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &NoDec1);
  Check(N == 4u && NoDec1.Count == 4u && Tab.Count == NoDec1.Count &&
        Tab.Node[1].EngIx == RKG_VID_ENGINE_VDEC0 && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VDPU381 &&
        Tab.Node[2].EngIx == RKG_VID_ENGINE_AV1 && Tab.Node[3].EngIx == RKG_VID_ENGINE_VENC0,
        "vdec0, AV1, the encoder and vdec1 up: %u node(s), the same as with vdec1 down; node 1 is vdec0 (unit %u), "
        "nodes 2 and 3 are AV1 and the encoder", N, Tab.Node[1].Unit);
  Check(Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)) &&
        Tab.Node[2].Set == (1u << RKG_VID_ENGINE_AV1) && Tab.Node[3].Set == (1u << RKG_VID_ENGINE_VENC0) &&
        NoDec1.Node[1].Set == (1u << RKG_VID_ENGINE_VDEC0),
        "node 1's engine set is {vdec0, vdec1} (0x%x), nodes 2 and 3 hold their master only; with vdec1 down the "
        "set is vdec0 alone (0x%x)", Tab.Node[1].Set, NoDec1.Node[1].Set);
  Check(RkgVidNodeEngines(&Tab, RKG_VID_NODE_DECODE) == Tab.Node[1].Set && RkgVidNodeEngines(&Tab, 0u) == 0u &&
        RkgVidNodeEngines(&Tab, RKG_VID_NODE_MAX + 1u) == 0u && RkgVidNodeEngines(NULL, 1u) == 0u,
        "RkgVidNodeEngines answers node 1's set, and 0 for node 0, an out-of-range ordinal and a null table");

  // 2b. 编码节点：编码核 0 与编码核 1 都在运行时，编码节点的引擎集合是 {编码核 0, 编码核 1}；核 1 为 0 时只有核 0
  //     一位、节点数不变；核 0 没有运行而核 1 在运行时编码节点不存在，核 1 不进任何集合（与 vdec1 同一规则）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  Up[RKG_VID_ENGINE_VENC1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].EngIx == RKG_VID_ENGINE_VENC0 && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VEPU580 &&
        Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1)),
        "encoder cores 0 and 1 up: %u node(s), the encoder node is encoder core 0 (unit %u) with the engine set "
        "{encoder core 0, encoder core 1} (0x%x)", N, Tab.Node[1].Unit, Tab.Node[1].Set);
  Up[RKG_VID_ENGINE_VENC1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].Set == (1u << RKG_VID_ENGINE_VENC0),
        "encoder core 1 down: still %u node(s), the encoder node's set is encoder core 0 alone (0x%x)", N,
        Tab.Node[1].Set);
  Up[RKG_VID_ENGINE_VENC0] = 0u;
  Up[RKG_VID_ENGINE_VENC1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 1u && Tab.Node[1].Set == 0u,
        "only encoder core 1 up: %u node(s), encoder core 1 is in no set (its master encoder core 0 is not running, "
        "the encoder node does not exist)", N);

  // 3. vdec0 没有运行、vdec1 在运行（公共段的独立路径，VideoEnable 为 0 而它的开关为 1）：没有节点 1，vdec1 不在
  //    任何集合里——它上电、不报节点、不收作业；编码核照现有规则前移到节点 1
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 1u && Tab.Node[1].Set == 0u,
        "only vdec1 up: %u node(s), vdec1 is in no set (its master vdec0 is not running, node 1 does not exist)", N);
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].EngIx == RKG_VID_ENGINE_VENC0 && Tab.Node[1].Set == (1u << RKG_VID_ENGINE_VENC0),
        "vdec0 down and vdec1 up: %u node(s), the encoder moves to node 1, vdec1 is in no set", N);

  // 4. 第二引擎的节点序与单元号反查：先换成主引擎 vdec0——vdec0 起来时回节点 1 与该节点的单元号 VDPU381（与 vdec0
  //    相同的子单元号）；vdec0 没起来时回节点 0（3D）与单元 0
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDEC1) == RKG_VID_NODE_DECODE &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_VDEC1) == RKG_VID_SUB_UNIT_VDPU381 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_DECODE &&
        RkgVidJobEngineOfNode(&Tab, RKG_VID_NODE_DECODE) == RKG_VID_ENGINE_VDEC0,
        "vdec1 answers node %u through its master vdec0 and that node's unit %u (the same sub-unit as vdec0)",
        RKG_VID_NODE_DECODE, RKG_VID_SUB_UNIT_VDPU381);
  Up[RKG_VID_ENGINE_VDEC0] = 0u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDEC1) == RKG_VID_NODE_3D &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_VDEC1) == 0u,
        "vdec0 down: vdec1 answers node 0 (3D) and unit 0 - it has no node and takes no jobs");

  // 5. 上限跟随主引擎数：VEPU121 四核的引擎描述接进来之后主引擎数为 9，RGA3 核 0 的描述再把它加到 10，IEP2 的描述
  //    再把它加到 11（rkjpegd 之后四个核、RGA3 核 0 与 IEP2 各是主引擎），节点序上限、节点数上限与可抢占的视频节点
  //    上限随之是 11、12、11；上报节点数的上限（rk3588gpu.h 的 RKG_REPORT_NODES = 1u + 主引擎数）随之是 12，由 report.c
  //    的编译期断言核对（本节不包含内核态的 rk3588gpu.h）。VideoJpege、VideoRga 与 VideoIep 为 0 时实际报出的节点数
  //    不变（上限不是报出数）
  Check(RKG_VID_NODE_MAX == 11u && RKG_VID_NODE_COUNT_MAX == 12u && RKG_PREEMPT_VIDEO_NODE_MAX == 11u &&
        1u + RKG_VID_ENGINE_MASTER_COUNT == 12u && RKG_VID_ENGINE_COUNT == 14u && RKG_VID_ENGINE_MASTER_COUNT == 11u,
        "the node ordinal limit %u, node count limit %u and preemptable limit %u follow the master count %u "
        "(described engines %u, reporter nodes 1u + master count = %u)",
        RKG_VID_NODE_MAX, RKG_VID_NODE_COUNT_MAX, RKG_PREEMPT_VIDEO_NODE_MAX, RKG_VID_ENGINE_MASTER_COUNT,
        RKG_VID_ENGINE_COUNT, 1u + RKG_VID_ENGINE_MASTER_COUNT);

  // 6. 三单元写法的集合：vdec1 的项没有填（0），它不进任何集合，三个节点各只有主引擎一位
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  Check(Tab.Node[1].Set == (1u << RKG_VID_ENGINE_VDEC0) && Tab.Node[2].Set == (1u << RKG_VID_ENGINE_AV1) &&
        Tab.Node[3].Set == (1u << RKG_VID_ENGINE_VENC0),
        "the three-unit form gives single-engine sets; vdec1's slot stays 0, so it joins no set");
}

// =====================================================================================================================
// VID-ENG-NODE jpgd（rkjpegd 作主引擎的节点序与按引擎取单元号/节点序，header-only video_calc.h）：rkjpegd 接在 VDPU121
//   节点之后，跳过的单元不占号；vdec1 是节点 1 的第二引擎、不占节点序。六组组合的节点序取自参考脚本 jpgd_ref.py
// =====================================================================================================================
void
TestVidNodeJpgd (void)
{
  RKG_VID_NODE_TABLE Tab;
  uint32_t           Up[RKG_VID_ENGINE_SLOTS] = { 0u };
  uint32_t           N;
  uint32_t           I;

  Section("VID-ENG-NODE jpgd");

  // 1. 两个上限与主引擎数：节点序上限是主引擎数（10，rkjpegd 之后四个 VEPU121 核与 RGA3 核 0 各是一个主引擎），节点数
  //    上限含节点 0（11，rk3588gpu.h 的 RKG_REPORT_NODES 与它同一式，report.c 的编译期断言保证），可抢占的视频节点上限
  //    与它相等。VideoJpeg、VideoJpege 与 VideoRga 为 0 时实际报出的节点数不变（只有节点 0 与在运行的单元）
  Check(RKG_VID_ENGINE_MASTER_COUNT == 11u && RKG_VID_NODE_MAX == 11u && RKG_VID_NODE_COUNT_MAX == 12u &&
        RKG_PREEMPT_VIDEO_NODE_MAX == RKG_VID_NODE_MAX &&
        RKG_VID_ENGINE_COUNT == RKG_VID_ENGINE_IEP2 + 1u && RKG_VID_ENGINE_COUNT <= RKG_VID_ENGINE_SLOTS,
        "with rkjpegd, the four VEPU121 cores, the RGA3 master and IEP2 described: %u master engines, node ordinal "
        "limit %u, node count limit %u, preemptable video node limit %u",
        RKG_VID_ENGINE_MASTER_COUNT, RKG_VID_NODE_MAX, RKG_VID_NODE_COUNT_MAX, RKG_PREEMPT_VIDEO_NODE_MAX);

  // 2. 全部上电：节点 1～5 依次是 VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD，节点 6～9 是 VEPU121-0～3，节点 10 是
  //    RGA3（两核的引擎描述接进来之后的主引擎）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 12u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 && Tab.Node[2].Name == RKG_VID_NODE_NAME_VDPU981 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_VEPU580 && Tab.Node[4].Name == RKG_VID_NODE_NAME_VDPU121 &&
        Tab.Node[5].Name == RKG_VID_NODE_NAME_RKJPEGD && Tab.Node[5].Unit == RKG_VID_SUB_UNIT_RKJPEGD &&
        strcmp(RkgVidNodeNameText(Tab.Node[5].Name), "RKJPEGD") == 0 &&
        Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_0 && Tab.Node[9].Name == RKG_VID_NODE_NAME_VEPU121_3 &&
        Tab.Node[10].Name == RKG_VID_NODE_NAME_RGA3 && Tab.Node[10].Unit == RKG_VID_SUB_UNIT_RGA3 &&
        Tab.Node[11].Name == RKG_VID_NODE_NAME_IEP2 && Tab.Node[11].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 5u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == RKG_VID_SUB_UNIT_RKJPEGD &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE0) == 6u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE3) == 9u,
        "all up: %u nodes; 1 %s, 2 %s, 3 %s, 4 %s, 5 %s (unit %u), 6-9 are VEPU121-0..3, 10 is RGA3 and 11 IEP2; "
        "rkjpegd answers node 5 and unit 5, the four cores answer nodes 6-9", N,
        RkgVidNodeNameText(Tab.Node[1].Name), RkgVidNodeNameText(Tab.Node[2].Name),
        RkgVidNodeNameText(Tab.Node[3].Name), RkgVidNodeNameText(Tab.Node[4].Name),
        RkgVidNodeNameText(Tab.Node[5].Name), Tab.Node[5].Unit);

  // 3. VDPU121 为 0：rkjpegd 是节点 4、四个 VEPU121 核是节点 5～8、RGA3 是节点 9
  Up[RKG_VID_ENGINE_VDPU121] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 11u && Tab.Node[4].Name == RKG_VID_NODE_NAME_RKJPEGD &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 4u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDPU121) == RKG_VID_NODE_3D &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE0) == 5u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_0) == 9u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == 10u,
        "VDPU121 down: %u nodes, rkjpegd is node 4, the four cores nodes 5-8, RGA3 node 9 and IEP2 node 10; VDPU121 "
        "answers node 0", N);

  // 4. AV1 与 VDPU121 都为 0：rkjpegd 是节点 3、四个 VEPU121 核是节点 4～7、RGA3 是节点 8
  Up[RKG_VID_ENGINE_AV1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 10u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 && Tab.Node[2].Name == RKG_VID_NODE_NAME_VEPU580 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_RKJPEGD &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 3u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE2) == 6u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_0) == 8u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == 9u,
        "AV1 and VDPU121 down: %u nodes, rkjpegd is node 3, the four cores nodes 4-7, RGA3 node 8 and IEP2 node 9", N);

  // 5. 只有 rkjpegd 上电：节点 1
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_JPEGD] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].Name == RKG_VID_NODE_NAME_RKJPEGD &&
        Tab.Node[1].Set == (1u << RKG_VID_ENGINE_JPEGD) &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 1u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == RKG_VID_SUB_UNIT_RKJPEGD,
        "only rkjpegd up: %u nodes, rkjpegd is node 1 (engine set 0x%x)", N, Tab.Node[1].Set);

  // 6. 只有 VDPU121 与 rkjpegd：VDPU121 在前（节点 1）、rkjpegd 在后（节点 2）
  Up[RKG_VID_ENGINE_VDPU121] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 3u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VDPU121 && Tab.Node[2].Name == RKG_VID_NODE_NAME_RKJPEGD &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDPU121) == 1u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 2u,
        "only VDPU121 and rkjpegd: %u nodes, VDPU121 is node 1 and rkjpegd node 2", N);

  // 7. rkjpegd 为 0：节点数与节点序与没有它时相同（vdec0、AV1、编码核 0、VDPU121 是节点 1～4）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  Up[RKG_VID_ENGINE_VDPU121] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 5u && Tab.Node[4].Name == RKG_VID_NODE_NAME_VDPU121 && Tab.Node[5].Unit == 0u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == RKG_VID_NODE_3D &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 0u,
        "rkjpegd down: %u nodes, the order is the same as without it; rkjpegd answers node 0 and unit 0", N);

  // 8. vdec1 与 rkjpegd 都已上电：vdec1 是节点 1 的第二引擎、不占节点序，rkjpegd 的节点序与全部上电时相同（节点 5），
  //    四个 VEPU121 核在节点 6～9
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 12u && Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)) &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDEC1) == 1u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGD) == 5u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE1) == 7u,
        "vdec1 and rkjpegd up: %u nodes; vdec1 is node 1's second engine (set 0x%x) and rkjpegd stays node 5, the four "
        "cores nodes 6-9 (RGA3 is node 10, IEP2 node 11)", N, Tab.Node[1].Set);
}

// =====================================================================================================================
// VID-ENG-NODE jpege（VEPU121 四核各成一个主引擎与一个节点，header-only video_calc.h）：节点序按引擎号次序接在 rkjpegd
//   节点之后，某个核的链没有完成时它的节点不报、后面的节点前移；按子单元号收单元 6；上限与组件表跟随主引擎数。
//   节点序七组取自参考脚本 vjk_ref.py。
//   RGA3 两核与 IEP2 的引擎描述接入之后，全部上电时的行号按"RGA3" 与"IEP2" 节点在其后两项平移。
//   输入：引擎数 14、主引擎数 11、节点上限 11、上报节点数 12 取本头的现值；"已上电"数组是驱动自己的上电结果，不是系统
//   或硬件传入的结构；建上下文的私有数据用合格值（magic 'VKGR'、版本 1）与错误单元号各一份
// =====================================================================================================================
void
TestVidNodeJpege (void)
{
  // 引擎描述四项的镜像（video_jpege_hw.c 的 RkgVidEngDescJpege0～3，即指针表 vidEngDesc 第 7～10 项，主机单测不链接它）：四个引擎子单元号同为 6、电源单元
  //   各不相同、自管屏蔽且等硬件超时、启动位之前到达的位不判、作业描述两份四核共用、日志行首按核取。行首串写在
  //   这里按名字比较（一份 VID_ENG_LOG 按核生成）
  static const struct {
    uint32_t    PwrUnit;
    const char *Who;
  } Eng[4] = {
    { VID_JPEGE_UNIT0, "video: jpe0 " },
    { VID_JPEGE_UNIT0 + 1u, "video: jpe1 " },
    { VID_JPEGE_UNIT0 + 2u, "video: jpe2 " },
    { VID_JPEGE_UNIT3, "video: jpe3 " },
  };
  static const struct {
    uint32_t Have;
    uint32_t Value;
    uint32_t WantClr;
    uint32_t WantWarn;
    const char *What;
  } Sw[] = {
    { 0u, 0u, 1u, 0u, "absent" },
    { 1u, 0u, 0u, 0u, "0" },
    { 1u, 1u, 1u, 0u, "1" },
    { 1u, 2u, 1u, 1u, "2" },
    { 1u, 0xFFFFFFFFu, 1u, 1u, "0xffffffff" },
  };
  RKG_VID_NODE_TABLE Tab;
  RKG_VID_CTX_PRIV   P;
  RKG_VID_CTX_RES    R;
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  uint32_t           N;
  uint32_t           I;
  uint32_t           Warn;

  Section("VID-ENG-NODE jpege");

  // 1. 节点序七组：vdec0、AV1、编码核 0、VDPU121、rkjpegd、四核与 RGA3 核 0 都已上电 → 节点序 1～10
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 12u &&
        Tab.Node[5].Name == RKG_VID_NODE_NAME_RKJPEGD && Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_0 &&
        Tab.Node[7].Name == RKG_VID_NODE_NAME_VEPU121_1 && Tab.Node[8].Name == RKG_VID_NODE_NAME_VEPU121_2 &&
        Tab.Node[9].Name == RKG_VID_NODE_NAME_VEPU121_3 && Tab.Node[10].Name == RKG_VID_NODE_NAME_RGA3 &&
        Tab.Node[6].EngIx == RKG_VID_ENGINE_JPEGE0 && Tab.Node[7].EngIx == RKG_VID_ENGINE_JPEGE1 &&
        Tab.Node[8].EngIx == RKG_VID_ENGINE_JPEGE2 && Tab.Node[9].EngIx == RKG_VID_ENGINE_JPEGE3 &&
        Tab.Node[6].Unit == RKG_VID_SUB_UNIT_VEPU121 && Tab.Node[9].Unit == RKG_VID_SUB_UNIT_VEPU121 &&
        Tab.Node[6].Type == RKG_VID_NODE_TYPE_ENCODE && Tab.Node[6].Set == (1u << RKG_VID_ENGINE_JPEGE0) &&
        Tab.Node[9].Set == (1u << RKG_VID_ENGINE_JPEGE3),
        "row 1, all eleven main engines up: nodes 6-9 are %s..%s (engines %u..%u, unit %u, encode, each node's set is "
        "its own engine), node 10 is RGA3 and node 11 IEP2", RkgVidNodeNameText(Tab.Node[6].Name), RkgVidNodeNameText(Tab.Node[9].Name),
        Tab.Node[6].EngIx, Tab.Node[9].EngIx, Tab.Node[6].Unit);

  // 2. 只有核 0：VEPU121-0 是节点 6；核 0 与核 2：VEPU121-0 是节点 6、VEPU121-2 是节点 7（核 1 不占号、前移）
  Up[RKG_VID_ENGINE_JPEGE1] = 0u;
  Up[RKG_VID_ENGINE_JPEGE2] = 0u;
  Up[RKG_VID_ENGINE_JPEGE3] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 9u && Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_0 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE0) == 6u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE1) == RKG_VID_NODE_3D,
        "row 2, only core 0: %u nodes, VEPU121-0 is node 6, RGA3 node 7 and IEP2 node 8; core 1 answers node 0", N);
  Up[RKG_VID_ENGINE_JPEGE2] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 10u && Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_0 && Tab.Node[7].Name == RKG_VID_NODE_NAME_VEPU121_2 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE2) == 7u,
        "row 3, cores 0 and 2: %u nodes, VEPU121-0 is node 6, VEPU121-2 node 7, RGA3 node 8 and IEP2 node 9 (core 1's "
        "ordinal is not kept)", N);

  // 3. VDPU121 与 rkjpegd 为 0：四核是节点 4～7；AV1 再为 0：四核是节点 3～6
  Up[RKG_VID_ENGINE_VDPU121] = 0u;
  Up[RKG_VID_ENGINE_JPEGD] = 0u;
  Up[RKG_VID_ENGINE_JPEGE1] = 1u;
  Up[RKG_VID_ENGINE_JPEGE3] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 10u && Tab.Node[4].Name == RKG_VID_NODE_NAME_VEPU121_0 && Tab.Node[7].Name == RKG_VID_NODE_NAME_VEPU121_3 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE0) == 4u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE3) == 7u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_0) == 8u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == 9u,
        "row 4, VDPU121 and rkjpegd down: %u nodes, the four cores are nodes 4-7, RGA3 is node 8 and IEP2 node 9", N);
  Up[RKG_VID_ENGINE_AV1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 9u && Tab.Node[3].Name == RKG_VID_NODE_NAME_VEPU121_0 && Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_3,
        "row 5, AV1 down as well: %u nodes, the four cores are nodes 3-6, RGA3 is node 7 and IEP2 node 8", N);

  // 4. 只有四核：节点 1～4
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_JPEGE0] = 1u;
  Up[RKG_VID_ENGINE_JPEGE1] = 1u;
  Up[RKG_VID_ENGINE_JPEGE2] = 1u;
  Up[RKG_VID_ENGINE_JPEGE3] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 5u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VEPU121_0 && Tab.Node[2].Name == RKG_VID_NODE_NAME_VEPU121_1 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_VEPU121_2 && Tab.Node[4].Name == RKG_VID_NODE_NAME_VEPU121_3 &&
        RkgVidJobEngineOfNode(&Tab, 1u) == RKG_VID_ENGINE_JPEGE0 &&
        RkgVidJobEngineOfNode(&Tab, 4u) == RKG_VID_ENGINE_JPEGE3,
        "row 6, only the four cores: %u nodes, they are nodes 1-4", N);

  // 5. 四核都为 0：节点数与节点序与起点相同（起点就是 VDPU121、rkjpegd 接在编码节点之后的五个主引擎）
  Up[RKG_VID_ENGINE_JPEGE0] = 0u;
  Up[RKG_VID_ENGINE_JPEGE1] = 0u;
  Up[RKG_VID_ENGINE_JPEGE2] = 0u;
  Up[RKG_VID_ENGINE_JPEGE3] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 1u, "row 7, the four cores all 0: only node 0 (%u node(s))", N);
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = (I <= RKG_VID_ENGINE_JPEGD && I != RKG_VID_ENGINE_VDEC1 && I != RKG_VID_ENGINE_VENC1) ? 1u : 0u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 6u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 && Tab.Node[2].Name == RKG_VID_NODE_NAME_VDPU981 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_VEPU580 && Tab.Node[4].Name == RKG_VID_NODE_NAME_VDPU121 &&
        Tab.Node[5].Name == RKG_VID_NODE_NAME_RKJPEGD && Tab.Node[6].EngIx == RKG_VID_ENGINE_COUNT,
        "row 8, the four cores down with the five units up: the node count and order are the ones the starting point "
        "reports (1 %s ... 5 %s, node 6 empty)", RkgVidNodeNameText(Tab.Node[1].Name),
        RkgVidNodeNameText(Tab.Node[5].Name));

  // 6. vdec1、编码核 1 与四核都已上电：两个第二引擎不占节点，四核的节点序与第 1 组相同（集合各一位）
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  Up[RKG_VID_ENGINE_VENC1] = 1u;
  Up[RKG_VID_ENGINE_JPEGE0] = 1u;
  Up[RKG_VID_ENGINE_JPEGE1] = 1u;
  Up[RKG_VID_ENGINE_JPEGE2] = 1u;
  Up[RKG_VID_ENGINE_JPEGE3] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 10u && Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)) &&
        Tab.Node[3].Set == ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1)) &&
        Tab.Node[6].Set == (1u << RKG_VID_ENGINE_JPEGE0) && Tab.Node[6].Name == RKG_VID_NODE_NAME_VEPU121_0 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_JPEGE0) == 6u,
        "row 9, the two second engines and the four cores up: the second engines take no ordinal (node 1 and the "
        "encoder node have two-engine sets 0x%x / 0x%x), the four cores are nodes 6-9", Tab.Node[1].Set,
        Tab.Node[3].Set);

  // 7. 单元 6 的反查与 RkgVidJobUnitName：核 2 的引擎回单元 6 与名字 VEPU121
  Check(RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_JPEGE2) == RKG_VID_SUB_UNIT_VEPU121 &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU121), "VEPU121") == 0 &&
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_VEPU121) == 16408u &&
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VEPU121) == 384u,
        "engine JPEGE2 answers unit %u (%s); the sub-unit functions give 16408 bytes and 384 entries",
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_JPEGE2), RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU121));

  // 8. 引擎描述四项（镜像）：子单元号 6、电源单元各不相同、PfMasked/PfWaitEnd TRUE、JudgeAfterStart FALSE、
  //    JobNoClr 非空；日志行首四个串互不相同、按核取
  Check(Eng[0].PwrUnit != Eng[1].PwrUnit && Eng[0].PwrUnit != Eng[2].PwrUnit && Eng[0].PwrUnit != Eng[3].PwrUnit &&
        Eng[1].PwrUnit != Eng[2].PwrUnit && Eng[1].PwrUnit != Eng[3].PwrUnit && Eng[2].PwrUnit != Eng[3].PwrUnit &&
        Eng[0].PwrUnit == VID_JPEGE_UNIT0 && Eng[3].PwrUnit == VID_JPEGE_UNIT3,
        "the four descriptions mirror: power units %u..%u are pairwise different (sub-unit 6, PfMasked TRUE, "
        "PfWaitEnd TRUE, JudgeAfterStart FALSE, a no-clear job description)", Eng[0].PwrUnit, Eng[3].PwrUnit);
  Check(strcmp(Eng[0].Who, "video: jpe0 ") == 0 && strcmp(Eng[1].Who, "video: jpe1 ") == 0 &&
        strcmp(Eng[2].Who, "video: jpe2 ") == 0 && strcmp(Eng[3].Who, "video: jpe3 ") == 0 &&
        strcmp(Eng[0].Who, Eng[1].Who) != 0 && strcmp(Eng[2].Who, Eng[3].Who) != 0,
        "the reset and job log lines start with video: jpe<n> (four distinct prefixes, one shared body)");

  // 9. 开关 VideoJpegeClrCache 四档：值不存在或 1 用 RkgVidJobJpege，0 用 RkgVidJobJpegeNoClr，其它值按 1 并要一行 W
  //    （换算纯函数 video_calc.h 的 RkgVidJpegeClrCachePlan；取 0xFFFFFFFF 的开发板寄存器原样也按 1 处理）。
  //    两份描述只差清缓存那一笔：184 条用户条目（单元 6 上限 384 之内、开发板探针一帧的真实条目数）时 188 笔与 187 笔
  Check(&RkgVidJobJpege != &RkgVidJobJpegeNoClr &&
        RkgVidJobSteps(&RkgVidJobJpege, 184u) == 188u && RkgVidJobSteps(&RkgVidJobJpegeNoClr, 184u) == 187u,
        "the two job descriptions are distinct objects: %u step(s) with the clear-cache write, %u without (184 user "
        "entries)", RkgVidJobSteps(&RkgVidJobJpege, 184u), RkgVidJobSteps(&RkgVidJobJpegeNoClr, 184u));
  for (I = 0u; I < (uint32_t)(sizeof(Sw) / sizeof(Sw[0])); I++) {
    uint32_t Clr = RkgVidJpegeClrCachePlan(Sw[I].Have, Sw[I].Value, &Warn);

    Check(Clr == Sw[I].WantClr && Warn == Sw[I].WantWarn,
          "VideoJpegeClrCache %s: clear-cache %u (warn %u) - the unit state's ClrCache selects %s", Sw[I].What, Clr,
          Warn, (Clr != 0u) ? "RkgVidJobJpege" : "RkgVidJobJpegeNoClr");
  }

  // 10. 建上下文三例：VEPU121 节点（节点表里节点 6）上单元 6 受理；同一节点收到 3 按单元号拒绝；VEPU580 节点
  //     （节点 3）上收到 6 同样拒绝。私有数据用合格值（magic 'VKGR'、版本 1、16 字节），单元号按用例改
  memset(&P, 0, sizeof(P));
  P.Magic = (uint32_t)RKG_VID_CTX_PRIV_MAGIC;
  P.Version = (uint16_t)RKG_VID_CTX_PRIV_VERSION;
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU121;
  Check(RkgVidCtxAccept(sizeof(P), &P, &Tab, 6u, &R) == RKG_VID_CTX_R_OK,
        "a VEPU121 node accepts unit 6 (reason %u)", R.Reason);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
  Check(RkgVidCtxAccept(sizeof(P), &P, &Tab, 6u, &R) == RKG_VID_CTX_R_UNIT && R.Unit == RKG_VID_SUB_UNIT_VEPU580,
        "a VEPU121 node refuses unit 3 (got unit %u, expected %u)", R.Unit, RKG_VID_SUB_UNIT_VEPU121);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU121;
  Check(RkgVidCtxAccept(sizeof(P), &P, &Tab, 3u, &R) == RKG_VID_CTX_R_UNIT && R.Unit == RKG_VID_SUB_UNIT_VEPU121,
        "a VEPU580 node (node 3) refuses unit 6 (got unit %u, expected %u)", R.Unit, RKG_VID_SUB_UNIT_VEPU580);

  // 11. 上限与组件表的跟随：编译期断言（report.c、hwq.c）之外再按数值核一遍——上报节点数 12、组件表容量 16 盖住节点 0
  //     加十一个视频节点
  Check(1u + RKG_VID_ENGINE_MASTER_COUNT == 12u && RKG_PREEMPT_VIDEO_NODE_MAX == 11u &&
        RKG_VID_RTPM_COMP_MAX >= RKG_VID_NODE_COUNT_MAX,
        "reporter nodes 1u + master count = %u, the preemptable limit %u and the component table (%u entries) follow "
        "the added master engines (the four VEPU121 cores, RGA3 core 0 and IEP2)", 1u + RKG_VID_ENGINE_MASTER_COUNT,
        RKG_PREEMPT_VIDEO_NODE_MAX, RKG_VID_RTPM_COMP_MAX);

  // 12. 结果环的两项（引擎描述的 UserSeqOff 与 ResultPut，镜像）：四项描述的 UserSeqOff 是 RKG_VID_SUB_ENC_PRIV.UserSeq
  //     的偏移（16400，照编码核 0 与编码核 1 的同一字段），ResultPut 是四个包装各传各的核号、非空——
  //     RkgVidEngHasResultRing 对引擎 7～10 为真，建单元 6 的上下文时经 RkgVidEncResAttach 挂 16 项的结果环。
  //     引擎描述（各单元文件）与 RkgVidEngHasResultRing（vdec.c）主机单测都不链接；这里按共享头的偏移核数值
  Check(offsetof(RKG_VID_SUB_ENC_PRIV, UserSeq) == 16400u && RKG_VID_SUB_ENC_PRIV_SIZE == 16408u,
        "the four descriptions mirror UserSeqOff = FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq) = %u with a non-NULL "
        "per-core ResultPut (RkgVidEngHasResultRing is true for engines JPEGE0..3, so a unit-6 context attaches its "
        "16-item result ring)", (uint32_t)offsetof(RKG_VID_SUB_ENC_PRIV, UserSeq));

  // 13. 节点元数据的 FriendlyName 与窄字符名字（RkgVidNodeOrdinalNameText、RkgVidNodeFriendlyNameWrite、
  //     RkgVidNodeFriendlyNameRead）：
  //     (a) 开发板实测开关取值 VideoEnable = 1、VideoJpege = 1、VideoJpegeCores = 0xF、VideoJpegeClrCache = 1、
  //         HwSch = 0（其余视频单元开关未设置）：经开关换算与 RkgVidNodeLayoutEng 得到 6 个节点，节点 0 为
  //         GPU CSF，节点 1 为 VDPU381，节点 2～5 依次为 VEPU121-0～VEPU121-3，宽窄名字与节点表完全一致；
  //     (b) 同时启用单元 3（VEPU580）与全部 14 个引擎槽：各节点的宽字符 FriendlyName、窄字符读回、节点表名字与
  //         电源组件名全部逐字相同；
  //     (c) 未报告节点序、枚举未指定值（0 与 0xFFFFFFFF）、空指针、小缓冲截断与非 ASCII 字符替换边界。
  {
    static const char *const BoardNarrow[6] = {
      RKG_VID_NODE_3D_NAME_STR, RKG_VID_NODE_NAME_STR_VDPU381,
      RKG_VID_NODE_NAME_STR_VEPU121_0, RKG_VID_NODE_NAME_STR_VEPU121_1,
      RKG_VID_NODE_NAME_STR_VEPU121_2, RKG_VID_NODE_NAME_STR_VEPU121_3,
    };
    static const wchar_t *const BoardWide[6] = {
      L"GPU CSF", RKG_VID_NODE_NAME_STR_VDPU381_W,
      RKG_VID_NODE_NAME_STR_VEPU121_0_W, RKG_VID_NODE_NAME_STR_VEPU121_1_W,
      RKG_VID_NODE_NAME_STR_VEPU121_2_W, RKG_VID_NODE_NAME_STR_VEPU121_3_W,
    };
    RKG_VID_SW        SwVdec0;
    RKG_VID_SW        SwJpege;
    RKG_VID_SW        SwEnc;
    RKG_VID_NODE_META Meta;
    wchar_t           WideBuf[32];
    char              NarrowBuf[32];
    uint32_t          Cores;
    uint32_t          ClrCache;
    uint32_t          HwSch = 0u;
    uint32_t          Ord;
    uint32_t          Bad = 0u;

    (void)RkgVidSwitchPlan(1u, 1u, 1u, 1u, &SwVdec0);
    (void)RkgVidSwitchPlan(1u, 1u, 1u, 1u, &SwJpege);
    Cores = RkgVidJpegeCoresPlan(1u, 0xFu, &Warn);
    ClrCache = RkgVidJpegeClrCachePlan(1u, 1u, &Warn);
    for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
      Up[I] = 0u;
    }
    Up[RKG_VID_ENGINE_VDEC0] = SwVdec0.On;
    for (I = 0u; I < 4u; I++) {
      Up[RKG_VID_ENGINE_JPEGE0 + I] = ((SwJpege.On != 0u) && ((Cores & (1u << I)) != 0u)) ? 1u : 0u;
    }
    N = RkgVidNodeLayoutEng(Up, HwSch, 0u, &Tab);
    Check(N == 6u && Cores == 0xFu && ClrCache == 1u && Warn == 0u,
          "board switches (VideoEnable=1, VideoJpege=1, VideoJpegeCores=0xF, VideoJpegeClrCache=1, HwSch=0): "
          "%u nodes reported", N);
    for (Ord = 0u; Ord < N; Ord++) {
      uint32_t WLen = RkgVidNodeFriendlyNameWrite(&Tab, Ord, WideBuf, 32u);
      uint32_t RLen = RkgVidNodeFriendlyNameRead(WideBuf, 32u, NarrowBuf, sizeof(NarrowBuf));
      uint32_t IsVid = RkgVidNodeMetaVideo(&Tab, Ord, &Meta);

      Check(WLen == (uint32_t)strlen(BoardNarrow[Ord]) && RLen == WLen &&
            wcscmp(WideBuf, BoardWide[Ord]) == 0 &&
            strcmp(NarrowBuf, BoardNarrow[Ord]) == 0 &&
            strcmp(RkgVidNodeOrdinalNameText(&Tab, Ord), BoardNarrow[Ord]) == 0 &&
            (Ord == 0u ? (IsVid == 0u)
                       : (IsVid == 1u &&
                          Meta.Type == ((Ord == 1u) ? RKG_VID_NODE_TYPE_DECODE : RKG_VID_NODE_TYPE_ENCODE) &&
                          strcmp(RkgVidNodeNameText(Meta.Name), BoardNarrow[Ord]) == 0 &&
                          (Ord == 1u || strcmp(NarrowBuf, RKG_VID_NODE_NAME_STR_VDPU381) != 0))),
            "board layout node %u FriendlyName: \"%s\" (wide len %u, narrow len %u)", Ord, NarrowBuf, WLen, RLen);
    }

    (void)RkgVidSwitchPlan(1u, 1u, 1u, 1u, &SwEnc);
    Up[RKG_VID_ENGINE_VENC0] = SwEnc.On;
    N = RkgVidNodeLayoutEng(Up, HwSch, 0u, &Tab);
    Check(N == 7u &&
          strcmp(RkgVidNodeOrdinalNameText(&Tab, 1u), RKG_VID_NODE_NAME_STR_VDPU381) == 0 &&
          strcmp(RkgVidNodeOrdinalNameText(&Tab, 2u), RKG_VID_NODE_NAME_STR_VEPU580) == 0 &&
          strcmp(RkgVidNodeOrdinalNameText(&Tab, 3u), RKG_VID_NODE_NAME_STR_VEPU121_0) == 0 &&
          strcmp(RkgVidNodeOrdinalNameText(&Tab, 6u), RKG_VID_NODE_NAME_STR_VEPU121_3) == 0,
          "with unit 3 (VideoEnc=1) added: %u nodes; node 1 VDPU381, node 2 VEPU580, nodes 3-6 VEPU121-0..3", N);
    for (Ord = 1u; Ord < N; Ord++) {
      (void)RkgVidNodeFriendlyNameWrite(&Tab, Ord, WideBuf, 32u);
      (void)RkgVidNodeFriendlyNameRead(WideBuf, 32u, NarrowBuf, sizeof(NarrowBuf));
      if (strcmp(NarrowBuf, RkgVidNodeNameText(Tab.Node[Ord].Name)) != 0) {
        Bad++;
      }
    }
    Check(Bad == 0u, "unit 3 + four JPEG cores: FriendlyName matches RkgVidNodeNameText on every video node");

    for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
      Up[I] = 1u;
    }
    N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
    Bad = 0u;
    for (Ord = 0u; Ord < N; Ord++) {
      const char *Want = (Ord == 0u) ? RKG_VID_NODE_3D_NAME_STR : RkgVidNodeNameText(Tab.Node[Ord].Name);
      const char *Rtpm = RkgVidRtpmCompText((Ord == 0u) ? RKG_VID_RTPM_NAME_3D : Tab.Node[Ord].Name);
      uint32_t    WLen = RkgVidNodeFriendlyNameWrite(&Tab, Ord, WideBuf, 32u);
      uint32_t    RLen = RkgVidNodeFriendlyNameRead(WideBuf, 32u, NarrowBuf, sizeof(NarrowBuf));

      if (WLen != (uint32_t)strlen(Want) || RLen != WLen || strcmp(NarrowBuf, Want) != 0 ||
          strcmp(RkgVidNodeOrdinalNameText(&Tab, Ord), Want) != 0 || strcmp(Rtpm, Want) != 0) {
        Bad++;
      }
    }
    Check(N == 12u && Bad == 0u,
          "all 14 engine slots up (%u nodes): FriendlyName, ordinal name, node table name and power component name "
          "agree on nodes 0..11", N);

    Check(RkgVidNodeFriendlyNameWrite(NULL, 0u, WideBuf, 32u) == (uint32_t)strlen(RKG_VID_NODE_3D_NAME_STR) &&
          wcscmp(WideBuf, L"GPU CSF") == 0 &&
          RkgVidNodeFriendlyNameWrite(NULL, 1u, WideBuf, 32u) == 1u && wcscmp(WideBuf, L"?") == 0 &&
          RkgVidNodeFriendlyNameWrite(&Tab, RKG_VID_NODE_MAX + 1u, WideBuf, 32u) == 1u && wcscmp(WideBuf, L"?") == 0 &&
          RkgVidNodeFriendlyNameWrite(&Tab, 0xFFFFFFFFu, WideBuf, 32u) == 1u && wcscmp(WideBuf, L"?") == 0 &&
          strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_NONE), "?") == 0 &&
          strcmp(RkgVidRtpmCompText(0xFFFFFFFFu), "?") == 0,
          "null table, out-of-range ordinals (12, 0xFFFFFFFF) and unspecified name (0): node 0 keeps GPU CSF, "
          "others answer '?'");
    WideBuf[0] = L'X';
    NarrowBuf[0] = 'X';
    Check(RkgVidNodeFriendlyNameWrite(&Tab, 6u, NULL, 32u) == 0u &&
          RkgVidNodeFriendlyNameWrite(&Tab, 6u, WideBuf, 0u) == 0u && WideBuf[0] == L'X' &&
          RkgVidNodeFriendlyNameWrite(&Tab, 6u, WideBuf, 1u) == 0u && WideBuf[0] == L'\0' &&
          RkgVidNodeFriendlyNameWrite(&Tab, 6u, WideBuf, 5u) == 4u && wcscmp(WideBuf, L"VEPU") == 0 &&
          RkgVidNodeFriendlyNameRead(NULL, 32u, NarrowBuf, sizeof(NarrowBuf)) == 0u && NarrowBuf[0] == '\0' &&
          RkgVidNodeFriendlyNameRead(WideBuf, 32u, NULL, 32u) == 0u &&
          RkgVidNodeFriendlyNameRead(WideBuf, 32u, NarrowBuf, 0u) == 0u,
          "FriendlyName write/read bounds: null pointers, zero capacity, cap=1 NUL-only and cap=5 truncation");
    WideBuf[0] = L'A';
    WideBuf[1] = (wchar_t)0x0100u;
    WideBuf[2] = L'\0';
    Check(RkgVidNodeFriendlyNameRead(WideBuf, 3u, NarrowBuf, sizeof(NarrowBuf)) == 2u &&
          strcmp(NarrowBuf, "A?") == 0,
          "FriendlyName read replaces non-ASCII wide characters with '?'");
  }

  // 复位原因名：VEPU121 四核是 JPEG 编码核，错误位一档（0x1B4 的总线错与硬件超时位）写 encoder error（引擎描述用
  //   RkgVidJpeRstWhyName），与编码核 0、1 同名，不写 decoder error；其余原因与越界值和解码单元同名
  {
    uint32_t W;
    int      Same = 1;

    for (W = 0u; W <= RKG_VID_RST_WHY_COUNT; W++) {
      if (W != RKG_VID_RST_WHY_ERROR && strcmp(RkgVidJpeRstWhyName(W), RkgVidRstWhyName(W)) != 0) {
        Same = 0;
      }
    }
    Check(Same == 1 && strcmp(RkgVidJpeRstWhyName(RKG_VID_RST_WHY_ERROR), "encoder error") == 0 &&
          strcmp(RkgVidJpeRstWhyName(RKG_VID_RST_WHY_ERROR), RkgVidVencRstWhyName(RKG_VID_RST_WHY_ERROR)) == 0 &&
          strcmp(RkgVidJpeRstWhyName(RKG_VID_RST_WHY_COUNT), "?") == 0,
          "vepu121 reset lines name the error reason 'encoder error' (not 'decoder error'); every other reason has "
          "the decoder name");
  }
}


// =====================================================================================================================
// VID-ENG-NODE rga3（"RGA3" 节点：核 0 的引擎产生节点、核 1 是它的第二引擎，header-only video_calc.h）：节点表按引擎号
//   的"已上电"数组取（参考脚本 vpk_ref.py 的七组，IEP2 的两组取与本包引擎数相适应的
//   等价组）；只有核 1 在运行时没有节点（主引擎决定节点是否存在，与 vdec1 同一规则）；第二引擎的节点序与单元号反查
//   先换成主引擎；节点的元数据是 PROC 类型与 RGA3 的名字；建上下文在 "RGA3" 节点上收单元 7、别的单元号拒绝。
//   真实输入：引擎的"已上电"取驱动自己的上电结果（0/1），不是系统或硬件传入的结构；节点表名、单元号与私有数据
//   长度取本头与共享头的现值。
// =====================================================================================================================
void
TestVidNodeRga3 (void)
{
  RKG_VID_NODE_TABLE Tab;
  RKG_VID_NODE_META  M;
  RKG_VID_CTX_PRIV   P;
  RKG_VID_CTX_RES    R;
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  uint32_t           N;
  uint32_t           I;

  Section("VID-ENG-NODE rga3");

  // 1. 全部主引擎上电：节点 10 是 RGA3（节点序接在 VEPU121 四核之后），引擎集合是核 0 与核 1 两位（0x1800）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 12u && Tab.Node[10].EngIx == RKG_VID_ENGINE_RGA3_0 && Tab.Node[10].Unit == RKG_VID_SUB_UNIT_RGA3 &&
        Tab.Node[10].Type == RKG_VID_NODE_TYPE_PROC && Tab.Node[10].Name == RKG_VID_NODE_NAME_RGA3 &&
        Tab.Node[10].Set == ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)) &&
        RkgVidNodeEngines(&Tab, 10u) == 0x1800u &&
        Tab.Node[11].EngIx == RKG_VID_ENGINE_IEP2 && Tab.Node[11].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        Tab.Node[11].Type == RKG_VID_NODE_TYPE_PROC && Tab.Node[11].Name == RKG_VID_NODE_NAME_IEP2 &&
        Tab.Node[11].Set == (1u << RKG_VID_ENGINE_IEP2),
        "all up: %u node(s), node 10 is RGA3 (unit %u, process) with the two-engine set 0x%x and node 11 is IEP2 "
        "(unit 8, process, set 0x%x)", N, Tab.Node[10].Unit, RkgVidNodeEngines(&Tab, 10u), Tab.Node[11].Set);

  // 2. 只有核 0 上电：节点 1 是 RGA3，集合只有核 0 一位（0x800）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_RGA3_0] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].EngIx == RKG_VID_ENGINE_RGA3_0 && Tab.Node[1].Name == RKG_VID_NODE_NAME_RGA3 &&
        Tab.Node[1].Set == (1u << RKG_VID_ENGINE_RGA3_0) && RkgVidNodeEngines(&Tab, 1u) == 0x800u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_0) == 1u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_RGA3_0) == RKG_VID_SUB_UNIT_RGA3,
        "core 0 alone: %u node(s), node 1 is RGA3 with the one-engine set 0x800; core 0 answers node 1 and unit %u",
        N, RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_RGA3_0));

  // 3. 只有核 1 上电：没有视频节点（节点是否存在由主引擎决定），核 1 不进任何集合
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_RGA3_1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 1u && Tab.Node[1].Set == 0u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1) == RKG_VID_NODE_3D &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1) == 0u,
        "core 1 alone: %u node(s), core 1 is in no set and answers node 0 (3D) and unit 0 - its master is not running",
        N);

  // 4. 两核都上电：一个节点，集合两位；核 1 的反查先换成主引擎——回核 0 的节点序与单元 7
  Up[RKG_VID_ENGINE_RGA3_0] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)) &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1) == 1u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1) == RKG_VID_SUB_UNIT_RGA3,
        "both cores up: %u node(s) with the two-engine set 0x%x; RGA3 core 1 answers its master's node %u and unit %u",
        N, Tab.Node[1].Set, RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1),
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_RGA3_1));

  // 5. vdec0 加两核：节点 1 是 VDPU381、"RGA3" 是节点 2（"vdec0 + 两核"组的等价组）
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 3u && Tab.Node[1].EngIx == RKG_VID_ENGINE_VDEC0 && Tab.Node[2].Name == RKG_VID_NODE_NAME_RGA3 &&
        Tab.Node[2].Set == ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)),
        "vdec0 plus both RGA3 cores: %u node(s), node 1 is %s and node 2 is RGA3 (set 0x%x)", N,
        RkgVidNodeNameText(Tab.Node[1].Name), Tab.Node[2].Set);

  // 6. 起点组合（vdec0、AV1、编码核 0，VideoRga 为 0 或两核都没有起来）：节点数与节点序与起点相同——上限加了 1，
  //    报出的节点数不变（上限不是报出数）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 4u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 && Tab.Node[2].Name == RKG_VID_NODE_NAME_VDPU981 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_VEPU580 && Tab.Node[4].EngIx == RKG_VID_ENGINE_COUNT &&
        Tab.Node[10].EngIx == RKG_VID_ENGINE_COUNT,
        "the start-point combination (VideoRga off): %u node(s) in the start-point order; node 4 and node 10 are "
        "empty - the raised limit does not change the reported count", N);

  // 7. 元数据：RGA3 节点的类型是 PROC（ddi.c 映射到 DXGK_ENGINE_TYPE_VIDEO_PROCESSING）、名字是 RGA3，其余字段与
  //    解码、编码节点相同（GpuMmu 真、IOMMU 假、三个调度标志位 0）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_RGA3_0] = 1u;
  Up[RKG_VID_ENGINE_RGA3_1] = 1u;
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(RkgVidNodeMetaVideo(&Tab, 1u, &M) == 1u && M.Type == RKG_VID_NODE_TYPE_PROC &&
        M.Name == RKG_VID_NODE_NAME_RGA3 && M.GpuMmu == 1u && M.IoMmu == 0u && M.SchedFlags == 0u &&
        strcmp(RkgVidNodeNameText(M.Name), RKG_VID_NODE_NAME_STR_RGA3) == 0,
        "the RGA3 node's metadata: type process (name %s), gpu mmu yes, iommu no, no hardware queue",
        RkgVidNodeNameText(M.Name));

  // 8. 建上下文：RGA3 节点上单元 7 受理；同一节点收到单元 1 按单元号拒绝；VDPU381 节点（节点序 1 的 vdec0 表）上
  //    收到单元 7 同样拒绝。私有数据用合格值（magic 'VKGR'、版本 1、16 字节）
  memset(&P, 0, sizeof(P));
  P.Magic = (uint32_t)RKG_VID_CTX_PRIV_MAGIC;
  P.Version = (uint16_t)RKG_VID_CTX_PRIV_VERSION;
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_RGA3;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 1u, &R) == RKG_VID_CTX_R_OK,
        "the RGA3 node accepts unit 7 (reason %u)", R.Reason);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU381;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, 1u, &R) == RKG_VID_CTX_R_UNIT &&
        R.Unit == RKG_VID_SUB_UNIT_VDPU381,
        "the RGA3 node refuses unit 1 (got unit %u, expected %u)", R.Unit, RKG_VID_SUB_UNIT_RGA3);
  (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &Tab);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_RGA3;
  Check(RkgVidCtxAccept((uint32_t)sizeof(P), &P, &Tab, RKG_VID_NODE_DECODE, &R) == RKG_VID_CTX_R_UNIT &&
        R.Unit == RKG_VID_SUB_UNIT_RGA3,
        "the VDPU381 node (node 1) refuses unit 7 (got unit %u, expected %u)", R.Unit, RKG_VID_SUB_UNIT_VDPU381);

  // 复位原因名：RGA3 两核是视频处理单元，错误位一档与 IEP2 同为 unit error（引擎描述用 RkgVidProcRstWhyName），
  //   不写解码单元的 decoder error；其余原因与越界值和解码单元同名
  {
    uint32_t W;
    int      Same = 1;

    for (W = 0u; W <= RKG_VID_RST_WHY_COUNT; W++) {
      if (W != RKG_VID_RST_WHY_ERROR && strcmp(RkgVidProcRstWhyName(W), RkgVidRstWhyName(W)) != 0) {
        Same = 0;
      }
    }
    Check(Same == 1 && strcmp(RkgVidProcRstWhyName(RKG_VID_RST_WHY_ERROR), "unit error") == 0 &&
          strcmp(RkgVidProcRstWhyName(RKG_VID_RST_WHY_COUNT), "?") == 0,
          "rga3 reset lines name the error reason 'unit error' (not 'decoder error'); every other reason has the "
          "decoder name");
  }

  // 9. 混合调度（HwSch = 0 与 HwSch = 1）：节点数、节点表、按节点的调度标志位与运行时电源组件表
  //    节点 0 由 RkgHwSchNodeFlags(HwSchActive) 决定：HwSch=0 报 0/0/0，HwSch=1 报 1/1/0；
  //    视频节点（节点 1..N-1）在两种模式下均完整报出且 RkgVidNodeMetaVideo 的 SchedFlags 恒为 0（软件调度）；
  //    运行时电源组件表（RkgVidRtpmCompBuild）在 HwSch=0 与 HwSch=1 下产出相同的组件集合。
  {
    RKG_VID_NODE_TABLE T0, T1;
    RKG_HWSCH_NODE     N0Sw, N0Hw;
    RKG_VID_RTPM_COMP  C0[RKG_VID_RTPM_COMP_MAX], C1[RKG_VID_RTPM_COMP_MAX];
    uint32_t           Rep0 = 0u, Rep1 = 0u;
    uint32_t           Nc0, Nc1, Ord, BadFlag = 0u, BadDiff = 0u;

    for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
      Up[I] = 1u;
    }
    Nc0 = RkgVidNodeLayoutEng(Up, 0u, 0u, &T0);
    Nc1 = RkgVidNodeLayoutEng(Up, 1u, 0u, &T1);
    RkgHwSchNodeFlags(0u, &N0Sw);
    RkgHwSchNodeFlags(1u, &N0Hw);
    for (Ord = 0u; Ord <= RKG_VID_ENGINE_SLOTS; Ord++) {
      if (T0.Node[Ord].EngIx != T1.Node[Ord].EngIx || T0.Node[Ord].Unit != T1.Node[Ord].Unit ||
          T0.Node[Ord].Type != T1.Node[Ord].Type || T0.Node[Ord].Name != T1.Node[Ord].Name ||
          T0.Node[Ord].Set != T1.Node[Ord].Set) {
        BadDiff++;
      }
    }
    for (Ord = RKG_VID_NODE_DECODE; Ord < Nc1; Ord++) {
      RKG_VID_NODE_META M0, M1;
      if (RkgVidNodeMetaVideo(&T0, Ord, &M0) != 1u || RkgVidNodeMetaVideo(&T1, Ord, &M1) != 1u ||
          M0.SchedFlags != 0u || M1.SchedFlags != 0u ||
          M0.Type != M1.Type || M0.Name != M1.Name || M0.GpuMmu != 1u || M1.GpuMmu != 1u ||
          M0.IoMmu != 0u || M1.IoMmu != 0u) {
        BadFlag++;
      }
    }
    Check(Nc0 == 12u && Nc1 == 12u && T0.Count == 12u && T1.Count == 12u && BadDiff == 0u,
          "mixed scheduling node table: HwSch=0 (%u nodes) and HwSch=1 (%u nodes) produce identical layouts (diffs %u)",
          Nc0, Nc1, BadDiff);
    Check(N0Sw.ContextSchedulingSupported == 0u && N0Sw.RingBufferFenceRelease == 0u &&
          N0Sw.MaxInFlightHwQueueBuffers == 0u &&
          N0Hw.ContextSchedulingSupported == 1u && N0Hw.RingBufferFenceRelease == 1u &&
          N0Hw.MaxInFlightHwQueueBuffers == 0u &&
          RkgVidNodeMetaVideo(&T1, RKG_VID_NODE_3D, &M) == 0u && BadFlag == 0u,
          "per-node scheduling flags: node 0 is 0/0/0 (HwSch=0) and 1/1/0 (HwSch=1); all 11 video nodes report "
          "SchedFlags=0 in both modes (bad %u)", BadFlag);
    {
      uint32_t R0 = RkgVidRtpmCompBuild(RKG_VID_RTPM_MODE_DRIVER, &T0, &Rep0, C0);
      uint32_t R1 = RkgVidRtpmCompBuild(RKG_VID_RTPM_MODE_DRIVER, &T1, &Rep1, C1);
      uint32_t CmpDiff = 0u;

      if (R0 == R1) {
        for (I = 0u; I < R0; I++) {
          if (C0[I].Node != C1[I].Node || C0[I].Name != C1[I].Name || C0[I].StateCount != C1[I].StateCount) {
            CmpDiff++;
          }
        }
      }
      Check(R0 == 12u && R1 == 12u && Rep0 == 0u && Rep1 == 0u && CmpDiff == 0u &&
            C1[0].StateCount == 1u && C1[1].StateCount == 2u && C1[11].StateCount == 2u,
            "runtime power component table under HwSch=1 matches HwSch=0 (%u/%u components, diffs %u)", R0, R1, CmpDiff);
    }
  }
}
