// test_vid_job.c：hosttest_core 的用例之一，覆盖视频作业——作业描述与启动序列、各单元的作业笔序与判定、
//   编码核 1 作第二引擎、编码、解码与 IEP2 结果的读回。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// VID-ENG-JOB venc1（编码核 1 作编码节点的第二引擎，header-only video_calc.h、video_venc_calc.h、video_wtab.h）：
//   引擎号与主引擎（编码核 1 接在 vdec1 之后、主引擎是编码核 0）；编码节点的引擎集合（核 1 与核 0 都在运行时是
//   {编码核 0, 编码核 1}，核 1 不占节点序，核 0 不在时它不进任何集合）；作业笔序（两核共用 RkgVidJobVenc，逐笔与核 0
//   相同、只有窗口由引擎描述给）；0x304 的可写性（用户写表不接受它，固定段第 8 笔写 0、两核相同）；结果读回按执行核
//   （RkgVidVencCoreOfOrd 选核 0 或核 1，结果环仍按用户序号取）。
//   video_venc_hw.c 的引擎描述（窗口 Venc1、Venc1Mmu 与复位的 RkgVidVenc1Reset）与 vidEngVencResultPut 的选核分支不链接进主机
//   单测：纯判定 RkgVidVencCoreOfOrd 在这里测，描述数据与真实读数由单文件编译与开发板判据第 4 步核对。
//   真实输入：编码核还没有在开发板上跑过作业——0x02C 按 0、0xFFFFFFFF 与 0x00000201，0x4000 按 0x00006A2C，
//   0x402C 按 0x004BF001（与 VID-ENG-JOB encresult 一节同一来源）。
// =====================================================================================================================
void
TestVidEnc1 (void)
{
  RKG_VID_NODE_TABLE     Tab;
  RKG_VID_REG_ENTRY      Ent[3];
  RKG_VID_JOB_STEP       St;
  rkgpu_video_enc_result A[RKGPU_VENC_RESULT_RING];
  rkgpu_video_enc_result Item;
  rkgpu_video_enc_result Got;
  uint32_t               Raw[RKGPU_VENC_RAW_COUNT];
  uint32_t               Up[RKG_VID_ENGINE_SLOTS];
  uint32_t               Head = 0u;
  uint32_t               Count = 0u;
  uint32_t               Bad;
  uint32_t               I;
  uint32_t               N;

  Section("VID-ENG-JOB venc1");
  memset(Ent, 0, sizeof(Ent));
  Ent[0].Reg = 0x020u;
  Ent[0].Flags = 0u;
  Ent[0].Value = 0x01000000u;
  Ent[1].Reg = 0x200u;
  Ent[1].Flags = 0u;
  Ent[1].Value = 0x004BF000u;
  Ent[2].Reg = 0x400u;
  Ent[2].Flags = 0u;
  Ent[2].Value = 0x00000000u;
  memset(A, 0, sizeof(A));
  memset(&Item, 0, sizeof(Item));
  memset(&Got, 0, sizeof(Got));
  memset(Raw, 0, sizeof(Raw));

  // 1. 引擎号与主引擎：编码核 1 是核 0 之后的第二引擎，VDPU121、rkjpegd、四个 VEPU121 核、RGA3 两核与 IEP2 接在它
  //    之后（引擎数之内）；编码核 1 的主引擎是编码核 0，RGA3 核 1 的主引擎是核 0，IEP2 的主引擎是它自己；RGA3 两核与
  //    IEP2 的描述接进来之后引擎数从 11 变成 14、主引擎数从 9 变成 11、引擎号上界从 11 变成 14
  Check(RKG_VID_ENGINE_VENC1 == RKG_VID_ENGINE_VDEC1 + 1u && RKG_VID_ENGINE_VENC1 < RKG_VID_ENGINE_COUNT &&
        RKG_VID_ENGINE_VDPU121 == RKG_VID_ENGINE_VENC1 + 1u &&
        RKG_VID_ENGINE_RGA3_0 == RKG_VID_ENGINE_JPEGE3 + 1u && RKG_VID_ENGINE_RGA3_1 == RKG_VID_ENGINE_RGA3_0 + 1u &&
        RKG_VID_ENGINE_IEP2 == RKG_VID_ENGINE_RGA3_1 + 1u &&
        RKG_VID_ENGINE_COUNT == 14u && RKG_VID_ENGINE_SLOTS == 14u && RKG_VID_ENGINE_MASTER_COUNT == 11u &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_VENC1) == RKG_VID_ENGINE_VENC0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_RGA3_0) == RKG_VID_ENGINE_RGA3_0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_RGA3_1) == RKG_VID_ENGINE_RGA3_0 &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_IEP2) == RKG_VID_ENGINE_IEP2,
        "encoder core 1 is engine %u, inside the engine count %u (the engine slots are %u); its master is encoder "
        "core 0 (%u), the RGA3 cores are engines %u and %u with the master count at %u",
        RKG_VID_ENGINE_VENC1, RKG_VID_ENGINE_COUNT, RKG_VID_ENGINE_SLOTS, RKG_VID_ENGINE_VENC0,
        RKG_VID_ENGINE_RGA3_0, RKG_VID_ENGINE_RGA3_1, RKG_VID_ENGINE_MASTER_COUNT);

  // 2. 编码节点的引擎集合：核 0、核 1 都在运行 → 节点 1（编码节点）的集合是两位；核 1 不在 → 只有核 0 一位、节点数
  //    不变；核 0 不在而核 1 在 → 编码节点不存在，核 1 不进任何集合
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  Up[RKG_VID_ENGINE_VENC1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].EngIx == RKG_VID_ENGINE_VENC0 && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VEPU580 &&
        Tab.Node[1].Name == RKG_VID_NODE_NAME_VEPU580 &&
        Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1)),
        "encoder core 0 and encoder core 1 up: %u node(s), the encoder node is encoder core 0 (unit %u VEPU580) "
        "with the set {encoder core 0, encoder core 1} (0x%x)", N, Tab.Node[1].Unit, Tab.Node[1].Set);
  Up[RKG_VID_ENGINE_VENC1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].Set == (1u << RKG_VID_ENGINE_VENC0),
        "encoder core 1 down: still %u node(s), the encoder node's engine set is encoder core 0 alone (0x%x)", N,
        Tab.Node[1].Set);
  Up[RKG_VID_ENGINE_VENC0] = 0u;
  Up[RKG_VID_ENGINE_VENC1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 1u && Tab.Node[1].Set == 0u,
        "only encoder core 1 up: %u node(s), encoder core 1 is in no set (its master encoder core 0 is not running)",
        N);

  // 3. 作业笔序：编码核 1 用编码核 0 的作业描述（同一 IP），固定段逐笔与核 0 的用例同一组字面值；只有执行窗口由引擎
  //    描述给（vdec.c 的 Venc1），笔序逐笔相同。0x304 ← 0 是固定段的最后一笔写（两核都在每帧写一次，不做握手）
  {
    static const uint32_t FixedOff[7] = { 0x014u, 0x014u, 0x5300u, 0x020u, 0x024u, 0x028u, 0x304u };
    static const uint32_t FixedVal[7] = { 0x00000002u, 0x00000000u, 0x00000002u, 0x000001F7u, 0x00000000u,
                                          0xFFFFFFFFu, 0x00000000u };

    Bad = 0u;
    for (I = 0u; I < 7u; I++) {
      uint32_t Idx = (I < 1u) ? I : (I + 1u);        // 第 2 笔是 5 µs 延时，不是写

      if (RkgVidJobStep(&RkgVidJobVenc, Idx, Ent, 3u, &St) == 0u || St.Kind != RKG_VID_JOB_ST_WRITE ||
          St.Off != FixedOff[I] || St.Val != FixedVal[I]) {
        Bad++;
      }
    }
    Check(Bad == 0u && RkgVidJobStep(&RkgVidJobVenc, 12u, Ent, 3u, &St) == 1u &&
          St.Kind == RKG_VID_JOB_ST_WRITE && St.Off == RKG_VID_VENC_JOB_START &&
          St.Val == RKG_VID_VENC_JOB_START_VAL,
          "encoder core 1 runs the encoder core 0 sequence step by step: 0x014 <- 2, 5 us, 0x014 <- 0, 0x5300 <- 2, "
          "0x020 <- 0x1f7, 0x024 <- 0, 0x028 <- 0xffffffff, 0x304 <- 0, then the entries, the barrier and the start "
          "bit (only the window differs)");
  }

  // 4. 0x304 的可写性：用户写表把双核握手当内核自管寄存器移出 H.264 与 HEVC 两张表，两种格式都判 not-writable；
  //    因此不需要为用户条目加笔，驱动自己在固定段写 0x304 ← 0（复位值也是 0，单核不配对）
  {
    uint32_t Kind = 0u;

    Check(RkgVidValidWrVepu580(RKG_VID_SUB_FMT_H264E, 0x304u, &Kind) == 0u &&
          Kind == RKG_VID_KNOWN_NOT_WRITABLE &&
          RkgVidValidWrVepu580(RKG_VID_SUB_FMT_H265E, 0x304u, &Kind) == 0u &&
          Kind == RKG_VID_KNOWN_NOT_WRITABLE &&
          RkgVidValidSegHas(RkgVidValidVepu580Writable, RKG_VID_VALID_VEPU580_WRITABLE_SEGS, 0x304u) == 0u &&
          RkgVidValidSegHas(RkgVidValidVepu580H265Writable, RKG_VID_VALID_VEPU580_H265_WRITABLE_SEGS, 0x304u) == 0u,
          "0x304 is kernel managed: the H.264 and HEVC user write tables do not accept it, so no user entry is added; "
          "the driver writes 0x304 <- 0 in the fixed step for both cores");
  }

  // 5. 结果读回按执行引擎：作业的节点内引擎序 0 是编码核 0、1 是编码核 1（编码节点只有这两个引擎）；同一用户序号的
  //    作业在核 1 上执行时，结果按核 1 窗口的读数填一项，环仍按用户序号取（不按执行核、不按栅栏号）
  Check(RkgVidVencCoreOfOrd(0u) == 0u && RkgVidVencCoreOfOrd(1u) == 1u && RkgVidVencCoreOfOrd(2u) == 1u,
        "the executing core follows the node-internal engine ordinal: 0 is encoder core 0, any other ordinal (only 1 "
        "on the encoder node) is encoder core 1");
  Raw[RKGPU_VENC_RAW_STATUS] = 0x00000201u;
  Raw[RKGPU_VENC_RAW_BSBYTES] = 0x00006A2Cu;
  Raw[RKGPU_VENC_RAW_BSHIGH] = 0x12340008u;
  Raw[RKGPU_VENC_RAW_QPSUM] = 0x0000012Cu;
  Raw[RKGPU_VENC_RAW_BSPTR] = 0x004BF001u;
  Raw[RKGPU_VENC_RAW_SLICES] = 0x00000001u;
  RkgpuVencResultFill(&Item, 320u, RKG_VID_JOB_FAIL, 1u, Raw);   /* 读的是核 1 窗口的状态段 */
  Check(RkgpuVencResultRingPut(A, &Head, &Count, 0x1122334455667788ull, &Item) == 0u && Head == 1u && Count == 1u &&
        A[0].Fence == 320u && A[0].UserSeq == 0x1122334455667788ull && A[0].Status == 0x00000201u &&
        A[0].BsBytes == 0x00006A2Cu && A[0].Slices == 1u && A[0].ReadOk == 1u,
        "a job executed on encoder core 1 keeps the core 1 readings (0x02c 0x201, 0x4000 0x6a2c) under its user "
        "sequence %llx, fence %u", (unsigned long long)0x1122334455667788ull, A[0].Fence);
  Check(RkgpuVencResultRingFind(A, Head, Count, 0x1122334455667788ull, &Got) == 1u && Got.Fence == 320u &&
        Got.Status == 0x00000201u && Got.BsBytes == 0x00006A2Cu && Got.BsHigh == 0x12340008u && Got.QpSum == 0x0000012Cu &&
        Got.BsPtr == 0x004BF001u && Got.Slices == 1u,
        "the result ring is still looked up by the user sequence: the same sequence answers the core 1 item with all "
        "nine status readings, whichever encoder core executed it");
  Check(RkgpuVencResultRingFind(A, Head, Count, 320u, &Got) == 0u,
        "the ring is not looked up by the submission fence: fence 320 is not a user sequence");
}

// =====================================================================================================================
// VID-ENG-JOB（作业执行与完成，header-only video_calc.h）：视频单元没有命令处理器，节点 1（vdec0）与节点 2（AV1）的
//   作业都由内核直接写寄存器启动。覆盖五块纯逻辑：vdec0 启动序列的逐笔生成（固定的 8 笔、用户条目、内存屏障、启动位，
//   启动位永远最后一笔）、0x380 的状态判定（完成、错误位、硬件超时、页错误各一例）、0x384～0x39C 出错状态字的拆分
//   （失败行与完成行打它）、启动前的五道判定（视频没在运行、失效、等复位、队列空、进程没有影子目录）、AV1 的启动步骤
//   （46 笔固定加用户条目）、swreg1 的完成判定与同一组五道判定（第 13 段）。
//   真实输入：开发板实测——产品号 0x53813F05（[31:16] = 0x5381）、两组 IOMMU 空闲时 STATUS 0x00000018、
//   AUTO_GATING 0x80000003（bit31 已置）、影子目录 0x44BF1D000 编码成 0x4BF1D401（写 0x4BF1D401 读回 0x4BF1D400）。
//   两家厂商驱动在同一状态的读数：厂商 6.1 的 MPP 把 0x380 的 bit0 当 IRQ、bit1 当 IRQ_RAW、bit2 就绪、bit3 总线错、
//   bit4 错误、bit5 超时、bit6 缓冲空、bit7 colmv 参考错、bit8 CABAC 结束、bit9 软复位就绪，错误掩码取 bit4～bit7
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h、
//    mpp_rkvdec2_link.c、mpp_rkvdec2.c]；主线 vdpu381 读同一个 0x380，只认 bit2 就绪、bit4 错误、
//   bit5 超时、bit9 软复位就绪，没有就绪就按错误收尾
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h、
//    rkvdec.c]。主线老的 rk3399 变体把同一批状态放在 0x004 的 bit12～bit18，读数不能跨变体套用。
//   另两块：清队列与"正在写寄存器的那一次启动"的判定（RkgVidPurgeStartPlan：没有启动、启动属于别的进程、启动在
//   本次范围里），失败作业补写写表的行文（RkgVidJobDumpLine）。真实输入：开发板实测进程 0x26E0 销毁时进程 0x2678 的
//   作业 32 正在写寄存器；作业 32 的 164 条写表取自同一段内核日志的逐笔行（下面的 k_vidJob32Table）。
// =====================================================================================================================

// 开发板实测的一张写表：x64 探针 h264-main-b-1 那一帧（作业 32，进程 0x2678），164 条，取自内核日志逐笔行
//   "D vdec: job 32 step 9/174" 到 "step 172/174"（窗口偏移减 0x100 即寄存器号）。日志不带条目的标志位，这里填 0
typedef struct {
  uint16_t Reg;
  uint32_t Value;
} VID_JOB_ROW;

static const VID_JOB_ROW k_vidJob32Table[] = {
  { 0x020u, 0x00000000u }, { 0x024u, 0x00000001u }, { 0x030u, 0x00000182u }, { 0x034u, 0x00048201u },
  { 0x038u, 0x00000000u }, { 0x03Cu, 0x00000000u }, { 0x040u, 0x00000190u }, { 0x044u, 0x00003FFFu },
  { 0x048u, 0x00000014u }, { 0x04Cu, 0x00000014u }, { 0x050u, 0x000012C0u }, { 0x054u, 0x00000006u },
  { 0x058u, 0x00000000u }, { 0x05Cu, 0x00000000u }, { 0x060u, 0x00000000u }, { 0x064u, 0x00000000u },
  { 0x068u, 0x800FFFEFu }, { 0x06Cu, 0x00000000u }, { 0x070u, 0x00000000u }, { 0x074u, 0x00000000u },
  { 0x078u, 0x00000000u }, { 0x07Cu, 0x00000000u }, { 0x080u, 0x00EFFFFFu }, { 0x100u, 0x00000000u },
  { 0x104u, 0x00000002u }, { 0x108u, 0x00000002u }, { 0x10Cu, 0x00000000u }, { 0x110u, 0x00000000u },
  { 0x114u, 0x00000000u }, { 0x118u, 0x00000000u }, { 0x11Cu, 0x00000000u }, { 0x120u, 0x00000000u },
  { 0x124u, 0x00000000u }, { 0x128u, 0x00000000u }, { 0x12Cu, 0x00000000u }, { 0x130u, 0x00000000u },
  { 0x134u, 0x00000000u }, { 0x138u, 0x00000000u }, { 0x13Cu, 0x00000000u }, { 0x140u, 0x00000000u },
  { 0x144u, 0x00000000u }, { 0x148u, 0x00000000u }, { 0x14Cu, 0x00000000u }, { 0x150u, 0x00000000u },
  { 0x154u, 0x00000000u }, { 0x158u, 0x00000000u }, { 0x15Cu, 0x00000000u }, { 0x160u, 0x00000000u },
  { 0x164u, 0x00000000u }, { 0x168u, 0x00000000u }, { 0x16Cu, 0x00000000u }, { 0x170u, 0x00000000u },
  { 0x174u, 0x00000000u }, { 0x178u, 0x00000000u }, { 0x17Cu, 0x00000000u }, { 0x180u, 0x00000000u },
  { 0x184u, 0x00000000u }, { 0x188u, 0x00000000u }, { 0x18Cu, 0x0000000Eu }, { 0x190u, 0x00000000u },
  { 0x194u, 0x00000000u }, { 0x198u, 0x00000000u }, { 0x19Cu, 0x00000000u }, { 0x1A0u, 0x00000000u },
  { 0x1A4u, 0x00000000u }, { 0x1A8u, 0x00000000u }, { 0x1ACu, 0x00000000u }, { 0x1B0u, 0x00000000u },
  { 0x1B4u, 0x00000000u }, { 0x1B8u, 0x00000000u }, { 0x1BCu, 0x00000000u }, { 0x1C0u, 0x00000000u },
  { 0x200u, 0x10503000u }, { 0x204u, 0x10503000u }, { 0x208u, 0x10244000u }, { 0x20Cu, 0x10260200u },
  { 0x210u, 0x10244000u }, { 0x214u, 0x10209B80u }, { 0x218u, 0x1020A300u }, { 0x21Cu, 0x1020C4C0u },
  { 0x220u, 0x1020A440u }, { 0x224u, 0x1020A800u }, { 0x228u, 0x1020C5C0u }, { 0x22Cu, 0x10208000u },
  { 0x230u, 0x1020AF80u }, { 0x234u, 0x1020B700u }, { 0x238u, 0x1020C8C0u }, { 0x23Cu, 0x00000000u },
  { 0x240u, 0x00000000u }, { 0x244u, 0x00000000u }, { 0x248u, 0x00000000u }, { 0x24Cu, 0x00000000u },
  { 0x250u, 0x00000000u }, { 0x254u, 0x00000000u }, { 0x258u, 0x00000000u }, { 0x25Cu, 0x00000000u },
  { 0x260u, 0x00000000u }, { 0x264u, 0x00000000u }, { 0x268u, 0x00000000u }, { 0x26Cu, 0x00000000u },
  { 0x270u, 0x00000000u }, { 0x274u, 0x00000000u }, { 0x278u, 0x00000000u }, { 0x27Cu, 0x00000000u },
  { 0x280u, 0x00000000u }, { 0x284u, 0x10201000u }, { 0x288u, 0x00000000u }, { 0x28Cu, 0x10205000u },
  { 0x290u, 0x10212000u }, { 0x294u, 0x10212000u }, { 0x298u, 0x10212000u }, { 0x29Cu, 0x10212000u },
  { 0x2A0u, 0x10212000u }, { 0x2A4u, 0x10212000u }, { 0x2A8u, 0x10212000u }, { 0x2ACu, 0x10212000u },
  { 0x2B0u, 0x10212000u }, { 0x2B4u, 0x10212000u }, { 0x2B8u, 0x10212000u }, { 0x2BCu, 0x10212000u },
  { 0x2C0u, 0x10212000u }, { 0x2C4u, 0x10212000u }, { 0x2C8u, 0x10212000u }, { 0x2CCu, 0x10212000u },
  { 0x2D0u, 0x10206000u }, { 0x2D4u, 0x1022E200u }, { 0x2D8u, 0x1022E200u }, { 0x2DCu, 0x1022E200u },
  { 0x2E0u, 0x1022E200u }, { 0x2E4u, 0x1022E200u }, { 0x2E8u, 0x1022E200u }, { 0x2ECu, 0x1022E200u },
  { 0x2F0u, 0x1022E200u }, { 0x2F4u, 0x1022E200u }, { 0x2F8u, 0x1022E200u }, { 0x2FCu, 0x1022E200u },
  { 0x300u, 0x1022E200u }, { 0x304u, 0x1022E200u }, { 0x308u, 0x1022E200u }, { 0x30Cu, 0x1022E200u },
  { 0x310u, 0x1022E200u }, { 0x314u, 0x10200000u }, { 0x320u, 0x00000000u }, { 0x324u, 0x00000000u },
  { 0x328u, 0x00000000u }, { 0x32Cu, 0x00000000u }, { 0x330u, 0x00000000u }, { 0x400u, 0x0000000Bu },
  { 0x404u, 0x00000001u }, { 0x408u, 0x00000000u }, { 0x40Cu, 0x00000000u }, { 0x410u, 0x00000000u },
  { 0x414u, 0x00000000u }, { 0x418u, 0x00000000u }, { 0x420u, 0x00000000u }, { 0x434u, 0x00000000u },
  { 0x438u, 0x311100FFu }, { 0x43Cu, 0x00000000u }, { 0x440u, 0x00000000u }, { 0x444u, 0x00000000u },
  { 0x448u, 0x00000000u }, { 0x44Cu, 0x00000000u }, { 0x450u, 0x00000000u }, { 0x454u, 0x00000000u },
};

// 把补写的一行拆回各笔，与 RkgVidJobStep 逐笔核对。Line 是 RkgVidJobDumpLine 的正文；*Next 是期望的下一笔下标
//   （从 0 起），核对通过时前移。返回 1 = 行首的 "steps <首>-<末>/<总笔数>: " 与各笔都对得上
static int
VidJobDumpParse (const char *Line, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, uint32_t *Next)
{
  RKG_VID_JOB_STEP St;
  unsigned         A = 0u;
  unsigned         B = 0u;
  unsigned         T = 0u;
  int              Used = 0;
  const char      *P;
  uint32_t         I;

  if (sscanf(Line, "steps %u-%u/%u:%n", &A, &B, &T, &Used) != 3 || Used == 0) {
    return 0;
  }
  if (A != *Next + 1u || T != RkgVidJobSteps(&RkgVidJobVdec0, Count) || B < A || (B - A + 1u) > RKG_VID_JOB_DUMP_PER_LINE) {
    return 0;
  }
  P = Line + Used;
  for (I = A - 1u; I < B; I++) {
    unsigned Off = 0u;
    unsigned Val = 0u;
    int      N = 0;

    if (*P != ' ') {
      return 0;
    }
    P++;
    if (RkgVidJobStep(&RkgVidJobVdec0, I, Ent, Count, &St) == 0u) {
      return 0;
    }
    if (St.Kind == RKG_VID_JOB_ST_BARRIER) {
      if (strncmp(P, "barrier", 7) != 0) {
        return 0;
      }
      P += 7;
    } else {
      if (sscanf(P, "[0x%x] <- 0x%x%n", &Off, &Val, &N) != 2 || N == 0 || Off != St.Off || Val != St.Val) {
        return 0;
      }
      P += N;
    }
    if (I + 1u < B) {
      if (*P != ',') {
        return 0;
      }
      P++;
    }
  }
  if (*P != '\0') {
    return 0;
  }
  *Next = B;
  return 1;
}

void
TestVidJob (void)
{
  RKG_VID_SUB_PRIV  Priv;
  RKG_VID_JOB_STEP  St;
  RKG_VID_JOB_JUDGE Jd;
  RKG_VID_MMU_FAULT F;
  RKG_VID_REG_ENTRY Ent[3];
  uint32_t          Dte;
  uint32_t          N;
  uint32_t          I;
  uint32_t          Start = 0xFFFFFFFFu;
  uint32_t          Barrier = 0xFFFFFFFFu;
  uint32_t          Writes = 0u;

  Section("VID-ENG-JOB");

  // 1. 常量：function 段从窗口 0x100 起；固定的 8 笔（页目录的切换不在这张表里，由 RkgVidMmuSwitchRun 先做）；
  //    vdec0 的作业描述：每个中断都结束作业（主线与厂商都不在中断之后继续等），就绪位 bit2，错误掩码 bit3、4、5、7
  Check(RKG_VID_JOB_WIN == 0x100u && RKG_VID_JOB_FIXED == 8u && RkgVidJobVdec0.FixedCount == 8u &&
        RkgVidJobVdec0.HighOf == NULL && RkgVidJobVdec0.UserBase == 0x100u && RkgVidJobVdec0.StartOff == 0x128u &&
        RkgVidJobVdec0.EndMask == 0xFFFFFFFFu && RkgVidJobVdec0.DoneBit == RKG_VID_JOB_ST_DONE &&
        RkgVidJobVdec0.ErrMask == 0x000000B8u && RkgVidJobVdec0.TimeoutBit == RKG_VID_JOB_ST_TIMEOUT,
        "window offset 0x100, 8 fixed writes (the directory switch runs before them); every interrupt ends the job, "
        "ready is bit2 and the error mask is bit3/4/5/7 (0xb8)");
  Check(RKG_VID_JOB_IRQ_EN == 0x01000062u && (RKG_VID_JOB_IRQ_EN & 0x00000010u) == 0u &&
        (RKG_VID_JOB_IRQ_EN & 0x01000062u) == 0x01000062u && RKG_VID_JOB_STATUS_CLR == 0u &&
        RKG_VID_JOB_CACHE_SIZE == 0x00000013u && RKG_VID_JOB_CACHE_CLEAR == 1u && RKG_VID_JOB_START_VAL == 1u,
        "0x02c <- 0x01000062 (bit1 clock gating, bit5 hardware timeout, bit6 buffer empty, bit24 pixel range "
        "detection as MPP and mainline set them; bit4 clear: interrupts not masked), 0x380 <- 0 (clear the status "
        "left by the previous job: it is a status register with no enable bit), cache size 0x13, clear cache 1, "
        "start bit 1");

  // 2. 页目录的编码用开发板实测的那一对数：影子目录 0x44BF1D000 → 写 0x4BF1D401、读回 0x4BF1D400
  Dte = RkgVidMmuEnt(0x44BF1D000ull, RKG_VID_MMU_ENT_VALID);
  Check(Dte == 0x4BF1D401u && (Dte & RKG_VID_MMU_DTE_RD_MASK) == 0x4BF1D400u,
        "the board's shadow directory 0x44bf1d000 encodes to 0x4bf1d401 and the read-back mask drops only bit0..bit3 "
        "(the board reads back 0x4bf1d400)");

  // 3. 真实读数：产品号 0x53813F05 的高位是型号；两组 IOMMU 空闲时 STATUS 0x18（bit3 空闲、bit4 重放缓冲为空，
  //    分页没打开、没有未处理的页错误）；AUTO_GATING 0x80000003 的 bit31 已经置起
  Check((0x53813F05u >> 16) == 0x5381u, "product id 0x53813f05 -> model 0x5381 in [31:16] (the board's reading)");
  RkgVidMmuFault(0u, 0x00000018u, 0u, &F);
  Check(F.Kind == 0u && F.Write == 0u && F.Iova == 0u && F.Clear == 0u,
        "idle groups (STATUS 0x18) decode to no fault at all: paging closed, no page fault pending (board reading)");
  Check((0x80000003u & RKG_VID_MMU_GATE_B31) != 0u && RKG_VID_MMU_GATE_B31 == 0x80000000u,
        "AUTO_GATING reads 0x80000003 on the board: bit31 is already set, so opening paging leaves it alone");
  Check((RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT | RKG_VID_MMU_ST_STALL) == 0x00000007u &&
        (0x00000018u & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT | RKG_VID_MMU_ST_STALL)) == 0u,
        "STATUS 0x18 has none of the three low bits: bit3 is IDLE and bit4 is the empty replay buffer");

  // 4. 两家厂商驱动在同一状态的读数：厂商 MPP 的位与主线 vdpu381 的位（同一地址 0x380）
  Check(RKG_VID_JOB_ST_DONE == 0x4u && RKG_VID_JOB_ST_BUS == 0x8u && RKG_VID_JOB_ST_ERROR == 0x10u &&
        RKG_VID_JOB_ST_TIMEOUT == 0x20u && RKG_VID_JOB_ST_BUFEMPTY == 0x40u && RKG_VID_JOB_ST_COLMVERR == 0x80u &&
        RKG_VID_JOB_ST_CABACEND == 0x100u && RKG_VID_JOB_ST_SOFTRDY == 0x200u,
        "the vendor 6.1 MPP bit table of 0x380 (bit2 ready .. bit9 soft-reset ready) is the one this driver uses");
  Check((0x000000F0u & (RKG_VID_JOB_ST_BUS | RKG_VID_JOB_ST_ERROR | RKG_VID_JOB_ST_TIMEOUT | RKG_VID_JOB_ST_COLMVERR)) ==
        (RKG_VID_JOB_ST_ERROR | RKG_VID_JOB_ST_TIMEOUT | RKG_VID_JOB_ST_COLMVERR),
        "the vendor's error mask bits 4..7 map onto our error/timeout/colmv bits: bit6 (buffer empty) is not an "
        "error, the other three are");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x1000u, 0u, NULL) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobVdec0, 0x2000u, 0u, NULL) == RKG_VID_JOB_FAIL,
        "the older rk3399 layout (register 0x004, ready at bit12, bus/error/timeout at bit13..bit15) is never "
        "taken as a completion: without bit2 the interrupt ends the job as a failure");

  // 5. 启动序列：8 笔固定 + 3 条用户条目 + 屏障 + 启动位 = 13 笔。两组 DTE_ADDR 与命令 4 不在这张表里：
  //    它们要在停顿中写、要读回核对，由 RkgVidMmuSwitchRun 在这张表之前执行（VID-MMU-RKMMU 一节核对）
  memset(&Priv, 0, sizeof(Priv));
  memset(Ent, 0, sizeof(Ent));
  Ent[0].Reg = 0x020u;  Ent[0].Flags = 0u;  Ent[0].Value = 0x00000100u;   /* 真实写表：解码参数 */
  Ent[1].Reg = 0x200u;  Ent[1].Flags = 1u;  Ent[1].Value = 0x004BF000u;   /* 真实写表：RLC 基址（IOVA） */
  Ent[2].Reg = 0x400u;  Ent[2].Flags = 0u;  Ent[2].Value = 0x00000000u;   /* 真实写表：统计组 */
  N = RkgVidJobSteps(&RkgVidJobVdec0, 3u);
  Check(N == 13u && RkgVidJobSteps(&RkgVidJobVdec0, 0u) == 10u && RkgVidJobSteps(&RkgVidJobVdec0, RKG_VID_SUB_MAX_ENTRIES) == 394u &&
        RkgVidJobSteps(&RkgVidJobVdec0, 164u) == 174u,
        "step count = 8 fixed + entries + barrier + start: 13 for three entries, 10 for an empty table, 394 at the "
        "384-entry ceiling, 174 for the board's 164-entry job (178 before the switch moved out)");

  Check(RkgVidJobStep(&RkgVidJobVdec0, 0u, Ent, 3u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x12Cu && St.Val == 0x01000062u,
        "step 1 writes 0x02c <- 0x01000062 (the directory switch is no longer part of this table)");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 1u, Ent, 3u, &St) == 1u && St.Off == 0x480u && St.Val == 0u,
        "step 2 writes 0x380 <- 0 (clear the status left by the previous job)");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 2u, Ent, 3u, &St) == 1u && St.Off == 0x61Cu && St.Val == 0x13u &&
        RkgVidJobStep(&RkgVidJobVdec0, 3u, Ent, 3u, &St) == 1u && St.Off == 0x65Cu && St.Val == 0x13u &&
        RkgVidJobStep(&RkgVidJobVdec0, 4u, Ent, 3u, &St) == 1u && St.Off == 0x69Cu && St.Val == 0x13u,
        "steps 3 to 5 write the cache size 0x13 into 0x51c, 0x55c and 0x59c (windows 0x61c, 0x65c, 0x69c)");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 5u, Ent, 3u, &St) == 1u && St.Off == 0x610u && St.Val == 1u &&
        RkgVidJobStep(&RkgVidJobVdec0, 6u, Ent, 3u, &St) == 1u && St.Off == 0x650u && St.Val == 1u &&
        RkgVidJobStep(&RkgVidJobVdec0, 7u, Ent, 3u, &St) == 1u && St.Off == 0x690u && St.Val == 1u,
        "steps 6 to 8 write 1 into the clear-cache registers 0x510, 0x550 and 0x590");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 8u, Ent, 3u, &St) == 1u && St.Off == 0x120u && St.Val == 0x00000100u &&
        RkgVidJobStep(&RkgVidJobVdec0, 9u, Ent, 3u, &St) == 1u && St.Off == 0x300u && St.Val == 0x004BF000u &&
        RkgVidJobStep(&RkgVidJobVdec0, 10u, Ent, 3u, &St) == 1u && St.Off == 0x500u && St.Val == 0u,
        "steps 9 to 11 write the user entries in order, each at register number + 0x100 (0x020 -> 0x120, "
        "0x200 -> 0x300, 0x400 -> 0x500)");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 11u, Ent, 3u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_BARRIER,
        "step 12 is the memory barrier, right after the last user entry");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 12u, Ent, 3u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE && St.Off == 0x128u &&
        St.Val == 1u,
        "step 13 is the start bit, 0x028 <- 1, and it is the last step");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 13u, Ent, 3u, &St) == 0u && RkgVidJobStep(&RkgVidJobVdec0, 99u, Ent, 3u, &St) == 0u,
        "one past the end and far past it: no step, so the writer cannot walk past the start bit");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 12u, Ent, 3u, NULL) == 1u, "no out parameter: the same plan");

  // 6. 整条走一遍：启动位只出现一次、是最后一笔、它前面一笔是屏障；每笔的窗口偏移都在 function 段里，
  //    一笔都不落在 IOMMU 段（0x700～0x77F：那一段只由切换页目录的执行器写）
  Start = 0xFFFFFFFFu;
  Barrier = 0xFFFFFFFFu;
  Writes = 0u;
  for (I = 0u; I < N; I++) {
    Check(RkgVidJobStep(&RkgVidJobVdec0, I, Ent, 3u, &St) == 1u, "every step below the count exists");
    if (St.Kind == RKG_VID_JOB_ST_BARRIER) {
      Barrier = I;
      continue;
    }
    Writes++;
    Check(St.Off >= 0x100u && St.Off < 0x700u, "every write lands inside the function window, none in the IOMMU window");
    if (St.Off == 0x128u) {
      Start = I;                                     /* 启动位：整个序列里只允许出现一次 */
    }
  }
  Check(Writes == 12u && Start == 12u && Barrier == 11u && (Start - Barrier) == 1u,
        "one barrier, then the start bit: 12 writes plus one barrier, the start bit is the last write and the "
        "barrier is immediately before it");
  Check(RkgVidJobStep(&RkgVidJobVdec0, 8u, Ent, 0u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_BARRIER &&
        RkgVidJobStep(&RkgVidJobVdec0, 9u, Ent, 0u, &St) == 1u && St.Off == 0x128u,
        "an empty write table still writes 0x02c, 0x380, the six cache registers, the barrier and the start bit");

  // 7. 状态判定：完成、错误位、超时、页错误各一例（读数是 docs\video\engine\jobs\testing.md 的表）
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000006u, 0u, &Jd) == RKG_VID_JOB_DONE && Jd.Watched == 0x00000006u &&
        Jd.FailBits == 0u && Jd.DoneAlso == 1u,
        "0x380 = 0x00000006 (bit1 raw interrupt, bit2 ready) -> done: report DMA_COMPLETED and start the next job");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x0000000Eu, 0u, &Jd) == RKG_VID_JOB_FAIL && Jd.FailBits == RKG_VID_JOB_ST_BUS,
        "0x380 = 0x0000000e (bit3 bus error with bit2) -> fail: bits 0x8");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000016u, 0u, &Jd) == RKG_VID_JOB_FAIL && Jd.FailBits == RKG_VID_JOB_ST_ERROR,
        "0x380 = 0x00000016 (bit4 error with bit2) -> fail: bits 0x10");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000026u, 0u, &Jd) == RKG_VID_JOB_TIMEOUT && Jd.FailBits == RKG_VID_JOB_ST_TIMEOUT,
        "0x380 = 0x00000026 (bit5 hardware timeout with bit2) -> timeout, judged apart from the error bits");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000006u, RKG_VID_MMU_INT_PAGE, &Jd) == RKG_VID_JOB_FAULT && Jd.DoneAlso == 1u,
        "0x380 = 0x00000006 with group 0 INT_STATUS = 1 -> page fault wins over the completion (the unit already read "
        "an address it must not read); the ready bit is still reported through DoneAlso");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000006u, RKG_VID_MMU_INT_BUS, &Jd) == RKG_VID_JOB_FAULT,
        "a bus read error from the IOMMU is the same verdict: the engine has to be reset");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000026u, RKG_VID_MMU_INT_PAGE, &Jd) == RKG_VID_JOB_FAULT,
        "page fault and hardware timeout at the same time: the fault wins, the timeout is not reported apart");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0u, RKG_VID_MMU_INT_PAGE, &Jd) == RKG_VID_JOB_FAULT && Jd.DoneAlso == 0u,
        "0x380 = 0 (no status bit at all) with group 0 INT_STATUS = 1 -> page fault: the IOMMU can report a fault "
        "without the decoder core raising any watching bit, and the job must still be marked for a reset");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000002u, RKG_VID_MMU_INT_BUS, &Jd) == RKG_VID_JOB_FAULT,
        "0x380 = 0x00000002 (only the raw interrupt bit) with INT_STATUS = 2 -> page fault, not \"none\"");
  Check(RKG_VID_JOB_MMU_FAULT == 0x00000003u, "only the two fault bits of INT_STATUS take part (page fault, bus)");

  // 8. 不在错误掩码里的状态位：缓冲空与 CABAC 结束随就绪位置起时是完成；没有就绪位的中断一律结束作业、判失败
  //    （主线 vdpu381_irq_handler 与厂商 rkvdec2_isr 都不在中断之后继续等）
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000046u, 0u, &Jd) == RKG_VID_JOB_DONE && Jd.Watched == 0x00000046u,
        "0x380 = 0x00000046 (bit6 buffer empty with bit2) -> done: buffer empty is not in the error mask");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000107u, 0u, &Jd) == RKG_VID_JOB_DONE && Jd.FailBits == 0u,
        "[board] 0x380 = 0x00000107 (the board's normal completion: both interrupt bits, ready and CABAC end) -> done");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000100u, 0u, &Jd) == RKG_VID_JOB_FAIL && Jd.FailBits == 0u &&
        Jd.DoneAlso == 0u,
        "0x380 = 0x00000100 (bit8 CABAC end alone, no ready bit) -> fail: an interrupt without bit2 ends the job");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000200u, 0u, &Jd) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobVdec0, 0x00000003u, 0u, &Jd) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobVdec0, 0x00000043u, 0u, &Jd) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobVdec0, 0u, 0u, &Jd) == RKG_VID_JOB_NONE,
        "soft-reset ready alone, the two interrupt bits alone, or buffer empty without ready -> fail; only "
        "0x380 = 0 (the board's idle reading) gives no verdict");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x0000003Eu, 0u, &Jd) == RKG_VID_JOB_TIMEOUT && Jd.FailBits == 0x00000038u,
        "bus, error and timeout together (0x380 = 0x3e with bit1) -> timeout is the verdict (bit5 is judged before "
        "the other error bits), the reported bits are 0x38");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x000000F0u, 0u, &Jd) == RKG_VID_JOB_TIMEOUT && Jd.FailBits == 0x000000B0u,
        "the vendor's error mask 0xf0 alone (bit4..bit7, no ready bit) -> timeout is the verdict here, and the "
        "reported bits are the error, timeout and colmv ones (buffer empty is not an error)");
  Check(RkgVidJobJudge(&RkgVidJobVdec0, 0x00000006u, 0u, NULL) == RKG_VID_JOB_DONE, "no out parameter: the same verdict");
  Check(RkgVidJobVerdictName(RKG_VID_JOB_DONE) != NULL && RkgVidJobVerdictName(RKG_VID_JOB_FAULT) != NULL &&
        RkgVidJobVerdictName(RKG_VID_JOB_VERDICT_COUNT) != NULL &&
        strcmp(RkgVidJobVerdictName(RKG_VID_JOB_NONE), "none") == 0,
        "each verdict has a name; an unknown number does not read past the table");
  // 完成行写不写：前 64 个各写一行；之后只有上一个完成判为失败、超时或页错误时写。开发板读数：GPU 设备启动后第 572 个
  //   作业失败，第 573 个作业的完成行要在
  Check(RkgVidJobDoneLogs(1u, 64u, RKG_VID_JOB_NONE) == 1u && RkgVidJobDoneLogs(64u, 64u, RKG_VID_JOB_DONE) == 1u,
        "the first 64 completions each write a done line");
  Check(RkgVidJobDoneLogs(65u, 64u, RKG_VID_JOB_DONE) == 0u && RkgVidJobDoneLogs(573u, 64u, RKG_VID_JOB_NONE) == 0u,
        "past the limit a completion after a normal one writes no done line");
  Check(RkgVidJobDoneLogs(573u, 64u, RKG_VID_JOB_FAIL) == 1u && RkgVidJobDoneLogs(573u, 64u, RKG_VID_JOB_TIMEOUT) == 1u &&
        RkgVidJobDoneLogs(573u, 64u, RKG_VID_JOB_FAULT) == 1u,
        "past the limit the completion right after a failed, timed-out or faulted job still writes its done line");
  Check(RkgVidJobDoneLogs(573u, 64u, RKG_VID_JOB_VERDICT_COUNT) == 0u,
        "an unknown previous verdict is not a failure");

  // 8b. 解码核的出错状态字 0x384～0x39C（reg225～reg231）的拆分。位定义取 MPP vdpu34x_com.h；开发板上还没有
  //     读过这七个字，按全 0（正常完成）、全 1（视频不在运行、没有读）与每个字段的边界各输入一遍
  {
    static const uint32_t Zero[RKG_VID_JOB_ERRINFO_WORDS] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u };
    static const uint32_t Ones[RKG_VID_JOB_ERRINFO_WORDS] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                                              0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
    // 一帧 320x240 在第 4 片里出错的样子：reg225 两位都置、解析状态 0x123、出错宏块 (5, 11)、解过 4 片、出错 75 个宏块
    static const uint32_t Err4[RKG_VID_JOB_ERRINFO_WORDS] = { 0x00000003u, 0x00000123u, 0u, 0x000B0005u, 0u, 4u, 75u };
    // 字段之外的位置起时不进字段：reg226 的 [31:28]、reg227 的 [31:4]、reg228 的 [15:12] 与 [31:28]、reg230 的 [31:25]
    static const uint32_t High[RKG_VID_JOB_ERRINFO_WORDS] = { 0xFFFFFFFCu, 0xF0000001u, 0xFFFFFFF0u, 0xF000F000u,
                                                              0x12345678u, 0xFE000002u, 0u };
    RKG_VID_DEC_ERR De;

    Check(RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO == 0x484u &&
          RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO + 4u * (RKG_VID_JOB_ERRINFO_WORDS - 1u) == 0x49Cu,
          "the seven status words are function-segment 0x384..0x39C, window 0x484..0x49C (the status word 0x380 is window "
          "0x480)");
    RkgVidDecErrDecode(Zero, &De);
    Check(De.FrameError == 0u && De.StrmdDetect == 0u && De.StrmdStatus == 0u && De.ColmvRefIdx == 0u &&
          De.ErrMbX == 0u && De.ErrMbY == 0u && De.SliceCount == 0u && De.ErrMbCount == 0u && De.Raw[6] == 0u,
          "all zero (a normal completion): every field is 0");
    RkgVidDecErrDecode(Ones, &De);
    Check(De.FrameError == 1u && De.StrmdDetect == 1u && De.StrmdStatus == 0x0FFFFFFFu && De.ColmvRefIdx == 0xFu &&
          De.ErrMbX == 0xFFFu && De.ErrMbY == 0xFFFu && De.SliceCount == 0x01FFFFFFu && De.ErrMbCount == 0xFFFFFFFFu &&
          De.Raw[0] == 0xFFFFFFFFu && De.Raw[6] == 0xFFFFFFFFu,
          "all ones (the words were not read): each field is its full width, the raw words stay 0xFFFFFFFF");
    RkgVidDecErrDecode(Err4, &De);
    Check(De.FrameError == 1u && De.StrmdDetect == 1u && De.StrmdStatus == 0x123u && De.ColmvRefIdx == 0u &&
          De.ErrMbX == 5u && De.ErrMbY == 11u && De.SliceCount == 4u && De.ErrMbCount == 75u && De.Raw[3] == 0x000B0005u,
          "an error in the fourth slice: column 5 row 11 from reg228 [11:0] and [27:16], 4 slices, 75 error macroblocks");
    RkgVidDecErrDecode(High, &De);
    Check(De.FrameError == 0u && De.StrmdDetect == 0u && De.StrmdStatus == 1u && De.ColmvRefIdx == 0u &&
          De.ErrMbX == 0u && De.ErrMbY == 0u && De.SliceCount == 2u && De.Raw[4] == 0x12345678u,
          "bits outside each field are not folded in: reg225 [31:2], reg226 [31:28], reg227 [31:4], reg228 [15:12] and "
          "[31:28], reg230 [31:25]; reg229 (SAO, unused by H.264) is kept raw");
  }

  // 9. 启动前的五道判定：视频没在运行、标为失效 ⇒ 一笔寄存器都不写；其余三道各一例
  Check(RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_OK,
        "video running and not broken, nothing blocked, a job at the head, a shadow directory -> start");
  Check(RkgVidJobStartCheck(0u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_NOTRUNNING,
        "video not running -> not started: no video register is written while the unit may be powered off");
  Check(RkgVidJobStartCheck(0u, 0u, 0u, 0u, 0ull) == RKG_VID_JOB_GO_NOTRUNNING,
        "\"not running\" is judged first, even with no job and no directory: the order of the checks is fixed");
  Check(RkgVidJobStartCheck(1u, 1u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BROKEN,
        "the unit is marked broken (a failed reset or adapter reset) -> not started, and the reason line says so instead of "
        "\"video not running\" (a different thing to look for on the board)");
  Check(RkgVidJobStartCheck(1u, 0u, 1u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BLOCKED,
        "a failed job is waiting for the engine reset -> nothing new is started");
  Check(RkgVidJobStartCheck(1u, 0u, 0u, 0u, 0x44BF1D000ull) == RKG_VID_JOB_GO_IDLE,
        "empty queue -> nothing to start");
  Check(RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0ull) == RKG_VID_JOB_GO_NODIR,
        "the process has no shadow directory (VidShadPa = 0) -> refused: writing 0 opens paging at physical 0");
  Check(RKG_VID_JOB_GO_TOTAL == 6u && RkgVidJobGoName(RKG_VID_JOB_GO_NODIR, 0u) != NULL &&
        strcmp(RkgVidJobGoName(RKG_VID_JOB_GO_OK, 0u), "ok") == 0 &&
        RkgVidJobGoName(RKG_VID_JOB_GO_TOTAL, 0u) != NULL &&
        strcmp(RkgVidJobGoName(RKG_VID_JOB_GO_BROKEN, 0u), RkgVidJobGoName(RKG_VID_JOB_GO_NOTRUNNING, 0u)) != 0,
        "five refusal reasons plus ok; each has a name, broken and not-running read differently, and an unknown number does "
        "not read past the table");
  Check(strstr(RkgVidJobGoName(RKG_VID_JOB_GO_NODIR, 0u), "DTE_ADDR") != NULL &&
        strstr(RkgVidJobGoName(RKG_VID_JOB_GO_NODIR, 1u), "PTA (0x38C)") != NULL,
        "the no-directory reason names the register of each engine: DTE_ADDR for vdec0, PTA (0x38C) for AV1");

  // 10. 清队列与"正在写寄存器的那一次启动"：没有启动、启动属于别的进程、启动在本次范围里三种。
  //     开发板实测：进程 0x26E0 销毁时，进程 0x2678 的作业 32 正在写寄存器（"job 32 start: pid 0000000000002678"，
  //     随后 "pg destroy_process ... pid 00000000000026E0"）——这一例必须是"不等"
  Check(RKG_VID_PURGE_GO != RKG_VID_PURGE_OTHER && RKG_VID_PURGE_OTHER != RKG_VID_PURGE_WAIT &&
        RKG_VID_PURGE_GO != RKG_VID_PURGE_WAIT, "the three purge-vs-start answers are distinct");
  Check(RkgVidPurgeStartPlan(1u, 0u, 0x2678u, 0x26E0u) == RKG_VID_PURGE_OTHER,
        "board case: pid 0x26e0 is destroyed while job 32 of pid 0x2678 writes its registers -> not waited for and the "
        "queue is not marked for a reset (that job is not freed and its DTE_ADDR is its own directory)");
  Check(RkgVidPurgeStartPlan(1u, 0u, 0x2678u, 0x2678u) == RKG_VID_PURGE_WAIT,
        "the start belongs to the destroyed process (pid 0x2678 both) -> wait until it ends: its job is freed by this "
        "purge and it is writing that process' shadow directory into DTE_ADDR");
  Check(RkgVidPurgeStartPlan(0u, 0u, 0x2678u, 0x26E0u) == RKG_VID_PURGE_GO &&
        RkgVidPurgeStartPlan(0u, 0u, 0x2678u, 0x2678u) == RKG_VID_PURGE_GO &&
        RkgVidPurgeStartPlan(0u, 1u, 0x2678u, 0u) == RKG_VID_PURGE_GO,
        "no start in progress (count 0) -> purge at once, whatever the last start's pid says (it is stale then)");
  Check(RkgVidPurgeStartPlan(1u, 1u, 0x2678u, 0u) == RKG_VID_PURGE_WAIT &&
        RkgVidPurgeStartPlan(1u, 1u, 0x2678u, 0x2678u) == RKG_VID_PURGE_WAIT,
        "a whole-queue purge (power off, power on, engine reset) always waits: the job being started is in its scope");
  Check(RkgVidPurgeStartPlan(2u, 0u, 0x2678u, 0x26E0u) == RKG_VID_PURGE_WAIT,
        "a start count of 2 (not expected) cannot tell whose job is read -> the safe answer, wait");
  // 归属键改为进程 VM 的 RKG_VM.Seq（宿主上两个进程号不同的进程，VM 序号也不同，上面的板上一例照样成立）。同一台
  //   虚拟机的两个来宾进程共用 vmmem 的进程号（gpu-paravirtualization.md:119-125），VM 序号不同：来宾 A（序号 11）
  //   销毁时来宾 B（序号 12）的启动不等，B 的作业不在清除范围里；A 自己的作业在
  Check(RkgVidPurgeStartPlan(1u, 0u, 12u, 11u) == RKG_VID_PURGE_OTHER,
        "two guests share the vmmem pid: guest A (vm seq 11) is destroyed while a job of guest B (vm seq 12) starts -> not waited for");
  Check(RkgVidJobInPurge(0u, 12u, 11u) == 0u && RkgVidJobInPurge(0u, 11u, 11u) == 1u,
        "purging guest A (vm seq 11) drops A's job and keeps guest B's job (vm seq 12), although both carry the same pid");
  Check(RkgVidJobInPurge(1u, 12u, 0u) == 1u && RkgVidJobInPurge(1u, 0u, 0u) == 1u && RkgVidJobInPurge(0u, 0u, 11u) == 0u,
        "a whole-queue purge takes every job; a job of no process (key 0) is only taken by a whole-queue purge");

  // 11. 失败作业补写写表的行文：每行 8 笔、步号从 1 起、写法与启动时的次序相同。输入是开发板实测作业 32 的 164 条
  //     写表，期望文字取自同一作业的逐笔行（step 1～8 是固定笔，9～172 是写表，173 屏障，174 启动位）
  {
    RKG_VID_SUB_PRIV Big;
    char             Buf[RKG_VID_JOB_DUMP_LINE_MAX];
    char             Small[64];
    uint32_t         Cnt = (uint32_t)(sizeof(k_vidJob32Table) / sizeof(k_vidJob32Table[0]));
    uint32_t         Next = 0u;
    uint32_t         Len;
    uint32_t         Max = 0u;
    uint32_t         Bad = 0u;
    uint32_t         L;

    memset(&Big, 0, sizeof(Big));
    for (I = 0u; I < Cnt; I++) {
      Big.Entry[I].Reg = k_vidJob32Table[I].Reg;
      Big.Entry[I].Flags = 0u;
      Big.Entry[I].Value = k_vidJob32Table[I].Value;
    }
    Check(Cnt == 164u && RkgVidJobSteps(&RkgVidJobVdec0, Cnt) == 174u && RkgVidJobDumpLines(&RkgVidJobVdec0, Cnt) == 22u &&
          RkgVidJobDumpLines(&RkgVidJobVdec0, 0u) == 2u && RkgVidJobDumpLines(&RkgVidJobVdec0, 3u) == 2u &&
          RkgVidJobDumpLines(&RkgVidJobVdec0, RKG_VID_SUB_MAX_ENTRIES) == 50u && RKG_VID_JOB_DUMP_PER_LINE == 8u,
          "line counts: the board's 164-entry job (174 steps) is 22 lines, an empty table (10 steps) 2, three entries "
          "(13 steps) 2, the 384-entry ceiling (394 steps) 50");
    Len = RkgVidJobDumpLine(&RkgVidJobVdec0, 0u, Big.Entry, Cnt, Buf, (uint32_t)sizeof(Buf));
    Check(Len != 0u && Len == (uint32_t)strlen(Buf) &&
          strcmp(Buf, "steps 1-8/174: [0x12c] <- 0x01000062, [0x480] <- 0x00000000, [0x61c] <- 0x00000013, "
                      "[0x65c] <- 0x00000013, [0x69c] <- 0x00000013, [0x610] <- 0x00000001, [0x650] <- 0x00000001, "
                      "[0x690] <- 0x00000001") == 0,
          "line 1 of job 32: the eight fixed writes at the same offsets as the board's \"step 1/174\" .. "
          "\"step 8/174\" lines; 0x02c now carries 0x01000062");
    Len = RkgVidJobDumpLine(&RkgVidJobVdec0, 1u, Big.Entry, Cnt, Buf, (uint32_t)sizeof(Buf));
    Check(Len != 0u &&
          strcmp(Buf, "steps 9-16/174: [0x120] <- 0x00000000, [0x124] <- 0x00000001, [0x130] <- 0x00000182, "
                      "[0x134] <- 0x00048201, [0x138] <- 0x00000000, [0x13c] <- 0x00000000, [0x140] <- 0x00000190, "
                      "[0x144] <- 0x00003fff") == 0,
          "line 2 of job 32: the first eight write-table entries as the board logged them (\"step 9/174: [0x120] <- "
          "0x00000000\" .. \"step 16/174: [0x144] <- 0x00003fff\")");
    Len = RkgVidJobDumpLine(&RkgVidJobVdec0, 21u, Big.Entry, Cnt, Buf, (uint32_t)sizeof(Buf));
    Check(Len != 0u &&
          strcmp(Buf, "steps 169-174/174: [0x548] <- 0x00000000, [0x54c] <- 0x00000000, [0x550] <- 0x00000000, "
                      "[0x554] <- 0x00000000, barrier, [0x128] <- 0x00000001") == 0,
          "the last line of job 32 holds six steps: the last four entries, the barrier and the start bit 0x028 <- 1 "
          "(board: \"step 173/174: memory barrier\", \"step 174/174: [0x128] <- 0x00000001\")");
    Check(RkgVidJobDumpLine(&RkgVidJobVdec0, 22u, Big.Entry, Cnt, Buf, (uint32_t)sizeof(Buf)) == 0u && Buf[0] == '\0' &&
          RkgVidJobDumpLine(&RkgVidJobVdec0, 0xFFFFFFFFu, Big.Entry, Cnt, Buf, (uint32_t)sizeof(Buf)) == 0u && Buf[0] == '\0',
          "one past the last line and line 0xffffffff: nothing (and no overflow of the step number)");
    for (L = 0u; L < RkgVidJobDumpLines(&RkgVidJobVdec0, Cnt); L++) {
      Len = RkgVidJobDumpLine(&RkgVidJobVdec0, L, Big.Entry, Cnt, Buf, (uint32_t)sizeof(Buf));
      if (Len > Max) {
        Max = Len;
      }
      if (Len == 0u || VidJobDumpParse(Buf, Big.Entry, Cnt, &Next) == 0 || strstr(Buf, " done (") != NULL ||
          strstr(Buf, " failed (") != NULL || strstr(Buf, " start: pid ") != NULL || strstr(Buf, " timed out") != NULL) {
        Bad++;
      }
    }
    Check(Bad == 0u && Next == 174u,
          "the 22 lines parse back into the 174 steps of RkgVidJobStep in order, each line's \"steps a-b/174\" follows the "
          "previous one, and no line carries the probe's done / failed / start / timed-out markers");
    Check(Max < RKG_VID_JOB_DUMP_LINE_MAX && Max + 17u + 21u + 1u < 512u,
          "the longest line of job 32 fits the buffer, and with the time prefix and \"vdec: job <fence> \" it fits the "
          "512-byte log line");

    // 宽度的上限：384 条、每条寄存器号 0xFFFC（窗口偏移 0x100fc，5 位）、写值 0xFFFFFFFF。校验不放过这样的写表，
    //   这里只核对行文放得下、不截断
    for (I = 0u; I < RKG_VID_SUB_MAX_ENTRIES; I++) {
      Big.Entry[I].Reg = 0xFFFCu;
      Big.Entry[I].Value = 0xFFFFFFFFu;
    }
    Max = 0u;
    Bad = 0u;
    Next = 0u;
    for (L = 0u; L < RkgVidJobDumpLines(&RkgVidJobVdec0, RKG_VID_SUB_MAX_ENTRIES); L++) {
      Len = RkgVidJobDumpLine(&RkgVidJobVdec0, L, Big.Entry, RKG_VID_SUB_MAX_ENTRIES, Buf, (uint32_t)sizeof(Buf));
      if (Len > Max) {
        Max = Len;
      }
      if (Len == 0u || VidJobDumpParse(Buf, Big.Entry, RKG_VID_SUB_MAX_ENTRIES, &Next) == 0) {
        Bad++;
      }
    }
    Check(Bad == 0u && Next == 394u && Max < RKG_VID_JOB_DUMP_LINE_MAX,
          "the widest table (384 entries at window offset 0x100fc, value 0xffffffff) still prints all 394 steps in 50 "
          "lines, none truncated");
    Check(RkgVidJobDumpLine(&RkgVidJobVdec0, 1u, Big.Entry, RKG_VID_SUB_MAX_ENTRIES, Small, (uint32_t)sizeof(Small)) == 0u &&
          Small[0] == '\0' && RkgVidJobDumpLine(&RkgVidJobVdec0, 0u, Big.Entry, 0u, NULL, 64u) == 0u &&
          RkgVidJobDumpLine(&RkgVidJobVdec0, 0u, Big.Entry, 0u, Small, 0u) == 0u,
          "a buffer that is too small gives an empty string instead of a cut line; no buffer or a zero size gives nothing");

    // 空写表与三条的小表（第 5 段那一张）：只有固定笔、屏障与启动位
    Check(RkgVidJobDumpLine(&RkgVidJobVdec0, 1u, Ent, 0u, Buf, (uint32_t)sizeof(Buf)) != 0u &&
          strcmp(Buf, "steps 9-10/10: barrier, [0x128] <- 0x00000001") == 0,
          "an empty write table: the second line is the barrier and the start bit");
    Check(RkgVidJobDumpLine(&RkgVidJobVdec0, 1u, Ent, 3u, Buf, (uint32_t)sizeof(Buf)) != 0u &&
          strcmp(Buf, "steps 9-13/13: [0x120] <- 0x00000100, [0x300] <- 0x004bf000, [0x500] <- 0x00000000, barrier, "
                      "[0x128] <- 0x00000001") == 0,
          "three entries: register number + 0x100 in lower-case hex without padding, the value padded to 8 digits");
  }

  // 12. 作业队列按引擎（VID-ENG-JOB）：提交入队、完成上报、抢占应答、校验拒绝、DPC 分流与清队列都由同一组
  //     换算定引擎号。真实输入：开发板上视频上下文的节点序 1（vdec0）与 2（AV1）、单元号 1（VDPU381）与
  //     2（VDPU981）、引擎号 0 与 1；边界逐值：节点 0（3D）、3～5、0xFFFFFFFF，引擎 2、3、0xFFFFFFFF，
  //     单元 0、3、0xFFFFFFFF。引擎 2 是编码核 0（单元 3），它的节点序由节点表定（1、2 或 3）。
  Check(RKG_VID_ENGINE_COUNT >= 3u && RKG_VID_ENGINE_VDEC0 == 0u && RKG_VID_ENGINE_AV1 == 1u &&
        RKG_VID_ENGINE_VENC0 == 2u &&
        RKG_VID_NODE_3D == 0u && RKG_VID_NODE_DECODE == 1u && RKG_VID_NODE_AV1 == 2u &&
        RKG_VID_SUB_UNIT_VDPU381 == 1u && RKG_VID_SUB_UNIT_VDPU981 == 2u && RKG_VID_SUB_UNIT_VEPU580 == 3u,
        "%u engines (0 = vdec0 / unit 1, 1 = AV1 / unit 2, 2 = the encoder / unit 3; the rest are the second decode "
        "core and the units without a description yet), node 0 is the 3D node", RKG_VID_ENGINE_COUNT);

  // 提交入队：上下文的节点序选队列（RkgVidSubmit 的 RkgVidJobEngineOfNode）。节点 1、2 是建出来的两个视频节点
  Check(RkgVidJobEngineOfNode(&g_vidNodes, 0u) == RKG_VID_ENGINE_COUNT &&
        RkgVidJobEngineOfNode(&g_vidNodes, 1u) == RKG_VID_ENGINE_VDEC0 &&
        RkgVidJobEngineOfNode(&g_vidNodes, 2u) == RKG_VID_ENGINE_AV1 &&
        RkgVidJobEngineOfNode(&g_vidNodes, 3u) == RKG_VID_ENGINE_COUNT &&
        RkgVidJobEngineOfNode(&g_vidNodes, 4u) == RKG_VID_ENGINE_COUNT &&
        RkgVidJobEngineOfNode(&g_vidNodes, 5u) == RKG_VID_ENGINE_COUNT &&
        RkgVidJobEngineOfNode(&g_vidNodes, 0xFFFFFFFFu) == RKG_VID_ENGINE_COUNT,
        "submit routing: node ordinals 0..5 and 0xffffffff -> only 1 (vdec0 queue) and 2 (AV1 queue) have an engine; "
        "node 0 (3D) and out-of-range ordinals have none -> STATUS_INVALID_PARAMETER");

  // 完成上报与抢占应答：引擎号换算回节点序（第二引擎先换成主引擎再查：vdec1 回它的主引擎 vdec0 的节点 1）；
  //   每个引擎自己的 VidLastFence，不与节点 0 混用
  Check(RkgVidJobNodeOfEngine(&g_vidNodes, 0u) == RKG_VID_NODE_DECODE &&
        RkgVidJobNodeOfEngine(&g_vidNodes, 1u) == RKG_VID_NODE_AV1 &&
        RkgVidJobNodeOfEngine(&g_vidNodes, 2u) == RKG_VID_NODE_3D &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC1) == RKG_VID_NODE_DECODE &&
        RkgVidJobNodeOfEngine(&g_vidNodes, 0xFFFFFFFFu) == RKG_VID_NODE_3D,
        "completion and preemption reports: engines 0 and 1 -> node 1 and node 2, the encoder (no node in this "
        "table) and 0xffffffff -> node 0 (3D); vdec1 answers its master's node 1; "
        "each node has its own last reported fence");

  // 校验与拒绝日志：引擎号换算成写表必须带的单元号，单元号再换成拒绝行里的名字；单元号进入"只写第一次"的去重键。
  //   vdec1 回它的主引擎节点的单元号（与 vdec0 相同的子单元号 VDPU381）
  Check(RkgVidJobUnitOfEngine(&g_vidNodes, 0u) == RKG_VID_SUB_UNIT_VDPU381 &&
        RkgVidJobUnitOfEngine(&g_vidNodes, 1u) == RKG_VID_SUB_UNIT_VDPU981 &&
        RkgVidJobUnitOfEngine(&g_vidNodes, 2u) == 0u &&
        RkgVidJobUnitOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC1) == RKG_VID_SUB_UNIT_VDPU381 &&
        RkgVidJobUnitOfEngine(&g_vidNodes, 0xFFFFFFFFu) == 0u,
        "validation and refusal logs: engines 0 and 1 -> unit 1 (VDPU381) and unit 2 (VDPU981), the encoder and "
        "0xffffffff -> 0; vdec1 answers its master node's unit 1 (the same sub-unit as vdec0)");
  Check(strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VDPU381), "VDPU381") == 0 &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VDPU981), "VDPU981") == 0 &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU580), "VEPU580") == 0 &&
        strcmp(RkgVidJobUnitName(0u), "?") == 0 && strcmp(RkgVidJobUnitName(0xFFFFFFFFu), "?") == 0,
        "refusal line unit names: 1 VDPU381, 2 VDPU981, 3 VEPU580, 0 / 0xffffffff '?'");

  // 清队列：下电、上电与进程销毁对两个引擎各做一次；下标换算回节点序、再换算回下标逐笔一致，
  //     每个引擎各有一把锁、一条队列与一套计数
  Check(RkgVidJobEngineOfNode(&g_vidNodes, RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC0)) == RKG_VID_ENGINE_VDEC0 &&
        RkgVidJobEngineOfNode(&g_vidNodes, RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1)) == RKG_VID_ENGINE_AV1 &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_DECODE &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_NODE_AV1,
        "queue purge walks both engines: node <-> engine round trip is the identity on 0 and 1, "
        "each engine has its own lock, queue and counters");

  // DPC 分流：vdec0 的 0x380 与两组 INT_STATUS 只归引擎 0，判定走它的描述（RkgVidJobJudge）；启动步骤与完成
  //     判定就是并入按引擎之前在用的函数，逐笔不变（与 vdec0 dump 对照）
  Check(RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_DECODE) == RKG_VID_ENGINE_VDEC0 &&
        RkgVidJobJudge(&RkgVidJobVdec0, 0x00000006u, 0u, &Jd) == RKG_VID_JOB_DONE && Jd.DoneAlso == 1u &&
        RkgVidJobSteps(&RkgVidJobVdec0, 3u) == 13u && RkgVidJobStep(&RkgVidJobVdec0, 12u, Ent, 3u, &St) == 1u && St.Off == 0x128u,
        "DPC routing: vdec0 status bits belong to engine 0, whose judge and start steps are the unchanged "
        "per-engine functions (vdec0 fires exactly as before)");

  // 抢占应答：节点序先换算成引擎号，应答时再换算回节点序；节点 2 的抢占请求由 RkgVidPreempt 按这一换算交给 AV1 引擎
  Check(RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_AV1) == RKG_VID_ENGINE_AV1 &&
        RkgVidJobNodeOfEngine(&g_vidNodes, RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_AV1)) == RKG_VID_NODE_AV1 &&
        RkgVidJobUnitOfEngine(&g_vidNodes, RkgVidJobEngineOfNode(&g_vidNodes, RKG_VID_NODE_AV1)) == RKG_VID_SUB_UNIT_VDPU981,
        "preemption routing: node 2 resolves to engine 1 and back to node 2, whose unit is 2 (VDPU981); "
        "RkgVidPreempt hands the node 2 preemption request to engine 1");

  // 13. AV1 作业（引擎 1，VID-ENG-JOB 的 AV1 部分）：启动步骤逐笔、完成判定表、启动前的五道判定。
  //     真实输入：AV1 还没有在开发板上上过电，swreg1 按 0、0xFFFFFFFF 与任意非零值三类输入；地址表取
  //     RkgVidValidVdpu981Address 的 69 条（厂商地址表 65 条，含主线不用的左列缓冲 0x15C、0x174、0x184、0x1CC、0x1D4，
  //     另加 pp2、pp3 的四个输出基址），高半 = 低半 - 4。VSI 的 PTA 页取开发板实测的 4 GiB 以下地址（与 vdec0 的影子目录同一取法）。
  {
    RKG_VID_REG_ENTRY AEnt[3];
    RKG_VID_JOB_STEP  ASt;
    RKG_VID_JOB_JUDGE AJd;
    uint32_t          AN;
    uint32_t          AI;
    uint32_t          Bad;
    uint32_t          AStart;
    uint32_t          ABarrier;
    uint32_t          AWrites;

    memset(AEnt, 0, sizeof(AEnt));
    AEnt[0].Reg = 0x008u;  AEnt[0].Value = 0x00000000u;             /* 真实写表：序列与帧头标志 */
    AEnt[1].Reg = 0x104u;  AEnt[1].Flags = 1u; AEnt[1].Value = 0x004BF000u;  /* 真实写表：当前帧亮度地址 */
    AEnt[2].Reg = 0x628u;  AEnt[2].Value = 0xFFFFFFFFu;             /* 主线用到的最大号寄存器 */

    Check(RKG_VID_VALID_VDPU981_ADDRESS_COUNT == 69u && RKG_VID_AV1_JOB_FIXED == 70u &&
          RkgVidJobSteps(&RkgVidJobAv1, 0u) == 72u && RkgVidJobSteps(&RkgVidJobAv1, 3u) == 75u &&
          RkgVidJobSteps(&RkgVidJobAv1, RKG_VID_SUB_MAX_ENTRIES) == 456u,
          "AV1 step count = 70 fixed (swreg1 and 69 high halves) + entries + barrier + start: 72 for an empty "
          "table, 75 for three entries, 456 at the 384-entry ceiling");

    // 69 个高半由单元 2 的地址表生成：同一次序、每个低半减 4。期望值是厂商 trans_tbl_av1_vcd 的寄存器号减 1 再乘 4
    //   的字面值：左列缓冲 87、93、97、115、117 与 tile 缓冲 189～203、223～237、后处理器 338、340、347、349 都在内；
    //   其后是 pp2、pp3 输出基址的高半（MPP 的 swreg364、366、381、383）
    Bad = 0u;
    for (AI = 0u; AI < RKG_VID_VALID_VDPU981_ADDRESS_COUNT; AI++) {
      if (RkgVidJobStep(&RkgVidJobAv1, AI + 1u, AEnt, 3u, &ASt) == 0u || ASt.Kind != RKG_VID_JOB_ST_WRITE ||
          ASt.Off != (uint32_t)(RkgVidValidVdpu981Address[AI] - 4u) || ASt.Val != 0u) {
        Bad++;
      }
    }
    Check(Bad == 0u && RkgVidJobStep(&RkgVidJobAv1, 1u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x100u &&
          RkgVidJobStep(&RkgVidJobAv1, 12u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x158u &&
          RkgVidJobStep(&RkgVidJobAv1, 27u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x1D0u &&
          RkgVidJobStep(&RkgVidJobAv1, 44u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x2F4u &&
          RkgVidJobStep(&RkgVidJobAv1, 52u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x37Cu &&
          RkgVidJobStep(&RkgVidJobAv1, 60u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x514u &&
          RkgVidJobStep(&RkgVidJobAv1, 65u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x574u &&
          RkgVidJobStep(&RkgVidJobAv1, 66u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x5B0u &&
          RkgVidJobStep(&RkgVidJobAv1, 67u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x5B8u &&
          RkgVidJobStep(&RkgVidJobAv1, 68u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x5F4u &&
          RkgVidJobStep(&RkgVidJobAv1, 69u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x5FCu,
          "AV1 steps 2 to 70 write the 69 address high halves <- 0 in address-table order: 0x100 first, the left "
          "column 0x158 and 0x1d0, the tile buffers from 0x2f4 and 0x37c, the post-processor 0x514 and 0x574, then "
          "the pp2/pp3 outputs 0x5b0, 0x5b8, 0x5f4 and 0x5fc last");

    // 逐笔：swreg1 <- 0、69 笔高半 <- 0、用户条目、屏障、启动位
    Check(RkgVidJobStep(&RkgVidJobAv1, 0u, AEnt, 3u, &ASt) == 1u && ASt.Kind == RKG_VID_JOB_ST_WRITE &&
          ASt.Off == 0x004u && ASt.Val == 0u,
          "AV1 step 1 writes swreg1 <- 0 (clear the status left by the previous job)");
    Check(RkgVidJobStep(&RkgVidJobAv1, 70u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x008u && ASt.Val == 0u &&
          RkgVidJobStep(&RkgVidJobAv1, 71u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x104u && ASt.Val == 0x004BF000u &&
          RkgVidJobStep(&RkgVidJobAv1, 72u, AEnt, 3u, &ASt) == 1u && ASt.Off == 0x628u && ASt.Val == 0xFFFFFFFFu,
          "AV1 steps 71 to 73 write the user entries at their own offsets (no 0x100 prefix)");
    Check(RkgVidJobStep(&RkgVidJobAv1, 73u, AEnt, 3u, &ASt) == 1u && ASt.Kind == RKG_VID_JOB_ST_BARRIER,
          "AV1 step 74 is the memory barrier, right after the last user entry");
    Check(RkgVidJobStep(&RkgVidJobAv1, 74u, AEnt, 3u, &ASt) == 1u && ASt.Kind == RKG_VID_JOB_ST_WRITE &&
          ASt.Off == 0x004u && ASt.Val == RKG_VID_AV1_SW1_START,
          "AV1 step 75 is the start bit, swreg1 <- 1, and it is the last step");
    Check(RkgVidJobStep(&RkgVidJobAv1, 75u, AEnt, 3u, &ASt) == 0u && RkgVidJobStep(&RkgVidJobAv1, 99u, AEnt, 3u, &ASt) == 0u &&
          RkgVidJobStep(&RkgVidJobAv1, 74u, AEnt, 3u, NULL) == 1u,
          "one past the end and far past it: no step, so the writer cannot walk past the start bit; no out "
          "parameter gives the same plan");

    // 整条走一遍：启动位只出现一次、是最后一笔、它前面一笔是屏障
    AN = RkgVidJobSteps(&RkgVidJobAv1, 3u);
    AStart = 0xFFFFFFFFu;
    ABarrier = 0xFFFFFFFFu;
    AWrites = 0u;
    Bad = 0u;
    for (AI = 0u; AI < AN; AI++) {
      if (RkgVidJobStep(&RkgVidJobAv1, AI, AEnt, 3u, &ASt) == 0u) {
        Bad++;
        continue;
      }
      if (ASt.Kind == RKG_VID_JOB_ST_BARRIER) {
        ABarrier = AI;
        continue;
      }
      AWrites++;
      if (ASt.Off == 0x004u && ASt.Val == RKG_VID_AV1_SW1_START) {
        AStart = AI;
      }
    }
    Check(Bad == 0u && AWrites == 74u && AStart == 74u && ABarrier == 73u && (AStart - ABarrier) == 1u,
          "the whole AV1 sequence: 74 writes plus one barrier, the start bit is the last write and the barrier is "
          "immediately before it");

    // 完成判定：bit12 完成、bit13～18 错误位、bit18 硬件超时。真实输入按 0、0xFFFFFFFF 与任意非零值
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0u, 0u, &AJd) == RKG_VID_JOB_NONE,
          "swreg1 = 0 (the board's idle reading): no verdict");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00001000u, 0u, &AJd) == RKG_VID_JOB_DONE && AJd.Watched == 0x00001000u &&
          AJd.FailBits == 0u && AJd.DoneAlso == 1u,
          "swreg1 = 0x1000 (bit12 done) -> done: report DMA_COMPLETED and start the next job");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0xFFFFFFFFu, 0u, &AJd) == RKG_VID_JOB_TIMEOUT &&
          AJd.FailBits == RKG_VID_AV1_SW1_ERR,
          "swreg1 = 0xffffffff -> timeout (bit18 is in the error mask and judged first), all six error bits reported");
    {
      static const uint32_t ErrBit[6] = { 0x00002000u, 0x00004000u, 0x00008000u,
                                          0x00010000u, 0x00020000u, 0x00040000u };

      Bad = 0u;
      for (AI = 0u; AI < 6u; AI++) {
        uint32_t V = RkgVidJobJudge(&RkgVidJobAv1, ErrBit[AI], 0u, &AJd);

        if ((AI == 5u) ? ((V != RKG_VID_JOB_TIMEOUT) || (AJd.FailBits != ErrBit[AI]))
                       : ((V != RKG_VID_JOB_FAIL) || (AJd.FailBits != ErrBit[AI]))) {
          Bad++;
        }
      }
      Check(Bad == 0u,
            "each of the six error bits alone: bit13..bit17 fail, bit18 is the hardware timeout");
    }
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00001000u | 0x00002000u, 0u, &AJd) == RKG_VID_JOB_FAIL && AJd.DoneAlso == 1u,
          "done and bus error together -> fail: the error bit wins, the ready bit is still reported through DoneAlso");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00001000u | 0x00040000u, 0u, &AJd) == RKG_VID_JOB_TIMEOUT,
          "done and hardware timeout together -> timeout");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00001100u, 0u, &AJd) == RKG_VID_JOB_DONE,
          "swreg1 = 0x1100 (bit8 raw interrupt with bit12) -> done: bit8 is not judged");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00000100u, 0u, &AJd) == RKG_VID_JOB_FAIL && AJd.FailBits == 0u &&
          RkgVidJobJudge(&RkgVidJobAv1, 0x00000900u, 0u, &AJd) == RKG_VID_JOB_FAIL &&
          RkgVidJobJudge(&RkgVidJobAv1, 0x00200100u, 0u, &AJd) == RKG_VID_JOB_FAIL &&
          RkgVidJobJudge(&RkgVidJobAv1, 0x00800100u, 0u, &AJd) == RKG_VID_JOB_FAIL,
          "an interrupt without bit12 ends the job as a failure, as mainline and the vendor do: bit8 alone, abort "
          "(bit11), external timeout (bit21) and tile (bit23) with bit8; no verdict waits for another interrupt");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00001000u, RKG_VID_JOB_MMU_FAULT, &AJd) == RKG_VID_JOB_FAULT &&
          RkgVidJobJudge(&RkgVidJobAv1, 0x00040000u, RKG_VID_JOB_MMU_FAULT, &AJd) == RKG_VID_JOB_FAULT,
          "a VSI fault wins over both the completion and the hardware timeout");
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00001000u, 0u, NULL) == RKG_VID_JOB_DONE,
          "no out parameter: the same verdict");
    // 开发板实测：每帧（含没有映射的输出地址那一帧）swreg1 = 0x00002109、VSI 0x384 = 0：bit13 总线错误判失败，
    //   失败位只有 0x2000；没有 VSI 故障位时不判页错误（单元经 AHB 异常应答报告翻译不到的地址，见 design.md）
    Check(RkgVidJobJudge(&RkgVidJobAv1, 0x00002109u, 0u, &AJd) == RKG_VID_JOB_FAIL && AJd.FailBits == 0x00002000u &&
          AJd.DoneAlso == 0u,
          "board reading swreg1 = 0x00002109 with VSI 0x384 = 0 -> fail, fail bits 0x2000 (bus error), no fault verdict");
    Check(strcmp(RkgVidAv1VsiStepName(1u), "disable paging") == 0 &&
          strcmp(RkgVidAv1VsiStepName(2u), "write PTA") == 0 &&
          strcmp(RkgVidAv1VsiStepName(3u), "write config1 bit28") == 0 &&
          strcmp(RkgVidAv1VsiStepName(4u), "write AHB exception") == 0 &&
          strcmp(RkgVidAv1VsiStepName(5u), "enable paging") == 0 &&
          strcmp(RkgVidAv1VsiStepName(6u), "zap TLB") == 0 &&
          strcmp(RkgVidAv1VsiStepName(7u), "paging on") == 0 &&
          strcmp(RkgVidAv1VsiStepName(8u), "?") == 0 &&
          strcmp(RkgVidAv1VsiStepName(0u), "?") == 0,
          "the VSI switch failure line names its seven design steps and nothing past them");
    Check(strcmp(RkgVidAv1VsiWhyName(RKG_VID_AV1_VSI_WHY_PTA_ZERO), "the PTA page address is 0") == 0 &&
          strcmp(RkgVidAv1VsiWhyName(RKG_VID_AV1_VSI_WHY_PTA_HIGH), "the PTA page address is above 32 bits") == 0 &&
          strcmp(RkgVidAv1VsiWhyName(RKG_VID_AV1_VSI_WHY_NO_WIN), "the VSI window is not mapped") == 0 &&
          strcmp(RkgVidAv1VsiWhyName(RKG_VID_AV1_VSI_WHY_NONE), "?") == 0,
          "the three failures before any register write each have their own reason text");

    // 启动前的五道判定（同一个纯函数，输入换成 AV1 的"在运行"、失效状态与 VSI 的 PTA 页）
    Check(RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_OK,
          "AV1 running and not broken, nothing blocked, a job at the head, a VSI PTA page -> start");
    Check(RkgVidJobStartCheck(0u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_NOTRUNNING,
          "Av1Running = 0 -> not started: no AV1 register is written while the unit may be powered off");
    Check(RkgVidJobStartCheck(1u, 1u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BROKEN,
          "Av1State = RKG_VID_ST_BROKEN -> not started, and the reason line says so");
    Check(RkgVidJobStartCheck(1u, 0u, 1u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BLOCKED,
          "Eng[1].VidJobBlocked = 1 -> nothing new is started until the engine reset");
    Check(RkgVidJobStartCheck(1u, 0u, 0u, 0u, 0x44BF1D000ull) == RKG_VID_JOB_GO_IDLE,
          "empty AV1 queue -> nothing to start");
    Check(RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0ull) == RKG_VID_JOB_GO_NODIR,
          "VidShadVsiPta = 0 -> refused: writing 0 to 0x38c opens paging at physical address 0");
  }

  // 14. 编码核 0 的作业（引擎 2，VID-ENG-JOB 的编码核部分）：启动步骤逐笔（7 笔写 + 1 笔 5 µs 延时 + 用户条目 + 屏障 +
  //     启动位）、完成判定表、启动前的五道判定、两组的组基址与切换页目录失败时启动位不写，以及 vdec0 与 AV1 固定段的
  //     手算对照表（期望值一律写字面值，不取实现里的宏）。
  //     真实输入：编码核还没有在开发板上过电——0x000 按 0、0xFFFFFFFF 与任意非零值（取 0x58000001 作"任意"）；
  //     0x02C 按 0、0xFFFFFFFF 与任意非零值（0x0000000E = 链表节点完成 + 安全清除完成 + 片完成）；两组 STATUS 按 0、0xFFFFFFFF
  //     与任意非零值（取 vdec0 开发板空闲读数 0x00000018，同一版 IOMMU）；DTE_ADDR 按 0、0xFFFFFFFF 与影子目录的编码；
  //     影子目录取开发板实测的 0x44BF1D000（写 0x4BF1D401、读回 0x4BF1D400）。条目数取 0、1、2048、2049。
  {
    static RKG_VID_REG_ENTRY Big[RKG_VID_SUB_MAX_ENTRIES_VEPU580];
    static RKG_VID_SUB_PRIV  BigHdr;               /* 只用 16 字节的头：条目数组单独传 */
    static const uint32_t Vdec0Off[8] = { 0x12Cu, 0x480u, 0x61Cu, 0x65Cu, 0x69Cu, 0x610u, 0x650u, 0x690u };
    static const uint32_t Vdec0Val[8] = { 0x01000062u, 0x00000000u, 0x00000013u, 0x00000013u, 0x00000013u,
                                          0x00000001u, 0x00000001u, 0x00000001u };
    static const uint32_t Av1HighOff[69] = {
      0x100u, 0x108u, 0x110u, 0x118u, 0x120u, 0x128u, 0x130u, 0x138u,
      0x140u, 0x148u, 0x150u, 0x158u, 0x160u, 0x168u, 0x170u, 0x178u,
      0x180u, 0x188u, 0x190u, 0x198u, 0x1A0u, 0x1A8u, 0x1B0u, 0x1B8u, 0x1C0u,
      0x1C8u, 0x1D0u,
      0x210u, 0x218u, 0x220u, 0x228u, 0x230u, 0x238u, 0x240u, 0x248u,
      0x298u, 0x2A0u, 0x2A8u, 0x2B0u, 0x2B8u, 0x2C0u, 0x2C8u, 0x2D8u,
      0x2F4u, 0x2FCu, 0x304u, 0x30Cu, 0x314u, 0x31Cu, 0x324u, 0x32Cu,
      0x37Cu, 0x384u, 0x38Cu, 0x394u, 0x39Cu, 0x3A4u, 0x3ACu, 0x3B4u,
      0x514u, 0x51Cu, 0x548u, 0x550u, 0x56Cu, 0x574u,
      0x5B0u, 0x5B8u, 0x5F4u, 0x5FCu,
    };
    static const uint32_t VencFixedOff[7] = { 0x014u, 0x014u, 0x5300u, 0x020u, 0x024u, 0x028u, 0x304u };
    static const uint32_t VencFixedVal[7] = { 0x00000002u, 0x00000000u, 0x00000002u, 0x000001F7u, 0x00000000u,
                                              0xFFFFFFFFu, 0x00000000u };
    VID_SIM            SimV;
    RKG_VID_MMU_SW_RUN VSw;
    RKG_VID_VALID_RES  VRes;
    RKG_VID_JOB_STEP   VSt;
    RKG_VID_JOB_JUDGE  VJd;
    uint32_t           VI;
    uint32_t           VN;
    uint32_t           VStart;
    uint32_t           VBarrier;
    uint32_t           VDelay;
    uint32_t           VWrites;
    uint32_t           VBad;

    Section("VID-ENG-JOB venc");

    // 14.1 常量与笔数：固定段 8 笔（7 笔写 + 1 笔延时），之后是用户条目、屏障与启动位
    Check(RKG_VID_VENC_JOB_FIXED == 8u && RKG_VID_VENC_JOB_DELAY_US == 5u && RKG_VID_VENC_JOB_START == 0x010u &&
          RKG_VID_VENC_JOB_START_VAL == 0x00000100u && RkgVidJobSteps(&RkgVidJobVenc, 0u) == 10u &&
          RkgVidJobSteps(&RkgVidJobVenc, 1u) == 11u && RkgVidJobSteps(&RkgVidJobVenc, 3u) == 13u &&
          RkgVidJobSteps(&RkgVidJobVenc, RKG_VID_SUB_MAX_ENTRIES_VEPU580) == 2058u &&
          RkgVidJobSteps(&RkgVidJobVenc, RKG_VID_SUB_MAX_ENTRIES_VEPU580 + 1u) == 2059u,
          "VEPU580 step count = 8 fixed (7 writes and one 5 us delay) + entries + barrier + start: 10 for an empty "
          "table, 11 for one entry, 13 for three, 2058 at the 2048-entry limit and 2059 one past it");
    Check(RKG_VID_JOB_ST_DELAY == 2u,
          "the 5 us delay between the two 0x014 writes has its own step kind (a write step would be taken as a "
          "register write)");

    // 14.2 固定段逐笔：偏移、值与次序（字面值）
    VBad = 0u;
    for (VI = 0u; VI < 7u; VI++) {
      uint32_t Idx = (VI < 1u) ? VI : (VI + 1u);

      if (RkgVidJobStep(&RkgVidJobVenc, Idx, Ent, 3u, &VSt) == 0u || VSt.Kind != RKG_VID_JOB_ST_WRITE ||
          VSt.Off != VencFixedOff[VI] || VSt.Val != VencFixedVal[VI]) {
        VBad++;
      }
    }
    Check(VBad == 0u,
          "the fixed writes: 0x014 <- 2, delay 5 us, 0x014 <- 0, 0x5300 <- 2, 0x020 <- 0x1f7, 0x024 <- 0, "
          "0x028 <- 0xffffffff, 0x304 <- 0");
    Check(RkgVidJobStep(&RkgVidJobVenc, 1u, Ent, 3u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_DELAY && VSt.Val == 5u,
          "step 2 is the 5 us delay: the two 0x014 writes must not be separated by another register write");
    Check(RkgVidJobStep(&RkgVidJobVenc, 8u, Ent, 3u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_WRITE && VSt.Off == 0x020u &&
          VSt.Val == 0x00000100u &&
          RkgVidJobStep(&RkgVidJobVenc, 9u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x200u && VSt.Val == 0x004BF000u &&
          RkgVidJobStep(&RkgVidJobVenc, 10u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x400u && VSt.Val == 0u,
          "steps 9 to 11 write the user entries at their own offsets (the encoder has no 0x100 prefix): "
          "0x020 -> 0x020, 0x200 -> 0x200, 0x400 -> 0x400");
    Check(RkgVidJobStep(&RkgVidJobVenc, 11u, Ent, 3u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_BARRIER,
          "step 12 is the memory barrier, right after the last user entry");
    Check(RkgVidJobStep(&RkgVidJobVenc, 12u, Ent, 3u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_WRITE && VSt.Off == 0x010u &&
          VSt.Val == 0x00000100u,
          "step 13 is the start bit, 0x010 <- 0x100, and it is the last step");
    Check(RkgVidJobStep(&RkgVidJobVenc, 13u, Ent, 3u, &VSt) == 0u && RkgVidJobStep(&RkgVidJobVenc, 999u, Ent, 3u, &VSt) == 0u &&
          RkgVidJobStep(&RkgVidJobVenc, 12u, Ent, 3u, NULL) == 1u,
          "one past the end and far past it: no step, so the writer cannot walk past the start bit; no out "
          "parameter gives the same plan");

    // 14.3 整条走一遍：启动位只出现一次、是最后一笔、它前面一笔是屏障；延时恰好一笔且在固定段
    VN = RkgVidJobSteps(&RkgVidJobVenc, 3u);
    VStart = 0xFFFFFFFFu;
    VBarrier = 0xFFFFFFFFu;
    VDelay = 0xFFFFFFFFu;
    VWrites = 0u;
    VBad = 0u;
    for (VI = 0u; VI < VN; VI++) {
      if (RkgVidJobStep(&RkgVidJobVenc, VI, Ent, 3u, &VSt) == 0u) {
        VBad++;
        continue;
      }
      if (VSt.Kind == RKG_VID_JOB_ST_BARRIER) {
        VBarrier = VI;
        continue;
      }
      if (VSt.Kind == RKG_VID_JOB_ST_DELAY) {
        VDelay = VI;
        continue;
      }
      VWrites++;
      if (VSt.Off == 0x010u && VSt.Val == 0x00000100u) {
        VStart = VI;
      }
    }
    Check(VBad == 0u && VWrites == 11u && VStart == 12u && VBarrier == 11u && VDelay == 1u &&
          (VStart - VBarrier) == 1u,
          "the whole VEPU580 sequence: 11 writes plus one delay plus one barrier, the start bit is the last write "
          "and the barrier is immediately before it");

    // 14.4 空写表与 2048 条：固定段与末尾不变；2048 条正好到上限，2049 条过不了校验
    Check(RkgVidJobStep(&RkgVidJobVenc, 7u, Ent, 0u, &VSt) == 1u && VSt.Off == 0x304u &&
          RkgVidJobStep(&RkgVidJobVenc, 8u, Ent, 0u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_BARRIER &&
          RkgVidJobStep(&RkgVidJobVenc, 9u, Ent, 0u, &VSt) == 1u && VSt.Off == 0x010u && VSt.Val == 0x00000100u,
          "an empty write table still writes the 7 fixed registers, waits 5 us, then the barrier and the start bit");
    for (VI = 0u; VI < RKG_VID_SUB_MAX_ENTRIES_VEPU580; VI++) {
      Big[VI].Reg = (uint16_t)(0x030u + 4u * VI);   /* 2048 条唯一的偏移：步进函数不查表，只按次序写 */
      Big[VI].Flags = 0u;
      Big[VI].Value = VI;
    }
    Check(RkgVidJobStep(&RkgVidJobVenc, 8u + 2047u, Big, 2048u, &VSt) == 1u && VSt.Off == (0x030u + 4u * 2047u) &&
          RkgVidJobStep(&RkgVidJobVenc, 8u + 2048u, Big, 2048u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_BARRIER &&
          RkgVidJobStep(&RkgVidJobVenc, 8u + 2049u, Big, 2048u, &VSt) == 1u && VSt.Off == 0x010u &&
          RkgVidJobStep(&RkgVidJobVenc, 8u + 2050u, Big, 2048u, &VSt) == 0u,
          "2048 entries: the last entry is step 2056, the barrier 2057 and the start bit 2058 (of 2058 steps)");
    memset(&VRes, 0, sizeof(VRes));
    memset(&BigHdr, 0, RKG_VID_SUB_HDR_SIZE);
    BigHdr.Magic = (uint32_t)RKG_VID_SUB_PRIV_MAGIC;
    BigHdr.Version = (uint16_t)RKG_VID_SUB_PRIV_VERSION;
    BigHdr.Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
    BigHdr.Format = (uint16_t)RKG_VID_SUB_FMT_H264E;
    BigHdr.Count = (uint16_t)(RKG_VID_SUB_MAX_ENTRIES_VEPU580 + 1u);
    Check(RkgVidValidSubmit(&BigHdr, &Big[0], RKG_VID_SUB_MAX_ENTRIES_VEPU580, RKG_VID_SUB_UNIT_VEPU580, 0ull, 0ull,
                            &VRes) == RKG_VID_REJ_COUNT &&
          VRes.Value == RKG_VID_SUB_MAX_ENTRIES_VEPU580 + 1u && RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_VEPU580) == 2048u,
          "2049 entries -> code 4 before any entry is read: a job never reaches the step function with more than "
          "the unit limit of 2048");

    // 14.5 两组的组基址与切换页目录：编码核的 IOMMU 组窗口 +0x00 / +0x40；STATUS 取三类真实输入。切换失败时
    //      （读数全 1、读回不一致）不写第二段，启动位一笔都不写
    Check(RkgVidVencMmuBase[0] == 0x000u && RkgVidVencMmuBase[1] == 0x040u &&
          RkgVidVencMmuBank.Space == RKG_VID_SP_VENC_MMU,
          "encoder IOMMU groups at +0x00 and +0x40 in the encoder iommu register space");
    memset(&SimV, 0, sizeof(SimV));
    SimV.VecMmu[0x004u / 4u] = 0x00000000u;          /* 三类输入的下界：STATUS 全 0（分页关、无故障） */
    SimV.VecMmu[0x044u / 4u] = 0x00000000u;
    SimV.VecMmu[0x024u / 4u] = 0x80000003u;
    SimV.VecMmu[0x064u / 4u] = 0x80000003u;
    Check(RkgVidMmuSwitchRunBank(&VidSimCb, &SimV, &RkgVidVencMmuBank, 0x4BF1D401u, &VSw) == 1u &&
          SimV.NWr == 6u && VidWrIs(&SimV, 0u, RKG_VID_SP_VENC_MMU, 0x000u, 0x4BF1D401u) &&
          VidWrIs(&SimV, 1u, RKG_VID_SP_VENC_MMU, 0x008u, 0x00000004u) &&
          VidWrIs(&SimV, 2u, RKG_VID_SP_VENC_MMU, 0x008u, 0x00000000u) &&
          VidWrIs(&SimV, 3u, RKG_VID_SP_VENC_MMU, 0x040u, 0x4BF1D401u) &&
          VidWrIs(&SimV, 4u, RKG_VID_SP_VENC_MMU, 0x048u, 0x00000004u) &&
          VidWrIs(&SimV, 5u, RKG_VID_SP_VENC_MMU, 0x048u, 0x00000000u),
          "switch with STATUS 0 (paging off): per group write DTE_ADDR <- 0x4bf1d401, zap (4), enable paging (0) at "
          "+0x00 and +0x40; six writes");
    SimV.NWr = 0u;
    VN = RkgVidJobSteps(&RkgVidJobVenc, 3u);
    for (VI = 0u; VI < VN; VI++) {
      (void)RkgVidJobStep(&RkgVidJobVenc, VI, Ent, 3u, &VSt);
      if (VSt.Kind == RKG_VID_JOB_ST_WRITE) {
        VidSimWr(&SimV, RKG_VID_SP_VENC, VSt.Off, VSt.Val);   /* 切换成功之后驱动写的第二段 */
      }
    }
    Check(SimV.NWr == 11u && SimV.J[SimV.NWr - 1u].Space == RKG_VID_SP_VENC &&
          SimV.J[SimV.NWr - 1u].Off == 0x010u && SimV.J[SimV.NWr - 1u].Val == 0x00000100u,
          "after a successful switch the second segment writes 11 registers and the very last write is "
          "0x010 <- 0x100");
    memset(&SimV, 0, sizeof(SimV));
    SimV.VecMmu[0x004u / 4u] = 0xFFFFFFFFu;          /* 读数全 1：未处理的页错误永远清不掉 */
    SimV.VecMmu[0x044u / 4u] = 0xFFFFFFFFu;
    SimV.VecMmu[0x024u / 4u] = 0x80000003u;
    SimV.VecMmu[0x064u / 4u] = 0x80000003u;
    VidSimFreeze(&SimV, RKG_VID_SP_VENC_MMU, 0x004u, 0xFFFFFFFFu);   /* 组 0 的 STATUS 一直读回全 1 */
    Check(RkgVidMmuSwitchRunBank(&VidSimCb, &SimV, &RkgVidVencMmuBank, 0x4BF1D401u, &VSw) == 0u &&
          VSw.Group == 0u && VSw.Seq.Step == 2u && SimV.NWr == 1u &&
          SimV.VecMmu[0x000u / 4u] == 0u,
          "switch with STATUS 0xffffffff: the pending page fault never clears, the run stops before DTE_ADDR, "
          "and no register of the unit is written");
    memset(&SimV, 0, sizeof(SimV));
    SimV.VecMmu[0x004u / 4u] = 0x00000018u;          /* 任意非零值：开发板同一版 IOMMU 的空闲读数 */
    SimV.VecMmu[0x044u / 4u] = 0x00000018u;
    SimV.VecMmu[0x024u / 4u] = 0x80000003u;
    SimV.VecMmu[0x064u / 4u] = 0x80000003u;
    SimV.CorruptWr = 1u;                            /* 第 1 笔（组 0 的 DTE_ADDR）读回多 bit4 */
    SimV.CorruptXor = 0x00000010u;
    Check(RkgVidMmuSwitchRunBank(&VidSimCb, &SimV, &RkgVidVencMmuBank, 0x4BF1D401u, &VSw) == 0u &&
          VSw.Group == 0u && VSw.Seq.Step == 4u && VSw.Seq.Expect == 0x4BF1D400u &&
          VSw.Seq.Last == 0x4BF1D410u && SimV.NWr == 1u,
          "switch, DTE_ADDR read-back mismatch: group 0 step 4 expects 0x4bf1d400 and reads 0x4bf1d410; the "
          "second segment is not written, so 0x010 is not written either");
    Check(RkgVidMmuDteSame(0x4BF1D401u, 0u) == 0u && RkgVidMmuDteSame(0x4BF1D401u, 0xFFFFFFFFu) == 0u &&
          RkgVidMmuDteSame(0x4BF1D401u, 0x4BF1D400u) == 1u,
          "DTE_ADDR read-back: 0 and 0xffffffff do not match the encoded shadow directory, 0x4bf1d400 does");

    // 14.6 完成判定：故障 → bit8（硬件超时）→ bit4～bit7、bit9（错误）→ bit0（完成）→ 无；码流溢出判失败
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0u, 0u, &VJd) == RKG_VID_JOB_NONE,
          "0x02c = 0 (the encoder has never been powered on): no verdict");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0xFFFFFFFFu, 0u, &VJd) == RKG_VID_JOB_TIMEOUT && VJd.FailBits == 0x000003F0u,
          "0x02c = 0xffffffff -> timeout: bit8 (watchdog) is judged before the other error bits");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000001u, 0u, &VJd) == RKG_VID_JOB_DONE && VJd.Watched == 0x00000001u &&
          VJd.FailBits == 0u && VJd.DoneAlso == 1u,
          "0x02c = 1 (bit0 done) -> done: report DMA_COMPLETED and start the next job");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x0000000Eu, 0u, &VJd) == RKG_VID_JOB_NONE,
          "0x02c = 0xe (link node done, safe clear done and slice done only) -> no verdict: bits 1 to 3 are not "
          "judged");
    {
      static const uint32_t ErrBit[5] = { 0x00000010u, 0x00000020u, 0x00000040u, 0x00000080u, 0x00000200u };

      VBad = 0u;
      for (VI = 0u; VI < 5u; VI++) {
        if (RkgVidJobJudge(&RkgVidJobVenc, ErrBit[VI], 0u, &VJd) != RKG_VID_JOB_FAIL || VJd.FailBits != ErrBit[VI]) {
          VBad++;
        }
      }
      Check(VBad == 0u,
            "each error bit alone: bit4 (stream overflow), bit5 (bus write full), bit6 (write bus error), "
            "bit7 (read bus error) and bit9 (link error) -> fail; a stream overflow is a failure, not continued");
    }
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000100u, 0u, &VJd) == RKG_VID_JOB_TIMEOUT && VJd.FailBits == 0x00000100u,
          "bit8 alone (watchdog) -> timeout, not fail");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000011u, 0u, &VJd) == RKG_VID_JOB_FAIL && VJd.DoneAlso == 1u,
          "done and stream overflow together -> fail: the error bit wins, the done bit is still reported through "
          "DoneAlso");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0xFFFFFFFFu, RKG_VID_JOB_MMU_FAULT, &VJd) == RKG_VID_JOB_FAULT,
          "a fault of the two IOMMU groups wins over every status bit");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0x00000400u, 0u, &VJd) == RKG_VID_JOB_NONE &&
          RkgVidJobJudge(&RkgVidJobVenc, 0x00000001u, 0u, NULL) == RKG_VID_JOB_DONE,
          "bit10 (not defined by the register) alone -> no verdict; no out parameter gives the same verdict");

    // 14.7 0x000 的三类真实输入：编码核没有上过电，只要求不为 0 与 0xFFFFFFFF
    {
      RKG_VID_CHK Chk;

      memset(&Chk, 0, sizeof(Chk));
      Check(RkgVidVencChainHwIdOk(0u, &Chk) == 0u && Chk.Val == 0u &&
            RkgVidVencChainHwIdOk(0xFFFFFFFFu, &Chk) == 0u && Chk.Val == 0xFFFFFFFFu &&
            RkgVidVencChainHwIdOk(0x58000001u, &Chk) == 1u,
            "0x000 = 0 or 0xffffffff -> refused; any other reading (0x58000001 as the arbitrary non-zero case) "
            "is accepted");
    }

    // 14.8 启动前的五道判定（同一个纯函数，输入换成编码核的 编码的 Running、编码的失效状态 与第 2 版影子目录）
    Check(RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_OK,
          "encoder running, not broken, nothing blocked, a job at the head and a shadow directory -> start");
    Check(RkgVidJobStartCheck(0u, 0u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_NOTRUNNING,
          "EncRunning = 0 -> not started: no encoder register is written while the unit may be powered off");
    Check(RkgVidJobStartCheck(1u, 1u, 0u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BROKEN,
          "EncState = RKG_VID_ST_BROKEN -> not started, and the reason line says so");
    Check(RkgVidJobStartCheck(1u, 0u, 1u, 1u, 0x44BF1D000ull) == RKG_VID_JOB_GO_BLOCKED,
          "Eng[2].VidJobBlocked = 1 -> nothing new is started until the engine reset");
    Check(RkgVidJobStartCheck(1u, 0u, 0u, 0u, 0x44BF1D000ull) == RKG_VID_JOB_GO_IDLE,
          "empty encoder queue -> nothing to start");
    Check(RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0ull) == RKG_VID_JOB_GO_NODIR,
          "VidShadPa = 0 -> refused: writing 0 to DTE_ADDR opens paging at physical address 0");
    Check(strcmp(RkgVidJobGoName(RKG_VID_JOB_GO_NODIR, RKG_VID_ENGINE_VENC0),
                 "no shadow page directory (writing 0 to DTE_ADDR would open paging at physical address 0)") == 0 &&
          strcmp(RkgVidJobGoName(RKG_VID_JOB_GO_NODIR, RKG_VID_ENGINE_AV1),
                 "no vsi page directory (writing 0 to PTA (0x38C) would open paging at physical address 0)") == 0,
          "the fifth refusal names DTE_ADDR for engine 2 (the encoder) and PTA for engine 1 (AV1)");

    // 14.8b 在运行标志为真而窗口缺一块：Venc0Mmu == NULL（编码核窗口在、IOMMU 组窗口没了）按"窗口未映射"失败，
    //       原因与切换页目录时的组窗口未映射是同一句，但不补写切换失败那句。期望值写字面值
    Check(RkgVidVencWinWhy(1u, 0u) == 1u && RkgVidVencWinWhy(0u, 0u) == 1u && RkgVidVencWinWhy(0u, 1u) == 1u &&
          RkgVidVencWinWhy(1u, 1u) == 0u &&
          strcmp(RkgVidVencSwWhyName(RkgVidVencWinWhy(1u, 0u)), "the encoder IOMMU window is not mapped") == 0,
          "EncRunning = 1 with Venc0Mmu = NULL (the encoder window is mapped, the group window is not): reason 1, the "
          "same text the switch gives for a missing group window; only both windows mapped gives 0");

    // 14.9 vdec0 与 AV1 的固定段与对照表逐笔相同：手算的字面表，不与实现的宏共用
    VBad = 0u;
    for (VI = 0u; VI < 8u; VI++) {
      if (RkgVidJobStep(&RkgVidJobVdec0, VI, Ent, 3u, &VSt) == 0u || VSt.Kind != RKG_VID_JOB_ST_WRITE ||
          VSt.Off != Vdec0Off[VI] || VSt.Val != Vdec0Val[VI]) {
        VBad++;
      }
    }
    Check(VBad == 0u,
          "vdec0: the eight fixed writes are 0x12c <- 0x01000062, 0x480 <- 0, 0x61c/0x65c/0x69c <- 0x13, "
          "0x610/0x650/0x690 <- 1, in that order");
    Check(RkgVidJobStep(&RkgVidJobVdec0, 8u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x120u && VSt.Val == 0x00000100u &&
          RkgVidJobStep(&RkgVidJobVdec0, 9u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x300u && VSt.Val == 0x004BF000u &&
          RkgVidJobStep(&RkgVidJobVdec0, 10u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x500u && VSt.Val == 0u &&
          RkgVidJobStep(&RkgVidJobVdec0, 11u, Ent, 3u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_BARRIER &&
          RkgVidJobStep(&RkgVidJobVdec0, 12u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x128u && VSt.Val == 1u,
          "vdec0 unchanged: the three entries at 0x120/0x300/0x500, the barrier and 0x128 <- 1 last");
    VBad = 0u;
    if (RkgVidJobStep(&RkgVidJobAv1, 0u, Ent, 3u, &VSt) == 0u || VSt.Off != 0x004u || VSt.Val != 0u) {
      VBad++;
    }
    for (VI = 0u; VI < 69u; VI++) {
      if (RkgVidJobStep(&RkgVidJobAv1, VI + 1u, Ent, 3u, &VSt) == 0u || VSt.Kind != RKG_VID_JOB_ST_WRITE ||
          VSt.Off != Av1HighOff[VI] || VSt.Val != 0u) {
        VBad++;
      }
    }
    Check(VBad == 0u,
          "AV1: swreg1 <- 0 at 0x004 and the 69 address high halves <- 0 from 0x100 to 0x5fc in the address-table "
          "order (hand-written table)");
    Check(RkgVidJobStep(&RkgVidJobAv1, 70u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x020u && VSt.Val == 0x00000100u &&
          RkgVidJobStep(&RkgVidJobAv1, 71u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x200u && VSt.Val == 0x004BF000u &&
          RkgVidJobStep(&RkgVidJobAv1, 72u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x400u && VSt.Val == 0u &&
          RkgVidJobStep(&RkgVidJobAv1, 73u, Ent, 3u, &VSt) == 1u && VSt.Kind == RKG_VID_JOB_ST_BARRIER &&
          RkgVidJobStep(&RkgVidJobAv1, 74u, Ent, 3u, &VSt) == 1u && VSt.Off == 0x004u && VSt.Val == 1u,
          "AV1: the three entries, the barrier and swreg1 <- 1 last");
  }

  // 15. RGA3 的作业描述（video_rga3_calc.h，两核共用一份）：固定三笔照厂商 rga3_set_reg 从模式分支的次序
  //     （0x000 ← 0x804：逻辑时钟 bit2 与帧结束自动复位 bit11、CMD_MODE bit1 = 0 从模式；0x008 ← 0；0x004 ← 0），
  //     没有地址高半、用户段前缀 0（写表条目的偏移 0x100～0x1BC 就是核窗口内的偏移）、启动笔 0x000 ← 0x805；
  //     判定：EndMask INT_ALL、DoneBit bit0 或 bit3（厂商对单任务任一置起算完成）、ErrMask m_RGA3_INT_ERROR_MASK、
  //     没有硬件超时位（作业不结束时由软件超时收尾）、不补软复位、补写限次取解码的
  Check(RkgVidJobRga3.FixedCount == 3u && RkgVidJobRga3.Fixed != NULL &&
        RkgVidJobRga3.Fixed[0].Kind == RKG_VID_JOB_ST_WRITE && RkgVidJobRga3.Fixed[0].Off == 0x000u &&
        RkgVidJobRga3.Fixed[0].Val == 0x804u &&
        RkgVidJobRga3.Fixed[1].Kind == RKG_VID_JOB_ST_WRITE && RkgVidJobRga3.Fixed[1].Off == 0x008u &&
        RkgVidJobRga3.Fixed[1].Val == 0u &&
        RkgVidJobRga3.Fixed[2].Kind == RKG_VID_JOB_ST_WRITE && RkgVidJobRga3.Fixed[2].Off == 0x004u &&
        RkgVidJobRga3.Fixed[2].Val == 0u &&
        RkgVidJobRga3.HighOf == NULL && RkgVidJobRga3.HighCount == 0u && RkgVidJobRga3.UserBase == 0u &&
        RkgVidJobRga3.StartOff == 0x000u && RkgVidJobRga3.StartVal == 0x805u &&
        RkgVidJobRga3.EndMask == RKG_VID_RGA3_INT_ALL && RKG_VID_RGA3_INT_ALL == 0x3F3FCEEFu &&
        RkgVidJobRga3.DoneBit == 0x09u && RkgVidJobRga3.ErrMask == 0x3F3FCEE6u &&
        RkgVidJobRga3.TimeoutBit == 0u && RkgVidJobRga3.AfterResetIfClear == 0u &&
        RkgVidJobRga3.DumpFirst == RKG_VID_JOB_DUMP_FIRST_DEC &&
        RkgVidJobRga3.StartUserReg == RKG_VID_JOB_NO_USER_START && RkgVidJobRga3.StartUserMask == 0u &&
        RKG_VID_RGA3_JOB_SYS_CTRL == 0x804u && RKG_VID_RGA3_JOB_START == 0x805u &&
        RKG_VID_RGA3_JOB_DONE == 0x09u && RKG_VID_RGA3_JOB_ERR_MASK == 0x3F3FCEE6u,
        "RkgVidJobRga3: three fixed writes 0x000 <- 0x804 (logic clock bit2 and frame-end auto reset bit11, CMD_MODE "
        "bit1 = 0 slave mode), 0x008 <- 0 and 0x004 <- 0, in the vendor's order; no address high halves, user window "
        "prefix 0, start 0x000 <- 0x805; end mask 0x3f3fceef, done bits 0x09 (bit0 frame done or bit3 command line "
        "finish), error mask 0x3f3fcee6, no hardware timeout bit, no after-job soft reset, dump limit 16");

  // 16. 48 条用户条目（0x100～0x1BC，值取写单的取值：128×64 RGBA8888 原样拷贝、行距 512 B、输入 0x10000000、
  //     输出 0x10400000 的写表）：RkgVidJobRga3 共 53 笔 = 3 + 48 + 屏障 + 启动；第 3～50 笔逐条等于用户条目
  {
    static const uint32_t Rga3Val[48] = {
      0x00500681u, 0x00000000u, 0x00000000u, 0x00000000u, 0x10000000u, 0x10002000u, 0x10002800u, 0x00000080u,
      0x00000000u, 0x00400080u, 0x00000000u, 0x00400080u, 0x00400080u, 0x00000000u, 0x00000080u, 0x00000000u,
      0x00500680u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
      0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000014u,
      0x0001F664u, 0x00000000u, 0x00000080u, 0x00000020u, 0x10400000u, 0x10402000u, 0x10402800u, 0x00000000u,
    };
    RKG_VID_REG_ENTRY Rg[48];
    RKG_VID_JOB_STEP  Rs;
    uint32_t          RBad;
    uint32_t          RI;

    for (RI = 0u; RI < 48u; RI++) {
      Rg[RI].Reg = (uint16_t)(0x100u + 4u * RI);
      Rg[RI].Flags = 0u;
      Rg[RI].Value = Rga3Val[RI];
    }
    Check(RkgVidJobSteps(&RkgVidJobRga3, 48u) == 53u && RkgVidJobSteps(&RkgVidJobRga3, 0u) == 5u,
          "53 steps = 3 fixed writes + 48 command registers + barrier + start (5 for an empty table)");
    RBad = 0u;
    for (RI = 0u; RI < 48u; RI++) {
      if (RkgVidJobStep(&RkgVidJobRga3, 3u + RI, Rg, 48u, &Rs) == 0u || Rs.Kind != RKG_VID_JOB_ST_WRITE ||
          Rs.Off != 0x100u + 4u * RI || Rs.Val != Rga3Val[RI]) {
        RBad++;
      }
    }
    Check(RBad == 0u && RkgVidJobStartValue(&RkgVidJobRga3, Rg, 48u) == 0x805u,
          "steps 3..50 write 0x100..0x1bc value for value (the reference script's 48-entry copy table, %u "
          "differences); the start write is 0x805", RBad);
    Check(RkgVidJobStep(&RkgVidJobRga3, 0u, Rg, 48u, &Rs) == 1u && Rs.Kind == RKG_VID_JOB_ST_WRITE &&
          Rs.Off == 0x000u && Rs.Val == 0x804u &&
          RkgVidJobStep(&RkgVidJobRga3, 1u, Rg, 48u, &Rs) == 1u && Rs.Off == 0x008u && Rs.Val == 0u &&
          RkgVidJobStep(&RkgVidJobRga3, 2u, Rg, 48u, &Rs) == 1u && Rs.Off == 0x004u && Rs.Val == 0u &&
          RkgVidJobStep(&RkgVidJobRga3, 51u, Rg, 48u, &Rs) == 1u && Rs.Kind == RKG_VID_JOB_ST_BARRIER &&
          RkgVidJobStep(&RkgVidJobRga3, 52u, Rg, 48u, &Rs) == 1u && Rs.Kind == RKG_VID_JOB_ST_WRITE &&
          Rs.Off == 0x000u && Rs.Val == 0x805u &&
          RkgVidJobStep(&RkgVidJobRga3, 53u, Rg, 48u, &Rs) == 0u,
          "steps 0..2 are 0x000 <- 0x804, 0x008 <- 0 and 0x004 <- 0 (the vendor's slave-mode order), step 51 is the "
          "barrier, step 52 is 0x000 <- 0x805 and there is no step 53");
  }

  // 17. RGA3 的判定与作业后补软复位：完成位 bit0 或 bit3 任一置起且错误掩码内没有位时完成（0x19 是完成位再带上不结束
  //     作业的 bit4，同判完成）；只有 bit4、bit8、bit13、bit31 或全 0 时这一批位不结束作业（等软件超时）；bit2、bit15
  //     或组合错误位失败；IOMMU 页错误位与总线错位交给判定时先判页错误。RGA3 没有硬件超时位，任何状态都不判超时
  Check(RkgVidJobJudge(&RkgVidJobRga3, 0x00000001u, 0u, NULL) == RKG_VID_JOB_DONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000008u, 0u, NULL) == RKG_VID_JOB_DONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000009u, 0u, NULL) == RKG_VID_JOB_DONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000019u, 0u, NULL) == RKG_VID_JOB_DONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000010u, 0u, NULL) == RKG_VID_JOB_NONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000100u, 0u, NULL) == RKG_VID_JOB_NONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00002000u, 0u, NULL) == RKG_VID_JOB_NONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x80000000u, 0u, NULL) == RKG_VID_JOB_NONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000000u, 0u, NULL) == RKG_VID_JOB_NONE &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000004u, 0u, NULL) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000005u, 0u, NULL) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00008000u, 0u, NULL) == RKG_VID_JOB_FAIL &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000002u, 0u, NULL) == RKG_VID_JOB_FAIL,
        "verdicts: 0x1/0x8/0x9/0x19 done, 0x10 (window read done, not an error), 0x100, 0x2000, bit31 and 0 do not "
        "end the job (no hardware timeout, so a stuck job waits for the software one), 0x4 (write bus error), "
        "0x5, 0x8000 and 0x2 (the IOMMU interrupt bit alone) fail");
  Check(RkgVidJobJudge(&RkgVidJobRga3, 0x00000002u, RKG_VID_MMU_INT_PAGE, NULL) == RKG_VID_JOB_FAULT &&
        RkgVidJobJudge(&RkgVidJobRga3, 0x00000001u, RKG_VID_MMU_INT_BUS, NULL) == RKG_VID_JOB_FAULT,
        "the IOMMU fault bits are judged before anything else: 0x2 with the page-fault bit and 0x1 with the bus "
        "error bit are both page faults");
  Check(RkgVidJobAfterReset(&RkgVidJobRga3, 0u) == 0u && RkgVidJobAfterReset(&RkgVidJobRga3, 0xFFFFFFFFu) == 0u,
        "no after-job soft reset for any status (AfterResetIfClear is 0)");
}

// VID-ENG-JOB：启动寄存器取用户值（跳过笔）与作业后补软复位。两份合成描述用旧格式解码核与 JPEG 解码核的取值
//   （VDPU121：StartUserReg 0x0E4、掩码 0x0003F434、启动笔 0x4E4 ← 0x31、窗口前缀 0x400、固定笔 5 笔；rkjpegd：
//   StartUserReg 0x004、掩码 0x0001009E、启动笔 0x004 ← 0x0D、窗口前缀 0、固定笔 1 笔、AfterResetIfClear bit14）。
//   期望值由下面的固定笔与 video_wtab.h 的单元 4 可写表按启动寄存器规则推出。用户条目是 Reg = 4 × 下标的连续写表，值取下标，启动寄存器
//   那一条按用例改值；两个单元都还没有在开发板上运行过，没有实测读数
static const RKG_VID_JOB_STEP TestJobV121Fixed[5] = {
  { RKG_VID_JOB_ST_WRITE, 0x404u, 0u }, { RKG_VID_JOB_ST_WRITE, 0x408u, 0u }, { RKG_VID_JOB_ST_WRITE, 0x40Cu, 0u },
  { RKG_VID_JOB_ST_WRITE, 0x410u, 0u }, { RKG_VID_JOB_ST_WRITE, 0x414u, 0u },
};
static const RKG_VID_JOB_DESC TestJobV121 = {
  TestJobV121Fixed, 5u, NULL, 0u, 0x400u, 0x4E4u, 0x31u, 0xFFFFFFFFu, 0x1u, 0x0u, 0x0u, RKG_VID_JOB_DUMP_FIRST_DEC,
  0x0E4u, 0x0003F434u, 0u,
};
static const RKG_VID_JOB_STEP TestJobJpgdFixed[1] = {
  { RKG_VID_JOB_ST_WRITE, 0x008u, 0u },
};
static const RKG_VID_JOB_DESC TestJobJpgd = {
  TestJobJpgdFixed, 1u, NULL, 0u, 0u, 0x004u, 0x0Du, 0xFFFFFFFFu, 0x1u, 0x0u, 0x0u, RKG_VID_JOB_DUMP_FIRST_DEC,
  0x004u, 0x0001009Eu, 0x00004000u,
};

// 填 Count 条连续写表（Reg = 4 × 下标，值 = 下标），回生成的跳过笔数并把最后一笔（启动笔）放进 Last
static uint32_t
TestJobUserRun (const RKG_VID_JOB_DESC *D, const RKG_VID_REG_ENTRY *Ent, uint32_t Count, RKG_VID_JOB_STEP *Last)
{
  RKG_VID_JOB_STEP St;
  uint32_t         N = RkgVidJobSteps(D, Count);
  uint32_t         I;
  uint32_t         Skips = 0u;

  for (I = 0u; I < N; I++) {
    (void)RkgVidJobStep(D, I, Ent, Count, &St);
    if (St.Kind == RKG_VID_JOB_ST_SKIP) {
      Skips++;
    }
  }
  memset(Last, 0, sizeof(*Last));
  (void)RkgVidJobStep(D, N - 1u, Ent, Count, Last);
  return Skips;
}

void
TestVidJobUserStart (void)
{
  static const uint32_t V121In[5] = { 0x0003F435u, 0xFFFFFFFFu, 0x00000000u, 0x00000400u, 0x80000001u };
  static const uint32_t V121Out[5] = { 0x0003F435u, 0x0003F435u, 0x00000031u, 0x00000431u, 0x00000031u };
  static const uint32_t JpgIn[4] = { 0x0001009Eu, 0xFFFFFFFFu, 0x00000000u, 0x00000002u };
  static const uint32_t JpgOut[4] = { 0x0001009Fu, 0x0001009Fu, 0x0000000Du, 0x0000000Fu };
  RKG_VID_REG_ENTRY Ent[107];
  RKG_VID_JOB_STEP  St;
  RKG_VID_JOB_STEP  Last;
  char              Buf[RKG_VID_JOB_DUMP_LINE_MAX];
  uint32_t          I;
  uint32_t          K;
  uint32_t          Skips;
  uint32_t          Bad;

  Section("VID-ENG-JOB user start register and after-job soft reset");

  // 1. 三个现有描述：没有启动寄存器的用户值、不补软复位
  Check(RkgVidJobVdec0.StartUserReg == RKG_VID_JOB_NO_USER_START && RkgVidJobVdec0.AfterResetIfClear == 0u &&
        RkgVidJobAv1.StartUserReg == RKG_VID_JOB_NO_USER_START && RkgVidJobAv1.AfterResetIfClear == 0u &&
        RkgVidJobVenc.StartUserReg == RKG_VID_JOB_NO_USER_START && RkgVidJobVenc.AfterResetIfClear == 0u &&
        RKG_VID_JOB_NO_USER_START == 0xFFFFu && RKG_VID_JOB_ST_SKIP == 3u,
        "vdec0, AV1 and encoder core 0 take no user value for the start register (0xffff) and never add a soft "
        "reset after a job; the skip step kind is 3");

  // 2. VDPU121：107 条，第 57 条是 0x0E4（值 0x0003F435）→ 114 笔，第 62 笔是跳过笔，最后一笔 0x4E4 ← 0x0003F435
  for (I = 0u; I < 107u; I++) {
    Ent[I].Reg = (uint16_t)(4u * I);
    Ent[I].Flags = 0u;
    Ent[I].Value = I;
  }
  Ent[57].Value = 0x0003F435u;
  Skips = TestJobUserRun(&TestJobV121, Ent, 107u, &Last);
  Check(Ent[57].Reg == 0x0E4u && RkgVidJobSteps(&TestJobV121, 107u) == 114u && Skips == 1u &&
        RkgVidJobStep(&TestJobV121, 62u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_SKIP &&
        St.Off == 0x4E4u && St.Val == 0x0003F435u &&
        Last.Kind == RKG_VID_JOB_ST_WRITE && Last.Off == 0x4E4u && Last.Val == 0x0003F435u,
        "VDPU121, 107 entries with 0x0e4 = 0x0003f435: 114 steps (5 fixed + 107 + barrier + start), step 63 is the "
        "only skip step, the last step writes 0x4e4 <- 0x0003f435");
  Check(RkgVidJobStep(&TestJobV121, 61u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x4E0u && St.Val == 56u &&
        RkgVidJobStep(&TestJobV121, 63u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x4E8u && St.Val == 58u &&
        RkgVidJobStep(&TestJobV121, 112u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_BARRIER,
        "VDPU121: the entries on both sides of the skip step are still written at their own step numbers, and the "
        "barrier is the step before the start step");
  Bad = 0u;
  for (K = 0u; K < 5u; K++) {
    Ent[57].Value = V121In[K];
    if (TestJobUserRun(&TestJobV121, Ent, 107u, &Last) != 1u || Last.Off != 0x4E4u || Last.Val != V121Out[K]) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "VDPU121 start write = (user & 0x0003f434) | 0x31: user 0x0003f435 / 0xffffffff / 0 / 0x400 / 0x80000001 "
        "-> 0x0003f435 / 0x0003f435 / 0x31 / 0x431 / 0x31 (reference script)");

  // 3. 没有 0x0E4 条目：没有跳过笔，启动笔写 0x31
  Ent[57].Reg = 0x0E8u;
  Ent[57].Value = 0x0003F435u;
  Skips = TestJobUserRun(&TestJobV121, Ent, 107u, &Last);
  Check(Skips == 0u && Last.Off == 0x4E4u && Last.Val == 0x31u &&
        RkgVidJobStep(&TestJobV121, 62u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE,
        "VDPU121 without a 0x0e4 entry: no skip step and the start step writes 0x31");

  // 4. 两条 0x0E4（0x400、0x10000）：都是跳过笔，取最后一条 → 0x00010031
  Ent[57].Reg = 0x0E4u;
  Ent[57].Value = 0x00000400u;
  Ent[100].Reg = 0x0E4u;
  Ent[100].Value = 0x00010000u;
  Skips = TestJobUserRun(&TestJobV121, Ent, 107u, &Last);
  Check(Skips == 2u && Last.Off == 0x4E4u && Last.Val == 0x00010031u &&
        RkgVidJobStep(&TestJobV121, 105u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_SKIP,
        "VDPU121 with two 0x0e4 entries (0x400 then 0x10000): both are skip steps and the start step takes the last "
        "one: 0x00010031");

  // 5. 补写行：跳过笔写成 "skip [0x4e4] 0x00000400"（第 63 笔在第 8 行）
  Ent[100].Reg = (uint16_t)(4u * 100u);
  Ent[100].Value = 100u;
  memset(Buf, 0, sizeof(Buf));
  Check(RkgVidJobDumpLine(&TestJobV121, 7u, Ent, 107u, Buf, (uint32_t)sizeof(Buf)) != 0u &&
        strstr(Buf, "skip [0x4e4] 0x00000400") != NULL && strstr(Buf, "[0x4e8] <- 0x0000003a") != NULL,
        "replay line 8 shows the skip step as \"skip [0x4e4] 0x00000400\" and the next entry as a normal write");

  // 6. rkjpegd：17 条，第 1 条是 0x004 → 20 笔，启动笔 0x004 ← (值 & 0x0001009E) | 0x0D
  for (I = 0u; I < 17u; I++) {
    Ent[I].Reg = (uint16_t)(4u * I);
    Ent[I].Flags = 0u;
    Ent[I].Value = I;
  }
  Bad = 0u;
  for (K = 0u; K < 4u; K++) {
    Ent[1].Value = JpgIn[K];
    if (TestJobUserRun(&TestJobJpgd, Ent, 17u, &Last) != 1u || Last.Off != 0x004u || Last.Val != JpgOut[K] ||
        RkgVidJobStep(&TestJobJpgd, 2u, Ent, 17u, &St) != 1u || St.Kind != RKG_VID_JOB_ST_SKIP) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgVidJobSteps(&TestJobJpgd, 17u) == 20u,
        "rkjpegd, 17 entries: 20 steps, the 0x004 entry is a skip step and the start write is "
        "0x0001009f / 0x0001009f / 0x0d / 0x0f for user 0x0001009e / 0xffffffff / 0 / 2 (reference script)");

  // 7. 作业后补软复位：掩码 0x4000（bit14 soft_rest_rdy）为 0 时补；掩码为 0 时从不补
  Check(RkgVidJobAfterReset(&TestJobJpgd, 0x200u) == 1u && RkgVidJobAfterReset(&TestJobJpgd, 0x4200u) == 0u &&
        RkgVidJobAfterReset(&TestJobJpgd, 0u) == 1u && RkgVidJobAfterReset(&TestJobJpgd, 0x4000u) == 0u,
        "rkjpegd after-job soft reset (mask 0x4000): status 0x200 / 0x4200 / 0 / 0x4000 -> 1 / 0 / 1 / 0");
  Check(RkgVidJobAfterReset(&TestJobV121, 0u) == 0u && RkgVidJobAfterReset(&TestJobV121, 0xFFFFFFFFu) == 0u &&
        RkgVidJobAfterReset(&RkgVidJobVdec0, 0x00000107u) == 0u && RkgVidJobAfterReset(&RkgVidJobAv1, 0u) == 0u &&
        RkgVidJobAfterReset(&RkgVidJobVenc, 0x00000001u) == 0u,
        "mask 0 never asks for a soft reset: VDPU121 with 0 / 0xffffffff, vdec0 with the board's completion 0x107, "
        "AV1 and encoder core 0");
}

// =====================================================================================================================
// VID-ENG-JOB vdp121（VDPU121 的两份作业描述与开关 VideoLegacyClrCache，header-only video_v121_calc.h）：两份描述只差
//   清缓存那一笔（5 笔固定段是 114 笔、4 笔是 113 笔，用户条目 107 条 = 单元 4 的全部可写偏移）；启动寄存器 0x0E4 的
//   用户条目是跳过笔，启动笔写 (用户值 & 0x0003F434) | 0x31；结束掩码 0x3370（完成位、错误位与 bit9 之并，不含 bit0）、错误
//   掩码 0x3160、硬件超时 bit13。判定五档取 video_v121_calc.h 的定义。节点表里 VDPU121 是主引擎、接在编码节点之后，
//   vdec1 在运行时仍是节点 1 的第二引擎、不占节点序。
//   期望值由 video_wtab.h 的单元 4 可写表与固定笔按启动寄存器规则推出；VDPU121 还没有在开发板上跑过作业，
//   没有实测读数。真实输入：用户条目的偏移取 video_wtab.h 的单元 4 可写表（0x0C8～0x278，去掉 0x0DC 与 0x0E8），
//   结构与判定取驱动自己的定义，不是系统或硬件传入的结构
// =====================================================================================================================
void
TestVidJobVdp121 (void)
{
  RKG_VID_REG_ENTRY   Ent[107];
  RKG_VID_JOB_STEP    St;
  RKG_VID_JOB_STEP    St2;
  RKG_VID_JOB_JUDGE   J;
  RKG_VID_NODE_TABLE  Tab;
  RKG_VID_NODE_TABLE  TabAv1;
  RKG_VID_NODE_TABLE  TabNo;
  uint32_t            Up[RKG_VID_ENGINE_SLOTS];
  uint32_t            Want[6] = { RKG_VID_JOB_DONE, RKG_VID_JOB_FAIL, RKG_VID_JOB_TIMEOUT, RKG_VID_JOB_NONE,
                                 RKG_VID_JOB_FAIL, RKG_VID_JOB_DONE };
  uint32_t            Status[6] = { 0x00000011u, 0x00000031u, 0x00002001u, 0x00000001u, 0x00000201u, 0x00000211u };
  uint32_t            StartAt = 0u;
  uint32_t            N;
  uint32_t            I;
  uint32_t            K;
  uint32_t            Bad;

  Section("VID-ENG-JOB vdp121");

  // 1. 用户条目：单元 4 的全部可写偏移，107 条，值 0；启动寄存器 0x0E4 那一条按用例改值
  K = 0u;
  for (I = 0x0C8u; I <= 0x278u; I += 4u) {
    if (I == 0x0DCu || I == 0x0E8u) {
      continue;                                    // 中断状态与软复位不在可写表里
    }
    Ent[K].Reg = (uint16_t)I;
    Ent[K].Flags = 0u;
    Ent[K].Value = 0u;
    if (I == 0x0E4u) {
      Ent[K].Value = 0x0003F435u;
      StartAt = K;
    }
    K++;
  }
  Check(K == 107u && Ent[StartAt].Reg == 0x0E4u && StartAt < 107u,
        "unit 4 has %u writable offsets from 0x0c8 to 0x278 (the interrupt and soft-reset registers are left out); "
        "the start register is entry %u", K, StartAt);

  // 2. 有清缓存的一份：114 笔；前五笔是固定段；启动寄存器那一条是跳过笔；最后一笔 0x4E4 ← 0x0003F435
  Check(RkgVidJobSteps(&RkgVidJobV121, 107u) == 114u &&
        RkgVidJobStep(&RkgVidJobV121, 0u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x4E4u && St.Val == 0u &&
        RkgVidJobStep(&RkgVidJobV121, 1u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x4E8u && St.Val == 1u &&
        RkgVidJobStep(&RkgVidJobV121, 2u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_DELAY && St.Val == 5u &&
        RkgVidJobStep(&RkgVidJobV121, 3u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x4DCu && St.Val == 0u &&
        RkgVidJobStep(&RkgVidJobV121, 4u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0xC10u && St.Val == 1u,
        "RkgVidJobV121 with 107 entries: 114 steps; the five fixed steps are 0x4e4 <- 0, 0x4e8 <- 1, 5 us, "
        "0x4dc <- 0, 0xc10 <- 1");
  Check(RkgVidJobStep(&RkgVidJobV121, 5u + StartAt, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_SKIP &&
        St.Off == 0x4E4u && St.Val == 0x0003F435u &&
        RkgVidJobStep(&RkgVidJobV121, 114u - 1u, Ent, 107u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x4E4u && St.Val == 0x0003F435u,
        "the 0x0e4 entry is a skip step at its own step number and the last step writes 0x4e4 <- (0x0003f435 & "
        "0x0003f434) | 0x31 = 0x0003f435");

  // 3. 没有清缓存的一份：113 笔；前四笔与上一份逐笔相同；用户条目与启动笔整体前移一笔
  Check(RkgVidJobSteps(&RkgVidJobV121NoClr, 107u) == 113u && RkgVidJobV121NoClr.FixedCount == 4u &&
        RkgVidJobV121.FixedCount == 5u,
        "RkgVidJobV121NoClr with the same 107 entries: 113 steps (the clear-cache write is left out)");
  Bad = 0u;
  for (I = 0u; I < 4u; I++) {
    if (RkgVidJobStep(&RkgVidJobV121NoClr, I, Ent, 107u, &St2) == 0u ||
        RkgVidJobStep(&RkgVidJobV121, I, Ent, 107u, &St) == 0u ||
        St2.Kind != St.Kind || St2.Off != St.Off || St2.Val != St.Val) {
      Bad++;
    }
  }
  for (I = 5u; I < 114u; I++) {
    if (RkgVidJobStep(&RkgVidJobV121NoClr, I - 1u, Ent, 107u, &St2) == 0u ||
        RkgVidJobStep(&RkgVidJobV121, I, Ent, 107u, &St) == 0u || St2.Kind != St.Kind || St2.Off != St.Off ||
        St2.Val != St.Val) {
      Bad++;
    }
  }
  Check(RkgVidJobStep(&RkgVidJobV121NoClr, 113u - 1u, Ent, 107u, &St2) == 1u && St2.Off == 0x4E4u &&
        St2.Val == 0x0003F435u && Bad == 0u,
        "RkgVidJobV121NoClr writes the same four fixed steps, the same user entries and the same start step, shifted "
        "one step earlier (no 0xc10 step); %u differences", Bad);

  // 4. 判定六档：0x11 完成、0x31 失败、0x2001 硬件超时、0x01 不结束；0x201（只有片中断，ISR 已关解码时钟）判失败、
  //    0x211（完成位与片中断同在）判完成。错误掩码照厂商不含 bit9
  Bad = 0u;
  for (I = 0u; I < 6u; I++) {
    if (RkgVidJobJudge(&RkgVidJobV121, Status[I], 0u, &J) != Want[I]) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgVidJobV121.EndMask == 0x00003370u && RkgVidJobV121.DoneBit == 0x00000010u &&
        RkgVidJobV121.ErrMask == 0x00003160u && RkgVidJobV121.TimeoutBit == 0x00002000u &&
        RkgVidJobV121NoClr.EndMask == 0x00003370u,
        "status 0x11 / 0x31 / 0x2001 / 0x01 / 0x201 / 0x211 -> done / fail / timeout / none / fail / done; the end "
        "mask is 0x3370 (done, errors and the slice bit 9), the error mask 0x3160 and the hardware timeout bit 0x2000");

  // 5. 两份描述的其余字段：没有地址高半、不补软复位、启动寄存器与掩码
  Check(RkgVidJobV121.HighOf == NULL && RkgVidJobV121.HighCount == 0u && RkgVidJobV121.UserBase == 0x400u &&
        RkgVidJobV121.StartUserReg == 0x0E4u && RkgVidJobV121.StartUserMask == 0x0003F434u &&
        RkgVidJobV121.StartOff == 0x4E4u && RkgVidJobV121.StartVal == 0x00000031u &&
        RkgVidJobV121.AfterResetIfClear == 0u && RkgVidJobV121NoClr.AfterResetIfClear == 0u &&
        RkgVidJobV121NoClr.StartUserReg == 0x0E4u,
        "no address high halves, the user window prefix is 0x400, the start register 0x0e4 takes user bits "
        "0x0003f434 and the start write carries 0x31; neither description asks for an after-job soft reset");

  // 6. 开关 VideoLegacyClrCache：值不存在或 1 用 RkgVidJobV121，0 用 NoClr，其它值按 1 并要一行 W
  {
    static const uint32_t Have[5] = { 0u, 1u, 1u, 1u, 1u };
    static const uint32_t Value[5] = { 0u, 0u, 1u, 2u, 0xFFFFFFFFu };
    static const uint32_t WantOn[5] = { 1u, 0u, 1u, 1u, 1u };
    static const uint32_t WantWarn[5] = { 0u, 0u, 0u, 1u, 1u };

    Bad = 0u;
    for (I = 0u; I < 5u; I++) {
      uint32_t Warn = 0u;
      uint32_t On = RkgVidV121ClrCachePlan(Have[I], Value[I], &Warn);

      if (On != WantOn[I] || Warn != WantWarn[I]) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "VideoLegacyClrCache: absent -> on, 0 -> off, 1 -> on, 2 -> on (warn), 0xffffffff -> on (warn); "
          "%u differences", Bad);
  }

  // 7. 节点表：vdec0、AV1、编码核 0 与 VDPU121 都在运行时节点 1～4 依次是 VDPU381、VDPU981、VEPU580、VDPU121
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  Up[RKG_VID_ENGINE_VDPU121] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 5u && Tab.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 && Tab.Node[2].Name == RKG_VID_NODE_NAME_VDPU981 &&
        Tab.Node[3].Name == RKG_VID_NODE_NAME_VEPU580 && Tab.Node[4].Name == RKG_VID_NODE_NAME_VDPU121 &&
        Tab.Node[4].EngIx == RKG_VID_ENGINE_VDPU121 && Tab.Node[4].Unit == RKG_VID_SUB_UNIT_VDPU121 &&
        Tab.Node[4].Set == (1u << RKG_VID_ENGINE_VDPU121) &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDPU121) == 4u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_VDPU121) == RKG_VID_SUB_UNIT_VDPU121,
        "%u nodes: 1 %s, 2 %s, 3 %s, 4 %s (unit %u); VDPU121 answers node 4 and unit 4",
        N, RkgVidNodeNameText(Tab.Node[1].Name), RkgVidNodeNameText(Tab.Node[2].Name),
        RkgVidNodeNameText(Tab.Node[3].Name), RkgVidNodeNameText(Tab.Node[4].Name), Tab.Node[4].Unit);

  // 8. 同上但 AV1 没有起来：VDPU121 前移到节点 3
  Up[RKG_VID_ENGINE_AV1] = 0u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &TabAv1);
  Check(N == 4u && TabAv1.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 &&
        TabAv1.Node[2].Name == RKG_VID_NODE_NAME_VEPU580 && TabAv1.Node[3].Name == RKG_VID_NODE_NAME_VDPU121 &&
        TabAv1.Node[3].Unit == RKG_VID_SUB_UNIT_VDPU121 &&
        RkgVidJobNodeOfEngine(&TabAv1, RKG_VID_ENGINE_VDPU121) == 3u,
        "AV1 down: %u nodes, VDPU121 moves to node 3 (unit %u)", N, TabAv1.Node[3].Unit);

  // 9. VDPU121 没有上电：节点数与节点序与起点相同（vdec0、AV1、编码核 0 三个主引擎是节点 1～3）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  Up[RKG_VID_ENGINE_VENC0] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &TabNo);
  Check(N == 4u && TabNo.Node[1].Name == RKG_VID_NODE_NAME_VDPU381 && TabNo.Node[2].Name == RKG_VID_NODE_NAME_VDPU981 &&
        TabNo.Node[3].Name == RKG_VID_NODE_NAME_VEPU580 && TabNo.Node[4].Unit == 0u &&
        RkgVidJobNodeOfEngine(&TabNo, RKG_VID_ENGINE_VDPU121) == RKG_VID_NODE_3D &&
        RkgVidJobUnitOfEngine(&TabNo, RKG_VID_ENGINE_VDPU121) == 0u,
        "VDPU121 down: %u nodes, the same order as before (VDPU381, VDPU981, VEPU580); VDPU121 answers node 0 and "
        "unit 0", N);

  // 10. vdec1 与 VDPU121 都在运行：vdec1 是节点 1 的第二引擎、不占节点序，VDPU121 的节点序与第 7 条相同
  Up[RKG_VID_ENGINE_VDEC1] = 1u;
  Up[RKG_VID_ENGINE_VDPU121] = 1u;
  Up[RKG_VID_ENGINE_AV1] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 5u && Tab.Node[1].Set == ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)) &&
        Tab.Node[4].Name == RKG_VID_NODE_NAME_VDPU121 &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_VDPU121) == 4u,
        "vdec1 and VDPU121 up: %u nodes; vdec1 joins node 1's engine set (0x%x) and VDPU121 stays node 4", N,
        Tab.Node[1].Set);
}

// =====================================================================================================================
// VID-ENG-JOB jpgd（rkjpegd 的作业描述与完成判定，header-only video_jpgd_calc.h）：固定 1 笔 0x004 ← 0、17 条用户条目
//   （0x004～0x044 全部）、屏障、启动笔；启动寄存器 0x004 的用户条目是跳过笔，启动笔写 (用户值 & 0x0001009E) | 0x0D；
//   结束掩码 0x3E00（就绪位 bit9 与错误位 bit10～13）、错误掩码 0x3C00、硬件超时 bit12；作业完成而 bit14 为 0 时补一次
//   软复位。期望值由 video_wtab.h 的单元 5 可写表与固定笔按启动寄存器规则推出；rkjpegd 还没有在开发板
//   上跑过作业，没有实测读数。真实输入：17 条用户条目的偏移是单元 5 的全部可写段（video_wtab.h
//   的同一段），值与判定取驱动自己的定义，不是系统或硬件传入的结构
// =====================================================================================================================
void
TestVidJobJpgd (void)
{
  static const uint32_t StartIn[5] = { 0x0001009Eu, 0xFFFFFFFFu, 0x00000000u, 0x00000002u, 0x00000020u };
  static const uint32_t StartOut[5] = { 0x0001009Fu, 0x0001009Fu, 0x0000000Du, 0x0000000Fu, 0x0000000Du };
  static const uint32_t JudgeIn[8] = { 0x00000340u, 0x00004340u, 0x00000B40u, 0x00001140u,
                                       0x00001340u, 0x00002140u, 0x00000540u, 0x00000140u };
  static const uint32_t JudgeWant[8] = { RKG_VID_JOB_DONE, RKG_VID_JOB_DONE, RKG_VID_JOB_FAIL, RKG_VID_JOB_TIMEOUT,
                                         RKG_VID_JOB_TIMEOUT, RKG_VID_JOB_FAIL, RKG_VID_JOB_FAIL, RKG_VID_JOB_NONE };
  static const uint32_t SoftIn[2] = { 0x00000340u, 0x00004340u };
  static const uint32_t SoftWant[2] = { 1u, 0u };
  RKG_VID_REG_ENTRY   Ent[17];
  RKG_VID_JOB_STEP    St;
  RKG_VID_JOB_STEP    Last;
  RKG_VID_JOB_JUDGE   J;
  uint32_t            I;
  uint32_t            K;
  uint32_t            Skips;
  uint32_t            Bad;

  Section("VID-ENG-JOB jpgd");

  // 1. 描述的字段：固定 1 笔 0x004 ← 0、没有地址高半、用户段前缀 0、启动笔与掩码、三张掩码、补软复位的掩码
  Check(RkgVidJobJpgd.FixedCount == 1u && RkgVidJobJpgd.Fixed != NULL && RkgVidJobJpgd.Fixed[0].Kind == RKG_VID_JOB_ST_WRITE &&
        RkgVidJobJpgd.Fixed[0].Off == 0x004u && RkgVidJobJpgd.Fixed[0].Val == 0u &&
        RkgVidJobJpgd.HighOf == NULL && RkgVidJobJpgd.HighCount == 0u && RkgVidJobJpgd.UserBase == 0u &&
        RkgVidJobJpgd.StartUserReg == 0x004u && RkgVidJobJpgd.StartUserMask == 0x0001009Eu &&
        RkgVidJobJpgd.StartOff == 0x004u && RkgVidJobJpgd.StartVal == 0x0000000Du &&
        RkgVidJobJpgd.EndMask == 0x00003E00u && RkgVidJobJpgd.DoneBit == 0x00000200u &&
        RkgVidJobJpgd.ErrMask == 0x00003C00u && RkgVidJobJpgd.TimeoutBit == 0x00001000u &&
        RkgVidJobJpgd.AfterResetIfClear == 0x00004000u && RkgVidJobJpgd.DumpFirst == RKG_VID_JOB_DUMP_FIRST_DEC,
        "RkgVidJobJpgd: one fixed step 0x004 <- 0, no address high halves, user window prefix 0, the start register "
        "0x004 takes user bits 0x0001009e and the start write carries 0x0d; end mask 0x00003e00, done bit 0x200, error "
        "mask 0x00003c00, timeout bit 0x1000; an after-job soft reset when bit 14 is clear");

  // 2. 17 条用户条目（0x004～0x044，值取下标，0x004 置 0x0001009E）：20 笔；第一笔 0x004 ← 0；0x004 的条目是跳过笔；
  //    最后一笔 0x004 ← 0x0001009F
  for (I = 0u; I < 17u; I++) {
    Ent[I].Reg = (uint16_t)(0x004u + 4u * I);
    Ent[I].Flags = 0u;
    Ent[I].Value = I;
  }
  Ent[0].Value = 0x0001009Eu;
  Skips = TestJobUserRun(&RkgVidJobJpgd, Ent, 17u, &Last);
  Check(RkgVidJobSteps(&RkgVidJobJpgd, 17u) == 20u && Skips == 1u &&
        RkgVidJobStep(&RkgVidJobJpgd, 0u, Ent, 17u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x004u && St.Val == 0u &&
        RkgVidJobStep(&RkgVidJobJpgd, 1u, Ent, 17u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_SKIP &&
        St.Off == 0x004u && St.Val == 0x0001009Eu &&
        RkgVidJobStep(&RkgVidJobJpgd, 18u, Ent, 17u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_BARRIER &&
        Last.Kind == RKG_VID_JOB_ST_WRITE && Last.Off == 0x004u && Last.Val == 0x0001009Fu,
        "17 entries (0x004-0x044): 20 steps; step 1 writes 0x004 <- 0, the 0x004 entry is the only skip step, step 19 "
        "is the barrier and the start step writes 0x004 <- 0x0001009f");

  // 3. 两侧的条目仍按各自的笔号写出（第 2 条 0x008、第 17 条 0x044）
  Check(RkgVidJobStep(&RkgVidJobJpgd, 2u, Ent, 17u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x008u && St.Val == 1u &&
        RkgVidJobStep(&RkgVidJobJpgd, 17u, Ent, 17u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x044u && St.Val == 16u,
        "the entries on both sides of the skip step are still written at their own step numbers (0x008 <- 1, "
        "0x044 <- 16)");

  // 4. 启动笔的五种用户值
  Bad = 0u;
  for (K = 0u; K < 5u; K++) {
    Ent[0].Value = StartIn[K];
    if (TestJobUserRun(&RkgVidJobJpgd, Ent, 17u, &Last) != 1u || Last.Off != 0x004u || Last.Val != StartOut[K] ||
        RkgVidJobStep(&RkgVidJobJpgd, 1u, Ent, 17u, &St) != 1u || St.Kind != RKG_VID_JOB_ST_SKIP) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "start write = (user & 0x0001009e) | 0x0d: user 0x0001009e / 0xffffffff / 0 / 2 / 0x20 -> 0x0001009f / "
        "0x0001009f / 0x0d / 0x0f / 0x0d (reference script; bit 5 is the soft reset enable, outside 0x0001009e, so a "
        "user value of 0x20 starts as 0x0d)");

  // 5. 没有 0x004 条目：没有跳过笔，启动笔写 0x0D
  Ent[0].Reg = 0x048u;
  Skips = TestJobUserRun(&RkgVidJobJpgd, Ent, 17u, &Last);
  Check(Skips == 0u && Last.Off == 0x004u && Last.Val == 0x0000000Du &&
        RkgVidJobStep(&RkgVidJobJpgd, 1u, Ent, 17u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE,
        "without a 0x004 entry: no skip step and the start step writes 0x0d");
  Ent[0].Reg = 0x004u;
  Ent[0].Value = 0x00000020u;

  // 6. 判定八档：0x340、0x4340 完成；0xB40、0x2140、0x540 失败；0x1140、0x1340 超时；0x140 不结束
  Bad = 0u;
  for (K = 0u; K < 8u; K++) {
    memset(&J, 0, sizeof(J));
    if (RkgVidJobJudge(&RkgVidJobJpgd, JudgeIn[K], 0u, &J) != JudgeWant[K]) {
      Bad++;
    }
    if (JudgeIn[K] == 0x00000140u && J.Watched != 0u) {
      Bad++;                                        /* 只有 bit6（原始中断）与 bit8：不结束 */
    }
  }
  Check(Bad == 0u,
        "status 0x340 / 0x4340 -> done; 0xb40 / 0x2140 / 0x540 -> fail; 0x1140 / 0x1340 -> timeout; 0x140 -> no verdict "
        "(bit 6 and bit 8 are outside the end mask)");

  // 7. 页错误与总线错优先于状态读数：同一个 0x340，故障位非 0 时判故障
  Check(RkgVidJobJudge(&RkgVidJobJpgd, 0x00000340u, RKG_VID_MMU_INT_BOTH, &J) == RKG_VID_JOB_FAULT &&
        J.Verdict == RKG_VID_JOB_FAULT,
        "no job verdict is taken from a status word while the IOMMU reports a page fault or a bus error");

  // 8. 作业后补软复位：0x340（bit14 为 0）要补，0x4340（bit14 置起）不补
  Bad = 0u;
  for (K = 0u; K < 2u; K++) {
    if (RkgVidJobAfterReset(&RkgVidJobJpgd, SoftIn[K]) != SoftWant[K]) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgVidJobAfterReset(&RkgVidJobJpgd, 0u) == 1u &&
        RkgVidJobAfterReset(&RkgVidJobJpgd, 0x00004000u) == 0u,
        "after-job soft reset (mask 0x4000): status 0x340 -> 1, 0x4340 -> 0, 0 -> 1, 0x4000 -> 0");
}

// =====================================================================================================================
// VID-ENG-JOB jpege（VEPU121 的两份作业描述、判定与结果换算，header-only video_jpege_calc.h）：写表取单元 6 的真实
//   规模 184 条（可写偏移 0x000～0x2DC 各一条，其余 183 条值为 0）；0x19C 置寄存器映像基准表的基准值 0x04407860
//   （1920×1080、NV12：宏块高 68、宏块宽 120、帧类型 0、格式 2，与 VID-ENG-VALID jpege 段的同一张基准表）。
//   判定的状态读数与结果换算的寄存器读数按 video_jpege_calc.h 的定义推出（位定义来自厂商
//   mpp_vepu2.c 的位定义）
// =====================================================================================================================
void
TestVidJobJpege (void)
{
  static const uint32_t StartIn[5] = { 0x04407860u, 0x01107860u, 0x0801FF60u, 0xFFFFFFFFu, 0x0440786Fu };
  static const uint32_t StartOut[5] = { 0x04407861u, 0x01107861u, 0x0801FF61u, 0x1FF1FFF1u, 0x04407861u };
  static const uint32_t JudgeIn[13] = { 0x00001403u, 0x00011405u, 0x00011407u, 0x00001421u, 0x00001423u,
                                        0x00001441u, 0x00001443u, 0x00001461u, 0x00001411u, 0x00001431u,
                                        0x00001409u, 0x00001401u, 0u };
  static const uint32_t JudgeWant[13] = { RKG_VID_JOB_DONE, RKG_VID_JOB_DONE, RKG_VID_JOB_DONE, RKG_VID_JOB_DONE,
                                          RKG_VID_JOB_DONE, RKG_VID_JOB_TIMEOUT, RKG_VID_JOB_TIMEOUT,
                                          RKG_VID_JOB_TIMEOUT, RKG_VID_JOB_FAIL, RKG_VID_JOB_FAIL,
                                          RKG_VID_JOB_NONE, RKG_VID_JOB_NONE, RKG_VID_JOB_NONE };
  static const uint32_t SnapD4[4] = { 0x00093A40u, 0x00000008u, 0u, 0x00400000u };
  static const uint32_t SnapA0[4] = { 0u, 0x12345678u, 0u, 0u };
  static const uint32_t SnapSt[4] = { 0x00001403u, 0x00011405u, 0x00001421u, 0x00001421u };
  RKG_VID_REG_ENTRY   Ent[184];
  RKG_VID_JOB_STEP    St;
  RKG_VID_JOB_STEP    Last;
  RKG_VID_JOB_STEP    LastNoClr;
  RKG_VID_JOB_JUDGE   J;
  rkgpu_video_enc_result Res;
  uint32_t            I;
  uint32_t            K;
  uint32_t            Skips;
  uint32_t            Bad;

  Section("VID-ENG-JOB jpege");

  // 1. 两份描述的字段：固定笔 2 / 1 笔、没有地址高半、用户段前缀 0、启动笔与掩码、三张掩码、补写限次取解码的、
  //    不补软复位。四核共用同一份，换核的基址由引擎描述的窗口回调给
  Check(RkgVidJobJpege.FixedCount == 2u && RkgVidJobJpege.Fixed != NULL &&
        RkgVidJobJpege.Fixed[0].Kind == RKG_VID_JOB_ST_WRITE && RkgVidJobJpege.Fixed[0].Off == 0xC10u &&
        RkgVidJobJpege.Fixed[0].Val == 1u &&
        RkgVidJobJpege.Fixed[1].Kind == RKG_VID_JOB_ST_WRITE && RkgVidJobJpege.Fixed[1].Off == 0x19Cu &&
        RkgVidJobJpege.Fixed[1].Val == 0x20u &&
        RkgVidJobJpegeNoClr.FixedCount == 1u && RkgVidJobJpegeNoClr.Fixed != NULL &&
        RkgVidJobJpegeNoClr.Fixed[0].Kind == RKG_VID_JOB_ST_WRITE && RkgVidJobJpegeNoClr.Fixed[0].Off == 0x19Cu &&
        RkgVidJobJpegeNoClr.Fixed[0].Val == 0x20u &&
        RkgVidJobJpege.HighOf == NULL && RkgVidJobJpege.HighCount == 0u && RkgVidJobJpege.UserBase == 0u &&
        RkgVidJobJpegeNoClr.HighOf == NULL && RkgVidJobJpegeNoClr.HighCount == 0u && RkgVidJobJpegeNoClr.UserBase == 0u,
        "RkgVidJobJpege: two fixed writes 0xc10 <- 1 and 0x19c <- 0x20; RkgVidJobJpegeNoClr: only 0x19c <- 0x20 "
        "(the clear-cache write is the one the VideoJpegeClrCache switch drops); no address high halves, user "
        "window prefix 0");
  Check(RkgVidJobJpege.StartUserReg == 0x19Cu && RkgVidJobJpege.StartUserMask == 0x1FF1FFF0u &&
        RkgVidJobJpege.StartOff == 0x19Cu && RkgVidJobJpege.StartVal == 1u &&
        RkgVidJobJpege.EndMask == 0x76u && RkgVidJobJpege.DoneBit == 0x26u &&
        RkgVidJobJpege.ErrMask == 0x50u && RkgVidJobJpege.TimeoutBit == 0x40u &&
        RkgVidJobJpege.AfterResetIfClear == 0u && RkgVidJobJpege.DumpFirst == RKG_VID_JOB_DUMP_FIRST_DEC &&
        RkgVidJobJpegeNoClr.StartUserReg == RkgVidJobJpege.StartUserReg &&
        RkgVidJobJpegeNoClr.StartUserMask == RkgVidJobJpege.StartUserMask &&
        RkgVidJobJpegeNoClr.EndMask == RkgVidJobJpege.EndMask &&
        RkgVidJobJpegeNoClr.DoneBit == RkgVidJobJpege.DoneBit &&
        RkgVidJobJpegeNoClr.ErrMask == RkgVidJobJpege.ErrMask &&
        RkgVidJobJpegeNoClr.DumpFirst == RkgVidJobJpege.DumpFirst,
        "start register 0x19c takes user bits 0x1ff1fff0 (mb height [28:20], mb width [16:8], frame type [7:6], "
        "format [5:4]) and the start write carries bit0; end mask 0x76, done bit 0x26 (bit1 frame, bit2 slice or "
        "bit5 buffer full), error mask 0x50 (bit4 bus error or bit6 timeout), timeout bit 0x40; no after-job soft "
        "reset, dump limit 16 for both");

  // 2. 184 条用户条目（0x000～0x2DC，值 0；0x19C 置 0x04407860）：RkgVidJobJpege 188 笔；前两笔 0xC10 ← 1、
  //    0x19C ← 0x20；0x19C 的条目是跳过笔（笔号 103 与下标一一对应）；最后一笔 0x19C ← 0x04407861
  for (I = 0u; I < 184u; I++) {
    Ent[I].Reg = (uint16_t)(4u * I);
    Ent[I].Flags = 0u;
    Ent[I].Value = 0u;
  }
  Ent[0x19Cu / 4u].Value = 0x04407860u;
  Check(RkgVidJobSteps(&RkgVidJobJpege, 184u) == 188u && RkgVidJobSteps(&RkgVidJobJpegeNoClr, 184u) == 187u &&
        RkgVidJobSteps(&RkgVidJobJpege, 0u) == 4u && RkgVidJobSteps(&RkgVidJobJpegeNoClr, 0u) == 3u,
        "step count = fixed + entries + barrier + start: 188 with the clear-cache write, 187 without it "
        "(184 entries of the unit-6 table), 4 and 3 for an empty table");
  Skips = TestJobUserRun(&RkgVidJobJpege, Ent, 184u, &Last);
  Check(Skips == 1u && Last.Kind == RKG_VID_JOB_ST_WRITE && Last.Off == 0x19Cu && Last.Val == 0x04407861u &&
        RkgVidJobStep(&RkgVidJobJpege, 0u, Ent, 184u, &St) == 1u && St.Off == 0xC10u && St.Val == 1u &&
        RkgVidJobStep(&RkgVidJobJpege, 1u, Ent, 184u, &St) == 1u && St.Off == 0x19Cu && St.Val == 0x20u &&
        RkgVidJobStep(&RkgVidJobJpege, 2u, Ent, 184u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == 0x000u && St.Val == 0u &&
        RkgVidJobStep(&RkgVidJobJpege, 105u, Ent, 184u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_SKIP &&
        St.Off == 0x19Cu && St.Val == 0x04407860u &&
        RkgVidJobStep(&RkgVidJobJpege, 186u, Ent, 184u, &St) == 1u && St.Kind == RKG_VID_JOB_ST_BARRIER,
        "184 entries: 188 steps; steps 1 and 2 write 0xc10 <- 1 and 0x19c <- 0x20, entry 0x19c is the only skip "
        "step (step 106, at its own index), step 187 is the barrier and the start step writes 0x19c <- 0x04407861");

  // 3. NoClr 与带清缓存那份的逐笔对应：第 I 笔与它的第 I + 1 笔相同（少了 0xC10 一笔，其余一笔不差）
  Bad = 0u;
  for (I = 0u; I < 187u; I++) {
    RKG_VID_JOB_STEP A;
    RKG_VID_JOB_STEP B;

    (void)RkgVidJobStep(&RkgVidJobJpegeNoClr, I, Ent, 184u, &A);
    (void)RkgVidJobStep(&RkgVidJobJpege, I + 1u, Ent, 184u, &B);
    if (A.Kind != B.Kind || A.Off != B.Off || A.Val != B.Val) {
      Bad++;
    }
  }
  (void)TestJobUserRun(&RkgVidJobJpegeNoClr, Ent, 184u, &LastNoClr);
  Check(Bad == 0u && LastNoClr.Kind == Last.Kind && LastNoClr.Off == Last.Off && LastNoClr.Val == Last.Val &&
        RkgVidJobStep(&RkgVidJobJpegeNoClr, 0u, Ent, 184u, &St) == 1u && St.Off == 0x19Cu && St.Val == 0x20u,
        "all 187 steps of RkgVidJobJpegeNoClr equal steps 2 to 188 of RkgVidJobJpege (no 0xc10 write), the start "
        "step is the same 0x19c <- 0x04407861");

  // 4. 启动笔的五种用户值：只取宏块高、宏块宽、帧类型与格式位，bit0 恒置
  Bad = 0u;
  for (K = 0u; K < 5u; K++) {
    Ent[0x19Cu / 4u].Value = StartIn[K];
    if (TestJobUserRun(&RkgVidJobJpege, Ent, 184u, &Last) != 1u || Last.Off != 0x19Cu || Last.Val != StartOut[K] ||
        RkgVidJobStep(&RkgVidJobJpege, 105u, Ent, 184u, &St) != 1u || St.Kind != RKG_VID_JOB_ST_SKIP) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "start write = (user & 0x1ff1fff0) | 1: user 0x04407860 / 0x01107860 / 0x0801ff60 / 0xffffffff / 0x0440786f "
        "-> 0x04407861 / 0x01107861 / 0x0801ff61 / 0x1ff1fff1 / 0x04407861 (reference script; bit0 and bit3 and the "
        "undefined high bits stay out)");
  Ent[0x19Cu / 4u].Value = 0x04407860u;

  // 5. 没有 0x19C 条目：没有跳过笔，启动笔写 1
  Ent[0x19Cu / 4u].Reg = 0x2E0u;
  Skips = TestJobUserRun(&RkgVidJobJpege, Ent, 184u, &Last);
  Check(Skips == 0u && Last.Off == 0x19Cu && Last.Val == 1u,
        "without a 0x19c entry (the offset moved to 0x2e0): no skip step and the start step writes 1");
  Ent[0x19Cu / 4u].Reg = 0x19Cu;
  Ent[0x19Cu / 4u].Value = 0x04407860u;

  // 6. 判定十三档（含开发板实测缓冲满读数 0x00001421）：0x1403、0x11405、0x11407、0x1421、0x1423 完成（帧完成、片完
  //    成与纯缓冲满均按完成回写结果环且不复位引擎，错误掩码 0x50 内无置起位）；0x1441、0x1443、0x1461 硬件超时；
  //    0x1411、0x1431（总线错单独或伴随缓冲满）失败；0x1409、0x1401 仅有 bit0 或 bit3（熔丝）、0 不结束，等待软件超时
  Bad = 0u;
  for (K = 0u; K < 13u; K++) {
    memset(&J, 0, sizeof(J));
    if (RkgVidJobJudge(&RkgVidJobJpege, JudgeIn[K], 0u, &J) != JudgeWant[K]) {
      Bad++;
    }
    if ((JudgeIn[K] == 0x00001409u || JudgeIn[K] == 0x00001401u || JudgeIn[K] == 0u) && J.Watched != 0u) {
      Bad++;                                        /* 不结束的三档：读数与 0x76 相与为 0 */
    }
    if (JudgeWant[K] == RKG_VID_JOB_DONE && (J.DoneAlso == 0u || J.FailBits != 0u)) {
      Bad++;                                        /* 完成的五档：就绪位置起且错误掩码 0x50 内没有位 */
    }
    if (JudgeWant[K] == RKG_VID_JOB_FAIL && J.FailBits != 0x10u) {
      Bad++;                                        /* 总线错两档：FailBits 为 0x10 */
    }
  }
  Check(Bad == 0u,
        "status 0x1403 / 0x11405 / 0x11407 / 0x1421 (board buffer-full) / 0x1423 -> done without engine reset; "
        "0x1441 / 0x1443 / 0x1461 -> timeout; 0x1411 / 0x1431 -> fail (bus error bit4); "
        "0x1409 / 0x1401 / 0 -> no verdict (bit0 raw and bit3 fuse are outside the end mask)");

  // 7. 页错误与总线错优先于状态读数：0x1403 与 0x1421 在 IOMMU 故障位非 0 时均判故障
  Check(RkgVidJobJudge(&RkgVidJobJpege, 0x00001403u, RKG_VID_MMU_INT_BOTH, &J) == RKG_VID_JOB_FAULT &&
        J.Verdict == RKG_VID_JOB_FAULT &&
        RkgVidJobJudge(&RkgVidJobJpege, 0x00001421u, RKG_VID_MMU_INT_BOTH, &J) == RKG_VID_JOB_FAULT &&
        J.Verdict == RKG_VID_JOB_FAULT,
        "no job verdict is taken from a status word while the IOMMU reports a page fault or a bus error");

  // 8. 作业后不补软复位：任意状态读数都回 0（AfterResetIfClear = 0）
  Check(RkgVidJobAfterReset(&RkgVidJobJpege, 0x00001403u) == 0u && RkgVidJobAfterReset(&RkgVidJobJpege, 0u) == 0u &&
        RkgVidJobAfterReset(&RkgVidJobJpege, 0xFFFFFFFFu) == 0u &&
        RkgVidJobAfterReset(&RkgVidJobJpegeNoClr, 0x00001403u) == 0u,
        "no after-job soft reset for any status (the mask is 0; VEPU121 has no soft-reset ready bit)");

  // 9. 结果换算（含开发板实测缓冲满读数 0x1B4 = 0x00001421、BsBytes = 524288）：Status 取 ISR 存的 0x1B4、BsBytes 是
  //    0x0D4 除以 8、BsPtr 是 0x0D4、EncState 是 0x1A0，其余五项恒 0；未读到时寄存器各字段全 0、ReadOk 0，判定与栅栏号
  //    仍然填写
  Bad = 0u;
  for (K = 0u; K < 4u; K++) {
    memset(&Res, 0, sizeof(Res));
    RkgVidJpeResultFill(&Res, 7u + K, RKG_VID_JOB_DONE, 1u, &SnapSt[K], SnapD4[K], SnapA0[K]);
    if (Res.Status != SnapSt[K] || Res.BsBytes != SnapD4[K] / 8u || Res.BsPtr != SnapD4[K] || Res.EncState != SnapA0[K] ||
        Res.BsHigh != 0u || Res.SseLow != 0u || Res.QpSum != 0u || Res.BusStatus != 0u || Res.Slices != 0u ||
        Res.ReadOk != 1u || Res.UserSeq != 0u || Res.Fence != 7u + K || Res.Verdict != RKG_VID_JOB_DONE ||
        Res.Size != sizeof(rkgpu_video_enc_result) || Res.Version != RKGPU_VIDEO_ENC_RESULT_VERSION) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "0x0d4 0x00093a40 / 0x1a0 0 / 0x1b4 0x1403 -> Status 0x1403, BsBytes 75592 (0x00093a40 >> 3), BsPtr "
        "0x00093a40, EncState 0, ReadOk 1; 0x0d4 8 / 0x1a0 0x12345678 / 0x1b4 0x11405 -> BsBytes 1, EncState "
        "0x12345678; 0x0d4 0 / 0x1b4 0x1421 and board buffer-full 0x0d4 0x00400000 / 0x1b4 0x1421 -> BsBytes 0 and "
        "524288 with Verdict DONE; BsHigh, SseLow, QpSum, BusStatus and Slices are always 0");
  memset(&Res, 0, sizeof(Res));
  RkgVidJpeResultFill(&Res, 9u, RKG_VID_JOB_TIMEOUT, 0u, &SnapSt[0], SnapD4[0], SnapA0[0]);
  Check(Res.Status == 0u && Res.BsBytes == 0u && Res.BsPtr == 0u && Res.EncState == 0u && Res.ReadOk == 0u &&
        Res.Fence == 9u && Res.Verdict == RKG_VID_JOB_TIMEOUT,
        "not read (the core is no longer running or the window is not mapped): the register fields are all 0 and "
        "ReadOk is 0, while the verdict and the fence are still filled (the user waits for this sequence)");
  memset(&Res, 0, sizeof(Res));
  RkgVidJpeResultFill(&Res, 10u, RKG_VID_JOB_FAIL, 1u, NULL, 8u, 0u);
  Check(Res.Status == 0u && Res.ReadOk == 0u && Res.BsBytes == 0u,
        "no ISR copy (IsrStatus NULL): the same all-zero item with ReadOk 0, the DPC never saw a claim");

  // 10. 开发板实测缓冲满作业（栅栏 101、0x1B4 = 0x00001421、0x0D4 = 0x00400000）：判为完成且回写状态与 BsBytes 524288
  memset(&J, 0, sizeof(J));
  memset(&Res, 0, sizeof(Res));
  RkgVidJpeResultFill(&Res, 101u, RkgVidJobJudge(&RkgVidJobJpege, 0x00001421u, 0u, &J), 1u, &SnapSt[3], SnapD4[3], 0u);
  Check(J.Verdict == RKG_VID_JOB_DONE && J.FailBits == 0u && Res.Fence == 101u && Res.Verdict == RKG_VID_JOB_DONE &&
        Res.Status == 0x00001421u && Res.BsBytes == 524288u && Res.BsPtr == 0x00400000u && Res.ReadOk == 1u,
        "board buffer-full job 101 (0x1b4 0x00001421, 0x0d4 0x00400000) -> verdict DONE, Status 0x00001421, BsBytes "
        "524288, ReadOk 1 without engine reset");
}

// =====================================================================================================================
// VID-ENG-JOB encresult（编码作业的结果读回与 Escape 0xE0A，header-only rk3588gpu_wddm.h）。
//   结果环的写入、覆盖、按用户序号查找、"填一项"、"按出参容量交给调用方"与 Escape 的定位链都是共享头里的纯函数：驱动
//   （vid_resring.c 的 RkgVidEncResPut/Get/Purge、video_venc_hw.c 的 RkgVidVencResultSnap、escape.c 的 RkgEscVideoEncResult）
//   与这里走同一份。环本身（槽位、游标、锁）在驱动里；本组用例用两个环模拟两个编码上下文，销毁那个上下文就是清掉它的
//   槽——与进程销毁的清队列（RkgVidEncResPurge）对槽做的同一件事。
//   真实输入：编码核在开发板上跑过作业——状态段的九个读数取开发板实测的一帧（176×144 的 H.264 IDR、CQP 30：0x02C
//   0x1、0x4000 233、0x402C 码流起点加 233、0x400C 2970 = 30 × 99 个宏块；探针不打印 0x4004、0x4008、0x4020、0x4030、
//   0x4034，这五个取其形状的对 0 值），另有 0、0xFFFFFFFF 与按状态段含义取的几位非零值三类；
//   0x02C 按厂商内核的十位逐位、组合与"只有 bit2 没有 bit0"输入；0x4000 取 0、容量减参数集长度
//   与超过容量（容量由库的布局给出，内核只原样记录）；0x402C 取带溢出位（bit0）与不带的两种。八个分块计数还没有
//   开发板实测值（1920×1080 的 IDR 一帧按宏块数 8160 与设想的分级块数取 8160、0、0、0、0、0x1FE0、0x7F、0x1）。
//   判据见 docs/video/encode/kernel/reference.md 的"作业结果的读回"与诊断类 Escape 的 reference.md 的 0xE0A 一节。
// =====================================================================================================================

void
TestVidEncResult (void)
{
  rkgpu_video_enc_result A[RKGPU_VENC_RESULT_RING];
  rkgpu_video_enc_result B[RKGPU_VENC_RESULT_RING];
  rkgpu_video_enc_result Item;
  rkgpu_video_enc_result Got;
  RKG_VID_JOB_JUDGE      Jd;
  uint32_t               Raw[RKGPU_VENC_RAW_COUNT];
  uint32_t               HeadA = 0u;
  uint32_t               CountA = 0u;
  uint32_t               HeadB = 0u;
  uint32_t               CountB = 0u;
  uint32_t               I;
  uint32_t               N;
  uint32_t               Hits;
  uint32_t               Bad;

  Section("VID-ENG-JOB encresult");
  memset(A, 0, sizeof(A));
  memset(B, 0, sizeof(B));
  memset(&Item, 0, sizeof(Item));
  memset(&Got, 0, sizeof(Got));
  memset(&Jd, 0, sizeof(Jd));
  memset(Raw, 0, sizeof(Raw));

  // 1. 常量：环 16 项、一项 96 字节（版本 3）、十七个读数；出参里的判定值与驱动内部的判定结果是同一个数（驱动另有 C_ASSERT）
  Check(RKGPU_VENC_RESULT_RING == 16u && sizeof(rkgpu_video_enc_result) == 96u && RKGPU_VENC_RAW_COUNT == 17u &&
        RKGPU_VIDEO_ENC_RESULT_V2_SIZE == 64u,
        "the ring holds 16 items of 96 bytes; one item carries seventeen register readings and the version 2 layout "
        "is 64 bytes");
  Check(RKGPU_VID_ENC_RD_NONE == RKG_VID_JOB_NONE && RKGPU_VID_ENC_RD_DONE == RKG_VID_JOB_DONE &&
        RKGPU_VID_ENC_RD_FAIL == RKG_VID_JOB_FAIL && RKGPU_VID_ENC_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT &&
        RKGPU_VID_ENC_RD_FAULT == RKG_VID_JOB_FAULT,
        "the verdict in an item is the driver's own verdict value: none, done, fail, timeout, page fault");

  // 2. 写入三项：游标前进、没有覆盖；按用户序号命中给整块；未命中时出参一个字节都不动；Out 为 NULL 也能查。
  //    第 2～7 段的用户序号与栅栏号取同一个值，只看环的游标与查找；按序号而不按栅栏号认作业的用例在第 12 段
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    RkgpuVencResultFill(&Item, 10u + I, RKG_VID_JOB_DONE, 1u, Raw);
    if (RkgpuVencResultRingPut(A, &HeadA, &CountA, 10u + I, &Item) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u && HeadA == 3u && CountA == 3u && A[0].Fence == 10u && A[1].Fence == 11u && A[2].Fence == 12u &&
        A[0].UserSeq == 10u && A[2].UserSeq == 12u,
        "three writes move the head to 3, the count to 3, and none of them overwrites; the ring holds 10, 11, 12");
  memset(&Got, 0, sizeof(Got));
  Check(RkgpuVencResultRingFind(A, HeadA, CountA, 11u, &Got) == 1u && Got.Fence == 11u && Got.Size == 96u &&
        Got.Version == RKGPU_VIDEO_ENC_RESULT_VERSION,
        "sequence 11 is found and the whole item is copied out (Size 96, version %u)", RKGPU_VIDEO_ENC_RESULT_VERSION);
  Got.Fence = 0xDEADBEEFu;
  Check(RkgpuVencResultRingFind(A, HeadA, CountA, 13u, &Got) == 0u && Got.Fence == 0xDEADBEEFu,
        "sequence 13 was never written: no hit and the caller's buffer is untouched");
  Check(RkgpuVencResultRingFind(A, HeadA, CountA, 12u, NULL) == 1u &&
        RkgpuVencResultRingFind(A, HeadA, CountA, 99u, NULL) == 0u,
        "a NULL out parameter answers hit or miss the same way");

  // 3. 乱序写入与查找：环按写入次序存，查找扫全部已写的项，与序号的大小次序无关
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  {
    static const uint32_t Order[5] = { 42u, 7u, 900u, 8u, 41u };

    for (I = 0u; I < 5u; I++) {
      RkgpuVencResultFill(&Item, Order[I], RKG_VID_JOB_DONE, 0u, NULL);
      RkgpuVencResultRingPut(A, &HeadA, &CountA, Order[I], &Item);
    }
    Hits = 0u;
    for (I = 0u; I < 5u; I++) {
      if (RkgpuVencResultRingFind(A, HeadA, CountA, Order[I], NULL) == 1u) {
        Hits++;
      }
    }
  }
  Check(Hits == 5u && RkgpuVencResultRingFind(A, HeadA, CountA, 43u, NULL) == 0u,
        "five sequences written out of order (42, 7, 900, 8, 41) are all found and 43 is not among them");

  // 4. 第 17 项覆盖第 1 项：满环之后每写一项丢最旧的一项，已写入的项数停在 16、游标回绕
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  for (I = 0u; I < RKGPU_VENC_RESULT_RING; I++) {
    RkgpuVencResultFill(&Item, 100u + I, RKG_VID_JOB_DONE, 1u, Raw);
    RkgpuVencResultRingPut(A, &HeadA, &CountA, 100u + I, &Item);
  }
  Check(HeadA == 0u && CountA == 16u && RkgpuVencResultRingFind(A, HeadA, CountA, 100u, NULL) == 1u,
        "sixteen writes fill the ring, the head wraps to 0, and sequence 100 (the first) is still there");
  RkgpuVencResultFill(&Item, 116u, RKG_VID_JOB_FAIL, 1u, Raw);
  Check(RkgpuVencResultRingPut(A, &HeadA, &CountA, 116u, &Item) == 1u && HeadA == 1u && CountA == 16u,
        "the 17th write reports an overwrite, the head moves to 1 and the count stays at 16");
  Check(RkgpuVencResultRingFind(A, HeadA, CountA, 100u, NULL) == 0u &&
        RkgpuVencResultRingFind(A, HeadA, CountA, 101u, NULL) == 1u &&
        RkgpuVencResultRingFind(A, HeadA, CountA, 116u, NULL) == 1u,
        "the 17th item overwrote the oldest (sequence 100): 101..116 are still found, 100 is gone");
  Hits = 0u;
  for (I = 101u; I <= 116u; I++) {
    if (RkgpuVencResultRingFind(A, HeadA, CountA, I, NULL) == 1u) {
      Hits++;
    }
  }
  Check(Hits == 16u, "exactly the sixteen most recent sequences (101..116) are in the ring");

  // 5. 同一序号写了两次（用户态重复用了一个序号）：查找给最近的一项
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  RkgpuVencResultFill(&Item, 7u, RKG_VID_JOB_FAIL, 1u, Raw);
  RkgpuVencResultRingPut(A, &HeadA, &CountA, 7u, &Item);
  RkgpuVencResultFill(&Item, 7u, RKG_VID_JOB_DONE, 1u, Raw);
  RkgpuVencResultRingPut(A, &HeadA, &CountA, 7u, &Item);
  Check(RkgpuVencResultRingFind(A, HeadA, CountA, 7u, &Got) == 1u && Got.Verdict == RKG_VID_JOB_DONE,
        "sequence 7 written twice (fail then done) answers with the newest item");

  // 6. 游标坏掉时按整环看，不越界：头与计数都是 0xFFFFFFFF 也照常给结论
  memset(A, 0, sizeof(A));
  for (I = 0u; I < RKGPU_VENC_RESULT_RING; I++) {
    A[I].UserSeq = 500u + I;
  }
  Check(RkgpuVencResultRingFind(A, 0xFFFFFFFFu, 0xFFFFFFFFu, 505u, NULL) == 1u &&
        RkgpuVencResultRingFind(A, 0xFFFFFFFFu, 0xFFFFFFFFu, 999u, NULL) == 0u,
        "a corrupted head and count (0xffffffff) are clamped to the whole ring: sequence 505 is found, 999 is not");

  // 7. 两个上下文各一个环。销毁其中一个（清掉它的槽：与进程销毁的清队列对槽做的同一件事）之后它的一项查不到、
  //    另一个上下文的一项照旧查得到——环随上下文销毁释放，不跨上下文复用
  memset(A, 0, sizeof(A));
  memset(B, 0, sizeof(B));
  HeadA = 0u;
  CountA = 0u;
  HeadB = 0u;
  CountB = 0u;
  RkgpuVencResultFill(&Item, 21u, RKG_VID_JOB_DONE, 1u, Raw);
  RkgpuVencResultRingPut(A, &HeadA, &CountA, 21u, &Item);
  RkgpuVencResultFill(&Item, 22u, RKG_VID_JOB_TIMEOUT, 1u, Raw);
  RkgpuVencResultRingPut(B, &HeadB, &CountB, 22u, &Item);
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  Check(RkgpuVencResultRingFind(A, HeadA, CountA, 21u, NULL) == 0u &&
        RkgpuVencResultRingFind(B, HeadB, CountB, 22u, NULL) == 1u && B[0].Verdict == RKG_VID_JOB_TIMEOUT,
        "context A destroyed: its sequence 21 is gone from its ring while context B's sequence 22 (timeout) is "
        "untouched");

  // 8. 填一项（版本 3）：读到十七个读数时原样进字段；没有读（ReadOk = 0）时十七个数都是 0、ReadOk = 0，判定与栅栏号照样填；
  //    用户序号在填一项时为 0（写进环时才填）。
  //    真实输入取开发板实测的一帧（176×144 的 H.264 IDR、CQP 30）：Status 0x1（完成位）、BsBytes 233、
  //    BsPtr = 码流起点 0x10200000 + 233、QpSum 2970（30 × 99 个宏块）；探针不打印的 0x4004、0x4008、0x4020、0x4030、
  //    0x4034 取其形状的 0。八个分块计数还没有开发板实测值：1920×1080 的 IDR 一帧按宏块数 8160 与设想的分级块数取。
  Raw[RKGPU_VENC_RAW_STATUS]   = 0x00000001u;
  Raw[RKGPU_VENC_RAW_BSBYTES]  = 233u;
  Raw[RKGPU_VENC_RAW_BSHIGH]   = 0u;
  Raw[RKGPU_VENC_RAW_SSELOW]   = 0u;
  Raw[RKGPU_VENC_RAW_QPSUM]    = 2970u;
  Raw[RKGPU_VENC_RAW_ENCSTATE] = 0u;
  Raw[RKGPU_VENC_RAW_BSPTR]    = 0x102000E9u;
  Raw[RKGPU_VENC_RAW_BUSSTAT]  = 0u;
  Raw[RKGPU_VENC_RAW_SLICES]   = 0u;
  Raw[RKGPU_VENC_RAW_PNUM_P64] = 8160u;
  Raw[RKGPU_VENC_RAW_PNUM_P32] = 0u;
  Raw[RKGPU_VENC_RAW_PNUM_P16] = 0u;
  Raw[RKGPU_VENC_RAW_PNUM_P8]  = 0u;
  Raw[RKGPU_VENC_RAW_PNUM_I32] = 0u;
  Raw[RKGPU_VENC_RAW_PNUM_I16] = 0x1FE0u;
  Raw[RKGPU_VENC_RAW_PNUM_I8]  = 0x7Fu;
  Raw[RKGPU_VENC_RAW_PNUM_I4]  = 0x1u;
  RkgpuVencResultFill(&Got, 77u, RKG_VID_JOB_FAIL, 1u, Raw);
  Check(Got.Size == 96u && Got.Version == 3u && Got.Fence == 77u && Got.Verdict == RKG_VID_JOB_FAIL &&
        Got.Status == 0x00000001u && Got.BsBytes == 233u && Got.BsPtr == 0x102000E9u && Got.QpSum == 2970u &&
        Got.BsHigh == 0u && Got.SseLow == 0u && Got.EncState == 0u && Got.BusStatus == 0u && Got.Slices == 0u &&
        Got.ReadOk == 1u && Got.UserSeq == 0u,
        "a read item keeps all nine status readings verbatim (the board frame: 0x02c 0x1, 0x4000 233, 0x402c "
        "0x102000e9, 0x400c 2970), version 3, 96 bytes, and the user sequence stays 0 until the item is put into a ring");
  Check(Got.PnumP64 == 8160u && Got.PnumP32 == 0u && Got.PnumP16 == 0u && Got.PnumP8 == 0u && Got.PnumI32 == 0u &&
        Got.PnumI16 == 0x1FE0u && Got.PnumI8 == 0x7Fu && Got.PnumI4 == 1u,
        "the eight block counters of 0x4100..0x411c are stored as read (8160, 0, 0, 0, 0, 0x1fe0, 0x7f, 1; the kernel "
        "takes no masks, the encoder library does)");
  RkgpuVencResultFill(&Got, 78u, RKG_VID_JOB_FAIL, 0u, NULL);
  Check(Got.Fence == 78u && Got.Verdict == RKG_VID_JOB_FAIL && Got.ReadOk == 0u && Got.Status == 0u &&
        Got.BsBytes == 0u && Got.BsPtr == 0u && Got.Slices == 0u && Got.Size == 96u && Got.Version == 3u &&
        Got.PnumP64 == 0u && Got.PnumP32 == 0u && Got.PnumP16 == 0u && Got.PnumP8 == 0u && Got.PnumI32 == 0u &&
        Got.PnumI16 == 0u && Got.PnumI8 == 0u && Got.PnumI4 == 0u,
        "not read (the encoder was off or the window was not mapped): all seventeen readings are 0 and ReadOk is 0, "
        "the fence and the verdict are still filled");

  // 9. 状态读数的真实输入：0x02C 的每一位、组合、只有 bit2 没有 bit0；0x4000 的 0 / 容量减参数集长度 / 超过容量；
  //    0x402C 的溢出位。判定由 RkgVidJobJudge（编码核的作业描述）给，环里存的是它的结论与 0x02C 的原值（内核不解释 0x4000）
  {
    static const uint32_t ErrBit[6] = { RKG_VID_VENC_ST_OVFL, RKG_VID_VENC_ST_BRSP, RKG_VID_VENC_ST_WBUS,
                                        RKG_VID_VENC_ST_RBUS, RKG_VID_VENC_ST_WDG, RKG_VID_VENC_ST_LKTERR };
    static const uint32_t BsCase[3] = { 0u, 0x0000FFC0u, 0x00010001u };   /* 0、容量减参数集、超过 64 KiB */

    Bad = 0u;
    for (N = 0u; N < 6u; N++) {
      uint32_t Stat = RKG_VID_VENC_ST_DONE | ErrBit[N];
      uint32_t Want = (ErrBit[N] == RKG_VID_VENC_ST_WDG) ? RKG_VID_JOB_TIMEOUT : RKG_VID_JOB_FAIL;

      if (RkgVidJobJudge(&RkgVidJobVenc, Stat, 0u, &Jd) != Want) {
        Bad++;
      }
      Raw[RKGPU_VENC_RAW_STATUS] = Stat;
      RkgpuVencResultFill(&Got, 90u + N, (uint32_t)Jd.Verdict, 1u, Raw);
      if (Got.Status != Stat || Got.Verdict != Want) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "each error bit of 0x02c (bit4 overflow, bit5 bus full, bit6 write bus, bit7 read bus, bit9 link error) is a "
          "failure and bit8 (watchdog) a timeout; the ring stores that verdict and the raw 0x02c");
    Check(RkgVidJobJudge(&RkgVidJobVenc, 0u, 0u, &Jd) == RKG_VID_JOB_NONE &&
          RkgVidJobJudge(&RkgVidJobVenc, RKG_VID_VENC_ST_SAFE, 0u, &Jd) == RKG_VID_JOB_NONE &&
          RkgVidJobJudge(&RkgVidJobVenc, 0xFFFFFFFFu, 0u, &Jd) == RKG_VID_JOB_TIMEOUT,
          "0x02c = 0 and 0x02c = 4 (only the safe-clear bit, no done bit) give no verdict; 0xffffffff is a timeout");
    Bad = 0u;
    for (N = 0u; N < 3u; N++) {
      Raw[RKGPU_VENC_RAW_BSBYTES] = BsCase[N];
      Raw[RKGPU_VENC_RAW_BSPTR] = (N == 2u) ? 0x004BF001u : 0x004BF000u;
      RkgpuVencResultFill(&Got, 95u + N, RKG_VID_JOB_DONE, 1u, Raw);
      if ((Got.BsBytes != BsCase[N]) || ((Got.BsPtr & 1u) != ((N == 2u) ? 1u : 0u))) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "0x4000 = 0, capacity minus the parameter sets and one past it are recorded verbatim; 0x402c keeps the "
          "overflow bit (the kernel does not interpret either, the encoder library does)");
  }

  // 10. Escape 0xE0A 的定位链（共享头的纯函数）：没带句柄 / 句柄不对 / 别的设备 → 1；不是视频上下文 → 2；
  //     不是编码单元 → 3（单元先于序号判）；用户序号 0 → 4；全部通过 → 0
  Check(RKGPU_VENC_ESC_OK == 0u && RKGPU_VENC_ESC_CTX == 1u && RKGPU_VENC_ESC_VIDEO == 2u &&
        RKGPU_VENC_ESC_UNIT == 3u && RKGPU_VENC_ESC_SEQ == 4u && RKGPU_VENC_ESC_COUNT == 5u,
        "the five outcomes of the positioning chain are 0 to 4");
  {
    static const struct {
      uint32_t CtxOk;
      uint32_t Video;
      uint32_t Unit;
      uint64_t Seq;
      uint32_t Want;
    } Case[9] = {
      { 0u, 1u, 3u, 1u, RKGPU_VENC_ESC_CTX },     /* 没带 hContext、句柄魔数不对、或别的设备的上下文 */
      { 1u, 0u, 3u, 1u, RKGPU_VENC_ESC_VIDEO },   /* 普通（非视频）上下文 */
      { 1u, 1u, 1u, 1u, RKGPU_VENC_ESC_UNIT },    /* vdec0（单元 1）的上下文 */
      { 1u, 1u, 2u, 1u, RKGPU_VENC_ESC_UNIT },    /* AV1（单元 2）的上下文 */
      { 1u, 1u, 0u, 1u, RKGPU_VENC_ESC_UNIT },    /* 节点序超出节点表：单元号 0，不是编码 */
      { 1u, 1u, 3u, 0u, RKGPU_VENC_ESC_SEQ },     /* 用户序号 0 = 提交时不取结果 */
      { 1u, 1u, 2u, 0u, RKGPU_VENC_ESC_UNIT },    /* 单元先于序号判：两个都不对时报单元 */
      { 1u, 1u, 3u, 1u, RKGPU_VENC_ESC_OK },
      { 1u, 1u, 3u, 0x100000000ull, RKGPU_VENC_ESC_OK },   /* 序号是 64 位：低 32 位为 0 不算 0 */
    };

    Bad = 0u;
    for (N = 0u; N < (uint32_t)(sizeof(Case) / sizeof(Case[0])); N++) {
      if (RkgpuVencResultEscWhy(Case[N].CtxOk, Case[N].Video, Case[N].Unit, Case[N].Seq) != Case[N].Want) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "the positioning chain: no hContext / bad handle / another device first, then not a video context, then not "
          "the encoder unit (before the sequence), then sequence 0; unit 3 with a non-zero 64-bit sequence is "
          "accepted");
  }
  Check(RKG_VID_SUB_UNIT_VEPU580 == 3u &&
        RkgpuVencResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VEPU580, 1u) == RKGPU_VENC_ESC_OK,
        "unit 3 (VEPU580) reaches the result ring");
  Check(RKG_VID_SUB_UNIT_VEPU121 == 6u &&
        RkgpuVencResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VEPU121, 1u) == RKGPU_VENC_ESC_OK &&
        RkgpuVencResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VEPU121, 0u) == RKGPU_VENC_ESC_SEQ &&
        RkgpuVencResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_RGA3, 1u) == RKGPU_VENC_ESC_UNIT,
        "unit 6 (VEPU121) reaches the result ring the same way as unit 3 (the two encode units; sequence 0 is still "
        "refused after the unit check) and unit 7 (RGA3) is still refused");

  // 11. 分发出参门槛：0xE0A 的最小出参是 64 字节，判据就是分发层那一句"缓冲总长 − 32 < RkgpuEscOutMin(码, 版本, 码表值)"。
  //     三个字面长度：88 字节的缓冲去掉 32 字节信封只剩 56，分发层就拒（回 STATUS_BUFFER_TOO_SMALL 并写一行 W，
  //     处理函数里的同一分支是防御）；96 字节恰好剩 64，放行。4、5 两版的最小出参都是 64（该码的版面没变）。
  Check(RKGPU_ESC_ARGS_OFFSET == 32u &&
        RkgpuEscOutMin(RKGPU_ESC_VIDEO_ENC_RESULT, RKGPU_WDDM_ABI_VERSION, 64u) == 64u &&
        RkgpuEscOutMin(RKGPU_ESC_VIDEO_ENC_RESULT, RKGPU_WDDM_ABI_VERSION_4, 64u) == 64u,
        "0xE0A asks for 64 bytes of out data after the 32-byte header on both ABI 5 and ABI 4");
  Check(88u - RKGPU_ESC_ARGS_OFFSET < RkgpuEscOutMin(RKGPU_ESC_VIDEO_ENC_RESULT, RKGPU_WDDM_ABI_VERSION, 64u) &&
        96u - RKGPU_ESC_ARGS_OFFSET >= RkgpuEscOutMin(RKGPU_ESC_VIDEO_ENC_RESULT, RKGPU_WDDM_ABI_VERSION, 64u),
        "an 88-byte envelope leaves 56 bytes and is refused before the handler (STATUS_BUFFER_TOO_SMALL); "
        "96 bytes leave exactly 64 and pass");

  // 12. 按用户序号认作业，不按栅栏号：三帧在途、完成次序与提交次序不同，用户态按各自的序号取，每一次都拿到自己
  //     那一帧；按栅栏号的数值去查一律查不到。用户序号 0 的作业照写进环，但 0xE0A 在查找之前就拒绝序号 0，取不到
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  {
    static const uint32_t DoneFence[3] = { 32u, 30u, 31u };                      /* 完成次序：第三、第一、第二帧 */
    static const uint64_t DoneSeq[3] = { 0x100000003ull, 0x100000001ull, 0x100000002ull };

    for (I = 0u; I < 3u; I++) {
      RkgpuVencResultFill(&Item, DoneFence[I], RKG_VID_JOB_DONE, 1u, Raw);
      RkgpuVencResultRingPut(A, &HeadA, &CountA, DoneSeq[I], &Item);
    }
    Bad = 0u;
    for (I = 0u; I < 3u; I++) {
      memset(&Got, 0, sizeof(Got));
      if (RkgpuVencResultRingFind(A, HeadA, CountA, 0x100000001ull + I, &Got) != 1u ||
          Got.Fence != 30u + I || Got.UserSeq != 0x100000001ull + I) {
        Bad++;
      }
      if (RkgpuVencResultRingFind(A, HeadA, CountA, 30u + I, NULL) != 0u) {
        Bad++;                                                                  /* 栅栏号不是查找的键 */
      }
    }
    Check(Bad == 0u,
          "three frames in flight complete out of order: each sequence (0x100000001..3) returns its own frame "
          "(fence 30..32), and the fence values themselves are not keys");
    RkgpuVencResultFill(&Item, 33u, RKG_VID_JOB_DONE, 1u, Raw);
    RkgpuVencResultRingPut(A, &HeadA, &CountA, 0u, &Item);
    Check(CountA == 4u && A[3].UserSeq == 0u && A[3].Fence == 33u &&
          RkgpuVencResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VEPU580, 0u) == RKGPU_VENC_ESC_SEQ,
          "a job submitted with sequence 0 still takes a ring slot, but 0xE0A refuses sequence 0 before the lookup");
  }

  // 13. 布局（版本 3）：0xE0A 的入参 16 字节（只发 8 字节栅栏号的旧调用方由分发层按入参长度拒绝），前 64 字节是版本 2
  //     的版面（UserSeq 在 56），八个分块计数在 64～92；编码提交的私有数据是 16400 字节的写表后接 8 字节的用户序号，
  //     共 16408 字节
  Check(sizeof(rkgpu_esc_video_enc_result_in) == 16u && offsetof(rkgpu_esc_video_enc_result_in, seq) == 0u &&
        offsetof(rkgpu_video_enc_result, UserSeq) == 56u && RKGPU_VIDEO_ENC_RESULT_VERSION == 3u &&
        offsetof(rkgpu_video_enc_result, PnumP64) == 64u && offsetof(rkgpu_video_enc_result, PnumP32) == 68u &&
        offsetof(rkgpu_video_enc_result, PnumP16) == 72u && offsetof(rkgpu_video_enc_result, PnumP8) == 76u &&
        offsetof(rkgpu_video_enc_result, PnumI32) == 80u && offsetof(rkgpu_video_enc_result, PnumI16) == 84u &&
        offsetof(rkgpu_video_enc_result, PnumI8) == 88u && offsetof(rkgpu_video_enc_result, PnumI4) == 92u &&
        sizeof(rkgpu_video_enc_result) == 96u,
        "0xE0A takes 16 bytes in (a 64-bit sequence at 0) and returns version 3: the version 2 layout up to the "
        "sequence at 56, then the eight block counters at 64..92 (PnumP64 64 ... PnumI4 92), 96 bytes");
  Check(sizeof(RKG_VID_SUB_ENC_PRIV) == 16408u && RKG_VID_SUB_ENC_PRIV_SIZE == 16408u &&
        offsetof(RKG_VID_SUB_ENC_PRIV, Table) == 0u && offsetof(RKG_VID_SUB_ENC_PRIV, UserSeq) == 16400u &&
        sizeof(RKG_VID_SUB_PRIV_VEPU580) == 16400u,
        "the encoder submission is the 16400-byte write table followed by the 8-byte user sequence (16408 bytes)");

  // 14. 单元 6（VEPU121）的结果换算与环（video_jpege_calc.h 的 RkgVidJpeResultFill）：
  //     Status 是 ISR 存下的 0x1B4、BsBytes 是 0x0D4 除以 8、BsPtr 是 0x0D4、EncState 是 0x1A0、其余五项恒 0。
  //     三档：核在运行且窗口已映射（换算出的项写进环，按提交时的用户序号取回）；核不在运行；窗口没有映射——后两档
  //     都按"没有读"填，判定与栅栏号照填、寄存器各字段为 0、ReadOk = 0（用户态等的是这个用户序号，环里不缺项）。
  //     寄存器读数与执行核的对应（0x0D4/0x1A0 从执行作业的那个核的基址读）在 video_jpege_hw.c 的
  //     RkgVidJpegeResultSnap 里，不链接进主机单测；这里以模拟读数走换算与环的同一份代码
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  {
    static const uint32_t D4[4] = { 0x00093A40u, 0x00000008u, 0x00000000u, 0x00400000u };
    static const uint32_t A0[4] = { 0x00000000u, 0x12345678u, 0x00000000u, 0x00000000u };
    static const uint32_t St[4] = { 0x00001403u, 0x00011405u, 0x00001411u, 0x00001421u };

    Bad = 0u;
    for (I = 0u; I < 4u; I++) {
      memset(&Item, 0, sizeof(Item));
      RkgVidJpeResultFill(&Item, 40u + I, (I == 2u) ? RKG_VID_JOB_FAIL : RKG_VID_JOB_DONE, 1u, &St[I], D4[I], A0[I]);
      RkgpuVencResultRingPut(A, &HeadA, &CountA, 0x200000000ull + I, &Item);
      if (Item.Status != St[I] || Item.BsBytes != D4[I] / 8u || Item.BsPtr != D4[I] || Item.EncState != A0[I] ||
          Item.BsHigh != 0u || Item.SseLow != 0u || Item.QpSum != 0u || Item.BusStatus != 0u || Item.Slices != 0u ||
          Item.ReadOk != 1u) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "core 2 running, the simulated window read gives 0x0d4 0x00093a40 / 0x1a0 0 / ISR 0x1b4 0x1403 -> BsBytes "
          "75592, Status 0x1403, BsPtr 0x00093a40, ReadOk 1; 0x0d4 8 / 0x1a0 0x12345678 / 0x1b4 0x11405 -> BsBytes 1, "
          "EncState 0x12345678; board buffer-full 0x0d4 0x00400000 / 0x1b4 0x1421 -> BsBytes 524288, Verdict DONE");
    memset(&Got, 0, sizeof(Got));
    Check(RkgpuVencResultRingFind(A, HeadA, CountA, 0x200000000ull, &Got) == 1u && Got.Status == 0x00001403u &&
          Got.BsBytes == 75592u && Got.BsPtr == 0x00093A40u && Got.EncState == 0u && Got.ReadOk == 1u &&
          Got.UserSeq == 0x200000000ull && Got.Fence == 40u && Got.Verdict == RKG_VID_JOB_DONE &&
          RkgpuVencResultRingFind(A, HeadA, CountA, 0x200000003ull, &Got) == 1u && Got.Status == 0x00001421u &&
          Got.BsBytes == 524288u && Got.BsPtr == 0x00400000u && Got.ReadOk == 1u && Got.Verdict == RKG_VID_JOB_DONE,
          "the ring item found by the submitted user sequence carries the converted unit-6 readings and the sequence "
          "as submitted, including the board buffer-full completion item");
    RkgVidJpeResultFill(&Item, 43u, RKG_VID_JOB_TIMEOUT, 0u, NULL, 0u, 0u);
    Check(Item.Fence == 43u && Item.Verdict == RKG_VID_JOB_TIMEOUT && Item.ReadOk == 0u && Item.Status == 0u &&
          Item.BsBytes == 0u && Item.BsPtr == 0u && Item.EncState == 0u,
          "core 2 not running (the executing core's running flag is false): the verdict is still filled, the register "
          "fields are 0 and ReadOk is 0");
    RkgVidJpeResultFill(&Item, 44u, RKG_VID_JOB_FAIL, 0u, NULL, 0u, 0u);
    Check(Item.Fence == 44u && Item.Verdict == RKG_VID_JOB_FAIL && Item.ReadOk == 0u && Item.Status == 0u &&
          Item.BsBytes == 0u && Item.EncState == 0u,
          "the 0xfdba0000 window is not mapped: the same no-read fill, the verdict is still filled (the item is never "
          "skipped, the user waits for this sequence)");
    Check(Item.Size == 96u && Item.Version == 3u && Item.PnumP64 == 0u && Item.PnumP32 == 0u && Item.PnumP16 == 0u &&
          Item.PnumP8 == 0u && Item.PnumI32 == 0u && Item.PnumI16 == 0u && Item.PnumI8 == 0u && Item.PnumI4 == 0u,
          "a unit 6 item is version 3 with the eight block counters 0 (VEPU121 does not count coding units)");
  }

  // 15. 0xE0A 的出参按容量写（共享头的 RkgpuVencResultEscOut）：容量不小于 96 时拷整项（版本 3、Size 96）；
  //     64～95 时只拷版本 2 的 64 字节、Version 2、Size 64，与版本 2 的项逐字节相同（只差 Version）；更小的容量一个
  //     字节都不写、返回 0（分发层按最小出参 64 已拒绝，这里是防御）。
  memset(&Item, 0, sizeof(Item));
  RkgpuVencResultFill(&Item, 501u, RKG_VID_JOB_DONE, 1u, Raw);
  Item.UserSeq = 0x100000001ull;
  {
    static const uint32_t Caps[4] = { 64u, 95u, 96u, 128u };
    rkgpu_video_enc_result Wide;
    uint8_t              Buf[128];
    uint32_t             K;

    for (K = 0u; K < 4u; K++) {
      memset(Buf, 0xA5, sizeof(Buf));
      Bad = 0u;
      if (Caps[K] < 96u) {
        if (RkgpuVencResultEscOut(Buf, Caps[K], &Item) != 64u) {
          Bad++;
        }
        memset(&Wide, 0, sizeof(Wide));
        memcpy(&Wide, Buf, 64u);
        if (Wide.Size != 64u || Wide.Version != 2u || Wide.Fence != 501u || Wide.Verdict != RKG_VID_JOB_DONE ||
            Wide.Status != Item.Status || Wide.BsBytes != Item.BsBytes || Wide.BsHigh != Item.BsHigh ||
            Wide.SseLow != Item.SseLow || Wide.QpSum != Item.QpSum || Wide.EncState != Item.EncState ||
            Wide.BsPtr != Item.BsPtr || Wide.BusStatus != Item.BusStatus || Wide.Slices != Item.Slices ||
            Wide.ReadOk != Item.ReadOk || Wide.UserSeq != Item.UserSeq || Buf[64] != 0xA5u) {
          Bad++;
        }
      } else {
        if (RkgpuVencResultEscOut(Buf, Caps[K], &Item) != 96u) {
          Bad++;
        }
        memset(&Wide, 0, sizeof(Wide));
        memcpy(&Wide, Buf, 96u);
        if (memcmp(&Wide, &Item, 96u) != 0 || Buf[96] != 0xA5u) {
          Bad++;
        }
      }
      Check(Bad == 0u,
            "an out capacity of %u bytes gets %s (version %u, Size %u): the 64-byte path is the version 2 layout "
            "byte for byte and leaves the rest of the buffer untouched",
            (unsigned)Caps[K], (Caps[K] < 96u) ? "the version 2 64 bytes" : "the whole version 3 item (96 bytes)",
            (unsigned)((Caps[K] < 96u) ? 2u : 3u), (unsigned)((Caps[K] < 96u) ? 64u : 96u));
    }
    memset(Buf, 0xA5, sizeof(Buf));
    Check(RkgpuVencResultEscOut(Buf, 63u, &Item) == 0u && Buf[0] == 0xA5u,
          "a capacity below 64 writes nothing and returns 0 (the dispatcher refuses it before the handler)");
  }
}

// =====================================================================================================================
// VID-ENG-JOB decresult（解码作业的结果读回与 Escape 0xE0B VIDEO_DEC_RESULT，header-only rk3588gpu_wddm.h 与
//   video_calc.h）。
//   真实输入：
//   - VDPU381（vdec0、vdec1）：开发板实测正常完成 0x380 = 0x00000107、硬件超时 0x380 = 0x00000023，以及错误位
//     0x00000016、总线错 0x0000000E、IOMMU INT_STATUS = 0x00000001（页错误）与 0x00000002（总线错）；
//   - VDPU981（AV1）：swreg1 = 0x00001100（完成）、0x00002109（失败）、0x00040100（硬件超时）与 VSI 0x384 = 0x00000005；
//   - VDPU121：开发板实测坏码流报错 0x4DC = 0x00001001，以及完成 0x00000011、总线错 0x00000031、硬件超时 0x00002001；
//   - rkjpegd：0x004 = 0x00000340 与 0x00004340（完成）、0x00000B40（失败）、0x00001140（硬件超时）；
//   - 枚举与边界：单元号 0（未指定）、1～8、0xFFFF，用户序号 0、1、64 位高位非 0 值，提交长度 0、3087、3088、3092、
//     3096、3097、16400、16408。
// =====================================================================================================================
void
TestVidDecResult (void)
{
  static const uint32_t DecUnits[4] = {
    RKG_VID_SUB_UNIT_VDPU381, RKG_VID_SUB_UNIT_VDPU981, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_SUB_UNIT_RKJPEGD
  };
  rkgpu_video_dec_result A[RKGPU_VDEC_RESULT_RING];
  rkgpu_video_dec_result B[RKGPU_VDEC_RESULT_RING];
  rkgpu_video_dec_result Item;
  rkgpu_video_dec_result Got;
  RKG_VID_SUB_PRIV_PLAN  Plan;
  RKG_VID_JOB_JUDGE      Jd;
  RKG_VID_NODE_TABLE     Tab;
  uint32_t               Up[RKG_VID_ENGINE_SLOTS];
  uint32_t               HeadA = 0u;
  uint32_t               CountA = 0u;
  uint32_t               HeadB = 0u;
  uint32_t               CountB = 0u;
  uint32_t               I;
  uint32_t               Hits;
  uint32_t               Bad;

  Section("VID-ENG-JOB decresult");
  memset(A, 0, sizeof(A));
  memset(B, 0, sizeof(B));
  memset(&Item, 0, sizeof(Item));
  memset(&Got, 0, sizeof(Got));
  memset(&Plan, 0, sizeof(Plan));
  memset(&Jd, 0, sizeof(Jd));

  // 1. 码号、结构长度、字段偏移与判定值常量
  Check(RKGPU_ESC_VIDEO_DEC_RESULT == 0xE0Bu && RKGPU_ESC_VIDEO_DEC_RESULT == RKGPU_ESC_VIDEO_ENC_RESULT + 1u &&
        RKGPU_ESC_COUNT == 53u,
        "VIDEO_DEC_RESULT is 0xE0B (first free code after 0xE0A) and RKGPU_ESC_COUNT is %u", (unsigned)RKGPU_ESC_COUNT);
  Check(sizeof(rkgpu_esc_video_dec_result_in) == 16u &&
        offsetof(rkgpu_esc_video_dec_result_in, seq) == 0u &&
        offsetof(rkgpu_esc_video_dec_result_in, reserved) == 8u &&
        sizeof(rkgpu_video_dec_result) == 56u && RKGPU_VIDEO_DEC_RESULT_SIZE == 56u &&
        RKGPU_VIDEO_DEC_RESULT_VERSION == 2u && RKGPU_VDEC_RESULT_RING == 16u &&
        sizeof(rkgpu_video_dec_result) <= sizeof(rkgpu_video_enc_result),
        "input is 16 bytes (seq at 0, reserved at 8); output is 56 bytes, version 2, ring holds 16 items, "
        "not larger than an encode item");
  Check(offsetof(rkgpu_video_dec_result, Size) == 0u &&
        offsetof(rkgpu_video_dec_result, Version) == 4u &&
        offsetof(rkgpu_video_dec_result, Found) == 8u &&
        offsetof(rkgpu_video_dec_result, Fence) == 12u &&
        offsetof(rkgpu_video_dec_result, Verdict) == 16u &&
        offsetof(rkgpu_video_dec_result, Status) == 20u &&
        offsetof(rkgpu_video_dec_result, MmuStatus) == 24u &&
        offsetof(rkgpu_video_dec_result, ReadOk) == 28u &&
        offsetof(rkgpu_video_dec_result, UserSeq) == 32u &&
        offsetof(rkgpu_video_dec_result, ErrRead) == 40u &&
        offsetof(rkgpu_video_dec_result, StreamErr) == 44u &&
        offsetof(rkgpu_video_dec_result, ErrMbs) == 48u &&
        offsetof(rkgpu_video_dec_result, Reserved) == 52u,
        "output offsets: Size 0, Version 4, Found 8, Fence 12, Verdict 16, Status 20, MmuStatus 24, ReadOk 28, UserSeq 32, "
        "ErrRead 40, StreamErr 44, ErrMbs 48, Reserved 52");
  Check(RKGPU_VID_DEC_RD_NONE == RKG_VID_JOB_NONE && RKGPU_VID_DEC_RD_DONE == RKG_VID_JOB_DONE &&
        RKGPU_VID_DEC_RD_FAIL == RKG_VID_JOB_FAIL && RKGPU_VID_DEC_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT &&
        RKGPU_VID_DEC_RD_FAULT == RKG_VID_JOB_FAULT,
        "decode result verdicts equal RKG_VID_JOB_* (1 done, 2 fail, 3 timeout, 4 page fault)");
  Check(sizeof(RKG_VID_SUB_DEC_PRIV) == 3096u && RKG_VID_SUB_DEC_PRIV_SIZE == 3096u &&
        offsetof(RKG_VID_SUB_DEC_PRIV, Table) == 0u && offsetof(RKG_VID_SUB_DEC_PRIV, UserSeq) == 3088u,
        "RKG_VID_SUB_DEC_PRIV is 3088-byte table + 8-byte UserSeq at 3088 = 3096 bytes");

  // 2. 提交私有数据长度判定与是否写环：
  //    - 四个解码单元（1、2、4、5）：3088 字节接受且不写环；3096 字节接受且（UserSeq 非 0 时）写环；
  //      3092 字节拒绝，原因名包含 length，期望长度写 3088- or 3096-byte；
  //    - RGA3（单元 7）不是解码：仅接受 3088 字节且不写环，3096 与 3092 均拒绝；
  //    - 编码与 IEP2（单元 3、6、8）：仅接受 16408 字节，3088 与 3096 均拒绝
  Bad = 0u;
  for (I = 0u; I < 4u; I++) {
    uint32_t U = DecUnits[I];
    uint32_t St = 0x00000107u;

    if (RkgVidSubPrivPlan(U, 3088u, 3096u, &Plan) != 3088u || Plan.Reason != RKG_VID_SUB_LEN_OK ||
        Plan.HasUserSeq != 0u || Plan.UserSeqOff != 0u ||
        RkgVidDecResultBuild(Plan.HasUserSeq, 0xABCull, 50u, 0u, RKG_VID_JOB_DONE, 1u, &St, 0u, 0u, &Item) != 0u) {
      Bad++;
    }
    if (RkgVidSubPrivPlan(U, 3096u, 3096u, &Plan) != 3096u || Plan.Reason != RKG_VID_SUB_LEN_OK ||
        Plan.HasUserSeq != 1u || Plan.UserSeqOff != 3088u ||
        RkgVidDecResultBuild(Plan.HasUserSeq, 0xABCull, 51u, 0u, RKG_VID_JOB_DONE, 1u, &St, 0u, 0u, &Item) != 1u) {
      Bad++;
    }
    if (RkgVidDecResultBuild(Plan.HasUserSeq, 0ull, 52u, 0u, RKG_VID_JOB_DONE, 1u, &St, 0u, 0u, &Item) != 0u) {
      Bad++;
    }
    if (RkgVidSubPrivPlan(U, 3092u, 3096u, &Plan) != 0u || Plan.Reason != RKG_VID_SUB_LEN_SIZE ||
        strstr(RkgVidSubPrivReasonName(Plan.Reason), "length") == NULL ||
        strcmp(RkgVidSubPrivWantText(U), "3088- or 3096-byte") != 0) {
      Bad++;
    }
    if (RkgVidSubPrivPlan(U, 3087u, 3096u, &Plan) != 0u || Plan.Reason != RKG_VID_SUB_LEN_SIZE ||
        RkgVidSubPrivPlan(U, 3097u, 4096u, &Plan) != 0u || Plan.Reason != RKG_VID_SUB_LEN_SIZE ||
        RkgVidSubPrivPlan(U, 3096u, 3088u, &Plan) != 0u || Plan.Reason != RKG_VID_SUB_LEN_BUF ||
        RkgVidSubPrivPlan(U, 0u, 3096u, &Plan) != 0u || Plan.Reason != RKG_VID_SUB_LEN_EMPTY) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "decode units 1, 2, 4, 5: 3088 accepted without ring write; 3096 accepted with ring write (skipped when "
        "UserSeq=0); 3092, 3087, 3097 refused with length reason; UmdSize > BufSize and UmdSize=0 refused");
  Check(RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_RGA3, 3088u, 3088u, &Plan) == 3088u && Plan.HasUserSeq == 0u &&
        RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_RGA3, 3096u, 3096u, &Plan) == 0u && Plan.Reason == RKG_VID_SUB_LEN_SIZE &&
        RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_RGA3, 3092u, 3096u, &Plan) == 0u &&
        strcmp(RkgVidSubPrivWantText(RKG_VID_SUB_UNIT_RGA3), "3088-byte") == 0,
        "unit 7 (RGA3, not decode): accepts only 3088 bytes without user sequence, refuses 3096 and 3092");
  Check(RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_IEP2, 16408u, 16408u, &Plan) == 16408u && Plan.HasUserSeq == 1u &&
        Plan.UserSeqOff == 16400u &&
        RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_IEP2, 3096u, 16408u, &Plan) == 0u &&
        strcmp(RkgVidSubPrivWantText(RKG_VID_SUB_UNIT_IEP2), "16408-byte") == 0,
        "unit 8 (IEP2): accepts 16408 bytes with user sequence at 16400, refuses 3096");
  {
    /* 拒绝日志句式核对：编码单元 3 收到 3088 字节时完整包含 vencprobe 精确匹配的子串，解码单元 1 收到 3092 字节时
       写出期望长度 3088- or 3096-byte 与具体原因 */
    char EncLine[256];
    char DecLine[256];

    (void)RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_VEPU580, 3088u, 16408u, &Plan);
    snprintf(EncLine, sizeof(EncLine),
             "vdec: submit 1 refused: pid 0000000000000FC4 ctx FFFFAE044DAD7F40 private data FFFFAE044BED0010 "
             "(umd %u bytes of %u) is not a readable %s write table of unit %u (%s): %s (counted as reason 0)",
             3088u, 16408u, RkgVidSubPrivWantText(RKG_VID_SUB_UNIT_VEPU580), (unsigned)RKG_VID_SUB_UNIT_VEPU580,
             RkgVidJobUnitName(RKG_VID_SUB_UNIT_VEPU580), RkgVidSubPrivReasonName(Plan.Reason));
    (void)RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_VDPU381, 3092u, 3096u, &Plan);
    snprintf(DecLine, sizeof(DecLine),
             "vdec: submit 2 refused: pid 0000000000000FC4 ctx FFFFAE044DAD7F40 private data FFFFAE044BED0010 "
             "(umd %u bytes of %u) is not a readable %s write table of unit %u (%s): %s (counted as reason 0)",
             3092u, 3096u, RkgVidSubPrivWantText(RKG_VID_SUB_UNIT_VDPU381), (unsigned)RKG_VID_SUB_UNIT_VDPU381,
             RkgVidJobUnitName(RKG_VID_SUB_UNIT_VDPU381), RkgVidSubPrivReasonName(Plan.Reason));
    Check(strstr(EncLine, "(umd 3088 bytes of 16408) is not a readable 16408-byte write table") != NULL &&
          strstr(EncLine, "of unit 3 (VEPU580): invalid umd private data length (counted as reason 0)") != NULL &&
          strstr(DecLine, "(umd 3092 bytes of 3096) is not a readable 3088- or 3096-byte write table of unit 1 (VDPU381): "
                          "invalid umd private data length (counted as reason 0)") != NULL,
          "private-data refusal line keeps vencprobe's exact substring on unit 3 and prints 3088- or 3096-byte + reason on unit 1");
  }
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(RkgVidCtxPrivDataSize(&Tab, 1u) == 3096u && RkgVidCtxPrivDataSize(&Tab, 2u) == 3096u &&
        RkgVidCtxPrivDataSize(&Tab, 3u) == 16408u && RkgVidCtxPrivDataSize(&Tab, 4u) == 3096u &&
        RkgVidCtxPrivDataSize(&Tab, 5u) == 3096u && RkgVidCtxPrivDataSize(&Tab, 6u) == 16408u,
        "all video nodes up: decode nodes 1, 2, 4, 5 report DmaBufferPrivateDataSize 3096; encode nodes 3, 6..9 report 16408");

  // 3. 完成、失败、超时、页错误四种判定各写一项（开发板实测 VDPU381 0x380 读数与 IOMMU INT_STATUS），按序号取回逐字段一致
  {
    uint32_t StDone = 0x00000107u;   /* 开发板实测 VDPU381 正常完成 */
    uint32_t StFail = 0x00000016u;   /* bit1 原中断 + bit2 就绪 + bit4 错误位 */
    uint32_t StTime = 0x00000023u;   /* 开发板实测 VDPU381 硬件超时 */
    uint32_t StFlt  = 0x00000000u;   /* 解码核尚未置位而 IOMMU INT_STATUS = 1 报读页错误 */
    uint32_t MmuFlt = 0x00000001u;

    Check(RkgVidJobJudge(&RkgVidJobVdec0, StDone, 0u, &Jd) == RKG_VID_JOB_DONE &&
          RkgVidJobJudge(&RkgVidJobVdec0, StFail, 0u, &Jd) == RKG_VID_JOB_FAIL &&
          RkgVidJobJudge(&RkgVidJobVdec0, StTime, 0u, &Jd) == RKG_VID_JOB_TIMEOUT &&
          RkgVidJobJudge(&RkgVidJobVdec0, StFlt, MmuFlt, &Jd) == RKG_VID_JOB_FAULT,
          "VDPU381 RkgVidJobJudge produces DONE (1), FAIL (2), TIMEOUT (3) and FAULT (4) for the four inputs");
    Check(RkgVidDecResultBuild(1u, 0x1001ull, 201u, 0u, RKG_VID_JOB_DONE, 1u, &StDone, 0u, 0u, &Item) == 1u &&
          RkgpuVdecResultRingPut(A, &HeadA, &CountA, 0x1001ull, &Item) == 0u,
          "put DONE item (seq 0x1001, fence 201, 0x380 = 0x107)");
    Check(RkgVidDecResultBuild(1u, 0x1002ull, 202u, 0u, RKG_VID_JOB_FAIL, 1u, &StFail, 0u, 0u, &Item) == 1u &&
          RkgpuVdecResultRingPut(A, &HeadA, &CountA, 0x1002ull, &Item) == 0u,
          "put FAIL item (seq 0x1002, fence 202, 0x380 = 0x16)");
    Check(RkgVidDecResultBuild(1u, 0x1003ull, 203u, 0u, RKG_VID_JOB_TIMEOUT, 1u, &StTime, 0u, 0u, &Item) == 1u &&
          RkgpuVdecResultRingPut(A, &HeadA, &CountA, 0x1003ull, &Item) == 0u,
          "put TIMEOUT item (seq 0x1003, fence 203, 0x380 = 0x23)");
    /* 页错误作业在清队列收尾时传入的完成参数为 FAIL / NULL，由 HasFault=1 还原为 FAULT (4) 与 DPC 锁存的读数 */
    Check(RkgVidDecResultBuild(1u, 0x1004ull, 204u, 1u, RKG_VID_JOB_FAIL, 1u, NULL, StFlt, MmuFlt, &Item) == 1u &&
          RkgpuVdecResultRingPut(A, &HeadA, &CountA, 0x1004ull, &Item) == 0u,
          "put FAULT item (seq 0x1004, fence 204, 0x380 = 0, INT_STATUS = 1, finalized via reset queue purge)");

    memset(&Got, 0, sizeof(Got));
    Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 0x1001ull, &Got) == 1u &&
          Got.Size == 56u && Got.Version == 2u && Got.Found == 1u && Got.Fence == 201u &&
          Got.Verdict == RKGPU_VID_DEC_RD_DONE && Got.Status == 0x00000107u && Got.MmuStatus == 0u &&
          Got.ReadOk == 1u && Got.UserSeq == 0x1001ull,
          "read back DONE item: all fields match");
    memset(&Got, 0, sizeof(Got));
    Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 0x1002ull, &Got) == 1u &&
          Got.Found == 1u && Got.Fence == 202u && Got.Verdict == RKGPU_VID_DEC_RD_FAIL &&
          Got.Status == 0x00000016u && Got.MmuStatus == 0u && Got.ReadOk == 1u && Got.UserSeq == 0x1002ull,
          "read back FAIL item: all fields match");
    memset(&Got, 0, sizeof(Got));
    Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 0x1003ull, &Got) == 1u &&
          Got.Found == 1u && Got.Fence == 203u && Got.Verdict == RKGPU_VID_DEC_RD_TIMEOUT &&
          Got.Status == 0x00000023u && Got.MmuStatus == 0u && Got.ReadOk == 1u && Got.UserSeq == 0x1003ull,
          "read back TIMEOUT item: all fields match");
    memset(&Got, 0, sizeof(Got));
    Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 0x1004ull, &Got) == 1u &&
          Got.Found == 1u && Got.Fence == 204u && Got.Verdict == RKGPU_VID_DEC_RD_FAULT &&
          Got.Status == 0u && Got.MmuStatus == 1u && Got.ReadOk == 1u && Got.UserSeq == 0x1004ull,
          "read back FAULT item: Verdict is 4 (FAULT), Status 0, MmuStatus 1, ReadOk 1");
  }

  // 4. 其余三个解码单元（VDPU981 AV1、VDPU121 旧格式、rkjpegd JPEG）的真实状态字，以及软件 2 秒超时与复位清队路径
  {
    static const struct {
      const RKG_VID_JOB_DESC *Desc;
      uint32_t                Stat;
      uint32_t                FltBits;
      uint32_t                MmuRaw;
      uint32_t                WantVerdict;
    } UnitCases[12] = {
      /* VDPU981 AV1 */
      { &RkgVidJobAv1,  0x00001100u, 0u,                    0u, 1u },
      { &RkgVidJobAv1,  0x00002109u, 0u,                    0u, 2u },
      { &RkgVidJobAv1,  0x00040100u, 0u,                    0u, 3u },
      { &RkgVidJobAv1,  0x00001000u, RKG_VID_JOB_MMU_FAULT, 5u, 4u },
      /* VDPU121（含开发板实测 matrixbench 坏码流报错 0x4DC = 0x00001001） */
      { &RkgVidJobV121, 0x00000011u, 0u,                    0u, 1u },
      { &RkgVidJobV121, 0x00001001u, 0u,                    0u, 2u },
      { &RkgVidJobV121, 0x00002001u, 0u,                    0u, 3u },
      { &RkgVidJobV121, 0x00000011u, 0x00000001u,           1u, 4u },
      /* rkjpegd */
      { &RkgVidJobJpgd, 0x00004340u, 0u,                    0u, 1u },
      { &RkgVidJobJpgd, 0x00000B40u, 0u,                    0u, 2u },
      { &RkgVidJobJpgd, 0x00001140u, 0u,                    0u, 3u },
      { &RkgVidJobJpgd, 0x00000340u, 0x00000002u,           2u, 4u },
    };

    memset(A, 0, sizeof(A));
    HeadA = 0u;
    CountA = 0u;
    Bad = 0u;
    for (I = 0u; I < 12u; I++) {
      uint64_t Seq = 0x2000ull + I;
      uint32_t V = RkgVidJobJudge(UnitCases[I].Desc, UnitCases[I].Stat, UnitCases[I].FltBits, &Jd);
      uint32_t HasFlt = (V == RKG_VID_JOB_FAULT) ? 1u : 0u;

      if (V != UnitCases[I].WantVerdict) {
        Bad++;
      }
      if (RkgVidDecResultBuild(1u, Seq, 300u + I, HasFlt, (HasFlt != 0u) ? RKG_VID_JOB_FAIL : V, 1u,
                               (HasFlt != 0u) ? NULL : &UnitCases[I].Stat, UnitCases[I].Stat, UnitCases[I].MmuRaw,
                               &Item) != 1u) {
        Bad++;
      }
      RkgpuVdecResultRingPut(A, &HeadA, &CountA, Seq, &Item);
      memset(&Got, 0, sizeof(Got));
      if (RkgpuVdecResultRingFind(A, HeadA, CountA, Seq, &Got) != 1u || Got.Found != 1u ||
          Got.Verdict != UnitCases[I].WantVerdict || Got.Status != UnitCases[I].Stat ||
          Got.MmuStatus != UnitCases[I].MmuRaw || Got.ReadOk != 1u) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "AV1 (swreg1 + VSI 0x384), VDPU121 (0x4dc including board-measured 0x00001001) and rkjpegd (0x004) record "
          "verbatim status words and distinct DONE/FAIL/TIMEOUT/FAULT verdicts");

    /* 软件 2 秒超时（vidJobTimeoutFail）与复位清队或延迟拒绝（vidJobPurgeRun / Defer）：ReadOk = 0，判定按实际结果写入 */
    Check(RkgVidDecResultBuild(1u, 0x2100ull, 320u, 0u, RKG_VID_JOB_TIMEOUT, 1u, NULL, 0u, 0u, &Item) == 1u &&
          Item.Verdict == RKGPU_VID_DEC_RD_TIMEOUT && Item.ReadOk == 0u && Item.Status == 0u && Item.MmuStatus == 0u,
          "software 2-second watchdog timeout records TIMEOUT (3) with ReadOk=0");
    Check(RkgVidDecResultBuild(1u, 0x2101ull, 321u, 0u, RKG_VID_JOB_FAIL, 0u, NULL, 0u, 0u, &Item) == 1u &&
          Item.Verdict == RKGPU_VID_DEC_RD_FAIL && Item.ReadOk == 0u && Item.Status == 0u && Item.MmuStatus == 0u,
          "reset-aborted or reset-deferred job records FAIL (2) with ReadOk=0");

    /* 写表校验拒绝（RkgVidValidSubmit != OK）、无影子目录（ShadPa = 0）与空提交在保留 HasUserSeq 标志时的写环行为：
       - 3096 字节提交包含非 0 UserSeq 且写表被拒（例如写内核自管启动寄存器 0x028）或无影子目录时，写入 FAIL (2)、ReadOk = 0；
       - 无用户态私有数据（UmdSize = 0）、3088 字节空写表或 UserSeq = 0 的空写表不写入结果环；
       - 3096 字节空写表（0 字节命令缓冲、0 条目）包含非 0 UserSeq 时写入 DONE (1)、ReadOk = 0，与编码 0xE0A 一致 */
    {
      RKG_VID_SUB_DEC_PRIV Sub;
      RKG_VID_VALID_RES    VRes;
      uint32_t             JobRows = (uint32_t)(sizeof(k_vidJob32Table) / sizeof(k_vidJob32Table[0]));
      uint32_t             KI;

      memset(&Sub, 0, sizeof(Sub));
      memset(&VRes, 0, sizeof(VRes));
      Sub.Table.Magic = RKG_VID_SUB_PRIV_MAGIC;
      Sub.Table.Version = RKG_VID_SUB_PRIV_VERSION;
      Sub.Table.Unit = RKG_VID_SUB_UNIT_VDPU381;
      Sub.Table.Format = RKG_VID_SUB_FMT_H264;
      Sub.Table.Count = 1u;
      Sub.Table.Entry[0].Reg = 0x028u;   /* VDPU381 内核自管启动寄存器：RkgVidValidSubmit 按原因码 7（KERNEL）拒绝 */
      Sub.Table.Entry[0].Value = 1u;
      Sub.UserSeq = 0x2102ull;
      Check(RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_VDPU381, (uint32_t)sizeof(Sub), (uint32_t)sizeof(Sub), &Plan) == 3096u &&
            Plan.HasUserSeq == 1u &&
            RkgVidValidSubmit(&Sub.Table, Sub.Table.Entry, RKG_VID_SUB_MAX_ENTRIES, RKG_VID_SUB_UNIT_VDPU381, 0ull, 0ull,
                              &VRes) == RKG_VID_REJ_KERNEL &&
            RkgVidDecResultBuild(Plan.HasUserSeq, Sub.UserSeq, 322u, 0u, RKG_VID_JOB_FAIL, 0u, NULL, 0u, 0u, &Item) == 1u &&
            RkgpuVdecResultRingPut(A, &HeadA, &CountA, Sub.UserSeq, &Item) == 0u &&
            RkgpuVdecResultRingFind(A, HeadA, CountA, Sub.UserSeq, &Got) == 1u &&
            Got.Found == 1u && Got.Fence == 322u && Got.Verdict == RKGPU_VID_DEC_RD_FAIL && Got.ReadOk == 0u &&
            Got.Status == 0u && Got.MmuStatus == 0u,
            "3096-byte submission rejected by RkgVidValidSubmit (kernel start reg 0x028) keeps non-zero UserSeq and "
            "records FAIL (2) with ReadOk=0");

      /* 整表：开发板实测作业 32 的 164 条写表（含 0x030 = 0x182），通过写表核对，但进程无影子目录（ShadPa = 0） */
      Sub.Table.Count = (uint16_t)JobRows;
      for (KI = 0u; KI < JobRows; KI++) {
        Sub.Table.Entry[KI].Reg = k_vidJob32Table[KI].Reg;
        Sub.Table.Entry[KI].Flags = 0u;
        Sub.Table.Entry[KI].Value = k_vidJob32Table[KI].Value;
      }
      Sub.UserSeq = 0x2103ull;
      Check(RkgVidValidSubmit(&Sub.Table, Sub.Table.Entry, RKG_VID_SUB_MAX_ENTRIES, RKG_VID_SUB_UNIT_VDPU381, 0ull, 0ull,
                              &VRes) == RKG_VID_VALID_OK &&
            RkgVidJobStartCheck(1u, 0u, 0u, 1u, 0ull) == RKG_VID_JOB_GO_NODIR &&
            RkgVidDecResultBuild(Plan.HasUserSeq, Sub.UserSeq, 323u, 0u, RKG_VID_JOB_FAIL, 0u, NULL, 0u, 0u, &Item) == 1u &&
            RkgpuVdecResultRingPut(A, &HeadA, &CountA, Sub.UserSeq, &Item) == 0u &&
            RkgpuVdecResultRingFind(A, HeadA, CountA, Sub.UserSeq, &Got) == 1u &&
            Got.Found == 1u && Got.Fence == 323u && Got.Verdict == RKGPU_VID_DEC_RD_FAIL && Got.ReadOk == 0u,
            "3096-byte submission refused for missing shadow directory (ShadPa=0) keeps non-zero UserSeq and records "
            "FAIL (2) with ReadOk=0");

      /* 空提交：无私有数据（UmdSize = 0）、3088 字节空表、UserSeq = 0 空表均不写环；3096 字节包含非 0 UserSeq 的空表写 DONE / ReadOk = 0 */
      Sub.Table.Count = 0u;
      Check(RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_VDPU381, 0u, 3096u, &Plan) == 0u && Plan.HasUserSeq == 0u &&
            RkgVidDecResultBuild(Plan.HasUserSeq, 0ull, 324u, 0u, RKG_VID_JOB_DONE, 0u, NULL, 0u, 0u, &Item) == 0u &&
            RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_VDPU381, 3088u, 3096u, &Plan) == 3088u && Plan.HasUserSeq == 0u &&
            RkgVidDecResultBuild(Plan.HasUserSeq, 0x2104ull, 325u, 0u, RKG_VID_JOB_DONE, 0u, NULL, 0u, 0u, &Item) == 0u &&
            RkgVidSubPrivPlan(RKG_VID_SUB_UNIT_VDPU381, 3096u, 3096u, &Plan) == 3096u && Plan.HasUserSeq == 1u &&
            RkgVidDecResultBuild(Plan.HasUserSeq, 0ull, 326u, 0u, RKG_VID_JOB_DONE, 0u, NULL, 0u, 0u, &Item) == 0u &&
            RkgVidDecResultBuild(Plan.HasUserSeq, 0x2104ull, 327u, 0u, RKG_VID_JOB_DONE, 0u, NULL, 0u, 0u, &Item) == 1u &&
            Item.Verdict == RKGPU_VID_DEC_RD_DONE && Item.ReadOk == 0u && Item.Status == 0u && Item.MmuStatus == 0u,
            "empty submissions without UserSeq (UmdSize=0, 3088-byte or UserSeq=0) skip the ring; 3096-byte empty table "
            "with non-zero UserSeq records DONE (1) with ReadOk=0 like 0xE0A");
    }
  }

  // 5. 写满 16 项之后第 17 项覆盖最旧的一项，取最旧的序号回"没有找到"（返回 0、Found = 0）
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  for (I = 0u; I < RKGPU_VDEC_RESULT_RING; I++) {
    RkgpuVdecResultFill(&Item, 400u + I, RKGPU_VID_DEC_RD_DONE, 1u, 0x00000107u, 0u);
    Check(RkgpuVdecResultRingPut(A, &HeadA, &CountA, 1000ull + I, &Item) == 0u,
          "fill slot %u/16 without overwrite", I + 1u);
  }
  Check(HeadA == 0u && CountA == 16u && RkgpuVdecResultRingFind(A, HeadA, CountA, 1000ull, &Got) == 1u &&
        Got.Found == 1u,
        "16 items fill the decode ring; oldest sequence 1000 is still present");
  RkgpuVdecResultFill(&Item, 416u, RKGPU_VID_DEC_RD_FAIL, 1u, 0x00001001u, 0u);
  Check(RkgpuVdecResultRingPut(A, &HeadA, &CountA, 1016ull, &Item) == 1u && HeadA == 1u && CountA == 16u,
        "the 17th write (seq 1016) reports an overwrite and wraps Head to 1 with Count at 16");
  Got.Found = 1u;
  Got.Fence = 0xCAFEBABEu;
  Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 1000ull, &Got) == 0u && Got.Found == 0u && Got.Fence == 0xCAFEBABEu,
        "oldest sequence 1000 was overwritten by the 17th item: lookup returns 0 and sets Found = 0");
  Hits = 0u;
  for (I = 1001u; I <= 1016u; I++) {
    if (RkgpuVdecResultRingFind(A, HeadA, CountA, (uint64_t)I, &Got) == 1u && Got.Found == 1u) {
      Hits++;
    }
  }
  Check(Hits == 16u && Got.Fence == 416u && Got.Verdict == RKGPU_VID_DEC_RD_FAIL && Got.Status == 0x00001001u,
        "sequences 1001..1016 are all found in the ring, including the 17th item (fence 416)");

  // 6. 跨上下文隔离、相同序号取最新项与坏游标夹紧：取别的上下文的序号回"没有找到"
  memset(A, 0, sizeof(A));
  memset(B, 0, sizeof(B));
  HeadA = 0u;
  CountA = 0u;
  HeadB = 0u;
  CountB = 0u;
  RkgpuVdecResultFill(&Item, 501u, RKGPU_VID_DEC_RD_DONE, 1u, 0x00000107u, 0u);
  RkgpuVdecResultRingPut(A, &HeadA, &CountA, 0xABCDEF01ull, &Item);
  RkgpuVdecResultFill(&Item, 502u, RKGPU_VID_DEC_RD_TIMEOUT, 1u, 0x00000023u, 0u);
  RkgpuVdecResultRingPut(B, &HeadB, &CountB, 0xABCDEF02ull, &Item);
  Got.Found = 1u;
  Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 0xABCDEF02ull, &Got) == 0u && Got.Found == 0u &&
        RkgpuVdecResultRingFind(B, HeadB, CountB, 0xABCDEF01ull, &Got) == 0u && Got.Found == 0u &&
        RkgpuVdecResultRingFind(A, HeadA, CountA, 0xABCDEF01ull, &Got) == 1u && Got.Found == 1u && Got.Fence == 501u &&
        RkgpuVdecResultRingFind(B, HeadB, CountB, 0xABCDEF02ull, &Got) == 1u && Got.Found == 1u && Got.Fence == 502u,
        "querying another context's user sequence returns not found (0, Found=0); each context sees only its own ring");
  RkgpuVdecResultFill(&Item, 503u, RKGPU_VID_DEC_RD_FAIL, 1u, 0x00000016u, 0u);
  RkgpuVdecResultRingPut(A, &HeadA, &CountA, 0xABCDEF01ull, &Item);
  Check(RkgpuVdecResultRingFind(A, HeadA, CountA, 0xABCDEF01ull, &Got) == 1u &&
        Got.Fence == 503u && Got.Verdict == RKGPU_VID_DEC_RD_FAIL &&
        RkgpuVdecResultRingFind(A, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xABCDEF01ull, NULL) == 1u,
        "reused sequence returns the newest item (fence 503), and corrupted cursors clamp safely");

  // 7. Escape 0xE0B 的定位链与分发出参门槛
  Check(RkgpuVdecResultEscWhy(0u, 1u, RKG_VID_SUB_UNIT_VDPU381, 1ull) == RKGPU_VDEC_ESC_CTX &&
        RkgpuVdecResultEscWhy(1u, 0u, RKG_VID_SUB_UNIT_VDPU381, 1ull) == RKGPU_VDEC_ESC_VIDEO &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VEPU580, 1ull) == RKGPU_VDEC_ESC_UNIT &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VEPU121, 1ull) == RKGPU_VDEC_ESC_UNIT &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_RGA3, 1ull) == RKGPU_VDEC_ESC_UNIT &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_IEP2, 1ull) == RKGPU_VDEC_ESC_UNIT &&
        RkgpuVdecResultEscWhy(1u, 1u, 0u, 0ull) == RKGPU_VDEC_ESC_UNIT &&
        RkgpuVdecResultEscWhy(1u, 1u, 0xFFFFu, 1ull) == RKGPU_VDEC_ESC_UNIT &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VDPU381, 0ull) == RKGPU_VDEC_ESC_SEQ,
        "0xE0B positioning chain rejects bad context, non-video context, non-decode units (3, 6, 7, 8, 0, 0xFFFF) "
        "before sequence 0, and sequence 0");
  Check(RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VDPU381, 1ull) == RKGPU_VDEC_ESC_OK &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VDPU981, 0x100000000ull) == RKGPU_VDEC_ESC_OK &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_VDPU121, 2ull) == RKGPU_VDEC_ESC_OK &&
        RkgpuVdecResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_RKJPEGD, 3ull) == RKGPU_VDEC_ESC_OK,
        "0xE0B accepts all four decode units (1 VDPU381, 2 VDPU981, 4 VDPU121, 5 rkjpegd) with non-zero 64-bit sequences");
  Check(RkgpuEscOutMin(RKGPU_ESC_VIDEO_DEC_RESULT, RKGPU_WDDM_ABI_VERSION, RKGPU_VIDEO_DEC_RESULT_SIZE) == 56u &&
        RkgpuEscOutMin(RKGPU_ESC_VIDEO_DEC_RESULT, RKGPU_WDDM_ABI_VERSION_4, RKGPU_VIDEO_DEC_RESULT_SIZE) == 56u &&
        80u - RKGPU_ESC_ARGS_OFFSET < RkgpuEscOutMin(RKGPU_ESC_VIDEO_DEC_RESULT, RKGPU_WDDM_ABI_VERSION, 56u) &&
        88u - RKGPU_ESC_ARGS_OFFSET >= RkgpuEscOutMin(RKGPU_ESC_VIDEO_DEC_RESULT, RKGPU_WDDM_ABI_VERSION, 56u),
        "0xE0B requires 56 bytes of output on both ABI 5 and ABI 4: an 80-byte envelope is refused, 88 bytes pass");

  // 8. VDPU381 的码流错误：出错状态字（0x384～0x39C 七个原值）与 0x380 归成 RKGPU_VDEC_SERR_* 位，再写进结果项
  {
    static const uint32_t Clean[RKG_VID_JOB_ERRINFO_WORDS] = { 0u, 0u, 0u, 0u, 0u, 1u, 0u };
    static const uint32_t NotRead[RKG_VID_JOB_ERRINFO_WORDS] = {
      0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
    };
    static const uint32_t AllErr[RKG_VID_JOB_ERRINFO_WORDS] = {
      0x00000003u, 0x00000040u, 0x00000002u, 0x00050007u, 0u, 1u, 12u
    };
    RKG_VID_DEC_ERR De;
    uint32_t        StDone = 0x00000107u;

    // 开发板实测：解码统计的坏帧（第 0 帧片数据中间 16 字节取反）0x380 = 0x00000107（就绪与 CABAC 结束），
    //   0x384～0x39C = 00000000 00000000 00000000 00000000 00000000 00000001 00000000：硬件没有报告错误
    RkgVidDecErrDecode(Clean, &De);
    Check(RkgVidDecErrRead(&De) == 1u && RkgVidDecStreamErr(&De, StDone) == 0u,
          "board-measured inverted frame: 0x380=0x107 and 0x384-0x39C = 0 0 0 0 0 1 0 give no stream error bits");
    RkgVidDecErrDecode(NotRead, &De);
    Check(RkgVidDecErrRead(&De) == 0u && RkgVidDecStreamErr(&De, 0x00000147u) == 0u,
          "status words not read (all 0xFFFFFFFF) give ErrRead 0 and no bits even with 0x380 bit6");
    RkgVidDecErrDecode(Clean, &De);
    Check(RkgVidDecStreamErr(&De, 0x00000147u) == RKGPU_VDEC_SERR_BUFEMPTY &&
          RkgVidDecStreamErr(&De, 0x00000046u) == RKGPU_VDEC_SERR_BUFEMPTY,
          "0x380 bit6 (buf_empty_sta) alone gives RKGPU_VDEC_SERR_BUFEMPTY");
    RkgVidDecErrDecode(AllErr, &De);
    Check(RkgVidDecStreamErr(&De, StDone) == (RKGPU_VDEC_SERR_FRAME | RKGPU_VDEC_SERR_DETECT | RKGPU_VDEC_SERR_STRMD |
                                              RKGPU_VDEC_SERR_COLMV | RKGPU_VDEC_SERR_ERRMBS) &&
          De.ErrMbCount == 12u,
          "reg225 bits 0-1, reg226, reg227 and reg231 non-zero give FRAME|DETECT|STRMD|COLMV|ERRMBS (0x2F), 12 error mbs");
    Check(RKGPU_VDEC_SERR_FRAME == 0x01u && RKGPU_VDEC_SERR_DETECT == 0x02u && RKGPU_VDEC_SERR_STRMD == 0x04u &&
          RKGPU_VDEC_SERR_COLMV == 0x08u && RKGPU_VDEC_SERR_BUFEMPTY == 0x10u && RKGPU_VDEC_SERR_ERRMBS == 0x20u,
          "stream error bit values 0x01..0x20");

    // 写进结果项：完成与失败、超时都带；页错误、软件超时（ReadOk 0）与没有读数的单元不带
    memset(&Item, 0xA5, sizeof(Item));
    Check(RkgVidDecResultBuild(1u, 0x3001ull, 601u, 0u, RKG_VID_JOB_DONE, 1u, &StDone, 0u, 0u, &Item) == 1u &&
          Item.ErrRead == 0u && Item.StreamErr == 0u && Item.ErrMbs == 0u && Item.Reserved == 0u,
          "RkgVidDecResultBuild clears ErrRead, StreamErr, ErrMbs and Reserved");
    RkgVidDecResultErrSet(&Item, 1u, RKGPU_VDEC_SERR_BUFEMPTY, 0u);
    Check(Item.ErrRead == 1u && Item.StreamErr == RKGPU_VDEC_SERR_BUFEMPTY && Item.ErrMbs == 0u &&
          Item.Verdict == RKGPU_VID_DEC_RD_DONE,
          "a done item with a latched buffer-empty read carries ErrRead 1, StreamErr 0x10");
    (void)RkgVidDecResultBuild(1u, 0x3002ull, 602u, 0u, RKG_VID_JOB_FAIL, 1u, &StDone, 0u, 0u, &Item);
    RkgVidDecResultErrSet(&Item, 1u, 0x2Fu, 12u);
    Check(Item.ErrRead == 1u && Item.StreamErr == 0x2Fu && Item.ErrMbs == 12u,
          "a failed item also carries the latched stream errors and error mb count");
    (void)RkgVidDecResultBuild(1u, 0x3003ull, 603u, 0u, RKG_VID_JOB_TIMEOUT, 0u, NULL, 0u, 0u, &Item);
    RkgVidDecResultErrSet(&Item, 1u, 0x2Fu, 12u);
    Check(Item.ErrRead == 0u && Item.StreamErr == 0u && Item.ErrMbs == 0u,
          "a software timeout item (ReadOk 0) does not carry stream errors");
    (void)RkgVidDecResultBuild(1u, 0x3004ull, 604u, 1u, RKG_VID_JOB_FAIL, 1u, NULL, 0x00000008u, 0x2u, &Item);
    RkgVidDecResultErrSet(&Item, 1u, 0x2Fu, 12u);
    Check(Item.Verdict == RKGPU_VID_DEC_RD_FAULT && Item.ErrRead == 0u && Item.StreamErr == 0u,
          "a page fault item does not carry stream errors");
    (void)RkgVidDecResultBuild(1u, 0x3005ull, 605u, 0u, RKG_VID_JOB_DONE, 1u, &StDone, 0u, 0u, &Item);
    RkgVidDecResultErrSet(&Item, 0u, 0x2Fu, 12u);
    Check(Item.ErrRead == 0u && Item.StreamErr == 0u && Item.ErrMbs == 0u,
          "a unit without status words (HaveErr 0: VDPU981, VDPU121, rkjpegd) leaves the three fields 0");
  }
}

// =====================================================================================================================
// VID-ENG-JOB iepresult（IEP2 作业的检测结果读回：共享头的一部分，读寄存器在 video_iep2_hw.c 的 RkgVidIepResultSnap）。
//   真实输入：IEP2 还没有在开发板上跑过作业（探针在交回之后上板），读数按手册与厂商的寄存器语义取
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:698-760]：
//   - 0x428 的 OSD 区数（Dect[10]）取 0、1、3、8、9、0xFFFFFFFF 六类：0 是"没有区"，超过 8 的两个是越界值（厂商只读前
//     8 个区、数组是 8 个）；
//   - 其余 13 个检测字与 28 个直方字取 0、0xFFFFFFFF 与"每个寄存器各不相同"（Dect[i] = 0x1000 + i、MvHist[i] = 0x3000 + i）
//     三类；OSD 区的两个字取 0x2000 + i；
//   - 判定取驱动程序的五个取值（RKG_VID_JOB_NONE、DONE、FAIL、TIMEOUT、FAULT）。
// =====================================================================================================================
void
TestVidIepResult (void)
{
  static const uint32_t Areas[6] = { 0u, 1u, 3u, 8u, 9u, 0xFFFFFFFFu };
  rkgpu_video_iep_result A[RKGPU_VIEP_RESULT_RING];
  rkgpu_video_iep_result Item;
  rkgpu_video_iep_result Got;
  uint32_t               Dect[RKGPU_VIEP_DECT_COUNT];
  uint32_t               Osd[RKGPU_VIEP_OSD_COUNT];
  uint32_t               Mv[RKGPU_VIEP_MV_COUNT];
  uint32_t               HeadA = 0u;
  uint32_t               CountA = 0u;
  uint32_t               I;
  uint32_t               Bad;
  uint32_t               Hits;

  Section("VID-ENG-JOB iepresult");
  memset(A, 0, sizeof(A));
  memset(&Item, 0, sizeof(Item));
  memset(&Got, 0, sizeof(Got));
  memset(Dect, 0, sizeof(Dect));
  memset(Osd, 0, sizeof(Osd));
  memset(Mv, 0, sizeof(Mv));

  // 1. 码号、版本、长度、字段偏移与读数分组（与 0xE0A 同属性、同入参，出参 264 字节）
  Check(RKGPU_ESC_VIDEO_IEP_RESULT == 0xE0Cu && RKGPU_ESC_VIDEO_IEP_RESULT == RKGPU_ESC_VIDEO_DEC_RESULT + 1u &&
        RKGPU_ESC_COUNT == 53u,
        "VIDEO_IEP_RESULT is 0xE0C (the code after 0xE0B) and RKGPU_ESC_COUNT is %u", (unsigned)RKGPU_ESC_COUNT);
  Check(sizeof(rkgpu_esc_video_enc_result_in) == 16u && sizeof(rkgpu_video_iep_result) == 264u &&
        RKGPU_VIDEO_IEP_RESULT_SIZE == 264u && RKGPU_VIDEO_IEP_RESULT_VERSION == 1u &&
        RKGPU_VIEP_RESULT_RING == 16u,
        "input is the 16-byte 0xE0A form; output is 264 bytes, version 1, ring holds 16 items");
  Check(RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Size) == 0u && RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Version) == 4u &&
        RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Fence) == 8u && RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Verdict) == 12u &&
        RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Status) == 16u && RKGPU_W_OFFSETOF(rkgpu_video_iep_result, ReadOk) == 20u &&
        RKGPU_W_OFFSETOF(rkgpu_video_iep_result, UserSeq) == 24u && RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Dect) == 32u &&
        RKGPU_W_OFFSETOF(rkgpu_video_iep_result, Osd) == 88u && RKGPU_W_OFFSETOF(rkgpu_video_iep_result, MvHist) == 152u,
        "output offsets: Size 0, Version 4, Fence 8, Verdict 12, Status 16, ReadOk 20, UserSeq 24, Dect 32, Osd 88, MvHist 152");
  Check(RKGPU_VIEP_DECT_COUNT == 14u && RKGPU_VIEP_OSD_COUNT == 16u && RKGPU_VIEP_MV_COUNT == 28u &&
        RKGPU_VIEP_OSD_AREAS == 8u && RKGPU_VIEP_DECT_COUNT + RKGPU_VIEP_OSD_COUNT + RKGPU_VIEP_MV_COUNT == 58u,
        "one item carries 14 detection words, 16 OSD words (8 areas) and 28 histogram words: 58 register readings");
  Check(RKGPU_VID_IEP_RD_NONE == RKG_VID_JOB_NONE && RKGPU_VID_IEP_RD_DONE == RKG_VID_JOB_DONE &&
        RKGPU_VID_IEP_RD_FAIL == RKG_VID_JOB_FAIL && RKGPU_VID_IEP_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT &&
        RKGPU_VID_IEP_RD_FAULT == RKG_VID_JOB_FAULT,
        "the IEP2 verdict uses the driver's own values: none, done, fail, timeout, page fault");

  // 2. 填一项：三个数组按分组取数，OSD 只取 2 × min(区数, 8) 个字、其余为 0；判定与 ISR 的 INT_STS 原样填
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_DECT_COUNT; I++) {
    Dect[I] = 0x1000u + I;
  }
  Dect[10] = 3u;                                     // 0x428 的 OSD 区数
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_OSD_COUNT; I++) {
    Osd[I] = 0x2000u + I;                            // 第 6 项之后是驱动没有读到的位置，填这一项时必须被清 0
  }
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_MV_COUNT; I++) {
    Mv[I] = 0x3000u + I;
  }
  RkgpuViepResultFill(&Item, 77u, RKG_VID_JOB_DONE, 1u, 0x00000011u, Dect, Osd, Mv);
  Check(Item.Size == 264u && Item.Version == RKGPU_VIDEO_IEP_RESULT_VERSION && Item.Fence == 77u &&
        Item.Verdict == RKGPU_VID_IEP_RD_DONE && Item.ReadOk == 1u && Item.Status == 0x00000011u &&
        Item.UserSeq == 0u,
        "a read item: size 264, version %u, fence 77, verdict done, ReadOk 1, Status 0x11 (the ISR INT_STS), "
        "UserSeq left 0", (unsigned)RKGPU_VIDEO_IEP_RESULT_VERSION);
  Check(Item.Dect[0] == 0x1000u && Item.Dect[9] == 0x1009u && Item.Dect[10] == 3u && Item.Dect[13] == 0x100Du,
        "Dect carries 0x400..0x434 as read (Dect[10] is the OSD area count 3)");
  Check(Item.Osd[0] == 0x2000u && Item.Osd[1] == 0x2001u && Item.Osd[5] == 0x2005u &&
        Item.Osd[6] == 0u && Item.Osd[7] == 0u && Item.Osd[15] == 0u,
        "three areas fill Osd[0..5]; the six unread words (Osd[6..15]) are zero even though the input had values");
  Check(Item.MvHist[0] == 0x3000u && Item.MvHist[13] == 0x300Du && Item.MvHist[27] == 0x301Bu,
        "MvHist carries 0x480..0x4EC as read");

  // 3. OSD 区数的两端：0 个区读 0 个寄存器、8 个区读 16 个、超过 8 个仍只读 16 个（厂商的数组是 8 个）
  Bad = 0u;
  for (I = 0u; I < (uint32_t)(sizeof(Areas) / sizeof(Areas[0])); I++) {
    uint32_t N = RkgpuViepOsdReads(Areas[I]);
    uint32_t Want = (Areas[I] >= 8u) ? 16u : (Areas[I] * 2u);

    if (N != Want) {
      Bad++;
    }
    Dect[10] = Areas[I];
    RkgpuViepResultFill(&Item, 78u, RKG_VID_JOB_DONE, 1u, 0u, Dect, Osd, Mv);
    if ((Want < 16u) && (Item.Osd[Want] != 0u)) {
      Bad++;                                         // 没读到的第一个位置必须是 0
    }
    if ((Want != 0u) && (Item.Osd[Want - 1u] != Osd[Want - 1u])) {
      Bad++;                                         // 读到的最后一个位置原样
    }
  }
  Check(Bad == 0u, "OSD areas 0/1/3/8/9/0xFFFFFFFF read 0/2/6/16/16/16 registers; the words after the last read "
        "area are zero");

  // 4. 没有读到（Read 为假、IEP2 不在运行或窗口没有映射）：判定照填，Status 与三个数组全 0、ReadOk 0。
  //    ReadOk 为真但数组为空指针时同样按没有读到的情形填写
  RkgpuViepResultFill(&Item, 79u, RKG_VID_JOB_TIMEOUT, 0u, 0x00000021u, Dect, Osd, Mv);
  Bad = 0u;
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_DECT_COUNT; I++) {
    if (Item.Dect[I] != 0u) {
      Bad++;
    }
  }
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_OSD_COUNT; I++) {
    if (Item.Osd[I] != 0u) {
      Bad++;
    }
  }
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_MV_COUNT; I++) {
    if (Item.MvHist[I] != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u && Item.ReadOk == 0u && Item.Status == 0u && Item.Verdict == RKGPU_VID_IEP_RD_TIMEOUT &&
        Item.Fence == 79u && Item.Size == 264u,
        "not read: status and all 58 words are 0, ReadOk 0, the verdict and the fence are still filled");
  RkgpuViepResultFill(&Item, 80u, RKG_VID_JOB_FAIL, 1u, 0x00000031u, NULL, NULL, NULL);
  Check(Item.ReadOk == 0u && Item.Dect[0] == 0u && Item.Osd[0] == 0u && Item.MvHist[0] == 0u,
        "ReadOk set with a null reading buffer fills the item as not read (no dereference)");

  // 5. 环：16 项满覆盖，第 17 项丢最旧的；按用户序号逆序查找；同一序号写两次给最近的一项
  memset(A, 0, sizeof(A));
  HeadA = 0u;
  CountA = 0u;
  for (I = 0u; I < RKGPU_VIEP_RESULT_RING; I++) {
    RkgpuViepResultFill(&Item, 100u + I, RKG_VID_JOB_DONE, 0u, 0u, NULL, NULL, NULL);
    RkgpuViepResultRingPut(A, &HeadA, &CountA, 100u + I, &Item);
  }
  Check(HeadA == 0u && CountA == 16u && RkgpuViepResultRingFind(A, HeadA, CountA, 100u, NULL) == 1u,
        "sixteen writes fill the ring, the head wraps to 0, sequence 100 (the first) is still there");
  RkgpuViepResultFill(&Item, 116u, RKG_VID_JOB_DONE, 0u, 0u, NULL, NULL, NULL);
  Check(RkgpuViepResultRingPut(A, &HeadA, &CountA, 116u, &Item) == 1u && HeadA == 1u && CountA == 16u &&
        RkgpuViepResultRingFind(A, HeadA, CountA, 100u, NULL) == 0u &&
        RkgpuViepResultRingFind(A, HeadA, CountA, 116u, &Got) == 1u && Got.Fence == 116u &&
        Got.Size == 264u && Got.Version == RKGPU_VIDEO_IEP_RESULT_VERSION,
        "the 17th write overwrites sequence 100; sequence 116 is found and the whole 264-byte item is copied out");
  RkgpuViepResultFill(&Item, 7u, RKG_VID_JOB_FAIL, 0u, 0u, NULL, NULL, NULL);
  RkgpuViepResultRingPut(A, &HeadA, &CountA, 7u, &Item);
  RkgpuViepResultFill(&Item, 7u, RKG_VID_JOB_DONE, 0u, 0u, NULL, NULL, NULL);
  RkgpuViepResultRingPut(A, &HeadA, &CountA, 7u, &Item);
  Check(RkgpuViepResultRingFind(A, HeadA, CountA, 7u, &Got) == 1u && Got.Verdict == RKGPU_VID_IEP_RD_DONE,
        "sequence 7 written twice (fail then done) answers with the newest item");
  Got.Fence = 0xDEADBEEFu;
  Check(RkgpuViepResultRingFind(A, HeadA, CountA, 8u, &Got) == 0u && Got.Fence == 0xDEADBEEFu,
        "a sequence that was never written is a miss and leaves the caller's buffer untouched");

  // 6. Escape 0xE0C 的定位链：单元 8 受理；其余单元按单元类别拒绝；序号 0 拒绝；非视频上下文与坏句柄各有原因
  Hits = 0u;
  for (I = 0u; I <= 10u; I++) {
    uint32_t Why = RkgpuViepResultEscWhy(1u, 1u, I, 5ull);

    if ((I == (uint32_t)RKG_VID_SUB_UNIT_IEP2) && (Why == RKGPU_VIEP_ESC_OK)) {
      Hits++;
    } else if ((I != (uint32_t)RKG_VID_SUB_UNIT_IEP2) && (Why == RKGPU_VIEP_ESC_UNIT)) {
      Hits++;
    }
  }
  Check(Hits == 11u, "unit 8 is accepted; units 0..7, 9 and 10 are refused with the unit reason");
  Check(RkgpuViepResultEscWhy(1u, 1u, 0xFFFFu, 5ull) == RKGPU_VIEP_ESC_UNIT &&
        RkgpuViepResultEscWhy(1u, 1u, RKG_VID_SUB_UNIT_IEP2, 0ull) == RKGPU_VIEP_ESC_SEQ &&
        RkgpuViepResultEscWhy(0u, 1u, RKG_VID_SUB_UNIT_IEP2, 5ull) == RKGPU_VIEP_ESC_CTX &&
        RkgpuViepResultEscWhy(1u, 0u, RKG_VID_SUB_UNIT_IEP2, 5ull) == RKGPU_VIEP_ESC_VIDEO,
        "an unknown unit is a unit refusal, sequence 0 is the sequence refusal, a bad context and a non-video "
        "context keep the 0xE0A reasons");
  Check(RkgpuVidIsIepUnit(RKG_VID_SUB_UNIT_IEP2) == 1u && RkgpuVidIsIepUnit(RKG_VID_SUB_UNIT_VEPU580) == 0u &&
        RkgpuVidIsIepUnit(RKG_VID_SUB_UNIT_VDPU381) == 0u && RkgpuVidIsIepUnit(RKG_VID_SUB_UNIT_RGA3) == 0u,
        "only unit 8 is an IEP2 unit");

  // 7. 引擎描述的两项（UserSeqOff 与 ResultPut，镜像）：引擎描述在各单元文件与 vdec.c 里，主机单测不链接；这里按共享头的偏移
  //    核数值——单元 8 与编码共用 RKG_VID_SUB_ENC_PRIV，用户序号在 16400
  Check(offsetof(RKG_VID_SUB_ENC_PRIV, UserSeq) == 16400u && RKG_VID_SUB_ENC_PRIV_SIZE == 16408u,
        "the IEP2 description mirrors UserSeqOff = FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq) = %u with a non-NULL "
        "ResultPut (RkgVidEngHasResultRing is true for engine 13, so a unit-8 context attaches its 16-item ring)",
        (uint32_t)offsetof(RKG_VID_SUB_ENC_PRIV, UserSeq));
}


// =====================================================================================================================
// VID-ENG-JOB iep2（IEP2 的作业描述、按子单元号的四个纯函数、引擎与 "IEP2" 节点、建上下文、运行时电源的组件）：
//   RkgVidJobIep2 的固定三笔与 60 条用户条目（65 笔）、判定的九档与页错误；单元 8 的长度、条目上限与名字；引擎号 13、
//   主引擎是它自己、"IEP2" 节点（PROC、单元 8、接在 RGA3 之后）的三组节点序与集合 0x2000；建上下文时单元 8 只在
//   "IEP2" 节点受理；运行时电源的组件表 12 项与 IEP2 的 GUID。
//   用户条目取 60 个配置寄存器（每笔写自己偏移的值）；判定表同源。vidEngDesc、DPC 的
//   分流与引擎回调在 vdec.c 与 video_iep2_hw.c，主机单测不链接：描述的四项在这里按常量核对，回调由单文件编译与
//   开发板判据核对。
// =====================================================================================================================
void
TestVidIep2Eng (void)
{
  // 单元 8 的 60 个可写配置寄存器（偏移升序，0x008、0x050、0x020 由内核写，不在这里）
  static const uint16_t Off[60] = {
    0x004u, 0x030u, 0x034u, 0x038u, 0x040u, 0x060u,
    0x064u, 0x068u, 0x06Cu, 0x070u, 0x074u, 0x078u,
    0x07Cu, 0x080u, 0x084u, 0x088u, 0x08Cu, 0x0B0u,
    0x0B4u, 0x0B8u, 0x0BCu, 0x0C0u, 0x0C4u, 0x0E0u,
    0x0E4u, 0x0F0u, 0x0F4u, 0x0F8u, 0x0FCu, 0x100u,
    0x104u, 0x108u, 0x10Cu, 0x110u, 0x114u, 0x118u,
    0x11Cu, 0x120u, 0x124u, 0x128u, 0x12Cu, 0x130u,
    0x134u, 0x138u, 0x140u, 0x144u, 0x148u, 0x14Cu,
    0x150u, 0x154u, 0x158u, 0x15Cu, 0x160u, 0x164u,
    0x168u, 0x16Cu, 0x170u, 0x174u, 0x178u, 0x17Cu,
  };
  // 判定的九档
  static const struct {
    uint32_t Status;
    uint32_t Want;
  } Judge[] = {
    { 0x00000001u, RKG_VID_JOB_DONE },
    { 0x00000003u, RKG_VID_JOB_DONE },
    { 0x00000002u, RKG_VID_JOB_NONE },
    { 0x00000000u, RKG_VID_JOB_NONE },
    { 0x00000010u, RKG_VID_JOB_FAIL },
    { 0x00000011u, RKG_VID_JOB_FAIL },
    { 0x00000020u, RKG_VID_JOB_TIMEOUT },
    { 0x00000021u, RKG_VID_JOB_TIMEOUT },
    { 0x00000030u, RKG_VID_JOB_TIMEOUT },
  };
  static const uint8_t Iep2Guid[16] = { 0xc4, 0x14, 0xb9, 0x2e, 0xe3, 0x57, 0x94, 0x50,
                                        0x81, 0xe9, 0x97, 0x7c, 0xb0, 0xdf, 0xf3, 0x17 };
  RKG_VID_REG_ENTRY  Ent[60];
  RKG_VID_JOB_STEP   St;
  RKG_VID_JOB_JUDGE  Jd;
  RKG_VID_NODE_TABLE Tab;
  RKG_VID_CTX_PRIV   P;
  RKG_VID_CTX_RES    R;
  RKG_VID_RTPM_COMP  Comp[RKG_VID_RTPM_COMP_MAX];
  uint32_t           Up[RKG_VID_ENGINE_SLOTS];
  uint32_t           Reported;
  uint32_t           Comps;
  uint32_t           I;
  uint32_t           N;
  uint32_t           Bad;

  Section("VID-ENG-JOB iep2");

  // 1. 作业描述：65 笔；前三笔是内核写的固定三笔（WORK_MODE ← 1、TIMEOUT_CFG ← 0x83FFFFFF、INT_EN ← 0x33）；
  //    第 4～63 笔逐条等于 60 条用户条目（偏移就是窗口内偏移，UserBase 为 0）；第 64 笔是屏障；第 65 笔是启动笔
  //    0x000 ← 1。启动笔不带用户位（StartUserReg 为"没有"）
  for (I = 0u; I < 60u; I++) {
    Ent[I].Reg = Off[I];
    Ent[I].Flags = 0u;
    Ent[I].Value = 0xA5A50000u + I;
  }
  Check(RkgVidJobSteps(&RkgVidJobIep2, 60u) == 65u && RkgVidJobIep2.FixedCount == 3u &&
        RkgVidJobIep2.HighCount == 0u && RkgVidJobIep2.UserBase == 0u &&
        RkgVidJobIep2.StartUserReg == RKG_VID_JOB_NO_USER_START && RkgVidJobIep2.StartUserMask == 0u &&
        RkgVidJobIep2.AfterResetIfClear == 0u && RkgVidJobIep2.DumpFirst == RKG_VID_JOB_DUMP_FIRST_DEC,
        "RkgVidJobIep2: %u steps for 60 user entries (3 fixed + 60 + barrier + start), no address high halves, the "
        "start register is not a user entry, no soft reset after a job",
        RkgVidJobSteps(&RkgVidJobIep2, 60u));
  Bad = 0u;
  if (RkgVidJobStep(&RkgVidJobIep2, 0u, Ent, 60u, &St) == 0u || St.Kind != RKG_VID_JOB_ST_WRITE ||
      St.Off != RKG_VID_IEP2_WORK_MODE || St.Val != 1u) {
    Bad++;
  }
  if (RkgVidJobStep(&RkgVidJobIep2, 1u, Ent, 60u, &St) == 0u || St.Kind != RKG_VID_JOB_ST_WRITE ||
      St.Off != RKG_VID_IEP2_TIMEOUT_CFG || St.Val != 0x83FFFFFFu) {
    Bad++;
  }
  if (RkgVidJobStep(&RkgVidJobIep2, 2u, Ent, 60u, &St) == 0u || St.Kind != RKG_VID_JOB_ST_WRITE ||
      St.Off != RKG_VID_IEP2_INT_EN_REG || St.Val != RKG_VID_IEP2_JOB_INT_EN || St.Val != 0x33u) {
    Bad++;
  }
  for (I = 0u; I < 60u; I++) {
    if (RkgVidJobStep(&RkgVidJobIep2, 3u + I, Ent, 60u, &St) == 0u || St.Kind != RKG_VID_JOB_ST_WRITE ||
        St.Off != Off[I] || St.Val != Ent[I].Value) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "the first three steps are WORK_MODE <- 1, TIMEOUT_CFG <- 0x83ffffff and INT_EN <- 0x33; steps 4..63 are "
        "the 60 user entries in order (offsets 0x004..0x17c)");
  Check(RkgVidJobStep(&RkgVidJobIep2, 63u, Ent, 60u, &St) != 0u && St.Kind == RKG_VID_JOB_ST_BARRIER &&
        RkgVidJobStep(&RkgVidJobIep2, 64u, Ent, 60u, &St) != 0u && St.Kind == RKG_VID_JOB_ST_WRITE &&
        St.Off == RKG_VID_IEP2_FRM_START && St.Val == 1u &&
        RkgVidJobStep(&RkgVidJobIep2, 65u, Ent, 60u, &St) == 0u,
        "step 64 is the barrier and step 65 the start write 0x000 <- 1; step 66 does not exist");

  // 2. 判定：结束位 0x31（帧完成 bit0、总线错 bit4、超时 bit5），完成位 bit0，错误掩码 0x30，硬件超时位 bit5。
  //    0x2 只有 OSD 区超限，不在结束位里（不结束）；0x1 带 IOMMU 故障位时判页错误，优先于状态读数
  Bad = 0u;
  for (I = 0u; I < (uint32_t)(sizeof(Judge) / sizeof(Judge[0])); I++) {
    memset(&Jd, 0, sizeof(Jd));
    if (RkgVidJobJudge(&RkgVidJobIep2, Judge[I].Status, 0u, &Jd) != Judge[I].Want || Jd.Verdict != Judge[I].Want) {
      Bad++;
    }
    if ((Judge[I].Status == 0x00000002u || Judge[I].Status == 0u) && Jd.Watched != 0u) {
      Bad++;                                         /* 不结束的两档：读数与 0x31 相与为 0 */
    }
    if (Judge[I].Want == RKG_VID_JOB_FAIL && Jd.FailBits != 0x10u) {
      Bad++;                                         /* 总线错两档：错误掩码内的置起位只有 bit4 */
    }
    if (Judge[I].Want == RKG_VID_JOB_TIMEOUT && (Jd.FailBits & RKG_VID_IEP2_JOB_TIMEOUT_BIT) == 0u) {
      Bad++;                                         /* 超时三档：bit5 在错误掩码内 */
    }
  }
  memset(&Jd, 0, sizeof(Jd));
  if (RkgVidJobJudge(&RkgVidJobIep2, 0x00000001u, RKG_VID_MMU_INT_BOTH, &Jd) != RKG_VID_JOB_FAULT ||
      Jd.Verdict != RKG_VID_JOB_FAULT) {
    Bad++;
  }
  Check(Bad == 0u,
        "status 0x1 and 0x3 -> done, 0x2 (osd max only) and 0 -> no verdict, 0x10 and 0x11 -> fail (bus error), "
        "0x20, 0x21 and 0x30 -> timeout; 0x1 with an iommu fault bit -> page fault");

  // 3. 按子单元号的四个纯函数收单元 8：16408 字节（编码的那一份，写表之后接 8 字节用户序号）、384 条、名字 IEP2、
  //    影子页表取第 2 版
  Check(RkgVidSubPrivSize(RKG_VID_SUB_UNIT_IEP2) == 16408u &&
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_IEP2) == RKG_VID_SUB_ENC_PRIV_SIZE &&
        RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_IEP2) == 384u &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_IEP2), "IEP2") == 0 &&
        strcmp(RkgVidJobUnitName(RKG_VID_SUB_UNIT_IEP2), RKG_VID_NODE_NAME_STR_IEP2) == 0 &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_IEP2, 16408u, 16408u) == 16408u &&
        RkgVidSubCopySize(RKG_VID_SUB_UNIT_IEP2, 3088u, 16408u) == 0u,
        "unit 8 (IEP2): %u bytes, %u entries, name %s; it copies 16408 bytes and nothing for a decoder-sized part",
        RkgVidSubPrivSize(RKG_VID_SUB_UNIT_IEP2), RkgVidSubMaxEntries(RKG_VID_SUB_UNIT_IEP2),
        RkgVidJobUnitName(RKG_VID_SUB_UNIT_IEP2));

  // 4. 引擎与节点：引擎号 13（RGA3 核 1 之后），主引擎是它自己；"IEP2" 节点是视频处理节点（类型 PROC、单元 8、
  //    名字 IEP2），接在 RGA3 节点之后。三组节点序：全部在运行 11、只有 IEP2 1、
  //    vdec0 加 RGA3 两核加 IEP2 3；集合都是 0x2000（bit 13，主引擎只有它自己）
  Check(RKG_VID_ENGINE_IEP2 == 13u && RKG_VID_ENGINE_IEP2 == RKG_VID_ENGINE_RGA3_1 + 1u &&
        RKG_VID_ENGINE_IEP2 < RKG_VID_ENGINE_COUNT && RKG_VID_ENGINE_COUNT == 14u &&
        RkgVidMcoreMasterOf(RKG_VID_ENGINE_IEP2) == RKG_VID_ENGINE_IEP2 &&
        RKG_VID_NODE_NAME_IEP2 == 11u && RKG_VID_NODE_NAME_IEP2 == RKG_VID_NODE_NAME_RGA3 + 1u &&
        strcmp(RkgVidNodeNameText(RKG_VID_NODE_NAME_IEP2), RKG_VID_NODE_NAME_STR_IEP2) == 0,
        "IEP2 is engine %u (after RGA3 core 1) and its own master; the node name %u is %s",
        RKG_VID_ENGINE_IEP2, RKG_VID_NODE_NAME_IEP2, RkgVidNodeNameText(RKG_VID_NODE_NAME_IEP2));
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 12u && Tab.Node[11].EngIx == RKG_VID_ENGINE_IEP2 && Tab.Node[11].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        Tab.Node[11].Type == RKG_VID_NODE_TYPE_PROC && Tab.Node[11].Name == RKG_VID_NODE_NAME_IEP2 &&
        Tab.Node[11].Set == 0x2000u && RkgVidNodeEngines(&Tab, 11u) == 0x2000u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == 11u &&
        RkgVidJobUnitOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == RKG_VID_SUB_UNIT_IEP2,
        "all units up: %u nodes, IEP2 is node 11 (unit %u, process) with the set 0x%x", N, Tab.Node[11].Unit,
        Tab.Node[11].Set);
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_IEP2] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 2u && Tab.Node[1].EngIx == RKG_VID_ENGINE_IEP2 && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_IEP2 &&
        Tab.Node[1].Name == RKG_VID_NODE_NAME_IEP2 && Tab.Node[1].Set == 0x2000u &&
        RkgVidJobNodeOfEngine(&Tab, RKG_VID_ENGINE_IEP2) == 1u,
        "IEP2 alone: %u nodes, it is node 1 with the set 0x%x (it does not depend on vdec0)", N, Tab.Node[1].Set);
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 0u;
  }
  Up[RKG_VID_ENGINE_VDEC0] = 1u;
  Up[RKG_VID_ENGINE_RGA3_0] = 1u;
  Up[RKG_VID_ENGINE_RGA3_1] = 1u;
  Up[RKG_VID_ENGINE_IEP2] = 1u;
  N = RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Check(N == 4u && Tab.Node[1].Unit == RKG_VID_SUB_UNIT_VDPU381 &&
        Tab.Node[2].Name == RKG_VID_NODE_NAME_RGA3 && Tab.Node[2].Set == 0x1800u &&
        Tab.Node[3].EngIx == RKG_VID_ENGINE_IEP2 && Tab.Node[3].Name == RKG_VID_NODE_NAME_IEP2 &&
        Tab.Node[3].Set == 0x2000u,
        "vdec0 + RGA3 both cores + IEP2: %u nodes, node 1 VDPU381, node 2 RGA3 (set 0x%x) and node 3 IEP2 "
        "(set 0x%x)", N, Tab.Node[2].Set, Tab.Node[3].Set);

  // 5. 建上下文：在 "IEP2" 节点（上一组的节点 3）上单元 8 受理；同一节点收到 7 按单元号拒绝；RGA3 节点
  //    （上一组的节点 2）上收到单元 8 同样拒绝。私有数据用合格值（magic 'VKGR'、版本 1、16 字节）
  memset(&P, 0, sizeof(P));
  P.Magic = (uint32_t)RKG_VID_CTX_PRIV_MAGIC;
  P.Version = (uint16_t)RKG_VID_CTX_PRIV_VERSION;
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_IEP2;
  Check(RkgVidCtxAccept(sizeof(P), &P, &Tab, 3u, &R) == RKG_VID_CTX_R_OK,
        "an IEP2 node accepts unit 8 (reason %u)", R.Reason);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_RGA3;
  Check(RkgVidCtxAccept(sizeof(P), &P, &Tab, 3u, &R) == RKG_VID_CTX_R_UNIT && R.Unit == RKG_VID_SUB_UNIT_RGA3,
        "an IEP2 node refuses unit 7 (got unit %u, expected %u)", R.Unit, RKG_VID_SUB_UNIT_IEP2);
  P.Unit = (uint16_t)RKG_VID_SUB_UNIT_IEP2;
  Check(RkgVidCtxAccept(sizeof(P), &P, &Tab, 2u, &R) == RKG_VID_CTX_R_UNIT && R.Unit == RKG_VID_SUB_UNIT_IEP2,
        "an RGA3 node (node 2) refuses unit 8 (got unit %u, expected %u)", R.Unit, RKG_VID_SUB_UNIT_RGA3);
  Check(RkgVidCtxPrivDataSize(&Tab, 3u) == 16408u && RkgVidNodeShadowSet(&Tab, 3u) == RKG_VID_SHAD_PICK_V2,
        "the IEP2 node reports 16408 bytes of private data and takes the version-2 shadow tables");

  // 6. 运行时电源的组件：全部视频节点都已报告时 12 个组件（节点 0 加 11 个视频节点），组件 11 是 IEP2（名字与
  //    GUID 按同一规则：uuid5，2eb914c4-57e3-5094-81e9-977cb0dff317）
  for (I = 0u; I < RKG_VID_ENGINE_SLOTS; I++) {
    Up[I] = 1u;
  }
  (void)RkgVidNodeLayoutEng(Up, 0u, 0u, &Tab);
  Reported = 0u;
  Comps = RkgVidRtpmCompBuild(1u, &Tab, &Reported, Comp);
  Check(Comps == 12u && Reported == 12u && Comp[11].Node == 11u && Comp[11].Name == RKG_VID_NODE_NAME_IEP2 &&
        Comp[11].EngIx == RKG_VID_ENGINE_IEP2 && Comp[11].StateCount == 2u &&
        Comp[11].Flags == RKG_VID_RTPM_VIDEO_FLAGS && strcmp(RkgVidRtpmCompText(Comp[11].Name), "IEP2") == 0,
        "all video nodes reported: %u components, component 11 is %s on node %u (engine %u, two F states)",
        Comps, RkgVidRtpmCompText(Comp[11].Name), Comp[11].Node, Comp[11].EngIx);
  Check(memcmp(RkgVidRtpmCompGuid(RKG_VID_NODE_NAME_IEP2)->B, Iep2Guid, 16) == 0,
        "the IEP2 component GUID is 2eb914c4-57e3-5094-81e9-977cb0dff317");

  // 7. 复位原因名：IEP2 的错误位一档写 unit error，其余原因与解码单元同名；解码单元仍写 decoder error、编码核仍写
  //    encoder error（三者经同一张表 RkgVidRstWhyNameErr）。逐个原因（含越界的 RKG_VID_RST_WHY_COUNT）核对
  {
    uint32_t W;
    int      Same = 1;

    for (W = 0u; W <= RKG_VID_RST_WHY_COUNT; W++) {
      if (W == RKG_VID_RST_WHY_ERROR) {
        continue;
      }
      if (strcmp(RkgVidProcRstWhyName(W), RkgVidRstWhyName(W)) != 0 ||
          strcmp(RkgVidVencRstWhyName(W), RkgVidRstWhyName(W)) != 0) {
        Same = 0;
      }
    }
    Check(Same == 1 && strcmp(RkgVidProcRstWhyName(RKG_VID_RST_WHY_ERROR), "unit error") == 0 &&
          strcmp(RkgVidRstWhyName(RKG_VID_RST_WHY_ERROR), "decoder error") == 0 &&
          strcmp(RkgVidVencRstWhyName(RKG_VID_RST_WHY_ERROR), "encoder error") == 0 &&
          strcmp(RkgVidProcRstWhyName(RKG_VID_RST_WHY_TIMEOUT), "timeout") == 0 &&
          strcmp(RkgVidProcRstWhyName(RKG_VID_RST_WHY_COUNT), "?") == 0,
          "iep2 reset lines name the error reason 'unit error' (not 'decoder error'); the decoder and encoder names "
          "are unchanged and every other reason has the same name");
  }

  // 8. 复位开始一行的原始故障位（RkgVidRstRawFault）。开发板实测：超时复位（不上报页错误）之前的读数 raw
  //    0x00000001/0xffffffff（IEP2 只有一组，第二组是"未读到"）→ 写出 0x1，不再写 no page fault to report；同一次
  //    作业开始时 raw 0x00000000/0xffffffff → 0。页错误照常上报（Pf = 1）时不写；总线错位 0x2 同样写出；两组都未读到、
  //    高位的非故障位都不算
  {
    static const uint32_t RawBoard[2] = { 0x00000001u, 0xFFFFFFFFu };
    static const uint32_t RawStart[2] = { 0x00000000u, 0xFFFFFFFFu };
    static const uint32_t RawBus[2] = { 0x00000002u, 0x00000001u };
    static const uint32_t RawNone[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu };
    static const uint32_t RawHigh[2] = { 0x00000004u, 0xFFFFFFFFu };

    Check(RkgVidRstRawFault(0u, RawBoard, 2u) == RKG_VID_MMU_INT_PAGE,
          "board reading raw 0x00000001/0xffffffff with no page fault to report: the reset line shows fault bits 0x1");
    Check(RkgVidRstRawFault(1u, RawBoard, 2u) == 0u,
          "the same reading when the page fault is reported (Pf = 1): no raw-bit text, the normal line");
    Check(RkgVidRstRawFault(0u, RawStart, 2u) == 0u && RkgVidRstRawFault(0u, RawNone, 2u) == 0u &&
          RkgVidRstRawFault(0u, RawHigh, 2u) == 0u && RkgVidRstRawFault(0u, NULL, 2u) == 0u,
          "raw 0/0xffffffff (board job start), both groups unread, a non-fault bit only and no reading: nothing to show");
    Check(RkgVidRstRawFault(0u, RawBus, 2u) == RKG_VID_MMU_INT_BOTH,
          "a bus error in group 0 and a page fault in group 1: both bits are shown (0x%08x)",
          RkgVidRstRawFault(0u, RawBus, 2u));
  }
}

// =====================================================================================================================
// VID-ENG-RST 硬件超时的归属读数（header-only video_calc.h）：0x380 的 bit5 由单元自己置位结束作业，驱动侧的软件
//   预算不到，因此"驱动没等够"与"单元没回"只能靠三个数分开——启动位写完之后到读到 bit5 的实测 µs、调用方写表里
//   reg032 的阈值、本引擎自 start device 起完成的作业数。判据是 RkgVidJobTmoVerdict，取阈值的查表是 RkgVidWtabValue。
//   真实输入：CTS 切片 `VID-VKV-DEC:cts-video`（HwSch 1）里 36 条
//   `E vdec: job N failed (timeout): ... 0x380 = 0x00000023, fail bits 0x00000020, 0x384/0x388/0x38C =
//   0x00000000/0x00000000/0x00000000, error mb x 0 y 0; iommu status 0x00000019/0x00000019 raw 0x00000000/0x00000000`；
//   同一次上板里 `timed out after ... us (budget 2000000 us)` 0 条，说明当时的 2 秒软件预算没有到过（现为 1.2 s，
//   仍远大于这些实测）。相邻两条超时的间隔
//   取 207 ms、250 ms（4578.624→4578.831→4579.005），即实测值远小于软件预算。
void
TestVidJobTmo (void)
{
  RKG_VID_REG_ENTRY Ent[4];
  uint32_t          Val = 0xDEADBEEFu;

  Section("VID-ENG-RST hardware timeout ownership");

  // 1. 写表查表（RkgVidWtabValue）：按字节偏移找，不按寄存器号；找不到时不动出参。reg032 是偏移 0x080，
  //    与寄存器号 32 差 4 倍，写成 32 就永远查不到阈值，归属会被判成"调用方没给阈值"
  memset(Ent, 0, sizeof(Ent));
  Ent[0].Reg = 0x02Cu; Ent[0].Value = RKG_VID_JOB_IRQ_EN;
  Ent[1].Reg = 0x080u; Ent[1].Value = 0x02CFFFFFu;
  Ent[2].Reg = 0x080u; Ent[2].Value = 0x04FFFFFFu;   // 同一偏移两条：后写的覆盖先写的
  Ent[3].Reg = 0x200u; Ent[3].Value = 0x00001000u;
  Check(RKG_VID_JOB_REG_TIMEOUT == 0x080u,
        "reg032 is the byte offset 0x080 in the common segment (not the register number 32)");
  Check(RkgVidWtabValue(Ent, 4u, RKG_VID_JOB_REG_TIMEOUT, &Val) == 1u && Val == 0x04FFFFFFu,
        "a table with two reg032 entries yields the last one (0x%08x): later writes win", Val);
  Val = 0xDEADBEEFu;
  Check(RkgVidWtabValue(Ent, 2u, RKG_VID_JOB_REG_TIMEOUT, &Val) == 1u && Val == 0x02CFFFFFu,
        "the same table cut to two entries yields the 1080p tier 0x%08x", Val);
  Check(RkgVidWtabValue(Ent, 4u, 32u, &Val) == 0u && Val == 0x02CFFFFFu,
        "the register number 32 does not match any entry: the out parameter keeps its value");
  Check(RkgVidWtabValue(Ent, 4u, 0x02Cu, NULL) == 1u,
        "the value pointer may be omitted (the lookup still reports a hit)");
  Check(RkgVidWtabValue(NULL, 4u, RKG_VID_JOB_REG_TIMEOUT, &Val) == 0u &&
        RkgVidWtabValue(Ent, 0u, RKG_VID_JOB_REG_TIMEOUT, &Val) == 0u,
        "no table (the job has no readable copy) or an empty table: no threshold");

  // 2. 四档与次序（RkgVidJobTmoVerdict）：软件预算先到 → 没给阈值 → 引擎根本没跑起来 → 核停在这一帧
  Check(RkgVidJobTmoVerdict(RKG_VID_JOB_TIMEOUT_US - 1000ull, 0x02CFFFFFu, 20u) == RKG_VID_JOB_TMO_STALLED &&
        RkgVidJobTmoVerdict(26637ull, 0x00EFFFFFu, 20u) == RKG_VID_JOB_TMO_STALLED,
        "the board reading (26637 us of a first-tier job with 20 jobs completed on the engine before it): the core "
        "stopped inside this frame; the threshold is not the suspect");
  Check(RkgVidJobTmoVerdict(RKG_VID_JOB_TIMEOUT_US, 0x02CFFFFFu, 20u) == RKG_VID_JOB_TMO_LATE &&
        RkgVidJobTmoVerdict(5ull * RKG_VID_JOB_TIMEOUT_US, 0x02CFFFFFu, 20u) == RKG_VID_JOB_TMO_LATE,
        "an elapsed time at or past the 1.2 s software budget is late: the per-job timer should have ended the job first");
  Check(RkgVidJobTmoVerdict(RKG_VID_JOB_TIMEOUT_US, RKG_VID_JOB_TMO_NO_THRESHOLD, 0u) == RKG_VID_JOB_TMO_LATE,
        "late wins over a missing threshold: the driver's own timer is the first thing to check");
  Check(RkgVidJobTmoVerdict(207000ull, RKG_VID_JOB_TMO_NO_THRESHOLD, 0u) == RKG_VID_JOB_TMO_NOWATCH &&
        RkgVidJobTmoVerdict(207000ull, RKG_VID_JOB_TMO_NO_THRESHOLD, 20u) == RKG_VID_JOB_TMO_NOWATCH,
        "a write table without reg032 is reported as no threshold whatever the completed count");
  Check(RkgVidJobTmoVerdict(207000ull, 0x00EFFFFFu, 0u) == RKG_VID_JOB_TMO_COLD,
        "no job completed on this engine since the start device: the core never ran (power or write table)");
  Check(RkgVidJobTmoVerdict(0ull, 0x02CFFFFFu, 1u) == RKG_VID_JOB_TMO_STALLED,
        "an unmeasurable elapsed time (start time 0, clock overtaken) still reports the stall, not a new class");

  // 3. 由两个数反推核时钟（RkgVidJobTmoClockMhz）。开发板实测（本切片的 11 条 `done (timeout)` 行）：
  //    26637 us 一档与 80153 us 一档，前者对应阈值 0x00EFFFFF（小于 1920×1088 的第一档）、后者 0x02CFFFFF
  //    （第二档）；两档反推都是 590 MHz 上下，说明超时位确实是从启动位起算的核周期数到点置起来的。
  Check(RkgVidJobTmoClockMhz(26637ull, 0x00EFFFFFu) == 590u,
        "the board's 26637 us with the first tier 0x00efffff implies %u MHz", RkgVidJobTmoClockMhz(26637ull, 0x00EFFFFFu));
  Check(RkgVidJobTmoClockMhz(80153ull, 0x02CFFFFFu) == 588u,
        "the board's 80153 us with the second tier 0x02cfffff implies %u MHz (the same clock, so both fired on the "
        "deadline)", RkgVidJobTmoClockMhz(80153ull, 0x02CFFFFFu));
  Check(RkgVidJobTmoClockMhz(0ull, 0x02CFFFFFu) == 0u &&
        RkgVidJobTmoClockMhz(26637ull, RKG_VID_JOB_TMO_NO_THRESHOLD) == 0u &&
        RkgVidJobTmoClockMhz(26637ull, 0u) == 0u,
        "an unmeasurable elapsed time, a missing threshold or a zero threshold: no clock is derived");
  Check(RkgVidJobTmoClockMhz(1ull, 0x01000000u) == 0u && RkgVidJobTmoClockMhz(100000ull, 0x0100u) == 0u,
        "a quotient outside 1..65535 MHz is not written (16.7 GHz, and below 1 MHz)");

  // 4. 四个短名（RkgVidJobTmoName）：四档各不相同、都非空，未知码是 "?"
  {
    uint32_t K;
    uint32_t Same = 1u;

    for (K = 0u; K < RKG_VID_JOB_TMO_COUNT; K++) {
      uint32_t J;

      if (RkgVidJobTmoName(K) == NULL || RkgVidJobTmoName(K)[0] == '\0') {
        Same = 0u;
      }
      for (J = K + 1u; J < RKG_VID_JOB_TMO_COUNT; J++) {
        if (strcmp(RkgVidJobTmoName(K), RkgVidJobTmoName(J)) == 0) {
          Same = 0u;
        }
      }
    }
    Check(Same == 1u && strcmp(RkgVidJobTmoName(RKG_VID_JOB_TMO_COUNT), "?") == 0,
          "the four classes have four distinct non-empty names; an unknown code prints '?'");
    Check(strstr(RkgVidJobTmoName(RKG_VID_JOB_TMO_STALLED), "stalled") != NULL &&
          strstr(RkgVidJobTmoName(RKG_VID_JOB_TMO_LATE), "late") != NULL &&
          strstr(RkgVidJobTmoName(RKG_VID_JOB_TMO_NOWATCH), "no threshold") != NULL &&
          strstr(RkgVidJobTmoName(RKG_VID_JOB_TMO_COLD), "cold") != NULL,
          "each name carries the word a probe greps for (late / no threshold / cold / stalled)");
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// VID-ENG-RST reg032 floor（调用方给的 hardware timeout 阈值的下限钳制，header-only video_calc.h）：
//   reg032 是单元 1、2 公共段的最后一格（偏移 0x080），计数时钟是 AXI（主线 rkvdec.c 的 rkvdec_schedule_watchdog
//   用 clk_get_rate(axi_clk) 把这一格折成时间）。开发板 20261215-1537（切片 VID-VKV-DEC:cts-video）的 21 条
//   `hardware timeout ownership` 行给出取值分布：12 条 0x00EFFFFF（实测 26545～26950 us）、9 条 0x02CFFFFF
//   （79962～81704 us），反推 577～592 MHz 各行一致；同期 183 个完成作业最慢 14545 us。四档里的前三档
//   （0x00EFFFFF≈26.2 ms、0x02CFFFFF≈78.6 ms、0x04FFFFFF≈140 ms）都短于驱动的每作业上限。
//   本节的判据（VID-D12V-QUE 改过下限的取值）：三个刻度 **Floor < 软件预算 < TDR**、下限的取值、三档被抬起、第四档
//   照用、写表没有这一格时用下限、钳过之后的值不再落进 TDR 窗口、看门狗准时到时归属不是 late，以及日志行的两个数
//   各自正确（RkgVidJobTmoText 的正文逐字核）。
//   vdec.c 里真正写窗口与写行的那三处（启动作业的逐笔替换、屏障之前的补笔、硬件超时的归属读数）不链接进主机
//   单测：笔序与偏移由本文件上面的 step 用例核，实际写进单元的读数由开发板判据给。
// =====================================================================================================================
void
TestVidJobTmoClamp (void)
{
  uint32_t Floor = RkgVidJobTmoFloor();
  uint32_t Use = 0u;
  char     Txt[RKG_VID_JOB_TMO_TXT_MAX];

  Section("VID-ENG-RST reg032 floor");

  // 1. 下限本身：1.0 s × 600 MHz = 6e8 个 AXI 周期（32 位放得下）。三个刻度必须严格递增：下限的 ticks < 软件预算的
  //    ticks < TDR 窗口的 ticks。下限在板上反推的 577～592 MHz 下是 1.01～1.04 s，因此单元自己的看门狗先到、软件定时器
  //    在后、TDR 在最后（VID-D12V-QUE：旧的"下限等于 2 s 预算"会把坏帧拖进 TDR 窗口，设备被移除）
  Check(RKG_VID_JOB_TMO_AXI_MHZ == 600u && RKG_VID_JOB_TMO_FLOOR_US == 1000000u && Floor == 600000000u &&
        Floor == 0x23C34600u,
        "the floor is %u cycles (0x%08x): the %u us floor at %u MHz", Floor, Floor, RKG_VID_JOB_TMO_FLOOR_US,
        RKG_VID_JOB_TMO_AXI_MHZ);
  Check(((uint64_t)Floor < (uint64_t)RKG_VID_JOB_TIMEOUT_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ) &&
        ((uint64_t)RKG_VID_JOB_TIMEOUT_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ <
         (uint64_t)RKG_VID_JOB_TDR_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ) &&
        ((uint64_t)Floor / 592ull) < RKG_VID_JOB_TIMEOUT_US &&
        ((uint64_t)Floor / 577ull) < RKG_VID_JOB_TIMEOUT_US &&
        RKG_VID_JOB_TIMEOUT_US < RKG_VID_JOB_TDR_US,
        "floor %llu ticks < the %llu tick budget < the %llu tick TDR window; at the board's slowest implied clock "
        "(577-592 MHz) the floor lasts %llu-%llu us, shorter than the %llu us budget",
        (unsigned long long)Floor,
        (unsigned long long)(RKG_VID_JOB_TIMEOUT_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ),
        (unsigned long long)(RKG_VID_JOB_TDR_US * (uint64_t)RKG_VID_JOB_TMO_AXI_MHZ),
        (unsigned long long)((uint64_t)Floor / 592ull), (unsigned long long)((uint64_t)Floor / 577ull),
        (unsigned long long)RKG_VID_JOB_TIMEOUT_US);
  Check(((uint64_t)Floor / 65535ull) < RKG_VID_JOB_TIMEOUT_US,
        "at a 65535 MHz clock the floor would last only %llu us: still inside the budget",
        (unsigned long long)((uint64_t)Floor / 65535ull));

  // 2. 三档都短于下限、第四档长于下限（前三档在板上都出现过或可能出现，第四档 0xFFFFFFFF 是 7.2 s 的量级）
  Check(0x00EFFFFFu < Floor && 0x02CFFFFFu < Floor && 0x04FFFFFFu < Floor && RKG_VID_JOB_TMO_FLOOR_MAX > Floor,
        "the three short tiers (0x00efffff, 0x02cfffff, 0x04ffffff) are all below the floor 0x%08x; the fourth "
        "(0xffffffff) is above it", Floor);

  // 3. 钳制（RkgVidJobTmoClamp）：低于下限抬起、恰在下限与高于下限照用、写表没有这一格时用下限；抬起后的值必须
  //    短于软件预算（不再落进 TDR 窗口）
  Check(RkgVidJobTmoClamp(0x00EFFFFFu, 1u, &Use) == 1u && Use == Floor &&
        RkgVidJobTmoClamp(0x02CFFFFFu, 1u, &Use) == 1u && Use == Floor &&
        RkgVidJobTmoClamp(0x04FFFFFFu, 1u, &Use) == 1u && Use == Floor &&
        RkgVidJobTmoClamp(0u, 1u, &Use) == 1u && Use == Floor,
        "the board's two tiers (and the 8K tier, and a zero threshold) are raised to the floor 0x%08x", Use);
  Check(((uint64_t)Use / 592ull) < RKG_VID_JOB_TIMEOUT_US && ((uint64_t)Use / 577ull) < RKG_VID_JOB_TIMEOUT_US,
        "the clamped value 0x%08x lasts %llu-%llu us at the board's clock: shorter than the %llu us software budget "
        "(the unit watchdog ends a stuck frame first, before the driver's timer and the TDR)", Use,
        (unsigned long long)((uint64_t)Use / 592ull), (unsigned long long)((uint64_t)Use / 577ull),
        (unsigned long long)RKG_VID_JOB_TIMEOUT_US);
  Check(RkgVidJobTmoClamp(Floor, 1u, &Use) == 0u && Use == Floor &&
        RkgVidJobTmoClamp(Floor + 1u, 1u, &Use) == 0u && Use == Floor + 1u,
        "a caller value at or just above the floor is kept as it is (0x%08x / 0x%08x)", Floor, Floor + 1u);
  Check(RkgVidJobTmoClamp(0xFFFFFFFFu, 1u, &Use) == 0u && Use == 0xFFFFFFFFu,
        "the 4K probe tier 0xffffffff (about 7.2 s at 600 MHz) is longer than the budget: it is kept, the caller "
        "may watch the core more loosely than the driver does");
  Check(RkgVidJobTmoClamp(RKG_VID_JOB_TMO_NO_THRESHOLD, 0u, &Use) == 1u && Use == Floor &&
        RkgVidJobTmoClamp(0x00EFFFFFu, 0u, &Use) == 1u && Use == Floor,
        "a write table without reg032 (have 0) uses the floor 0x%08x and counts as clamped", Use);
  Use = 0u;
  Check(RkgVidJobTmoClamp(0x02CFFFFFu, 1u, NULL) == 1u && Use == 0u,
        "the out parameter may be omitted (the clamp still reports what it did)");

  // 4. 日志行的正文（RkgVidJobTmoText）：两个数各自正确——调用方那一栏是写表里的原值，实际用的那一栏是写进窗口的值
  Check(RkgVidJobTmoText(0x00EFFFFFu, 1u, Floor, Txt, (uint32_t)sizeof(Txt)) != 0u &&
        strstr(Txt, "caller 0x00efffff / used 0x23c34600, floor 0x23c34600") != NULL &&
        strstr(Txt, "raised to the floor") != NULL,
        "the first-tier line reads: %s", Txt);
  Check(RkgVidJobTmoText(0x02CFFFFFu, 1u, Floor, Txt, (uint32_t)sizeof(Txt)) != 0u &&
        strstr(Txt, "caller 0x02cfffff / used 0x23c34600") != NULL,
        "the second-tier line keeps the caller's own value in its first column: %s", Txt);
  Check(RkgVidJobTmoText(0xFFFFFFFFu, 1u, 0xFFFFFFFFu, Txt, (uint32_t)sizeof(Txt)) != 0u &&
        strstr(Txt, "caller 0xffffffff / used 0xffffffff") != NULL && strstr(Txt, "kept") != NULL,
        "a kept value shows the same number twice and says it is kept: %s", Txt);
  Check(RkgVidJobTmoText(RKG_VID_JOB_TMO_NO_THRESHOLD, 0u, Floor, Txt, (uint32_t)sizeof(Txt)) != 0u &&
        strstr(Txt, "caller none (the write table carries no reg032) / used 0x23c34600") != NULL &&
        strstr(Txt, "the floor is written instead") != NULL,
        "a table without reg032 says none in the caller's column and the floor in the used column: %s", Txt);
  {
    char Small[8];

    Check(RkgVidJobTmoText(0x00EFFFFFu, 1u, Floor, Small, (uint32_t)sizeof(Small)) == 0u && Small[0] == '\0' &&
          RkgVidJobTmoText(0x00EFFFFFu, 1u, Floor, NULL, 32u) == 0u &&
          RkgVidJobTmoText(0x00EFFFFFu, 1u, Floor, Txt, 0u) == 0u,
          "a buffer that cannot hold the line returns 0 and leaves an empty string (no half a line)");
  }

  {
    char     Reused[RKG_VID_JOB_TMO_TXT_MAX];
    uint32_t Long1 = RkgVidJobTmoText(RKG_VID_JOB_TMO_NO_THRESHOLD, 0u, Floor, Reused, (uint32_t)sizeof(Reused));

    (void)RkgVidJobTmoText(0xFFFFFFFFu, 1u, 0xFFFFFFFFu, Reused, (uint32_t)sizeof(Reused));
    Check(Long1 != 0u && strcmp(Reused, "caller 0xffffffff / used 0xffffffff, floor 0x23c34600: kept (at or above "
                              "the floor)") == 0,
          "the same buffer written twice ends at the second line's own end (no tail left over from the longer first "
          "line): '%s'", Reused);
  }

  // 5. 写进窗口的那一笔（RkgVidJobTmoStepVal）：拿一帧带 reg032 的写表按下标逐笔走一遍，只有那一笔的值被换成钳过的
  //    值，笔号与偏移不动；启动位那一笔仍写启动值，屏障与别的条目不受影响。三个反例：不带钳制（AV1 与编码核的同偏移
  //    不是这一格）、不是写（屏障）、不是这一格（reg031）
  {
    static const uint32_t Offs[5] = { 0x030u, 0x07Cu, 0x080u, 0x084u, 0x100u };
    static const uint32_t Vals[5] = { 0x00000182u, 0u, 0x00EFFFFFu, 0u, 0u };
    RKG_VID_REG_ENTRY      Ent[5];
    RKG_VID_JOB_STEP       St;
    uint32_t               Total = RkgVidJobSteps(&RkgVidJobVdec0, 5u);
    uint32_t               I;
    uint32_t               Bad = 0u;
    uint32_t               Clamped = 0u;
    uint32_t               RegStep = 0xFFFFFFFFu;
    uint32_t               StartVal = 0u;

    memset(Ent, 0, sizeof(Ent));
    for (I = 0u; I < 5u; I++) {
      Ent[I].Reg = (uint16_t)Offs[I];
      Ent[I].Value = Vals[I];
    }
    for (I = 0u; I < Total; I++) {
      uint32_t Val;

      if (RkgVidJobStep(&RkgVidJobVdec0, I, Ent, 5u, &St) == 0u) {
        Bad++;
        break;
      }
      Val = RkgVidJobTmoStepVal(&St, RKG_VID_JOB_WIN, 1u, Floor);
      if (Val != St.Val) {
        Clamped++;
      }
      if (St.Off == (RKG_VID_JOB_WIN + RKG_VID_JOB_REG_TIMEOUT)) {
        RegStep = I;
        if (St.Kind != RKG_VID_JOB_ST_WRITE || St.Val != 0x00EFFFFFu || Val != Floor) {
          Bad++;
        }
      }
      if (I + 1u == Total) {
        StartVal = Val;                            /* 最后一笔是启动位 */
      }
    }
    Check(Bad == 0u && RegStep != 0xFFFFFFFFu && Clamped == 1u,
          "of the %u step(s) exactly %u carries reg032 (step %u): its value becomes the floor 0x%08x", Total, Clamped,
          RegStep, Floor);
    Check(StartVal == RKG_VID_JOB_START_VAL,
          "the start bit step still writes 0x%08x (the clamp does not touch it)", StartVal);
    (void)RkgVidJobStep(&RkgVidJobVdec0, RegStep, Ent, 5u, &St);
    Check(RkgVidJobTmoStepVal(&St, RKG_VID_JOB_WIN, 0u, Floor) == St.Val &&
          RkgVidJobTmoStepVal(&St, RKG_VID_JOB_WIN, 1u, Floor) == Floor &&
          RkgVidJobTmoStepVal(&St, RKG_VID_JOB_WIN + 4u, 1u, Floor) == St.Val,
          "that step is replaced only when this engine has the clamp at that offset: with clamp 0 or another user "
          "base it keeps its own value 0x%08x", St.Val);
    {
      RKG_VID_JOB_STEP Z;

      memset(&Z, 0, sizeof(Z));
      Z.Kind = RKG_VID_JOB_ST_BARRIER;
      Z.Off = RKG_VID_JOB_WIN + RKG_VID_JOB_REG_TIMEOUT;
      Z.Val = 0u;
      Check(RkgVidJobTmoStepVal(&Z, RKG_VID_JOB_WIN, 1u, Floor) == 0u &&
            RkgVidJobTmoStepVal(&Z, RKG_VID_JOB_WIN, 1u, Floor) == Z.Val,
            "the barrier step is not a write: it keeps its own value even at the same offset");
    }
  }

  // 6. 归属读数里的核时钟按实际写进窗口的值反推：下限自己按 1000000 us 反推出来是 600 MHz；同一个下限按 1200000 us
  //    反推只有 500 MHz，说明下限不再与软件预算同刻度（VID-D12V-QUE）；调用方的第一档 0x00efffff 在预算时刻推不出来（13 MHz）
  Check(RkgVidJobTmoClockMhz(RKG_VID_JOB_TMO_FLOOR_US, Floor) == 600u &&
        RkgVidJobTmoClockMhz(RKG_VID_JOB_TIMEOUT_US, Floor) == 500u &&
        RkgVidJobTmoClockMhz(RKG_VID_JOB_TIMEOUT_US, 0x00EFFFFFu) == 13u,
        "the implied clock comes from the value written to the window: %u MHz for the floor at its own 1000000 us, "
        "%u MHz for the same floor at the %llu us budget, %u MHz for the first tier at that elapsed time",
        RkgVidJobTmoClockMhz(RKG_VID_JOB_TMO_FLOOR_US, Floor),
        RkgVidJobTmoClockMhz(RKG_VID_JOB_TIMEOUT_US, Floor), (unsigned long long)RKG_VID_JOB_TIMEOUT_US,
        RkgVidJobTmoClockMhz(RKG_VID_JOB_TIMEOUT_US, 0x00EFFFFFu));

  // 7. 单元看门狗准时到时的归属（VID-D12V-QUE）：下限到点（1.0 s）实测远小于软件预算，归属是 cold/stalled、不是 late；
  //    只有越过软件预算（1.2 s）才 late，板上那条 2061 ms 的旧读数就是 late（软件定时器与 TDR 抢同一个时刻）
  Check(RkgVidJobTmoVerdict(RKG_VID_JOB_TMO_FLOOR_US, Floor, 20u) == RKG_VID_JOB_TMO_STALLED &&
        RkgVidJobTmoVerdict(RKG_VID_JOB_TMO_FLOOR_US, Floor, 0u) == RKG_VID_JOB_TMO_COLD &&
        RkgVidJobTmoVerdict(RKG_VID_JOB_TIMEOUT_US - 1000ull, Floor, 20u) == RKG_VID_JOB_TMO_STALLED &&
        RkgVidJobTmoVerdict(RKG_VID_JOB_TIMEOUT_US, Floor, 20u) == RKG_VID_JOB_TMO_LATE &&
        RkgVidJobTmoVerdict(2061000ull, Floor, 20u) == RKG_VID_JOB_TMO_LATE,
        "a watchdog that fires on its floor deadline is not late; only an elapsed time at or past the software budget "
        "is (the board's old 2061 ms reading is late)");
}
