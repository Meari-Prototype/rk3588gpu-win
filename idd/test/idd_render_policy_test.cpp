// idd_render_policy_test.cpp：idd/idd_render_policy.h 的 PC 单测。
// 编译运行：pwsh -NoProfile -File idd\test\run.ps1（x64 cl /W4 /WX，输出在 %TEMP%\idd_render_policy_test\，不在仓库里）。
// 覆盖：
//   - 分级状态机 RecoveryPolicy：用驱动同一份状态机重放开发板上普通重启与失败点测试的派链序列（第 4 个 GPU 实例改 WARP），
//     TDR / 同一 LUID 不算新实例、名额 0 = 不限、别家硬件适配器仍然接收；没有可用的软件适配器（WARP 没找到、
//     NoSetRenderAdapter = 1）时报严重错误；硬件适配器上失败 4 次改 WARP、WARP 上再失败 4 次报严重错误；换宿主名额用完时
//     放弃并仍然接收；跨宿主记录；建设备、建线程失败；按原序原时刻重放开发板上单台与 4 台的"请求 WARP → 等系统改派 →
//     WARP 首帧"序列（等待改派期间的放弃不计失败与放弃上限，只请求一次软件适配器）；等待时限；失败注入开关。
//   - StallWatch 另测 D0 退出期间取帧线程自行退出不开始计时。
//   - StallWatch：用开发板时间线重放开机 + 静止桌面、GPU 移除后 13～34 s 的正常恢复、卡死、拓扑切换、只撤交换链，
//     以及 30 分钟内换宿主次数上限。
//   - 失败预算：按原样重放开发板 4 台虚拟显示器的四段退出序列（两个宿主、GPU 与 WARP 上各一段），
//     新规则全程不记、同一序列按旧规则在开发板退 WARP / 停车的那一条记满 4 次；真失败、健康清零、换适配器重计。
//   - D0 往返（TestD0RoundTrip）：D0 退出复位适配器级状态（阶段、失败预算、各台放弃计数、等改派的一段），
//     保留宿主级状态（GPU 实例账本、本宿主已记过一次、跨宿主记录）；新适配器从 Gpu 阶段起，再由 OnHostStart 决定。
//   - 停止请求与多台显示器：停止事件手动复位且优先于帧；4 台时最后一条链结束才计时。
//     停止请求带停止方，第一个停止方不变；线程先认领删除时停止方拿到 None。
// idd_render_policy.h 故意排在 windows.h 之前 include：它不许依赖 Windows 头。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-DRV-RECOV
#include "../idd_render_policy.h"

#include <stdio.h>
#include <cstring>
#include <initializer_list>
#include "../idd_thread_stop.h"

// 计数由两个测试文件共用（idd_vmon_policy_test.cpp 也累加这两项），所以不是 static。
int g_fail = 0;
int g_checks = 0;

#define CHECK(cond) \
    do { \
        g_checks++; \
        if (!(cond)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define CHECK_EQ(a, b) \
    do { \
        unsigned long long va_ = (unsigned long long)(a), vb_ = (unsigned long long)(b); \
        g_checks++; \
        if (va_ != vb_) { g_fail++; printf("FAIL %s:%d: %s == %s (got 0x%llx, want 0x%llx)\n", __FILE__, __LINE__, #a, #b, va_, vb_); } \
    } while (0)

// ---- 分级状态机 ---------------------------------------------------------------------------------------------------
// 直接用驱动里的 rkidd::RecoveryPolicy / rkidd::StallWatch（rk3588idd.cpp 在 m_PolicyLock 下调同一份）。
void TestVmonPolicy(void);   // idd_vmon_policy_test.cpp：Presence 状态机与 0xE03 打包 / 解析
void TestEdid(void);         // idd_edid_test.cpp：Mode 解析与 EDID 生成
void TestSwapChainPolicy(void);   // idd_swapchain_test.cpp：交换链由谁删、停止方等不等

// 开发板日志的时刻（当天毫秒）
static uint64_t Ms(unsigned h, unsigned m, unsigned s, unsigned ms) { return ((h * 60ull + m) * 60ull + s) * 1000ull + ms; }

// 照看门狗定时器每秒查一次：[fromMs, toMs] 内有没有哪一次查到 Expired
static bool FiresBetween(const rkidd::StallWatch& w, uint64_t fromMs, uint64_t toMs, uint64_t stallMs = rkidd::kStallRecycleMs)
{
    for (uint64_t t = fromMs; t < toMs; t += 1000) { if (w.Expired(t, stallMs)) { return true; } }
    return w.Expired(toMs, stallMs);
}

// 一条取到过帧的交换链正在运行（ASSIGN → 首帧）
static void Flowing(rkidd::StallWatch& w, uint64_t t) { (void)w.OnFirstFrame(t); }

// 派链回调交给状态机的输入：哪个 LUID 是 WARP、是不是本 GPU 由驱动按 DXGI + D3DKMT 判，这里按 LUID 直接给出。
struct PolicySim
{
    rkidd::RecoveryPolicy p;
    uint64_t warp = 0x9ab2;
    bool warpFound = true;      // 找到了 WARP
    bool noSetRender = false;   // 软件键 NoSetRenderAdapter = 1
    uint64_t now = 3600000;     // GetTickCount64
    rkidd::AssignDecision last;
    // slot：台号（不写时为 0 号台，即 Count = 1）
    rkidd::AssignInput In(uint64_t luid, bool isOurGpu, uint32_t slot = 0) const
    {
        rkidd::AssignInput in;
        in.luid = luid;
        in.renderIsWarp = warpFound && luid == warp;
        in.renderIsOurGpu = !in.renderIsWarp && isOurGpu;
        in.canUseWarp = warpFound && !noSetRender;   // 驱动的 CanUseWarp 另要求 IddCxAdapterSetRenderAdapter 可用
        in.nowMs = now;
        in.slot = slot;
        return in;
    }
    rkidd::AssignAction Assign(uint64_t luid, bool isOurGpu, uint32_t slot = 0)
    {
        last = p.OnAssign(In(luid, isOurGpu, slot));
        return last.action;
    }
    // 一条链在这个渲染适配器上真失败退出（例如 DXGI_ERROR_DEVICE_REMOVED，未取到帧）
    void Fail(uint64_t luid) { p.OnExit(luid, rkidd::ClassifySwapChainExit(0x887a0005u, 0, false, false, 30)); }
};

static void TestRenderPolicy(void)
{
    using rkidd::AssignAction;
    using rkidd::RecoveryStage;
    // 1) 开发板实测：普通重启 GPU 设备 5 次（idd-5876-plain-restarts.log），每个实例两次派链（第一次被 UNASSIGN 打断）。
    //    第 4 个实例（第 3 次重启）起改 WARP：这就是"GPU 在本宿主交换链下第 4 次移除后不再派链"的规避。
    {
        PolicySim s;
        const uint64_t gpu[] = { 0x9270c7, 0x9cd701, 0x9d1978, 0x9dfbdf, 0xa0f000 };
        CHECK(s.Assign(gpu[0], true) == AssignAction::AcceptNewGpu);   // 开机：实例 #1
        CHECK(s.Assign(gpu[0], true) == AssignAction::Accept);
        CHECK(s.Assign(gpu[1], true) == AssignAction::AcceptNewGpu);   // 第 1 次重启：实例 #2（RENDER_REBIND）
        CHECK(s.Assign(gpu[1], true) == AssignAction::Accept);
        CHECK(s.Assign(gpu[2], true) == AssignAction::AcceptNewGpu);   // 第 2 次重启：实例 #3
        CHECK_EQ(s.p.book.instances, 3);
        CHECK(s.p.stage == RecoveryStage::Gpu);
        CHECK(s.Assign(gpu[3], true) == AssignAction::AbandonToWarp);  // 第 3 次重启：名额用完，改 WARP
        CHECK(s.last.cause == rkidd::StageCause::GpuQuota);
        CHECK(s.p.stage == RecoveryStage::Warp);
        CHECK_EQ(s.p.abandons[0], 0);                                    // 请求软件适配器的那次放弃不计入放弃上限
        CHECK(s.p.wait.waiting);
        CHECK_EQ(s.p.book.instances, 3);
        CHECK_EQ(s.p.book.lastGpu, gpu[2]);                            // 被放弃的实例不记
        s.now += 3000;
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);        // 系统按新首选改派 WARP
        CHECK(s.last.warpArrived);
        CHECK_EQ(s.last.waitedMs, 3000);
        CHECK(!s.p.wait.waiting);
        (void)s.p.OnFirstFrame(0, false);                                 // WARP 上取到首帧：连续放弃清零
        CHECK_EQ(s.p.abandons[0], 0);
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
        CHECK(!s.last.warpArrived);
        // 改派到达之后系统又派 GPU：从这一次重新等改派，不再请求 WARP（目标没有变），放弃不计入放弃上限，原因行只写第一次；
        // 超过等待时限仍在硬件适配器上，报严重错误（主码 0x14），不在 GPU 上接收。
        for (uint32_t i = 0; i < 5; i++)
        {
            CHECK(s.Assign(gpu[4], true) == AssignAction::Abandon);
            CHECK(s.last.cause == rkidd::StageCause::WaitingForWarp);
            CHECK(s.last.firstForSlot == (i == 0));
            s.now += 1000;
        }
        CHECK_EQ(s.p.abandons[0], 0);
        s.now += rkidd::kWarpSwitchWaitMs;
        CHECK(s.Assign(gpu[4], true) == AssignAction::ReportCritical);
        CHECK(s.last.critical == rkidd::CriticalReason::WarpNotApplied);
        CHECK(s.last.cause == rkidd::StageCause::StillOnGpu);
        CHECK_EQ(s.last.waitAbandons, 5);
        CHECK_EQ(s.last.recycle, 1);
        CHECK(s.p.stage == RecoveryStage::Critical);
        CHECK_EQ(s.p.record.recycles, 1);
        CHECK_EQ(s.p.record.recycleTickMs, s.now);
        CHECK_EQ(s.p.book.instances, 3);                               // 放弃的实例都不算
        // IddCxReportCriticalError 没有结束宿主时：此后仍然接收，不再放弃
        CHECK(s.Assign(gpu[4], true) == AssignAction::Accept);
        CHECK_EQ(s.p.abandons[0], 0);
    }
    // 2) 开发板实测：失败点测试（idd-1300-during-run.log 第 483 行起），GPU 缺席期间先派 WARP，回来后派新实例。
    {
        PolicySim s;
        CHECK(s.Assign(0x9b1f, true) == AssignAction::AcceptNewGpu);
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
        CHECK(s.Assign(0x12da9b, true) == AssignAction::AcceptNewGpu);
        CHECK(s.Assign(0x163a1f, true) == AssignAction::AcceptNewGpu);
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
        CHECK(s.Assign(0x1ae2c0, true) == AssignAction::AbandonToWarp);  // 已放弃的第 4 个实例不再接收
        CHECK_EQ(s.p.book.lastGpu, 0x163a1f);
    }
    // 3) [推断] TDR / dwm 重启（LUID 不变，含中间经过 WARP）不算新实例；名额 0 = 不限；别家硬件适配器仍然接收；名额 1。
    {
        PolicySim s;
        s.p.book.perHost = 0;
        for (uint64_t l = 1; l <= 10; l++) { CHECK(s.Assign(0x100000 + l, true) == AssignAction::AcceptNewGpu); CHECK(s.Assign(0x100000 + l, true) == AssignAction::Accept); }
        CHECK_EQ(s.p.book.instances, 10);
        PolicySim r;
        CHECK(r.Assign(0x400001, true) == AssignAction::AcceptNewGpu);
        CHECK(r.Assign(r.warp, false) == AssignAction::Accept);           // TDR 期间系统临时派 WARP
        CHECK(r.Assign(0x400001, true) == AssignAction::Accept);          // 同一实例回来
        CHECK_EQ(r.p.book.instances, 1);
        CHECK(r.Assign(r.warp, true) == AssignAction::Accept);            // 渲染适配器是 WARP 时一律不记（即使调用方误判成本 GPU）
        CHECK_EQ(r.p.book.instances, 1);
        CHECK(r.p.stage == RecoveryStage::Gpu);
        PolicySim u;
        CHECK(u.Assign(0x300001, false) == AssignAction::Accept);
        CHECK_EQ(u.p.book.instances, 0);
        PolicySim one;                                                  // GpuInstancesPerHost=1：第 2 个实例起 WARP
        one.p.book.perHost = 1;
        CHECK(one.Assign(0x500001, true) == AssignAction::AcceptNewGpu);
        CHECK(one.Assign(0x500002, true) == AssignAction::AbandonToWarp);
    }
    // 4) [推断] 没有可用的软件适配器：WARP 没找到、NoSetRenderAdapter = 1 各一遍。要改 WARP 时不调 IddCxAdapterSetRenderAdapter
    //    （不传 {0,0}），直接进入下一级：报严重错误。
    for (int variant = 0; variant < 2; variant++)
    {
        PolicySim t;
        if (variant == 0) { t.warpFound = false; }
        else { t.noSetRender = true; }
        for (uint64_t l = 1; l <= 3; l++) { CHECK(t.Assign(0x200000 + l, true) == AssignAction::AcceptNewGpu); }
        CHECK(t.Assign(0x200004, true) == AssignAction::ReportCritical);
        CHECK(t.last.critical == rkidd::CriticalReason::NoWarp);
        CHECK(t.last.cause == rkidd::StageCause::GpuQuota);
        CHECK_EQ(t.p.abandons[0], 0);                                    // 没有回 ABANDON
        CHECK(t.p.stage == RecoveryStage::Critical);
        CHECK(t.Assign(0x200004, true) == AssignAction::Accept);      // 此后仍然接收
        // 失败计数用完、要改 WARP 时同样
        PolicySim f;
        if (variant == 0) { f.warpFound = false; }
        else { f.noSetRender = true; }
        CHECK(f.Assign(0x210001, true) == AssignAction::AcceptNewGpu);
        for (uint32_t i = 0; i < rkidd::kMaxRenderFailures; i++) { f.Fail(0x210001); }
        CHECK(f.Assign(0x210001, true) == AssignAction::ReportCritical);
        CHECK(f.last.cause == rkidd::StageCause::Failures);
    }
}

// ---- 开发板实测的派链序列 ------------------------------------------------------------------------------------------
// 每行是日志里的一条 ASSIGN_SWAPCHAIN enter 或 FIRST_FRAME：时刻、台号、渲染适配器的 LUID，以及按本状态机应得的动作。
enum class Want : uint8_t { NewGpu, Accept, ToWarp, Wait, Frame };
struct BoardRow
{
    unsigned h, m, s, ms;
    uint32_t slot;
    uint64_t luid;   // FIRST_FRAME 行：这条链所在的渲染适配器
    Want want;
};

struct ReplayResult
{
    uint32_t setRenderWarp = 0;   // AbandonToWarp 的次数 = 调 IddCxAdapterSetRenderAdapter(WARP) 的次数
    uint32_t waits = 0;           // 等待改派的放弃
    uint32_t reasonLines = 0;     // 等待改派时写原因行的次数（每台第一次）
    uint32_t arrivals = 0;
    uint64_t arrivalWaitedMs = 0;
    uint32_t arrivalAbandons = 0;
    uint32_t criticals = 0;
};

static ReplayResult Replay(PolicySim& s, const BoardRow* rows, unsigned n)
{
    using rkidd::AssignAction;
    ReplayResult r;
    for (unsigned i = 0; i < n; i++)
    {
        const BoardRow& row = rows[i];
        s.now = Ms(row.h, row.m, row.s, row.ms);
        if (row.want == Want::Frame)
        {
            (void)s.p.OnFirstFrame(row.slot, row.luid != s.warp);
            continue;
        }
        const AssignAction a = s.Assign(row.luid, row.luid != s.warp, row.slot);
        const AssignAction want = row.want == Want::NewGpu ? AssignAction::AcceptNewGpu
                                : row.want == Want::Accept ? AssignAction::Accept
                                : row.want == Want::ToWarp ? AssignAction::AbandonToWarp : AssignAction::Abandon;
        if (a != want) { printf("  replay row %u (%02u:%02u:%02u.%03u slot %u)\n", i, row.h, row.m, row.s, row.ms, row.slot); }
        CHECK(a == want);
        if (a == AssignAction::AbandonToWarp) { r.setRenderWarp++; }
        if (a == AssignAction::ReportCritical || a == AssignAction::GiveUp) { r.criticals++; }
        if (a == AssignAction::Abandon)
        {
            CHECK(s.last.cause == rkidd::StageCause::WaitingForWarp);
            r.waits++;
            if (s.last.firstForSlot) { r.reasonLines++; }
        }
        if (s.last.warpArrived)
        {
            r.arrivals++;
            r.arrivalWaitedMs = s.last.waitedMs;
            r.arrivalAbandons = s.last.waitAbandons;
        }
    }
    return r;
}

static const uint64_t kBoardWarp = 0x0000bcf4;   // 两段日志里 WARP 的 LUID

// 单台：item1-timeline.tsv 第 2～29 行（rk3588idd-6280-item1-final.log 第 39～204 行）
static const BoardRow kItem1[] = {
    { 5, 47, 13, 747, 0, 0x002a900e, Want::NewGpu }, { 5, 47, 16, 325, 0, 0x002a900e, Want::Accept },
    { 5, 47, 16, 753, 0, 0x002a900e, Want::Frame },
    { 5, 47, 35, 454, 0, 0x016bbcc8, Want::NewGpu }, { 5, 47, 36, 41, 0, 0x016bbcc8, Want::Accept },
    { 5, 47, 36, 462, 0, 0x016bbcc8, Want::Frame },
    { 5, 48, 1, 872, 0, 0x016cab8f, Want::NewGpu }, { 5, 48, 2, 375, 0, 0x016cab8f, Want::Accept },
    { 5, 48, 2, 809, 0, 0x016cab8f, Want::Frame },
    { 5, 48, 28, 191, 0, 0x016da7ff, Want::ToWarp },   // 第 4 个实例：名额用完，请求 WARP
    { 5, 48, 28, 197, 0, 0x016da7ff, Want::Wait },     // 系统仍在旧 GPU 上再派一次（开发板旧状态机记为 abandons 2）
    { 5, 48, 31, 985, 0, kBoardWarp, Want::Accept },   // 3.8 s 后改派到 WARP
    { 5, 48, 32, 15, 0, kBoardWarp, Want::Accept },
    { 5, 48, 32, 309, 0, kBoardWarp, Want::Frame },
};

// 4 台：item2-timeline.tsv 第 2～104 行（rk3588idd-8720-item2.log 第 66～636 行）
static const BoardRow kItem2[] = {
    // 实例 1（开机）
    { 5, 50, 18, 588, 3, 0x016ee328, Want::NewGpu }, { 5, 50, 21, 113, 3, 0x016ee328, Want::Accept },
    { 5, 50, 21, 482, 2, 0x016ee328, Want::Accept }, { 5, 50, 21, 522, 3, 0x016ee328, Want::Frame },
    { 5, 50, 21, 902, 2, 0x016ee328, Want::Accept }, { 5, 50, 22, 271, 1, 0x016ee328, Want::Accept },
    { 5, 50, 22, 297, 2, 0x016ee328, Want::Frame }, { 5, 50, 22, 703, 1, 0x016ee328, Want::Accept },
    { 5, 50, 23, 61, 0, 0x016ee328, Want::Accept }, { 5, 50, 23, 90, 1, 0x016ee328, Want::Frame },
    { 5, 50, 23, 461, 0, 0x016ee328, Want::Accept }, { 5, 50, 23, 836, 0, 0x016ee328, Want::Frame },
    // 实例 2
    { 5, 51, 8, 544, 3, 0x01724214, Want::NewGpu }, { 5, 51, 8, 966, 3, 0x01724214, Want::Accept },
    { 5, 51, 9, 394, 2, 0x01724214, Want::Accept }, { 5, 51, 9, 408, 3, 0x01724214, Want::Frame },
    { 5, 51, 9, 794, 2, 0x01724214, Want::Accept }, { 5, 51, 10, 115, 1, 0x01724214, Want::Accept },
    { 5, 51, 10, 129, 2, 0x01724214, Want::Frame }, { 5, 51, 10, 516, 1, 0x01724214, Want::Accept },
    { 5, 51, 10, 859, 0, 0x01724214, Want::Accept }, { 5, 51, 10, 868, 1, 0x01724214, Want::Frame },
    { 5, 51, 11, 244, 0, 0x01724214, Want::Accept }, { 5, 51, 11, 595, 0, 0x01724214, Want::Frame },
    // 实例 3
    { 5, 51, 34, 570, 3, 0x0173f7da, Want::NewGpu }, { 5, 51, 35, 99, 3, 0x0173f7da, Want::Accept },
    { 5, 51, 35, 525, 2, 0x0173f7da, Want::Accept }, { 5, 51, 35, 528, 3, 0x0173f7da, Want::Frame },
    { 5, 51, 35, 888, 2, 0x0173f7da, Want::Accept }, { 5, 51, 36, 236, 1, 0x0173f7da, Want::Accept },
    { 5, 51, 36, 247, 2, 0x0173f7da, Want::Frame }, { 5, 51, 36, 602, 1, 0x0173f7da, Want::Accept },
    { 5, 51, 36, 951, 0, 0x0173f7da, Want::Accept }, { 5, 51, 36, 967, 1, 0x0173f7da, Want::Frame },
    { 5, 51, 37, 333, 0, 0x0173f7da, Want::Accept }, { 5, 51, 37, 690, 0, 0x0173f7da, Want::Frame },
    // 实例 4：3 号台请求 WARP；2、1、0 号台在旧 GPU 上各派两次（开发板旧状态机各记 abandons 2、各调一次 SetRenderAdapter）
    { 5, 52, 0, 835, 3, 0x01759f09, Want::ToWarp },
    { 5, 52, 0, 935, 2, 0x01759f09, Want::Wait }, { 5, 52, 0, 947, 2, 0x01759f09, Want::Wait },
    { 5, 52, 0, 967, 1, 0x01759f09, Want::Wait }, { 5, 52, 0, 970, 1, 0x01759f09, Want::Wait },
    { 5, 52, 0, 977, 0, 0x01759f09, Want::Wait }, { 5, 52, 0, 983, 0, 0x01759f09, Want::Wait },
    // 4.5 s 后改派到 WARP
    { 5, 52, 5, 359, 3, kBoardWarp, Want::Accept }, { 5, 52, 5, 375, 3, kBoardWarp, Want::Accept },
    { 5, 52, 5, 382, 2, kBoardWarp, Want::Accept }, { 5, 52, 5, 400, 2, kBoardWarp, Want::Accept },
    { 5, 52, 5, 405, 1, kBoardWarp, Want::Accept }, { 5, 52, 5, 412, 1, kBoardWarp, Want::Accept },
    { 5, 52, 5, 421, 0, kBoardWarp, Want::Accept }, { 5, 52, 5, 439, 0, kBoardWarp, Want::Accept },
    { 5, 52, 5, 729, 3, kBoardWarp, Want::Frame }, { 5, 52, 5, 756, 2, kBoardWarp, Want::Frame },
    { 5, 52, 5, 771, 1, kBoardWarp, Want::Frame }, { 5, 52, 5, 782, 0, kBoardWarp, Want::Frame },
};

static void ReplayBoardRecovery(void)
{
    using rkidd::AssignAction;
    using rkidd::RecoveryStage;
    {
        PolicySim s;
        s.warp = kBoardWarp;
        const ReplayResult r = Replay(s, kItem1, (unsigned)(sizeof(kItem1) / sizeof(kItem1[0])));
        CHECK_EQ(r.setRenderWarp, 1);
        CHECK_EQ(r.waits, 1);
        CHECK_EQ(r.reasonLines, 1);
        CHECK_EQ(r.arrivals, 1);
        CHECK_EQ(r.arrivalWaitedMs, Ms(5, 48, 31, 985) - Ms(5, 48, 28, 191));   // 3794 ms
        CHECK_EQ(r.arrivalAbandons, 1);
        CHECK_EQ(r.criticals, 0);
        CHECK(s.p.stage == RecoveryStage::Warp);
        CHECK_EQ(s.p.abandons[0], 0);
        CHECK_EQ(s.p.failures.failures, 0);
        CHECK_EQ(s.p.book.instances, 3);
    }
    PolicySim s;
    s.warp = kBoardWarp;
    const ReplayResult r = Replay(s, kItem2, (unsigned)(sizeof(kItem2) / sizeof(kItem2[0])));
    CHECK_EQ(r.setRenderWarp, 1);                     // 开发板旧状态机调了 4 次（目标都是 WARP）
    CHECK_EQ(r.waits, 6);
    CHECK_EQ(r.reasonLines, 3);                       // 2、1、0 号台各一行
    CHECK_EQ(r.arrivals, 1);
    CHECK_EQ(r.arrivalWaitedMs, Ms(5, 52, 5, 359) - Ms(5, 52, 0, 835));      // 4524 ms
    CHECK_EQ(r.arrivalAbandons, 6);
    CHECK_EQ(r.criticals, 0);
    CHECK(s.p.stage == RecoveryStage::Warp);
    for (uint32_t slot = 0; slot < rkidd::kRecoverySlots; slot++) { CHECK_EQ(s.p.abandons[slot], 0); }
    CHECK_EQ(s.p.failures.failures, 0);
    CHECK_EQ(s.p.failures.luid, kBoardWarp);
    // 改派到达之后：软件适配器上连续失败按分级表第二行报严重错误。中间夹一条迟到的硬件适配器派链（重新等待改派），
    // 它不清软件适配器上的失败计数。
    s.now = Ms(5, 53, 0, 0);
    for (uint32_t i = 0; i + 1 < rkidd::kMaxRenderFailures; i++)
    {
        s.Fail(s.warp);
        CHECK(s.Assign(s.warp, false, i) == AssignAction::Accept);
    }
    CHECK_EQ(s.p.failures.failures, rkidd::kMaxRenderFailures - 1);
    CHECK(s.Assign(0x01759f09, true, 1) == AssignAction::Abandon);
    CHECK(s.last.cause == rkidd::StageCause::WaitingForWarp);
    CHECK_EQ(s.p.failures.failures, rkidd::kMaxRenderFailures - 1);
    s.now += 500;
    CHECK(s.Assign(s.warp, false, 1) == AssignAction::Accept);
    CHECK(s.last.warpArrived);
    CHECK_EQ(s.last.waitedMs, 500);
    CHECK_EQ(s.p.failures.failures, rkidd::kMaxRenderFailures - 1);
    s.Fail(s.warp);
    CHECK(s.Assign(s.warp, false, 2) == AssignAction::ReportCritical);
    CHECK(s.last.critical == rkidd::CriticalReason::WarpFailures);
    CHECK_EQ(s.last.recycle, 1);
}

// 等待改派的时限：4 台在等待时限内连派多次不报严重错误、不计放弃上限；超过时限仍在硬件适配器上报严重错误，
// 原因是 software-adapter-not-applied（区别于软件适配器上的失败）；名额用完时 GiveUp。[推断] 时刻。
static void TestWarpWait(void)
{
    using rkidd::AssignAction;
    for (int quotaUsed = 0; quotaUsed < 2; quotaUsed++)
    {
        PolicySim s;
        if (quotaUsed)
        {
            rkidd::HostRecord r;
            r.recycles = rkidd::kMaxRecyclesPerWindow;
            r.recycleTickMs = s.now - 1000;
            (void)s.p.OnHostStart(r, true, 0x700001, true, s.now);
        }
        const uint64_t g[] = { 0x700001, 0x700002, 0x700003, 0x700004 };
        for (uint32_t i = 0; i < 3; i++) { (void)s.Assign(g[i], true, 0); }
        const uint64_t t0 = s.now;
        CHECK(s.Assign(g[3], true, 0) == AssignAction::AbandonToWarp);
        uint32_t n = 0;
        for (uint64_t t = t0; t < t0 + rkidd::kWarpSwitchWaitMs; t += 1500)
        {
            s.now = t;
            for (uint32_t slot = 0; slot < rkidd::kRecoverySlots; slot++)
            {
                CHECK(s.Assign(g[3], true, slot) == AssignAction::Abandon);
                CHECK(s.last.firstForSlot == (t == t0));
                n++;
            }
        }
        CHECK_EQ(n, 80);
        for (uint32_t slot = 0; slot < rkidd::kRecoverySlots; slot++) { CHECK_EQ(s.p.abandons[slot], 0); }
        CHECK(s.p.stage == rkidd::RecoveryStage::Warp);
        s.now = t0 + rkidd::kWarpSwitchWaitMs - 1;                    // 差 1 ms：仍在时限内
        CHECK(s.Assign(g[3], true, 2) == AssignAction::Abandon);
        s.now = t0 + rkidd::kWarpSwitchWaitMs;
        CHECK(s.Assign(g[3], true, 2) == (quotaUsed ? AssignAction::GiveUp : AssignAction::ReportCritical));
        CHECK(s.last.critical == rkidd::CriticalReason::WarpNotApplied);
        CHECK(s.last.cause == rkidd::StageCause::StillOnGpu);
        CHECK_EQ(s.last.waitedMs, rkidd::kWarpSwitchWaitMs);
        CHECK_EQ(s.last.waitAbandons, 81);
        CHECK(s.p.stage == rkidd::RecoveryStage::Critical);
        CHECK(!s.p.wait.waiting);
        CHECK(s.Assign(g[3], true, 2) == AssignAction::Accept);         // 此后仍然接收
    }
    CHECK(std::strcmp(rkidd::CriticalReasonName(rkidd::CriticalReason::WarpNotApplied), "software-adapter-not-applied") == 0);
    CHECK_EQ((uint32_t)rkidd::CriticalReason::WarpNotApplied, 0x14u);
    CHECK(std::strcmp(rkidd::StageCauseName(rkidd::StageCause::WaitingForWarp), "waiting-for-software-adapter") == 0);
}

// 失败注入（软件键 InjectWarpDeviceFailures = 4）：单台的开发板序列走到改派到达，此后软件适配器上建设备判为失败，走
// OnNoDevice；第 4 次报严重错误（主码 0x11）。换宿主后再来一遍：窗口内第 2 次照报，第 3 次 GiveUp。硬件适配器上不注入。
static void TestFailureInjection(void)
{
    using rkidd::AssignAction;
    rkidd::HostRecord rec;
    for (uint32_t host = 0; host < 3; host++)
    {
        PolicySim s;
        s.warp = kBoardWarp;
        s.now = Ms(5, 46, 39, 626) + host * 120000ull;
        (void)s.p.OnHostStart(rec, true, 0x002a900e, true, s.now);
        rkidd::WarpDeviceFailureInjection inj;
        inj.remaining = 4;
        // 时刻按宿主平移，序列与 item1 相同
        for (const BoardRow& row : kItem1)
        {
            s.now = Ms(row.h, row.m, row.s, row.ms) + host * 120000ull;
            if (row.want == Want::Frame)
            {
                if (row.luid != s.warp) { (void)s.p.OnFirstFrame(row.slot, true); }
                continue;
            }
            (void)s.Assign(row.luid, row.luid != s.warp, row.slot);
            if (row.luid == s.warp) { break; }   // 改派到达：第一条 WARP 派链
            CHECK(!inj.Take(false));             // 硬件适配器上不注入
        }
        CHECK(s.last.warpArrived);
        CHECK_EQ(inj.remaining, 4);
        rkidd::AssignDecision d;
        for (uint32_t i = 0; i < 4; i++)
        {
            if (i != 0) { CHECK(s.Assign(s.warp, false) == AssignAction::Accept); }
            CHECK(inj.Take(true));
            d = s.p.OnNoDevice(s.In(s.warp, false));
            if (i < 3) { CHECK(d.action == AssignAction::Abandon); CHECK(d.cause == rkidd::StageCause::NoDevice); }
        }
        CHECK_EQ(inj.remaining, 0);
        CHECK(!inj.Take(true));
        CHECK(d.critical == rkidd::CriticalReason::WarpFailures);
        if (host < 2)
        {
            CHECK(d.action == AssignAction::ReportCritical);
            CHECK_EQ(d.recycle, host + 1);
        }
        else
        {
            CHECK(d.action == AssignAction::GiveUp);
        }
        rec = s.p.record;   // ReportCritical 前落盘，新宿主读入
    }
    CHECK_EQ(rec.recycles, rkidd::kMaxRecyclesPerWindow);
}

// 分级状态机的其余输入：失败计数、软件适配器上的失败、换宿主名额、放弃计数、跨宿主记录、建设备与建线程失败。
static void TestRecoveryStages(void)
{
    using rkidd::AssignAction;
    using rkidd::RecoveryStage;
    const uint64_t gpu = 0x373f14;
    // 1) [推断] 参考页第一行：硬件适配器上连续失败 4 次 → 改 WARP 并放弃；第二行：WARP 上再连续失败 4 次 → 报严重错误。
    {
        PolicySim s;
        CHECK(s.Assign(gpu, true) == AssignAction::AcceptNewGpu);
        for (uint32_t i = 0; i + 1 < rkidd::kMaxRenderFailures; i++) { s.Fail(gpu); }
        CHECK(s.Assign(gpu, true) == AssignAction::Accept);            // 3 次：仍接收
        s.Fail(gpu);
        CHECK(s.Assign(gpu, true) == AssignAction::AbandonToWarp);     // 4 次：改 WARP
        CHECK(s.last.cause == rkidd::StageCause::Failures);
        CHECK_EQ(s.p.abandons[0], 0);
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);        // 换了渲染适配器：计数从 0 重计
        CHECK_EQ(s.p.failures.failures, 0);
        for (uint32_t i = 0; i < rkidd::kMaxRenderFailures; i++)
        {
            CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
            s.Fail(s.warp);
        }
        CHECK(s.Assign(s.warp, false) == AssignAction::ReportCritical);
        CHECK(s.last.critical == rkidd::CriticalReason::WarpFailures);
        CHECK_EQ(s.last.recycle, 1);
        CHECK(s.p.stage == RecoveryStage::Critical);
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);        // 已在 Critical：仍然接收，不再放弃
    }
    // 2) [推断] 换宿主名额：窗口内已换 kMaxRecyclesPerWindow 次时，WARP 上失败 → RECOVER_GIVEUP 并仍然接收（不再放弃、不再报）。
    {
        PolicySim s;
        rkidd::HostRecord r;
        r.recycles = rkidd::kMaxRecyclesPerWindow;
        r.recycleTickMs = s.now - 60000;                              // 1 分钟前换过
        CHECK(!s.p.OnHostStart(r, true, gpu, true, s.now));
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
        for (uint32_t i = 0; i < rkidd::kMaxRenderFailures; i++) { s.Fail(s.warp); }
        CHECK(s.Assign(s.warp, false) == AssignAction::GiveUp);
        CHECK(s.last.critical == rkidd::CriticalReason::WarpFailures);
        CHECK(s.p.stage == RecoveryStage::Critical);
        CHECK_EQ(s.p.record.recycles, rkidd::kMaxRecyclesPerWindow); // 没有多记一次
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
        CHECK(s.Assign(gpu, true) == AssignAction::Accept);            // 放弃之后 GPU 上也仍然接收（Critical 阶段不再记实例）
        // 看门狗到期也不再报
        CHECK(s.p.OnStall(s.now + 100000).action == AssignAction::Accept);
        // 满 30 分钟后的新宿主：名额作废，又能报
        PolicySim later;
        later.now = r.recycleTickMs + rkidd::kRecycleWindowMs;
        (void)later.p.OnHostStart(r, true, gpu, true, later.now);
        const rkidd::AssignDecision d = later.p.OnStall(later.now);
        CHECK(d.action == AssignAction::ReportCritical);
        CHECK(d.critical == rkidd::CriticalReason::Stall);
        CHECK_EQ(d.recycle, 1);
        CHECK_EQ(later.p.record.recycles, 1);
    }
    // 3) [推断] 同一宿主先因失败计数改 WARP，系统改派之前又出现第 4 个 GPU 实例：只请求一次软件适配器；之后硬件适配器上的
    //    派链都按等待改派放弃，不计入放弃上限；超过等待时限报严重错误（原因 software-adapter-not-applied）。
    {
        PolicySim s;
        const uint64_t g[] = { 0x610001, 0x610002, 0x610003, 0x610004 };
        CHECK(s.Assign(g[0], true) == AssignAction::AcceptNewGpu);
        CHECK(s.Assign(g[1], true) == AssignAction::AcceptNewGpu);
        CHECK(s.Assign(g[2], true) == AssignAction::AcceptNewGpu);
        for (uint32_t i = 0; i < rkidd::kMaxRenderFailures; i++) { s.Fail(g[2]); }
        CHECK(s.Assign(g[2], true) == AssignAction::AbandonToWarp);   // 失败计数用完
        CHECK(s.last.cause == rkidd::StageCause::Failures);
        CHECK_EQ(s.p.abandons[0], 0);
        s.now += 2000;
        CHECK(s.Assign(g[3], true) == AssignAction::Abandon);         // 第 4 个实例：已请求软件适配器，不再请求
        CHECK(s.last.cause == rkidd::StageCause::WaitingForWarp);
        CHECK_EQ(s.last.waitedMs, 2000);
        CHECK_EQ(s.p.abandons[0], 0);
        CHECK(s.Assign(g[3], true) == AssignAction::Abandon);
        CHECK(s.Assign(g[3], true) == AssignAction::Abandon);
        CHECK(s.Assign(g[3], true) == AssignAction::Abandon);         // 已超过 kMaxAbandons 次，仍在等待时限内
        CHECK_EQ(s.p.abandons[0], 0);
        CHECK_EQ(s.p.book.instances, 3);
        s.now += rkidd::kWarpSwitchWaitMs - 2000;                      // 自请求起正好满等待时限
        CHECK(s.Assign(g[3], true) == AssignAction::ReportCritical);
        CHECK(s.last.critical == rkidd::CriticalReason::WarpNotApplied);
        CHECK_EQ(s.last.waitedMs, rkidd::kWarpSwitchWaitMs);
        CHECK_EQ(s.last.waitAbandons, 4);
    }
    // 4) [推断] 跨宿主记录（宿主启动时读入）：同一 GPU 上连续 kHostBudgetN 个宿主没取到首帧 → 新宿主从 Warp 开始；
    //    LUID 不同（开发板重启后 LUID 会变）、次数不够、不能改 WARP 时从 Gpu 开始。
    {
        rkidd::HostRecord r;
        r.gpuLuid = gpu;
        r.hostsWithoutFrame = rkidd::kHostBudgetN;
        rkidd::RecoveryPolicy a;
        CHECK(a.OnHostStart(r, true, gpu, true, 5000));
        CHECK(a.stage == RecoveryStage::Warp);
        CHECK(a.wait.waiting);                                           // 等待改派从宿主启动起算
        CHECK_EQ(a.wait.sinceMs, 5000);
        rkidd::RecoveryPolicy b;
        CHECK(!b.OnHostStart(r, true, gpu + 1, true, 0));
        CHECK(b.stage == RecoveryStage::Gpu);
        CHECK(!b.wait.waiting);
        rkidd::RecoveryPolicy c;
        CHECK(!c.OnHostStart(r, false, 0, true, 0));                   // 初始化没找到本 GPU
        rkidd::RecoveryPolicy d;
        CHECK(!d.OnHostStart(r, true, gpu, false, 0));                 // 没有可用的软件适配器
        rkidd::RecoveryPolicy e;
        rkidd::HostRecord two = r;
        two.hostsWithoutFrame = rkidd::kHostBudgetN - 1;
        CHECK(!e.OnHostStart(two, true, gpu, true, 0));
        // 先记后清：本 GPU 上进取帧循环前记一次（每宿主一次），取到首帧清零；换了 GPU 从 1 计
        rkidd::RecoveryPolicy h;
        (void)h.OnHostStart(two, true, gpu, true, 0);
        CHECK(h.ArmHost(gpu));
        CHECK_EQ(h.record.hostsWithoutFrame, rkidd::kHostBudgetN);      // 宿主若在这之后被结束，下一个宿主从 Warp 开始
        CHECK(!h.ArmHost(gpu));                                          // 本宿主已记过
        CHECK_EQ(h.record.hostsWithoutFrame, rkidd::kHostBudgetN);
        CHECK(!h.OnFirstFrame(0, false));                                   // 别的适配器上取到帧：不清
        CHECK(h.OnFirstFrame(0, true));
        CHECK_EQ(h.record.hostsWithoutFrame, 0);
        CHECK(!h.OnFirstFrame(0, true));                                    // 已是 0：不必落盘
        rkidd::RecoveryPolicy n;
        (void)n.OnHostStart(r, true, gpu + 1, true, 0);
        CHECK(n.ArmHost(gpu + 1));
        CHECK_EQ(n.record.gpuLuid, gpu + 1);
        CHECK_EQ(n.record.hostsWithoutFrame, 1);
    }
    // 5) [推断] 建不了 D3D 设备，连续发生、中间没有任何链取到首帧：每次记一次失败、回 ABANDON 重试；第 4 次失败计数满，
    //    按参考页第一行改 WARP（放弃计数已到 3，但放弃上限不越过第一行）。WARP 上接着连续建不了：软件适配器上的失败从 0 计，
    //    第 4 次按参考页第二行报严重错误（主码 0x11）；请求软件适配器的那次放弃不计入。
    {
        PolicySim s;
        CHECK(s.Assign(gpu, true) == AssignAction::AcceptNewGpu);
        for (uint32_t i = 0; i + 1 < rkidd::kMaxRenderFailures; i++)
        {
            const rkidd::AssignDecision d = s.p.OnNoDevice(s.In(gpu, true));
            CHECK(d.action == AssignAction::Abandon);
            CHECK(d.cause == rkidd::StageCause::NoDevice);
        }
        CHECK_EQ(s.p.failures.failures, rkidd::kMaxRenderFailures - 1);
        CHECK_EQ(s.p.abandons[0], rkidd::kMaxAbandons);
        rkidd::AssignDecision d = s.p.OnNoDevice(s.In(gpu, true));
        CHECK(d.action == AssignAction::AbandonToWarp);
        CHECK(d.cause == rkidd::StageCause::NoDevice);
        CHECK(s.p.stage == RecoveryStage::Warp);
        CHECK_EQ(s.p.abandons[0], 0);                                      // 各台清零，请求的那次不计
        CHECK(s.Assign(s.warp, false) == AssignAction::Accept);
        for (uint32_t i = 0; i + 1 < rkidd::kMaxRenderFailures; i++)
        {
            CHECK(s.p.OnNoDevice(s.In(s.warp, false)).action == AssignAction::Abandon);
        }
        CHECK_EQ(s.p.abandons[0], rkidd::kMaxAbandons);
        d = s.p.OnNoDevice(s.In(s.warp, false));
        CHECK(d.action == AssignAction::ReportCritical);
        CHECK(d.critical == rkidd::CriticalReason::WarpFailures);
        // WARP 上的失败之间有链取到首帧（放弃清零）时，由失败计数在第 4 次报严重错误
        PolicySim w;
        CHECK(w.Assign(w.warp, false) == AssignAction::Accept);
        for (uint32_t i = 0; i + 1 < rkidd::kMaxRenderFailures; i++)
        {
            CHECK(w.p.OnNoDevice(w.In(w.warp, false)).action == AssignAction::Abandon);
            (void)w.p.OnFirstFrame(0, false);
        }
        d = w.p.OnNoDevice(w.In(w.warp, false));
        CHECK(d.action == AssignAction::ReportCritical);
        CHECK(d.critical == rkidd::CriticalReason::WarpFailures);
    }
    // 6) [推断] 取帧线程起不来：回 ABANDON。Gpu 阶段连续 kMaxAbandons 次后第 4 次改 WARP（不能改时报 no-software-adapter）；
    //    已在 Warp 阶段时连续到上限报严重错误。
    {
        PolicySim s;
        for (uint32_t i = 0; i < rkidd::kMaxAbandons; i++)
        {
            const rkidd::AssignDecision d = s.p.OnThreadStartFailed(s.In(gpu, true));
            CHECK(d.action == AssignAction::Abandon);
            CHECK(d.cause == rkidd::StageCause::ThreadFailed);
        }
        CHECK_EQ(s.p.abandons[0], rkidd::kMaxAbandons);
        rkidd::AssignDecision d = s.p.OnThreadStartFailed(s.In(gpu, true));
        CHECK(d.action == AssignAction::AbandonToWarp);
        CHECK(d.cause == rkidd::StageCause::ThreadFailed);
        CHECK(s.p.stage == RecoveryStage::Warp);
        CHECK_EQ(s.p.abandons[0], 0);
        // 硬件适配器上的线程失败在等待改派期间按等待处理，不计入放弃上限
        CHECK(s.p.OnThreadStartFailed(s.In(gpu, true)).cause == rkidd::StageCause::WaitingForWarp);
        CHECK_EQ(s.p.abandons[0], 0);
        for (uint32_t i = 0; i < rkidd::kMaxAbandons; i++)
        {
            CHECK(s.p.OnThreadStartFailed(s.In(s.warp, false)).action == AssignAction::Abandon);
        }
        d = s.p.OnThreadStartFailed(s.In(s.warp, false));
        CHECK(d.action == AssignAction::ReportCritical);
        CHECK(d.critical == rkidd::CriticalReason::AbandonLimit);
        CHECK(s.p.OnThreadStartFailed(s.In(s.warp, false)).action == AssignAction::Accept);   // 已在 Critical
        PolicySim n;
        n.warpFound = false;
        for (uint32_t i = 0; i < rkidd::kMaxAbandons; i++) { (void)n.p.OnThreadStartFailed(n.In(gpu, true)); }
        d = n.p.OnThreadStartFailed(n.In(gpu, true));
        CHECK(d.action == AssignAction::ReportCritical);
        CHECK(d.critical == rkidd::CriticalReason::NoWarp);
    }
    // 7) 开发板实测：宿主 4444 的 4 台虚拟显示器。系统重配拓扑收回交换链的
    //    0x887a0026 不记失败，状态机一直停在 Gpu 阶段，不改 WARP。
    {
        PolicySim s;
        CHECK(s.Assign(gpu, true) == AssignAction::AcceptNewGpu);
        const struct { uint32_t hr; bool frames; uint64_t ms; } exits[] = {
            { rkidd::kAccessLost, false, 5 }, { rkidd::kAccessLost, false, 5 }, { rkidd::kAccessLost, false, 3 },
            { rkidd::kAccessLost, true, 830 }, { rkidd::kAccessLost, true, 122351 }, { rkidd::kAccessLost, true, 292 },
        };
        for (const auto& e : exits)
        {
            s.p.OnExit(gpu, rkidd::ClassifySwapChainExit(e.hr, 0, false, e.frames, e.ms));
            CHECK(s.Assign(gpu, true) == AssignAction::Accept);
        }
        CHECK_EQ(s.p.failures.failures, 0);
        CHECK(s.p.stage == RecoveryStage::Gpu);
        CHECK_EQ(s.p.abandons[0], 0);
    }
    // 8) 开发板实测：GPU 设备重启 3 次，第 4 个 GPU 实例上请求软件适配器。按原序、原时刻输入派链（ASSIGN_SWAPCHAIN enter）
    //    与首帧（FIRST_FRAME）各行。单台取自 item1-timeline.tsv（rk3588idd-6280-item1-final.log），4 台取自
    //    item2-timeline.tsv（rk3588idd-8720-item2.log）。系统约 3.8 s（单台）、4.5 s（4 台）后才改派，其间每台在旧 GPU 上又派两次：
    //    这些都按等待改派放弃，不计失败、不计放弃上限，只请求一次软件适配器；软件适配器上各台取到首帧。
    ReplayBoardRecovery();
    {
        // 一台取到首帧只清这一台
        PolicySim f;
        CHECK(f.p.OnThreadStartFailed(f.In(gpu, true, 1)).action == AssignAction::Abandon);
        CHECK(f.p.OnThreadStartFailed(f.In(gpu, true, 3)).action == AssignAction::Abandon);
        (void)f.p.OnFirstFrame(1, false);
        CHECK_EQ(f.p.abandons[1], 0);
        CHECK_EQ(f.p.abandons[3], 1);
    }
    // 9) 等待改派的时限（推断时刻）
    TestWarpWait();
    // 10) 失败注入开关打开时的序列（开发板单台序列 + 注入）
    TestFailureInjection();
    // 名称（日志用）
    CHECK(std::strcmp(rkidd::RecoveryStageName(RecoveryStage::Warp), "warp") == 0);
    CHECK(std::strcmp(rkidd::AssignActionName(AssignAction::GiveUp), "give-up") == 0);
    CHECK(std::strcmp(rkidd::CriticalReasonName(rkidd::CriticalReason::NoWarp), "no-software-adapter") == 0);
    CHECK_EQ((uint32_t)rkidd::CriticalReason::Stall, 0x10u);
}

// D0 往返（设备离开 D0 再进入）：D0 退出时复位恢复状态机的适配器级状态——阶段、失败预算、各台放弃计数与等改派的一段；
// 保留宿主级状态——GPU 实例账本、本宿主已记过一次的标记与跨宿主记录。新适配器从 Gpu 阶段起，再由 OnHostStart 按跨宿主
// 记录决定是否直接从 Warp 开始。LUID 0x002a900e 是开发板实测（同一宿主里 4 台虚拟显示器的本 GPU，见上面失败注入用例），
// 时刻是假设值（不是开发板实测）。
static void TestD0RoundTrip(void)
{
    using rkidd::RecoveryStage;
    // 1) 从 Warp 起步的宿主，退出前已在 Warp 阶段、有名下 1 个 GPU 实例、2 次失败、第 2 台放弃过 2 次、本宿主已记过一次。
    {
        rkidd::HostRecord r;
        r.gpuLuid = 0x002a900e;
        r.hostsWithoutFrame = rkidd::kHostBudgetN;
        rkidd::RecoveryPolicy p;
        CHECK(p.OnHostStart(r, true, 0x002a900e, true, 5000));
        CHECK(p.stage == RecoveryStage::Warp);
        CHECK(p.wait.waiting);
        p.book.Record(0x002a900e);
        p.failures.OnAssign(0x002a900e);
        p.failures.OnExit(0x002a900e, rkidd::FailureAction::Count);
        p.failures.OnExit(0x002a900e, rkidd::FailureAction::Count);
        CHECK_EQ(p.failures.failures, 2);
        p.abandons[2] = 2;
        p.hostArmed = true;

        p.OnAdapterReinit();
        CHECK(p.stage == RecoveryStage::Gpu);
        CHECK(!p.wait.waiting);
        CHECK_EQ(p.failures.failures, 0);
        CHECK_EQ(p.failures.luid, 0);
        for (uint32_t i = 0; i < rkidd::kRecoverySlots; i++) { CHECK_EQ(p.abandons[i], 0); }
        CHECK_EQ(p.book.instances, 1);                                  // 名额按宿主记：跨适配器保留
        CHECK_EQ(p.book.lastGpu, 0x002a900e);
        CHECK(p.hostArmed);                                              // 本宿主已在本 GPU 上记过一次
        CHECK_EQ(p.record.hostsWithoutFrame, rkidd::kHostBudgetN);       // 跨宿主记录保留，等下一次 OnHostStart 覆盖

        // 与新宿主相同：读到的记录仍是同一 GPU 上 3 个宿主没取到首帧，于是又从 Warp 开始，等待改派从这一刻起算
        CHECK(p.OnHostStart(r, true, 0x002a900e, true, 9000));
        CHECK(p.stage == RecoveryStage::Warp);
        CHECK(p.wait.waiting);
        CHECK_EQ(p.wait.sinceMs, 9000);
    }
    // 2) 退出前已在 Critical：复位后从 Gpu 阶段起。跨宿主记录里没有连续 kHostBudgetN 个宿主时 OnHostStart 返回 false，
    //    新适配器仍然请求本 GPU。
    {
        rkidd::RecoveryPolicy p;
        p.stage = RecoveryStage::Critical;
        p.OnAdapterReinit();
        CHECK(p.stage == RecoveryStage::Gpu);
        rkidd::HostRecord r;
        r.gpuLuid = 0x002a900e;
        CHECK(!p.OnHostStart(r, true, 0x002a900e, true, 9000));
        CHECK(p.stage == RecoveryStage::Gpu);
    }
    // 3) 缺省状态上调用不改任何字段：第一次初始化之后没有 D0 退出过，复位与不复位相同。
    {
        rkidd::RecoveryPolicy p;
        p.OnAdapterReinit();
        CHECK(p.stage == RecoveryStage::Gpu);
        CHECK_EQ(p.book.perHost, rkidd::kDefaultGpuInstancesPerHost);
        CHECK_EQ(p.book.instances, 0);
    }
}

// 卡死看门狗：重放开发板实测日志的时间线，检查"该不该换宿主"。时刻取自日志行。
static void TestStallWatch(void)
{
    const uint64_t T = rkidd::kStallRecycleMs;
    // 1) 开机 + 静止桌面（开发板实测）：COMMIT 起计时，第一条链 SET_DEVICE 0x887a0026 失败、
    //    UNASSIGN（这条链没帧，不解除），第二条链 5.0 s 后首帧。之后桌面静止一小时、没有任何新帧：不换宿主。
    {
        rkidd::StallWatch w;
        CHECK(w.OnCommitModes(true, Ms(8, 55, 12, 265)));
        CHECK(!w.OnSwapChainEnded(false, false, Ms(8, 55, 17, 8)));    // 已在计时：起点不后移
        CHECK(!w.OnUnassign(Ms(8, 55, 17, 20)));
        CHECK(w.armed);
        CHECK_EQ(w.OnFirstFrame(Ms(8, 55, 17, 299)), 5034);
        CHECK(!FiresBetween(w, Ms(8, 55, 17, 299), Ms(9, 55, 17, 299)));
        // 同一宿主里 COMMIT_MODES 重报活动路径（模式不变）：不重新计时
        CHECK(!w.OnCommitModes(true, Ms(9, 0, 0, 0)));
    }
    // 2) GPU 移除后的正常恢复：交换链出错退出 → 很久才有新 GPU 实例的首帧。60 s 不换；原 25 s 会误换。
    {
        struct { uint64_t exitMs, assignFailMs, unassignMs, firstMs; } cases[] = {
            { Ms(15, 0, 46, 935), Ms(15, 1, 20, 569), Ms(15, 1, 20, 580), Ms(15, 1, 21, 65) },    // 开发板实测（34.1 s）
            { Ms(21, 27, 5, 13), Ms(21, 27, 32, 199), Ms(21, 27, 32, 210), Ms(21, 27, 32, 634) },  // 开发板实测（27.6 s）
            { Ms(8, 56, 18, 439), Ms(8, 56, 31, 478), Ms(8, 56, 31, 497), Ms(8, 56, 31, 865) },    // 开发板实测（13.4 s）
        };
        for (const auto& c : cases)
        {
            rkidd::StallWatch w;
            w.OnCommitModes(true, c.exitMs - 600000);
            Flowing(w, c.exitMs - 590000);
            CHECK(w.OnSwapChainEnded(false, true, c.exitMs));              // DEVICE_REMOVED：开始计时
            CHECK(!w.OnSwapChainEnded(false, false, c.assignFailMs));      // 新链 SET_DEVICE 0x887a0026
            CHECK(!w.OnUnassign(c.unassignMs));                            // 没帧的链被收回：不解除
            CHECK(!FiresBetween(w, c.exitMs, c.firstMs));
            if (c.firstMs - c.exitMs >= 25000) { CHECK(FiresBetween(w, c.exitMs, c.firstMs, 25000)); }   // 原阈值会误换
            CHECK(w.OnFirstFrame(c.firstMs) == c.firstMs - c.exitMs);
            CHECK(!FiresBetween(w, c.firstMs, c.firstMs + 3600000));
        }
    }
    // 3) 开发板卡死（开发板实测）：出错退出后再无 ASSIGN / UNASSIGN / COMMIT。满 60 s 换宿主。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, Ms(9, 7, 28, 488));
        Flowing(w, Ms(9, 9, 6, 131));
        CHECK(w.OnSwapChainEnded(false, true, Ms(9, 9, 22, 34)));
        CHECK(!w.Expired(Ms(9, 9, 22, 34) + T - 1, T));
        CHECK(w.Expired(Ms(9, 9, 22, 34) + T, T));
    }
    // 4) 拓扑切走再切回（开发板实测）：UNASSIGN 收场 → COMMIT 路径不活动 → 87 s → COMMIT 活动 →
    //    首帧。全程不换宿主。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, Ms(8, 18, 0, 0));
        Flowing(w, Ms(8, 18, 54, 791));
        CHECK(!w.OnSwapChainEnded(true, true, Ms(8, 20, 38, 776)));    // terminate 收场：不计时
        CHECK(!w.OnUnassign(Ms(8, 20, 38, 875)));
        CHECK(!w.OnCommitModes(false, Ms(8, 20, 38, 885)));
        CHECK(!FiresBetween(w, Ms(8, 20, 38, 885), Ms(8, 22, 5, 157)));
        CHECK(w.OnCommitModes(true, Ms(8, 22, 5, 157)));                // 路径重新活动：等首帧
        CHECK_EQ(w.OnFirstFrame(Ms(8, 22, 5, 987)), 830);
    }
    // 5) Windows 只撤交换链、不标路径不活动（例如显示器关闭时，未验证）：几小时不换宿主。
    //    a) 线程在等帧时收到 terminate；b) 线程先拿到 ACCESS_LOST（开发板实测：两次相隔 3 ms）再 UNASSIGN；
    //    c) 驱动里 UNASSIGN 先 join 处理线程，所以"UNASSIGN 在前、ACCESS_LOST 在后"到这里也是 b 的顺序。
    {
        rkidd::StallWatch a;
        a.OnCommitModes(true, 0);
        Flowing(a, 1000);
        CHECK(!a.OnSwapChainEnded(true, true, 100000));
        CHECK(!FiresBetween(a, 100000, 100000 + 4 * 3600000ull));
        rkidd::StallWatch b;
        b.OnCommitModes(true, 0);
        Flowing(b, 1000);
        CHECK(b.OnSwapChainEnded(false, true, 100000));
        CHECK(b.OnUnassign(100003));
        CHECK(!FiresBetween(b, 100003, 100003 + 4 * 3600000ull));
    }
    // 5b) 本驱动回 ABANDON（第 4 个 GPU 实例锁定 WARP；或失败预算回退，开发板实测：
    //     23:08:59.153 ABANDON → 23:09:00.415 WARP 首帧）：开始计时，OS 仍然在 WARP 上重建就不换；OS 不重建就满 60 s 换。
    //     前面那条 WARP 链若是被 UNASSIGN 收回的（不计时），只有 ABANDON 这一步能处理这种情况。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, 0);
        Flowing(w, 1000);
        CHECK(!w.OnSwapChainEnded(true, true, Ms(23, 8, 58, 0)));
        CHECK(!w.OnUnassign(Ms(23, 8, 58, 10)));
        CHECK(w.OnAbandon(Ms(23, 8, 59, 153)));
        CHECK(!w.OnAbandon(Ms(23, 8, 59, 500)));                        // 已在计时：起点不后移
        CHECK(!FiresBetween(w, Ms(23, 8, 59, 153), Ms(23, 9, 0, 415)));
        CHECK_EQ(w.OnFirstFrame(Ms(23, 9, 0, 415)), 1262);
        rkidd::StallWatch n;
        n.OnCommitModes(true, 0);
        Flowing(n, 1000);
        CHECK(!n.OnSwapChainEnded(true, true, 50000));
        CHECK(n.OnAbandon(50100));
        CHECK(!n.Expired(50100 + T - 1, T));
        CHECK(n.Expired(50100 + T, T));
    }
    // 6) 出错退出很久之后才来的 UNASSIGN 不算 OS 主动收回：仍然换宿主
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, 0);
        Flowing(w, 1000);
        CHECK(w.OnSwapChainEnded(false, true, 10000));
        CHECK(!w.OnUnassign(10000 + rkidd::kUnassignRaceMs + 1));
        CHECK(w.Expired(10000 + T, T));
    }
    // 7) 计时中路径变为不活动：停止；重新活动：从那一刻重新计时
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, 0);
        Flowing(w, 1000);
        CHECK(w.OnSwapChainEnded(false, true, 10000));
        CHECK(!w.OnCommitModes(false, 20000));
        CHECK(!w.armed);
        CHECK(!FiresBetween(w, 20000, 20000 + 10 * T));
        CHECK(w.OnCommitModes(true, 20000 + 10 * T));
        CHECK(!w.Expired(20000 + 11 * T - 1, T));
        CHECK(w.Expired(20000 + 11 * T, T));
    }
    // 8) 取帧中路径重报活动不计时（之后 terminate 收场也不会拿旧起点误判）
    {
        rkidd::StallWatch f;
        f.OnCommitModes(true, 0);
        Flowing(f, 1000);
        CHECK(!f.OnCommitModes(false, 2000));
        CHECK(!f.OnCommitModes(true, 3000));
        CHECK(!f.OnSwapChainEnded(true, true, 10 * T));
        CHECK(!FiresBetween(f, 10 * T, 20 * T));
        rkidd::StallWatch back;
        back.OnCommitModes(true, 10 * T);
        CHECK(!back.Expired(5000, T));                                  // 时间倒退不算
    }
    // 8b) 开发板实测：D0 退出期间取帧线程自行出错退出（rk3588idd-8720-final.log:638-661：4 条 WARP 链 05:54:51.700～.702 回
    //     0x887a0026、停止方为空，D0_EXIT 05:54:51.706 开始，交还交换链后 .717 起陆续结束）。驱动在 D0 退出开头按路径不活动报一次：
    //     之后的链结束都不开始计时（开发板旧驱动在 watchdog stopped 之后写了 WATCHDOG armed）。路径不活动时放弃也不计时。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, Ms(5, 52, 0, 0));
        for (int i = 0; i < 4; i++) { Flowing(w, Ms(5, 52, 5, 729)); }
        CHECK(!w.OnCommitModes(false, Ms(5, 54, 51, 706)));            // D0 退出开头
        for (int i = 0; i < 3; i++) { CHECK(!w.OnSwapChainEnded(false, true, Ms(5, 54, 51, 715))); }
        CHECK(!w.OnSwapChainEnded(false, true, Ms(5, 54, 51, 717)));   // 最后一条：路径已不活动，不计时
        CHECK(!w.armed);
        CHECK(!w.OnAbandon(Ms(5, 54, 51, 720)));
        CHECK(!w.armed);
        CHECK(!FiresBetween(w, Ms(5, 54, 51, 717), Ms(5, 54, 51, 717) + 2 * T));
        // 对照：不在 D0 退出开头报不活动，最后一条链结束就开始计时（开发板 661 行的情形）
        rkidd::StallWatch old;
        old.OnCommitModes(true, Ms(5, 52, 0, 0));
        for (int i = 0; i < 4; i++) { Flowing(old, Ms(5, 52, 5, 729)); }
        for (int i = 0; i < 3; i++) { CHECK(!old.OnSwapChainEnded(false, true, Ms(5, 54, 51, 715))); }
        CHECK(old.OnSwapChainEnded(false, true, Ms(5, 54, 51, 717)));
    }
    // 9) 换宿主次数：30 分钟窗口内最多 kMaxRecyclesPerWindow 次；满 30 分钟或开发板重启（tick 变小）作废
    {
        const uint64_t W = rkidd::kRecycleWindowMs;
        CHECK_EQ(rkidd::EffectiveRecycles(0, 0, 5000), 0);
        CHECK_EQ(rkidd::EffectiveRecycles(1, 1000, 1000 + W - 1), 1);
        CHECK_EQ(rkidd::EffectiveRecycles(1, 1000, 1000 + W), 0);
        CHECK_EQ(rkidd::EffectiveRecycles(2, 600000, 300000), 0);          // 重启过
        CHECK(rkidd::MayRecycle(0));
        CHECK(rkidd::MayRecycle(rkidd::kMaxRecyclesPerWindow - 1));
        CHECK(!rkidd::MayRecycle(rkidd::kMaxRecyclesPerWindow));
        // 每 10 分钟卡一次（每次换宿主后都恢复了）：第 3 次放弃；第 2 次之后满 30 分钟又允许
        uint32_t stored = 0;
        uint64_t last = 0;
        const uint64_t t0 = 3600000;
        bool allowed[4] = {};
        const uint64_t at[4] = { t0, t0 + 600000, t0 + 1200000, t0 + 600000 + W };
        for (int i = 0; i < 4; i++)
        {
            const uint32_t n = rkidd::EffectiveRecycles(stored, last, at[i]);
            allowed[i] = rkidd::MayRecycle(n);
            if (allowed[i]) { stored = n + 1; last = at[i]; }
        }
        CHECK(allowed[0] && allowed[1] && !allowed[2] && allowed[3]);
        CHECK_EQ(stored, 1);
        // UMDF 名额：一个窗口链里看门狗最多占 2 次，加上跨宿主预算的 3 次不超过 5 次重启
        static_assert(rkidd::kMaxRecyclesPerWindow + rkidd::kHostBudgetN <= 5, "watchdog recycles + cross-host budget must fit UMDF's 5 restarts");
    }
}

// ---- 同一渲染适配器上的失败预算 ----------------------------------------------------------------------------
// 一次处理线程退出，原样取自开发板日志：起点 = RUN enter，终点 = RUN_CORE exit（取帧失败的三条取 THREAD_EXIT），
// hr 是 SET_DEVICE / THREAD_EXIT 行的值，frames 是取到的帧数。开发板这些行都是 terminated=0。
struct ExitRow
{
    const char* what;
    uint64_t startMs, endMs;
    uint32_t hr;
    unsigned frames;
};

// 对照规则（不按渲染适配器分账）：没收到 terminate，且没取到帧或不足 10 s 就退出，记一次；取到帧且活过 10 s 清零。
static uint32_t OldRule(uint32_t failures, const ExitRow& r)
{
    if (r.frames != 0 && r.endMs - r.startMs >= 10000) { return 0; }
    return failures + 1;
}

// 按日志顺序重放一段：新规则全程为 0、渲染适配器不换；同一序列按旧规则在第 oldTripAt 条（从 1 数）记满 4 次，
// 与开发板日志里 SET_RENDER_ADAPTER fallback / PARK_SWAPCHAIN 前的 teardowns=4 对上，说明输入就是出问题的那段。
static void ReplayExits(uint64_t luid, const ExitRow* rows, unsigned n, uint32_t oldStart, unsigned oldTripAt)
{
    rkidd::RenderFailureBudget b;
    b.OnAssign(luid);
    uint32_t old = oldStart;
    unsigned trip = 0;
    for (unsigned i = 0; i < n; i++)
    {
        const ExitRow& r = rows[i];
        const bool hadFrames = r.frames != 0;
        const uint64_t elapsed = r.endMs - r.startMs;
        const rkidd::FailureAction a = rkidd::ClassifySwapChainExit(r.hr, 0, false, hadFrames, elapsed);
        const rkidd::FailureAction want = (hadFrames && elapsed >= rkidd::kHealthySwapChainMs) ? rkidd::FailureAction::Reset
                                                                                               : rkidd::FailureAction::Ignore;
        if (a != want) { printf("  row: %s\n", r.what); }
        CHECK(a == want);
        // 退出前 UNASSIGN 已到（开发板相隔 0～2 ms，驱动里算 stopped）：同样不记
        CHECK(rkidd::ClassifySwapChainExit(r.hr, 0, true, hadFrames, elapsed) == rkidd::FailureAction::Ignore);
        b.OnExit(luid, a);
        CHECK_EQ(b.failures, 0);
        CHECK(!b.Exhausted());                                // 下一次 ASSIGN 仍然建设备，不退 WARP
        old = OldRule(old, r);
        if (trip == 0 && old >= rkidd::kMaxRenderFailures) { trip = i + 1; }
    }
    CHECK_EQ(trip, oldTripAt);
}

static void TestFailureBudget()
{
    using rkidd::FailureAction;
    const uint64_t gpu = 0x373f14, warp = 0xb288;
    const uint32_t AL = rkidd::kAccessLost;

    // 1) 宿主 4444，GPU 上：1 台变 4 台（开发板实测）。s3 那次（只报 1 台时第一次 SetDevice 回 0x887a0026）是旧规则的起点 1。
    {
        const ExitRow s3[] = { { "s3 tid=8624 SetDevice", Ms(22,15,54,380), Ms(22,15,54,380), AL, 0 } };
        ReplayExits(gpu, s3, 1, 0, 0);
        const ExitRow rows[] = {
            { "tid=5012 SetDevice", Ms(22,21,42,685), Ms(22,21,42,690), AL, 0 },
            { "tid=1572 SetDevice", Ms(22,21,43,196), Ms(22,21,43,201), AL, 0 },
            { "tid=6784 SetDevice", Ms(22,21,43,760), Ms(22,21,43,763), AL, 0 },   // 旧规则此处满 4：43.786 退 WARP
            { "tid=8476 acquire frames=4", Ms(22,21,42,956), Ms(22,21,43,786), AL, 4 },
            { "tid=6896 acquire frames=220", Ms(22,19,41,435), Ms(22,21,43,786), AL, 220 },
            { "tid=7796 acquire frames=3", Ms(22,21,43,494), Ms(22,21,43,786), AL, 3 },
        };
        ReplayExits(gpu, rows, ARRAYSIZE(rows), 1, 3);
    }
    // 2) 宿主 4444 退到 WARP 之后：4 次 SetDevice 回 0x887a0026 把旧规则记满，47.585 停车；
    //    三条 WARP 链取到帧、11 s 后被收回，按健康结束清零（开发板实测）。
    {
        const ExitRow rows[] = {
            { "warp tid=7156 SetDevice", Ms(22,21,47,455), Ms(22,21,47,464), AL, 0 },
            { "warp tid=3040 SetDevice", Ms(22,21,47,508), Ms(22,21,47,516), AL, 0 },
            { "warp tid=5420 SetDevice", Ms(22,21,47,546), Ms(22,21,47,550), AL, 0 },
            { "warp tid=1664 SetDevice", Ms(22,21,47,577), Ms(22,21,47,581), AL, 0 },  // 旧规则此处满 4：停车
            { "warp tid=5408 acquire frames=2", Ms(22,21,47,564), Ms(22,21,58,866), AL, 2 },
            { "warp tid=5704 acquire frames=2", Ms(22,21,47,536), Ms(22,21,58,866), AL, 2 },
            { "warp tid=5432 acquire frames=2", Ms(22,21,47,490), Ms(22,21,58,869), AL, 2 },
        };
        ReplayExits(warp, rows, ARRAYSIZE(rows), 0, 4);
    }
    // 3) 新宿主 6460 读到 Count = 4，GPU 上同样的序列，01.863 退 WARP（开发板实测）。
    {
        const ExitRow rows[] = {
            { "6460 tid=9956 SetDevice", Ms(22,23,0,453), Ms(22,23,0,459), AL, 0 },
            { "6460 tid=5664 SetDevice", Ms(22,23,0,948), Ms(22,23,0,952), AL, 0 },
            { "6460 tid=1008 SetDevice", Ms(22,23,1,392), Ms(22,23,1,400), AL, 0 },
            { "6460 tid=9892 SetDevice", Ms(22,23,1,836), Ms(22,23,1,841), AL, 0 },   // 旧规则此处满 4
            { "6460 tid=7196 acquire frames=6", Ms(22,23,0,713), Ms(22,23,1,869), AL, 6 },
            { "6460 tid=7564 acquire frames=3", Ms(22,23,1,626), Ms(22,23,1,871), AL, 3 },
            { "6460 tid=3308 acquire frames=4", Ms(22,23,1,182), Ms(22,23,1,871), AL, 4 },
        };
        ReplayExits(gpu, rows, ARRAYSIZE(rows), 0, 4);
    }
    // 4) 新宿主 6460 在 WARP 上：4 次 SetDevice 回 0x887a0026，05.891 停车（开发板实测）。
    {
        const ExitRow rows[] = {
            { "6460 warp tid=7020 SetDevice", Ms(22,23,5,811), Ms(22,23,5,817), AL, 0 },
            { "6460 warp tid=7088 SetDevice", Ms(22,23,5,840), Ms(22,23,5,842), AL, 0 },
            { "6460 warp tid=9524 SetDevice", Ms(22,23,5,866), Ms(22,23,5,870), AL, 0 },
            { "6460 warp tid=7456 SetDevice", Ms(22,23,5,884), Ms(22,23,5,886), AL, 0 },
        };
        ReplayExits(warp, rows, ARRAYSIZE(rows), 0, 4);
    }

    // 5) 真失败照算：设备已移除时的 0x887a0026、DXGI_ERROR_DEVICE_REMOVED / DEVICE_HUNG / UNSUPPORTED、
    //    E_FAIL、系统内存帧的 0xd000000d（开发板实测的对照组，见 rk3588idd.cpp 的取帧注释）。
    //    deviceReason 取 DXGI_ERROR_DEVICE_REMOVED、DXGI_ERROR_DEVICE_RESET（[SDK: winerror.h]）各一遍。
    {
        rkidd::RenderFailureBudget b;
        b.OnAssign(gpu);
        CHECK(rkidd::ClassifySwapChainExit(AL, 0x887a0005u, false, false, 30) == FailureAction::Count);
        CHECK(rkidd::ClassifySwapChainExit(AL, 0x887a0007u, false, true, 9999) == FailureAction::Count);
        const uint32_t real[] = { 0x887a0005u, 0x887a0006u, 0x887a0004u, 0x80004005u, 0xd000000du };
        for (const uint32_t hr : real)
        {
            const FailureAction a = rkidd::ClassifySwapChainExit(hr, 0, false, true, 9999);
            CHECK(a == FailureAction::Count);
            b.OnExit(gpu, a);
        }
        CHECK_EQ(b.failures, rkidd::kMaxRenderFailures);       // 计到上限为止，不溢出
        CHECK(b.Exhausted());                                  // 下一次 ASSIGN 进入下一阶段
        // 停止请求、正常收场都不算
        CHECK(rkidd::ClassifySwapChainExit(0x80004005u, 0, true, false, 1) == FailureAction::Ignore);
        CHECK(rkidd::ClassifySwapChainExit(0, 0, false, false, 1) == FailureAction::Ignore);
        // 健康结束清零：10 s 边界
        CHECK(rkidd::ClassifySwapChainExit(0x887a0005u, 0, false, true, rkidd::kHealthySwapChainMs - 1) == FailureAction::Count);
        const FailureAction healthy = rkidd::ClassifySwapChainExit(0x887a0005u, 0, false, true, rkidd::kHealthySwapChainMs);
        CHECK(healthy == FailureAction::Reset);
        b.OnExit(gpu, healthy);
        CHECK_EQ(b.failures, 0);
        // 换了渲染适配器从 0 重计；旧适配器上的线程晚退出，不记到新适配器头上
        b.OnExit(gpu, FailureAction::Count);
        CHECK_EQ(b.failures, 1);
        b.OnAssign(warp);
        CHECK_EQ(b.failures, 0);
        b.OnExit(gpu, FailureAction::Count);
        b.OnExit(gpu, FailureAction::Reset);
        CHECK_EQ(b.failures, 0);
        b.OnExit(warp, FailureAction::Count);
        CHECK_EQ(b.failures, 1);
        b.OnAssign(warp);                                      // 同一渲染适配器再 ASSIGN 不清零
        CHECK_EQ(b.failures, 1);
    }
    // 6) 系统一直收回、一直没有帧（[推断]）：预算不记，由卡死看门狗作为最后的处理：出错退出开始计时，60 s 没有首帧到期。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, 0);
        CHECK_EQ(w.OnFirstFrame(100), 100);
        CHECK(w.OnSwapChainEnded(false, true, 1000));          // 被收回：开始计时
        for (uint64_t t = 1100; t < 30000; t += 300) { CHECK(!w.OnSwapChainEnded(false, false, t)); }
        CHECK(!w.Expired(1000 + rkidd::kStallRecycleMs - 1, rkidd::kStallRecycleMs));
        CHECK(w.Expired(1000 + rkidd::kStallRecycleMs, rkidd::kStallRecycleMs));
    }
}

// ---- 停止请求与多台显示器的看门狗状态 ---------------------------------------------------------------------
static void TestStopAndMultipleChains()
{
    // 1) 停止事件手动复位：被一次等待"用掉"之后仍可见；帧事件一直置位（连续有帧）时也先返回停止。
    {
        rkidd::ThreadStop stop;
        HANDLE frame = CreateEvent(nullptr, TRUE, TRUE, nullptr);
        CHECK(frame != nullptr);
        CHECK(stop.Event() != nullptr);
        CHECK(!stop.Requested());
        CHECK_EQ(stop.WaitForFrame(frame, 0), WAIT_OBJECT_0 + 1);
        CHECK_EQ(stop.Request(rkidd::StopBy::Depart), rkidd::StopBy::Depart);
        CHECK_EQ(stop.Request(rkidd::StopBy::Unassign), rkidd::StopBy::Depart);   // 重复请求无害，第一个停止方不变
        for (unsigned i = 0; i < 8; ++i)
        {
            CHECK(stop.Requested());
            CHECK_EQ(stop.WaitForFrame(frame, 0), WAIT_OBJECT_0);
            CHECK_EQ(WaitForSingleObject(stop.Event(), 0), WAIT_OBJECT_0);
        }
        CHECK_EQ(stop.Settle(), rkidd::StopBy::Depart);       // 线程不删交换链
        CloseHandle(frame);
        // 帧事件没置位：超时
        rkidd::ThreadStop idle;
        HANDLE none = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        CHECK_EQ(idle.WaitForFrame(none, 0), WAIT_TIMEOUT);
        CloseHandle(none);
        // 线程先认领删除（自己出错退出）后，UNASSIGN 的停止请求照样置事件，但拿到 None
        rkidd::ThreadStop self;
        CHECK_EQ(self.Settle(), rkidd::StopBy::None);
        CHECK_EQ(self.Request(rkidd::StopBy::Unassign), rkidd::StopBy::None);
        CHECK_EQ(WaitForSingleObject(self.Event(), 0), WAIT_OBJECT_0);
        CHECK(!self.Requested());
    }
    // 2) 宿主 4444 的 4 台（开发板实测）：
    //    tid 6896 从 22:19:41 起取帧；4 台到达后 8476、7796 取到首帧；43.786 三条同时被收回。旧状态只有一个
    //    flowing，第一条结束就开始计时；按条计数时最后一条结束才开始计时。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, Ms(22, 19, 41, 0));
        (void)w.OnFirstFrame(Ms(22, 19, 41, 500));            // tid 6896
        CHECK(!w.OnCommitModes(true, Ms(22, 21, 42, 370)));    // paths=4：已有链在取帧，不计时
        (void)w.OnFirstFrame(Ms(22, 21, 42, 963));             // tid 8476
        (void)w.OnFirstFrame(Ms(22, 21, 43, 503));             // tid 7796
        CHECK_EQ(w.flowingCount, 3);
        CHECK(!w.OnSwapChainEnded(false, true, Ms(22, 21, 43, 786)));
        CHECK(!w.OnSwapChainEnded(false, true, Ms(22, 21, 43, 786)));
        CHECK(w.flowing);
        CHECK(w.OnSwapChainEnded(false, true, Ms(22, 21, 43, 786)));    // 最后一条：开始计时
        CHECK(!w.flowing);
        // 47.784 起三台取到首帧：解除计时
        CHECK(w.OnFirstFrame(Ms(22, 21, 47, 784)) == Ms(22, 21, 47, 784) - Ms(22, 21, 43, 786));
        (void)w.OnFirstFrame(Ms(22, 21, 47, 798));
        (void)w.OnFirstFrame(Ms(22, 21, 47, 813));
        CHECK_EQ(w.flowingCount, 3);
        CHECK(!w.armed);
        // 58.864 三条链被收回（开发板 58.877 WATCHDOG armed）：最后一条结束才开始计时，60 s 内没有首帧就到期
        CHECK(!w.OnSwapChainEnded(false, true, Ms(22, 21, 58, 866)));
        CHECK(!w.OnSwapChainEnded(false, true, Ms(22, 21, 58, 866)));
        CHECK(w.OnSwapChainEnded(false, true, Ms(22, 21, 58, 869)));
        CHECK(!w.Expired(Ms(22, 21, 58, 869) + rkidd::kStallRecycleMs - 1, rkidd::kStallRecycleMs));
        CHECK(w.Expired(Ms(22, 21, 58, 869) + rkidd::kStallRecycleMs, rkidd::kStallRecycleMs));
    }
    // 3) 一台在取帧时另一台出错退出（[推断]）：不开始计时；取帧那台也结束后才计时。
    {
        rkidd::StallWatch w;
        w.OnCommitModes(true, 0);
        (void)w.OnFirstFrame(1000);
        CHECK(!w.OnSwapChainEnded(false, false, 2000));        // 没取到帧的那台出错退出：另一台还在取帧
        CHECK(!FiresBetween(w, 2000, 2000 + 2 * rkidd::kStallRecycleMs));
        CHECK(w.OnSwapChainEnded(false, true, 3000));          // 取帧那台也出错退出：开始计时
        CHECK(w.Expired(3000 + rkidd::kStallRecycleMs, rkidd::kStallRecycleMs));
    }
}

int main(void)
{
    TestRenderPolicy();
    TestRecoveryStages();
    TestD0RoundTrip();
    TestStallWatch();
    TestFailureBudget();
    TestStopAndMultipleChains();
    TestVmonPolicy();      // idd_vmon_policy_test.cpp（同一组计数）
    TestEdid();            // idd_edid_test.cpp（同一组计数）
    TestSwapChainPolicy(); // idd_swapchain_test.cpp（同一组计数）
    printf("%d checks, %d failed\n", g_checks, g_fail);
    printf(g_fail ? "FAILED\n" : "ALL PASSED\n");
    return g_fail ? 1 : 0;
}
