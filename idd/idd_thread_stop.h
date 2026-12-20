// idd_thread_stop.h：交换链处理线程的停止请求。只依赖 Win32 事件，PC 单测 idd/test 直接 include。
// 停止请求不用自动复位的事件：自动复位事件被哪一次等待先消耗，后面的等待就看不到；等待表里帧事件排在前面，
// 两者同时置位时先返回帧事件。显示器离开要 join 处理线程，停止请求必须一直可见、且优先于帧。
// 停止请求带上停止方，并与线程的"自己删交换链"做一次性裁决（rkidd::SwapChainClaim），
// 决定交换链由谁删。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-DRV-SWAP
#pragma once
#include <windows.h>
#include "idd_swapchain_policy.h"

namespace rkidd
{
class ThreadStop
{
public:
    // 手动复位：置位后一直保持，任何一次等待都能看到。
    ThreadStop() : m_Event(CreateEvent(nullptr, TRUE, FALSE, nullptr)) {}
    ~ThreadStop() { if (m_Event) { CloseHandle(m_Event); } }
    ThreadStop(const ThreadStop&) = delete;
    ThreadStop& operator=(const ThreadStop&) = delete;

    // 可重复调用。先裁决再置事件，等待返回后读 Requested 一定看得到。
    // 返回第一个停止方；返回 None 表示线程已先认领删除交换链。
    StopBy Request(StopBy by)
    {
        const StopBy first = m_Claim.Stop(by);
        if (m_Event) { SetEvent(m_Event); }
        return first;
    }
    bool Requested() const { return m_Claim.StopRequested(); }
    // 线程退出路径上调一次：返回 None = 线程自己删交换链；否则是第一个停止方。
    StopBy Settle() { return m_Claim.Settle(); }
    HANDLE Event() const { return m_Event; }
    // 返回 WAIT_OBJECT_0 = 停止，WAIT_OBJECT_0 + 1 = 帧就绪，WAIT_TIMEOUT = 超时。
    DWORD WaitForFrame(HANDLE frame, DWORD timeout) const
    {
        // 两个事件同时置位时 WaitForMultipleObjects 返回下标小的那个：停止放第一位，连续有帧也不会饿死停止请求。
        const HANDLE events[] = { m_Event, frame };
        return WaitForMultipleObjects(2, events, FALSE, timeout);
    }

private:
    HANDLE m_Event;
    SwapChainClaim m_Claim;
};
}
