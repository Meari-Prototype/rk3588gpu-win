// usbc_calc.h：连接器驱动的纯函数——ACPI 资源的分类与缺项判定、FUSB302 寄存器的解码、插入与方向检测的判定、
// 日志环的追加与去重。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束：不引用 ntddk.h / wdf.h，内核（usbc/device.c、usbc/diag.c、usbc/fusb302.c）与主机单测
// （test/hosttest_usbc.c 的 DPA-TC-CONN-DEV 与 DPA-TC-CONN-MAP 组）编同一份；全部 static __inline，
// 只做判定、计数与内存内的抄写，不做任何 I/O。
// 资源描述符的三个入参对应 CM_PARTIAL_RESOURCE_DESCRIPTOR 的 Type、u.Connection.Class、u.Connection.Type；
// 数值取自 WDK 的 miniport.h（CmResourceType* 与 CM_RESOURCE_CONNECTION_*），device.c 用 C_ASSERT 核对两者一致。
// 本设备的资源按 connector/design.md 的"ACPI 节点"一节：I2cSerialBusV2、GpioInt、GpioIo{14}、GpioIo{20,21}、
// Memory32Fixed；ACPI 把它译成一条 I2C 连接、一条中断、两条 GPIO 连接、一块内存。
#pragma once

#include "usbc_ioctl.h"

// 描述符类型（CmResourceTypeInterrupt 等）
#define USBC_CM_TYPE_INTERRUPT           2u    // CmResourceTypeInterrupt：本设备的唯一中断来自 GpioInt
#define USBC_CM_TYPE_MEMORY              3u    // CmResourceTypeMemory
#define USBC_CM_TYPE_MEMORY_LARGE        7u    // CmResourceTypeMemoryLarge
#define USBC_CM_TYPE_CONNECTION          132u  // CmResourceTypeConnection

// 连接资源的 Class 与 Type
#define USBC_CM_CLASS_GPIO               1u    // CM_RESOURCE_CONNECTION_CLASS_GPIO
#define USBC_CM_CLASS_SERIAL             2u    // CM_RESOURCE_CONNECTION_CLASS_SERIAL
#define USBC_CM_TYPE_GPIO_IO             2u    // CM_RESOURCE_CONNECTION_TYPE_GPIO_IO
#define USBC_CM_TYPE_SERIAL_I2C          1u    // CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C
#define USBC_CM_TYPE_SERIAL_SPI          2u    // CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI：本设备不用，单测用来核对不误判

// 分类结果。数值用于循环与下标，UsbcResOther 之外的四个按顺序排列。
typedef enum _USBC_RES_KIND {
  UsbcResOther = 0,
  UsbcResI2c = 1,
  UsbcResGpioInterrupt = 2,
  UsbcResGpioOutput = 3,
  UsbcResMemory = 4,
  UsbcResKindCount = 5
} USBC_RES_KIND;

// 把一条描述符归到五类之一。Type 不是连接、中断、内存的，归 UsbcResOther。
static __inline USBC_RES_KIND
UsbcClassifyResource (unsigned int Type, unsigned int Class, unsigned int SubType)
{
  if (Type == USBC_CM_TYPE_CONNECTION) {
    if (Class == USBC_CM_CLASS_SERIAL && SubType == USBC_CM_TYPE_SERIAL_I2C) {
      return UsbcResI2c;
    }
    if (Class == USBC_CM_CLASS_GPIO && SubType == USBC_CM_TYPE_GPIO_IO) {
      return UsbcResGpioOutput;
    }
    return UsbcResOther;
  }
  if (Type == USBC_CM_TYPE_INTERRUPT) {
    return UsbcResGpioInterrupt;
  }
  if (Type == USBC_CM_TYPE_MEMORY || Type == USBC_CM_TYPE_MEMORY_LARGE) {
    return UsbcResMemory;
  }
  return UsbcResOther;
}

// 一条描述符计入 Counts，返回它归到哪一类。
static __inline USBC_RES_KIND
UsbcCountResource (USBC_RES_COUNTS *Counts, unsigned int Type, unsigned int Class, unsigned int SubType)
{
  USBC_RES_KIND kind = UsbcClassifyResource(Type, Class, SubType);
  switch (kind) {
  case UsbcResI2c:
    Counts->I2c++;
    break;
  case UsbcResGpioInterrupt:
    Counts->GpioInterrupt++;
    break;
  case UsbcResGpioOutput:
    Counts->GpioOutput++;
    break;
  case UsbcResMemory:
    Counts->Memory++;
    break;
  default:
    Counts->Other++;
    break;
  }
  return kind;
}

// 读一类资源的个数。
static __inline uint32_t
UsbcResourceCount (const USBC_RES_COUNTS *Counts, USBC_RES_KIND Kind)
{
  switch (Kind) {
  case UsbcResI2c:
    return Counts->I2c;
  case UsbcResGpioInterrupt:
    return Counts->GpioInterrupt;
  case UsbcResGpioOutput:
    return Counts->GpioOutput;
  case UsbcResMemory:
    return Counts->Memory;
  default:
    return Counts->Other;
  }
}

// 每一类资源至少要有的个数。GPIO 输出连接要两条：5V 开关一条、SBU 偏置一条（两条引脚）。
static __inline uint32_t
UsbcResourceRequired (USBC_RES_KIND Kind)
{
  switch (Kind) {
  case UsbcResI2c:
  case UsbcResGpioInterrupt:
  case UsbcResMemory:
    return 1;
  case UsbcResGpioOutput:
    return 2;
  default:
    return 0;
  }
}

// 一类资源对应的缺项位。
static __inline uint32_t
UsbcResourceMissingBit (USBC_RES_KIND Kind)
{
  switch (Kind) {
  case UsbcResI2c:
    return USBC_MISSING_I2C;
  case UsbcResGpioInterrupt:
    return USBC_MISSING_GPIOINT;
  case UsbcResGpioOutput:
    return USBC_MISSING_GPIOOUT;
  case UsbcResMemory:
    return USBC_MISSING_MEMORY;
  default:
    return 0;
  }
}

// 类的英文名，写日志与诊断输出用（程序输出用英文）。
static __inline const char *
UsbcResourceName (USBC_RES_KIND Kind)
{
  switch (Kind) {
  case UsbcResI2c:
    return "i2c";
  case UsbcResGpioInterrupt:
    return "gpio-int";
  case UsbcResGpioOutput:
    return "gpio-io";
  case UsbcResMemory:
    return "memory";
  default:
    return "other";
  }
}

// 缺项的位或：个数少于 UsbcResourceRequired 的类各占一位。四项都够时返回 0。
// 多出来的资源不算缺项：ACPI 可能给额外的描述符，本驱动只按需要取前几条。
static __inline uint32_t
UsbcMissingResources (const USBC_RES_COUNTS *Counts)
{
  uint32_t missing = 0;
  USBC_RES_KIND kind;

  for (kind = UsbcResI2c; kind <= UsbcResMemory; kind = (USBC_RES_KIND)(kind + 1)) {
    if (UsbcResourceCount(Counts, kind) < UsbcResourceRequired(kind)) {
      missing |= UsbcResourceMissingBit(kind);
    }
  }
  return missing;
}

// ---- FUSB302 寄存器 -------------------------------------------------------------------------------------------------
// 快照读的寄存器地址。0x05、0x0D 在 Linux 的寄存器定义里没有名字，本驱动只把它们的原值放进快照，不解码。
// 位与取值的含义见 docs/external/fusb302/README.md 的"寄存器"一节。
#define USBC_FUSB_REG_DEVICE_ID   0x01u
#define USBC_FUSB_REG_SWITCHES0   0x02u
#define USBC_FUSB_REG_SWITCHES1   0x03u
#define USBC_FUSB_REG_CONTROL0    0x06u
#define USBC_FUSB_REG_CONTROL2    0x08u
#define USBC_FUSB_REG_STATUS1A    0x3Du
#define USBC_FUSB_REG_INTERRUPTA  0x3Eu
#define USBC_FUSB_REG_INTERRUPTB  0x3Fu
#define USBC_FUSB_REG_STATUS0     0x40u
#define USBC_FUSB_REG_INTERRUPT   0x42u

// 快照第 Index 项对应的寄存器地址：前 15 项是 0x01～0x0F，之后 7 项是 0x3C～0x42。
// Index 越界时返回 0（0 不是有效的 FUSB302 寄存器，调用方按这个值停止）。
static __inline uint8_t
UsbcFusbRegisterAt (uint32_t Index)
{
  if (Index < USBC_FUSB_REG_FIRST_N) {
    return (uint8_t)(USBC_FUSB_REG_FIRST + Index);
  }
  if (Index < USBC_FUSB_REG_COUNT) {
    return (uint8_t)(USBC_FUSB_REG_SECOND + (Index - USBC_FUSB_REG_FIRST_N));
  }
  return 0;
}

// 读后清零的寄存器：两个中断寄存器与 INTERRUPT。快照读它们时，芯片里对应的位随之清掉，
// 因此同样的值只能看到一次。返回 1 表示该寄存器读后清零。
static __inline int
UsbcFusbRegClearedByRead (uint8_t Reg)
{
  if (Reg == USBC_FUSB_REG_INTERRUPTA || Reg == USBC_FUSB_REG_INTERRUPTB || Reg == USBC_FUSB_REG_INTERRUPT) {
    return 1;
  }
  return 0;
}

// 按寄存器地址解出快照里的解码字段，返回对应的一位 USBC_FUSB_DECODE_*；该地址不参与解码时返回 0。
// 只解字段，不解出名称：数值到英文名称的对照写在 tools/usbcdiag.ps1 的程序输出里。
static __inline uint32_t
UsbcFusbDecodeReg (uint8_t Reg, uint8_t Value, USBC_FUSB_DECODED *Decoded)
{
  switch (Reg) {
  case USBC_FUSB_REG_DEVICE_ID:
    Decoded->Id = Value;
    Decoded->Version = (uint32_t)(Value >> 4);           // bit7:4 版本
    Decoded->IdOk = (Decoded->Version == 8u) ? 1u : 0u;  // 本板实测 0x81：高 4 位为 8
    return USBC_FUSB_DECODE_DEVICE_ID;
  case USBC_FUSB_REG_SWITCHES0:
    Decoded->Cc1Pu = (uint32_t)((Value >> 6) & 0x1u);    // bit6 CC1_PU_EN
    Decoded->Cc2Pu = (uint32_t)((Value >> 7) & 0x1u);    // bit7 CC2_PU_EN
    Decoded->VconnCc1 = (uint32_t)((Value >> 4) & 0x1u); // bit4 VCONN_CC1
    Decoded->VconnCc2 = (uint32_t)((Value >> 5) & 0x1u); // bit5 VCONN_CC2
    Decoded->MeasCc1 = (uint32_t)((Value >> 2) & 0x1u);  // bit2 MEAS_CC1
    Decoded->MeasCc2 = (uint32_t)((Value >> 3) & 0x1u);  // bit3 MEAS_CC2
    Decoded->Cc1Pd = (uint32_t)(Value & 0x1u);           // bit0 CC1_PD_EN
    Decoded->Cc2Pd = (uint32_t)((Value >> 1) & 0x1u);    // bit1 CC2_PD_EN
    return USBC_FUSB_DECODE_SWITCHES0;
  case USBC_FUSB_REG_SWITCHES1:
    Decoded->PowerRole = (uint32_t)((Value >> 7) & 0x1u); // bit7 POWERROLE
    Decoded->SpecRev = (uint32_t)((Value >> 5) & 0x3u);   // bit6:5 SPECREV
    Decoded->DataRole = (uint32_t)((Value >> 4) & 0x1u);  // bit4 DATAROLE
    Decoded->AutoGcrc = (uint32_t)((Value >> 2) & 0x1u);  // bit2 AUTO_GCRC
    Decoded->TxCc1En = (uint32_t)(Value & 0x1u);          // bit0 TXCC1_EN
    Decoded->TxCc2En = (uint32_t)((Value >> 1) & 0x1u);   // bit1 TXCC2_EN
    return USBC_FUSB_DECODE_SWITCHES1;
  case USBC_FUSB_REG_CONTROL0:
    Decoded->HostCur = (uint32_t)((Value >> 2) & 0x3u);  // bit3:2 HOST_CUR：0 未定义、1 缺省、2 1.5 A、3 3.0 A
    Decoded->IntMask = (uint32_t)((Value >> 5) & 0x1u);  // bit5 INT_MASK
    Decoded->TxFlush = (uint32_t)((Value >> 6) & 0x1u);  // bit6 TX_FLUSH
    Decoded->TxStart = (uint32_t)(Value & 0x1u);         // bit0 TX_START
    return USBC_FUSB_DECODE_CONTROL0;
  case USBC_FUSB_REG_CONTROL2:
    Decoded->Mode = (uint32_t)((Value >> 1) & 0x3u);     // bit2:1 MODE：1 DRP、2 UFP、3 DFP、0 未定义
    Decoded->Toggle = (uint32_t)(Value & 0x1u);          // bit0 TOGGLE
    return USBC_FUSB_DECODE_CONTROL2;
  case USBC_FUSB_REG_STATUS0:
    Decoded->BcLevel = (uint32_t)(Value & 0x3u);         // bit1:0 BC_LVL：0 开路、1 缺省、2 1.5 A、3 3.0 A
    Decoded->Comp = (uint32_t)((Value >> 5) & 0x1u);     // bit5 COMP
    Decoded->VbusOk = (uint32_t)((Value >> 7) & 0x1u);   // bit7 VBUSOK
    return USBC_FUSB_DECODE_STATUS0;
  case USBC_FUSB_REG_STATUS1A:
    Decoded->TogSs = (uint32_t)((Value >> 3) & 0x7u);    // bit5:3 TOGSS：0 轮询中、1/2 CC1/CC2 发现、5/6 受电端、7 音频附件
    return USBC_FUSB_DECODE_STATUS1A;
  default:
    return 0;
  }
}

// ---- FUSB302 的中断、轮询与 CC 判别 ---------------------------------------------------------------------------------
// CC 检测写到的寄存器与位（PD 收发与角色控制用到的在 tcpci_calc.h）。位定义见 docs/external/fusb302/README.md
// 的"寄存器"一节。
// 写入只限这些地址：软复位、电源、控制、屏蔽、CC 开关与比较器阈值；不收发 PD、不写 FIFO。
#define USBC_FUSB_REG_MEASURE     0x04u
#define USBC_FUSB_REG_MASK        0x0Au
#define USBC_FUSB_REG_POWER       0x0Bu
#define USBC_FUSB_REG_RESET       0x0Cu
#define USBC_FUSB_REG_MASKA       0x0Eu
#define USBC_FUSB_REG_MASKB       0x0Fu

#define USBC_FUSB_RESET_SW_RESET          0x01u  // 0x0C bit0：整片复位到缺省值
#define USBC_FUSB_POWER_ALL               0x0Fu  // 0x0B bit3:0：四个块的电源全开
#define USBC_FUSB_CONTROL0_HOST_CUR_DEFAULT 0x04u // 0x06 bit3:2 = 01 缺省 USB 电流档；bit5 INT_MASK 保持 0
#define USBC_FUSB_CONTROL2_MODE_DFP       0x06u  // 0x08 bit2:1 = 11：只出 Rp
#define USBC_FUSB_CONTROL2_TOGGLE         0x01u  // 0x08 bit0：开始硬件轮询
#define USBC_FUSB_MASK_ALL                0xFFu  // 0x0A、0x0E、0x0F：全部屏蔽
#define USBC_FUSB_MASKA_TOGDONE           0x40u  // 0x0E bit6：硬件轮询有结果
#define USBC_FUSB_MASK_COMP_CHNG          0x20u  // 0x0A bit5：比较器结果变化（拔出）
#define USBC_FUSB_SWITCHES0_CC1_PU_EN     0x40u  // 0x02 bit6：在 CC1 上出 Rp
#define USBC_FUSB_SWITCHES0_CC2_PU_EN     0x80u  // 0x02 bit7：在 CC2 上出 Rp
#define USBC_FUSB_SWITCHES0_MEAS_CC1      0x04u  // 0x02 bit2：比较器接 CC1
#define USBC_FUSB_SWITCHES0_MEAS_CC2      0x08u  // 0x02 bit3：比较器接 CC2
#define USBC_FUSB_STATUS0_COMP            0x20u  // 0x40 bit5：CC 电压高于 MEASURE 的阈值
#define USBC_FUSB_MASK_BC_LVL             0x01u  // 0x42 bit0：CC 电压落进的档位变了（本端出 Rp 时不用这个档位）

// 缺省电流档的两个判别阈值，按 MDAC 计数：Rd 为 38（1638 mV）、Ra 为 4（210 mV），阈值按 (MDAC + 1) × 42 mV
// 换算（见 FUSB302 文档的"作为供电端判别对端"）。
// MEASURE 写 MDAC 的原值：38 写 0x26，4 写 0x04。三份参考实现都这样写：Linux 主线与瑞芯微内核的 fusb302.c
// 把阈值表里的 38、4、9、18、61 直接写进 MEASURE，UEFI 的 Fusb302Dxe 把 38、4 原样传入 Fusb302Write。
// Linux 的 fusb302_reg.h 把 MDAC 标在 bit7:2、bit1 标 MEAS_VBUS，但那些写入不按这个位置排，按它左移两位写出的
// 阈值在芯片上不成立：开发板实测写 0x98 读回 0x18，芯片不保存 bit7，留下的 0x18 是 MDAC 24（1050 mV），
// Ra 判别那一步的 0x10 是 MDAC 16（714 mV）。缺省电流的 Rp 经 Rd 约 408 mV，两次比较的 COMP 都是 0，Rd 被判成 Ra。
#define USBC_FUSB_MDAC_RD_DEFAULT  38u
#define USBC_FUSB_MDAC_RA_DEFAULT  4u

// 把 MDAC 计数换成写进 MEASURE 的值：原值，只清掉芯片不保存的 bit7（本板用到的 38、4 都在 7 位之内）。
static __inline uint8_t
UsbcFusbMeasureMdac (uint32_t Mdac)
{
  return (uint8_t)(Mdac & 0x7Fu);
}

// 插头方向。0 表示没有方向（未接、轮询中或音频附件）。
#define USBC_CC_NONE  0u
#define USBC_CC_CC1   1u
#define USBC_CC_CC2   2u

// TOGSS 给出的方向：1、2 是作为供电端在 CC1、CC2 上发现对端，5、6 是作为受电端发现对端；
// 0 是仍在轮询，7 是音频附件，3、4 未定义，这几种都没有方向。
static __inline uint32_t
UsbcCcDirectionFromTogSs (uint32_t TogSs)
{
  switch (TogSs) {
  case 1u:
  case 5u:
    return USBC_CC_CC1;
  case 2u:
  case 6u:
    return USBC_CC_CC2;
  default:
    return USBC_CC_NONE;
  }
}

// TOGSS 是否为"作为供电端发现对端"（1、2）。5、6 是本端出 Rd 时发现对端。
static __inline int
UsbcCcTogSsIsSource (uint32_t TogSs)
{
  return (TogSs == 1u || TogSs == 2u) ? 1 : 0;
}

// 方向的英文名，写日志与诊断输出用（程序输出用英文）。
static __inline const char *
UsbcCcDirectionName (uint32_t Direction)
{
  switch (Direction) {
  case USBC_CC_CC1:
    return "cc1";
  case USBC_CC_CC2:
    return "cc2";
  default:
    return "none";
  }
}

// 另一根 CC。Direction 为 USBC_CC_NONE 时返回 USBC_CC_NONE。
static __inline uint32_t
UsbcCcOtherDirection (uint32_t Direction)
{
  if (Direction == USBC_CC_CC1) {
    return USBC_CC_CC2;
  }
  if (Direction == USBC_CC_CC2) {
    return USBC_CC_CC1;
  }
  return USBC_CC_NONE;
}

// 作为供电端测一根 CC 时 SWITCHES0 的值：只打开这根 CC 的上拉与比较器输入，其余全关。
static __inline uint8_t
UsbcCcSourceSwitches0 (uint32_t Direction)
{
  if (Direction == USBC_CC_CC1) {
    return (uint8_t)(USBC_FUSB_SWITCHES0_CC1_PU_EN | USBC_FUSB_SWITCHES0_MEAS_CC1);
  }
  if (Direction == USBC_CC_CC2) {
    return (uint8_t)(USBC_FUSB_SWITCHES0_CC2_PU_EN | USBC_FUSB_SWITCHES0_MEAS_CC2);
  }
  return 0;
}

// ---- 交替模式：设方向要不要跳过 -------------------------------------------------------------------------------------
// 系统在设方向（TCPC_CONTROL）与开 5V 两处都会调设方向。方向没有变、组合 PHY 也已按这个方向初始化成功时，
// 第二次调用什么也不做：SBU 偏置、DP 授权与 PHY 的寄存器都不必重写。
// 三个条件都要成立才跳过：有对端（Attached）、记下的方向与这一次要设的方向相同（Recorded 与 Want 都是
// USBC_ORIENTATION_*，相等即同一方向）、组合 PHY 已按记下的方向设成功（Applied）。PHY 失败时 Applied 为 0，
// 这时第二次调用真的重设：纯 USB3 设备没有 DP 配置这一步顺带重试，不重设就只能重插才恢复 SuperSpeed。
static __inline int
UsbcAltOrientationMaySkip (uint32_t Attached, uint32_t Recorded, uint32_t Want, uint32_t Applied)
{
  return (Attached != 0 && Recorded == Want && Applied != 0) ? 1 : 0;
}

// 快照的 Raw 里三个读后清零的中断寄存器（0x3E、0x3F、0x42）的下标，按地址表的排法算得 17、18、21。
#define USBC_FUSB_IDX_INTERRUPTA  (USBC_FUSB_REG_INTERRUPTA - USBC_FUSB_REG_SECOND + USBC_FUSB_REG_FIRST_N)
#define USBC_FUSB_IDX_INTERRUPTB  (USBC_FUSB_REG_INTERRUPTB - USBC_FUSB_REG_SECOND + USBC_FUSB_REG_FIRST_N)
#define USBC_FUSB_IDX_INTERRUPT   (USBC_FUSB_REG_INTERRUPT - USBC_FUSB_REG_SECOND + USBC_FUSB_REG_FIRST_N)

// 快照是否读到了尚未处理的中断位：三个读后清零的中断寄存器里有非零值时，芯片里对应的位随之消失，
// 中断回调看不到这一次，诊断入口（usbc/alert.c 的 UsbcAlertFusbSnapshot）要在同一段 SpbLock 里把读到的值交给
// 告警处理。返回非零表示有，数值是哪几个寄存器（bit0 INTERRUPTA、bit1 INTERRUPTB、bit2 INTERRUPT），
// 只用于判断"有"与计数。
static __inline uint32_t
UsbcFusbPendingAlerts (uint32_t ValidMask, const uint8_t *Raw)
{
  uint32_t pending = 0;

  if ((ValidMask & (1u << USBC_FUSB_IDX_INTERRUPTA)) != 0 && Raw[USBC_FUSB_IDX_INTERRUPTA] != 0) {
    pending |= 1u;
  }
  if ((ValidMask & (1u << USBC_FUSB_IDX_INTERRUPTB)) != 0 && Raw[USBC_FUSB_IDX_INTERRUPTB] != 0) {
    pending |= 2u;
  }
  if ((ValidMask & (1u << USBC_FUSB_IDX_INTERRUPT)) != 0 && Raw[USBC_FUSB_IDX_INTERRUPT] != 0) {
    pending |= 4u;
  }
  return pending;
}

// ---- 中断建不起来时的定时轮询 ---------------------------------------------------------------------------------------
// 中断对象建不起来时，告警退到定时读 FUSB302 的中断寄存器：一次定时读与中断回调走同一个告警处理
// （usbc/alert.c 的 UsbcAlertDispatch），读的寄存器与处理的规则两边相同。这里只有三个判定：要不要退到轮询、
// 这一次到期要不要读、读完要不要继续下一轮。间隔固定，不随有没有对端变化。

// 定时轮询读一次中断寄存器的间隔。轮询发现插入的延迟不超过这个间隔的两倍（TOGDONE 置位到下一次读），
// 开发板判据"10 s 内记一次接上"对应的上限远高于此。
#define USBC_CC_POLL_TICK_MS  200u

// 建中断对象的结果是否要求退到定时轮询：中断对象不在手上（建失败或还没建）就退。
static __inline int
UsbcCcNeedsFallbackPolling (uint32_t AlertCreated)
{
  return (AlertCreated != 0) ? 0 : 1;
}

// 这一次定时器到期要不要读寄存器并运行检测状态机：仅在已退到轮询、I2C 目标已打开、定时器仍在 D0 期间
// 运行时读。三者缺一都跳过这一次：I2C 没开时读了也读不到。
static __inline int
UsbcCcPollTickRuns (uint32_t FallbackPolling, uint32_t SpbOpen, uint32_t TimerRun)
{
  return (FallbackPolling != 0 && SpbOpen != 0 && TimerRun != 0) ? 1 : 0;
}

// 这次读完之后要不要把定时器再装起来继续下一轮：退到轮询期间一直装着（I2C 没开也要装，等它打开之后
// 开始读），离开 D0（TimerRun 已被清 0）就停。
static __inline int
UsbcCcPollRearm (uint32_t FallbackPolling, uint32_t TimerRun)
{
  return (FallbackPolling != 0 && TimerRun != 0) ? 1 : 0;
}

// ---- 日志环 ---------------------------------------------------------------------------------------------------------
// 环的记账字段：下一次写入的下标、现有行数、写进环的行数、环满时被覆盖的行数。加锁由调用方负责。
typedef struct _USBC_LOG_HEAD {
  uint32_t Next;      // 下一次写入 Lines 的下标
  uint32_t Count;     // 环里现有的行数（最多 RingLines）
  uint32_t Seq;       // 写进环里的行数，也是最新一行的序号
  uint32_t Dropped;   // 环满时被覆盖的行数
} USBC_LOG_HEAD;

// UsbcLogAppend 的返回值
#define USBC_LOG_APPENDED  1  // 新增了一行
#define USBC_LOG_REPEATED  0  // 环里已有同文的一行，只把它的 Repeat 加 1

static __inline int
UsbcLogTextEquals (const char *Left, const char *Right)
{
  while (*Left == *Right) {
    if (*Left == 0) {
      return 1;
    }
    Left++;
    Right++;
  }
  return 0;
}

// 抄进固定长度的缓冲，末尾补 0；超长的部分截掉（UsbcLog 已把行文本限在 USBC_LOG_LINE_MAX 之内）。
static __inline void
UsbcLogTextCopy (char *Dest, uint32_t Size, const char *Source)
{
  uint32_t index = 0;

  while (index + 1 < Size && Source[index] != 0) {
    Dest[index] = Source[index];
    index++;
  }
  Dest[index] = 0;
}

// 往日志环里写一行，返回 USBC_LOG_APPENDED 或 USBC_LOG_REPEATED。环里任何位置已有文本相同的行时，只把那一行的
// Repeat 加 1，不新增行：同一原因只在第一次写出，中间夹了别的行也计到那一行。因此文本里不能有每次都变的数
// （例如第几次尝试），这类计数放在状态的计数器里。
// 调用方持有日志锁；Ms 是距驱动加载的毫秒数，只写进新增的行。
static __inline int
UsbcLogAppend (USBC_LOG_LINE *Lines, uint32_t RingLines, USBC_LOG_HEAD *Head, uint32_t Ms, const char *Text)
{
  uint32_t oldest = (Head->Next + RingLines - Head->Count) % RingLines;
  USBC_LOG_LINE *line;
  uint32_t index;

  for (index = 0; index < Head->Count; index++) {
    line = &Lines[(oldest + index) % RingLines];
    if (UsbcLogTextEquals(line->Text, Text)) {
      line->Repeat++;
      return USBC_LOG_REPEATED;
    }
  }

  line = &Lines[Head->Next];
  line->Seq = ++Head->Seq;
  line->Ms = Ms;
  line->Repeat = 0;
  UsbcLogTextCopy(line->Text, USBC_LOG_LINE_MAX, Text);

  Head->Next = (Head->Next + 1) % RingLines;
  if (Head->Count < RingLines) {
    Head->Count++;
  } else {
    Head->Dropped++;
  }
  return USBC_LOG_APPENDED;
}

// ---- 轨迹环 ---------------------------------------------------------------------------------------------------------
// 环的记账字段：下一次写入的下标、现有项数、写进环的项数、环满时被覆盖的项数。加锁由调用方负责。
// 与日志环的区别：不去重、项数固定为 256，每次写入都覆盖最旧的一项。
typedef struct _USBC_TRACE_HEAD {
  uint32_t Next;      // 下一次写入 Entries 的下标
  uint32_t Count;     // 环里现有的项数（最多 RingEntries）
  uint32_t Seq;       // 写进环里的项数，也是最新一项的序号
  uint32_t Dropped;   // 环满时被覆盖的项数
} USBC_TRACE_HEAD;

// 往轨迹环里写一项。返回 USBC_LOG_APPENDED 表示新增一项（环满时同时覆盖最旧的一项），
// 与日志环共用这两个返回值便于调用方忽略结果。Ms 是距驱动加载的毫秒数。
static __inline int
UsbcTraceAppend (USBC_TRACE_ENTRY *Entries, uint32_t RingEntries, USBC_TRACE_HEAD *Head, uint32_t Ms,
                 uint32_t Kind, uint32_t A, uint32_t B, uint32_t C, uint32_t D)
{
  USBC_TRACE_ENTRY *entry = &Entries[Head->Next];

  entry->Seq = ++Head->Seq;
  entry->Ms = Ms;
  entry->Kind = Kind;
  entry->A = A;
  entry->B = B;
  entry->C = C;
  entry->D = D;
  entry->Reserved = 0;

  Head->Next = (Head->Next + 1) % RingEntries;
  if (Head->Count < RingEntries) {
    Head->Count++;
  } else {
    Head->Dropped++;
  }
  return USBC_LOG_APPENDED;
}

// ---- 接入结论 -------------------------------------------------------------------------------------------------------
// 每次接上写一行结论：`connector 1: ready in <ms> ms (<要点>)` 或
// `connector 1: not ready: <步骤> <读数>`（usbc/altmode.c 的 UsbcConnectConclude）。ready 表示 DP 输出这条链路
// 已配置好；`not ready` 只说这一步没有走完，USB2 与供电不因此不可用。判断只在这里做，日志文本、诊断读回与
// 主机单测因此按同一份判定。
//
// 期限：产品指标是接上 3 秒内判断出连接是否正常。开发板实测一次接入：检测到 205408 ms、
// 方向 205571 ms（163 ms）、DP 进入 206005 ms（597 ms）、配置 206037 ms（629 ms）、输出打开 206358 ms（950 ms），
// 所以期限取 2000 ms，留出这一倍余量。
#define USBC_CONNECT_DEADLINE_MS  2000u

// 结论：ready 或 not ready
#define USBC_CONNECT_READY        1u
#define USBC_CONNECT_NOT_READY    2u

// 不是 ready 时停在哪一步
#define USBC_CONNECT_STEP_NONE         0u  // ready，或还没判
#define USBC_CONNECT_STEP_ORIENTATION  1u  // 组合 PHY 按插头方向初始化失败
#define USBC_CONNECT_STEP_DP_CONFIGURE 2u  // 进了 DP 交替模式，但没有完成配置
#define USBC_CONNECT_STEP_DP_ENTER     3u  // 期限到了，对端没有进入 DP 交替模式
#define USBC_CONNECT_STEP_DETACHED     4u  // 结论之前拔出

// 判定用的输入。接入期间从 Alt 与 Connect 取，拔出时 Detached 为 1。
typedef struct _USBC_CONNECT_INPUT {
  uint32_t OrientationFailed;  // 1 = 试过设方向且组合 PHY 失败
  uint32_t DpEntered;
  uint32_t DpConfigured;
  uint32_t Detached;
} USBC_CONNECT_INPUT;

// 从检测到结论的毫秒数。时间戳来自同一时钟，后一个小于前一个时按 0（回绕或换了实例）。
static __inline uint32_t
UsbcConnectElapsedMs (uint32_t StartMs, uint32_t NowMs)
{
  return (NowMs >= StartMs) ? (NowMs - StartMs) : 0u;
}

// ready 的条件：设方向没有失败，且 DP 已配置。输出打开不是必要条件：配置完成即认为链路可用，
// 系统随后才通知输出打开。
static __inline uint32_t
UsbcConnectOutcome (const USBC_CONNECT_INPUT *Input)
{
  if (Input->OrientationFailed != 0) {
    return USBC_CONNECT_NOT_READY;
  }
  return (Input->DpConfigured != 0) ? USBC_CONNECT_READY : USBC_CONNECT_NOT_READY;
}

// 停在哪一步。方向失败优先（后面的 DP 状态没有意义）；进了 DP 模式但没配置，报配置这一步；
// 没进 DP 模式时，先报拔出（结论之前就拔了），否则报对端没有进入交替模式。
static __inline uint32_t
UsbcConnectStep (const USBC_CONNECT_INPUT *Input)
{
  if (Input->OrientationFailed != 0) {
    return USBC_CONNECT_STEP_ORIENTATION;
  }
  if (Input->DpEntered != 0 && Input->DpConfigured == 0) {
    return USBC_CONNECT_STEP_DP_CONFIGURE;
  }
  if (Input->DpEntered == 0) {
    return (Input->Detached != 0) ? USBC_CONNECT_STEP_DETACHED : USBC_CONNECT_STEP_DP_ENTER;
  }
  return USBC_CONNECT_STEP_NONE;
}
