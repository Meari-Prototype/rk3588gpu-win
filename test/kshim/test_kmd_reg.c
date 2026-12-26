// test_kmd_reg.c：注册表开关的读取位置（log.c 的 GpuRegOpenParameters / GpuRegOpenPersistentState /
//   GpuRegQueryULongSwitch / GpuRegWriteStateULong / GpuRegWriteStateBinary / GpuLogSaveToRegistry）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 驱动经 IoOpenDriverRegistryKey 由系统给出两处键的位置：参数键（DriverRegKeyParameters，驱动包 INF 写的只读缺省值）
// 与持久状态键（DriverRegKeyPersistentState，驱动运行时写回的值）。主机上没有真实的键，kmd_stub.c 按类型给内存表
// （KmdReg* 接口），缺省两条都打不开。GpuLogInit 交出驱动对象之后这些助手才能取键，所以在 main 里先调一次。
//
// 核对五件事：
//   1. 两个键都打不开时（驱动包没有写值、系统也不给持久状态）：读回"没有这个值"并按缺省值走，写回失败。
//   2. 参数键与持久状态键都有、只有一边、都没有时读到哪个值：持久状态里的值（一次性开关写回的撤销值）只在参数键仍是
//      2 时优先；参数键是别的值或没有这个值时它已过期，被删掉、改读参数键。用四个开发板上真实存在的开关名
//      （HwSch、VideoEnable、Mpo 与 SavedLog），不另造名字。
//   3. 写回（GpuRegWriteStateULong）只落持久状态键：参数键里的值不动，写回之后读开关读到写回的值。
//   4. SavedLog 经 GpuRegWriteStateBinary 落持久状态键；参数键里不出现它。
//   5. 一次性开关的整个来回：开发板上上板运行器只改参数键——组首写 HwSch = 2、组末改回原值
//      0，下一批再写 2。撤销值不过期的话，持久状态里那个写回的 0 一直压着参数键，第二次写 2 与之后写 1 都读成 0。
//   10. HwFlipQueue（feature.c）：DriverEntry 只取值（RkgHwfqLoadValue(NULL, &Value)），与两个出参都给时读到的一样，
//      挂表判定 RkgHwfqCalcHook 只在归一后为 1 时挂。
//   6. StartDevice 读的 StartLeftoverHardReset（device.c GpuReadStartLeftoverSwitch）：键打不开、没有这个值都是 1
//      （维护者 2026-12-07 批准的缺省），写 0 是 0，非 0 归一为 1；开着时写一行启动日志，关着时不记。
//   7. StartFailAt（device.c GpuReadStartFailAt）与本次开机的标记：上一次开机留下的值在本次开机第一次 StartDevice 被
//      忽略，同一次开机内再写值并重启 GPU 设备照常注入；换 BootId（下一次开机）后残留又被忽略。TdrSoftResetFail 用同一套
//      开机标记（TdrSoftResetFailBoot）：读一次重新给一次`值 2 的那一次挂起确认丢失`的机会（TdrSoftResetFailUsed 清 0）。
#include "kmd_test.h"
#include "hwq.h"          // RkgHwSchReadSwitch / RkgHwSchLoadValue：DriverEntry 读 HwSch 的那一段（feature.c）
#include "dispout_vrr.h"  // RkgDispVrrSwitchValue：Parameters\Vrr 归一取值（feature.c）
#include "dispout_hwfq.h" // RkgHwfqCalcHook：DriverEntry 按 HwFlipQueue 的取值挂五个 DDI 的判定
#include "../../driver/video.h"  // RkgVidRtpmSwitchRead：Parameters\VideoRtpm 缺省 2（video_hw.c）；驱动的那一份：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
extern KUSER_SHARED_DATA ki_user_shared_data;   // kshim_sched.c：wdm.h 的 SharedUserData 指向它，BootId 由用例改
#include <stdio.h>
#include <string.h>

// GpuLogInit 要的服务键路径，与 DriverEntry 收到的是同一形态；主机上没有这个键，GpuLogInit 只留副本、不打开它。
static const WCHAR g_SvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

// 读一个开关，把状态与取值一起回给调用者；读失败时取值应为 0（驱动按缺省值走）。
static ULONG ReadSwitch(PCWSTR Name, NTSTATUS *St)
{
  ULONG Value = 0xDEADBEEFu;

  *St = GpuRegQueryULongSwitch(Name, &Value);
  return Value;
}

// ---- 1. 两个键都打不开：缺省值 ---------------------------------------------------------------
static VOID TestNoKeys(VOID)
{
  HANDLE   Key = (HANDLE)(ULONG_PTR)0x1;   // 非空：核对打开失败时被清成 NULL
  NTSTATUS St;
  ULONG    Value;
  NTSTATUS OpenSt;
  NTSTATUS SetSt;
  NTSTATUS FlushSt;

  KmdCaseBegin("registry: no keys");
  // 缺省两张表都打不开（KmdRegEnable 没调）
  St = GpuRegOpenParameters(KEY_READ, &Key);
  KCHECK(!NT_SUCCESS(St) && Key == NULL,
    "GpuRegOpenParameters with no key openable: status 0x%08lx, handle %p (want a failure and NULL)", (ULONG)St, Key);
  St = GpuRegOpenPersistentState(KEY_SET_VALUE, &Key);
  KCHECK(!NT_SUCCESS(St) && Key == NULL,
    "GpuRegOpenPersistentState with no key openable: status 0x%08lx, handle %p (want a failure and NULL)", (ULONG)St, Key);

  Value = ReadSwitch(L"HwSch", &St);
  KCHECK(St == STATUS_OBJECT_NAME_NOT_FOUND && Value == 0,
    "GpuRegQueryULongSwitch with no key openable: status 0x%08lx, value %lu (want STATUS_OBJECT_NAME_NOT_FOUND and 0)",
    (ULONG)St, Value);

  KCHECK(GpuRegWriteStateULong(L"HwSch", 0, &OpenSt, &SetSt, &FlushSt) == FALSE,
    "GpuRegWriteStateULong with no key openable returns FALSE: open 0x%08lx, set 0x%08lx, flush 0x%08lx",
    (ULONG)OpenSt, (ULONG)SetSt, (ULONG)FlushSt);
  KCHECK(OpenSt == STATUS_OBJECT_NAME_NOT_FOUND && SetSt == STATUS_NOT_FOUND && FlushSt == STATUS_NOT_FOUND,
    "GpuRegWriteStateULong with no key openable stops at open: open 0x%08lx, set 0x%08lx, flush 0x%08lx",
    (ULONG)OpenSt, (ULONG)SetSt, (ULONG)FlushSt);
  KmdCaseEnd();
}

// ---- 2. 两个键都有、只有一边、都没有：撤销值只对参数键里的 2 作数 ------------------------------------
static VOID TestReadOrder(VOID)
{
  NTSTATUS St;
  ULONG    Value;
  ULONG    Src = 0xDEADBEEFu;

  KmdCaseBegin("registry: read order");
  KmdRegEnable(TRUE);

  // 两边都有、参数键是 2：持久状态里写回的 0 优先（一次性开关已用过，打开后整机复位的下次开机读到 0）。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 2);
  KmdRegSetDword(KMD_REG_PERSISTENT, L"HwSch", 0);
  St = GpuRegQueryULongSwitchEx(L"HwSch", &Value, &Src);
  KCHECK(NT_SUCCESS(St) && Value == 0 && Src == GPU_REG_SRC_STATE,
    "Parameters HwSch 2 with the persistent 0: status 0x%08lx, value %lu, source %lu (want the persistent 0, source %u)",
    (ULONG)St, Value, Src, GPU_REG_SRC_STATE);

  // 两边都有、参数键不是 2：撤销值已过期，读参数键并删掉它。取值 1 与 3 是开关表里的两档（1 打开、3 只询问系统）。
  // 开发板实测：1 取自开发板设 HwSch = 1 后的驱动加载日志（hwsch: switch 1, os allows 1），
  // 3 取自开发板设 HwSch = 3 后的驱动加载日志（hwsch: switch 3）；见
  // docs/kmd/hw-scheduling/version-feature/testing.md 的验证记录与 docs/kmd/hw-scheduling/suspend-reset/testing.md 的验证记录。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 1);
  KmdRegSetDword(KMD_REG_PERSISTENT, L"HwSch", 3);
  St = GpuRegQueryULongSwitchEx(L"HwSch", &Value, &Src);
  KCHECK(NT_SUCCESS(St) && Value == 1 && Src == GPU_REG_SRC_PARAMS,
    "Parameters HwSch 1 with a persistent 3: status 0x%08lx, value %lu, source %lu (want the parameters 1, source %u)",
    (ULONG)St, Value, Src, GPU_REG_SRC_PARAMS);
  KCHECK(KmdRegHasValue(KMD_REG_PERSISTENT, L"HwSch") == FALSE && KmdRegWrites(KMD_REG_PARAMETERS) == 0,
    "the stale persistent HwSch is deleted and the parameters key is not written: persistent has it %d, parameters "
    "write(s) %lu", (int)KmdRegHasValue(KMD_REG_PERSISTENT, L"HwSch"), KmdRegWrites(KMD_REG_PARAMETERS));

  // 只有持久状态：参数键里没有这个值，撤销值同样过期——删掉，按"没有这个值"走。
  KmdRegSetDword(KMD_REG_PERSISTENT, L"VideoEnable", 0);
  Value = ReadSwitch(L"VideoEnable", &St);
  KCHECK(St == STATUS_OBJECT_NAME_NOT_FOUND && Value == 0 && KmdRegHasValue(KMD_REG_PERSISTENT, L"VideoEnable") == FALSE,
    "only the persistent key carries VideoEnable 0: status 0x%08lx, value %lu, still in the persistent key %d "
    "(want STATUS_OBJECT_NAME_NOT_FOUND, 0 and deleted)", (ULONG)St, Value,
    (int)KmdRegHasValue(KMD_REG_PERSISTENT, L"VideoEnable"));

  // 只有参数键
  KmdRegSetDword(KMD_REG_PARAMETERS, L"Mpo", 1);
  Value = ReadSwitch(L"Mpo", &St);
  KCHECK(NT_SUCCESS(St) && Value == 1,
    "only the parameters key carries Mpo: status 0x%08lx, value %lu (want 1)", (ULONG)St, Value);

  // 都没有：按"没有这个值"处理
  Value = ReadSwitch(L"SavedLog", &St);
  KCHECK(St == STATUS_OBJECT_NAME_NOT_FOUND && Value == 0,
    "neither key carries SavedLog: status 0x%08lx, value %lu (want STATUS_OBJECT_NAME_NOT_FOUND and 0)",
    (ULONG)St, Value);
  KmdCaseEnd();
}

// ---- 3. 写回只落持久状态键 ---------------------------------------------------------------------
static VOID TestWriteBack(VOID)
{
  NTSTATUS St;
  ULONG    Value = 0;
  ULONG    ParamValue = 0;
  BOOLEAN  Found;
  NTSTATUS OpenSt;
  NTSTATUS SetSt;
  NTSTATUS FlushSt;

  KmdCaseBegin("registry: write back");
  KmdRegEnable(TRUE);
  // 开发板的用法：一次性开关 VideoEnable 写 2 试一次，驱动把 0 写回之后下次加载读到 0
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoEnable", 2);

  KCHECK(GpuRegWriteStateULong(L"VideoEnable", 0, &OpenSt, &SetSt, &FlushSt) != FALSE,
    "GpuRegWriteStateULong writes VideoEnable 0: open 0x%08lx, set 0x%08lx, flush 0x%08lx",
    (ULONG)OpenSt, (ULONG)SetSt, (ULONG)FlushSt);
  KCHECK(NT_SUCCESS(OpenSt) && NT_SUCCESS(SetSt) && NT_SUCCESS(FlushSt),
    "the write back opens the persistent key, writes and flushes: open 0x%08lx, set 0x%08lx, flush 0x%08lx",
    (ULONG)OpenSt, (ULONG)SetSt, (ULONG)FlushSt);

  Found = KmdRegGetDword(KMD_REG_PERSISTENT, L"VideoEnable", &Value);
  KCHECK(Found && Value == 0,
    "the persistent key carries VideoEnable 0: found %d, value %lu", (int)Found, Value);
  Found = KmdRegGetDword(KMD_REG_PARAMETERS, L"VideoEnable", &ParamValue);
  KCHECK(Found && ParamValue == 2,
    "the parameters key keeps the user's VideoEnable 2: found %d, value %lu", (int)Found, ParamValue);
  KCHECK(KmdRegWrites(KMD_REG_PARAMETERS) == 0 && KmdRegWrites(KMD_REG_PERSISTENT) == 1,
    "only the persistent key was written: parameters %lu write(s), persistent %lu write(s) (want 0 and 1)",
    KmdRegWrites(KMD_REG_PARAMETERS), KmdRegWrites(KMD_REG_PERSISTENT));

  // 写回之后读开关读到 0（持久状态优先），不是参数键里的 2
  Value = ReadSwitch(L"VideoEnable", &St);
  KCHECK(NT_SUCCESS(St) && Value == 0,
    "after the write back VideoEnable reads 0: status 0x%08lx, value %lu (want the persistent 0, not the parameters 2)",
    (ULONG)St, Value);
  KmdCaseEnd();
}

// ---- 4. SavedLog 落持久状态键 ------------------------------------------------------------------
static VOID TestSavedLog(VOID)
{
  KmdCaseBegin("registry: SavedLog");
  KmdRegEnable(TRUE);
  GpuLog('I', "registry test: SavedLog goes to the persistent state key");
  GpuLogSaveToRegistry();
  KCHECK(KmdRegHasValue(KMD_REG_PERSISTENT, L"SavedLog") != FALSE,
    "GpuLogSaveToRegistry writes SavedLog to the persistent key: persistent values %lu, parameters values %lu",
    KmdRegValueCount(KMD_REG_PERSISTENT), KmdRegValueCount(KMD_REG_PARAMETERS));
  KCHECK(KmdRegHasValue(KMD_REG_PARAMETERS, L"SavedLog") == FALSE && KmdRegWrites(KMD_REG_PARAMETERS) == 0,
    "the parameters key gets no SavedLog: parameters values %lu, parameters write(s) %lu",
    KmdRegValueCount(KMD_REG_PARAMETERS), KmdRegWrites(KMD_REG_PARAMETERS));
  KmdCaseEnd();
}

// ---- 5. 一次性开关 HwSch 的来回（DriverEntry 的读法 RkgHwSchReadSwitch） ----------------------------------
// 开发板上的次序：上板运行器只改参数键，原值是 INF 写的 0。KMD-RCV-DET:hang-removed-hws 组首写 2、重启 GPU 设备，
// DriverEntry 读到 2、把 0 写回持久状态、这一次按 1；组末改回 0、再重启；下一批又写 2。12-06 那一批的重启日志有
// "hwsch: switch 2 from Parameters\HwSch: one-shot: written back to 0"，12-07 两批（都在 12-06 之后）重启设备时
// DriverEntry 照常重跑却一行 hwsch 都没有：持久状态里 12-06 写回的 0 压着参数键的 2。DSP-SCAN-HWFQ 写 1 时同样被压成 0。
static ULONG LoadHwSch(VOID)
{
  UNICODE_STRING Path;
  BOOLEAN        Present = FALSE;
  ULONG          Value = 0xDEADBEEFu;

  RtlInitUnicodeString(&Path, g_SvcPath);
  RkgHwSchReadSwitch(&Path);                      // 一次驱动加载
  RkgHwSchLoadValue(&Present, &Value);
  return Present ? Value : 0xFFFFFFFFu;           // 内部开关值：0 关、1 开（2 用过一次之后按 1）
}

static VOID TestOneShotRearm(VOID)
{
  ULONG   V;
  ULONG   St = 0xDEADBEEFu;
  ULONG   Mark;
  BOOLEAN Has;

  KmdCaseBegin("registry: one-shot HwSch arms again after Parameters changes");
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 0);              // INF 的缺省值
  V = LoadHwSch();
  KCHECK(V == 0, "Parameters HwSch 0: switch %lu (want 0)", V);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 2);              // 组首写 2，重启设备
  V = LoadHwSch();
  Has = KmdRegGetDword(KMD_REG_PERSISTENT, L"HwSch", &St);
  KCHECK(V == 1 && Has && St == 0, "first HwSch 2: switch %lu, persistent value found %d = %lu (want 1, and 0 written back)",
    V, (int)Has, St);

  Mark = KmdLogMark();
  V = LoadHwSch();                                              // 打开后整机复位，参数键仍是 2
  KCHECK(V == 0, "reload with Parameters HwSch still 2: switch %lu (want 0, the one-shot is used)", V);
  KCHECK(KmdLogCount(Mark, "hwsch: Parameters\\HwSch 2 is held at 0 by the persistent state: an earlier driver load used "
                           "the one-shot") == 1,
    "the held one-shot is logged once: %lu line(s)", KmdLogCount(Mark, "hwsch: "));

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 0);              // 组末改回原值，重启设备
  Mark = KmdLogMark();
  V = LoadHwSch();
  KCHECK(V == 0 && KmdRegHasValue(KMD_REG_PERSISTENT, L"HwSch") == FALSE,
    "Parameters HwSch back to 0: switch %lu, persistent value still there %d (want 0 and deleted)", V,
    (int)KmdRegHasValue(KMD_REG_PERSISTENT, L"HwSch"));
  KCHECK(KmdLogCount(Mark, "reg: persistent state HwSch 0 dropped (delete 0x00000000): Parameters\\HwSch is 0, not the "
                           "one-shot 2 it was written back over") == 1,
    "the dropped value is logged once: %lu line(s)", KmdLogCount(Mark, "reg: persistent state"));

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 2);              // 下一批再写 2：撤销值不过期时这里读成 0
  V = LoadHwSch();
  KCHECK(V == 1, "second HwSch 2 after the restore: switch %lu (want 1, the one-shot is armed again)", V);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 1);              // 硬件翻转队列一组写 1，持久状态里还是上一步写回的 0
  V = LoadHwSch();
  KCHECK(V == 1 && KmdRegHasValue(KMD_REG_PERSISTENT, L"HwSch") == FALSE,
    "Parameters HwSch 1 over a written-back 0: switch %lu, persistent value still there %d (want 1 and deleted)", V,
    (int)KmdRegHasValue(KMD_REG_PERSISTENT, L"HwSch"));
  KCHECK(KmdRegWrites(KMD_REG_PARAMETERS) == 0, "the driver never writes the parameters key: %lu write(s)",
    KmdRegWrites(KMD_REG_PARAMETERS));
  KmdCaseEnd();
}

// ---- 6. StartLeftoverHardReset：缺省 1，非 0 归一为 1 ---------------------------------------------------------------
static VOID TestStartLeftoverSwitch(VOID)
{
  PGPU_DEVICE Dev;
  ULONG       Mark;
  static const struct { BOOLEAN Keys; BOOLEAN Set; ULONG Val; ULONG Want; const char *What; } Cases[] = {
    { FALSE, FALSE, 0, 1, "keys not openable" },
    { TRUE,  FALSE, 0, 1, "no value (neither INF writes it)" },
    { TRUE,  TRUE,  1, 1, "Parameters 1" },
    { TRUE,  TRUE,  7, 1, "Parameters 7 (non-zero is on)" },
    { TRUE,  TRUE,  0, 0, "Parameters 0" },
  };

  KmdCaseBegin("registry: StartLeftoverHardReset defaults to 1");
  Dev = KmdDevAdd();
  for (ULONG i = 0; i < RTL_NUMBER_OF(Cases); i++) {
    KmdRegEnable(Cases[i].Keys);
    if (Cases[i].Set) {
      KmdRegSetDword(KMD_REG_PARAMETERS, L"StartLeftoverHardReset", Cases[i].Val);
    }
    Dev->StartLeftoverHardReset = Cases[i].Want ^ 1u;   // 读之前放相反的值：读完必须被覆盖
    Mark = KmdLogMark();
    GpuReadStartLeftoverSwitch(Dev);
    KCHECK(Dev->StartLeftoverHardReset == Cases[i].Want &&
           KmdLogCount(Mark, "start device: leftover hard reset 1 (StartLeftoverHardReset;") == Cases[i].Want,
      "%s: {StartLeftoverHardReset, expected %lu / actual %lu}, start line %lu (want %lu)", Cases[i].What, Cases[i].Want,
      Dev->StartLeftoverHardReset, KmdLogCount(Mark, "start device: leftover hard reset 1"), Cases[i].Want);
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 6b. TdrSoftResetFail：缺省 0；1 为软复位失败，2 及以上归一为 2（再丢掉一次 CSG 挂起应答）；只供测试的注入 -----
// 这里都按「同一次开机内已经启动过设备」（切片的路：写开关 → 重启 GPU 设备）来读：开机标记已写着本次开机。
static VOID TestTdrSoftResetFailSwitch(VOID)
{
  PGPU_DEVICE Dev;
  ULONG       Mark;
  static const struct { BOOLEAN Keys; BOOLEAN Set; ULONG Val; ULONG Want; const char *What; } Cases[] = {
    { FALSE, FALSE, 0, 0, "keys not openable (default off)" },
    { TRUE,  FALSE, 0, 0, "no value (INF does not write it)" },
    { TRUE,  TRUE,  1, 1, "Parameters 1" },
    { TRUE,  TRUE,  2, 2, "Parameters 2 (suspend ack dropped)" },
    { TRUE,  TRUE,  7, 2, "Parameters 7 (2 and above is 2)" },
    { TRUE,  TRUE,  0, 0, "Parameters 0 (explicit off)" },
  };

  KmdCaseBegin("registry: TdrSoftResetFail defaults to 0");
  Dev = KmdDevAdd();
  for (ULONG i = 0; i < RTL_NUMBER_OF(Cases); i++) {
    KmdRegEnable(Cases[i].Keys);
    if (Cases[i].Set) {
      KmdRegSetDword(KMD_REG_PARAMETERS, L"TdrSoftResetFail", Cases[i].Val);
    }
    // 本次开机已经启动过设备：开机标记是本次开机，注入不被开机闸门拦下（切片写开关之后重启 GPU 设备时的样子）
    KmdRegSetDword(KMD_REG_PERSISTENT, L"TdrSoftResetFailBoot", (ULONG)ki_user_shared_data.BootId);
    GpuHostResetTdrSoftResetFailBootCache();
    Dev->TdrSoftResetFail = Cases[i].Want ^ 1u;      // 读之前放相反的值：读完必须被覆盖
    Dev->TdrSoftResetFailUsed = TRUE;                // 同上：读完必须是 FALSE（每次设备启动重新给一次注入机会）
    Mark = KmdLogMark();
    GpuReadTdrSoftResetFailSwitch(Dev);
    ULONG Want1 = (Cases[i].Want == 1u) ? 1u : 0u;
    ULONG Want2 = (Cases[i].Want == 2u) ? 1u : 0u;
    KCHECK(Dev->TdrSoftResetFail == Cases[i].Want && Dev->TdrSoftResetFailUsed == FALSE &&
           KmdLogCount(Mark, "start device: TDR soft reset failure injection 1 (Parameters\\TdrSoftResetFail;") == Want1 &&
           KmdLogCount(Mark, "start device: TDR soft reset failure injection 2, CSG suspend ack dropped (Parameters\\TdrSoftResetFail;") == Want2,
      "%s: {TdrSoftResetFail, expected %lu / actual %lu}, one drop used up %d (want 0), start lines 1/2 %lu/%lu (want %lu/%lu)",
      Cases[i].What, Cases[i].Want, Dev->TdrSoftResetFail, (int)Dev->TdrSoftResetFailUsed,
      KmdLogCount(Mark, "start device: TDR soft reset failure injection 1"),
      KmdLogCount(Mark, "start device: TDR soft reset failure injection 2"), Want1, Want2);
  }
  KmdRegEnable(FALSE);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 6b2. TdrSoftResetFail 的开机闸门：只对「设定之后的那一次设备启动」生效 ---------------------------------
// 注入让开发板蓝屏时值留在参数键里，于是一次失败变成此后每次开机约一分钟又蓝屏一次。判据同 StartFailAt（A7.6）：
// 本次开机的第一次 StartDevice 读到不为 0 按 0 处理、写一行 W，并把这次开机记进持久状态键 TdrSoftResetFailBoot。
static VOID TestTdrSoftResetFailBoot (VOID)
{
  PGPU_DEVICE Dev;
  ULONG       Mark;
  ULONG       Stored = 0;
  ULONG       Boot0 = ki_user_shared_data.BootId;

  KmdCaseBegin("registry: TdrSoftResetFail leftover ignored on the next boot");
  Dev = KmdDevAdd();
  KmdRegEnable(TRUE);
  KmdRegClear();
  ki_user_shared_data.BootId = 200;

  // 1. 上一次开机留下的 2：本次开机第一次 StartDevice 按 0 处理（不注入、不删参数键），标记记下这次开机。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"TdrSoftResetFail", 2);
  GpuHostResetTdrSoftResetFailBootCache();
  Mark = KmdLogMark();
  GpuReadTdrSoftResetFailSwitch(Dev);
  KCHECK(Dev->TdrSoftResetFail == 0 && KmdLogCount(Mark, "left over from the previous boot") == 1 &&
         KmdLogCount(Mark, "failure injection") == 0 && KmdRegHasValue(KMD_REG_PARAMETERS, L"TdrSoftResetFail") &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"TdrSoftResetFailBoot", &Stored) && Stored == 200,
    "boot 1 (BootId 200) with a leftover 2: TdrSoftResetFail %lu (want 0), ignore line %lu (want 1), injection lines %lu "
    "(want 0), parameter value present %d (want 1: the key is read-only), boot marker %lu (want 200)", Dev->TdrSoftResetFail,
    KmdLogCount(Mark, "left over from the previous boot"), KmdLogCount(Mark, "failure injection"),
    (int)KmdRegHasValue(KMD_REG_PARAMETERS, L"TdrSoftResetFail"), Stored);

  // 2. 同一次开机内脚本再写 2 并重启 GPU 设备（DriverEntry 重跑、静态缓存清掉）：仅凭开机标记，照常注入。
  GpuHostResetTdrSoftResetFailBootCache();
  Mark = KmdLogMark();
  GpuReadTdrSoftResetFailSwitch(Dev);
  KCHECK(Dev->TdrSoftResetFail == 2 && KmdLogCount(Mark, "left over from the previous boot") == 0 &&
         KmdLogCount(Mark, "failure injection 2, CSG suspend ack dropped") == 1,
    "same boot (BootId 200) after a DriverEntry reload: TdrSoftResetFail %lu (want 2), ignore line %lu (want 0), "
    "injection 2 line %lu (want 1)", Dev->TdrSoftResetFail, KmdLogCount(Mark, "left over from the previous boot"),
    KmdLogCount(Mark, "failure injection 2, CSG suspend ack dropped"));

  // 3. 下一次开机（BootId 201）读到同一个残留：又被第一次 StartDevice 忽略，标记跟着换。这就是循环蓝屏
  //    在驱动里被拦住的那一步。
  ki_user_shared_data.BootId = 201;
  GpuHostResetTdrSoftResetFailBootCache();
  Mark = KmdLogMark();
  GpuReadTdrSoftResetFailSwitch(Dev);
  KCHECK(Dev->TdrSoftResetFail == 0 && KmdLogCount(Mark, "left over from the previous boot") == 1 &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"TdrSoftResetFailBoot", &Stored) && Stored == 201,
    "boot 2 (BootId 201) with the same leftover 2: TdrSoftResetFail %lu (want 0), ignore line %lu (want 1), boot marker "
    "%lu (want 201)", Dev->TdrSoftResetFail, KmdLogCount(Mark, "left over from the previous boot"), Stored);

  // 4. 同一次开机内先干净地读一次，随后写 1：正常注入（标记已在本次开机第一次读到时写过）。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"TdrSoftResetFail", 0);
  GpuReadTdrSoftResetFailSwitch(Dev);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"TdrSoftResetFail", 1);
  Mark = KmdLogMark();
  GpuReadTdrSoftResetFailSwitch(Dev);
  KCHECK(Dev->TdrSoftResetFail == 1 && KmdLogCount(Mark, "left over from the previous boot") == 0 &&
         KmdLogCount(Mark, "failure injection 1") == 1,
    "same boot (BootId 201) after a clean read: writing 1 injects (TdrSoftResetFail %lu, want 1), ignore line %lu (want 0), "
    "injection 1 line %lu (want 1)", Dev->TdrSoftResetFail, KmdLogCount(Mark, "left over from the previous boot"),
    KmdLogCount(Mark, "failure injection 1"));

  KmdRegSetDword(KMD_REG_PARAMETERS, L"TdrSoftResetFail", 0);
  ki_user_shared_data.BootId = Boot0;
  KmdRegEnable(FALSE);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 6b3. TermAckDrop 的开机闸门与位域提示：把开发板 s2 那一片"没读到开关"搬到主机上 ----------------------
// 开发板切片 x-t501-s2-susp：注入让开发板蓝屏 0x119，值 131072 留在参数键里；重启之后本次开机的第一次
// StartDevice 读到它时按 0 处理（restart-on-klog.txt 第 5182 行 `W start device: TermAckDrop 131072 left over from the
// previous boot: no injection on this boot's first start`），那一次判据就只剩"注入行一行都没有"。这一格钉住那条规则，
// 同时钉住位域提示行：那条判定读的是 GpuReadStartLeftoverSwitch 的值、还套在"查询失败"那一支里，板上从来没打印过；
// 现在由 GpuReadTermAckDropSwitch 在读到非 0 时写。
static VOID TestTermAckDropBoot (VOID)
{
  PGPU_DEVICE Dev;
  ULONG       Mark;
  ULONG       Stored = 0;
  ULONG       Boot0 = ki_user_shared_data.BootId;

  KmdCaseBegin("registry: TermAckDrop leftover ignored on the next boot");
  Dev = KmdDevAdd();
  KmdRegEnable(TRUE);
  KmdRegClear();
  ki_user_shared_data.BootId = 200;

  // 1. 上一次开机留下的 131072（0x00020000，只丢 SUSPEND）：本次开机第一次 StartDevice 按 0 处理。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"TermAckDrop", 131072);
  GpuHostResetTermAckDropBootCache();
  Mark = KmdLogMark();
  GpuReadTermAckDropSwitch(Dev);
  KCHECK(Dev->TermAckDrop == 0 && Dev->TermAckDropUsed == FALSE &&
         KmdLogCount(Mark, "left over from the previous boot") == 1 &&
         KmdLogCount(Mark, "ack drop injection") == 0 &&
         KmdRegHasValue(KMD_REG_PARAMETERS, L"TermAckDrop") &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"TermAckDropBoot", &Stored) && Stored == 200,
    "boot 1 (BootId 200) with a leftover 131072: TermAckDrop %lu (want 0), one shot used up %d (want 0), ignore line "
    "%lu (want 1), injection line %lu (want 0), parameter value present %d, boot marker %lu (want 200)",
    Dev->TermAckDrop, (int)Dev->TermAckDropUsed, KmdLogCount(Mark, "left over from the previous boot"),
    KmdLogCount(Mark, "ack drop injection"), (int)KmdRegHasValue(KMD_REG_PARAMETERS, L"TermAckDrop"), Stored);

  // 2. 同一次开机内脚本再写、重启 GPU 设备（DriverEntry 重跑、静态缓存清掉）：照常注入，并打出位域提示。
  GpuHostResetTermAckDropBootCache();
  Mark = KmdLogMark();
  GpuReadTermAckDropSwitch(Dev);
  KCHECK(Dev->TermAckDrop == 131072 && Dev->TermAckDropUsed == FALSE &&
         KmdLogCount(Mark, "left over from the previous boot") == 0 &&
         KmdLogCount(Mark, "ack drop injection") == 1 &&
         KmdLogCount(Mark, "has an empty slot mask") == 1 && KmdLogCount(Mark, "has no type bit") == 0,
    "same boot after a DriverEntry reload: TermAckDrop %lu (want 131072), one shot used up %d (want 0), ignore line %lu "
    "(want 0), injection line %lu (want 1), empty-mask hint %lu (want 1: the slot is picked automatically), no-type-bit "
    "hint %lu (want 0: bit 17 is set)",
    Dev->TermAckDrop, (int)Dev->TermAckDropUsed, KmdLogCount(Mark, "left over from the previous boot"),
    KmdLogCount(Mark, "ack drop injection"), KmdLogCount(Mark, "has an empty slot mask"),
    KmdLogCount(Mark, "has no type bit"));

  // 3. 下一次开机（BootId 201）读到同一个残留：又被第一次 StartDevice 忽略，标记跟着换。
  ki_user_shared_data.BootId = 201;
  GpuHostResetTermAckDropBootCache();
  Mark = KmdLogMark();
  GpuReadTermAckDropSwitch(Dev);
  KCHECK(Dev->TermAckDrop == 0 && KmdLogCount(Mark, "left over from the previous boot") == 1 &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"TermAckDropBoot", &Stored) && Stored == 201,
    "boot 2 (BootId 201) with the same leftover: TermAckDrop %lu (want 0), ignore line %lu (want 1), boot marker %lu "
    "(want 201)", Dev->TermAckDrop, KmdLogCount(Mark, "left over from the previous boot"), Stored);

  // 4. 值是旧写法 1（没有类型位）：既打"没有类型位"的提示，也打空的槽掩码那一条。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"TermAckDrop", 1);
  Mark = KmdLogMark();
  GpuReadTermAckDropSwitch(Dev);
  KCHECK(Dev->TermAckDrop == 1 && KmdLogCount(Mark, "has no type bit") == 1 &&
         KmdLogCount(Mark, "has an empty slot mask") == 0,
    "value 1 (the old spelling): TermAckDrop %lu (want 1), no-type-bit hint %lu (want 1), empty-mask hint %lu (want 0)",
    Dev->TermAckDrop, KmdLogCount(Mark, "has no type bit"), KmdLogCount(Mark, "has an empty slot mask"));

  KmdRegSetDword(KMD_REG_PARAMETERS, L"TermAckDrop", 0);
  ki_user_shared_data.BootId = Boot0;
  KmdRegEnable(FALSE);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 6c. StartFailAt 的残留（A7.6）：本次开机第一次 StartDevice 忽略上一次开机的值，同一次开机内照常注入 -----------
static VOID TestStartFailAtBoot (VOID)
{
  PGPU_DEVICE Dev;
  ULONG       Mark;
  ULONG       Stored = 0;
  ULONG       Boot0 = ki_user_shared_data.BootId;

  KmdCaseBegin("registry: StartFailAt leftover ignored on the next boot");
  Dev = KmdDevAdd();
  KmdRegEnable(TRUE);
  KmdRegClear();
  ki_user_shared_data.BootId = 100;

  // 1. 上一次开机留下的 6：本次开机第一次 StartDevice 按 0 处理，不删参数键，持久状态记下这次开机。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"StartFailAt", 6);
  Mark = KmdLogMark();
  GpuReadStartFailAt(Dev);
  KCHECK(Dev->StartFailAt == 0 && KmdLogCount(Mark, "left over from the previous boot") == 1 &&
         KmdRegHasValue(KMD_REG_PARAMETERS, L"StartFailAt") &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"StartFailAtBoot", &Stored) && Stored == 100,
    "boot 1 (BootId 100) with a leftover 6: StartFailAt %lu (want 0), ignore line %lu (want 1), parameter value present %d "
    "(want 1: the key is read-only), boot marker %lu (want 100)", Dev->StartFailAt,
    KmdLogCount(Mark, "left over from the previous boot"), (int)KmdRegHasValue(KMD_REG_PARAMETERS, L"StartFailAt"), Stored);

  // 2. 同一次开机内脚本再写同一个值并重启设备（DriverEntry 重跑、静态缓存清掉）：仅凭持久状态键里的开机标记，
  //    仍要照常注入。
  GpuHostResetStartFailAtBootCache();                 // 模拟 /restart-device 重跑 DriverEntry
  KmdRegSetDword(KMD_REG_PARAMETERS, L"StartFailAt", 6);
  Mark = KmdLogMark();
  GpuReadStartFailAt(Dev);
  KCHECK(Dev->StartFailAt == 6 && KmdLogCount(Mark, "left over from the previous boot") == 0 &&
         KmdLogCount(Mark, "StartFailAt 6 armed") == 1,
    "same boot (BootId 100) after a DriverEntry reload, the script writes 6 again: StartFailAt %lu (want 6), ignore line %lu "
    "(want 0), armed line %lu (want 1)", Dev->StartFailAt, KmdLogCount(Mark, "left over from the previous boot"),
    KmdLogCount(Mark, "StartFailAt 6 armed"));

  // 3. 下一次开机（BootId 101）：参数键里的 6 又被第一次 StartDevice 忽略，标记跟着换。
  ki_user_shared_data.BootId = 101;
  Mark = KmdLogMark();
  GpuReadStartFailAt(Dev);
  KCHECK(Dev->StartFailAt == 0 && KmdLogCount(Mark, "left over from the previous boot") == 1 &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"StartFailAtBoot", &Stored) && Stored == 101,
    "boot 2 (BootId 101) with the same leftover 6: StartFailAt %lu (want 0), ignore line %lu (want 1), boot marker %lu "
    "(want 101)", Dev->StartFailAt, KmdLogCount(Mark, "left over from the previous boot"), Stored);

  // 4. 同一次开机内先读到 0（没有残留），随后写 5：正常注入（标记已在本次开机第一次读到时写过）。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"StartFailAt", 0);
  GpuReadStartFailAt(Dev);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"StartFailAt", 5);
  Mark = KmdLogMark();
  GpuReadStartFailAt(Dev);
  KCHECK(Dev->StartFailAt == 5 && KmdLogCount(Mark, "left over from the previous boot") == 0 &&
         KmdLogCount(Mark, "StartFailAt 5 armed") == 1,
    "same boot (BootId 101) after a clean read: writing 5 injects (StartFailAt %lu, want 5), ignore line %lu (want 0), armed "
    "line %lu (want 1)", Dev->StartFailAt, KmdLogCount(Mark, "left over from the previous boot"),
    KmdLogCount(Mark, "StartFailAt 5 armed"));

  // 5. 下一次开机的第一次 StartDevice 里参数键没有值：同样写开机标记（不必等到有值才写），不写 ignore 行。
  ki_user_shared_data.BootId = 102;
  GpuHostResetStartFailAtBootCache();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"StartFailAt", 0);
  Mark = KmdLogMark();
  GpuReadStartFailAt(Dev);
  KCHECK(Dev->StartFailAt == 0 && KmdLogCount(Mark, "left over from the previous boot") == 0 &&
         KmdRegGetDword(KMD_REG_PERSISTENT, L"StartFailAtBoot", &Stored) && Stored == 102,
    "boot 3 (BootId 102) with no value: StartFailAt %lu (want 0), ignore line %lu (want 0), boot marker %lu (want 102: the "
    "first start of a boot writes the marker even without a value)", Dev->StartFailAt,
    KmdLogCount(Mark, "left over from the previous boot"), Stored);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"StartFailAt", 0);
  ki_user_shared_data.BootId = Boot0;
  KmdRegEnable(FALSE);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 7. Vrr 与 PeriodicFrame：缺省 1（未设/键打不开/读到 1），写 0 关闭，非法值按 0 并写 W ------------------------
static VOID TestVrrPfnSwitches(VOID)
{
  UNICODE_STRING Path;
  ULONG          Mark;
  static const struct {
    BOOLEAN     Keys;
    BOOLEAN     Set;
    ULONG       Val;
    ULONG       Want;
    ULONG       WantWarn;
    const char *What;
  } Cases[] = {
    { FALSE, FALSE, 0,          1, 0, "keys not openable (default 1)" },
    { TRUE,  FALSE, 0,          1, 0, "Parameters absent (default 1)" },
    { TRUE,  TRUE,  1,          1, 0, "Parameters 1" },
    { TRUE,  TRUE,  0,          0, 0, "Parameters 0 (explicit off)" },
    { TRUE,  TRUE,  2,          0, 1, "Parameters 2 (invalid -> 0 + warning)" },
    { TRUE,  TRUE,  0xFFFFFFFF, 0, 1, "Parameters 0xFFFFFFFF (invalid -> 0 + warning)" },
  };

  KmdCaseBegin("registry: Vrr and PeriodicFrame default to 1");
  RtlInitUnicodeString(&Path, g_SvcPath);
  for (ULONG i = 0; i < RTL_NUMBER_OF(Cases); i++) {
    KmdRegEnable(Cases[i].Keys);
    if (Cases[i].Set) {
      KmdRegSetDword(KMD_REG_PARAMETERS, L"Vrr", Cases[i].Val);
      KmdRegSetDword(KMD_REG_PARAMETERS, L"PeriodicFrame", Cases[i].Val);
    }
    Mark = KmdLogMark();
    RkgVrrReadSwitch(&Path);
    KCHECK(RkgDispVrrSwitchValue() == Cases[i].Want &&
           KmdLogCount(Mark, "disp.vrr: switch ") == 1 &&
           KmdLogCount(Mark, "is not 0 or 1 -> treated as 0") == Cases[i].WantWarn,
      "Vrr %s: {RkgDispVrrSwitchValue, expected %lu / actual %u}, warn %lu (want %lu)",
      Cases[i].What, Cases[i].Want, RkgDispVrrSwitchValue(),
      KmdLogCount(Mark, "is not 0 or 1 -> treated as 0"), Cases[i].WantWarn);

    Mark = KmdLogMark();
    RkgPfnReadSwitch(&Path);
    KCHECK(RkgDispPfnSwitchValue() == Cases[i].Want &&
           KmdLogCount(Mark, "is not 0 or 1 -> treated as 0") == Cases[i].WantWarn,
      "PeriodicFrame %s: {RkgDispPfnSwitchValue, expected %lu / actual %lu}, warn %lu (want %lu)",
      Cases[i].What, Cases[i].Want, RkgDispPfnSwitchValue(),
      KmdLogCount(Mark, "is not 0 or 1 -> treated as 0"), Cases[i].WantWarn);
  }
  // 恢复到缺省状态（未设 -> 1），避免残留影响后续用例
  KmdRegEnable(FALSE);
  RkgVrrReadSwitch(&Path);
  RkgPfnReadSwitch(&Path);
  KmdCaseEnd();
}

// ---- 8. GpuPv：缺省 1（未设/键打不开/写非 0），写 0 关闭；核对 DRIVERCAPS.MemoryManagementCaps.ParavirtualizationSupported
static VOID TestGpuPvSwitch(VOID)
{
  PGPU_DEVICE            Dev;
  DXGKARG_QUERYADAPTERINFO Qai;
  DXGK_DRIVERCAPS        Caps;
  NTSTATUS               St;
  ULONG                  Mark;
  static const struct {
    BOOLEAN     Keys;
    BOOLEAN     Set;
    ULONG       Val;
    ULONG       Want;
    const char *WantLog;
    const char *What;
  } Cases[] = {
    { FALSE, FALSE, 0,          1, "start device: gpu-pv 1 (GpuPv;", "keys not openable (default 1)" },
    { TRUE,  FALSE, 0,          1, "start device: gpu-pv 1 (GpuPv;", "Parameters absent (default 1)" },
    { TRUE,  TRUE,  1,          1, "start device: gpu-pv 1 (GpuPv;", "Parameters 1" },
    { TRUE,  TRUE,  2,          1, "start device: gpu-pv 1 (GpuPv;", "Parameters 2 (non-zero is on)" },
    { TRUE,  TRUE,  0,          0, "start device: gpu-pv 0 (GpuPv;", "Parameters 0 (explicit off)" },
  };

  KmdCaseBegin("registry: GpuPv defaults to 1 and drives DRIVERCAPS.ParavirtualizationSupported");
  Dev = KmdDevAdd();
  for (ULONG i = 0; i < RTL_NUMBER_OF(Cases); i++) {
    KmdRegEnable(Cases[i].Keys);
    if (Cases[i].Set) {
      KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuPv", Cases[i].Val);
    }
    RkgEng(Dev)->GpuPv = Cases[i].Want ^ 1u;   // 读之前放相反的值：读完必须被覆盖
    Mark = KmdLogMark();
    GpuReadGpuPvSwitch(Dev);
    RtlZeroMemory(&Caps, sizeof(Caps));
    RtlZeroMemory(&Qai, sizeof(Qai));
    Qai.Type = DXGKQAITYPE_DRIVERCAPS;
    Qai.pOutputData = &Caps;
    Qai.OutputDataSize = sizeof(Caps);
    St = RkgDxgkQueryAdapterInfo(Dev, &Qai);
    KCHECK(NT_SUCCESS(St) &&
           RkgEng(Dev)->GpuPv == Cases[i].Want &&
           Caps.MemoryManagementCaps.ParavirtualizationSupported == Cases[i].Want &&
           KmdLogCount(Mark, Cases[i].WantLog) == 1,
      "%s: status 0x%08lx, {Eng->GpuPv, expected %lu / actual %lu}, {ParavirtualizationSupported, expected %lu / "
      "actual %u}, log %lu (want 1)", Cases[i].What, (ULONG)St, Cases[i].Want, RkgEng(Dev)->GpuPv, Cases[i].Want,
      (UINT)Caps.MemoryManagementCaps.ParavirtualizationSupported, KmdLogCount(Mark, Cases[i].WantLog));
  }
  KmdRegEnable(FALSE);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 9. VideoRtpm：缺省 2（未设/键打不开/类型不符/越界均落回 2），显式写 0/1/2 按原值；GpuRtpm 仍缺省 0 ------------
static VOID TestVideoRtpmSwitch(VOID)
{
  PGPU_DEVICE    Dev;
  ULONG          Mark;
  HANDLE         Key = NULL;
  UNICODE_STRING ValName;
  WCHAR          BadStr[2] = { L'x', 0 };
  static const struct {
    BOOLEAN     Keys;
    BOOLEAN     Set;
    ULONG       Val;
    ULONG       Want;
    ULONG       WantWarn;
    const char *What;
  } Cases[] = {
    { FALSE, FALSE, 0,          2, 0, "keys not openable (default 2)" },
    { TRUE,  FALSE, 0,          2, 0, "Parameters absent (default 2)" },
    { TRUE,  TRUE,  2,          2, 0, "Parameters 2" },
    { TRUE,  TRUE,  1,          1, 0, "Parameters 1 (WDDM)" },
    { TRUE,  TRUE,  0,          0, 0, "Parameters 0 (explicit off)" },
    { TRUE,  TRUE,  3,          2, 1, "Parameters 3 (invalid -> default 2 + warning)" },
    { TRUE,  TRUE,  0xFFFFFFFF, 2, 1, "Parameters 0xFFFFFFFF (invalid -> default 2 + warning)" },
  };

  KmdCaseBegin("registry: VideoRtpm defaults to 2 while GpuRtpm stays 0");
  Dev = KmdDevAdd();
  for (ULONG i = 0; i < RTL_NUMBER_OF(Cases); i++) {
    KmdRegEnable(Cases[i].Keys);
    if (Cases[i].Set) {
      KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRtpm", Cases[i].Val);
    }
    Dev->Vid->RtpmMode = Cases[i].Want ^ 1u;
    Dev->Vid->RtpmSwShown = 0u;
    Mark = KmdLogMark();
    RkgVidRtpmSwitchRead(Dev);
    RkgGpuRtpmSwitchRead(Dev);
    KCHECK(Dev->Vid->RtpmMode == Cases[i].Want &&
           Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_OFF &&
           KmdLogCount(Mark, "using default mode 2 (driver managed)") == Cases[i].WantWarn,
      "%s: {VideoRtpm, expected %lu / actual %u}, {GpuRtpm, expected 0 / actual %u}, warn %lu (want %lu)",
      Cases[i].What, Cases[i].Want, Dev->Vid->RtpmMode, Dev->GpuRtpm.Mode,
      KmdLogCount(Mark, "using default mode 2 (driver managed)"), Cases[i].WantWarn);
  }
  // 非 REG_DWORD（类型不符）：回落缺省 2 并写一行 W
  KmdRegEnable(TRUE);
  if (NT_SUCCESS(GpuRegOpenParameters(KEY_WRITE, &Key)) && Key != NULL) {
    RtlInitUnicodeString(&ValName, L"VideoRtpm");
    (VOID)ZwSetValueKey(Key, &ValName, 0, REG_SZ, BadStr, (ULONG)sizeof(BadStr));
    ZwClose(Key);
  }
  Dev->Vid->RtpmSwShown = 0u;
  Mark = KmdLogMark();
  RkgVidRtpmSwitchRead(Dev);
  KCHECK(Dev->Vid->RtpmMode == RKG_VID_RTPM_MODE_DRIVER &&
         KmdLogCount(Mark, "is not a readable REG_DWORD") == 1 &&
         KmdLogCount(Mark, "using default mode 2 (driver managed)") == 1,
    "Parameters non-DWORD: {VideoRtpm, expected 2 / actual %u}, warn %lu (want 1)",
    Dev->Vid->RtpmMode, KmdLogCount(Mark, "is not a readable REG_DWORD"));

  KmdRegEnable(FALSE);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 10. HwFlipQueue：DriverEntry 的取法（Present 传 NULL）与两个出参的取法一致 ------------------------------------
// 读开关与状态在 feature.c，DriverEntry 不再直接读那个 static，而是经 RkgHwfqLoadValue(NULL, &Value) 取值再交给
// RkgHwfqCalcHook。这里核对：两种取法的 Value 相同、只取 Present 的取法与两个都取的相同，挂表判定只在归一后为 1 时成立。
static VOID TestHwfqSwitchLoad(VOID)
{
#if RKG_DDI_LEVEL >= 30
  UNICODE_STRING Path;
  ULONG          Mark;
  static const struct {
    BOOLEAN     Keys;
    BOOLEAN     Set;
    ULONG       Val;
    BOOLEAN     WantPresent;
    ULONG       WantValue;
    ULONG       WantWarn;
    const char *What;
  } Cases[] = {
    { FALSE, FALSE, 0, FALSE, 0, 0, "keys not openable (absent, 0)" },
    { TRUE,  FALSE, 0, FALSE, 0, 0, "Parameters absent (0)" },
    { TRUE,  TRUE,  1, TRUE,  1, 0, "Parameters 1" },
    { TRUE,  TRUE,  0, TRUE,  0, 0, "Parameters 0" },
    { TRUE,  TRUE,  2, TRUE,  0, 1, "Parameters 2 (invalid -> 0 + warning)" },
  };

  KmdCaseBegin("registry: HwFlipQueue value as DriverEntry loads it (Present NULL) matches the full load");
  RtlInitUnicodeString(&Path, g_SvcPath);
  for (ULONG i = 0; i < RTL_NUMBER_OF(Cases); i++) {
    BOOLEAN Present = (BOOLEAN)!Cases[i].WantPresent;
    BOOLEAN PresentOnly = (BOOLEAN)!Cases[i].WantPresent;
    ULONG   Value = 0xDEADBEEFu;
    ULONG   ValueOnly = 0xDEADBEEFu;

    KmdRegEnable(Cases[i].Keys);
    if (Cases[i].Set) {
      KmdRegSetDword(KMD_REG_PARAMETERS, L"HwFlipQueue", Cases[i].Val);
    }
    Mark = KmdLogMark();
    RkgHwfqReadSwitch(&Path);
    RkgHwfqLoadValue(&Present, &Value);
    RkgHwfqLoadValue(NULL, &ValueOnly);
    RkgHwfqLoadValue(&PresentOnly, NULL);
    KCHECK(Present == Cases[i].WantPresent && Value == Cases[i].WantValue && ValueOnly == Value &&
           PresentOnly == Present &&
           RkgHwfqCalcHook((uint32_t)RKG_DDI_LEVEL, (uint32_t)ValueOnly) == (Cases[i].WantValue == 1u ? 1u : 0u) &&
           KmdLogCount(Mark, "is not 0 or 1 -> treated as 0") == Cases[i].WantWarn,
      "%s: {Present, expected %d / actual %d}, {Value, expected %lu / actual %lu}, {Value with Present NULL, "
      "expected %lu / actual %lu}, {Present with Value NULL, expected %d / actual %d}, hook %u, warn %lu (want %lu)",
      Cases[i].What, (int)Cases[i].WantPresent, (int)Present, Cases[i].WantValue, Value, Value, ValueOnly,
      (int)Present, (int)PresentOnly, RkgHwfqCalcHook((uint32_t)RKG_DDI_LEVEL, (uint32_t)ValueOnly),
      KmdLogCount(Mark, "is not 0 or 1 -> treated as 0"), Cases[i].WantWarn);
  }
  // 恢复到缺省（键打不开 -> 没有这个值、0），避免残留影响后续用例
  KmdRegEnable(FALSE);
  RkgHwfqReadSwitch(&Path);
  KmdCaseEnd();
#endif
}

int main(int argc, char **argv)
{
  DRIVER_OBJECT   Driver;
  UNICODE_STRING  SvcPath;

  if (!KmdInit(argc, argv)) return 2;
  // 主机上 DriverEntry 不运行：这里交出驱动对象与服务键路径，log.c 才会去取两个键的位置（键本身由 kmd_stub.c 给）
  memset(&Driver, 0, sizeof(Driver));
  RtlInitUnicodeString(&SvcPath, g_SvcPath);
  GpuLogInit(&Driver, &SvcPath);
  TestNoKeys();
  TestReadOrder();
  TestWriteBack();
  TestSavedLog();
  TestOneShotRearm();
  TestStartLeftoverSwitch();
  TestTdrSoftResetFailSwitch();
  TestTdrSoftResetFailBoot();
  TestTermAckDropBoot();
  TestStartFailAtBoot();
  TestVrrPfnSwitches();
  TestGpuPvSwitch();
  TestVideoRtpmSwitch();
  TestHwfqSwitchLoad();
  return KmdFinish("test_kmd_reg");
}
