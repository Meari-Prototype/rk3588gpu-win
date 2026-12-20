// cpuev_calc.c：内核态 CPU 事件的纯判定——CreateCpuEvent 的参数原因码与原因名，以及已知 Escape CPUEVENTUSAGE 的用途、
// 长度与类型判定。
// 文档：KMD-UAPI-CPUEV
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据 docs/kmd/uapi/cpu-event/design.md 的 KMD-UAPI-CPUEV-CREATE 一节（建对象的判定次序）与 KMD-UAPI-CPUEV-USAGE 一节（用途码），以及 platform.md（系统侧的调用条件
// 与实参）。
// 本文件不包含 ntddk.h 与 rk3588gpu.h，类型用定宽整数，才能进主机单测 test/run-core.ps1 的 KMD-UAPI-CPUEV 组；
// 内核侧（cpuev.c）编同一份。vmpolicy.h 只为一处：已知 Escape 的类型号 2（RKG_PV_KNOWNESC_CPUEVENT_USAGE）。
#include "cpuev.h"
#include "vmpolicy.h"

// CreateCpuEvent 的判定，次序固定：
//   1. 入参为空 → 拒绝。后面几项都要从结构里取，先核结构本身。
//   2. Flags.Value 不为 0 → 拒绝。头文件的 DXGK_CREATECPUEVENTFLAGS 只有一个 32 位保留位，非 0 的值没有定义；
//      系统当前恒传 0。
//   3. hKmdDevice 认不得或不属于本适配器 → 拒绝。系统传给驱动的是 CreateDevice 写回的设备句柄，按指针与 Magic
//      认出之后还要核它属于当前适配器（句柄在其它适配器上时不能挂到这条链上）。
//   4. hDxgCpuEvent 为空 → 拒绝。系统新分配的对象指针是驱动的 hEvent，没有它就无法置位。
//   5. 其余 → 合格。
uint32_t
RkgCpuevCreateVerdict (uint32_t ArgsNull, uint32_t FlagsValue, uint32_t DeviceOk, uint32_t DxgEventNull)
{
  if (ArgsNull != 0u) {
    return RKG_CPUEV_R_ARGS;
  }
  if (FlagsValue != 0u) {
    return RKG_CPUEV_R_FLAGS;
  }
  if (DeviceOk == 0u) {
    return RKG_CPUEV_R_DEVICE;
  }
  if (DxgEventNull != 0u) {
    return RKG_CPUEV_R_DXG_EVENT;
  }
  return RKG_CPUEV_CREATE_OK;
}

// CPUEVENTUSAGE 的用途判定，次序固定（design.md 的 KMD-UAPI-CPUEV-USAGE 一节）：
//   1. Usage[0] 含保留位 → 拒绝。五个种类位（RKG_CPUEV_KIND_*）之外的位没有定义；系统将来的新种类要先在共享头登记。
//   2. Usage[2]～Usage[7] 不全为 0 → 拒绝。这一段保留给后续版本，非 0 的值当前没有含义，接受下来等于静默丢弃。
//   3. 其余（含 Usage[0] 为 0）→ 接受。0 表示停用这个对象，不是错误。
uint32_t
RkgCpuEvUsageVerdict (uint32_t Usage0, const uint32_t *Tail, uint32_t TailCount)
{
  uint32_t I;

  if ((Usage0 & ~(uint32_t)RKG_CPUEV_KIND_ALL) != 0u) {
    return RKG_CPUEV_R_USAGE_RESERVED;
  }
  for (I = 0u; I < TailCount; I++) {
    if (Tail[I] != 0u) {
      return RKG_CPUEV_R_USAGE_TAIL;
    }
  }
  return RKG_CPUEV_USAGE_OK;
}

// 已知 Escape 的长度判定。系统只核私有数据不小于 0x30（只核下限，见 platform.md），驱动侧按设计取"等于结构大小"：
// 多出的字节没有定义，接受下来就分不清是调用方多写了还是别的结构。
uint32_t
RkgCpuEvUsageSizeVerdict (uint32_t Size)
{
  return (Size == (uint32_t)sizeof(RKG_CPUEV_USAGE_ESCAPE)) ? RKG_CPUEV_USAGE_OK : RKG_CPUEV_R_USAGE_SIZE;
}

// 私有数据是不是 CPUEVENTUSAGE。长度不够读出开头 4 字节的类型字段时按"不是"处理：这时交给其余已知 Escape 的处理，
// 安全虚拟机的那一路会写 type short，宿主按信封校验失败。
uint32_t
RkgCpuEvUsageTypeIs (uint32_t DataSize, uint32_t Type)
{
  if (DataSize < (uint32_t)sizeof(uint32_t)) {
    return 0u;
  }
  return (Type == RKG_PV_KNOWNESC_CPUEVENT_USAGE) ? 1u : 0u;
}

// 环里已有的一项 Have 是否覆盖新项 New：按 Have 置位的对象包含按 New 会置位的全部对象。三条都要成立：
//   * 种类位：Have 含 New 的全部种类位（收缩项是几位的并集，普通项是一位）；
//   * 目标：Have 是全部目标，或与 New 是同一个指针（普通项一位种类，同种类按同一口径解释目标）；
//   * 组号：Have 是任意组，或与 New 同号。
static uint32_t
RkgCpuEvItemCovers (const RKG_CPUEV_RING_ITEM *Have, const RKG_CPUEV_RING_ITEM *New)
{
  if ((Have->Kind & New->Kind) != New->Kind) {
    return 0u;
  }
  if (Have->Target != RKG_CPUEV_TARGET_ALL && Have->Target != New->Target) {
    return 0u;
  }
  if (Have->Group != RKG_CPUEV_GROUP_ANY && Have->Group != New->Group) {
    return 0u;
  }
  return 1u;
}

// 待报环的合并（design.md 的"置位路径"）。次序：已有一项覆盖新项 → 不入环；未满 → 追加；满了 → 收缩为一项。
// 收缩的取值：环里全部项与新项的种类位的并集、全部目标、任意组。工作项一次取空整个环，环里的项此刻都还没有交给
// 工作项，所以收缩必须保住每一种已经到达的事件：并集保住种类，全部目标与任意组保住每一个对象（组过滤的对象也在内）。
// 代价是多报：别的进程、别的组、带组过滤而原本不该收到页错误与复位的对象这一轮也被叫醒。CPU 事件只负责叫醒，
// 用户态醒来后自己取结果，多叫醒一次只多一次查询；少报则让等待的一方睡下去。工作项对每个对象每轮只置位一次。
// Count 大于容量时按容量处理（调用方不应给出这种值）。
uint32_t
RkgCpuEvRingMerge (RKG_CPUEV_RING_ITEM *Ring, uint32_t Count, const RKG_CPUEV_RING_ITEM *New)
{
  uint32_t Kinds;
  uint32_t I;

  if (Count > RKG_CPUEV_RING_CAP) {
    Count = RKG_CPUEV_RING_CAP;
  }
  if (New == NULL) {
    return Count;
  }
  for (I = 0u; I < Count; I++) {
    if (RkgCpuEvItemCovers(&Ring[I], New) != 0u) {
      return Count;                                   // 已被覆盖：工作项按那一项置位时 New 的对象都在内
    }
  }
  if (Count < RKG_CPUEV_RING_CAP) {
    Ring[Count] = *New;
    return Count + 1u;
  }
  Kinds = New->Kind;
  for (I = 0u; I < Count; I++) {
    Kinds |= Ring[I].Kind;
  }
  Ring[0].Kind = Kinds;
  Ring[0].Group = RKG_CPUEV_GROUP_ANY;
  Ring[0].Target = RKG_CPUEV_TARGET_ALL;
  return 1u;
}

// 环里的一项要不要置位这个对象，次序固定（design.md 的 KMD-UAPI-CPUEV-USAGE 一节）：种类位 → 目标 → 组号。
uint32_t
RkgCpuEvMatch (uint32_t Kinds, uint32_t GroupFilter, uint32_t Kind, uint32_t TargetSame, uint32_t All, uint32_t Group)
{
  if ((Kinds & Kind) == 0u) {
    return 0u;                                        // 含 Kinds 为 0（还没收到用途或已停用）
  }
  if (All == 0u && TargetSame == 0u) {
    return 0u;                                        // 事件带目标，而对象不是那个设备或进程
  }
  if (GroupFilter != 0u && Group != RKG_CPUEV_GROUP_ANY && Group != GroupFilter) {
    return 0u;                                        // 组过滤只放过同号组（0 号的页错误、复位、调试也一样拦住）；
                                                      // 环满收缩成的任意组一项放过
  }
  return 1u;
}

// 把环里的一项与一个对象的两个指针比一遍，再交给 RkgCpuEvMatch。目标按种类解释：组故障与页错误按进程，CPUEV_FIRE
// 按设备，引擎复位不看目标。这一层也进主机单测，避免"事件源传进程、匹配却比设备"这类错配。
uint32_t
RkgCpuEvObjectMatch (uint32_t Kinds, uint32_t GroupFilter, uint32_t Kind, uint64_t Device, uint64_t Process,
                     uint64_t Target, uint32_t Group)
{
  uint64_t ObjTarget;
  uint32_t Same;

  switch (Kind) {
  case RKG_CPUEV_KIND_GROUP_FAULT:                   // 组故障的目标是组的进程
  case RKG_CPUEV_KIND_PAGE_FAULT:                    // 页错误的目标是故障 VM 的进程
    ObjTarget = Process;
    break;
  case RKG_CPUEV_KIND_DEBUG:                         // CPUEV_FIRE 的目标是调用者的设备
    ObjTarget = Device;
    break;
  default:                                           // RKG_CPUEV_KIND_RESET、DISPLAY_CHANGE，以及环满收缩成的几位并集
    ObjTarget = RKG_CPUEV_TARGET_ALL;                //（目标恒为全部；DISPLAY_CHANGE 的源不含设备指针）
    break;
  }
  Same = (Target != RKG_CPUEV_TARGET_ALL && ObjTarget == Target) ? 1u : 0u;
  return RkgCpuEvMatch(Kinds, GroupFilter, Kind, Same, (Target == RKG_CPUEV_TARGET_ALL) ? 1u : 0u, Group);
}

// 日志用的英文名。同一原因只在第一次写全行（计数在 RKG_CPUEV_DEV.Refused），行里带这个名字。
const char *
RkgCpuevReasonName (uint32_t Reason)
{
  static const char *const Names[RKG_CPUEV_R_COUNT] = {
    [RKG_CPUEV_CREATE_OK]         = "accepted",
    [RKG_CPUEV_R_OS_OFF]          = "the OS did not enable KMD_SIGNAL_CPU_EVENT",
    [RKG_CPUEV_R_ARGS]            = "the DDI arguments are NULL",
    [RKG_CPUEV_R_FLAGS]           = "the flags value is not 0 (the header defines only a reserved field)",
    [RKG_CPUEV_R_DEVICE]          = "hKmdDevice is not a device of this adapter",
    [RKG_CPUEV_R_DXG_EVENT]       = "hDxgCpuEvent is NULL",
    [RKG_CPUEV_R_HANDLE]          = "hKmdCpuEvent is not a CPU event object of this adapter",
    [RKG_CPUEV_R_NO_MEMORY]       = "out of memory for the CPU event object",
    [RKG_CPUEV_R_USAGE_SIZE]      = "PrivateDriverDataSize is not sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE)",
    [RKG_CPUEV_R_USAGE_DEVICE]    = "hDevice is not a device of this adapter",
    [RKG_CPUEV_R_USAGE_HANDLE]    = "hKmdCpuEvent is not a CPU event object of this device",
    [RKG_CPUEV_R_USAGE_RESERVED]  = "Usage[0] has reserved kind bits set",
    [RKG_CPUEV_R_USAGE_TAIL]      = "Usage[2] to Usage[7] are not all 0",
  };

  return (Reason < RKG_CPUEV_R_COUNT && Names[Reason] != NULL) ? Names[Reason] : "?";
}
