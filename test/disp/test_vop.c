// test_vop.c：hosttest_disp 的用例之一，覆盖 VOP2 基础与扫描输出——中断写字编码、子设备表、拓扑、模式表、换基址、
//   扫描行、直接翻转、时序、蓝屏画面与目的地、锁相环、视频端口时序、旋转、图层与缩放、后级区域、快照、窗口行距、
//   隔行模式。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"
#include "../../common/ratapprox.h"   // D158：最佳分数逼近（纯头）

// 路径字段的接受口径（旋转、缩放、Gamma、颜色基准）
static uint32_t
PathField (uint32_t GammaType, uint32_t Scaling, uint32_t Rotation, uint32_t ColorBasis, uint32_t *Degrees)
{
  return RkgDispCalcPathFieldCheck(GammaType, Scaling, Rotation, ColorBasis, 0u, Degrees);
}
// =====================================================================================================================
// DSP-SCAN-VSYNC irq：中断写字编码与 VP 中断寄存器偏移
// =====================================================================================================================
void
TestIrq (void)
{
  // FS、LINE_FLAG0/1、POST_BUF_EMPTY、FS_FIELD、DSP_HOLD_VALID 加两个组合
  static const uint32_t Bits[8] = { 0x1u, 0x4u, 0x8u, 0x10u, 0x20u, 0x40u, 0x21u, 0xFFFFu };
  uint32_t              Vp;
  uint32_t              Reg;
  uint32_t              Bad;
  uint32_t              i;
  int                   Ok;

  Section("DSP-SCAN-VSYNC irq");

  // 写编码：使能与清源写 (Bits << 16) | Bits，屏蔽只写 Bits << 16
  Check(RkgDispCalcIntEnable(0x21u) == 0x00210021u && RkgDispCalcIntClear(0x21u) == 0x00210021u &&
        RkgDispCalcIntMask(0x21u) == 0x00210000u,
        "FS|FS_FIELD（0x21）：使能与清源 = 0x00210021，屏蔽 = 0x00210000");
  Ok = 1;
  for (i = 0; i < 8; i++) {
    uint32_t b  = Bits[i];
    uint32_t En = RkgDispCalcIntEnable(b);

    if (En != ((b << 16) | b) || (En & 0xFFFFu) != b || (En >> 16) != b ||
        RkgDispCalcIntClear(b) != En || RkgDispCalcIntMask(b) != (b << 16) || (RkgDispCalcIntMask(b) & 0xFFFFu) != 0) {
      Ok = 0;
    }
  }
  Check(Ok, "8 个位集合：使能/清源低半字 = 数据、高半字 = 写使能；屏蔽低半字 = 0（不碰数据位）");
  Check(RkgDispCalcIntEnable(0) == 0 && RkgDispCalcIntClear(0) == 0 && RkgDispCalcIntMask(0) == 0,
        "位集合 0：三个写值都是 0");
  Check(RkgDispCalcIntEnable(0xFFFFu) == 0xFFFFFFFFu && RkgDispCalcIntMask(0xFFFFu) == 0xFFFF0000u,
        "全 16 位：使能 = 0xFFFFFFFF，屏蔽 = 0xFFFF0000");
  Ok = 1;
  for (i = 0; i < 8; i++) {
    if (RkgDispCalcIntEnable(Bits[i]) != RKG_DISP_VOP2_INT_ENABLE(Bits[i]) ||
        RkgDispCalcIntClear(Bits[i]) != RKG_DISP_VOP2_INT_CLEAR(Bits[i]) ||
        RkgDispCalcIntMask(Bits[i]) != RKG_DISP_VOP2_INT_MASK(Bits[i])) {
      Ok = 0;
    }
  }
  Check(Ok, "三个写编码函数与 RKG_DISP_VOP2_INT_ENABLE/CLEAR/MASK 逐位一致");

  // 中断位值：ISR 按 FS_FIELD 认领
  Check(RKG_DISP_VOP2_INT_FS == 0x1u && RKG_DISP_VOP2_INT_LINE_FLAG0 == 0x4u && RKG_DISP_VOP2_INT_LINE_FLAG1 == 0x8u &&
        RKG_DISP_VOP2_INT_POST_BUF_EMPTY == 0x10u && RKG_DISP_VOP2_INT_FS_FIELD == 0x20u &&
        RKG_DISP_VOP2_INT_DSP_HOLD_VALID == 0x40u,
        "中断位 = FS 0x1 / LINE_FLAG0 0x4 / LINE_FLAG1 0x8 / POST_BUF_EMPTY 0x10 / FS_FIELD 0x20 / DSP_HOLD_VALID 0x40");

  // VP 中断寄存器偏移：INT_EN/CLR/STATUS/RAW = 0xA0/0xB0/0xC0/0xD0 + {0,4,8,0xC}
  Bad = 0;
  for (Vp = 0; Vp <= RKG_DISP_VP3; Vp++) {
    for (Reg = 0; Reg < 4; Reg++) {
      if (RkgDispCalcVpIntOff(Vp, Reg) != 0xA0u + Vp * 0x10u + Reg * 4u) {
        Bad++;
      }
    }
  }
  Check(Bad == 0, "RkgDispCalcVpIntOff：VP0～VP3 的 EN/CLR/STATUS/RAW = 0xA0/0xB0/0xC0/0xD0 + {0,4,8,0xC}（不符 %u 处）", Bad);
  Check(RkgDispCalcVpIntOff(RKG_DISP_VP2, 0) == 0xC0u && RkgDispCalcVpIntOff(RKG_DISP_VP2, 2) == 0xC8u &&
        RkgDispCalcVpIntOff(RKG_DISP_VP2, 3) == 0xCCu,
        "第一个口的 VP2：INT_EN 0xC0、INT_STATUS 0xC8、INT_RAW 0xCC");
  Check(RkgDispCalcVpIntOff(4, 0) == 0 && RkgDispCalcVpIntOff(0xFFFFFFFFu, 2) == 0 && RkgDispCalcVpIntOff(0, 4) == 0 &&
        RkgDispCalcVpIntOff(0, 0xFFFFFFFFu) == 0,
        "不存在的 VP（4 起）与选择子（4 起）→ 0");
  Ok = 1;
  for (Vp = 0; Vp <= RKG_DISP_VP3; Vp++) {
    uint32_t En = RKG_DISP_VOP2_VP_INT_EN(Vp);

    if (En != 0xA0u + Vp * 0x10u || En != RkgDispCalcVpIntOff(Vp, 0) ||
        RKG_DISP_VOP2_VP_INT_CLR(Vp) != En + 4 || RKG_DISP_VOP2_VP_INT_STATUS(Vp) != En + 8 ||
        RKG_DISP_VOP2_VP_INT_RAW(Vp) != En + 0xC) {
      Ok = 0;
    }
  }
  Check(Ok, "偏移宏与函数一致，三组依次 +0x10，VP3 的 RAW = 0xDC");

  // 端口描述表 → VP → 中断偏移：按端口取 VP，两个口各落在自己的 VP 上
  Check(RkgDispPortHw[RKG_DISP_PORT0].Vp == RKG_DISP_VP2 &&
        RkgDispCalcVpIntOff(RkgDispPortHw[RKG_DISP_PORT0].Vp, 1) == 0xC4u &&
        RkgDispPortHw[RKG_DISP_PORT1].Vp == RKG_DISP_VP1 &&
        RkgDispCalcVpIntOff(RkgDispPortHw[RKG_DISP_PORT1].Vp, 1) == 0xB4u,
        "端口 0 → VP2 的清源 0xC4；端口 1 → VP1 的清源 0xB4");
}

// =====================================================================================================================
// DSP-TOP-CHILD child：子设备表——UID 0 恒报，UID 1 只在 PortMask 含 bit1 时报
// =====================================================================================================================
void
TestChildTable (void)
{
  RKG_DISP_CHILD_DESC T[4];
  uint32_t            n;
  uint32_t            i;

  Section("DSP-TOP-CHILD child");

  // 只有第一个口（PortMask = 0 / bit0）：1 项，UID 0，VOT_HDMI（第一个口也是 HDMI 口）
  for (i = 0; i < 2; i++) {
    uint32_t Mask = i;                                // 0、1 都不含 bit1
    uint32_t j;
    int      Untouched = 1;

    memset(T, 0xAA, sizeof(T));
    n = RkgDispCalcChildTable(Mask, T, 4);
    Check(n == 1 && T[0].Uid == 0, "PortMask 0x%x: one entry, UID 0", Mask);
    Check(RkgDispCalcChildUidValid(Mask, 0) == 1 && RkgDispCalcChildUidValid(Mask, 1) == 0 &&
          RkgDispCalcChildUidValid(Mask, 2) == 0,
          "PortMask 0x%x: UID 0 valid, UID 1 and 2 invalid", Mask);
    for (j = 1; j < 4; j++) {
      if (T[j].Uid != 0xAAAAAAAAu) {
        Untouched = 0;
      }
    }
    Check(Untouched, "PortMask 0x%x: entries 1-3 untouched", Mask);
  }

  // 两个口（bit1 置位）：2 项，UID 0 与 1；结尾描述符保持全 0
  memset(T, 0, sizeof(T));
  n = RkgDispCalcChildTable(RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1), T, 4);
  Check(n == 2 && T[0].Uid == 0 && T[1].Uid == 1, "PortMask with bit1: two entries, UID 0 and 1");
  // 描述符分块查询的缓存序号：系统按 128 字节一块查询（偏移 0、128、256），偏移 0 记下序号，之后的块序号没变才拷。
  {
    uint32_t Saved = 0xFFFFFFFFu;

    Check(RkgDispCalcConnDescSeq(0u, 5u, &Saved) == 1u && Saved == 5u &&
              RkgDispCalcConnDescSeq(128u, 5u, &Saved) == 1u && RkgDispCalcConnDescSeq(256u, 5u, &Saved) == 1u,
          "descriptor blocks 0/128/256 with the cache sequence unchanged (5): all copied");
    Check(RkgDispCalcConnDescSeq(128u, 6u, &Saved) == 0u && Saved == 5u,
          "the cache changed (sequence 6) between block 0 and block 128: refused, the saved sequence stays 5");
    Check(RkgDispCalcConnDescSeq(0u, 6u, &Saved) == 1u && Saved == 6u && RkgDispCalcConnDescSeq(128u, 6u, &Saved) == 1u,
          "the os queries again from offset 0: the new sequence 6 is saved and the next block is copied");
    Check(RkgDispCalcConnDescSeq(0u, 1u, NULL) == 0u, "no saved slot: refused");
  }
  Check(RkgDispCalcChildUidValid(3, 0) == 1 && RkgDispCalcChildUidValid(3, 1) == 1 &&
        RkgDispCalcChildUidValid(3, 2) == 0,
        "PortMask with bit1: UID 0 and 1 valid, UID 2 invalid");
  // 目标号是不是两个 HDMI 口：目标 2 是 DP，不是物理口，按口号定长的数组只用目标 0、1 作下标。
  Check(RkgDispCalcTgtIsHdmiPort(0) == 1u && RkgDispCalcTgtIsHdmiPort(1) == 1u &&
        RkgDispCalcTgtIsHdmiPort(2) == 0u && RkgDispCalcTgtIsHdmiPort(3) == 0u &&
        RkgDispCalcTgtIsHdmiPort(0xFFFFFFFFu) == 0u,
        "RkgDispCalcTgtIsHdmiPort: 0 and 1 are the HDMI ports; target 2 (displayport), 3 and 0xFFFFFFFF are not");
  Check(T[2].Uid == 0 && T[3].Uid == 0,
        "entries after the two are all zero (terminator slot)");

  // 只有 bit1（不该出现）：UID 0 仍恒报，其后是 UID 1
  n = RkgDispCalcChildTable(RKG_DISP_PORT_BIT(RKG_DISP_PORT1), T, 4);
  Check(n == 2 && T[0].Uid == 0 && T[1].Uid == 1, "PortMask bit1 only: UID 0 still reported, two entries");

  // Out 容量：返回需要的项数，最多写 Max 项；Out = NULL 只取数量
  memset(T, 0xAA, sizeof(T));
  n = RkgDispCalcChildTable(3, T, 1);
  Check(n == 2 && T[0].Uid == 0 && T[1].Uid == 0xAAAAAAAAu, "Max = 1: returns 2, writes only the first entry");
  Check(RkgDispCalcChildTable(3, NULL, 0) == 2 && RkgDispCalcChildTable(0, NULL, 0) == 1,
        "Out = NULL: returns 2 / 1 entries");

  // 目标 2（DP，子设备 UID 2）按 PortMask 的 bit2 出现在表里。0x1 与 0x3 是两个 HDMI 口的两种组合（开发板实测的口
  // 组合就是这两个值：只第一个口 0x1、两个口 0x3）；0x7 是三个目标都报，0x5 与 0x4 是含 bit2 的合成输入，验证项的
  // 顺序与"UID 0 恒报"。UID 依次列出，表尾的空位保持全 0（这里只核对前几项）。
  {
    static const struct {
      uint32_t Mask;
      uint32_t Count;
      uint32_t Uid0;
      uint32_t Uid1;
      uint32_t Uid2;
    } Cases[] = {
      { 0x1u, 1u, 0u, 0u, 0u },
      { 0x3u, 2u, 0u, 1u, 0u },
      { 0x7u, 3u, 0u, 1u, 2u },
      { 0x5u, 2u, 0u, 2u, 0u },
      { 0x4u, 2u, 0u, 2u, 0u },
    };
    uint32_t c;

    for (c = 0; c < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); c++) {
      memset(T, 0, sizeof(T));
      n = RkgDispCalcChildTable(Cases[c].Mask, T, 4);
      // 0x5 与 0x4 的第三项是表尾的空位：只有 2 项时 T[2] 保持全 0
      Check(n == Cases[c].Count && T[0].Uid == Cases[c].Uid0 &&
                (Cases[c].Count < 2u || T[1].Uid == Cases[c].Uid1) &&
                (Cases[c].Count < 3u || T[2].Uid == Cases[c].Uid2),
            "PortMask 0x%x: %u entr(ies), UIDs %u %u %u", Cases[c].Mask, n, (Cases[c].Count > 0u) ? T[0].Uid : 0u,
            (Cases[c].Count > 1u) ? T[1].Uid : 0u, (Cases[c].Count > 2u) ? T[2].Uid : 0u);
      Check(RkgDispCalcChildUidValid(Cases[c].Mask, RKG_DISP_TGT_DP) ==
                (((Cases[c].Mask & RKG_DISP_TGT_BIT_DP) != 0u) ? 1u : 0u) &&
                RkgDispCalcChildUidValid(Cases[c].Mask, RKG_DISP_TGT_COUNT) == 0u,
            "PortMask 0x%x: UID 2 valid only with bit2, UID %u invalid", Cases[c].Mask,
            (uint32_t)RKG_DISP_TGT_COUNT);
    }
  }

  // 报给系统的源数：第一个口的接管结果与 PortMask 的两位。五种掩码各两遍（扫描地址可用 / 不可用）。
  // 可用与不可用的输入都是开发板实测的口径：可用 = 接管时读到的段 2 地址（2 的幂对齐、4 GiB 以下），不可用 = 0。
  {
    static const struct {
      uint32_t Mask;
      uint32_t Usable;
      uint32_t Sources;
    } SrcCases[] = {
      { 0x1u, 1u, 1u }, { 0x1u, 0u, 0u },     // 只有第一个口：接管成功报 1，失败报 0
      { 0x3u, 1u, 2u }, { 0x3u, 0u, 2u },     // 两个口：第二个口的源号要在个数内，接管失败也报 2
      { 0x7u, 1u, 3u }, { 0x7u, 0u, 3u },     // 加 DP：源 2 的编号要在个数内
      { 0x5u, 1u, 3u }, { 0x5u, 0u, 3u },
      { 0x4u, 1u, 3u }, { 0x4u, 0u, 3u },
    };
    uint32_t c;
    int      Bad = 0;

    for (c = 0; c < (uint32_t)(sizeof(SrcCases) / sizeof(SrcCases[0])); c++) {
      uint32_t Got = RkgDispCalcSourceCount(SrcCases[c].Mask, SrcCases[c].Usable);

      if (Got != SrcCases[c].Sources) {
        Bad++;
      }
    }
    Check(Bad == 0, "RkgDispCalcSourceCount: 0x1/0x3/0x7/0x5/0x4 with the takeover address usable and not -> "
          "%u/%u %u/%u %u/%u %u/%u %u/%u (mismatches %u)", 1u, 0u, 2u, 2u, 3u, 3u, 3u, 3u, 3u, 3u, Bad);
  }
}

// =====================================================================================================================
// DSP-TOP-VIDPN topology：拓扑判定——源 0/1 与目标 0/1 任意配对；每目标至多一条路径
// =====================================================================================================================
void
TestTopology (void)
{
  static const struct {
    uint32_t Source;
    uint32_t Target;
    int      Allowed;
  } Pairs[] = {
    { 0, 0, 1 }, { 0, 1, 1 }, { 1, 0, 1 }, { 1, 1, 1 },
    { 2, 2, 1 }, { 2, 0, 0 }, { 2, 1, 0 }, { 0, 2, 1 }, { 1, 2, 1 },
    { 0xFFFFFFFFu, 0, 0 }, { 0, 0xFFFFFFFFu, 0 },
  };
  RKG_DISP_PATH_PAIR P[3];
  uint32_t            i;
  int                 Bad;

  Section("DSP-TOP-VIDPN topology");

  // 单条路径：四种组合都允许，越界 id 拒绝
  Bad = 0;
  for (i = 0; i < (uint32_t)(sizeof(Pairs) / sizeof(Pairs[0])); i++) {
    uint32_t Got = RkgDispCalcPathAllowed(Pairs[i].Source, Pairs[i].Target);

    if ((Got != 0) != (Pairs[i].Allowed != 0)) {
      Bad++;
    }
  }
  Check(Bad == 0, "RkgDispCalcPathAllowed: (0,0) (0,1) (1,0) (1,1) (0,2) (1,2) and (2,2) allowed; (2,0) (2,1) and "
        "0xFFFFFFFF rejected (mismatches %u)", Bad);

  // 空拓扑：0 条路径有效
  Check(RkgDispCalcTopologyValid(NULL, 0) == 1, "0 path(s): valid (all outputs off)");

  // 一条路径：四种组合各查一次
  memset(P, 0, sizeof(P));
  P[0].Source = 0;
  P[0].Target = 0;
  Check(RkgDispCalcTopologyValid(P, 1) == 1, "1 path 0->0: valid (only the first port)");
  P[0].Source = 0;
  P[0].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 1) == 1, "1 path 0->1: valid (only the second port)");
  P[0].Source = 1;
  P[0].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 1) == 1, "1 path 1->1: valid (only the second port, own source)");
  P[0].Source = 1;
  P[0].Target = 0;
  Check(RkgDispCalcTopologyValid(P, 1) == 1, "1 path 1->0: valid (board extend candidate, S11-110)");

  // 两条路径：复制（同一源两个目标）与两种扩展配对有效；同目标两条路径拒绝
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 0;
  P[1].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 2) == 1, "2 paths 0->0 and 0->1: valid (clone from source 0)");
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 2) == 1, "2 paths 0->0 and 1->1: valid (extend)");
  P[0].Source = 1;
  P[0].Target = 0;
  P[1].Source = 0;
  P[1].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 2) == 1, "2 paths 1->0 and 0->1: valid (extend, swapped pairing)");
  P[0].Source = 1;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 2) == 1, "2 paths 1->0 and 1->1: valid (clone from source 1)");
  P[0].Source = 0;
  P[0].Target = 1;
  P[1].Source = 1;
  P[1].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 2) == 0, "2 paths 0->1 and 1->1: rejected (target 1 twice)");
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = 0;
  Check(RkgDispCalcTopologyValid(P, 2) == 0, "2 paths 0->0 and 1->0: rejected (target 0 twice)");

  // 条数上限与空指针
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 0;
  P[1].Target = 1;
  P[2].Source = 1;
  P[2].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 3) == 0, "3 paths: rejected (target 1 twice)");
  Check(RkgDispCalcTopologyValid(NULL, 1) == 0, "NULL path array with 1 path: rejected");

  // 目标 2（DP）：源 2 只能连目标 2；两个 HDMI 源可以接目标 2（复制，VP0 按同一模式扫同一个源的缓冲）。
  Check(RkgDispCalcPathAllowed(RKG_DISP_TGT_DP, RKG_DISP_TGT_DP) == 1 &&
            RkgDispCalcPathAllowed(RKG_DISP_TGT_DP, 0) == 0 && RkgDispCalcPathAllowed(RKG_DISP_TGT_DP, 1) == 0 &&
            RkgDispCalcPathAllowed(0, RKG_DISP_TGT_DP) == 1 && RkgDispCalcPathAllowed(1, RKG_DISP_TGT_DP) == 1,
        "source 2 -> target 2 allowed, source 2 to an hdmi port rejected, an hdmi source to target 2 allowed (clone)");
  memset(P, 0, sizeof(P));
  P[0].Source = RKG_DISP_TGT_DP;
  P[0].Target = RKG_DISP_TGT_DP;
  Check(RkgDispCalcTopologyValid(P, 1) == 1, "1 path 2->2: valid (target 2 on its own source)");
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = 1;
  P[2].Source = RKG_DISP_TGT_DP;
  P[2].Target = RKG_DISP_TGT_DP;
  Check(RkgDispCalcTopologyValid(P, 3) == 1, "3 paths 0->0 and 1->1 and 2->2: valid (all three targets once)");
  P[0].Source = 0;
  P[0].Target = 1;
  P[1].Source = 1;
  P[1].Target = 0;
  P[2].Source = RKG_DISP_TGT_DP;
  P[2].Target = RKG_DISP_TGT_DP;
  Check(RkgDispCalcTopologyValid(P, 3) == 1, "3 paths 0->1 and 1->0 and 2->2: valid (swapped hdmi pairing)");
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = 1;
  P[2].Source = 2;
  P[2].Target = 2;
  Check(RkgDispCalcTopologyValid(P, 3) == 1, "3 paths one per target: valid");
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = 1;
  P[2].Source = 2;
  P[2].Target = 2;
  P[0].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 3) == 0, "3 paths with target 1 twice: rejected");
  P[0].Target = 0;
  P[1].Source = RKG_DISP_TGT_DP;
  Check(RkgDispCalcTopologyValid(P, 3) == 0, "3 paths with source 2 on an hdmi target: rejected");

  // 目标 2 能不能有模式集与路径：开关报不报（PortMask 的 bit2）与连接器报没报接上两两组合。断开的输入是开发板
  // 当前状态（DP 未接，Tgt[2].Connected 为 0），接上的输入是接上处置写 1 之后的状态。
  Check(RkgDispCalcDpTargetState(0x7u, 1u) == RKG_DISP_DP_USABLE &&
            RkgDispCalcDpTargetState(0x7u, 0u) == RKG_DISP_DP_DISCONNECTED &&
            RkgDispCalcDpTargetState(0x3u, 0u) == RKG_DISP_DP_NOT_REPORTED &&
            RkgDispCalcDpTargetState(0x3u, 1u) == RKG_DISP_DP_NOT_REPORTED,
        "target 2: usable only with bit2 and connected; bit2 with no connection is disconnected; no bit2 is not "
        "reported even when the connector says connected");
  Check(strcmp(RkgDispCalcDpTargetStateName(RKG_DISP_DP_USABLE), "target 2 (displayport) is reported and connected") ==
                0 &&
            strcmp(RkgDispCalcDpTargetStateName(RKG_DISP_DP_DISCONNECTED),
                   "target 2 (displayport) is reported but not connected") == 0 &&
            strcmp(RkgDispCalcDpTargetStateName(RKG_DISP_DP_NOT_REPORTED),
                   "target 2 (displayport) is not reported (DpPort 0)") == 0,
        "the three state names are the ones the log lines use");

  // 目标 2 进入复制：源 0 同时接目标 0 与目标 2，另一个源接目标 1；目标 2 两条路径仍拒绝。
  memset(P, 0, sizeof(P));
  P[0].Source = 0;
  P[0].Target = 0;
  P[1].Source = 0;
  P[1].Target = RKG_DISP_TGT_DP;
  P[2].Source = 1;
  P[2].Target = 1;
  Check(RkgDispCalcTopologyValid(P, 3) == 1,
        "3 paths 0->0 and 0->2 and 1->1: valid (clone to target 2 plus extend)");
  P[0].Source = 1;
  P[0].Target = 0;
  P[1].Source = 1;
  P[1].Target = RKG_DISP_TGT_DP;
  P[2].Source = 0;
  P[2].Target = RKG_DISP_TGT_DP;
  Check(RkgDispCalcTopologyValid(P, 3) == 0, "3 paths with target 2 twice: rejected");

  // 推荐的功能 VidPn：三个目标的 8 种连接组合。两个 HDMI 目标都接着才有推荐（2 条）；目标 2 报出来且接着时
  // 在两条 HDMI 路径之后加一条（3 条，TERTIARY）。开关把目标 2 关掉（PortMask 0x3）时不推荐它。连接态的输入
  // 取开发板两种状态：两个 HDMI 口接着（0x3）、DP 接着（0x4）与三个都接着（0x7）。
  {
    static const struct {
      uint32_t PortMask;
      uint32_t Connected;
      uint32_t Count;
      uint32_t Importance[RKG_DISP_TGT_COUNT];   // 按路径序；Count 之后的项不读
    } RecCases[] = {
      { 0x7u, 0x0u, 0u, { 0u, 0u, 0u } },
      { 0x7u, 0x1u, 0u, { 0u, 0u, 0u } },
      { 0x7u, 0x2u, 0u, { 0u, 0u, 0u } },
      { 0x7u, 0x3u, 2u, { RKG_DISP_REC_PRIMARY, RKG_DISP_REC_SECONDARY, 0u } },
      { 0x7u, 0x4u, 0u, { 0u, 0u, 0u } },
      { 0x7u, 0x5u, 0u, { 0u, 0u, 0u } },
      { 0x7u, 0x6u, 0u, { 0u, 0u, 0u } },
      { 0x7u, 0x7u, 3u, { RKG_DISP_REC_PRIMARY, RKG_DISP_REC_SECONDARY, RKG_DISP_REC_TERTIARY } },
      { 0x3u, 0x7u, 2u, { RKG_DISP_REC_PRIMARY, RKG_DISP_REC_SECONDARY, 0u } },
    };
    RKG_DISP_REC_PATH Paths[RKG_DISP_TGT_COUNT];
    uint32_t          c;

    Bad = 0;
    for (c = 0; c < (uint32_t)(sizeof(RecCases) / sizeof(RecCases[0])); c++) {
      uint32_t n = RkgDispCalcRecommendPaths(RecCases[c].PortMask, RecCases[c].Connected, Paths,
                                             RKG_DISP_TGT_COUNT);
      uint32_t i2;

      if (n != RecCases[c].Count) {
        Bad++;
        continue;
      }
      for (i2 = 0; i2 < n; i2++) {
        if (Paths[i2].Source != i2 || Paths[i2].Target != i2 ||
            Paths[i2].Importance != RecCases[c].Importance[i2]) {
          Bad++;
        }
      }
    }
    Check(Bad == 0, "RkgDispCalcRecommendPaths: 8 connection combinations of three targets -> 0/0/0/2/0/0/0/3 paths "
          "with primary/secondary/tertiary, PortMask 0x3 has no target 2 (mismatches %u)", Bad);
    Check(RkgDispCalcRecommendPaths(0x7u, 0x7u, Paths, 2u) == 0u && RkgDispCalcRecommendPaths(0x7u, 0x7u, NULL, 3u) == 0u,
          "3 paths wanted with room for 2 or a NULL array: no recommendation, no partial result");
  }

  // 复制里含目标 2 时两条路径的目标模式必须是同一组时序。输入取开发板上报的两条：1920×1080@60
  // （148 500 000 / 2 475 000）与 Pixio 的 3840×2160@60（594 000 000 / 9 900 000），以及 59.94 Hz 那一档
  // （148 352 000 / 2 475 000）。目标 0 与目标 2 的路径同一模式合格；宽高不同、刷新率不同都不合格。
  {
    RKG_DISP_PATH_PAIR CP[3];
    RKG_DISP_SIGNAL_KEY Key[3];
    uint32_t            A = 0;
    uint32_t            B = 0;

    memset(CP, 0, sizeof(CP));
    memset(Key, 0, sizeof(Key));
    CP[0].Source = 0;
    CP[0].Target = 0;
    CP[1].Source = 0;
    CP[1].Target = RKG_DISP_TGT_DP;
    Key[0].Width = 1920;
    Key[0].Height = 1080;
    Key[0].HTotal = 2200;
    Key[0].VTotal = 1125;
    Key[0].PixelRateHz = 148500000u;
    Key[0].VSyncNum = 148500000u;
    Key[0].VSyncDen = 2475000u;
    Key[1] = Key[0];
    Check(RkgDispCalcCloneDpModeSame(CP, Key, 2u, &A, &B) == 1u,
          "clone 0->0 and 0->2 with the same target mode (1920x1080 148500000/2475000): accepted");
    Key[1].Width = 3840;
    Key[1].Height = 2160;
    Key[1].HTotal = 4400;
    Key[1].VTotal = 2250;
    Key[1].PixelRateHz = 594000000u;
    Key[1].VSyncNum = 594000000u;
    Key[1].VSyncDen = 9900000u;
    Check(RkgDispCalcCloneDpModeSame(CP, Key, 2u, &A, &B) == 0u && A == 0u && B == 1u,
          "clone 0->0 (1920x1080) and 0->2 (Pixio 3840x2160 594000000/9900000): rejected, the pair is reported");
    Key[1] = Key[0];
    Key[1].PixelRateHz = 148352000u;
    Key[1].VSyncNum = 148352000u;
    Check(RkgDispCalcCloneDpModeSame(CP, Key, 2u, &A, &B) == 0u,
          "clone with 60 Hz and 59.94 Hz at the same active size (148500000 vs 148352000 over 2475000): rejected");
    Key[1] = Key[0];
    CP[1].Target = 1;
    Check(RkgDispCalcCloneDpModeSame(CP, Key, 2u, &A, &B) == 1u,
          "two hdmi targets in clone: different target modes stay allowed (target 2 is not on either path)");
    CP[1].Source = 1;
    CP[1].Target = RKG_DISP_TGT_DP;
    Check(RkgDispCalcCloneDpModeSame(CP, Key, 2u, &A, &B) == 1u,
          "different sources: not a clone pair, not compared");
    CP[1].Source = 0;
    Key[1].Width = 0u;
    Check(RkgDispCalcCloneDpModeSame(CP, Key, 2u, &A, &B) == 1u,
          "target 2 mode not pinned yet: not compared");
    Check(RkgDispCalcCloneDpModeSame(NULL, Key, 2u, NULL, NULL) == 1u, "NULL path array: nothing to compare");
  }
}

// =====================================================================================================================
// DSP-TOP-VIDPN modes：模式表——过滤不可用模式、按 Max 截断；兜底模式与 GOP 交接一致
// =====================================================================================================================
void
TestModeTable (void)
{
  RKG_DISP_MODE_DESC Fallback;
  RKG_DISP_MODE_DESC In[8];
  RKG_DISP_MODE_DESC Out[8];
  RKG_DISP_MODE_DESC Bad;
  uint32_t            n;
  uint32_t            i;
  int                 Ok;

  Section("DSP-TOP-VIDPN modes");

  // 作为最后的处理模式 = GOP 交接模式（RKG_DISP_FALLBACK_WIDTH/HEIGHT/PITCH）
  memset(&Fallback, 0xAA, sizeof(Fallback));
  RkgDispCalcModeFallback(&Fallback);
  Check(Fallback.Width == 1920 && Fallback.Height == 1080 && Fallback.Pitch == 7680 &&
        Fallback.Format == RKG_DISP_FMT_A8R8G8B8,
        "fallback = 1920x1080, pitch 7680, A8R8G8B8 (21)");
  Check(RkgDispCalcModeValid(&Fallback) == 1, "fallback is valid");

  // 常见模式可用：1080p、720p、4K，行距刚好 宽×4
  memset(In, 0, sizeof(In));
  In[0].Width = 1920;
  In[0].Height = 1080;
  In[0].Pitch = 7680;
  In[0].Format = RKG_DISP_FMT_A8R8G8B8;
  In[1].Width = 1280;
  In[1].Height = 720;
  In[1].Pitch = 5120;
  In[1].Format = RKG_DISP_FMT_A8R8G8B8;
  In[2].Width = 3840;
  In[2].Height = 2160;
  In[2].Pitch = 15360;
  In[2].Format = 22;
  Ok = 1;
  for (i = 0; i < 3; i++) {
    if (RkgDispCalcModeValid(&In[i]) == 0) {
      Ok = 0;
    }
  }
  Check(Ok, "1920x1080 / 1280x720 / 3840x2160 with pitch = width x 4 are valid");

  // 不可用：宽、高、行距为 0；行距小于 宽×4；宽 ×4 越过 32 位
  memset(&Bad, 0, sizeof(Bad));
  Bad.Width = 0;
  Bad.Height = 1080;
  Bad.Pitch = 7680;
  Check(RkgDispCalcModeValid(&Bad) == 0, "width 0: invalid");
  Bad.Width = 1920;
  Bad.Height = 0;
  Check(RkgDispCalcModeValid(&Bad) == 0, "height 0: invalid");
  Bad.Height = 1080;
  Bad.Pitch = 0;
  Check(RkgDispCalcModeValid(&Bad) == 0, "pitch 0: invalid");
  Bad.Pitch = 7679;
  Check(RkgDispCalcModeValid(&Bad) == 0, "pitch = width x 4 - 1: invalid");
  Bad.Width = 0x40000000u;                   // 宽 × 4 = 0x100000000，超过 32 位行距
  Bad.Pitch = 0xFFFFFFFFu;
  Check(RkgDispCalcModeValid(&Bad) == 0, "width x 4 overflows 32-bit pitch: invalid");
  Check(RkgDispCalcModeValid(NULL) == 0, "NULL mode: invalid");

  // 表：按原顺序过滤，返回可用项数；重复项保留（pfnAddMode 用 ALREADY_IN_MODESET 回绝）
  In[3].Width = 1920;
  In[3].Height = 1080;
  In[3].Pitch = 7000;                        // 行距不足
  In[4] = In[0];                             // 与第一条重复
  In[5].Width = 0;                           // 宽为 0
  In[5].Height = 1080;
  In[5].Pitch = 7680;
  In[6].Width = 1600;
  In[6].Height = 900;
  In[6].Pitch = 6400;
  In[6].Format = 21;
  In[7].Width = 1024;
  In[7].Height = 768;
  In[7].Pitch = 4096;
  In[7].Format = 21;
  memset(Out, 0xAA, sizeof(Out));
  n = RkgDispCalcModeTable(In, 8, Out, 8);
  Check(n == 6, "8 entries with 2 unusable: returns 6 (got %u)", n);
  Check(Out[0].Width == 1920 && Out[0].Height == 1080 && Out[1].Width == 1280 && Out[2].Width == 3840 &&
        Out[3].Width == 1920 && Out[3].Pitch == 7680 && Out[4].Width == 1600 && Out[4].Height == 900 &&
        Out[5].Width == 1024 && Out[5].Height == 768,
        "order kept: 1920x1080, 1280x720, 3840x2160, duplicate 1920x1080, 1600x900, 1024x768");
  Check(Out[6].Width == 0xAAAAAAAAu, "entries past the count untouched");

  // Max 截断：返回可用项数 6，只写前 2 项；Out = NULL 只取数量
  Out[2].Width = 0x12345678u;                // 哨兵：第 3 项不该被写
  n = RkgDispCalcModeTable(In, 8, Out, 2);
  Check(n == 6 && Out[0].Width == 1920 && Out[1].Width == 1280 && Out[2].Width == 0x12345678u,
        "Max 2: returns 6, writes only the first two");
  Check(RkgDispCalcModeTable(In, 8, NULL, 0) == 6, "Out = NULL: returns 6");
  Check(RkgDispCalcModeTable(NULL, 0, Out, 8) == 0 && RkgDispCalcModeTable(NULL, 1, Out, 8) == 0,
        "0 entries or NULL array: returns 0");
  Out[0].Width = 0x12345678u;                // 哨兵：Max 0 时一项都不写
  Check(RkgDispCalcModeTable(In, 8, Out, 0) == 6 && Out[0].Width == 0x12345678u,
        "Max 0: returns 6, writes nothing");

  // 格式透传：同样的几何换格式仍是另一条可用模式
  In[7].Format = 22;
  n = RkgDispCalcModeTable(&In[7], 1, Out, 1);
  Check(n == 1 && Out[0].Format == 22, "format passes through unchanged (X8R8G8B8 = 22)");
}

// =====================================================================================================================
// DSP-HDMI-VP vop2：换基址硬件层——非法端口与非法 PA 零写入；合法时只写本口的 MST 与各自的 CFG_DONE
// =====================================================================================================================
// 写钩子把每一笔写都记下来，按笔数判"零写入"。
// 假寄存器只有每口的 MST（读回值）与提交寄存器，够判偏移、值与顺序。
VOP2_FAKE_WRITE gVop2Writes[VOP2_FAKE_MAX];
int             gVop2WriteCount;
static int             gVop2ReadCount;
static uint32_t        gVop2Mst[RKG_DISP_PORT_COUNT];        // 每口 MST 的假读回值
static uint32_t        gVop2CfgDone;                         // 提交寄存器的假读回值

static void
Vop2FakeWrite (void *Ctx, uint32_t Off, uint32_t Val)
{
  (void)Ctx;
  if (gVop2WriteCount < VOP2_FAKE_MAX) {
    gVop2Writes[gVop2WriteCount].Off = Off;
    gVop2Writes[gVop2WriteCount].Val = Val;
  }
  gVop2WriteCount++;
}

static uint32_t
Vop2FakeRead (void *Ctx, uint32_t Off)
{
  (void)Ctx;
  gVop2ReadCount++;
  if (Off == RKG_DISP_VOP2_CFG_DONE) {
    return gVop2CfgDone;
  }
  if (Off == RkgDispPortHw[RKG_DISP_PORT0].MstOff) {
    return gVop2Mst[RKG_DISP_PORT0];
  }
  if (Off == RkgDispPortHw[RKG_DISP_PORT1].MstOff) {
    return gVop2Mst[RKG_DISP_PORT1];
  }
  return 0;
}

const RKG_DISP_MMIO gVop2Fake = { Vop2FakeWrite, Vop2FakeRead };

void
Vop2Reset (void)
{
  gVop2WriteCount = 0;
  gVop2ReadCount = 0;
  memset(gVop2Writes, 0, sizeof(gVop2Writes));
  gVop2Mst[0] = 0;
  gVop2Mst[1] = 0;
  gVop2CfgDone = 0;
}

// 驱动写换基址的方式：按 RkgDispCalcBaseWriteTable 的写清单逐笔写。钩子为空或清单为空时一笔都不写，回写的笔数。
uint32_t
BaseEmit (const RKG_DISP_MMIO *Mmio, void *Ctx, uint32_t Port, uint32_t DeskWin, uint64_t Pa)
{
  RKG_DISP_BASE_WRITE W[RKG_DISP_BASE_WRITE_COUNT];
  uint32_t            n;
  uint32_t            i;

  if (Mmio == NULL || Mmio->Write == NULL) {
    return 0u;
  }
  n = RkgDispCalcBaseWriteTable(Port, DeskWin, Pa, W, RKG_DISP_BASE_WRITE_COUNT);
  for (i = 0u; i < n; i++) {
    Mmio->Write(Ctx, W[i].Off, W[i].Val);
  }
  return n;
}

void
TestVop2Base (void)
{
  // 非法端口：端口表只有 0、1；非法 PA：0、正好 4 GiB、4 GiB 以上、两份非页对齐
  static const uint32_t BadPorts[2] = { 2u, 0xFFFFFFFFu };
  static const uint64_t BadPas[5] = { 0ull, RKG_DISP_PA_MAX, RKG_DISP_PA_MAX + 0x1000ull, 0x1FFFull, 0x3E0000FFull };
  RKG_DISP_BASE_WRITE T[RKG_DISP_BASE_WRITE_COUNT];
  uint32_t             Port;
  uint32_t             i;
  int                  Wrote;

  Section("DSP-HDMI-VP vop2");

  // 端口表的两项与写清单的来源一致（MST 偏移、CFG_DONE 值）
  Check(RkgDispPortHw[RKG_DISP_PORT0].MstOff == 0x1C14u && RkgDispPortHw[RKG_DISP_PORT0].CfgDone == 0x00048004u &&
        RkgDispPortHw[RKG_DISP_PORT1].MstOff == 0x1814u && RkgDispPortHw[RKG_DISP_PORT1].CfgDone == 0x00028002u,
        "port table: port 0 MST 0x1C14 + cfg_done 0x00048004, port 1 MST 0x1814 + cfg_done 0x00028002");

  // 非法端口：一律零写入。记录值传各口的缺省桌面（开关 0 时的记录），DeskWin 用窗口编号表达
  //（与驱动的 RKG_DISP.Desk.DeskWin 同一取值），由 RkgDispCalcDeskMstOff 换成偏移。
  for (i = 0; i < 2; i++) {
    Vop2Reset();
    Wrote = (int)BaseEmit(&gVop2Fake, NULL, BadPorts[i], RKG_DISP_WIN_ESMART2, 0x3E000000ull);
    Check(Wrote == 0 && gVop2WriteCount == 0, "port 0x%x: %d write(s), %d recorded (must be none)",
          BadPorts[i], Wrote, gVop2WriteCount);
    Vop2Reset();
    Wrote = (int)BaseEmit(&gVop2Fake, NULL, BadPorts[i], RKG_DISP_WIN_ESMART2, 0);
    Check(Wrote == 0 && gVop2WriteCount == 0, "port 0x%x with pa 0: %d write(s), %d recorded (must be none)",
          BadPorts[i], Wrote, gVop2WriteCount);
  }

  // 非法 PA：两个口、五种取值，一律零写入
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    for (i = 0; i < 5; i++) {
      Vop2Reset();
      Wrote = (int)BaseEmit(&gVop2Fake, NULL, Port, (Port == RKG_DISP_PORT0) ? RKG_DISP_WIN_ESMART2
                                                                                         : RKG_DISP_WIN_ESMART0,
                                       BadPas[i]);
      Check(Wrote == 0 && gVop2WriteCount == 0, "port %u pa 0x%llx: %d write(s), %d recorded (must be none)",
            Port, (unsigned long long)BadPas[i], Wrote, gVop2WriteCount);
    }
  }

  // 合法：端口 0 只写 0x1C14 = PA，再写 CFG_DONE = 0x00048004（先地址后提交）
  Vop2Reset();
  Wrote = (int)BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0x3E000000ull);
  Check(Wrote == 2 && gVop2WriteCount == 2, "port 0 pa 0x3E000000: 2 write(s), %d recorded", gVop2WriteCount);
  Check(gVop2WriteCount == 2 && gVop2Writes[0].Off == 0x1C14u && gVop2Writes[0].Val == 0x3E000000u &&
        gVop2Writes[1].Off == RKG_DISP_VOP2_CFG_DONE && gVop2Writes[1].Val == 0x00048004u,
        "port 0 writes: 0x1C14 = 0x3E000000 then 0x000 = 0x00048004");

  // 合法：端口 1 只写 0x1814 = PA，再写 CFG_DONE = 0x00028002；记录换成 CLUSTER1 时同一笔写 0x1210
  Vop2Reset();
  Wrote = (int)BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, 0x3F000000ull);
  Check(Wrote == 2 && gVop2WriteCount == 2 && gVop2Writes[0].Off == 0x1814u &&
        gVop2Writes[0].Val == 0x3F000000u && gVop2Writes[1].Off == RKG_DISP_VOP2_CFG_DONE &&
        gVop2Writes[1].Val == 0x00028002u,
        "port 1 writes: 0x1814 = 0x3F000000 then 0x000 = 0x00028002");
  Vop2Reset();
  Wrote = (int)BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0x3F000000ull);
  Check(Wrote == 2 && gVop2WriteCount == 2 && gVop2Writes[0].Off == 0x1210u &&
        gVop2Writes[0].Val == 0x3F000000u && gVop2Writes[1].Val == 0x00028002u,
        "port 1 with the desktop on cluster1: the same two writes at 0x%04X (cluster1 mst) then cfg_done",
        gVop2Writes[0].Off);

  // 4 GiB 边界：正好 4 GiB 拒绝，4 GiB 下一帧页对齐放行（VOP2 只认 32 位地址）
  Vop2Reset();
  Wrote = (int)BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2,
                                   RKG_DISP_PA_MAX - 0x1000ull);
  Check(Wrote == 2 && gVop2WriteCount == 2 && gVop2Writes[0].Val == 0xFFFFF000u,
        "pa 0xFFFFF000 (last page below 4 GiB): accepted, MST = 0xFFFFF000");

  // 写清单：Out = NULL 只取笔数；Max 不够时不写 Out 但照样回 2
  Check(RkgDispCalcBaseWriteTable(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0x10000000ull, NULL, 0) == 2,
        "WriteTable with Out = NULL: returns 2");
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTable(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, 0x10000000ull, T,
                                  RKG_DISP_BASE_WRITE_COUNT) == 2 &&
        T[0].Off == 0x1814u && T[0].Val == 0x10000000u && T[1].Off == RKG_DISP_VOP2_CFG_DONE && T[1].Val == 0x00028002u,
        "WriteTable: 0x1814 then 0x000 = 0x00028002");
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTable(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0x10000000ull, T, 1) == 2 &&
        T[0].Off == 0xAAAAAAAAu,
        "WriteTable with Max 1: returns 2, Out untouched");

  // 读回：非法端口一次都不读；合法端口先读 CFG_DONE 再读本口 MST
  Vop2Reset();
  gVop2Mst[RKG_DISP_PORT0] = 0x12345000u;
  gVop2ReadCount = 0;
  Check(RkgDispCalcBaseRead(&gVop2Fake, NULL, 2, RKG_DISP_WIN_ESMART2, NULL) == 0 && gVop2ReadCount == 0,
        "Read port 2: returns 0, %d read(s) (must be none)", gVop2ReadCount);
  Check(RkgDispCalcBaseRead(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, NULL) == 0x12345000u,
        "Read port 0: returns the MST readback 0x12345000");
  gVop2Mst[RKG_DISP_PORT1] = 0x23456000u;
  gVop2CfgDone = 0x00028000u;
  Check(RkgDispCalcBaseRead(&gVop2Fake, NULL, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &T[0].Val) == 0x23456000u &&
        T[0].Val == 0x00028000u,
        "Read port 1: MST 0x23456000, cfg_done readback 0x00028000");
  Vop2Reset();
  Check(RkgDispCalcBaseRead(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &T[0].Val) == 0 && T[0].Val == 0,
        "Read with nothing driven: returns 0 and cfg_done 0");

  // 钩子缺失：不写、不崩
  Vop2Reset();
  Check(BaseEmit(NULL, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0x3E000000ull) == 0 &&
        gVop2WriteCount == 0 &&
        RkgDispCalcBaseRead(NULL, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, NULL) == 0,
        "NULL hook: 0 write(s), read 0");
}

// =====================================================================================================================
// DSP-SCAN-PORT0 takeover：固件扫描地址是否可用——0、≥ 4 GiB、非页对齐三种不可用，接管失败就不报源
// =====================================================================================================================
void
TestScanAddrUsable (void)
{
  Section("DSP-SCAN-PORT0 takeover");

  // 不可用：0（没接管 / 读不到）、正好 4 GiB、4 GiB 以上、两份非页对齐（一份低于 4 GiB、一份高于）
  Check(RkgDispCalcScanAddrUsable(0) == 0, "pa 0: unusable");
  Check(RkgDispCalcScanAddrUsable(RKG_DISP_PA_MAX) == 0, "pa 4 GiB: unusable");
  Check(RkgDispCalcScanAddrUsable(RKG_DISP_PA_MAX + 0x1000ull) == 0, "pa 4 GiB + 4 KiB: unusable");
  Check(RkgDispCalcScanAddrUsable(0x3E000800ull) == 0, "pa 0x3E000800 (below 4 GiB, not page aligned): unusable");
  Check(RkgDispCalcScanAddrUsable(0xFFFFFFFFull) == 0, "pa 0xFFFFFFFF (not page aligned): unusable");

  // 可用：普通页首、4 GiB 下一帧的最后一页
  Check(RkgDispCalcScanAddrUsable(0x1000ull) == 1, "pa 0x1000: usable");
  Check(RkgDispCalcScanAddrUsable(0x3E000000ull) == 1, "pa 0x3E000000: usable");
  Check(RkgDispCalcScanAddrUsable(RKG_DISP_PA_MAX - 0x1000ull) == 1, "pa 0xFFFFF000 (last page below 4 GiB): usable");
}

// =====================================================================================================================
// DSP-SCAN-FLIP flip：整面长度按提交模式的行距算
// =====================================================================================================================
void
TestFlipSpan (void)
{
  Section("DSP-SCAN-FLIP flip");

  // 整面长度：(高 − 1) × 行距 + 宽 × 4。行距 = 宽 × 4 时正是 高 × 行距。
  Check(RkgDispCalcFlipSpan(1920, 1080, 7680) == 1080ull * 7680ull, "1080p pitch 7680: span 8294400 (1080 x 7680)");
  Check(RkgDispCalcFlipSpan(1280, 720, 5120) == 720ull * 5120ull, "720p pitch 5120: span 3686400");
  Check(RkgDispCalcFlipSpan(1920, 1, 7680) == 7680ull, "height 1: span = one row, 7680");
  Check(RkgDispCalcFlipSpan(1920, 1080, 8192) == 1079ull * 8192ull + 7680ull,
        "pitch 8192 over 1080 rows: span uses (height - 1) rows plus width x 4");

  // 模式不可用：几何为 0、行距装不下一行、整面 ≥ 4 GiB（宽 × 4 已经越限）
  Check(RkgDispCalcFlipSpan(0, 1080, 7680) == 0, "width 0: span 0");
  Check(RkgDispCalcFlipSpan(1920, 0, 7680) == 0, "height 0: span 0");
  Check(RkgDispCalcFlipSpan(1920, 1080, 7679) == 0, "pitch = width x 4 - 1: span 0");
  Check(RkgDispCalcFlipSpan(0xFFFFFFFFu, 2, 0xFFFFFFFFu) == 0, "width x 4 above 4 GiB: span 0");
  Check(RkgDispCalcFlipSpan(1920, 0xFFFFFFFFu, 0xFFFFFFFFu) == 0, "(height - 1) x pitch above 4 GiB: span 0");
}

// =====================================================================================================================
// DSP-SCAN-SLINE scanline：扫描行估算——帧首、消隐区、超过一帧三种情况，加上数据不足时不出行
// =====================================================================================================================
// 1080p 的时序：总行数 1125、有效 1080（VTOTAL_VS_END = 0x04650005）。
// 一帧取 900000 个 QPC 单位（90 ms，约 11 Hz，仍在 1 ms～100 ms 的允许范围内），每行正好 800 个单位，便于手算。
// 估算算出来的是行计数：0 是帧首（场同步起点），第 0 有效行在计数 dsp_vact_st 处。前半段用例按相位 0（有效区从
// 计数 0 起）核估算本身，后半段按开发板读回的相位 41（VACT_ST_END 0x00290461）核偏移。
void
TestScanLine (void)
{
  RKG_DISP_SCAN_DESC S;
  uint32_t           Line;
  uint32_t           Blank;

  Section("DSP-SCAN-SLINE scanline");

  // VTOTAL_VS_END 的高 16 位就是总行数；低 16 位（场同步结束行）不参与估算
  Check(RkgDispCalcVtTotal(0x04650005u) == 1125u, "VTOTAL_VS_END 0x04650005: total lines 1125");
  Check(RkgDispCalcVtTotal(0x00000000u) == 0u, "VTOTAL_VS_END 0: total lines 0");
  Check(RkgDispCalcVtTotal(0xFFFFFFFFu) == 65535u, "VTOTAL_VS_END 0xFFFFFFFF: total lines 65535");
  Check(RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VP2) == 0xE50u,
        "VP2 VTOTAL_VS_END offset 0xE50 (VP base 0xE00 + 0x50)");

  // 两个口：目标号即端口号，总行数按本口 VP 的 VTOTAL 取。目标 1 读 VP1 的 0xD50（不是第一个口的 0xE50）。
  Check(RKG_DISP_VOP2_VP_VTOTAL_VS_END(RkgDispPortHw[RKG_DISP_PORT1].Vp) == 0xD50u &&
        RKG_DISP_VOP2_VP_VTOTAL_VS_END(RkgDispPortHw[RKG_DISP_PORT0].Vp) == 0xE50u,
        "target 1 reads VP1 VTOTAL_VS_END at 0xD50, target 0 reads VP2 at 0xE50");
  // 以下五条取开关 DpPort = 0 的已报告位图（0x3），结论与没有第三个目标时相同。
  Check(RkgDispCalcScanTarget(0u, HOST_TGT_HDMI, 1u, 0u, 0u) == RKG_DISP_SCAN_TGT_OK &&
        RkgDispCalcScanTarget(1u, HOST_TGT_HDMI, 0u, 1u, 0u) == RKG_DISP_SCAN_TGT_OK,
        "target 0 taken over / target 1 lit: estimate");
  Check(RkgDispCalcScanTarget(1u, HOST_TGT_HDMI, 1u, 0u, 0u) == RKG_DISP_SCAN_TGT_NOT_READY,
        "target 1 with the second port not lit (clone standby): not ready (old code rejected target 1 as a bad parameter)");
  Check(RkgDispCalcScanTarget(0u, HOST_TGT_HDMI, 0u, 1u, 0u) == RKG_DISP_SCAN_TGT_NOT_READY,
        "target 0 not taken over: not ready");
  Check(RkgDispCalcScanTarget(2u, HOST_TGT_HDMI, 1u, 1u, 0u) == RKG_DISP_SCAN_TGT_BAD &&
        RkgDispCalcScanTarget(0xFFFFFFFFu, HOST_TGT_HDMI, 1u, 1u, 0u) == RKG_DISP_SCAN_TGT_BAD,
        "target 2 and D3DDDI_ID_UNINITIALIZED (0xffffffff): bad target");
  // 开关 DpPort = 1（缺省，已报告位图 0x7）：目标 2 是有效目标，按 VP0 有没有生效的模式（DpAppliedValid）分可读与
  // 没就绪；DpPort = 0 时仍按参数错（上一条）。目标 3 与 0xffffffff 在两种位图下都是参数错；目标 1 没有报告（位图
  // 0x5，Hdmi1Port = 0）时同样是参数错。两个 HDMI 目标的结论与位图 0x3 时逐项相同。
  Check(RkgDispCalcScanTarget(2u, HOST_TGT_ALL, 0u, 0u, 1u) == RKG_DISP_SCAN_TGT_OK &&
        RkgDispCalcScanTarget(2u, HOST_TGT_ALL, 1u, 1u, 0u) == RKG_DISP_SCAN_TGT_NOT_READY,
        "DpPort 1: target 2 with vp0 lit -> estimate (reads vp0); vp0 not lit -> not ready");
  Check(RkgDispCalcScanTarget(3u, HOST_TGT_ALL, 1u, 1u, 1u) == RKG_DISP_SCAN_TGT_BAD &&
        RkgDispCalcScanTarget(0xFFFFFFFFu, HOST_TGT_ALL, 1u, 1u, 1u) == RKG_DISP_SCAN_TGT_BAD &&
        RkgDispCalcScanTarget(1u, 0x5u, 1u, 1u, 1u) == RKG_DISP_SCAN_TGT_BAD,
        "DpPort 1: target 3, 0xffffffff and an unreported target 1 (mask 0x5) -> bad target");
  Check(RkgDispCalcScanTarget(0u, HOST_TGT_ALL, 1u, 0u, 0u) == RKG_DISP_SCAN_TGT_OK &&
        RkgDispCalcScanTarget(1u, HOST_TGT_ALL, 0u, 1u, 0u) == RKG_DISP_SCAN_TGT_OK &&
        RkgDispCalcScanTarget(0u, HOST_TGT_ALL, 0u, 1u, 1u) == RKG_DISP_SCAN_TGT_NOT_READY &&
        RkgDispCalcScanTarget(1u, HOST_TGT_ALL, 1u, 0u, 1u) == RKG_DISP_SCAN_TGT_NOT_READY,
        "DpPort 1: targets 0 and 1 decide on their own port only, the dp state does not change them");
  // 第二个口的 1080p60（开发板实测 VTOTAL_VS_END 0x04650005 的同一组时序）与它自己实测的帧长：半帧落在第 562 行。
  memset(&S, 0, sizeof(S));
  S.Vsync100ns = 0x2000000ull;
  S.Period100ns = 166667ull;                         // 60 Hz 的一帧（100 ns 单位）
  S.TotalLines = RkgDispCalcVtTotal(0x04650005u);
  S.ActiveLines = 1080u;
  S.Now100ns = S.Vsync100ns + S.Period100ns / 2u;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 562u && Blank == 0,
        "second port 1080p60, half its own frame: line %u", Line);

  // 有效行数取本口 VP 的 VACT_ST_END（高半字起始行、低半字结束行），是目标时序的，不是源的高。
  // 0x005208C2 是开发板上第一个口 2160p60 的读回（场有效区 82～2242），0x00290461 是 1080p60 的（41～1121）。
  Check(RKG_DISP_VOP2_VP_VACT_ST_END(RkgDispPortHw[RKG_DISP_PORT0].Vp) == 0xE54u &&
        RKG_DISP_VOP2_VP_VACT_ST_END(RkgDispPortHw[RKG_DISP_PORT1].Vp) == 0xD54u,
        "target 0 reads VP2 VACT_ST_END at 0xE54, target 1 reads VP1 at 0xD54");
  Check(RkgDispCalcScanActive(0x005208C2u, 0u) == 2160u, "VACT_ST_END 0x005208C2 progressive: %u active lines",
        RkgDispCalcScanActive(0x005208C2u, 0u));
  Check(RkgDispCalcScanActive(0x00290461u, 0u) == 1080u, "VACT_ST_END 0x00290461 progressive: %u active lines",
        RkgDispCalcScanActive(0x00290461u, 0u));
  Check(RkgDispCalcScanActive(0x00140230u, 1u) == 1080u,
        "VACT_ST_END 0x00140230 interlaced (one field 20..560): %u active lines in the frame",
        RkgDispCalcScanActive(0x00140230u, 1u));
  Check(RkgDispCalcScanActive(0x00000000u, 0u) == 0u && RkgDispCalcScanActive(0x04610029u, 0u) == 0u &&
        RkgDispCalcScanActive(0x00290029u, 0u) == 0u,
        "VACT_ST_END 0, end below start, end equal to start: 0 active lines");

  // 源 1920x1080 经路径缩放铺到目标 3840x2160（总行数 2250，VTOTAL_VS_END 读回 0x08CA000A）：行号按目标的 2160 行报。
  // 半帧处是第 1124 行，在有效区内；按源的高 1080 算时这一刻会被报成消隐里的第 1079 行。
  memset(&S, 0, sizeof(S));
  S.Vsync100ns = 0x2000000ull;
  S.Period100ns = 166667ull;
  S.TotalLines = RkgDispCalcVtTotal(0x08CA000Au);
  S.ActiveLines = RkgDispCalcScanActive(0x005208C2u, 0u);
  S.Now100ns = S.Vsync100ns + 83333ull;
  Check(S.TotalLines == 2250u && RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1124u && Blank == 0,
        "source 1080p on a 2160p target, half a frame: line %u blank %u (target timing)", Line, Blank);
  S.Now100ns = S.Vsync100ns + 159900ull;              // 159900 × 2250 / 166667 = 2158.6
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 2158u && Blank == 0,
        "source 1080p on a 2160p target, near the end of the active area: line %u blank %u", Line, Blank);
  S.Now100ns = S.Vsync100ns + 163000ull;              // 163000 × 2250 / 166667 = 2200.5
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 2159u && Blank == 1,
        "source 1080p on a 2160p target, in vertical blank: line %u blank %u (last active line 2159)", Line, Blank);
  S.ActiveLines = 1080u;                          // 对照：有效行取成源的高时同一时刻的结果（开发板上读到的错值）
  S.Now100ns = S.Vsync100ns + 83333ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1079u && Blank == 1,
        "the same instant with the source height 1080 as the active lines: line %u blank %u (the wrong reading)",
        Line, Blank);

  // ---- 相位：行计数的 0 是帧首（场同步起点），第 0 有效行在计数 dsp_vact_st 处 ------------------------------
  // DSP_VACT_ST_END 的高半字就是这一相位：开发板 1080p60 读回 0x00290461（41～1121）、2160p60 读回 0x005208C2
  // （82～2242）。改前把计数当成有效区内的行号，帧首到第一个有效行之间的场同步与后肩被报成第 0～40 行。
  memset(&S, 0, sizeof(S));
  S.Vsync100ns = 0x1000000ull;
  S.Period100ns = 900000ull;                          // 每行 800 qpc：换算出来的就是行计数
  S.TotalLines = 1125u;
  S.ActiveLines = RkgDispCalcScanActive(0x00290461u, 0u);
  Check(RkgDispCalcScanActiveStart(0x00290461u) == 41u && S.ActiveLines == 1080u,
        "VACT_ST_END 0x00290461: 1080 active lines starting at counter %u",
        RkgDispCalcScanActiveStart(0x00290461u));
  Check(RkgDispCalcScanActiveStart(0x005208C2u) == 82u && RkgDispCalcScanActiveStart(0x00000000u) == 0u,
        "VACT_ST_END 0x005208C2 starts at counter 82; an empty register starts at 0");
  S.Now100ns = S.Vsync100ns;                          // 计数 0：帧首，在场同步脉冲里
  Check(RkgDispCalcScanLine(&S, 41u, &Line, &Blank) == 1 && Line == 1079u && Blank == 1,
        "phase 41, frame start (counter 0): blank, reports the last active line %u", Line);
  S.Now100ns = S.Vsync100ns + 40ull * 800ull;         // 计数 40：后肩最后一个消隐行
  Check(RkgDispCalcScanLine(&S, 41u, &Line, &Blank) == 1 && Line == 1079u && Blank == 1,
        "phase 41, counter 40 (last back porch line): still blank");
  S.Now100ns = S.Vsync100ns + 41ull * 800ull;         // 计数 41：第一个有效行
  Check(RkgDispCalcScanLine(&S, 41u, &Line, &Blank) == 1 && Line == 0u && Blank == 0,
        "phase 41, counter 41: the first active line %u", Line);
  S.Now100ns = S.Vsync100ns + 562ull * 800ull;        // 半帧：计数 562，有效区的第 521 行
  Check(RkgDispCalcScanLine(&S, 41u, &Line, &Blank) == 1 && Line == 521u && Blank == 0,
        "phase 41, counter 562 (half a frame): active line %u (phase 0 reports 562)", Line);
  S.Now100ns = S.Vsync100ns + 1120ull * 800ull;       // 计数 1120：最后一个有效行
  Check(RkgDispCalcScanLine(&S, 41u, &Line, &Blank) == 1 && Line == 1079u && Blank == 0,
        "phase 41, counter 1120: the last active line 1079, not blank");
  S.Now100ns = S.Vsync100ns + 1121ull * 800ull;       // 计数 1121：场同步前肩，消隐
  Check(RkgDispCalcScanLine(&S, 41u, &Line, &Blank) == 1 && Line == 1079u && Blank == 1,
        "phase 41, counter 1121 (front porch): blank (phase 0 reports line 0 here)");

  memset(&S, 0, sizeof(S));
  S.Vsync100ns  = 0x1000000ull;
  S.Period100ns = 900000ull;
  S.TotalLines = 1125u;
  S.ActiveLines = 1080u;

  // 帧首：刚同步那一刻是第 0 行，不在消隐区；再过一行的时间是第 1 行
  S.Now100ns = S.Vsync100ns;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 0 && Blank == 0, "frame start: line 0, not blank");
  S.Now100ns = S.Vsync100ns + 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1 && Blank == 0, "one line later: line 1, not blank");
  S.Now100ns = S.Vsync100ns + 500ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 500 && Blank == 0, "half a frame: line 500, not blank");

  // 消隐区：最后一条有效行仍在有效区内；第 1080 行起到第 1124 行都在消隐区，报最后一有效行
  S.Now100ns = S.Vsync100ns + 1079ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1079 && Blank == 0,
        "last active line (1079): not blank");
  S.Now100ns = S.Vsync100ns + 1080ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1079 && Blank == 1,
        "first blanking line (1080): blank, reports the last active line 1079");
  S.Now100ns = S.Vsync100ns + 1124ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1079 && Blank == 1,
        "last line of the frame (1124): blank, reports 1079");

  // 超过一帧：整数帧回绕（掉过同步），正好一帧回到帧首，一帧半落在第 562 行
  S.Now100ns = S.Vsync100ns + S.Period100ns;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 0 && Blank == 0,
        "exactly one frame later: wrapped to line 0");
  S.Now100ns = S.Vsync100ns + 2ull * S.Period100ns;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 0 && Blank == 0,
        "two frames later: wrapped to line 0");
  S.Now100ns = S.Vsync100ns + S.Period100ns + 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1 && Blank == 0,
        "one frame plus one line: wrapped to line 1");
  S.Now100ns = S.Vsync100ns + 10ull * S.Period100ns + 500ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 500 && Blank == 0,
        "ten frames plus half a frame: wrapped to line 500");

  // 有效行等于总行数（没有消隐可算）时任何时刻都不报消隐，行号不超出最后一有效行
  S.Now100ns = S.Vsync100ns + 899999ull;
  S.TotalLines = 1080u;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 1079 && Blank == 0,
        "no blanking (total = active): line 1079, not blank");
  S.TotalLines = 1125u;

  // 时钟没前进（查询早于最近一次同步）时按帧首算，不出负数
  S.Now100ns = S.Vsync100ns - 400000ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line == 0 && Blank == 0,
        "query before the last vsync: line 0, not blank");

  // 数据不足：一个都不出。输出先写成哨兵，核对被清零。
  Line = 0x1234u;
  Blank = 0x5678u;
  Check(RkgDispCalcScanLine(NULL, 0u, &Line, &Blank) == 0 && Line == 0 && Blank == 0, "NULL description: 0, outputs cleared");
  Line = 0x1234u;
  Blank = 0x5678u;
  Check(RkgDispCalcScanLine(&S, 0u, NULL, &Blank) == 0 && Blank == 0, "NULL ScanLine: 0, InVerticalBlank cleared");
  Line = 0x1234u;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, NULL) == 0 && Line == 0, "NULL InVerticalBlank: 0, ScanLine cleared");

  S.Now100ns = S.Vsync100ns + 800ull;
  S.Vsync100ns = 0;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "no vsync yet (qpc 0): 0");
  S.Vsync100ns = 0x1000000ull;
  S.Period100ns = 0;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "no frame period measured yet: 0");
  S.Period100ns = RKG_DISP_SCAN_PERIOD_MIN_100NS - 1ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "period below 1 ms: 0");
  S.Period100ns = RKG_DISP_SCAN_PERIOD_MAX_100NS + 1ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "period above 100 ms: 0");
  S.Period100ns = RKG_DISP_SCAN_PERIOD_MIN_100NS;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1, "period exactly 1 ms (1 kHz): accepted");
  S.Period100ns = RKG_DISP_SCAN_PERIOD_MAX_100NS;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1 && Line < 1080u, "period exactly 100 ms (10 Hz): accepted");
  S.Period100ns = 900000ull;
  S.TotalLines = 0;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "total lines 0: 0");
  S.TotalLines = 1125u;
  S.ActiveLines = 0;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "active lines 0 (no mode committed): 0");
  S.ActiveLines = 1130u;                       // 有效行多于总行数：时序自相矛盾
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 0, "active lines above total lines: 0");

  // ---- 成功查询的日志限频：按时间（同一目标每 RKG_DISP_SCAN_LOG_GAP_MS 一行），不按调用进程 -------------------------
  // 这个 DDI 不在调用方的进程上下文里进来，Pid 换不动：按进程限频时判据那一步的内核日志窗口永远是 0 字节。
  // 时间口径是 KeQueryInterruptTimePrecise 的 100 ns：1 毫秒 = 10000 个单位，2 秒 = 20000000 个。
  Check(RKG_DISP_SCAN_LOG_GAP_MS == 2000u, "the scanline log gap is 2000 ms (20000000 x 100 ns) per target");
  Check(RkgDispCalcScanLogDue(0u, 0u) == 1u, "first query at clock 0 (no line logged yet): logs");
  Check(RkgDispCalcScanLogDue(0u, 0x2000000ull) == 1u, "no line logged yet: the first successful query logs");
  Check(RkgDispCalcScanLogDue(0u, 0xFFFFFFFFFFFFFFFFull) == 1u, "no line logged yet, widest clock: logs");
  Check(RkgDispCalcScanLogDue(0x2000000ull, 0x2000000ull) == 0u, "the same instant as the last line: silent");
  Check(RkgDispCalcScanLogDue(0x2000000ull, 0x2000000ull + 1999ull * 10000ull) == 0u,
        "1999 ms after the last line: silent (60 queries a frame would flood the ring)");
  Check(RkgDispCalcScanLogDue(0x2000000ull, 0x2000000ull + 19999000ull) == 0u,
        "1999.9 ms after the last line: silent (one tick short of the gap)");
  Check(RkgDispCalcScanLogDue(0x2000000ull, 0x2000000ull + 20000000ull) == 1u, "2000 ms after the last line: logs");
  Check(RkgDispCalcScanLogDue(0x2000000ull, 0x2000000ull + 40000000ull) == 1u,
        "two gaps later, no line in between (the call comes from another context): logs");
  Check(RkgDispCalcScanLogDue(0x2000000ull, 0x2000000ull + 20000000ull + 166667ull) == 1u,
        "one 1080p60 frame past the gap (2 s + 16.7 ms): logs");
  Check(RkgDispCalcScanLogDue(0x8000000000000000ull, 0u) == 0u && RkgDispCalcScanLogDue(100ull, 99ull) == 0u,
        "clock went backwards: silent");
}

// =====================================================================================================================
// DSP-SCAN-FLIP directflip：直接翻转——光圈段的段标志字加 DirectFlip 位；提交模式必须能直接交给 VOP2 扫
// =====================================================================================================================
// 段标志：DXGK_SEGMENTFLAGS 的 DirectFlip 是 bit 10（字段次序 Aperture 0、Agp 1、CpuVisible 2、UseBanking 3、
// CacheCoherent 4、PitchAlignment 5、PopulatedFromSystemMemory 6、PreservedDuringStandby 7、
// PreservedDuringHibernate 8、PartiallyPreservedDuringHibernate 9、DirectFlip 10；来源见 dispout_regs.h 的同名常量）。
// 提交模式：32 位 RGB 两档、行距装得下一行、整面 < 4 GiB 才算能直接扫；别的格式要经 blit 换，直接翻转不做。
void
TestDirectFlip (void)
{
  static const uint32_t GoodFmt[2] = { RKG_DISP_FMT_A8R8G8B8, RKG_DISP_FMT_X8R8G8B8 };
  // 段描述取值（光圈段基础标志 = CpuVisible 0x4 | PopulatedFromSystemMemory 0x40）
  const uint32_t        Scanout = 0x00000044u;
  RKG_DISP_MODE_DESC    M;
  uint32_t              i;

  Section("DSP-SCAN-FLIP directflip");

  // 段标志位：DirectFlip = 0x400；开关为 1 时只多这一位，为 0 时逐位不变（缺省路径不报这个能力）
  Check(RKG_DISP_SEGDESC_F_DIRECTFLIP == 0x00000400u, "DirectFlip bit 10 = 0x400");
  Check(RkgDispCalcSegFlags(Scanout, 1) == 0x00000444u,
        "GpuDisplay 1: scanout flags 0x%x + DirectFlip = 0x%x (got 0x%x)", Scanout,
        Scanout | RKG_DISP_SEGDESC_F_DIRECTFLIP, RkgDispCalcSegFlags(Scanout, 1));
  Check(RkgDispCalcSegFlags(Scanout, 0) == Scanout, "GpuDisplay 0: flags unchanged (0x%x)", Scanout);
  Check(RkgDispCalcSegFlags(0, 1) == RKG_DISP_SEGDESC_F_DIRECTFLIP && RkgDispCalcSegFlags(0, 0) == 0,
        "empty base flags: only the DirectFlip bit moves");
  Check((RKG_DISP_SEGDESC_F_DIRECTFLIP & Scanout) == 0, "DirectFlip does not collide with the scanout bits");

  // 可以直接扫：两档 32 位 RGB，1080p 与 720p、行距 = 宽 × 4
  memset(&M, 0, sizeof(M));
  M.Width = 1920;
  M.Height = 1080;
  M.Pitch = 7680;
  for (i = 0; i < 2; i++) {
    M.Format = GoodFmt[i];
    Check(RkgDispCalcDirectFlipMode(&M) == 1, "1920x1080 pitch 7680 fmt %u: direct flip ok", GoodFmt[i]);
  }
  M.Width = 1280;
  M.Height = 720;
  M.Pitch = 5120;
  M.Format = RKG_DISP_FMT_A8R8G8B8;
  Check(RkgDispCalcDirectFlipMode(&M) == 1, "1280x720 pitch 5120 fmt 21: direct flip ok");
  M.Pitch = 8192;                              // 行距带填充仍能扫：VOP2 按字节行距取行首
  Check(RkgDispCalcDirectFlipMode(&M) == 1, "padded pitch 8192: direct flip ok");

  // 格式不兼容：非 32 位 RGB 一律拒（0 = UNKNOWN、20 = R8G8B8 24 位、23 = R5G6B5 16 位、0xFFFFFFFF = 越界值）
  M.Pitch = 5120;
  for (i = 0; i < 4; i++) {
    static const uint32_t BadFmt[4] = { 0u, 20u, 23u, 0xFFFFFFFFu };

    M.Format = BadFmt[i];
    Check(RkgDispCalcDirectFlipMode(&M) == 0, "fmt %u: not direct-flip capable", BadFmt[i]);
  }

  // 行距与尺寸不兼容：行距装不下一行、几何为 0、整面 ≥ 4 GiB
  M.Format = RKG_DISP_FMT_A8R8G8B8;
  M.Pitch = 5119;
  Check(RkgDispCalcDirectFlipMode(&M) == 0, "pitch below width x 4: rejected");
  M.Pitch = 5120;
  M.Width = 0;
  Check(RkgDispCalcDirectFlipMode(&M) == 0, "width 0: rejected");
  M.Width = 1280;
  M.Height = 0;
  Check(RkgDispCalcDirectFlipMode(&M) == 0, "height 0: rejected");
  M.Height = 0xFFFFFFFFu;                      // (高 − 1) × 行距越过 4 GiB
  M.Pitch = 0xFFFFFFFFu;
  Check(RkgDispCalcDirectFlipMode(&M) == 0, "surface size at or above 4 GiB: rejected");
  Check(RkgDispCalcDirectFlipMode(NULL) == 0, "NULL mode: rejected");
}

// =====================================================================================================================
// DSP-BOOT-TAKE timing：第一个口的完整时序——VP2 的四个时序寄存器 + 实测刷新率 → 信号参数；
// 读回不合理时整组回 CEA-861 1920x1080@60（2200x1125、148.5 MHz、67.5 kHz）
// =====================================================================================================================
// 1080p60 的寄存器原文：HTOTAL 0x0898002C = 2200|44、HACT 0x00C00840 = 192|2112、
// VTOTAL 0x04650005 = 1125|5、VACT 0x00290461 = 41|1121。有效区 = 终点 − 起点 = 1920x1080。
#define D10_HTOTAL 0x0898002Cu
#define D10_HACT   0x00C00840u
#define D10_VTOTAL 0x04650005u
#define D10_VACT   0x00290461u

static int
D10SignalIs (uint32_t Ht, uint32_t Vt, uint32_t Ha, uint32_t Va, uint32_t Vs, uint32_t Hs, uint32_t Pr, uint32_t Il)
{
  return Ht == 2200u && Vt == 1125u && Ha == 1920u && Va == 1080u && Vs == 60u && Hs == 67500u &&
         Pr == 148500000u && Il == 0u;
}

void
TestTiming (void)
{
  uint32_t Ht;
  uint32_t Vt;
  uint32_t Ha;
  uint32_t Va;
  uint32_t Vs;
  uint32_t Hs;
  uint32_t Pr;
  uint32_t Il;
  uint32_t Ok;

  Section("DSP-BOOT-TAKE timing");

  // 实测帧长 → 刷新率：60 Hz 的帧长在 166666 / 166667 之间跳，两次都要算出 60
  Check(RkgDispCalcRefreshHz(166666ull) == 60u, "period 166666 qpc (60 Hz): 60");
  Check(RkgDispCalcRefreshHz(166667ull) == 60u, "period 166667 qpc (60 Hz): 60");
  Check(RkgDispCalcRefreshHz(333333ull) == 30u, "period 333333 qpc (30 Hz): 30");
  Check(RkgDispCalcRefreshHz(20000ull) == 500u, "period 20000 qpc (500 Hz): 500");
  Check(RkgDispCalcRefreshHz(10000ull) == 1000u, "period 10000 qpc (1000 Hz): 1000");
  Check(RkgDispCalcRefreshHz(9999ull) == 1000u, "period 9999 qpc (1000.1 Hz): rounded to 1000");
  Check(RkgDispCalcRefreshHz(0ull) == 0u, "period 0 (not measured): 0");
  Check(RkgDispCalcRefreshHz(1ull) == 0u, "period 1 qpc (10 MHz): 0 (above 1000 Hz)");
  Check(RkgDispCalcRefreshHz(21000000ull) == 0u, "period 2.1 s (0.48 Hz): 0 (below 1 Hz after rounding)");

  // 1080p60 的寄存器读回：整组值对得上，返回 1
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, D10_HACT, D10_VTOTAL, D10_VACT, 0u, 60u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 1u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il),
        "1080p60 readback: 2200x1125 total, 1920x1080 active, 60 Hz, 67500 Hz, 148.5 MHz, progressive");

  // 刷新率没测到（0）：按 60 Hz 算，仍是读回值
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, D10_HACT, D10_VTOTAL, D10_VACT, 0u, 0u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 1u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il),
        "refresh 0 (not measured yet): 60 Hz assumed, same readback values");

  // 实测 59 Hz：像素时钟与行频跟着刷新率走
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, D10_HACT, D10_VTOTAL, D10_VACT, 0u, 59u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 1u && Vs == 59u && Hs == 1125u * 59u && Pr == 2200u * 1125u * 59u,
        "59 Hz: hsync 66375 Hz, pixel 145530000 Hz");

  // 隔行位来自 DSP_CTRL bit7
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, D10_HACT, D10_VTOTAL, D10_VACT, 0x80u, 60u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 1u && Il == 1u, "DSP_CTRL bit7 set: interlaced reported");

  // 出参可为 NULL：只取需要的项，不崩
  Check(RkgDispCalcSignalFromTiming(D10_HTOTAL, D10_HACT, D10_VTOTAL, D10_VACT, 0u, 60u, NULL, NULL, NULL, NULL,
                                    NULL, NULL, NULL, NULL) == 1u,
        "all outputs NULL: still returns 1");

  // 读回不合理：整组回 CEA-861 1920x1080@60（2200x1125、60 Hz、67500 Hz、148.5 MHz），返回 0
  Ok = RkgDispCalcSignalFromTiming(0, 0, 0, 0, 0, 60u, &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 0u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il), "all registers 0: CEA fallback");
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, (2000u << 16) | 1000u, D10_VTOTAL, D10_VACT, 0u, 60u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 0u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il), "active start after active end: CEA fallback");
  Ok = RkgDispCalcSignalFromTiming((1920u << 16) | 44u, (0u << 16) | 1920u, D10_VTOTAL, D10_VACT, 0u, 60u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 0u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il), "total width equals active width (no blanking): CEA fallback");
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, (0u << 16) | 99u, D10_VTOTAL, D10_VACT, 0u, 60u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 0u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il), "active width below 100: CEA fallback");
  Ok = RkgDispCalcSignalFromTiming((101u << 16) | 44u, (0u << 16) | 100u, (101u << 16) | 5u, (0u << 16) | 100u,
                                   0u, 1u, &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 0u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il), "pixel clock below 1 MHz: CEA fallback");
  Ok = RkgDispCalcSignalFromTiming(D10_HTOTAL, D10_HACT, D10_VTOTAL, D10_VACT, 0u, 2000u,
                                   &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  Check(Ok == 0u && D10SignalIs(Ht, Vt, Ha, Va, Vs, Hs, Pr, Il), "refresh above 1000 Hz: CEA fallback");

  // CEA 组单独取：只想要的项写、其它不碰
  Ht = 0xAAAAAAAAu;
  Vs = 0xAAAAAAAAu;
  RkgDispCalcSignalFallback(&Ht, NULL, NULL, NULL, &Vs, NULL, NULL, NULL);
  Check(Ht == 2200u && Vs == 60u, "SignalFallback: 2200 total width, 60 Hz");
  RkgDispCalcSignalFallback(NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
  Check(1, "SignalFallback with all outputs NULL: no fault");
}

// =====================================================================================================================
// DSP-BOOT-BUGC bugscreen：蓝屏源图矩形裁到备好的蓝屏缓冲之内
// =====================================================================================================================
void
TestBlueScreen (void)
{
  uint64_t       LastByte;
  uint32_t       X;
  uint32_t       Y;
  uint32_t       W;
  uint32_t       H;

  Section("DSP-BOOT-BUGC bugscreen");

  // 裁剪：正好放下（1080p 缓冲里的 640x480 图块）
  X = Y = W = H = 0xAAAAAAAAu;
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 100, 200, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 1 &&
        X == 100 && Y == 200 && W == 640 && H == 480, "640x480 at (100,200): copied as is");
  // 右边界：1280 宽从 x = 1000 开始，只剩 920 列
  Check(RkgDispCalcBsClip(1280, 100, 1280 * 4, 1000, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 1 &&
        X == 1000 && Y == 0 && W == 920 && H == 100, "1280 wide at x 1000: clipped to 920 columns");
  // 下边界：100 高从 y = 1000 开始，只剩 80 行
  Check(RkgDispCalcBsClip(100, 100, 100 * 4, 0, 1000, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 1 &&
        X == 0 && Y == 1000 && W == 100 && H == 80, "100 high at y 1000: clipped to 80 rows");
  // 右下同时越界：只剩 20x10
  Check(RkgDispCalcBsClip(100, 100, 100 * 4, 1900, 1070, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 1 &&
        X == 1900 && Y == 1070 && W == 20 && H == 10, "at (1900,1070): clipped to 20x10");
  // 整体在缓冲外：起点等于右边界、下边界、远超边界
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 1920, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 0,
        "x = width: 0");
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 0, 1080, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 0,
        "y = height: 0");
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 0xFFFFFFFFu, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 0,
        "x near UINT_MAX: 0");
  // 零宽高
  Check(RkgDispCalcBsClip(0, 480, 0, 0, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 0, "source width 0: 0");
  Check(RkgDispCalcBsClip(640, 0, 640 * 4, 0, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 0,
        "source height 0: 0");
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 0, 0, 0, 1080, 0, &X, &Y, &W, &H) == 0, "dest width 0: 0");
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 0, 0, 1920, 0, 1920 * 4, &X, &Y, &W, &H) == 0,
        "dest height 0: 0");
  // 行距装不下一行：源、目的各一例
  Check(RkgDispCalcBsClip(640, 480, 640 * 4 - 1, 0, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 0,
        "source stride below width x 4: 0");
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 0, 0, 1920, 1080, 1920 * 4 - 1, &X, &Y, &W, &H) == 0,
        "dest pitch below width x 4: 0");
  // 源比目的宽：裁到目的宽度
  Check(RkgDispCalcBsClip(2000, 100, 2000 * 4, 0, 0, 1920, 1080, 1920 * 4, &X, &Y, &W, &H) == 1 &&
        X == 0 && Y == 0 && W == 1920 && H == 100, "2000 wide over a 1920 buffer: 1920 columns");
  // 出参可为 NULL
  Check(RkgDispCalcBsClip(640, 480, 640 * 4, 0, 0, 1920, 1080, 1920 * 4, NULL, NULL, NULL, NULL) == 1,
        "all outputs NULL: still returns 1");
  // 裁出来的矩形最后一字节仍在缓冲内（1080p、行距 7680）
  RkgDispCalcBsClip(1280, 1200, 1280 * 4, 1000, 1000, 1920, 1080, 1920 * 4, &X, &Y, &W, &H);
  LastByte = (uint64_t)(Y + H - 1) * 1920ull * 4ull + (uint64_t)(X + W) * 4ull;
  Check(X == 1000 && Y == 1000 && W == 920 && H == 80 && LastByte <= 1080ull * 1920ull * 4ull,
        "clipped rect ends inside the buffer (last byte %llu <= %llu)", (unsigned long long)LastByte,
        1080ull * 1920ull * 4ull);
}

// =====================================================================================================================
// DPA-OUT-TGT-BOOT 蓝屏锁存的目的地：主目的地加其余仍在出画面的目标（三个目标全亮时三路）
// =====================================================================================================================
// 输入是每个目标的状态（能不能当主目的地、能不能当其余的一路、喂它的源号）与系统这次指定的目标。目标 0 两种都恒可
// （读回不在块内时由目的地的核对拒绝），目标 1 当主目的地只要求报进拓扑并接上、当其余的一路还要求已点亮，目标 2（DP）
// 要已点亮。板上情形：Linkr 接第一个口、系统一次只对一个 target 调 Enable；两个 HDMI 口用 1920×1080，目标 2 的开发板
// 读数还没有（第一次上板之后补），这里按源号区分，不输入几何。
void
TestBsPick (void)
{
  RKG_DISP_BS_TGT  St[RKG_DISP_TGT_COUNT];
  RKG_DISP_BS_PICK Pick;

  Section("DPA-OUT-TGT-BOOT bugcheck destinations");

  // ---- 只有第一个口：主目的地一路 ----
  St[0].Main = 1u;  St[0].Other = 1u;  St[0].Src = 0u;
  St[1].Main = 0u;  St[1].Other = 0u;  St[1].Src = RKG_DISP_FEED_NONE;
  St[2].Main = 0u;  St[2].Other = 0u;  St[2].Src = RKG_DISP_FEED_NONE;
  Check(RkgDispCalcBsPick(0u, St, &Pick) == 1u && Pick.Count == 1u && Pick.Tgt[0] == 0u && Pick.Src[0] == 0u,
        "only port 0 lit, target 0: one destination (target 0, source 0)");
  Check(RkgDispCalcBsPick(RKG_DISP_POST_ID_UNINITIALIZED, St, &Pick) == 1u && Pick.Count == 1u && Pick.Tgt[0] == 0u,
        "uninitialized target is target 0: one destination");

  // ---- 第一个口加第二个口：目标 1 是主目的地时另一路是第一个口，反之亦然 ----
  St[1].Main = 1u;  St[1].Other = 1u;  St[1].Src = 1u;
  Check(RkgDispCalcBsPick(0u, St, &Pick) == 1u && Pick.Count == 2u && Pick.Tgt[0] == 0u && Pick.Src[0] == 0u &&
        Pick.Tgt[1] == 1u && Pick.Src[1] == 1u,
        "ports 0 and 1 lit, target 0: two destinations, target 1 second");
  Check(RkgDispCalcBsPick(1u, St, &Pick) == 1u && Pick.Count == 2u && Pick.Tgt[0] == 1u && Pick.Src[0] == 1u &&
        Pick.Tgt[1] == 0u && Pick.Src[1] == 0u,
        "ports 0 and 1 lit, target 1: target 1 first, target 0 second");

  // ---- 三个都点亮：三路，其余按目标号升序 ----
  St[2].Main = 1u;  St[2].Other = 1u;  St[2].Src = 2u;
  Check(RkgDispCalcBsPick(0u, St, &Pick) == 1u && Pick.Count == 3u && Pick.Tgt[0] == 0u && Pick.Tgt[1] == 1u &&
        Pick.Tgt[2] == 2u && Pick.Src[0] == 0u && Pick.Src[1] == 1u && Pick.Src[2] == 2u,
        "all three lit, target 0: three destinations in target order");
  Check(RkgDispCalcBsPick(1u, St, &Pick) == 1u && Pick.Count == 3u && Pick.Tgt[0] == 1u && Pick.Tgt[1] == 0u &&
        Pick.Tgt[2] == 2u, "all three lit, target 1: target 1 first, then 0 and 2");
  Check(RkgDispCalcBsPick(2u, St, &Pick) == 1u && Pick.Count == 3u && Pick.Tgt[0] == 2u && Pick.Tgt[1] == 0u &&
        Pick.Tgt[2] == 1u, "all three lit, target 2 (dp): target 2 first, then the two hdmi ports");

  // ---- 只有目标 2 点亮：一路，目标是它自己的源 ----
  St[0].Main = 0u;  St[0].Other = 0u;  St[0].Src = RKG_DISP_FEED_NONE;
  St[1].Main = 0u;  St[1].Other = 0u;  St[1].Src = RKG_DISP_FEED_NONE;
  Check(RkgDispCalcBsPick(2u, St, &Pick) == 1u && Pick.Count == 1u && Pick.Tgt[0] == 2u && Pick.Src[0] == 2u,
        "only the dp target lit, target 2: one destination (target 2, source 2)");

  // ---- 没有路径记录的源按同号源当主目的地；其余目标没有路径时不写 ----
  St[2].Src = RKG_DISP_FEED_NONE;
  Check(RkgDispCalcBsPick(2u, St, &Pick) == 1u && Pick.Count == 1u && Pick.Src[0] == 2u,
        "target 2 without a feed record falls back to source 2");
  St[1].Main = 1u;  St[1].Other = 0u;  St[1].Src = RKG_DISP_FEED_NONE;
  St[0].Main = 1u;  St[0].Other = 1u;  St[0].Src = 0u;
  Check(RkgDispCalcBsPick(0u, St, &Pick) == 1u && Pick.Count == 1u && Pick.Tgt[0] == 0u,
        "a second target without a path is skipped (its allocation may be gone)");
  St[1].Main = 0u;  St[1].Other = 0u;

  // ---- 目标 1 接上但没点亮：主目的地沿用改动前的判据（报进拓扑、接上就接受），它不进"其余的一路" ----
  St[1].Main = 1u;  St[1].Other = 0u;  St[1].Src = 1u;
  Check(RkgDispCalcBsPick(1u, St, &Pick) == 1u && Pick.Count == 2u && Pick.Tgt[0] == 1u && Pick.Tgt[1] == 0u,
        "target 1 connected but not lit: still accepted as the main destination, port 0 is the other path");
  St[1].Main = 0u;  St[1].Other = 0u;

  // ---- 目标没接、没点亮或目标号越界：不接受，调用方回 NOT_SUPPORTED ----
  Check(RkgDispCalcBsPick(1u, St, &Pick) == 0u, "target 1 without a monitor: not accepted");
  St[2].Main = 0u;  St[2].Other = 0u;
  Check(RkgDispCalcBsPick(2u, St, &Pick) == 0u, "target 2 not lit: not accepted");
  Check(RkgDispCalcBsPick(3u, St, &Pick) == 0u, "target 3: not accepted");
  Check(RkgDispCalcBsPick(0u, NULL, &Pick) == 0u, "no target state: not accepted");
  Check(RkgDispCalcBsPick(0u, St, NULL) == 0u, "no output: not accepted");
}

// =====================================================================================================================
// DSP-BOOT-BUGC 蓝屏缓冲：大小、每口的写表与"就绪为 0 走老路径"的判定
// =====================================================================================================================
// 就绪之后所有口扫同一块事先映射在 IOVA 0x01000000 的缓冲：长度取各目标模式的最大 宽 × 4 × 高，页对齐，超过 48 MiB
// 拒绝；每口的窗口宽高取该口模式与锁存值的较小者、行距是锁存宽 × 4。开发板读数：两个 HDMI 口都在 1920×1080p60。
// 开发板实测，第一个口 4K 开机时是 3840×2160、行距 15360。蓝屏缓冲取页或映射失败、
// 或装不下主目标整面时，蓝屏不可用，判定与取值由 RkgDispCalcBsBufSize / RkgDispCalcBsPlan 钉住。
void
TestBsBuffer (void)
{
  RKG_DISP_BS_MODE Modes[3];
  RKG_DISP_BS_PLAN Plan;
  uint32_t         Bytes;
  uint32_t         Pages;

  Section("DSP-BOOT-BUGC blue screen buffer");

  // ---- 缓冲大小：两组期望值 ----
  Modes[0].Width = 1920u;  Modes[0].Height = 1080u;
  Modes[1].Width = 3840u;  Modes[1].Height = 2160u;
  Check(RkgDispCalcBsBufSize(Modes, 2u, &Bytes, &Pages) == 1u && Bytes == 33177600u && Pages == 8100u,
        "1920x1080 and 3840x2160: 33,177,600 bytes, 8,100 pages (the 4K frame decides)");
  Modes[0].Width = 4096u;  Modes[0].Height = 2160u;
  Check(RkgDispCalcBsBufSize(Modes, 1u, &Bytes, &Pages) == 1u && Bytes == 35389440u && Pages == 8640u,
        "4096x2160: 35,389,440 bytes, 8,640 pages");
  // 开发板原文：第一个口 4K 开机 3840×2160、行距 15360（每像素 4 字节、没有行尾填充）
  Modes[0].Width = 3840u;  Modes[0].Height = 2160u;
  Check(RkgDispCalcBsBufSize(Modes, 1u, &Bytes, &Pages) == 1u && Bytes == 33177600u && Pages == 8100u,
        "[board] the first port's 4K boot mode 3840x2160 pitch 15360: 33,177,600 bytes, 8,100 pages");
  // 开发板原文：两个 HDMI 口都在输出 1920×1080p60
  Modes[0].Width = 1920u;  Modes[0].Height = 1080u;
  Check(RkgDispCalcBsBufSize(Modes, 1u, &Bytes, &Pages) == 1u && Bytes == 8294400u && Pages == 2025u,
        "[board] 1920x1080p60 on both hdmi ports: 8,294,400 bytes, 2,025 pages");

  // ---- 48 MiB 的上下两侧：正好 48 MiB 通过，多一行拒绝（*Bytes 写出需要的长度） ----
  Modes[0].Width = 4096u;  Modes[0].Height = 3072u;
  Check(RkgDispCalcBsBufSize(Modes, 1u, &Bytes, &Pages) == 1u && Bytes == 50331648u && Pages == 12288u,
        "4096x3072 is exactly 48 MiB: accepted, 12,288 pages");
  Modes[0].Height = 3073u;
  Bytes = 0u;
  Pages = 0xAAAAAAAAu;
  Check(RkgDispCalcBsBufSize(Modes, 1u, &Bytes, &Pages) == 0u && Bytes == 50348032u && Pages == 0u,
        "4096x3073 is over 48 MiB: rejected, the needed length is still reported and the page count is cleared");

  // ---- 没有可用的模式与宽高为 0 的项 ----
  Bytes = 0xAAAAAAAAu;
  Pages = 0xAAAAAAAAu;
  Check(RkgDispCalcBsBufSize(NULL, 2u, &Bytes, &Pages) == 0u && Bytes == 0u && Pages == 0u,
        "no modes: rejected, outputs cleared");
  Check(RkgDispCalcBsBufSize(Modes, 0u, &Bytes, &Pages) == 0u, "mode count 0: rejected");
  Modes[0].Width = 0u;  Modes[0].Height = 1080u;
  Check(RkgDispCalcBsBufSize(Modes, 1u, &Bytes, &Pages) == 0u, "a zero width: rejected (no usable mode)");
  Modes[0].Width = 1920u;  Modes[0].Height = 1080u;
  Modes[1].Width = 0u;     Modes[1].Height = 0u;
  Check(RkgDispCalcBsBufSize(Modes, 2u, &Bytes, &Pages) == 1u && Bytes == 8294400u,
        "a zero mode next to 1920x1080 is skipped");
  Check(RkgDispCalcBsBufSize(Modes, 1u, NULL, NULL) == 1u, "both outputs NULL: still returns 1");

  // ---- 每口的写表：期望值（主目标 1920×1080、另一口 3840×2160） ----
  Check(RkgDispCalcBsPlan(1920u, 1080u, 3840u, 2160u, &Plan) == 1u && Plan.Width == 1920u && Plan.Height == 1080u &&
        Plan.Pitch == 7680u && Plan.Format == RKG_DISP_FMT_A8R8G8B8 && Plan.Mst == 0x01000000ull,
        "primary 1920x1080 on a 3840x2160 port: 1920x1080 window, pitch 7680, mst 0x01000000, a8r8g8b8");
  Check(RkgDispCalcBsPlan(3840u, 2160u, 1920u, 1080u, &Plan) == 1u && Plan.Width == 1920u && Plan.Height == 1080u &&
        Plan.Pitch == 15360u && Plan.Mst == 0x01000000ull,
        "[board] primary 4K with a 1920x1080 port: the port keeps its own size, pitch 15360 (the latched width x 4)");
  Check(RkgDispCalcBsPlan(3840u, 2160u, 3840u, 2160u, &Plan) == 1u && Plan.Width == 3840u && Plan.Height == 2160u &&
        Plan.Pitch == 15360u,
        "[board] 4K on both: a 3840x2160 window, pitch 15360");
  Check(RkgDispCalcBsPlan(1920u, 1080u, 1920u, 2160u, &Plan) == 1u && Plan.Width == 1920u && Plan.Height == 1080u &&
        Plan.Pitch == 7680u,
        "a taller port is still cut to the latched height");
  Check(RkgDispCalcBsPlan(1920u, 1080u, 8000u, 6000u, &Plan) == 1u && Plan.Width == 1920u && Plan.Height == 1080u,
        "a larger port is cut to the latched width and height");

  // ---- 写表的拒绝：零宽高、行距越过 32 位、空出参 ----
  memset(&Plan, 0xAA, sizeof(Plan));
  Check(RkgDispCalcBsPlan(0u, 1080u, 1920u, 1080u, &Plan) == 0u && Plan.Width == 0u && Plan.Pitch == 0u &&
        Plan.Mst == 0u, "latched width 0: rejected, outputs cleared");
  Check(RkgDispCalcBsPlan(1920u, 0u, 1920u, 1080u, &Plan) == 0u, "latched height 0: rejected");
  Check(RkgDispCalcBsPlan(1920u, 1080u, 0u, 1080u, &Plan) == 0u, "port width 0: rejected");
  Check(RkgDispCalcBsPlan(1920u, 1080u, 1920u, 0u, &Plan) == 0u, "port height 0: rejected");
  Check(RkgDispCalcBsPlan(0x40000000u, 1080u, 1920u, 1080u, &Plan) == 0u,
        "a latched width whose x 4 pitch would pass 32 bits: rejected");
  Check(RkgDispCalcBsPlan(1920u, 1080u, 1920u, 1080u, NULL) == 0u, "no output: rejected");
}

// =====================================================================================================================
// DSP-HDMI-PHY pll：按码率算锁相环参数——21 档的表、算式（50.25、241.7、81、497.76 与 600 MHz 等表外档）、超范围
// =====================================================================================================================
// 金标准按 EDK2 ROPLL_TMDS_CONFIG 原文逐行转抄（edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/
// PhyRockchipSamsungHdptxHdmi.c:662-705，BSD-2-Clause-Patent），只取 12 个字段，码率单位与次序照原文；末行是驱动另加的
// 461.10125 MHz 一档（10 位、像素时钟 368 881 kHz；字符率写 Hz，由 D14_HZ 换成本驱动的码率单位，kHz = Hz / 100，向下取整）。
// 这是第二份转抄（第一份在 driver/dispout_pll.c），逐字段比对抓笔误。
// 结构体直接用 RKG_DISP_PHY_ROPLL，省掉一份同样的字段表；字段次序与寄存器落点由 D11 的写序列核对。
#define D14_HZ(Hz) ((uint32_t)((Hz) / 100ull))
static const RKG_DISP_PHY_ROPLL kPllGolden[] = {
  { 5940000u, 124u, 124u, 1u, 1u, 0u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 3712500u, 155u, 155u, 1u, 1u, 1u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 2970000u, 124u, 124u, 1u, 1u, 1u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 1620000u, 135u, 135u, 1u, 1u, 3u, 0u, 4u, 0u, 3u, 5u, 5u, 16u },
  { 1856250u, 155u, 155u, 1u, 1u, 3u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 1540000u, 193u, 193u, 1u, 1u, 5u, 1u, 193u, 1u, 32u, 2u, 1u, 1u },
  { 1485000u, 123u, 123u, 1u, 1u, 3u, 1u, 4u, 0u, 3u, 5u, 5u, 16u },
  { 1462500u, 122u, 122u, 1u, 1u, 3u, 1u, 244u, 1u, 16u, 2u, 1u, 1u },
  { 1190000u, 149u, 149u, 1u, 1u, 5u, 1u, 149u, 1u, 16u, 2u, 1u, 1u },
  { 1065000u, 89u, 89u, 1u, 1u, 3u, 1u, 89u, 1u, 16u, 1u, 0u, 1u },
  { 1080000u, 135u, 135u, 1u, 1u, 5u, 0u, 9u, 0u, 5u, 0u, 20u, 24u },
  { 855000u, 214u, 214u, 1u, 1u, 11u, 1u, 214u, 1u, 16u, 2u, 1u, 1u },
  { 835000u, 105u, 105u, 1u, 1u, 5u, 1u, 42u, 1u, 16u, 1u, 0u, 1u },
  { 928125u, 155u, 155u, 1u, 1u, 7u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 742500u, 124u, 124u, 1u, 1u, 7u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 650000u, 162u, 162u, 1u, 1u, 11u, 1u, 54u, 0u, 16u, 4u, 1u, 1u },
  { 337500u, 112u, 112u, 1u, 1u, 15u, 1u, 2u, 0u, 1u, 5u, 1u, 1u },
  { 400000u, 100u, 100u, 1u, 1u, 11u, 0u, 9u, 0u, 5u, 0u, 20u, 24u },
  { 270000u, 90u, 90u, 1u, 1u, 15u, 0u, 9u, 0u, 5u, 0u, 20u, 24u },
  { 251750u, 84u, 84u, 1u, 1u, 15u, 1u, 168u, 1u, 16u, 4u, 1u, 1u },
  { D14_HZ(461101250ull), 97u, 97u, 1u, 1u, 0u, 1u, 71u, 1u, 53u, 2u, 6u, 35u },
};

// 两项的 13 个字段逐项相等。
static int
PllEq (const RKG_DISP_PHY_ROPLL *A, const RKG_DISP_PHY_ROPLL *B)
{
  return A->BitRateKhz == B->BitRateKhz && A->Mdiv == B->Mdiv && A->MdivAfc == B->MdivAfc &&
         A->Pdiv == B->Pdiv && A->Refdiv == B->Refdiv && A->Sdiv == B->Sdiv && A->SdmEn == B->SdmEn &&
         A->SdmDeno == B->SdmDeno && A->SdmNumSign == B->SdmNumSign && A->SdmNum == B->SdmNum &&
         A->SdcN == B->SdcN && A->SdcNum == B->SdcNum && A->SdcDeno == B->SdcDeno;
}

void
TestPll (void)
{
  const RKG_DISP_PHY_ROPLL *Table;
  RKG_DISP_PHY_ROPLL        C;
  RKG_DISP_PHY_ROPLL        E;
  uint32_t                  Count = 0;
  uint32_t                  I;
  int                       Distinct = 1;
  int                       InRange = 1;

  Section("DSP-HDMI-PHY pll");

  // ---- 表：21 档，逐字段与金标准一致，按码率互不相同且都不超过 600 MHz 的码率 -------------------------------------
  Table = RkgDispHdptxRopllTable(&Count);
  Check(Table != NULL && Count == RKG_DISP_PHY_ROPLL_TABLE_COUNT && Count == 21u &&
        sizeof(kPllGolden) / sizeof(kPllGolden[0]) == Count,
        "table: %u entries, header macro %u, golden %u", Count, RKG_DISP_PHY_ROPLL_TABLE_COUNT,
        (unsigned)(sizeof(kPllGolden) / sizeof(kPllGolden[0])));
  for (I = 0; I < Count; I++) {
    Check(PllEq(&Table[I], &kPllGolden[I]), "table row %u (%u khz) matches the golden", I,
          Table[I].BitRateKhz);
  }
  // 每一档按码率查表都命中自己（含 EDK2 之外另加的 4 611 012 一档）
  for (I = 0; I < Count; I++) {
    Check(RkgDispHdptxRopllFromBitRate(kPllGolden[I].BitRateKhz, &C) == 1u && PllEq(&C, &kPllGolden[I]),
          "bit rate %u khz: the table row, not the calc", kPllGolden[I].BitRateKhz);
  }
  // 50.25 MHz（码率 502 500 kHz）不在表里，由算式求：低速一侧从 1 往上，后分频 8，VCO 2.01 GHz，Mdiv 84，
  //   SDC 取 264 000，SDM (2016000-2010000)/16500 = 4/11，SDC (2112000-2016000)/264000 = 4/11；与厂商给的这一档逐字段相同。
  E.BitRateKhz = 502500u; E.Mdiv = 84u; E.MdivAfc = 84u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 7u; E.SdmEn = 1u;
  E.SdmDeno = 11u; E.SdmNumSign = 1u; E.SdmNum = 4u; E.SdcN = 5u; E.SdcNum = 4u; E.SdcDeno = 11u;
  Check(RkgDispHdptxRopllFromBitRate(502500u, &C) == 1u && PllEq(&C, &E),
        "50.25 mhz (502500 khz): calc gives mdiv %u sdiv %u sdm %u/%u sdc %u/%u, the vendor values", C.Mdiv, C.Sdiv,
        C.SdmNum, C.SdmDeno, C.SdcNum, C.SdcDeno);
  // 461.10125 MHz 是 10 位、像素时钟 368 881 kHz 的字符率：线路码率的算法向下取整后正好命中这一档
  Check(RkgDispCalcWirePhyRateKhz(368881u, 10u, RKG_DISP_WIRE_RGB) == 4611012u,
        "rgb 10-bit 368881 khz: phy rate 4611012 khz, the 461.10125 mhz row");
  for (I = 0; I < Count; I++) {
    uint32_t J;

    if (Table[I].BitRateKhz > RKG_DISP_PHY_TMDS_MAX_KHZ) {
      InRange = 0;
    }
    for (J = I + 1u; J < Count; J++) {
      if (Table[I].BitRateKhz == Table[J].BitRateKhz) {
        Distinct = 0;
      }
    }
  }
  // 上限是码率 6 000 000 kHz（像素 600 MHz），这一条按上限判。
  Check(InRange == 1 && Distinct == 1, "every row is <= 600 mhz worth of bit rate and unique");
  Check(RKG_DISP_PHY_TMDS_MAX_KHZ == 6000000u && RKG_DISP_PHY_PIXEL_MAX_KHZ == 600000u,
        "cap macros: pixel 600000 khz, bit rate 6000000 khz (s13-111 raised them from 297000)");
  Check(RkgDispHdptxRopllTable(NULL) != NULL, "table count out param NULL: table still returned");

  // ---- 表档：1080p60 走表项，与头里的命名常量逐字段相同 ---------------------------------------------------------
  E = RkgDispHdptxRopll1080p60;
  Check(RkgDispHdptxRopllFromPixelClock(148500u, &C) == 1u && PllEq(&C, &E),
        "148.5 mhz: table entry, mdiv 123 sdiv 3 sdm_en 1 sdc_deno 16");
  // 算式对同一码率给的是另一组值（mdiv 124、小数 1/4）：查表优先，所以上一条才是这样。下面整项重写 13 个字段。
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 1485000u; E.Mdiv = 124u; E.MdivAfc = 124u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 3u;
  E.SdmEn = 1u; E.SdmDeno = 4u; E.SdmNumSign = 1u; E.SdmNum = 1u; E.SdcN = 5u; E.SdcNum = 1u; E.SdcDeno = 4u;
  Check(RkgDispHdptxRopllCalc(1485000u, &C) == 1u && PllEq(&C, &E),
        "1485000 khz by the calc: mdiv 124, fractional 1/4 (differs from the table row)");

  // ---- 计算档 1：2560x1440@60 的 241.7 MHz，不在表里 ------------------------------------------------------------
  E.BitRateKhz = 2417000u; E.Mdiv = 101u; E.MdivAfc = 101u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 1u;
  E.SdmEn = 1u; E.SdmDeno = 39u; E.SdmNumSign = 1u; E.SdmNum = 14u; E.SdcN = 5u; E.SdcNum = 3u; E.SdcDeno = 13u;
  Check(RkgDispHdptxRopllFromPixelClock(241700u, &C) == 1u && PllEq(&C, &E),
        "241.7 mhz: calc, mdiv 101 sdiv 1 sdm 14/39 sdc 3/13");

  // ---- 计算档 2：1600x1200@30 的 81 MHz，不在表里 ---------------------------------------------------------------
  // 字符率不低于 74.25 MHz，后分频从 16 往下找：16～10 的 VCO 都高于 4 GHz，8 时 3.24 GHz = 24 MHz × 135，整数倍，SDM 关。
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 810000u; E.Mdiv = 135u; E.MdivAfc = 135u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 7u; E.SdmEn = 0u;
  Check(RkgDispHdptxRopllFromPixelClock(81000u, &C) == 1u && PllEq(&C, &E),
        "81 mhz: calc from 16 down, mdiv 135 sdiv 7 (vco 3.24 ghz, integer, sdm off)");

  // ---- 算式：整数倍时 SDM 关掉，Sdm/Sdc 的五个字段是 0（表项里留着 EDK2 的数值，算式不抄） -----------------------
  Check(RkgDispHdptxRopllCalc(1620000u, &C) == 1u && C.Mdiv == 135u && C.Sdiv == 3u && C.SdmEn == 0u &&
        C.SdmDeno == 0u && C.SdmNumSign == 0u && C.SdmNum == 0u && C.SdcN == 0u && C.SdcNum == 0u &&
        C.SdcDeno == 0u, "1620000 khz by the calc: integer vco, sdm off and the five fields 0");

  // ---- 边界与超范围 -----------------------------------------------------------------------------------------------
  // 上限是像素 600 MHz："297.001 MHz 被拒""594 MHz 被拒"两条期望按上限判，
  // 原因写在每条用例的注释里；表里高于 297 MHz 的两档（3 712 500、5 940 000 kHz）可用。
  Check(RkgDispHdptxRopllFromPixelClock(297000u, &C) == 1u && PllEq(&C, &kPllGolden[2]),
        "297 mhz: the table row 2970000 khz (row 2 in the edk2 order)");
  E = kPllGolden[2];
  Check(C.BitRateKhz == 2970000u && RkgDispHdptxRopllFromBitRate(E.BitRateKhz, &C) == 1u && PllEq(&C, &E),
        "bit rate 2970000 khz: the same table row");
  // 表档 1（600 MHz 上限下可用）：4K60 的 594 MHz 命中 5 940 000 kHz 那行，sdiv 0（VCO 5.94 GHz）
  Check(RkgDispHdptxRopllFromPixelClock(594000u, &C) == 1u && PllEq(&C, &kPllGolden[0]),
        "594 mhz: table row 5940000 khz (mdiv 124 sdiv 0), the 4k60 rate (was refused below the old 297 mhz cap)");
  // 表档 2：4K30 的 10 位与 1080p120 的 10 位都要 371.25 MHz，命中 3 712 500 kHz 那行
  Check(RkgDispHdptxRopllFromPixelClock(371250u, &C) == 1u && PllEq(&C, &kPllGolden[1]),
        "371.25 mhz: table row 3712500 khz (mdiv 155 sdiv 1)");
  // 表外档（600 MHz 上限下可用）：Pixio 的 2560x1440@120 的 497.76 MHz。期望值按 Linux 算式另算一遍：
  //   Fout 2 488 800、Sdiv 1、Fvco 2 488 800、Mdiv = ceil(2488800/24000) = 104、24000*104 = 2 496 000 不等于 Fvco；
  //   SDC 取第一个 Sdc*8 > 2 496 000 的 336 000；SDM 逼近 (2496000-2488800)/21000 = 7200/21000 = 12/35；
  //   SDC 逼近 (336000*8-2496000)/336000 = 192000/336000 = 4/7。
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 4977600u; E.Mdiv = 104u; E.MdivAfc = 104u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 0u;
  E.SdmEn = 1u; E.SdmDeno = 35u; E.SdmNumSign = 1u; E.SdmNum = 12u; E.SdcN = 5u; E.SdcNum = 4u; E.SdcDeno = 7u;
  Check(RkgDispHdptxRopllFromPixelClock(497760u, &C) == 1u && PllEq(&C, &E),
        "497.76 mhz: not a table row, calc, mdiv 104 sdiv 0 sdm 12/35 sdc 4/7");
  // 上限档：像素 600 MHz（码率 6 000 000 kHz）在表里没有，算式给出整数 VCO 3 GHz，所以 SDM 与 SDC 五个字段是 0
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 6000000u; E.Mdiv = 125u; E.MdivAfc = 125u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 0u; E.SdmEn = 0u;
  Check(RkgDispHdptxRopllFromPixelClock(600000u, &C) == 1u && PllEq(&C, &E),
        "600 mhz: the cap itself, calc with an integer vco (mdiv 125, sdm and sdc fields 0)");
  // 高于上限：HDMI 2.1 FRL 的码率，本项目不实施，回 0 且出参清零
  Check(RkgDispHdptxRopllFromPixelClock(600001u, &C) == 0u && C.Mdiv == 0u && C.BitRateKhz == 0u &&
        C.SdmEn == 0u, "600.001 mhz: 0 (above the 600 mhz cap, hdmi 2.1 frl is not implemented), out cleared");
  // 297.001 mhz 落在表外（表里没有这一档），低于 600 MHz 上限，走算式。
  // 期望值按 Linux 算式独立复算（结果与表里四档自洽）：Fout 1 485 005、Sdiv 2、
  // Fvco 2 970 010、Mdiv = ceil(2970010/24000) = 124（24000*124 = 2 976 000 ≠ Fvco，走小数）；SDC 通路取第一个
  // Sdc*8 > 2 976 000 的 384 000；SDM 逼近 (2976000-2970010)/(384000/16) = 5990/24000 ≈ 1/4，SDC 逼近
  // (384000*8-2976000)/384000 = 96000/384000 = 1/4。
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 2970010u; E.Mdiv = 124u; E.MdivAfc = 124u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 1u;
  E.SdmEn = 1u; E.SdmDeno = 4u; E.SdmNumSign = 1u; E.SdmNum = 1u; E.SdcN = 5u; E.SdcNum = 1u; E.SdcDeno = 4u;
  Check(RkgDispHdptxRopllFromPixelClock(297001u, &C) == 1u && PllEq(&C, &E),
        "297.001 mhz: 1 now (the cap moved to 600 mhz), table missed so the calc gives mdiv 124 sdiv 1 sdm 1/4 sdc 1/4");
  Check(RkgDispHdptxRopllFromPixelClock(0u, &C) == 0u && C.Mdiv == 0u, "0 mhz: 0, out cleared");
  Check(RkgDispHdptxRopllFromPixelClock(1000u, &C) == 0u,
        "1 mhz: 0 (no sdiv reaches the 2 ghz vco floor)");
  // 码率 2 970 001 kHz 与上一条同一个原因，落在表外，走算式；另有一条超过 6 000 000 kHz 上限的拒绝。
  // 期望值同样按 Linux 算式独立复算：Fout 1 485 000、Sdiv 2、Fvco 2 970 000、Mdiv 124；
  // SDM (2976000-2970000)/24000 = 6000/24000 = 1/4，SDC 与上一条同（Sdc 384 000、96000/384000 = 1/4）。
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 2970001u; E.Mdiv = 124u; E.MdivAfc = 124u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 1u;
  E.SdmEn = 1u; E.SdmDeno = 4u; E.SdmNumSign = 1u; E.SdmNum = 1u; E.SdcN = 5u; E.SdcNum = 1u; E.SdcDeno = 4u;
  Check(RkgDispHdptxRopllFromBitRate(2970001u, &C) == 1u && PllEq(&C, &E),
        "bit rate 2970001 khz: 1 now (below the 6000000 khz cap), calc mdiv 124 sdiv 1 sdm 1/4 sdc 1/4");
  Check(RkgDispHdptxRopllFromBitRate(6000001u, &C) == 0u && C.Mdiv == 0u, "bit rate 6000001 khz: 0");
  Check(RkgDispHdptxRopllFromPixelClock(250000u, &C) == 1u && C.BitRateKhz == 2500000u && C.Mdiv == 105u,
        "250 mhz: not in the table, the calc gives mdiv 105");
  // ---- 后分频的方向与奇数规则（Linux rk_hdptx_phy_clk_pll_calc）：期望值按原文的算法另行复算 ---------------------
  // 88.75 MHz：不低于 74.25 MHz，从 16 往下，16～10 的 VCO 高于 4 GHz，8 时 3.55 GHz（EDK2 的从 1 往上会取 6、2.66 GHz）
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 887500u; E.Mdiv = 148u; E.MdivAfc = 148u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 7u;
  E.SdmEn = 1u; E.SdmDeno = 57u; E.SdmNumSign = 1u; E.SdmNum = 4u; E.SdcN = 5u; E.SdcNum = 4u; E.SdcDeno = 19u;
  Check(RkgDispHdptxRopllFromPixelClock(88750u, &C) == 1u && PllEq(&C, &E),
        "88.75 mhz: calc from 16 down, sdiv 7 (divider 8, vco 3.55 ghz) mdiv 148 sdm 4/57 sdc 4/19");
  // 79 MHz（74.25～80 MHz 之间的表外码率）：从 16 往下，12 的 VCO 4.74 GHz 超限，10 时 3.95 GHz，取 10
  memset(&E, 0, sizeof(E));
  E.BitRateKhz = 790000u; E.Mdiv = 165u; E.MdivAfc = 165u; E.Pdiv = 1u; E.Refdiv = 1u; E.Sdiv = 9u;
  E.SdmEn = 1u; E.SdmDeno = 63u; E.SdmNumSign = 1u; E.SdmNum = 20u; E.SdcN = 5u; E.SdcNum = 1u; E.SdcDeno = 7u;
  Check(RkgDispHdptxRopllFromPixelClock(79000u, &C) == 1u && PllEq(&C, &E),
        "79 mhz: calc takes divider 10 (sdiv 9, vco 3.95 ghz) mdiv 165 sdm 20/63 sdc 1/7");
  // 74.25 MHz 本身是表项；按算式算时它属高速一侧（不低于 74.25 MHz），从 16 往下取 10
  Check(RkgDispHdptxRopllCalc(742500u, &C) == 1u && C.Sdiv == 9u && C.Mdiv == 155u,
        "742500 khz by the calc: the high-rate side (not below 74.25 mhz), divider 10, mdiv %u sdiv %u", C.Mdiv, C.Sdiv);
  // 74.249 MHz 属低速一侧：从 1 往上，第一个 VCO 不低于 2 GHz 的偶数是 6（2.227 GHz）
  Check(RkgDispHdptxRopllCalc(742490u, &C) == 1u && C.Sdiv == 5u,
        "742490 khz by the calc: the low-rate side, divider 6 (sdiv %u)", C.Sdiv);

  // 出参为空：三个入口都回 0，不写内存
  Check(RkgDispHdptxRopllFromPixelClock(148500u, NULL) == 0u && RkgDispHdptxRopllFromBitRate(1485000u, NULL) == 0u &&
        RkgDispHdptxRopllCalc(1485000u, NULL) == 0u, "NULL out: 0 from all three entry points");
}

// =====================================================================================================================
// DSP-HDMI-VP vp timing：视频端口时序——按模式算四个时序寄存器 + pre_scan、bg_dly 与同步极性
// =====================================================================================================================
// 两个金标准模式按 CTA-861 抄（与 driver\dispout_edid.c 的 VIC 表同源，这里是第二份转抄）：1080p60 = VIC 16、
// 720p60 = VIC 4。1080p60 的四个寄存器还要逐字等于旧 HDMI 显示驱动写死的那组常量：
// 这一条是"时序改由模式算、画面不变"的判据。
RKG_DISP_EDID_MODE
VpMode (uint32_t ClockKhz, uint16_t Hd, uint16_t Hss, uint16_t Hse, uint16_t Ht, uint16_t Vd, uint16_t Vss,
        uint16_t Vse, uint16_t Vt, uint8_t Hpos, uint8_t Vpos, uint32_t Vic)
{
  RKG_DISP_EDID_MODE M;

  memset(&M, 0, sizeof(M));
  M.ClockKhz = ClockKhz;
  M.HDisplay = Hd;
  M.HSyncStart = Hss;
  M.HSyncEnd = Hse;
  M.HTotal = Ht;
  M.VDisplay = Vd;
  M.VSyncStart = Vss;
  M.VSyncEnd = Vse;
  M.VTotal = Vt;
  M.HSyncPositive = Hpos;
  M.VSyncPositive = Vpos;
  M.Vic = (uint8_t)Vic;
  return M;
}

void
TestVpTiming (void)
{
  RKG_DISP_BASE_WRITE W[5];
  RKG_DISP_BASE_WRITE Keep[5];
  RKG_DISP_EDID_MODE  M;
  uint32_t            BgDly;
  uint32_t            Pol;
  uint32_t            i;
  int                 Same;

  Section("DSP-HDMI-VP vp timing");

  // ---- 视频端口一层的按端口常量：两个口的 dclk 源都切到本口 PHY 的像素时钟 ----
  {
    RKG_DISP_VP_PORT_PARAM P0;
    RKG_DISP_VP_PORT_PARAM P1;

    memset(&P0, 0, sizeof(P0));
    memset(&P1, 0, sizeof(P1));
    Check(RkgDispCalcVpPortParam(RKG_DISP_PORT0, &P0) == 1u && P0.CruOff == 0x4C0u && P0.CruMask == 0x1800u &&
          P0.CruShift == 11u && P0.CruVal == 0x0800u && P0.PreScanMaxDly == 52u,
          "port 0 (vp2): cru 0x4c0 [12:11] = 1 (clk_hdmiphy_pixel0), pre_scan_max_dly 52");
    Check(RkgDispCalcVpPortParam(RKG_DISP_PORT1, &P1) == 1u && P1.CruOff == 0x4C0u && P1.CruMask == 0x0600u &&
          P1.CruShift == 9u && P1.CruVal == 0x0400u && P1.PreScanMaxDly == 54u,
          "port 1 (vp1): cru 0x4c0 [10:9] = 2 (clk_hdmiphy_pixel1) unchanged, pre_scan_max_dly 54");
  }

  // ---- 1080p60：四个时序寄存器与旧常量逐字相同，pre_scan 也是旧常量 -----------------------------------------------
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  memset(W, 0, sizeof(W));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, &BgDly, &Pol) == 5u,
        "1080p60: 5 writes (4 timing + pre_scan)");
  Check(W[0].Val == 0x0898002Cu && W[1].Val == 0x00C00840u && W[2].Val == 0x04650005u && W[3].Val == 0x00290461u,
        "1080p60: 0x0898002c / 0x00c00840 / 0x04650005 / 0x00290461 = the old constants");
  Check(BgDly == 46u && Pol == 0u, "1080p60: bg_dly 46, polarity 0 (+/+ inverted)");
  Check(W[4].Val == 0x03ED002Cu, "1080p60: pre_scan_htiming 0x03ed002c (bg_dly 46 + 1920/2 - 1, hsync 44)");
  // 偏移按 VP 号：端口 1 = VP1（0xD00 起）、端口 0 = VP2（0xE00 起）
  Check(W[0].Off == 0xD48u && W[1].Off == 0xD4Cu && W[2].Off == 0xD50u && W[3].Off == 0xD54u && W[4].Off == 0xD30u,
        "port 1 (vp1): offsets 0xd48 / 0xd4c / 0xd50 / 0xd54 and pre_scan 0xd30");
  Check(W[0].Off < W[1].Off && W[1].Off < W[2].Off && W[2].Off < W[3].Off && W[4].Off < W[0].Off,
        "timing registers ascending by offset, pre_scan last");
  Same = 1;
  for (i = 0; i < 5u; i++) {
    if ((W[i].Off & 3u) != 0u || W[i].Off >= RKG_DISP_VOP2_LEN) {
      Same = 0;
    }
  }
  Check(Same == 1, "every offset is word aligned and inside the vop2 window");

  // 同一个模式换个口：时序值一样，偏移整体 +0x100；pre_scan_max_dly 按 VP2 取 52（VP1 是 54），背景延迟少 2，
  // pre-scan 的高 16 位跟着少 2 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3048、3078]。
  memset(Keep, 0, sizeof(Keep));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT0, &M, 8u, Keep, 5u, &BgDly, &Pol) == 5u &&
        Keep[0].Off == 0xE48u && Keep[4].Off == 0xE30u && Keep[0].Val == W[0].Val &&
        BgDly == 44u && Keep[4].Val == W[4].Val - 0x00020000u,
        "port 0 (vp2): same timing values, offsets 0xe48 / 0xe30, bg_dly 52 - 8 = 44, pre-scan 2 lower");
  // 第一个口固件的读回：port mux 7 时 bg_ovl_dly 为 0，bg_dly = 52，BG_MIX_CTRL [31:24] = 0x34（板上 0x6E8 =
  // 0x34000000，docs/external/vop2-hdmi/README.md）。
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT0, &M, RkgDispCalcBgOvlDly(7u, RKG_DISP_VOP2_NR_MIXERS), NULL, 0u, &BgDly,
                            NULL) == 5u &&
        BgDly == 52u && ((BgDly & 0xFFu) << 24) == 0x34000000u,
        "port 0 with port mux 7: bg_dly 52, bg_mix_ctrl 0x6e8 [31:24] = 0x34000000 as read back on the board");

  // ---- 720p60：1280x720，行 1650/40、有效 260..1540；场 750/5、有效 25..745 --------------------------------------
  M = VpMode(74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 4u);
  memset(W, 0, sizeof(W));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, &BgDly, &Pol) == 5u,
        "720p60: 5 writes");
  Check(W[0].Val == 0x06720028u && W[1].Val == 0x01040604u && W[2].Val == 0x02EE0005u && W[3].Val == 0x001902E9u,
        "720p60: 0x06720028 / 0x01040604 / 0x02ee0005 / 0x001902e9");
  Check(W[4].Val == 0x02AD0028u && BgDly == 46u && Pol == 0u,
        "720p60: pre_scan_htiming 0x02ad0028 (bg_dly 46 + 1280/2 - 1, hsync 40)");

  // ---- 极性：负极性置位（bit7 行、bit8 场），+/-、-/+、-/- 三种 -----------------------------------------------------
  M = VpMode(74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 0u, 1u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, NULL, 0u, NULL, &Pol) == 5u && Pol == 0x0080u,
        "-/+ : polarity 0x0080 (h neg)");
  M = VpMode(74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 1u, 0u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, NULL, 0u, NULL, &Pol) == 5u && Pol == 0x0100u,
        "+/- : polarity 0x0100 (v neg)");
  M = VpMode(74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 0u, 0u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, NULL, 0u, NULL, &Pol) == 5u && Pol == 0x0180u,
        "-/- : polarity 0x0180 (both neg)");

  // ---- 背景延迟与 pre-scan ----------------
  Check(RkgDispCalcBgOvlDly(3u, 7u) == 8u && RkgDispCalcBgOvlDly(0u, 7u) == 14u && RkgDispCalcBgOvlDly(7u, 7u) == 0u &&
        RkgDispCalcBgOvlDly(9u, 7u) == 0u,
        "bg_ovl_dly: (7-mux)<<1, mux 3 -> 8, mux 0 -> 14, mux 7 and out of range -> 0 (no underflow)");
  Check(RkgDispCalcBgDly(54u, 8u) == 46u && RkgDispCalcBgDly(54u, 54u) == 0u && RkgDispCalcBgDly(54u, 60u) == 0u &&
        RkgDispCalcBgDly(0u, 0u) == 0u, "bg_dly: 54-8 = 46, >= max or 0 -> 0");
  // 厂商 vop2_setup_dly_for_vp：hdisplay 先 roundup 到 2，RK3588 上 hsync_len 小于 8 时按 8
  // [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14678-14688]。
  Check(RkgDispCalcPreScanHtiming(46u, 1365u, 44u) == ((46u + 683u - 1u) << 16 | 44u) &&
        RkgDispCalcPreScanHtiming(46u, 1920u, 4u) == 0x03ED0008u && RkgDispCalcPreScanHtiming(46u, 1920u, 8u) == 0x03ED0008u,
        "pre-scan: odd hdisplay 1365 rounds up to 1366 (683 - 1), hsync_len 4 is raised to 8");
  Check(RkgDispCalcPreScanHtiming(46u, 1920u, 44u) == 0x03ED002Cu &&
        RkgDispCalcPreScanHtiming(0u, 1920u, 44u) == 0x03BF002Cu,
        "pre_scan_htiming: 46+960-1 = 1005, 0+960-1 = 959");

  // ---- 拒绝：空模式、端口越界、缓冲不够、时序矛盾 ------------------------------------------------------------------
  memset(W, 0xEE, sizeof(W));
  memcpy(Keep, W, sizeof(W));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, NULL, 8u, W, 5u, &BgDly, &Pol) == 0u && BgDly == 0u && Pol == 0u,
        "NULL mode: 0, outs cleared");
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT_COUNT, &M, 8u, W, 5u, &BgDly, &Pol) == 0u, "port 2: 0");
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 4u, &BgDly, &Pol) == 0u,
        "buffer of 4: 0 (a half written timing group is worse than none)");
  Check(memcmp(W, Keep, sizeof(W)) == 0, "rejected calls leave the write table untouched");

  // 几何为 0、同步宽度为 0、同步越过总数、前肩为 0（HSyncStart == HDisplay）四种
  M = VpMode(74250u, 0u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 0u, "hdisplay 0: 0");
  M = VpMode(74250u, 1280u, 1390u, 1390u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 0u, "hsync width 0: 0");
  M = VpMode(74250u, 1280u, 1390u, 1430u, 1390u, 720u, 725u, 730u, 750u, 1u, 1u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 0u, "htotal <= hsync_start: 0");
  M = VpMode(74250u, 1280u, 1280u, 1320u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 0u, "front porch 0: 0");

  // 出参可空：只取笔数（写寄存器时用整表，只要笔数时不必给缓冲）
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  BgDly = 0xFFFFFFFFu;
  Pol = 0xFFFFFFFFu;
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, NULL, 0u, &BgDly, &Pol) == 5u && BgDly == 46u && Pol == 0u,
        "NULL write table: still 5 writes worth of values, bg_dly and polarity filled");
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 5u,
        "NULL bg_dly and polarity outs: still 5 writes");
}

// =====================================================================================================================
// DSP-TOP-ROT rotation：路径旋转的角度换算、桌面尺寸与源宽高核对
// =====================================================================================================================

void
TestRotation (void)
{
  uint32_t Deg;
  uint32_t W;
  uint32_t H;
  uint32_t i;
  int      Bad;

  Section("DSP-TOP-ROT rotation");

  // ---- 路径旋转值 → 角度（值与 D3DKMDT_VIDPN_PRESENT_PATH_ROTATION 相同） -------------------------------------------
  Deg = 0xFFFFFFFFu;
  Check(RkgDispCalcPathRotation(1u, &Deg) == 1u && Deg == 0u, "identity (1): accepted, 0 degrees");
  Deg = 0xFFFFFFFFu;
  Check(RkgDispCalcPathRotation(2u, &Deg) == 1u && Deg == 90u, "rotate 90 (2): accepted, 90 degrees");
  Deg = 0xFFFFFFFFu;
  Check(RkgDispCalcPathRotation(3u, &Deg) == 1u && Deg == 180u, "rotate 180 (3): accepted, 180 degrees");
  Deg = 0xFFFFFFFFu;
  Check(RkgDispCalcPathRotation(4u, &Deg) == 1u && Deg == 270u, "rotate 270 (4): accepted, 270 degrees");
  Deg = 0xFFFFFFFFu;
  Check(RkgDispCalcPathRotation(255u, &Deg) == 1u && Deg == 0u, "not specified (255): accepted as identity");
  Deg = 0xFFFFFFFFu;
  Check(RkgDispCalcPathRotation(0u, &Deg) == 1u && Deg == 0u, "uninitialized (0): accepted as identity");

  // 254 与 255 是 SDK 的 UNPINNED/NOTSPECIFIED：都是"还没定"，按 0 度接受。8.1 Update 的
  // 12 个偏移组合本驱动不报，也不接受。
  Deg = 0x12345678u;
  Check(RkgDispCalcPathRotation(254u, &Deg) == 1u && Deg == 0u, "unpinned (254): accepted as identity");
  Bad = 0;
  for (i = 5u; i <= 16u; i++) {
    Deg = 0x12345678u;
    if (RkgDispCalcPathRotation(i, &Deg) != 0u || Deg != 0u) {
      Bad = 1;
    }
  }
  Check(Bad == 0, "offset combinations (5..16): all rejected, degrees cleared");
  Check(RkgDispCalcPathRotation(18u, NULL) == 0u && RkgDispCalcPathRotation(19u, NULL) == 0u &&
        RkgDispCalcPathRotation(4u, NULL) == 1u,
        "unknown values 18 and 19 rejected, 270 accepted with a NULL out pointer");

  // ---- 桌面尺寸：按角度对换宽高（主表面不用这份值） -------------------------------------------------------------------
  Check(RkgDispCalcRotateSize(1920u, 1080u, 0u, &W, &H) == 1u && W == 1920u && H == 1080u,
        "0 degrees: 1920x1080 unchanged");
  Check(RkgDispCalcRotateSize(1920u, 1080u, 90u, &W, &H) == 1u && W == 1080u && H == 1920u,
        "90 degrees: 1920x1080 -> 1080x1920");
  Check(RkgDispCalcRotateSize(1920u, 1080u, 180u, &W, &H) == 1u && W == 1920u && H == 1080u,
        "180 degrees: 1920x1080 unchanged");
  Check(RkgDispCalcRotateSize(1920u, 1080u, 270u, &W, &H) == 1u && W == 1080u && H == 1920u,
        "270 degrees: 1920x1080 -> 1080x1920");
  W = 0xFFFFFFFFu;
  H = 0xFFFFFFFFu;
  Check(RkgDispCalcRotateSize(1920u, 1080u, 45u, &W, &H) == 0u && W == 0xFFFFFFFFu && H == 0xFFFFFFFFu,
        "45 degrees: 0, outputs untouched");
  Check(RkgDispCalcRotateSize(1920u, 1080u, 90u, NULL, NULL) == 1u, "NULL outputs: still accepted");

  // ---- 源宽高与目标有效区核对：四种旋转都要求同尺寸 ------------------------------------------------
  // 系统的规则：只报 Offset0 的驱动 pin 不到带偏移的旋转值，路径内容是"系统转好的"，共享主表面用目标方向的
  // 宽高 [网页: support-rotation 文档的 non-rotated surface dimensions；反汇编: DMMVIDPNPRESENTPATH::
  // DoSourceTargetResolutionsMatch 只在偏移档是 90/270 时对换]。输入取板上的真实一组：
  // 目标 1920x1080、路径旋转 2/4。
  Check(RkgDispCalcRotationCheck(1u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "identity: 1920x1080 source matches 1920x1080 target");
  Check(RkgDispCalcRotationCheck(3u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "180: same size passes (the surface is not transposed)");
  Check(RkgDispCalcRotationCheck(2u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "90: 1920x1080 source matches 1920x1080 target (board input, surface is not transposed)");
  Check(RkgDispCalcRotationCheck(4u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "270: 1920x1080 source matches 1920x1080 target (board input)");

  // 反例：90/270 上给对换过的竖排源模式——系统在 VidPn 这一步摘掉路径。
  Check(RkgDispCalcRotationCheck(2u, 1080u, 1920u, 1920u, 1080u) == RKG_DISP_ROT_REJ_SIZE,
        "90: transposed 1080x1920 source rejected (the S11-103 board failure)");
  Check(RkgDispCalcRotationCheck(4u, 1080u, 1920u, 1920u, 1080u) == RKG_DISP_ROT_REJ_SIZE,
        "270: transposed 1080x1920 source rejected");
  Check(RkgDispCalcRotationCheck(3u, 1080u, 1920u, 1920u, 1080u) == RKG_DISP_ROT_REJ_SIZE,
        "180: transposed source rejected");
  Check(RkgDispCalcRotationCheck(1u, 1080u, 1920u, 1920u, 1080u) == RKG_DISP_ROT_REJ_SIZE,
        "identity: transposed source rejected");
  Check(RkgDispCalcRotationCheck(2u, 1080u, 1920u, 1920u, 0u) == RKG_DISP_ROT_REJ_SIZE,
        "zero target height rejected");
  Check(RkgDispCalcRotationCheck(2u, 0u, 0u, 1920u, 1080u) == RKG_DISP_ROT_REJ_SIZE, "zero source geometry rejected");
  Check(RkgDispCalcRotationCheck(254u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "unpinned (254): checked as identity");
  Check(RkgDispCalcRotationCheck(255u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "not specified (255): checked as identity");
  Check(RkgDispCalcRotationCheck(0u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_OK,
        "uninitialized (0): checked as identity");
  Check(RkgDispCalcRotationCheck(18u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_ROT_REJ_ANGLE,
        "unknown value 18: rejected as an angle problem");
  Bad = 0;
  for (i = 5u; i <= 16u; i++) {
    // 带偏移的旋转值本驱动不报（只报 Offset0），系统不会 pin 它们；喂进来按角度问题拒。
    if (RkgDispCalcRotationCheck(i, 1920u, 1080u, 1920u, 1080u) != RKG_DISP_ROT_REJ_ANGLE) {
      Bad = 1;
    }
  }
  Check(Bad == 0, "offset combinations (5..16): all rejected as an angle problem");

  // 竖排目标：面板本身就是 1080x1920 时，四种旋转都要求源模式与目标有效区同尺寸。
  Check(RkgDispCalcRotationCheck(2u, 1080u, 1920u, 1080u, 1920u) == RKG_DISP_ROT_OK,
        "90 on a portrait target: 1080x1920 source matches 1080x1920 target");
  Check(RkgDispCalcRotationCheck(1u, 1920u, 1080u, 1080u, 1920u) == RKG_DISP_ROT_REJ_SIZE,
        "identity on a portrait target: 1920x1080 source rejected");
  Check(RkgDispCalcRotationCheck(2u, 3840u, 2160u, 3840u, 2160u) == RKG_DISP_ROT_OK,
        "90 on 4K: 3840x2160 source matches 3840x2160 target");
}

// =====================================================================================================================
// DSP-HDMI-VP layer：图层绑定的窗口参数表、槽区间、归属字段与共享寄存器
// =====================================================================================================================
// 两个参考值取自板上：OVL_PORT_SEL 0xa5a47738、OVL_LAYER_SEL 0x76543210。
// 开发板上还读到 port0 mux 8、port1 mux 3、
// VP1 的槽 0..3、ESMART0（id 2）在第 2 槽；背景延迟的写入值是 bg_dly 46、pre_scan 0x03ed002c。
void
TestLayer (void)
{
  // 外部文档的八个窗口表（docs/external/vop2-hdmi/README.md 的"窗口、编号与各口的分配"）：编号、WinOffset、
  // LayerSelWinID、WinSelPortOffset。表在 dispout_regs.h，这里是逐项核对的期望值。
  static const uint32_t WinId[8]   = { 0u, 1u, 2u, 3u, 6u, 7u, 8u, 9u };
  static const uint32_t WinOff[8]  = { 0x1000u, 0x1200u, 0x1800u, 0x1A00u, 0x1400u, 0x1600u, 0x1C00u, 0x1E00u };
  static const uint32_t WinIdIn[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
  static const uint32_t WinPort[8] = { 0u, 1u, 4u, 5u, 2u, 3u, 6u, 7u };
  // ESMART0 的 11 笔窗口写：偏移、掩码、整字写值。
  static const uint32_t ExpOff[11]  = { 0x1834u, 0x1830u, 0x1804u, 0x1810u, 0x181Cu, 0x1814u,
                                        0x1820u, 0x1824u, 0x1828u, 0x1810u, 0x1800u };
  static const uint32_t ExpMask[11] = { 0xFFFFFFFFu, 0x000000FFu, 0x80000000u, 0x0000033Eu, 0xFFFFFFFFu,
                                        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000001u,
                                        0x0000000Eu };
  static const uint32_t ExpVal[11]  = { 0x00000000u, 0x00000044u, 0x00000000u, 0x00000000u, 1920u,
                                        0x10000000u, 0x0437077Fu, 0x0437077Fu, 0x00000000u, 0x00000001u,
                                        0x00000004u };
  RKG_DISP_LAYER_WIN  Win;
  RKG_DISP_LAYER_BIND Bind;
  RKG_DISP_LAYER_PLAN Plan;
  RKG_DISP_WIN_GEOM   Geom;      // 1:1 的窗口几何（1080p 的参照值）
  RKG_DISP_WIN_WRITE  W[12];
  RKG_DISP_WIN_WRITE  Keep[12];
  uint32_t            First;
  uint32_t            Last;
  uint32_t            Slot;
  uint32_t            i;
  uint32_t            Bad;
  RKG_DISP_MPO_SPLIT_IN   ClSplitIn;   // 混合槽划分的入参：两笔目标值由它算好交给搬口计划
  RKG_DISP_MPO_SLOT_SPLIT ClSplit;     // 与出参
  RKG_DISP_CL0_IN     ClIn;            // 搬口计划的入参
  RKG_DISP_CL0_PLAN   ClPlan;          // 与出参
  RKG_DISP_MPO_POOL_IN ClPoolIn;       // 立体源右视图借的第一个叠加窗口：按池看
  RKG_DISP_MPO_POOL   ClPool;
  uint32_t            ClPoolRet;
  uint32_t            ClRet;

  Section("DSP-HDMI-VP layer");

  RkgDispCalcGeomIdentity(RKG_DISP_LAYER_WIDTH, RKG_DISP_LAYER_HEIGHT, RKG_DISP_LAYER_PITCH, &Geom);

  // ---- 窗口参数表：八项与外部文档逐项一致（编号跳开 RK3588 没有的 4、5） --------------------------------------------
  Bad = 0;
  for (i = 0; i < 8u; i++) {
    if (RkgDispLayerWin[i].Id != WinId[i] || RkgDispLayerWin[i].Offset != WinOff[i] ||
        RkgDispLayerWin[i].LayerSelId != WinIdIn[i] || RkgDispLayerWin[i].PortOffset != WinPort[i]) {
      Bad++;
    }
  }
  Check(Bad == 0 && RKG_DISP_LAYER_WIN_COUNT == 8u,
        "window table: 8 rows match the external table (ids 0,1,2,3,6,7,8,9; wrong %u)", Bad);
  Check(RkgDispLayerWin[2].Offset + 0x14u == RKG_DISP_MST_OFF_PORT1 &&
        RkgDispLayerWin[6].Offset + 0x14u == RKG_DISP_MST_OFF_PORT0,
        "window table: ESMART0 + 0x14 = 0x1814 (port 1 MST), ESMART2 + 0x14 = 0x1c14 (port 0 MST)");

  // ---- 按编号查表：找到的项、Out 可空、不存在的编号不动出参 ---------------------------------------------------------
  Win.Id = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART0, &Win) == 1u && Win.Id == 2u && Win.Offset == 0x1800u &&
        Win.LayerSelId == 2u && Win.PortOffset == 4u,
        "lookup esmart0: offset 0x1800, layer id 2, port field index 4");
  Win.Id = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Win) == 1u && Win.Offset == 0x1C00u && Win.LayerSelId == 6u &&
        Win.PortOffset == 6u, "lookup esmart2: offset 0x1c00, layer id 6, port field index 6");
  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER2, &Win) == 1u && Win.Offset == 0x1400u && Win.LayerSelId == 4u &&
        Win.PortOffset == 2u, "lookup cluster2: offset 0x1400, layer id 4, port field index 2");
  Win.Id = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerWindow(4u, &Win) == 0u && RkgDispCalcLayerWindow(5u, &Win) == 0u &&
        RkgDispCalcLayerWindow(10u, NULL) == 0u && Win.Id == 0xFFFFFFFFu,
        "lookup 4, 5, 10: not found (no such window on rk3588), out untouched");

  // ---- 窗口的 11 笔写：偏移、掩码、值等于驱动现行写表（ESMART0 → 0x1800 块） -----------------------
  memset(W, 0, sizeof(W));
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == RKG_DISP_LAYER_WRITES,
        "esmart0: 11 window writes");
  Bad = 0;
  for (i = 0; i < RKG_DISP_LAYER_WRITES; i++) {
    if (W[i].Off != ExpOff[i] || W[i].Mask != ExpMask[i] || W[i].Val != ExpVal[i]) {
      Bad++;
    }
  }
  Check(Bad == 0, "esmart0: offsets / masks / values equal display/vop2.c:1475-1485 (wrong %u)", Bad);
  Check(W[4].Val == RKG_DISP_LAYER_PITCH / 4u && W[4].Val == 1920u,
        "esmart0: vir = pitch / 4 = 1920 (unit is a 32-bit word)");
  Check(W[6].Val == (((RKG_DISP_LAYER_HEIGHT - 1u) << 16) | (RKG_DISP_LAYER_WIDTH - 1u)) && W[6].Val == 0x0437077Fu &&
        W[7].Val == W[6].Val, "esmart0: act_info = dsp_info = (1080-1)<<16 | (1920-1) = 0x0437077f");
  Check(W[9].Val == 1u && W[3].Val == 0u && W[9].Off == W[3].Off,
        "esmart0: region0_ctrl written twice (format, then win_en)");
  Bad = 0;
  for (i = 0; i < RKG_DISP_LAYER_WRITES; i++) {
    if ((W[i].Off & 3u) != 0u || W[i].Off >= RKG_DISP_VOP2_LEN) {
      Bad++;
    }
  }
  Check(Bad == 0, "esmart0: every offset is word aligned and inside the vop2 window (wrong %u)", Bad);

  // 同一个窗口换个口：ESMART2 的偏移整体 +0x400
  memset(Keep, 0, sizeof(Keep));
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom, Keep, 12u) ==
            RKG_DISP_LAYER_WRITES &&
        Keep[0].Off == 0x1C34u && Keep[5].Off == 0x1C14u && Keep[10].Off == 0x1C00u && Keep[5].Val == W[5].Val,
        "esmart2: same values, offsets shifted by 0x400 (mst 0x1c14)");

  // 地址不合格与缓冲不够：零写入，出参不动
  memset(W, 0xEE, sizeof(W));
  memcpy(Keep, W, sizeof(W));
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0ull, &Geom, W, 12u) == 0u &&
        RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x100000000ull, &Geom, W, 12u) == 0u &&
        RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000001ull, &Geom, W, 12u) == 0u,
        "esmart0: pa 0 / 4 GiB / unaligned rejected");
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 10u) == 0u,
        "esmart0: a buffer of 10 rejected (a half written window is worse than none)");
  Check(memcmp(W, Keep, sizeof(W)) == 0, "rejected calls leave the write table untouched");
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, NULL, 0u) == RKG_DISP_LAYER_WRITES,
        "NULL write table: still 11 writes worth of values");

  // ---- port mux 与槽区间：板上 OVL_PORT_SEL 0xa5a47738（VP0 mux 8、VP1 mux 3、VP2 mux 7） -------------------------
  Check(RkgDispCalcLayerPortMux(LD_PORTSEL, RKG_DISP_PORT1) == 3u &&
        RkgDispCalcLayerPortMux(LD_PORTSEL, RKG_DISP_PORT0) == 7u &&
        RkgDispCalcLayerPortMux(LD_PORTSEL, RKG_DISP_PORT_COUNT) == RKG_DISP_LAYER_MUX_NONE,
        "port mux from 0xa5a47738: port 1 -> 3, port 0 (vp2) -> 7, bad port -> 8");
  First = 0xFFFFFFFFu;
  Last = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerSlotRange(LD_PORTSEL, RKG_DISP_PORT1, &First, &Last) == 1u && First == 0u && Last == 3u,
        "slots of port 1 (vp1): 0..3 (vp0 has no layer)");
  Check(RkgDispCalcLayerSlotRange(LD_PORTSEL, RKG_DISP_PORT0, &First, &Last) == 1u && First == 4u && Last == 7u,
        "slots of port 0 (vp2): 4..7 (after vp1 mux 3)");
  Check(RkgDispCalcLayerSlotRange(LD_PORTSEL, RKG_DISP_PORT_COUNT, &First, &Last) == 0u && First == 0u && Last == 0u,
        "slots of port 2: rejected, outs cleared");
  // VP1 没有层（mux 8）、VP0 也没有 → 空区间，起点 0
  Check(RkgDispCalcLayerSlotRange(0xa5a47788u, RKG_DISP_PORT1, &First, &Last) == 2u && First == 0u,
        "port 1 with mux 8: no layer yet, first free slot 0");
  // 与前一口矛盾：VP0 mux 5 而 VP1 mux 3
  Check(RkgDispCalcLayerSlotRange(0xa5a47735u, RKG_DISP_PORT1, &First, &Last) == 0u,
        "port 1 with mux 3 but vp0 mux 5: rejected (slot ranges would overlap)");

  // ---- 槽里找窗口与归属字段 -----------------------------------------------------------------------------------------
  Slot = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerFindSlot(LD_LAYERSEL, 0u, 3u, 2u, &Slot) == 1u && Slot == 2u,
        "ovl_layer_sel 0x76543210: esmart0 (id 2) in vp1 slots 0..3 at slot 2");
  Slot = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerFindSlot(LD_LAYERSEL, 0u, 3u, 6u, &Slot) == 0u && Slot == 0u,
        "esmart2 (id 6) is not in vp1 slots 0..3");
  Check(RkgDispCalcLayerOwner(LD_PORTSEL, 4u) == 1u && RkgDispCalcLayerOwner(LD_PORTSEL, 6u) == 2u &&
        RkgDispCalcLayerOwner(LD_PORTSEL, 2u) == 2u && RkgDispCalcLayerOwner(LD_PORTSEL, 1u) == 1u,
        "owner fields: esmart0 [25:24] = 1 (vp1), esmart2 [29:28] = 2, cluster2 [21:20] = 2, cluster1 [19:18] = 1");

  // ---- 绑定计划：VP1 绑 ESMART0，值等于驱动现行写入值 --------------------------------------------------
  memset(&Plan, 0xCD, sizeof(Plan));
  Bind.PortSel = LD_PORTSEL;
  Bind.LayerSel = LD_LAYERSEL;
  Bind.Port = RKG_DISP_PORT1;
  Bind.Window = RKG_DISP_WIN_ESMART0;
  Bind.HDisplay = RKG_DISP_LAYER_WIDTH;
  Bind.HSyncLen = RKG_DISP_VP1_HSYNC_LEN;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK, "plan esmart0 -> port 1: accepted");
  Check(Plan.WinOffset == 0x1800u && Plan.LayerSelId == 2u && Plan.Vp == RKG_DISP_VP1 &&
        Plan.WindowWrites == RKG_DISP_LAYER_WRITES,
        "plan esmart0 -> port 1: window at 0x1800, layer id 2, vp1, 11 window writes");
  Check(Plan.PortMux == 3u && Plan.FirstSlot == 0u && Plan.LastSlot == 3u && Plan.Slot == 2u && Plan.NewMux == 3u,
        "plan esmart0 -> port 1: port mux 3 unchanged, slot 2 (already in this port's slots 0..3)");
  Check(Plan.NewLayerSel == LD_LAYERSEL && Plan.LayerSelMask == (0xFu << 8),
        "plan esmart0 -> port 1: ovl_layer_sel unchanged (slot 2 already holds id 2)");
  Check(Plan.OwnerShift == 24u && Plan.OwnerValue == 1u && Plan.PortSelMask == 0x030000F0u &&
        Plan.NewPortSel == LD_PORTSEL,
        "plan esmart0 -> port 1: ovl_port_sel unchanged (mux 3, owner [25:24] = 1), mask 0x030000f0");
  Check(Plan.BgOvlDly == 8u && Plan.BgDly == 46u && Plan.PreScan == 0x03ED002Cu,
        "plan esmart0 -> port 1: bg_ovl_dly 8, bg_dly 46, pre_scan 0x03ed002c (display/vop2.c writes 46 / 0x3ed002c)");
  Check(Plan.PreScan == RkgDispCalcPreScanHtiming(RkgDispCalcBgDly(RKG_DISP_VP1_PRE_SCAN_MAX_DLY,
                                                                  RkgDispCalcBgOvlDly(3u, RKG_DISP_VOP2_NR_MIXERS)),
                                                  RKG_DISP_LAYER_WIDTH, RKG_DISP_VP1_HSYNC_LEN),
        "plan esmart0 -> port 1: pre_scan comes from the S11-48 formulas (one source of truth)");

  // ---- 加一层：端口 0（VP2）的槽 4..5，ESMART0 不在里面 → 排到槽 6，port mux 7 → 5 → 6 -----------------------------
  Bind.Port = RKG_DISP_PORT0;
  Bind.PortSel = 0xa5a47538u;                    // 构造：把 VP2 的 mux 从 7 减到 5，留出两个空槽
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK &&
        Plan.FirstSlot == 4u && Plan.LastSlot == 5u && Plan.Slot == 6u && Plan.NewMux == 6u,
        "add a layer on port 0 (vp2 mux 5): slot 6, port mux 5 -> 6");
  Check(Plan.NewLayerSel == 0x72543210u && (Plan.NewLayerSel & ~Plan.LayerSelMask) == (LD_LAYERSEL & ~Plan.LayerSelMask),
        "add a layer on port 0: only slot 6 of ovl_layer_sel changes (0x76543210 -> 0x72543210)");
  Check(Plan.OwnerShift == 24u && Plan.OwnerValue == 2u && Plan.PortSelMask == 0x03000F00u &&
        Plan.NewPortSel == 0xA6A47638u && (Plan.NewPortSel & ~Plan.PortSelMask) == (0xA5A47538u & ~Plan.PortSelMask),
        "add a layer on port 0: only vp2's port mux and esmart0's owner change (0xa5a47538 -> 0xa6a47638)");

  // ---- 拒绝：窗口不存在、端口越界、槽不够、端口没有槽、出参为空 ------------------------------------------------------
  Bind.PortSel = LD_PORTSEL;
  Bind.Window = 4u;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_REJ_WIN, "window 4: rejected as no such window");
  Bind.Window = RKG_DISP_WIN_ESMART0;
  Bind.Port = RKG_DISP_PORT_COUNT;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_REJ_PORT, "port 2: rejected as out of range");
  Bind.Port = RKG_DISP_PORT1;
  Bind.PortSel = 0xa5a47735u;                    // VP0 mux 5、VP1 mux 3：区间矛盾
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_REJ_MUX, "port mux contradicting vp0: rejected");
  Bind.PortSel = 0xa5a47778u;                    // VP0 没有层、VP1 mux 7：槽 0..7 全占
  Bind.LayerSel = 0x76543010u;                   // 构造：槽 2 换成 cluster0，id 2 不在任何槽里
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_REJ_FULL,
        "port 1 with slots 0..7 and the window not in them: rejected (no free slot)");
  Bind.LayerSel = LD_LAYERSEL;
  Bind.PortSel = LD_PORTSEL;
  Check(RkgDispCalcLayerPlan(NULL, &Plan) == RKG_DISP_LAYER_REJ_PARAM &&
        RkgDispCalcLayerPlan(&Bind, NULL) == RKG_DISP_LAYER_REJ_PARAM,
        "NULL bind or plan: rejected as a parameter problem, not as a port problem");

  // ---- 下一口的起点：端口 1 加槽不能越过 VP2 的槽（板上 VP2 占槽 4～7，起点是槽 4） --------------------------------
  Bind.Port = RKG_DISP_PORT1;
  Bind.PortSel = LD_PORTSEL;                     // VP1 mux 3、VP2 mux 7：VP1 的槽 0..3，VP2 从槽 4 起
  Bind.LayerSel = LD_LAYERSEL;
  Bind.Window = RKG_DISP_WIN_CLUSTER2;           // id 4 不在 VP1 的槽 0..3 里：加槽会落到槽 4
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_REJ_FULL,
        "port 1 + cluster2 (id 4 not in slots 0..3): rejected (slot 4 is vp2's first slot)");
  Bind.Window = RKG_DISP_WIN_ESMART0;            // id 2 已在槽 2：幂等，不占新槽，照样放行
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK && Plan.Slot == 2u && Plan.NewMux == 3u,
        "port 1 + esmart0 (already in slot 2): accepted, port mux stays 3");
  Bind.PortSel = 0xa5a47838u;                    // VP2 mux 8（没有层）：下一口的槽表是空的，上限回到 8
  Bind.Window = RKG_DISP_WIN_CLUSTER2;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK && Plan.Slot == 4u && Plan.NewMux == 4u,
        "port 1 + cluster2 with vp2 empty (mux 8): slot 4, port mux 3 -> 4");
  Bind.PortSel = 0xa5a47788u;                    // VP1 mux 8（没有层）、VP2 mux 7：VP2 从槽 0 起
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_REJ_FULL,
        "port 1 with no layer while vp2 starts at slot 0: rejected");

  // ---- BG_MIX_CTRL 的读改写：只动 [31:24] --------------------------------------------------------------------------
  Check(RkgDispCalcLayerBgMix(0x2E000000u, 46u) == 0x2E000000u &&
        RkgDispCalcLayerBgMix(0x2E000005u, 40u) == 0x28000005u &&
        RkgDispCalcLayerBgMix(0xFFFFFFFFu, 0u) == 0x00FFFFFFu,
        "bg_mix_ctrl: [31:24] = bg_dly, every other bit kept (0x2e000005 / 40 -> 0x28000005)");

  // ---- CLUSTER0 的搬口计划：七条，序号与 testing.md 的"cluster0 move"表一一对应 --------------------------------------
  // 输入是开发板实测的状态 A 与自己算出的两笔：目标 2 不在拓扑时 0x74563102 / 0xA5A57738，在拓扑时 0x74563120 /
  // 0xA5A47730（docs/display/mpo/layer-pool/design.md 的槽位表）。DeskCluster 3 是缺省值（第二个口的 CLUSTER1 桌面）。
  // 两笔目标值先用混合槽划分的纯函数算（驱动也这么算），再交给搬口计划：这一段同时核"划分 → 搬口"两段的衔接。
  Section("DSP-MPO-POOL cluster0 move");
  memset(&ClIn, 0, sizeof(ClIn));
  memset(&ClSplitIn, 0, sizeof(ClSplitIn));
  ClIn.ToVp0 = 1u;
  ClIn.LayerSel = 0x74563102u;                 // 四格：ESMART0 槽 0、CLUSTER0 槽 1、CLUSTER1 槽 2、ESMART1 槽 3
  ClIn.PortSel = 0xA5A57738u;                  // CLUSTER0 归 VP1、VP0 mux 8、VP1 mux 3
  ClIn.Cl0On = 1u;                             // 第二个口把 CLUSTER0 当层 1 开着
  ClIn.Layer1IsCl0 = 1u;
  ClSplitIn.LayerSel = ClIn.LayerSel;
  ClSplitIn.PortSel = ClIn.PortSel;
  ClSplitIn.NoTopology = 0u;                   // 给 VP0：按"目标 2 在已提交拓扑"
  ClSplitIn.DpPort = 1u;
  ClSplitIn.DeskCluster = 3u;
  // 序号 1：给 VP0、CLUSTER0 开着 → 关窗（含等自清）→ 写 port mux 与归属（含等读回）→ 层序随写组提交；
  // 目标 0x74563120 / 0xA5A47730。层 1 换成槽 1 的 ESMART0（本口首槽、不经混合器），所以不写混合器。
  ClRet = RkgDispCalcMpoSlotSplit(&ClSplitIn, &ClSplit);
  Check(ClRet == 1u && ClSplit.NewLayerSel == 0x74563120u && ClSplit.NewPortSel == 0xA5A47730u,
        "slot split for vp0: 0x%08X / 0x%08X", ClSplit.NewLayerSel, ClSplit.NewPortSel);
  ClIn.TargetLayerSel = ClSplit.NewLayerSel;
  ClIn.TargetPortSel = ClSplit.NewPortSel;
  ClIn.OrderResult = ClSplit.OrderResult;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && ClPlan.Result == RKG_DISP_CL0_OK && ClPlan.NewLayerSel == 0x74563120u &&
        ClPlan.NewPortSel == 0xA5A47730u && ClPlan.Changed == 1u && ClPlan.CloseWin == 1u && ClPlan.Layer1Closed == 1u &&
        ClPlan.Enable == 0u && ClPlan.MixWrites == 0u && ClPlan.OrderResult == RKG_DISP_MPO_ORD_OK &&
        ClPlan.NSteps == 3u && ClPlan.Step[0] == RKG_DISP_CL0_STEP_CLOSE && ClPlan.Step[1] == RKG_DISP_CL0_STEP_WRITE &&
        ClPlan.Step[2] == RKG_DISP_CL0_STEP_ORDER,
        "case 1 to vp0 with cluster0 on: close, port mux + owner, layer order; ovl_layer_sel 0x%08X, ovl_port_sel "
        "0x%08X, %lu step(s), mixer written %lu", ClPlan.NewLayerSel, ClPlan.NewPortSel, (ULONG)ClPlan.NSteps,
        (ULONG)ClPlan.MixWrites);

  // 序号 2：同上、CLUSTER0 关着 → 没有关窗那一步，其余相同（两笔目标值与步骤次序不变）。
  ClIn.Cl0On = 0u;
  ClIn.Layer1IsCl0 = 0u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && ClPlan.NewLayerSel == 0x74563120u && ClPlan.NewPortSel == 0xA5A47730u &&
        ClPlan.CloseWin == 0u && ClPlan.Layer1Closed == 0u && ClPlan.NSteps == 2u &&
        ClPlan.Step[0] == RKG_DISP_CL0_STEP_WRITE && ClPlan.Step[1] == RKG_DISP_CL0_STEP_ORDER,
        "case 2 to vp0 with cluster0 off: no close step, still 0x%08X / 0x%08X", ClPlan.NewLayerSel, ClPlan.NewPortSel);

  // 序号 3：还给第二个口、CLUSTER0 关着 → 写两笔（含等读回）→ 层序与层 1 的混合器 → 按池核对；目标 0x74563102 /
  // 0xA5A57738。层 1 是槽 1 的 CLUSTER0，槽 0 的 ESMART0 在它下面，因此要写混合器 0 的四个 Alpha（0x650）。
  ClIn.ToVp0 = 0u;
  ClIn.LayerSel = 0x74563120u;
  ClIn.PortSel = 0xA5A47730u;
  ClSplitIn.LayerSel = ClIn.LayerSel;
  ClSplitIn.PortSel = ClIn.PortSel;
  ClSplitIn.NoTopology = 1u;                   // 还给第二个口：按"目标 2 不在已提交拓扑"
  ClRet = RkgDispCalcMpoSlotSplit(&ClSplitIn, &ClSplit);
  Check(ClRet == 1u && ClSplit.NewLayerSel == 0x74563102u && ClSplit.NewPortSel == 0xA5A57738u,
        "slot split for the second port: 0x%08X / 0x%08X", ClSplit.NewLayerSel, ClSplit.NewPortSel);
  ClIn.TargetLayerSel = ClSplit.NewLayerSel;
  ClIn.TargetPortSel = ClSplit.NewPortSel;
  ClIn.OrderResult = ClSplit.OrderResult;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && ClPlan.NewLayerSel == 0x74563102u && ClPlan.NewPortSel == 0xA5A57738u &&
        ClPlan.CloseWin == 0u && ClPlan.Enable == 1u && ClPlan.MixWrites == 1u &&
        ClPlan.MixAlphaOff == RKG_DISP_MIX_ALPHA_BASE && ClPlan.NSteps == 3u &&
        ClPlan.Step[0] == RKG_DISP_CL0_STEP_WRITE && ClPlan.Step[1] == RKG_DISP_CL0_STEP_ORDER &&
        ClPlan.Step[2] == RKG_DISP_CL0_STEP_ENABLE,
        "case 3 back to the second port: ovl_layer_sel 0x%08X, ovl_port_sel 0x%08X, mixer 0x%03X, %lu step(s)",
        ClPlan.NewLayerSel, ClPlan.NewPortSel, (ULONG)ClPlan.MixAlphaOff, (ULONG)ClPlan.NSteps);

  // 序号 4：还给第二个口、CLUSTER0 的使能位为 1 → 拒绝，原因写"目标 2 的桌面窗口还开着"，一笔不写、一步不排。
  ClIn.Cl0On = 1u;
  ClIn.Layer1IsCl0 = 1u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_CL0_ON && ClPlan.Result == RKG_DISP_CL0_CL0_ON && ClPlan.NSteps == 0u &&
        ClPlan.NewLayerSel == 0x74563102u && ClPlan.NewPortSel == 0xA5A57738u &&
        strcmp(RkgDispCalcCluster0MoveName(ClPlan.Result), "the cluster0 window of target 2 is still on") == 0,
        "case 4 back to the second port with cluster0 on: rejected (%s), nothing written",
        RkgDispCalcCluster0MoveName(ClPlan.Result));

  // 序号 5：已是目标值 → 一笔不写、回成功（两个方向各一次）。
  ClIn.ToVp0 = 1u;
  ClIn.LayerSel = 0x74563120u;
  ClIn.PortSel = 0xA5A47730u;
  ClIn.Cl0On = 0u;
  ClIn.Layer1IsCl0 = 0u;
  ClIn.TargetLayerSel = 0x74563120u;
  ClIn.TargetPortSel = 0xA5A47730u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && ClPlan.Changed == 0u && ClPlan.NSteps == 0u &&
        ClPlan.NewLayerSel == 0x74563120u && ClPlan.NewPortSel == 0xA5A47730u,
        "case 5 to vp0 when already there: nothing written, no step");
  ClIn.ToVp0 = 0u;
  ClIn.LayerSel = 0x74563102u;
  ClIn.PortSel = 0xA5A57738u;
  ClIn.TargetLayerSel = 0x74563102u;
  ClIn.TargetPortSel = 0xA5A57738u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && ClPlan.Changed == 0u && ClPlan.NSteps == 0u &&
        ClPlan.NewLayerSel == 0x74563102u && ClPlan.NewPortSel == 0xA5A57738u,
        "case 5 back to the second port when already there: nothing written, no step");

  // 序号 6：两个方向都不碰别的位：层序高 16 位（第一个口的两组格）、VP2 与 VP3 的 port mux、CLUSTER2/3 与 ESMART2/3
  // 的归属逐位不变；VP1 的 port mux 两种方向都是 3（第二个口的背景延迟因此不变）。
  ClIn.ToVp0 = 0u;                             // 先在"还给第二个口"的方向上算一遍
  ClIn.LayerSel = 0x74563120u;
  ClIn.PortSel = 0xA5A47730u;
  ClIn.TargetLayerSel = 0x74563102u;
  ClIn.TargetPortSel = 0xA5A57738u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && (ClPlan.NewLayerSel >> 16) == (0x74563102u >> 16) &&
        ((ClPlan.NewPortSel >> 8) & 0xFu) == 7u && ((ClPlan.NewPortSel >> 12) & 0xFu) == 7u &&
        ((ClPlan.NewPortSel >> 4) & 0xFu) == 3u &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_CLUSTER2) ==
            RkgDispCalcLayerWinOwner(0xA5A47730u, RKG_DISP_WIN_CLUSTER2) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_CLUSTER3) ==
            RkgDispCalcLayerWinOwner(0xA5A47730u, RKG_DISP_WIN_CLUSTER3) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_ESMART2) ==
            RkgDispCalcLayerWinOwner(0xA5A47730u, RKG_DISP_WIN_ESMART2) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_ESMART3) ==
            RkgDispCalcLayerWinOwner(0xA5A47730u, RKG_DISP_WIN_ESMART3),
        "case 6 back to the second port: first port slots, vp2/vp3 mux 7, vp1 mux 3 and the owners of cluster2/3 and "
        "esmart2/3 keep their bits (ovl_layer_sel 0x%08X, ovl_port_sel 0x%08X)", ClPlan.NewLayerSel, ClPlan.NewPortSel);
  ClIn.ToVp0 = 1u;                             // 再在"给 VP0"的方向上算一遍
  ClIn.TargetLayerSel = 0x74563120u;
  ClIn.TargetPortSel = 0xA5A47730u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && (ClPlan.NewLayerSel >> 16) == (0x74563120u >> 16) &&
        ((ClPlan.NewPortSel >> 8) & 0xFu) == 7u && ((ClPlan.NewPortSel >> 12) & 0xFu) == 7u &&
        ((ClPlan.NewPortSel >> 4) & 0xFu) == 3u &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_CLUSTER0) == 0u &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_CLUSTER1) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_CLUSTER1) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_CLUSTER2) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_CLUSTER2) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_CLUSTER3) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_CLUSTER3) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_ESMART0) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_ESMART0) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_ESMART1) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_ESMART1) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_ESMART2) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_ESMART2) &&
        RkgDispCalcLayerWinOwner(ClPlan.NewPortSel, RKG_DISP_WIN_ESMART3) ==
            RkgDispCalcLayerWinOwner(0xA5A57738u, RKG_DISP_WIN_ESMART3),
        "case 6 to vp0: first port slots, vp2/vp3 mux 7, vp1 mux 3, cluster0 to vp0, esmart0/esmart1/cluster1 keep "
        "their owners (ovl_layer_sel 0x%08X, ovl_port_sel 0x%08X)", ClPlan.NewLayerSel, ClPlan.NewPortSel);

  // 序号 7（补验收第 6 条）：现值取固件原值（状态 A 0x76543210 / 0xA5A47738：CLUSTER0 归 VP0、第二个口三格），方向
  // 是"还给第二个口"：划分把第二个口的四格排成 0x3102、CLUSTER0 的归属改给第二个口，两笔是 0x76543102 / 0xA5A57738。
  // 高 16 位（第一个口的格）逐位保持入参：固件留的是 0x7654，前面六条的现值 0x7456 是第一个口换过 CLUSTER2 桌面
  // 之后的形状，第二个口的四格两种现值下都是 0x3102。CLUSTER0 还是关着（它是 VP0 的桌面窗口），步骤是写两笔 →
  // 层序与层 1 的混合器 → 按池核对。
  memset(&ClIn, 0, sizeof(ClIn));
  memset(&ClSplitIn, 0, sizeof(ClSplitIn));
  ClIn.ToVp0 = 0u;
  ClIn.LayerSel = 0x76543210u;                 // 固件原值：第一个口 CLUSTER2 桌面、第二个口三格（CLUSTER0 在槽 0）
  ClIn.PortSel = 0xA5A47738u;                  // 固件原值：CLUSTER0 归 VP0、VP1 mux 3
  ClIn.Cl0On = 0u;                             // CLUSTER0 是目标 2 的桌面窗口，关着
  ClIn.Layer1IsCl0 = 0u;
  ClSplitIn.LayerSel = ClIn.LayerSel;
  ClSplitIn.PortSel = ClIn.PortSel;
  ClSplitIn.NoTopology = 1u;                   // 还给第二个口：按"目标 2 不在已提交拓扑"
  ClSplitIn.DpPort = 1u;
  ClSplitIn.DeskCluster = 3u;
  ClRet = RkgDispCalcMpoSlotSplit(&ClSplitIn, &ClSplit);
  Check(ClRet == 1u && ClSplit.NewLayerSel == 0x76543102u && ClSplit.NewPortSel == 0xA5A57738u,
        "firmware values to the second port: slot split gives 0x%08X / 0x%08X (vp0 slots stay 0x7654)", ClSplit.NewLayerSel,
        ClSplit.NewPortSel);
  ClIn.TargetLayerSel = ClSplit.NewLayerSel;
  ClIn.TargetPortSel = ClSplit.NewPortSel;
  ClIn.OrderResult = ClSplit.OrderResult;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_OK && ClPlan.NewLayerSel == 0x76543102u && ClPlan.NewPortSel == 0xA5A57738u &&
        ClPlan.Changed == 1u && ClPlan.CloseWin == 0u && ClPlan.Enable == 1u && ClPlan.MixWrites == 1u &&
        ClPlan.NSteps == 3u && ClPlan.Step[0] == RKG_DISP_CL0_STEP_WRITE && ClPlan.Step[1] == RKG_DISP_CL0_STEP_ORDER &&
        ClPlan.Step[2] == RKG_DISP_CL0_STEP_ENABLE,
        "case 7 from the firmware values back to the second port: ovl_layer_sel 0x%08X, ovl_port_sel 0x%08X, mixer "
        "0x%03X, %lu step(s)", ClPlan.NewLayerSel, ClPlan.NewPortSel, (ULONG)ClPlan.MixAlphaOff, (ULONG)ClPlan.NSteps);

  // 立体源右视图借的"第一个叠加窗口"现在可以是 CLUSTER0（编号 0）：借到没有看池的平面数与借用记录，不看窗口号。
  memset(&ClPoolIn, 0, sizeof(ClPoolIn));
  ClPoolIn.LayerSel = 0x74563102u;
  ClPoolIn.PortSel = 0xA5A57738u;
  ClPoolIn.Port = RKG_DISP_PORT1;
  ClPoolIn.Mpo = 1u;
  ClPoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  ClPoolRet = RkgDispCalcMpoPool(&ClPoolIn, &ClPool);
  Check(ClPoolRet == RKG_DISP_MPO_POOL_OK && ClPool.Planes == 3u && ClPool.Overlay.Win == RKG_DISP_WIN_CLUSTER0 &&
        RKG_DISP_WIN_CLUSTER0 == 0u,
        "the stereo right view borrows the first overlay window of port 1: %s (window number %u), %u plane(s) — the "
        "borrow is decided by the plane count, not by the number",
        RkgDispCalcMpoWinLabel(ClPool.Overlay.Win), ClPool.Overlay.Win, ClPool.Planes);

  // 入参不合格与目标值不符：输出为空、入参为空都回 PARAM（目标值一格不填）；两笔目标值与方向不符回 TARGET。
  memset(&ClPlan, 0xAA, sizeof(ClPlan));
  Check(RkgDispCalcCluster0MovePlan(NULL, &ClPlan) == RKG_DISP_CL0_PARAM &&
        ClPlan.NewLayerSel == 0u && ClPlan.NewPortSel == 0u && ClPlan.NSteps == 0u &&
        RkgDispCalcCluster0MovePlan(&ClIn, NULL) == RKG_DISP_CL0_PARAM &&
        strcmp(RkgDispCalcCluster0MoveName(RKG_DISP_CL0_PARAM),
               "bad parameter, or the window table has no cluster0") == 0,
        "null input or output: rejected with %s, the plan is cleared",
        RkgDispCalcCluster0MoveName(RKG_DISP_CL0_PARAM));
  ClIn.ToVp0 = 1u;                             // 方向是"给 VP0"，目标值却填"还给第二个口"那一组
  ClIn.LayerSel = 0x74563120u;
  ClIn.PortSel = 0xA5A47730u;
  ClIn.Cl0On = 0u;
  ClIn.Layer1IsCl0 = 0u;
  ClIn.TargetLayerSel = 0x74563102u;
  ClIn.TargetPortSel = 0xA5A57738u;
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_TARGET && ClPlan.NSteps == 0u &&
        strcmp(RkgDispCalcCluster0MoveName(RKG_DISP_CL0_TARGET),
               "the target values do not match the direction (vp0 slot, cluster0 owner)") == 0,
        "target values of the other direction: rejected with %s, no step",
        RkgDispCalcCluster0MoveName(RKG_DISP_CL0_TARGET));

  // 层序那一步排不出来：整笔拒绝，两笔不写、一步不排。判据只能取 OrderResult——目标 2 不在拓扑的方向排不出四格层序时
  // OrderMissing 是 0（见 docs/display/mpo/layer-pool/design.md 的"CLUSTER0 的归属"一节）。目标值的形状要与方向相符，
  // 否则先撞上 TARGET 那一条。
  ClIn.ToVp0 = 1u;
  ClIn.LayerSel = 0x74563102u;
  ClIn.PortSel = 0xA5A57738u;
  ClIn.Cl0On = 0u;
  ClIn.Layer1IsCl0 = 0u;
  ClIn.TargetLayerSel = 0x74563120u;
  ClIn.TargetPortSel = 0xA5A47730u;
  ClIn.OrderResult = RKG_DISP_MPO_ORD_FULL;    // 本口的槽少于布局要的格数（开发板实测值之外的一种排不出的层序）
  ClRet = RkgDispCalcCluster0MovePlan(&ClIn, &ClPlan);
  Check(ClRet == RKG_DISP_CL0_ORDER && ClPlan.Result == RKG_DISP_CL0_ORDER && ClPlan.NSteps == 0u &&
        strcmp(RkgDispCalcCluster0MoveName(ClPlan.Result),
               "the layer order of the second port cannot be arranged") == 0,
        "the layer order cannot be arranged (OrderResult %lu): rejected with %s, no step", (ULONG)ClIn.OrderResult,
        RkgDispCalcCluster0MoveName(ClPlan.Result));

}

// =====================================================================================================================
// DSP-TOP-ROT path fields：VidPn 路径字段的接受口径
// =====================================================================================================================
// 拒因 RKG_DISP_PATH_FIELD_* 在 dispout_calc.h。
// 入参都是 SDK 枚举原值：Gamma 0/1、缩放 0/1/2/3/4/5/253/254/255、旋转 0～16/254/255、
// 颜色基准 0/1/2/3/4/5 [SDK: d3dkmdt.h 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING、D3DKMDT_VIDPN_PRESENT_PATH_ROTATION、
// D3DKMDT_COLOR_BASIS；d3dukmdt.h 的 D3DDDI_GAMMARAMP_TYPE]。

void
TestPathFields (void)
{
  static const uint32_t Undecided[3] = { 0u, 254u, 255u };   // 未初始化、没 pin、未指定
  static const uint32_t Offsets[12]  = { 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u };
  static const uint32_t BadScaling[2] = { 5u, 253u };
  static const uint32_t GoodScaling[4] = { 1u, 2u, 3u, 4u };
  static const uint32_t BadColor[4]   = { 1u, 2u, 4u, 5u };
  static const uint32_t Pinned[4]     = { 1u, 2u, 3u, 4u };
  uint32_t              Deg;
  uint32_t              i;
  int                   Bad;

  Section("DSP-TOP-ROT path fields");

  // ---- 板上 .1310 开机拒掉的那一组：三个"未定"的变换字段 ------------------------------------------------
  Deg = 0xFFFFFFFFu;
  Check(PathField(1u, 255u, 255u, 0u, &Deg) == RKG_DISP_PATH_FIELD_OK && Deg == 0u,
        "boot-time path (gamma default, scaling and rotation not specified): accepted as 0 degrees");

  // ---- 旋转的三个未定值都按 0 度接受 ---------------------------------------------------------------
  for (i = 0; i < 3u; i++) {
    Deg = 0xFFFFFFFFu;
    Check(PathField(1u, 1u, Undecided[i], 3u, &Deg) == RKG_DISP_PATH_FIELD_OK && Deg == 0u,
          "rotation undecided (%lu): accepted as 0 degrees", (unsigned long)Undecided[i]);
  }

  // ---- 四种已定旋转 ------------------------------------------------------------------------------
  Deg = 0xFFFFFFFFu;
  Check(PathField(1u, 1u, 1u, 3u, &Deg) == RKG_DISP_PATH_FIELD_OK && Deg == 0u,
        "rotation identity (1): accepted, 0 degrees");
  Deg = 0xFFFFFFFFu;
  Check(PathField(1u, 1u, 2u, 3u, &Deg) == RKG_DISP_PATH_FIELD_OK && Deg == 90u,
        "rotation 90 (2): accepted, 90 degrees");
  Deg = 0xFFFFFFFFu;
  Check(PathField(1u, 1u, 3u, 3u, &Deg) == RKG_DISP_PATH_FIELD_OK && Deg == 180u,
        "rotation 180 (3): accepted, 180 degrees");
  Deg = 0xFFFFFFFFu;
  Check(PathField(1u, 1u, 4u, 3u, &Deg) == RKG_DISP_PATH_FIELD_OK && Deg == 270u,
        "rotation 270 (4): accepted, 270 degrees");

  // ---- 带偏移的旋转与不认识的值都拒，角度清零 -----------------------------------------------------
  Bad = 0;
  for (i = 0; i < 12u; i++) {
    Deg = 0x12345678u;
    if (PathField(1u, 1u, Offsets[i], 3u, &Deg) != RKG_DISP_PATH_FIELD_ROTATION || Deg != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0, "rotation offset combinations (5..16): all rejected as a rotation problem, degrees cleared");
  Check(PathField(1u, 1u, 17u, 3u, NULL) == RKG_DISP_PATH_FIELD_ROTATION &&
        PathField(1u, 1u, 18u, 3u, NULL) == RKG_DISP_PATH_FIELD_ROTATION,
        "unknown rotation values 17 and 18: rejected (they are not the sdk undecided values)");

  // ---- 缩放的未定值与明确不支持的值 ---------------------------------------------------------------
  for (i = 0; i < 3u; i++) {
    Check(PathField(1u, Undecided[i], 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_OK,
          "scaling undecided (%lu): accepted", (unsigned long)Undecided[i]);
  }
  Bad = 0;
  for (i = 0; i < 4u; i++) {
    if (PathField(1u, GoodScaling[i], 1u, 3u, NULL) != RKG_DISP_PATH_FIELD_OK) {
      Bad++;
    }
  }
  Check(Bad == 0, "scaling identity/centered/stretched/aspect (1..4): all accepted (DSP-HDMI-CLONE.T6)");
  Bad = 0;
  for (i = 0; i < 2u; i++) {
    if (PathField(1u, BadScaling[i], 1u, 3u, NULL) != RKG_DISP_PATH_FIELD_SCALING) {
      Bad++;
    }
  }
  Check(Bad == 0, "scaling custom (5) and reserved1 (253): all rejected as scaling");

  // ---- Gamma 与颜色基准 -------------------------------------------------------------------------
  Check(PathField(0u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_OK,
        "gamma uninitialized (0): accepted");
  Check(PathField(1u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_OK, "gamma default (1): accepted");
  Check(PathField(2u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_OK &&
        PathField(3u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_OK,
        "gamma rgb256 (2) and dxgi1 (3): accepted (S13-55 installs them after the commit)");
  Check(PathField(4u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_GAMMA &&
        PathField(5u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_GAMMA &&
        PathField(6u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_GAMMA,
        "gamma matrix 3x4 (4), matrix v2 (5) and 6: rejected as gamma when ColorTransform is 0");
  Check(RkgDispCalcPathFieldCheck(4u, 1u, 1u, 3u, 1u, NULL) == RKG_DISP_PATH_FIELD_OK &&
        RkgDispCalcPathFieldCheck(5u, 1u, 1u, 3u, 1u, NULL) == RKG_DISP_PATH_FIELD_GAMMA,
        "gamma matrix 3x4 (4) with ColorTransform 1: accepted; matrix v2 (5) stays rejected");
  Check(PathField(1u, 1u, 1u, 0u, NULL) == RKG_DISP_PATH_FIELD_OK,
        "color basis uninitialized (0): accepted");
  Check(PathField(1u, 1u, 1u, 3u, NULL) == RKG_DISP_PATH_FIELD_OK, "color basis scrgb (3): accepted");
  Bad = 0;
  for (i = 0; i < 4u; i++) {
    if (PathField(1u, 1u, 1u, BadColor[i], NULL) != RKG_DISP_PATH_FIELD_COLOR) {
      Bad++;
    }
  }
  Check(Bad == 0, "color basis intensity/srgb/ycbcr/ypbpr (1, 2, 4, 5): all rejected as a color problem");

  // ---- 拒因的次序：Gamma 先报，角度也要清零 ------------------------------------------------------
  Deg = 0xFFFFFFFFu;
  Check(PathField(4u, 3u, 5u, 1u, &Deg) == RKG_DISP_PATH_FIELD_GAMMA && Deg == 0u,
        "gamma is reported first when several fields are bad, degrees cleared");

  // ---- 旋转是否已 pin：只有 1～4 ------------------------------------------------------------------
  Bad = 0;
  for (i = 0; i < 4u; i++) {
    if (RkgDispCalcRotationPinned(Pinned[i]) != 1u) {
      Bad++;
    }
  }
  Check(Bad == 0, "pinned (1..4): all report pinned");
  Bad = 0;
  for (i = 0; i < 3u; i++) {
    if (RkgDispCalcRotationPinned(Undecided[i]) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0 && RkgDispCalcRotationPinned(5u) == 0u && RkgDispCalcRotationPinned(255u) == 0u,
        "undecided (0, 254, 255) and offset (5): not pinned, so commit skips the size check");
}

// =====================================================================================================================
// DSP-HDMI-VP layer geom：图层绑定的几何与行同步宽度按模式取
// =====================================================================================================================
// 两个真实模式：1080p60 = CTA-861 VIC 16（第一个口的首选）；2560×1440@60 = Pixio PX27U Wave 的 CTA DTD3，
// 原值取自 test/edid_test.c 的 g_EdidPixio 解析结果（时钟 241700 kHz，行 2560/2608/2640/2720，场 1440/1443/1448/1481）
// 窗口写的几何按这两个模式算，与 1080p60 的常量逐字对照。
// LayerGeom 核对窗口几何（源宽、源高、源行距与缩放计划）并回整面字节数
// （绑定前的缓冲长度核对按源计算）；pre-scan 的行同步宽度按模式取这一条落在 LayerGeomPitch，
// 1080p60 的行距 7680、行同步 44 与整面 8,294,400 的对照保留在下面。
void
TestLayerGeom (void)
{
  RKG_DISP_EDID_MODE M;
  RKG_DISP_WIN_GEOM  Geom;
  RKG_DISP_WIN_WRITE W[12];
  uint32_t           Width;
  uint32_t           Height;
  uint32_t           Pitch;
  uint32_t           HsyncLen;
  uint32_t           Span;
  uint32_t           Bad;
  uint32_t           i;
  int                Cleared;

  Section("DSP-HDMI-VP layer geom");

  // ---- 1080p60（VIC 16）：行距按主表面分配取、行同步宽度与整面长度 --------------------------------------------
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcLayerGeomPitch(&M, RkgDispCalcPrimaryPitch(1920u), &Width, &Height, &Pitch, &HsyncLen, &Span) == 1u &&
        Width == 1920u && Height == 1080u && Pitch == 7680u && HsyncLen == 44u && Span == 8294400u,
        "1080p60: 1920x1080, pitch 7680, hsync 44 (2052-2008), span 8294400");
  Check(Pitch == RKG_DISP_LAYER_PITCH && HsyncLen == RKG_DISP_VP1_HSYNC_LEN && Span == RKG_DISP_LAYER_LEN,
        "1080p60: geometry equals the old fixed constants (pitch / hsync / span)");
  RkgDispCalcGeomIdentity(Width, Height, Pitch, &Geom);
  Check(RkgDispCalcLayerGeom(&Geom, &Span) == 1u && Span == 8294400u,
        "1080p60 geom: span 8294400 (the same face at the buffer pitch)");
  memset(W, 0, sizeof(W));
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) ==
        RKG_DISP_LAYER_WRITES && W[4].Val == 1920u && W[6].Val == 0x0437077Fu && W[7].Val == W[6].Val,
        "1080p60: vir 1920, act/dsp 0x0437077f (same as the fixed-geometry case in D17)");

  // ---- 2560×1440@60（Pixio PX27U Wave 的 CTA DTD3）：几何随模式变，行同步宽度 32、整面 14,745,600 ---------
  M = VpMode(241700u, 2560u, 2608u, 2640u, 2720u, 1440u, 1443u, 1448u, 1481u, 1u, 0u, 0u);
  Check(RkgDispCalcLayerGeomPitch(&M, RkgDispCalcPrimaryPitch(2560u), &Width, &Height, &Pitch, &HsyncLen, &Span) == 1u &&
        Width == 2560u && Height == 1440u && Pitch == 10240u && HsyncLen == 32u && Span == 14745600u,
        "2560x1440: pitch 10240, hsync 32 (2640-2608), span 14745600 (the pixio mode from test/edid_test.c)");
  RkgDispCalcGeomIdentity(Width, Height, Pitch, &Geom);
  Check(RkgDispCalcLayerGeom(&Geom, &Span) == 1u && Span == 14745600u, "2560x1440 geom: span 14745600");
  memset(W, 0, sizeof(W));
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) ==
        RKG_DISP_LAYER_WRITES && W[4].Val == 2560u && W[6].Val == 0x059F09FFu && W[7].Val == W[6].Val,
        "2560x1440: vir 2560, act/dsp 0x059f09ff ((1440-1)<<16 | (2560-1))");
  Bad = 0;
  for (i = 0; i < RKG_DISP_LAYER_WRITES; i++) {
    if ((W[i].Off & 3u) != 0u || W[i].Off >= RKG_DISP_VOP2_LEN) {
      Bad++;
    }
  }
  Check(Bad == 0, "2560x1440: every offset is word aligned and inside the vop2 window (wrong %u)", Bad);

  // ---- 出参可空：只取需要的一项 -----------------------------------------------------------------------------
  Check(RkgDispCalcLayerGeom(&Geom, NULL) == 1u, "NULL span out: still ok");

  // ---- 拒绝：空几何、缩放计划拒绝、源宽高为 0、行距不合格、整面到 4 GiB，出参清 0 ------------------------------
  Span = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerGeom(NULL, &Span) == 0u && Span == 0u, "NULL geom: 0, span cleared");
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom);
  Geom.Plan.Result = RKG_DISP_SCALE_REJ_PARAM;
  Check(RkgDispCalcLayerGeom(&Geom, &Span) == 0u && Span == 0u, "a rejected scale plan: 0, span cleared");
  RkgDispCalcGeomIdentity(0u, 1080u, 7680u, &Geom);
  Check(RkgDispCalcLayerGeom(&Geom, NULL) == 0u, "src width 0: 0");
  RkgDispCalcGeomIdentity(1920u, 0u, 7680u, &Geom);
  Check(RkgDispCalcLayerGeom(&Geom, NULL) == 0u, "src height 0: 0");
  RkgDispCalcGeomIdentity(1920u, 1080u, 7682u, &Geom);
  Check(RkgDispCalcLayerGeom(&Geom, NULL) == 0u, "pitch not word aligned: 0");
  RkgDispCalcGeomIdentity(1920u, 1080u, 4096u, &Geom);
  Check(RkgDispCalcLayerGeom(&Geom, NULL) == 0u, "pitch shorter than one row: 0");
  // 行同步宽度为 0 的模式拒绝照旧在 LayerGeomPitch；hdisplay / vdisplay 为 0 同理
  M = VpMode(148500u, 0u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcLayerGeomPitch(&M, 7680u, NULL, NULL, NULL, NULL, NULL) == 0u, "hdisplay 0: 0");
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 0u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcLayerGeomPitch(&M, 7680u, NULL, NULL, NULL, NULL, NULL) == 0u, "vdisplay 0: 0");
  M = VpMode(148500u, 1920u, 2052u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcLayerGeomPitch(&M, 7680u, NULL, NULL, NULL, NULL, NULL) == 0u, "hsync width 0: 0");
  // 整面到 4 GiB：宽 65536（16 位字段的满值）、高 65535、行距 262140（VIR 16 位的上限），约 4.5 TB
  RkgDispCalcGeomIdentity(0x10000u, 0xFFFFu, 262140u, &Geom);
  Span = 0xFFFFFFFFu;
  Cleared = (RkgDispCalcLayerGeom(&Geom, &Span) == 0u && Span == 0u);
  Check(Cleared, "span above 4 GiB: 0, span cleared");

  // ---- 窗口写的几何拒绝：源宽 0、源高 0、行距不是 4 的倍数、行距装不下一行、宽超出 16 位、缩放计划拒绝 ----
  RkgDispCalcGeomIdentity(0u, 1080u, 7680u, &Geom);
  Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == 0u &&
        (RkgDispCalcGeomIdentity(1920u, 0u, 7680u, &Geom),
         RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == 0u) &&
        (RkgDispCalcGeomIdentity(1920u, 1080u, 7682u, &Geom),
         RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == 0u) &&
        (RkgDispCalcGeomIdentity(1920u, 1080u, 4096u, &Geom),
         RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == 0u) &&
        (RkgDispCalcGeomIdentity(0x10001u, 1080u, 0x40004u, &Geom),
         RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == 0u) &&
        (RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom),
         Geom.Plan.Result = RKG_DISP_SCALE_REJ_MISMATCH,
         RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u) == 0u),
        "width 0 / height 0 / pitch not word aligned / pitch too small / width above 16 bits / a rejected plan: all 0");
}

// =====================================================================================================================
// DSP-HDMI-VP scale factor：因子函数照 vop2_scale_factor
// =====================================================================================================================
// 期望值逐条按 Linux 的算式算出（参照 develop-6.1 rockchip_drm_vop2.c 的 vop2_scale_factor）：
//   放大 ((源 − 1) << 16) / (目标 − 1)，双线性缩小 ((源 − 1) << 12) / (目标 − 1)，初值逐次减 1，
//   直到「因子 × (目标 − 1)」右移 16 位（缩小为 12 位）小于「源 − 1」。
// 例：1920→3840 放大，初值 (1919 << 16) / 3839 = 0x7FF7，校验 0x7FF7 × 3839 >> 16 = 1918 < 1919，一步即停；
//     3840→1920 双线性缩小，初值 (3839 << 12) / 1919 = 0x2002，校验 0x2002 × 1919 >> 12 = 3838 < 3839，一步即停。
void
TestScaleFactor (void)
{
  Section("DSP-HDMI-VP scale factor");

  // 复制模式 design.md 的算例（1080p 与 4K 双向）
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1920u, 3840u) == 0x7FF7u,
        "1920 to 3840 up: 0x7FF7 ((1919 << 16) / 3839)");
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1080u, 2160u) == 0x7FF0u,
        "1080 to 2160 up: 0x7FF0 ((1079 << 16) / 2159)");
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 3840u, 1920u) == 0x2002u,
        "3840 to 1920 bilinear down: 0x2002 ((3839 << 12) / 1919)");
  // 2560×1440 与 1920×1080 双向（Pixio 的 1440p 与 Linkr 的 1080p）
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 2560u, 1920u) == 0x1556u,
        "2560 to 1920 bilinear down: 0x1556 ((2559 << 12) / 1919 = 5462, check 5462 x 1919 >> 12 = 2558 < 2559)");
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1920u, 2560u) == 0xBFF9u,
        "1920 to 2560 up: 0xBFF9 ((1919 << 16) / 2559 = 49145, check 49145 x 2559 >> 16 = 1918 < 1919)");
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 1440u, 1080u) == 0x1556u,
        "1440 to 1080 bilinear down: 0x1556 ((1439 << 12) / 1079 = 5462)");
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1080u, 1440u) == 0xBFF4u,
        "1080 to 1440 up: 0xBFF4 ((1079 << 16) / 1439 = 49140)");
  // 逐次减 1 的校准循环：1920→480 缩小的初值 (1919 << 12) / 479 = 0x401A，校验不过，减 1 到 0x4019 才停
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 1920u, 480u) == 0x4019u,
        "1920 to 480 bilinear down: 0x4019 (init 0x401A fails the check, one decrement)");
  // 不缩放与退化输入
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_NONE, 1920u, 1920u) == 0u, "mode none: 0");
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 0u, 1920u) == 0u &&
        RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 1920u, 0u) == 0u, "a zero size: 0");
  // 源只有 1 像素：「源 − 1」为 0，因子为 0（主线 vop2_scale_factor 对源小于 2 同样回 0）。校准循环不能进：
  // 判据「… < 0」恒不成立，因子会从 0 减 100 次回绕成 0xFFFFFF9C。期望值由脚本按改前与改后两种算式算出；
  // 模式与源宽高不一致的输入（缩小而源为 1）也回 0。
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1u, 4u) == 0u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1u, 8u) == 0u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1u, 2u) == 0u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 1u, 1u) == 0u,
        "a 1-pixel source: 0 (up to 4 = 0x%08X, up to 8, up to 2, down to 1), not 0xFFFFFF9C",
        RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1u, 4u));
  // 源 2 像素是校准循环的下界：放大到 8 得 (1 << 16) / 7 = 0x2492；缩小到 1（目标按 2 算）初值 0x1000，
  // 校验 0x1000 × 1 >> 12 = 1 不小于 1，减 1 到 0xFFF 才停。
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 2u, 8u) == 0x2492u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 2u, 1u) == 0xFFFu,
        "a 2-pixel source: up to 8 = 0x2492, down to 1 = 0xFFF (one decrement)");
}

// =====================================================================================================================
// DSP-HDMI-VP scale plan：缩放计划
// =====================================================================================================================
// 开发板上的组合（Linkr 最高 1920×1080、Pixio 最高 3840×2160，见复制模式 design.md 的"各目标的模式表"），
// 四种缩放双向各一例；目标矩形、因子、模式与隔行取档位按"缩放"一节的表逐项核对。
void
TestScalePlan (void)
{
  RKG_DISP_SCALE_PLAN P;

  Section("DSP-HDMI-VP scale plan");

  // ---- 1080p 源到 4K 目标：IDENTITY 拒、CENTERED 居中不缩放、STRETCHED 与 ARCMAX 都是 2 倍放大 ----
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_OK && P.DstX == 0u && P.DstY == 0u && P.DstW == 1920u && P.DstH == 1080u &&
            P.FactorX == 0u && P.FactorY == 0u && P.ModeX == RKG_DISP_SCALE_MODE_NONE &&
            P.ModeY == RKG_DISP_SCALE_MODE_NONE && P.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "identity 1:1: rect (0,0,1920,1080), factors 0, no skip");
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 3840u, 2160u, &P) ==
            RKG_DISP_SCALE_REJ_MISMATCH,
        "identity with different sizes: rejected (%s)", RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_CENTERED, 1920u, 1080u, 3840u, 2160u, &P) ==
            RKG_DISP_SCALE_OK && P.DstX == 960u && P.DstY == 540u && P.DstW == 1920u && P.DstH == 1080u &&
            P.FactorX == 0u && P.FactorY == 0u && P.ModeX == RKG_DISP_SCALE_MODE_NONE,
        "centered 1080p on 4k: rect (960,540,1920,1080), no scaling");
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 3840u, 2160u, &P) ==
            RKG_DISP_SCALE_OK && P.DstX == 0u && P.DstY == 0u && P.DstW == 3840u && P.DstH == 2160u &&
            P.FactorX == 0x7FF7u && P.FactorY == 0x7FF0u && P.ModeX == RKG_DISP_SCALE_MODE_UP &&
            P.ModeY == RKG_DISP_SCALE_MODE_UP && P.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "stretched 1080p to 4k: rect (0,0,3840,2160), factors 0x7FF7/0x7FF0, up both axes");
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 1920u, 1080u, 3840u, 2160u, &P) ==
            RKG_DISP_SCALE_OK && P.DstW == 3840u && P.DstH == 2160u && P.FactorX == 0x7FF7u && P.FactorY == 0x7FF0u,
        "aspect max 1080p to 4k (16:9): the same full rect and factors as stretched");

  // ---- 4K 源到 1080p 目标：IDENTITY 与 CENTERED 都拒（源大于目标），STRETCHED 与 ARCMAX 竖向隔 1 行取 ----
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 3840u, 2160u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_REJ_MISMATCH &&
        RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_CENTERED, 3840u, 2160u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_REJ_MISMATCH,
        "4k source to 1080p target: identity and centered both rejected (the source is larger)");
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 3840u, 2160u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_OK && P.DstW == 1920u && P.DstH == 1080u && P.FactorX == 0x2002u && P.FactorY == 0u &&
            P.ModeX == RKG_DISP_SCALE_MODE_DOWN && P.ModeY == RKG_DISP_SCALE_MODE_NONE &&
            P.Skip == RKG_DISP_SCALE_SKIP_2,
        "stretched 4k to 1080p: x factor 0x2002 (down), y skips one row then has no scaling");
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 3840u, 2160u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_OK && P.DstW == 1920u && P.DstH == 1080u && P.FactorX == 0x2002u && P.Skip == RKG_DISP_SCALE_SKIP_2,
        "aspect max 4k to 1080p (16:9): the same rect, factor and skip as stretched");
  // ---- 竖向隔 3 行取的档位在选档时记下：源高 1050 不是 4 的倍数，1050 >> 2 = 262，262 × 4 = 1048 ≠ 1050，从移位后
  //      的高度反推会记成隔 1 行取，而因子按 262 算（硬件只显示上半部分）。参考在选档分支里置 ygt4 ----
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1680u, 1050u, 1680u, 262u, &P) ==
            RKG_DISP_SCALE_OK && P.DstH == 262u && P.Skip == RKG_DISP_SCALE_SKIP_4 &&
            P.ModeY == RKG_DISP_SCALE_MODE_NONE && P.FactorY == 0u,
        "source height 1050 to target 262: skip 4 (every fourth row), y factor from 262 rows = no scaling (skip %u)",
        P.Skip);
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 1920u, 270u, &P) ==
            RKG_DISP_SCALE_OK && P.Skip == RKG_DISP_SCALE_SKIP_4 &&
        RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1680u, 1050u, 1680u, 524u, &P) ==
            RKG_DISP_SCALE_OK && P.Skip == RKG_DISP_SCALE_SKIP_2,
        "1080 to 270 skips 4 as before; 1050 to 524 (2.004x) skips 2");

  // ---- 2560×1440 到 1920×1080 的 ARCMAX：两轴都是缩小，不隔行取（1440 不到 1080 的 2 倍）----
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 2560u, 1440u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_OK && P.DstX == 0u && P.DstY == 0u && P.DstW == 1920u && P.DstH == 1080u &&
            P.FactorX == 0x1556u && P.FactorY == 0x1556u && P.ModeX == RKG_DISP_SCALE_MODE_DOWN &&
            P.ModeY == RKG_DISP_SCALE_MODE_DOWN && P.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "aspect max 1440p to 1080p: rect (0,0,1920,1080), 0x1556 both axes (down, bilinear)");

  // ---- 源宽高比不同时的居中与偶数取整：1366×768 放进 1920×1080，高按源比缩到偶数 1078、竖向居中 ----
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 1366u, 768u, 1920u, 1080u, &P) ==
            RKG_DISP_SCALE_OK && P.DstX == 0u && P.DstY == 1u && P.DstW == 1920u && P.DstH == 1078u &&
            P.FactorX == 0xB618u && P.FactorY == 0xB650u && P.ModeX == RKG_DISP_SCALE_MODE_UP,
        "aspect max 1366x768 to 1080p: rect (0,1,1920,1078) (even height, centered), factors 0xB618/0xB650");

  // ---- 拒绝：倍率超窗口类别的上限、源宽超 4096、Esmart 横向缩小时宽为奇数 ----
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1600u, 900u, 320u, 180u, &P) ==
            RKG_DISP_SCALE_REJ_LIMIT,
        "cluster 5x shrink: rejected (%s)", RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1800u, 900u, 200u, 100u, &P) ==
            RKG_DISP_SCALE_REJ_LIMIT,
        "esmart 9x shrink: rejected (%s)", RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 100u, 100u, 401u, 401u, &P) ==
            RKG_DISP_SCALE_REJ_LIMIT,
        "cluster 4.01x stretch: rejected (%s); the 4x limit itself is ok (1600x900 to 320x180 fails first)",
        RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 4098u, 2160u, 4098u, 2160u, &P) ==
            RKG_DISP_SCALE_REJ_SRCW,
        "source width 4098: rejected (%s)", RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1921u, 1080u, 960u, 540u, &P) ==
            RKG_DISP_SCALE_REJ_ODD,
        "esmart downscale with an odd source width 1921: rejected (%s)", RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 961u, 540u, &P) ==
            RKG_DISP_SCALE_REJ_ODD,
        "esmart downscale with an odd target width 961: rejected (%s)", RkgDispCalcScaleName(P.Result));
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1921u, 1080u, 960u, 540u, &P) ==
            RKG_DISP_SCALE_OK,
        "cluster downscale with an odd width: allowed (the even-width rule is esmart only)");
  // 参数与取值
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 0u, 1080u, 960u, 540u, &P) ==
            RKG_DISP_SCALE_REJ_PARAM &&
        RkgDispCalcScalePlan(2u, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 960u, 540u, &P) == RKG_DISP_SCALE_REJ_PARAM &&
        RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, 5u, 1920u, 1080u, 960u, 540u, &P) == RKG_DISP_SCALE_REJ_PARAM &&
        RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 1920u, 1080u, NULL) ==
            RKG_DISP_SCALE_REJ_PARAM,
        "a zero size, a bad window class, a bad scaling (custom = 5) and a null out: bad parameter");
}

// =====================================================================================================================
// DSP-HDMI-VP scale support：缩放支持位
// =====================================================================================================================
// 五位与 d3dkmdt.h 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING_SUPPORT 对应（Identity、Centered、Stretched、
// AspectRatioCenteredMax、Custom）；本驱动不报 CUSTOM。每种缩放都经 RkgDispCalcScalePlan 判可行。
void
TestScaleSupport (void)
{
  Section("DSP-HDMI-VP scale support");

  Check(RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_ESMART, 0u, 0u, 0u, 0u) ==
            (RKG_DISP_SCALE_SUP_IDENTITY | RKG_DISP_SCALE_SUP_CENTERED | RKG_DISP_SCALE_SUP_STRETCHED |
             RKG_DISP_SCALE_SUP_ARCENTEREDMAX),
        "nothing pinned: the four kinds the driver can do (custom never)");
  Check(RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_SUP_IDENTITY,
        "equal sizes: identity only (centered / stretched / max need different sizes)");
  // 宽高比相同、尺寸不同：WDK 要求只报 Stretched 与 Centered（using-aspect-ratio-and-custom-scaling-modes.md:43）
  Check(RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u) ==
            (RKG_DISP_SCALE_SUP_CENTERED | RKG_DISP_SCALE_SUP_STRETCHED),
        "1080p source on a 4k target (same aspect ratio): centered and stretched only, no aspect max");
  Check(RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_ESMART, 3840u, 2160u, 1920u, 1080u) == RKG_DISP_SCALE_SUP_STRETCHED,
        "4k source on a 1080p target (same aspect ratio): stretched only (centered needs a smaller source, no aspect max)");
  Check(RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_CLUSTER, 1600u, 900u, 320u, 180u) == 0u,
        "cluster with a 5x ratio: no kind is supported");
  Check(RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 961u, 540u) == RKG_DISP_SCALE_SUP_ARCENTEREDMAX,
        "esmart with an odd target width in a downscale: only aspect max (centered needs a smaller source, "
        "stretched hits the even-width rule)");
}

// =====================================================================================================================
// DSP-HDMI-VP scaled writes：带缩放的窗口写表
// =====================================================================================================================
// 源与几何取开发板实测的组合：3840×2160 与 1920×1080 是 Pixio 与 Linkr 的最高模式，行距 15360 / 7680。
// 期望值按"缩放"一节的写表规则逐项算：ACT_INFO = 源宽高、DSP_INFO/DSP_ST = 目标矩形、
// SCL_FACTOR_YRGB = 两轴因子、SCL_CTRL 每轴 0x4/0x5/0x6、隔行取位并进 WIN_EN 那一笔。
void
TestScaleWrites (void)
{
  RKG_DISP_WIN_GEOM  Geom;
  RKG_DISP_WIN_WRITE W[12];
  uint32_t           R;

  Section("DSP-HDMI-VP scaled writes");

  // ---- 4K 源缩到 1080p 目标：x 因子 0x2002（缩小）、y 隔 1 行取后不缩放，SCL_CTRL 0x46、GT2 并进 WIN_EN ----
  Geom.SrcW = 3840u;
  Geom.SrcH = 2160u;
  Geom.Pitch = 15360u;
  Geom.DstW = 1920u;
  Geom.DstH = 1080u;
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, Geom.SrcW, Geom.SrcH, Geom.DstW,
                             Geom.DstH, &Geom.Plan) == RKG_DISP_SCALE_OK, "4k to 1080p: the plan is ok");
  memset(W, 0, sizeof(W));
  R = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u);
  Check(R == RKG_DISP_LAYER_WRITES && W[0].Val == 0x00002002u && W[1].Val == 0x46u &&
            W[6].Val == 0x086F0EFFu && W[7].Val == 0x0437077Fu && W[8].Val == 0u && W[4].Val == 3840u &&
            W[9].Mask == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2) &&
            W[9].Val == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2),
        "4k to 1080p stretched: factor 0x%08X, ctrl 0x%02X, act 0x%08X, dsp 0x%08X, dsp_st 0x%08X, vir %u, "
        "win_en + gt2 0x%08X",
        W[0].Val, W[1].Val, W[6].Val, W[7].Val, W[8].Val, W[4].Val, W[9].Val);

  // ---- 1080p 源放到 4K 目标：两轴放大 0x7FF7 / 0x7FF0，SCL_CTRL 0x55，不隔行取 ----
  Geom.SrcW = 1920u;
  Geom.SrcH = 1080u;
  Geom.Pitch = 7680u;
  Geom.DstW = 3840u;
  Geom.DstH = 2160u;
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, Geom.SrcW, Geom.SrcH, Geom.DstW,
                             Geom.DstH, &Geom.Plan) == RKG_DISP_SCALE_OK, "1080p to 4k: the plan is ok");
  memset(W, 0, sizeof(W));
  R = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u);
  Check(R == RKG_DISP_LAYER_WRITES && W[0].Val == 0x7FF07FF7u && W[1].Val == 0x55u &&
            W[6].Val == 0x0437077Fu && W[7].Val == 0x086F0EFFu && W[8].Val == 0u &&
            W[9].Mask == RKG_DISP_LAYER_WIN_EN && W[9].Val == RKG_DISP_LAYER_WIN_EN,
        "1080p to 4k stretched: factor 0x%08X, ctrl 0x%02X, act 0x%08X, dsp 0x%08X, win_en plain (no skip)",
        W[0].Val, W[1].Val, W[6].Val, W[7].Val, W[9].Val);

  // ---- 1080p 源居中放到 4K 目标：不缩放，DSP_ST 是目标矩形左上角 (960, 540) ----
  Geom.SrcW = 1920u;
  Geom.SrcH = 1080u;
  Geom.Pitch = 7680u;
  Geom.DstW = 3840u;
  Geom.DstH = 2160u;
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_CENTERED, Geom.SrcW, Geom.SrcH, Geom.DstW,
                             Geom.DstH, &Geom.Plan) == RKG_DISP_SCALE_OK, "1080p centered on 4k: the plan is ok");
  memset(W, 0, sizeof(W));
  R = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u);
  Check(R == RKG_DISP_LAYER_WRITES && W[0].Val == 0u && W[1].Val == 0x44u && W[6].Val == 0x0437077Fu &&
            W[7].Val == 0x0437077Fu && W[8].Val == 0x021C03C0u,
        "1080p centered on 4k: no scaling, dsp_st 0x%08X ((540 << 16) | 960)", W[8].Val);

  // ---- 1 像素宽的源：横向放大的因子是 0，SCL_FACTOR_YRGB 的高 16 位只有竖向因子 ----
  // 期望值由脚本算出。改前横向因子是 0xFFFFFF9C，整字写成 0xFFFFFF9C：低 16 位 0xFF9C，高 16 位盖成 0xFFFF。
  // 1×1080 拉伸到 4×1080：横向放大、竖向不缩放，SCL_FACTOR_YRGB 0、SCL_CTRL 0x45。
  Geom.SrcW = 1u;
  Geom.SrcH = 1080u;
  Geom.Pitch = 64u;
  Geom.DstW = 4u;
  Geom.DstH = 1080u;
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, Geom.SrcW, Geom.SrcH, Geom.DstW,
                             Geom.DstH, &Geom.Plan) == RKG_DISP_SCALE_OK &&
            Geom.Plan.FactorX == 0u && Geom.Plan.FactorY == 0u && Geom.Plan.ModeX == RKG_DISP_SCALE_MODE_UP &&
            Geom.Plan.ModeY == RKG_DISP_SCALE_MODE_NONE,
        "1x1080 to 4x1080: the plan is ok, factors 0x%08X / 0x%08X, x up, y none", Geom.Plan.FactorX,
        Geom.Plan.FactorY);
  memset(W, 0, sizeof(W));
  R = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u);
  Check(R == RKG_DISP_LAYER_WRITES && W[0].Val == 0u && W[1].Val == 0x45u && W[6].Val == 0x04370000u &&
            W[7].Val == 0x04370003u,
        "1x1080 to 4x1080 stretched: factor 0x%08X (not 0xFFFFFF9C), ctrl 0x%02X, act 0x%08X, dsp 0x%08X",
        W[0].Val, W[1].Val, W[6].Val, W[7].Val);
  // 1×2 拉伸到 8×8：两轴都放大，竖向因子 0x2492 原样留在高 16 位，整字 0x24920000、SCL_CTRL 0x55。
  Geom.SrcW = 1u;
  Geom.SrcH = 2u;
  Geom.Pitch = 64u;
  Geom.DstW = 8u;
  Geom.DstH = 8u;
  Check(RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, Geom.SrcW, Geom.SrcH, Geom.DstW,
                             Geom.DstH, &Geom.Plan) == RKG_DISP_SCALE_OK,
        "1x2 to 8x8: the plan is ok");
  memset(W, 0, sizeof(W));
  R = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &Geom, W, 12u);
  Check(R == RKG_DISP_LAYER_WRITES && W[0].Val == 0x24920000u && W[1].Val == 0x55u && W[6].Val == 0x00010000u &&
            W[7].Val == 0x00070007u,
        "1x2 to 8x8 stretched: factor 0x%08X (y 0x2492 kept in [31:16], x 0), ctrl 0x%02X, act 0x%08X, dsp 0x%08X",
        W[0].Val, W[1].Val, W[6].Val, W[7].Val);
}

// =====================================================================================================================
// DSP-HDMI-VP post region：后处理区与 LINE_FLAG 按模式算
// =====================================================================================================================
// 后处理 1:1 的两笔值等于时序寄存器 HACT_ST_END / VACT_ST_END 的整字，LINE_FLAG 的 NUM0 = 场有效结束行。
// 1080p60 的两笔与 LINE_FLAG 取固定常量；720p60 与 Pixio 2560×1440
// 用 D15 / D20 同一组模式输入，值与两节的时序字对照。
void
TestPostRegion (void)
{
  RKG_DISP_EDID_MODE M;
  RKG_DISP_BASE_WRITE W[5];
  uint32_t            Hact;
  uint32_t            Vact;
  uint32_t            Bad;
  uint32_t            i;

  Section("DSP-HDMI-VP post region");

  // ---- 1080p60（VIC 16）：旧实现的 0xD34 / 0xD38 / LINE_FLAG 常量 ----------------------------------------------
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Hact = Vact = 0;
  Check(RkgDispCalcPostRegion(&M, &Hact, &Vact, NULL) == 1u && Hact == 0x00C00840u && Vact == 0x00290461u,
        "1080p60: post_hact 0x00c00840, post_vact 0x00290461 = the old constants");
  Check(RkgDispCalcLineFlag(Vact, 0u) == 0x00000461u, "1080p60: line_flag num0 1121 = 0x461 (vact end)");

  // ---- 与 RkgDispCalcVpTiming 的两个时序字同源：1080p60、720p60、Pixio 2560×1440 三组 -------------------------
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 5u &&
        RkgDispCalcPostRegion(&M, &Hact, &Vact, NULL) == 1u && W[1].Val == Hact && W[3].Val == Vact,
        "1080p60: post values equal the HACT_ST_END / VACT_ST_END words the timing table writes");

  M = VpMode(74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 4u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 5u &&
        RkgDispCalcPostRegion(&M, &Hact, &Vact, NULL) == 1u && Hact == 0x01040604u && Vact == 0x001902E9u &&
        W[1].Val == Hact && W[3].Val == Vact,
        "720p60: post 0x01040604 / 0x001902e9, equal to the timing table");
  Check(RkgDispCalcLineFlag(Vact, 0u) == 0x000002E9u, "720p60: line_flag num0 745 = 0x2e9");

  // Pixio PX27U Wave 的 2560×1440@60（test/edid_test.c 的 TestS3dEdid）：行 2560/2608/2640/2720，场 1440/1443/1448/1481
  M = VpMode(241700u, 2560u, 2608u, 2640u, 2720u, 1440u, 1443u, 1448u, 1481u, 1u, 0u, 0u);
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &M, 8u, W, 5u, NULL, NULL) == 5u &&
        RkgDispCalcPostRegion(&M, &Hact, &Vact, NULL) == 1u && Hact == 0x00700A70u && Vact == 0x002605C6u &&
        W[1].Val == Hact && W[3].Val == Vact,
        "2560x1440 (pixio): post 0x00700a70 / 0x002605c6, equal to the timing table");
  Check(RkgDispCalcLineFlag(Vact, 0u) == 0x000005C6u, "2560x1440 (pixio): line_flag num0 1478 = 0x5c6");

  // ---- LINE_FLAG 只取低 13 位：高位的下一场比较值保留给调用方的读改写 ------------------------------------------
  Check(RkgDispCalcLineFlag(0xFFFF0461u, 0u) == 0x00000461u && RkgDispCalcLineFlag(0u, 0u) == 0u,
        "line_flag masks to num0 (0x1fff): 0xffff0461 -> 0x461, 0 -> 0");

  // ---- 出参可空：只判能不能用 ---------------------------------------------------------------------------------
  Hact = Vact = 0xFFFFFFFFu;
  Check(RkgDispCalcPostRegion(&M, &Hact, NULL, NULL) == 1u && Hact == 0x00700A70u,
        "NULL post_vact out: the requested word is still filled");
  Check(RkgDispCalcPostRegion(&M, NULL, NULL, NULL) == 1u, "NULL both outs: still 1");

  // ---- 拒绝：空模式、几何为 0、同步宽度为 0、前肩为 0、总数不超过同步起点，出参全清 ----------------------------
  Hact = Vact = 0xFFFFFFFFu;
  Check(RkgDispCalcPostRegion(NULL, &Hact, &Vact, NULL) == 0u && Hact == 0u && Vact == 0u,
        "NULL mode: 0, both outs cleared");
  M = VpMode(148500u, 0u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcPostRegion(&M, NULL, NULL, NULL) == 0u, "hdisplay 0: 0");
  M = VpMode(148500u, 1920u, 2052u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcPostRegion(&M, NULL, NULL, NULL) == 0u, "hsync width 0: 0");
  M = VpMode(148500u, 1920u, 1920u, 1964u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcPostRegion(&M, NULL, NULL, NULL) == 0u, "front porch 0 (hsync_start == hdisplay): 0");
  M = VpMode(148500u, 1920u, 2008u, 2052u, 2008u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcPostRegion(&M, NULL, NULL, NULL) == 0u, "htotal <= hsync_start: 0");

  // 三组真实模式的值都落在 32 位范围内、时序列表同值（防御：主机与内核共用一份算式）
  Bad = 0;
  for (i = 0; i < 3u; i++) {
    if (W[i].Off >= RKG_DISP_VOP2_LEN) {
      Bad++;
    }
  }
  Check(Bad == 0, "the timing table offsets used above stay inside the vop2 window");
}

// =====================================================================================================================
// DSP-HDMI-P0SW snap：第一个口快照的项表与写回合入——逐项核对寄存器、掩码与写回顺序
// =====================================================================================================================
// 金标准（期望的偏移与掩码）的来源：
//   * PHY0 锁相环：EDK2 PhyRockchipSamsungHdptxHdmi.c:1158-1234 的八笔整字写与四处读改写（0x178 bit6 与 [3:0]、
//     0x190 bit3、0x1A4 [2:0]、0x218 的 [7:0]）；驱动侧同一份序列在 driver/dispout_hdptx.h 的 RkgDispHdptxPhyCmnPlan。
//   * 接口位：EDK2 Vop2Regs.h:33（RK3588_HDMI0_EN_SHIFT = 3）、:50（RK3588_HDMI_EDP0_MUX_SHIFT = 16）、
//     :91-94（HDMI_EDP0_DCLK_DIV_SHIFT = 16、PIXCLK_DIV_SHIFT = 18，即 DSP_IF_CTRL 的 [19:16]）。
//   * VP2：VP 基址 = 0x0C00 + 2 × 0x100 = 0x0E00（driver/dispout_regs.h 的 RKG_DISP_VOP2_VP_BASE）；LINE_FLAG 0x70 + VP × 4 与
//     BG_MIX_CTRL 0x6E0 + VP × 4（driver/dispout_regs.h 的 RKG_DISP_VOP2_VP_LINE_FLAG/RKG_DISP_VOP2_VP_BG_MIX）；OVL_LAYER_SEL 0x604、OVL_PORT_SEL 0x608
//     （driver/dispout_regs.h 的 RKG_DISP_VOP2_OVL_LAYER_SEL/RKG_DISP_VOP2_OVL_PORT_SEL）。槽 4～7 = [31:16]、VP2 的 mux = [11:8]、ESMART2/3 归属 = [31:28]。
//   * HDMI0：driver/dispout_hdmiqp.h 的偏移与掩码（第二个口已经访问过的那一批）。
//   * CLUSTER2/3 与混合器 4/5：dispout_mpo.h 的 RKG_DISP_MPO_CL_*（T7 打开写表的块内偏移与掩码）；
//     块基址 0x1400/0x1600 与混合器基址 0x650 + 号 × 0x10 在 dispout_calc.c 与 dispout_regs.h 各有出处，D30 与
//     D73 都按字面值核对。
// 真实输入（开发板上读到的原值，原样喂一遍）：
//   * OVL_LAYER_SEL 0x76543210、OVL_PORT_SEL 0xa5a47738：第二个口占槽 0～3、第一个口占槽 4～7，VP2 的 mux 7，
//     ESMART2 与 ESMART3 的归属都是 2，ESMART0 的归属是 1。
//   * VP2 的 PRE_SCAN_HTIMING 0x03F3002C 与 BG_MIX_CTRL 0x34000000（bg_dly 52）。
void
TestSnap (void)
{
  static const uint32_t kPhyOff[12] = { 0x144u, 0x154u, 0x164u, 0x168u, 0x178u, 0x190u,
                                        0x194u, 0x180u, 0x1A4u, 0x1B0u, 0x1C0u, 0x218u };
  static const uint32_t kPhyMask[12] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0000004Fu,
                                         0x00000008u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000007u, 0xFFFFFFFFu,
                                         0xFFFFFFFFu, 0x000000FFu };
  static const char *kPhyName[12] = { "mdiv", "mdiv_afc", "pdiv|refdiv", "sdiv", "sdm_en bit6 + [3:0]",
                                      "sdm_num_sign bit3", "sdm_num", "sdm_deno", "sdc_n [2:0]", "sdc_num",
                                      "sdc_deno", "pcg postdiv [7:4] + clk_sel [3:1] + clk_en" };
  static const uint32_t kIfOff[2] = { 0x02Cu, 0x028u };
  static const uint32_t kIfMask[2] = { 0x000F0000u, 0x00030008u };
  static const char *kIfName[2] = { "dsp_if_ctrl [19:16] hdmi0 div", "dsp_if_en bit3 en + [17:16] hdmi0 mux" };
  static const uint32_t kVp2Off[16] = { 0x0E00u, 0x0E0Cu, 0x0E2Cu, 0x0E30u, 0x0E34u, 0x0E38u, 0x0E3Cu, 0x0E40u,
                                        0x0E48u, 0x0E4Cu, 0x0E50u, 0x0E54u, 0x0078u, 0x0604u, 0x0608u, 0x06E8u };
  static const uint32_t kVp2Mask[16] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                         0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                         0xFFFFFFFFu, 0xFFFFFFFFu, 0x00001FFFu, 0xFFFF0000u, 0xF0000F00u, 0xFF000000u };
  static const char *kVp2Name[16] = { "dsp_ctrl (standby bit31)", "dsp_clk_ctrl", "dsp_bg", "pre_scan_htiming",
                                      "post_dsp_hact_info", "post_dsp_vact_info", "post_scl_factor_yrgb",
                                      "post_scl_ctrl", "htotal_hs_end", "hact_st_end", "vtotal_vs_end",
                                      "vact_st_end", "line_flag [12:0]", "ovl_layer_sel slots 4..7",
                                      "ovl_port_sel vp2 mux + esmart2/3 owner", "bg_mix_ctrl bg_dly [31:24]" };
  static const uint32_t kHdmiOff[11] = { 0x864u, 0x8E0u, 0x968u, 0xA9Cu, 0xAA8u, 0xAACu,
                                         0xBE0u, 0xBE4u, 0xBE8u, 0xBECu, 0xBF0u };
  static const uint32_t kHdmiMask[11] = { 0x00000300u, 0x00000001u, 0x00000010u, 0x00001000u, 0x0002B10Eu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu };
  static const char *kHdmiName[11] = { "fc_config9 keepout_rekey_cfg", "hdcp2logic_config0 bypass",
                                       "link_config0 opmode_dvi", "pkt_config1 avi_fieldrate",
                                       "pkt_en avi/vsi/gcp/drmi + audio packets",
                                       "pkt_control0 avmute", "pkt_avi_contents0", "pkt_avi_contents1",
                                       "pkt_avi_contents2", "pkt_avi_contents3", "pkt_avi_contents4" };
  // 每个 Cluster 的 10 项（块内偏移与掩码 = 打开写表的那几笔，CTRL0 两笔并成一项）。
  // 掩码与 driver/dispout_mpo.h 的 RKG_DISP_MPO_CL_* 同源：CTRL0 格式 [5:1] + 使能 bit0 + RB 交换 bit14，
  // CTRL1 [15:12] 缩放模式与 bit28/29 隔行取位，CTRL2 读通道号 [8:5]/[3:0]，CLUSTER_CTRL bit0 使能、bit1 AFBC、
  // [7:4] 行缓冲、bit13 总线。
  // YRGB_MST（0x1410/0x1610）不在表里：写回关掉窗口，地址与 ESMART2 的 MST 同理不进快照。
  static const uint32_t kClOff[10] = { 0x0000u, 0x0004u, 0x0008u, 0x0018u, 0x0020u, 0x0024u, 0x0028u, 0x0030u,
                                       0x003Cu, 0x0100u };
  static const uint32_t kClMask[10] = { 0x0000403Fu, 0x3000F000u, 0x000001EFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                        0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x000020F3u };
  static const char *kClName[10] = { "ctrl0 fmt + enable + rb swap", "ctrl1 scale modes + skip bits", "ctrl2 read ids",
                                     "vir (pitch)", "act_info", "dsp_info", "dsp_st (position)", "scl_factor",
                                     "transform_offset (linear 0)", "cluster_ctrl enable + afbc + linebuf + bus" };
  RKG_DISP_SNAP_ITEM It;
  RKG_DISP_SNAP_ITEM Fwd;
  uint32_t           i;
  uint32_t           j;
  uint32_t           Prev;
  uint32_t           Bad;
  uint32_t           Merged;

  Section("DSP-HDMI-P0SW snap");
  // 先按开关为 0 核对 86 项；本节末尾再按开关为 1 核对多出的 3D 表控制项。
  RkgDispCalcSnapCtmSet(0u);

  // ---- 表的规模：86 项 = PHY 12 + IF 2 + VP2 16 + HDMI 11 + 窗口块 43（ESMART2 9 项、光标 6 项、
  // Cluster 2×10 项与混合器 8 项）+ GRF 2 项（第一个口的同步极性 VO1_GRF CON0 [6:5] 与颜色字段 CON3 [7:0]，表尾）----
  Check(RkgDispCalcSnapItemCount() == 86u && RKG_DISP_SNAP_ITEM_COUNT == 86u,
        "item count 86 = 12 phy + 2 if + 16 vp2 + 11 hdmi + 9 esmart2 + 6 cursor + 2x10 cluster + 8 mixer + 2 grf "
        "(got %u)",
        (unsigned)RkgDispCalcSnapItemCount());
  Check(RKG_DISP_SNAP_PHY_COUNT == 12u && RKG_DISP_SNAP_IF_COUNT == 2u && RKG_DISP_SNAP_VP2_COUNT == 16u &&
        RKG_DISP_SNAP_HDMI_COUNT == 11u && RKG_DISP_SNAP_WIN_COUNT == 43u && RKG_DISP_SNAP_WIN_ESMART2_COUNT == 9u &&
        RKG_DISP_SNAP_WIN_CURSOR_COUNT == 6u && RKG_DISP_SNAP_WIN_CLUSTER_COUNT == 10u &&
        RKG_DISP_SNAP_WIN_MIXER_COUNT == 8u && RKG_DISP_SNAP_GRF_COUNT == 2u,
        "block counts 12 / 2 / 16 / 11 / 43 / 2 (window block = 9 esmart2 + 6 cursor + 2x10 cluster + 8 mixer)");
  Check(RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_PHY) == 12u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_IF) == 2u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_VP2) == 16u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_HDMI) == 11u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_WIN) == 43u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_GRF) == 2u, "counted per block: 12 / 2 / 16 / 11 / 43 / 2");
  // 表尾的 GRF 项：第一个口的同步极性，hdmi0 在 VO1_GRF CON0 的 [6:5]
  // [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1716-1719]。
  Check(RkgDispCalcSnapItem(84u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_GRF && It.Slot == 0u && It.Off == 0u &&
        It.Mask == 0x60u && RkgDispCalcSnapRestoreItem(1u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_GRF &&
        It.Off == 0u && RkgDispCalcSnapCommitAfter(1u) == 0u,
        "forward 84 / restore 1 is the port 0 polarity vo1_grf con0 mask 0x60, not a shadow register");
  // 表尾第二项：第一个口的颜色格式与位深，VO1_GRF CON3 [7:0]（与 dispout_hdmiqp.h 端口 0 的 VoConOff 0x0C、
  // VoColorMask 0xFF 同值）。写回按快照值无条件还原：开发板实测第一个口切到 yuv422 后 vo_con 0x0c 读回
  // 0x00002e01（[3:0] = 1），固件一直 RGB 8 位时 [7:0] 是 0。
  Check(RkgDispCalcSnapItem(85u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_GRF && It.Slot == 1u && It.Off == 0x0Cu &&
        It.Mask == 0xFFu && RkgDispCalcSnapRestoreItem(0u, &It) == 1u && It.Off == 0x0Cu &&
        RkgDispCalcSnapCommitAfter(0u) == 0u,
        "forward 85 / restore 0 is the port 0 color field vo1_grf con3 mask 0xff (written back from the snapshot)");
  Check(RkgDispCalcSnapMerge(0x00002E01u, 0x00002E00u, 0xFFu) == 0x00002E00u &&
        RkgDispCalcSnapMerge(0x00002E61u, 0x00002E00u, 0xFFu) == 0x00002E00u,
        "board vo_con 0x00002e01 (yuv422) and a 10-bit yuv422 0x2e61 both go back to the firmware rgb 8 bit 0x2e00; the "
        "iomux bits [13:9] are outside the mask");
  Check(RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_COUNT) == 0u && RkgDispCalcSnapBlockCount(0xFFFFFFFFu) == 0u,
        "block count out of range: 0");

  // ---- PHY0 锁相环：12 项，逐项对偏移与掩码 ----
  for (i = 0; i < 12u; i++) {
    It.Block = 0xFFFFFFFFu;
    It.Slot = 0xFFFFFFFFu;
    It.Off = 0u;
    It.Mask = 0u;
    Check(RkgDispCalcSnapItem(i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_PHY && It.Slot == i &&
          It.Off == kPhyOff[i] && It.Mask == kPhyMask[i],
          "phy[%u] %s: got 0x%03x/0x%08x want 0x%03x/0x%08x", i, kPhyName[i], It.Off, It.Mask, kPhyOff[i],
          kPhyMask[i]);
  }
  // ---- VOP2 接口位：2 项，先 DSP_IF_CTRL 后 DSP_IF_EN（点亮顺序，driver/dispout_vop2.c 的 RkgDispVpLightUp）----
  for (i = 0; i < 2u; i++) {
    Check(RkgDispCalcSnapItem(12u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_IF && It.Slot == i &&
          It.Off == kIfOff[i] && It.Mask == kIfMask[i], "if[%u] %s: got 0x%03x/0x%08x want 0x%03x/0x%08x", i,
          kIfName[i], It.Off, It.Mask, kIfOff[i], kIfMask[i]);
  }
  // ---- VP2：16 项，逐项对偏移与掩码 ----
  for (i = 0; i < 16u; i++) {
    Check(RkgDispCalcSnapItem(14u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Slot == i &&
          It.Off == kVp2Off[i] && It.Mask == kVp2Mask[i],
          "vp2[%u] %s: got 0x%03x/0x%08x want 0x%03x/0x%08x", i, kVp2Name[i], It.Off, It.Mask, kVp2Off[i],
          kVp2Mask[i]);
  }
  // ---- HDMI0 控制器：11 项，逐项对偏移与掩码 ----
  for (i = 0; i < 11u; i++) {
    Check(RkgDispCalcSnapItem(30u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Slot == i &&
          It.Off == kHdmiOff[i] && It.Mask == kHdmiMask[i],
          "hdmi[%u] %s: got 0x%03x/0x%08x want 0x%03x/0x%08x", i, kHdmiName[i], It.Off, It.Mask, kHdmiOff[i],
          kHdmiMask[i]);
  }
  // ---- CLUSTER2 与 CLUSTER3：各 10 项，正向下标 56～65 与 66～75，逐项对偏移与掩码 ----
  Check(RKG_DISP_SNAP_CLUSTER2 == 0x1400u && RKG_DISP_SNAP_CLUSTER3 == 0x1600u,
        "cluster block bases 0x%04x / 0x%04x = the window table entries for cluster2 and cluster3",
        RKG_DISP_SNAP_CLUSTER2, RKG_DISP_SNAP_CLUSTER3);
  for (i = 0; i < 10u; i++) {
    Check(RkgDispCalcSnapItem(56u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 15u + i &&
          It.Off == RKG_DISP_SNAP_CLUSTER2 + kClOff[i] && It.Mask == kClMask[i],
          "cluster2[%u] %s: got 0x%04x/0x%08x want 0x%04x/0x%08x", i, kClName[i], It.Off, It.Mask,
          RKG_DISP_SNAP_CLUSTER2 + kClOff[i], kClMask[i]);
    Check(RkgDispCalcSnapItem(66u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 25u + i &&
          It.Off == RKG_DISP_SNAP_CLUSTER3 + kClOff[i] && It.Mask == kClMask[i],
          "cluster3[%u] %s: got 0x%04x/0x%08x want 0x%04x/0x%08x", i, kClName[i], It.Off, It.Mask,
          RKG_DISP_SNAP_CLUSTER3 + kClOff[i], kClMask[i]);
  }
  // ---- 混合器 4（0x690）与 5（0x6A0）的四个 Alpha：正向下标 76～83，整字 ----
  Check(RKG_DISP_SNAP_MIXER4 == 0x690u && RKG_DISP_SNAP_MIXER5 == 0x6A0u,
        "mixer alpha bases 0x%03x / 0x%03x = 0x650 + mixer number x 0x10 (slots 5 and 6 in state A)",
        RKG_DISP_SNAP_MIXER4, RKG_DISP_SNAP_MIXER5);
  for (i = 0; i < 4u; i++) {
    Check(RkgDispCalcSnapItem(76u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 35u + i &&
          It.Off == RKG_DISP_SNAP_MIXER4 + 4u * i && It.Mask == 0xFFFFFFFFu,
          "mixer4[%u]: got 0x%03x/0x%08x want 0x%03x/full", i, It.Off, It.Mask, RKG_DISP_SNAP_MIXER4 + 4u * i);
    Check(RkgDispCalcSnapItem(80u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 39u + i &&
          It.Off == RKG_DISP_SNAP_MIXER5 + 4u * i && It.Mask == 0xFFFFFFFFu,
          "mixer5[%u]: got 0x%03x/0x%08x want 0x%03x/full", i, It.Off, It.Mask, RKG_DISP_SNAP_MIXER5 + 4u * i);
  }
  // 两个 Cluster 的 YRGB_MST（0x1410、0x1610）不在表里，与 ESMART2 的 MST 同一理由。
  Bad = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    (void)RkgDispCalcSnapItem(i, &It);
    if (It.Off == 0x1410u || It.Off == 0x1610u) {
      Bad++;
    }
  }
  // 快照与写回覆盖音频包使能：PKTSCHED_PKT_EN 那一项的掩码含 ACR bit1、音频采样包 bit2、音频元数据包 bit8 与
  // 音频信息帧 bit15，原有的 AVI bit13、VSI bit12、GCP bit3 与 DRM 信息帧 bit17 一位不少；项数仍是 86。
  Check(RkgDispCalcSnapItem(34u, &It) == 1u && It.Off == 0xAA8u && It.Mask == 0x0002B10Eu &&
        (It.Mask & ((1u << 1) | (1u << 2) | (1u << 8) | (1u << 15))) == 0x00008106u &&
        (It.Mask & ((1u << 3) | (1u << 12) | (1u << 13))) == 0x00003008u,
        "pkt_en mask 0x%08x covers audio acr/auds/amd/audi (bits 1/2/8/15) and keeps avi/vsi/gcp (bits 3/12/13)",
        It.Mask);
  Check(RkgDispCalcSnapItemCount() == 86u,
        "the audio packet-enable bits widen the mask only: the snapshot still has 86 items");

  Check(Bad == 0u, "neither cluster yrgb_mst 0x1410 nor 0x1610 is in the table (the write back closes the window)");
  // 写回顺序：两个 Cluster 的 CTRL0（含使能位）都先于 ESMART2 的第一项（restore 下标 65 = 0x1C00）。
  Check(RkgDispCalcSnapRestoreItem(58u, &It) == 1u && It.Off == RKG_DISP_SNAP_CLUSTER2 &&
        RkgDispCalcSnapRestoreItem(48u, &It) == 1u && It.Off == RKG_DISP_SNAP_CLUSTER3,
        "restore order: cluster2 ctrl0 (restore 58) and cluster3 ctrl0 (restore 48) both come before esmart2");

  // ---- 块顺序：PHY → IF → VP2 → HDMI，不回头；块内槽号从 0 起逐 1 ----
  Bad = 0u;
  Prev = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    (void)RkgDispCalcSnapItem(i, &It);
    if (i != 0u && It.Block < Prev) {
      Bad++;
    }
    Prev = It.Block;
  }
  Check(Bad == 0u, "blocks run in order phy -> if -> vp2 -> hdmi -> esmart2 and never back (violations %u)", Bad);
  Bad = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    (void)RkgDispCalcSnapItem(i, &It);
    if (It.Slot != (i >= 84u ? i - 84u
                             : (i >= 41u ? i - 41u
                                         : (i >= 30u ? i - 30u : (i >= 14u ? i - 14u : (i >= 12u ? i - 12u : i)))))) {
      Bad++;
    }
  }
  Check(Bad == 0u, "slot numbers restart at 0 for every block and step by 1 (violations %u)", Bad);

  // ---- 写回顺序：按点亮因果序排块 GRF(0..1) → VP2(2..17) → IF(18..19) → HDMI(20..30) → 窗口块(31..73) → PHY(74..85)，块内保持原倒序 ----
  Bad = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t RestIdx = (i >= 84u) ? (85u - i)
                                  : ((i >= 41u) ? (114u - i)
                                                : ((i >= 30u) ? (60u - i) : ((i >= 12u) ? (31u - i) : (85u - i))));

    (void)RkgDispCalcSnapItem(i, &Fwd);
    if (RkgDispCalcSnapRestoreItem(RestIdx, &It) != 1u || It.Block != Fwd.Block ||
        It.Slot != Fwd.Slot || It.Off != Fwd.Off || It.Mask != Fwd.Mask) {
      Bad++;
    }
  }
  Check(Bad == 0u, "every block reverses internally in causal block order grf -> vp2 -> if -> hdmi -> win -> phy (violations %u)", Bad);
  Check(RkgDispCalcSnapRestoreItem(2u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Slot == 15u &&
        It.Off == 0x6E8u, "after the two grf items, restore writes vp2 from slot 15 down (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(18u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_IF && It.Slot == 1u &&
        It.Off == 0x028u, "then the interface bits, enable first (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(20u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Slot == 10u &&
        It.Off == 0xBF0u, "then the hdmi items from the last one (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(31u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 42u &&
        It.Off == 0x6ACu, "then the window block from the last mixer5 alpha (0x6AC) (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(38u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 35u &&
        It.Off == 0x690u, "then the mixer4 alphas (restore 35..38, first 0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(39u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 34u &&
        It.Off == 0x1700u, "then cluster3 from cluster_ctrl (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(48u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 25u &&
        It.Off == 0x1600u, "cluster3 ctrl0 (enable bit) is restore 48 (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(49u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 24u &&
        It.Off == 0x1500u, "then cluster2 from cluster_ctrl (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(58u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 15u &&
        It.Off == 0x1400u, "cluster2 ctrl0 (enable bit) is restore 58 (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(59u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 14u &&
        It.Off == 0x1E00u, "then the cursor items from esmart3 ctrl0 (0x%03x)", It.Off);
  Check(RkgDispCalcSnapRestoreItem(65u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 8u &&
        It.Off == 0x1C00u, "then the esmart2 items from ctrl0 (0x%03x): both clusters are closed before esmart2", It.Off);
  Check(RkgDispCalcSnapRestoreItem(85u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_PHY && It.Slot == 0u &&
        It.Off == 0x144u, "and the phy pll last of all (0x%03x)", It.Off);
  // 每个正向项在写回序列里正好出现一次（是倒序置换，不是只倒了一半）
  Bad = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    (void)RkgDispCalcSnapItem(i, &Fwd);
    j = 0u;
    while (j < RkgDispCalcSnapItemCount()) {
      (void)RkgDispCalcSnapRestoreItem(j, &It);
      if (It.Block == Fwd.Block && It.Slot == Fwd.Slot) {
        break;
      }
      j++;
    }
    if (j == RkgDispCalcSnapItemCount()) {
      Bad++;
    }
  }
  Check(Bad == 0u, "every forward item appears once in the restore sequence (missing %u)", Bad);

  // ---- 提交点：整张写回表发两笔 CFG_DONE：第 1 笔在 IF 末尾（唤醒 VP2），第 2 笔在 WIN 末尾（连同 FwScanPa） ----
  Bad = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    if (RkgDispCalcSnapCommitAfter(i) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 2u, "exactly two commit points in the restore sequence (got %u)", Bad);
  Check(RkgDispCalcSnapCommitAfter(19u) == 1u && RkgDispCalcSnapCommitAfter(73u) == 1u,
        "commit after restore index 19 (dsp_if_ctrl) and restore index 73 (esmart2 scl_factor)");
  Check(RkgDispCalcSnapRestoreItem(19u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_IF && It.Off == 0x02Cu &&
        RkgDispCalcSnapRestoreItem(73u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Off == 0x1C34u,
        "restore index 19 is dsp_if_ctrl 0x02C (wakes vp2) and restore index 73 is esmart2 scl_factor 0x1C34");
  Check(RkgDispCalcSnapRestoreItem(74u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_PHY,
        "restore index 74 is the first phy write");
  Check(RkgDispCalcSnapCommitAfter(18u) == 0u && RkgDispCalcSnapCommitAfter(20u) == 0u &&
        RkgDispCalcSnapCommitAfter(72u) == 0u && RkgDispCalcSnapCommitAfter(74u) == 0u &&
        RkgDispCalcSnapCommitAfter(86u) == 0u,
        "no commit inside the vp2 group, none in the hdmi or phy group, none out of range");
  Check(RkgDispCalcSnapCommitAfter(0u) == 0u && RkgDispCalcSnapCommitAfter(1u) == 0u &&
        RkgDispCalcSnapCommitAfter(48u) == 0u && RkgDispCalcSnapCommitAfter(58u) == 0u &&
        RkgDispCalcSnapCommitAfter(64u) == 0u && RkgDispCalcSnapCommitAfter(65u) == 0u,
        "no commit after the two grf items (0, 1), the cluster/mixer items (31..58), the cursor items (59..64) or the "
        "middle of esmart2 (65..72): the window block rides on the second cfg_done at index 73");

  // ---- 合入算式：只改本项覆盖的位 ----
  Check(RkgDispCalcSnapMerge(0x12345678u, 0xDEADBEEFu, 0xFFFFFFFFu) == 0xDEADBEEFu,
        "mask all: the whole word becomes the snapshot value");
  Check(RkgDispCalcSnapMerge(0x12345678u, 0xDEADBEEFu, 0u) == 0x12345678u, "mask 0: the current value is kept");
  Check(RkgDispCalcSnapMerge(0x12340010u, 0x0000000Fu, 0x000000FFu) == 0x1234000Fu,
        "phy 0x218 mask 0xFF: [7:0] restored, [31:8] kept");
  Check(RkgDispCalcSnapMerge(0x000000B0u, 0x00000040u, 0x0000004Fu) == 0x000000F0u,
        "phy 0x178 mask 0x4F: sdm_en bit6 from the snapshot, bit4 kept");

  // ---- 真实输入：板上 OVL_LAYER_SEL 0x76543210 与 OVL_PORT_SEL 0xa5a47738 ----
  // 第二个口在槽 0 放了自己的图层（ESMART0 的 id 2），写回只恢复第一个口的槽 4～7（0x7654），槽 0 那一位不动。
  Check(RkgDispCalcSnapMerge(0x76543212u, 0x76543210u, 0xFFFF0000u) == 0x76543212u,
        "board layer_sel 0x76543210: slots 4..7 restored to 0x7654, slot 0 of the other port keeps its 2");
  Check(((0x76543210u >> 16) & 0xFFFFu) == 0x7654u && ((0xA5A47738u >> 8) & 0xFu) == 7u &&
        ((0xA5A47738u >> 28) & 0xFu) == 0xAu,
        "board reads decode as: vp2 slots 4..7 = 0x7654, vp2 mux 7 in [11:8], esmart2/3 owner 2 in [31:28]");
  Merged = RkgDispCalcSnapMerge(0x35A47538u, 0xA5A47738u, 0xF0000F00u);
  Check(Merged == 0xA5A47738u, "board port_sel 0xa5a47738: vp2 mux 5 -> 7 and owner 3 -> 2 restored (got 0x%08x)",
        Merged);
  Check(((0xA5A47738u >> 24) & 0x3u) == 1u && ((Merged >> 24) & 0x3u) == 1u,
        "the other port's owner field [25:24] = 1 is outside the mask and survives the merge");

  // ---- 真实输入：VP2 的 PRE_SCAN_HTIMING 0x03F3002C 与 BG_MIX_CTRL 0x34000000 ----
  Check(RkgDispCalcSnapMerge(0x03ED002Cu, 0x03F3002Cu, 0xFFFFFFFFu) == 0x03F3002Cu,
        "board pre_scan_htiming 0x03F3002C: whole word restored over the driver's 0x03ED002C");
  Check(RkgDispCalcSnapMerge(0x2E000000u, 0x34000000u, 0xFF000000u) == 0x34000000u,
        "board bg_mix_ctrl 0x34000000 (bg_dly 52) restored, the other bits of that register kept");

  // ---- 读了会挂住总线的控制器偏移一个都不在表里，也不碰 CMU 守卫以下的偏移 ----
  Bad = 0u;
  for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    (void)RkgDispCalcSnapItem(i, &It);
    if (It.Block != RKG_DISP_SNAP_BLK_HDMI) {
      continue;
    }
    if (It.Off == 0x40u || It.Off == 0x148u || It.Off == 0x804u || It.Off == 0xECu || It.Off < 0xB0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "no hdmi item at 0x40 / 0x148 / 0x804 / 0xEC and none below 0xB0 (violations %u)", Bad);

  // ---- 越界与空指针：回 0，*Out 不动 ----
  It.Off = 0x11111111u;
  Check(RkgDispCalcSnapItem(86u, &It) == 0u && RkgDispCalcSnapRestoreItem(86u, &It) == 0u &&
        It.Off == 0x11111111u, "index 86 out of range: 0 and the out buffer is untouched");
  Check(RkgDispCalcSnapItem(0u, NULL) == 0u && RkgDispCalcSnapRestoreItem(0u, NULL) == 0u, "NULL out: 0");
  Check(RkgDispCalcSnapItem(40u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Off == 0xBF0u,
        "the last hdmi item is the fifth avi word 0xBF0 (forward 40)");
  Check(RkgDispCalcSnapItem(49u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Off == 0x1C00u,
        "the last esmart2 item is ctrl0 0x1C00 (forward 49, unchanged by the items after it)");
  Check(RkgDispCalcSnapItem(83u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Off == 0x6ACu,
        "the last window item is the last mixer5 alpha 0x6AC (forward 83)");

  // ---- ColorTransform = 1 时多一项 3D 表控制寄存器（VP2 块 +0x10，正向 30），写回时表一定关闭 ----
  // 开关为 0 时项数、下标与内容与起点逐项相同；为 1 时项数 87、HDMI、窗口与 GRF 块各后移一位。
  RkgDispCalcSnapCtmSet(1u);
  Check(RkgDispCalcSnapItemCount() == 87u && RKG_DISP_SNAP_ITEM_COUNT == 86u,
        "ColorTransform 1: item count 87 = the 86 baseline items + the 3D LUT control register (got %u)",
        (unsigned)RkgDispCalcSnapItemCount());
  Check(RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_VP2) == 17u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_HDMI) == 11u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_WIN) == 43u,
        "ColorTransform 1: vp2 17, hdmi 11, win 43");
  Check(RkgDispCalcSnapItem(30u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Slot == 16u &&
        It.Off == RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x10u && It.Off == 0xE10u && It.Mask == 0xFFFFFFFFu,
        "forward 30 is vp2 slot 16 at 0x%03x (the 3D LUT control register), whole word", It.Off);
  Check(RkgDispCalcSnapItem(31u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Slot == 0u &&
        It.Off == 0x864u, "forward 31 is the first hdmi item 0x864 (shifted by one)");
  // 窗口块整体后移一位：ESMART2 的 REGION0_CTRL（槽 3）从正向 44 变成 45。桌面换窗按块号与块内序号取这一项
  // （RkgDispCalcSnapFind），下标随开关与表的增删而变，不按它取。
  Check(RkgDispCalcSnapItem(45u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 3u &&
        It.Off == 0x1C10u,
        "forward 45 is win slot 3 (esmart2 region0_ctrl 0x%03x) when ColorTransform is 1; the desktop switch looks it "
        "up by block and slot, not by index", It.Off);
  Check(RkgDispCalcSnapRestoreItem(2u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Slot == 16u &&
        It.Off == 0xE10u, "restore 2 is the 3D LUT control register (forward 30)");
  Check(RkgDispCalcSnapRestoreItem(32u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 42u &&
        It.Off == 0x6ACu, "restore 32 is the last mixer5 alpha 0x6AC when ColorTransform is 1");
  Check(RkgDispCalcSnapCommitAfter(20u) == 1u && RkgDispCalcSnapCommitAfter(19u) == 0u &&
        RkgDispCalcSnapCommitAfter(74u) == 1u && RkgDispCalcSnapCommitAfter(73u) == 0u,
        "the two commit points move to restore 20 (dsp_if_ctrl) and restore 74 (esmart2 scl_factor)");
  // 写回值的清位（RkgDispCtmSnapCtrl）在 hosttest_ctm 的 C6 核对。
  // 真实输入：开发板实测的 VP2 DSP_CTRL 读回 0x0000000F 是另一项（0xE00），3D 表控制项（0xE10）不碰它。
  Check(RkgDispCalcSnapMerge(0x0000000Fu, 0x0000000Fu, 0xFFFFFFFFu) == 0x0000000Fu,
        "board dsp_ctrl 0x0000000F stays as it is; the 3D LUT control item is at 0xE10, not 0xE00");
  RkgDispCalcSnapCtmSet(0u);
  Check(RkgDispCalcSnapItemCount() == 86u && RkgDispCalcSnapItem(30u, &It) == 1u &&
        It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Slot == 0u && It.Off == 0x864u,
        "ColorTransform 0: back to 86 items, forward 30 is the first hdmi item again");
  Check(RkgDispCalcSnapRestoreItem(2u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Slot == 15u &&
        RkgDispCalcSnapRestoreItem(31u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 42u &&
        RkgDispCalcSnapCommitAfter(19u) == 1u && RkgDispCalcSnapCommitAfter(73u) == 1u,
        "ColorTransform 0: restore 2/31 and the commit points 19/73 are the baseline values");

  // ---- 按块号与块内序号取一项（RkgDispCalcSnapFind）----
  // 项表末尾追加 GRF 两项之后，"运行期表长 - 窗口块项数 + 3"的表尾算式取到窗口块槽 5，桌面换窗取不到
  // ESMART2 REGION0_CTRL 的基准，接管被跳过。偏移 0x1C10 是开发板实测值（接管日志"esmart2 region0_ctrl
  // 0x1c10"）；掩码是项表那一行的 FMT 位与 WIN_EN。用例末尾把开关恢复为 0。
  RkgDispCalcSnapCtmSet(0u);
  Check(RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN &&
        It.Slot == 3u && It.Off == 0x1C10u && It.Mask == (RKG_DISP_LAYER_FMT_MASK | RKG_DISP_LAYER_WIN_EN),
        "find (win, 3) with ColorTransform 0: esmart2 region0_ctrl 0x%03x mask 0x%08x (board offset 0x1c10)",
        It.Off, It.Mask);
  RkgDispCalcSnapCtmSet(1u);
  Check(RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN &&
        It.Slot == 3u && It.Off == 0x1C10u && It.Mask == (RKG_DISP_LAYER_FMT_MASK | RKG_DISP_LAYER_WIN_EN),
        "find (win, 3) with ColorTransform 1: one more item before the window block, the lookup still gives "
        "0x%03x", It.Off);
  Check(RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_GRF, 1u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_GRF &&
        It.Slot == 1u && It.Off == RKG_DISP_VO_GRF_CON3_OFF,
        "find (grf, 1) is the port 0 color field vo1_grf con3 at 0x%03x", It.Off);
  Check(RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 43u, &It) == 0u && RkgDispCalcSnapFind(99u, 0u, &It) == 0u &&
        RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, NULL) == 0u,
        "find misses: win slot 43 out of range, block 99 does not exist, NULL out -> 0");
  // 反例，锁住旧算式取错的事实：GRF 两项在表尾之后，按下标"表长 - 窗口块项数 + 3"取到的是窗口块槽 5
  // （ACT_INFO），不是 ESMART2 的 REGION0_CTRL；换窗按它比对偏移就回"快照没有这一项"。查单项一律按块号
  // 与块内序号（RkgDispCalcSnapFind），不用下标算式。
  Check(RkgDispCalcSnapItem(RkgDispCalcSnapItemCount() - RKG_DISP_SNAP_WIN_COUNT + 3u, &It) == 1u &&
        It.Off != 0x1C10u,
        "counterexample: the tail arithmetic count-win+3 gives win slot %u at 0x%03x, not esmart2 region0_ctrl "
        "0x1c10 (kept failing on purpose)", It.Slot, It.Off);
  RkgDispCalcSnapCtmSet(0u);
}

// =====================================================================================================================
// DSP-HDMI-VP window pitch：两个口桌面窗口的行距等于表面的行距
// =====================================================================================================================
// 系统给每个源分配的扫描缓冲按 256 字节对齐行距；宽不是 64 的倍数时比宽 × 4 多一截。开发板实测：
//   * 第一个口 1360x768@60：dwm 的翻页缓冲 "surf alloc … 1360x768 … pitch 5632"，窗口写的是 "layer 1360x768 pitch 5440"，
//     源模式报的 "stride 5440"；Linkr 截图横向斜条纹。720x576@50 与 720x480@60：表面 3072、窗口 2880。
//   * 第二个口 720x480@60："std alloc … 720x480 fmt 21 pitch 3072"、"commit: source 0 #2 720x480 stride 2880"、
//     "layer: window 2 port 1 plan: … mode 720x480 pitch 2880"。
// 驱动的走法：源模式报 RkgDispCalcPrimaryPitch(宽)；第一个口第 6 步按提交的行距写窗口；第二个口绑定按源提交的行距
// （RkgDispCalcLayerGeomPitch）；两个口的翻页每帧写整张窗口表，VIR 按送来的缓冲自己的行距写：缓冲按这个行距装得下
// 窗口时写整张表（RkgDispCalcDeskFlipPlan 回 TABLE），装不下时不动窗口（HOLD，原因 SHORT）。
static RKG_DISP_DESKFLIP_IN
T78FlipIn (uint32_t WinW, uint32_t WinH, uint32_t BufW, uint32_t BufH, uint32_t Pitch, uint64_t Len)
{
  RKG_DISP_DESKFLIP_IN In;

  memset(&In, 0, sizeof(In));
  In.WinW = WinW;
  In.WinH = WinH;
  In.Layout = 0u;
  In.BufW = BufW;
  In.BufH = BufH;
  In.Pitch = Pitch;
  In.Len = Len;
  return In;
}

void
TestWindowPitch (void)
{
  // 宽、高与开发板实测的表面行距（1366 没有上板，按同一条对齐规则：5464 取整到 5632）
  static const struct {
    uint32_t W;
    uint32_t H;
    uint32_t Surface;
  } kCases[] = {
    { 720u, 480u, 3072u },     // 开发板实测：第二个口 std alloc 与第一个口 720x480@60 的表面
    { 1360u, 768u, 5632u },    // 开发板实测：第一个口 1360x768@60 的 surf alloc
    { 1366u, 768u, 5632u },
    { 1920u, 1080u, 7680u },   // 开发板实测：1080p 的主表面与固件窗口
  };
  RKG_DISP_EDID_MODE M;
  RKG_DISP_WIN_WRITE W[RKG_DISP_LAYER_WRITES];
  RKG_DISP_DESKFLIP_IN In;
  uint64_t           Win;
  uint32_t           Why;
  uint32_t           Width;
  uint32_t           Height;
  uint32_t           Pitch;
  uint32_t           Hs;
  uint32_t           Span;
  uint32_t           Wp;
  uint32_t           I;

  Section("DSP-HDMI-VP window pitch");

  // ---- 源模式报的行距 = 分配的行距；四种宽度逐条核窗口的三条写入路径 --------------------------------------------
  for (I = 0u; I < sizeof(kCases) / sizeof(kCases[0]); I++) {
    uint32_t Stride = RkgDispCalcPrimaryPitch(kCases[I].W);

    Check(Stride == kCases[I].Surface, "width %u: the reported stride %u equals the surface pitch %u", kCases[I].W,
          Stride, kCases[I].Surface);
    // 第二个口：绑定按源提交的行距算几何，窗口写表的 VIR 是它的 32 位字数
    M = VpMode(27000u, (uint16_t)kCases[I].W, (uint16_t)(kCases[I].W + 16u), (uint16_t)(kCases[I].W + 78u),
               (uint16_t)(kCases[I].W + 138u), (uint16_t)kCases[I].H, (uint16_t)(kCases[I].H + 9u),
               (uint16_t)(kCases[I].H + 15u), (uint16_t)(kCases[I].H + 45u), 0u, 0u, 0u);
    Check(RkgDispCalcLayerGeomPitch(&M, Stride, &Width, &Height, &Pitch, &Hs, &Span) == 1u &&
              Pitch == kCases[I].Surface,
          "width %u: port 1 bind geometry pitch %u equals the surface pitch", kCases[I].W, Pitch);
    {
      RKG_DISP_WIN_GEOM GeomId;                // 1:1 的窗口几何

      RkgDispCalcGeomIdentity(Width, Height, Pitch, &GeomId);
      Check(RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, 0x10000000ull, &GeomId, W, RKG_DISP_LAYER_WRITES) ==
                RKG_DISP_LAYER_WRITES && W[4].Val * 4u == kCases[I].Surface,
            "width %u: port 1 bind window pitch %u (vir %u words) equals the surface pitch", kCases[I].W, Pitch,
            W[4].Val);
    }
    // 没有缓冲可看的几何也取分配的行距（模式核对用），不再是宽 × 4
    Check(RkgDispCalcLayerGeomPitch(&M, RkgDispCalcPrimaryPitch(kCases[I].W), NULL, NULL, &Pitch, NULL, NULL) == 1u &&
              Pitch == kCases[I].Surface,
          "width %u: the geometry without a buffer uses the allocation pitch %u", kCases[I].W, Pitch);
    // 第一个口第 6 步：窗口按提交的行距打包
    Win = RkgDispCalcPort0WinPack(kCases[I].W, kCases[I].H, Stride);
    (void)RkgDispCalcPort0WinUnpack(Win, NULL, NULL, &Wp);
    Check(Win != 0u && Wp == kCases[I].Surface, "width %u: port 0 step 6 window pitch %u equals the surface pitch",
          kCases[I].W, Wp);
    // 翻页：窗口描述还是宽 × 4（改动前写下的样子）时，送来分配行距的缓冲写整张表，VIR 按缓冲的行距、同一笔提交
    In = T78FlipIn(kCases[I].W, kCases[I].H, kCases[I].W, kCases[I].H, kCases[I].Surface,
                   (uint64_t)kCases[I].Surface * kCases[I].H);
    Why = 99u;
    Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_TABLE && Why == RKG_DISP_DESKFLIP_R_OK,
          "width %u: a flip of a %u-pitch buffer over a %u-pitch window writes the whole table (vir %u)", kCases[I].W,
          kCases[I].Surface, kCases[I].W * 4u, kCases[I].Surface);
  }
  Check(RkgDispCalcPrimaryPitch(0u) == 0u && RkgDispCalcPrimaryPitch(0x10000u) == 0u &&
            RkgDispCalcPrimaryPitch(640u) == 2560u && RkgDispCalcPrimaryPitch(1024u) == 4096u &&
            RkgDispCalcPrimaryPitch(3840u) == 15360u && RkgDispCalcPrimaryPitch(1u) == 256u,
        "primary pitch: 0 and 65536 wide give 0; 640/1024/3840 (multiples of 64) give width x 4; 1 pixel gives 256");

  // ---- 整张表的边界：同行距照写；窗口不知道只写地址；行距不到一行、缓冲按自己的行距装不下窗口时不动窗口 -----------
  In = T78FlipIn(1360u, 768u, 1360u, 768u, 5632u, 5632ull * 768u);
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_TABLE, "same pitch: the whole table is written as is");
  In = T78FlipIn(0u, 0u, 1360u, 768u, 5632u, 5632ull * 768u);
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_ADDR, "window not known (0): address only");
  In = T78FlipIn(1360u, 768u, 1360u, 768u, 5436u, 5436ull * 768u);
  Why = 99u;
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_HOLD && Why == RKG_DISP_DESKFLIP_R_SHORT,
        "pitch below width x 4: the window is not written (short)");
  In = T78FlipIn(1360u, 768u, 1360u, 768u, 6144u, 6144ull * 768u - 1u);
  Why = 99u;
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_HOLD && Why == RKG_DISP_DESKFLIP_R_SHORT,
        "a buffer one byte short of pitch x height: the window is not written");
  In = T78FlipIn(1360u, 768u, 1360u, 768u, 6144u, 6144ull * 768u);
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_TABLE,
        "a buffer exactly long enough at pitch 6144: the whole table is written with vir 6144");
  // 板上换模式失败写回之后的情形：窗口回到快照的 1920x1080 行距 7680，送来 2560x1440（行距 10240、长 14 745 600）或
  // 1024x768（行距 4096、长 3 145 728）的缓冲：宽高与窗口描述不同，不动窗口，等描述换成这块缓冲的几何。
  In = T78FlipIn(1920u, 1080u, 2560u, 1440u, 10240u, 10240ull * 1440u);
  Why = 99u;
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_HOLD && Why == RKG_DISP_DESKFLIP_R_SIZE,
        "write-back window 1920x1080: a 2560x1440 buffer is not written (size differs from the window description)");
  In = T78FlipIn(1920u, 1080u, 1024u, 768u, 4096u, 4096ull * 768u);
  Why = 99u;
  Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_HOLD && Why == RKG_DISP_DESKFLIP_R_SIZE,
        "write-back window 1920x1080: a 1024x768 buffer is not written either");

  // ---- 行距按缓冲取的几何：缓冲行距不可用时回 0（绑定入口一笔不写） ------------------------------------------------
  M = VpMode(27000u, 720u, 736u, 798u, 858u, 480u, 489u, 495u, 525u, 0u, 0u, 2u);   // 720x480@60（VIC 2）
  Width = Height = Pitch = Hs = Span = 0xFFFFFFFFu;
  Check(RkgDispCalcLayerGeomPitch(&M, 2876u, &Width, &Height, &Pitch, &Hs, &Span) == 0u && Width == 0u && Pitch == 0u &&
            RkgDispCalcLayerGeomPitch(&M, 3074u, NULL, NULL, NULL, NULL, NULL) == 0u &&
            RkgDispCalcLayerGeomPitch(&M, 262144u, NULL, NULL, NULL, NULL, NULL) == 0u &&
            RkgDispCalcLayerGeomPitch(&M, 0u, NULL, NULL, NULL, NULL, NULL) == 0u,
        "720x480 bind: pitch 2876 (< 720 x 4), 3074 (not a multiple of 4), above the vir range or 0: 0, outs cleared");
  Check(RkgDispCalcLayerGeomPitch(&M, 3072u, &Width, &Height, &Pitch, &Hs, &Span) == 1u && Width == 720u &&
            Height == 480u && Pitch == 3072u && Hs == 62u && Span == 479u * 3072u + 2880u,
        "720x480 bind with the board surface pitch 3072: span %u (last row only width x 4), hsync 62", Span);
}

// =====================================================================================================================
// DSP-HDMI-PHY pll sdiv：算式的后分频按 Linux 取（rk_hdptx_phy_clk_pll_calc）
// =====================================================================================================================
// Linux 的取法：后分频只取 1 与 2～16 的偶数；字符率不低于 74.25 MHz 时从 16 往下找（VCO 最高），低于时从 1 往上找
// （VCO 靠近 2 GHz）[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1233-1293]。
// 开发板曾记录（第一个口 1024x768@30）：`ropll entry (mdiv 95 pdiv 1 refdiv 1 sdiv 13 sdm_en 1)`，锁相环相之后
// `grf status 0x00000004`（PHY_CLK_RDY 1、PLL_LOCK_DONE 0），lane 相 `phy_rdy | pll_lock_done poll timeout`。Linux 对同一码率
// 同样取 14（字段 13），驱动按 Linux 写，这一档能否锁上由开发板判定；用例按 Linux 的取值断言。
// 反算码率的式子（与 PHY 的 SDM/SDC 结构对应）：Fvco = 24000 × mdiv ∓ 24000 × sdc_deno × mdiv × sdm_num /
// (16 × sdm_deno × (sdc_deno × (sdc_n + 3) − sdc_num))，码率 = Fvco × 2 / (sdiv + 1)。
static uint32_t
PllSdivOk (uint32_t SdivField)
{
  uint32_t D = SdivField + 1u;

  return (D == 1u || (D <= 16u && (D % 2u) == 0u)) ? 1u : 0u;
}

// 按上面的式子反算 VCO（kHz，取整）；SDM 关着时就是 24000 × mdiv。
static uint64_t
PllVcoKhz (const RKG_DISP_PHY_ROPLL *C)
{
  uint64_t Base = 24000ull * C->Mdiv;
  uint64_t Den;
  uint64_t Sdm;

  if (C->SdmEn == 0u) {
    return Base;
  }
  Den = 16ull * C->SdmDeno * ((uint64_t)C->SdcDeno * (C->SdcN + 3u) - C->SdcNum);
  if (Den == 0u) {
    return 0u;
  }
  Sdm = (24000ull * C->SdcDeno * C->Mdiv * C->SdmNum + Den / 2u) / Den;
  return (C->SdmNumSign != 0u) ? (Base - Sdm) : (Base + Sdm);
}

void
TestPllSdiv (void)
{
  const RKG_DISP_PHY_ROPLL *Table;
  RKG_DISP_EDID_LIMITS      Lim;
  RKG_DISP_EDID_INFO        Info;
  RKG_DISP_EDID_MODE        Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE        T0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE        T1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE        R0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE        R1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE        Fallback;
  RKG_DISP_PHY_ROPLL        C;
  uint32_t                  LkOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t                  Count = 0u;
  uint32_t                  NLk = 0u;
  uint32_t                  N0;
  uint32_t                  N1;
  uint32_t                  NR0;
  uint32_t                  NR1;
  uint32_t                  Bad = 0u;
  uint32_t                  Rate;
  uint32_t                  I;
  uint32_t                  J;

  Section("DSP-HDMI-PHY pll sdiv");

  // ---- 表的 21 档：后分频都是 1 或偶数（与算式的取值规则相同）-------------------------------------------------------
  Table = RkgDispHdptxRopllTable(&Count);
  for (I = 0u; I < Count; I++) {
    if (PllSdivOk(Table[I].Sdiv) == 0u) {
      Bad++;
    }
  }
  Check(Count == 21u && Bad == 0u, "table: all %u rows use a post divider of 1 or an even value up to 16 (others %u)",
        Count, Bad);
  // 反算式在表的各档上成立（461.10125 MHz 一档的码率记成整数 4 611 012，反算允许差 1 kHz）：它是下面全范围核对的尺子
  Bad = 0u;
  for (I = 0u; I < Count; I++) {
    uint64_t Back = PllVcoKhz(&Table[I]) * 2u / (Table[I].Sdiv + 1u);
    uint64_t Want = Table[I].BitRateKhz;

    if (((Back > Want) ? (Back - Want) : (Want - Back)) > ((Want == 4611012u) ? 1u : 0u)) {
      Bad++;
    }
  }
  Check(Bad == 0u, "table: the back-computed bit rate of every row equals its bit rate (mismatches %u)", Bad);

  // ---- 32.5 MHz（1024x768@30）：不在表里，低速一侧从 1 往上，第一个 VCO 不低于 2 GHz 的偶数是 14 ------------------------
  //   Fout 162 500；后分频 12 时 VCO 1.95 GHz，14 时 2.275 GHz；Mdiv = ceil(2275000/24000) = 95；
  //   SDC 取第一个 Sdc × 8 > 2 280 000 的 288 000；SDM (2280000-2275000)/18000 = 5/18；SDC (2304000-2280000)/288000 = 1/12。
  Check(RkgDispHdptxRopllFromPixelClock(32500u, &C) == 1u && C.BitRateKhz == 325000u && C.Mdiv == 95u &&
            C.MdivAfc == 95u && C.Pdiv == 1u && C.Refdiv == 1u && C.Sdiv == 13u && C.SdmEn == 1u && C.SdmDeno == 18u &&
            C.SdmNumSign == 1u && C.SdmNum == 5u && C.SdcN == 5u && C.SdcNum == 1u && C.SdcDeno == 12u,
        "32.5 mhz (1024x768@30): calc, mdiv %u sdiv %u (the board recorded pll_lock_done 0 for this value) "
        "sdm %u/%u sdc %u/%u", C.Mdiv, C.Sdiv, C.SdmNum, C.SdmDeno, C.SdcNum, C.SdcDeno);
  Check(PllVcoKhz(&C) == 2275000ull && PllVcoKhz(&C) * 2u / (C.Sdiv + 1u) == 325000ull,
        "32.5 mhz: the parameters give vco %llu khz and bit rate %llu khz back", (unsigned long long)PllVcoKhz(&C),
        (unsigned long long)(PllVcoKhz(&C) * 2u / (C.Sdiv + 1u)));
  // 45 MHz（低速一侧）：后分频 10，VCO 2.25 GHz
  Check(RkgDispHdptxRopllFromPixelClock(45000u, &C) == 1u && C.Sdiv == 9u && C.Mdiv == 94u && C.SdmNum == 1u &&
            C.SdmDeno == 3u && C.SdcNum == 1u && C.SdcDeno == 6u && PllVcoKhz(&C) == 2250000ull,
        "45 mhz: divider 10, mdiv 94 sdm 1/3 sdc 1/6, vco 2.25 ghz");
  // 81 MHz（1600x1200@30，高速一侧）：从 16 往下，后分频 8，VCO 3.24 GHz 是 24 MHz 的整数倍
  Check(RkgDispHdptxRopllFromPixelClock(81000u, &C) == 1u && C.Mdiv == 135u && C.Sdiv == 7u && C.SdmEn == 0u,
        "81 mhz (1600x1200@30): divider 8, mdiv 135, sdm off");

  // ---- 25 MHz～600 MHz 每 5 kHz 像素时钟一档：都算得出、后分频在那七档；算式给的那些 VCO 在 2～4 GHz；反算的码率与
  //      要的码率相差不超过 1000 ppm（小数部分按 7 位分子、8 位分母逼近，不总是整除） ----------------------------------
  Bad = 0u;
  J = 0u;                                       // 借来记最大偏差（ppm）
  for (Rate = 25000u; Rate <= 600000u; Rate += 5u) {
    uint64_t Vco;
    uint64_t Back;
    uint64_t Diff;
    uint32_t InTable = 0u;
    uint32_t K;

    if (RkgDispHdptxRopllFromPixelClock(Rate, &C) == 0u) {
      Bad++;
      continue;
    }
    for (K = 0u; K < Count; K++) {
      if (Table[K].BitRateKhz == C.BitRateKhz) {
        InTable = 1u;
      }
    }
    Vco = PllVcoKhz(&C);
    Back = Vco * 2u / (C.Sdiv + 1u);
    Diff = (Back > C.BitRateKhz) ? (Back - C.BitRateKhz) : (C.BitRateKhz - Back);
    if (Diff * 1000000u / C.BitRateKhz > J) {
      J = (uint32_t)(Diff * 1000000u / C.BitRateKhz);
    }
    if (PllSdivOk(C.Sdiv) == 0u || (InTable == 0u && (Vco < 2000000ull || Vco > 4000000ull)) ||
        Diff * 1000000u > 1000ull * C.BitRateKhz) {
      Bad++;
    }
  }
  Check(Bad == 0u, "25..600 mhz in 5 khz steps: every pixel clock has parameters with a linux divider, calc vco in "
        "2..4 ghz, bit rate back within 1000 ppm (violations %u, worst %u ppm)", Bad, J);
  Check(RkgDispHdptxRopllFromPixelClock(24995u, &C) == 0u,
        "24.995 mhz: still 0 (divider 16 cannot lift the vco to 2 ghz), the same lower bound as before");
  // 小数部分很小的码率：479.99 MHz（EDID 的 10 kHz 分辨率能写出）Fout 2 399 950，Mdiv 100，24000 × 100 − Fvco = 50；
  // SDM 逼近 50/19500 时上一收敛值是 0/1，EDK2 的连分数原文在这里除以 0。现在按分母上限取半收敛项 1/255。
  Check(RkgDispHdptxRopllFromPixelClock(479990u, &C) == 1u && C.Sdiv == 0u && C.Mdiv == 100u && C.SdmEn == 1u &&
            C.SdmNum == 1u && C.SdmDeno == 255u && C.SdcNum == 4u && C.SdcDeno == 13u && PllVcoKhz(&C) == 2399924ull,
        "479.99 mhz: sdm 1/255 from the denominator bound (the edk2 rational step divided by zero here), vco %llu khz",
        (unsigned long long)PllVcoKhz(&C));

  // ---- Linkr 表 10 条（开发板实测 EDID）逐条过"锁相环可用"判定；两个口用同一判定，建出的表相同 ------------------------
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk) ==
            RKG_DISP_EDID_OK && NLk == 11u, "linkr edid: %u mode(s)", NLk);
  for (I = 0u; I < NLk; I++) {
    LkOk[I] = RkgDispHdptxRopllFromPixelClock(Lk[I].ClockKhz, &C);
  }
  (void)RkgDispEdidModeFromVic(16u, &Fallback);
  N0 = RkgDispCalcPort0Table(Lk, LkOk, NLk, NULL, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  N1 = RkgDispCalcPort1Modes(Lk, LkOk, NLk, &Fallback, T1, RKG_DISP_EDID_MAX_MODES);
  NR1 = RkgDispCalcPort1ReportModes(T1, N1, R1, RKG_DISP_EDID_MAX_MODES);
  Check(N0 == 11u && NR0 == 10u && N1 == 11u && NR1 == 10u, "linkr: target 0 %u/%u and target 1 %u/%u (from edid / "
        "reported), every mode pll-usable", N0, NR0, N1, NR1);
  for (I = 0u; I < NR0; I++) {
    uint32_t Hit = 0u;
    uint32_t Ok = RkgDispHdptxRopllFromPixelClock(R0[I].ClockKhz, &C);

    for (J = 0u; J < Count; J++) {
      if (Table[J].BitRateKhz == R0[I].ClockKhz * 10u) {
        Hit = 1u;
      }
    }
    Check(Ok == 1u && PllSdivOk(C.Sdiv) == 1u && R1[I].ClockKhz == R0[I].ClockKhz,
          "linkr mode %u: %ux%u@%u clk %u khz -> pll-usable %u (%s, mdiv %u sdiv %u), same on both ports", I,
          R0[I].HDisplay, R0[I].VDisplay, HostModeHz(&R0[I]), R0[I].ClockKhz, Ok, (Hit != 0u) ? "table" : "calc",
          C.Mdiv, C.Sdiv);
  }
}

// =====================================================================================================================
// DSP-HDMI-PHY ratapprox：分子、分母有上限时的最佳分数逼近（common/ratapprox.h，锁相环与 HDMI 输入音频时钟共用）
// =====================================================================================================================
// 固定案例核对边界与取舍规则；再用两万组伪随机输入对照穷举：逐个分母取最近的两个分子，结果的误差必须等于穷举的最小
// 误差，且分子、分母都不超过上限。误差按整数交叉相乘比较：输入小于 2^32、上限不超过 300，乘积在 64 位之内。

// 哪个分数离 Num/Den 更近：前者近回 -1，后者近回 1，一样近回 0。|P/Q − Num/Den| 与 |P×Den − Num×Q| ÷ Q 成正比，
// 比 A1 ÷ Q1 与 A2 ÷ Q2 就是比 A1 × Q2 与 A2 × Q1。
static int
RatCloser (uint64_t Num, uint64_t Den, uint32_t P1, uint32_t Q1, uint32_t P2, uint32_t Q2)
{
  uint64_t X1 = (uint64_t)P1 * Den;
  uint64_t Y1 = Num * Q1;
  uint64_t X2 = (uint64_t)P2 * Den;
  uint64_t Y2 = Num * Q2;
  uint64_t A1 = (X1 > Y1) ? (X1 - Y1) : (Y1 - X1);
  uint64_t A2 = (X2 > Y2) ? (X2 - Y2) : (Y2 - X2);
  uint64_t L = A1 * Q2;
  uint64_t R = A2 * Q1;

  return (L < R) ? -1 : ((L > R) ? 1 : 0);
}

void
TestRatApprox (void)
{
  static const struct {
    uint64_t    Num;
    uint64_t    Den;
    uint32_t    MaxNum;
    uint32_t    MaxDen;
    uint32_t    P;
    uint32_t    Q;
    const char *Why;
  } kCase[] = {
    { 0u, 7u, 100u, 100u, 0u, 1u, "zero: 0/1" },
    { 6u, 4u, 100u, 100u, 3u, 2u, "exact and in range: the reduced fraction" },
    { 1000u, 1u, 127u, 255u, 127u, 1u, "ratio above MaxNum: MaxNum/1" },
    { 314159265u, 100000000u, 1000u, 7u, 22u, 7u, "pi with denominator up to 7: 22/7" },
    { 314159265u, 100000000u, 355u, 113u, 355u, 113u, "pi with limits 355/113: 355/113" },
    { 50u, 19500u, 0x7fu, 0xffu, 1u, 255u, "pll sdm part of 479.99 mhz (phy-pll/platform.md): 1/255" },
    { 12288000u, 786432000u, 0xffffu, 0xffffu, 1u, 64u, "hdmi-in audio 48 khz x 256 from aupll 786.432 mhz: 1/64" },
    { 5u, 12u, 100u, 3u, 1u, 2u, "tie between 1/3 and 1/2: the smaller denominator" },
    { 1u, 2u, 100u, 1u, 0u, 1u, "tie between 0/1 and 1/1: the lower one" },
    { 7u, 3u, 0u, 100u, 0u, 1u, "MaxNum 0: 0/1" },
    { 7u, 0u, 100u, 100u, 0u, 0u, "Den 0: 0/0, no fraction" },
    { 7u, 3u, 100u, 0u, 0u, 0u, "MaxDen 0: 0/0, no fraction" },
    { 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFEull, 0xffffu, 0xffffu, 1u, 1u, "64-bit inputs just above 1: 1/1" },
    { 1u, 0xFFFFFFFFFFFFFFFFull, 0xffffu, 0xffffu, 0u, 1u, "64-bit tiny ratio: 0/1" },
  };
  uint64_t Seed = 0x2545F4914F6CDD1Dull;
  uint32_t Bad = 0u;
  uint32_t I;

  Section("DSP-HDMI-PHY ratapprox");

  for (I = 0u; I < sizeof(kCase) / sizeof(kCase[0]); I++) {
    uint32_t P = 0xFFFFFFFFu;
    uint32_t Q = 0xFFFFFFFFu;

    RkgRatApprox(kCase[I].Num, kCase[I].Den, kCase[I].MaxNum, kCase[I].MaxDen, &P, &Q);
    Check(P == kCase[I].P && Q == kCase[I].Q, "%s (got %u/%u)", kCase[I].Why, P, Q);
  }

  for (I = 0u; I < 20000u; I++) {
    uint64_t Num;
    uint64_t Den;
    uint32_t MaxNum;
    uint32_t MaxDen;
    uint32_t BestP = 0u;
    uint32_t BestQ = 1u;
    uint32_t P;
    uint32_t Q;
    uint32_t K;

    Seed = Seed * 6364136223846793005ull + 1442695040888963407ull;
    Num = (Seed >> 32) >> ((Seed >> 8) & 31u);
    Seed = Seed * 6364136223846793005ull + 1442695040888963407ull;
    Den = 1u + ((Seed >> 32) >> ((Seed >> 8) & 31u)) % 0xFFFFFFFFull;
    Seed = Seed * 6364136223846793005ull + 1442695040888963407ull;
    MaxNum = (uint32_t)((Seed >> 33) % 301u);
    MaxDen = 1u + (uint32_t)((Seed >> 13) % 300u);
    if ((I % 8u) == 0u) {
      MaxNum = 0x7fu;                         // 锁相环小数部分的两个上限
      MaxDen = 0xffu;
    }
    for (K = 1u; K <= MaxDen; K++) {
      uint64_t Near = (Num * K + Den / 2u) / Den;
      uint64_t Cand[2];
      uint32_t J;

      Cand[0] = Near;
      Cand[1] = (Near != 0u) ? (Near - 1u) : 0u;
      for (J = 0u; J < 2u; J++) {
        uint32_t Pc = (Cand[J] > MaxNum) ? MaxNum : (uint32_t)Cand[J];

        if (RatCloser(Num, Den, Pc, K, BestP, BestQ) < 0) {
          BestP = Pc;
          BestQ = K;
        }
      }
    }
    RkgRatApprox(Num, Den, MaxNum, MaxDen, &P, &Q);
    if (P > MaxNum || Q == 0u || Q > MaxDen || RatCloser(Num, Den, P, Q, BestP, BestQ) != 0) {
      if (Bad == 0u) {
        Check(0, "first mismatch: %llu/%llu limits %u/%u gives %u/%u, exhaustive search %u/%u",
              (unsigned long long)Num, (unsigned long long)Den, MaxNum, MaxDen, P, Q, BestP, BestQ);
      }
      Bad++;
    }
  }
  Check(Bad == 0u, "20000 pseudo-random inputs: within the limits and as close as the exhaustive search (%u off)", Bad);
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 1080p30 config：1920x1080@30 在第一个口上的配置值与两种能出图的模式逐项对照
// =====================================================================================================================
// 开发板实测：第一个口切 1920x1080@30（VIC 34）日志 `applied`、没有 W/E 行，Linkr 截图全黑；同为
// 74 250 kHz 的 1280x720@30（VIC 62）与同为 2200×1125 总尺寸的 1920x1080@60（VIC 16）都正常。三条模式都取开发板实测的
// Linkr EDID 经驱动的解析入口给出的那条，按驱动的纯函数算全部配置值：VP2 时序五笔、后处理区、LINE_FLAG、bg_dly、
// 极性、锁相环 13 个参数与 135 项写入计划、lane 的 86 笔、链路计划、AVI 信息帧的 17 字节、桌面窗口的 11 笔。
// 结论按断言写：1080p30 的 VP2 与窗口同 1080p60 逐值相同，锁相环、lane 与链路同 720p30 逐值相同，AVI 只差 VIC 字节与
// 校验和。没有一项是 1080p30 独有的值，驱动侧没有找到原因；Linkr 接第二个口时再对照。
void
TestPort01080p30 (void)
{
  static const uint32_t kWant[3][3] = { { 1920u, 1080u, 30u }, { 1920u, 1080u, 60u }, { 1280u, 720u, 30u } };
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_MODE   Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   M[3];
  RKG_DISP_BASE_WRITE  Vt[3][RKG_DISP_VP_TIMING_WRITES];
  RKG_DISP_PHY_ROPLL   C[3];
  RKG_DISP_PHY_WRITE   Cmn[3][RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_WRITE   Lane[3][RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_LINK_PLAN   L[3];
  RKG_DISP_WIN_WRITE   Win[3][RKG_DISP_LAYER_WRITES];
  uint8_t              Avi[3][RKG_DISP_HDMIQP_AVI_BYTES];
  uint32_t             NV[3], NC[3], NL[3], NW[3], S5[3], Bg[3], Pol[3], Ph[3], Pv[3];
  uint32_t             NLk = 0u;
  uint32_t             Found = 0u;
  uint32_t             Diff = 0u;
  uint32_t             I;
  uint32_t             K;

  Section("DSP-HDMI-P0SW port0 1080p30 config");

  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  (void)RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk);
  memset(M, 0, sizeof(M));
  for (K = 0u; K < 3u; K++) {
    for (I = 0u; I < NLk; I++) {
      if (Lk[I].HDisplay == kWant[K][0] && Lk[I].VDisplay == kWant[K][1] && HostModeHz(&Lk[I]) == kWant[K][2]) {
        M[K] = Lk[I];
        Found++;
        break;
      }
    }
    NV[K] = RkgDispCalcVpTiming(RKG_DISP_PORT0, &M[K], RkgDispCalcBgOvlDly(7u, RKG_DISP_VOP2_NR_MIXERS), Vt[K],
                                RKG_DISP_VP_TIMING_WRITES, &Bg[K], &Pol[K]);
    (void)RkgDispCalcPostRegion(&M[K], &Ph[K], &Pv[K], NULL);
    (void)RkgDispHdptxRopllFromPixelClock(M[K].ClockKhz, &C[K]);
    NC[K] = RkgDispHdptxPhyCmnPlan(&RkgDispPortHw[RKG_DISP_PORT0], &C[K], 8u, Cmn[K], RKG_DISP_PHY_PLAN_MAX, &S5[K]);
    NL[K] = RkgDispHdptxPhyLanePlan(&RkgDispPortHw[RKG_DISP_PORT0], C[K].BitRateKhz, Lane[K], RKG_DISP_PHY_PLAN_MAX);
    (void)RkgDispCalcLinkPlan(M[K].ClockKhz, 8u, 1u, Info.LinkMaxKhz, Info.HfScdcPresent, 600000u, &L[K]);
    RkgDispHdmiQpAviFrame(M[K].Vic, RKG_DISP_AVI_RANGE_FULL, 0u, Avi[K]);
    {
      RKG_DISP_WIN_GEOM GeomId;                // 1:1 的窗口几何

      RkgDispCalcGeomIdentity(M[K].HDisplay, M[K].VDisplay, RkgDispCalcPrimaryPitch(M[K].HDisplay), &GeomId);
      NW[K] = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0x10000000ull, &GeomId, Win[K],
                                           RKG_DISP_LAYER_WRITES);
    }
  }
  Check(Found == 3u && M[0].Vic == 34u && M[1].Vic == 16u && M[2].Vic == 62u && M[0].ClockKhz == 74250u &&
            M[2].ClockKhz == 74250u && M[1].ClockKhz == 148500u,
        "linkr edid: 1920x1080@30 vic %u, 1920x1080@60 vic %u, 1280x720@30 vic %u (74250 / 148500 / 74250 khz)",
        M[0].Vic, M[1].Vic, M[2].Vic);
  // VP2 与窗口：1080p30 = 1080p60（总尺寸、同步、有效区都一样，只是像素时钟减半）
  Check(NV[0] == 5u && NV[1] == 5u &&
            memcmp(Vt[0], Vt[1], RKG_DISP_VP_WRITE_COUNT * sizeof(Vt[0][0])) == 0 && Bg[0] == Bg[1] && Pol[0] == Pol[1] &&
            Ph[0] == Ph[1] && Pv[0] == Pv[1] && Vt[0][0].Val == 0x0898002Cu && Vt[0][3].Val == 0x00290461u,
        "vp2: the five timing words, post region, line flag source, bg_dly %u and polarity 0x%02x of 1080p30 equal 1080p60 "
        "(0x0898002c ... 0x00290461, the firmware readback)", Bg[0], Pol[0]);
  Check(NW[0] == RKG_DISP_LAYER_WRITES && NW[1] == RKG_DISP_LAYER_WRITES && memcmp(Win[0], Win[1], sizeof(Win[0])) == 0,
        "esmart2 window: the 11 writes of 1080p30 equal 1080p60 (vir 1920, act/dsp 0x0437077f)");
  // 锁相环、lane 与链路：1080p30 = 720p30（码率都是 742 500 kHz）
  Check(C[0].BitRateKhz == 742500u && memcmp(&C[0], &C[2], sizeof(C[0])) == 0 && NC[0] == NC[2] && S5[0] == S5[2] &&
            memcmp(Cmn[0], Cmn[2], NC[0] * sizeof(Cmn[0][0])) == 0 && NL[0] == NL[2] &&
            memcmp(Lane[0], Lane[2], NL[0] * sizeof(Lane[0][0])) == 0,
        "phy0: ropll (mdiv %u sdiv %u, table row 742500), the %u cmn writes and the %u lane writes of 1080p30 equal "
        "720p30", C[0].Mdiv, C[0].Sdiv, NC[0], NL[0]);
  Check(memcmp(&L[0], &L[2], sizeof(L[0])) == 0 && L[0].Scramble == 0u && L[0].Lane140 == 0u && L[0].CharRateKhz == 74250u,
        "link plan: 1080p30 equals 720p30 (char rate 74250 khz, no scrambling, 1/10 clock ratio)");
  // AVI：只差 VIC 字节（数据字节 4，下标 7）与校验和（下标 3）
  for (I = 0u; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
    if (I != 3u && I != 7u && (Avi[0][I] != Avi[1][I] || Avi[0][I] != Avi[2][I])) {
      Diff++;
    }
  }
  Check(Diff == 0u && Avi[0][7] == 34u && Avi[0][3] == 0x43u && Avi[1][3] == 0x55u && Avi[2][3] == 0x27u,
        "avi infoframe: only the vic byte and the checksum differ (1080p30 vic 34 checksum 0x43, board log the same; "
        "1080p60 0x55, 720p30 0x27)");
}

// =====================================================================================================================
// DSP-TOP-ILACE：隔行的模式比较与场频
// =====================================================================================================================
// 1080i60（VIC 5 的整帧值）与 1080p30（VIC 34）的五项时间参数完全相同，只差隔行位；逐行 1080p60 是同宽高、
// 另一条时钟的一条。场频取 expect.txt 第 3 节的算式：1080i60 为 60 Hz（74 250 × 2 ÷ (2200 × 1125)），
// 1080i50 为 50 Hz（74 250 × 2 ÷ (2640 × 1125)），毫赫数与它们相等（60 000 与 50 000）。
void
TestInterlacedModes (void)
{
  RKG_DISP_EDID_MODE A;
  RKG_DISP_EDID_MODE B;
  RKG_DISP_EDID_MODE C;
  RKG_DP_TIMING      T;

  Section("DSP-TOP-ILACE");

  // ---- 1080i60 与 1080p30 的五项相同、隔行位不同：不是同一条模式 ------------------------------------------------
  memset(&A, 0, sizeof(A));
  A.ClockKhz = 74250u;
  A.HDisplay = 1920u;
  A.HSyncStart = 2008u;
  A.HSyncEnd = 2052u;
  A.HTotal = 2200u;
  A.VDisplay = 1080u;
  A.VSyncStart = 1084u;
  A.VSyncEnd = 1094u;
  A.VTotal = 1125u;
  A.HSyncPositive = 1u;
  A.VSyncPositive = 1u;
  A.Interlaced = 1u;
  B = A;
  B.VSyncEnd = 1089u;                            // VIC 34 的一条（ModeSame 不比同步起止，五项仍然相同）
  B.Interlaced = 0u;
  Check(RkgDispCalcModeSame(&A, &B) == 0u, "the same five values, interlaced differs: 0 (1080i60 vs 1080p30)");
  Check(RkgDispCalcModeSame(&A, &A) == 1u, "the same interlaced mode: 1");
  B.Interlaced = 1u;
  Check(RkgDispCalcModeSame(&A, &B) == 1u, "both interlaced with the same five values: 1");
  C = B;
  C.ClockKhz = 148500u;
  C.VSyncStart = 1084u;
  C.VSyncEnd = 1089u;
  C.Interlaced = 0u;
  Check(RkgDispCalcModeSame(&A, &C) == 0u, "1080i60 vs 1080p60: 0 (another pixel clock)");
  Check(RkgDispCalcModeSame(NULL, &A) == 0u && RkgDispCalcModeSame(&A, NULL) == 0u, "NULL either side: 0");

  // ---- 场频：两个隔行档各 60 与 50 Hz（毫赫 60 000 与 50 000）；逐行 1080p60 参照 ---------------------------------
  Check(RkgDispCalcModeHz(&A) == 60u && RkgDispCalcModeMilliHz(&A) == 60000ull,
        "1080i60: field rate 60 hz (60000 mhz) from 74250 * 2 / (2200 * 1125)");
  C = A;
  C.HSyncStart = 2448u;
  C.HSyncEnd = 2492u;
  C.HTotal = 2640u;                               // 1080i50（VIC 20）
  Check(RkgDispCalcModeHz(&C) == 50u && RkgDispCalcModeMilliHz(&C) == 50000ull,
        "1080i50: field rate 50 hz (50000 mhz) from 74250 * 2 / (2640 * 1125)");
  B = A;
  B.ClockKhz = 148500u;
  B.VSyncEnd = 1089u;
  B.Interlaced = 0u;
  Check(RkgDispCalcModeHz(&B) == 60u && RkgDispCalcModeMilliHz(&B) == 60000ull,
        "1080p60: progressive 60 hz (60000 mhz), no doubling");
  Check(RkgDispCalcModeHz(NULL) == 0u && RkgDispCalcModeMilliHz(NULL) == 0u, "a null mode: 0");
  C = A;
  C.VTotal = 0u;
  Check(RkgDispCalcModeHz(&C) == 0u && RkgDispCalcModeMilliHz(&C) == 0u, "a zero total height: 0");
  C = A;
  C.ClockKhz = 0u;
  Check(RkgDispCalcModeHz(&C) == 0u && RkgDispCalcModeMilliHz(&C) == 0u, "a zero pixel clock: 0");

  // ---- 一条隔行模式换成 DP 时序：隔行位原样转交，DP 判据第一条就按它回隔行的原因 --------------------------------
  memset(&T, 0xAA, sizeof(T));
  RkgDispCalcDpTimingFromMode(&A, &T);
  Check(T.ClockKhz == 74250u && T.HActive == 1920u && T.HFrontPorch == 88u && T.HSync == 44u && T.HBackPorch == 148u &&
            T.VActive == 1080u && T.VFrontPorch == 4u && T.VSync == 10u && T.VBackPorch == 31u && T.Interlaced == 1u,
        "1080i60 edid mode -> dp timing: 88/44/148 and 4/10/31, the interlace bit kept");
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_INTERLACED,
        "the dp judge refuses the interlaced timing before any other check");
  B = A;
  B.Interlaced = 0u;
  RkgDispCalcDpTimingFromMode(&B, &T);
  Check(T.Interlaced == 0u && RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_OK,
        "the same timing progressive: the interlace bit is 0 and the dp judge accepts it");
}

// =====================================================================================================================
// DSP-TOP-ILACE timing：隔行的 VOP2 时序字、后处理区、LINE_FLAG 与 DSP_CTRL 三位
// =====================================================================================================================
// 1080i60（VIC 5）与 1080i50（VIC 20）的纵向四值是整帧值（1080/1084/1094/1125）。算式取 Linux
// vop2_crtc_atomic_enable：先按 CRTC_INTERLACE_HALVE_V 把四个纵向值减半（540/542/547/562）再写两场。七笔时序字、
// 后处理的两笔与 LINE_FLAG 的期望值取 expect.txt 第 3 节的两节（1080i60 与 1080i50）。第七笔 PRE_SCAN_HTIMING 与
// 逐行的同一笔相同，期望值取开发板实测的 0x03ED002C（1080p60、port mux 3、bg_dly 46）。第二个口的
// pre_scan_max_dly 是 54，BgOvlDly 取 8 时 bg_dly 46。第一个口（VP2）的 pre_scan_max_dly 是 52，同一组 bg_ovl_dly
// 下 bg_dly 44，第七笔的高 16 位少 2（0x03EB002C）。
void
TestInterlacedTiming (void)
{
  RKG_DISP_EDID_MODE     P60;
  RKG_DISP_EDID_MODE     I60;
  RKG_DISP_EDID_MODE     I50;
  RKG_DISP_BASE_WRITE    Wp[RKG_DISP_VP_TIMING_WRITES];
  RKG_DISP_BASE_WRITE    Wi[RKG_DISP_VP_TIMING_WRITES];
  RKG_DISP_BASE_WRITE    Dp[RKG_DISP_VP_TIMING_WRITES];
  uint32_t               Hact;
  uint32_t               Vact;
  uint32_t               VactF1;
  uint32_t               Bg;
  uint32_t               Ht;
  uint32_t               Vt;
  uint32_t               Ha;
  uint32_t               Va;
  uint32_t               Vs;
  uint32_t               Hs;
  uint32_t               Pr;
  uint32_t               Il;
  uint32_t               I;

  Section("DSP-TOP-ILACE timing");

  memset(&I60, 0, sizeof(I60));
  I60.ClockKhz = 74250u;
  I60.HDisplay = 1920u;
  I60.HSyncStart = 2008u;
  I60.HSyncEnd = 2052u;
  I60.HTotal = 2200u;
  I60.VDisplay = 1080u;
  I60.VSyncStart = 1084u;
  I60.VSyncEnd = 1094u;
  I60.VTotal = 1125u;
  I60.HSyncPositive = 1u;
  I60.VSyncPositive = 1u;
  I60.Vic = 5u;
  I60.Interlaced = 1u;
  I50 = I60;
  I50.HSyncStart = 2448u;
  I50.HSyncEnd = 2492u;
  I50.HTotal = 2640u;                              // 1080i50（VIC 20）
  I50.Vic = 20u;
  P60 = I60;
  P60.ClockKhz = 148500u;
  P60.VSyncStart = 1084u;
  P60.VSyncEnd = 1089u;
  P60.Vic = 16u;
  P60.Interlaced = 0u;

  // ---- 1080i60：七笔时序字（前六笔取 expect.txt 第 3 节，第七笔取开发板实测的 PRE_SCAN） -------------------------
  memset(Wi, 0xEE, sizeof(Wi));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &I60, 8u, Wi, RKG_DISP_VP_TIMING_WRITES, NULL, NULL) ==
            RKG_DISP_VP_WRITE_MAX,
        "1080i60: 7 vp timing writes (4 timing + 2 field 1 + pre_scan)");
  Check(Wi[0].Off == RKG_DISP_VOP2_VP_HTOTAL_HS_END(RKG_DISP_VP1) && Wi[0].Val == 0x0898002Cu &&
        Wi[1].Off == RKG_DISP_VOP2_VP_HACT_ST_END(RKG_DISP_VP1) && Wi[1].Val == 0x00C00840u &&
        Wi[2].Off == RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VP1) && Wi[2].Val == 0x04650005u &&
        Wi[3].Off == RKG_DISP_VOP2_VP_VACT_ST_END(RKG_DISP_VP1) && Wi[3].Val == 0x00140230u,
        "1080i60: 0x0898002c / 0x00c00840 / 0x04650005 / 0x00140230 (expect.txt section 3)");
  Check(Wi[4].Off == RKG_DISP_VOP2_VP_VS_ST_END_F1(RKG_DISP_VP1) && Wi[4].Val == 0x02320237u &&
        Wi[5].Off == RKG_DISP_VOP2_VP_VACT_ST_END_F1(RKG_DISP_VP1) && Wi[5].Val == 0x02470463u &&
        Wi[6].Off == RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(RKG_DISP_VP1) && Wi[6].Val == 0x03ED002Cu,
        "1080i60: vs_st_end_f1 0x02320237, vact_st_end_f1 0x02470463, pre_scan 0x03ed002c (board)");

  // ---- 读回换算：隔行的四笔时序字（DSP_CTRL 带 bit7）换出隔行位与整帧总行数 1125 -----------------------------
  Ht = Vt = Ha = Va = Vs = Hs = Pr = Il = 0;
  Check(RkgDispCalcSignalFromTiming(Wi[0].Val, Wi[1].Val, Wi[2].Val, Wi[3].Val,
                                    RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE, 0u, &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il) ==
            1u && Ht == 2200u && Vt == 1125u && Il == 1u,
        "1080i60 readback: htotal 2200 and the total height 1125 with the interlace bit (active 540 per field)");

  // ---- 1080i50：总列数 2640，纵向四笔与两场时序字与 1080i60 相同 ------------------------------------------------
  memset(Wi, 0xEE, sizeof(Wi));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &I50, 8u, Wi, RKG_DISP_VP_TIMING_WRITES, NULL, NULL) ==
            RKG_DISP_VP_WRITE_MAX &&
        Wi[0].Val == 0x0A50002Cu && Wi[1].Val == 0x00C00840u && Wi[2].Val == 0x04650005u &&
        Wi[3].Val == 0x00140230u && Wi[4].Val == 0x02320237u && Wi[5].Val == 0x02470463u &&
        Wi[6].Val == 0x03ED002Cu,
        "1080i50: 0x0a50002c and the same four vertical words as 1080i60 (0x04650005 / 0x00140230 / 0x02320237 / "
        "0x02470463)");

  // ---- 第一个口（VP2）：同一组七笔写在 VP2 的偏移上，pre_scan 的高 16 位按 52 比第二个口少 2 -------------------
  memset(Wi, 0xEE, sizeof(Wi));
  Bg = 0u;
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT0, &I60, 8u, Wi, RKG_DISP_VP_TIMING_WRITES, &Bg, NULL) ==
            RKG_DISP_VP_WRITE_MAX &&
        Wi[0].Off == RKG_DISP_VOP2_VP_HTOTAL_HS_END(RKG_DISP_VP2) && Wi[0].Val == 0x0898002Cu &&
        Wi[4].Off == RKG_DISP_VOP2_VP_VS_ST_END_F1(RKG_DISP_VP2) && Wi[4].Val == 0x02320237u &&
        Wi[5].Off == RKG_DISP_VOP2_VP_VACT_ST_END_F1(RKG_DISP_VP2) && Wi[5].Val == 0x02470463u &&
        Wi[6].Off == RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(RKG_DISP_VP2) && Wi[6].Val == 0x03EB002Cu && Bg == 44u,
        "port 0 (vp2): the same seven words at the vp2 offsets, pre_scan 0x03eb002c (bg_dly 44, hsync 44)");

  // ---- 后处理与 LINE_FLAG：第一场 0x00140230、第二场 0x02470463，LINE_FLAG 取第二场的 1123 -----------------------
  Hact = Vact = VactF1 = 0;
  Check(RkgDispCalcPostRegion(&I60, &Hact, &Vact, &VactF1) == 1u && Hact == 0x00C00840u &&
        Vact == 0x00140230u && VactF1 == 0x02470463u,
        "1080i60: post 0x00c00840 / 0x00140230 (field 1) / 0x02470463 (field 2)");
  Check(RkgDispCalcLineFlag(Vact, VactF1) == 0x00000463u,
        "1080i60: line_flag num0 1123 = 0x463 (the field 2 active end)");

  // ---- DSP_CTRL：隔行置 P2I、场极性与隔行三位（0xE0），RGB 8 位整字 0x000100EF；逐行清这三位 -------------------
  Check(RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x0001000Fu, 1u) == 0x000100EFu,
        "rgb 8 bit interlaced: 0x0001000f | 0xe0 = 0x000100ef (p2i, field pol, interlace)");
  Check(RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x000000E0u, 0u) == 0x0001000Fu &&
        RkgDispCalcVpDspCtrl(1u, 10u, 0u, 0x000000E0u, 1u) == 0x000080E9u,
        "progressive clears the three bits; yuv422 10 bit interlaced keeps r2y and out 9 (0x000080e9)");

  // ---- 逐行 1080p60：五笔与起点相同，后处理只有第一场，LINE_FLAG 1121 -------------------------------------------
  memset(Wp, 0xEE, sizeof(Wp));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &P60, 8u, Wp, RKG_DISP_VP_TIMING_WRITES, NULL, NULL) ==
            RKG_DISP_VP_WRITE_COUNT &&
        Wp[0].Val == 0x0898002Cu && Wp[1].Val == 0x00C00840u && Wp[2].Val == 0x04650005u &&
        Wp[3].Val == 0x00290461u && Wp[4].Off == RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(RKG_DISP_VP1) &&
        Wp[4].Val == 0x03ED002Cu,
        "1080p60: the five progressive words are unchanged (0x0898002c ... 0x00290461, 0x03ed002c)");
  Hact = Vact = VactF1 = 0xFFFFFFFFu;
  Check(RkgDispCalcPostRegion(&P60, &Hact, &Vact, &VactF1) == 1u && Hact == 0x00C00840u &&
        Vact == 0x00290461u && VactF1 == 0u,
        "1080p60: post 0x00c00840 / 0x00290461, field 2 cleared (0)");
  Check(RkgDispCalcLineFlag(Vact, 0u) == 0x00000461u, "1080p60: line_flag num0 1121 = 0x461");
  Check(RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x0001000Fu, 0u) == 0x0001000Fu,
        "1080p60: dsp_ctrl keeps 0x0001000f, the three interlace bits stay clear");

  // ---- 缓冲不够时一个字都不写；只判可用性时（Out 为空）仍回 7 ---------------------------------------------------
  memset(Dp, 0xEE, sizeof(Dp));
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &I60, 8u, Dp, RKG_DISP_VP_WRITE_MAX - 1u, NULL, NULL) == 0u,
        "a six-word buffer for an interlaced mode: 0, no write");
  for (I = 0u; I < RKG_DISP_VP_TIMING_WRITES; I++) {
    Check(Dp[I].Off == 0xEEEEEEEEu && Dp[I].Val == 0xEEEEEEEEu, "short buffer word %u untouched", I + 1u);
  }
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &I60, 8u, NULL, 0u, NULL, NULL) == RKG_DISP_VP_WRITE_MAX,
        "a null buffer still reports 7 (the usability check)");
  Check(RkgDispCalcVpTiming(RKG_DISP_PORT1, &P60, 8u, NULL, 0u, NULL, NULL) == RKG_DISP_VP_WRITE_COUNT,
        "a null buffer progressive: 5");

  // ---- 目标 2（DP）不输出隔行：隔行模式回 0，一笔都不写 -----------------------------------------------------
  memset(Dp, 0xEE, sizeof(Dp));
  Check(RkgDispCalcDpVpTiming(&I60, 8u, Dp, RKG_DISP_VP_TIMING_WRITES, NULL, NULL) == 0u,
        "dp vp0 timing: an interlaced mode gives 0, no write (the dp mode table drops interlaced)");
  for (I = 0u; I < RKG_DISP_VP_TIMING_WRITES; I++) {
    Check(Dp[I].Off == 0xEEEEEEEEu && Dp[I].Val == 0xEEEEEEEEu, "dp short word %u untouched", I + 1u);
  }
}

// =====================================================================================================================
// DSP-TOP-ILACE vidpn：隔行的报告、扫描顺序与提交匹配
// =====================================================================================================================
// 模式的值取 expect.txt 第 3、4 节：1080i60（VIC 5，也是 SAMZHE 显示器 EDID 里那条 CTA 项）为 74 250 kHz、
// 1920/2008/2052/2200、1080/1084/1094/1125（整帧值）、场频 60 Hz；1080i50（VIC 20）总列 2640、场频 50 Hz；
// 1080p60（VIC 16）为 148 500 kHz 的参照。报告出的总尺寸、行频、像素时钟与场频逐项钉住：
// 1080i60 = 2200×1125、33 750 Hz、74 250 000 Hz、60 000/1000；1080i50 = 2640×1125、28 125 Hz、50 000/1000。
void
TestInterlacedVidpn (void)
{
  RKG_DISP_EDID_MODE     I60;
  RKG_DISP_EDID_MODE     I50;
  RKG_DISP_EDID_MODE     P60;
  RKG_DISP_EDID_MODE     P30;
  RKG_DISP_EDID_MODE     M[3];
  RKG_DISP_EDID_MODE     Rep[3];
  RKG_DISP_EDID_MODE     Bad;
  RKG_DISP_REPORT_SIGNAL R;
  RKG_DISP_SIGNAL_KEY    Want;
  RKG_DISP_EDID_MODE     Twin[2];
  uint32_t               N;

  Section("DSP-TOP-ILACE vidpn");

  memset(&I60, 0, sizeof(I60));
  I60.ClockKhz = 74250u;
  I60.HDisplay = 1920u;
  I60.HSyncStart = 2008u;
  I60.HSyncEnd = 2052u;
  I60.HTotal = 2200u;
  I60.VDisplay = 1080u;
  I60.VSyncStart = 1084u;
  I60.VSyncEnd = 1094u;
  I60.VTotal = 1125u;
  I60.HSyncPositive = 1u;
  I60.VSyncPositive = 1u;
  I60.Vic = 5u;
  I60.Interlaced = 1u;
  I50 = I60;
  I50.HSyncStart = 2448u;
  I50.HSyncEnd = 2492u;
  I50.HTotal = 2640u;
  I50.Vic = 20u;
  P60 = I60;
  P60.ClockKhz = 148500u;
  P60.VSyncEnd = 1089u;
  P60.Vic = 16u;
  P60.Interlaced = 0u;
  P30 = I60;                                     // VIC 34：五项时间参数与 1080i60 相同，只差隔行位
  P30.VSyncEnd = 1089u;
  P30.Vic = 34u;
  P30.Interlaced = 0u;

  // ---- 报告：1080i60 的整帧总尺寸、场频、行频与扫描顺序 ------------------------------------------------------------
  Check(RkgDispCalcReportSignal(&I60, &R) == 1u && R.HActive == 1920u && R.VActive == 1080u && R.HTotal == 2200u &&
            R.VTotal == 1125u && R.VSyncNum == 60000u && R.VSyncDen == 1000u && R.HSyncHz == 33750u &&
            R.PixelRateHz == 74250000u && R.ScanLineOrdering == RKG_DISP_SCAN_ILACE_UPPER,
        "1080i60: active 1920x1080, total 2200x1125, vsync 60000/1000 (field rate), hsync 33750 hz, pixel 74250000 hz, "
        "interlaced upper field first");
  Check(RkgDispCalcReportSignal(&I50, &R) == 1u && R.HTotal == 2640u && R.VTotal == 1125u && R.VSyncNum == 50000u &&
            R.VSyncDen == 1000u && R.HSyncHz == 28125u && R.ScanLineOrdering == RKG_DISP_SCAN_ILACE_UPPER,
        "1080i50: total 2640x1125, vsync 50000/1000, hsync 28125 hz, interlaced upper field first");
  Check(RkgDispCalcReportSignal(&P60, &R) == 1u && R.VSyncNum == 148500000u && R.VSyncDen == 2475000u &&
            R.HSyncHz == 67500u && R.ScanLineOrdering == RKG_DISP_SCAN_PROGRESSIVE,
        "1080p60: vsync 148500000/2475000 unchanged, progressive");
  Bad = P60;
  Bad.VTotal = 0u;
  Check(RkgDispCalcReportSignal(&Bad, &R) == 0u && R.HTotal == 0u && R.ScanLineOrdering == 0u,
        "an unusable timing: 0 and every field cleared");
  Check(RkgDispCalcReportSignal(&I60, NULL) == 0u && RkgDispCalcReportSignal(NULL, &R) == 0u,
        "a null mode or a null output: 0");

  // ---- 扫描顺序只收逐行与隔行上场优先 ------------------------------------------------------------------------------
  Check(RkgDispCalcScanOrderOk(1u) == 1u && RkgDispCalcScanOrderOk(2u) == 1u && RkgDispCalcScanOrderOk(0u) == 0u &&
            RkgDispCalcScanOrderOk(3u) == 0u && RkgDispCalcScanOrderOk(255u) == 0u,
        "scan ordering: 1 (progressive) and 2 (interlaced upper) accepted, 0, 3 and 255 (other) refused");
  Check(strcmp(RkgDispCalcScanOrderName(2u), "interlaced upper field first") == 0 &&
            strcmp(RkgDispCalcScanOrderName(1u), "progressive") == 0 &&
            strcmp(RkgDispCalcScanOrderName(3u), "interlaced lower field first") == 0 &&
            strcmp(RkgDispCalcScanOrderName(0u), "uninitialized") == 0 &&
            strcmp(RkgDispCalcScanOrderName(255u), "other") == 0,
        "scan ordering names");

  // ---- 提交匹配：同宽高同场频的逐行与隔行各对上自己的一条 ------------------------------------------------------------
  M[0] = P60;
  M[1] = I60;
  M[2] = P30;
  Check(RkgDispCalcReportSignal(&I60, &R) == 1u, "1080i60 report for the match key");
  memset(&Want, 0, sizeof(Want));
  Want.Width = R.HActive;
  Want.Height = R.VActive;
  Want.HTotal = R.HTotal;
  Want.VTotal = R.VTotal;
  Want.PixelRateHz = R.PixelRateHz;
  Want.VSyncNum = R.VSyncNum;                    // 系统 pin 回来的就是报告的场频
  Want.VSyncDen = R.VSyncDen;
  Check(RkgDispCalcModeMatch(M, 3u, &Want, 1u) == 1u,
        "match interlaced: the 1080i60 pin (60 hz field) picks the interlaced entry, not 1080p60 (index 0)");
  Check(RkgDispCalcModeMatch(M, 3u, &Want, 0u) == RKG_DISP_MODE_NO_MATCH,
        "match: an interlaced pin with the progressive ordering finds nothing");
  Bad = I50;                                     // 1080i50 的场频与总列数都不是 1080i60 那条
  Check(RkgDispCalcReportSignal(&Bad, &R) == 1u, "1080i50 report for the match key");
  Want.HTotal = R.HTotal;
  Want.VSyncNum = R.VSyncNum;
  Want.VSyncDen = R.VSyncDen;
  Check(RkgDispCalcModeMatch(M, 3u, &Want, 1u) == RKG_DISP_MODE_NO_MATCH,
        "match interlaced: a 1080i50 pin (50 hz field, 2640 columns) is not the 1080i60 entry");
  Check(RkgDispCalcReportSignal(&P60, &R) == 1u, "1080p60 report for the match key");
  Want.Width = R.HActive;
  Want.Height = R.VActive;
  Want.HTotal = R.HTotal;
  Want.VTotal = R.VTotal;
  Want.PixelRateHz = R.PixelRateHz;
  Want.VSyncNum = R.VSyncNum;
  Want.VSyncDen = R.VSyncDen;
  Check(RkgDispCalcModeMatch(M, 3u, &Want, 0u) == 0u,
        "match progressive: the 1080p60 pin picks the progressive entry, not the interlaced one");

  // ---- 去重与 CTA 项：隔行的一条不被逐行的同尺寸、同帧频那条并掉，也不被换成逐行的 CTA 项 ---------------------------
  M[0] = I60;
  M[1] = P60;
  M[2] = P30;
  N = RkgDispCalcPort1ReportModes(M, 3u, Rep, 3u);
  Check(N == 3u && Rep[0].Interlaced == 1u && Rep[0].Vic == 5u && Rep[1].Interlaced == 0u && Rep[1].Vic == 16u &&
            Rep[2].Interlaced == 0u,
        "report: 1080i60, 1080p60 and 1080p30 are three entries in edid order (%u modes)", N);
  Twin[0] = I60;                                 // 隔行的详细时序（VIC 0）
  Twin[0].Vic = 0u;
  Twin[1] = P30;
  Twin[1].VSyncEnd = I60.VSyncEnd;               // 九项与它相同，只有隔行位不同
  Check(RkgDispCalcModeCtaTwin(Twin, 2u, 0u) == 0u,
        "cta twin: an interlaced detailed timing does not pick the progressive cta entry with the same nine values");
  Twin[1] = I60;                                 // 同一隔行时序的 CTA 项才是它的同一条
  Twin[1].Vic = 34u;
  Check(RkgDispCalcModeCtaTwin(Twin, 2u, 0u) == 1u, "cta twin: the interlaced entry with the same nine values");
}

// =====================================================================================================================
// DSP-TOP-ILACE scanline：隔行按 VOP2 的行计数（整帧范围取模），逐行仍按时间估算
// =====================================================================================================================
// 一组 1080i60 的读回（形状同开发板 1080p60 的 0x04650005）：VTOTAL_VS_END 的高半字 = 1125（两场各 562 行，整帧
// 2 × 562 + 1），DSP_VACT_ST_END 0x00140230 是第一场的 20～560，DSP_VACT_ST_END_F1 0x02470463 是第二场的 583～1123。
// 行计数数整帧，0 是第一场的场同步起点：第一场的有效区从计数 20 起，第二场从 583 起（不是 20 + 540 = 560，第二场的
// 场同步与后肩排在第一场的场后肩之后）。
void
TestInterlacedScanLine (void)
{
  RKG_DISP_SCAN_DESC      S;
  RKG_DISP_SCAN_VCNT_VIEW V;
  uint32_t                Line;
  uint32_t                Blank;

  Section("DSP-TOP-ILACE scanline");

  memset(&V, 0, sizeof(V));
  V.TotalLines = 1125u;
  V.ActiveStart = RkgDispCalcScanActiveStart(0x00140230u);       // 20
  V.ActiveLines = RkgDispCalcScanActive(0x00140230u, 1u);        // 1080
  V.Field1Start = RkgDispCalcScanActiveStart(0x02470463u);       // 583
  V.FieldLines = (0x02470463u & RKG_DISP_VOP2_VP_VS_END_MASK) - V.Field1Start;   // 1123 − 583 = 540
  Check(V.ActiveStart == 20u && V.ActiveLines == 1080u && V.Field1Start == 583u && V.FieldLines == 540u,
        "1080i60 readback: field 1 active at 20, field 2 active at %u, %u lines a field", V.Field1Start,
        V.FieldLines);

  // ---- 第一场的有效区：计数 20～559 是第 0～539 行 ---------------------------------------------------------------
  Check(RkgDispCalcScanLineVcnt(&V, 20u, &Line, &Blank) == 1u && Line == 0u && Blank == 0u,
        "interlaced counter 20 (first active line of field 1): line 0, not blank");
  Check(RkgDispCalcScanLineVcnt(&V, 559u, &Line, &Blank) == 1u && Line == 539u && Blank == 0u,
        "interlaced counter 559 (last active line of field 1): line 539, not blank");

  // ---- 第二场的有效区：计数 583～1122 接在第 540～1079 行 -------------------------------------------------------
  Check(RkgDispCalcScanLineVcnt(&V, 583u, &Line, &Blank) == 1u && Line == 540u && Blank == 0u,
        "interlaced counter 583 (first active line of field 2): line 540, not blank");
  Check(RkgDispCalcScanLineVcnt(&V, 1122u, &Line, &Blank) == 1u && Line == 1079u && Blank == 0u,
        "interlaced counter 1122 (last active line of field 2): line 1079, not blank");

  // ---- 消隐：两场的场同步与前后肩，报最后一有效行 ---------------------------------------------------------------
  Check(RkgDispCalcScanLineVcnt(&V, 0u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "interlaced counter 0 (field 1 vsync): blank, reports 1079");
  Check(RkgDispCalcScanLineVcnt(&V, 19u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "interlaced counter 19 (last back porch line of field 1): blank");
  Check(RkgDispCalcScanLineVcnt(&V, 560u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u &&
        RkgDispCalcScanLineVcnt(&V, 562u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "interlaced counter 560 (front porch of field 1) and 562 (field 2 vsync): blank");
  Check(RkgDispCalcScanLineVcnt(&V, 1123u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "interlaced counter 1123 (front porch of field 2): blank");

  // ---- 超过整帧总行数取模 --------------------------------------------------------------------------------------
  Check(RkgDispCalcScanLineVcnt(&V, 1125u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "interlaced counter 1125 (one frame past, wraps to 0): blank");
  Check(RkgDispCalcScanLineVcnt(&V, 1145u, &Line, &Blank) == 1u && Line == 0u && Blank == 0u,
        "interlaced counter 1145 (1125 + 20): wraps to the first active line 0");
  Check(RkgDispCalcScanLineVcnt(&V, 8191u, &Line, &Blank) == 1u && Line == 296u && Blank == 0u,
        "interlaced counter 8191 (0x1FFF, the widest the 13-bit field reads): wraps to line 296");

  // ---- 逐行走同一个换算：一场的行数为 0 表示只有一个有效区 -----------------------------------------------------
  memset(&V, 0, sizeof(V));
  V.TotalLines = 1125u;
  V.ActiveStart = RkgDispCalcScanActiveStart(0x00290461u);       // 41
  V.ActiveLines = RkgDispCalcScanActive(0x00290461u, 0u);        // 1080
  Check(RkgDispCalcScanLineVcnt(&V, 41u, &Line, &Blank) == 1u && Line == 0u && Blank == 0u,
        "progressive through the same converter: counter 41 is line 0");
  Check(RkgDispCalcScanLineVcnt(&V, 40u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "progressive through the same converter: counter 40 is still blanking");

  // ---- 行数自相矛盾或没提交：算不出来，两个输出都清零 -----------------------------------------------------------
  memset(&V, 0, sizeof(V));
  V.TotalLines = 1125u;
  V.ActiveStart = 20u;
  V.ActiveLines = 1080u;
  V.Field1Start = 583u;
  V.FieldLines = 540u;
  Line = 0x1234u;
  Blank = 0x5678u;
  Check(RkgDispCalcScanLineVcnt(NULL, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "NULL view: 0, outputs cleared");
  Line = 0x1234u;
  Blank = 0x5678u;
  Check(RkgDispCalcScanLineVcnt(&V, 500u, NULL, &Blank) == 0u && Blank == 0u,
        "NULL ScanLine: 0, InVerticalBlank cleared");
  Line = 0x1234u;
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, NULL) == 0u && Line == 0u,
        "NULL InVerticalBlank: 0, ScanLine cleared");
  V.TotalLines = 0u;
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "total lines 0: 0, outputs cleared");
  V.TotalLines = 1125u;
  V.ActiveLines = 0u;
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "active lines 0 (no mode committed): 0, outputs cleared");
  V.ActiveLines = 2000u;
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "active lines above total lines: 0, outputs cleared");
  V.ActiveLines = 1080u;
  V.FieldLines = 1080u;                          // 一场的行不少于整帧：换算出来的行号会越过有效区
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "field lines not below the frame lines: 0, outputs cleared");
  V.FieldLines = 540u;
  V.Field1Start = 20u;                           // 第二场起点不在第一场之后
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "field 2 start not above field 1 start: 0, outputs cleared");
  V.Field1Start = 1125u;                         // 第二场起点越过整帧的总行数
  Check(RkgDispCalcScanLineVcnt(&V, 500u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
        "field 2 start at the frame total: 0, outputs cleared");

  // ---- 逐行仍走时间估算：同一组总行数与有效行，按时间算出的行号与 D8 各格相同 ----------------------------------
  memset(&S, 0, sizeof(S));
  S.Vsync100ns = 0x1000000ull;
  S.Period100ns = 900000ull;                          // 每行 800 qpc
  S.TotalLines = 1125u;
  S.ActiveLines = 1080u;
  S.Now100ns = S.Vsync100ns + 500ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1u && Line == 500u && Blank == 0u,
        "progressive estimate: half a 900000 qpc frame is line 500 of 1125, not blank");
  S.Now100ns = S.Vsync100ns + 1080ull * 800ull;
  Check(RkgDispCalcScanLine(&S, 0u, &Line, &Blank) == 1u && Line == 1079u && Blank == 1u,
        "progressive estimate: first blanking line still 1079, blank");
}

