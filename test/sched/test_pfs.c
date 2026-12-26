// test_pfs.c：hosttest_sched 的用例之一，覆盖页错误现场（driver/pfscene_calc.c）——映射变更表、MOVE48 目标、
//   子队列上下文与时间戳链、片元诊断行、片元起点快照环、平铺器上下文、Polygon List 的地址与扫描与出错地址来源、
//   页错误状态字解码、现场扫描的匹配与堆块哨兵。
// 各节的总说明见 test/hosttest_sched.c 开头。本文件单独编译，同 test/hosttest_sched.c、其余 test/sched/test_*.c 与
//   driver 下的 5 份源文件链接成 hosttest_sched.exe（test/run-sched.ps1）；节的先后由 hosttest_sched.c 的 main
//   决定。跨文件共用的类型与各节入口在 hosttest_sched.h 声明；只在本文件用到的辅助保持 static。
// 文档：KMD-RCV-PF、KMD-MEM-KBUF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 开发板实测的输入（原 test/hosttest_sched.c 文件头的对应段落）：
// - 解除映射表（TestPfsUnmapFind）：12-26 文明 6 页错误的分配 #64156（区间 [0x1B986A000, +0x1D000)，24533.9777 s 解除，
//   24534.727 s 出错），其间同一进程 682 次叶级解除、399 次映射（rk3588gpu-kernel.log 356378～360884 行）；其余区间是设想值。
// - 映射变更表（TestPfsHistFind）：同一组出错前四次叶级更新的区间、分配序号 #7100 / #7104 与时刻，出错地址 0x1CE98024B00；
//   MOVE48 目标（TestPfsMov48Targets）：seqno 33 的流 0x1E4060000+2416、同步对象 0x202020，CSIF 96/4/8。
// - 子队列上下文与时间戳链（TestPfsChains）：另一次出错（fence 49110 seqno 35）转储里的初始化流、2416 字节的用户流、
//   两个时间戳查询节点 0x1E3FE0000 / 0x1E3FE0B78 出错时的内容与上下文 0x1FFFDE580。
// - 片元一侧的诊断记录（TestPfsFragDiag）：W 模式出错时报 CS 致命错误的计算子队列 CS 2，初始化流装入的上下文
//   0x1FFFDA500、它的第一个字（同步对象数组）0x1FFFDA000，按上下文基址加 0x100 读到的全零行。
// - 平铺器上下文的取证读法（TestPfsTilerCtx）：计算子队列 CS 2 的初始化流（同上）不给平铺器上下文；出错地址
//   0x10463000000 当作 Polygon List、增长块 0x800000 之后的 0x800040 当作写进块里的 Polygon List。流里的 MOVE48、
//   上下文与帧缓冲描述符的地址和其余字段是按 v10.xml 编出的设想值。
// - Polygon List 的地址与多边形列表区（TestPfsPlistScan）：两次页错误现场 cs1 平铺器上下文字 0～13 的原文
//   00080000009f5480 …（D）与 00080000007e4680 …（P），completed 0x800200 / 0x600200；分类用的字与堆描述符是设想值。
//   当前块一类用开发板实测的 D 段堆描述符原文（base 600000 bottom 731b40 top 7bc800）。
// - 出错地址的来源（TestPfsPlistSource）：开发板实测的 D、P 两段 cs1 的 polygon list +0/+40 两行原文
//   （e40001d898041c86 3f00010463800000 …、e40001d8980350fe …）、出错地址 0x1CE98041680 / 0x1CE98034B00、completed
//   0x800200 → 0x400200 与 0x400200 → 0x600200、块头 next 原文 0000000000400200 / 0000000000600200、堆描述符 base
//   0x600000 / 0x800000。Polygon List 之下的记录（D 的 e40001ce980416d2）是按两行原文的步长往回推的推算值。
// - 页错误状态字的解码（TestPfsFaultDecode）：四个状态字 006002c0、046002c0、206002c0、246002c0，核编号 0、2、16、18，
//   请求者 6，读访问，级别 0。现场扫描的值匹配（TestPfsScan）与哨兵（TestPfsPoison）用九个实测的出错地址；匹配窗口的
//   边界、块序号 41 与池号是设想值。
#include "hosttest_sched.h"

// 映射变更表（driver/pfscene.h）。开发板实测输入：glbench fill 缺省模式组 4209 出错前的四次叶级更新（内核日志 pg upd# 行）：
// 解除 [0x1E40A0000, +0x10000)（rep 1、alloc none）、映射同一段（分配 #7100）、解除 [0x1E4060000, +0x10000)、映射同一段
// （分配 #7104）。分配序号由 pg upd# 行的分配指针对到同一时段 alloc … (#n) 行得出，时刻取行首；出错地址 0x1CE98024B00 取自
// 同一组的 mmu: 行。fence 52859 与第 5 条之后的记录是设想值。
static void
PfsPush (RKG_PFS_HIST *H, uint64_t Va, uint64_t Size, uint32_t Unmap, uint32_t Seq, uint64_t T)
{
  RKG_PFS_HIST_REC R;

  memset(&R, 0, sizeof(R));
  R.Va = Va;
  R.End = Va + Size;
  R.Unmap = Unmap;
  R.AllocSeq = Seq;
  R.Time100ns = T;
  R.Fence = 52859u;
  (void)RkgPfsHistPush(H, &R);
}

void
TestPfsHistFind (void)
{
  static RKG_PFS_HIST H;
  int32_t             Li;
  int32_t             Ui;
  uint32_t            k;
  int                 Hidden;

  Section("KMD-RCV-PF mapping history lookup");
  memset(&H, 0, sizeof(H));
  RkgPfsHistFind(&H, 0x1E4060100ull, &Li, &Ui);
  Check(Li == -1 && Ui == -1 && RkgPfsHistNewest(&H) == -1 && RkgPfsHistOldest(&H) == -1, "空表：两项都 -1，最新 / 最旧都 -1");
  PfsPush(&H, 0x1E40A0000ull, 0x10000ull, 1u, 0u, 57772809270ull);      // upd#39193，5777.280927 s
  PfsPush(&H, 0x1E40A0000ull, 0x10000ull, 0u, 7100u, 57772811390ull);   // upd#39194，5777.281139 s，alloc #7100
  PfsPush(&H, 0x1E4060000ull, 0x10000ull, 1u, 0u, 57772817840ull);      // upd#39201，5777.281784 s
  PfsPush(&H, 0x1E4060000ull, 0x10000ull, 0u, 7104u, 57772818970ull);   // upd#39202，5777.281897 s，alloc #7104
  RkgPfsHistFind(&H, 0x1E4060100ull, &Li, &Ui);
  Check(Li == 3 && H.Rec[3].Unmap == 0u && H.Rec[3].AllocSeq == 7104u,
        "[board] 0x1E4060100：现状 = 第 4 条映射，分配 7104（Li %d）", (int)Li);
  Check(Ui == 2, "[board] 0x1E4060100：最近一次解除 = 第 3 条（Ui %d）", (int)Ui);
  RkgPfsHistFind(&H, 0x1CE98024B00ull, &Li, &Ui);
  Check(Li == -1 && Ui == -1, "[board] 出错地址 0x1CE98024B00：没有覆盖它的变更（%d, %d）", (int)Li, (int)Ui);
  RkgPfsHistFind(&H, 0x1E4070000ull, &Li, &Ui);
  Check(Li == -1 && Ui == -1, "[board] 0x1E4070000（紧挨段尾之后）：区间右开，两项都 -1（%d, %d）", (int)Li, (int)Ui);
  RkgPfsHistFind(&H, 0x1E40AFFF8ull, &Li, &Ui);
  Check(Li == 1 && H.Rec[1].AllocSeq == 7100u && Ui == 0, "[board] 0x1E40AFFF8（段内最后一个字）：映射 7100，解除第 1 条");
  RkgPfsHistFind(&H, 0x1E4060000ull, &Li, &Ui);
  Check(Li == 3 && Ui == 2, "[board] 0x1E4060000（段首）：区间左闭");
  Check(RkgPfsHistNewest(&H) == 3 && RkgPfsHistOldest(&H) == 0 && H.Count == 4u && H.Total == 4ull, "4 条：最新 3、最旧 0");
  // 最新一条是解除：现状与最近解除是同一条
  PfsPush(&H, 0x1E4060000ull, 0x10000ull, 1u, 0u, 57772900000ull);
  RkgPfsHistFind(&H, 0x1E4068000ull, &Li, &Ui);
  Check(Li == 4 && Ui == 4 && H.Rec[4].Unmap == 1u, "再解除 0x1E4060000 一段：现状 = 解除（第 5 条），最近解除同一条");

  // 环满覆盖：记 300 条（各自不重叠）之后最旧的 44 条不可见
  memset(&H, 0, sizeof(H));
  for (k = 0u; k < 300u; k++) {
    PfsPush(&H, 0x100000000ull + (uint64_t)k * 0x10000ull, 0x10000ull, k & 1u, k, k);
  }
  Check(H.Count == RKG_PFS_HIST_LEN && H.Total == 300ull, "记 300 条：有效 %u 条、累计 %llu 条", H.Count,
        (unsigned long long)H.Total);
  Check(RkgPfsHistNewest(&H) == 43 && H.Rec[43].AllocSeq == 299u, "最新一条下标 43（第 300 条）");
  Check(RkgPfsHistOldest(&H) == 44 && H.Rec[44].AllocSeq == 44u, "最旧一条下标 44（第 45 条）");
  Hidden = 1;
  for (k = 0u; k < 44u; k++) {
    RkgPfsHistFind(&H, 0x100000000ull + (uint64_t)k * 0x10000ull + 0x100ull, &Li, &Ui);
    if (Li != -1 || Ui != -1) {
      Hidden = 0;
    }
  }
  Check(Hidden, "最旧的 44 条（第 1～44 条）已被覆盖，查不到");
  RkgPfsHistFind(&H, 0x100000000ull + 44ull * 0x10000ull, &Li, &Ui);
  Check(Li == 44 && Ui == -1, "第 45 条（映射）仍可见，没有覆盖它的解除");
  RkgPfsHistFind(&H, 0x100000000ull + 299ull * 0x10000ull, &Li, &Ui);
  Check(Li == 43 && Ui == 43, "第 300 条（解除）：现状与最近解除都是下标 43");
}

// 解除映射表（driver/pfscene.h）。开发板实测输入：12-26 文明 6 出错的分配 #64156 在 24533.9777 s 解除
// [0x1B986A000, 0x1B9887000)，0.75 s 后（24534.727 s）着色器读 0x1B986A000；这期间同一进程有 682 次叶级解除、399 次映射
// （kernel.log 356378～360884 行），映射变更表 256 条装不下，归属行当时误写 never unmapped in the recorded window。
// 其间各次更新的区间是设想值（互不重叠、不覆盖出错地址）。
static void
PfsUnmapRec (RKG_PFS_HIST_REC *R, uint64_t Va, uint64_t Size, uint32_t Unmap, uint64_t T)
{
  memset(R, 0, sizeof(*R));
  R->Va = Va;
  R->End = Va + Size;
  R->Unmap = Unmap;
  R->Time100ns = T;
  R->Fence = 69416u;
}

void
TestPfsUnmapFind (void)
{
  static RKG_PFS_HIST   H;
  static RKG_PFS_UNMAPS U;
  RKG_PFS_HIST_REC      R;
  int32_t               Li;
  int32_t               Ui;
  int32_t               Uj;
  uint32_t              k;
  uint32_t              Maps;
  uint32_t              Unmaps;
  const uint64_t        FaultVa = 0x1B986A000ull;

  Section("KMD-RCV-PF unmap history lookup");
  memset(&H, 0, sizeof(H));
  memset(&U, 0, sizeof(U));
  Check(RkgPfsUnmapFind(&U, FaultVa) == -1 && RkgPfsUnmapOldest(&U) == -1 && U.Total == 0ull, "空表：查不到，最旧 -1");
  PfsUnmapRec(&R, FaultVa, 0x1D000ull, 0u, 245337415000ull);
  Check(RkgPfsUnmapPush(&U, &R) == RKG_PFS_UNMAP_LEN && U.Count == 0u, "映射记录不进解除映射表");

  // 出错那段的映射与解除，同时记进两张表（与 vm.c 的 RkgVmMapHistNote 一样）
  (void)RkgPfsHistPush(&H, &R);
  PfsUnmapRec(&R, FaultVa, 0x1D000ull, 1u, 245339777000ull);
  (void)RkgPfsHistPush(&H, &R);
  Check(RkgPfsUnmapPush(&U, &R) == 0u && U.Count == 1u, "解除记进第 0 条");
  // 其间 682 次解除、399 次映射，交替写，区间都在出错地址之外
  Maps = 0u;
  Unmaps = 0u;
  for (k = 0u; k < 682u + 399u; k++) {
    uint32_t IsUnmap = (k % 8u) < 5u && Unmaps < 682u ? 1u : (Maps < 399u ? 0u : 1u);

    PfsUnmapRec(&R, 0x200000000ull + (uint64_t)k * 0x20000ull, 0x17000ull, IsUnmap, 245339778000ull + k * 6900ull);
    (void)RkgPfsHistPush(&H, &R);
    if (IsUnmap != 0u) {
      (void)RkgPfsUnmapPush(&U, &R);
      Unmaps++;
    } else {
      Maps++;
    }
  }
  Check(Unmaps == 682u && Maps == 399u && U.Total == 683ull, "[board] 期间 682 次解除、399 次映射；解除映射表累计 %llu 条",
        (unsigned long long)U.Total);
  RkgPfsHistFind(&H, FaultVa, &Li, &Ui);
  Check(Li == -1 && Ui == -1, "[board] 映射变更表 256 条已挤出出错那段（%d, %d）：旧的归属行在这里误报", (int)Li, (int)Ui);
  Uj = RkgPfsUnmapFind(&U, FaultVa);
  Check(Uj == 0 && U.Rec[0].Time100ns == 245339777000ull && U.Rec[0].End == FaultVa + 0x1D000ull,
        "[board] 解除映射表查到出错地址在 24533977 ms 解除（下标 %d）", (int)Uj);
  Check(RkgPfsUnmapFind(&U, FaultVa + 0x1D000ull) == -1, "区间右开：段尾之后查不到");
  Check(RkgPfsUnmapFind(&U, FaultVa + 0x1CFF8ull) == 0, "段内最后一个字查得到");

  // 同一段再解除一次：取最新的一条
  PfsUnmapRec(&R, FaultVa, 0x10000ull, 1u, 245340000000ull);
  (void)RkgPfsUnmapPush(&U, &R);
  Uj = RkgPfsUnmapFind(&U, FaultVa);
  Check(Uj == 683 && U.Rec[Uj].Time100ns == 245340000000ull, "同一段解除两次：取最新一条（下标 %d）", (int)Uj);
  Check(RkgPfsUnmapFind(&U, FaultVa + 0x18000ull) == 0, "新一条只覆盖前 64 KiB：后面仍是旧一条");

  // 环满覆盖：再写 RKG_PFS_UNMAP_LEN 条之后出错那段被挤出，最旧一条是写满后的下一条
  for (k = 0u; k < RKG_PFS_UNMAP_LEN; k++) {
    PfsUnmapRec(&R, 0x300000000ull + (uint64_t)k * 0x10000ull, 0x10000ull, 1u, 245350000000ull + k);
    (void)RkgPfsUnmapPush(&U, &R);
  }
  Check(U.Count == RKG_PFS_UNMAP_LEN && U.Total == 684ull + RKG_PFS_UNMAP_LEN, "再写满一圈：有效 %u 条、累计 %llu 条", U.Count,
        (unsigned long long)U.Total);
  Check(RkgPfsUnmapFind(&U, FaultVa) == -1, "出错那段已被挤出");
  Check(RkgPfsUnmapOldest(&U) == (int32_t)(U.Next % RKG_PFS_UNMAP_LEN) &&
            U.Rec[RkgPfsUnmapOldest(&U)].Time100ns == 245350000000ull,
        "最旧一条是写满后下一条要覆盖的那一条");
}

// MOVE48 目标（driver/pfscene.h）。开发板实测输入：组 4209 的 seqno 33 推入行 stream 1e4060000+2416、sync 202020，
// latest_flush 0；CSIF 的 cs_reg_count 96、unpreserved_cs_reg_count 4、scoreboard 8（寄存器号 92 / 94，
// docs/d3d-umd/present/blt-swapchain/design.md 的"本板得 92"一条，与 driver/jobseq.h 开头的开发板取值）。
void
TestPfsMov48Targets (void)
{
  RKG_PFS_TARGET T[RKG_PFS_TARGETS_MAX];
  JS_PARAMS      P;
  CSF_U64        Instrs[JS_INSTRS_PER_JOB];
  uint64_t       W[48];
  uint32_t       n;
  uint32_t       Nt;
  uint32_t       k;

  Section("KMD-RCV-PF mov48 targets");
  memset(&P, 0, sizeof(P));
  Check(JsParamsFromCsif(&P, 96u, 4u, 8u) == JS_OK && P.AddrReg == 92u && P.ValReg == 94u, "[board] CSIF 96/4/8 → r92 / r94");
  P.CsStart = 0x1E4060000ull;
  P.CsSize = 2416u;
  P.SyncAddr = 0x202020ull;
  P.LatestFlush = 0u;
  n = JsPrepare(&P, Instrs);
  Nt = RkgPfsMov48Targets(Instrs, n, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 2u, "[board] JsPrepare 的 16 条里目标恰为 2 个（得 %u）", Nt);
  Check(Nt >= 1u && T[0].Va == 0x1E4060000ull && T[0].Reg == 92u && T[0].Word == 2u && T[0].Src == RKG_PFS_SRC_STREAM,
        "[board] 第 1 个：0x1E4060000（MOV48 r92，第 2 个字）");
  Check(Nt >= 2u && T[1].Va == 0x202020ull && T[1].Reg == 92u && T[1].Word == 6u, "[board] 第 2 个：0x202020（MOV48 r92，第 6 个字）");
  Check((Instrs[7] >> 56) == 1u && (Instrs[7] & 0xFFFFFFFFFFFFull) == 1u, "[board] MOV48 r94, #1 的立即数 1 < 0x1000，不计");

  // 同一立即数两次只计一次；第二段流按已有的去重，来源记 init
  memset(W, 0, sizeof(W));
  W[0] = (1ull << 56) | (10ull << 48) | 0x5000ull;
  W[1] = (1ull << 56) | (12ull << 48) | 0x5000ull;
  W[2] = (1ull << 56) | (10ull << 48) | 0x6000ull;
  Nt = RkgPfsMov48Targets(W, 3u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 2u && T[0].Va == 0x5000ull && T[0].Reg == 10u && T[1].Va == 0x6000ull && T[1].Word == 2u,
        "0x5000 出现两次只计一次，按首次出现记 r10；0x6000 是第 2 个");
  W[3] = (1ull << 56) | (14ull << 48) | 0x5000ull;
  W[4] = (1ull << 56) | (14ull << 48) | 0x7000ull;
  Nt = RkgPfsMov48Targets(&W[3], 2u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  Check(Nt == 3u && T[2].Va == 0x7000ull && T[2].Src == RKG_PFS_SRC_INIT && T[2].Word == 1u,
        "第二段流：0x5000 已有不再计，0x7000 记为 init 第 1 个字");

  // 边界：0xFFF 不计、0x1000 计；48 位立即数取满
  W[0] = (1ull << 56) | (3ull << 48) | 0xFFFull;
  W[1] = (1ull << 56) | (3ull << 48) | 0x1000ull;
  W[2] = (1ull << 56) | (3ull << 48) | 0xFFFFFFFFFFFFull;
  Nt = RkgPfsMov48Targets(W, 3u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 2u && T[0].Va == 0x1000ull && T[1].Va == 0xFFFFFFFFFFFFull, "立即数 0xFFF 不计，0x1000 与 0xFFFFFFFFFFFF 计");

  // 位 [63:56] 不是 1 的字不计：MOVE32（操作码 2）、CALL（32）、操作码 0x81
  W[0] = (2ull << 56) | (94ull << 48) | 0x1E4060000ull;
  W[1] = (32ull << 56) | (92ull << 40) | (94ull << 32);
  W[2] = (0x81ull << 56) | 0x1E4060000ull;
  Nt = RkgPfsMov48Targets(W, 3u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 0u, "MOVE32、CALL 与操作码 0x81 的字都不计（得 %u）", Nt);

  // 超过上限截断：40 个不同目标，返回值等于上限 32，前 32 个按次序
  for (k = 0u; k < 40u; k++) {
    W[k] = (1ull << 56) | (4ull << 48) | (0x10000ull + (uint64_t)k * 0x40ull);
  }
  Nt = RkgPfsMov48Targets(W, 40u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == RKG_PFS_TARGETS_MAX && T[31].Va == 0x10000ull + 31ull * 0x40ull, "40 个目标截到 %u 个，第 32 个是 0x107C0", Nt);
  Nt = RkgPfsMov48Targets(W, 40u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  Check(Nt == RKG_PFS_TARGETS_MAX, "已满时第二段流不再追加，返回值仍是上限");
}

// 子队列上下文、时间戳链、节点邻近的行与提交前快照的行（driver/pfscene.h）。开发板实测输入取自 zink glbench fill 缺省模式
// 第 28 次运行的 pfdump #4（组 4191 CSG 3 CS 2 fence 49110 seqno 35）：
//   - 初始化流 init +0 的两个字 015a0001fffde580 1700000000000003（MOVE48 r90 装子队列上下文 0x1FFFDE580）；
//   - 用户流 stream 1e3ff0000+2416 的 302 个字（下面的 PfsBoardStream，逐字取自 stream 行）；
//   - target 1e3fe0000 行与 target 1e3fe0b78 行的前 3 个字（两个时间戳查询节点出错时的 next、reports、avail）；
//   - 出错地址 0x1CE98041780 取自同一批运行另一次页错误的 mmu: 行，当作读不到的 next。
// 两条链的 head / tail 期望值（ts {0x1E3FE0B78, 0x1E3FE0B78}、ts_done {0x1E3FE0000, 0x1E3FE0B78}）是按转储推出的读数，
// 不是开发板读到的上下文 +0x60～+0x7F（这一版转储没有读那一段）。行集合的期望值由脚本按 pfscene.h 的规则从同一份流算出。
static const uint64_t PfsBoardStream[302] = {
  0x0300000000010000ull, 0x01420001fff05180ull, 0x2800420000f80010ull, 0x01420001e3fe0000ull,
  0x144c5a00000f0070ull, 0x0300000000010000ull, 0x16004c0030000003ull, 0x16004d0030000002ull,
  0x114c420000000000ull, 0x1600000060000001ull, 0x15424e0000030000ull, 0x114e420000000000ull,
  0x154c5a00000f0070ull, 0x0300000000010000ull, 0x0144000500000001ull, 0x01420001fff05180ull,
  0x1544420000030018ull, 0x0300000000010000ull, 0x01420001fff05180ull, 0x01440001e3fe0020ull,
  0x024a000000000001ull, 0x16004a0000000009ull, 0x1446420000030010ull, 0x1448420000030018ull,
  0x0300000000010000ull, 0x1546440000030010ull, 0x1548440000030018ull, 0x1142420000000020ull,
  0x1144440000000020ull, 0x104a4a00ffffffffull, 0x16004a001000fff7ull, 0x14425a0000030000ull,
  0x0300000000010000ull, 0x1142420000000000ull, 0x1144540000000001ull, 0x3500424410000000ull,
  0x14425a0000030000ull, 0x0300000000010000ull, 0x1142420000000010ull, 0x1144560000000001ull,
  0x3500424410000000ull, 0x0100000000000000ull, 0x02080000e3fe0040ull, 0x020900000b000001ull,
  0x01100001fffdeec0ull, 0x01180001e3fe00c0ull, 0x0220000000000000ull, 0x0221000000000000ull,
  0x0222000000000000ull, 0x0223000000000000ull, 0x0224000000000000ull, 0x0225000000000001ull,
  0x0226000000000001ull, 0x0227000000000001ull, 0x14425a0000010008ull, 0x0300000000010000ull,
  0x1042420000000001ull, 0x10434200fffffff8ull, 0x1600430040000001ull, 0x0242000000000003ull,
  0x15425a0000010008ull, 0x0300000000010000ull, 0x10434200fffffffdull, 0x1600430030000003ull,
  0x0300000000080000ull, 0x1700000000000003ull, 0x1600000060000013ull, 0x10434200fffffffcull,
  0x1600430030000003ull, 0x0300000000100000ull, 0x1700000000000004ull, 0x160000006000000eull,
  0x10434200fffffffbull, 0x1600430030000003ull, 0x0300000000200000ull, 0x1700000000000005ull,
  0x1600000060000009ull, 0x10434200fffffffaull, 0x1600430030000003ull, 0x0300000000400000ull,
  0x1700000000000006ull, 0x1600000060000004ull, 0x10434200fffffff9ull, 0x1600430030000002ull,
  0x0300000000800000ull, 0x1700000000000007ull, 0x0400000000000001ull, 0x14425a0000070000ull,
  0x0300000000010000ull, 0x1142420000000020ull, 0x0146000000000001ull, 0x10454400fffffffdull,
  0x1600450030000002ull, 0x3301424600080005ull, 0x160000006000000full, 0x10454400fffffffcull,
  0x1600450030000002ull, 0x3301424600100005ull, 0x160000006000000bull, 0x10454400fffffffbull,
  0x1600450030000002ull, 0x3301424600200005ull, 0x1600000060000007ull, 0x10454400fffffffaull,
  0x1600450030000002ull, 0x3301424600400005ull, 0x1600000060000003ull, 0x10454400fffffff9ull,
  0x1600450030000001ull, 0x3301424600800005ull, 0x01420001e3fe0b78ull, 0x144c5a00000f0060ull,
  0x0300000000010000ull, 0x16004c0030000003ull, 0x16004d0030000002ull, 0x114c420000000000ull,
  0x1600000060000001ull, 0x15424e0000030000ull, 0x114e420000000000ull, 0x154c5a00000f0060ull,
  0x0300000000010000ull, 0x0144000600000000ull, 0x01420001fff051a0ull, 0x1544420000030018ull,
  0x14425a0000030060ull, 0x0300000000010000ull, 0x1600420030000001ull, 0x1600430020000016ull,
  0x1444420000030008ull, 0x0300000000010000ull, 0x1600440030000001ull, 0x1600450020000001ull,
  0x2800440000f80010ull, 0x1446420000030000ull, 0x0300000000010000ull, 0x0148000000000000ull,
  0x1548420000030000ull, 0x144c5a00000f0070ull, 0x0300000000010000ull, 0x16004c0030000003ull,
  0x16004d0030000002ull, 0x114c420000000000ull, 0x1600000060000001ull, 0x15424e0000030000ull,
  0x114e420000000000ull, 0x154c5a00000f0070ull, 0x0300000000010000ull, 0x1142460000000000ull,
  0x160042003000ffebull, 0x160043003000ffeaull, 0x0142000000000000ull, 0x15425a0000030060ull,
  0x0300000000010000ull, 0x0300000000f80000ull, 0x14425a0000030000ull, 0x0300000000010000ull,
  0x1142420000000020ull, 0x0144000000000001ull, 0x3300424400000005ull, 0x14425a0000030000ull,
  0x0300000000010000ull, 0x1142420000000010ull, 0x1144560000000003ull, 0x3500424410000000ull,
  0x0300000000010000ull, 0x01420001fff051a0ull, 0x01440001e3fe0b90ull, 0x024a000000000001ull,
  0x16004a0000000009ull, 0x1446420000030010ull, 0x1448420000030018ull, 0x0300000000010000ull,
  0x1546440000030010ull, 0x1548440000030018ull, 0x1142420000000020ull, 0x1144440000000020ull,
  0x104a4a00ffffffffull, 0x16004a001000fff7ull, 0x14425a0000030000ull, 0x0300000000010000ull,
  0x1142420000000000ull, 0x1144540000000003ull, 0x3500424410000000ull, 0x14425a0000030000ull,
  0x0300000000010000ull, 0x1142420000000010ull, 0x1144560000000004ull, 0x3500424410000000ull,
  0x0100000000000000ull, 0x02080000e3fe0bb0ull, 0x020900000b000001ull, 0x01100001fffdeec0ull,
  0x01180001e3fe0c40ull, 0x0220000000000000ull, 0x0221000000000000ull, 0x0222000000000000ull,
  0x0223000000000000ull, 0x0224000000000000ull, 0x0225000000000001ull, 0x0226000000000001ull,
  0x0227000000000001ull, 0x14425a0000010008ull, 0x0300000000010000ull, 0x1042420000000001ull,
  0x10434200fffffff8ull, 0x1600430040000001ull, 0x0242000000000003ull, 0x15425a0000010008ull,
  0x0300000000010000ull, 0x10434200fffffffdull, 0x1600430030000003ull, 0x0300000000080000ull,
  0x1700000000000003ull, 0x1600000060000013ull, 0x10434200fffffffcull, 0x1600430030000003ull,
  0x0300000000100000ull, 0x1700000000000004ull, 0x160000006000000eull, 0x10434200fffffffbull,
  0x1600430030000003ull, 0x0300000000200000ull, 0x1700000000000005ull, 0x1600000060000009ull,
  0x10434200fffffffaull, 0x1600430030000003ull, 0x0300000000400000ull, 0x1700000000000006ull,
  0x1600000060000004ull, 0x10434200fffffff9ull, 0x1600430030000002ull, 0x0300000000800000ull,
  0x1700000000000007ull, 0x0400000000000001ull, 0x14425a0000070000ull, 0x0300000000010000ull,
  0x1142420000000020ull, 0x0146000000000001ull, 0x10454400fffffffdull, 0x1600450030000002ull,
  0x3301424600080005ull, 0x160000006000000full, 0x10454400fffffffcull, 0x1600450030000002ull,
  0x3301424600100005ull, 0x160000006000000bull, 0x10454400fffffffbull, 0x1600450030000002ull,
  0x3301424600200005ull, 0x1600000060000007ull, 0x10454400fffffffaull, 0x1600450030000002ull,
  0x3301424600400005ull, 0x1600000060000003ull, 0x10454400fffffff9ull, 0x1600450030000001ull,
  0x3301424600800005ull, 0x0300000000f80000ull, 0x0242000000000000ull, 0x2400420000000011ull,
  0x0300000000010000ull, 0x14485a0000030070ull, 0x0300000000010000ull, 0x1600480030000001ull,
  0x160049002000000aull, 0x14425a0000030000ull, 0x0300000000010000ull, 0x1142420000000000ull,
  0x1144540000000004ull, 0x3500424410000000ull, 0x14425a0000030000ull, 0x0300000000010000ull,
  0x1142420000000010ull, 0x1144560000000005ull, 0x3500424410000000ull, 0x1600480030000001ull,
  0x1600490020000008ull, 0x1444480000030010ull, 0x0246000000000001ull, 0x0300000000010000ull,
  0x2600444600000005ull, 0x1448480000030000ull, 0x0300000000010000ull, 0x160048003000fff9ull,
  0x160049003000fff8ull, 0x0148000000000000ull, 0x15485a0000030070ull, 0x0300000000010000ull,
  0x1154540000000004ull, 0x1156560000000005ull, 0x1158580000000003ull, 0x0300000000ff0000ull,
  0x14425a0000030000ull, 0x0300000000010000ull, 0x1444420000010028ull, 0x0300000000010000ull,
  0x1600440020000002ull, 0x15445a000001000cull, 0x0300000000010000ull, 0x0242000000000000ull,
  0x2400420000000011ull, 0x0300000000010000ull,
};

typedef struct _PFS_FAKE_NODE {
  uint64_t Va;
  uint64_t W[RKG_PFS_NODE_WORDS];
} PFS_FAKE_NODE;

typedef struct _PFS_FAKE_MEM {
  const PFS_FAKE_NODE *Node;
  uint32_t             N;
  uint32_t             Reads;    // 读函数被调用的次数
} PFS_FAKE_MEM;

// RKG_PFS_READ：表里有这个地址就给 3 个字，没有就当作没有映射（返回 0）
static uint32_t
PfsFakeRead (void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  PFS_FAKE_MEM *M = (PFS_FAKE_MEM *)Arg;
  uint32_t      I;

  M->Reads++;
  for (I = 0u; I < M->N; I++) {
    if (M->Node[I].Va == Va && Words == RKG_PFS_NODE_WORDS) {
      memcpy(W, M->Node[I].W, sizeof(M->Node[I].W));
      return Words;
    }
  }
  return 0u;
}

void
TestPfsChains (void)
{
  static const PFS_FAKE_NODE Board[2] = {
    { 0x1E3FE0000ull, { 0x1E3FE0B78ull, 0x1FFF05180ull, 0x1FFF01060ull } },   // target 1e3fe0000 行
    { 0x1E3FE0B78ull, { 0x0ull, 0x1FFF051A0ull, 0x1FFF01068ull } },           // target 1e3fe0b78 行
  };
  static const uint64_t PreLines[17] = {   // 脚本算出：11 个用户流目标各取所在行与后一行，按次序去重
    0x1FFF05180ull, 0x1FFF051C0ull, 0x1E3FE0000ull, 0x1E3FE0040ull, 0x500000000ull, 0x500000040ull,
    0x1FFFDEEC0ull, 0x1FFFDEF00ull, 0x1E3FE00C0ull, 0x1E3FE0100ull, 0x1E3FE0B40ull, 0x1E3FE0B80ull,
    0x600000000ull, 0x600000040ull, 0x1E3FE0BC0ull, 0x1E3FE0C40ull, 0x1E3FE0C80ull,
  };
  uint64_t       Init[2] = { 0x015A0001FFFDE580ull, 0x1700000000000003ull };
  RKG_PFS_TARGET T[RKG_PFS_TARGETS_MAX];
  RKG_PFS_TARGET One;
  RKG_PFS_CHAIN  Ts;
  RKG_PFS_CHAIN  Done;
  RKG_PFS_NODE   Nodes[RKG_PFS_CHAIN_MAX];
  PFS_FAKE_NODE  Fake[6];
  PFS_FAKE_MEM   M;
  uint64_t       Ctx[RKG_PFS_CTX_BYTES / 8u];
  uint64_t       Lines[RKG_PFS_PRE_LINES_MAX];
  uint64_t       W[40];
  uint32_t       Nt;
  uint32_t       N;
  uint32_t       Stop;
  uint64_t       StopVa;
  uint32_t       k;
  int            Same;

  Section("KMD-RCV-PF subqueue context and timestamp chains");
  // 上下文目标的判定
  Nt = RkgPfsMov48Targets(PfsBoardStream, 302u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(Nt == 11u, "[board] 用户流 2416 字节里有 11 个 MOVE48 目标（得 %u）", Nt);
  Check(RkgPfsFindCtx(T, Nt) == -1, "[board] 用户流里没有子队列上下文目标（目标都不来自初始化流）");
  Nt = RkgPfsMov48Targets(Init, 2u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  Check(Nt == 12u, "[board] 加上初始化流共 12 个目标，与 pfdump #4 首行的 12 mov48 target(s) 相同（得 %u）", Nt);
  Check(RkgPfsFindCtx(T, Nt) == 11 && T[11].Va == 0x1FFFDE580ull && T[11].Reg == RKG_PFS_CTX_REG && T[11].Src == RKG_PFS_SRC_INIT,
        "[board] 第 12 个（init +0 的 MOVE48 r90）是子队列上下文 0x1FFFDE580");
  Init[0] = 0x01420001FFFDE580ull;   // 设想值：同一地址，目的寄存器为 r66
  N = RkgPfsMov48Targets(Init, 2u, RKG_PFS_SRC_INIT, T, 0u, RKG_PFS_TARGETS_MAX);
  Check(N == 1u && T[0].Reg == 66u && !RkgPfsIsCtxTarget(&T[0]) && RkgPfsFindCtx(T, N) == -1, "同一地址由 r66 装入：不判为上下文");
  memset(&One, 0, sizeof(One));
  One.Va = 0x1FFFDE580ull;
  One.Reg = RKG_PFS_CTX_REG;
  One.Src = RKG_PFS_SRC_STREAM;
  Check(!RkgPfsIsCtxTarget(&One), "r90 但来自用户流：不判为上下文（上下文只在队列的初始化流里装入）");

  // 链头解析：上下文前 2 个字取 pfdump #4 的 target 1fffde580 行，+0x60～+0x7F 填按转储推出的读数
  memset(Ctx, 0, sizeof(Ctx));
  Ctx[0] = 0x00000001FFFDE000ull;
  Ctx[1] = 0x0000000000000005ull;
  Ctx[12] = 0x1E3FE0B78ull;
  Ctx[13] = 0x1E3FE0B78ull;
  Ctx[14] = 0x1E3FE0000ull;
  Ctx[15] = 0x1E3FE0B78ull;
  RkgPfsCtxChains(Ctx, &Ts, &Done);
  Check(Ts.Head == 0x1E3FE0B78ull && Ts.Tail == 0x1E3FE0B78ull, "ts_chain（+0x60）= {0x1E3FE0B78, 0x1E3FE0B78}");
  Check(Done.Head == 0x1E3FE0000ull && Done.Tail == 0x1E3FE0B78ull, "ts_done_chain（+0x70）= {0x1E3FE0000, 0x1E3FE0B78}");

  // 顺链：开发板的两个节点
  M.Node = Board;
  M.N = 2u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(Ts.Head, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && Nodes[0].Va == 0x1E3FE0B78ull && Nodes[0].W[0] == 0u && Nodes[0].W[1] == 0x1FFF051A0ull &&
        Stop == RKG_PFS_WALK_END && StopVa == 0u, "[board] ts 链：1 个节点 0x1E3FE0B78（next 0、reports 0x1FFF051A0），读到 next = 0 停");
  N = RkgPfsChainWalk(Done.Head, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 2u && Nodes[0].Va == 0x1E3FE0000ull && Nodes[0].W[0] == 0x1E3FE0B78ull && Nodes[0].W[2] == 0x1FFF01060ull &&
        Nodes[1].Va == 0x1E3FE0B78ull && Stop == RKG_PFS_WALK_END, "[board] ts_done 链：0x1E3FE0000 → 0x1E3FE0B78 → 结束");
  M.Reads = 0u;
  N = RkgPfsChainWalk(0u, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 0u && Stop == RKG_PFS_WALK_END && M.Reads == 0u, "head 为 0 的链不顺读（读函数没被调用）");

  // 防环：next 指回自身只读一次；两个节点互指各读一次
  memset(Fake, 0, sizeof(Fake));
  Fake[0].Va = 0x1E3FE0B78ull;
  Fake[0].W[0] = 0x1E3FE0B78ull;
  M.Node = Fake;
  M.N = 1u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && M.Reads == 1u && Stop == RKG_PFS_WALK_LOOP && StopVa == 0x1E3FE0B78ull, "next 指回自身：只读一次，停在 loop");
  Fake[0].W[0] = 0x1E3FE0000ull;
  Fake[1].Va = 0x1E3FE0000ull;
  Fake[1].W[0] = 0x1E3FE0B78ull;
  M.N = 2u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 2u && M.Reads == 2u && Stop == RKG_PFS_WALK_LOOP && StopVa == 0x1E3FE0B78ull, "两个节点互指：各读一次，停在 loop");

  // 读不到：next 是出错地址 0x1CE98041780（不属于任何分配）；不按 8 字节对齐的 next 不读
  Fake[0].W[0] = 0x1CE98041780ull;
  M.N = 1u;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && Stop == RKG_PFS_WALK_UNMAPPED && StopVa == 0x1CE98041780ull,
        "[board] next = 出错地址 0x1CE98041780：读到 1 个节点后停在 not mapped");
  Fake[0].W[0] = 0x1E3FE0B7Cull;
  M.Reads = 0u;
  N = RkgPfsChainWalk(0x1E3FE0B78ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == 1u && M.Reads == 1u && Stop == RKG_PFS_WALK_UNMAPPED && StopVa == 0x1E3FE0B7Cull, "next 不按 8 字节对齐：不读，按读不到停");

  // 上限：5 个节点的链只读 4 个，停在第 5 个
  for (k = 0u; k < 5u; k++) {
    Fake[k].Va = 0x10000ull + k * 0x40ull;
    Fake[k].W[0] = (k < 4u) ? 0x10000ull + (k + 1u) * 0x40ull : 0u;
  }
  M.N = 5u;
  N = RkgPfsChainWalk(0x10000ull, PfsFakeRead, &M, Nodes, RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
  Check(N == RKG_PFS_CHAIN_MAX && Stop == RKG_PFS_WALK_LIMIT && StopVa == 0x10100ull, "5 个节点的链：读 4 个，停在第 5 个 0x10100");

  // 节点邻近的行（出错时）
  N = RkgPfsNodeLines(0x1E3FE0B78ull, RKG_PFS_NODE_BYTES, Lines, 0u, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 3u && Lines[0] == 0x1E3FE0B00ull && Lines[1] == 0x1E3FE0B40ull && Lines[2] == 0x1E3FE0B80ull,
        "[board] 节点 0x1E3FE0B78（跨两行）→ 0x1E3FE0B00、0x1E3FE0B40、0x1E3FE0B80");
  N = RkgPfsNodeLines(0x1E3FE0000ull, RKG_PFS_NODE_BYTES, Lines, N, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 5u && Lines[3] == 0x1E3FDFFC0ull && Lines[4] == 0x1E3FE0000ull,
        "[board] 再加节点 0x1E3FE0000 → 0x1E3FDFFC0、0x1E3FE0000，两节点共 5 行");
  N = RkgPfsNodeLines(0x1E3FE0B78ull, RKG_PFS_NODE_BYTES, Lines, N, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 5u, "同一节点再算一次：去重，仍 5 行");
  N = RkgPfsNodeLines(0x10ull, RKG_PFS_NODE_BYTES, Lines, 0u, RKG_PFS_DUMP_LINES_MAX);
  Check(N == 1u && Lines[0] == 0x0ull, "首字节在第 0 行：没有前一行，只有第 0 行");
  N = RkgPfsNodeLines(0x1E3FE0B78ull, RKG_PFS_NODE_BYTES, Lines, 0u, 2u);
  Check(N == 2u && Lines[1] == 0x1E3FE0B40ull, "上限 2 行：截在前 2 行");

  // 提交前快照的行：11 个用户流目标
  Nt = RkgPfsMov48Targets(PfsBoardStream, 302u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  N = RkgPfsTargetLines(T, Nt, Lines, RKG_PFS_PRE_LINES_MAX);
  Same = (N == 17u);
  for (k = 0u; Same && k < 17u; k++) {
    Same = (Lines[k] == PreLines[k]);
  }
  Check(Same, "[board] 11 个目标 → 17 行，与脚本算出的次序逐行相同（得 %u 行）", N);
  Check(N >= 12u && Lines[10] == 0x1E3FE0B40ull && Lines[11] == 0x1E3FE0B80ull,
        "[board] 含节点 0x1E3FE0B78 所在的 0x1E3FE0B40（next 是该行第 8 个字）与后一行 0x1E3FE0B80");
  // 上限：40 个相距 0x100 的目标，前 32 个各 2 行 = 64 行
  for (k = 0u; k < 40u; k++) {
    W[k] = (1ull << 56) | (66ull << 48) | (0x20000ull + (uint64_t)k * 0x100ull);
  }
  Nt = RkgPfsMov48Targets(W, 40u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
  N = RkgPfsTargetLines(T, Nt, Lines, RKG_PFS_PRE_LINES_MAX);
  Check(Nt == RKG_PFS_TARGETS_MAX && N == RKG_PFS_PRE_LINES_MAX && Lines[63] == 0x20000ull + 31ull * 0x100ull + 0x40ull,
        "40 个目标截到 32 个，共 64 行，最后一行是第 32 个目标的后一行");
}

// PanVK 片元一侧的诊断记录 frag_diag 的读法。开发板实测（W 模式出错时的 pfdump #1）：报 CS 致命错误的是计算子队列
// CS 2，初始化流 015a0001fffda500 1700000000000003，上下文 0x1FFFDA500 的第一行 00000001fffda000 0000000000000003，
// user syncobjs 0x1FFFDA000 的三个序号 40、46、46；按上下文基址加 0x100 读到的一行全是 0（那是计算子队列的上下文，
// 片元流与顶点分块流从不写它）。字段的非零值与 mesa 单测 panvk_frag_diag 执行写入函数之后的内存相同（设想值：
// 顶点与分块流进入两遍结束分块、片元流等完一遍有分块的，门限 39，读到序号 40）。
void
TestPfsFragDiag (void)
{
  static const uint64_t Init[2] = { 0x015A0001FFFDA500ull, 0x1700000000000003ull };
  uint64_t          Ctx[RKG_PFS_CTX_BYTES / 8u];
  uint64_t          Line[RKG_PFS_LINE_WORDS];
  RKG_PFS_TARGET    T[RKG_PFS_TARGETS_MAX];
  RKG_PFS_FRAG_DIAG D;
  uint32_t          Nt;
  int32_t           C;
  uint64_t          Va;

  Section("KMD-RCV-PF fragment diagnostic line (frag_diag)");
  // 上下文目标与它的第一个字
  Nt = RkgPfsMov48Targets(Init, 2u, RKG_PFS_SRC_INIT, T, 0u, RKG_PFS_TARGETS_MAX);
  C = RkgPfsFindCtx(T, Nt);
  Check(C == 0 && T[0].Va == 0x1FFFDA500ull, "[board] init +0 的 MOVE48 r90：子队列上下文 0x1FFFDA500");
  memset(Ctx, 0, sizeof(Ctx));
  Ctx[0] = 0x00000001FFFDA000ull;
  Ctx[1] = 0x0000000000000003ull;
  Va = RkgPfsFragDiagVa(Ctx[0]);
  Check(Va == 0x1FFFDA040ull, "[board] 上下文第一个字 0x1FFFDA000 → frag_diag 在 0x1FFFDA040（得 %llx）", (unsigned long long)Va);
  Check(C == 0 && Va != T[0].Va + 0x100u,
        "[board] 不再按上下文基址加 0x100（0x1FFFDA600）读：那是计算子队列的上下文，开发板读到全是 0");
  Check(Va - Ctx[0] >= RKG_PFS_SYNC_COUNT * RKG_PFS_SYNC_OBJ_BYTES && Va + RKG_PFS_LINE_BYTES <= Ctx[0] + RKG_PFS_SYNC_ALLOC,
        "[board] 这一行在 user syncobjs 读的 48 字节之后、数组的 192 字节分配之内");
  // 第一个字不像地址：不读
  Check(RkgPfsFragDiagVa(0u) == 0u, "第一个字 0：返回 0（按读不到处理）");
  Check(RkgPfsFragDiagVa(0x1FFFDA004ull) == 0u, "第一个字不按 8 字节对齐：返回 0");
  Check(RkgPfsFragDiagVa(0x800ull) == 0u, "第一个字小于 0x1000：返回 0");

  // 解码：开发板读到的全零行；写入一侧单测的结果（vt_passes 2、frag_passes 1、门限 39、序号 40）
  memset(Line, 0, sizeof(Line));
  RkgPfsFragDiagDecode(Line, &D);
  Check(D.VtPasses == 0u && D.FragPasses == 0u && D.WaitPoint == 0u && D.VtSeqno == 0u && D.FragTiledPasses == 0u,
        "[board] 全零行：vt passes 0, fragment pass 0 (0 with tiling), wait point 0, vt seqno 0");
  Line[0] = 0x0000000100000002ull;
  Line[1] = 39u;
  Line[2] = 40u;
  Line[3] = 0xFFFFFFFF00000001ull;   // 高 32 位是填充，不参与
  Line[4] = 0xFFFFFFFFFFFFFFFFull;   // 保留区不参与
  RkgPfsFragDiagDecode(Line, &D);
  Check(D.VtPasses == 2u && D.FragPasses == 1u && D.WaitPoint == 39u && D.VtSeqno == 40u && D.FragTiledPasses == 1u,
        "+0x0 低 32 位 vt_passes 2、高 32 位 frag_passes 1，+0x8 门限 39，+0x10 序号 40，+0x18 低 32 位 frag_tiled_passes 1");
  // 只清屏的渲染通道之后（mesa 单测的第二段）：frag_passes 2、frag_tiled_passes 仍为 1
  Line[0] = 0x0000000200000002ull;
  Line[1] = 40u;
  Line[2] = 41u;
  Line[3] = 0x0000000000000001ull;
  RkgPfsFragDiagDecode(Line, &D);
  Check(D.VtPasses == 2u && D.FragPasses == 2u && D.FragTiledPasses == 1u && D.WaitPoint == 40u && D.VtSeqno == 41u,
        "只清屏的通道之后：fragment pass 2 (1 with tiling)，vt passes 仍 2");
}

// PanVK 片元作业开始时的快照环 plist_snap 的读法（pfscene.h）。写的一侧在 mesa 单测 panvk_frag_diag 第 5 节：头在
// syncobjs + 0x80，8 个槽从 +0xc0 起各 0x140 字节；按开发板实测的 P 段出错现场的平铺
// 器上下文 0x1fffc6140（Polygon List 00080000007e4680）与分块指针表 0x7e4680 原文，第一遍写第 0 槽、10 遍之后环转过一圈。
// 这里核对 KMD 按同样的偏移取出同样的字段，挑槽取 tiler ctx 相同、序号最大的那一槽。
void
TestPfsPlistSnap (void)
{
  static const uint64_t BoardCtx[16] = {
    0x00080000007E4680ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull,
    0x0000000000600200ull, 0x0000000000600200ull, 0, 0, 0, 0, 0, 0x0000000000000126ull, 0, 0, 0,
  };
  static const uint64_t BoardTable[16] = {
    0x3F00010463000000ull, 0xE400019A98032DA2ull, 0x3F40010463000000ull, 0xE400019C98032EC6ull,
    0x3F80010463000000ull, 0xE400019E98032FEAull, 0x3FC0010463000000ull, 0xE40001A09803310Eull,
    0x3C00010463400000ull, 0xE40001A298033232ull, 0x3C40010463400000ull, 0xE40001A498033356ull,
    0x3C80010463400000ull, 0xE40001A69803347Aull, 0x3CC0010463400000ull, 0xE40001A89803359Eull,
  };
  uint64_t           Line[RKG_PFS_LINE_WORDS];
  uint64_t           W[RKG_PFS_PSNAP_SLOT_WORDS];
  uint64_t           Now[16];
  RKG_PFS_PSNAP_HDR  H;
  RKG_PFS_PSNAP_SLOT S[RKG_PFS_PSNAP_SLOTS];
  RKG_PFS_CTX_SET    Set;
  uint32_t           Matches;
  uint32_t           I;

  Section("KMD-RCV-PF fragment-start snapshot ring (plist_snap)");
  // 位置：开发板的同步对象数组 0x1FFFDA000 → 头 0x1FFFDA080，第 0 槽 0x1FFFDA0C0，第 7 槽 0x1FFFDA980，止于 0x1FFFDAAC0
  Check(RkgPfsPsnapVa(0x1FFFDA000ull) == 0x1FFFDA080ull, "[board] syncobjs 0x1FFFDA000 → 头 0x1FFFDA080");
  Check(RkgPfsPsnapSlotVa(0x1FFFDA000ull, 0u) == 0x1FFFDA0C0ull && RkgPfsPsnapSlotVa(0x1FFFDA000ull, 7u) == 0x1FFFDA980ull &&
          RkgPfsPsnapSlotVa(0x1FFFDA000ull, 7u) + RKG_PFS_PSNAP_SLOT_BYTES == 0x1FFFDAAC0ull,
        "[board] 第 0 槽 0x1FFFDA0C0，第 7 槽 0x1FFFDA980，止于 0x1FFFDAAC0（mesa 的 PANVK_FRAG_SYNCOBJS_ALLOC 0xac0）");
  Check(RkgPfsPsnapSlotVa(0x1FFFDA000ull, 8u) == 0u && RkgPfsPsnapVa(0u) == 0u && RkgPfsPsnapVa(0x1FFFDA004ull) == 0u &&
          RkgPfsPsnapSlotVa(0x800ull, 0u) == 0u,
        "槽号 8、第一个字 0、不按 8 字节对齐、小于 0x1000：返回 0");

  // 头：magic、槽数、槽大小都对才认；标志关时 +0x80 那一行是数组分配的尾部（建队列时不清零，取任意值）
  memset(Line, 0, sizeof(Line));
  Line[0] = ((uint64_t)10u << 32) | RKG_PFS_PSNAP_MAGIC;
  Line[1] = ((uint64_t)8u << 32) | 2u;
  Line[2] = 0x140u;
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 1u && H.Count == 10u && H.Next == 2u && H.Slots == 8u && H.SlotBytes == 0x140u,
        "头：+0x0 magic、+0x4 count 10、+0x8 next 2、+0xc slots 8、+0x10 slot_bytes 0x140（mesa 单测 10 遍之后）");
  Line[0] = 0u;
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 0u && H.Magic == 0u, "magic 为 0（标志关）：不认");
  Line[0] = RKG_PFS_PSNAP_MAGIC;
  Line[1] = ((uint64_t)1u << 32);
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 0u, "magic 对、槽数 1：不认（不是这一版的布局）");
  Line[1] = ((uint64_t)8u << 32);
  Line[2] = 0x1C0u;
  Check(RkgPfsPsnapHdrDecode(Line, &H) == 0u, "magic 对、槽大小 0x1c0：不认");

  // 槽：[board] P 段现场读表
  memset(W, 0, sizeof(W));
  W[0] = ((uint64_t)RKG_PFS_PSNAP_READ << 32) | 1u;
  W[1] = 0x1FFFC6140ull;
  memcpy(&W[RKG_PFS_PSNAP_CTX_WORD], BoardCtx, sizeof(BoardCtx));
  memcpy(&W[RKG_PFS_PSNAP_TABLE_WORD], BoardTable, sizeof(BoardTable));
  RkgPfsPsnapSlotDecode(W, &S[0]);
  Check(S[0].Seq == 1u && S[0].State == RKG_PFS_PSNAP_READ && S[0].TilerCtx == 0x1FFFC6140ull &&
          S[0].PolygonList == 0x00080000007E4680ull && S[0].TableVa == 0x7E4680ull,
        "[board] 槽：seq 1、state read、tiler ctx 1fffc6140、polygon_list 80000007e4680、表在 7e4680（低 32 位）");
  Check(W[RKG_PFS_PSNAP_CTX_WORD + RKG_PFS_PSNAP_PRIV_WORD] == 0x126u,
        "[board] 快照里平铺器上下文的字 12（Private state 字 24）是 0x126，与出错时 +40 行第 5 个字相同");
  W[0] = ((uint64_t)RKG_PFS_PSNAP_SKIPPED << 32) | 3u;
  RkgPfsPsnapSlotDecode(W, &S[1]);
  Check(S[1].State == RKG_PFS_PSNAP_SKIPPED && S[1].TableVa == 0u, "state skipped：不报表地址");
  W[0] = ((uint64_t)RKG_PFS_PSNAP_WRITING << 32) | 4u;
  RkgPfsPsnapSlotDecode(W, &S[2]);
  Check(S[2].Seq == 4u && S[2].State == RKG_PFS_PSNAP_WRITING && S[2].TableVa == 0u,
        "state writing（片元流停在快照中途）：seq 已记，不报表地址");
  Check(strcmp(RkgPfsPsnapStateName(0u), "no list") == 0 && strcmp(RkgPfsPsnapStateName(1u), "read") == 0 &&
          strcmp(RkgPfsPsnapStateName(2u), "skipped") == 0 && strcmp(RkgPfsPsnapStateName(3u), "writing") == 0 &&
          strcmp(RkgPfsPsnapStateName(4u), "?") == 0,
        "state 的名字：no list、read、skipped、writing，别的为 ?");

  // 逐字比：与快照相同为 0；P 段 +0 换成一个合法的块内指针 → 第 0 位
  memcpy(Now, BoardTable, sizeof(Now));
  Check(RkgPfsWordsDiffMask(&W[RKG_PFS_PSNAP_TABLE_WORD], Now, 16u) == 0u, "表与此刻相同：mask 0");
  Now[0] = 0x0000000000600240ull;
  Now[15] = 0u;
  Check(RkgPfsWordsDiffMask(&W[RKG_PFS_PSNAP_TABLE_WORD], Now, 16u) == 0x8001u && RkgPfsBitCount(0x8001u) == 2u,
        "第 0、15 个字不同：mask 8001，2 个字");
  Check(RkgPfsBitCount(0u) == 0u && RkgPfsBitCount(0xFFFFu) == 16u && RkgPfsBitCount(0xFFFFFFFFu) == 32u, "置位计数");

  // 挑槽：10 遍之后的环（第 0、1 槽是第 9、10 遍，第 2～7 槽是第 3～8 遍），各遍的平铺器上下文在两处轮换
  for (I = 0; I < RKG_PFS_PSNAP_SLOTS; I++) {
    memset(&S[I], 0, sizeof(S[I]));
    S[I].Seq = (I < 2u) ? 9u + I : 1u + I;
    S[I].State = RKG_PFS_PSNAP_READ;
    S[I].TilerCtx = (S[I].Seq & 1u) ? 0x1FFFC6140ull : 0x1FFFC6540ull;
  }
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1FFFC6140ull, &Matches) == 0u && Matches == 4u,
        "tiler ctx 1fffc6140（奇数遍 3、5、7、9）：取序号最大的第 9 遍，在第 0 槽，4 个槽对得上");
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1FFFC6540ull, &Matches) == 1u && Matches == 4u,
        "tiler ctx 1fffc6540（偶数遍）：取第 10 遍，在第 1 槽");
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1E3FA0140ull, &Matches) == RKG_PFS_PSNAP_SLOTS && Matches == 0u,
        "没有对得上的槽：返回槽数");
  S[1].Seq = 0u;
  Check(RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, 0x1FFFC6540ull, &Matches) == 7u && Matches == 3u,
        "没写过的槽（seq 0）不算：取下一个最新的第 8 遍，在第 7 槽");

  // 上下文集合：去重、不收 0、满了不收
  memset(&Set, 0, sizeof(Set));
  (void)RkgPfsCtxSetAdd(&Set, 0x1FFFC6140ull);
  (void)RkgPfsCtxSetAdd(&Set, 0u);
  (void)RkgPfsCtxSetAdd(&Set, 0x1FFFC6140ull);
  Check(RkgPfsCtxSetAdd(&Set, 0x1E3FA0140ull) == 2u && Set.Va[0] == 0x1FFFC6140ull && Set.Va[1] == 0x1E3FA0140ull,
        "集合：重复的与 0 不收，按次序 1fffc6140、1e3fa0140");
  for (I = 0; I < 20u; I++) {
    (void)RkgPfsCtxSetAdd(&Set, 0x100000000ull + I * 0x80u);
  }
  Check(Set.N == RKG_PFS_PSNAP_CTX_MAX && Set.Va[RKG_PFS_PSNAP_CTX_MAX - 1u] == 0x100000000ull + 9u * 0x80u,
        "集合满了（%u 个）不再收", (unsigned)RKG_PFS_PSNAP_CTX_MAX);
}

// 平铺器上下文的取证读法（pfscene.h 的"一遍渲染的平铺器上下文"）：哪条子队列有、流里找哪一个寄存器的 MOVE48、
// 帧缓冲描述符指针去标志、上下文第一行按 mesa 树 src/panfrost/genxml/v10.xml 的 "Tiler Context" 解码。
void
TestPfsTilerCtx (void)
{
  static const uint64_t Init[2] = { 0x015A0001FFFDA500ull, 0x1700000000000003ull };
  uint64_t          S[12];
  uint64_t          Line[RKG_PFS_LINE_WORDS];
  RKG_PFS_TARGET    T[RKG_PFS_TILER_MAX];
  RKG_PFS_TILER_CTX D;
  uint32_t          Dropped;
  uint32_t          N;
  uint32_t          i;

  Section("KMD-RCV-PF tiler context of a pass (tiler ctx)");
  Check(RkgPfsTilerSrcReg(RKG_PFS_CS_VT) == 40u && RkgPfsTilerSrcReg(RKG_PFS_CS_FRAG) == 40u && RkgPfsTilerSrcReg(2u) == 0u &&
        RkgPfsTilerSrcReg(3u) == 0u, "CS 0 找 IDVS TILER_CTX（r40），CS 1 找 FRAGMENT FBD_POINTER（r40），计算子队列 CS 2 不找");
  N = RkgPfsMov48RegTargets(Init, 2u, 40u, T, RKG_PFS_TILER_MAX, &Dropped);
  Check(N == 0u && Dropped == 0u, "[board] 计算子队列的初始化流（MOVE48 r90 0x1FFFDA500）里没有 r40 的目标");

  // 顶点与分块流：r40 的目标按首次出现去重；别的寄存器、小立即数与非 MOVE48 不算
  S[0] = 0x01280001E4030000ull;                      // MOVE48 r40 0x1E4030000
  S[1] = 0x01420001E4040000ull;                      // MOVE48 r66：不是 r40
  S[2] = 0x0228000000000000ull;                      // 操作码 2：不是 MOVE48
  S[3] = 0x0128000000000800ull;                      // MOVE48 r40 0x800：小于 0x1000
  S[4] = 0x01280001E4030000ull;                      // 重复
  S[5] = 0x01280001E4030080ull;                      // 第二个渲染通道
  N = RkgPfsMov48RegTargets(S, 6u, 40u, T, RKG_PFS_TILER_MAX, &Dropped);
  Check(N == 2u && Dropped == 0u && T[0].Va == 0x1E4030000ull && T[0].Word == 0u && T[0].Reg == 40u &&
        T[0].Src == RKG_PFS_SRC_STREAM && T[1].Va == 0x1E4030080ull && T[1].Word == 5u,
        "流里两个不同的 r40 目标：0x1E4030000（+0）与 0x1E4030080（+0x28），重复与 r66、0x800 不算（得 %u 个）", N);
  for (i = 0; i < 6u; i++) {
    S[6u + i] = 0x0128000000000000ull | (0x1E4031000ull + i * 0x80u);
  }
  N = RkgPfsMov48RegTargets(S, 12u, 40u, T, RKG_PFS_TILER_MAX, &Dropped);
  Check(N == RKG_PFS_TILER_MAX && Dropped == 4u && T[3].Va == 0x1E4031080ull,
        "8 个不同的值只跟前 4 个，另 4 条记作没跟（得 %u 个、没跟 %u 条）", N, Dropped);

  // 帧缓冲描述符指针：低 6 位是标志
  Check(RkgPfsFbdVa(0x1E4011001ull) == 0x1E4011000ull && RkgPfsFbdVa(0x1E401103Full) == 0x1E4011000ull &&
        RkgPfsFbdVa(0x1E4011040ull) == 0x1E4011040ull, "帧缓冲描述符指针去掉低 6 位标志");

  // 上下文第一行：Polygon List 是开发板实测的出错地址，其余按 v10.xml 编
  memset(Line, 0, sizeof(Line));
  Line[0] = 0x0000010463000000ull;                   // 字 0～1 Polygon List
  Line[1] = 0x0437077F00000FFFull;                   // 字 2 Hierarchy Mask 0xFFF；字 3 FB 1920x1080（各减 1）
  Line[2] = 0x1234567800000000ull;                   // 字 4 层数 1、偏移 0；字 5 不透明
  Line[3] = 0x00000001FFFD0000ull;                   // 字 6～7 Heap
  Line[4] = 0x00000001FFFD1010ull;                   // 字 8～9 Geometry buffer 0x1FFFD1000，大小 16 × 4 KiB
  Line[5] = 0x0000000000800040ull;                   // 字 10～11 Completed top
  Line[6] = 0x0000000000800080ull;                   // 字 12～13 Completed bottom
  Line[7] = 0xFFFFFFFFFFFFFFFFull;                   // 字 14～15 不在 0～13 里
  RkgPfsTilerCtxDecode(Line, &D);
  Check(D.PolygonList == 0x10463000000ull && D.HierMask == 0xFFFu && D.SamplePattern == 0u && D.FbWidth == 1920u &&
        D.FbHeight == 1080u && D.LayerCount == 1u && D.LayerOffset == 0 && D.Heap == 0x1FFFD0000ull &&
        D.GeomBuf == 0x1FFFD1000ull && D.GeomBufSize == 65536u && D.CompletedTop == 0x800040ull &&
        D.CompletedBottom == 0x800080ull,
        "[board] Polygon List 0x10463000000（出错地址），heap 0x1FFFD0000，geom_buf 0x1FFFD1000 / 65536，completed 0x800040 / "
        "0x800080，fb 1920x1080，1 层");
  Line[1] = 0x00000000000E5FFFull;                   // Hierarchy Mask 0x1FFF，Sample Pattern 2，第 17 位（不在两字段内）
  Line[2] = 0x000000000001FF07ull;                   // 层数 8，偏移 -1（9 位有符号 0x1FF）
  Line[4] = 0x0000000000000FFFull;                   // 地址 0、大小 0xFFF × 4 KiB
  RkgPfsTilerCtxDecode(Line, &D);
  Check(D.HierMask == 0x1FFFu && D.SamplePattern == 2u && D.FbWidth == 1u && D.FbHeight == 1u && D.LayerCount == 8u &&
        D.LayerOffset == -1 && D.GeomBuf == 0u && D.GeomBufSize == 0xFFF000u,
        "字段边界：掩码 13 位、样本模式 3 位、层偏移按 9 位有符号（-1）、几何缓冲大小 12 位");
  Check(D.PolygonListVa == 0x10463000000ull && D.PolygonListHigh == 0u, "高 16 位为 0 时 Polygon List 的地址就是原文");
}

// Polygon List 的高 16 位、块指针、多边形列表区的扫描终点与逐字分类（pfscene.h 的 RKG_PFS_VA_MASK 一段）。输入是
// 开发板两次页错误现场 cs1 平铺器上下文字 0～13 的原文（D、P 两段各一次）；分类用的字是设想值。
void
TestPfsPlistScan (void)
{
  // D 段（tiler ctx 1e3fa0140）与 P 段（tiler ctx 1fffc6140）的字 0～13
  static const uint64_t BoardD[RKG_PFS_LINE_WORDS] = {
    0x00080000009F5480ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull, 0x0000000000800200ull,
    0x0000000000800200ull, 0 };
  static const uint64_t BoardP[RKG_PFS_LINE_WORDS] = {
    0x00080000007E4680ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull, 0x0000000000600200ull,
    0x0000000000600200ull, 0 };
  uint64_t           Line[RKG_PFS_LINE_WORDS];
  uint64_t           W[8];
  RKG_PFS_TILER_CTX  D;
  RKG_PFS_HEAP_DESC  H;
  RKG_PFS_PLIST_SCAN S;
  uint64_t           Base;
  uint64_t           Size;
  uint64_t           End;
  uint64_t           Chunk;
  uint32_t           How;

  Section("KMD-RCV-PF polygon list address and scan (plist scan)");
  RkgPfsTilerCtxDecode(BoardD, &D);
  Check(D.PolygonList == 0x00080000009F5480ull && D.PolygonListVa == 0x9F5480ull && D.PolygonListHigh == 0x0008u &&
        D.HierMask == 0xFEu && D.FbWidth == 1920u && D.FbHeight == 1080u && D.Heap == 0x1FFFDF000ull &&
        D.GeomBuf == 0x1FFFE0000ull && D.GeomBufSize == 65536u && D.CompletedTop == 0x800200ull &&
        D.CompletedBottom == 0x800200ull,
        "[board] D：polygon_list 00080000009f5480 → 地址 0x9F5480、高 16 位 0008；completed 0x800200，掩码 0xfe");
  Check(RkgPfsChunkSpan(0x800200ull, &Base, &Size) == 1u && Base == 0x800000ull && Size == 0x200000ull,
        "[board] 块指针 0x800200 → 块 0x800000、2 MiB（与 TILER_OOM 的 reply chunk 800200 同一编码）");
  Check(RkgPfsChunkSpan(0u, &Base, &Size) == 0u && Base == 0u && Size == 0u &&
        RkgPfsChunkSpan(0x800000ull, &Base, &Size) == 0u && Base == 0u && Size == 0u,
        "块指针为 0 或大小为 0 时没有块");
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0xA00000ull && How == RKG_PFS_PLIST_END_TOP && Chunk == 0x800000ull && End - D.PolygonListVa == 0xAB80u,
        "[board] D：扫到 completed_top 那一块的块尾 0xA00000，0xab80 字节（得 %llx，方式 %u）", (unsigned long long)End, How);
  RkgPfsTilerCtxDecode(BoardP, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(D.PolygonListVa == 0x7E4680ull && D.PolygonListHigh == 0x0008u && End == 0x800000ull &&
        How == RKG_PFS_PLIST_END_TOP && Chunk == 0x600000ull && End - D.PolygonListVa == 0x1B980u,
        "[board] P：地址 0x7E4680 在块 0x600000 里，扫到 0x800000，0x1b980 字节");

  // 只在 completed_bottom 那一块里；两块都不含；块尾超出上限
  memcpy(Line, BoardP, sizeof(Line));
  Line[5] = 0;
  RkgPfsTilerCtxDecode(Line, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0x800000ull && How == RKG_PFS_PLIST_END_BOTTOM && Chunk == 0x600000ull, "completed_top 为 0 时按 completed_bottom");
  Line[0] = 0x0000010463000000ull;                   // 开发板实测的出错地址：不在任何块里
  RkgPfsTilerCtxDecode(Line, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0x10463000000ull + RKG_PFS_PLIST_SCAN_MAX && How == RKG_PFS_PLIST_END_CAP && Chunk == 0u,
        "两块都不含时扫 RKG_PFS_PLIST_SCAN_MAX 字节");
  Line[0] = 0x0000000000600040ull;                   // 块头之后：到块尾 0x1fffc0 字节，超出 256 KiB
  RkgPfsTilerCtxDecode(Line, &D);
  End = RkgPfsPlistScanEnd(&D, &How, &Chunk);
  Check(End == 0x600040ull + RKG_PFS_PLIST_SCAN_MAX && How == RKG_PFS_PLIST_END_CAP, "块尾超出上限时只扫上限");
  Line[0] = 0x0008000000000000ull;                   // 只有高位：地址为 0
  RkgPfsTilerCtxDecode(Line, &D);
  Check(D.PolygonListVa == 0u && RkgPfsPlistScanEnd(&D, &How, &Chunk) == 0u, "地址为 0 时不扫");

  // 逐字分类：本遍块按低 48 位比，高位带标志的也算本遍块
  RkgPfsTilerCtxDecode(BoardD, &D);
  memset(&S, 0, sizeof(S));
  W[0] = 0;
  W[1] = 0x0000000000800200ull;                      // 块 0x800000 的块指针
  W[2] = 0x00080000009F5480ull;                      // 高位带 0008、低 48 位在块里
  W[3] = 0x0000000000400200ull;                      // 别的块
  W[4] = 0x0000010463000000ull;                      // 开发板实测出错地址的两族
  W[5] = 0x000001CE98041780ull;
  W[6] = 0x0000000000A00000ull;                      // 块尾：右开，不在块里
  W[7] = 0x0000000000000007ull;
  RkgPfsPlistScanAdd(&S, &D, NULL, W, 8u, 0x40u);
  Check(S.Zero == 1u && S.InPass == 2u && S.InCurrent == 0u && S.Other == 5u && S.Shown == RKG_PFS_PLIST_OTHER_MAX &&
        S.OtherOff[0] == 0x58u &&
        S.OtherVal[0] == 0x400200ull && S.OtherOff[1] == 0x60u && S.OtherVal[1] == 0x10463000000ull &&
        S.OtherOff[3] == 0x70u && S.OtherVal[3] == 0xA00000ull,
        "0 一个、本遍块两个（含带高位的）、其它五个只记前 4 个的偏移与原文（得 %u/%u/%u）", S.Zero, S.InPass, S.Other);
  RkgPfsPlistScanAdd(&S, &D, NULL, W, 1u, 0x80u);
  Check(S.Zero == 2u && S.Other == 5u && S.Shown == RKG_PFS_PLIST_OTHER_MAX, "第二段接着累加");

  // 当前块一类：[board] 第 848 包 D 段的堆描述符（当前块 0x600000）。completed 0x800200 / 0x400200 两块里的算本遍块，
  // 0x600000 块里的算当前块，不再算进"其它"；块尾右开
  memcpy(Line, BoardD, sizeof(Line));
  Line[6] = 0x0000000000400200ull;                   // [board] 第 848 包 D 段 completed_bottom
  RkgPfsTilerCtxDecode(Line, &D);
  W[0] = 0x0020000000000029ull;                      // [board] 堆描述符的字 0～7
  W[1] = 0x0000000000600000ull;
  W[2] = 0x0000000000731B40ull;
  W[3] = 0x00000000007BC800ull;
  RkgPfsHeapDescDecode(W, &H);
  memset(&S, 0, sizeof(S));
  W[0] = 0x0000000000731B00ull;                      // 当前块里（低于 bottom）
  W[1] = 0x00080000006A0000ull;                      // 高位带标志、当前块里
  W[2] = 0x0000000000400200ull;                      // completed_bottom 那一块
  W[3] = 0x0000000000800000ull;                      // 当前块的块尾：右开，落在 completed_top 那一块
  W[4] = 0xE40001D898041C86ull;                      // [board] D 段 +0 第一个字
  W[5] = 0;
  W[6] = 0x0000000000A00000ull;                      // completed_top 那一块的块尾：右开，其它
  W[7] = 0x00000000007FFFF8ull;                      // 当前块最后一个字
  RkgPfsPlistScanAdd(&S, &D, &H, W, 8u, 0u);
  Check(H.Base == 0x600000ull && H.Size == 0x200000u && S.Zero == 1u && S.InPass == 2u && S.InCurrent == 3u && S.Other == 2u &&
        S.OtherVal[0] == 0xE40001D898041C86ull && S.OtherOff[0] == 0x20u && S.OtherVal[1] == 0xA00000ull,
        "[board] 当前块 0x600000 里的字单分一类（3 个），completed 两块 2 个，其它只剩 2 个（得 %u/%u/%u/%u）", S.Zero, S.InPass,
        S.InCurrent, S.Other);

  // 堆描述符（字 1 Size、字 2～3 Base、字 4～5 Bottom、字 6～7 Top），按 PanVK init_tiler 的写法编
  W[0] = 0x0020000000000000ull;
  W[1] = 0x400000ull;
  W[2] = 0x400040ull;
  W[3] = 0x600000ull;
  RkgPfsHeapDescDecode(W, &H);
  Check(H.Size == 0x200000u && H.Base == 0x400000ull && H.Bottom == 0x400040ull && H.Top == 0x600000ull,
        "堆描述符：size 2 MiB、base 首块、bottom = base + 64、top = base + size");
}

// 出错地址的来源：PLR 的掩码、逐字比对、本遍的块链与当前块。输入见文件头"出错地址的来源"一条。
typedef struct {
  uint64_t Va;
  uint64_t W;
} PFS_SRC_MEM;

static const PFS_SRC_MEM *gSrcMem;
static uint32_t           gSrcMemN;
static uint32_t           gSrcReads;

// 按字查表的读函数：从第一个表里没有的字起算读不到
static uint32_t
SrcMemRead (void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  uint32_t k;

  (void)Arg;
  gSrcReads++;
  for (k = 0u; k < Words; k++) {
    uint32_t i;

    for (i = 0u; i < gSrcMemN && gSrcMem[i].Va != Va + (uint64_t)k * 8u; i++) {
    }
    if (i == gSrcMemN) {
      return k;
    }
    W[k] = gSrcMem[i].W;
  }
  return Words;
}

// 第 i 条记录（0 = Polygon List 处的那一条）：第一个字逐条加 0x2_0000_0124；第二个字位 57:54 是 (12 + i) mod 16，
// 位 22 起是 0x18e 加上进位，再或上 0x0104_0000_0000。i = 0..7 与开发板 D 段 +0/+40 两行原文逐字相同。
static void
SrcRecord (uint64_t First0, int32_t i, uint64_t *W0, uint64_t *W1)
{
  int32_t  X = 12 + i;
  int32_t  Y = 0x18E + ((X >= 0) ? X / 16 : -((15 - X) / 16));
  uint32_t Xm = (uint32_t)(((X % 16) + 16) % 16);

  *W0 = First0 + (uint64_t)(int64_t)i * 0x200000124ull;
  *W1 = ((uint64_t)(0x3C00u + Xm * 0x40u) << 48) | 0x0000010400000000ull | ((uint64_t)(uint32_t)Y << 22);
}

void
TestPfsPlistSource (void)
{
  // [board] 第 848 包 D 段 cs1 polygon list 9f5480 +0、+40 两行原文
  static const uint64_t BoardD[16] = {
    0xE40001D898041C86ull, 0x3F00010463800000ull, 0xE40001DA98041DAAull, 0x3F40010463800000ull,
    0xE40001DC98041ECEull, 0x3F80010463800000ull, 0xE40001DE98041FF2ull, 0x3FC0010463800000ull,
    0xE40001E098042116ull, 0x3C00010463C00000ull, 0xE40001E29804223Aull, 0x3C40010463C00000ull,
    0xE40001E49804235Eull, 0x3C80010463C00000ull, 0xE40001E698042482ull, 0x3CC0010463C00000ull };
  // [board] 第 848 包 D 段 cs1 tiler ctx 1e3fa0140 字 0～13 原文
  static const uint64_t CtxD[RKG_PFS_LINE_WORDS] = {
    0x00080000009F5480ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull, 0x0000000000800200ull,
    0x0000000000400200ull, 0 };
  // [board] 同一包 P 段 polygon list 7d3880 +0 一行原文
  static const uint64_t BoardP[8] = {
    0xE40001D8980350FEull, 0x3F00010463800000ull, 0xE40001DA98035222ull, 0x3F40010463800000ull,
    0xE40001DC98035346ull, 0x3F80010463800000ull, 0xE40001DE9803546Aull, 0x3FC0010463800000ull };
  static PFS_SRC_MEM Mem[48];
  uint64_t           Line[RKG_PFS_LINE_WORDS];
  uint64_t           W[8];
  uint64_t           Base[RKG_PFS_PLIST_CHUNKS];
  uint64_t           Size[RKG_PFS_PLIST_CHUNKS];
  uint64_t           W0;
  uint64_t           W1;
  RKG_PFS_TILER_CTX  D;
  RKG_PFS_HEAP_DESC  H;
  RKG_PFS_PLIST_SRC  S;
  uint32_t           N;
  uint32_t           k;
  int32_t            i;
  int                Ok = 1;

  Section("KMD-RCV-PF fault va source in the polygon list (plist source)");
  // 记录的推法与原文一致：i = 0..7 推出来的 16 个字就是 D 段两行原文；P 段只差第一个字的起点
  for (i = 0; i < 8; i++) {
    SrcRecord(BoardD[0], i, &W0, &W1);
    if (W0 != BoardD[i * 2] || W1 != BoardD[i * 2 + 1]) {
      Ok = 0;
    }
    SrcRecord(BoardP[0], i, &W0, &W1);
    if (i < 4 && (W0 != BoardP[i * 2] || W1 != BoardP[i * 2 + 1])) {
      Ok = 0;
    }
  }
  Check(Ok, "[board] D 段 +0/+40 与 P 段 +0 的 16 字节记录按同一步长排列（第一个字加 0x2_0000_0124，第二个字计数进位）");

  // 掩码：两族出错地址都由这种字得到；高 16 位与低 7 位不比
  SrcRecord(BoardD[0], -5, &W0, &W1);
  Check(W0 == 0xE40001CE980416D2ull && RkgPfsPlrPtrMatch(W0, 0x1CE98041680ull) && !RkgPfsPlrPtrMatch(BoardD[0], 0x1CE98041680ull),
        "[board] D：往回第 5 条记录的第一个字 %016llx 按掩码等于出错地址 0x1CE98041680；Polygon List 处的那一个不等",
        (unsigned long long)W0);
  SrcRecord(BoardP[0], -5, &W0, &W1);
  Check(W0 == 0xE40001CE98034B4Aull && RkgPfsPlrPtrMatch(W0, 0x1CE98034B00ull),
        "[board] P：往回第 5 条记录的第一个字 %016llx 按掩码等于出错地址 0x1CE98034B00", (unsigned long long)W0);
  Check(RkgPfsPlrPtrMatch(0x3C00010463000000ull, 0x10463000000ull) && RkgPfsPlrPtrMatch(0x3E40010464000000ull, 0x10464000000ull) &&
        !RkgPfsPlrPtrMatch(BoardD[1], 0x10463000000ull),
        "[board] 0x1046xxxxxxx 一族是第二个字的低 48 位（4 MiB 对齐，y 字段不同的记录）");
  Check(!RkgPfsPlrPtrMatch(0u, 0x1CE98041680ull) && !RkgPfsPlrPtrMatch(0xE400000000000000ull, 0u) &&
        !RkgPfsPlrPtrMatch(0x1CE98041680ull, 0u) && !RkgPfsPlrPtrMatch(0x1CE98041700ull, 0x1CE98041680ull) &&
        RkgPfsPlrPtrMatch(0x1CE980416FFull, 0x1CE98041680ull),
        "掩码为 0 的不算；128 字节以内同一格算命中，下一格不算");

  // 逐字比对：Polygon List 之下两行（推算值）加 D 段两行原文，命中只有往回第 5 条记录的第一个字（0x9f5430）
  memset(&S, 0, sizeof(S));
  for (i = -8; i < 0; i++) {
    SrcRecord(BoardD[0], i, &W[0], &W[1]);
    RkgPfsPlistSrcAdd(&S, 0x1CE98041680ull, W, 2u, 0x9F5480ull + (uint64_t)(int64_t)i * 16);
  }
  RkgPfsPlistSrcAdd(&S, 0x1CE98041680ull, BoardD, 16u, 0x9F5480ull);
  Check(S.Hits == 1u && S.Shown == 1u && S.HitVa[0] == 0x9F5430ull && S.HitVal[0] == 0xE40001CE980416D2ull &&
        S.NearVa == 0x9F5430ull && S.NearDist == 0x52u,
        "[board] D：来源在 Polygon List 之下 0x50 字节（0x9f5430），最近的字也是它（距离 0x52）");
  memset(&S, 0, sizeof(S));
  RkgPfsPlistSrcAdd(&S, 0x1CE98041680ull, BoardD, 16u, 0x9F5480ull);
  Check(S.Hits == 0u && S.Shown == 0u && S.NearVa == 0x9F5480ull && S.NearVal == BoardD[0] && S.NearDist == 0xA00000606ull,
        "[board] 只有两行原文时没有命中，最近的是 +0 的第一个字（距离 0xa00000606：高位 0x1d8 对 0x1ce）");
  memset(&S, 0, sizeof(S));
  for (k = 0u; k < 6u; k++) {
    W[k] = 0x0000010463000000ull | ((uint64_t)k << 54);   // 6 个都按掩码相等
  }
  W[6] = 0;
  W[7] = 0x10463000080ull;
  RkgPfsPlistSrcAdd(&S, 0x10463000000ull, W, 8u, 0x400000ull);
  Check(S.Hits == 6u && S.Shown == RKG_PFS_PLIST_SRC_MAX && S.HitVa[3] == 0x400018ull && S.NearVa == 0x400000ull &&
        S.NearDist == 0u, "命中 6 处只记前 4 处，总数照计；0 不参与最近");

  // 本遍的块链与当前块。[board] D：completed 0x800200 → 块头 next 0x400200 = completed_bottom；当前块 0x600000
  memcpy(Line, CtxD, sizeof(Line));
  RkgPfsTilerCtxDecode(Line, &D);
  W[0] = 0x0020000000000029ull;
  W[1] = 0x0000000000600000ull;
  W[2] = 0x0000000000731B40ull;
  W[3] = 0x00000000007BC800ull;
  RkgPfsHeapDescDecode(W, &H);
  k = 0u;
  Mem[k].Va = 0x800000ull;  Mem[k++].W = 0x0000000000400200ull;   // [board] chunk 2 seq 19 at 800000: hdr 0000000000400200
  Mem[k].Va = 0x400000ull;  Mem[k++].W = 0u;                      // [board] chunk 0 seq 17 at 400000: hdr 0
  Mem[k].Va = 0x600000ull;  Mem[k++].W = 0u;                      // [board] chunk 1 seq 18 at 600000: hdr 0
  gSrcMem = Mem;
  gSrcMemN = k;
  gSrcReads = 0u;
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 3u && Base[0] == 0x800000ull && Base[1] == 0x400000ull && Base[2] == 0x600000ull && Size[0] == 0x200000ull &&
        Size[2] == 0x200000ull && gSrcReads == 1u,
        "[board] D：块链 0x800000 → 0x400000（走到 completed_bottom 就停，只读 1 个块头），再加当前块 0x600000（得 %u 块）", N);
  // [board] P：completed 0x400200 → 块头 next 0x600200 = completed_bottom；当前块 0x800000
  Line[5] = 0x0000000000400200ull;
  Line[6] = 0x0000000000600200ull;
  RkgPfsTilerCtxDecode(Line, &D);
  H.Base = 0x800000ull;
  Mem[0].Va = 0x400000ull;  Mem[0].W = 0x0000000000600200ull;     // [board] chunk 0 seq 17 at 400000: hdr 0000000000600200
  Mem[1].Va = 0x600000ull;  Mem[1].W = 0u;
  Mem[2].Va = 0x800000ull;  Mem[2].W = 0u;
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 3u && Base[0] == 0x400000ull && Base[1] == 0x600000ull && Base[2] == 0x800000ull,
        "[board] P：块链 0x400000 → 0x600000，再加当前块 0x800000");
  // 块头读不到：链断在第一块，completed_bottom 补上；当前块与链里的块相同时不重复
  gSrcMemN = 0u;
  H.Base = 0x400000ull;
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 2u && Base[0] == 0x400000ull && Base[1] == 0x600000ull, "块头读不到时补上 completed_bottom；当前块已列过时不重复");
  // 块头成环（0x400000 → 0x400200）：不重复列；completed_bottom 仍补上
  Mem[0].W = 0x0000000000400200ull;
  gSrcMemN = 1u;
  N = RkgPfsPassChunks(&D, NULL, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS);
  Check(N == 2u && Base[0] == 0x400000ull && Base[1] == 0x600000ull, "块头 next 指回自己时停下，不重复列");
  // 链长于上限：只列 Max 块
  for (k = 0u; k < 12u; k++) {
    Mem[k].Va = 0x1000000ull + (uint64_t)k * 0x200000ull;
    Mem[k].W = (0x1000000ull + (uint64_t)(k + 1u) * 0x200000ull) | 0x200u;
  }
  gSrcMemN = 12u;
  Line[5] = 0x0000000001000200ull;
  Line[6] = 0x0000000002800200ull;                   // 第 13 块
  RkgPfsTilerCtxDecode(Line, &D);
  N = RkgPfsPassChunks(&D, &H, SrcMemRead, NULL, Base, Size, 4u);
  Check(N == 4u && Base[3] == 0x1600000ull, "链长于上限时只列前 %u 块", 4u);
  // 没有 completed 块也没有堆描述符：0 块
  Line[5] = 0;
  Line[6] = 0;
  RkgPfsTilerCtxDecode(Line, &D);
  Check(RkgPfsPassChunks(&D, NULL, SrcMemRead, NULL, Base, Size, RKG_PFS_PLIST_CHUNKS) == 0u, "没有块时返回 0");
  gSrcMem = NULL;
  gSrcMemN = 0u;
}

// 页错误状态字的解码。四个状态字是开发板实测（zink 下 glbench 的 94 次页错误只有这四个取值），其余是设想值。
void
TestPfsFaultDecode (void)
{
  static const struct {
    uint32_t Status;
    uint32_t Core;
  } Board[4] = { { 0x006002C0u, 0u }, { 0x046002C0u, 2u }, { 0x206002C0u, 16u }, { 0x246002C0u, 18u } };
  RKG_PFS_FAULT_SRC S;
  uint32_t          k;

  Section("KMD-RCV-PF fault status decode");
  for (k = 0u; k < 4u; k++) {
    RkgPfsFaultDecode(Board[k].Status, &S);
    Check(S.Exception == 0xC0u && S.Level == 0u && S.Access == 2u && S.SourceId == (Board[k].Status >> 16) &&
          S.Core == Board[k].Core && S.Utlb == 0u && S.Requester == 6u,
          "[board] status %08x → 第 0 级转换错误、读、核 %u、微 TLB 0、请求者 6", Board[k].Status, Board[k].Core);
    Check(strcmp(RkgPfsCoreTypeName(S.Core), "shader") == 0 && strcmp(RkgPfsRequesterName(&S), "plr") == 0 &&
          strcmp(RkgPfsAccessName(S.Access), "READ") == 0, "[board] status %08x → shader / plr / READ", Board[k].Status);
  }
  // 命令流前端：核编号 62 → 来源编号 62 << 9 = 0x7C00；请求者不查表
  RkgPfsFaultDecode(0x7C0003C1u, &S);
  Check(S.Core == 62u && S.Access == 3u && S.Exception == 0xC1u && S.Level == 1u && strcmp(RkgPfsCoreTypeName(62u), "csf") == 0 &&
        strcmp(RkgPfsRequesterName(&S), "-") == 0 && strcmp(RkgPfsAccessName(3u), "WRITE") == 0,
        "status 7c0003c1 → csf、写、第 1 级转换错误，请求者不查表");
  // 着色器核的写：请求者 8 是 lsc，12 是 tb0；读表里的 6（plr）在写表里没有
  RkgPfsFaultDecode((((1u << 9) | (8u << 4)) << 16) | 0x3C3u, &S);
  Check(S.Core == 1u && S.Requester == 8u && S.Level == 3u && strcmp(RkgPfsRequesterName(&S), "lsc") == 0, "着色器核写、请求者 8 → lsc");
  RkgPfsFaultDecode((((1u << 9) | (12u << 4)) << 16) | 0x3C3u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "tb0") == 0, "着色器核写、请求者 12 → tb0");
  RkgPfsFaultDecode((((1u << 9) | (6u << 4)) << 16) | 0x3C3u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "-") == 0, "着色器核写、请求者 6 → 写表里没有");
  RkgPfsFaultDecode((((3u << 9) | (1u << 8)) << 16) | 0x2C0u, &S);
  Check(S.Utlb == 1u && strcmp(RkgPfsRequesterName(&S), "load-store-cache") == 0, "着色器核、微 TLB 位 1 → load-store-cache");
  // 分块器：核编号 51；读请求者 3 是 idx，写请求者 2 是 tcu_pcb，微 TLB 位 1 是多边形列表写入器
  RkgPfsFaultDecode((((51u << 9) | (3u << 4)) << 16) | 0x2C2u, &S);
  Check(S.Core == 51u && strcmp(RkgPfsCoreTypeName(51u), "tiler") == 0 && strcmp(RkgPfsRequesterName(&S), "idx") == 0 && S.Level == 2u,
        "分块器读、请求者 3 → idx");
  RkgPfsFaultDecode((((51u << 9) | (2u << 4)) << 16) | 0x3C2u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "tcu_pcb") == 0, "分块器写、请求者 2 → tcu_pcb");
  RkgPfsFaultDecode((((51u << 9) | (1u << 8)) << 16) | 0x3C2u, &S);
  Check(strcmp(RkgPfsRequesterName(&S), "polygon-list-writer") == 0, "分块器、微 TLB 位 1 → polygon-list-writer");
  // 其余类别与表外的编号；不是转换错误的异常类型没有级别
  Check(strcmp(RkgPfsCoreTypeName(31u), "shader") == 0 && strcmp(RkgPfsCoreTypeName(32u), "unknown") == 0 &&
        strcmp(RkgPfsCoreTypeName(47u), "l2c") == 0 && strcmp(RkgPfsCoreTypeName(48u), "memsys") == 0 &&
        strcmp(RkgPfsCoreTypeName(55u), "mmu") == 0 && strcmp(RkgPfsCoreTypeName(127u), "unknown") == 0,
        "核编号的类别：31 shader、32 unknown、47 l2c、48 memsys、55 mmu、127 unknown");
  RkgPfsFaultDecode(0x000000C8u, &S);
  Check(S.Level == RKG_PFS_NO_LEVEL && strcmp(RkgPfsAccessName(S.Access), "ATOMIC") == 0, "异常 0xc8（权限错误）没有转换级别");
  RkgPfsFaultDecode(0x000001C4u, &S);
  Check(S.Level == 4u && strcmp(RkgPfsAccessName(S.Access), "EXECUTE") == 0, "异常 0xc4 是第 4 级转换错误，访问 1 是 EXECUTE");
}

// 出错地址附近的字的匹配。出错地址取开发板实测的九个取值；边界是出错地址 ± 0x80。
void
TestPfsScan (void)
{
  static const uint64_t Board[9] = { 0x10463000000ull, 0x1CE98024B00ull, 0x1CE9803CF80ull, 0x10461400000ull, 0x10464000000ull,
                                     0x1CE98041780ull, 0x1CE98041680ull, 0xF298038C00ull,  0x10460400000ull };
  static uint64_t Page[512];
  uint32_t        Idx[RKG_PFS_SCAN_HITS_MAX];
  uint32_t        k;
  uint32_t        n;
  int             Ok = 1;

  Section("KMD-RCV-PF scan match");
  for (k = 0u; k < 9u; k++) {
    uint64_t Va = Board[k];

    if (!RkgPfsScanMatch(Va, Va) || !RkgPfsScanMatch(Va - 0x80u, Va) || RkgPfsScanMatch(Va - 0x81u, Va) ||
        !RkgPfsScanMatch(Va + 0x7Fu, Va) || RkgPfsScanMatch(Va + 0x80u, Va) || RkgPfsScanMatch(0u, Va)) {
      Ok = 0;
    }
  }
  Check(Ok, "[board] 九个出错地址：地址本身、−0x80、+0x7f 命中；−0x81、+0x80 与 0 不命中");
  // 第 4、5 次测量的对应取值相差 0x1000000 与 0x1cc80，互不命中
  Check(!RkgPfsScanMatch(0x10464000000ull, 0x10463000000ull) && !RkgPfsScanMatch(0x1CE98041780ull, 0x1CE98024B00ull),
        "[board] 两组出错地址之间互不命中");
  // 很小的出错地址：0 与小于 0x1000 的字不算；窗口在 0 处截断
  Check(!RkgPfsScanMatch(0u, 0x40u) && !RkgPfsScanMatch(0x40u, 0x40u) && !RkgPfsScanMatch(0xFFFu, 0x1000u) &&
        RkgPfsScanMatch(0x1000u, 0x1000u) && RkgPfsScanMatch(0x1000u, 0x1070u) && !RkgPfsScanMatch(0x1000u, 0x1081u),
        "小于 0x1000 的字不算命中；出错地址 0x1000 时字 0x1000 命中");
  // 上界越过 2^64 时不设上界
  Check(RkgPfsScanMatch(0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFC0ull) && !RkgPfsScanMatch(0xFFFFFFFFFFFFFF3Full, 0xFFFFFFFFFFFFFFC0ull) &&
        RkgPfsScanMatch(0xFFFFFFFFFFFFFF40ull, 0xFFFFFFFFFFFFFFC0ull), "两边都按低 48 位比：接近 48 位上限时上界不回绕");
  // [board] 第 848 包：PLR 当成指针的字高 16 位带着别的位，按低 48 位比才能命中（D 段往回推的 e40001ce980416d2 离出错
  // 地址 0x52；第二个字 3f00010463800000 一族的低 48 位本身就是出错地址那一族）
  Check(RkgPfsScanMatch(0xE40001CE980416D2ull, 0x1CE98041680ull) && RkgPfsScanMatch(0x3C00010463000000ull, 0x10463000000ull) &&
        !RkgPfsScanMatch(0xE40001D898041C86ull, 0x1CE98041680ull) && !RkgPfsScanMatch(0x3F00010463800000ull, 0x10463000000ull),
        "[board] 高 16 位带标志的字按低 48 位命中；同一串记录里相邻的字不命中");
  // 一页 512 个字里放 20 个命中：返回总数 20，只记前 16 个下标
  memset(Page, 0, sizeof(Page));
  for (k = 0u; k < 20u; k++) {
    Page[k * 25u + 3u] = 0x1CE98024B00ull - 0x80u + k * 8u;
  }
  Page[500] = 0x1CE98024B00ull + 0x80u;                  // 右开边界：不算
  memset(Idx, 0xFF, sizeof(Idx));
  n = RkgPfsScanWords(Page, 512u, 0x1CE98024B00ull, Idx, RKG_PFS_SCAN_HITS_MAX);
  Check(n == 20u && Idx[0] == 3u && Idx[1] == 28u && Idx[15] == 15u * 25u + 3u, "一页 20 处命中：总数 20，记下前 16 个下标");
  n = RkgPfsScanWords(Page, 512u, 0x10463000000ull, Idx, RKG_PFS_SCAN_HITS_MAX);
  Check(n == 0u, "同一页对另一个出错地址没有命中");
}

// 哨兵值。块大小 2 MiB 是开发板上 PanVK 建堆的取值（内核日志 heap … created: 2 x 2048 KiB）；块序号与池号是设想值。
void
TestPfsPoison (void)
{
  static const uint64_t   Board[9] = { 0x10463000000ull, 0x1CE98024B00ull, 0x1CE9803CF80ull, 0x10461400000ull, 0x10464000000ull,
                                       0x1CE98041780ull, 0x1CE98041680ull, 0xF298038C00ull,  0x10460400000ull };
  static volatile uint64_t Chunk[0x200000 / 8];
  uint32_t                 Id = 99u;
  uint32_t                 Off = 99u;
  uint32_t                 k;
  int                      Ok = 1;

  Section("KMD-MEM-KBUF heap chunk sentinel");
  Check(RkgPfsHeapPoison(1u, 0x40u) == 0x00007D0001000040ull && RkgPfsHeapPoison(3u, 0x1FFFF8u) == 0x00007D00031FFFF8ull &&
        RkgPfsHeapPoison(0x12345u, 0x7FFFF8u) == 0x00007D23457FFFF8ull, "公式：0x7d00_00000000 + (块序号 << 24) + 偏移，序号取低 16 位");
  for (k = 0u; k < 0x200000u / 8u; k++) {
    Chunk[k] = 0x5A5A5A5A5A5A5A5Aull;                    // 页的"前世内容"
  }
  RkgPfsHeapPoisonFill(Chunk, 0x200000u / 8u, 3u);
  for (k = 0u; k < RKG_PFS_HEAP_HDR_WORDS; k++) {
    if (Chunk[k] != 0u) {
      Ok = 0;
    }
  }
  Check(Ok, "KboInit 2：块头 64 字节（8 个字）为 0");
  for (k = RKG_PFS_HEAP_HDR_WORDS; k < 0x200000u / 8u; k++) {
    if (Chunk[k] != (0x00007D0003000000ull | (uint64_t)k * 8u)) {
      Ok = 0;
    }
  }
  Check(Ok && Chunk[8] == 0x00007D0003000040ull && Chunk[0x200000u / 8u - 1u] == 0x00007D00031FFFF8ull,
        "KboInit 2：2 MiB 的块其余每个字等于哨兵公式（第 8 个字 …040，末字 …1ffff8）");
  Check(JS_HEAP_CHUNK_HDR_SIZE == RKG_PFS_HEAP_HDR_WORDS * 8u, "块头长度与 jobseq.h 的 JS_HEAP_CHUNK_HDR_SIZE 相同");
  // 解码：出错地址 = 哨兵 + 被访问字段的偏移
  Check(RkgPfsPoisonDecode(0x00007D0003000040ull, &Id, &Off) == RKG_PFS_POISON_HEAP && Id == 3u && Off == 0x40u,
        "堆块哨兵解码：块序号 3、偏移 0x40");
  Check(RkgPfsPoisonDecode(0x00007D00031FFFF8ull + 0x10u, &Id, &Off) == RKG_PFS_POISON_HEAP && Id == 3u && Off == 0x200008u,
        "哨兵 + 0x10：仍判为堆块哨兵，偏移相应偏大");
  // PanVK 池的哨兵（mesa 一侧写）：0x7e00_00000000 + (池号 << 28) + 偏移
  Check(RkgPfsPoisonDecode(0x00007E0000000000ull | (0xA7ull << 28) | 0xFFC0ull, &Id, &Off) == RKG_PFS_POISON_POOL && Id == 0xA7u &&
        Off == 0xFFC0u, "池哨兵解码：池号 0xa7、偏移 0xffc0");
  Ok = 1;
  for (k = 0u; k < 9u; k++) {
    if (RkgPfsPoisonDecode(Board[k], &Id, &Off) != RKG_PFS_POISON_NONE || Id != 0u || Off != 0u) {
      Ok = 0;
    }
  }
  Check(Ok && RkgPfsPoisonDecode(0u, &Id, &Off) == RKG_PFS_POISON_NONE && RkgPfsPoisonDecode(0x1FFFDA000ull, &Id, &Off) == RKG_PFS_POISON_NONE,
        "[board] 九个实测出错地址、0 与同步对象页 0x1fffda000 都不是哨兵");
}

// 增量渲染页错误的探针：推入记录环、序言 FLUSH_CACHE2 的低 12 位、注册表开关的归一与 pfdump 的角色
// 认法。序言用真的 JsPrepare 生成（CSIF 96/4/8 是开发板读数）；组 4369、CS 3/4/5 取自 dynamic-indexing 失败现场
// （kmd-segment.txt 的 create hw queue … cs 3|4|5），fence 与时间戳是设想值。
static void
PushRec (RKG_PFS_PUSH_REC *R, uint32_t K)
{
  memset(R, 0, sizeof(*R));
  R->Time100ns = 1000u + K;
  R->GpuTs = 0x10000u + K;
  R->Fence = 500u + K;
  R->Seqno = K;
  R->Group = 4369u;
  R->Cs = 3u + K % 3u;
  R->Preamble = 0x233u;
  R->FlushId = K;
  R->Hwq = 1u;
}

static uint32_t
PushPrep (uint32_t Op, uint64_t WaitSeqno, uint32_t Repeat, uint64_t *W)
{
  JS_PARAMS P;

  (void)JsParamsFromCsif(&P, 96u, 4u, 8u);
  P.SyncAddr = 0x202020u;
  P.CsStart = 0x1E4060000ull;
  P.CsSize = 2416u;
  P.LatestFlush = 0x55u;
  P.FlushOp = Op;
  P.FlushRepeat = Repeat;
  P.WaitSyncAddr = (WaitSeqno != 0u) ? 0x202030u : 0u;
  P.WaitSyncSeqno = WaitSeqno;
  return JsPrepare(&P, W);
}

void
TestPfsPushTrace (void)
{
  static RKG_PFS_PUSH_RING Ring;
  RKG_PFS_PUSH_REC         Out[RKG_PFS_PUSH_LEN + 4u];
  RKG_PFS_PUSH_REC         R;
  uint64_t                 W[JS_INSTRS_PER_JOB];
  uint32_t                 N;
  uint32_t                 K;
  int                      Ok;

  Section("KMD-RCV-PF push trace ring and pfdump roles");
  memset(&Ring, 0, sizeof(Ring));
  Check(RkgPfsPushSnapshot(&Ring, Out, RKG_PFS_PUSH_LEN) == 0u, "空环的快照 0 条");
  PushRec(&R, 1u);
  RkgPfsPushAdd(&Ring, &R);
  N = RkgPfsPushSnapshot(&Ring, Out, RKG_PFS_PUSH_LEN);
  Check(N == 1u && Out[0].Seqno == 1u && Out[0].Group == 4369u && Out[0].Cs == 4u && Out[0].Fence == 501u && Ring.Total == 1u,
        "写 1 条：快照 1 条，字段原样（seqno 1、组 4369、CS 4、fence 501）");
  for (K = 2u; K <= 32u; K++) {
    PushRec(&R, K);
    RkgPfsPushAdd(&Ring, &R);
  }
  N = RkgPfsPushSnapshot(&Ring, Out, RKG_PFS_PUSH_LEN);
  Ok = (N == 32u && Ring.Count == 32u);
  for (K = 0u; Ok && K < N; K++) {
    Ok = (Out[K].Seqno == K + 1u);
  }
  Check(Ok, "写满 32 条：快照 32 条，从旧到新 seqno 1..32");
  PushRec(&R, 33u);
  RkgPfsPushAdd(&Ring, &R);
  N = RkgPfsPushSnapshot(&Ring, Out, RKG_PFS_PUSH_LEN);
  Ok = (N == 32u && Ring.Count == 32u && Ring.Total == 33u);
  for (K = 0u; Ok && K < N; K++) {
    Ok = (Out[K].Seqno == K + 2u);
  }
  Check(Ok, "写 33 条：条数封顶 32，最旧的 seqno 1 被覆盖，快照从 2 到 33");
  for (K = 34u; K <= 70u; K++) {
    PushRec(&R, K);
    RkgPfsPushAdd(&Ring, &R);
  }
  N = RkgPfsPushSnapshot(&Ring, Out, RKG_PFS_PUSH_LEN + 4u);
  Ok = (N == 32u && Ring.Count == 32u && Ring.Total == 70u);
  for (K = 0u; Ok && K < N; K++) {
    Ok = (Out[K].Seqno == K + 39u && Out[K].Time100ns == 1000u + K + 39u);
  }
  Check(Ok, "写 70 条：条数封顶 32，快照从旧到新 seqno 39..70（输出空间多给也只拷 32 条）");
  N = RkgPfsPushSnapshot(&Ring, Out, 4u);
  Check(N == 4u && Out[0].Seqno == 67u && Out[3].Seqno == 70u, "输出只有 4 格时留最新的 4 条（67..70）");

  // 序言 FLUSH_CACHE2 的低 12 位：真的 JsPrepare 生成
  N = PushPrep(JS_FLUSH_OP_FULL, 0u, 0u, W);
  Check(RkgPfsPreambleFlushBits(W, N) == 0x233u, "FULL 序言：0x233");
  N = PushPrep(JS_FLUSH_OP_NO_OTHER, 0u, 0u, W);
  Check(RkgPfsPreambleFlushBits(W, N) == 0x033u, "NO_OTHER 序言（JobFlushCleanMask 位 n）：0x033");
  N = PushPrep(JS_FLUSH_OP_CLEAN, 0u, 0u, W);
  Check(RkgPfsPreambleFlushBits(W, N) == 0x011u, "CLEAN 序言：0x011");
  N = PushPrep(JS_FLUSH_OP_NONE, 0u, 0u, W);
  Check(RkgPfsPreambleFlushBits(W, N) == RKG_PFS_PREAMBLE_NONE, "NONE 序言没有 FLUSH_CACHE2：none");
  N = PushPrep(JS_FLUSH_OP_FULL, 7u, 0u, W);
  Check(RkgPfsPreambleFlushBits(W, N) == 0x233u && (W[2] >> 56) == JS_OP_SYNC_WAIT64,
        "带等片元的 FULL 序言（MOV48、MOV48、SYNC_WAIT64 在前）：仍取到 0x233");
  N = PushPrep(JS_FLUSH_OP_CLEAN, 0u, 2u, W);
  Check(RkgPfsPreambleFlushBits(W, N) == 0x233u, "JobFlushStress 连发的无条件刷新：取第一条，0x233");

  // 注册表开关的归一
  Check(RkgPfsSwitchOn(0, 1u) == 0u && RkgPfsSwitchOn(0, 0u) == 0u, "读不到：0（不看读到的值）");
  Check(RkgPfsSwitchOn(1, 0u) == 0u && RkgPfsSwitchOn(1, 1u) == 1u, "0 是 0，1 是 1");
  Check(RkgPfsSwitchOn(1, 2u) == 1u && RkgPfsSwitchOn(1, 0xFFFFFFFFu) == 1u, "表外值（2、0xffffffff）归一为 1");

  // pfdump 的角色：关时与 RkgPfsTilerSrcReg / Cs == RKG_PFS_CS_FRAG 的判法逐个 CS 相同
  Ok = 1;
  for (K = 0u; K < 8u; K++) {
    uint32_t Q;

    for (Q = 0u; Q <= 8u; Q++) {
      uint32_t Role = RkgPfsCsRole(K, Q, 0u);
      int      WasFrag = (K == RKG_PFS_CS_FRAG);

      if (RkgPfsTilerSrcReg(Role) != RkgPfsTilerSrcReg(K) || (Role == RKG_PFS_CS_FRAG) != WasFrag) {
        Ok = 0;
      }
    }
  }
  Check(Ok, "PfHeapAll 关：CS 0..7、队列数 0..8 的寄存器号与\"先读帧缓冲描述符\"与原判法相同");
  Check(RkgPfsCsRole(0u, 3u, 0u) == RKG_PFS_CS_VT && RkgPfsCsRole(1u, 6u, 0u) == RKG_PFS_CS_FRAG &&
        RkgPfsCsRole(2u, 6u, 0u) == RKG_PFS_ROLE_NONE && RkgPfsCsRole(4u, 6u, 0u) == RKG_PFS_ROLE_NONE,
        "PfHeapAll 关：CS 0 顶点与分块、CS 1 片元，CS 2 与 CS 4 不认");
  Check(RkgPfsCsRole(3u, 6u, 1u) == RKG_PFS_CS_VT && RkgPfsCsRole(4u, 6u, 1u) == RKG_PFS_CS_FRAG &&
        RkgPfsCsRole(5u, 6u, 1u) == RKG_PFS_ROLE_NONE,
        "[board] PfHeapAll 开、6 条队列（D3D12 组 CS 3/4/5）：CS 3 顶点与分块、CS 4 片元、CS 5 不认");
  Check(RkgPfsCsRole(0u, 6u, 1u) == RKG_PFS_ROLE_NONE && RkgPfsCsRole(1u, 6u, 1u) == RKG_PFS_ROLE_NONE &&
        RkgPfsCsRole(2u, 6u, 1u) == RKG_PFS_ROLE_NONE && RkgPfsCsRole(3u, 8u, 1u) == RKG_PFS_CS_VT,
        "PfHeapAll 开、不少于 6 条队列：建组时的 CS 0/1/2 都不认（挑同组队列才轮得到 CS 3）");
  Check(RkgPfsCsRole(0u, 5u, 1u) == RKG_PFS_CS_VT && RkgPfsCsRole(1u, 3u, 1u) == RKG_PFS_CS_FRAG &&
        RkgPfsCsRole(3u, 5u, 1u) == RKG_PFS_ROLE_NONE && RkgPfsCsRole(4u, 5u, 1u) == RKG_PFS_ROLE_NONE,
        "PfHeapAll 开、队列数小于 6：不映射，仍是 CS 0/1");
  Check(RkgPfsTilerSrcReg(RKG_PFS_ROLE_NONE) == 0u, "角色\"无\"取不到寄存器号");
}
