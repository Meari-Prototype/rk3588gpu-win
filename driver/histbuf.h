// histbuf.h：历史缓冲的头布局、精度宽度与格式化拷贝的纯判定。
// 文档：KMD-DIAG-PERF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的 DXGK_HISTORY_BUFFER_HEADER 是四个 32 位字段：渲染提交序号、时间戳个数、驱动私有数据长度、保留
// [SDK: shared/d3dkmddi.h]。头之后是驱动私有数据，再之后是 NumTimestamps 个 8 字节时间戳。
// 本头给出同布局的镜像结构（ddi.c 用 C_ASSERT 逐字段核对），不引用 ntddk.h / rk3588gpu.h，内核与主机单测
// test/hosttest_core.c 编同一份。时间戳的起点、Offset 的单位与"没拷完就再调"的规则见
// docs/kmd/diagnostics/perf-data/design.md 的"历史缓冲"。
#pragma once

#include "rk3588gpu_wddm.h"

#define RKG_HIST_HEADER_BYTES     16u
#define RKG_HIST_TS_BYTES         8u
#define RKG_HIST_PRECISION_BITS   64u

typedef struct _RKG_HIST_HEADER {
  uint32_t RenderCbSequence;
  uint32_t NumTimestamps;
  uint32_t PrivateDataSize;
  uint32_t Reserved;
} RKG_HIST_HEADER;

// 类型 10 的出参：每个节点的精度是一个 4 字节的 PrecisionBits。OutSize 小于 4 字节时回"缓冲过小"，
//   否则写出的个数 = min(OutSize / 4, Nodes)，每个都写 RKG_HIST_PRECISION_BITS。
#define RKG_HIST_PREC_OK     0u
#define RKG_HIST_PREC_SMALL  1u
uint32_t RkgHistPrecisionFill(void *Out, uint32_t OutSize, uint32_t Nodes, uint32_t *Written);

// 格式化的回码：0 表示按本次出参能拷的都拷了；1～5 是参数无效的五种原因，日志按它写原因与字段。
#define RKG_HIST_OK           0u
#define RKG_HIST_E_NULL       1u
#define RKG_HIST_E_HIST_SIZE  2u
#define RKG_HIST_E_PRIV       3u
#define RKG_HIST_E_RANGE      4u
#define RKG_HIST_E_OFFSET     5u

// 回码的名字：日志行写原因，主机单测核对每个回码各有一个名字。未知回码回 "?"。
static __inline const char *
RkgHistReason (uint32_t Why)
{
  switch (Why) {
  case RKG_HIST_OK:          return "no error";
  case RKG_HIST_E_NULL:      return "the history buffer or the formatted buffer is NULL";
  case RKG_HIST_E_HIST_SIZE: return "HistoryBufferSize is below the 16-byte header";
  case RKG_HIST_E_PRIV:      return "PrivateDataSize is not a multiple of 8";
  case RKG_HIST_E_RANGE:     return "the header, the private data and the timestamps do not fit in HistoryBufferSize";
  case RKG_HIST_E_OFFSET:    return "Offset is not a multiple of 8 or past the last timestamp";
  default:                   return "?";
  }
}

// 从 Hist 的时间戳数组起点（头之后加 PrivateDataSize）按 8 字节项逐个拷贝；InOffset 是相对这个起点的字节偏移，
//   必须是 8 的倍数且不大于 8 × NumTimestamps。本次最多拷 OutSize / 8 个：*NumWritten 是拷出的个数，拷完
//   （含 NumTimestamps 为 0）时 *OutOffset 为 0，否则是下一次的 InOffset（= InOffset + 8 × NumWritten）。
//   不改 Hist。判定次序与回码见上面的 RKG_HIST_E_*。
uint32_t RkgHistFormat(const void *Hist, uint32_t HistSize, void *Out, uint32_t OutSize, uint32_t InOffset,
                       uint32_t *NumWritten, uint32_t *OutOffset);

// =====================================================================================================================
// 历史缓冲的分配（建分配时按私有标志判定）
// =====================================================================================================================
// 带 RKG_ALLOC_PRIV_F_HISTORY_BUFFER 的分配报 HistoryBuffer 与 CpuVisible，其余位必须为 0，所以这一类的
//   FlagsWddm2.Value 恰是下面两个常量的或 [SDK: shared/d3dkmddi.h]。CpuVisible 是位 0（0x00000001），
//   HistoryBuffer 是位 14（0x00004000）。段集合只有第 1 段（光圈段），位号 = 段号 - 1。
#define RKG_HIST_ALLOC_F2_CPUVISIBLE      0x00000001u
#define RKG_HIST_ALLOC_F2_HISTORY_BUFFER  0x00004000u
#define RKG_HIST_ALLOC_SEG_SET            0x00000001u

// 判定的三类结果。不带新位时调用点不改任何输出（与改动前逐字节相同）。
#define RKG_HIST_ALLOC_PLAIN    0u   // 普通分配
#define RKG_HIST_ALLOC_HISTORY  1u   // 历史缓冲
#define RKG_HIST_ALLOC_REJECT   2u   // 拒绝，原因见 Why

// 拒绝的原因。判定次序：F_SCANOUT → F_SCANOUT_TEST → F_DISPLAYABLE → F_NO_CPU_VISIBLE → 资源分配，
//   多个原因同时成立时回先判到的那一个。
#define RKG_HIST_ALLOC_E_NONE     0u
#define RKG_HIST_ALLOC_E_SCANOUT  1u
#define RKG_HIST_ALLOC_E_TEST     2u
#define RKG_HIST_ALLOC_E_DISPLAY  3u
#define RKG_HIST_ALLOC_E_NOCPU    4u
#define RKG_HIST_ALLOC_E_SHARED   5u

typedef struct _RKG_HIST_ALLOC_IN {
  uint32_t PrivFlags;   // RKG_ALLOC_PRIV.Flags（RKG_ALLOC_PRIV_F_*）
  uint32_t Resource;    // DXGKARG_CREATEALLOCATION.Flags.Resource：资源分配。CreateShared 与 CreateResource 都带这一位，
                        // 内核看不到区别，因此把全部资源分配视为"建成共享"拒绝
} RKG_HIST_ALLOC_IN;

typedef struct _RKG_HIST_ALLOC_OUT {
  uint32_t Kind;        // RKG_HIST_ALLOC_*
  uint32_t Why;         // RKG_HIST_ALLOC_E_*（Kind = REJECT 时有效）
  uint32_t FlagsWddm2;  // Kind = HISTORY 时 0x00004001；PLAIN 时为 0
  uint32_t SegSet;      // Kind = HISTORY 时 0x1；PLAIN 时为 0
  uint32_t PrivFlags;   // Kind = HISTORY 时并入 F_UNCACHED 后的标志；PLAIN 时与入参相同
} RKG_HIST_ALLOC_OUT;

// 拒绝原因的名字：日志行写原因，主机单测核对每个回码各有一个名字。未知回码回 "?"。
static __inline const char *
RkgHistAllocReason (uint32_t Why)
{
  switch (Why) {
  case RKG_HIST_ALLOC_E_NONE:    return "no error";
  case RKG_HIST_ALLOC_E_SCANOUT: return "the private flags also ask for scanout (F_SCANOUT)";
  case RKG_HIST_ALLOC_E_TEST:    return "the private flags also ask for the scanout test allocation (F_SCANOUT_TEST)";
  case RKG_HIST_ALLOC_E_DISPLAY: return "the private flags also ask for a displayable surface (F_DISPLAYABLE)";
  case RKG_HIST_ALLOC_E_NOCPU:   return "the private flags also say the user mode driver will not Lock2 the allocation "
                                        "(F_NO_CPU_VISIBLE)";
  case RKG_HIST_ALLOC_E_SHARED:  return "the allocation is a resource allocation (CreateShared reaches the kernel as "
                                        "Flags.Resource too); a history buffer must be a plain device allocation of the "
                                        "user mode driver itself";
  default:                       return "?";
  }
}

// 判定一条分配的私有标志与资源属性：PLAIN 原样回入参；HISTORY 时段集合只有第 1 段、报 HistoryBuffer 与 CpuVisible
//   两位、私有标志并入 F_UNCACHED（GPU 写时间戳之后用户态没有缓存清理的机会，系统的 DPC 直接读缓冲）；REJECT 时
//   Why 写原因。In 为空按"没有私有标志、不是资源分配"处理。Out 为空什么都不做。
void RkgHistAllocVerdict(const RKG_HIST_ALLOC_IN *In, RKG_HIST_ALLOC_OUT *Out);
