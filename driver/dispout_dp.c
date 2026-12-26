// dispout_dp.c：DP0 控制器——上电与初始化、AUX 传输、DPCD 与 EDID 的读取、完整链路训练与降速、单流视频输出
// （视频参数、MSA 与 VSC SDP）、音频输入与音频 SDP、关输出、链路守护。
// 文档：DPA-OUT-CTRL
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件对应 docs/usbc-dp/output/controller/design.md。位操作与算式是纯函数，在 dispout_dp.h（主机单测
// test/hosttest_dp.c 覆盖）；本文件只做寄存器读写、等待与次序。
// 组合 PHY 的 DP 侧（上电、设速率、设摆幅、下电）在连接器驱动 rk3588usbc.sys 里，经它的接口表调用
// （usbc/usbc_dpif.h）；连接器驱动没有绑定时这些调用返回 STATUS_DEVICE_NOT_READY，DP 目标按断开处理。
// HPD：本板的 DP0 没有物理 HPD 线，控制器置 FORCE_HPD，HPD 以连接器驱动的事件为准；本模块不读 HPD_STATUS。
// AUX 用轮询，不用中断：调用都在 PASSIVE_LEVEL 的路径上，一次传输 10 ms 以内返回。
// IRQL：全部 PASSIVE_LEVEL。锁：Dp->Lock 保护状态字段，Dp->AuxLock 串行化 AUX；先 Lock 后 AuxLock。
//   调用方不得在持显示上下文的锁时调会发 AUX 的入口（读能力、读 EDID、训练、守护、关输出）。
// 这一模块第一次写 VO0 电源域与 DP 控制器的寄存器：每一步写之前先读回并写日志，前提不满足时停止。
#include "rk3588gpu.h"
#include "dispout_dp.h"
#include "dispout_vrr.h"     // 链路能力的纯函数与 Parameters\Vrr 的取值（0x107 bit7 的判定）

#define RKG_DP_LOG "disp.dp:"

// ---- CRU 与 PMU1 里 DP0 用到的位（出处见 docs/external/dw-dp/README.md 的"地址、中断、时钟与复位"） ----------------
#define RKG_DP_PMU1_PWR_GATE_SFTCON   0x0150u       // bit2：PD_VO0 的请求位，0 = 请求上电；高 16 位写使能
#define RKG_DP_PMU1_PWR_GATE_STATUS   0x0290u       // bit17：PD_VO0 上电完成
#define RKG_DP_PMU1_PD_VO0_REQ        0x00000004u
#define RKG_DP_PMU1_PD_VO0_ON         0x00020000u
#define RKG_DP_CRU_CLKSEL_CON117      0x04D4u       // bit7:0：clk_aux16m_0 的分频值（分频数减 1）
#define RKG_DP_CRU_GATE_CON55         0x08DCu       // bit0、1、3：VO0 的三个根时钟；bit10：pclk_vo0grf
#define RKG_DP_CRU_GATE_CON56         0x08E0u       // bit2：clk_aux16m_0；bit4：pclk_dp0
#define RKG_DP_CRU_GATE_CON57         0x08E4u       // bit3..5：clk_spdif2_dp0_{src,frac} 与 mclk_spdif2_dp0
#define RKG_DP_CRU_AUD_I2S_GATES      0x00003800u   // GATE_CON56 bit11..13：i2s4_8ch_tx_src / frac / mclk
#define RKG_DP_CRU_AUD_SPDIF_GATES    0x00000038u   // GATE_CON57 bit3..5：spdif2_dp0_src / frac / mclk
#define RKG_DP_AUD_INF_SWITCH_US      40u           // 写 AUD_CONFIG1 后等音频接口切换落定（上游 usleep_range(20, 40)）
#define RKG_DP_CRU_SOFTRST_CON56      0x0AE0u       // bit8：SRST_DP0
#define RKG_DP_CRU_VO0_GATES          0x0000040Bu
#define RKG_DP_CRU_DP0_GATES          0x00000014u
#define RKG_DP_CRU_SRST_DP0           0x00000100u
// GPLL 1188 MHz ÷ 75 = 15.84 MHz，与开发板上 Linux 设的值相同；固件留下的是 ÷ 148，约 8 MHz。
#define RKG_DP_AUX_CLOCK_DIV          74u

// 等待：PD_VO0 上电完成最长 10 ms；AUX 应答每 50 µs 查一次、最长 10 ms；DEFER 之后等 500 µs 重发，最多 7 次。
#define RKG_DP_PD_POLLS               100u
#define RKG_DP_PD_STALL_US            100u
#define RKG_DP_AUX_POLLS              200u
#define RKG_DP_AUX_STALL_US           50u
#define RKG_DP_AUX_RETRIES            7u
#define RKG_DP_AUX_DEFER_STALL_US     500u
// 时钟恢复：对端请求的调整值连续这么多次没有变化即失败。通道均衡：最多读这么多次状态。
#define RKG_DP_CR_SAME_TRIES          5u
#define RKG_DP_EQ_TRIES               4u

// ---- 寄存器访问 -----------------------------------------------------------------------------------------------------
static ULONG
RkgDpRead (_In_ RKG_DP *Dp, _In_ ULONG Offset)
{
  return READ_REGISTER_ULONG((PULONG)(Dp->Regs + Offset));
}

static VOID
RkgDpWrite (_In_ RKG_DP *Dp, _In_ ULONG Offset, _In_ ULONG Value)
{
  WRITE_REGISTER_ULONG((PULONG)(Dp->Regs + Offset), Value);
}

// 控制器的寄存器没有写使能位，改一个字段要读改写。
static VOID
RkgDpUpdate (_In_ RKG_DP *Dp, _In_ ULONG Offset, _In_ ULONG Mask, _In_ ULONG Value)
{
  RkgDpWrite(Dp, Offset, (RkgDpRead(Dp, Offset) & ~Mask) | (Value & Mask));
}

static ULONG
RkgDpBlockRead (_In_ volatile UCHAR *Base, _In_ ULONG Offset)
{
  return READ_REGISTER_ULONG((PULONG)(Base + Offset));
}

// CRU 与 PMU1 按高 16 位写使能的方式写：写值 = (掩码 << 16) | 值。不做读改写，与别的模块对同一寄存器里
// 别的位的写入互不干扰。
static VOID
RkgDpBlockWriteMasked (_In_ volatile UCHAR *Base, _In_ ULONG Offset, _In_ ULONG Mask, _In_ ULONG Value)
{
  WRITE_REGISTER_ULONG((PULONG)(Base + Offset), (Mask << 16) | (Value & Mask));
}

static VOID
RkgDpDelayUs (_In_ ULONG Microseconds)
{
  LARGE_INTEGER interval;

  // 1 ms 以内忙等：延迟执行线程的最小分辨率超过 1 ms，训练里 100 µs 的等待不能被拉长到一个时钟节拍。
  if (Microseconds < 1000u) {
    KeStallExecutionProcessor(Microseconds);
    return;
  }
  interval.QuadPart = -(LONGLONG)Microseconds * 10;
  (VOID)KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

// ---- 初始化与上电 ---------------------------------------------------------------------------------------------------
_Use_decl_annotations_
VOID
RkgDpInit (RKG_DP *Dp)
{
  RtlZeroMemory(Dp, sizeof(*Dp));
  ExInitializeFastMutex(&Dp->Lock);
  ExInitializeFastMutex(&Dp->AuxLock);
  RkgLockInit(&Dp->OpLock);
}

// 交给本模块三个已映射的窗口。窗口短于本模块访问到的最后一个寄存器时不接受：之后的上电会失败并写日志。
_Use_decl_annotations_
VOID
RkgDpAttach (RKG_DP *Dp, volatile UCHAR *Regs, ULONG RegsLength, volatile UCHAR *Cru, volatile UCHAR *Pmu1)
{
  ExAcquireFastMutex(&Dp->Lock);
  if (RegsLength < RKG_DP_REG_WINDOW_NEEDED) {
    GpuLog('E', RKG_DP_LOG " register window too short (len 0x%lx, need 0x%x), dp0 not usable",
           RegsLength, RKG_DP_REG_WINDOW_NEEDED);
    Dp->Regs = NULL;
    Dp->RegsLength = 0;
  } else {
    Dp->Regs = Regs;
    Dp->RegsLength = RegsLength;
  }
  Dp->Cru = Cru;
  Dp->Pmu1 = Pmu1;
  ExReleaseFastMutex(&Dp->Lock);
}

// 绑定或解绑连接器驱动的接口表：连接器对象 Conn 与 PHY 接口表 Ops 成对登记（绑定时先写 PhyOps 再写 Conn），
// Conn 为 NULL 时两者一起清。解绑时组合 PHY 已不可调用，链路状态一并作废。
_Use_decl_annotations_
VOID
RkgDpSetConnector (RKG_DP *Dp, RKG_DPCONN *Conn, const RKG_DP_PHY_OPS *Ops)
{
  ExAcquireFastMutex(&Dp->Lock);
  if (Conn != NULL) {
    Dp->PhyOps = Ops;
    Dp->Conn = Conn;
  } else {
    Dp->Conn = NULL;
    Dp->PhyOps = NULL;
    Dp->PhyOn = FALSE;
    Dp->Trained = FALSE;
    Dp->StreamOn = FALSE;
    Dp->CapsValid = FALSE;
    Dp->MstKind = RKG_DP_MST_SST;
    Dp->MstCleared = FALSE;
    Dp->VscOk = FALSE;
    Dp->EdidLen = 0;
  }
  ExReleaseFastMutex(&Dp->Lock);
}

// 控制器的基本设置：HPD 以软件为准，不用快速训练，不用中断，清掉留着的中断位。上电与控制器软复位之后都要做。
static VOID
RkgDpInitController (_In_ RKG_DP *Dp)
{
  RkgDpUpdate(Dp, RKG_DP_REG_CCTL, RKG_DP_CCTL_FORCE_HPD | RKG_DP_CCTL_FAST_LINK_TRAIN, RKG_DP_CCTL_FORCE_HPD);
  RkgDpWrite(Dp, RKG_DP_REG_GENERAL_INTERRUPT_EN, 0);
  RkgDpWrite(Dp, RKG_DP_REG_HPD_INTERRUPT_EN, 0);
  RkgDpWrite(Dp, RKG_DP_REG_GENERAL_INTERRUPT, 0xFFFFFFFFu);
}

// DP 目标第一次需要控制器时调用：PD_VO0 上电，打开 VO0 的根时钟与 DP0 的两个时钟，设 AUX 时钟的分频，
// 复位控制器并做基本设置。已上电时直接返回成功。
// 每一步写之前的读数都写进日志：这是第一次写 VO0 电源域，出错时靠这几行判断停在哪一步。
_Use_decl_annotations_
NTSTATUS
RkgDpPowerOn (RKG_DP *Dp)
{
  ULONG status;
  ULONG request;
  ULONG gate55;
  ULONG gate56;
  ULONG clksel;
  ULONG polls;
  NTSTATUS result = STATUS_SUCCESS;

  ExAcquireFastMutex(&Dp->Lock);
  if (Dp->Powered) {
    ExReleaseFastMutex(&Dp->Lock);
    return STATUS_SUCCESS;
  }
  if (Dp->Regs == NULL || Dp->Cru == NULL || Dp->Pmu1 == NULL) {
    ExReleaseFastMutex(&Dp->Lock);
    GpuLog('E', RKG_DP_LOG " power-on rejected: registers not mapped (dp %p cru %p pmu1 %p)",
           (PVOID)Dp->Regs, (PVOID)Dp->Cru, (PVOID)Dp->Pmu1);
    return STATUS_DEVICE_NOT_READY;
  }

  // 1. PD_VO0。
  request = RkgDpBlockRead(Dp->Pmu1, RKG_DP_PMU1_PWR_GATE_SFTCON);
  status = RkgDpBlockRead(Dp->Pmu1, RKG_DP_PMU1_PWR_GATE_STATUS);
  GpuLog('I', RKG_DP_LOG " power-on: pmu1 +0x150 = 0x%08lx, +0x290 = 0x%08lx", request, status);
  if ((status & RKG_DP_PMU1_PD_VO0_ON) == 0) {
    RkgDpBlockWriteMasked(Dp->Pmu1, RKG_DP_PMU1_PWR_GATE_SFTCON, RKG_DP_PMU1_PD_VO0_REQ, 0);
    for (polls = 0; polls < RKG_DP_PD_POLLS; polls++) {
      status = RkgDpBlockRead(Dp->Pmu1, RKG_DP_PMU1_PWR_GATE_STATUS);
      if ((status & RKG_DP_PMU1_PD_VO0_ON) != 0) {
        break;
      }
      KeStallExecutionProcessor(RKG_DP_PD_STALL_US);
    }
    if ((status & RKG_DP_PMU1_PD_VO0_ON) == 0) {
      request = RkgDpBlockRead(Dp->Pmu1, RKG_DP_PMU1_PWR_GATE_SFTCON);
      GpuLog('E', RKG_DP_LOG " power-on failed: pd_vo0 did not come up in 10 ms (pmu1 +0x150 = 0x%08lx, "
             "+0x290 = 0x%08lx)", request, status);
      result = STATUS_IO_TIMEOUT;
    }
  }

  if (NT_SUCCESS(result)) {
    // 2. 时钟门：VO0 的三个根时钟与 pclk_vo0grf，DP0 的 APB 时钟与 AUX 时钟。门控寄存器 1 表示门关。
    gate55 = RkgDpBlockRead(Dp->Cru, RKG_DP_CRU_GATE_CON55);
    gate56 = RkgDpBlockRead(Dp->Cru, RKG_DP_CRU_GATE_CON56);
    clksel = RkgDpBlockRead(Dp->Cru, RKG_DP_CRU_CLKSEL_CON117);
    GpuLog('I', RKG_DP_LOG " power-on: cru gate_con55 = 0x%08lx, gate_con56 = 0x%08lx, clksel_con117 = 0x%08lx",
           gate55, gate56, clksel);
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_GATE_CON55, RKG_DP_CRU_VO0_GATES, 0);
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_GATE_CON56, RKG_DP_CRU_DP0_GATES, 0);
    // 3. AUX 时钟的分频。
    if ((clksel & 0xFFu) != RKG_DP_AUX_CLOCK_DIV) {
      RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_CLKSEL_CON117, 0xFFu, RKG_DP_AUX_CLOCK_DIV);
    }
    // 4. 复位控制器。
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_SOFTRST_CON56, RKG_DP_CRU_SRST_DP0, RKG_DP_CRU_SRST_DP0);
    KeStallExecutionProcessor(10);
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_SOFTRST_CON56, RKG_DP_CRU_SRST_DP0, 0);
    KeStallExecutionProcessor(10);
    // 5、6. 基本设置。
    RkgDpInitController(Dp);
    Dp->HwVersion = RkgDpRead(Dp, RKG_DP_REG_VERSION_NUMBER);
    Dp->HwVersionType = RkgDpRead(Dp, RKG_DP_REG_VERSION_TYPE);
    Dp->HwConfig1 = RkgDpRead(Dp, RKG_DP_REG_CONFIG_REG1);
    GpuLog('I', RKG_DP_LOG " controller version 0x%08lx type 0x%08lx config1 0x%08lx (streams %lu, pixel mode %lu)",
           Dp->HwVersion, Dp->HwVersionType, Dp->HwConfig1,
           (ULONG)RkgDpCalcHwStreams(Dp->HwConfig1), (ULONG)RkgDpCalcHwPixelMode(Dp->HwConfig1));
    if (RkgDpCalcHwStreams(Dp->HwConfig1) != 1u) {
      GpuLog('W', RKG_DP_LOG " controller reports %lu streams; only stream 0 is used (VOP2 feeds DP0 from one video port)",
             (ULONG)RkgDpCalcHwStreams(Dp->HwConfig1));
    }
    Dp->Powered = TRUE;
    Dp->Trained = FALSE;
    Dp->StreamOn = FALSE;
    GpuLog('I', RKG_DP_LOG " power-on ok (cctl = 0x%08lx)", RkgDpRead(Dp, RKG_DP_REG_CCTL));
  }
  ExReleaseFastMutex(&Dp->Lock);
  return result;
}

// 拔出、退出 DP 模式或停止设备时调用：控制器进复位，关 DP0 的两个时钟门。PD_VO0 与 VO0 的根时钟不关：
// 同一电源域里有 VO0 GRF，组合 PHY 的 HPD 模拟位与通道选择要写它。调用前要先关输出（RkgDpOutputOff）。
_Use_decl_annotations_
VOID
RkgDpPowerOff (RKG_DP *Dp)
{
  ExAcquireFastMutex(&Dp->Lock);
  if (Dp->Powered && Dp->Cru != NULL) {
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_SOFTRST_CON56, RKG_DP_CRU_SRST_DP0, RKG_DP_CRU_SRST_DP0);
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_GATE_CON56, RKG_DP_CRU_DP0_GATES, RKG_DP_CRU_DP0_GATES);
    GpuLog('I', RKG_DP_LOG " power-off (dp0 in reset, clocks gated; pd_vo0 stays on)");
  }
  Dp->Powered = FALSE;
  Dp->Trained = FALSE;
  Dp->StreamOn = FALSE;
  Dp->AudioOn = FALSE;              // 控制器进复位，音频配置与 SDP 寄存器组随之回到复位值
  Dp->HdrSdpOn = FALSE;             // 同上：组 2 的使能与内容一并清掉
  Dp->CapsValid = FALSE;
  ExReleaseFastMutex(&Dp->Lock);
}

// ---- AUX ------------------------------------------------------------------------------------------------------------
// 一次 AUX 传输，最多 16 字节。调用方持 AuxLock。返回 RKG_DP_AUX_*；Status 带回 AUX_STATUS 的读数。
static ULONG
RkgDpAuxOnce (_In_ RKG_DP *Dp, _In_ ULONG Request, _In_ ULONG Address, _Inout_updates_bytes_(Size) UCHAR *Buffer,
              _In_ ULONG Size, _Out_ ULONG *Status)
{
  uint32_t words[4];
  ULONG polls;
  ULONG index;
  ULONG result;

  *Status = 0;
  if (Size > RKG_DP_AUX_MAX_BYTES) {
    return RKG_DP_AUX_PARAM;
  }
  if (RkgDpCalcAuxIsRead(Request) == 0 && Size > 0) {
    RkgDpCalcAuxPack(Buffer, Size, words);
    for (index = 0; index < (Size + 3u) / 4u; index++) {
      RkgDpWrite(Dp, RKG_DP_REG_AUX_DATA0 + 4u * index, words[index]);
    }
  }
  // 先清上一次留下的应答位，再写命令；写命令即发起传输。
  RkgDpWrite(Dp, RKG_DP_REG_GENERAL_INTERRUPT, RKG_DP_GENERAL_AUX_REPLY);
  RkgDpWrite(Dp, RKG_DP_REG_AUX_CMD, RkgDpCalcAuxCmd(Request, Address, Size));
  for (polls = 0; polls < RKG_DP_AUX_POLLS; polls++) {
    if ((RkgDpRead(Dp, RKG_DP_REG_GENERAL_INTERRUPT) & RKG_DP_GENERAL_AUX_REPLY) != 0) {
      break;
    }
    KeStallExecutionProcessor(RKG_DP_AUX_STALL_US);
  }
  *Status = RkgDpRead(Dp, RKG_DP_REG_AUX_STATUS);
  if (polls == RKG_DP_AUX_POLLS) {
    return RKG_DP_AUX_TIMEOUT;
  }
  RkgDpWrite(Dp, RKG_DP_REG_GENERAL_INTERRUPT, RKG_DP_GENERAL_AUX_REPLY);
  result = RkgDpCalcAuxResult(*Status, Request, Size);
  if (result == RKG_DP_AUX_OK && RkgDpCalcAuxIsRead(Request) != 0 && Size > 0) {
    for (index = 0; index < (Size + 3u) / 4u; index++) {
      words[index] = RkgDpRead(Dp, RKG_DP_REG_AUX_DATA0 + 4u * index);
    }
    RkgDpCalcAuxUnpack(words, Buffer, Size);
  }
  return result;
}

// 一次 AUX 传输，DEFER 时等 500 µs 重发，最多 7 次。调用方持 AuxLock。
// 失败写一行日志：请求类型、地址、长度、AUX_STATUS 与结果；同一地址的同一种失败只写第一次，之后只计数
// （连续失败的典型情形是显示器没有应答，逐次写会占满日志）。
// Native 不为空时带回这一笔的结果码与 AUX_STATUS 的应答四位（结果码 | 应答 << 8），供 AUX 系统接口写
// DPNativeError；没有发起传输（未上电或 PHY 未上电）时不改它。
static NTSTATUS
RkgDpAux (_In_ RKG_DP *Dp, _In_ ULONG Request, _In_ ULONG Address, _Inout_updates_bytes_(Size) UCHAR *Buffer,
          _In_ ULONG Size, _Out_opt_ ULONG *Native)
{
  ULONG status = 0;
  ULONG result = RKG_DP_AUX_PARAM;
  ULONG tries;

  if (!Dp->Powered || !Dp->PhyOn) {
    return STATUS_DEVICE_NOT_READY;
  }
  for (tries = 0; tries <= RKG_DP_AUX_RETRIES; tries++) {
    result = RkgDpAuxOnce(Dp, Request, Address, Buffer, Size, &status);
    if (result != RKG_DP_AUX_DEFER) {
      break;
    }
    KeStallExecutionProcessor(RKG_DP_AUX_DEFER_STALL_US);
  }
  if (Native != NULL) {
    *Native = result | (((status >> 4) & 0xFu) << 8);
  }
  Dp->AuxTransfers++;
  if (result == RKG_DP_AUX_OK) {
    return STATUS_SUCCESS;
  }
  Dp->AuxFailures++;
  if (Dp->AuxLastAddress != Address || Dp->AuxLastResult != result) {
    GpuLog('W', RKG_DP_LOG " aux request 0x%lx address 0x%05lx len %lu failed: %s (aux_status 0x%08lx, "
           "%lu tries); further failures of this kind at this address are only counted",
           Request, Address, Size, RkgDpCalcAuxResultName(result), status, tries + 1u);
  }
  Dp->AuxLastAddress = Address;
  Dp->AuxLastResult = result;
  Dp->AuxLastStatus = status;
  switch (result) {
  case RKG_DP_AUX_TIMEOUT:
  case RKG_DP_AUX_DEFER:
    return STATUS_IO_TIMEOUT;
  case RKG_DP_AUX_PARAM:
    return STATUS_INVALID_PARAMETER;
  default:
    return STATUS_IO_DEVICE_ERROR;
  }
}

// 读 DPCD，长度不限，按 16 字节拆分。
_Use_decl_annotations_
NTSTATUS
RkgDpDpcdRead (RKG_DP *Dp, ULONG Address, UCHAR *Buffer, ULONG Size)
{
  NTSTATUS status = STATUS_SUCCESS;
  ULONG done = 0;
  ULONG chunk;

  ExAcquireFastMutex(&Dp->AuxLock);
  while (done < Size && NT_SUCCESS(status)) {
    chunk = (Size - done > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : Size - done;
    status = RkgDpAux(Dp, RKG_DP_AUX_NATIVE_READ, Address + done, Buffer + done, chunk, NULL);
    done += chunk;
  }
  ExReleaseFastMutex(&Dp->AuxLock);
  return status;
}

_Use_decl_annotations_
NTSTATUS
RkgDpDpcdWrite (RKG_DP *Dp, ULONG Address, const UCHAR *Buffer, ULONG Size)
{
  UCHAR copy[RKG_DP_AUX_MAX_BYTES];
  NTSTATUS status = STATUS_SUCCESS;
  ULONG done = 0;
  ULONG chunk;

  ExAcquireFastMutex(&Dp->AuxLock);
  while (done < Size && NT_SUCCESS(status)) {
    chunk = (Size - done > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : Size - done;
    RtlCopyMemory(copy, Buffer + done, chunk);
    status = RkgDpAux(Dp, RKG_DP_AUX_NATIVE_WRITE, Address + done, copy, chunk, NULL);
    done += chunk;
  }
  ExReleaseFastMutex(&Dp->AuxLock);
  return status;
}

// ---- AUX 系统接口的两个通用入口 -------------------------------------------------------------------------------------
// 原生 AUX 读，长度不限，按 16 字节拆分，整段持 AuxLock。Size 为 0 时不发任何请求。
// Done 带回已读的字节数（失败时是失败前读到的），Native 带回最后一笔的结果码与应答四位。未上电、PHY 未上电时
// 返回 STATUS_DEVICE_NOT_READY，Native 不动。
_Use_decl_annotations_
NTSTATUS
RkgDpAuxRead (RKG_DP *Dp, ULONG Address, UCHAR *Buffer, ULONG Size, ULONG *Done, ULONG *Native)
{
  NTSTATUS status = STATUS_SUCCESS;
  ULONG done = 0;
  ULONG native = 0;
  ULONG chunk;

  *Done = 0;
  *Native = 0;
  ExAcquireFastMutex(&Dp->AuxLock);
  while (done < Size) {
    chunk = (Size - done > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : Size - done;
    status = RkgDpAux(Dp, RKG_DP_AUX_NATIVE_READ, Address + done, Buffer + done, chunk, &native);
    if (!NT_SUCCESS(status)) {
      break;
    }
    done += chunk;
  }
  *Done = done;
  *Native = native;
  ExReleaseFastMutex(&Dp->AuxLock);
  return status;
}

// 一次 I2C 事务，整段持 AuxLock：先写 WriteLen 个字节，再读 ReadLen 个字节，每笔最多 16 字节且都带"事务未
// 结束"，最后一笔零长度、不带，方向取最后一段（WriteLen 为 0 时是读，ReadLen 为 0 时是写）。次序与 Linux 的
// drm_dp_i2c_xfer 相同 [参考:
// ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:2148-2226]，差别按该函数的
// aux->no_zero_sized 分两种情形。为真时 Linux 把最后一段的"事务未结束"位直接清掉 [参考: 同一文件:2195-2196]、
// 不发收尾包，本驱动单独发一笔零长度的结束请求；为假时 Linux 在每段之前发起始空地址包 [参考: 同一文件:2167-2176]、
// 收尾再发一笔零长度空地址包 [参考: 同一文件:2215-2223]，收尾这一笔与本驱动相同，只有起始包本驱动不发。
// 读到的字节数不足（AUX_STATUS 的应答字节数不符）按失败处理，Read 带回已收到的字节数；Written 是已写成的字节数。
// 请求里的推迟与拒绝由 RkgDpAux 按 RKG_DP_AUX_I2C_* 的两位判读并重试。
_Use_decl_annotations_
NTSTATUS
RkgDpI2cTransfer (RKG_DP *Dp, ULONG Addr7, const UCHAR *WriteBuf, ULONG WriteLen, UCHAR *ReadBuf, ULONG ReadLen,
                  ULONG *Written, ULONG *Read, ULONG *Native)
{
  NTSTATUS status = STATUS_SUCCESS;
  ULONG written = 0;
  ULONG read = 0;
  ULONG native = 0;
  ULONG chunk;

  *Written = 0;
  *Read = 0;
  *Native = 0;
  ExAcquireFastMutex(&Dp->AuxLock);
  while (written < WriteLen) {
    chunk = (WriteLen - written > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : WriteLen - written;
    status = RkgDpAux(Dp, RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT, Addr7, (UCHAR *)WriteBuf + written, chunk, &native);
    if (!NT_SUCCESS(status)) {
      break;
    }
    written += chunk;
  }
  while (NT_SUCCESS(status) && read < ReadLen) {
    chunk = (ReadLen - read > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : ReadLen - read;
    status = RkgDpAux(Dp, RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT, Addr7, ReadBuf + read, chunk, &native);
    if (!NT_SUCCESS(status)) {
      break;
    }
    read += chunk;
  }
  if (NT_SUCCESS(status) && (WriteLen > 0 || ReadLen > 0)) {
    // 结束事务：不带"事务未结束"的零长度请求，方向取最后一段。它失败不影响已经传完的数据（同读 EDID 的收尾）。
    (VOID)RkgDpAux(Dp, (ReadLen > 0) ? RKG_DP_AUX_I2C_READ : RKG_DP_AUX_I2C_WRITE, Addr7, (UCHAR *)WriteBuf, 0, NULL);
  }
  *Written = written;
  *Read = read;
  *Native = native;
  ExReleaseFastMutex(&Dp->AuxLock);
  return status;
}

// ---- 组合 PHY 的 DP 侧 ----------------------------------------------------------------------------------------------
// 连接器驱动没有绑定时返回 STATUS_DEVICE_NOT_READY（Conn 与 PhyOps 任一为 NULL 都算没有绑定）。接口表的调用不在
// 任何锁内进行：它们会等待，且连接器驱动一侧有自己的锁。
// 两项都要判：绑定不取 OpLock（dispout_dpconn.c 的 RkgDpConnBind），PHY 调用可能先看到一项再看到另一项，任一为 NULL
// 都按未绑定处理；解绑在 OpLock 里清，与 PHY 调用串行。
static NTSTATUS
RkgDpPhyPower (_In_ RKG_DP *Dp, _In_ BOOLEAN On)
{
  RKG_DPCONN *conn = Dp->Conn;
  const RKG_DP_PHY_OPS *ops = Dp->PhyOps;
  NTSTATUS status;

  if (conn == NULL || ops == NULL) {
    Dp->PhyOn = FALSE;
    return STATUS_DEVICE_NOT_READY;
  }
  // 连接器接口的拆除保护在接口表登记的包装（dispout_dpconn.c）里：调用期间解绑等 rundown，不会在半调用中释放接口表。
  status = ops->Power(conn, On);
  if (On) {
    Dp->PhyOn = NT_SUCCESS(status) ? TRUE : FALSE;
    if (!NT_SUCCESS(status)) {
      GpuLog('E', RKG_DP_LOG " combo phy dp power-on failed (status 0x%08lx)", status);
    }
  } else {
    Dp->PhyOn = FALSE;
  }
  return status;
}

// ---- 能力与 EDID ----------------------------------------------------------------------------------------------------
// 接上之后调用：组合 PHY 的 DP 侧上电，读 DPCD 能力区，DPCD 1.3 起再读能力枚举表的一个字节定 VSC SDP 的色度
// 扩展，对端是转接头时再读 SINK_COUNT。ConnectorLanes 是连接器给的 DP 通道数（引脚分配 D 为 2，C、E 为 4）。
// 成功后 MaxRate、MaxLanes 是本次可用的上限，VscOk 是对端能否收 VSC SDP 的色度扩展。
// 转接头后面没有显示器时返回 STATUS_NO_SUCH_DEVICE，DP 目标报告断开。调用前要先 RkgDpPowerOn。
_Use_decl_annotations_
NTSTATUS
RkgDpDetect (RKG_DP *Dp, ULONG ConnectorLanes)
{
  UCHAR dpcd[RKG_DP_DPCD_CAPS_SIZE];
  RKG_DP_CAPS caps;
  UCHAR sink = 0;
  UCHAR feature = 0;
  UCHAR mstCap = 0xFF;
  UCHAR mstCtrl = 0xFF;
  uint32_t mstKind = RKG_DP_MST_SST;
  uint32_t sinkCount = 0;
  uint32_t maxRate = 0;
  uint32_t maxLanes = 0;
  BOOLEAN mstCleared = FALSE;
  BOOLEAN vscOk = FALSE;
  NTSTATUS status;

  RtlZeroMemory(dpcd, sizeof(dpcd));
  RtlZeroMemory(&caps, sizeof(caps));
  // 缓存发布与 DXGK 缓存命中路径使用同一把 Dp->Lock。先在锁内把整组能力置无效，之后的 AUX 读只写本地
  // 副本；任何一步失败返回时，读者看到的仍是完整的"无效"代，而不是半更新的速率、通道数或 MST 字节。
  ExAcquireFastMutex(&Dp->Lock);
  Dp->CapsValid = FALSE;
  Dp->VscOk = FALSE;
  Dp->SinkCount = 0;
  Dp->MaxRate = 0;
  Dp->MaxLanes = 0;
  Dp->MstCap = 0xFF;
  Dp->MstCtrl = 0xFF;
  Dp->MstKind = RKG_DP_MST_SST;
  Dp->MstCleared = FALSE;
  RtlZeroMemory(&Dp->Caps, sizeof(Dp->Caps));
  RtlZeroMemory(Dp->Dpcd, sizeof(Dp->Dpcd));
  ExReleaseFastMutex(&Dp->Lock);
  if (!Dp->PhyOn) {
    status = RkgDpPhyPower(Dp, TRUE);
    if (!NT_SUCCESS(status)) {
      return status;
    }
  }
  status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_CAPS, dpcd, RKG_DP_DPCD_CAPS_SIZE);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (RkgDpCalcParseCaps(dpcd, &caps) == 0) {
    GpuLog('E', RKG_DP_LOG " dpcd capabilities not usable (rev 0x%02x, max rate code 0x%02x, max lanes 0x%02x)",
           dpcd[0], dpcd[1], dpcd[2]);
    return STATUS_DEVICE_DATA_ERROR;
  }
  // 当对端遗留 MST_EN 时，单流数据无法按单流解释。因此读到该位置 1 时写零，仍按单流连接。
  // 两个可选字节同样先写本地副本，成功发布前不进 Dp 缓存；读取失败不影响后续检测。
  if (RkgDpCalcMstNeedCap(caps.Revision) != 0) {
    char mstCapText[sizeof("0xff")] = "--";
    char mstCtrlText[sizeof("0xff")] = "--";
    char mstAction[sizeof(", clear failed at 0x00111 (status 0xffffffff)")] = "";
    const char *mstName;
    UCHAR clear = 0;

    status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_MSTM_CAP, &mstCap, 1);
    if (!NT_SUCCESS(status)) {
      GpuLog('W', RKG_DP_LOG " mstm_cap read failed (status 0x%08lx, address 0x00021); treated as sst", status);
    } else {
      (VOID)RtlStringCbPrintfA(mstCapText, sizeof(mstCapText), "0x%02x", mstCap);
      mstKind = RkgDpCalcMstKind(mstCap);
      if (mstKind == RKG_DP_MST_MST) {
        status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_MSTM_CTRL, &mstCtrl, 1);
        if (!NT_SUCCESS(status)) {
          (VOID)RtlStringCbPrintfA(mstAction, sizeof(mstAction), ", read failed at 0x00111 (status 0x%08lx)", status);
        } else {
          (VOID)RtlStringCbPrintfA(mstCtrlText, sizeof(mstCtrlText), "0x%02x", mstCtrl);
          if (RkgDpCalcMstNeedClear(mstCtrl) != 0) {
            status = RkgDpDpcdWrite(Dp, RKG_DP_DPCD_MSTM_CTRL, &clear, 1);
            mstCleared = NT_SUCCESS(status) ? TRUE : FALSE;
            if (mstCleared) {
              (VOID)RtlStringCbCopyA(mstAction, sizeof(mstAction), ", cleared to 0x00");
            } else {
              (VOID)RtlStringCbPrintfA(mstAction, sizeof(mstAction), ", clear failed at 0x00111 (status 0x%08lx)", status);
            }
          }
        }
      }
    }
    mstName = (mstKind == RKG_DP_MST_MST) ? "mst" :
              ((mstKind == RKG_DP_MST_SST_SIDEBAND) ? "sst-sideband" : "sst");
    GpuLog('I', RKG_DP_LOG " mst capability %s (%s), mstm_ctrl %s%s; this source transmits sst only",
           mstCapText, mstName, mstCtrlText, mstAction);
  }
  if (caps.IsBranch != 0) {
    status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_SINK_COUNT, &sink, 1);
    if (!NT_SUCCESS(status)) {
      return status;
    }
    sinkCount = RkgDpCalcSinkCount(sink);
    if (sinkCount == 0) {
      GpuLog('I', RKG_DP_LOG " adapter attached, no display behind it (sink_count 0x%02x)", sink);
      return STATUS_NO_SUCH_DEVICE;
    }
  } else {
    sinkCount = 1;
  }
  RkgDpCalcLinkLimits(&caps, ConnectorLanes, &maxRate, &maxLanes);
  // VSC SDP 的色度扩展：DPCD 1.3 起从能力枚举表的一个字节读；读不到时按不支持处理（不发 VSC SDP，仍然
  // 按 4:4:4 或 4:2:2 输出）。DPCD 低于 1.3 时那一字节没有定义，不读。
  if (caps.Revision >= RKG_DP_DPCD_REV_13) {
    status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_FEATURE_ENUM, &feature, 1);
    if (!NT_SUCCESS(status)) {
      feature = 0;
      GpuLog('W', RKG_DP_LOG " dpcd 0x%04x not readable (status 0x%08lx): the sink is treated as not supporting the "
             "vsc colorimetry extension", RKG_DP_DPCD_FEATURE_ENUM, status);
    }
    vscOk = (RkgDpCalcVscOk(caps.Revision, feature) != 0u) ? TRUE : FALSE;
    GpuLog('I', RKG_DP_LOG " dpcd 0x2210 = 0x%02x, vsc colorimetry %u", feature, (vscOk != FALSE) ? 1u : 0u);
  }
  // 最后一次性发布整代：复制 16 字节能力区与解析结果都在 Dp->Lock 里做。读者持同一把锁复制缓存命中；
  // ARM64 上不会再拼出旧速率、新通道数、半块 DPCD 这类组合。真实 AUX 传输仍由入口外的 OpLock 串行。
  ExAcquireFastMutex(&Dp->Lock);
  Dp->Caps = caps;
  RtlCopyMemory(Dp->Dpcd, dpcd, sizeof(Dp->Dpcd));
  Dp->SinkCount = sinkCount;
  Dp->MstCap = mstCap;
  Dp->MstCtrl = mstCtrl;
  Dp->MstKind = mstKind;
  Dp->MstCleared = mstCleared;
  Dp->VscOk = vscOk;
  Dp->MaxRate = maxRate;
  Dp->MaxLanes = maxLanes;
  Dp->CapsValid = TRUE;
  ExReleaseFastMutex(&Dp->Lock);
  GpuLog('I', RKG_DP_LOG " dpcd rev 0x%02lx: max %lu x %lu (connector lanes %lu), enhanced framing %lu, tps3 %lu, "
         "tps4 %lu, ssc %lu, branch %lu, sink count %lu",
         caps.Revision, maxLanes, maxRate, ConnectorLanes, caps.EnhancedFraming, caps.Tps3,
         caps.Tps4, caps.Ssc, caps.IsBranch, sinkCount);
  return STATUS_SUCCESS;
}

// 经 I2C-over-AUX 读一块 EDID 里的 Size 个字节。块号大于 1 时先写段指针；之后写偏移，再按 16 字节分次读。
// 每一笔都带"事务未结束"位，最后发一笔零长度的读结束事务。调用方持 AuxLock。
static NTSTATUS
RkgDpEdidReadBlock (_In_ RKG_DP *Dp, _In_ ULONG Block, _Out_writes_bytes_(RKG_DP_EDID_BLOCK) UCHAR *Buffer)
{
  UCHAR byte;
  ULONG done;
  NTSTATUS status = STATUS_SUCCESS;

  if (Block >= 2u) {
    byte = (UCHAR)(Block / 2u);
    status = RkgDpAux(Dp, RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT, RKG_DP_EDID_SEGMENT_ADDR, &byte, 1, NULL);
  }
  if (NT_SUCCESS(status)) {
    byte = (UCHAR)((Block % 2u) * RKG_DP_EDID_BLOCK);
    status = RkgDpAux(Dp, RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT, RKG_DP_EDID_I2C_ADDR, &byte, 1, NULL);
  }
  for (done = 0; done < RKG_DP_EDID_BLOCK && NT_SUCCESS(status); done += RKG_DP_AUX_MAX_BYTES) {
    status = RkgDpAux(Dp, RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT, RKG_DP_EDID_I2C_ADDR, Buffer + done,
                      RKG_DP_AUX_MAX_BYTES, NULL);
  }
  // 结束事务：不带"事务未结束"位的零长度读。它失败不影响已读到的数据。
  (VOID)RkgDpAux(Dp, RKG_DP_AUX_I2C_READ, RKG_DP_EDID_I2C_ADDR, &byte, 0, NULL);
  return status;
}

// 读整个 EDID 进缓存：块 0 的头与校验要对，再按它声明的扩展块数读，最多 4 块。扩展块校验不对时只保留
// 之前校验通过的块。字节交给调用方解析，本模块不解析。
_Use_decl_annotations_
NTSTATUS
RkgDpReadEdid (RKG_DP *Dp)
{
  UCHAR edid[RKG_DP_EDID_MAX];
  UCHAR block[RKG_DP_EDID_BLOCK];
  ULONG edidLen = 0;
  ULONG blocks;
  ULONG index;
  NTSTATUS status;

  // 与 DPCD 能力同一发布规则：先让缓存整体无效，I2C-over-AUX 只填本地缓冲，读完后在 Dp->Lock 内一次发布。
  ExAcquireFastMutex(&Dp->Lock);
  Dp->EdidLen = 0;
  ExReleaseFastMutex(&Dp->Lock);
  ExAcquireFastMutex(&Dp->AuxLock);
  status = RkgDpEdidReadBlock(Dp, 0, block);
  if (NT_SUCCESS(status) && (RkgDpCalcEdidHeaderOk(block) == 0 || RkgDpCalcEdidBlockOk(block) == 0)) {
    GpuLog('E', RKG_DP_LOG " edid block 0 rejected (header %d, checksum %d, first bytes %02x %02x %02x %02x)",
           RkgDpCalcEdidHeaderOk(block), RkgDpCalcEdidBlockOk(block), block[0], block[1], block[2], block[3]);
    status = STATUS_DEVICE_DATA_ERROR;
  }
  if (NT_SUCCESS(status)) {
    RtlCopyMemory(edid, block, RKG_DP_EDID_BLOCK);
    edidLen = RKG_DP_EDID_BLOCK;
    blocks = RkgDpCalcEdidBlocks(block, RKG_DP_EDID_MAX);
    for (index = 1; index < blocks; index++) {
      if (!NT_SUCCESS(RkgDpEdidReadBlock(Dp, index, block)) || RkgDpCalcEdidBlockOk(block) == 0) {
        GpuLog('W', RKG_DP_LOG " edid extension block %lu not usable, keeping %lu bytes", index, edidLen);
        break;
      }
      RtlCopyMemory(edid + edidLen, block, RKG_DP_EDID_BLOCK);
      edidLen += RKG_DP_EDID_BLOCK;
    }
  }
  ExReleaseFastMutex(&Dp->AuxLock);
  if (NT_SUCCESS(status)) {
    // 锁序固定为 Dp->Lock → Dp->AuxLock：不能在仍持 AuxLock 时反过来取 Dp->Lock。整串传输已经结束，
    // 这里单独持 Dp->Lock 发布；OpLock 仍保证它不与下一次接上、断开或系统 AUX 传输交错。
    ExAcquireFastMutex(&Dp->Lock);
    RtlCopyMemory(Dp->Edid, edid, edidLen);
    Dp->EdidLen = edidLen;
    ExReleaseFastMutex(&Dp->Lock);
    GpuLog('I', RKG_DP_LOG " edid read: %lu bytes", edidLen);
  }
  return status;
}

// ---- 链路训练 -------------------------------------------------------------------------------------------------------
// 设训练图样：控制器的扰码开关与图样选择，再写 DPCD 的 TRAINING_PATTERN_SET。
static NTSTATUS
RkgDpSetPattern (_In_ RKG_DP *Dp, _In_ ULONG Pattern)
{
  UCHAR value = RkgDpCalcPatternSet(Pattern);

  RkgDpUpdate(Dp, RKG_DP_REG_CCTL, RKG_DP_CCTL_SCRAMBLE_DIS,
              (RkgDpCalcScrambleOff(Pattern) != 0) ? RKG_DP_CCTL_SCRAMBLE_DIS : 0);
  RkgDpUpdate(Dp, RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_TPS_MASK, Pattern);
  return RkgDpDpcdWrite(Dp, RKG_DP_DPCD_TRAINING_PATTERN, &value, 1);
}

// 把当前的摆幅与预加重设进组合 PHY，并写 DPCD 的 TRAINING_LANEx_SET。
static NTSTATUS
RkgDpApplyVoltages (_In_ RKG_DP *Dp)
{
  RKG_DPCONN *conn = Dp->Conn;
  const RKG_DP_PHY_OPS *ops = Dp->PhyOps;
  UCHAR set[4];
  ULONG lane;
  NTSTATUS status;

  if (conn == NULL || ops == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  status = ops->SetVoltages(conn, Dp->Lanes, Dp->Train.Swing, Dp->Train.PreEmphasis);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  for (lane = 0; lane < Dp->Lanes; lane++) {
    set[lane] = RkgDpCalcTrainLaneSet(&Dp->Train, lane);
  }
  return RkgDpDpcdWrite(Dp, RKG_DP_DPCD_TRAINING_LANE0, set, Dp->Lanes);
}

// 是否在链路配置里置 DPCD 0x107 的 bit7（MSA_TIMING_PAR_IGNORE_EN，显示器忽略主链路属性里的时序参数）。
// 可变刷新率要求显示器先声明 0x007 的 bit6，再由源端打开这一位。控制器这一层拿不到 RKG_DISP，按自己的 DPCD
// 能力与 EDID 缓存用显示模块同一组纯函数重算一次（开关取 Parameters\Vrr 的缓存值），结论与
// dispout_vidpn.c 报给系统的 VariableRefresh 同源。EDID 在链路训练之前已读进缓存；训练之后才变化的（例如
// 插拔后重读）在下一次训练生效。
static uint32_t
RkgDpCalcMsaTimingParIgnoreEn (
    const RKG_DP *Dp
    )
{
  RKG_VRR_CAPS_IN In;
  RKG_VRR_CAPS    Caps;

  In.Switch    = RkgDispVrrSwitchValue();
  In.HasEdid   = (Dp->EdidLen >= RKG_DP_EDID_BLOCK) ? 1u : 0u;
  In.Link      = RKG_VRR_LINK_DP;
  In.MsaIgnore = Dp->Caps.MsaTimingParIgnored;
  (void)RkgVrrCalcEdidRange(Dp->Edid, Dp->EdidLen, &In.Edid);
  (void)RkgVrrCalcCaps(&In, &Caps);
  return Caps.Capable;
}

// 配置链路：控制器的 PHY 接口进 P3，组合 PHY 设速率，写通道数，回 P0，打开发送；再把速率、通道数、增强帧、
// 扩频与编码写进 DPCD。
static NTSTATUS
RkgDpLinkConfigure (_In_ RKG_DP *Dp)
{
  RKG_DPCONN *conn = Dp->Conn;
  const RKG_DP_PHY_OPS *ops = Dp->PhyOps;
  UCHAR buffer[2];
  NTSTATUS status;

  if (conn == NULL || ops == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  RkgDpUpdate(Dp, RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_POWERDOWN_MASK,
              RKG_DP_PHYIF_POWER_P3 << RKG_DP_PHYIF_POWERDOWN_SHIFT);
  // 接口的速率单位是 Mbps 每通道：162 000 对应 1620。
  status = ops->SetRate(conn, Dp->Rate / 100u, Dp->Lanes, Dp->Caps.Ssc);
  if (!NT_SUCCESS(status)) {
    GpuLog('E', RKG_DP_LOG " combo phy set-rate failed (%lu x %lu, status 0x%08lx)", Dp->Lanes, Dp->Rate, status);
    return status;
  }
  RkgDpUpdate(Dp, RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_LANES_MASK, (Dp->Lanes / 2u) << RKG_DP_PHYIF_LANES_SHIFT);
  RkgDpUpdate(Dp, RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_POWERDOWN_MASK,
              RKG_DP_PHYIF_POWER_P0 << RKG_DP_PHYIF_POWERDOWN_SHIFT);
  RkgDpUpdate(Dp, RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_XMIT_MASK,
              RkgDpCalcXmitEnable(Dp->Lanes) << RKG_DP_PHYIF_XMIT_SHIFT);

  buffer[0] = RkgDpCalcBwCode(Dp->Rate);
  buffer[1] = (UCHAR)Dp->Lanes;
  if (Dp->Caps.EnhancedFraming != 0) {
    buffer[1] |= RKG_DP_DPCD_ENHANCED_FRAME_EN;
  }
  RkgDpUpdate(Dp, RKG_DP_REG_CCTL, RKG_DP_CCTL_ENHANCE_FRAMING,
              (Dp->Caps.EnhancedFraming != 0) ? RKG_DP_CCTL_ENHANCE_FRAMING : 0);
  status = RkgDpDpcdWrite(Dp, RKG_DP_DPCD_LINK_BW_SET, buffer, 2);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  buffer[0] = (Dp->Caps.Ssc != 0) ? RKG_DP_DPCD_SPREAD_AMP_0_5 : 0;
  if (RkgDpCalcMsaTimingParIgnoreEn(Dp) != 0u) {
    buffer[0] |= RKG_DP_DPCD_MSA_TIMING_PAR_IGNORE_EN;
    GpuLog('I', RKG_DP_LOG " link configuration enables msa timing parameter ignore (0x107 bit7): the sink ignores the "
           "timing parameters of the main stream attributes");
  }
  buffer[1] = (Dp->Caps.ChannelCoding != 0) ? RKG_DP_DPCD_ANSI_8B10B : 0;
  return RkgDpDpcdWrite(Dp, RKG_DP_DPCD_DOWNSPREAD_CTRL, buffer, 2);
}

// 时钟恢复：发 TPS1，按对端请求的值逐次调摆幅与预加重。全部通道完成即成功；请求值连续 5 次没有变化即失败。
// Done 带回是否完成，Tries 带回读状态的次数；返回值只表示 AUX 或 PHY 有没有出错。
static NTSTATUS
RkgDpClockRecovery (_In_ RKG_DP *Dp, _Out_ BOOLEAN *Done, _Out_ ULONG *Tries)
{
  ULONG same = 0;
  NTSTATUS status;

  *Done = FALSE;
  *Tries = 0;
  status = RkgDpSetPattern(Dp, RKG_DP_TPS_1);
  while (NT_SUCCESS(status)) {
    status = RkgDpApplyVoltages(Dp);
    if (!NT_SUCCESS(status)) {
      break;
    }
    RkgDpDelayUs(RkgDpCalcCrDelayUs(&Dp->Caps));
    status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_LANE0_1_STATUS, Dp->LinkStatus, RKG_DP_DPCD_LINK_STATUS_SIZE);
    if (!NT_SUCCESS(status)) {
      break;
    }
    (*Tries)++;
    if (RkgDpCalcClockRecoveryOk(Dp->LinkStatus, Dp->Lanes) != 0) {
      *Done = TRUE;
      break;
    }
    same = (RkgDpCalcAdjust(Dp->LinkStatus, Dp->Lanes, &Dp->Train) != 0) ? 0 : same + 1u;
    if (same == RKG_DP_CR_SAME_TRIES) {
      break;
    }
  }
  return status;
}

// 通道均衡：按对端的能力发 TPS4、TPS3 或 TPS2，最多读 4 次状态。时钟恢复丢失即失败。
static NTSTATUS
RkgDpChannelEq (_In_ RKG_DP *Dp, _Out_ BOOLEAN *Done, _Out_ ULONG *Tries)
{
  NTSTATUS status;

  *Done = FALSE;
  *Tries = 0;
  status = RkgDpSetPattern(Dp, RkgDpCalcEqPattern(&Dp->Caps));
  while (NT_SUCCESS(status) && *Tries < RKG_DP_EQ_TRIES) {
    status = RkgDpApplyVoltages(Dp);
    if (!NT_SUCCESS(status)) {
      break;
    }
    RkgDpDelayUs(RkgDpCalcEqDelayUs(&Dp->Caps));
    status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_LANE0_1_STATUS, Dp->LinkStatus, RKG_DP_DPCD_LINK_STATUS_SIZE);
    if (!NT_SUCCESS(status)) {
      break;
    }
    (*Tries)++;
    if (RkgDpCalcClockRecoveryOk(Dp->LinkStatus, Dp->Lanes) == 0) {
      break;
    }
    if (RkgDpCalcChannelEqOk(Dp->LinkStatus, Dp->Lanes) != 0) {
      *Done = TRUE;
      break;
    }
    (VOID)RkgDpCalcAdjust(Dp->LinkStatus, Dp->Lanes, &Dp->Train);
  }
  return status;
}

// 完整训练。ClockKhz 与 Encoding、Bpc 是要输出的模式的像素时钟与线路格式：每像素位数由它们定（RGB 8 位是 24，
// 4:2:2 8 位是 16，4:2:0 8 位是 12），带宽按"像素时钟 × 每像素位数 ÷ 8"判。某一阶段失败时降一档从配置链路重来；
// 降后带宽装不下这个模式或已是 RBR 时，先在同一速率从配置链路再来，至多 RKG_DP_TRAIN_SAME_RATE_AGAIN 次（每次写
// 一行 I），仍不过才失败。不使用快速训练。
// 每次训练写一行日志：起始与最终的速率和通道数、两阶段各读了几次状态、最后读到的六字节链路状态、同一速率再来的
// 次数。失败时把阶段
// 与状态码留在 Dp->TrainFailStage/TrainFailStatus，调用方据此决定收尾；成功时记下时刻，链路守护用它写间隔。
// 调用前要先 RkgDpDetect 成功。StartRate 是本次从哪一档开始：第一次点亮与换模式传上限，链路守护重训传当前档。
static NTSTATUS
RkgDpLinkTrainCore (RKG_DP *Dp, ULONG ClockKhz, ULONG Encoding, ULONG Bpc, ULONG StartRate)
{
  UCHAR power = RKG_DP_DPCD_POWER_D0;
  BOOLEAN crDone = FALSE;
  BOOLEAN eqDone = FALSE;
  ULONG crTries = 0;
  ULONG eqTries = 0;
  ULONG startRate;
  ULONG lower;
  ULONG again = 0;
  ULONG stage = RKG_DP_TRAIN_STAGE_BANDWIDTH;
  uint32_t bpp = 0;
  NTSTATUS finalStatus;
  NTSTATUS status;

  if (!Dp->Powered || !Dp->CapsValid) {
    GpuLog('E', RKG_DP_LOG " link training rejected (powered %d, caps valid %d)", Dp->Powered, Dp->CapsValid);
    return STATUS_DEVICE_NOT_READY;
  }
  if (RkgDpCalcVideoFormat((uint32_t)Encoding, (uint32_t)Bpc, NULL, &bpp) == 0) {
    GpuLog('E', RKG_DP_LOG " link training rejected: encoding %lu at %lu bit per component is not an output format",
           Encoding, Bpc);
    return STATUS_INVALID_PARAMETER;
  }
  Dp->Trained = FALSE;
  Dp->Trainings++;
  Dp->TrainFailStage = RKG_DP_TRAIN_STAGE_NONE;
  Dp->TrainFailStatus = STATUS_SUCCESS;
  Dp->Lanes = Dp->MaxLanes;
  Dp->Rate = StartRate;
  startRate = Dp->Rate;
  if (RkgDpCalcBandwidthOk(ClockKhz, bpp, Dp->Lanes, Dp->Rate) == 0) {
    Dp->TrainFailures++;
    Dp->TrainFailStage = stage;
    Dp->TrainFailStatus = STATUS_NOT_SUPPORTED;
    GpuLog('E', RKG_DP_LOG " link training failed at %s: pixel clock %lu kHz at %lu bit per pixel does not fit %lu x %lu",
           RkgDpCalcTrainStageName(stage), ClockKhz, bpp, Dp->Lanes, Dp->Rate);
    return STATUS_NOT_SUPPORTED;
  }

  stage = RKG_DP_TRAIN_STAGE_SET_POWER;
  status = RkgDpDpcdWrite(Dp, RKG_DP_DPCD_SET_POWER, &power, 1);
  while (NT_SUCCESS(status)) {
    RtlZeroMemory(&Dp->Train, sizeof(Dp->Train));
    stage = RKG_DP_TRAIN_STAGE_LINK_CONFIGURE;
    status = RkgDpLinkConfigure(Dp);
    if (!NT_SUCCESS(status)) {
      break;
    }
    stage = RKG_DP_TRAIN_STAGE_CLOCK_RECOVERY;
    status = RkgDpClockRecovery(Dp, &crDone, &crTries);
    if (!NT_SUCCESS(status)) {
      break;
    }
    if (crDone) {
      stage = RKG_DP_TRAIN_STAGE_CHANNEL_EQ;
      status = RkgDpChannelEq(Dp, &eqDone, &eqTries);
      if (!NT_SUCCESS(status) || eqDone) {
        break;
      }
    }
    lower = RkgDpCalcDowngrade(Dp->Rate, ClockKhz, bpp, Dp->Lanes);
    if (RkgDpCalcTrainAgain(lower, again) != 0u) {
      // 降不了档：同一速率从配置链路再来一次（RKG_DP_TRAIN_SAME_RATE_AGAIN）。
      again++;
      GpuLog('I', RKG_DP_LOG " link training at %lu x %lu not passed at %s (cr %lu reads, eq %lu reads, "
             "status %02x %02x %02x %02x %02x %02x): no lower rate carries %lu kHz at %lu bit per pixel, training again "
             "at the same rate (retry %lu of %lu)",
             Dp->Lanes, Dp->Rate, RkgDpCalcTrainStageName(stage), crTries, eqTries, Dp->LinkStatus[0],
             Dp->LinkStatus[1], Dp->LinkStatus[2], Dp->LinkStatus[3], Dp->LinkStatus[4], Dp->LinkStatus[5], ClockKhz,
             bpp, again, (ULONG)RKG_DP_TRAIN_SAME_RATE_AGAIN);
      RkgDpDelayUs(RKG_DP_TRAIN_AGAIN_DELAY_US);
      continue;
    }
    if (lower == 0) {
      status = STATUS_LINK_FAILED;
      break;
    }
    Dp->Rate = lower;
  }
  // 结束时关训练图样，成败都要做：留着图样时显示器收不到视频。
  (VOID)RkgDpSetPattern(Dp, RKG_DP_TPS_NONE);

  if (NT_SUCCESS(status) && crDone && eqDone) {
    Dp->Trained = TRUE;
    Dp->LastTrainOk100ns = GpuNow100ns();
    Dp->TrainFailStage = RKG_DP_TRAIN_STAGE_NONE;
    Dp->TrainFailStatus = STATUS_SUCCESS;
    GpuLog('I', RKG_DP_LOG " link trained: %lu x %lu (started at %lu), cr %lu reads, eq %lu reads, "
           "status %02x %02x %02x %02x %02x %02x, same-rate retries %lu",
           Dp->Lanes, Dp->Rate, startRate, crTries, eqTries, Dp->LinkStatus[0], Dp->LinkStatus[1],
           Dp->LinkStatus[2], Dp->LinkStatus[3], Dp->LinkStatus[4], Dp->LinkStatus[5], again);
    return STATUS_SUCCESS;
  }
  finalStatus = NT_SUCCESS(status) ? STATUS_LINK_FAILED : status;
  Dp->TrainFailures++;
  Dp->TrainFailStage = stage;
  Dp->TrainFailStatus = finalStatus;
  GpuLog('E', RKG_DP_LOG " link training failed at %s: %lu x %lu (started at %lu), cr %lu reads, eq %lu reads, "
         "status %02x %02x %02x %02x %02x %02x, ntstatus 0x%08lx, same-rate retries %lu",
         RkgDpCalcTrainStageName(stage), Dp->Lanes, Dp->Rate, startRate, crTries, eqTries, Dp->LinkStatus[0],
         Dp->LinkStatus[1], Dp->LinkStatus[2], Dp->LinkStatus[3], Dp->LinkStatus[4], Dp->LinkStatus[5], finalStatus,
         again);
  return finalStatus;
}

// 第一次点亮与换模式的完整训练：从本次可用的最高速率开始。链路守护的重训不走这个入口（见 RkgDpWatch）。
_Use_decl_annotations_
NTSTATUS
RkgDpLinkTrain (RKG_DP *Dp, ULONG ClockKhz, ULONG Encoding, ULONG Bpc)
{
  return RkgDpLinkTrainCore(Dp, ClockKhz, Encoding, Bpc, Dp->MaxRate);
}

// ---- 视频 -----------------------------------------------------------------------------------------------------------
// 写后读回核对与 SDP 寄存器组的写入在音频一节定义（下一个 ---- 分隔），开视频流写组 1 的 VSC SDP 时也要用。
// 三处都在 Dp->Lock 之内调用。
static VOID RkgDpUpdateCheck (_In_ RKG_DP *Dp, _In_ ULONG Offset, _In_ ULONG Mask, _In_ ULONG Value);
static VOID RkgDpSdpBankWrite (_In_ RKG_DP *Dp, _In_ uint32_t Bank,
                               _In_reads_(RKG_DP_SDP_BANK_WORDS) const uint32_t *Words, _In_ uint32_t Vertical,
                               _In_ uint32_t Horizontal);

// 写视频参数并打开视频流：线路格式取 Timing 的 Encoding 与 Bpc（RGB 或 YCbCr，每分量 8 或 10 位），像素模式
// 四像素、单流；Timing 的 Vsc 为 1 时开流之后写组 1 的 VSC SDP（只在竖消隐发），为 0 时清组 1 的使能。
// 调用前链路要已训练通过，视频端口要已在按这个时序与编码输出。时序不合格的模式应在建模式表时已被丢弃；这里再
// 核对一次，不合格时拒绝并写出原因。
_Use_decl_annotations_
NTSTATUS
RkgDpVideoEnable (RKG_DP *Dp, const RKG_DP_TIMING *Timing)
{
  RKG_DP_VIDEO_REGS regs;
  RKG_DP_TIMING effective;
  uint32_t words[RKG_DP_SDP_BANK_WORDS];
  ULONG reason = RkgDpCalcTimingCheck(Timing);

  if (!Dp->Powered || !Dp->Trained) {
    GpuLog('E', RKG_DP_LOG " video enable rejected (powered %d, trained %d)", Dp->Powered, Dp->Trained);
    return STATUS_DEVICE_NOT_READY;
  }
  // 对端不支持 VSC SDP 的色度扩展时按不发处理：MSA 的 VSC 位与组 1 一起不置，别让显示器按 VSC 里的色度去解
  // 一条不会来的 SDP。调用方（目标 2 的模式表）已按 Dp->VscOk 定 Vsc，这里只做防御。
  effective = *Timing;
  if (effective.Vsc != 0 && Dp->VscOk == FALSE) {
    effective.Vsc = 0;
    GpuLog('W', RKG_DP_LOG " vsc sdp not sent: the sink does not report the vsc colorimetry extension (dpcd 0x%04x "
           "bit3, revision 0x%02lx), so encoding %lu at %lu bit is sent through the msa only",
           RKG_DP_DPCD_FEATURE_ENUM, Dp->Caps.Revision, Timing->Encoding, Timing->Bpc);
  }
  if (reason != RKG_DP_TIMING_OK || RkgDpCalcVideo(&effective, Dp->Rate, Dp->Lanes, &regs) == 0) {
    GpuLog('E', RKG_DP_LOG " video enable rejected: timing reason %lu (%lux%lu, clock %lu kHz, hfp %lu, "
           "hsync %lu, hbp %lu), encoding %lu at %lu bit", reason, Timing->HActive, Timing->VActive, Timing->ClockKhz,
           Timing->HFrontPorch, Timing->HSync, Timing->HBackPorch, Timing->Encoding, Timing->Bpc);
    return STATUS_INVALID_PARAMETER;
  }
  ExAcquireFastMutex(&Dp->Lock);
  RkgDpUpdate(Dp, RKG_DP_REG_VSAMPLE_CTRL,
              RKG_DP_VSAMPLE_PIXEL_MODE_MASK | RKG_DP_VSAMPLE_MAPPING_MASK | RKG_DP_VSAMPLE_STREAM_ENABLE,
              regs.VsampleCtrl);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_MSA1, regs.Msa1);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_MSA2, regs.Msa2);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_MSA3, regs.Msa3);
  RkgDpWrite(Dp, RKG_DP_REG_VINPUT_POLARITY, regs.Polarity);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_CONFIG1, regs.Config1);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_CONFIG2, regs.Config2);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_CONFIG3, regs.Config3);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_CONFIG4, regs.Config4);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_CONFIG5, regs.Config5);
  RkgDpWrite(Dp, RKG_DP_REG_VIDEO_HBLANK_INTERVAL, regs.HblankInterval);
  RkgDpUpdate(Dp, RKG_DP_REG_VSAMPLE_CTRL, RKG_DP_VSAMPLE_STREAM_ENABLE, RKG_DP_VSAMPLE_STREAM_ENABLE);
  // 组 1 是 VSC SDP：色度与动态范围按编码取，HDR 的 BT.2020 色度由调用方从 Colorimetry 传入。只在竖消隐发
  // （参考实现同样只置竖消隐的使能位）。
  if (effective.Vsc != 0) {
    if (RkgDpCalcVscSdp(effective.Encoding, effective.Colorimetry, effective.Bpc,
                        RkgDpCalcVscCtaRange(effective.Encoding), words) == 0) {
      // 防御：编码与位深已经由 RkgDpCalcVideo 判过，走到了这里说明常量与算式不一致。
      GpuLog('E', RKG_DP_LOG " vsc sdp not written: encoding %lu at %lu bit has no vsc sdp payload",
             effective.Encoding, effective.Bpc);
    } else {
      RkgDpSdpBankWrite(Dp, RKG_DP_SDP_BANK_VSC, words, 1, 0);
    }
  } else {
    RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_VERTICAL_CTRL, RkgDpCalcSdpEnableBit(RKG_DP_SDP_BANK_VSC), 0);
    RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_HORIZONTAL_CTRL, RkgDpCalcSdpEnableBit(RKG_DP_SDP_BANK_VSC), 0);
  }
  Dp->Timing = effective;
  Dp->StreamOn = TRUE;
  ExReleaseFastMutex(&Dp->Lock);
  GpuLog('I', RKG_DP_LOG " video on: %lux%lu, clock %lu kHz, %lu x %lu, encoding %lu at %lu bit, vsc %lu, "
         "%lu.%lu bytes per tu, init threshold %lu",
         Timing->HActive, Timing->VActive, Timing->ClockKhz, Dp->Lanes, Dp->Rate, effective.Encoding, effective.Bpc,
         effective.Vsc, regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.InitThreshold);
  return STATUS_SUCCESS;
}

// ---- 音频与 SDP 寄存器组 --------------------------------------------------------------------------------------------
// 音频输入固定为 SPDIF（SPDIF_TX2）、2 声道、16 位：DPTX 的 I2S 口要求 512×fs 外部时钟与 IEC 60958 控制位（TRM 第 9.3.6.1 节
// Fig. 65-2），而 SPDIF_TX2 硬件自带 512×fs 与 IEC 60958 封装并直接吃 16 位立体声 PCM（与官方 Linux BSP 相同，见
// docs/usbc-dp/output/audio/design.md）。
#define RKG_DP_AUD_CHANNELS  2u
#define RKG_DP_AUD_WIDTH     16u

// 掩码写并读回核对：只比掩码内的位。SDP 寄存器组（0x600 起）不经过这里：参考驱动只写不读，
// 本模块按只写寄存器处理（docs/external/dw-dp/README.md）。
static VOID
RkgDpUpdateCheck (_In_ RKG_DP *Dp, _In_ ULONG Offset, _In_ ULONG Mask, _In_ ULONG Value)
{
  ULONG back;

  RkgDpUpdate(Dp, Offset, Mask, Value);
  back = RkgDpRead(Dp, Offset);
  if ((back & Mask) != (Value & Mask)) {
    GpuLog('W', RKG_DP_LOG " register 0x%03lx: wrote 0x%08lx with mask 0x%08lx, read back 0x%08lx",
           Offset, Value & Mask, Mask, back);
  }
}

// 写一组 SDP 并置使能位。先清这一组在两个控制寄存器里的使能位，再写 9 个字，最后按参数置位：自动模式下控制器会在
// 竖消隐里取这一组发送，边写边发会混进半旧的内容（TRM 第 9.3.9 节要求改写之前先关该组）。寄存器组本身只写不读；
// 两个控制寄存器仍写后读回核对。调用方持 Dp->Lock，控制器已上电，Bank 不大于 2。
static VOID
RkgDpSdpBankWrite (_In_ RKG_DP *Dp, _In_ uint32_t Bank, _In_reads_(RKG_DP_SDP_BANK_WORDS) const uint32_t *Words,
                   _In_ uint32_t Vertical, _In_ uint32_t Horizontal)
{
  ULONG enable = RkgDpCalcSdpEnableBit(Bank);
  uint32_t index;

  RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_VERTICAL_CTRL, enable, 0);
  RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_HORIZONTAL_CTRL, enable, 0);
  for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
    RkgDpWrite(Dp, RKG_DP_REG_SDP_BANK + (Bank * RKG_DP_SDP_BANK_WORDS + index) * 4u, Words[index]);
  }
  if (Vertical != 0) {
    RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_VERTICAL_CTRL, enable, enable);
  }
  if (Horizontal != 0) {
    RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_HORIZONTAL_CTRL, enable, enable);
  }
}

// 写一组 SDP。Bank 只收 0～2，其余按参数错拒绝。PASSIVE，自己持 Dp->Lock；调用方不得持 Disp->Lock。
_Use_decl_annotations_
NTSTATUS
RkgDpSdpWrite (RKG_DP *Dp, ULONG Bank, const uint32_t *Words, ULONG Vertical, ULONG Horizontal)
{
  if (Dp == NULL || Words == NULL) {
    GpuLog('E', RKG_DP_LOG " sdp write rejected: controller %s, the nine words %s", (Dp != NULL) ? "set" : "missing",
           (Words != NULL) ? "set" : "missing");
    return STATUS_INVALID_PARAMETER;
  }
  if (Bank >= RKG_DP_SDP_BANK_COUNT) {
    GpuLog('E', RKG_DP_LOG " sdp write rejected: bank %lu is not 0 to %u", Bank, RKG_DP_SDP_BANK_COUNT - 1u);
    return STATUS_INVALID_PARAMETER;
  }
  ExAcquireFastMutex(&Dp->Lock);
  if (!Dp->Powered) {
    ExReleaseFastMutex(&Dp->Lock);
    GpuLog('E', RKG_DP_LOG " sdp write rejected: the controller is not powered (bank %lu)", Bank);
    return STATUS_DEVICE_NOT_READY;
  }
  RkgDpSdpBankWrite(Dp, (uint32_t)Bank, Words, (Vertical != 0) ? 1u : 0u, (Horizontal != 0) ? 1u : 0u);
  ExReleaseFastMutex(&Dp->Lock);
  return STATUS_SUCCESS;
}

// 清一组 SDP 在两个控制寄存器里的使能位。寄存器组的内容不擦：重新置位之前会整组重写。
_Use_decl_annotations_
NTSTATUS
RkgDpSdpDisable (RKG_DP *Dp, ULONG Bank)
{
  ULONG enable;

  if (Dp == NULL) {
    GpuLog('E', RKG_DP_LOG " sdp disable rejected: the controller is missing");
    return STATUS_INVALID_PARAMETER;
  }
  if (Bank >= RKG_DP_SDP_BANK_COUNT) {
    GpuLog('E', RKG_DP_LOG " sdp disable rejected: bank %lu is not 0 to %u", Bank, RKG_DP_SDP_BANK_COUNT - 1u);
    return STATUS_INVALID_PARAMETER;
  }
  enable = RkgDpCalcSdpEnableBit((uint32_t)Bank);
  ExAcquireFastMutex(&Dp->Lock);
  if (!Dp->Powered) {
    ExReleaseFastMutex(&Dp->Lock);
    GpuLog('E', RKG_DP_LOG " sdp disable rejected: the controller is not powered (bank %lu)", Bank);
    return STATUS_DEVICE_NOT_READY;
  }
  RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_VERTICAL_CTRL, enable, 0);
  RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_HORIZONTAL_CTRL, enable, 0);
  ExReleaseFastMutex(&Dp->Lock);
  return STATUS_SUCCESS;
}

// 按固定格式打开音频输入：AUD_CONFIG1 的四个字段（2 声道、16 位、SPDIF 输入），竖消隐的时间戳与音频流 SDP、横消隐的
// 音频流 SDP，再把音频信息帧写进组 0、只在竖消隐发。时间戳版本号（bit29:24）不在掩码里，保持复位值 0x12；
// AUDIO_PACKET_ID、AUDIO_MUTE 与 HBR_MODE_ENABLE 同样不动。组 1 是 VSC SDP，由开视频流时写；组 2 是 HDR 静态
// 元数据，留给 HDR 一侧。
// 次序照瑞芯微驱动的 dw_dp_audio_hw_params + dw_dp_audio_startup + dw_dp_audio_infoframe_send。返回时 AudConfig1（非空）是读回值。
_Use_decl_annotations_
NTSTATUS
RkgDpAudioEnable (RKG_DP *Dp, ULONG *AudConfig1)
{
  uint32_t words[RKG_DP_SDP_BANK_WORDS];
  uint32_t value = 0;
  uint32_t mask = 0;

  if (AudConfig1 != NULL) {
    *AudConfig1 = 0;
  }
  if (Dp == NULL) {
    GpuLog('E', RKG_DP_LOG " audio enable rejected: the controller is missing");
    return STATUS_INVALID_PARAMETER;
  }
  if (RkgDpCalcAudConfig1(RKG_DP_AUD_CHANNELS, RKG_DP_AUD_WIDTH, 1u, &value, &mask) == 0) {
    // 防御：固定格式（2 声道、16 位）在算式的合法范围内，走到了这里说明常量与算式不一致。
    GpuLog('E', RKG_DP_LOG " audio enable rejected: %lu channel(s) at %lu bit is not a valid aud_config1 setting",
           RKG_DP_AUD_CHANNELS, RKG_DP_AUD_WIDTH);
    return STATUS_INVALID_PARAMETER;
  }
  ExAcquireFastMutex(&Dp->Lock);
  if (!Dp->Powered) {
    ExReleaseFastMutex(&Dp->Lock);
    GpuLog('E', RKG_DP_LOG " audio enable rejected: the controller is not powered");
    return STATUS_DEVICE_NOT_READY;
  }
  // 音频接口切换的时钟门控照上游 dw_dp_audio_hw_params（AFMT_SPDIF 分支）：写 AUD_CONFIG1 前先打开 spdif_clk 与
  // i2s_clk 的门控并等切换落定，随后只关 i2s_clk；SPDIF 模式下 spdif_clk 必须保持打开，否则显示器端收不到音频。
  if (Dp->Cru != NULL) {
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_GATE_CON57, RKG_DP_CRU_AUD_SPDIF_GATES, 0);
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_GATE_CON56, RKG_DP_CRU_AUD_I2S_GATES, 0);
  }
  RkgDpUpdateCheck(Dp, RKG_DP_REG_AUD_CONFIG1, mask, value);
  if (Dp->Cru != NULL) {
    KeStallExecutionProcessor(RKG_DP_AUD_INF_SWITCH_US);
    RkgDpBlockWriteMasked(Dp->Cru, RKG_DP_CRU_GATE_CON56, RKG_DP_CRU_AUD_I2S_GATES, RKG_DP_CRU_AUD_I2S_GATES);
  }
  // 接口切换后脉冲一次 AUDIO_SAMPLER_RESET（SOFT_RESET_CTRL bit3）清空音频 FIFO，防止旧接口残留状态滞留。
  RkgDpUpdate(Dp, RKG_DP_REG_SOFT_RESET_CTRL, RKG_DP_SOFT_RESET_AUDIO_SAMPLER, RKG_DP_SOFT_RESET_AUDIO_SAMPLER);
  KeStallExecutionProcessor(RKG_DP_AUD_INF_SWITCH_US);
  RkgDpUpdate(Dp, RKG_DP_REG_SOFT_RESET_CTRL, RKG_DP_SOFT_RESET_AUDIO_SAMPLER, 0);
  RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_VERTICAL_CTRL, RKG_DP_SDP_EN_AUDIO_STREAM | RKG_DP_SDP_EN_AUDIO_TIMESTAMP,
                   RKG_DP_SDP_EN_AUDIO_STREAM | RKG_DP_SDP_EN_AUDIO_TIMESTAMP);
  RkgDpUpdateCheck(Dp, RKG_DP_REG_SDP_HORIZONTAL_CTRL, RKG_DP_SDP_EN_AUDIO_STREAM, RKG_DP_SDP_EN_AUDIO_STREAM);
  RkgDpCalcAudioInfoframeSdp(RKG_DP_AUD_CHANNELS, words);
  RkgDpSdpBankWrite(Dp, RKG_DP_SDP_BANK_AUDIO, words, 1, 0);
  Dp->AudioOn = TRUE;
  if (AudConfig1 != NULL) {
    *AudConfig1 = RkgDpRead(Dp, RKG_DP_REG_AUD_CONFIG1);
  }
  ExReleaseFastMutex(&Dp->Lock);
  return STATUS_SUCCESS;
}

// 写组 2：HDR 静态元数据 SDP，只在竖消隐发。Frame 是 30 字节的 DRM 静态元数据信息帧（RkgDispHdmiQpDrmFrame 造的），
// 打包见 RkgDpCalcHdrSdp；序号由调用方记（RkgDpHdrSdpSet 只管这一段硬件）。写失败时组 2 的使能位已被清掉（
// RkgDpSdpWrite 先清后写、写失败不会置回），HdrSdpOn 保持 FALSE。
_Use_decl_annotations_
NTSTATUS
RkgDpHdrSdpSet (RKG_DP *Dp, const uint8_t *Frame)
{
  uint32_t words[RKG_DP_SDP_BANK_WORDS];
  NTSTATUS status;

  if (Dp == NULL || Frame == NULL) {
    GpuLog('E', RKG_DP_LOG " hdr sdp write rejected: controller %s, the 30 byte infoframe %s", (Dp != NULL) ? "set" : "missing",
           (Frame != NULL) ? "set" : "missing");
    return STATUS_INVALID_PARAMETER;
  }
  if (RkgDpCalcHdrSdp(Frame, words) == 0) {
    // 防御：Frame 非空时打包不会失败，走到了这里说明常量的用法与 RkgDpCalcHdrSdp 不一致。
    GpuLog('E', RKG_DP_LOG " hdr sdp write rejected: the payload could not be packed");
    return STATUS_INVALID_PARAMETER;
  }
  status = RkgDpSdpWrite(Dp, RKG_DP_SDP_BANK_HDR, words, 1, 0);
  if (!NT_SUCCESS(status)) {
    return status;
  }
  ExAcquireFastMutex(&Dp->Lock);
  Dp->HdrSdpOn = TRUE;
  ExReleaseFastMutex(&Dp->Lock);
  return STATUS_SUCCESS;
}

// 停组 2：清它在两个控制寄存器里的使能位。寄存器组的内容不擦：下一次写会整组重写。
_Use_decl_annotations_
VOID
RkgDpHdrSdpOff (RKG_DP *Dp)
{
  if (Dp == NULL) {
    return;
  }
  (VOID)RkgDpSdpDisable(Dp, RKG_DP_SDP_BANK_HDR);
  ExAcquireFastMutex(&Dp->Lock);
  Dp->HdrSdpOn = FALSE;
  ExReleaseFastMutex(&Dp->Lock);
}

// 关输出：关视频流；显示器还在时让它进 D3；关发送，组合 PHY 的 DP 侧下电；控制器软复位后重做基本设置。
// 不访问 VOP2：视频端口的待机与接口位由显示目标一侧负责，次序是先停视频端口再调这里。
_Use_decl_annotations_
VOID
RkgDpOutputOff (RKG_DP *Dp, BOOLEAN SinkPresent)
{
  UCHAR power = RKG_DP_DPCD_POWER_D3;

  if (!Dp->Powered) {
    // 控制器已下电不等于组合 PHY 一定已下电（例如上一次收尾在半路失败）：这里不写控制器寄存器，只按记录
    // 把连接器一侧关掉并清 PhyOn。组合 PHY 的调用不持 Dp->Lock。
    if (Dp->PhyOn) {
      (VOID)RkgDpPhyPower(Dp, FALSE);
    }
    return;
  }
  RkgDpUpdate(Dp, RKG_DP_REG_VSAMPLE_CTRL, RKG_DP_VSAMPLE_STREAM_ENABLE, 0);
  if (SinkPresent && Dp->PhyOn) {
    (VOID)RkgDpDpcdWrite(Dp, RKG_DP_DPCD_SET_POWER, &power, 1);
  }
  RkgDpUpdate(Dp, RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_XMIT_MASK, 0);
  (VOID)RkgDpPhyPower(Dp, FALSE);

  ExAcquireFastMutex(&Dp->Lock);
  RkgDpUpdate(Dp, RKG_DP_REG_SOFT_RESET_CTRL, RKG_DP_SOFT_RESET_CONTROLLER, RKG_DP_SOFT_RESET_CONTROLLER);
  KeStallExecutionProcessor(10);
  RkgDpUpdate(Dp, RKG_DP_REG_SOFT_RESET_CTRL, RKG_DP_SOFT_RESET_CONTROLLER, 0);
  RkgDpInitController(Dp);
  Dp->Trained = FALSE;
  Dp->StreamOn = FALSE;
  // 软复位已把音频配置与 SDP 寄存器组清掉（复位值），组 1 的 VSC 与组 2 的 HDR 静态元数据也一并停发；记录一并清：
  // 下一次开视频流之后要重写。
  Dp->AudioOn = FALSE;
  Dp->HdrSdpOn = FALSE;
  ExReleaseFastMutex(&Dp->Lock);
  GpuLog('I', RKG_DP_LOG " output off (sink present %d)", SinkPresent);
}

// ---- 链路守护 -------------------------------------------------------------------------------------------------------
// 收到 IRQ_HPD 时、以及链路训练通过后每秒调一次：读 SINK_COUNT、服务中断向量与链路状态。
//   转接头后面的显示器没了：SinkGone 置 TRUE，调用方按拔出处理。
//   服务中断向量非 0：写回清除并写日志。
//   时钟恢复、通道均衡或通道间对齐不再满足：按当前模式的像素时钟重新训练，视频流保持打开。重训沿用上一次
//     训练通过的速率；失败时返回值保留失败状态，Result 带回阶段与状态码，由显示目标决定是否断开。
// 系统的 Type-C 通知里没有 IRQ_HPD，每秒一次的读保证链路丢失后最迟 1 s 内重训。链路状态的 bit7
// （LINK_STATUS_UPDATED）只是寄存器组更新标志，不参与健康判断。
_Use_decl_annotations_
NTSTATUS
RkgDpWatch (RKG_DP *Dp, BOOLEAN *SinkGone, RKG_DP_WATCH_RESULT *Result)
{
  UCHAR buffer[RKG_DP_DPCD_LINK_STATUS_SIZE];
  ULONG retrainRate;
  NTSTATUS status;

  *SinkGone = FALSE;
  RtlZeroMemory(Result, sizeof(*Result));
  if (!Dp->Powered || !Dp->Trained) {
    return STATUS_SUCCESS;
  }
  // 0x200 SINK_COUNT、0x201 服务中断向量、0x202～0x205 链路状态的前四个字节。
  status = RkgDpDpcdRead(Dp, RKG_DP_DPCD_SINK_COUNT, buffer, sizeof(buffer));
  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (Dp->Caps.IsBranch != 0 && RkgDpCalcSinkCount(buffer[0]) == 0) {
    GpuLog('I', RKG_DP_LOG " watch: display behind the adapter is gone (sink_count 0x%02x)", buffer[0]);
    *SinkGone = TRUE;
    return STATUS_SUCCESS;
  }
  if (buffer[1] != 0) {
    GpuLog('I', RKG_DP_LOG " watch: device service irq vector 0x%02x, cleared", buffer[1]);
    (VOID)RkgDpDpcdWrite(Dp, RKG_DP_DPCD_SERVICE_IRQ, &buffer[1], 1);
  }
  if (RkgDpCalcChannelEqOk(&buffer[2], Dp->Lanes) != 0) {
    return STATUS_SUCCESS;
  }
  Result->LinkLost = 1u;
  Result->SinceTrainMs = RkgDpCalcElapsedMs100ns(Dp->LastTrainOk100ns, GpuNow100ns());
  Dp->Retrains++;
  GpuLog('W', RKG_DP_LOG " watch: link lost (status %02x %02x %02x, %lu ms since last training), retraining",
         buffer[2], buffer[3], buffer[4], Result->SinceTrainMs);
  retrainRate = RkgDpCalcRetrainStartRate(Dp->Rate, Dp->MaxRate);
  status = RkgDpLinkTrainCore(Dp, (Dp->Timing.ClockKhz != 0) ? Dp->Timing.ClockKhz : 1u, Dp->Timing.Encoding,
                              Dp->Timing.Bpc, retrainRate);
  Result->Retrained = 1u;
  if (!NT_SUCCESS(status)) {
    Result->TrainStage = Dp->TrainFailStage;
    Result->TrainStatus = (uint32_t)Dp->TrainFailStatus;
  }
  return status;
}
