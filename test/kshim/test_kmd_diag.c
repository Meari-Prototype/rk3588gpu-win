// test_kmd_diag.c：诊断与注入开关的运行时重读（device.c 的 GpuDiagPhysAccessRefresh / GpuThermalSwitchesRefresh，
//   dispout_core.c 的 RkgDispFaultTestSwitchRefresh / RkgDispFlipRejectOnceRefresh / RkgDispFlipRejectOnceSet /
//   RkgDispReadTestCommitFail）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 这些开关不再"启动设备时读一次、改后重启 GPU 设备生效"，而是在用到时重读：0x811/0x812 每笔判定之前、
// VopMmuFaultTest 每次尝试注入之前、FlipRejectOnce 由热插拔线程每 1 s 重读（作写入 Escape 0xE0F 的后备）、
// GpuThermalTripC 与 GpuDvfs 由选档线程每 1 s。FlipRejectOnce 另可经 0xE0F 直接设定：RkgDispFlipRejectOnceSet 就是
// 处理函数 RkgEscDispFlipReject 的全部动作（处理函数只核入参、调它、填出参），用例从它设值，再经翻页真正的注入判定
// RkgDispFlipInjectHit 核对下一笔翻页的行为，而不是只看重读函数。
// 每个用例都是"运行中改值 → 下一次重读按新值"，取值用开发板实测值：
//   DiagPhysAccess 1 取自开发板安装结果（log-acl 切片读到 DiagPhysAccess REG_DWORD 0x1），
//   0 取自 escape-policy 的拒绝行 Parameters\DiagPhysAccess 0x0；
//   GpuThermalTripC 50 与 75、GPU 读数 75.7 C / 72.0 C 取自 docs/kmd/power/thermal/testing.md 的验证记录
//   （trip 75 时 GPU 75.7 C 起 594 -> 396 MHz 逐档降，停负载后 72.0 C 起 198 -> 297 MHz 逐档升）；
//   DispTestCommitFail 0x10（16）与 0x20（32）取自 docs/display/monitors/monitor-power/testing.md 的验证记录。
#include "kmd_test.h"
#include "../../driver/video.h"  // Dev->Vid 是指针，字段要驱动的 GPU_VIDEO：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
#include "dispout.h"
#include "vopmmu.h"         // RkgVopMmuSetReady：DRIVERCAPS 的光圈提交上限按 vop_mmu 就绪与否核对
#include "dispout_wb.h"       // 0xE10 的 Op、门禁与读出区间的纯函数与原因码
#include "dispout_hdmiqp.h"   // RKG_DISP_HDMIQP_HDMI_LEN / CMU_STATUS / PKT_EN 与 0x811 窗口的读取入口
#include "escape_calc.h"      // RkgEscPhysSwitch 的判定码（RKG_ESC_PHYS_*）与 RkgEscAdmit
#include "gputhermal.h"       // GpuThermalStep：开发板读数的降档 / 升档核对
#include "feature.h"          // feature.c 的开关、系统特性查询与特性表
#include "dispout_mpo.h"      // 窗口块偏移与窗口类别（显示诊断的图层计数）
#include "ddilevel.h"         // RKG_DDI_LEVEL 与 RkgDdiLevelInfo：WDDMDEVICECAPS 的期望值
#include "etw.h"              // etw.c 的 RkgEtwInit：注册失败码原样返回
#include "ureq.h"             // ureq.c 的嵌套对象范围与拷贝规则
#include <stdio.h>
#include <string.h>

// GpuLogInit 要的服务键路径；主机上没有这个键，log.c 只留副本，两个开关键由 kmd_stub.c 按类型给。
static const WCHAR g_SvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

// 一个零值显示上下文：只用到开关判定的几个字段，不建 MMIO。用完由调用者释放。
static PRKG_DISP DispAlloc(VOID)
{
  PRKG_DISP Disp = (PRKG_DISP)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Disp), RKG_DISP_POOL_TAG);

  if (Disp == NULL) kshim_fail("TEST", "ExAllocatePool2 (%u bytes) for RKG_DISP returned NULL", (unsigned)sizeof(*Disp));
  Disp->GpuDisplay = 1;
  return Disp;
}

static VOID DispFree(PRKG_DISP Disp)
{
  ExFreePoolWithTag(Disp, RKG_DISP_POOL_TAG);
}

// ---- 1. DiagPhysAccess：每笔 0x811、0x812 判定之前重读 ------------------------------------------------------
static VOID TestDiagPhysAccess(VOID)
{
  PGPU_DEVICE Dev;
  ULONG       State = 0xDEADBEEFu;
  ULONG       Value = 0xDEADBEEFu;
  ULONG       Mark;

  KmdCaseBegin("diag: diag phys access per escape");
  KmdRegEnable(TRUE);
  Dev = KmdDevAdd();

  // 缺省：没有这个值（发行版的两份 INF 不写它）
  GpuDiagPhysAccessRefresh(Dev, &State, &Value);
  KCHECK(State == RKG_ESC_PHYS_MISSING && Value == 0 && Dev->DiagPhysAccess == RKG_ESC_PHYS_MISSING,
    "no DiagPhysAccess: state %lu, value 0x%lx, adapter %lu (want RKG_ESC_PHYS_MISSING, 0, RKG_ESC_PHYS_MISSING)",
    State, Value, Dev->DiagPhysAccess);

  // 开发板实测：安装脚本写 1（log-acl 的 reg query 读到 DiagPhysAccess REG_DWORD 0x1）
  Mark = KmdLogMark();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 1);
  GpuDiagPhysAccessRefresh(Dev, &State, &Value);
  KCHECK(State == RKG_ESC_PHYS_ON && Value == 1 && Dev->DiagPhysValue == 1,
    "set DiagPhysAccess 1 at runtime: state %lu, value 0x%lx, adapter value 0x%lx (want on, 1, 1)",
    State, Value, Dev->DiagPhysValue);
  KCHECK(KmdLogCount(Mark, "escape diag phys access: Parameters\\DiagPhysAccess off (the value is absent) -> on (0x0 -> 0x1);") == 1,
    "the change to 1 is logged once: %lu line(s)", KmdLogCount(Mark, "escape diag phys access:"));

  // 开发板实测：escape-policy 组首把开关写成 0，拒绝行写出 Parameters\DiagPhysAccess 0x0
  Mark = KmdLogMark();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 0);
  GpuDiagPhysAccessRefresh(Dev, &State, &Value);
  KCHECK(State == RKG_ESC_PHYS_NOT_ONE && Value == 0,
    "set DiagPhysAccess 0 at runtime: state %lu, value 0x%lx (want off, 0)", State, Value);
  KCHECK(KmdLogCount(Mark, "escape diag phys access: Parameters\\DiagPhysAccess on -> off (the value is not 1) (0x1 -> 0x0);") == 1,
    "the change to 0 is logged once: %lu line(s)", KmdLogCount(Mark, "escape diag phys access:"));

  // 值没变时不写日志（每一笔 0x811、0x812 都读一次注册表，不能每笔落一行）
  Mark = KmdLogMark();
  GpuDiagPhysAccessRefresh(Dev, &State, &Value);
  KCHECK(State == RKG_ESC_PHYS_NOT_ONE && KmdLogCount(Mark, "escape diag phys access:") == 0,
    "the same value reads again without a log line: %lu line(s)", KmdLogCount(Mark, "escape diag phys access:"));

  // 运行中改回 1：下一次判定即按新值
  KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 1);
  GpuDiagPhysAccessRefresh(Dev, &State, &Value);
  KCHECK(State == RKG_ESC_PHYS_ON && Value == 1, "changed back to 1 at runtime: state %lu, value 0x%lx", State, Value);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 2. VopMmuFaultTest：每次尝试注入之前重读 ---------------------------------------------------------------
static VOID TestVopMmuFaultSwitch(VOID)
{
  PRKG_DISP Disp;
  ULONG     Ret;
  ULONG     Mark;

  KmdCaseBegin("diag: vopmmu fault test per attempt");
  KmdRegEnable(TRUE);
  Disp = DispAlloc();

  Ret = RkgDispFaultTestSwitchRefresh(Disp);
  KCHECK(Ret == 0, "no VopMmuFaultTest: effective %lu (want 0)", Ret);

  // 运行中把开关设成 1：下一次尝试（RkgDispFaultTestTry 先调本函数）按 1，不必重启 GPU 设备
  Mark = KmdLogMark();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VopMmuFaultTest", 1);
  Ret = RkgDispFaultTestSwitchRefresh(Disp);
  KCHECK(Ret == 1, "set VopMmuFaultTest 1 at runtime: effective %lu (want 1)", Ret);
  KCHECK(KmdLogCount(Mark, "disp: VopMmuFaultTest 0 -> 1 (Parameters\\VopMmuFaultTest is read again before each injection "
         "attempt)") == 1,
    "the change to 1 is logged once with the read-again timing: %lu line(s)",
    KmdLogCount(Mark, "disp: VopMmuFaultTest 0 -> 1"));

  KmdRegSetDword(KMD_REG_PARAMETERS, L"VopMmuFaultTest", 2);
  Ret = RkgDispFaultTestSwitchRefresh(Disp);
  KCHECK(Ret == 2, "set VopMmuFaultTest 2 at runtime: effective %lu (want 2)", Ret);

  // 值 3 与其它取值都不注入（与建立上下文时的判据相同）
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VopMmuFaultTest", 3);
  Ret = RkgDispFaultTestSwitchRefresh(Disp);
  KCHECK(Ret == 0, "set VopMmuFaultTest 3 at runtime: effective %lu (want 0)", Ret);

  // 显示 DDI 没挂（GpuDisplay 0）时不读注册表，按 0
  Disp->GpuDisplay = 0;
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VopMmuFaultTest", 2);
  Ret = RkgDispFaultTestSwitchRefresh(Disp);
  KCHECK(Ret == 0, "GpuDisplay 0 with VopMmuFaultTest 2: effective %lu (want 0)", Ret);

  DispFree(Disp);
  KmdCaseEnd();
}

// ---- 3. FlipRejectOnce：经写入 Escape 0xE0F 设定之后下一笔翻页立即按新值；1 s 重读注册表作后备 ----------------
static VOID TestFlipRejectOnce(VOID)
{
  PRKG_DISP Disp;
  ULONG     Ret;
  ULONG     Mark;

  KmdCaseBegin("diag: flip reject once set by escape then the next flip");
  KmdRegEnable(TRUE);
  Disp = DispAlloc();

  Ret = RkgDispFlipRejectOnceRefresh(Disp);
  KCHECK(Ret == 0 && RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce) == 0 && Disp->Flip.FlipRejectOnceReg == 0,
    "no FlipRejectOnce: registry %lu, stored %lu, last registry %lu (want 0, 0, 0)", Ret,
    RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce), Disp->Flip.FlipRejectOnceReg);
  KCHECK(!RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "no switch: the entry flip is not injected");

  // 经 0xE0F 的同一个写入口设成 1：下一笔入口翻页按"段号不是 2"注入一次，再下一笔不再注入（一次性语义）
  Mark = KmdLogMark();
  Ret = RkgDispFlipRejectOnceSet(Disp, 1);
  KCHECK(Ret == 1 && RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce) == 1 &&
         !RKG_DISP_FLIP_REJECT_ISDONE(Disp->Flip.FlipRejectOnce),
    "escape sets FlipRejectOnce 1: returned %lu, stored %lu, done %u (want 1, 1, 0)", Ret,
    RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce), RKG_DISP_FLIP_REJECT_ISDONE(Disp->Flip.FlipRejectOnce));
  KCHECK(KmdLogCount(Mark, "disp: FlipRejectOnce 0 -> 1 (set by escape 0xE0F, the next flip uses it") == 1,
    "the escape setting is logged once with its timing: %lu line(s)",
    KmdLogCount(Mark, "disp: FlipRejectOnce 0 -> 1 (set by escape 0xE0F"));
  KCHECK(RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "the next entry flip is injected once after the escape set 1");
  KCHECK(!RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "the flip after the injected one is not injected again (one shot)");

  // 注册表里仍是没有这个值：1 s 重读只在注册表的值变过时换掉上下文里的字，经 Escape 设的值不被它盖掉
  Ret = RkgDispFlipRejectOnceRefresh(Disp);
  KCHECK(Ret == 0 && RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce) == 1,
    "the 1 s registry reread keeps the escape value: registry %lu, stored %lu (want 0, 1)", Ret,
    RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce));

  // 同一个值再设一次就再给一次注入机会
  RkgDispFlipRejectOnceSet(Disp, 1);
  KCHECK(RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "setting 1 again re-arms one injection");

  // 设成 2：下一笔每帧翻页（写点之前已有叠加窗口笔进影子寄存器）按"写点拒绝"注入一次；值 2 不在入口注入
  RkgDispFlipRejectOnceSet(Disp, 2);
  KCHECK(!RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "value 2 does not inject at the entry");
  KCHECK(RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_PERFRAME, 1, 0, FALSE, 0),
    "the next per-frame flip is injected at the base write point after the escape set 2");
  KCHECK(!RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_PERFRAME, 1, 0, FALSE, 0),
    "the per-frame flip after the injected one is not injected again (one shot)");

  // 运行中写注册表 1：注册表的值变过，下一次 1 s 重读按 1 换掉上下文里的字（后备），入口注入一次
  KmdRegSetDword(KMD_REG_PARAMETERS, L"FlipRejectOnce", 1);
  Mark = KmdLogMark();
  Ret = RkgDispFlipRejectOnceRefresh(Disp);
  KCHECK(Ret == 1 && RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce) == 1 && Disp->Flip.FlipRejectOnceReg == 1 &&
         !RKG_DISP_FLIP_REJECT_ISDONE(Disp->Flip.FlipRejectOnce),
    "registry 1 read at runtime: returned %lu, stored %lu, last registry %lu, done %u (want 1, 1, 1, 0)", Ret,
    RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce), Disp->Flip.FlipRejectOnceReg,
    RKG_DISP_FLIP_REJECT_ISDONE(Disp->Flip.FlipRejectOnce));
  KCHECK(KmdLogCount(Mark, "disp: FlipRejectOnce 2 -> 1 (Parameters\\FlipRejectOnce is read again every second") == 1,
    "the registry change is logged once with the reread timing: %lu line(s)",
    KmdLogCount(Mark, "disp: FlipRejectOnce 2 -> 1"));
  KCHECK(RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "the next entry flip is injected once after the registry set 1");

  // 删去这个值：下一次重读回到 0（不注入）
  KmdRegClear();
  KmdRegEnable(TRUE);
  Ret = RkgDispFlipRejectOnceRefresh(Disp);
  KCHECK(Ret == 0 && RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce) == 0 && Disp->Flip.FlipRejectOnceReg == 0,
    "delete FlipRejectOnce: registry %lu, stored %lu (want 0, 0)", Ret,
    RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce));
  KCHECK(!RkgDispFlipInjectHit(Disp, 0, 0, RKG_DISP_FLIP_PATH_ENTRY, 0, 0, FALSE, 0),
    "delete FlipRejectOnce: the entry flip is not injected");

  // 经 Escape 设 0：关掉注入；已命中位也清掉，同一个字里没有残留
  RkgDispFlipRejectOnceSet(Disp, 0);
  KCHECK(RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce) == 0 && !RKG_DISP_FLIP_REJECT_ISDONE(Disp->Flip.FlipRejectOnce),
    "escape sets 0: stored %lu, done %u (want 0, 0)", RKG_DISP_FLIP_REJECT_VALUE(Disp->Flip.FlipRejectOnce),
    RKG_DISP_FLIP_REJECT_ISDONE(Disp->Flip.FlipRejectOnce));

  DispFree(Disp);
  KmdCaseEnd();
}

// ---- 4. DispTestCommitFail：每次提交与第一个口每次上电都读（本来已是运行时开关） -------------------------------
static VOID TestDispTestCommitFail(VOID)
{
  PRKG_DISP Disp;
  ULONG     Ret;

  KmdCaseBegin("diag: disp test commit fail per commit");
  KmdRegEnable(TRUE);
  Disp = DispAlloc();

  KmdRegSetDword(KMD_REG_PARAMETERS, L"DispTestCommitFail", 0x10);   // 开发板实测 16：第一个口上电请求模式失败
  Ret = RkgDispReadTestCommitFail(Disp);
  KCHECK(Ret == 0x10 && Disp->Test.TestCommitFail == 0x10, "DispTestCommitFail 0x10: returned 0x%lx, field 0x%lx (want 0x10)",
    Ret, Disp->Test.TestCommitFail);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"DispTestCommitFail", 0x20);   // 开发板实测 32：第一个口上电每次尝试都失败
  Ret = RkgDispReadTestCommitFail(Disp);
  KCHECK(Ret == 0x20 && Disp->Test.TestCommitFail == 0x20,
    "changed to 0x20 before the next commit: returned 0x%lx, field 0x%lx (want 0x20)", Ret, Disp->Test.TestCommitFail);

  KmdRegClear();
  KmdRegEnable(TRUE);
  Ret = RkgDispReadTestCommitFail(Disp);
  KCHECK(Ret == 0 && Disp->Test.TestCommitFail == 0,
    "delete DispTestCommitFail: returned 0x%lx, field 0x%lx (want 0)", Ret, Disp->Test.TestCommitFail);

  DispFree(Disp);
  KmdCaseEnd();
}

// ---- 5. 温控门限与固定档：选档线程每 1 s 重读 -------------------------------------------------------------------
static VOID TestThermalSwitches(VOID)
{
  PGPU_DEVICE Dev;

  KmdCaseBegin("diag: thermal switches per second");
  KmdRegEnable(TRUE);
  Dev = KmdDevAdd();
  Dev->ThermalTripC = 85;
  Dev->GpuDvfs = 1;

  // 开发板实测：温度门限 50 与 75，分别是切片压空闲温度与验证记录里的门限
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuThermalTripC", 50);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuDvfs", 0);
  GpuThermalSwitchesRefresh(Dev);
  KCHECK(Dev->ThermalTripC == 50 && Dev->GpuDvfs == 0,
    "set GpuThermalTripC 50, GpuDvfs 0 at runtime: trip %lu C, dvfs %lu (want 50, 0)", Dev->ThermalTripC, Dev->GpuDvfs);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuThermalTripC", 75);
  GpuThermalSwitchesRefresh(Dev);
  KCHECK(Dev->ThermalTripC == 75, "change GpuThermalTripC 50 -> 75 at runtime: trip %lu C (want 75)", Dev->ThermalTripC);

  // 表外值夹到最近的边界（40 -> 50，90 -> 85），与启动时的判据相同
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuThermalTripC", 40);
  GpuThermalSwitchesRefresh(Dev);
  KCHECK(Dev->ThermalTripC == 50, "GpuThermalTripC 40 at runtime: trip %lu C (want the lower bound 50)", Dev->ThermalTripC);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuThermalTripC", 90);
  GpuThermalSwitchesRefresh(Dev);
  KCHECK(Dev->ThermalTripC == 85, "GpuThermalTripC 90 at runtime: trip %lu C (want the upper bound 85)", Dev->ThermalTripC);

  // 删去两个值：回到缺省 85 C 与按负载选档
  KmdRegClear();
  KmdRegEnable(TRUE);
  GpuThermalSwitchesRefresh(Dev);
  KCHECK(Dev->ThermalTripC == 85 && Dev->GpuDvfs == 1,
    "delete both values: trip %lu C, dvfs %lu (want the defaults 85 and 1)", Dev->ThermalTripC, Dev->GpuDvfs);

  // 参数键打不开时保持当前值（一次读失败不把测试中的门限改回缺省）
  KmdRegEnable(FALSE);
  Dev->ThermalTripC = 75;
  GpuThermalSwitchesRefresh(Dev);
  KCHECK(Dev->ThermalTripC == 75, "unreadable Parameters key keeps the current trip: %lu C (want 75)", Dev->ThermalTripC);

  // 开发板实测的降档与升档输入：GPU 75.7 C、门限 75 C 时 594 -> 396 MHz；停负载后 72.0 C 起 198 -> 297
  KCHECK(GpuThermalStep(594u, 757, 75u, 594u) == 396u,
    "board reading 75.7 C at trip 75 C: thermal cap 594 -> %u MHz (want 396)",
    GpuThermalStep(594u, 757, 75u, 594u));
  KCHECK(GpuThermalStep(198u, 720, 75u, 594u) == 297u,
    "board reading 72.0 C at trip 75 C: thermal cap 198 -> %u MHz (want 297)",
    GpuThermalStep(198u, 720, 75u, 594u));

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 6. 0x811 的 HDMI 只读窗口：14 字许可表、跨段、端口未点亮、开关为 0、映射与时钟守卫、读回 ------------------
// 输入的帧取主机单测 D115/D116 的值（由开发板实测的 Pixio EDID 算出）：AVI 的 BT.2020 帧 0x82 02 0D 3D 02 C0 60 10
// 打包成五个字，DRM 的 Pixio 帧打包成八个字（校验和 0x6E）；PKT_EN 用 D116 的 0x00003008 与 0x00023008。
// CMU_STATUS 用开发板实测的 0x255（三路时钟全开）与 0x26A（三路都关，off 位 0x2A）。
static VOID TestHdmiPhysWindow(VOID)
{
  static const uint32_t AviWant[5] = { 0x000D0200u, 0x60C0023Du, 0x00000010u, 0x00000000u, 0x00000000u };
  static const uint32_t DrmWant[8] = { 0x001A0100u, 0x6B00026Eu, 0xD53D6B83u, 0xCD7D1F34u,
                                       0xA706DE1Cu, 0x693C463Cu, 0x00051102u, 0x00000000u };
  PRKG_DISP                  Disp;
  RKG_DISP_HDMI_PKT_RESULT   R;
  volatile UCHAR            *Win0;
  volatile UCHAR            *Win1;
  ULONG                      Out[8];
  ULONG                      I;
  uint32_t                   Bad;
  RKG_ESC_ADMIT_IN           Ad;

  KmdCaseBegin("diag: 0x811 hdmi window");
  KmdRegEnable(TRUE);
  Disp = DispAlloc();

  // ---- 许可表：14 个字逐个通过；整段在段内也通过；表外相邻偏移与跨段被拒 ----
  Bad = 0u;
  if (RkgDispCalcHdmiDiagWindow(0xAA8u, 1u) != RKG_DISP_HDMI_DIAG_WIN_OK) Bad++;
  for (I = 0u; I < 5u; I++) {
    if (RkgDispCalcHdmiDiagWindow(0xBE0u + 4u * I, 1u) != RKG_DISP_HDMI_DIAG_WIN_OK) Bad++;
  }
  for (I = 0u; I < 8u; I++) {
    if (RkgDispCalcHdmiDiagWindow(0xC60u + 4u * I, 1u) != RKG_DISP_HDMI_DIAG_WIN_OK) Bad++;
  }
  KCHECK(Bad == 0u, "the 14 packet words 0xaa8, 0xbe0-0xbf0 and 0xc60-0xc7c are all readable: %u bad", Bad);
  KCHECK(RkgDispCalcHdmiDiagWindow(0xBE0u, 5u) == RKG_DISP_HDMI_DIAG_WIN_OK &&
         RkgDispCalcHdmiDiagWindow(0xC60u, 8u) == RKG_DISP_HDMI_DIAG_WIN_OK,
         "a whole segment (five AVI words, eight DRM words) is readable in one request");
  KCHECK(RkgDispCalcHdmiDiagWindow(0xAA4u, 1u) == RKG_DISP_HDMI_DIAG_WIN_DENIED &&
         RkgDispCalcHdmiDiagWindow(0xBF4u, 1u) == RKG_DISP_HDMI_DIAG_WIN_DENIED &&
         RkgDispCalcHdmiDiagWindow(0xC80u, 1u) == RKG_DISP_HDMI_DIAG_WIN_DENIED,
         "offsets next to the table (0xaa4, 0xbf4, 0xc80) are denied");
  KCHECK(RkgDispCalcHdmiDiagWindow(0xBE0u, 6u) == RKG_DISP_HDMI_DIAG_WIN_CROSS &&
         RkgDispCalcHdmiDiagWindow(0xAA8u, 2u) == RKG_DISP_HDMI_DIAG_WIN_CROSS &&
         RkgDispCalcHdmiDiagWindow(0xC60u, 9u) == RKG_DISP_HDMI_DIAG_WIN_CROSS,
         "a request that leaves the segment (0xbe0+6, 0xaa8+2, 0xc60+9) crosses and is refused");
  KCHECK(strcmp(RkgDispCalcHdmiDiagWindowName(RKG_DISP_HDMI_DIAG_WIN_OK), "allowed") == 0 &&
         strcmp(RkgDispCalcHdmiDiagWindowName(RKG_DISP_HDMI_DIAG_WIN_DENIED), "offset not in the 14-word table") == 0 &&
         strcmp(RkgDispCalcHdmiDiagWindowName(RKG_DISP_HDMI_DIAG_WIN_CROSS),
                "the request crosses the permitted segment") == 0 &&
         strcmp(RkgDispCalcHdmiDiagWindowName(0xFFu), "unknown") == 0,
         "every window reason has an english name, the first undefined one says unknown");

  // ---- 开关 DiagPhysAccess 为 0：分发层在到窗口之前就按 PHYS_OFF 拒绝（三个关状态各一遍）----
  RtlZeroMemory(&Ad, sizeof(Ad));
  Ad.Code = RKGPU_ESC_READ_PHYS;
  Ad.Flags = RKGPU_ESCF_DIAG2;
  Ad.HasDevice = 1u;
  Ad.DeviceAdmin = 1u;
  Ad.ThreadAdmin = 1u;
  Ad.CallerVm = 0u;
  Ad.PhysState = RKG_ESC_PHYS_ON;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_OK, "0x811 with DiagPhysAccess on is admitted: %lu", RkgEscAdmit(&Ad));
  Ad.PhysState = RKG_ESC_PHYS_NOT_ONE;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_PHYS_OFF, "0x811 with DiagPhysAccess 0 is refused as phys off: %lu",
         RkgEscAdmit(&Ad));
  Ad.PhysState = RKG_ESC_PHYS_MISSING;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_PHYS_OFF, "0x811 with DiagPhysAccess absent is refused as phys off: %lu",
         RkgEscAdmit(&Ad));
  Ad.PhysState = RKG_ESC_PHYS_WRONG_TYPE;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_PHYS_OFF, "0x811 with DiagPhysAccess not a REG_DWORD is refused as phys off: %lu",
         RkgEscAdmit(&Ad));

  // ---- 端口未点亮：一笔都不映射、不读控制器（没有登记任何 MMIO 窗口，映射会失败；这里先证明没走到映射）----
  Disp->Port0.Port0AppliedValid = 0u;
  kshim_mmio_trace_clear();
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, 0xAA8u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_NOT_LIT &&
         R.CmuValid == 0u && kshim_mmio_trace_count() == 0u,
         "port 0 not lit: reason %lu, cmu valid %lu, %lu mmio access(es) (want not lit, 0, 0)", R.Reason, R.CmuValid,
         kshim_mmio_trace_count());
  // 第二个口同样：VP1 没有点亮记录
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT1, 0xAA8u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_NOT_LIT &&
         kshim_mmio_trace_count() == 0u, "port 1 not lit (VP1 stage 0): reason %lu, %lu mmio access(es)", R.Reason,
         kshim_mmio_trace_count());
  // 显示器关着（PortPowerOff 非 0）：与没点亮分开，同样不映射
  Disp->Port0.Port0AppliedValid = 1u;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1u;
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, 0xAA8u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_POWER_OFF &&
         kshim_mmio_trace_count() == 0u, "port 0 lit but powered off: reason %lu, %lu mmio access(es)", R.Reason,
         kshim_mmio_trace_count());
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0u;
  // 端口点亮但没有可映射的控制器窗：映射失败，一个寄存器都不读
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, 0xAA8u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_MAP &&
         kshim_mmio_trace_count() == 0u, "lit port without a map: reason %lu (want map failure), %lu mmio access(es)",
         R.Reason, kshim_mmio_trace_count());

  // ---- 登记两个控制器窗（与板上同一个基址与一页长），先关时钟：只读 CMU_STATUS，一个许可偏移都不读 ----
  Win0 = kshim_mmio_add("hdmi0", RkgDispPortHw[RKG_DISP_PORT0].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, NULL, NULL, NULL);
  Win1 = kshim_mmio_add("hdmi1", RkgDispPortHw[RKG_DISP_PORT1].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, NULL, NULL, NULL);
  KCHECK(Win0 != NULL && Win1 != NULL, "two virtual controller windows registered");
  kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS, 0x0000026Au);  // 开发板实测：三路都关
  kshim_mmio_trace_clear();
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, 0xAA8u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_CLOCKS &&
         R.CmuValid == 1u && R.Cmu == 0x0000026Au && R.ClkOff == (0x0000026Au & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK),
         "clocks off (board 0x26a): reason %lu, cmu 0x%08lx, off 0x%02lx", R.Reason, R.Cmu, R.ClkOff);
  KCHECK(kshim_mmio_trace_count() == 1u &&
         kshim_mmio_trace_at(0)->Pa == RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS &&
         !kshim_mmio_trace_at(0)->Write,
         "clocks off leaves one read (CMU_STATUS only): %lu access(es)", kshim_mmio_trace_count());
  // 守卫在许可表之前判：时钟关着时表外的偏移同样报 clocks off，不报 denied
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, 0xC80u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_CLOCKS,
         "clocks off is judged before the table: reason %lu (want clocks off)", R.Reason);

  // ---- 时钟全开（开发板实测 0x255）：表内读回 D115/D116 的真实字；表外与跨段在守卫之后被拒 ----
  kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS, 0x00000255u);
  kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_PKT_EN, 0x00023008u);   // AVI 与 DRM 都使能
  for (I = 0u; I < 5u; I++) {
    kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_AVI_CONTENTS0 + 4u * I, AviWant[I]);
  }
  for (I = 0u; I < 8u; I++) {
    kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_DRMI_CONTENTS0 + 4u * I, DrmWant[I]);
  }
  kshim_mmio_trace_clear();
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, RKG_DISP_HDMIQP_PKT_EN, 1u, Out, &R) && Out[0] == 0x00023008u &&
         R.Reason == RKG_DISP_HDMIQP_PKT_OK, "pkt_en 0xaa8 reads 0x%08lx (want 0x00023008): reason %lu", Out[0], R.Reason);
  Bad = 0u;
  RtlZeroMemory(Out, sizeof(Out));
  KCHECK(RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, RKG_DISP_HDMIQP_AVI_CONTENTS0, 5u, Out, &R), "avi five words read: reason %lu",
         R.Reason);
  for (I = 0u; I < 5u; I++) { if (Out[I] != AviWant[I]) Bad++; }
  KCHECK(Bad == 0u, "avi words match the D116 bt2020 frame: %u bad", Bad);
  RtlZeroMemory(Out, sizeof(Out));
  KCHECK(RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, RKG_DISP_HDMIQP_DRMI_CONTENTS0, 8u, Out, &R),
         "drm eight words read: reason %lu", R.Reason);
  Bad = 0u;
  for (I = 0u; I < 8u; I++) { if (Out[I] != DrmWant[I]) Bad++; }
  KCHECK(Bad == 0u, "drm words match the D116 pixio frame: %u bad", Bad);
  KCHECK(kshim_mmio_trace_count() >= 1u &&
         kshim_mmio_trace_at(0)->Pa == RkgDispPortHw[RKG_DISP_PORT0].HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS,
         "the clock guard read comes first (%lu access(es) traced)", kshim_mmio_trace_count());
  kshim_mmio_trace_clear();
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, 0xAA4u, 1u, Out, &R) && R.Reason == RKG_DISP_HDMIQP_PKT_DENIED &&
         kshim_mmio_trace_count() == 1u, "table offsets outside the list are denied after the guard: reason %lu, %lu read(s)",
         R.Reason, kshim_mmio_trace_count());
  RtlZeroMemory(&R, sizeof(R));
  kshim_mmio_trace_clear();
  KCHECK(!RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT0, RKG_DISP_HDMIQP_AVI_CONTENTS0, 6u, Out, &R) &&
         R.Reason == RKG_DISP_HDMIQP_PKT_CROSS && kshim_mmio_trace_count() == 1u,
         "a five-word segment with count 6 crosses after the guard: reason %lu, %lu read(s)", R.Reason,
         kshim_mmio_trace_count());

  // ---- 第二个口走端口表里的另一个控制器：读 0xAA8，读回值来自 hdmi1 的窗口 ----
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0u;
  kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT1].HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS, 0x00000255u);
  kshim_mmio_poke32(RkgDispPortHw[RKG_DISP_PORT1].HdmiPa + RKG_DISP_HDMIQP_PKT_EN, 0x00002000u);   // 只有 AVI 使能
  kshim_mmio_trace_clear();
  RtlZeroMemory(&R, sizeof(R));
  KCHECK(RkgDispHdmiQpPktRead(Disp, RKG_DISP_PORT1, RKG_DISP_HDMIQP_PKT_EN, 1u, Out, &R) && Out[0] == 0x00002000u,
         "port 1 reads its own controller at 0x%016llx: pkt_en 0x%08lx (want 0x00002000)", (unsigned long long)RkgDispPortHw[RKG_DISP_PORT1].HdmiPa,
         Out[0]);
  KCHECK(kshim_mmio_trace_at(0)->Pa == RkgDispPortHw[RKG_DISP_PORT1].HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS,
         "port 1 maps the hdmi1 window, not hdmi0");

  // ---- 读取入口不建常驻映射：上下文里的两个窗口仍是空的；所有映射在本笔返回前已解开（case 结束核对泄漏）----
  KCHECK(Disp->Hdmi[RKG_DISP_PORT0] == NULL && Disp->Hdmi[RKG_DISP_PORT1] == NULL,
         "no persistent controller mapping is left in the display context");

  DispFree(Disp);
  KmdCaseEnd();
}

// 调一次 0xE10 的处理函数：不建 MMIO。InBytes / BufBytes 用来核"入参大小不符"与"出参容量不足"的防御；
//   有显示上下文的用例由调用者给一个只初始化了 Lock 的假上下文（读出不碰寄存器）。硬件序列不进主机单测。
static ULONG
WbCall (PGPU_DEVICE Dev, uint32_t Op, uint32_t Port, uint32_t Offset, uint32_t Bytes, ULONG InBytes, ULONG BufBytes,
        rkgpu_esc_disp_wb_out *Out)
{
  static char             Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16];
  rkgpu_esc_disp_wb_in    In;
  RKG_REQ                 Req;
  ULONG                   OutBytes = 0;

  memset(&In, 0, sizeof(In));
  In.Op = Op;
  In.Port = Port;
  In.Offset = Offset;
  In.Bytes = Bytes;
  memset(&Req, 0, sizeof(Req));
  Req.Dev = Dev;
  Req.Code = RKGPU_ESC_DISP_WB;
  Req.EscapeCode = RKGPU_ESC_DISP_WB;
  Req.In = &In;
  Req.InSize = InBytes;
  Req.Buffer = (rkgpu_esc_hdr *)Buf;
  Req.Size = (BufBytes == 0u || BufBytes > sizeof(Buf)) ? (ULONG)sizeof(Buf) : BufBytes;
  memset(Buf, 0, sizeof(Buf));
  (VOID)RkgEscDispWb(Dev, &Req, &OutBytes);
  if (Out != NULL) {
    *Out = *(const rkgpu_esc_disp_wb_out *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  }
  return OutBytes;
}

// ---- 7. 0xE10 DISP_WB 的纯函数与拒绝：Op、端口、前提次序、读出区间、原因名，以及开关与没有显示上下文 -----------
static VOID TestDispWb(VOID)
{
  PGPU_DEVICE             Dev;
  PRKG_DISP               Disp;
  rkgpu_esc_disp_wb_out   Out;
  ULONG                   OutBytes;
  RKG_ESC_ADMIT_IN        Ad;

  KmdCaseBegin("diag: 0xE10 disp wb");
  KmdRegEnable(TRUE);

  // ---- 纯函数：Op 与端口 ----
  KCHECK(RkgDispCalcWbArg(RKGPU_DISP_WB_OP_CALIBRATE, RKG_DISP_PORT0) == RKG_DISP_WB_OK &&
         RkgDispCalcWbArg(RKGPU_DISP_WB_OP_CAPTURE, RKG_DISP_PORT1) == RKG_DISP_WB_OK &&
         RkgDispCalcWbArg(RKGPU_DISP_WB_OP_READ, RKG_DISP_PORT0) == RKG_DISP_WB_OK &&
         RkgDispCalcWbArg(RKGPU_DISP_WB_OP_RELEASE, RKG_DISP_PORT1) == RKG_DISP_WB_OK,
         "the four operations on the two ports are accepted");
  KCHECK(RkgDispCalcWbArg(0u, RKG_DISP_PORT0) == RKG_DISP_WB_BAD_OP &&
         RkgDispCalcWbArg(5u, RKG_DISP_PORT0) == RKG_DISP_WB_BAD_OP,
         "Op 0 and 5 are refused as bad op");
  KCHECK(RkgDispCalcWbArg(RKGPU_DISP_WB_OP_CAPTURE, RKG_DISP_PORT_COUNT) == RKG_DISP_WB_BAD_PORT &&
         RkgDispCalcWbArg(RKGPU_DISP_WB_OP_CAPTURE, 3u) == RKG_DISP_WB_BAD_PORT,
         "a port outside the port table (2, 3) is refused as bad port");
  KCHECK(sizeof(rkgpu_esc_disp_wb_in) == 16u && sizeof(rkgpu_esc_disp_wb_out) == 96u,
         "the in args are %u bytes and the fixed out block is %u bytes (the code table checks the in size per escape)",
         (unsigned)sizeof(rkgpu_esc_disp_wb_in), (unsigned)sizeof(rkgpu_esc_disp_wb_out));

  // ---- 纯函数：前提按次序，每一项单独失败 ----
  KCHECK(RkgDispCalcWbGate(RKG_DISP_PORT0, 1u, 1u, 1u, 1u, 1u, RKG_DISP_WB_POL_VENDOR) == RKG_DISP_WB_OK,
         "every premise true is accepted");
  KCHECK(RkgDispCalcWbGate(RKG_DISP_PORT0, 0u, 1u, 1u, 1u, 1u, RKG_DISP_WB_POL_VENDOR) == RKG_DISP_WB_NOT_D0 &&
         RkgDispCalcWbGate(RKG_DISP_PORT0, 1u, 0u, 1u, 1u, 1u, RKG_DISP_WB_POL_VENDOR) == RKG_DISP_WB_NO_CONTEXT &&
         RkgDispCalcWbGate(RKG_DISP_PORT0, 1u, 1u, 0u, 1u, 1u, RKG_DISP_WB_POL_VENDOR) == RKG_DISP_WB_PORT_OFF &&
         RkgDispCalcWbGate(RKG_DISP_PORT0, 1u, 1u, 1u, 0u, 1u, RKG_DISP_WB_POL_VENDOR) == RKG_DISP_WB_NO_LAYER &&
         RkgDispCalcWbGate(RKG_DISP_PORT0, 1u, 1u, 1u, 1u, 0u, RKG_DISP_WB_POL_VENDOR) == RKG_DISP_WB_MMU_NOT_READY &&
         RkgDispCalcWbGate(RKG_DISP_PORT0, 1u, 1u, 1u, 1u, 1u, RKG_DISP_WB_POL_UNKNOWN) == RKG_DISP_WB_POLARITY,
         "each premise fails on its own in the documented order");
  // D0 先于显示上下文与端口：同时不成立时报最前的一项
  KCHECK(RkgDispCalcWbGate(RKG_DISP_PORT0, 0u, 0u, 0u, 0u, 0u, RKG_DISP_WB_POL_UNKNOWN) == RKG_DISP_WB_NOT_D0,
         "the first failing premise (D0) is reported, not a later one");

  // ---- 纯函数：读出区间（缓冲 8 MiB，信封余量按 1 MiB 减头与固定部分）----
  KCHECK(RkgDispCalcWbReadRange(0u, 8u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_OK,
         "offset 0, 8 bytes is inside the buffer");
  KCHECK(RkgDispCalcWbReadRange(0x7FFFF8u, 8u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_OK,
         "the last 8 bytes of the buffer are readable");
  KCHECK(RkgDispCalcWbReadRange(0x7FFFFCu, 4u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_OK &&
         RkgDispCalcWbReadRange(0x800000u, 4u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_READ_RANGE &&
         RkgDispCalcWbReadRange(0x7FFFF8u, 12u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_READ_RANGE,
         "an offset at or past the end and a count that crosses it are out of range");
  KCHECK(RkgDispCalcWbReadRange(2u, 4u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_READ_RANGE &&
         RkgDispCalcWbReadRange(0u, 2u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_READ_RANGE &&
         RkgDispCalcWbReadRange(0u, 0u, 0x800000u, (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_READ_RANGE,
         "an offset or count not a multiple of 4, or zero bytes, is out of range");
  KCHECK(RkgDispCalcWbReadRange(0u, (uint32_t)RKGPU_DISP_WB_READ_MAX + 4u, 0x800000u,
                               (uint32_t)RKGPU_DISP_WB_READ_MAX) == RKG_DISP_WB_READ_SIZE,
         "a count past the escape room is refused as too large for the buffer");

  // ---- 原因名：新增的码各有一条固定英文名 ----
  KCHECK(strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_NO_CONTEXT), "the display context is absent") == 0 &&
         strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_CALIB_BAD), "the calibration saw neither polarity reading") == 0 &&
         strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_BAD_OP),
                "the operation is not one of calibrate, capture, read, release") == 0 &&
         strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_READ_RANGE),
                "the read offset and byte count are outside the frame buffer") == 0 &&
         strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_READ_NONE), "no capture has succeeded yet") == 0 &&
         strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_READ_SIZE),
                "the read byte count does not fit the escape buffer") == 0 &&
         strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_ALLOC),
                "the frame buffer pages or mapping are not available") == 0,
         "every new reason code has an english name");

  // ---- 管理员位：0xE10 是管理级码，缺 hDevice 与缺管理员位分别拒绝 ----
  RtlZeroMemory(&Ad, sizeof(Ad));
  Ad.Code = RKGPU_ESC_DISP_WB;
  Ad.Flags = RKGPU_ESCF_DIAG2;
  Ad.HasDevice = 1u;
  Ad.DeviceAdmin = 1u;
  Ad.ThreadAdmin = 1u;
  Ad.CallerVm = 0u;
  Ad.PhysState = RKG_ESC_PHYS_ON;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_OK, "0xE10 with an admin device and admin thread is admitted: %lu",
         RkgEscAdmit(&Ad));
  Ad.HasDevice = 0u;
  Ad.DeviceAdmin = 0u;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_NO_DEVICE, "0xE10 without hDevice is refused: %lu", RkgEscAdmit(&Ad));
  Ad.HasDevice = 1u;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_DEVICE_NOT_ADMIN, "0xE10 with a non-admin device is refused: %lu",
         RkgEscAdmit(&Ad));
  // DiagPhysAccess 不在分发层的放行判定里（0x811/0x812 才有）：0xE10 的处理函数每一笔自己重读，下面用没有显示上下文的
  //   现场核它。
  Ad.DeviceAdmin = 1u;
  Ad.PhysState = RKG_ESC_PHYS_NOT_ONE;
  KCHECK(RkgEscAdmit(&Ad) == RKG_ESC_ADMIT_OK,
         "0xE10 passes the dispatcher's admission with DiagPhysAccess 0 (the handler reads it per call): %lu",
         RkgEscAdmit(&Ad));

  // ---- 处理函数：没有显示上下文的分支（不碰 MMIO、不拿锁）----
  Dev = KmdDevAdd();
  Dev->Disp = NULL;
  KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 0);          // 开发板实测的拒绝值（escape-policy 组首写 0）
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_CAPTURE, RKG_DISP_PORT0, 0u, 0u, (ULONG)sizeof(rkgpu_esc_disp_wb_in), (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_PHYS_ACCESS_OFF && Out.Status == STATUS_ACCESS_DENIED &&
         OutBytes == sizeof(rkgpu_esc_disp_wb_out) && Out.Version == RKGPU_DISP_WB_VERSION,
         "DiagPhysAccess 0: reason %lu, status 0x%08x, %lu bytes (want phys access off, access denied, 96)",
         Out.Reason, (unsigned)Out.Status, OutBytes);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 1);           // 开发板实测的安装值
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_CAPTURE, RKG_DISP_PORT0, 0u, 0u, (ULONG)sizeof(rkgpu_esc_disp_wb_in), (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_NO_CONTEXT && Out.Status == STATUS_DEVICE_NOT_READY &&
         OutBytes == sizeof(rkgpu_esc_disp_wb_out),
         "no display context: reason %lu, status 0x%08x (want no context, device not ready)", Out.Reason,
         (unsigned)Out.Status);

  OutBytes = WbCall(Dev, 9u, RKG_DISP_PORT0, 0u, 0u, (ULONG)sizeof(rkgpu_esc_disp_wb_in), (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_BAD_OP && Out.Status == STATUS_INVALID_PARAMETER,
         "Op 9: reason %lu, status 0x%08x (want bad op, invalid parameter)", Out.Reason, (unsigned)Out.Status);

  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_CAPTURE, 2u, 0u, 0u, (ULONG)sizeof(rkgpu_esc_disp_wb_in), (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_BAD_PORT && Out.Status == STATUS_INVALID_PARAMETER,
         "port 2: reason %lu, status 0x%08x (want bad port, invalid parameter)", Out.Reason, (unsigned)Out.Status);

  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_READ, RKG_DISP_PORT0, 0u, 8u, (ULONG)sizeof(rkgpu_esc_disp_wb_in), (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_NO_CONTEXT,
         "a read without a display context is refused as no context: reason %lu", Out.Reason);

  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_RELEASE, RKG_DISP_PORT0, 0u, 0u, (ULONG)sizeof(rkgpu_esc_disp_wb_in), (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_OK && Out.Status == STATUS_SUCCESS,
         "release without a display context is a no-op success: reason %lu, status 0x%08x", Out.Reason,
         (unsigned)Out.Status);

  // ---- 入参大小不符与出参容量不足：处理函数的防御（真正的分发层按码表入参核 args_size，这里少给 8 字节）----
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_CAPTURE, RKG_DISP_PORT0, 0u, 0u,
                    (ULONG)sizeof(rkgpu_esc_disp_wb_in) - 8u,
                    (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(OutBytes == 0u, "in args shorter than rkgpu_esc_disp_wb_in are refused with STATUS_INVALID_PARAMETER: %lu bytes",
         OutBytes);
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_CAPTURE, RKG_DISP_PORT0, 0u, 0u,
                    (ULONG)sizeof(rkgpu_esc_disp_wb_in),
                    (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) - 8u), &Out);
  KCHECK(OutBytes == 0u,
         "out room smaller than rkgpu_esc_disp_wb_out is refused with STATUS_INVALID_PARAMETER: %lu bytes", OutBytes);

  // ---- 处理函数级读出：假显示上下文只有 Lock、WbHaveFrame 与 WbVa，不碰寄存器 ----
  Disp = DispAlloc();
  KeInitializeMutex(&Disp->Lock, 0);
  Disp->Wb.WbHaveFrame = 0u;
  Disp->Wb.WbVa = NULL;
  Dev->Disp = Disp;
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_READ, RKG_DISP_PORT0, 0u, 8u, (ULONG)sizeof(rkgpu_esc_disp_wb_in),
                    (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_READ_NONE && Out.Status == STATUS_DEVICE_NOT_READY,
         "read with no successful capture: reason %lu, status 0x%08x (want no capture yet, device not ready)",
         Out.Reason, (unsigned)Out.Status);
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_READ, RKG_DISP_PORT0, 0x7FFFF8u, 12u, (ULONG)sizeof(rkgpu_esc_disp_wb_in),
                    (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 16), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_READ_RANGE && Out.Status == STATUS_INVALID_PARAMETER,
         "read crossing the end of the buffer: reason %lu, status 0x%08x (want range, invalid parameter)", Out.Reason,
         (unsigned)Out.Status);
  OutBytes = WbCall(Dev, RKGPU_DISP_WB_OP_READ, RKG_DISP_PORT0, 0u, 16u, (ULONG)sizeof(rkgpu_esc_disp_wb_in),
                    (ULONG)(RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_disp_wb_out) + 8u), &Out);
  KCHECK(Out.Reason == RKG_DISP_WB_READ_SIZE && Out.Status == STATUS_BUFFER_TOO_SMALL,
         "read larger than the room left in the escape buffer: reason %lu, status 0x%08x (want read size, buffer too "
         "small)", Out.Reason, (unsigned)Out.Status);
  Dev->Disp = NULL;
  DispFree(Disp);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 8. dispout_diag.c：显示诊断接口、两个读法与快照
// =====================================================================================================================
// 一个只初始化 Lock 与 DP 锁的显示上下文（不建 MMIO、不调 RkgDispCreate）；用完由调用者释放。
static PRKG_DISP DiagDispAlloc(VOID)
{
  PRKG_DISP Disp = DispAlloc();

  KeInitializeMutex(&Disp->Lock, 0);
  RkgDpInit(&Disp->DpTgt.Dp);
  return Disp;
}

// 找窗口块的控制寄存器物理地址（窗口表 + RkgDispCalcMpoWinRegs 的块内偏移）。
static BOOLEAN DiagWinCtrlPa(uint32_t WinId, ULONG64 *Pa)
{
  ULONG i;

  for (i = 0; i < RKG_DISP_LAYER_WIN_COUNT; i++) {
    const RKG_DISP_LAYER_WIN *Win = &RkgDispLayerWin[i];
    uint32_t MstOff = 0, CtrlOff = 0;

    if (Win->Id == WinId && RkgDispCalcMpoWinRegs(Win->Id, &MstOff, &CtrlOff) != 0u) {
      *Pa = RKG_DISP_VOP2_PHYS + Win->Offset + CtrlOff;
      return TRUE;
    }
  }
  return FALSE;
}

// 按窗口表算一个归属字段的 OVL_PORT_SEL 位（2 位）。
static uint32_t DiagOwnerField(const RKG_DISP_LAYER_WIN *Win, uint32_t Owner)
{
  return (Owner & 3u) << (16u + 2u * Win->PortOffset);
}

// 系统在 AddDevice 之后取 I2C 接口的规则（dxgkrnl 10.0.26100.9444 的 DpiFdoInitializeFdo 与 10.0.26100.10248 的反汇编）：
// Feature_I2CInterface_V2 打开时先取第 2 版，成功则大小、版本与三个 DDI 都须合格，否则整个设备以 0xC000000D 失败；
// 取第 2 版失败时改为查询第 1 版。返回系统这一步的结果。
static NTSTATUS SystemTakesI2c(PGPU_DEVICE Dev, BOOLEAN FeatureV2, USHORT *Version, DXGK_I2C_INTERFACE_2 *F)
{
  static const GUID V1 = { 0x2564AA4Fu, 0xDDDBu, 0x4495u, { 0xB4, 0x97, 0x6A, 0xD4, 0xA8, 0x41, 0x63, 0xD7 } };
  static const GUID V2 = { 0x15CCA904u, 0x0671u, 0x4876u, { 0x94, 0x13, 0xE3, 0x02, 0xD8, 0x7D, 0x88, 0x7A } };
  QUERY_INTERFACE   Q;

  memset(&Q, 0, sizeof(Q));
  memset(F, 0, sizeof(*F));
  Q.Interface = (PINTERFACE)F;
  Q.DeviceUid = 0xFFFFFFFFu;
  *Version = 0;
  if (FeatureV2) {
    Q.InterfaceType = &V2;
    Q.Size = (USHORT)sizeof(DXGK_I2C_INTERFACE_2);
    Q.Version = DXGK_I2C_INTERFACE_VERSION_2;
    if (NT_SUCCESS(RkgDxgkQueryInterface(Dev, &Q))) {
      *Version = 2;
      return (F->Size == sizeof(DXGK_I2C_INTERFACE_2) && F->Version == DXGK_I2C_INTERFACE_VERSION_2 &&
              F->DxgkDdiI2CTransmitDataToDisplay != NULL && F->DxgkDdiI2CReceiveDataFromDisplay != NULL &&
              F->DxgkDdiI2CTransmitAndReceiveDataFromDisplay != NULL) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
    }
  }
  Q.InterfaceType = &V1;
  Q.Size = (USHORT)sizeof(DXGK_I2C_INTERFACE);
  Q.Version = DXGK_I2C_INTERFACE_VERSION_1;
  if (NT_SUCCESS(RkgDxgkQueryInterface(Dev, &Q))) {
    *Version = 1;
  }
  return STATUS_SUCCESS;
}

static VOID TestI2cInterfaceVersions(VOID)
{
  PGPU_DEVICE          Dev;
  DXGK_I2C_INTERFACE_2 F;
  USHORT               Version;
  ULONG                On;

  KmdCaseBegin("diag: I2C interface versions");
  Dev = KmdDevAdd();
  for (On = 0; On <= 1; On++) {
    NTSTATUS St = SystemTakesI2c(Dev, (BOOLEAN)On, &Version, &F);

    KCHECK(St == STATUS_SUCCESS, "Feature_I2CInterface_V2 %u: the OS accepts the device: 0x%08x", On, St);
    KCHECK(Version == 1 && F.Size == sizeof(DXGK_I2C_INTERFACE) && F.Version == DXGK_I2C_INTERFACE_VERSION_1 &&
           F.Context == Dev && F.InterfaceReference != NULL && F.InterfaceDereference != NULL &&
           F.DxgkDdiI2CTransmitDataToDisplay != NULL && F.DxgkDdiI2CReceiveDataFromDisplay != NULL,
           "Feature_I2CInterface_V2 %u: the OS ends up with a complete version 1 interface (got version %u size %u)",
           On, Version, F.Size);
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestDispDiagInterface(VOID)
{
  PGPU_DEVICE                     Dev;
  PRKG_DISP                       Disp;
  QUERY_INTERFACE                 Q;
  DXGK_DISPLAY_DIAGNOSTICS_INTERFACE F;
  NTSTATUS                        St;
  ULONG                           Mark;

  KmdCaseBegin("diag: display diag interface");
  Dev = KmdDevAdd();
  Disp = DiagDispAlloc();
  memset(&Q, 0, sizeof(Q));
  memset(&F, 0, sizeof(F));

  KCHECK(RkgDispDiagProvideInterface(Dev, NULL) == STATUS_INVALID_PARAMETER &&
         RkgDispDiagProvideInterface(NULL, NULL) == STATUS_INVALID_PARAMETER,
         "null QueryInterface -> STATUS_INVALID_PARAMETER (even with a null device)");
  KCHECK(RkgDispDiagProvideInterface(NULL, &Q) == STATUS_NOT_SUPPORTED,
         "null device with a QueryInterface -> STATUS_NOT_SUPPORTED");

  // 没有显示上下文（渲染档 / MCDM）：版本与大小不再判，原因只写一行、之后只加计数。
  Q.Size = (USHORT)sizeof(F);
  Q.Version = 1;
  Q.Interface = (PINTERFACE)&F;
  Mark = KmdLogMark();
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_NOT_SUPPORTED && Dev->DispDiag.QueryCalls == 1 &&
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_NODISPLAY] == 1 &&
         Dev->DispDiag.CauseSeen[RKG_DISP_DIAG_C_QI_NODISPLAY] != 0 &&
         KmdLogCount(Mark, "has no display context") == 1,
         "no display context: status 0x%08lx, calls %ld, cause count %ld, %lu log(s)",
         St, Dev->DispDiag.QueryCalls, Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_NODISPLAY],
         KmdLogCount(Mark, "has no display context"));
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_NOT_SUPPORTED && Dev->DispDiag.QueryCalls == 2 &&
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_NODISPLAY] == 2 &&
         KmdLogCount(Mark, "has no display context") == 1,
         "second no-display rejection counts without another log: calls %ld, cause %ld, log %lu",
         Dev->DispDiag.QueryCalls, Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_NODISPLAY],
         KmdLogCount(Mark, "has no display context"));

  Dev->Disp = Disp;
  Q.Version = 2;
  Q.Size = 56;
  Mark = KmdLogMark();
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_NOT_SUPPORTED && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_VERSION] == 1 &&
         KmdLogCount(Mark, "version 2 size 56: this driver answers version 1 (48 bytes) only") == 1,
         "version 2 rejected: status 0x%08lx, cause %ld, log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_VERSION],
         KmdLogCount(Mark, "this driver answers version 1 (48 bytes) only"));
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_NOT_SUPPORTED && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_VERSION] == 2 &&
         KmdLogCount(Mark, "this driver answers version 1 (48 bytes) only") == 1,
         "second version rejection only counts: cause %ld, log %lu",
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_VERSION],
         KmdLogCount(Mark, "this driver answers version 1 (48 bytes) only"));

  Q.Version = 1;
  Q.Size = 47;
  Mark = KmdLogMark();
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_BUFFER] == 1 &&
         KmdLogCount(Mark, "buffer") == 1,
         "size 47 rejected: status 0x%08lx, cause %ld, log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_BUFFER], KmdLogCount(Mark, "buffer"));
  Q.Size = (USHORT)sizeof(F);
  Q.Interface = NULL;
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_BUFFER] == 2 &&
         KmdLogCount(Mark, "buffer") == 1,
         "null interface buffer rejected: status 0x%08lx, cause %ld, log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_QI_BUFFER], KmdLogCount(Mark, "buffer"));

  memset(&F, 0xCC, sizeof(F));
  Q.Size = (USHORT)sizeof(F);
  Q.Version = 1;
  Q.Interface = (PINTERFACE)&F;
  Mark = KmdLogMark();
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_SUCCESS && F.Size == 48 && F.Version == 1 && F.Context == Dev &&
         F.InterfaceReference != NULL && F.InterfaceDereference != NULL &&
         F.DxgkDdiGetDisplayStateNonIntrusive != NULL && F.DxgkDdiGetDisplayStateIntrusive != NULL &&
         KmdLogCount(Mark, "QueryInterface display diagnostics version 1 (48 bytes) handed out") == 1,
         "version 1 size 48 handed out: status 0x%08lx, size %u, version %u, context %p, log %lu", St,
         (unsigned)F.Size, (unsigned)F.Version, F.Context,
         KmdLogCount(Mark, "QueryInterface display diagnostics version 1 (48 bytes) handed out"));
  KCHECK(Dev->DispDiag.QueryCalls == 7, "all seven QueryInterface calls counted: %ld", Dev->DispDiag.QueryCalls);

  F.InterfaceReference(F.Context);
  KCHECK(Dev->DispDiag.Refs == 1, "InterfaceReference increments refs: %ld", Dev->DispDiag.Refs);
  F.InterfaceReference(NULL);
  KCHECK(Dev->DispDiag.Refs == 1, "InterfaceReference(NULL) leaves refs unchanged: %ld", Dev->DispDiag.Refs);
  F.InterfaceDereference(NULL);
  KCHECK(Dev->DispDiag.Refs == 1, "InterfaceDereference(NULL) leaves refs unchanged: %ld", Dev->DispDiag.Refs);
  F.InterfaceDereference(F.Context);
  KCHECK(Dev->DispDiag.Refs == 0, "InterfaceDereference decrements refs: %ld", Dev->DispDiag.Refs);

  Dev->Disp = NULL;
  DispFree(Disp);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestDispDiagCollect(VOID)
{
  PGPU_DEVICE               Dev;
  PRKG_DISP                 Disp;
  RKG_DISP_DIAG_SNAP        Snap;
  volatile UCHAR           *VopVa;
  volatile UCHAR           *DpVa;
  ULONG                     i;
  uint32_t                  PortSel = 0;
  uint32_t                  Vp0 = (uint32_t)RkgDispPortHw[RKG_DISP_PORT0].Vp;
  ULONG64                   WinPa = 0;
  NTSTATUS                  St;

  KmdCaseBegin("diag: display diag collect");
  Dev = KmdDevAdd();
  Disp = DiagDispAlloc();
  VopVa = kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, NULL, NULL);
  DpVa = kshim_mmio_add("dp0", RKG_DISP_DP_WIN_PHYS, RKG_DISP_DP_WIN_LEN, NULL, NULL, NULL);
  Disp->Vop2 = (volatile ULONG *)VopVa;
  Disp->Vop2Len = RKG_DISP_VOP2_LEN;
  Disp->DpTgt.Dp.Regs = DpVa;
  Disp->DpTgt.Dp.RegsLength = RKG_DISP_DP_WIN_LEN;
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) | RKG_DISP_TGT_BIT_DP;

  Disp->Tgt[0].Connected = 1;
  Disp->Tgt[0].EdidValid = 1;
  Disp->Tgt[0].SetTimingValid = 1;
  Disp->Tgt[0].SetTimingActive = 1;
  Disp->Tgt[0].EdidInfoValid = 1;
  Disp->Tgt[0].EdidInfo.LinkMaxKhz = 594000;
  Disp->Tgt[0].EdidInfo.LinkWhy = RKG_DISP_EDID_LINK_WHY_FORUM;
  Disp->Tgt[0].EdidInfo.HfScdcPresent = 1;
  Disp->Mon.PortPowerOff[0] = 0;
  Disp->Port0.Port0AppliedValid = 1;
  Disp->Port0.Port0Applied.ClockKhz = 148500;
  Disp->Output.Wire.Port[0].Valid = 1;
  Disp->Output.Wire.Port[0].Encoding = RKG_DISP_WIRE_RGB;
  Disp->Output.Wire.Port[0].Bits = 8;
  Disp->Desk.VpEntry[RKG_DISP_PORT0].Stage = RKG_DISP_VP_ST_VP;

  Disp->Tgt[1].Connected = 1;
  Disp->Tgt[1].EdidValid = 1;
  Disp->Tgt[1].EdidInfoValid = 1;
  Disp->Tgt[1].EdidInfo.LinkMaxKhz = 340000;
  Disp->Tgt[1].EdidInfo.LinkWhy = RKG_DISP_EDID_LINK_WHY_VSDB;
  Disp->Mon.PortPowerOff[1] = 0;
  Disp->Port1.Port1AppliedValid = 1;
  Disp->Port1.Port1Applied.ClockKhz = 297000;
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;

  Disp->Tgt[2].Connected = 1;
  Disp->Tgt[2].EdidValid = 1;
  Disp->DpTgt.Dp.CapsValid = TRUE;
  Disp->DpTgt.Dp.Caps.IsBranch = 1;
  Disp->DpTgt.Dp.Trained = TRUE;
  Disp->DpTgt.Dp.Lanes = 4;
  Disp->DpTgt.Dp.Rate = 540000;
  Disp->DpTgt.Dp.Timing.ClockKhz = 148500;
  Disp->DpTgt.Dp.StreamOn = TRUE;
  Disp->DpTgt.Dp.LinkStatus[0] = 0x77;
  Disp->DpTgt.Dp.LinkStatus[1] = 0x77;
  Disp->DpTgt.Dp.LinkStatus[2] = 0x01;
  Disp->DpTgt.Dp.Powered = TRUE;
  Disp->DpTgt.Dp.PhyOn = TRUE;
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_GENERAL_INTERRUPT, RKG_DP_GENERAL_AUX_REPLY);
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_AUX_STATUS, 0x00100000u);   // 应答 OK、读 1 字节
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_AUX_DATA0, 0x00000001u);    // SET_POWER = D0

  // 图层归属：除 ESMART0 归 VP0（目标 2）外，其余窗口都归第一个口的 VP（VP2）；ESMART2、CLUSTER2、
  // ESMART0 的窗口使能打开，其余窗口关闭。
  for (i = 0; i < RKG_DISP_LAYER_WIN_COUNT; i++) {
    uint32_t Owner = (RkgDispLayerWin[i].Id == RKG_DISP_WIN_ESMART0) ? 0u : Vp0;
    PortSel |= DiagOwnerField(&RkgDispLayerWin[i], Owner);
  }
  kshim_mmio_poke32(RKG_DISP_VOP2_PHYS + RKG_DISP_VOP2_OVL_PORT_SEL, PortSel);
  {
    static const uint32_t EnabledWins[3] = { RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_ESMART0 };
    for (i = 0; i < 3u; i++) {
      if (!DiagWinCtrlPa(EnabledWins[i], &WinPa)) kshim_fail("TEST", "window %u has no control register", EnabledWins[i]);
      kshim_mmio_poke32(WinPa, RKG_DISP_LAYER_WIN_EN);
    }
  }
  kshim_mmio_poke32(RKG_DISP_VOP2_PHYS + RKG_DISP_VOP2_VP_INT_RAW(Vp0), 0x00000010u);   // POST_BUF_EMPTY
  kshim_mmio_poke32(RKG_DISP_VOP2_PHYS + RKG_DISP_VOP2_VP_INT_RAW(RKG_DISP_VP0), 0u);

  // Gamma 与颜色矩阵（只有侵入读法拷）。
  memset(Disp->Color.TgtGamma[0], 0, sizeof(Disp->Color.TgtGamma[0]));
  for (i = 0; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) {
    Disp->Color.TgtGamma[0][i] = 0x3FF003FFu;   // R=max, G=0, B=max
  }
  Disp->Color.TgtGammaCount[0] = 1;
  Disp->Color.Ctm.Port[0].On = 1;
  Disp->Color.Ctm.Port[0].Valid = 1;
  memset(&Disp->Color.Ctm.Port[0].Matrix, 0, sizeof(Disp->Color.Ctm.Port[0].Matrix));
  Disp->Color.Ctm.Port[0].Matrix.Matrix[0][0] = 2 * 65536;
  Disp->Color.Ctm.Port[0].Matrix.Matrix[0][1] = -65536;
  Disp->Color.Ctm.Port[0].Matrix.Matrix[1][1] = 65536;
  Disp->Color.Ctm.Port[0].Matrix.Matrix[2][2] = 65536;

  // 入参拒绝。
  KCHECK(RkgDispDiagCollect(NULL, 0, FALSE, FALSE, NULL) == STATUS_INVALID_PARAMETER,
         "null Snap -> STATUS_INVALID_PARAMETER");
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(NULL, 2, FALSE, FALSE, &Snap);
  KCHECK(St == STATUS_DRIVER_INTERNAL_ERROR && Snap.Target == 2 && Snap.Connected == 0 && Snap.InPortMask == 0,
         "null Disp: status 0x%08lx, target %u, rest cleared (connected %u, mask %u)", St, Snap.Target,
         Snap.Connected, Snap.InPortMask);

  // 越界目标号：只留 Target。
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 3, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.Target == 3 && Snap.Connected == 0 && Snap.LinkKind == 0 &&
         Snap.RegsRead == 0 && Snap.GammaValid == 0 && Snap.CtmValid == 0,
         "target 3 out of range: status 0x%08lx, target %u, connected %u, link kind %u", St, Snap.Target,
         Snap.Connected, Snap.LinkKind);

  // 非侵入读法：软件状态、链路记录与模式字段，不拷 Gamma/CTM、不读寄存器。
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 0, FALSE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.Target == 0 && Snap.InPortMask == RKG_DISP_PORT_BIT(RKG_DISP_PORT0) &&
         Snap.Connected == 1 && Snap.EdidValid == 1 && Snap.SetTimingValid == 1 && Snap.SetTimingActive == 1 &&
         Snap.LinkKind == RKG_DISP_DIAG_LINK_TMDS && Snap.PortPowerOff == 0 && Snap.VpLit == 1 &&
         Snap.CharRateKhz == 148500 && Snap.LinkMaxKhz == 594000 &&
         Snap.LinkWhy == (uint32_t)RKG_DISP_EDID_LINK_WHY_FORUM && Snap.GammaValid == 0 && Snap.CtmValid == 0 &&
         Snap.EnabledLayers == 0 && Snap.RegsRead == 0 && Snap.DpcdSetPowerValid == 0,
         "target 0 non-intrusive: mask 0x%x connected %u char %u max %u why %u vplit %u regs %u gamma %u ctm %u",
         Snap.InPortMask, Snap.Connected, Snap.CharRateKhz, Snap.LinkMaxKhz, Snap.LinkWhy, Snap.VpLit,
         Snap.RegsRead, Snap.GammaValid, Snap.CtmValid);

  // 目标 1 的链路记录（第二口，VP1 点亮时 Lit = 1）。
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 1, FALSE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.InPortMask == RKG_DISP_PORT_BIT(RKG_DISP_PORT1) && Snap.VpLit == 1 &&
         Snap.CharRateKhz == 297000 && Snap.LinkMaxKhz == 340000 &&
         Snap.LinkWhy == (uint32_t)RKG_DISP_EDID_LINK_WHY_VSDB && Snap.LinkKind == RKG_DISP_DIAG_LINK_TMDS,
         "target 1 non-intrusive: mask 0x%x vplit %u char %u max %u why %u", Snap.InPortMask, Snap.VpLit,
         Snap.CharRateKhz, Snap.LinkMaxKhz, Snap.LinkWhy);
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = 0;
  St = RkgDispDiagCollect(Disp, 1, FALSE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.VpLit == 0, "target 1 VP not lit: VpLit %u (want 0)", Snap.VpLit);
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;

  // 侵入读法：Gamma/CTM 拷贝、图层数、INT_RAW 与 RegsRead。
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 0, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.GammaValid == 1 && Snap.CtmValid == 1 && Snap.RegsRead == 1 &&
         Snap.IntRaw == 0x10 && Snap.EnabledLayers == 2 && Snap.Ctm[0][0] == 2 * 65536 &&
         Snap.Ctm[0][1] == -65536 && Snap.Gamma[0] == 0x3FF003FFu && Snap.PortPowerOff == 0,
         "target 0 intrusive: gamma %u ctm %u regs %u intraw 0x%x layers %u ctm00 %d ctm01 %d gamma0 0x%x",
         Snap.GammaValid, Snap.CtmValid, Snap.RegsRead, Snap.IntRaw, Snap.EnabledLayers, Snap.Ctm[0][0],
         Snap.Ctm[0][1], Snap.Gamma[0]);

  // Cluster 域关着：不读窗口块，报 0 个使能图层并累计跳过。
  Disp->Pwr.PwrPdOff = 1;
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 0, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.EnabledLayers == 0 && Snap.RegsRead == 1 && Snap.IntRaw == 0x10 &&
         Disp->Pwr.PwrWinSkips == 1,
         "PwrPdOff 1: layers %u, regs %u, intraw 0x%x, skips %ld (want 0, 1, 0x10, 1)", Snap.EnabledLayers,
         Snap.RegsRead, Snap.IntRaw, Disp->Pwr.PwrWinSkips);
  Disp->Pwr.PwrPdOff = 0;

  // VOP2 未映射：一个寄存器都不读，RegsRead 保持 0。
  Disp->Vop2 = NULL;
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 0, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.RegsRead == 0 && Snap.EnabledLayers == 0 && Snap.IntRaw == 0 &&
         Snap.GammaValid == 1 && Snap.CtmValid == 1,
         "no Vop2: regs %u layers %u intraw 0x%x gamma %u ctm %u (want 0, 0, 0, 1, 1)", Snap.RegsRead,
         Snap.EnabledLayers, Snap.IntRaw, Snap.GammaValid, Snap.CtmValid);
  Disp->Vop2 = (volatile ULONG *)VopVa;

  // 目标 2（DP）：NoAux 按视频流推算 SET_POWER，不读 DPCD。
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 2, TRUE, TRUE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.Target == 2 && Snap.InPortMask == RKG_DISP_TGT_BIT_DP &&
         Snap.Connected == 1 && Snap.LinkKind == RKG_DISP_DIAG_LINK_DP && Snap.DpCapsValid == 1 &&
         Snap.DpDownstreamPort == 1 && Snap.DpTrained == 1 && Snap.DpLanes == 4 && Snap.DpRateKhz == 540000 &&
         Snap.DpClockKhz == 148500 && Snap.DpBitsPerPixel == 24 && Snap.DpStreamOn == 1 &&
         Snap.DpLinkStatus[0] == 0x77 && Snap.DpLinkStatus[2] == 0x01 && Snap.DpcdSetPowerValid == 1 &&
         Snap.DpcdSetPower == 1 && Snap.RegsRead == 1 && Snap.IntRaw == 0 && Snap.EnabledLayers == 1 &&
         Snap.GammaValid == 0 && Snap.CtmValid == 0,
         "target 2 no-AUX stream on: mask 0x%x kind %u branch %u lanes %u rate %u setpower valid %u val %u layers %u regs %u",
         Snap.InPortMask, Snap.LinkKind, Snap.DpDownstreamPort, Snap.DpLanes, Snap.DpRateKhz,
         Snap.DpcdSetPowerValid, Snap.DpcdSetPower, Snap.EnabledLayers, Snap.RegsRead);
  Disp->DpTgt.Dp.StreamOn = FALSE;
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 2, TRUE, TRUE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.DpStreamOn == 0 && Snap.DpcdSetPowerValid == 1 && Snap.DpcdSetPower == 3,
         "target 2 no-AUX stream off: stream %u, setpower valid %u val %u (want 0, 1, 3)", Snap.DpStreamOn,
         Snap.DpcdSetPowerValid, Snap.DpcdSetPower);
  Disp->DpTgt.Dp.StreamOn = TRUE;

  // 有显示上下文的 DDI 读法：现读 DPCD 0x600（虚拟 AUX 应答 D0）。
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 2, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.DpcdSetPowerValid == 1 && Snap.DpcdSetPower == 1 &&
         Disp->DpTgt.Dp.AuxTransfers == 1 && Disp->DpTgt.Dp.AuxFailures == 0,
         "target 2 live AUX read: valid %u power %u transfers %lu failures %lu",
         Snap.DpcdSetPowerValid, Snap.DpcdSetPower, Disp->DpTgt.Dp.AuxTransfers, Disp->DpTgt.Dp.AuxFailures);

  // PHY 没上来（AUX 发不出去）：DPCD 无效位保持 0，没有增加失败计数（未发出事务）。
  Disp->DpTgt.Dp.PhyOn = FALSE;
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 2, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.DpcdSetPowerValid == 0 && Disp->DpTgt.Dp.AuxFailures == 0,
         "target 2 unpowered PHY: setpower valid %u failures %lu (want 0, 0)", Snap.DpcdSetPowerValid,
         Disp->DpTgt.Dp.AuxFailures);
  Disp->DpTgt.Dp.PhyOn = TRUE;

  // 没有 VOP2 时 RegsRead 为 0，DDI 读法也不再读 DPCD。
  Disp->Vop2 = NULL;
  memset(&Snap, 0x55, sizeof(Snap));
  St = RkgDispDiagCollect(Disp, 2, TRUE, FALSE, &Snap);
  KCHECK(St == STATUS_SUCCESS && Snap.RegsRead == 0 && Snap.DpcdSetPowerValid == 0 && Disp->DpTgt.Dp.AuxTransfers == 1,
         "target 2 live AUX without VOP2: regs %u valid %u transfers %lu", Snap.RegsRead, Snap.DpcdSetPowerValid,
         Disp->DpTgt.Dp.AuxTransfers);
  Disp->Vop2 = (volatile ULONG *)VopVa;

  Disp->DpTgt.Dp.Regs = NULL;
  Disp->DpTgt.Dp.AuxFailures = 0;
  DispFree(Disp);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestDispDiagDdi(VOID)
{
  PGPU_DEVICE                     Dev;
  PRKG_DISP                       Disp;
  QUERY_INTERFACE                 Q;
  DXGK_DISPLAY_DIAGNOSTICS_INTERFACE F;
  DXGKARG_GETDISPLAYSTATENONINTRUSIVE NA;
  DXGKARG_GETDISPLAYSTATEINTRUSIVE    IA;
  RKG_DISP_DIAG_NONINTR           E0, E1, E2;
  RKG_DISP_DIAG_INTR              I0, I1, I2, I3;
  RKG_DISP_DIAG_NONINTR          *EP[3];
  RKG_DISP_DIAG_INTR             *IP[3];
  volatile UCHAR                 *VopVa;
  volatile UCHAR                 *DpVa;
  ULONG                           i;
  uint32_t                        PortSel = 0;
  uint32_t                        Vp0 = (uint32_t)RkgDispPortHw[RKG_DISP_PORT0].Vp;
  ULONG64                         WinPa = 0;
  ULONG                           Mark;
  NTSTATUS                        St;

  KmdCaseBegin("diag: display diag DDI reads");
  Dev = KmdDevAdd();
  Dev->PowerState = PowerDeviceD0;
  Disp = DiagDispAlloc();
  VopVa = kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, NULL, NULL);
  DpVa = kshim_mmio_add("dp0", RKG_DISP_DP_WIN_PHYS, RKG_DISP_DP_WIN_LEN, NULL, NULL, NULL);
  Disp->Vop2 = (volatile ULONG *)VopVa;
  Disp->Vop2Len = RKG_DISP_VOP2_LEN;
  Disp->DpTgt.Dp.Regs = DpVa;
  Disp->DpTgt.Dp.RegsLength = RKG_DISP_DP_WIN_LEN;
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) | RKG_DISP_TGT_BIT_DP;
  Disp->Tgt[0].Connected = 1;
  Disp->Tgt[0].EdidValid = 1;
  Disp->Tgt[0].SetTimingValid = 1;
  Disp->Tgt[0].SetTimingActive = 1;
  Disp->Tgt[0].EdidInfoValid = 1;
  Disp->Tgt[0].EdidInfo.LinkMaxKhz = 594000;
  Disp->Tgt[0].EdidInfo.LinkWhy = RKG_DISP_EDID_LINK_WHY_FORUM;
  Disp->Mon.PortPowerOff[0] = 0;
  Disp->Port0.Port0AppliedValid = 1;
  Disp->Port0.Port0Applied.ClockKhz = 148500;
  Disp->Output.Wire.Port[0].Valid = 1;
  Disp->Output.Wire.Port[0].Encoding = RKG_DISP_WIRE_RGB;
  Disp->Output.Wire.Port[0].Bits = 8;
  Disp->Desk.VpEntry[RKG_DISP_PORT0].Stage = RKG_DISP_VP_ST_VP;
  Disp->Tgt[1].Connected = 0;
  Disp->Mon.PortPowerOff[1] = 0;
  Disp->Tgt[2].Connected = 1;
  Disp->Tgt[2].EdidValid = 1;
  Disp->DpTgt.Dp.CapsValid = TRUE;
  Disp->DpTgt.Dp.Caps.IsBranch = 1;
  Disp->DpTgt.Dp.Trained = TRUE;
  Disp->DpTgt.Dp.Lanes = 4;
  Disp->DpTgt.Dp.Rate = 540000;
  Disp->DpTgt.Dp.Timing.ClockKhz = 148500;
  Disp->DpTgt.Dp.StreamOn = TRUE;
  Disp->DpTgt.Dp.LinkStatus[0] = 0x77;
  Disp->DpTgt.Dp.LinkStatus[1] = 0x77;
  Disp->DpTgt.Dp.LinkStatus[2] = 0x01;
  Disp->DpTgt.Dp.Powered = TRUE;
  Disp->DpTgt.Dp.PhyOn = TRUE;
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_GENERAL_INTERRUPT, RKG_DP_GENERAL_AUX_REPLY);
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_AUX_STATUS, 0x00100000u);
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_AUX_DATA0, 0x00000001u);

  for (i = 0; i < RKG_DISP_LAYER_WIN_COUNT; i++) {
    uint32_t Owner = (RkgDispLayerWin[i].Id == RKG_DISP_WIN_ESMART0) ? 0u : Vp0;
    PortSel |= DiagOwnerField(&RkgDispLayerWin[i], Owner);
  }
  kshim_mmio_poke32(RKG_DISP_VOP2_PHYS + RKG_DISP_VOP2_OVL_PORT_SEL, PortSel);
  {
    static const uint32_t EnabledWins[2] = { RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_ESMART0 };
    for (i = 0; i < 2u; i++) {
      if (!DiagWinCtrlPa(EnabledWins[i], &WinPa)) kshim_fail("TEST", "window %u has no control register", EnabledWins[i]);
      kshim_mmio_poke32(WinPa, RKG_DISP_LAYER_WIN_EN);
    }
  }
  kshim_mmio_poke32(RKG_DISP_VOP2_PHYS + RKG_DISP_VOP2_VP_INT_RAW(Vp0), 0x00000010u);
  kshim_mmio_poke32(RKG_DISP_VOP2_PHYS + RKG_DISP_VOP2_VP_INT_RAW(RKG_DISP_VP0), 0u);

  memset(Disp->Color.TgtGamma[0], 0, sizeof(Disp->Color.TgtGamma[0]));
  for (i = 0; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) Disp->Color.TgtGamma[0][i] = 0x3FF003FFu;
  Disp->Color.TgtGammaCount[0] = 1;
  Disp->Color.Ctm.Port[0].On = 1;
  Disp->Color.Ctm.Port[0].Valid = 1;
  memset(&Disp->Color.Ctm.Port[0].Matrix, 0, sizeof(Disp->Color.Ctm.Port[0].Matrix));
  Disp->Color.Ctm.Port[0].Matrix.Matrix[0][0] = 2 * 65536;
  Disp->Color.Ctm.Port[0].Matrix.Matrix[0][1] = -65536;
  Disp->Color.Ctm.Port[0].Matrix.Matrix[1][1] = 65536;
  Disp->Color.Ctm.Port[0].Matrix.Matrix[2][2] = 65536;

  Dev->Disp = Disp;
  memset(&Q, 0, sizeof(Q));
  Q.Size = (USHORT)sizeof(F);
  Q.Version = 1;
  Q.Interface = (PINTERFACE)&F;
  St = RkgDispDiagProvideInterface(Dev, &Q);
  KCHECK(St == STATUS_SUCCESS && F.DxgkDdiGetDisplayStateNonIntrusive != NULL &&
         F.DxgkDdiGetDisplayStateIntrusive != NULL,
         "interface obtained for DDI read tests: status 0x%08lx", St);

  // ---- 非侵入读法 ----
  memset(&E0, 0, sizeof(E0));
  memset(&E1, 0, sizeof(E1));
  memset(&E2, 0, sizeof(E2));
  E0.VidPnTargetId = 0;
  E1.VidPnTargetId = 3;               // 越界目标号
  E2.VidPnTargetId = 0;
  E1.DisplayConnectivity = 0xAAu;
  E1.DisplayLidState = 0xBBu;
  E1.DisplayTopology = 0xCCu;
  E1.DisplayLinkState = 0xD0u;
  E1.DisplayModeSet = 0xEEu;
  E1.ReturnSubStatus = 0;
  EP[0] = &E0;
  EP[1] = &E1;
  memset(&NA, 0, sizeof(NA));
  NA.NumOfTargets = 2;
  NA.SizeOfDisplayStateNonIntrusiveElement = (UINT)sizeof(RKG_DISP_DIAG_NONINTR);
  NA.ppDisplayStateNonIntrusive = (DXGK_DISPLAYSTATE_NONINTRUSIVE **)EP;
  Mark = KmdLogMark();
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA);
  KCHECK(St == STATUS_SUCCESS && E0.DisplayConnectivity == RKG_DISP_DIAG_CONN_CONNECTED &&
         E0.DisplayLidState == RKG_DISP_DIAG_LID_NOTAPPLICABLE &&
         E0.DisplayTopology == RKG_DISP_DIAG_TOPO_DIRECTLY &&
         E0.DisplayLinkState == RKG_DISP_DIAG_LINKSTATE_NOTAPPLICABLE &&
         E0.DisplayModeSet == RKG_DISP_DIAG_MODESET_YES && E0.ReturnSubStatus == RKG_DISP_DIAG_SUB_SUCCESS &&
         E1.DisplayConnectivity == 0xAAu && E1.DisplayLidState == 0xBBu && E1.DisplayTopology == 0xCCu &&
         E1.DisplayLinkState == 0xD0u && E1.DisplayModeSet == 0xEEu &&
         E1.ReturnSubStatus == RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND,
         "nonintrusive targets 0+3: status 0x%08lx, E0 conn/topo/link/mode/sub %u/%u/%u/%u/0x%x, E1 sub 0x%x",
         St, E0.DisplayConnectivity, E0.DisplayTopology, E0.DisplayLinkState, E0.DisplayModeSet,
         E0.ReturnSubStatus, E1.ReturnSubStatus);
  KCHECK(Dev->DispDiag.NonIntrCalls == 1 &&
         KmdLogCount(Mark, "display diag: nonintrusive call 1, 2 target(s), 2 mapped") == 1 &&
         KmdLogFind(Mark, "t0 c2 s0x0") != NULL && KmdLogFind(Mark, "t3 c170 s0x40") != NULL,
         "nonintrusive first-call log has target list and mapped count (calls %ld)",
         Dev->DispDiag.NonIntrCalls);

  NA.NumOfTargets = 0;
  NA.SizeOfDisplayStateNonIntrusiveElement = 27u;
  KCHECK(F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA) == STATUS_INVALID_PARAMETER,
         "nonintrusive: element size %u rejected with STATUS_INVALID_PARAMETER",
         (unsigned)NA.SizeOfDisplayStateNonIntrusiveElement);
  KCHECK(Dev->DispDiag.NonIntrCalls == 2 && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_SIZE] == 1,
         "wrong nonintrusive size counted: calls %ld, cause %ld", Dev->DispDiag.NonIntrCalls,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_SIZE]);
  NA.SizeOfDisplayStateNonIntrusiveElement = (UINT)sizeof(RKG_DISP_DIAG_NONINTR);
  NA.NumOfTargets = 0;
  NA.ppDisplayStateNonIntrusive = NULL;
  KCHECK(F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA) == STATUS_SUCCESS &&
         Dev->DispDiag.NonIntrCalls == 3,
         "nonintrusive with 0 targets succeeds: calls %ld", Dev->DispDiag.NonIntrCalls);

  // 单个元素为空：跳过该项，整体仍成功（不是所有目标都失败）。
  NA.NumOfTargets = 2;
  NA.ppDisplayStateNonIntrusive = (DXGK_DISPLAYSTATE_NONINTRUSIVE **)EP;
  EP[0] = &E2;
  EP[1] = NULL;
  Mark = KmdLogMark();
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA);
  KCHECK(St == STATUS_SUCCESS && E2.DisplayConnectivity == RKG_DISP_DIAG_CONN_CONNECTED &&
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL] == 1 &&
         KmdLogCount(Mark, "target #1: the element pointer is null") == 1,
         "one null element skipped: status 0x%08lx, E2 conn %u, item-null cause %ld, log %lu", St,
         E2.DisplayConnectivity, Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL],
         KmdLogCount(Mark, "the element pointer is null"));
  // 两个元素都空：整体硬件错误，原因计数 2、日志不再写（同一原因已写过）。
  EP[0] = NULL;
  EP[1] = NULL;
  Mark = KmdLogMark();
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA);
  KCHECK(St == STATUS_DEVICE_HARDWARE_ERROR && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL] == 3 &&
         KmdLogCount(Mark, "the element pointer is null") == 0,
         "all null elements: status 0x%08lx, cause %ld, new log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL], KmdLogCount(Mark, "the element pointer is null"));
  // 数组本身为空：按 NumOfTargets 计失败（2 次），原因与逐项空相同、不再写日志。
  Mark = KmdLogMark();
  NA.ppDisplayStateNonIntrusive = NULL;
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA);
  KCHECK(St == STATUS_DEVICE_HARDWARE_ERROR && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL] == 5 &&
         KmdLogCount(Mark, "the element array is null with 2 target(s)") == 0,
         "null element array with 2 targets: status 0x%08lx, cause %ld, new log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL],
         KmdLogCount(Mark, "the element array is null with 2 target(s)"));

  // 适配器不在 D0：拒绝且不读任何寄存器。
  Dev->PowerState = PowerDeviceD3;
  kshim_mmio_trace_clear();
  Mark = KmdLogMark();
  NA.NumOfTargets = 1;
  EP[0] = &E0;
  NA.ppDisplayStateNonIntrusive = (DXGK_DISPLAYSTATE_NONINTRUSIVE **)EP;
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA);
  KCHECK(St == STATUS_DEVICE_POWERED_OFF && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_POWER] == 1 &&
         kshim_mmio_trace_count() == 0 && KmdLogCount(Mark, "power state D3") == 1,
         "nonintrusive D3: status 0x%08lx, cause %ld, mmio %lu, log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_POWER], kshim_mmio_trace_count(),
         KmdLogCount(Mark, "power state D3"));
  Dev->PowerState = PowerDeviceD0;

  // 没有显示上下文。
  Dev->Disp = NULL;
  Mark = KmdLogMark();
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, &NA);
  KCHECK(St == STATUS_DRIVER_INTERNAL_ERROR && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_READ_NODISPLAY] == 1 &&
         KmdLogCount(Mark, "has no display context") == 1,
         "nonintrusive without display context: status 0x%08lx, cause %ld", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_READ_NODISPLAY]);
  Dev->Disp = Disp;

  // 空 Context / 空 pArgs：不增加读法调用次数，原因计数只在 Dev 非空时加。
  KCHECK(F.DxgkDdiGetDisplayStateNonIntrusive(NULL, &NA) == STATUS_INVALID_PARAMETER,
         "nonintrusive null context -> STATUS_INVALID_PARAMETER");
  Mark = KmdLogMark();
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, NULL);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ARGS] == 1 &&
         KmdLogCount(Mark, "nonintrusive rejected") == 1,
         "nonintrusive null args: status 0x%08lx, cause %ld, log %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ARGS], KmdLogCount(Mark, "nonintrusive rejected"));
  St = F.DxgkDdiGetDisplayStateNonIntrusive(F.Context, NULL);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ARGS] == 2 &&
         KmdLogCount(Mark, "nonintrusive rejected") == 1,
         "second null args rejection only counts: cause %ld, log %lu", Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ARGS],
         KmdLogCount(Mark, "nonintrusive rejected"));
  KCHECK(Dev->DispDiag.NonIntrCalls == 8, "nonintrusive calls excluding null args: %ld (want 8)",
         Dev->DispDiag.NonIntrCalls);

  // ---- 侵入读法 ----
  memset(&IA, 0, sizeof(IA));
  memset(&I0, 0, sizeof(I0));
  I0.VidPnTargetId = 0;
  IP[0] = &I0;
  IA.NumOfTargets = 1;
  IA.SizeOfDisplayStateIntrusiveElement = (UINT)sizeof(RKG_DISP_DIAG_INTR);
  IA.ppDisplayStateIntrusive = (DXGK_DISPLAYSTATE_INTRUSIVE **)IP;
  Mark = KmdLogMark();
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_SUCCESS && I0.MonitorState == RKG_DISP_DIAG_MONITOR_READY &&
         I0.DisplayScanoutState == RKG_DISP_DIAG_SCANOUT_ACTIVE &&
         I0.DisplayBufferContent.ScanoutBufferCrc == RKG_DISP_DIAG_CRC_UNKNOWN &&
         I0.DisplayErrorState == RKG_DISP_DIAG_ERR_SCANOUT_UNDERFLOW &&
         I0.DisplayBandwidth == RKG_DISP_DIAG_BW_SUFFICIENT &&
         I0.DisplaySampledGamma.Red[0] == 0x3f800000u &&
         I0.DisplaySampledGamma.Green[0] == 0x00000000u &&
         I0.DisplaySampledGamma.Blue[0] == 0x3f800000u &&
         I0.DisplaySampledGamma.ColorMatrix[0][0] == 0x40000000u &&
         I0.DisplaySampledGamma.ColorMatrix[0][1] == 0xBF800000u &&
         I0.ReturnSubStatus == RKG_DISP_DIAG_SUB_SUCCESS,
         "intrusive target 0: monitor %u scanout %u err %u bw %u gamma %08x/%08x/%08x ctm %08x/%08x sub 0x%x",
         I0.MonitorState, I0.DisplayScanoutState, I0.DisplayErrorState, I0.DisplayBandwidth,
         I0.DisplaySampledGamma.Red[0], I0.DisplaySampledGamma.Green[0], I0.DisplaySampledGamma.Blue[0],
         I0.DisplaySampledGamma.ColorMatrix[0][0], I0.DisplaySampledGamma.ColorMatrix[0][1], I0.ReturnSubStatus);
  KCHECK(Dev->DispDiag.IntrCalls == 1 &&
         KmdLogCount(Mark, "display diag: intrusive call 1, 1 target(s), 1 mapped") == 1,
         "intrusive first-call log: calls %ld", Dev->DispDiag.IntrCalls);

  IA.SizeOfDisplayStateIntrusiveElement = 260;
  KCHECK(F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA) == STATUS_INVALID_PARAMETER &&
         Dev->DispDiag.IntrCalls == 2 && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_SIZE] == 2,
         "wrong intrusive size rejected: calls %ld, size cause %ld", Dev->DispDiag.IntrCalls,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_SIZE]);
  IA.SizeOfDisplayStateIntrusiveElement = (UINT)sizeof(RKG_DISP_DIAG_INTR);
  IA.NumOfTargets = 0;
  IA.ppDisplayStateIntrusive = NULL;
  KCHECK(F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA) == STATUS_SUCCESS && Dev->DispDiag.IntrCalls == 3,
         "intrusive with 0 targets succeeds: calls %ld", Dev->DispDiag.IntrCalls);

  // 目标 1 断开与目标 3 越界：只写子状态。
  memset(&I1, 0, sizeof(I1));
  I1.VidPnTargetId = 1;
  I1.MonitorState = 0x55u;
  I1.DisplayScanoutState = 0x66u;
  I1.ReturnSubStatus = 0;
  memset(&I2, 0, sizeof(I2));
  I2.VidPnTargetId = 3;
  I2.MonitorState = 0x77u;
  I2.DisplayScanoutState = 0x88u;
  I2.ReturnSubStatus = 0;
  IP[0] = &I1;
  IP[1] = &I2;
  IA.NumOfTargets = 2;
  IA.ppDisplayStateIntrusive = (DXGK_DISPLAYSTATE_INTRUSIVE **)IP;
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_SUCCESS && I1.MonitorState == 0x55u && I1.DisplayScanoutState == 0x66u &&
         I1.ReturnSubStatus == RKG_DISP_DIAG_SUB_MONITOR_NOT_CONNECTED &&
         I2.MonitorState == 0x77u && I2.DisplayScanoutState == 0x88u &&
         I2.ReturnSubStatus == RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND,
         "intrusive disconnected+out-of-range: I1 sub 0x%x (mon %u), I2 sub 0x%x (mon %u)",
         I1.ReturnSubStatus, I1.MonitorState, I2.ReturnSubStatus, I2.MonitorState);

  // 目标 2（DP）：AUX 成功时 READY；PHY 未上电读失败时 NOT_READY + ERROR_HARDWARE。
  memset(&I3, 0, sizeof(I3));
  I3.VidPnTargetId = 2;
  IP[0] = &I3;
  IA.NumOfTargets = 1;
  IA.ppDisplayStateIntrusive = (DXGK_DISPLAYSTATE_INTRUSIVE **)IP;
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_SUCCESS && I3.MonitorState == RKG_DISP_DIAG_MONITOR_READY &&
         I3.DisplayScanoutState == RKG_DISP_DIAG_SCANOUT_ACTIVE &&
         I3.DisplayErrorState == RKG_DISP_DIAG_ERR_NONE &&
         I3.DisplayBandwidth == RKG_DISP_DIAG_BW_SUFFICIENT &&
         I3.ReturnSubStatus == RKG_DISP_DIAG_SUB_SUCCESS && Disp->DpTgt.Dp.AuxTransfers == 1,
         "intrusive target 2 AUX ok: monitor %u scanout %u err %u bw %u sub 0x%x transfers %lu",
         I3.MonitorState, I3.DisplayScanoutState, I3.DisplayErrorState, I3.DisplayBandwidth, I3.ReturnSubStatus,
         Disp->DpTgt.Dp.AuxTransfers);
  // 关掉目标 2 的最后一个使能图层（ESMART0）：出图但没有图层 -> ACTIVE_BLACK。
  if (!DiagWinCtrlPa(RKG_DISP_WIN_ESMART0, &WinPa)) kshim_fail("TEST", "ESMART0 has no control register");
  kshim_mmio_poke32(WinPa, 0u);
  Disp->DpTgt.Dp.PhyOn = FALSE;
  memset(&I3, 0, sizeof(I3));
  I3.VidPnTargetId = 2;
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_SUCCESS && I3.MonitorState == RKG_DISP_DIAG_MONITOR_NOT_READY &&
         I3.DisplayScanoutState == RKG_DISP_DIAG_SCANOUT_ACTIVE_BLACK &&
         I3.ReturnSubStatus == RKG_DISP_DIAG_SUB_ERROR_HARDWARE,
         "intrusive target 2 AUX unavailable: monitor %u scanout %u sub 0x%x (want NOT_READY, ACTIVE_BLACK, ERROR_HARDWARE)",
         I3.MonitorState, I3.DisplayScanoutState, I3.ReturnSubStatus);
  Disp->DpTgt.Dp.PhyOn = TRUE;

  // 侵入读法的拒绝与空元素。
  KCHECK(F.DxgkDdiGetDisplayStateIntrusive(NULL, &IA) == STATUS_INVALID_PARAMETER,
         "intrusive null context -> STATUS_INVALID_PARAMETER");
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, NULL);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ARGS] == 3,
         "intrusive null args: status 0x%08lx, args cause %ld", St, Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ARGS]);
  IP[0] = NULL;
  IA.NumOfTargets = 1;
  IA.ppDisplayStateIntrusive = (DXGK_DISPLAYSTATE_INTRUSIVE **)IP;
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_DEVICE_HARDWARE_ERROR && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL] == 6,
         "intrusive single null element: status 0x%08lx, item-null cause %ld", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_ITEM_NULL]);
  Dev->PowerState = PowerDeviceD2;
  kshim_mmio_trace_clear();
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_DEVICE_POWERED_OFF && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_POWER] == 2 &&
         kshim_mmio_trace_count() == 0,
         "intrusive D2: status 0x%08lx, power cause %ld, mmio %lu", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_POWER], kshim_mmio_trace_count());
  Dev->PowerState = PowerDeviceD0;
  Dev->Disp = NULL;
  St = F.DxgkDdiGetDisplayStateIntrusive(F.Context, &IA);
  KCHECK(St == STATUS_DRIVER_INTERNAL_ERROR && Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_READ_NODISPLAY] == 2,
         "intrusive without display context: status 0x%08lx, no-display cause %ld", St,
         Dev->DispDiag.CauseCount[RKG_DISP_DIAG_C_READ_NODISPLAY]);

  Dev->Disp = NULL;
  DispFree(Disp);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 9. feature.c：登记表开关、特性表与系统侧退回链
// =====================================================================================================================
typedef struct {
  ULONG  Calls;
  HANDLE LastHandle;
  ULONG  LastFeatureId;
  UINT   LastSupportState;
  BOOLEAN Enabled;
  NTSTATUS Status;
} FEATURE_QFS_STATE;

// ddi.c 的开关读取入口；hwq.h 的主机侧不声明（只有 .c 自己调用），这里就地声明。
VOID RkgHwSchReadSwitch(PCUNICODE_STRING RegistryPath);
VOID RkgHwfqReadSwitch(PCUNICODE_STRING RegistryPath);
// 同一份开关的读出（ddi.c 的 RkgHwfqLoadValue）：Present 是"参数键里有这个值"，Value 是归一到 0/1 的取值。
VOID RkgHwfqLoadValue(BOOLEAN *Present, ULONG *Value);

static FEATURE_QFS_STATE g_FeatureQfs;

static NTSTATUS APIENTRY FakeFeatureQuerySupport(INOUT_PDXGKARGCB_QUERYFEATURESUPPORT pArgs)
{
  g_FeatureQfs.Calls++;
  g_FeatureQfs.LastHandle = pArgs->DeviceHandle;
  g_FeatureQfs.LastFeatureId = (ULONG)pArgs->FeatureId;
  g_FeatureQfs.LastSupportState = pArgs->DriverSupportState;
  pArgs->Enabled = g_FeatureQfs.Enabled;
  return g_FeatureQfs.Status;
}

static VOID TestFeatureModule(VOID)
{
  PGPU_DEVICE    Dev;
  ULONG          Mark;
  ULONG          CallOk;
  ULONG          Ret;
  RKG_FEATURE_SUPPORT Sup;
  uint32_t       IfaceSize = 0xDEADu;
  UNICODE_STRING SvcPath;

  KmdCaseBegin("diag: feature switches and queries");
  RtlInitUnicodeString(&SvcPath, g_SvcPath);
  KmdRegEnable(TRUE);

  // ---- Parameters\FeatureProbe：DriverEntry 读一次；只有 1 算打开 ----
  KmdRegClear();
  KmdRegEnable(TRUE);
  Mark = KmdLogMark();
  RkgFeatureReadSwitch(&SvcPath);
  KCHECK(RkgFeatureProbeBitsGet() == 0u && KmdLogCount(Mark, "feature: switch") == 0,
         "FeatureProbe absent: bits %lu, %lu switch log(s)", RkgFeatureProbeBitsGet(),
         KmdLogCount(Mark, "feature: switch"));
  KmdRegSetDword(KMD_REG_PARAMETERS, L"FeatureProbe", 1);
  Mark = KmdLogMark();
  RkgFeatureReadSwitch(&SvcPath);
  KCHECK(RkgFeatureProbeBitsGet() == 1u &&
         KmdLogCount(Mark, "feature: switch 1 from Parameters\\FeatureProbe: NATIVE_FENCE is declared as supported") == 1,
         "FeatureProbe 1: bits %lu, log %lu", RkgFeatureProbeBitsGet(),
         KmdLogCount(Mark, "feature: switch 1 from Parameters\\FeatureProbe"));
  KmdRegSetDword(KMD_REG_PARAMETERS, L"FeatureProbe", 2);
  Mark = KmdLogMark();
  RkgFeatureReadSwitch(&SvcPath);
  KCHECK(RkgFeatureProbeBitsGet() == 0u &&
         KmdLogCount(Mark, "feature: switch 2 from Parameters\\FeatureProbe is not 0 or 1 -> treated as 0") == 1,
         "FeatureProbe 2: bits %lu, warn %lu", RkgFeatureProbeBitsGet(),
         KmdLogCount(Mark, "feature: switch 2 from Parameters\\FeatureProbe is not 0 or 1"));
  KmdRegSetDword(KMD_REG_PARAMETERS, L"FeatureProbe", 0);
  Mark = KmdLogMark();
  RkgFeatureReadSwitch(&SvcPath);
  KCHECK(RkgFeatureProbeBitsGet() == 0u && KmdLogCount(Mark, "feature: switch") == 0,
         "FeatureProbe 0 is silent: bits %lu, switch log %lu", RkgFeatureProbeBitsGet(),
         KmdLogCount(Mark, "feature: switch"));
  KmdRegEnable(FALSE);
  Mark = KmdLogMark();
  RkgFeatureReadSwitch(&SvcPath);
  KCHECK(RkgFeatureProbeBitsGet() == 0u && KmdLogCount(Mark, "feature: switch") == 0,
         "unreadable Parameters key keeps FeatureProbe 0: bits %lu", RkgFeatureProbeBitsGet());

  // 每次读取前先清掉上一位，再放 1，交给下面的系统查询使用。
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"FeatureProbe", 1);
  RkgFeatureReadSwitch(&SvcPath);
  KCHECK(RkgFeatureProbeBitsGet() == 1u, "FeatureProbe 1 reloaded for query: bits %lu", RkgFeatureProbeBitsGet());

  // 特性表与纯判定入口（feature.h）也按三个开关走一遍。
  KCHECK(RkgFeatureEntry(RKG_FEATURE_ID_HWSCH) != NULL &&
         strcmp(RkgFeatureEntry(RKG_FEATURE_ID_HWSCH)->Name, "HWSCH") == 0 &&
         RkgFeatureEntry(99u) == NULL && strcmp(RkgFeatureName(99u), "?") == 0,
         "feature table lookup: HWSCH present, 99 absent with name ?");
  KCHECK(RkgFeatureSupport(RKG_FEATURE_ID_HWSCH, 1u, 1u, 0u, 0u, 0u, &Sup) == RKG_FEATURE_QUERY_KNOWN &&
         Sup.SupportedByDriver == 1u && Sup.SupportedOnCurrentConfig == 1u &&
         Sup.MinVersion == 1u && Sup.MaxVersion == 1u,
         "HWSCH with HwSchOn 1: supported %u/%u versions %u..%u", Sup.SupportedByDriver,
         Sup.SupportedOnCurrentConfig, Sup.MinVersion, Sup.MaxVersion);
  KCHECK(RkgFeatureSupport(RKG_FEATURE_ID_HWSCH, 1u, 2u, 0u, 0u, 0u, &Sup) == RKG_FEATURE_QUERY_KNOWN &&
         Sup.SupportedByDriver == 0u && Sup.MaxVersion == 0u,
         "HWSCH with HwSchOn 2 (query only): supported %u max %u", Sup.SupportedByDriver, Sup.MaxVersion);
  KCHECK(RkgFeatureSupport(RKG_FEATURE_ID_NATIVE_FENCE, 1u, 0u, 1u, 0u, 0u, &Sup) == RKG_FEATURE_QUERY_KNOWN &&
         Sup.SupportedByDriver == 1u,
         "NATIVE_FENCE with ProbeBits bit0: supported %u", Sup.SupportedByDriver);
  KCHECK(RkgFeatureSupport(RKG_FEATURE_ID_HWFLIPQUEUE, 1u, 0u, 0u, 1u, 1u, &Sup) == RKG_FEATURE_QUERY_KNOWN &&
         Sup.SupportedByDriver == 1u &&
         RkgFeatureSupport(RKG_FEATURE_ID_HWFLIPQUEUE, 1u, 0u, 0u, 1u, 0u, &Sup) == RKG_FEATURE_QUERY_KNOWN &&
         Sup.SupportedByDriver == 0u,
         "HWFLIPQUEUE needs both switch 1 and ready 1");
  KCHECK(RkgFeatureSupport(RKG_FEATURE_ID_KMD_SIGNAL_CPU_EVENT, 0u, 0u, 0u, 0u, 0u, &Sup) ==
         RKG_FEATURE_QUERY_KNOWN && Sup.SupportedByDriver == 1u,
         "KMD_SIGNAL_CPU_EVENT is always implemented: supported %u", Sup.SupportedByDriver);
  KCHECK(RkgFeatureSupport(99u, 1u, 1u, 1u, 1u, 1u, &Sup) == RKG_FEATURE_QUERY_UNKNOWN && Sup.SupportedByDriver == 0u,
         "unknown feature id returns UNKNOWN and clears out");
  KCHECK(RkgFeatureInterfaceQuery(RKG_FEATURE_ID_HWSCH, 1u, 1u, 1u, 0u, 0u, 0u, &IfaceSize) == RKG_FEATURE_IFACE_OK &&
         IfaceSize == 0u,
         "interface query HWSCH v1: OK, size %u", IfaceSize);
  KCHECK(RkgFeatureInterfaceQuery(RKG_FEATURE_ID_HWSCH, 2u, 1u, 1u, 0u, 0u, 0u, &IfaceSize) ==
         RKG_FEATURE_IFACE_BAD_VERSION,
         "interface query HWSCH v2: BAD_VERSION");
  KCHECK(RkgFeatureInterfaceQuery(RKG_FEATURE_ID_LDA_GPUPV, 1u, 1u, 1u, 0u, 0u, 0u, &IfaceSize) ==
         RKG_FEATURE_IFACE_UNSUPPORTED,
         "interface query LDA_GPUPV: UNSUPPORTED");
  KCHECK(RkgFeatureRoute(1u, 27u) == RKG_FEATURE_VIA_IFACE && RkgFeatureRoute(0u, 30u) == RKG_FEATURE_VIA_QFS &&
         RkgFeatureRoute(0u, 27u) == RKG_FEATURE_VIA_IFE && RkgFeatureRoute(0u, 28u) == RKG_FEATURE_VIA_NONE,
         "route selection: iface wins, 29..32 qfs, 27 ife, 28 none");
  KCHECK(RkgFeatureProbeNormalize(1u, 1u) == 1u && RkgFeatureProbeNormalize(1u, 0u) == 0u &&
         RkgFeatureProbeNormalize(1u, 2u) == 0u && RkgFeatureProbeNormalize(0u, 1u) == 0u,
         "FeatureProbe normalize only accepts present and value 1");

  // ---- 2.7～3.1 档（主机按 RKG_DDI_LEVEL 30 编译）：StartDevice 取系统接口是空操作 ----
  Dev = KmdDevAdd();
  Dev->FeatureIfaceOk = TRUE;
  RkgFeatureGetSystemInterface(NULL);
  RkgFeatureGetSystemInterface(Dev);
  KCHECK(Dev->FeatureIfaceOk == TRUE, "level 30 RkgFeatureGetSystemInterface leaves the adapter unchanged");

  // ---- 系统侧查询：WDDM 3.0 走 qfs（DxgkCbQueryFeatureSupport） ----
  memset(&g_FeatureQfs, 0, sizeof(g_FeatureQfs));
  Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0x1234u;
  Dev->Iface.DxgkCbQueryFeatureSupport = FakeFeatureQuerySupport;
  g_FeatureQfs.Status = STATUS_SUCCESS;
  g_FeatureQfs.Enabled = FALSE;

  // Dev 为空：清零 CallOk，不回调。
  CallOk = 0xDEADu;
  Ret = RkgFeatureQueryOsEnabled(NULL, RKG_FEATURE_ID_HWSCH, &CallOk);
  KCHECK(Ret == 0u && CallOk == 0u && g_FeatureQfs.Calls == 0u,
         "null Dev: enabled %lu, call ok %lu, callbacks %lu (want 0, 0, 0)", Ret, CallOk, g_FeatureQfs.Calls);

  // 第一个特性不支持（写一次原因），随后同一特性开启成功。
  Mark = KmdLogMark();
  CallOk = 0xDEADu;
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_HWSCH, &CallOk);
  KCHECK(Ret == 0u && CallOk == 1u && g_FeatureQfs.Calls == 1u &&
         g_FeatureQfs.LastHandle == Dev->DxgkDeviceHandle &&
         g_FeatureQfs.LastFeatureId == (ULONG)RKG_FEATURE_ID_HWSCH &&
         g_FeatureQfs.LastSupportState == 2u &&
         KmdLogCount(Mark, "feature: HWSCH os enabled 0 ver 1 known 1 drv 1 cfg 0 via qfs") == 1 &&
         KmdLogCount(Mark, "feature: HWSCH not enabled: the OS answer is 0 (known 1 drv 1 cfg 0 via qfs)") == 1,
         "HWSCH disabled: enabled %lu, callok %lu, calls %lu, handle %p, id %lu, state %u",
         Ret, CallOk, g_FeatureQfs.Calls, g_FeatureQfs.LastHandle, g_FeatureQfs.LastFeatureId,
         g_FeatureQfs.LastSupportState);
  g_FeatureQfs.Enabled = TRUE;
  Mark = KmdLogMark();
  CallOk = 0u;
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_HWSCH, &CallOk);
  KCHECK(Ret == 1u && CallOk == 1u && g_FeatureQfs.Calls == 2u &&
         KmdLogCount(Mark, "feature: HWSCH os enabled 1 ver 1 known 1 drv 1 cfg 1 via qfs") == 1 &&
         KmdLogCount(Mark, "feature: HWSCH not enabled") == 0,
         "HWSCH enabled: enabled %lu, callok %lu, calls %lu, log %lu", Ret, CallOk, g_FeatureQfs.Calls,
         KmdLogCount(Mark, "feature: HWSCH os enabled 1"));

  // 第二个特性不支持：自己的日志格必须与第一个分开（去重表按特性号分格）。
  g_FeatureQfs.Enabled = FALSE;
  Mark = KmdLogMark();
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_HWFLIPQUEUE, &CallOk);
  KCHECK(Ret == 0u && CallOk == 1u && g_FeatureQfs.LastFeatureId == (ULONG)RKG_FEATURE_ID_HWFLIPQUEUE &&
         KmdLogCount(Mark, "feature: HWFLIPQUEUE not enabled: the OS answer is 0") == 1,
         "HWFLIPQUEUE disabled: enabled %lu, callok %lu, log %lu", Ret, CallOk,
         KmdLogCount(Mark, "feature: HWFLIPQUEUE not enabled"));
  Mark = KmdLogMark();
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_HWFLIPQUEUE, NULL);
  KCHECK(Ret == 0u && KmdLogCount(Mark, "feature: HWFLIPQUEUE not enabled") == 0,
         "second HWFLIPQUEUE rejection only counts: enabled %lu, log %lu", Ret,
         KmdLogCount(Mark, "feature: HWFLIPQUEUE not enabled"));

  // 特性号 39 以上共用最后一格：99 与 100 的拒绝只写第一行。
  Mark = KmdLogMark();
  Ret = RkgFeatureQueryOsEnabled(Dev, 99u, &CallOk);
  KCHECK(Ret == 0u && CallOk == 1u && KmdLogCount(Mark, "feature: ? not enabled: the OS answer is 0") == 1,
         "feature 99 disabled: log %lu", KmdLogCount(Mark, "feature: ? not enabled"));
  Mark = KmdLogMark();
  Ret = RkgFeatureQueryOsEnabled(Dev, 100u, &CallOk);
  KCHECK(Ret == 0u && CallOk == 1u && KmdLogCount(Mark, "feature: ? not enabled") == 0,
         "feature 100 shares the last log slot: log %lu", KmdLogCount(Mark, "feature: ? not enabled"));

  // 回调失败：返回 0，CallOk=0，日志记录状态；同一原因只写第一次。
  g_FeatureQfs.Status = STATUS_IO_TIMEOUT;
  g_FeatureQfs.Enabled = TRUE;
  Mark = KmdLogMark();
  CallOk = 0xDEADu;
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_LDA_GPUPV, &CallOk);
  KCHECK(Ret == 0u && CallOk == 0u &&
         KmdLogCount(Mark, "feature: LDA_GPUPV os enabled 0 ver 0 known 0 drv 0 cfg 0 via qfs") == 1 &&
         KmdLogCount(Mark, "feature: LDA_GPUPV not enabled: the qfs query failed (status 0xc00000b5)") == 1,
         "qfs status failure: enabled %lu, callok %lu, log failure %lu", Ret, CallOk,
         KmdLogCount(Mark, "the qfs query failed"));
  Mark = KmdLogMark();
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_LDA_GPUPV, &CallOk);
  KCHECK(Ret == 0u && CallOk == 0u && KmdLogCount(Mark, "the qfs query failed") == 0,
         "second qfs failure only counts: enabled %lu, callok %lu, log %lu", Ret, CallOk,
         KmdLogCount(Mark, "the qfs query failed"));

  // 成功且 CallOk 为空：返回允许值，不写 CallOk。
  g_FeatureQfs.Status = STATUS_SUCCESS;
  g_FeatureQfs.Enabled = TRUE;
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_NATIVE_FENCE, NULL);
  KCHECK(Ret == 1u && g_FeatureQfs.Calls == 9u && g_FeatureQfs.LastFeatureId == (ULONG)RKG_FEATURE_ID_NATIVE_FENCE,
         "NATIVE_FENCE enabled with null CallOk: enabled %lu, calls %lu, id %lu", Ret, g_FeatureQfs.Calls,
         g_FeatureQfs.LastFeatureId);

  // 读一次 HwSch 与 HwFlipQueue 开关（QueryOsEnabled 的开关取值路径），确认开关读取后被特性表查询消费。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwSch", 1);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwFlipQueue", 1);
  RkgHwSchReadSwitch(&SvcPath);
  RkgHwfqReadSwitch(&SvcPath);
  Ret = RkgFeatureQueryOsEnabled(Dev, RKG_FEATURE_ID_HWSCH, &CallOk);
  KCHECK(Ret == 1u && CallOk == 1u,
         "HWSCH query after HwSch=1 and HwFlipQueue=1: enabled %lu, callok %lu", Ret, CallOk);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 10. acpi.c：ACPI 方法执行、结果解析、上电/下电路径
// =====================================================================================================================
#define TEST_ACPI_MAX_CALLS 32u
#define TEST_PMU_PHYS   0xFD8D8000ull
#define TEST_CRU_PHYS   0xFD7C0000ull
#define TEST_GPU_PHYS   0xFB000000ull
#define TEST_PMU_LEN    0x1000u
#define TEST_CRU_LEN    0x1000u
#define TEST_GPU_LEN    0x4000u

typedef struct {
  NTSTATUS Status;
  UCHAR    Kind;          // 0 int4、1 int8、2 string、3 nested package、4 flat 10 elements、5 bad sig、
                          // 6 count 0、7 overflow、8 Length field huge
  ULONG64  Value;
  ULONG    OverflowLen;
} ACPI_REPLY;

typedef struct {
  ULONG     Calls;
  ACPI_REPLY Reply[TEST_ACPI_MAX_CALLS];
  HANDLE    Handle[TEST_ACPI_MAX_CALLS];
  ULONG     DeviceUid[TEST_ACPI_MAX_CALLS];
  ULONG     Signature[TEST_ACPI_MAX_CALLS];
  char      Method[TEST_ACPI_MAX_CALLS][8];
  ULONG     InputSize[TEST_ACPI_MAX_CALLS];
  ULONG     OutputSize[TEST_ACPI_MAX_CALLS];
  ULONG     ArgCount[TEST_ACPI_MAX_CALLS];
  USHORT    ArgType[TEST_ACPI_MAX_CALLS][4];
  USHORT    ArgDataLen[TEST_ACPI_MAX_CALLS][4];
  ULONG     ArgValue[TEST_ACPI_MAX_CALLS][4];
} ACPI_TEST_STATE;

static ACPI_TEST_STATE g_Acpi;
static BOOLEAN g_PmuNoIdleAck;
static BOOLEAN g_CruFailP1;
static BOOLEAN g_CruFailP2;

static ULONG AcpiPutArg(PUCHAR P, USHORT Type, USHORT DataLen, ULONG64 Val, ULONG ValBytes)
{
  USHORT *H = (USHORT *)P;

  H[0] = Type;
  H[1] = DataLen;
  RtlZeroMemory(P + 4, (DataLen > 4u) ? (ULONG)DataLen : 4u);
  if (ValBytes != 0u) RtlCopyMemory(P + 4, &Val, ValBytes);
  return 4u + ((DataLen > 4u) ? (ULONG)DataLen : 4u);
}

static NTSTATUS APIENTRY FakeEvalAcpiMethod(HANDLE DeviceHandle, ULONG DeviceUid, PACPI_EVAL_INPUT_BUFFER_COMPLEX AcpiInput,
                                            ULONG AcpiInputSize, PACPI_EVAL_OUTPUT_BUFFER AcpiOutput, ULONG AcpiOutputSize)
{
  ULONG Idx = g_Acpi.Calls;
  ACPI_REPLY R;
  PACPI_METHOD_ARGUMENT InArg;
  PUCHAR OutArg;
  ULONG Off;

  if (Idx >= TEST_ACPI_MAX_CALLS) Idx = TEST_ACPI_MAX_CALLS - 1u;
  g_Acpi.Calls++;
  R = g_Acpi.Reply[Idx];
  g_Acpi.Handle[Idx] = DeviceHandle;
  g_Acpi.DeviceUid[Idx] = DeviceUid;
  g_Acpi.Signature[Idx] = AcpiInput->Signature;
  g_Acpi.InputSize[Idx] = AcpiInputSize;
  g_Acpi.OutputSize[Idx] = AcpiOutputSize;
  g_Acpi.ArgCount[Idx] = AcpiInput->ArgumentCount;
  RtlZeroMemory(g_Acpi.Method[Idx], sizeof(g_Acpi.Method[Idx]));
  RtlCopyMemory(g_Acpi.Method[Idx], AcpiInput->MethodName, 4);

  InArg = (PACPI_METHOD_ARGUMENT)((PUCHAR)AcpiInput + FIELD_OFFSET(ACPI_EVAL_INPUT_BUFFER_COMPLEX, Argument));
  for (ULONG i = 0; i < AcpiInput->ArgumentCount && i < 4u; i++) {
    g_Acpi.ArgType[Idx][i] = InArg->Type;
    g_Acpi.ArgDataLen[Idx][i] = InArg->DataLength;
    g_Acpi.ArgValue[Idx][i] = InArg->Argument;
    InArg = ACPI_METHOD_NEXT_ARGUMENT(InArg);
  }

  RtlZeroMemory(AcpiOutput, AcpiOutputSize);
  AcpiOutput->Signature = ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE;
  OutArg = (PUCHAR)AcpiOutput->Argument;
  switch (R.Kind) {
  case 0:
    Off = AcpiPutArg(OutArg, ACPI_METHOD_ARGUMENT_INTEGER, 4, R.Value, 4);
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) + Off;
    AcpiOutput->Count = 1;
    break;
  case 1:
    Off = AcpiPutArg(OutArg, ACPI_METHOD_ARGUMENT_INTEGER, 8, R.Value, 8);
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) + Off;
    AcpiOutput->Count = 1;
    break;
  case 2:
    Off = AcpiPutArg(OutArg, ACPI_METHOD_ARGUMENT_STRING, 4, R.Value, 4);
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) + Off;
    AcpiOutput->Count = 1;
    break;
  case 3: {
    USHORT InnerLen = 0;
    ((USHORT *)OutArg)[0] = ACPI_METHOD_ARGUMENT_PACKAGE;
    ((USHORT *)OutArg)[1] = 0;
    InnerLen = (USHORT)(AcpiPutArg(OutArg + 4, ACPI_METHOD_ARGUMENT_INTEGER, 4, 0x11u, 4) +
                        AcpiPutArg(OutArg + 12, ACPI_METHOD_ARGUMENT_INTEGER, 8, 0x2233445566778899ull, 8));
    ((USHORT *)OutArg)[1] = InnerLen;
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) + 4u + InnerLen;
    AcpiOutput->Count = 1;
    break;
  }
  case 4: {
    Off = 0;
    for (ULONG i = 0; i < 8u; i++) {
      Off += AcpiPutArg(OutArg + Off, ACPI_METHOD_ARGUMENT_INTEGER, 4, 100u + i, 4);
    }
    Off += AcpiPutArg(OutArg + Off, ACPI_METHOD_ARGUMENT_STRING, 4, 0x41424344u, 4);
    Off += AcpiPutArg(OutArg + Off, ACPI_METHOD_ARGUMENT_INTEGER, 4, 999u, 4);
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) + Off;
    AcpiOutput->Count = 10;
    break;
  }
  case 5:
    AcpiOutput->Signature = 0x12345678u;
    Off = AcpiPutArg(OutArg, ACPI_METHOD_ARGUMENT_INTEGER, 4, R.Value, 4);
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument) + Off;
    AcpiOutput->Count = 1;
    break;
  case 6:
    AcpiOutput->Length = FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER, Argument);
    AcpiOutput->Count = 0;
    break;
  case 7:
    AcpiOutput->Length = R.OverflowLen;
    AcpiOutput->Count = 0;
    break;
  case 8:
    Off = AcpiPutArg(OutArg, ACPI_METHOD_ARGUMENT_INTEGER, 4, R.Value, 4);
    AcpiOutput->Length = 0xFFFFFFFFu;
    AcpiOutput->Count = 1;
    (VOID)Off;
    break;
  default:
    AcpiOutput->Signature = 0;
    AcpiOutput->Length = 0;
    AcpiOutput->Count = 0;
    break;
  }
  return R.Status;
}

typedef struct {
  PGPU_DEVICE             Dev;
  RK3588GPU_ACPI_EVAL_OUT Out;
  NTSTATUS                St;
} ACPI_DISPATCH_CTX;

static VOID EvalAtDispatchHelper(PVOID Ctx)
{
  ACPI_DISPATCH_CTX *C = (ACPI_DISPATCH_CTX *)Ctx;

  C->St = GpuAcpiEval(C->Dev, "PWON", 0, NULL, &C->Out);
}

static VOID TestAcpiEvalAndOp(VOID)
{
  PGPU_DEVICE              Dev;
  RK3588GPU_ACPI_EVAL_OUT  Out;
  RK3588GPU_ACPI_EVAL_IN   In;
  ULONG                    Mark;
  NTSTATUS                 St;
  ULONG                    CallsBefore;
  uint64_t                 Args1[1] = { 5 };
  uint64_t                 Args4[4] = { 0x11111111ull, 0x22222222ull, 0x33333333ull, 0x44444444ull };
  static const char       *BadNames[] = { "", "ABCDE", "1ABC", "_ABC", "abc", "A!BC" };

  KmdCaseBegin("diag: acpi eval and op");
  Dev = KmdDevAdd();
  memset(&g_Acpi, 0, sizeof(g_Acpi));

  // 没有回调 / 没有设备句柄：STATUS_DEVICE_NOT_READY，Out 清零为 NONE。
  memset(&Out, 0xAA, sizeof(Out));
  Mark = KmdLogMark();
  St = GpuAcpiEval(Dev, "PWON", 0, NULL, &Out);
  KCHECK(St == STATUS_DEVICE_NOT_READY && Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0 &&
         Out.Value[0] == 0 && KmdLogCount(Mark, "acpi PWON: no dxgkrnl interface yet") == 1,
         "no ACPI callback: status 0x%08lx, type 0x%x, count %u, log %lu", St, Out.Type, Out.Count,
         KmdLogCount(Mark, "acpi PWON: no dxgkrnl interface yet"));

  Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0x5555u;
  Dev->Iface.DxgkCbEvalAcpiMethod = FakeEvalAcpiMethod;

  // 参数个数越界 / IRQL 不是 PASSIVE：不调回调。
  memset(&Out, 0xAA, sizeof(Out));
  St = GpuAcpiEval(Dev, "PWON", RK3588GPU_ACPI_MAX_ARGS + 1u, Args4, &Out);
  KCHECK(St == STATUS_INVALID_PARAMETER && Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0 &&
         g_Acpi.Calls == 0,
         "arg count %u rejected: status 0x%08lx, type 0x%x, calls %lu", RK3588GPU_ACPI_MAX_ARGS + 1u, St,
         Out.Type, g_Acpi.Calls);
  {
    ACPI_DISPATCH_CTX Ctx;

    Ctx.Dev = Dev;
    Ctx.St = STATUS_SUCCESS;
    memset(&Ctx.Out, 0xAA, sizeof(Ctx.Out));
    kshim_run_at_irql(DISPATCH_LEVEL, EvalAtDispatchHelper, &Ctx);
    KCHECK(Ctx.St == STATUS_INVALID_PARAMETER && Ctx.Out.Type == RK3588GPU_ACPI_TYPE_NONE && g_Acpi.Calls == 0,
           "DISPATCH_LEVEL eval rejected: status 0x%08lx, type 0x%x, calls %lu", Ctx.St, Ctx.Out.Type,
           g_Acpi.Calls);
    memset(&Out, 0, sizeof(Out));
  }

  // 回调为空（有句柄）与句柄为空（有回调）都按设备未就绪。
  Dev->Iface.DxgkCbEvalAcpiMethod = NULL;
  St = GpuAcpiEval(Dev, "PWON", 0, NULL, &Out);
  KCHECK(St == STATUS_DEVICE_NOT_READY && Out.Type == RK3588GPU_ACPI_TYPE_NONE,
         "null callback with handle: status 0x%08lx, type 0x%x", St, Out.Type);
  Dev->Iface.DxgkCbEvalAcpiMethod = FakeEvalAcpiMethod;
  Dev->DxgkDeviceHandle = NULL;
  St = GpuAcpiEval(Dev, "PWON", 0, NULL, &Out);
  KCHECK(St == STATUS_DEVICE_NOT_READY && Out.Type == RK3588GPU_ACPI_TYPE_NONE,
         "null device handle with callback: status 0x%08lx, type 0x%x", St, Out.Type);
  Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0x5555u;

  // 分配失败：STATUS_INSUFFICIENT_RESOURCES，不调回调、不泄漏。
  g_Acpi.Reply[0].Status = STATUS_SUCCESS;
  g_Acpi.Reply[0].Kind = 0;
  g_Acpi.Reply[0].Value = 0x12345678u;
  kshim_fail_alloc_at(1);
  St = GpuAcpiEval(Dev, "PWON", 0, NULL, &Out);
  kshim_fail_alloc_at(0);
  KCHECK(St == STATUS_INSUFFICIENT_RESOURCES && Out.Type == RK3588GPU_ACPI_TYPE_NONE && g_Acpi.Calls == 0,
         "output allocation failure: status 0x%08lx, type 0x%x, calls %lu", St, Out.Type, g_Acpi.Calls);

  // 回调失败：原样返回状态，Out 保持 NONE。
  g_Acpi.Reply[0].Status = STATUS_OBJECT_NAME_NOT_FOUND;
  Mark = KmdLogMark();
  St = GpuAcpiEval(Dev, "PWON", 0, NULL, &Out);
  KCHECK(St == STATUS_OBJECT_NAME_NOT_FOUND && Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0 &&
         g_Acpi.Calls == 1u && g_Acpi.Signature[0] == (ULONG)ACPI_EVAL_INPUT_BUFFER_COMPLEX_SIGNATURE &&
         memcmp(g_Acpi.Method[0], "PWON", 4) == 0 &&
         g_Acpi.Handle[0] == Dev->DxgkDeviceHandle && g_Acpi.DeviceUid[0] == DISPLAY_ADAPTER_HW_ID &&
         g_Acpi.InputSize[0] == (ULONG)sizeof(ACPI_EVAL_INPUT_BUFFER_COMPLEX) &&
         g_Acpi.OutputSize[0] == 512u && g_Acpi.ArgCount[0] == 0 &&
         KmdLogCount(Mark, "acpi PWON -> status 0xc0000034 type -1 count 0") == 1,
         "method failure: status 0x%08lx, type 0x%x, calls %lu, input size %lu, out size %lu, log %lu", St,
         Out.Type, g_Acpi.Calls, g_Acpi.InputSize[0], g_Acpi.OutputSize[0],
         KmdLogCount(Mark, "acpi PWON -> status 0xc0000034"));

  // 单 Integer（4 字节）。
  g_Acpi.Reply[1].Status = STATUS_SUCCESS;
  g_Acpi.Reply[1].Kind = 0;
  g_Acpi.Reply[1].Value = 0x12345678u;
  St = GpuAcpiEval(Dev, "PWON", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_INTEGER && Out.Count == 1u &&
         Out.Value[0] == 0x12345678u && g_Acpi.Calls == 2u,
         "single integer (4 bytes): status 0x%08lx, type %u, count %u, value 0x%llx", St, Out.Type, Out.Count,
         Out.Value[0]);

  // 单 Integer（8 字节）+ 1 个参数：回调看到参数打包与大小。
  g_Acpi.Reply[2].Status = STATUS_SUCCESS;
  g_Acpi.Reply[2].Kind = 1;
  g_Acpi.Reply[2].Value = 0x1122334455667788ull;
  St = GpuAcpiEval(Dev, "CKDV", 1, Args1, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_INTEGER && Out.Count == 1u &&
         Out.Value[0] == 0x1122334455667788ull && g_Acpi.ArgCount[2] == 1u &&
         g_Acpi.ArgType[2][0] == ACPI_METHOD_ARGUMENT_INTEGER && g_Acpi.ArgDataLen[2][0] == 4u &&
         g_Acpi.ArgValue[2][0] == 5u &&
         g_Acpi.InputSize[2] == (ULONG)(FIELD_OFFSET(ACPI_EVAL_INPUT_BUFFER_COMPLEX, Argument) + 8u) &&
         memcmp(g_Acpi.Method[2], "CKDV", 4) == 0,
         "single integer (8 bytes): status 0x%08lx, value 0x%llx, argcount %lu, arg 0x%lx, arglen %u, input size %lu",
         St, Out.Value[0], g_Acpi.ArgCount[2], g_Acpi.ArgValue[2][0], (unsigned)g_Acpi.ArgDataLen[2][0],
         g_Acpi.InputSize[2]);

  // 四个参数：回调看到 4 个 Integer 参数与对应的大小。
  g_Acpi.Reply[3].Status = STATUS_SUCCESS;
  g_Acpi.Reply[3].Kind = 0;
  g_Acpi.Reply[3].Value = 1u;
  St = GpuAcpiEval(Dev, "ABCD", 4, Args4, &Out);
  KCHECK(St == STATUS_SUCCESS && g_Acpi.ArgCount[3] == 4u &&
         g_Acpi.ArgValue[3][0] == 0x11111111u && g_Acpi.ArgValue[3][1] == 0x22222222u &&
         g_Acpi.ArgValue[3][2] == 0x33333333u && g_Acpi.ArgValue[3][3] == 0x44444444u &&
         g_Acpi.InputSize[3] == (ULONG)(FIELD_OFFSET(ACPI_EVAL_INPUT_BUFFER_COMPLEX, Argument) + 4u * 8u),
         "four args packed: argcount %lu, args %lx/%lx/%lx/%lx, input size %lu", g_Acpi.ArgCount[3],
         g_Acpi.ArgValue[3][0], g_Acpi.ArgValue[3][1], g_Acpi.ArgValue[3][2], g_Acpi.ArgValue[3][3],
         g_Acpi.InputSize[3]);

  // 单 String：Type 原样进，Count 1，Value 保持不变（0）。
  g_Acpi.Reply[4].Status = STATUS_SUCCESS;
  g_Acpi.Reply[4].Kind = 2;
  g_Acpi.Reply[4].Value = 0x41424344u;
  St = GpuAcpiEval(Dev, "STRG", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_STRING && Out.Count == 1u &&
         Out.Value[0] == 0,
         "single string: status 0x%08lx, type %u, count %u, value0 0x%llx", St, Out.Type, Out.Count,
         Out.Value[0]);

  // 单 Package（嵌套）：两个 Integer 元素逐个解析（4 字节与 8 字节各一）。
  g_Acpi.Reply[5].Status = STATUS_SUCCESS;
  g_Acpi.Reply[5].Kind = 3;
  St = GpuAcpiEval(Dev, "PKG1", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_PACKAGE && Out.Count == 2u &&
         Out.Value[0] == 0x11u && Out.Value[1] == 0x2233445566778899ull,
         "nested package: status 0x%08lx, type %u, count %u, values 0x%llx/0x%llx", St, Out.Type, Out.Count,
         Out.Value[0], Out.Value[1]);

  // 顶层平铺 Package：10 个元素（8 个 Integer、1 个 String、1 个 Integer），Count 报 10，
  // Value[] 只收前 8 个 Integer，第 9 个 Integer 因 LUT 已满不再写入。
  g_Acpi.Reply[6].Status = STATUS_SUCCESS;
  g_Acpi.Reply[6].Kind = 4;
  St = GpuAcpiEval(Dev, "PKG2", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_PACKAGE && Out.Count == 10u &&
         Out.Value[0] == 100u && Out.Value[7] == 107u,
         "flat package: status 0x%08lx, type %u, count %u, values[0]=%llu [7]=%llu", St, Out.Type,
         Out.Count, Out.Value[0], Out.Value[7]);

  // 输出签名不对、Count 为 0：成功返回但 Out 保持 NONE。
  g_Acpi.Reply[7].Status = STATUS_SUCCESS;
  g_Acpi.Reply[7].Kind = 5;
  g_Acpi.Reply[7].Value = 0x99u;
  St = GpuAcpiEval(Dev, "BADS", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0,
         "bad output signature: status 0x%08lx, type 0x%x, count %u", St, Out.Type, Out.Count);
  g_Acpi.Reply[8].Status = STATUS_SUCCESS;
  g_Acpi.Reply[8].Kind = 6;
  St = GpuAcpiEval(Dev, "ZERO", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0,
         "zero-count output: status 0x%08lx, type 0x%x, count %u", St, Out.Type, Out.Count);

  // 输出 Length 字段越界：解析按分配长度截断，不越界读。
  g_Acpi.Reply[9].Status = STATUS_SUCCESS;
  g_Acpi.Reply[9].Kind = 8;
  g_Acpi.Reply[9].Value = 0xCAFEBABEu;
  St = GpuAcpiEval(Dev, "LONG", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_INTEGER && Out.Count == 1u &&
         Out.Value[0] == 0xCAFEBABEu,
         "huge output Length field clamped: status 0x%08lx, type %u, value 0x%llx", St, Out.Type, Out.Value[0]);

  // 输出不够大：重分配重发一次（512 -> 1024），第二次的输出被解析。
  CallsBefore = g_Acpi.Calls;
  g_Acpi.Reply[CallsBefore].Status = STATUS_BUFFER_OVERFLOW;
  g_Acpi.Reply[CallsBefore].Kind = 7;
  g_Acpi.Reply[CallsBefore].OverflowLen = 1024u;
  g_Acpi.Reply[CallsBefore + 1u].Status = STATUS_SUCCESS;
  g_Acpi.Reply[CallsBefore + 1u].Kind = 0;
  g_Acpi.Reply[CallsBefore + 1u].Value = 0xABCDEFu;
  St = GpuAcpiEval(Dev, "OVER", 0, NULL, &Out);
  KCHECK(St == STATUS_SUCCESS && Out.Type == ACPI_METHOD_ARGUMENT_INTEGER && Out.Value[0] == 0xABCDEFu &&
         g_Acpi.Calls == CallsBefore + 2u && g_Acpi.OutputSize[CallsBefore] == 512u &&
         g_Acpi.OutputSize[CallsBefore + 1u] == 1024u &&
         g_Acpi.InputSize[CallsBefore] == g_Acpi.InputSize[CallsBefore + 1u],
         "buffer overflow retried once: status 0x%08lx, value 0x%llx, calls %lu, out sizes %lu/%lu", St,
         Out.Value[0], g_Acpi.Calls, g_Acpi.OutputSize[CallsBefore], g_Acpi.OutputSize[CallsBefore + 1u]);

  // 所需长度超过上限：不重试，返回 STATUS_BUFFER_OVERFLOW，Out NONE。
  CallsBefore = g_Acpi.Calls;
  g_Acpi.Reply[CallsBefore].Status = STATUS_BUFFER_OVERFLOW;
  g_Acpi.Reply[CallsBefore].Kind = 7;
  g_Acpi.Reply[CallsBefore].OverflowLen = 0x10001u;
  St = GpuAcpiEval(Dev, "BIG", 0, NULL, &Out);
  KCHECK(St == STATUS_BUFFER_OVERFLOW && Out.Type == RK3588GPU_ACPI_TYPE_NONE &&
         g_Acpi.Calls == CallsBefore + 1u,
         "overflow length past max: status 0x%08lx, type 0x%x, calls %lu", St, Out.Type, g_Acpi.Calls);

  // Length 没超过当前缓冲时也不重试（条件要求 Length > OutLen）。
  CallsBefore = g_Acpi.Calls;
  g_Acpi.Reply[CallsBefore].Status = STATUS_BUFFER_OVERFLOW;
  g_Acpi.Reply[CallsBefore].Kind = 7;
  g_Acpi.Reply[CallsBefore].OverflowLen = 512u;
  St = GpuAcpiEval(Dev, "NOSP", 0, NULL, &Out);
  KCHECK(St == STATUS_BUFFER_OVERFLOW && Out.Type == RK3588GPU_ACPI_TYPE_NONE &&
         g_Acpi.Calls == CallsBefore + 1u,
         "overflow with length not greater than buffer: status 0x%08lx, calls %lu", St, g_Acpi.Calls);

  // ---- GpuOpAcpiEval 名字规则与结果映射 ----
  for (ULONG i = 0; i < ARRAYSIZE(BadNames); i++) {
    memset(&In, 0, sizeof(In));
    RtlStringCbCopyA(In.Name, sizeof(In.Name), BadNames[i]);
    memset(&Out, 0xAA, sizeof(Out));
    CallsBefore = g_Acpi.Calls;
    GpuOpAcpiEval(Dev, &In, &Out);
    KCHECK(Out.Result.Status == STATUS_INVALID_PARAMETER && Out.Result.Step == RK3588GPU_STEP_STATE &&
           Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0 && g_Acpi.Calls == CallsBefore,
           "bad ACPI eval name '%s': status 0x%08lx, step %u, type 0x%x, calls %lu", BadNames[i],
           Out.Result.Status, Out.Result.Step, Out.Type, g_Acpi.Calls);
  }
  memset(&In, 0, sizeof(In));
  RtlStringCbCopyA(In.Name, sizeof(In.Name), "ABCDE");
  memset(&Out, 0xAA, sizeof(Out));
  GpuOpAcpiEval(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_INVALID_PARAMETER && Out.Result.Step == RK3588GPU_STEP_STATE &&
         Out.Type == RK3588GPU_ACPI_TYPE_NONE,
         "5-character ACPI name rejected: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);
  memset(&In, 0, sizeof(In));
  RtlStringCbCopyA(In.Name, sizeof(In.Name), "PWON");
  In.ArgCount = RK3588GPU_ACPI_MAX_ARGS + 1u;
  memset(&Out, 0, sizeof(Out));
  GpuOpAcpiEval(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_INVALID_PARAMETER && Out.Result.Step == RK3588GPU_STEP_STATE &&
         Out.Type == RK3588GPU_ACPI_TYPE_NONE,
         "ACPI_EVAL arg count 5 rejected: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);

  memset(&In, 0, sizeof(In));
  In.Name[0] = 'A';
  In.Name[1] = 0;
  In.Name[2] = 'X';                      // NUL 之后的填充不是 0
  memset(&Out, 0, sizeof(Out));
  GpuOpAcpiEval(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_INVALID_PARAMETER && Out.Result.Step == RK3588GPU_STEP_STATE,
         "non-zero padding after NUL rejected: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);

  // 1 字符名字合法，返回的 Integer 进 Out，状态与步骤按成功填。
  CallsBefore = g_Acpi.Calls;
  g_Acpi.Reply[CallsBefore].Status = STATUS_SUCCESS;
  g_Acpi.Reply[CallsBefore].Kind = 0;
  g_Acpi.Reply[CallsBefore].Value = 0x42u;
  memset(&In, 0, sizeof(In));
  In.Name[0] = 'A';
  In.ArgCount = 0;
  memset(&Out, 0, sizeof(Out));
  GpuOpAcpiEval(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_SUCCESS && Out.Result.Step == RK3588GPU_STEP_DONE &&
         Out.Type == ACPI_METHOD_ARGUMENT_INTEGER && Out.Count == 1u && Out.Value[0] == 0x42u &&
         g_Acpi.Calls == CallsBefore + 1u && g_Acpi.Method[CallsBefore][0] == 'A' &&
         g_Acpi.Method[CallsBefore][1] == 0,
         "valid 1-char ACPI_EVAL: status 0x%08lx, step %u, type %u, count %u, value 0x%llx", Out.Result.Status,
         Out.Result.Step, Out.Type, Out.Count, Out.Value[0]);

  // 回调失败时 Step 报 ACPI。
  CallsBefore = g_Acpi.Calls;
  g_Acpi.Reply[CallsBefore].Status = STATUS_OBJECT_NAME_NOT_FOUND;
  g_Acpi.Reply[CallsBefore].Kind = 0;
  memset(&In, 0, sizeof(In));
  RtlStringCbCopyA(In.Name, sizeof(In.Name), "PWOF");
  memset(&Out, 0, sizeof(Out));
  GpuOpAcpiEval(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_OBJECT_NAME_NOT_FOUND && Out.Result.Step == RK3588GPU_STEP_ACPI &&
         Out.Type == RK3588GPU_ACPI_TYPE_NONE && Out.Count == 0,
         "ACPI_EVAL failure maps step ACPI: status 0x%08lx, step %u, type 0x%x", Out.Result.Status,
         Out.Result.Step, Out.Type);

  Dev->Iface.DxgkCbEvalAcpiMethod = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// PMU 写回调：按 acpi/hw 的开关写值模拟电源域与总线空闲应答。
static BOOLEAN TestPmuWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width == 4u) {
    ULONG64 Off = Pa - TEST_PMU_PHYS;

    if (Off == PMU_BUS_IDLE_SFTCON0) {
      kshim_mmio_poke32(Pa, (ULONG)Value);
      if (!g_PmuNoIdleAck) {
        if ((ULONG)Value == PMU_IDLE_REQUEST) {
          kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BUS_IDLE_ACK0, PMU_GPU_BIT);
          kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BUS_IDLE_ST0, PMU_GPU_BIT);
        } else if ((ULONG)Value == PMU_IDLE_RELEASE) {
          kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BUS_IDLE_ACK0, 0u);
          kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BUS_IDLE_ST0, 0u);
        }
      }
      return FALSE;                             // 自己已写入（返回 FALSE = 不让 kshim 再按原值覆盖）
    }
    if (Off == PMU_PWR_GATE_SFTCON0) {
      kshim_mmio_poke32(Pa, (ULONG)Value);
      if ((ULONG)Value == PMU_PWR_ON) {
        kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BISR_STATUS4, PMU_GPU_REPAIR_BIT);
        kshim_mmio_poke32(TEST_PMU_PHYS + PMU_PWR_GATE_ST0, 1u);
      } else if ((ULONG)Value == PMU_PWR_OFF) {
        kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BISR_STATUS4, 0u);
        kshim_mmio_poke32(TEST_PMU_PHYS + PMU_PWR_GATE_ST0, 0u);
      }
      return FALSE;
    }
  }
  return TRUE;
}

// CRU 写回调：高 16 位写使能、低 16 位数据，模拟 CLKSEL_CON158 与 GATE_CON66/67 的组合写入。
static BOOLEAN TestCruWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) return FALSE;
  {
    ULONG64 Off = Pa - TEST_CRU_PHYS;
    ULONG   V = (ULONG)Value;
    ULONG   Old = kshim_mmio_peek32(Pa);
    ULONG   Mask = V >> 16;
    ULONG   Data = V & 0xFFFFu;
    ULONG   New;

    if (Off == CRU_CLKSEL_CON158 && g_CruFailP1) {
      kshim_mmio_poke32(Pa, V);
      return FALSE;
    }
    if (Off == CRU_GATE_CON66 && V == CRU_GATE66_OPEN && g_CruFailP2) {
      return FALSE;                              // 模拟门一直打不开
    }
    New = (Old & ~Mask) | (Data & Mask);
    kshim_mmio_poke32(Pa, New);
    return FALSE;                                // 自己已写入，不按原值覆盖
  }
}

static VOID PowerStateSet(BOOLEAN On, BOOLEAN GateClosed)
{
  kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BISR_STATUS4, On ? PMU_GPU_REPAIR_BIT : 0u);
  kshim_mmio_poke32(TEST_PMU_PHYS + PMU_PWR_GATE_ST0, On ? 1u : 0u);
  kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BUS_IDLE_ACK0, 0u);
  kshim_mmio_poke32(TEST_PMU_PHYS + PMU_BUS_IDLE_ST0, 0u);
  kshim_mmio_poke32(TEST_CRU_PHYS + CRU_GATE_CON66, GateClosed ? CRU_GATE66_GPU_BITS : 0u);
  kshim_mmio_poke32(TEST_CRU_PHYS + CRU_GATE_CON67, 0u);
  kshim_mmio_poke32(TEST_CRU_PHYS + CRU_CLKSEL_CON158, 5u);
}

static VOID PowerGpuSet(ULONG GpuId, BOOLEAN MatchExpected)
{
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_ID, GpuId);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_L2_FEATURES, MatchExpected ? GPU_EXPECT_L2_FEATURES : 0x11111111u);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_MEM_FEATURES, MatchExpected ? GPU_EXPECT_MEM_FEATURES : 0x22222222u);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_AS_PRESENT, MatchExpected ? GPU_EXPECT_AS_PRESENT : 0x33u);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_SHADER_PRESENT, (ULONG)GPU_EXPECT_SHADER_PRESENT);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_SHADER_PRESENT + 4u, (ULONG)(GPU_EXPECT_SHADER_PRESENT >> 32));
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_STATUS, 0x55u);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_MMU_FEATURES, 0x1234u);
  kshim_mmio_poke32(TEST_GPU_PHYS + GPU_CSF_ID, 0x5678u);
  kshim_mmio_poke32(TEST_GPU_PHYS + MCU_STATUS, 0x77u);
}

static VOID TestAcpiPowerPaths(VOID)
{
  PGPU_DEVICE              Dev;
  volatile UCHAR          *PmuVa;
  volatile UCHAR          *CruVa;
  volatile UCHAR          *GpuVa;
  RK3588GPU_POWER_IN       In;
  RK3588GPU_POWER_OUT      Out;
  ULONG64                  AcpiResult[4];
  ULONG                    Step;
  ULONG                    Mark;
  NTSTATUS                 St;

  KmdCaseBegin("diag: acpi power off/on paths");
  Dev = KmdDevAdd();
  PmuVa = kshim_mmio_add("pmu", TEST_PMU_PHYS, TEST_PMU_LEN, NULL, TestPmuWrite, NULL);
  CruVa = kshim_mmio_add("cru", TEST_CRU_PHYS, TEST_CRU_LEN, NULL, TestCruWrite, NULL);
  GpuVa = kshim_mmio_add("gpu", TEST_GPU_PHYS, TEST_GPU_LEN, NULL, NULL, NULL);
  Dev->Pmu = (volatile ULONG *)PmuVa;
  Dev->Cru = (volatile ULONG *)CruVa;
  Dev->Regs = GpuVa;
  Dev->RegsLen = TEST_GPU_LEN;
  Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0x7777u;
  Dev->Iface.DxgkCbEvalAcpiMethod = FakeEvalAcpiMethod;
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_PmuNoIdleAck = FALSE;
  g_CruFailP1 = FALSE;
  g_CruFailP2 = FALSE;

  // ---- GpuPowerDown：手动路径不改 PowerPath、不调 ACPI，Step 不动 ----
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  Dev->PowerPath = GPU_PWR_MANUAL;
  Step = 0xAAu;
  AcpiResult[0] = 0x11u;
  St = GpuPowerDown(Dev, GPU_PWR_MANUAL, AcpiResult, &Step);
  KCHECK(St == STATUS_SUCCESS && Dev->PowerPath == GPU_PWR_MANUAL && Step == 0xAAu && g_Acpi.Calls == 0u,
         "power off manual: status 0x%08lx, path %lu, step 0x%lx, acpi calls %lu", St, Dev->PowerPath, Step,
         g_Acpi.Calls);

  // ---- GpuPowerDown：驱动侧成功（PMU 域开 -> 空闲 + 断电 + 关门） ----
  PowerStateSet(TRUE, FALSE);
  Dev->PowerPath = GPU_PWR_DRIVER;
  Step = 0xAAu;
  Mark = KmdLogMark();
  St = GpuPowerDown(Dev, GPU_PWR_DRIVER, AcpiResult, &Step);
  KCHECK(St == STATUS_SUCCESS && Dev->PowerPath == GPU_PWR_NONE &&
         (kshim_mmio_peek32(TEST_PMU_PHYS + PMU_BISR_STATUS4) & PMU_GPU_REPAIR_BIT) == 0u &&
         (kshim_mmio_peek32(TEST_CRU_PHYS + CRU_GATE_CON66) & CRU_GATE66_GPU_BITS) == CRU_GATE66_GPU_BITS &&
         KmdLogCount(Mark, "power off: 14c<-00010001") == 1,
         "power off driver path: status 0x%08lx, path %lu, pmu290 0x%lx, gate66 0x%lx",
         St, Dev->PowerPath, kshim_mmio_peek32(TEST_PMU_PHYS + PMU_BISR_STATUS4),
         kshim_mmio_peek32(TEST_CRU_PHYS + CRU_GATE_CON66));

  // 总线空闲等不到：STATUS_IO_TIMEOUT，Step 报 PRECHECK，PowerPath 不动。
  PowerStateSet(TRUE, FALSE);
  g_PmuNoIdleAck = TRUE;
  Dev->PowerPath = GPU_PWR_DRIVER;
  Step = RK3588GPU_STEP_DONE;
  St = GpuPowerDown(Dev, GPU_PWR_DRIVER, AcpiResult, &Step);
  g_PmuNoIdleAck = FALSE;
  KCHECK(St == STATUS_IO_TIMEOUT && Step == RK3588GPU_STEP_PRECHECK && Dev->PowerPath == GPU_PWR_DRIVER,
         "power off driver timeout: status 0x%08lx, step %lu, path %lu", St, Step, Dev->PowerPath);

  // ---- GpuPowerDown：ACPI 路径成功（PWOF=0、CLKD=0xD2），AcpiOn 清 0，PowerPath 清 NONE ----
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS;
  g_Acpi.Reply[0].Kind = 0;
  g_Acpi.Reply[0].Value = 0u;
  g_Acpi.Reply[1].Status = STATUS_SUCCESS;
  g_Acpi.Reply[1].Kind = 0;
  g_Acpi.Reply[1].Value = CRU_GATE66_GPU_BITS;
  Dev->PowerPath = GPU_PWR_ACPI;
  Dev->AcpiOn = TRUE;
  AcpiResult[0] = 0xEEu;
  AcpiResult[1] = 0xEEu;
  Step = 0xAAu;
  St = GpuPowerDown(Dev, GPU_PWR_ACPI, AcpiResult, &Step);
  KCHECK(St == STATUS_SUCCESS && Dev->AcpiOn == FALSE && Dev->PowerPath == GPU_PWR_NONE &&
         AcpiResult[0] == 0u && AcpiResult[1] == CRU_GATE66_GPU_BITS && Step == 0xAAu &&
         g_Acpi.Calls == 2u && memcmp(g_Acpi.Method[0], "PWOF", 4) == 0 &&
         memcmp(g_Acpi.Method[1], "CLKD", 4) == 0,
         "power off ACPI ok: status 0x%08lx, acpion %u, path %lu, results %llu/%llu, calls %lu", St, Dev->AcpiOn,
         Dev->PowerPath, AcpiResult[0], AcpiResult[1], g_Acpi.Calls);

  // PWOF 返回值不对：失败，Step ACPI，AcpiOn 保持（还没到清 0 的那一步）。
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS;
  g_Acpi.Reply[0].Kind = 0;
  g_Acpi.Reply[0].Value = 1u;
  Dev->PowerPath = GPU_PWR_ACPI;
  Dev->AcpiOn = TRUE;
  AcpiResult[0] = 0xEEu;
  Step = 0xAAu;
  St = GpuPowerDown(Dev, GPU_PWR_ACPI, AcpiResult, &Step);
  KCHECK(St == STATUS_UNSUCCESSFUL && Step == RK3588GPU_STEP_ACPI && Dev->AcpiOn == TRUE &&
         Dev->PowerPath == GPU_PWR_ACPI && AcpiResult[0] == 1u && g_Acpi.Calls == 1u,
         "PWOF mismatch: status 0x%08lx, step %lu, acpion %u, path %lu, result0 %llu, calls %lu", St, Step,
         Dev->AcpiOn, Dev->PowerPath, AcpiResult[0], g_Acpi.Calls);

  // CLKD 返回值不对：PWOF 已成功把 AcpiOn 清掉，Step ACPI，调用两次。
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS;
  g_Acpi.Reply[0].Kind = 0;
  g_Acpi.Reply[0].Value = 0u;
  g_Acpi.Reply[1].Status = STATUS_SUCCESS;
  g_Acpi.Reply[1].Kind = 0;
  g_Acpi.Reply[1].Value = 0u;
  Dev->PowerPath = GPU_PWR_ACPI;
  Dev->AcpiOn = TRUE;
  Step = 0xAAu;
  St = GpuPowerDown(Dev, GPU_PWR_ACPI, AcpiResult, &Step);
  KCHECK(St == STATUS_UNSUCCESSFUL && Step == RK3588GPU_STEP_ACPI && Dev->AcpiOn == FALSE &&
         AcpiResult[0] == 0u && AcpiResult[1] == 0u && g_Acpi.Calls == 2u,
         "CLKD mismatch: status 0x%08lx, step %lu, acpion %u, results %llu/%llu, calls %lu", St, Step,
         Dev->AcpiOn, AcpiResult[0], AcpiResult[1], g_Acpi.Calls);

  // PWOF 返回非 Integer：失败，AcpiResult[0] 保持不变。
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS;
  g_Acpi.Reply[0].Kind = 2;
  g_Acpi.Reply[0].Value = 0x41424344u;
  Dev->PowerPath = GPU_PWR_ACPI;
  Dev->AcpiOn = TRUE;
  AcpiResult[0] = 0xEEu;
  St = GpuPowerDown(Dev, GPU_PWR_ACPI, AcpiResult, &Step);
  KCHECK(St == STATUS_UNSUCCESSFUL && Step == RK3588GPU_STEP_ACPI && AcpiResult[0] == 0xEEu && g_Acpi.Calls == 1u,
         "PWOF non-integer: status 0x%08lx, step %lu, result0 0x%llx, calls %lu", St, Step, AcpiResult[0],
         g_Acpi.Calls);

  // ---- GpuOpPowerOn：状态 / 标志 / 缺失映射 / 手动路径 ----
  memset(&In, 0, sizeof(In));
  memset(&Out, 0xAA, sizeof(Out));
  Dev->HwState = RK3588GPU_HW_ON;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_INVALID_DEVICE_STATE && Out.Result.Step == RK3588GPU_STEP_STATE &&
         Out.AcpiResult[0] == RK3588GPU_ACPI_NOT_CALLED && Out.AcpiResult[1] == RK3588GPU_ACPI_NOT_CALLED &&
         Out.AcpiResult[2] == RK3588GPU_ACPI_NOT_CALLED && Out.AcpiResult[3] == RK3588GPU_ACPI_NOT_CALLED,
         "power on from ON: status 0x%08lx, step %u, acpi0 %llu", Out.Result.Status, Out.Result.Step,
         Out.AcpiResult[0]);

  Dev->HwState = RK3588GPU_HW_OFF;
  In.Flags = 0x100u;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_INVALID_PARAMETER && Out.Result.Step == RK3588GPU_STEP_STATE,
         "unknown POWER_ON flag: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);
  In.Flags = RK3588GPU_F_SKIP_ACPI | RK3588GPU_F_USE_ACPI;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_INVALID_PARAMETER && Out.Result.Step == RK3588GPU_STEP_STATE &&
         Out.AcpiResult[0] == RK3588GPU_ACPI_NOT_CALLED,
         "both SKIP_ACPI and USE_ACPI: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);

  In.Flags = 0;
  Dev->Pmu = NULL;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_DEVICE_NOT_READY && Out.Result.Step == RK3588GPU_STEP_PRECHECK &&
         Out.AcpiResult[0] == RK3588GPU_ACPI_NOT_CALLED,
         "Pmu missing: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);
  Dev->Pmu = (volatile ULONG *)PmuVa;
  Dev->Cru = NULL;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_DEVICE_NOT_READY && Out.Result.Step == RK3588GPU_STEP_PRECHECK,
         "Cru missing: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);
  Dev->Cru = (volatile ULONG *)CruVa;
  Dev->Regs = NULL;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_DEVICE_NOT_READY && Out.Result.Step == RK3588GPU_STEP_PRECHECK,
         "Regs missing: status 0x%08lx, step %u", Out.Result.Status, Out.Result.Step);
  Dev->Regs = GpuVa;

  // 手动路径：precheck 失败（PMU 290 bit1=0）-> 回退，PowerPath 回到 NONE。
  PowerStateSet(FALSE, TRUE);
  PowerGpuSet(0u, FALSE);
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  In.Flags = RK3588GPU_F_SKIP_ACPI;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->PowerPath = GPU_PWR_NONE;
  Out.PmuRepairBefore = 0xAAu;
  Out.PmuIdleBefore = 0xBBu;
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_DEVICE_NOT_READY && Out.Result.Step == RK3588GPU_STEP_PRECHECK &&
         Dev->HwState == RK3588GPU_HW_OFF && Dev->PowerPath == GPU_PWR_NONE && g_Acpi.Calls == 0u &&
         Out.PmuRepairBefore == 0u && Out.PmuRepairAfter == 0u && Out.PmuIdleBefore == 0u &&
         Out.PmuIdleAfter == 0u,
         "manual precheck fail: status 0x%08lx, step %u, hwstate %lu, path %lu, acpi calls %lu, pmu %lx/%lx",
         Out.Result.Status, Out.Result.Step, Dev->HwState, Dev->PowerPath, g_Acpi.Calls, Out.PmuRepairBefore,
         Out.PmuRepairAfter);

  // 手动路径 + F_FORCE + precheck 失败：仍读寄存器；GPU_ID 0 视为无设备 -> HARDWARE_ERROR/FIRST_READ。
  PowerGpuSet(0u, FALSE);
  In.Flags = RK3588GPU_F_SKIP_ACPI | RK3588GPU_F_FORCE;
  Dev->PowerPath = GPU_PWR_NONE;
  Mark = KmdLogMark();
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_DEVICE_HARDWARE_ERROR && Out.Result.Step == RK3588GPU_STEP_FIRST_READ &&
         Out.GpuId == 0u && Dev->HwState == RK3588GPU_HW_OFF && Dev->PowerPath == GPU_PWR_NONE &&
         Dev->HwOn == FALSE && KmdLogCount(Mark, "F_FORCE given: reading GPU registers anyway") == 1 &&
         KmdLogCount(Mark, "GPU_ID 00000000 implausible") == 1,
         "manual F_FORCE GPU_ID 0: status 0x%08lx, step %u, gpu id %08x, hwstate %lu, hwon %u",
         Out.Result.Status, Out.Result.Step, Out.GpuId, Dev->HwState, Dev->HwOn);

  // 手动路径 + F_FORCE + GPU_ID 非 0 但特性不匹配：F_FORCE 容忍，最终成功。
  PowerStateSet(FALSE, TRUE);
  PowerGpuSet(0x12345678u, FALSE);
  In.Flags = RK3588GPU_F_SKIP_ACPI | RK3588GPU_F_FORCE;
  Dev->PowerPath = GPU_PWR_NONE;
  Dev->HwState = RK3588GPU_HW_OFF;
  memset(&Out, 0, sizeof(Out));
  Mark = KmdLogMark();
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_SUCCESS && Out.Result.Step == RK3588GPU_STEP_DONE &&
         Out.GpuId == 0x12345678u && Out.GpuStatus == 0x55u && Out.L2Features == 0x11111111u &&
         Out.MmuFeatures == 0x1234u && Out.AsPresent == 0x33u && Out.CsfId == 0x5678u &&
         Out.ShaderPresent == GPU_EXPECT_SHADER_PRESENT && Dev->HwState == RK3588GPU_HW_ON &&
         Dev->PowerPath == GPU_PWR_MANUAL && Dev->GpuId == 0x12345678u &&
         Dev->ShaderPresent == GPU_EXPECT_SHADER_PRESENT && Dev->McuStatus == 0x77u &&
         kshim_mmio_peek32(TEST_GPU_PHYS + GPU_INT_BASE + INT_CLEAR) == 0xFFFFFFFFu &&
         kshim_mmio_peek32(TEST_GPU_PHYS + MMU_INT_BASE + INT_CLEAR) == 0xFFFFFFFFu &&
         kshim_mmio_peek32(TEST_GPU_PHYS + JOB_INT_BASE + INT_CLEAR) == 0xFFFFFFFFu &&
         KmdLogCount(Mark, "P5 mismatch") == 1,
         "manual F_FORCE mismatch accepted: status 0x%08lx, step %u, gpu id %08x, l2 %08x, mcu %lu, hwstate %lu, path %lu",
         Out.Result.Status, Out.Result.Step, Out.GpuId, Out.L2Features, Dev->McuStatus, Dev->HwState,
         Dev->PowerPath);

  // ---- 驱动侧成功：GpuPowerSeqOn + precheck + 期望 GPU_ID 匹配 ----
  PowerStateSet(FALSE, TRUE);
  PowerGpuSet(GPU_EXPECT_ID, TRUE);
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  In.Flags = 0;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->HwOn = FALSE;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_SUCCESS && Out.Result.Step == RK3588GPU_STEP_DONE &&
         Dev->HwState == RK3588GPU_HW_ON && Dev->PowerPath == GPU_PWR_DRIVER && g_Acpi.Calls == 0u &&
         Out.AcpiResult[0] == RK3588GPU_ACPI_NOT_CALLED && Out.GpuId == GPU_EXPECT_ID &&
         Out.ShaderPresent == GPU_EXPECT_SHADER_PRESENT &&
         (kshim_mmio_peek32(TEST_CRU_PHYS + CRU_GATE_CON66) & CRU_GATE66_GPU_BITS) == 0u &&
         (kshim_mmio_peek32(TEST_PMU_PHYS + PMU_BISR_STATUS4) & PMU_GPU_REPAIR_BIT) != 0u,
         "driver path success: status 0x%08lx, step %u, hwstate %lu, path %lu, acpi calls %lu, gpu id %08x, gate66 %08lx",
         Out.Result.Status, Out.Result.Step, Dev->HwState, Dev->PowerPath, g_Acpi.Calls, Out.GpuId,
         kshim_mmio_peek32(TEST_CRU_PHYS + CRU_GATE_CON66));

  // 驱动侧 P1 失败（CLKSEL_CON158 读回不符）：STATUS_DEVICE_NOT_READY / PRECHECK，HwState 保持 OFF。
  PowerStateSet(FALSE, TRUE);
  PowerGpuSet(GPU_EXPECT_ID, TRUE);
  g_CruFailP1 = TRUE;
  In.Flags = 0;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  g_CruFailP1 = FALSE;
  KCHECK(Out.Result.Status == STATUS_DEVICE_NOT_READY && Out.Result.Step == RK3588GPU_STEP_PRECHECK &&
         Dev->HwState == RK3588GPU_HW_OFF && Dev->PowerPath == GPU_PWR_NONE,
         "driver P1 failure: status 0x%08lx, step %u, hwstate %lu, path %lu", Out.Result.Status,
         Out.Result.Step, Dev->HwState, Dev->PowerPath);

  // 驱动侧 P2 失败（GATE_CON66 打不开）：GpuPowerSeqOn 返回 NOT_READY，按 precheck 失败处理。
  PowerStateSet(FALSE, TRUE);
  PowerGpuSet(GPU_EXPECT_ID, TRUE);
  g_CruFailP2 = TRUE;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  g_CruFailP2 = FALSE;
  KCHECK(Out.Result.Status == STATUS_DEVICE_NOT_READY && Out.Result.Step == RK3588GPU_STEP_PRECHECK &&
         Dev->HwState == RK3588GPU_HW_OFF && Dev->PowerPath == GPU_PWR_NONE,
         "driver P2 failure: status 0x%08lx, step %u, hwstate %lu, path %lu", Out.Result.Status,
         Out.Result.Step, Dev->HwState, Dev->PowerPath);

  // 驱动侧上电成功但 GPU_ID 不符：非 F_FORCE 失败并退回 GpuPowerDown(DRIVER)（关门、断电）。
  PowerStateSet(FALSE, TRUE);
  PowerGpuSet(0x12345678u, FALSE);
  In.Flags = 0;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->HwOn = FALSE;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_DEVICE_HARDWARE_ERROR && Out.Result.Step == RK3588GPU_STEP_FIRST_READ &&
         Dev->HwState == RK3588GPU_HW_OFF && Dev->PowerPath == GPU_PWR_NONE &&
         (kshim_mmio_peek32(TEST_CRU_PHYS + CRU_GATE_CON66) & CRU_GATE66_GPU_BITS) == CRU_GATE66_GPU_BITS &&
         (kshim_mmio_peek32(TEST_PMU_PHYS + PMU_BISR_STATUS4) & PMU_GPU_REPAIR_BIT) == 0u,
         "driver GPU_ID mismatch rollback: status 0x%08lx, step %u, hwstate %lu, path %lu, gate66 %08lx, pmu290 %08lx",
         Out.Result.Status, Out.Result.Step, Dev->HwState, Dev->PowerPath,
         kshim_mmio_peek32(TEST_CRU_PHYS + CRU_GATE_CON66),
         kshim_mmio_peek32(TEST_PMU_PHYS + PMU_BISR_STATUS4));

  // ---- ACPI 路径成功：CKDV(5)/CLKE/PWON 顺序与返回，最后 HwState ON、PowerPath ACPI、AcpiOn TRUE ----
  PowerStateSet(TRUE, FALSE);
  PowerGpuSet(GPU_EXPECT_ID, TRUE);
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS; g_Acpi.Reply[0].Kind = 0; g_Acpi.Reply[0].Value = 5u;
  g_Acpi.Reply[1].Status = STATUS_SUCCESS; g_Acpi.Reply[1].Kind = 0; g_Acpi.Reply[1].Value = 0u;
  g_Acpi.Reply[2].Status = STATUS_SUCCESS; g_Acpi.Reply[2].Kind = 0; g_Acpi.Reply[2].Value = 0u;
  In.Flags = RK3588GPU_F_USE_ACPI;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->AcpiOn = FALSE;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_SUCCESS && Out.Result.Step == RK3588GPU_STEP_DONE &&
         Dev->HwState == RK3588GPU_HW_ON && Dev->PowerPath == GPU_PWR_ACPI && Dev->AcpiOn == TRUE &&
         Out.AcpiResult[0] == 5u && Out.AcpiResult[1] == 0u && Out.AcpiResult[2] == 0u &&
         Out.AcpiResult[3] == RK3588GPU_ACPI_NOT_CALLED && g_Acpi.Calls == 3u &&
         memcmp(g_Acpi.Method[0], "CKDV", 4) == 0 && g_Acpi.ArgCount[0] == 1u &&
         g_Acpi.ArgValue[0][0] == 5u && memcmp(g_Acpi.Method[1], "CLKE", 4) == 0 &&
         g_Acpi.ArgCount[1] == 0u && memcmp(g_Acpi.Method[2], "PWON", 4) == 0 &&
         g_Acpi.ArgCount[2] == 0u,
         "ACPI path success: status 0x%08lx, step %u, hwstate %lu, path %lu, acpion %u, results %llu/%llu/%llu/%llu, calls %lu",
         Out.Result.Status, Out.Result.Step, Dev->HwState, Dev->PowerPath, Dev->AcpiOn, Out.AcpiResult[0],
         Out.AcpiResult[1], Out.AcpiResult[2], Out.AcpiResult[3], g_Acpi.Calls);

  // ACPI 路径 CKDV 返回错误值：失败，Step ACPI，无回退方法调用。
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS; g_Acpi.Reply[0].Kind = 0; g_Acpi.Reply[0].Value = 3u;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->AcpiOn = FALSE;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_UNSUCCESSFUL && Out.Result.Step == RK3588GPU_STEP_ACPI &&
         Out.AcpiResult[0] == 3u && Out.AcpiResult[1] == RK3588GPU_ACPI_NOT_CALLED &&
         Out.AcpiResult[2] == RK3588GPU_ACPI_NOT_CALLED && Out.AcpiResult[3] == RK3588GPU_ACPI_NOT_CALLED &&
         Dev->AcpiOn == FALSE && Dev->PowerPath == GPU_PWR_NONE && g_Acpi.Calls == 1u,
         "ACPI CKDV mismatch: status 0x%08lx, step %u, results %llu/%llu/%llu/%llu, calls %lu",
         Out.Result.Status, Out.Result.Step, Out.AcpiResult[0], Out.AcpiResult[1], Out.AcpiResult[2],
         Out.AcpiResult[3], g_Acpi.Calls);

  // ACPI 路径 CLKE 返回错误值：只回退 CLKD（CLKE 已调），不调 PWOF。
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS; g_Acpi.Reply[0].Kind = 0; g_Acpi.Reply[0].Value = 5u;
  g_Acpi.Reply[1].Status = STATUS_SUCCESS; g_Acpi.Reply[1].Kind = 0; g_Acpi.Reply[1].Value = 7u;
  g_Acpi.Reply[2].Status = STATUS_SUCCESS; g_Acpi.Reply[2].Kind = 0; g_Acpi.Reply[2].Value = CRU_GATE66_GPU_BITS;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->AcpiOn = FALSE;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_UNSUCCESSFUL && Out.Result.Step == RK3588GPU_STEP_ACPI &&
         Out.AcpiResult[0] == 5u && Out.AcpiResult[1] == 7u &&
         Out.AcpiResult[2] == RK3588GPU_ACPI_NOT_CALLED && g_Acpi.Calls == 3u &&
         memcmp(g_Acpi.Method[0], "CKDV", 4) == 0 && memcmp(g_Acpi.Method[1], "CLKE", 4) == 0 &&
         memcmp(g_Acpi.Method[2], "CLKD", 4) == 0,
         "ACPI CLKE mismatch rollback CLKD: status 0x%08lx, step %u, results %llu/%llu/%llu, calls %lu",
         Out.Result.Status, Out.Result.Step, Out.AcpiResult[0], Out.AcpiResult[1], Out.AcpiResult[2],
         g_Acpi.Calls);

  // ACPI 路径 PWON 返回错误值：回退先 PWOF（结果进 AcpiResult[3]）再 CLKD。
  memset(&g_Acpi, 0, sizeof(g_Acpi));
  g_Acpi.Reply[0].Status = STATUS_SUCCESS; g_Acpi.Reply[0].Kind = 0; g_Acpi.Reply[0].Value = 5u;
  g_Acpi.Reply[1].Status = STATUS_SUCCESS; g_Acpi.Reply[1].Kind = 0; g_Acpi.Reply[1].Value = 0u;
  g_Acpi.Reply[2].Status = STATUS_SUCCESS; g_Acpi.Reply[2].Kind = 0; g_Acpi.Reply[2].Value = 0x55u;
  g_Acpi.Reply[3].Status = STATUS_SUCCESS; g_Acpi.Reply[3].Kind = 0; g_Acpi.Reply[3].Value = 0u;
  g_Acpi.Reply[4].Status = STATUS_SUCCESS; g_Acpi.Reply[4].Kind = 0; g_Acpi.Reply[4].Value = CRU_GATE66_GPU_BITS;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->AcpiOn = FALSE;
  Dev->PowerPath = GPU_PWR_NONE;
  memset(&Out, 0, sizeof(Out));
  GpuOpPowerOn(Dev, &In, &Out);
  KCHECK(Out.Result.Status == STATUS_UNSUCCESSFUL && Out.Result.Step == RK3588GPU_STEP_ACPI &&
         Out.AcpiResult[0] == 5u && Out.AcpiResult[1] == 0u && Out.AcpiResult[2] == 0x55u &&
         Out.AcpiResult[3] == 0u && Dev->AcpiOn == FALSE && Dev->PowerPath == GPU_PWR_NONE &&
         g_Acpi.Calls == 5u && memcmp(g_Acpi.Method[3], "PWOF", 4) == 0 &&
         memcmp(g_Acpi.Method[4], "CLKD", 4) == 0,
         "ACPI PWON mismatch rollback PWOF+CLKD: status 0x%08lx, step %u, results %llu/%llu/%llu/%llu, calls %lu",
         Out.Result.Status, Out.Result.Step, Out.AcpiResult[0], Out.AcpiResult[1], Out.AcpiResult[2],
         Out.AcpiResult[3], g_Acpi.Calls);

  Dev->Iface.DxgkCbEvalAcpiMethod = NULL;
  Dev->Regs = NULL;                              // 虚拟窗口不是 MmMapIoSpaceEx 的交出物，拆除前摘掉指针
  Dev->Pmu = NULL;
  Dev->Cru = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 12. ureq.c：渲染类 Escape 的嵌套对象范围与拷贝规则（UreqRange / UreqAllZero / UreqGetObj / UreqSetObj）
// =====================================================================================================================
// 规则见 ureq.h：嵌套区从 DataStart 起、8 字节对齐、必须整个落在缓冲里（不做 64 位相加，免得用户给的偏移回绕）；
// 输入对象按 copy_struct_from_user（用户比内核大时多出的字节必须全 0，否则 E2BIG；比内核小时补 0）；输出对象按
// panthor_set_uobj（用户比最小尺寸小是 EINVAL；写 min(用户, 内核) 字节，用户更大时其余清 0）。
// 断言只看返回码与缓冲字节：越界、对齐、回绕、零补、部分写、边界大小都逐字节核对。
#define TEST_UREQ_BYTES  0x100u
#define TEST_UREQ_ARGS   0x40u

static VOID TestUreqObjects(VOID)
{
  UCHAR   Buf[TEST_UREQ_BYTES];
  UCHAR   Obj[32];
  UCHAR   Src[32];
  UREQ    R;
  VOID   *Out;
  int32_t St;
  ULONG   i;

  KmdCaseBegin("ureq: nested object ranges and copy rules");
  memset(Buf, 0, sizeof(Buf));
  memset(Obj, 0xAA, sizeof(Obj));
  memset(Src, 0, sizeof(Src));
  UreqInit(&R, Buf, TEST_UREQ_BYTES, TEST_UREQ_ARGS);
  KCHECK(R.Size == TEST_UREQ_BYTES && R.Buf == Buf && (R.DataStart & 7u) == 0u && R.DataStart > TEST_UREQ_ARGS &&
         R.DataStart < TEST_UREQ_BYTES,
         "UreqInit: size 0x%lx, DataStart 0x%lx (want 0x%x, an 8-aligned offset inside (0x%x, 0x%x))",
         R.Size, R.DataStart, TEST_UREQ_BYTES, TEST_UREQ_ARGS, TEST_UREQ_BYTES);

  // ---- UreqRange：正常、对齐、下界、上界、空区间、回绕 ----
  Out = NULL;
  St = UreqRange(&R, R.DataStart, (uint64_t)TEST_UREQ_BYTES - R.DataStart, &Out);
  KCHECK(St == 0 && Out == (void *)(Buf + R.DataStart),
         "range [DataStart, size): status 0x%lx, ptr %p (want 0, Buf+0x%lx)", (ULONG)St, Out, R.DataStart);

  Out = (VOID *)Buf;                              // 失败时函数先置 NULL，这里塞一个非 0 哨兵核对它被清掉
  St = UreqRange(&R, (uint64_t)R.DataStart + 4u, 8u, &Out);
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Out == NULL,
         "range at an offset that is not 8-byte aligned: status 0x%lx, ptr %p (want 0x%lx, NULL)",
         (ULONG)St, Out, (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  Out = (VOID *)Buf;
  St = UreqRange(&R, (uint64_t)R.DataStart - 8u, 8u, &Out);
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Out == NULL,
         "range below DataStart: status 0x%lx, ptr %p (want 0x%lx, NULL)", (ULONG)St, Out,
         (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  Out = (VOID *)Buf;
  St = UreqRange(&R, (uint64_t)R.DataStart, (uint64_t)TEST_UREQ_BYTES - R.DataStart + 8u, &Out);
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Out == NULL,
         "range runs past the end by 8 bytes: status 0x%lx, ptr %p (want 0x%lx, NULL)", (ULONG)St, Out,
         (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  Out = (VOID *)Buf;
  St = UreqRange(&R, (uint64_t)TEST_UREQ_BYTES, 0u, &Out);
  KCHECK(St == 0 && Out == (void *)(Buf + TEST_UREQ_BYTES),
         "empty range at the very end: status 0x%lx, ptr %p (want 0, Buf+0x%x)", (ULONG)St, Out, TEST_UREQ_BYTES);

  Out = (VOID *)Buf;
  St = UreqRange(&R, 0xFFFFFFFFFFFFFFF8ull, 16u, &Out);   // 若先加 Bytes 会回绕成 8，这里必须按"超出长度"拒绝
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Out == NULL,
         "offset 0xfffffffffffffff8 + 16 bytes: status 0x%lx, ptr %p (want 0x%lx, NULL: no 64-bit wrap)",
         (ULONG)St, Out, (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  // ---- UreqGetObj：正常、补 0、多出部分全 0、多出部分非 0、零尺寸对象、越界 ----
  for (i = 0; i < 16u; i++) {
    Buf[R.DataStart + i] = (UCHAR)(0x11u + i);
  }
  St = UreqGetObj(&R, R.DataStart, 16u, Obj, 16u);
  KCHECK(St == 0 && memcmp(Obj, Buf + R.DataStart, 16u) == 0,
         "get 16 of 16 bytes: status 0x%lx, first byte 0x%x (want 0, 0x11)", (ULONG)St, Obj[0]);

  memset(Obj, 0xAA, sizeof(Obj));
  St = UreqGetObj(&R, R.DataStart, 8u, Obj, 16u);
  KCHECK(St == 0 && memcmp(Obj, Buf + R.DataStart, 8u) == 0 && Obj[8] == 0u && Obj[15] == 0u,
         "get 8 into a 16-byte object: status 0x%lx, byte 8 0x%x, byte 15 0x%x (want 0 and zeros: the rest is cleared)",
         (ULONG)St, Obj[8], Obj[15]);

  memset(Obj, 0xAA, sizeof(Obj));
  Buf[R.DataStart + 16u] = 0u;                    // 多出的 8 字节必须全 0
  Buf[R.DataStart + 20u] = 0u;
  St = UreqGetObj(&R, R.DataStart, 24u, Obj, 16u);
  KCHECK(St == 0 && memcmp(Obj, Buf + R.DataStart, 16u) == 0 && Obj[8] == (UCHAR)(0x19),
         "get 24 into 16 bytes with a zero tail: status 0x%lx, byte 8 0x%x (want 0, 0x19)", (ULONG)St, Obj[8]);

  memset(Obj, 0xAA, sizeof(Obj));
  Buf[R.DataStart + 20u] = 0x7Fu;                 // 多出的字节里有一个非 0
  St = UreqGetObj(&R, R.DataStart, 24u, Obj, 16u);
  KCHECK(St == UREQ_ST(RKGPU_ST_E2BIG) && Obj[0] == 0xAA && Obj[15] == 0xAA,
         "get 24 into 16 bytes with a non-zero tail: status 0x%lx, first 0x%x, last 0x%x (want 0x%lx and the object untouched)",
         (ULONG)St, Obj[0], Obj[15], (ULONG)UREQ_ST(RKGPU_ST_E2BIG));
  Buf[R.DataStart + 20u] = 0u;

  memset(Obj, 0xAA, sizeof(Obj));
  for (i = 0; i < 8u; i++) {                      // 内核对象 0 字节：多出的 8 字节必须全 0
    Buf[R.DataStart + i] = 0u;
  }
  St = UreqGetObj(&R, R.DataStart, 8u, Obj, 0u);  // 全 0 才成功，且不写 Obj
  KCHECK(St == 0 && Obj[0] == 0xAA,
         "get 8 into a zero-byte object with a zero tail: status 0x%lx, first 0x%x (want 0 and 0xaa untouched)",
         (ULONG)St, Obj[0]);

  memset(Obj, 0xAA, sizeof(Obj));
  St = UreqGetObj(&R, (uint64_t)R.DataStart + 4u, 8u, Obj, 8u);
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Obj[0] == 0xAA,
         "get at an unaligned offset: status 0x%lx, first 0x%x (want 0x%lx and the object untouched)", (ULONG)St, Obj[0],
         (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  memset(Obj, 0xAA, sizeof(Obj));
  St = UreqGetObj(&R, (uint64_t)TEST_UREQ_BYTES - 16u, 16u, Obj, 16u);   // 正好到末尾
  KCHECK(St == 0 && Obj[0] == 0u && Obj[15] == 0u,
         "get 16 bytes ending exactly at the buffer end: status 0x%lx, first 0x%x, last 0x%x (want 0 and the buffer's zeros)",
         (ULONG)St, Obj[0], Obj[15]);

  // ---- UreqSetObj：最小尺寸、部分写、零补、边界、越界 ----
  for (i = 0; i < sizeof(Src); i++) {
    Src[i] = (UCHAR)(0x41u + i);
  }
  memset(Buf, 0x5A, sizeof(Buf));                 // 目标区的原值：没写的字节必须保持 0x5A
  St = UreqSetObj(&R, R.DataStart, 8u, 8u, Src, 8u);
  KCHECK(St == 0 && memcmp(Buf + R.DataStart, Src, 8u) == 0 && Buf[R.DataStart + 8u] == 0x5Au,
         "set 8 into 8 bytes: status 0x%lx, byte 8 0x%x (want 0 and 0x5a: nothing beyond the user size is touched)",
         (ULONG)St, Buf[R.DataStart + 8u]);

  memset(Buf, 0x5A, sizeof(Buf));
  St = UreqSetObj(&R, R.DataStart, 8u, 8u, Src, 16u);   // 用户 8、内核 16：只写用户那 8 字节
  KCHECK(St == 0 && memcmp(Buf + R.DataStart, Src, 8u) == 0 && Buf[R.DataStart + 8u] == 0x5Au &&
         Buf[R.DataStart + 15u] == 0x5Au,
         "set 8 of a 16-byte kernel object: status 0x%lx, byte 8 0x%x, byte 15 0x%x (want 0 and 0x5a x2: no bytes beyond the user size)",
         (ULONG)St, Buf[R.DataStart + 8u], Buf[R.DataStart + 15u]);

  memset(Buf, 0x5A, sizeof(Buf));
  St = UreqSetObj(&R, R.DataStart, 16u, 8u, Src, 8u);   // 用户 16、内核 8：多出的 8 字节清 0
  KCHECK(St == 0 && memcmp(Buf + R.DataStart, Src, 8u) == 0 && Buf[R.DataStart + 8u] == 0u &&
         Buf[R.DataStart + 15u] == 0u,
         "set 16 with an 8-byte kernel object: status 0x%lx, byte 8 0x%x, byte 15 0x%x (want 0 and zeros: the gap is cleared)",
         (ULONG)St, Buf[R.DataStart + 8u], Buf[R.DataStart + 15u]);

  memset(Buf, 0x5A, sizeof(Buf));
  St = UreqSetObj(&R, R.DataStart, 4u, 8u, Src, 8u);    // 用户尺寸小于最小尺寸
  KCHECK(St == UREQ_ST(RKGPU_ST_EINVAL) && Buf[R.DataStart] == 0x5Au,
         "set 4 with a minimum of 8: status 0x%lx, first 0x%x (want 0x%lx and the buffer untouched)", (ULONG)St,
         Buf[R.DataStart], (ULONG)UREQ_ST(RKGPU_ST_EINVAL));

  memset(Buf, 0x5A, sizeof(Buf));
  St = UreqSetObj(&R, (uint64_t)R.DataStart + 4u, 8u, 8u, Src, 8u);
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Buf[R.DataStart + 4u] == 0x5Au,
         "set at an unaligned offset: status 0x%lx, first 0x%x (want 0x%lx and the buffer untouched)", (ULONG)St,
         Buf[R.DataStart + 4u], (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  memset(Buf, 0x5A, sizeof(Buf));
  St = UreqSetObj(&R, (uint64_t)TEST_UREQ_BYTES - 8u, 8u, 8u, Src, 8u);   // 正好到最后 8 字节
  KCHECK(St == 0 && memcmp(Buf + TEST_UREQ_BYTES - 8u, Src, 8u) == 0,
         "set 8 bytes ending exactly at the buffer end: status 0x%lx, first 0x%x (want 0, 0x41)", (ULONG)St,
         Buf[TEST_UREQ_BYTES - 8u]);

  memset(Buf, 0x5A, sizeof(Buf));
  St = UreqSetObj(&R, (uint64_t)TEST_UREQ_BYTES - 4u, 8u, 8u, Src, 8u);
  KCHECK(St == UREQ_ST(RKGPU_ST_EFAULT) && Buf[TEST_UREQ_BYTES - 4u] == 0x5Au,
         "set 8 bytes four bytes before the end: status 0x%lx, first 0x%x (want 0x%lx and the buffer untouched)",
         (ULONG)St, Buf[TEST_UREQ_BYTES - 4u], (ULONG)UREQ_ST(RKGPU_ST_EFAULT));

  KmdCaseEnd();
}

// =====================================================================================================================
// 13. diagrep.c：DxgkDdiQueryDiagnosticTypesSupport / DxgkDdiControlDiagnosticReporting
// =====================================================================================================================
// 本驱动的支持表恒为 0（RkgDiagRepCaps 的三位都写 0），所以合法类别答"支持类型 0x0"、请求非 0 一律不是子集；
// 两个入口各自计调用次数（DiagRep.QueryCalls / ControlCalls），拒绝按三个原因（pointer / category / subset）各记
// 次数，且同一原因只有第一次置 RejectSeen（之后的调用只加计数）。
static VOID TestDiagReportingDdi(VOID)
{
  PGPU_DEVICE Dev;
  DXGKARG_QUERYDIAGNOSTICTYPESSUPPORT Q;
  DXGKARG_CONTROLDIAGNOSTICREPORTING  C;
  NTSTATUS  St;

  KmdCaseBegin("diagrep: query and control DDIs");
  Dev = KmdDevAdd();

  // 没有适配器上下文：没有对象可计数，直接回参数无效
  RtlZeroMemory(&Q, sizeof(Q));
  RtlZeroMemory(&C, sizeof(C));
  KCHECK(RkgDxgkQueryDiagnosticTypesSupport(NULL, &Q) == STATUS_INVALID_PARAMETER &&
         RkgDxgkControlDiagnosticReporting(NULL, &C) == STATUS_INVALID_PARAMETER &&
         Dev->DiagRep.QueryCalls == 0 && Dev->DiagRep.ControlCalls == 0,
         "null adapter: statuses 0x%08lx/0x%08lx, calls %ld/%ld (want 0x%08lx x2 and 0/0 calls)",
         (ULONG)RkgDxgkQueryDiagnosticTypesSupport(NULL, &Q), (ULONG)RkgDxgkControlDiagnosticReporting(NULL, &C),
         Dev->DiagRep.QueryCalls, Dev->DiagRep.ControlCalls, (ULONG)STATUS_INVALID_PARAMETER);

  // Query 的空参数指针：计一次 pointer 拒绝并置 seen；第二次只加计数
  St = RkgDxgkQueryDiagnosticTypesSupport(Dev, NULL);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DiagRep.QueryCalls == 1 &&
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_POINTER] == 1 &&
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_POINTER] == 1,
         "query with a null argument: status 0x%08lx, calls %ld, pointer rejects %ld, seen %ld (want 0x%08lx, 1, 1, 1)",
         (ULONG)St, Dev->DiagRep.QueryCalls, Dev->DiagRep.RejectCount[RKG_DIAGREP_R_POINTER],
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_POINTER], (ULONG)STATUS_INVALID_PARAMETER);
  St = RkgDxgkQueryDiagnosticTypesSupport(Dev, NULL);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DiagRep.QueryCalls == 2 &&
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_POINTER] == 2 &&
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_POINTER] == 1,
         "query rejected again: status 0x%08lx, calls %ld, pointer rejects %ld, seen %ld (want 0x%08lx, 2, 2, 1: only counted)",
         (ULONG)St, Dev->DiagRep.QueryCalls, Dev->DiagRep.RejectCount[RKG_DIAGREP_R_POINTER],
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_POINTER], (ULONG)STATUS_INVALID_PARAMETER);

  // 两个合法类别：成功，两组出参都被写成 0（覆盖调用方放进去的哨兵）
  Q.NoninvasiveTypes.Value = 0xDEADBEEFu;
  Q.InvasiveTypes.Value = 0xDEADBEEFu;
  Q.DiagnosticCategory.Value = RKG_DIAGREP_CAT_NOTIFICATIONS;
  St = RkgDxgkQueryDiagnosticTypesSupport(Dev, &Q);
  KCHECK(St == STATUS_SUCCESS && Q.NoninvasiveTypes.Value == 0u && Q.InvasiveTypes.Value == 0u &&
         Dev->DiagRep.QueryCalls == 3,
         "query notifications: status 0x%08lx, noninvasive 0x%x, invasive 0x%x, calls %ld (want 0, 0, 0, 3)",
         (ULONG)St, Q.NoninvasiveTypes.Value, Q.InvasiveTypes.Value, Dev->DiagRep.QueryCalls);

  Q.NoninvasiveTypes.Value = 0xDEADBEEFu;
  Q.InvasiveTypes.Value = 0xDEADBEEFu;
  Q.DiagnosticCategory.Value = RKG_DIAGREP_CAT_PROGRESSIONS;
  St = RkgDxgkQueryDiagnosticTypesSupport(Dev, &Q);
  KCHECK(St == STATUS_SUCCESS && Q.NoninvasiveTypes.Value == 0u && Q.InvasiveTypes.Value == 0u &&
         Dev->DiagRep.QueryCalls == 4,
         "query progressions: status 0x%08lx, noninvasive 0x%x, invasive 0x%x, calls %ld (want 0, 0, 0, 4)",
         (ULONG)St, Q.NoninvasiveTypes.Value, Q.InvasiveTypes.Value, Dev->DiagRep.QueryCalls);

  // 类别非法（0、两位都置、Reserved 位）：回参数无效，不写两组出参
  {
    static const UINT Bad[3] = { 0u, RKG_DIAGREP_CAT_NOTIFICATIONS | RKG_DIAGREP_CAT_PROGRESSIONS, 0x4u };
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Bad); i++) {
      Q.NoninvasiveTypes.Value = 0xDEADBEEFu;
      Q.InvasiveTypes.Value = 0xDEADBEEFu;
      Q.DiagnosticCategory.Value = Bad[i];
      St = RkgDxgkQueryDiagnosticTypesSupport(Dev, &Q);
      KCHECK(St == STATUS_INVALID_PARAMETER && Q.NoninvasiveTypes.Value == 0xDEADBEEFu &&
             Q.InvasiveTypes.Value == 0xDEADBEEFu &&
             Dev->DiagRep.RejectCount[RKG_DIAGREP_R_CATEGORY] == (LONG)(i + 1) &&
             Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_CATEGORY] == 1 &&
             Dev->DiagRep.QueryCalls == (LONG)(5 + i),
             "query category 0x%x: status 0x%08lx, noninvasive 0x%x, invasive 0x%x, category rejects %ld, calls %ld "
             "(want 0x%08lx, 0xdeadbeef x2, %lu, %lu)",
             Bad[i], (ULONG)St, Q.NoninvasiveTypes.Value, Q.InvasiveTypes.Value,
             Dev->DiagRep.RejectCount[RKG_DIAGREP_R_CATEGORY], Dev->DiagRep.QueryCalls,
             (ULONG)STATUS_INVALID_PARAMETER, (ULONG)(i + 1), (ULONG)(5 + i));
    }
  }

  // Control 的空参数指针：同一个 pointer 原因的计数接着 Query 的两次往下走
  St = RkgDxgkControlDiagnosticReporting(Dev, NULL);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DiagRep.ControlCalls == 1 &&
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_POINTER] == 3 &&
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_POINTER] == 1,
         "control with a null argument: status 0x%08lx, calls %ld, pointer rejects %ld, seen %ld (want 0x%08lx, 1, 3, 1)",
         (ULONG)St, Dev->DiagRep.ControlCalls, Dev->DiagRep.RejectCount[RKG_DIAGREP_R_POINTER],
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_POINTER], (ULONG)STATUS_INVALID_PARAMETER);

  // 请求集合为空：一定是子集，成功并记入 Enabled（集合以外的一律视为关，所以整份覆盖）
  Dev->DiagRep.Enabled[0] = 0x5A;
  C.DiagnosticCategory.Value = RKG_DIAGREP_CAT_NOTIFICATIONS;
  C.RequestedDiagnostics.Value = 0u;
  St = RkgDxgkControlDiagnosticReporting(Dev, &C);
  KCHECK(St == STATUS_SUCCESS && Dev->DiagRep.Enabled[0] == 0 && Dev->DiagRep.ControlCalls == 2,
         "control notifications requesting nothing: status 0x%08lx, enabled_notifications %ld, calls %ld "
         "(want 0, 0, 2: the recorded set covers the whole category)", (ULONG)St, Dev->DiagRep.Enabled[0],
         Dev->DiagRep.ControlCalls);

  // 请求非 0、支持集合为 0：不是子集（Reserved 位同样落这一条），Enabled 不写
  Dev->DiagRep.Enabled[0] = 9;
  C.DiagnosticCategory.Value = RKG_DIAGREP_CAT_NOTIFICATIONS;
  C.RequestedDiagnostics.Value = RKG_DIAGREP_NOTIF_PSR_SW;
  St = RkgDxgkControlDiagnosticReporting(Dev, &C);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DiagRep.Enabled[0] == 9 &&
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_SUBSET] == 1 && Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_SUBSET] == 1 &&
         Dev->DiagRep.ControlCalls == 3,
         "control notifications requesting PSR_SW: status 0x%08lx, enabled %ld, subset rejects %ld (%ld), calls %ld "
         "(want 0x%08lx, 9 unchanged, 1 (1), 3)", (ULONG)St, Dev->DiagRep.Enabled[0],
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_SUBSET], Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_SUBSET],
         Dev->DiagRep.ControlCalls, (ULONG)STATUS_INVALID_PARAMETER);
  C.RequestedDiagnostics.Value = 0x4u;            // Reserved 位同样不受支持
  St = RkgDxgkControlDiagnosticReporting(Dev, &C);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DiagRep.Enabled[0] == 9 &&
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_SUBSET] == 2 && Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_SUBSET] == 1,
         "control notifications requesting the reserved bit: status 0x%08lx, enabled %ld, subset rejects %ld (seen %ld) "
         "(want 0x%08lx, 9, 2, 1)", (ULONG)St, Dev->DiagRep.Enabled[0], Dev->DiagRep.RejectCount[RKG_DIAGREP_R_SUBSET],
         Dev->DiagRep.RejectSeen[RKG_DIAGREP_R_SUBSET], (ULONG)STATUS_INVALID_PARAMETER);

  // 类别非法：同一 category 原因接着 Query 的三次往下走，Enabled 不写
  Dev->DiagRep.Enabled[1] = 7;
  C.DiagnosticCategory.Value = RKG_DIAGREP_CAT_NOTIFICATIONS | RKG_DIAGREP_CAT_PROGRESSIONS;
  C.RequestedDiagnostics.Value = 0u;
  St = RkgDxgkControlDiagnosticReporting(Dev, &C);
  KCHECK(St == STATUS_INVALID_PARAMETER && Dev->DiagRep.Enabled[1] == 7 &&
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_CATEGORY] == 4 &&
         Dev->DiagRep.ControlCalls == 5,
         "control with two category bits: status 0x%08lx, enabled_progressions %ld, category rejects %ld, calls %ld "
         "(want 0x%08lx, 7 unchanged, 4, 5)", (ULONG)St, Dev->DiagRep.Enabled[1],
         Dev->DiagRep.RejectCount[RKG_DIAGREP_R_CATEGORY], Dev->DiagRep.ControlCalls, (ULONG)STATUS_INVALID_PARAMETER);

  // Progressions 请求 0：成功，记入第 2 个类别
  Dev->DiagRep.Enabled[1] = 7;
  C.DiagnosticCategory.Value = RKG_DIAGREP_CAT_PROGRESSIONS;
  C.RequestedDiagnostics.Value = 0u;
  St = RkgDxgkControlDiagnosticReporting(Dev, &C);
  KCHECK(St == STATUS_SUCCESS && Dev->DiagRep.Enabled[1] == 0 && Dev->DiagRep.ControlCalls == 6,
         "control progressions requesting nothing: status 0x%08lx, enabled_progressions %ld, calls %ld (want 0, 0, 6)",
         (ULONG)St, Dev->DiagRep.Enabled[1], Dev->DiagRep.ControlCalls);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 14. ddi.c：开关读数（RkgHwfqReadSwitch/LoadValue）、计数行（RkgDiagLogCounters）、令牌判定
//     （RkgCallerIsElevatedAdmin）、销毁上下文（RkgDxgkDestroyContext）、半虚拟化提交计数（RkgPvNoteSubmit）
// =====================================================================================================================
static VOID TestDiagDdiSurvivors(VOID)
{
  PGPU_DEVICE   Dev;
  PRKG_DEVICE   RtDev;
  DXGKARG_CREATEDEVICE       Cd;
  DXGKARG_CREATECONTEXT      Cc;
  DXGKARG_SUBMITCOMMANDVIRTUAL Submit;
  UNICODE_STRING Unused;
  NTSTATUS  St;
  ULONG     Mark;
  BOOLEAN   SwPresent;
  ULONG     SwValue;
  LONG      DdiBefore;
  LONG      QaiBefore;
  ULONG     PlainLines;
  ULONG     WrapLines;
  ULONG     i;

  KmdCaseBegin("diag: ddi switches, counter line, token check and context destroy");

  // ---- HardwareFlipQueue 开关：参数键决定 Present/Value，非 0/1 归一成 0 ----
  RtlZeroMemory(&Unused, sizeof(Unused));         // 读入口不用这个参数（GpuLogInit 已记下驱动对象）
  KmdRegEnable(TRUE);
  RkgHwfqReadSwitch(&Unused);                     // 没有这个值：未设置、0
  RkgHwfqLoadValue(&SwPresent, &SwValue);
  KCHECK(SwPresent == FALSE && SwValue == 0u,
         "HwFlipQueue absent: present %d, value %lu (want FALSE, 0)", (int)SwPresent, SwValue);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwFlipQueue", 1);
  RkgHwfqReadSwitch(&Unused);
  RkgHwfqLoadValue(&SwPresent, &SwValue);
  KCHECK(SwPresent == TRUE && SwValue == 1u,
         "HwFlipQueue = 1: present %d, value %lu (want TRUE, 1)", (int)SwPresent, SwValue);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwFlipQueue", 0);
  RkgHwfqReadSwitch(&Unused);
  RkgHwfqLoadValue(&SwPresent, &SwValue);
  KCHECK(SwPresent == TRUE && SwValue == 0u,
         "HwFlipQueue = 0: present %d, value %lu (want TRUE, 0: the value exists, it is just off)", (int)SwPresent, SwValue);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"HwFlipQueue", 2);
  RkgHwfqReadSwitch(&Unused);
  RkgHwfqLoadValue(&SwPresent, &SwValue);
  KCHECK(SwPresent == TRUE && SwValue == 0u,
         "HwFlipQueue = 2: present %d, value %lu (want TRUE, 0: values other than 0/1 are treated as 0)",
         (int)SwPresent, SwValue);

  KmdRegEnable(FALSE);                            // 参数键打不开：每次读都先复位成"未设置、0"
  RkgHwfqReadSwitch(&Unused);
  RkgHwfqLoadValue(&SwPresent, &SwValue);
  KCHECK(SwPresent == FALSE && SwValue == 0u,
         "HwFlipQueue with the parameter key closed: present %d, value %lu (want FALSE, 0)", (int)SwPresent, SwValue);

  // ---- 令牌判定：kshim 的 PsReferencePrimaryToken 返回 NULL → 非管理员；建设备时同一条判定落进 IsAdmin ----
  KCHECK(RkgCallerIsElevatedAdmin() == FALSE,
         "no primary token from the host stub: elevated %d (want 0)", (int)RkgCallerIsElevatedAdmin());

  Dev = KmdDevAdd();

  // ---- 计数行：先经一次真查询留下非 0 计数；RkgDiagLogCounters 只读它们并按组打行 ----
  {
    DXGKARG_QUERYADAPTERINFO Qai;
    DXGK_GPUMMUCAPS         Caps;
    DXGK_QUERYGPUMMUCAPSIN  In;

    RtlZeroMemory(&Qai, sizeof(Qai));
    RtlZeroMemory(&In, sizeof(In));
    RtlZeroMemory(&Caps, sizeof(Caps));
    Qai.Type = DXGKQAITYPE_GPUMMUCAPS;
    Qai.pInputData = &In;
    Qai.InputDataSize = sizeof(In);
    Qai.pOutputData = &Caps;
    Qai.OutputDataSize = sizeof(Caps);
    St = RkgDxgkQueryAdapterInfo(Dev, &Qai);
    KCHECK(St == STATUS_SUCCESS && Dev->Diag.Qai[DXGKQAITYPE_GPUMMUCAPS] == 1,
           "one GPUMMUCAPS query before the counter line: status 0x%08lx, Qai[%d] %ld (want 0, 1)",
           (ULONG)St, (int)DXGKQAITYPE_GPUMMUCAPS, Dev->Diag.Qai[DXGKQAITYPE_GPUMMUCAPS]);
  }
  DdiBefore = Dev->Diag.Ddi[RKG_DDI_QUERYADAPTERINFO];
  QaiBefore = Dev->Diag.Qai[DXGKQAITYPE_GPUMMUCAPS];
  // 计数函数返回 VOID、只写 'I' 行，本调用前后 KmdLogMark 的增量（行数）是它唯一可观察的口径，所以这里按条目组
  // 精确算行数，不用"下限"或"总数"：
  //   1  ddi counts          —— 有非零项时这一行带内容（AddDevice、QueryAdapterInfo 两项），但这一行总打 → 1 行
  //   2  qai counts          —— Qai[13]=1 一项 17 字节，见下面的折行构造
  //   3  qai unknown types   —— 无条件 1 行（没有未知类型时是 " (none)"）
  //   4  paging op counts    —— 无条件 1 行（" (none)"）
  //   5  paging counts       —— 无条件 1 行（" (none)"）
  //   6  alloc counts        —— 无条件 1 行（11 项）
  //   7  sched counts        —— RkgWStatLog 的新路径汇总第 1 行
  //   8  sched mid           —— 第 2 行
  //   9  sched offslot       —— 第 3 行（引擎在，三行都打）
  // 其余组（diag report、display diagnostics、disp present/flip/blt、present blt reg）本用例的计数全是 0，不出行。
  // 合计 9 行。
  Mark = KmdLogMark();
  RkgDiagLogCounters(Dev, "test counters");
  PlainLines = KmdLogMark() - Mark;
  KCHECK(PlainLines == 9u,
         "RkgDiagLogCounters with one Qai slot: %lu line(s) (want exactly 9: ddi, qai, qai unknown, paging op, paging, "
         "alloc, sched counts, sched mid, sched offslot)", PlainLines);
  // qai 组折行单独构造：RKG_DIAG_LINE.Buf 是 384 字节，RkgDiagLineAdd 在 Len+N >= 384 时先调 RkgDiagLineFlush。
  // 项长 = 名字长 + 7（count 1 位、下标 2 位）；Qai[13] 的 GPUMMUCAPS(13)=1 是 17 字节，Qai[40..48] 九项 213 字节
  // （34/22/28/24/20/20/16/20/29），Qai[49..63] 十五项 "?(i)=1" 各 8 字节共 120，整组 350 字节、只占 1 行。
  // 把最后四项（Qai[60..63]）的计数改成 10 位（1234567890）各 17 字节，整组 386 字节：前 24 项 369 字节留在
  // 第 1 行，加第 25 项时 369+17 >= 384 先打出去，第 2 行只有这一个条目 → qai 组恰好 2 行。
  // 386 比 384 只多 2 字节：删掉这一组里任何一条 RkgDiagLineAdd（最短的一项也有 8 字节）都会退回 1 行，
  // 下面的精确行数断言因此对 qai 组的每一条 Add 都敏感。行数不按日志文本断言：这个函数只写 'I' 行，
  // 行数是它唯一可观察的口径；单个计数的数值由各自计数来源的用例核对。
  for (i = 40u; i < RKG_DIAG_QAI_SLOTS; i++) {
    Dev->Diag.Qai[i] = 1;
  }
  for (i = RKG_DIAG_QAI_SLOTS - 4u; i < RKG_DIAG_QAI_SLOTS; i++) {
    Dev->Diag.Qai[i] = 1234567890L;
  }
  Mark = KmdLogMark();
  RkgDiagLogCounters(Dev, "test counters");
  WrapLines = KmdLogMark() - Mark;
  KCHECK(WrapLines == 10u && WrapLines == PlainLines + 1u,
         "RkgDiagLogCounters with 25 Qai slots: %lu line(s) against %lu without the extra bytes (want exactly 10: the "
         "qai group wraps into exactly 2 lines and every other group keeps its single line)",
         WrapLines, PlainLines);
  KCHECK(DdiBefore == Dev->Diag.Ddi[RKG_DDI_QUERYADAPTERINFO] && QaiBefore == Dev->Diag.Qai[DXGKQAITYPE_GPUMMUCAPS] &&
         Dev->Diag.AllocCreated == 0 && Dev->Diag.Pg[RKG_PGC_IMMEDIATE] == 0,
         "the counter line is read-only: QueryAdapterInfo %ld -> %ld, Qai[13] %ld -> %ld, alloc created %ld "
         "(want the same values back and 0)", DdiBefore, Dev->Diag.Ddi[RKG_DDI_QUERYADAPTERINFO], QaiBefore,
         Dev->Diag.Qai[DXGKQAITYPE_GPUMMUCAPS], Dev->Diag.AllocCreated);
  Mark = KmdLogMark();
  RkgDiagLogCounters(NULL, "test counters");       // 没有适配器：直接返回，一行不写
  KCHECK(KmdLogMark() == Mark, "RkgDiagLogCounters(NULL): %lu line(s) (want 0)", KmdLogMark() - Mark);
  for (i = 40u; i < RKG_DIAG_QAI_SLOTS; i++) {
    Dev->Diag.Qai[i] = 0;
  }

  // ---- 建设备（管理员位按令牌判定：宿主桩没有主令牌 → 0）与空上下文（GDI、无私有数据），再经 DDI 销毁 ----
  RtlZeroMemory(&Cd, sizeof(Cd));
  St = RkgDxgkCreateDevice(Dev, &Cd);
  RtDev = (PRKG_DEVICE)(void *)Cd.hDevice;
  KCHECK(NT_SUCCESS(St) && RtDev != NULL && RtDev->Dev == Dev && RtDev->IsAdmin == FALSE &&
         RtDev->Contexts == 0 && Dev->Diag.Ddi[RKG_DDI_CREATEDEVICE] == 1,
         "create device: status 0x%08lx, handle %p, adapter %p, admin %d, contexts %ld, count %ld "
         "(want 0, the handle, this adapter, 0, 0, 1)", (ULONG)St, Cd.hDevice,
         (RtDev != NULL) ? RtDev->Dev : NULL, (RtDev != NULL) ? (int)RtDev->IsAdmin : -1,
         (RtDev != NULL) ? RtDev->Contexts : -1, Dev->Diag.Ddi[RKG_DDI_CREATEDEVICE]);
  if (RtDev == NULL) {
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }

  RtlZeroMemory(&Cc, sizeof(Cc));
  Cc.Flags.GdiContext = 1;                        // GDI 且没有私有数据 → 空上下文（不建组、不占槽）
  St = RkgDxgkCreateContext(Cd.hDevice, &Cc);
  KCHECK(St == STATUS_SUCCESS && Cc.hContext != NULL && RtDev->Contexts == 1 &&
         RkgEng(Dev)->WStat.NullCtxCreated == 1 && Cc.ContextInfo.DmaBufferSize == 64u * 1024u &&
         Cc.ContextInfo.AllocationListSize == DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT &&
         Cc.ContextInfo.PatchLocationListSize == 0 && Cc.ContextInfo.Caps.NoPatchingRequired == 1 &&
         Cc.ContextInfo.Caps.DriverManagesResidency == 0 && Cc.ContextInfo.PagingCompanionNodeId == 0,
         "create the GDI (null) context: status 0x%08lx, handle %p, device contexts %ld, null contexts created %ld, "
         "dma %u, alloc list %u, patch %u, caps %u (want 0, a handle, 1, 1, %u, %u, 0, 0x%x)",
         (ULONG)St, Cc.hContext, RtDev->Contexts, RkgEng(Dev)->WStat.NullCtxCreated, Cc.ContextInfo.DmaBufferSize,
         Cc.ContextInfo.AllocationListSize, Cc.ContextInfo.PatchLocationListSize, Cc.ContextInfo.Caps.Value,
         64u * 1024u, (ULONG)DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT, (ULONG)Cc.ContextInfo.Caps.Value);

  St = RkgDxgkDestroyContext(Cc.hContext);
  KCHECK(St == STATUS_SUCCESS && RtDev->Contexts == 0 && IsListEmpty(&RtDev->CtxList) &&
         RkgEng(Dev)->WStat.NullCtxDestroyed == 1 && Dev->Diag.Ddi[RKG_DDI_DESTROYCONTEXT] == 1,
         "destroy the context: status 0x%08lx, device contexts %ld, list empty %d, null contexts destroyed %ld, count %ld "
         "(want 0, 0, 1, 1, 1)", (ULONG)St, RtDev->Contexts, (int)IsListEmpty(&RtDev->CtxList),
         RkgEng(Dev)->WStat.NullCtxDestroyed, Dev->Diag.Ddi[RKG_DDI_DESTROYCONTEXT]);
  St = RkgDxgkDestroyContext(NULL);               // 空句柄：句柄表按 magic 校验，NULL 先被拒（不回读对象）
  KCHECK(St == STATUS_INVALID_PARAMETER,
         "destroy a null context handle: status 0x%08lx (want 0x%08lx)", (ULONG)St, (ULONG)STATUS_INVALID_PARAMETER);

  St = RkgDxgkDestroyDevice(Cd.hDevice);
  KCHECK(St == STATUS_SUCCESS && Dev->Diag.Ddi[RKG_DDI_DESTROYDEVICE] == 1 && IsListEmpty(&Dev->DevList),
         "destroy the device: status 0x%08lx, count %ld, adapter device list empty %d (want 0, 1, 1; the context was "
         "destroyed first so nothing had to be closed for it)", (ULONG)St, Dev->Diag.Ddi[RKG_DDI_DESTROYDEVICE],
         (int)IsListEmpty(&Dev->DevList));

  // ---- 半虚拟化提交：带 VirtualMachineData 的提交第一次记详情、之后只计数；不带这一位的提交不计 ----
  RtlZeroMemory(&Submit, sizeof(Submit));
  Submit.SubmissionFenceId = 7;
  Submit.hContext = NULL;
  Submit.Flags.Value = 0;
  St = RkgDxgkSubmitCommandVirtual(Dev, &Submit);
  KCHECK(St == STATUS_NOT_SUPPORTED && RkgEng(Dev)->Pv.SubmitCount == 0 && RkgEng(Dev)->Pv.SubmitSeen == 0,
         "submit without VirtualMachineData on an unknown context: status 0x%08lx, counted %ld, seen %ld "
         "(want 0x%08lx, 0, 0)", (ULONG)St, RkgEng(Dev)->Pv.SubmitCount, RkgEng(Dev)->Pv.SubmitSeen,
         (ULONG)STATUS_NOT_SUPPORTED);
  Submit.Flags.VirtualMachineData = 1;
  St = RkgDxgkSubmitCommandVirtual(Dev, &Submit);
  KCHECK(St == STATUS_NOT_SUPPORTED && RkgEng(Dev)->Pv.SubmitCount == 1 && RkgEng(Dev)->Pv.SubmitSeen == 1,
         "first VirtualMachineData submit: status 0x%08lx, counted %ld, seen %ld (want 0x%08lx, 1, 1)",
         (ULONG)St, RkgEng(Dev)->Pv.SubmitCount, RkgEng(Dev)->Pv.SubmitSeen, (ULONG)STATUS_NOT_SUPPORTED);
  Submit.SubmissionFenceId = 8;
  St = RkgDxgkSubmitCommandVirtual(Dev, &Submit);
  KCHECK(St == STATUS_NOT_SUPPORTED && RkgEng(Dev)->Pv.SubmitCount == 2 && RkgEng(Dev)->Pv.SubmitSeen == 1,
         "second VirtualMachineData submit: status 0x%08lx, counted %ld, seen %ld (want 0x%08lx, 2, 1: only counted)",
         (ULONG)St, RkgEng(Dev)->Pv.SubmitCount, RkgEng(Dev)->Pv.SubmitSeen, (ULONG)STATUS_NOT_SUPPORTED);

  // ---- 收尾：HwFlipQueue 是本用例摆进参数键的值（最后停在 2），留在内存注册表里会让后续用例开键读到 2。
  // kshim 没有删单值的接口，KmdRegClear 把两张键表回到"空、值不存在"——就是用例开始时 KmdCaseBegin 的状态，
  // 也是驱动看到的缺省。再读一次开关，把模块级的缓存也归回"未设置、0"。
  KmdRegClear();
  RkgHwfqReadSwitch(&Unused);
  RkgHwfqLoadValue(&SwPresent, &SwValue);
  KCHECK(SwPresent == FALSE && SwValue == 0u &&
         KmdRegHasValue(KMD_REG_PARAMETERS, L"HwFlipQueue") == FALSE,
         "HwFlipQueue after the case: present %d, value %lu, value exists %d (want FALSE, 0, FALSE: the value is gone "
         "and the switch is back to the default)", (int)SwPresent, SwValue,
         (int)KmdRegHasValue(KMD_REG_PARAMETERS, L"HwFlipQueue"));

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 15. etw.c：provider 注册的返回码（EtwRegister 失败时原样返回，驱动仍加载）
// =====================================================================================================================
static VOID TestEtwProvider(VOID)
{
  NTSTATUS St;
  ULONG    Mark;

  KmdCaseBegin("etw: provider registration status");
  St = RkgEtwInit();
  KCHECK(St == STATUS_NOT_SUPPORTED,
         "RkgEtwInit with the host EtwRegister stub (STATUS_NOT_SUPPORTED): status 0x%08lx (want 0x%08lx: the code is "
         "propagated, not swallowed)", (ULONG)St, (ULONG)STATUS_NOT_SUPPORTED);
  St = RkgEtwInit();
  KCHECK(St == STATUS_NOT_SUPPORTED,
         "RkgEtwInit called again: status 0x%08lx (want 0x%08lx)", (ULONG)St, (ULONG)STATUS_NOT_SUPPORTED);
  RkgEtwUninit();                                  // 没注册成功：mRkgEtwRegistered 为 0，注销不动作（没有可观察状态）
  RkgEtwUninit();
  // ControlEtwLogging 的两份状态（Enable/Level）在本文件里没有读者，事件也只能由 ETW 会话看到；能核对的是它仍按
  // "存状态 + 写一行 + 打一个事件"三步走完整份动作。这里只数行数（不核对文本）。
  Mark = KmdLogMark();
  RkgEtwControlLogging(TRUE, 0u, (UCHAR)RKG_ETW_LEVEL_INFORMATIONAL);
  KCHECK(KmdLogMark() > Mark,
         "RkgEtwControlLogging enable=1: %lu line(s) (want at least 1: the state is stored, the line and the event are "
         "written)", KmdLogMark() - Mark);
  Mark = KmdLogMark();
  RkgEtwControlLogging(FALSE, 0u, (UCHAR)RKG_ETW_LEVEL_ERROR);
  KCHECK(KmdLogMark() > Mark,
         "RkgEtwControlLogging enable=0: %lu line(s) (want at least 1)", KmdLogMark() - Mark);
  KmdCaseEnd();
}

// =====================================================================================================================
// 16. qai.c：QueryAdapterInfo 的各问答与类型名（经 RkgDxgkQueryAdapterInfo 真入口，断言输出结构体字段与拒绝码）
// =====================================================================================================================
#define TEST_QAI_PT_LEVELS   4u    // qai.c 文件私有的 RKG_QAI_PT_LEVELS：四级页表，叶表为第 0 级
#define TEST_QAI_PT_SEGMENT  0u    // qai.c 文件私有的 RKG_QAI_PT_SEGMENT_ID：页表由 VidMm 从段 0 分配

static NTSTATUS QaiQuery(PGPU_DEVICE Dev, ULONG Type, VOID *In, ULONG InSize, VOID *Out, ULONG OutSize)
{
  DXGKARG_QUERYADAPTERINFO A;

  RtlZeroMemory(&A, sizeof(A));
  A.Type = (DXGK_QUERYADAPTERINFOTYPE)Type;
  A.pInputData = In;
  A.InputDataSize = InSize;
  A.pOutputData = Out;
  A.OutputDataSize = OutSize;
  return RkgDxgkQueryAdapterInfo(Dev, &A);
}

static VOID TestQaiTypes(VOID)
{
  PGPU_DEVICE Dev;
  NTSTATUS    St;
  UCHAR       Priv[sizeof(RKG_QAI_PRIV_HDR) + RKG_QAI_VERSION_BYTES];
  RKG_QAI_PRIV_HDR    Hint;
  RKG_QAI_PRIV_HDR    H;
  RKG_QAI_VERSION_OUT V;

  KmdCaseBegin("qai: adapter info answers and refusals");
  Dev = KmdDevAdd();

  // ---- 类型号 → 名字（0..48 有名字，32 号头文件没有名字，>= 49 一律 "?"），以及空适配器 / 空参数 ----
  KCHECK(strcmp(RkgQaiTypeName(DXGKQAITYPE_UMDRIVERPRIVATE), "UMDRIVERPRIVATE") == 0 &&
         strcmp(RkgQaiTypeName(DXGKQAITYPE_GPUMMUCAPS), "GPUMMUCAPS") == 0 &&
         strcmp(RkgQaiTypeName(DXGKQAITYPE_WDDMDEVICECAPS), "WDDMDEVICECAPS") == 0 &&
         strcmp(RkgQaiTypeName(DXGKQAITYPE_GPUVERSION), "GPUVERSION") == 0 &&
         strcmp(RkgQaiTypeName(48u), "PAGINGPROCESSGPUVASIZE") == 0 &&
         strcmp(RkgQaiTypeName(32u), "?") == 0 && strcmp(RkgQaiTypeName(49u), "?") == 0 &&
         strcmp(RkgQaiTypeName(0xFFFFu), "?") == 0,
         "RkgQaiTypeName: 0 %s, 13 %s, 29 %s, 27 %s, 48 %s, 32 %s, 49 %s, 0xffff %s",
         RkgQaiTypeName(0u), RkgQaiTypeName(13u), RkgQaiTypeName(29u), RkgQaiTypeName(27u), RkgQaiTypeName(48u),
         RkgQaiTypeName(32u), RkgQaiTypeName(49u), RkgQaiTypeName(0xFFFFu));
  KCHECK(RkgDxgkQueryAdapterInfo(NULL, NULL) == STATUS_INVALID_PARAMETER &&
         RkgDxgkQueryAdapterInfo(Dev, NULL) == STATUS_INVALID_PARAMETER,
         "QueryAdapterInfo without an adapter / without arguments: 0x%08lx / 0x%08lx (want 0x%08lx x2)",
         (ULONG)RkgDxgkQueryAdapterInfo(NULL, NULL), (ULONG)RkgDxgkQueryAdapterInfo(Dev, NULL),
         (ULONG)STATUS_INVALID_PARAMETER);

  // ---- (13) GPUMMUCAPS：四级页表、48 位 VA、页表更新走 CPU 虚拟地址 ----
  {
    DXGK_QUERYGPUMMUCAPSIN In;
    DXGK_GPUMMUCAPS        Caps;

    RtlZeroMemory(&In, sizeof(In));
    RtlZeroMemory(&Caps, sizeof(Caps));
    St = QaiQuery(Dev, DXGKQAITYPE_GPUMMUCAPS, &In, sizeof(In), &Caps, sizeof(Caps));
    KCHECK(St == STATUS_SUCCESS && Caps.ReadOnlyMemorySupported == 1 && Caps.NoExecuteMemorySupported == 1 &&
           Caps.ZeroInPteSupported == 0 && Caps.ExplicitPageTableInvalidation == 0 &&
           Caps.CacheCoherentMemorySupported == 0 && Caps.PageTableUpdateRequireAddressSpaceIdle == 0 &&
           Caps.LargePageSupported == 0 && Caps.DualPteSupported == 0 && Caps.SysMem64KBPageSupported == 0 &&
           Caps.InvalidTlbEntriesNotCached == 0 && Caps.PageTableUpdateMode == DXGK_PAGETABLEUPDATE_CPU_VIRTUAL &&
           Caps.VirtualAddressBitCount == 48 && Caps.LeafPageTableSizeFor64KPagesInBytes == 0 &&
           Caps.PageTableLevelCount == TEST_QAI_PT_LEVELS,
           "GPUMMUCAPS: status 0x%08lx, ro %u nx %u zero_pte %u explicit_inv %u coherent %u idle %u large %u dual %u "
           "sys64k %u inv_cache %u mode %u va_bits %u leaf64k %u levels %u "
           "(want 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, %u, 48, 0, %u)",
           (ULONG)St, Caps.ReadOnlyMemorySupported, Caps.NoExecuteMemorySupported, Caps.ZeroInPteSupported,
           Caps.ExplicitPageTableInvalidation, Caps.CacheCoherentMemorySupported,
           Caps.PageTableUpdateRequireAddressSpaceIdle, Caps.LargePageSupported, Caps.DualPteSupported,
           Caps.SysMem64KBPageSupported, Caps.InvalidTlbEntriesNotCached, (ULONG)Caps.PageTableUpdateMode,
           Caps.VirtualAddressBitCount, Caps.LeafPageTableSizeFor64KPagesInBytes, Caps.PageTableLevelCount,
           (ULONG)DXGK_PAGETABLEUPDATE_CPU_VIRTUAL, TEST_QAI_PT_LEVELS);

    In.PhysicalAdapterIndex = 1;                   // 单物理适配器
    St = QaiQuery(Dev, DXGKQAITYPE_GPUMMUCAPS, &In, sizeof(In), &Caps, sizeof(Caps));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "GPUMMUCAPS for physical adapter 1: status 0x%08lx (want 0x%08lx)", (ULONG)St, (ULONG)STATUS_INVALID_PARAMETER);
    In.PhysicalAdapterIndex = 0;
    St = QaiQuery(Dev, DXGKQAITYPE_GPUMMUCAPS, NULL, 0u, &Caps, sizeof(Caps));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "GPUMMUCAPS without input data: status 0x%08lx (want 0x%08lx)", (ULONG)St, (ULONG)STATUS_INVALID_PARAMETER);
    St = QaiQuery(Dev, DXGKQAITYPE_GPUMMUCAPS, &In, sizeof(In), &Caps, sizeof(Caps) - 1u);
    KCHECK(St == STATUS_BUFFER_TOO_SMALL,
           "GPUMMUCAPS with a short output buffer: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_BUFFER_TOO_SMALL);
  }

  // ---- (14) PAGETABLELEVELDESC：每级 9 位、段 0、4 KiB 页 ----
  {
    DXGK_QUERYPAGETABLELEVELDESCIN In;
    DXGK_PAGE_TABLE_LEVEL_DESC      L;

    RtlZeroMemory(&In, sizeof(In));
    RtlZeroMemory(&L, sizeof(L));
    St = QaiQuery(Dev, DXGKQAITYPE_PAGETABLELEVELDESC, &In, sizeof(In), &L, sizeof(L));
    KCHECK(St == STATUS_SUCCESS && L.PageTableIndexBitCount == 9 &&
           L.PageTableSegmentId == TEST_QAI_PT_SEGMENT && L.PagingProcessPageTableSegmentId == TEST_QAI_PT_SEGMENT &&
           L.PageTableSizeInBytes == 4096 && L.PageTableAlignmentInBytes == 4096,
           "PAGETABLELEVELDESC level 0: status 0x%08lx, index bits %u, segment %u/%u, size %u, align %u "
           "(want 0, 9, %u, %u, 4096, 4096)", (ULONG)St, L.PageTableIndexBitCount, L.PageTableSegmentId,
           L.PagingProcessPageTableSegmentId, L.PageTableSizeInBytes, L.PageTableAlignmentInBytes,
           TEST_QAI_PT_SEGMENT, TEST_QAI_PT_SEGMENT);
    In.LevelIndex = (WORD)TEST_QAI_PT_LEVELS;      // 第 0 级是叶表，只有 0..3
    St = QaiQuery(Dev, DXGKQAITYPE_PAGETABLELEVELDESC, &In, sizeof(In), &L, sizeof(L));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "PAGETABLELEVELDESC level %u: status 0x%08lx (want 0x%08lx)", TEST_QAI_PT_LEVELS, (ULONG)St,
           (ULONG)STATUS_INVALID_PARAMETER);
    In.LevelIndex = 0u;
    In.PhysicalAdapterIndex = 1u;
    St = QaiQuery(Dev, DXGKQAITYPE_PAGETABLELEVELDESC, &In, sizeof(In), &L, sizeof(L));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "PAGETABLELEVELDESC for physical adapter 1: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_INVALID_PARAMETER);
  }

  // ---- (29) WDDMDEVICECAPS：只报 WDDMVersion（与编译级别同值） ----
  {
    DXGK_WDDMDEVICECAPSIN In;
    DXGK_WDDMDEVICECAPS   C;

    RtlZeroMemory(&In, sizeof(In));
    RtlZeroMemory(&C, sizeof(C));
    St = QaiQuery(Dev, DXGKQAITYPE_WDDMDEVICECAPS, &In, sizeof(In), &C, sizeof(C));
    KCHECK(St == STATUS_SUCCESS && (ULONG)C.WDDMVersion == RkgDdiLevelInfo(RKG_DDI_LEVEL)->WddmVersion,
           "WDDMDEVICECAPS: status 0x%08lx, version 0x%lx (want 0, 0x%lx for DDI level %u)", (ULONG)St,
           (ULONG)C.WDDMVersion, (ULONG)RkgDdiLevelInfo(RKG_DDI_LEVEL)->WddmVersion, (ULONG)RKG_DDI_LEVEL);
    St = QaiQuery(Dev, DXGKQAITYPE_WDDMDEVICECAPS, NULL, 0u, &C, sizeof(C));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "WDDMDEVICECAPS without input data: status 0x%08lx (want 0x%08lx)", (ULONG)St, (ULONG)STATUS_INVALID_PARAMETER);
  }

  // ---- (27) GPUVERSION：两段常量名字符串 ----
  {
    DXGK_GPUVERSION Gv;
    UNICODE_STRING Bios;
    UNICODE_STRING Arch;
    UNICODE_STRING BiosWant;
    UNICODE_STRING ArchWant;

    RtlZeroMemory(&Gv, sizeof(Gv));
    St = QaiQuery(Dev, DXGKQAITYPE_GPUVERSION, NULL, 0u, &Gv, sizeof(Gv));
    RtlInitUnicodeString(&Bios, Gv.BiosVersion);
    RtlInitUnicodeString(&Arch, Gv.GpuArchitecture);
    RtlInitUnicodeString(&BiosWant, L"n/a");
    RtlInitUnicodeString(&ArchWant, L"RK3588 GPU (CSF)");
    KCHECK(St == STATUS_SUCCESS && RtlEqualUnicodeString(&Bios, &BiosWant, FALSE) &&
           RtlEqualUnicodeString(&Arch, &ArchWant, FALSE),
           "GPUVERSION: status 0x%08lx, bios %wZ, arch %wZ (want 0, %wZ, %wZ)", (ULONG)St, &Bios, &Arch, &BiosWant,
           &ArchWant);
    St = QaiQuery(Dev, DXGKQAITYPE_GPUVERSION, NULL, 0u, &Gv, sizeof(Gv) - 1u);
    KCHECK(St == STATUS_BUFFER_TOO_SMALL,
           "GPUVERSION with a short output buffer: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_BUFFER_TOO_SMALL);
  }

  // ---- (10) HISTORYBUFFERPRECISION：每个节点 64 位 ----
  {
    DXGK_QUERYHISTORYBUFFERPRECISIONIN In;
    DXGKARG_HISTORYBUFFERPRECISION     P;

    RtlZeroMemory(&In, sizeof(In));
    RtlZeroMemory(&P, sizeof(P));
    St = QaiQuery(Dev, DXGKQAITYPE_HISTORYBUFFERPRECISION, &In, sizeof(In), &P, sizeof(P));
    KCHECK(St == STATUS_SUCCESS && P.PrecisionBits == 64u,
           "HISTORYBUFFERPRECISION: status 0x%08lx, precision %lu (want 0, 64)", (ULONG)St, P.PrecisionBits);
    St = QaiQuery(Dev, DXGKQAITYPE_HISTORYBUFFERPRECISION, NULL, 0u, &P, sizeof(P));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "HISTORYBUFFERPRECISION without input data: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_INVALID_PARAMETER);
    St = QaiQuery(Dev, DXGKQAITYPE_HISTORYBUFFERPRECISION, &In, sizeof(In), &P, 0u);
    KCHECK(St == STATUS_BUFFER_TOO_SMALL,
           "HISTORYBUFFERPRECISION with an empty output buffer: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_BUFFER_TOO_SMALL);
  }

  // ---- (6) NUMPOWERCOMPONENTS / (7) POWERCOMPONENTINFO：节点表没建时报 0；建了按 Rtpm.Reported 报 ----
  {
    UINT      Out = 0xDEADBEEFu;
    UINT      Index;
    RKG_VID_RTPM_COMP Comp;
    DXGK_POWER_RUNTIME_COMPONENT Info;

    St = QaiQuery(Dev, DXGKQAITYPE_NUMPOWERCOMPONENTS, NULL, 0u, &Out, sizeof(Out));
    KCHECK(St == STATUS_SUCCESS && Out == 0u,
           "NUMPOWERCOMPONENTS before the node table exists: status 0x%08lx, count %u (want 0, 0)", (ULONG)St, Out);
    Dev->Vid->NodeCount = 1;                        // 节点表"已建"，但 Reported 仍为 0：与没有运行时电源时相同
    St = QaiQuery(Dev, DXGKQAITYPE_NUMPOWERCOMPONENTS, NULL, 0u, &Out, sizeof(Out));
    KCHECK(St == STATUS_SUCCESS && Out == 0u,
           "NUMPOWERCOMPONENTS with the node table and Reported 0: status 0x%08lx, count %u (want 0, 0)", (ULONG)St, Out);
    Dev->RtpmHub.Tab.Reported = 2u;
    St = QaiQuery(Dev, DXGKQAITYPE_NUMPOWERCOMPONENTS, NULL, 0u, &Out, sizeof(Out));
    KCHECK(St == STATUS_SUCCESS && Out == 2u,
           "NUMPOWERCOMPONENTS with the node table and Reported 2: status 0x%08lx, count %u (want 0, 2)", (ULONG)St, Out);

    RtlZeroMemory(&Comp, sizeof(Comp));
    Comp.Kind = RKG_RTPM_KIND_ENGINE;
    Comp.Node = RKG_VID_NODE_3D;
    Comp.Name = RKG_VID_RTPM_NAME_3D;
    Comp.StateCount = 1u;
    Comp.Flags = 0u;
    Dev->RtpmHub.Tab.Comp[0] = Comp;
    RtlZeroMemory(&Dev->RtpmHub.Tab.Comp[1], sizeof(Dev->RtpmHub.Tab.Comp[1]));

    Index = 0u;
    RtlZeroMemory(&Info, sizeof(Info));
    St = QaiQuery(Dev, DXGKQAITYPE_POWERCOMPONENTINFO, &Index, sizeof(Index), &Info, sizeof(Info));
    KCHECK(St == STATUS_SUCCESS && Info.StateCount == 1u &&
           Info.ComponentMapping.ComponentType == DXGK_POWER_COMPONENT_ENGINE &&
           Info.ComponentMapping.EngineDesc.NodeIndex == RKG_VID_NODE_3D && Info.Flags.Value == 0u &&
           Info.ProviderCount == 0u &&
           memcmp(&Info.ComponentGuid, RkgVidRtpmCompGuid(RKG_VID_RTPM_NAME_3D)->B, sizeof(Info.ComponentGuid)) == 0 &&
           Info.ComponentName[0] == 'G' && Info.ComponentName[1] == 'P' && Info.ComponentName[2] == 'U',
           "POWERCOMPONENTINFO index 0: status 0x%08lx, states %lu, type %u, node %u, flags 0x%lx, providers %lu, name %s "
           "(want 0, 1, %u, %u, 0, 0, \"%s\")", (ULONG)St, Info.StateCount, (ULONG)Info.ComponentMapping.ComponentType,
           Info.ComponentMapping.EngineDesc.NodeIndex, Info.Flags.Value, Info.ProviderCount, Info.ComponentName,
           (ULONG)DXGK_POWER_COMPONENT_ENGINE, RKG_VID_NODE_3D, RKG_VID_NODE_3D_NAME_STR);

    Index = 0u;
    St = QaiQuery(Dev, DXGKQAITYPE_POWERCOMPONENTINFO, &Index, 3u, &Info, sizeof(Info));   // 入参不足 4 字节
    KCHECK(St == STATUS_INVALID_PARAMETER && Dev->RtpmHub.PcRefused == 1 && Dev->RtpmHub.PcShown == 1,
           "POWERCOMPONENTINFO with 3 input bytes: status 0x%08lx, refused %ld, shown %ld (want 0x%08lx, 1, 1)",
           (ULONG)St, Dev->RtpmHub.PcRefused, Dev->RtpmHub.PcShown, (ULONG)STATUS_INVALID_PARAMETER);
    Index = 2u;                                    // 报告的组件数为 2：只有 0、1 存在
    St = QaiQuery(Dev, DXGKQAITYPE_POWERCOMPONENTINFO, &Index, sizeof(Index), &Info, sizeof(Info));
    KCHECK(St == STATUS_INVALID_PARAMETER && Dev->RtpmHub.PcRefused == 2 && Dev->RtpmHub.PcShown == 3,
           "POWERCOMPONENTINFO index 2 of 2: status 0x%08lx, refused %ld, shown %ld (want 0x%08lx, 2, 3)",
           (ULONG)St, Dev->RtpmHub.PcRefused, Dev->RtpmHub.PcShown, (ULONG)STATUS_INVALID_PARAMETER);
    Index = 0u;
    St = QaiQuery(Dev, DXGKQAITYPE_POWERCOMPONENTINFO, &Index, sizeof(Index), &Info, 0u);
    KCHECK(St == STATUS_BUFFER_TOO_SMALL,
           "POWERCOMPONENTINFO with an empty output buffer: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_BUFFER_TOO_SMALL);

    Dev->RtpmHub.Tab.Reported = 0u;
    Dev->Vid->NodeCount = 0;
  }

  // ---- (15) PHYSICALADAPTERCAPS：DeviceHandle 未设时设备未就绪；设了按节点数报 ----
  {
    DXGK_QUERYPHYSICALADAPTERCAPSIN In;
    DXGK_PHYSICALADAPTERCAPS         C;

    RtlZeroMemory(&In, sizeof(In));
    RtlZeroMemory(&C, sizeof(C));
    St = QaiQuery(Dev, DXGKQAITYPE_PHYSICALADAPTERCAPS, &In, sizeof(In), &C, sizeof(C));
    KCHECK(St == STATUS_DEVICE_NOT_READY,
           "PHYSICALADAPTERCAPS before StartDevice (no DeviceHandle): status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_DEVICE_NOT_READY);
    Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0x1234;   // 只被填进输出并用标志判定，不 Dereference
    St = QaiQuery(Dev, DXGKQAITYPE_PHYSICALADAPTERCAPS, &In, sizeof(In), &C, sizeof(C));
    KCHECK(St == STATUS_SUCCESS && C.NumExecutionNodes == (USHORT)RkgVidNodes(Dev) && C.PagingNodeIndex == 0 &&
           C.DxgkPhysicalAdapterHandle == Dev->DxgkDeviceHandle && C.VPRPagingNode == 0 &&
           C.Flags.GpuMmuSupported == 1 && C.Flags.IoMmuSupported == 0,
           "PHYSICALADAPTERCAPS with a DeviceHandle: status 0x%08lx, nodes %u (want %lu), paging node %u, handle %p, "
           "vpr %u, gpu_mmu %u, io_mmu %u (want 0, %u, 0, the handle, 0, 1, 0)", (ULONG)St, C.NumExecutionNodes,
           (ULONG)RkgVidNodes(Dev), C.PagingNodeIndex, C.DxgkPhysicalAdapterHandle, C.VPRPagingNode,
           C.Flags.GpuMmuSupported, C.Flags.IoMmuSupported, C.NumExecutionNodes);
    Dev->DxgkDeviceHandle = NULL;                  // RemoveDevice 之前恢复
    In.PhysicalAdapterIndex = 1u;
    St = QaiQuery(Dev, DXGKQAITYPE_PHYSICALADAPTERCAPS, &In, sizeof(In), &C, sizeof(C));
    KCHECK(St == STATUS_INVALID_PARAMETER,
           "PHYSICALADAPTERCAPS for physical adapter 1: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_INVALID_PARAMETER);
  }

  // ---- (1) DRIVERCAPS：光圈段额度由 RkgQaiApertureReady 的结论给出（页表没建 → 256 MiB） ----
  {
    DXGK_DRIVERCAPS C;

    RtlZeroMemory(&C, sizeof(C));
    St = QaiQuery(Dev, DXGKQAITYPE_DRIVERCAPS, NULL, 0u, &C, sizeof(C));
    KCHECK(St == STATUS_SUCCESS && C.ApertureSegmentCommitLimit == (SIZE_T)RKG_DISP_APERTURE_SEG_SIZE &&
           (ULONG)C.WDDMVersion == RkgDdiLevelInfo(RKG_DDI_LEVEL)->WddmVersion,
           "DRIVERCAPS: status 0x%08lx, aperture commit limit 0x%llx (want 0x%llx: no page table yet), WDDM 0x%lx",
           (ULONG)St, (ULONGLONG)C.ApertureSegmentCommitLimit, (ULONGLONG)RKG_DISP_APERTURE_SEG_SIZE,
           (ULONG)C.WDDMVersion);
    RkgVopMmuSetReady(1u);                         // 就绪位放在"没有页表"上：仍然按未就绪答
    RtlZeroMemory(&C, sizeof(C));
    St = QaiQuery(Dev, DXGKQAITYPE_DRIVERCAPS, NULL, 0u, &C, sizeof(C));
    KCHECK(St == STATUS_SUCCESS && C.ApertureSegmentCommitLimit == (SIZE_T)RKG_DISP_APERTURE_SEG_SIZE,
           "DRIVERCAPS with the ready bit but no page table: status 0x%08lx, commit limit 0x%llx (want 0, 0x%llx)",
           (ULONG)St, (ULONGLONG)C.ApertureSegmentCommitLimit, (ULONGLONG)RKG_DISP_APERTURE_SEG_SIZE);
    RkgVopMmuSetReady(0u);
    St = QaiQuery(Dev, DXGKQAITYPE_DRIVERCAPS, NULL, 0u, &C, sizeof(C) - 1u);
    KCHECK(St == STATUS_BUFFER_TOO_SMALL,
           "DRIVERCAPS with a short output buffer: status 0x%08lx (want 0x%08lx)", (ULONG)St,
           (ULONG)STATUS_BUFFER_TOO_SMALL);
  }

  // ---- (0) UMDRIVERPRIVATE：dxgkrnl 把 In 置空时只回答 VERSION（头 + 版本载荷 + 硬件事实 + LUID） ----
  memset(Priv, 0, sizeof(Priv));
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, NULL, 0u, Priv, sizeof(Priv));
  RtlCopyMemory(&H, Priv, sizeof(H));
  RtlCopyMemory(&V, Priv + sizeof(H), sizeof(V));
  KCHECK(St == STATUS_SUCCESS && H.Magic == RKG_QAI_PRIV_MAGIC && H.Version == RKG_QAI_PRIV_VERSION &&
         H.Type == RKG_QAI_VERSION && H.QueryType == 0u && H.PayloadSize == RKG_QAI_VERSION_BYTES &&
         strcmp(V.version.name, "panthor") == 0 && V.version.uapi_abi == RKGPU_UAPI_ABI_VERSION &&
         V.hw.gpu_id == 0u && (V.hw.flags & RKGPU_ADAPTER_HW_F_VALID) == 0u &&
         (V.hw.flags & RKGPU_ADAPTER_HW_F_LUID) == 0u && V.luid_low == 0u && V.luid_high == 0,
         "UMDRIVERPRIVATE VERSION without an input header: status 0x%08lx, magic 0x%08x version %u type %u query %lu "
         "payload %lu, name %s, abi %lu, gpu id 0x%x, flags 0x%x, luid %u/%d "
         "(want 0, 0x%08x, %u, %u, 0, %u, panthor, %u, 0, no VALID, 0/0)",
         (ULONG)St, H.Magic, H.Version, H.Type, H.QueryType, H.PayloadSize, V.version.name,
         V.version.uapi_abi, V.hw.gpu_id, V.hw.flags, V.luid_low, V.luid_high, RKG_QAI_PRIV_MAGIC,
         RKG_QAI_PRIV_VERSION, RKG_QAI_VERSION, RKG_QAI_VERSION_BYTES, RKGPU_UAPI_ABI_VERSION);

  Dev->GpuId = 0x12345000u;                        // 上电读到的 GPU_ID：硬件事实带上 VALID
  Dev->ShaderPresent = 0xFF00ull;
  memset(Priv, 0, sizeof(Priv));
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, NULL, 0u, Priv, sizeof(Priv));
  RtlCopyMemory(&V, Priv + sizeof(RKG_QAI_PRIV_HDR), sizeof(V));
  KCHECK(St == STATUS_SUCCESS && V.hw.gpu_id == 0x12345000u && V.hw.shader_present == 0xFF00ull &&
         (V.hw.flags & RKGPU_ADAPTER_HW_F_VALID) != 0u,
         "UMDRIVERPRIVATE VERSION with a GPU_ID: status 0x%08lx, id 0x%x, cores 0x%llx, flags 0x%x "
         "(want 0, 0x12345000, 0xff00, VALID)", (ULONG)St, V.hw.gpu_id, (ULONGLONG)V.hw.shader_present, V.hw.flags);

  Dev->Started = TRUE;                             // StartDevice 给的 LUID 才进载荷
  Dev->AdapterLuid.LowPart = 0x1111u;
  Dev->AdapterLuid.HighPart = 0x2222;
  memset(Priv, 0, sizeof(Priv));
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, NULL, 0u, Priv, sizeof(Priv));
  RtlCopyMemory(&V, Priv + sizeof(RKG_QAI_PRIV_HDR), sizeof(V));
  KCHECK(St == STATUS_SUCCESS && (V.hw.flags & RKGPU_ADAPTER_HW_F_LUID) != 0u && V.luid_low == 0x1111u &&
         V.luid_high == 0x2222,
         "UMDRIVERPRIVATE VERSION after StartDevice: status 0x%08lx, flags 0x%x, luid 0x%x/0x%x "
         "(want 0, LUID set, 0x1111/0x2222)", (ULONG)St, V.hw.flags, V.luid_low, (ULONG)V.luid_high);
  Dev->Started = FALSE;
  Dev->AdapterLuid.LowPart = 0u;
  Dev->AdapterLuid.HighPart = 0;
  Dev->GpuId = 0u;
  Dev->ShaderPresent = 0ull;

  // 坏头 / 输出不够 / 依赖硬件的子类型 / 不认识的子类型
  RtlZeroMemory(&Hint, sizeof(Hint));
  Hint.Magic = 0x12345678u;
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, &Hint, sizeof(Hint), Priv, sizeof(Priv));
  KCHECK(St == STATUS_INVALID_PARAMETER,
         "UMDRIVERPRIVATE with a bad header magic: status 0x%08lx (want 0x%08lx)", (ULONG)St,
         (ULONG)STATUS_INVALID_PARAMETER);
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, NULL, 0u, Priv, sizeof(RKG_QAI_PRIV_HDR) - 1u);
  KCHECK(St == STATUS_BUFFER_TOO_SMALL,
         "UMDRIVERPRIVATE with a buffer smaller than the header: status 0x%08lx (want 0x%08lx)", (ULONG)St,
         (ULONG)STATUS_BUFFER_TOO_SMALL);
  RtlZeroMemory(&Hint, sizeof(Hint));
  Hint.Magic = RKG_QAI_PRIV_MAGIC;
  Hint.Version = RKG_QAI_PRIV_VERSION;
  Hint.Type = RKG_QAI_DEVICE_INFO;
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, &Hint, sizeof(Hint), Priv, sizeof(Priv));
  KCHECK(St == STATUS_DEVICE_NOT_READY,
         "UMDRIVERPRIVATE DEVICE_INFO before StartDevice: status 0x%08lx (want 0x%08lx)", (ULONG)St,
         (ULONG)STATUS_DEVICE_NOT_READY);
  Hint.Type = 9u;                                  // 只有 VERSION / DEVICE_INFO / DEV_QUERY 三个子类型
  St = QaiQuery(Dev, DXGKQAITYPE_UMDRIVERPRIVATE, &Hint, sizeof(Hint), Priv, sizeof(Priv));
  KCHECK(St == STATUS_INVALID_PARAMETER,
         "UMDRIVERPRIVATE with subtype 9: status 0x%08lx (want 0x%08lx)", (ULONG)St, (ULONG)STATUS_INVALID_PARAMETER);

  // ---- 未支持的类型：进 Diag 的 Qai[] 与未知表，回 STATUS_NOT_SUPPORTED ----
  {
    DXGK_WDDMDEVICECAPS C;

    RtlZeroMemory(&C, sizeof(C));
    St = QaiQuery(Dev, 32u, NULL, 0u, &C, sizeof(C));      // 头文件里没有 32 号的枚举名
    KCHECK(St == STATUS_NOT_SUPPORTED && Dev->Diag.Qai[32] == 1 && Dev->Diag.UnknownQaiTotal == 1 &&
           Dev->Diag.UnknownQai[0].Type == 32 && Dev->Diag.UnknownQai[0].Count == 1,
           "type 32 (no enum name): status 0x%08lx, Qai[32] %ld, unknown total %ld, slot 0 %ld/%ld "
           "(want 0x%08lx, 1, 1, 32/1)", (ULONG)St, Dev->Diag.Qai[32], Dev->Diag.UnknownQaiTotal,
           Dev->Diag.UnknownQai[0].Type, Dev->Diag.UnknownQai[0].Count, (ULONG)STATUS_NOT_SUPPORTED);
    St = QaiQuery(Dev, 99u, NULL, 0u, &C, sizeof(C));      // >= 64：只进未知表
    KCHECK(St == STATUS_NOT_SUPPORTED && Dev->Diag.UnknownQaiTotal == 2,
           "type 99: status 0x%08lx, unknown total %ld (want 0x%08lx, 2)", (ULONG)St, Dev->Diag.UnknownQaiTotal,
           (ULONG)STATUS_NOT_SUPPORTED);
  }

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- AddDevice 的分配失败：GPU_VIDEO 紧接 GPU_DEVICE 分配，失败出口要把已分配的都还回去 --------------------------------
// 从 N = 1 起逐个让 AddDevice 里的第 N 次分配失败（kshim_fail_alloc_at 计池、MDL、页、映射、工作项与 ExAllocateTimer）：
//   失败时核返回值不是成功、上下文出参为 NULL、未释放块数回到调用前；成功时看这次注入有没有落下（kshim_alloc_failures
//   比调用前多 1）：没落下说明 N 已超过 AddDevice 的分配次数，拆掉适配器后停止；落下了却成功的是"被容忍的失败"，
//   拆掉后核未释放块数也回到调用前，继续下一个 N。N = 1 是 GPU_DEVICE，N = 2 是 GPU_VIDEO（"cannot allocate the video
//   state" 一行 E），N = 3 是引擎上下文（RkgEngineInit 失败那一支，两块都要还）；N = 4、5 被容忍：RkgEngineInit 里
//   ExAllocateTimer 失败时 AckTimer 留 NULL（CSG 确认的等待退回 KeDelayExecutionThread），RkgEngineSetDefaults 里
//   MmGetPhysicalMemoryRanges 失败时 BO 配额的缺省值留 0（StartDevice 读到 Parameters\BoQuotaMB 才另给）。N = 6 不再落下
static VOID TestAddDeviceAllocFailures(VOID)
{
  static DEVICE_OBJECT Pdo;                          // 驱动只把 PDO 交给 IoAllocateWorkItem 一类调用，不解引用
  ULONG N;
  ULONG Fails = 0u;
  ULONG Tolerated = 0u;
  BOOLEAN Done = FALSE;

  KmdCaseBegin("add device frees what it allocated when an allocation fails (adapter, video state, engine)");
  // 日志设施若在第一次写行时才建自己的常驻分配，会干扰计数：先写一行，建好再记起点
  GpuLog('I', "add device allocation failures: warm-up line");
  for (N = 1u; N <= 16u && !Done; N++) {
    PVOID    Ctx = NULL;
    ULONG    Out0 = kshim_mem_outstanding();
    ULONG    Inj0 = kshim_alloc_failures();
    ULONG    Mark = KmdLogMark();
    NTSTATUS St;
    BOOLEAN  Landed;

    kshim_fail_alloc_at(N);
    St = RkgDxgkAddDevice(&Pdo, &Ctx);
    kshim_fail_alloc_at(0u);
    Landed = (BOOLEAN)(kshim_alloc_failures() == Inj0 + 1u);
    if (!NT_SUCCESS(St)) {
      const char *What = (KmdLogFind(Mark, "add device: cannot allocate the adapter context") != NULL) ? "GPU_DEVICE"
                       : (KmdLogFind(Mark, "add device: cannot allocate the video state") != NULL) ? "GPU_VIDEO"
                       : (KmdLogFind(Mark, "engine: cannot allocate the engine context") != NULL) ? "engine context"
                       : "unknown";
      Fails++;
      KCHECK(Landed && Ctx == NULL && kshim_mem_outstanding() == Out0,
        "N %lu (%s) fails AddDevice with 0x%08lx, context %p (want NULL), outstanding %lu -> %lu (want equal), "
        "injected %u", N, What, (ULONG)St, Ctx, Out0, kshim_mem_outstanding(), (UINT)Landed);
      if (N == 1u) {
        KCHECK(St == STATUS_NO_MEMORY && strcmp(What, "GPU_DEVICE") == 0,
          "N 1 is the adapter context: status 0x%08lx (want STATUS_NO_MEMORY), line %s", (ULONG)St, What);
      } else if (N == 2u) {
        KCHECK(St == STATUS_NO_MEMORY && strcmp(What, "GPU_VIDEO") == 0,
          "N 2 is the video state: status 0x%08lx (want STATUS_NO_MEMORY), E line \"cannot allocate the video state\" %s",
          (ULONG)St, (strcmp(What, "GPU_VIDEO") == 0) ? "present" : "missing");
      } else if (N == 3u) {
        KCHECK(strcmp(What, "engine context") == 0,
          "N 3 is the engine context (RkgEngineInit fails, both GPU_VIDEO and GPU_DEVICE are freed): line %s", What);
      }
    } else {
      PGPU_DEVICE Dev = (PGPU_DEVICE)Ctx;
      BOOLEAN     NoTimer = (BOOLEAN)(Dev != NULL && Dev->Eng != NULL && Dev->Eng->AckTimer == NULL);
      BOOLEAN     NoQuota = (BOOLEAN)(Dev != NULL && Dev->Eng != NULL && Dev->Eng->BoQuotaBytes == 0ull);

      KCHECK((Dev != NULL) && (Dev->Vid != NULL), "N %lu: AddDevice succeeded with a video state (context %p)", N, Ctx);
      if (Dev != NULL) {
        KmdDevRemove(Dev);
      }
      if (!Landed) {
        Done = TRUE;
        KCHECK(kshim_mem_outstanding() == Out0,
          "N %lu is past the last allocation of AddDevice: no failure injected, outstanding after remove %lu -> %lu",
          N, Out0, kshim_mem_outstanding());
      } else {
        Tolerated++;
        KCHECK(((N == 4u && NoTimer && !NoQuota) || (N == 5u && NoQuota && !NoTimer)) && kshim_mem_outstanding() == Out0,
          "N %lu is a tolerated failure (AckTimer %s, BO quota default %s): AddDevice succeeded, outstanding after remove "
          "%lu -> %lu (want N 4 = AckTimer, N 5 = physical memory ranges)", N, NoTimer ? "NULL" : "allocated",
          NoQuota ? "0" : "set", Out0, kshim_mem_outstanding());
      }
    }
  }
  KCHECK(Done && Fails == 3u && Tolerated == 2u && N == 7u,
    "AddDevice allocations covered: %lu failing, %lu tolerated, stopped after N %lu (want 3 failing, 2 tolerated, "
    "N 6 past the end)", Fails, Tolerated, N - 1u);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  DRIVER_OBJECT  Driver;
  UNICODE_STRING SvcPath;

  if (!KmdInit(argc, argv)) return 2;
  // 主机上 DriverEntry 不运行：交出驱动对象与服务键路径，log.c 才会去取两个开关键的位置（键由 kmd_stub.c 给）。
  memset(&Driver, 0, sizeof(Driver));
  RtlInitUnicodeString(&SvcPath, g_SvcPath);
  GpuLogInit(&Driver, &SvcPath);
  TestDiagPhysAccess();
  TestVopMmuFaultSwitch();
  TestFlipRejectOnce();
  TestDispTestCommitFail();
  TestThermalSwitches();
  TestHdmiPhysWindow();
  TestDispWb();
  TestI2cInterfaceVersions();
  TestDispDiagInterface();
  TestDispDiagCollect();
  TestDispDiagDdi();
  TestFeatureModule();
  TestAcpiEvalAndOp();
  TestAcpiPowerPaths();
  TestUreqObjects();
  TestDiagReportingDdi();
  TestDiagDdiSurvivors();
  TestEtwProvider();
  TestQaiTypes();
  TestAddDeviceAllocFailures();
  return KmdFinish("test_kmd_diag");
}
