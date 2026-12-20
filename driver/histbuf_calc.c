// histbuf_calc.c：历史缓冲精度（类型 10）的出参与格式化拷贝的纯函数。
// 文档：KMD-DIAG-PERF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件不包含 rk3588gpu.h / ntddk.h，类型用 uint32_t / uint64_t，内核与主机单测 test/hosttest_core.c 编同一份。
// 规则见 docs/kmd/diagnostics/perf-data/design.md 的"历史缓冲"与 docs/kmd/diagnostics/perf-data/platform.md。
#include "histbuf.h"

// 类型 10：系统给每个节点一个 4 字节的精度。节点数多于出参能放下的个数时只写放得下的那些，不返回错误：
//   系统现在给的出参是 4 × 节点数，这个分支在系统只给 4 字节时也仍然受理，不使适配器启动失败。
uint32_t
RkgHistPrecisionFill (void *Out, uint32_t OutSize, uint32_t Nodes, uint32_t *Written)
{
  uint32_t Slots = OutSize / (uint32_t)sizeof(uint32_t);
  uint32_t I;

  *Written = 0u;
  if (Out == NULL || OutSize < (uint32_t)sizeof(uint32_t)) {
    return RKG_HIST_PREC_SMALL;
  }
  if (Slots > Nodes) {
    Slots = Nodes;
  }
  for (I = 0u; I < Slots; I++) {
    ((uint32_t *)Out)[I] = RKG_HIST_PRECISION_BITS;
  }
  *Written = Slots;
  return RKG_HIST_PREC_OK;
}

// 格式化的判定次序：空指针 → 头都放不下 → 私有数据长度 → 头加私有数据加时间戳越界 → Offset。
//   拷贝按 8 字节项逐字节进行：时间戳是 8 字节项，但输出缓冲不保证 8 字节对齐，也不用假定输入对齐。
uint32_t
RkgHistFormat (const void *Hist, uint32_t HistSize, void *Out, uint32_t OutSize, uint32_t InOffset,
               uint32_t *NumWritten, uint32_t *OutOffset)
{
  const RKG_HIST_HEADER *H = (const RKG_HIST_HEADER *)Hist;
  const uint8_t          *Ts;
  uint8_t                *Dst = (uint8_t *)Out;
  uint64_t                Have;
  uint64_t                Left;
  uint64_t                Copy;
  uint32_t                I;
  uint32_t                K;

  *NumWritten = 0u;
  *OutOffset = 0u;
  if (Hist == NULL || Out == NULL) {
    return RKG_HIST_E_NULL;
  }
  if (HistSize < RKG_HIST_HEADER_BYTES) {
    return RKG_HIST_E_HIST_SIZE;
  }
  if ((H->PrivateDataSize & (RKG_HIST_TS_BYTES - 1u)) != 0u) {
    return RKG_HIST_E_PRIV;
  }
  Have = (uint64_t)H->NumTimestamps * RKG_HIST_TS_BYTES;
  if ((uint64_t)RKG_HIST_HEADER_BYTES + (uint64_t)H->PrivateDataSize + Have > (uint64_t)HistSize) {
    return RKG_HIST_E_RANGE;
  }
  if (((uint64_t)InOffset & (RKG_HIST_TS_BYTES - 1u)) != 0u || (uint64_t)InOffset > Have) {
    return RKG_HIST_E_OFFSET;
  }
  Ts = (const uint8_t *)Hist + RKG_HIST_HEADER_BYTES + H->PrivateDataSize;
  Left = Have - (uint64_t)InOffset;
  Copy = Left / RKG_HIST_TS_BYTES;
  if (Copy > (uint64_t)(OutSize / RKG_HIST_TS_BYTES)) {
    Copy = OutSize / RKG_HIST_TS_BYTES;
  }
  for (I = 0u; I < (uint32_t)Copy; I++) {
    const uint8_t *S = Ts + (uint64_t)InOffset + (uint64_t)I * RKG_HIST_TS_BYTES;
    uint8_t       *D = Dst + (uint64_t)I * RKG_HIST_TS_BYTES;

    for (K = 0u; K < RKG_HIST_TS_BYTES; K++) {
      D[K] = S[K];
    }
  }
  *NumWritten = (uint32_t)Copy;
  *OutOffset = (Copy * RKG_HIST_TS_BYTES == Left)
                   ? 0u
                   : (uint32_t)((uint64_t)InOffset + Copy * RKG_HIST_TS_BYTES);
  return RKG_HIST_OK;
}

// 历史缓冲分配的判定：判定次序 F_SCANOUT → F_SCANOUT_TEST → F_DISPLAYABLE → F_NO_CPU_VISIBLE → 资源分配。
//   不带新位时原样回入参的私有标志，调用点据此不改任何输出（与改动前逐字节相同）；是历史缓冲时段集合只有第 1 段、
//   报 HistoryBuffer 与 CpuVisible 两位（其余位 0）、私有标志并入 F_UNCACHED。
//   资源分配一律拒绝：CreateShared 与 CreateResource 到达内核时都只是 Flags.Resource（DXGK_CREATEALLOCATIONFLAGS
//   只有 Resource 一位），内核区分不了；历史缓冲是用户态驱动自己进程内的缓冲，不应当成资源或共享分配建。
void
RkgHistAllocVerdict (const RKG_HIST_ALLOC_IN *In, RKG_HIST_ALLOC_OUT *Out)
{
  uint32_t Flags;

  if (Out == NULL) {
    return;
  }
  Out->Kind = RKG_HIST_ALLOC_PLAIN;
  Out->Why = RKG_HIST_ALLOC_E_NONE;
  Out->FlagsWddm2 = 0u;
  Out->SegSet = 0u;
  Out->PrivFlags = (In != NULL) ? In->PrivFlags : 0u;
  if (In == NULL || (In->PrivFlags & RKG_ALLOC_PRIV_F_HISTORY_BUFFER) == 0u) {
    return;
  }
  Flags = In->PrivFlags;
  if ((Flags & RKG_ALLOC_PRIV_F_SCANOUT) != 0u) {
    Out->Kind = RKG_HIST_ALLOC_REJECT;
    Out->Why = RKG_HIST_ALLOC_E_SCANOUT;
    return;
  }
  if ((Flags & RKG_ALLOC_PRIV_F_SCANOUT_TEST) != 0u) {
    Out->Kind = RKG_HIST_ALLOC_REJECT;
    Out->Why = RKG_HIST_ALLOC_E_TEST;
    return;
  }
  if ((Flags & RKG_ALLOC_PRIV_F_DISPLAYABLE) != 0u) {
    Out->Kind = RKG_HIST_ALLOC_REJECT;
    Out->Why = RKG_HIST_ALLOC_E_DISPLAY;
    return;
  }
  if ((Flags & RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE) != 0u) {
    Out->Kind = RKG_HIST_ALLOC_REJECT;
    Out->Why = RKG_HIST_ALLOC_E_NOCPU;
    return;
  }
  if (In->Resource != 0u) {
    Out->Kind = RKG_HIST_ALLOC_REJECT;
    Out->Why = RKG_HIST_ALLOC_E_SHARED;
    return;
  }
  Out->Kind = RKG_HIST_ALLOC_HISTORY;
  Out->FlagsWddm2 = RKG_HIST_ALLOC_F2_HISTORY_BUFFER | RKG_HIST_ALLOC_F2_CPUVISIBLE;
  Out->SegSet = RKG_HIST_ALLOC_SEG_SET;
  Out->PrivFlags = Flags | RKG_ALLOC_PRIV_F_UNCACHED;
}
