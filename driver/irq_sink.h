// irq_sink.h：hw.c 回调上层的登记表 RKG_IRQ_SINKS——单入口 ISR/DPC 认领与处理的两个域（显示、视频，Domain[] 的
//   次序即优先级）、DPC 每路处理里的引擎转发与 GLB 事件、进 BROKEN 时的固件接口停止通知、上下电序列的 vop_mmu 读数。
//   device.c 的 AddDevice 登记一份静态常量表（kRkgIrqSinks），hw.c 只经它分派；只包含 rk3588gpu.h，不包含显示、视频、
//   调度的头。取值与理由见 docs\kmd\hw-access\interrupts\design.md 的"回调上层的表"。
// 文档：KMD-HW-IRQ
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"

#define RKG_IRQ_SINK_DISP  0u   // Domain[] 下标 = 优先级：显示（VOP2）排第一
#define RKG_IRQ_SINK_VID   1u   // 视频
#define RKG_IRQ_SINK_COUNT 2u

// 与 GPU 不同电源域、在 HwOn 判断之前认领的一个域。hw.c 的 RkgDxgkInterruptRoutine 按 Domain[] 的次序调每个域的 Isr
//   （每个都调、不短路，各自清自己的电平源），RkgDxgkDpcRoutine 在 KeSetEvent 之后、DxgkCbNotifyDpc 之前按同一次序调
//   每个域的 Dpc。两个入口在域没有起来时都安全返回（显示没有上下文时返回 FALSE，视频不在运行的单元不读窗口）。
typedef struct _RKG_IRQ_SINK {
  PCSTR Name;                                                      // "disp"、"vid"（kshim 黄金清单用）
  // 认领：TRUE = 本域认领了这次中断（已清源、记位并排了 DPC）。DIRQL；不写日志、不拿锁。
  //   显示 dispout_irq.c 的 RkgDispIsr，视频 video_hw.c 的 RkgVidIsrAll
  BOOLEAN (*Isr)(_Inout_ struct _GPU_DEVICE *Dev);
  // 本域待处理的事（显示：上报 VSYNC；视频：作业判定与各单元的 DPC）。DISPATCH。
  //   显示 dispout_irq.c 的 RkgDispDpc，视频 video_hw.c 的 RkgVidDpcAll
  _IRQL_requires_(DISPATCH_LEVEL) VOID (*Dpc)(_Inout_ struct _GPU_DEVICE *Dev);
} RKG_IRQ_SINK;

// hw.c 回调上层只经这张表：device.c 的 AddDevice 经 GpuIrqInitLines 登记一份静态常量表，早于把设备上下文交给 dxgkrnl，
//   设备生命期内不变，ISR 因此无锁读它；hw.c 不判表指针为空（同 RtpmHub.Sinks）。Domain[] 的次序就是 ISR 认领与 DPC
//   处理的次序，ISR 每个域都调、不短路。新增与 GPU 不同电源域的域只改 RKG_IRQ_SINK_COUNT 与 device.c 的表。
typedef struct _RKG_IRQ_SINKS {
  RKG_IRQ_SINK Domain[RKG_IRQ_SINK_COUNT];
  // 一路中断的引擎转发：hw.c 的 GpuIrqDpcLine 在 HwRundown 之外、日志限速之前调，把引擎态的 JOB 位（CSG + GLOBAL）与
  //   MMU 的 AS 故障位转给调度线程；返回 TRUE = 引擎已接收（不在 OFF）。engine.c 的 RkgEngineOnIrq。DISPATCH
  _IRQL_requires_(DISPATCH_LEVEL) BOOLEAN (*EngineLine)(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG Index, _In_ ULONG Bits);
  // GLB 事件（GLB_IDLE 应答）：hw.c 的 GpuIrqDpcLine 在 HwRundown 之内、JOB 路有 GLOBAL_IF 位时调。iface.c 的
  //   GpuIfaceGlbEvents（看 IfaceReady）。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*GlbEvents)(_In_ struct _GPU_DEVICE *Dev);
  // 进 BROKEN 时停固件接口（在 ReqLock 下清 IfaceReady，之后 DPC 不再访问共享段）：hw.c 的 GpuEnterBroken 在
  //   HwState = BROKEN 之前调。iface.c 的 GpuIfaceStop。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*GlbStop)(_In_ struct _GPU_DEVICE *Dev);
  // 诊断只读：GPU 断电之前（On = 0，hw.c 的 GpuPowerSeqOff 在电源域还开着时）与上电之后（On = 1，GpuPowerSeqOn 在总线
  //   接回之后）各一次，写两组 vop_mmu 的读数。vopmmu.c 的 RkgVopMmuNoteGpuPower（没有窗口时只写 "not read"）
  VOID (*GpuPowerNote)(_In_ uint32_t On);
} RKG_IRQ_SINKS;
