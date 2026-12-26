// hrx_calc.h：采集驱动的纯函数——资源解析与自映射块表、快照解码与两项判定、
// 上电与下电的步骤表与执行器、写 EDID 的寄存器序列、EDID 读出与期望字节的比较、
// DDC 两根线与 HPD 脚电平采样的计数、信号描述与帧布局与缓冲状态机、模式表与交集、
// 音频的采样率与 AUPLL 频率与音频时钟计划与微调判定。
// 文档：HRX-CAP-AVS-DRV（资源解析）、HRX-CAP-CTRL-REG（快照与判定）、
// HRX-CAP-CTRL-PWR（步骤表与执行器）、HRX-CAP-CTRL-EDID（写 EDID 的寄存器序列）、
// HRX-CAP-FDMA（帧布局、缓冲状态机）、HRX-CAP-AVS-FLT（模式表与交集）、
// HRX-CAP-AUD-SRC（音频的四个纯函数，在 hrx_calc_aud.h）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯函数头：不包含内核头，主机单测的共用头 test/hrx/hosttest_hrx.h 直接包含本文件；
// 内核侧经 hrx.h 在 ntddk.h 之后包含。定宽整数照 driver/rk3588gpu_wddm.h 的做法：
// 用户态用 <stdint.h>；内核态 km/crt 没有 stdint.h，包含它会把 vcruntime.h 拖进来，
// 与 km/crt 的宏重定义（C4005，/WX 报错），所以用编译器内建类型 typedef——
// 这组 typedef 与快照寄存器的定义都在 hrx_regs.h，本文件开头包含它。
// hrx_driver.c 用 C_ASSERT 核对本文件自定的资源常量与 wdm.h 的一致。
// 规则来源：[HRX-CAP-AVS] 的"资源与映射"、[HRX-CAP-CTRL] 的
// "HRX-CAP-CTRL-REG 寄存器与快照"两节。
//
// 本文件是伞头：资源解析与自映射块表、注册表开关、就绪结论三节在本文件，其余各节按主题原样拆进 7 个子头。
// 子头各自 #pragma once，先包含 hrx_regs.h 与所依赖的子头，可以单独包含；包含方照旧只包含本文件。
//   hrx_calc_pwr.h：快照、判定用的小函数、能否上电与能否访问、快照解码、5V 去抖、5V 检测脚的配置序列、
//     DDC 两个脚的电气配置、DDC 两根线与 HPD 脚的电平采样、上电与下电的步骤表与执行器。
//   hrx_calc_phy.h：写 EDID 的寄存器序列、DDC 从机最小复位、PHY 配置之前的 5V 判定、写 EDID 之后的校验、
//     5V 有效后的子模块与 PHY 配置。
//   hrx_calc_sig.h：信号描述（锁定条件、时序与色彩格式）、信号源属性与交叉核对。
//   hrx_calc_sigfsm.h：信号状态机（状态与转换、诊断 replug）、线程的一轮处理、退出与收尾序列、
//     锁定后的比较与一轮的提交、驱动计数、状态转换环与调试开关。
//   hrx_calc_frame.h：帧 DMA 自检时取画面的亮度、帧布局、画面判读、缓冲状态机、可缓存帧缓冲的缓存维护协调。
//   hrx_calc_pin.h：交帧率的统计窗口、模式表与交集、引脚处理函数的判定、信号代号变化时流的规则、
//     同一代号内帧 DMA 停了或不出帧时的恢复。
//   hrx_calc_aud.h：音频的纯函数（ACR 采样率、AUPLL 频率、CLK_HDMIRX_AUD 的时钟计划与 FIFO 微调），
//     ../common/ratapprox.h 的包含随它。
// tools/test/test-hrx-check.ps1 只读本文件，按正则核"就绪结论"一节的 HRX_READY_* 与 HrxReadyCodeText，
// 所以注册表开关与就绪结论两节留在本文件原位。

#pragma once

#include "hrx_regs.h"

// 描述符类型：与 wdm.h 的 CmResourceType* 取值一致（Interrupt = 2，Memory = 3）。
#define HRX_RES_TYPE_INTERRUPT 2u
#define HRX_RES_TYPE_MEMORY    3u

// 5V 的 GPIO 中断标志：与 wdm.h 的 CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT（0x10）一致。
#define HRX_RES_FLAG_SECONDARY 0x00000010u

// 接收控制器窗口：起点固定，长度不小于 0x6000（HRX0 的 _CRS 第 1 块内存）。
#define HRX_CTRL_WINDOW_BASE 0xFDEE0000ull
#define HRX_CTRL_WINDOW_MIN  0x6000u

// 解析状态：0～15 可继续启动（0 为完全合格），16 起为失败（Start 返回
// STATUS_DEVICE_CONFIGURATION_ERROR，设备启动失败）。
#define HRX_RES_FAIL_BASE 16
#define HRX_RES_OK 0u
// 没有第二个中断：5V 改为轮询，设备仍然启动。
#define HRX_RES_NO_SECOND_INTERRUPT 1u
// 第二个中断不带 SECONDARY 标志：5V 改为轮询，设备仍然启动。
#define HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY 2u
// 内存描述符不是恰好一块（0 块或多块）：失败。
#define HRX_RES_MEMORY_NOT_ONE (HRX_RES_FAIL_BASE + 0u)
// 内存起点不是 0xFDEE0000：失败。
#define HRX_RES_MEMORY_BAD_BASE (HRX_RES_FAIL_BASE + 1u)
// 内存长度不足 0x6000：失败。
#define HRX_RES_MEMORY_BAD_LENGTH (HRX_RES_FAIL_BASE + 2u)
// 没有中断：失败。
#define HRX_RES_NO_INTERRUPT (HRX_RES_FAIL_BASE + 3u)

// 状态是否失败。失败时 Start 不映射寄存器、设备启动失败；
// 0～15 的其余状态只影响 5V 的获取方式，设备仍启动。
static __inline int HrxResourceFailed(uint32_t Status)
{
    return Status >= HRX_RES_FAIL_BASE;
}

// 解析输入：转换后资源表的一个描述符（类型、起点、长度、中断的向量与标志）。
typedef struct {
    uint32_t Type;    // HRX_RES_TYPE_*（与 wdm.h 的 CmResourceType* 一致）；其余类型按未知忽略
    uint64_t Start;   // 内存的物理起点；非内存描述符为 0
    uint32_t Length;  // 内存的长度（字节）；非内存描述符为 0
    uint32_t Vector;  // 中断向量（本函数不检查向量，仅随描述符输入）
    uint32_t Flags;   // 中断标志；HRX_RES_FLAG_SECONDARY 位表示 5V 的 GPIO 中断
} HRX_RESOURCE_DESC;

// 解析输出（设计"资源与映射"：窗口、两个中断的下标与第一个不合格的描述符）。
typedef struct {
    uint32_t Status;       // HRX_RES_* 状态码之一
    int32_t BadIndex;      // 第一个不合格描述符的下标；失败不对应单个描述符时为 -1
    uint64_t WindowBase;   // 接收控制器窗口的物理基址；失败时为 0
    uint32_t WindowLength; // 窗口长度（字节，不小于 0x6000）；失败时为 0
    int32_t DmaIndex;      // 第一个中断（dma）的下标；没有中断时为 -1
    int32_t FiveVIndex;    // 5V 的 GPIO 中断（带 SECONDARY 标志）的下标；没有时为 -1
    int32_t IgnoredIndex;  // 第一个被忽略的未知描述符的下标；没有时为 -1
    uint32_t IgnoredCount; // 被忽略的未知描述符个数（忽略不阻止启动）
} HRX_RESOURCE_PARSE;

// 解析转换后资源表。规则（[HRX-CAP-AVS] 的"资源与映射"）：
// - 恰好一块内存，起点 0xFDEE0000，长度不小于 0x6000，作为接收控制器窗口；不满足时失败。
// - 至少一个中断；第一个中断是 dma。没有中断时失败。
// - 第二个中断（若有）中带 CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT 标志的是 5V 的 GPIO 中断；
//   没有第二个中断或它不带该标志时 5V 改为轮询，设备仍然启动。
// - 其他类型的描述符忽略并计数，由调用方写一行说明。
// 检查顺序与设计的规则表一致：内存块数、起点、长度，然后中断数。
static __inline HRX_RESOURCE_PARSE HrxParseResources(const HRX_RESOURCE_DESC *List, uint32_t Count)
{
    HRX_RESOURCE_PARSE r;
    uint32_t i;
    uint32_t memCount = 0;
    int32_t memIndex = -1;
    int32_t secondMemIndex = -1;
    uint32_t intCount = 0;
    int32_t secondIntIndex = -1;

    r.Status = HRX_RES_OK;
    r.BadIndex = -1;
    r.WindowBase = 0;
    r.WindowLength = 0;
    r.DmaIndex = -1;
    r.FiveVIndex = -1;
    r.IgnoredIndex = -1;
    r.IgnoredCount = 0;

    for (i = 0; i < Count; i++) {
        if (List[i].Type == HRX_RES_TYPE_MEMORY) {
            if (memIndex < 0) {
                memIndex = (int32_t)i;
            } else if (secondMemIndex < 0) {
                secondMemIndex = (int32_t)i;
            }
            memCount++;
        } else if (List[i].Type == HRX_RES_TYPE_INTERRUPT) {
            if (r.DmaIndex < 0) {
                r.DmaIndex = (int32_t)i;
            } else if (secondIntIndex < 0) {
                secondIntIndex = (int32_t)i;
            }
            intCount++;
        } else {
            if (r.IgnoredIndex < 0) {
                r.IgnoredIndex = (int32_t)i;
            }
            r.IgnoredCount++;
        }
    }

    if (memCount != 1) {
        r.Status = HRX_RES_MEMORY_NOT_ONE;
        r.BadIndex = secondMemIndex;  // 多块时指第二块内存；没有内存描述符时为 -1
        return r;
    }
    if (List[memIndex].Start != HRX_CTRL_WINDOW_BASE) {
        r.Status = HRX_RES_MEMORY_BAD_BASE;
        r.BadIndex = memIndex;
        return r;
    }
    if (List[memIndex].Length < HRX_CTRL_WINDOW_MIN) {
        r.Status = HRX_RES_MEMORY_BAD_LENGTH;
        r.BadIndex = memIndex;
        return r;
    }
    r.WindowBase = List[memIndex].Start;
    r.WindowLength = List[memIndex].Length;
    if (intCount == 0) {
        r.Status = HRX_RES_NO_INTERRUPT;
        r.BadIndex = -1;  // 没有中断描述符可指
        return r;
    }
    if (secondIntIndex < 0) {
        r.Status = HRX_RES_NO_SECOND_INTERRUPT;
        return r;
    }
    if ((List[secondIntIndex].Flags & HRX_RES_FLAG_SECONDARY) == 0) {
        r.Status = HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY;
        return r;  // 5V 改为轮询：FiveVIndex 保持 -1
    }
    r.FiveVIndex = secondIntIndex;
    return r;
}

// 自映射的块表（设计"资源与映射"的表）。接收控制器之外的七块基址固定；
// 接收控制器一行是占位，基址与长度由资源解析填入。BUS_IOC 一行覆盖
// BUS_IOC（0xFD5F8000）与 VCCIO3_5_IOC（0xFD5FA000）：两块相接，一次映射 0x3000。
// 各块用 MmMapIoSpaceEx 映射，保护属性 PAGE_READWRITE | PAGE_NOCACHE（设计原文）；
// 映射只建立地址，不访问。
typedef struct {
    const char *Name;  // 块名（日志与诊断用）
    uint64_t Base;     // 物理基址
    uint32_t Length;   // 长度（字节）
} HRX_BLOCK_DESC;

// 块在映射数组中的下标（HRX_BLOCK_*）在 hrx_regs.h：快照表与本表共用。
static const HRX_BLOCK_DESC HrxBlockDesc[HRX_BLOCK_COUNT] = {
    { "controller", 0, 0 },                // 占位：基址与长度取自资源解析（0xFDEE0000，不小于 0x6000）
    { "pmu1", 0xFD8D8000ull, 0x1000 },
    { "cru", 0xFD7C0000ull, 0x1000 },
    { "pmu1cru", 0xFD7F0000ull, 0x1000 },
    { "sys_grf", 0xFD58C000ull, 0x1000 },
    { "vo1_grf", 0xFD5A8000ull, 0x1000 },
    { "bus_ioc", 0xFD5F8000ull, 0x3000 },  // 覆盖 BUS_IOC 与 VCCIO3_5_IOC
    { "gpio2", 0xFEC30000ull, 0x1000 },
};

#include "hrx_calc_pwr.h"
#include "hrx_calc_phy.h"
#include "hrx_calc_sig.h"
#include "hrx_calc_sigfsm.h"

// =====================================================================================================================
// 注册表开关（HRX-CAP-AVS-DRV：[HRX-CAP] 的"开关"）
// =====================================================================================================================

// 开关的取值：只接受 0 与 1。读到的值不在 0、1 时按 0（缺省值同样是 0），
// 调用方另写一行原因（开关名与读到的值）。EdidProfile 用它；HdmiRxEnable 的缺省是 1，用下一个函数。
static __inline uint32_t HrxSwitchValue(uint32_t Raw)
{
    return (Raw <= 1u) ? Raw : 0u;
}

// HdmiRxEnable 的缺省值：开启。HDMI 输入像其它硬件一样装上驱动即用，开关只用来关掉它。
#define HRX_SWITCH_ENABLE_DEFAULT 1u

// HdmiRxEnable 的取值（[HRX-CAP] 的"开关"）。Present 为 0 表示没有读出（参数键打不开、
// 值没设或类型不是 REG_DWORD），取缺省 1；读出 0 为关闭、1 为开启；其余取值按缺省 1 并置 *Invalid，
// 调用方写一行原因（开关名、读到的值与改用的值）。无效值不当作关闭：一次误写不该使设备静默失效。
static __inline uint32_t HrxSwitchEnableValue(uint32_t Present, uint32_t Raw, uint32_t *Invalid)
{
    *Invalid = 0u;
    if (Present == 0u) {
        return HRX_SWITCH_ENABLE_DEFAULT;
    }
    if (Raw <= 1u) {
        return Raw;
    }
    *Invalid = 1u;
    return HRX_SWITCH_ENABLE_DEFAULT;
}

// =====================================================================================================================
// 就绪结论（HRX-CAP-CTRL-SIG：[HRX-CAP-CTRL] 的"就绪结论"）
// =====================================================================================================================

// 整条链路走到哪一步：一个代码概括，日志与诊断属性 READY 据它写一行结论。次序即判定次序：
// 前面的条件不满足时后面的不看。
#define HRX_READY_OK              0u  // 已锁定且受支持
#define HRX_READY_SWITCH_OFF      1u  // 开关 HdmiRxEnable 为 0
#define HRX_READY_NO_THREAD       2u  // 开关为 1，信号线程没有运行（设备未启动完、收尾中或线程建不起来）
#define HRX_READY_BRINGUP         3u  // 正在上电与写 EDID
#define HRX_READY_BRINGUP_FAILED  4u  // 上电或写 EDID 失败，控制器已回到 OFF
#define HRX_READY_NO_SOURCE       5u  // 没有 5V：HDMI IN 没接信号源，或信号源没开
#define HRX_READY_WAIT_LOCK       6u  // 有 5V，等信号源读 EDID、送出信号并锁定
#define HRX_READY_LOCK_FAILED     7u  // 有 5V，等锁定连续失败过（失败次数不为 0）
#define HRX_READY_UNSUPPORTED     8u  // 已锁定，信号超出能力（HrxSignalUnsupported 的各项：时序、布局、HDR、色度）

// 上电与写 EDID 的进度（HRX_READY_IN.BringUp）。
#define HRX_BRINGUP_PENDING 0u  // 还没做完
#define HRX_BRINGUP_DONE    1u  // 已上电并写好 EDID
#define HRX_BRINGUP_FAILED  2u  // 失败

// 画面一项：有没有应用在采集、帧有没有在到。
#define HRX_READY_VIDEO_NO_APP   0u  // 帧 DMA 关着：没有应用在采集
#define HRX_READY_VIDEO_FLOWING  1u  // 帧 DMA 开着，最近一个统计窗口里有完成帧
#define HRX_READY_VIDEO_STALLED  2u  // 帧 DMA 开着，最近一个统计窗口里没有完成帧

// 音频一项。
#define HRX_READY_AUDIO_VALID    0u  // 接收控制器在输出音频（采样率见 AudioRate）
#define HRX_READY_AUDIO_DVI      1u  // DVI 模式：信号里没有音频
#define HRX_READY_AUDIO_NONE     2u  // HDMI 模式但没有可用的音频（信号源不送，或 ACR 求不出标准采样率）
#define HRX_READY_AUDIO_NA       3u  // 没有锁定，不判音频
#define HRX_READY_AUDIO_NOT_PCM  4u  // 接收控制器在输出音频，但 Audio 信息帧写的不是 PCM（压缩音频，EDID 没有声明）

typedef struct {
    uint32_t Enabled;      // 开关 HdmiRxEnable
    uint32_t ThreadAlive;  // 1 = 信号线程在运行
    uint32_t BringUp;      // HRX_BRINGUP_*
    uint32_t SigState;     // HRX_SIG_STATE_*
    uint32_t FiveV;        // 去抖后的 5V
    uint32_t FailCount;    // 连续失败次数
    uint32_t Unsupported;  // 锁定时 HrxSignalUnsupported 的结果
    uint32_t DviMode;      // 锁定时的 DVI 模式
    uint32_t AudioValid;   // 接收控制器在输出音频
    uint32_t AudioNotPcm;  // Audio 信息帧的编码类型不是 PCM（HrxSignalCrossCheck 的 AudioNotPcm）
    uint32_t DmaOpen;      // 帧 DMA 开着
    uint32_t FramesInWindow; // 最近一个统计窗口里的完成帧数
} HRX_READY_IN;

typedef struct {
    uint32_t Code;   // HRX_READY_*
    uint32_t Video;  // HRX_READY_VIDEO_*（Code 不是 OK 时为 NO_APP）
    uint32_t Audio;  // HRX_READY_AUDIO_*（Code 不是 OK 时为 NA）
} HRX_READY_OUT;

static __inline void HrxReadyVerdict(const HRX_READY_IN *In, HRX_READY_OUT *Out)
{
    Out->Video = HRX_READY_VIDEO_NO_APP;
    Out->Audio = HRX_READY_AUDIO_NA;
    if (In->Enabled == 0u) {
        Out->Code = HRX_READY_SWITCH_OFF;
        return;
    }
    if (In->BringUp == HRX_BRINGUP_FAILED) {
        Out->Code = HRX_READY_BRINGUP_FAILED;
        return;
    }
    if (In->ThreadAlive == 0u) {
        Out->Code = HRX_READY_NO_THREAD;
        return;
    }
    if (In->BringUp != HRX_BRINGUP_DONE) {
        Out->Code = HRX_READY_BRINGUP;
        return;
    }
    if (In->SigState == HRX_SIG_STATE_LOCKED) {
        if (In->Unsupported != 0u) {
            Out->Code = HRX_READY_UNSUPPORTED;
            return;
        }
        Out->Code = HRX_READY_OK;
        if (In->DmaOpen != 0u) {
            Out->Video = (In->FramesInWindow != 0u) ? HRX_READY_VIDEO_FLOWING : HRX_READY_VIDEO_STALLED;
        }
        if (In->DviMode != 0u) {
            Out->Audio = HRX_READY_AUDIO_DVI;
        } else if (In->AudioValid == 0u) {
            Out->Audio = HRX_READY_AUDIO_NONE;
        } else {
            Out->Audio = (In->AudioNotPcm != 0u) ? HRX_READY_AUDIO_NOT_PCM : HRX_READY_AUDIO_VALID;
        }
        return;
    }
    if (In->FiveV == 0u) {
        Out->Code = HRX_READY_NO_SOURCE;
        return;
    }
    Out->Code = (In->FailCount != 0u) ? HRX_READY_LOCK_FAILED : HRX_READY_WAIT_LOCK;
}

// 帧 DMA 自检等第一个完成帧的时限（毫秒）。缓冲状态机把开始后的前 HRX_RING_FILTER_COUNT（6）次 DMA 空闲
// 与行标志都丢掉（主线同样跳过开头的全零帧，见 hrx_calc_frame.h 的 HRX_RING_FILTER_COUNT）。逐行时第一个完成帧是第 7 或
// 第 8 次 DMA 空闲：DMA 开在行标志之后时第 7 次 DMA 空闲还没有"下一块"，最坏 7.5 个帧间隔；隔行时两个事件
// 按场计数、只在偶数次处理，不到 5 个帧间隔。开发板实测另有约 2 帧的生效延迟：1080p60 连续 7 次锁定后的
// 自检，第一帧在开始后 139～158 ms 到（最长 9.5 个帧间隔，正是 7.5 帧加 2 帧）。取 12 个帧间隔（帧率取锁定
// 时序的分子分母，比实测最长多 2.5 帧）再加 20 ms 余量，夹在 50～600 ms 之间：1080p60 为 12 × 16.67 + 20 =
// 220 ms，23.976 Hz 为 521 ms，都在 3 秒的就绪预算之内。开发板实测：改动前取 3 个帧间隔（1080p60 为 70 ms），
// 每次锁定后的自检都超时、0 帧完成，应用开流正常出帧。帧率未知（分子为 0）时取上限。主机单测按状态机逐帧
// 喂事件核对最坏情形，并核对时限盖住实测最长。
#define HRX_DMA_PROBE_WAIT_FRAMES 12u
#define HRX_DMA_PROBE_WAIT_MIN_MS 50u
#define HRX_DMA_PROBE_WAIT_MAX_MS 600u
#define HRX_DMA_PROBE_MARGIN_MS   20u
// 引脚 ACQUIRE 等自检让出 DMA 的上限（毫秒）：自检最长 600 ms，加开 DMA 与停 DMA（开发板实测从开始到
// 停完比等帧多约 75 ms）的余量。
#define HRX_DMA_PROBE_YIELD_MS    800u

// 两个中断时间（100 ns）之差折成毫秒，Then 晚于 Now 时为 0，超过 32 位时取 0xFFFFFFFE（0xFFFFFFFF 留给
// "没有读数"）。引脚结算最近一秒的时刻用精确中断时间（KeQueryInterruptTimePrecise），读数方若取按时钟滴答
// 更新的 KeQueryInterruptTime，可能比结算时刻还早不到一个滴答。开发板实测：READY 的 RateAgeMs 用后者相减，
// Edge 采集期间出过一次 3133608138 ms（差约 -1 ms 按无符号折算），检查脚本按过期读数记 0 帧，平均帧率掉到
// 53.31。两边都改用精确中断时间，并经本函数求差。
static __inline uint32_t HrxIntTimeAgeMs(uint64_t Now, uint64_t Then)
{
    uint64_t ms;

    if (Now <= Then) {
        return 0u;
    }
    ms = (Now - Then) / 10000ull;
    return (ms >= 0xFFFFFFFEull) ? 0xFFFFFFFEu : (uint32_t)ms;
}

// 从起点毫秒数 StartMs 到结束时刻 End100ns 的毫秒差：StartMs 是 KeQueryInterruptTimePrecise 的返回值除以
// 10000 的毫秒，End100ns 是同一精确中断时间的 100 ns 读数（出参 QpcTimeStamp 是 24 MHz 计数，不能拿来
// 算毫秒）。结束早于或同于起点所在毫秒时返回 0，不按无符号减法折成 42 亿级——开发板 replug 实测
// revoke_ms=4267109718 就是两把时钟相减下溢。replug 各阶段毫秒差都经本函数求。
static __inline uint32_t HrxElapsedMsFrom100ns(uint64_t End100ns, uint32_t StartMs)
{
    uint64_t endMs = End100ns / 10000ull;

    if (endMs <= (uint64_t)StartMs) {
        return 0u;
    }
    return (uint32_t)(endMs - (uint64_t)StartMs);
}

static __inline uint32_t HrxDmaProbeWaitMs(uint64_t FrameNum, uint64_t FrameDen)
{
    uint64_t ms;

    if (FrameNum == 0ull) {
        return HRX_DMA_PROBE_WAIT_MAX_MS;
    }
    // N 个帧间隔 = N × 1000 × 分母 ÷ 分子 毫秒，向上取整。
    ms = ((uint64_t)HRX_DMA_PROBE_WAIT_FRAMES * 1000ull * FrameDen + FrameNum - 1ull) / FrameNum +
         HRX_DMA_PROBE_MARGIN_MS;
    if (ms < HRX_DMA_PROBE_WAIT_MIN_MS) {
        ms = HRX_DMA_PROBE_WAIT_MIN_MS;
    }
    if (ms > HRX_DMA_PROBE_WAIT_MAX_MS) {
        ms = HRX_DMA_PROBE_WAIT_MAX_MS;
    }
    return (uint32_t)ms;
}

// 结论里"卡在哪一步、该怎么做"的英文短句（日志经 ssh 取回，保持英文）。代码越界时返回 NULL，
// 调用方写出代码本身。
static __inline const char *HrxReadyCodeText(uint32_t Code)
{
    switch (Code) {
    case HRX_READY_OK:             return "ready";
    case HRX_READY_SWITCH_OFF:     return "not ready: HdmiRxEnable is 0 (switched off); delete the value or set it to 1, then restart the device";
    case HRX_READY_NO_THREAD:      return "not ready: the signal thread is not running (device not started, stopping, or the thread could not be created)";
    case HRX_READY_BRINGUP:        return "not ready: powering on the receiver and writing the EDID";
    case HRX_READY_BRINGUP_FAILED: return "not ready: power on or the EDID write failed (see the lines above); restart the device to retry";
    case HRX_READY_NO_SOURCE:      return "not ready: no source on HDMI IN (no 5V); connect a powered source";
    case HRX_READY_WAIT_LOCK:      return "not ready: 5V present, HPD asserted, waiting for the source to send a signal and for lock";
    case HRX_READY_LOCK_FAILED:    return "not ready: 5V present but lock failed; check the cable and the source output";
    case HRX_READY_UNSUPPORTED:    return "not ready: locked, but the signal is beyond the capture limits";
    default:                       return 0;
    }
}

#include "hrx_calc_frame.h"
#include "hrx_calc_pin.h"
#include "hrx_calc_aud.h"
