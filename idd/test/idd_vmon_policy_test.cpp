// idd_vmon_policy_test.cpp：idd/idd_vmon_policy.h 的 PC 单测。
// 编译运行：pwsh -NoProfile -File idd\test\run.ps1（与 idd_render_policy_test.cpp 编进同一个 exe，共用计数）。
// 覆盖：
//   - ParsePresence：0、1、2（非法）、超大值、读不出、类型不是 REG_DWORD；缺省为 1，
//     开发板三组真实配置各一遍。
//   - ParseCount：按开发板三种读法（打开键回 0xC000000F、读值回 0xC0000034、读到值）各一遍；
//     值 0、1、4、5、0xFFFFFFFF；类型 REG_SZ（1）。
//   - ReconcileSlots：要报 / 不报 × 台数 1～4 × 各槽有无的组合，含台数 4→1、1→4、重建且只有部分槽在场、
//     某槽到达失败后再对账；离开在前、台号从大到小，到达在后、台号从小到大。
//   - VmonState：Presence 0 初始化即到达且只报一次；Presence 1 按连接掩码到达 / 离开，序号不变不重算，
//     读失败保持上一次判断，先到达再离开再到达；另按原样喂开发板上的掩码（0x1、0x0、0x3）与序号。
//   - 设备离开 D0 再进入：OnD0Exit 清掉"已报"、序号与待到达，Presence 0 与 1 下都重新报一组。
//   - 到达去抖：掩码 0 只出现一次后变非 0 不到达，连续两次才到达，非 0 立即离开；
//     读失败夹在两次掩码 0 之间不取消待到达；待到达期间配置对账报上了，下一次确认不回到达。
//   - 0xE03 用的适配器账本：通道失败码 0xC000000D、0xC0000001、0xC0000225 各一遍要重新枚举；
//     同一个 LUID 不写日志，换了 LUID 与找不到各写一次，同一个"找不到"只写第一次；
//     初始化选到 GPU 时预置起点，首次轮询不重新枚举。
//   - 配置差异：开发板三组真实配置两两组合；Count 1↔4；Presence 0→1 清序号、1→0 整组到达；
//     读配置失败（0xC0000022 一类）保持当前配置，同一个返回码只写第一次。
//   - 注册表值的读取分类：开发板实测的 0xC000000F、0xC0000034、0xC0000039，缓冲不足一类，REG_SZ "10" 判类型不对
//     且不冻结配置。
//   - GPU 侧连接变化通知的状态机：首次即试、失败按 30 s 重试、同一失败只写第一次、LUID 变了重建、
//     拆对象后退回 2 s 定时器。
//   - 0xE03 的请求打包与回包解析：信封字段、232 字节版面、掩码 / 序号偏移、驱动拒绝与版面不符的原因。
//   - 定时器、对账与 0xE03 采样的交接：新宿主刚起的开发板时刻、采样卡住时对账正常、超过两个周期只写
//     一行、迟到读数下一周期用、Presence 1 → 0 → 1 作废旧读数；两次掩码 0 必须来自两个周期。
//   - 对账的退出闸：4 台改 1 台、1 台改 4 台、改模式重建 4 台，各自在第几步之前见到 D0 退出之后执行了哪几步、
//     done 与 skipped 各是多少；退出标志先真后假之后不再执行；没有退出时整份计划照走。
// idd_vmon_policy.h 故意排在 windows.h 之前 include：它不许依赖 Windows 头。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-CFG-POL、VDP-CFG-APPLY
#include "../idd_vmon_policy.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>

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

using rkidd::VmonAction;

// REG_DWORD = 4、REG_SZ = 1（winnt.h）；测试不 include windows.h，按数值写。
static constexpr uint32_t kRegDword = 4;
static constexpr uint32_t kRegSz = 1;

static void TestParsePresence(void)
{
    // 读到 0 / 1：照值用
    {
        const rkidd::PresenceConfig c = rkidd::ParsePresence(true, true, 0, kRegDword);
        CHECK_EQ(c.presence, rkidd::kPresenceAlways);
        CHECK(c.source == rkidd::PresenceSource::Value);
    }
    {
        const rkidd::PresenceConfig c = rkidd::ParsePresence(true, true, 1, kRegDword);
        CHECK_EQ(c.presence, rkidd::kPresenceNoPhysical);
        CHECK(c.source == rkidd::PresenceSource::Value);
    }
    // 非法值 2 与超大值：按缺省 1，带原值写原因
    {
        const rkidd::PresenceConfig c = rkidd::ParsePresence(true, true, 2, kRegDword);
        CHECK_EQ(c.presence, rkidd::kPresenceDefault);
        CHECK_EQ(c.presence, 1u);
        CHECK(c.source == rkidd::PresenceSource::BadValue);
        CHECK_EQ(c.raw, 2);
    }
    {
        const rkidd::PresenceConfig c = rkidd::ParsePresence(true, true, 0xFFFFFFFFu, kRegDword);
        CHECK_EQ(c.presence, rkidd::kPresenceDefault);
        CHECK(c.source == rkidd::PresenceSource::BadValue);
    }
    // 值不存在 / 读不出：缺省 1，不算非法
    {
        const rkidd::PresenceConfig c = rkidd::ParsePresence(false, false, 0, 0);
        CHECK_EQ(c.presence, rkidd::kPresenceDefault);
        CHECK(c.source == rkidd::PresenceSource::Missing);
    }
    // 类型不对（REG_SZ 的 "1" 会被读成 4 字节）：按缺省 1，写原因
    {
        const rkidd::PresenceConfig c = rkidd::ParsePresence(true, false, 0x31, kRegSz);
        CHECK_EQ(c.presence, rkidd::kPresenceDefault);
        CHECK(c.source == rkidd::PresenceSource::BadType);
        CHECK_EQ(c.type, kRegSz);
        CHECK_EQ(c.raw, 0x31);
    }

    // 开发板实测的三组真实配置，原样输入。A 与 C 的值不存在，缺省为 1。
    {
        // A：整个键不存在，打开键回 0xC000000F → 值读不出，按缺省 1
        const rkidd::PresenceConfig c = rkidd::ParsePresence(false, false, 0, 0);
        CHECK_EQ(c.presence, rkidd::kPresenceNoPhysical);
        CHECK(c.source == rkidd::PresenceSource::Missing);
    }
    {
        // B：Presence = 1（REG_DWORD）→ 照值用
        const rkidd::PresenceConfig c = rkidd::ParsePresence(true, true, 1, kRegDword);
        CHECK_EQ(c.presence, rkidd::kPresenceNoPhysical);
        CHECK(c.source == rkidd::PresenceSource::Value);
    }
    {
        // C：Presence 不存在，读值回 0xC0000034 → 按缺省 1
        const rkidd::PresenceConfig c = rkidd::ParsePresence(false, false, 0, 0);
        CHECK_EQ(c.presence, rkidd::kPresenceNoPhysical);
        CHECK(c.source == rkidd::PresenceSource::Missing);
    }
}

static void TestParseCount(void)
{
    // 开发板实测的三种读法：
    // 缺省安装没有这个键，打开键回 0xC000000F；键在、值不在，读值回 0xC0000034；读到值。
    // 前两种由 ClassifyRegRead 判为 Missing，驱动交给 ParseCount 时 readOk = false，来源记 missing，按缺省 1。
    {
        const rkidd::CountConfig c = rkidd::ParseCount(false, false, 0, 0);   // 0xC000000F / 0xC0000034
        CHECK_EQ(c.count, rkidd::kCountDefault);
        CHECK_EQ(c.count, 1u);
        CHECK(c.source == rkidd::PresenceSource::Missing);
    }
    // 读到 1 / 4：照值用
    {
        const rkidd::CountConfig c = rkidd::ParseCount(true, true, 1, kRegDword);
        CHECK_EQ(c.count, 1u);
        CHECK(c.source == rkidd::PresenceSource::Value);
        CHECK_EQ(c.raw, 1u);
    }
    {
        const rkidd::CountConfig c = rkidd::ParseCount(true, true, 4, kRegDword);
        CHECK_EQ(c.count, 4u);
        CHECK_EQ(c.count, rkidd::kCountMax);
        CHECK(c.source == rkidd::PresenceSource::Value);
    }
    // 0、5、0xFFFFFFFF：按 1，带原值写原因
    {
        const rkidd::CountConfig c = rkidd::ParseCount(true, true, 0, kRegDword);
        CHECK_EQ(c.count, rkidd::kCountDefault);
        CHECK(c.source == rkidd::PresenceSource::BadValue);
        CHECK_EQ(c.raw, 0u);
    }
    {
        const rkidd::CountConfig c = rkidd::ParseCount(true, true, 5, kRegDword);
        CHECK_EQ(c.count, rkidd::kCountDefault);
        CHECK(c.source == rkidd::PresenceSource::BadValue);
        CHECK_EQ(c.raw, 5u);
    }
    {
        const rkidd::CountConfig c = rkidd::ParseCount(true, true, 0xFFFFFFFFu, kRegDword);
        CHECK_EQ(c.count, rkidd::kCountDefault);
        CHECK(c.source == rkidd::PresenceSource::BadValue);
    }
    // 类型是 REG_SZ（1）的 "4" 会被读成 0x34：按 1，写原因
    {
        const rkidd::CountConfig c = rkidd::ParseCount(true, false, 0x34, kRegSz);
        CHECK_EQ(c.count, rkidd::kCountDefault);
        CHECK(c.source == rkidd::PresenceSource::BadType);
        CHECK_EQ(c.type, kRegSz);
        CHECK_EQ(c.raw, 0x34u);
    }
}

// 对账结果逐条核对：第 i 步是哪一槽、什么动作。
static void ExpectStep(const rkidd::SlotPlan& p, uint32_t i, uint32_t slot, rkidd::SlotAction action)
{
    CHECK(i < p.steps);
    if (i >= p.steps) { return; }
    CHECK_EQ(p.items[i].slot, slot);
    CHECK(p.items[i].action == action);
}

static void SetHave(rkidd::SlotState& s, bool s0, bool s1, bool s2, bool s3)
{
    s.have[0] = s0;
    s.have[1] = s1;
    s.have[2] = s2;
    s.have[3] = s3;
}

static void TestReconcileSlots(void)
{
    // 不报、各槽都空：什么都不做
    {
        rkidd::SlotState s;
        s.want = false;
        s.count = 1;
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 0u);
    }
    // 要报 1 台、都空：只到达第 0 槽（缺省配置）
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 1;
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 1u);
        ExpectStep(p, 0, 0, rkidd::SlotAction::Arrive);
    }
    // 要报 4 台、都空：到达按台号从小到大
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 4;
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 4u);
        ExpectStep(p, 0, 0, rkidd::SlotAction::Arrive);
        ExpectStep(p, 1, 1, rkidd::SlotAction::Arrive);
        ExpectStep(p, 2, 2, rkidd::SlotAction::Arrive);
        ExpectStep(p, 3, 3, rkidd::SlotAction::Arrive);
    }
    // 台数 4→1、4 台都在场：只离开多出来的，台号从大到小
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 1;
        SetHave(s, true, true, true, true);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 3u);
        ExpectStep(p, 0, 3, rkidd::SlotAction::Depart);
        ExpectStep(p, 1, 2, rkidd::SlotAction::Depart);
        ExpectStep(p, 2, 1, rkidd::SlotAction::Depart);
    }
    // 台数 1→4、只有第 0 槽在场：补齐 1～3，已有的不动
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 4;
        SetHave(s, true, false, false, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 3u);
        ExpectStep(p, 0, 1, rkidd::SlotAction::Arrive);
        ExpectStep(p, 1, 2, rkidd::SlotAction::Arrive);
        ExpectStep(p, 2, 3, rkidd::SlotAction::Arrive);
    }
    // 不报、4 台都在场（Presence 1 接上 HDMI）：整组离开，台号从大到小
    {
        rkidd::SlotState s;
        s.want = false;
        s.count = 4;
        SetHave(s, true, true, true, true);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 4u);
        ExpectStep(p, 0, 3, rkidd::SlotAction::Depart);
        ExpectStep(p, 1, 2, rkidd::SlotAction::Depart);
        ExpectStep(p, 2, 1, rkidd::SlotAction::Depart);
        ExpectStep(p, 3, 0, rkidd::SlotAction::Depart);
    }
    // 重建（Mode 变了）且只有部分槽在场：在场的先全走，再按台数全来（先离开后到达）
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 2;
        s.rebuild = true;
        SetHave(s, true, false, true, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 4u);
        ExpectStep(p, 0, 2, rkidd::SlotAction::Depart);
        ExpectStep(p, 1, 0, rkidd::SlotAction::Depart);
        ExpectStep(p, 2, 0, rkidd::SlotAction::Arrive);
        ExpectStep(p, 3, 1, rkidd::SlotAction::Arrive);
    }
    // 某槽到达失败后再对账：失败的槽空着，下一次对账只补它
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 2;
        SetHave(s, true, false, false, false);   // 第 1 槽上次到达失败，保持空
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 1u);
        ExpectStep(p, 0, 1, rkidd::SlotAction::Arrive);
    }
    // 台数写坏（大于 4 / 0）时按槽位数收口：不动手改调用方，但不会越界
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 9;
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, rkidd::kSlotCount);
        ExpectStep(p, rkidd::kSlotCount - 1, rkidd::kSlotCount - 1, rkidd::SlotAction::Arrive);
    }
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 0;
        SetHave(s, true, false, false, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 1u);
        ExpectStep(p, 0, 0, rkidd::SlotAction::Depart);
    }
    // 槽位数与 Count 上限一致，一次对账的步数不超过 4 走 + 4 来
    CHECK_EQ(rkidd::kSlotCount, rkidd::kCountMax);
    CHECK_EQ(rkidd::kMaxSlotSteps, 8u);
    // 不报、只在场一部分：在的都走，台数取什么值都一样
    {
        rkidd::SlotState s;
        s.want = false;
        s.count = 2;
        SetHave(s, true, false, true, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 2u);
        ExpectStep(p, 0, 2, rkidd::SlotAction::Depart);
        ExpectStep(p, 1, 0, rkidd::SlotAction::Depart);
    }
    // 要报 3 台、只有第 1 槽在场：补 0、2
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 3;
        SetHave(s, false, true, false, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 2u);
        ExpectStep(p, 0, 0, rkidd::SlotAction::Arrive);
        ExpectStep(p, 1, 2, rkidd::SlotAction::Arrive);
    }
    // 台数 3→2、3 台都在场：只走第 2 槽
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 2;
        SetHave(s, true, true, true, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 1u);
        ExpectStep(p, 0, 2, rkidd::SlotAction::Depart);
    }
    // 台数不变、都在场：什么都不做（第一次巡检与第二次巡检之间不动）
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 3;
        SetHave(s, true, true, true, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 0u);
    }
}

static void TestPresenceAlways(void)
{
    rkidd::VmonState s;
    s.presence = rkidd::kPresenceAlways;
    CHECK(s.OnAdapterReady() == VmonAction::Arrive);     // 设备启用就报一台
    CHECK(s.reported);
    CHECK_EQ(s.count, rkidd::kCountDefault);             // 没读 Count 时按 1 台
    CHECK(s.OnAdapterReady() == VmonAction::None);       // 只报一次
    // Presence 0 不轮询：定时器不该起来，改了状态也不影响
    bool evaluated = true;
    CHECK(s.OnPoll(true, 0x1, 7, &evaluated) == VmonAction::None);
    CHECK(!evaluated);
    CHECK(s.reported);
}

static void TestPresenceNoPhysical(void)
{
    rkidd::VmonState s;
    s.presence = rkidd::kPresenceNoPhysical;
    CHECK(s.OnAdapterReady() == VmonAction::None);       // 等第一次轮询
    CHECK(!s.reported);

    // 开发板实测的读数（见 docs/display/monitors/hotplug/testing.md 的验证记录）：
    // 两个口都接是掩码 0x3/序号 1；HpdForceMask=2 后报 0x1/序号 2（= 开发板上 HDMI 0 口只接 Linkr 的情形）。
    // 有物理显示器：不报虚拟显示器。
    bool evaluated = false;
    CHECK(s.OnPoll(true, 0x1, 2, &evaluated) == VmonAction::None);
    CHECK(evaluated);
    CHECK(!s.reported);
    // 序号不变：不重算（即使掩码字段被读成别的值）
    CHECK(s.OnPoll(true, 0x1, 2, &evaluated) == VmonAction::None);
    CHECK(!evaluated);

    // 两个口都拔掉（开发板 HpdForceMask=3 时报掩码 0x0、序号 3，出处同上）：第一次只记待到达
    CHECK(s.OnPoll(true, 0x0, 3, &evaluated) == VmonAction::Pending);
    CHECK(evaluated);
    CHECK(!s.reported);
    CHECK(s.pendingArrive);
    // 下一次检测仍是 0（序号不变）：到达
    CHECK(s.OnPoll(true, 0x0, 3, &evaluated) == VmonAction::Arrive);
    CHECK(evaluated);
    CHECK(s.reported);
    CHECK(!s.pendingArrive);
    CHECK_EQ(s.lastMask, 0);
    // 掩码没变、序号不变：不重复到达
    CHECK(s.OnPoll(true, 0x0, 3, &evaluated) == VmonAction::None);
    CHECK(!evaluated);

    // 两个口都接上（掩码 0x3）：离开，不去抖
    CHECK(s.OnPoll(true, 0x3, 4) == VmonAction::Depart);
    CHECK(!s.reported);
    // 只接第二个口（掩码 0x2）：仍在
    CHECK(s.OnPoll(true, 0x2, 5) == VmonAction::None);
    // 只接第一个口（掩码 0x1）：仍在
    CHECK(s.OnPoll(true, 0x1, 6) == VmonAction::None);

    // 先到达、再离开、再到达（每次到达都要两次掩码 0）
    CHECK(s.OnPoll(true, 0x0, 7) == VmonAction::Pending);
    CHECK(s.OnPoll(true, 0x0, 7) == VmonAction::Arrive);
    CHECK(s.reported);
    CHECK(s.OnPoll(true, 0x1, 8) == VmonAction::Depart);
    CHECK(!s.reported);
    CHECK(s.OnPoll(true, 0x0, 9) == VmonAction::Pending);
    CHECK(s.OnPoll(true, 0x0, 9) == VmonAction::Arrive);
    CHECK(s.reported);
}

// 设备离开 D0 再进入：驱动清空各槽后调 OnD0Exit，下一次适配器初始化与轮询按新适配器重新报一组。
// 序列按 IddSampleDriver 的做法（每次 D0Entry 重新 InitAdapter），掩码与序号取自 TestPresenceNoPhysical 的开发板读数。
static void TestD0ExitReentry(void)
{
    // Presence 0：报过 → D0 退出 → 再次 OnAdapterReady 重新报告
    {
        rkidd::VmonState s;
        s.presence = rkidd::kPresenceAlways;
        s.count = 4;
        CHECK(s.OnAdapterReady() == VmonAction::Arrive);
        CHECK(s.reported);
        CHECK(s.OnAdapterReady() == VmonAction::None);   // 不经 D0 退出时只报一次
        s.OnD0Exit();
        CHECK(!s.reported);
        CHECK_EQ(s.presence, rkidd::kPresenceAlways);    // 配置保留
        CHECK_EQ(s.count, 4u);
        CHECK(s.OnAdapterReady() == VmonAction::Arrive);
        CHECK(s.reported);
        // 槽位在驱动里已清空：重新对账时 4 槽全部到达
        rkidd::SlotState st;
        st.want = s.reported;
        st.count = s.count;
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(st);
        CHECK_EQ(p.steps, 4u);
        for (uint32_t i = 0; i < p.steps; i++) { ExpectStep(p, i, i, rkidd::SlotAction::Arrive); }
    }
    // Presence 1：两个口都没接（开发板读数掩码 0x0、序号 3），报过 → D0 退出 → 新适配器上两次掩码 0 再到达。
    // 序号在 D0 退出前后相同（GPU 驱动没有重启），不清序号的话第二次轮询会被当成"连接状态没变"而不再报。
    {
        rkidd::VmonState s;
        s.presence = rkidd::kPresenceNoPhysical;
        CHECK(s.OnAdapterReady() == VmonAction::None);
        CHECK(s.OnPoll(true, 0x0, 3) == VmonAction::Pending);
        CHECK(s.OnPoll(true, 0x0, 3) == VmonAction::Arrive);
        CHECK(s.reported);
        s.OnReadFailed(0xC0000001u);
        s.OnD0Exit();
        CHECK(!s.reported);
        CHECK(!s.haveSeq);
        CHECK(!s.pendingArrive);
        CHECK_EQ(s.failCount, 0u);
        CHECK(s.OnAdapterReady() == VmonAction::None);   // Presence 1 等轮询
        bool evaluated = false;
        CHECK(s.OnPoll(true, 0x0, 3, &evaluated) == VmonAction::Pending);
        CHECK(evaluated);
        CHECK(s.OnPoll(true, 0x0, 3) == VmonAction::Arrive);
        CHECK(s.reported);
    }
    // D0 退出时正好在等到达确认：待到达作废，新适配器上重新连读两次
    {
        rkidd::VmonState s;
        s.presence = rkidd::kPresenceNoPhysical;
        CHECK(s.OnPoll(true, 0x0, 9) == VmonAction::Pending);
        s.OnD0Exit();
        CHECK(!s.pendingArrive);
        CHECK(s.OnPoll(true, 0x0, 9) == VmonAction::Pending);
        CHECK(s.OnPoll(true, 0x0, 9) == VmonAction::Arrive);
    }
}

static void TestReadFailure(void)
{
    rkidd::VmonState s;
    s.presence = rkidd::kPresenceNoPhysical;
    // 先让虚拟显示器报着（两次掩码 0）
    CHECK(s.OnPoll(true, 0x0, 1) == VmonAction::Pending);
    CHECK(s.OnPoll(true, 0x0, 1) == VmonAction::Arrive);
    CHECK(s.reported);

    // 读失败：保持上一次判断，不离开；序号不推进
    bool evaluated = true;
    CHECK(s.OnPoll(false, 0, 0, &evaluated) == VmonAction::None);
    CHECK(!evaluated);
    CHECK(s.reported);
    CHECK_EQ(s.lastSeq, 1);

    // 恢复后序号没变：不重算，不重复到达
    CHECK(s.OnPoll(true, 0x0, 1, &evaluated) == VmonAction::None);
    CHECK(!evaluated);
    CHECK(s.reported);

    // 失败去重：同一结果只写第一次，换结果再写一次
    rkidd::VmonState f;
    CHECK(f.OnReadFailed(0xC0000022u));                  // 第一次：写
    CHECK(!f.OnReadFailed(0xC0000022u));                 // 同一结果：只计数
    CHECK(!f.OnReadFailed(0xC0000022u));
    CHECK_EQ(f.failCount, 3);
    CHECK(f.OnReadFailed(0xC000009Au));                  // 换结果：写
    CHECK_EQ(f.failCount, 4);
    CHECK_EQ(f.OnReadOk(), 4);                           // 恢复：报此前连续失败次数
    CHECK_EQ(f.failCount, 0);
    CHECK_EQ(f.failStatus, 0);
    CHECK(f.OnReadFailed(0xC0000022u));                  // 恢复后再失败：重新写
    CHECK_EQ(f.OnReadOk(), 1);
    CHECK_EQ(f.OnReadOk(), 0);                           // 一直正常
}

// ---- 配置差异 --------------------------------------------------------------------------
// 开发板实测的三组真实配置，原样输入。Presence 缺省 1，A 与 C 取缺省值：
//   A 整个键不存在            → Presence 1、Count 1、Mode 1920x1080@60（都按缺省）
//   B Presence = 1、Mode 不存在 → Presence 1、Count 1、Mode 1920x1080@60
//   C Presence 不存在、Mode = 1280x720@60 → Presence 1、Count 1、Mode 1280x720@60
static rkidd::VmonConfig CfgA(void)
{
    rkidd::VmonConfig c;
    c.presence = 1;
    c.count = 1;
    c.width = 1920;
    c.height = 1080;
    c.refresh = 60;
    return c;
}

static rkidd::VmonConfig CfgB(void)
{
    rkidd::VmonConfig c = CfgA();
    c.presence = 1;
    return c;
}

static rkidd::VmonConfig CfgC(void)
{
    rkidd::VmonConfig c = CfgA();
    c.width = 1280;
    c.height = 720;
    return c;
}

// 用户把 Presence 设成 0（要常驻一台扩展屏）：与三组真实配置一起用，0 与 1 两种取值都覆盖。
static rkidd::VmonConfig CfgAlways(const rkidd::VmonConfig& base)
{
    rkidd::VmonConfig c = base;
    c.presence = 0;
    return c;
}

static void TestDiffConfig(void)
{
    const rkidd::VmonConfig a = CfgA(), b = CfgB(), c = CfgC();
    const rkidd::VmonConfig a0 = CfgAlways(a), c0 = CfgAlways(c);

    // 两份一样：没有差异，不动手
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(a, a, true);
        CHECK(!d.changed);
        CHECK(!d.presence && !d.count && !d.mode && !d.resetSeq && !d.rebuild);
    }
    // A（缺省 1）→ 用户设 0（Presence 1 → 0）：整组到达——接着 HDMI、现在没报也要报
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(a, a0, true);
        CHECK(d.changed);
        CHECK(d.presence);
        CHECK(!d.count);
        CHECK(!d.mode);
        CHECK(!d.resetSeq);
        CHECK(!d.rebuild);
        CHECK(d.want);
    }
    // 用户设 0 → A（Presence 0 → 1）：清序号；接着 HDMI 时保持现状，不突然出现
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(a0, a, false);
        CHECK(d.changed);
        CHECK(d.presence);
        CHECK(!d.count);
        CHECK(!d.mode);
        CHECK(d.resetSeq);
        CHECK(!d.rebuild);
        CHECK(!d.want);
        // 已经报着时同样清序号，整组留在场上
        const rkidd::ConfigChange d2 = rkidd::DiffConfig(a0, a, true);
        CHECK(d2.resetSeq);
        CHECK(d2.want);
    }
    // A → C（Mode 1920x1080@60 → 1280x720@60）：在场的槽全部离开后按新模式重建
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(a, c, true);
        CHECK(d.changed);
        CHECK(!d.presence);
        CHECK(!d.count);
        CHECK(d.mode);
        CHECK(!d.resetSeq);
        CHECK(d.rebuild);
        CHECK(d.want);
    }
    // C → A（改回缺省模式）：同样重建
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(c, a, true);
        CHECK(d.changed);
        CHECK(d.mode);
        CHECK(d.rebuild);
    }
    // C 设 0 → B（Presence 0 → 1 且 Mode 变）：清序号 + 重建；没报时因 Mode 变了也不突然出现
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(c0, b, true);
        CHECK(d.changed);
        CHECK(d.presence);
        CHECK(d.mode);
        CHECK(d.resetSeq);
        CHECK(d.rebuild);
        CHECK(d.want);
        const rkidd::ConfigChange d2 = rkidd::DiffConfig(c0, b, false);
        CHECK(d2.changed);
        CHECK(!d2.want);
    }
    // B → C 设 0（Presence 1 → 0 且 Mode 变）：整组到达
    {
        const rkidd::ConfigChange d = rkidd::DiffConfig(b, c0, false);
        CHECK(d.changed);
        CHECK(d.presence);
        CHECK(d.mode);
        CHECK(!d.resetSeq);
        CHECK(d.want);
    }
    // Count 1 → 4、4 → 1（Presence 0）：只有 Count 一项，不重建
    {
        rkidd::VmonConfig four = a0;
        four.count = 4;
        const rkidd::ConfigChange up = rkidd::DiffConfig(a0, four, true);
        CHECK(up.changed);
        CHECK(!up.presence);
        CHECK(up.count);
        CHECK(!up.mode);
        CHECK(!up.rebuild);
        CHECK(up.want);
        const rkidd::ConfigChange down = rkidd::DiffConfig(four, a0, true);
        CHECK(down.changed);
        CHECK(down.count);
        CHECK(!down.rebuild);
        CHECK(down.want);
    }
    // Count 变大与变小都对到槽位对账：新增的槽到达、多出的槽离开
    {
        rkidd::VmonConfig four = a0;
        four.count = 4;
        rkidd::SlotState st;
        st.want = rkidd::DiffConfig(a0, four, true).want;
        st.count = four.count;
        st.rebuild = rkidd::DiffConfig(a0, four, true).rebuild;
        SetHave(st, true, false, false, false);
        const rkidd::SlotPlan up = rkidd::ReconcileSlots(st);
        CHECK_EQ(up.steps, 3u);
        ExpectStep(up, 0, 1, rkidd::SlotAction::Arrive);

        rkidd::SlotState st2;
        st2.want = rkidd::DiffConfig(four, a0, true).want;
        st2.count = a0.count;
        st2.rebuild = rkidd::DiffConfig(four, a0, true).rebuild;
        SetHave(st2, true, true, true, true);
        const rkidd::SlotPlan down = rkidd::ReconcileSlots(st2);
        CHECK_EQ(down.steps, 3u);
        ExpectStep(down, 0, 3, rkidd::SlotAction::Depart);
        ExpectStep(down, 2, 1, rkidd::SlotAction::Depart);
    }
}

// 读配置失败（拒绝访问一类）保持当前配置：不产生差异、不加代数；同一个返回码只写第一次。
static void TestConfigReadFailure(void)
{
    const rkidd::VmonConfig cur = CfgAlways(CfgA());
    const rkidd::VmonConfig fallback = CfgA();   // 若把读失败当缺省，Presence 会从 0 改回 1
    rkidd::ReadFailWatch watch;

    rkidd::ConfigTickPlan p = rkidd::PlanConfigTick(cur, false, 0xC0000022u, fallback, true, watch);
    CHECK(p.logFailure);
    CHECK(!p.changed);
    CHECK_EQ(watch.count, 1u);
    CHECK_EQ(watch.status, 0xC0000022u);

    p = rkidd::PlanConfigTick(cur, false, 0xC0000022u, fallback, true, watch);
    CHECK(!p.logFailure);                        // 同一个返回码：只计数
    CHECK(!p.changed);
    CHECK_EQ(watch.count, 2u);

    p = rkidd::PlanConfigTick(cur, false, 0xC0000001u, fallback, true, watch);
    CHECK(p.logFailure);                         // 换一个返回码：再写一次
    CHECK(!p.changed);

    p = rkidd::PlanConfigTick(cur, true, 0, cur, true, watch);
    CHECK(!p.logFailure);
    CHECK(!p.changed);                           // 读成功、值没变：什么都不做
    CHECK_EQ(watch.count, 0u);

    p = rkidd::PlanConfigTick(cur, true, 0, fallback, true, watch);
    CHECK(p.changed);
    CHECK(p.change.presence);
    CHECK(p.change.want);
}

// 注册表值的读取分类（ClassifyRegRead）。返回码：0xC000000F（打开不存在的键）与 0xC0000034（值不存在）是开发板实测值；
// 0xC0000039（路径无效）是开发板上把 UMDF 键名写成内核路径时的实测值；缓冲不足一类按 ntstatus.h 的两个码各一遍，
// 另加"未知返回码但 ValueLengthQueried 大于缓冲"。驱动读注册表用 kRegQueryBufferBytes 字节的缓冲。
static void TestRegReadClass(void)
{
    using rkidd::RegValueClass;
    const uint32_t buf = rkidd::kRegQueryBufferBytes;
    // 正常的 REG_DWORD：4 字节
    CHECK(rkidd::ClassifyRegRead(true, 0, kRegDword, 4, buf, kRegDword, 4) == RegValueClass::Value);
    // 键不存在（开发板实测 0xC000000F）、值不存在（开发板实测 0xC0000034）、路径不存在：缺省，不算失败
    CHECK(rkidd::ClassifyRegRead(false, 0xC000000Fu, 0, 0, buf, kRegDword, 4) == RegValueClass::Missing);
    CHECK(rkidd::ClassifyRegRead(false, 0xC0000034u, 0, 0, buf, kRegDword, 4) == RegValueClass::Missing);
    CHECK(rkidd::ClassifyRegRead(false, 0xC000003Au, 0, 0, buf, kRegDword, 4) == RegValueClass::Missing);
    // REG_SZ "10"：3 个宽字符含结尾 NUL，6 字节，256 字节缓冲读得下 → 读成功、类型不对
    CHECK(rkidd::ClassifyRegRead(true, 0, kRegSz, 6, buf, kRegDword, 4) == RegValueClass::BadType);
    // REG_SZ "1"：4 字节，长度与 DWORD 相同，仍按类型判
    CHECK(rkidd::ClassifyRegRead(true, 0, kRegSz, 4, buf, kRegDword, 4) == RegValueClass::BadType);
    // REG_BINARY（3）8 字节、REG_QWORD（11）8 字节
    CHECK(rkidd::ClassifyRegRead(true, 0, 3, 8, buf, kRegDword, 4) == RegValueClass::BadType);
    CHECK(rkidd::ClassifyRegRead(true, 0, 11, 8, buf, kRegDword, 4) == RegValueClass::BadType);
    // 值比缓冲长：STATUS_BUFFER_OVERFLOW、STATUS_BUFFER_TOO_SMALL，或未知返回码但回报的长度大于缓冲
    CHECK(rkidd::ClassifyRegRead(false, 0x80000005u, kRegSz, 600, buf, kRegDword, 4) == RegValueClass::BadType);
    CHECK(rkidd::ClassifyRegRead(false, 0xC0000023u, 0, 0, buf, kRegDword, 4) == RegValueClass::BadType);
    CHECK(rkidd::ClassifyRegRead(false, 0xC0000001u, kRegSz, buf + 2, buf, kRegDword, 4) == RegValueClass::BadType);
    // 真正的读失败：拒绝访问 0xC0000022、路径无效 0xC0000039（开发板实测）、一般失败 0xC0000001
    CHECK(rkidd::ClassifyRegRead(false, 0xC0000022u, 0, 0, buf, kRegDword, 4) == RegValueClass::Failed);
    CHECK(rkidd::ClassifyRegRead(false, 0xC0000039u, 0, 0, buf, kRegDword, 4) == RegValueClass::Failed);
    CHECK(rkidd::ClassifyRegRead(false, 0xC0000001u, 0, 0, buf, kRegDword, 4) == RegValueClass::Failed);
    // Mode 是 REG_SZ、长度不限：开发板配置 "1920x1080@60" 为 13 个宽字符 26 字节；写成 REG_DWORD 判类型不对
    CHECK(rkidd::ClassifyRegRead(true, 0, kRegSz, 26, buf, kRegSz, 0) == RegValueClass::Value);
    CHECK(rkidd::ClassifyRegRead(true, 0, kRegDword, 4, buf, kRegSz, 0) == RegValueClass::BadType);
    CHECK(rkidd::ClassifyRegRead(false, 0x80000005u, kRegSz, 400, buf, kRegSz, 0) == RegValueClass::BadType);
    // 来源名
    CHECK(std::strcmp(rkidd::RegValueClassName(RegValueClass::BadType), "bad-type") == 0);
    CHECK(std::strcmp(rkidd::RegValueClassName(RegValueClass::Failed), "read-error") == 0);
    CHECK(std::strcmp(rkidd::RegValueClassName(RegValueClass::Missing), "missing") == 0);

    // REG_SZ "10" 写进 Presence：驱动按 BadType 交给 ParsePresence（readOk = 值存在，dword = 类型对），
    // 结果是 source=bad-type、按缺省 1；不是读失败，定时器仍然应用同一周期里改的 Count。
    const RegValueClass presenceClass = rkidd::ClassifyRegRead(true, 0, kRegSz, 6, buf, kRegDword, 4);
    const bool present = presenceClass == RegValueClass::Value || presenceClass == RegValueClass::BadType;
    const rkidd::PresenceConfig pc = rkidd::ParsePresence(present, presenceClass == RegValueClass::Value, 0x00310031u, kRegSz);
    CHECK(pc.source == rkidd::PresenceSource::BadType);
    CHECK_EQ(pc.presence, rkidd::kPresenceDefault);
    const bool failed = presenceClass == RegValueClass::Failed;
    CHECK(!failed);
    rkidd::ReadFailWatch watch;
    rkidd::VmonConfig next = CfgA();
    next.count = 4;
    const rkidd::ConfigTickPlan p = rkidd::PlanConfigTick(CfgA(), !failed, 0, next, true, watch);
    CHECK(!p.logFailure);
    CHECK(p.changed);
    CHECK(p.change.count);

    // [推断] 类型不对的原因行：初始化时写；运行中 Presence 由 REG_DWORD 1（4 字节）改为 REG_SZ "10"（6 字节）时
    // 生效值仍是 1，但要写一次原因；下一周期读到同样的结果不再写；换成 REG_SZ "100"（8 字节）又写一次；改回 REG_DWORD 不写。
    CHECK(rkidd::BadTypeIsNew(RegValueClass::BadType, kRegSz, 6, false, RegValueClass::Missing, 0, 0));
    CHECK(!rkidd::BadTypeIsNew(RegValueClass::Value, kRegDword, 4, false, RegValueClass::Missing, 0, 0));
    CHECK(rkidd::BadTypeIsNew(RegValueClass::BadType, kRegSz, 6, true, RegValueClass::Value, kRegDword, 4));
    CHECK(!rkidd::BadTypeIsNew(RegValueClass::BadType, kRegSz, 6, true, RegValueClass::BadType, kRegSz, 6));
    CHECK(rkidd::BadTypeIsNew(RegValueClass::BadType, kRegSz, 8, true, RegValueClass::BadType, kRegSz, 6));
    CHECK(!rkidd::BadTypeIsNew(RegValueClass::Value, kRegDword, 4, true, RegValueClass::BadType, kRegSz, 8));
    CHECK(!rkidd::BadTypeIsNew(RegValueClass::Failed, 0, 0, true, RegValueClass::Value, kRegDword, 4));   // 读失败另有原因行
}

// Presence 0 → 1 清掉序号：同样的序号也要按掩码重判一次；再 1 → 0 整组到达。
static void TestPresenceSwitchSeq(void)
{
    const rkidd::VmonConfig a = CfgAlways(CfgA()), b = CfgA();
    rkidd::VmonState s;
    s.presence = rkidd::kPresenceAlways;
    s.reported = true;        // Presence 0 时报着
    s.haveSeq = true;         // 之前在 Presence 1 下读到过序号 5
    s.lastSeq = 5;

    // 0 → 1：差异要求清序号；驱动照做
    const rkidd::ConfigChange d = rkidd::DiffConfig(a, b, s.reported);
    CHECK(d.resetSeq);
    s.presence = b.presence;
    s.haveSeq = false;
    s.lastSeq = 0;

    // 序号仍是 5（掩码 0x1，接着 HDMI）：清了序号才判成离开；没清会当成"没变"留在场上
    bool evaluated = false;
    CHECK(s.OnPoll(true, 0x1, 5, &evaluated) == VmonAction::Depart);
    CHECK(evaluated);
    CHECK(!s.reported);

    // 1 → 0：整组到达，序号不再参与判断
    const rkidd::ConfigChange back = rkidd::DiffConfig(b, a, s.reported);
    CHECK(back.changed);
    CHECK(back.presence);
    CHECK(back.want);
    CHECK(!back.resetSeq);
    s.presence = a.presence;
    s.reported = back.want;
    CHECK(s.reported);

    // 再 0 → 1 且掩码是 0（两个口都没接）：整组留在场上，不清屏
    rkidd::VmonState s2;
    s2.presence = rkidd::kPresenceAlways;
    s2.reported = true;
    const rkidd::ConfigChange d2 = rkidd::DiffConfig(a, b, s2.reported);
    CHECK(d2.resetSeq);
    s2.presence = b.presence;
    s2.haveSeq = false;
    CHECK(s2.OnPoll(true, 0x0, 7, &evaluated) == VmonAction::None);
    CHECK(evaluated);
    CHECK(s2.reported);
}

static void TestEscapeLayout(void)
{
    // 版面常量与 driver/rk3588gpu_wddm.h 一致
    CHECK_EQ(rkidd::kEscDispState, 0xE03);
    CHECK_EQ(rkidd::kEscMagic, 0x32474B52u);
    CHECK_EQ(rkidd::kEscArgsOffset, 32);
    CHECK_EQ(rkidd::kDispStateSize, 200);
    CHECK_EQ(rkidd::kEscBufferSize, 232);
    CHECK_EQ(offsetof(rkidd::DispStatePrefix, connectedMask), 16);   // rkgpu_disp_state 的偏移 16
    CHECK_EQ(offsetof(rkidd::DispStatePrefix, connectedSeq), 20);    // 偏移 20

    uint8_t buffer[rkidd::kEscBufferSize];
    std::memset(buffer, 0xEE, sizeof(buffer));           // 先写入非零值，确认打包会清零
    rkidd::BuildDispStateRequest(buffer, sizeof(buffer));
    rkidd::EscHeader h;
    std::memcpy(&h, buffer, sizeof(h));
    CHECK_EQ(h.magic, rkidd::kEscMagic);
    CHECK_EQ(h.abi, rkidd::kEscAbi);
    CHECK_EQ(h.totalSize, sizeof(buffer));
    CHECK_EQ(h.argsSize, 0);                             // 0xE03 无入参
    CHECK_EQ(h.status, 0);
    CHECK_EQ(h.code, rkidd::kEscDispState);
    CHECK_EQ(h.userTag, 0);
    // 出参区已清零
    bool zero = true;
    for (uint32_t i = rkidd::kEscArgsOffset; i < sizeof(buffer); i++) { if (buffer[i] != 0) { zero = false; break; } }
    CHECK(zero);
}

// 按 rkgpu_disp_state 的版面填一个回包
static void FillReply(uint8_t* buffer, uint32_t mask, uint32_t seq, int32_t inner = 0)
{
    rkidd::BuildDispStateRequest(buffer, rkidd::kEscBufferSize);
    rkidd::EscHeader h;
    std::memcpy(&h, buffer, sizeof(h));
    h.status = inner;
    h.argsSize = (inner == 0) ? rkidd::kDispStateSize : 0;
    std::memcpy(buffer, &h, sizeof(h));
    rkidd::DispStatePrefix p = {};
    p.size = rkidd::kDispStateSize;
    p.version = rkidd::kDispStateVersion;
    p.gpuDisplay = 1;
    p.portMask = 3;
    p.connectedMask = mask;
    p.connectedSeq = seq;
    std::memcpy(buffer + rkidd::kEscArgsOffset, &p, sizeof(p));
}

static void TestEscapeReply(void)
{
    uint8_t buffer[rkidd::kEscBufferSize];

    // 开发板的读数（出处同 TestPresenceNoPhysical 开头）：port0 接着 → 掩码 0x1、序号 2
    FillReply(buffer, 0x1, 2);
    rkidd::DispStateReply r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(r.ok);
    CHECK_EQ(r.mask, 0x1);
    CHECK_EQ(r.seq, 2);
    CHECK_EQ(r.inner, 0);
    CHECK_EQ(rkidd::kDispStateVersion, 2u);

    // 旧驱动回第 1 版（前缀字段与第 2 版相同，只有 Reserved[8] 装 Present 计数）：照样认，读出的掩码与序号不变
    {
        rkidd::DispStatePrefix p = {};
        std::memcpy(&p, buffer + rkidd::kEscArgsOffset, sizeof(p));
        p.version = rkidd::kDispStateVersion1;
        std::memcpy(buffer + rkidd::kEscArgsOffset, &p, sizeof(p));
        buffer[rkidd::kEscArgsOffset + 168] = 0xE1;       // 第 1 版 Reserved[0]：Present 调用总数 225（低字节）
    }
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(r.ok);
    CHECK_EQ(r.mask, 0x1);
    CHECK_EQ(r.seq, 2);

    // 两个口都拔掉：掩码 0、序号 3
    FillReply(buffer, 0x0, 3);
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(r.ok);
    CHECK_EQ(r.mask, 0);
    CHECK_EQ(r.seq, 3);

    // 驱动拒绝：信封 status 带原因，原样交给调用方
    FillReply(buffer, 0, 0, (int32_t)0xC0000022u);
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(!r.ok);
    CHECK_EQ((uint32_t)r.inner, 0xC0000022u);
    CHECK_EQ(r.why[0], '\0');

    // 版面不符的三种：magic、出参大小、Size / Version
    FillReply(buffer, 0, 0);
    buffer[0] = 0;
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(!r.ok);
    CHECK(r.why[0] != '\0');

    FillReply(buffer, 0, 0);
    {
        rkidd::EscHeader h;
        std::memcpy(&h, buffer, sizeof(h));
        h.argsSize = 16;
        std::memcpy(buffer, &h, sizeof(h));
    }
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(!r.ok);
    CHECK(r.why[0] != '\0');

    FillReply(buffer, 0, 0);
    {
        rkidd::DispStatePrefix p = {};
        p.size = rkidd::kDispStateSize;
        p.version = 3;                                   // 未来的版本：不认
        std::memcpy(buffer + rkidd::kEscArgsOffset, &p, sizeof(p));
    }
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(!r.ok);
    CHECK(r.why[0] != '\0');

    FillReply(buffer, 0, 0);
    {
        rkidd::DispStatePrefix p = {};
        p.size = rkidd::kDispStateSize;
        p.version = 0;                                   // 版本 0（未定）：不认
        std::memcpy(buffer + rkidd::kEscArgsOffset, &p, sizeof(p));
    }
    r = rkidd::ParseDispStateReply(buffer, sizeof(buffer));
    CHECK(!r.ok);
    CHECK(r.why[0] != '\0');

    // 缓冲太小
    r = rkidd::ParseDispStateReply(buffer, 32);
    CHECK(!r.ok);
    CHECK(r.why[0] != '\0');
}

// ---- 到达去抖 --------------------------------------------------------------------------
// 序号与掩码按开发板实测原样输入（见 docs/display/monitors/hotplug/testing.md）：两口都接报 mask 0x3 / seq 1，
// 改 HpdForceMask 为 2 报 0x1 / seq 2，为 3 报 0x0 / seq 3，删掉开关报 0x3 / seq 4；序号只在掩码变化时加 1，
// 所以连着两次读到 0 时序号是同一个。
static void TestArrivalDebounce(void)
{
    rkidd::VmonState s;
    s.presence = rkidd::kPresenceNoPhysical;
    bool evaluated = false;
    CHECK(s.OnPoll(true, 0x3, 1, &evaluated) == VmonAction::None);   // 两口都接：不报
    CHECK(s.OnPoll(true, 0x1, 2, &evaluated) == VmonAction::None);   // 只接第一个口：不报
    // 第一次掩码 0：只记待到达
    CHECK(s.OnPoll(true, 0x0, 3, &evaluated) == VmonAction::Pending);
    CHECK(evaluated);
    CHECK(!s.reported);
    CHECK(s.pendingArrive);
    // 第二次读到 0（序号同一个）：到达
    CHECK(s.OnPoll(true, 0x0, 3, &evaluated) == VmonAction::Arrive);
    CHECK(evaluated);
    CHECK(s.reported);
    CHECK(!s.pendingArrive);
    // 掩码非 0：立刻离开，不去抖
    CHECK(s.OnPoll(true, 0x3, 4, &evaluated) == VmonAction::Depart);
    CHECK(evaluated);
    CHECK(!s.reported);

    // 掩码 0 只出现一次，随后变非 0：不到达，待到达作废
    {
        rkidd::VmonState p;
        p.presence = rkidd::kPresenceNoPhysical;
        CHECK(p.OnPoll(true, 0x0, 1) == VmonAction::Pending);
        CHECK(p.OnPoll(true, 0x1, 2) == VmonAction::None);
        CHECK(!p.pendingArrive);
        CHECK(!p.reported);
        // 已经报着的时候再看到一次 0（Pixio 关显示器那种短暂拉低）：不动
        CHECK(p.OnPoll(true, 0x0, 3) == VmonAction::Pending);
        CHECK(p.OnPoll(true, 0x0, 3) == VmonAction::Arrive);
        CHECK(p.reported);
        CHECK(p.OnPoll(true, 0x0, 3) == VmonAction::None);   // 报着、序号没变
    }

    // 读失败夹在两次掩码 0 之间：不取消待到达（读失败没有"接上了显示器"的证据），下一次读到 0 才到达
    {
        rkidd::VmonState f;
        f.presence = rkidd::kPresenceNoPhysical;
        CHECK(f.OnPoll(true, 0x0, 1) == VmonAction::Pending);
        CHECK(f.OnPoll(false, 0, 0) == VmonAction::None);
        CHECK(f.pendingArrive);
        CHECK(f.OnPoll(true, 0x0, 1) == VmonAction::Arrive);
        CHECK(f.reported);
    }
    // 读失败之后读到非 0：待到达作废，不到达
    {
        rkidd::VmonState g;
        g.presence = rkidd::kPresenceNoPhysical;
        CHECK(g.OnPoll(true, 0x0, 1) == VmonAction::Pending);
        CHECK(g.OnPoll(false, 0, 0) == VmonAction::None);
        CHECK(g.OnPoll(true, 0x1, 2) == VmonAction::None);
        CHECK(!g.pendingArrive);
        CHECK(!g.reported);
    }
    // Presence 0 时不轮询：待到达字段不会被置上
    {
        rkidd::VmonState a;
        a.presence = rkidd::kPresenceAlways;
        CHECK(a.OnPoll(true, 0x0, 1) == VmonAction::None);
        CHECK(!a.pendingArrive);
    }
    // 待到达期间配置对账把整组报上（ApplySlotPlan 之后 reported 置真）：下一次确认没有动作，不回到达
    {
        rkidd::VmonState c;
        c.presence = rkidd::kPresenceNoPhysical;
        CHECK(c.OnPoll(true, 0x0, 3) == VmonAction::Pending);
        c.reported = true;                  // 配置对账（Count 1→4 一类）报上了；待到达没清
        CHECK(c.OnPoll(true, 0x0, 3) == VmonAction::None);
        CHECK(c.reported);
        CHECK(!c.pendingArrive);
        // 之后按正常路径走：掩码仍 0、序号没变，什么都不做
        CHECK(c.OnPoll(true, 0x0, 3) == VmonAction::None);
    }
}

// ---- 定时器、对账与 0xE03 采样的交接 ------------------------------------------------------------------------
// 按驱动的调用顺序模拟：定时器回调先 Begin 采样（成功则 OnStart），再 Begin 对账；采样完成时 OnDone + Complete；
// 对账在 Presence 1 时 Take 一次读数，Presence 0 时 Invalidate。
static uint64_t TMs(unsigned h, unsigned m, unsigned s, unsigned ms) { return ((h * 60ull + m) * 60ull + s) * 1000ull + ms; }

struct PollSim
{
    rkidd::PollWork apply, sample;
    rkidd::SampleHandoff hand;
    rkidd::VmonState vmon;
    uint32_t mask = 0, seq = 0;      // 采样读到的值（完成时才可见）
    // 定时器回调；返回本周期派没派出采样
    bool Tick(uint64_t now, bool presence1)
    {
        bool s = false;
        if (presence1)
        {
            s = sample.Begin(now);
            if (s) { hand.OnStart(); }
        }
        (void)apply.Begin(now);
        return s;
    }
    // 采样完成；返回 Complete 报的用时
    uint64_t SampleDone(uint64_t now, uint32_t m, uint32_t q)
    {
        mask = m;
        seq = q;
        hand.OnDone();
        return sample.Complete(now);
    }
    // 对账工作：返回这一周期的掩码动作（没有新读数时 None）
    VmonAction Apply(uint64_t now, bool presence1)
    {
        VmonAction a = VmonAction::None;
        if (!presence1) { hand.Invalidate(); }
        else if (hand.Take()) { a = vmon.OnPoll(true, mask, seq); }
        (void)apply.Complete(now);
        return a;
    }
};

static void TestPollHandoff(void)
{
    // 1) 新宿主刚起（开发板实测：22:22:53.837 起定时器，
    //    55.851 待到达，57.840 到达）：每周期一次采样、几毫秒内完成，到达仍要两个周期的两次掩码 0。
    {
        PollSim p;
        p.vmon.presence = rkidd::kPresenceNoPhysical;
        const uint64_t t1 = TMs(22, 22, 55, 840), t2 = TMs(22, 22, 57, 840);
        CHECK(p.Tick(t1, true));
        CHECK_EQ(p.SampleDone(t1 + 1, 0x0, 2), 0);              // 没超时，不写完成行
        CHECK(p.Apply(t1 + 2, true) == VmonAction::Pending);
        CHECK(!p.hand.Take());                                 // 同一次读数只用一次：去抖不会在一个周期内凑满
        CHECK(p.Tick(t2, true));
        (void)p.SampleDone(t2 + 1, 0x0, 2);
        CHECK(p.Apply(t2 + 2, true) == VmonAction::Arrive);
        CHECK(p.vmon.reported);
    }
    // 2) 采样卡住（[推断] 开发板实测：22:23:06 之后 0xE03 往返不回；22:24:47 写 Count = 1）：
    //    对账每周期仍然派出（配置仍然对账），采样不再重复派；两个周期后写一次"仍在进行"，完成时报用时。
    {
        PollSim p;
        p.vmon.presence = rkidd::kPresenceNoPhysical;
        p.vmon.reported = true;
        const uint64_t t0 = TMs(22, 23, 7, 840);
        CHECK(p.Tick(t0, true));                               // 这次采样一直不回
        CHECK(p.Apply(t0 + rkidd::kSampleWaitMs, true) == VmonAction::None);   // 等满上限没有读数：只对账配置
        unsigned delayedLogs = 0, applies = 0;
        for (uint64_t t = t0 + rkidd::kPollMs; t <= TMs(22, 24, 49, 840); t += rkidd::kPollMs)
        {
            if (p.sample.LogDelay(t)) { delayedLogs++; }
            CHECK(!p.Tick(t, true));                           // 上一次没完：不再派
            CHECK(p.apply.running);                            // 对账仍然派出
            CHECK(p.Apply(t + rkidd::kSampleWaitMs, true) == VmonAction::None);
            applies++;
        }
        CHECK_EQ(delayedLogs, 1);
        CHECK(applies >= 50);
        // 采样终于回来（读到两个口都接上）：报用时，下一周期按它离开
        const uint64_t back = TMs(22, 24, 50, 0);
        CHECK_EQ(p.SampleDone(back, 0x3, 9), back - t0);
        CHECK(!p.sample.running);
        CHECK(p.Tick(back + 1840, true));
        CHECK(p.Apply(back + 1841, true) == VmonAction::Depart);
    }
    // 3) 对账卡住（[推断] 显示器离开时 join 不回）：采样与 LogDelay 正常，对账不重复派
    {
        rkidd::PollWork apply;
        const uint64_t t0 = 1000000;
        CHECK(apply.Begin(t0));
        CHECK(!apply.Begin(t0 + rkidd::kPollMs));
        CHECK(!apply.LogDelay(t0 + 2 * rkidd::kPollMs - 1));
        CHECK(apply.LogDelay(t0 + 2 * rkidd::kPollMs));
        CHECK(!apply.LogDelay(t0 + 3 * rkidd::kPollMs));       // 同一次只写一行
        CHECK(!apply.LogDelay(t0 - 1));                          // 时间倒退不算
        CHECK_EQ(apply.Complete(t0 + 7000), 7000);
        CHECK(apply.Begin(t0 + 8000));
        CHECK(!apply.LogDelay(t0 + 8000 + 2 * rkidd::kPollMs - 1));
        CHECK_EQ(apply.Complete(t0 + 9000), 0);
        CHECK(!apply.LogDelay(t0 + 20000));                      // 没在运行不写
    }
    // 3a) [推断] D0 退出：定时器刚派出对账与采样，停工作时两项都被取消（排队未开始，不调 Complete）。复位之后
    //     D0 再进入的第一个周期两项都能再派；不复位时 Begin 一直返回假。
    {
        PollSim p;
        const uint64_t t0 = 2000000;
        CHECK(p.Tick(t0, true));
        CHECK(p.apply.running);
        CHECK(p.sample.running);
        CHECK(!p.apply.Begin(t0 + 60000));                        // 不复位：一分钟后仍派不出
        p.apply.Reset();
        p.sample.Reset();
        CHECK(!p.apply.running);
        CHECK(!p.apply.LogDelay(t0 + 60000));                     // 复位后不再写"仍在进行"
        CHECK(p.Tick(t0 + 60000, true));                          // D0 再进入后的第一个周期
        CHECK(p.apply.running);
    }
    // 4) Presence 1 → 0 → 1：Presence 0 之前派出、之后才完成的读数作废，Presence 0 期间完成的也作废；
    //    切回 1 后只用切回之后派出的读数。
    {
        rkidd::SampleHandoff h;
        h.OnStart();                       // Presence 1 时派出
        h.OnDone();
        CHECK(h.Take());
        h.OnStart();                       // 又派出一次，还没回来
        h.Invalidate();                    // 对账发现 Presence 已是 0
        h.OnDone();                        // 迟到的读数
        CHECK(!h.Fresh());
        CHECK(!h.Take());
        h.Invalidate();                    // Presence 0 期间每周期都作废
        CHECK(!h.Take());
        h.OnStart();                       // 切回 1 后派出
        CHECK(!h.Fresh());                 // 还没回来时，前面那次迟到的读数不能顶上
        h.OnDone();
        CHECK(h.Fresh());
        CHECK(h.Take());
        CHECK(!h.Take());
    }
    // 5) 采样迟到但仍在 Presence 1：下一周期先用迟到的那次，本周期派出的那次留到再下一周期。
    //    驱动每周期只对账一次，两次掩码 0 来自相隔一个周期派出的两次采样。
    {
        PollSim p;
        p.vmon.presence = rkidd::kPresenceNoPhysical;
        CHECK(p.Tick(0, true));
        CHECK(p.Apply(rkidd::kSampleWaitMs, true) == VmonAction::None);   // 等满上限还没回
        (void)p.SampleDone(900, 0x0, 4);
        CHECK(p.Tick(2000, true));                             // 上一次已完成：本周期再派一次
        CHECK(p.Apply(2001, true) == VmonAction::Pending);     // 用的是第 0 周期派出的那次
        (void)p.SampleDone(2002, 0x0, 4);
        CHECK(p.Tick(4000, true));
        CHECK(p.Apply(4001, true) == VmonAction::Arrive);      // 用的是第 1 周期派出的那次
    }
}

// ---- 对账的退出闸 ----------------------------------------------------------------------------------------
// 对账每次执行槽位计划之前读一次 D0 状态：见到退出，剩下的步都不做，由 D0 退出清空槽位（ReconcileExitGate）。
// 计划由 ReconcileSlots 生成，与驱动里同一条路径。配置变化取开发板做过的 4 台改 1 台与 1 台改 4 台
//（docs/virtual-display/driver/monitors/testing.md 开发板测试第 3、4 步：`-Count 4`、`-Count 1`）。
// D0 退出与对账的先后在开发板上没有记录，每步之前的退出标志是假设值：这里只验证闸按标志停在哪一步。
static void ExpectRan(const rkidd::SlotStep* ran, uint32_t n, uint32_t i, uint32_t slot, rkidd::SlotAction action)
{
    CHECK(i < n);
    if (i >= n) { return; }
    CHECK_EQ(ran[i].slot, slot);
    CHECK(ran[i].action == action);
}

// 按给定的"每步之前读到的 D0 退出标志"走一遍计划：执行了的步记进 ran，返回执行了几步。
// 标志比计划的步数少时沿用最后一个，因为驱动里的 D0 状态不会自己回到 in-d0。
static uint32_t StepPlanThroughGate(const rkidd::SlotPlan& p, const bool* exitBefore, uint32_t exits,
                                    rkidd::ReconcileExitGate& gate, rkidd::SlotStep* ran)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < p.steps; i++)
    {
        const bool d0Exiting = (i < exits) ? exitBefore[i] : exitBefore[exits - 1];
        if (gate.Step(d0Exiting)) { ran[n++] = p.items[i]; }
    }
    return n;
}

static void TestReconcileExitGate(void)
{
    // 新建的闸：一步没走、没有跳过的步、没有停
    {
        rkidd::ReconcileExitGate gate;
        CHECK_EQ(gate.done, 0u);
        CHECK_EQ(gate.skipped, 0u);
        CHECK(!gate.Stopped());
    }
    // 1) 4 台改 1 台（开发板做过的 -Count 4 → -Count 1），离开 3、2、1 的第 2 步之前见到退出：
    //    只离开第 3 台；第 2、1 台已标为离开中，槽里仍是它们的句柄。
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 1;
        SetHave(s, true, true, true, true);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 3u);
        const bool exitBefore[3] = { false, true, true };
        rkidd::ReconcileExitGate gate;
        rkidd::SlotStep ran[rkidd::kMaxSlotSteps] = {};
        const uint32_t n = StepPlanThroughGate(p, exitBefore, 3, gate, ran);
        CHECK_EQ(n, 1u);
        ExpectRan(ran, n, 0, 3, rkidd::SlotAction::Depart);
        CHECK_EQ(gate.done, 1u);
        CHECK_EQ(gate.skipped, 2u);
        CHECK(gate.Stopped());
        CHECK_EQ(gate.done + gate.skipped, p.steps);
    }
    // 2) 1 台改 4 台（开发板做过的 -Count 1 → -Count 4），开始之前已在退出：到达 1、2、3 一步都不做，
    //    这三个槽保持空，由 D0 退出之后的 FinishInit 按新配置报。
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 4;
        SetHave(s, true, false, false, false);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 3u);
        const bool exitBefore[3] = { true, true, true };
        rkidd::ReconcileExitGate gate;
        rkidd::SlotStep ran[rkidd::kMaxSlotSteps] = {};
        const uint32_t n = StepPlanThroughGate(p, exitBefore, 3, gate, ran);
        CHECK_EQ(n, 0u);
        CHECK_EQ(gate.done, 0u);
        CHECK_EQ(gate.skipped, 3u);
        CHECK(gate.Stopped());
        CHECK_EQ(gate.done + gate.skipped, p.steps);
    }
    // 3) 单调：退出标志先真后假（D0 状态在一次对账里不会回到 in-d0，这里只验证闸本身）：
    //    第 2 步之后即使又读到不退出，也不接着执行。
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 1;
        SetHave(s, true, true, true, true);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 3u);
        const bool exitBefore[3] = { false, true, false };
        rkidd::ReconcileExitGate gate;
        rkidd::SlotStep ran[rkidd::kMaxSlotSteps] = {};
        const uint32_t n = StepPlanThroughGate(p, exitBefore, 3, gate, ran);
        CHECK_EQ(n, 1u);
        ExpectRan(ran, n, 0, 3, rkidd::SlotAction::Depart);
        CHECK_EQ(gate.done, 1u);
        CHECK_EQ(gate.skipped, 2u);
        CHECK(gate.Stopped());
    }
    // 4) 改模式重建 4 台（开发板上没有在 D0 退出时改过模式，这一步是假设值），第 6 步之前见到退出：
    //    4 台都离开、第 0 槽到达完成，第 1、2、3 槽的到达不做。
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 4;
        s.rebuild = true;
        SetHave(s, true, true, true, true);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 8u);
        const bool exitBefore[8] = { false, false, false, false, false, true, true, true };
        rkidd::ReconcileExitGate gate;
        rkidd::SlotStep ran[rkidd::kMaxSlotSteps] = {};
        const uint32_t n = StepPlanThroughGate(p, exitBefore, 8, gate, ran);
        CHECK_EQ(n, 5u);
        ExpectRan(ran, n, 0, 3, rkidd::SlotAction::Depart);
        ExpectRan(ran, n, 1, 2, rkidd::SlotAction::Depart);
        ExpectRan(ran, n, 2, 1, rkidd::SlotAction::Depart);
        ExpectRan(ran, n, 3, 0, rkidd::SlotAction::Depart);
        ExpectRan(ran, n, 4, 0, rkidd::SlotAction::Arrive);
        CHECK_EQ(gate.done, 5u);
        CHECK_EQ(gate.skipped, 3u);
        CHECK(gate.Stopped());
        CHECK_EQ(gate.done + gate.skipped, p.steps);
    }
    // 5) 没有退出：整份计划照走，闸不算停
    {
        rkidd::SlotState s;
        s.want = true;
        s.count = 1;
        SetHave(s, true, true, true, true);
        const rkidd::SlotPlan p = rkidd::ReconcileSlots(s);
        CHECK_EQ(p.steps, 3u);
        const bool exitBefore[3] = { false, false, false };
        rkidd::ReconcileExitGate gate;
        rkidd::SlotStep ran[rkidd::kMaxSlotSteps] = {};
        const uint32_t n = StepPlanThroughGate(p, exitBefore, 3, gate, ran);
        CHECK_EQ(n, 3u);
        ExpectRan(ran, n, 0, 3, rkidd::SlotAction::Depart);
        ExpectRan(ran, n, 1, 2, rkidd::SlotAction::Depart);
        ExpectRan(ran, n, 2, 1, rkidd::SlotAction::Depart);
        CHECK_EQ(gate.done, 3u);
        CHECK_EQ(gate.skipped, 0u);
        CHECK(!gate.Stopped());
    }
}

// ---- 0xE03 用的适配器账本 ----------------------------------------------------------------------------------
// 通道失败码：0xC000000D STATUS_INVALID_PARAMETER、0xC0000001 STATUS_UNSUCCESSFUL、0xC0000225 STATUS_NOT_FOUND
//（0xE03 现在用的"没有可发 Escape 的适配器"）。三个都还没上过板，按 SDK 码值输入。
static void TestEscAdapter(void)
{
    // 从来没找到：每周期都要查；第一次"找不到"写一行，之后只计数
    rkidd::EscAdapter a;
    CHECK(!a.found);
    CHECK(a.ShouldRelookup());
    CHECK(a.OnLookup(false, rkidd::EscLuidValue{}) == rkidd::EscAdapterLog::NotFound);
    CHECK(a.ShouldRelookup());
    CHECK(a.OnLookup(false, rkidd::EscLuidValue{}) == rkidd::EscAdapterLog::None);
    CHECK(!a.found);
    CHECK_EQ(a.notFoundCount, 2u);      // 第二次只计数
    CHECK_EQ(a.lastChannel, 0u);

    // 找到了（开机时 GPU 晚启动那种）：写 "全 0 -> 新"，旧 LUID 交回调用方
    rkidd::EscLuidValue l1{};
    l1.low = 0x0012DA9B;
    l1.high = 0x00000000;
    rkidd::EscLuidValue old{};
    old.low = 0xFFFFFFFFu;
    CHECK(a.OnLookup(true, l1, &old) == rkidd::EscAdapterLog::Found);
    CHECK(a.found);
    CHECK_EQ(old.low, 0u);
    CHECK_EQ(old.high, 0u);
    CHECK(rkidd::SameEscLuid(a.luid, l1));

    // 通道通了：不查。三种通道失败码：都要在下个周期查一次
    a.lastChannel = 0;
    CHECK(!a.ShouldRelookup());
    const uint32_t kChannels[] = { 0xC000000Du, 0xC0000001u, 0xC0000225u };
    for (uint32_t i = 0; i < sizeof(kChannels) / sizeof(kChannels[0]); i++)
    {
        a.lastChannel = kChannels[i];
        CHECK(a.ShouldRelookup());
        a.lastChannel = 0;
    }

    // 重新枚举到同一个 LUID（通道的偶发失败）：不写日志
    CHECK(a.OnLookup(true, l1, &old) == rkidd::EscAdapterLog::None);
    CHECK(rkidd::SameEscLuid(a.luid, l1));
    CHECK(!a.ShouldRelookup());

    // GPU 设备重启后换了 LUID（开发板 009cd701 一类）：写 "旧 -> 新"
    rkidd::EscLuidValue l2{};
    l2.low = 0x009CD701;
    l2.high = 0x0000001A;
    CHECK(a.OnLookup(true, l2, &old) == rkidd::EscAdapterLog::Found);
    CHECK(rkidd::SameEscLuid(old, l1));
    CHECK(rkidd::SameEscLuid(a.luid, l2));
    CHECK(a.found);

    // 找不到：清掉 found（旧 LUID 发不通 0xE03），写一行 "not found"，旧 LUID 交回调用方
    CHECK(a.OnLookup(false, rkidd::EscLuidValue{}, &old) == rkidd::EscAdapterLog::NotFound);
    CHECK(!a.found);
    CHECK(rkidd::SameEscLuid(old, l2));
    CHECK(a.ShouldRelookup());
    // 同一个"找不到"再来一遍：只计数，不写
    CHECK(a.OnLookup(false, rkidd::EscLuidValue{}) == rkidd::EscAdapterLog::None);
    CHECK_EQ(a.notFoundCount, 2u);

    // 又找到：写 "旧 -> 新"，账本恢复
    CHECK(a.OnLookup(true, l1, &old) == rkidd::EscAdapterLog::Found);
    CHECK(a.found);
    CHECK_EQ(a.notFoundCount, 0u);       // 找到后清零
    CHECK(rkidd::SameEscLuid(a.luid, l1));
    // 找到之后通道通了就不查
    a.lastChannel = 0;
    CHECK(!a.ShouldRelookup());
}

// 初始化选完卡之后预置 0xE03 的适配器。初始化已经找到时首次轮询不重新枚举，也就不写
// "adapter <旧> -> <新>" 那行；那行只留给真的晚找到。
static void TestEscAdapterFromInit(void)
{
    // 开发板正常开机（RENDER_SELECT ours=found，luid 取开发板 0012da9b 一类）：预置之后首次轮询不查
    rkidd::EscLuidValue ours{};
    ours.low = 0x0012DA9B;
    ours.high = 0x00000000;
    rkidd::EscAdapter e = rkidd::EscAdapterFromInit(true, ours);
    CHECK(e.found);
    CHECK(rkidd::SameEscLuid(e.luid, ours));
    CHECK(!e.ShouldRelookup());
    CHECK_EQ(e.notFoundCount, 0u);
    CHECK_EQ(e.lastChannel, 0u);

    // 通道失败（GPU 设备重启，旧 LUID 打不通）：查一次；枚举回同一个 LUID 时不写日志。
    // lastChannel 要等这一次 0xE03 的通道结果，由调用方填，纯函数不碰它。
    e.lastChannel = 0xC000000D;
    CHECK(e.ShouldRelookup());
    CHECK(e.OnLookup(true, ours) == rkidd::EscAdapterLog::None);
    e.lastChannel = 0;
    CHECK(!e.ShouldRelookup());

    // 开机时 GPU 晚启动（RENDER_SELECT ours=no）：留空，第一次轮询按晚找到写一行，旧 LUID 是全 0
    rkidd::EscAdapter late = rkidd::EscAdapterFromInit(false, ours);
    CHECK(!late.found);
    CHECK_EQ(late.luid.low, 0u);
    CHECK_EQ(late.luid.high, 0u);
    CHECK(late.ShouldRelookup());
    rkidd::EscLuidValue old{};
    CHECK(late.OnLookup(true, ours, &old) == rkidd::EscAdapterLog::Found);
    CHECK_EQ(old.low, 0u);
    CHECK_EQ(old.high, 0u);
    CHECK(late.found);
    CHECK(rkidd::SameEscLuid(late.luid, ours));
    CHECK(!late.ShouldRelookup());
}

// GPU 侧连接变化通知的状态机（VmonNotify）：注册失败按 kNotifyRetryMs 重试、同一失败只写第一次、GPU 设备重启
//（LUID 变了）重建、丢掉对象后退回定时器。GPU 侧种类位取 0x10（driver/rk3588gpu_wddm.h）。
static void TestVmonNotify(void)
{
    using rkidd::NotifyWait;
    using rkidd::VmonNotify;

    CHECK_EQ(rkidd::kCpuevKindDisplayChange, 0x10u);
    CHECK_EQ(rkidd::kNotifyRetryMs, 30000u);
    CHECK(rkidd::NotifyWaitName(NotifyWait::Timer) != nullptr && std::strcmp(rkidd::NotifyWaitName(NotifyWait::Timer), "2 s timer") == 0);
    CHECK(std::strstr(rkidd::NotifyWaitName(NotifyWait::Event), "display change event") != nullptr);

    rkidd::EscLuidValue ours{0x1234u, 0x0001u};
    rkidd::EscLuidValue other{0x5678u, 0x0002u};

    // 第一次：还没试过，立刻试；没有对象时按定时器
    VmonNotify n;
    CHECK(n.Wait() == NotifyWait::Timer);
    CHECK(n.ShouldTry(1000u, ours));
    n.OnTried(1000u);
    CHECK(!n.ShouldTry(1000u, ours));
    // 失败：写第一次；同一状态码再失败不写；30 s 内不再试
    CHECK(n.OnFailed(0xC000000Du));
    CHECK(n.Wait() == NotifyWait::Timer);
    CHECK(!n.ShouldTry(1000u + rkidd::kNotifyRetryMs - 1u, ours));
    CHECK(n.ShouldTry(1000u + rkidd::kNotifyRetryMs, ours));
    n.OnTried(1000u + rkidd::kNotifyRetryMs);
    CHECK(!n.OnFailed(0xC000000Du));
    CHECK(!n.ShouldTry(1000u + 2u * rkidd::kNotifyRetryMs - 1u, ours));
    // 换一个状态码：再写一行
    n.OnTried(1000u + 2u * rkidd::kNotifyRetryMs);
    CHECK(n.OnFailed(0xC0000001u));

    // 注册成功：等事件；同一个 LUID 不再重建，LUID 变了（GPU 设备重启）重建
    VmonNotify r;
    r.OnTried(5000u);
    r.OnRegistered(ours);
    CHECK(r.Wait() == NotifyWait::Event);
    CHECK(!r.ShouldTry(9000000u, ours));
    CHECK(r.ShouldTry(9000000u, other));
    CHECK_EQ(r.failed, 0u);

    // 拆对象（D0 退出）之后退回定时器；再来时按重试间隔
    r.OnLost();
    CHECK(r.Wait() == NotifyWait::Timer);
    CHECK(!r.ShouldTry(6000u, ours));
    CHECK(r.ShouldTry(5000u + rkidd::kNotifyRetryMs, ours));
}

// 配置的位置：硬件键里的迁移标记决定要不要读一次旧位置、写不写标记；旧位置的值只补新键里缺的。
static void TestConfigMigration()
{
    // 标记不在（缺省安装）或类型不对：读一次旧位置并写标记
    rkidd::ConfigMigrationPlan p = rkidd::PlanConfigMigration(false, 0);
    CHECK(p.readLegacy && p.writeMarker);
    p = rkidd::PlanConfigMigration(false, rkidd::kMigratedValue);
    CHECK(p.readLegacy && p.writeMarker);

    // 已迁移（标记恰为 1）：只读新位置。标记为 0 或别的值按未迁移
    p = rkidd::PlanConfigMigration(true, rkidd::kMigratedValue);
    CHECK(!p.readLegacy && !p.writeMarker);
    p = rkidd::PlanConfigMigration(true, 0u);
    CHECK(p.readLegacy && p.writeMarker);
    p = rkidd::PlanConfigMigration(true, 2u);
    CHECK(p.readLegacy && p.writeMarker);

    // 不迁移时什么都不搬
    CHECK(rkidd::PlanLegacyCopy(false, rkidd::RegValueClass::Missing, rkidd::RegValueClass::Value) ==
          rkidd::LegacyCopyClass::KeepNew);

    // 新键里已有值（合法或类型不对）优先，旧值不覆盖
    CHECK(rkidd::PlanLegacyCopy(true, rkidd::RegValueClass::Value, rkidd::RegValueClass::Value) ==
          rkidd::LegacyCopyClass::KeepNew);
    CHECK(rkidd::PlanLegacyCopy(true, rkidd::RegValueClass::BadType, rkidd::RegValueClass::Value) ==
          rkidd::LegacyCopyClass::KeepNew);

    // 新键缺、旧位置有合法值：搬
    CHECK(rkidd::PlanLegacyCopy(true, rkidd::RegValueClass::Missing, rkidd::RegValueClass::Value) ==
          rkidd::LegacyCopyClass::Copy);
    // 两边都没有；旧位置类型不对或读失败：不搬
    CHECK(rkidd::PlanLegacyCopy(true, rkidd::RegValueClass::Missing, rkidd::RegValueClass::Missing) ==
          rkidd::LegacyCopyClass::SkipMissing);
    CHECK(rkidd::PlanLegacyCopy(true, rkidd::RegValueClass::Missing, rkidd::RegValueClass::BadType) ==
          rkidd::LegacyCopyClass::SkipBadType);
    CHECK(rkidd::PlanLegacyCopy(true, rkidd::RegValueClass::Missing, rkidd::RegValueClass::Failed) ==
          rkidd::LegacyCopyClass::SkipBadType);

    // 一行日志的计数：搬了 1、已有 2、缺 3、坏 4 逐项加起来
    rkidd::MigrationTally t;
    t.Add(rkidd::LegacyCopyClass::Copy);
    t.Add(rkidd::LegacyCopyClass::KeepNew);
    t.Add(rkidd::LegacyCopyClass::KeepNew);
    t.Add(rkidd::LegacyCopyClass::SkipMissing);
    t.Add(rkidd::LegacyCopyClass::SkipBadType);
    CHECK_EQ(t.copied, 1u);
    CHECK_EQ(t.keptNew, 2u);
    CHECK_EQ(t.missing, 1u);
    CHECK_EQ(t.bad, 1u);

    // 标记名与开发板写入的值
    CHECK(wcscmp(rkidd::kMigratedValueName, L"VmonConfigMigrated") == 0);
    CHECK_EQ(rkidd::kMigratedValue, 1u);
}

void TestVmonPolicy(void)
{
    TestParsePresence();
    TestParseCount();
    TestReconcileSlots();
    TestPresenceAlways();
    TestPresenceNoPhysical();
    TestD0ExitReentry();
    TestReadFailure();
    TestArrivalDebounce();
    TestPollHandoff();
    TestReconcileExitGate();
    TestEscAdapter();
    TestEscAdapterFromInit();
    TestVmonNotify();
    TestDiffConfig();
    TestConfigReadFailure();
    TestRegReadClass();
    TestPresenceSwitchSeq();
    TestEscapeLayout();
    TestEscapeReply();
    TestConfigMigration();
}
