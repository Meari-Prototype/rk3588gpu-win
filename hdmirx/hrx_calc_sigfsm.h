// hrx_calc_sigfsm.h：信号状态机、线程的一轮处理、退出与收尾序列、锁定后的比较与提交、驱动计数与调试开关。
// 文档：HRX-CAP-CTRL-SIG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。先包含 hrx_regs.h 与所依赖的子头，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"
#include "hrx_calc_sig.h"

// ---- 信号状态机：状态与转换（HRX-CAP-CTRL-SIG）----
// 纯函数：输入是一次判定的读数与计数，输出是动作列表、下一状态、下一次等待的毫秒数与
// 未锁定的原因。逐行对应 [HRX-CAP-CTRL-SIG] 的"
// 信号状态机"一节的"状态转换"表。本单只算不执行，动作按次序列出，由信号线程执行。

// 状态机的三个状态。
#define HRX_SIG_STATE_IDLE   0u  // 没有信号：等 5V
#define HRX_SIG_STATE_WAIT   1u  // 有 5V：等锁定
#define HRX_SIG_STATE_LOCKED 2u  // 已锁定：看信号变化

// 三个状态的轮询周期（[HRX-CAP-CTRL] 的"状态转换"表的各行）。
// ---- 诊断 replug（重插调查）----
// 撤销 HPD 至少 143 ms 再置位（registers.md:153：100 ms 的 HDMI 规范等待 + 43 ms 内部延时）。
// 低电平毫秒数由请求给出，小于 143 按 143 记；上限防一次请求把诊断 handler 拖过等线程的时限。
#define HRX_REPLUG_LOW_MIN_MS     143u
#define HRX_REPLUG_LOW_MAX_MS     2000u
// 置位到就绪的判据预算：维护者定的就绪预算 3000 ms（[HRX-CAP-CTRL] 的"启动到就绪"）。
#define HRX_REPLUG_READY_BUDGET_MS 3000u
// 诊断 handler 等完成事件的上限：低电平（至多 2000 ms）+ 写 EDID 与两遍回读 + 3000 ms 就绪预算，
// 再留 1000 ms 余量。等不到时 handler 返回超时原因并读 shared 时刻（ReadyMs 为 0）。
#define HRX_REPLUG_WAIT_MS        (HRX_REPLUG_LOW_MAX_MS + 1000u + HRX_REPLUG_READY_BUDGET_MS)

// 请求被接受的判定（纯函数，hosttest 用来核对 pending/拒绝各分支）：
//   Manage = HdmiRxEnable（1 = 信号线程在管接收控制器）、ThreadRunning = 线程正在运行、Pending = 已有请求。
// 返回 0 = 接受；1 = 开关为 0（没有信号线程，replug 拒绝并写原因）；2 = 开关为 1 但线程没有运行；
// 3 = 另一个 replug 还在进行（STATUS_DEVICE_BUSY）。
#define HRX_REPLUG_ACCEPT_OK      0u
#define HRX_REPLUG_ACCEPT_OFF     1u
#define HRX_REPLUG_ACCEPT_NO_THREAD 2u
#define HRX_REPLUG_ACCEPT_BUSY    3u
static __inline uint32_t HrxReplugAccept(uint32_t Manage, uint32_t ThreadRunning, uint32_t Pending)
{
    if (Manage == 0u) {
        return HRX_REPLUG_ACCEPT_OFF;
    }
    if (ThreadRunning == 0u) {
        return HRX_REPLUG_ACCEPT_NO_THREAD;
    }
    if (Pending != 0u) {
        return HRX_REPLUG_ACCEPT_BUSY;
    }
    return HRX_REPLUG_ACCEPT_OK;
}

// 请求给出的低电平毫秒数规整：小于 143 按 143，大于上限按上限（0 也按 143）。
static __inline uint32_t HrxReplugLowMs(uint32_t Requested)
{
    if (Requested < HRX_REPLUG_LOW_MIN_MS) {
        return HRX_REPLUG_LOW_MIN_MS;
    }
    if (Requested > HRX_REPLUG_LOW_MAX_MS) {
        return HRX_REPLUG_LOW_MAX_MS;
    }
    return Requested;
}

// 置位到就绪的判断（纯函数）：0 = 在预算内就绪；1 = 等到超时仍没有就绪（ReadyMs 为 0）；
// 2 = 就绪了但超过预算。AssertMs 为 0（还没置位）按超时处理。
#define HRX_REPLUG_READY_IN_BUDGET 0u
#define HRX_REPLUG_READY_TIMEOUT   1u
#define HRX_REPLUG_READY_LATE      2u
static __inline uint32_t HrxReplugReadiness(uint32_t AssertMs, uint32_t ReadyMs, uint32_t BudgetMs)
{
    uint32_t Delta;

    if (AssertMs == 0u || ReadyMs == 0u || ReadyMs < AssertMs) {
        return HRX_REPLUG_READY_TIMEOUT;
    }
    Delta = ReadyMs - AssertMs;
    return (Delta <= BudgetMs) ? HRX_REPLUG_READY_IN_BUDGET : HRX_REPLUG_READY_LATE;
}

// 旧的一次 replug Run/Track 是否还属于当前登记：seq 相同才允许写 shared 与置完成事件。
// handler 超时后登记新请求（Seq+1）时，旧 Run 的序号与当前不同，必须丢弃。
static __inline uint32_t HrxReplugSeqMatches(uint32_t RunSeq, uint32_t CurrentSeq)
{
    return (RunSeq == CurrentSeq) ? 1u : 0u;
}

// 信号源是否跟随了这次 HPD 脉冲（纯函数，判据的三分支）：
//   0 = 跟随（失锁、重锁与代号前进都有）；1 = 信号源对 HPD 无反应（没有失锁，判 SKIP）；
//   2 = 失锁后没有重锁（信号源改了配置却没送回可锁的信号，判 SKIP 并写原因）；
//   3 = 信号源跟随了而驱动没跟上（重锁后没有就绪或代号没前进，判 FAIL）。
#define HRX_REPLUG_FOLLOWED      0u
#define HRX_REPLUG_IGNORED_HPD   1u
#define HRX_REPLUG_IGNORED_RELOCK 2u
#define HRX_REPLUG_DRIVER_LAG    3u
static __inline uint32_t HrxReplugFollow(uint32_t LostMs, uint32_t RelockMs, uint32_t ReadyMs,
                                         uint32_t GenerationBefore, uint32_t GenerationAfter)
{
    if (LostMs == 0u) {
        return HRX_REPLUG_IGNORED_HPD;
    }
    if (RelockMs == 0u) {
        return HRX_REPLUG_IGNORED_RELOCK;
    }
    if (ReadyMs == 0u) {
        return HRX_REPLUG_DRIVER_LAG;
    }
    if (GenerationAfter <= GenerationBefore) {
        return HRX_REPLUG_DRIVER_LAG;
    }
    return HRX_REPLUG_FOLLOWED;
}

#define HRX_SIG_IDLE_POLL_MS   100u // 每 100 ms 做一次 5V 去抖
#define HRX_SIG_WAIT_POLL_MS   10u  // 每 10 ms 判定三个锁定条件
#define HRX_SIG_LOCKED_POLL_MS 20u  // 每 20 ms 读信号变化的状态位

// 等待锁定的上限：4620 ms。算式见 [HRX-CAP-CTRL] 的"状态转换"一节：厂商驱动一次循环的实际耗时
// 由 5V 采样决定——最多 10 次 usleep_range(1000, 1100)，计数到 7 次即提前退出，5V 在时
// 是 7 次采样即 7.0～7.7 ms；厂商的循环上限是 600 次。340 次 × 7.0 ms = 2380 ms，
// 600 次 × 7.0 ms = 4200 ms，600 次 × 7.7 ms = 4620 ms。每次循环的实际耗时是一个区间，
// 上限要"不短于厂商的 600 次"就得覆盖整个区间，因此取上界 4620 ms：按每次 7.0 ms 算，
// 4200 ms 内只完成约 545 次，比 600 次少约 9%。厂商每 300 次还要重做一次 PHY 配置，
// 真正放弃的时刻晚于 4620 ms。开发板上那次读数"i:340"是达到稳定计数时 break 的 i，
// 实际运行了 340 次，约 2380 ms。
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:82]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:83]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:647-666]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1776]
#define HRX_SIG_LOCK_TIMEOUT_MS 4620u

// 失败后的重试间隔：前 4 次失败 200 ms，第 5 次起每 1 秒（[HRX-CAP-CTRL] 的"状态转换"表）。
#define HRX_SIG_RETRY_MS           200u
#define HRX_SIG_RETRY_BACKOFF_MS   1000u
#define HRX_SIG_FAIL_BACKOFF_COUNT 5u

// 合理性检查的重读：每 10 ms 重读，最多 20 次；第 10 次重读时翻转同步极性的覆盖。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:481-493]
#define HRX_SIG_TIMING_RETRY_MAX  20u
#define HRX_SIG_TIMING_FLIP_RETRY 10u

// 信号变化后重新初始化前的等待与进入锁定序列里的等待同为 50 ms，由 HRX_SIG_ACT_DELAY_50MS
// 这一个动作表示。

// 状态机的动作。动作按 HRX_SIG_OUTPUT.Action 里的次序执行。
#define HRX_SIG_ACT_INIT_SUBMODULE     0u  // 子模块初始化
#define HRX_SIG_ACT_POWER_PROVIDED     1u  // POWERPROVIDED 置 1
#define HRX_SIG_ACT_PHY_CONFIG         2u  // PHY 配置
#define HRX_SIG_ACT_UNPLUG             3u  // 按拔出处理：POWERPROVIDED 清 0、PHY 进入关闭
#define HRX_SIG_ACT_DATAPATH_RESET     4u  // 写 DATAPATH_SWRESETREQ
#define HRX_SIG_ACT_WAIT_AVI_INFOFRAME 5u  // 等 AVI 信息帧，最多 300 ms
#define HRX_SIG_ACT_DELAY_50MS         6u  // 等 50 ms：进入锁定序列与信号变化后重新初始化都用它
#define HRX_SIG_ACT_DECODE_TIMING      7u  // 识别时序与色彩格式
#define HRX_SIG_ACT_REREAD_TIMING      8u  // 合理性检查不通过：每 10 ms 重读
#define HRX_SIG_ACT_FLIP_SYNC_POLARITY 9u  // 第 10 次重读时翻转同步极性的覆盖
#define HRX_SIG_ACT_CLEAR_SIGNAL       10u // 信号描述置为"无信号"，代号加 1
#define HRX_SIG_ACT_STOP_DMA           11u // 通知帧写入与缓冲停止 DMA
#define HRX_SIG_ACT_RESET_AXI          12u // 复位 axi
#define HRX_SIG_ACT_SET_TMDS_RATIO     13u // 按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO
#define HRX_SIG_ACT_LOG_REASON         14u // 写未锁定的原因（连续失败里只写第一次）
// HPD 的两个动作接在上面之后，已有的编号不改：置 HPD 与撤销 HPD 是两类不同的事，
// 编号只用于动作列表，不表示执行次序。
#define HRX_SIG_ACT_SET_HPD            15u // 置 HPD：补足 143 ms 后写 CORE_CONFIG
#define HRX_SIG_ACT_CLEAR_HPD          16u // 撤销 HPD：HPDLOW 置 1、CORE_CONFIG 写 0

// 一次转换里最多的动作数：信号变化那一行有 7 个（停止 DMA、复位 axi、清信号描述、等 50 ms、
// 子模块初始化、POWERPROVIDED 置 1、PHY 配置）；去抖后没有 5V 的两行与等待锁定失败的那一行
// 各有 3 个（按拔出处理、撤销 HPD、清信号描述；等待锁定失败那一行是按拔出处理、撤销 HPD、
// 写原因）；合理性检查那一行最多 5 个（写 DATAPATH_SWRESETREQ、等 AVI 信息帧、等 50 ms、
// 识别时序、重读时序）。最长的那一行是 7 个，容量 8 够用。
#define HRX_SIG_ACT_MAX 8u

// 一次状态机判定的输入。
typedef struct {
    uint32_t State;            // 当前状态（HRX_SIG_STATE_*）
    uint32_t FiveV;            // 去抖后的 5V：1 = 有 5V
    uint32_t LockTmdsValid;    // MAINUNIT_STATUS bit1：TMDS 数据稳定
    uint32_t LockDma;          // DMA_STATUS10 bit3：DMA 一侧已锁定
    uint32_t LockTmdsClock;    // CMU_STATUS bit4：TMDS 时钟已锁定
    uint32_t SignalChanged;    // 信号变化的状态位：1 = 有变化
    uint32_t TimingValid;      // 时序合理性：1 = 通过
    uint32_t ElapsedMs;        // 进入当前状态以来已过的毫秒数
    uint32_t FailCount;        // 连续失败次数
    uint32_t TimingRetry;      // 合理性检查已重读的次数（属于一次锁定尝试）
    uint32_t ScdcRatioChanged; // SCDC_INT_STATUS bit2 置位
    const HRX_SIGNAL *Sig;     // 本次解码的信号描述；合理性检查不通过时用它算不通过的是哪一条
} HRX_SIG_INPUT;

// 一次状态机判定的输出。
typedef struct {
    uint32_t Action[HRX_SIG_ACT_MAX];  // 动作列表，按执行次序
    uint32_t ActionCount;               // 动作个数
    uint32_t NextState;                 // 下一状态
    uint32_t NextWaitMs;                // 下一次等待的毫秒数
    uint32_t Reason;                    // 未锁定的原因（HRX_SIG_REASON_*）
    uint32_t FailCount;                 // 更新后的连续失败次数
    uint32_t TimingRetry;               // 更新后的合理性检查重读次数
} HRX_SIG_OUTPUT;

// 等待锁定失败后的处理：按拔出处理（POWERPROVIDED 清 0、PHY 进入关闭）并撤销 HPD，连续失败
// 次数加 1；只在第一次写未锁定的原因，之后只计数；重试间隔按失败次数取：前 4 次 200 ms，
// 第 5 次起每 1 秒。
// 撤销 HPD 的理由：厂商驱动的 hdmirx_plugin 等锁定失败时调 hdmirx_plugout，而 plugout 里撤销
// HPD（POWERPROVIDED 清 0、关中断后 hdmirx_hpd_ctrl 写 0），随后 1000 ms 后重试
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3441-3448]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3455-3461]。
// 本模块的"按拔出处理"与厂商的 plugout 对应，因此同样撤销 HPD。
static __inline void HrxSignalWaitFailed(const HRX_SIG_INPUT *In, HRX_SIG_OUTPUT *Out, uint32_t Reason)
{
    Out->Action[Out->ActionCount] = HRX_SIG_ACT_UNPLUG;
    Out->ActionCount++;
    Out->Action[Out->ActionCount] = HRX_SIG_ACT_CLEAR_HPD;
    Out->ActionCount++;
    if (In->FailCount == 0u) {
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_LOG_REASON;
        Out->ActionCount++;
    }
    Out->Reason = Reason;
    Out->FailCount = In->FailCount + 1u;
    Out->TimingRetry = 0u;
    Out->NextState = HRX_SIG_STATE_IDLE;
    Out->NextWaitMs = (Out->FailCount >= HRX_SIG_FAIL_BACKOFF_COUNT) ?
                      HRX_SIG_RETRY_BACKOFF_MS : HRX_SIG_RETRY_MS;
}

// 子模块初始化与 PHY 配置失败后的处理：动作列表整份换成"等待锁定失败"的处理（按拔出处理、
// 撤销 HPD、只在第一次写未锁定的原因），连续失败次数与重试间隔同 HrxSignalWaitFailed，转
// IDLE；调用方用换过的动作列表重新执行这一轮，已经执行过的动作不撤回。
// 不转 WAIT 等锁定：本模块的 PHY 步骤表在某一步失败时停在失败步，其后的步骤（清 PHY_PDDQ、
// 清 HDMI_DISABLE 等）没有执行，接收器不会锁定，等满上限只是把一次失败拖长到 4620 ms。
// 撤销 HPD 的理由同 HrxSignalWaitFailed：厂商驱动等锁定失败时同样调 hdmirx_plugout，那一步
// 撤销 HPD [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3441-3448]。
static __inline void HrxSignalPhyFailed(const HRX_SIG_INPUT *In, HRX_SIG_OUTPUT *Out)
{
    Out->ActionCount = 0u;
    HrxSignalWaitFailed(In, Out, HRX_SIG_REASON_PHY);
}

// 状态机的一次转换。逐行对应 [HRX-CAP-CTRL] 的"状态转换"表：
// - IDLE 去抖后有 5V：置 HPD、子模块初始化、POWERPROVIDED 置 1、PHY 配置，转 WAIT。
//   置 HPD 在最前（信号源先看到 HPD 才会读 EDID、才会送信号），置位前补足 143 ms。
// - WAIT 每 10 ms 判定三个锁定条件：全部满足则写 DATAPATH_SWRESETREQ、等 AVI 信息帧、
//   等 50 ms、识别时序与色彩格式；合理转 LOCKED，不合理则每 10 ms 重读，最多 20 次，
//   第 10 次重读时翻转同步极性的覆盖，20 次仍不通过按未锁定处理（同样按拔出处理并撤销 HPD）。
// - WAIT 等待超过上限：按拔出处理并撤销 HPD，200 ms 后重试，连续 5 次失败后每 1 秒重试，
//   只写第一次的原因，转 IDLE。
// - WAIT、LOCKED 去抖后没有 5V：按拔出处理、撤销 HPD、信号描述置为"无信号"、代号加 1，
//   转 IDLE。
// - LOCKED 读到信号变化或锁定条件消失：不动 HPD，通知帧写入与缓冲停止 DMA、复位 axi、
//   信号描述置为"无信号"、代号加 1，50 ms 后重新初始化，转 WAIT。理由：信号源还接着，
//   厂商的信号变化处理先判 5V 在不在——在就走 hdmirx_plugin（重新置 HPD、等锁定），
//   不在才走 hdmirx_plugout（撤销 HPD）
//   [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3498-3509]；
//   源拔掉的情形由"去抖后没有 5V"那一行覆盖。
// - LOCKED 的 SCDC_INT_STATUS bit2 置位：按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO，
//   仍是 LOCKED。
// 合理性检查的重读次数属于一次锁定尝试：进入等待（IDLE 去抖后有 5V、信号变化后重新初始化）、
// 锁定成功、5V 消失与一次尝试失败时清零，下一次尝试重新从 0 计，第 10 次翻转同步极性的
// 机会每次尝试都有。
// 未锁定的原因在输出里分开给出：合理性检查不通过时用 HrxSignalTimingReason 取到具体的
// 一条规则，线程据此写出是哪一条不合格与对应的读数。
static __inline void HrxSignalTransition(const HRX_SIG_INPUT *In, HRX_SIG_OUTPUT *Out)
{
    uint32_t LockAll;
    uint32_t Retry;

    Out->ActionCount = 0;
    Out->Reason = HRX_SIG_REASON_NONE;
    Out->FailCount = In->FailCount;
    Out->TimingRetry = In->TimingRetry;
    Out->NextState = In->State;
    Out->NextWaitMs = HRX_SIG_IDLE_POLL_MS;

    LockAll = (In->LockTmdsValid && In->LockDma && In->LockTmdsClock) ? 1u : 0u;

    if (In->State == HRX_SIG_STATE_WAIT) {
        if (!In->FiveV) {
            // 去抖后没有 5V：按拔出处理，撤销 HPD，信号描述置为"无信号"、代号加 1。
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_UNPLUG;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_CLEAR_HPD;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_CLEAR_SIGNAL;
            Out->ActionCount++;
            Out->Reason = HRX_SIG_REASON_NO_5V;
            Out->FailCount = 0;
            Out->TimingRetry = 0;
            Out->NextState = HRX_SIG_STATE_IDLE;
            Out->NextWaitMs = HRX_SIG_IDLE_POLL_MS;
            return;
        }
        if (!LockAll) {
            // 三个锁定条件没有同时满足：继续等；等到上限就是一次失败。
            Out->Reason = HRX_SIG_REASON_LOCK;
            if (In->ElapsedMs >= HRX_SIG_LOCK_TIMEOUT_MS) {
                HrxSignalWaitFailed(In, Out, HRX_SIG_REASON_TIMEOUT);
                return;
            }
            Out->NextState = HRX_SIG_STATE_WAIT;
            Out->NextWaitMs = HRX_SIG_WAIT_POLL_MS;
            return;
        }
        if (In->TimingValid) {
            // 三个条件都满足且时序合理：走进入锁定的序列，转 LOCKED。
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_DATAPATH_RESET;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_DELAY_50MS;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_DECODE_TIMING;
            Out->ActionCount++;
            Out->FailCount = 0;
            Out->TimingRetry = 0;
            Out->NextState = HRX_SIG_STATE_LOCKED;
            Out->NextWaitMs = HRX_SIG_LOCKED_POLL_MS;
            return;
        }
        // 合理性检查不通过：算出是哪一条规则不通过，再决定重读还是按未锁定处理。
        Out->Reason = (In->Sig != NULL) ?
                      HrxSignalTimingReason(In->Sig) : HRX_SIG_REASON_TIMING;
        Retry = In->TimingRetry + 1u;
        if (Retry > HRX_SIG_TIMING_RETRY_MAX) {
            // 20 次重读仍不通过：按未锁定处理。
            HrxSignalWaitFailed(In, Out, Out->Reason);
            return;
        }
        if (In->TimingRetry == 0u) {
            // 第一次判定就不合理：整个进入锁定的序列走一遍，之后只重读时序。
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_DATAPATH_RESET;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_WAIT_AVI_INFOFRAME;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_DELAY_50MS;
            Out->ActionCount++;
        }
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_DECODE_TIMING;
        Out->ActionCount++;
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_REREAD_TIMING;
        Out->ActionCount++;
        if (Retry == HRX_SIG_TIMING_FLIP_RETRY) {
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_FLIP_SYNC_POLARITY;
            Out->ActionCount++;
        }
        Out->TimingRetry = Retry;
        Out->NextState = HRX_SIG_STATE_WAIT;
        Out->NextWaitMs = HRX_SIG_WAIT_POLL_MS;
        return;
    }

    if (In->State == HRX_SIG_STATE_LOCKED) {
        if (!In->FiveV) {
            // 去抖后没有 5V：按拔出处理，撤销 HPD，信号描述置为"无信号"、代号加 1。
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_UNPLUG;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_CLEAR_HPD;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_CLEAR_SIGNAL;
            Out->ActionCount++;
            Out->Reason = HRX_SIG_REASON_NO_5V;
            Out->FailCount = 0;
            Out->TimingRetry = 0;
            Out->NextState = HRX_SIG_STATE_IDLE;
            Out->NextWaitMs = HRX_SIG_IDLE_POLL_MS;
            return;
        }
        if (In->SignalChanged || !LockAll) {
            // 信号变化或锁定条件消失：停止 DMA、复位 axi、清信号描述，50 ms 后重新初始化。
            // HPD 不动：信号源还接着，厂商的信号变化路径是重新置位（hdmirx_plugin），不是
            // 拔下（hdmirx_plugout）；源拔掉的情形由"去抖后没有 5V"那一行处理。
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_STOP_DMA;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_RESET_AXI;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_CLEAR_SIGNAL;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_DELAY_50MS;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_INIT_SUBMODULE;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_POWER_PROVIDED;
            Out->ActionCount++;
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_PHY_CONFIG;
            Out->ActionCount++;
            Out->Reason = HRX_SIG_REASON_SIGNAL_CHANGED;
            Out->FailCount = 0;
            Out->TimingRetry = 0;
            Out->NextState = HRX_SIG_STATE_WAIT;
            Out->NextWaitMs = HRX_SIG_WAIT_POLL_MS;
            return;
        }
        if (In->ScdcRatioChanged) {
            Out->Action[Out->ActionCount] = HRX_SIG_ACT_SET_TMDS_RATIO;
            Out->ActionCount++;
        }
        Out->NextState = HRX_SIG_STATE_LOCKED;
        Out->NextWaitMs = HRX_SIG_LOCKED_POLL_MS;
        return;
    }

    // IDLE：去抖后有 5V 就置 HPD 并初始化，转 WAIT，否则继续等 5V。
    // 置 HPD 排在最前：信号源先看到 HPD 才会读 EDID、才会送信号。
    if (In->FiveV) {
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_SET_HPD;
        Out->ActionCount++;
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_INIT_SUBMODULE;
        Out->ActionCount++;
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_POWER_PROVIDED;
        Out->ActionCount++;
        Out->Action[Out->ActionCount] = HRX_SIG_ACT_PHY_CONFIG;
        Out->ActionCount++;
        Out->TimingRetry = 0;
        Out->NextState = HRX_SIG_STATE_WAIT;
        Out->NextWaitMs = HRX_SIG_WAIT_POLL_MS;
    } else {
        Out->NextState = HRX_SIG_STATE_IDLE;
        Out->NextWaitMs = HRX_SIG_IDLE_POLL_MS;
    }
}

// ---- 信号状态机：线程的一轮处理（HRX-CAP-CTRL-SIG）----
// 线程每一轮的处理结果：要执行的动作、是否推进状态、下一次等待的毫秒数与跳过的原因。
// 单飞闸被诊断操作占着时跳过这一轮的动作：状态与两个计数不变，下一个周期重新判定；
// 收到退出请求时不再执行动作。两者都不等闸——闸是 try-lock（hrx_diag.c 的说明）。

// 跳过的原因。
#define HRX_SIG_SKIP_NONE 0u  // 正常执行
#define HRX_SIG_SKIP_GATE 1u  // 单飞闸被占：跳过这一轮的动作
#define HRX_SIG_SKIP_EXIT 2u  // 收到退出请求：不再执行动作

// 一轮的处理结果。
typedef struct {
    uint32_t Action[HRX_SIG_ACT_MAX];  // 要执行的动作，按次序
    uint32_t ActionCount;               // 动作个数
    uint32_t AdvanceState;              // 1 = 动作执行完毕后按转换的输出推进状态与两个计数
    uint32_t NextWaitMs;                // 下一次等待的毫秒数
    uint32_t SkipReason;                // 跳过的原因（HRX_SIG_SKIP_*）
} HRX_SIG_ROUND;

// 一个状态下的轮询周期（[HRX-CAP-CTRL] 的"状态转换"表的三个周期）。
static __inline uint32_t HrxSignalStatePollMs(uint32_t State)
{
    if (State == HRX_SIG_STATE_WAIT) {
        return HRX_SIG_WAIT_POLL_MS;
    }
    if (State == HRX_SIG_STATE_LOCKED) {
        return HRX_SIG_LOCKED_POLL_MS;
    }
    return HRX_SIG_IDLE_POLL_MS;
}

// 一轮的处理计划。GateBusy 为 1（单飞闸被诊断操作占着）与 ExitRequested 为 1（收到退出
// 请求）时都不执行动作，也不推进状态；闸被占时按 RetryWaitMs 等待后重新判定。
// 跳过时 Out 可以为 NULL（不读它）。
static __inline void HrxSignalPlanRound(const HRX_SIG_OUTPUT *Out, uint32_t GateBusy,
                                         uint32_t ExitRequested, uint32_t RetryWaitMs,
                                         HRX_SIG_ROUND *Round)
{
    uint32_t i;

    Round->ActionCount = 0u;
    Round->AdvanceState = 0u;
    Round->NextWaitMs = RetryWaitMs;
    Round->SkipReason = HRX_SIG_SKIP_NONE;
    if (ExitRequested != 0u) {
        Round->SkipReason = HRX_SIG_SKIP_EXIT;
        return;
    }
    if (GateBusy != 0u) {
        Round->SkipReason = HRX_SIG_SKIP_GATE;
        return;
    }
    for (i = 0u; i < Out->ActionCount && i < HRX_SIG_ACT_MAX; i++) {
        Round->Action[i] = Out->Action[i];
    }
    Round->ActionCount = (Out->ActionCount <= HRX_SIG_ACT_MAX) ? Out->ActionCount : HRX_SIG_ACT_MAX;
    Round->AdvanceState = 1u;
    Round->NextWaitMs = Out->NextWaitMs;
}

// 动作的执行种类：读写硬件、等待、改共享状态、写日志。
#define HRX_SIG_KIND_HW    0u  // 读写接收控制器或 CRU
#define HRX_SIG_KIND_WAIT  1u  // 等待：等待期间不持单飞闸
#define HRX_SIG_KIND_STATE 2u  // 改共享状态：信号描述与代号
#define HRX_SIG_KIND_LOG   3u  // 写日志

// 两个等待动作各自的毫秒数：等 AVI 信息帧的上限与等 50 ms
// （[HRX-CAP-CTRL] 的"状态转换"表与 registers.md"等待锁定与时序识别"）。
#define HRX_SIG_AVI_WAIT_MS 300u
#define HRX_SIG_DELAY_50_MS 50u

// 动作的执行种类。
static __inline uint32_t HrxSignalActionKind(uint32_t Action)
{
    if (Action == HRX_SIG_ACT_WAIT_AVI_INFOFRAME || Action == HRX_SIG_ACT_DELAY_50MS) {
        return HRX_SIG_KIND_WAIT;
    }
    if (Action == HRX_SIG_ACT_CLEAR_SIGNAL) {
        return HRX_SIG_KIND_STATE;
    }
    if (Action == HRX_SIG_ACT_LOG_REASON) {
        return HRX_SIG_KIND_LOG;
    }
    return HRX_SIG_KIND_HW;
}

// 动作自己的等待毫秒数（0 = 不等待）。
static __inline uint32_t HrxSignalActionWaitMs(uint32_t Action)
{
    if (Action == HRX_SIG_ACT_WAIT_AVI_INFOFRAME) {
        return HRX_SIG_AVI_WAIT_MS;
    }
    if (Action == HRX_SIG_ACT_DELAY_50MS) {
        return HRX_SIG_DELAY_50_MS;
    }
    return 0u;
}

// 无信号时的信号描述：各字段全为 0。
static const HRX_SIGNAL HrxSignalEmpty = { 0 };

// 代号：每次变化加 1；到 0xFFFFFFFF 后回到 1（0 表示还没有过变化）。
static __inline uint32_t HrxSignalNextGeneration(uint32_t Generation)
{
    return (Generation == 0xFFFFFFFFu) ? 1u : (Generation + 1u);
}

// 信号描述的更新：锁定时写入解码结果，无信号时整份描述清零；代号每次变化加 1。
// 调用方持 SigLock 更新共享的那一份（[HRX-CAP] 的"锁"）：读者复制一份后释放。
static __inline void HrxSignalPublish(HRX_SIGNAL *Sig, const HRX_SIGNAL *Decoded, uint32_t Locked)
{
    uint32_t gen = HrxSignalNextGeneration(Sig->Generation);

    if (Locked != 0u) {
        *Sig = *Decoded;
    } else {
        *Sig = HrxSignalEmpty;
    }
    Sig->Generation = gen;
}

// ---- 信号线程的退出与收尾序列（HRX-CAP-CTRL-SIG、HRX-CAP-CTRL-PWR）----
// 线程等三个事件之一（KeWaitForMultipleObjects 的 WaitAny）。WaitAny 有多个对象同时置位时
// 报告下标最小的那一个，因此退出事件排在第一个：退出请求置位后，5V 变化或诊断请求同时置位
// 也不会把它遮住。下面三个值既是等待数组的下标，也是等待返回的 STATUS_WAIT_0 + 下标。
#define HRX_SIG_WAIT_EXIT    0u  // 退出：手动复位的事件，置位后一直有效
#define HRX_SIG_WAIT_FIVEV   1u  // 5V 变化：自动复位的事件，由 5V 的 DPC 置位
#define HRX_SIG_WAIT_REQUEST 2u  // 诊断请求：自动复位的事件
#define HRX_SIG_WAIT_COUNT   3u

// 一次醒来之后线程做什么。
#define HRX_SIG_WAKE_EXIT  0u  // 退出循环
#define HRX_SIG_WAKE_FIVEV 1u  // 5V 变化：10 ms 后去抖，再做一轮
#define HRX_SIG_WAKE_ROUND 2u  // 到时或诊断请求：做一轮

// 由等待的返回值与退出请求决定醒来之后做什么。WaitStatus 是 KeWaitForMultipleObjects 的返回值
// （STATUS_WAIT_0 + 下标，或 STATUS_TIMEOUT 0x102）；ExitRequested 是退出请求标志。
// 退出请求在任何返回值之上：只要退出请求已置位就退出，不依赖等待报告的是哪一个对象。
// 依据（开发板实测，禁用设备一直不返回时的转储）：退出请求为 1、退出事件已置位，但 5V 变化事件
// 也一直置位，等待总是报告 5V 变化，线程不退出、一直空转。
static __inline uint32_t HrxSignalWake(uint32_t WaitStatus, uint32_t ExitRequested)
{
    if (ExitRequested != 0u || WaitStatus == HRX_SIG_WAIT_EXIT) {
        return HRX_SIG_WAKE_EXIT;
    }
    if (WaitStatus == HRX_SIG_WAIT_FIVEV) {
        return HRX_SIG_WAKE_FIVEV;
    }
    return HRX_SIG_WAKE_ROUND;
}

// 收尾序列里两处等待的上限（毫秒）：等信号线程退出（自第一次退出请求起算）与等单飞闸空闲。
// 线程的每次等待都能被退出事件打断，不能打断的只有 5V 采样（约 9 ms）与正在执行的一个寄存器
// 序列，正常在几十毫秒之内退出；2 秒等不到说明线程阻塞，收尾不再等它，按 HrxTeardownPlan
// 继续。两处都有上限，停止设备、移除、进入 D3 与关机通知的收尾各自最多等 4 秒，远小于开发板
// 0x9F 蓝屏里系统等即插即用锁的 300 秒（参数 2 为 0x12C）。
#define HRX_TEARDOWN_THREAD_WAIT_MS 2000u
#define HRX_TEARDOWN_GATE_WAIT_MS   2000u

// 从 SinceMs 起最多等 LimitMs 毫秒，到 NowMs 还剩多少毫秒（已到或已过时为 0）。
// 毫秒数是 32 位的中断时间，按无符号减法计算，跨过回绕也正确。
static __inline uint32_t HrxWaitRemainingMs(uint32_t NowMs, uint32_t SinceMs, uint32_t LimitMs)
{
    uint32_t elapsed = NowMs - SinceMs;

    return (elapsed >= LimitMs) ? 0u : (LimitMs - elapsed);
}

// 停用、移除、进入 D3 与关机路径上其余几处等待的上限（毫秒）。超时一律写一行原因（对象、
// 已等的毫秒数与当时的计数），之后按各自的规则继续，不再等。
// - AVStream 调过滤器的 Close 时代持设备互斥体与该过滤器的控制互斥体；IRP_MN_QUERY_REMOVE_DEVICE、
//   IRP_MN_QUERY_STOP_DEVICE 与 IRP_MN_SET_POWER 也要先取同一个设备互斥体再调本驱动的回调
//   [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/device-mutex-in-avstream.md:19-35]
//   [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/filter-control-mutex-in-avstream.md:20-34]。
//   Close 里的等待不结束，查询移除与关机时的进入 D3 都到不了回调，PnP 与关机一起停住。因此
//   Close 不等任何工作项；设备接口缓存更新的工作项在释放设备上下文时等（移除回调与信号线程都
//   不持设备互斥体），最多 HRX_CACHE_WORKER_WAIT_MS。
// - 驱动间接口的状态工作项：收尾时等它空闲，最多 HRX_AUDIO_IF_IDLE_WAIT_MS。
// - 日志的落盘工作项：移除时等它执行完，最多 HRX_LOG_DETACH_WAIT_MS；落盘互斥体最多等
//   HRX_LOG_FILE_MUTEX_WAIT_MS（另一次落盘卡在文件写入里时不跟着等）。
// - 启动与收尾序列的互斥体 PathMutex：持有者（启动序列、收尾序列、关机通知）内的每处等待都有
//   上限，最长约为等信号线程与等单飞闸之和；等了 HRX_PATH_MUTEX_NOTE_MS 还没取到就写一行原因，
//   然后接着等，不放弃——放弃就会在另一条序列还在运行时上电、下电或释放设备上下文。
#define HRX_CACHE_WORKER_WAIT_MS    2000u
#define HRX_AUDIO_IF_IDLE_WAIT_MS   2000u
#define HRX_LOG_DETACH_WAIT_MS      2000u
#define HRX_LOG_FILE_MUTEX_WAIT_MS  1000u
#define HRX_PIN_KICK_WAIT_MS        2000u
#define HRX_PIN_KICK_DRAIN_WAIT_MS  2000u
#define HRX_PATH_MUTEX_NOTE_MS      (HRX_TEARDOWN_THREAD_WAIT_MS + HRX_TEARDOWN_GATE_WAIT_MS)

// 轮询等待的一步（逐毫秒查一次条件的等待用它判定）：条件已满足返回 HRX_POLL_DONE；从 SinceMs
// 起已到 LimitMs 返回 HRX_POLL_TIMEOUT；否则返回 HRX_POLL_AGAIN，调用方睡一个间隔再查。
// 先看条件再看时限：恰在时限那一刻满足的算满足。毫秒数是 32 位中断时间，跨过回绕也正确。
#define HRX_POLL_AGAIN   0u
#define HRX_POLL_DONE    1u
#define HRX_POLL_TIMEOUT 2u

static __inline uint32_t HrxPollStep(uint32_t Done, uint32_t NowMs, uint32_t SinceMs, uint32_t LimitMs)
{
    if (Done != 0u) {
        return HRX_POLL_DONE;
    }
    return (HrxWaitRemainingMs(NowMs, SinceMs, LimitMs) == 0u) ? HRX_POLL_TIMEOUT : HRX_POLL_AGAIN;
}

// 等一个异步执行体（工作项）退出之后，它可能还会访问的资源如何处置：执行体已退出时释放；
// 等到时限仍在运行时一律保留（有意泄漏），不释放它会访问的工作项、对象引用或设备上下文——
// 释放之后它再运行就落在已释放的内存上。返回 1 = 可以释放，0 = 保留。
static __inline uint32_t HrxAsyncMayRelease(uint32_t PollResult)
{
    return (PollResult == HRX_POLL_DONE) ? 1u : 0u;
}

// 收尾序列的路径：停信号线程之后各路径对映射与设备上下文的处置不同。
#define HRX_TEARDOWN_STOP   0u  // 停止设备：收尾后解除映射
#define HRX_TEARDOWN_REMOVE 1u  // 移除：映射随设备上下文一起释放
#define HRX_TEARDOWN_KEEP   2u  // 进入 D3、意外移除、关机通知：保留映射与上下文

// 收尾序列的计划。
typedef struct {
    uint32_t PowerOff;     // 1 = 撤销 HPD 并下电
    uint32_t KeepGate;     // 1 = 闸不放：线程还没退出，持闸挡住它此后的寄存器访问，线程退出后才放
    uint32_t ReleaseGate;  // 1 = 做完放闸
    uint32_t Unmap;        // 1 = 解除映射（停止设备）
    uint32_t FreeContext;  // 1 = 释放设备上下文（移除且线程已退出）；0 且为移除时上下文交给线程，线程退出时释放
} HRX_TEARDOWN_PLAN;

// 收尾要不要取单飞闸：线程已退出且控制器为 OFF 时没有要撤的 HPD、也没有要下的电，不取；
// 其余情况都取——下电要持闸，线程还没退出时也要持闸挡住它。
static __inline uint32_t HrxTeardownNeedGate(uint32_t ThreadGone, uint32_t CtrlOff)
{
    return (ThreadGone != 0u && CtrlOff != 0u) ? 0u : 1u;
}

// 收尾序列的计划。ThreadGone：信号线程已退出（或本来没有）；GateHeld：单飞闸在手里（刚取到，
// 或上一次收尾为挡住线程留着）；CtrlOff：取闸之后控制器为 OFF。规则：
// - 线程只在持闸时访问寄存器（每次等待之后重新取闸，取不到就结束这一轮），因此持闸时即使
//   线程还在，撤销 HPD 与下电也不会与它同时访问寄存器。闸取不到时不访问硬件。
// - 线程还没退出时闸不放：放了线程又能取到闸、访问已下电的控制器。
// - 停止设备只在没有别的执行体能访问寄存器时解除映射：闸在手里，或线程已退出且不需要取闸。
//   映射没解除的，移除时随设备上下文一起释放。
// - 移除时线程已退出才释放设备上下文；线程还在时上下文交给线程，线程退出时释放。
static __inline void HrxTeardownPlan(uint32_t Path, uint32_t ThreadGone, uint32_t GateHeld, uint32_t CtrlOff,
                                     HRX_TEARDOWN_PLAN *Plan)
{
    uint32_t quiet = (GateHeld != 0u || HrxTeardownNeedGate(ThreadGone, CtrlOff) == 0u) ? 1u : 0u;

    Plan->PowerOff = (GateHeld != 0u && CtrlOff == 0u) ? 1u : 0u;
    Plan->KeepGate = (GateHeld != 0u && ThreadGone == 0u) ? 1u : 0u;
    Plan->ReleaseGate = (GateHeld != 0u && ThreadGone != 0u) ? 1u : 0u;
    Plan->Unmap = (Path == HRX_TEARDOWN_STOP && quiet != 0u) ? 1u : 0u;
    Plan->FreeContext = (Path == HRX_TEARDOWN_REMOVE && ThreadGone != 0u) ? 1u : 0u;
}

// ---- 信号状态机：锁定后的比较与一轮的提交（HRX-CAP-CTRL-SIG）----
// LOCKED 每 20 ms 把本次解码的信号描述与锁定时发布的那一份比较，不同即按信号变化处理。
// 只比较稳定信号下不变的字段；会抖动的字段不参与比较（开发板实测，同一路 1920x1080 信号源
// 先后三次读数）：
// - DMA_STATUS11 的 [31:9]：0x01111020 与 0x00222220，低 9 位（扫描类型、位深、色彩格式）相同。
//   因此比较解码后的字段，不比较整个寄存器字。
// - 行同步宽与行前沿：DMA_STATUS4 的行同步 0x30 与 0x2C（48 与 44），行前沿随之 84 与 88，
//   行总长不变。
// - CMU_TMDSQPCLK_FREQ：0x90E0 与 0x9106（37088 与 37126，约 0.1%），由它算出的帧率在 59.94 与
//   60.00 Hz 之间跳动。像素时钟按 1% 的容差比较：标准帧率之间除 1000/1001 之外最小的差是
//   24 与 25 Hz（约 4%），1% 能判出；1000/1001（约 0.1%）与读数的抖动同量级，判不出。
// - 行总长：1280x720p60 信号源（标准值 1650）的 DMA_STATUS3 在 1648 与 1652 之间交替，行前沿随之
//   104 与 108。行总长与场总长因此按 1% 的容差比较。有效宽高相同的标准时序之间，行总长最小的差是
//   1080p24 与 1080p25 的 2750 与 2640（约 4%），720p50 与 720p60 是 1980 与 1650（约 20%），
//   1% 能判出；读数的抖动约 0.25%，不越过 1%。
// 有效宽高、扫描方式、色彩格式、位深与 DVI 仍按相等比较。
// 比较的次序即下面编号的次序，返回第一个不同的字段。
#define HRX_SIG_DIFF_NONE         0u
#define HRX_SIG_DIFF_WIDTH        1u  // 有效宽
#define HRX_SIG_DIFF_HEIGHT       2u  // 有效高
#define HRX_SIG_DIFF_INTERLACED   3u  // 隔行或逐行
#define HRX_SIG_DIFF_HTOTAL       4u  // 行总长，超出容差才算不同
#define HRX_SIG_DIFF_VTOTAL       5u  // 场总长，超出容差才算不同
#define HRX_SIG_DIFF_COLOR_FORMAT 6u  // 色彩格式
#define HRX_SIG_DIFF_BIT_DEPTH    7u  // 位深
#define HRX_SIG_DIFF_DVI_MODE     8u  // DVI 或 HDMI
#define HRX_SIG_DIFF_PIXEL_CLOCK  9u  // 像素时钟，超出容差才算不同

// 像素时钟的容差：相差超过锁定值的 1% 才算不同。
#define HRX_SIG_PIXEL_CLOCK_TOLERANCE_PCT 1u

// 行总长与场总长的容差：相差超过锁定值的 1% 才算不同。
#define HRX_SIG_TOTAL_TOLERANCE_PCT 1u

// 比较的结果：第一个不同的字段与两边的值（像素时钟以 Hz 计，其余是解码后的字段值）。
typedef struct {
    uint32_t Field;    // HRX_SIG_DIFF_*
    uint64_t Locked;   // 锁定时的值
    uint64_t Now;      // 本次的值
} HRX_SIG_DIFF;

// 字段名（英文，供日志行使用）。
static __inline const char *HrxSignalDiffName(uint32_t Field)
{
    switch (Field) {
    case HRX_SIG_DIFF_WIDTH:        return "width";
    case HRX_SIG_DIFF_HEIGHT:       return "height";
    case HRX_SIG_DIFF_INTERLACED:   return "interlaced";
    case HRX_SIG_DIFF_HTOTAL:       return "h total";
    case HRX_SIG_DIFF_VTOTAL:       return "v total";
    case HRX_SIG_DIFF_COLOR_FORMAT: return "color format";
    case HRX_SIG_DIFF_BIT_DEPTH:    return "bit depth";
    case HRX_SIG_DIFF_DVI_MODE:     return "dvi mode";
    case HRX_SIG_DIFF_PIXEL_CLOCK:  return "pixel clock";
    default:                        return "none";
    }
}

// 比较锁定时的信号描述与本次解码的信号描述。返回第一个不同的字段（HRX_SIG_DIFF_NONE 表示
// 相同），Diff 写出该字段与两边的值。
static __inline uint32_t HrxSignalTimingDiff(const HRX_SIGNAL *Locked, const HRX_SIGNAL *Now,
                                             HRX_SIG_DIFF *Diff)
{
    // 参与比较的字段，次序与 HRX_SIG_DIFF_* 的编号一致（下标 i 对应编号 i + 1）。
    // tolPct 为 0 的字段按相等比较；行总长与场总长按 HRX_SIG_TOTAL_TOLERANCE_PCT 的容差比较。
    static const uint32_t tolPct[8] = {
        0u, 0u, 0u, HRX_SIG_TOTAL_TOLERANCE_PCT, HRX_SIG_TOTAL_TOLERANCE_PCT, 0u, 0u, 0u
    };
    uint32_t lockedField[8];
    uint32_t nowField[8];
    uint64_t delta;
    uint32_t i;

    lockedField[0] = Locked->Width;       nowField[0] = Now->Width;
    lockedField[1] = Locked->Height;      nowField[1] = Now->Height;
    lockedField[2] = Locked->Interlaced;  nowField[2] = Now->Interlaced;
    lockedField[3] = Locked->HTotal;      nowField[3] = Now->HTotal;
    lockedField[4] = Locked->VTotal;      nowField[4] = Now->VTotal;
    lockedField[5] = Locked->ColorFormat; nowField[5] = Now->ColorFormat;
    lockedField[6] = Locked->BitDepth;    nowField[6] = Now->BitDepth;
    lockedField[7] = Locked->DviMode;     nowField[7] = Now->DviMode;

    Diff->Field = HRX_SIG_DIFF_NONE;
    Diff->Locked = 0ull;
    Diff->Now = 0ull;
    for (i = 0u; i < 8u; i++) {
        delta = (nowField[i] > lockedField[i]) ? (uint64_t)(nowField[i] - lockedField[i])
                                               : (uint64_t)(lockedField[i] - nowField[i]);
        if (delta * 100ull > (uint64_t)lockedField[i] * tolPct[i]) {
            Diff->Field = i + 1u;
            Diff->Locked = lockedField[i];
            Diff->Now = nowField[i];
            return Diff->Field;
        }
    }
    delta = (Now->PixelClock > Locked->PixelClock) ? (Now->PixelClock - Locked->PixelClock)
                                                   : (Locked->PixelClock - Now->PixelClock);
    if (delta * 100ull > Locked->PixelClock * (uint64_t)HRX_SIG_PIXEL_CLOCK_TOLERANCE_PCT) {
        Diff->Field = HRX_SIG_DIFF_PIXEL_CLOCK;
        Diff->Locked = Locked->PixelClock;
        Diff->Now = Now->PixelClock;
    }
    return Diff->Field;
}

// 一轮动作执行完之后要发布的信号描述。
#define HRX_SIG_PUBLISH_NONE   0u  // 信号描述不变
#define HRX_SIG_PUBLISH_LOCKED 1u  // 写入识别出的时序（进入 LOCKED）
#define HRX_SIG_PUBLISH_CLEAR  2u  // 置为"无信号"

// 一轮的提交：状态、两个计数、下一次等待与要发布的信号描述。线程持 SigLock 一次写入这几项，
// 诊断读到的状态与信号描述因此总是同一轮的结果：状态为 LOCKED 时信号描述一定是已锁定的读数。
typedef struct {
    uint32_t State;        // 下一状态
    uint32_t FailCount;    // 连续失败次数
    uint32_t TimingRetry;  // 合理性检查已重读的次数
    uint32_t NextWaitMs;   // 下一次等待的毫秒数
    uint32_t Publish;      // HRX_SIG_PUBLISH_*
} HRX_SIG_COMMIT;

// 由转换的输出与动作的执行结果定提交的内容。
// - DecodeLocked 为 1：识别时序那一步（复位数据通路、等 AVI 信息帧与 50 ms 之后重读的那一份）
//   三个锁定条件都满足、合理性检查通过。此时进入 LOCKED 并发布这份读数，计数清零——合理性
//   重读那一行里重读通过的情形同样如此。
// - DecodeLocked 为 0 而转换要进入 LOCKED：转换是按复位之前的读数判的，复位之后的那一份没有
//   通过。仍留在 WAIT，计数与进入 WAIT 的时刻不变，下一轮重新判定；等待锁定的上限继续计时。
// - Cleared 为 1：本轮执行了"信号描述置为无信号"，发布空的描述。
static __inline void HrxSignalCommit(const HRX_SIG_INPUT *In, const HRX_SIG_OUTPUT *Out,
                                     uint32_t DecodeLocked, uint32_t Cleared, HRX_SIG_COMMIT *C)
{
    C->State = Out->NextState;
    C->FailCount = Out->FailCount;
    C->TimingRetry = Out->TimingRetry;
    C->NextWaitMs = Out->NextWaitMs;
    C->Publish = (Cleared != 0u) ? HRX_SIG_PUBLISH_CLEAR : HRX_SIG_PUBLISH_NONE;
    if (DecodeLocked != 0u) {
        C->State = HRX_SIG_STATE_LOCKED;
        C->FailCount = 0u;
        C->TimingRetry = 0u;
        C->NextWaitMs = HRX_SIG_LOCKED_POLL_MS;
        C->Publish = HRX_SIG_PUBLISH_LOCKED;
        return;
    }
    if (Out->NextState == HRX_SIG_STATE_LOCKED && In->State != HRX_SIG_STATE_LOCKED) {
        C->State = In->State;
        C->FailCount = In->FailCount;
        C->TimingRetry = In->TimingRetry;
        C->NextWaitMs = HRX_SIG_WAIT_POLL_MS;
    }
}

// ---- 驱动计数、状态转换环与调试开关（[HRX-CAP-CTRL] 的"计数、事件环与调试开关"）----
// 计数自添加设备起单调递增，信号线程重启（回到 D0）不清零；判据按两次读数的增量判，不按绝对值判。
// 写者：5V 与三项锁定计数是信号线程，HPD 计数是 HrxHwHpdSet（信号线程或持单飞闸的诊断操作）；
// 读者是诊断属性 READY 与 EVENTS。全部字段持 SigLock 读写。

// 原因码的格数：HRX_SIG_REASON_NONE～HRX_SIG_REASON_PHY 共 15 个，最后一格收越界的原因码。
#define HRX_SIG_REASON_COUNT 16u

typedef struct {
    uint32_t FiveVRise;   // @0：去抖后的 5V 由无变有
    uint32_t FiveVFall;   // @4：去抖后的 5V 由有变无
    uint32_t HpdAssert;   // @8：HPD 由撤销变为置位
    uint32_t HpdRevoke;   // @12：HPD 由置位变为撤销
    uint32_t Lock;        // @16：发布锁定（进入 LOCKED）的次数
    uint32_t LockLost;    // @20：由 LOCKED 转出的次数
    uint32_t LockFail;    // @24：一次锁定尝试失败（连续失败次数加 1）的次数
    uint32_t PhyFail;     // @28：其中原因为子模块初始化与 PHY 配置失败的次数
    uint32_t FiveVLevel;  // @32：最近一次计入的 5V 电平（计数的比较基准，起点为 0）
    uint32_t HpdLevel;    // @36：最近一次计入的 HPD 电平（同上）
    uint32_t LockLostBy[HRX_SIG_REASON_COUNT]; // @40：失锁按原因码（HRX_SIG_REASON_*）分开计
} HRX_SIG_COUNTERS;  // 104 字节

// 去抖后的 5V 计入一次：与上次计入的电平不同才算一次上升或下降。
static __inline void HrxSignalCountFiveV(HRX_SIG_COUNTERS *C, uint32_t Level)
{
    Level = (Level != 0u) ? 1u : 0u;
    if (Level == C->FiveVLevel) {
        return;
    }
    if (Level != 0u) {
        C->FiveVRise++;
    } else {
        C->FiveVFall++;
    }
    C->FiveVLevel = Level;
}

// HPD 电平计入一次：只计电平变化，重复置位或重复撤销不计。
static __inline void HrxSignalCountHpd(HRX_SIG_COUNTERS *C, uint32_t Level)
{
    Level = (Level != 0u) ? 1u : 0u;
    if (Level == C->HpdLevel) {
        return;
    }
    if (Level != 0u) {
        C->HpdAssert++;
    } else {
        C->HpdRevoke++;
    }
    C->HpdLevel = Level;
}

// 原因码对应的格：越界的原因码归入最后一格。
static __inline uint32_t HrxSignalReasonSlot(uint32_t Reason)
{
    return (Reason < HRX_SIG_REASON_COUNT - 1u) ? Reason : (HRX_SIG_REASON_COUNT - 1u);
}

// 一轮提交计入一次：发布锁定计一次锁定；由 LOCKED 转出计一次失锁并按原因码分格；连续失败
// 次数增加计一次锁定失败，原因为 PHY 时另计一次 PHY 失败。Reason 是本轮转换输出的原因
// （HRX_SIG_OUTPUT.Reason，PHY 失败重排计划之后为 HRX_SIG_REASON_PHY）。
static __inline void HrxSignalCountRound(HRX_SIG_COUNTERS *C, uint32_t OldState, uint32_t NewState,
                                         uint32_t Reason, uint32_t Publish, uint32_t FailBefore,
                                         uint32_t FailAfter)
{
    if (Publish == HRX_SIG_PUBLISH_LOCKED) {
        C->Lock++;
    }
    if (OldState == HRX_SIG_STATE_LOCKED && NewState != HRX_SIG_STATE_LOCKED) {
        C->LockLost++;
        C->LockLostBy[HrxSignalReasonSlot(Reason)]++;
    }
    if (FailAfter > FailBefore) {
        C->LockFail++;
        if (Reason == HRX_SIG_REASON_PHY) {
            C->PhyFail++;
        }
    }
}

// 最近 32 次状态转换的环。一项在状态改变或连续失败次数增加的那一轮提交时写入（失败后转 IDLE
// 的那一轮旧新状态可能都是 IDLE，靠失败次数认出）。
#define HRX_SIG_EVENT_MAX 32u

// 事件的锁定条件位与时序标志位。
#define HRX_SIG_EVENT_LOCK_TMDS_VALID 0x1u  // MAINUNIT_STATUS bit1：TMDS 数据稳定
#define HRX_SIG_EVENT_LOCK_DMA        0x2u  // DMA_STATUS10 bit3：DMA 一侧已锁定
#define HRX_SIG_EVENT_LOCK_TMDS_CLOCK 0x4u  // CMU_STATUS bit4：TMDS 时钟已锁定
#define HRX_SIG_EVENT_FLAG_INTERLACED 0x1u  // 隔行
#define HRX_SIG_EVENT_FLAG_DVI        0x2u  // DVI 模式

typedef struct {
    uint64_t Time;       // @0：提交时的中断时刻（KeQueryInterruptTimePrecise，100 ns）
    uint32_t Seq;        // @8：序号：自添加设备起第几项（从 0 起，32 位回绕）
    uint32_t OldState;   // @12：转换前的状态（HRX_SIG_STATE_*）
    uint32_t NewState;   // @16：提交后的状态
    uint32_t Reason;     // @20：本轮的原因码（HRX_SIG_REASON_*）
    uint32_t Lock;       // @24：本轮读数的三个锁定条件（HRX_SIG_EVENT_LOCK_*）
    uint32_t Width;      // @28：时序摘要：有效宽
    uint32_t Height;     // @32：有效高
    uint32_t Flags;      // @36：HRX_SIG_EVENT_FLAG_*
    uint32_t CentiHz;    // @40：帧率 × 100（四舍五入）；帧率分母为 0 时 0
    uint32_t TmdsKhz;    // @44：TMDS 时钟（kHz，CMU_TMDSQPCLK_FREQ × 4）
    uint32_t Generation; // @48：提交后的信号代号
    uint32_t FiveV;      // @52：去抖后的 5V
    uint32_t FailCount;  // @56：提交后的连续失败次数
    uint32_t Reserved;   // @60：0
} HRX_SIG_EVENT;  // 64 字节

typedef struct {
    uint32_t Total;  // 写入过的项数（32 位回绕）；下一项写在 Total % 32
    uint32_t Count;  // 环里的有效项数，满 32 后不再增加
    HRX_SIG_EVENT Item[HRX_SIG_EVENT_MAX];
} HRX_SIG_EVENT_RING;

// 这一轮提交要不要记一项。
static __inline uint32_t HrxSignalEventDue(uint32_t OldState, uint32_t NewState, uint32_t FailBefore,
                                           uint32_t FailAfter)
{
    return (OldState != NewState || FailAfter > FailBefore) ? 1u : 0u;
}

// 帧率 × 100，四舍五入；分母为 0 时 0，结果超出 32 位时取 0xFFFFFFFF。
static __inline uint32_t HrxSignalCentiHz(uint64_t Num, uint64_t Den)
{
    uint64_t v;

    if (Den == 0ull || Num > 0xFFFFFFFFFFFFull) {
        return (Den == 0ull) ? 0u : 0xFFFFFFFFu;
    }
    v = (Num * 100ull + Den / 2ull) / Den;
    return (v > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)v;
}

// 由本轮的读数填一项（Seq 由 HrxSignalEventPush 填）。Sig 是时序摘要的出处：发布锁定的那一轮
// 是发布的信号描述，其余是本轮的解码结果。
static __inline void HrxSignalEventMake(HRX_SIG_EVENT *E, uint64_t Time, uint32_t OldState,
                                        uint32_t NewState, uint32_t Reason, const HRX_LOCK_CONDITION *Lock,
                                        const HRX_SIGNAL *Sig, const HRX_SIGNAL_RAW *Raw, uint32_t Generation,
                                        uint32_t FiveV, uint32_t FailCount)
{
    E->Time = Time;
    E->Seq = 0u;
    E->OldState = OldState;
    E->NewState = NewState;
    E->Reason = Reason;
    E->Lock = (Lock->TmdsValidStable ? HRX_SIG_EVENT_LOCK_TMDS_VALID : 0u) |
              (Lock->DmaLock ? HRX_SIG_EVENT_LOCK_DMA : 0u) |
              (Lock->TmdsClockLocked ? HRX_SIG_EVENT_LOCK_TMDS_CLOCK : 0u);
    E->Width = Sig->Width;
    E->Height = Sig->Height;
    E->Flags = (Sig->Interlaced ? HRX_SIG_EVENT_FLAG_INTERLACED : 0u) |
               (Sig->DviMode ? HRX_SIG_EVENT_FLAG_DVI : 0u);
    E->CentiHz = HrxSignalCentiHz(Sig->FrameNum, Sig->FrameDen);
    E->TmdsKhz = (Raw->CmuTmdsQpClkFreq > 0x3FFFFFFFu) ? 0xFFFFFFFFu : Raw->CmuTmdsQpClkFreq * 4u;
    E->Generation = Generation;
    E->FiveV = (FiveV != 0u) ? 1u : 0u;
    E->FailCount = FailCount;
    E->Reserved = 0u;
}

// 写入一项：覆盖最旧的一项，序号取写入前的 Total。2^32 是 32 的整数倍，Total 跨过 0xFFFFFFFF
// 回绕之后 Total % 32 仍与写入次序一致。
static __inline void HrxSignalEventPush(HRX_SIG_EVENT_RING *R, const HRX_SIG_EVENT *E)
{
    HRX_SIG_EVENT *slot = &R->Item[R->Total % HRX_SIG_EVENT_MAX];

    *slot = *E;
    slot->Seq = R->Total;
    R->Total++;
    if (R->Count < HRX_SIG_EVENT_MAX) {
        R->Count++;
    }
}

// 从旧到新的第 Index 项；Index 不小于有效项数时为 NULL。
static __inline const HRX_SIG_EVENT *HrxSignalEventAt(const HRX_SIG_EVENT_RING *R, uint32_t Index)
{
    if (Index >= R->Count || R->Count > HRX_SIG_EVENT_MAX) {
        return NULL;
    }
    return &R->Item[(uint32_t)(R->Total - R->Count + Index) % HRX_SIG_EVENT_MAX];
}

// 运行时调试开关（诊断属性 DEBUG）：打开 N 秒，到期自动关；不写注册表，不重启设备。
// 到期时刻按中断时间（100 ns）记；0 表示关。秒数上限 600：一次开着不超过 10 分钟，调试转储
// 不会在无人看管时一直写日志。
#define HRX_DEBUG_SECONDS_MAX 600u
#define HRX_DEBUG_QUERY       0xFFFFFFFFu  // DEBUG 的入参：只查询，不改开关
#define HRX_DEBUG_RAW_MIN_MS  100u         // 两次原始读数转储的最小间隔：每秒最多 10 份
#define HRX_DEBUG_PERIOD_MS   1000u        // 音频电平转储的周期

// 入参是否有效：0（关）、1～600（开 N 秒）或 HRX_DEBUG_QUERY。
static __inline uint32_t HrxDebugSecondsValid(uint32_t Seconds)
{
    return (Seconds <= HRX_DEBUG_SECONDS_MAX || Seconds == HRX_DEBUG_QUERY) ? 1u : 0u;
}

// 打开 Seconds 秒的到期时刻；Seconds 为 0 时为 0（关）。
static __inline uint64_t HrxDebugUntil(uint64_t Now100ns, uint32_t Seconds)
{
    return (Seconds == 0u) ? 0ull : Now100ns + (uint64_t)Seconds * 10000000ull;
}

// 现在是否开着。
static __inline uint32_t HrxDebugActive(uint64_t Until, uint64_t Now100ns)
{
    return (Until != 0ull && Now100ns < Until) ? 1u : 0u;
}

// 剩余的毫秒数（向上取整）；关着或已到期时 0。
static __inline uint32_t HrxDebugRemainingMs(uint64_t Until, uint64_t Now100ns)
{
    uint64_t left;

    if (HrxDebugActive(Until, Now100ns) == 0u) {
        return 0u;
    }
    left = (Until - Now100ns + 9999ull) / 10000ull;
    return (left > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)left;
}

// 这一轮要不要转储原始读数：打开后的首轮（First）必转；此后读数变化且距上次转储不少于
// HRX_DEBUG_RAW_MIN_MS 才转，间隔内的变化由调用方计数，写进下一份转储。
static __inline uint32_t HrxDebugRawDue(uint32_t First, uint32_t Changed, uint32_t NowMs, uint32_t LastMs)
{
    if (First != 0u) {
        return 1u;
    }
    return (Changed != 0u && (uint32_t)(NowMs - LastMs) >= HRX_DEBUG_RAW_MIN_MS) ? 1u : 0u;
}

// AVI 信息帧在原始读数里的字节：版本、长度、校验和与数据字节 0～6，共 10 个，按寄存器的
// 字节次序取出（HRX_SIGNAL_RAW 的 AviPh2_1、AviPb3_0、AviPb7_4 三个字）。
#define HRX_SIG_AVI_BYTES 10u
static __inline void HrxSignalAviBytes(const HRX_SIGNAL_RAW *Raw, uint8_t Out[HRX_SIG_AVI_BYTES])
{
    uint32_t i;

    Out[0] = (uint8_t)(Raw->AviPh2_1 & 0xFFu);
    Out[1] = (uint8_t)((Raw->AviPh2_1 >> 8) & 0xFFu);
    for (i = 0u; i < 4u; i++) {
        Out[2u + i] = (uint8_t)((Raw->AviPb3_0 >> (8u * i)) & 0xFFu);
        Out[6u + i] = (uint8_t)((Raw->AviPb7_4 >> (8u * i)) & 0xFFu);
    }
}
