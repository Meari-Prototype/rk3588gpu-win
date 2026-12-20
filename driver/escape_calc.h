// escape_calc.h：Escape 与接口查询里可以单独核对的五条规则（纯函数，header-only）。
// 文档：KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 内核（escape.c、qai.c、device.c）与主机单测（test/core/test_ddi.c、test/core/test_escpolicy.c）包含同一份。只依赖
// rk3588gpu_wddm.h 的定宽整数与码表，不含内核类型；需要原子操作的那一条由调用者给比较交换的回调。
//   - RkgEscTailPlan：显示状态查询的出参在固定头之后按块追加，缓冲容得下一整块才写这一块。
//   - RkgLogDedupClaim 与 RkgQaiLogKey：日志按（类型，状态码，细分）只写第一次的去重表。
//   - RkgEscHdcpPortOk：HDCP 查询的端口号。
//   - RkgEscAdmit：分发层的放行判定（设备位、设备的管理员位、调用线程的有效令牌、虚拟机进程、物理地址读写开关）。
//   - RkgEscPhysSwitch：开关 Parameters\DiagPhysAccess 的读回判定。
//   - RkgEscBoSyncPlan：0xE12（可缓存分配的按地址缓存维护）的入参判定与取整。
#pragma once

#include "rk3588gpu_wddm.h"
/* 0xE12 的操作码与长度上限（RKGPU_BO_CPU_SYNC_OP_*、RKGPU_BO_CPU_SYNC_MAX_BYTES）：与 mesa 的 kmod 后端同一份， */
/* 定义在 uapi.h 里（码表本身不 include 它，见 rk3588gpu_wddm.h 的编译约束） */
#include "rk3588gpu_uapi.h"

// ---- 追加块 --------------------------------------------------------------------------------------------------------
// 出参从固定头（Head 字节）之后按 Sizes[0..Count) 的次序追加。缓冲容量 Cap 容得下一整块才写这一块，容不下就停，
//   之后的块一个都不写：给短缓冲的老调用方读到的与块表变长之前逐字节相同。返回写出的总字节数，*Blocks 是写出的块数。
//   Cap 小于 Head 时（分发层按码表的最小出参挡掉，这里防御）返回 0、块数为 0。
static __inline uint32_t
RkgEscTailPlan (uint32_t Cap, uint32_t Head, const uint32_t *Sizes, uint32_t Count, uint32_t *Blocks)
{
  uint32_t Off = Head;
  uint32_t I;

  *Blocks = 0u;
  if (Cap < Head) {
    return 0u;
  }
  for (I = 0u; I < Count; I++) {
    if (Cap - Off < Sizes[I]) {
      break;
    }
    Off += Sizes[I];
    (*Blocks)++;
  }
  return Off;
}

// ---- 日志去重表 ----------------------------------------------------------------------------------------------------
#define RKG_LOG_DEDUP_SEEN  0u   // 这个组合写过：只计数
#define RKG_LOG_DEDUP_NEW   1u   // 新组合，占了一格：写这一行
#define RKG_LOG_DEDUP_FULL  2u   // 表满了，新组合也只计数（调用者第一次表满时写一行说明）

// 比较交换：*Target 等于 Comparand 时写入 Exchange；返回 *Target 在此之前的取值（与 InterlockedCompareExchange64 同义）
typedef int64_t (*RKG_LOG_DEDUP_CAS)(volatile int64_t *Target, int64_t Exchange, int64_t Comparand);

// 在 Keys[0..Slots) 里按 Key 认领一格。0 表示空格，Key 不能为 0（RkgQaiLogKey 置最高位保证非 0）。并发调用者对同一
//   个新组合只有一个拿到 NEW：空格由比较交换占用，后到者读到同一个键得 SEEN。
static __inline uint32_t
RkgLogDedupClaim (volatile int64_t *Keys, uint32_t Slots, int64_t Key, RKG_LOG_DEDUP_CAS Cas)
{
  uint32_t I;

  for (I = 0u; I < Slots; I++) {
    int64_t Old = Cas(&Keys[I], Key, 0);

    if (Old == 0) {
      return RKG_LOG_DEDUP_NEW;
    }
    if (Old == Key) {
      return RKG_LOG_DEDUP_SEEN;
    }
  }
  return RKG_LOG_DEDUP_FULL;
}

// 接口查询日志的键：最高位恒 1（非 0），类型取低 16 位、细分取低 8 位、状态码 32 位，各占自己的位段，互不覆盖
static __inline int64_t
RkgQaiLogKey (uint32_t Type, uint32_t Status, uint32_t Sub)
{
  return (int64_t)(((uint64_t)1u << 63) | ((uint64_t)(Type & 0xFFFFu) << 40) | ((uint64_t)(Sub & 0xFFu) << 32) |
                   (uint64_t)Status);
}

// ---- HDCP 查询的端口号 -----------------------------------------------------------------------------------------------
// 端口号只能是 0..PortCount-1（本板两个口：0 是 HDMI0，1 是 HDMI1）。端口号先于显示上下文判
static __inline uint32_t
RkgEscHdcpPortOk (uint32_t Port, uint32_t PortCount)
{
  return (Port < PortCount) ? 1u : 0u;
}

// ---- 分发层的放行判定 -----------------------------------------------------------------------------------------------
// 管理级码（带 RKGPU_ESCF_ADMIN）逐项复核，次序是：码要带的设备 → 建设备的进程是 elevated 管理员 → 调用线程的有效
//   令牌是 elevated 管理员 → 不是虚拟机进程 → 0x811、0x812 的开关。前四项与加这两条规则之前相同（虚拟机进程照旧
//   拒绝：它的设备管理员位恒为 0，在第二位就被拒）；第五位是本项目唯一的例外，只关 0x811 READ_PHYS 与 0x812
//   WRITE_PHYS 两个码。渲染级与公开级码只看设备位这一项。
// 输入是分发层在现场取的六项事实：本函数不取令牌、不读注册表、不加锁。
#define RKG_ESC_ADMIT_OK                0u   // 放行
#define RKG_ESC_ADMIT_NO_DEVICE         1u   // 码要带设备，而 hDevice 不是本适配器的设备
#define RKG_ESC_ADMIT_DEVICE_NOT_ADMIN  2u   // 管理级码，而设备不是 elevated 管理员建的（含虚拟机进程建的设备）
#define RKG_ESC_ADMIT_THREAD_NOT_ADMIN  3u   // 管理级码，设备是管理员建的，而调用线程的有效令牌不是 elevated 管理员
#define RKG_ESC_ADMIT_VM                4u   // 管理级码来自虚拟机进程（管理员设备上的来宾调用）
#define RKG_ESC_ADMIT_PHYS_OFF          5u   // 0x811、0x812 而开关 Parameters\DiagPhysAccess 不是 1

// 开关的判定：只有 REG_DWORD 且取值为 1 才算开。没有这个值、类型不对、值为别的都按关，三种原因分开写日志。
#define RKG_ESC_PHYS_MISSING            0u   // 没有这个值（键在、值名不存在）
#define RKG_ESC_PHYS_WRONG_TYPE         1u   // 有这个值，但不是 REG_DWORD
#define RKG_ESC_PHYS_NOT_ONE            2u   // REG_DWORD，取值不是 1
#define RKG_ESC_PHYS_ON                 3u   // REG_DWORD，取值为 1

// 读注册表的结果（device.c 给）：读到 REG_DWORD、没有这个值、类型不对
#define RKG_ESC_PHYS_READ_FOUND         0u
#define RKG_ESC_PHYS_READ_MISSING       1u
#define RKG_ESC_PHYS_READ_WRONG_TYPE    2u

// 读回结果与取值 → RKG_ESC_PHYS_*。Read 不是 FOUND 时 Value 不看。
static __inline uint32_t
RkgEscPhysSwitch (uint32_t Read, uint32_t Value)
{
  if (Read != RKG_ESC_PHYS_READ_FOUND) {
    return (Read == RKG_ESC_PHYS_READ_WRONG_TYPE) ? RKG_ESC_PHYS_WRONG_TYPE : RKG_ESC_PHYS_MISSING;
  }
  return (Value == 1u) ? RKG_ESC_PHYS_ON : RKG_ESC_PHYS_NOT_ONE;
}

typedef struct _RKG_ESC_ADMIT_IN {
  uint32_t Code;         // 信封里的码
  uint32_t Flags;        // 码表里这个码的属性（RKGPU_ESCF_*）
  uint32_t HasDevice;    // hDevice 是本适配器设备表里的设备（1/0）
  uint32_t DeviceAdmin;  // 那个设备的 RKG_DEVICE.IsAdmin（1/0）
  uint32_t ThreadAdmin;  // 调用线程的有效令牌是 elevated 管理员（1/0）
  uint32_t CallerVm;     // 调用方是虚拟机进程（1/0）
  uint32_t PhysState;    // Parameters\DiagPhysAccess 的判定（RKG_ESC_PHYS_*）
} RKG_ESC_ADMIT_IN;

// 返返回 RKG_ESC_ADMIT_*。DeviceAdmin、ThreadAdmin、CallerVm、PhysState 只在管理级码上用到；调用方没取的那几项写 0。
static __inline uint32_t
RkgEscAdmit (const RKG_ESC_ADMIT_IN *In)
{
  if ((In->Flags & (RKGPU_ESCF_DEVICE | RKGPU_ESCF_ADMIN)) != 0u && In->HasDevice == 0u) {
    return RKG_ESC_ADMIT_NO_DEVICE;
  }
  if ((In->Flags & RKGPU_ESCF_ADMIN) == 0u) {
    return RKG_ESC_ADMIT_OK;                         // 渲染级与公开级码不核管理员位、来宾位与开关
  }
  if (In->DeviceAdmin == 0u) {
    return RKG_ESC_ADMIT_DEVICE_NOT_ADMIN;
  }
  if (In->ThreadAdmin == 0u) {
    return RKG_ESC_ADMIT_THREAD_NOT_ADMIN;
  }
  if (In->CallerVm != 0u) {
    return RKG_ESC_ADMIT_VM;
  }
  if ((In->Code == RKGPU_ESC_READ_PHYS || In->Code == RKGPU_ESC_WRITE_PHYS) && In->PhysState != RKG_ESC_PHYS_ON) {
    return RKG_ESC_ADMIT_PHYS_OFF;
  }
  return RKG_ESC_ADMIT_OK;
}

// ---- 0xE12 BO_CPU_SYNC 的入参判定 ------------------------------------------------------------------------------------
// 用户态在映射边界给一段自己的映射地址与长度，内核按它做一次缓存维护。判定与取整单独放在这里，内核（escape.c 的
//   RkgEscBoCpuSync）与主机单测（test/core/test_escpolicy.c）同一份：入参里的四样东西逐个核，不合法时给出原因码。
// 用户态地址的上限由调用者给（内核传 MmUserProbeAddress 的值）；页大小同样由调用者给（内核传 4096），这样子 x64
//   主机上也能跑同一份判定。
//   Op     只能是 0（clean）或 1（clean + invalidate）；
//   Bytes  1..RKGPU_BO_CPU_SYNC_MAX_BYTES（4 MiB），0 或超上限都拒（超上限由用户态分段发）；
//   Va     非 0、小于用户态上限、Va + Bytes 不溢出且仍不超过上限；
//   取整   起点向下取整到页、长度向上取整到页（缓存维护按页做，粒度与缓存行无关：按 VA 的维护不看内存类型，
//          一条 dc civac 作用到整个缓存行，页边界之外的字节不会被别的映射看到）。
#define RKG_BO_SYNC_OK          0u   // 入参合法，*Plan 已填
#define RKG_BO_SYNC_BAD_OP      1u   // Op 不是 0 或 1
#define RKG_BO_SYNC_BAD_BYTES   2u   // Bytes 为 0 或超过 RKGPU_BO_CPU_SYNC_MAX_BYTES
#define RKG_BO_SYNC_BAD_RANGE   3u   // Va 为 0、越过用户态上限、或 Va + Bytes 溢出

typedef struct _RKG_BO_SYNC_PLAN {
  uint64_t Start;    // 页对齐的起点
  uint32_t Bytes;    // 页对齐的字节数
  uint32_t Pages;    // Bytes / PageSize
  uint32_t Op;       // 0 clean、1 clean + invalidate（原样带出）
  uint32_t Pad;
} RKG_BO_SYNC_PLAN;

static __inline uint32_t
RkgEscBoSyncPlan (uint64_t Va, uint32_t Bytes, uint32_t Op, uint64_t UserLimit, uint32_t PageSize, RKG_BO_SYNC_PLAN *Plan)
{
  uint64_t Start;
  uint64_t End;

  Plan->Start = 0ull;
  Plan->Bytes = 0u;
  Plan->Pages = 0u;
  Plan->Op = Op;
  Plan->Pad = 0u;
  if (Op != RKGPU_BO_CPU_SYNC_OP_CLEAN && Op != RKGPU_BO_CPU_SYNC_OP_CLEAN_INVALIDATE) {
    return RKG_BO_SYNC_BAD_OP;
  }
  if (Bytes == 0u || Bytes > RKGPU_BO_CPU_SYNC_MAX_BYTES || PageSize == 0u) {
    return RKG_BO_SYNC_BAD_BYTES;
  }
  if (Va == 0ull || Va >= UserLimit || (uint64_t)Bytes > UserLimit - Va) {
    return RKG_BO_SYNC_BAD_RANGE;
  }
  Start = Va & ~((uint64_t)PageSize - 1ull);
  End = (Va + (uint64_t)Bytes + (uint64_t)PageSize - 1ull) & ~((uint64_t)PageSize - 1ull);
  if (End <= Start || End > UserLimit || (End - Start) > 0xFFFFFFFFull) {
    return RKG_BO_SYNC_BAD_RANGE;
  }
  Plan->Start = Start;
  Plan->Bytes = (uint32_t)(End - Start);
  Plan->Pages = (uint32_t)((End - Start) / (uint64_t)PageSize);
  return RKG_BO_SYNC_OK;
}
