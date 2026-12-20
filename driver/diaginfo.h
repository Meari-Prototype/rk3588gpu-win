// diaginfo.h：启动失败诊断信息的字符串拼装与数据块长度计算。
// 文档：KMD-DIAG-ETW-DIAG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 engreset.h：不引用 ntddk.h / rk3588gpu.h，内核（device.c）与主机单测（test/hosttest_core.c 的 KMD-DIAG-ETW 组）编同一份；
// 定宽整数取 rk3588gpu_wddm.h 的双模式定义。
// 只做纯计算：不访问锁、不读写寄存器、不解引用指针、不分配。缓冲大小由调用方给，任何情况下都不越过 Cap。
// 字段与长度按 SDK 头文件：dispmprt.h 的 DXGKARG_COLLECTDIAGNOSTICINFO、DXGK_DUMP_BUCKETING_BUFFER_SIZE（64）、
// DXGK_DUMP_DESCRIPTION_BUFFER_SIZE（128）[SDK: km/dispmprt.h]。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_DIAG_BUCKET_SIZE       64u      // DXGK_DUMP_BUCKETING_BUFFER_SIZE
#define RKG_DIAG_DESCRIPTION_SIZE 128u      // DXGK_DUMP_DESCRIPTION_BUFFER_SIZE
#define RKG_DIAG_LOG_MAX        16384u      // 数据块上限：与 Dev->DbgInfoStage 的 16 KiB 暂存区同大小
#define RKG_DIAG_TEARDOWN_BIT    0x100u     // StartFailAt 的 bit 8：撤销时再模拟一次拆除超时

// 一份输入。字段直接取自 device.c 的设备状态与入参，测试按 startfail.ps1 的表传入板上值。
typedef struct _RKG_DIAG_INFO_INPUT {
  uint32_t    Type;          // DXGK_DIAGNOSTICINFO_TYPE：1 AddDevice、2 StartDevice、3 黑屏；只给调用方写日志，两个字符串不随它变
  uint32_t    HasDevice;     // 找到了自己的设备（hAdapter 非空且 Pdo 对得上）
  uint32_t    StartFailAt;   // Dev->StartFailAt（低 8 位注入点，bit 8 拆除超时）
  uint32_t    StartFailHit;  // Dev->StartFailHit
  int32_t     Status;        // StartDevice 的失败码（NTSTATUS）
  const char *Version;       // GPU_DRIVER_VERSION；空时按 "?" 写
} RKG_DIAG_INFO_INPUT;

// 注入点 → 步骤记号。与 device.c 的 GPU_SFA_* 编号一一对应；不在 1..10 的一律 UNKNOWN。
static __inline const char *
RkgDiagStepToken (uint32_t StartFailAt, uint32_t StartFailHit)
{
  if (!StartFailHit) {
    return "UNKNOWN";
  }
  switch (StartFailAt & 0xFFu) {
  case 1u:  return "BEFORE_POWER_ON";
  case 2u:  return "AFTER_POWER_ON";
  case 3u:  return "AFTER_SOFT_RESET";
  case 4u:  return "AFTER_L2_ON";
  case 5u:  return "AFTER_FW_LOAD";
  case 6u:  return "AFTER_FW_START";
  case 7u:  return "AFTER_ENGINE_START";
  case 8u:  return "BEFORE_START_OK";
  case 9u:  return "BEFORE_RESOURCES";
  case 10u: return "AFTER_MMIO_MAP";
  default:  return "UNKNOWN";
  }
}

static __inline uint32_t
RkgDiagPut (char *Buf, uint32_t Cap, uint32_t Pos, char Ch)
{
  if (Pos + 1u < Cap) {
    Buf[Pos] = Ch;
    Buf[Pos + 1u] = 0;
    return Pos + 1u;
  }
  return Pos;
}

static __inline uint32_t
RkgDiagAppend (char *Buf, uint32_t Cap, uint32_t Pos, const char *S)
{
  while (*S != 0) {
    Pos = RkgDiagPut(Buf, Cap, Pos, *S++);
  }
  return Pos;
}

// NTSTATUS 一律写 8 位大写十六进制，与日志里的 "0x%08x" 一致
static __inline uint32_t
RkgDiagAppendStatus (char *Buf, uint32_t Cap, uint32_t Pos, int32_t Status)
{
  static const char Hex[] = "0123456789ABCDEF";
  uint32_t          V = (uint32_t)Status;
  uint32_t          i;

  for (i = 0; i < 8u; i++) {
    Pos = RkgDiagPut(Buf, Cap, Pos, Hex[(V >> ((7u - i) * 4u)) & 0xFu]);
  }
  return Pos;
}

// BucketingString：失败步骤与返回码，例如 RK3588GPU_START_STEP_AFTER_L2_ON_C000007B。
// 没有设备（AddDevice 失败）时写 RK3588GPU_START_NO_DEVICE。返回写入的字符数（不含结尾 0）。
static __inline uint32_t
RkgDiagBucket (const RKG_DIAG_INFO_INPUT *In, char *Buf, uint32_t Cap)
{
  uint32_t Pos = 0;

  if (In == NULL || Buf == NULL || Cap == 0) {
    return 0;
  }
  Buf[0] = 0;
  Pos = RkgDiagAppend(Buf, Cap, Pos, "RK3588GPU_START_");
  if (!In->HasDevice) {
    return RkgDiagAppend(Buf, Cap, Pos, "NO_DEVICE");
  }
  Pos = RkgDiagAppend(Buf, Cap, Pos, "STEP_");
  Pos = RkgDiagAppend(Buf, Cap, Pos, RkgDiagStepToken(In->StartFailAt, In->StartFailHit));
  if (In->StartFailHit && (In->StartFailAt & RKG_DIAG_TEARDOWN_BIT) != 0) {
    Pos = RkgDiagAppend(Buf, Cap, Pos, "_TD");
  }
  Pos = RkgDiagPut(Buf, Cap, Pos, '_');
  return RkgDiagAppendStatus(Buf, Cap, Pos, In->Status);
}

// DescriptionString：驱动版本与一句说明。没有设备时写 no device。返回写入的字符数（不含结尾 0）。
// learn 规定两个字符串只能用 0x21-0x7E [网页: learn DXGKARG_COLLECTDIAGNOSTICINFO]，所以用下划线代替空格。
static __inline uint32_t
RkgDiagDescription (const RKG_DIAG_INFO_INPUT *In, char *Buf, uint32_t Cap)
{
  uint32_t    Pos = 0;
  const char *Ver = (In != NULL && In->Version != NULL) ? In->Version : "?";

  if (In == NULL || Buf == NULL || Cap == 0) {
    return 0;
  }
  Buf[0] = 0;
  Pos = RkgDiagAppend(Buf, Cap, Pos, "rk3588gpu_");
  Pos = RkgDiagAppend(Buf, Cap, Pos, Ver);
  if (!In->HasDevice) {
    Pos = RkgDiagAppend(Buf, Cap, Pos, ":_no_device_(AddDevice_failed)");
    return Pos;
  }
  Pos = RkgDiagAppend(Buf, Cap, Pos, ":_start_failed_at_");
  Pos = RkgDiagAppend(Buf, Cap, Pos, RkgDiagStepToken(In->StartFailAt, In->StartFailHit));
  Pos = RkgDiagAppend(Buf, Cap, Pos, ",_status_0x");
  Pos = RkgDiagAppendStatus(Buf, Cap, Pos, In->Status);
  if (In->StartFailHit && (In->StartFailAt & RKG_DIAG_TEARDOWN_BIT) != 0) {
    Pos = RkgDiagAppend(Buf, Cap, Pos, ",_teardown_timeout");
  }
  return Pos;
}

// 数据块长度：min(BufferSizeIn, 16 KiB)。系统给得再大，也只交暂存区装得下的部分。
static __inline uint32_t
RkgDiagCopyLength (uint32_t BufferSizeIn)
{
  return (BufferSizeIn > RKG_DIAG_LOG_MAX) ? RKG_DIAG_LOG_MAX : BufferSizeIn;
}
