// idd_render_policy.h：渲染失败恢复的分级状态机与卡死看门狗判定。纯函数 / 纯状态，无 Windows 依赖，
// PC 单测 idd/test/idd_render_policy_test.cpp 直接 include 同一份；rk3588idd.cpp 在 m_PolicyLock 下调用同一份结构。
//
// 参考：learn "EvtIddCxMonitorAssignSwapChain Error Handling" 的 "Suggested approach" 一节
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/idd-evtiddcxmonitorassignswapchain-error-handling.md:27-65]。
// 该页的分级表只有两级：
//   - 当前渲染适配器是硬件适配器、连续 DirectX 失败过多：用 DXGI 找软件适配器，IddCxAdapterSetRenderAdapter 改用它。
//   - 当前渲染适配器是软件适配器、连续失败过多：IddCxReportCriticalError。
// DirectX 错误本身按该页的"简单做法"处理：派链回调回 STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN，或取帧中途
// WdfObjectDelete 交换链，由系统重建。
//
// 本状态机按这张表分三个阶段：Gpu（本 GPU 或其它硬件适配器）→ Warp（已请求软件适配器）→ Critical（已报严重错误，
// 或换宿主名额用完后放弃）。进入下一阶段的输入：
//   - 同一渲染适配器上取帧真失败到 kMaxRenderFailures 次（ClassifySwapChainExit 判定）；
//   - 本宿主的 GPU 实例名额用完（GpuInstanceBook，见下）；
//   - 同一台连续回 ABANDON 到 kMaxAbandons 次（防止无限放弃循环，参考页称之为 endless loop）：Gpu 阶段按表的第一行改软件适配器，
//     软件适配器上进入 Critical；
//   - 已请求软件适配器、超过 kWarpSwitchWaitMs 系统仍把交换链派到硬件适配器（WarpWait，见下）；
//   - 卡死看门狗到期（StallWatch）；
//   - 宿主启动时读到的跨宿主计数：连续 kHostBudgetN 个宿主在本 GPU 上没取到首帧，新宿主从 Warp 阶段开始。
// Warp 阶段里"已请求软件适配器、系统还没有改派"是单独的一段（WarpWait）：这段时间派来的硬件适配器上的链回 ABANDON，
// 不计失败、不计这一台的放弃上限，也不再调 IddCxAdapterSetRenderAdapter（目标没有变）；只受等待时限约束。
// 不重复调用的依据：IddCx.h 中 IddCxAdapterSetRenderAdapter 的注释写"调用时系统会尝试把现有交换链重建到指定的渲染适配器上"、
// IDARG_IN_ADAPTERSETRENDERADAPTER 的注释写它是首选项 [SDK: iddcx/1.10/IddCx.h，IddCxAdapterSetRenderAdapter 与 IDARG_IN_ADAPTERSETRENDERADAPTER]；参考页分级表第一行
// 只要求调一次。两处都没有要求系统改派之前反复调用。
// 进入 Critical 时受换宿主名额约束（kMaxRecyclesPerWindow）：名额内调 IddCxReportCriticalError；名额用完写 RECOVER_GIVEUP，
// 此后仍然接收交换链取帧，不再放弃，也不回 ABANDON 以外的错误码（开发板实测：派链回调回 ABANDON 以外的错误码时
// 宿主进程被结束，进入约 5 s 一轮的重启循环；参考页与 IddCx.h 都没有写这一行为）。
// IddCx.h 与参考页都没有"放弃次数上限"；kMaxAbandons 是本驱动为避免无限循环设的上限，不是系统的规定。
//
// 阈值的来源：参考页的示例判据是"1 分钟内 5 次"。下列数值都沿用开发板上调定的现值，来源写在各常量的注释里。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-DRV-RECOV-STAGE、VDP-DRV-RECOV-GPU、VDP-DRV-RECOV-FAIL、VDP-DRV-RECOV-WATCH
#pragma once
#include <cstdint>

namespace rkidd
{

// ---- 阈值（全部集中在这里） ----------------------------------------------------------------------------------------
// 同一渲染适配器上真失败到这么多次就进入下一阶段。开发板实测调定（参考页示例为 5 次）。
static constexpr uint32_t kMaxRenderFailures = 4;
// 一个宿主进程最多在几个 GPU 实例上接收交换链；第 N+1 个起改用 WARP（软件键 GpuInstancesPerHost，0 = 不限）。
// 开发板实测：GPU 实例在本宿主交换链下被移除到第 4 次后再也没有派链、dwm 反复崩溃，只有换宿主能恢复；交换链在 WARP
// 上时的移除不累计，所以 N = 3 有效。缺省不能改为 0：关闭名额时第 4 次移除后卡住约 70 s，靠看门狗换宿主才恢复。
// 累积的状态属于 Windows（IddCx、D3D 运行时等）还是宿主里加载的本项目 D3D 用户态驱动，未确定；这里只作状态机的输入。
static constexpr uint32_t kDefaultGpuInstancesPerHost = 3;
// 同一台最多连续回几次 ABANDON（这台取到首帧后清零；从 Gpu 阶段进入 Warp 时各台从 0 重计）。到上限时 Gpu 阶段改软件
// 适配器，软件适配器上进入 Critical。请求软件适配器的那次放弃与等待改派期间的放弃都不计入。本驱动设的上限，
// 数值沿用开发板上调定的 3。
static constexpr uint32_t kMaxAbandons = 3;
// 请求软件适配器之后等系统改派的时限：自请求时刻起超过它，派来的链仍在硬件适配器上，即"改用软件适配器没有生效"，
// 进入 Critical。无参考：IddCx.h 与参考页都没有写改派要多久。依据开发板实测：请求后系统约 3.8 s（1 台）、约 4.5 s
// （4 台，最后一次放弃之后 4.4 s）才把交换链派到软件适配器上，其间每台仍在旧 GPU 上派链两次。取 30 s 留足余量，
// 并短于看门狗的 kStallRecycleMs：系统一直派硬件适配器时由这里先判出，原因与看门狗的"没有派链"分开。
static constexpr uint64_t kWarpSwitchWaitMs = 30000;
// 放弃计数的台数：与虚拟显示器的槽数（idd_vmon_policy.h 的 kSlotCount）相同，rk3588idd.cpp 用 static_assert 核对。
static constexpr uint32_t kRecoverySlots = 4;
// 连续几个宿主在本 GPU 上没取到首帧，新宿主就从 Warp 阶段开始。开发板实测：UMDF 放了 5 次重启、第 6 次崩溃后设备脱机，
// 3 留 2 次余量。
static constexpr uint32_t kHostBudgetN = 3;
// 看门狗：计时开始后这么久仍没有交换链取到首帧就进入 Critical。开发板实测：GPU 移除后正常恢复最长 34.1 s，另有 27.6 s；
// 25 s 会在正常恢复中途换宿主，所以取 60 s。
static constexpr uint64_t kStallRecycleMs = 60000;
// 出错退出与系统的 UNASSIGN 相隔不超过这个间隔时视为系统主动收回（开发板实测相隔 0～6 ms，先后不定）。
static constexpr uint64_t kUnassignRaceMs = 1000;
// 换宿主名额。IddCxReportCriticalError 之后宿主按 UMDF 重启策略重启（IddCx.h 中该函数的注释）；UMDF 最多重启 5 次，
// 距上次失败满 30 分钟错误计数才复位（learn "Using Device Pooling in UMDF Drivers"）。一个 30 分钟窗口里最多主动换 2 次，
// 给真崩溃留 3 次（与 kHostBudgetN 相加不超过 5）。
static constexpr uint32_t kMaxRecyclesPerWindow = 2;
static constexpr uint64_t kRecycleWindowMs = 30ull * 60 * 1000;
static_assert(kMaxRecyclesPerWindow + kHostBudgetN <= 5, "recycles + cross-host budget must fit UMDF's 5 restarts");

// DXGI_ERROR_ACCESS_LOST：交换链已被系统收回（模式、拓扑切换，learn IddCxSwapChainReleaseAndAcquireBuffer；
// IddSampleDriver 遇到它直接退出取帧循环）。
static constexpr uint32_t kAccessLost = 0x887a0026u;
// 取到过帧且活过这么久的交换链算健康，退出时清零失败计数（开发板上调定）。
static constexpr uint64_t kHealthySwapChainMs = 10000;

// IddCxReportCriticalError 的主码（有效 0～0xff，IddCx 加 0x100 后交给 WER，IddCx.h 中 IDARG_IN_REPORTCRITICALERROR 的注释）。
// 参考页要求每类错误用不同的主码。次码是本次换宿主在窗口内的序号。
enum class CriticalReason : uint32_t
{
    Stall = 0x10,          // 看门狗：路径活动、长时间没有首帧
    WarpFailures = 0x11,   // 软件适配器上也连续失败
    NoWarp = 0x12,         // 要改软件适配器，但没有可用的软件适配器（没找到 WARP，或 NoSetRenderAdapter = 1）
    AbandonLimit = 0x13,   // 放弃次数到上限，系统仍不能给出可用的交换链
    WarpNotApplied = 0x14, // 已请求软件适配器，超过 kWarpSwitchWaitMs 系统仍把交换链派到硬件适配器
};

inline const char* CriticalReasonName(CriticalReason r)
{
    switch (r)
    {
    case CriticalReason::Stall: return "stall";
    case CriticalReason::WarpFailures: return "warp-failures";
    case CriticalReason::NoWarp: return "no-software-adapter";
    case CriticalReason::AbandonLimit: return "abandon-limit";
    case CriticalReason::WarpNotApplied: return "software-adapter-not-applied";
    }
    return "?";
}

// ---- 取帧线程退出的分类 --------------------------------------------------------------------------------------------
enum class FailureAction
{
    Ignore,   // 不是本驱动或渲染设备的失败：系统收回、停止请求
    Reset,    // 健康的链结束：清零
    Count,    // 真失败：记一次
};

// hr：线程退出时的 HRESULT（SetDevice、取帧或交还失败的返回值；正常收场为 S_OK）。
// deviceReason：本链 D3D 设备的 GetDeviceRemovedReason（设备完好为 S_OK）。
// stopped：退出前已收到停止请求（UNASSIGN、新 ASSIGN、显示器离开）。
// 开发板实测（4 台虚拟显示器）：每台到达后系统先派交换链、几毫秒内又收回（UNASSIGN 与 SetDevice 回 0x887a0026 相隔
// 0～2 ms），拓扑定下来后又一次收回所有正在取帧的链。这些都是系统重配，渲染设备完好，不算失败；设备已移除时仍算。
// 一直收回、一直收不到帧的情形由卡死看门狗处理。
inline FailureAction ClassifySwapChainExit(uint32_t hr, uint32_t deviceReason, bool stopped, bool hadFrames, uint64_t elapsedMs)
{
    if (stopped) { return FailureAction::Ignore; }
    if (hadFrames && elapsedMs >= kHealthySwapChainMs) { return FailureAction::Reset; }
    if ((hr & 0x80000000u) == 0) { return FailureAction::Ignore; }
    if (hr == kAccessLost && (deviceReason & 0x80000000u) == 0) { return FailureAction::Ignore; }
    return FailureAction::Count;
}

// 失败计数按渲染适配器计：派链换了渲染适配器就从 0 重计。
struct RenderFailureBudget
{
    uint64_t luid = 0;        // 当前计数所属的渲染适配器（LUID 打包：HighPart << 32 | LowPart）
    uint32_t failures = 0;

    void OnAssign(uint64_t renderLuid)
    {
        if (luid != renderLuid) { luid = renderLuid; failures = 0; }
    }
    void OnExit(uint64_t renderLuid, FailureAction action)
    {
        // 旧渲染适配器上的线程可能在新适配器接收交换链之后才退出，它的结果不记到新适配器头上。
        if (renderLuid != luid) { return; }
        if (action == FailureAction::Reset) { failures = 0; }
        else if (action == FailureAction::Count && failures < kMaxRenderFailures) { failures++; }
    }
    bool Exhausted() const { return failures >= kMaxRenderFailures; }
};

// 本宿主接收过几个 GPU 实例。GPU 重启后 LUID 必变；TDR、dwm 重启、同一 LUID 重复派链不算新实例。
struct GpuInstanceBook
{
    uint32_t perHost = kDefaultGpuInstancesPerHost;   // 0 = 不限
    uint32_t instances = 0;
    uint64_t lastGpu = 0;                             // 0 = 还没有接收过 GPU 实例（真实适配器的 LUID 不为 0）

    bool IsNew(uint64_t luid) const { return luid != lastGpu; }
    bool QuotaUsed() const { return perHost != 0 && instances >= perHost; }
    void Record(uint64_t luid) { instances++; lastGpu = luid; }
};

// 换宿主计数在当前时刻还算几次：距上次换宿主满 kRecycleWindowMs，或 nowMs < lastMs（GetTickCount64 从 0 重新计 =
// 开发板重启过）就作废。
inline uint32_t EffectiveRecycles(uint32_t recycles, uint64_t lastMs, uint64_t nowMs)
{
    if (recycles == 0 || nowMs < lastMs || nowMs - lastMs >= kRecycleWindowMs) { return 0; }
    return recycles;
}

inline bool MayRecycle(uint32_t effectiveRecycles) { return effectiveRecycles < kMaxRecyclesPerWindow; }

// ---- 跨宿主的记录（落盘为一个文件，宿主启动时读入） -----------------------------------------------------------------
// 宿主进程随时可能被结束（UMDF 的帧超时、IddCxReportCriticalError），进程内的状态随之丢失；下面几项要跨宿主保留。
struct HostRecord
{
    uint64_t gpuLuid = 0;             // hostsWithoutFrame 记在哪个 GPU 上（换了 LUID 就从 1 重计）
    uint32_t hostsWithoutFrame = 0;   // 连续几个宿主在这个 GPU 上进了取帧循环、却没取到首帧
    uint32_t recycles = 0;            // 窗口内已主动换宿主几次
    uint64_t recycleTickMs = 0;       // 最近一次换宿主时的 GetTickCount64
};

// ---- 分级状态机 ----------------------------------------------------------------------------------------------------
enum class RecoveryStage : uint8_t
{
    Gpu,        // 用硬件渲染适配器（本 GPU，或系统给的其它硬件适配器）
    Warp,       // 已请求软件适配器（WARP）
    Critical,   // 已调 IddCxReportCriticalError，或换宿主名额用完而放弃：此后仍然接收，不再放弃
};

inline const char* RecoveryStageName(RecoveryStage s)
{
    switch (s)
    {
    case RecoveryStage::Gpu: return "gpu";
    case RecoveryStage::Warp: return "warp";
    case RecoveryStage::Critical: return "critical";
    }
    return "?";
}

// 派链回调的动作
enum class AssignAction
{
    Accept,          // 建设备、接收
    AcceptNewGpu,    // 新的 GPU 实例：已记账；调用方把"本 GPU"与首选渲染适配器改为它，再接收
    Abandon,         // 回 ABANDON，渲染适配器不变（DirectX 错误，由系统重建）
    AbandonToWarp,   // 调用方 IddCxAdapterSetRenderAdapter(WARP)，再回 ABANDON
    ReportCritical,  // 调用方先落盘 HostRecord，再 IddCxReportCriticalError(reason)
    GiveUp,          // 换宿主名额用完：调用方写 RECOVER_GIVEUP，然后仍然接收
};

inline const char* AssignActionName(AssignAction a)
{
    switch (a)
    {
    case AssignAction::Accept: return "accept";
    case AssignAction::AcceptNewGpu: return "accept-new-gpu";
    case AssignAction::Abandon: return "abandon";
    case AssignAction::AbandonToWarp: return "abandon-to-warp";
    case AssignAction::ReportCritical: return "report-critical";
    case AssignAction::GiveUp: return "give-up";
    }
    return "?";
}

// 为什么进入下一阶段（写日志用）
enum class StageCause : uint8_t
{
    None,
    Failures,        // 本渲染适配器上真失败到 kMaxRenderFailures
    GpuQuota,        // 本宿主的 GPU 实例名额用完
    StillOnGpu,      // 已请求软件适配器，超过等待时限系统仍把交换链派到硬件适配器
    NoDevice,        // 本渲染适配器上建不了 D3D 设备
    ThreadFailed,    // 取帧线程起不来
    CrossHost,       // 宿主启动时读到连续 kHostBudgetN 个宿主没取到首帧
    WaitingForWarp,  // 已请求软件适配器、等待时限内系统仍派硬件适配器：放弃，不计失败与放弃上限
};

inline const char* StageCauseName(StageCause c)
{
    switch (c)
    {
    case StageCause::None: return "none";
    case StageCause::Failures: return "render-failures";
    case StageCause::GpuQuota: return "gpu-instance-quota";
    case StageCause::StillOnGpu: return "still-on-hardware-adapter";
    case StageCause::NoDevice: return "no-d3d-device";
    case StageCause::ThreadFailed: return "thread-start-failed";
    case StageCause::CrossHost: return "cross-host-budget";
    case StageCause::WaitingForWarp: return "waiting-for-software-adapter";
    }
    return "?";
}

struct AssignDecision
{
    AssignAction action = AssignAction::Accept;
    StageCause cause = StageCause::None;
    CriticalReason critical = CriticalReason::Stall;   // action 为 ReportCritical / GiveUp 时有效
    uint32_t recycle = 0;                              // ReportCritical：本次是窗口内第几次换宿主（1 起）
    // 等待改派（WarpWait）的结果，写日志用：
    bool firstForSlot = false;   // cause 为 WaitingForWarp 的放弃：这台在本次等待中的第一次（调用方只在这一次写原因行）
    bool warpArrived = false;    // 本次派链结束了等待：请求软件适配器之后第一条派在软件适配器上的链
    uint64_t waitedMs = 0;       // 自请求起等了多久（WaitingForWarp 的放弃、warpArrived、cause 为 StillOnGpu 时有效）
    uint32_t waitAbandons = 0;   // 等待期间在硬件适配器上放弃的次数，各台合计（同上）
};

// 已请求软件适配器、系统还没有把交换链派到软件适配器上的那一段。
struct WarpWait
{
    bool waiting = false;
    uint64_t sinceMs = 0;       // 请求时刻（GetTickCount64）
    uint32_t abandons = 0;      // 这段时间在硬件适配器上回 ABANDON 的次数，各台合计（请求那次不算）
    uint32_t loggedSlots = 0;   // 位 i 置 1：第 i 台在这段时间已写过一次原因行

    void Start(uint64_t nowMs) { waiting = true; sinceMs = nowMs; abandons = 0; loggedSlots = 0; }
    uint64_t Waited(uint64_t nowMs) const { return nowMs >= sinceMs ? nowMs - sinceMs : 0; }
};

// 失败注入（只用于验证恢复路径，软件键 InjectWarpDeviceFailures）：渲染适配器是软件适配器时，接下来 remaining 次建设备
// 判为失败。调用方在 m_PolicyLock 下取（4 台的派链回调可能并发），判为失败后走与真实失败相同的 OnNoDevice。
struct WarpDeviceFailureInjection
{
    uint32_t remaining = 0;

    bool Take(bool renderIsWarp)
    {
        if (!renderIsWarp || remaining == 0) { return false; }
        remaining--;
        return true;
    }
};

// 派链回调交给状态机的输入
struct AssignInput
{
    uint64_t luid = 0;            // RenderAdapterLuid（打包）
    bool renderIsWarp = false;    // 是软件适配器（WARP）
    bool renderIsOurGpu = false;  // 是本 GPU（IsOurGpuLuid）
    bool canUseWarp = false;      // 能改用软件适配器：找到了 WARP，且 NoSetRenderAdapter 不为 1，且 IddCxAdapterSetRenderAdapter 可用
    uint64_t nowMs = 0;           // GetTickCount64（换宿主名额用）
    uint32_t slot = 0;            // 台号（小于 kRecoverySlots）：放弃计数按台记
};

struct RecoveryPolicy
{
    RecoveryStage stage = RecoveryStage::Gpu;
    GpuInstanceBook book;
    RenderFailureBudget failures;
    // 每台连续回 ABANDON 的次数（这台取到首帧清零）；全驱动只有这一组放弃计数。按台记：参考页说的是监视交换链的失败循环，
    // 4 台在新 GPU 实例上几乎同时派链时，各台各放弃一次是一次换 WARP，不是连续失败。
    uint32_t abandons[kRecoverySlots] = {};
    HostRecord record;            // 跨宿主记录（宿主启动时读入，变化时由调用方落盘）
    bool hostArmed = false;       // 本宿主已在本 GPU 上记过一次"没取到首帧"
    WarpWait wait;                // Warp 阶段里等系统改派的那一段

    // 宿主启动（适配器初始化）：按跨宿主记录决定从哪个阶段开始。返回 true = 从 Warp 开始（调用方随即请求软件适配器，
    // 等待改派从 nowMs 起算）。
    bool OnHostStart(const HostRecord& r, bool ourFound, uint64_t ourGpu, bool canUseWarp, uint64_t nowMs)
    {
        record = r;
        if (stage == RecoveryStage::Gpu && ourFound && canUseWarp && r.gpuLuid == ourGpu && r.hostsWithoutFrame >= kHostBudgetN)
        {
            stage = RecoveryStage::Warp;
            wait.Start(nowMs);
            return true;
        }
        return false;
    }

    // 适配器重建（设备离开 D0 再进入）之后复位。复位阶段、失败预算、各台的放弃计数与等改派的一段：这四项按旧适配器上的
    // 交换链与首选渲染适配器记，系统已随旧适配器收回这些交换链；新适配器要在报显示器之前重新设首选渲染适配器，所以从 Gpu
    // 阶段起，再由 OnHostStart 按跨宿主记录决定是否直接从 Warp 开始。保留 GPU 实例账本（名额按宿主进程记，换适配器不是换
    // 宿主）、hostArmed（本宿主已在本 GPU 上记过一次"没取到首帧"）与跨宿主记录（下一次 OnHostStart 重新读入并覆盖）。
    void OnAdapterReinit()
    {
        stage = RecoveryStage::Gpu;
        failures = RenderFailureBudget{};
        for (uint32_t& a : abandons) { a = 0; }
        wait = WarpWait{};
    }

    // 进入 Critical：名额内回 ReportCritical（并记一次换宿主），名额用完回 GiveUp。已在 Critical 时回 Accept。
    AssignDecision Escalate(CriticalReason reason, StageCause cause, uint64_t nowMs)
    {
        AssignDecision d;
        d.cause = cause;
        d.critical = reason;
        if (stage == RecoveryStage::Critical) { d.action = AssignAction::Accept; return d; }
        stage = RecoveryStage::Critical;
        wait = WarpWait{};
        const uint32_t n = EffectiveRecycles(record.recycles, record.recycleTickMs, nowMs);
        if (!MayRecycle(n))
        {
            record.recycles = n;
            d.action = AssignAction::GiveUp;
            return d;
        }
        record.recycles = n + 1;
        record.recycleTickMs = nowMs;
        d.action = AssignAction::ReportCritical;
        d.recycle = n + 1;
        return d;
    }

    // 连续放弃到 kMaxAbandons 次即参考页所说的"连续失败过多"，按当前阶段处理：硬件适配器上（Gpu 阶段）改软件适配器，
    // 软件适配器上（Warp 阶段，或渲染适配器本身是 WARP）进入 Critical。所以放弃上限不会越过分级表第一行。
    // Warp 阶段里派到硬件适配器上的链不走这里，走 WaitForWarp。
    bool OnSoftwareStage(const AssignInput& in) const { return stage != RecoveryStage::Gpu || in.renderIsWarp; }

    // Warp 阶段、派来的链在硬件适配器上：系统还没有按请求改派。等待时限内回 ABANDON，不计失败、不计这一台的放弃上限，
    // 不再请求软件适配器；超过时限进入 Critical（改用软件适配器没有生效）。改派到达之后系统又派回硬件适配器时，
    // 从这一次重新计时，仍不再请求：首选仍是 WARP，目标没有变 [推断：IddCx.h 写它是首选项，系统可另选]。
    AssignDecision WaitForWarp(const AssignInput& in)
    {
        if (!wait.waiting) { wait.Start(in.nowMs); }
        const uint64_t waited = wait.Waited(in.nowMs);
        if (waited >= kWarpSwitchWaitMs)
        {
            const uint32_t n = wait.abandons;
            AssignDecision d = Escalate(CriticalReason::WarpNotApplied, StageCause::StillOnGpu, in.nowMs);
            d.waitedMs = waited;
            d.waitAbandons = n;
            return d;
        }
        wait.abandons++;
        const uint32_t bit = 1u << in.slot;
        AssignDecision d;
        d.action = AssignAction::Abandon;
        d.cause = StageCause::WaitingForWarp;
        d.firstForSlot = (wait.loggedSlots & bit) == 0;
        wait.loggedSlots |= bit;
        d.waitedMs = waited;
        d.waitAbandons = wait.abandons;
        return d;
    }

    // 回一次 ABANDON，渲染适配器不变。
    AssignDecision Abandon(const AssignInput& in, StageCause cause)
    {
        uint32_t& n = abandons[in.slot];
        if (n >= kMaxAbandons)
        {
            if (!OnSoftwareStage(in)) { return ToWarp(in, cause); }
            return Escalate(CriticalReason::AbandonLimit, cause, in.nowMs);
        }
        n++;
        AssignDecision d;
        d.action = AssignAction::Abandon;
        d.cause = cause;
        return d;
    }

    // 硬件适配器上要改软件适配器：能改就 AbandonToWarp（调用方调一次 IddCxAdapterSetRenderAdapter），不能改（没有 WARP、
    // NoSetRenderAdapter）直接进入 Critical。从 Gpu 阶段进入 Warp 不受放弃上限约束，各台放弃计数清零，这次放弃也不计入；
    // 等待改派从这一刻起算。已在 Warp 阶段时不再请求，按等待改派处理。
    AssignDecision ToWarp(const AssignInput& in, StageCause cause)
    {
        if (!in.canUseWarp) { return Escalate(CriticalReason::NoWarp, cause, in.nowMs); }
        if (stage != RecoveryStage::Gpu) { return WaitForWarp(in); }
        stage = RecoveryStage::Warp;
        for (uint32_t& a : abandons) { a = 0; }
        wait.Start(in.nowMs);
        AssignDecision d;
        d.action = AssignAction::AbandonToWarp;
        d.cause = cause;
        return d;
    }

    // 派链回调：建设备之前调用。
    AssignDecision OnAssign(const AssignInput& in)
    {
        if (stage == RecoveryStage::Critical) { failures.OnAssign(in.luid); return AssignDecision{}; }
        if (in.renderIsWarp)
        {
            failures.OnAssign(in.luid);
            AssignDecision d;
            if (wait.waiting)
            {
                d.warpArrived = true;
                d.waitedMs = wait.Waited(in.nowMs);
                d.waitAbandons = wait.abandons;
                wait = WarpWait{};
            }
            // 参考页第二行：软件适配器上连续失败过多 → 报严重错误
            if (failures.Exhausted())
            {
                AssignDecision e = Escalate(CriticalReason::WarpFailures, StageCause::Failures, in.nowMs);
                e.warpArrived = d.warpArrived;
                e.waitedMs = d.waitedMs;
                e.waitAbandons = d.waitAbandons;
                return e;
            }
            return d;
        }
        // 以下渲染适配器都是硬件适配器（本 GPU 或系统给的其它硬件适配器）。
        // 已请求软件适配器：系统还没改派。失败计数不切到这个硬件适配器上，软件适配器上的计数保持（只有派在软件适配器上的链
        // 才增加它，也只有它们才把它清零）。
        if (stage == RecoveryStage::Warp) { return WaitForWarp(in); }
        failures.OnAssign(in.luid);
        // 参考页第一行：连续失败过多 → 改软件适配器。
        if (in.renderIsOurGpu && book.IsNew(in.luid) && book.QuotaUsed()) { return ToWarp(in, StageCause::GpuQuota); }
        if (failures.Exhausted()) { return ToWarp(in, StageCause::Failures); }
        AssignDecision d;
        if (in.renderIsOurGpu && book.IsNew(in.luid))
        {
            book.Record(in.luid);
            d.action = AssignAction::AcceptNewGpu;
        }
        return d;
    }

    // 派链回调里在渲染适配器上建不了 D3D 设备：记一次失败；够数时进入下一阶段，否则回 ABANDON 重试。
    // 失败注入（WarpDeviceFailureInjection）判为失败的建设备也走这里。
    AssignDecision OnNoDevice(const AssignInput& in)
    {
        if (stage == RecoveryStage::Warp && !in.renderIsWarp) { return WaitForWarp(in); }
        failures.OnExit(in.luid, FailureAction::Count);
        if (stage == RecoveryStage::Critical) { return AssignDecision{}; }
        if (in.renderIsWarp)
        {
            if (failures.Exhausted()) { return Escalate(CriticalReason::WarpFailures, StageCause::NoDevice, in.nowMs); }
            return Abandon(in, StageCause::NoDevice);
        }
        if (failures.Exhausted()) { return ToWarp(in, StageCause::NoDevice); }
        return Abandon(in, StageCause::NoDevice);
    }

    // 取帧线程起不来：回 ABANDON 重试；连续放弃到上限时按当前阶段改软件适配器或进入 Critical。
    AssignDecision OnThreadStartFailed(const AssignInput& in)
    {
        if (stage == RecoveryStage::Critical) { return AssignDecision{}; }
        if (stage == RecoveryStage::Warp && !in.renderIsWarp) { return WaitForWarp(in); }
        return Abandon(in, StageCause::ThreadFailed);
    }

    // 卡死看门狗到期。
    AssignDecision OnStall(uint64_t nowMs) { return Escalate(CriticalReason::Stall, StageCause::None, nowMs); }

    // 取帧线程退出。
    void OnExit(uint64_t luid, FailureAction action) { failures.OnExit(luid, action); }

    // 第 slot 台的链取到首帧：这台的连续放弃清零。onOurGpu：这条链在本 GPU 上，跨宿主计数清零。
    // 返回 true = record 变了，调用方落盘。
    bool OnFirstFrame(uint32_t slot, bool onOurGpu)
    {
        abandons[slot] = 0;
        if (!onOurGpu || record.hostsWithoutFrame == 0) { return false; }
        record.hostsWithoutFrame = 0;
        return true;
    }

    // 本 GPU 上的链进取帧循环之前：本宿主记一次"没取到首帧"（每宿主一次，取到首帧时由 OnFirstFrame 清零）。
    // 先记后清：宿主在任何时刻被结束都已计上。返回 true = record 变了，调用方落盘。
    bool ArmHost(uint64_t gpuLuid)
    {
        if (hostArmed) { return false; }
        hostArmed = true;
        if (record.gpuLuid != gpuLuid) { record.gpuLuid = gpuLuid; record.hostsWithoutFrame = 1; }
        else { record.hostsWithoutFrame++; }
        return true;
    }
};

// ---- 卡死看门狗的计时状态 ------------------------------------------------------------------------------------------
// 不看帧与帧之间的间隔：桌面静止时系统只把同一帧再交 StaticDesktopReencodeFrameCount 次，然后停止提交
// （learn "IDDCX_METADATA"），取帧长时间回 E_PENDING 是正常的；已经取到首帧、尚未结束的交换链永远不算卡死。只在两种情形计时：
//   1) 显示路径由不活动变为活动（开机、换宿主、显示器重新点亮）且没有交换链在取帧：等首帧；
//   2) 交换链出错退出（本驱动删链，等系统重派），或本驱动回 ABANDON，且尚未在计时。计时跨过之后的派链，直到有交换链取到首帧。
// 停止计时：任一交换链取到首帧；路径变为不活动（IddCx.h 的 COMMIT_MODES 注释：不活动的路径整条显示管线断电）；系统收回一条
// 取到过帧的交换链（UNASSIGN 与该链结束相隔不超过 kUnassignRaceMs）。
// 路径不活动时，交换链结束与放弃都不开始计时；路径再变为活动时由情形 1) 重新计时。设备离开 D0 时调用方按"路径不活动"
// 报一次（OnCommitModes(false)）：D0 退出期间取帧线程因交换链被收回而出错退出，不是停滞。
struct StallWatch
{
    bool pathActive = false;       // 最近一次 COMMIT_MODES 有活动路径
    bool flowing = false;          // 有交换链取到过首帧且尚未结束
    bool armed = false;            // 正在计时
    uint64_t sinceMs = 0;          // 计时起点
    uint64_t endedMs = 0;          // 最近一条交换链结束的时刻
    bool endedHadFrames = false;   // 最近结束的那条链取到过帧
    // 最多 4 台，各有一条交换链：一台的链结束不能把另几台还在取帧的状态清掉。
    uint32_t flowingCount = 0;     // 取到过首帧、尚未结束的链数

    // 返回是否因此开始计时
    bool OnCommitModes(bool anyActive, uint64_t nowMs)
    {
        bool started = false;
        if (!anyActive) { armed = false; }
        else if (!pathActive && !flowing) { armed = true; sinceMs = nowMs; started = true; }
        pathActive = anyActive;
        return started;
    }
    // 返回解除前已计时多久（没在计时返回 0）
    uint64_t OnFirstFrame(uint64_t nowMs)
    {
        const uint64_t waited = (armed && nowMs >= sinceMs) ? nowMs - sinceMs : 0;
        flowingCount++;
        flowing = true;
        armed = false;
        return waited;
    }
    // terminated：因 UNASSIGN / 新 ASSIGN / 显示器离开 / 析构收场。还有别的链在取帧时不开始计时。返回是否因此开始计时。
    bool OnSwapChainEnded(bool terminated, bool hadFrames, uint64_t nowMs)
    {
        if (hadFrames && flowingCount != 0) { flowingCount--; }
        flowing = flowingCount != 0;
        endedMs = nowMs;
        endedHadFrames = hadFrames;
        if (terminated || armed || flowing || !pathActive) { return false; }
        armed = true;
        sinceMs = nowMs;
        return true;
    }
    // 本驱动对派链回 ABANDON：同出错退出，等系统重建交换链。返回是否因此开始计时。
    bool OnAbandon(uint64_t nowMs)
    {
        if (armed || flowing || !pathActive) { return false; }
        armed = true;
        sinceMs = nowMs;
        return true;
    }
    // EVT_IDD_CX_MONITOR_UNASSIGN_SWAPCHAIN（处理线程已停）。返回是否因此解除计时。
    bool OnUnassign(uint64_t nowMs)
    {
        if (armed && endedHadFrames && nowMs >= endedMs && nowMs - endedMs <= kUnassignRaceMs) { armed = false; return true; }
        return false;
    }
    bool Expired(uint64_t nowMs, uint64_t stallMs) const
    {
        return pathActive && armed && !flowing && nowMs >= sinceMs && nowMs - sinceMs >= stallMs;
    }
};

}  // namespace rkidd
