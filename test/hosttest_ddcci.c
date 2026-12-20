// hosttest_ddcci.c：DDC/CI 传输纯函数的主机自测——D1 目标号、D2 地址参数、D3 长度、D4 位序列、
// D5 应答判读、D6 设备自报长度、D7 读收尾的 NACK、D8 总线清除。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DSP-MON-DDCCI
//
// 用驱动同一份 driver\dispout_ddcci.h 在 x64 用户态编译运行。输入取 DDC/CI 的真实值：
// 开发板实测系统在写 DDI 上送的地址 0x6E，读 DDI 按 WDK 文档必须服务的 0x6F，七位写法 0x37；
// 能力串请求 51 83 F3 00 00 21（校验和使全部字节异或为 0）；目标号 0 与 1。地址过滤另喂 EDID、段指针、
// HDCP、SCDC 的七位与八位写法及边界值；长度喂 0、1、32、上限 64 与上限加 1。
// 用法：hosttest_ddcci.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-disp.ps1）：cl /W4 /WX /utf-8 /I ..\driver hosttest_ddcci.c
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "dispout_ddcci.h"

// ---- 检查与分节小计（骨架同 hosttest_ctm.c） -------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[8][96];
static int         gSecCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

static void
Section (const char *Name)
{
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-20s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// =====================================================================================================================
// D1 目标号：只取 0 与 1，其余按"没有显示器"拒绝
// =====================================================================================================================
static void
TestPort (void)
{
  Section("DSP-MON-DDCCI target");

  Check(RkgDispCalcDdcciPortOk(0u) == 1u, "target 0 (first port) is a display port");
  Check(RkgDispCalcDdcciPortOk(1u) == 1u, "target 1 (second port) is a display port");
  Check(RkgDispCalcDdcciPortOk(2u) == 0u, "target 2 is not a display port");
  Check(RkgDispCalcDdcciPortOk(0xFFFFFFFFu) == 0u, "target 0xFFFFFFFF is not a display port");
}

// =====================================================================================================================
// D2 地址参数：MCCS 的 0x6E、0x6F 与 0x37 换成总线地址 0x37，其余拒绝
// =====================================================================================================================
static void
TestAddress (void)
{
  // 拒绝的地址：EDID、段指针、HDCP、SCDC 的七位与八位写法，以及边界值。
  static const struct { uint32_t Addr; const char *Name; } kRefused[] = {
    { 0x50u, "EDID, seven-bit" },           { 0xA0u, "EDID, eight-bit write" },
    { 0xA1u, "EDID, eight-bit read" },      { 0x30u, "segment pointer, seven-bit" },
    { 0x60u, "segment pointer, eight-bit" }, { 0x3Au, "HDCP, seven-bit" },
    { 0x74u, "HDCP, eight-bit write" },     { 0x75u, "HDCP, eight-bit read" },
    { 0x54u, "SCDC, seven-bit" },           { 0xA8u, "SCDC, eight-bit write" },
    { 0x1Bu, "0x37 shifted right once" }, { 0x6Du, "one below 0x6E" },
    { 0x70u, "one above 0x6F" },            { 0x00u, "general call" },
    { 0x7Fu, "seven-bit maximum" },         { 0x80u, "over seven bits" },
    { 0xDCu, "0x6E shifted once more" },    { 0xFFFFFFFFu, "all ones" },
  };
  uint32_t I;

  Section("DSP-MON-DDCCI address");

  // 开发板实测：系统经写 DDI 送来的地址是 0x6E（"port 1 addr 0x6e write len 6"）。
  Check(RkgDispCalcDdcciAddrOk(0x6Eu) == 1u && RkgDispCalcDdcciBusAddr(0x6Eu) == 0x37u,
        "0x6E (eight-bit write form, board value on the write DDI) is served as bus address 0x37");
  Check(RkgDispCalcDdcciAddrOk(0x6Fu) == 1u && RkgDispCalcDdcciBusAddr(0x6Fu) == 0x37u,
        "0x6F (eight-bit read form, required on the read DDI) is served as bus address 0x37");
  Check(RkgDispCalcDdcciAddrOk(0x37u) == 1u && RkgDispCalcDdcciBusAddr(0x37u) == 0x37u,
        "0x37 (seven-bit form, as the parameter name says) is served as bus address 0x37");
  for (I = 0; I < sizeof(kRefused) / sizeof(kRefused[0]); I++) {
    Check(RkgDispCalcDdcciAddrOk(kRefused[I].Addr) == 0u &&
          RkgDispCalcDdcciBusAddr(kRefused[I].Addr) == RKG_DISP_DDCCI_ADDR_NONE,
          "0x%02X (%s) is refused", kRefused[I].Addr, kRefused[I].Name);
  }
}

// =====================================================================================================================
// D3 长度：写 1～64，读缓冲 0～64
// =====================================================================================================================
static void
TestLength (void)
{
  Section("DSP-MON-DDCCI length");

  Check(RkgDispCalcDdcciWriteLenOk(0u) == 0u, "write length 0 is refused");
  Check(RkgDispCalcDdcciWriteLenOk(1u) == 1u, "write length 1 is allowed");
  Check(RkgDispCalcDdcciWriteLenOk(32u) == 1u, "write length 32 is allowed");
  Check(RkgDispCalcDdcciWriteLenOk(RKG_DISP_DDCCI_MAX_WRITE) == 1u, "write length 64 (the upper limit) is allowed");
  Check(RkgDispCalcDdcciWriteLenOk(RKG_DISP_DDCCI_MAX_WRITE + 1u) == 0u, "write length 65 is refused");
  Check(RkgDispCalcDdcciReadLenOk(0u) == 1u, "read length 0 is allowed (write-only)");
  Check(RkgDispCalcDdcciReadLenOk(1u) == 1u, "read length 1 is allowed");
  Check(RkgDispCalcDdcciReadLenOk(32u) == 1u, "read length 32 is allowed");
  Check(RkgDispCalcDdcciReadLenOk(RKG_DISP_DDCCI_MAX_READ) == 1u, "read length 64 (the upper limit) is allowed");
  Check(RkgDispCalcDdcciReadLenOk(RKG_DISP_DDCCI_MAX_READ + 1u) == 0u, "read length 65 is refused");
}

// =====================================================================================================================
// D4 位序列：能力串请求 51 83 F3 00 00 21 的地址与数据位
// =====================================================================================================================
static void
TestBits (void)
{
  // DDC/CI 能力串请求：源地址 0x51、长度 0x83、操作码 0xF3、两个参数 0x00，校验和 0x21。
  static const uint8_t kRequest[] = { 0x51u, 0x83u, 0xF3u, 0x00u, 0x00u, 0x21u };
  // 地址 0x37 的写方向字节是 0x6E，随后六个数据字节，高位在前，共 56 位。
  static const uint8_t kExpected[] = {
    0, 1, 1, 0, 1, 1, 1, 0,     // 0x6E：0x37 << 1 | 0
    0, 1, 0, 1, 0, 0, 0, 1,     // 0x51
    1, 0, 0, 0, 0, 0, 1, 1,     // 0x83
    1, 1, 1, 1, 0, 0, 1, 1,     // 0xF3
    0, 0, 0, 0, 0, 0, 0, 0,     // 0x00
    0, 0, 0, 0, 0, 0, 0, 0,     // 0x00
    0, 0, 1, 0, 0, 0, 0, 1,     // 0x21
  };
  uint8_t  Bits[64];
  uint8_t  Xor = 0;
  uint32_t I;
  uint32_t N;

  Section("DSP-MON-DDCCI bits");

  for (I = 0; I < sizeof(kRequest); I++) {
    Xor = (uint8_t)(Xor ^ kRequest[I]);
  }
  Check(Xor == 0u, "the capability request checksum 0x%02X makes the byte XOR zero", kRequest[5]);

  memset(Bits, 0xAA, sizeof(Bits));
  N = RkgDispCalcDdcciWriteBits(0x37u, kRequest, (uint32_t)sizeof(kRequest), Bits, sizeof(Bits));
  Check(N == 56u, "the write sequence has %u bits (expected 56)", N);
  Check(memcmp(Bits, kExpected, sizeof(kExpected)) == 0, "the address and six data bytes match the expected bits");

  // 缓冲不够时回 0，不写越界。
  Check(RkgDispCalcDdcciWriteBits(0x37u, kRequest, (uint32_t)sizeof(kRequest), Bits, 55u) == 0u,
        "a bit buffer of 55 is too small for 56 bits");
  Check(RkgDispCalcDdcciAddrBits(0x37u, 0u, Bits, 7u) == 0u, "an address bit buffer of 7 is too small");
  Check(RkgDispCalcDdcciAddrBits(0x37u, 1u, Bits, sizeof(Bits)) == 8u && Bits[7] == 1u,
        "the read direction sets the last address bit");

  // 开发板实测的 DDI 地址 0x6E 先换成总线地址再生成位序列：总线上的写地址字节仍是 0x6E，不是 0x6E 再左移一位。
  memset(Bits, 0xAA, sizeof(Bits));
  N = RkgDispCalcDdcciWriteBits(RkgDispCalcDdcciBusAddr(0x6Eu), kRequest, (uint32_t)sizeof(kRequest), Bits,
                                sizeof(Bits));
  Check(N == 56u && memcmp(Bits, kExpected, sizeof(kExpected)) == 0,
        "the DDI address 0x6E gives the same 56 bits as bus address 0x37");
  Check(RkgDispCalcDdcciAddrBits(RkgDispCalcDdcciBusAddr(0x6Fu), 1u, Bits, sizeof(Bits)) == 8u &&
        Bits[0] == 0u && Bits[1] == 1u && Bits[2] == 1u && Bits[3] == 0u && Bits[4] == 1u && Bits[5] == 1u &&
        Bits[6] == 1u && Bits[7] == 1u,
        "the DDI address 0x6F on the read DDI gives the address byte 0x6F on the bus");
}

// =====================================================================================================================
// D5 应答判读：地址、第一个数据字节与末字节缺失三种
// =====================================================================================================================
static void
TestAck (void)
{
  uint8_t Ack[7];

  Section("DSP-MON-DDCCI ack");

  memset(Ack, 0, sizeof(Ack));
  Check(RkgDispCalcDdcciFirstNack(Ack, 6u) == RKG_DISP_DDCCI_ACK_ALL, "all six bytes acknowledged");
  Check(RkgDispCalcDdcciAckOk(0u) == 1u && RkgDispCalcDdcciAckOk(1u) == 0u, "ack is 0, nack is 1");

  Ack[0] = 1u;
  Check(RkgDispCalcDdcciFirstNack(Ack, 6u) == 0u, "a missing address ack is reported as byte 0");
  Ack[0] = 0u;

  Ack[1] = 1u;
  Check(RkgDispCalcDdcciFirstNack(Ack, 6u) == 1u, "a missing ack on the first data byte is reported as byte 1");
  Ack[1] = 0u;

  Ack[6] = 1u;
  Check(RkgDispCalcDdcciFirstNack(Ack, 6u) == 6u, "a missing ack on the last data byte is reported as byte 6");
  Ack[6] = 0u;

  Check(RkgDispCalcDdcciFirstNack(NULL, 6u) == RKG_DISP_DDCCI_ACK_ALL, "a null ack array reads as all acknowledged");
}

// =====================================================================================================================
// D6 设备自报长度：第二字节低七位加 3
// =====================================================================================================================
static void
TestDeviceLength (void)
{
  Section("DSP-MON-DDCCI device length");

  Check(RkgDispCalcDdcciDeviceLength(0x80u) == 3u, "second byte 0x80 reports 3 bytes in total");
  Check(RkgDispCalcDdcciDeviceLength(0x85u) == 8u, "second byte 0x85 reports 8 bytes in total");
  Check(RkgDispCalcDdcciDeviceLength(0xFFu) == 130u, "second byte 0xFF reports 130 bytes in total");
}

// =====================================================================================================================
// D7 读收尾：最后一个字节送 NACK；设备自报总长超过缓冲时按自报的总长读完再 NACK
// =====================================================================================================================
// 按驱动的读循环模拟一笔设备自报长度的读：前两字节送 ACK（总长至少 3），之后逐字节按 RkgDispCalcDdcciReadAck
// 决定 ACK 还是 NACK，数出 ACK 的个数与送 NACK 的字节序号。
static void
DdcciSimRead (uint32_t Total, uint32_t *Acks, uint32_t *NackAt, uint32_t *Nacks)
{
  uint32_t I;

  *Acks = 0u;
  *NackAt = 0xFFFFFFFFu;
  *Nacks = 0u;
  for (I = 0u; I < Total; I++) {
    if (RkgDispCalcDdcciReadAck(I, Total) != 0u) {
      (*Acks)++;
    } else {
      *NackAt = I;
      (*Nacks)++;
    }
  }
}

static void
TestReadEnd (void)
{
  uint32_t Acks;
  uint32_t NackAt;
  uint32_t Nacks;
  uint32_t Total;

  Section("DSP-MON-DDCCI read end");

  // 能力串回复的首段：第二字节 0xA0（低七位 32）总长 35，缓冲 64 足够
  Total = RkgDispCalcDdcciDeviceLength(0xA0u);
  DdcciSimRead(Total, &Acks, &NackAt, &Nacks);
  Check(Total == 35u && Acks == 34u && Nacks == 1u && NackAt == 34u,
        "device length 35 (second byte 0xa0): acks on bytes 0-33, the only nack on byte %u", NackAt);
  // 自报总长超过缓冲：第二字节 0xC4（低七位 68）总长 71 > 64，照样读到第 71 个字节，最后一个送 NACK
  Total = RkgDispCalcDdcciDeviceLength(0xC4u);
  DdcciSimRead(Total, &Acks, &NackAt, &Nacks);
  Check(Total == 71u && Total > RKG_DISP_DDCCI_MAX_READ && Acks == 70u && Nacks == 1u && NackAt == 70u,
        "device length 71 over the 64-byte buffer: 70 acks, the discard area is read to byte %u and only it gets "
        "the nack", NackAt);
  // 最大自报长度 130（第二字节 0xFF）与最短 3（0x80）
  Total = RkgDispCalcDdcciDeviceLength(0xFFu);
  DdcciSimRead(Total, &Acks, &NackAt, &Nacks);
  Check(Acks == 129u && NackAt == 129u && Nacks == 1u, "device length 130: nack only on byte 129");
  Total = RkgDispCalcDdcciDeviceLength(0x80u);
  DdcciSimRead(Total, &Acks, &NackAt, &Nacks);
  Check(Acks == 2u && NackAt == 2u, "device length 3: the two header bytes get acks, byte 2 the nack");
  // 定长读（系统给的长度）：长度 1 的读唯一的字节就送 NACK
  Check(RkgDispCalcDdcciReadAck(0u, 1u) == 0u && RkgDispCalcDdcciReadAck(0u, 2u) == 1u &&
            RkgDispCalcDdcciReadAck(1u, 2u) == 0u,
        "fixed-length reads: a 1-byte read nacks byte 0, a 2-byte read acks byte 0 and nacks byte 1");
}

// =====================================================================================================================
// D8 总线清除：SDA 为低时至多 9 个 SCL 脉冲，放开后发 STOP
// =====================================================================================================================
static void
TestBusClear (void)
{
  uint32_t Pulses;
  uint32_t Step;
  uint32_t Release;

  Section("DSP-MON-DDCCI bus clear");

  Check(RkgDispCalcDdcciBusClearStep(0u, 1u) == RKG_DISP_DDCCI_CLEAR_DONE,
        "sda high before any pulse: done at once (no pulse, no extra stop)");
  Check(RkgDispCalcDdcciBusClearStep(0u, 0u) == RKG_DISP_DDCCI_CLEAR_PULSE &&
            RkgDispCalcDdcciBusClearStep(8u, 0u) == RKG_DISP_DDCCI_CLEAR_PULSE,
        "sda low after 0 and after 8 pulses: one more pulse");
  Check(RkgDispCalcDdcciBusClearStep(9u, 0u) == RKG_DISP_DDCCI_CLEAR_STUCK &&
            RkgDispCalcDdcciBusClearStep(9u, 1u) == RKG_DISP_DDCCI_CLEAR_DONE,
        "after 9 pulses: stuck if sda is still low, done if it rose on the last one");
  // 模拟从机在第 Release 个脉冲之后放开 SDA：驱动的循环发出的脉冲数等于 Release（1～9），10 及以上判拉住
  for (Release = 1u; Release <= 10u; Release++) {
    Pulses = 0u;
    for (;;) {
      Step = RkgDispCalcDdcciBusClearStep(Pulses, (Pulses >= Release) ? 1u : 0u);
      if (Step != RKG_DISP_DDCCI_CLEAR_PULSE) {
        break;
      }
      Pulses++;
    }
    Check((Release <= 9u) ? (Step == RKG_DISP_DDCCI_CLEAR_DONE && Pulses == Release)
                          : (Step == RKG_DISP_DDCCI_CLEAR_STUCK && Pulses == 9u),
          "sink releases sda after %u pulse(s): %s after %u pulse(s)", Release,
          (Step == RKG_DISP_DDCCI_CLEAR_DONE) ? "released" : "stuck", Pulses);
  }
}

// =====================================================================================================================
int
main (void)
{
  TestPort();
  TestAddress();
  TestLength();
  TestBits();
  TestAck();
  TestDeviceLength();
  TestReadEnd();
  TestBusClear();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
