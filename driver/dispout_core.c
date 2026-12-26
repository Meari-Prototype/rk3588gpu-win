// dispout_core.c：显示输出的开关、上下文、VOP2 映射、Start/Stop 挂钩与源数/子设备数上报。
// 文档：DSP-TOP-SRC、DSP-SCAN-PORT0、DSP-BOOT-HAND、DSP-SCAN-VSYNC、KMD-MEM-SCAN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "ddilevel.h"                                // RKG_DDI_LEVEL 定扩能力结构报哪几位；须在 wddmif.h 之前
#include "wddmif.h"                                  // RkgDxgkSynchronize（Destroy 排空已进入的 ISR）
#include "rk_iommu_v2.h"      // RKG_VID_MMU_RUN / RKG_VID_MMU_BROKEN（两个 IOMMU 共用的执行器结果）
#include "dispout.h"
#include "dispout_hwfq_k.h"                          // 硬件翻转队列的每源每层记录：建上下文时清零、销毁时清空
#include "dispout_audio.h"                           // 设备启动完成与停止时的音频状态通知
#include "vopmmu.h"                                  // vop_mmu 窗口的映射与只读探测（RkgVopMmuCreate / RkgVopMmuProbe）

// _CRS 给的显示窗口（由 GpuParseResources 交给 RkgDispSetWinResources）。0 = 旧表或资源不合格，
// 显示侧按固定地址自映射。第 7 块内存是 Gamma 窗口，GammaFromRes 单独记。
// 只在 StartDevice 里写、在同一个 StartDevice 的 RkgDispCreate 里读。
// 端口描述表 RkgDispPortHw 的定义在 dispout_calc.c（驱动与两个主机单测都编译它）。
static ULONG   RkgDispWinResCount;
static ULONG   RkgDispWinResGamma;
static ULONG64 RkgDispWinResPa[RKG_DISP_RES_WIN_TOTAL];
static ULONG   RkgDispWinResLen[RKG_DISP_RES_WIN_TOTAL];

// StartDevice 解析完资源表后调一次（device.c）。UseResource != 0 时六块显示窗口用 Pa/Len；
// GammaFromRes 为 1 时 Pa/Len 的第 6 项是 Gamma 窗口，否则 Gamma 按固定地址自映射。
// 否则清掉上一次的窗口（同一设备重启时保持"固定地址"这一种，不沿用旧值）。
_Use_decl_annotations_
VOID
RkgDispSetWinResources (ULONG UseResource, ULONG GammaFromRes, const uint64_t *Pa, const uint32_t *Len)
{
  ULONG i;

  RkgDispWinResCount = (UseResource != 0 && Pa != NULL && Len != NULL) ? RKG_DISP_RES_WIN_TOTAL : 0;
  RkgDispWinResGamma = (RkgDispWinResCount != 0) ? GammaFromRes : 0;
  for (i = 0; i < RKG_DISP_RES_WIN_TOTAL; i++) {
    RkgDispWinResPa[i] = (RkgDispWinResCount != 0) ? Pa[i] : 0;
    RkgDispWinResLen[i] = (RkgDispWinResCount != 0) ? Len[i] : 0;
  }
}

// 目标 2：_CRS 里 DP0 的寄存器窗口（由 GpuParseResources 识别之后交给这里）。没有这一块时 Have = 0：目标 2
// 保持断开，启动日志写一行。只在 StartDevice 里写、在同一个 StartDevice 的 RkgDispCreate 里读。
static RKG_DISP_DP_WIN RkgDispDpWin;

// 目标 2：StartDevice 解析完资源表后调一次（device.c）。每次都整份覆盖：没有认出时清掉上一次的值。
_Use_decl_annotations_
VOID
RkgDispSetDpWindow (const RKG_DISP_DP_WIN *Win)
{
  RkgDispDpWin = *Win;
}

// VOP2 中断的 GSIV（ACPI _CRS 第 4 个中断，188 = SPI 156）。
#define RKG_DISP_GSIV_VOP2  188u

// StartDevice 的 GpuReadStartParams 只读一次 Parameters，结果经 RkgDispSetParams 存这里。
// RkgDispCreate 的签名只有 Dev，建上下文时不再按同一口径重复打开注册表。
static ULONG RkgDispParamGpuDisplay;       // Parameters\GpuDisplay（取 DriverEntry 记下的值）
static ULONG RkgDispParamVop2Irq;          // Parameters\Vop2Irq

// 翻页诊断开关（DriverEntry 的 RkgDispWantedAtLoad 读 Parameters\FlipTrace 一次；0 = 关）。
// 声明在 dispout.h，翻页路径与 ddi.c 只读。
volatile LONG RkgDispFlipTraceEnable;

// DriverEntry 定下的 GpuDisplay（启动标记或注册表开关）。StartDevice 只取它、不再读注册表，
// 显示 DDI 表与显示上下文因此同一口径。DriverEntry 之后只读。
static ULONG RkgDispLoadGpuDisplay;

// Parameters\VopMmuFaultTest（REG_DWORD，缺省 0）：值为 1 时在首个可见出帧口上触发一帧受控只读页错误；值为 2 时改在
// 第二个口的 ESMART0（AXI0，组 0）上读目录项无效的 0x3FC00000，同样一帧之后关窗。开关在每次尝试注入之前经
// RkgDispFaultTestSwitchRefresh 重读一次（运行中改值不必重启 GPU 设备），下面两个量是最近一次读到的生效值与"已注入
// 一次"的记录。
static volatile LONG RkgDispFaultTestSwitch;
static volatile LONG RkgDispFaultTestDone;

// DriverEntry 定下的 SetTimings（0 或 1）。显示 DDI 表挂不挂 DxgkDdiSetTimingsFromVidPn、模式表收不收只支持
// YCbCr 4:2:0 的模式、目标模式集与类型 19 的应答报不报 4:2:0 都取它，注册表在加载之后改了也不会不一致。
// DriverEntry 之后只读。
static ULONG RkgDispLoadSetTimings;

// DriverEntry 定下的合成后缩放开关 PostComp 的判定结果。显示 DDI 表装不装 DxgkDdiGetPostCompositionCaps、类型 16
// 的应答报不报 VirtualModeSupport、能力查询报的两个倍率都取它，注册表在加载之后改了也不会不一致。
// 显示 DDI 没挂时不读注册表，保持全 0（有效值 0）。DriverEntry 之后只读。
static RKG_DISP_MPO_POSTCOMP_SWITCH RkgDispLoadPostComp;

// DriverEntry 定下的 ConnectChange 开关取值（0 或 1）与两个槽位挂不挂。挂不挂由 ddi.c 按纯函数
// RkgDispCalcConnChangeHook 定出后写回（SetHooked），RkgDispCreate 抄进上下文的 CchgHooked，之后只读：
// 上报汇口按它分两路，两个 DDI 槽位在 DriverEntry 之后也不再变。
static ULONG   RkgDispLoadConnChange;
static BOOLEAN RkgDispLoadConnChangeHooked;

// SystemStartOptions 的读缓冲，只在 DriverEntry 里用（单线程）。板上原文约 50 个字符，
// 512 个字符放不下时按没有启动标记处理并记 'W'。
#define RKG_DISP_START_OPTIONS_CHARS  512u
static WCHAR RkgDispStartOptions[RKG_DISP_START_OPTIONS_CHARS];

// 停机交还后等 ≥ 2 帧（60 Hz 一帧 16.7 ms；同 display/start.c 的 40 ms）。VOP2 可能还在扫
// 影子寄存器里的旧地址，这段时间光圈映射与页表必须先留着，所以等完才回 Destroy 继续解映射。
#define RKG_DISP_STOP_SETTLE_MS  40u

// 第一个口的时序寄存器（相对 VP 块基址）：行总长与行同步结束、行有效两端、场有效两端。
// dispout_regs.h 定义其余时序寄存器（DSP_VTOTAL_VS_END 等），这里只保留只读的这三个。
// 字段布局同 display/vop2.c 的时序寄存器读取（1080p60 的 HTOTAL 0x0898002C、HACT 0x00C00840、
// VACT 0x00290461）。只读，不写。
#define RKG_DISP_VOP2_VP_HTOTAL_HS_END(Vp)  (RKG_DISP_VOP2_VP_BASE(Vp) + 0x48u)
#define RKG_DISP_VOP2_VP_HACT_ST_END(Vp)    (RKG_DISP_VOP2_VP_BASE(Vp) + 0x4Cu)
#define RKG_DISP_VOP2_VP_VACT_ST_END(Vp)    (RKG_DISP_VOP2_VP_BASE(Vp) + 0x54u)

// 只读 VP 偏移处的寄存器的硬件值（经访问层；偏移越界时返回 0）。
static ULONG
RkgDispVpRead32 (_In_ PRKG_DISP Disp, _In_ ULONG Off)
{
  return (ULONG)RkgDispVop2ReadReg(Disp, Off);
}

_Use_decl_annotations_
VOID
RkgDispSetParams (ULONG GpuDisplay, ULONG Vop2Irq)
{
  RkgDispParamGpuDisplay = GpuDisplay;
  RkgDispParamVop2Irq = Vop2Irq;
}

// 照 hw.c 的 GpuMapPhys：PAGE_NOCACHE、PHYSICAL_ADDRESS 换算。VOP2 是常开域，StartDevice 里映射一次。
static volatile ULONG *
RkgDispMapPhys (ULONG64 Phys, ULONG Size)
{
  PHYSICAL_ADDRESS Pa;

  Pa.QuadPart = (LONGLONG)Phys;
  return (volatile ULONG *)MmMapIoSpaceEx(Pa, Size, PAGE_READWRITE | PAGE_NOCACHE);
}

// 读显示开关 <Name> 的 REG_DWORD 原值，显示模块的 REG_DWORD 开关读取都经这一处。先读持久状态键、没有再读参数键
// （GpuRegQueryULongSwitch）：驱动写回的值（探查档退出写回的 Mpo 0）优先于 INF 的缺省值。成功时 *Val 是原值；值或键
// 不存在时返回 STATUS_OBJECT_NAME_NOT_FOUND；持久状态里的值存在但读不出来时返回它的状态码；其它失败（类型不是
// REG_DWORD 等）回查询的状态码。失败时 *Val = 0。不写日志：调用方按自己的取值写一行结论，读失败的原因由调用方写。
// PASSIVE。
NTSTATUS
RkgDispReadParam (_In_ PCWSTR Name, _Out_ PULONG Val)
{
  NTSTATUS St;

  *Val = 0;
  St = GpuRegQueryULongSwitch(Name, Val);
  if (!NT_SUCCESS(St)) {
    *Val = 0;
  }
  return St;
}

// 读一个显示开关（StartDevice 读一次），按 Kind（RKG_DISP_SW_KIND_*）换算，换算在纯函数 RkgDispCalcSwitchValue。
// GpuDisplay = 0 时不读、回缺省。*FromRegistry = 1 = 值写在注册表里。值没写时取缺省、不写日志；读失败时取缺省并
// 写一行 W：值名、状态码与采用的缺省值。只读一次的开关用它；反复重读的测试开关（HdmiTestMask 等）直接调
// RkgDispReadParam，按状态码只写第一次。
ULONG
RkgDispReadSwitchKind (_In_ ULONG GpuDisplay, _In_ PCWSTR Name, _In_ ULONG Kind, _In_ ULONG Default,
                       _Out_ PULONG FromRegistry)
{
  ULONG    Val = 0;
  NTSTATUS St;

  *FromRegistry = 0;
  if (GpuDisplay == 0) {
    return Default;
  }
  St = RkgDispReadParam(Name, &Val);
  if (NT_SUCCESS(St)) {
    *FromRegistry = 1;
  } else if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('W', "disp: Parameters\\%ws read failed (0x%08x; want a REG_DWORD): using the default %lu", Name, St,
           Default);
  }
  return (ULONG)RkgDispCalcSwitchValue((uint32_t)Kind, (uint32_t)Default, (uint32_t)*FromRegistry, (uint32_t)Val);
}

// 读测试开关 DispTestCommitFail（REG_DWORD，缺省 0），CommitVidPn 每次提交与第一个口每次上电共用，值记进 Disp->Test.TestCommitFail。
// 值变了写一行 I（旧值、新值与 bit0..bit5 含义）。读不到时按 0 处理：没有这个值不记日志；其余失败（常见是类型不是 REG_DWORD）
// 同一个状态码只写第一次 W，之后只加 TestCommitFailBadCount。写法同 HdmiTestMask。PASSIVE。
ULONG
RkgDispReadTestCommitFail (_Inout_ PRKG_DISP Disp)
{
  ULONG    Val = 0;
  NTSTATUS St;
  LONG     Old;
  LONG     Count;

  if (Disp == NULL) {
    return RKG_DISP_DEF_TEST_COMMIT_FAIL;
  }
  St = RkgDispReadParam(RKG_DISP_REG_TEST_COMMIT_FAIL, &Val);
  if (NT_SUCCESS(St) || St == STATUS_OBJECT_NAME_NOT_FOUND) {
    (VOID)InterlockedExchange(&Disp->Test.TestCommitFailBadSt, 0);
  } else {
    Count = InterlockedIncrement(&Disp->Test.TestCommitFailBadCount);
    if (InterlockedExchange(&Disp->Test.TestCommitFailBadSt, (LONG)St) != (LONG)St) {
      GpuLog('W', "disp: Parameters\\DispTestCommitFail not readable (0x%08lx; want a REG_DWORD): "
             "using 0 (%ld read failure(s) so far)", (ULONG)St, Count);
    }
  }
  if (!NT_SUCCESS(St)) {
    Val = RKG_DISP_DEF_TEST_COMMIT_FAIL;
  }
  Old = InterlockedExchange(&Disp->Test.TestCommitFail, (LONG)Val);
  if ((ULONG)Old != Val) {
    GpuLog('I', "disp: DispTestCommitFail 0x%lx -> 0x%lx (%s): bit0 fails port 0 commit (step 4 phy0 lane), "
           "bit1 fails port 1 commit (step 5 phy1 lane), bit2/bit3 keep failing port 0/1 after commit-fail recovery, "
           "bit4 fails port 0 power-on requested mode (1080p60 fallback ok), bit5 fails every port 0 power-on try; "
           "bit6 and above do nothing", (ULONG)Old, Val, NT_SUCCESS(St) ? "registry" : "default");
  }
  return Val;
}

// 测试开关 VopMmuFaultTest 在运行时生效：每次尝试注入之前重读一次（RkgDispFaultTestTry，PASSIVE），值变了清掉
// "已注入一次"的记录并写一行 I，下一次尝试就按新值。显示 DDI 没挂（GpuDisplay 0）时不读注册表、按 0，与建立上下文
// 时同一口径；读不到（没有这个值、类型不对）按 0。返回这一次生效的值（0、1、2）。PASSIVE。
ULONG
RkgDispFaultTestSwitchRefresh (_Inout_ PRKG_DISP Disp)
{
  ULONG    Val = 0;
  ULONG    Raw = 0;
  ULONG    Old;
  NTSTATUS St;

  if (Disp == NULL) {
    return 0;
  }
  if (Disp->GpuDisplay != 0) {
    St = RkgDispReadParam(L"VopMmuFaultTest", &Val);
    Raw = NT_SUCCESS(St) ? Val : 0;
  }
  if (Raw != RKG_DISP_FAULTTEST_SWITCH1 && Raw != RKG_DISP_FAULTTEST_SWITCH2) {
    Raw = 0;
  }
  Old = (ULONG)InterlockedExchange(&RkgDispFaultTestSwitch, (LONG)Raw);
  if (Old != Raw) {
    InterlockedExchange(&RkgDispFaultTestDone, 0);   // 新值重新算一次注入机会
    GpuLog('I', "disp: VopMmuFaultTest %lu -> %lu (Parameters\\VopMmuFaultTest is read again before each injection "
           "attempt): %s, no GPU device restart needed", Old, Raw,
           (Raw != 0) ? "the next visibility open injects once" : "no injection");
  }
  return Raw;
}

// 测试开关 FlipRejectOnce 在运行时生效，两条设定路径：写入 Escape 0xE0F 直接设定（下一笔翻页立即按新值），热插拔线程
// 每 1 s（与 HdmiTestMask 同一节拍）重读注册表作后备。重读只在注册表里的值变了时换掉上下文里的字，所以经 0xE0F 设的
// 值不会被注册表里的旧值盖掉，而管理员改了注册表仍然在下一次重读时生效。换值时清掉"已命中一次"的记录并写一行 I。
// 翻页路径在任意 IRQL 运行、不能在那里读注册表。显示 DDI 没挂（GpuDisplay 0）时不读、按 0。返回这一次从注册表读到的
// 原值。PASSIVE。
ULONG
RkgDispFlipRejectOnceRefresh (_Inout_ PRKG_DISP Disp)
{
  ULONG    Val = 0;
  ULONG    Raw = 0;
  ULONG    Old;
  NTSTATUS St;

  if (Disp == NULL) {
    return 0;
  }
  if (Disp->GpuDisplay != 0) {
    St = RkgDispReadParam(RKG_DISP_REG_FLIP_REJECT_ONCE, &Val);
    Raw = NT_SUCCESS(St) ? Val : 0;
  }
  if (Raw != Disp->Flip.FlipRejectOnceReg) {
    Disp->Flip.FlipRejectOnceReg = Raw;       // 注册表里的值变过，才作后备生效
    Old = (ULONG)InterlockedExchange(&Disp->Flip.FlipRejectOnce, (LONG)RKG_DISP_FLIP_REJECT_PACK(Raw));
    GpuLog('I', "disp: FlipRejectOnce %lu -> %lu (Parameters\\FlipRejectOnce is read again every second by the hotplug "
           "thread, no GPU device restart needed): %s", RKG_DISP_FLIP_REJECT_VALUE(Old), Raw,
           (Raw != 0) ? "the next flip is injected once" : "no injection");
  }
  return Raw;
}

// 写入 Escape 0xE0F 的设定动作：把拒绝注入开关换成 Value 并清掉"已命中一次"的记录，下一笔翻页立即按新值。值与已命中
// 位放在同一个 32 位字里一次换掉（与翻页侧"命中一次"的比较交换竞争时，先写的一方作废、后写的一方生效），所以既不会
// 丢掉新设的值，也不会注入两次。0 = 关掉注入；其它值各注入一次（判据见 dispout_calc.c 的 RkgDispCalcFlipInject）。
// Disp == NULL 时什么都不做、返回 0。PASSIVE（Escape 处理函数）。
ULONG
RkgDispFlipRejectOnceSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Value)
{
  ULONG Old;
  ULONG Stored;

  if (Disp == NULL) {
    return 0;
  }
  Stored = RKG_DISP_FLIP_REJECT_VALUE(RKG_DISP_FLIP_REJECT_PACK(Value));   // 与存下的字一致（只保留低 24 位）
  Old = (ULONG)InterlockedExchange(&Disp->Flip.FlipRejectOnce, (LONG)RKG_DISP_FLIP_REJECT_PACK(Value));
  GpuLog('I', "disp: FlipRejectOnce %lu -> %lu (set by escape 0xE0F, the next flip uses it, no GPU device restart "
         "needed): %s", RKG_DISP_FLIP_REJECT_VALUE(Old), Stored,
         (Stored != 0) ? "the next flip is injected once" : "no injection");
  return Stored;
}

// 开与关的开关：非 0 记 1（Hdmi1Port、HwCursor、GammaLut 等）。
static ULONG
RkgDispReadSwitch (_In_ ULONG GpuDisplay, _In_ PCWSTR Name, _In_ ULONG Default, _Out_ PULONG FromRegistry)
{
  return RkgDispReadSwitchKind(GpuDisplay, Name, RKG_DISP_SW_KIND_ONOFF, Default, FromRegistry);
}

// 保留原值的开关：取值有两档以上或只认某一个值（Mpo、DeskCluster、WireFormat、HdrCaps、ScdcGraceMs、FlipRejectOnce）。
static ULONG
RkgDispReadRawSwitch (_In_ ULONG GpuDisplay, _In_ PCWSTR Name, _In_ ULONG Default, _Out_ PULONG FromRegistry)
{
  return RkgDispReadSwitchKind(GpuDisplay, Name, RKG_DISP_SW_KIND_RAW, Default, FromRegistry);
}

// 建显示上下文。StartDevice 先取 GpuDisplay/Vop2Irq 开关，再建显示上下文。
// GpuDisplay 与 Vop2Irq 都为 0（取 GpuReadStartParams 的结果）：不分配、不映射、不记日志，Dev->Disp 保持 NULL。
// 失败只降级：记 'W'，Dev->Disp 保持 NULL，不返回错误；StartDevice 不因显示失败而失败。PASSIVE。
// 映射好 VOP2 之后调 RkgDispStart 接管第一个口（只读，失败只降级）。
_Use_decl_annotations_
NTSTATUS
RkgDispCreate (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  ULONG     FromRegistry = 0;
  ULONG     DpPortFromRegistry = 0;                // DpPort（第三个显示目标开关）的来源
  ULONG     CursorFromRegistry = 0;
  ULONG     PowerOffFromRegistry = 0;
  ULONG     GammaFromRegistry = 0;
  ULONG     ColorTransformFromRegistry = 0;        // ColorTransform 的来源
  ULONG     MaxPixelFromRegistry = 0;
  ULONG     ScdcWatchFromRegistry = 0;
  ULONG     ScdcGraceFromRegistry = 0;             // ScdcGraceMs 的来源
  ULONG     MpoFromRegistry = 0;                   // Mpo 的原始值（保留 2 = 探测档）
  ULONG     DeskClusterFromRegistry = 0;           // DeskCluster 的来源
  ULONG     DeepColorFromRegistry = 0;             // DeepColor 的来源
  ULONG     DisplayableFromRegistry = 0;           // 可显示分配能力开关的来源
  ULONG     RtpmFromRegistry = 0;                  // Parameters\DisplayRtpm 的来源（值不参与分支，只供读法统一）
  ULONG     WireFormatFromRegistry = 0;            // WireFormat 的来源
  ULONG     HdrCapsFromRegistry = 0;               // HdrCaps 的来源
  ULONG     FaultTestFromRegistry = 0;             // VopMmuFaultTest 的来源
  ULONG     FaultTestRaw = 0;                      // VopMmuFaultTest 的原始值（仅 1、2 生效）
  ULONG     Target;
  ULONG     i;                                     // 翻页诊断的逐源初始化
  ULONG64   Vop2Pa = RKG_DISP_VOP2_PHYS;
  ULONG     Vop2Len = RKG_DISP_VOP2_LEN;
  ULONG64   GammaPa = RKG_DISP_GAMMA_LUT_PHYS;    // 6 块表或旧表时按固定地址自映射
  ULONG     GammaLen = RKG_DISP_GAMMA_LUT_LEN;
  PCSTR     GammaSource = "fixed address";

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Disp != NULL) {
    return STATUS_SUCCESS;                 // 可重复调：StopDevice 之后再次 StartDevice 会重建
  }
  if (RkgDispCalcContextWanted(RkgDispParamGpuDisplay, RkgDispParamVop2Irq) == 0) {
    return STATUS_SUCCESS;
  }

  Disp = (PRKG_DISP)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Disp), RKG_DISP_POOL_TAG);
  if (Disp == NULL) {
    GpuLog('W', "disp: cannot allocate the display context (%u bytes): display disabled", (ULONG)sizeof(*Disp));
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 新建上下文：VidPn 各入口"同一原因只写第一次"的文件级记录从头计，重启 GPU 设备后的日志仍有原因行。
  RkgDispVidpnLogOnceReset();
  Disp->Owner = Dev;                            // PASSIVE 写组经设备的中断同步与翻页串行（RkgDispVop2CommitSync）
  // 开机时第二个口的后台接上（dispout_mode.c 的 RkgDispPort1EdidBegin/End）：事件初值置位 = 没有在读，等待方不等。
  KeInitializeEvent(&Disp->Port1.Port1EdidDone, NotificationEvent, TRUE);
  // 慢路径等 VOP2 生效的高分辨率定时器（dispout_vop2.c 的 RkgDispVop2Sleep，先例是 group.c 的 RkgCsgAckSleep）。
  // 分配不到时 Vop2Timer 为 NULL，那次等待退回 KeDelayExecutionThread。
  KeInitializeEvent(&Disp->Vop2Io.Vop2Tick, SynchronizationEvent, FALSE);
  Disp->Vop2Io.Vop2Timer = ExAllocateTimer(RkgDispVop2TimerFire, Disp, EX_TIMER_HIGH_RESOLUTION);
  // 硬件翻转队列的每源每层记录清一遍（池本身已清零）：日志环、中断目标、冻结位与计数。
  RkgDispHwfqReset(Disp);
  // 可变刷新率的帧长引擎：两个口都还没有名义时序，"过期"位为 1（引擎一笔不写），第一次提交模式时记下时序。
  RkgDispVrrInit(Disp);
  // 周期帧通知：12 项表全空、帧开始行未读到，并准备重算比较行的工作项（系统交来的通知在这之后才可能到达）。
  RkgDispPfnInit(Disp);
  // 保持位的工作项：以驱动对象为 IoObject 初始化一个，同一时刻至多一个在排队或执行（DPC 排队、工作项自己清
  // WorkPending）。停止设备时等它空闲之后再反初始化并释放。没有驱动对象或分配失败时记一行 W，保持位排不出去。
  KeInitializeEvent(&Disp->Hwfq.WorkIdle, NotificationEvent, TRUE);
  if (RkgDriverObject() != NULL) {
    PIO_WORKITEM Item = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_DISP_POOL_TAG);

    if (Item != NULL) {
      IoInitializeWorkItem(RkgDriverObject(), Item);
      Disp->Hwfq.WorkItem = Item;
    } else {
      GpuLog('W', "disp: cannot allocate the work item for the hardware flip queue hold bit (%lu bytes): a flip "
             "queued while CRTC_VSYNC is off cannot turn the frame start (field) interrupts on until the next device "
             "start", (ULONG)IoSizeofWorkItem());
    }
  }  Disp->GpuDisplay = (RkgDispParamGpuDisplay != 0) ? 1u : 0u;
  Disp->Vop2Irq = (RkgDispParamVop2Irq != 0) ? 1u : 0u;
  Disp->Hdmi1Port = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_HDMI1_PORT, RKG_DISP_DEF_HDMI1_PORT, &FromRegistry);
  // 第三个显示目标（DP）的开关，缺省 1。只决定报不报目标 2 与源 2，与连接器驱动在不在无关。
  Disp->DpPort = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_DP_PORT, RKG_DISP_DEF_DP_PORT, &DpPortFromRegistry);
  // HwCursor = 0 时光标自己不扣段、不写寄存器；FirstPortModeset = 1 时整组写回仍按快照写 ESMART3、Alpha 与层序。
  Disp->HwCursor = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_HW_CURSOR, RKG_DISP_DEF_HW_CURSOR,
                                     &CursorFromRegistry);
  // 显示器关闭时第一个口也停输出的开关（缺省 1，注册表写 0 关闭）。这里只读值，生不生效还要看 FirstPortModeset
  // （由 Start 里的快照读），组合由纯函数 RkgDispCalcPowerPort0Gate 判、在 RkgDispStart 之后记一行。
  Disp->Port0PowerOff = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_PORT0_POWER_OFF, RKG_DISP_DEF_PORT0_POWER_OFF,
                                          &PowerOffFromRegistry);
  // 显示控制器电源组件的开关 Parameters\DisplayRtpm（REG_DWORD，缺省 0，原值保存）。只有 1 报告组件，其它值与 0 相同；
  // 取值不是 0、1 的原因由 qai.c 在合表时写一行 W。用原值读法：RkgDispReadSwitch 会把非 0 归一成 1，2 就查不出来。
  Disp->Pwr.Rtpm = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_DISPLAY_RTPM, RKG_DISP_DEF_DISPLAY_RTPM,
                                    &RtpmFromRegistry);
  // 组件序在 qai.c 的 RkgVidNodesSet 合表时写；F 状态从 F0 起，"在 F0"事件初始置位。
  Disp->Pwr.PwrComp = RKG_RTPM_INDEX_NONE;
  InterlockedExchange(&Disp->Pwr.PwrFState, (LONG)RKG_RTPM_F0);
  InterlockedExchange(&Disp->Pwr.PwrStarted, 0);
  InterlockedExchange(&Disp->Pwr.PwrHeld, 0);
  InterlockedExchange(&Disp->Pwr.PwrStopped, 0);
  KeInitializeEvent(&Disp->Pwr.PwrF0Event, NotificationEvent, TRUE);
  // 活跃引用的叶锁（KMUTEX，只在 PASSIVE 取）：Ensure / Release / Control 在它里面改 PwrHeld。
  RkgLockInit(&Disp->Pwr.PwrLock);
  // Gamma 查找表的开关。缺省 1；0 = 装表层不写表，也不报 Gamma 能力。
  Disp->GammaLut = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_GAMMA_LUT, RKG_DISP_DEF_GAMMA_LUT,
                                     &GammaFromRegistry);
  // 色彩变换矩阵的开关（缺省 1，注册表写 0 关闭）。非 0 时分配 3D 表缓冲、读写 3D 表寄存器、报能力位；为 0 时
  // 不分配、不访问，行为与没有本模块时逐项相同。开与关各写一行启动日志（取值与来源），关的一行写明关掉了什么。
  // GpuDisplay 为 0 时不写：这时开关没读注册表、取缺省，RkgDispCtmCreate 也不分配缓冲，日志写了就与实际不符。
  Disp->Color.Ctm.Enable = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_COLOR_TRANSFORM,
                                       RKG_DISP_DEF_COLOR_TRANSFORM, &ColorTransformFromRegistry);
  if (Disp->GpuDisplay != 0) {
    if (Disp->Color.Ctm.Enable != 0u) {
      GpuLog('I', "disp: ColorTransform %lu (%s): a 3D LUT buffer is allocated per reported port, the 3x4 matrix "
             "capability is reported, and the table is reinstalled after light-up, mode set and display power restore",
             Disp->Color.Ctm.Enable, (ColorTransformFromRegistry != 0) ? "registry" : "default");
    } else {
      GpuLog('I', "disp: ColorTransform 0 (%s): no 3D LUT buffer, the 3x4 matrix capability is not reported",
             (ColorTransformFromRegistry != 0) ? "registry" : "default");
    }
  }
  // 第一个口的快照项表按这个开关决定要不要多一项 3D 表控制寄存器（必须在 RkgDispStart 取快照之前设好）。
  RkgDispCalcSnapCtmSet((uint32_t)Disp->Color.Ctm.Enable);
  // 回退开关 HdmiMaxPixelKhz（像素时钟口径，夹到 [25000, 600000]，0 或没写按缺省 600000）。两个口的
  // 模式表上限与链路计划的开关上限都取它；设 297000 时模式表只报 ≤ 297 MHz 的模式。启动写一行取值与来源。
  Disp->HdmiMaxPixelKhz = RkgDispReadSwitchKind(Disp->GpuDisplay, RKG_DISP_REG_HDMI_MAX_PIXEL_KHZ,
                                                RKG_DISP_SW_KIND_PIXEL_KHZ, RKG_DISP_DEF_HDMI_MAX_PIXEL_KHZ,
                                                &MaxPixelFromRegistry);
  GpuLog('I', "disp: HdmiMaxPixelKhz %u (%s): the hdmi ports' pixel clock ceiling for the mode tables and the "
         "link plan; set 297000 to fall back to the pre-hdmi20 tables", Disp->HdmiMaxPixelKhz,
         (MaxPixelFromRegistry != 0) ? "registry" : "default");
  // 第一个口 SCDC 守护开关（缺省 1）。与其它显示开关一起读一次，改后要重启 GPU 设备。它只在第一个口的
  // 扰码状态为"开"时放行热插拔线程经 I2CM 读写显示器的 SCDC，不写控制器其它偏移。
  Disp->Port0ScdcWatch = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_PORT0_SCDC_WATCH,
                                           RKG_DISP_DEF_PORT0_SCDC_WATCH, &ScdcWatchFromRegistry);
  GpuLog('I', "disp: Port0ScdcWatch %u (%s): the scdc watch on port 0 runs only while port 0 scrambles; it reads and "
         "rewrites the sink scdc over i2cm and never touches other hdmi0 controller offsets",
         Disp->Port0ScdcWatch, (ScdcWatchFromRegistry != 0) ? "registry" : "default");
  // 点亮或换模式后的 SCDC 宽限期（毫秒，缺省 2000，0 = 不设宽限期，第一次轮询就重写）。用保留原值的读法：
  // 0 是一个有意义的档，RkgDispReadSwitch 会把非 0 归一成 1，宽限期就只剩 1 ms。
  // 两个口共用这一个值；宽限期内只压住"0x21 还没报解扰"的重写（判定在 RkgDispCalcScdcWatchStep）。
  Disp->ScdcGraceMs = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_SCDC_GRACE_MS,
                                           RKG_DISP_DEF_SCDC_GRACE_MS, &ScdcGraceFromRegistry);
  GpuLog('I', "disp: ScdcGraceMs %u (%s): after a mode set, the scdc watch only logs while the sink has not reported "
         "descrambling and rewrites after this many ms; 0 = old behavior (rewrite on the first beat)",
         Disp->ScdcGraceMs, (ScdcGraceFromRegistry != 0) ? "registry" : "default");
  // 输出位深开关（缺省 1，注册表写 0 关闭）。这里只读值并写一行启动日志；每个口、每个模式的位深与码率由
  // 策略纯函数 RkgDispCalcDeepColor 在点亮与换模式时判，改后要重启 GPU 设备。
  Disp->DeepColor = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_DEEP_COLOR, RKG_DISP_DEF_DEEP_COLOR,
                                      &DeepColorFromRegistry);
  // 可显示分配能力的开关（缺省 1）。qai.c 按纯函数 RkgDispCalcDisplayableCaps（显示开、vop_mmu 就绪、本开关非 0）
  // 填 MiscCaps.DisplayableSupport；设 0 时能力位报 0，用户态查询类型 77 的 DisplayableSupported 回到 0。
  Disp->Displayable = RkgDispReadSwitch(Disp->GpuDisplay, RKG_DISP_REG_DISPLAYABLE, RKG_DISP_DEF_DISPLAYABLE,
                                        &DisplayableFromRegistry);
  GpuLog('I', "disp: Displayable %u (%s): the displayable allocation capability bit; set 0 to report no displayable "
         "support and keep the pre-declaration allocation behavior",
         Disp->Displayable, (DisplayableFromRegistry != 0) ? "registry" : "default");
  // 受控只读页错误注入开关 Parameters\VopMmuFaultTest（缺省 0，仅值为 1、2 生效）：不设或为 0 时零日志、零寄存器写入。
  //   值 1 与值 2 的不同只在读哪个地址、在哪个窗口上读，规划由 RkgDispCalcVopMmuFaultTestPlan 按开关值给出。这里读的是
  //   建立上下文时的初始值，并写一行说明；此后每次尝试注入之前由 RkgDispFaultTestSwitchRefresh 重读，运行中改值不必重启。
  FaultTestRaw = RkgDispReadRawSwitch(Disp->GpuDisplay, L"VopMmuFaultTest", 0u, &FaultTestFromRegistry);
  InterlockedExchange(&RkgDispFaultTestSwitch,
                      (FaultTestRaw == RKG_DISP_FAULTTEST_SWITCH1 || FaultTestRaw == RKG_DISP_FAULTTEST_SWITCH2)
                          ? (LONG)FaultTestRaw
                          : 0);
  InterlockedExchange(&RkgDispFaultTestDone, 0);
  if (Disp->GpuDisplay != 0 && (FaultTestRaw == RKG_DISP_FAULTTEST_SWITCH1 || FaultTestRaw == RKG_DISP_FAULTTEST_SWITCH2)) {
    GpuLog('I', "disp: VopMmuFaultTest %lu (%s): one controlled read page fault at iova 0x%08llx will be injected on %s",
           FaultTestRaw, (FaultTestFromRegistry != 0) ? "registry" : "default",
           (ULONGLONG)((FaultTestRaw == RKG_DISP_FAULTTEST_SWITCH2) ? RKG_DISP_FAULTTEST_IOVA2 : RKG_DISP_FAULTTEST_IOVA),
           (FaultTestRaw == RKG_DISP_FAULTTEST_SWITCH2)
               ? "the ESMART0 idle window of port 1 (group 0) once its desktop window opens"
               : "the first active port once visibility opens");
  }
  // 线路格式偏好开关（缺省 0 = 自动）。保留原始值：0 自动、1 只报 YCbCr 4:4:4、2 只报 YCbCr 4:2:2、
  // 3 只报 YCbCr 4:2:0，其它值按 0 处理（RkgDispCalcWireFormat 只认 1、2 与 3）。它只改目标模式集报给系统的 YCbCr
  // 编码，不改 EDID 能力、RGB 一组与实际的换模式写入；改后要重启 GPU 设备。
  Disp->Output.WireFormat = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_WIRE_FORMAT, RKG_DISP_DEF_WIRE_FORMAT,
                                          &WireFormatFromRegistry);
  GpuLog('I', "disp: WireFormat %lu (%s): 0 reports ycbcr 444, 422 and 420 as the edid allows, 1 reports only ycbcr 444, "
         "2 reports only ycbcr 422, 3 reports only ycbcr 420 in the target mode set (test switch; rgb is always reported)",
         Disp->Output.WireFormat, (WireFormatFromRegistry != 0) ? "registry" : "default");
  // HDR10 开关（缺省 1，注册表写 0 关闭）。按原值读、不做归一：只有 1 生效，其它值（含 2）与 0 一样各项都不做，
  // 日志因此能写出实际写进注册表的值。上下文里记的是有效值（RkgDispCalcHdrCapsEffective）：开关为 1 而 GpuDisplay
  // 为 0 或 DxgkDdiSetTimingsFromVidPn 没挂时记 0，类型 16 与类型 19、链路能力位、格式 31 的源模式、模式行为请求
  // 与下面线路格式开关的连带都读这个字段，所以各处一致。开与关各写一行：原值、来源、按有效值与编译级别算出的
  // 要报的位（含义见 dispout_calc.c 的 RkgDispCalcHdrCaps）与结论；开关为 1 而被按 0 处理时这一行写出原因。
  // GpuDisplay 为 0 时不写：这时开关没读注册表、取缺省，显示 DDI 也没挂，日志写了就与实际不符。
  {
    ULONG    HdrCapsRaw = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_HDR_CAPS, RKG_DISP_DEF_HDR_CAPS,
                                               &HdrCapsFromRegistry);
    ULONG    SetTimings = RkgDispSetTimingsAtLoad();
    uint32_t HdrWhy = RKG_DISP_HDR_EFF_SWITCH;
    uint32_t HdrBits;

    Disp->Output.HdrCaps = RkgDispCalcHdrCapsEffective((uint32_t)HdrCapsRaw, (uint32_t)Disp->GpuDisplay,
                                                RkgDispCalcSetTimingHook((uint32_t)SetTimings), &HdrWhy);
    HdrBits = RkgDispCalcHdrCaps((uint32_t)RKG_DDI_LEVEL, (uint32_t)Disp->Output.HdrCaps);
    if (HdrWhy == RKG_DISP_HDR_EFF_NO_SET_TIMINGS) {
      GpuLog('W', "disp: HdrCaps %lu (%s) ignored, treated as %lu: DxgkDdiSetTimingsFromVidPn is not hooked "
             "(SetTimings %lu), so the system cannot set the hdr color space; display driver caps extension bits "
             "0x%08x, the hdr10 output path (metadata info frame, bt2020/st2084) stays off",
             HdrCapsRaw, (HdrCapsFromRegistry != 0) ? "registry" : "default", Disp->Output.HdrCaps, SetTimings, HdrBits);
    } else if (Disp->GpuDisplay != 0) {
      GpuLog('I', "disp: HdrCaps %lu (%s): display driver caps extension bits 0x%08x (HdrARGB10ScanoutSupport %u, "
             "Hdr10MetadataSupport %u); %s",
             Disp->Output.HdrCaps, (HdrCapsFromRegistry != 0) ? "registry" : "default", HdrBits,
             (ULONG)((HdrBits & RKG_DISP_HDR_CAP_ARGB10) != 0u), (ULONG)((HdrBits & RKG_DISP_HDR_CAP_METADATA) != 0u),
             (Disp->Output.HdrCaps == 1)
                 ? "the hdr10 output path is on: output color space 12 rewrites the avi with bt2020 and sends the drm "
                   "metadata info frame"
                 : "the hdr10 output path (metadata info frame, bt2020/st2084) stays off");
    }
  }
  // HdrCaps 不改 WireFormat：线路位深由系统在 SelectedWireFormat 里选定，各编码的位深都按 EDID 与链路上限报。
  // 输出位深开关 DeepColor 也不跟着 HdrCaps 改：注册表写 0 时 HDR 输出也保持 8 位线路（见下面 DeepColor 的启动日志）。
  // 多平面叠加的开关。保留原始值（0、1、2），其它非 0 值按 1 处理；日志在 RkgDispMpoStartup 里写。
  Disp->Plane.Mpo = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_MPO, RKG_DISP_DEF_MPO, &MpoFromRegistry);
  Disp->Port0.MpoSrc = MpoFromRegistry;
  // 两个口的桌面窗口开关（位掩码）。保留原始值（位掩码不能归一成 1），启动日志写取值与来源。
  // bit1 = 第二个口的桌面绑 CLUSTER1；bit0 = 第一个口接管之后换 CLUSTER2，由接管的换窗路径读，这里不接线。
  // 注册表没写时跟着上面读到的 Mpo 取（纯函数 RkgDispCalcDeskClusterDefault）：按池那一档两位都开，两个口才各有
  // 三个平面；Mpo = 0 与探查档仍是固定缺省 0，所以写 Mpo = 0 一项就能把叠加与换窗一起退掉。
  Disp->Desk.DeskCluster = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_DESK_CLUSTER, RKG_DISP_DEF_DESK_CLUSTER,
                                           &DeskClusterFromRegistry);
  if (DeskClusterFromRegistry == 0) {
    Disp->Desk.DeskCluster = RkgDispCalcDeskClusterDefault((uint32_t)Disp->Plane.Mpo);
  }
  GpuLog('I', "disp: DeskCluster %lu (%s): bit1 puts port 1's desktop on cluster1 (overlay planes esmart0 and "
         "esmart1), bit0 moves port 0's desktop to cluster2 after the takeover; other bits unused",
         Disp->Desk.DeskCluster, (DeskClusterFromRegistry != 0) ? "registry" : "default, follows Mpo");
  // 拒绝路径的上板开关（缺省不设）。值为 1（或其它不是 2、3 的非 0 值）时设备启动后的第一笔翻转按"段号不是 2"
  // 拒绝一次，走完整的拒绝路径（零写入、回成功、登记编号、仍然报完成）；2 时设备启动后的第一笔每帧翻页在写点
  // 之前按"写点拒绝"处理一次；3 时第一笔慢路径翻页在写点写入并读回之后按超时处理一次（真实回写旧地址并轮询）。
  // 按原值读、不做归一。这里读的是建立上下文时的初始值；此后写入 Escape 0xE0F 可以直接设定（下一笔翻页立即按新值），
  // 热插拔线程每 1 s 经 RkgDispFlipRejectOnceRefresh 重读注册表作后备（注册表里的值变了才换）；两种设定都清掉
  // "已命中一次"的记录，运行中改值不必重启 GPU 设备。
  {
    ULONG FlipRejectOnceFromRegistry = 0;
    ULONG FlipRejectOnceRaw;

    FlipRejectOnceRaw = RkgDispReadRawSwitch(Disp->GpuDisplay, RKG_DISP_REG_FLIP_REJECT_ONCE,
                                             RKG_DISP_DEF_FLIP_REJECT_ONCE, &FlipRejectOnceFromRegistry);
    Disp->Flip.FlipRejectOnce = (LONG)RKG_DISP_FLIP_REJECT_PACK(FlipRejectOnceRaw);
    Disp->Flip.FlipRejectOnceReg = FlipRejectOnceRaw;
    if (FlipRejectOnceRaw != 0) {
      PCSTR What;

      switch (FlipRejectOnceRaw) {
        case RKG_DISP_FLIP_INJECT_PERFRAME:
          What = "the first per-frame flip after this device start that already has an overlay window write in the "
                 "shadow registers or an earlier port written is refused at the base write point (no address written, "
                 "status success, present id recorded, completion reported)";
          break;
        case RKG_DISP_FLIP_INJECT_SLOW:
          What = "the first slow-path flip after this device start is treated as a timeout after the write point "
                 "readback (the old address is written back and polled, status success, present id recorded, "
                 "completion reported)";
          break;
        default:
          What = "the first flip after this device start is refused as if its primary segment were not 2 (no register "
                 "written, status success, present id recorded, completion reported)";
          break;
      }
      GpuLog('I', "disp: FlipRejectOnce %lu (%s): %s; it is a test switch", FlipRejectOnceRaw,
             (FlipRejectOnceFromRegistry != 0) ? "registry" : "default", What);
    }
  }
  // 每口"当前桌面窗口"：第二个口按 bit1 定（ESMART0 或 CLUSTER1），第一个口仍是 ESMART2（换窗在接管之后）。
  // 此刻两口都没出图，是改这一记录的位置；翻页的写点与中断读回从现在起按它取 MST 偏移。
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  Disp->Desk.DeskWin[RKG_DISP_PORT1] = ((Disp->Desk.DeskCluster & RKG_DISP_DESK_CL_VP1) != 0) ? RKG_DISP_WIN_CLUSTER1
                                                                                    : RKG_DISP_WIN_ESMART0;
  // 池清零后的 0 正好是 RKG_DISP_GAMMA_OK。两个口先记"表关着"（OFF_OK = 5），
  // 有显示上下文但还没装过表时，gpudiag 的 color 行才不会把 0 报成 last 0 (installed)。
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    Disp->Color.GammaPortLast[i] = RKG_DISP_GAMMA_OFF_OK;
  }
  // PortMask 只在 GpuDisplay = 1 时含第一个口；只有 Hdmi1Port = 1 时 bit1
  // 才置位，源数、子设备数与 VidPn 的目标 1 都按它决定。DP 目标按 DpPort 置 bit2，条件与其余位一样：
  // 显示关掉时不报任何目标。
  Disp->PortMask = 0;
  if (Disp->GpuDisplay != 0) {
    Disp->PortMask |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    if (Disp->Hdmi1Port != 0) {
      Disp->PortMask |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    }
    if (Disp->DpPort != 0) {
      Disp->PortMask |= RKG_DISP_TGT_BIT_DP;
    }
  }
  for (Target = 0; Target < RKG_DISP_TGT_COUNT; Target++) {
    Disp->Tgt[Target].Feed = RKG_DISP_FEED_NONE;
  }
  RkgLockInit(&Disp->Lock);                // PASSIVE 下的 Commit/点亮/HPD/电源互斥
  RkgLockInit(&Disp->VisLock);             // 可见性的记录与关开平面整段串行（见 dispout.h 的字段注释）
  // 显示器电源请求的串行锁与请求一侧的初值：启动时两个 HDMI 口都按"要开"记；时序提交的 Active 按目标数初始化，
  // 三个目标（含 DP 目标 2）都按 1 记。PowerWant/PowerWantSrc 仍只按物理 HDMI 口数定长。
  RkgLockInit(&Disp->Mon.PowerReqLock);
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    Disp->Mon.PowerWant[i] = 1;
    Disp->Mon.PowerWantSrc[i] = RKG_DISP_PWR_SRC_NONE;
  }
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    Disp->Mon.PowerTimingActive[i] = 1;
  }
  // 每口一把 DDC 锁。本口的 I2CM 有两个使用者（读 EDID 的热插拔线程、点亮与换模式里读写显示器的
  // SCDC），一次传输从初始化到收尾都要独占；锁序是持 Disp->Lock 时可以拿它，持它时不许拿 Disp->Lock。
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    RkgLockInit(&Disp->Ddc.DdcLock[i]);
  }
  // 每口的链路记录初值。池清零后 State 正好是"关"（0），这里显式写出来，并在两个"没读过/没写过"
  // 的字段上放标记值：SCRAMB_CONFIG0（0x960）与显示器的 SCDC 都不能回读，只能靠软件记着写过没有。
  // 第一个口由固件点图，它的初始扰码状态按快照时钟判（判定在 RkgDispCalcScdcWatchStep），不在这里定。
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    Disp->Link[i].State = RKG_DISP_LINK_STATE_OFF;
    Disp->Link[i].ScrambLast = RKG_DISP_LINK_UNREAD;
    Disp->Link[i].TmdsConfig = RKG_DISP_LINK_UNREAD;
  }
  // 第二个口在回退开关放得出高码率时从"未知"起步。显示器的 SCDC 跨源端重启保留，
  // 上一个驱动实例留下的"扰码开、1/40"要在第一次低码率点亮时清掉；不声明 SCDC 的显示器在"未知"下仍是零写入。
  // 0x21 与 0x40 记"没读过"：守护读到之前诊断印 unread，不印成像读数的 0x00。
  Disp->Link[RKG_DISP_PORT1].State = RkgDispCalcPort1LinkStateInit(Disp->HdmiMaxPixelKhz);
  Disp->Link[RKG_DISP_PORT1].ScramblerStatus = RKG_DISP_LINK_UNREAD;
  Disp->Link[RKG_DISP_PORT1].StatusFlags = RKG_DISP_LINK_UNREAD;
  // ExAllocatePool2 只清零，KEVENT 的 WaitListHead 要显式初始化，否则线程一等待就往全 0 表头插块。
  // 与旧路径同一口径：NotificationEvent、未置位（display/disp.c）。
  KeInitializeEvent(&Disp->Hpd.HpdStopEvent, NotificationEvent, FALSE);
  // 连接器的状态变化事件。同样是 NotificationEvent、未置位；RkgDispStart 把它交给
  // RkgDpConnStart，连接器的事件回调与绑定、解绑都只置它，热插拔线程等它与停止事件两个。
  KeInitializeEvent(&Disp->DpTgt.DpWakeEvent, NotificationEvent, FALSE);
  // 第一个口上电失败后延迟断开上报的同步原语在此一次性初始化：Port0DiscLock 为叶级自旋锁，Port0DiscEvent
  // 用于唤醒热插拔线程，Port0DiscIdleEvent 初值为置位（当前无在途工作项），消除延迟初始化与多处判空分支。
  KeInitializeSpinLock(&Disp->Port0Disc.Port0DiscLock);
  KeInitializeEvent(&Disp->Port0Disc.Port0DiscEvent, NotificationEvent, FALSE);
  KeInitializeEvent(&Disp->Port0Disc.Port0DiscIdleEvent, NotificationEvent, TRUE);
  // 连接变化队列与它的事件在此一次性初始化（口径同上）：CchgLock 是叶级自旋锁，队列的编号与每目标记录由纯函数
  // RkgDispCalcCchgInit 清成"空、编号从 1 起、都没报过"；HpdPollEvent 是系统经 POLLONE/POLLALL 要求轮询时唤醒
  // 热插拔线程的事件（NotificationEvent，未置位）。挂不挂取自 DriverEntry 的结论，之后只读。
  KeInitializeSpinLock(&Disp->ConnChg.CchgLock);
  KeInitializeSpinLock(&Disp->Pwr.PwrWorkLock);
  KeInitializeEvent(&Disp->ConnChg.HpdPollEvent, NotificationEvent, FALSE);
  RkgDispCalcCchgInit(&Disp->ConnChg.Cchg);
  Disp->ConnChg.CchgHooked = RkgDispConnChangeHooked();

  // 新表时显示窗口改取 GPU0 _CRS 的资源（VOP2、HDMI0/1、PHY0/1）。先恢复固定地址，再按资源覆盖，
  // 这样同一上下文重建（StopDevice 后再 StartDevice）不会沿用上一次的值；旧表 RkgDispWinResCount = 0。
  RkgDispPortHw[RKG_DISP_PORT0].HdmiPa = RKG_DISP_HDMI0_PHYS;
  RkgDispPortHw[RKG_DISP_PORT0].PhyPa = RKG_DISP_PHY0_PHYS;
  RkgDispPortHw[RKG_DISP_PORT1].HdmiPa = 0xFDEA0000ull;
  RkgDispPortHw[RKG_DISP_PORT1].PhyPa = 0xFED70000ull;
  if (RkgDispWinResCount != 0) {
    Vop2Pa = RkgDispWinResPa[RKG_DISP_RES_WIN_VOP2];
    Vop2Len = RkgDispWinResLen[RKG_DISP_RES_WIN_VOP2];
    RkgDispPortHw[RKG_DISP_PORT0].PhyPa = RkgDispWinResPa[RKG_DISP_RES_WIN_PHY0];
    RkgDispPortHw[RKG_DISP_PORT1].PhyPa = RkgDispWinResPa[RKG_DISP_RES_WIN_PHY1];
    RkgDispPortHw[RKG_DISP_PORT1].HdmiPa = RkgDispWinResPa[RKG_DISP_RES_WIN_HDMI1];
    RkgDispPortHw[RKG_DISP_PORT0].HdmiPa = RkgDispWinResPa[RKG_DISP_RES_WIN_HDMI0];
    if (RkgDispWinResGamma != 0) {               // 新表第 7 块是 Gamma 窗口
      GammaPa = RkgDispWinResPa[RKG_DISP_RES_WIN_GAMMA];
      GammaLen = RkgDispWinResLen[RKG_DISP_RES_WIN_GAMMA];
      GammaSource = "ACPI resource list";
    }
  }
  Disp->Vop2 = RkgDispMapPhys(Vop2Pa, Vop2Len);
  if (Disp->Vop2 == NULL) {
    GpuLog('W', "disp: cannot map VOP2 at %016llx (%u bytes): display disabled", Vop2Pa, Vop2Len);
    ExFreePoolWithTag(Disp, RKG_DISP_POOL_TAG);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  Disp->Vop2Len = Vop2Len;
  // Gamma 窗口。映射失败只关颜色功能：Gamma 保持 NULL，后续装表层据此拒绝，显示其余部分正常。
  Disp->Gamma = RkgDispMapPhys(GammaPa, GammaLen);
  if (Disp->Gamma == NULL) {
    GpuLog('W', "disp: cannot map the gamma LUT at %016llx (%u bytes, %s): color features disabled", GammaPa, GammaLen,
           GammaSource);
  } else {
    Disp->GammaLen = GammaLen;
    GpuLog('I', "disp: gamma LUT window mapped at %016llx (%u bytes, %s)", GammaPa, GammaLen, GammaSource);
  }

  // vop_mmu（VOP2 的 IOMMU）的寄存器窗口：device.c 已把识别结果交给 RkgVopMmuSetWindow，这里按它建映射（缺块或
  // 长度不足 0x200 时按固定地址 0xFDD97E00 自映射并写 'W'）。现在只读不写：接管与停机交回各探测一次（下面的
  // RkgDispStart / RkgDispStop），映射失败时探测静默关闭，显示与其余功能照常。解除映射在 RkgDispDestroy。
  RkgVopMmuCreate();

  // 固件把全部显示接口接在 VP2；它若点亮过 DP0，DSP_IF_EN 的 bit0 为 1、bit13:12 是选中的视频端口
  // （2 = VP2），DP0 会复制第一个口的画面，VP2 的换模式也会改 DP0 的时序。清掉 bit0 并提交那个视频端口：接口位是影子
  // 寄存器，随该口的 CFG_DONE 生效，而固件正点着它，提交位会被取走。DpPort 为 0 时同样清——DP0 不应复制第一个口。
  // 这是接管之前唯一一次写共享寄存器：显示线程、DDI 与 DP 控制器都还没开始，别的字段一位不动（写入值是读回值只清 bit0）。
  if (Disp->Vop2 != NULL) {
    uint32_t IfEn = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
    uint32_t NewIfEn = IfEn;
    uint32_t CfgDone = 0u;

    if (RkgDispCalcFwDpIfClear(IfEn, &NewIfEn, &CfgDone) != 0u) {
      RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_DSP_IF_EN, NewIfEn);
      RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, CfgDone);
      GpuLog('W', "disp: dsp_if_en 0x%08lx -> 0x%08lx: the firmware had dp0 enabled on vp%lu, bit0 is cleared and "
             "that video port is committed (cfg_done 0x%08lx), readback 0x%08lx",
             IfEn, NewIfEn, (IfEn >> 12u) & 0x3u, CfgDone,
             (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN));
    }
  }

  // 目标 2：DP0 控制器的寄存器窗口。_CRS 里有这一块（0xFDE50000/0x4000）时映射它，连同 CRU 与 PMU1 交给 DP
  // 控制器（RkgDpInit、RkgDpAttach）。CRU 在建立显示上下文时映射一页：DP 上电要写 GATE_CON55/56、CLKSEL_CON117 与
  // SOFTRST_CON56，最后用到 +0xAE0，一页够；PMU1 用常开域已有的映射（0x1000，盖住 +0x294）。缺窗口、长度不足或
  // 映射失败都不失败：目标 2 保持断开，两个 HDMI 口照常。解映射在 RkgDispDestroy。
  RkgDpInit(&Disp->DpTgt.Dp);
  if (RkgDispDpWin.Have == 0) {
    if (RkgDispDpWin.ShortIndex != RKG_DISP_DP_WIN_NONE) {
      GpuLog('W', "disp.dp: dp0 window %016llx is 0x%x bytes (resource %u), want 0x%x: not mapped, target 2 stays "
             "disconnected", RKG_DISP_DP_WIN_PHYS, RkgDispDpWin.ShortLen, RkgDispDpWin.ShortIndex + 1,
             RKG_DISP_DP_WIN_LEN);
    } else {
      GpuLog('I', "disp.dp: dp0 window not in _CRS, target 2 stays disconnected");
    }
  } else {
    volatile UCHAR *DpRegs;

    DpRegs = (volatile UCHAR *)RkgDispMapPhys(RkgDispDpWin.Pa, RkgDispDpWin.Len);
    if (DpRegs == NULL) {
      GpuLog('W', "disp.dp: cannot map the dp0 window at %016llx/0x%x: target 2 stays disconnected", RkgDispDpWin.Pa,
             RkgDispDpWin.Len);
    } else {
      Disp->Cru = RkgDispMapPhys(RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN);
      Disp->CruLen = (Disp->Cru != NULL) ? RKG_DISP_GRF_WIN_LEN : 0;
      if (Disp->Cru == NULL) {
        MmUnmapIoSpace((PVOID)DpRegs, RkgDispDpWin.Len);
        GpuLog('W', "disp.dp: cannot map the cru window at %016llx/0x%x: dp0 window %016llx/0x%x unmapped, target 2 "
               "stays disconnected", RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN, RkgDispDpWin.Pa, RkgDispDpWin.Len);
      } else if (Dev->Pmu == NULL) {
        MmUnmapIoSpace((PVOID)DpRegs, RkgDispDpWin.Len);
        GpuLog('W', "disp.dp: the pmu1 window is not mapped (the dp0 controller needs offsets up to +0x294): dp0 "
               "window %016llx/0x%x unmapped, target 2 stays disconnected", RkgDispDpWin.Pa, RkgDispDpWin.Len);
      } else {
        RkgDpAttach(&Disp->DpTgt.Dp, DpRegs, RkgDispDpWin.Len, (volatile UCHAR *)Disp->Cru, (volatile UCHAR *)Dev->Pmu);
        GpuLog('I', "disp.dp: dp0 window mapped at %016llx/0x%x: dp controller attached (cru and pmu1 windows passed)",
               RkgDispDpWin.Pa, RkgDispDpWin.Len);
      }
    }
  }

  Dev->Disp = Disp;
  // 色彩变换开关为 1 时分配两个口的 3D 表缓冲，并把 3D 表控制寄存器清成关闭。放在 RkgDispStart 之前：第一个口的
  // 快照随后读到关闭值，整组写回时表一定关着。分配失败只让这个口不可用，不影响显示其余部分。
  (VOID)RkgDispCtmCreate(Disp);
  // 翻页诊断（DriverEntry 读的 Parameters\FlipTrace；见 RkgDispWantedAtLoad）。开时才分配两份
  // 无锁记录（环形 40 KiB + 转变表 2 KiB），每源的上一个分类初始化成 NONE；失败只降级（环形保持 NULL，
  // 翻页路径一笔不写），不停显示。
  if (InterlockedCompareExchange(&RkgDispFlipTraceEnable, 0, 0) != 0) {
    Disp->Flip.FlipTrace = (PRKG_DISP_FLIP_TRACE_ENTRY)ExAllocatePool2(
      POOL_FLAG_NON_PAGED, sizeof(RKG_DISP_FLIP_TRACE_ENTRY) * RKG_DISP_FLIP_TRACE_N, RKG_DISP_POOL_TAG);
    Disp->Flip.FlipTrans = (PRKG_DISP_FLIP_TRANS)ExAllocatePool2(
      POOL_FLAG_NON_PAGED, sizeof(RKG_DISP_FLIP_TRANS) * RKG_DISP_FLIP_TRANS_N, RKG_DISP_POOL_TAG);
    for (i = 0; i < RKG_DISP_SRC_COUNT; i++) {
      InterlockedExchange(&Disp->Flip.FlipLastClass[i], (LONG)RKG_DISP_FLIP_CLASS_NONE);
    }
    if (Disp->Flip.FlipTrace == NULL || Disp->Flip.FlipTrans == NULL) {
      GpuLog('W', "disp: cannot allocate the flip trace ring (%u + %u entries): flip trace off",
             (ULONG)RKG_DISP_FLIP_TRACE_N, (ULONG)RKG_DISP_FLIP_TRANS_N);
      if (Disp->Flip.FlipTrace != NULL) {
        ExFreePoolWithTag(Disp->Flip.FlipTrace, RKG_DISP_POOL_TAG);
        Disp->Flip.FlipTrace = NULL;
      }
      if (Disp->Flip.FlipTrans != NULL) {
        ExFreePoolWithTag(Disp->Flip.FlipTrans, RKG_DISP_POOL_TAG);
        Disp->Flip.FlipTrans = NULL;
      }
    } else {
      GpuLog('I', "disp: flip trace ring ready (%u entries, %u transitions)",
             (ULONG)RKG_DISP_FLIP_TRACE_N, (ULONG)RKG_DISP_FLIP_TRANS_N);
    }
  }
  GpuLog('I', "disp: context created: GpuDisplay %lu, Vop2Irq %lu, VOP2 mapped at %016llx (%u bytes, %s)", Disp->GpuDisplay,
         Disp->Vop2Irq, Vop2Pa, Vop2Len,
         (RkgDispWinResCount != 0) ? "ACPI resource list" : "fixed addresses");

  if (Disp->GpuDisplay != 0) {
    GpuLog('I', "disp: Hdmi1Port %lu (%s): PortMask 0x%lx, port 1 %s", Disp->Hdmi1Port,
           (FromRegistry != 0) ? "registry" : "default", Disp->PortMask,
           (Disp->Hdmi1Port != 0) ? "reported" : "not reported");
    // 第三个目标的开关：取值、来源与结论。为 1 时写清报了哪几项；为 0 时写清退回两个 HDMI 口。目标 2 的接上与否
    // 由子设备查询按 Tgt[2].Connected 报，与这个开关无关。
    GpuLog('I', "disp: DpPort %lu (%s): %s", Disp->DpPort, (DpPortFromRegistry != 0) ? "registry" : "default",
           (Disp->DpPort != 0) ? "target 2 (displayport) and source 2 are reported; the connection state comes from the "
                                 "connector state"
                               : "target 2 and source 2 are not reported, as if there were only the two hdmi ports");
    GpuLog('I', "disp: HwCursor %lu (%s): %s", Disp->HwCursor,
           (CursorFromRegistry != 0) ? "registry" : "default",
           (Disp->HwCursor != 0) ? "cursor layer on port 0 after the takeover" : "no cursor layer");
    GpuLog('I', "disp: GammaLut %lu (%s): %s", Disp->GammaLut,
           (GammaFromRegistry != 0) ? "registry" : "default",
           (Disp->GammaLut != 0) ? "gamma tables are installed" : "no gamma table (color install disabled)");
    // 启动日志写 DeepColor 的取值与来源。开关为 0 时两个口都保持 8 位，日志写明关掉的是 10 位输出。
    // HdrCaps 的有效值为 1 时开关仍按注册表的 0 算，另写一行说明 HDR 输出的线路：目标模式不报 RGB 10 位，系统
    // 打开 HDR 时选 RGB 8 位，10 位扫描经抖动降到 8 位（与码率容不下 10 位的 4K60 同一条路）。
    if (Disp->DeepColor == 0) {
      GpuLog('I', "disp: DeepColor 0 (%s): 10-bit output is off, both ports stay at 8 bit at lightup and mode set and "
             "the target modes do not report rgb 10 bit", (DeepColorFromRegistry != 0) ? "registry" : "default");
      if (Disp->Output.HdrCaps == 1) {
        GpuLog('I', "disp: DeepColor 0 (%s) with HdrCaps 1: hdr output keeps an 8-bit wire, a 10-bit scan is dithered",
               (DeepColorFromRegistry != 0) ? "registry" : "default");
      }
    } else {
      GpuLog('I', "disp: DeepColor %lu (%s): the per-port output depth comes from the deep color policy at lightup and "
             "mode set; 10 bit needs the switch, the monitor's dc_30bit and a 10-bit rate within the limits",
             Disp->DeepColor, (DeepColorFromRegistry != 0) ? "registry" : "default");
    }
  }
  // 映射好 VOP2 之后不在这里接管第一个口：StartDevice 先让 GPU 上电、引擎就绪，再调 RkgDispStart 做接管（GPU 从上电到
  // READY 约 40 ms，接管要 60～70 ms，先上电让引擎在 StartDevice 开始后几十毫秒内就绪；普查 2.4 节的目标读数）。
  // Mpo 的池、门槛与 3D 表使能三个启动项也都在接管之后由 RkgDispStart 做（池与使能项要读接管快照），这里只记两个开关的来源。
  Disp->Port0.Port0PowerOffSrc = PowerOffFromRegistry;
  return STATUS_SUCCESS;
}

// 读本次开机的 SystemStartOptions（启动项的 loadoptions 由内核放进这里）。读不到时 *Chars = 0。
static NTSTATUS
RkgDispReadStartOptions (_Out_ PULONG Chars)
{
  UNICODE_STRING    Path;
  UNICODE_STRING    Out;
  OBJECT_ATTRIBUTES Oa;
  HANDLE            Key = NULL;
  NTSTATUS          St;

  *Chars = 0;
  RtlInitUnicodeString(&Path, RKG_DISP_REG_START_OPTIONS_KEY);
  InitializeObjectAttributes(&Oa, &Path, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
  St = ZwOpenKey(&Key, KEY_QUERY_VALUE, &Oa);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  St = GpuRegQueryString(Key, RKG_DISP_REG_START_OPTIONS, RkgDispStartOptions, sizeof(RkgDispStartOptions), &Out);
  ZwClose(Key);
  if (NT_SUCCESS(St)) {
    *Chars = Out.Length / sizeof(WCHAR);
  }
  return St;
}

// DriverEntry 在 GpuLogInit 之后调，决定挂不挂显示 DDI。只读注册表，不建上下文、不碰硬件。
// 参数开关经 RkgDispReadParam（GpuRegQueryULongSwitch）先读持久状态键、再读参数键，两个键由系统按 GpuLogInit
// 记下的驱动对象定位，这里不用 RegistryPath；SystemStartOptions 仍按自己的绝对路径读。
// 本次开机的 SystemStartOptions 带 RKG_DISP_BOOT_MARKER 时按 GpuDisplay = 1 走（只管这一次开机，
// 由启动项的 bootsequence 保证）；没有标记时取 Parameters\GpuDisplay。结果记进
// RkgDispLoadGpuDisplay，StartDevice 经 RkgDispGpuDisplayAtLoad 取。开关从哪里来记一行日志。
// 注册表没有这个值时缺省 1（长期 GPU 显示）；写 0 仍关掉显示功能（排查用）。
_Use_decl_annotations_
BOOLEAN
RkgDispWantedAtLoad (PCUNICODE_STRING RegistryPath)
{
#if defined(RKG_MCDM) && RKG_MCDM
  // 只计算（MCDM）变体不提供显示 DDI（mcdm-implementation-guidelines 的 Prohibited functions）：开关一律按 0，
  // StartDevice 取同一个值，不建显示上下文
  UNREFERENCED_PARAMETER(RegistryPath);
  RkgDispLoadGpuDisplay = 0;
  GpuLog('I', "disp: MCDM variant: display DDIs are not provided (Parameters\\GpuDisplay and the boot option are ignored)");
  return FALSE;
#else
  ULONG    RegVal = 1;
  NTSTATUS RegSt;
  BOOLEAN  RegSet;
  ULONG    Chars = 0;
  uint32_t FromBoot = 0;
  NTSTATUS OptSt;

  UNREFERENCED_PARAMETER(RegistryPath);
  RegSt = RkgDispReadParam(RKG_DISP_REG_GPU_DISPLAY, &RegVal);
  RegSet = NT_SUCCESS(RegSt) ? TRUE : FALSE;
  if (!RegSet) {
    RegVal = 1;                                // 没写或读不出时按缺省 1
  }
  OptSt = RkgDispReadStartOptions(&Chars);
  RkgDispLoadGpuDisplay = RkgDispCalcSwitchAtLoad((const uint16_t *)RkgDispStartOptions, Chars, RKG_DISP_BOOT_MARKER,
                                                  RegVal, &FromBoot);
  if (FromBoot != 0) {
    if (RegSet) {
      GpuLog('I', "disp: GpuDisplay 1 from the boot option %s in SystemStartOptions (this boot only; Parameters\\GpuDisplay %lu)",
             RKG_DISP_BOOT_MARKER, RegVal);
    } else if (RegSt == STATUS_OBJECT_NAME_NOT_FOUND) {
      GpuLog('I', "disp: GpuDisplay 1 from the boot option %s in SystemStartOptions (this boot only; Parameters\\GpuDisplay unset)",
             RKG_DISP_BOOT_MARKER);
    } else {
      GpuLog('W', "disp: GpuDisplay 1 from the boot option %s in SystemStartOptions (this boot only; Parameters\\GpuDisplay read failed, 0x%08x)",
             RKG_DISP_BOOT_MARKER, RegSt);
    }
  } else if (RegSet) {
    GpuLog('I', "disp: GpuDisplay %lu from Parameters\\GpuDisplay (persistent switch; no %s boot option)",
           RkgDispLoadGpuDisplay, RKG_DISP_BOOT_MARKER);
  } else if (RegSt == STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('I', "disp: GpuDisplay 1 by default (Parameters\\GpuDisplay unset; write 0 for the render-only path)");
  } else {
    GpuLog('W', "disp: GpuDisplay 1 by default (Parameters\\GpuDisplay read failed, 0x%08x; write 0 for the render-only path)",
           RegSt);
  }
  if (!NT_SUCCESS(OptSt) && OptSt != STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('W', "disp: SystemStartOptions not readable (0x%08x): the %s boot option was not checked", OptSt,
           RKG_DISP_BOOT_MARKER);
  }
  // 翻页诊断开关 Parameters\FlipTrace（0 = 关，非 0 = 开）。同一次读 Parameters 顺带取走，
  // RkgDispCreate 按它决定分不分配诊断环形；开时记一行（缺省不开，缺省路径日志不变）。
  {
    ULONG    DiagVal = 0;
    NTSTATUS Q = RkgDispReadParam(RKG_DISP_REG_FLIP_TRACE, &DiagVal);

    if (!NT_SUCCESS(Q) && Q != STATUS_OBJECT_NAME_NOT_FOUND) {
      GpuLog('W', "disp: Parameters\\FlipTrace read failed (0x%08x): flip trace stays off", Q);
    }
    InterlockedExchange(&RkgDispFlipTraceEnable, (DiagVal != 0) ? 1 : 0);
    if (DiagVal != 0) {
      GpuLog('I', "disp: flip trace on (Parameters\\FlipTrace %lu): every flip DDI call is recorded and dumped at stop "
             "device; class transitions are logged live", DiagVal);
    }
  }
  return (RkgDispLoadGpuDisplay != 0);
#endif
}

// DriverEntry 在 RkgDispWantedAtLoad 之后读 Parameters\SetTimings，返回开关值（0 或 1）并记进
// RkgDispLoadSetTimings。只读注册表、不建上下文、不碰硬件。没写时取缺省 RKG_DISP_DEF_SET_TIMINGS；写了时非 0
// 记 1（RkgDispCalcDisplaySwitch）；键打不开或类型不是 REG_DWORD 时记一行 W 并取缺省。*FromRegistry = 1 表示
// 值写在注册表里。挂与不挂各一行的启动日志由 ddi.c 在显示段里写（显示 DDI 没挂时新接口也不会被挂上）。
_Use_decl_annotations_
ULONG
RkgDispSetTimingsWantedAtLoad (PCUNICODE_STRING RegistryPath, PULONG FromRegistry)
{
  ULONG    Val = 0;
  NTSTATUS St;

  UNREFERENCED_PARAMETER(RegistryPath);
  *FromRegistry = 0;
  St = RkgDispReadParam(RKG_DISP_REG_SET_TIMINGS, &Val);
  if (NT_SUCCESS(St)) {
    *FromRegistry = 1;
  } else if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('W', "disp: Parameters\\SetTimings read failed (0x%08x): using the default %lu", St,
           (ULONG)RKG_DISP_DEF_SET_TIMINGS);
  }
  RkgDispLoadSetTimings = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, *FromRegistry, Val);
  return RkgDispLoadSetTimings;
}

// DriverEntry 记下的 SetTimings 取值（见 RkgDispLoadSetTimings）。
ULONG
RkgDispSetTimingsAtLoad (VOID)
{
  return RkgDispLoadSetTimings;
}

// DriverEntry 在读 SetTimings 之后读 Parameters\ConnChange，返回开关值（0 或 1）并记进 RkgDispLoadConnChange。
// 只读注册表、不建上下文、不碰硬件。没写时取缺省 RKG_DISP_DEF_CONN_CHANGE（1）；写了时非 0 记 1
// （RkgDispCalcDisplaySwitch）；键打不开或类型不是 REG_DWORD 时记一行 W 并取缺省。*FromRegistry = 1 表示值写在
// 注册表里。挂与不挂各一行的启动日志由 ddi.c 在显示段里写（显示 DDI 没挂时两个槽位也都留空）。
_Use_decl_annotations_
ULONG
RkgDispConnChangeWantedAtLoad (PCUNICODE_STRING RegistryPath, PULONG FromRegistry)
{
  ULONG    Val = 0;
  NTSTATUS St;

  UNREFERENCED_PARAMETER(RegistryPath);
  *FromRegistry = 0;
  St = RkgDispReadParam(RKG_DISP_REG_CONN_CHANGE, &Val);
  if (NT_SUCCESS(St)) {
    *FromRegistry = 1;
  } else if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('W', "disp: Parameters\\ConnChange read failed (0x%08x): using the default %lu", St,
           (ULONG)RKG_DISP_DEF_CONN_CHANGE);
  }
  RkgDispLoadConnChange = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_CONN_CHANGE, *FromRegistry, Val);
  return RkgDispLoadConnChange;
}

// ddi.c 在显示段里写入两个连接变化槽位的挂接结论（RkgDispCalcConnChangeHook 的结果）。DriverEntry 之后不再写。
_Use_decl_annotations_
VOID
RkgDispConnChangeSetHooked (ULONG Hooked)
{
  RkgDispLoadConnChangeHooked = (Hooked != 0u) ? TRUE : FALSE;
}

// 两个连接变化槽位挂没挂（RkgDispCreate 抄进上下文的 CchgHooked）。
ULONG
RkgDispConnChangeHooked (VOID)
{
  return (RkgDispLoadConnChangeHooked != FALSE) ? 1u : 0u;
}

// DriverEntry 在 RkgDispWantedAtLoad 之后读 Parameters\PostComp，按纯函数 RkgDispCalcMpoPostCompSwitch 定有效值并
// 记进 RkgDispLoadPostComp，回这份结果。只读注册表、不建上下文、不碰硬件。显示 DDI 没挂时不读、不写日志。
// 子设备号取 RkgDispCalcChildTable 在两个口都上报时的整张表：DriverEntry 时还不知道 PortMask，按全部可能上报的
// 子设备核对，结论对任何 PortMask 都成立。
// 日志：一行写原值、来源、有效值与三处对外行为；开关为 1 而被按 0 处理时另写一行原因（对象、字段与取值）；
// 值读不出来（键打不开或类型不是 REG_DWORD）时另写一行并取缺省。
_Use_decl_annotations_
const RKG_DISP_MPO_POSTCOMP_SWITCH *
RkgDispPostCompWantedAtLoad (PCUNICODE_STRING RegistryPath)
{
  RKG_DISP_CHILD_DESC           Table[RKG_DISP_TGT_COUNT];
  uint32_t                      Uids[RKG_DISP_TGT_COUNT];
  RKG_DISP_MPO_POSTCOMP_SWITCH *S = &RkgDispLoadPostComp;
  ULONG                         Val = 0;
  ULONG                         FromRegistry = 0;
  ULONG                         Got;
  ULONG                         i;
  NTSTATUS                      St;

  UNREFERENCED_PARAMETER(RegistryPath);
  RtlZeroMemory(S, sizeof(*S));
  if (RkgDispLoadGpuDisplay == 0) {
    return S;
  }
  St = RkgDispReadParam(RKG_DISP_REG_POST_COMP, &Val);
  if (NT_SUCCESS(St)) {
    FromRegistry = 1;
  } else if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
    GpuLog('W', "disp: Parameters\\PostComp read failed (0x%08x): using the default %lu", St,
           (ULONG)RKG_DISP_DEF_POST_COMP);
  }
  RtlZeroMemory(Table, sizeof(Table));
  Got = RkgDispCalcChildTable(RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1), Table,
                              RKG_DISP_TGT_COUNT);
  if (Got > RKG_DISP_TGT_COUNT) {
    Got = RKG_DISP_TGT_COUNT;
  }
  for (i = 0; i < Got; i++) {
    Uids[i] = Table[i].Uid;
  }
  (VOID)RkgDispCalcMpoPostCompSwitch((uint32_t)FromRegistry, (uint32_t)Val, (uint32_t)RkgDispLoadGpuDisplay, Uids,
                                     (uint32_t)Got, S);
  GpuLog('I', "disp: PostComp %lu (%s), effective %lu (%s): VirtualModeSupport %lu in the display driver caps "
         "extension, DxgkDdiGetPostCompositionCaps %s, post composition MaxStretchFactor %lu/1000, MaxShrinkFactor "
         "%lu/1000; %lu video output child(ren) checked",
         (ULONG)S->Raw, (FromRegistry != 0) ? "registry" : "default", (ULONG)S->Effective,
         RkgDispCalcMpoPostCompWhyName(S->Why), (ULONG)S->VirtualMode, (S->InstallDdi != 0u) ? "hooked" : "not hooked",
         (ULONG)RkgDispCalcMpoFactorMilli(S->MaxStretchBits), (ULONG)RkgDispCalcMpoFactorMilli(S->MaxShrinkBits), Got);
  if (S->Why == RKG_DISP_MPO_PC_CHILD_UID) {
    GpuLog('W', "disp: PostComp %lu (%s) ignored, treated as 0: video output child %lu of %lu has ChildUid 0x%08lx, "
           "ChildUid & 0x%08lx = 0x%08lx is not 0; the system fails the adapter start with 0xC0000059 when "
           "VirtualModeSupport is declared with such a child",
           (ULONG)S->Raw, (FromRegistry != 0) ? "registry" : "default", (ULONG)S->BadIndex, Got, (ULONG)S->BadUid,
           (ULONG)RKG_DISP_MPO_PC_UID_HIGH_MASK, (ULONG)(S->BadUid & RKG_DISP_MPO_PC_UID_HIGH_MASK));
  } else if (S->Why == RKG_DISP_MPO_PC_NO_CHILD) {
    GpuLog('W', "disp: PostComp %lu (%s) ignored, treated as 0: the child table has %lu video output child(ren), so "
           "ChildUid cannot be checked", (ULONG)S->Raw, (FromRegistry != 0) ? "registry" : "default", Got);
  }
  return S;
}

// DriverEntry 记下的 PostComp 判定结果（见 RkgDispLoadPostComp）。
const RKG_DISP_MPO_POSTCOMP_SWITCH *
RkgDispPostCompAtLoad (VOID)
{
  return &RkgDispLoadPostComp;
}

// StartDevice 取 DriverEntry 记下的 GpuDisplay（见 RkgDispLoadGpuDisplay）。
ULONG
RkgDispGpuDisplayAtLoad (VOID)
{
  return RkgDispLoadGpuDisplay;
}

// StartDevice 报源数与子设备数。源数由纯函数 RkgDispCalcSourceCount 按 PortMask 与
// 第一个口的接管结果定：接管的扫描地址不可用且没有第二、第三个目标时报 0；含 bit1 时报 2；含 bit2 时报 3。
// 子设备数按 RkgDispCalcChildTable 与 QueryChildRelations 同口径，覆盖查询表里的全部潜在子设备（WDK 要求）。
// Disp == NULL / GpuDisplay = 0 时返回 0、0。
// 接管没成功（FwScanPa 读回不可用）且 PortMask 不含第二个口时不报源；含第二个口时照报 2 个源（源号 1 要在
// 报出的个数内），源 0 没有扫描地址。子设备数按 PortMask 报——QueryChildRelations 里 UID 0 恒有，两边口径一致。
// Hdmi1Port = 1（PortMask 含 bit1）时报 2 个源。第二个口用源号 1，报出的个数必须覆盖到它；
// 第二个口当下有没有接都报（拓扑由 VidPn 建，连接态由子设备接口回）。
// DP：DpPort = 1（PortMask 含 bit2）时报 3 个源，源 2 当下有没有路径都报，个数必须覆盖到源号 2。
_Use_decl_annotations_
VOID
RkgDispCounts (PGPU_DEVICE Dev, ULONG *Sources, ULONG *Children)
{
  if (Sources != NULL) {
    *Sources = 0;
  }
  if (Children != NULL) {
    *Children = 0;
  }
  if (Dev == NULL || Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    return;
  }
  // 报源的条件（非 0、< 4 GiB、页对齐）与 RkgDispStart 存值前用同一个判据函数复核。
  // FwScanPa 只由 Start 写；这里再核一次，读回不可用时不论值从哪来都不报源。
  if (Sources != NULL) {
    *Sources = RkgDispSourceCount(Dev->Disp);
  }
  if (Children != NULL) {
    *Children = RkgDispCalcChildTable(Dev->Disp->PortMask, NULL, 0);
  }
}

// =====================================================================================================================
// vop_mmu 分页的生命周期：接管时打开、停机交回时关闭
// =====================================================================================================================
// 接管的次序由 vopmmu.h 的 RkgVopMmuCalcTakeoverOrder 给出：读探（读 FwScanPa、快照与两组寄存器）→ 建表 →
//   （恒等不了时关第一个口桌面窗口）→ （有组的分页位或页错误位不为 0 时打开之前先强制复位）→ 打开两组分页 →
//   置认领标志 → 两组 INT_MASK 写 3 → 置就绪；之后才换桌面与叠光标（两者按 IOVA 写寄存器）。分页打开的那一刻
//   VOP2 读到的每个地址都在表里：第一个口扫的固件窗口有恒等表项，恒等不了时窗口已关、只出背景色。
// 停机交回的次序：现有各步把各口 MST 写回 FwScanPa 并确认 → 核对每个还开着的窗口都在恒等窗口里 → 两组 INT_MASK 写 0
//   → 经中断同步清认领标志 → 关闭分页 → 放蓝屏缓冲、页表页与驱动哑页。核对不通过或关闭失败时置 Dev->Leaked，表与
//   缓冲都不放（VOP2 可能还在按 IOVA 读，交回失败与光圈泄漏同一口径）。
// 接管的返回值告诉调用者桌面窗口能不能按 FwScanPa 重新打开。
// 接管回退关闭失败、交回核对不通过、关闭分页失败三种情形表与缓冲都不放，计数在 vopmmu.c（RkgVopMmuKeepTable），
// 停设备的汇总行按 RkgVopMmuLeakCount 读：表、页与缓冲都还不回来，计数不随设备重启清零。
#define RKG_DISP_IOMMU_NONE      0u   // 分页没打开（就绪为 0）：显示侧照旧写窗口
#define RKG_DISP_IOMMU_IDENTITY  1u   // 分页已打开且有恒等窗口：桌面可以换成 CLUSTER2（MST = FwScanPa）
#define RKG_DISP_IOMMU_CLOSED    2u   // 分页已打开但没有恒等窗口：桌面窗口已关，第一笔翻页按主表面重新打开

// 固件窗口的字节数：优先用快照里 ESMART2 的窗口（它描述的就是 FwScanPa 上那块画面），快照没取到几何时用回执的。
// 都取不到时返回 0（没有恒等窗口，接管先关桌面窗口）。PASSIVE。
static uint64_t
RkgDispIommuFwLen (PRKG_DISP Disp)
{
  uint32_t W = 0;
  uint32_t H = 0;
  uint32_t P = 0;

  if (RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0), &W, &H, &P) != 0u) {
    return (uint64_t)P * H;
  }
  W = (uint32_t)Disp->Post.AcquireInfo.Width;
  H = (uint32_t)Disp->Post.AcquireInfo.Height;
  P = (uint32_t)Disp->Post.AcquireInfo.Pitch;
  if (W == 0u || H == 0u || (uint64_t)P < (uint64_t)W * 4u) {
    return 0u;
  }
  return (uint64_t)P * H;
}

// 一个窗口现在开没开：按关窗口那两笔（Esmart 一笔、Cluster 两笔）的寄存器与掩码读回。返回 1 = 有一笔使能位是 1。
static uint32_t
RkgDispIommuWinOn (PRKG_DISP Disp, ULONG Window)
{
  RKG_DISP_WIN_WRITE En[2];
  uint32_t           N;
  uint32_t           I;

  N = RkgDispCalcPort0LayerEnWrite(Window, 0u, En, 2u);
  for (I = 0u; I < N && I < 2u; I++) {
    if ((RkgDispVop2ReadReg(Disp, En[I].Off) & En[I].Mask) != 0u) {
      return 1u;
    }
  }
  return 0u;
}

// 交回核对覆盖 VOP2 的 8 个图层窗口：两个口的桌面（ESMART2 或 CLUSTER2、ESMART0 或 CLUSTER1）、两个口的光标
// （ESMART3、ESMART1）、叠加（第一个口 CLUSTER3、第二个口 CLUSTER1）与 DP 目标的 CLUSTER0。CLUSTER1 在 DeskCluster
// bit1 时是第二个口的桌面，两种身份都要核。
// 叠加与光标窗口由前面的步骤关掉，但快照写回可能把它们按固件值重新打开，所以这里逐窗口读使能位与
// MST，而不是只信"已经关过"。
static const ULONG RkgDispIommuWinAll[] = {
  RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIN_CLUSTER1, RKG_DISP_WIN_ESMART0, RKG_DISP_WIN_ESMART1,
  RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_ESMART3
};

// 这个窗口所属的 VP 是不是"已确认不再取数"。只认已经确认的结果，不认刚写进去的 standby 位：
//   * DP 的 VP0：`RkgDispDpOutputStop` 不等帧结束回执，按"视频流已关且控制器已下电"判它不再取数（DSP_CTRL 的
//     standby 位只说明写过，不说明帧已经结束）；
//   * 第二个口的 VP1：`RkgDispPort1StandbySettle` 的结论（关之前就在待机、或等到 DSP_HOLD_VALID、或再关一次确认）；
//     没确认时照常核（写进 standby 位但没等到回执的 VP 可能还在扫最后几行）；
//   * 第一个口的 VP2：停止路径不把它停进待机（它继续扫固件帧缓冲），照常核。
static uint32_t
RkgDispIommuWinIdle (PRKG_DISP Disp, ULONG Window, BOOLEAN Vp1Confirmed)
{
  switch (Window) {
  case RKG_DISP_WIN_CLUSTER0:
    return (Disp->DpTgt.Dp.StreamOn == FALSE && Disp->DpTgt.Dp.Powered == FALSE) ? 1u : 0u;
  case RKG_DISP_WIN_CLUSTER1:
  case RKG_DISP_WIN_ESMART0:
  case RKG_DISP_WIN_ESMART1:
    return (Vp1Confirmed != FALSE) ? 1u : 0u;
  default:
    return 0u;
  }
}

// 接管：建表、恒等不了时关桌面窗口、打开两组分页、置认领标志与就绪。Regs 是接管时那一遍只读探测的读数（决定发不发
// 强制复位）。NoScan 是第一个口不出帧（RkgDispPort0NotScanning：DSP_CTRL 待机位、PHY0 不出像素时钟或接管时等不到提交位）：
// 不出帧时 CFG_DONE 不会自清，关窗口只写进影子寄存器、不等提交；VOP2 此时不读任何窗口的缓冲，打开分页不会读到没有
// 表项的地址。回 RKG_DISP_IOMMU_*。
// StartDevice 的 PASSIVE 上下文；此刻没有显示 DDI 并发调进来。
static uint32_t
RkgDispIommuTakeover (PGPU_DEVICE Dev, const RKG_VOPMMU_REGS *Regs, ULONG NoScan)
{
  PRKG_DISP       Disp;
  RKG_VOPMMU_PLAN Plan;
  RKG_VID_MMU_RUN Run;
  uint64_t        Len;
  uint64_t        DirPa;
  uint32_t        Force;
  uint32_t        Cfg = 0u;
  uint32_t        Res;
  BOOLEAN         Closed = FALSE;
  PCSTR           Why = NULL;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Regs == NULL || Disp->Post.FwScanPa == 0) {
    return RKG_DISP_IOMMU_NONE;
  }
  Len = RkgDispIommuFwLen(Disp);
  Res = RkgVopMmuTableBuild(RkgEng(Dev), Disp->Post.FwScanPa, Len);
  if (Res != RKG_VOPMMU_BUILD_OK) {
    if (Res == RKG_VOPMMU_BUILD_REFUSED) {
      // 上一次生命周期路径把表故意留下了（可能还有组按它读）：不建、不拆。就绪置 0；分页的硬件状态不明，
      // 这一台设备在重启前不再用光圈。
      RkgVopMmuSetReady(0);
      GpuLog('E', "vopmmu: takeover: the page table of an earlier life cycle was kept on purpose (a group may still be "
             "reading it); it is neither rebuilt nor torn down, ready is 0 and the aperture is unusable until the next "
             "boot (vop_mmu paging leaks %lu)", RkgVopMmuLeakCount());
    } else {
      GpuLog('E', "vopmmu: takeover: no page table for the firmware window 0x%016llx + 0x%llx (the snapshot window "
             "geometry is %s): paging stays off and the firmware picture stays; flips are refused, and the allocations "
             "that would be scanned out go to the implicit system memory segment", (ULONGLONG)Disp->Post.FwScanPa,
             (ULONGLONG)Len, (Len != 0u) ? "known" : "UNKNOWN (neither the esmart2 snapshot nor the receipt gave it)");
      RkgVopMmuTableTearDown(RkgEng(Dev));
    }
    return RKG_DISP_IOMMU_NONE;
  }
  if (RkgVopMmuTablePlan(&Plan) == 0u) {
    GpuLog('E', "vopmmu: takeover: the page table was built but its plan cannot be read back; the table is torn down "
           "and paging stays off: the firmware picture stays, flips are refused, and the allocations that would be "
           "scanned out go to the implicit system memory segment");
    RkgVopMmuTableTearDown(RkgEng(Dev));
    return RKG_DISP_IOMMU_NONE;
  }
  DirPa = RkgVopMmuTableDirPa();
  if (Plan.Identity == 0u) {
    // 固件窗口不能按 IOVA = 物理地址恒等映射：打开分页之前先关第一个口桌面窗口，那一笔之后 VOP2 只出背景色，不读
    // 任何缓冲；第一笔翻页按主表面（光圈 IOVA）把窗口重新打开。
    if (!RkgDispDeskClose(Disp, RKG_DISP_PORT0, (NoScan == 0) ? TRUE : FALSE, NULL, NULL, &Why)) {
      GpuLog('E', "vopmmu: takeover: the firmware window 0x%016llx + 0x%llx cannot be identity mapped and the port 0 "
             "desktop window %lu could not be closed (%s, port 0 not scanning %lu): no paging is opened, the firmware "
             "picture stays", (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)Len, Disp->Desk.DeskWin[RKG_DISP_PORT0],
             (Why != NULL) ? Why : "unknown step", NoScan);
      RkgVopMmuTableTearDown(RkgEng(Dev));
      return RKG_DISP_IOMMU_NONE;
    }
    Closed = TRUE;
  }
  Force = RkgVopMmuCalcForceReset(Regs->Status[0], Regs->DteAddr[0], Regs->Status[1], Regs->DteAddr[1]);
  Res = RkgVopMmuPagingOn(Force, RkgVopMmuCalcDirEnt(DirPa), &Run, &Cfg);
  if (Res != 0u) {
    RkgVopMmuIrqMask(0);                       // 打开表已写过 0；失败时确认两组都屏蔽，不留下半开的中断
    if (Res == RKG_VID_MMU_BROKEN) {
      // 已打开的一组回退关闭也失败：它还按这张表读，表与缓冲不能还（与交回失败同一口径）。此后同一设备不再建表：
      // 建表会释放还可能有组在读的页（见 RkgVopMmuKeepTable）。
      Dev->Leaked = TRUE;
      RkgVopMmuKeepTable();
      GpuLog('E', "vopmmu: takeover: paging on failed at grp%lu step %lu and the rollback close also failed "
             "(grp%lu step %lu): a group may still be paging on this table, so the page table is kept (leaked on "
             "purpose, vop_mmu paging leaks %lu); the display falls back to the firmware picture on the groups that "
             "are off, reboot required", Run.Group, (ULONG)Run.Seq.Step, Run.RollGroup, (ULONG)Run.Roll.Step,
             RkgVopMmuLeakCount());
    } else {
      GpuLog('E', "vopmmu: takeover: paging on failed (force reset %lu, directory %016llx, grp%lu step %lu): the page "
             "table is torn down, paging stays off, %s", Force, (ULONGLONG)DirPa, Run.Group, (ULONG)Run.Seq.Step,
             (Closed != FALSE) ? "the port 0 desktop window was closed for the identity mapping and the desktop switch "
                                  "that follows reopens it on the firmware buffer (the picture stays, paging is off)"
                               : "the firmware picture stays");
      RkgVopMmuTableTearDown(RkgEng(Dev));
    }
    return RKG_DISP_IOMMU_NONE;
  }
  RkgVopMmuIrqClaim(1);                        // 先置认领标志，再打开两组的中断屏蔽（同视频"屏蔽与标志的先后"）
  RkgVopMmuIrqMask(1);
  RkgVopMmuSetReady(1);
  GpuLog('I', "vopmmu: takeover: paging on (force reset %lu, directory %016llx), both groups int_mask 3, aperture "
         "0x%08llx..0x%08llx; firmware window 0x%016llx + 0x%llx %s, desktop window %s; the scan buffers move to the "
         "aperture from now on", Force, (ULONGLONG)DirPa, (ULONGLONG)Plan.ApertureBase,
         (ULONGLONG)(Plan.ApertureBase + Plan.ApertureSize), (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)Len,
         (Plan.Identity != 0u) ? "is identity mapped" : "cannot be identity mapped",
         (Closed != FALSE) ? "was closed before paging was opened" : "keeps scanning the firmware buffer");
  if (Cfg != 0u) {
    GpuLog('I', "vopmmu: takeover: the paging-enabled poll needed AUTO_GATING bit1 (mmu_cfg_mode) set to 1 (see the "
           "paging on line); paging is open");
  }
  return (Closed != FALSE) ? RKG_DISP_IOMMU_CLOSED : RKG_DISP_IOMMU_IDENTITY;
}

// ---- 扫描地址的三道防线：候选过滤、易失记录与停机清黑 ---------------------------------------------------------------
// BUGCHECK 0x1A (0x1233, 0x40001)：VP2 待机热重载之后 ESMART2 的 MST 读回可能是旧 VOP 光圈的 IOVA（Windows 管的一块
// RAM），停机清黑按 FwScanPa 映射并清零会把未锁定系统页写坏。扫描地址只能取固件帧缓冲：回执的 PhysicAddress、易失记录、
// 读回的 ESMART2 MST 三个候选都要先过 RkgDispCalcScanAddrUsable 与 RkgDispPaRamCheck（与 Windows 物理内存任意字节重叠
// 就拒绝）；全不满足时不接管（FwScanPa = 0），宁可没有显示源也不映射一块系统内存。
static volatile LONG RkgDispPaRamWarnIrql;
static volatile LONG RkgDispPaRamWarnNull;

// [Pa, Pa+Bytes) 与 Windows 管的物理内存有没有重叠（PASSIVE）。查询失败或不在 PASSIVE 时回 UNKNOWN（保守按重叠处理）
// 并写一次 W。命中时 *HitBase/*HitLen 给出命中的物理内存段；两个出参都可为空。MmGetPhysicalMemoryRanges 的表用
// ExFreePool 释放。
uint32_t
RkgDispPaRamCheck (uint64_t Pa, uint64_t Bytes, uint64_t *HitBase, uint64_t *HitLen)
{
  PPHYSICAL_MEMORY_RANGE Ram;
  ULONG                 I;
  uint32_t              Result = RKG_DISP_RAM_NO_OVERLAP;

  if (HitBase != NULL) {
    *HitBase = 0ull;
  }
  if (HitLen != NULL) {
    *HitLen = 0ull;
  }
  if (Bytes == 0ull) {
    return RKG_DISP_RAM_NO_OVERLAP;
  }
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    if (InterlockedIncrement(&RkgDispPaRamWarnIrql) == 1) {
      GpuLog('W', "disp: physical memory check for [0x%016llx, +0x%llx) skipped: not at PASSIVE level (IRQL %lu); the "
             "range is treated as Windows RAM and the candidate is rejected", (ULONGLONG)Pa, (ULONGLONG)Bytes,
             (ULONG)KeGetCurrentIrql());
    }
    return RKG_DISP_RAM_UNKNOWN;
  }
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    if (InterlockedIncrement(&RkgDispPaRamWarnNull) == 1) {
      GpuLog('W', "disp: physical memory check for [0x%016llx, +0x%llx) could not read the physical memory ranges "
             "(MmGetPhysicalMemoryRanges returned NULL); the range is treated as Windows RAM and the candidate is rejected",
             (ULONGLONG)Pa, (ULONGLONG)Bytes);
    }
    return RKG_DISP_RAM_UNKNOWN;
  }
  for (I = 0; Ram[I].BaseAddress.QuadPart != 0 || Ram[I].NumberOfBytes.QuadPart != 0; I++) {
    uint64_t Base = (uint64_t)Ram[I].BaseAddress.QuadPart;
    uint64_t Len = (uint64_t)Ram[I].NumberOfBytes.QuadPart;

    if (RkgDispCalcPaRangeOverlaps(Pa, Bytes, Base, Len) != 0u) {
      Result = RKG_DISP_RAM_OVERLAPS;
      if (HitBase != NULL) {
        *HitBase = Base;
      }
      if (HitLen != NULL) {
        *HitLen = Len;
      }
      break;
    }
  }
  ExFreePool(Ram);
  return Result;
}

// 候选地址被拒绝的一行 W：对象（候选名与地址）、命中的 RAM 段与原因。Ram 非 NO_OVERLAP 时写内存表结果，否则写可用性。
static VOID
RkgDispScanAddrReject (PCSTR What, uint64_t Pa, uint32_t Ram, uint64_t HitBase, uint64_t HitLen)
{
  if (Ram == RKG_DISP_RAM_OVERLAPS) {
    GpuLog('W', "disp: scan address candidate %s 0x%016llx rejected: overlaps Windows physical memory segment "
           "[0x%016llx, +0x%llx)", What, (ULONGLONG)Pa, (ULONGLONG)HitBase, (ULONGLONG)HitLen);
  } else if (Ram == RKG_DISP_RAM_UNKNOWN) {
    GpuLog('W', "disp: scan address candidate %s 0x%016llx rejected: Windows physical memory ranges unavailable "
           "(treated as RAM)", What, (ULONGLONG)Pa);
  } else {
    GpuLog('W', "disp: scan address candidate %s 0x%016llx rejected: not a usable scan address (need 0 < pa < 4 GiB, "
           "page aligned)", What, (ULONGLONG)Pa);
  }
}

// 选一个可用且不与 Windows 管的物理内存重叠的扫描地址并写 Disp->Post.FwScanPa 与源 0 的 PendingPa/ScanPa。顺序：
//   1. 回执的 PhysicAddress（真实 UEFI 帧缓冲）；
//   2. 易失记录（本次开机第一次验证通过的真固件帧缓冲，连同那一组几何）；
//   3. 读回的 ESMART2 MST；
// 三者都不可用、不在 4 GiB 内/未页对齐、或查物理内存表发现在 Windows 管的内存里时不接管：FwScanPa = 0，逐条写 W
// 说明候选地址、命中的 RAM 段与拒绝原因，返回 STATUS_UNSUCCESSFUL。PASSIVE。
_Use_decl_annotations_
NTSTATUS
RkgDispScanAddrTake (PGPU_DEVICE Dev, uint64_t Mst, ULONG Standby, PRKG_DISP_SCAN_TAKE Out)
{
  PRKG_DISP            Disp;
  RKG_DISP_SCAN_TAKE   Take;
  RKG_DISP_FWSCAN_REC  Rec;
  uint64_t             HitBase = 0ull;
  uint64_t             HitLen = 0ull;
  uint64_t             AcqPa;
  uint32_t             Ram;

  RtlZeroMemory(&Take, sizeof(Take));
  RtlZeroMemory(&Rec, sizeof(Rec));
  if (Out != NULL) {
    RtlZeroMemory(Out, sizeof(*Out));
  }
  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return STATUS_UNSUCCESSFUL;
  }

  // 1. 回执的 PhysicAddress：系统告诉我们的那一块 UEFI 帧缓冲，优先级最高。
  AcqPa = (uint64_t)Disp->Post.AcquireInfo.PhysicAddress.QuadPart;
  if (AcqPa != 0ull) {
    if (RkgDispCalcScanAddrUsable(AcqPa) == 0u) {
      RkgDispScanAddrReject("acquire", AcqPa, 0u, 0ull, 0ull);
    } else {
      Ram = RkgDispPaRamCheck(AcqPa, (uint64_t)PAGE_SIZE, &HitBase, &HitLen);
      if (Ram != RKG_DISP_RAM_NO_OVERLAP) {
        RkgDispScanAddrReject("acquire", AcqPa, Ram, HitBase, HitLen);
      } else {
        Take.Pa = AcqPa;
        Take.Source = RKG_DISP_SCAN_SRC_ACQUIRE;
        Take.Save = 1u;
      }
    }
  }

  // 2. 易失记录：读不到（子键/值不在、格式不对）时 RkgDispScanRecordLoad 用同一映像同一设备对象的内存副本兜底。
  if (Take.Source == RKG_DISP_SCAN_SRC_NONE && RkgDispScanRecordLoad(Dev, &Rec) != 0u) {
    if (RkgDispCalcScanAddrUsable(Rec.Pa) == 0u) {
      RkgDispScanAddrReject("stored", Rec.Pa, 0u, 0ull, 0ull);
    } else if (RkgDispCalcFwScanCompatible(&Rec, (uint32_t)Disp->Post.AcquireInfo.Width,
                                           (uint32_t)Disp->Post.AcquireInfo.Height,
                                           (uint32_t)Disp->Post.AcquireInfo.Pitch,
                                           (uint32_t)Disp->Post.AcquireInfo.ColorFormat) == 0u) {
      GpuLog('W', "disp: scan address candidate stored 0x%016llx rejected: the record geometry %ux%u pitch %u fmt %u "
             "does not match the current receipt %lux%lu pitch %lu fmt %lu", (ULONGLONG)Rec.Pa, Rec.Width, Rec.Height,
             Rec.Pitch, Rec.ColorFormat, (ULONG)Disp->Post.AcquireInfo.Width, (ULONG)Disp->Post.AcquireInfo.Height,
             (ULONG)Disp->Post.AcquireInfo.Pitch, (ULONG)Disp->Post.AcquireInfo.ColorFormat);
    } else {
      Ram = RkgDispPaRamCheck(Rec.Pa, (uint64_t)PAGE_SIZE, &HitBase, &HitLen);
      if (Ram != RKG_DISP_RAM_NO_OVERLAP) {
        RkgDispScanAddrReject("stored", Rec.Pa, Ram, HitBase, HitLen);
      } else {
        Take.Pa = Rec.Pa;
        Take.Source = RKG_DISP_SCAN_SRC_STORED;
        Take.Save = 0u;
        Take.Record = Rec;
        // 地址与几何配对使用：把当前回执几何固化成记录里的那一组（热重载后的 4K 活动时序不能当 1080p 固件缓冲尺寸，
        // 否则停机清黑会按活动时序算字节数写到缓冲之外）。
        Disp->Post.AcquireInfo.Width = Rec.Width;
        Disp->Post.AcquireInfo.Height = Rec.Height;
        Disp->Post.AcquireInfo.Pitch = Rec.Pitch;
        Disp->Post.AcquireInfo.ColorFormat = Rec.ColorFormat;
        Disp->Post.AcquireInfo.PhysicAddress.QuadPart = (LONGLONG)Rec.Pa;
        Disp->Post.AcquireStatus = STATUS_SUCCESS;
        // 记录优先于读回；但把读回本身被污染的事实也写出来（待机热重载后的 MST 可能是旧光圈的 IOVA）。
        if (Mst != 0ull) {
          if (RkgDispCalcScanAddrUsable(Mst) == 0u) {
            RkgDispScanAddrReject("esmart2 mst", Mst, 0u, 0ull, 0ull);
          } else {
            Ram = RkgDispPaRamCheck(Mst, (uint64_t)PAGE_SIZE, &HitBase, &HitLen);
            if (Ram != RKG_DISP_RAM_NO_OVERLAP) {
              RkgDispScanAddrReject("esmart2 mst", Mst, Ram, HitBase, HitLen);
            }
          }
        }
      }
    }
  }

  // 3. 读回的 ESMART2 MST：原来的唯一来源，最后一个候选。
  if (Take.Source == RKG_DISP_SCAN_SRC_NONE) {
    if (RkgDispCalcScanAddrUsable(Mst) == 0u) {
      if (Mst != 0ull) {
        RkgDispScanAddrReject("esmart2 mst", Mst, 0u, 0ull, 0ull);
      }
    } else {
      Ram = RkgDispPaRamCheck(Mst, (uint64_t)PAGE_SIZE, &HitBase, &HitLen);
      if (Ram != RKG_DISP_RAM_NO_OVERLAP) {
        RkgDispScanAddrReject("esmart2 mst", Mst, Ram, HitBase, HitLen);
      } else {
        Take.Pa = Mst;
        Take.Source = RKG_DISP_SCAN_SRC_MST;
        Take.Save = 1u;
      }
    }
  }

  if (Take.Source == RKG_DISP_SCAN_SRC_NONE || Take.Pa == 0ull) {
    Disp->Post.FwScanPa = 0ull;
    InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0);
    InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0);
    GpuLog('W', "disp: port 0 takeover skipped: no safe scan address (acquire 0x%016llx, stored 0x%016llx, esmart2 mst "
           "0x%016llx, vp2 standby %lu): every candidate was unusable, not backed by a receipt or record, or overlapped "
           "Windows physical memory; source 0 has no scan address; port 1, the hotplug thread and the audio status still "
           "start", (ULONGLONG)AcqPa, (ULONGLONG)Rec.Pa, (ULONGLONG)Mst, Standby);
    return STATUS_UNSUCCESSFUL;
  }
  Disp->Post.FwScanPa = Take.Pa;
  InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0);
  InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)Take.Pa);
  GpuLog('I', "disp: port 0 taken over: %s 0x%016llx recorded as the firmware scan address (vp2 standby %lu), source 0 "
         "starts there", RkgDispCalcScanSrcName(Take.Source), (ULONGLONG)Take.Pa, Standby);
  if (Out != NULL) {
    *Out = Take;
  }
  return STATUS_SUCCESS;
}

// ---- 接管与交还第一个口 -----------------------------------------------------------------------------------------------
// 挂钩位置：Create/Destroy 盖住三条路径——StartDevice 在映射 VOP2 之后调 RkgDispCreate，
// StopDevice 与 RemoveDevice 在屏蔽中断与解映射之前调 RkgDispDestroy。所以接管与交还放在这两个函数里。
// 不拿 Disp->Lock：此刻 dxgkrnl 不会并发调显示 DDI，而且调用者已持 GPU 的 CtlLock（两者的锁序禁止反序）。
// 只读 / 只经唯一写点：读走 RkgDispVop2ReadPort0，写回走 RkgDispSwitchScanBase → RkgDispSwitchDesk → RkgDispVop2Settle。

// 接管：只读 ESMART2 的 MST、VP2 的 DSP_CTRL 与四个时序寄存器。MST 可用时记为 FwScanPa 与源 0 的扫描地址初值；
// 不可用（0、≥ 4 GiB、非页对齐）时不接管第一个口，第二个口、热插拔线程与音频状态仍然启动；返回 STATUS_UNSUCCESSFUL。
// 时序读回存进 Disp->Post.Timing，VidPn 层按它填目标模式与监视器源模式的完整时序。
// 不设 GpuDisplay（只有 Vop2Irq）或没有映射时直接返回：不读写第一个口的任何寄存器。PASSIVE。
_Use_decl_annotations_
NTSTATUS
RkgDispStart (PGPU_DEVICE Dev)
{
  PRKG_DISP        Disp;
  RKG_VOPMMU_REGS  MmuRegs;
  RKG_DISP_SCAN_TAKE Take;
  ULONG64          Mst = 0;
  ULONG            DspCtrl = 0;
  ULONG            Standby;
  ULONG            Vp;
  ULONG            Iommu;
  BOOLEAN          Port1Ready = FALSE;
  NTSTATUS         Result = STATUS_SUCCESS;

  RtlZeroMemory(&MmuRegs, sizeof(MmuRegs));

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return STATUS_SUCCESS;                   // 两个开关都为 0：没有上下文，不碰第一个口、不记日志
  }
  if (Disp->GpuDisplay == 0 || Disp->Vop2 == NULL) {
    return STATUS_SUCCESS;
  }
  if ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) == 0) {
    return STATUS_SUCCESS;                   // 端口表里没有第一个口：不读
  }
  // 解除上一次停止留下的静默状态、登记音频回调，并把两个口的当前状态各发一次；本次启动结束时
  // 与每次状态变化再发第二个口的消息。
  RkgDispAudioStart(Disp);

  // 目标 2 与连接器驱动的绑定。PortMask 含 bit2 时登记设备接口的到达通知：连接器驱动在 D0 期间
  // 启用接口，接口到达后由 dispout_dpconn.c 打开设备、取接口表并登记事件回调（回调只置 DpWakeEvent）。绑定排在起
  // 热插拔线程之前，接口已经存在时第一次置位不会丢。失败不使 StartDevice 失败：目标 2 保持断开，两个 HDMI 口照常。
  // 驱动对象用 DriverEntry 交来的本驱动对象（RkgSetDriverObject）：IoRegisterPlugPlayNotification 要本驱动的
  // 驱动对象标识通知的归属，通知由本模块在 RkgDispStop 里注销。
  if ((Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0 && !Disp->DpTgt.DpConnStarted) {
    NTSTATUS ConnStatus;

    Disp->DpTgt.DpConnStarted = TRUE;            // RkgDpConnStart 先初始化自己的锁，失败时 RkgDpConnStop 仍可安全调
    ConnStatus = RkgDpConnStart(&Disp->DpTgt.DpConn, RkgDriverObject(), &Disp->DpTgt.DpWakeEvent, &Disp->DpTgt.Dp);
    if (!NT_SUCCESS(ConnStatus)) {
      GpuLog('W', RKG_DISP_LOG_HPD " target 2 connector binding failed (status 0x%08lx, driver object %p): target 2 "
             "stays disconnected, both hdmi ports are not affected", (ULONG)ConnStatus, (PVOID)RkgDriverObject());
    }
  }

  // 不管 Hdmi1Port 都只读核对一次第二个口的上电前提（电源域、hdmi1 与 PHY1 的时钟门、PHY1 复位、
  // HPD、接口位）。只读 CRU/PMU1/PMU1CRU/SYS_GRF/VOP_GRF 与 VOP2 主窗，不读 HDMI 控制器与 PHY 的窗口；
  // 失败只记一行日志、不影响第一个口的接管。点亮之前再调一次，不满足就不点亮。接上入口调的是同一个
  // 入口（RkgDispPort1Preflight），收尾与复检行为一致。
  Port1Ready = RkgDispPort1Preflight(Disp, NULL, 0, NULL);
  // 开机的连接态与后台接上交给热插拔线程（说明见下面第二个口那一段）：线程按这份前提结论记连接态。
  (VOID)InterlockedExchange(&Disp->Port1.Port1BootReady, (Port1Ready != FALSE) ? 1 : 0);

  // 先问系统要开机画面的信息，再读第一个口。回执只决定源 0 的初始模式，失败也继续接管（只降级）。
  RkgDispPostAcquire(Dev);

  // vop_mmu 的只读探测：此刻 VOP2 已由固件上电、时钟打开（下面的接管读数依赖同一前提），两组寄存器与 VOP2 的
  // SYS_CTRL_AXI_LUT_CTRL_IMD 各读一次，只读不写。行里是固件交接时的值；接管据这一遍决定发不发强制复位。
  // 窗口没映射时探测静默（建映射时已写过 'W'），MmuRegs 保持全 0。
  RkgVopMmuProbe('I', "takeover", RkgDispVop2ReadReg(Disp, RKG_VOPMMU_VOP2_AXI_LUT_CTRL), &MmuRegs);
  RkgDispVop2ReadPort0(Disp, &Mst, &DspCtrl);
  Standby = ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0) ? 1u : 0u;

  // 把固件设在 VP2 上的整组时序读下来（只读）。目标模式的频率与总尺寸按它填：驱动提供
  // ControlInterrupt 后，系统不再接受全 NOTSPECIFIED 的目标模式（STATUS_GRAPHICS_INVALID_FREQUENCY）。
  // 读不到（全 0）时 VidPn 层按 CEA-861 1920x1080@60 兜底，接管本身不受影响。
  Vp = RkgDispPortHw[RKG_DISP_PORT0].Vp;
  Disp->Post.Timing.HTotalHsEnd = RkgDispVpRead32(Disp, RKG_DISP_VOP2_VP_HTOTAL_HS_END(Vp));
  Disp->Post.Timing.HactStEnd = RkgDispVpRead32(Disp, RKG_DISP_VOP2_VP_HACT_ST_END(Vp));
  Disp->Post.Timing.VTotalVsEnd = RkgDispVpRead32(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp));
  Disp->Post.Timing.VactStEnd = RkgDispVpRead32(Disp, RKG_DISP_VOP2_VP_VACT_ST_END(Vp));
  Disp->Post.Timing.DspCtrl = DspCtrl;
  Disp->Post.Timing.Valid = 1;
  GpuLog('I', "disp: vp2 timing: htotal_hs_end 0x%08lx hact_st_end 0x%08lx vtotal_vs_end 0x%08lx vact_st_end 0x%08lx "
         "dsp_ctrl 0x%08lx (read only)", Disp->Post.Timing.HTotalHsEnd, Disp->Post.Timing.HactStEnd,
         Disp->Post.Timing.VTotalVsEnd, Disp->Post.Timing.VactStEnd, Disp->Post.Timing.DspCtrl);

  // 第一个口的只读快照。不管 FirstPortModeset 都取一次：回退与"停止时写回同值"的演练要一个基准，
  // 而取它只读寄存器、不需要任何开关。只读 VOP2 主窗、PHY0 与 HDMI0 的窗口，一行日志写出每项的值。
  RkgDispSnapshotPort0(Disp);
  // 快照取到之后清 3D 表控制项的两位使能（ColorTransform = 1 时快照里有这一项）：停止设备的整组写回按这份保存值写，
  // 清了两位之后表一定关闭。按快照项找，找不到（没有这一项）时一笔不动。
  RkgDispCtmSnapForceOff(Disp);
  // 记录启动接管时 VP2 是否实际在扫描出帧（待机或 PHY0 未输出像素时钟均无帧起点中断）；当 VP2 在待机且无固件像素时钟时
  // 同步置位 Port0LeftOff，防止可见性、光标、中断确认与翻页把未点亮的端口 0 视为正在扫描。
  // PHY0 快照没取全（UNREAD）而 DSP_CTRL 不带待机位时，先只发一次 VP2 的 CFG_DONE 并等它自清（RkgDispCalcPort0TakeoverProbe）：
  // 自清说明 VP2 在出帧，接管照常当场换窗、保留固件画面；等满 100 ms 不自清才按不出帧处理。此刻驱动还没往 VP2 的影子
  // 寄存器写过任何一笔，这一笔提交不带新值；不出帧时提交位留着，之后写组随六步点亮的第一笔 CFG_DONE 生效。
  {
    RKG_DISP_VOP2_SETTLE Probe;
    uint32_t             ProbeResult = RKG_DISP_P0TAKE_PROBE_NONE;
    uint32_t             TakeoverStandby;

    RtlZeroMemory(&Probe, sizeof(Probe));
    if (RkgDispCalcPort0TakeoverProbe(DspCtrl, Disp->Port0.Port0SnapPhy) != 0u) {
      ProbeResult = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, NULL, 0u, 0u, 0u, NULL, NULL, &Probe)
                        ? RKG_DISP_P0TAKE_PROBE_FRAME
                        : RKG_DISP_P0TAKE_PROBE_NOFRAME;
    }
    TakeoverStandby = RkgDispCalcPort0TakeoverStandby(DspCtrl, Disp->Port0.Port0SnapPhy, ProbeResult);
    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, (LONG)TakeoverStandby);
    if (Standby != 0u && Disp->Port0.Port0SnapClockKhz == 0u) {
      RkgDispPort0OutSet(Disp, 1, RKG_DISP_PORT0_KEEP);
    }
    GpuLog('I', "disp: port 0 takeover scan state: vp2 %s (%s; dsp_ctrl 0x%08lx, phy0 %s, cfg_done probe %s, polls %lu "
           "%lu ms, cfg_done 0x%08lx)", (TakeoverStandby != 0u) ? "is NOT scanning out" : "is scanning out",
           RkgDispCalcPort0TakeoverWhy(DspCtrl, Disp->Port0.Port0SnapPhy, ProbeResult), DspCtrl,
           RkgDispCalcPort0SnapPhyName(Disp->Port0.Port0SnapPhy),
           (ProbeResult == RKG_DISP_P0TAKE_PROBE_NONE) ? "not needed"
                                                       : ((ProbeResult == RKG_DISP_P0TAKE_PROBE_FRAME) ? "cleared"
                                                                                                      : "TIMEOUT"),
           Probe.Polls, Probe.ElapsedMs, (ULONG)Probe.Last);
  }

  // 扫描地址的三道防线：RkgDispScanAddrTake 按 Acquire 回执 → 易失记录 → ESMART2 MST 的顺序选一个可用且不与
  // Windows 物理内存重叠的地址，写 Disp->Post.FwScanPa 与源 0 的 PendingPa/ScanPa；全不满足时不接管（FwScanPa = 0）。
  // 接管失败只跳过第一个口的几步（记扫描地址、换窗、初始模式、光标）；第二个口、热插拔线程与音频状态照常启动：
  // RkgDispCounts 在 PortMask 含第二个口时照报 2 个源，目标 1 要能接上。
  Result = RkgDispScanAddrTake(Dev, Mst, Standby, &Take);
  if (!NT_SUCCESS(Result)) {
    // 逐条候选地址、命中的 RAM 段与拒绝原因已由 RkgDispScanAddrTake 写出；Result 保持 STATUS_UNSUCCESSFUL。
  } else {
    // vop_mmu 的分页：建表、必要时先关桌面窗口，再打开两组分页并置就绪。失败只降级：
    // 分页关着时 VOP2 按物理地址读，画面仍是固件画面；vop_mmu 未就绪时翻页在入口拒绝。
    Iommu = RkgDispIommuTakeover(Dev, &MmuRegs, RkgDispPort0NotScanning(Disp) ? 1u : 0u);
    // DeskCluster bit0 = 1 时第一个口的桌面在接管之后换到 CLUSTER2（前提与做法见 dispout_vop2.c 的
    // 换窗一段）。此刻系统还没调显示 DDI，与每帧翻页天然互斥。开关没设或前置不满足时留在 ESMART2。
    // 两条路（RkgDispCalcPort0DeskTakeoverHow）：
    //   - ESMART2 正在扫描固件帧缓冲：按同一地址与几何当场打开 CLUSTER2，提交确认之后 DeskWin[0] 才记为 CLUSTER2，
    //     翻页的写点与中断读回从下一帧起按 0x1410。
    //   - VP2 不出帧（固件没让 PHY0 出像素时钟等），或分页已开但没有恒等窗口（桌面窗口在打开分页之前已关；按 FwScanPa
    //     打开窗口会因没有表项报页错误）：屏幕上没有桌面窗口的画面，只关两个窗口、写层序并改记录，窗口由翻页按主表面
    //     打开。记录在启动 GPU 设备时就定下，用户态驱动打开适配器读到的硬件标志与枚举的 10 位源模式从一开始按
    //     Cluster 窗口报，不取决于系统第一次提交与 dwm 打开适配器的先后。
    if (RkgDispCalcPort0DeskTakeoverHow(RkgDispPort0NotScanning(Disp) ? 1u : 0u,
                                        (Iommu == RKG_DISP_IOMMU_CLOSED) ? 1u : 0u) == RKG_DISP_DESK_TAKE_LIVE) {
      (VOID)RkgDispPort0DeskSwitchTo(Disp, RKG_DISP_WIN_CLUSTER2, "takeover");
    } else {
      // 日志按搬没搬成写：搬成时 ESMART2 与 CLUSTER2 都已关；没搬成（结果码见上一行 W 或 0xE03 尾块）时记录留在 ESMART2，
      // 窗口位没动：分页关窗那一路 ESMART2 已关，VP2 不出帧那一路 ESMART2 还是固件留下的样子（开着，只是 VP2 不出帧，
      // 屏幕上没有它的画面），由六步点亮的第 6 步关掉、再由翻页打开。
      BOOLEAN Moved = RkgDispPort0DeskToClusterClosed(Disp, NULL, "takeover");

      GpuLog('I', "disp: port 0 desktop window %lu at the takeover (%s): %s; the first flip after the os commit opens "
             "the desktop window at its main surface", Disp->Desk.DeskWin[RKG_DISP_PORT0],
             (Iommu == RKG_DISP_IOMMU_CLOSED) ? "closed before paging because the firmware buffer has no identity mapping"
                                             : "vp2 is not scanning out",
             Moved ? "the record moved to cluster2, esmart2 and cluster2 are both closed"
                   : ((Iommu == RKG_DISP_IOMMU_CLOSED)
                          ? "the record stays on esmart2 (DeskCluster bit0 is 0, or the W line above gives the reason), "
                            "esmart2 is closed"
                          : "the record stays on esmart2 (DeskCluster bit0 is 0, or the W line above gives the reason), "
                            "esmart2 is left as the firmware set it and vp2 does not scan it out"));
    }
    // 回执或回退作源 0 的初始模式。放在 FwScanPa 与 Timing 都填好之后：回退要用这两份读回。
    RkgDispPostTakeoverMode(Dev);
    // 首次确定合法真 FwScanPa（回执或 MST 选中）时把地址与初始 AcquireInfo 几何一起写进易失记录；从记录恢复时不重写。
    if (Take.Save != 0u) {
      RkgDispScanRecordSave(Dev, Disp->Post.FwScanPa, (uint32_t)Disp->Post.AcquireInfo.Width,
                            (uint32_t)Disp->Post.AcquireInfo.Height, (uint32_t)Disp->Post.AcquireInfo.Pitch,
                            (uint32_t)Disp->Post.AcquireInfo.ColorFormat);
    }

    // HwCursor = 1 时叠光标图层。放在快照与接管之后（写前要快照作撤回的基准），在第二个口接上与热插拔线程
    // 之前（绑定写共享寄存器，那时没有别的写入方）。开关为 0 时是空操作。
    RkgDispCursorStart(Dev);
  }

  // 第二个口：Hdmi1Port = 1 时报进 VidPn。连接态取自前提核对里的 HPD：接上就算已连接（子设备状态查询立刻报得出），
  // 锁相与读 EDID 不在 StartDevice 里做——那一段 155 ms（普查 2.1 节的第二个口），而系统的子设备查询与描述符查询在启动
  // 返回之后才到 [WDK: enumerating-child-devices-of-a-display-adapter.md]。接上与读 EDID 交给热插拔线程（RkgDispHpdStart
  // 之后的第一拍，dispout_hpd.c 的 RkgDispHpdPort1BootConnect）；读完经连接变化队列报一次；EDID 读完之前遇到描述符查询
  // 时由 RkgDispPort1EdidWait 等这一次读完（上限 RKG_DISP_PORT1_EDID_WAIT_MS）。没接就留给线程在稳定态 0→1 时读。
  // 第一个口的接管在前：第二个口失败不影响第一个口。
  if ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) {
    if (!Port1Ready) {
      GpuLog('I', RKG_DISP_LOG_MODE " port 1 connect deferred: preflight not ready (hpd low or a clock gate closed); "
             "no edid is read at start device, the hotplug thread connects it when it appears");
    } else {
      GpuLog('I', RKG_DISP_LOG_MODE " port 1 start: hpd high, connection recorded before the edid is read (the hotplug "
             "thread reads it in the background; a descriptor query waits up to %u ms), target 1 reported (2 sources, 2 "
             "children); the os commit lights it", RKG_DISP_PORT1_EDID_WAIT_MS);
    }
  }
  // PortMask 含端口 1 时热插拔线程总是起，与上面这次点亮成不成功无关：开机后才接上的
  // 第二台靠它在稳定态 0→1 时补点亮。Port0Hotplug = 1（缺省）时线程也采第一个口，起停条件是
  // "两个口任一要采就起"（RkgDispCalcHpdPorts）；第一个口连接态的初值（开机 HPD 电平）在起线程之前写好，所以要在
  // 本函数返回、系统第一次查子设备之前调。Hdmi1Port = 0 且 Port0Hotplug = 0 时是空操作（不映射、不建线程）。
  RkgDispHpdStart(Dev);
  // 设备启动时按 WDK 把全部源置为不可见：系统的第一次提交与翻页按隐藏写窗口表（口出时序、只出背景色），渲染出第一帧
  // 之后系统调 SetVidPnSourceVisibility(TRUE) 打开 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
  // plug-and-play--pnp--start-and-stop-cases.md:61]。开发板实测首次激活的顺序是 Commit、SetVidPnSourceAddress、
  // visibility。此刻还没有提交，没有源接着的口，Apply 不写寄存器：固件画面保持到第一笔翻页。
  RkgLockAcquire(&Disp->Lock);
  RkgDispSourcesHideRecord(Disp);
  RkgLockRelease(&Disp->Lock);
  RkgDispSourcesHideApply(Disp, "start device");
  // 设备启动完成，给音频驱动发一次第二个口的状态（接了显示器时带 ELD 与两个能力位；没接时
  // Flags 为 0）。通知在工作项里发，这里只按 Tgt[1] 的当前状态记一份快照，并自己取一次 Disp->Lock。
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
  // 接管之后的两个启动日志（与改动前同一相对次序）：Mpo 的每口池按接管后的层序与归属算（池划分那一步也在这里写共享
  // 寄存器，所以必须在接管快照读完之后）；门槛栏要 FirstPortModeset 已由接管快照读过。
  RkgDispMpoStartup(Disp, Disp->Port0.MpoSrc);
  if (Disp->GpuDisplay != 0) {
    GpuLog('I', "disp: Port0PowerOff %lu (%s), FirstPortModeset %lu (%s): %s", Disp->Port0PowerOff,
           (Disp->Port0.Port0PowerOffSrc != 0) ? "registry" : "default", Disp->FirstPortModeset,
           (Disp->Port0.FirstPortModesetRead != 0) ? "read by the takeover snapshot" : "not read (no takeover snapshot)",
           RkgDispCalcPowerGateName(Disp->Port0PowerOff, Disp->FirstPortModeset));
  }
  return Result;
}

// ---- 第二个口待机没确认时的再关一次，与三处故意泄漏的计数 -----------------------------------------------
// 停止设备时第二个口的待机有时等不到回执，之后仍释放了可扫描内存段，而 VOP2 可能还在扫描已经还给系统的块。
// 回执是 VP1 的 INT_RAW bit6（DSP_HOLD_VALID，含义是"待机在当前帧结束时生效"）：RkgDispVpStandby 在等之前
// 先清这一位，等到就退出，之后没人清，所以关输出之后读到 1 表示那一次等待确认过（driver/dispout_vop2.c）。
// 判定表在 dispout_calc.c 末尾的 RkgDispCalcPort1HoldAction（纯函数，主机单测直接调它），回值同那一处，
// 记为 RKG_DISP_CALC_P1HOLD_*。本文件只提供读回执、读待机位与执行那三种处置。
// "关之前本来就在待机"单独成一档：复制模式下 VP1 从复制入口起就在待机，这一次关没有帧结束可等，回执不会来，
// 再关一次也不会来，所以这一类按无需回执处理、不置 Dev->Leaked。开发板实测这一类的读数是 polls 8、106 ms、
// dsp_ctrl 0x8000000f，无害。

// 三处故意泄漏各自的次数。漏掉的东西都不会还回来（块、池、显示上下文），所以计数不随设备重启清零：
// 反复热更新时这一行能看出累计漏了多少。
static ULONG RkgDispLeakScanBlock;      // 可扫描内存段：第一个口写回没确认，或第二个口待机两次都没确认
static ULONG RkgDispLeakContext;        // 显示上下文：重写回线程没退出
static ULONG RkgDispPort1HoldMiss;      // 第二个口"关之前不在待机、第一次没确认"的次数
static ULONG RkgDispPort1HoldRetryOk;   // 再关一次确认了的次数

// 读第二个口的待机回执与 DSP_CTRL。TRUE = 回执已经来过（INT_RAW 的 bit6 置上）。没映射 VOP2 时两个出参留 0、返回 FALSE。
static BOOLEAN
RkgDispPort1HoldRead (_In_ PRKG_DISP Disp, _Out_ PULONG IntRaw, _Out_ PULONG DspCtrl)
{
  ULONG Vp;

  *IntRaw = 0;
  *DspCtrl = 0;
  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  Vp = RkgDispPortHw[RKG_DISP_PORT1].Vp;
  *IntRaw = RkgDispVpRead32(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp));
  *DspCtrl = RkgDispVpRead32(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  return ((*IntRaw & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0) ? TRUE : FALSE;
}

// 第二个口关输出之前读一次 VP1 的 DSP_CTRL 与复制标志，判断"这一次关之前是不是本来就在待机"。TRUE = 已在待机。
// 复制模式下 VP1 从复制入口起就在待机，关输出时再置一次 standby 位不会产生新的帧结束（driver/dispout_mode.c）；
// 那时"待机在当前帧结束时生效"的回执不会来，读 DSP_CTRL 的 standby 位与看复制标志得到同一个结论。
static BOOLEAN
RkgDispPort1StandbyBefore (_In_ PRKG_DISP Disp)
{
  ULONG IntRaw = 0;
  ULONG DspCtrl = 0;

  (VOID)RkgDispPort1HoldRead(Disp, &IntRaw, &DspCtrl);
  return ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0) ? TRUE : FALSE;
}

// 第二个口关输出之后的收尾：待机没确认时按显示器电源关输出的待机一步再关一次；仍没确认时置 Dev->Leaked，让
// device.c 的资源释放保留页表与池（与第一个口写回没确认同一口径）。
// 只补待机那一步：图层、PHY1 复位与 TX_ON 恢复刚由 RkgDispPort1Off 做过，再调 RkgDispVpRestore 是空操作（VP1 的
// 状态位已清 0，见 driver/dispout_vop2.c），而重写 standby 位、发本口 CFG_DONE、清并再等回执只有
// RkgDispVpStandby 做；它也是显示器电源关输出那四步里 VP_OFF 这一步调的函数（driver/dispout_mode.c）。
// StandbyBefore = 关输出之前已在待机（见 RkgDispPort1StandbyBefore）：这一类没有帧结束可等，不读回执、不再关一次、
// 不算泄漏。只有"关之前不在待机、两次都没回执"才保留可扫描内存段。
// PASSIVE。不持 Disp->Lock 进入；再关的那一次自己拿（与 RkgDispPort1Off 同一口径）。
// 返回 TRUE = VP1 的待机已确认（关之前就在待机、第一次就读到回执，或再关一次确认了）：此后它不再取扫描缓冲，交回的
// 窗口核对可以跳过它的窗口。返回 FALSE = 没有确认（两次都没有回执，或没有可查的上下文）：它的窗口照常核。
static BOOLEAN
RkgDispPort1StandbySettle (_In_ PGPU_DEVICE Dev, _In_ BOOLEAN StandbyBefore)
{
  PRKG_DISP Disp;
  ULONG     IntRaw = 0;
  ULONG     DspCtrl = 0;
  ULONG     RetryRaw = 0;
  ULONG     RetryCtrl = 0;
  ULONG     Action;
  BOOLEAN   Held;
  BOOLEAN   RetryHeld = FALSE;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  Held = RkgDispPort1HoldRead(Disp, &IntRaw, &DspCtrl);
  Action = RkgDispCalcPort1HoldAction(Held ? 1u : 0u, StandbyBefore ? 1u : 0u, 0u);
  if (Action == RKG_DISP_CALC_P1HOLD_ALREADY) {
    // 关之前已在待机：这一次关没有"进待机"这个动作，回执不会来，也不再关一次，块与池照常释放。
    GpuLog('I', RKG_DISP_LOG_VOP2 " port 1 was already in standby before the close (dsp_ctrl 0x%08lx): no frame end to "
           "wait for, so there is no standby receipt and nothing is leaked", DspCtrl);
    return TRUE;                             // 关之前就在待机：VP1 不再出帧，窗口可以跳过
  }
  if (!Held) {
    RkgDispPort1HoldMiss++;
    GpuLog('W', RKG_DISP_LOG_VOP2 " port 1 standby was not confirmed by the close: int_raw 0x%08lx, dsp_ctrl 0x%08lx "
           "(standby %lu), so the output is closed once more", IntRaw, DspCtrl,
           (ULONG)((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0));
    RkgLockAcquire(&Disp->Lock);
    (VOID)RkgDispVpStandby(Disp, RKG_DISP_PORT1, TRUE);
    RkgLockRelease(&Disp->Lock);
    // 判定与日志用同一处取值：这一次读到的就是再关一次的结果，不再另读一次。
    RetryHeld = RkgDispPort1HoldRead(Disp, &RetryRaw, &RetryCtrl);
    Action = RkgDispCalcPort1HoldAction(0u, 0u, RetryHeld ? 1u : 0u);
  }
  switch (Action) {
    case RKG_DISP_CALC_P1HOLD_RETRIED:
      RkgDispPort1HoldRetryOk++;
      GpuLog('I', RKG_DISP_LOG_VOP2 " port 1 standby confirmed on the second close: int_raw 0x%08lx, dsp_ctrl 0x%08lx",
             RetryRaw, RetryCtrl);
      return TRUE;
    case RKG_DISP_CALC_P1HOLD_LEAK:
      RkgDispLeakScanBlock++;
      Dev->Leaked = TRUE;
      GpuLog('E', RKG_DISP_LOG_VOP2 " port 1 standby still NOT confirmed after the second close: int_raw 0x%08lx was "
             "0x%08lx before it, dsp_ctrl 0x%08lx, and the port was not in standby before the close (dsp_ctrl 0x%08lx); "
             "polls and timing in the two standby lines above; vp1 may still scan the scanout segment, so it is kept "
             "(leaked on purpose, scanout block leaks %lu): reboot required",
             RetryRaw, IntRaw, RetryCtrl, DspCtrl, RkgDispLeakScanBlock);
      return FALSE;                          // 待机没有确认：VP1 可能还在扫，交回要核它的窗口
    default:
      return TRUE;                           // 第一次就确认：不动硬件、不计数，VP1 不再出帧
  }
}

// 一次停止的汇总行。ddi.c 的 RkgDiagLogCounters 与 RKG_DIAG_LINE 是那个文件的 static，显示侧
// 在这里写一行同样以 stop device: 开头的汇总，把三种故意泄漏的累计次数写出来；显示引擎复位的次数也在这里写（
// reset 是尝试次数，refused 是其中判定拒绝的次数）。
static VOID
RkgDispStopSummary (PRKG_DISP Disp)
{
  ULONG Reset = 0u;
  ULONG Refused = 0u;
  ULONG I;

  if (Disp != NULL) {
    Reset = (ULONG)InterlockedCompareExchange(&Disp->Reset.ResetSeq, 0, 0);
    for (I = 0u; I < RKG_DISP_RST_REF_COUNT; I++) {
      Refused += (ULONG)InterlockedCompareExchange(&Disp->Reset.ResetRefused[I], 0, 0);
    }
  }
  GpuLog('I', "stop device: disp leaks: scanout block %lu, display context %lu, vop_mmu paging %lu, port 1 standby "
         "unconfirmed %lu (%lu confirmed on the second close), reset %lu (refused %lu)", RkgDispLeakScanBlock, RkgDispLeakContext,
         RkgVopMmuLeakCount(), RkgDispPort1HoldMiss, RkgDispPort1HoldRetryOk, Reset, Refused);
}

// 只换端口 0 的扫描地址到固件帧缓冲，停设备的交还与 Commit 的"目标 0 离开拓扑"共用。
// 只经 RkgDispSwitchScanBase 写 MST 与 CFG_DONE：时序不动，源记录（Src[].ScanPa）也不动——提交时那个源可能还在喂
// 第二个口，停设备时由调用方自己改。没接管（FwScanPa 不可用）时一笔不写：没有可回的地址。
// 返回 STATUS_DEVICE_NOT_READY 只表示这一种情况，RkgDispSwitchScanBase 不返回这个码。PASSIVE（轮询读回要睡）。
_Use_decl_annotations_
NTSTATUS
RkgDispPort0ScanToFw (PRKG_DISP Disp, ULONG64 *OldPa, BOOLEAN *RollbackOk)
{
  *OldPa = 0;
  *RollbackOk = FALSE;
  if (Disp == NULL || Disp->GpuDisplay == 0 || Disp->Vop2 == NULL || RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa) == 0) {
    return STATUS_DEVICE_NOT_READY;
  }
  *OldPa = RkgDispReadBase(Disp, RKG_DISP_PORT0);
  if (*OldPa == Disp->Post.FwScanPa) {
    return STATUS_SUCCESS;                   // 已经在扫固件帧缓冲：只读不写
  }
  return RkgDispSwitchScanBase(Disp, RKG_DISP_PORT0, Disp->Post.FwScanPa, RollbackOk);
}

// 交还：扫描地址 ≠ FwScanPa 时写回固件帧缓冲并等 2 帧。没接管过（FwScanPa 不可用）时不碰第一个口。
// 写回没确认时置 Dev->Leaked：VOP2 可能还在扫光圈里的缓冲，宁漏不放（同 display/start.c 的交还），
// device.c 的资源释放据此保留页表和池。
// 幂等：StopDevice 之后 RemoveDevice 再走一次，扫描地址已等于 FwScanPa 时只读、不写。PASSIVE。
// Before 是写回之前读到的扫描地址（没走写回时为 0）。写回把 FwScanPa 与窗口放进同一笔 CFG_DONE，交还读到的已是
// 固件值；Before 不是固件值就说明是这次写回换的，按交还的口径改源记录、等 2 帧，块要留到 VOP2 不再扫旧地址。
// 测试注入 Parameters\HandbackFailAt（Dev->HandbackFailAt，0 = 关）把写回这一步按没读回确认处理，走下面同一个失败
// 分支：这一支在开发板上造不出来（读回总是确认），失败分支的日志与之后的显示状态因此没有上板记录。
// 注入只在走到写回这一步时生效：端口 0 不出帧时上面那一支连写回都不做，注入一行都不写，另写一行 'not used'
// 说明这一次停设备用不上它（否则日志里只有 'armed'，看不出注入为什么没生效）。
static VOID
RkgDispStopHandover (PGPU_DEVICE Dev, ULONG64 Before)
{
  LARGE_INTEGER Settle;
  PRKG_DISP     Disp;
  ULONG64       Cur;
  NTSTATUS      St;
  BOOLEAN       RollbackOk = FALSE;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  if (Disp->GpuDisplay == 0 || Disp->Vop2 == NULL || RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa) == 0) {
    return;
  }
  // 端口 0 处于不出帧态（例如上电失败关输出后拔线再停机，RkgDispRestorePort0 保持端口 0 关断、VP2 待机且无像素时钟）时，
  // VP2 不再取扫描缓冲，先前写入影子寄存器的值也不会装载进活动寄存器；同时检查 ESMART2 MST 的活动读回与软件缓存，任一不等于
  // FwScanPa 时写入 FwScanPa 影子寄存器与软件缓存并同步源 0 记录，不轮询等待、不置 Dev->Leaked、不写 E 行。
  if (RkgDispPort0NotScanning(Disp)) {
    ULONG64 Cached;
    BOOLEAN Wrote = FALSE;

    Cur = RkgDispReadBase(Disp, RKG_DISP_PORT0);
    Cached = (ULONG64)RkgDispVop2ReadCached(Disp, RkgDispPortHw[RKG_DISP_PORT0].MstOff);
    if (RkgDispCalcStopHandoverNoScanWrite(Cur, Cached, Disp->Post.FwScanPa) != 0u) {
      (VOID)RkgDispIssueBaseLayout(Disp, RKG_DISP_PORT0, Disp->Post.FwScanPa, RKG_DISP_LAYOUT_LINEAR);
      Wrote = TRUE;
    }
    InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0);
    InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)Disp->Post.FwScanPa);
    GpuLog('I', "disp: port 0 released while not scanning (PortPowerOff %lu, Port0LeftOff %ld, Port0VpStandby %ld): "
           "vp2 has no pixel clock, firmware scan address 0x%016llx %s (readback 0x%016llx, cached 0x%016llx), no wait "
           "and nothing is leaked",
           Disp->Mon.PortPowerOff[RKG_DISP_PORT0], InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0), (ULONGLONG)Disp->Post.FwScanPa,
           Wrote ? "written to shadow" : "already in esmart2 mst and cache", (ULONGLONG)Cur, (ULONGLONG)Cached);
    // 注入了却用不上（见函数头的注释）：只加一行，行为与没有注入时完全相同。上面那一行已经写了三项读数。
    if (Dev->HandbackFailAt != RKG_DISP_HBFAIL_OFF) {
      GpuLog('W', "disp: port 0 release: fault injection HandbackFailAt %lu not used: port 0 is not scanning, so this "
             "stop never reaches the write back step (nothing was injected)", Dev->HandbackFailAt);
    }
    return;
  }
  // 测试注入（Parameters\HandbackFailAt，device.c 的 GpuReadHandbackFailAt 在 StartDevice 读一次，0 = 关）：写回这一步
  // 一笔不写、读回保持当前地址，按没读回确认处理，走下面已有的失败分支。硬件没有被动过，所以这一支的现场与真实的回写
  // 没确认相同：VOP2 还在扫旧的缓冲、屏幕停在最后一幅画面上，块与池故意不还，要重启开发板。
  if (RkgDispCalcHandbackFailWriteback(Dev->HandbackFailAt) != 0u) {
    Cur = RkgDispReadBase(Disp, RKG_DISP_PORT0);
    St = STATUS_IO_TIMEOUT;
    RollbackOk = (RkgDispCalcHandbackFailRollback(Dev->HandbackFailAt) != 0u) ? TRUE : FALSE;
    GpuLog('W', "disp: port 0 release: fault injection HandbackFailAt %lu: the write back of 0x%016llx is reported as not "
           "confirmed, rollback %s (nothing was written, the port keeps scanning 0x%016llx)",
           Dev->HandbackFailAt, (ULONGLONG)Disp->Post.FwScanPa, RollbackOk ? "confirmed" : "NOT confirmed", (ULONGLONG)Cur);
  } else {
    St = RkgDispPort0ScanToFw(Disp, &Cur, &RollbackOk);
  }
  if (St == STATUS_DEVICE_NOT_READY) {
    return;
  }
  if (NT_SUCCESS(St) && Cur == Disp->Post.FwScanPa && RkgDispCalcScanAddrUsable(Before) != 0 && Before != Disp->Post.FwScanPa) {
    InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0);
    InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)Disp->Post.FwScanPa);
    Settle.QuadPart = -(LONGLONG)(RKG_DISP_STOP_SETTLE_MS * 10000u);
    KeDelayExecutionThread(KernelMode, FALSE, &Settle);
    GpuLog('I', "disp: port 0 released: the firmware scan address 0x%016llx went in with the write back's cfg_done "
           "(was 0x%016llx), settled %u ms", (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)Before,
           (ULONG)RKG_DISP_STOP_SETTLE_MS);
    return;
  }
  if (NT_SUCCESS(St) && Cur == Disp->Post.FwScanPa) {
    GpuLog('I', "disp: port 0 released: scan address is already the firmware value 0x%016llx (no write)",
           (ULONGLONG)Disp->Post.FwScanPa);
    return;
  }
  if (!NT_SUCCESS(St)) {
    // 回写没确认（rollback 成不成功都一样）：VOP2 可能还在扫光圈里的缓冲。置 Leaked 让后面两步都不释放，
    // 宁可漏掉这块和池也不还给系统（同 display/start.c 的交还口径）。
    Dev->Leaked = TRUE;
    RkgDispLeakScanBlock++;                  // 计入停止设备的汇总行
    GpuLog('E', "disp: port 0 release FAILED: write back 0x%016llx over 0x%016llx (status 0x%08x), rollback %s; the "
           "scanout block is kept (leaked on purpose, VOP2 may still scan it): reboot required (scanout block leaks %lu)",
           (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)Cur, (ULONG)St, RollbackOk ? "confirmed" : "NOT confirmed",
           RkgDispLeakScanBlock);
    return;
  }
  InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0);
  InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)Disp->Post.FwScanPa);

  // 回写已确认，但要等 ≥ 2 帧：影子语义下 VOP2 可能还在扫旧地址，块要一直留到这时（同 display/start.c 的交还等待）。
  Settle.QuadPart = -(LONGLONG)(RKG_DISP_STOP_SETTLE_MS * 10000u);
  KeDelayExecutionThread(KernelMode, FALSE, &Settle);
  GpuLog('I', "disp: port 0 released: wrote back the firmware scan address 0x%016llx (was 0x%016llx), settled %u ms",
         (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)Cur, (ULONG)RKG_DISP_STOP_SETTLE_MS);
}

// 停机交回：把 vop_mmu 的分页关掉、放掉页表与蓝屏缓冲。调用点在 RkgDispDestroy
// 的 RkgDispStop 之后：它的最后一步刚把第一个口的 MST 写回 FwScanPa 并等了两帧，第二个口在那里之前已关输出或从未
// 点亮（保留第二个口时它的 MST 已由 RkgDispPostStopAndRelease 换到固件地址）。进来之前两个口的 3D 表已由关表那一步
// 关掉、光标图层已解绑、叠加窗口已关。PASSIVE，不拿 Disp->Lock（与 RkgDispStop 同一口径）。
// 核对不通过（还有窗口的 MST 不在恒等窗口里）时不关分页、置 Dev->Leaked：分页一关，那个窗口按物理地址读，读到的
// 不是它该读的页；与"写回没确认就留着页表"同一口径，宁漏不放。关闭分页失败同样置 Leaked。
static BOOLEAN RkgDispSyncDrain (_In_ PVOID Ctx);     // 定义在 RkgDispStop 之后：交回清认领标志要用
static VOID RkgDispIommuHandback (_In_ PGPU_DEVICE Dev, _In_ BOOLEAN Vp1Confirmed);

// ---- vop_mmu 交还记录的持久化（跨驱动映像重载） ---------------------------------------------------------------------
// 交还记录写在设备硬件键下的一个易失子键里：PnP 重启 GPU 设备时驱动映像会被重载，文件级静态被清空，而"固件启动失败"
//   那一行要用的是上一次交还的现场（开发板实测：注入复现成功的那次重启之后，那一行写不出记录）。易失是给整机重启用的
//   ——重启之后不留；它要跨的是映像重载。写失败只写一行 'W'（子键、值、字节数与状态码），之后每次交回还会再试。
static volatile LONG RkgDispHandbackStoreFails;       // 写失败的次数：第一行写全，之后只计数
static volatile LONG RkgDispHandbackSaveIrql;         // 写记录时不在 PASSIVE 的次数（同上）
// 读回失败按原因分开计（下标是 RKG_VOPMMU_HB_WHY_* 与下面几个"调用配置管理器失败"的位置）：每种原因只写第一次，之后
//   只计数。子键不存在是"本次开机还没有交还过"，不计；子键打不开的其它原因（例如拒绝访问）单独占一位。
#define RKG_DISP_HB_LOAD_QUERY   RKG_VOPMMU_HB_WHY_COUNT      // ZwQueryValueKey 失败
#define RKG_DISP_HB_LOAD_IRQL    (RKG_VOPMMU_HB_WHY_COUNT + 1u)
#define RKG_DISP_HB_LOAD_TYPE    (RKG_VOPMMU_HB_WHY_COUNT + 2u)
#define RKG_DISP_HB_LOAD_OPEN    (RKG_VOPMMU_HB_WHY_COUNT + 3u)  // 子键打不开，且不是不存在
#define RKG_DISP_HB_LOAD_REASONS (RKG_VOPMMU_HB_WHY_COUNT + 4u)
static volatile LONG RkgDispHandbackLoadFails[RKG_DISP_HB_LOAD_REASONS];

// 打开（或建出）硬件键下的那个易失子键（PASSIVE）。Parent 用 IoOpenDeviceRegistryKey 取设备的硬件键；子键带
//   REG_OPTION_VOLATILE，打开已有的易失键也要带这一位。打开一个还不存在的子键时回失败，调用者按"读不到"处理。
static NTSTATUS
RkgDispHandbackStoreOpen (_In_ PDEVICE_OBJECT Pdo, _In_ ACCESS_MASK Access, _Out_ PHANDLE Out)
{
  OBJECT_ATTRIBUTES Oa;
  UNICODE_STRING    Sub;
  HANDLE            Parent = NULL;
  ULONG             Disposition = 0;
  NTSTATUS          St;

  *Out = NULL;
  if (Pdo == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  St = IoOpenDeviceRegistryKey(Pdo, PLUGPLAY_REGKEY_DEVICE, KEY_ALL_ACCESS, &Parent);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RtlInitUnicodeString(&Sub, RKG_VOPMMU_HANDBACK_STORE_SUB);
  InitializeObjectAttributes(&Oa, &Sub, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, Parent, NULL);
  St = ZwCreateKey(Out, Access, &Oa, 0, NULL, REG_OPTION_VOLATILE, &Disposition);
  ZwClose(Parent);
  return St;
}

// ---- 真 UEFI 帧缓冲的易失记录（同一易失子键，值名 RKG_DISP_FWSCAN_STORE_VALUE） ---------------------------------------
// 值内容 40 字节 REG_BINARY（布局与兼容规则在 dispout_calc.h）。除了配置管理器里的值，本映像在同一设备对象（Pdo）上
// 还留一份内存副本：写不进或读不到（主机垫片里设备硬件键打不开）时用它兜底，设备上下文销毁时清掉。写失败只记一次 W。
// 0 初始化的 KSPIN_LOCK 就是合法的未持有锁；Save/Load/Forget 都在 PASSIVE 调，只在锁内拷这份 40 字节记录，
// 不调 Zw*，多适配器并发读写不会错配 Pdo 与记录。
static KSPIN_LOCK          RkgDispScanMemLock;
static RKG_DISP_FWSCAN_REC RkgDispScanMemRec;
static PDEVICE_OBJECT      RkgDispScanMemPdo;
static volatile LONG       RkgDispScanStoreSaveWarned;
static volatile LONG       RkgDispScanStoreSaveIrql;
static volatile LONG       RkgDispScanStoreLoadWarned;

// 保存一条易失记录（PASSIVE）：FwScanPa 与初始 AcquireInfo 的几何。不写 Last 值。
_Use_decl_annotations_
VOID
RkgDispScanRecordSave (PGPU_DEVICE Dev, uint64_t Pa, uint32_t Width, uint32_t Height, uint32_t Pitch,
                       uint32_t ColorFormat)
{
  RKG_DISP_FWSCAN_REC Rec;
  UCHAR               Buf[RKG_DISP_FWSCAN_BYTES];
  UNICODE_STRING      Value;
  HANDLE              Key = NULL;
  PDEVICE_OBJECT      Pdo;
  uint32_t            Bytes;
  NTSTATUS            St;

  if (Dev == NULL || Pa == 0ull) {
    return;
  }
  Pdo = Dev->Pdo;
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Have = 1u;
  Rec.Width = Width;
  Rec.Height = Height;
  Rec.Pitch = Pitch;
  Rec.ColorFormat = ColorFormat;
  Rec.Pa = Pa;
  {
    KIRQL OldIrql;

    KeAcquireSpinLock(&RkgDispScanMemLock, &OldIrql);
    RkgDispScanMemRec = Rec;
    RkgDispScanMemPdo = Pdo;
    KeReleaseSpinLock(&RkgDispScanMemLock, OldIrql);
  }
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    if (InterlockedIncrement(&RkgDispScanStoreSaveIrql) == 1) {
      GpuLog('W', "disp: firmware scan record was NOT written to the device key: not at PASSIVE level (IRQL %lu, subkey "
             "%ws, value %ws); the in-memory copy of this adapter image is used instead", (ULONG)KeGetCurrentIrql(),
             RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_DISP_FWSCAN_STORE_VALUE);
    }
    return;
  }
  Bytes = RkgDispCalcFwScanPack(&Rec, Buf, sizeof(Buf));
  if (Bytes == 0u) {
    return;
  }
  St = RkgDispHandbackStoreOpen(Pdo, KEY_SET_VALUE, &Key);
  if (NT_SUCCESS(St)) {
    RtlInitUnicodeString(&Value, RKG_DISP_FWSCAN_STORE_VALUE);
    St = ZwSetValueKey(Key, &Value, 0, REG_BINARY, Buf, Bytes);
    ZwClose(Key);
  }
  if (!NT_SUCCESS(St)) {
    if (InterlockedIncrement(&RkgDispScanStoreSaveWarned) == 1) {
      GpuLog('W', "disp: firmware scan record was NOT written to the device key (subkey %ws, value %ws, REG_BINARY %lu "
             "bytes): status 0x%08lx; the in-memory copy of this adapter image is used instead (later failures are only "
             "counted)", RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_DISP_FWSCAN_STORE_VALUE, (ULONG)Bytes, (ULONG)St);
    }
  }
}

// 读一条易失记录（PASSIVE）：回 1 表示 Out 有效，0 表示没有可用记录（Out 清零）。配置管理器读不到时用同一设备对象的
// 内存副本兜底；记录里的标识、版本、长度与地址由 RkgDispCalcFwScanUnpack 核对。
_Use_decl_annotations_
uint32_t
RkgDispScanRecordLoad (PGPU_DEVICE Dev, PRKG_DISP_FWSCAN_REC Out)
{
  UCHAR                            Buf[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + RKG_DISP_FWSCAN_BYTES];
  PKEY_VALUE_PARTIAL_INFORMATION   Info = (PKEY_VALUE_PARTIAL_INFORMATION)Buf;
  UNICODE_STRING                   Value;
  HANDLE                           Key = NULL;
  ULONG                            Len = 0;
  PDEVICE_OBJECT                   Pdo;
  uint32_t                         Why;
  NTSTATUS                         St;

  if (Out == NULL) {
    return 0u;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev == NULL) {
    return 0u;
  }
  Pdo = Dev->Pdo;
  if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
    St = RkgDispHandbackStoreOpen(Pdo, KEY_QUERY_VALUE, &Key);
    if (NT_SUCCESS(St)) {
      RtlInitUnicodeString(&Value, RKG_DISP_FWSCAN_STORE_VALUE);
      St = ZwQueryValueKey(Key, &Value, KeyValuePartialInformation, Info, sizeof(Buf), &Len);
      ZwClose(Key);
      if (NT_SUCCESS(St)) {
        if (Info->Type != REG_BINARY) {
          if (InterlockedIncrement(&RkgDispScanStoreLoadWarned) == 1) {
            GpuLog('W', "disp: firmware scan record in the device key is not REG_BINARY (type %lu, subkey %ws, value %ws); "
                   "falling back to the in-memory copy of this adapter image", (ULONG)Info->Type,
                   RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_DISP_FWSCAN_STORE_VALUE);
          }
        } else {
          Why = RkgDispCalcFwScanWhy(Info->Data, Info->DataLength);
          if (Why != RKG_DISP_FWSCAN_WHY_OK) {
            if (InterlockedIncrement(&RkgDispScanStoreLoadWarned) == 1) {
              GpuLog('W', "disp: firmware scan record in the device key could not be used (subkey %ws, value %ws, %lu "
                     "bytes): %s; falling back to the in-memory copy of this adapter image", RKG_VOPMMU_HANDBACK_STORE_SUB,
                     RKG_DISP_FWSCAN_STORE_VALUE, (ULONG)Info->DataLength, RkgDispCalcFwScanWhyName(Why));
            }
          } else if (RkgDispCalcFwScanUnpack(Info->Data, Info->DataLength, Out) != 0u) {
            return 1u;
          } else {
            RtlZeroMemory(Out, sizeof(*Out));
            if (InterlockedIncrement(&RkgDispScanStoreLoadWarned) == 1) {
              GpuLog('W', "disp: firmware scan record in the device key carries no usable address (subkey %ws, value %ws, "
                     "%lu bytes); falling back to the in-memory copy of this adapter image", RKG_VOPMMU_HANDBACK_STORE_SUB,
                     RKG_DISP_FWSCAN_STORE_VALUE, (ULONG)Info->DataLength);
            }
          }
        }
      }
    }
  } else if (InterlockedIncrement(&RkgDispScanStoreLoadWarned) == 1) {
    GpuLog('W', "disp: firmware scan record was NOT read from the device key: not at PASSIVE level (IRQL %lu, subkey %ws, "
           "value %ws); falling back to the in-memory copy of this adapter image", (ULONG)KeGetCurrentIrql(),
           RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_DISP_FWSCAN_STORE_VALUE);
  }
  {
    KIRQL   OldIrql;
    BOOLEAN Have;

    KeAcquireSpinLock(&RkgDispScanMemLock, &OldIrql);
    Have = (Pdo != NULL && RkgDispScanMemPdo == Pdo && RkgDispScanMemRec.Have != 0u &&
            RkgDispScanMemRec.Pa != 0ull) ? TRUE : FALSE;
    if (Have) {
      *Out = RkgDispScanMemRec;
    }
    KeReleaseSpinLock(&RkgDispScanMemLock, OldIrql);
    if (Have) {
      return 1u;
    }
  }
  return 0u;
}

// 设备上下文销毁时清掉内存副本（RkgDispDestroy 入口、所有提前 return 之前都调）：Pdo 释放后地址会被新设备
// 对象复用，留下旧记录会让新设备误把上一台的固件帧缓冲当成自己的。
static VOID
RkgDispScanRecordForget (_In_ PDEVICE_OBJECT Pdo)
{
  KIRQL OldIrql;

  KeAcquireSpinLock(&RkgDispScanMemLock, &OldIrql);
  if (Pdo != NULL && RkgDispScanMemPdo == Pdo) {
    RtlZeroMemory(&RkgDispScanMemRec, sizeof(RkgDispScanMemRec));
    RkgDispScanMemPdo = NULL;
  }
  KeReleaseSpinLock(&RkgDispScanMemLock, OldIrql);
}

VOID
RkgVopMmuHandbackSave (void *Pdo)
{
  RKG_VOPMMU_HANDBACK Record;
  UCHAR               Buf[RKG_VOPMMU_HANDBACK_BYTES];
  UNICODE_STRING      Value;
  HANDLE              Key = NULL;
  ULONG               Bytes;
  NTSTATUS            St;

  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    // 写配置管理器要在 PASSIVE：不在就跳过，并把原因写出来（对象与当前 IRQL），同一原因只写第一次。
    if (InterlockedIncrement(&RkgDispHandbackSaveIrql) == 1) {
      GpuLog('W', "vopmmu: the handback record was NOT written to the device key: not at PASSIVE level (IRQL %lu, subkey "
             "%ws, value %ws); a firmware boot failure after a driver reload will report no handback record",
             (ULONG)KeGetCurrentIrql(), RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_VOPMMU_HANDBACK_STORE_VALUE);
    }
    return;
  }
  RkgVopMmuHandbackGet(&Record);
  if (Record.Have == 0u) {
    return;                                          // 这一路还没关过分页：没有记录，不写
  }
  Bytes = RkgVopMmuCalcHandbackPack(&Record, Buf, sizeof(Buf));
  if (Bytes == 0u) {
    return;                                          // 缓冲不够（不会发生：Buf 按记录长度开）
  }
  St = RkgDispHandbackStoreOpen((PDEVICE_OBJECT)Pdo, KEY_SET_VALUE, &Key);
  if (NT_SUCCESS(St)) {
    RtlInitUnicodeString(&Value, RKG_VOPMMU_HANDBACK_STORE_VALUE);
    St = ZwSetValueKey(Key, &Value, 0, REG_BINARY, Buf, Bytes);
    ZwClose(Key);
  }
  if (!NT_SUCCESS(St)) {
    if (InterlockedIncrement(&RkgDispHandbackStoreFails) == 1) {
      GpuLog('W', "vopmmu: the handback record was NOT written to the device key (subkey %ws, value %ws, REG_BINARY %lu "
             "bytes): status 0x%08lx; a firmware boot failure after a driver reload will report no handback record "
             "(later failures are only counted)", RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_VOPMMU_HANDBACK_STORE_VALUE, Bytes,
             (ULONG)St);
    }
  }
}

uint32_t
RkgVopMmuHandbackLoad (void *Pdo, RKG_VOPMMU_HANDBACK *Out)
{
  UCHAR                            Buf[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + RKG_VOPMMU_HANDBACK_BYTES];
  PKEY_VALUE_PARTIAL_INFORMATION   Info = (PKEY_VALUE_PARTIAL_INFORMATION)Buf;
  UNICODE_STRING                   Value;
  HANDLE                           Key = NULL;
  ULONG                            Len = 0;
  uint32_t                         Why;
  uint32_t                         Magic = 0u;
  uint32_t                         Version = 0u;
  uint32_t                         RecordLen = 0u;
  NTSTATUS                         St;

  if (Out == NULL) {
    return 0u;
  }
  (VOID)RkgVopMmuCalcHandbackUnpack(NULL, 0u, Out);   // 先清零：读不到时 Have 为 0
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    // 读配置管理器要在 PASSIVE：不在就跳过并把原因写出来（对象与当前 IRQL），同一原因只写第一次。
    if (InterlockedIncrement(&RkgDispHandbackLoadFails[RKG_DISP_HB_LOAD_IRQL]) == 1) {
      GpuLog('W', "vopmmu: the handback record was NOT read back: not at PASSIVE level (IRQL %lu, subkey %ws, value %ws); "
             "the link line falls back to this adapter image", (ULONG)KeGetCurrentIrql(),
             RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_VOPMMU_HANDBACK_STORE_VALUE);
    }
    return 0u;
  }
  St = RkgDispHandbackStoreOpen((PDEVICE_OBJECT)Pdo, KEY_QUERY_VALUE, &Key);
  if (!NT_SUCCESS(St)) {
    // 子键不存在 = 本次开机还没交还过，不写日志。其它失败（例如 STATUS_ACCESS_DENIED）不是"没有记录"：原因写出来
    //   （对象：子键、值；字段与取值：状态码），同一原因只写第一次，此后只计数。两种情况都按"读不到存储"处理。
    if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
      if (InterlockedIncrement(&RkgDispHandbackLoadFails[RKG_DISP_HB_LOAD_OPEN]) == 1) {
        GpuLog('W', "vopmmu: the handback record was NOT read back: the device key could not be opened (subkey %ws, value "
               "%ws): status 0x%08lx, treated as no storage to read, so the link line falls back to this adapter image "
               "(later failures are only counted)", RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_VOPMMU_HANDBACK_STORE_VALUE,
               (ULONG)St);
      }
    }
    return 0u;
  }
  RtlInitUnicodeString(&Value, RKG_VOPMMU_HANDBACK_STORE_VALUE);
  St = ZwQueryValueKey(Key, &Value, KeyValuePartialInformation, Info, sizeof(Buf), &Len);
  ZwClose(Key);
  if (!NT_SUCCESS(St)) {
    // 子键在、值查不到：这是一次失败，不是"没有记录"，原因写出来（对象、值、状态码），同一原因只写第一次。
    if (InterlockedIncrement(&RkgDispHandbackLoadFails[RKG_DISP_HB_LOAD_QUERY]) == 1) {
      GpuLog('W', "vopmmu: the handback record was NOT read back: ZwQueryValueKey failed (subkey %ws, value %ws): status "
             "0x%08lx; the link line falls back to this adapter image", RKG_VOPMMU_HANDBACK_STORE_SUB,
             RKG_VOPMMU_HANDBACK_STORE_VALUE, (ULONG)St);
    }
    return 0u;
  }
  // 值的类型与内容不是本驱动写的：把原因、字段与取值写进同一行（标识、版本、长度、类型与字节数）。
  Why = RkgVopMmuCalcHandbackWhy(Info->Data, Info->DataLength);
  RkgVopMmuCalcHandbackHdr(Info->Data, Info->DataLength, &Magic, &Version, &RecordLen);
  if (Info->Type != REG_BINARY) {
    // 类型不对：按"不是一条记录"处置，行里写实际的类型与字节数，以及已经算出的标识、版本与长度项。
    if (InterlockedIncrement(&RkgDispHandbackLoadFails[RKG_DISP_HB_LOAD_TYPE]) == 1) {
      GpuLog('W', "vopmmu: the handback record was NOT read back: the value is not REG_BINARY (type %lu, magic 0x%08lx, "
             "version %lu, length %lu, %lu bytes, subkey %ws, value %ws); a firmware boot failure after a driver reload "
             "will report no handback record", (ULONG)Info->Type, (ULONG)Magic, (ULONG)Version, (ULONG)RecordLen,
             (ULONG)Info->DataLength, RKG_VOPMMU_HANDBACK_STORE_SUB, RKG_VOPMMU_HANDBACK_STORE_VALUE);
    }
    return 0u;
  }
  if (Why != RKG_VOPMMU_HB_WHY_OK) {
    if (InterlockedIncrement(&RkgDispHandbackLoadFails[Why]) == 1) {
      GpuLog('W', "vopmmu: the handback record was NOT read back: %s (magic 0x%08lx, version %lu, length %lu, type %lu, "
             "%lu bytes, subkey %ws, value %ws); a firmware boot failure after a driver reload will report no handback "
             "record", RkgVopMmuCalcHandbackWhyName(Why), (ULONG)Magic, (ULONG)Version, (ULONG)RecordLen,
             (ULONG)Info->Type, (ULONG)Info->DataLength, RKG_VOPMMU_HANDBACK_STORE_SUB,
             RKG_VOPMMU_HANDBACK_STORE_VALUE);
    }
    return 0u;
  }
  return RkgVopMmuCalcHandbackUnpack(Info->Data, Info->DataLength, Out);
}

// 交回完成之后的只读探测（第二行 vopmmu:）：只在接管成功过（FwScanPa 非 0）时读——没接管时 VOP2 可能没被上电，读
// 寄存器有挂总线的风险。这一行的时机是"交回已做完"（分页关掉或停在泄漏状态），由 RkgDispIommuHandback 的每个出口调。
static VOID
RkgDispIommuStopProbe (PRKG_DISP Disp)
{
  if (Disp->Post.FwScanPa != 0) {
    RkgVopMmuProbe('I', "stop", RkgDispVop2ReadReg(Disp, RKG_VOPMMU_VOP2_AXI_LUT_CTRL), NULL);
  }
}

// Vp1Confirmed：第二个口的待机是不是已确认（RkgDispPort1StandbySettle 的结论）。确认了才跳过它的窗口。
_Use_decl_annotations_
static VOID
RkgDispIommuHandback (PGPU_DEVICE Dev, BOOLEAN Vp1Confirmed)
{
  PRKG_DISP        Disp;
  RKG_VOPMMU_PLAN  Plan;
  RKG_VOPMMU_FW_WIN Win[RTL_NUMBER_OF(RkgDispIommuWinAll)];
  ULONG             WinId[RTL_NUMBER_OF(RkgDispIommuWinAll)];
  RKG_VID_MMU_RUN   Run;
  RKG_VOPMMU_STOP_RUN StopRun;
  uint32_t          Bad = 0u;
  uint32_t          CheckOk;
  uint32_t          StopRes;
  ULONG             I;
  ULONG             N = 0u;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  if (RkgVopMmuReady() == 0u) {
    return;                                    // 分页没由本驱动打开：没有要关的，也没有要放的
  }
  if (RkgVopMmuTablePlan(&Plan) == 0u) {
    RkgVopMmuSetReady(0);                      // 就绪而表不在：只把就绪清掉，没有可关的分页
    GpuLog('W', "vopmmu: handback: the aperture is marked ready but the page table is not built; only the ready flag is "
           "cleared (no paging to close, no table to release)");
    RkgDispIommuStopProbe(Disp);
    return;
  }
  // 每个图层窗口读一次使能位与 MST：叠加与光标窗口也在内（快照写回可能把它们重新打开），按"每个使能窗口"核对。
  for (I = 0; I < RTL_NUMBER_OF(RkgDispIommuWinAll); I++) {
    RKG_DISP_LAYER_WIN Lw;
    uint32_t           MstOff = 0u;
    uint32_t           CtrlOff = 0u;

    if (RkgDispCalcLayerWindow(RkgDispIommuWinAll[I], &Lw) == 0u ||
        RkgDispCalcMpoWinRegs(RkgDispIommuWinAll[I], &MstOff, &CtrlOff) == 0u) {
      continue;                                // 窗口表里没有这一块：没有可核的寄存器
    }
    WinId[N] = RkgDispIommuWinAll[I];
    if (RkgDispPwrClusterDown(Disp, WinId[N], "iommu handback") ||
        RkgDispPwrEsmartDown(Disp, WinId[N], "iommu handback")) {
      // 这个窗口的电源域关着（停设备开域超时，PwrPdOff 仍为 1）：它不取数，按"窗口已关"核对，块不读。Cluster 域开着的
      // 窗口照常核；若它仍在扫光圈里的地址（只可能是 PwrPdOff 置 1 之前就打开的窗口），核对不通过、分页不关，页表与
      // 页按泄漏保留（同下面那一条的口径）。
      Win[N].On = 0u;
      Win[N].Pa = 0u;
      Win[N].Len = 0u;
      N++;
      continue;
    }
    Win[N].On = (RkgDispIommuWinIdle(Disp, WinId[N], Vp1Confirmed) != 0u) ? 0u : RkgDispIommuWinOn(Disp, WinId[N]);
    Win[N].Pa = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + MstOff);
    Win[N].Len = 0u;                           // 只核 MST 起点：第二个口的窗口长度
                                               // 没有可靠来源——Port1Win 只在提交时写，交回按固件几何重写时不更新
    N++;
  }
  CheckOk = RkgVopMmuCalcHandbackCheck(&Plan, Win, N, &Bad);
  if (CheckOk == 0u) {
    (VOID)RkgVopMmuCalcStopPlan(0u, 0u, 0u, &StopRun.Plan);
    Dev->Leaked = TRUE;
    RkgVopMmuKeepTable();                      // 表还在被读：同一设备不再重建表，计数加一
    RkgVopMmuSetReady(0);                      // 光圈不再可信：段描述与翻页不可用，重启前不再用光圈
    GpuLog('W', "vopmmu: handback: layer window %lu is enabled with scan address 0x%016llx + 0x%llx, which is not "
           "inside the firmware identity window of the page table (%s, 0x%08llx..0x%08llx, firmware 0x%016llx + 0x%llx): "
           "paging is NOT closed and the page table, its page table pages and the blue screen buffer are kept (leaked on "
           "purpose, vop_mmu paging leaks %lu); the display is left as it is",
           (Bad < N) ? WinId[Bad] : 0xFFFFFFFFu, (ULONGLONG)Win[Bad].Pa, (ULONGLONG)Win[Bad].Len,
           (Plan.Identity != 0u) ? "identity window" : "no identity window",
           (ULONGLONG)((uint64_t)Plan.IdDirFirst << 22), (ULONGLONG)(((uint64_t)Plan.IdDirLast + 1u) << 22),
           (ULONGLONG)Plan.FwScanPa, (ULONGLONG)Plan.FwLen, RkgVopMmuLeakCount());
    RkgDispIommuStopProbe(Disp);
    return;
  }
  // 先屏蔽两组的中断，再经中断同步清认领标志：标志清掉之后 ISR 不再读这两组寄存器。
  RkgVopMmuIrqMask(0);
  if (!RkgDxgkSynchronize(Dev, RkgDispSyncDrain, Dev)) {
    GpuLog('W', "vopmmu: handback: the ISR could not be synchronized after masking both groups (interrupts not "
           "connected, or the callback failed); the claim flag is cleared anyway, no register is read from then on");
  }
  RkgVopMmuIrqClaim(0);
  // 关分页（先排空页错误，见 RkgVopMmuStop），然后把这次的现场写进设备硬件键下的易失值：设备经 PnP 重启会重载驱动
  //   映像、清掉文件级静态，下一次启动的固件启动失败行从这里读回上一次交还的证据。写不进只写一行 'W'，交回照做。
  StopRes = RkgVopMmuStop(1u, &Run, &StopRun);
  RkgVopMmuHandbackSave(Dev->Pdo);
  if (StopRes != 0u) {
    Dev->Leaked = TRUE;
    RkgVopMmuKeepTable();                      // 分页可能还开着：同一设备不再重建表，计数加一
    RkgVopMmuSetReady(0);                      // 同上：就绪不再置着，段描述与翻页不可用
    GpuLog('E', "vopmmu: handback: paging off failed at grp%lu step %lu: both groups stay masked, the page table and the "
           "blue screen buffer are kept (leaked on purpose, vop_mmu paging leaks %lu): reboot required", Run.Group,
           (ULONG)Run.Seq.Step, RkgVopMmuLeakCount());
    RkgDispIommuStopProbe(Disp);
    return;
  }
  RkgVopMmuSetReady(0);
  // 蓝屏缓冲：先撤锁存（两个 DDI 读到空指针按"缓冲不存在"回失败），再改指哑页、解除系统映射、还页。
  InterlockedExchange(&Disp->Bs.BsActive, 0);
  Disp->Bs.BsVa = NULL;
  RkgDispPostBsBufferFree();
  // 页表页、目录页与驱动哑页：分页已关，VOP2 不再按 IOVA 读这张表。
  RkgVopMmuTableTearDown(RkgEng(Dev));
  GpuLog('I', "vopmmu: handback: paging off, both groups int_mask 0, the cursor and blue screen buffers, the page table "
         "pages and the driver dummy page are released; vop2 scans the firmware window by physical address again");
  RkgDispIommuStopProbe(Disp);
}

// 一个视频端口是否正在出帧取数（UNMAP 诊断核对、整卡复位关窗与平面全关等不等 CFG_DONE 用，只读）。
// 第一个口（VP2）那一支经纯函数 RkgDispCalcVp2Scanning：除已接管、未关停之外还要看 Port0VpStandby，PHY0 不出像素时钟
// 时 VP2 不在帧起点取影子寄存器，本口 CFG_DONE 不会自清，判为不出帧（等它只会等满预算）。
uint32_t
RkgDispVpScanning (_In_ PRKG_DISP Disp, _In_ uint32_t Vp)
{
  if (Vp == RKG_DISP_VP0) {
    return (Disp->DpTgt.DpAppliedValid != 0 &&
            (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)) & RKG_DISP_VOP2_VP_STANDBY) == 0u)
               ? 1u
               : 0u;
  }
  if (Vp == RKG_DISP_VP1) {
    return (RkgDispVpLit(Disp, RKG_DISP_PORT1) && Disp->Mon.PortPowerOff[RKG_DISP_PORT1] == 0 &&
            (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP1)) & RKG_DISP_VOP2_VP_STANDBY) == 0u)
               ? 1u
               : 0u;
  }
  if (Vp != RKG_DISP_VP2) {
    return 0u;
  }
  return RkgDispCalcVp2Scanning(RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa), (uint32_t)Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                                (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
                                (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0),
                                RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2)));
}

// Esmart 窗口的 REGION0_CTRL 格式字段（[5:1]）是不是半平面 YUV（格式码 0x04～0x06 与 0x14～0x16）：是时色度平面另有
// 扫描地址 CBR_MST。
static uint32_t
RkgDispWinSemiPlanar (_In_ uint32_t Ctrl)
{
  uint32_t Fmt = (Ctrl >> 1u) & 0x1Fu;

  return ((Fmt >= 0x04u && Fmt <= 0x06u) || (Fmt >= 0x14u && Fmt <= 0x16u)) ? 1u : 0u;
}

// 一个窗口当前归属的 VP 是否正在出帧取数。归属按窗口表的归属字段序号取（RkgDispCalcLayerWinOwner）。
static uint32_t
RkgDispWinVpScanning (_In_ PRKG_DISP Disp, _In_ ULONG Window, _In_ uint32_t PortSel)
{
  return RkgDispVpScanning(Disp, RkgDispCalcLayerWinOwner(PortSel, (uint32_t)Window));
}

// 光圈段 UNMAP 时的在扫窗口诊断核对（下面 RkgDispPagingAperture 的 UNMAP 成功分支调一次）：PASSIVE，只读 VOP2 各窗口的
//   当前生效使能位与 MST，与 [Iova, Iova + Pages * 4096) 相交时打一行 'W'，不改变回码。
static void
RkgDispUnmapScanCheck (void *DevPtr, uint64_t Iova, uint64_t Pages, void *Alloc, int32_t OpSeq)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)DevPtr;
  PRKG_DISP            Disp;
  RKG_VOPMMU_SCAN_WIN  Wins[RTL_NUMBER_OF(RkgDispIommuWinAll)];
  RKG_VOPMMU_UNMAP_HIT Hit;
  uint32_t             PortSel;
  uint32_t             Count = 0u;
  ULONG                I;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->Vop2 == NULL || RkgVopMmuReady() == 0u) {
    return;
  }
  // 下面逐窗口读窗口块，读关着的 Cluster 块会使整机停止响应。两种时候窗口域可能关着，这一次诊断不做：
  //   1. Cluster 域关着或正在关开（PwrPdOff 为 1，报告了显示组件、最后一个出帧的口关停之后）；关电在置位之后的
  //      下一个帧起点才生效，所以读到 0 之后这几笔读不会落在关着的域上。
  //   2. 显示引擎复位进行中（ResetHold 非 0）：AXI 复位把五个域全关（SYS_PD_CTRL 读回 0xff），第 7 步先置分页就绪、
  //      第 8 步才开域，这段时间 PwrPdOff 仍是 0。本函数不取锁，与复位之间没有锁可排序，只能按"复位中"整段跳过。
  // 本函数只写诊断行、不改分页操作的结果，跳过只少一行 W；这两种时候口都已关停，或正被复位停下。
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_DIAG) || InterlockedCompareExchange(&Disp->Reset.ResetHold, 0, 0) != 0) {
    return;
  }
  PortSel = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  for (I = 0; I < RTL_NUMBER_OF(RkgDispIommuWinAll); I++) {
    RKG_DISP_LAYER_WIN Lw;
    ULONG              WinId = RkgDispIommuWinAll[I];
    uint32_t           MstOff = 0u;
    uint32_t           CtrlOff = 0u;
    uint32_t           Ctrl;
    uint32_t           WinOn;

    if (RkgDispCalcLayerWindow(WinId, &Lw) == 0u || RkgDispCalcMpoWinRegs(WinId, &MstOff, &CtrlOff) == 0u) {
      continue;
    }
    Ctrl = RkgDispVop2ReadReg(Disp, Lw.Offset + CtrlOff);
    WinOn = RkgDispIommuWinOn(Disp, WinId);
    RtlZeroMemory(&Wins[Count], sizeof(Wins[Count]));
    Wins[Count].Win = (uint32_t)WinId;
    Wins[Count].Ctrl = Ctrl;
    Wins[Count].Enabled = (WinOn != 0u && RkgDispWinVpScanning(Disp, WinId, PortSel) != 0u) ? 1u : 0u;
    Wins[Count].Mst = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + MstOff);
    if (RkgDispCalcMpoWinIsCluster(WinId) == 0u && RkgDispWinSemiPlanar(Ctrl) != 0u) {
      Wins[Count].SemiPlanar = 1u;
      Wins[Count].UvMst = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + RKG_DISP_WIN_MST_CBCR_OFF);
    }
    Count++;
  }
  if (RkgVopMmuCalcUnmapScanHit(Iova, Pages, Wins, Count, &Hit) == 0u) {
    return;
  }
  for (I = 0; I < Hit.Count && I < RKG_VOPMMU_SCAN_WIN_MAX; I++) {
    const RKG_VOPMMU_UNMAP_ITEM *Item = &Hit.Items[I];

    GpuLog('W', "pg unmap_aperture #%ld overlaps active scanout on window %s: win_en %lu (ctrl 0x%08lx), %s mst "
           "0x%08llx, unmap iova 0x%llx pages %llu (end 0x%llx) alloc %p",
           (LONG)OpSeq, RkgDispCalcMpoWinLabel(Item->Win), (ULONG)Wins[Item->Index].Enabled,
           (ULONG)Wins[Item->Index].Ctrl, (Item->Chroma != 0u) ? "cbcr" : "yrgb", (ULONGLONG)Item->HitMst,
           (ULONGLONG)Iova, (ULONGLONG)Pages, (ULONGLONG)(Iova + (Pages << 12)), Alloc);
  }
}

/* 光圈段的 MAP/UNMAP 应答。段 1 是光圈段：上屏时 VidMm 把这一段后面的页交来（MDL 与 MdlOffset），换下时给哑页。
 * 页表建好时驱动把页写成 VOP2 的页表项，换下时改指 VidMm 给的哑页；不看就绪位（显示引擎复位期间就绪为 0 而表还在，
 * 这段时间的 MAP/UNMAP 也要进表）。写表与清 TLB 在 vopmmu.c，本函数只按 DDI 字段填请求并写日志。
 * 分页 DDI 只接受 STATUS_SUCCESS 与 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER（本路径不写 DMA 缓冲），别的失败码系统按
 * 致命错误处理，所以拒绝也返回 SUCCESS；VidMm 随后认为这一段已经映射（或已经撤下），而表项没有变。这是驱动与 VidMm
 * 记录不一致的错误，第一次写 'E'：对象、字段与取值，之后只计数（n=）。成功前 8 次 'I'，之后 'D'。
 * paging.c 的 BuildPagingBuffer 经 RKG_PG_HOOKS.Aperture 调 RkgDispPagingAperture（原型在 vopmmu.h）。 */
static PCSTR
RkgDispApReasonName (_In_ uint32_t St)
{
  switch (St) {
  case RKG_VOPMMU_AP_SEG:      return "segment id is not 1";
  case RKG_VOPMMU_AP_RANGE:    return "page count is 0 or offset + pages exceeds the aperture";
  case RKG_VOPMMU_AP_MDL:      return "MDL missing, or MDL offset + pages exceeds the MDL page count";
  case RKG_VOPMMU_AP_DUMMY:    return "dummy page is 0 or not page aligned";
  case RKG_VOPMMU_AP_NOTREADY: return "vop_mmu page table not built";
  default:                     return "unknown";
  }
}

void
RkgDispPagingAperture (void *DevPtr, void *Args, int32_t OpSeq, uint32_t IsMapIn)
{
  PGPU_DEVICE                Dev = (PGPU_DEVICE)DevPtr;
  DXGKARG_BUILDPAGINGBUFFER *A = (DXGKARG_BUILDPAGINGBUFFER *)Args;
  LONG                       N = (LONG)OpSeq;
  BOOLEAN                    IsMap = (IsMapIn != 0u) ? TRUE : FALSE;
  RKG_VOPMMU_APREQ Req;
  PMDL             Mdl = NULL;
  PVOID            Alloc = NULL;
  uint64_t         Iova = 0;
  uint32_t         Zapped = 0u;
  uint32_t         St;
  uint32_t         Slot;
  LONG             Nth;
  static LONG      Seen[RKG_VOPMMU_AP_NOTREADY + 1u];   // 每种原因第一次写全（下标 = 结果码）

  RtlZeroMemory(&Req, sizeof(Req));
  Req.Map = IsMap ? 1u : 0u;
  if (IsMap) {
    Req.SegmentId = A->MapApertureSegment.SegmentId;
    Req.OffsetInPages = A->MapApertureSegment.OffsetInPages;
    Req.NumberOfPages = A->MapApertureSegment.NumberOfPages;
    Mdl = A->MapApertureSegment.pMdl;
    Alloc = A->MapApertureSegment.hAllocation;
    Req.HaveMdl = (Mdl != NULL) ? 1u : 0u;
    Req.MdlOffset = A->MapApertureSegment.MdlOffset;
    Req.MdlPages = (Mdl != NULL) ? ((uint64_t)MmGetMdlByteCount(Mdl) >> PAGE_SHIFT) : 0ull;
    Req.CacheCoherent = (uint32_t)A->MapApertureSegment.Flags.CacheCoherent;   // 只进日志：光圈的表项不分缓存属性
    Req.HaveAllocation = (Alloc != NULL) ? 1u : 0u;
    St = RkgVopMmuApertureMap(&Req, Mdl, &Iova, &Zapped);
  } else {
    Req.SegmentId = A->UnmapApertureSegment.SegmentId;
    Req.OffsetInPages = A->UnmapApertureSegment.OffsetInPages;
    Req.NumberOfPages = A->UnmapApertureSegment.NumberOfPages;
    Alloc = A->UnmapApertureSegment.hAllocation;
    Req.HaveAllocation = (Alloc != NULL) ? 1u : 0u;
    Req.DummyPa = (uint64_t)A->UnmapApertureSegment.DummyPage.QuadPart;
    St = RkgVopMmuApertureUnmap(&Req, &Iova, &Zapped);
  }
  if (St != RKG_VOPMMU_AP_OK) {
    Slot = (St <= RKG_VOPMMU_AP_NOTREADY) ? St : RKG_VOPMMU_AP_NOTREADY;
    Nth = InterlockedIncrement(&Seen[Slot]);
    GpuLog((Nth == 1) ? 'E' : 'D',
           "pg %s_aperture #%ld rejected (%s): seg %u off 0x%llx pages %llu mdl %p mdloff %u mdln %llu alloc %p cc %u "
           "dummy 0x%llx ready %u table %u; returned STATUS_SUCCESS (the paging DDI has no failure code for this), so "
           "VidMm counts the range as %s while the vop_mmu entries are unchanged (n=%ld)", IsMap ? "map" : "unmap", N,
           RkgDispApReasonName(St), Req.SegmentId, (ULONG64)Req.OffsetInPages, (ULONG64)Req.NumberOfPages, Mdl,
           Req.MdlOffset, (ULONG64)Req.MdlPages, Alloc, Req.CacheCoherent, (ULONG64)Req.DummyPa, RkgVopMmuReady(),
           (RkgVopMmuTableDirPa() != 0) ? 1u : 0u, IsMap ? "mapped" : "unmapped", Nth);
    return;
  }
  if (IsMap) {
    GpuLog((N <= 8) ? 'I' : 'D',
           "pg map_aperture #%ld: seg %u off 0x%llx pages %llu mdl %p mdloff %u alloc %p cc %u -> iova 0x%llx ready %u%s",
           N, Req.SegmentId, (ULONG64)Req.OffsetInPages, (ULONG64)Req.NumberOfPages, Mdl, Req.MdlOffset, Alloc,
           Req.CacheCoherent, (ULONG64)Iova, RkgVopMmuReady(),
           (Zapped != 0u) ? " (both groups TLB cleared)" : " (TLB clear deferred: done when paging opens)");
  } else {
    RkgDispUnmapScanCheck(Dev, Iova, Req.NumberOfPages, Alloc, (int32_t)N);
    GpuLog((N <= 8) ? 'I' : 'D',
           "pg unmap_aperture #%ld: seg %u off 0x%llx pages %llu alloc %p dummy 0x%llx -> iova 0x%llx ready %u%s", N,
           Req.SegmentId, (ULONG64)Req.OffsetInPages, (ULONG64)Req.NumberOfPages, Alloc, (ULONG64)Req.DummyPa,
           (ULONG64)Iova, RkgVopMmuReady(),
           (Zapped != 0u) ? " (both groups TLB cleared)" : " (TLB clear deferred: done when paging opens)");
  }
}

// ---- 整卡复位返回之前停止对光圈缓冲的扫描 ----------------------------------------------------------------------------
// WDK 要求 DxgkDdiResetFromTimeout 返回时 GPU 不再读写任何内存；系统在返回之后立即对光圈段的分配发
// UNMAP_APERTURE_SEGMENT [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:25-29]。
// 窗口还在扫描光圈缓冲时，UNMAP 把表项改指哑页，AFBC 解码器从哑页读超块头、拼出光圈之外的地址，显示 IOMMU 组 0 停在
// 页错误态。因此返回之前关掉这些窗口并等关窗锁存。等待的预算与可见性关闭一路相同（RkgDispVop2Wait：100 ms、5 ms 一步）。
#define RKG_DISP_TDR_WAIT_MS       100u
#define RKG_DISP_TDR_POLL_MS       5u
#define RKG_DISP_TDR_VP_COUNT      3u     // VP0～VP2（本驱动不用 VP3）

static const uint32_t RkgDispTdrCfgDone[RKG_DISP_TDR_VP_COUNT] = {
  RKG_DISP_CFG_DONE_VP0, RKG_DISP_CFG_DONE_VP1, RKG_DISP_CFG_DONE_VP2
};

typedef struct _RKG_DISP_TDR_SCAN_CTX {
  PRKG_DISP          Disp;
  ULONG              N;                                   // W[] 有效笔数
  uint32_t           CfgVpMask;                           // 要发 CFG_DONE 的 VP（位 = VP 号）
  RKG_DISP_WIN_WRITE W[RKG_DISP_TDR_WIN_MAX * 2u];        // 关窗的使能笔（Esmart 一笔、Cluster 两笔）
} RKG_DISP_TDR_SCAN_CTX;

// 关窗的写组与各口 CFG_DONE：在中断同步里一笔写出，与 ISR 里的翻页完成处理串行（使能笔整组进影子寄存器之后才提交）。
static BOOLEAN
RkgDispTdrScanSync (_In_ PVOID Ctx)
{
  RKG_DISP_TDR_SCAN_CTX *C = (RKG_DISP_TDR_SCAN_CTX *)Ctx;
  uint32_t               Vp;

  if (C->N != 0u) {
    RkgDispVop2WriteTable(C->Disp, C->W, C->N);
  }
  for (Vp = 0u; Vp < RKG_DISP_TDR_VP_COUNT; Vp++) {
    if ((C->CfgVpMask & (1u << Vp)) != 0u) {
      RkgDispVop2WriteReg(C->Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispTdrCfgDone[Vp]);
    }
  }
  return TRUE;
}

// 等 Mask 里各 VP 的 CFG_DONE 提交位自清（位 = VP 号）：预算 RKG_DISP_TDR_WAIT_MS、每 RKG_DISP_TDR_POLL_MS 读一次。
// 回仍未自清的位；*Polls、*Ms、*Cfg 回读的次数、等了多久与最后一次读数。只在 PASSIVE 等；Mask 为 0 或不在 PASSIVE
// （不应发生）时只读一次 CFG_DONE，不等，回 Mask（按没锁存记）。
static uint32_t
RkgDispTdrCfgWait (_In_ PRKG_DISP Disp, _In_ uint32_t Mask, _Out_ ULONG *Polls, _Out_ ULONG *Ms, _Out_ uint32_t *Cfg)
{
  LARGE_INTEGER Interval;
  ULONG64       Start;
  ULONG64       Now;
  ULONG64       Qpc;
  uint32_t      Left;

  *Polls = 0u;
  *Ms = 0u;
  if (Mask == 0u || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    *Cfg = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
    return Mask;
  }
  Interval.QuadPart = -(LONGLONG)(RKG_DISP_TDR_POLL_MS * 10000u);
  Start = KeQueryInterruptTimePrecise(&Qpc);
  for (;;) {
    (*Polls)++;
    *Cfg = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
    Left = *Cfg & Mask;
    Now = KeQueryInterruptTimePrecise(&Qpc);
    *Ms = (ULONG)((Now - Start) / 10000ull);
    if (Left == 0u || *Ms >= RKG_DISP_TDR_WAIT_MS) {
      return Left;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
}

_Use_decl_annotations_
VOID
RkgDispTdrScanStop (PGPU_DEVICE Dev, PCSTR Where)
{
  PRKG_DISP               Disp;
  RKG_DISP_TDR_CLOSE_IN   In;
  RKG_DISP_TDR_CLOSE_PLAN Plan;
  RKG_DISP_TDR_SCAN_CTX   C;
  RKG_VOPMMU_PLAN         ApPlan;
  CHAR                    Txt[640];
  CHAR                    One[96];
  ULONG                   WinId[RKG_DISP_TDR_WIN_MAX];
  uint32_t                PortSel;
  uint32_t                Closed;
  uint32_t                Cfg = 0u;
  uint32_t                Left = 0u;
  uint32_t                Scan = 0u;
  uint32_t                Pend;
  ULONG                   Ms = 0;
  ULONG                   Polls = 0;
  ULONG                   I;
  ULONG                   Port;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->Vop2 == NULL) {
    return;                                    // 没有显示上下文（只渲染）或 VOP2 没映射：没有窗口可关
  }
  if (Where == NULL) {
    Where = "?";
  }
  if (RkgVopMmuReady() == 0u) {
    // 分页没打开：窗口按物理地址读，系统撤下光圈映射不影响 VOP2 读到的内容
    GpuLog('I', "disp.tdr: scanout stop (%s): nothing written: vop_mmu paging is not ready (windows read physical "
           "addresses)", Where);
    return;
  }
  // 三个目标（两个 HDMI 口与目标 2）都置整卡复位关窗标记（下面关窗之前置：调用方持 Disp->Lock，按记录写窗口的路径都持
  // 这把锁，翻页在两个 DDI 执行期间不来）。不只置这一次关了窗口的目标：关着的窗口（显示器关着、源不可见、Cluster 域
  // 关着、目标 2 没点亮）与留着扫固件画面的窗口，翻页记下的主表面同样是复位前的地址，唤醒、恢复与目标 2 点亮的重写会把
  // 窗口开到那里。标记让任何开窗路径都等复位之后的第一笔翻页按可见状态开窗（RkgDispCalcDeskEnPlan）；那笔翻页本来就写
  // 新地址，置着标记不会多关一个窗口。
  for (Port = 0; Port < RKG_DISP_TGT_COUNT; Port++) {
    (VOID)InterlockedExchange(&Disp->Reset.TdrDeskHold[Port], (LONG)RKG_DISP_TDRDESK_OLD);
  }
  GpuLog('I', "disp.tdr: scanout stop (%s): desktop windows held for the first flip after the reset (TdrDeskHold 1 on "
         "ports 0, 1 and target 2): no path opens them before a flip brings a new address", Where);
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    // Cluster 域关着：关域之前已核 WIN_EN 为 0，窗口块此刻不能读写（原因行由 RkgDispPwrWindowBlocked 写）
    GpuLog('I', "disp.tdr: scanout stop (%s): nothing written: the cluster power domains are off (every window was "
           "closed before power off)", Where);
    return;
  }
  // 读窗口之前先等出帧的口上还没锁存的提交。窗口寄存器写进影子寄存器，本口 CFG_DONE 在帧起点自清之前读回的是
  // 生效的旧值（开发板实测；见 docs/display/scanout/port0-takeover/design.md 的"VOP2 寄存器访问层与软件缓存"一节）。
  // 调用方已先清空硬件翻转队列，此后中断不再写窗口；在那之前回放写进影子寄存器、还没锁存的一笔（或关叠加窗口那一步
  // 刚发的一笔）会在下一个帧起点生效：它若打开一个读回关着的窗口，或把窗口换到光圈地址，按旧值做的判定就漏掉这个
  // 窗口，复位返回时它在光圈地址上扫描。等它锁存之后，读回的就是复位返回时的窗口状态。不出帧的口不在帧起点取影子
  // 寄存器，也不读内存，不等。
  for (I = 0u; I < RKG_DISP_TDR_VP_COUNT; I++) {
    if (RkgDispVpScanning(Disp, I) != 0u) {
      Scan |= 1u << I;
    }
  }
  Pend = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) & Scan;
  if (Pend != 0u) {
    Left = RkgDispTdrCfgWait(Disp, Pend, &Polls, &Ms, &Cfg);
    GpuLog((Left == 0u) ? 'I' : 'W', "disp.tdr: scanout stop (%s): cfg_done pending on vp mask 0x%lx before the window "
           "read (a commit not latched yet): %lu poll(s) %lu ms, cfg_done 0x%08lx, %s", Where, (ULONG)Pend, Polls, Ms,
           (ULONG)Cfg, (Left == 0u) ? "latched, the read sees the state at return"
                                    : "NOT latched, the read may miss a window that commit opens");
  }
  RtlZeroMemory(&In, sizeof(In));
  In.MmuReady = 1u;
  if (RkgVopMmuTablePlan(&ApPlan) != 0u && ApPlan.ApertureBase != 0u) {
    In.ApertureBase = ApPlan.ApertureBase;
    In.ApertureSize = (uint64_t)ApPlan.ApertureSize;
  }
  PortSel = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  for (I = 0; I < RTL_NUMBER_OF(RkgDispIommuWinAll) && In.Count < RKG_DISP_TDR_WIN_MAX; I++) {
    RKG_DISP_LAYER_WIN   Lw;
    RKG_DISP_TDR_WIN_IN *W = &In.Win[In.Count];
    uint32_t             MstOff = 0u;
    uint32_t             CtrlOff = 0u;

    if (RkgDispCalcLayerWindow(RkgDispIommuWinAll[I], &Lw) == 0u ||
        RkgDispCalcMpoWinRegs(RkgDispIommuWinAll[I], &MstOff, &CtrlOff) == 0u) {
      continue;
    }
    WinId[In.Count] = RkgDispIommuWinAll[I];
    W->Win = (uint32_t)RkgDispIommuWinAll[I];
    W->On = RkgDispIommuWinOn(Disp, RkgDispIommuWinAll[I]);
    W->Vp = RkgDispCalcLayerWinOwner(PortSel, W->Win);
    W->Scanning = RkgDispVpScanning(Disp, W->Vp);
    W->Addr[RKG_DISP_TDR_ADDR_YRGB] = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + MstOff);
    if (RkgDispCalcMpoWinIsCluster(W->Win) != 0u) {
      // AFBC 的解码器按 AFBCD_HDR_PTR 读超块头；翻页把它与 YRGB_MST 写成同值，这里仍单独核对
      if ((RkgDispVop2ReadReg(Disp, Lw.Offset + RKG_DISP_MPO_CL_CTRL_OFF) & RKG_DISP_MPO_CL_AFBC_ENABLE) != 0u) {
        W->Addr[RKG_DISP_TDR_ADDR_HDR] = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + RKG_DISP_MPO_CL_HDR_PTR_OFF);
      }
    } else if (RkgDispWinSemiPlanar(RkgDispVop2ReadReg(Disp, Lw.Offset + CtrlOff)) != 0u) {
      W->Addr[RKG_DISP_TDR_ADDR_CBCR] = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + RKG_DISP_WIN_MST_CBCR_OFF);
    }
    In.Count++;
  }
  Closed = RkgDispCalcTdrScanClose(&In, &Plan);
  RtlZeroMemory(&C, sizeof(C));
  C.Disp = Disp;
  C.CfgVpMask = Plan.CfgVpMask;
  for (I = 0; I < In.Count; I++) {
    uint32_t Got;

    if ((Plan.CloseMask & (1u << I)) == 0u) {
      continue;
    }
    Got = RkgDispCalcPort0LayerEnWrite(In.Win[I].Win, 0u, &C.W[C.N], 2u);
    C.N += Got;
  }
  if (C.N != 0u || C.CfgVpMask != 0u) {
    if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, RkgDispTdrScanSync, &C)) {
      (VOID)RkgDispTdrScanSync(&C);            // 中断没连上或同步没执行：没有并发的 ISR，直接写
    }
  }
  // 关了桌面窗口的口：清层 0 的几何记录（与 RkgDispDeskClose 同一写法），下一笔翻页写整张窗口表把窗口重开
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    for (I = 0; I < In.Count; I++) {
      if ((Plan.CloseMask & (1u << I)) != 0u && In.Win[I].Win == (uint32_t)Disp->Desk.DeskWin[Port]) {
        InterlockedIncrement(&Disp->Desk.DeskL0Seq[Port]);
        Disp->Desk.DeskL0[Port].Valid = 0u;
        InterlockedIncrement(&Disp->Desk.DeskL0Seq[Port]);
      }
    }
  }
  // 出帧的口等提交位自清：自清表示关窗已在帧起点锁存，此后该口不再读这些缓冲
  Left = RkgDispTdrCfgWait(Disp, Plan.WaitVpMask, &Polls, &Ms, &Cfg);
  // 每个开着的窗口一项：名字、归属 VP、核中的地址（没关的写 YRGB_MST）、处置与关后的使能位读回
  Txt[0] = '\0';
  for (I = 0; I < In.Count; I++) {
    uint32_t Hit = ((Plan.CloseMask & (1u << I)) != 0u) ? 1u : 0u;

    if (In.Win[I].On == 0u) {
      continue;
    }
    (VOID)RtlStringCbPrintfA(One, sizeof(One), "%s%s vp%lu 0x%08llx %s%s", (Txt[0] != '\0') ? ", " : "",
                             RkgDispCalcMpoWinLabel(In.Win[I].Win), (ULONG)In.Win[I].Vp,
                             (ULONGLONG)((Hit != 0u) ? Plan.HitAddr[I] : In.Win[I].Addr[RKG_DISP_TDR_ADDR_YRGB]),
                             (Hit == 0u) ? "kept" : (RkgDispIommuWinOn(Disp, WinId[I]) != 0u) ? "closed (win_en still 1)"
                                                                                                : "closed",
                             (In.Win[I].Scanning != 0u) ? "" : " (vp not scanning)");
    (VOID)RtlStringCbCatA(Txt, sizeof(Txt), One);
  }
  GpuLog('I', "disp.tdr: scanout stop (%s): %lu window(s) closed, %lu write(s); open windows: %s; aperture 0x%08llx + "
         "0x%llx; cfg_done sent on vp mask 0x%lx, waited on vp mask 0x%lx: %lu poll(s) %lu ms, cfg_done 0x%08lx, %s",
         Where, (ULONG)Closed, C.N, (Txt[0] != '\0') ? Txt : "none", (ULONGLONG)In.ApertureBase,
         (ULONGLONG)In.ApertureSize, (ULONG)Plan.CfgVpMask, (ULONG)Plan.WaitVpMask, Polls, Ms, (ULONG)Cfg,
         (Plan.WaitVpMask == 0u) ? "no wait needed" : (Left == 0u) ? "latched" : "NOT latched");
  if (Left != 0u) {
    // 等不到不改返回值（DxgkDdiResetFromTimeout 返回失败即蓝屏）：写出口、等待时长与读回，继续往下做
    GpuLog('W', "disp.tdr: scanout stop (%s): cfg_done did not self clear on vp mask 0x%lx within %lu ms (%lu poll(s), "
           "cfg_done 0x%08lx); the closed windows on those ports may still read the aperture after ResetFromTimeout "
           "returns", Where, (ULONG)Left, Ms, Polls, (ULONG)Cfg);
  }
}

// 整卡复位显示一段的取锁。ResetFromTimeout 与其它 DDI 互斥，驱动自己的线程与工作项不受这一保证：热插拔线程的链路重建
// 持 Disp->Lock 关第二个口（它是最后一个出帧的口时随帧关 Cluster 域），再点亮、重开桌面窗口。显示一段整段持这把锁，
// 关窗的"先核电源域、再读写窗口块"就不会被它插进来；置上 TdrDisplayHold 之后，链路重建在持锁复核时延后到
// RestartFromTimeout 清标记之后（两次 DDI 之间系统撤下光圈映射，重建的图层一步会在旧地址上重开窗口）。
_Use_decl_annotations_
VOID
RkgDispTdrLockEnter (PGPU_DEVICE Dev, ULONG Phase)
{
  PRKG_DISP Disp;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;                                    // 没有显示上下文（只渲染）：没有持锁方，也没有链路重建
  }
  RkgLockAcquire(&Disp->Lock);
  if (Phase == RKG_DISP_TDR_PHASE_RESET) {
    (VOID)InterlockedExchange(&Disp->Reset.TdrRelinkDefers, 0);
    (VOID)InterlockedExchange(&Disp->Reset.TdrDisplayHold, 1);
    GpuLog('I', "disp.tdr: display lock taken (tdr reset): the hotplug thread does not rebuild a link until "
           "RestartFromTimeout (TdrDisplayHold 1)");
  }
}

// 整卡复位显示一段的放锁；RestartFromTimeout 那一次先清 TdrDisplayHold，写出这段复位里延后的链路重建拍数。
_Use_decl_annotations_
VOID
RkgDispTdrLockLeave (PGPU_DEVICE Dev, ULONG Phase)
{
  PRKG_DISP Disp;
  LONG      Was;
  LONG      Defers;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  if (Phase == RKG_DISP_TDR_PHASE_RESTART) {
    Was = InterlockedExchange(&Disp->Reset.TdrDisplayHold, 0);
    Defers = InterlockedExchange(&Disp->Reset.TdrRelinkDefers, 0);
    GpuLog('I', "disp.tdr: display lock released (tdr restart): TdrDisplayHold %ld -> 0, %ld link rebuild beat(s) were "
           "deferred during the reset; the hotplug thread decides again on its next beat", Was, Defers);
  }
  RkgLockRelease(&Disp->Lock);
}

// 整卡复位第一阶段（ResetFromTimeout）的显示一段：调用方是 ddi.c 的 RkgDxgkResetFromTimeout，在取 HwGate 独占、GPU 复位之前
// 调一次。次序与持锁写在下面；几个被调函数各自处理 Dev->Disp 为空（只渲染）。
_Use_decl_annotations_
VOID
RkgDispTdrReset (PGPU_DEVICE Dev)
{
  /* 显示一段的次序：先清硬件翻转队列，再关叠加窗口，再关扫描光圈的窗口，再清帧长引擎，最后放显示组件的引用。
     硬件翻转队列：硬件调度打开时，帧开始中断按目标时刻回放队列里的项，回放写窗口表、扫描地址与 CFG_DONE，可以重开
     已关的窗口，也可以在关窗读完窗口状态之后把窗口换到光圈地址。所以第一步就在中断同步里把队列清空：清空之后中断
     没有可回放的项；ResetFromTimeout 与其它 DDI 互斥（第三级同步），系统在它执行期间不会再交新的翻页入队 [参考: ext-src/
     windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21]。后面两步读到的窗口
     状态就是 ResetFromTimeout 返回时的状态。超时恢复之后系统按只有主平面重新开始，队列里的项不会再有系统认得的目标时刻，
     丢弃、不写日志，日志环指针一并清空（系统随后重建自己的翻页状态）。
     清队列、关叠加窗口与关扫描光圈的窗口整段持 Disp->Lock：第三级同步是系统对它自己发起的调用的保证 [参考: ext-src/
     windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-30]，系统不调度
     驱动自己建的线程与工作项，它们仍然运行 [推断]。
     热插拔线程的链路重建持这把锁关第二个口（它是最后一个出帧的口时随帧关 Cluster 域），再点亮、重开桌面窗口；持锁使
     关窗的"先核电源域、再读写窗口块"不被它插进来。取锁之后置"复位期间"标记（TdrDisplayHold），链路重建持锁复核时见到
     它就延后，直到 RestartFromTimeout 清标记。无限等待成立的前提：持这把锁的驱动线程、工作项在持锁期间都不等系统
     回调、GPU 或另一个 DDI（逐个核对见 docs/kmd/recovery/tdr/design.md）。 */
  RkgDispTdrLockEnter(Dev, RKG_DISP_TDR_PHASE_RESET);
  RkgDispHwfqFlush(Dev->Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESET);
  /* 显示：关掉两个口上还开着的叠加窗口、清掉多平面记录（dispout_mpo.c）。超时恢复之后系统按只有主平面重新开始，
     只列层 0 的翻页不动没列的平面，复位前开着的叠加窗口会一直盖在桌面上。 */
  RkgDispMpoPlanesReset(Dev, "tdr reset");
  /* 显示：ResetFromTimeout 返回时 GPU 不得再读写任何内存，系统在返回之后立即撤下光圈段的映射 [参考: ext-src/windows-driver-docs-ddi/
     wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout.md "-description"]。扫描地址在光圈之内的窗口
     （桌面与叠加，含色度与 AFBC 头地址）在这里关掉，并在出帧的口上等关窗锁存（dispout_core.c）；不能放到
     RestartFromTimeout，撤映射发生在两次调用之间。经恒等窗口的固件画面与驱动自管区的光标继续扫描。等不到锁存只写
     日志，不改回值。持 Disp->Lock（上面取的）：F 状态的工作项（DxgkDdiSetPowerComponentFState 排的，F0 打开
     Cluster 域）与链路重建都持这把锁，与关窗串行；写组经中断同步与 ISR 串行。 */
  RkgDispTdrScanStop(Dev, "tdr reset");
  /* 可变刷新率的帧长引擎：超时恢复不改显示时序，下一帧开始把拉长的帧长写回名义值（清空点不写寄存器；经中断同步，
     不取 Disp->Lock，在锁内调用） */
  RkgDispVrrReset(Dev->Disp, RKG_DISP_VRR_TARGETS, TRUE, RKG_DISP_VRR_RESET_TDR);
  RkgDispTdrLockLeave(Dev, RKG_DISP_TDR_PHASE_RESET);
  /* 超时恢复之后的显示组件引用：窗口已经清掉，关着的口不再需要硬件，全部输出都关时配对。在放锁之后：它取 PwrLock 并调
     DxgkCbSetPowerComponentIdle，持 Disp->Lock 时不调系统回调（dispout_pwr.c）。 */
  RkgDispPwrRelease(Dev, "tdr reset");
}

// 整卡复位第二阶段（RestartFromTimeout）的显示一段：调用方是 ddi.c 的 RkgDxgkRestartFromTimeout（有 TDR 在跑时调一次）。
// 次序同第一阶段的前两步，并在放锁之前清"复位期间"标记。
_Use_decl_annotations_
VOID
RkgDispTdrRestart (PGPU_DEVICE Dev)
{
  /* 显示一段的次序同 ResetFromTimeout：先清硬件翻转队列，再关叠加窗口。
     硬件翻转队列：第二阶段再清一遍，丢弃、不写日志，日志环指针一并清空。两个阶段之间没有第三级同步的保证：
     ResetFromTimeout 返回之后驱动的多数函数可以再被调用 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/
     display/thread-synchronization-and-tdr.md:26]，WDK 只列了清理期的逐出与撤映射，没有写系统不交翻页，所以这段
     间隙里入队的项不能排除；RestartFromTimeout 自己属第三级同步、与其它 DDI 互斥 [参考: ext-src/windows-driver-docs/
     windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:30]，清空之后到返回之前不再有新项。先清队列再关叠加窗口：
     清空之后中断不再回放，关掉的叠加窗口不会被回放重开。
     这一段同样持 Disp->Lock，与驱动自己的线程（热插拔线程的链路重建等）串行；放锁之前清"复位期间"标记，此后链路
     重建按原规则判。 */
  RkgDispTdrLockEnter(Dev, RKG_DISP_TDR_PHASE_RESTART);
  RkgDispHwfqFlush(Dev->Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESTART);
  /* 显示：第二阶段再关一遍叠加窗口、清一遍多平面记录（两个阶段之间不该有叠加翻页，有的话这里收掉），
     系统随后的模式切换与单平面翻页面对的是只有桌面窗口在扫的状态。 */
  RkgDispMpoPlanesReset(Dev, "tdr restart");
  /* 可变刷新率的帧长引擎：第二阶段与第一阶段同一口径，不改时序，下一帧开始写回名义值 */
  RkgDispVrrReset(Dev->Disp, RKG_DISP_VRR_TARGETS, TRUE, RKG_DISP_VRR_RESET_TDR);
  RkgDispTdrLockLeave(Dev, RKG_DISP_TDR_PHASE_RESTART);
}

void
RkgDispFaultTestTry (void *DispPtr, uint32_t Port)
{
  PRKG_DISP               Disp = (PRKG_DISP)DispPtr;
  RKG_DISP_FAULTTEST_PLAN Plan;
  RKG_DISP_VOP2_SETTLE    SOpen;
  RKG_DISP_VOP2_SETTLE    SClose;
  uint32_t                Switch;
  uint32_t                CandWin;
  uint32_t                CandEn;
  uint32_t                Scanning;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  // 开关每次尝试之前重读一次（运行中改值即按新值，不必重启 GPU 设备）：值变了 Refresh 清掉 Done 并写一行 I。
  Switch = (uint32_t)RkgDispFaultTestSwitchRefresh(Disp);
  if (Switch == 0 || InterlockedCompareExchange(&RkgDispFaultTestDone, 0, 0) != 0) {
    return;
  }
  // 注入挑口要看这个口在不在出帧取数：同一判据只在 RkgDispVpScanning 一处（第一个口经纯函数 RkgDispCalcVp2Scanning），
  //   这里按本口对应的 VP 调它，两个口都不再各写一份。
  Scanning = RkgDispVpScanning(Disp, RkgDispPortHw[Port].Vp);
  CandWin = RkgDispCalcVopMmuFaultTestWin(Switch, Port, Disp->Desk.DeskWin[Port]);
  CandEn = (CandWin != 0u) ? RkgDispIommuWinOn(Disp, CandWin) : 1u;
  if (RkgDispCalcVopMmuFaultTestPlan(Switch, RkgVopMmuReady(),
                                     (uint32_t)InterlockedCompareExchange(&RkgDispFaultTestDone, 0, 0),
                                     Port, Scanning, Disp->Desk.DeskWin[Port], CandEn, &Plan) == 0u) {
    return;
  }
  if (InterlockedCompareExchange(&RkgDispFaultTestDone, 1, 0) != 0) {
    return;
  }
  (VOID)RkgDispVop2Settle(Disp, Port, Plan.OpenWrites, Plan.OpenCount, 0u, 0u, NULL, NULL, &SOpen);
  (VOID)RkgDispVop2Settle(Disp, Port, Plan.CloseWrites, Plan.CloseCount, 0u, 0u, NULL, NULL, &SClose);
  GpuLog('I', "vopmmu: fault test (Parameters\\VopMmuFaultTest = %lu): port %lu idle window %s read iova 0x%08llx for one "
         "frame (open ok %u polls %lu %lu ms) and closed (close ok %u polls %lu %lu ms)",
         (ULONG)Switch, (ULONG)Port, RkgDispCalcMpoWinLabel(Plan.Win), (ULONGLONG)Plan.Iova, (UINT)SOpen.Ok, SOpen.Polls,
         SOpen.ElapsedMs, (UINT)SClose.Ok, SClose.Polls, SClose.ElapsedMs);
}

// 停止设备时交还第一个口。顺序固定（步骤表 RkgDispCalcStopNext，主机单测核对）：
//   1. 停热插拔线程并等它退出（无超时）。
//   2. 取消 10 秒重写回并等线程退出（最多 5 秒）。
//   2a. 光标图层绑着时解绑，按快照写回它改过的项（重写回线程没等到也做，理由见 RKG_DISP_STOP_STEP_CURSOR）。
//   2b. 关两个口的 Gamma 表（两条线程已退出，重写回不会再按快照重写 DSP_CTRL）。停止设备把第二个口关输出分成
//       两段时（Port1OffTwoPhase）这一步只关第一个口：第二个口的叠加窗口、光标/桌面图层与 Gamma 事件都在
//       RkgDispPort1OffFinish 的末尾，排在它自己的 link off 之后（旧路径的次序）。
//   3. FirstPortModeset 非 0 时按接管时取的快照写回固件时序（没改过就是写同值）。写回把
//      FwScanPa 与窗口放进同一笔 CFG_DONE，窗口回到 1080p 时不会有一两帧还在扫小模式的缓冲。
//   4. 按扫描地址交还（上面那一段）。写回已换好地址时只改源记录、等 2 帧。
// 两条线程都改共享寄存器（OVL_PORT_SEL、DSP_IF_EN、DSP_IF_CTRL）并各发 CFG_DONE，写回与交还的 CFG_DONE 不能与
// 它们并行，所以先停线程。开关为 0 时没有第 3 步，第一个口只有 Start 那一次只读快照。
// 停设备开域超时之后 PD_ESMART 仍关着时（RkgDispPwrEsmartDown），第一个口的桌面（ESMART2）与光标（ESMART3）都在这个
// 域里，读它的块会使整机停止响应：光标、叠加、写回与交还四步整步跳过，ESMART1～3 的块一概不读不写，写一行 E 说明
// 第一个口没有交回。域开着的正常情况一步不跳，写入序列与没有这一条时相同。
// 本函数不拿 Disp->Lock（dxgkrnl 此刻不并发调显示 DDI；调用者可能持 CtlLock，两者的锁序禁止反序），所以等两条
// 线程退出时不持它们要拿的锁；两条线程都不拿 CtlLock。关表那一步借一次 Disp->Lock（装表层的约定），
// 那时两条线程都已退出，没有别的写入方。第 2 步没等到时不写回（线程可能正在写同一批寄存器），
// 交还照做，RkgDispDestroy 见 Port0RetryThread 非空不放上下文。各步都可重复调，停止设备与 POST 交还各走一次。PASSIVE。
_Use_decl_annotations_
VOID
RkgDispStop (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  ULONG64   Before = 0;
  uint32_t  Step = RKG_DISP_STOP_STEP_BEGIN;
  uint32_t  Joined = 1u;
  BOOLEAN   EsDown;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  // 设备停止之前先把两个口按未连接发给音频驱动，再注销本驱动登记的回调。放在最前面：两条显示
  // 线程这时可能还在动 Tgt[]，而这一份只发本模块自己的快照，不读显示上下文，也不持 Disp->Lock。
  // 之后的音频驱动查询得不到应答，按基本播放工作；下一次启动的第一次状态更新重新登记。
  RkgDispAudioShutdown();
  // 显示组件的活跃引用在这里配对（收到 STOPPED 时已经在那一支里配过，重复调是空操作），并写计数行。
  RkgDispPwrStopDevice(Dev);
  // 交回的四个步骤都要经过 ESMART1～3 的窗口块：光标（ESMART3、第二个口的 ESMART1）、叠加窗口收尾、按快照写回
  // （ESMART2）与换回 ESMART2 后的交还。开域超时（PwrPdOff 仍为 1）而 PD_ESMART 关着时这四步整步跳过，一个块都不碰；
  // 第一个口因此没有交回，屏幕停在最后画面上，由下面这一行 E 说明。
  EsDown = RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART2, "stop");
  if (EsDown) {
    GpuLog('E', "disp: stop: PD_ESMART is off after the power-on timeout: the cursor, overlay, restore and handover "
           "steps are skipped; port 0 is not handed back to the firmware framebuffer");
  }
  // 关闭期间的计数在这里输出一行，用来核对"关闭期间翻页拒绝 0""光标没等满轮询预算"。
  GpuLog('I', "disp: power counters: port 0 off %lu (flips recorded %lu, flips reported %lu), port 1 off %lu (flips recorded "
         "%lu, flips reported %lu), cursor writes skipped %lu, power requests %lu/%lu",
         (ULONG)Disp->Mon.PortPowerOff[RKG_DISP_PORT0], (ULONG)Disp->Mon.OffFlips[RKG_DISP_PORT0],
         (ULONG)Disp->Mon.OffReports[RKG_DISP_PORT0], (ULONG)Disp->Mon.PortPowerOff[RKG_DISP_PORT1],
         (ULONG)Disp->Mon.OffFlips[RKG_DISP_PORT1], (ULONG)Disp->Mon.OffReports[RKG_DISP_PORT1],
         (ULONG)Disp->Mon.CursorSkipped, (ULONG)Disp->Mon.PowerRequests[RKG_DISP_PORT0],
         (ULONG)Disp->Mon.PowerRequests[RKG_DISP_PORT1]);
  for (;;) {
    // 光标那一步：第一个口的光标图层绑着，或还有没写回的读通道号（整组写回之后没重绑）时要走。
    Step = RkgDispCalcStopNext(Step, Disp->FirstPortModeset, Joined,
                               Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound | Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Ctrl1Saved);
    switch (Step) {
      case RKG_DISP_STOP_STEP_HPD:
        RkgDispHpdStop(Dev);
        // 整卡复位之后系统不调 RestartFromTimeout、直接停设备时，复位期间的标记在这里清掉。热插拔线程已经退出，标记没有
        // 读者，不持 Disp->Lock 清（本函数不拿这把锁，见函数头）。
        if (InterlockedExchange(&Disp->Reset.TdrDisplayHold, 0) != 0) {
          GpuLog('I', "disp.tdr: TdrDisplayHold cleared by the device stop (no RestartFromTimeout after the reset), "
                 "%ld link rebuild beat(s) were deferred", InterlockedExchange(&Disp->Reset.TdrRelinkDefers, 0));
        }
        // 整卡复位关窗那几行日志的文件级计数与待写项跨设备停止保留，在这里清掉，下一次启动从第一行写起。此刻热插拔线程与
        // 回 D0 推迟的点亮都已退出，系统不并发调显示 DDI；还连着的垂直同步 DPC 只用 Interlocked* 读清，最多补写一行旧行。
        RkgDispFlipTdrDeskReset();
        RkgDispVidPnTdrHeldReset();
        // 目标 2 已点亮时按断开与关输出的顺序收尾——VP0 待机、清 DP0 的使能位，再关视频流与链路、
        // 控制器下电。线程已经退出，这里没有别的写入方；不给显示器写 DPCD D3（停止设备途中不发 AUX）。
        (VOID)RkgDispDpOutputStop(Disp, "stop");
        // 线程已经退出，再注销连接器的通知与事件回调。顺序要紧：事件回调会把事件置给这条线程，
        // 先解绑再停线程会让线程等一个不再有人置位的事件；解绑入口自己置一次唤醒事件，线程已不在也不影响。
        if (Disp->DpTgt.DpConnStarted) {
          RkgDpConnStop(&Disp->DpTgt.DpConn);
          Disp->DpTgt.DpConnStarted = FALSE;
        }
        break;
      case RKG_DISP_STOP_STEP_RETRY:
        Joined = RkgDispPort0RetryStop(Disp, "stop") ? 1u : 0u;
        break;
      case RKG_DISP_STOP_STEP_CURSOR:
        if (!EsDown) {
          RkgDispCursorStop(Disp);                // 解绑 ESMART3：域关着时它的块不能读也不能写
        }
        break;
      case RKG_DISP_STOP_STEP_GAMMA:
        // 交回固件之前关两个口的叠加窗口并写回两个读通道号。放在这一步：两条线程都已退出，
        // 而整组写回（下一步）要按快照重写窗口块，关窗口必须排在它之前。第一个口没有别的关窗口机会
        // （HwCursor = 0 时光标那一步不会走）。PASSIVE，此时没有别的写入方。
        // 先按复位清单关掉两个口上还开着的全部叠加窗口：第一个口换到 CLUSTER2 桌面且 HwCursor = 1 时叠加窗口没经池
        // 启用，只记在翻页记录里，下面的撤回看不到它们。
        // 第二个口的光标图层是 ESMART1，只有一个口在出帧时也要先撤回它。这两件事与撤回池窗口都读写 ESMART1～3 或
        // 叠加窗口的块（RkgDispCursorLayerUnbind 不查电源域），PD_ESMART 关着时整组不做；RkgDispColorStop 写的是 VP 的
        // DSP_CTRL，照做。
        // 停止设备把第二个口的关输出分成两段时（Port1OffTwoPhase），第二个口自己的叠加窗口、光标图层、桌面窗口与
        // Gamma 事件都排在它自己的 link off 之后（第二段 RkgDispPort1OffFinish 的末尾）。这里只做第一个口的，
        // 第二个口的寄存器一笔不动：旧路径（RkgDispPort1Off 一次做完）的次序是 link off → 光标解绑 → 叠加窗口 →
        // 桌面窗口 → VP1 → PHY1 → TX_ON。
        if (!EsDown) {
          if (Disp->Port1.Port1OffTwoPhase) {
            RkgDispMpoPlanesResetPort(Disp, RKG_DISP_PORT0, "stop");
            RkgDispMpoPoolDisable(Disp, RKG_DISP_PORT0);
          } else {
            RkgDispMpoPlanesReset(Dev, "stop");
            // 第二个口的光标图层（ESMART1）在最上面一层，先撤回它：关窗口并把混合器的 Alpha 与两个读通道号写回绑定前的值。
            // 桌面窗口解绑时已经撤回过的是空操作。
            RkgDispCursorLayerUnbind(Disp, RKG_DISP_PORT1);
            RkgDispMpoPoolDisableAll(Disp);
          }
        }
        // 交回固件之前关两个口的 Gamma 表。两条线程都已退出，此时没有别的写入方；装表层要求持 Disp->Lock。
        RkgLockAcquire(&Disp->Lock);
        if (Disp->Port1.Port1OffTwoPhase) {
          // 第二个口的 Gamma 表在它自己的关输出之后才关（第二段末尾的 RkgDispColorStop 一次写两口的汇总行），
          // 这里只关第一个口的：旧路径里第二个口的关表事件排在 link off、图层解绑、VP1 与 PHY1 之后。
          (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT0);
        } else {
          (VOID)RkgDispColorStop(Disp);
        }
        RkgLockRelease(&Disp->Lock);
        break;
      case RKG_DISP_STOP_STEP_RESTORE:
        // 桌面在 CLUSTER2 时先换回 ESMART2，再按快照整组写回。写回按 ESMART2 的项与端口表的 MST
        // 偏移（0x1C14）写，先换回才不会有"两个窗口都开着"的中间状态；换回失败也继续，写回自己会把 ESMART2
        // 的项写回去，W 行说明硬件当时的样子。已在 ESMART2 时是空操作。PD_ESMART 关着时整步不做：换回与写回都要读
        // ESMART2 的块，Before 保持 0。
        if (!EsDown) {
          (VOID)RkgDispPort0DeskSwitchTo(Disp, RKG_DISP_WIN_ESMART2, "stop");
          Before = RkgDispReadBase(Disp, RKG_DISP_PORT0);   // 交还据此认出地址是写回那一笔换的
          (VOID)RkgDispRestorePort0(Disp, "stop");
        }
        break;
      case RKG_DISP_STOP_STEP_HANDOVER:
        // FirstPortModeset = 0 时没有 RESTORE 那一步，交回固件之前在这里换回（已在 ESMART2 时
        // 是空操作）；交回按"当前桌面窗口"的偏移写，记录必须在 ESMART2 上。PD_ESMART 关着时整步不做：写 ESMART2 的
        // MST 与读回都会碰这个域，第一个口不交回。
        if (!EsDown) {
          (VOID)RkgDispPort0DeskSwitchTo(Disp, RKG_DISP_WIN_ESMART2, "handover");
          RkgDispStopHandover(Dev, Before);
        }
        break;
      default:
        // vop_mmu 的只读探测（第二行）：分页没由本驱动打开时（没接管、或接管失败降级）在这里读一遍，与未接管时
        // 相同。分页打开过的情形由 RkgDispIommuHandback（RkgDispDestroy 在 RkgDispStop 之后调）在关掉分页之后读，
        // 那一行的时机是"交回已做完"。
        if (RkgVopMmuReady() == 0u) {
          RkgDispIommuStopProbe(Disp);
        }
        return;                              // DONE
    }
  }
}

// 空同步例程：借 DxgkCbSynchronizeExecution 与 ISR 互斥，等已经进入的 ISR 退出。
static BOOLEAN
RkgDispSyncDrain (_In_ PVOID Ctx)
{
  UNREFERENCED_PARAMETER(Ctx);
  return TRUE;
}

// 放显示上下文与全部映射（StopDevice / RemoveDevice；StartDevice 失败撤销也经这里）。可重复调。PASSIVE。
// 头文件现在只列了 VOP2 映射；后加的口窗、GRF、CRU 也在这里一起放，免得各单各自漏掉。
// RemoveDevice 的路径没有 GpuQuiesce 清 VOP2 屏蔽，Destroy 必须先关源、排空 ISR 再解映射。
// 入口先调 RkgDispStop 把第一个口交还固件扫描地址（等 2 帧），之后才关源与解映射。
_Use_decl_annotations_
VOID
RkgDispDestroy (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  ULONG     i;
  BOOLEAN   StandbyBefore = FALSE;
  BOOLEAN   Vp1Confirmed = FALSE;
  BOOLEAN   Port1Off = FALSE;

  if (Dev == NULL || Dev->Disp == NULL) {
    return;
  }
  // 内存副本先在这里清掉：后面线程未退出的早退路径会泄漏上下文，Pdo 释放后被复用时不留下旧记录。
  RkgDispScanRecordForget(Dev->Pdo);
  Disp = Dev->Disp;
  // 先停热插拔线程并等它退出。线程会调接上/关输出（拿 Disp->Lock、访问控制器与 PHY 的窗口），
  // 也会读 SYS_GRF 映射；下面交还、解映射、放上下文之前不能有它还在跑。
  RkgDispHpdStop(Dev);
  // 开机那次后台读还没结束（线程被停在读之前）：置结束，等着描述符的系统线程立即返回；之后缓存照旧由 Destroy 清。
  RkgDispPort1EdidEnd(Disp, FALSE);
  // 慢路径等 VOP2 生效的定时器：取消并等回调跑完，之后才解映射与放上下文（同 engine.c 的 AckTimer）。
  if (Disp->Vop2Io.Vop2Timer != NULL) {
    (VOID)ExDeleteTimer(Disp->Vop2Io.Vop2Timer, TRUE, TRUE, NULL);
    Disp->Vop2Io.Vop2Timer = NULL;
  }
  // 按逆序关第二个口：图层 → VP1 待机（接口位与 CRU 一并写回）→ PHY1 复位 → TX_ON 恢复。
  // 关输出入口自己持 Disp->Lock、可重复调。只在本口真点亮过或图层还绑着时做，没点亮的停止不多打日志。
  // 必须在解映射与 device.c 释放光圈映射之前：撤回带 WaitHold，确认 VP1 不再取扫描缓冲。
  Port1Off = ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0 &&
              (Disp->Port1.Port1AppliedValid != 0 || Disp->Port1.Port1LayerBound != 0)) ? TRUE : FALSE;
  if (Port1Off) {
    // 关之前记下"本来就在待机"（VP1 的 DSP_CTRL bit31）。本来就在待机时这一次关没有帧结束可等，
    // 回执不会来，不能据此保留页表。
    StandbyBefore = RkgDispPort1StandbyBefore(Disp);
    // 两段式关第二个口的第一段：按 RkgDispPort1Off 的原次序做 avmute 写入之前的步骤（关表事件、VSI 收尾），再写
    // avmute，但不等待。下面的 RkgDispStop 里有第一个口写回，中间 100 ms 的扰码稳定等待盖过这 50 ms，第二个口的
    // 关输出在它之后接着做完（RkgDispPort1OffFinish）。每一口的写入次序与旧路径逐笔相同，只有两个口的等待并行；
    // 等待时长与出处不变（BSP 的 msleep(50)、厂商驱动的 100 ms）。
    // Port1OffTwoPhase 让 RkgDispStop 的关表那一步只碰第一个口：第二个口的叠加窗口、光标图层、桌面窗口与 Gamma
    // 事件都留到第二段，排在它自己的 link off、图层解绑、VP1 与 PHY1 之后（旧路径的次序）。标记由 RkgDispPort1Mute
    // 置上，RkgDispPort1OffFinish 做完清 0。
    RkgDispPort1Mute(Disp);
  }
  // 先交还第一个口（扫描地址 ≠ FwScanPa 时写回并等 2 帧），再屏蔽中断、排空 ISR、解映射。
  // 顺序要紧：写回要用 VOP2 映射，而 device.c 在 Destroy 之后才放光圈映射与页表。
  RkgDispStop(Dev);
  if (Port1Off) {
    // 第二个口关输出的其余步骤：结算 avmute 的余下等待（通常已过 50 ms，不等），再关链路、图层、VP1、
    // PHY1 与 TX_ON。之后才判待机回执：撤回的硬件步骤都在这一支里做完。
    RkgDispPort1OffFinish(Disp, TRUE);
    // 待机没确认时 VP1 可能还在取扫描缓冲，那时不能把光圈页表还给系统。再关一次、仍没确认时置
    // Dev->Leaked（device.c 随后按它保留页表与池）；关之前已在待机的那一类不算。返回值同时决定交回的窗口核对要不要
    // 跳过第二个口的窗口：只有确认待机的 VP1 才不取数。
    Vp1Confirmed = RkgDispPort1StandbySettle(Dev, StandbyBefore);
  }
  // vop_mmu 的分页：两个口都不再按光圈 IOVA 扫（第一个口已写回固件地址、第二个口在上面关输出或从未点亮），现在关分页、
  // 放页表与蓝屏缓冲。排在 RkgDispStop 之后：它的最后一步刚把第一个口的 MST 写回并确认。
  // 画面回读的取帧缓冲在 vop_mmu 自管区里，与蓝屏缓冲一起放（它只在 0xE10 的锁内被取用，这里已没有并发）。
  RkgDispWbRelease(Disp);
  RkgDispIommuHandback(Dev, Vp1Confirmed);
  // 先屏蔽 FS_FIELD 与系统中断的总线错误位再清指针：源不关会形成电平风暴；先清指针则已取到旧指针的 ISR 会读已解映射
  // 的 VOP2。周期帧通知的行标志 1 也在清指针之前撤掉：ControlInterrupt 只管帧开始（场）位，不关这一位，而清
  // Dev->Disp 之后 ISR 直接返回、没人再清 LINE_FLAG1 的状态位，电平线会一直拉着。
  if (Disp->Vop2 != NULL) {
    // 硬件翻转队列：先清空队列再关中断——ControlInterrupt 看到队列还有项会置保持位、把帧开始（场）中断留着，
    // 而下面解映射与清指针之后没人再认领它。丢弃、不写日志，日志环指针一并清空。
    RkgDispHwfqFlush(Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_DESTROY);
    (VOID)RkgDispControlInterrupt(Dev, DXGK_INTERRUPT_CRTC_VSYNC, FALSE);
    RkgDispPfnMask(Disp);
    RkgDispIrqSysOff(Disp);
  }
  // 显示组件序随上下文失效：停止设备之后系统不再查询这个组件（报告数与节点数由 device.c 清零），这里一并置空，
  // 使 F 状态分派不会落到一个已经放掉的上下文上。
  Dev->RtpmHub.DispComp = RKG_RTPM_INDEX_NONE;
  Dev->Disp = NULL;
  // 已经进入的 ISR 可能已取到 Disp，必须等它退出后才能解映射。未连中断（启动失败撤销等）无法等，记 'W'。
  if (Dev->IrqConnected) {
    if (!RkgDxgkSynchronize(Dev, RkgDispSyncDrain, Dev)) {
      GpuLog('W', "disp: ISR drain failed before unmapping VOP2; an in-flight ISR may use freed state");
    }
  } else {
    GpuLog('W', "disp: interrupts not connected; VOP2 unmapped without draining an in-flight ISR");
  }
  // DPC 侧：清空 Dev->Disp 后 RkgDispDpc 入口直接返回。KeFlushQueuedDpcs 与 engine.c 的引擎强停是同一种 PASSIVE 等待，
  // 放在解映射前，等已排队的 DPC 跑完再释放上下文。
  KeFlushQueuedDpcs();
  // 停设备时的一行合计：队列、日志与计数在这一刻的状态（每 10 秒的统计行只写变化过的层）。放在清记录之前。
  RkgDispHwfqCountsLog(Disp);
  // 可变刷新率的帧长引擎：模式清成 NOMINAL、时序置为过期（上下文随后释放），再每口写一行计数。
  RkgDispVrrReset(Disp, RKG_DISP_VRR_TARGETS, FALSE, RKG_DISP_VRR_RESET_DESTROY);
  RkgDispVrrCountsLog(Disp);
  // 周期帧通知：清表、每目标写一行计数，并等重算比较行的工作项退出后释放它（行标志 1 的使能的撤销在
  // ControlInterrupt 之后、清 Dev->Disp 之前由 RkgDispPfnMask 做过）。
  RkgDispPfnDestroy(Disp);
  // 保持位的工作项：DPC 已排空，之后不会再有新的排队；等它退出（无超时，同 audio 的做法）再反初始化并释放。
  if (Disp->Hwfq.WorkItem != NULL) {
    (VOID)KeWaitForSingleObject(&Disp->Hwfq.WorkIdle, Executive, KernelMode, FALSE, NULL);
    IoUninitializeWorkItem(Disp->Hwfq.WorkItem);
    ExFreePoolWithTag(Disp->Hwfq.WorkItem, RKG_DISP_POOL_TAG);
    Disp->Hwfq.WorkItem = NULL;
  }
  // 硬件翻转队列的记录在 ISR 与 DPC 都排空之后清掉：日志缓冲是系统给的，这里只清本驱动的指针与计数，不写它。
  RkgDispHwfqReset(Disp);
  // RkgDispStop 没等到 10 秒重写回线程退出（已写 E 行）时，线程还会用上下文、Disp->Lock 与 VOP2 映射。
  // 宁漏不放：不解映射、不放上下文（Dev->Disp 已清空，别的路径碰不到它）。
  // 收尾再加一次带上限的等待（同一次取消、同一个 5 秒上限）：线程可能正好做完手上那一次写回。它自己
  // 不退出时照旧保留上下文，计数进停止设备的汇总行。
  (VOID)RkgDispPort0RetryStop(Disp, "destroy");
  if (Disp->Port0.Port0RetryThread != NULL) {
    RkgDispLeakContext++;
    GpuLog('E', "disp: context kept: the port 0 retry thread has not exited, so the vop2 and port windows stay "
           "mapped and the context is leaked on purpose (display context leaks %lu)", RkgDispLeakContext);
    RkgDispStopSummary(Disp);
    GpuLogPersistIfOpen();
    return;
  }
  // 显示组件的 F 状态工作项：停设备只等它 200 ms（RkgDispPwrStopDevice），等不到时它可能还在队列里或正在执行，
  // 例程在入口取到的 Disp 会一直用到退出。与重写回线程同一个处置：仍没退出就不解映射、不放上下文。
  if (!RkgDispPwrWorkRelease(Disp)) {
    RkgDispLeakContext++;
    GpuLog('E', "disp: context kept: the display F state work item has not exited (PwrQueued %ld), so the vop2 and "
           "port windows stay mapped and the context is leaked on purpose (display context leaks %lu)",
           InterlockedCompareExchange(&Disp->Pwr.PwrQueued, 0, 0), RkgDispLeakContext);
    RkgDispStopSummary(Disp);
    GpuLogPersistIfOpen();
    return;
  }
  if (Disp->Vop2 != NULL) {
    MmUnmapIoSpace((PVOID)Disp->Vop2, Disp->Vop2Len);
  }
  if (Disp->Gamma != NULL) {
    MmUnmapIoSpace((PVOID)Disp->Gamma, Disp->GammaLen);
  }
  // vop_mmu 的寄存器窗口：与显示上下文一起放（RkgDispCreate 建的那份）。没映射时是空操作。
  RkgVopMmuDestroy();
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    if (Disp->Hdmi[i] != NULL) {
      MmUnmapIoSpace((PVOID)Disp->Hdmi[i], RKG_DISP_HDMI_WIN_LEN);
    }
    if (Disp->Phy[i] != NULL) {
      MmUnmapIoSpace((PVOID)Disp->Phy[i], RKG_DISP_PHY_WIN_LEN);
    }
  }
  if (Disp->Grf != NULL) {
    MmUnmapIoSpace((PVOID)Disp->Grf, Disp->GrfLen);
  }
  if (Disp->Cru != NULL) {
    MmUnmapIoSpace((PVOID)Disp->Cru, Disp->CruLen);
  }
  // 目标 2：DP0 控制器的寄存器窗口（RkgDispCreate 映射，RkgDpAttach 记在 Dp.Regs/RegsLength）。
  if (Disp->DpTgt.Dp.Regs != NULL) {
    MmUnmapIoSpace((PVOID)Disp->DpTgt.Dp.Regs, Disp->DpTgt.Dp.RegsLength);
  }
  // 翻页诊断的两份记录（非分页池，自己分配的）。转储已在 RkgDiagLogCounters（StopDevice 顺序上
  // 在 Destroy 之前）做过；这里只释放。
  if (Disp->Flip.FlipTrace != NULL) {
    ExFreePoolWithTag(Disp->Flip.FlipTrace, RKG_DISP_POOL_TAG);
    Disp->Flip.FlipTrace = NULL;
  }
  if (Disp->Flip.FlipTrans != NULL) {
    ExFreePoolWithTag(Disp->Flip.FlipTrans, RKG_DISP_POOL_TAG);
    Disp->Flip.FlipTrans = NULL;
  }
  // 释放两个口的 3D 表缓冲（RkgDispStop 已经关表；没分配时是空操作）。
  RkgDispCtmDestroy(Disp);
  RkgDispStopSummary(Disp);
  GpuLog('I', "disp: context destroyed");
  ExFreePoolWithTag(Disp, RKG_DISP_POOL_TAG);
}

// ---- 显示 DDI 挂表 --------------------------------------------------------------------------------------------------
// 各显示 DDI 的实做在 dispout_child.c、dispout_vidpn.c、dispout_flip.c、dispout_post.c 与 dispout_cursor.c；
// 本文件只留蓝屏两个 DDI 的计数包装；停机交回的 DDI 外壳在 device.c（L4：本体 RkgDispPostStopAndRelease
// 成功才停设备）。

// 蓝屏两个 DDI。本体在 dispout_post.c（任意 IRQL、非分页、不拿锁、不分配、不写日志）；本处只计 DDI 次数。
NTSTATUS APIENTRY
RkgDispSystemDisplayEnable (PVOID MiniportDeviceContext, D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
                            PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags, UINT *Width, UINT *Height, D3DDDIFORMAT *ColorFormat)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SYSTEMDISPLAYENABLE);
  }
  return RkgDispPostSystemDisplayEnable(Dev, TargetId, Flags, Width, Height, ColorFormat);
}

VOID APIENTRY
RkgDispSystemDisplayWrite (PVOID MiniportDeviceContext, PVOID Source, UINT SourceWidth, UINT SourceHeight,
                           UINT SourceStride, UINT PositionX, UINT PositionY)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SYSTEMDISPLAYWRITE);
  }
  RkgDispPostSystemDisplayWrite(Dev, Source, SourceWidth, SourceHeight, SourceStride, PositionX, PositionY);
}

// GetChildContainerId 实做在 dispout_child.c。

// VOP2 的第 4 个中断资源（GSIV 188 = SPI 156；188 是 ACPI _CRS 的原始值）。GpuParseResources 解析到它时交到这里。
// 不进 Irq[]，RK3588GPU_IRQ_COUNT 保持 3；中断由 dxgkrnl 按 _CRS 连接，这里只记一行资源信息。
// DXGK_DEVICE_INFO 只给翻译后资源表（hw.c）：Vector 是系统转换后的向量，与原始 GSIV 分开打，避免误读。
// StartDevice 解析资源时 RkgDispCreate 还没跑，GpuDisplay/Vop2Irq 都为 0 时 Dev->Disp 为 NULL：照样只记，不失败、不改缺省路径。
_Use_decl_annotations_
VOID
RkgDispIrqResource (PGPU_DEVICE Dev, PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans)
{
  if (Dev == NULL || Trans == NULL || Trans->Type != CmResourceTypeInterrupt) {
    return;
  }
  GpuLog('I', "disp: vop interrupt resource: gsiv %u (ACPI _CRS), translated vector %u, irql %u affinity %llx %s",
         RKG_DISP_GSIV_VOP2, Trans->u.Interrupt.Vector, Trans->u.Interrupt.Level, (ULONG64)Trans->u.Interrupt.Affinity,
         (Trans->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? "edge" : "level");
}

// ---- 显示控制器电源组件的入口 --------------------------------------------------------------------------------------
// 活跃引用的取与放、STARTED/STOPPED 的配对、F 状态入口、停设备的配对与计数都在 dispout_pwr.c
// （RkgDispPwrEnsure / RkgDispPwrRelease / RkgDispPwrControl / RkgDispPwrFState / RkgDispPwrStopDevice）。
