// dispout_ddcci.c：显示器 DDC/CI 的传输——把本口 DDC 的两根线临时切成 GPIO，以位操作完成一笔写或读，
// 再切回 HDMI 功能，并把本口 I2CM 记为要重新初始化。
// 文档：DSP-MON-DDCCI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 外部规则、引脚与寄存器见 docs/display/monitors/ddc-ci/platform.md，切换序列、位操作时序与错误码见同目录
// design.md。纯函数（地址与长度核对、位序列、应答判读）在 dispout_ddcci.h，主机单测见 test/hosttest_ddcci.c。
//
// IRQL：PASSIVE（KeStallExecutionProcessor、KeDelayExecutionThread 与互斥锁）。一次事务从切引脚到切回、
// 复位 I2CM 全程持本口的 DdcLock[Port]，与读 EDID、读写 SCDC、探测 HDCP 串行；锁序同 dispout_ddc.c：
// 持 Disp->Lock 时可以拿 DdcLock，持 DdcLock 时不许拿 Disp->Lock。
// 第一个口在 FirstPortModeset = 0 时不切换（那时 hdmi0 一个偏移都不访问）。切回之后不访问 hdmi 控制器：
// 只经 dispout.h 的 RkgDispDdcI2cmInvalidate（内联）清本口"已初始化"标记，下一次 DDC 事务过了时钟守卫再初始化 I2CM
// （本口时钟没开时访问 0xB0 以上的偏移会 SError，这里不访问任何控制器寄存器）。
// 任何返回路径都先切回复用号 5、清"已初始化"标记、再放锁：引脚停在 GPIO 时系统读 EDID 会失败。
#include "dispout.h"
#include "dispout_ddcci.h"

#define RKG_DISP_DDCCI_LOG              "disp.ddcci:"
#define RKG_DISP_DDCCI_IOC_PHYS         0xFD5F0000ull
#define RKG_DISP_DDCCI_IOC_LEN          0x10000u
#define RKG_DISP_DDCCI_GPIO3_PHYS       0xFEC40000ull
#define RKG_DISP_DDCCI_GPIO4_PHYS       0xFEC50000ull
#define RKG_DISP_DDCCI_GPIO_LEN         0x100u
#define RKG_DISP_DDCCI_SYS_GRF_PHYS     0xFD58C000ull
#define RKG_DISP_DDCCI_SYS_GRF_LEN      0x1000u
#define RKG_DISP_DDCCI_SOC_STATUS1_OFF  0x384u
#define RKG_DISP_DDCCI_GPIO_DR_OFF      0x00u
#define RKG_DISP_DDCCI_GPIO_DDR_OFF     0x08u
#define RKG_DISP_DDCCI_GPIO_EXT_OFF     0x70u
#define RKG_DISP_DDCCI_HALF_US          10u
#define RKG_DISP_DDCCI_POLL_US          10u
#define RKG_DISP_DDCCI_STRETCH_US       1000u
#define RKG_DISP_DDCCI_BYTE_TMO_MS      20u
#define RKG_DISP_DDCCI_BUDGET_MS        500u

// 一次事务的状态：三个窗口、两根线的位号、复用原值与切回值、起止时刻与失败分类。
typedef struct _RKG_DISP_DDCCI_IO {
  volatile ULONG *Ioc;         // IOC 窗口（复用寄存器）
  volatile ULONG *Gpio;        // 本口的 GPIO 控制器窗
  volatile ULONG *SysGrf;      // SYS_GRF 只读页（HPD）
  ULONG           Port;
  ULONG           SclBit;      // 本口 SCL 在 GPIO 控制器里的位号
  ULONG           SdaBit;      // 本口 SDA 在 GPIO 控制器里的位号
  ULONG           MuxOrigScl;  // 切换前 SCL 的 4 位功能号
  ULONG           MuxOrigSda;  // 切换前 SDA 的 4 位功能号
  ULONG           MuxBackScl;  // 切回后读回的 SCL 功能号
  ULONG           MuxBackSda;  // 切回后读回的 SDA 功能号
  ULONG64         Start;       // KeQueryInterruptTime（100 ns）
  ULONG           ByteStartMs; // 当前字节开始时的毫秒数（单字节 20 ms 超时用）
  ULONG           Result;      // RKG_DISP_DDCCI_RES_*
} RKG_DISP_DDCCI_IO, *PRKG_DISP_DDCCI_IO;

// 失败去重：同一（端口，结果）只写第一行，之后只计数。两个口各一组，只在写日志时访问，不参与寄存器访问与
// 返回码的判定。目标号、地址、长度的拒绝在取 DdcLock 之前写日志，计数可能少记或重复，允许这一竞态。
// 数组是驱动内的静态变量，不是设备状态：GPU 设备重启（禁用再启用适配器）不重新加载驱动时保留，同一失败在
// 重启前已在同一份系统日志里写过一行，重启后只计数可避免重复行；整机重启或重新加载驱动时归零。
static ULONG s_failSeen[RKG_DISP_PORT_COUNT];
static ULONG s_failCount[RKG_DISP_PORT_COUNT][RKG_DISP_DDCCI_RES_COUNT];

static PCSTR
RkgDispDdcciResultName (ULONG Result)
{
  switch (Result) {
    case RKG_DISP_DDCCI_RES_OK:
      return "ok";
    case RKG_DISP_DDCCI_RES_ADDR:
      return "address-nack";
    case RKG_DISP_DDCCI_RES_DATA:
      return "data-nack";
    case RKG_DISP_DDCCI_RES_TIMEOUT:
      return "timeout";
    case RKG_DISP_DDCCI_RES_BUDGET:
      return "budget";
    case RKG_DISP_DDCCI_RES_PARAM:
      return "parameter";
    case RKG_DISP_DDCCI_RES_PORT:
      return "port";
    case RKG_DISP_DDCCI_RES_MMAP:
      return "mmap";
    case RKG_DISP_DDCCI_RES_MUX:
      return "iomux";
    default:
      return "unknown";
  }
}

// 一行失败：对象（端口、DDI 地址参数原值、方向、长度）、字段（第几个字节）、取值（状态码、耗时、结果名）都写出来。
// 目标号越界时没有本口的计数格，直接写一行；其余同一（端口，结果）只写第一次，之后只计数。
static VOID
RkgDispDdcciLogFail (ULONG Port, ULONG Addr, ULONG Write, ULONG Len, ULONG Byte, ULONG ElapsedMs,
                     ULONG Result, NTSTATUS Status, PCSTR Reason)
{
  ULONG Bit;
  ULONG Count;

  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_DDCCI_LOG " port %u addr 0x%02x %s len %u failed at byte %u: %s (status 0x%08lx, "
           "%u ms, result %s)", Port, Addr, (Write != 0u) ? "write" : "read", Len, Byte, Reason, (ULONG)Status,
           ElapsedMs, RkgDispDdcciResultName(Result));
    return;
  }
  Bit = 1u << Result;
  Count = ++s_failCount[Port][Result];
  if ((s_failSeen[Port] & Bit) != 0u) {
    return;
  }
  s_failSeen[Port] |= Bit;
  GpuLog('E', RKG_DISP_DDCCI_LOG " port %u addr 0x%02x %s len %u failed at byte %u: %s (status 0x%08lx, "
         "%u ms, result %s, occurrence %u)", Port, Addr, (Write != 0u) ? "write" : "read", Len, Byte, Reason,
         (ULONG)Status, ElapsedMs, RkgDispDdcciResultName(Result), Count);
}

static ULONG
RkgDispDdcciElapsedMs (const RKG_DISP_DDCCI_IO *Io)
{
  return (ULONG)((KeQueryInterruptTime() - Io->Start) / 10000ull);
}

// 整笔事务 500 ms、当前字节 20 ms。超过时把分类写进 Io->Result，调用方按阶段换成返回码。
static BOOLEAN
RkgDispDdcciTimeOk (PRKG_DISP_DDCCI_IO Io)
{
  ULONG Now = RkgDispDdcciElapsedMs(Io);

  if (Now > RKG_DISP_DDCCI_BUDGET_MS) {
    Io->Result = RKG_DISP_DDCCI_RES_BUDGET;
    return FALSE;
  }
  if (Now - Io->ByteStartMs > RKG_DISP_DDCCI_BYTE_TMO_MS) {
    Io->Result = RKG_DISP_DDCCI_RES_TIMEOUT;
    return FALSE;
  }
  return TRUE;
}

// GPIO 的 V2 位写法：置 1 写 BIT(bit) | BIT(bit + 16)，清 0 写 BIT(bit + 16)；位号不小于 16 时改写 +0x4 的半个字。
static VOID
RkgDispDdcciGpioBitWrite (volatile ULONG *Reg, ULONG Bit, ULONG One)
{
  ULONG Half = (Bit >= 16u) ? 1u : 0u;
  ULONG B = Bit % 16u;
  ULONG Val = (One != 0u) ? ((1u << B) | (1u << (B + 16u))) : (1u << (B + 16u));

  WRITE_REGISTER_ULONG(Reg + Half, Val);
}

// 开漏模拟：输出低 = 数据写 0、方向置输出；放开 = 方向置输入，由外部上拉拉高。不把数据位写成 1 去驱动总线。
static VOID
RkgDispDdcciSetLine (PRKG_DISP_DDCCI_IO Io, ULONG Sda, ULONG Low)
{
  ULONG           Bit = (Sda != 0u) ? Io->SdaBit : Io->SclBit;
  volatile ULONG *Dr = Io->Gpio + (RKG_DISP_DDCCI_GPIO_DR_OFF / sizeof(ULONG));
  volatile ULONG *Ddr = Io->Gpio + (RKG_DISP_DDCCI_GPIO_DDR_OFF / sizeof(ULONG));

  if (Low != 0u) {
    RkgDispDdcciGpioBitWrite(Dr, Bit, 0u);
    RkgDispDdcciGpioBitWrite(Ddr, Bit, 1u);
  } else {
    RkgDispDdcciGpioBitWrite(Dr, Bit, 0u);
    RkgDispDdcciGpioBitWrite(Ddr, Bit, 0u);
  }
}

static ULONG
RkgDispDdcciReadLine (const RKG_DISP_DDCCI_IO *Io, ULONG Sda)
{
  ULONG Bit = (Sda != 0u) ? Io->SdaBit : Io->SclBit;

  return (READ_REGISTER_ULONG(Io->Gpio + (RKG_DISP_DDCCI_GPIO_EXT_OFF / sizeof(ULONG))) >> Bit) & 1u;
}

// 放开 SCL 后等它真的变高：从机可以拉低做时钟拉伸，累计超过 1 ms 判超时。
static BOOLEAN
RkgDispDdcciWaitSclHigh (PRKG_DISP_DDCCI_IO Io)
{
  ULONG Waited;

  for (Waited = 0; Waited < RKG_DISP_DDCCI_STRETCH_US; Waited += RKG_DISP_DDCCI_POLL_US) {
    if (!RkgDispDdcciTimeOk(Io)) {
      return FALSE;
    }
    if (RkgDispDdcciReadLine(Io, 0u) != 0u) {
      return TRUE;
    }
    KeStallExecutionProcessor(RKG_DISP_DDCCI_POLL_US);
  }
  Io->Result = RKG_DISP_DDCCI_RES_TIMEOUT;
  return FALSE;
}

// START：两根线先放开为高并等半周期；SDA 拉低；SCL 拉低。SDA 一直为低说明总线被占，判超时。
static BOOLEAN
RkgDispDdcciStart (PRKG_DISP_DDCCI_IO Io)
{
  Io->ByteStartMs = RkgDispDdcciElapsedMs(Io);
  RkgDispDdcciSetLine(Io, 0u, 0u);
  RkgDispDdcciSetLine(Io, 1u, 0u);
  if (!RkgDispDdcciWaitSclHigh(Io)) {
    return FALSE;
  }
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  if (RkgDispDdcciReadLine(Io, 1u) == 0u) {
    Io->Result = RKG_DISP_DDCCI_RES_TIMEOUT;
    return FALSE;
  }
  RkgDispDdcciSetLine(Io, 1u, 1u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  RkgDispDdcciSetLine(Io, 0u, 1u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  return TRUE;
}

// STOP：SCL 与 SDA 都拉低，放开 SCL 并等半周期，再放开 SDA。
static VOID
RkgDispDdcciStop (PRKG_DISP_DDCCI_IO Io)
{
  RkgDispDdcciSetLine(Io, 0u, 1u);
  RkgDispDdcciSetLine(Io, 1u, 1u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  RkgDispDdcciSetLine(Io, 0u, 0u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  RkgDispDdcciSetLine(Io, 1u, 0u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
}

// 总线清除：SDA 被从机拉住时发至多 9 个 SCL 脉冲，SDA 放开后发 STOP（RkgDispCalcDdcciBusClearStep）。
// 不经整笔事务的时间预算：收尾时预算可能已经用完，清除仍要做。每个脉冲低、高各半周期，SCL 被拉住时不等。
// 返回 TRUE = SDA 已放开（或本来就是高）；*Pulses 回发出的脉冲数。
static BOOLEAN
RkgDispDdcciBusClear (PRKG_DISP_DDCCI_IO Io, PULONG Pulses)
{
  ULONG N = 0;

  RkgDispDdcciSetLine(Io, 1u, 0u);
  RkgDispDdcciSetLine(Io, 0u, 0u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  for (;;) {
    uint32_t Step = RkgDispCalcDdcciBusClearStep(N, RkgDispDdcciReadLine(Io, 1u));

    if (Step == RKG_DISP_DDCCI_CLEAR_DONE) {
      break;
    }
    if (Step == RKG_DISP_DDCCI_CLEAR_STUCK) {
      *Pulses = N;
      return FALSE;
    }
    RkgDispDdcciSetLine(Io, 0u, 1u);
    KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
    RkgDispDdcciSetLine(Io, 0u, 0u);
    KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
    N++;
  }
  *Pulses = N;
  if (N != 0u) {
    RkgDispDdcciStop(Io);                    // SDA 放开了：补一个 STOP，让从机回到空闲
  }
  return TRUE;
}

// 送一个字节的 8 位（高位在前），第 9 个时钟放开 SDA 读应答。Bits 里 1 = 放开、0 = 拉低。
static BOOLEAN
RkgDispDdcciSendByte (PRKG_DISP_DDCCI_IO Io, const uint8_t *Bits, uint8_t *Ack)
{
  ULONG I;

  for (I = 0; I < 8u; I++) {
    if (!RkgDispDdcciTimeOk(Io)) {
      return FALSE;
    }
    RkgDispDdcciSetLine(Io, 1u, (Bits[I] != 0u) ? 0u : 1u);
    KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
    RkgDispDdcciSetLine(Io, 0u, 0u);
    if (!RkgDispDdcciWaitSclHigh(Io)) {
      return FALSE;
    }
    KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
    RkgDispDdcciSetLine(Io, 0u, 1u);
  }
  RkgDispDdcciSetLine(Io, 1u, 0u);
  RkgDispDdcciSetLine(Io, 0u, 0u);
  if (!RkgDispDdcciWaitSclHigh(Io)) {
    return FALSE;
  }
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  *Ack = (uint8_t)RkgDispDdcciReadLine(Io, 1u);
  RkgDispDdcciSetLine(Io, 0u, 1u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  return TRUE;
}

// 收一个字节的 8 位（高位在前），第 9 个时钟由主设备送应答：MasterAck 非 0 = 拉低（ACK），0 = 放开（NACK）。
static BOOLEAN
RkgDispDdcciReceiveByte (PRKG_DISP_DDCCI_IO Io, uint8_t *Out, ULONG MasterAck)
{
  ULONG   I;
  uint8_t V = 0;

  RkgDispDdcciSetLine(Io, 1u, 0u);
  for (I = 0; I < 8u; I++) {
    if (!RkgDispDdcciTimeOk(Io)) {
      return FALSE;
    }
    RkgDispDdcciSetLine(Io, 0u, 0u);
    if (!RkgDispDdcciWaitSclHigh(Io)) {
      return FALSE;
    }
    KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
    V = (uint8_t)((V << 1) | (RkgDispDdcciReadLine(Io, 1u) & 1u));
    RkgDispDdcciSetLine(Io, 0u, 1u);
    KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  }
  RkgDispDdcciSetLine(Io, 1u, (MasterAck != 0u) ? 1u : 0u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  RkgDispDdcciSetLine(Io, 0u, 0u);
  if (!RkgDispDdcciWaitSclHigh(Io)) {
    return FALSE;
  }
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  RkgDispDdcciSetLine(Io, 0u, 1u);
  RkgDispDdcciSetLine(Io, 1u, 0u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  *Out = V;
  return TRUE;
}

// 保存四个复用字段的原值（只用于日志与开发板读数）。
static VOID
RkgDispDdcciMuxSave (PRKG_DISP_DDCCI_IO Io)
{
  if (Io->Port == RKG_DISP_PORT0) {
    Io->MuxOrigScl = (READ_REGISTER_ULONG(Io->Ioc + (0x808Cu / sizeof(ULONG))) >> 12) & 0xFu;
    Io->MuxOrigSda = (READ_REGISTER_ULONG(Io->Ioc + (0x8090u / sizeof(ULONG))) >> 0) & 0xFu;
  } else {
    ULONG V = READ_REGISTER_ULONG(Io->Ioc + (0x8074u / sizeof(ULONG)));

    Io->MuxOrigScl = (V >> 8) & 0xFu;
    Io->MuxOrigSda = (V >> 4) & 0xFu;
  }
}

// 切为 GPIO 功能 0：写使能在高 16 位，第二个口的两个字段合成一次写入。
static VOID
RkgDispDdcciMuxToGpio (PRKG_DISP_DDCCI_IO Io)
{
  if (Io->Port == RKG_DISP_PORT0) {
    WRITE_REGISTER_ULONG(Io->Ioc + (0x808Cu / sizeof(ULONG)), 0xF0000000u);
    WRITE_REGISTER_ULONG(Io->Ioc + (0x8090u / sizeof(ULONG)), 0x000F0000u);
  } else {
    WRITE_REGISTER_ULONG(Io->Ioc + (0x8074u / sizeof(ULONG)), 0x0FF00000u);
  }
}

// 切回 HDMI 功能 5。任何返回路径都执行这一步。
static VOID
RkgDispDdcciMuxToHdmi (PRKG_DISP_DDCCI_IO Io)
{
  if (Io->Port == RKG_DISP_PORT0) {
    WRITE_REGISTER_ULONG(Io->Ioc + (0x808Cu / sizeof(ULONG)), 0xF0005000u);
    WRITE_REGISTER_ULONG(Io->Ioc + (0x8090u / sizeof(ULONG)), 0x000F0005u);
  } else {
    WRITE_REGISTER_ULONG(Io->Ioc + (0x8074u / sizeof(ULONG)), 0x0FF00550u);
  }
}

static VOID
RkgDispDdcciMuxReadBack (PRKG_DISP_DDCCI_IO Io)
{
  if (Io->Port == RKG_DISP_PORT0) {
    Io->MuxBackScl = (READ_REGISTER_ULONG(Io->Ioc + (0x808Cu / sizeof(ULONG))) >> 12) & 0xFu;
    Io->MuxBackSda = (READ_REGISTER_ULONG(Io->Ioc + (0x8090u / sizeof(ULONG))) >> 0) & 0xFu;
  } else {
    ULONG V = READ_REGISTER_ULONG(Io->Ioc + (0x8074u / sizeof(ULONG)));

    Io->MuxBackScl = (V >> 8) & 0xFu;
    Io->MuxBackSda = (V >> 4) & 0xFu;
  }
}

static BOOLEAN
RkgDispDdcciMuxGpioOk (const RKG_DISP_DDCCI_IO *Io)
{
  if (Io->Port == RKG_DISP_PORT0) {
    return (BOOLEAN)((((READ_REGISTER_ULONG(Io->Ioc + (0x808Cu / sizeof(ULONG))) >> 12) & 0xFu) == 0u) &&
                     (((READ_REGISTER_ULONG(Io->Ioc + (0x8090u / sizeof(ULONG))) >> 0) & 0xFu) == 0u));
  }
  {
    ULONG V = READ_REGISTER_ULONG(Io->Ioc + (0x8074u / sizeof(ULONG)));

    return (BOOLEAN)((((V >> 8) & 0xFu) == 0u) && (((V >> 4) & 0xFu) == 0u));
  }
}

static BOOLEAN
RkgDispDdcciMuxHdmiOk (const RKG_DISP_DDCCI_IO *Io)
{
  if (Io->Port == RKG_DISP_PORT0) {
    return (BOOLEAN)((((READ_REGISTER_ULONG(Io->Ioc + (0x808Cu / sizeof(ULONG))) >> 12) & 0xFu) == 5u) &&
                     (((READ_REGISTER_ULONG(Io->Ioc + (0x8090u / sizeof(ULONG))) >> 0) & 0xFu) == 5u));
  }
  {
    ULONG V = READ_REGISTER_ULONG(Io->Ioc + (0x8074u / sizeof(ULONG)));

    return (BOOLEAN)((((V >> 8) & 0xFu) == 5u) && (((V >> 4) & 0xFu) == 5u));
  }
}

// 一笔事务的本体：核对、映射、HPD、锁、切引脚、位操作、切回、复位、放锁、解映射。
// WriteLen 与 ReadLen 只有一个非 0；Flags 非 0 表示读方向由设备自报长度。
// DdiAddr 是 DDI 的地址参数原值（系统送八位写法 0x6E），日志按原值写；总线上发的是换算后的七位地址 BusAddr。
static NTSTATUS
RkgDispDdcciXfer (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG DdiAddr,
                  _In_reads_bytes_opt_(WriteLen) const UCHAR *WriteData, _In_ ULONG WriteLen,
                  _Out_writes_bytes_opt_(ReadLen) UCHAR *ReadData, _In_ ULONG ReadLen,
                  _In_ ULONG Flags)
{
  RKG_DISP_DDCCI_IO       Io;
  const RKG_DISP_PORT_HW *Hw;
  PHYSICAL_ADDRESS        Addr;
  NTSTATUS                St = STATUS_SUCCESS;
  uint8_t                 Bits[8];
  uint8_t                 Ack[RKG_DISP_DDCCI_MAX_WRITE + 1u];
  uint8_t                 First[2];
  ULONG                   I;
  ULONG                   TotalRead = ReadLen;
  ULONG                   ElapsedMs;
  ULONG                   BusAddr = RKG_DISP_DDCCI_ADDR_NONE;
  BOOLEAN                 Locked = FALSE;
  BOOLEAN                 Started = FALSE;
  BOOLEAN                 GpioMode = FALSE;    // 两根线已切成 GPIO 且读回核对过：收尾才能做总线清除
  CHAR                    Why[192];

  if (Disp == NULL) {
    GpuLog('E', RKG_DISP_DDCCI_LOG " port %u addr 0x%02x: Disp is NULL", Port, DdiAddr);
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&Io, sizeof(Io));
  Io.Port = Port;
  Io.Start = KeQueryInterruptTime();
  Io.Result = RKG_DISP_DDCCI_RES_OK;

  // 目标号、地址与长度先核对：不合格时一个寄存器都不访问
  if (RkgDispCalcDdcciPortOk(Port) == 0u) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PORT, STATUS_GRAPHICS_MONITOR_NOT_CONNECTED,
                        "the target is not one of the two display ports");
    return STATUS_GRAPHICS_MONITOR_NOT_CONNECTED;
  }
  BusAddr = RkgDispCalcDdcciBusAddr(DdiAddr);
  if (BusAddr == RKG_DISP_DDCCI_ADDR_NONE) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PARAM, STATUS_NOT_SUPPORTED,
                        "the address is not MCCS; served are 0x6e and 0x6f (eight-bit form) and 0x37 "
                        "(seven-bit form)");
    return STATUS_NOT_SUPPORTED;
  }
  if ((WriteLen != 0u && RkgDispCalcDdcciWriteLenOk(WriteLen) == 0u) ||
      (ReadLen != 0u && RkgDispCalcDdcciReadLenOk(ReadLen) == 0u) ||
      ((WriteLen != 0u) == (ReadLen != 0u)) ||
      (Flags != 0u && ReadLen < 2u) ||
      (WriteLen != 0u && WriteData == NULL) ||
      (ReadLen != 0u && ReadData == NULL)) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PARAM, STATUS_INVALID_PARAMETER,
                        "the write length is not 1-64, the read length is over 64, both directions are set, "
                        "the device-length read buffer is under 2 bytes, or a buffer is missing");
    return STATUS_INVALID_PARAMETER;
  }
  if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PORT, STATUS_GRAPHICS_I2C_NOT_SUPPORTED,
                        "port 0 is not switched while FirstPortModeset is 0");
    return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
  }
  if (Disp->GpuDisplay == 0) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PORT, STATUS_GRAPHICS_I2C_NOT_SUPPORTED,
                        "no display source is reported (GpuDisplay 0)");
    return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
  }
  Hw = &RkgDispPortHw[Port];
  if (Hw->HdmiPa == 0) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PORT, STATUS_GRAPHICS_I2C_NOT_SUPPORTED,
                        "the port table has no hdmi base for this port");
    return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
  }

  // 三个窗口：IOC（复用寄存器）、本口的 GPIO、SYS_GRF（HPD）
  Addr.QuadPart = (LONGLONG)RKG_DISP_DDCCI_IOC_PHYS;
  Io.Ioc = (volatile ULONG *)MmMapIoSpaceEx(Addr, RKG_DISP_DDCCI_IOC_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  Addr.QuadPart = (LONGLONG)((Port == RKG_DISP_PORT0) ? RKG_DISP_DDCCI_GPIO4_PHYS : RKG_DISP_DDCCI_GPIO3_PHYS);
  Io.Gpio = (volatile ULONG *)MmMapIoSpaceEx(Addr, RKG_DISP_DDCCI_GPIO_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  Addr.QuadPart = (LONGLONG)RKG_DISP_DDCCI_SYS_GRF_PHYS;
  Io.SysGrf = (volatile ULONG *)MmMapIoSpaceEx(Addr, RKG_DISP_DDCCI_SYS_GRF_LEN, PAGE_READONLY | PAGE_NOCACHE);
  if (Io.Ioc == NULL || Io.Gpio == NULL || Io.SysGrf == NULL) {
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "ioc %p, gpio %p, sys_grf %p: the NULL one is not mapped",
                             (PVOID)Io.Ioc, (PVOID)Io.Gpio, (PVOID)Io.SysGrf);
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u,
                        RkgDispDdcciElapsedMs(&Io), RKG_DISP_DDCCI_RES_MMAP, STATUS_DEVICE_NOT_READY, Why);
    St = STATUS_DEVICE_NOT_READY;
    goto Unmap;
  }

  // HPD 低：显示器没接或正在拔，不切引脚
  if (((READ_REGISTER_ULONG(&Io.SysGrf[RKG_DISP_DDCCI_SOC_STATUS1_OFF / sizeof(ULONG)]) >>
        RkgDispPortHpdLevelBit[Port]) & 1u) == 0u) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u, 0u,
                        RKG_DISP_DDCCI_RES_PORT, STATUS_GRAPHICS_MONITOR_NOT_CONNECTED,
                        "hpd is low, the sink is not connected");
    St = STATUS_GRAPHICS_MONITOR_NOT_CONNECTED;
    goto Unmap;
  }

  if (Port == RKG_DISP_PORT0) {
    Io.SclBit = 15u;   // GPIO4_B7
    Io.SdaBit = 16u;   // GPIO4_C0
  } else {
    Io.SclBit = 22u;   // GPIO3_C6
    Io.SdaBit = 21u;   // GPIO3_C5
  }

  RkgLockAcquire(&Disp->Ddc.DdcLock[Port]);
  Locked = TRUE;

  // 保存复用原值，切成 GPIO；两根线先放开为高阻，由外部上拉拉高
  RkgDispDdcciMuxSave(&Io);
  RkgDispDdcciMuxToGpio(&Io);
  RkgDispDdcciSetLine(&Io, 0u, 0u);
  RkgDispDdcciSetLine(&Io, 1u, 0u);
  KeStallExecutionProcessor(RKG_DISP_DDCCI_HALF_US);
  GpioMode = RkgDispDdcciMuxGpioOk(&Io);
  if (!GpioMode) {
    RkgDispDdcciMuxReadBack(&Io);
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "iomux read back scl %u, sda %u, not gpio function 0",
                             Io.MuxBackScl, Io.MuxBackSda);
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u,
                        RkgDispDdcciElapsedMs(&Io), RKG_DISP_DDCCI_RES_MUX, STATUS_DEVICE_HARDWARE_ERROR, Why);
    St = STATUS_DEVICE_HARDWARE_ERROR;
    goto Cleanup;
  }

  if (!RkgDispDdcciStart(&Io)) {
    RkgDispDdcciLogFail(Port, DdiAddr, (WriteLen != 0u), (WriteLen != 0u) ? WriteLen : ReadLen, 0u,
                        RkgDispDdcciElapsedMs(&Io), Io.Result, STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST,
                        "the bus did not go idle for a start condition");
    St = STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST;
    goto Cleanup;
  }
  Started = TRUE;

  if (WriteLen != 0u) {
    Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
    (VOID)RkgDispCalcDdcciAddrBits(BusAddr, 0u, Bits, sizeof(Bits));
    if (!RkgDispDdcciSendByte(&Io, Bits, &Ack[0])) {
      RkgDispDdcciLogFail(Port, DdiAddr, 1u, WriteLen, 0u, RkgDispDdcciElapsedMs(&Io), Io.Result,
                          STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST, "the address byte timed out");
      St = STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST;
      goto Cleanup;
    }
    if (Ack[0] != 0u) {
      (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "the address byte 0x%02x (bus address 0x%02x, write) was not "
                               "acknowledged", (BusAddr << 1), BusAddr);
      RkgDispDdcciLogFail(Port, DdiAddr, 1u, WriteLen, 0u, RkgDispDdcciElapsedMs(&Io),
                          RKG_DISP_DDCCI_RES_ADDR, STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST, Why);
      St = STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST;
      goto Cleanup;
    }
    for (I = 0; I < WriteLen; I++) {
      Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
      (VOID)RkgDispCalcDdcciDataBits(&WriteData[I], 1u, Bits, sizeof(Bits));
      if (!RkgDispDdcciSendByte(&Io, Bits, &Ack[I + 1u])) {
        RkgDispDdcciLogFail(Port, DdiAddr, 1u, WriteLen, I + 1u, RkgDispDdcciElapsedMs(&Io), Io.Result,
                            STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA, "a data byte timed out");
        St = STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA;
        goto Cleanup;
      }
      if (Ack[I + 1u] != 0u) {
        RkgDispDdcciLogFail(Port, DdiAddr, 1u, WriteLen, I + 1u, RkgDispDdcciElapsedMs(&Io),
                            RKG_DISP_DDCCI_RES_DATA, STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA,
                            "a data byte was not acknowledged");
        St = STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA;
        goto Cleanup;
      }
    }
  } else {
    Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
    (VOID)RkgDispCalcDdcciAddrBits(BusAddr, 1u, Bits, sizeof(Bits));
    if (!RkgDispDdcciSendByte(&Io, Bits, &Ack[0])) {
      RkgDispDdcciLogFail(Port, DdiAddr, 0u, ReadLen, 0u, RkgDispDdcciElapsedMs(&Io), Io.Result,
                          STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST, "the address byte timed out");
      St = STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST;
      goto Cleanup;
    }
    if (Ack[0] != 0u) {
      (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "the address byte 0x%02x (bus address 0x%02x, read) was not "
                               "acknowledged", (BusAddr << 1) | 1u, BusAddr);
      RkgDispDdcciLogFail(Port, DdiAddr, 0u, ReadLen, 0u, RkgDispDdcciElapsedMs(&Io),
                          RKG_DISP_DDCCI_RES_ADDR, STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST, Why);
      St = STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST;
      goto Cleanup;
    }
    if (Flags != 0u) {
      // 设备自报长度：先收两字节到临时缓冲，第二字节低七位算出总长；缓冲不够时输出缓冲一个字节都不写
      for (I = 0; I < 2u; I++) {
        Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
        if (!RkgDispDdcciReceiveByte(&Io, &First[I], 1u)) {
          RkgDispDdcciLogFail(Port, DdiAddr, 0u, ReadLen, I + 1u, RkgDispDdcciElapsedMs(&Io), Io.Result,
                              STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA, "a data byte timed out");
          St = STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA;
          goto Cleanup;
        }
      }
      TotalRead = RkgDispCalcDdcciDeviceLength(First[1]);
      if (TotalRead > ReadLen) {
        // 缓冲不够：按自报的总长读完，多出的字节读进丢弃区，最后一个字节送 NACK 再 STOP，输出缓冲一个字节都不写。
        // 读到一半就 STOP 时从机还在驱动下一字节，SDA 可能留在低电平，之后 I2CM 的每笔事务都超时。
        for (I = 2u; I < TotalRead; I++) {
          uint8_t Discard;

          Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
          if (!RkgDispDdcciReceiveByte(&Io, &Discard, RkgDispCalcDdcciReadAck(I, TotalRead))) {
            break;                           // 超时：照样按缓冲不够返回，收尾做总线清除
          }
        }
        (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "the device reports %u bytes (second byte 0x%02x), the read buffer "
                                 "holds %u; %u byte(s) read and discarded before the stop", TotalRead, First[1],
                                 ReadLen, I);
        RkgDispDdcciLogFail(Port, DdiAddr, 0u, ReadLen, 1u, RkgDispDdcciElapsedMs(&Io),
                            RKG_DISP_DDCCI_RES_PARAM, STATUS_BUFFER_TOO_SMALL, Why);
        St = STATUS_BUFFER_TOO_SMALL;
        goto Cleanup;
      }
      ReadData[0] = First[0];
      ReadData[1] = First[1];
      for (I = 2u; I < TotalRead; I++) {
        Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
        if (!RkgDispDdcciReceiveByte(&Io, &ReadData[I], RkgDispCalcDdcciReadAck(I, TotalRead))) {
          RkgDispDdcciLogFail(Port, DdiAddr, 0u, ReadLen, I + 1u, RkgDispDdcciElapsedMs(&Io), Io.Result,
                              STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA, "a data byte timed out");
          St = STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA;
          goto Cleanup;
        }
      }
    } else {
      for (I = 0; I < ReadLen; I++) {
        Io.ByteStartMs = RkgDispDdcciElapsedMs(&Io);
        if (!RkgDispDdcciReceiveByte(&Io, &ReadData[I], RkgDispCalcDdcciReadAck(I, ReadLen))) {
          RkgDispDdcciLogFail(Port, DdiAddr, 0u, ReadLen, I + 1u, RkgDispDdcciElapsedMs(&Io), Io.Result,
                              STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA, "a data byte timed out");
          St = STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA;
          goto Cleanup;
        }
      }
    }
  }

  RkgDispDdcciStop(&Io);
  Started = FALSE;
  St = STATUS_SUCCESS;

Cleanup:
  if (Started) {
    RkgDispDdcciStop(&Io);
    Started = FALSE;
  }
  // 两根线还是 GPIO 时，切回之前看 SDA：为低说明从机拉着总线（中途超时、读到一半就 STOP），先做总线清除。
  // 不清除时 I2CM 在 SDA 为低时不发 START，之后读 EDID 与 SCDC 的每笔事务都超时。
  if (GpioMode) {
    ULONG Pulses = 0;

    if (!RkgDispDdcciBusClear(&Io, &Pulses)) {
      GpuLog('E', RKG_DISP_DDCCI_LOG " port %u: bus clear failed, sda still low after %u scl pulse(s) (scl %u, sda %u); "
             "the ddc bus stays held by the sink", Port, Pulses, RkgDispDdcciReadLine(&Io, 0u),
             RkgDispDdcciReadLine(&Io, 1u));
    } else if (Pulses != 0u) {
      GpuLog('W', RKG_DISP_DDCCI_LOG " port %u: sda was held low at the end of the transfer, released after %u scl "
             "pulse(s) and a stop", Port, Pulses);
    }
  }
  // 任何返回路径都先切回复用号 5：引脚停在 GPIO 时系统读 EDID 会失败
  RkgDispDdcciMuxToHdmi(&Io);
  RkgDispDdcciMuxReadBack(&Io);
  if (!RkgDispDdcciMuxHdmiOk(&Io)) {
    RkgDispDdcciMuxToHdmi(&Io);
    RkgDispDdcciMuxReadBack(&Io);
    if (!RkgDispDdcciMuxHdmiOk(&Io)) {
      GpuLog('E', RKG_DISP_DDCCI_LOG " port %u: the iomux fields do not read back as hdmi function 5 "
             "(scl %u, sda %u); the ddc pins may be left in gpio mode", Port, Io.MuxBackScl, Io.MuxBackSda);
      if (NT_SUCCESS(St)) {
        St = STATUS_DEVICE_HARDWARE_ERROR;
      }
    }
  }
  // 切回后：I2CM 在引脚当 GPIO 时可能看到了总线上的位翻转，下一次 DDC 事务先重新初始化
  RkgDispDdcI2cmInvalidate(Disp, Port);

  if (Locked) {
    RkgLockRelease(&Disp->Ddc.DdcLock[Port]);
    Locked = FALSE;
  }

Unmap:
  if (Io.SysGrf != NULL) {
    MmUnmapIoSpace((PVOID)Io.SysGrf, RKG_DISP_DDCCI_SYS_GRF_LEN);
  }
  if (Io.Gpio != NULL) {
    MmUnmapIoSpace((PVOID)Io.Gpio, RKG_DISP_DDCCI_GPIO_LEN);
  }
  if (Io.Ioc != NULL) {
    MmUnmapIoSpace((PVOID)Io.Ioc, RKG_DISP_DDCCI_IOC_LEN);
  }

  ElapsedMs = RkgDispDdcciElapsedMs(&Io);
  if (NT_SUCCESS(St)) {
    GpuLog('I', RKG_DISP_DDCCI_LOG " port %u addr 0x%02x (bus address 0x%02x) %s len %u ok (%u ms, "
           "iomux %u/%u -> %u/%u)", Port, DdiAddr, BusAddr, (WriteLen != 0u) ? "write" : "read",
           (WriteLen != 0u) ? WriteLen : TotalRead, ElapsedMs, Io.MuxOrigScl, Io.MuxOrigSda, Io.MuxBackScl,
           Io.MuxBackSda);
  }
  return St;
}

NTSTATUS
RkgDispDdcciTransmit (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG DdiAddr,
                      _In_ ULONG Len, _In_reads_bytes_(Len) const UCHAR *Data)
{
  return RkgDispDdcciXfer(Disp, Port, DdiAddr, Data, Len, NULL, 0u, 0u);
}

NTSTATUS
RkgDispDdcciReceive (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG DdiAddr,
                     _In_ ULONG Flags, _In_ ULONG Len, _Out_writes_bytes_(Len) UCHAR *Data)
{
  return RkgDispDdcciXfer(Disp, Port, DdiAddr, NULL, 0u, Data, Len, Flags);
}
