// core_state.c：被各层共用的核心状态服务——状态名（GpuStateName）、DriverEntry 登记的驱动对象、诊断开关
//   Parameters\DiagPhysAccess 的运行时重读，以及视频与显示文件读"整卡复位进行中"的窄入口（RkgHostTdrActive）。
//   叶子文件：只调 log.c 与头文件内联函数，不调别的驱动源文件。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-START、KMD-LC-ENTRY、KMD-DIAG-DESC、KMD-RCV-TDR
//
// 声明在 rk3588gpu.h 与 host_tdr.h。
#include "wddmif.h"
#include "host_tdr.h"                                // RkgHostTdrActive：视频与显示文件读整卡复位进行中的窄入口
#include "escape_calc.h"                             // RkgEscPhysSwitch：物理地址读写开关 Parameters\DiagPhysAccess 的读回判定

// 状态名
_Use_decl_annotations_
PCSTR
GpuStateName (ULONG HwState)
{
  static const PCSTR Names[] = { "OFF", "ON", "FW_LOADED", "FW_RUNNING", "BROKEN", "OFF_KEPT" };
  return (HwState < ARRAYSIZE(Names)) ? Names[HwState] : "?";
}

// DriverEntry 交来的本驱动的驱动对象（DriverEntry 经 RkgSetDriverObject 登记）。设备接口通知（IoRegisterPlugPlayNotification）
// 与延迟工作项（IoInitializeWorkItem）以它作 IoObject 绑定本驱动映像引用：前者要本驱动的驱动对象作归属，后者由系统在排队与
// 执行期间为它保持一份引用；ACPI 的物理设备对象的驱动对象不对。DriverEntry 之后只读。
static PDRIVER_OBJECT g_RkgDriverObject;

// DriverEntry 交来本驱动的驱动对象。PASSIVE，只调一次。
_Use_decl_annotations_
VOID
RkgSetDriverObject (_In_opt_ PDRIVER_OBJECT DriverObject)
{
  g_RkgDriverObject = DriverObject;
}

// 返回 DriverEntry 登记的本驱动对象，供设备接口通知与延迟工作项等绑定本驱动映像引用。任意 IRQL，只读。
PDRIVER_OBJECT
RkgDriverObject (VOID)
{
  return g_RkgDriverObject;
}

// 判定结果的简短说法，只用于运行时重读的那一行日志（启动行自己按三种状态拼出取值说明）。
static PCSTR
GpuDiagPhysStateText (ULONG State)
{
  switch (State) {
  case RKG_ESC_PHYS_ON:         return "on";
  case RKG_ESC_PHYS_NOT_ONE:    return "off (the value is not 1)";
  case RKG_ESC_PHYS_WRONG_TYPE: return "off (not a REG_DWORD)";
  default:                      return "off (the value is absent)";
  }
}

// 诊断开关 Parameters\DiagPhysAccess 在运行时重读（0x811 READ_PHYS 与 0x812 WRITE_PHYS 每次判定之前调一次，
// 见 escape.c 的 RkgDxgkEscape）：读法与判定同 StartDevice，只有 REG_DWORD 1 才算开，没有这个值、类型不对、取值是
// 别的三种状态分开。状态或取值变了写一行 'I'，没变不写（诊断 Escape 每笔都读一次，不能每笔落一行）。
// 键打不开时按"没有这个值"处理，与 StartDevice 的口径相同。PASSIVE。
// *State/*Value 交回这一次读到的结果，调用者用它们写这一笔的拒绝行，不依赖可能被下一笔改掉的适配器字段。
VOID
GpuDiagPhysAccessRefresh (_In_ PGPU_DEVICE Dev, _Out_ PULONG State, _Out_ PULONG Value)
{
  HANDLE   Key = NULL;
  NTSTATUS St;
  NTSTATUS ReadSt = STATUS_OBJECT_NAME_NOT_FOUND;   // 键打不开 = 没有这个值（同 GpuReadStartParams）
  ULONG    Val = 0;
  ULONG    NewState;
  ULONG    OldState;
  ULONG    OldValue;

  if (State == NULL || Value == NULL) {
    return;
  }
  if (Dev == NULL) {
    *State = RKG_ESC_PHYS_MISSING;
    *Value = 0;
    return;
  }
  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (NT_SUCCESS(St)) {
    ReadSt = GpuRegQueryULong(Key, L"DiagPhysAccess", &Val);
    ZwClose(Key);
  }
  NewState = RkgEscPhysSwitch(NT_SUCCESS(ReadSt) ? RKG_ESC_PHYS_READ_FOUND :
                              ((ReadSt == STATUS_OBJECT_NAME_NOT_FOUND) ? RKG_ESC_PHYS_READ_MISSING :
                                                                          RKG_ESC_PHYS_READ_WRONG_TYPE),
                              Val);
  OldState = Dev->DiagPhysAccess;
  OldValue = Dev->DiagPhysValue;
  Dev->DiagPhysAccess = NewState;
  Dev->DiagPhysValue = Val;
  *State = NewState;
  *Value = Val;
  if (NewState != OldState || Val != OldValue) {
    GpuLog('I', "escape diag phys access: Parameters\\DiagPhysAccess %s -> %s (0x%lx -> 0x%lx); 0x811 and 0x812 read the "
           "switch again for each escape, no GPU device restart needed", GpuDiagPhysStateText(OldState),
           GpuDiagPhysStateText(NewState), OldValue, Val);
  }
}

// 整卡复位进行中（引擎上下文的 Tdr.Active 非 0）时 TRUE，没有引擎上下文时 FALSE。互锁读，契约见 host_tdr.h。
_Use_decl_annotations_
BOOLEAN
RkgHostTdrActive (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = Dev->Eng;

  return (Eng != NULL && InterlockedCompareExchange(&Eng->Tdr.Active, 0, 0) != 0) ? TRUE : FALSE;
}
