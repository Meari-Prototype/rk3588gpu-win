// idd_swapchain_policy.h：交换链由谁删、让取帧线程停下的一方能不能等它退出。
// 纯函数与一个原子裁决，无 Windows 依赖；PC 单测 idd/test/idd_swapchain_test.cpp 直接 include。
// 依据（开发板实测的转储与日志，详见 docs/virtual-display/driver/swapchain/README.md 的"交换链的拆除"）：
//   - ASSIGN 回调期间 IddCx 持这台显示器的临界区；WdfObjectDelete(交换链) 在 IddCx 的清理里要进同一个临界区。
//   - UNASSIGN 回调不持这个临界区；回调返回前句柄仍归本驱动（IddSampleDriver 在回调里等线程删链）。
//   - IddCxMonitorDeparture 先在调用线程上同步调 UNASSIGN，再进临界区回收这台的交换链，然后删显示器对象，
//     本驱动的清理回调在它里面运行。回收后旧句柄指向已释放、会被下一条交换链重用的内存。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-DRV-SWAP
#pragma once
#include <atomic>
#include <cstdint>

namespace rkidd
{

// 谁让取帧线程停下。线程自己出错退出（SetDevice、取帧、交还失败）时没有停止方。
enum class StopBy : uint8_t
{
    None = 0,
    Unassign,   // UNASSIGN 回调：系统收回交换链（含 IddCxMonitorDeparture 里同步调的那一次）
    Reassign,   // 同一台的新 ASSIGN 回调
    Depart,     // 本驱动让这台离开：对账线程，在调 IddCxMonitorDeparture 之前
    Cleanup,    // 显示器对象的清理回调：在 IddCxMonitorDeparture 或设备拆除里
};

inline const char* StopByName(StopBy by)
{
    switch (by)
    {
    case StopBy::None: return "none";
    case StopBy::Unassign: return "unassign";
    case StopBy::Reassign: return "reassign";
    case StopBy::Depart: return "depart";
    case StopBy::Cleanup: return "cleanup";
    }
    return "?";
}

// 取帧线程退出时要不要自己删交换链。只有两种情形句柄确定仍归本驱动：
//   - 没有停止方：线程自己出错退出。删掉促使系统重派（IddSampleDriver 同法）。
//   - 停止方是 UNASSIGN：回调在等本线程退出，回调返回前句柄有效（IddSampleDriver 同法）。
// 新 ASSIGN、显示器离开、清理回调让线程停下时，交换链由 IddCx 回收。线程再删，删的是已释放的内存或
// 别的显示器新派的交换链（开发板实测：-Count 1 时两次出现停止响应与访问违例）。
inline bool ThreadDeletesSwapChain(StopBy by) { return by == StopBy::None || by == StopBy::Unassign; }

// 停止方能不能等线程退出。等的一方不能持有线程删链时要进的 IddCx 显示器临界区：
//   - ASSIGN 回调持这个临界区，清理回调在 IddCx 的离开流程里。两者不等，把线程交给设备上下文，在回调外等。
//   - UNASSIGN 回调不持临界区，而且必须等：线程可能正在删链，回调返回后句柄就不归本驱动了。
//   - 对账线程在调 IddCxMonitorDeparture 之前等，这时不在任何 IddCx 调用里。
inline bool StopperWaits(StopBy by) { return by == StopBy::Unassign || by == StopBy::Depart; }

// ASSIGN 收到交换链时要不要起取帧线程。这台已在离开（本驱动已决定调 IddCxMonitorDeparture）时不起线程、
// 不删交换链，回 STATUS_SUCCESS，交换链留给 IddCxMonitorDeparture 回收。不回 ABANDON：这条交换链没有出错，
// 回 ABANDON 会计入渲染失败恢复的放弃次数（idd_render_policy.h 的 RecoveryPolicy）。
inline bool AcceptSwapChain(bool monitorRetired) { return !monitorRetired; }

// 线程与停止方对"交换链由谁处置"的一次性裁决：谁先到谁定，之后不再改。
// 线程在退出路径上调一次 Settle；停止方各调一次 Stop。两边都拿到同一个结果：第一个停止方，
// 或 None（线程先到，由线程删）。
class SwapChainClaim
{
public:
    // 停止方调用。返回第一个停止方（可能就是 by）；返回 None 表示线程已先认领删除。
    StopBy Stop(StopBy by)
    {
        uint8_t expected = kOpen;
        if (m_State.compare_exchange_strong(expected, (uint8_t)(kStopped | (uint8_t)by))) { return by; }
        return Decode(expected);
    }
    // 线程退出时调用。没有停止方时认领删除并返回 None；否则返回第一个停止方。
    StopBy Settle()
    {
        uint8_t expected = kOpen;
        if (m_State.compare_exchange_strong(expected, kThread)) { return StopBy::None; }
        return Decode(expected);
    }
    // 已有停止方（线程先认领删除时为 false：它已在退出路径上，不再看停止请求）。
    bool StopRequested() const { return (m_State.load() & kStopped) != 0; }

private:
    static constexpr uint8_t kOpen = 0;
    static constexpr uint8_t kThread = 1;
    static constexpr uint8_t kStopped = 0x10;
    static StopBy Decode(uint8_t v) { return (v & kStopped) ? (StopBy)(v & 0x0f) : StopBy::None; }
    std::atomic<uint8_t> m_State{kOpen};
};

}
