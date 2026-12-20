// hrx_signal.c：信号状态机的线程（HRX-CAP-CTRL-SIG）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 线程的循环：读 5V 与原始读数 → 调 hrx_calc.h 的 HrxSignalTransition 判定状态机 → 按动作
// 列表逐条执行 → 持 SigLock 更新信号描述 → 按返回的毫秒数等待。
// 动作的寄存器序列都在 hrx_hw.c，线程只调用它们：线程里没有上电与写 EDID 的序列；HPD 的置位
// 与撤销走 HrxHwHpdSet（置位前补足 143 ms），子模块初始化与 PHY 配置走 HrxHwPhyConfigure
// （它一次做完 22 步一次性初始化与 41 步 PHY 配置，其中第 11 步置 POWERPROVIDED）。
//
// 并发（[HRX-CAP-CTRL] 的"并发与加锁"）：
// - 与诊断操作经同一个单飞闸互斥（hrx.h 的 HrxDiagPowerInFlight）。闸是 try-lock：诊断请求
//   遇闸被占时拒绝并写一次原因；线程遇闸被占时跳过这一轮的动作，状态与两个计数不变，
//   下一个周期重新判定。等待期间不持闸。
// - 信号描述的读写持 SigLock，读者复制一份后释放。
// - 硬件访问与等待都不持 CtlLock：它是自旋锁，会把 IRQL 抬到 DISPATCH_LEVEL，而落盘、
//   分页代码与忙等延时都要 PASSIVE_LEVEL。
//
// 等待：每一次等待都看退出事件，退出事件能打断它；主循环每次醒来先看退出请求（hrx_calc.h 的
// HrxSignalWake），因此停止设备与进入 D3 时线程在一次等待之内退出（[HRX-CAP-CTRL] 的
// "线程"）。5V 变化与诊断请求是自动复位的事件：一次等待满足即复位，不会一直置位而遮住退出。
// 收尾方等线程退出有时限（HrxSignalStop）；等不到时按 HrxTeardownPlan 收尾，移除设备时把设备
// 上下文交给线程（HrxSignalHandOver），线程退出时释放。线程用 IoCreateSystemThread 建，驱动在
// 线程结束之前不会卸载。

#include "hrx.h"
#include "hrx_edid.h"   // replug 的 EDID 变体、块校验和与 HrxEdidParseOk
#include <ntstrsafe.h>

// 锁定之后的帧 DMA 自检（定义在"就绪结论"一节，一轮处理的末尾调用）。
static VOID HrxSignalProbeAfterLock(PHRX_DEVICE Ctx);

// ZwWaitForSingleObject 在 ntifs.h 里声明；本驱动只包含 ntddk.h，这里补一个同样的声明
// （照 hrx_log.c 里 ZwFlushBuffersFile 的写法）。
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable,
                                              _In_opt_ PLARGE_INTEGER Timeout);

// 5V 去抖的间隔与收到 5V 变化通知后延迟多久再去抖（[HRX-CAP-CTRL] 的"5V 检测"）。
// 间隔按 5V 的 GPIO 中断是否连接分档：中断已连接时每 100 ms 一次；中断资源不存在或
// 连接失败时每 200 ms 一次（[HRX-CAP-CTRL] 的"5V 检测"与"线程"两节）。
#define HRX_SIG_FIVEV_DEBOUNCE_MS      100u
#define HRX_SIG_FIVEV_DEBOUNCE_POLL_MS 200u
#define HRX_SIG_FIVEV_NOTIFY_MS        10u

// 等待时查退出事件的间隔：一次 10 ms，退出请求置位后最多这么久线程就退出。
#define HRX_SIG_WAIT_SLICE_MS 10u

// 一个动作的执行上下文。
typedef struct {
    PHRX_DEVICE Ctx;
    HRX_SNAPSHOT *Snap;                 // 本轮的快照（"能否访问"的判定按它）
    HRX_SIGNAL_RAW *Raw;                // 本轮的原始读数（重读时改写它）
    HRX_SIGNAL *Decoded;                // 本轮解码出的信号描述
    const HRX_LOCK_CONDITION *Lock;     // 三个锁定条件的判定
    const HRX_SIG_OUTPUT *Out;          // 状态机的转换结果（未锁定的原因在里面）
    uint32_t Gate;                      // 1 = 单飞闸在手里
    // 本轮要提交的信号描述：动作只记下结果，一轮的动作全部执行完之后，状态与信号描述在
    // 同一次持 SigLock 里一起写入（hrx_calc.h 的 HrxSignalCommit）。
    HRX_SIGNAL LockedSig;               // 识别时序得到的、可以发布的读数
    uint32_t DecodeLocked;              // 1 = LockedSig 有效
    uint32_t Cleared;                   // 1 = 本轮执行了"信号描述置为无信号"
} HRX_SIG_EXEC;

// =====================================================================================================================
// 单飞闸与等待
// =====================================================================================================================

// 取闸：返回 1 = 取到，0 = 已被诊断操作占着。闸是 try-lock，不等待。
static int HrxSignalGateAcquire(void)
{
    return (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) == 0) ? 1 : 0;
}

// 放闸。
static void HrxSignalGateRelease(void)
{
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
}

// 手上有闸时放闸。一轮中途结束时用它：等待期间闸已放开、重新取闸失败时，闸在别人手里
// （诊断请求，或为挡住本线程而持闸的收尾方），不能替别人放。
static void HrxSignalGateDrop(HRX_SIG_EXEC *Ex)
{
    if (Ex->Gate != 0u) {
        HrxSignalGateRelease();
        Ex->Gate = 0u;
    }
}

// 手上没有闸时取闸：返回 1 = 取到，0 = 闸被占。
static int HrxSignalGateTake(HRX_SIG_EXEC *Ex)
{
    if (Ex->Gate != 0u) {
        return 1;
    }
    if (!HrxSignalGateAcquire()) {
        return 0;
    }
    Ex->Gate = 1u;
    return 1;
}

// 等一段毫秒数：退出请求能打断它。返回 1 = 等完，0 = 收到退出请求。
static int HrxSignalWaitMs(PHRX_DEVICE Ctx, uint32_t Ms)
{
    LARGE_INTEGER timeout;
    NTSTATUS status;

    timeout.QuadPart = -10000LL * (LONGLONG)Ms;
    status = KeWaitForSingleObject(&Ctx->SigExitEvent, Executive, KernelMode, FALSE, &timeout);
    return (status == STATUS_SUCCESS) ? 0 : 1;
}

// 不持闸地等一段毫秒数：等待期间放闸，等完由调用方重新取闸。
// 返回 1 = 等完，0 = 收到退出请求。
static int HrxSignalWaitIdle(HRX_SIG_EXEC *Ex, uint32_t Ms)
{
    uint32_t left = Ms;

    if (Ex->Gate != 0u) {
        HrxSignalGateRelease();
        Ex->Gate = 0u;
    }
    while (left > 0u) {
        uint32_t slice = (left > HRX_SIG_WAIT_SLICE_MS) ? HRX_SIG_WAIT_SLICE_MS : left;

        if (!HrxSignalWaitMs(Ex->Ctx, slice)) {
            return 0;
        }
        left -= slice;
    }
    return 1;
}

// 等三个事件之一：退出、5V 变化、诊断请求，超时按毫秒数（0 = 不等，直接做一轮）。
// 返回 hrx_calc.h 的 HRX_SIG_WAKE_*：退出请求置位时一律是退出，不论等待报告的是哪一个对象。
// 退出事件排在数组的第一个（下标 HRX_SIG_WAIT_EXIT）：WaitAny 报告下标最小的已置位对象。
static uint32_t HrxSignalWaitObjects(PHRX_DEVICE Ctx, uint32_t WaitMs)
{
    PVOID objects[HRX_SIG_WAIT_COUNT];
    LARGE_INTEGER timeout;
    NTSTATUS status = STATUS_TIMEOUT;

    objects[HRX_SIG_WAIT_EXIT] = &Ctx->SigExitEvent;
    objects[HRX_SIG_WAIT_FIVEV] = &Ctx->SigFiveVEvent;
    objects[HRX_SIG_WAIT_REQUEST] = &Ctx->SigRequestEvent;

    if (WaitMs != 0u) {
        timeout.QuadPart = -10000LL * (LONGLONG)WaitMs;
        status = KeWaitForMultipleObjects(HRX_SIG_WAIT_COUNT, objects, WaitAny, Executive, KernelMode,
                                          FALSE, &timeout, NULL);
    }
    return HrxSignalWake((uint32_t)status,
                         (uint32_t)InterlockedCompareExchange(&Ctx->SignalExitRequested, 0, 0));
}

// 当前时刻（毫秒）。用中断时间，与日志行首的时间戳同一基准：取 KeQueryInterruptTimePrecise 的
// 返回值（100 ns 单位），出参是 24 MHz 的 QPC 计数，不能拿来算毫秒。
static uint32_t HrxSignalNowMs(void)
{
    ULONGLONG qpc = 0;

    qpc = KeQueryInterruptTimePrecise(&qpc);
    return (uint32_t)(qpc / 10000ull);
}

// =====================================================================================================================
// 日志
// =====================================================================================================================

// 信号描述的一行文字：宽高与帧率、色彩格式、位深、量化范围、色度标准、DVI 或 HDMI。
static VOID HrxSignalFormat(const HRX_SIGNAL *Sig, PCHAR Buf, size_t Len)
{
    uint32_t fps100;
    PCSTR fmt;
    PCSTR range;
    PCSTR chroma;

    fps100 = 0u;
    if (Sig->FrameDen != 0u) {
        fps100 = (uint32_t)((Sig->FrameNum * 100ull + Sig->FrameDen / 2ull) / Sig->FrameDen);
    }
    switch (Sig->ColorFormat) {
    case HRX_COLOR_FMT_422: fmt = "4:2:2"; break;
    case HRX_COLOR_FMT_444: fmt = "4:4:4"; break;
    case HRX_COLOR_FMT_420: fmt = "4:2:0"; break;
    default: fmt = "RGB"; break;
    }
    switch (Sig->QuantRange) {
    case HRX_RANGE_FULL: range = "full"; break;
    case HRX_RANGE_LIMITED: range = "limited"; break;
    default: range = "default"; break;
    }
    switch (Sig->ChromaStandard) {
    case HRX_CHROMA_BT601: chroma = "BT.601"; break;
    case HRX_CHROMA_BT2020: chroma = "BT.2020"; break;
    default: chroma = "BT.709"; break;
    }
    (VOID)RtlStringCbPrintfA(Buf, Len, "%ux%u%c %u.%02u Hz %s %u-bit %s %s %s",
                              Sig->Width, Sig->Height, (Sig->Interlaced != 0u) ? 'i' : 'p',
                              fps100 / 100u, fps100 % 100u, fmt, Sig->BitDepth, range, chroma,
                              (Sig->DviMode != 0u) ? "DVI" : "HDMI");
}

// 信息帧状态的文字（hrx_calc.h 的 HRX_IF_*）。
static PCSTR HrxIfStateText(uint32_t State)
{
    switch (State) {
    case HRX_IF_ABSENT:       return "absent";
    case HRX_IF_DECODED:      return "ok";
    case HRX_IF_UNKNOWN:      return "not decoded (version or length not known)";
    case HRX_IF_BAD_CHECKSUM: return "BAD CHECKSUM";
    default:                  return "unknown";
    }
}

// HDCP 1.4 状态的文字（hrx_calc.h 的 HRX_HDCP14_*）。
static PCSTR HrxHdcp14Text(uint32_t State)
{
    switch (State) {
    case HRX_HDCP14_OFF:            return "off";
    case HRX_HDCP14_AUTHENTICATING: return "authenticating";
    case HRX_HDCP14_AUTHENTICATED:  return "authenticated";
    case HRX_HDCP14_FAILED:         return "authentication failed";
    default:                        return "unknown";
    }
}

// 信号源属性的一行文字（锁定时写一次日志）：三种信息帧的状态与字段、HDCP、字符误码计数与解扰状态。
static VOID HrxSignalSourceFormat(const HRX_SIGNAL_SOURCE *Src, PCHAR Buf, size_t Len)
{
    (VOID)RtlStringCbPrintfA(Buf, Len,
                              "AVI %s (version %u, length %u, checksum sum 0x%02X; Y %u C %u EC %u Q %u VIC %u YQ %u"
                              " CN %u PR %u), audio IF %s (version %u; coding %u, %u channel(s), %u Hz, size %u,"
                              " allocation 0x%02X), DRM IF %s (version %u; EOTF %u, metadata %u), HDCP 1.4 %s,"
                              " HDCP 2 %s%s, CED errors %u/%u/%u, scrambling detected %u synced %u",
                              HrxIfStateText(Src->AviState), Src->AviVersion, Src->AviLength, Src->AviChecksum,
                              Src->AviY, Src->AviC, Src->AviEc, Src->AviQ, Src->AviVic, Src->AviYq, Src->AviCn,
                              Src->AviPr, HrxIfStateText(Src->AudState), Src->AudVersion, Src->AudCodingType,
                              Src->AudChannels, Src->AudSampleRate, Src->AudSampleSize, Src->AudAllocation,
                              HrxIfStateText(Src->DrmState), Src->DrmVersion, Src->DrmEotf, Src->DrmMetadata,
                              HrxHdcp14Text(Src->Hdcp14), (Src->Hdcp2Selected != 0u) ? "selected" : "not selected",
                              (Src->Hdcp2Decrypted != 0u) ? ", decrypted" : "", Src->CedCh0, Src->CedCh1,
                              Src->CedCh2, Src->Scrambled, Src->DescramblerSync);
}

// 未锁定的原因的文字（hrx_calc.h 的 HRX_SIG_REASON_*）。
static PCSTR HrxSignalReasonText(uint32_t Reason)
{
    switch (Reason) {
    case HRX_SIG_REASON_LOCK:           return "lock conditions not all met";
    case HRX_SIG_REASON_WIDTH:          return "width out of range";
    case HRX_SIG_REASON_HEIGHT:         return "height out of range";
    case HRX_SIG_REASON_HSYNC:          return "h sync out of range";
    case HRX_SIG_REASON_VSYNC:          return "v sync out of range";
    case HRX_SIG_REASON_HBACK:          return "h back porch out of range";
    case HRX_SIG_REASON_VBACK:          return "v back porch out of range";
    case HRX_SIG_REASON_HFRONT:         return "h front porch out of range";
    case HRX_SIG_REASON_VFRONT:         return "v front porch out of range";
    case HRX_SIG_REASON_TIMEOUT:        return "lock timeout";
    case HRX_SIG_REASON_NO_5V:          return "no 5V";
    case HRX_SIG_REASON_SIGNAL_CHANGED: return "signal changed";
    case HRX_SIG_REASON_TIMING:         return "timing check failed";
    case HRX_SIG_REASON_PHY:            return "phy configuration failed";
    default:                            return "unknown reason";
    }
}

// 合理性检查不通过：写明是哪一条规则不通过与对应的读数（[HRX-CAP-CTRL] 的"时序与色彩格式"）。
static VOID HrxSignalLogTimingReason(const HRX_SIGNAL *Sig, uint32_t Reason)
{
    switch (Reason) {
    case HRX_SIG_REASON_WIDTH:
        HrxLogLine(HRX_LOG_WARNING, "signal: timing rule failed: width %u is not in 100..5000",
                   Sig->Width);
        break;
    case HRX_SIG_REASON_HEIGHT:
        HrxLogLine(HRX_LOG_WARNING, "signal: timing rule failed: height %u is not in 100..5000",
                   Sig->Height);
        break;
    case HRX_SIG_REASON_HSYNC:
        HrxLogLine(HRX_LOG_WARNING, "signal: timing rule failed: h sync %u is 0 or above 200",
                   Sig->HSync);
        break;
    case HRX_SIG_REASON_VSYNC:
        HrxLogLine(HRX_LOG_WARNING, "signal: timing rule failed: v sync %u is 0 or above 100",
                   Sig->VSync);
        break;
    case HRX_SIG_REASON_HBACK:
        HrxLogLine(HRX_LOG_WARNING, "signal: timing rule failed: h back porch %u is 0 or above 3000",
                   Sig->HBackPorch);
        break;
    case HRX_SIG_REASON_VBACK:
        HrxLogLine(HRX_LOG_WARNING, "signal: timing rule failed: v back porch %u is 0 or above 3000",
                   Sig->VBackPorch);
        break;
    case HRX_SIG_REASON_HFRONT:
        // 前沿为 0 有两种来源：读数确实是 0，或者总长小于"有效 + 同步 + 后沿"（此时按 0 计）。
        // 写出总长与三项，读者据此看出是总长偏小。
        HrxLogLine(HRX_LOG_WARNING,
                   "signal: timing rule failed: h front porch %u is 0 or above 3000"
                   " (h total %u, active %u, sync %u, back porch %u)",
                   Sig->HFrontPorch, Sig->HTotal, Sig->Width, Sig->HSync, Sig->HBackPorch);
        break;
    case HRX_SIG_REASON_VFRONT:
        // 隔行时高是帧高、场总长是一个场，项里写一个场的有效行数。
        HrxLogLine(HRX_LOG_WARNING,
                   "signal: timing rule failed: v front porch %u is 0 or above 3000"
                   " (v total %u, active %u, sync %u, back porch %u)",
                   Sig->VFrontPorch, Sig->VTotal,
                   (Sig->Interlaced != 0u) ? (Sig->Height / 2u) : Sig->Height,
                   Sig->VSync, Sig->VBackPorch);
        break;
    default:
        break;
    }
}

// 信号变化：写明是哪一位；锁定后的比较不同时写出第一个不同的字段与锁定时、本次的两个值
// （[HRX-CAP-CTRL] 的"状态转换"表：读信号变化的状态位，另比较锁定时的读数）。
static VOID HrxSignalLogChanged(uint32_t Changed, const HRX_SIG_DIFF *Diff)
{
    if ((Changed & HRX_SIG_CHG_TMDSCLK_LOCKED) != 0u) {
        HrxLogLine(HRX_LOG_INFO, "signal: changed: MAINUNIT_0 bit 4 TMDSQPCLK_LOCKED_CHG");
    }
    if ((Changed & HRX_SIG_CHG_TMDSCLK_OFF) != 0u) {
        HrxLogLine(HRX_LOG_INFO, "signal: changed: MAINUNIT_0 bit 5 TMDSQPCLK_OFF_CHG");
    }
    if ((Changed & HRX_SIG_CHG_TMDSVALID) != 0u) {
        HrxLogLine(HRX_LOG_INFO, "signal: changed: MAINUNIT_2 bit 1 TMDSVALID_STABLE_CHG");
    }
    if ((Changed & HRX_SIG_CHG_CED_CNT0) != 0u) {
        HrxLogLine(HRX_LOG_INFO, "signal: changed: AVPUNIT_0 bit 20 dynamic error count 0");
    }
    if ((Changed & HRX_SIG_CHG_CED_CNT1) != 0u) {
        HrxLogLine(HRX_LOG_INFO, "signal: changed: AVPUNIT_0 bit 21 dynamic error count 1");
    }
    if ((Changed & HRX_SIG_CHG_CED_CNT2) != 0u) {
        HrxLogLine(HRX_LOG_INFO, "signal: changed: AVPUNIT_0 bit 22 dynamic error count 2");
    }
    if ((Changed & HRX_SIG_CHG_TIMING_DIFF) != 0u) {
        HrxLogLine(HRX_LOG_INFO,
                   "signal: changed: the timing read differs from the locked one: %s locked %llu, now %llu",
                   HrxSignalDiffName(Diff->Field), (ULONG64)Diff->Locked, (ULONG64)Diff->Now);
    }
}

// =====================================================================================================================
// 共享的信号描述
// =====================================================================================================================

// 通知帧写入与缓冲停止 DMA（HRX-CAP-FDMA-DMA）：调 hrx_dma.c 的 HrxDmaAbort。信号线程执行
// 动作时已持单飞闸，HrxDmaAbort 不再取闸：中断同步下关 DMA 并把缓冲环置"已中止"，不等中断
// （[HRX-CAP-FDMA] 的"停止"；随后的 HRX_SIG_ACT_RESET_AXI 复位 axi，与主线信号变化时
// 先清 HDMIRX_DMA_EN 再复位的次序相同）。
static VOID HrxSignalStopDmaNotify(PHRX_DEVICE Ctx)
{
    HrxDmaAbort(Ctx);
}

// =====================================================================================================================
// 动作的执行
// =====================================================================================================================

// 等 AVI 信息帧：最多 WaitMs，每 10 ms 查一次状态位；等不到只写日志。
// 固件收不到接收控制器的 hdmi 中断，这里查状态位（registers.md 的"等待锁定与时序识别"）。
// 等待期间不持闸。返回 1 = 继续，0 = 收到退出请求或闸被占。
static int HrxSignalWaitAviInfoFrame(HRX_SIG_EXEC *Ex, uint32_t WaitMs)
{
    uint32_t waited = 0u;
    uint32_t received = 0u;
    NTSTATUS status;

    // 先读一次并清掉状态位：上一次收到的 AVI 信息帧留下的位不算这次等到的。
    (VOID)HrxHwAviInfoFrameStatus(Ex->Ctx, Ex->Snap, &received);
    received = 0u;

    while (waited < WaitMs) {
        if (!HrxSignalGateTake(Ex)) {
            return 0;
        }
        status = HrxHwAviInfoFrameStatus(Ex->Ctx, Ex->Snap, &received);
        if (!NT_SUCCESS(status)) {
            return 1;   // 读不到：按等不到处理，只写日志
        }
        if (received != 0u) {
            break;
        }
        if (!HrxSignalWaitIdle(Ex, HRX_SIG_WAIT_SLICE_MS)) {
            return 0;
        }
        waited += HRX_SIG_WAIT_SLICE_MS;
    }
    if (received == 0u) {
        HrxLogLine(HRX_LOG_WARNING, "signal: no AVI info frame within %u ms", waited);
    }
    return 1;
}

// 置 HPD 之前补足 143 ms：距最近一次撤销不足 143 ms 时等到满（撤销时刻记在 HpdRevokeTime，
// 上电后从未撤销过时该值为 0，等待由它算出——上电后 HPD 本来就是撤销态）。写法照诊断路径
// 的 HPD 属性处理函数（hrx_diag.c 的 HrxDiagHpdHandler）：用 KeQueryInterruptTime 算差值。
// 等待期间不持闸（与其它等待一样），等完由调用方重新取闸。返回 1 = 可以置位，0 = 收到退出请求。
static int HrxSignalHpdAssertWait(HRX_SIG_EXEC *Ex)
{
    ULONGLONG revokeTime;
    ULONGLONG now;
    ULONGLONG elapsed;
    ULONGLONG needMs = 143u;
    ULONGLONG waitMs;
    KIRQL irql;

    KeAcquireSpinLock(&Ex->Ctx->CtlLock, &irql);
    revokeTime = Ex->Ctx->HpdRevokeTime;
    KeReleaseSpinLock(&Ex->Ctx->CtlLock, irql);

    now = KeQueryInterruptTime();
    elapsed = now - revokeTime;
    if (elapsed >= needMs * 10000u) {
        return 1;
    }
    // 不足 143 ms：等到满（毫秒数向上取整，多等 1 ms）。
    waitMs = (needMs * 10000u - elapsed) / 10000u + 1u;
    HrxLogLine(HRX_LOG_INFO, "signal: hpd: waiting %llu ms since the last revoke",
               (ULONG64)waitMs);
    if (!HrxSignalWaitIdle(Ex, (uint32_t)waitMs)) {
        return 0;
    }
    return 1;
}

// 诊断请求 replug 是否已登记：持 CtlLock 读 Pending，信号线程在每一轮取到单飞闸之后、
// 做任何 5V 或状态机动作之前调用。参数与完成字段都由诊断 handler 与信号线程在 CtlLock 内
// 拷入拷出；handler 不取单飞闸、只等完成事件（见 hrx_diag.c 的 ReplugHandler）。
static int HrxSignalReplugPending(PHRX_DEVICE Ctx)
{
    KIRQL irql;
    uint32_t pending;

    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    pending = Ctx->ReplugPending;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    return (pending != 0u) ? 1 : 0;
}

// 完成一次 replug（信号线程持单飞闸执行）：按请求的变体写 EDID（HrxHwEdidWrite /
// HrxHwEdidWriteVariant 内部先撤销 HPD、再写 256 字节并两遍回读校验），按不短于 143 ms 的
// 低电平等（LowMs 已由 handler 按 HRX_REPLUG_LOW_MIN_MS 规整），再置 HPD。写与置位期间不持
// CtlLock，闸一直在这个函数手里；等待用 HrxSignalWaitMs，退出请求能打断它。
// 成功后清 Pending、置 ReplugTrack，由其后各轮的状态机记录失锁/重锁/就绪（HrxSignalReplugTrack）；
// 不在这里置完成事件——handler 要等到就绪或超时。失败（退出、写入校验不一致、置位失败）也清
// Pending 并置完成事件，handler 读 Result 后返回。释放闸由调用方（本轮的动作循环）做。
// InFlight 由 handler 在拷出之后清，因此读到完成事件之前第二个请求仍是 BUSY。
static VOID HrxSignalReplugRun(PHRX_DEVICE Ctx, HRX_SIG_EXEC *Ex)
{
    uint8_t image[HRX_EDID_SIZE];
    ULONGLONG revokeBefore;
    ULONGLONG revokeAfter;
    ULONGLONG now;
    uint32_t lowMs;
    uint32_t variant;
    uint32_t seq;
    uint32_t startMs;
    uint32_t profile;
    uint32_t badOffset = 0u;
    uint32_t revokeMs = 0u;
    uint32_t assertMs = 0u;
    uint32_t waitMs;
    uint32_t block0;
    uint32_t block1;
    uint32_t parseOk = 0u;
    uint32_t generation;
    uint32_t nowSeq = 0u;
    KIRQL irql;
    NTSTATUS status;

    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    lowMs = Ctx->ReplugLowMs;
    variant = Ctx->ReplugVariant;
    seq = Ctx->ReplugSeq;
    startMs = Ctx->ReplugStartMs;
    profile = Ctx->EdidProfile;
    revokeBefore = Ctx->HpdRevokeTime;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    if (lowMs < HRX_REPLUG_LOW_MIN_MS) {
        lowMs = HRX_REPLUG_LOW_MIN_MS;
    }
    HrxLogLine(HRX_LOG_INFO, "replug %u: start (low %u ms, variant %u, profile %u)", seq, lowMs, variant,
               (variant == HRX_EDID_VARIANT_DEFAULT) ? profile : 0u);
    // 写接收控制器的任何寄存器之前重读快照（守卫的"能否访问"按这一份判定）。
    HrxHwSnapshot(Ctx, Ex->Snap);

    if (variant == HRX_EDID_VARIANT_DEFAULT) {
        if (HrxBuildEdid(profile, image) != 0) {
            status = STATUS_INVALID_PARAMETER;
        } else {
            status = HrxHwEdidWrite(Ctx, Ex->Snap, profile, &badOffset);
        }
    } else if (variant < HRX_EDID_VARIANT_COUNT) {
        profile = 0u;
        if (HrxBuildEdidVariant(variant, image) != 0) {
            status = STATUS_INVALID_PARAMETER;
        } else {
            status = HrxHwEdidWriteVariant(Ctx, Ex->Snap, variant, &badOffset);
        }
    } else {
        status = STATUS_INVALID_PARAMETER;
    }

    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    revokeAfter = Ctx->HpdRevokeTime;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    if (revokeAfter != revokeBefore) {
        revokeMs = HrxElapsedMsFrom100ns(revokeAfter, startMs);
    }
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_WARNING, "replug %u: EDID write failed (status 0x%08X, first bad offset %u), HPD stays revoked",
                   seq, status, badOffset);
        goto Failed;
    }
    // 低电平自写入时的撤销起算：不足 LowMs 时等到满（毫秒向上取整）。闸一直持在手里，等待
    // 期间不取 CtlLock；等待被退出请求打断时按失败收尾。
    now = KeQueryInterruptTime();
    waitMs = 0u;
    if (now > revokeAfter) {
        uint32_t elapsedMs = (uint32_t)((now - revokeAfter) / 10000ull);

        if (elapsedMs < lowMs) {
            waitMs = lowMs - elapsedMs + 1u;
        }
    }
    if (waitMs != 0u) {
        HrxLogLine(HRX_LOG_INFO, "replug %u: low for %u more ms (requested %u)", seq, waitMs, lowMs);
        if (!HrxSignalWaitMs(Ctx, waitMs)) {
            status = STATUS_CANCELLED;
            goto Failed;
        }
    } else if ((now - revokeAfter) < (ULONGLONG)HRX_REPLUG_LOW_MIN_MS * 10000ull) {
        // 写入与校验很快、LowMs 也小于 143 ms 的情形（handler 已规整，这里再保底）。
        uint32_t restMs = (uint32_t)(((ULONGLONG)HRX_REPLUG_LOW_MIN_MS * 10000ull - (now - revokeAfter)) / 10000ull) + 1u;

        if (!HrxSignalWaitMs(Ctx, restMs)) {
            status = STATUS_CANCELLED;
            goto Failed;
        }
    }
    // 等完之后重读快照再置位（"能否访问"按这一份判定）。
    HrxHwSnapshot(Ctx, Ex->Snap);
    status = HrxHwHpdSet(Ctx, Ex->Snap, 1u);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_WARNING, "replug %u: HPD assert failed (status 0x%08X), HPD stays revoked", seq, status);
        goto Failed;
    }
    assertMs = HrxElapsedMsFrom100ns((uint64_t)HrxSignalNowMs() * 10000ull, startMs);
    block0 = HrxEdidBlockSum(&image[0]);
    block1 = HrxEdidBlockSum(&image[128]);
    parseOk = (uint32_t)HrxEdidParseOk(image);
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    generation = Ctx->Signal.Generation;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    // 写出的是哪一份变体（edid read 回填 Profile 与 Variant；HPD 置位的前提仍是 EdidWritten）。
    // 变体以第 0 档为底，EdidActiveProfile 记 0、EdidActiveVariant 记变体号。
    // 写 shared 之前比较序号：handler 超时后已清 Pending 并登记了新请求（ReplugSeq 已 +1）时，
    // 本次旧 Run 不写 Pending/Track/Result，也不置完成事件；否则会把新请求覆盖掉。
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    nowSeq = Ctx->ReplugSeq;
    if (HrxReplugSeqMatches(seq, nowSeq) == 0u) {
        KeReleaseSpinLock(&Ctx->CtlLock, irql);
        HrxLogLine(HRX_LOG_WARNING, "replug %u: run is stale (ReplugSeq %u), the shared fields of the new"
                   " request are not touched and no completion event is set", seq, nowSeq);
        return;
    }
    Ctx->EdidWritten = 1u;
    Ctx->EdidActiveProfile = profile;
    Ctx->EdidActiveVariant = variant;
    Ctx->ReplugRevokeMs = revokeMs;
    Ctx->ReplugAssertMs = assertMs;
    Ctx->ReplugLostMs = 0u;
    Ctx->ReplugRelockMs = 0u;
    Ctx->ReplugReadyMs = 0u;
    Ctx->ReplugBlock0 = block0;
    Ctx->ReplugBlock1 = block1;
    Ctx->ReplugParseOk = parseOk;
    Ctx->ReplugProfile = profile;
    Ctx->ReplugResult = (uint32_t)STATUS_SUCCESS;
    Ctx->ReplugPending = 0u;
    Ctx->ReplugTrack = 1u;
    Ctx->ReplugTrackSeq = seq;
    Ctx->ReplugGeneration = generation;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    HrxLogLine(HRX_LOG_INFO,
               "replug %u: HPD asserted %u ms after the request (revoke at %u ms, low %u ms), EDID variant %u"
               " block sums 0x%02X/0x%02X, parse %s; waiting for lock loss and relock",
               seq, assertMs, revokeMs, lowMs, variant, block0, block1, (parseOk != 0u) ? "ok" : "FAILED");
    return;

Failed:
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    nowSeq = Ctx->ReplugSeq;
    if (HrxReplugSeqMatches(seq, nowSeq) == 0u) {
        KeReleaseSpinLock(&Ctx->CtlLock, irql);
        HrxLogLine(HRX_LOG_WARNING, "replug %u: failed run is stale (ReplugSeq %u), no shared field is"
                   " touched and no completion event is set", seq, nowSeq);
        return;
    }
    Ctx->ReplugResult = (uint32_t)status;
    Ctx->ReplugPending = 0u;
    Ctx->ReplugTrack = 0u;
    Ctx->ReplugRevokeMs = revokeMs;
    Ctx->ReplugAssertMs = assertMs;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    KeSetEvent(&Ctx->ReplugDoneEvent, IO_NO_INCREMENT, FALSE);
}

// 在状态机提交之后记录 replug 的失锁、重锁与就绪时刻（信号线程每一轮调用；Track 为 0 时
// 只做一次持锁读，不改字段）。OldState/NewState 是本轮的转换，ReadyCode 是 HrxReadyUpdate
// 之后的结论（HRX_READY_*）。只记录 ReplugSeq == ReplugTrackSeq 的那一次（超时后新登记的请求
// 已有新序号，旧 Track 不再写任何字段）。就绪时清 Track 并置完成事件；handler 读到 shared
// 时刻后返回。CtlLock 只在这一小段里取，不嵌套 SigLock（调用方先在 SigLock 内读 ReadyCode 与代号再调用）。
static VOID HrxSignalReplugTrack(PHRX_DEVICE Ctx, uint32_t OldState, uint32_t NewState,
                                 uint32_t NowMs, uint32_t Generation, uint32_t ReadyCode)
{
    KIRQL irql;
    uint32_t startMs;
    uint32_t eventMs;
    uint32_t seq = 0u;
    uint32_t lostMs = 0u;
    uint32_t relockMs = 0u;
    uint32_t done = 0u;

    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    if (Ctx->ReplugTrack == 0u || HrxReplugSeqMatches(Ctx->ReplugTrackSeq, Ctx->ReplugSeq) == 0u) {
        KeReleaseSpinLock(&Ctx->CtlLock, irql);
        return;
    }
    startMs = Ctx->ReplugStartMs;
    seq = Ctx->ReplugTrackSeq;
    eventMs = HrxElapsedMsFrom100ns((uint64_t)NowMs * 10000ull, startMs);
    Ctx->ReplugGeneration = Generation;
    if (OldState == HRX_SIG_STATE_LOCKED && NewState != HRX_SIG_STATE_LOCKED && Ctx->ReplugLostMs == 0u) {
        Ctx->ReplugLostMs = eventMs;
    }
    if (Ctx->ReplugLostMs != 0u && NewState == HRX_SIG_STATE_LOCKED && Ctx->ReplugRelockMs == 0u) {
        Ctx->ReplugRelockMs = eventMs;
    }
    if (Ctx->ReplugRelockMs != 0u && ReadyCode == HRX_READY_OK && Ctx->ReplugReadyMs == 0u) {
        Ctx->ReplugReadyMs = eventMs;
        Ctx->ReplugTrack = 0u;
        done = 1u;
    }
    lostMs = Ctx->ReplugLostMs;
    relockMs = Ctx->ReplugRelockMs;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    if (done != 0u) {
        HrxLogLine(HRX_LOG_INFO, "replug %u: ready %u ms after the request (lost %u, relock %u, generation %u)",
                   seq, eventMs, lostMs, relockMs, Generation);
        KeSetEvent(&Ctx->ReplugDoneEvent, IO_NO_INCREMENT, FALSE);
    }
}

// 一个动作的执行结果。PHY 失败与其余没有执行完的情形处置不同（整份换掉这一轮的动作列表），
// 因此从"没有执行完"里单列出来。
#define HRX_SIG_DO_ABORT      0  // 没有执行完：收到退出请求、闸被占或守卫拒绝
#define HRX_SIG_DO_OK         1  // 执行完毕
#define HRX_SIG_DO_PHY_FAILED 2  // 子模块初始化与 PHY 配置失败

// 执行一个动作。返回 HRX_SIG_DO_*。
// 等待类的动作按 hrx_calc.h 的 HrxSignalActionKind 分派：等待期间不持闸，等完重新取闸；
// 等待的毫秒数由 HrxSignalActionWaitMs 给出。其余动作按各自的一步处理。
static int HrxSignalDoAction(HRX_SIG_EXEC *Ex, uint32_t Action)
{
    NTSTATUS status;
    uint32_t waitMs;

    if (HrxSignalActionKind(Action) == HRX_SIG_KIND_WAIT) {
        waitMs = HrxSignalActionWaitMs(Action);

        if (Action == HRX_SIG_ACT_WAIT_AVI_INFOFRAME) {
            if (!HrxSignalWaitAviInfoFrame(Ex, waitMs)) {
                return HRX_SIG_DO_ABORT;
            }
        } else {
            // 等 50 ms：进入锁定序列与信号变化后重新初始化都用它。等待期间不持闸。
            if (!HrxSignalWaitIdle(Ex, waitMs)) {
                return HRX_SIG_DO_ABORT;
            }
        }
        if (!HrxSignalGateTake(Ex)) {
            return HRX_SIG_DO_ABORT;
        }
        return HRX_SIG_DO_OK;
    }

    switch (Action) {
    case HRX_SIG_ACT_SET_HPD:
    {
        uint32_t edidWritten;
        uint32_t hpdLevel;
        KIRQL irql;

        // 置 HPD 的前提：EDID 已写入并核对过（[HRX-CAP-CTRL] 的"HPD"表）。没有就不写寄存器，
        // 这一轮当作接上失败处理：状态与两个计数不变，下一个周期重新判定。
        KeAcquireSpinLock(&Ex->Ctx->CtlLock, &irql);
        edidWritten = Ex->Ctx->EdidWritten;
        KeReleaseSpinLock(&Ex->Ctx->CtlLock, irql);
        if (edidWritten == 0u) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "signal: hpd edid",
                             "signal: hpd assert skipped: EdidWritten %u (EDID not written and"
                             " verified), this round is skipped", edidWritten);
            return HRX_SIG_DO_ABORT;
        }
        // 置位前距最近一次撤销不足 143 ms 时补足等待（等待期间不持闸，等完重新取闸）。
        if (!HrxSignalHpdAssertWait(Ex)) {
            return HRX_SIG_DO_ABORT;
        }
        if (!HrxSignalGateTake(Ex)) {
            return HRX_SIG_DO_ABORT;
        }
        // 等待之后重读快照：读写接收控制器的任何寄存器之前重读（"能否访问"按这一份判定）。
        HrxHwSnapshot(Ex->Ctx, Ex->Snap);
        status = HrxHwHpdSet(Ex->Ctx, Ex->Snap, 1u);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        KeAcquireSpinLock(&Ex->Ctx->CtlLock, &irql);
        hpdLevel = Ex->Ctx->HpdLevel;
        KeReleaseSpinLock(&Ex->Ctx->CtlLock, irql);
        HrxLogLine(HRX_LOG_INFO, "signal: hpd asserted (level %u)", hpdLevel);
        break;
    }

    case HRX_SIG_ACT_INIT_SUBMODULE:
        // 子模块初始化与 PHY 配置：HrxHwPhyConfigure 一次做完 22 步一次性初始化（每次上电
        // 的第一次）与 41 步 PHY 配置，其中第 11 步置 POWERPROVIDED（[HRX-CAP-CTRL] 的
        // "PHY 与子模块"）。线程不另写一份 PHY 序列。失败时不在这里写日志：该函数已写好
        // 汇总行或守卫的原因；返回 PHY 失败，由本轮的动作循环改按一次失败处理
        // （hrx_calc.h 的 HrxSignalPhyFailed），不等锁定上限。
        {
            HRX_PHY_PLAN plan;
            HRX_PHY_RESULT result;

            status = HrxHwPhyConfigure(Ex->Ctx, Ex->Snap, &plan, &result);
            if (!NT_SUCCESS(status)) {
                return HRX_SIG_DO_PHY_FAILED;
            }
        }
        break;

    case HRX_SIG_ACT_POWER_PROVIDED:
        // POWERPROVIDED 置 1：PHY 步骤表的第 11 步也写这一位，这里再写一次是幂等的。
        status = HrxHwPowerProvidedSet(Ex->Ctx, Ex->Snap, 1u);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        break;

    case HRX_SIG_ACT_PHY_CONFIG:
        // PHY 配置已随子模块初始化那一步的 HrxHwPhyConfigure 一起执行（同一张 41 步表），
        // 这里不重复执行。
        break;

    case HRX_SIG_ACT_UNPLUG:
        // 拔出处理：POWERPROVIDED 清 0，PHY 进入关闭。
        status = HrxHwUnplugHandle(Ex->Ctx, Ex->Snap);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        break;

    case HRX_SIG_ACT_CLEAR_HPD:
    {
        uint32_t hpdLevel;
        KIRQL irql;

        // 撤销 HPD：HPDLOW 置 1、CORE_CONFIG 写 0，记下时刻（[HRX-CAP-CTRL] 的"HPD"表）。
        status = HrxHwHpdSet(Ex->Ctx, Ex->Snap, 0u);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        KeAcquireSpinLock(&Ex->Ctx->CtlLock, &irql);
        hpdLevel = Ex->Ctx->HpdLevel;
        KeReleaseSpinLock(&Ex->Ctx->CtlLock, irql);
        HrxLogLine(HRX_LOG_INFO, "signal: hpd revoked (level %u)", hpdLevel);
        break;
    }

    case HRX_SIG_ACT_DATAPATH_RESET:
        // 写 DATAPATH_SWRESETREQ：锁定后复位数据通路。
        status = HrxHwDatapathReset(Ex->Ctx, Ex->Snap);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        break;

    case HRX_SIG_ACT_DECODE_TIMING:
    {
        HRX_LOCK_CONDITION lock;
        uint32_t reason;

        // 识别时序与色彩格式：重读一次原始读数再解码——进入锁定的序列里，写数据通路的
        // 复位、等 AVI 信息帧与等 50 ms 都在前，读数要取这之后的那一份（AVI 信息帧的量化
        // 范围在其中）。锁定条件与合理性检查都按这一份判定；通过时记下这份读数，由一轮末尾
        // 的提交与状态一起发布，不通过时本轮留在 WAIT（hrx_calc.h 的 HrxSignalCommit）。
        status = HrxHwSignalRawRead(Ex->Ctx, Ex->Snap, Ex->Raw);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        HrxSignalDecode(Ex->Raw, Ex->Decoded);
        HrxSignalLockCondition(Ex->Raw, &lock);
        reason = HrxSignalTimingReason(Ex->Decoded);
        if (lock.All == 0u || reason != HRX_SIG_REASON_NONE) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "signal: decode after reset",
                             "signal: the reading after the datapath reset is not usable"
                             " (tmds valid %u, dma lock %u, tmds clock %u, timing reason %u: %s),"
                             " staying in WAIT", lock.TmdsValidStable, lock.DmaLock,
                             lock.TmdsClockLocked, reason, HrxSignalReasonText(reason));
            break;
        }
        Ex->LockedSig = *Ex->Decoded;
        Ex->DecodeLocked = 1u;
        break;
    }

    case HRX_SIG_ACT_REREAD_TIMING:
        // 合理性检查不通过：重读一次原始读数并重新解码（下一次判定在 10 ms 后）。
        // 本轮识别时序已经通过时不再重读，也不翻转同步极性（下一个动作）。
        if (Ex->DecodeLocked != 0u) {
            break;
        }
        status = HrxHwSignalRawRead(Ex->Ctx, Ex->Snap, Ex->Raw);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        HrxSignalDecode(Ex->Raw, Ex->Decoded);
        break;

    case HRX_SIG_ACT_FLIP_SYNC_POLARITY:
        // 第 10 次重读时翻转同步极性的覆盖。
        if (Ex->DecodeLocked != 0u) {
            break;
        }
        status = HrxHwSyncPolarityToggle(Ex->Ctx, Ex->Snap);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        break;

    case HRX_SIG_ACT_CLEAR_SIGNAL:
        // 信号描述置为"无信号"、代号加 1：在一轮末尾与状态一起提交。
        Ex->Cleared = 1u;
        break;

    case HRX_SIG_ACT_STOP_DMA:
        // 通知帧写入与缓冲停止 DMA：本线程持闸，HrxDmaAbort 同步关闭（HRX-CAP-FDMA-DMA）。
        HrxSignalStopDmaNotify(Ex->Ctx);
        break;

    case HRX_SIG_ACT_RESET_AXI:
        // 复位 axi：脉冲 CRU 的 SOFTRST_CON(61) 的 bit9，150 µs 后撤销。
        HrxHwAxiReset(Ex->Ctx);
        break;

    case HRX_SIG_ACT_SET_TMDS_RATIO:
        // 按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO。
        status = HrxHwTmdsRatioSet(Ex->Ctx, Ex->Snap);
        if (!NT_SUCCESS(status)) {
            return HRX_SIG_DO_ABORT;
        }
        break;

    case HRX_SIG_ACT_LOG_REASON:
        // 写未锁定的原因：连续失败里只写第一次（状态机只在这一刻给出这个动作），其后只计数。
        HrxLogLine(HRX_LOG_WARNING,
                   "signal: not locked: %s (tmds valid %u, dma lock %u, tmds clock %u)",
                   HrxSignalReasonText(Ex->Out->Reason), Ex->Lock->TmdsValidStable,
                   Ex->Lock->DmaLock, Ex->Lock->TmdsClockLocked);
        HrxSignalLogTimingReason(Ex->Decoded, Ex->Out->Reason);
        break;

    default:
        break;
    }
    return HRX_SIG_DO_OK;
}

// =====================================================================================================================
// 运行时调试开关（诊断属性 DEBUG；[HRX-CAP-CTRL] 的"计数、事件环与调试开关"）
// =====================================================================================================================

// 已到期而还没清：清 0 并写一行。线程与查询谁先看到谁写（比较交换只成功一次）。返回仍有效的
// 到期时刻，关着或刚到期时 0。
static LONG64 HrxDebugCheck(PHRX_DEVICE Ctx, ULONGLONG Now)
{
    LONG64 until = InterlockedCompareExchange64(&Ctx->DebugUntil, 0, 0);

    if (until != 0 && HrxDebugActive((uint64_t)until, Now) == 0u) {
        if (InterlockedCompareExchange64(&Ctx->DebugUntil, 0, until) == until) {
            HrxLogLine(HRX_LOG_INFO, "debug: off (expired after %ld s)",
                       InterlockedCompareExchange(&Ctx->DebugSeconds, 0, 0));
        }
        return 0;
    }
    return until;
}

VOID HrxDebugSet(PHRX_DEVICE Ctx, uint32_t Seconds)
{
    ULONGLONG now = KeQueryInterruptTime();
    LONG64 old;

    if (Seconds > HRX_DEBUG_SECONDS_MAX) {
        Seconds = HRX_DEBUG_SECONDS_MAX;
    }
    if (Seconds == 0u) {
        old = InterlockedExchange64(&Ctx->DebugUntil, 0);
        if (old != 0) {
            HrxLogLine(HRX_LOG_INFO, "debug: off (requested, %u ms were left)",
                       HrxDebugRemainingMs((uint64_t)old, now));
        }
        return;
    }
    InterlockedExchange(&Ctx->DebugSeconds, (LONG)Seconds);
    InterlockedExchange64(&Ctx->DebugUntil, (LONG64)HrxDebugUntil(now, Seconds));
    HrxLogLine(HRX_LOG_INFO,
               "debug: on for %u s (raw readings on change, pin stage timings and audio level every second)",
               Seconds);
    // 唤醒信号线程：这一轮就写第一份原始读数，不等到下一个轮询周期。
    KeSetEvent(&Ctx->SigRequestEvent, IO_NO_INCREMENT, FALSE);
}

uint32_t HrxDebugQuery(PHRX_DEVICE Ctx, uint32_t *RemainingMs)
{
    ULONGLONG now = KeQueryInterruptTime();
    LONG64 until = HrxDebugCheck(Ctx, now);

    *RemainingMs = HrxDebugRemainingMs((uint64_t)until, now);
    return HrxDebugActive((uint64_t)until, now);
}

// 一个阶段的耗时汇总写进 Buf 末尾："<名字> n=<帧数> avg=<平均> max=<最长> us"。
static VOID HrxDebugStageText(PCHAR Buf, size_t Cb, PCSTR Name, const HRX_STAGE_TIMING *T)
{
    size_t used = 0;

    if (!NT_SUCCESS(RtlStringCbLengthA(Buf, Cb, &used)) || used + 1u >= Cb) {
        return;
    }
    (VOID)RtlStringCbPrintfA(Buf + used, Cb - used, " %s n=%u avg=%llu max=%u us,", Name, T->Count,
                             (T->Count != 0u) ? (ULONG64)(T->TotalUs / T->Count) : 0ull, T->MaxUs);
}

// 引脚的分段耗时：引脚每结算一秒（RateLastSecondTime 变化）写一行，读数持 RingLock 拷出。
static VOID HrxDebugPinDump(PHRX_DEVICE Ctx)
{
    HRX_PIN_RATE_REPORT rate;
    HRX_STAGE_TIMING conv;
    HRX_STAGE_TIMING cache;
    HRX_STAGE_TIMING wait;
    HRX_STAGE_TIMING sched;
    uint64_t rateTime;
    CHAR text[256];
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->RingLock, &irql);
    rate = Ctx->RateLastSecond;
    rateTime = Ctx->RateLastSecondTime;
    conv = Ctx->ConvTiming;
    cache = Ctx->CacheTiming;
    wait = Ctx->WaitTiming;
    sched = Ctx->SchedTiming;
    KeReleaseSpinLock(&Ctx->RingLock, irql);
    if (rateTime == 0ull || rateTime == Ctx->DebugPinTime) {
        return;
    }
    Ctx->DebugPinTime = rateTime;
    text[0] = '\0';
    HrxDebugStageText(text, sizeof(text), "conv", &conv);
    HrxDebugStageText(text, sizeof(text), "cache", &cache);
    HrxDebugStageText(text, sizeof(text), "wait", &wait);
    HrxDebugStageText(text, sizeof(text), "sched", &sched);
    HrxLogLine(HRX_LOG_DEBUG,
               "pin.dump stages: last second %u.%02u fps, input %llu, conversion max %u us, dropped %llu,"
               " fifo overflow %llu; since start:%s",
               rate.CentiFps / 100u, rate.CentiFps % 100u, (ULONG64)rate.Input, rate.ConvMaxUs,
               (ULONG64)rate.Dropped, (ULONG64)rate.FifoOverflow, text);
}

// 音频电平：每 HRX_DEBUG_PERIOD_MS 写一行（接收控制器一侧的 FIFO 与微调读数、输入音频驱动的电平报告）。
static VOID HrxDebugAudioDump(PHRX_DEVICE Ctx, uint32_t NowMs)
{
    HRX_AUDIO aud;
    HRX_AUDIO_LEVEL_MSG level;
    uint32_t age = 0u;
    KIRQL irql;

    if (Ctx->DebugAudioMs != 0u && (uint32_t)(NowMs - Ctx->DebugAudioMs) < HRX_DEBUG_PERIOD_MS) {
        return;
    }
    Ctx->DebugAudioMs = (NowMs != 0u) ? NowMs : 1u;
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    aud = Ctx->Audio;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (HrxAudioIfGetLevel(&level, &age) == 0) {
        HrxLogLine(HRX_LOG_DEBUG,
                   "audio.dump level: valid %u rate %u fifo %u ovf %u unf %u resets %u ppm %d;"
                   " input level: no report from the input audio driver",
                   aud.Valid, aud.SampleRate, aud.FifoLevel, aud.OvfCount, aud.UnfCount, aud.ResetCount, aud.Ppm);
        return;
    }
    HrxLogLine(HRX_LOG_DEBUG,
               "audio.dump level: valid %u rate %u fifo %u ovf %u unf %u resets %u ppm %d;"
               " input level (%s, %u ms ago): samples %u nonzero %u peak %u, to ACX nonzero %u peak %u",
               aud.Valid, aud.SampleRate, aud.FifoLevel, aud.OvfCount, aud.UnfCount, aud.ResetCount, aud.Ppm,
               (level.Source == HRX_AUDIO_LEVEL_SRC_PROBE) ? "probe" : "recording", age, level.Samples,
               level.RingNonzero, level.RingPeak, level.AcxNonzero, level.AcxPeak);
}

// 信号线程每轮读到原始读数之后调用：开着时写三类转储，每类一行 "D hdmirx: <模块>.dump <段>: …"。
// 原始读数：打开后的首轮必写，此后读数变化才写，两次至少相隔 HRX_DEBUG_RAW_MIN_MS（hrx_calc.h
// 的 HrxDebugRawDue），间隔内的变化次数写进下一份。AVI 信息帧的 10 个字节取自同一份读数，不另读
// 寄存器：调试开关不改变线程的寄存器访问。到期在这里或查询时关掉。
static VOID HrxDebugRound(PHRX_DEVICE Ctx, const HRX_SIGNAL_RAW *Raw, uint32_t State, uint32_t NowMs)
{
    LONG64 until = HrxDebugCheck(Ctx, KeQueryInterruptTime());
    uint8_t avi[HRX_SIG_AVI_BYTES];
    uint32_t first;

    if (until == 0) {
        // 关着：清掉上一次打开留下的基准，下次打开后的首轮就写原始读数与音频电平。
        Ctx->DebugSeen = 0;
        Ctx->DebugRawChanges = 0u;
        Ctx->DebugAudioMs = 0u;
        return;
    }
    first = (until != Ctx->DebugSeen) ? 1u : 0u;
    Ctx->DebugSeen = until;
    if (first == 0u && RtlCompareMemory(Raw, &Ctx->DebugRaw, sizeof(*Raw)) != sizeof(*Raw)) {
        Ctx->DebugRawChanges++;
    }
    Ctx->DebugRaw = *Raw;
    if (HrxDebugRawDue(first, Ctx->DebugRawChanges, NowMs, Ctx->DebugRawMs) != 0u) {
        HrxLogLine(HRX_LOG_DEBUG,
                   "signal.dump raw: %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X"
                   " (state %u, changes %u since the last dump)",
                   Raw->MainUnitStatus, Raw->DmaStatus10, Raw->CmuStatus, Raw->CmuTmdsQpClkFreq, Raw->DmaStatus2,
                   Raw->DmaStatus3, Raw->DmaStatus4, Raw->DmaStatus5, Raw->DmaStatus11, Raw->DeframerStatus,
                   Raw->AviPh2_1, Raw->AviPb3_0, Raw->AviPb7_4, Raw->ScdcRegbankStatus1, State,
                   Ctx->DebugRawChanges);
        HrxSignalAviBytes(Raw, avi);
        HrxLogLine(HRX_LOG_DEBUG, "signal.dump avi: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                   avi[0], avi[1], avi[2], avi[3], avi[4], avi[5], avi[6], avi[7], avi[8], avi[9]);
        // 信号源属性的 16 个寄存器字（HRX_SIGNAL_RAW 第 15 个字段起的次序）。
        HrxLogLine(HRX_LOG_DEBUG,
                   "signal.dump source: %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X"
                   " %08X %08X",
                   Raw->AviPb11_8, Raw->AviPb15_12, Raw->AviPb19_16, Raw->AviPb23_20, Raw->AviPb27_24,
                   Raw->AudPh2_1, Raw->AudPb3_0, Raw->AudPb7_4, Raw->DrmPh2_1, Raw->DrmPb3_0, Raw->Hdcp14Status,
                   Raw->Hdcp2Status, Raw->HdcpIntStatus, Raw->CedDynStatus1, Raw->CedDynStatus2,
                   Raw->DescrandStatus);
        Ctx->DebugRawChanges = 0u;
        Ctx->DebugRawMs = NowMs;
    }
    HrxDebugPinDump(Ctx);
    HrxDebugAudioDump(Ctx, NowMs);
}

// =====================================================================================================================
// 一轮的判定
// =====================================================================================================================

// 状态机的一轮：读 5V 与原始读数、判定状态机、执行动作、更新信号描述与共享的计数。
static VOID HrxSignalRound(PHRX_DEVICE Ctx, uint32_t FiveVEvent)
{
    HRX_SNAPSHOT snap;
    HRX_SIGNAL_RAW raw;
    HRX_SIGNAL decoded;
    HRX_LOCK_CONDITION lock;
    HRX_SIG_INPUT in;
    HRX_SIG_OUTPUT out;
    HRX_SIG_ROUND round;
    HRX_SIG_COMMIT commit;
    HRX_SIG_DIFF diff;
    HRX_SIG_EXEC ex;
    HRX_SIGNAL lockedSig;
    uint32_t samples[HRX_FIVEV_SAMPLES];
    uint32_t valid = 0u;
    uint32_t fiveV;
    uint32_t changed = 0u;
    uint32_t scdcChanged = 0u;
    uint32_t state;
    uint32_t failCount;
    uint32_t timingRetry;
    uint32_t generation;
    uint32_t stateTime;
    uint32_t fiveVTime;
    uint32_t nextWaitMs;
    uint32_t sampleFiveV = 0u;
    uint32_t fiveVDebounceMs;
    uint32_t now;
    uint32_t dviMode;
    uint32_t i;
    uint32_t redo;
    uint32_t replanned = 0u;
    int ran;
    KIRQL irql;
    NTSTATUS status;

    RtlZeroMemory(&in, sizeof(in));
    RtlZeroMemory(&out, sizeof(out));
    RtlZeroMemory(&round, sizeof(round));
    RtlZeroMemory(&decoded, sizeof(decoded));
    RtlZeroMemory(&diff, sizeof(diff));

    // 共享字段在锁内复制一份（读者复制一份后释放）。
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    state = Ctx->SignalState;
    failCount = Ctx->SignalFailCount;
    timingRetry = Ctx->SignalTimingRetry;
    fiveV = Ctx->SignalFiveV;
    stateTime = Ctx->SignalStateTime;
    fiveVTime = Ctx->SignalFiveVTime;
    lockedSig = Ctx->Signal;          // LOCKED 时是锁定时发布的那一份，供比较
    KeReleaseSpinLock(&Ctx->SigLock, irql);

    now = HrxSignalNowMs();
    nextWaitMs = HrxSignalStatePollMs(state);

    // 退出请求：这一轮不再做硬件访问。登记过的 replug 在这里取消（handler 同时等退出事件，
    // 会被打断返回；清 Pending 让下次启动从干净状态开始，完成事件置位后由下一次请求清）。
    if (InterlockedCompareExchange(&Ctx->SignalExitRequested, 0, 0) != 0) {
        uint32_t pending;

        KeAcquireSpinLock(&Ctx->CtlLock, &irql);
        pending = Ctx->ReplugPending;
        if (pending != 0u) {
            Ctx->ReplugPending = 0u;
            Ctx->ReplugTrack = 0u;
            Ctx->ReplugInFlight = 0u;   // 线程退出、handler 也会被退出事件唤醒并返回
            Ctx->ReplugResult = (uint32_t)STATUS_CANCELLED;
        }
        KeReleaseSpinLock(&Ctx->CtlLock, irql);
        if (pending != 0u) {
            KeSetEvent(&Ctx->ReplugDoneEvent, IO_NO_INCREMENT, FALSE);
        }
        HrxSignalPlanRound(NULL, 0u, 1u, nextWaitMs, &round);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->SignalNextWaitMs = round.NextWaitMs;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        return;
    }

    // 单飞闸：闸被诊断操作占着时跳过这一轮的动作，状态与两个计数不变，下一个周期重新判定。
    if (!HrxSignalGateAcquire()) {
        HrxSignalPlanRound(NULL, 1u, 0u, nextWaitMs, &round);
        HrxLogRejectOnce(HRX_LOG_WARNING, "signal: another operation is running",
                         "signal: another operation is running, this round is skipped (state %u)",
                         state);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->SignalNextWaitMs = round.NextWaitMs;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        return;
    }

    ex.Ctx = Ctx;
    ex.Snap = &snap;
    ex.Raw = &raw;
    ex.Decoded = &decoded;
    ex.Lock = &lock;
    ex.Out = &out;
    ex.Gate = 1u;
    ex.DecodeLocked = 0u;
    ex.Cleared = 0u;
    RtlZeroMemory(&ex.LockedSig, sizeof(ex.LockedSig));

    // 诊断请求 replug：闸已在本轮取到，先执行 HPD 脉冲，这一轮不做 5V 去抖与状态机动作。
    // 执行完之后放闸并把下一轮的等待缩短到锁定轮询（20 ms），让状态机尽快记录失锁、重锁与就绪。
    if (HrxSignalReplugPending(Ctx)) {
        HrxSignalReplugRun(Ctx, &ex);
        HrxSignalGateDrop(&ex);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->SignalNextWaitMs = HRX_SIG_LOCKED_POLL_MS;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        return;
    }

    // 5V 去抖：按 5V 的 GPIO 中断是否连接分档；收到 5V 变化的通知后 10 ms 再去抖。
    // 等待期间不持闸。
    fiveVDebounceMs = (Ctx->FiveVConnected != 0) ? HRX_SIG_FIVEV_DEBOUNCE_MS
                                                : HRX_SIG_FIVEV_DEBOUNCE_POLL_MS;
    if (FiveVEvent != 0u) {
        HrxSignalGateDrop(&ex);
        if (!HrxSignalWaitMs(Ctx, HRX_SIG_FIVEV_NOTIFY_MS)) {
            return;
        }
        if (!HrxSignalGateAcquire()) {
            HrxSignalPlanRound(NULL, 1u, 0u, nextWaitMs, &round);
            KeAcquireSpinLock(&Ctx->SigLock, &irql);
            Ctx->SignalNextWaitMs = round.NextWaitMs;
            KeReleaseSpinLock(&Ctx->SigLock, irql);
            return;
        }
        ex.Gate = 1u;
        sampleFiveV = 1u;
    } else if ((now - fiveVTime) >= fiveVDebounceMs) {
        sampleFiveV = 1u;
    }
    if (sampleFiveV != 0u) {
        status = HrxHwFiveVSample(Ctx, samples, &valid);
        if (!NT_SUCCESS(status) || valid == 0u) {
            // 采样失败：保留上一次的 5V 值并跳过本轮（与下面读数失败的处置一致）。
            // 采样失败不等于没有 5V，按"没有 5V"处理会误做拔出（[HRX-CAP-CTRL] 的"HPD"一节
            // 已区分这两件事）。去抖的时刻不更新，下一轮重试采样。
            HrxLogRejectOnce(HRX_LOG_WARNING, "signal: fivev sample",
                             "signal: fivev sample failed (status 0x%08X, valid %u),"
                             " keep the last value %u, this round is skipped",
                             status, valid, fiveV);
            HrxSignalGateDrop(&ex);
            KeAcquireSpinLock(&Ctx->SigLock, &irql);
            Ctx->SignalNextWaitMs = nextWaitMs;
            Ctx->SignalFiveV = fiveV;
            Ctx->SignalFiveVTime = fiveVTime;
            KeReleaseSpinLock(&Ctx->SigLock, irql);
            return;
        }
        {
            uint32_t wasFiveV = fiveV;

            fiveV = (uint32_t)HrxFiveVDebounce(samples);
            // 就绪结论的"5V 之后多久锁定"从 5V 由无变有的这一刻算起。
            if (fiveV == 0u) {
                Ctx->FiveVRiseMs = 0u;
            } else if (wasFiveV == 0u || Ctx->FiveVRiseMs == 0u) {
                Ctx->FiveVRiseMs = (now != 0u) ? now : 1u;
            }
        }
        fiveVTime = now;
        // 这一次的十个采样留给就绪结论（代码 5 时写进结论，判"没有 5V"不必另读 hrxdiag 5v）。
        // 去抖结论同时计入 5V 的上升与下降（与上次计入的电平比，本轮之后早退也不会重计）。
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        RtlCopyMemory(Ctx->SignalFiveVSample, samples, sizeof(Ctx->SignalFiveVSample));
        Ctx->SignalFiveVSampled = 1u;
        Ctx->SignalFiveVSampleMs = now;
        HrxSignalCountFiveV(&Ctx->SigCount, fiveV);
        KeReleaseSpinLock(&Ctx->SigLock, irql);
    }

    // 原始读数：读之前"能否访问"通过（守卫在 hrx_hw.c 的 HrxHwSignalRawRead 里）。
    HrxHwSnapshot(Ctx, &snap);
    status = HrxHwSignalRawRead(Ctx, &snap, &raw);
    if (!NT_SUCCESS(status)) {
        // 读不到：不判定状态机，状态不变，下一个周期重来。
        HrxSignalGateDrop(&ex);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->SignalNextWaitMs = nextWaitMs;
        Ctx->SignalFiveV = fiveV;
        Ctx->SignalFiveVTime = fiveVTime;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        return;
    }

    // 原始读数发布给诊断属性：读成功后立即复制一份，本轮其后早退时诊断也拿得到这一次的值；
    // 读失败时保留上一份。只复制结构，不访问硬件。
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    Ctx->SignalRaw = raw;
    Ctx->SignalTmdsZeroSince = HrxTmdsZeroSince(Ctx->SignalTmdsZeroSince, raw.CmuTmdsQpClkFreq, now);
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    // 调试开关开着时转储这一份读数与引脚、音频的读数（只写日志，不访问硬件）。
    HrxDebugRound(Ctx, &raw, state, now);

    // 信号变化的状态位与 SCDC 的时钟比变化：读后写清除寄存器。
    status = HrxHwSignalStatusRead(Ctx, &snap, &changed, &scdcChanged);
    if (!NT_SUCCESS(status)) {
        changed = 0u;
        scdcChanged = 0u;
    }

    HrxSignalLockCondition(&raw, &lock);
    HrxSignalDecode(&raw, &decoded);

    // 已锁定时另比较一次锁定时发布的信号描述：只比较稳定信号下不变的字段，像素时钟带容差
    // （hrx_calc.h 的 HrxSignalTimingDiff），不同即按信号变化处理（[HRX-CAP-CTRL] 的"状态转换"）。
    if (state == HRX_SIG_STATE_LOCKED) {
        if (HrxSignalTimingDiff(&lockedSig, &decoded, &diff) != HRX_SIG_DIFF_NONE) {
            changed |= HRX_SIG_CHG_TIMING_DIFF;
        }
    }

    in.State = state;
    in.FiveV = fiveV;
    in.LockTmdsValid = lock.TmdsValidStable;
    in.LockDma = lock.DmaLock;
    in.LockTmdsClock = lock.TmdsClockLocked;
    in.SignalChanged = changed;
    in.TimingValid = (uint32_t)HrxSignalTimingValid(&decoded);
    in.ElapsedMs = now - stateTime;
    in.FailCount = failCount;
    in.TimingRetry = timingRetry;
    in.ScdcRatioChanged = scdcChanged;
    in.Sig = &decoded;
    HrxSignalTransition(&in, &out);

    HrxSignalPlanRound(&out, 0u, 0u, nextWaitMs, &round);
    if (round.SkipReason != HRX_SIG_SKIP_NONE) {
        HrxSignalGateDrop(&ex);
        return;
    }

    // 信号变化写一行日志：写明是哪一位。
    if (out.Reason == HRX_SIG_REASON_SIGNAL_CHANGED) {
        HrxSignalLogChanged(changed, &diff);
    }

    // 执行动作，判定次序如下：
    // 1. 子模块初始化与 PHY 配置失败且本轮还没有改过计划：把输出整份换成"等待锁定失败"的
    //    处理（hrx_calc.h 的 HrxSignalPhyFailed：按拔出处理、撤销 HPD、只写第一次原因、失败
    //    计数加 1、200 ms 或 1 秒后重试，转 IDLE），再从新计划的第 0 个动作执行。已执行的动作
    //    不撤回：信号变化那一行在此之前的停止 DMA、复位 axi 与清信号描述都已做完，重做一遍
    //    没有意义。本轮提交因此用失败计划的结果（IDLE、计数加 1、重试间隔）。
    // 2. 其余没有执行完的情形（退出请求、闸被占或守卫拒绝）：状态与两个计数不变，下一个周期
    //    重新判定。改过计划之后又报 PHY 失败不会发生（失败计划里没有子模块初始化），出现时
    //    按中止处理。
    // 3. 否则执行下一个动作。
    redo = 1u;
    while (redo != 0u) {
        redo = 0u;
        for (i = 0u; i < round.ActionCount; i++) {
            // 每个动作组之前重读快照（[HRX-CAP-CTRL] 的"能否访问"：读写接收控制器的任何寄存器之前
            // 重读快照）。守卫按这一份快照判定"能否访问"。
            HrxHwSnapshot(Ctx, &snap);
            ran = HrxSignalDoAction(&ex, round.Action[i]);
            if (ran == HRX_SIG_DO_PHY_FAILED && replanned == 0u) {
                HrxSignalPhyFailed(&in, &out);
                HrxSignalPlanRound(&out, 0u, 0u, nextWaitMs, &round);
                replanned = 1u;
                redo = 1u;
                break;
            }
            if (ran != HRX_SIG_DO_OK) {
                // 动作里的等待之后重新取闸失败时闸已不在手里，只放自己手上的闸。
                HrxSignalGateDrop(&ex);
                KeAcquireSpinLock(&Ctx->SigLock, &irql);
                Ctx->SignalNextWaitMs = nextWaitMs;
                Ctx->SignalFiveV = fiveV;
                Ctx->SignalFiveVTime = fiveVTime;
                KeReleaseSpinLock(&Ctx->SigLock, irql);
                return;
            }
        }
    }

    // 提交：状态、两个计数与信号描述在同一次持 SigLock 里写入，诊断读到的状态与信号描述
    // 总是同一轮的结果（hrx_calc.h 的 HrxSignalCommit）。识别时序之后的那一份读数没有通过时
    // 留在 WAIT，状态为 LOCKED 时信号描述一定是已锁定的读数。
    HrxSignalCommit(&in, &out, ex.DecodeLocked, ex.Cleared, &commit);
    if (commit.State != state) {
        stateTime = now;
    }
    {
        ULONGLONG lockQpc = 0;
        uint64_t lockTime100ns = 0ull;
        uint64_t eventTime = 0ull;
        uint32_t eventDue = HrxSignalEventDue(state, commit.State, in.FailCount, commit.FailCount);
        HRX_SIG_EVENT event;

        // 锁定时刻与事件时刻是同一次读数（精确中断时间，与日志行首同一时基）。
        if (commit.Publish == HRX_SIG_PUBLISH_LOCKED || eventDue != 0u) {
            eventTime = KeQueryInterruptTimePrecise(&lockQpc);
        }
        if (commit.Publish == HRX_SIG_PUBLISH_LOCKED) {
            lockTime100ns = eventTime;
        }
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        if (commit.Publish == HRX_SIG_PUBLISH_LOCKED) {
            HrxSignalPublish(&Ctx->Signal, &ex.LockedSig, 1u);
            Ctx->SignalLockedSince = lockTime100ns;
        } else if (commit.Publish == HRX_SIG_PUBLISH_CLEAR) {
            HrxSignalPublish(&Ctx->Signal, &decoded, 0u);
            Ctx->SignalLockedSince = 0ull;
        }
        // 发布整份覆盖信号描述，音频两项随音频状态变化：在同一次持锁内按音频状态恢复，
        // 变化时 hrx_audio.c 另加音频代号 AudioGeneration，不修改视频的 Generation。
        Ctx->Signal.AudioPresent = Ctx->Audio.Valid;
        Ctx->Signal.AudioSampleRate = Ctx->Audio.SampleRate;
        generation = Ctx->Signal.Generation;
        Ctx->SignalState = commit.State;
        Ctx->SignalFailCount = commit.FailCount;
        Ctx->SignalTimingRetry = commit.TimingRetry;
        Ctx->SignalLastReason = out.Reason;
        Ctx->SignalFiveV = fiveV;
        Ctx->SignalStateTime = stateTime;
        Ctx->SignalFiveVTime = fiveVTime;
        Ctx->SignalNextWaitMs = commit.NextWaitMs;
        // 计数与状态转换环在同一次持锁里更新：诊断读到的计数、环与状态是同一轮的结果。时序摘要
        // 在发布锁定的那一轮取发布的信号描述，其余取本轮的解码。
        HrxSignalCountRound(&Ctx->SigCount, state, commit.State, out.Reason, commit.Publish, in.FailCount,
                            commit.FailCount);
        if (eventDue != 0u) {
            HrxSignalEventMake(&event, eventTime, state, commit.State, out.Reason, &lock,
                               (commit.Publish == HRX_SIG_PUBLISH_LOCKED) ? &ex.LockedSig : &decoded, &raw,
                               generation, fiveV, commit.FailCount);
            HrxSignalEventPush(&Ctx->SigEvents, &event);
        }
        KeReleaseSpinLock(&Ctx->SigLock, irql);
    }

    // 日志在锁外写。
    if (commit.Publish == HRX_SIG_PUBLISH_LOCKED) {
        CHAR text[192];
        uint32_t unsupported;

        Ctx->LockedAtMs = now;
        HrxSignalFormat(&ex.LockedSig, text, sizeof(text));
        HrxLogLine(HRX_LOG_INFO, "signal: locked %s, generation %u", text, generation);
        if (Ctx->FirstLockPending != 0u) {
            // 启动序列之后的第一次锁定：写各段用时（[HRX-CAP-CTRL] 的"启动到就绪"），起点是启动
            // 序列开始（启动设备或回到 D0）。
            ULONGLONG nowIt = KeQueryInterruptTime();
            ULONGLONG hpdAt;
            KIRQL ctlIrql;

            KeAcquireSpinLock(&Ctx->CtlLock, &ctlIrql);
            hpdAt = Ctx->HpdAssertTime;
            KeReleaseSpinLock(&Ctx->CtlLock, ctlIrql);
            Ctx->FirstLockPending = 0u;
            HrxLogLine(HRX_LOG_INFO,
                       "signal: first lock %llu ms after the start sequence began (bring-up done at %llu ms,"
                       " HPD asserted at %llu ms, 5V seen %u ms before the lock)",
                       (ULONG64)((nowIt - Ctx->PathStartTime) / 10000ull),
                       (ULONG64)((Ctx->BringUpDoneTime >= Ctx->PathStartTime && Ctx->BringUpDoneTime != 0ull) ?
                                 (Ctx->BringUpDoneTime - Ctx->PathStartTime) / 10000ull : 0ull),
                       (ULONG64)((hpdAt >= Ctx->PathStartTime && hpdAt != 0ull) ?
                                 (hpdAt - Ctx->PathStartTime) / 10000ull : 0ull),
                       (Ctx->FiveVRiseMs != 0u) ? (now - Ctx->FiveVRiseMs) : 0u);
        }
        {
            HRX_SIGNAL_SOURCE src;
            CHAR srcText[512];

            // 信号源属性：取本轮的原始读数（锁定时发布的信号描述也出自它），每次锁定写一行。
            HrxSignalSourceDecode(&raw, &src);
            HrxSignalSourceFormat(&src, srcText, sizeof(srcText));
            HrxLogLine(HRX_LOG_INFO, "signal: source: %s", srcText);
        }
        unsupported = HrxSignalUnsupported(&ex.LockedSig);
        if (unsupported != HRX_UNSUPPORTED_NONE) {
            HrxLogLine(HRX_LOG_WARNING,
                       "signal: locked %s, generation %u, not supported (reason %u: %s %llu; width %u,"
                       " height %u, pixel clock %llu Hz, bit depth %u, color format %u, EOTF %u)",
                       text, generation, unsupported, HrxUnsupportedName(unsupported),
                       (ULONG64)HrxUnsupportedValue(&ex.LockedSig, unsupported), ex.LockedSig.Width,
                       ex.LockedSig.Height, ex.LockedSig.PixelClock, ex.LockedSig.BitDepth, ex.LockedSig.ColorFormat,
                       ex.LockedSig.Eotf);
        }
    } else if (commit.Publish == HRX_SIG_PUBLISH_CLEAR) {
        if (out.Reason == HRX_SIG_REASON_NO_5V) {
            HrxLogLine(HRX_LOG_INFO, "signal: unplugged (no 5V), generation %u", generation);
        } else {
            HrxLogLine(HRX_LOG_INFO, "signal: no signal, generation %u", generation);
        }
    }
    if (commit.State != state && commit.State == HRX_SIG_STATE_WAIT) {
        HrxLogLine(HRX_LOG_INFO, "signal: waiting for lock (5V present)");
    }

    // 音频的开关在每一轮末尾按状态调用（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"时机表）：
    // 锁定且 HDMI 模式时未开则开、已开则每 250 ms 微调一次；否则已开则关。
    // 这一组寄存器访问之前重读快照（"能否访问"按这一份判定）。
    HrxHwSnapshot(Ctx, &snap);
    if (commit.State == HRX_SIG_STATE_LOCKED) {
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        dviMode = Ctx->Signal.DviMode;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        HrxAudioRound(Ctx, &snap, 1u, dviMode, now);
    } else {
        HrxAudioRound(Ctx, &snap, 0u, 1u, now);
    }

    HrxSignalGateDrop(&ex);
    // 发布了新的信号描述（代号已加 1）：放闸之后通知运行中的引脚，引脚处理函数据此停、建、开
    // （[HRX-CAP-AVS] 的"拔插与改分辨率"）。通知只排一个 DPC，不持 RingLock 与 DmaBufferMutex；
    // 放闸在先，处理函数随后"停止""开始"取闸时不必等本线程。
    if (commit.Publish != HRX_SIG_PUBLISH_NONE) {
        HrxPinSignalNotify(Ctx);
    }
    // 锁定之后没有应用在采集时，帧 DMA 自检取一帧（闸已放开："开始"与"停止"自己取闸）；随后更新
    // 就绪结论。自检最长约 600 ms（hrx_calc.h 的 HrxDmaProbeWaitMs）加开停 DMA，只在新锁定的这一轮做。
    if (commit.Publish == HRX_SIG_PUBLISH_LOCKED) {
        HrxSignalProbeAfterLock(Ctx);
    }
    HrxReadyUpdate(Ctx);
    // replug 的失锁/重锁/就绪时刻：结论刚更新，读一份 ReadyCode 与代号再按本轮的转换记录。
    {
        uint32_t readyCode;

        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        readyCode = Ctx->ReadyCode;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        HrxSignalReplugTrack(Ctx, state, commit.State, now, generation, readyCode);
    }
}

// =====================================================================================================================
// 就绪结论（[HRX-CAP-CTRL] 的"就绪结论"）
// =====================================================================================================================

// 往 Buf 末尾追加一段格式化文字；放不下时截断（结论只是一行日志与诊断文字，截断不影响判定）。
static VOID HrxTextAppend(PCHAR Buf, size_t Cb, PCSTR Format, ...)
{
    size_t used = 0;
    va_list ap;

    if (!NT_SUCCESS(RtlStringCbLengthA(Buf, Cb, &used)) || used + 1u >= Cb) {
        return;
    }
    va_start(ap, Format);
    (VOID)RtlStringCbVPrintfA(Buf + used, Cb - used, Format, ap);
    va_end(ap);
}

// 音频一项的输入电平：输入音频驱动的电平报告（hrx_audio_if.h 的类型 3）与接收控制器的平样本位
// 合起来写明静音时哪一侧为零。报告超过 HRX_READY_LEVEL_STALE_MS 没更新时注明它的年龄。
#define HRX_READY_LEVEL_STALE_MS 3000u

static VOID HrxReadyAudioLevel(PCHAR Buf, size_t Cb, uint32_t Flat)
{
    HRX_AUDIO_LEVEL_MSG level;
    uint32_t age = 0u;

    if (HrxAudioIfGetLevel(&level, &age) == 0) {
        HrxTextAppend(Buf, Cb, ", input level not measured yet (no report from the input audio driver)");
        return;
    }
    HrxTextAppend(Buf, Cb, ", input level (%s, %u ms ago%s): i2s7 nonzero %u of %u peak %u",
                  (level.Source == HRX_AUDIO_LEVEL_SRC_PROBE) ? "probe" : "recording", age,
                  (age > HRX_READY_LEVEL_STALE_MS) ? ", stale" : "", level.RingNonzero, level.Samples,
                  level.RingPeak);
    if (level.Source == HRX_AUDIO_LEVEL_SRC_STREAM) {
        HrxTextAppend(Buf, Cb, ", to ACX nonzero %u peak %u", level.AcxNonzero, level.AcxPeak);
    }
    if (level.Samples == 0u) {
        HrxTextAppend(Buf, Cb, " -> no samples received");
    } else if (level.RingNonzero != 0u && level.Source == HRX_AUDIO_LEVEL_SRC_STREAM && level.AcxNonzero == 0u) {
        HrxTextAppend(Buf, Cb, " -> the input audio driver zeroed the samples");
    } else if (level.RingNonzero != 0u) {
        HrxTextAppend(Buf, Cb, " -> sound");
    } else if (Flat != 0u) {
        HrxTextAppend(Buf, Cb, " -> the source sends flat samples (no audio data)");
    } else {
        HrxTextAppend(Buf, Cb, " -> digital silence from the receiver: the source plays silence or the I2S link"
                      " delivers zeros");
    }
}

// 交叉核对的不一致写日志：每项一行 W，形如 "signal: cross-check avi.checksum: the source's info frame disagrees
// with the measured signal {obj=avi field=checksum want=0 got=1}"。同一项每次锁定只写第一次（信号的代号变了，
// 即重新锁定之后再写），一次锁定至多 HRX_XCHK_COUNT 行。不经 HrxLogRejectOnce：那张去重表整个开机只写一次，
// 换一台信号源之后的不一致就看不到了；这也不是驱动向系统返回的拒绝。写 W 而不写 E：这是信号源一侧的属性与
// 读数不符，不是驱动出错；与信号源无关的判据（bringup）按"没有 E 行"判。只由信号线程调用。
static VOID HrxReadyCrossCheckLog(PHRX_DEVICE Ctx, uint32_t Generation, const HRX_SIG_XCHK *X)
{
    uint32_t fresh;
    uint32_t i;

    if (Ctx->ReadyXchkGeneration != Generation) {
        Ctx->ReadyXchkGeneration = Generation;
        Ctx->ReadyXchkLogged = 0u;
    }
    fresh = X->Mask & ~Ctx->ReadyXchkLogged;
    Ctx->ReadyXchkLogged |= X->Mask;
    for (i = 0u; i < HRX_XCHK_COUNT; i++) {
        if ((fresh & (1u << i)) == 0u) {
            continue;
        }
        HrxLogLine(HRX_LOG_WARNING, "signal: cross-check %s.%s: the source's info frame disagrees with the measured"
                   " signal {obj=%s field=%s want=%u got=%u}", HrxXchkObj(i), HrxXchkField(i), HrxXchkObj(i),
                   HrxXchkField(i), X->Want[i], X->Got[i]);
    }
}

// 结论里的信号源一段：HDCP 在认证中或已认证时写明画面是加密的；交叉核对有不一致时写项数与第一项。
// 两者都没有时不写（结论的长度有上限，正常情形不加字）。
static VOID HrxReadySourceText(PCHAR Buf, size_t Cb, const HRX_SIGNAL_SOURCE *Src, const HRX_SIG_XCHK *X)
{
    uint32_t i;

    if (HrxHdcpActive(Src) != 0u) {
        HrxTextAppend(Buf, Cb, ", HDCP %s: the picture is encrypted",
                      (Src->Hdcp2Decrypted != 0u) ? "2 decrypted" :
                      ((Src->Hdcp14 == HRX_HDCP14_AUTHENTICATED) ? "1.4 authenticated" : "1.4 authenticating"));
    }
    if (X->Mismatch == 0u) {
        return;
    }
    for (i = 0u; i < HRX_XCHK_COUNT; i++) {
        if ((X->Mask & (1u << i)) != 0u) {
            HrxTextAppend(Buf, Cb, ", cross-check %u mismatch(es), first %s.%s want %u got %u", X->Mismatch,
                          HrxXchkObj(i), HrxXchkField(i), X->Want[i], X->Got[i]);
            return;
        }
    }
}

VOID HrxReadyUpdate(PHRX_DEVICE Ctx)
{
    HRX_READY_IN in;
    HRX_READY_OUT out;
    HRX_SIGNAL sig;
    HRX_SIGNAL_RAW raw;
    HRX_SIGNAL rawSig;
    HRX_SIGNAL_SOURCE src;
    HRX_SIG_XCHK xchk;
    HRX_LOCK_CONDITION lock;
    HRX_AUDIO aud;
    HRX_DMA_PROBE probe;
    HRX_PIN_RATE_REPORT rate;
    CHAR text[HRX_READY_TEXT_MAX];
    CHAR sigText[160];
    CHAR fiveVText[HRX_FIVEV_SAMPLES + 1u];
    PCSTR codeText;
    uint32_t now = HrxSignalNowMs();
    uint32_t sigState;
    uint32_t failCount;
    uint32_t lastReason;
    uint32_t fiveV;
    uint32_t fiveVSample[HRX_FIVEV_SAMPLES];
    uint32_t fiveVSampled;
    uint32_t fiveVSampleMs;
    uint32_t fiveVLow;
    uint32_t bringUp;
    uint32_t hpdAgeMs = 0u;
    uint32_t hpdLevel;
    uint32_t tmdsKhz;
    uint32_t tmdsZeroSince;
    uint32_t tmdsZeroMs;
    uint64_t completed;
    uint64_t rateTime;
    uint64_t nowPrecise;
    ULONG64 qpcNow;
    LONG dmaOpen;
    uint32_t changed;
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    sig = Ctx->Signal;
    raw = Ctx->SignalRaw;
    tmdsZeroSince = Ctx->SignalTmdsZeroSince;
    sigState = Ctx->SignalState;
    failCount = Ctx->SignalFailCount;
    lastReason = Ctx->SignalLastReason;
    fiveV = Ctx->SignalFiveV;
    RtlCopyMemory(fiveVSample, Ctx->SignalFiveVSample, sizeof(fiveVSample));
    fiveVSampled = Ctx->SignalFiveVSampled;
    fiveVSampleMs = Ctx->SignalFiveVSampleMs;
    bringUp = Ctx->BringUpState;
    aud = Ctx->Audio;
    probe = Ctx->DmaProbe;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    hpdLevel = Ctx->HpdLevel;
    if (hpdLevel != 0u && Ctx->HpdAssertTime != 0ull) {
        hpdAgeMs = (uint32_t)((KeQueryInterruptTime() - Ctx->HpdAssertTime) / 10000ull);
    }
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    KeAcquireSpinLock(&Ctx->RingLock, &irql);
    completed = Ctx->Ring.CompletedFrames;
    rate = Ctx->RateLastSecond;
    rateTime = Ctx->RateLastSecondTime;
    KeReleaseSpinLock(&Ctx->RingLock, irql);
    dmaOpen = InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0);

    // 帧在不在到：每满 1 秒按缓冲环的完成帧数结算一次（帧 DMA 重开时环计数清零，按从 0 起算）。
    if (dmaOpen == 0) {
        Ctx->ReadyFrameBase = completed;
        Ctx->ReadyFrameBaseMs = now;
        Ctx->ReadyFramesInWindow = 0u;
    } else if ((uint32_t)(now - Ctx->ReadyFrameBaseMs) >= 1000u) {
        Ctx->ReadyFramesInWindow = (uint32_t)((completed >= Ctx->ReadyFrameBase) ? (completed - Ctx->ReadyFrameBase)
                                                                                 : completed);
        Ctx->ReadyFrameBase = completed;
        Ctx->ReadyFrameBaseMs = now;
    }

    // 信号源属性与交叉核对：取最近一次原始读数（与锁定时发布的信号描述可能隔了几轮），只在 LOCKED 时核对。
    HrxSignalSourceDecode(&raw, &src);
    HrxSignalDecode(&raw, &rawSig);
    if (sigState != HRX_SIG_STATE_LOCKED) {
        rawSig.Locked = 0u;
    }
    HrxSignalCrossCheck(&rawSig, &src, (aud.Valid != 0u) ? aud.SampleRate : 0u, &xchk);
    HrxReadyCrossCheckLog(Ctx, sig.Generation, &xchk);
    tmdsZeroMs = HrxTmdsZeroMs(tmdsZeroSince, now);

    in.Enabled = Ctx->HdmiRxEnable;
    in.ThreadAlive = (InterlockedCompareExchange(&Ctx->SigThreadRunning, 0, 0) != 0 &&
                      InterlockedCompareExchange(&Ctx->SignalExitRequested, 0, 0) == 0) ? 1u : 0u;
    in.BringUp = bringUp;
    in.SigState = sigState;
    in.FiveV = fiveV;
    in.FailCount = failCount;
    in.Unsupported = (sigState == HRX_SIG_STATE_LOCKED) ? HrxSignalUnsupported(&sig) : HRX_UNSUPPORTED_NONE;
    in.DviMode = sig.DviMode;
    in.AudioValid = aud.Valid;
    in.AudioNotPcm = xchk.AudioNotPcm;
    in.DmaOpen = (dmaOpen != 0) ? 1u : 0u;
    in.FramesInWindow = Ctx->ReadyFramesInWindow;
    HrxReadyVerdict(&in, &out);

    HrxSignalLockCondition(&raw, &lock);
    tmdsKhz = raw.CmuTmdsQpClkFreq * 4u;          // CMU_TMDSQPCLK_FREQ 的单位是 4 kHz
    text[0] = '\0';
    codeText = HrxReadyCodeText(out.Code);
    if (codeText == NULL) {
        HrxTextAppend(text, sizeof(text), "verdict code %u", out.Code);
    } else {
        HrxTextAppend(text, sizeof(text), "%s", codeText);
    }
    switch (out.Code) {
    case HRX_READY_OK:
        HrxSignalFormat(&sig, sigText, sizeof(sigText));
        HrxTextAppend(text, sizeof(text), ": %s, generation %u; path: 5V, HPD, TMDS %u.%03u MHz, lock %u/%u/%u",
                      sigText, sig.Generation, tmdsKhz / 1000u, tmdsKhz % 1000u, lock.TmdsValidStable,
                      lock.DmaLock, lock.TmdsClockLocked);
        if (Ctx->FiveVRiseMs != 0u && Ctx->LockedAtMs != 0u) {
            HrxTextAppend(text, sizeof(text), ", locked %u ms after 5V", Ctx->LockedAtMs - Ctx->FiveVRiseMs);
        }
        HrxReadySourceText(text, sizeof(text), &src, &xchk);
        // 结算时刻是精确中断时间，同样取精确的再经 HrxIntTimeAgeMs 求差（粗略时间可能早于结算时刻，相减会折成大数）。
        nowPrecise = KeQueryInterruptTimePrecise(&qpcNow);
        if (out.Video == HRX_READY_VIDEO_FLOWING) {
            if (rateTime != 0ull && HrxIntTimeAgeMs(nowPrecise, rateTime) < 2000u) {
                HrxTextAppend(text, sizeof(text),
                              "; video: an application is capturing, %u.%02u fps in the last second (input %llu),"
                              " conversion max %u us, dropped %llu, fifo overflow %llu",
                              rate.CentiFps / 100u, rate.CentiFps % 100u, (ULONG64)rate.Input, rate.ConvMaxUs,
                              (ULONG64)rate.Dropped, (ULONG64)rate.FifoOverflow);
            } else {
                HrxTextAppend(text, sizeof(text), "; video: frames arriving, %u in the last second",
                              Ctx->ReadyFramesInWindow);
            }
        } else if (out.Video == HRX_READY_VIDEO_STALLED) {
            HrxTextAppend(text, sizeof(text), "; video: STALLED, the frame DMA is open but no frame completed in the"
                          " last second");
        } else if (probe.Done != 0u && probe.Generation == sig.Generation) {
            if (probe.Status == STATUS_SUCCESS) {
                HrxTextAppend(text, sizeof(text), "; video: no application, self-check got a frame %u ms after"
                              " the DMA start, picture %s (luma max %u, mean %u of %u points)", probe.FirstFrameMs,
                              (probe.LumaMax <= HRX_FRAME_PROBE_BLACK_MAX) ? "BLACK" : "not black",
                              probe.LumaMax, probe.LumaMean, probe.Points);
            } else if (probe.Status == STATUS_DEVICE_BUSY) {
                HrxTextAppend(text, sizeof(text), "; video: self-check skipped, the frame DMA was in use");
            } else {
                HrxTextAppend(text, sizeof(text), "; video: self-check FAILED (status 0x%08X, %u frame(s) completed)",
                              (ULONG)probe.Status, probe.Completed);
            }
        } else {
            HrxTextAppend(text, sizeof(text), "; video: no application, self-check pending");
        }
        if (out.Audio == HRX_READY_AUDIO_VALID) {
            uint32_t present = (aud.ProcStatus1 & HRX_CTRL_AUD_SAMPLE_PRESENT_MASK) >> HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT;
            uint32_t flat = (aud.ProcStatus1 & HRX_CTRL_AUD_SAMPLE_FLAT_MASK) >> HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT;

            HrxTextAppend(text, sizeof(text), "; audio: %u Hz (N %u, CTS %u)", aud.SampleRate, aud.AcrN, aud.AcrCts);
            if (aud.ProcStatus1Read != 0u) {
                HrxTextAppend(text, sizeof(text), ", sample packets present 0x%X flat 0x%X", present, flat);
            }
            HrxReadyAudioLevel(text, sizeof(text), (aud.ProcStatus1Read != 0u) ? flat : 0u);
        } else if (out.Audio == HRX_READY_AUDIO_NOT_PCM) {
            HrxTextAppend(text, sizeof(text), "; audio: NOT PCM, the audio info frame gives coding type %u"
                          " (%u Hz from the ACR packets, N %u, CTS %u): compressed audio is not captured",
                          src.AudCodingType, aud.SampleRate, aud.AcrN, aud.AcrCts);
        } else if (out.Audio == HRX_READY_AUDIO_DVI) {
            HrxTextAppend(text, sizeof(text), "; audio: none (DVI mode, no audio in the signal)");
        } else {
            HrxTextAppend(text, sizeof(text), "; audio: NONE, no standard rate from the ACR packets (N %u, CTS %u):"
                          " the source sends no audio", aud.AcrN, aud.AcrCts);
        }
        break;
    case HRX_READY_WAIT_LOCK:
    case HRX_READY_LOCK_FAILED:
        HrxTextAppend(text, sizeof(text), " (5V for %u ms, HPD %s",
                      (Ctx->FiveVRiseMs != 0u) ? (now - Ctx->FiveVRiseMs) : 0u,
                      (hpdLevel != 0u) ? "asserted" : "not asserted");
        if (hpdLevel != 0u) {
            HrxTextAppend(text, sizeof(text), " %u ms ago", hpdAgeMs);
        }
        HrxTextAppend(text, sizeof(text), ", TMDS clock %u.%03u MHz, lock conditions %u/%u/%u, %u failure(s),"
                      " last reason %u %s)", tmdsKhz / 1000u, tmdsKhz % 1000u, lock.TmdsValidStable, lock.DmaLock,
                      lock.TmdsClockLocked, failCount, lastReason, HrxSignalReasonText(lastReason));
        // TMDS 时钟为 0：信号源有电而没有发信号（睡着或输出关着），不是接收端锁不上；写出持续多久。
        if (raw.CmuTmdsQpClkFreq == 0u) {
            HrxTextAppend(text, sizeof(text), "; TMDS clock 0 for %u ms: the source sends no signal (asleep or its"
                          " output is off)", tmdsZeroMs);
        } else {
            HrxTextAppend(text, sizeof(text), "; TMDS clock present: the source sends a signal, the receiver has"
                          " not locked to it");
        }
        break;
    case HRX_READY_UNSUPPORTED:
        HrxSignalFormat(&sig, sigText, sizeof(sigText));
        HrxTextAppend(text, sizeof(text), " (%s, reason %u: %s %llu, pixel clock %llu Hz, EOTF %u)", sigText,
                      in.Unsupported, HrxUnsupportedName(in.Unsupported),
                      (ULONG64)HrxUnsupportedValue(&sig, in.Unsupported), (ULONG64)sig.PixelClock, sig.Eotf);
        break;
    case HRX_READY_NO_SOURCE:
        // 没有 5V 的读数：最近一次的十个采样（L 为低电平，即有 5V）、低电平个数与判"有 5V"的下限、采样距今多久，
        // GPIO 中断计数与是否轮询。读数以 " (" 接在原文之后，按原文开头反查代码的旧版判据仍认得代码 5。
        if (fiveVSampled != 0u) {
            fiveVLow = HrxFiveVSampleText(fiveVSample, fiveVText);
            HrxTextAppend(text, sizeof(text), " (5V samples %s, %u of %u low, %u needed, sampled %u ms ago", fiveVText,
                          fiveVLow, HRX_FIVEV_SAMPLES, HRX_FIVEV_LOW_MIN, now - fiveVSampleMs);
        } else {
            HrxTextAppend(text, sizeof(text), " (5V not sampled yet");
        }
        HrxTextAppend(text, sizeof(text), "; gpio interrupt count %u, polling %s)",
                      (uint32_t)InterlockedCompareExchange(&Ctx->FiveVIrqCount, 0, 0),
                      (Ctx->FiveVConnected != 0) ? "no" : "yes");
        break;
    default:
        break;
    }

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    changed = (Ctx->ReadyLogged == 0u || Ctx->ReadyCode != out.Code || Ctx->ReadyVideo != out.Video ||
               Ctx->ReadyAudio != out.Audio ||
               (out.Code == HRX_READY_NO_SOURCE && Ctx->ReadyLoggedFiveV == 0u && fiveVSampled != 0u)) ? 1u : 0u;
    if (changed != 0u) {
        Ctx->ReadyLoggedFiveV = fiveVSampled;
    }
    Ctx->ReadyCode = out.Code;
    Ctx->ReadyVideo = out.Video;
    Ctx->ReadyAudio = out.Audio;
    Ctx->ReadyLogged = 1u;
    RtlCopyMemory(Ctx->ReadyText, text, sizeof(text));
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (changed != 0u) {
        HrxLogLine((out.Code == HRX_READY_OK) ? HRX_LOG_INFO : HRX_LOG_WARNING, "signal: verdict: %s", text);
    }
}

// 锁定之后没有应用在采集时做一次帧 DMA 自检（hrx_diag.c 的 HrxDmaProbeRun），结果按代号存进设备
// 上下文；不受支持的时序不开 DMA，不做自检。调用方已放开单飞闸。
static VOID HrxSignalProbeAfterLock(PHRX_DEVICE Ctx)
{
    HRX_DMA_PROBE probe;
    HRX_SIGNAL sig;
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    sig = Ctx->Signal;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (sig.Locked == 0u || HrxSignalUnsupported(&sig) != HRX_UNSUPPORTED_NONE) {
        return;
    }
    RtlZeroMemory(&probe, sizeof(probe));
    HrxDmaProbeRun(Ctx, &probe);
    probe.Done = 1u;
    probe.Generation = sig.Generation;
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    Ctx->DmaProbe = probe;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
}

// =====================================================================================================================
// 线程的入口与出口
// =====================================================================================================================

// 线程的主体：每一轮判定状态机并执行动作，再按返回的毫秒数等待。每次醒来先看退出请求，
// 退出事件又能打断每一次等待，因此停止设备与进入 D3 时线程在一次等待之内退出。
// 退出时按 SigOwner 交还设备上下文：设备一侧还持有时标为"已做完"，此后不再访问上下文；
// 设备已移除（上下文已交给本线程）时由本线程释放上下文。
static VOID NTAPI HrxSignalThreadMain(PVOID StartContext)
{
    PHRX_DEVICE Ctx = (PHRX_DEVICE)StartContext;
    uint32_t waitMs = 0u;
    uint32_t wake;

    // 先上电、写 EDID（hrx_driver.c 的 HrxSignalBringUp）：启动设备与回到 D0 的派遣只建线程。没做成时
    // 不运行状态机，只等退出请求（收尾序列正常停线程；控制器已回到 OFF 或由收尾序列下电）。
    InterlockedExchange(&Ctx->SigThreadRunning, 1);
    if (HrxSignalBringUp(Ctx) == 0) {
        (VOID)KeWaitForSingleObject(&Ctx->SigExitEvent, Executive, KernelMode, FALSE, NULL);
    } else {
        for (;;) {
            InterlockedIncrement(&Ctx->SignalLoops);
            wake = HrxSignalWaitObjects(Ctx, waitMs);
            if (wake == HRX_SIG_WAKE_EXIT) {
                break;
            }
            HrxSignalRound(Ctx, (wake == HRX_SIG_WAKE_FIVEV) ? 1u : 0u);
            waitMs = Ctx->SignalNextWaitMs;
        }
    }
    HrxLogLine(HRX_LOG_INFO, "signal: thread exits (%ld loops)",
               InterlockedCompareExchange(&Ctx->SignalLoops, 0, 0));
    InterlockedExchange(&Ctx->SigThreadRunning, 0);
    if (InterlockedCompareExchange(&Ctx->SigOwner, HRX_SIG_OWNER_DONE, HRX_SIG_OWNER_DEVICE) ==
        HRX_SIG_OWNER_THREAD) {
        HrxLogLine(HRX_LOG_INFO,
                   "signal: the device was removed before the thread exited; the thread frees the device context");
        HrxDeviceRelease(Ctx);
    }
}

// 建信号线程（三个事件在 Add 里建好）。线程从 IDLE 起，5V 每 100 ms 去抖一次。
// PASSIVE_LEVEL 调用；调用方在启动设备成功之后调用（开关为 1 时），上电与写 EDID 由线程入口
// HrxSignalBringUp 做。
// 线程用 IoCreateSystemThread 建：它对驱动对象持一个引用，线程结束后才放，驱动在线程结束
// 之前不会卸载——移除设备时线程若还没退出，设备上下文交给线程，线程仍在驱动的代码里运行。
NTSTATUS HrxSignalStart(PHRX_DEVICE Ctx)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE handle = NULL;
    PVOID thread = NULL;
    NTSTATUS status;
    KIRQL irql;

    PAGED_CODE();
    if (Ctx->SigThread != NULL) {
        return STATUS_SUCCESS;   // 已经在运行
    }

    // 三个事件在 Add 回调里就建好了（5V 的 DPC 在中断连接后就会置 5V 变化事件）：
    // 5V 变化与诊断请求是自动复位的事件，退出是手动复位的事件（置位后一直有效）。
    KeClearEvent(&Ctx->SigExitEvent);
    InterlockedExchange(&Ctx->SignalExitRequested, 0);
    InterlockedExchange(&Ctx->SignalLoops, 0);
    InterlockedExchange(&Ctx->SigOwner, HRX_SIG_OWNER_DEVICE);
    Ctx->SigExitTime = 0u;

    // 状态机从 IDLE 起，共享字段清零（含帧 DMA 自检的结果与就绪结论用的两个时刻）。
    Ctx->FiveVRiseMs = 0u;
    Ctx->LockedAtMs = 0u;
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    RtlZeroMemory(&Ctx->DmaProbe, sizeof(Ctx->DmaProbe));
    RtlZeroMemory(&Ctx->Signal, sizeof(Ctx->Signal));
    RtlZeroMemory(&Ctx->SignalRaw, sizeof(Ctx->SignalRaw));
    Ctx->SignalTmdsZeroSince = 0u;
    Ctx->SignalState = HRX_SIG_STATE_IDLE;
    Ctx->SignalFailCount = 0u;
    Ctx->SignalTimingRetry = 0u;
    Ctx->SignalLastReason = HRX_SIG_REASON_NONE;
    Ctx->SignalFiveV = 0u;
    Ctx->SignalFiveVSampled = 0u;
    Ctx->SignalNextWaitMs = HRX_SIG_IDLE_POLL_MS;
    Ctx->SignalStateTime = HrxSignalNowMs();
    Ctx->SignalFiveVTime = 0u;
    Ctx->SignalLockedSince = 0ull;
    KeReleaseSpinLock(&Ctx->SigLock, irql);

    // 诊断 replug 的登记状态从干净的一份开始（设备停止时若有未完成的请求，上一个线程会取消
    // 它并清 Pending；这里再清一次，完成事件清掉，不让上一次的置位留给下一次请求）。
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    Ctx->ReplugPending = 0u;
    Ctx->ReplugTrack = 0u;
    Ctx->ReplugTrackSeq = 0u;
    Ctx->ReplugInFlight = 0u;
    Ctx->ReplugResult = (uint32_t)STATUS_CANCELLED;
    Ctx->ReplugRevokeMs = 0u;
    Ctx->ReplugAssertMs = 0u;
    Ctx->ReplugLostMs = 0u;
    Ctx->ReplugRelockMs = 0u;
    Ctx->ReplugReadyMs = 0u;
    Ctx->ReplugBlock0 = 0u;
    Ctx->ReplugBlock1 = 0u;
    Ctx->ReplugParseOk = 0u;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    KeClearEvent(&Ctx->ReplugDoneEvent);

    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    status = IoCreateSystemThread(Ctx->DeviceObject->DriverObject, &handle, THREAD_ALL_ACCESS, &oa,
                                  NULL, NULL, HrxSignalThreadMain, Ctx);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_ERROR,
                   "signal: IoCreateSystemThread failed (status 0x%08X), no signal thread", status);
        return status;
    }
    status = ObReferenceObjectByHandle(handle, THREAD_ALL_ACCESS, *PsThreadType, KernelMode,
                                       &thread, NULL);
    if (!NT_SUCCESS(status)) {
        // 拿不到线程对象：线程已经在运行。置退出事件后用句柄等它退出再关句柄（不等的话，
        // 调用方随后拆硬件，线程还在用设备上下文）。
        InterlockedExchange(&Ctx->SignalExitRequested, 1);
        KeSetEvent(&Ctx->SigExitEvent, IO_NO_INCREMENT, FALSE);
        (VOID)ZwWaitForSingleObject(handle, FALSE, NULL);
        ZwClose(handle);
        HrxLogLine(HRX_LOG_ERROR,
                   "signal: thread reference failed (status 0x%08X), thread stopped and waited for",
                   status);
        return status;
    }
    ZwClose(handle);
    Ctx->SigThread = thread;
    HrxLogLine(HRX_LOG_INFO, "signal: thread started");
    return STATUS_SUCCESS;
}

// 停线程：置退出请求与退出事件，等线程结束，自第一次退出请求起最多等 HRX_TEARDOWN_THREAD_WAIT_MS
// （hrx_calc.h 的 HrxWaitRemainingMs；上一次已超时的，再调用时只查一次线程是否已结束）。
// 线程在时限内结束时返回 STATUS_SUCCESS，此后没有线程的硬件访问，调用方可以撤销 HPD 与下电。
// 超时返回 STATUS_TIMEOUT 并写一行（对象、已等时间、线程状态）：线程对象留在 SigThread，退出
// 请求保持置位，调用方按 hrx_calc.h 的 HrxTeardownPlan 收尾（[HRX-CAP-CTRL] 的"调用者"）。
// 调用方持 PathMutex，PASSIVE_LEVEL。
NTSTATUS HrxSignalStop(PHRX_DEVICE Ctx)
{
    LARGE_INTEGER timeout;
    NTSTATUS status;
    LONG loops;
    uint32_t waitMs;
    uint32_t state;
    KIRQL irql;

    if (Ctx->SigThread == NULL) {
        return STATUS_SUCCESS;
    }
    if (InterlockedExchange(&Ctx->SignalExitRequested, 1) == 0) {
        Ctx->SigExitTime = HrxSignalNowMs();
    }
    KeSetEvent(&Ctx->SigExitEvent, IO_NO_INCREMENT, FALSE);
    loops = InterlockedCompareExchange(&Ctx->SignalLoops, 0, 0);
    waitMs = HrxWaitRemainingMs(HrxSignalNowMs(), Ctx->SigExitTime, HRX_TEARDOWN_THREAD_WAIT_MS);
    timeout.QuadPart = -10000LL * (LONGLONG)waitMs;
    status = KeWaitForSingleObject(Ctx->SigThread, Executive, KernelMode, FALSE, &timeout);
    if (status == STATUS_TIMEOUT) {
        // 线程状态：状态机的状态、本次等待期间主循环的圈数（圈数一直在涨是在空转，不涨是卡在
        // 一次等待或一个寄存器序列里）与单飞闸。
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        state = Ctx->SignalState;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        HrxLogLine(HRX_LOG_ERROR,
                   "signal: the thread %p has not exited %u ms after the exit request (limit %u ms,"
                   " waited %u ms now; state %u, %ld loops during the wait, single-flight gate %s)",
                   Ctx->SigThread, HrxSignalNowMs() - Ctx->SigExitTime, HRX_TEARDOWN_THREAD_WAIT_MS,
                   waitMs, state, InterlockedCompareExchange(&Ctx->SignalLoops, 0, 0) - loops,
                   (InterlockedCompareExchange(&HrxDiagPowerInFlight, 0, 0) != 0) ? "busy" : "free");
        return STATUS_TIMEOUT;
    }
    ObDereferenceObject(Ctx->SigThread);
    Ctx->SigThread = NULL;
    HrxLogLine(HRX_LOG_INFO, "signal: thread stopped %u ms after the exit request",
               HrxSignalNowMs() - Ctx->SigExitTime);
    return STATUS_SUCCESS;
}

// 移除设备时线程还没退出：把设备上下文交给线程（hrx.h 的 HRX_SIG_OWNER_*）。调用前设备一侧
// 对上下文的访问都已做完；交出之后线程随时可能释放上下文，本函数只用局部变量收尾。
// 返回 1 = 已交出，0 = 线程恰已做完（不再访问上下文），由调用方释放。PASSIVE_LEVEL。
int HrxSignalHandOver(PHRX_DEVICE Ctx)
{
    PVOID thread = Ctx->SigThread;
    LONG prev;

    Ctx->SigThread = NULL;
    prev = InterlockedCompareExchange(&Ctx->SigOwner, HRX_SIG_OWNER_THREAD, HRX_SIG_OWNER_DEVICE);
    if (thread != NULL) {
        ObDereferenceObject(thread);   // 只放本驱动的引用：线程对象在线程结束之前一直有效
    }
    return (prev == HRX_SIG_OWNER_DONE) ? 0 : 1;
}
