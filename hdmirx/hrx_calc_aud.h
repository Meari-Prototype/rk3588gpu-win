// hrx_calc_aud.h：音频的纯函数（ACR 采样率、AUPLL 频率、CLK_HDMIRX_AUD 的时钟计划与 FIFO 微调）。
// 文档：HRX-CAP-AUD-SRC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。先包含 hrx_regs.h 与 ../common/ratapprox.h，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"
#include "../common/ratapprox.h"   // 小数分频的最佳分数逼近（与显示输出的锁相环共用）

// =====================================================================================================================
// 音频的纯函数（HRX-CAP-AUD-SRC）：ACR 采样率、AUPLL 频率、CLK_HDMIRX_AUD 的时钟计划与 FIFO 微调。
// 规则与理由见 [HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"一节，寄存器读数见 [HRX-CAP-AUD]。
// 本节只做计算、不访问寄存器；寄存器的偏移与位随寄存器访问一起进 hrx_regs.h。
// =====================================================================================================================

// AUDIO_FIFO_STATUS2（0x0478）的判定位与水位（docs/external/rk3588-hdmirx/registers.md"音频"第 6 步）。
#define HRX_AUD_FIFO_LEVEL_MASK 0x0000FFFFu // [15:0]：FIFO 水位
#define HRX_AUD_FIFO_OVF_BIT    24u         // bit24：上溢（AFIFO_OVERFLOW_ST）
#define HRX_AUD_FIFO_UNF_BIT    25u         // bit25：下溢（AFIFO_UNDERFLOW_ST）

// 微调的目标水位：FIFO 初始化之后，水位到门限通过值（AUDIO_FIFO_THR_PASS 写 128，以 4 项为单位）才开始向 I2S
// 送出，起步水位就是 128 × 4 = 512 项（registers.md"音频"第 4、6 步）。微调把水位稳在起步的位置，上下余量
// 与初始化时相同。
#define HRX_AUD_FIFO_TARGET 512u

// 原始采样率认作 32、44.1、48 kHz 之一的相对容差（千分之十，即 1%）。偏差来源：信号源的采样时钟（IEC 60958-3
// 的 Level II 为 ±1000 ppm）与 TMDS 时钟读数的 4 kHz 量化（25 MHz 时约 160 ppm），两项合计不到 0.2%；1% 留出
// 五倍余量，又远小于相邻两档之间的间隔（44.1 与 48 kHz 相差 8.5%），不会认错档。
#define HRX_AUD_FS_TOL_PERMILLE 10u

// 微调的控制律参数（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"的"微调"）。
// - 死区 ±16 项：一个音频采样包最多带 4 个采样帧，双声道是 8 项；水位读在包到达与 I2S 取走之间，读数本身就有
//   约一个包的起伏，死区取它的两倍，死区内不改时钟。
// - 比例 4 ppm/项（作用在"本轮比上一轮"的水位变化上）、积分 1/2 ppm/项（作用在偏差上）：速度式 PI，每轮在
//   当前微调量上加 4 ×（本轮 − 上一轮）+ 偏差 ÷ 2。对象模型：时钟每偏 1 ppm，48 kHz 双声道的水位每 250 ms 漂
//   0.024 项；按这个增益，闭环的自然频率约每轮 0.11 弧度、阻尼比约 0.45，约 80 轮（20 s）内收敛。声道数与
//   采样率改变增益（32 kHz 双声道到 48 kHz 八声道为 0.016～0.096 项/ppm），主机单测在这个范围内都收敛。
// - 上限 ±1000 ppm：IEC 60958-3 Level II 允许信号源的采样时钟偏 ±1000 ppm，微调要能跟到这个范围。
#define HRX_AUD_TUNE_DEADBAND    16
#define HRX_AUD_TUNE_KP          4
#define HRX_AUD_TUNE_KI_DIV      2
#define HRX_AUD_TUNE_MAX_PPM     1000

// CLK_HDMIRX_AUD 的三个整字写值（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"：源选 AUPLL、整数分频 ÷1、
// 选择器走小数分频）。带写使能的寄存器高 16 位是写使能、低 16 位才是写入的值（TRM 第一册 CRU，
// ext-src/rk3588-trm/text/part1-ch02-cru.txt:6835），写使能只含要写的位（同一寄存器的其余字段不动）：
// CLKSEL_CON(138) 值 bit8 = 1（选 AUPLL）、[7:0] = 0（分频码 0 = ÷1），写使能 0x01FF；
// CLKSEL_CON(140) 值 bit0 = 1（取小数分频），写使能 0x0001；
// 三个门控在 CLKGATE_CON(61) 的 bit12～14（src、frac、clk_hdmirx_aud），值三位清 0（开门控），
// 写使能 0x7000。
// CLKSEL_CON(139) 不带写使能（TRM 第一册 CRU，ext-src/rk3588-trm/text/part1-ch02-cru.txt:6812），
// 分子分母一次 32 位直写，不在这里。
#define HRX_AUD_CLKSEL_138_WRITE 0x01FF0100u
#define HRX_AUD_CLKSEL_140_WRITE 0x00010001u
#define HRX_AUD_GATE61_WRITE     0x70000000u

// ACR 包体里的 CTS 与 N：包体字节 1～3 是 CTS、4～6 是 N，各 20 位，高位字节在前，字节 1 与 4 只用低 4 位
// （registers.md 的 PKTDEC_ACR_* 一行）。包解码器把包体字节 k 放在 PB3_0 或 PB7_4 的 [8×(k mod 4)+7 : 8×(k mod 4)]，
// 字节 0 在 PB3_0 的 [7:0]，所以 CTS 由 PB3_0 的第 1、2、3 字节拼成，N 由 PB7_4 的第 0、1、2 字节拼成。
static __inline uint32_t HrxAcrCts(uint32_t AcrPb3_0)
{
    uint32_t b1 = (AcrPb3_0 >> 8) & 0xFFu;
    uint32_t b2 = (AcrPb3_0 >> 16) & 0xFFu;
    uint32_t b3 = (AcrPb3_0 >> 24) & 0xFFu;

    return ((b1 & 0x0Fu) << 16) | (b2 << 8) | b3;
}

static __inline uint32_t HrxAcrN(uint32_t AcrPb7_4)
{
    uint32_t b4 = AcrPb7_4 & 0xFFu;
    uint32_t b5 = (AcrPb7_4 >> 8) & 0xFFu;
    uint32_t b6 = (AcrPb7_4 >> 16) & 0xFFu;

    return ((b4 & 0x0Fu) << 16) | (b5 << 8) | b6;
}

// 由 ACR 与 TMDS 时钟读数求采样率。接收端按 128 × fs = f_TMDS × N ÷ CTS 恢复采样率（[DSP-AUD]
// 的"音频时钟再生（N 与 CTS）"）；f_TMDS = QpFreqKHz × 4 kHz（CMU_TMDSQPCLK_FREQ 以 4 kHz 为单位）。
// RawFs 写出四舍五入到整 Hz 的原始采样率（诊断与日志用），CTS 为 0 时为 0，超过 32 位时为 0xFFFFFFFF。
// 返回值：原始采样率与 32、44.1、48 kHz 中最近的一档相差不超过该档的 HRX_AUD_FS_TOL_PERMILLE 千分比时返回该档，
// 否则返回 0（判"音频无效"）。只认这三档是因为 EDID 只声明这三种（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"）；88.2 kHz
// 及以上与离三档都远的读数都返回 0，不猜一个采样率。
static __inline uint32_t HrxAudioFsFromAcr(uint32_t QpFreqKHz, uint32_t AcrPb3_0,
                                           uint32_t AcrPb7_4, uint32_t *RawFs)
{
    static const uint32_t rates[3] = { 32000u, 44100u, 48000u };
    uint32_t cts = HrxAcrCts(AcrPb3_0);
    uint32_t n = HrxAcrN(AcrPb7_4);
    uint64_t den = 128ull * cts;
    uint64_t fs;
    uint64_t gap;
    uint32_t best = 0u;
    uint64_t bestGap = 0ull;
    uint32_t i;

    *RawFs = 0u;
    if (cts == 0u) {
        return 0u;
    }
    // f_TMDS 不超过 2^32 × 4000 Hz、N 不超过 2^20，乘积在 64 位之内
    fs = ((uint64_t)QpFreqKHz * 4000ull * n + den / 2u) / den;
    *RawFs = (fs > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fs;
    for (i = 0u; i < 3u; i++) {
        gap = (fs >= rates[i]) ? (fs - rates[i]) : (rates[i] - fs);
        if (best == 0u || gap < bestGap) {
            best = rates[i];
            bestGap = gap;
        }
    }
    if (bestGap * 1000ull > (uint64_t)best * HRX_AUD_FS_TOL_PERMILLE) {
        return 0u;
    }
    return best;
}

// RK3588 的 PLL 频率（厂商时钟驱动 clk-pll.c 的 rockchip_rk3588_pll_recalc_rate，1385～1425 行）：
// m = CON0[9:0]、p = CON1[5:0]、s = CON1[8:6]、k = CON2[15:0]（TRM 第一册 CRU 的 AUPLL_CON0～CON2，
// ext-src/rk3588-trm/text/part1-ch02-cru.txt:1942 起）。
// 频率 = 父时钟 × m ÷ p；k 的 bit15 为 0 时加 父时钟 × k ÷ (p × 65536)，为 1 时 k 是负小数，
// 取 16 位补码的绝对值后减（主线 (~(k-1)) & 0xFFFF 的写法）；整体再右移 s。
// 本模块用它由 AUPLL_CON0～CON2 的读数算 AUPLL 的实际频率，不写死 786.432 MHz。
// p 为 0 时按主线返回父时钟（寄存器未配置的读法）。m 与 s 超出 TRM 的硬件范围
// （AUPLL_CON0 的 64 ≤ m ≤ 1023、AUPLL_CON1 的 0 ≤ s ≤ 6，ext-src/rk3588-trm/text/part1-ch02-cru.txt
// 的 CRU_AUPLL_CON0、CRU_AUPLL_CON1）时返回 0，表示读数不是有效配置、频率算不出；负小数
// 大于整数部分时同样返回 0，不让无符号减法回绕成一个很大的频率（m 在范围内时不会发生，
// 检查留作防护）。厂商驱动不做这两项检查。
#define HRX_PLL_M_MIN 64u
#define HRX_PLL_S_MAX 6u
static __inline uint64_t HrxPllRateRk3588(uint32_t Con0, uint32_t Con1, uint32_t Con2, uint64_t ParentHz)
{
    uint32_t m = Con0 & 0x000003FFu;
    uint32_t p = Con1 & 0x0000003Fu;
    uint32_t s = (Con1 >> 6) & 0x7u;
    uint32_t k = Con2 & 0x0000FFFFu;
    uint64_t rate;

    if (p == 0u) {
        return ParentHz;
    }
    if (m < HRX_PLL_M_MIN || s > HRX_PLL_S_MAX) {
        return 0ull;
    }
    rate = (ParentHz * m) / p;
    if ((k & 0x00008000u) != 0u) {
        uint32_t kAbs = (~(k - 1u)) & 0x0000FFFFu;
        uint64_t sub = (ParentHz * kAbs) / ((uint64_t)p * 65536u);

        if (sub > rate) {
            return 0ull;
        }
        rate -= sub;
    } else {
        rate += (ParentHz * k) / ((uint64_t)p * 65536u);
    }
    return rate >> s;
}

// 小数分频分子过小时的放大（厂商 clk-fractional-divider.c 的 clk_fd_set_rate，150～190 行）：
// 分子在 1～3 时硬件的分子寄存器低两位被省去（按补偿算会出大偏差），分母为奇数时分子分母
// 同乘 ceil(4 ÷ 分子)；分母为偶数时保持不变（保 50% 占空比）；放大后分母超过 16 位时取掩码值。
static __inline void HrxAudFracEnlarge(uint32_t *Num, uint32_t *Den)
{
    uint32_t m = *Num;
    uint32_t n = *Den;

    if (m < 4u && m != 0u) {
        uint32_t val = (n % 2u == 0u) ? 1u : ((4u + m - 1u) / m);
        n *= val;
        m *= val;
        if (n > 0xFFFFu) {
            n = 0xFFFFu;
        }
    }
    *Num = m;
    *Den = n;
}

// CLK_HDMIRX_AUD 的时钟计划输出。四个写值由 HrxAudClkPlan 填（三个固定写值见上面的宏）。
typedef struct {
    uint32_t Clksel138Write; // CLKSEL_CON(138)：写使能 0x01FF 加 bit8 = 1（源 AUPLL）、[7:0] = 0（÷1）
    uint32_t Clksel139Write; // CLKSEL_CON(139)：高 16 位分子、低 16 位分母（不带写使能，整字直写）
    uint32_t Clksel140Write; // CLKSEL_CON(140)：写使能 bit0 加 bit0 = 1（取小数分频）
    uint32_t Clkgate61Write; // CLKGATE_CON(61)：写使能 bit12～14，三位清 0（开门控）
    uint64_t ActualHz;       // 实际输出频率 = AUPLL × 分子 ÷ 分母（整数除法，与硬件算式一致）
} HRX_AUD_CLK_PLAN;

// 生成 CLK_HDMIRX_AUD 的时钟计划（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"）：分子分母取上限 0xFFFF 内最接近
// 目标频率 ÷ AUPLL 频率的分数（common/ratapprox.h 的 RkgRatApprox）后放大（上方函数），
// 实际频率按放大后的分子分母计算，与写进 CLKSEL_CON(139) 的值一致。
// AupllHz 由 HrxPllRateRk3588 从 AUPLL_CON0～CON2 的读数计算；TargetHz 由 HrxAudTargetHz
// 从标称频率与微调量计算。两个输入为 0 时输出全 0（调用方不得写入），避免除以 0。
// 调用方写入之前经下方的 HrxAudClkPlanCheck 判定。
static __inline void HrxAudClkPlan(uint64_t AupllHz, uint64_t TargetHz, HRX_AUD_CLK_PLAN *Out)
{
    uint32_t num;
    uint32_t den;

    if (AupllHz == 0ull || TargetHz == 0ull) {
        Out->Clksel138Write = 0u;
        Out->Clksel139Write = 0u;
        Out->Clksel140Write = 0u;
        Out->Clkgate61Write = 0u;
        Out->ActualHz = 0ull;
        return;
    }
    RkgRatApprox(TargetHz, AupllHz, 0xFFFFu, 0xFFFFu, &num, &den);
    HrxAudFracEnlarge(&num, &den);
    Out->Clksel138Write = HRX_AUD_CLKSEL_138_WRITE;
    Out->Clksel139Write = ((num & 0xFFFFu) << 16) | (den & 0xFFFFu);
    Out->Clksel140Write = HRX_AUD_CLKSEL_140_WRITE;
    Out->Clkgate61Write = HRX_AUD_GATE61_WRITE;
    Out->ActualHz = (AupllHz * num) / den;
}

// 时钟计划能否写入硬件（调用方在写 CLKGATE_CON(61)、CLKSEL_CON(138)～(140) 之前判定；
// 不通过时一笔也不写）。CLKSEL_CON(139) 不带写使能，写入后没有回滚，因此在写之前判。
// 返回 HRX_AUD_PLAN_OK 或第一项不通过的原因，判定次序：
// 1. AupllHz 在 HRX_AUD_AUPLL_MIN_HZ～HRX_AUD_AUPLL_MAX_HZ 内。下限取厂商时钟驱动的
//    RK3588_PLL_FOUT_MIN（37 MHz，ext-src/rockchip-kernel-6.1-mpp/drivers/clk/rockchip/clk-pll.c）；
//    上限取 32 位最大值：AUPLL 频率缓存与诊断出参都是 32 位（厂商上限 RK3588_PLL_FOUT_MAX 为
//    4500 MHz，超过 32 位的读数不截断，直接判不通过）。
// 2. 三个固定写值齐全（全零计划即输入为 0，调用方不得写入）。
// 3. 分子、分母都不为 0，且分子不大于分母：小数分频的输出 = 输入 × 分子 ÷ 分母（TRM 第一册 CRU
//    的 Fracdiv，ext-src/rk3588-trm/text/part1-ch02-cru.txt），通用小数分频驱动在目标不小于父时钟
//    时直接取父时钟、不设大于 1 的比值（ext-src/rockchip-kernel-6.1-mpp/drivers/clk/clk-fractional-divider.c
//    的 clk_fd_round_rate）。三项都通过时实际频率不小于 37 MHz ÷ 65535，不为 0。
#define HRX_AUD_PLAN_OK          0u
#define HRX_AUD_PLAN_BAD_AUPLL   1u
#define HRX_AUD_PLAN_BAD_FIXED   2u
#define HRX_AUD_PLAN_BAD_FRAC    3u
#define HRX_AUD_AUPLL_MIN_HZ     37000000ull
#define HRX_AUD_AUPLL_MAX_HZ     0xFFFFFFFFull
static __inline uint32_t HrxAudClkPlanCheck(uint64_t AupllHz, const HRX_AUD_CLK_PLAN *Plan)
{
    uint32_t num = (Plan->Clksel139Write >> 16) & 0xFFFFu;
    uint32_t den = Plan->Clksel139Write & 0xFFFFu;

    if (AupllHz < HRX_AUD_AUPLL_MIN_HZ || AupllHz > HRX_AUD_AUPLL_MAX_HZ) {
        return HRX_AUD_PLAN_BAD_AUPLL;
    }
    if (Plan->Clksel138Write != HRX_AUD_CLKSEL_138_WRITE || Plan->Clksel140Write != HRX_AUD_CLKSEL_140_WRITE ||
        Plan->Clkgate61Write != HRX_AUD_GATE61_WRITE) {
        return HRX_AUD_PLAN_BAD_FIXED;
    }
    if (num == 0u || den == 0u || num > den) {
        return HRX_AUD_PLAN_BAD_FRAC;
    }
    return HRX_AUD_PLAN_OK;
}

// 微调的目标频率：标称偏 Ppm 个百万分之一，即标称 ± 标称 × |Ppm| ÷ 10⁶，偏移量四舍五入到整 Hz。
// Ppm 为 0 时返回标称。
static __inline uint64_t HrxAudTargetHz(uint64_t NominalHz, int32_t Ppm)
{
    uint32_t absPpm = (Ppm >= 0) ? (uint32_t)Ppm : (uint32_t)-Ppm;
    uint64_t delta;

    if (absPpm == 0u) {
        return NominalHz;
    }
    delta = ((NominalHz * absPpm) + 500000ull) / 1000000ull;
    return (Ppm >= 0) ? NominalHz + delta : NominalHz - delta;
}

// 一轮微调的判定输出。
typedef struct {
    uint32_t Reset; // 1 = 要重设：上溢、下溢或采样率换了档（重做时钟计划与 FIFO 初始化）
    int32_t  Ppm;   // 本轮之后应生效的微调量（相对标称，±HRX_AUD_TUNE_MAX_PPM 内）；与当前值相同时不必改时钟
    uint32_t Level; // 本轮的水位，写回上下文供下一轮算水位变化：重设时为 0，其余为本轮读数
} HRX_AUD_TUNE;

// 一轮微调的判定（每 250 ms 一次；控制律与参数的理由见上方 HRX_AUD_TUNE_* 的说明与 [HRX-CAP-AUD]）：
// 1. AUDIO_FIFO_STATUS2 的上溢位（bit24）或下溢位（bit25）为 1：FIFO 已经失步，微调救不回来，要求重设。
// 2. FsNow 不为 0 且不等于 FsUsed：信号源换了采样率（FsNow 只会是三档之一），要求重设。FsNow 为 0（ACR 求不出
//    采样率）时这里不判，由调用方整体关音频。
// 3. 其余情况算新的微调量，初值是当前的 PpmNow：
//    - 水位为 0：FIFO 里没有样本（信号源静音或还没开始送），没有可比的偏差，保持不变；
//    - 偏差（水位 − 512）在死区 ±16 之内：保持不变；
//    - 否则加 偏差 ÷ 2（向零取整），上一轮水位已知（PreLevel 不为 0）时再加 4 ×（本轮 − 上一轮），结果限在 ±1000。
//    水位高于目标说明本地时钟慢于信号源，微调量向正方向走，时钟调快；低于目标时相反。
// 重设时 Level 为 0、Ppm 为 0（调用方按标称重做时钟）。
static __inline void HrxAudTune(uint32_t FifoStatus2, uint32_t PreLevel, int32_t PpmNow, uint32_t FsNow,
                                uint32_t FsUsed, HRX_AUD_TUNE *Out)
{
    uint32_t level = FifoStatus2 & HRX_AUD_FIFO_LEVEL_MASK;
    int32_t  offset = (int32_t)level - (int32_t)HRX_AUD_FIFO_TARGET;
    int32_t  ppm = PpmNow;

    Out->Reset = 0u;
    Out->Level = level;
    Out->Ppm = PpmNow;
    if (((FifoStatus2 >> HRX_AUD_FIFO_OVF_BIT) & 1u) != 0u || ((FifoStatus2 >> HRX_AUD_FIFO_UNF_BIT) & 1u) != 0u ||
        (FsNow != 0u && FsNow != FsUsed)) {
        Out->Reset = 1u;
        Out->Level = 0u;
        Out->Ppm = 0;
        return;
    }
    if (level == 0u || (offset >= -HRX_AUD_TUNE_DEADBAND && offset <= HRX_AUD_TUNE_DEADBAND)) {
        return;
    }
    ppm += offset / HRX_AUD_TUNE_KI_DIV;
    if (PreLevel != 0u) {
        ppm += HRX_AUD_TUNE_KP * ((int32_t)level - (int32_t)PreLevel);
    }
    if (ppm > HRX_AUD_TUNE_MAX_PPM) {
        ppm = HRX_AUD_TUNE_MAX_PPM;
    } else if (ppm < -HRX_AUD_TUNE_MAX_PPM) {
        ppm = -HRX_AUD_TUNE_MAX_PPM;
    }
    Out->Ppm = ppm;
}
