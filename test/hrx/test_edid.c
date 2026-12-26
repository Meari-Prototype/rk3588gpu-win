// test_edid.c：hosttest_hrx 的用例之一，覆盖 EDID——写 EDID 的寄存器序列与写入后的校验、读回比较、DDC 两根线
//   与 HPD 脚的电平、HPD 读改写与 POWERPROVIDED、DDC 脚、两档 EDID 的生成与变体。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-CTRL-EDID（两档 EDID 的生成，hrx_edid.h；写 EDID 的四项寄存器序列与写入后的
//   校验纯函数 HrxVerifyEdidWrite，hrx_calc.h）：生成部分输入是 controller/design.md
//   "HRX-CAP-CTRL-EDID"一节的内容表与 controller/platform.md"EDID 与 CTA-861"的时序取值；
//   解析核对另编译 driver/dispout_edid.c，用 RkgDispEdidParseEx 解析生成的 EDID（该文件
//   只编译，不修改）。写序列核对四项（寄存器、掩码、写值与次序），第 1 项按开发板实测的
//   PHY_CONFIG 0x00000103 算出清两位后的 0x00000100。校验纯函数在模拟存储上
//   核对四种情况：第一遍从第 1 字节起、第二遍从第 0 字节起判一致，第 0 档第一遍相等 107、
//   第 1 档 97（开发板实测）；两遍都从第 0 字节起判一致、第一遍 256；两遍都从第 1 字节起
//   判不一致、首个不同偏移 0；存储里有一字节确实写错判不一致、偏移与两个值都对。读起点
//   错开一位的模型按开发板实测构造：越界取 0x00，前 8 字节 FF FF FF FF FF FF 00 49。
//   等待回调核对按次序调用两次、每次 10 ms。输入是两档 HrxBuildEdid 与开发板实测取值。
//   另有开发板实测的 256 × 0x71 读回（HPD 已置、信号源读过之后）进校验：判不一致、只有 1 个取值。
//   读出与期望字节的比较 HrxEdidCompare（edid compare 组）输入开发板实测的三种读回：256 × 0x71、
//   256 × 0x00（掩码写成位号时）、错开一个字节（相等 107），另加一致、存着另一档、末字节写错、
//   0 个字节；不同取值个数用另一种算法对照。
//   DDC 两根线与 HPD 脚的电平采样（ddc lines 组，HrxGpio3Readable 与 HrxDdcBusCount）：门控判定输入
//   开发板实测的 CLKGATE_CON(17) = 0x00000000；GPIO3 的 EXT_PORT 在开发板上还没有读过，计数用设想值。
#include "hosttest_hrx.h"

// 从"第 1 字节起"读满 256 次时，最后一次的下标是 256，超出存储（合法下标 0..255）。
// 前 255 次与写入字节错开一位比较：第 0 档相等 107、第 1 档 97（开发板实测）。
// 第 0 档存储末字节是 0xB6；越界处若返回 0xB6，相等数会多 1，与实测不符。
// 因此越界取值取 0x00，这个取值是为与开发板实测的相等数一致。
#define HRX_TEST_EDID_PAST_END 0x00u

// 校验纯函数的模拟存储：两遍读各有起点（0 = 第 0 字节起，1 = 第 1 字节起），
// Wait 记下每次的毫秒数，Read 按当前遍的起点从存储取字节。
typedef struct {
  uint8_t  Storage[HRX_EDID_SIZE];
  uint32_t Origin[2];
  uint32_t ReadCount;
  uint32_t WaitCount;
  uint32_t WaitMs[4];
} HRX_TEST_VERIFY_CTX;

// 等待回调：按次序记下每次的毫秒数。
static void
VerifyWait (void *Cookie, uint32_t Ms)
{
  HRX_TEST_VERIFY_CTX *c = (HRX_TEST_VERIFY_CTX *)Cookie;

  if (c->WaitCount < 4u) {
    c->WaitMs[c->WaitCount] = Ms;
  }
  c->WaitCount++;
}

// 读出 256 字节回调：按当前遍的起点从模拟存储取字节，越界取 HRX_TEST_EDID_PAST_END。
static void
VerifyRead (void *Cookie, uint8_t *Out)
{
  HRX_TEST_VERIFY_CTX *c = (HRX_TEST_VERIFY_CTX *)Cookie;
  uint32_t origin = (c->ReadCount < 2u) ? c->Origin[c->ReadCount] : 0u;
  uint32_t k;

  for (k = 0u; k < HRX_EDID_SIZE; k++) {
    uint32_t idx = k + origin;

    Out[k] = (idx < HRX_EDID_SIZE) ? c->Storage[idx] : (uint8_t)HRX_TEST_EDID_PAST_END;
  }
  c->ReadCount++;
}

// 在模拟存储上跑校验纯函数。BadIndex 小于 HRX_EDID_SIZE 时，把该存储字节设为 BadValue，
// 用来核对"存储里有一字节确实写错"。
static void
RunVerify (const uint8_t *Expected, uint32_t Origin1, uint32_t Origin2,
           uint32_t BadIndex, uint32_t BadValue,
           HRX_TEST_VERIFY_CTX *Ctx, HRX_EDID_VERIFY_RESULT *Out)
{
  static const HRX_EDID_VERIFY_CALLBACKS cb = { VerifyWait, VerifyRead };

  memcpy(Ctx->Storage, Expected, HRX_EDID_SIZE);
  if (BadIndex < HRX_EDID_SIZE) {
    Ctx->Storage[BadIndex] = (uint8_t)BadValue;
  }
  Ctx->Origin[0] = Origin1;
  Ctx->Origin[1] = Origin2;
  Ctx->ReadCount = 0u;
  Ctx->WaitCount = 0u;
  memset(Ctx->WaitMs, 0, sizeof(Ctx->WaitMs));
  HrxVerifyEdidWrite(Expected, &cb, Ctx, Out);
}

// 写 EDID 序列在模拟寄存器上的执行：模拟序列里出现的读改写寄存器、定时器基准与 MAINUNIT_0
// 的状态，256 字节一项只计数。
// DMA_CONFIG11 的 bit7（EDID_WRITE_EN）读回恒为 0：开发板实测写入 0x600100D0 后读回
// 0x60010050，而随后写的 256 个字节都进了存储。
// MAINUNIT_0_INT_STATUS：写定时器基准后置 bit26（模拟锁定；NoLock 为 1 时不置，模拟屏蔽关闭
// 时状态不记录事件），写清除寄存器按位清掉。
typedef struct {
  uint32_t PhyConfig;
  uint32_t Hdcp2Config;
  uint32_t I2cSlaveConfig1;
  uint32_t ScdcRegbankConfig0;
  uint32_t DmaConfig11;
  uint32_t TimerRefBase;
  uint32_t Mu0Status;
  uint32_t NoLock;            // 1 = 写基准后不置锁定位
  uint32_t Dma11Write[4];     // 依次写进 DMA_CONFIG11 的整字
  uint32_t Dma11WriteCount;
  uint32_t I2cWriteCount;     // 写 I2C_SLAVE_CONFIG1 的次数
  uint32_t I2cBeforeBytes;    // 1 = 写 I2C_SLAVE_CONFIG1 发生在写 256 字节之前
  uint32_t PrepWrites;        // HDCP2_CONFIG、SCDC_REGBANK_CONFIG0 与定时器基准的写入次数（都应在写字节之前）
  uint32_t PrepAfterBytes;    // 上一项里发生在写字节之后的次数
  uint32_t ClearStatusRead;   // CLEAR 项写之前读到的状态（应为清除寄存器 - 0x8 的读数）
  uint32_t ClearBeforeBase;   // 1 = 清锁定位发生在写基准之前
  uint32_t PollDone;
  uint32_t PollMs;
  uint32_t BytesWritten;
  uint32_t Unknown;           // 序列碰到了模拟以外的偏移
} HRX_TEST_EDID_REGS;

static uint32_t *
EdidRegSlot (HRX_TEST_EDID_REGS *R, uint32_t Offset)
{
  if (Offset == HRX_CTRL_PHY_CONFIG) {
    return &R->PhyConfig;
  }
  if (Offset == HRX_CTRL_HDCP2_CONFIG) {
    return &R->Hdcp2Config;
  }
  if (Offset == HRX_CTRL_I2C_SLAVE_CONFIG1) {
    return &R->I2cSlaveConfig1;
  }
  if (Offset == HRX_CTRL_SCDC_REGBANK_CONFIG0) {
    return &R->ScdcRegbankConfig0;
  }
  if (Offset == HRX_CTRL_DMA_CONFIG11) {
    return &R->DmaConfig11;
  }
  R->Unknown++;
  return NULL;
}

// 与 hrx_hw.c 的执行同一套语义：UPDATE 读、按掩码改、写；WRITE 整字写；CLEAR 先读状态再写
// 清除寄存器；POLL 每 1 ms 判一次，至多 Ms 毫秒。
static void
RunEdidPlan (const HRX_EDID_PLAN *P, HRX_TEST_EDID_REGS *R)
{
  uint32_t i;

  for (i = 0u; i < P->Count; i++) {
    const HRX_EDID_OP *op = &P->Op[i];
    uint32_t          *slot;
    uint32_t           old;
    uint32_t           v;

    if (op->Kind == HRX_EDID_OP_BYTES) {
      R->BytesWritten += HRX_EDID_SIZE;
      continue;
    }
    if (op->Kind == HRX_EDID_OP_WRITE) {
      if (op->Offset != HRX_CTRL_GLOBAL_TIMER_REF_BASE) {
        R->Unknown++;
        continue;
      }
      R->TimerRefBase = op->Value;
      R->PrepWrites++;
      R->PrepAfterBytes += (R->BytesWritten != 0u) ? 1u : 0u;
      if (!R->NoLock) {
        R->Mu0Status |= HRX_CTRL_TIMER_BASE_LOCKED_MASK;
      }
      continue;
    }
    if (op->Kind == HRX_EDID_OP_CLEAR) {
      if (op->Offset != HRX_CTRL_MAINUNIT_0_INT_CLEAR ||
          op->Offset - HRX_CTRL_INT_STATUS_FROM_CLEAR != HRX_CTRL_MAINUNIT_0_INT_STATUS) {
        R->Unknown++;
        continue;
      }
      R->ClearStatusRead = R->Mu0Status;
      R->Mu0Status &= ~op->Value;
      R->ClearBeforeBase = (R->TimerRefBase == 0u) ? 1u : 0u;
      continue;
    }
    if (op->Kind == HRX_EDID_OP_POLL) {
      uint32_t ms = 0u;

      if (op->Offset != HRX_CTRL_MAINUNIT_0_INT_STATUS) {
        R->Unknown++;
        continue;
      }
      while (!HrxEdidPollDone(op, R->Mu0Status) && ms < op->Ms) {
        ms++;
      }
      R->PollDone = HrxEdidPollDone(op, R->Mu0Status) ? 1u : 0u;
      R->PollMs = ms;
      continue;
    }
    slot = EdidRegSlot(R, op->Offset);
    if (slot == NULL) {
      continue;
    }
    if (op->Offset == HRX_CTRL_HDCP2_CONFIG || op->Offset == HRX_CTRL_SCDC_REGBANK_CONFIG0) {
      R->PrepWrites++;
      R->PrepAfterBytes += (R->BytesWritten != 0u) ? 1u : 0u;
    }
    old = *slot;
    if (op->Offset == HRX_CTRL_DMA_CONFIG11) {
      old &= ~HRX_CTRL_EDID_WRITE_EN_MASK;    // 写使能读回为 0（开发板实测）
    }
    v = HrxCtrlUpdateValue(old, op->Mask, op->Value);
    *slot = v;
    if (op->Offset == HRX_CTRL_DMA_CONFIG11 && R->Dma11WriteCount < 4u) {
      R->Dma11Write[R->Dma11WriteCount++] = v;
    }
    if (op->Offset == HRX_CTRL_I2C_SLAVE_CONFIG1) {
      R->I2cWriteCount++;
      R->I2cBeforeBytes = (R->BytesWritten == 0u) ? 1u : 0u;
    }
  }
}

// =====================================================================================================================
// 写 EDID 的十项寄存器序列（HRX-CAP-CTRL-EDID 的"写入与回读"）与写入后的校验纯函数：
// 序列核对寄存器、掩码、写值与次序，并在模拟寄存器上执行一遍；HrxVerifyEdidWrite 在模拟存储上
// 核对四种读起点组合与一个真实写错的字节，输入取两档 HrxBuildEdid 与开发板实测取值。
// =====================================================================================================================
void
TestEdidSequence (void)
{
  // 开发板实测：edid write 0 写入后，单独回读的前 16 字节。
  static const uint8_t kBoardHead[16] = {
    0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u,
    0x49u, 0x70u, 0x08u, 0x30u, 0x00u, 0x00u, 0x00u, 0x00u
  };
  // 开发板实测：写完之后紧接着的那一遍读错开一个字节，回读的前 8 字节。
  static const uint8_t kBoardShifted[8] = {
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u, 0x49u
  };
  HRX_EDID_PLAN           p;
  HRX_TEST_VERIFY_CTX     ctx;
  HRX_EDID_VERIFY_RESULT  r;
  uint8_t                 ed0[HRX_EDID_SIZE];
  uint8_t                 ed1[HRX_EDID_SIZE];
  uint32_t                bad;

  Section("edid sequence");

  // 真实输入：两档 EDID 由 HrxBuildEdid 生成，开发板上 edid write 0/1 写入的就是它们。
  Check(HrxBuildEdid(0u, ed0) == 0 && HrxBuildEdid(1u, ed1) == 0,
        "both profiles build (0 = success)");
  Check(memcmp(ed0, kBoardHead, sizeof(kBoardHead)) == 0,
        "profile 0 first 16 bytes match the board read of the stored EDID");
  Check(ed0[0] == 0x00u && ed0[255] == 0xB6u,
        "profile 0 byte 0 is 0x00 and the last byte is 0xB6");
  Check(HRX_TEST_EDID_PAST_END != ed0[255],
        "the past-end read value differs from the last stored byte");

  // ---- 写序列：十项，核对寄存器、掩码、写值与次序 ----
  HrxBuildEdidWritePlan(&p);
  Check(p.Count == HRX_EDID_OP_MAX && p.Count == 10u,
        "ten steps: wake PHY, HDCP2 switch override, SDA hold, SCDC sink version, timer base (clear, write, wait),"
        " write enable + slave address, 256 bytes, clear both enables");
  Check(p.Op[0].Kind == HRX_EDID_OP_UPDATE && p.Op[0].Offset == HRX_CTRL_PHY_CONFIG &&
        p.Op[0].Mask == HRX_CTRL_PHY_WAKE_MASK && p.Op[0].Value == 0u,
        "step 1: PHY_CONFIG mask 0x3, value 0 clears PHY_RESET and PHY_PDDQ before EDID is written");
  Check(HrxCtrlUpdateValue(0x00000103u, p.Op[0].Mask, p.Op[0].Value) == 0x00000100u,
        "step 1 on the board reading 0x00000103 leaves 0x00000100 (HDMI_DISABLE stays set)");
  Check(HRX_CTRL_HDCP2_CONFIG == 0x02F0u && HRX_CTRL_HDCP2_SWITCH_MASK == 0x6u && HRX_CTRL_HDCP2_SWITCH_VALUE == 0x2u,
        "HDCP2_CONFIG at 0x02F0: bit2 override value, bit1 override enable (mainline writes enable 1, value 0)");
  Check(p.Op[1].Kind == HRX_EDID_OP_UPDATE && p.Op[1].Offset == HRX_CTRL_HDCP2_CONFIG &&
        p.Op[1].Mask == 0x6u && p.Op[1].Value == 0x2u && strcmp(p.Op[1].Name, "HDCP2_CONFIG") == 0,
        "step 2: HDCP2_CONFIG mask 0x6, value 0x2 (switch override on, override value 0)");
  Check(HRX_CTRL_I2C_SLAVE_CONFIG1 == 0x0164u && HRX_CTRL_I2C_SDA_HOLD_MASK == 0x0000FFFFu &&
        HRX_CTRL_I2C_SDA_OUT_HOLD == 0x80u && HRX_CTRL_I2C_SDA_IN_HOLD == 0x15u &&
        HRX_CTRL_I2C_SDA_HOLD_VALUE == 0x8015u,
        "I2C_SLAVE_CONFIG1 at 0x0164: [15:8] SDA out hold 0x80, [7:0] SDA in hold 0x15 (both Linux drivers)");
  Check(p.Op[2].Kind == HRX_EDID_OP_UPDATE && p.Op[2].Offset == HRX_CTRL_I2C_SLAVE_CONFIG1 &&
        p.Op[2].Mask == 0x0000FFFFu && p.Op[2].Value == 0x00008015u &&
        strcmp(p.Op[2].Name, "I2C_SLAVE_CONFIG1") == 0,
        "step 3: I2C_SLAVE_CONFIG1 mask 0xFFFF, value 0x8015");
  Check(p.Op[3].Kind == HRX_EDID_OP_UPDATE && p.Op[3].Offset == 0x05C0u && p.Op[3].Mask == 0xFFu &&
        p.Op[3].Value == 0x01u && strcmp(p.Op[3].Name, "SCDC_REGBANK_CONFIG0") == 0,
        "step 4: SCDC_REGBANK_CONFIG0 (0x05C0) mask 0xFF, sink version 1");
  Check(HRX_CTRL_MAINUNIT_0_INT_STATUS == 0x5010u && HRX_CTRL_MAINUNIT_0_INT_MASK_N == 0x5014u &&
        HRX_CTRL_MAINUNIT_0_INT_CLEAR == 0x5018u && HRX_CTRL_TIMER_BASE_LOCKED_MASK == 0x04000000u &&
        HRX_CTRL_MAINUNIT_0_INT_CLEAR - HRX_CTRL_INT_STATUS_FROM_CLEAR == HRX_CTRL_MAINUNIT_0_INT_STATUS,
        "MAINUNIT_0 group: status 0x5010, mask 0x5014, clear 0x5018 (status = clear - 8), TIMER_BASE_LOCKED bit26");
  Check(p.Op[4].Kind == HRX_EDID_OP_CLEAR && p.Op[4].Offset == HRX_CTRL_MAINUNIT_0_INT_CLEAR &&
        p.Op[4].Value == 0x04000000u,
        "step 5: clear TIMER_BASE_LOCKED only (0x04000000 to MAINUNIT_0_INT_CLEAR, status read first)");
  Check(p.Op[5].Kind == HRX_EDID_OP_WRITE && p.Op[5].Offset == 0x0028u && p.Op[5].Value == 428571429u &&
        p.Op[5].Value == 0x198B7B25u && strcmp(p.Op[5].Name, "GLOBAL_TIMER_REF_BASE") == 0,
        "step 6: GLOBAL_TIMER_REF_BASE (0x0028) written 428571429 = 0x198B7B25, not read back");
  Check(p.Op[6].Kind == HRX_EDID_OP_POLL && p.Op[6].Offset == HRX_CTRL_MAINUNIT_0_INT_STATUS &&
        p.Op[6].Mask == 0x04000000u && p.Op[6].Value == 0x04000000u && p.Op[6].Ms == 20u,
        "step 7: wait at most 20 ms for TIMER_BASE_LOCKED in MAINUNIT_0_INT_STATUS");
  Check(p.Op[7].Kind == HRX_EDID_OP_UPDATE && p.Op[7].Offset == HRX_CTRL_DMA_CONFIG11 &&
        p.Op[7].Mask == 0x1FFu && p.Op[7].Value == 0xD0u,
        "step 8: DMA_CONFIG11 mask 0x1FF, value 0xD0 = WRITE_EN (0x80) | slave address 0x50");
  Check(p.Op[8].Kind == HRX_EDID_OP_BYTES && p.Op[8].Read == 0u &&
        p.Op[8].Offset == HRX_CTRL_DMA_CONFIG10,
        "step 9: 256 bytes written to DMA_CONFIG10");
  Check(p.Op[9].Kind == HRX_EDID_OP_UPDATE && p.Op[9].Offset == HRX_CTRL_DMA_CONFIG11 &&
        p.Op[9].Mask == 0x180u && p.Op[9].Value == 0u,
        "step 10: DMA_CONFIG11 mask 0x180, value 0 clears both enables");

  // ---- 序列在模拟寄存器上执行一遍 ----
  // 开发板实测输入：PHY_CONFIG 上电后 0x00000100（旧驱动下为 0x00000103，两者都试）；
  // I2C_SLAVE_CONFIG1 上电后 0x00008015；DMA_CONFIG11 读 0x60010050（上一次写 EDID 的最后一项
  // 读回）；MAINUNIT_0_INT_STATUS 上电后 0xC40000C3（bit26 TIMER_BASE_LOCKED 已是 1）。
  // HDCP2_CONFIG 与 SCDC_REGBANK_CONFIG0 在开发板上还没有读过，取 0、全 1 与一个各段都不为 0
  // 的设想值。
  {
    static const uint32_t unread[3] = { 0x00000000u, 0xFFFFFFFFu, 0x12345678u };
    uint32_t k;

    for (k = 0u; k < 3u; k++) {
      HRX_TEST_EDID_REGS regs;

      memset(&regs, 0, sizeof(regs));
      regs.PhyConfig = (k == 0u) ? 0x00000100u : 0x00000103u;
      regs.Hdcp2Config = unread[k];
      regs.I2cSlaveConfig1 = 0x00008015u;
      regs.ScdcRegbankConfig0 = unread[k];
      regs.DmaConfig11 = 0x60010050u;
      regs.Mu0Status = 0xC40000C3u;
      RunEdidPlan(&p, &regs);
      Check(regs.Hdcp2Config == ((unread[k] & ~0x6u) | 0x2u),
            "HDCP2_CONFIG 0x%08X -> 0x%08X: override enable 1, override value 0, other bits kept",
            unread[k], regs.Hdcp2Config);
      Check(regs.ScdcRegbankConfig0 == ((unread[k] & 0xFFFFFF00u) | 0x01u),
            "SCDC_REGBANK_CONFIG0 0x%08X -> 0x%08X: sink version 1, bits 31..8 kept",
            unread[k], regs.ScdcRegbankConfig0);
      Check(regs.I2cWriteCount == 1u && regs.I2cBeforeBytes == 1u && regs.I2cSlaveConfig1 == 0x00008015u,
            "I2C_SLAVE_CONFIG1 board reading 0x00008015 stays 0x00008015: written once, before the bytes");
      Check(regs.PrepWrites == 3u && regs.PrepAfterBytes == 0u,
            "HDCP2_CONFIG, SCDC_REGBANK_CONFIG0 and the timer base are all written before the 256 bytes");
      Check(regs.ClearStatusRead == 0xC40000C3u && regs.ClearBeforeBase == 1u && regs.TimerRefBase == 428571429u,
            "lock bit cleared before the base is written (status read first: board value 0xC40000C3)");
      Check(regs.PollDone == 1u && regs.PollMs == 0u && regs.Mu0Status == 0xC40000C3u,
            "simulated lock after the base write: the wait ends at once, the other MAINUNIT_0 bits untouched");
      Check(regs.PhyConfig == 0x00000100u && regs.BytesWritten == HRX_EDID_SIZE && regs.Unknown == 0u,
            "PHY_CONFIG ends 0x00000100, 256 bytes written, no register outside the sequence touched");
      Check(regs.Dma11WriteCount == 2u && regs.Dma11Write[0] == 0x600100D0u && regs.Dma11Write[1] == 0x60010050u,
            "DMA_CONFIG11 from the board reading 0x60010050: writes 0x600100D0 then 0x60010050 (board-measured), "
            "bits 31..9 kept (got 0x%08X, 0x%08X)", regs.Dma11Write[0], regs.Dma11Write[1]);
    }
  }

  // 状态位在屏蔽关闭时不记录事件（设想输入）：等满 20 ms 判为没锁定，序列仍然走完。上电后
  // 状态里已有的锁定位（开发板实测 0xC40000C3）被第 5 项清掉，不会被当成本次的锁定。
  {
    HRX_TEST_EDID_REGS regs;
    HRX_EDID_PLAN      noClear;
    uint32_t           i;
    uint32_t           n = 0u;

    memset(&regs, 0, sizeof(regs));
    regs.PhyConfig = 0x00000100u;
    regs.I2cSlaveConfig1 = 0x00008015u;
    regs.DmaConfig11 = 0x60010050u;
    regs.Mu0Status = 0xC40000C3u;
    regs.NoLock = 1u;
    RunEdidPlan(&p, &regs);
    Check(regs.PollDone == 0u && regs.PollMs == 20u && regs.BytesWritten == HRX_EDID_SIZE &&
          regs.Dma11WriteCount == 2u,
          "no lock event: the wait gives up after 20 ms and the rest of the sequence still runs");
    // 去掉第 5 项（清锁定位）时，上电后留下的 bit26 会让等待立即"成功"：清这一位不可省。
    memset(&noClear, 0, sizeof(noClear));
    for (i = 0u; i < p.Count; i++) {
      if (p.Op[i].Kind != HRX_EDID_OP_CLEAR) {
        noClear.Op[n++] = p.Op[i];
      }
    }
    noClear.Count = n;
    memset(&regs, 0, sizeof(regs));
    regs.Mu0Status = 0xC40000C3u;
    regs.NoLock = 1u;
    regs.DmaConfig11 = 0x60010050u;
    RunEdidPlan(&noClear, &regs);
    Check(n == 9u && regs.PollDone == 1u && regs.PollMs == 0u,
          "without the clear step the stale reset-time lock bit (board 0xC40000C3) fakes a lock: the clear is needed");
  }

  // ---- 校验纯函数：四种情况 ----
  // (1) 开发板实测：第一遍从第 1 字节起、第二遍从第 0 字节起，判一致。
  //     第 0 档第一遍相等 107、第 1 档 97，前 8 字节 FF FF FF FF FF FF 00 49。
  RunVerify(ed0, 1u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.BadOffset == HRX_EDID_VERIFY_BAD_NONE,
        "pass 1 from byte 1, pass 2 from byte 0: judged consistent (pass 2 decides)");
  Check(r.Pass[0].Equal == 107u && memcmp(r.Pass[0].Head, kBoardShifted, 8) == 0,
        "board-measured pass 1: 107 equal, first 8 are FF FF FF FF FF FF 00 49");
  Check(r.Pass[1].Equal == HRX_EDID_SIZE && memcmp(r.Pass[1].Head, ed0, 8) == 0,
        "pass 2: 256 equal, first 8 are the stored EDID header");
  Check(ctx.WaitCount == 2u && ctx.WaitMs[0] == HRX_EDID_SETTLE_MS &&
        ctx.WaitMs[1] == HRX_EDID_SETTLE_MS && HRX_EDID_SETTLE_MS == 10u,
        "wait callback called twice in order, 10 ms each");

  // 第 1 档同样判一致，第一遍相等 97（开发板实测）。
  RunVerify(ed1, 1u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.Pass[0].Equal == 97u,
        "profile 1: pass 1 from byte 1 gives 97 equal (board-measured), still judged consistent");

  // (2) 两遍都从第 0 字节起：判一致，第一遍相等 256。
  RunVerify(ed0, 0u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.Pass[0].Equal == HRX_EDID_SIZE && r.Pass[1].Equal == HRX_EDID_SIZE,
        "both passes from byte 0: judged consistent, pass 1 has 256 equal");

  // (3) 两遍都从第 1 字节起：判不一致，首个不同偏移 0，wrote 0x00 read 0xFF。
  RunVerify(ed0, 1u, 1u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 0u && r.BadOffset == 0u && r.Wrote == 0x00u && r.Read == 0xFFu,
        "both passes from byte 1: judged inconsistent, first diff at byte 0 (wrote 0x00 read 0xFF)");

  // (4) 存储里有一字节确实写错：判不一致，偏移与两个值都对。校验不能只会放行。
  bad = 40u;
  RunVerify(ed0, 0u, 0u, bad, (uint32_t)(ed0[bad] ^ 0xFFu), &ctx, &r);
  Check(r.Match == 0u && r.BadOffset == bad && r.Wrote == ed0[bad] &&
        r.Read == (uint8_t)(ed0[bad] ^ 0xFFu),
        "one byte really wrong in storage: judged inconsistent, offset 40 and both values correct");
  Check(r.Distinct > 1u, "one wrong byte: pass 2 still reads many distinct values (%u)", r.Distinct);

  // (5) 开发板实测（第 31 包，HPD 已置、信号源读过之后的 hrxdiag edid read）：每次读都是 0x71。
  //     同样的读数若出现在写入后的校验里：判不一致，首个不同在字节 0（wrote 0x00 read 0x71），
  //     第二遍只有 1 个取值——与"读起点错开"（多个取值）分开。
  {
    static const HRX_EDID_VERIFY_CALLBACKS cb = { VerifyWait, VerifyRead };

    memset(ctx.Storage, 0x71, sizeof(ctx.Storage));
    ctx.Origin[0] = 0u;
    ctx.Origin[1] = 0u;
    ctx.ReadCount = 0u;
    ctx.WaitCount = 0u;
    HrxVerifyEdidWrite(ed0, &cb, &ctx, &r);
    Check(r.Match == 0u && r.BadOffset == 0u && r.Wrote == 0x00u && r.Read == 0x71u &&
          r.Pass[1].Equal == 3u && r.Distinct == 1u,
          "board readback of 256 x 0x71: inconsistent at byte 0 (wrote 0x00 read 0x71), 3 equal, 1 distinct value");
  }
  // 两遍从第 0 字节起判一致时，第二遍的不同取值个数就是这份 EDID 自身的取值个数（大于 1）。
  RunVerify(ed0, 0u, 0u, HRX_EDID_SIZE, 0u, &ctx, &r);
  Check(r.Match == 1u && r.Distinct > 1u, "consistent readback: pass 2 has %u distinct values", r.Distinct);
}

// =====================================================================================================================
// 读出与期望字节的比较（HRX-CAP-CTRL-EDID 的"存储核对与线电平"，hrx_calc.h 的 HrxEdidCompare）：
// 相等的个数、第一个不同的偏移与两个值、读出的不同取值个数。真实输入：开发板实测的三种读回——
// 第 31 包 HPD 已置、信号源读过之后的 256 × 0x71，0.0.1105.158 掩码写成位号时的 256 × 0x00，
// 写完紧接着那一遍的错开一个字节（相等 107）；另加一致、存着另一档、末字节写错与 0 个字节三种。
// =====================================================================================================================
void
TestEdidCompare (void)
{
  uint8_t          ed0[HRX_EDID_SIZE];
  uint8_t          ed1[HRX_EDID_SIZE];
  uint8_t          got[HRX_EDID_SIZE];
  HRX_EDID_COMPARE c;
  uint32_t         i;
  uint32_t         n71 = 0u;
  uint32_t         zeros = 0u;
  uint32_t         naive = 0u;
  uint32_t         v;

  Section("edid compare");
  Check(HrxBuildEdid(0u, ed0) == 0 && HrxBuildEdid(1u, ed1) == 0, "both profiles build");
  for (i = 0u; i < HRX_EDID_SIZE; i++) {
    n71 += (ed0[i] == 0x71u) ? 1u : 0u;
    zeros += (ed0[i] == 0x00u) ? 1u : 0u;
  }
  // 不同取值个数的对照值用另一种算法（逐个取值找一遍），不复用被测函数的位图。
  for (v = 0u; v < 256u; v++) {
    for (i = 0u; i < HRX_EDID_SIZE; i++) {
      if (ed0[i] == v) {
        naive++;
        break;
      }
    }
  }

  // 开发板实测：第 31 包 HPD 已置、信号源读过两轮之后，hrxdiag edid read 读回 256 字节全是 0x71。
  memset(got, 0x71, sizeof(got));
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(n71 == 3u && ed0[58] == 0x71u && ed0[131] == 0x71u && ed0[171] == 0x71u,
        "profile 0 holds 0x71 at 58 (DTD 1 byte 4), 131 (CTA byte 3) and 171 (native DTD byte 4) only");
  Check(c.Equal == 3u && c.BadOffset == 0u && c.Want == 0x00u && c.Got == 0x71u && c.Distinct == 1u,
        "board readback 256 x 0x71 vs profile 0: 3 equal, first at byte 0 (want 0x00 read 0x71), 1 distinct value");

  // 开发板实测：0.0.1105.158 读回全 0，日志 readback mismatch at byte 1: wrote 0xFF read 0x00。
  memset(got, 0x00, sizeof(got));
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(c.BadOffset == 1u && c.Want == 0xFFu && c.Got == 0x00u && c.Distinct == 1u && c.Equal == zeros,
        "board readback 256 x 0x00: first at byte 1 (want 0xFF read 0x00), %u equal (the zero bytes), 1 distinct",
        c.Equal);

  // 开发板实测：写完紧接着的那一遍从第 1 字节起读，末尾越界取 0x00：相等 107，首个不同在字节 0。
  for (i = 0u; i < HRX_EDID_SIZE; i++) {
    got[i] = (i + 1u < HRX_EDID_SIZE) ? ed0[i + 1u] : (uint8_t)HRX_TEST_EDID_PAST_END;
  }
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(c.Equal == 107u && c.BadOffset == 0u && c.Want == 0x00u && c.Got == 0xFFu && c.Distinct > 1u,
        "board pass shifted by one byte: 107 equal, first at byte 0 (want 0x00 read 0xFF), %u distinct values",
        c.Distinct);

  // 一致：256 相等，没有不同的偏移，不同取值个数与对照算法相同。
  c = HrxEdidCompare(ed0, ed0, HRX_EDID_SIZE);
  Check(c.Equal == HRX_EDID_SIZE && c.BadOffset == HRX_EDID_VERIFY_BAD_NONE && c.Want == 0u && c.Got == 0u &&
        c.Distinct == naive && naive > 1u,
        "identical: 256 equal, no offset, %u distinct values (reference count %u)", c.Distinct, naive);

  // 存储里是另一档：两档第一个不同的字节是范围限制的行频上限（第 116 字节，68 与 136 kHz）。
  c = HrxEdidCompare(ed0, ed1, HRX_EDID_SIZE);
  Check(c.BadOffset == 116u && c.Want == 68u && c.Got == 136u && c.Distinct > 1u,
        "profile 1 stored, profile 0 expected: first at byte 116 (want 68 read 136 kHz)");

  // 末字节写错：255 相等，偏移 255。
  memcpy(got, ed0, sizeof(got));
  got[255] = (uint8_t)(ed0[255] ^ 0x01u);
  c = HrxEdidCompare(ed0, got, HRX_EDID_SIZE);
  Check(c.Equal == 255u && c.BadOffset == 255u && c.Want == ed0[255] && c.Got == got[255],
        "last byte wrong: 255 equal, first at byte 255");

  // 0 个字节：什么都不比，计数全 0。
  c = HrxEdidCompare(ed0, got, 0u);
  Check(c.Equal == 0u && c.BadOffset == HRX_EDID_VERIFY_BAD_NONE && c.Distinct == 0u,
        "count 0: nothing compared, no offset, 0 distinct values");

  // 存储核对的两个时刻：撤销之后 10 ms 与 1000 ms，后者晚于本板显示驱动关掉输出的约 120 ms。
  Check(HRX_EDID_CHECK_REVOKE_EARLY_MS == 10u && HRX_EDID_CHECK_REVOKE_LATE_MS == 1000u &&
        HRX_EDID_CHECK_REVOKE_LATE_MS > HRX_EDID_CHECK_REVOKE_EARLY_MS + 120u,
        "store checks 10 ms and 1000 ms after the revoke (the late one after the source turns its output off)");
}

// =====================================================================================================================
// DDC 两根线与 HPD 脚的电平采样（hrx_calc.h 的 HrxGpio3Readable 与 HrxDdcBusCount）：GPIO3 的基址与
// EXT_PORT 偏移、三个脚的位、PCLK_GPIO3 的门控位。门控判定的真实输入是开发板实测的快照读数
// CLKGATE_CON(17) = 0x00000000（全开）；EXT_PORT 在开发板上还没有读过，采样计数用设想值：全高、全低、
// 只有 SDA 低、只有相邻脚低、隔一次低一次与 0 次采样。
// =====================================================================================================================
void
TestDdcLines (void)
{
  uint32_t    s[HRX_DDC_BUS_SAMPLES];
  HRX_DDC_BUS b;
  uint32_t    i;

  Section("ddc lines");
  Check(HRX_GPIO3_PHYS == 0xFEC40000ull && HRX_GPIO3_MAP_LEN == 0x1000u &&
        HRX_GPIO_EXT_PORT_OFF == 0x070u && HRX_GPIO_EXT_PORT_OFF == HrxSnapRegs[HRX_SNAP_GPIO2_070].Offset,
        "GPIO3 at 0xFEC40000 (one page mapped), EXT_PORT at +0x70 like GPIO2");
  Check(HRX_GPIO3_SCL_BIT == 3u * 8u + 2u && HRX_GPIO3_SDA_BIT == 3u * 8u + 3u && HRX_GPIO3_HPD_BIT == 3u * 8u + 4u,
        "GPIO3_D2 (SCL) = bit 26, D3 (SDA) = bit 27, D4 (HPD) = bit 28");
  Check(HRX_GATE_PCLK_GPIO3_BIT == 2u && HrxSnapRegs[HRX_SNAP_CLKGATE_17].Offset == 0x844u,
        "PCLK_GPIO3 gate is CLKGATE_CON(17) (0x844) bit2");
  // 开发板实测：快照的 CLKGATE_CON(17) = 0x00000000。
  Check(HrxGpio3Readable(0x00000000u) == 1, "board CLKGATE_CON(17) 0x00000000: GPIO3 readable");
  Check(HrxGpio3Readable(0x00000004u) == 0 && HrxGpio3Readable(0xFFFFFFFFu) == 0,
        "PCLK_GPIO3 gated (bit2 set): not readable");
  Check(HrxGpio3Readable(0x00000001u) == 1 && HrxGpio3Readable(0xFFFFFFFBu) == 1,
        "other gate bits (PCLK_GPIO2 and the rest) do not block GPIO3");
  Check(HRX_DDC_BUS_SAMPLES * HRX_DDC_BUS_STEP_US >= 400u,
        "one sampling spans %u us, longer than a 0.4 ms single-byte read", HRX_DDC_BUS_SAMPLES * HRX_DDC_BUS_STEP_US);

  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = 0xFFFFFFFFu;
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.Samples == 64u && b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 0u && b.First == 0xFFFFFFFFu,
        "all high: 0 low on SCL, SDA and HPD");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = 0u;
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 64u && b.SdaLow == 64u && b.HpdLow == 64u, "all low: 64 of 64 low on each pin");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = ~(1u << HRX_GPIO3_SDA_BIT);
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 64u && b.HpdLow == 0u, "SDA held low alone: SDA 64, SCL 0, HPD 0");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = ~((1u << 25) | (1u << 29));
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 0u,
        "neighbour pins D1 (bit 25) and D5 (bit 29) low: no count leaks into SCL, SDA or HPD");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
    s[i] = ((i & 1u) != 0u) ? ~(1u << HRX_GPIO3_SCL_BIT) : 0xFFFFFFFFu;
  }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 32u && b.SdaLow == 0u && b.First == 0xFFFFFFFFu,
        "SCL low every other sample: 32 of 64 (traffic during the sampling)");
  b = HrxDdcBusCount(s, 0u);
  Check(b.Samples == 0u && b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 0u && b.First == 0u &&
        !HrxDdcSdaHeldLow(&b),
        "0 samples: all counts 0 and SDA is not considered held low (no automatic reset)");
  // 开发板实测：撤销 HPD 后 SDA 仍低时首值 0x2750398F；下电再上电后为 0x2F70398F。
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) { s[i] = 0x2750398Fu; }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 64u && b.HpdLow == 64u && HrxDdcSdaHeldLow(&b),
        "board 64 x 0x2750398F: SCL high, SDA and HPD low; automatic reset is required");
  for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) { s[i] = 0x2F70398Fu; }
  b = HrxDdcBusCount(s, HRX_DDC_BUS_SAMPLES);
  Check(b.SclLow == 0u && b.SdaLow == 0u && b.HpdLow == 64u && !HrxDdcSdaHeldLow(&b),
        "board 64 x 0x2F70398F after power cycling: SDA is released; no reset is required");
}

// =====================================================================================================================
// HPD 的读改写（HRX-CAP-CTRL-HPD 的"HPD"）：SCDC_CONFIG 的 HPDLOW 按掩码改，其余位保留
// =====================================================================================================================
void
TestHpdUpdateBits (void)
{
  // 开发板实测的 SCDC_CONFIG 读数：0x00001000，只有 bit12，bit1 HPDLOW 与 bit0 POWERPROVIDED
  // 都是 0（controller/platform.md 的上电读数表）。
  const uint32_t board = 0x00001000u;
  // 与 HrxHwCtrlUpdateBits 同一算式：v = (v & ~Mask) | (Value & Mask)。
  uint32_t revocationOld;  // 撤销 HPD，旧代码把位号 1 当掩码
  uint32_t revocationNew;  // 撤销 HPD，掩码 HRX_CTRL_HPDLOW_MASK
  uint32_t assertionNew;   // 置 HPD，掩码 HRX_CTRL_HPDLOW_MASK、值 0

  Section("hpd update bits");
  revocationOld = (board & ~HRX_CTRL_HPDLOW_BIT) | (HRX_CTRL_HPDLOW_BIT & HRX_CTRL_HPDLOW_BIT);
  revocationNew = (board & ~HRX_CTRL_HPDLOW_MASK) | (HRX_CTRL_HPDLOW_MASK & HRX_CTRL_HPDLOW_MASK);
  assertionNew = (board & ~HRX_CTRL_HPDLOW_MASK) | (0u & HRX_CTRL_HPDLOW_MASK);
  Check(revocationOld == 0x00001001u,
        "the old mask 1 (the bit number) sets bit0 POWERPROVIDED: 0x1000 -> 0x1001");
  Check(revocationNew == 0x00001002u && (revocationNew & 0x00000001u) == 0u &&
        (revocationNew & 0x00001000u) != 0u,
        "mask 2 sets HPDLOW only: 0x1000 -> 0x1002, POWERPROVIDED (bit0) and bit12 kept");
  Check(assertionNew == 0x00001000u,
        "mask 2 with value 0 clears HPDLOW and keeps bit12: 0x1000 -> 0x1000");
}

// =====================================================================================================================
// 置 HPD 之前的 POWERPROVIDED（HRX-CAP-CTRL-HPD 的"HPD"）：按 5V 去抖决定写 1 或 0，没能采样时
// 不写；写入按 HRX_CTRL_POWERPROVIDED_MASK 读改写 SCDC_CONFIG，不动 HPDLOW 与 bit12。
// 输入：开发板实测两组 10 次采样（接线插着全低、拔下全高）、7 次与 6 次低的边界、没能采样。
// =====================================================================================================================
void
TestPowerProvided (void)
{
  // 开发板实测：信号源接上时 `hrxdiag 5v` 的 10 个采样全是 L，拔下时全是 H。
  static const uint32_t boardPlugged[HRX_FIVEV_SAMPLES] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
  static const uint32_t boardUnplugged[HRX_FIVEV_SAMPLES] = { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u };
  static const uint32_t low7[HRX_FIVEV_SAMPLES] = { 0u, 1u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u };
  static const uint32_t low6[HRX_FIVEV_SAMPLES] = { 0u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u };
  // 开发板实测的 SCDC_CONFIG：0x00001000（只有 bit12）；撤销 HPD 后 HPDLOW 为 1 的 0x00001002 由它算出。
  const uint32_t board = 0x00001000u;
  HRX_POWERPROVIDED_PLAN pp;

  Section("powerprovided");
  Check(HRX_CTRL_POWERPROVIDED_MASK == 0x1u && HRX_CTRL_HPDLOW_MASK == 0x2u,
        "SCDC_CONFIG: POWERPROVIDED is bit0 (mask 1), HPDLOW is bit1 (mask 2)");
  pp = HrxPowerProvidedPlan(1u, boardPlugged);
  Check(pp.Write == 1u && pp.Value == 1u && pp.Low == 10u,
        "board samples with the source plugged (10 x L): write POWERPROVIDED = 1, 10 low");
  Check(HrxCtrlUpdateValue(board, HRX_CTRL_POWERPROVIDED_MASK, pp.Value) == 0x00001001u &&
        HrxCtrlUpdateValue(0x00001002u, HRX_CTRL_POWERPROVIDED_MASK, pp.Value) == 0x00001003u,
        "board SCDC_CONFIG 0x1000 -> 0x1001; with HPDLOW set 0x1002 -> 0x1003 (HPDLOW and bit12 kept)");
  pp = HrxPowerProvidedPlan(1u, boardUnplugged);
  Check(pp.Write == 1u && pp.Value == 0u && pp.Low == 0u,
        "board samples with the source unplugged (10 x H): write POWERPROVIDED = 0");
  Check(HrxCtrlUpdateValue(0x00001003u, HRX_CTRL_POWERPROVIDED_MASK, pp.Value) == 0x00001002u,
        "clearing POWERPROVIDED keeps HPDLOW and bit12: 0x1003 -> 0x1002");
  pp = HrxPowerProvidedPlan(1u, low7);
  Check(pp.Write == 1u && pp.Value == 1u && pp.Low == 7u, "7 of 10 low: 5V present, POWERPROVIDED = 1");
  pp = HrxPowerProvidedPlan(1u, low6);
  Check(pp.Write == 1u && pp.Value == 0u && pp.Low == 6u, "6 of 10 low: no 5V, POWERPROVIDED = 0");
  pp = HrxPowerProvidedPlan(0u, boardPlugged);
  Check(pp.Write == 0u && pp.Value == 0u && pp.Low == 0u,
        "5V not sampled (Valid 0): POWERPROVIDED is not written, whatever the sample buffer holds");
}

// =====================================================================================================================
// DDC 两个脚的施密特输入与驱动强度的解码（上电成功后的核对日志用；HRX-CAP-CTRL-EDID）：
// 位置照 pinctrl-rockchip.c 的 RK3588 表，GPIO3_D2 是 0x078 的 [11:8] 与 0x23C 的 bit2，
// GPIO3_D3 是 [15:12] 与 bit3。输入取 0、全 1、只有相邻脚的位、逐字段不同的设想值，与开发板
// 实测的一组读数；另核对上电第 21 步（施密特输入打开）与它的恢复写值。
// =====================================================================================================================
void
TestDdcPins (void)
{
  HRX_DDC_PINS d;

  Section("ddc pins");
  Check(HRX_DDC_PIN_DRV_OFF == 0x2078u && HRX_DDC_PIN_SMT_OFF == 0x223Cu,
        "bus_ioc offsets: VCCIO3_5_IOC 0x078 at +0x2078, 0x23C at +0x223C (inside the 0x3000 mapping)");
  Check(HRX_DDC_PIN_SMT_OFF + 4u <= 0x3000u, "the Schmitt register lies inside the bus_ioc window");
  d = HrxDecodeDdcPins(0u, 0u);
  Check(d.SclSchmitt == 0u && d.SdaSchmitt == 0u && d.SclDrive == 0u && d.SdaDrive == 0u,
        "all zero: Schmitt off, drive fields 0");
  d = HrxDecodeDdcPins(0xFFFFFFFFu, 0xFFFFFFFFu);
  Check(d.SclSchmitt == 1u && d.SdaSchmitt == 1u && d.SclDrive == 0xFu && d.SdaDrive == 0xFu,
        "all ones: Schmitt on, drive fields 0xF");
  d = HrxDecodeDdcPins(0xFFFF00FFu, 0xFFFFFFF3u);
  Check(d.SclSchmitt == 0u && d.SdaSchmitt == 0u && d.SclDrive == 0u && d.SdaDrive == 0u,
        "neighbour pins set (D0, D1, D4..D7) and D2/D3 clear: decoded as 0, no field leaks");
  d = HrxDecodeDdcPins(0x0000AB00u, 0x00000004u);
  Check(d.SclSchmitt == 1u && d.SdaSchmitt == 0u && d.SclDrive == 0xBu && d.SdaDrive == 0xAu,
        "SCL is D2 (bit2, [11:8] = 0xB), SDA is D3 (bit3, [15:12] = 0xA)");
  // 开发板实测（上电后、第 21 步加入之前）：0x078 = 0x00006666、0x23C = 0x00000000。
  d = HrxDecodeDdcPins(0x00006666u, 0x00000000u);
  Check(d.SclSchmitt == 0u && d.SdaSchmitt == 0u && d.SclDrive == 0x6u && d.SdaDrive == 0x6u,
        "board reading 0x00006666 / 0x00000000: Schmitt off on both pins, drive 0x6 on both");
  // 第 21 步的写值按写使能语义作用在开发板读数 0 上：两位置 1、其余位不动；解出两个脚都打开。
  {
    uint32_t we = HRX_DDC_SMT_ON_WRITE >> 16;
    uint32_t after = (0x00000000u & ~we) | (HRX_DDC_SMT_ON_WRITE & we);
    uint32_t back = (after & ~(HRX_DDC_SMT_OFF_WRITE >> 16)) | (HRX_DDC_SMT_OFF_WRITE & (HRX_DDC_SMT_OFF_WRITE >> 16));

    Check(HRX_DDC_SMT_MASK == 0xCu && we == 0xCu && after == 0x0000000Cu,
          "step 21 write 0x000C000C on the board reading 0 gives 0x0000000C (write-enable covers bits 2..3 only)");
    d = HrxDecodeDdcPins(0x00006666u, after);
    Check(d.SclSchmitt == 1u && d.SdaSchmitt == 1u, "after step 21 both DDC pins decode as Schmitt on");
    Check(((0xFFFFFFF3u & ~we) | (HRX_DDC_SMT_ON_WRITE & we)) == 0xFFFFFFFFu,
          "step 21 leaves the other GPIO3_D pins' Schmitt bits (D0, D1, D4..D7) as they were");
    Check(back == 0u, "the restore write 0x000C0000 clears both bits back to the board reading 0");
  }
}

// =====================================================================================================================
// 两档 EDID 的生成（HRX-CAP-CTRL-EDID）：内容表见 controller/design.md 的
// "HRX-CAP-CTRL-EDID"一节，时序取值见 controller/platform.md 的"EDID 与 CTA-861"
// 一节。生成后用 RkgDispEdidParseEx 解析核对（driver/dispout_edid.c，只编译不修改）。
// =====================================================================================================================

// 解析出的模式表里是否有某个 VIC。
static int
HasVic (const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Vic)
{
  uint32_t i;

  for (i = 0; i < Count; i++) {
    if (Modes[i].Vic == Vic) {
      return 1;
    }
  }
  return 0;
}

void
TestEdid (void)
{
  // 收模式的上限：600 MHz、4096x2304、按链路上限过滤（两档的链路上限在 Info 里核对）。
  const RKG_DISP_EDID_LIMITS lim = { 600000u, 4096u, 2304u, 1u };
  // 内容表的 VIC 表里出现在解析模式中的 VIC（VIC 3 并入 2、18 并入 17：解析器
  // 的去重只比时间参数，不比宽高比）；第 1 档另加 97、96。
  static const uint8_t VicList0[13] = { 16u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 17u, 1u, 95u, 94u, 93u };
  static const uint8_t SvdBytes0[15] = {
    0x90u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 3u, 17u, 18u, 1u, 95u, 94u, 93u,
  };
  static const uint8_t SvdBytes1[17] = {
    0x90u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 3u, 17u, 18u, 1u, 95u, 94u, 93u, 97u, 96u,
  };
  static const uint8_t EdidHeader[8] = { 0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u };
  // 色度的 8 个坐标按 1/1024 编码后的期望值（sRGB 三基色与 D65 白点）：红 x、红 y、
  // 绿 x、绿 y、蓝 x、蓝 y、白 x、白 y。
  static const uint16_t ChromaExpect[8] = { 655u, 338u, 307u, 614u, 154u, 61u, 320u, 337u };
  uint8_t           ed0[HRX_EDID_SIZE];
  uint8_t           ed1[HRX_EDID_SIZE];
  uint8_t           edv[HRX_EDID_SIZE];
  RKG_DISP_EDID_INFO info;
  RKG_DISP_EDID_MODE modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t          count;
  uint32_t          sum;
  uint32_t          i;
  uint32_t          v;
  uint32_t          Low;
  char              mfr[4] = { 0, 0, 0, 0 };   // 解析器不写 Out[3]，先清零

  Section("edid");
  Check(HrxBuildEdid(0u, ed0) == 0 && HrxBuildEdid(1u, ed1) == 0, "both profiles build (0 = success)");
  Check(HrxBuildEdid(2u, ed0) == -1 && HrxBuildEdid(0u, 0) == -1,
        "profile 2 and a NULL output are rejected (-1, output untouched)");
  Check(memcmp(ed0, ed1, HRX_EDID_SIZE) != 0, "the two profiles differ (VIC 97/96, forum block, range limits)");

  // 校验和：两档、两块各 128 字节之和为 0 模 256。
  sum = 0u;
  for (i = 0u; i < 128u; i++) {
    sum += ed0[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 0 block 0 checksum is 0 mod 256");
  sum = 0u;
  for (i = 128u; i < 256u; i++) {
    sum += ed0[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 0 block 1 checksum is 0 mod 256");
  sum = 0u;
  for (i = 0u; i < 128u; i++) {
    sum += ed1[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 1 block 0 checksum is 0 mod 256");
  sum = 0u;
  for (i = 128u; i < 256u; i++) {
    sum += ed1[i];
  }
  Check((sum & 0xFFu) == 0u, "profile 1 block 1 checksum is 0 mod 256");

  // 第 0 档：解析通过、13 个模式（VIC 2/3 与 17/18 各合并为一个，VIC 16 与 4
  // 同时序的 DTD 并入同一模式）。
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(ed0, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && count == 13u,
        "profile 0 parses via RkgDispEdidParseEx (13 modes after merging same-timing VIC pairs)");
  Check(memcmp(ed0, EdidHeader, 8) == 0, "block 0 header is the fixed 00 FF..00 sequence");
  Check(info.Version == 1u && info.Revision == 3u, "EDID version 1.3");
  Check(info.ManufacturerId == 0x4970u, "manufacturer id 0x4970 encodes RKP (5:5:5, A = 1)");
  RkgDispEdidManufacturerString(info.ManufacturerId, mfr);
  Check(strcmp(mfr, "RKP") == 0, "manufacturer string is RKP");
  Check(info.ProductCode == 0x3008u, "product code 0x3008");
  Check(info.HasRangeLimits == 1u && info.MinVertRate == 24u && info.MaxVertRate == 60u &&
        info.MinHorzKhz == 15u && info.MaxHorzKhz == 68u && info.MaxPixelClockMhz == 300u,
        "profile 0 range limits: 24-60 Hz, 15-68 kHz, pixel clock cap 300 MHz");
  Check(strcmp(info.MonitorName, "ROCK 5T HDMI") == 0, "monitor name descriptor is ROCK 5T HDMI");
  Check(modes[0].Preferred == 1u && modes[0].Vic == 16u && modes[0].Native == 1u &&
        modes[0].HDisplay == 1920u && modes[0].VDisplay == 1080u && modes[0].ClockKhz == 148500u &&
        modes[0].HTotal == 2200u && modes[0].VTotal == 1125u &&
        modes[0].HSyncPositive == 1u && modes[0].VSyncPositive == 1u,
        "preferred mode is 1920x1080 60 Hz (VIC 16 native, 148.5 MHz, 2200x1125, +/+)");
  Check(ed0[126] == 1u, "one extension block declared");
  Check(info.HasCta == 1u && info.CtaRevision == 3u && info.CtaNativeDtdCount == 1u,
        "CTA extension revision 3 with 1 native DTD");
  Check(ed0[128 + 3] == 0x71u, "CTA header byte 3 = 0x71 (basic audio, Y444, Y422, 1 native DTD)");
  Check(ed0[128 + 2] == 39u, "CTA byte 2 (DTD start offset) = 39 = 4 + 15 SVDs + 3 blocks");
  Check(ed0[128 + 4] == 0x4Fu, "video data block header: tag 2, 15 SVDs");
  Check(memcmp(&ed0[128 + 5], SvdBytes0, 15u) == 0,
        "SVD bytes are the design VIC list (VIC 16 native, then 31 34 33 32 4 19 2 3 17 18 1 95 94 93)");
  Check(ed0[128 + 20] == 0x23u && ed0[128 + 21] == 0x09u && ed0[128 + 22] == 0x07u && ed0[128 + 23] == 0x07u,
        "audio descriptor bytes are 09 07 07 (LPCM, 2 ch, 32/44.1/48 kHz, 16/20/24 bit)");
  Check(ed0[128 + 24] == 0x83u && ed0[128 + 25] == 0x01u && ed0[128 + 26] == 0x00u && ed0[128 + 27] == 0x00u,
        "speaker allocation is front left + right (bit0), the rest 0");
  Check(info.HasHdmiVsdb == 1u && info.VsdbMaxTmdsMhz == 300u,
        "HDMI vendor block: TMDS cap 300 MHz (byte 7 = 60 x 5)");
  Check(info.VsdbDc30Bit == 0u && info.VsdbDc36Bit == 0u && info.VsdbDc48Bit == 0u && info.VsdbDcY444 == 0u,
        "no deep color declared (VSDB byte 6 bits 3..6 all 0)");
  Check(info.HasHfBlock == 0u, "profile 0 has no HDMI forum block");
  Check(info.LinkMaxKhz == 300000u && info.LinkWhy == RKG_DISP_EDID_LINK_WHY_VSDB,
        "link max = the VSDB's 300 MHz");
  Check(info.HasCtaVcdb == 1u && info.CtaQy == 1u && info.CtaQs == 1u,
        "video capability block: QY and QS both selectable");
  Check(memcmp(&ed0[128 + 39], &ed0[54], 18u) == 0, "CTA native DTD repeats the preferred 1080p timing");
  Check(ed0[35] == 0x21u && ed0[36] == 0x08u && ed0[37] == 0x00u,
        "established timings: 640x480@60, 800x600@60, 1024x768@60");
  Check(ed0[38] == 0x81u && ed0[39] == 0x40u && ed0[40] == 0xA9u && ed0[41] == 0xC0u &&
        ed0[42] == 0x01u && ed0[43] == 0x01u,
        "standard timings: 1280x1024@60 (4:3), 1600x900@60 (16:9), the rest unused");
  // 色度块按 EDID 1.3 的布局解码后逐一比对：字节 25 依次放红 x、红 y、绿 x、绿 y
  // 的最低 2 位，字节 26 依次放蓝 x、蓝 y、白 x、白 y 的最低 2 位，字节 27..34
  // 依次放 8 个坐标的高 8 位。
  for (i = 0u; i < 8u; i++) {
    Low = (ed0[(i < 4u) ? 25u : 26u] >> (6u - 2u * (i % 4u))) & 3u;
    Check((((uint32_t)ed0[27u + i] << 2u) | Low) == ChromaExpect[i],
          "chromaticity coordinate %u decodes to %u (sRGB/D65, 1/1024)", i, ChromaExpect[i]);
  }
  for (i = 0u; i < 13u; i++) {
    Check(HasVic(modes, count, VicList0[i]), "VIC %u present in the parsed mode table", VicList0[i]);
  }

  // 第 1 档：另加论坛块、VIC 97/96 与更宽的范围限制。
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(ed1, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && count == 15u,
        "profile 1 parses (15 modes = profile 0 plus 4K60 and 4K50)");
  Check(info.HasRangeLimits == 1u && info.MaxHorzKhz == 136u && info.MaxPixelClockMhz == 600u,
        "profile 1 range limits: 15-136 kHz, pixel clock cap 600 MHz");
  Check(ed1[128 + 2] == 49u, "CTA byte 2 = 49 = 4 + 17 SVDs + 4 blocks (forum block added)");
  Check(ed1[128 + 4] == 0x51u, "profile 1 video data block header: tag 2, 17 SVDs");
  Check(memcmp(&ed1[128 + 5], SvdBytes1, 17u) == 0,
        "SVD bytes are the design VIC list plus 97 and 96 at the end");
  Check(ed1[128 + 22] == 0x23u && ed1[128 + 23] == 0x09u && ed1[128 + 24] == 0x07u && ed1[128 + 25] == 0x07u,
        "profile 1 audio descriptor is also 09 07 07");
  Check(info.HasHdmiVsdb == 1u && info.VsdbMaxTmdsMhz == 340u,
        "profile 1 HDMI vendor block: TMDS cap 340 MHz (the block's encoded maximum)");
  Check(info.HasHfBlock == 1u && info.HfVersion == 1u && info.HfMaxTmdsCharMhz == 600u &&
        info.HfScdcPresent == 1u,
        "HDMI forum block: version 1, TMDS character rate cap 600 MHz, SCDC_Present");
  Check(info.LinkMaxKhz == 600000u && info.LinkWhy == RKG_DISP_EDID_LINK_WHY_FORUM,
        "link max = the forum block's 600 MHz (overrides the VSDB's 340)");
  Check(modes[0].Preferred == 1u && modes[0].Vic == 16u && modes[0].HDisplay == 1920u &&
        modes[0].VDisplay == 1080u && modes[0].ClockKhz == 148500u,
        "profile 1 preferred mode is also 1920x1080 60 Hz");
  Check(memcmp(&ed1[128 + 49], &ed1[54], 18u) == 0, "profile 1 native DTD also repeats the preferred timing");

  // ---- 诊断 replug 的五种 EDID 变体 ----
  // 每个变体：生成成功、两块校验和为 0、RkgDispEdidParseEx 解析通过、按变体逐项核对。
  Section("edid variants");
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_DEFAULT, edv) == -1 &&
        HrxBuildEdidVariant(HRX_EDID_VARIANT_COUNT, edv) == -1 &&
        HrxBuildEdidVariant(1u, 0) == -1,
        "variants 0 (the default profile) and 6 and a NULL output are rejected (-1)");
  for (v = 1u; v < HRX_EDID_VARIANT_COUNT; v++) {
    memset(edv, 0, sizeof(edv));
    Check(HrxBuildEdidVariant(v, edv) == 0, "variant %u builds (0 = success)", v);
    Check(HrxEdidBlockSum(&edv[0]) == 0u && HrxEdidBlockSum(&edv[128]) == 0u,
          "variant %u: both 128-byte block sums are 0 mod 256", v);
    memset(&info, 0, sizeof(info));
    memset(modes, 0, sizeof(modes));
    Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
              RKG_DISP_EDID_OK,
          "variant %u parses via RkgDispEdidParseEx", v);
    Check(HrxEdidParseOk(edv) == 1, "variant %u passes the driver-side EDID self check", v);
  }

  // 变体 1：首选 1280x720p60；第 2 个 DTD 与 CTA 原生 DTD 也按这一份写。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_720P, edv) == 0, "variant 1 (720p) builds");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && modes[0].Preferred == 1u && modes[0].HDisplay == 1280u &&
            modes[0].VDisplay == 720u && modes[0].ClockKhz == 74250u && modes[0].HTotal == 1650u &&
            modes[0].VTotal == 750u,
        "variant 1 preferred mode is 1280x720 60 Hz (74.25 MHz, 1650x750)");
  Check(memcmp(&edv[54], &ed0[72], 18u) == 0 && memcmp(&edv[128 + 39], &edv[54], 18u) == 0,
        "variant 1: the preferred DTD is the 720p timing, repeated as the CTA native DTD");

  // 变体 2：CTA 头字节 3 的 Y444（bit5）与 Y422（bit4）清 0，基本音频与原生 DTD 数不变。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_NO_YCBCR, edv) == 0, "variant 2 (no YCbCr) builds");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && info.CtaYcbcr444 == 0u && info.CtaYcbcr422 == 0u &&
            edv[128 + 3] == 0x41u,
        "variant 2: CTA byte 3 = 0x41 (basic audio kept, Y444/Y422 cleared, 1 native DTD)");

  // 变体 3：没有 CTA 扩展块：基础块扩展块数 0、第 1 块全 0；解析器看不到 CTA。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_NO_CTA, edv) == 0, "variant 3 (no CTA) builds");
  Check(edv[126] == 0u, "variant 3: the base block declares 0 extension blocks");
  for (i = 128u; i < 256u; i++) {
    if (edv[i] != 0u) {
      break;
    }
  }
  Check(i == 256u, "variant 3: the second 128-byte block is all 0 (no CTA, no audio)");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && info.HasCta == 0u,
        "variant 3 parses with no CTA extension (a source sees DVI, no audio)");

  // 变体 4：音频数据块只声明 44.1 kHz。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_SAD441, edv) == 0, "variant 4 (44.1 kHz only) builds");
  Check(edv[128 + 21] == 0x09u && edv[128 + 22] == 0x02u && edv[128 + 23] == 0x07u,
        "variant 4: SAD is LPCM 2 ch, 44.1 kHz only (byte 07 -> 02), 16/20/24 bit kept");

  // 变体 5：视频能力数据块的 QS 位清 0，QY 保持 1。
  Check(HrxBuildEdidVariant(HRX_EDID_VARIANT_QS0, edv) == 0, "variant 5 (QS = 0) builds");
  memset(&info, 0, sizeof(info));
  memset(modes, 0, sizeof(modes));
  Check(RkgDispEdidParseEx(edv, HRX_EDID_SIZE, &lim, &info, modes, RKG_DISP_EDID_MAX_MODES, &count) ==
            RKG_DISP_EDID_OK && info.HasCtaVcdb == 1u && info.CtaQy == 1u && info.CtaQs == 0u &&
            edv[128 + 38] == 0x80u,
        "variant 5: video capability byte is 0x80 (QY 1, QS 0)");
}

