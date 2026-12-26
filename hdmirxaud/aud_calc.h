// aud_calc.h：输入音频驱动的纯函数与常量——资源核对、_DSD 解析、收尾等待的时限、录音桥引脚类别，
// 录音端点的包长度、帧数、静音时钟周期与 DMA 环形缓冲的几何，格式表跟随输入的目标列表，以及输入
// 电平的统计、判读与短时接收自检的常量。
// 文档：docs/hdmi-rx/capture/audio/design.md 的"输入音频驱动"与"录音端点"两节。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头只含标准整数类型与 static __inline 函数，不含任何内核头：内核一侧 aud_driver.c、aud_circuit.c 与
// aud_stream.c 经 aud.h 包含它，主机单测的共用头 test/hrx/hosttest_hrx.h 以相对路径直接包含（用例在
// test/hrx/test_audio.c 的 audio prepare、audio ep、audio level 与 audio format list 各节）。
//
// 录音流的两块内存（内核一侧的唯一使用者是 aud_stream.c）：
//   - ACX 的包（RtPacket）：音频引擎在 EvtAcxStreamAllocateRtPackets 给出包数（1 或 2）与
//     包大小，系统把包缓冲按页映射进用户态。DDI 要求 RtPacketBuffer 页对齐、字节数为整页
//     （nc-acxstreams-evt_acx_stream_allocate_rtpackets.md 的 Packets 参数）。本驱动按样例
//     StreamEngine.cpp 每包分配一块整页的非分页内存：两包时包 0 放在它那块的末尾、包 1 放在
//     它那块的开头，用户态的两段映射首尾相接；一包时包长向上取整到整页（acx-streaming.md：
//     一包的流按页对齐、整页长度分配，偏移为 0，系统把它连续映射两次）。几何由
//     AudCalcPacketAlloc 求出。
//   - DMA 的循环缓冲：固定 AUD_DMA_RING_BYTES 字节、周期 AUD_DMA_PERIOD_BYTES 字节，与包大小
//     无关。pl330dma 的传输程序按整周期循环（insn.c 的 BYTE_TO_BURST 与 _loop_cyclic：每个
//     周期整数个突发，突发 = 4 字节 × 8 = 32 字节；DMA 从环首重新开始），所以环与周期都取
//     32 的倍数且周期整除环。引擎的包大小常常不是 32 的倍数（44.1 kHz 10 ms = 1764 字节），
//     DMA 环因此不与包共用内存：每个 DMA 周期通知时，把环上新写入的字节复制进包缓冲
//     （AudCalcPacketRingPlan 求出复制的分段）。

#pragma once

// HRXA 的 _CRS 资源要求（acpi/gpu0-ssdt.asl 的 Device (HRXA)）：恰一块内存——I2S7_8CH 的寄存器
// 窗口 Memory32Fixed (ReadWrite, 0xFDDF8000, 0x00001000)——与恰一个中断（SPI 187，翻译后只记向量）。
// 不符时 EvtDevicePrepareHardware 写出取值并使设备启动失败。
#define AUD_I2S_BASE  0xFDDF8000ull   // 窗口基址
#define AUD_I2S_LEN   0x1000u         // 窗口长度

// AudCalcCheckResources 的结果
#define AUD_RES_OK          0u        // 合格
#define AUD_RES_BAD_COUNT   1u        // 内存或中断描述符不是恰一个
#define AUD_RES_BAD_WINDOW  2u        // 内存窗口的基址或长度与 HRXA 的 _CRS 不同

// 核对翻译后的资源：先核对描述符个数（内存与中断各恰一个），再核对唯一一块内存的基址与长度。
// MemBase 与 MemLen 取第一个内存描述符的值。
static __inline unsigned int
AudCalcCheckResources (unsigned int MemCount, unsigned int IrqCount, unsigned long long MemBase,
                       unsigned int MemLen)
{
  if (MemCount != 1u || IrqCount != 1u) {
    return AUD_RES_BAD_COUNT;
  }
  if (MemBase != AUD_I2S_BASE || MemLen != AUD_I2S_LEN) {
    return AUD_RES_BAD_WINDOW;
  }
  return AUD_RES_OK;
}

// ---- _DSD 的解析（HRXA 的设备属性）----
// 输出缓冲的布局取自 acpiioct.h 的 V1 结构（aud_driver.c 以 C_ASSERT 核对下面的常量与 SDK 一致）：
//   - 头 12 字节：Signature（'BoeA'）、Length（含头的总字节数）、Count（顶层参数个数）；
//   - 参数紧排，不对齐：Type（2 字节）、DataLength（2 字节）、数据；一个参数占
//     4 + max(4, DataLength) 字节（ACPI_METHOD_ARGUMENT_LENGTH）；包的数据就是成员参数的紧排。
//   - 整数的 DataLength 为 4 或 8：ACPI 2.0 起表里的整数是 64 位，开发板上 ACPI.sys 交来的
//     rockchip,rx 是 8 字节（开发板实测：type 0, length 8）。字符串的 DataLength 含结尾 0。
// 设备属性 _DSD 的形状（UEFI "_DSD Device Properties UUID"；判定次序照社区 acpiutil.cpp 的
// AcpiParseDsdAsDeviceProperties 与 AcpiDevicePropertiesQueryValue）：恰两个顶层参数——16 字节的
// UUID 缓冲与属性包；属性包的每个成员是 Package (2) { "键", 值 }，键是带结尾 0 的字符串。
// HRXA 的要求：rockchip,dma 是字符串 "DMA2"（I2S7 接在 DMAC2 上，按它打开 \DosDevices\DMA2），
// rockchip,rx 是 0..31 的整数（PL330 的外设请求上限，社区 pl330.h 的 PL330_MAX_PERI）。
#define AUD_DSD_DMA_NAME        "DMA2"
#define AUD_DSD_RX_REQUEST_MAX  32u

#define AUD_ACPI_OUTPUT_SIGNATURE     0x426F6541u  // 'BoeA'（ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE）
#define AUD_ACPI_OUTPUT_HEADER_BYTES  12u          // FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument)
#define AUD_ACPI_ARG_HEADER_BYTES     4u           // FIELD_OFFSET(ACPI_METHOD_ARGUMENT, Data)
#define AUD_ACPI_ARG_INTEGER          0u           // ACPI_METHOD_ARGUMENT_INTEGER
#define AUD_ACPI_ARG_STRING           1u           // ACPI_METHOD_ARGUMENT_STRING
#define AUD_ACPI_ARG_BUFFER           2u           // ACPI_METHOD_ARGUMENT_BUFFER
#define AUD_ACPI_ARG_PACKAGE          3u           // ACPI_METHOD_ARGUMENT_PACKAGE

// AudCalcParseDsd 的结果（AUD_DSD_RESULT.Why）
#define AUD_DSD_OK              0u   // 合格
#define AUD_DSD_BAD_HEADER      1u   // 缓冲不足 12 字节、签名不是 'BoeA'，或 Length 小于头或大于缓冲
#define AUD_DSD_BAD_COUNT       2u   // 顶层参数不是恰两个
#define AUD_DSD_BAD_UUID        3u   // 第一个参数不是设备属性的 UUID 缓冲（或越出缓冲）
#define AUD_DSD_BAD_PACKAGE     4u   // 第二个参数不是包（或越出缓冲）
#define AUD_DSD_BAD_ENTRY       5u   // 属性包的成员不是 { 带结尾 0 的字符串键, 值 } 的包（或越出所在的包）
#define AUD_DSD_BAD_DMA         6u   // rockchip,dma 不是字符串 "DMA2"
#define AUD_DSD_RX_NOT_INTEGER  7u   // rockchip,rx 不是 4 或 8 字节的整数
#define AUD_DSD_RX_TOO_WIDE     8u   // rockchip,rx 是 8 字节整数，取值超出 32 位
#define AUD_DSD_RX_OUT_OF_RANGE 9u   // rockchip,rx 不小于 AUD_DSD_RX_REQUEST_MAX
#define AUD_DSD_KEY_MISSING     10u  // 两个键缺一个或两个

// 解析结果。不合格时 Offset、Type、Length 指出问题所在（调用方原样写进日志）。
typedef struct {
  unsigned int       Why;         // AUD_DSD_*
  unsigned int       Offset;      // 出问题的参数在缓冲内的字节偏移（头不合格时为 0）
  unsigned int       Type;        // 该参数的 Type（头不合格时为头的 Signature）
  unsigned int       Length;      // 该参数的 DataLength（头不合格时为头的 Length，个数不合格时为 Count）
  unsigned long long Raw;         // rockchip,rx 的整数原值（读到整数时）
  char               DmaName[8];  // rockchip,dma 的值：合格时为 "DMA2"；不合格且是字符串时为前 7 个字符
                                  // （不可打印的字节换成 '?'），供日志
  unsigned int       RxRequest;   // rockchip,rx 的值（合格时）
  unsigned int       RxBytes;     // rockchip,rx 整数的字节数（4 或 8）
  unsigned int       HaveDma;     // 1 = 见到了 rockchip,dma 键
  unsigned int       HaveRx;      // 1 = 见到了 rockchip,rx 键
} AUD_DSD_RESULT;

// 按小端读 N 字节（N <= 8）
static __inline unsigned long long
AudCalcReadLe (const unsigned char *P, unsigned int N)
{
  unsigned long long v = 0;
  unsigned int       i;

  for (i = N; i > 0u; i--) {
    v = (v << 8) | P[i - 1u];
  }
  return v;
}

// 读 [Off, End) 内的一个参数：头与数据都落在区间内时回 1。头读得到时 Type 与 Len 总是给出
// （区间外的参数也写得出取值），Slot 为整个参数占的字节数（4 + max(4, DataLength)）。
static __inline int
AudCalcAcpiArg (const unsigned char *Buf, unsigned int Off, unsigned int End,
                unsigned int *Type, unsigned int *Len, unsigned int *Slot)
{
  *Type = 0u;
  *Len = 0u;
  *Slot = 0u;
  if (Off > End || End - Off < AUD_ACPI_ARG_HEADER_BYTES) {
    return 0;
  }
  *Type = (unsigned int)AudCalcReadLe(Buf + Off, 2u);
  *Len = (unsigned int)AudCalcReadLe(Buf + Off + 2u, 2u);
  *Slot = AUD_ACPI_ARG_HEADER_BYTES + (*Len > 4u ? *Len : 4u);
  return (End - Off - AUD_ACPI_ARG_HEADER_BYTES >= *Len) ? 1 : 0;
}

// 字符串参数的数据与 S 完全相同（DataLength = strlen(S) + 1，末字节为结尾 0）
static __inline int
AudCalcAcpiStrIs (const unsigned char *Data, unsigned int Len, const char *S)
{
  unsigned int i;

  for (i = 0u; S[i] != 0; i++) {
    if (i >= Len || Data[i] != (unsigned char)S[i]) {
      return 0;
    }
  }
  return (Len == i + 1u && Data[i] == 0u) ? 1 : 0;
}

// 解析 IOCTL_ACPI_EVAL_METHOD_EX 求 "_DSD" 得到的输出缓冲（BufBytes 为缓冲的分配长度）。
// 判定次序：头 → 个数 → UUID → 属性包 → 逐个成员（形状、键）→ 两个键的值 → 两个键都在。
// 未知的键跳过；同一个键出现多次时取第一次（acpiutil 的查找同样返回第一个）。回 R->Why。
static __inline unsigned int
AudCalcParseDsd (const unsigned char *Buf, unsigned int BufBytes, AUD_DSD_RESULT *R)
{
  // daffd814-6eba-4d8c-8a91-bc9bbf4aa301 按 ToUUID 的字节序（前三段小端）
  static const unsigned char kUuid[16] = { 0x14, 0xD8, 0xFF, 0xDA, 0xBA, 0x6E, 0x8C, 0x4D,
                                           0x8A, 0x91, 0xBC, 0x9B, 0xBF, 0x4A, 0xA3, 0x01 };
  const AUD_DSD_RESULT zero = { 0 };
  unsigned int end, off, type, len, slot, pkgEnd, eOff, eType, eLen, eSlot, eEnd;
  unsigned int kOff, kType, kLen, kSlot, vOff, vType, vLen, vSlot, i;
  const unsigned char *v;

  *R = zero;
  if (Buf == 0 || BufBytes < AUD_ACPI_OUTPUT_HEADER_BYTES) {
    R->Length = BufBytes;
    return R->Why = AUD_DSD_BAD_HEADER;
  }
  end = (unsigned int)AudCalcReadLe(Buf + 4u, 4u);
  if ((unsigned int)AudCalcReadLe(Buf, 4u) != AUD_ACPI_OUTPUT_SIGNATURE ||
      end < AUD_ACPI_OUTPUT_HEADER_BYTES || end > BufBytes) {
    R->Type = (unsigned int)AudCalcReadLe(Buf, 4u);
    R->Length = end;
    return R->Why = AUD_DSD_BAD_HEADER;
  }
  if ((unsigned int)AudCalcReadLe(Buf + 8u, 4u) != 2u) {
    R->Length = (unsigned int)AudCalcReadLe(Buf + 8u, 4u);
    return R->Why = AUD_DSD_BAD_COUNT;
  }

  // 第一个参数：设备属性的 UUID（16 字节缓冲）
  off = AUD_ACPI_OUTPUT_HEADER_BYTES;
  i = (unsigned int)AudCalcAcpiArg(Buf, off, end, &type, &len, &slot);
  R->Offset = off;
  R->Type = type;
  R->Length = len;
  if (i == 0u || type != AUD_ACPI_ARG_BUFFER || len != 16u) {
    return R->Why = AUD_DSD_BAD_UUID;
  }
  for (i = 0u; i < 16u; i++) {
    if (Buf[off + AUD_ACPI_ARG_HEADER_BYTES + i] != kUuid[i]) {
      return R->Why = AUD_DSD_BAD_UUID;
    }
  }

  // 第二个参数：属性包
  off += slot;
  i = (unsigned int)AudCalcAcpiArg(Buf, off, end, &type, &len, &slot);
  R->Offset = off;
  R->Type = type;
  R->Length = len;
  if (i == 0u || type != AUD_ACPI_ARG_PACKAGE) {
    return R->Why = AUD_DSD_BAD_PACKAGE;
  }
  pkgEnd = off + AUD_ACPI_ARG_HEADER_BYTES + len;

  // 逐个成员：Package { "键", 值 }，键与值都落在成员包之内
  for (eOff = off + AUD_ACPI_ARG_HEADER_BYTES; eOff < pkgEnd; eOff += eSlot) {
    i = (unsigned int)AudCalcAcpiArg(Buf, eOff, pkgEnd, &eType, &eLen, &eSlot);
    R->Offset = eOff;
    R->Type = eType;
    R->Length = eLen;
    if (i == 0u || eType != AUD_ACPI_ARG_PACKAGE) {
      return R->Why = AUD_DSD_BAD_ENTRY;
    }
    eEnd = eOff + AUD_ACPI_ARG_HEADER_BYTES + eLen;
    kOff = eOff + AUD_ACPI_ARG_HEADER_BYTES;
    i = (unsigned int)AudCalcAcpiArg(Buf, kOff, eEnd, &kType, &kLen, &kSlot);
    if (i == 0u || kType != AUD_ACPI_ARG_STRING || kLen == 0u ||
        Buf[kOff + AUD_ACPI_ARG_HEADER_BYTES + kLen - 1u] != 0u) {
      R->Offset = kOff;
      R->Type = kType;
      R->Length = kLen;
      return R->Why = AUD_DSD_BAD_ENTRY;
    }
    vOff = kOff + kSlot;
    i = (unsigned int)AudCalcAcpiArg(Buf, vOff, eEnd, &vType, &vLen, &vSlot);
    if (i == 0u) {
      R->Offset = vOff;
      R->Type = vType;
      R->Length = vLen;
      return R->Why = AUD_DSD_BAD_ENTRY;
    }
    v = Buf + vOff + AUD_ACPI_ARG_HEADER_BYTES;
    if (R->HaveDma == 0u && AudCalcAcpiStrIs(Buf + kOff + AUD_ACPI_ARG_HEADER_BYTES, kLen, "rockchip,dma")) {
      R->HaveDma = 1u;
      if (vType != AUD_ACPI_ARG_STRING || !AudCalcAcpiStrIs(v, vLen, AUD_DSD_DMA_NAME)) {
        if (vType == AUD_ACPI_ARG_STRING) {
          for (i = 0u; i < vLen && i < sizeof(R->DmaName) - 1u && v[i] != 0u; i++) {
            R->DmaName[i] = (v[i] >= 0x20u && v[i] <= 0x7Eu) ? (char)v[i] : '?';
          }
        }
        R->Offset = vOff;
        R->Type = vType;
        R->Length = vLen;
        return R->Why = AUD_DSD_BAD_DMA;
      }
      for (i = 0u; AUD_DSD_DMA_NAME[i] != 0; i++) {
        R->DmaName[i] = AUD_DSD_DMA_NAME[i];
      }
    } else if (R->HaveRx == 0u && AudCalcAcpiStrIs(Buf + kOff + AUD_ACPI_ARG_HEADER_BYTES, kLen, "rockchip,rx")) {
      R->HaveRx = 1u;
      R->Offset = vOff;
      R->Type = vType;
      R->Length = vLen;
      if (vType != AUD_ACPI_ARG_INTEGER || (vLen != 4u && vLen != 8u)) {
        return R->Why = AUD_DSD_RX_NOT_INTEGER;
      }
      R->Raw = AudCalcReadLe(v, vLen);
      R->RxBytes = vLen;
      if (R->Raw > 0xFFFFFFFFull) {
        return R->Why = AUD_DSD_RX_TOO_WIDE;
      }
      if (R->Raw >= AUD_DSD_RX_REQUEST_MAX) {
        return R->Why = AUD_DSD_RX_OUT_OF_RANGE;
      }
      R->RxRequest = (unsigned int)R->Raw;
    }
  }
  R->Offset = 0u;
  R->Type = 0u;
  R->Length = 0u;
  if (R->HaveDma == 0u || R->HaveRx == 0u) {
    return R->Why = AUD_DSD_KEY_MISSING;
  }
  return R->Why = AUD_DSD_OK;
}

// 释放硬件时等待端点工作项空闲的上限（毫秒）。例程仅执行格式变化通知与一次流模式应用，其中
// 最长的一步是开始接收之后的 50 ms 等待，正常在百毫秒之内结束；到达时限仍在执行说明例程阻塞。
// 此时释放流程写一行原因并保留工作项，不再继续等待：例程从排队起持有设备对象的一份引用，设备
// 上下文保留到例程结束才释放（aud_stream.c 的 AudStreamNotifyStatus）。
#define AUD_EP_IDLE_WAIT_MS  2000u

// 日志收尾的两处等待的上限（毫秒，aud_log.c）：释放硬件时等落盘工作项执行完，最多
// AUD_LOG_DETACH_WAIT_MS；落盘互斥体最多等 AUD_LOG_FILE_MUTEX_WAIT_MS（另一次落盘卡在文件写入里
// 时不跟着等）。取值与采集驱动的日志相同（hdmirx/hrx_calc.h 的 HRX_LOG_DETACH_WAIT_MS 与
// HRX_LOG_FILE_MUTEX_WAIT_MS，[HRX-CAP] 的收尾等待一条），本日志模块照
// hdmirx/hrx_log.c 另写，主机单测核对两组取值相同。到时限仍在等的一方写一行原因：工作项保留不
// 释放（它排队时引用着设备对象、运行时还要用它），这一轮不落盘，行留在内存环里。
#define AUD_LOG_DETACH_WAIT_MS      2000u
#define AUD_LOG_FILE_MUTEX_WAIT_MS  1000u

// 从 SinceMs 起最多等 LimitMs 毫秒，到 NowMs 是否已到时限：1 = 已到或已过。毫秒数是 32 位的
// 中断时间，按无符号减法计算，跨过回绕也正确（与 hdmirx/hrx_calc.h 的 HrxWaitRemainingMs 同一算法）。
static __inline unsigned int
AudCalcWaitExpired (unsigned int NowMs, unsigned int SinceMs, unsigned int LimitMs)
{
  return ((unsigned int)(NowMs - SinceMs) >= LimitMs) ? 1u : 0u;
}

// 上下文清理回调（aud_driver.c 的 AudEvtContextCleanup）的 IRQL 约定：日志收尾要等落盘工作项出队、
// 读出环里剩的行并做文件 I/O（AudLogDetachDevice），只能在 PASSIVE 做。这个回调是设备对象的
// EvtCleanupCallback（WDF_OBJECT_ATTRIBUTES.EvtCleanupCallback；对象内存随后随最后一份引用释放，那是
// EvtDestroyCallback 的位置 [SDK: wdf/kmdf/1.31/wdfobject.h 的 WDF_OBJECT_ATTRIBUTES 两个回调字段]），框架只在 PnP 移除与驱动卸载
// 两条路径上删除设备对象，两条都在 PASSIVE 线程上；本驱动不对设备对象调 WdfObjectDelete。样例在设备
// 清理回调（Codec_EvtDeviceContextCleanup）里直接做 ACX 的收尾、不按 IRQL 分支 [参考: ext-src/
// windows-driver-samples-stream/audio/Acx/Samples/AudioCodec/Driver/Device.cpp]。因此回调不做 IRQL 分支，
// 用断言钉住这条约定：
// 判据就是本函数（0 = 不是 PASSIVE，断言失败）；驱动器一侧把 KeGetCurrentIrql 的读数传进来。
#define AUD_CLEANUP_IRQL_PASSIVE   0u     // PASSIVE_LEVEL 的数值（wdm.h；主机单测按它核对）
#define AUD_CLEANUP_IRQL_DISPATCH  2u     // DISPATCH_LEVEL 的数值（同上，作为上界的反例）

static __inline unsigned int
AudCalcCleanupMayTearDown (unsigned int Irql)
{
  return (Irql == AUD_CLEANUP_IRQL_PASSIVE) ? 1u : 0u;
}

// 录音桥引脚的类别（aud_circuit.c）：KSNODETYPE_DIGITAL_AUDIO_INTERFACE，对应 USB 音频外部终端类型
// 0x0602（数字音频接口，ksmedia.h 的 DEFINE_USB_TERMINAL_GUID(0x0602)：Data1 = 0xDFF219E0 + 0x0602
// = 0xDFF21FE2）。展开为 16 字节 GUID 的初始化器，aud_circuit.c 与主机单测共用这一定义。
#define AUD_USB_TERMINAL_BASE              0xDFF219E0u
#define AUD_USB_TERMINAL_DIGITAL_AUDIO_IF  0x0602u
#define AUD_BRIDGE_PIN_CATEGORY_DATA1      (AUD_USB_TERMINAL_BASE + AUD_USB_TERMINAL_DIGITAL_AUDIO_IF)
#define AUD_BRIDGE_PIN_CATEGORY_INIT \
  { AUD_BRIDGE_PIN_CATEGORY_DATA1, 0xF70Fu, 0x11D0u, { 0xB9u, 0x17u, 0x00u, 0xA0u, 0xC9u, 0x22u, 0x31u, 0x96u } }

// 桥引脚的名称 GUID（KSPIN_DESCRIPTOR 的 Name）：本驱动自取的唯一值。系统按 KSPROPERTY_PIN_NAME
// 取端点的描述名时，先在设备软件键的 MediaCategories\<Name GUID> 下找 Name，找不到才按类别 GUID
// 找（friendly-names-for-audio-endpoint-devices.md）。INF 的 Aud.BridgePinNameGuid 写同一个值
// （AUD_BRIDGE_PIN_NAME_STRING），主机单测核对两处一致。
#define AUD_BRIDGE_PIN_NAME_INIT \
  { 0x8E6A4C31u, 0x5D19u, 0x4F3Au, { 0x9Bu, 0x72u, 0x1Cu, 0x4Eu, 0x8Au, 0x90u, 0xD2u, 0xF1u } }
#define AUD_BRIDGE_PIN_NAME_STRING  "{8E6A4C31-5D19-4F3A-9B72-1C4E8A90D2F1}"

// 电路名，即设备接口的引用串（INF 的 KSNAME_HdmiIn 写同一个值，主机单测核对）。端点生成器按
// 设备接口（含引用串）建立端点的编号与属性存储；属性存储中的描述名只在端点第一次建立时写入，
// 之后不随 INF 或引脚名更新。改用一个从未用过的引用串，系统为它建立新的端点与新的属性存储。
#define AUD_CIRCUIT_NAME_ASCII  "HdmiIn1"

// 格式表：PCM 2 声道 16 位，三种采样率。首项是缺省格式（48000 Hz，与 INF 的
// PKEY_AudioEngine_OEMFormat 相同）：数据交集与端点生成器按格式表的次序取第一个可用格式
// （data-intersection.md），高质量的格式放在前面。
#define AUD_FORMAT_RATE_COUNT          3u
#define AUD_FORMAT_RATES_INIT          { 48000u, 44100u, 32000u }
#define AUD_FORMAT_DEFAULT_RATE_INDEX  0u
#define AUD_FORMAT_BITS                16u
#define AUD_FORMAT_CHANNELS            2u
#define AUD_FORMAT_STEREO_MASK         0x00000003u   // KSAUDIO_SPEAKER_STEREO（前左 | 前右）

// 格式在不在表内：2 声道 16 位且采样率为三者之一时回 1。
static __inline int
AudCalcFormatSupported (unsigned int SampleRate, unsigned int BitsPerSample, unsigned int Channels)
{
  static const unsigned int kRates[AUD_FORMAT_RATE_COUNT] = AUD_FORMAT_RATES_INIT;
  unsigned int i;

  if (BitsPerSample != AUD_FORMAT_BITS || Channels != AUD_FORMAT_CHANNELS) {
    return 0;
  }
  for (i = 0u; i < AUD_FORMAT_RATE_COUNT; i++) {
    if (kRates[i] == SampleRate) {
      return 1;
    }
  }
  return 0;
}

// PKEY_AudioEngine_OEMFormat 的取值（pkey-audioengine-oemformat.md）：StgSerializePropVariant
// 序列化的 VT_BLOB——4 字节类型 0x0041、4 字节长度 40，接 40 字节 WAVEFORMATEXTENSIBLE
// （PCM 2 声道 16 位、立体声掩码、子格式 KSDATAFORMAT_SUBTYPE_PCM），共 48 字节，全部小端。
// INF 的 EP\0 一行写同样的 48 字节，主机单测逐字节核对。
#define AUD_OEM_FORMAT_BLOB_BYTES  48u

static __inline void
AudCalcPutLe (unsigned char *P, unsigned long long V, unsigned int N)
{
  unsigned int i;

  for (i = 0u; i < N; i++) {
    P[i] = (unsigned char)(V >> (8u * i));
  }
}

static __inline void
AudCalcBuildOemFormatBlob (unsigned int SampleRate, unsigned char Out[AUD_OEM_FORMAT_BLOB_BYTES])
{
  // KSDATAFORMAT_SUBTYPE_PCM {00000001-0000-0010-8000-00AA00389B71} 的内存布局
  static const unsigned char kPcm[16] = { 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x10u, 0x00u,
                                          0x80u, 0x00u, 0x00u, 0xAAu, 0x00u, 0x38u, 0x9Bu, 0x71u };
  const unsigned int blockAlign = AUD_FORMAT_BITS / 8u * AUD_FORMAT_CHANNELS;
  unsigned int i;

  AudCalcPutLe(Out + 0u, 0x0041u, 4u);                        // VT_BLOB
  AudCalcPutLe(Out + 4u, 40u, 4u);                            // 其后的字节数
  AudCalcPutLe(Out + 8u, 0xFFFEu, 2u);                        // wFormatTag = WAVE_FORMAT_EXTENSIBLE
  AudCalcPutLe(Out + 10u, AUD_FORMAT_CHANNELS, 2u);           // nChannels
  AudCalcPutLe(Out + 12u, SampleRate, 4u);                    // nSamplesPerSec
  AudCalcPutLe(Out + 16u, (unsigned long long)SampleRate * blockAlign, 4u);  // nAvgBytesPerSec
  AudCalcPutLe(Out + 20u, blockAlign, 2u);                    // nBlockAlign
  AudCalcPutLe(Out + 22u, AUD_FORMAT_BITS, 2u);               // wBitsPerSample
  AudCalcPutLe(Out + 24u, 22u, 2u);                           // cbSize = 40 - 18
  AudCalcPutLe(Out + 26u, AUD_FORMAT_BITS, 2u);               // wValidBitsPerSample
  AudCalcPutLe(Out + 28u, AUD_FORMAT_STEREO_MASK, 4u);        // dwChannelMask
  for (i = 0u; i < 16u; i++) {
    Out[32u + i] = kPcm[i];                                   // SubFormat
  }
}

// pl330dma 一次突发的字节数（insn.c 的 SubmitAudioDMA：地址宽度 4 字节 × 突发长度 8）
#define AUD_CALC_DMA_BURST_BYTES  32u
// 一秒的 100 纳秒单位数（计时器与 ACX 的时延都以 100 ns 计）
#define AUD_CALC_HNS_PER_SECOND   10000000ull

// 一帧的字节数 = 位宽 / 8 × 声道数
static __inline unsigned int
AudCalcBytesPerFrame (unsigned int BitsPerSample, unsigned int Channels)
{
  return BitsPerSample / 8u * Channels;
}

// 一个包的字节数 = 缓冲字节数 ÷ 包数（两包切分：缓冲是包大小的整数倍时恰为每包的字节数）
static __inline unsigned int
AudCalcPacketBytes (unsigned int BufferBytes, unsigned int Packets)
{
  if (Packets == 0u) {
    return 0u;
  }
  return BufferBytes / Packets;
}

// 一个包的帧数 = 包字节数 ÷ 一帧字节数
static __inline unsigned int
AudCalcPacketFrames (unsigned int PacketBytes, unsigned int BytesPerFrame)
{
  if (BytesPerFrame == 0u) {
    return 0u;
  }
  return PacketBytes / BytesPerFrame;
}

// 静音时钟的一个包的时长，100 ns 单位，向下取整（包字节数 × 10^7 ÷（每帧字节 × 采样率））。
// 采样率或每帧字节为 0 时回 0（调用方不启动计时器）。
static __inline unsigned long long
AudCalcPeriodHns (unsigned int PacketBytes, unsigned int BytesPerFrame, unsigned int SampleRate)
{
  if (BytesPerFrame == 0u || SampleRate == 0u) {
    return 0ull;
  }
  return (unsigned long long)PacketBytes * AUD_CALC_HNS_PER_SECOND
         / ((unsigned long long)BytesPerFrame * (unsigned long long)SampleRate);
}

// ---- 包缓冲的几何（EvtAcxStreamAllocateRtPackets）----
#define AUD_CALC_PAGE_BYTES   4096u              // ARM64 Windows 的 PAGE_SIZE
#define AUD_CALC_MAX_PACKETS  2u                 // DDI：PacketCount 只取 1 或 2
#define AUD_CALC_PACKET_MAX   (8u * 1024u * 1024u)  // 包大小的上限（引擎的包远小于它；超出视为引擎异常）

// AudCalcPacketAlloc 的结果
#define AUD_PKT_OK           0u   // 合格
#define AUD_PKT_BAD_COUNT    1u   // PacketCount 不是 1 或 2
#define AUD_PKT_BAD_FRAME    2u   // 一帧字节数为 0（流的格式没有取到）
#define AUD_PKT_BAD_SIZE     3u   // 包大小为 0 或超过 AUD_CALC_PACKET_MAX（含一包时取整后超出）
#define AUD_PKT_NOT_ALIGNED  4u   // 包大小不是整帧

// 一组包的几何：每包一块 AllocBytes 字节（整页）的缓冲；包 0 从它那块的 FirstOffset 起，其余
// 包从各自那块的 0 起；每包 PacketBytes 字节（ACX_RTPACKET.RtPacketSize）。
typedef struct {
  unsigned int PacketCount;
  unsigned int PacketBytes;
  unsigned int AllocBytes;
  unsigned int FirstOffset;
} AUD_PKT_GEOMETRY;

// 求包的几何（照样例 StreamEngine.cpp 的 AllocateRtPackets 与 acx-streaming.md）：
//   - 两包：每块取 PacketSize 向上取整到整页，包 0 的偏移 = 整块 - PacketSize（包 0 结束于页尾、
//     包 1 开始于页首，用户态的两段映射首尾相接）；包大小等于请求值。
//   - 一包：系统把这一块连续映射两次，包必须从页首开始、到页尾结束，偏移为 0；包大小取请求值
//     向上取整到"整页且整帧"的倍数（acx-streaming.md：48 kHz 2 声道 16 位的一包流最小 1024 帧
//     = 一页），引擎按 RtPacketSize 使用这一块。
// 不合格时回原因码，G 清零。
static __inline unsigned int
AudCalcPacketAlloc (unsigned int PacketCount, unsigned int PacketSize, unsigned int BytesPerFrame,
                    AUD_PKT_GEOMETRY *G)
{
  unsigned long long unit;
  unsigned long long bytes;

  G->PacketCount = 0u;
  G->PacketBytes = 0u;
  G->AllocBytes = 0u;
  G->FirstOffset = 0u;
  if (PacketCount == 0u || PacketCount > AUD_CALC_MAX_PACKETS) {
    return AUD_PKT_BAD_COUNT;
  }
  if (BytesPerFrame == 0u) {
    return AUD_PKT_BAD_FRAME;
  }
  if (PacketSize == 0u || PacketSize > AUD_CALC_PACKET_MAX) {
    return AUD_PKT_BAD_SIZE;
  }
  if (PacketSize % BytesPerFrame != 0u) {
    return AUD_PKT_NOT_ALIGNED;
  }
  if (PacketCount == 1u) {
    // 整页且整帧的最小单位：页的 k 倍，k 取使之整除帧长的最小值（k <= 帧长，必有解）
    unit = AUD_CALC_PAGE_BYTES;
    while (unit % BytesPerFrame != 0u) {
      unit += AUD_CALC_PAGE_BYTES;
    }
    bytes = ((unsigned long long)PacketSize + unit - 1u) / unit * unit;
    if (bytes > AUD_CALC_PACKET_MAX) {
      return AUD_PKT_BAD_SIZE;
    }
    G->PacketCount = 1u;
    G->PacketBytes = (unsigned int)bytes;
    G->AllocBytes = (unsigned int)bytes;
    G->FirstOffset = 0u;
    return AUD_PKT_OK;
  }
  bytes = ((unsigned long long)PacketSize + AUD_CALC_PAGE_BYTES - 1u) / AUD_CALC_PAGE_BYTES * AUD_CALC_PAGE_BYTES;
  G->PacketCount = 2u;
  G->PacketBytes = PacketSize;
  G->AllocBytes = (unsigned int)bytes;
  G->FirstOffset = (unsigned int)bytes - PacketSize;
  return AUD_PKT_OK;
}

// ---- DMA 循环缓冲 ----
// 固定 16 KB（4 页）、周期 512 字节（16 次突发；48 kHz 立体声 16 位约 2.67 ms 一次通知）。两者都是
// 32 的倍数且周期整除环（pl330dma 的要求，见文件头）；环远大于一个周期，DPC 晚到数十毫秒仍能
// 按写位置的差值算出新数据而不丢失。
#define AUD_DMA_RING_BYTES    16384u
#define AUD_DMA_PERIOD_BYTES  512u

// DMA 写位置从 Last 前进到 Pos 的字节数（两者都是环内偏移，按环回绕）。越界的输入回 0。
static __inline unsigned int
AudCalcRingDelta (unsigned int Pos, unsigned int Last, unsigned int RingBytes)
{
  if (RingBytes == 0u || Pos >= RingBytes || Last >= RingBytes) {
    return 0u;
  }
  return (Pos >= Last) ? Pos - Last : Pos + RingBytes - Last;
}

// PL330 的目的地址换算成环内的字节偏移。Da 是通道的目的地址，Phys 是环的物理基址，RingBytes
// 是环长；地址落在 [Phys, Phys + RingBytes] 之内时回 1 并写出偏移，否则回 0 且不写 *Pos（调用方
// 据此判"这一次没有位置"）。等于环长是正常的环尾：永久循环每次回到开头重新装入 DAR，最后一次
// 写入之后、重新装入之前目的地址正好是"基址 + 环长"（insn.c 的 DMAMOV DAR 在永久循环开头），
// 这一处的偏移按 0 算。差值按 32 位无符号取模（2^32）：缓冲紧贴 4 GB 时环尾的目的地址回绕成 0，
// 取模后仍得到环长；Da 小于基址（通道没有在运行时为 0）取模得到大于环长的值，判为不在环内。
static __inline int
AudCalcDmaWritePos (unsigned int Da, unsigned int Phys, unsigned int RingBytes, unsigned int *Pos)
{
  unsigned int off;

  if (RingBytes == 0u) {
    return 0;
  }
  off = Da - Phys;
  if (off > RingBytes) {
    return 0;
  }
  *Pos = (off == RingBytes) ? 0u : off;
  return 1;
}

// ---- 复制进包缓冲 ----
// 包缓冲按流的累计字节数循环使用：流的第 x 个字节落在包槽 (x / 包大小) mod 包数、槽内偏移
// x mod 包大小（包 k 占流的 [k × 包大小, (k + 1) × 包大小)，写满后由完成通知交给引擎）。
// 一段复制可能跨包槽边界与源环的环尾，拆成至多 AUD_RING_SEG_MAX 段：
//   - 写入量先封顶到包缓冲的总容量（包数 × 包大小）与源环的字节数：DPC 晚到、积压超过容量时，
//     只写最新的那部分，跳过的旧字节同时推进流的偏移与源偏移（数据与位置保持对齐）；
//   - 封顶之后目的至多跨 3 段（两包时起点在包槽中间、写满一圈），源至多回绕一次，共至多 4 段。
// 每段写出包槽号、槽内偏移、源偏移与字节数；调用方按槽号取包缓冲（槽 0 还要加包 0 的偏移），
// 有源时复制、无源（静音）时写零。SrcRingBytes 为 0 表示无源，SrcOffset 不用。参数不合格时回 0。
typedef struct {
  unsigned int Slot;        // 包槽号（0 起，小于包数）
  unsigned int SlotOffset;  // 槽内偏移
  unsigned int SrcOffset;   // 源环内偏移（无源时为 0）
  unsigned int Bytes;       // 字节数（大于 0）
} AUD_RING_SEG;
#define AUD_RING_SEG_MAX  4u

static __inline unsigned int
AudCalcPacketRingPlan (unsigned int PacketBytes, unsigned int PacketCount, unsigned long long StreamOffset,
                       unsigned int SrcRingBytes, unsigned int SrcOffset, unsigned int CopyBytes,
                       AUD_RING_SEG Seg[AUD_RING_SEG_MAX])
{
  unsigned long long total;
  unsigned int       limit;
  unsigned int       dst;
  unsigned int       run;
  unsigned int       n = 0u;

  if (PacketBytes == 0u || PacketCount == 0u || PacketCount > AUD_CALC_MAX_PACKETS || CopyBytes == 0u ||
      (SrcRingBytes != 0u && SrcOffset >= SrcRingBytes)) {
    return 0u;
  }
  total = (unsigned long long)PacketBytes * PacketCount;
  limit = (total < (unsigned long long)CopyBytes) ? (unsigned int)total : CopyBytes;
  if (SrcRingBytes != 0u && limit > SrcRingBytes) {
    limit = SrcRingBytes;
  }
  if (CopyBytes > limit) {
    StreamOffset += CopyBytes - limit;
    if (SrcRingBytes != 0u) {
      SrcOffset = (unsigned int)(((unsigned long long)SrcOffset + (CopyBytes - limit)) % SrcRingBytes);
    }
    CopyBytes = limit;
  }
  dst = (unsigned int)(StreamOffset % total);
  while (CopyBytes > 0u && n < AUD_RING_SEG_MAX) {
    Seg[n].Slot = dst / PacketBytes;
    Seg[n].SlotOffset = dst % PacketBytes;
    run = PacketBytes - Seg[n].SlotOffset;
    if (run > CopyBytes) {
      run = CopyBytes;
    }
    if (SrcRingBytes != 0u && run > SrcRingBytes - SrcOffset) {
      run = SrcRingBytes - SrcOffset;
    }
    Seg[n].SrcOffset = (SrcRingBytes != 0u) ? SrcOffset : 0u;
    Seg[n].Bytes = run;
    n++;
    CopyBytes -= run;
    dst = (unsigned int)(((unsigned long long)dst + run) % total);
    if (SrcRingBytes != 0u) {
      SrcOffset = (SrcOffset + run) % SrcRingBytes;
    }
  }
  return n;
}

// ---- 包完成的追账 ----
// 引擎迟迟不来取包、或 DPC 晚到一次带来多个包时，已写满但其包槽已被更新的数据覆盖的旧包不能再
// 通知（引擎会读到被覆盖的内容）。仍完整的已写满包：最新的 keep 个——两包且累计字节恰在包边界
// 时为 2（两槽都是完整的写满包），否则为 1（另一槽的开头已被下一包写入；一包的流每个写满的包都在
// 被下一包覆盖，只保留最新一个，一包的流由位置驱动，完成通知只作参考）。完成计数落后超过 keep 时
// 跳到"最新的 keep 个之前"，回跳过的包数（调用方写日志）；否则不动、回 0。
static __inline unsigned long long
AudCalcCatchUpPackets (unsigned long long MBytes, unsigned int PacketBytes, unsigned int PacketCount,
                       unsigned long long *CompletedPackets, unsigned long long *CompletedBytes)
{
  unsigned long long totalDone;
  unsigned long long keep;
  unsigned long long skipped;

  if (PacketBytes == 0u || PacketCount == 0u) {
    return 0ull;
  }
  totalDone = MBytes / PacketBytes;
  keep = (PacketCount == 2u && MBytes % PacketBytes == 0ull) ? 2ull : 1ull;
  if (totalDone <= *CompletedPackets || totalDone - *CompletedPackets <= keep) {
    return 0ull;
  }
  skipped = totalDone - keep - *CompletedPackets;
  *CompletedPackets = totalDone - keep;
  *CompletedBytes = *CompletedPackets * PacketBytes;
  return skipped;
}

// ---- 包的开始时刻 ----
// 100 ns 单位的时长折成 QPC 计数（商与余数分开算，不溢出 64 位；向下取整）。
static __inline unsigned long long
AudCalcHnsToQpc (unsigned long long Hns, unsigned long long QpcFreq)
{
  return (Hns / AUD_CALC_HNS_PER_SECOND) * QpcFreq + ((Hns % AUD_CALC_HNS_PER_SECOND) * QpcFreq) / AUD_CALC_HNS_PER_SECOND;
}

// 一批完成通知中第 Index 个包的开始时刻（GetCapturePacket 的 QPCPacketStart）：PrevQpc 是上一次
// 通知时记下的时刻，即其后第一个包（Index 0）的开始；第 Index 个包从它起再过 Index 个包时长。
// Index 含追账跳过的包数（跳过的包同样占时间）。包时长 PeriodHns 取 AudCalcPeriodHns，先乘 Index
// 再折成 QPC，截断误差不随包数累积。结果不晚于 NowQpc（包的开始不能在当前之后）；包时长或 QPC
// 频率为 0、乘积溢出时回 PrevQpc 与 NowQpc 中较早的一个。
static __inline unsigned long long
AudCalcPacketStartQpc (unsigned long long PrevQpc, unsigned long long Index, unsigned long long PeriodHns,
                       unsigned long long QpcFreq, unsigned long long NowQpc)
{
  unsigned long long start = PrevQpc;
  unsigned long long step;

  if (Index != 0ull && PeriodHns != 0ull && QpcFreq != 0ull && Index <= ~0ull / PeriodHns) {
    step = AudCalcHnsToQpc(Index * PeriodHns, QpcFreq);
    start = (PrevQpc + step < PrevQpc) ? NowQpc : PrevQpc + step;
  }
  return (start > NowQpc) ? NowQpc : start;
}

// ---- 静音时钟 ----
// 计时器的周期（毫秒）：只决定位置更新的粒度，位置本身按 QPC 计算（AudCalcSilenceTargetBytes），
// 周期的截断与计时器的抖动不累积成频偏。两包取一包时长的毫秒数并限在 1～5 ms（不足 1 ms 时
// ExSetTimer 的周期 0 会变成单次计时器）；一包的流由位置驱动，按 acx-streaming.md 每遍缓冲
// 要多次更新位置，取 5 ms。计时器须是高分辨率计时器（EX_TIMER_HIGH_RESOLUTION）：缺省分辨率
// 下系统时钟约 15.6 ms 一跳，1～5 ms 的周期实际约 15.6 ms 才触发一次，两包 10 ms 的流每次推进
// 约 1.56 包，前一包的包槽在通知之前就被下一包写入，追账只能跳包（AudCalcCatchUpPackets）。
static __inline unsigned int
AudCalcSilenceTimerMs (unsigned long long PeriodHns, unsigned int PacketCount)
{
  unsigned long long ms;

  if (PacketCount == 1u) {
    return 5u;
  }
  ms = PeriodHns / 10000ull;
  if (ms < 1ull) {
    ms = 1ull;
  }
  if (ms > 5ull) {
    ms = 5ull;
  }
  return (unsigned int)ms;
}

// 静音时钟的目标累计字节数：进入静音时的累计字节数 BaseBytes 加上经过的 QPC 折成的整帧数。
// 帧数按商与余数分开算（秒数 × 采样率 + 余数 × 采样率 ÷ 频率），QPC 计数很大时乘法也不溢出
// 64 位；QPC 频率、采样率或帧长为 0 时回 BaseBytes（不推进）。
static __inline unsigned long long
AudCalcSilenceTargetBytes (unsigned long long BaseBytes, unsigned long long ElapsedQpc, unsigned long long QpcFreq,
                           unsigned int SampleRate, unsigned int BytesPerFrame)
{
  unsigned long long frames;

  if (QpcFreq == 0ull || SampleRate == 0u || BytesPerFrame == 0u) {
    return BaseBytes;
  }
  frames = (ElapsedQpc / QpcFreq) * SampleRate + ((ElapsedQpc % QpcFreq) * SampleRate) / QpcFreq;
  return BaseBytes + frames * BytesPerFrame;
}

// ---- 插孔存在状态、流目标模式与动态格式变化通知判定 ----
// 实时流的三种应用模式（AUD_STREAM_CONTEXT.Mode）
#define AUD_STREAM_MODE_OFF      0u   // 未运行：无 DMA、无静音时钟
#define AUD_STREAM_MODE_DMA      1u   // 正在采集：I2S7 接收与 DMA 运行（输入有效且采样率一致）
#define AUD_STREAM_MODE_SILENCE  2u   // 静音时钟：向包缓冲写零，按 QPC 推进位置（输入无效或采样率不符）

// 插孔的存在状态（EvtAcxJackRetrievePresenceState 的返回值，1 表示已连接）。
// 当插孔随输入音频有效位报告未连接时，AudioEndpointBuilder 将端点置为 DEVICE_STATE_UNPLUGGED，
// 系统音频引擎随即以 AUDCLNT_E_DEVICE_INVALIDATED 作废并关闭正在运行的录音流。
// 因此，音频设备运行期间插孔恒报告已连接；输入音频无效时由实时流的静音时钟持续提供零样本。
static __inline unsigned int
AudCalcJackConnected (void)
{
  return 1u;
}

// 按流的运行状态与最近一次驱动间状态计算目标流模式（AudStreamApplyMode 使用）：
// 流正在运行且已准备硬件时，输入音频有效且采样率等于流采样率返回 AUD_STREAM_MODE_DMA，
// 输入音频无效或采样率不符返回 AUD_STREAM_MODE_SILENCE；未运行或未准备硬件返回 AUD_STREAM_MODE_OFF。
static __inline unsigned int
AudCalcDesiredStreamMode (unsigned int Running, unsigned int Prepared, unsigned int StreamFs,
                          unsigned int Valid, unsigned int InputFs)
{
  if (Running == 0u || Prepared == 0u) {
    return AUD_STREAM_MODE_OFF;
  }
  if (Valid != 0u && InputFs == StreamFs) {
    return AUD_STREAM_MODE_DMA;
  }
  return AUD_STREAM_MODE_SILENCE;
}

// 判定是否向主机引脚发出动态格式变化通知（AudStreamWorker 使用，去重状态保存在 *ReportedFs）：
// 当存在当前流且正在运行、输入音频有效、输入采样率非 0 且与流采样率不同时，若该输入采样率尚未通知过
// （*ReportedFs != InputFs），更新 *ReportedFs 为 InputFs 并返回 1；同一不符采样率重复到达返回 0。
// 其余情况（无流、未运行、输入无效或采样率恢复一致）将 *ReportedFs 清 0 并返回 0。
static __inline unsigned int
AudCalcFormatChangeStep (unsigned int HasStream, unsigned int StreamRunning, unsigned int StreamFs,
                         unsigned int Valid, unsigned int InputFs, unsigned int *ReportedFs)
{
  if (HasStream != 0u && StreamRunning != 0u && Valid != 0u &&
      InputFs != 0u && InputFs != StreamFs) {
    if (*ReportedFs != InputFs) {
      *ReportedFs = InputFs;
      return 1u;
    }
    return 0u;
  }
  *ReportedFs = 0u;
  return 0u;
}

// ---- 格式表跟随输入（主机引脚 raw 列表的目标内容）----
// 设备启动时列表是格式表的三种、缺省 48000（aud_circuit.c 的 AudCircuitCreate）。收到 Valid = 1、
// 采样率为 X 的状态后，列表只留 X、缺省为 X：动态格式变化一文的末段写明，驱动要让端点生成器
// 换缺省格式，须让旧格式的支持查询失败，端点生成器随即重新计算缺省格式（dynamic-format-change.md
// 的 Note）；raw 列表由 ACX 代为应答格式查询，列表变化后 ACX 自动发 KSEVENT_PINCAPS_FORMATCHANGE
// （acx-data-formats.md 的列表与迭代两段）。Valid = 0 时列表不动，保留最近一次的采样率：拔线时不在
// 三种与一种之间来回切，插回同一采样率时也不再改。
// 列表的内容用位掩码表示：第 i 位为 1 = 格式表（AUD_FORMAT_RATES_INIT）第 i 个采样率在列表里。
#define AUD_FORMAT_MASK_ALL  ((1u << AUD_FORMAT_RATE_COUNT) - 1u)

typedef struct {
  unsigned int Mask;         // 列表里有哪几个采样率（位序同 AUD_FORMAT_RATES_INIT）
  unsigned int DefaultRate;  // 缺省格式的采样率（Hz；0 = 没有缺省格式）
} AUD_FORMAT_LIST;

// 采样率在格式表里的序号；不在表内回 AUD_FORMAT_RATE_COUNT。
static __inline unsigned int
AudCalcRateIndex (unsigned int SampleRate)
{
  static const unsigned int kRates[AUD_FORMAT_RATE_COUNT] = AUD_FORMAT_RATES_INIT;
  unsigned int i;

  for (i = 0u; i < AUD_FORMAT_RATE_COUNT; i++) {
    if (kRates[i] == SampleRate) {
      return i;
    }
  }
  return AUD_FORMAT_RATE_COUNT;
}

// 设备启动时的列表：三种都在，缺省为首项（48000）。
static __inline void
AudCalcFormatListInitial (AUD_FORMAT_LIST *L)
{
  static const unsigned int kRates[AUD_FORMAT_RATE_COUNT] = AUD_FORMAT_RATES_INIT;

  L->Mask = AUD_FORMAT_MASK_ALL;
  L->DefaultRate = kRates[AUD_FORMAT_DEFAULT_RATE_INDEX];
}

// 判定目标列表（端点工作项每收到一条状态调用）。*Target 先取 *Cur；Valid 为 1 且采样率在格式表内时
// 目标为"只有该采样率、缺省也是它"，与 *Cur 不同回 1（要改），相同回 0。Valid 为 0 或采样率不在
// 格式表内时目标保持 *Cur、回 0（列表不动；后者由调用方写出取值）。
static __inline unsigned int
AudCalcFormatListTarget (unsigned int Valid, unsigned int SampleRate, const AUD_FORMAT_LIST *Cur,
                         AUD_FORMAT_LIST *Target)
{
  unsigned int idx;

  *Target = *Cur;
  if (Valid == 0u) {
    return 0u;
  }
  idx = AudCalcRateIndex(SampleRate);
  if (idx >= AUD_FORMAT_RATE_COUNT) {
    return 0u;
  }
  Target->Mask = 1u << idx;
  Target->DefaultRate = SampleRate;
  return (Cur->Mask != Target->Mask || Cur->DefaultRate != Target->DefaultRate) ? 1u : 0u;
}

// 引脚格式在不在当前列表（EvtAcxPinSetDataFormat 使用）：先按 AudCalcFormatSupported 核对位宽、
// 声道与采样率在格式表内，再看 Mask 里有没有这一项。在列表内回 1。
static __inline int
AudCalcFormatInList (unsigned int Mask, unsigned int SampleRate, unsigned int BitsPerSample, unsigned int Channels)
{
  unsigned int idx;

  if (!AudCalcFormatSupported(SampleRate, BitsPerSample, Channels)) {
    return 0;
  }
  idx = AudCalcRateIndex(SampleRate);
  return ((Mask >> idx) & 1u) ? 1 : 0;
}

// ---- 输入电平（电平报告的统计与判读）----
// 两处样本分开计（hdmirx/hrx_audio_if.h 的 HRX_AUDIO_LEVEL_MSG）：I2S7 的 DMA 环里是接收控制器经
// I2S 送来的原始样本，包缓冲里是交给 ACX 的样本。两处都不为零 = 有声；环里全零 = 信号源或接收控制器
// 送来的就是数字静音；环里有非零而包缓冲全零 = 驱动这一侧把数据写成了零。
//
// 统计一段 16 位有符号、2 声道交错的 PCM：按 Bytes 取整帧（不足一帧的尾巴不计），每帧两个样本；
// 不为 0 的样本数加进 *Nonzero，绝对值的最大值并入 *Peak（-32768 记 32768），样本数加进 *Samples。
// 三个出参都是累加，调用方在一个统计窗口开始时清 0。
// 约束：Pcm16Stereo 按 4 字节对齐，按一帧一个 32 位字读（小端：低半字是第一个样本）。DMA 环是不可
// 缓存的内存，每帧一次整字读取比逐字节读少一半以上的总线访问；调用方给的偏移都是整帧，满足对齐。
static __inline void
AudCalcLevelScan (const void *Pcm16Stereo, unsigned int Bytes, unsigned int *Nonzero, unsigned int *Peak,
                  unsigned int *Samples)
{
  const unsigned int *p = (const unsigned int *)Pcm16Stereo;
  unsigned int        frames = Bytes / 4u;
  unsigned int        nz = 0u;
  unsigned int        pk = *Peak;
  unsigned int        i;
  unsigned int        k;

  for (i = 0u; i < frames; i++) {
    unsigned int w = p[i];
    for (k = 0u; k < 2u; k++) {
      unsigned int u = (k == 0u) ? (w & 0xFFFFu) : (w >> 16);
      unsigned int a;
      if (u == 0u) {
        continue;
      }
      nz++;
      a = ((u & 0x8000u) != 0u) ? 0x10000u - u : u;   // 负数取绝对值：0x8000（-32768）得 32768
      if (a > pk) {
        pk = a;
      }
    }
  }
  *Nonzero += nz;
  *Peak = pk;
  *Samples += frames * 2u;
}

// 录音流的统计窗口：流前进的字节数满 1 秒（采样率 × 每帧字节）结算一次。1 秒是"信号源接入后 3 秒内
// 给出连接结论"之内能完成一次结算的整数秒；窗口按流字节数而不按时钟计，DPC 晚到不改变每份报告覆盖的
// 样本量。采样率或帧长为 0 时回 0（不结算）。
#define AUD_LEVEL_WINDOW_MS  1000u

static __inline unsigned int
AudCalcLevelWindowDue (unsigned long long WinBytes, unsigned int SampleRate, unsigned int BytesPerFrame)
{
  unsigned long long need = (unsigned long long)SampleRate * BytesPerFrame * AUD_LEVEL_WINDOW_MS / 1000u;

  if (need == 0ull) {
    return 0u;
  }
  return (WinBytes >= need) ? 1u : 0u;
}

// 窗口覆盖的毫秒数 = 字节数 × 1000 ÷（采样率 × 每帧字节），向下取整；采样率或帧长为 0 时回 0，
// 超出 32 位时封顶到 0xFFFFFFFF。
static __inline unsigned int
AudCalcLevelWindowMs (unsigned long long WinBytes, unsigned int SampleRate, unsigned int BytesPerFrame)
{
  unsigned long long perSecond = (unsigned long long)SampleRate * BytesPerFrame;
  unsigned long long ms;

  if (perSecond == 0ull) {
    return 0u;
  }
  ms = WinBytes / perSecond * 1000ull + (WinBytes % perSecond) * 1000ull / perSecond;
  return (ms > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (unsigned int)ms;
}

// 一份电平报告的判读（AudCalcLevelVerdict 的返回值；日志只在判读变化时写一行）
#define AUD_LEVEL_NONE           0u   // 还没有结论（每条流的第一份报告之前）
#define AUD_LEVEL_SILENCE_CLOCK  1u   // 静音时钟：交给 ACX 的是驱动自己写的零，没有读 DMA 环
#define AUD_LEVEL_NO_SAMPLES     2u   // 读了 DMA 环但一个样本也没有（DMA 写位置没有前进）
#define AUD_LEVEL_RX_SILENT      3u   // DMA 环里全零：接收控制器送来的就是数字静音
#define AUD_LEVEL_DRIVER_ZEROED  4u   // DMA 环里有非零、交给 ACX 的全零：驱动这一侧把数据写成了零
#define AUD_LEVEL_SOUND          5u   // DMA 环里有非零（录音流另要求交给 ACX 的也有非零）

// 判读一份报告。HasAcx：1 = 录音流（样本同时交给了 ACX），0 = 短时接收自检（不交给 ACX，
// AcxNonzero 不看）。SilenceClock：1 = 这一窗口是静音时钟，其余字段不看。
static __inline unsigned int
AudCalcLevelVerdict (unsigned int HasAcx, unsigned int SilenceClock, unsigned int Samples,
                     unsigned int RingNonzero, unsigned int AcxNonzero)
{
  if (SilenceClock != 0u) {
    return AUD_LEVEL_SILENCE_CLOCK;
  }
  if (Samples == 0u) {
    return AUD_LEVEL_NO_SAMPLES;
  }
  if (RingNonzero == 0u) {
    return AUD_LEVEL_RX_SILENT;
  }
  if (HasAcx != 0u && AcxNonzero == 0u) {
    return AUD_LEVEL_DRIVER_ZEROED;
  }
  return AUD_LEVEL_SOUND;
}

// ---- 短时接收自检（没有录音流时）----
// 收到 Valid = 1 且代号与上一次自检时不同的状态、而没有录音流在 DMA 或静音时钟模式时，端点工作项
// 开 I2S7 接收 AUD_PROBE_RUN_MS 毫秒，统计这段时间 DMA 写进缓冲的样本（AudCalcLevelScan），停接收，
// 发一份 Source = PROBE 的电平报告。100 ms 在 48 kHz 是 4800 帧，足以判断全零与否；整次自检（分配
// 缓冲、开始接收后的 50 ms 等待、100 ms 统计、停止）约 150～170 ms [推断]（按 aud_i2s.c 的等待与系统
// 计时器约 15.6 ms 的粒度估算），使信号源接入后 3 秒内的连接结论里已有这一份报告。
// 缓冲 64 KB：48 kHz 立体声 16 位约 341 ms，开始接收的 50 ms 加统计的 100 ms 再加线程晚到也不回绕；
// 周期 4 KB（32 字节的倍数、整除缓冲，pl330dma 的要求见文件头），比录音流的 512 字节少 7/8 的周期中断，
// 自检只读写位置、不需要周期通知。
#define AUD_PROBE_RUN_MS        100u
#define AUD_PROBE_BUFFER_BYTES  65536u
#define AUD_PROBE_PERIOD_BYTES  4096u
