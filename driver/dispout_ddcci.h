// dispout_ddcci.h：显示器 DDC/CI 传输的纯函数与常量——目标号、地址参数与长度的核对，地址与数据字节的
// SDA 位序列生成，应答判读，以及设备自报长度的换算。
// 文档：DSP-MON-DDCCI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 为什么放纯头：位序列与应答判读只是位操作，放本头就能在电脑上逐位核对（test/hosttest_ddcci.c）；
// 引脚切换与位操作收发要读写 IOC、GPIO 与 I2CM 寄存器，放在 dispout_ddcci.c。
// 外部规则与寄存器见 docs/display/monitors/ddc-ci/platform.md，切换序列与错误码见同目录 design.md。
// 本头不包含 ntddk.h、rk3588gpu.h，可被主机自测直接包含；执行入口原型在末尾的 _NTDDK_ 段。
#pragma once

#include "dispout_regs.h"   // uint32_t/uint8_t 与端口号

// ---- 地址与长度 -----------------------------------------------------------------------------------------------------
// DDC/CI 的七位地址是 0x37（八位写 0x6E、读 0x6F）。总线上只发这一个地址；HDCP（七位 0x3A，八位 0x74/0x75）
// 与 EDID（七位 0x50，八位 0xA0/0xA1）都拒绝。
#define RKG_DISP_DDCCI_ADDR            0x37u
// 两个 I2C DDI 的地址参数虽名为 SevenBitI2CAddress，WDK 文档规定写 DDI 必须服务 0x6E、读 DDI 必须服务 0x6F，
// 即带方向位的八位写法；dispmprt.h 的 DXGK_I2C_ADDRESS_MCCS 也是 0x6E。系统实际在写 DDI 上送 0x6E。
#define RKG_DISP_DDCCI_ADDR8_WRITE     0x6Eu
#define RKG_DISP_DDCCI_ADDR8_READ      0x6Fu
// 地址参数不是 MCCS 时 RkgDispCalcDdcciBusAddr 的返回值；七位地址只有 0～0x7F，不会与它相同。
#define RKG_DISP_DDCCI_ADDR_NONE       0xFFFFFFFFu
#define RKG_DISP_DDCCI_MAX_WRITE       64u
#define RKG_DISP_DDCCI_MAX_READ        64u

// 一笔事务的应答按字节记：0 = 地址字节，1～Len = 数据字节；0 = 应答，1 = 无应答。
#define RKG_DISP_DDCCI_ACK_ALL         0xFFFFFFFFu

// 设备自报长度：第二字节的低七位是"第二字节之后还要送几个字节减一"，总字节数 = 3 + 低七位。
#define RKG_DISP_DDCCI_DEVICE_LEN_BASE 3u

// 失败结果（日志去重的键）。0 是成功，不写失败行。
#define RKG_DISP_DDCCI_RES_OK          0u
#define RKG_DISP_DDCCI_RES_ADDR        1u   // 地址阶段无应答
#define RKG_DISP_DDCCI_RES_DATA        2u   // 数据阶段无应答
#define RKG_DISP_DDCCI_RES_TIMEOUT     3u   // 时钟拉伸或单字节超时
#define RKG_DISP_DDCCI_RES_BUDGET      4u   // 整笔事务超过 500 ms
#define RKG_DISP_DDCCI_RES_PARAM       5u   // 目标号、地址、长度或缓冲不合格
#define RKG_DISP_DDCCI_RES_PORT        6u   // 目标号越界或目标未接显示器
#define RKG_DISP_DDCCI_RES_MMAP        7u   // IOC、GPIO 或 SYS_GRF 窗口没映射上
#define RKG_DISP_DDCCI_RES_MUX         8u   // 复用字段没有读回成预期的功能号
#define RKG_DISP_DDCCI_RES_COUNT       9u

// 目标号只取 0 或 1。
static __inline uint32_t
RkgDispCalcDdcciPortOk (uint32_t Port)
{
  return (Port < RKG_DISP_PORT_COUNT) ? 1u : 0u;
}

// DDI 地址参数换成总线上的七位地址：MCCS 的八位写法 0x6E、0x6F 与七位写法 0x37 都换成 0x37，其余回
// RKG_DISP_DDCCI_ADDR_NONE。两种八位写法在写、读两个 DDI 上都受理，总线上的方向位只由所调的 DDI 决定：
// 文档只写了写 DDI 送 0x6E、读 DDI 送 0x6F，系统在读 DDI 上是否也送 0x6E 尚无开发板读数，两者都受理可免
// 一次因方向位不同而拒绝。七位写法 0x37 按参数名受理；它作为八位写法时指七位 0x1B 的读，DDC 上没有该设备。
static __inline uint32_t
RkgDispCalcDdcciBusAddr (uint32_t DdiAddr)
{
  if (DdiAddr == RKG_DISP_DDCCI_ADDR8_WRITE || DdiAddr == RKG_DISP_DDCCI_ADDR8_READ ||
      DdiAddr == RKG_DISP_DDCCI_ADDR) {
    return RKG_DISP_DDCCI_ADDR;
  }
  return RKG_DISP_DDCCI_ADDR_NONE;
}

// DDI 地址参数是否指 MCCS（0x6E、0x6F 或 0x37）。
static __inline uint32_t
RkgDispCalcDdcciAddrOk (uint32_t DdiAddr)
{
  return (RkgDispCalcDdcciBusAddr(DdiAddr) != RKG_DISP_DDCCI_ADDR_NONE) ? 1u : 0u;
}

// 写长度 1～64。
static __inline uint32_t
RkgDispCalcDdcciWriteLenOk (uint32_t Len)
{
  return (Len >= 1u && Len <= RKG_DISP_DDCCI_MAX_WRITE) ? 1u : 0u;
}

// 读缓冲长度 0～64（0 表示只写，不读）。
static __inline uint32_t
RkgDispCalcDdcciReadLenOk (uint32_t Len)
{
  return (Len <= RKG_DISP_DDCCI_MAX_READ) ? 1u : 0u;
}

// 应答位：0 = 应答，1 = 无应答。
static __inline uint32_t
RkgDispCalcDdcciAckOk (uint32_t AckBit)
{
  return (AckBit == 0u) ? 1u : 0u;
}

// 第一个无应答的字节序号：0 = 地址字节，1～Len = 数据字节；全部应答返回 RKG_DISP_DDCCI_ACK_ALL。
// Ack 至少有 Len + 1 项。
static __inline uint32_t
RkgDispCalcDdcciFirstNack (const uint8_t *Ack, uint32_t Len)
{
  uint32_t I;

  if (Ack == NULL) {
    return RKG_DISP_DDCCI_ACK_ALL;
  }
  for (I = 0; I <= Len; I++) {
    if (Ack[I] != 0u) {
      return I;
    }
  }
  return RKG_DISP_DDCCI_ACK_ALL;
}

// 地址字节的 SDA 位序列：七位地址在前、方向位在后（0 = 写、1 = 读），高位在前，共 8 位。
// 返回写出的位数；Bits 为空或 MaxBits 小于 8 时返回 0。
static __inline uint32_t
RkgDispCalcDdcciAddrBits (uint32_t SevenBitAddr, uint32_t Read, uint8_t *Bits, uint32_t MaxBits)
{
  uint32_t V = ((SevenBitAddr & 0x7Fu) << 1) | ((Read != 0u) ? 1u : 0u);
  uint32_t I;

  if (Bits == NULL || MaxBits < 8u) {
    return 0u;
  }
  for (I = 0; I < 8u; I++) {
    Bits[I] = (uint8_t)((V >> (7u - I)) & 1u);
  }
  return 8u;
}

// 数据字节的 SDA 位序列：每字节 8 位、高位在前，不含应答位。返回写出的位数；缓冲不够时返回 0。
static __inline uint32_t
RkgDispCalcDdcciDataBits (const uint8_t *Data, uint32_t Len, uint8_t *Bits, uint32_t MaxBits)
{
  uint32_t I;
  uint32_t B;

  if (Data == NULL || Bits == NULL || Len > RKG_DISP_DDCCI_MAX_WRITE || MaxBits < Len * 8u) {
    return 0u;
  }
  for (I = 0; I < Len; I++) {
    for (B = 0; B < 8u; B++) {
      Bits[I * 8u + B] = (uint8_t)((Data[I] >> (7u - B)) & 1u);
    }
  }
  return Len * 8u;
}

// 一笔写事务的完整 SDA 位序列：地址字节（含写位 0）在前，随后每个数据字节 8 位，高位在前；不含应答位。
// 返回位数；缓冲不够时返回 0。
static __inline uint32_t
RkgDispCalcDdcciWriteBits (uint32_t SevenBitAddr, const uint8_t *Data, uint32_t Len,
                           uint8_t *Bits, uint32_t MaxBits)
{
  uint32_t N = RkgDispCalcDdcciAddrBits(SevenBitAddr, 0u, Bits, MaxBits);
  uint32_t M;

  if (N == 0u || Len == 0u) {
    return 0u;
  }
  M = RkgDispCalcDdcciDataBits(Data, Len, Bits + N, MaxBits - N);
  return (M == Len * 8u) ? (N + M) : 0u;
}

// 设备自报长度的总字节数：第二字节低七位加 3（第二字节之后还有低七位加 1 个字节）。
static __inline uint32_t
RkgDispCalcDdcciDeviceLength (uint32_t SecondByte)
{
  return RKG_DISP_DDCCI_DEVICE_LEN_BASE + (SecondByte & 0x7Fu);
}

// 读方向第 Index 个字节（从 0 数）收完之后主设备送什么：总共 Total 个字节，最后一个送 NACK（返回 0），其余送 ACK（返回 1）。
// I2C 规定主接收端在最后一个字节送 NACK 再发 STOP：送了 ACK 的从机会接着驱动下一字节，它的位是 0 时主设备放开 SDA
// 产生不了 STOP，SDA 留在低电平。设备自报的总长超过读缓冲时也按自报的总长读完（多出的字节读进丢弃区），
// 到最后一个字节才送 NACK。
static __inline uint32_t
RkgDispCalcDdcciReadAck (uint32_t Index, uint32_t Total)
{
  return (Index + 1u < Total) ? 1u : 0u;
}

// 总线清除（SDA 被从机拉住时）：主设备发至多 9 个 SCL 脉冲，SDA 放开后发 STOP。9 个脉冲足够让从机送完正在送的字节
// 并走到应答位。依据：docs/display/monitors/edid/platform.md 的"总线清除"一条（I2C 规范的 Bus clear）。
#define RKG_DISP_DDCCI_CLEAR_PULSES    9u
#define RKG_DISP_DDCCI_CLEAR_DONE      0u   // SDA 是高：发 STOP，结束
#define RKG_DISP_DDCCI_CLEAR_PULSE     1u   // SDA 是低、还没发满 9 个：再发一个 SCL 脉冲
#define RKG_DISP_DDCCI_CLEAR_STUCK     2u   // 发满 9 个 SDA 仍是低：放弃，写原因

// 已发 Pulses 个脉冲、此刻 SDA 电平为 SdaHigh 时的下一步。
static __inline uint32_t
RkgDispCalcDdcciBusClearStep (uint32_t Pulses, uint32_t SdaHigh)
{
  if (SdaHigh != 0u) {
    return RKG_DISP_DDCCI_CLEAR_DONE;
  }
  return (Pulses < RKG_DISP_DDCCI_CLEAR_PULSES) ? RKG_DISP_DDCCI_CLEAR_PULSE : RKG_DISP_DDCCI_CLEAR_STUCK;
}

// ---- 执行入口（只有驱动侧用；主机单测不包含这一段） ---------------------------------------------------------------
#ifdef _NTDDK_

// 一笔 DDC/CI 写：START、七位地址 + 写位、数据字节与应答、STOP。DdiAddr 是 DDI 的地址参数原值，
// 按 RkgDispCalcDdcciBusAddr 换成总线上的七位地址。PASSIVE，调用方不得持本口 DdcLock。
// 成功返回 STATUS_SUCCESS；地址无应答返回 STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST；数据阶段无应答或超时回
// STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA。其余拒绝见 design.md 的错误码表。
NTSTATUS RkgDispDdcciTransmit(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG DdiAddr,
                              _In_ ULONG Len, _In_reads_bytes_(Len) const UCHAR *Data);

// 一笔 DDC/CI 读：START、七位地址 + 读位、接收数据与应答、STOP。DdiAddr 同写。Flags 非 0 按设备自报长度处理：
// 先收两字节，第二字节低七位算出总长，缓冲不够返回 STATUS_BUFFER_TOO_SMALL。其余返回码同写。
// PASSIVE，调用方不得持本口 DdcLock。
NTSTATUS RkgDispDdcciReceive(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG DdiAddr,
                             _In_ ULONG Flags, _In_ ULONG Len, _Out_writes_bytes_(Len) UCHAR *Data);

#endif // _NTDDK_
