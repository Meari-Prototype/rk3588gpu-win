// hrx_audio.c：接收控制器一侧的音频输出（HRX-CAP-AUD-SRC）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 开、微调与关按 [HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"的时机表在信号线程的每一轮末尾调用
// （HrxAudioRound），收尾序列在下电之前关音频（HrxAudioTeardown）。采样率、AUPLL 频率、
// 时钟计划与微调的判定用 hrx_calc.h 的纯函数（HrxAudioFsFromAcr、HrxPllRateRk3588、
// HrxAudClkPlan、HrxAudTargetHz、HrxAudTune），本文件只做寄存器访问与状态发布。
//
// 前提（调用方保证，hrx.h 的原型说明）：调用方持单飞闸（与诊断操作互斥）；接收控制器已上电；
// "能否访问"按调用方刚读出的快照判定通过。写 CRU 与接收控制器之前先把日志落盘
// （[HRX-CAP] 的"日志与拒绝原因"）。共享字段的拷入拷出持 SigLock（硬件访问与落盘
// 都在锁外，与信号线程同一做法）。
//
// CRU 只写 CLK_HDMIRX_AUD 的字段：带写使能的 CLKGATE_CON(61)、CLKSEL_CON(138)
// 与 (140) 整字直写，写使能只含要写的位；不带写使能的 CLKSEL_CON(139) 一次 32 位直写；
// 不开关 PD_VO1，不改共用的父时钟。接收控制器的音频寄存器中，GLOBAL_SWENABLE 与
// AUDIO_PROC_CONFIG0 承载多个子模块的使能位，改音频位用读、改、写；FIFO 的控制与门限是
// 专用寄存器，照两份 Linux 驱动整字直写。

#include "hrx.h"
#include <ntstrsafe.h>

// 微调轮询的间隔（主线允许 200～500 ms，本模块取 250 ms）。
#define HRX_AUDIO_POLL_MS 250u

// 广播音频状态给输入音频驱动（HRX-CAP-AUD-IF）：把当前音频状态拷进消息快照并排工作项，
// 通知在工作项里于 PASSIVE_LEVEL 发出（完整定义在文件末尾"驱动间接口"一节）。
static VOID HrxAudioNotify(PHRX_DEVICE Ctx);
// "驱动间接口"一节（文件末尾）里 HrxAudioNotify 要用的三个函数。
static VOID HrxAudioIfEnsureInit(VOID);
static VOID HrxAudioIfMsgFill(uint32_t Generation, uint32_t Valid, uint32_t SampleRate, HRX_AUDIO_MSG *Msg);
static VOID HrxAudioIfStoreAndQueue(const HRX_AUDIO_MSG *Msg);

// =====================================================================================================================
// 寄存器访问与守卫
// =====================================================================================================================

// 读 CRU 的一个寄存器（块未映射时返回 FALSE，不访问）。CRU 在常开的域里，读不需要守卫。
static BOOLEAN HrxAudioCruRead(PHRX_DEVICE Ctx, uint32_t Offset, uint32_t *Value)
{
    const HRX_REG_BLOCK *b = &Ctx->Blocks[HRX_BLOCK_CRU];

    if (b->Virtual == NULL) {
        return FALSE;
    }
    *Value = *(volatile uint32_t *)((PUCHAR)b->Virtual + Offset);
    return TRUE;
}

// 写 CRU 的一个寄存器（块必已映射：调用方的守卫已核对）。
static VOID HrxAudioCruWrite(PHRX_DEVICE Ctx, uint32_t Offset, uint32_t Value)
{
    *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CRU].Virtual + Offset) = Value;
}

// 读一个接收控制器寄存器 / 整字直写 / 读改写部分位（守卫之后调用，窗口必已映射）。
// 写法与 hrx_hw.c 的 HrxHwCtrlRead / HrxHwCtrlWrite / HrxHwCtrlUpdateBits 相同：那是那个
// 编译单元的静态函数，不跨单元共用（与"输入音频驱动的日志另写一份精简版"同一取舍）。
static uint32_t HrxAudioCtrlRead(PHRX_DEVICE Ctx, uint32_t Offset)
{
    return *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + Offset);
}

static VOID HrxAudioCtrlWrite(PHRX_DEVICE Ctx, uint32_t Offset, uint32_t Value)
{
    *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + Offset) = Value;
}

static VOID HrxAudioCtrlUpdateBits(PHRX_DEVICE Ctx, uint32_t Offset, uint32_t Mask, uint32_t Value)
{
    volatile uint32_t *reg = (volatile uint32_t *)
        ((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + Offset);
    uint32_t v = *reg;

    v = (v & ~Mask) | (Value & Mask);
    *reg = v;
}

// 守卫与落盘（hrx_hw.c 的 HrxHwEdidHpdGuard 同一做法）：接收控制器窗口已映射、"能否访问"
// 按 AccessSnap 判定通过。不通过时写一行原因（同一原因只写第一次），返回 STATUS_DEVICE_NOT_READY。
static NTSTATUS HrxAudioGuard(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, PCSTR What)
{
    HRX_GATE_CHECK acc;

    if (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, What,
                         "%s: controller window not mapped -> STATUS_DEVICE_NOT_READY", What);
        return STATUS_DEVICE_NOT_READY;
    }
    acc = HrxCheckAccessReady(AccessSnap);
    if (acc.Item != 0u) {
        if (acc.Reg >= HRX_SNAP_COUNT) {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item);
        } else if (acc.Bit == HRX_SNAP_BIT_NONE) {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u (%s unread) -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item, HrxSnapRegs[acc.Reg].Name);
        } else {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u (%s bit %u reads 0x%08X)"
                             " -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item, HrxSnapRegs[acc.Reg].Name, acc.Bit, acc.Value);
        }
        return STATUS_DEVICE_NOT_READY;
    }
    HrxLogPersist();
    return STATUS_SUCCESS;
}

// 当前时刻（毫秒，中断时间）：与信号线程、诊断处理函数同一计时基准。取
// KeQueryInterruptTimePrecise 的返回值（100 ns 单位），出参是 24 MHz QPC 计数，不能拿来算毫秒。
static uint32_t HrxAudioNowMs(VOID)
{
    ULONGLONG qpc = 0ull;

    qpc = KeQueryInterruptTimePrecise(&qpc);
    return (uint32_t)(qpc / 10000ull);
}

// =====================================================================================================================
// 读数
// =====================================================================================================================

// 由 ACR 包与 TMDS 时钟读数求采样率：先读 PH2_1 包头，
// 两个包体寄存器的内容才更新（与 AVI 信息帧同一读法，hrx_regs.h 的说明）。N、CTS、TMDS 时钟与
// 原始采样率写回出参（诊断出参与日志用）；采样率由 hrx_calc.h 的 HrxAudioFsFromAcr 计算。
static uint32_t HrxAudioReadFs(PHRX_DEVICE Ctx, uint32_t *N, uint32_t *Cts, uint32_t *TmdsHz,
                               uint32_t *RawFs)
{
    uint32_t pb3_0;
    uint32_t pb7_4;
    uint32_t qpFreqKHz;

    (VOID)HrxAudioCtrlRead(Ctx, HRX_CTRL_ACR_PH2_1);
    pb3_0 = HrxAudioCtrlRead(Ctx, HRX_CTRL_ACR_PB3_0);
    pb7_4 = HrxAudioCtrlRead(Ctx, HRX_CTRL_ACR_PB7_4);
    qpFreqKHz = HrxAudioCtrlRead(Ctx, HRX_CTRL_CMU_TMDSQPCLK_FREQ);
    *Cts = HrxAcrCts(pb3_0);
    *N = HrxAcrN(pb7_4);
    *TmdsHz = qpFreqKHz * 4u * 1000u;
    return HrxAudioFsFromAcr(qpFreqKHz, pb3_0, pb7_4, RawFs);
}

// 读 AUPLL_CON0～CON2（CRU 在常开的域里，未映射时读不到）。
static BOOLEAN HrxAudioReadAupll(PHRX_DEVICE Ctx, uint32_t *Con0, uint32_t *Con1, uint32_t *Con2)
{
    return HrxAudioCruRead(Ctx, HRX_CRU_AUPLL_CON0, Con0) &&
           HrxAudioCruRead(Ctx, HRX_CRU_AUPLL_CON1, Con1) &&
           HrxAudioCruRead(Ctx, HRX_CRU_AUPLL_CON2, Con2);
}

// =====================================================================================================================
// 共享状态的更新（SigLock 内）
// =====================================================================================================================

// 拷入最近一次 ACR 读数（三个字段，SigLock 内）。
static VOID HrxAudioStoreAcr(PHRX_DEVICE Ctx, uint32_t N, uint32_t Cts, uint32_t TmdsHz)
{
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    Ctx->Audio.AcrN = N;
    Ctx->Audio.AcrCts = Cts;
    Ctx->Audio.TmdsHz = TmdsHz;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
}

// 发布音频状态：有效性或采样率变化时 AudioGeneration 加 1（与视频的 Generation 分开计），并把
// 信号描述的音频两项一起更新；变化时调用广播。
static VOID HrxAudioPublish(PHRX_DEVICE Ctx, uint32_t Valid, uint32_t SampleRate)
{
    KIRQL irql;
    uint32_t changed;

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    changed = (Ctx->Audio.Valid != Valid || Ctx->Audio.SampleRate != SampleRate) ? 1u : 0u;
    Ctx->Audio.Valid = Valid;
    Ctx->Audio.SampleRate = SampleRate;
    if (changed != 0u) {
        Ctx->Audio.AudioGeneration = HrxSignalNextGeneration(Ctx->Audio.AudioGeneration);
    }
    Ctx->Signal.AudioPresent = Valid;
    Ctx->Signal.AudioSampleRate = SampleRate;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (changed != 0u) {
        HrxAudioNotify(Ctx);
    }
}

// 广播音频状态给输入音频驱动（HRX-CAP-AUD-IF）：把当前音频状态（代号、有效、采样率）拷进
// 消息快照并保证有一个工作项正在运行。快照的重建点：这里的每次状态变化与设备启动
// （HrxAudioIfStart），因此快照就是当前状态，输入音频驱动的"请求状态"不需要读设备上下文。
// 通知不在本调用里发出：调用方（信号线程的持闸区间、收尾序列）只更新快照，ExNotifyCallback
// 在工作项里于 PASSIVE_LEVEL 发出（机制与收尾见文件末尾"驱动间接口"一节）。
static VOID HrxAudioNotify(PHRX_DEVICE Ctx)
{
    HRX_AUDIO_MSG msg;
    KIRQL irql;

    HrxAudioIfEnsureInit();
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    HrxAudioIfMsgFill(Ctx->Audio.AudioGeneration, Ctx->Audio.Valid, Ctx->Audio.SampleRate, &msg);
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    HrxAudioIfStoreAndQueue(&msg);
}

// =====================================================================================================================
// 时钟与 FIFO
// =====================================================================================================================

// 四个时钟寄存器的写值与读回（诊断出参与日志用）。微调只写 CLKSEL_CON(139)，其余三个字段为 0。
typedef struct {
    uint32_t GateWrite;
    uint32_t GateRead;
    uint32_t Sel138Write;
    uint32_t Sel138Read;
    uint32_t Sel139Write;
    uint32_t Sel139Read;
    uint32_t Sel140Write;
    uint32_t Sel140Read;
} HRX_AUDIO_CLK_LOG;

// HrxAudClkPlanCheck 返回码的日志文字（日志经 ssh 取回，保持英文）。
static PCSTR HrxAudioPlanReason(uint32_t Check)
{
    switch (Check) {
    case HRX_AUD_PLAN_BAD_AUPLL:
        return "AUPLL rate outside 37000000..4294967295 Hz";
    case HRX_AUD_PLAN_BAD_FIXED:
        return "all-zero plan (zero input)";
    case HRX_AUD_PLAN_BAD_FRAC:
        return "fractional numerator 0, denominator 0 or numerator above denominator";
    default:
        return "ok";
    }
}

// 写 CLK_HDMIRX_AUD 的四个寄存器并回读核对（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"；写值来自
// hrx_calc.h 的 HrxAudClkPlan）。核对项：门控三位已打开（CLKGATE_CON(61) bit12～14 读回 0）、
// CLKSEL_CON(138) 的源与分频字段、CLKSEL_CON(139) 整字、CLKSEL_CON(140) 的选择位。
// 任一不符写一行（同一原因只写第一次）并返回 STATUS_IO_DEVICE_ERROR，不继续。
static NTSTATUS HrxAudioClkApply(PHRX_DEVICE Ctx, const HRX_AUD_CLK_PLAN *Plan, HRX_AUDIO_CLK_LOG *Log)
{
    Log->GateWrite = Plan->Clkgate61Write;
    HrxAudioCruWrite(Ctx, HRX_CRU_CLKGATE_61, Plan->Clkgate61Write);
    Log->GateRead = 0u;
    (VOID)HrxAudioCruRead(Ctx, HRX_CRU_CLKGATE_61, &Log->GateRead);

    Log->Sel138Write = Plan->Clksel138Write;
    HrxAudioCruWrite(Ctx, HRX_CRU_CLKSEL_138, Plan->Clksel138Write);
    Log->Sel138Read = 0u;
    (VOID)HrxAudioCruRead(Ctx, HRX_CRU_CLKSEL_138, &Log->Sel138Read);

    Log->Sel139Write = Plan->Clksel139Write;
    HrxAudioCruWrite(Ctx, HRX_CRU_CLKSEL_139, Plan->Clksel139Write);
    Log->Sel139Read = 0u;
    (VOID)HrxAudioCruRead(Ctx, HRX_CRU_CLKSEL_139, &Log->Sel139Read);

    Log->Sel140Write = Plan->Clksel140Write;
    HrxAudioCruWrite(Ctx, HRX_CRU_CLKSEL_140, Plan->Clksel140Write);
    Log->Sel140Read = 0u;
    (VOID)HrxAudioCruRead(Ctx, HRX_CRU_CLKSEL_140, &Log->Sel140Read);

    if ((Log->GateRead & 0x7000u) != 0u ||
        (Log->Sel138Read & 0x01FFu) != (Plan->Clksel138Write & 0x01FFu) ||
        Log->Sel139Read != Plan->Clksel139Write ||
        (Log->Sel140Read & 0x0001u) != (Plan->Clksel140Write & 0x0001u)) {
        HrxLogRejectOnce(HRX_LOG_ERROR, "audio: clock verify",
                         "audio clock write verify failed: CLKGATE_CON(61) wrote 0x%08X read 0x%08X,"
                         " CLKSEL_CON(138) wrote 0x%08X read 0x%08X, CLKSEL_CON(139) wrote 0x%08X"
                         " read 0x%08X, CLKSEL_CON(140) wrote 0x%08X read 0x%08X"
                         " -> STATUS_IO_DEVICE_ERROR",
                         Log->GateWrite, Log->GateRead, Log->Sel138Write, Log->Sel138Read,
                         Log->Sel139Write, Log->Sel139Read, Log->Sel140Write, Log->Sel140Read);
        return STATUS_IO_DEVICE_ERROR;
    }
    return STATUS_SUCCESS;
}

// 音频 FIFO 的重新初始化与三个门限（registers.md"音频"第 3、4 步；主线 snps_hdmirx.c 的
// hdmirx_audio_setup 与 hdmirx_audio_fifo_reinit）：写 AFIFO_INIT_P 1、忙等 200 µs、写 0；
// 门限通过 128，低门限 0x20、高门限 0x160，静音低门限 0x8、静音高门限 0x178。
static VOID HrxAudioFifoInit(PHRX_DEVICE Ctx)
{
    HrxAudioCtrlWrite(Ctx, HRX_CTRL_AUDIO_FIFO_CONTROL, 0x00000001u);
    KeStallExecutionProcessor(HRX_AUDIO_FIFO_INIT_WAIT_US);
    HrxAudioCtrlWrite(Ctx, HRX_CTRL_AUDIO_FIFO_CONTROL, 0x00000000u);
    HrxAudioCtrlWrite(Ctx, HRX_CTRL_AUDIO_FIFO_THR_PASS, HRX_AUDIO_THR_PASS_VALUE);
    HrxAudioCtrlWrite(Ctx, HRX_CTRL_AUDIO_FIFO_THR,
                      (HRX_AUDIO_THR_LOW_VALUE << HRX_AUDIO_THR_LOW_SHIFT) | HRX_AUDIO_THR_HIGH_VALUE);
    HrxAudioCtrlWrite(Ctx, HRX_CTRL_AUDIO_FIFO_MUTE_THR,
                      (HRX_AUDIO_MUTE_THR_LOW_VALUE << HRX_AUDIO_THR_LOW_SHIFT) |
                      HRX_AUDIO_MUTE_THR_HIGH_VALUE);
}

// =====================================================================================================================
// 开、微调、关
// =====================================================================================================================

NTSTATUS HrxAudioOn(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Fs)
{
    HRX_AUD_CLK_PLAN plan;
    HRX_AUDIO_CLK_LOG clkLog;
    uint32_t con0;
    uint32_t con1;
    uint32_t con2;
    uint64_t aupllHz;
    uint32_t check;
    NTSTATUS status;
    KIRQL irql;

    if (Fs == 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio on: fs 0",
                         "audio on: sample rate 0, no clock is programmed -> STATUS_INVALID_PARAMETER");
        return STATUS_INVALID_PARAMETER;
    }
    status = HrxAudioGuard(Ctx, AccessSnap, "audio on");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    if (!HrxAudioReadAupll(Ctx, &con0, &con1, &con2)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio on: cru unmapped",
                         "audio on: the CRU block is not mapped, no clock is programmed"
                         " -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    aupllHz = HrxPllRateRk3588(con0, con1, con2, HRX_XTAL_HZ);
    HrxAudClkPlan(aupllHz, (uint64_t)Fs * 128u, &plan);
    // 计划不通过时一笔也不写（CLKSEL_CON(139) 不带写使能，写入后没有回滚），音频保持关，
    // 下一轮按新读数再判。
    check = HrxAudClkPlanCheck(aupllHz, &plan);
    if (check != HRX_AUD_PLAN_OK) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio on: clock plan",
                         "audio on: clock plan rejected (%s): AUPLL_CON0 0x%08X CON1 0x%08X CON2 0x%08X,"
                         " aupll %llu Hz, fs %u Hz, CLKSEL_CON(139) would be 0x%08X; no clock register"
                         " is written -> STATUS_DEVICE_NOT_READY",
                         HrxAudioPlanReason(check), con0, con1, con2, aupllHz, Fs, plan.Clksel139Write);
        return STATUS_DEVICE_NOT_READY;
    }
    status = HrxAudioClkApply(Ctx, &plan, &clkLog);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    HrxAudioFifoInit(Ctx);
    HrxAudioCtrlUpdateBits(Ctx, HRX_CTRL_AUDIO_PROC_CONFIG0, HRX_CTRL_I2S_EN_MASK, HRX_CTRL_I2S_EN_MASK);
    HrxAudioCtrlUpdateBits(Ctx, HRX_CTRL_GLOBAL_SWENABLE, HRX_CTRL_AUDIO_ENABLE_MASK,
                           HRX_CTRL_AUDIO_ENABLE_MASK);

    // 写值与读回、AUPLL 频率与轮询基准拷进共享状态（SigLock 内），然后置音频有效并发布。
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    Ctx->Audio.Opened = 1u;
    Ctx->Audio.FsUsed = Fs;
    Ctx->Audio.AupllHz = (uint32_t)aupllHz;
    Ctx->Audio.Clksel138Write = clkLog.Sel138Write;
    Ctx->Audio.Clksel138Read = clkLog.Sel138Read;
    Ctx->Audio.Clksel139Write = clkLog.Sel139Write;
    Ctx->Audio.Clksel139Read = clkLog.Sel139Read;
    Ctx->Audio.Clksel140Write = clkLog.Sel140Write;
    Ctx->Audio.Clksel140Read = clkLog.Sel140Read;
    Ctx->Audio.Clkgate61Write = clkLog.GateWrite;
    Ctx->Audio.Clkgate61Read = clkLog.GateRead;
    Ctx->Audio.FifoLevel = 0u;
    Ctx->Audio.Ppm = 0;
    Ctx->Audio.LastPollMs = HrxAudioNowMs();
    Ctx->Audio.PreLevel = 0u;
    Ctx->Audio.NoRateValid = 0u;      // 已开：无效组的"同一组只写一次"重新起算
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    HrxAudioPublish(Ctx, 1u, Fs);
    HrxLogLine(HRX_LOG_INFO,
               "audio: on: fs %u Hz, target %llu Hz, aupll %llu Hz, frac num %u den %u, actual %llu Hz",
               Fs, ((uint64_t)Fs * 128u), aupllHz, (clkLog.Sel139Write >> 16) & 0xFFFFu,
               clkLog.Sel139Write & 0xFFFFu, plan.ActualHz);
    return STATUS_SUCCESS;
}

VOID HrxAudioPoll(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t NowMs)
{
    HRX_AUD_TUNE tune;
    uint32_t n;
    uint32_t cts;
    uint32_t tmdsHz;
    uint32_t rawFs;
    uint32_t status2;
    uint32_t fs;
    uint32_t ovf;
    uint32_t unf;
    uint32_t opened;
    uint32_t check;
    NTSTATUS status;
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    opened = Ctx->Audio.Opened;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (opened == 0u) {
        return;
    }
    status = HrxAudioGuard(Ctx, AccessSnap, "audio poll");
    if (!NT_SUCCESS(status)) {
        return;                        // 音频保持开：下一轮再试
    }
    fs = HrxAudioReadFs(Ctx, &n, &cts, &tmdsHz, &rawFs);
    HrxAudioStoreAcr(Ctx, n, cts, tmdsHz);
    if (fs == 0u) {
        // ACR 求不出采样率：关（[HRX-CAP-AUD] 时机表的第三行；求不出的读数由 HrxAudioRound
        // 的开路径按同一组只写一次日志，这里是关的一路）。
        HrxAudioOff(Ctx, AccessSnap, "ACR gives no standard rate");
        return;
    }
    status2 = HrxAudioCtrlRead(Ctx, HRX_CTRL_AUDIO_FIFO_STATUS2);
    // 音频样本包的"有样本"与"平样本"位（hrx_regs.h 的 AUDIO_PROC_STATUS1）：只读，写进就绪结论，
    // 静音时据它判断信号源送来的是不是平样本。
    {
        uint32_t proc1 = HrxAudioCtrlRead(Ctx, HRX_CTRL_AUDIO_PROC_STATUS1);

        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->Audio.ProcStatus1 = proc1;
        Ctx->Audio.ProcStatus1Read = 1u;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
    }
    ovf = (status2 >> HRX_AUD_FIFO_OVF_BIT) & 1u;
    unf = (status2 >> HRX_AUD_FIFO_UNF_BIT) & 1u;
    HrxAudTune(status2, Ctx->Audio.PreLevel, Ctx->Audio.Ppm, fs, Ctx->Audio.FsUsed, &tune);
    if (ovf != 0u || unf != 0u) {
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->Audio.OvfCount += ovf;
        Ctx->Audio.UnfCount += unf;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
    }

    if (tune.Reset != 0u) {
        // 重设：按当前采样率重做时钟计划与 FIFO 初始化（上溢、下溢与采样率换档都走这一路；fs 在上方
        // 已判非 0）。重做的时钟回读不符时关音频。
        HRX_AUD_CLK_PLAN plan;
        HRX_AUDIO_CLK_LOG clkLog;
        uint32_t fsWas = Ctx->Audio.FsUsed;

        HrxAudClkPlan((uint64_t)Ctx->Audio.AupllHz, (uint64_t)fs * 128u, &plan);
        check = HrxAudClkPlanCheck((uint64_t)Ctx->Audio.AupllHz, &plan);
        if (check != HRX_AUD_PLAN_OK) {
            // 计划不通过：不写时钟寄存器，关音频（下一轮由开路径按新读数重判）。音频关闭后
            // 本行不会连续出现，不占用去重的原因槽（槽数是 STATE 出参的固定上限）。
            HrxLogLine(HRX_LOG_WARNING,
                       "audio reset: clock plan rejected (%s): aupll %u Hz, fs %u Hz,"
                       " CLKSEL_CON(139) would be 0x%08X; no clock register is written,"
                       " the audio output is turned off",
                       HrxAudioPlanReason(check), Ctx->Audio.AupllHz, fs, plan.Clksel139Write);
            HrxAudioOff(Ctx, AccessSnap, "the clock redo plan is rejected");
            return;
        }
        status = HrxAudioClkApply(Ctx, &plan, &clkLog);
        if (!NT_SUCCESS(status)) {
            HrxAudioOff(Ctx, AccessSnap, "the clock redo failed");
            return;
        }
        HrxAudioFifoInit(Ctx);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->Audio.ResetCount++;
        Ctx->Audio.FsUsed = fs;
        Ctx->Audio.Clksel138Write = clkLog.Sel138Write;
        Ctx->Audio.Clksel138Read = clkLog.Sel138Read;
        Ctx->Audio.Clksel139Write = clkLog.Sel139Write;
        Ctx->Audio.Clksel139Read = clkLog.Sel139Read;
        Ctx->Audio.Clksel140Write = clkLog.Sel140Write;
        Ctx->Audio.Clksel140Read = clkLog.Sel140Read;
        Ctx->Audio.Clkgate61Write = clkLog.GateWrite;
        Ctx->Audio.Clkgate61Read = clkLog.GateRead;
        Ctx->Audio.Ppm = 0;
        Ctx->Audio.LastPollMs = NowMs;
        Ctx->Audio.PreLevel = 0u;
        Ctx->Audio.FifoLevel = 0u;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        HrxAudioPublish(Ctx, 1u, fs);
        HrxLogLine(HRX_LOG_INFO, "audio: reset: %s, fs %u Hz (was %u Hz), aupll %u Hz",
                   (ovf != 0u) ? "overflow" : ((unf != 0u) ? "underflow" : "sample rate changed"),
                   fs, fsWas, Ctx->Audio.AupllHz);
        return;
    }

    if (tune.Ppm != Ctx->Audio.Ppm) {
        // 微调：目标频率 = 标称 + 标称 × ppm ÷ 10⁶（HrxAudTargetHz），重算分子分母后一次
        // 32 位直写 CLKSEL_CON(139)，不停时钟、不改门控与选择器（[HRX-CAP-AUD]）。
        HRX_AUD_CLK_PLAN plan;
        HRX_AUDIO_CLK_LOG clkLog;
        uint64_t target = HrxAudTargetHz((uint64_t)Ctx->Audio.FsUsed * 128u, tune.Ppm);

        HrxAudClkPlan((uint64_t)Ctx->Audio.AupllHz, target, &plan);
        check = HrxAudClkPlanCheck((uint64_t)Ctx->Audio.AupllHz, &plan);
        if (check != HRX_AUD_PLAN_OK) {
            // 计划不通过：不写 CLKSEL_CON(139)，关音频。日志行的写法同重设一路。
            HrxLogLine(HRX_LOG_WARNING,
                       "audio tune: clock plan rejected (%s): aupll %u Hz, target %llu Hz,"
                       " CLKSEL_CON(139) would be 0x%08X; CLKSEL_CON(139) is not written,"
                       " the audio output is turned off",
                       HrxAudioPlanReason(check), Ctx->Audio.AupllHz, target, plan.Clksel139Write);
            HrxAudioOff(Ctx, AccessSnap, "the tune plan is rejected");
            return;
        }
        clkLog.GateWrite = 0u;
        clkLog.GateRead = 0u;
        clkLog.Sel138Write = 0u;
        clkLog.Sel138Read = 0u;
        clkLog.Sel140Write = 0u;
        clkLog.Sel140Read = 0u;
        clkLog.Sel139Write = plan.Clksel139Write;
        HrxAudioCruWrite(Ctx, HRX_CRU_CLKSEL_139, plan.Clksel139Write);
        clkLog.Sel139Read = 0u;
        (VOID)HrxAudioCruRead(Ctx, HRX_CRU_CLKSEL_139, &clkLog.Sel139Read);
        if (clkLog.Sel139Read != plan.Clksel139Write) {
            HrxLogRejectOnce(HRX_LOG_ERROR, "audio: tune verify",
                             "audio tune write verify failed: CLKSEL_CON(139) wrote 0x%08X,"
                             " read 0x%08X -> the audio output is turned off",
                             clkLog.Sel139Write, clkLog.Sel139Read);
            HrxAudioOff(Ctx, AccessSnap, "the tune write verify failed");
            return;
        }
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        Ctx->Audio.Clksel139Write = clkLog.Sel139Write;
        Ctx->Audio.Clksel139Read = clkLog.Sel139Read;
        Ctx->Audio.Ppm = tune.Ppm;
        Ctx->Audio.LastTuneMs = NowMs;
        KeReleaseSpinLock(&Ctx->SigLock, irql);
    }

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    Ctx->Audio.FifoLevel = tune.Level;
    Ctx->Audio.PreLevel = tune.Level;
    Ctx->Audio.LastPollMs = NowMs;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    // 微调只更新共享的计数字段，不写日志行（每 250 ms 一次会占满日志）。
}

VOID HrxAudioOff(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, PCSTR Reason)
{
    NTSTATUS status;
    uint32_t opened;
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    opened = Ctx->Audio.Opened;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (opened == 0u) {
        return;
    }
    status = HrxAudioGuard(Ctx, AccessSnap, "audio off");
    if (NT_SUCCESS(status)) {
        HrxAudioCtrlUpdateBits(Ctx, HRX_CTRL_GLOBAL_SWENABLE, HRX_CTRL_AUDIO_ENABLE_MASK, 0u);
    }
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    Ctx->Audio.Opened = 0u;
    Ctx->Audio.FsUsed = 0u;
    Ctx->Audio.Ppm = 0;
    Ctx->Audio.PreLevel = 0u;
    Ctx->Audio.NoRateValid = 0u;
    Ctx->Audio.ProcStatus1Read = 0u;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    HrxAudioPublish(Ctx, 0u, 0u);
    if (NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_INFO, "audio: off: %s", Reason);
    } else {
        // AUDIO_ENABLE 没写成：守卫的原因已单独写一行（同一原因只写第一次），这里补本侧的处置。
        HrxLogLine(HRX_LOG_INFO, "audio: off: %s (the AUDIO_ENABLE write was skipped)", Reason);
    }
}

VOID HrxAudioRound(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Locked,
                   uint32_t DviMode, uint32_t NowMs)
{
    uint32_t n;
    uint32_t cts;
    uint32_t tmdsHz;
    uint32_t rawFs;
    uint32_t fs;
    uint32_t opened;
    KIRQL irql;

    if (Locked == 0u || DviMode != 0u) {
        HrxAudioOff(Ctx, AccessSnap, "not locked or DVI mode");
        return;
    }
    // 锁定且 HDMI 模式：已开则每 250 ms 微调一次（含重设），未开则读 ACR 求采样率并开
    // （这一组的寄存器访问之前重读快照由调用方做，"能否访问"按它判定）。
    if (!NT_SUCCESS(HrxAudioGuard(Ctx, AccessSnap, "audio round"))) {
        return;
    }
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    opened = Ctx->Audio.Opened;
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    if (opened != 0u) {
        if ((uint32_t)(NowMs - Ctx->Audio.LastPollMs) < HRX_AUDIO_POLL_MS) {
            return;
        }
        HrxAudioPoll(Ctx, AccessSnap, NowMs);
        return;
    }
    fs = HrxAudioReadFs(Ctx, &n, &cts, &tmdsHz, &rawFs);
    HrxAudioStoreAcr(Ctx, n, cts, tmdsHz);
    if (fs == 0u) {
        // 求不出采样率：保持关。同一组（N、CTS、TMDS 时钟与原始采样率）只写一次日志
        // （去重的基准在共享状态里，跨轮有效）。
        int logIt;

        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        logIt = (Ctx->Audio.NoRateValid == 0u || Ctx->Audio.NoRateN != n ||
                 Ctx->Audio.NoRateCts != cts || Ctx->Audio.NoRateTmdsHz != tmdsHz) ? 1 : 0;
        if (logIt != 0) {
            Ctx->Audio.NoRateValid = 1u;
            Ctx->Audio.NoRateN = n;
            Ctx->Audio.NoRateCts = cts;
            Ctx->Audio.NoRateTmdsHz = tmdsHz;
        }
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        if (logIt != 0) {
            HrxLogLine(HRX_LOG_WARNING,
                       "audio: no standard rate (N %u, CTS %u, TMDS %u Hz, raw %u Hz),"
                       " audio stays off",
                       n, cts, tmdsHz, rawFs);
        }
        HrxAudioPublish(Ctx, 0u, 0u);
        return;
    }
    (VOID)HrxAudioOn(Ctx, AccessSnap, fs);
}

VOID HrxAudioTeardown(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap)
{
    HrxAudioOff(Ctx, AccessSnap, "device teardown");
}

// =====================================================================================================================
// 驱动间接口（HRX-CAP-AUD-IF，hrx_audio_if.h）：回调对象 \Callback\RkHdmiRxAudio 的建立与登记、
// 音频状态的广播、输入音频驱动"请求状态"的应答与收尾。
// =====================================================================================================================
// 写法照 driver/dispout_audio.c 的 \Callback\RkHdmiAudio（HDMI 输出音频的同一做法），不同处：
//   * 消息是 HRX_AUDIO_MSG（28 字节，代号、有效、采样率与声道数；快照在 SigLock 内按
//     HRX_AUDIO 构造），不是 168 字节的 RKG_DISP_AUDIO_MSG。
//   * "请求状态"不在原缓冲内作答：输入音频驱动的查询只把快照标为待发，当前状态经
//     ExNotifyCallback 广播（[HRX-CAP-AUD] 的"HRX-CAP-AUD-IF"），收到方各自复制消息。
// 共同的要点：
//   * 只在 PASSIVE 访问回调对象与消息；广播经预先分配的一份系统工作项发出（IoObject 是驱动
//     对象，例程返回之前系统保持驱动映像加载）。信号线程在持闸区间与收尾序列只把状态拷进
//     快照并排工作项，通知在工作项里发出，不持 SigLock，也不持单飞闸。
//   * 同一时刻至多一个工作项在排队或执行（Pending 与停止标志在同一个自旋锁里判）；退出时
//     "没有待发就清 Pending"与判空在同一笔临界区里完成，不会出现有待发而没有工作项的窗口。
//   * 收尾（停止、移除与关机通知）先置停止标志、等已排的工作项结束（最多
//     HRX_AUDIO_IF_IDLE_WAIT_MS，到时限仍在执行时保留工作项与对象引用并写一行原因），再广播
//     Valid = 0，然后注销登记、释放对象引用；注销之后不再排队、不再发送。进入 D3 不注销：流随
//     "音频无效"的广播静音，回到 D0 后恢复。
//   * 同一原因只在第一次写日志（HrxLogRejectOnce），其后只计数（STATE 的拒绝表）。
//
// 快照（HrxAudioIfMsg）的重建点：每次音频状态变化（HrxAudioPublish → HrxAudioNotify）与
// 设备启动（HrxAudioIfStart 强制发一次，更正输入音频驱动在本驱动登记之前发过的、没有答复的
// "请求状态"）。因此快照就是当前状态，输入音频驱动的查询只标待发、不读设备上下文。

#define HRX_AUDIO_IF_POOL_TAG 'ARHX'    // 工作项的内存池标签（与 hrx_driver.c 的设备上下文分开）

static PDRIVER_OBJECT   HrxAudioIfDriverObject;    // DriverEntry 交来的驱动对象（工作项的 IoObject）
static PIO_WORKITEM     HrxAudioIfWorkItem;        // 预先分配的工作项；NULL = 没有（未启动或已收尾）
static KEVENT           HrxAudioIfIdleEvent;       // 置位 = 没有工作项在排队或执行
static KSPIN_LOCK       HrxAudioIfLock;            // 保护 Pending、Dirty、快照与停止标志
static KMUTEX           HrxAudioIfSetupMutex;      // 建立对象与登记/注销的串行化
static LONG             HrxAudioIfInit;            // 锁、互斥体与事件只初始化一次
static LONG             HrxAudioIfPending;         // 1 = 工作项在排队或正在运行
static LONG             HrxAudioIfStopped;         // 1 = 收尾已开始：不再排队、不再发送
static LONG             HrxAudioIfDirty;           // 1 = 快照有待发
static HRX_AUDIO_MSG    HrxAudioIfMsg;             // 待发的消息快照（HrxAudioIfLock 保护）
static PCALLBACK_OBJECT HrxAudioIfCallbackObject;  // 收尾等到工作项空闲、注销之后释放
static PVOID            HrxAudioIfCallbackReg;     // ExRegisterCallback 的登记句柄
static HRX_AUDIO_LEVEL_MSG HrxAudioIfLevel;        // 输入音频驱动最近一次的电平报告（HrxAudioIfLock 保护）
static ULONGLONG        HrxAudioIfLevelTime;       // 收到它的时刻（KeQueryInterruptTime）；0 = 还没收到

static IO_WORKITEM_ROUTINE_EX HrxAudioIfWorker;
static VOID    HrxAudioIfCallback(PVOID Context, PVOID Argument1, PVOID Argument2);
static BOOLEAN HrxAudioIfEnsureCallback(VOID);

// 消息布局的编译期核对（逐字段偏移由主机单测锁定，test/hrx/test_audio.c 的 audio msg 一节）。
C_ASSERT(sizeof(HRX_AUDIO_MSG) == HRX_AUDIO_MSG_BYTES);
C_ASSERT(FIELD_OFFSET(HRX_AUDIO_MSG, Version) == 4u);
C_ASSERT(FIELD_OFFSET(HRX_AUDIO_MSG, Type) == 8u);
C_ASSERT(FIELD_OFFSET(HRX_AUDIO_MSG, Generation) == 12u);
C_ASSERT(FIELD_OFFSET(HRX_AUDIO_MSG, Valid) == 16u);
C_ASSERT(FIELD_OFFSET(HRX_AUDIO_MSG, SampleRate) == 20u);
C_ASSERT(FIELD_OFFSET(HRX_AUDIO_MSG, Channels) == 24u);

// 按音频状态造一条状态消息。Valid 为 0 时采样率照消息的约定写 0（[HRX-CAP-AUD] 的消息表），
// 不依赖共享状态里可能的残留取值。
static VOID HrxAudioIfMsgFill(uint32_t Generation, uint32_t Valid, uint32_t SampleRate, HRX_AUDIO_MSG *Msg)
{
    Msg->Size = HRX_AUDIO_MSG_BYTES;
    Msg->Version = HRX_AUDIO_MSG_VERSION;
    Msg->Type = HRX_AUDIO_MSG_TYPE_STATUS;
    Msg->Generation = Generation;
    Msg->Valid = (Valid != 0u) ? 1u : 0u;
    Msg->SampleRate = (Valid != 0u) ? SampleRate : 0u;
    Msg->Channels = HRX_AUDIO_MSG_CHANNELS;
}

// 锁、互斥体与空闲事件只初始化一次（事件初始为置位：没有工作项在排队或执行）。第一次调用
// 在设备启动的 HrxAudioIfStart，先于信号线程与输入音频驱动的回调，之后不会再并发初始化。
static VOID HrxAudioIfEnsureInit(VOID)
{
    if (InterlockedCompareExchange(&HrxAudioIfInit, 1, 0) == 0) {
        KeInitializeSpinLock(&HrxAudioIfLock);
        KeInitializeMutex(&HrxAudioIfSetupMutex, 0);
        KeInitializeEvent(&HrxAudioIfIdleEvent, NotificationEvent, TRUE);
    }
}

// 锁内的排队判定（HrxAudioIfLock 已持有）。回 0 = 本次排队（锁外调 IoQueueWorkItemEx）；
// 1 = 已有工作项正在运行（待发位由它带走）；2 = 已收尾：不排队不发送；3 = 没有工作项
// （分配失败或 DriverEntry 没有交来驱动对象）。
static int HrxAudioIfQueueLocked(VOID)
{
    if (HrxAudioIfStopped != 0) {
        return 2;
    }
    if (HrxAudioIfWorkItem == NULL) {
        return 3;
    }
    if (HrxAudioIfPending != 0) {
        return 1;
    }
    HrxAudioIfPending = 1;
    KeClearEvent(&HrxAudioIfIdleEvent);
    return 0;
}

// 锁外的一行"没有工作项"原因（同一原因只写第一次，其后计数）。
static VOID HrxAudioIfLogNoItem(VOID)
{
    HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: no work item",
                     "audio: if: no status work item (driver object %p), the state is kept and is sent"
                     " after the next device start", (PVOID)HrxAudioIfDriverObject);
}

// 把一条消息存进快照并保证发出：锁内置快照与待发位，锁外按判定排队。
// DISPATCH_LEVEL 也可调（工作项例程之外只有信号线程与收尾序列调用，都在 PASSIVE）。
static VOID HrxAudioIfStoreAndQueue(const HRX_AUDIO_MSG *Msg)
{
    KIRQL   old;
    int     q;

    KeAcquireSpinLock(&HrxAudioIfLock, &old);
    HrxAudioIfMsg = *Msg;
    HrxAudioIfDirty = 1;
    q = HrxAudioIfQueueLocked();
    KeReleaseSpinLock(&HrxAudioIfLock, old);
    if (q == 3) {
        HrxAudioIfLogNoItem();
    }
    if (q == 0) {
        IoQueueWorkItemEx(HrxAudioIfWorkItem, HrxAudioIfWorker, DelayedWorkQueue, NULL);
    }
}

// 快照不动，只把它标为待发（输入音频驱动的"请求状态"：快照在每次状态变化与设备启动时
// 重建，它就是当前状态，不需要读设备上下文）。
static VOID HrxAudioIfQueueCurrent(VOID)
{
    KIRQL   old;
    int     q;

    KeAcquireSpinLock(&HrxAudioIfLock, &old);
    HrxAudioIfDirty = 1;
    q = HrxAudioIfQueueLocked();
    KeReleaseSpinLock(&HrxAudioIfLock, old);
    if (q == 3) {
        HrxAudioIfLogNoItem();
    }
    if (q == 0) {
        IoQueueWorkItemEx(HrxAudioIfWorkItem, HrxAudioIfWorker, DelayedWorkQueue, NULL);
    }
}

// 按需建立回调对象与登记。PASSIVE（工作项例程与启动、收尾序列都在 PASSIVE）。
// HrxAudioIfSetupMutex 串行化对象建立与登记/注销；收尾之后（HrxAudioIfStopped = 1）不再登记。
// 失败时写一行原因（同一原因只写第一次），广播停发，状态留在快照里，下一次状态变化再试。
static BOOLEAN HrxAudioIfEnsureCallback(VOID)
{
    NTSTATUS          st;
    UNICODE_STRING    name;
    OBJECT_ATTRIBUTES attr;
    BOOLEAN           ok;

    st = KeWaitForSingleObject(&HrxAudioIfSetupMutex, Executive, KernelMode, FALSE, NULL);
    if (!NT_SUCCESS(st)) {
        return FALSE;
    }
    if (HrxAudioIfStopped != 0) {
        KeReleaseMutex(&HrxAudioIfSetupMutex, FALSE);
        return FALSE;
    }
    if (HrxAudioIfCallbackObject != NULL && HrxAudioIfCallbackReg != NULL) {
        KeReleaseMutex(&HrxAudioIfSetupMutex, FALSE);
        return TRUE;
    }
    if (HrxAudioIfCallbackObject == NULL) {
        RtlInitUnicodeString(&name, HRX_AUDIO_CALLBACK_NAME);
        InitializeObjectAttributes(&attr, &name,
                                   OBJ_KERNEL_HANDLE | OBJ_OPENIF | OBJ_CASE_INSENSITIVE | OBJ_PERMANENT,
                                   NULL, NULL);
        st = ExCreateCallback(&HrxAudioIfCallbackObject, &attr, TRUE, TRUE);
        if (!NT_SUCCESS(st)) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: create",
                             "audio: if: callback object \\Callback\\RkHdmiRxAudio cannot be created"
                             " (status 0x%08X); status broadcasts stay off", st);
            KeReleaseMutex(&HrxAudioIfSetupMutex, FALSE);
            return FALSE;
        }
    }
    ok = TRUE;
    if (HrxAudioIfCallbackReg == NULL) {
        HrxAudioIfCallbackReg = ExRegisterCallback(HrxAudioIfCallbackObject, HrxAudioIfCallback, NULL);
        if (HrxAudioIfCallbackReg == NULL) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: register",
                             "audio: if: callback \\Callback\\RkHdmiRxAudio cannot be registered"
                             " (ExRegisterCallback returned NULL); status broadcasts stay off");
            ok = FALSE;
        } else {
            HrxLogLine(HRX_LOG_INFO, "audio: if: callback \\Callback\\RkHdmiRxAudio registered"
                       " for status and query");
        }
    }
    KeReleaseMutex(&HrxAudioIfSetupMutex, FALSE);
    return ok;
}

// 工作项例程：把待发的快照发出，发完之后新置的待发位一并发完。退出时"没有待发就清
// Pending、置空闲事件"在同一个 HrxAudioIfLock 临界区内完成（交错分析见临界区内注释），
// 不会出现空闲事件置位而工作项仍挂在队列上的窗口，收尾等到事件之后释放工作项才安全。
// 系统在本例程返回之前保持驱动映像加载（IoObject 是驱动对象）。PASSIVE 的系统工作线程里执行。
static VOID HrxAudioIfWorker(PVOID IoObject, PVOID Context, PIO_WORKITEM IoWorkItem)
{
    UNREFERENCED_PARAMETER(IoObject);
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(IoWorkItem);
    for (;;) {
        HRX_AUDIO_MSG msg;
        KIRQL   old;
        int     send = 0;
        int     done = 0;

        KeAcquireSpinLock(&HrxAudioIfLock, &old);
        if (HrxAudioIfStopped != 0 || HrxAudioIfDirty == 0) {
            HrxAudioIfPending = 0;
            // 清 Pending 与置空闲事件在同一笔临界区内完成（KeSetEvent 在 DISPATCH_LEVEL、
            // Wait = FALSE 合法）：与排队方"置 Pending、清事件"的交错要么发生在本临界区
            // 之前（本例程继续循环发），要么之后（事件被排队方重新清 0 再排一次），收尾
            // 不会在仍有工作项排队或执行时看到事件置位。
            KeSetEvent(&HrxAudioIfIdleEvent, IO_NO_INCREMENT, FALSE);
            done = 1;
        } else {
            msg = HrxAudioIfMsg;
            HrxAudioIfDirty = 0;
            send = 1;
        }
        KeReleaseSpinLock(&HrxAudioIfLock, old);
        if (done) {
            return;
        }
        if (send && HrxAudioIfEnsureCallback()) {
            ExNotifyCallback(HrxAudioIfCallbackObject, &msg, NULL);
            HrxLogLine(HRX_LOG_INFO, "audio: if: status sent: generation %u, valid %u, fs %u, channels %u",
                       msg.Generation, msg.Valid, msg.SampleRate, msg.Channels);
        }
    }
}

// 本驱动登记的回调：输入音频驱动启动时发"请求状态"（类型 2），这里先核对 Size 与 Version
// （HrxAudioMsgCheck），类型 2 时把快照标为待发并排工作项，当前状态由工作项广播；类型 3（电平
// 报告）核对长度后存一份，供就绪结论读取。本驱动自己广播的状态（类型 1）直接忽略；不认识的
// 类型记一次原因后忽略。回调里只读消息、存副本与排队，不访问硬件、不等待。
static VOID HrxAudioIfCallback(PVOID Context, PVOID Argument1, PVOID Argument2)
{
    PHRX_AUDIO_MSG msg = (PHRX_AUDIO_MSG)Argument1;
    unsigned int   why;

    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Argument2);
    if (msg == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: refuse",
                         "audio: if: callback refuse: the message pointer is NULL; message left unchanged");
        return;
    }
    why = HrxAudioMsgCheck(msg);
    if (why == 1u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: refuse small",
                         "audio: if: callback refuse: message %p size %u is smaller than %u"
                         " (version %u, type %u); message left unchanged",
                         (PVOID)msg, msg->Size, HRX_AUDIO_MSG_BYTES, msg->Version, msg->Type);
        return;
    }
    if (why == 2u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: refuse version",
                         "audio: if: callback refuse: message %p version %u is not %u"
                         " (size %u, type %u); message left unchanged",
                         (PVOID)msg, msg->Version, HRX_AUDIO_MSG_VERSION, msg->Size, msg->Type);
        return;
    }
    if (msg->Type == HRX_AUDIO_MSG_TYPE_STATUS) {
        return;                            // 本驱动自己广播的状态
    }
    if (msg->Type == HRX_AUDIO_MSG_TYPE_LEVEL) {
        const HRX_AUDIO_LEVEL_MSG *level = (const HRX_AUDIO_LEVEL_MSG *)msg;
        KIRQL irql;

        if (HrxAudioLevelCheck(level) != 0u) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: refuse small",
                             "audio: if: callback refuse: level report %p size %u is smaller than %u;"
                             " message left unchanged", (PVOID)msg, msg->Size, HRX_AUDIO_LEVEL_BYTES);
            return;
        }
        // 电平报告只存一份（就绪结论读它），不写日志：输入音频驱动在类别变化时自己写行。
        KeAcquireSpinLock(&HrxAudioIfLock, &irql);
        HrxAudioIfLevel = *level;
        HrxAudioIfLevelTime = KeQueryInterruptTime();
        KeReleaseSpinLock(&HrxAudioIfLock, irql);
        return;
    }
    if (msg->Type != HRX_AUDIO_MSG_TYPE_QUERY) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "audio: if: refuse type",
                         "audio: if: callback refuse: message %p type %u is not %u, %u or %u"
                         " (size %u, version %u); message left unchanged",
                         (PVOID)msg, msg->Type, HRX_AUDIO_MSG_TYPE_STATUS, HRX_AUDIO_MSG_TYPE_QUERY,
                         HRX_AUDIO_MSG_TYPE_LEVEL, msg->Size, msg->Version);
        return;
    }
    HrxLogLine(HRX_LOG_INFO, "audio: if: query received, the current status is broadcast");
    HrxAudioIfQueueCurrent();
}

// DriverEntry 交来本驱动的驱动对象：状态通知的工作项以它为 IoObject（IoInitializeWorkItem），
// 系统在工作项例程返回之前保持驱动映像加载。PASSIVE，只调一次。
VOID HrxAudioIfDriverEntry(PDRIVER_OBJECT DriverObject)
{
    HrxAudioIfDriverObject = DriverObject;
}

C_ASSERT(sizeof(HRX_AUDIO_LEVEL_MSG) == HRX_AUDIO_LEVEL_BYTES);

// 输入音频驱动最近一次的电平报告（就绪结论用，[HRX-CAP-CTRL] 的"就绪结论"）。回 1 = 有报告，
// *Level 是它、*AgeMs 是收到距今的毫秒数；回 0 = 还没收到过（或锁还没初始化）。IRQL <= DISPATCH_LEVEL。
int HrxAudioIfGetLevel(HRX_AUDIO_LEVEL_MSG *Level, uint32_t *AgeMs)
{
    KIRQL irql;
    ULONGLONG at;

    if (InterlockedCompareExchange(&HrxAudioIfInit, 0, 0) == 0) {
        return 0;
    }
    KeAcquireSpinLock(&HrxAudioIfLock, &irql);
    *Level = HrxAudioIfLevel;
    at = HrxAudioIfLevelTime;
    KeReleaseSpinLock(&HrxAudioIfLock, irql);
    if (at == 0ull) {
        return 0;
    }
    *AgeMs = (uint32_t)((KeQueryInterruptTime() - at) / 10000ull);
    return 1;
}

// 设备启动：分配工作项、清停止标志、登记回调，并把当前的音频状态强制发一次。PASSIVE，
// 启动设备回调里调用（先于信号线程的启动：回调与快照就绪之后才有音频状态变化）。
VOID HrxAudioIfStart(PHRX_DEVICE Ctx)
{
    HRX_AUDIO_MSG msg;
    KIRQL   old;
    KIRQL   irql;

    HrxAudioIfEnsureInit();
    // 工作项：上一次收尾在空闲之后已释放时，这里按驱动对象重新分配一份（收尾等到时限仍在执行
    // 的那一份保留着，这里直接复用）。分配不到时状态正常
    // 记进快照，不发消息（一行原因，同一原因只写第一次）。
    if (HrxAudioIfWorkItem == NULL && HrxAudioIfDriverObject != NULL) {
        PIO_WORKITEM item = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(),
                                                          HRX_AUDIO_IF_POOL_TAG);

        if (item != NULL) {
            IoInitializeWorkItem(HrxAudioIfDriverObject, item);
            HrxAudioIfWorkItem = item;
        }
    }
    if (HrxAudioIfWorkItem == NULL) {
        HrxAudioIfLogNoItem();
    }
    KeAcquireSpinLock(&HrxAudioIfLock, &old);
    HrxAudioIfStopped = 0;                // 重新允许排队与发送（上一次收尾的工作项若仍在执行，Pending 仍为 1，由它带走待发位）
    KeReleaseSpinLock(&HrxAudioIfLock, old);
    // 快照按当前的音频状态重建并强制发一次（同一状态也发：更正本驱动登记之前没有答复的查询）。
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    HrxAudioIfMsgFill(Ctx->Audio.AudioGeneration, Ctx->Audio.Valid, Ctx->Audio.SampleRate, &msg);
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    (VOID)HrxAudioIfEnsureCallback();
    HrxAudioIfStoreAndQueue(&msg);
}

// 收尾（停止、移除与关机通知的调用点在各自收尾序列的最前，照 dispout_audio.c 的设备停止）：
// 1. 置停止标志：之后不再排队、不再发送；
// 2. 等已排的工作项退出，最多 HRX_AUDIO_IF_IDLE_WAIT_MS（例程只发短消息，输入音频驱动的回调
//    只复制消息并排它自己的工作项，正常在毫秒级结束）。退出了就反初始化并释放工作项；到时限
//    仍在执行时写一行原因，工作项与回调对象的引用都保留（HrxAsyncMayRelease：例程退出前还会
//    用它们），下一次设备启动复用这份工作项；
// 3. 广播 Valid = 0 的最后一条（代号取当前值；收尾序列随后关音频，寄存器一侧的"音频无效"
//    不再广播，没关成时输入音频驱动也按无效处理）。这一条不经过工作项。工作项超时仍在执行时，
//    它手上那一条可能晚于这一条到达输入音频驱动（原因行写明）；
// 4. ExUnregisterCallback 注销登记（它只等本驱动的回调例程正在进行的调用，与工作项无关），
//    工作项已退出时再 ObDereferenceObject 释放对象引用。
// 之后输入音频驱动的"请求状态"得不到应答，按基本播放工作；下一次设备启动重新登记。PASSIVE。
// 可重复调用（第二次起空闲事件已置位、登记已注销，直接返回）。
VOID HrxAudioIfShutdown(PHRX_DEVICE Ctx)
{
    HRX_AUDIO_MSG msg;
    PIO_WORKITEM  item = NULL;
    LARGE_INTEGER timeout;
    KIRQL   old;
    KIRQL   irql;
    NTSTATUS st;
    uint32_t idle;

    HrxAudioIfEnsureInit();
    KeAcquireSpinLock(&HrxAudioIfLock, &old);
    HrxAudioIfStopped = 1;
    KeReleaseSpinLock(&HrxAudioIfLock, old);
    timeout.QuadPart = -(LONGLONG)HRX_AUDIO_IF_IDLE_WAIT_MS * 10000LL;
    st = KeWaitForSingleObject(&HrxAudioIfIdleEvent, Executive, KernelMode, FALSE, &timeout);
    idle = HrxAsyncMayRelease((st == STATUS_SUCCESS) ? HRX_POLL_DONE : HRX_POLL_TIMEOUT);
    if (idle == 0u) {
        HrxLogLine(HRX_LOG_ERROR,
                   "audio: if: shutdown: the status work item %p is still running %u ms after the stop"
                   " (wait status 0x%08X); the work item and the callback object reference are kept,"
                   " and the message it carries may reach the input audio driver after the valid 0 broadcast",
                   (PVOID)HrxAudioIfWorkItem, HRX_AUDIO_IF_IDLE_WAIT_MS, st);
    } else {
        // 工作项指针的读清放进 HrxAudioIfLock 临界区：停止、移除与关机通知并发进入本函数时，
        // 只有一次拿到非空指针并释放，另一次拿到 NULL 跳过，不会双重释放仍挂在系统工作队列上
        // 或刚释放过的工作项。
        KeAcquireSpinLock(&HrxAudioIfLock, &old);
        item = HrxAudioIfWorkItem;
        HrxAudioIfWorkItem = NULL;
        KeReleaseSpinLock(&HrxAudioIfLock, old);
    }
    if (item != NULL) {
        IoUninitializeWorkItem(item);
        ExFreePoolWithTag(item, HRX_AUDIO_IF_POOL_TAG);
    }
    KeAcquireSpinLock(&Ctx->SigLock, &irql);
    HrxAudioIfMsgFill(Ctx->Audio.AudioGeneration, 0u, 0u, &msg);
    KeReleaseSpinLock(&Ctx->SigLock, irql);
    st = KeWaitForSingleObject(&HrxAudioIfSetupMutex, Executive, KernelMode, FALSE, NULL);
    if (NT_SUCCESS(st)) {
        if (HrxAudioIfCallbackReg != NULL) {
            ExNotifyCallback(HrxAudioIfCallbackObject, &msg, NULL);
            HrxLogLine(HRX_LOG_INFO, "audio: if: shutdown: valid 0 broadcast,"
                       " the callback registration is removed");
            ExUnregisterCallback(HrxAudioIfCallbackReg);
            HrxAudioIfCallbackReg = NULL;
        }
        if (HrxAudioIfCallbackObject != NULL && idle != 0u) {
            ObDereferenceObject(HrxAudioIfCallbackObject);
            HrxAudioIfCallbackObject = NULL;
        }
        KeReleaseMutex(&HrxAudioIfSetupMutex, FALSE);
    }
}
