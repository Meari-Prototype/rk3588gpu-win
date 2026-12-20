// device.c：WDDM 适配器的生命周期 DDI——AddDevice、StartDevice（资源解析与自动 bringup）、StopDevice、RemoveDevice、Unload、
//   ResetDevice、SetPowerState（D0/D3/关机），以及设备启停层的编排：冷 bringup、冷拆除（GpuQuiesce）、D3 温断电与 D0 温重启、
//   BROKEN 态（GpuEnterBroken）。
// SPDX-License-Identifier: MIT
// Copyright 2018 Marty E. Plummer <hanetzer@startmail.com>
// Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>
// Copyright 2023 Collabora ltd.
// Copyright 2025 ARM Limited. All rights reserved.
// Copyright (c) 2026 Meari
// 上面的上游版权行照 Linux drivers/gpu/drm/panthor/panthor_device.c 保留；panthor 按其双许可中的 MIT 使用。
//
// 文档：KMD-LC-START、KMD-PWR-DPWR、KMD-HIB-WARM、KMD-HIB-CYCLE、KMD-PWR-DVFS、KMD-PWR-THERM
//
// 设备启停层按 panthor 的组织方式划分 [参考: ref/linux/panthor/panthor_device.c:139-145、:590-606]：固件、MMU、GPU 各自提供
// 停机函数（fw.c GpuFwPreReset、mmu.c GpuMmuSuspend、hw.c GpuGpuSuspend），本文件的冷拆除与温断电、fw.c 的整卡复位都由它们
// 组合；D3 与 D0 各只有一份编排（GpuAdapterPowerDownLocked、GpuAdapterPowerUpLocked），SetPowerState 与电源循环测试
// （Escape 0x813 的 RkgPowerCycleTest）都调用它们。
//
// StartDevice 自行完成 bringup：按上电 → 软复位 → L2 上电 → 固件装载（驱动自读固件文件）→ 固件启动 → 引擎启动的顺序做完，
// 失败则 StartDevice 失败并撤销已做的步骤。拆除分到 StopDevice（硬件）、RemoveDevice（软件）与 SetPowerState(D3)；
// 关机时 StopDevice 与 D3 两处都做，幂等，日志按容忍式落盘。
// StartDevice 故障注入 Parameters\StartFailAt（缺省 0 = 关）：GpuReadStartFailAt 在 StartDevice 开头读，GpuStartFailHit 在 10 个
// 注入点按"该步失败"处理（返回该步真实失败的状态码）；bit 8 让撤销中的 L2 下电报一次超时（模拟，走 BROKEN 分支）。
#include "gpuversion.h"                              // GPU_DRIVER_VERSION：驱动版本串（取自 MSBuild 属性 Rk3588GpuVersion，见 gpuversion.h），本文件报告它
#include "ddilevel.h"                                // RkgDdiLevelName(RKG_DDI_LEVEL)：start device 行打出接口级别。
                                                     // 也在缺全局宏时按 RKG_DDI_LEVEL 定义 DXGKDDI_INTERFACE_VERSION（单文件编译用）
#include "wddmif.h"
#include "reset.h"                                   // GpuFwReloadAndStart（D0 温重启与整卡复位共用）
#include "fwpath.h"                                  // 启动行按与 fw.c 相同的判据给出第一次要读的固件路径
#include "dispout.h"                                 // RkgDispCreate/RkgDispDestroy（设备生命周期挂钩）
#include "video_calc.h"                              // 视频窗口的识别（RkgVidCalcWinFromRes，header-only）
#include "video_av1_calc.h"                          // AV1 两块窗口的识别（RkgVidAv1CalcWinFromRes，header-only）
#include "video_venc_calc.h"                         // 编码核 0/1 四块窗口的识别（RkgVidVencCalcWinFromRes，header-only）
#include "vopmmu.h"                                  // vop_mmu 寄存器窗口的识别（RkgVopMmuCalcWinFromRes，header-only）
#include "etw.h"                                     // RkgEtwUninit（卸载时注销自己的 ETW provider）
#include "diaginfo.h"                                // CollectDiagnosticInfo 的字符串与数据块长度（header-only）
#include "pwrsave.h"                                 // RkgPsPowerRoute（D3 温路径还是冷路径）
#include "hwq.h"                                     // RkgHwSchPlan / RkgHwSchLoadValue（硬件调度的特性握手）
#include "feature.h"                                 // RkgFeatureGetSystemInterface / RkgFeatureQueryOsEnabled
                                                     // （特性握手的三条查询路径，系统特性接口不可用时按编译级别退回）
#include "dispout_hwfq.h"                            // 硬件翻转队列的声明判定与开关常量（结果存 Dev->Hwfq）
#include "gpudvfs.h"                                 // GpuDvfsPick 等选档纯函数（本文件的选档线程使用）
#include "gputhermal.h"                              // 温度换算与温度上限档的升降（选档线程用）
#include <poclass.h>                                 // THERMAL_COOLING_INTERFACE 与两个散热回调
#include "startleft.h"                               // 残留状态恢复的复位后核对（RkgStartLeftCheck，header-only）
#include "jobseq.h"                                  // JS_FLUSH_ID_*、JS_FLUSH_OP_*：作业序言的缓存刷新开关的取值
#include "escape_calc.h"                             // RkgEscPhysSwitch：物理地址读写开关 Parameters\DiagPhysAccess 的读回判定
#include "suspack.h"                                 // RKG_OOM_TEST_US_MAX、RkgSuspOomTestUs：tiler OOM 诊断注入开关的归一；RKG_OOM_HOLD_CAP_US 进启动行

// 开发板实测的请求大小；两个 ARM64 驱动变体均必须使用同一接口布局。
C_ASSERT(sizeof(THERMAL_COOLING_INTERFACE) == 56);

// pwrsave.h 抄的 HwState 与关机系 ActionType 编号必须与 rk3588gpu_ioctl.h / ntpoapi.h 一致
// （纯函数 RkgPsPowerRoute 在主机单测里也按这套编号运行）。按 engine.c 的写法钉住，防止两个头文件漂移。
C_ASSERT(RK3588GPU_HW_OFF == RKG_PS_HW_OFF && RK3588GPU_HW_ON == RKG_PS_HW_ON &&
         RK3588GPU_HW_FW_LOADED == RKG_PS_HW_FW_LOADED && RK3588GPU_HW_FW_RUNNING == RKG_PS_HW_FW_RUNNING);
C_ASSERT(RK3588GPU_HW_BROKEN == RKG_PS_HW_BROKEN && RK3588GPU_HW_OFF_KEPT == RKG_PS_HW_OFF_KEPT);
C_ASSERT(PowerActionShutdown == RKG_PS_ACTION_SHUTDOWN && PowerActionShutdownReset == RKG_PS_ACTION_SHUTDOWN_RESET &&
         PowerActionShutdownOff == RKG_PS_ACTION_SHUTDOWN_OFF);
// startleft.h 的 GPU_STATUS_ACTIVE 是 panthor_gpu_regs.h 的 BIT(0)；MCU_STATUS_DISABLED 取自 regs.h，与 panthor_fw_regs.h 相同
C_ASSERT(GPU_STATUS_ACTIVE == 0x1u && MCU_STATUS_DISABLED == 0u);

// 选档线程的生命周期（函数体在 StopDevice 之前）。StartDevice 在文件前部，先在这里声明。
static NTSTATUS GpuDvfsStart (PGPU_DEVICE Dev);
static VOID     GpuDvfsStop (PGPU_DEVICE Dev);
static VOID     GpuDvfsPause (PGPU_DEVICE Dev);
static VOID     GpuDvfsResume (PGPU_DEVICE Dev);
// ZwWaitForSingleObject 只在 ntifs.h 声明（ntddk.h 没有），ntoskrnl 导出。选档线程拿不到线程对象时经句柄等它退出。
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable, _In_opt_ PLARGE_INTEGER Timeout);

// 缺省固件路径（NT 路径，不用盘符；INF CopyFiles 装到 %12%\rk3588gpu\）；Parameters\FirmwarePath 可覆盖
#define GPU_FW_DEFAULT_PATH  L"\\SystemRoot\\System32\\drivers\\rk3588gpu\\mali_csffw.bin"
// 没有覆盖时 GpuFwLoadFromFile 先按服务键 ImagePath 的目录找这个文件（判据与 fw.c 相同）
#define GPU_FW_FILE_NAME     L"mali_csffw.bin"
#define GPU_SHUTDOWN_LOCK_MS 5000u                   // 关机等待 CtlLock 的上限；StopDevice 等满之后记一行再继续等（毫秒）

// StartFailAt 注入点。1～8 按 StartDevice 的执行顺序；9、10 是资源阶段的两个出口（执行顺序在 1 之前，编号放在后面）。
// 每个点模拟的失败步骤与状态码见 GpuStartFailName 下的表。
#define GPU_SFA_BEFORE_POWER_ON      1u   // 上电之前（模拟 power on 失败：STATUS_IO_TIMEOUT）
#define GPU_SFA_AFTER_POWER_ON       2u   // 上电之后（模拟 reset soft 失败：STATUS_IO_TIMEOUT）
#define GPU_SFA_AFTER_SOFT_RESET     3u   // 软复位之后（模拟 l2 on 失败：STATUS_IO_TIMEOUT）
#define GPU_SFA_AFTER_L2_ON          4u   // L2 上电之后（模拟 fw load 失败：STATUS_INVALID_IMAGE_FORMAT）
#define GPU_SFA_AFTER_FW_LOAD        5u   // 固件加载之后（模拟 fw start 失败：STATUS_IO_TIMEOUT）
#define GPU_SFA_AFTER_FW_START       6u   // MCU 启动与全局接口初始化之后（模拟 engine start 失败：STATUS_DEVICE_HARDWARE_ERROR）
#define GPU_SFA_AFTER_ENGINE_START   7u   // 引擎启动之后（模拟 bringup 末尾核对失败：STATUS_DEVICE_HARDWARE_ERROR）
#define GPU_SFA_BEFORE_START_OK      8u   // StartDevice 返回成功之前（STATUS_DEVICE_HARDWARE_ERROR）
#define GPU_SFA_BEFORE_RESOURCES     9u   // 资源解析之前（模拟"no translated resource list"：STATUS_DEVICE_CONFIGURATION_ERROR）
#define GPU_SFA_AFTER_MMIO_MAP      10u   // MMIO 与 PMU/CRU 映射之后（模拟 map PMU/CRU 失败：STATUS_INSUFFICIENT_RESOURCES）
#define GPU_SFA_POINTS              10u
#define GPU_SFA_POINT_MASK          0xFFu
#define GPU_SFA_TEARDOWN_TIMEOUT    0x100u  // 撤销时 GpuQuiesce 的 L2 下电报超时（模拟）→ 现有失败分支 → BROKEN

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

// StartDevice 最近一次失败出口的返回码。CollectDiagnosticInfo 的入参里没有这个值，
// 由 GpuStartFailExit 记一份供它写进 DescriptionString。本项目只有一张 GPU，按文件静态变量存。
static volatile LONG g_RkgStartFailStatus = STATUS_SUCCESS;

static PCSTR
GpuStartFailName (ULONG Point)
{
  static const PCSTR Names[GPU_SFA_POINTS + 1] = {
    "?", "before power on", "after power on", "after soft reset", "after l2 on", "after fw load", "after fw start",
    "after engine start", "before start ok", "before resources", "after mmio map"
  };
  return (Point <= GPU_SFA_POINTS) ? Names[Point] : "?";
}

// Parameters\StartFailAt（REG_DWORD）。在 StartDevice 开头读（注入点 9、10 在读取其余参数之前）。0、没有这个值、
// 键读不了、类型不对 = 关，不记日志（关时行为不变）；低 8 位不在 1..10 或有其它位 = 记一行 'W' 后按关处理。
// A7.6：这个开关不是一次性的，startfail.ps1 被强行结束或开发板蓝屏时值会留在参数键里，此后每次开机都启动失败。
// 参数键按系统规定只读，驱动不改它；改为在每次开机的**第一次** StartDevice 读到它时按 0 处理（不删值），并把这次开机
// 记进持久状态键 StartFailAtBoot。同一次开机内再写值并重启 GPU 设备（DriverEntry 重跑也一样）读到的是同一个开机标记，
// 照常注入（startfail.ps1 的 10 个注入点因此仍然有效）；下一次开机的标记不同，残留值又是第一次启动时被忽略。
// 代价：开机前写值并重启整机当作注入不受支持——第一次 StartDevice 一定按 0 处理。只在 PASSIVE，StartDevice 调。
static ULONG    g_RkgStartFailAtBootDone;   // 本次驱动加载已经处理过 StartFailAt 的那次开机（BootId；进程内缓存）
static BOOLEAN  g_RkgStartFailAtBootDoneSet;
static ULONG    g_RkgTdrSoftResetFailBootDone;   // 同上，给 TdrSoftResetFail 的开机标记用
static BOOLEAN  g_RkgTdrSoftResetFailBootDoneSet;
static ULONG    g_RkgTermAckDropBootDone;        // 同上，给 TermAckDrop 的开机标记用
static BOOLEAN  g_RkgTermAckDropBootDoneSet;

// 本次开机是不是还没启动过设备（判据与写法同 StartFailAt 的 A7.6 一段）：KUSER_SHARED_DATA 的 BootId 每次开机加一，
// 持久状态键 MarkName 记着上一次处理过的开机；两者不等 = 本次开机的第一次 StartDevice，参数键里那个注入值只能是上一次
// 开机留下的（脚本还没写新的）。参数键按系统规定只读，驱动不改它；开机标记写回持久状态键。返返回 TRUE = 本次开机的
// 第一次 StartDevice。进程内缓存兜住持久状态键写不进去的情形，只在驱动映像没重载时有效：/restart-device 会重跑
// DriverEntry、清掉缓存变量，此时下一次新写的注入可能又被当作残留忽略（日志里有 boot marker 写失败的 W 行）。
// Name 只用于日志，MarkName 是持久状态键里的值名。PASSIVE，StartDevice 调。
static BOOLEAN
GpuFirstStartDeviceOfBoot (PCWSTR MarkName, PCSTR Name, PULONG CacheDone, PBOOLEAN CacheSet)
{
  HANDLE   SKey = NULL;
  ULONG    Boot = (ULONG)SharedUserData->BootId;
  ULONG    Mark = 0;
  NTSTATUS MarkSt;
  NTSTATUS FlushSt = STATUS_SUCCESS;
  NTSTATUS SetSt = STATUS_SUCCESS;
  NTSTATUS OpenSt = STATUS_SUCCESS;

  MarkSt = GpuRegOpenPersistentState(KEY_READ, &SKey);
  if (NT_SUCCESS(MarkSt) && SKey != NULL) {
    MarkSt = GpuRegQueryULong(SKey, MarkName, &Mark);
    ZwClose(SKey);
  } else if (SKey != NULL) {
    ZwClose(SKey);
  }
  if ((!(*CacheSet) || *CacheDone != Boot) && (!NT_SUCCESS(MarkSt) || Mark != Boot)) {
    if (!GpuRegWriteStateULong(MarkName, Boot, &OpenSt, &SetSt, &FlushSt)) {
      GpuLog('W', "start device: %s boot marker %lu not written (open 0x%08x, set 0x%08x, flush 0x%08x): the rest of "
             "this boot still ignores a leftover value (in memory); injections after the next boot are unaffected",
             Name, Boot, OpenSt, SetSt, FlushSt);
    } else if (!NT_SUCCESS(FlushSt)) {
      GpuLog('W', "start device: %s boot marker %lu written but not flushed (flush 0x%08x): the value is in the registry "
             "in memory; a restart before the lazy flush can lose it and the next boot ignores a leftover value again",
             Name, Boot, FlushSt);
    }
    *CacheDone = Boot;
    *CacheSet = TRUE;
    return TRUE;
  }
  return FALSE;
}

#ifdef GPUWIN_HOST_KSHIM
// 主机单测用：模拟 /restart-device 重跑 DriverEntry（驱动映像重载会清掉上面几个静态变量），用来核对
// 同一次开机内仅凭持久状态键 StartFailAtBoot / TdrSoftResetFailBoot 也能照常注入。生产内核不编入。
VOID
GpuHostResetStartFailAtBootCache (VOID)
{
  g_RkgStartFailAtBootDone = 0;
  g_RkgStartFailAtBootDoneSet = FALSE;
}

// 同上，给 TdrSoftResetFail 的开机标记用。
VOID
GpuHostResetTdrSoftResetFailBootCache (VOID)
{
  g_RkgTdrSoftResetFailBootDone = 0;
  g_RkgTdrSoftResetFailBootDoneSet = FALSE;
}

// 同上，给 TermAckDrop 的开机标记用（开发板 s2 那一片"没读到开关"的主机侧复现）。
VOID
GpuHostResetTermAckDropBootCache (VOID)
{
  g_RkgTermAckDropBootDone = 0;
  g_RkgTermAckDropBootDoneSet = FALSE;
}
#endif

_Use_decl_annotations_
VOID
GpuReadStartFailAt (PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  ULONG    V = 0;
  ULONG    Pt;

  Dev->StartFailAt = 0;
  Dev->StartFailHit = FALSE;
  Dev->SimTeardownTimeout = FALSE;
  g_RkgStartFailStatus = STATUS_SUCCESS;              // 本次启动尚未失败
  if (!NT_SUCCESS(GpuRegOpenParameters(KEY_READ, &Key))) {
    return;
  }
  if (!NT_SUCCESS(GpuRegQueryULong(Key, L"StartFailAt", &V))) {
    V = 0;
  }
  ZwClose(Key);
  if (GpuFirstStartDeviceOfBoot(L"StartFailAtBoot", "StartFailAt", &g_RkgStartFailAtBootDone,
                               &g_RkgStartFailAtBootDoneSet) && V != 0) {
    GpuLog('W', "start device: StartFailAt 0x%x left over from the previous boot: ignored on this boot's first start "
           "(the parameter key is read-only; the driver records the boot in the persistent state)", V);
    V = 0;
  }
  if (V == 0) {
    return;
  }
  Pt = V & GPU_SFA_POINT_MASK;
  if (Pt == 0 || Pt > GPU_SFA_POINTS || (V & ~(GPU_SFA_POINT_MASK | GPU_SFA_TEARDOWN_TIMEOUT)) != 0) {
    GpuLog('W', "start device: StartFailAt 0x%x is not a valid injection point (1..%u, optional 0x100): ignored", V,
           GPU_SFA_POINTS);
    return;
  }
  Dev->StartFailAt = V;
  GpuLog('W', "start device: StartFailAt %lu armed (fault injection at '%s'%s): this start fails on purpose; delete the value and "
         "restart the device to recover", Pt, GpuStartFailName(Pt),
         (V & GPU_SFA_TEARDOWN_TIMEOUT) ? ", then a simulated teardown timeout" : "");
}

// Parameters\HandbackFailAt（REG_DWORD）。测试注入，缺省 0 = 关：让停机交回的写回一步按没读回确认处理，从而走进
// 'port 0 release FAILED' 那一支（dispout_core.c 的 RkgDispStopHandover）。取值 1、2，含义见 dispout_calc.h 的
// RKG_DISP_HBFAIL_*：1 报告回滚确认，2 报告回滚也没确认。关时行为不变、不记日志；值不在 1..2 时记一行 'W' 后按关处理。
// 与 StartFailAt 同一个依据处理上一次开机留下的值（A7.6 的理由：一次失败不能变成每次开机都失败）：参数键按系统规定
// 只读，驱动不改它；每次开机的第一次 StartDevice 读到它时按 0 处理（不删值），并把这次开机记进持久状态键
// HandbackFailAtBoot。同一次开机内再写值并重启 GPU 设备读到的是同一个开机标记，照常注入——切片因此是"写开关并重启
// 一次（这一次装上注入），再重启一次（那一次的停设备按注入失败）"。代价同 StartFailAt：开机前写值并重启整机当作
// 注入不受支持。只在 PASSIVE，StartDevice 调。
static ULONG    g_RkgHandbackFailAtBootDone;   // 本次驱动加载已经处理过 HandbackFailAt 的那次开机（BootId；进程内缓存）
static BOOLEAN  g_RkgHandbackFailAtBootDoneSet;

_Use_decl_annotations_
VOID
GpuReadHandbackFailAt (PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  HANDLE   SKey = NULL;
  ULONG    V = 0;
  ULONG    Pt;
  ULONG    Boot;
  ULONG    Mark = 0;
  NTSTATUS MarkSt;
  NTSTATUS FlushSt = STATUS_SUCCESS;
  NTSTATUS SetSt = STATUS_SUCCESS;
  NTSTATUS OpenSt = STATUS_SUCCESS;

  Dev->HandbackFailAt = RKG_DISP_HBFAIL_OFF;
  if (!NT_SUCCESS(GpuRegOpenParameters(KEY_READ, &Key))) {
    return;
  }
  if (!NT_SUCCESS(GpuRegQueryULong(Key, L"HandbackFailAt", &V))) {
    V = 0;
  }
  ZwClose(Key);
  // 本次开机的标识与上一次处理过的开机（同 GpuReadStartFailAt）：不相等说明这是本次开机的第一次 StartDevice，
  // 参数键里的值只能是上次开机留下的。
  Boot = (ULONG)SharedUserData->BootId;
  MarkSt = GpuRegOpenPersistentState(KEY_READ, &SKey);
  if (NT_SUCCESS(MarkSt) && SKey != NULL) {
    MarkSt = GpuRegQueryULong(SKey, L"HandbackFailAtBoot", &Mark);
    ZwClose(SKey);
  } else if (SKey != NULL) {
    ZwClose(SKey);
  }
  if (RkgDispCalcHandbackFailStale(Boot, Mark, (ULONG)NT_SUCCESS(MarkSt), (ULONG)g_RkgHandbackFailAtBootDoneSet,
                                   g_RkgHandbackFailAtBootDone) != 0u) {
    if (V != 0) {
      GpuLog('W', "start device: HandbackFailAt 0x%x left over from the previous boot: ignored on this boot's first start "
             "(the parameter key is read-only; the driver records the boot in the persistent state)", V);
      V = 0;
    }
    if (!GpuRegWriteStateULong(L"HandbackFailAtBoot", Boot, &OpenSt, &SetSt, &FlushSt)) {
      GpuLog('W', "start device: HandbackFailAt boot marker %lu not written (open 0x%08x, set 0x%08x, flush 0x%08x): the "
             "rest of this boot still ignores a leftover value (in memory); injections after the next boot are unaffected",
             Boot, OpenSt, SetSt, FlushSt);
    } else if (!NT_SUCCESS(FlushSt)) {
      GpuLog('W', "start device: HandbackFailAt boot marker %lu written but not flushed (flush 0x%08x): the value is in the "
             "registry in memory; a restart before the lazy flush can lose it and the next boot ignores a leftover value again",
             Boot, FlushSt);
    }
    g_RkgHandbackFailAtBootDone = Boot;
    g_RkgHandbackFailAtBootDoneSet = TRUE;
  }
  if (V == 0) {
    return;
  }
  Pt = RkgDispCalcHandbackFailPoint(V);
  if (Pt == RKG_DISP_HBFAIL_OFF) {
    GpuLog('W', "start device: HandbackFailAt 0x%x is not a valid injection point (1..%u): ignored", V, RKG_DISP_HBFAIL_POINTS);
    return;
  }
  Dev->HandbackFailAt = Pt;
  GpuLog('W', "start device: HandbackFailAt %lu armed (fault injection: the hand back of the first port reports its write back "
         "as not confirmed%s; nothing is written): the stop of this device fails on purpose; delete the value and restart the "
         "device to recover", Pt, (Pt == RKG_DISP_HBFAIL_WB_NORB) ? ", with the rollback not confirmed" : "");
}

// FailAt（StartDevice 传 Dev->StartFailAt，D0 传 0）选中了这个点 → 记注入行、置 StartFailHit、返回 TRUE，
// 调用者按该步失败处理。没选中 → FALSE，什么都不做。
static BOOLEAN
GpuStartFailHit (PGPU_DEVICE Dev, ULONG FailAt, ULONG Point)
{
  if (FailAt == 0 || (FailAt & GPU_SFA_POINT_MASK) != Point) {
    return FALSE;
  }
  Dev->StartFailHit = TRUE;
  GpuLog('W', "start device: fault injection StartFailAt %lu (%s)%s", Point, GpuStartFailName(Point),
         (FailAt & GPU_SFA_TEARDOWN_TIMEOUT) ? " + simulated teardown timeout" : "");
  return TRUE;
}

static NTSTATUS
GpuFailStart (PGPU_DEVICE Dev, NTSTATUS Status, PCSTR What)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "prepare hardware failed: %s (status 0x%08x)", What, Status);
  GpuLogSaveToRegistry();                            // 设备无法启动、文件也没有写成时还有一份
  return Status;
}

// 第 4 个中断资源（VOP2，GSIV 188）在 GpuParseResources 里交到显示侧记录，实现在 dispout_core.c；显示侧的这一路中断不进
// Irq[]，RK3588GPU_IRQ_COUNT 保持 3。声明放在本文件。
VOID
RkgDispIrqResource (PGPU_DEVICE Dev, PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans);

// 显示开关由 GpuReadStartParams 读一次后交给 dispout_core.c（RkgDispCreate 不自己读注册表）。
VOID
RkgDispSetParams (ULONG GpuDisplay, ULONG Vop2Irq);

// 六块显示窗口（VOP2、HDMI0、HDMI1、PHY0、PHY1、Gamma）取自 GPU0 _CRS 时交给显示侧；
// 第 7 块内存是 Gamma 窗口。旧表传 0，显示侧自映射。
VOID
RkgDispSetWinResources (ULONG UseResource, ULONG GammaFromRes, const uint64_t *Pa, const uint32_t *Len);

// 目标 2：DP0 控制器的寄存器窗口（0xFDE50000/0x4000）的识别结果交给显示侧，RkgDispCreate 据此映射并交给
// DP 控制器。_CRS 里没有这一块时显示侧仍然建立上下文，目标 2 保持断开。
VOID
RkgDispSetDpWindow (const RKG_DISP_DP_WIN *Win);

// 资源表的描述符上限。视频单元并入后（INS-ACPI-MVID），测试表在 7 块内存 + 4 个中断之外还有 vdec0 一块，AV1 的
// 两块窗口与编码核 0/1 的四块窗口并入后是 14 块内存 + 14 个中断，vdec1 的窗口与两路中断并入后是 15 块内存 +
// 16 个中断，VDPU121 与 rkjpegd 的两块窗口与四路中断并入后是 17 块内存 + 20 个中断，VEPU121 的窗口与八路中断并入后是
// 18 块内存 + 28 个中断，DP0 的窗口、vop_mmu 的窗口与 RGA3 两核的两块窗口、两路中断并入后是 22 块内存 + 30 个
// 中断，IEP2 的窗口与一路中断并入后是 23 块内存 + 31 个中断（视频 27 路），
// 上限给 64 留出余量；超出时只记一行，显示窗口按固定地址处理，不读数组外。
#define GPU_RES_MAX  64u

// 一块视频窗口的映射：只建映射、不访问（视频单元的电源域可能断电，电源域断电时读写寄存器会阻塞总线）。成功时写
// 一行 I 并返回 TRUE；失败时写一行 W、返回 FALSE，GPU 设备仍然正常启动（用到这块窗口的功能按各自的原因拒绝）。
// 编码核 0/1 的四块窗口、vdec1、VDPU121、rkjpegd、VEPU121、RGA3 两核与 IEP2 的窗口用它（VEPU121 的四个核共用一块窗口）；vdec0 与 AV1 的两块沿用下面各自写开的两段（同一日志文案）。
static BOOLEAN
GpuVidMapWindow (volatile UCHAR **Map, PHYSICAL_ADDRESS *Phys, ULONG *Len, const char *Name,
                 uint64_t Pa, uint32_t WinLen)
{
  PHYSICAL_ADDRESS VidPa;

  VidPa.QuadPart = (LONGLONG)Pa;
  *Phys = VidPa;
  *Len = WinLen;
  *Map = (volatile UCHAR *)MmMapIoSpaceEx(VidPa, WinLen, PAGE_READWRITE | PAGE_NOCACHE);
  if (*Map != NULL) {
    GpuLog('I', "video: window %s %016llx/%x from the ACPI resource list", Name, Pa, WinLen);
    return TRUE;
  }
  GpuLog('W', "video: window %s %016llx/%x: MmMapIoSpaceEx failed, starting without it", Name, Pa, WinLen);
  return FALSE;
}

// vdec0、AV1 的两块、编码核 0/1 的四块、vdec1、VDPU121、rkjpegd、VEPU121、RGA3 两核与 IEP2 的窗口的映射与 GPU 寄存器窗口一起解除（GpuReleaseHwLocked 与 StartDevice 失败
// 两处调用）。设备级的空页目录（打开分页时写进两组 DTE_ADDR 的那张表页）也在这里还给表页缓存：此后打开分页会
// 重新分配一张（video_hw.c 的 vidMmuDir）。
static VOID
GpuVidUnmap (PGPU_DEVICE Dev)
{
  if (Dev->Vid.Vdec0 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Vdec0, Dev->Vid.Vdec0Len);
    Dev->Vid.Vdec0 = NULL;
    Dev->Vid.Vdec0Len = 0;
    Dev->Vid.HaveWindow = FALSE;
  }
  if (Dev->Vid.Av1 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Av1, Dev->Vid.Av1Len);
    Dev->Vid.Av1 = NULL;
    Dev->Vid.Av1Len = 0;
    Dev->Vid.HaveAv1 = FALSE;
  }
  if (Dev->Vid.Av1Mmu != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Av1Mmu, Dev->Vid.Av1MmuLen);
    Dev->Vid.Av1Mmu = NULL;
    Dev->Vid.Av1MmuLen = 0;
    Dev->Vid.HaveAv1Mmu = FALSE;
  }
  if (Dev->Vid.Venc0 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Venc0, Dev->Vid.Venc0Len);
    Dev->Vid.Venc0 = NULL;
    Dev->Vid.Venc0Len = 0;
    Dev->Vid.HaveVenc0 = FALSE;
  }
  if (Dev->Vid.Venc0Mmu != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Venc0Mmu, Dev->Vid.Venc0MmuLen);
    Dev->Vid.Venc0Mmu = NULL;
    Dev->Vid.Venc0MmuLen = 0;
    Dev->Vid.HaveVenc0Mmu = FALSE;
  }
  if (Dev->Vid.Venc1 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Venc1, Dev->Vid.Venc1Len);
    Dev->Vid.Venc1 = NULL;
    Dev->Vid.Venc1Len = 0;
    Dev->Vid.HaveVenc1 = FALSE;
  }
  if (Dev->Vid.Venc1Mmu != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Venc1Mmu, Dev->Vid.Venc1MmuLen);
    Dev->Vid.Venc1Mmu = NULL;
    Dev->Vid.Venc1MmuLen = 0;
    Dev->Vid.HaveVenc1Mmu = FALSE;
  }
  if (Dev->Vid.Vdec1 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Vdec1, Dev->Vid.Vdec1Len);
    Dev->Vid.Vdec1 = NULL;
    Dev->Vid.Vdec1Len = 0;
    Dev->Vid.HaveVdec1 = FALSE;
  }
  if (Dev->Vid.Vdpu121 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Vdpu121, Dev->Vid.Vdpu121Len);
    Dev->Vid.Vdpu121 = NULL;
    Dev->Vid.Vdpu121Len = 0;
    Dev->Vid.HaveVdpu121 = FALSE;
  }
  if (Dev->Vid.Jpegd != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Jpegd, Dev->Vid.JpegdLen);
    Dev->Vid.Jpegd = NULL;
    Dev->Vid.JpegdLen = 0;
    Dev->Vid.HaveJpegd = FALSE;
  }
  if (Dev->Vid.Jpege != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Jpege, Dev->Vid.JpegeLen);
    Dev->Vid.Jpege = NULL;
    Dev->Vid.JpegeLen = 0;
    Dev->Vid.HaveJpege = FALSE;
  }
  if (Dev->Vid.Rga30 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Rga30, Dev->Vid.Rga30Len);
    Dev->Vid.Rga30 = NULL;
    Dev->Vid.Rga30Len = 0;
    Dev->Vid.HaveRga30 = FALSE;
  }
  if (Dev->Vid.Rga31 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Rga31, Dev->Vid.Rga31Len);
    Dev->Vid.Rga31 = NULL;
    Dev->Vid.Rga31Len = 0;
    Dev->Vid.HaveRga31 = FALSE;
  }
  if (Dev->Vid.Iep2 != NULL) {
    MmUnmapIoSpace((PVOID)Dev->Vid.Iep2, Dev->Vid.Iep2Len);
    Dev->Vid.Iep2 = NULL;
    Dev->Vid.Iep2Len = 0;
    Dev->Vid.HaveIep2 = FALSE;
  }
  RkgVidMmuDirFree(Dev);
}

// 视频的二十七路中断：_CRS 里 vop 之后的第 5～31 个中断资源，依次是 vdec0 的解码核、vdec0 的 IOMMU、AV1 解码器
// （VDPU981）与 AV1 的 VSI IOMMU、编码核 0 与其 IOMMU 组 0/1、编码核 1 与其 IOMMU 组 0/1、vdec1 的解码核与它的
// IOMMU（vdec1 的一对接在编码核之后）、VDPU121 的解码器与它的 IOMMU、rkjpegd 与它的 IOMMU（接在 vdec1 之后）、
// VEPU121 四个核与各自的 IOMMU（接在 rkjpegd 之后）、RGA3 两个核（接在 VEPU121 之后，每路同时是该核与它的
// IOMMU 的中断）、IEP2（接在 RGA3 之后，同时是单元与它的 IOMMU 的中断）。
// 与 vop 一路一样只登记资源信息，不进 Irq[]：Irq[] 的三项带 GPU 的屏蔽镜像与计数，视频的屏蔽在 vdec0 的 function
// 段与两组 IOMMU 的 INT_MASK 里（编码核的屏蔽在接入 ISR 时核对）；中断由 dxgkrnl 按 _CRS 连接，ISR 认领哪一路由
// 标志与状态寄存器决定
// （docs/video/platform/interrupts/design.md）。GSIV 不从描述符取：描述符给的是翻译后向量，GSIV 取测试表的常量。
// 表里没有这些路时不调用本函数。
static VOID
GpuVidIrqResource (PGPU_DEVICE Dev, ULONG Index, PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans)
{
  static const ULONG GsivOf[RKG_VID_IRQ_COUNT] = { RKG_VID_GSIV_VDEC0, RKG_VID_GSIV_IOMMU,
                                                   RKG_VID_GSIV_AV1, RKG_VID_GSIV_AV1_MMU,
                                                   RKG_VID_GSIV_VENC0, RKG_VID_GSIV_VENC0_MMU0,
                                                   RKG_VID_GSIV_VENC0_MMU1, RKG_VID_GSIV_VENC1,
                                                   RKG_VID_GSIV_VENC1_MMU0, RKG_VID_GSIV_VENC1_MMU1,
                                                   RKG_VID_GSIV_VDEC1, RKG_VID_GSIV_VDEC1_MMU,
                                                   RKG_VID_GSIV_VDPU121, RKG_VID_GSIV_VDPU121_MMU,
                                                   RKG_VID_GSIV_JPEGD, RKG_VID_GSIV_JPEGD_MMU,
                                                   RKG_VID_GSIV_JPEGE0, RKG_VID_GSIV_JPEGE0_MMU,
                                                   RKG_VID_GSIV_JPEGE1, RKG_VID_GSIV_JPEGE1_MMU,
                                                   RKG_VID_GSIV_JPEGE2, RKG_VID_GSIV_JPEGE2_MMU,
                                                   RKG_VID_GSIV_JPEGE3, RKG_VID_GSIV_JPEGE3_MMU,
                                                   RKG_VID_GSIV_RGA3_0, RKG_VID_GSIV_RGA3_1,
                                                   RKG_VID_GSIV_IEP2 };
  if (Dev == NULL || Trans == NULL || Index >= RKG_VID_IRQ_COUNT) {
    return;
  }
  Dev->Vid.IrqGsiv[Index]   = GsivOf[Index];
  Dev->Vid.IrqLevel[Index]  = (Trans->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? 0u : 1u;
  Dev->Vid.IrqVector[Index] = Trans->u.Interrupt.Vector;
  Dev->Vid.IrqResCount = (ULONG)RkgVidIrqResCount(Dev->Vid.IrqResCount, Index);   // 描述符按 _CRS 顺序来，后一路只补在后面
}

// 视频中断的登记行：先写一行路数，再按单元各写一行（单元名、该单元各路的索引、GSIV、翻译后向量与触发方式）。
// 十二路写在同一行约 650 字符，超过 GpuLog 的单行上限（log.c 的 GPU_LOG_LINE_MAX，512 字节含行首时刻与换行）会被截断，
// 因此按单元分行，最长的一行（编码核的三路，向量取 10 位数时）约 240 字符。每路写成
// "<名> gsiv <n> (translated vector <n>, level|edge)"。只写资源表登记到的单元：表里只有 vdec0 的一对时只写 vdec0，
// 有 AV1 的四路时再写 AV1，十路时再写两个编码核，十二路时再写 vdec1，十六路时再写 VDPU121 与 rkjpegd，
// 二十四路时再写 VEPU121 的四个核，二十六路时再写 RGA3 一个单元（两核各一路，每路同时是单元与它的 IOMMU 的中断），
// 二十七路时再写 IEP2 一个单元（一路同时是单元与它的 IOMMU 的中断）。
// 路数不是 2、4、10、12、16、24、26、27 时不调用本函数。
typedef struct _GPU_VID_IRQ_UNIT_LINE {
  PCSTR Unit;                            // 单元名
  ULONG First;                           // 该单元第一路的索引（RKG_VID_IRQ_*）
  ULONG Count;                           // 该单元的路数：1、2 或 3
  PCSTR Name[3];                         // 各路的名字，写在该路的 gsiv 之前
} GPU_VID_IRQ_UNIT_LINE;

static VOID
GpuVidIrqResLog (PGPU_DEVICE Dev, ULONG Total)
{
  static const GPU_VID_IRQ_UNIT_LINE Units[] = {
    { "vdec0", RKG_VID_IRQ_VDEC0, 2u, { "vdec0", "iommu", NULL } },
    { "av1",   RKG_VID_IRQ_AV1,   2u, { "av1", "av1 iommu", NULL } },
    { "venc0", RKG_VID_IRQ_VENC0, 3u, { "venc0", "venc0 iommu0", "venc0 iommu1" } },
    { "venc1", RKG_VID_IRQ_VENC1, 3u, { "venc1", "venc1 iommu0", "venc1 iommu1" } },
    { "vdec1", RKG_VID_IRQ_VDEC1, 2u, { "vdec1", "vdec1 iommu", NULL } },
    { "vdpu121", RKG_VID_IRQ_VDPU121, 2u, { "vdpu121", "vdpu121 iommu", NULL } },
    { "jpegd", RKG_VID_IRQ_JPEGD, 2u, { "jpegd", "jpegd iommu", NULL } },
    { "jpe0",  RKG_VID_IRQ_JPEGE0, 2u, { "jpe0", "jpe0 iommu", NULL } },
    { "jpe1",  RKG_VID_IRQ_JPEGE1, 2u, { "jpe1", "jpe1 iommu", NULL } },
    { "jpe2",  RKG_VID_IRQ_JPEGE2, 2u, { "jpe2", "jpe2 iommu", NULL } },
    { "jpe3",  RKG_VID_IRQ_JPEGE3, 2u, { "jpe3", "jpe3 iommu", NULL } },
    { "rga3",  RKG_VID_IRQ_RGA3_0, 2u, { "rga3 core0 (unit and iommu)", "rga3 core1 (unit and iommu)", NULL } },
    { "iep2",  RKG_VID_IRQ_IEP2,   1u, { "iep2 (unit and iommu)", NULL, NULL } },
  };
  const ULONG *G = Dev->Vid.IrqGsiv;
  const ULONG *V = Dev->Vid.IrqVector;
  const ULONG *L = Dev->Vid.IrqLevel;
  ULONG        u;

  GpuLog('I', "video: interrupt resources: %u video interrupt(s) of %u interrupt resource(s); one line per unit follows",
         Dev->Vid.IrqResCount, Total);
  for (u = 0; u < RTL_NUMBER_OF(Units); u++) {
    const GPU_VID_IRQ_UNIT_LINE *U = &Units[u];
    ULONG                        F = U->First;

    if (F + U->Count > Dev->Vid.IrqResCount) {
      break;                             // 单元按索引顺序排列，表里没有这一单元，其后的单元也没有
    }
    if (U->Count == 1u) {
      GpuLog('I', "video: interrupt resources: %s (index %u): %s gsiv %u (translated vector %u, %s)", U->Unit, F,
             U->Name[0], G[F], V[F], L[F] ? "level" : "edge");
    } else if (U->Count == 2u) {
      GpuLog('I', "video: interrupt resources: %s (index %u-%u): %s gsiv %u (translated vector %u, %s), %s gsiv %u "
             "(translated vector %u, %s)", U->Unit, F, F + 1u,
             U->Name[0], G[F], V[F], L[F] ? "level" : "edge",
             U->Name[1], G[F + 1u], V[F + 1u], L[F + 1u] ? "level" : "edge");
    } else {
      GpuLog('I', "video: interrupt resources: %s (index %u-%u): %s gsiv %u (translated vector %u, %s), %s gsiv %u "
             "(translated vector %u, %s), %s gsiv %u (translated vector %u, %s)", U->Unit, F, F + 2u,
             U->Name[0], G[F], V[F], L[F] ? "level" : "edge",
             U->Name[1], G[F + 1u], V[F + 1u], L[F + 1u] ? "level" : "edge",
             U->Name[2], G[F + 2u], V[F + 2u], L[F + 2u] ? "level" : "edge");
    }
  }
}

// 解析资源表：7 块以上 Memory + 3 个以上的 Interrupt（_CRS 顺序 job、
// mmu、gpu、vop、vdec0、vdec0 的 IOMMU、AV1 解码器、AV1 的 VSI IOMMU、编码核 0 与它的两组 IOMMU、编码核 1 与它的
// 两组 IOMMU、vdec1 与它的 IOMMU、VDPU121 与它的 IOMMU、rkjpegd 与它的 IOMMU、VEPU121 四个核与各自的 IOMMU、
// RGA3 两个核（每路同时是单元与它的 IOMMU 的中断）、IEP2（一路同时是单元与它的 IOMMU 的中断），
// 只登记信息——WDDM 下中断由 dxgkrnl 连接）。第 1 块内存是 GPU
// 寄存器窗口，只映射不访问；
// 第 2～6 块是显示窗口（顺序 VOP2、HDMI0、HDMI1、PHY0、PHY1），循环结束后统一判定与转交。
// 前 3 个中断进 Irq[]；第 4 个（VOP2）交 RkgDispIrqResource 记成资源信息，第 5～31 个（vdec0 与其 IOMMU、
// AV1 解码器与其 VSI IOMMU、编码核 0/1 与各自的两组 IOMMU、vdec1 与它的 IOMMU、VDPU121 与它的 IOMMU、rkjpegd 与
// 它的 IOMMU、VEPU121 四个核与各自的 IOMMU、RGA3 两个核、IEP2）交 GpuVidIrqResource 记成视频的资源信息；后二十八路都不进
// Irq[]。
// 逐个 CM_FULL_RESOURCE_DESCRIPTOR 走
static NTSTATUS
GpuParseResources (PGPU_DEVICE Dev, PCM_RESOURCE_LIST List)
{
  PCM_FULL_RESOURCE_DESCRIPTOR Full;
  ULONG                        nIrq = 0;
  ULONG                        f;
  ULONG                        i;
  RKG_DISP_RES                 Res[GPU_RES_MAX];
  RKG_DISP_WIN_RES             Win;
  RKG_DISP_DP_WIN              DpWin;
  RKG_VOPMMU_WIN               VopMmuWin;
  RKG_VID_WIN_RES              VWin;
  RKG_VID_AV1_WIN_RES          AWin;
  RKG_VID_VENC_WIN_RES         EWin;
  ULONG                        ResCount = 0;
  ULONG                        Dropped = 0;
  ULONG                        IrqLine;               // 视频中断登记行的选法（RKG_VID_IRQ_LINE_*）：只选写哪一行

  Dev->Vid.IrqResCount = 0;                          // 视频中断的登记每次从资源表重新得出（表可换）
  if (List == NULL || List->Count == 0) {
    return GpuFailStart(Dev, STATUS_DEVICE_CONFIGURATION_ERROR, "no translated resource list");
  }
  Full = List->List;
  for (f = 0; f < List->Count; f++) {
    PCM_PARTIAL_RESOURCE_LIST P = &Full->PartialResourceList;

    GpuLog('I', "start device: resource list %u: %u descriptor(s)", f, P->Count);
    for (i = 0; i < P->Count; i++) {
      PCM_PARTIAL_RESOURCE_DESCRIPTOR T = &P->PartialDescriptors[i];

      // 原样留一份给显示窗口的纯判定（类型用 CM_RESOURCE_TYPE 的值）。非内存描述符只记类型。
      if (ResCount < GPU_RES_MAX) {
        Res[ResCount].Type = T->Type;
        Res[ResCount].Pa = (T->Type == CmResourceTypeMemory) ? (ULONG64)T->u.Memory.Start.QuadPart : 0;
        Res[ResCount].Len = (T->Type == CmResourceTypeMemory) ? T->u.Memory.Length : 0;
        ResCount++;
      } else {
        Dropped++;
      }

      switch (T->Type) {
      case CmResourceTypeMemory:                     // 第 1 块 = GPU 寄存器；第 2 块起 = 显示窗口
        if (Dev->Regs == NULL) {
          if (T->u.Memory.Length < GPU_MMIO_SIZE) {
            return GpuFailStart(Dev, STATUS_DEVICE_CONFIGURATION_ERROR, "unexpected memory resource");
          }
          if ((ULONG64)T->u.Memory.Start.QuadPart != GPU_MMIO_PHYS) {
            GpuLog('W', "mmio at %016llx, expected %016llx", T->u.Memory.Start.QuadPart, GPU_MMIO_PHYS);
          }
          Dev->RegsPhys = T->u.Memory.Start;
          Dev->RegsLen = T->u.Memory.Length;
          // 只建映射，不访问：GPU 电源域可能是关的，读写会阻塞总线；映射用 MmMapIoSpaceEx
          Dev->Regs = (volatile UCHAR *)MmMapIoSpaceEx(T->u.Memory.Start, T->u.Memory.Length, PAGE_READWRITE | PAGE_NOCACHE);
          if (Dev->Regs == NULL) {
            return GpuFailStart(Dev, STATUS_INSUFFICIENT_RESOURCES, "MmMapIoSpaceEx(GPU MMIO)");
          }
        }
        break;
      case CmResourceTypeInterrupt:                  // _CRS 顺序：job、mmu、gpu、vop、vdec0、vdec0 的 IOMMU、AV1、AV1 的 IOMMU、
                                                     //   编码核 0、它的 IOMMU 组 0/1、编码核 1、它的 IOMMU 组 0/1、
                                                     //   vdec1、vdec1 的 IOMMU、VDPU121、VDPU121 的 IOMMU、
                                                     //   rkjpegd、rkjpegd 的 IOMMU、VEPU121 核 0 与它的 IOMMU、
                                                     //   核 1 与它的 IOMMU、核 2 与它的 IOMMU、核 3 与它的 IOMMU
        if (nIrq < RK3588GPU_IRQ_COUNT) {
          GpuIrqRecordResource(Dev, nIrq, T);        // 前三路：job、mmu、gpu
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT) {           // 第 4 路 = VOP2（GSIV 188）
          RkgDispIrqResource(Dev, T);                // 显示侧只记资源信息（GpuDisplay/Vop2Irq 都为 0 时照样只记，不失败）
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 1u) {      // 第 5 路 = vdec0 的解码核（GSIV 127）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VDEC0, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 2u) {      // 第 6 路 = vdec0 的 IOMMU（GSIV 128）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_IOMMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 3u) {      // 第 7 路 = AV1 解码器（GSIV 140）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_AV1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 4u) {      // 第 8 路 = AV1 的 VSI IOMMU（GSIV 141）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_AV1_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 5u) {      // 第 9 路 = 编码核 0（GSIV 133，SPI 101）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VENC0, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 6u) {      // 第 10 路 = 编码核 0 的 IOMMU 组 0（GSIV 131，SPI 99）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VENC0_MMU0, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 7u) {      // 第 11 路 = 编码核 0 的 IOMMU 组 1（GSIV 132，SPI 100）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VENC0_MMU1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 8u) {      // 第 12 路 = 编码核 1（GSIV 136，SPI 104）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VENC1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 9u) {      // 第 13 路 = 编码核 1 的 IOMMU 组 0（GSIV 134，SPI 102）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VENC1_MMU0, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 10u) {     // 第 14 路 = 编码核 1 的 IOMMU 组 1（GSIV 135，SPI 103）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VENC1_MMU1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 11u) {     // 第 15 路 = vdec1 的解码核（GSIV 129，SPI 97）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VDEC1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 12u) {     // 第 16 路 = vdec1 的 IOMMU（GSIV 130，SPI 98）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VDEC1_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 13u) {     // 第 17 路 = VDPU121 的解码器（GSIV 151，SPI 119）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VDPU121, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 14u) {     // 第 18 路 = VDPU121 的 IOMMU（GSIV 150，SPI 118）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_VDPU121_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 15u) {     // 第 19 路 = rkjpegd（GSIV 161，SPI 129）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGD, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 16u) {     // 第 20 路 = rkjpegd 的 IOMMU（GSIV 162，SPI 130）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGD_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 17u) {     // 第 21 路 = VEPU121 核 0（GSIV 154，SPI 122）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE0, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 18u) {     // 第 22 路 = VEPU121 核 0 的 IOMMU（GSIV 153，SPI 121）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE0_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 19u) {     // 第 23 路 = VEPU121 核 1（GSIV 156，SPI 124）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 20u) {     // 第 24 路 = VEPU121 核 1 的 IOMMU（GSIV 155，SPI 123）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE1_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 21u) {     // 第 25 路 = VEPU121 核 2（GSIV 158，SPI 126）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE2, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 22u) {     // 第 26 路 = VEPU121 核 2 的 IOMMU（GSIV 157，SPI 125）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE2_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 23u) {     // 第 27 路 = VEPU121 核 3（GSIV 160，SPI 128）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE3, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 24u) {     // 第 28 路 = VEPU121 核 3 的 IOMMU（GSIV 159，SPI 127）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_JPEGE3_MMU, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 25u) {     // 第 29 路 = RGA3 核 0 与它的 IOMMU（GSIV 146，SPI 114）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_RGA3_0, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 26u) {     // 第 30 路 = RGA3 核 1 与它的 IOMMU（GSIV 147，SPI 115）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_RGA3_1, T);
          nIrq++;
          break;
        }
        if (nIrq == RK3588GPU_IRQ_COUNT + 27u) {     // 第 31 路 = IEP2 与它的 IOMMU（GSIV 149，SPI 117）
          GpuVidIrqResource(Dev, RKG_VID_IRQ_IEP2, T);
          nIrq++;
          break;
        }
        GpuLog('W', "extra interrupt resource ignored (translated vector %u)", T->u.Interrupt.Vector);
        break;
      default:
        GpuLog('D', "resource %u type %u ignored", i + 1, T->Type);
        break;
      }
    }
    Full = (PCM_FULL_RESOURCE_DESCRIPTOR)&P->PartialDescriptors[P->Count];   // 下一个完整描述符紧跟在后面
  }
  Dev->IrqCreated = nIrq;                            // 最多 31：3 路 GPU + 1 路 VOP2 + 27 路视频（后二十八路只登记信息）
  // 视频中断的登记行由 GpuVidIrqResLog 写：一行路数，再按单元各写一行，每行都在 GpuLog 的单行上限之内。路数是 2、4、
  // 10、12、16、24、26、27 时写已登记的单元；ACPI 表没有视频中断时不写登记行；路数不是 2、4、10、12、16、24、26、27 时 ACPI
  // 表遗漏了视频中断，写一行 W。这几种情况设备都正常启动（启动是否失败只看下面对第 1 块内存与至少 3 路中断的检查）；
  // 登记行只写日志，不影响中断的处理。
  IrqLine = RkgVidIrqResLine(Dev->Vid.IrqResCount);
  if (IrqLine == RKG_VID_IRQ_LINE_VDEC0 || IrqLine == RKG_VID_IRQ_LINE_AV1 || IrqLine == RKG_VID_IRQ_LINE_ALL ||
      IrqLine == RKG_VID_IRQ_LINE_VDEC1 || IrqLine == RKG_VID_IRQ_LINE_JPEGD || IrqLine == RKG_VID_IRQ_LINE_JPEGE ||
      IrqLine == RKG_VID_IRQ_LINE_RGA3 || IrqLine == RKG_VID_IRQ_LINE_IEP2) {
    GpuVidIrqResLog(Dev, nIrq);
  } else if (IrqLine == RKG_VID_IRQ_LINE_BAD) {
    GpuLog('W', "video: the ACPI table has %u of %u video interrupt resources (gsiv %u at the last one): expected 2 "
           "(vdec0), 4 (vdec0 and AV1), 10 (with the encoders), 12 (with vdec1), 16 (with vdpu121 and jpegd), 24 "
           "(with the four VEPU121 cores), 26 (with the two RGA3 cores) or 27 (with IEP2)",
           Dev->Vid.IrqResCount,
           RKG_VID_IRQ_COUNT, Dev->Vid.IrqGsiv[Dev->Vid.IrqResCount - 1u]);
  }
  if (Dropped != 0) {
    GpuLog('W', "resource list has %lu descriptors; only the first %u are checked for the display windows", Dropped + GPU_RES_MAX,
           GPU_RES_MAX);
  }
  if (Dev->Regs == NULL || nIrq < RK3588GPU_IRQ_COUNT) {
    return GpuFailStart(Dev, STATUS_DEVICE_CONFIGURATION_ERROR, "need 1 memory + 3 or more interrupt resources");
  }
  // 新旧两份表都在这里定显示窗口的来源。新表 7 块内存时六块显示窗口都用资源映射；6 块内存时五块
  // 显示窗口用资源、Gamma 按固定地址；旧表 1 块或资源个数/类型/长度不合格时按固定地址自映射，日志写明是哪种，
  // 并写出第几个资源、什么类型、什么长度。
  if (RkgDispCalcWinFromRes(ResCount, Res, &Win) != 0) {
    RkgDispSetWinResources(1, Win.GammaFromRes, Win.Pa, Win.Len);
    GpuLog('I', "start device: display windows from the ACPI resource list: vop2 %016llx/%x, hdmi0 %016llx/%x, "
           "hdmi1 %016llx/%x, phy0 %016llx/%x, phy1 %016llx/%x",
           Win.Pa[RKG_DISP_RES_WIN_VOP2], Win.Len[RKG_DISP_RES_WIN_VOP2], Win.Pa[RKG_DISP_RES_WIN_HDMI0], Win.Len[RKG_DISP_RES_WIN_HDMI0],
           Win.Pa[RKG_DISP_RES_WIN_HDMI1], Win.Len[RKG_DISP_RES_WIN_HDMI1], Win.Pa[RKG_DISP_RES_WIN_PHY0], Win.Len[RKG_DISP_RES_WIN_PHY0],
           Win.Pa[RKG_DISP_RES_WIN_PHY1], Win.Len[RKG_DISP_RES_WIN_PHY1]);
    if (Win.GammaFromRes != 0) {
      GpuLog('I', "start device: gamma LUT window from the ACPI resource list: %016llx/%x",
             Win.Pa[RKG_DISP_RES_WIN_GAMMA], Win.Len[RKG_DISP_RES_WIN_GAMMA]);
    } else {
      GpuLog('I', "start device: gamma LUT window self-mapped at fixed address %08x/%x (6 memory resources: the table "
             "has no gamma window)", (ULONG)RKG_DISP_GAMMA_LUT_PHYS, RKG_DISP_GAMMA_LUT_LEN);
    }
  } else {
    RkgDispSetWinResources(0, 0, NULL, NULL);
    if (Win.MemCount == 0 && Win.BadIndex == 0) {
      GpuLog('I', "start device: display windows self-mapped at fixed addresses (older table: 1 memory resource); "
             "gamma LUT self-mapped at %08x/%x", (ULONG)RKG_DISP_GAMMA_LUT_PHYS, RKG_DISP_GAMMA_LUT_LEN);
    } else {
      GpuLog('W', "start device: resource %u type %u length 0x%x: expected 6 or 7 memory resources (1 GPU + 5 display "
             "windows + optional gamma), got %u display windows; self-mapped at fixed addresses; gamma LUT self-mapped "
             "at %08x/%x", Win.BadIndex, Win.BadType, Win.BadLen, Win.MemCount, (ULONG)RKG_DISP_GAMMA_LUT_PHYS,
             RKG_DISP_GAMMA_LUT_LEN);
    }
  }
  // 目标 2：DP0 控制器的寄存器窗口按基址认（0xFDE50000/0x4000，排在第 19 块内存之后）。这里只做识别，映射与
  // RkgDpInit/RkgDpAttach 在 RkgDispCreate 里；没有这一块时显示仍然正常，目标 2 保持断开。
  (VOID)RkgDispCalcDpWinFromRes(ResCount, Res, &DpWin);
  RkgDispSetDpWindow(&DpWin);
  // vop_mmu（VOP2 的 IOMMU）：寄存器窗口按基址与长度认（0xFDD97E00/0x200，排在 DP0 之后）。这里只做识别与登记，
  // 映射与只读探测在 dispout_core.c（RkgDispCreate 建映射，接管与停机交回各读一次）；缺块或长度不足 0x200 时
  // 显示侧按固定地址自映射，设备仍正常启动。
  (VOID)RkgVopMmuCalcWinFromRes(ResCount, Res, &VopMmuWin);
  RkgVopMmuSetWindow(&VopMmuWin);
  // 视频窗口的识别：前 7 块内存归显示判定（上面），第 8 块内存起按基址查已知视频窗口表（video_calc.h）。
  // 只建映射、不访问：视频单元的电源域可能断电，电源域断电时读写会阻塞总线。未知块与长度不足的块只写一行
  // W 日志（同一原因仅第一次），映射失败只告警，都不影响启动。DP0 与 vop_mmu 的窗口（上面识别）不是视频窗口，
  // video_calc.h 的识别把这两个基址视为已知块，不按未知块报，排在它们之后的 RGA3 等块仍然识别。
  RkgVidCalcWinFromRes(ResCount, Res, &VWin);
  if (VWin.BadIndex != 0) {
    GpuLog('W', "video: memory resource %u at %016llx/%x is not a known video window; ignored",
           VWin.BadIndex, Res[VWin.BadIndex - 1].Pa, Res[VWin.BadIndex - 1].Len);
  }
  if (VWin.ShortIndex != 0) {
    GpuLog('W', "video: memory resource %u at %016llx/%x is not a known video window; ignored",
           VWin.ShortIndex, Res[VWin.ShortIndex - 1].Pa, Res[VWin.ShortIndex - 1].Len);
  }
  if (VWin.HaveWindow != 0) {
    PHYSICAL_ADDRESS VidPa;

    VidPa.QuadPart = (LONGLONG)VWin.Pa;
    Dev->Vid.Vdec0Phys = VidPa;
    Dev->Vid.Vdec0Len = VWin.Len;
    Dev->Vid.Vdec0 = (volatile UCHAR *)MmMapIoSpaceEx(VidPa, VWin.Len, PAGE_READWRITE | PAGE_NOCACHE);
    if (Dev->Vid.Vdec0 != NULL) {
      Dev->Vid.HaveWindow = TRUE;
      GpuLog('I', "video: window vdec0 %016llx/%x from the ACPI resource list", VWin.Pa, VWin.Len);
    } else {
      GpuLog('W', "video: window vdec0 %016llx/%x: MmMapIoSpaceEx failed, starting without it", VWin.Pa, VWin.Len);
    }
  }
  // AV1 的两块窗口（video_av1_calc.h）：基址在已知视频窗口表里，vdec0 的识别不把它们当未知块。识别与映射的规则
  // 与 vdec0 相同：只建映射、不访问（AV1 的电源域可能断电）；长度不足的块写一行 W（文案与 vdec0 的一致，长度在
  // 行里可见）；基址不在两块之列的块不在这里报（vdec0 的识别按未知块报过）；映射失败只告警，都不影响启动。
  RkgVidAv1CalcWinFromRes(ResCount, Res, &AWin);
  if (AWin.ShortIndex != 0) {
    GpuLog('W', "video: memory resource %u at %016llx/%x is not a known video window; ignored",
           AWin.ShortIndex, Res[AWin.ShortIndex - 1].Pa, Res[AWin.ShortIndex - 1].Len);
  }
  if (AWin.HaveDecoder != 0) {
    PHYSICAL_ADDRESS VidPa;

    VidPa.QuadPart = (LONGLONG)AWin.Pa;
    Dev->Vid.Av1Phys = VidPa;
    Dev->Vid.Av1Len = AWin.Len;
    Dev->Vid.Av1 = (volatile UCHAR *)MmMapIoSpaceEx(VidPa, AWin.Len, PAGE_READWRITE | PAGE_NOCACHE);
    if (Dev->Vid.Av1 != NULL) {
      Dev->Vid.HaveAv1 = TRUE;
      GpuLog('I', "video: window av1 %016llx/%x from the ACPI resource list", AWin.Pa, AWin.Len);
    } else {
      GpuLog('W', "video: window av1 %016llx/%x: MmMapIoSpaceEx failed, starting without it", AWin.Pa, AWin.Len);
    }
  }
  if (AWin.HaveMmu != 0) {
    PHYSICAL_ADDRESS VidPa;

    VidPa.QuadPart = (LONGLONG)AWin.MmuPa;
    Dev->Vid.Av1MmuPhys = VidPa;
    Dev->Vid.Av1MmuLen = AWin.MmuLen;
    Dev->Vid.Av1Mmu = (volatile UCHAR *)MmMapIoSpaceEx(VidPa, AWin.MmuLen, PAGE_READWRITE | PAGE_NOCACHE);
    if (Dev->Vid.Av1Mmu != NULL) {
      Dev->Vid.HaveAv1Mmu = TRUE;
      GpuLog('I', "video: window av1 iommu %016llx/%x from the ACPI resource list", AWin.MmuPa, AWin.MmuLen);
    } else {
      GpuLog('W', "video: window av1 iommu %016llx/%x: MmMapIoSpaceEx failed, starting without it",
             AWin.MmuPa, AWin.MmuLen);
    }
  }
  // 编码核 0/1 与各自 IOMMU 组窗口的四块（video_venc_calc.h）：基址在已知视频窗口表里，vdec0 的识别不把它们当未知
  // 块。识别与映射的规则与 vdec0、AV1 相同：只建映射、不访问（编码核的电源域可能断电）；长度不足的块写一行 W（文案
  // 与 vdec0 的一致，长度在行里可见）；基址不在四块之列的块不在这里报（vdec0 的识别按未知块报过）；映射失败只告警，
  // 都不影响启动。
  RkgVidVencCalcWinFromRes(ResCount, Res, &EWin);
  if (EWin.ShortIndex != 0) {
    GpuLog('W', "video: memory resource %u at %016llx/%x is not a known video window; ignored",
           EWin.ShortIndex, Res[EWin.ShortIndex - 1].Pa, Res[EWin.ShortIndex - 1].Len);
  }
  if (EWin.HaveCore0 != 0) {
    Dev->Vid.HaveVenc0 = GpuVidMapWindow(&Dev->Vid.Venc0, &Dev->Vid.Venc0Phys, &Dev->Vid.Venc0Len,
                                         "venc0", EWin.Core0Pa, EWin.Core0Len);
  }
  if (EWin.HaveMmu0 != 0) {
    Dev->Vid.HaveVenc0Mmu = GpuVidMapWindow(&Dev->Vid.Venc0Mmu, &Dev->Vid.Venc0MmuPhys, &Dev->Vid.Venc0MmuLen,
                                            "venc0 iommu", EWin.Mmu0Pa, EWin.Mmu0Len);
  }
  if (EWin.HaveCore1 != 0) {
    Dev->Vid.HaveVenc1 = GpuVidMapWindow(&Dev->Vid.Venc1, &Dev->Vid.Venc1Phys, &Dev->Vid.Venc1Len,
                                         "venc1", EWin.Core1Pa, EWin.Core1Len);
  }
  if (EWin.HaveMmu1 != 0) {
    Dev->Vid.HaveVenc1Mmu = GpuVidMapWindow(&Dev->Vid.Venc1Mmu, &Dev->Vid.Venc1MmuPhys, &Dev->Vid.Venc1MmuLen,
                                            "venc1 iommu", EWin.Mmu1Pa, EWin.Mmu1Len);
  }
  // vdec1 的窗口（video_calc.h 的 RKG_VID_WIN_VDEC1_*，识别在同一函数里完成）：基址在已知视频窗口表里，识别与映射
  // 的规则与 vdec0、AV1、编码核相同：只建映射、不访问（vdec1 的电源域可能断电）；长度不足的块写一行 W（文案与 vdec0
  // 的一致，长度在行里可见）；映射失败只告警，都不影响启动。
  if (VWin.HaveVdec1 != 0) {
    Dev->Vid.HaveVdec1 = GpuVidMapWindow(&Dev->Vid.Vdec1, &Dev->Vid.Vdec1Phys, &Dev->Vid.Vdec1Len,
                                         "vdec1", VWin.Vdec1Pa, VWin.Vdec1Len);
  }
  // VDPU121、rkjpegd 与 VEPU121 的窗口（video_calc.h 的 RKG_VID_WIN_VDPU121_*、RKG_VID_WIN_JPEGD_*、
  // RKG_VID_WIN_JPEGE_*，识别在同一函数里完成）：只建映射、不访问。三个单元都在 PD_VDPU 里，本驱动现有的路径不为
  // 它们上电，映射之后没有任何读写（VEPU121 的四个核共用一块 64 KB 窗口）；长度不足的块已由上面的 ShortIndex 行写出；
  // 映射失败只告警，都不影响启动。
  if (VWin.HaveVdpu121 != 0) {
    Dev->Vid.HaveVdpu121 = GpuVidMapWindow(&Dev->Vid.Vdpu121, &Dev->Vid.Vdpu121Phys, &Dev->Vid.Vdpu121Len,
                                           "vdpu121", VWin.Vdpu121Pa, VWin.Vdpu121Len);
  }
  if (VWin.HaveJpegd != 0) {
    Dev->Vid.HaveJpegd = GpuVidMapWindow(&Dev->Vid.Jpegd, &Dev->Vid.JpegdPhys, &Dev->Vid.JpegdLen,
                                         "jpegd", VWin.JpegdPa, VWin.JpegdLen);
  }
  if (VWin.HaveJpege != 0) {
    Dev->Vid.HaveJpege = GpuVidMapWindow(&Dev->Vid.Jpege, &Dev->Vid.JpegePhys, &Dev->Vid.JpegeLen,
                                         "jpege", VWin.JpegePa, VWin.JpegeLen);
  }
  // RGA3 两个核的窗口（video_calc.h 的 RKG_VID_WIN_RGA30_*、RGA31_*，识别在同一函数里完成）：每核一块 0x1000，
  // 块内 +0xF00 起 0x100 是它的 IOMMU。只建映射、不访问：两个核的电源域在开机时可能断电（核 1 由固件留在上电），
  // 映射之后没有任何读写；长度不足的块已由上面的 ShortIndex 行写出；映射失败只告警，都不影响启动。
  if (VWin.HaveRga30 != 0) {
    Dev->Vid.HaveRga30 = GpuVidMapWindow(&Dev->Vid.Rga30, &Dev->Vid.Rga30Phys, &Dev->Vid.Rga30Len,
                                         "rga3 core0", VWin.Rga30Pa, VWin.Rga30Len);
  }
  if (VWin.HaveRga31 != 0) {
    Dev->Vid.HaveRga31 = GpuVidMapWindow(&Dev->Vid.Rga31, &Dev->Vid.Rga31Phys, &Dev->Vid.Rga31Len,
                                         "rga3 core1", VWin.Rga31Pa, VWin.Rga31Len);
  }
  // IEP2 的窗口（video_calc.h 的 RKG_VID_WIN_IEP2_*，识别在同一函数里完成）：一块 0x1000，盖住单元（设备树 reg 长
  // 0x500）、性能计数 0x600～0x61C 与 +0x800 的 IOMMU（长 0x100）。只建映射、不访问：单元的电源域 PD_VDPU 可能断电，
  // 映射之后没有任何读写；长度不足的块已由上面的 ShortIndex 行写出；映射失败只告警，都不影响启动。
  if (VWin.HaveIep2 != 0) {
    Dev->Vid.HaveIep2 = GpuVidMapWindow(&Dev->Vid.Iep2, &Dev->Vid.Iep2Phys, &Dev->Vid.Iep2Len,
                                        "iep2", VWin.Iep2Pa, VWin.Iep2Len);
  }
  return STATUS_SUCCESS;
}

// StartDevice 第 5 步读服务键 Parameters——JobTimeoutMs / BoQuotaMB（engine.c）、FirmwarePath（REG_SZ，NT 路径；
// 没有或读不了时用缺省 \SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin）。只有 StartDevice 的 bringup 按 Dev->FwPath
// 读文件；D0 从内存重装、不再读文件。
// 另读 FwPrioReorder（DWORD 缺省 1；0 = 不重排、HIGH 组按 MEDIUM 档算 FwPrio，出错时无需重新编译即可退回）与
// PriorityProcesses（REG_MULTI_SZ 映像文件名、不分大小写；没有、读不了或类型不对 = 只有内建 dwm.exe），都只在 StartDevice 读一次。
// 另读 TimeSliceMs（DWORD 缺省 RKG_TIME_SLICE_MS = 50；0 = 关时间片轮转），也只在 StartDevice 读一次。
// 另读 StallKickMs（DWORD 缺省 RKG_STALL_KICK_MS = 10；0 = 关队列卡住时写全局门铃寄存器（doorbell 0）），也只在 StartDevice 读一次。
// 另读 OomSuspendTestUs（DWORD 缺省 0 = 关；0～RKG_OOM_TEST_US_MAX，表外按 0）：每次回 0 块之后按设定的延迟挂起一次的诊断
// 注入开关（suspack.h），只在 StartDevice 读一次。
// 另读 GpuClockMHz（DWORD 缺省 594；198/297/396/594/750，表外 = 198），只在 StartDevice 读一次；P1 每次上电按它写时钟。
// 另读 EngineReset（DWORD；没有或非 0 = 超时恢复走单引擎复位，写 0 = 整卡复位），只在 StartDevice 读一次；复位路径（ddi.c 的
// ResetEngine）每次按读到的值判，不重读，单引擎复位之间不设最小间隔。
// 另读 GpuPv（DWORD；没有或非 0 = 置半虚拟化能力位，写 0 = 不置），只在 StartDevice 读一次；修改后要重启 GPU 设备。
static VOID
GpuReadStartParams (PGPU_DEVICE Dev)
{
  UCHAR                           Buf[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + RKG_PRIO_PROCS_MAX - 2 * sizeof(WCHAR)];
  PKEY_VALUE_PARTIAL_INFORMATION  Info = (PKEY_VALUE_PARTIAL_INFORMATION)Buf;   // PriorityProcesses 原样读
  PRKG_ENGINE                     Eng = RkgEng(Dev);
  HANDLE                          Key = NULL;
  ULONG                           Len = 0;
  UNICODE_STRING                  Path;
  UNICODE_STRING                  FwLogPath;                           // 启动行要打印的第一次要读的路径
  UNICODE_STRING                  SvcPath;
  WCHAR                           SvcBuf[GPU_FW_PATH_MAX];
  WCHAR                           FwLibBuf[GPU_FW_PATH_MAX];
  PCSTR                           FwSource;
  ULONG                           FwChars;
  NTSTATUS                        St;
  NTSTATUS                        ClkSt = STATUS_OBJECT_NAME_NOT_FOUND;   // 键读不了 = 没有 GpuClockMHz（缺省 594）
  ULONG                           ClkReq = 0;
  ULONG                           GpuDisplay = 0;                       // 1 = 显示 DDI 与显示上下文启用
  ULONG                           Vop2Irq = 0;                          // 1 = 没有显示源时也开 VOP2 中断
  NTSTATUS                        TrSt = STATUS_OBJECT_NAME_NOT_FOUND;  // 没有 GpuThermalTripC = 缺省 85
  ULONG                           TrReq = 0;                           // GpuThermalTripC 的原值
  ULONG                           OldFlushIdExp = 0;                   // 已不使用的 Parameters\FlushIdExp 的原值
  NTSTATUS                        PhysSt = STATUS_OBJECT_NAME_NOT_FOUND;   // 没有 DiagPhysAccess = 关
  ULONG                           PhysVal = 0;                         // DiagPhysAccess 的原值
  CHAR                            PhysDetail[64];                      // 启动行里开关的取值说明
  NTSTATUS                        OomTestSt = STATUS_OBJECT_NAME_NOT_FOUND;   // 没有 OomSuspendTestUs = 关
  ULONG                           OomTestVal = 0;                      // OomSuspendTestUs 的原值
  uint32_t                        OomBad = 0;                          // OomSuspendTestUs 的原值超出上限

  RtlInitUnicodeString(&Dev->FwPath, GPU_FW_DEFAULT_PATH);
  Dev->WarmPower = 1;                                  // 缺省 1（温断电）；写 0 走冷路径
  Dev->PowerCycleTest = 0;                             // 缺省 0：电源循环 Escape 一律拒绝
  Dev->StartLeftoverHardReset = 1;                     // 缺省 1：残留状态软复位清不掉时补一次 CRU 硬复位与电源域循环
  Dev->HwCounters = 0;                                 // 缺省 0：不分配环形缓冲、不写全局接口的性能计数器字段、不写日志
  Dev->GpuDvfs = 1;                                    // 缺省 1（按负载选档）；写 0 = 固定档
  Eng->FwPrioReorder = 1;                             // 缺省：重排开；白名单空（PrioProcsBytes 0 = 只有内建 dwm.exe）
  Eng->PrioProcsBytes = 0;
  Eng->TimeSliceMs = RKG_TIME_SLICE_MS;                // 缺省 50 ms；0 = 关轮转
  Eng->StallKickMs = RKG_STALL_KICK_MS;                // 缺省 10 ms；0 = 关
  Eng->EngineReset = 1;                                // 缺省 1（开）：超时恢复只终止出错的组；写 0 = 整卡复位
  Eng->GpuPv = RKG_PV_ON;                              // 缺省开：声明半虚拟化能力位（写 0 关闭）
  Eng->PfPreRead = 0;                                  // 缺省 0：提交前不读用户流与目标行（submit.c 的提交前快照）
  Eng->CohFlushOnMap = 0;                              // 缺省 0：写叶级页表项之前不清理 CPU 缓存（paging.c 的 RkgPgCohFlush）
  Eng->PfScan = 0;                                     // 缺省 0：页错误时不写 pfscan 行（vm.c 的现场扫描）
  Eng->FlushIdMode = JS_FLUSH_ID_SUBMIT;               // 缺省 0：用户态没有给刷新号的作业用提交时读到的 LATEST_FLUSH
  Eng->JobFlushOp = JS_FLUSH_OP_FULL;                  // 缺省 0：序言的 FLUSH_CACHE2 清理并失效（panthor 的做法）
  Eng->JobFlushStress = 0;                             // 缺省 0：不加发无条件刷新
  Eng->JobFlushStressHits = 0;
  Eng->CrossGroupOrder = 0;                            // 缺省 0：各组的作业仍然并行写环
  Eng->OrderHolds = 0;
  Eng->OrderReleases = 0;
  Eng->OrderWait100ns = 0;
  Eng->OrderWaitMax100ns = 0;
  Eng->JobFlushCleanMask = JS_FLUSH_CLEAN_MASK_DEFAULT; // 缺省 0x50002：CS 1 序言不失效其它缓存，CS 0 与 CS 2 失效前先等 CS 1
  Eng->FlushIdReserved = 0;
  Eng->PfSceneSeq = 0;                                 // 缺省 0：不写没有页错误时的对照现场行
  Eng->PfSceneSeqDone = 0;
  Eng->PfFirst = 0;                                    // 缺省 0：归属行前 16 次、命令流转储与现场扫描各前 4 次
  Eng->KboInit = RKG_KBO_INIT_FLUSH;                   // 缺省 1：内核缓冲清零之后做 CPU 缓存维护，分块堆的块头写零（gem.c、heap.c）
  Eng->HeapCtxShare = RKG_HEAP_CTX_SHARE_NONE;         // 缺省 0：heap context 的页表项不共享（照 kbase，heap.c）
  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (!NT_SUCCESS(St)) {
    Key = NULL;
    GpuLog('W', "start device: service Parameters key not readable (0x%08x): defaults", St);
  }
  RkgEngineApplyParams(Eng, Key);
  if (Key != NULL) {
    St = GpuRegQueryString(Key, L"FirmwarePath", Dev->FwPathBuf, sizeof(Dev->FwPathBuf), &Path);
    if (NT_SUCCESS(St)) {
      Dev->FwPath = Path;
    } else if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
      GpuLog('W', "start device: Parameters\\FirmwarePath unusable (0x%08x): default path", St);
    }
    (VOID)GpuRegQueryULong(Key, L"FwPrioReorder", &Eng->FwPrioReorder);   // 没有或类型不对 = 缺省 1（失败不写值）；非 0 即开
    (VOID)GpuRegQueryULong(Key, L"TimeSliceMs", &Eng->TimeSliceMs);      // 没有或类型不对 = 缺省 50；0 = 关轮转
    (VOID)GpuRegQueryULong(Key, L"StallKickMs", &Eng->StallKickMs);      // 没有或类型不对 = 缺省 10；0 = 关
    (VOID)GpuRegQueryULong(Key, L"EngineReset", &Eng->EngineReset);      // 没有或类型不对 = 缺省 1（开，查询失败不写值）；写 0 即关
    (VOID)GpuRegQueryULong(Key, L"WarmPower", &Dev->WarmPower);          // 没有或类型不对 = 缺省 1（温断电）；写 0 走冷路径
    (VOID)GpuRegQueryULong(Key, L"PowerCycleTest", &Dev->PowerCycleTest); // 没有或类型不对 = 缺省 0（拒绝）；非 0 归一为 1
    PhysSt = GpuRegQueryULong(Key, L"DiagPhysAccess", &PhysVal);        // 只有 REG_DWORD 1 才算开；读法与 LiveLog 相同
    ClkSt = GpuRegQueryULong(Key, L"GpuClockMHz", &ClkReq);               // 没有 = 594；表外或类型不对 = 198（hw.c GpuClockSelect）
    (VOID)GpuRegQueryULong(Key, L"GpuDvfs", &Dev->GpuDvfs);               // 没有或类型不对 = 缺省 1；写 0 = 固定档
    TrSt = GpuRegQueryULong(Key, L"GpuThermalTripC", &TrReq);             // 没有/类型不对 = 缺省 85；表外夹到 50～85 并记 'W'
    (VOID)GpuRegQueryULong(Key, L"Vop2Irq", &Vop2Irq);                   // 没有显示源时也开 VOP2 中断
    (VOID)GpuRegQueryULong(Key, L"HwCounters", &Dev->HwCounters);        // 没有/类型不对 = 缺省 0（查询失败不写值）
    (VOID)GpuRegQueryULong(Key, L"PfPreRead", &Eng->PfPreRead);          // 没有/类型不对 = 缺省 0（关）；非 0 = 开，只供上板取证
    (VOID)GpuRegQueryULong(Key, L"CohFlushOnMap", &Eng->CohFlushOnMap);  // 没有/类型不对 = 缺省 0（关）；非 0 = 开，只供上板取证
    (VOID)GpuRegQueryULong(Key, L"PfScan", &Eng->PfScan);                // 没有/类型不对 = 缺省 0（关）；非 0 = 开，只供上板取证
    (VOID)GpuRegQueryULong(Key, L"PfFirst", &Eng->PfFirst);              // 没有/类型不对 = 缺省 0（内建上限）；大于 1024 按 1024
    (VOID)GpuRegQueryULong(Key, L"FlushIdMode", &Eng->FlushIdMode);      // 没有/类型不对 = 缺省 0；1 = 每个作业无条件刷新，2 = 写环时取号
    (VOID)GpuRegQueryULong(Key, L"JobFlushOp", &Eng->JobFlushOp);        // 没有/类型不对 = 缺省 0；1、2 只供上板实验
    (VOID)GpuRegQueryULong(Key, L"JobFlushStress", &Eng->JobFlushStress); // 没有/类型不对 = 缺省 0（关）；非 0 只供上板实验
    (VOID)GpuRegQueryULong(Key, L"CrossGroupOrder", &Eng->CrossGroupOrder); // 没有/类型不对 = 缺省 0（关）；非 0 只供上板诊断
    (VOID)GpuRegQueryULong(Key, L"JobFlushCleanMask", &Eng->JobFlushCleanMask); // 没有/类型不对 = 缺省 0x50002；0 = 都照 JobFlushOp
    (VOID)GpuRegQueryULong(Key, L"PfSceneSeq", &Eng->PfSceneSeq);        // 没有/类型不对 = 缺省 0（关）；非 0 只供上板取证
    (VOID)GpuRegQueryULong(Key, L"FlushIdExp", &OldFlushIdExp);          // 已不使用的值名：只为在启动行里指出它不再生效
    (VOID)GpuRegQueryULong(Key, L"KboInit", &Eng->KboInit);              // 没有/类型不对 = 缺省 1；0 与 2 只供上板对照与实验
    (VOID)GpuRegQueryULong(Key, L"HeapCtxShare", &Eng->HeapCtxShare);    // 没有/类型不对 = 缺省 0；1 只供上板对照
    OomTestSt = GpuRegQueryULong(Key, L"OomSuspendTestUs", &OomTestVal); // 没有 = 0（关）；表外与读不出写原因后按 0
    RtlInitUnicodeString(&Path, L"PriorityProcesses");
    if (NT_SUCCESS(ZwQueryValueKey(Key, &Path, KeyValuePartialInformation, Info, sizeof(Buf), &Len)) &&
        Info->Type == REG_MULTI_SZ && (Info->DataLength & 1) == 0 && Info->DataLength <= sizeof(Eng->PrioProcs) - 2 * sizeof(WCHAR)) {
      RtlCopyMemory(Eng->PrioProcs, Info->Data, Info->DataLength);
      Eng->PrioProcs[Info->DataLength / sizeof(WCHAR)] = L'\0';   // 强制双 NUL 收尾（REG_MULTI_SZ 正常自带；缓冲多留 2 个 WCHAR）
      Eng->PrioProcs[Info->DataLength / sizeof(WCHAR) + 1] = L'\0';
      Eng->PrioProcsBytes = Info->DataLength + 2 * sizeof(WCHAR);
    }
    ZwClose(Key);
  }
  // 启动行写第一次真正要读的路径与来源。GpuFwLoadFromFile 在没有覆盖（FirmwarePath 缺失或等于旧缺省
  // 路径）时先读服务键 ImagePath 同目录的固件；这里按同一判据算出那一条。读不出或拼不出时打旧路径，表示 fw.c
  // 会退回它。只算日志，不改 Dev->FwPath，也不改加载流程。
  FwLogPath = Dev->FwPath;
  FwSource = "Parameters\\FirmwarePath override";
  if (RkgFwPathSame((const uint16_t *)Dev->FwPath.Buffer, (ULONG)(Dev->FwPath.Length / sizeof(WCHAR)),
                    (const uint16_t *)GPU_FW_DEFAULT_PATH, (ULONG)(RTL_NUMBER_OF(GPU_FW_DEFAULT_PATH) - 1)) != 0) {
    FwSource = "legacy path (service ImagePath not readable)";
    St = GpuRegQueryServiceString(L"ImagePath", SvcBuf, sizeof(SvcBuf), &SvcPath);
    if (NT_SUCCESS(St)) {
      FwChars = RkgFwPathSibling((const uint16_t *)SvcPath.Buffer, (ULONG)(SvcPath.Length / sizeof(WCHAR)),
                                 (const uint16_t *)GPU_FW_FILE_NAME, (ULONG)(RTL_NUMBER_OF(GPU_FW_FILE_NAME) - 1),
                                 (uint16_t *)FwLibBuf, (ULONG)RTL_NUMBER_OF(FwLibBuf));
      if (FwChars != 0) {
        FwLogPath.Buffer = FwLibBuf;
        FwLogPath.Length = (USHORT)(FwChars * sizeof(WCHAR));
        FwLogPath.MaximumLength = sizeof(FwLibBuf);
        FwSource = "driver library directory (service ImagePath)";
      }
    }
  }
  GpuLog('I', "start device: firmware path %wZ (%s); fw prio reorder %lu, priority processes %lu bytes; time slice %lu ms; "
         "stall kick %lu ms", &FwLogPath, FwSource, Eng->FwPrioReorder, Eng->PrioProcsBytes, Eng->TimeSliceMs,
         Eng->StallKickMs);
  Eng->EngineReset = (Eng->EngineReset != 0) ? 1u : 0u;
  GpuLog('I', "start device: engine reset %lu (EngineReset; 1 = terminate only the groups with outstanding work on a timeout, 0 = "
         "whole adapter reset)", Eng->EngineReset);
  Dev->WarmPower = (Dev->WarmPower != 0) ? 1u : 0u;     // 非 0 即开，日志只写 0/1
  GpuLog('I', "start device: warm power %lu (WarmPower; 1 = suspend the groups and keep the memory on D3, 0 = the cold path)",
         Dev->WarmPower);
  Dev->PowerCycleTest = (Dev->PowerCycleTest != 0) ? 1u : 0u;   // 非 0 即开，日志只写 0/1
  GpuLog('I', "start device: power cycle test %lu (PowerCycleTest; 1 = accept escape 0x813, 0 = refuse it)",
         Dev->PowerCycleTest);
  GpuReadStartLeftoverSwitch(Dev);
  GpuReadTdrSoftResetFailSwitch(Dev);
  GpuReadTermAckDropSwitch(Dev);
  // 物理地址读写开关：0x811 READ_PHYS 与 0x812 WRITE_PHYS 只在 Parameters\DiagPhysAccess 读到 REG_DWORD 1 时受理。
  // 没有这个值、类型不对、取值是别的都按关，三种原因在启动行与拒绝行里分开写。发行版的两份 INF 不写这个值（缺省即关）；
  // 开发板的安装脚本在设备启动之前写 1（tools\install-gpu.ps1 的 Set-GpuDiagPhysAccessOn）。
  // 这一行报的是本次启动读到的初始值；此后的每一笔 0x811、0x812 都由 GpuDiagPhysAccessRefresh 在判定之前重读，
  // 运行中改这个值不必重启 GPU 设备。
  // 读回结果的三分：只有 STATUS_OBJECT_NAME_NOT_FOUND（键或值名不存在）算"没有这个值"，其余非成功都算"有这个值、
  //   类型或长度不对"。GpuRegQueryULong 对不是 REG_DWORD 的值回 STATUS_OBJECT_TYPE_MISMATCH，而长度超过 4 字节的
  //   非 REG_DWORD 在取数据时先回 STATUS_BUFFER_OVERFLOW（同一判法见 video_hw.c 的 RkgVidRtpmSwitchRead）：两者都
  //   说明有个值却读不出来，配置写错时要把这个原因写出来，不能写成"没有这个值"。
  Dev->DiagPhysValue = PhysVal;
  Dev->DiagPhysAccess = RkgEscPhysSwitch(NT_SUCCESS(PhysSt) ? RKG_ESC_PHYS_READ_FOUND :
                                        ((PhysSt == STATUS_OBJECT_NAME_NOT_FOUND) ? RKG_ESC_PHYS_READ_MISSING :
                                                                                    RKG_ESC_PHYS_READ_WRONG_TYPE),
                                        PhysVal);
  switch (Dev->DiagPhysAccess) {
  case RKG_ESC_PHYS_ON:
    RtlStringCbCopyA(PhysDetail, sizeof(PhysDetail), "is REG_DWORD 1");
    break;
  case RKG_ESC_PHYS_NOT_ONE:
    (VOID)RtlStringCbPrintfA(PhysDetail, sizeof(PhysDetail), "is 0x%lx, want REG_DWORD 1", PhysVal);
    break;
  case RKG_ESC_PHYS_WRONG_TYPE:
    RtlStringCbCopyA(PhysDetail, sizeof(PhysDetail), "is not a REG_DWORD");
    break;
  default:
    RtlStringCbCopyA(PhysDetail, sizeof(PhysDetail), "is absent");
    break;
  }
  GpuLog('I', "start device: diag phys access %s (Parameters\\DiagPhysAccess %s; 1 = accept escapes 0x811 and 0x812, "
         "any other state refuses both; initial value, 0x811 and 0x812 read the switch again for each escape)",
         (Dev->DiagPhysAccess == RKG_ESC_PHYS_ON) ? "on" : "off", PhysDetail);
  // 半虚拟化开关归一成 0/1：没有这个值、类型不对、键打不开按缺省开（1）处理；写 0 关闭，非 0 打开。
  // 置位点在 qai.c 的 RkgQaiDriverCaps（DRIVERCAPS 在 StartDevice 之后才问，这里读的值赶得上）。
  GpuReadGpuPvSwitch(Dev);
  GpuClockSelect(Dev, ClkSt, ClkReq);                  // 只记选择；P1（StartDevice 与每次 D0）按它写 CRU
  Dev->GpuDvfs = (Dev->GpuDvfs != 0) ? 1u : 0u;        // 非 0 归一为 1，日志只写 0/1
  GpuLog('I', "start device: gpu dvfs %lu (GpuDvfs; 1 = pick a tier from the load between 198 and %lu MHz, 0 = stay at %lu MHz)",
         Dev->GpuDvfs, Dev->GpuClockLimitMhz, Dev->GpuClockLimitMhz);
  // 内核缓冲的初始化方式与页错误诊断的开关：表外的 KboInit 按缺省。三项都取缺省值时不写日志；取了别的值时各写一行，
  // 上板脚本据此确认开关已生效。
  if (Eng->KboInit > RKG_KBO_INIT_POISON) {
    GpuLog('W', "start device: KboInit %lu is not 0, 1 or 2: using %u", Eng->KboInit, RKG_KBO_INIT_FLUSH);
    Eng->KboInit = RKG_KBO_INIT_FLUSH;
  }
  if (Eng->KboInit != RKG_KBO_INIT_FLUSH) {
    GpuLog('W', "start device: KboInit %lu (0 = no CPU cache maintenance after the kernel buffers are zeroed and no explicit "
           "zero of the tiler heap chunk header, 1 = default, 2 = default plus a sentinel fill of every new tiler heap chunk "
           "after its header)", Eng->KboInit);
  }
  // heap context 页表项的共享属性（heap.c 文件头差别 11）：表外的值写出原值后按缺省。这一行每次设备启动都写，上板脚本
  // 按它确认生效值；取对照值 1 时写成 W。
  if (Eng->HeapCtxShare > RKG_HEAP_CTX_SHARE_INNER) {
    GpuLog('W', "start device: HeapCtxShare %lu is not 0 or 1: using %u", Eng->HeapCtxShare, RKG_HEAP_CTX_SHARE_NONE);
    Eng->HeapCtxShare = RKG_HEAP_CTX_SHARE_NONE;
  }
  GpuLog((Eng->HeapCtxShare != RKG_HEAP_CTX_SHARE_NONE) ? 'W' : 'I',
         "start device: HeapCtxShare %lu (tiler heap context pages: 0 = non-shareable as in the Arm kernel driver, "
         "1 = inner shareable as in panthor; applied when a process creates its first tiler heap)", Eng->HeapCtxShare);
  // tiler OOM 的诊断注入开关（suspack.h）。读不出（不是 REG_DWORD）与超出上限的原值各写一行原因、按 0；启动行每次都写，
  // 上板按它确认生效值，打开时写成 W。
  Eng->OomSuspendTestUs = RkgSuspOomTestUs(NT_SUCCESS(OomTestSt) ? 1u : 0u, OomTestVal, &OomBad);
  if (OomBad != 0u) {
    GpuLog('W', "start device: Parameters\\OomSuspendTestUs is %lu, above %u: using 0 (off)", OomTestVal, RKG_OOM_TEST_US_MAX);
  } else if (!NT_SUCCESS(OomTestSt) && OomTestSt != STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('W', "start device: Parameters\\OomSuspendTestUs not readable as a REG_DWORD (0x%08x): using 0 (off)", OomTestSt);
  }
  GpuLog((Eng->OomSuspendTestUs != 0) ? 'W' : 'I',
         "start device: tiler OOM test suspend %lu us (OomSuspendTestUs; 0 = off, otherwise a diagnostic SUSPEND of the group "
         "that many us after every no-chunk TILER_OOM reply; every SUSPEND is held around a TILER_OOM reply for at most %u us)",
         Eng->OomSuspendTestUs, RKG_OOM_HOLD_CAP_US);
  // 作业序言的缓存刷新：取号方式与三个上板开关。表外的值按缺省并写出原值。这一行每次设备启动都写（含全部取缺省时），
  // 上板脚本按它确认开关的生效值。
  if (Eng->FlushIdMode >= JS_FLUSH_ID_MODE_COUNT) {
    GpuLog('W', "start device: FlushIdMode %lu is not 0, 1 or 2: using %u", Eng->FlushIdMode, JS_FLUSH_ID_SUBMIT);
    Eng->FlushIdMode = JS_FLUSH_ID_SUBMIT;
  }
  if (Eng->JobFlushOp >= JS_FLUSH_OP_COUNT) {
    GpuLog('W', "start device: JobFlushOp %lu is not 0, 1, 2 or 3: using %u", Eng->JobFlushOp, JS_FLUSH_OP_FULL);
    Eng->JobFlushOp = JS_FLUSH_OP_FULL;
  }
  if (Eng->JobFlushStress > JS_FLUSH_REPEAT_MAX) {
    GpuLog('W', "start device: JobFlushStress %lu is above %u: using %u", Eng->JobFlushStress, JS_FLUSH_REPEAT_MAX,
           JS_FLUSH_REPEAT_MAX);
    Eng->JobFlushStress = JS_FLUSH_REPEAT_MAX;
  }
  GpuLog((Eng->FlushIdMode != JS_FLUSH_ID_SUBMIT || Eng->JobFlushOp != JS_FLUSH_OP_FULL || Eng->JobFlushStress != 0 ||
          Eng->PfSceneSeq != 0) ? 'W' : 'I',
         "start device: FlushIdMode %lu JobFlushOp %lu JobFlushStress %lu PfSceneSeq %lu (flush id of a job submitted with "
         "id 0: 0 = the LATEST_FLUSH register value read when the submission is accepted, 1 = stays 0 so every job flushes "
         "unconditionally, 2 = read when the job is written to the ring; preamble FLUSH_CACHE2: 0 = clean and invalidate, "
         "1 = not issued, 2 = clean only, 3 = clean and invalidate L2 and LSC, other caches untouched; stress: unconditional flushes in the preamble of a job on CS 1 or 2 while CS 0 of "
         "its group has a job in flight; scene: control scene lines before this job number of CS 1 is written to the "
         "ring); register window 0x%lx byte(s), LATEST_FLUSH %s", Eng->FlushIdMode, Eng->JobFlushOp, Eng->JobFlushStress,
         Eng->PfSceneSeq, (ULONG)Dev->RegsLen,
         (Dev->RegsLen >= CSF_GPU_LATEST_FLUSH_ID + 4u) ? "readable" :
         "outside the window (jobs get flush id 0: every job flushes unconditionally)");
  if (Eng->JobFlushOp != JS_FLUSH_OP_FULL || Eng->JobFlushStress != 0) {
    GpuLog('W', "start device: EXPERIMENT SWITCH IN EFFECT: JobFlushOp %lu JobFlushStress %lu. These values are for board "
           "experiments only: JobFlushOp 1 or 2 lets a job read stale data from the GPU caches (wrong pixels, wrong buffer "
           "contents, GPU page faults), JobFlushOp 3 leaves the read-only caches (texture, instruction) uncleared between "
           "jobs, JobFlushStress adds cache flushes that slow every job and can raise GPU page faults. "
           "Delete both values under Services\\rk3588gpu\\Parameters and restart the GPU device for normal use",
           Eng->JobFlushOp, Eng->JobFlushStress);
  }
  // 跨组按提交号写环：只在打开时写一行 W（关时不写，缺省的启动日志不变）。上板切片按这一行确认开关生效
  if (Eng->CrossGroupOrder != 0) {
    Eng->CrossGroupOrder = 1;
    GpuLog('W', "start device: EXPERIMENT SWITCH IN EFFECT: CrossGroupOrder 1. A job of a WDDM context is written to its "
           "ring only after every earlier submission of the other contexts in the fence retire table has completed, so the "
           "contexts no longer overlap on the GPU (board diagnostic; frames get slower when several contexts are busy). "
           "Delete the value under Services\\rk3588gpu\\Parameters and restart the GPU device for normal use");
  }
  // 按子队列选序言的做法：每次启动写一行，取值不是缺省时升为 W
  if (Eng->JobFlushCleanMask == JS_FLUSH_CLEAN_MASK_DEFAULT) {
    GpuLog('I', "start device: JobFlushCleanMask 0x%lx (default; bit n skips other-cache invalidate in CS n preamble "
           "FLUSH_CACHE2 while L2/LSC still clean and invalidate; bit 16+n waits for prior CS 1 fragment jobs before "
           "FULL FLUSH_CACHE2; other CSs use JobFlushOp %lu)", Eng->JobFlushCleanMask, Eng->JobFlushOp);
  } else {
    GpuLog('W', "start device: JobFlushCleanMask 0x%lx (default 0x%x; bit n skips other-cache invalidate in CS n "
           "preamble; bit 16+n waits for prior CS 1 before FULL FLUSH_CACHE2; other CSs use JobFlushOp %lu). NON-DEFAULT "
           "VALUE IN EFFECT: 0 brings back fragment PLR page faults; clearing bit 16/18 lets other-cache invalidates "
           "overlap CS 1; skipping all CSs can read stale shaders or params. Delete "
           "Services\\rk3588gpu\\Parameters\\JobFlushCleanMask and restart the GPU device for normal use",
           Eng->JobFlushCleanMask, JS_FLUSH_CLEAN_MASK_DEFAULT, Eng->JobFlushOp);
  }
  if (OldFlushIdExp != 0) {
    GpuLog('W', "start device: Parameters\\FlushIdExp %lu is no longer read: use FlushIdMode (2 = the flush id is read when "
           "the job is written to the ring)", OldFlushIdExp);
  }
  if (Eng->PfScan != 0 || Eng->PfFirst != 0) {
    Eng->PfScan = (Eng->PfScan != 0) ? 1u : 0u;
    GpuLog('I', "start device: PfScan %lu, PfFirst %lu (page fault diagnostics: fault attribution lines for the first %lu "
           "fault(s), command stream dumps for the first %lu CS_FATAL event(s) and %s for the first %lu fault(s) of this "
           "device start)", Eng->PfScan, Eng->PfFirst, RkgPfFirstLimit(Eng, RKG_PF_HIST_FIRST),
           RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX), (Eng->PfScan != 0) ? "pfscan" : "pfheap (tiler heap lines)",
           RkgPfFirstLimit(Eng, (Eng->PfScan != 0) ? RKG_PF_DUMP_MAX : RKG_PF_HEAP_FIRST));
  }
  {
    // 降频温度。没有这个值或类型不是 REG_DWORD 时取缺省 85；不在 50～85 时夹到最近的边界并写取值。
    int Bad = 0;

    Dev->ThermalTripC = GpuThermalTripPick(NT_SUCCESS(TrSt), TrReq, &Bad);
    if (TrSt == STATUS_OBJECT_TYPE_MISMATCH) {
      GpuLog('W', "start device: Parameters\\GpuThermalTripC is not a REG_DWORD: using %lu C", Dev->ThermalTripC);
    } else if (Bad) {
      GpuLog('W', "start device: GpuThermalTripC %lu outside %u..%u: using %lu C", TrReq, GPU_THERMAL_TRIP_MIN_C,
             GPU_THERMAL_TRIP_MAX_C, Dev->ThermalTripC);
    }
    GpuLog('I', "start device: thermal trip %lu C (GpuThermalTripC; throttling starts at this temperature, recovery 2 C below)",
           Dev->ThermalTripC);
  }
  // GpuDisplay 不再从注册表读，取 DriverEntry 记下的值（启动标记或注册表开关）：显示 DDI 表在 DriverEntry
  // 就定了，这里再读一次可能与它不一致。同一次加载内重启 GPU 设备也按这个值走。
  GpuDisplay = RkgDispGpuDisplayAtLoad();
  RkgDispSetParams(GpuDisplay, Vop2Irq);
  if (GpuDisplay != 0 || Vop2Irq != 0) {   // 开关都没设时不写日志、不改任何字段
    GpuLog('I', "start device: GpuDisplay %lu, Vop2Irq %lu", GpuDisplay, Vop2Irq);
  }
  // Mali 硬件性能计数器的实验开关：只有 1 打开。没有或为 0 时不写日志，缺省路径的日志与没有这个开关时相同。
  if (Dev->HwCounters != 0) {
    GpuLog(Dev->HwCounters == 1u ? 'I' : 'W', "start device: hardware counters %s (HwCounters %lu; 1 = map a sample ring "
           "buffer at firmware load and enable the firmware performance counters, any other value = off)",
           Dev->HwCounters == 1u ? "on" : "off", Dev->HwCounters);
    Dev->HwCounters = (Dev->HwCounters == 1u) ? 1u : 0u;
  }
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

// ---- 设备启停层：上电与装载（panthor_device_resume 的 GPU 一段 + panthor_fw_init / panthor_fw_post_reset） ------------------

// ---- 启动时的残留状态恢复（panthor_device_reset_work 的慢复位前半段） -----------------------------------------------------
// StartDevice 在上电之前读到 GPU 电源域已开着（PMU_BISR_STATUS4 的 PMU_GPU_REPAIR_BIT，与上电 P3 同一判据），说明上一个
// 适配器上下文没有断电（例如停在 BROKEN）：MCU 可能仍在运行，并访问上一个上下文保留的内存池。新上下文的 HwState 从 OFF
// 开始，这一痕迹是它唯一能看到的。上电完成（HwState ON）之后、现有的软复位之前，照 panthor_device_reset_work 的
// panthor_fw_pre_reset(ptdev, true) 与 panthor_mmu_pre_reset 先做两步：
//   1. 三路中断屏蔽 0、INT_CLEAR 全 1。job 一路对应 panthor_fw_pre_reset 里的 panthor_irq_suspend；MMU 一路对应
//      panthor_mmu_pre_reset 里的 panthor_irq_suspend（panthor 在停 MCU 之后才做）；panthor 复位路径不屏蔽 GPU 一路，
//      GPU 一路的屏蔽与三路 INT_CLEAR 是本驱动的做法：本驱动轮询等待，照 GpuEnterBroken 的写法；
//   2. MCU_STATUS 不是 DISABLED 时经 GpuMcuHaltAndDisable 停 MCU：新上下文的全局接口没有就绪，它不发 GLB_HALT，直接写
//      MCU_CONTROL = DISABLE 并等 DISABLED 100 ms，与 panthor_fw_pre_reset 里的 panthor_fw_stop 相同；超时同 panthor
//      只记日志，照样往下做。
// 不在复位前清缓存：panthor 的复位路径在软复位之前同样不清；上一个上下文的内存池保留到重启，L2 里的脏行只会写回那份
// 内存。调用者持 CtlLock、HwState ON。PASSIVE。
static VOID
GpuLeftoverStopLocked (PGPU_DEVICE Dev, ULONG Pmu290)
{
  ULONG Mcu = GpuRd(Dev, MCU_STATUS);
  ULONG Last = 0;

  GpuLog('W', "start device: GPU power domain already on before power-on (PMU 290=%08x): the previous adapter context did not "
         "power it off (for example it stopped in BROKEN); stopping the MCU, then a soft reset. MCU_STATUS %u MCU_CONTROL %u "
         "GPU_STATUS %08x RAWSTAT gpu=%08x job=%08x mmu=%08x L2_READY %08x AS0 TRANSCFG %016llx AS0 STATUS %08x", Pmu290, Mcu,
         GpuRd(Dev, MCU_CONTROL), GpuRd(Dev, GPU_STATUS), GpuRd(Dev, GPU_INT_BASE + INT_RAWSTAT),
         GpuRd(Dev, JOB_INT_BASE + INT_RAWSTAT), GpuRd(Dev, MMU_INT_BASE + INT_RAWSTAT), GpuRd(Dev, GPU_L2_READY),
         GpuRd64(Dev, AS_TRANSCFG(0)), GpuRd(Dev, AS_STATUS(0)));
  GpuLogPersist();                                   // 风险点：写 MCU_CONTROL 与 GPU_CMD 之前
  GpuSetMasks(Dev, 0, 0, 0);
  GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, MMU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
  if (Mcu != MCU_STATUS_DISABLED) {
    (VOID)GpuMcuHaltAndDisable(Dev, GPU_TIMEOUT_MCU_DISABLE_MS, &Last);   // 超时行与现场由它写出；照 panthor_fw_stop 继续
  }
}

// Parameters\TdrSoftResetFail（REG_DWORD）。测试注入，缺省 0 = 关：
//   1 = TDR 的软复位（RkgResetSteps 的 HardRetry 分支）在完成后被判为超时，从而走已有的 CRU 硬复位与电源域一段；
//   2 = 1 的全部，另加一次 CSG 挂起确认丢失（group.c 的 RkgSuspAckDropArmed）：固件确认了也当没到，请求到上限后升级成
//       终止，走到 RkgCsgSuspStuckNoteLocked 的现场判读，再到整卡复位的硬复位与电源域一段。值 2 的这一次隐藏只在本
//       次设备启动里用一次（Dev->TdrSoftResetFailUsed）：之后这批挂起照常确认，切片才判得了"复位之后提交照常完成"。
// 正式包里没有 INF 写这个值，管理员不写就不生效。只读参数键；键打不开或值读不出按 0。表外的值按 2（含 1 的全部）。
// 开机闸门：值只对「设定之后的那一次设备启动」生效。本次开机的第一次 StartDevice——驱动随系统加载的那一次——读到不为 0
// 时按 0 处理，并把这次开机记进持久状态键 TdrSoftResetFailBoot（GpuFirstStartDeviceOfBoot），另写一行 'W' 说明为什么没
// 注入。依据：开关由脚本写进参数键，参数键按系统规定只读，开机时读到的值只能是上一次开机留下的；注入让开发板蓝屏时值就
// 留在注册表里，于是一次失败变成每次开机约一分钟又蓝屏一次。切片的路是「写开关 → 重启 GPU 设备 → 加载」：那时本次开机
// 已经启动过设备（标记已是本次开机），照常注入。
// 开着时写一行 'W'（板上据此确认开关进了这一次驱动加载）。StartDevice 读一次。PASSIVE。
_Use_decl_annotations_
VOID
GpuReadTdrSoftResetFailSwitch (PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  ULONG    Val = 0;
  BOOLEAN  BootStart;

  Dev->TdrSoftResetFail = 0;
  Dev->TdrSoftResetFailUsed = FALSE;                  // 每次设备启动重新给一次注入机会
  // 开机标记先处理：本次开机的第一次 StartDevice 一定写它（与参数键能不能打开无关）。
  BootStart = GpuFirstStartDeviceOfBoot(L"TdrSoftResetFailBoot", "TdrSoftResetFail", &g_RkgTdrSoftResetFailBootDone,
                                        &g_RkgTdrSoftResetFailBootDoneSet);
  if (!NT_SUCCESS(GpuRegOpenParameters(KEY_READ, &Key))) {
    return;
  }
  if (!NT_SUCCESS(GpuRegQueryULong(Key, L"TdrSoftResetFail", &Val))) {
    Val = 0;
  }
  ZwClose(Key);
  if (BootStart && Val != 0) {
    GpuLog('W', "start device: TdrSoftResetFail %lu left over from the previous boot: no injection on this boot's first "
           "start (a test injection takes effect only for the device start after it is set, so a leftover value cannot "
           "turn one failure into a crash loop at every boot; the parameter key is read-only, the driver records the boot "
           "in the persistent state)", Val);
    Val = 0;
  }
  Dev->TdrSoftResetFail = (Val >= 2u) ? 2u : ((Val != 0) ? 1u : 0u);
  if (Dev->TdrSoftResetFail == 2) {
    GpuLog('W', "start device: TDR soft reset failure injection 2, CSG suspend ack dropped (Parameters\\TdrSoftResetFail; test "
           "only: as 1, and a CSG suspend the firmware acked is treated as not arrived so the request escalates to TERMINATE "
           "and the suspend-stuck read runs; delete the value and restart the GPU device to recover)");
  } else if (Dev->TdrSoftResetFail != 0) {
    GpuLog('W', "start device: TDR soft reset failure injection 1 (Parameters\\TdrSoftResetFail; test only: a TDR soft reset "
           "that completed is reported as timed out so the CRU hard reset and the power-domain path run; delete the value and "
           "restart the GPU device to recover)");
  }
}

// Parameters\TermAckDrop（REG_DWORD）。测试注入，缺省 0 = 关。值按位解释（group.c 的 RkgTermAckDropDecode）：
//   [7:0]   槽掩码（bit i = CSG i；0 = 自动，本设备启动里第一个发出被丢类型的槽）
//   [11:8]  丢该槽第几次同类请求（0 = 每一次、含重发；1 = 只丢第一次；2 = 只丢第二次 …）
//   16      丢 TERMINATE 的确认；17 丢 SUSPEND 的确认；18 丢 START / RESUME 的确认（三位都不写 = 只丢 TERMINATE）
// 值 1 是上一轮的旧写法（自动选槽、每次都丢、只丢 TERMINATE），保留是为了旧切片与旧脚本不用改。被丢的确认一律当没到：
// 杀组路径等满 100 ms、重发 20 ms 之后排 RKGPU_RESET_CSG_ACK_TIMEOUT，复位②③ 只跳过记了账的槽、其余槽照常终止
// （切片 docs/kmd/recovery/engine-reset 的 term-ack-drop 各个场景据此判"pre-reset 只丢一组"）。只在复位用过一次之后
// 作废（Dev->TermAckDropUsed），之后的请求照常确认，切片才判得了"复位之后提交照常完成"。正式包里没有 INF 写这个值，
// 管理员不写就不生效。
// 开机闸门与 TdrSoftResetFail 同一套（GpuFirstStartDeviceOfBoot + 持久状态键 TermAckDropBoot）：值只对「设定之后的那一次
// 设备启动」生效，上一次开机留下的值在本次开机的第一次 StartDevice 按 0 处理并写一行 'W'。切片的路是「写开关 → 重启 GPU
// 设备 → 加载」。开着时写一行 'W'（板上据此确认开关进了这一次驱动加载）。StartDevice 读一次。PASSIVE。
_Use_decl_annotations_
VOID
GpuReadTermAckDropSwitch (PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  ULONG    Val = 0;
  BOOLEAN  BootStart;

  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;                       // 每次设备启动重新给一次注入机会
  RkgSchedResetTermAckDrop();                         // 注入用的几个文件级量跟着设备启动重来（跨适配器与跨开机不带上一次的槽号）
  BootStart = GpuFirstStartDeviceOfBoot(L"TermAckDropBoot", "TermAckDrop", &g_RkgTermAckDropBootDone,
                                        &g_RkgTermAckDropBootDoneSet);
  if (!NT_SUCCESS(GpuRegOpenParameters(KEY_READ, &Key))) {
    return;
  }
  if (!NT_SUCCESS(GpuRegQueryULong(Key, L"TermAckDrop", &Val))) {
    Val = 0;
  }
  ZwClose(Key);
  if (BootStart && Val != 0) {
    GpuLog('W', "start device: TermAckDrop %lu left over from the previous boot: no injection on this boot's first start "
           "(a test injection takes effect only for the device start after it is set; delete the value and restart the GPU "
           "device)", Val);
    Val = 0;
  }
  Dev->TermAckDrop = Val;                             // 原值透传：槽掩码 / 第几次 / 类型位由 group.c 解释
  if (Dev->TermAckDrop != 0) {
    // 位域的两种写法提示（跟着这个开关读到的值判定；放在 StartLeftoverHardReset 那一侧读的是另一个值，永远走不到）：
    // 它读的是 StartLeftoverHardReset 的值、还被套在"查询失败"那一支里，板上从来没打印过）。
    if ((Val & 0x70000u) == 0) {
      GpuLog('W', "start device: TermAckDrop 0x%08lx has no type bit (16 TERMINATE / 17 SUSPEND / 18 START), so only TERMINATE "
             "acknowledgements are dropped and the low byte is a slot mask: slot 0 is 0x00010001, the old \"any non-zero value = the "
             "first slot that asks\" reading no longer applies", Val);
    }
    if ((Val & 0xFFu) == 0) {
      GpuLog('W', "start device: TermAckDrop 0x%08lx has an empty slot mask: the slot is picked automatically (the first %lu of its "
             "kind in this device start; bits [15:12] pick more than one)", Val, (ULONG)(((Val >> 12) & 0xFu) != 0 ? ((Val >> 12) & 0xFu) : 1u));
    }
    GpuLog('W', "start device: ack drop injection 0x%08lx (Parameters\\TermAckDrop; test only: mask 0x%02lx, request #%lu of its "
           "kind on that slot (0 = every one), kinds 0x%lx, automatic slots %lu; the ack is treated as not arrived, the kill path "
           "times out into reason 2 and the pre-reset skips only the slots on the mask; nothing is dropped in the first %u ms after "
           "this device start (the previous instance's contexts are torn down then); delete the value and restart the GPU device to "
           "recover)",
           (ULONG)Dev->TermAckDrop, (ULONG)(Dev->TermAckDrop & 0xFFu), (ULONG)((Dev->TermAckDrop >> 8) & 0xFu),
           (ULONG)((Dev->TermAckDrop >> 16) & 0x7u),
           (ULONG)(((Dev->TermAckDrop >> 12) & 0xFu) != 0 ? ((Dev->TermAckDrop >> 12) & 0xFu) : 1u),
           RKG_TERMACK_ARM_DELAY_MS);
  }
}

// 残留状态恢复补 CRU 硬复位的开关 StartLeftoverHardReset：先持久状态键、再参数键（GpuRegQueryULongSwitch，同 HwSch 与
// LiveLog）。没有或读不出按 1（缺省），写 0 关掉、回到软复位超时即 BROKEN；非 0 归一为 1。
// 开着时写一行 'I'，关着时不记。GpuReadStartParams 调，StartDevice 读一次。PASSIVE。
_Use_decl_annotations_
VOID
GpuReadStartLeftoverSwitch (PGPU_DEVICE Dev)
{
  ULONG Val = 1;

  if (!NT_SUCCESS(GpuRegQueryULongSwitch(L"StartLeftoverHardReset", &Val))) {
    Val = 1;
  }
  Dev->StartLeftoverHardReset = (Val != 0) ? 1u : 0u;
  if (Dev->StartLeftoverHardReset != 0) {
    GpuLog('I', "start device: leftover hard reset 1 (StartLeftoverHardReset; leftover GPU state that a soft reset does "
           "not clear gets one CRU hard reset, then a power-domain cycle; 0 = BROKEN, reboot required)");
  }
}

// 半虚拟化开关 Parameters\GpuPv：只读参数键，没有这个值、类型不对或键打不开按缺省开（RKG_PV_ON）处理，
// 写 0 关闭，非 0 归一为 1。每次 StartDevice 读一次并写一行启动日志。PASSIVE。
_Use_decl_annotations_
VOID
GpuReadGpuPvSwitch (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  HANDLE      Key = NULL;
  ULONG       PvVal = 0;
  NTSTATUS    PvSt = STATUS_OBJECT_NAME_NOT_FOUND;

  if (Eng == NULL) {
    return;
  }
  if (NT_SUCCESS(GpuRegOpenParameters(KEY_READ, &Key)) && Key != NULL) {
    PvSt = GpuRegQueryULong(Key, RKG_PV_REG_NAME, &PvVal);
    ZwClose(Key);
  }
  Eng->GpuPv = RkgPvParseSwitch(NT_SUCCESS(PvSt) ? 1u : 0u, PvVal);
  GpuLog('I', "start device: gpu-pv %lu (GpuPv; 1 = report MemoryManagementCaps.ParavirtualizationSupported and log the "
         "virtual machine process / query / submit flags, 0 = report and log nothing extra)", Eng->GpuPv);
}

// 残留状态恢复的软复位之后：按 RkgStartLeftCheck 核对 MCU_STATUS 与 GPU_STATUS（startleft.h）。
//   0. 开关 StartLeftoverHardReset 写成 0 时：软复位超时不自动硬复位、不断电源域（旧缺省）。软复位成功且 CLEAN 时
//      写一行 'I'、记 LeftoverRecovered，回成功；否则写一行 'E'、进 BROKEN（不再访问寄存器、不下电），回
//      STATUS_DEVICE_HARDWARE_ERROR。下面两条都不做。
//   开关为 1（缺省）时：
//   1. 软复位超时或结论不是 CLEAN：写一行 'E'，照 TDR 的 HardRetry（reset.c）补一次 CRU 硬复位，一次为限——复位线脉冲
//      （GpuCruPulse，HwState 留在 ON）→ MCU 不是 DISABLED 就停 MCU → 软复位（轮询）→ 再核对。仍不过写一行 'E'、进 BROKEN
//      （GpuEnterBroken：不再访问寄存器、不下电），回 STATUS_DEVICE_HARDWARE_ERROR。
//   2. CLEAN（直接或在硬复位之后）：写一行 'I'，再把电源域断一次再上电（hw.c GpuHardResetPowerCycle：总线空闲握手为闸门、
//      下电、P1～P4 上电、软复位、L2 上电）。上一个上下文没有断电，GPU 核软复位之后总线接口与互连一侧的状态仍是它留下的；
//      正常的启动每次都从断电状态上电，开发板实测"CLEAN 之后固件照样起不来"的几次都没有经过这一步。
//      闸门不过或循环失败 → BROKEN，不启动固件：此时启动，MCU 的第一笔取指会把刚停下的 GPU 再卡死，下一次启动连软复位都
//      过不去。非驱动侧电源路径没有这一段，照旧继续。
// 通过时记 LeftoverRecovered，返回成功，调用者照常 L2 上电与后续启动。调用者持 CtlLock、HwState ON。PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuLeftoverCheckLocked (PGPU_DEVICE Dev, NTSTATUS ResetSt)
{
  ULONG    Mcu = GpuRd(Dev, MCU_STATUS);
  ULONG    Gs = GpuRd(Dev, GPU_STATUS);
  ULONG    V = RkgStartLeftCheck(Mcu, Gs);
  NTSTATUS St = ResetSt;
  ULONG    Last = 0;
  ULONG    ByIrq = 0;

  if (Dev->StartLeftoverHardReset == 0) {
    if (NT_SUCCESS(St) && V == RKG_START_LEFT_CLEAN) {
      Dev->LeftoverRecovered = TRUE;
      GpuLog('I', "start device: leftover GPU state cleared: %s after the soft reset (MCU_STATUS %u, GPU_STATUS %08x); "
             "continuing with the L2 power-on and the firmware", RkgStartLeftName(V), Mcu, Gs);
      return STATUS_SUCCESS;
    }
    GpuLog('E', "start device: leftover GPU state not cleared: %s, soft reset %s (MCU_STATUS %u, GPU_STATUS %08x): no hard "
           "reset and no power-off, reboot required (StartLeftoverHardReset 0: the hard reset at start "
           "is switched off)", RkgStartLeftName(V), NT_SUCCESS(St) ? "done" : "timed out", Mcu, Gs);
    GpuEnterBroken(Dev, "leftover GPU state from the previous adapter context not cleared at start");
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  if (!NT_SUCCESS(St) || V != RKG_START_LEFT_CLEAN) {
    GpuLog('E', "start device: leftover GPU state not cleared: %s, soft reset %s (MCU_STATUS %u, GPU_STATUS %08x): pulsing a "
           "CRU SRST_GPU hard reset and retrying once", RkgStartLeftName(V), NT_SUCCESS(St) ? "done" : "timed out", Mcu, Gs);
    GpuLogPersist();                                 // 风险点：复位线
    Dev->LeftoverHardReset = TRUE;
    St = GpuCruPulse(Dev, "ON for the leftover retry");
    if (NT_SUCCESS(St)) {
      Mcu = GpuRd(Dev, MCU_STATUS);
      if (Mcu != MCU_STATUS_DISABLED) {
        (VOID)GpuMcuHaltAndDisable(Dev, GPU_TIMEOUT_MCU_DISABLE_MS, &Last);   // 超时行与现场由它写出
      }
      St = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
      if (!NT_SUCCESS(St)) {
        GpuDumpState(Dev, "start device: soft reset after the CRU hard reset");
      }
      Mcu = GpuRd(Dev, MCU_STATUS);
      Gs = GpuRd(Dev, GPU_STATUS);
      V = RkgStartLeftCheck(Mcu, Gs);
    }
    if (!NT_SUCCESS(St) || V != RKG_START_LEFT_CLEAN) {
      GpuLog('E', "start device: leftover GPU state not cleared after one CRU hard reset: %s, soft reset %s (MCU_STATUS %u, "
             "GPU_STATUS %08x): reboot required", RkgStartLeftName(V), NT_SUCCESS(St) ? "done" : "timed out or not run", Mcu,
             Gs);
      GpuEnterBroken(Dev, "leftover GPU state from the previous adapter context not cleared at start, not even by one CRU "
                     "hard reset");
      return STATUS_DEVICE_HARDWARE_ERROR;
    }
  }
  GpuLog('I', "start device: leftover GPU state cleared: %s after the %s (MCU_STATUS %u, GPU_STATUS %08x); continuing with "
         "the power-domain cycle, the L2 power-on and the firmware", RkgStartLeftName(V),
         Dev->LeftoverHardReset ? "CRU hard reset and the soft reset" : "soft reset", Mcu, Gs);
  St = GpuHardResetPowerCycle(Dev, "start device");
  if (St == STATUS_NOT_SUPPORTED) {
    St = STATUS_SUCCESS;                             // 非驱动侧电源路径：没有这一段（'W' 行已写）
  } else if (!NT_SUCCESS(St)) {
    GpuEnterBroken(Dev, "leftover GPU state: the power-domain cycle at start did not complete (see the line above); the "
                   "firmware is not started");
    return STATUS_DEVICE_HARDWARE_ERROR;
  } else {
    Dev->LeftoverCycled = TRUE;
  }
  Dev->LeftoverRecovered = TRUE;
  return STATUS_SUCCESS;
}

// GPU 上电到 L2 可用：HwState OFF 时驱动侧上电（Flags 0，PMU/CRU 序列）→ ON；HwState ON 时软复位（轮询）→ L2 上电。
// 已在更后面的状态就跳过。cold bringup 与 D0 温重启共用。FailAt = StartFailAt 注入点（StartDevice 传 Dev->StartFailAt，其余传 0）：
// 注入点 1～3 在这里，选中的点把 Step/StepNo 设成"下一步失败"时的值（该步真实失败的状态码）。*WStep 是温重启的失败步骤码
// （RKG_PS_WSTEP_*）。
// CheckLeftover 只在 StartDevice（新的适配器上下文）为 TRUE：HwState OFF、真要上电时先读一次 PMU_BISR_STATUS4，电源域已开着
// 就在上电之后做残留状态恢复（GpuLeftoverStopLocked → 软复位 → GpuLeftoverCheckLocked：核对不过即 BROKEN；开关
// StartLeftoverHardReset 为 1 时核对不过补一次 CRU 硬复位，通过后电源域断一次再上电）。D0 的温重启与冷 bringup 传 FALSE：
// 它们在同一个上下文里，之前的 D3 已由本上下文停过 MCU；温断电只在下电成功之后才记 OFF_KEPT，但没有驱动侧电源路径时
// 下电一步不动电源域，电源域仍开着属正常，不能当成残留状态。调用者持 CtlLock。PASSIVE。
static NTSTATUS
GpuHwUpLocked (PGPU_DEVICE Dev, ULONG FailAt, BOOLEAN CheckLeftover, PCSTR *Step, PULONG StepNo, PULONG WStep)
{
  RK3588GPU_POWER_IN  PIn;
  RK3588GPU_POWER_OUT POut;
  RK3588GPU_RESET_IN  RIn;
  RK3588GPU_RESET_OUT ROut;
  RK3588GPU_L2_IN     LIn;
  RK3588GPU_L2_OUT    LOut;
  NTSTATUS            St = STATUS_SUCCESS;
  ULONG               Pmu290 = 0;

  Dev->LeftoverOn = FALSE;
  Dev->LeftoverRecovered = FALSE;
  Dev->LeftoverHardReset = FALSE;
  Dev->LeftoverCycled = FALSE;
  // 逐步落盘只在"上一次启动没走完上电链"时开（理由与判据见 log.c 的 GpuLogPersistStep）：D0 温重启与冷 bringup 都在同一个
  // 上下文里，先按关；StartDevice 读到残留状态时下面再打开。
  GpuLogSetStepPersist(FALSE);
  *WStep = RKG_PS_WSTEP_POWER_ON;
  if (GpuStartFailHit(Dev, FailAt, GPU_SFA_BEFORE_POWER_ON)) {   // 注入点 1：= GpuOpPowerOn 失败并自行退回后的状态
    *Step = "power on";
    St = STATUS_IO_TIMEOUT;                          // GpuPowerSeqOn P3/P4 超时（hw.c）
    *StepNo = RK3588GPU_STEP_PRECHECK;
  }
  if (NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_OFF) {
    *Step = "power on";
    if (CheckLeftover && Dev->Pmu != NULL) {         // PMU 在常开域，StartDevice 已映射；没映射时 GpuOpPowerOn 自会失败
      Pmu290 = GpuPmuRd(Dev, PMU_BISR_STATUS4);
      Dev->LeftoverOn = (BOOLEAN)((Pmu290 & PMU_GPU_REPAIR_BIT) != 0);
      // 残留状态 = 上一次启动把电源域留在开着的状态，它的上电链没走完。这一遍的落盘是同步写穿，
      // 卡住时最后几步都在文件里；正常的开机只叫醒落盘线程。
      GpuLogSetStepPersist(Dev->LeftoverOn);
    }
    RtlZeroMemory(&PIn, sizeof(PIn));
    RtlZeroMemory(&POut, sizeof(POut));
    GpuOpPowerOn(Dev, &PIn, &POut);
    St = POut.Result.Status;
    *StepNo = POut.Result.Step;
  }
  if (NT_SUCCESS(St)) {
    *WStep = RKG_PS_WSTEP_RESET;
  }
  if (NT_SUCCESS(St) && Dev->LeftoverOn && Dev->HwState == RK3588GPU_HW_ON) {
    GpuLeftoverStopLocked(Dev, Pmu290);
  }
  if (NT_SUCCESS(St) && GpuStartFailHit(Dev, FailAt, GPU_SFA_AFTER_POWER_ON)) {   // 注入点 2
    *Step = "reset soft";
    St = STATUS_IO_TIMEOUT;                          // GpuOpReset 超时（hw.c）
    *StepNo = RK3588GPU_STEP_RESET;
  }
  if (NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_ON) {
    *Step = "reset soft";
    RtlZeroMemory(&RIn, sizeof(RIn));
    RtlZeroMemory(&ROut, sizeof(ROut));
    RIn.Type = RK3588GPU_RESET_SOFT;
    RIn.Flags = RK3588GPU_F_POLL;
    GpuOpReset(Dev, &RIn, &ROut);
    St = ROut.Result.Status;
    *StepNo = ROut.Result.Step;
    if (Dev->LeftoverOn) {
      // 恢复路径：软复位超时也不走现有的撤销与下电，核对不过一律进 BROKEN；失败步沿用 reset soft 的步码
      St = GpuLeftoverCheckLocked(Dev, St);
      if (!NT_SUCCESS(St)) {
        *StepNo = RK3588GPU_STEP_RESET;
      }
    }
    if (NT_SUCCESS(St)) {
      *WStep = RKG_PS_WSTEP_L2_ON;
    }
    if (NT_SUCCESS(St) && GpuStartFailHit(Dev, FailAt, GPU_SFA_AFTER_SOFT_RESET)) {   // 注入点 3
      *Step = "l2 on";
      St = STATUS_IO_TIMEOUT;                        // GpuOpL2Power 超时（hw.c）
      *StepNo = RK3588GPU_STEP_L2;
    }
    if (NT_SUCCESS(St)) {
      *Step = "l2 on";
      RtlZeroMemory(&LIn, sizeof(LIn));
      RtlZeroMemory(&LOut, sizeof(LOut));
      LIn.On = 1;
      GpuOpL2Power(Dev, &LIn, &LOut);
      St = LOut.Result.Status;
      *StepNo = LOut.Result.Step;
    }
  }
  return St;
}

// 冷 bringup：GpuHwUpLocked → 固件装载 → MCU 启动与全局初始化（F_POLL）→ 引擎启动；每步只在它的起点状态做，已在更后面的
// 状态就跳过。任一步失败返回该步状态（StartDevice 据此失败）。FromFile = TRUE（StartDevice）从 Dev->FwPath 读固件文件；
// FALSE（D0、电源循环测试）从主机侧镜像副本重装（GpuFwLoadFromImageCopy，不做文件 I/O；没有副本即失败，不退回读文件）。
// FailAt：注入点 1～3 在 GpuHwUpLocked，4～7 在这里。FromFile 同时决定 GpuHwUpLocked 是否判残留状态：只有 StartDevice
// 处在新的适配器上下文里。调用者持 CtlLock。PASSIVE。
static NTSTATUS
GpuBringupLocked (PGPU_DEVICE Dev, PCSTR Why, BOOLEAN FromFile, ULONG FailAt)
{
  RK3588GPU_FW_START_IN   SIn;
  RK3588GPU_FW_START_OUT  SOut;
  RK3588GPU_FW_LOAD_OUT  *FwOut;
  PCSTR                   Step = "none";
  LONG                    St;
  ULONG                   StepNo = RK3588GPU_STEP_DONE;
  ULONG                   WStep = RKG_PS_WSTEP_POWER_ON;
  ULONG64                 T0 = GpuNowUs();

  GpuLog('I', "bringup (%s): HwState %s, engine %ld", Why, GpuStateName(Dev->HwState), RkgEng(Dev)->State);
  GpuLogPersist();
  if (Dev->HwState == RK3588GPU_HW_BROKEN) {
    GpuLog('E', "bringup (%s): HwState BROKEN: reboot required", Why);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  St = GpuHwUpLocked(Dev, FailAt, FromFile, &Step, &StepNo, &WStep);
  if (NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_ON && GpuStartFailHit(Dev, FailAt, GPU_SFA_AFTER_L2_ON)) {   // 注入点 4
    Step = "fw load";
    St = STATUS_INVALID_IMAGE_FORMAT;                // GpuOpFwLoad 解析失败（fw.c）
    StepNo = RK3588GPU_STEP_FW_PARSE;
  }
  if (NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_ON) {
    Step = "fw load";
    FwOut = (RK3588GPU_FW_LOAD_OUT *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*FwOut), GPU_POOL_TAG);
    if (FwOut == NULL) {
      St = STATUS_INSUFFICIENT_RESOURCES;
      StepNo = RK3588GPU_STEP_FW_ALLOC;
    } else {
      if (FromFile) {
        GpuFwLoadFromFile(Dev, &Dev->FwPath, FwOut);
      } else {
        GpuFwLoadFromImageCopy(Dev, FwOut);
      }
      St = FwOut->Result.Status;
      StepNo = FwOut->Result.Step;
      if (NT_SUCCESS(St)) {
        GpuLog('I', "bringup (%s): firmware %u.%u hash %08x, %u sections, git_sha '%s'", Why, FwOut->VersionMajor,
               FwOut->VersionMinor, FwOut->VersionHash, FwOut->SectionCount, FwOut->BuildInfo);
      }
      ExFreePoolWithTag(FwOut, GPU_POOL_TAG);
    }
  }
  if (NT_SUCCESS(St) && GpuStartFailHit(Dev, FailAt, GPU_SFA_AFTER_FW_LOAD)) {   // 注入点 5
    Step = "fw start";
    St = STATUS_IO_TIMEOUT;                          // GpuOpFwStart：MCU 没在时限内启动（fw.c）
    StepNo = RK3588GPU_STEP_MCU_BOOT;
  }
  if (NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_FW_LOADED) {
    Step = "fw start";
    RtlZeroMemory(&SIn, sizeof(SIn));
    RtlZeroMemory(&SOut, sizeof(SOut));
    SIn.Flags = RK3588GPU_F_POLL;
    GpuOpFwStart(Dev, &SIn, &SOut);
    St = SOut.Result.Status;
    StepNo = SOut.Result.Step;
  }
  if (NT_SUCCESS(St) && GpuStartFailHit(Dev, FailAt, GPU_SFA_AFTER_FW_START)) {   // 注入点 6
    Step = "engine start";
    St = STATUS_DEVICE_HARDWARE_ERROR;               // RkgEngineStartLocked：AS_PRESENT / CSG 接口越界（engine.c）
    StepNo = RK3588GPU_STEP_STATE;
  }
  if (NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_FW_RUNNING && RkgEng(Dev)->State == RKGPU_ENGINE_OFF) {
    Step = "engine start";
    St = RkgEngineStart(Dev);
    StepNo = NT_SUCCESS(St) ? RK3588GPU_STEP_DONE : RK3588GPU_STEP_STATE;
  }
  if (NT_SUCCESS(St) && GpuStartFailHit(Dev, FailAt, GPU_SFA_AFTER_ENGINE_START)) {   // 注入点 7
    St = STATUS_DEVICE_HARDWARE_ERROR;               // = 下面"每步都成功却没到终点"的核对失败（Step/StepNo 同它，不改）
  }
  if (NT_SUCCESS(St) && (Dev->HwState != RK3588GPU_HW_FW_RUNNING || RkgEng(Dev)->State != RKGPU_ENGINE_READY)) {
    St = STATUS_DEVICE_HARDWARE_ERROR;               // 每步都成功却没到终点：不应发生，按失败处理
  }
  // 残留状态恢复核对为 CLEAN 之后仍失败：恢复所做的几步（软复位、补过的 CRU 硬复位、电源域循环）不足以清除上一个上下文
  // 留下的状态，只能整机重启；失败行末尾写明做过哪几步
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "bringup (%s): %s: last step '%s' status 0x%08x step %u, HwState %s, engine %ld (%llu ms)%s%s%s%s",
         Why, NT_SUCCESS(St) ? "OK" : "FAILED", Step, St, StepNo, GpuStateName(Dev->HwState), RkgEng(Dev)->State,
         (GpuNowUs() - T0) / 1000,
         (!NT_SUCCESS(St) && Dev->LeftoverRecovered) ? "; this start recovered leftover GPU state (soft reset done" : "",
         (!NT_SUCCESS(St) && Dev->LeftoverRecovered && Dev->LeftoverHardReset) ? ", after one CRU hard reset" : "",
         (!NT_SUCCESS(St) && Dev->LeftoverRecovered && Dev->LeftoverCycled) ? ", power domain cycled" : "",
         (!NT_SUCCESS(St) && Dev->LeftoverRecovered) ? ") first" : "");
  GpuLogPersist();
  return St;
}

// ---- 设备启停层：拆除与断电 ------------------------------------------------------------------------------------------

// 冷拆除：引擎强停（组全部终止；OFF 时不动）→ HwState 不在 OFF 或电源仍由驱动/ACPI 打开着时 GpuQuiesce（BROKEN 时它什么
// 都不碰）。D3 温断电保留的段、页表与池（HwState OFF_KEPT）同样经这里收回。主机侧镜像副本不受影响，只在 GpuReleaseHwLocked
// 释放。ColdLost = 1 表示这次拆除之后设备仍要用（电源循环测试、温路径失败的回退），旧组全部置冷丢失标志；D3、关机、停设备
// 与移除设备传 0。调用者持 CtlLock。
static VOID
GpuTeardownLocked (PGPU_DEVICE Dev, PCSTR Why, BOOLEAN ColdLost)
{
  ULONG Step;

  RkgEngineForceStop(Dev, Why, ColdLost);
  if (Dev->HwState != RK3588GPU_HW_OFF || Dev->PowerPath == GPU_PWR_DRIVER || Dev->PowerPath == GPU_PWR_ACPI) {
    (VOID)GpuQuiesce(Dev, Why,
                     (Dev->PowerPath == GPU_PWR_DRIVER || Dev->PowerPath == GPU_PWR_ACPI) ? Dev->PowerPath : GPU_PWR_NONE,
                     NULL, &Step);
  }
}

// 温断电失败的步骤名，写日志用英文（与 GpuBringupLocked 的 last step '...' 同一种写法）。码取自 RK3588GPU_STEP_*。
static PCSTR
GpuPowerSuspendStepName (ULONG Step)
{
  switch (Step) {
  case RK3588GPU_STEP_STATE:     return "engine suspend";
  case RK3588GPU_STEP_MCU_HALT:  return "MCU halt";
  case RK3588GPU_STEP_AS_ENABLE: return "AS0 disable";
  case RK3588GPU_STEP_L2:        return "L2 power off";
  case RK3588GPU_STEP_PRECHECK:  return "GPU power off";
  case RK3588GPU_STEP_ACPI:      return "GPU power off (ACPI)";
  case RK3588GPU_STEP_DONE:      return "none";
  default:                       return "unknown";
  }
}

// D3 温断电，顺序同 panthor_device_suspend（调度 → 固件 → MMU → GPU → 电源）[参考: ref/linux/panthor/panthor_device.c:598-602]：
// 引擎挂起（组 + 用户 AS 槽，RkgEngineSuspend）→ GpuFwPreReset（GLB_HALT 停 MCU）→
// GpuMmuSuspend（AS0 置 UNMAPPED、再清缓存）→ GpuGpuSuspend(Fast)（L2 下电、屏蔽清零、关 HwOn）→ 整卡断电。固件段、AS0 页表、内存池、组对象与镜像副本全部保留，
// HwState 记 OFF_KEPT。任一步失败回错误码与失败步骤，调用者随即退回冷拆除。HwState 已是 OFF_KEPT 时不动寄存器，回成功。
// 调用者持 CtlLock、PASSIVE。
static NTSTATUS
GpuPowerSuspendLocked (PGPU_DEVICE Dev, PCSTR Why, PULONG StepOut)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  NTSTATUS    St;
  ULONG       Step = RK3588GPU_STEP_DONE;
  ULONG       Mcu = 0;
  ULONG64     Tmp[4];
  ULONG       i;

  *StepOut = RK3588GPU_STEP_DONE;
  for (i = 0; i < 4; i++) {
    Tmp[i] = RK3588GPU_ACPI_NOT_CALLED;
  }
  if (Dev->HwState == RK3588GPU_HW_OFF_KEPT) {
    GpuLog('I', "%s: already off with the memory kept (HwState OFF_KEPT): nothing to do", Why);
    return STATUS_SUCCESS;
  }
  if (Dev->HwState != RK3588GPU_HW_FW_RUNNING || !Dev->HwOn) {
    // 温路径要 GLB_HALT 停 MCU，MCU 没跑就没有这一步可做；由调用者退回冷路径
    GpuLog('E', "%s: warm suspend needs HwState FW_RUNNING and HwOn; now HwState %s, HwOn %u", Why,
           GpuStateName(Dev->HwState), Dev->HwOn);
    *StepOut = RK3588GPU_STEP_STATE;
    return STATUS_INVALID_DEVICE_STATE;
  }

  GpuLog('I', "%s: warm suspend: HwState %s, power path %u", Why, GpuStateName(Dev->HwState), Dev->PowerPath);
  St = RkgEngineSuspend(Dev);                        // 组挂起保留、用户 AS 槽解绑；调度线程不退出
  if (!NT_SUCCESS(St)) {
    *StepOut = RK3588GPU_STEP_STATE;
    return St;
  }
  GpuLog('I', "%s: step 1/4 engine suspended: %ld group(s) kept, %ld AS slot(s) unbound, HwState %s", Why,
         Eng->PsSuspendedGroups, Eng->PsUnboundVms, GpuStateName(Dev->HwState));

  St = GpuFwPreReset(Dev, FALSE, &Mcu);              // GLB_HALT → DISABLE；段与页表不动
  if (!NT_SUCCESS(St)) {
    *StepOut = RK3588GPU_STEP_MCU_HALT;
    return St;
  }
  St = GpuMmuSuspend(Dev);                           // AS0 置 UNMAPPED、再清缓存、MMU 屏蔽 0
  if (!NT_SUCCESS(St)) {
    *StepOut = RK3588GPU_STEP_AS_ENABLE;
    return St;
  }
  GpuLog('I', "%s: step 2/4 MCU halted (MCU_STATUS %u), AS0 off, caches flushed: HwState %s", Why, Mcu,
         GpuStateName(Dev->HwState));

  St = GpuGpuSuspend(Dev, TRUE);                     // L2 下电、三组屏蔽清零、关 HwOn
  if (!NT_SUCCESS(St)) {
    *StepOut = RK3588GPU_STEP_L2;
    return St;
  }
  GpuLog('I', "%s: step 3/4 L2 off, interrupts masked: HwState %s", Why, GpuStateName(Dev->HwState));

  // 整卡断电：与冷路径同一个下电序列，按 PowerPath 反向走（驱动侧 PMU/CRU 或 ACPI 的 PWOF+CLKD）
  St = GpuPowerDown(Dev, (Dev->PowerPath == GPU_PWR_DRIVER || Dev->PowerPath == GPU_PWR_ACPI) ? Dev->PowerPath : GPU_PWR_NONE,
                    Tmp, &Step);
  if (!NT_SUCCESS(St)) {
    *StepOut = Step;
    return St;
  }
  Dev->HwState = RK3588GPU_HW_OFF_KEPT;
  GpuLog('I', "%s: step 4/4 GPU power off, HwState OFF_KEPT (power off, memory kept: firmware sections, AS0 page tables, "
         "pool and the image copy), PMU 290=%08x", Why, GpuPmuRd(Dev, PMU_BISR_STATUS4));
  return STATUS_SUCCESS;
}

// D0 温重启（与 GpuPowerSuspendLocked 配对；对应 panthor_fw_post_reset 的慢复位 [参考: ref/linux/panthor/panthor_fw.c:1255-1281]）：
// HwState OFF_KEPT →
// GpuHwUpLocked（上电、软复位、L2 上电）→ HwState FW_LOADED、AS0 视为未启用 → GpuFwReloadAndStart（原页表启用 AS0、重拷
// 全部段、启动 MCU 与全局初始化）→ RkgEngineResume（挂起的组按 RESUME 绑回）。失败时回失败步骤（RKG_PS_WSTEP_*）与状态码，
// 调用者先收回保留的内存再走冷 bringup；本函数不释放内存。调用者持 CtlLock、PASSIVE。
static NTSTATUS
GpuWarmResumeLocked (PGPU_DEVICE Dev, PCSTR Why, PULONG StepOut)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  NTSTATUS    St;
  PCSTR       Step = "none";
  ULONG       StepNo = RK3588GPU_STEP_DONE;

  *StepOut = RKG_PS_WSTEP_POWER_ON;
  GpuLog('I', "%s: warm resume: HwState %s, engine %ld, %ld group(s) kept, %ld VM(s) unbound", Why, GpuStateName(Dev->HwState),
         Eng->State, Eng->PsSuspendedGroups, Eng->PsUnboundVms);
  if (Dev->HwState != RK3588GPU_HW_OFF_KEPT || !Dev->Fw.Loaded || Dev->Fw.Image == NULL) {
    GpuLog('E', "%s: warm resume needs HwState OFF_KEPT with the kept firmware sections; now HwState %s, loaded %u, image %p",
           Why, GpuStateName(Dev->HwState), Dev->Fw.Loaded, Dev->Fw.Image);
    *StepOut = RKG_PS_WSTEP_FW;
    return STATUS_INVALID_DEVICE_STATE;
  }
  GpuLogPersistIfOpen();                             // D0 期间不新开日志文件
  Dev->HwState = RK3588GPU_HW_OFF;                   // GpuOpPowerOn 的状态闸门；内存没动，仍是断电前的内容
  St = GpuHwUpLocked(Dev, 0, FALSE, &Step, &StepNo, StepOut);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "%s: warm resume: %s failed 0x%08x step %u, HwState %s", Why, Step, St, StepNo, GpuStateName(Dev->HwState));
    return St;
  }
  *StepOut = RKG_PS_WSTEP_FW;
  Dev->Mmu.As0Enabled = FALSE;                       // 软复位清掉了 AS0 的 TRANSTAB/TRANSCFG
  Dev->HwState = RK3588GPU_HW_FW_LOADED;             // 段与页表还是断电前那一份；Fw.Loaded 仍为 TRUE
  St = GpuFwReloadAndStart(Dev, GPU_TIMEOUT_MCU_BOOT_MS);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "%s: warm resume: firmware reload and start failed 0x%08x, MCU_STATUS %u, HwState %s", Why, St, Dev->McuStatus,
           GpuStateName(Dev->HwState));
    return St;
  }
  GpuLog('I', "%s: warm resume: GPU up, firmware sections reloaded, MCU running (HwState %s)", Why, GpuStateName(Dev->HwState));
  *StepOut = RKG_PS_WSTEP_ENGINE;
  St = RkgEngineResume(Dev);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  *StepOut = RKG_PS_WSTEP_DONE;
  return STATUS_SUCCESS;
}

// ---- 设备启停层：D3 与 D0 的编排（SetPowerState 与电源循环测试共用这一份） ---------------------------------------------

typedef struct _GPU_PWR_RESULT {
  NTSTATUS Status;          // 最终结果：D3 = 已断电（OFF 或 OFF_KEPT）；D0 = 引擎 READY
  ULONG    Route;           // RKG_PS_POWER_*（D3）或 RKG_PS_RESUME_*（D0）
  BOOLEAN  Warm;            // 温路径走通（D3：内存保留；D0：组按 RESUME 绑回）
  NTSTATUS WarmStatus;      // 温路径的状态码（没走温路径时为 STATUS_SUCCESS）
  ULONG    WarmStep;        // D3：RK3588GPU_STEP_*；D0：RKG_PS_WSTEP_*
} GPU_PWR_RESULT;

// D3 编排：停选档线程取样（DvfsPauseEvent）→ 收回未结束的 TDR（RkgTdrAbandon，Tdr.Active 为 1 才动作）→ 视频单元下电 →
// 温冷选路（RkgPsPowerRoute）→ 温断电，失败时退回冷拆除；冷路径直接冷拆除。WarmPower 由调用者给：SetPowerState 传
// 注册表开关，电源循环测试按 Mode 传 1 或 0。ColdLost 见 GpuTeardownLocked。调用者持 CtlLock、PASSIVE。
static VOID
GpuAdapterPowerDownLocked (PGPU_DEVICE Dev, PCSTR Why, ULONG ActionType, ULONG WarmPower, BOOLEAN ColdLost,
                           GPU_PWR_RESULT *R)
{
  RtlZeroMemory(R, sizeof(*R));
  R->WarmStep = RK3588GPU_STEP_DONE;
  GpuDvfsPause(Dev);
  RkgTdrAbandon(Dev, Why);
  RkgVidLifeDown(Dev);                               // 视频单元先下电：GPU 拆除会解映射并释放资源
  RkgVidRtpmResync(Dev);                             // 运行时电源的状态随下电链清零（各组件回 F0）
  R->Route = RkgPsPowerRoute(ActionType, (ULONG)RkgEng(Dev)->State, Dev->HwState, WarmPower);
  if (R->Route == RKG_PS_POWER_WARM) {
    GpuLog('I', "%s: D3: warm path (WarmPower %lu), HwState %s, power path %u", Why, WarmPower, GpuStateName(Dev->HwState),
           Dev->PowerPath);
    R->WarmStatus = GpuPowerSuspendLocked(Dev, Why, &R->WarmStep);
    R->Warm = (BOOLEAN)NT_SUCCESS(R->WarmStatus);
    if (!R->Warm) {
      // 任一步失败：退回冷拆除，由它终止组并收回段、页表与内存池（温路径没有释放过这些）
      GpuLog('E', "%s: warm suspend FAILED: last step '%s' status 0x%08x step %u: falling back to the cold teardown, which "
             "frees the kept memory", Why, GpuPowerSuspendStepName(R->WarmStep), R->WarmStatus, R->WarmStep);
    }
  } else if (R->Route != RKG_PS_POWER_COLD_SWITCH) {
    GpuLog('I', "%s: D3: warm path not taken: %s (action %lu, engine %ld, HwState %s, WarmPower %lu)", Why,
           RkgPsPowerRouteName(R->Route), ActionType, RkgEng(Dev)->State, GpuStateName(Dev->HwState), WarmPower);
  }
  if (!R->Warm) {
    GpuLog('I', "%s: D3: cold teardown, HwState %s, power path %u", Why, GpuStateName(Dev->HwState), Dev->PowerPath);
    GpuTeardownLocked(Dev, Why, ColdLost);
  }
  if (Dev->HwState == RK3588GPU_HW_OFF || Dev->HwState == RK3588GPU_HW_OFF_KEPT) {
    R->Status = STATUS_SUCCESS;
  } else {
    // 冷拆除既没把 HwState 落到 OFF，也没断成电（BROKEN 或别的状态）：不能把"没断成电"报成成功
    R->Status = STATUS_DEVICE_HARDWARE_ERROR;
    GpuLog('W', "%s: D3: HwState %s (%lu) after the teardown, not OFF: reporting a hardware error", Why,
           GpuStateName(Dev->HwState), Dev->HwState);
  }
}

// D0 编排：温冷选路（RkgPsWarmResumeRoute）→ 温重启，失败时先收回保留的内存（冷拆除）再冷 bringup；保留着内存却走不了
// 温重启时同样先收回；其余直接冷 bringup（从镜像副本重装，不读文件）。成功后视频单元上电（失败只关视频）、记实际频率、
// 选档线程继续。显示恢复（RkgDispAdapterPowerUp）要在放 CtlLock 之后调，由调用者做。调用者持 CtlLock、PASSIVE。
static VOID
GpuAdapterPowerUpLocked (PGPU_DEVICE Dev, PCSTR Why, ULONG WarmPower, BOOLEAN ColdLost, GPU_PWR_RESULT *R)
{
  RKG_PS_WARM_RESUME Warm;

  RtlZeroMemory(R, sizeof(*R));
  R->WarmStep = RKG_PS_WSTEP_DONE;
  R->Route = RkgPsWarmResumeRoute(Dev->HwState, (ULONG)RkgEng(Dev)->State, WarmPower);
  if (R->Route == RKG_PS_RESUME_WARM) {
    R->WarmStatus = GpuWarmResumeLocked(Dev, Why, &R->WarmStep);
    R->Warm = (BOOLEAN)NT_SUCCESS(R->WarmStatus);
    if (R->Warm) {
      RkgPsWarmResumeOutcome((ULONG)RkgEng(Dev)->PsSuspendedGroups, (ULONG)RkgEng(Dev)->PsUnboundVms, R->WarmStep,
                             R->WarmStatus, &Warm);
      GpuLog('I', "%s: warm resume OK (%u group(s) kept, %u VM(s))", Why, Warm.GroupsKept, Warm.Vms);
      R->Status = STATUS_SUCCESS;
    } else {
      GpuLog('E', "%s: warm resume FAILED at %s status 0x%08x: reclaiming the kept memory before the cold bringup", Why,
             RkgPsWarmStepName(R->WarmStep), R->WarmStatus);
    }
  } else if (Dev->HwState == RK3588GPU_HW_OFF_KEPT) {
    GpuLog('W', "%s: warm resume not taken: %s; reclaiming the kept memory before the cold bringup", Why,
           RkgPsWarmResumeRouteName(R->Route));
  }
  if (!R->Warm) {
    if (R->Route == RKG_PS_RESUME_WARM || Dev->HwState == RK3588GPU_HW_OFF_KEPT) {
      GpuTeardownLocked(Dev, Why, ColdLost);       // 收回温路径保留或做了一半的段、页表与池；镜像副本保留
      GpuLog('I', "%s: kept memory released, HwState %s, image copy %u bytes kept for the cold bringup", Why,
             GpuStateName(Dev->HwState), Dev->Fw.ImageSize);
    }
    R->Status = GpuBringupLocked(Dev, Why, FALSE, 0);
  }
  if (NT_SUCCESS(R->Status)) {
    RkgVidSwitchesRead(Dev);                         // 每次回到 D0 都重读十一个开关（十个单元开关与 VideoSramRcb 行缓冲）；一个单元都不上电
    RkgVidRtpmResume(Dev);                           // 运行时电源重新允许排工作项、重同步并重新布置空闲计时器
    RkgVidRtpmOnDemandArm(Dev);                      // 按需上电的起点：各组件回 F1，第一个上下文或作业再把节点带回 F0
    RkgGpuRtpmResume(Dev);                           // 整个 GPU 的运行时电源同样从 F0 开始、重新允许排工作项
    GpuClockLogActual(Dev, Why);
    GpuDvfsResume(Dev);                              // 清零 D3 期间留下的负载累计，选档线程继续
  }
}

// ---- 设备启停层：整个 GPU 的运行时下电与上电（组件 0 的 F1 与 F0；docs/kmd/power/runtime-pm/design.md） ------------
// 为什么不走 D3 与 D0 的编排（GpuAdapterPowerDownLocked / GpuAdapterPowerUpLocked）：那两份另做视频单元下电与上电、TDR
//   收回与失败时的冷拆除。视频单元在各自的电源域里，与 PD_GPU 无关；整卡复位进行中时动作判定已经拒绝 F1，不需要收回；
//   显示与扫描光圈经 VOP2 与它自己的 IOMMU，不经 Mali。运行时路径只做"选档线程停止换档 → 温断电"与"温重启 → 选档线程
//   继续"。
// 为什么失败不冷拆除：运行时断电由空闲触发，用户没有做任何操作；冷拆除终止全部组，应用会收到设备移除。失败时先把 GPU
//   带回可用状态：第 1 步（引擎挂起）失败时硬件没动过；第 2～4 步失败时补做整卡断电、再走温重启；温重启失败时才收回
//   保留的内存并冷 bringup（旧组按冷丢失处理），与 D0 温重启失败时相同。panthor 同样在快复位失败时改慢复位再试一次。

// 每次切换都写一行（不设条数上限：每次切换另有温断电或温重启的十余行步骤日志，这一行不是日志量的来源；板上判据按它数
//   切换次数、核来源与次序）。Result 是 "ok" 或 "fail step <名> 0x<hex>"
static VOID
GpuRtpmLogSwitch (PGPU_DEVICE Dev, ULONG From, ULONG To, PCSTR Result, ULONG64 Us, PCSTR Source)
{
  GpuLog('I', "gpu rtpm: component 0 F%lu -> F%lu: %s in %llu us (%s), %ld group(s) kept", From, To, Result, Us, Source,
         RkgEng(Dev)->PsSuspendedGroups);
}

// 上电的公共一段（温重启与失败回退共用）：Cold 为假时先温重启，失败时收回保留的内存（GpuTeardownLocked，旧组置冷丢失）
//   再冷 bringup（经过启动恢复）；Cold 为真时直接走后一段。*Warm 回温重启是否成功，*WStep 与 *WarmSt 回温重启停在
//   哪一步与它的状态码（Cold 为真时为 RKG_PS_WSTEP_DONE 与 STATUS_SUCCESS）；返回值是最终结果。冷 bringup 也失败时
//   HwState 按现有规则落到 BROKEN 或停在失败的那一步，此后的动作判定按"HwState 不是 FW_RUNNING"拒绝 F1。
//   调用者持 CtlLock、PASSIVE
static NTSTATUS
GpuRtpmUpLocked (PGPU_DEVICE Dev, PCSTR Why, BOOLEAN Cold, PULONG WStep, NTSTATUS *WarmSt, PBOOLEAN Warm)
{
  NTSTATUS St;

  *Warm = FALSE;
  *WStep = RKG_PS_WSTEP_DONE;
  *WarmSt = STATUS_SUCCESS;
  if (!Cold) {
    St = GpuWarmResumeLocked(Dev, Why, WStep);
    *WarmSt = St;
    if (NT_SUCCESS(St)) {
      *Warm = TRUE;
      return St;
    }
    GpuLog('E', "%s: warm resume FAILED at %s status 0x%08x: reclaiming the kept memory before the cold bringup; the kept "
           "groups are lost", Why, RkgPsWarmStepName(*WStep), St);
  }
  GpuTeardownLocked(Dev, Why, TRUE);
  St = GpuBringupLocked(Dev, Why, FALSE, 0);
  GpuLog(NT_SUCCESS(St) ? 'W' : 'E', "%s: cold bringup after the runtime power path %s (status 0x%08x), HwState %s, "
         "engine %ld", Why, NT_SUCCESS(St) ? "OK" : "FAILED", St, GpuStateName(Dev->HwState), RkgEng(Dev)->State);
  return St;
}

_Use_decl_annotations_
NTSTATUS
GpuRtpmPowerOffLocked (PGPU_DEVICE Dev, PCSTR Source)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  ULONG64     Tmp[4];
  ULONG64     T0;
  ULONG64     Us;
  ULONG       Step = RK3588GPU_STEP_DONE;
  ULONG       Step2 = RK3588GPU_STEP_DONE;
  ULONG       WStep;
  ULONG       i;
  BOOLEAN     Warm;
  NTSTATUS    St;
  NTSTATUS    St2;
  NTSTATUS    WarmSt;
  CHAR        Res[64];

  if (Dev->HwState == RK3588GPU_HW_OFF_KEPT && InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
    R->Cur = RKG_GPU_RTPM_F1;                        // 已在 F1：不动硬件
    return STATUS_SUCCESS;
  }
  for (i = 0; i < 4; i++) {
    Tmp[i] = RK3588GPU_ACPI_NOT_CALLED;
  }
  T0 = GpuNowUs();
  InterlockedExchange(&Eng->RtpmOff, 1);
  GpuDvfsPause(Dev);                                 // 选档线程停止取样与换档（换档要取 CtlLock，此刻由本路径持有）
  St = GpuPowerSuspendLocked(Dev, "gpu rtpm F1", &Step);
  Us = GpuNowUs() - T0;
  R->LastDownUs = (uint32_t)Us;
  if (NT_SUCCESS(St)) {
    R->Cur = RKG_GPU_RTPM_F1;
    R->ToF1++;
    GpuRtpmLogSwitch(Dev, RKG_GPU_RTPM_F0, RKG_GPU_RTPM_F1, "ok", Us, Source);
    return STATUS_SUCCESS;
  }
  R->Fail++;
  (VOID)RtlStringCchPrintfA(Res, ARRAYSIZE(Res), "fail step %s 0x%08x", GpuPowerSuspendStepName(Step), (ULONG)St);
  if (Step == RK3588GPU_STEP_STATE) {
    // 第 1 步失败（或前提不成立）：RkgEngineSuspend 自己的回退已把引擎改回 READY，硬件没动过，组一个都没有终止
    InterlockedExchange(&Eng->RtpmOff, 0);
    GpuDvfsResume(Dev);
    R->Cur = RKG_GPU_RTPM_F0;
    GpuLog('W', "gpu rtpm: component 0 F0 -> F1 failed at step '%s' status 0x%08x (engine %ld, HwState %s): the hardware "
           "was not touched, the component stays in F0 and no group is terminated", GpuPowerSuspendStepName(Step), St,
           Eng->State, GpuStateName(Dev->HwState));
    GpuRtpmLogSwitch(Dev, RKG_GPU_RTPM_F0, RKG_GPU_RTPM_F0, Res, Us, Source);
    return St;
  }
  // 第 2～4 步失败：MCU 已停或状态不确定。先关 HwOn（ISR、DPC 与持 HwRundown 的入口此后不碰寄存器），再补做整卡断电：
  //   GpuPowerDown 按 PowerPath 走，已断电时 PowerPath 为 NONE、不写序列；驱动路径的 GpuPowerSeqOff 自己读 PMU 判"已断电"
  GpuLog('E', "gpu rtpm: component 0 F0 -> F1 failed at step '%s' status 0x%08x (HwState %s, HwOn %u): powering the GPU "
         "off and bringing it back with the warm resume; the component stays in F0", GpuPowerSuspendStepName(Step), St,
         GpuStateName(Dev->HwState), Dev->HwOn);
  if (Dev->HwOn) {
    GpuSetHwOn(Dev, FALSE);
  }
  St2 = GpuPowerDown(Dev, (Dev->PowerPath == GPU_PWR_DRIVER || Dev->PowerPath == GPU_PWR_ACPI) ? Dev->PowerPath : GPU_PWR_NONE,
                     Tmp, &Step2);
  if (NT_SUCCESS(St2)) {
    Dev->HwState = RK3588GPU_HW_OFF_KEPT;            // 保留的内存还在：温重启按它重拷固件段、按 RESUME 绑回挂起的组
  } else {
    GpuLog('E', "gpu rtpm: power off after the failed step failed 0x%08x (step %lu): going straight to the cold bringup",
           St2, Step2);
  }
  (VOID)GpuRtpmUpLocked(Dev, "gpu rtpm F1 rollback", !NT_SUCCESS(St2), &WStep, &WarmSt, &Warm);
  InterlockedExchange(&Eng->RtpmOff, 0);
  R->Cur = RKG_GPU_RTPM_F0;
  if (Dev->HwState == RK3588GPU_HW_FW_RUNNING) {
    GpuClockLogActual(Dev, "gpu rtpm F1 rollback");
    GpuDvfsResume(Dev);
  }
  GpuRtpmLogSwitch(Dev, RKG_GPU_RTPM_F0, RKG_GPU_RTPM_F0, Res, GpuNowUs() - T0, Source);
  return St;
}

_Use_decl_annotations_
NTSTATUS
GpuRtpmPowerOnLocked (PGPU_DEVICE Dev, PCSTR Source)
{
  PRKG_ENGINE   Eng = RkgEng(Dev);
  RKG_GPU_RTPM *R = &Dev->GpuRtpm;
  ULONG64       T0;
  ULONG64       Us;
  ULONG         WStep;
  BOOLEAN       Warm;
  NTSTATUS      St;
  NTSTATUS      WarmSt;
  CHAR          Res[64];

  if (Dev->HwState != RK3588GPU_HW_OFF_KEPT) {
    InterlockedExchange(&Eng->RtpmOff, 0);           // 已在 F0：不动硬件
    R->Cur = RKG_GPU_RTPM_F0;
    return STATUS_SUCCESS;
  }
  T0 = GpuNowUs();
  St = GpuRtpmUpLocked(Dev, "gpu rtpm F0", FALSE, &WStep, &WarmSt, &Warm);
  Us = GpuNowUs() - T0;
  InterlockedExchange(&Eng->RtpmOff, 0);
  R->Cur = RKG_GPU_RTPM_F0;                          // 冷 bringup 也失败时同样记 F0：此后按 HwState 拒绝 F1
  R->LastUpUs = (uint32_t)Us;
  if (R->MaxUpUs < (uint32_t)Us) {
    R->MaxUpUs = (uint32_t)Us;
  }
  if (Warm) {
    R->ToF0++;
    (VOID)RtlStringCchPrintfA(Res, ARRAYSIZE(Res), "ok");
  } else {
    R->Fail++;
    (VOID)RtlStringCchPrintfA(Res, ARRAYSIZE(Res), "fail step %s 0x%08x", RkgPsWarmStepName(WStep), (ULONG)WarmSt);
  }
  if (NT_SUCCESS(St)) {
    GpuClockLogActual(Dev, "gpu rtpm F0");
    GpuDvfsResume(Dev);                              // 清零断电期间留下的负载累计，选档线程继续
  }
  GpuRtpmLogSwitch(Dev, RKG_GPU_RTPM_F1, RKG_GPU_RTPM_F0, Res, Us, Source);
  return St;
}

// 电源循环测试入口的拒绝计数。同一原因只写第一次，之后只计数。
static volatile LONG GpuPcRefusals[RKG_PS_PC_REF_COUNT];
static volatile LONG GpuPcLockBusyRefusals;

// Escape 0x813 的执行体。调用者不持 CtlLock，本函数按 2 s 上限自己取（与 0x80E/0x80F 同法），持锁走与 SetPowerState 相同的
// D3 编排（Mode 0 温路径，Mode 1 冷路径）→ 停留 OffMs → D0 编排；放锁后同 D0 调显示恢复入口。两种模式都不删设备。期间
// 提交走 submit.c 的挂起门：引擎已挂起时入待发队列，恢复后由调度线程绑回再推。全程 PASSIVE；停留用 KeDelayExecutionThread。
_Use_decl_annotations_
NTSTATUS
RkgPowerCycleTest (PGPU_DEVICE Dev, ULONG OffMs, ULONG Mode, RK3588GPU_POWER_CYCLE_OUT *Out)
{
  PRKG_ENGINE    Eng = RkgEng(Dev);
  LARGE_INTEGER  Timeout;
  LARGE_INTEGER  Delay;
  GPU_PWR_RESULT Down;
  GPU_PWR_RESULT Up;
  ULONG          WarmPower = (Mode == RK3588GPU_PC_MODE_WARM) ? 1u : 0u;
  ULONG          Reason;
  ULONG          Slots = 0;
  ULONG          Kept = 0;
  ULONG          i;
  ULONG64        Total0;
  ULONG64        T0;

  RtlZeroMemory(Out, sizeof(*Out));
  Out->Mode = Mode;
  Out->Result.Step = RK3588GPU_PC_STEP_DONE;
  Total0 = GpuNowUs();

  Timeout.QuadPart = -10000LL * 2000;                // 2 s：与 0x80E/0x80F 的 GPU_QUERY_LOCK_TIMEOUT_MS 相同
  // 运行时电源的工作项先停（它要取 CtlLock，因此必须在取锁之前等它退出；D0 一侧在 GpuAdapterPowerUpLocked 里恢复）。
  //   整个 GPU 在 F1 时同步温重启回 F0，之后的编排按"硬件在运行"走
  RkgVidRtpmSuspend(Dev);
  RkgGpuRtpmSuspend(Dev, "escape POWER_CYCLE");
  if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout)) {
    Out->Result.Status = STATUS_DEVICE_BUSY;
    Out->Result.Step = RK3588GPU_PC_STEP_REFUSED;
    Out->HwStateAfterSuspend = Dev->HwState;
    Out->HwStateAfterResume = Dev->HwState;
    if (InterlockedIncrement(&GpuPcLockBusyRefusals) == 1) {
      GpuLog('W', "escape POWER_CYCLE refused: CtlLock busy for 2000 ms (an operation is stuck); later refusals are counted");
    }
    RkgVidRtpmUnsuspend(Dev);                        // 没有断电：恢复排工作项，保持原 F 状态不重同步
    RkgGpuRtpmResume(Dev);
    return STATUS_DEVICE_BUSY;
  }

  // 开关、OffMs、Mode 与状态一起判；原因按固定顺序取第一个。持锁判，避免等到锁后状态已变。
  Reason = RkgPsPowerCycleCheck(OffMs, Mode, Dev->PowerCycleTest, Dev->HwState, (ULONG)Eng->State);
  if (Reason != RKG_PS_PC_OK) {
    Out->Result.Status = (Reason == RKG_PS_PC_REF_OFFMS || Reason == RKG_PS_PC_REF_MODE) ? STATUS_INVALID_PARAMETER
                                                                                        : STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_PC_STEP_REFUSED;
    Out->HwStateAfterSuspend = Dev->HwState;
    Out->HwStateAfterResume = Dev->HwState;
    if (InterlockedIncrement(&GpuPcRefusals[Reason]) == 1) {
      GpuLog('W', "escape POWER_CYCLE refused: %s, OffMs %lu (max %u), Mode %lu, PowerCycleTest %lu, HwState %s, engine %ld "
             "(this reason is logged once, later refusals are counted)", RkgPsPowerCycleReasonName(Reason), OffMs,
             RKG_PS_PC_OFF_MS_MAX, Mode, Dev->PowerCycleTest, GpuStateName(Dev->HwState), Eng->State);
    }
    RkgLockRelease(&Dev->CtlLock);
    RkgVidRtpmUnsuspend(Dev);                        // 没有断电：恢复排工作项，保持原 F 状态不重同步
    RkgGpuRtpmResume(Dev);
    return Out->Result.Status;
  }

  // 在槽组数：温模式成功时保留 PsSuspendedGroups，其余都终止；冷模式全部终止。
  RkgLockAcquire(&Eng->SchedLock);
  for (i = 0; i < RKG_MAX_CSG_SLOTS; i++) {
    if (Eng->Slots[i].Group != NULL) {
      Slots++;
    }
  }
  RkgLockRelease(&Eng->SchedLock);

  GpuLog('I', "escape POWER_CYCLE begin: mode %s, OffMs %lu, HwState %s, engine %ld, %lu group(s) on the slots",
         (Mode == RK3588GPU_PC_MODE_WARM) ? "warm" : "cold", OffMs, GpuStateName(Dev->HwState), Eng->State, Slots);

  // ---- 1. 断电：与 SetPowerState(D3, 睡眠) 同一份编排；旧组在冷路径上置冷丢失标志（设备随后照常可用）----
  T0 = GpuNowUs();
  GpuAdapterPowerDownLocked(Dev, "power cycle", (ULONG)PowerActionSleep, WarmPower, TRUE, &Down);
  Out->SuspendUs = GpuNowUs() - T0;
  Out->SuspendStatus = (Mode == RK3588GPU_PC_MODE_WARM && !Down.Warm) ? Down.WarmStatus : Down.Status;
  Out->SuspendStep = (Mode == RK3588GPU_PC_MODE_WARM && !Down.Warm) ? Down.WarmStep
                                                                    : (NT_SUCCESS(Down.Status) ? RK3588GPU_STEP_DONE
                                                                                               : RK3588GPU_STEP_STATE);
  Out->HwStateAfterSuspend = Dev->HwState;

  // ---- 2. 断电停留 ----
  T0 = GpuNowUs();
  if (OffMs != 0) {
    Delay.QuadPart = -10000LL * (LONGLONG)OffMs;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Delay);
  }
  Out->OffUs = GpuNowUs() - T0;

  // ---- 3. 重启：与 SetPowerState(D0) 同一份编排 ----
  T0 = GpuNowUs();
  GpuAdapterPowerUpLocked(Dev, "power cycle", WarmPower, TRUE, &Up);
  Out->ResumeUs = GpuNowUs() - T0;
  Out->ResumeStatus = Up.Status;
  Out->ResumeStep = Up.WarmStep;
  Out->HwStateAfterResume = Dev->HwState;

  // 最终保留数：只有"温断电与温重启都成功"才留着组；失败路径已把它们终止（冷模式本来就全终止）。
  Kept = (Down.Warm && Up.Warm) ? (ULONG)Eng->PsSuspendedGroups : 0u;
  Out->GroupsSuspended = Kept;
  Out->GroupsTerminated = (Slots > Kept) ? (Slots - Kept) : 0u;
  Out->Result.Status = !NT_SUCCESS(Out->SuspendStatus) ? Out->SuspendStatus : Up.Status;
  Out->Result.Step = !NT_SUCCESS(Out->SuspendStatus) ? RK3588GPU_PC_STEP_SUSPEND
                                                     : (!NT_SUCCESS(Up.Status) ? RK3588GPU_PC_STEP_RESUME : RK3588GPU_PC_STEP_DONE);
  Out->Result.ElapsedUs = GpuNowUs() - Total0;

  GpuLog(NT_SUCCESS(Out->Result.Status) ? 'I' : 'E',
         "escape POWER_CYCLE %s: mode %s, suspend %llu us (status 0x%08x), off %llu us, resume %llu us (status 0x%08x), "
         "%u group(s) suspended, %u terminated, HwState %s", NT_SUCCESS(Out->Result.Status) ? "done" : "FAILED",
         (Mode == RK3588GPU_PC_MODE_WARM) ? "warm" : "cold", Out->SuspendUs, (ULONG)Out->SuspendStatus, Out->OffUs,
         Out->ResumeUs, (ULONG)Up.Status, Out->GroupsSuspended, Out->GroupsTerminated, GpuStateName(Dev->HwState));

  RkgLockRelease(&Dev->CtlLock);
  // 显示恢复入口：与 SetPowerState(D0) 相同，放 CtlLock 之后调（入口自己取 Disp->Lock，锁序见 dispout.h 文件头），与 GPU
  // 部分是否成功无关。日志的来由沿用 power D0。
  RkgDispAdapterPowerUpBody(Dev, "power D0", FALSE);
  return Out->Result.Status;
}

// 释放硬件（调用者持 CtlLock）：拆除（幂等）→ 放主机侧镜像副本 → 显示上下文与 VOP2 映射 → 放池（Leaked 时故意不放）→
// 解映射 → 清中断与启动标记、运行时电源与系统特性接口状态。
static VOID
GpuReleaseHwLocked (PGPU_DEVICE Dev, PCSTR Why)
{
  GpuTeardownLocked(Dev, Why, FALSE);
  // 镜像副本唯一的释放点（StopDevice、RemoveDevice 兜底、StartDevice 失败）。BROKEN 时池和页表仍然不释放，副本 GPU 看不到，
  // 照样释放，免得设备对象删除后永久泄漏。
  GpuFwFreeImage(Dev);
  RkgDispDestroy(Dev);                               // 显示上下文与 VOP2 映射
  GpuPoolFree(Dev);                                  // Leaked 时故意不释放
  GpuUnmapAll(Dev);
  GpuVidUnmap(Dev);                                  // vdec0 窗口与 GPU 寄存器窗口一起解除映射
  Dev->IrqCreated = 0;
  Dev->IrqConnected = FALSE;
  Dev->Started = FALSE;
  // 运行时电源的报告数与节点数一起清零：停止设备之后 NUMPOWERCOMPONENTS 与 POWERCOMPONENTINFO 同源回答 0 与"没有
  //   这个组件"，不会出现组件数回 0 而组件信息仍按旧表应答。先清报告数、再发布节点数：读到节点数为 0 的调用者一定
  //   读到报告数为 0（组件表在启动设备时随节点表重建）
  Dev->Vid.Rtpm.Reported = 0u;
  InterlockedExchange(&Dev->Vid.NodeCount, 0);       // 下一次 StartDevice 按当时的开关与上电结果重算
  RkgVidRtpmFree(Dev);                               // 运行时电源的工作项随硬件拆除释放（调用前已在停止一侧 Suspend）
  RkgGpuRtpmFree(Dev);                               // 整个 GPU 的切换工作项同上
  Dev->FeatureIfaceOk = FALSE;                       // 系统特性接口随适配器停止作废，下一次 StartDevice 重取
  RtlZeroMemory(Dev->FeatureIfaceStore, sizeof(Dev->FeatureIfaceStore));
}

// 关机与停止设备的拆除：SetPowerState(D3, Shutdown*) 与 StopDevice 都做一遍，幂等，日志按容忍式落盘。CtlLock 先等 5 s
// （RkgLockAcquireTimeout 返回 BOOLEAN，不按 == STATUS_SUCCESS 判断）。等不到时按 Release 分两种：
//   Release = FALSE（关机）：跳过硬件拆除（有操作卡住时不让关机无限等待），仍落盘。适配器上下文不释放，持锁的操作
//     之后回来时它的内存仍然有效。
//   Release = TRUE（StopDevice 与 RemoveDevice 的兜底）：先记一行并落盘，再不设上限地等锁，取得之后照常拆除、解映射
//     与放池。原因：这两个入口返回之后系统收回中断与硬件资源，RemoveDevice 还会释放适配器上下文；跳过拆除就返回时，
//     仍持锁的操作会读写已解除映射的寄存器与已释放的内存。停在这里时日志文件的最后一行就是这次等待的原因。
// 入口先调 RkgTdrAbandon：TDR 后 dxgkrnl 没有调用 RestartFromTimeout 就停用适配器时，把停在 RESETTING 的引擎收回成 LOST、
// 清 Tdr.Active。HwGate 独占只在 ResetFromTimeout 内持有，这里不涉及门。
static VOID
GpuShutdownTeardown (PGPU_DEVICE Dev, PCSTR Why, BOOLEAN Release)
{
  LARGE_INTEGER Timeout;
  BOOLEAN       Locked;

  RkgTdrAbandon(Dev, Why);                           // Tdr.Active 为 1 才动作，否则什么都不做
  // 运行时电源的工作项先停（它要取 CtlLock，所以必须在取锁之前等它退出）：此后不再有一次节点切换在拆除硬件之后开始
  RkgVidRtpmSuspend(Dev);
  RkgGpuRtpmSuspend(Dev, Why);                       // 整个 GPU 在 F1 时先同步温重启回 F0，拆除按"硬件在运行"走
  // 停止设备：对停工作项时仍未完成的系统 F 状态请求补调一次完成回调（不动硬件，不持任何驱动锁）。已收到 STOPPED
  //   控制请求时只清标记（说明页：STOPPED 之后驱动不应再调电源运行时函数）。D3 与关机不走这一支（Release 为假）
  if (Release != FALSE) {
    RkgVidRtpmStopComplete(Dev);
    RkgGpuRtpmStopComplete(Dev);
  }
  Timeout.QuadPart = -10000LL * GPU_SHUTDOWN_LOCK_MS;
  Locked = RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout);
  GpuLog('I', "%s: HwState %s, power path %u, HwOn %u%s", Why, GpuStateName(Dev->HwState), Dev->PowerPath, Dev->HwOn,
         Locked ? "" : Release ? ", CtlLock busy for 5 s (an operation is stuck): waiting without a limit, the hardware "
                                 "and the adapter context are released after this"
                               : ", CtlLock busy for 5 s (an operation is stuck): teardown skipped");
  GpuLogPersist();                                   // 文件系统还在：文件没开就打开（LiveLog = 1 时）；打不开只告警
  if (!Locked && Release) {
    GpuLogSaveToRegistry();                          // 可能就停在下面的等待里：先把日志存一份到注册表
    RkgLockAcquire(&Dev->CtlLock);
    Locked = TRUE;
    GpuLog('W', "%s: CtlLock acquired after the 5 s limit, teardown continues", Why);
  }
  if (Locked) {
    // 视频单元先下电：GPU 的拆除会解映射并释放资源，视频的下电必须在它之前完成（VideoEnable 为 1 或 2 时）
    RkgVidLifeDown(Dev);
    RkgVidRtpmResync(Dev);                           // 停止之后各组件回 F0、RtpmOff 与 RtpmHold 清掉
    if (Release) {
      GpuReleaseHwLocked(Dev, Why);
      RkgRetireSuspendAbandon(Dev);                  // 设备停止没有后续的 ResetEngine，回收暂缓退役的表项
    } else {
      GpuTeardownLocked(Dev, Why, FALSE);
    }
    RkgLockRelease(&Dev->CtlLock);
  }
  // 排队分页记录的页表锁：正常路径上一条记录都不剩（每条结束路径都解锁）。不为零在这里写 'E' 并逐项结束，
  // 免得把锁与页表页引用带过这次停止（下一次 StartDevice 从零开始）。
  RkgPagingPtLocksDrain(Dev, Why);
  // 目的侧的自留区（paging.c 的 RkgPgOwn*）：解除那份映射、归还页。下一次 StartDevice 重新建。
  RkgPgOwnClose(Dev);
  GpuLog('I', "%s: done, HwState %s", Why, GpuStateName(Dev->HwState));
  GpuLogPersist();
  GpuLogSaveToRegistry();                            // 容忍式：文件不可写时注册表 SavedLog 还有一份
}

// 拆除失败：内存故意不释放，不再访问 GPU 寄存器，电源域不动；只能重启
_Use_decl_annotations_
VOID
GpuEnterBroken (PGPU_DEVICE Dev, PCSTR Why)
{
  GpuLog('E', "BROKEN: %s. Pool kept (cpu=%p pa=%016llx used 0x%x), GPU registers no longer touched, power left as is: "
         "reboot required", Why, Dev->Pool.Va, Dev->Pool.Pa, Dev->Pool.Used);
  if (Dev->HwOn) {
    GpuSetMasks(Dev, 0, 0, 0);                       // 先把三组屏蔽清零，免得 HwOn = FALSE 后电平线没人清
    GpuWr(Dev, GPU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
    GpuWr(Dev, MMU_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
    GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFF);
    GpuSetHwOn(Dev, FALSE);
  }
  GpuIfaceStop(Dev);
  if (Dev->Pool.Va != NULL) {
    Dev->Leaked = TRUE;
  }
  Dev->HwState = RK3588GPU_HW_BROKEN;
  GpuLogPersist();
}

// 冷拆除的硬件部分，按 panthor 的子模块组合 [参考: ref/linux/panthor/panthor_device.c:598-602]：
//   1. 固件：GpuFwPreReset(OnHang = FALSE)——GLB_HALT → HALT（1 s）→ JOB 屏蔽 0 → MCU_CONTROL = DISABLE → DISABLED（100 ms）
//      超时照 panthor（panthor_fw_pre_reset、panthor_fw_stop）只记日志、继续往下做，不算失败；记下 MCU 没有确认停下
//      （Dev->McuStopFailed），第 3 步据此改做软复位（panthor_gpu_suspend 在 reset.fast = false 时同样软复位）
//   2. MMU：GpuMmuSuspend——段在用或 AS0 启用着时 AS0 置 UNMAPPED、再清缓存；MMU 屏蔽 0
//   3. GPU：MCU 已确认停下时 GpuGpuSuspend(Fast = TRUE)（L2 下电），否则 GpuGpuSuspend(Fast = FALSE)（软复位）。
//      第 2 步失败或 L2 下电失败时再补一次软复位。两者都把三组屏蔽清零、INT_CLEAR，成功时关 HwOn
//   4. 第 2 步失败、L2 下电失败或软复位失败 → BROKEN（内存不释放、不下电）；否则 GpuFwRelease 收回段与页表（镜像副本
//      保留），HwState = OFF。MCU 没确认停下但软复位成功时同样收回：软复位已让 MCU 复位
//   5. 按 PowerPath 下电（驱动侧反向序列 / PWOF+CLKD / 不动）
// 持 CtlLock、PASSIVE；全程轮询。BROKEN 态直接返回（不碰寄存器、不下电）。HwOn 已关（温断电保留内存的 OFF_KEPT）时跳过
// 1～3，只收回内存并下电。
_Use_decl_annotations_
NTSTATUS
GpuQuiesce (PGPU_DEVICE Dev, PCSTR Reason, ULONG PowerPath, ULONG64 *AcpiResult, PULONG Step)
{
  NTSTATUS St = STATUS_SUCCESS;
  NTSTATUS S;
  ULONG    Mcu = 0;
  ULONG64  Tmp[4];
  ULONG    i;

  *Step = RK3588GPU_STEP_DONE;
  for (i = 0; i < 4; i++) {
    Tmp[i] = RK3588GPU_ACPI_NOT_CALLED;
  }
  GpuLog('I', "quiesce (%s): HwState %s, HwOn %u, power path %u", Reason, GpuStateName(Dev->HwState), Dev->HwOn, PowerPath);
  GpuLogPersistIfOpen();                            // 关机路径上不新开文件
  if (Dev->HwState == RK3588GPU_HW_BROKEN) {
    GpuLog('W', "quiesce (%s): BROKEN: nothing touched", Reason);
    *Step = RK3588GPU_STEP_STATE;
    return STATUS_INVALID_DEVICE_STATE;
  }

  if (Dev->HwOn) {
    BOOLEAN Fast;

    // 固件一段的超时照 panthor 只记日志（超时行在 GpuMcuHaltAndDisable）：MCU 没有确认停下时 GPU 一段改做软复位，
    // 软复位让 MCU 一并复位。McuStopFailed 也带着温断电那一次的结果：温断电在 MCU halt 失败后退回这里时，HwState
    // 已是 FW_LOADED，这一次 GpuFwPreReset 不再停 MCU。
    S = GpuFwPreReset(Dev, FALSE, &Mcu);
    Fast = (BOOLEAN)(NT_SUCCESS(S) && !Dev->McuStopFailed);
    if (!Fast) {
      GpuLog('W', "quiesce (%s): the MCU did not confirm the stop (status 0x%08x, MCU_STATUS %u): continuing, the GPU step "
             "does a soft reset instead of the L2 power-off", Reason, S, Dev->McuStatus);
    }
    S = GpuMmuSuspend(Dev);
    if (!NT_SUCCESS(S)) {
      *Step = RK3588GPU_STEP_AS_ENABLE;
      St = S;
    }
    if (NT_SUCCESS(St)) {
      S = GpuGpuSuspend(Dev, Fast);
      if (!NT_SUCCESS(S)) {
        *Step = Fast ? RK3588GPU_STEP_L2 : RK3588GPU_STEP_MCU_HALT;   // 软复位也失败：MCU 停不下
        St = S;
      }
    }
    if (!NT_SUCCESS(St)) {
      if (Fast || *Step == RK3588GPU_STEP_AS_ENABLE) {
        (VOID)GpuGpuSuspend(Dev, FALSE);             // 停机步骤失败：改做一次软复位（结果只记日志）
      }
      GpuEnterBroken(Dev, Reason);
      return St;
    }
  }

  GpuFwRelease(Dev);                                 // MCU 已停、缓存已写回、AS0 不可用：段与页表可以收回
  Dev->HwState = RK3588GPU_HW_OFF;

  S = GpuPowerDown(Dev, PowerPath, AcpiResult ? AcpiResult : Tmp, Step);
  if (!NT_SUCCESS(S)) {
    GpuLog('E', "quiesce (%s): GPU stopped but the power-off sequence failed (status 0x%08x)", Reason, S);
    St = S;
  }
  GpuLog(NT_SUCCESS(St) ? 'I' : 'W', "quiesce (%s): done, HwState %s, PMU 290=%08x", Reason, GpuStateName(Dev->HwState),
         GpuPmuRd(Dev, PMU_BISR_STATUS4));
  GpuLogPersistIfOpen();
  return St;
}

// =====================================================================================================================
// WDDM 生命周期 DDI
// =====================================================================================================================

/* dispmprt.h 的 DXGKDDI_ADD_DEVICE（PASSIVE）：分配 GPU_DEVICE（NonPagedNx，清零），初始化锁、事件、rundown、中断三路基址、
   诊断表、设备簿记链与引擎上下文；不访问硬件，不读注册表参数（由 StartDevice 读）。 */
NTSTATUS
RkgDxgkAddDevice (IN_CONST_PDEVICE_OBJECT PhysicalDeviceObject, OUT_PPVOID MiniportDeviceContext)
{
  PGPU_DEVICE Dev;
  NTSTATUS    Status;
  ULONG       i;

  if (PhysicalDeviceObject == NULL || MiniportDeviceContext == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  *MiniportDeviceContext = NULL;
  Dev = (PGPU_DEVICE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Dev), GPU_POOL_TAG);   // 清零
  if (Dev == NULL) {
    GpuLog('E', "add device: cannot allocate the adapter context (%u bytes)", (ULONG)sizeof(*Dev));
    return STATUS_NO_MEMORY;
  }
  Dev->Pdo = (PDEVICE_OBJECT)PhysicalDeviceObject;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->PowerPath = GPU_PWR_NONE;
  Dev->WarmPower = 1;                                // StartDevice 之前就按缺省温路径（读到参数后覆盖）
  Dev->PowerCycleTest = 0;                           // StartDevice 之前拒绝电源循环，读到参数后才可能打开
  Dev->McuStatus = 0xFFFFFFFF;
  Dev->PowerState = PowerDeviceUnspecified;
  Dev->ThermalOsPercent = 100;
  Dev->ThermalOsLastPercent = 100;
  for (i = 0; i < RKG_DIAG_UNKNOWN_QAI; i++) {
    Dev->Diag.UnknownQai[i].Type = -1;               // 空槽（RkgDiagCountQai 按 -1 占位）
  }
  RkgLockInit(&Dev->CtlLock);
  RkgLockInit(&Dev->FlushLock);                      // 清缓存与软复位（vm.c GpuDevFlushCaches、hw.c GpuGpuReset）
  KeInitializeSpinLock(&Dev->ReqLock);
  KeInitializeSpinLock(&Dev->GpuLoadLock);           /* 负载统计（池已清零 = 起始为闲、未计时） */
  KeInitializeEvent(&Dev->DvfsStopEvent, NotificationEvent, FALSE);   /* 选档线程的退出通知 */
  KeInitializeEvent(&Dev->DvfsPauseEvent, NotificationEvent, FALSE);  /* D3 期间置位，选档线程不取样、不调档 */
  KeInitializeEvent(&Dev->IrqEvent, SynchronizationEvent, FALSE);
  // 初始即"已收尾"：ExAcquireRundownProtection 一律失败，直到 POWER_ON 调 ExReInitializeRundownProtection
  ExInitializeRundownProtection(&Dev->HwRundown);
  ExWaitForRundownProtectionRelease(&Dev->HwRundown);
  GpuIrqInitLines(Dev);
  KeInitializeSpinLock(&Dev->DevListLock);
  for (i = 0; i < RKG_REPORT_NODES; i++) {
    KeInitializeSpinLock(&Dev->ReportLock[i]);       // 每节点的中断上报锁（ddi.c 的三个上报入口）
  }
  KeInitializeSpinLock(&Dev->Vid.VidShadHeldLock);   // 视频单元影子页表的扣留链（vmmu.c）
  InitializeListHead(&Dev->DevList);
  InitializeListHead(&Dev->ProcList);                // 活进程表（paging.c 的 RkgPgProcLive，DevListLock）
  RkgLockInit(&Dev->PagingLock);
  KeInitializeSpinLock(&Dev->PgPtLock);              // 排队分页记录锁住的页表页旁表（paging.c 第 2 节）
  InitializeListHead(&Dev->PgPtList);
  InitializeListHead(&Dev->SysHwQList);              /* 系统上下文上的硬件队列 */
  RkgLockInit(&Dev->SysRunLock);                     /* 系统上下文队列的执行与拆除串行化（PASSIVE） */
  RtlInitUnicodeString(&Dev->FwPath, GPU_FW_DEFAULT_PATH);
  Status = RkgEngineInit(Dev);                       // 引擎上下文（锁、事件、参数缺省值），引擎 OFF
  if (!NT_SUCCESS(Status)) {
    ExFreePoolWithTag(Dev, GPU_POOL_TAG);
    return Status;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_ADD_DEVICE);
  GpuLogReopen();                                    // 驱动映像没卸载、设备再次添加时，落盘线程按需重建
  *MiniportDeviceContext = Dev;
  GpuLog('I', "add device: PDO %p -> adapter %p (rk3588gpu %s, WDDM %s)", PhysicalDeviceObject, Dev, GPU_DRIVER_VERSION,
         RkgDdiLevelName(RKG_DDI_LEVEL));
  return STATUS_SUCCESS;
}

// StartDevice 在 bringup 开始之后失败时的硬件撤销（先调 RkgVidLifeDown，再原样调 GpuReleaseHwLocked：引擎强停 →
// GpuQuiesce → 放镜像副本 → 放池 → 解映射 → 清 IrqConnected/Started），前面加一行撤销前的状态。注入的失败带 bit 8 时，
// 撤销期间置 SimTeardownTimeout（GpuQuiesce 用掉）；撤销里没有走到 L2 下电（例如 HwState OFF）就记一行"没用上"。
// 调用者持 CtlLock。
static VOID
GpuStartUnwindHwLocked (PGPU_DEVICE Dev, NTSTATUS Status)
{
  // 视频单元先下电：注入点 8 在视频上电之后失败，而撤销里的 GpuReleaseHwLocked 会解映射 vdec0 窗口、把空页目录还回
  //   表页缓存。视频的下电必须早于 GPU 的拆除（与停止设备、D3 同一条规则），否则下电链要读写一张已解除映射的窗口
  RkgVidLifeDown(Dev);
  RkgVidRtpmResync(Dev);                             // 启动中途撤销：运行时电源的状态回到"各组件 F0"
  GpuLog('I', "start device: unwind after status 0x%08x: HwState %s, engine %ld, power path %u, HwOn %u, fw image %p, pool %p",
         Status, GpuStateName(Dev->HwState), RkgEng(Dev)->State, Dev->PowerPath, Dev->HwOn, Dev->Fw.Image, Dev->Pool.Va);
  Dev->SimTeardownTimeout = (BOOLEAN)(Dev->StartFailHit && (Dev->StartFailAt & GPU_SFA_TEARDOWN_TIMEOUT) != 0);
  GpuReleaseHwLocked(Dev, "start device failed");    // 已上的电/装的固件/映射全部拆掉（StopDevice 不会再来）
  if (Dev->SimTeardownTimeout) {
    Dev->SimTeardownTimeout = FALSE;
    GpuLog('W', "start device: StartFailAt bit 8 not used: this unwind had no L2 power-off step");
  }
}

// StartDevice 所有失败出口的收尾——放 CollectDbgInfo 暂存区（StartDevice 第一步分配，StopDevice 与 RemoveDevice 也会放），
// 记一行撤销结果（BROKEN 时 'E'），落盘并存 SavedLog。返回 Status。
static NTSTATUS
GpuStartFailExit (PGPU_DEVICE Dev, NTSTATUS Status)
{
  BOOLEAN Stage = (BOOLEAN)(Dev->DbgInfoStage != NULL);

  g_RkgStartFailStatus = Status;                     // CollectDiagnosticInfo 的 DescriptionString 取它
  // CPU 事件的工作项在 StartDevice 开头分配，失败之后 StopDevice 不会来：在这里释放，与分配成对。没有分配过或
  // 已经释放时是空操作（RemoveDevice 里的那一次因此也是空操作）。
  RkgCpuevStopDev(Dev);
  if (Stage) {
    ExFreePoolWithTag(Dev->DbgInfoStage, GPU_POOL_TAG);
    Dev->DbgInfoStage = NULL;
  }
  if (Dev->StartFailHit && (Dev->StartFailAt & GPU_SFA_TEARDOWN_TIMEOUT) != 0 &&
      (Dev->StartFailAt & GPU_SFA_POINT_MASK) >= GPU_SFA_BEFORE_RESOURCES) {   // 注入点 9、10：不经 GpuStartUnwindHwLocked
    GpuLog('W', "start device: StartFailAt bit 8 not used: no GPU teardown before the resources are set up");
  }
  GpuLog(Dev->HwState == RK3588GPU_HW_BROKEN ? 'E' : 'I',
         "start device: unwind done (status 0x%08x): HwState %s, engine %ld, power path %u, HwOn %u, mmio %p, pmu %p, cru %p, "
         "pool %p%s, fw image %p, staging buffer %s", Status, GpuStateName(Dev->HwState), RkgEng(Dev)->State, Dev->PowerPath,
         Dev->HwOn, (PVOID)Dev->Regs, (PVOID)Dev->Pmu, (PVOID)Dev->Cru, Dev->Pool.Va, Dev->Leaked ? " (kept: BROKEN)" : "",
         Dev->Fw.Image, Stage ? "freed" : "none");
  GpuLogPersist();
  GpuLogSaveToRegistry();
  return Status;
}

// 硬件调度的特性握手。开关取值 1、2 时问系统允不允许驱动打开硬件调度（DXGK_FEATURE_HWSCH），取值 1 且允许时置引擎
// 标志，GetNodeMetadata 据此报 ContextSchedulingSupported。开关没有或为 0 时本函数一句日志都不记、一位都不改。
// 回调要求 PASSIVE，并使用 StartDevice 取得的 DeviceHandle。
// 询问经 RkgFeatureQueryOsEnabled：3.2 档用系统特性接口，取不到时按编译级别退回查询特性集或系统接口；
// 日志里的 `feature: HWSCH … via …` 一行写明走的是哪条路径。
// 只写引擎的三个字段，不碰锁、不改 DDI 表（表在 DriverEntry 定了）。
static VOID
GpuHwSchHandshake (PGPU_DEVICE Dev)
{
  PRKG_ENGINE                Eng = RkgEng(Dev);
  RKG_HWSCH_PLAN             Plan;
  BOOLEAN                    Present = FALSE;
  ULONG                      Value = 0;
  ULONG                      OsAllows;
  ULONG                      CallOk = 0;

  if (Eng == NULL) {
    return;
  }
  Eng->HwSch = 0;                        // 每次 StartDevice 从"不声明"起重算（设备重启后不沿用上一轮）
  Eng->HwSchOsAllows = 0;
  Eng->HwSchActive = 0;
  RkgHwSchLoadValue(&Present, &Value);
  (VOID)RkgHwSchPlan(Present ? 1u : 0u, Value, 0u, 1u, &Plan);
  if (Plan.Query == 0) {
    return;                              // 没有这个值、写 0、写了别的数（DriverEntry 已记一行 'W'）
  }
  OsAllows = RkgFeatureQueryOsEnabled(Dev, (ULONG)RKG_FEATURE_ID_HWSCH, &CallOk);
  Eng->HwSchOsAllows = OsAllows;
  (VOID)RkgHwSchPlan(Present ? 1u : 0u, Value, OsAllows, CallOk, &Plan);
  Eng->HwSch = Plan.Mode;
  Eng->HwSchActive = Plan.Declare;
  GpuLog(CallOk ? 'I' : 'W', "hwsch: switch %lu, os allows %lu (query ok %lu)", Value, OsAllows, CallOk);
  if (Plan.Declare) {
    GpuLog('I', "hwsch: hardware scheduling declared on node 0 (ContextSchedulingSupported 1, RingBufferFenceRelease 1, "
           "MaxInFlightHwQueueBuffers 0)");
  } else {
    GpuLog('I', "hwsch: hardware scheduling not declared: %s", RkgHwSchReasonName(Plan.Reason));
  }
}

#if RKG_DDI_LEVEL >= 30
// 硬件翻转队列的协商。开关 Parameters\HwFlipQueue 为 1 且硬件调度已生效时，问一次系统允不允许
// DXGK_FEATURE_HWFLIPQUEUE（系统的要求：基本硬件翻转队列只在打开硬件调度时可用），结果存 Dev->Hwfq.OsAllows，
// DRIVERCAPS 的声明判定读它。开关没有或不为 1 时不查询、不记日志（缺省路径与没有这个模块时逐字相同）；
// 开关为 1 而硬件调度没生效时写一行 I 说明不查询的原因。每次 StartDevice 三项从 0 重算。
static VOID
GpuHwfqHandshake (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  BOOLEAN     Present = FALSE;
  ULONG       Value = 0;
  BOOLEAN     HsPresent = FALSE;
  ULONG       HsValue = 0;

  Dev->Hwfq.OsAllows = 0;
  Dev->Hwfq.Declared = 0;
  Dev->Hwfq.Reason = RKG_HWFQ_DECLARE_SWITCH;
  if (Eng == NULL) {
    return;
  }
  RkgHwfqLoadValue(&Present, &Value);
  if (!Present || Value != 1u) {
    return;                              // 没有这个值、写 0、写了别的数（ddi.c 已记一行 'W'）
  }
  if (Eng->HwSchActive == 0) {
    RkgHwSchLoadValue(&HsPresent, &HsValue);
    GpuLog('I', "disp.hwfq: switch 1 from Parameters\\HwFlipQueue but hardware scheduling is not active (HwSch %s, value "
           "%lu): the OS is not asked for HWFLIPQUEUE and the queue stays undeclared",
           HsPresent ? "set" : "not set", HsValue);
    return;
  }
  Dev->Hwfq.OsAllows = RkgFeatureQueryOsEnabled(Dev, (ULONG)RKG_FEATURE_ID_HWFLIPQUEUE, NULL);
}
#endif /* RKG_DDI_LEVEL >= 30 */

/* dispmprt.h 的 DXGKDDI_START_DEVICE（PASSIVE）：
   ① 存 DXGKRNL_INTERFACE 与 DeviceHandle、AdapterLuid；② DxgkCbGetDeviceInformation 取翻译后资源表；③ 解析 + MmMapIoSpaceEx；
   ④ PMU/CRU、GPU 一侧的时基 GpuCntFrq、P0 快照；⑤ 读 Parameters、内存池（失败只记日志）；⑥ 持 CtlLock bringup
   （失败则 StartDevice 失败，先把已做的拆掉）；⑦ 成功后 IrqConnected 置位；显示关闭时 0 源 0 子设备，GpuDisplay = 1 时按 RkgDispCounts 报源与子设备。
   故障注入：① 之后读 StartFailAt；注入点 9（资源解析前）、10（映射后）、8（返回成功前）在本函数，1～7 在 GpuBringupLocked。
   所有失败出口经 GpuStartFailExit（放暂存区、记"unwind done"、落盘）；bringup 开始后的失败先 GpuStartUnwindHwLocked。 */
NTSTATUS
RkgDxgkStartDevice (IN_CONST_PVOID MiniportDeviceContext, IN_PDXGK_START_INFO DxgkStartInfo, IN_PDXGKRNL_INTERFACE DxgkInterface,
                    OUT_PULONG NumberOfVideoPresentSources, OUT_PULONG NumberOfChildren)
{
  PGPU_DEVICE        Dev = (PGPU_DEVICE)MiniportDeviceContext;
  DXGK_DEVICE_INFO   Info;
  NTSTATUS           Status;
  LARGE_INTEGER      Freq;
  DEVICE_POWER_STATE PrevPower;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  /* 入口先清上一次启动的失败三项。下面的参数检查在 GpuReadStartFailAt 之前返回，不清的话随后的
     CollectDiagnosticInfo 会把上一次的步骤与返回码报出去。 */
  Dev->StartFailAt = 0;
  Dev->StartFailHit = FALSE;
  Dev->HandbackFailAt = RKG_DISP_HBFAIL_OFF;      // 同上：参数检查早于 GpuReadHandbackFailAt 返回时也按关
  g_RkgStartFailStatus = STATUS_SUCCESS;
  RkgDiagCountDdi(Dev, RKG_DDI_START_DEVICE);
  // 上一次启动交来的运行时硬件队列句柄一律作废：页错误载荷只填本设备启动之后系统交来的句柄（RkgHwqRtHandleLive），
  // 旧句柄系统认不得，报出去就是 0xD1。
  RkgHwqRtForgetAll();
  if (DxgkStartInfo == NULL || DxgkInterface == NULL || NumberOfVideoPresentSources == NULL || NumberOfChildren == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  *NumberOfVideoPresentSources = 0;                  // 先按 render-only 置 0，建显示上下文后按 RkgDispCounts 覆盖
  *NumberOfChildren = 0;
  PrevPower = Dev->PowerState;                       // 注入点 8 撤销时还原

  // CollectDbgInfo 的日志暂存区（dxgkrnl 的 pBuffer 是分页内存、TDR 时以 DISPATCH 调——PASSIVE 时锁下先拷到这里、放锁后
  // 再拷出）。失败不致命：留 NULL，CollectDbgInfo 只填扩展、不拷日志
  Dev->DbgInfoStage = (PCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 16 * 1024, GPU_POOL_TAG);
  if (Dev->DbgInfoStage == NULL) {
    GpuLog('W', "start device: cannot allocate the 16 KiB CollectDbgInfo staging buffer: log copy disabled");
  }

  // ① 回调表与句柄（之后所有 DxgkCb* 的第一个参数）
  Dev->Iface = *DxgkInterface;
  Dev->DxgkDeviceHandle = DxgkInterface->DeviceHandle;
  Dev->AdapterLuid = DxgkStartInfo->AdapterLuid;
  // 两个版本都打出来。前者是本驱动在初始化表里声明的接口版本（取自版本宏，ddi.c 的 C_ASSERT 锁住它等于当前级别的值），
  // 后者是系统传进来的 dxgkrnl 接口版本（开发板实测 0x11007、size 480，比驱动高，系统按驱动声明的版本行事）。
  // 级别名字（2.7 / 2.9 / 3.0 / 3.1 / 3.2）也打出来。
  GpuLog('I', "start device: rk3588gpu %s (WDDM %s, driver interface version 0x%lx), LUID %08x:%08x, dxgkrnl interface version 0x%x size %u, HwState %s",
         GPU_DRIVER_VERSION, RkgDdiLevelName(RKG_DDI_LEVEL), (ULONG)DXGKDDI_INTERFACE_VERSION, (ULONG)Dev->AdapterLuid.HighPart, (ULONG)Dev->AdapterLuid.LowPart,
         DxgkInterface->Version, DxgkInterface->Size, GpuStateName(Dev->HwState));
  GpuReadStartFailAt(Dev);                           // 故障注入开关（0 / 没有 = 关，不记日志）
  GpuReadHandbackFailAt(Dev);                        // 停机交回的注入开关（同一个开机标记的依据；关时不记日志）
  RkgFeatureGetSystemInterface(Dev);                 // 取系统特性接口（3.2 档），硬件握手之前取
  GpuHwSchHandshake(Dev);                            // 开关 1、2 时问系统允不允许硬件调度（此时已有 DeviceHandle）
#if RKG_DDI_LEVEL >= 30
  GpuHwfqHandshake(Dev);                             // 硬件翻转队列：开关 1 且硬件调度生效时问系统允不允许（结果存 Dev->Hwfq）
#endif
  if (RkgFeatureProbeBitsGet() != 0u) {              // FeatureProbe 位 0 为 1 时同样查一次原生栅栏
    (VOID)RkgFeatureQueryOsEnabled(Dev, (ULONG)RKG_FEATURE_ID_NATIVE_FENCE, NULL);
  }
  // 3.0 起的两个特性。特性表恒报支持，系统是否打开要各查一次；结果存适配器，能力位
  // （rk3588gpu_uapi.h 的 RKGPU_CAP_KMD_CPU_EVENT、RKGPU_CAP_SHARE_BACKING_STORE）按它置。
  // 2.7 档没有这三个槽位，两项恒为关，不问。每次 StartDevice 从"关"起重算（设备重启后不沿用上一轮）。
  Dev->CpuEv.OsEnabled = 0;
  Dev->Bstor.OsEnabled = 0;
  // 共享后备存储的链与互斥量每次 StartDevice 重建（设备重启不沿用上一轮，两项计数一并清零）。链上的节点只在
  // SetAllocationBackingStore 成功时建、销毁分配时摘掉；StopDevice 之前分配都已销毁，链应为空，StopDevice 仍排空一次。
  // 重建链头之前再排空一次：上一轮没有经过 StopDevice 而留下的节点在链头重建之后就找不到了，先释放（第一次启动时
  // 链头是 AddDevice 清零的 NULL，是空操作）。
  RkgBstorStopDev(Dev, "start device (left from the previous start)");
  InitializeListHead(&Dev->Bstor.List);
  KeInitializeGuardedMutex(&Dev->Bstor.Lock);
  RtlZeroMemory((PVOID)Dev->Bstor.Refused, sizeof(Dev->Bstor.Refused));
  // 内核态 CPU 事件的链、互斥量、拒绝计数、待报环、空闲事件与工作项同样每次 StartDevice 重建（设备重启不沿用上一轮）。
  // 链上的对象只在 CreateCpuEvent 成功时挂、DestroyCpuEvent 摘掉；系统在适配器停止时把它们全部销毁。工作项在这里
  // 分配并初始化，StopDevice 等它返回之后反初始化并释放（cpuev.c 的 RkgCpuevStopDev）。
  RkgCpuevStartDev(Dev);
#if RKG_DDI_LEVEL >= 30
  Dev->CpuEv.OsEnabled = RkgFeatureQueryOsEnabled(Dev, (ULONG)RKG_FEATURE_ID_KMD_SIGNAL_CPU_EVENT, NULL);
  Dev->Bstor.OsEnabled = RkgFeatureQueryOsEnabled(Dev, (ULONG)RKG_FEATURE_ID_SHARE_BACKING_STORE_WITH_KMD, NULL);
#endif
  GpuLog('I', "wddm3: kmd cpu event %s, share backing store %s", Dev->CpuEv.OsEnabled ? "on" : "off",
         Dev->Bstor.OsEnabled ? "on" : "off");

  // ② ③ 资源
  RtlZeroMemory(&Info, sizeof(Info));
  Status = Dev->Iface.DxgkCbGetDeviceInformation(Dev->DxgkDeviceHandle, &Info);
  if (!NT_SUCCESS(Status)) {
    (VOID)GpuFailStart(Dev, Status, "DxgkCbGetDeviceInformation");
    return GpuStartFailExit(Dev, Status);            // 放暂存区
  }
  GpuLog('I', "start device: system memory %lld MiB, highest PA %016llx", Info.SystemMemorySize.QuadPart >> 20,
         Info.HighestPhysicalAddress.QuadPart);
  if (GpuStartFailHit(Dev, Dev->StartFailAt, GPU_SFA_BEFORE_RESOURCES)) {   // 注入点 9：= GpuParseResources 的首个出口
    Status = GpuFailStart(Dev, STATUS_DEVICE_CONFIGURATION_ERROR, "no translated resource list");
  } else {
    Status = GpuParseResources(Dev, Info.TranslatedResourceList);
  }
  if (NT_SUCCESS(Status)) {
    Status = GpuMapAlwaysOn(Dev);                    // PMU 0xFD8D8000、CRU 0xFD7C0000（常开域，只映射）
    if (NT_SUCCESS(Status) && GpuStartFailHit(Dev, Dev->StartFailAt, GPU_SFA_AFTER_MMIO_MAP)) {   // 注入点 10
      Status = STATUS_INSUFFICIENT_RESOURCES;        // = GpuMapAlwaysOn 失败（hw.c）
    }
    if (!NT_SUCCESS(Status)) {
      (VOID)GpuFailStart(Dev, Status, "map PMU/CRU");
    }
  }
  if (!NT_SUCCESS(Status)) {
    GpuUnmapAll(Dev);
    GpuVidUnmap(Dev);                                // 启动失败：vdec0 窗口一并解除映射
    return GpuStartFailExit(Dev, Status);            // 放暂存区、记撤销结果
  }

  // ④ GPU 一侧的时基：GPU_TIMESTAMP 计数器与固件定时器共用的频率，由 CsfTimebasePick 选出（CNTFRQ_EL0 → QPC 频率 →
  //   本板的 24 MHz；不用 QPC 频率的理由见 csffw.h）。CPU 一侧的时间是 QPC 计数，按 QPC 频率换算，不使用这个值。
  (VOID)KeQueryPerformanceCounter(&Freq);
  {
    ULONG64 Cntfrq = 0;
    CSF_U32 Source = CSF_TIMEBASE_DEFAULT;
#if defined(_ARM64_)
    Cntfrq = (ULONG64)_ReadStatusReg(ARM64_CNTFRQ_EL0);
#endif
    Dev->GpuCntFrq = CsfTimebasePick((ULONG64)Freq.QuadPart, Cntfrq, &Source);
    // 级别恒为 I：QPC 的频率与 CNTFRQ_EL0 不等是虚拟机监控程序下的正常状态。此时 GPU 一侧按 CNTFRQ_EL0 换算，结果正确。
    GpuLog('I', "cntfrq: QPC frequency %lld Hz, CNTFRQ_EL0 %llu Hz -> using %llu Hz for the GPU timestamps and the "
           "firmware timers (%s)%s", Freq.QuadPart, Cntfrq, Dev->GpuCntFrq, CsfTimebaseName(Source),
           ((ULONG64)Freq.QuadPart != Dev->GpuCntFrq) ? "; QPC differs from the system counter (for example under a "
           "hypervisor); the GPU timestamps and the firmware timers use the system counter" : "");
  }
  GpuLogSnapshot(Dev, "boot");                       // 开机后 PD_GPU / 门控的真实状态

  // ⑤ 参数与内存池（失败只记日志，FW_LOAD 时再试）
  GpuReadStartParams(Dev);
  (VOID)GpuPoolAlloc(Dev);
  (VOID)RkgDispCreate(Dev);                          // GpuDisplay/Vop2Irq 任一为 1 时建显示上下文（映射 VOP2、读开关）；失败只降级

  // ⑥ bringup（驱动自读固件；失败则 StartDevice 失败）——bringup 全程三组屏蔽为 0（power on 清零，reset/fw start
  // 用 F_POLL），只有末步 engine start 打开屏蔽，期间不靠中断，所以 IrqConnected 留到 bringup 成功之后再置。
  // GPU 上电与引擎就绪排在显示接管之前：引擎从上电到 READY 约 40 ms（开发板实测 41.6 ms），而显示接管（第一个口、
  // vop_mmu 与窗口）要 60～70 ms；先上电之后引擎在 StartDevice 开始后约 50 ms 就绪（普查 2.4 节的目标读数）。显示
  // 接管读的 VOP2 寄存器与固件扫描地址都不依赖 GPU 引擎，上下文（映射与开关）在上一步已经建好。
  RkgLockAcquire(&Dev->CtlLock);
  Status = GpuBringupLocked(Dev, "start device", TRUE, Dev->StartFailAt);   // StartDevice 读固件文件；注入点 1～7
  if (!NT_SUCCESS(Status)) {
    GpuStartUnwindHwLocked(Dev, Status);             // 已上的电/装的固件/映射全部拆掉（StopDevice 不会再来）
  } else {
    // 视频单元按需上电：GPU bringup 成功之后只读开关、建节点表与组件表，一个单元都不上电——第一笔视频作业或第一个
    //   视频上下文到达时由运行时电源把那个节点带回 F0，空闲之后回 F1（失败只关那个单元，不改 Status）。在途作业数的
    //   最大值按每次启动设备统计，先清零。运行时电源的工作项在这里分配（启动设备一次；停止设备释放）
    RkgVidInflightReset(Dev);
    RkgVidRtpmInit(Dev);
    RkgVidSwitchesRead(Dev);                         // 十一个开关（十个单元开关与 VideoSramRcb 行缓冲）；一个单元都不上电
    RkgVidNodesSet(Dev);                             // 节点与组件表按开关与失效状态建，与是否已上电无关
    RkgVidRtpmOnDemandArm(Dev);                      // 按需上电的起点：各组件回 F1，第一个上下文或作业再把节点带回 F0
    RkgGpuRtpmInit(Dev);                             // 整个 GPU 的运行时电源：组件表与开关已在上一步定下
    RkgVidRtpmIdleStart(Dev);                        // 建空闲计时器并为每个视频组件布置一次（开关为 1 时空闲由系统判）
    // ⑥b 显示接管在引擎就绪之后（同一把 CtlLock，理由见 dispout_core.c 的接管一节）：第一个口、vop_mmu 与第二个口的
    // 连接态（不锁相、不读 EDID，那两步交给热插拔线程）。失败只降级，不改 Status。
    (VOID)RkgDispStart(Dev);
    // GpuDisplay = 1 时报 1 源；子设备数按 PortMask、与 QueryChildRelations 同口径（RkgDispCalcChildTable）：bit0 恒报 1 子，bit1 置位后 2 子，bit2 置位后 3 子；开关不设（或只有 Vop2Irq）时保持 0 源 0 子。报源要用接管写下的 FwScanPa，所以在接管之后。
    RkgDispCounts(Dev, NumberOfVideoPresentSources, NumberOfChildren);
  }
  RkgLockRelease(&Dev->CtlLock);
  if (!NT_SUCCESS(Status)) {
    return GpuStartFailExit(Dev, Status);            // 放暂存区、记撤销结果、落盘、SavedLog
  }
  // IrqConnected 的置位点是 StartDevice 成功连上中断之后：dxgkrnl 在 StartDevice 前后哪一刻连中断没有文档，本驱动
  // 在 bringup 成功后置位——此后 GpuSetHwOn/GET_STATE 经 DxgkCbSynchronizeExecution 与 ISR 互斥、等待按中断模式
  Dev->IrqConnected = TRUE;
  Dev->Started = TRUE;
  Dev->PowerState = PowerDeviceD0;
  GpuClockLogActual(Dev, "start device");            // start device 日志：GPU 时钟 594 MHz（GPLL/2；GpuClockMHz 594）
  if (GpuStartFailHit(Dev, Dev->StartFailAt, GPU_SFA_BEFORE_START_OK)) {   // 注入点 8：返回成功前的最后一个点
    Status = STATUS_DEVICE_HARDWARE_ERROR;
    // 这一点在运行时电源的空闲计时器布置之后：与停止设备相同，取 CtlLock 之前先停两处的工作项（它们要取 CtlLock）。
    // 不先停的话，撤销持锁等不到已排队的工作项，解除映射之后工作项才取得锁并运行。
    RkgVidRtpmSuspend(Dev);
    RkgGpuRtpmSuspend(Dev, "start device failed");
    RkgLockAcquire(&Dev->CtlLock);
    GpuStartUnwindHwLocked(Dev, Status);             // GpuReleaseHwLocked 清 IrqConnected / Started
    RkgLockRelease(&Dev->CtlLock);
    Dev->PowerState = PrevPower;
    return GpuStartFailExit(Dev, Status);
  }
  (VOID)GpuThermalProbe(Dev);                         // 只读映射 TSADC 并核对自动采样（失败只记 'W'，不降频）
  (VOID)GpuDvfsStart(Dev);                            // 选档线程（GpuDvfs = 0 时也建，只为负载汇总与温控）
  GpuLog('I', "start device: OK (rk3588gpu %s: mmio %016llx/%x, %u interrupt resources, HwState %s, engine READY)",
         GPU_DRIVER_VERSION, Dev->RegsPhys.QuadPart, Dev->RegsLen, Dev->IrqCreated, GpuStateName(Dev->HwState));
  GpuLogPersist();
  RkgVidSnapshot(Dev, &Dev->Vid.Snap);               // 视频单元的只读快照（video.h）：只读 PMU 与 CRU，不访问 vdec0 窗口
  return STATUS_SUCCESS;
}

/* dispmprt.h 的 DXGKDDI_COLLECTDIAGNOSTICINFO（PASSIVE）：系统在 AddDevice、StartDevice 失败后调本 DDI，再建带驱动数据块的
   live dump（黑屏诊断类型 3 同样调用）。做法见 docs/kmd/diagnostics/etw/design.md 的"启动失败的诊断数据"。
   设备：入参给 PDO，结构里另给 hAdapter（AddDevice 回的 MiniportDeviceContext）。AddDevice 失败时没有上下文，
   hAdapter 为 NULL，此时只写两个字符串。驱动不解引用 PDO（那是 dxgkrnl 建的对象），只比 GPU_DEVICE.Pdo；
   接口里没有可以核对的 magic，PDO 是唯一能确认"这是自己的设备"的字段。
   数据块：日志环最后 min(BufferSizeIn, 16 KiB)。pBuffer 是分页内存，环的自旋锁下不能写它（0xD1），
   所以先读进非分页暂存区 Dev->DbgInfoStage，放锁与忙标志后再 RtlCopyMemory 出去——与 CollectDbgInfo 同一写法。
   只放日志原文：日志里只有驱动自己写的数字、状态与进程号，没有进程名以外的用户数据。 */
NTSTATUS APIENTRY
RkgDxgkCollectDiagnosticInfo (IN_CONST_PDEVICE_OBJECT PhysicalDeviceObject,
                              INOUT_PDXGKARG_COLLECTDIAGNOSTICINFO pCollectDiagnosticInfo)
{
  PGPU_DEVICE         Dev = NULL;
  RKG_DIAG_INFO_INPUT In;
  PCHAR               Stage;
  PCHAR               Temp = NULL;
  ULONG64             Total;
  ULONG64             From;
  ULONG64             Dropped = 0;
  ULONG               Want;
  ULONG               Copied = 0;
  KIRQL               Irql;
  BOOLEAN             Busy = FALSE;

  if (pCollectDiagnosticInfo == NULL) {
    GpuLog('E', "ddi: CollectDiagnosticInfo: pCollectDiagnosticInfo is NULL -> STATUS_INVALID_PARAMETER");
    return STATUS_INVALID_PARAMETER;
  }
  if (pCollectDiagnosticInfo->hAdapter != NULL && PhysicalDeviceObject != NULL) {
    PGPU_DEVICE C = (PGPU_DEVICE)pCollectDiagnosticInfo->hAdapter;

    if (C->Pdo == (PDEVICE_OBJECT)PhysicalDeviceObject) {
      Dev = C;
    } else {
      GpuLog('W', "ddi: CollectDiagnosticInfo: hAdapter %p has Pdo %p, incoming PDO %p: not this adapter, strings only",
             C, C->Pdo, PhysicalDeviceObject);
    }
  }

  RtlZeroMemory(&In, sizeof(In));
  In.Type = (uint32_t)pCollectDiagnosticInfo->Type;
  In.HasDevice = (Dev != NULL) ? 1u : 0u;
  In.Version = GPU_DRIVER_VERSION;
  if (Dev != NULL) {
    In.StartFailAt = Dev->StartFailAt;
    In.StartFailHit = Dev->StartFailHit ? 1u : 0u;
  }
  In.Status = (Dev != NULL) ? (int32_t)g_RkgStartFailStatus : 0;
  pCollectDiagnosticInfo->BucketingString[0] = 0;
  pCollectDiagnosticInfo->DescriptionString[0] = 0;
  (VOID)RkgDiagBucket(&In, pCollectDiagnosticInfo->BucketingString, RKG_DIAG_BUCKET_SIZE);
  (VOID)RkgDiagDescription(&In, pCollectDiagnosticInfo->DescriptionString, RKG_DIAG_DESCRIPTION_SIZE);

  pCollectDiagnosticInfo->BufferSizeOut = 0;
  if (Dev == NULL) {
    GpuLog('I', "ddi: CollectDiagnosticInfo type %u: no device, wrote 0 bytes", In.Type);
    return STATUS_SUCCESS;
  }
  if (pCollectDiagnosticInfo->pBuffer == NULL || pCollectDiagnosticInfo->BufferSizeIn == 0) {
    GpuLog('I', "ddi: CollectDiagnosticInfo type %u: no data block (pBuffer %p, BufferSizeIn %u), wrote 0 bytes",
           In.Type, pCollectDiagnosticInfo->pBuffer, pCollectDiagnosticInfo->BufferSizeIn);
    return STATUS_SUCCESS;
  }
  Irql = KeGetCurrentIrql();
  if (Irql > PASSIVE_LEVEL) {                        /* 头文件要求 PASSIVE，按可能在更高 IRQL 调防御：不碰分页 pBuffer */
    GpuLog('I', "ddi: CollectDiagnosticInfo type %u at irql %u: log not copied (paged pBuffer), wrote 0 bytes",
           In.Type, (ULONG)Irql);
    return STATUS_SUCCESS;
  }
  /* StartDevice 的失败出口已经释放共用暂存区（GpuStartFailExit），而系统是在 StartDevice 返回失败之后才调本 DDI。
     所以暂存区为空时临时分配一块同样大小的非分页缓冲，用完就放；PASSIVE 允许分配。 */
  Stage = Dev->DbgInfoStage;
  if (Stage == NULL) {
    Temp = (PCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, RKG_DIAG_LOG_MAX, GPU_POOL_TAG);
    if (Temp == NULL) {
      GpuLog('W', "ddi: CollectDiagnosticInfo type %u: cannot allocate a %u-byte staging buffer, wrote 0 bytes",
             In.Type, RKG_DIAG_LOG_MAX);
      return STATUS_SUCCESS;
    }
    Stage = Temp;
  }
  /* 用共用暂存区时与 CollectDbgInfo 共用忙标志：两次拷贝交错会让系统拿到半新半旧的日志。不等待、不分配。 */
  if (Temp == NULL && Dev->Eng != NULL && InterlockedCompareExchange(&Dev->Eng->DbgInfoBusy, 1, 0) != 0) {
    GpuLog('I', "ddi: CollectDiagnosticInfo type %u: staging buffer busy, wrote 0 bytes", In.Type);
    return STATUS_SUCCESS;
  }
  Busy = (BOOLEAN)(Temp == NULL && Dev->Eng != NULL);
  Want = RkgDiagCopyLength((uint32_t)pCollectDiagnosticInfo->BufferSizeIn);
  Total = GpuLogTotal();
  From = (Total > Want) ? Total - Want : 0;
  GpuLogRead(&From, Stage, Want, &Copied, &Dropped);       /* 锁下只写非分页暂存区 */
  RtlCopyMemory(pCollectDiagnosticInfo->pBuffer, Stage, Copied);   /* 已放锁：写分页 pBuffer 合法 */
  pCollectDiagnosticInfo->BufferSizeOut = Copied;
  if (Busy) {
    InterlockedExchange(&Dev->Eng->DbgInfoBusy, 0);
  }
  if (Temp != NULL) {
    ExFreePoolWithTag(Temp, GPU_POOL_TAG);
  }
  if (Want < pCollectDiagnosticInfo->BufferSizeIn) {
    GpuLog('I', "ddi: CollectDiagnosticInfo type %u: log tail truncated to %u of %u bytes (staging buffer limit)",
           In.Type, Want, pCollectDiagnosticInfo->BufferSizeIn);
  }
  GpuLog('I', "ddi: CollectDiagnosticInfo type %u: wrote %u bytes (buffer %u, ring tail %llu, dropped %llu)",
         In.Type, Copied, pCollectDiagnosticInfo->BufferSizeIn, From, Dropped);
  return STATUS_SUCCESS;
}

// ---- 按负载选档的周期线程（docs/kmd/power/dvfs/design.md 的"选档"与"负载统计"两节） ----------------------
// 每 50 ms 取一次负载（gpuload.h 的 GpuLoadSample，与负载统计入口同一组字段、同一把 GpuLoadLock），GpuDvfs = 1 时按 gpudvfs.h
// 的纯函数选档并交 GpuClockSetRuntime 换档；每 60 s 写一行 'I' 级负载汇总（格式与调度线程的负载汇总行相同；本线程接手
// 取样后由本线程写）。GpuDvfs = 0 时是固定档：不按负载调档，只在温度上限档低于上限档时换成温度上限档并随恢复
// 逐档升回上限档；没有温控降档时不换档，工具经 0xE06 设定的档不被覆盖。
// 同一循环每 50 ms 读一次 TSADC 的 GPU 通道，每 1 s 按 gputhermal.h 的纯函数调一次温度上限档；按负载的选档结果
// 不超过它（docs/kmd/power/thermal/README.md 的"降频与恢复"）。
//
// 与上电写频、复位、D3 的并发：换档全部经 GpuClockSetRuntime，它取 CtlLock 等待 0、核 HwState、拒绝 Tdr.Active 与
// RESETTING，并以等待 0 取 HwGate 共享；上电、下电、温断电与调度线程的复位持 CtlLock，TDR 复位持 HwGate 独占。D3 另把
// DvfsPauseEvent 置位，本线程整个跳过（不取样、不读 CRU、不读 TSADC）；StopDevice 与 RemoveDevice 先停掉线程（GpuDvfsStop
// 等它退出）再拆硬件。
_Function_class_(KSTART_ROUTINE)
static VOID GpuDvfsThreadMain (PVOID Context);

// 空上下文没有适配器可存计数；这些原因按驱动映像计数，其余计数归适配器。
static volatile LONG GpuThermalQiNoContext;
static volatile LONG GpuThermalPassiveNoContext;
static volatile LONG GpuThermalActiveNoContext;

static VOID
GpuThermalInterfaceNoOp (PVOID Context)
{
  UNREFERENCED_PARAMETER(Context);
}

_Function_class_(DEVICE_PASSIVE_COOLING)
static VOID
GpuThermalPassiveCooling (PVOID Context, ULONG Percentage)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  int         Clamped;
  CSF_U32     P;

  if (Dev == NULL) {
    if (InterlockedIncrement(&GpuThermalPassiveNoContext) == 1) {
      GpuLog('W', "thermal: PassiveCooling adapter %p percent %lu: null context, request ignored", Context, Percentage);
    }
    return;
  }
  P = GpuThermalOsPercent(Percentage, &Clamped);
  InterlockedExchange(&Dev->ThermalOsPercent, (LONG)P);
  if (Clamped && InterlockedIncrement(&Dev->ThermalOsClamped) == 1) {
    GpuLog('W', "thermal: PassiveCooling adapter %p percent %lu outside 0..100: clamped to %u", Dev, Percentage, P);
  }
}

_Function_class_(DEVICE_ACTIVE_COOLING)
static VOID
GpuThermalActiveCooling (PVOID Context, BOOLEAN Engaged)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  volatile LONG *Count = (Dev != NULL) ? &Dev->ThermalOsActiveCalls : &GpuThermalActiveNoContext;

  if (InterlockedIncrement(Count) == 1) {
    GpuLog('W', "thermal: ActiveCooling adapter %p Engaged %u: not an active cooling device, request ignored",
           Context, (ULONG)Engaged);
  }
}

_Use_decl_annotations_
NTSTATUS
GpuThermalProvideInterface (PGPU_DEVICE Dev, PQUERY_INTERFACE QueryInterface)
{
  GPU_THERMAL_QI_RESULT Check;
  PTHERMAL_COOLING_INTERFACE F;
  NTSTATUS St;
  volatile LONG *Count;

  if (Dev == NULL) {
    if (InterlockedIncrement(&GpuThermalQiNoContext) == 1) {
      GpuLog('W', "thermal: QueryInterface adapter %p version %u size %u, supported version %u size %u: null context "
             "-> 0x%08x", Dev, (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
             THERMAL_COOLING_INTERFACE_VERSION, (ULONG)sizeof(*F), STATUS_NOT_SUPPORTED);
    }
    return STATUS_NOT_SUPPORTED;
  }
  Check = GpuThermalQiCheck(QueryInterface->Version, QueryInterface->Size, QueryInterface->Interface != NULL,
                          THERMAL_COOLING_INTERFACE_VERSION, (CSF_U32)sizeof(*F));
  if (Check != GPU_THERMAL_QI_OK) {
    St = (Check == GPU_THERMAL_QI_VERSION) ? STATUS_NOT_SUPPORTED : STATUS_BUFFER_TOO_SMALL;
    Count = (Check == GPU_THERMAL_QI_VERSION) ? &Dev->ThermalQiVersion : &Dev->ThermalQiBuffer;
    if (InterlockedIncrement(Count) == 1) {
      GpuLog('W', "thermal: QueryInterface adapter %p buffer %p version %u size %u, supported version %u size %u: %s "
             "-> 0x%08x", Dev, QueryInterface->Interface, (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
             THERMAL_COOLING_INTERFACE_VERSION, (ULONG)sizeof(*F),
             (Check == GPU_THERMAL_QI_VERSION) ? "unsupported version" : "null or small buffer", St);
    }
    return St;
  }
  F = (PTHERMAL_COOLING_INTERFACE)QueryInterface->Interface;
  RtlZeroMemory(F, sizeof(*F));
  F->Size = (USHORT)sizeof(*F);
  F->Version = THERMAL_COOLING_INTERFACE_VERSION;
  F->Context = Dev;
  F->InterfaceReference = GpuThermalInterfaceNoOp;
  F->InterfaceDereference = GpuThermalInterfaceNoOp;
  F->Flags = ThermalDeviceFlagPassiveCooling;
  F->ActiveCooling = GpuThermalActiveCooling;
  F->PassiveCooling = GpuThermalPassiveCooling;
  return STATUS_SUCCESS;
}

// 温度（0.1 °C）打成 "85.1" / "-0.4" 这样的文本。负数取绝对值再分解，避免 -391 打成 "-39.-1"。
static PCSTR
GpuThermalTempText (LONG DeciC, PCHAR Buf, ULONG BufLen)
{
  LONG        T = DeciC;
  const char *Sign = "";

  if (T < 0) {
    Sign = "-";
    T = -T;
  }
  (VOID)RtlStringCchPrintfA(Buf, BufLen, "%s%ld.%ld", Sign, T / 10, T % 10);
  return Buf;
}

// 温控门限 Parameters\GpuThermalTripC 与固定档开关 GpuDvfs 在运行时重读：选档线程每 1 s（温度上限档的节拍）调一次，
// 值变了写一行 'I'，没变不写。判定同 StartDevice：GpuThermalTripC 没有这个值或类型不对取缺省 85、表外夹到 50～85
// 并在变了的那一行写出原始值；GpuDvfs 没有这个值或类型不对取缺省 1，非 0 归一为 1。参数键整个打不开时保持当前值
// （一次读不到不把测试中的门限改回缺省）。PASSIVE（选档线程）。
VOID
GpuThermalSwitchesRefresh (_In_ PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  NTSTATUS St;
  NTSTATUS TrSt = STATUS_OBJECT_NAME_NOT_FOUND;      // 没有这个值 = 缺省 85
  ULONG    TrReq = 0;
  ULONG    Dvfs = 1;                                // 没有这个值或读不出来 = 缺省 1（按负载选档）
  ULONG    NewTrip;
  ULONG    NewDvfs;
  int      Bad = 0;

  if (Dev == NULL) {
    return;
  }
  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (!NT_SUCCESS(St)) {
    return;                                          // 键整个打不开就保持当前值
  }
  TrSt = GpuRegQueryULong(Key, L"GpuThermalTripC", &TrReq);
  (VOID)GpuRegQueryULong(Key, L"GpuDvfs", &Dvfs);
  ZwClose(Key);
  NewTrip = GpuThermalTripPick(NT_SUCCESS(TrSt), TrReq, &Bad);
  if (NewTrip != Dev->ThermalTripC) {
    GpuLog('I', "thermal: GpuThermalTripC %lu -> %lu C (Parameters\\GpuThermalTripC raw 0x%lx%s)%s", Dev->ThermalTripC,
           NewTrip, TrReq, Bad ? ", outside 50..85, clamped" : "",
           (TrSt == STATUS_OBJECT_TYPE_MISMATCH) ? "; not a REG_DWORD, using the default" : "");
    Dev->ThermalTripC = NewTrip;
  }
  NewDvfs = (Dvfs != 0) ? 1u : 0u;
  if (NewDvfs != Dev->GpuDvfs) {
    GpuLog('I', "thermal: GpuDvfs %lu -> %lu (%s); the governor reads the thermal switches again every 1 s, no GPU device "
           "restart needed", Dev->GpuDvfs, NewDvfs, (NewDvfs != 0) ? "pick the clock from the load" : "stay at one tier");
    Dev->GpuDvfs = NewDvfs;
  }
}

_Function_class_(KSTART_ROUTINE)
static VOID
GpuDvfsThreadMain (PVOID Context)
{
  PGPU_DEVICE   Dev = (PGPU_DEVICE)Context;
  LARGE_INTEGER Timeout;
  ULONG64       SwitchDue = 0;                       // 下一次重读温控门限与固定档的时刻（100 ns）

  GpuLog('I', "dvfs: thread started (GpuDvfs %lu, upper %lu MHz, stable power %u)", Dev->GpuDvfs, Dev->GpuClockLimitMhz,
         Dev->StablePower ? 1u : 0u);
  for (;;) {
    uint64_t Busy100ns;
    uint64_t Total100ns;
    uint32_t Percent;
    uint32_t Changes;
    uint32_t BusyNow;
    uint64_t Now;
    KIRQL    Irql;
    CSF_U32  Target;

    Timeout.QuadPart = -10000LL * (LONGLONG)GPU_DVFS_PERIOD_MS;    // 50 ms
    if (KeWaitForSingleObject(&Dev->DvfsStopEvent, Executive, KernelMode, FALSE, &Timeout) == STATUS_WAIT_0) {
      break;
    }
    if (KeReadStateEvent(&Dev->DvfsPauseEvent) != 0) {
      continue;                                      // D3 或关机：不取样、不读 CRU
    }
    Now = GpuNow100ns();
    KeAcquireSpinLock(&Dev->GpuLoadLock, &Irql);
    GpuLoadSample(&Dev->GpuLoad, Now, &Busy100ns, &Total100ns, &Percent, &Changes);
    BusyNow = Dev->GpuLoad.Busy;
    KeReleaseSpinLock(&Dev->GpuLoadLock, Irql);

    // 每 50 ms 的取样各自清零，所以 60 s 汇总要在这里累加：忙时间、总时间与变化次数按窗口相加。
    Dev->DvfsSumBusy100ns += Busy100ns;
    Dev->DvfsSumTotal100ns += Total100ns;
    Dev->DvfsSumChanges += Changes;

    // 每 60 s 一行汇总。内容与调度线程的负载汇总行相同：这段时间的忙时间、总时间、忙比例、忙 / 闲变化次数与当前状态。
    if (Now >= Dev->DvfsLogDue) {
      GpuLog('I', "load: busy %llu us of %llu us (%u%%), %u busy/idle change(s) in %u s, now %s",
             Dev->DvfsSumBusy100ns / 10, Dev->DvfsSumTotal100ns / 10,
             GpuLoadPercent(Dev->DvfsSumBusy100ns, Dev->DvfsSumTotal100ns), (uint32_t)Dev->DvfsSumChanges,
             GPU_LOAD_LOG_MS / 1000u, (BusyNow != 0) ? "busy" : "idle");
      Dev->DvfsSumBusy100ns = 0;
      Dev->DvfsSumTotal100ns = 0;
      Dev->DvfsSumChanges = 0;
      Dev->DvfsLogDue = Now + (ULONG64)GPU_LOAD_LOG_100NS;
    }

    // 温控门限与固定档开关每 1 s 重读一次（改后不重启 GPU 设备）：读到的新值在本次迭代的温度上限档与选档里就生效。
    if (Now >= SwitchDue) {
      SwitchDue = Now + GPU_THERMAL_PERIOD_100NS;
      GpuThermalSwitchesRefresh(Dev);
    }

    // 每 50 ms 读一次 GPU 通道的温度，每 1 s 用最新读数调一次温度上限档。码值不在 215～395 时本周期不调档：
    // 计数，第一次写一行 'W'，此后每 1000 次写一行 'D'（同一原因只在第一次写出，之后只计数）。
    if (Dev->ThermalReady) {
      CSF_U32 Code = GpuThermalReadCode(Dev);
      int     DeciC = 0;
      int     Valid = GpuThermalCodeValid(Code);

      if (Valid) {
        DeciC = GpuThermalCodeToDeciC(Code);
      } else {
        LONG N = InterlockedIncrement(&Dev->ThermalInvalid);

        if (N == 1) {
          GpuLog('W', "thermal: TSADC DATA(%u) code 0x%03lx outside 215..395: invalid reading, thermal cap stays at %ld MHz "
                 "(counted; logged once and every 1000)", TSADC_GPU_CHAN, Code, Dev->ThermalCapMhz);
        } else if ((N % 1000) == 0) {
          GpuLog('D', "thermal: %ld invalid TSADC readings so far (last code 0x%03lx)", N, Code);
        }
      }
      Dev->ThermalTempDeciC = Valid ? (LONG)DeciC : 0;   // 无效读数按读温度失败处理：报告 0，下一次有效读数恢复

      if (Now >= Dev->ThermalDue) {
        CSF_U32 Cap = (CSF_U32)Dev->ThermalCapMhz;

        Dev->ThermalDue = Now + GPU_THERMAL_PERIOD_100NS;
        if (Valid) {
          CSF_U32 NewCap = GpuThermalStep(Cap, DeciC, Dev->ThermalTripC, Dev->GpuClockLimitMhz);

          if (NewCap != Cap) {
            char Txt[24];

            GpuLog('I', "thermal: GPU %s C, trip %lu C: thermal cap %lu -> %lu MHz (%s)", GpuThermalTempText(DeciC, Txt, sizeof(Txt)),
                   Dev->ThermalTripC, Cap, NewCap, (NewCap < Cap) ? "step down" : "step up");
            Dev->ThermalCapMhz = (LONG)NewCap;
          }
        }
      }
    }

    if (Dev->GpuClockStopped) {
      continue;                                      // 上一次换档读回不一致：本次加载不再调档（'E' 行已写）
    }
    {
      // CPLL 核对不过时上限压到 594：否则每 50 ms 都请求 750、被 GpuClockSetRuntime 退回 594 并写一次寄存器。
      // 标志在每次上电的 P1 与运行中的 750 切换里更新；CPLL 恢复后下一次上电才回到 750。
      CSF_U32 Upper  = Dev->GpuClockLimitMhz;
      CSF_U32 OsPercent;
      CSF_U32 OsCap;
      CSF_U32 Cap;
      int     Forced = Dev->ThermalForced ? 1 : 0;   // 固定档的温控强制标志：只有下面的固定档分支会改它

      if (Dev->GpuClockCpllBad && Upper > GPU_CLK_CPLL_FALLBACK_MHZ) {
        Upper = GPU_CLK_CPLL_FALLBACK_MHZ;
      }
      OsPercent = (CSF_U32)InterlockedCompareExchange(&Dev->ThermalOsPercent, 0, 0);
      OsCap = GpuThermalOsCap(OsPercent, Upper);
      // 两次百分比均为 100 时，仅有效硬件上限变化不新增 Windows 温控日志。
      if (OsCap != (CSF_U32)Dev->ThermalOsCapMhz && (OsPercent != 100u || Dev->ThermalOsLastPercent != 100)) {
        GpuLog('I', "thermal: Windows passive cooling %u%%: cap %ld -> %u MHz (upper %u MHz)",
               OsPercent, Dev->ThermalOsCapMhz, OsCap, Upper);
      } else if (OsPercent != (CSF_U32)Dev->ThermalOsLastPercent) {
        GpuLog('D', "thermal: Windows passive cooling %ld%% -> %u%%: cap %u MHz (upper %u MHz)",
               Dev->ThermalOsLastPercent, OsPercent, OsCap, Upper);
      }
      Dev->ThermalOsCapMhz = (LONG)OsCap;
      Dev->ThermalOsLastPercent = (LONG)OsPercent;
      Cap = ((CSF_U32)Dev->ThermalCapMhz < OsCap) ? (CSF_U32)Dev->ThermalCapMhz : OsCap;
      if (Dev->GpuDvfs == 0 && !Dev->StablePower) {
        // 固定档：合成温控上限档低于上限档时换档并置标志，两个限制恢复到上限档后清标志；两者相等且没有标志时
        // 不换档，工具经 0xE06 设定的档不被覆盖。恢复的终点是工具设定的那一档，没有设定时是上限档。
        Target = GpuDvfsFixedPick(Dev->GpuClockMhz, Upper, Cap, Forced,
                                  (CSF_U32)InterlockedCompareExchange(&Dev->GpuClockToolMhz, 0, 0), &Forced);
      } else {
        // 按负载选档；稳定功耗状态固定上限档；工具经 0xE06 设定过档时范围收成那一档。结果都夹到合成温控上限档。
        Target = GpuDvfsPick(Dev->GpuClockMhz, Busy100ns, Total100ns, Upper, Cap,
                             (Dev->StablePower != 0) ? 1 : 0, (CSF_U32)Dev->GpuClockToolMhz);
      }
      // 锁、状态闸门、复位互斥、拒因与 'D' 级换档日志都在 GpuClockSetRuntime 里。换档失败时标志不变，下个周期重试。
      if (Target == Dev->GpuClockMhz || NT_SUCCESS(GpuClockSetRuntime(Dev, Target, NULL, NULL, NULL))) {
        Dev->ThermalForced = (BOOLEAN)(Forced != 0);
      }
    }
  }
  GpuLog('I', "dvfs: thread exiting (GpuDvfs %lu, current %lu MHz)", Dev->GpuDvfs, Dev->GpuClockMhz);
}

// 建线程并把负载累计从这一刻按闲起算（与调度线程启动时的起点同口径）。失败只记 'W'：没有线程时行为等于固定档。
static NTSTATUS
GpuDvfsStart (PGPU_DEVICE Dev)
{
  OBJECT_ATTRIBUTES Oa;
  HANDLE            Handle;
  PKTHREAD          Thread = NULL;
  NTSTATUS          St;
  KIRQL             Irql;

  if (Dev->DvfsThread != NULL) {
    return STATUS_SUCCESS;
  }
  KeClearEvent(&Dev->DvfsStopEvent);
  KeClearEvent(&Dev->DvfsPauseEvent);
  KeAcquireSpinLock(&Dev->GpuLoadLock, &Irql);
  RtlZeroMemory(&Dev->GpuLoad, sizeof(Dev->GpuLoad));
  GpuLoadBegin(&Dev->GpuLoad, GpuNow100ns());
  KeReleaseSpinLock(&Dev->GpuLoadLock, Irql);
  Dev->DvfsLogDue = GpuNow100ns() + (ULONG64)GPU_LOAD_LOG_100NS;
  Dev->DvfsSumBusy100ns = 0;
  Dev->DvfsSumTotal100ns = 0;
  Dev->DvfsSumChanges = 0;
  // 温度上限档从注册表的上限档起算（等于没有温控限制），第一次调整在 50 ms 后，温控强制标志随之清零。
  // 温度与无效读数计数在每次起线程时清零：没有线程的一段时间（D3、StopDevice 之后）没有读数。
  Dev->ThermalCapMhz = (LONG)GpuDvfsTierAtMost(Dev->GpuClockLimitMhz);
  Dev->ThermalForced = FALSE;
  Dev->ThermalTempDeciC = 0;
  Dev->ThermalInvalid = 0;
  Dev->ThermalDue = GpuNow100ns();
  // 回调可在 StartDevice 前或停止期间到达，重建线程只重置日志档位，不清百分比。
  Dev->ThermalOsCapMhz = (LONG)GpuDvfsTierAtMost(
      (Dev->GpuClockCpllBad && Dev->GpuClockLimitMhz > GPU_CLK_CPLL_FALLBACK_MHZ) ?
      GPU_CLK_CPLL_FALLBACK_MHZ : Dev->GpuClockLimitMhz);

  InitializeObjectAttributes(&Oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
  St = PsCreateSystemThread(&Handle, THREAD_ALL_ACCESS, &Oa, NULL, NULL, GpuDvfsThreadMain, Dev);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "dvfs: PsCreateSystemThread failed 0x%08x: staying at %lu MHz, no load summary", St, Dev->GpuClockMhz);
    return St;
  }
  St = ObReferenceObjectByHandle(Handle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&Thread, NULL);
  if (!NT_SUCCESS(St)) {
    // 拿不到线程对象：线程已经在跑。置退出事件后用句柄等它退出再关句柄（不等的话调用方随后拆硬件，线程还在用 Dev）
    KeSetEvent(&Dev->DvfsStopEvent, IO_NO_INCREMENT, FALSE);
    (VOID)ZwWaitForSingleObject(Handle, FALSE, NULL);
    ZwClose(Handle);
    GpuLog('W', "dvfs: ObReferenceObjectByHandle(thread) failed 0x%08x (thread stopped and waited for)", St);
    return St;
  }
  ZwClose(Handle);
  Dev->DvfsThread = Thread;
  return STATUS_SUCCESS;
}

// 停线程并等它退出。StopDevice 与 RemoveDevice 在拆硬件之前调，此后 Dev 可以安全释放。
static VOID
GpuDvfsStop (PGPU_DEVICE Dev)
{
  if (Dev->DvfsThread == NULL) {
    return;
  }
  KeSetEvent(&Dev->DvfsStopEvent, IO_NO_INCREMENT, FALSE);
  (VOID)KeWaitForSingleObject(Dev->DvfsThread, Executive, KernelMode, FALSE, NULL);
  ObDereferenceObject(Dev->DvfsThread);
  Dev->DvfsThread = NULL;
  GpuLog('I', "dvfs: thread stopped");
}

// D3 / 关机：只置位，不等待。随后调用方持 CtlLock 拆硬件；线程若正持着 CtlLock 换档，CtlLock 的获取会等它写完，因此
// 不会与下电并发。
static VOID
GpuDvfsPause (PGPU_DEVICE Dev)
{
  if (Dev->DvfsThread == NULL) {
    return;
  }
  KeSetEvent(&Dev->DvfsPauseEvent, IO_NO_INCREMENT, FALSE);
}

// D0：先把负载累计清零（D3 期间没有门铃与 GLB_IDLE，留着的起点会把整段睡眠算进某一侧），再让线程继续。
static VOID
GpuDvfsResume (PGPU_DEVICE Dev)
{
  KIRQL Irql;

  if (Dev->DvfsThread == NULL) {
    return;
  }
  KeAcquireSpinLock(&Dev->GpuLoadLock, &Irql);
  RtlZeroMemory(&Dev->GpuLoad, sizeof(Dev->GpuLoad));
  GpuLoadBegin(&Dev->GpuLoad, GpuNow100ns());
  KeReleaseSpinLock(&Dev->GpuLoadLock, Irql);
  Dev->DvfsLogDue = GpuNow100ns() + (ULONG64)GPU_LOAD_LOG_100NS;
  Dev->DvfsSumBusy100ns = 0;
  Dev->DvfsSumTotal100ns = 0;
  Dev->DvfsSumChanges = 0;
  KeClearEvent(&Dev->DvfsPauseEvent);
}

/* dispmprt.h 的 DXGKDDI_STOP_DEVICE（PASSIVE）：引擎强停 → GpuQuiesce → 放池、解映射；与 SetPowerState(D3, Shutdown*)
   共用"CtlLock 5 s 超时、幂等、容忍式落盘"的拆除。 */
NTSTATUS
RkgDxgkStopDevice (IN_CONST_PVOID MiniportDeviceContext)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_STOP_DEVICE);
  GpuDvfsStop(Dev);                                    // 先停选档线程，再拆硬件（线程在 CtlLock 下才换档）
  // CPU 事件的置位工作项：置停止中、等在跑或排队的那一个返回、反初始化并释放。之后的 RkgCpuEvPost 只计数不排队，
  // 所以下面数链上剩余对象时不会再有人动它。停止之前不持 Dev->CpuEv.Lock（工作项要取它）。
  RkgCpuevStopDev(Dev);
  // 系统在适配器停止时销毁全部 KMD CPU 事件对象（DestroyCpuEvent 只有 DXGADAPTERSYNCOBJECT::Stop 一个调用点），
  // 所以正常路径上 StopDevice 之前链已空。链非空说明还有对象没销毁：不在这里释放，系统随后代为销毁；写出个数。
  {
    ULONG Left = RkgCpuevCount(Dev);

    if (Left != 0) {
      GpuLog('I', "cpu event: %lu objects still registered at stop device (the OS destroys them afterwards)", Left);
    }
  }
  // 共享后备存储的链：正常路径上分配都已销毁、链为空；还有节点时摘下释放并逐个写 'W'（不碰分配对象）。
  RkgBstorStopDev(Dev, "stop device");
  RkgDiagLogCounters(Dev, "stop device");            // DDI/QAI 计数表（只打非零项；含本次 StopDevice）
  // 系统在适配器拆除时先用条目数 0、CPU 指针为空解除调度日志缓冲，这一步早于 StopDevice，缓冲随即释放。指针还在说明解除
  // 没有发生：下面的拆除里组解绑仍会写条目，写到系统已释放的内存上，所以这里同样清掉并写明原因。指针已空时什么都不写。
  {
    RKG_HWQ_SCHED_LOG_BOUND Old;

    if (RkgHwqSchedLogRelease(RkgEng(Dev), &Old) != FALSE) {
      GpuLog('W', "hwq: scheduling log buffer still bound at stop device on adapter %p: entries %u, CPU %llx GPU %llx, "
             "interrupt entry %u (the system did not release it first); cleared, no further entries are written",
             Dev, Old.Entries, Old.CpuVa, Old.GpuVa, Old.InterruptEntry);
    }
  }
  GpuShutdownTeardown(Dev, "stop device", TRUE);
  if (Dev->DbgInfoStage != NULL) {              // 与 StartDevice 的分配对称（RemoveDevice 兜底再查一次）
    ExFreePoolWithTag(Dev->DbgInfoStage, GPU_POOL_TAG);
    Dev->DbgInfoStage = NULL;
  }
  return STATUS_SUCCESS;
}

/* dispmprt.h 的 DXGKDDI_REMOVE_DEVICE（PASSIVE）：引擎上下文兜底拆除并释放（RkgEngineCleanup）、残留的设备与上下文簿记
   （dxgkrnl 应已全部销毁）、映射兜底、日志存注册表并关文件、释放 GPU_DEVICE。
   入口先调 RkgTdrAbandon（TDR 未重启、也没有经过 StopDevice 时：引擎由 RESETTING 收回成 LOST、清 Tdr.Active）；
   正常路径上 StopDevice 已清过，这里是空操作。 */
NTSTATUS
RkgDxgkRemoveDevice (IN_CONST_PVOID MiniportDeviceContext)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  ULONG       Left = 0;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_REMOVE_DEVICE);
  GpuLog('I', "remove device: adapter %p, HwState %s", Dev, GpuStateName(Dev->HwState));
  RkgTdrAbandon(Dev, "remove device");               // TDR 未重启、也没有经过 StopDevice 时收回引擎状态
  GpuDvfsStop(Dev);                                  // 兜底（正常路径 StopDevice 已停）；此后 Dev 可以释放
  // CPU 事件的置位工作项：正常路径 StopDevice 已等完并释放，这里是空操作；没有经过 StopDevice 时在这里等，之后才能释放 Dev。
  RkgCpuevStopDev(Dev);
  RkgBstorStopDev(Dev, "remove device");             // 兜底：正常路径 StopDevice 已排空，这里是空操作；Dev 随后释放
  if (Dev->Regs != NULL || Dev->Pmu != NULL || Dev->Cru != NULL || Dev->Pool.Va != NULL) {
    GpuShutdownTeardown(Dev, "remove device (no StopDevice before)", TRUE);   // 兜底：正常路径上 StopDevice 已做
  }
  RkgDispDestroy(Dev);                               // 兜底释放显示上下文与映射；StopDevice 已释放时是空操作
  RkgRetireSuspendAbandon(Dev);
  RkgPagingPtLocksDrain(Dev, "remove device");        // 兜底（正常路径 StopDevice 已核对过归零）
  RkgPgOwnClose(Dev);                                // 兜底：正常路径 StopDevice 已释放，这里是空操作
  RkgEngineCleanup(Dev);
  while (!IsListEmpty(&Dev->DevList)) {              // 不加锁：dxgkrnl 保证此时没有并发 DDI
    PRKG_DEVICE D = CONTAINING_RECORD(RemoveHeadList(&Dev->DevList), RKG_DEVICE, Link);
    D->Magic = 0;
    ExFreePoolWithTag(D, RKG_POOL_TAG);
    Left++;
  }
  GpuLog(Left ? 'W' : 'I', "remove device: done (%lu device object(s) were still open)", Left);
  GpuLogPersistIfOpen();
  GpuLogSaveToRegistry();
  GpuLogClose(FALSE);                                // 线程等不到退出时保留引用与文件，卸载时再收
  if (Dev->DbgInfoStage != NULL) {              // 兜底（正常路径 StopDevice 已释放，这里是空操作）
    ExFreePoolWithTag(Dev->DbgInfoStage, GPU_POOL_TAG);
    Dev->DbgInfoStage = NULL;
  }
  ExFreePoolWithTag(Dev, GPU_POOL_TAG);
  return STATUS_SUCCESS;
}

/* dispmprt.h 的 DXGKDDI_UNLOAD（PASSIVE，VOID）：只做日志收尾。 */
VOID
RkgDxgkUnload (VOID)
{
  GpuLog('I', "rk3588gpu %s unloading", GPU_DRIVER_VERSION);
  /* 注销自己的 ETW provider。Unload 是 PASSIVE，满足 EtwUnregister 的要求；放在关日志之前，
     这样注销那一行也落盘。 */
  RkgEtwUninit();
  GpuLogPersistIfOpen();
  GpuLogClose(TRUE);                                 // 映像卸下之前等到落盘线程退出
}

/* dispmprt.h 的 DXGKDDI_RESET_DEVICE（VOID，头文件没有 IRQL 注记——系统在蓝屏或休眠前调用，可能在高 IRQL、中断已关）。
   本函数只计数：头文件返回 VOID，且这个时机不能等锁或睡眠；显示上下文不在时没有显示状态要恢复。
   计数用 Interlocked，任意 IRQL 安全；不写日志（GpuLogWrite 只到 DISPATCH）。 */
VOID
RkgDxgkResetDevice (IN_CONST_PVOID MiniportDeviceContext)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_RESET_DEVICE);
  }
}

/* dispmprt.h 的 DXGKDDI_SET_POWER_STATE（PASSIVE）：只处理 DISPLAY_ADAPTER_HW_ID，子设备（显示器）的请求交显示代码。
   D0：GpuAdapterPowerUpLocked（温重启或冷 bringup，冷 bringup 从镜像副本重装、不做文件 I/O），之后显示恢复。期间日志只写已开的
   文件（恢复时存储栈可能尚未回到 D0），结束后补落一次。
   D1/D2/D3 睡眠与休眠：先按停止设备的顺序关目标 2 的输出（RkgDispDpOutputStop，不写 DPCD D3、不发 AUX），再
   GpuAdapterPowerDownLocked（温断电或冷拆除；开关 WarmPower 由注册表给）。D1/D2 按 D3 处理（SoC 没有中间态）。
   回到 D0 不自动重新点亮目标 2：显示恢复入口只接管两个 HDMI 口，目标 2 等下一次含它的提交。
   D3 + 关机系 ActionType：与 StopDevice 共用 5 s 超时、幂等、容忍式落盘的拆除（GpuShutdownTeardown）；镜像副本同样保留
   （快速启动时关机之后可能接 D0）。MMIO/PMU/CRU 映射在 D3 保留。电源循环测试（RkgPowerCycleTest）调同样两份编排。 */
NTSTATUS
RkgDxgkSetPowerState (IN_CONST_PVOID MiniportDeviceContext, IN_ULONG DeviceUid, IN_DEVICE_POWER_STATE DevicePowerState,
                      IN_POWER_ACTION ActionType)
{
  PGPU_DEVICE    Dev = (PGPU_DEVICE)MiniportDeviceContext;
  GPU_PWR_RESULT R;
  BOOLEAN        DpOff;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_SET_POWER_STATE);
  GpuLog('I', "power: uid 0x%x -> D%d (action %d), from D%d, HwState %s, engine %ld", DeviceUid, (int)DevicePowerState - 1,
         (int)ActionType, (int)Dev->PowerState - 1, GpuStateName(Dev->HwState), (Dev->Eng != NULL) ? RkgEng(Dev)->State : -1);
  if (DeviceUid != DISPLAY_ADAPTER_HW_ID) {
    // 子设备（显示器）的电源请求进显示代码，D3 关这个口的输出、D0 唤醒（driver/dispout_child.c 的 RkgDispChildPower）。
    // 这里不拿 CtlLock：那条路径要拿 Disp->Lock 写显示寄存器，不能持 Disp->Lock 再拿 CtlLock，也不该让显示器关闭等 GPU 的拆除锁。
    RkgDispChildPower(Dev, DeviceUid, DevicePowerState);
    return STATUS_SUCCESS;                           // 没有其它子设备
  }

  if (DevicePowerState == PowerDeviceD0) {
    if (Dev->Regs == NULL) {
      GpuLog('W', "power: D0 before StartDevice mapped the GPU: nothing to do");
      Dev->PowerState = PowerDeviceD0;
      return STATUS_SUCCESS;
    }
    GpuLogSetNoOpen(TRUE);
    RkgLockAcquire(&Dev->CtlLock);
    GpuAdapterPowerUpLocked(Dev, "power D0", Dev->WarmPower, FALSE, &R);
    RkgLockRelease(&Dev->CtlLock);
    // 显示恢复入口。与 GPU 部分是否成功无关：固件可能把第一个口改回自己的帧缓冲、把第二个口关掉。它不拿 CtlLock，
    // 按显示器电源的并发规则持 Disp->Lock；日志仍只写已开的文件。
    RkgDispAdapterPowerUp(Dev, "power D0");
    GpuLogSetNoOpen(FALSE);
    GpuLogPersistIfOpen();
    if (NT_SUCCESS(R.Status)) {
      Dev->PowerState = PowerDeviceD0;
    }
    return R.Status;
  }

  // 离开 D0 之前先让回 D0 推迟的显示点亮停手：此后它不再取引用、不再写显示寄存器，正在恢复的那一次等它做完（停在
  //   DxgkCbSetPowerComponentActive 里时最多等 4 s，见 RkgDispPwrAdapterDown）。睡眠与关机两支都要：关机之后也可能
  //   接 D0（快速启动）。
  RkgDispPwrAdapterDown(Dev);
  if (ActionType == PowerActionShutdown || ActionType == PowerActionShutdownReset || ActionType == PowerActionShutdownOff) {
    GpuDvfsPause(Dev);                               // 只置位；线程若正在换档，CtlLock 的获取会等它写完
    GpuShutdownTeardown(Dev, "shutdown", FALSE);
  } else {
    // 离开 D0 时目标 2 关输出：面板不应在适配器断电后仍由本驱动的视频流与链路驱动。顺序与停止设备相同，不持 CtlLock
    // （显示一侧拿 Disp->Lock，且永不反过来拿 CtlLock），不写 DPCD D3、不发 AUX。Disp 为 NULL 时入口自己返回。
    DpOff = RkgDispDpOutputStop(Dev->Disp, "adapter D3");
    GpuLog('I', "power D3: target 2 output %s before the adapter goes down", DpOff ? "stopped" : "was not on");
    // 运行时电源的工作项先停（它要取 CtlLock，因此在取锁之前等它退出）；之后的下电链对由运行时电源关着的单元本来
    //   就不做任何事，重同步在 GpuAdapterPowerDownLocked 里做
    RkgVidRtpmSuspend(Dev);
    RkgGpuRtpmSuspend(Dev, "power D3");              // 整个 GPU 在 F1 时先同步温重启回 F0，D3 编排按"硬件在运行"走
    RkgLockAcquire(&Dev->CtlLock);
    GpuAdapterPowerDownLocked(Dev, "power D3", (ULONG)ActionType, Dev->WarmPower, FALSE, &R);
    RkgLockRelease(&Dev->CtlLock);
    // 显示在 D0 由 RkgDispAdapterPowerUp 按读回重新接管；目标 2 不在其中，等下一次含它的提交按新模式完整点亮。
    GpuLog('I', "power D3: adapter went through D3, the display is re-taken over at the next D0");
    GpuLogPersistIfOpen();                           // 关机/睡眠路径上不新开文件
    GpuLogSaveToRegistry();
  }
  Dev->PowerState = DevicePowerState;
  return STATUS_SUCCESS;
}
