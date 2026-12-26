// idd_vmon_policy.h：虚拟显示器的启用策略与 0xE03 查询的打包 / 解析。纯函数 / 纯状态，
// 无 Windows 依赖，PC 单测 idd/test/idd_vmon_policy_test.cpp 直接 include 同一份；rk3588idd.cpp 只负责读注册表、
// 发 Escape 与调 IddCx。
// 行为（见 docs/virtual-display/config/）：设备启用即在、
// 停用即无，不做托盘程序；配置在设备的硬件键，Presence 决定要不要报（1 = 两个 HDMI 口与 Type-C 的 DP 输出都没接显示器时才报，缺省；
// 0 = 设备启用就报），Count 决定报几台（1～4，缺省 1）。每台一个槽，台号 = 槽号 = 连接器号。
// 旧版本把三个值放在机器级键 HKLM\SOFTWARE\RK3588\VirtualMonitor；硬件键可写时升级后第一次读到时搬到硬件键，
// 不能写时每次读都对缺的值回退旧键（见 PlanConfigMigration）。
// 三个值都在适配器初始化时读一次，之后由 2 秒定时器每周期重读：改值不停用设备，最多约 2 秒生效。
// 连接状态（Presence 1 的 0xE03 掩码）另有一个 GPU 侧通知：驱动在显示口接上/拔掉时置位 CPU 事件，IDD 立即采样；
// 没有通知（系统没开特性、驱动旧）或 GPU 设备重启时退回 2 秒定时器（后备，判定见 VmonNotify）。
// 0xE03 用的适配器 LUID 单独记一份（EscAdapter）：GPU 设备重启、开机时 GPU 晚启动都能重新找到；
// 到达要连续两次检测都是掩码 0 才生效，离开不去抖。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-CFG-POL-STATE、VDP-CFG-POL-ESC、VDP-CFG-APPLY-DIFF、VDP-CFG-APPLY-POLL
#pragma once
#include <cstdint>
#include <cstring>

namespace rkidd
{

// ---- Presence 取值 ---------------------------------------------------------------------------------------------------
// 0：设备启用就报一台虚拟显示器。1：两个口都没接显示器时才报，接上任一口就撤掉。
static constexpr uint32_t kPresenceAlways = 0;
static constexpr uint32_t kPresenceNoPhysical = 1;

// 缺省 1：不接显示器的开发板装完就有桌面，
// 远程桌面可直接连上。接着显示器的用户看不到多余的屏，窗口也不会开在看不见的地方。要常驻一台扩展屏的用户
// 把值设成 0。
static constexpr uint32_t kPresenceDefault = kPresenceNoPhysical;

// 读到的是什么：正常值、没有 / 读不出、类型不对、值超出 0 与 1。后三种按缺省 1 处理并写一行原因。
enum class PresenceSource
{
    Value,      // 读到 0 或 1
    Missing,    // 值不存在或读不出（按缺省 1，不写原因）
    BadType,    // 存在但不是 REG_DWORD（按缺省 1，写原因）
    BadValue,   // REG_DWORD 但大于 1（按缺省 1，写原因）
};

inline const char* PresenceSourceName(PresenceSource s)
{
    switch (s)
    {
    case PresenceSource::Value: return "value";
    case PresenceSource::Missing: return "missing";
    case PresenceSource::BadType: return "bad-type";
    case PresenceSource::BadValue: return "bad-value";
    }
    return "?";
}

// ---- 注册表值的读取结果 ----------------------------------------------------------------------------------------------
// 驱动按 WdfRegistryQueryValue 的返回值、ValueType 与 ValueLengthQueried（wdfregistry.h 中二者都是输出参数）把一次读取
// 分成四类，这里是分类的纯函数。驱动用一块比任何合理取值都大的缓冲（kRegQueryBufferBytes）去读：类型不对的值
// （例如 REG_SZ "10"，6 字节）照样读成功，按类型判 BadType。
//   Value：读成功，类型与长度都符合。
//   Missing：键或值不存在（下面三个返回码）。缺省安装就是这种，按缺省值、不写原因。
//   BadType：值存在但类型或长度不符，包括值比缓冲还长。按缺省值并写原因，不当作读失败。
//   Failed：其它读失败（拒绝访问、路径被拒等）。定时器保持当前配置，写原因。
// 缓冲不足时 WDF 返回哪个码，本机没有 WDF 文档。分类不依赖某一个码：ValueLengthQueried 大于缓冲即判 BadType；
// 另外 STATUS_BUFFER_OVERFLOW 与 STATUS_BUFFER_TOO_SMALL 两个码也判 BadType（ntstatus.h 中"缓冲不够"的两个码）。
enum class RegValueClass
{
    Value,
    Missing,
    BadType,
    Failed,
};

// 这次读到的值类型不对，要不要写原因行。havePrev 为假（初始化）时类型不对就写；定时器每周期重读，只在上一周期
// 不是类型不对、或类型与长度变了时写，同一结果只写一次，日志不被重复行占满。
inline bool BadTypeIsNew(RegValueClass cls, uint32_t type, uint32_t length, bool havePrev, RegValueClass prevCls, uint32_t prevType,
                         uint32_t prevLength)
{
    if (cls != RegValueClass::BadType) { return false; }
    return !havePrev || prevCls != cls || prevType != type || prevLength != length;
}

inline const char* RegValueClassName(RegValueClass c)
{
    switch (c)
    {
    case RegValueClass::Value: return "value";
    case RegValueClass::Missing: return "missing";
    case RegValueClass::BadType: return "bad-type";
    case RegValueClass::Failed: return "read-error";
    }
    return "?";
}

// 读注册表值用的缓冲大小（字节）。REG_DWORD 是 4 字节，Mode 最长的合理值约 30 字节；256 字节让类型写错的短值都能读成功。
static constexpr uint32_t kRegQueryBufferBytes = 256;

// 键或值不存在时 UMDF 返回的码。0xC000000F（STATUS_NO_SUCH_FILE）是开发板实测打开不存在的键时的返回值，
// 0xC0000034（STATUS_OBJECT_NAME_NOT_FOUND）是开发板实测值不存在时的返回值；0xC000003A（STATUS_OBJECT_PATH_NOT_FOUND）
// 是路径不存在（ntstatus.h）。
static constexpr uint32_t kStatusNoSuchFile = 0xC000000Fu;
static constexpr uint32_t kStatusObjectNameNotFound = 0xC0000034u;
static constexpr uint32_t kStatusObjectPathNotFound = 0xC000003Au;
static constexpr uint32_t kStatusBufferOverflow = 0x80000005u;
static constexpr uint32_t kStatusBufferTooSmall = 0xC0000023u;

inline bool IsRegNotFoundStatus(uint32_t status)
{
    return status == kStatusNoSuchFile || status == kStatusObjectNameNotFound || status == kStatusObjectPathNotFound;
}

// queryOk：NT_SUCCESS(返回值)。status：返回值。type / length：ValueType 与 ValueLengthQueried。bufferBytes：读用的缓冲。
// wantType：要求的注册表类型。wantLength：要求的长度，0 = 不限。
inline RegValueClass ClassifyRegRead(bool queryOk, uint32_t status, uint32_t type, uint32_t length, uint32_t bufferBytes,
                                     uint32_t wantType, uint32_t wantLength)
{
    if (queryOk)
    {
        if (type != wantType || (wantLength != 0 && length != wantLength)) { return RegValueClass::BadType; }
        return RegValueClass::Value;
    }
    if (IsRegNotFoundStatus(status)) { return RegValueClass::Missing; }
    if (length > bufferBytes || status == kStatusBufferOverflow || status == kStatusBufferTooSmall) { return RegValueClass::BadType; }
    return RegValueClass::Failed;
}

struct PresenceConfig
{
    uint32_t presence = kPresenceDefault;                // 生效的取值
    PresenceSource source = PresenceSource::Missing;
    uint32_t raw = 0;                                    // 读到的原值（写日志用）
    uint32_t type = 0;                                   // 读到的注册表类型（写日志用）
};

// ---- 配置的位置与旧位置的迁移 --------------------------------------------------------------------------------------
// 三个值放在设备的硬件键（WdfDeviceOpenRegistryKey 的 PLUGPLAY_REGKEY_DEVICE）。旧版本放在机器级键
// HKLM\SOFTWARE\RK3588\VirtualMonitor：硬件键可写且迁移标记不在时，把旧值搬到新键（只补新键里缺的值，用户
// 已经写在新键里的值优先，搬完写标记 kMigratedValueName=1）；不能写时不写标记，读路径每次都回退旧键。
// 旧值不删：留着由管理员自行清理。
static constexpr const wchar_t* kMigratedValueName = L"VmonConfigMigrated";
static constexpr uint32_t kMigratedValue = 1;

struct ConfigMigrationPlan
{
    bool readLegacy;    // 本次要不要读旧位置
    bool writeMarker;   // 本次要不要写迁移标记
};

// markerReadable / markerValue：硬件键里迁移标记的读取结果（类型不是 4 字节 REG_DWORD 时按不可读处理，取值不论）。
// 标记不在（正常情况）或不是 1：按未迁移处理（硬件键可写时读一次旧位置、搬值并写标记）。已迁移过：只读新键。
// 硬件键只能按只读打开时调用方不看这个计划：不迁移、不写标记，每次读都对缺的值回退旧位置。
inline ConfigMigrationPlan PlanConfigMigration(bool markerReadable, uint32_t markerValue)
{
    const bool migrated = markerReadable && markerValue == kMigratedValue;
    return ConfigMigrationPlan{!migrated, !migrated};
}

// 旧位置的一个值要不要搬进新键。
//   Copy：新键里没有这个值，旧位置里有合法值；
//   KeepNew：新键里已经有值（合法或类型不对），用户写过的优先，不覆盖；
//   SkipMissing：两边都没有；
//   SkipBadType：旧位置的值类型不对（不把坏值搬过来），或旧位置读失败（另写原因）。
enum class LegacyCopyClass
{
    Copy,
    KeepNew,
    SkipMissing,
    SkipBadType,
};

inline LegacyCopyClass PlanLegacyCopy(bool migrating, RegValueClass newClass, RegValueClass oldClass)
{
    if (!migrating) { return LegacyCopyClass::KeepNew; }
    if (newClass != RegValueClass::Missing) { return LegacyCopyClass::KeepNew; }
    if (oldClass == RegValueClass::Value) { return LegacyCopyClass::Copy; }
    if (oldClass == RegValueClass::Missing) { return LegacyCopyClass::SkipMissing; }
    return LegacyCopyClass::SkipBadType;
}

// 迁移结果的一行日志用：搬了几项、新键里已有几项、旧位置缺几项、旧位置的值类型不对或读失败几项。
struct MigrationTally
{
    uint32_t copied = 0;
    uint32_t keptNew = 0;
    uint32_t missing = 0;
    uint32_t bad = 0;

    void Add(LegacyCopyClass c)
    {
        switch (c)
        {
        case LegacyCopyClass::Copy: copied++; break;
        case LegacyCopyClass::KeepNew: keptNew++; break;
        case LegacyCopyClass::SkipMissing: missing++; break;
        case LegacyCopyClass::SkipBadType: bad++; break;
        }
    }
};

// readOk：注册表值读到了；dword：类型是 REG_DWORD；raw / type：原值与类型。
// 值不存在、类型不对、值大于 1 都按缺省 1：不接显示器的开发板仍有桌面，用户不会因为配置写坏而看不到画面。
inline PresenceConfig ParsePresence(bool readOk, bool dword, uint32_t raw, uint32_t type)
{
    PresenceConfig c;
    c.raw = raw;
    c.type = type;
    if (!readOk) { c.source = PresenceSource::Missing; return c; }
    if (!dword) { c.source = PresenceSource::BadType; return c; }
    if (raw > kPresenceNoPhysical) { c.source = PresenceSource::BadValue; return c; }
    c.presence = raw;
    c.source = PresenceSource::Value;
    return c;
}

// ---- Count 取值 ------------------------------------------------------------------------
// 报几台虚拟显示器：1～4，缺省 1。值不存在按 1；0、大于 4、类型不对也按 1，各写一行原因（写法照 Presence）。
// 上限 4：远程桌面通常 1～2 台、多屏办公 3～4 台；4 台 1920×1080 的交换链约 100 MB（每台按 3 块缓冲估），
// 接近 GPU 段 1 的 256 MiB 上限的一半，更多台或更高分辨率要先在开发板上测量。WDDM 的上限是 16，不构成约束。
static constexpr uint32_t kCountDefault = 1;
static constexpr uint32_t kCountMax = 4;

// 槽位数 = Count 的上限。驱动一次最多报这么多台，槽号就是台号，也就是连接器号。
static constexpr uint32_t kSlotCount = kCountMax;

struct CountConfig
{
    uint32_t count = kCountDefault;                    // 生效的台数
    PresenceSource source = PresenceSource::Missing;   // 与 Presence 同一套来源名：value / missing / bad-type / bad-value
    uint32_t raw = 0;                                  // 读到的原值（写日志用）
    uint32_t type = 0;                                 // 读到的注册表类型（写日志用）
};

// readOk / dword / raw / type 的含义与 ParsePresence 相同。配置写坏时按 1：至少报一台，不因注册表问题看不到虚拟显示器。
inline CountConfig ParseCount(bool readOk, bool dword, uint32_t raw, uint32_t type)
{
    CountConfig c;
    c.raw = raw;
    c.type = type;
    if (!readOk) { c.source = PresenceSource::Missing; return c; }
    if (!dword) { c.source = PresenceSource::BadType; return c; }
    if (raw < kCountDefault || raw > kCountMax) { c.source = PresenceSource::BadValue; return c; }
    c.count = raw;
    c.source = PresenceSource::Value;
    return c;
}

// ---- 槽位对账 --------------------------------------------------------------------------
// 驱动有 kSlotCount 个槽，每槽一个显示器句柄。初始化、连接掩码变化、配置变化都走这一处：纯函数按"要不要报、
// 报几台、是否要重建、各槽现在有没有"给出每槽的动作。先离开后到达；离开按槽号从大到小（台数变小时最后几台先走），
// 到达从小到大，系统看到的台数与位置因此不会来回跳。
enum class SlotAction
{
    None,
    Depart,     // 撤掉该槽的显示器（IddCxMonitorDeparture，对象作废）
    Arrive,     // 在该槽新建显示器并报到达
};

struct SlotStep
{
    uint32_t slot = 0;
    SlotAction action = SlotAction::None;
};

// 一次对账最多 4 槽离开 + 4 槽到达。
static constexpr uint32_t kMaxSlotSteps = kSlotCount * 2;

struct SlotState
{
    bool want = false;                    // 整组要不要报（Presence 与连接掩码合起来的结果）
    uint32_t count = kCountDefault;       // 要报几台（已按 Count 解析，1～4）
    bool rebuild = false;                 // 要不要重建在场的槽（Mode 变了，EDID 要按新模式重新生成）
    bool have[kSlotCount] = {};           // 各槽现在有没有显示器对象
};

struct SlotPlan
{
    uint32_t steps = 0;
    SlotStep items[kMaxSlotSteps] = {};
};

inline SlotPlan ReconcileSlots(const SlotState& s)
{
    SlotPlan plan;
    uint32_t wantCount = s.want ? s.count : 0;
    if (wantCount > kSlotCount) { wantCount = kSlotCount; }   // ParseCount 已限 1～4；这里只防调用方手写的值
    // 先离开：不重建时只离开多出来的槽；重建时在场的都离开（EDID 换了，对象不能复用）。
    for (uint32_t i = kSlotCount; i-- > 0;)
    {
        if (!s.have[i]) { continue; }
        if (!s.rebuild && i < wantCount) { continue; }
        plan.items[plan.steps++] = SlotStep{ i, SlotAction::Depart };
    }
    // 再到达：缺的槽按槽号从小到大补上。
    for (uint32_t i = 0; i < wantCount; i++)
    {
        if (s.have[i] && !s.rebuild) { continue; }
        plan.items[plan.steps++] = SlotStep{ i, SlotAction::Arrive };
    }
    return plan;
}

// ---- 配置差异 --------------------------------------------------------------------------
// 2 秒定时器每次先读一次配置，再与上次生效的比较。差异按以下规则处理：
// Count 变大补新槽、变小撤多出的槽；Mode 变了在场的槽全部离开后按新首选模式重建；
// Presence 0 → 1 清掉"已读到的序号"，下一次检测按掩码决定整组去留；Presence 1 → 0 整组到达。
// 这里只出结论，不碰显示器对象：驱动按 want / rebuild 走 ReconcileSlots。
struct VmonConfig
{
    uint32_t presence = kPresenceDefault;  // 1 = 两个口都没接时报（缺省），0 = 设备启用就报
    uint32_t count = kCountDefault;        // 报几台（1～4）
    uint32_t width = 0;                    // 首选模式；驱动填 ParseModeString 的结果
    uint32_t height = 0;
    uint32_t refresh = 0;
};

struct ConfigChange
{
    bool changed = false;    // 三项里有不一样
    bool presence = false;   // Presence 变了
    bool count = false;      // Count 变了
    bool mode = false;       // 首选模式变了
    bool resetSeq = false;   // Presence 0 → 1：清掉已读的序号
    bool rebuild = false;    // Mode 变了：在场的槽全部离开后重建（EDID 要按新模式生成）
    bool want = false;       // 对账后整组要不要报
};

// reportedNow：现在整组报着没有。Presence 1 下改 Count / Mode 时保持现状（没报就不报），
// 只有 Presence 1 → 0 是整组到达。
inline ConfigChange DiffConfig(const VmonConfig& prev, const VmonConfig& next, bool reportedNow)
{
    ConfigChange c;
    c.presence = prev.presence != next.presence;
    c.count = prev.count != next.count;
    c.mode = prev.width != next.width || prev.height != next.height || prev.refresh != next.refresh;
    c.changed = c.presence || c.count || c.mode;
    if (!c.changed) { return c; }
    c.resetSeq = c.presence && prev.presence == kPresenceAlways && next.presence == kPresenceNoPhysical;
    c.rebuild = c.mode;
    c.want = (next.presence == kPresenceAlways) || reportedNow;
    return c;
}

// 读配置失败的记账：同一个返回码只写第一次，之后只计数；读成功后清零。
struct ReadFailWatch
{
    uint32_t status = 0;
    uint32_t count = 0;
    bool OnFailed(uint32_t s)
    {
        count++;
        if (count == 1 || s != status) { status = s; return true; }
        return false;
    }
    bool OnOk()
    {
        const bool had = count != 0;
        count = 0;
        status = 0;
        return had;
    }
};

// 定时器一次巡检的计划。读失败（不是"找不到"）时保持当前配置，只在第一次写原因；
// 读成功时给出差异：有差异 → 调用方按 change 对账并把代数加 1；没差异 → 什么都不做。
struct ConfigTickPlan
{
    bool logFailure = false;   // 写一行读失败原因
    bool changed = false;      // 写 VMON config 行并把代数加 1
    ConfigChange change;
};

inline ConfigTickPlan PlanConfigTick(const VmonConfig& cur, bool readOk, uint32_t status, const VmonConfig& next,
                                     bool reportedNow, ReadFailWatch& watch)
{
    ConfigTickPlan p;
    if (!readOk)
    {
        p.logFailure = watch.OnFailed(status);
        return p;                    // 保持当前配置：不改 cur，也不加代数
    }
    watch.OnOk();
    p.change = DiffConfig(cur, next, reportedNow);
    p.changed = p.change.changed;
    return p;
}

// ---- 状态机 ---------------------------------------------------------------------------------------------------------
enum class VmonAction
{
    None,
    Pending,    // 看到掩码 0 但只有一次：等下一次检测确认（到达去抖）
    Arrive,     // 整组到达：按 Count 补齐各槽（一组可以有多台）
    Depart,     // 整组离开：撤掉在场的槽（IddCxMonitorDeparture，对象作废）
};

// 0xE03 的轮询周期。端口 0 的 HPD 在查询时读一次，端口 1 取热插拔线程的连接态，一次往返约 1 ms。
static constexpr uint32_t kPollMs = 2000;

// 对账线程等本周期 0xE03 结果的上限。往返正常约 1 ms，首次要枚举 DXGI 也在几十 ms 内；
// 超过这个时间按"本周期没有新读数"处理，配置变化照样生效，不被 GPU 那一侧卡住。
static constexpr uint32_t kSampleWaitMs = 500;

// 定时器每周期派出的一项工作（对账、0xE03 采样）。同一项上一次还没完成就不再派，
// 避免线程池里堆积；超过两个周期写一行"仍在进行"，完成时再写一行用了多久，开发板据此看出卡在哪一项。
struct PollWork
{
    bool running = false;
    bool delayLogged = false;
    uint64_t sinceMs = 0;

    bool Begin(uint64_t nowMs)
    {
        if (running) { return false; }
        running = true;
        delayLogged = false;
        sinceMs = nowMs;
        return true;
    }
    // 返回这一次要不要写"仍在进行"（每次工作最多一行）
    bool LogDelay(uint64_t nowMs)
    {
        if (!running || delayLogged || nowMs < sinceMs || nowMs - sinceMs < 2 * kPollMs) { return false; }
        delayLogged = true;
        return true;
    }
    // 返回这次工作用了多久；没写过"仍在进行"时返回 0（不写完成行）
    uint64_t Complete(uint64_t nowMs)
    {
        const uint64_t took = (delayLogged && nowMs >= sinceMs) ? nowMs - sinceMs : 0;
        running = false;
        delayLogged = false;
        return took;
    }
    // 工作已停（WaitForThreadpoolWorkCallbacks 第二个参数为 TRUE 时，排队未开始的回调被取消、永远不调 Complete，
    // learn WaitForThreadpoolWorkCallbacks 的 fCancelPendingCallbacks）：回到初始状态，下次 Begin 才能再派。
    void Reset() { *this = PollWork{}; }
};

// 0xE03 读数从采样线程交给对账线程。一次读数只用一次；连续两次掩码 0 才到达的去抖要求两次读数
// 来自两次采样（定时器每周期一次，连接变化事件到达时另加一次），所以对账线程不自己补采。Presence 离开 1 时
// 作废之前的读数：切回 1 时不能拿几分钟前的掩码判断。
struct SampleHandoff
{
    uint32_t epoch = 0;        // Presence 每离开 1 一次加 1
    uint32_t startEpoch = 0;   // 正在进行的那次采样发起时的 epoch
    uint32_t resultEpoch = 0;  // 最近一次完成的采样发起时的 epoch
    uint32_t done = 0;         // 完成的采样数
    uint32_t used = 0;         // 对账取用到第几次

    void OnStart() { startEpoch = epoch; }
    void OnDone() { resultEpoch = startEpoch; done++; }
    bool Fresh() const { return done != used && resultEpoch == epoch; }
    bool Take()
    {
        if (!Fresh()) { return false; }
        used = done;
        return true;
    }
    void Invalidate()
    {
        epoch++;
        used = done;
    }
};

// 对账执行槽位计划时的退出闸。退出信号是设备上下文里的 D0 状态：设备离开 D0 时 OnD0Exit 的第一行置为
// exiting，早于它停定时器与等对账工作，此后对账不再开始新的 IddCx 显示器调用，正在做的那一步做完即返回。
// 单调：一次对账之内 D0 状态不会回到 in-d0（只有下一次 D0 进入才置回），所以 done 与 skipped 就是计划的
// 前后两段，日志里的计数直接说明停在第几步。被跳过的槽由 D0 退出不经 IddCx 清空：要离开的槽此时已标为
// 离开中，清槽时对它再发一次停止请求即可；要到达的槽保持空。D0 退出因此最多等正在进行的一步。
struct ReconcileExitGate
{
    uint32_t done = 0;      // 已执行的步数
    uint32_t skipped = 0;   // 见到退出之后没有执行的步数
    // 每一步之前调一次；返回这一步做不做。见到一次退出之后，后面的步都不做。
    bool Step(bool d0Exiting)
    {
        if (d0Exiting || skipped != 0) { skipped++; return false; }
        done++;
        return true;
    }
    bool Stopped() const { return skipped != 0; }
};

// 0xE03 的 ConnectedMask 位：bit0 第一个口、bit1 第二个口、bit2 Type-C 的 DP 输出。任一位置 1 = 那一处接着
// 显示器；判定只看整个掩码是不是 0，三处同等对待。
static constexpr uint32_t kPort0Bit = 1u;
static constexpr uint32_t kPort1Bit = 2u;
static constexpr uint32_t kDpBit = 4u;

// 虚拟显示器的现状与 0xE03 的读数。只在适配器初始化（OnAdapterReady）与定时器线程（VmonTick）里推进。
struct VmonState
{
    uint32_t presence = kPresenceDefault;
    uint32_t count = kCountDefault;   // 要报几台（初始化按 Count 填，之后由定时器的配置对账改）
    bool reported = false;      // 整组现在报着（指"按 Count 该报的这几台"，单台失败不改这个事实）
    bool haveSeq = false;       // 读到过一次序号
    uint32_t lastSeq = 0;       // 上次判断用的序号
    uint32_t lastMask = 0;      // 上次判断用的连接掩码（写日志用）
    bool pendingArrive = false; // 看到过一次掩码 0，等下一次检测确认（到达去抖）
    uint32_t failStatus = 0;    // 上一次失败的 0xE03 结果（0 = 上一次成功）
    uint32_t failCount = 0;     // 连续失败次数

    // 适配器初始化完成：Presence 0 立刻报一组。Presence 1（缺省）等第一次轮询，由连接掩码决定。
    VmonAction OnAdapterReady()
    {
        if (presence != kPresenceAlways || reported) { return VmonAction::None; }
        reported = true;
        return VmonAction::Arrive;
    }

    // 设备离开 D0：驱动已清空各槽（旧适配器下的显示器随之作废）。清掉"已报"、0xE03 的序号与待到达，
    // 下一次 OnAdapterReady（Presence 0）或轮询（Presence 1）按新适配器重新报一组。Presence 与 Count 是配置，保留。
    void OnD0Exit()
    {
        reported = false;
        haveSeq = false;
        lastSeq = 0;
        lastMask = 0;
        pendingArrive = false;
        failStatus = 0;
        failCount = 0;
    }

    // 每 kPollMs 一次（只对 Presence 1）。readOk = 0xE03 读成功；失败时保持上一次判断，不反复到达 / 离开。
    // evaluated：这次是否按序号判断过。序号不变 = 连接状态没变，不重算（开发板 0xE03 每次查询都读端口 0 的 HPD，
    // 序号只在掩码变化时加 1，见 docs/display/monitors/hotplug/）。
    // 到达去抖：看到一次掩码 0 只记"待到达"（回 Pending），下一次读到的仍是 0 才到达。离开不去抖，
    // 掩码非 0 立刻离开。Pixio 在系统关显示器后会把 HPD 拉低约 0.75 秒，一次轮询可能正好看到这一次。
    VmonAction OnPoll(bool readOk, uint32_t mask, uint32_t seq, bool* evaluated = nullptr)
    {
        if (evaluated != nullptr) { *evaluated = false; }
        if (presence != kPresenceNoPhysical) { return VmonAction::None; }
        // 读失败：保持上一次的判断。待到达也不取消——读失败没有提供"接上了显示器"的证据；
        // 下一次读到的掩码是 0 才算确认，是别的值就当那次短暂拉低作废。
        if (!readOk) { return VmonAction::None; }
        if (pendingArrive)
        {
            // 确认这一轮。序号可能没变：开发板序号只在掩码变化时加 1，连着两次读到 0 时序号是同一个，
            // 所以这里不看序号。
            if (evaluated != nullptr) { *evaluated = true; }
            lastSeq = seq;
            lastMask = mask;
            pendingArrive = false;
            if (mask != 0)
            {
                // 上一次是短暂拉低：作废，按正常路径判离开。
                if (!reported) { return VmonAction::None; }
                reported = false;
                return VmonAction::Depart;
            }
            // 配置对账可能已经把整组报上（ApplySlotPlan 之后 reported 置真），这次确认没有动作可做：
            // 不再回 Arrive，调用方也就不写那行"到达"。
            // 在这里判 reported、不在配置对账里清 pendingArrive：清掉之后序号没变，下一次会当成"连接状态没变"
            // 不再判断，want = false 的那次对账还会把本该来的到达丢掉。
            if (reported) { return VmonAction::None; }
            reported = true;
            return VmonAction::Arrive;
        }
        if (haveSeq && seq == lastSeq) { return VmonAction::None; }
        haveSeq = true;
        lastSeq = seq;
        lastMask = mask;
        if (evaluated != nullptr) { *evaluated = true; }
        if (mask == 0)
        {
            if (reported) { return VmonAction::None; }
            pendingArrive = true;
            return VmonAction::Pending;
        }
        if (!reported) { return VmonAction::None; }
        reported = false;
        return VmonAction::Depart;
    }

    // 0xE03 读失败：返回 true = 调用方写一行原因。同一个结果只写第一次，之后只计数。
    bool OnReadFailed(uint32_t status)
    {
        failCount++;
        if (failCount == 1 || status != failStatus)
        {
            failStatus = status;
            return true;
        }
        return false;
    }

    // 0xE03 读成功：返回此前连续失败的次数（0 = 一直正常），调用方据此写一行恢复日志。
    uint32_t OnReadOk()
    {
        const uint32_t n = failCount;
        failCount = 0;
        failStatus = 0;
        return n;
    }
};

// ---- 0xE03 用的适配器 LUID -------------------------------------------------------------
// GPU 设备重启后 GPU 以新 LUID 出现；开机时 GPU 可能晚于本驱动启动。0xE03 用的适配器单独记这一份，不动渲染
// 适配器的账本：轮询这条路径只改这里，渲染适配器的更换以交换链分配那条路径为准（那里已经处理）。
struct EscLuidValue
{
    uint32_t low = 0;
    uint32_t high = 0;
};

inline bool SameEscLuid(const EscLuidValue& a, const EscLuidValue& b)
{
    return a.low == b.low && a.high == b.high;
}

// 这次枚举的结果要不要写日志：找到但与上次不同（第一次找到时旧 LUID 为全 0）、找不到（同一个结果只写第一次）。
enum class EscAdapterLog
{
    None,
    Found,      // 调用方写 "VMON 0xE03 adapter <旧> -> <新>"
    NotFound,   // 调用方写 "VMON 0xE03 adapter not found"，同一个结果只写一次
};

struct EscAdapter
{
    bool found = false;           // 0xE03 现在用不用一个 LUID
    EscLuidValue luid = {};       // 用哪个
    bool notFoundLogged = false;  // 上一次"找不到"已经写过
    uint32_t notFoundCount = 0;   // 连续"找不到"的次数（日志只写第一次，之后只计数）
    uint32_t lastChannel = 0;     // 上一次 0xE03 的通道结果（0 = 通了）；非 0 说明这个 LUID 可能已经没了

    // 通道失败或从未找到时重新枚举。调用方每周期最多调一次，所以每个周期最多查一次 DXGI。
    bool ShouldRelookup() const { return !found || lastChannel != 0; }

    // bFound / Luid：本周期枚举的结果；pOld：旧 LUID（写 "->" 用，找不到时为最后一次用的那个）。
    // 找不到时清掉 found：那个 LUID 已经发不通 0xE03，不能再用。
    EscAdapterLog OnLookup(bool bFound, EscLuidValue Luid, EscLuidValue* pOld = nullptr)
    {
        if (pOld != nullptr) { *pOld = luid; }
        if (!bFound)
        {
            found = false;
            notFoundCount++;
            if (notFoundLogged) { return EscAdapterLog::None; }
            notFoundLogged = true;
            return EscAdapterLog::NotFound;
        }
        notFoundLogged = false;
        notFoundCount = 0;
        if (found && SameEscLuid(luid, Luid)) { return EscAdapterLog::None; }
        found = true;
        luid = Luid;
        return EscAdapterLog::Found;
    }
};

// 适配器初始化选完卡之后给 0xE03 的适配器定起点：初始化已经找到就预置成它，首次轮询不必重新枚举，
// 也就不写 "adapter <旧> -> <新>" 那行——那行是"晚找到"的信号，开发板判据按它认。没找到就留空，由第一次轮询按晚找到处理。
inline EscAdapter EscAdapterFromInit(bool bOurFound, EscLuidValue ours)
{
    EscAdapter e;
    e.found = bOurFound;
    if (bOurFound) { e.luid = ours; }
    return e;
}

// ---- GPU 侧连接变化通知（CPU 事件） ---------------------------------------------------------------------------------
// GPU 内核驱动在显示口接上或拔掉时给登记了 RKG_CPUEV_KIND_DISPLAY_CHANGE（0x10）的 CPU 事件对象置位一次
//（docs/kmd/uapi/cpu-event/）。采样线程按 0xE03 用的适配器建一个 D3DKMT 设备与带 SignalByKmd 的
// D3DDDI_CPU_NOTIFICATION 同步对象，用一个已知 Escape 报用途；通知线程等这条事件，到达时立即采一次 0xE03。
// 2 s 定时器仍然读配置、并在没有通知（系统没开 KMD_SIGNAL_CPU_EVENT、驱动版本旧、句柄打不开）或 GPU 设备重启
//（LUID 变了）时作后备采样。注册失败按 kNotifyRetryMs 重试，同一个失败只写第一次与恢复。
static constexpr uint32_t kNotifyRetryMs = 30000;
// Usage[0] 的这一位：driver/rk3588gpu_wddm.h 的 RKG_CPUEV_KIND_DISPLAY_CHANGE（0x10，显示口接上或拔掉）。
static constexpr uint32_t kCpuevKindDisplayChange = 0x10;

enum class NotifyWait
{
    Timer,      // 没有可用的通知：按 2 s 定时器采样
    Event,      // 已注册：事件到达即采样（定时器仍作后备）
};

inline const char* NotifyWaitName(NotifyWait w)
{
    switch (w)
    {
    case NotifyWait::Timer: return "2 s timer";
    case NotifyWait::Event: return "display change event (2 s timer as fallback)";
    }
    return "?";
}

struct VmonNotify
{
    bool registered = false;       // 通知对象已注册并且还可用
    bool tried = false;            // 至少试过一次（第一次不必等重试间隔）
    uint32_t failed = 0;           // 连续失败次数（日志只写第一次）
    uint32_t lastStatus = 0;       // 最近一次失败的状态码（例如 0xC000000D）
    uint64_t lastTryMs = 0;
    EscLuidValue luid = {};        // 注册时的适配器 LUID

    // 这一次要不要重建通知对象：已注册但 LUID 变了（GPU 设备重启）要；没注册过要；失败过的等重试间隔。
    bool ShouldTry(uint64_t nowMs, EscLuidValue Now) const
    {
        if (registered) { return !SameEscLuid(luid, Now); }
        if (!tried) { return true; }
        return nowMs >= lastTryMs && (nowMs - lastTryMs) >= kNotifyRetryMs;
    }
    void OnTried(uint64_t nowMs)
    {
        tried = true;
        lastTryMs = nowMs;
    }
    void OnRegistered(EscLuidValue Now)
    {
        registered = true;
        failed = 0;
        lastStatus = 0;
        luid = Now;
    }
    // 返回 true = 这一次失败要写一行（第一次失败或状态码变了）；之后同一结果只计数。
    bool OnFailed(uint32_t status)
    {
        const bool log = (failed == 0 || lastStatus != status);
        registered = false;
        failed++;
        lastStatus = status;
        return log;
    }
    void OnLost() { registered = false; }
    NotifyWait Wait() const { return registered ? NotifyWait::Event : NotifyWait::Timer; }
};

// ---- 0xE03 DISP_STATE 的请求与回包 ----------------------------------------------------------------------------------
// 布局与码值取自 driver/rk3588gpu_wddm.h：第 1 节的信封 rkgpu_esc_hdr（32 字节）、第 2 节码表的 DISP_STATE 一行
// （0xE03，入参 0、出参 200 字节）、第 16 节的 rkgpu_disp_state（ConnectedMask 在 16、ConnectedSeq 在 20）。契约头
// driver/rk3588gpu_wddm.h 有 4,567 行，这里只用到信封与 rkgpu_disp_state 的前 24 字节，不整份引入，只抄用到的常量与
// 这两段布局。下面七个常量与 EscHeader、DispStatePrefix 的 13 个字段偏移都由 tools/check-abi.ps1 与契约头核对：
// 常量按写法 static constexpr uint32_t 名 = 字面值; 读出，字段按出现次序与类型（只认 uint32_t、int32_t、uint64_t
// 标量）在 pack(8) 下算偏移。改名、改写法或增删字段时同步改那个脚本的对照表；字段换位或改宽会让那个脚本失败。
static constexpr uint32_t kEscDispState = 0xE03;
static constexpr uint32_t kEscMagic = 0x32474B52u;    // 'R','K','G','2'（小端）
static constexpr uint32_t kEscAbi = 5;                // 驱动同时受理 4，新请求按 5 发
static constexpr uint32_t kEscArgsOffset = 32;        // = sizeof(EscHeader)
static constexpr uint32_t kDispStateSize = 200;       // sizeof(rkgpu_disp_state)
// rkgpu_disp_state 的两版（RKGPU_DISP_STATE_VERSION_1、RKGPU_DISP_STATE_VERSION）大小与前缀字段相同，只有偏移 168 的
// Reserved[8] 含义不同。这里只读前缀，两版都认。
static constexpr uint32_t kDispStateVersion1 = 1;     // RKGPU_DISP_STATE_VERSION_1
static constexpr uint32_t kDispStateVersion = 2;      // RKGPU_DISP_STATE_VERSION
static constexpr uint32_t kEscBufferSize = kEscArgsOffset + kDispStateSize;   // 232，8 的倍数

#pragma pack(push, 8)
// 与 rkgpu_esc_hdr 同布局（字段名用驼峰，与本文件的风格一致）。
struct EscHeader
{
    uint32_t magic;
    uint32_t abi;
    uint32_t totalSize;
    uint32_t argsSize;
    int32_t status;
    uint32_t code;
    uint64_t userTag;
};
// rkgpu_disp_state 的前 24 字节：用到的两个字段都在这里。
struct DispStatePrefix
{
    uint32_t size;
    uint32_t version;
    uint32_t gpuDisplay;
    uint32_t portMask;
    uint32_t connectedMask;
    uint32_t connectedSeq;
};
#pragma pack(pop)

static_assert(sizeof(EscHeader) == kEscArgsOffset, "EscHeader must stay 32 bytes (rkgpu_esc_hdr)");
static_assert(sizeof(DispStatePrefix) == 24, "DispStatePrefix covers size..ConnectedSeq");
static_assert(kEscBufferSize % 8 == 0, "escape buffer must be 8-byte aligned in size");

// 填一块 0xE03 请求缓冲：第 0 段风格，入参 0 字节，出参从偏移 32 起。
inline void BuildDispStateRequest(void* buffer, uint32_t size)
{
    std::memset(buffer, 0, size);
    EscHeader h = {};
    h.magic = kEscMagic;
    h.abi = kEscAbi;
    h.totalSize = size;
    h.argsSize = 0;
    h.status = 0;
    h.code = kEscDispState;
    h.userTag = 0;
    std::memcpy(buffer, &h, sizeof(h));
}

struct DispStateReply
{
    bool ok = false;
    uint32_t mask = 0;       // ConnectedMask
    uint32_t seq = 0;        // ConnectedSeq
    int32_t inner = 0;       // 信封里的内核结果（非 0 = 驱动拒绝，原因在它）
    const char* why = "";    // ok = false 且 inner = 0 时的版面问题（英文，进日志）
};

// 解析 0xE03 的回包。通道（D3DKMTEscape 的返回值）由调用方看；这里只看信封与版面。
inline DispStateReply ParseDispStateReply(const void* buffer, uint32_t size)
{
    DispStateReply r;
    if (buffer == nullptr || size < kEscBufferSize) { r.why = "buffer smaller than 232 bytes"; return r; }
    EscHeader h = {};
    std::memcpy(&h, buffer, sizeof(h));
    if (h.magic != kEscMagic) { r.why = "envelope magic is not RKG2"; return r; }
    if (h.totalSize != size) { r.why = "envelope total_size does not match the buffer"; return r; }
    if (h.code != kEscDispState) { r.why = "envelope code is not 0xE03"; return r; }
    if (h.status != 0) { r.inner = h.status; return r; }            // 驱动拒绝：原样交给调用方写原因
    if (h.argsSize != kDispStateSize) { r.why = "out args_size is not 200"; return r; }
    DispStatePrefix p = {};
    std::memcpy(&p, static_cast<const uint8_t*>(buffer) + kEscArgsOffset, sizeof(p));
    if (p.size != kDispStateSize) { r.why = "disp_state Size is not 200"; return r; }
    if (p.version != kDispStateVersion && p.version != kDispStateVersion1) {
        r.why = "disp_state Version is not 1 or 2";
        return r;
    }
    r.ok = true;
    r.mask = p.connectedMask;
    r.seq = p.connectedSeq;
    return r;
}

}  // namespace rkidd
