// idd_swapchain_test.cpp：idd/idd_swapchain_policy.h 的 PC 单测。
// 编译运行：pwsh -NoProfile -File idd\test\run.ps1（与 idd_render_policy_test.cpp 编进同一个 exe，共用计数）。
// 覆盖：
//   - 裁决 SwapChainClaim：谁先到谁定，两边拿到同一个结果；两条真线程抢 2000 次。
//   - 三张表 ThreadDeletesSwapChain、StopperWaits、AcceptSwapChain 的每个取值。
//   - 按开发板日志的先后原样重放交换链拆除序列：宿主 1268 与 1148 的 -Count 4 → 1（停止响应、访问违例），
//     只离开一台，宿主正常停止（UNASSIGN 与取帧失败同一毫秒，两种先后都试），以及派链后立即收回。
//     新规则下没有删错句柄、没有回调等一条要进同一临界区的线程；同一序列按旧规则复现开发板的两种故障。
// idd_swapchain_policy.h 故意排在其它头之前 include：它不许依赖 Windows 头。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-DRV-SWAP
#include "../idd_swapchain_policy.h"

#include <cstdio>
#include <initializer_list>
#include <thread>

extern int g_fail;
extern int g_checks;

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

using rkidd::StopBy;

static const StopBy kAllStopBy[] = { StopBy::None, StopBy::Unassign, StopBy::Reassign, StopBy::Depart, StopBy::Cleanup };

static void TestClaimAndTables()
{
    // 1) 两张表与派链判定的每个取值
    for (StopBy by : kAllStopBy)
    {
        const bool deletes = by == StopBy::None || by == StopBy::Unassign;
        CHECK_EQ(rkidd::ThreadDeletesSwapChain(by), deletes);
        const bool waits = by == StopBy::Unassign || by == StopBy::Depart;
        CHECK_EQ(rkidd::StopperWaits(by), waits);
        CHECK(rkidd::StopByName(by)[0] != '?');
    }
    CHECK(rkidd::AcceptSwapChain(false));
    CHECK(!rkidd::AcceptSwapChain(true));
    CHECK(rkidd::StopByName((StopBy)9)[0] == '?');

    // 2) 停止方先到：线程退出时拿到第一个停止方，后到的停止方不改结果
    for (StopBy by : kAllStopBy)
    {
        if (by == StopBy::None) { continue; }
        rkidd::SwapChainClaim c;
        CHECK(!c.StopRequested());
        CHECK_EQ(c.Stop(by), by);
        CHECK(c.StopRequested());
        CHECK_EQ(c.Stop(StopBy::Cleanup), by);
        CHECK_EQ(c.Settle(), by);
        CHECK_EQ(c.Settle(), by);
    }
    // 3) 线程先到（自己出错退出）：认领删除；之后的停止方都拿到 None，StopRequested 保持 false
    {
        rkidd::SwapChainClaim c;
        CHECK_EQ(c.Settle(), StopBy::None);
        CHECK_EQ(c.Stop(StopBy::Unassign), StopBy::None);
        CHECK_EQ(c.Stop(StopBy::Reassign), StopBy::None);
        CHECK(!c.StopRequested());
        CHECK_EQ(c.Settle(), StopBy::None);
    }
    // 4) 两条真线程抢：一条当取帧线程 Settle，一条当 UNASSIGN Stop。两边拿到同一个结果，且只有一方"删"。
    {
        int threadWins = 0, stopperWins = 0, disagree = 0;
        for (int i = 0; i < 2000; i++)
        {
            rkidd::SwapChainClaim c;
            StopBy fromThread = StopBy::Cleanup, fromStopper = StopBy::Cleanup;
            std::thread a([&] { fromThread = c.Settle(); });
            std::thread b([&] { fromStopper = c.Stop(StopBy::Unassign); });
            a.join();
            b.join();
            if (fromThread != fromStopper) { disagree++; }
            if (fromThread == StopBy::None) { threadWins++; } else { stopperWins++; }
        }
        CHECK_EQ(disagree, 0);
        CHECK_EQ(threadWins + stopperWins, 2000);
    }
}

// ---- 重放模型 ----------------------------------------------------------------------------------------------------------
// 模型代替 IddCx 与驱动，只保留与拆除有关的状态。对 IddCx 的假设（依据见 docs/virtual-display/driver/swapchain/README.md
// 的"交换链的拆除"一节）：
//   1. 交换链按地址分配，释放的地址后进先出地给下一条交换链（开发板同一句柄值 FFFFFE0059ECF518 在 0.6 s 内先后属于
//      四条交换链）。删除按地址找对象：地址上没有活的交换链 = 访问违例；有活的、但不是线程当初拿到的那条 = 删错。
//   2. 派链回调期间 IddCx 持这台显示器的临界区；删交换链要进它所属显示器的临界区。
//   3. UNASSIGN 回调不持临界区。
//   4. IddCxMonitorDeparture：这台有活的交换链时先同步调 UNASSIGN；派链回调占着临界区时等它返回；然后回收这台的
//      交换链，删显示器对象（驱动的清理回调在这里运行）。
//   5. [推断] 同一台已有活的交换链时再派链，IddCx 先回收旧链。开发板上没有出现：旧规则下派链前旧链都已被线程删掉。
//      新规则下线程不删，这一条让旧规则的触发序列能原样输入新规则。
// 线程何时退出、回调何时进出，按开发板日志的先后由测试逐条输入。
enum class Rules { Old, New };

struct SwapSim
{
    static constexpr int kMaxSwaps = 32;
    static constexpr int kMaxThreads = 16;

    struct Swap { uint32_t addr = 0; int slot = -1; bool live = false; };
    struct Thread
    {
        uint32_t tid = 0;
        int slot = -1;
        int swap = -1;
        rkidd::SwapChainClaim claim;
        bool exited = false;
    };
    struct Monitor
    {
        bool present = false;
        bool retired = false;
        int thread = -1;              // 挂在这台上的取帧线程
        int current = -1;             // IddCx 眼里这台当前的交换链
        bool assignInFlight = false;  // 派链回调还没返回（持临界区）
        int assignWaitsFor = -1;      // 派链回调在等的线程（旧规则）
        bool assignDeadlocked = false;
        bool departPending = false;   // IddCxMonitorDeparture 在等派链回调返回
    };

    Rules rules;
    Swap swaps[kMaxSwaps];
    int nSwaps = 0;
    uint32_t freeAddrs[kMaxSwaps] = {};
    int nFree = 0;
    uint32_t nextAddr = 0x1000;
    Thread threads[kMaxThreads];
    int nThreads = 0;
    Monitor mon[4];

    int driverDeletes = 0;    // 驱动删到了线程自己的交换链
    int iddcxReclaims = 0;    // IddCx 回收（离开、设备拆除、[推断] 换链）
    int accessViolations = 0; // 删的地址上没有活的交换链
    int wrongDeletes = 0;     // 删到了别的交换链
    int deadlocks = 0;        // 回调在等的线程要进这个回调持有的临界区
    int syncUnassigns = 0;    // IddCxMonitorDeparture 里同步调的 UNASSIGN
    int handOffs = 0;         // 新规则：回调里不等、交给设备上下文的线程

    explicit SwapSim(Rules r) : rules(r) {}

    int Alloc(int slot)
    {
        const uint32_t addr = nFree > 0 ? freeAddrs[--nFree] : (nextAddr += 0x100);
        swaps[nSwaps] = Swap{addr, slot, true};
        return nSwaps++;
    }
    void Free(int s)
    {
        swaps[s].live = false;
        freeAddrs[nFree++] = swaps[s].addr;
    }
    int FindThread(uint32_t tid)
    {
        for (int i = 0; i < nThreads; i++) { if (threads[i].tid == tid) { return i; } }
        return -1;
    }
    void StartThread(int slot, uint32_t tid)
    {
        Thread& t = threads[nThreads];
        t.tid = tid;
        t.slot = slot;
        t.swap = mon[slot].current;
        mon[slot].thread = nThreads++;
    }
    // 开机已在场的一台：有交换链、有线程在取帧
    void Present(int slot, uint32_t tid)
    {
        mon[slot].present = true;
        mon[slot].current = Alloc(slot);
        StartThread(slot, tid);
    }

    // 线程按地址删交换链。返回 false = 卡在派链回调持有的临界区里（死锁）。
    bool DriverDelete(int t)
    {
        const uint32_t addr = swaps[threads[t].swap].addr;
        int target = -1;
        for (int s = 0; s < nSwaps; s++) { if (swaps[s].live && swaps[s].addr == addr) { target = s; } }
        if (target < 0) { accessViolations++; return true; }
        if (target != threads[t].swap) { wrongDeletes++; }
        const Monitor& m = mon[swaps[target].slot];
        if (m.assignInFlight && m.assignWaitsFor == t) { deadlocks++; return false; }
        if (target == threads[t].swap) { driverDeletes++; }
        Free(target);
        return true;
    }
    // 线程退出路径：与停止方裁决，按规则决定删不删。
    void Exit(int t)
    {
        if (t < 0 || threads[t].exited) { return; }
        threads[t].exited = true;
        const StopBy by = threads[t].claim.Settle();
        const bool deletes = rules == Rules::Old ? true : rkidd::ThreadDeletesSwapChain(by);
        bool done = true;
        if (deletes) { done = DriverDelete(t); }
        if (!done) { mon[threads[t].slot].assignDeadlocked = true; }
    }
    // 停止方让线程停下。holdsLock = 等的一方持哪台的临界区（派链回调），-1 = 不持。
    // 不持锁的等待在模型里用"线程马上退出"表示；持锁的等待记下来，线程按日志退出时再判死锁。
    void StopThread(int t, StopBy by, int holdsLock)
    {
        if (t < 0) { return; }
        (void)threads[t].claim.Stop(by);
        const bool waits = rules == Rules::Old ? true : rkidd::StopperWaits(by);
        if (!waits) { handOffs++; return; }
        if (threads[t].exited) { return; }
        if (holdsLock >= 0)
        {
            mon[holdsLock].assignWaitsFor = t;
            return;   // 等到 ThreadExit 事件
        }
        Exit(t);      // 不持锁的等待：线程退出后才往下走
    }

    // ---- 开发板事件 ----
    // ApplySlotPlan 的第一次对账：几台一起请求停止（新规则同时标为离开中）
    void RequestDepart(std::initializer_list<int> slots)
    {
        for (int slot : slots)
        {
            if (rules == Rules::New) { mon[slot].retired = true; }
            if (mon[slot].thread >= 0) { (void)threads[mon[slot].thread].claim.Stop(StopBy::Depart); }
        }
    }
    void ThreadExit(uint32_t tid) { Exit(FindThread(tid)); }   // 新规则下没起的线程：没有这一事件
    // DepartMonitor 的第一步（MONITOR_STOP）：对账线程等这台的线程退出
    void DepartJoin(int slot)
    {
        if (rules == Rules::New) { mon[slot].retired = true; }
        const int t = mon[slot].thread;
        mon[slot].thread = -1;
        StopThread(t, StopBy::Depart, -1);
    }
    // UNASSIGN 回调（系统发的，或 IddCxMonitorDeparture 同步调的）。线程没删（第一个停止方不是 UNASSIGN）的
    // 交换链留给 IddCx，模型在离开或设备拆除时回收。
    void Unassign(int slot)
    {
        const int t = mon[slot].thread;
        mon[slot].thread = -1;
        StopThread(t, StopBy::Unassign, -1);
    }
    void AssignBegin(int slot)
    {
        Monitor& m = mon[slot];
        if (m.current >= 0 && swaps[m.current].live) { Free(m.current); iddcxReclaims++; }   // 假设 5
        m.current = Alloc(slot);
        m.assignInFlight = true;
        m.assignWaitsFor = -1;
        if (rules == Rules::New && !rkidd::AcceptSwapChain(m.retired))
        {
            m.assignInFlight = false;   // 离开中：回调立即返回，不碰旧线程
            return;
        }
        const int old = m.thread;
        if (rules == Rules::New) { m.thread = -1; }   // 新规则：交给设备上下文
        StopThread(old, StopBy::Reassign, slot);
        if (rules == Rules::Old) { m.thread = -1; }
    }
    void AssignEnd(int slot, uint32_t newTid)
    {
        Monitor& m = mon[slot];
        if (!m.assignInFlight || m.assignDeadlocked) { return; }   // 已立即返回，或在回调里互等
        if (rules == Rules::Old || rkidd::AcceptSwapChain(m.retired)) { StartThread(slot, newTid); }
        m.assignInFlight = false;
        if (m.departPending) { DepartFinish(slot); }
    }
    // DepartMonitor 的第二步（MONITOR_DEPART begin）：IddCxMonitorDeparture
    void DepartCall(int slot)
    {
        Monitor& m = mon[slot];
        if (m.current >= 0 && swaps[m.current].live) { syncUnassigns++; Unassign(slot); }
        if (m.assignInFlight) { m.departPending = true; return; }
        DepartFinish(slot);
    }
    void DepartFinish(int slot)
    {
        Monitor& m = mon[slot];
        m.departPending = false;
        if (m.current >= 0 && swaps[m.current].live) { Free(m.current); iddcxReclaims++; }
        m.present = false;
        // 显示器对象的清理回调：旧规则 join，新规则交出去
        const int t = m.thread;
        m.thread = -1;
        if (rules == Rules::Old)
        {
            if (t >= 0) { (void)threads[t].claim.Stop(StopBy::Cleanup); }
            return;   // 旧规则在这里 join；线程按日志的时刻退出
        }
        StopThread(t, StopBy::Cleanup, -1);
    }
    // 设备停用：IddCx 回收每台还活着的交换链并删显示器对象
    void DeviceStop()
    {
        for (int slot = 0; slot < 4; slot++)
        {
            if (!mon[slot].present) { continue; }
            DepartFinish(slot);
        }
    }

    bool Clean() const { return accessViolations == 0 && wrongDeletes == 0 && deadlocks == 0; }
    bool ThreadRunning(int slot) const
    {
        const int t = mon[slot].thread;
        return t >= 0 && !threads[t].exited;
    }
};

// 宿主 1268（开发板实测）。
// 派链回调属于哪一台按转储与先后推断：.356 那次是第 2 台（它的线程 8860 在第 2 台的 IddCxMonitorDeparture 里被停，
// 离开在 8860 退出后 3 ms 返回）；.613 与 .816 两次是第 1 台（转储里派链回调持第 1 台的临界区，等的是 1944）。
static void ReplayHost1268(SwapSim& s)
{
    s.Present(0, 8944);   // 0x22f0：一直在取帧
    s.Present(1, 1032);
    s.Present(2, 3132);
    s.Present(3, 5460);
    s.RequestDepart({3, 2, 1});   // 21.276 VMON config gen=2 (changed: count)
    s.ThreadExit(1032);           // 21.278-21.293 THREAD_EXIT terminate ×3；WDF_DELETE after 依次 1032、5460、3132
    s.ThreadExit(5460);
    s.ThreadExit(3132);
    s.DepartJoin(3);              // 21.278 MONITOR_STOP slot=3
    s.DepartCall(3);              // 21.342 MONITOR_DEPART begin / 0x00000000 slot=3
    s.DepartJoin(2);              // 21.354 MONITOR_STOP slot=2
    s.AssignBegin(2);             // 21.356 ASSIGN_SWAPCHAIN (enter) tid=5768
    s.DepartCall(2);              // 21.364 MONITOR_DEPART begin slot=2；21.367 EVT_UNASSIGN tid=2268（同步）
    s.AssignEnd(2, 8860);         // 21.611 accepted；RUN enter tid=8860
    s.AssignBegin(1);             // 21.613 ASSIGN_SWAPCHAIN (enter)
    s.ThreadExit(8860);           // 开发板日志：21.615 stop requested before SetDevice；21.616 WDF_DELETE before
    s.AssignEnd(1, 1944);         // 21.810 accepted；RUN enter tid=1944
    s.AssignBegin(1);             // 21.816 ASSIGN_SWAPCHAIN (enter)
    s.ThreadExit(1944);           // 21.818 SET_DEVICE 0x80004005；21.820 WDF_DELETE before，之后没有 after
    s.DepartJoin(1);              // 21.843 MONITOR_STOP slot=1
    s.DepartCall(1);              // 21.845 MONITOR_DEPART begin slot=1；21.847 EVT_UNASSIGN tid=2268（同步）
    s.AssignEnd(1, 0);            // 旧规则：这一次派链回调不再返回
}

// 宿主 1148（开发板实测）。.901 的派链属于第 1 台：
// 第 2 台的离开（.904-.908）没被它挡住，第 1 台的离开（.916 起）一直没返回。
static void ReplayHost1148(SwapSim& s)
{
    s.Present(0, 9232);
    s.Present(1, 2112);
    s.Present(2, 6640);
    s.Present(3, 6536);
    s.RequestDepart({3, 2, 1});   // 57.817 VMON config gen=2
    s.ThreadExit(6536);           // 57.817-57.831 WDF_DELETE after 依次 6536、6640、2112
    s.ThreadExit(6640);
    s.ThreadExit(2112);
    s.DepartJoin(3);              // 57.817 MONITOR_STOP slot=3
    s.DepartCall(3);              // 57.881 / 57.885 slot=3 离开完成
    s.DepartJoin(2);              // 57.889 MONITOR_STOP slot=2
    s.AssignBegin(1);             // 57.901 ASSIGN_SWAPCHAIN (enter) tid=5272
    s.DepartCall(2);              // 57.904 / 57.908 slot=2 离开完成
    s.DepartJoin(1);              // 57.914 MONITOR_STOP slot=1
    s.DepartCall(1);              // 57.916 MONITOR_DEPART begin slot=1；57.918 EVT_UNASSIGN tid=9428
    s.AssignEnd(1, 6076);         // 58.180 accepted；RUN enter tid=6076
    s.ThreadExit(6076);           // 开发板日志：58.183 stop requested before SetDevice；58.188 WDF_DELETE before；VEH c0000005
    s.ThreadExit(9232);           // 58.806 第 0 台取帧回 0x887a0026（系统重配），自己退出
    s.AssignBegin(0);             // 58.933 ASSIGN_SWAPCHAIN (enter)
    s.AssignEnd(0, 7020);         // 59.161 accepted；59.175 FIRST_FRAME
}

// 只离开一台（开发板实测）
static void ReplaySingleDepart(SwapSim& s)
{
    s.Present(0, 8276);
    s.RequestDepart({0});         // 08.197 THREAD_EXIT terminate frames=56
    s.ThreadExit(8276);           // 08.204 WDF_DELETE before / after
    s.DepartJoin(0);              // 08.197 MONITOR_STOP slot=0
    s.DepartCall(0);              // 08.236 MONITOR_DEPART begin / 0x00000000 slot=0
}

// 宿主正常停止（停用设备，开发板实测）：UNASSIGN 与取帧回
// 0x887a0026 在同一毫秒（26.667），线程在 UNASSIGN 等待期间删链。谁先裁决不定，两种先后都试。
static void ReplayHostStop(SwapSim& s, bool unassignFirst)
{
    s.Present(0, 3164);
    if (unassignFirst)
    {
        s.Unassign(0);            // 26.667 EVT_UNASSIGN；26.671 UNASSIGN enter，线程在等待期间退出、删链
    }
    else
    {
        s.ThreadExit(3164);       // 开发板日志：26.667 THREAD_EXIT acquire failed hr=0x887a0026
        s.Unassign(0);            // 26.671 UNASSIGN enter；26.708 exit
    }
    s.DeviceStop();
}

// 派链后系统立即收回、再派（开发板实测）
static void ReplayAssignThenUnassign(SwapSim& s)
{
    s.mon[0].present = true;
    s.AssignBegin(0);             // 54.776 ASSIGN_SWAPCHAIN (enter)
    s.AssignEnd(0, 6492);         // 54.831 accepted；RUN enter tid=6492
    s.Unassign(0);                // 54.831 EVT_UNASSIGN；SetDevice 0x887a0026；54.840 WDF_DELETE；54.864 exit
    s.AssignBegin(0);             // 54.868 ASSIGN_SWAPCHAIN (enter)
    s.AssignEnd(0, 3164);         // 55.070 accepted
}

static void TestBoardReplays()
{
    // 1) 宿主 1268：旧规则复现开发板的停止响应。8860 删到第 1 台新派的交换链（地址被重用），1944 再删时等的是
    //    派链回调持有的第 1 台临界区，派链回调又在等 1944；第 1 台的离开一直不返回。
    {
        SwapSim old(Rules::Old);
        ReplayHost1268(old);
        CHECK_EQ(old.wrongDeletes, 2);           // 8860 与 1944 都删到了别的交换链
        CHECK_EQ(old.deadlocks, 1);
        CHECK(old.mon[1].assignDeadlocked);
        CHECK(old.mon[1].present);               // 第 1 台没离开完
        CHECK(!old.mon[2].present);
        CHECK(!old.mon[3].present);
        CHECK_EQ(old.syncUnassigns, 2);          // 21.367 与 21.847 两次 EVT_UNASSIGN
        SwapSim now(Rules::New);
        ReplayHost1268(now);
        CHECK(now.Clean());
        CHECK_EQ(now.driverDeletes, 0);          // 离开的三台都由 IddCx 回收
        CHECK_EQ(now.iddcxReclaims, 6);          // 三台原有的链，加上离开途中派给第 2、1 台的三条链
        CHECK(!now.mon[1].present);
        CHECK(!now.mon[2].present);
        CHECK(!now.mon[3].present);
        CHECK(now.ThreadRunning(0));             // 第 0 台仍然取帧
        CHECK_EQ(now.nThreads, 4);               // 离开中的台没有起新线程（8860、1944 不存在）
    }
    // 2) 宿主 1148：旧规则复现访问违例。6076 的交换链在第 1 台离开时已被 IddCx 回收，6076 再删就落在已释放的内存上。
    {
        SwapSim old(Rules::Old);
        ReplayHost1148(old);
        CHECK_EQ(old.accessViolations, 1);
        CHECK_EQ(old.deadlocks, 0);
        CHECK_EQ(old.syncUnassigns, 1);          // 57.918 那一次
        SwapSim now(Rules::New);
        ReplayHost1148(now);
        CHECK(now.Clean());
        CHECK_EQ(now.driverDeletes, 1);          // 只有第 0 台自己出错退出时删
        CHECK(now.ThreadRunning(0));
        CHECK(!now.mon[1].present);
        CHECK_EQ(now.nThreads, 5);               // 7020 起来了，6076 没起
    }
    // 3) 只离开一台：两种规则都正常（开发板旧规则这一步通过）
    for (Rules r : { Rules::Old, Rules::New })
    {
        SwapSim s(r);
        ReplaySingleDepart(s);
        CHECK(s.Clean());
        CHECK(!s.mon[0].present);
        CHECK_EQ(s.driverDeletes + s.iddcxReclaims, 1);
        CHECK_EQ(s.driverDeletes, r == Rules::Old ? 1 : 0);
    }
    // 4) 宿主正常停止：两种先后、两种规则都只删一次，删在 UNASSIGN 回调返回之前
    for (Rules r : { Rules::Old, Rules::New })
    {
        for (bool unassignFirst : { true, false })
        {
            SwapSim s(r);
            ReplayHostStop(s, unassignFirst);
            CHECK(s.Clean());
            CHECK_EQ(s.driverDeletes, 1);
            CHECK_EQ(s.iddcxReclaims, 0);
            CHECK_EQ(s.handOffs, 0);
        }
    }
    // 5) 派链后立即收回：线程在 UNASSIGN 里删链，再派的那条仍然起线程
    for (Rules r : { Rules::Old, Rules::New })
    {
        SwapSim s(r);
        ReplayAssignThenUnassign(s);
        CHECK(s.Clean());
        CHECK_EQ(s.driverDeletes, 1);
        CHECK(s.ThreadRunning(0));
    }
}

void TestSwapChainPolicy(void)
{
    TestClaimAndTables();
    TestBoardReplays();
}
