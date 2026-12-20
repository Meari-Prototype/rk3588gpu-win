// hosttest_usbc.c：连接器驱动的纯函数主机自测。组 DPA-TC-CONN-DEV 覆盖 ACPI 资源的分类、缺项判定、诊断契约的
// 布局与日志环的去重；组 DPA-TC-CONN-MAP 覆盖 FUSB302 快照的寄存器表、七个寄存器的解码，插入检测的
// TOGSS 方向、两次比较到对端类型的判定、中断位的解码与阈值写入值，以及中断建不起来时退到定时轮询的
// 启停判定与逐拍状态机；组 DPA-TC-PHY-PROBE 覆盖组合 PHY0 的读前核对、读数解码与沿用固件状态的判定。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-CONN
//
// 与驱动共用 usbc/usbc_calc.h、usbc/phy_calc.h 与 usbc/usbc_ioctl.h（都不含内核头），在 x64 用户态编译运行。
// 输入依据是 connector/design.md 的"ACPI 节点"一节：I2cSerialBusV2、GpioInt、GpioIo{14}、GpioIo{20,21}、
// Memory32Fixed；ACPI 把它译成一条 I2C 连接、一条中断、两条 GPIO 连接、一块内存。这些资源还没有写进
// acpi/gpu0-ssdt.asl，该节点由测试 ACPI 表的改动写入。另覆盖缺 I2C、缺中断、少一条 GPIO 连接、多一块内存与
// 其余描述符五种情况（前三种是"材料不齐"的判据，后两种不算错），以及日志环的去重。
// 用法：hosttest_usbc.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。编译见 test/run-usbc.ps1。
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "usbc_calc.h"
#include "usbc_ioctl.h"
#include "phy_calc.h"
#include "tcpci_calc.h"
#include "usbc_dpif.h"

// ---- 检查与分节小计 -------------------------------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list ap;

  va_start(ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, ap);
  printf("\n");
  va_end(ap);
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
  if (gSecName != NULL) {
    printf("  -- %s: %d ok, %d FAIL\n", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  printf("[%s]\n", Name);
}

// ---- 资源表：一条描述符的（类型、连接类、连接类型） ------------------------------------------------------------------
typedef struct _RES_ENTRY {
  unsigned int Type;
  unsigned int Class;
  unsigned int SubType;
} RES_ENTRY;

// 按 ACPI 的写法顺序排：I2C 连接、中断、GPIO 连接、GPIO 连接、内存。
static const RES_ENTRY gBoardResources[] = {
  { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_SERIAL, USBC_CM_TYPE_SERIAL_I2C },
  { USBC_CM_TYPE_INTERRUPT, 0, 0 },
  { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
  { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
  { USBC_CM_TYPE_MEMORY, 0, 0 },
};

// 按一张表计数，返回缺项位。
static unsigned int
CountAll (const RES_ENTRY *Table, int Count, USBC_RES_COUNTS *Counts)
{
  int index;

  memset(Counts, 0, sizeof(*Counts));
  for (index = 0; index < Count; index++) {
    UsbcCountResource(Counts, Table[index].Type, Table[index].Class, Table[index].SubType);
  }
  return UsbcMissingResources(Counts);
}

static void
CheckCounts (const USBC_RES_COUNTS *Counts, unsigned int I2c, unsigned int Int, unsigned int Gpio,
             unsigned int Memory, unsigned int Other)
{
  Check(Counts->I2c == I2c, "i2c=%u (want %u)", Counts->I2c, I2c);
  Check(Counts->GpioInterrupt == Int, "gpio-int=%u (want %u)", Counts->GpioInterrupt, Int);
  Check(Counts->GpioOutput == Gpio, "gpio-io=%u (want %u)", Counts->GpioOutput, Gpio);
  Check(Counts->Memory == Memory, "memory=%u (want %u)", Counts->Memory, Memory);
  Check(Counts->Other == Other, "other=%u (want %u)", Counts->Other, Other);
}

int
main (void)
{
  USBC_RES_COUNTS counts;
  unsigned int missing;
  int index;

  // ---- 契约布局：工具与单测按这些大小解码 ---------------------------------------------------------------
  Section("DPA-TC-CONN-DEV layout");
  Check((unsigned int)sizeof(USBC_STATE) == 604u, "sizeof(USBC_STATE)=%u (want 604)", (unsigned int)sizeof(USBC_STATE));
  Check((unsigned int)offsetof(USBC_STATE, TcpcCreated) == 236u, "offsetof(TcpcCreated)=%u (want 236)",
        (unsigned int)offsetof(USBC_STATE, TcpcCreated));
  Check((unsigned int)offsetof(USBC_STATE, GpioVbusOpen) == 352u, "offsetof(GpioVbusOpen)=%u (want 352)",
        (unsigned int)offsetof(USBC_STATE, GpioVbusOpen));
  Check((unsigned int)offsetof(USBC_STATE, PhyCurMode) == 380u, "offsetof(PhyCurMode)=%u (want 380)",
        (unsigned int)offsetof(USBC_STATE, PhyCurMode));
  Check((unsigned int)offsetof(USBC_STATE, AltAttached) == 444u, "offsetof(AltAttached)=%u (want 444)",
        (unsigned int)offsetof(USBC_STATE, AltAttached));
  Check((unsigned int)offsetof(USBC_STATE, AltEvents) == 488u, "offsetof(AltEvents)=%u (want 488)",
        (unsigned int)offsetof(USBC_STATE, AltEvents));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTxSopSuccess) == 492u, "offsetof(TcpcTxSopSuccess)=%u (want 492)",
        (unsigned int)offsetof(USBC_STATE, TcpcTxSopSuccess));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTxSopPrimeSuccess) == 500u, "offsetof(TcpcTxSopPrimeSuccess)=%u (want 500)",
        (unsigned int)offsetof(USBC_STATE, TcpcTxSopPrimeSuccess));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTxSopDoublePrimeSuccess) == 508u,
        "offsetof(TcpcTxSopDoublePrimeSuccess)=%u (want 508)", (unsigned int)offsetof(USBC_STATE, TcpcTxSopDoublePrimeSuccess));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTxHardResetSuccess) == 516u, "offsetof(TcpcTxHardResetSuccess)=%u (want 516)",
        (unsigned int)offsetof(USBC_STATE, TcpcTxHardResetSuccess));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTxCableResetSuccess) == 524u, "offsetof(TcpcTxCableResetSuccess)=%u (want 524)",
        (unsigned int)offsetof(USBC_STATE, TcpcTxCableResetSuccess));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTraceCount) == 532u, "offsetof(TcpcTraceCount)=%u (want 532)",
        (unsigned int)offsetof(USBC_STATE, TcpcTraceCount));
  Check((unsigned int)offsetof(USBC_STATE, TcpcTraceDropped) == 536u, "offsetof(TcpcTraceDropped)=%u (want 536)",
        (unsigned int)offsetof(USBC_STATE, TcpcTraceDropped));
  Check((unsigned int)offsetof(USBC_STATE, ConnectOutcome) == 540u, "offsetof(ConnectOutcome)=%u (want 540)",
        (unsigned int)offsetof(USBC_STATE, ConnectOutcome));
  Check((unsigned int)offsetof(USBC_STATE, ConnectPdValid) == 572u, "offsetof(ConnectPdValid)=%u (want 572)",
        (unsigned int)offsetof(USBC_STATE, ConnectPdValid));
  Check((unsigned int)offsetof(USBC_STATE, ConnectTimeMs) == 596u, "offsetof(ConnectTimeMs)=%u (want 596)",
        (unsigned int)offsetof(USBC_STATE, ConnectTimeMs));
  Check((unsigned int)offsetof(USBC_STATE, ConnectCount) == 600u, "offsetof(ConnectCount)=%u (want 600)",
        (unsigned int)offsetof(USBC_STATE, ConnectCount));
  Check((unsigned int)sizeof(USBC_TRACE_ENTRY) == 32u, "sizeof(USBC_TRACE_ENTRY)=%u (want 32)",
        (unsigned int)sizeof(USBC_TRACE_ENTRY));
  Check((unsigned int)sizeof(USBC_TRACE_REPLY) == 8208u, "sizeof(USBC_TRACE_REPLY)=%u (want 8208)",
        (unsigned int)sizeof(USBC_TRACE_REPLY));
  Check((unsigned int)offsetof(USBC_TRACE_REPLY, Entries) == 16u, "trace offsetof(Entries)=%u (want 16)",
        (unsigned int)offsetof(USBC_TRACE_REPLY, Entries));
  Check((unsigned int)sizeof(RK3588USBC_DP_STATE) == 64u, "sizeof(RK3588USBC_DP_STATE)=%u (want 64)",
        (unsigned int)sizeof(RK3588USBC_DP_STATE));
  Check((unsigned int)offsetof(USBC_STATE, Counts) == 24u, "offsetof(Counts)=%u (want 24)",
        (unsigned int)offsetof(USBC_STATE, Counts));
  Check((unsigned int)offsetof(USBC_STATE, SpbOpen) == 44u, "offsetof(SpbOpen)=%u (want 44)",
        (unsigned int)offsetof(USBC_STATE, SpbOpen));
  Check((unsigned int)offsetof(USBC_STATE, FusbDeviceId) == 88u, "offsetof(FusbDeviceId)=%u (want 88)",
        (unsigned int)offsetof(USBC_STATE, FusbDeviceId));
  Check((unsigned int)offsetof(USBC_STATE, CcPolling) == 108u, "offsetof(CcPolling)=%u (want 108)",
        (unsigned int)offsetof(USBC_STATE, CcPolling));
  Check((unsigned int)offsetof(USBC_STATE, CcLastStatus0) == 184u, "offsetof(CcLastStatus0)=%u (want 184)",
        (unsigned int)offsetof(USBC_STATE, CcLastStatus0));
  Check((unsigned int)offsetof(USBC_STATE, CcAttachCount) == 128u, "offsetof(CcAttachCount)=%u (want 128)",
        (unsigned int)offsetof(USBC_STATE, CcAttachCount));
  Check((unsigned int)offsetof(USBC_STATE, CcInterrupts) == 144u, "offsetof(CcInterrupts)=%u (want 144)",
        (unsigned int)offsetof(USBC_STATE, CcInterrupts));
  Check((unsigned int)offsetof(USBC_STATE, CcLastTogSs) == 172u, "offsetof(CcLastTogSs)=%u (want 172)",
        (unsigned int)offsetof(USBC_STATE, CcLastTogSs));
  Check((unsigned int)sizeof(USBC_LOG_LINE) == 172u, "sizeof(USBC_LOG_LINE)=%u (want 172)",
        (unsigned int)sizeof(USBC_LOG_LINE));
  Check((unsigned int)sizeof(USBC_LOG_REPLY) == 5520u, "sizeof(USBC_LOG_REPLY)=%u (want 5520)",
        (unsigned int)sizeof(USBC_LOG_REPLY));
  Check((unsigned int)sizeof(USBC_FUSB_SNAPSHOT) == 172u, "sizeof(USBC_FUSB_SNAPSHOT)=%u (want 172)",
        (unsigned int)sizeof(USBC_FUSB_SNAPSHOT));
  Check((unsigned int)offsetof(USBC_FUSB_SNAPSHOT, Raw) == 40u, "offsetof(Raw)=%u (want 40)",
        (unsigned int)offsetof(USBC_FUSB_SNAPSHOT, Raw));
  Check((unsigned int)offsetof(USBC_FUSB_SNAPSHOT, Decoded) == 64u, "offsetof(Decoded)=%u (want 64)",
        (unsigned int)offsetof(USBC_FUSB_SNAPSHOT, Decoded));
  Check((unsigned int)sizeof(USBC_FUSB_DECODED) == 108u, "sizeof(USBC_FUSB_DECODED)=%u (want 108)",
        (unsigned int)sizeof(USBC_FUSB_DECODED));
  Check((unsigned int)sizeof(USBC_PHY_SNAPSHOT) == 172u, "sizeof(USBC_PHY_SNAPSHOT)=%u (want 172)",
        (unsigned int)sizeof(USBC_PHY_SNAPSHOT));
  Check((unsigned int)offsetof(USBC_PHY_SNAPSHOT, Raw) == 24u, "phy offsetof(Raw)=%u (want 24)",
        (unsigned int)offsetof(USBC_PHY_SNAPSHOT, Raw));
  Check((unsigned int)offsetof(USBC_PHY_SNAPSHOT, Decoded) == 96u, "phy offsetof(Decoded)=%u (want 96)",
        (unsigned int)offsetof(USBC_PHY_SNAPSHOT, Decoded));
  Check((unsigned int)sizeof(USBC_PHY_DECODED) == 76u, "sizeof(USBC_PHY_DECODED)=%u (want 76)",
        (unsigned int)sizeof(USBC_PHY_DECODED));
  Check((unsigned int)offsetof(USBC_STATE, PhyMapped) == 188u, "offsetof(PhyMapped)=%u (want 188)",
        (unsigned int)offsetof(USBC_STATE, PhyMapped));
  Check((unsigned int)offsetof(USBC_STATE, PhySuperSpeedPort) == 232u, "offsetof(PhySuperSpeedPort)=%u (want 232)",
        (unsigned int)offsetof(USBC_STATE, PhySuperSpeedPort));
  Check(USBC_STATE_VERSION == 7u, "state version %u (want 7)", (unsigned int)USBC_STATE_VERSION);
  Check(USBC_DRIVER_VERSION == 0x00010000u, "driver version 0x%08X (want 0x00010000)", (unsigned int)USBC_DRIVER_VERSION);

  // ---- 开发板上的资源表：五项齐 ---------------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV board resources");
  missing = CountAll(gBoardResources, (int)(sizeof(gBoardResources) / sizeof(gBoardResources[0])), &counts);
  CheckCounts(&counts, 1, 1, 2, 1, 0);
  Check(missing == 0u, "missing=0x%X (want 0)", missing);
  for (index = 0; index < (int)(sizeof(gBoardResources) / sizeof(gBoardResources[0])); index++) {
    USBC_RES_KIND kind = UsbcClassifyResource(gBoardResources[index].Type, gBoardResources[index].Class,
                                              gBoardResources[index].SubType);
    Check(kind != UsbcResOther, "entry %d classified as %s", index, UsbcResourceName(kind));
  }

  // ---- 缺 I2C：I2C 连接这一条不在 -------------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV missing i2c");
  {
    const RES_ENTRY table[] = {
      { USBC_CM_TYPE_INTERRUPT, 0, 0 },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_MEMORY, 0, 0 },
    };
    missing = CountAll(table, (int)(sizeof(table) / sizeof(table[0])), &counts);
    CheckCounts(&counts, 0, 1, 2, 1, 0);
    Check(missing == USBC_MISSING_I2C, "missing=0x%X (want 0x%X)", missing, (unsigned int)USBC_MISSING_I2C);
  }

  // ---- 缺中断 --------------------------------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV missing interrupt");
  {
    const RES_ENTRY table[] = {
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_SERIAL, USBC_CM_TYPE_SERIAL_I2C },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_MEMORY, 0, 0 },
    };
    missing = CountAll(table, (int)(sizeof(table) / sizeof(table[0])), &counts);
    CheckCounts(&counts, 1, 0, 2, 1, 0);
    Check(missing == USBC_MISSING_GPIOINT, "missing=0x%X (want 0x%X)", missing, (unsigned int)USBC_MISSING_GPIOINT);
  }

  // ---- 少一条 GPIO 连接：5V 开关或 SBU 偏置缺一条 ------------------------------------------------------------
  Section("DPA-TC-CONN-DEV one gpio io");
  {
    const RES_ENTRY table[] = {
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_SERIAL, USBC_CM_TYPE_SERIAL_I2C },
      { USBC_CM_TYPE_INTERRUPT, 0, 0 },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_MEMORY, 0, 0 },
    };
    missing = CountAll(table, (int)(sizeof(table) / sizeof(table[0])), &counts);
    CheckCounts(&counts, 1, 1, 1, 1, 0);
    Check(missing == USBC_MISSING_GPIOOUT, "missing=0x%X (want 0x%X)", missing, (unsigned int)USBC_MISSING_GPIOOUT);
  }

  // ---- 多一块内存：不算缺项，计数为 2 ------------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV extra memory");
  {
    const RES_ENTRY table[] = {
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_SERIAL, USBC_CM_TYPE_SERIAL_I2C },
      { USBC_CM_TYPE_INTERRUPT, 0, 0 },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, USBC_CM_TYPE_GPIO_IO },
      { USBC_CM_TYPE_MEMORY, 0, 0 },
      { USBC_CM_TYPE_MEMORY, 0, 0 },
    };
    missing = CountAll(table, (int)(sizeof(table) / sizeof(table[0])), &counts);
    CheckCounts(&counts, 1, 1, 2, 2, 0);
    Check(missing == 0u, "missing=0x%X (want 0)", missing);
  }

  // ---- 其余描述符：计进 other，不影响判据 -------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV other resources");
  {
    const RES_ENTRY table[] = {
      { USBC_CM_TYPE_MEMORY, 0, 0 },
      { 129, 0, 0 },   // CmResourceTypeDevicePrivate
    };
    missing = CountAll(table, (int)(sizeof(table) / sizeof(table[0])), &counts);
    CheckCounts(&counts, 0, 0, 0, 1, 1);
    Check(missing == (USBC_MISSING_I2C | USBC_MISSING_GPIOINT | USBC_MISSING_GPIOOUT),
          "missing=0x%X (want 0x%X)", missing,
          (unsigned int)(USBC_MISSING_I2C | USBC_MISSING_GPIOINT | USBC_MISSING_GPIOOUT));
    Check(UsbcClassifyResource(USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_GPIO, 0x03) == UsbcResOther,
          "gpio connection with type 3 is not gpio-io");
    Check(UsbcClassifyResource(USBC_CM_TYPE_CONNECTION, USBC_CM_CLASS_SERIAL, USBC_CM_TYPE_SERIAL_SPI) == UsbcResOther,
          "spi connection is not i2c");
  }

  // ---- 每类的名称与必需个数 ---------------------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV names");
  Check(strcmp(UsbcResourceName(UsbcResI2c), "i2c") == 0, "i2c name");
  Check(strcmp(UsbcResourceName(UsbcResGpioInterrupt), "gpio-int") == 0, "gpio-int name");
  Check(strcmp(UsbcResourceName(UsbcResGpioOutput), "gpio-io") == 0, "gpio-io name");
  Check(strcmp(UsbcResourceName(UsbcResMemory), "memory") == 0, "memory name");
  Check(strcmp(UsbcResourceName(UsbcResOther), "other") == 0, "other name");
  Check(UsbcResourceRequired(UsbcResGpioOutput) == 2, "gpio-io needs 2, got %u",
        (unsigned int)UsbcResourceRequired(UsbcResGpioOutput));
  Check(UsbcResourceRequired(UsbcResI2c) == 1, "i2c needs 1");
  Check(UsbcResourceRequired(UsbcResMemory) == 1, "memory needs 1");

  // ---- FUSB302 的寄存器表与七个寄存器的解码：DPA-TC-CONN-MAP -----------------------------------------------
  // 输入依据：DEVICE_ID 0x81 为开发板实测（UEFI 固件日志 "Fusb302: Device ID 0x81"）；其余寄存器的值按
  // docs/external/fusb302/README.md 的位定义逐位取值，TOGSS 0～7、BC_LVL 0～3、HOST_CUR 的四个值各输入一遍。
  Section("DPA-TC-CONN-MAP fusb decode");
  {
    USBC_FUSB_DECODED decoded;
    uint32_t slot;
    uint32_t other;
    uint32_t mask;
    uint32_t hits43 = 0;
    uint32_t duplicates = 0;

    // 地址表：前 15 项 0x01～0x0F，后 7 项 0x3C～0x42，22 项互不相同，不含 FIFO 口 0x43。
    Check(UsbcFusbRegisterAt(0) == 0x01u, "reg[0]=0x%02X (want 0x01)", (unsigned int)UsbcFusbRegisterAt(0));
    Check(UsbcFusbRegisterAt(14) == 0x0Fu, "reg[14]=0x%02X (want 0x0F)", (unsigned int)UsbcFusbRegisterAt(14));
    Check(UsbcFusbRegisterAt(15) == 0x3Cu, "reg[15]=0x%02X (want 0x3C)", (unsigned int)UsbcFusbRegisterAt(15));
    Check(UsbcFusbRegisterAt(21) == 0x42u, "reg[21]=0x%02X (want 0x42)", (unsigned int)UsbcFusbRegisterAt(21));
    Check(UsbcFusbRegisterAt(USBC_FUSB_REG_COUNT) == 0u, "reg[22]=0 (out of range)");
    mask = 0;
    for (slot = 0; slot < USBC_FUSB_REG_COUNT; slot++) {
      uint8_t reg = UsbcFusbRegisterAt(slot);
      if (reg == 0x43u) {
        hits43++;
      }
      if (UsbcFusbRegClearedByRead(reg) != 0) {
        mask |= (1u << slot);
      }
      for (other = 0; other < slot; other++) {
        if (UsbcFusbRegisterAt(other) == reg) {
          duplicates++;
        }
      }
    }
    Check(hits43 == 0u, "no register is the FIFO port 0x43 (%u hits)", hits43);
    Check(duplicates == 0u, "22 addresses are distinct (%u duplicates)", duplicates);
    Check(mask == ((1u << 17) | (1u << 18) | (1u << 21)),
          "read-clears mask 0x%06X (want 0x%06X, INTERRUPTA/INTERRUPTB/INTERRUPT)",
          mask, (unsigned int)((1u << 17) | (1u << 18) | (1u << 21)));

    // DEVICE_ID：开发板实测 0x81，高 4 位是 8；另输入一个高 4 位不是 8 的值。
    memset(&decoded, 0, sizeof(decoded));
    mask = UsbcFusbDecodeReg(USBC_FUSB_REG_DEVICE_ID, 0x81, &decoded);
    Check(mask == USBC_FUSB_DECODE_DEVICE_ID, "device id decode mask 0x%X (want 0x%X)",
          mask, (unsigned int)USBC_FUSB_DECODE_DEVICE_ID);
    Check(decoded.Id == 0x81u, "device id 0x%02X (want 0x81)", decoded.Id);
    Check(decoded.Version == 8u, "device id version %u (want 8)", decoded.Version);
    Check(decoded.IdOk == 1u, "device id 0x81 is ok");
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_DEVICE_ID, 0x11, &decoded);
    Check(decoded.Version == 1u && decoded.IdOk == 0u, "device id 0x11: version %u, ok %u (want 1, 0)",
          decoded.Version, decoded.IdOk);

    // SWITCHES0：全清、全置各一遍，再取 bit6、bit4、bit2 三位。
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_SWITCHES0, 0x00, &decoded);
    Check(decoded.Cc1Pu == 0u && decoded.Cc2Pu == 0u && decoded.VconnCc1 == 0u && decoded.VconnCc2 == 0u &&
          decoded.MeasCc1 == 0u && decoded.MeasCc2 == 0u && decoded.Cc1Pd == 0u && decoded.Cc2Pd == 0u,
          "switches0 0x00: all eight bits clear");
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_SWITCHES0, 0xFF, &decoded);
    Check(decoded.Cc1Pu == 1u && decoded.Cc2Pu == 1u && decoded.VconnCc1 == 1u && decoded.VconnCc2 == 1u &&
          decoded.MeasCc1 == 1u && decoded.MeasCc2 == 1u && decoded.Cc1Pd == 1u && decoded.Cc2Pd == 1u,
          "switches0 0xFF: all eight bits set");
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_SWITCHES0, 0x54, &decoded);
    Check(decoded.Cc1Pu == 1u && decoded.Cc2Pu == 0u && decoded.VconnCc1 == 1u && decoded.VconnCc2 == 0u &&
          decoded.MeasCc1 == 1u && decoded.MeasCc2 == 0u && decoded.Cc1Pd == 0u && decoded.Cc2Pd == 0u,
          "switches0 0x54: cc1-pu, vconn-cc1, meas-cc1 only");

    // SWITCHES1：0xB4 = 1011 0100；SPECREV 两位的两个值另各输入一次。
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_SWITCHES1, 0xB4, &decoded);
    Check(decoded.PowerRole == 1u && decoded.SpecRev == 1u && decoded.DataRole == 1u &&
          decoded.AutoGcrc == 1u && decoded.TxCc1En == 0u && decoded.TxCc2En == 0u,
          "switches1 0xB4: powerrole, specrev 1, datarole, auto-gcrc");
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_SWITCHES1, 0xFF, &decoded);
    Check(decoded.SpecRev == 3u && decoded.TxCc1En == 1u && decoded.TxCc2En == 1u,
          "switches1 0xFF: specrev %u, both TXCC enabled", decoded.SpecRev);

    // CONTROL0：HOST_CUR 的四个值（0 无、1 缺省、2 1.5 A、3 3.0 A），加上三个单位。
    for (slot = 0; slot < 4u; slot++) {
      memset(&decoded, 0, sizeof(decoded));
      UsbcFusbDecodeReg(USBC_FUSB_REG_CONTROL0, (uint8_t)(slot << 2), &decoded);
      Check(decoded.HostCur == slot, "control0 host-cur %u (want %u)", decoded.HostCur, slot);
    }
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_CONTROL0, 0x6D, &decoded);
    Check(decoded.HostCur == 3u && decoded.IntMask == 1u && decoded.TxFlush == 1u && decoded.TxStart == 1u,
          "control0 0x6D: host-cur 3, int-mask, tx-flush, tx-start");

    // CONTROL2：MODE 的四个取值（0 未定义、1 DRP、2 UFP、3 DFP），加上 TOGGLE。
    for (slot = 0; slot < 4u; slot++) {
      memset(&decoded, 0, sizeof(decoded));
      UsbcFusbDecodeReg(USBC_FUSB_REG_CONTROL2, (uint8_t)(slot << 1), &decoded);
      Check(decoded.Mode == slot && decoded.Toggle == 0u, "control2 mode %u, toggle 0", decoded.Mode);
    }
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_CONTROL2, 0x07, &decoded);
    Check(decoded.Mode == 3u && decoded.Toggle == 1u, "control2 0x07: mode 3 (DFP), toggle 1");

    // STATUS0：BC_LVL 的四个取值（0 开路、1 缺省、2 1.5 A、3 3.0 A），加上 COMP 与 VBUSOK。
    for (slot = 0; slot < 4u; slot++) {
      memset(&decoded, 0, sizeof(decoded));
      UsbcFusbDecodeReg(USBC_FUSB_REG_STATUS0, (uint8_t)slot, &decoded);
      Check(decoded.BcLevel == slot && decoded.Comp == 0u && decoded.VbusOk == 0u,
            "status0 bc-lvl %u, comp 0, vbus-ok 0", decoded.BcLevel);
    }
    memset(&decoded, 0, sizeof(decoded));
    UsbcFusbDecodeReg(USBC_FUSB_REG_STATUS0, 0xA5, &decoded);
    Check(decoded.BcLevel == 1u && decoded.Comp == 1u && decoded.VbusOk == 1u,
          "status0 0xA5: bc-lvl 1, comp 1, vbus-ok 1");

    // STATUS1A：TOGSS 的八个取值（3、4 未定义，也各输入一遍）。
    for (slot = 0; slot < 8u; slot++) {
      memset(&decoded, 0, sizeof(decoded));
      UsbcFusbDecodeReg(USBC_FUSB_REG_STATUS1A, (uint8_t)(slot << 3), &decoded);
      Check(decoded.TogSs == slot, "status1a togss %u (want %u)", decoded.TogSs, slot);
    }

    // 不参与解码的寄存器返回 0，快照的解码位不置。
    memset(&decoded, 0, sizeof(decoded));
    Check(UsbcFusbDecodeReg(0x04, 0x00, &decoded) == 0u, "MEASURE is not decoded");
    Check(UsbcFusbDecodeReg(0x0B, 0x0F, &decoded) == 0u, "POWER is not decoded");
  }

  // ---- 插入与方向检测：TOGSS、两次比较、中断位与阈值 --------------------------------------------------------
  // 输入依据：TOGSS 的八个取值、BC_LVL 与 Rp 档位见 docs/external/fusb302/README.md 的"寄存器"与"CC 检测"；
  // 两次比较的阈值 38、4 取自同一文件的"作为供电端判别对端"表（缺省 USB 档）。
  Section("DPA-TC-CONN-MAP cc detect");
  {
    static const uint32_t wantDirection[8] = {
      USBC_CC_NONE, USBC_CC_CC1, USBC_CC_CC2, USBC_CC_NONE,
      USBC_CC_NONE, USBC_CC_CC1, USBC_CC_CC2, USBC_CC_NONE
    };
    static const int wantSource[8] = { 0, 1, 1, 0, 0, 0, 0, 0 };
    uint32_t slot;
    uint8_t raw[USBC_FUSB_REG_COUNT];
    USBC_FUSB_DECODED decoded;

    // TOGSS 0～7：0 轮询中、1 与 2 作为供电端在 CC1、CC2 上发现对端、5 与 6 作为受电端、7 音频附件，
    // 3 与 4 未定义。八种各输入一遍。
    for (slot = 0; slot < 8u; slot++) {
      uint32_t direction = UsbcCcDirectionFromTogSs(slot);
      Check(direction == wantDirection[slot] && UsbcCcTogSsIsSource(slot) == wantSource[slot],
            "togss %u: direction %s (%s), source %d", slot, UsbcCcDirectionName(direction),
            direction == wantDirection[slot] ? "ok" : "wrong", UsbcCcTogSsIsSource(slot));
    }

    // 阈值写进 MEASURE 的值：MDAC 的原值。开发板实测：按 bit7:2 左移两位写 0x98，读回 0x18，两者只差 bit7——
    // 芯片不保存这一位；留下的 0x18 是 MDAC 24（1050 mV），Ra 判别那一步的 0x10 是 MDAC 16（714 mV），
    // Rd 的 408 mV 都在两者之下，两次比较的 COMP 因此都是 0，对端被判成 Ra。改正后写 0x26 与 0x04。
    Check(UsbcFusbMeasureMdac(USBC_FUSB_MDAC_RD_DEFAULT) == 0x26u, "measure for mdac 38 is 0x%02X (want 0x26)",
          (unsigned int)UsbcFusbMeasureMdac(USBC_FUSB_MDAC_RD_DEFAULT));
    Check(UsbcFusbMeasureMdac(USBC_FUSB_MDAC_RA_DEFAULT) == 0x04u, "measure for mdac 4 is 0x%02X (want 0x04)",
          (unsigned int)UsbcFusbMeasureMdac(USBC_FUSB_MDAC_RA_DEFAULT));
    Check(((unsigned int)UsbcFusbMeasureMdac(USBC_FUSB_MDAC_RD_DEFAULT) & 0x80u) == 0u &&
          ((unsigned int)UsbcFusbMeasureMdac(USBC_FUSB_MDAC_RA_DEFAULT) & 0x80u) == 0u,
          "the written mdac keeps bit7 clear (the chip does not keep it)");
    Check(UsbcFusbMeasureMdac(0x7Fu) == 0x7Fu, "mdac 127 is written unchanged");
    Check((uint8_t)(0x98u & 0x7Fu) == 0x18u, "board readback of the old 0x98 is 0x18, bit7 dropped");

    // 开发板实测（安卓平板接上时）：STATUS0 读回 0x01，即 BC_LVL 1、COMP 0、VBUSOK 0。
    // COMP 为 0 表示 CC 电压在当时的阈值以下；两次比较的 COMP 都是 0，对端因此被判成 Ra。
    memset(&decoded, 0, sizeof(decoded));
    Check(UsbcFusbDecodeReg(USBC_FUSB_REG_STATUS0, 0x01u, &decoded) == USBC_FUSB_DECODE_STATUS0,
          "status0 0x01 decodes");
    Check(decoded.BcLevel == 1u && decoded.Comp == 0u && decoded.VbusOk == 0u,
          "board status0 0x01: bc-lvl %u, comp %u, vbus-ok %u", decoded.BcLevel, decoded.Comp, decoded.VbusOk);
    Check(UsbcTcpcSourceCcState(0u, decoded.Comp) == USBC_TCPC_STATE_SRC_RA,
          "board reading (comp 0 at both thresholds) was judged ra");

    // 测一根 CC 时 SWITCHES0：只开这根的上拉与比较器输入。
    Check(UsbcCcSourceSwitches0(USBC_CC_CC1) == 0x44u, "switches0 for cc1 is 0x%02X (want 0x44)",
          (unsigned int)UsbcCcSourceSwitches0(USBC_CC_CC1));
    Check(UsbcCcSourceSwitches0(USBC_CC_CC2) == 0x88u, "switches0 for cc2 is 0x%02X (want 0x88)",
          (unsigned int)UsbcCcSourceSwitches0(USBC_CC_CC2));
    Check(UsbcCcSourceSwitches0(USBC_CC_NONE) == 0x00u, "switches0 for no direction is 0");
    Check(UsbcCcOtherDirection(USBC_CC_CC1) == USBC_CC_CC2, "other of cc1 is cc2");
    Check(UsbcCcOtherDirection(USBC_CC_CC2) == USBC_CC_CC1, "other of cc2 is cc1");
    Check(UsbcCcOtherDirection(USBC_CC_NONE) == USBC_CC_NONE, "other of none is none");

    // 开发板实测：接上期间拔出的那一次中断，0x42 读回 0x21（COMP_CHNG 与 BC_LVL 同时置位）。
    Check(UsbcTcpcAlertsFromInterrupts(0x00u, 0x00u, 0x21u) == (USBC_ALERT_COMP_CHNG | USBC_ALERT_BC_LVL),
          "board interrupt 0x21: comparator change and bc_lvl change");

    // 快照读掉尚未处理的告警：三个读后清零的寄存器里有非零值时判为有。
    memset(raw, 0, sizeof(raw));
    Check(UsbcFusbPendingAlerts(0xFFFFFFFFu, raw) == 0u, "all-zero registers keep nothing pending");
    raw[USBC_FUSB_IDX_INTERRUPTA] = 0x40;
    Check(UsbcFusbPendingAlerts(0xFFFFFFFFu, raw) == 1u, "INTERRUPTA bit is seen as a pending alert");
    raw[USBC_FUSB_IDX_INTERRUPTB] = 0x01;
    Check(UsbcFusbPendingAlerts(0xFFFFFFFFu, raw) == 3u, "INTERRUPTB is added (0x%X)",
          (unsigned int)UsbcFusbPendingAlerts(0xFFFFFFFFu, raw));
    raw[USBC_FUSB_IDX_INTERRUPT] = 0x10;
    Check(UsbcFusbPendingAlerts(0xFFFFFFFFu, raw) == 7u, "INTERRUPT is added (0x%X)",
          (unsigned int)UsbcFusbPendingAlerts(0xFFFFFFFFu, raw));
    Check(UsbcFusbPendingAlerts(0u, raw) == 0u, "registers that failed to read are not counted");
    Check(USBC_FUSB_IDX_INTERRUPTA == 17u && USBC_FUSB_IDX_INTERRUPTB == 18u && USBC_FUSB_IDX_INTERRUPT == 21u,
          "pending-alert indexes are 17, 18, 21");

  }

  // ---- 中断建不起来时退到定时轮询：启停判定与逐拍状态机 ----------------------------------------------------
  // 输入依据：开发板实测。中断对象建失败的状态码为 0xC0000184；不接设备时一次快照读到的 CONTROL2 = 0x07
  // （DFP 加 TOGGLE）、STATUS1A = 0x00（TOGSS = 0 轮询中）、STATUS0 = 0x23（bc-lvl 3.0A、COMP 1、
  // VBUSOK 0）、三个中断寄存器全 0。
  // 定时轮询与中断回调运行同一个状态机，读的寄存器与判定的规则两边相同；这里的逐拍序列按
  // usbc/alert.c 的 UsbcAlertDispatch 走的分支核对：轮询无事件 → TOGDONE 停轮询、两次比较 → 记接上 →
  // COMP_CHNG 记拔出 → 恢复轮询。
  Section("DPA-TC-CONN-MAP cc poll fallback");
  {
    // 退到轮询的判定：中断对象在手就不退，没有就退。
    Check(UsbcCcNeedsFallbackPolling(1u) == 0, "interrupt created: no fallback polling");
    Check(UsbcCcNeedsFallbackPolling(0u) == 1, "no interrupt object: fallback polling");

    // 一次到期要不要读：退到轮询、I2C 已开、D0 期间三者缺一都不读。
    Check(UsbcCcPollTickRuns(1u, 1u, 1u) == 1, "tick runs when fallback, spb open, in d0");
    Check(UsbcCcPollTickRuns(0u, 1u, 1u) == 0, "no tick without fallback (interrupt drives detection)");
    Check(UsbcCcPollTickRuns(1u, 0u, 1u) == 0, "no tick while the i2c target is closed");
    Check(UsbcCcPollTickRuns(1u, 1u, 0u) == 0, "no tick after d0 exit");
    Check(UsbcCcPollTickRuns(0u, 0u, 0u) == 0, "no tick when all three are off");

    // 读完要不要继续：退到轮询期间一直继续（I2C 没开也要装着，等它打开），离开 D0 停。
    Check(UsbcCcPollRearm(1u, 1u) == 1, "rearm while fallback and in d0");
    Check(UsbcCcPollRearm(1u, 0u) == 0, "no rearm after d0 exit");
    Check(UsbcCcPollRearm(0u, 1u) == 0, "no rearm when the interrupt object is available");

    // 间隔：插入判据是 10 s 内记一次接上，一拍的间隔必须远小于它。
    Check(USBC_CC_POLL_TICK_MS <= 1000u, "poll tick %u ms leaves margin to the 10 s attach criterion",
          (unsigned int)USBC_CC_POLL_TICK_MS);

    // 定时轮询读到的三个中断寄存器交给与中断回调相同的告警处理，下面是它依次会见到的读数。
    // 第 1 拍：开发板实测的空载读数。三个中断寄存器全 0：没有要处理的事项，这一拍不进告警处理。
    Check(UsbcTcpcAlertsFromInterrupts(0x00u, 0x00u, 0x00u) == 0u, "board idle: nothing to handle");
    Check(UsbcCcTogSsIsSource(0u) == 0 && UsbcCcDirectionFromTogSs(0u) == USBC_CC_NONE,
          "board idle: togss 0 is still polling");

    // 第 2 拍：对端插上之后，芯片停轮询并置 TOGDONE（INTERRUPTA bit6），TOGSS = 1（CC1）。
    // 告警处理停轮询、在两根 CC 上各按两个阈值比较：CC1 为 Rd、CC2 开路，记有对端并报告 CC_STATUS 0x02。
    {
      uint32_t direction = UsbcCcDirectionFromTogSs(1u);
      uint32_t active = UsbcTcpcSourceCcState(0u, 1u);   // Rd 阈值上 COMP=0、Ra 阈值上 COMP=1
      uint32_t other = UsbcTcpcSourceCcState(1u, 0u);    // 另一根在 Rd 阈值上 COMP=1
      Check(UsbcTcpcAlertsFromInterrupts(0x40u, 0x00u, 0x00u) == USBC_ALERT_TOGDONE, "polling tick sees togdone");
      Check(UsbcCcTogSsIsSource(1u) == 1 && direction == USBC_CC_CC1, "togss 1: source found a peer on cc1");
      Check(active == USBC_TCPC_STATE_SRC_RD && other == USBC_TCPC_STATE_OPEN, "cc1 rd, cc2 open");
      Check(UsbcTcpcCcStatus(active, other, 0, 0) == 0x02u && UsbcTcpcCcStatusAttached(0x02u) == 1u,
            "reported cc_status 0x02 counts as attached");
    }

    // 第 3 拍：有对端期间对端拔掉（INTERRUPT bit5 置位、STATUS0 的 COMP 回 1，开发板空载实测 0x23 的 COMP 就是 1）。
    // 告警处理把通信用的 CC 记为开路并报告 CC_STATUS 0x00。
    Check(UsbcTcpcAlertsFromInterrupts(0x00u, 0x00u, 0x20u) == USBC_ALERT_COMP_CHNG, "attached tick sees the comparator change");
    Check((0x23u & USBC_FUSB_STATUS0_COMP) != 0 && UsbcTcpcCcStatusAttached(UsbcTcpcCcStatus(0, 0, 0, 0)) == 0u,
          "comp 1 means the cc is open: reported cc_status 0x00 is not attached");

    // 复核不通过的三种轮询结果：通信用的 CC 开路、只有线缆的 Ra、音频附件（TOGSS 7），都重新开始轮询。
    Check(UsbcTcpcSourceCcState(1u, 0u) == USBC_TCPC_STATE_OPEN, "open on the active cc: polling resumes");
    Check(UsbcTcpcCcStatusAttached(UsbcTcpcCcStatus(USBC_TCPC_STATE_SRC_RA, USBC_TCPC_STATE_OPEN, 0, 0)) == 0u,
          "ra on one cc without rd on the other is a cable without a sink");
    Check(UsbcCcTogSsIsSource(7u) == 0 && UsbcCcDirectionFromTogSs(7u) == USBC_CC_NONE, "togss 7 is an audio accessory");
    // TOGSS 5、6 是本端出 Rd 时发现对端：给出 CC，但不是"供电端发现对端"。
    Check(UsbcCcTogSsIsSource(5u) == 0 && UsbcCcDirectionFromTogSs(5u) == USBC_CC_CC1, "togss 5: sink found a peer on cc1");
    Check(UsbcCcTogSsIsSource(6u) == 0 && UsbcCcDirectionFromTogSs(6u) == USBC_CC_CC2, "togss 6: sink found a peer on cc2");
  }

  // ---- 组合 PHY0 的只读探测：读前核对、解码与沿用固件状态的判定 -----------------------------------------------
  // 输入依据：时钟门、软复位与 PMU1 的读数取 usbdp-phy/platform.md 的"时钟与电源"一节（开发板实测：门控 0x50 与
  // 0x0、五个复位全 0、PD_VO0 已上电）；PMA 与 GRF 的读数按 docs/external/rk3588-usbdp-phy/README.md 的位定义与
  // "UEFI 固件交给系统时的状态"推出：正插、DP 在 PHY 通道 2 与 3（寄存器 0x0288 的值为 0xC0）、LCPLL 锁定、
  // SuperSpeed 口为 0x0188。三组输入各一遍：固件状态、全部复位、时钟门关。
  Section("DPA-TC-PHY-PROBE");
  {
    uint32_t raw[USBC_PHY_RAW_COUNT];
    USBC_PHY_DECODED decoded;
    uint32_t mask;
    uint32_t skip;

    // ---- 第一组：固件状态（开发板实测的门控 0x50 与 0x0、复位全 0、PD_VO0 已上电） ----
    memset(raw, 0, sizeof(raw));
    raw[USBC_PHY_RAW_GATE_CON02] = 0x00000050u;      // bit8 为 0：时钟门开
    raw[USBC_PHY_RAW_GATE_CON72] = 0x00000000u;
    raw[USBC_PHY_RAW_SOFTRST_CON02] = 0x00000000u;   // 五个复位都已放开
    raw[USBC_PHY_RAW_SOFTRST_CON72] = 0x00000000u;
    raw[USBC_PHY_RAW_GATE_CON55] = 0x00000000u;      // bit10 为 0：VO0 GRF 的门开
    raw[USBC_PHY_RAW_PMU1_STATUS] = 0xFFFF8003u;     // bit17 为 1：PD_VO0 已上电
    raw[USBC_PHY_RAW_PMA_LANE_MUX] = 0x000000C0u;    // bit7:4 里 PHY 通道 2、3（bit6、bit7）为 1：给 DP；0、1 给 USB
    raw[USBC_PHY_RAW_PMA_DP_LINK] = 0x00000000u;     // RBR，不交换
    raw[USBC_PHY_RAW_PMA_SSC_EN] = 0x00000000u;
    raw[USBC_PHY_RAW_PMA_LCPLL] = 0x00000080u;       // bit7：锁定
    raw[USBC_PHY_RAW_PMA_ROPLL] = 0x00000000u;       // 没有 DP 输出，ROPLL 未锁
    raw[USBC_PHY_RAW_PMA_DP_RSTN] = 0x0000000Cu;     // bit3、bit2：都放开
    raw[USBC_PHY_RAW_PMA_CDR_LANE0] = 0x00000001u;
    raw[USBC_PHY_RAW_PMA_CDR_LANE2] = 0x00000000u;
    raw[USBC_PHY_RAW_USBDP_GRF] = 0x00006000u;       // bit13 low_pwrn、bit14 rx_lfps
    raw[USBC_PHY_RAW_USB_GRF] = 0x00000188u;         // SuperSpeed 口开
    raw[USBC_PHY_RAW_VO0_GRF] = 0x00000040u;         // PHY 通道 3 承载 DP1，通道 2 承载 DP0

    skip = UsbcPhyPmaSkipReason(raw[USBC_PHY_RAW_GATE_CON02], raw[USBC_PHY_RAW_GATE_CON72],
                                raw[USBC_PHY_RAW_SOFTRST_CON02], raw[USBC_PHY_RAW_SOFTRST_CON72]);
    Check(skip == 0u, "firmware state: pma readable (skip 0x%X)", skip);
    skip = UsbcPhyVo0SkipReason(raw[USBC_PHY_RAW_PMU1_STATUS], raw[USBC_PHY_RAW_GATE_CON55]);
    Check(skip == 0u, "firmware state: vo0 grf readable (skip 0x%X)", skip);

    memset(&decoded, 0, sizeof(decoded));
    mask = 0;
    UsbcPhyDecode(0xFFFFFFFFu, raw, &decoded, &mask);
    Check(mask == (USBC_PHY_DECODE_PMA | USBC_PHY_DECODE_GRF | USBC_PHY_DECODE_VO0),
          "firmware state: decode mask 0x%X (want 0x7)", mask);
    Check(decoded.Mode == USBC_PHY_MODE_USBDP2, "firmware state: mode %s (want usbdp2)",
          UsbcPhyModeName(decoded.Mode));
    Check(decoded.Direction == USBC_PHY_FLIP_NORMAL, "firmware state: direction %s (want normal)",
          UsbcPhyDirectionName(decoded.Direction));
    Check(decoded.DpLanes == 2u, "firmware state: %u dp lanes (want 2)", decoded.DpLanes);
    Check(decoded.LaneMux == 0x0Cu && decoded.DpTxEnable == 0x00u, "firmware state: lane mux 0x%X, dp tx 0x%X",
          decoded.LaneMux, decoded.DpTxEnable);
    Check(decoded.DpRate == 0u && decoded.LaneSwap == 0u, "firmware state: rate %u, lane swap %u",
          decoded.DpRate, decoded.LaneSwap);
    Check(decoded.LcpllLocked == 1u && decoded.RopllLocked == 0u, "firmware state: lcpll %s, ropll %s",
          UsbcPhyLockName(decoded.LcpllLocked), UsbcPhyLockName(decoded.RopllLocked));
    Check(decoded.DpResetReleased == 1u, "firmware state: dp resets released");
    Check(decoded.CdrLane0 == 1u && decoded.CdrLane2 == 0u, "firmware state: cdr lane0 %u, lane2 %u",
          decoded.CdrLane0, decoded.CdrLane2);
    Check(decoded.LowPwrn == 1u && decoded.RxLfps == 1u, "firmware state: low_pwrn %u, rx_lfps %u",
          decoded.LowPwrn, decoded.RxLfps);
    Check(decoded.SuperSpeedPort == USBC_PHY_SS_OPEN, "firmware state: superspeed %s",
          UsbcPhySuperSpeedName(decoded.SuperSpeedPort));
    Check(decoded.VoLaneSelect == 0x40u && decoded.VoAuxInverted == 0u && decoded.VoHpd == 0u,
          "firmware state: vo lane select 0x%X, aux inverted %u, hpd %u",
          decoded.VoLaneSelect, decoded.VoAuxInverted, decoded.VoHpd);
    Check(decoded.ReuseFirmware == 1u, "firmware state: reused");

    // ---- 第二组：全部复位（五个复位都置位） ----
    raw[USBC_PHY_RAW_SOFTRST_CON02] = 0x00000F00u;   // bit8～11
    raw[USBC_PHY_RAW_SOFTRST_CON72] = 0x00000004u;   // bit2 pma_apb
    skip = UsbcPhyPmaSkipReason(raw[USBC_PHY_RAW_GATE_CON02], raw[USBC_PHY_RAW_GATE_CON72],
                                raw[USBC_PHY_RAW_SOFTRST_CON02], raw[USBC_PHY_RAW_SOFTRST_CON72]);
    Check(skip == USBC_PHY_SKIP_PMA_RESET, "all resets: pma skip 0x%X (want 0x%X)",
          skip, (unsigned int)USBC_PHY_SKIP_PMA_RESET);
    // 复位中不读 PMA：ValidMask 里没有那八项，解码只能给出模式和方向都是"没有"。
    {
      uint32_t valid = 0xFFFFFFFFu & ~((1u << USBC_PHY_RAW_PMA_LANE_MUX) | (1u << USBC_PHY_RAW_PMA_DP_LINK) |
                                       (1u << USBC_PHY_RAW_PMA_SSC_EN) | (1u << USBC_PHY_RAW_PMA_LCPLL) |
                                       (1u << USBC_PHY_RAW_PMA_ROPLL) | (1u << USBC_PHY_RAW_PMA_DP_RSTN) |
                                       (1u << USBC_PHY_RAW_PMA_CDR_LANE0) | (1u << USBC_PHY_RAW_PMA_CDR_LANE2));
      memset(&decoded, 0, sizeof(decoded));
      mask = 0;
      UsbcPhyDecode(valid, raw, &decoded, &mask);
      Check(decoded.Mode == USBC_PHY_MODE_NONE && decoded.Direction == USBC_PHY_FLIP_UNKNOWN,
            "all resets: mode %s, direction %s", UsbcPhyModeName(decoded.Mode),
            UsbcPhyDirectionName(decoded.Direction));
      Check(decoded.ReuseFirmware == 0u, "all resets: firmware state not reused");
    }

    // ---- 第三组：时钟门关（GATE_CON02 bit8 与 GATE_CON72 bit2 都置 1） ----
    raw[USBC_PHY_RAW_GATE_CON02] = 0x00000150u;
    raw[USBC_PHY_RAW_GATE_CON72] = 0x00000004u;
    raw[USBC_PHY_RAW_SOFTRST_CON02] = 0x00000000u;
    raw[USBC_PHY_RAW_SOFTRST_CON72] = 0x00000000u;
    skip = UsbcPhyPmaSkipReason(raw[USBC_PHY_RAW_GATE_CON02], raw[USBC_PHY_RAW_GATE_CON72],
                                raw[USBC_PHY_RAW_SOFTRST_CON02], raw[USBC_PHY_RAW_SOFTRST_CON72]);
    Check(skip == USBC_PHY_SKIP_PMA_GATE, "clock gated: pma skip 0x%X (want 0x%X)",
          skip, (unsigned int)USBC_PHY_SKIP_PMA_GATE);

    // ---- VO0 GRF 的两个前提 ----
    Check(UsbcPhyVo0SkipReason(0xFFFD0003u, 0x00000000u) == USBC_PHY_SKIP_VO0_POWER,
          "vo0: pd_vo0 off is a skip reason");
    Check(UsbcPhyVo0SkipReason(0xFFFF8003u, 0x00000400u) == USBC_PHY_SKIP_VO0_GATE,
          "vo0: pclk_vo0grf gate closed is a skip reason");
    Check(UsbcPhyVo0SkipReason(0x00000000u, 0x00000400u) ==
          (USBC_PHY_SKIP_VO0_POWER | USBC_PHY_SKIP_VO0_GATE), "vo0: both reasons at once");

    // ---- 用途位的其余取值：反插、纯 DP、全 USB、不是一对的三种 ----
    Check(UsbcPhyModeFromLaneMux(0x03u) == USBC_PHY_MODE_USBDP2 &&
          UsbcPhyDirectionFromLaneMux(0x03u) == USBC_PHY_FLIP_FLIP, "lane mux 0x3: usbdp2, flip");
    Check(UsbcPhyModeFromLaneMux(0x0Fu) == USBC_PHY_MODE_DP4 &&
          UsbcPhyDirectionFromLaneMux(0x0Fu) == USBC_PHY_FLIP_UNKNOWN, "lane mux 0xF: dp4, no direction");
    Check(UsbcPhyModeFromLaneMux(0x00u) == USBC_PHY_MODE_NONE, "lane mux 0x0: none");
    Check(UsbcPhyModeFromLaneMux(0x07u) == USBC_PHY_MODE_NONE, "lane mux 0x7 (three lanes): none");
    Check(UsbcPhyModeFromLaneMux(0x06u) == USBC_PHY_MODE_NONE, "lane mux 0x6 (not a pair): none");
    Check(UsbcPhyDpLaneCount(0x0Fu) == 4u && UsbcPhyDpLaneCount(0x0Cu) == 2u && UsbcPhyDpLaneCount(0x03u) == 2u &&
          UsbcPhyDpLaneCount(0x05u) == 2u && UsbcPhyDpLaneCount(0x00u) == 0u,
          "dp lane counts: 0xF=%u, 0xC=%u, 0x3=%u, 0x5=%u, 0x0=%u",
          UsbcPhyDpLaneCount(0x0Fu), UsbcPhyDpLaneCount(0x0Cu), UsbcPhyDpLaneCount(0x03u),
          UsbcPhyDpLaneCount(0x05u), UsbcPhyDpLaneCount(0x00u));

    // ---- SuperSpeed 口的三种取值 ----
    Check(UsbcPhySuperSpeedPort(0x00000188u) == USBC_PHY_SS_OPEN, "usb grf 0x0188: open");
    Check(UsbcPhySuperSpeedPort(0x00001100u) == USBC_PHY_SS_CLOSED, "usb grf 0x1100: closed");
    Check(UsbcPhySuperSpeedPort(0x00000180u) == USBC_PHY_SS_OTHER, "usb grf 0x0180: other");
    Check(UsbcPhySuperSpeedPort(0xFFFF0188u) == USBC_PHY_SS_OPEN, "only bit15:0 decides the port state");

    // ---- 沿用固件状态的判定：三个条件各缺一个都不沿用 ----
    Check(UsbcPhyReuseFirmware(USBC_PHY_MODE_USBDP2, USBC_PHY_FLIP_NORMAL, 1u) == 1u, "reuse: all three match");
    Check(UsbcPhyReuseFirmware(USBC_PHY_MODE_USBDP2, USBC_PHY_FLIP_NORMAL, 0u) == 0u, "no reuse: lcpll unlocked");
    Check(UsbcPhyReuseFirmware(USBC_PHY_MODE_USBDP2, USBC_PHY_FLIP_FLIP, 1u) == 0u, "no reuse: flip");
    Check(UsbcPhyReuseFirmware(USBC_PHY_MODE_DP4, USBC_PHY_FLIP_NORMAL, 1u) == 0u, "no reuse: dp4");
    Check(UsbcPhyReuseFirmware(USBC_PHY_MODE_NONE, USBC_PHY_FLIP_UNKNOWN, 0u) == 0u, "no reuse: nothing read");

    // ---- 反插时的 VO0 GRF：AUX 两个极性位都反相 ----
    memset(&decoded, 0, sizeof(decoded));
    mask = 0;
    raw[USBC_PHY_RAW_VO0_GRF] = 0x00000300u;
    UsbcPhyDecode((1u << USBC_PHY_RAW_VO0_GRF), raw, &decoded, &mask);
    Check(decoded.VoAuxInverted == 3u && decoded.VoLaneSelect == 0u && mask == USBC_PHY_DECODE_VO0,
          "vo0 0x300: aux out and in inverted, lane select 0");
  }

  // ---- 端口控制器接口到 FUSB302 的映射：角色控制 --------------------------------------------------------------
  // ROLE_CONTROL 的编码：bit1:0 CC1、bit3:2 CC2、bit5:4 Rp 值、bit6 DRP。每根 CC 的四个取值、Rp 的四个取值
  // （含未定义的 3）各输入一遍。
  Section("DPA-TC-CONN-MAP role control");
  {
    static const unsigned int roles[] = { USBC_TCPC_CC_RA, USBC_TCPC_CC_RP, USBC_TCPC_CC_RD, USBC_TCPC_CC_OPEN };
    unsigned int cc1;
    unsigned int cc2;
    int mismatches = 0;

    Check(UsbcTcpcHostCur(0) == 0x04u && UsbcTcpcHostCur(1) == 0x08u && UsbcTcpcHostCur(2) == 0x0Cu,
          "host_cur: default 0x04, 1.5A 0x08, 3.0A 0x0C");
    Check(UsbcTcpcHostCur(3) == 0x04u, "host_cur: undefined rp value 3 falls back to default");
    Check(UsbcTcpcRdMdac(0) == 38u && UsbcTcpcRaMdac(0) == 4u, "thresholds default: rd 38, ra 4");
    Check(UsbcTcpcRdMdac(1) == 38u && UsbcTcpcRaMdac(1) == 9u, "thresholds 1.5A: rd 38, ra 9");
    Check(UsbcTcpcRdMdac(2) == 61u && UsbcTcpcRaMdac(2) == 18u, "thresholds 3.0A: rd 61, ra 18");
    Check(UsbcTcpcRdMdac(3) == 38u && UsbcTcpcRaMdac(3) == 4u, "thresholds undefined rp value 3: default");

    // 0x4A：DRP、两根 CC 起始为 Rd，是系统找对端时写的典型值；0x05：两根 Rp；0x0A：两根 Rd；0x0F：两根开路。
    Check(UsbcTcpcToggleMode(0x4Au) == USBC_FUSB_CONTROL2_MODE_DRP, "toggle: drp bit -> drp");
    Check(UsbcTcpcToggleMode(0x45u) == USBC_FUSB_CONTROL2_MODE_DRP, "toggle: drp bit with rp start -> drp");
    Check(UsbcTcpcToggleMode(0x05u) == USBC_FUSB_CONTROL2_MODE_DFP, "toggle: rp/rp -> dfp");
    Check(UsbcTcpcToggleMode(0x25u) == USBC_FUSB_CONTROL2_MODE_DFP, "toggle: rp/rp at 3.0A -> dfp");
    Check(UsbcTcpcToggleMode(0x0Au) == USBC_FUSB_CONTROL2_MODE_UFP, "toggle: rd/rd -> ufp");
    Check(UsbcTcpcToggleMode(0x0Fu) == 0u, "toggle: open/open -> none");
    Check(UsbcTcpcToggleMode(0x00u) == 0u, "toggle: ra/ra -> none");
    Check(UsbcTcpcToggleMode(0x0Du) == 0u, "toggle: rp/open -> none");
    Check(UsbcTcpcToggleMode(0x09u) == 0u, "toggle: rp/rd -> none");

    // 不轮询时每根 CC 按取值固定：十六种组合逐一核对上下拉位，比较器与 VCONN 不接。
    for (cc1 = 0; cc1 < 4u; cc1++) {
      for (cc2 = 0; cc2 < 4u; cc2++) {
        unsigned int want = 0;
        if (roles[cc1] == USBC_TCPC_CC_RP) { want |= 0x40u; }
        if (roles[cc1] == USBC_TCPC_CC_RD) { want |= 0x01u; }
        if (roles[cc2] == USBC_TCPC_CC_RP) { want |= 0x80u; }
        if (roles[cc2] == USBC_TCPC_CC_RD) { want |= 0x02u; }
        if (UsbcTcpcIdleSwitches0(roles[cc1] | (roles[cc2] << 2)) != want) {
          mismatches++;
        }
      }
    }
    Check(mismatches == 0, "idle switches0: all 16 cc1/cc2 combinations (%d mismatches)", mismatches);

    Check(UsbcTcpcAttachedSwitches0(1, USBC_CC_CC1, 0) == 0x44u, "attached source cc1: pu1 + meas1 = 0x44");
    Check(UsbcTcpcAttachedSwitches0(1, USBC_CC_CC2, 0) == 0x88u, "attached source cc2: pu2 + meas2 = 0x88");
    Check(UsbcTcpcAttachedSwitches0(1, USBC_CC_CC1, 1) == 0x64u, "attached source cc1 with vconn: vconn on cc2 = 0x64");
    Check(UsbcTcpcAttachedSwitches0(1, USBC_CC_CC2, 1) == 0x98u, "attached source cc2 with vconn: vconn on cc1 = 0x98");
    Check(UsbcTcpcAttachedSwitches0(0, USBC_CC_CC1, 0) == 0x07u, "attached sink cc1: pd1 + pd2 + meas1 = 0x07");
    Check(UsbcTcpcAttachedSwitches0(0, USBC_CC_CC2, 0) == 0x0Bu, "attached sink cc2: pd1 + pd2 + meas2 = 0x0B");
    Check(UsbcTcpcAttachedSwitches0(1, USBC_CC_NONE, 1) == 0u, "attached without an active cc: nothing connected");
    Check(UsbcTcpcSinkSwitches0(USBC_CC_CC1) == 0x07u && UsbcTcpcSinkSwitches0(USBC_CC_CC2) == 0x0Bu,
          "sink measure: 0x07 on cc1, 0x0B on cc2");
    // 开发板实测：本端出 Rp 接上期间 SWITCHES0 读回 0x44（CC1）或 0x88（CC2），与供电端测一根 CC 的取值相同。
    Check(UsbcCcSourceSwitches0(USBC_CC_CC1) == UsbcTcpcAttachedSwitches0(1, USBC_CC_CC1, 0),
          "source measure and attached source use the same switches0 on cc1");
    // 有对端期间测量一根 CC 时保留 VCONN 位：开发板实测 0x64（CC1 出 Rp、测量 CC1、VCONN 在 CC2）。
    Check(UsbcTcpcMeasureSourceSwitches0(USBC_CC_CC1, 0x64u) == 0x64u,
          "measure source cc1 with vconn on cc2 keeps 0x64 (got 0x%02X)",
          (unsigned int)UsbcTcpcMeasureSourceSwitches0(USBC_CC_CC1, 0x64u));
    Check(UsbcTcpcMeasureSourceSwitches0(USBC_CC_CC2, 0x98u) == 0x98u,
          "measure source cc2 with vconn on cc1 keeps 0x98");
    Check(UsbcTcpcMeasureSourceSwitches0(USBC_CC_CC1, 0x44u) == 0x44u,
          "measure source cc1 without vconn stays 0x44");
    Check(UsbcTcpcMeasureSourceSwitches0(USBC_CC_CC1, 0x00u) == 0x44u,
          "no vconn bit to keep: the measure value is the plain source value");
  }

  // ---- 端口控制器接口到 FUSB302 的映射：收发通道、屏蔽与状态 --------------------------------------------------
  Section("DPA-TC-CONN-MAP switches, masks and status");
  {
    USBC_TCPC_MASKS masks;

    // MESSAGE_HEADER_INFO：bit0 电源角色、bit2:1 PD 版本、bit3 数据角色。
    Check(UsbcTcpcSwitches1(0x00u, 0, 0, USBC_CC_NONE) == 0x00u, "switches1: sink, ufp, rev 1, rx off, no peer");
    Check(UsbcTcpcSwitches1(0x0Bu, USBC_TCPC_RXDET_SOP, 1, USBC_CC_CC1) == 0xB5u,
          "switches1: source, dfp, rev 2, auto gcrc, tx on cc1 = 0xB5");
    Check(UsbcTcpcSwitches1(0x0Bu, USBC_TCPC_RXDET_SOP, 1, USBC_CC_CC2) == 0xB6u,
          "switches1: same on cc2 = 0xB6");
    Check(UsbcTcpcSwitches1(0x02u, USBC_TCPC_RXDET_SOP, 1, USBC_CC_CC1) == 0x25u,
          "switches1: sink, ufp, rev 2, auto gcrc, tx on cc1 = 0x25");
    Check(UsbcTcpcSwitches1(0x0Bu, USBC_TCPC_RXDET_SOP, 0, USBC_CC_CC1) == 0xB4u,
          "switches1: no peer -> bmc transmitter on neither cc");
    Check(UsbcTcpcSwitches1(0x0Bu, USBC_TCPC_RXDET_HARD_RESET, 1, USBC_CC_CC1) == 0xB1u,
          "switches1: hard reset detect alone does not set auto gcrc");
    Check(UsbcTcpcControl1(0x00u) == 0x00u && UsbcTcpcControl1(0x02u) == 0x01u && UsbcTcpcControl1(0x04u) == 0x02u &&
          UsbcTcpcControl1(0x07u) == 0x03u, "control1: sop' -> ensop1, sop'' -> ensop2");
    Check(UsbcTcpcControl3(0) == 0x00u && UsbcTcpcControl3(1) == 0x03u && UsbcTcpcControl3(2) == 0x05u &&
          UsbcTcpcControl3(3) == 0x07u, "control3: retries 0..3 -> 0x00, 0x03, 0x05, 0x07");

    // RECEIVE_DETECT 的四组典型输入：全 0 是统一关闭实现；0x01/0x21 打开 SOP，保留发送缓存并 flush 发送 FIFO；
    // 0x20 仅开硬复位检测，发送缓存保留，但已发出的 SOP 等不到 GoodCRC。
    {
      USBC_TCPC_RX_EFFECT e00 = UsbcTcpcReceiveDetectEffect(0x00u, 1u, 1u);
      USBC_TCPC_RX_EFFECT e01 = UsbcTcpcReceiveDetectEffect(0x01u, 1u, 1u);
      USBC_TCPC_RX_EFFECT e20 = UsbcTcpcReceiveDetectEffect(0x20u, 1u, 1u);
      USBC_TCPC_RX_EFFECT e21 = UsbcTcpcReceiveDetectEffect(0x21u, 1u, 1u);

      Check(e00.DeliveryOff == 1u && e00.TxFlush == 1u && e00.TxValid == 0u && e00.TxPending == 0u,
            "receive-detect 0x00: shared delivery-off, tx state and both fifos cleared");
      Check(e01.DeliveryOff == 0u && e01.TxFlush == 1u && e01.TxValid == 1u && e01.TxPending == 1u,
            "receive-detect 0x01: sop open, tx buffer and pending result kept");
      Check(e20.DeliveryOff == 0u && e20.TxFlush == 0u && e20.TxValid == 1u && e20.TxPending == 0u,
            "receive-detect 0x20: hard-reset detect only, tx buffer kept but pending sop dropped");
      Check(e21.DeliveryOff == 0u && e21.TxFlush == 1u && e21.TxValid == 1u && e21.TxPending == 1u,
            "receive-detect 0x21: sop plus hard-reset detect, tx state kept");
      Check((UsbcTcpcSwitches1(0x0Bu, 0x00u, 1, USBC_CC_CC1) & USBC_FUSB_SWITCHES1_AUTO_GCRC) == 0u &&
            (UsbcTcpcSwitches1(0x0Bu, 0x01u, 1, USBC_CC_CC1) & USBC_FUSB_SWITCHES1_AUTO_GCRC) != 0u &&
            (UsbcTcpcSwitches1(0x0Bu, 0x20u, 1, USBC_CC_CC1) & USBC_FUSB_SWITCHES1_AUTO_GCRC) == 0u &&
            (UsbcTcpcSwitches1(0x0Bu, 0x21u, 1, USBC_CC_CC1) & USBC_FUSB_SWITCHES1_AUTO_GCRC) != 0u,
            "receive-detect 0x00/0x01/0x20/0x21: auto-gcrc follows the sop bit only");
    }

    masks = UsbcTcpcMasks(1, 0, 0, 0, 0, 0);
    Check(masks.Mask == 0xFFu && masks.MaskA == 0x3Fu && masks.MaskB == 0xFFu,
          "masks while toggling: only togdone and ocp_temp open (0xFF, 0x3F, 0xFF)");
    masks = UsbcTcpcMasks(0, 1, 1, 0, 0, 0);
    Check(masks.Mask == 0xDFu && masks.MaskA == 0x7Fu && masks.MaskB == 0xFFu,
          "masks attached as source: comp_chng open (0xDF, 0x7F, 0xFF)");
    masks = UsbcTcpcMasks(0, 1, 0, 0, 1, 0);
    Check(masks.Mask == 0x7Eu && masks.MaskA == 0x7Fu && masks.MaskB == 0xFFu,
          "masks attached as sink with vbus detect: bc_lvl and vbusok open (0x7E)");
    masks = UsbcTcpcMasks(0, 1, 1, USBC_TCPC_RXDET_SOP, 1, 0);
    Check(masks.Mask == 0x5Du && masks.MaskA == 0x62u && masks.MaskB == 0xFEu,
          "masks attached as source with pd rx and vbus detect (0x5D, 0x62, 0xFE)");
    masks = UsbcTcpcMasks(1, 1, 1, 0, 0, 0);
    Check(masks.Mask == 0xFFu, "masks: toggling wins over attached (comp_chng stays masked)");
    masks = UsbcTcpcMasks(0, 0, 0, 0, 0, 0);
    Check(masks.Mask == 0xFFu && masks.MaskA == 0x7Fu && masks.MaskB == 0xFFu, "masks idle: only ocp_temp open");
    masks = UsbcTcpcMasks(0, 1, 1, 0, 0, 1);
    Check(masks.Mask == 0x9Fu, "masks with a pending role recheck: activity open (0x%02X, want 0x9F)",
          (unsigned int)masks.Mask);

    Check(UsbcTcpcSourceCcState(1, 0) == USBC_TCPC_STATE_OPEN, "source cc state: comp at rd threshold -> open");
    Check(UsbcTcpcSourceCcState(1, 1) == USBC_TCPC_STATE_OPEN, "source cc state: open regardless of the ra compare");
    Check(UsbcTcpcSourceCcState(0, 1) == USBC_TCPC_STATE_SRC_RD, "source cc state: below rd, above ra -> rd");
    Check(UsbcTcpcSourceCcState(0, 0) == USBC_TCPC_STATE_SRC_RA, "source cc state: below both -> ra");

    Check(UsbcTcpcCcStatus(2, 0, 0, 0) == 0x02u, "cc_status: rd on cc1, presenting rp = 0x02");
    Check(UsbcTcpcCcStatus(0, 2, 0, 0) == 0x08u, "cc_status: rd on cc2 = 0x08");
    Check(UsbcTcpcCcStatus(2, 1, 0, 0) == 0x06u, "cc_status: rd on cc1, ra on cc2 = 0x06");
    Check(UsbcTcpcCcStatus(3, 0, 1, 0) == 0x13u, "cc_status: sink, 3.0A on cc1 = 0x13");
    Check(UsbcTcpcCcStatus(0, 0, 0, 1) == 0x20u, "cc_status: looking for connection = 0x20");
    Check(UsbcTcpcCcStatusAttached(0x02u) == 1u && UsbcTcpcCcStatusAttached(0x08u) == 1u, "attached: rd on either cc");
    Check(UsbcTcpcCcStatusAttached(0x05u) == 1u, "attached: ra on both cc (audio accessory)");
    Check(UsbcTcpcCcStatusAttached(0x01u) == 0u, "not attached: ra on one cc only (powered cable, no sink)");
    Check(UsbcTcpcCcStatusAttached(0x00u) == 0u && UsbcTcpcCcStatusAttached(0x20u) == 0u, "not attached: open, looking");
    Check(UsbcTcpcCcStatusAttached(0x11u) == 1u && UsbcTcpcCcStatusAttached(0x1Cu) == 1u, "attached as sink: any rp level");
    Check(UsbcTcpcCcStatusAttached(0x10u) == 0u, "not attached as sink: both open");

    // STATUS0 的 bit7 是 VBUSOK。开发板实测：出 Rp 接着安卓平板、未开 5V 时 STATUS0 读回 0x01（VBUSOK 为 0）。
    Check(UsbcTcpcPowerStatus(0x01u, 0, 0, 0, 0) == 0x00u, "power status: board reading 0x01 -> nothing set");
    Check(UsbcTcpcPowerStatus(0x80u, 1, 1, 0, 0) == 0x1Cu, "power status: sourcing, vbus present, detect on = 0x1C");
    Check(UsbcTcpcPowerStatus(0x80u, 1, 0, 1, 0) == 0x0Du, "power status: sinking, vbus present, detect on = 0x0D");
    Check(UsbcTcpcPowerStatus(0x00u, 0, 1, 0, 1) == 0x12u, "power status: sourcing with vconn, vbus not yet up = 0x12");
    Check(UsbcVbusMaySource(0x01u) == 1u, "5v may be switched on: board reading 0x01 (vbusok 0)");
    Check(UsbcVbusMaySource(0x80u) == 0u && UsbcVbusMaySource(0xA3u) == 0u, "5v refused while vbusok is 1");

    // POWER_CONTROL 的放电位：bit6（关闭电压监测）与 bit5（关闭电压报警）是缺省取值，不警告；bit2、bit3、bit4
    // 本板没有，各警告一次并写出位名。0x73 为开发板实测的系统请求。
    Check(UsbcTcpcPowerControlUnsupported(0x73u) == 0x10u, "power-control 0x73: only bit4 unsupported (0x%02X)",
          (unsigned int)UsbcTcpcPowerControlUnsupported(0x73u));
    Check(UsbcTcpcPowerControlUnsupported(0x40u) == 0u, "power-control 0x40 (voltage monitor off) is not a warning");
    Check(UsbcTcpcPowerControlUnsupported(0x50u) == 0x10u, "power-control 0x50: bit4 unsupported");
    Check(UsbcTcpcPowerControlUnsupported(0x04u) == 0x04u &&
          UsbcTcpcPowerControlUnsupported(0x08u) == 0x08u &&
          UsbcTcpcPowerControlUnsupported(0x10u) == 0x10u,
          "power-control bits 2, 3 and 4 each reported");
    Check(strcmp(UsbcTcpcPowerControlBitName(0x04u), "force discharge") == 0 &&
          strcmp(UsbcTcpcPowerControlBitName(0x08u), "bleed discharge") == 0 &&
          strcmp(UsbcTcpcPowerControlBitName(0x10u), "auto discharge disconnect") == 0 &&
          UsbcTcpcPowerControlBitName(0x20u)[0] == 0,
          "power-control bit names: force / bleed / auto discharge disconnect");
  }

  // ---- PD 的发送与接收 ------------------------------------------------------------------------------------------
  Section("DPA-TC-CONN-MAP pd transmit and receive");
  {
    // Source_Capabilities：消息头 0x11A1（1 个数据对象、供电端、DFP、PD 2.0、消息类型 1），数据对象是能力表里的
    // 供电 PDO 0x0401912C（5 V、3 A）。
    static const unsigned char sourceCaps[6] = { 0xA1, 0x11, 0x2C, 0x91, 0x01, 0x04 };
    // GoodCRC：消息头 0x0041（没有数据对象、消息类型 1）。Accept：消息类型 3。
    static const unsigned char goodCrc[2] = { 0x41, 0x00 };
    static const unsigned char accept[2] = { 0x43, 0x00 };
    // 扩展消息的消息头 bit15 为 1：类型字段同为 1 时不是 GoodCRC。
    static const unsigned char extended[2] = { 0x41, 0x80 };
    unsigned char fifo[USBC_TCPC_TX_FIFO_MAX + 4];
    unsigned char big[30];
    unsigned int count;
    unsigned int type;
    int rejected = 0;

    Check(UsbcPdHeaderObjects(sourceCaps) == 1u && UsbcPdHeaderObjects(goodCrc) == 0u, "header: object count");
    Check(UsbcTcpcTxLength(6, sourceCaps) == 6u, "tx length: byte count 6 matches one data object");
    Check(UsbcTcpcTxLength(2, goodCrc) == 2u, "tx length: control message is 2 bytes");
    Check(UsbcTcpcTxLength(7, sourceCaps) == 0u && UsbcTcpcTxLength(2, sourceCaps) == 0u && UsbcTcpcTxLength(0, goodCrc) == 0u,
          "tx length: a byte count that disagrees with the header is rejected");

    memset(fifo, 0xEE, sizeof(fifo));
    count = UsbcTcpcBuildTxFifo(USBC_TCPC_TX_SOP, sourceCaps, 6, fifo);
    Check(count == 15u, "sop with one object: %u fifo bytes (want 15)", count);
    Check(fifo[0] == 0x12 && fifo[1] == 0x12 && fifo[2] == 0x12 && fifo[3] == 0x13, "sop start: sync1 sync1 sync1 sync2");
    Check(fifo[4] == 0x86, "packsym with length 6 = 0x86 (got 0x%02X)", fifo[4]);
    Check(memcmp(&fifo[5], sourceCaps, 6) == 0, "message bytes follow in wire order");
    Check(fifo[11] == 0xFF && fifo[12] == 0x14 && fifo[13] == 0xFE && fifo[14] == 0xA1, "tail: jamcrc eop txoff txon");
    Check(fifo[15] == 0xEE, "nothing written past the sequence");

    count = UsbcTcpcBuildTxFifo(USBC_TCPC_TX_SOP_PRIME, accept, 2, fifo);
    Check(count == 11u && fifo[0] == 0x12 && fifo[1] == 0x12 && fifo[2] == 0x1B && fifo[3] == 0x1B && fifo[4] == 0x82,
          "sop' start: sync1 sync1 sync3 sync3, packsym 0x82");
    count = UsbcTcpcBuildTxFifo(USBC_TCPC_TX_SOP_DPRIME, accept, 2, fifo);
    Check(count == 11u && fifo[0] == 0x12 && fifo[1] == 0x1B && fifo[2] == 0x12 && fifo[3] == 0x1B,
          "sop'' start: sync1 sync3 sync1 sync3");
    count = UsbcTcpcBuildTxFifo(USBC_TCPC_TX_CABLE_RESET, NULL, 0, fifo);
    Check(count == 6u && fifo[0] == 0x15 && fifo[1] == 0x12 && fifo[2] == 0x15 && fifo[3] == 0x1B &&
          fifo[4] == 0xFE && fifo[5] == 0xA1, "cable reset: rst1 sync1 rst1 sync3 txoff txon, no body");

    // 最长的消息：7 个数据对象，30 字节。
    memset(big, 0x5A, sizeof(big));
    big[0] = 0x61; big[1] = 0x70;
    count = UsbcTcpcBuildTxFifo(USBC_TCPC_TX_SOP, big, 30, fifo);
    Check(count == USBC_TCPC_TX_FIFO_MAX && fifo[4] == 0x9E, "longest message: %u fifo bytes (want 39), packsym 0x9E", count);
    Check(UsbcTcpcBuildTxFifo(USBC_TCPC_TX_SOP, big, 31, fifo) == 0u && UsbcTcpcBuildTxFifo(USBC_TCPC_TX_SOP, big, 1, fifo) == 0u,
          "a message longer than 30 or shorter than 2 bytes is rejected");
    // TRANSMIT 的消息类型 0～7 各输入一遍：硬复位、两种调试序列与 BIST 不经 FIFO 发送。
    for (type = 0; type < 8u; type++) {
      if (UsbcTcpcBuildTxFifo(type, accept, 2, fifo) == 0u) {
        rejected++;
      }
    }
    Check(rejected == 4, "transmit types 0..7: %d not sent through the fifo (want 4: debug x2, hard reset, bist)", rejected);

    // 接收 FIFO 首字节的 bit7:5，八个取值各输入一遍。
    Check(UsbcTcpcRxFrameType(0xE0u) == USBC_TCPC_RX_SOP, "rx token 111 -> sop");
    Check(UsbcTcpcRxFrameType(0xC0u) == USBC_TCPC_RX_SOP_PRIME, "rx token 110 -> sop'");
    Check(UsbcTcpcRxFrameType(0xA0u) == USBC_TCPC_RX_SOP_DPRIME, "rx token 101 -> sop''");
    Check(UsbcTcpcRxFrameType(0x80u) == USBC_TCPC_RX_SOP_DBG_PRIME, "rx token 100 -> sop'_debug");
    Check(UsbcTcpcRxFrameType(0x60u) == USBC_TCPC_RX_SOP_DBG_DPRIME, "rx token 011 -> sop''_debug");
    Check(UsbcTcpcRxFrameType(0x40u) == USBC_TCPC_RX_INVALID && UsbcTcpcRxFrameType(0x20u) == USBC_TCPC_RX_INVALID &&
          UsbcTcpcRxFrameType(0x00u) == USBC_TCPC_RX_INVALID, "rx tokens 010, 001, 000 are not a packet start");
    Check(UsbcTcpcRxFrameType(0xFFu) == USBC_TCPC_RX_SOP, "the low five bits of the token do not matter");

    Check(UsbcTcpcRxRemaining(goodCrc) == 4u && UsbcTcpcRxRemaining(sourceCaps) == 8u && UsbcTcpcRxRemaining(big) == 32u,
          "bytes after the header: objects plus 4 crc bytes (4, 8, 32)");
    Check(UsbcTcpcRxByteCount(goodCrc) == 3u && UsbcTcpcRxByteCount(sourceCaps) == 7u && UsbcTcpcRxByteCount(big) == 31u,
          "receive byte count: frame type + header + objects (3, 7, 31)");
    Check(UsbcPdIsGoodCrc(goodCrc) == 1, "goodcrc recognised");
    Check(UsbcPdIsGoodCrc(accept) == 0, "accept is not goodcrc");
    Check(UsbcPdIsGoodCrc(sourceCaps) == 0, "a data message of type 1 (source capabilities) is not goodcrc");
    Check(UsbcPdIsGoodCrc(extended) == 0, "an extended message of type 1 is not goodcrc");
  }

  // ---- 发送结果按起始序列计数 ------------------------------------------------------------------------------------
  // TRANSMIT 的 TransmitSOPMessage 是 3 位的枚举：SOP、SOP'、SOP''、两种调试序列、硬复位、线缆复位、BIST 载波模式。
  // 两种调试序列、BIST 与越界的 8 都不能发送；其余五类各计成功与失败。丢弃只计总数（实现在 usbc/alert.c）。
  Section("DPA-TC-CONN-MAP tx results");
  {
    static const uint32_t wantClass[8] = {
      USBC_TCPC_TX_CLASS_SOP, USBC_TCPC_TX_CLASS_SOP_PRIME, USBC_TCPC_TX_CLASS_SOP_DPRIME,
      USBC_TCPC_TX_CLASS_INVALID, USBC_TCPC_TX_CLASS_INVALID, USBC_TCPC_TX_CLASS_HARD_RESET,
      USBC_TCPC_TX_CLASS_CABLE_RESET, USBC_TCPC_TX_CLASS_INVALID,
    };
    uint32_t success[USBC_TCPC_TX_CLASS_COUNT];
    uint32_t failed[USBC_TCPC_TX_CLASS_COUNT];
    uint32_t logged[USBC_TCPC_TX_CLASS_COUNT];
    uint32_t type;
    uint32_t cls;
    int bad = 0;

    for (type = 0; type < 8u; type++) {
      if (UsbcTcpcTxClass(type) != wantClass[type]) {
        bad++;
      }
    }
    Check(bad == 0, "transmit types 0..7 map to 5 classes, 3 invalid (%d mismatches)", bad);
    Check(UsbcTcpcTxClass(8u) == USBC_TCPC_TX_CLASS_INVALID,
          "transmit type 8 (outside the 3-bit field) is invalid");

    memset(success, 0, sizeof(success));
    memset(failed, 0, sizeof(failed));
    for (cls = 0; cls < USBC_TCPC_TX_CLASS_COUNT; cls++) {
      Check(UsbcTcpcTxCount(success, failed, cls, USBC_TCPC_TX_RESULT_SUCCESS) == 1 &&
            success[cls] == 1u && failed[cls] == 0u,
            "class %u: one success counted (success %u, failed %u)", cls, success[cls], failed[cls]);
      Check(UsbcTcpcTxCount(success, failed, cls, USBC_TCPC_TX_RESULT_FAILED) == 1 &&
            success[cls] == 1u && failed[cls] == 1u,
            "class %u: one failure counted (success %u, failed %u)", cls, success[cls], failed[cls]);
      Check(UsbcTcpcTxCount(success, failed, cls, USBC_TCPC_TX_RESULT_DISCARDED) == 0 &&
            success[cls] == 1u && failed[cls] == 1u,
            "class %u: a discard changes neither success nor failure", cls);
    }
    Check(UsbcTcpcTxCount(success, failed, USBC_TCPC_TX_CLASS_COUNT, USBC_TCPC_TX_RESULT_SUCCESS) == 0,
          "an invalid class is not counted");
    Check(strcmp(UsbcTcpcTxClassName(USBC_TCPC_TX_CLASS_SOP), "sop") == 0 &&
          strcmp(UsbcTcpcTxClassName(USBC_TCPC_TX_CLASS_SOP_PRIME), "sop-prime") == 0 &&
          strcmp(UsbcTcpcTxClassName(USBC_TCPC_TX_CLASS_SOP_DPRIME), "sop-double-prime") == 0 &&
          strcmp(UsbcTcpcTxClassName(USBC_TCPC_TX_CLASS_HARD_RESET), "hard-reset") == 0 &&
          strcmp(UsbcTcpcTxClassName(USBC_TCPC_TX_CLASS_CABLE_RESET), "cable-reset") == 0,
          "class names used by the failure log line");

    memset(logged, 0, sizeof(logged));
    Check(UsbcTcpcMarkOnce(&logged[USBC_TCPC_TX_CLASS_SOP_PRIME], 1u) == 1,
          "first failure of (sop-prime, message 1) is logged");
    Check(UsbcTcpcMarkOnce(&logged[USBC_TCPC_TX_CLASS_SOP_PRIME], 1u) == 0,
          "second failure of the same pair is only counted");
    Check(UsbcTcpcMarkOnce(&logged[USBC_TCPC_TX_CLASS_SOP_PRIME], 3u) == 1,
          "a different message type is logged again");
    Check(UsbcTcpcMarkOnce(&logged[USBC_TCPC_TX_CLASS_SOP], 1u) == 1,
          "the same message type on another start sequence is logged again");
    Check(UsbcTcpcMarkOnce(&logged[USBC_TCPC_TX_CLASS_SOP], 31u) == 1 && UsbcTcpcMarkOnce(&logged[USBC_TCPC_TX_CLASS_SOP], 31u) == 0,
          "message type 31 fits the bitmap and is logged once");
  }

  // ---- 中断位到告警事项 ----------------------------------------------------------------------------------------
  Section("DPA-TC-CONN-ALERT interrupt bits");
  {
    unsigned int bit;
    unsigned int seen = 0;

    Check(UsbcTcpcAlertsFromInterrupts(0, 0, 0) == 0u, "no bits -> nothing to do");
    Check(UsbcTcpcAlertsFromInterrupts(0x40u, 0, 0) == USBC_ALERT_TOGDONE, "interrupta bit6 -> togdone");
    Check(UsbcTcpcAlertsFromInterrupts(0x01u, 0, 0) == USBC_ALERT_HARD_RESET, "interrupta bit0 -> hard reset received");
    Check(UsbcTcpcAlertsFromInterrupts(0x04u, 0, 0) == (USBC_ALERT_TX_SUCCESS | USBC_ALERT_RX_FIFO),
          "interrupta bit2 -> tx success, and read the fifo for the goodcrc");
    Check(UsbcTcpcAlertsFromInterrupts(0x08u, 0, 0) == USBC_ALERT_HARD_SENT, "interrupta bit3 -> hard reset sent");
    Check(UsbcTcpcAlertsFromInterrupts(0x10u, 0, 0) == USBC_ALERT_TX_FAILED, "interrupta bit4 -> retries exhausted");
    Check(UsbcTcpcAlertsFromInterrupts(0x80u, 0, 0) == USBC_ALERT_FAULT, "interrupta bit7 -> fault");
    Check(UsbcTcpcAlertsFromInterrupts(0, 0x01u, 0) == USBC_ALERT_RX_FIFO, "interruptb bit0 -> read the fifo");
    Check(UsbcTcpcAlertsFromInterrupts(0, 0, 0x20u) == USBC_ALERT_COMP_CHNG, "interrupt bit5 -> comparator change");
    Check(UsbcTcpcAlertsFromInterrupts(0, 0, 0x01u) == USBC_ALERT_BC_LVL, "interrupt bit0 -> bc_lvl change");
    Check(UsbcTcpcAlertsFromInterrupts(0, 0, 0x80u) == USBC_ALERT_VBUSOK, "interrupt bit7 -> vbusok change");
    Check(UsbcTcpcAlertsFromInterrupts(0, 0, 0x02u) == USBC_ALERT_TX_DISCARDED, "interrupt bit1 -> collision");
    // 本驱动不处理的位不产生事项：INTERRUPTA 的 bit1、bit5，INTERRUPT 的 bit2、bit3、bit4、bit6。
    Check(UsbcTcpcAlertsFromInterrupts(0x22u, 0xFEu, 0x5Cu) == 0u, "bits the driver does not handle produce nothing");
    // 开发板实测：接上时读到 INTERRUPTA 0x40、INTERRUPT 0x01（TOGDONE 与 BC_LVL 同时置位）。
    Check(UsbcTcpcAlertsFromInterrupts(0x40u, 0x00u, 0x01u) == (USBC_ALERT_TOGDONE | USBC_ALERT_BC_LVL),
          "board reading interrupta 0x40 interrupt 0x01 -> togdone and bc_lvl");
    for (bit = 0; bit < 8u; bit++) {
      seen |= UsbcTcpcAlertsFromInterrupts(1u << bit, 0, 0) | UsbcTcpcAlertsFromInterrupts(0, 1u << bit, 0) |
              UsbcTcpcAlertsFromInterrupts(0, 0, 1u << bit);
    }
    Check(seen == 0x07FFu, "every alert item is reachable from some interrupt bit (0x%04X, want 0x07FF)", seen);

    // ---- 有对端期间比较器变化的判定：COMP 为 0 时什么也不写 ------------------------------------------------
    // 开发板实测：有对端、本端出 Rp、INTERRUPT = 0x20、STATUS0 = 0x93（COMP 为 0）。COMP 为 1 的那次是真实拔出
    // （STATUS0 = 0xB3）。受电端这一支只读 STATUS0；ACTIVITY 为 1（收发 PD）时也不复核。
    Check(UsbcTcpcCcChangeAction(1u, USBC_ALERT_COMP_CHNG, 0x93u) == USBC_CC_CHANGE_NONE,
          "COMP 0 (board 0x93): no register is written and the cc status stays 0x06");
    Check(UsbcTcpcCcChangeAction(1u, USBC_ALERT_COMP_CHNG, 0xB3u) == USBC_CC_CHANGE_DETACH,
          "COMP 1 (board 0xB3): the active cc is recorded open");
    Check(UsbcTcpcCcChangeAction(1u, 0u, 0x93u) == USBC_CC_CHANGE_NONE,
          "no COMP_CHNG bit: nothing to do");
    Check(UsbcTcpcCcChangeAction(0u, USBC_ALERT_BC_LVL, 0x01u) == USBC_CC_CHANGE_RECHECK,
          "sink with BC_LVL change: recheck the level");
    Check(UsbcTcpcCcChangeAction(0u, USBC_ALERT_BC_LVL, 0x41u) == USBC_CC_CHANGE_NONE,
          "sink while ACTIVITY is set: no recheck");
    Check(UsbcTcpcCcChangeAction(0u, 0u, 0x01u) == USBC_CC_CHANGE_NONE,
          "sink with no BC_LVL bit: nothing to do");

    // ---- 已打开与已屏蔽的位 --------------------------------------------------------------------------------
    // MASK 取开发板实测的 0x5D（有对端出 Rp、PD 接收与 VBUS 检测都打开）。INTERRUPT 的 0x7F 里已打开的是
    // COMP_CHNG 与 COLLISION；0x5C 的四位都屏蔽了。驱动不处理的位只有已打开时才算一次未处理。
    {
      USBC_TCPC_MASKS open = UsbcTcpcMasks(0, 1, 1, USBC_TCPC_RXDET_SOP, 1, 0);
      USBC_TCPC_MASKS all = { 0xFFu, 0xFFu, 0xFFu };
      USBC_TCPC_MASKS none = { 0x00u, 0x00u, 0x00u };

      Check(open.Mask == 0x5Du, "board masks: MASK = 0x%02X (want 0x5D)", (unsigned int)open.Mask);
      Check(UsbcTcpcOpenBits(0x7Fu, open.Mask) == 0x22u, "INTERRUPT 0x7F with MASK 0x5D: open bits 0x%02X (want 0x22)",
            (unsigned int)UsbcTcpcOpenBits(0x7Fu, open.Mask));
      Check(UsbcTcpcOpenBits(0x5Cu, open.Mask) == 0u, "INTERRUPT 0x5C is fully masked: no open bit");
      Check(UsbcTcpcUnhandledOpenBits(0x20u, 0x00u, &open) == 0u,
            "board COMP_CHNG is handled: unhandled does not increase");
      Check(UsbcTcpcUnhandledOpenBits(0x00u, 0x5Cu, &open) == 0u,
            "masked bits set only: unhandled does not increase");
      Check(UsbcTcpcUnhandledOpenBits(0x22u, 0x5Cu, &all) == 0u, "everything masked: unhandled is 0");
      Check(UsbcTcpcUnhandledOpenBits(0x00u, 0x04u, &none) == 0x04u,
            "a synthetic fully-open mask: ALERT (INTERRUPT bit2) is counted as unhandled");
    }
  }

  // ---- 一次拔出只计一次、回到空闲轮询的寄存器计划 ----------------------------------------------------------
  // 输入取开发板实测序列：供电端接上时 CC_STATUS 0x09（CC1 为 Ra、CC2 为 Rd），拔出先变 0x01（Rd 消失），
  // 随后系统写 ROLE_CONTROL 0x6A 回到 DRP，CC_STATUS 变 0x20（Looking4Connection）。前一步 RECEIVE_DETECT
  // 取实测 0x21；Counted 取驱动在第一步之后的状态。
  Section("DPA-TC-CONN-MAP detach count");
  {
    Check(UsbcTcpcCcStatusAttached(0x09u) == 1u && UsbcTcpcCcStatusAttached(0x01u) == 0u &&
          UsbcTcpcCcStatusAttached(0x20u) == 0u,
          "board cc values: 0x09 attached, 0x01 open, 0x20 looking");
    Check(UsbcTcpcDetachActions(0x09u, 0x01u, 1u, 1u, 0x21u, 0u) ==
          (USBC_DETACH_GONE | USBC_DETACH_PD_OFF | USBC_DETACH_COUNT),
          "0x09 -> 0x01: peer gone, pd off, count once (got 0x%X)",
          UsbcTcpcDetachActions(0x09u, 0x01u, 1u, 1u, 0x21u, 0u));
    Check(UsbcTcpcDetachActions(0x01u, 0x20u, 1u, 0u, 0u, 1u) == USBC_DETACH_ALT,
          "0x01 -> 0x20 after the count: alt cleanup only, no second count (got 0x%X)",
          UsbcTcpcDetachActions(0x01u, 0x20u, 1u, 0u, 0u, 1u));
    Check(UsbcTcpcDetachActions(0x09u, 0x20u, 1u, 0u, 0u, 0u) == (USBC_DETACH_ALT | USBC_DETACH_COUNT),
          "if the open-cc interrupt was missed, the restart still counts the same detach once");
    Check(UsbcTcpcDetachActions(0x09u, 0x01u, 1u, 1u, 0x21u, 1u) == (USBC_DETACH_GONE | USBC_DETACH_PD_OFF),
          "counted suppresses a repeated count but not pd cleanup");
  }

  // 固定角色切换时 ACTIVITY=1：开发板实测的已接值 0x09（CC1 Ra、CC2 Rd）不得被合成开路替换。
  // 这里以固定受电（PresentRp=0）为输入；活动期间的测量输入即使是开路也必须被忽略。活动停止后，
  // 真实的开路测量才把 CC_STATUS 变成开路并计一次拔出。
  Section("DPA-TC-CONN-MAP role refresh activity");
  {
    uint32_t pending = 0;
    uint8_t busy = UsbcTcpcRefreshCcStatus(0x09u, USBC_CC_CC2, 0u, 0u, 1u, USBC_TCPC_STATE_OPEN, &pending);
    uint8_t openAfter;
    uint8_t attachedAfter;

    Check(busy == 0x19u && pending == 1u,
          "0x09 + fixed sink role while activity=1 -> 0x%02X pending %u (want 0x19, 1)",
          (unsigned int)busy, pending);
    Check(UsbcTcpcCcStatusAttached(busy) == 1u && UsbcTcpcDetachActions(0x09u, busy, 1u, 1u, 0x21u, 0u) == 0u,
          "activity busy: no synthetic open, no detach count, no cc-open report");
    openAfter = UsbcTcpcRefreshCcStatus(busy, USBC_CC_CC2, 0u, 0u, 0u, USBC_TCPC_STATE_OPEN, &pending);
    Check(openAfter == 0x10u && pending == 0u,
          "activity over and the active cc is really open -> 0x%02X pending %u (want 0x10, 0)",
          (unsigned int)openAfter, pending);
    Check(UsbcTcpcDetachActions(busy, openAfter, 1u, 1u, 0x21u, 0u) == (USBC_DETACH_GONE | USBC_DETACH_COUNT),
          "only the measured open after activity counts the detach (got 0x%X)",
          UsbcTcpcDetachActions(busy, openAfter, 1u, 1u, 0x21u, 0u));
    attachedAfter = UsbcTcpcRefreshCcStatus(busy, USBC_CC_CC2, 0u, 0u, 0u, 1u, &pending);
    Check(attachedAfter == 0x14u && UsbcTcpcDetachActions(busy, attachedAfter, 1u, 1u, 0x21u, 0u) == 0u,
          "activity over and the peer is still present -> corrected sink cc 0x%02X, no detach",
          (unsigned int)attachedAfter);
  }

  // ROLE_CONTROL 0x6A 与 VBUS 检测打开都是开发板拔出后实测输入。计划逐项等于开机空闲：CONTROL2 先停轮询，
  // SWITCHES1/MEASURE/CONTROL3 回复位值，MASK/MASKA/MASKB 为 0x7F/0x3F/0xFF，最后 CONTROL2 0x03 开始 DRP。
  Section("DPA-TC-CONN-MAP idle writes");
  {
    USBC_FUSB_WRITE writes[USBC_TCPC_IDLE_WRITES_MAX];
    uint32_t count = UsbcTcpcIdleWrites(0x6Au, 1u, writes);
    uint32_t i;
    int orderOk = 1;

    Check(count == 9u, "idle plan for board role-control 0x6A: %u writes (want 9)", count);
    if (count == 9u) {
      static const uint8_t wantReg[9] = { 0x08u, 0x02u, 0x03u, 0x04u, 0x09u, 0x0Au, 0x0Eu, 0x0Fu, 0x08u };
      static const uint8_t wantValue[9] = { 0x02u, 0x00u, 0x00u, 0x31u, 0x06u, 0x7Fu, 0x3Fu, 0xFFu, 0x03u };

      for (i = 0; i < 9u; i++) {
        if (writes[i].Reg != wantReg[i] || writes[i].Value != wantValue[i]) {
          orderOk = 0;
        }
      }
      Check(orderOk == 1, "idle plan item by item: control2 02, switches0 00, switches1 00, measure 31, control3 06, masks 7f/3f/ff, control2 03");
      Check(UsbcTcpcWriteStartsToggle(&writes[8]) == 1 && UsbcTcpcWriteStartsToggle(&writes[0]) == 0,
            "only the last control2 write starts toggling");
    }
  }

  // 开始轮询前读清中断时，只留下与这一次连接无关的 VBUSOK 与 OCP_TEMP；TOGDONE、CC 与 PD 位丢弃。
  Section("DPA-TC-CONN-MAP held interrupts");
  {
    uint32_t heldA = 0xFFu;
    uint32_t held = 0xFFu;

    UsbcTcpcSplitHeldInterrupts(0xC1u, 0x01u, 0xA3u, &heldA, &held);
    Check(heldA == 0x80u && held == 0x80u,
          "held interrupts: ocp_temp and vbusok survive, togdone/hardreset/gcrc/cc bits dropped (0x%02X, 0x%02X)",
          heldA, held);
    UsbcTcpcSplitHeldInterrupts(0, 0, 0, &heldA, &held);
    Check(heldA == 0u && held == 0u, "held interrupts: all-zero input leaves nothing");
  }

  // DP 许可的两类真实输入：配置完成后为 1，接口表的上电/设速率/设摆幅放行；拔出或退出 DP 后在 PhyLock 内
  // 清成 0，同一窗口里的调用拒绝。锁内复核的接线在 phy_usbdp.c，主机侧核对纯函数本身。
  Section("DPA-TC-CONN-IF dp permission");
  {
    Check(UsbcPhyDpCallAllowed(1u) == 1, "dp configured: phy interface calls are allowed");
    Check(UsbcPhyDpCallAllowed(0u) == 0, "after detach: phy interface calls are refused inside phylock");
  }

  // ---- 组合 PHY：通道映射、VO0 GRF 的取值与 DP 参数 ------------------------------------------------------------
  Section("DPA-TC-PHY-ORIEN layout");
  {
    USBC_PHY_LAYOUT layout;
    unsigned int rate;
    unsigned int swing;
    unsigned int pre;
    int valid = 0;
    int nonzero = 0;

    memset(&layout, 0, sizeof(layout));
    Check(UsbcPhyLayout(USBC_PHY_MODE_USBDP2, USBC_PHY_FLIP_NORMAL, &layout) == 1 && layout.LaneMux == 0xCu &&
          layout.DpLanes == 2u && layout.AuxInvert == 0u, "usbdp2 normal: phy lanes 2,3 carry dp, aux not inverted");
    Check(layout.DpLaneSel[0] == 2u && layout.DpLaneSel[1] == 3u && layout.DpLaneSel[2] == 1u && layout.DpLaneSel[3] == 0u,
          "normal: dp lanes 0..3 on phy lanes 2,3,1,0");
    Check(UsbcPhyDpEnableBits(&layout, 2) == 0xCu, "usbdp2 normal: dp tx enable 0xC");
    // 固件按正插的引脚分配 D 初始化：DP 通道 0、1 在 PHY 通道 2、3，VO0 GRF 的通道选择为 0x40。
    Check(UsbcPhyVoGrfValue(&layout, 0) == 0x0FFF0440u, "vo0 grf usbdp2 normal, hpd low: 0x%08X (want 0x0FFF0440)",
          UsbcPhyVoGrfValue(&layout, 0));
    Check(UsbcPhyVoGrfValue(&layout, 1) == 0x0FFF0C40u, "vo0 grf usbdp2 normal, hpd high: 0x0FFF0C40");

    Check(UsbcPhyLayout(USBC_PHY_MODE_USBDP2, USBC_PHY_FLIP_FLIP, &layout) == 1 && layout.LaneMux == 0x3u &&
          layout.DpLanes == 2u && layout.AuxInvert == 1u, "usbdp2 flip: phy lanes 0,1 carry dp, aux inverted");
    Check(layout.DpLaneSel[0] == 0u && layout.DpLaneSel[1] == 1u && layout.DpLaneSel[2] == 3u && layout.DpLaneSel[3] == 2u,
          "flip: dp lanes 0..3 on phy lanes 0,1,3,2");
    Check(UsbcPhyDpEnableBits(&layout, 2) == 0x3u, "usbdp2 flip: dp tx enable 0x3");
    Check(UsbcPhyVoGrfValue(&layout, 1) == 0x0FFF0F04u, "vo0 grf usbdp2 flip, hpd high: 0x%08X (want 0x0FFF0F04)",
          UsbcPhyVoGrfValue(&layout, 1));

    Check(UsbcPhyLayout(USBC_PHY_MODE_DP4, USBC_PHY_FLIP_NORMAL, &layout) == 1 && layout.LaneMux == 0xFu &&
          layout.DpLanes == 4u, "dp4 normal: all four phy lanes carry dp");
    Check(UsbcPhyDpEnableBits(&layout, 4) == 0xFu && UsbcPhyDpEnableBits(&layout, 1) == 0x4u, "dp4 normal: enable bits");
    // 正插 4 通道：PHY 通道 0～3 承载 DP 通道 3、2、0、1，通道选择为 0b01_00_10_11 = 0x4B。
    Check((UsbcPhyVoGrfValue(&layout, 0) & 0xFFu) == 0x4Bu, "vo0 grf dp4 normal lane select 0x%02X (want 0x4B)",
          UsbcPhyVoGrfValue(&layout, 0) & 0xFFu);
    Check(UsbcPhyLayout(USBC_PHY_MODE_DP4, USBC_PHY_FLIP_FLIP, &layout) == 1, "dp4 flip accepted");
    // 反插 4 通道：PHY 通道 0～3 承载 DP 通道 0、1、3、2，通道选择为 0b10_11_01_00 = 0xB4。
    Check((UsbcPhyVoGrfValue(&layout, 0) & 0xFFu) == 0xB4u, "vo0 grf dp4 flip lane select 0x%02X (want 0xB4)",
          UsbcPhyVoGrfValue(&layout, 0) & 0xFFu);
    // 映射与只读探测的解码互为逆运算：通道用途解回同一个模式与方向。
    Check(UsbcPhyModeFromLaneMux(0xCu) == USBC_PHY_MODE_USBDP2 && UsbcPhyDirectionFromLaneMux(0xCu) == USBC_PHY_FLIP_NORMAL &&
          UsbcPhyModeFromLaneMux(0x3u) == USBC_PHY_MODE_USBDP2 && UsbcPhyDirectionFromLaneMux(0x3u) == USBC_PHY_FLIP_FLIP &&
          UsbcPhyModeFromLaneMux(0xFu) == USBC_PHY_MODE_DP4, "lane mux written by the layout decodes back to the same mode");

    memset(&layout, 0x11, sizeof(layout));
    Check(UsbcPhyLayout(USBC_PHY_MODE_NONE, USBC_PHY_FLIP_NORMAL, &layout) == 0 && layout.Mode == 0x11111111u,
          "mode none rejected, layout untouched");
    Check(UsbcPhyLayout(USBC_PHY_MODE_USBDP2, USBC_PHY_FLIP_UNKNOWN, &layout) == 0, "unknown direction rejected");
    Check(UsbcPhyModeHasUsb(USBC_PHY_MODE_USBDP2) == 1u && UsbcPhyModeHasUsb(USBC_PHY_MODE_DP4) == 0u &&
          UsbcPhyModeHasUsb(USBC_PHY_MODE_NONE) == 0u, "only usbdp2 has usb lanes");
    Check(UsbcPhyVoGrfHpdValue(1) == 0x0C000C00u && UsbcPhyVoGrfHpdValue(0) == 0x0C000400u,
          "hpd-only write: high 3, low 1, mask bits 11:10");

    // 引脚分配：系统的枚举 0（无效）与 DFP_D 的 A～F（1～6）、UFP_D 的 A～E（7～11）各输入一遍。
    Check(UsbcPhyModeFromPinAssignment(USBC_PIN_ASSIGNMENT_C) == USBC_PHY_MODE_DP4 &&
          UsbcPhyModeFromPinAssignment(USBC_PIN_ASSIGNMENT_E) == USBC_PHY_MODE_DP4, "pin assignment C and E -> dp4");
    Check(UsbcPhyModeFromPinAssignment(USBC_PIN_ASSIGNMENT_D) == USBC_PHY_MODE_USBDP2, "pin assignment D -> usbdp2");
    Check(UsbcPhyModeFromPinAssignment(0) == USBC_PHY_MODE_NONE && UsbcPhyModeFromPinAssignment(1) == USBC_PHY_MODE_NONE &&
          UsbcPhyModeFromPinAssignment(2) == USBC_PHY_MODE_NONE && UsbcPhyModeFromPinAssignment(6) == USBC_PHY_MODE_NONE,
          "invalid, A, B and F are not supported");
    for (rate = 7; rate <= 11u; rate++) {
      if (UsbcPhyModeFromPinAssignment(rate) != USBC_PHY_MODE_NONE) {
        valid++;
      }
    }
    Check(valid == 0, "ufp_d pin assignments 7..11 are not supported");

    Check(UsbcPhyRateIndex(1620) == 0u && UsbcPhyRateIndex(2700) == 1u && UsbcPhyRateIndex(5400) == 2u &&
          UsbcPhyRateIndex(8100) == 3u, "link rates 1620, 2700, 5400, 8100 -> 0..3");
    Check(UsbcPhyRateIndex(0) == USBC_PHY_RATE_INVALID && UsbcPhyRateIndex(6750) == USBC_PHY_RATE_INVALID,
          "other link rates rejected");
    Check(UsbcPhyLanesValid(1, 2) == 1 && UsbcPhyLanesValid(2, 2) == 1 && UsbcPhyLanesValid(4, 4) == 1, "lane counts 1, 2, 4");
    Check(UsbcPhyLanesValid(4, 2) == 0 && UsbcPhyLanesValid(3, 4) == 0 && UsbcPhyLanesValid(0, 4) == 0,
          "4 lanes on a 2-lane mapping, 3 lanes and 0 lanes rejected");

    // 摆幅与预加重各 0～3：两者之和不大于 3 的十种组合合格，四档速率都有非零的驱动参数；其余六种取不到。
    valid = 0;
    for (rate = 0; rate < 4u; rate++) {
      for (swing = 0; swing < 4u; swing++) {
        for (pre = 0; pre < 4u; pre++) {
          const USBC_PHY_DRIVE *drive = UsbcPhyDrive(rate, swing, pre);
          if ((drive != NULL) != (swing + pre <= 3u)) {
            valid = -1000;
          }
          if (drive != NULL) {
            valid++;
            if (drive->Reg[0] != 0 && drive->Reg[1] != 0 && drive->Reg[2] != 0 && drive->Reg[3] != 0) {
              nonzero++;
            }
          }
        }
      }
    }
    Check(valid == 40 && nonzero == 40, "drive table: %d valid entries, %d fully populated (want 40, 40)", valid, nonzero);
    Check(UsbcPhyDrive(4, 0, 0) == NULL && UsbcPhyDrive(0, 4, 0) == NULL && UsbcPhyDrive(0, 2, 2) == NULL,
          "rate 4, swing 4 and swing 2 + pre-emphasis 2 have no drive entry");
    Check(UsbcPhyDrive(0, 0, 0)->Reg[0] == 0x20 && UsbcPhyDrive(0, 0, 0)->Reg[3] == 0xE5, "rbr swing 0 pre 0: 0x20 .. 0xE5");
    Check(UsbcPhyDrive(1, 2, 0)->Reg[2] == 0x43 && UsbcPhyDrive(1, 2, 0)->Reg[3] == 0x67,
          "hbr swing 2 pre 0 uses the type-c table (0x43, 0x67)");
    Check(UsbcPhyDrive(2, 0, 0)->Reg[0] == 0x21 && UsbcPhyDrive(3, 1, 1)->Reg[1] == 0x18, "hbr2 and hbr3 have their own tables");
    Check(UsbcPhyTxClockInvert(0, 1) == 1u && UsbcPhyTxClockInvert(1, 1) == 1u, "tx clock inverted on dp lanes at rbr and hbr");
    Check(UsbcPhyTxClockInvert(2, 1) == 0u && UsbcPhyTxClockInvert(3, 1) == 0u && UsbcPhyTxClockInvert(0, 0) == 0u,
          "not inverted at hbr2, hbr3, or on a usb lane");
  }

  // ---- 设方向的跳过判定：对端在、方向相同、已按这个方向设成功，三者都成立才跳过 --------------------------------
  // 输入 (Attached, Recorded, Want, Applied)：Recorded 是记下的方向，Want 是这一次要设的方向，Applied 是组合 PHY
  // 上一次按记下的方向初始化的结果。方向记下了而 PHY 失败（Applied 为 0）时必须重设：系统在设方向与开 5V 两处
  // 都会调用，第二次是失败后的重试机会。
  Section("DPA-TC-CONN-ALT orientation retry");
  {
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_NORMAL, USBC_ORIENTATION_NORMAL, 1) == 1,
          "attached, normal recorded and wanted, phy applied: skip");
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_NORMAL, USBC_ORIENTATION_NORMAL, 0) == 0,
          "attached, normal recorded and wanted, phy not applied: set the phy again");
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_FLIP, USBC_ORIENTATION_NORMAL, 1) == 0,
          "attached, flip recorded, normal wanted: set the phy again");
    Check(UsbcAltOrientationMaySkip(0, USBC_ORIENTATION_NONE, USBC_ORIENTATION_NORMAL, 0) == 0,
          "no peer, no orientation recorded: set the phy");
    // 开发板实测（CC2 上判到对端时 orientation=flip，CC1 上判到时 orientation=normal）。两个方向各按
    // Applied 为 1 与 0 输入一遍：前者是第二次调用（开 5V 之前）跳过，后者是失败后重设。
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_FLIP, USBC_ORIENTATION_FLIP, 1) == 1,
          "board cc2 -> orientation=flip, phy applied: skip");
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_FLIP, USBC_ORIENTATION_FLIP, 0) == 0,
          "board cc2 -> orientation=flip, phy not applied: set the phy again");
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_NORMAL, USBC_ORIENTATION_NORMAL, 1) == 1,
          "board cc1 -> orientation=normal, phy applied: skip");
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_NORMAL, USBC_ORIENTATION_NORMAL, 0) == 0,
          "board cc1 -> orientation=normal, phy not applied: set the phy again");
    // 对端还在、方向已记下、PHY 结果未知的其余两种组合都不跳过：NONE 记下时与任何要设的方向都不同。
    Check(UsbcAltOrientationMaySkip(1, USBC_ORIENTATION_NONE, USBC_ORIENTATION_FLIP, 1) == 0,
          "attached but no orientation recorded: set the phy");
    Check(UsbcAltOrientationMaySkip(0, USBC_ORIENTATION_FLIP, USBC_ORIENTATION_FLIP, 1) == 0,
          "no peer but a flip still recorded: set the phy");
  }

  // ---- 日志环：同一原因只写一行，之后只计数 --------------------------------------------------------------------
  Section("DPA-TC-CONN-DEV log repeat");
  {
    static const char failA[] = "W spb: open failed (status 0xC0000010, i2c id 0x0000000000000001)";
    static const char failB[] = "W spb: open failed (status 0xC0000001, i2c id 0x0000000000000001)";
    static const char other[] = "E ioctl: unsupported code 0x00222008 (input 0, output 0)";
    USBC_LOG_LINE lines[4];
    USBC_LOG_HEAD head;
    int added = 0;
    int step;

    memset(lines, 0, sizeof(lines));
    memset(&head, 0, sizeof(head));
    // 同一条失败写 5 次，第 3 次之前夹一条别的行：失败行仍只有一行，Repeat = 4，夹进来的行不打断计数。
    for (step = 0; step < 5; step++) {
      if (UsbcLogAppend(lines, 4, &head, (unsigned int)step, failA) == USBC_LOG_APPENDED) {
        added++;
      }
      if (step == 2) {
        UsbcLogAppend(lines, 4, &head, (unsigned int)step, other);
      }
    }
    Check(added == 1, "5 failures add %d line (want 1)", added);
    Check(head.Count == 2u, "ring count %u (want 2)", (unsigned int)head.Count);
    Check(head.Seq == 2u, "seq %u (want 2)", (unsigned int)head.Seq);
    Check(lines[0].Repeat == 4u, "repeat of the failure line %u (want 4)", (unsigned int)lines[0].Repeat);

    // 失败码不同是另一个原因，另占一行。
    UsbcLogAppend(lines, 4, &head, 6, failB);
    Check(head.Count == 3u, "another status adds a line (count %u, want 3)", (unsigned int)head.Count);
    Check(lines[2].Repeat == 0u, "the new line starts at repeat 0");
  }

  // ---- 轨迹环：不去重、回绕覆盖最旧的一项、读出有序 -------------------------------------------------------------
  // 环固定 256 项。写 300 项（毫秒与序号都递增）之后保留最新的 256 项：最旧一项的序号是 45，四项被覆盖。
  Section("DPA-TC-CONN-DIAG trace ring");
  {
    USBC_TRACE_ENTRY entries[USBC_TRACE_RING_ENTRIES];
    USBC_TRACE_HEAD head;
    uint32_t step;
    uint32_t oldest;
    uint32_t slot;
    uint32_t monotonic = 1;
    uint32_t kinds = 1;

    memset(entries, 0, sizeof(entries));
    memset(&head, 0, sizeof(head));
    for (step = 0; step < 300u; step++) {
      UsbcTraceAppend(entries, USBC_TRACE_RING_ENTRIES, &head, step, (step % 8u) + 1u, step, step + 1u, step + 2u, 0);
    }
    Check(head.Count == USBC_TRACE_RING_ENTRIES, "after 300 writes the ring holds %u items (want 256)",
          (unsigned int)head.Count);
    Check(head.Seq == 300u, "the newest sequence is %u (want 300)", (unsigned int)head.Seq);
    Check(head.Dropped == 44u, "overwritten items: %u (want 44)", (unsigned int)head.Dropped);

    oldest = (head.Next + USBC_TRACE_RING_ENTRIES - head.Count) % USBC_TRACE_RING_ENTRIES;
    Check(entries[oldest].Seq == 45u, "the oldest retained item has sequence %u (want 45)",
          (unsigned int)entries[oldest].Seq);
    Check(entries[oldest].Ms == 44u, "its time is %u ms (want 44)", (unsigned int)entries[oldest].Ms);
    Check(entries[oldest].Kind == 5u, "its kind is %u (want 5: written at step 44)",
          (unsigned int)entries[oldest].Kind);
    for (slot = 0; slot < head.Count; slot++) {
      USBC_TRACE_ENTRY *entry = &entries[(oldest + slot) % USBC_TRACE_RING_ENTRIES];
      USBC_TRACE_ENTRY *next = &entries[(oldest + slot + 1) % USBC_TRACE_RING_ENTRIES];

      if (slot + 1 < head.Count) {
        if (entry->Seq + 1u != next->Seq || entry->Ms > next->Ms) {
          monotonic = 0;
        }
      }
      if (entry->Kind < 1u || entry->Kind > 8u) {
        kinds = 0;
      }
    }
    Check(monotonic == 1, "read out oldest to newest: sequence is continuous and time does not decrease");
    Check(kinds == 1, "every item has a kind from 1 to 8");
  }

  // ---- 接入结论：判定、用时与 PD 合约 -----------------------------------------------------------------------------
  // 输入取自开发板实测：一次接入在 205408 ms 判到对端（cc2、反插），
  // 205571 ms 设好方向（163 ms），206005 ms 进入 DP 交替模式（597 ms），206037 ms 配置完成（629 ms），
  // 206358 ms 系统通知输出打开（950 ms）；翻转后的第二次接入在 690539 ms 判到（cc1、正插），
  // 690735 ms 设好方向（196 ms）。同一次接入的消息头：0x1042（Request）、
  // 0x1561（Source_Capabilities）、0x0763（Accept）、0x0966（PS_RDY）；数据对象没有记进轨迹，用设想值。
  Section("DPA-TC-CONN-CONCL");
  {
    USBC_CONNECT_INPUT input;
    const uint32_t source[] = { 0x0001912Cu };   // 设想值：固定电压档 5000 mV、3000 mA
    uint32_t voltage = 0;
    uint32_t current = 0;
    uint8_t request[2] = { 0x42, 0x10 };         // 开发板实测：数据消息 2（Request），1 个数据对象
    uint8_t sourceCap[2] = { 0x61, 0x15 };       // 开发板实测：数据消息 1（Source_Capabilities），1 个
    uint8_t accept[2] = { 0x63, 0x07 };          // 开发板实测：控制消息 3（Accept），没有数据对象
    uint8_t psReady[2] = { 0x66, 0x09 };         // 开发板实测：控制消息 6（PS_RDY），没有数据对象

    Check(UsbcConnectElapsedMs(205408u, 206358u) == 950u, "board attach to display out %u ms (want 950)",
          (unsigned int)UsbcConnectElapsedMs(205408u, 206358u));
    Check(UsbcConnectElapsedMs(690539u, 690735u) == 196u, "board attach to orientation, flipped, %u ms (want 196)",
          (unsigned int)UsbcConnectElapsedMs(690539u, 690735u));
    Check(USBC_CONNECT_DEADLINE_MS <= 3000u, "deadline %u ms is within the 3000 ms product target",
          (unsigned int)USBC_CONNECT_DEADLINE_MS);

    memset(&input, 0, sizeof(input));
    input.DpEntered = 1;
    input.DpConfigured = 1;
    Check(UsbcConnectOutcome(&input) == USBC_CONNECT_READY, "configured dp is ready (got %u)",
          (unsigned int)UsbcConnectOutcome(&input));
    Check(UsbcConnectStep(&input) == USBC_CONNECT_STEP_NONE, "a ready conclusion has no step (got %u)",
          (unsigned int)UsbcConnectStep(&input));

    // 期限到了、对端没有进入 DP 交替模式（U 盘一类的设备）。
    input.DpEntered = 0;
    input.DpConfigured = 0;
    Check(UsbcConnectOutcome(&input) == USBC_CONNECT_NOT_READY, "no dp alt mode is not ready (got %u)",
          (unsigned int)UsbcConnectOutcome(&input));
    Check(UsbcConnectStep(&input) == USBC_CONNECT_STEP_DP_ENTER, "no dp alt mode stops at dp enter (got %u)",
          (unsigned int)UsbcConnectStep(&input));

    // 结论之前拔下。
    input.Detached = 1;
    Check(UsbcConnectStep(&input) == USBC_CONNECT_STEP_DETACHED, "detach before the conclusion (got %u)",
          (unsigned int)UsbcConnectStep(&input));
    input.Detached = 0;

    // 进了 DP 交替模式但没有配置。
    input.DpEntered = 1;
    Check(UsbcConnectOutcome(&input) == USBC_CONNECT_NOT_READY, "entered but not configured is not ready (got %u)",
          (unsigned int)UsbcConnectOutcome(&input));
    Check(UsbcConnectStep(&input) == USBC_CONNECT_STEP_DP_CONFIGURE, "entered but not configured stops at configure (got %u)",
          (unsigned int)UsbcConnectStep(&input));

    // 设方向失败优先于 DP 的状态。
    input.OrientationFailed = 1;
    Check(UsbcConnectOutcome(&input) == USBC_CONNECT_NOT_READY, "a failed orientation is not ready (got %u)",
          (unsigned int)UsbcConnectOutcome(&input));
    Check(UsbcConnectStep(&input) == USBC_CONNECT_STEP_ORIENTATION, "a failed orientation stops at orientation (got %u)",
          (unsigned int)UsbcConnectStep(&input));

    // 时间戳先后颠倒（回绕）按 0。
    Check(UsbcConnectElapsedMs(700000u, 699000u) == 0u, "a reversed timestamp pair gives 0 ms");

    // 消息头：类型与数据对象个数按线上低字节在前。
    Check(UsbcPdMessageType(request) == 2u, "board request header is message %u (want 2)",
          (unsigned int)UsbcPdMessageType(request));
    Check(UsbcPdHeaderObjects(request) == 1u, "board request has %u object (want 1)",
          (unsigned int)UsbcPdHeaderObjects(request));
    Check(UsbcPdMessageType(sourceCap) == 1u, "board source-cap header is message %u (want 1)",
          (unsigned int)UsbcPdMessageType(sourceCap));
    Check(UsbcPdMessageType(accept) == 3u, "board accept header is message %u (want 3)",
          (unsigned int)UsbcPdMessageType(accept));
    Check(UsbcPdHeaderObjects(accept) == 0u, "board accept has %u objects (want 0)",
          (unsigned int)UsbcPdHeaderObjects(accept));
    Check(UsbcPdMessageType(psReady) == 6u, "board ps-rdy header is message %u (want 6)",
          (unsigned int)UsbcPdMessageType(psReady));

    // 合约：请求选了第 1 档（5 V、3 A）。请求数据对象 0x1004B000 = 序号 1、执行电流 3000 mA。
    Check(UsbcPdContract(source, 1, 0x1004B000u, &voltage, &current) == 1u, "fixed 5 V request is decoded");
    Check(voltage == 5000u && current == 3000u, "contract %u mV %u mA (want 5000 mV 3000 mA)", voltage, current);
    Check(UsbcPdRequestPosition(0x1004B000u) == 1u, "request selects object %u (want 1)",
          (unsigned int)UsbcPdRequestPosition(0x1004B000u));
    Check(UsbcPdRequestCurrentMa(0x1004B000u) == 3000u, "request current %u mA (want 3000)",
          (unsigned int)UsbcPdRequestCurrentMa(0x1004B000u));

    // 序号越界、没有源能力、没有选档、非固定电压档：都不解出合约。
    Check(UsbcPdContract(source, 1, 0x2004B000u, &voltage, &current) == 0u, "object 2 of 1 is refused");
    Check(UsbcPdContract(source, 0, 0x1004B000u, &voltage, &current) == 0u, "no source capabilities is refused");
    Check(UsbcPdContract(source, 1, 0x0004B000u, &voltage, &current) == 0u, "object position 0 is refused");
    {
      const uint32_t battery[] = { 0x4001912Cu };   // 电池档（类型 1）
      const uint32_t variable[] = { 0x8001912Cu };  // 可变电压档（类型 2）
      const uint32_t apdo[] = { 0xC001912Cu };      // APDO（类型 3）

      Check(UsbcPdContract(battery, 1, 0x1004B000u, &voltage, &current) == 0u, "battery pdo is not a fixed voltage");
      Check(UsbcPdContract(variable, 1, 0x1004B000u, &voltage, &current) == 0u, "variable pdo is not a fixed voltage");
      Check(UsbcPdContract(apdo, 1, 0x1004B000u, &voltage, &current) == 0u, "apdo is not a fixed voltage");
    }
    Check(UsbcPdPdoFixed(0x0001912Cu, &voltage, &current) == 1u, "the fixed pdo decodes");
    Check(voltage == 5000u && current == 3000u, "fixed pdo %u mV %u mA (want 5000 mV 3000 mA)", voltage, current);
    Check(UsbcPdMessageType((const uint8_t *)"\x00\x00") == 0u, "reserved message type 0 stays 0");
  }

  printf("  -- %s: %d ok, %d FAIL\n", gSecName, gSecPass, gSecFail);
  if (gFail == 0) {
    printf("RESULT: PASS\n");
    return 0;
  }
  printf("RESULT: FAIL (%d)\n", gFail);
  return gFail;
}
