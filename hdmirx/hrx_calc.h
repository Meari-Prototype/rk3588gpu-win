// hrx_calc.h：采集驱动的纯函数——资源解析与自映射块表、快照解码与两项判定、
// 上电与下电的步骤表与执行器、写 EDID 的寄存器序列、EDID 读出与期望字节的比较、
// DDC 两根线与 HPD 脚电平采样的计数、信号描述与帧布局与缓冲状态机、模式表与交集、
// 音频的采样率与 AUPLL 频率与音频时钟计划与微调判定。
// 文档：HRX-CAP-AVS-DRV（资源解析）、HRX-CAP-CTRL-REG（快照与判定）、
// HRX-CAP-CTRL-PWR（步骤表与执行器）、HRX-CAP-CTRL-EDID（写 EDID 的寄存器序列）、
// HRX-CAP-FDMA（帧布局、缓冲状态机）、HRX-CAP-AVS-FLT（模式表与交集）、
// HRX-CAP-AUD-SRC（音频的四个纯函数，文件末尾）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯函数头：不包含内核头，主机单测 test/hosttest_hrx.c 直接包含本文件；
// 内核侧经 hrx.h 在 ntddk.h 之后包含。定宽整数照 driver/rk3588gpu_wddm.h 的做法：
// 用户态用 <stdint.h>；内核态 km/crt 没有 stdint.h，包含它会把 vcruntime.h 拖进来，
// 与 km/crt 的宏重定义（C4005，/WX 报错），所以用编译器内建类型 typedef——
// 这组 typedef 与快照寄存器的定义都在 hrx_regs.h，本文件开头包含它。
// hrx_driver.c 用 C_ASSERT 核对本文件自定的资源常量与 wdm.h 的一致。
// 规则来源：[HRX-CAP-AVS] 的"资源与映射"、[HRX-CAP-CTRL] 的
// "HRX-CAP-CTRL-REG 寄存器与快照"两节。

#pragma once

#include "hrx_regs.h"
#include "../driver/ratapprox.h"   // 小数分频的最佳分数逼近（与显示输出的锁相环共用）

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

// =====================================================================================================================
// 快照（HRX-CAP-CTRL-REG）：29 个寄存器的块、偏移与名，顺序与 [HRX-CAP-CTRL] 的"快照"表一致。
// =====================================================================================================================

// VCCIO3_5_IOC 与 BUS_IOC 共用一块映射：偏移从映射块基址算起（VCCIO3_5_IOC 在 +0x2000）。
#define HRX_SNAP_OFF_VCCIO35_124 0x2124u
#define HRX_SNAP_OFF_VCCIO35_13C 0x213Cu

static const HRX_SNAP_REG HrxSnapRegs[HRX_SNAP_COUNT] = {
    { HRX_BLOCK_PMU1,    0x150u,  "PMU1 0x150" },
    { HRX_BLOCK_PMU1,    0x290u,  "PMU1 0x290" },
    { HRX_BLOCK_CRU,     0x500u,  "CLKSEL_CON(128)" },
    { HRX_BLOCK_CRU,     0x504u,  "CLKSEL_CON(129)" },
    { HRX_BLOCK_CRU,     0x528u,  "CLKSEL_CON(138)" },
    { HRX_BLOCK_CRU,     0x52Cu,  "CLKSEL_CON(139)" },
    { HRX_BLOCK_CRU,     0x530u,  "CLKSEL_CON(140)" },
    { HRX_BLOCK_CRU,     0x574u,  "CLKSEL_CON(157)" },
    { HRX_BLOCK_CRU,     0x844u,  "CLKGATE_CON(17)" },
    { HRX_BLOCK_CRU,     0x8ECu,  "CLKGATE_CON(59)" },
    { HRX_BLOCK_CRU,     0x8F0u,  "CLKGATE_CON(60)" },
    { HRX_BLOCK_CRU,     0x8F4u,  "CLKGATE_CON(61)" },
    { HRX_BLOCK_CRU,     0x904u,  "CLKGATE_CON(65)" },
    { HRX_BLOCK_CRU,     0xAECu,  "SOFTRST_CON(59)" },
    { HRX_BLOCK_CRU,     0xAF0u,  "SOFTRST_CON(60)" },
    { HRX_BLOCK_CRU,     0xAF4u,  "SOFTRST_CON(61)" },
    { HRX_BLOCK_CRU,     0xB04u,  "SOFTRST_CON(65)" },
    { HRX_BLOCK_PMU1CRU, 0x33Cu,  "PMU_CLKSEL_CON(15)" },
    { HRX_BLOCK_PMU1CRU, 0x810u,  "PMU_CLKGATE_CON(4)" },
    { HRX_BLOCK_SYS_GRF, 0x304u,  "SYS_GRF 0x304" },
    { HRX_BLOCK_SYS_GRF, 0x384u,  "SYS_GRF 0x384" },
    { HRX_BLOCK_VO1_GRF, 0x004u,  "VO1_GRF 0x004" },
    { HRX_BLOCK_VO1_GRF, 0x008u,  "VO1_GRF 0x008" },
    { HRX_BLOCK_BUS_IOC, 0x04Cu,  "BUS_IOC 0x04C" },
    { HRX_BLOCK_BUS_IOC, 0x078u,  "BUS_IOC 0x078" },
    { HRX_BLOCK_BUS_IOC, 0x07Cu,  "BUS_IOC 0x07C" },
    { HRX_BLOCK_BUS_IOC, HRX_SNAP_OFF_VCCIO35_124, "VCCIO3_5_IOC 0x124" },
    { HRX_BLOCK_BUS_IOC, HRX_SNAP_OFF_VCCIO35_13C, "VCCIO3_5_IOC 0x13C" },
    { HRX_BLOCK_GPIO2,   0x070u,  "GPIO2 0x070" },
};

// 接收控制器的状态（[HRX-CAP-CTRL] "概述"的状态表）：五个状态都会出现——OFF（启动设备后
// 未上电）、IDLE（上电与写 EDID 完成）、WAIT（等信号）、LOCKED（已锁定）与 FAILED（上电或回退失败）。
#define HRX_CTRL_STATE_OFF    0u
#define HRX_CTRL_STATE_IDLE   1u
#define HRX_CTRL_STATE_WAIT   2u
#define HRX_CTRL_STATE_LOCKED 3u
#define HRX_CTRL_STATE_FAILED 4u

// "能否上电"的项号（[HRX-CAP-CTRL] "能否上电"的 4 项）；0 = 全部满足。
#define HRX_PWR_ITEM_VALID   1u
#define HRX_PWR_ITEM_PD_VO1  2u
#define HRX_PWR_ITEM_PARENTS 3u
#define HRX_PWR_ITEM_STATE   4u
// "能否访问"的项号（[HRX-CAP-CTRL] "能否访问"的 3 项）。
#define HRX_ACC_ITEM_POWER   1u   // = "能否上电"的第 2、3 项仍满足
#define HRX_ACC_ITEM_GATES   2u
#define HRX_ACC_ITEM_RESETS  3u

// 两项判定的结果：第一个不满足的项、相关寄存器与读数（位号一并列出，日志用）。
typedef struct {
    uint32_t Item;   // 0 = 通过；否则 HRX_PWR_ITEM_* 或 HRX_ACC_ITEM_* 之一
    uint32_t Reg;    // 相关寄存器的下标；无寄存器时 HRX_SNAP_REG_NONE
    uint32_t Bit;    // 相关位；无位时 HRX_SNAP_BIT_NONE
    uint32_t Value;  // 相关寄存器的读数；无寄存器时 0
} HRX_GATE_CHECK;

// =====================================================================================================================
// 判定用的小函数
// =====================================================================================================================

// 快照第 Index 项是否已读。
static __inline int HrxSnapRead(const HRX_SNAPSHOT *Snap, uint32_t Index)
{
    return (int)((Snap->ReadMask >> Index) & 1u);
}

// 快照第 Index 项的读数（未读的项为 0——调用方先核对 HrxSnapRead）。
static __inline uint32_t HrxSnapVal(const HRX_SNAPSHOT *Snap, uint32_t Index)
{
    return HrxSnapRead(Snap, Index) ? Snap->Value[Index] : 0u;
}

// 通过与不满足的结果。
static __inline HRX_GATE_CHECK HrxGateCheckOk(void)
{
    HRX_GATE_CHECK c;
    c.Item = 0u;
    c.Reg = HRX_SNAP_REG_NONE;
    c.Bit = HRX_SNAP_BIT_NONE;
    c.Value = 0u;
    return c;
}

static __inline HRX_GATE_CHECK HrxGateCheckFail(uint32_t Item, uint32_t Reg, uint32_t Bit, uint32_t Value)
{
    HRX_GATE_CHECK c;
    c.Item = Item;
    c.Reg = Reg;
    c.Bit = Bit;
    c.Value = Value;
    return c;
}

// 半分频的频率（clk_hdmitrx_refsrc）：除数 = 码×2+3，频率 = 母钟×2 ÷ 除数，向上取整
// （Linux 的 clk_half_divider.c：clk_half_divider_recalc_rate）。开发板读数 0x8B：
// CPLL 1500 MHz、码 2 → 3000 ÷ 7 = 428571429 Hz，与 [HRX-CAP-CTRL] 的 428.571429 MHz 一致。
static __inline uint32_t HrxHalfDivHz(uint64_t ParentHz, uint32_t Code)
{
    uint64_t d = (uint64_t)Code * 2u + 3u;
    return (uint32_t)((ParentHz * 2u + (d - 1u)) / d);
}

// =====================================================================================================================
// "能否上电"（[HRX-CAP-CTRL] 的 4 项）与"能否访问"（3 项）：任一项不满足时不写寄存器，
// 结果给出第一个不满足的项、寄存器与读数。
// =====================================================================================================================

// "能否上电"第 2 项：PD_VO1 已上电（0x150 bit3 = 0 且 0x290 bit18 = 1）。
// 两个读数缺一时同样判不满足，Reg 给出第一个未读的寄存器。
static __inline HRX_GATE_CHECK HrxCheckPdVo1(const HRX_SNAPSHOT *Snap)
{
    uint32_t v;

    if (!HrxSnapRead(Snap, HRX_SNAP_PMU1_150)) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PD_VO1, HRX_SNAP_PMU1_150, HRX_SNAP_BIT_NONE, 0u);
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_PMU1_290)) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PD_VO1, HRX_SNAP_PMU1_290, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_PMU1_150];
    if ((v >> HRX_PMU1_PD_VO1_REQ_BIT) & 1u) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PD_VO1, HRX_SNAP_PMU1_150, HRX_PMU1_PD_VO1_REQ_BIT, v);
    }
    v = Snap->Value[HRX_SNAP_PMU1_290];
    if (((v >> HRX_PMU1_PD_VO1_DONE_BIT) & 1u) == 0u) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PD_VO1, HRX_SNAP_PMU1_290, HRX_PMU1_PD_VO1_DONE_BIT, v);
    }
    return HrxGateCheckOk();
}

// "能否上电"第 3 项：显示输出共用的父时钟已打开（CLKGATE_CON(59) 的 bit0、2、4、5、9 与
// CLKGATE_CON(65) bit9 为 0；门控位 1 = 门关）。PCLK_VO1GRF（bit12）不在本项。
static __inline HRX_GATE_CHECK HrxCheckParents(const HRX_SNAPSHOT *Snap)
{
    // CLKGATE_CON(59) 的检查顺序照 [HRX-CAP-CTRL] 列出的位序：0、2、4、5、9。
    static const uint32_t bits59[5] = {
        HRX_GATE_ACLK_HDCP1_ROOT_BIT, HRX_GATE_HCLK_VO1_ROOT_BIT, HRX_GATE_PCLK_VO1_ROOT_BIT,
        HRX_GATE_PCLK_VO1_S_ROOT_BIT, HRX_GATE_HCLK_VO1_BIT,
    };
    uint32_t v;
    uint32_t i;

    if (!HrxSnapRead(Snap, HRX_SNAP_CLKGATE_59)) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PARENTS, HRX_SNAP_CLKGATE_59, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_CLKGATE_59];
    for (i = 0; i < 5u; i++) {
        if ((v >> bits59[i]) & 1u) {
            return HrxGateCheckFail(HRX_PWR_ITEM_PARENTS, HRX_SNAP_CLKGATE_59, bits59[i], v);
        }
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_CLKGATE_65)) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PARENTS, HRX_SNAP_CLKGATE_65, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_CLKGATE_65];
    if ((v >> HRX_GATE_CLK_HDMITRX_REFSRC_BIT) & 1u) {
        return HrxGateCheckFail(HRX_PWR_ITEM_PARENTS, HRX_SNAP_CLKGATE_65, HRX_GATE_CLK_HDMITRX_REFSRC_BIT, v);
    }
    return HrxGateCheckOk();
}

// "能否上电"：快照有效；PD_VO1 已上电；共用父时钟已打开；状态不是 FAILED。
static __inline HRX_GATE_CHECK HrxCheckPowerReady(const HRX_SNAPSHOT *Snap, uint32_t CtrlState)
{
    HRX_GATE_CHECK c;

    if (Snap->Valid == 0u) {
        // 第 1 项：快照有效（未读出，或快照涉及的块有未映射的）。无寄存器可指。
        return HrxGateCheckFail(HRX_PWR_ITEM_VALID, HRX_SNAP_REG_NONE, HRX_SNAP_BIT_NONE, 0u);
    }
    c = HrxCheckPdVo1(Snap);
    if (c.Item != 0u) {
        return c;
    }
    c = HrxCheckParents(Snap);
    if (c.Item != 0u) {
        return c;
    }
    if (CtrlState == HRX_CTRL_STATE_FAILED) {
        // 第 4 项：回退失败后寄存器状态未知，上电请求不执行。状态值放在 Value。
        return HrxGateCheckFail(HRX_PWR_ITEM_STATE, HRX_SNAP_REG_NONE, HRX_SNAP_BIT_NONE, CtrlState);
    }
    return HrxGateCheckOk();
}

// "能否访问"（上电序列完成后、读写接收控制器之前重读快照后调用）：
// 第 1 项 = "能否上电"的第 2、3 项仍满足；第 2 项 = 接收控制器的门控已打开；
// 第 3 项 = 复位已撤销。
static __inline HRX_GATE_CHECK HrxCheckAccessReady(const HRX_SNAPSHOT *Snap)
{
    // 第 2 项的接收控制器门控位（CLKGATE_CON(61) bit9～11、CLKGATE_CON(65) bit8、
    // PMU_CLKGATE_CON(4) bit11）与第 3 项的复位位（SOFTRST_CON(61) bit9～11、
    // SOFTRST_CON(59) bit7、SOFTRST_CON(65) bit8），检查顺序照 [HRX-CAP-CTRL] 列出的顺序。
    static const uint32_t gateBits61[3] = {
        HRX_GATE_ACLK_HDMIRX_BIT, HRX_GATE_PCLK_HDMIRX_BIT, HRX_GATE_CLK_HDMIRX_REF_BIT,
    };
    static const uint32_t rstBits61[3] = {
        HRX_RST_AXI_BIT, HRX_RST_APB_BIT, HRX_RST_REF_BIT,
    };
    HRX_GATE_CHECK c;
    uint32_t v;
    uint32_t i;

    c = HrxCheckPdVo1(Snap);
    if (c.Item != 0u) {
        c.Item = HRX_ACC_ITEM_POWER;
        return c;
    }
    c = HrxCheckParents(Snap);
    if (c.Item != 0u) {
        c.Item = HRX_ACC_ITEM_POWER;
        return c;
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_CLKGATE_61)) {
        return HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_CLKGATE_61, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_CLKGATE_61];
    for (i = 0; i < 3u; i++) {
        if ((v >> gateBits61[i]) & 1u) {
            return HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_CLKGATE_61, gateBits61[i], v);
        }
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_CLKGATE_65)) {
        return HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_CLKGATE_65, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_CLKGATE_65];
    if ((v >> HRX_GATE_PCLK_S_HDMIRX_BIT) & 1u) {
        return HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_CLKGATE_65, HRX_GATE_PCLK_S_HDMIRX_BIT, v);
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_PMU_CLKGATE_4)) {
        return HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_PMU_CLKGATE_4, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_PMU_CLKGATE_4];
    if ((v >> HRX_GATE_CLK_CR_PARA_BIT) & 1u) {
        return HrxGateCheckFail(HRX_ACC_ITEM_GATES, HRX_SNAP_PMU_CLKGATE_4, HRX_GATE_CLK_CR_PARA_BIT, v);
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_SOFTRST_61)) {
        return HrxGateCheckFail(HRX_ACC_ITEM_RESETS, HRX_SNAP_SOFTRST_61, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_SOFTRST_61];
    for (i = 0; i < 3u; i++) {
        if ((v >> rstBits61[i]) & 1u) {
            return HrxGateCheckFail(HRX_ACC_ITEM_RESETS, HRX_SNAP_SOFTRST_61, rstBits61[i], v);
        }
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_SOFTRST_59)) {
        return HrxGateCheckFail(HRX_ACC_ITEM_RESETS, HRX_SNAP_SOFTRST_59, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_SOFTRST_59];
    if ((v >> HRX_RST_BIU_BIT) & 1u) {
        return HrxGateCheckFail(HRX_ACC_ITEM_RESETS, HRX_SNAP_SOFTRST_59, HRX_RST_BIU_BIT, v);
    }
    if (!HrxSnapRead(Snap, HRX_SNAP_SOFTRST_65)) {
        return HrxGateCheckFail(HRX_ACC_ITEM_RESETS, HRX_SNAP_SOFTRST_65, HRX_SNAP_BIT_NONE, 0u);
    }
    v = Snap->Value[HRX_SNAP_SOFTRST_65];
    if ((v >> HRX_RST_P_S_HDMIRX_BIT) & 1u) {
        return HrxGateCheckFail(HRX_ACC_ITEM_RESETS, HRX_SNAP_SOFTRST_65, HRX_RST_P_S_HDMIRX_BIT, v);
    }
    return HrxGateCheckOk();
}

// 下电与回退是否把第 20 步的 PHY_CONFIG 放进恢复表：接收控制器窗口已映射，且"能否访问"
// 通过。窗口未映射时该步的 UPDATE 读到 0、写 0、回读核对失败（期望 0x3），恢复会误报失败，
// 因此映射缺失时与不可访问一样跳过这一步。
static __inline int HrxPhyRestoreAllowed(int WindowMapped, const HRX_GATE_CHECK *Acc)
{
    return (WindowMapped && Acc->Item == 0u) ? 1 : 0;
}

// =====================================================================================================================
// 快照解码（[HRX-CAP-CTRL] "快照"：解码由纯函数完成，频率只用于日志与参考时钟的写入，
// 不作为判定条件）。未读的寄存器对应的字段为 0——使用方先核对 HRX_SNAPSHOT 的 ReadMask
// 或下面的 FiveVValid。
// =====================================================================================================================

typedef struct {
    // PD_VO1 电源域（0x150 bit3、0x290 bit18）。
    uint32_t PdVo1Request;   // 0 = 请求上电，1 = 请求下电
    uint32_t PdVo1Powered;   // 1 = 已上电
    // aclk_hdmirx_root（0x500 bit12 与 [11:7]）。
    uint32_t AclkRootSrc;    // 0 = GPLL，1 = CPLL
    uint32_t AclkRootDiv;    // 分频（码 + 1）
    uint32_t AclkRootHz;
    // aclk_hdcp1_root（0x500 [6:5] 与 [4:0]；源 2 = clk_hdmitrx_refsrc，其余源名未查到）。
    uint32_t Hdcp1RootSrc;
    uint32_t Hdcp1RootDiv;
    uint32_t Hdcp1RootHz;    // 源不是 clk_hdmitrx_refsrc 或 refsrc 不可计算时为 0
    // clk_hdmitrx_refsrc（0x574 bit7 与 [6:2]，半分频）。
    uint32_t RefsrcSrc;      // 0 = GPLL，1 = CPLL
    uint32_t RefsrcDivCode;  // 半分频的码（除数 = 码×2+3）
    uint32_t RefsrcHz;
    // CLK_HDMIRX_AUD 的源链（0x528、0x52C、0x530）。
    uint32_t AudSrc;         // 0 = GPLL，1 = AUPLL
    uint32_t AudDiv;         // 分频（码 + 1）
    uint32_t AudSrcHz;       // 直接源的频率
    uint32_t AudFracNum;     // 小数分频的分子
    uint32_t AudFracDen;     // 小数分频的分母
    uint32_t AudFracSel;     // 0x530 bit0：1 = 取小数分频
    uint32_t AudHz;          // 实际用的频率（按 AudFracSel 取直接源或小数分频）
    // CLK_CR_PARA（PMU_CLKSEL_CON(15)）。
    uint32_t CrParaSrc;      // 0 = 24 MHz 晶振；1～3 为 PPLL、SPLL（频率未查到，Hz 为 0）
    uint32_t CrParaDiv;
    uint32_t CrParaHz;
    // 门控位（1 = 关）。名字与 external README "时钟"的时钟名对应。
    uint32_t GatePclkGpio2;
    uint32_t GateAclkHdcp1Root;
    uint32_t GateAclkHdmirxRoot;
    uint32_t GateHclkVo1Root;
    uint32_t GatePclkVo1Root;
    uint32_t GatePclkVo1SRoot;
    uint32_t GateHclkVo1;
    uint32_t GatePclkVo1Grf;
    uint32_t GateHclkI2s7;
    uint32_t GateMclkI2s7Rx;
    uint32_t GateAclkHdmirx;
    uint32_t GatePclkHdmirx;
    uint32_t GateClkHdmirxRef;
    uint32_t GateAudSrc;
    uint32_t GateAudFrac;
    uint32_t GateClkHdmirxAud;
    uint32_t GatePclkSHdmirx;
    uint32_t GateClkHdmitrxRefsrc;
    uint32_t GateClkCrPara;
    // 复位位（1 = 复位有效）。
    uint32_t RstBiu;
    uint32_t RstAxi;
    uint32_t RstApb;
    uint32_t RstRef;
    uint32_t RstPSHdmirx;
    // 四个脚（GPIO3_D1～D4 = CEC、SCL、SDA、HPD）的复用值与上下拉（0 = 不上拉不下拉），
    // 与 5V 检测脚 GPIO2_B7 的复用值（0 = GPIO）和上下拉（0 = 不上拉不下拉）。
    uint32_t MuxD1;
    uint32_t MuxD2;
    uint32_t MuxD3;
    uint32_t MuxD4;
    uint32_t PullD1;
    uint32_t PullD2;
    uint32_t PullD3;
    uint32_t PullD4;
    uint32_t MuxGpio2B7;
    uint32_t PullGpio2B7;
    // 5V 电平（GPIO2 0x070 bit15；0 = 有 5V）。GPIO2 未读时 FiveVValid 为 0。
    uint32_t FiveVValid;
    uint32_t FiveVLevel;
} HRX_SNAP_DECODE;

// 位域取值。
static __inline uint32_t HrxField(uint32_t V, uint32_t Shift, uint32_t Mask)
{
    return (V >> Shift) & Mask;
}

static __inline void HrxDecodeSnapshot(const HRX_SNAPSHOT *Snap, HRX_SNAP_DECODE *Out)
{
    uint32_t v;

    {
        // 清零：未读的寄存器对应的字段保持 0（纯函数头不用内核的 RtlZeroMemory）。
        uint32_t *p = (uint32_t *)Out;
        uint32_t n = (uint32_t)(sizeof(HRX_SNAP_DECODE) / sizeof(uint32_t));
        uint32_t i;
        for (i = 0; i < n; i++) {
            p[i] = 0u;
        }
    }

    if (HrxSnapRead(Snap, HRX_SNAP_PMU1_150) && HrxSnapRead(Snap, HRX_SNAP_PMU1_290)) {
        Out->PdVo1Request = HrxField(Snap->Value[HRX_SNAP_PMU1_150], HRX_PMU1_PD_VO1_REQ_BIT, 1u);
        Out->PdVo1Powered = HrxField(Snap->Value[HRX_SNAP_PMU1_290], HRX_PMU1_PD_VO1_DONE_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKSEL_128)) {
        v = Snap->Value[HRX_SNAP_CLKSEL_128];
        Out->AclkRootSrc = HrxField(v, HRX_SEL_ACLK_ROOT_SRC_BIT, 1u);
        Out->AclkRootDiv = HrxField(v, HRX_SEL_ACLK_ROOT_DIV_SHIFT, HRX_SEL_ACLK_ROOT_DIV_MASK) + 1u;
        Out->AclkRootHz = (uint32_t)((Out->AclkRootSrc ? HRX_PLL_CPLL_HZ : HRX_PLL_GPLL_HZ) / Out->AclkRootDiv);
        Out->Hdcp1RootSrc = HrxField(v, HRX_SEL_HDCP1_ROOT_SRC_SHIFT, 3u);
        Out->Hdcp1RootDiv = HrxField(v, 0u, HRX_SEL_HDCP1_ROOT_DIV_MASK) + 1u;
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKSEL_157)) {
        v = Snap->Value[HRX_SNAP_CLKSEL_157];
        Out->RefsrcSrc = HrxField(v, HRX_SEL_REFSRC_SRC_BIT, 1u);
        Out->RefsrcDivCode = HrxField(v, HRX_SEL_REFSRC_DIV_SHIFT, HRX_SEL_REFSRC_DIV_MASK);
        Out->RefsrcHz = HrxHalfDivHz(Out->RefsrcSrc ? HRX_PLL_CPLL_HZ : HRX_PLL_GPLL_HZ, Out->RefsrcDivCode);
    }
    if (Out->Hdcp1RootSrc == HRX_SEL_HDCP1_ROOT_SRC_REFSRC && Out->RefsrcHz != 0u) {
        Out->Hdcp1RootHz = Out->RefsrcHz / Out->Hdcp1RootDiv;
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKSEL_138)) {
        v = Snap->Value[HRX_SNAP_CLKSEL_138];
        Out->AudSrc = HrxField(v, HRX_SEL_AUD_SRC_BIT, 1u);
        Out->AudDiv = HrxField(v, 0u, HRX_SEL_AUD_DIV_MASK) + 1u;
        Out->AudSrcHz = (uint32_t)((Out->AudSrc ? HRX_PLL_AUPLL_HZ : HRX_PLL_GPLL_HZ) / Out->AudDiv);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKSEL_139)) {
        v = Snap->Value[HRX_SNAP_CLKSEL_139];
        Out->AudFracNum = v >> HRX_FRAC_NUM_SHIFT;
        Out->AudFracDen = v & 0xFFFFu;
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKSEL_140)) {
        Out->AudFracSel = HrxField(Snap->Value[HRX_SNAP_CLKSEL_140], HRX_SEL_AUD_FRAC_BIT, 1u);
    }
    Out->AudHz = Out->AudSrcHz;
    if (Out->AudFracSel != 0u && Out->AudFracDen != 0u && Out->AudSrcHz != 0u) {
        // 小数分频：频率 = 源 × 分子 ÷ 分母（分母为 0 时不计算，保持 0）。
        Out->AudHz = (uint32_t)((uint64_t)Out->AudSrcHz * Out->AudFracNum / Out->AudFracDen);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_PMU_CLKSEL_15)) {
        v = Snap->Value[HRX_SNAP_PMU_CLKSEL_15];
        Out->CrParaSrc = HrxField(v, HRX_SEL_CR_PARA_SRC_SHIFT, 3u);
        Out->CrParaDiv = HrxField(v, 0u, HRX_SEL_CR_PARA_DIV_MASK) + 1u;
        Out->CrParaHz = (Out->CrParaSrc == 0u) ? (uint32_t)(HRX_XTAL_HZ / Out->CrParaDiv) : 0u;
    }

    if (HrxSnapRead(Snap, HRX_SNAP_CLKGATE_17)) {
        v = Snap->Value[HRX_SNAP_CLKGATE_17];
        Out->GatePclkGpio2 = HrxField(v, HRX_GATE_PCLK_GPIO2_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKGATE_59)) {
        v = Snap->Value[HRX_SNAP_CLKGATE_59];
        Out->GateAclkHdcp1Root = HrxField(v, HRX_GATE_ACLK_HDCP1_ROOT_BIT, 1u);
        Out->GateAclkHdmirxRoot = HrxField(v, HRX_GATE_ACLK_HDMIRX_ROOT_BIT, 1u);
        Out->GateHclkVo1Root = HrxField(v, HRX_GATE_HCLK_VO1_ROOT_BIT, 1u);
        Out->GatePclkVo1Root = HrxField(v, HRX_GATE_PCLK_VO1_ROOT_BIT, 1u);
        Out->GatePclkVo1SRoot = HrxField(v, HRX_GATE_PCLK_VO1_S_ROOT_BIT, 1u);
        Out->GateHclkVo1 = HrxField(v, HRX_GATE_HCLK_VO1_BIT, 1u);
        Out->GatePclkVo1Grf = HrxField(v, HRX_GATE_PCLK_VO1GRF_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKGATE_60)) {
        v = Snap->Value[HRX_SNAP_CLKGATE_60];
        Out->GateHclkI2s7 = HrxField(v, HRX_GATE_HCLK_I2S7_BIT, 1u);
        Out->GateMclkI2s7Rx = HrxField(v, HRX_GATE_MCLK_I2S7_RX_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKGATE_61)) {
        v = Snap->Value[HRX_SNAP_CLKGATE_61];
        Out->GateAclkHdmirx = HrxField(v, HRX_GATE_ACLK_HDMIRX_BIT, 1u);
        Out->GatePclkHdmirx = HrxField(v, HRX_GATE_PCLK_HDMIRX_BIT, 1u);
        Out->GateClkHdmirxRef = HrxField(v, HRX_GATE_CLK_HDMIRX_REF_BIT, 1u);
        Out->GateAudSrc = HrxField(v, HRX_GATE_AUD_SRC_BIT, 1u);
        Out->GateAudFrac = HrxField(v, HRX_GATE_AUD_FRAC_BIT, 1u);
        Out->GateClkHdmirxAud = HrxField(v, HRX_GATE_CLK_HDMIRX_AUD_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_CLKGATE_65)) {
        v = Snap->Value[HRX_SNAP_CLKGATE_65];
        Out->GatePclkSHdmirx = HrxField(v, HRX_GATE_PCLK_S_HDMIRX_BIT, 1u);
        Out->GateClkHdmitrxRefsrc = HrxField(v, HRX_GATE_CLK_HDMITRX_REFSRC_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_PMU_CLKGATE_4)) {
        Out->GateClkCrPara = HrxField(Snap->Value[HRX_SNAP_PMU_CLKGATE_4], HRX_GATE_CLK_CR_PARA_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_SOFTRST_59)) {
        Out->RstBiu = HrxField(Snap->Value[HRX_SNAP_SOFTRST_59], HRX_RST_BIU_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_SOFTRST_61)) {
        v = Snap->Value[HRX_SNAP_SOFTRST_61];
        Out->RstAxi = HrxField(v, HRX_RST_AXI_BIT, 1u);
        Out->RstApb = HrxField(v, HRX_RST_APB_BIT, 1u);
        Out->RstRef = HrxField(v, HRX_RST_REF_BIT, 1u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_SOFTRST_65)) {
        Out->RstPSHdmirx = HrxField(Snap->Value[HRX_SNAP_SOFTRST_65], HRX_RST_P_S_HDMIRX_BIT, 1u);
    }

    if (HrxSnapRead(Snap, HRX_SNAP_BUS_IOC_04C)) {
        Out->MuxGpio2B7 = HrxField(Snap->Value[HRX_SNAP_BUS_IOC_04C], HRX_MUX_GPIO2B7_SHIFT, 0xFu);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_BUS_IOC_078)) {
        v = Snap->Value[HRX_SNAP_BUS_IOC_078];
        Out->MuxD1 = HrxField(v, HRX_MUX_D1_SHIFT, 0xFu);
        Out->MuxD2 = HrxField(v, HRX_MUX_D2_SHIFT, 0xFu);
        Out->MuxD3 = HrxField(v, HRX_MUX_D3_SHIFT, 0xFu);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_BUS_IOC_07C)) {
        Out->MuxD4 = HrxField(Snap->Value[HRX_SNAP_BUS_IOC_07C], HRX_MUX_D4_SHIFT, 0xFu);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_VCCIO35_13C)) {
        v = Snap->Value[HRX_SNAP_VCCIO35_13C];
        Out->PullD1 = HrxField(v, HRX_PULL_D1_SHIFT, 3u);
        Out->PullD2 = HrxField(v, HRX_PULL_D2_SHIFT, 3u);
        Out->PullD3 = HrxField(v, HRX_PULL_D3_SHIFT, 3u);
        Out->PullD4 = HrxField(v, HRX_PULL_D4_SHIFT, 3u);
    }
    if (HrxSnapRead(Snap, HRX_SNAP_VCCIO35_124)) {
        Out->PullGpio2B7 = HrxField(Snap->Value[HRX_SNAP_VCCIO35_124], HRX_PULL_GPIO2B7_SHIFT, 3u);
    }
    Out->FiveVValid = (uint32_t)HrxSnapRead(Snap, HRX_SNAP_GPIO2_070);
    if (Out->FiveVValid) {
        Out->FiveVLevel = HrxField(Snap->Value[HRX_SNAP_GPIO2_070], HRX_GPIO2_B7_BIT, 1u);
    }
}

// =====================================================================================================================
// 5V 去抖（HRX-CAP-CTRL-HPD）：[HRX-CAP-CTRL] "5V 检测"——间隔 1 ms 采样 10 次，
// 至少 7 次为 0 才判为"有 5V"，与主线驱动相同。采样在 hrx_hw.c（读 GPIO2 EXT_PORT bit15
// 之前先查 PCLK_GPIO2 门控），去抖是纯函数，主机单测覆盖 7 次与 6 次低电平的边界。
// =====================================================================================================================

// 采样的个数与判"有 5V"所需的低电平次数下限。
#define HRX_FIVEV_SAMPLES 10u
#define HRX_FIVEV_LOW_MIN 7u

// 去抖：输入 HRX_FIVEV_SAMPLES 个 GPIO2_B7 的电平采样（0 = 低 = 信号源供 5V，1 = 高），
// 低电平不少于 HRX_FIVEV_LOW_MIN 次时返回 1（有 5V），否则 0。
static __inline int HrxFiveVDebounce(const uint32_t *Samples)
{
    uint32_t low = 0u;
    uint32_t i;

    for (i = 0u; i < HRX_FIVEV_SAMPLES; i++) {
        if (Samples[i] == 0u) {
            low++;
        }
    }
    return low >= HRX_FIVEV_LOW_MIN;
}

// 5V 采样的文字（就绪结论代码 5 的读数，与 hrxdiag 5v 的写法一致）：每个采样写一个字符，'L' 为低电平
// （0，信号源供 5V）、'H' 为高电平，末尾补 0，Out 至少 HRX_FIVEV_SAMPLES + 1 字节。返回低电平的个数，
// 与 HrxFiveVDebounce 同一口径（不少于 HRX_FIVEV_LOW_MIN 即"有 5V"）。
static __inline uint32_t HrxFiveVSampleText(const uint32_t *Samples, char *Out)
{
    uint32_t low = 0u;
    uint32_t i;

    for (i = 0u; i < HRX_FIVEV_SAMPLES; i++) {
        if (Samples[i] == 0u) {
            low++;
            Out[i] = 'L';
        } else {
            Out[i] = 'H';
        }
    }
    Out[HRX_FIVEV_SAMPLES] = '\0';
    return low;
}

// 5V 检测脚的配置是否就位：复用值为 GPIO，且上下拉为不上拉不下拉。开发板上没有 5V 时脚上的
// 高电平只由 100 kΩ 的外部上拉维持，内部下拉与它分压后脚一直读低，所以这两项都要满足，
// 采样才有意义。输入是快照里 BUS_IOC 0x04C 与 VCCIO3_5_IOC 0x124 的读数。
static __inline int HrxFiveVPinConfigured(uint32_t BusIoc04C, uint32_t Vccio35124)
{
    return HrxField(BusIoc04C, HRX_MUX_GPIO2B7_SHIFT, 0xFu) == HRX_MUX_GPIO &&
           HrxField(Vccio35124, HRX_PULL_GPIO2B7_SHIFT, 3u) == HRX_PULL_NONE;
}

// =====================================================================================================================
// 5V 检测脚的配置序列（HRX-CAP-CTRL-HPD）：[HRX-CAP-CTRL] 的"5V 检测"一节。
// 开发板上检测电路经 100 kΩ 把 GPIO2_B7 上拉到 1.8 V，没有 5V 时靠这个上拉保持高电平；SoC
// 复位缺省是下拉（原理图第 13 页的脚名 `GPIO2_B7_d`），内部下拉与外部上拉分压后脚一直
// 读低，插拔也不产生中断（开发板实测 5 次都读低）。主线设备树为这个脚设的是
// `RK_FUNC_GPIO` 与 `pcfg_pull_none`，由 pinctrl 在驱动探测时生效；Windows 下没有
// pinctrl，`rk3xgpio` 也不实现引脚配置，所以由驱动在启动设备时按本序列写一次。
// 序列由纯函数生成，主机单测核对偏移、写值（含写使能）、回读核对与次序；驱动按它逐项
// 写并回读（hrx_driver.c 的 HrxFiveVPinSetup）。
// =====================================================================================================================

// 一项：bus_ioc 映射块内的偏移、整字写入值（高 16 位写使能）、回读核对的位与期望值。
typedef struct {
    uint32_t Offset;
    uint32_t Write;
    uint32_t Mask;
    uint32_t Value;
    const char *Name;
} HRX_FIVEV_PIN_OP;

// 两项：复用与上下拉。
#define HRX_FIVEV_PIN_OP_MAX 2u
typedef struct {
    HRX_FIVEV_PIN_OP Op[HRX_FIVEV_PIN_OP_MAX];
    uint32_t Count;
} HRX_FIVEV_PIN_PLAN;

static __inline void HrxBuildFiveVPinPlan(HRX_FIVEV_PIN_PLAN *Plan)
{
    // 1. BUS_IOC 0x04C：GPIO2_B7 复用为 GPIO（0）。开发板实测这一项已是 0
    //    （0x00000099 的 [15:12]），写入值固定，不依赖固件留下的复用值。
    Plan->Op[0].Offset = 0x04Cu;
    Plan->Op[0].Write = (0xFu << (16u + HRX_MUX_GPIO2B7_SHIFT)) | (HRX_MUX_GPIO << HRX_MUX_GPIO2B7_SHIFT);
    Plan->Op[0].Mask = 0xFu << HRX_MUX_GPIO2B7_SHIFT;
    Plan->Op[0].Value = HRX_MUX_GPIO << HRX_MUX_GPIO2B7_SHIFT;
    Plan->Op[0].Name = "BUS_IOC 0x04C";

    // 2. VCCIO3_5_IOC 0x124：GPIO2_B7 的上下拉改为不上拉不下拉（0）。开发板上已有 100 kΩ 的
    //    外部上拉，内部再上拉没有必要；内部下拉是脚一直读低的原因。
    Plan->Op[1].Offset = HRX_SNAP_OFF_VCCIO35_124;
    Plan->Op[1].Write = (HRX_PULL_GPIO2B7_MASK << 16) | (HRX_PULL_NONE << HRX_PULL_GPIO2B7_SHIFT);
    Plan->Op[1].Mask = HRX_PULL_GPIO2B7_MASK;
    Plan->Op[1].Value = HRX_PULL_NONE << HRX_PULL_GPIO2B7_SHIFT;
    Plan->Op[1].Name = "VCCIO3_5_IOC 0x124";

    Plan->Count = HRX_FIVEV_PIN_OP_MAX;
}

// =====================================================================================================================
// DDC 两个脚的电气配置（HRX-CAP-CTRL-EDID 的"DDC 从机应答 EDID 读取的条件"）：GPIO3_D2（SCL）
// 与 GPIO3_D3（SDA）的施密特输入与驱动强度。
// - 施密特输入由上电第 21 步打开（下面的 HRX_DDC_SMT_*）：厂商设备树给这两个脚设
//   `pcfg_pull_none_smt`；两份设备树给全部 I2C 脚与 HDMI 输出口的 DDC 脚都设施密特输入，只有
//   主线设备树的 HDMI 输入 DDC 两脚是 `pcfg_pull_none`。开发板上 DDC 经自动换向的电平转换器
//   RS0102 接到这两个脚，边沿上的振铃没有施密特滞回时可能被从机当成多一个时钟沿 [推断]。
//   开发板实测：上电前这两位都是 0（0x23C 读 0x00000000）。
// - 驱动强度不写：两份设备树都不设；上电成功后读出写进日志，供上板核对。
// 寄存器位置照 pinctrl-rockchip.c 的 RK3588 表：驱动强度 VCCIO3_5_IOC 0x078 管 GPIO3_D0～D3、
// 每脚 4 位；施密特 VCCIO3_5_IOC 0x23C 管 GPIO3_D0～D7、每脚 1 位（1 = 打开），写入时高 16 位是
// 写使能（rockchip_set_schmitt 的 RK3588 分支）。偏移是 bus_ioc 映射块内的偏移（VCCIO3_5_IOC 在
// +0x2000）。
// =====================================================================================================================
#define HRX_DDC_PIN_DRV_OFF    0x2078u  // VCCIO3_5_IOC 0x078
#define HRX_DDC_PIN_SMT_OFF    0x223Cu  // VCCIO3_5_IOC 0x23C
#define HRX_DDC_SCL_DRV_SHIFT  8u       // 0x078 [11:8]：GPIO3_D2（pin 26 % 4 = 2，× 4 位）
#define HRX_DDC_SDA_DRV_SHIFT  12u      // 0x078 [15:12]：GPIO3_D3
#define HRX_DDC_DRV_MASK       0xFu
#define HRX_DDC_SCL_SMT_BIT    2u       // 0x23C bit2：GPIO3_D2（pin 26 % 8 = 2）
#define HRX_DDC_SDA_SMT_BIT    3u       // 0x23C bit3：GPIO3_D3
#define HRX_DDC_SMT_MASK       0x0000000Cu  // 两个脚的施密特位
#define HRX_DDC_SMT_ON_WRITE   0x000C000Cu  // 上电第 21 步：写使能 bit18、bit19，两位置 1
#define HRX_DDC_SMT_OFF_WRITE  0x000C0000u  // 恢复：两位清 0（上电前的开发板实测值）

// 解出的四个字段：施密特输入（0 关、1 开）与驱动强度字段的原值。
typedef struct {
    uint32_t SclSchmitt;
    uint32_t SdaSchmitt;
    uint32_t SclDrive;
    uint32_t SdaDrive;
} HRX_DDC_PINS;

// 输入是 VCCIO3_5_IOC 0x078 与 0x23C 的读数。
static __inline HRX_DDC_PINS HrxDecodeDdcPins(uint32_t Drv078, uint32_t Smt23C)
{
    HRX_DDC_PINS p;

    p.SclSchmitt = HrxField(Smt23C, HRX_DDC_SCL_SMT_BIT, 1u);
    p.SdaSchmitt = HrxField(Smt23C, HRX_DDC_SDA_SMT_BIT, 1u);
    p.SclDrive = HrxField(Drv078, HRX_DDC_SCL_DRV_SHIFT, HRX_DDC_DRV_MASK);
    p.SdaDrive = HrxField(Drv078, HRX_DDC_SDA_DRV_SHIFT, HRX_DDC_DRV_MASK);
    return p;
}

// =====================================================================================================================
// DDC 两根线与 HPD 脚的电平采样（HRX-CAP-CTRL-EDID 的"存储核对与线电平"）：读 GPIO3 的 EXT_PORT，
// 只读，不写 GPIO3 的任何寄存器。用途：信号源读 EDID 逐字节超时（0 次 NACK）时，判断 DDC 从机
// 是否一直拉住 SCL（时钟延展不放）或 SDA（停在一个字节中间），总线空闲时两根线都是高电平。
// - GPIO3 的基址 0xFEC40000，EXT_PORT 在 +0x70；GPIO3_D2（SCL）是第 26 脚、D3（SDA）是第 27 脚、
//   D4（HPD 输出）是第 28 脚（D 组第 0 脚是 3 × 8 = 24）。GPIO3 不在自映射块表里：采样时临时
//   映射一页，读完解除（不改块表与 STATE 出参的布局）。
// - 读之前查 PCLK_GPIO3（CLKGATE_CON(17) bit2）为 0：时钟关闭时读 GPIO3，总线不应答，整机停止
//   响应。CRU 在常开的域里，读门控本身安全。
// - 这四个脚复用为接收控制器的功能 5，GPIO 的 EXT_PORT 是否仍反映脚上的电平未验证 [推断]。
//   HPD 脚的读数用来自校：HPD 置位时应读高、撤销时应读低；两者不随 HPD 变化时，本采样不反映
//   复用后的脚，SCL 与 SDA 的读数不能用。
// - 每次采样读 HRX_DDC_BUS_SAMPLES 次、间隔 HRX_DDC_BUS_STEP_US 微秒（共约 0.64 ms，大于标准模式
//   一个单字节读的 0.4 ms），记各脚为低的次数：全部为低是一直拉住，全部为高是空闲或拉高，
//   介于两者之间是采样期间总线上有传输。
// =====================================================================================================================
#define HRX_GPIO3_PHYS           0xFEC40000ull
#define HRX_GPIO3_MAP_LEN        0x1000u
#define HRX_GPIO_EXT_PORT_OFF    0x070u   // 与 GPIO2 的 EXT_PORT（快照第 28 项）同一偏移
#define HRX_GPIO3_SCL_BIT        26u      // GPIO3_D2
#define HRX_GPIO3_SDA_BIT        27u      // GPIO3_D3
#define HRX_GPIO3_HPD_BIT        28u      // GPIO3_D4
#define HRX_DDC_BUS_SAMPLES      64u
#define HRX_DDC_BUS_STEP_US      10u

// 一次采样的计数：采样次数、三个脚各自为低的次数、第一次读到的 EXT_PORT 原值。
typedef struct {
    uint32_t Samples;
    uint32_t SclLow;
    uint32_t SdaLow;
    uint32_t HpdLow;
    uint32_t First;
} HRX_DDC_BUS;

// 能否读 GPIO3：输入是 CLKGATE_CON(17)（0x844）的读数，PCLK_GPIO3（bit2）为 0 才读。
static __inline int HrxGpio3Readable(uint32_t ClkGate17)
{
    return HrxField(ClkGate17, HRX_GATE_PCLK_GPIO3_BIT, 1u) == 0u;
}

// 输入是 Count 个 EXT_PORT 读数。Count 为 0 时计数全 0。
static __inline HRX_DDC_BUS HrxDdcBusCount(const uint32_t *ExtPort, uint32_t Count)
{
    HRX_DDC_BUS b;
    uint32_t i;

    b.Samples = Count;
    b.SclLow = 0u;
    b.SdaLow = 0u;
    b.HpdLow = 0u;
    b.First = (Count != 0u) ? ExtPort[0] : 0u;
    for (i = 0u; i < Count; i++) {
        b.SclLow += (HrxField(ExtPort[i], HRX_GPIO3_SCL_BIT, 1u) == 0u) ? 1u : 0u;
        b.SdaLow += (HrxField(ExtPort[i], HRX_GPIO3_SDA_BIT, 1u) == 0u) ? 1u : 0u;
        b.HpdLow += (HrxField(ExtPort[i], HRX_GPIO3_HPD_BIT, 1u) == 0u) ? 1u : 0u;
    }
    return b;
}

// =====================================================================================================================
// 上电与下电的步骤表与执行器（HRX-CAP-CTRL-PWR）：[HRX-CAP-CTRL] 的"上电步骤表"
// "下电步骤表""失败与回退"三节。步骤表由纯函数生成，执行器经回调（读、写、延时、每一步
// 之前的通知）运行——主机单测用模拟寄存器运行同一份代码，MMIO 回调在 hrx_hw.c。
// CRU、IOC、GRF 的每一步整字写入，高 16 位为写使能，只改动表中的位；接收控制器自身的
// 寄存器没有写使能（registers.md"访问规则"），用读改写（HRX_STEP_UPDATE）。写后立即回读核对。
// =====================================================================================================================

// PHY_CONFIG（接收控制器 0x00C0，registers.md"控制与状态寄存器"）：bit0 PHY_RESET（1 = PHY
// 复位）、bit1 PHY_PDDQ（1 = PHY 掉电）。两位的掩码 0x3；清这两位不改动 bit8 HDMI_DISABLE。
// 两份 Linux 驱动在时钟与复位之后、写缺省 EDID 之前清这两位（registers.md"上电与初始化"
// 第 4 步）；该寄存器在开发板上电前读数为 0x103（两位都是 1，[HRX-CAP-CTRL]
// "开发板读数"），清后是 0x100。清这两位之后 PHY 一侧（DDC 的 SCL 与 SDA）才应答信号源的
// EDID 读取。本模块在上电第 20 步做这一笔，EDID 写序列的第 1 项再做一次（读改写是幂等的，
// 见 HrxBuildEdidWritePlan）。
#define HRX_CTRL_PHY_CONFIG     0x00C0u
#define HRX_CTRL_PHY_RESET_BIT  0u
#define HRX_CTRL_PHY_PDDQ_BIT   1u
#define HRX_CTRL_PHY_WAKE_MASK  0x00000003u

// 接收控制器寄存器的读改写算式（与 hrx_hw.c 的 HrxHwCtrlUpdateBits 同一算式）：清 Mask 的
// 位并置入 Value。旧值保留 Mask 以外的位。
static __inline uint32_t HrxCtrlUpdateValue(uint32_t Old, uint32_t Mask, uint32_t Value)
{
    return (Old & ~Mask) | (Value & Mask);
}

// 步骤的类型。
#define HRX_STEP_WRITE  0u  // 整字写入（含写使能）并回读核对：CRU、IOC、GRF
#define HRX_STEP_DELAY  1u  // 延时（上电第 9、12 步与恢复中的等 150 µs）
#define HRX_STEP_ACCESS 2u  // 上电第 19 步：重读判定涉及的寄存器并核对"能否访问"
#define HRX_STEP_UPDATE 3u  // 读改写接收控制器的一个寄存器：清 RdMask 的位到 RdValue，回读核对

// 步骤表的容量：上电 21 步；恢复步骤至多 19 步（含临时开关 PCLK_VO1GRF 的两步、PHY 的一位与
// DDC 两脚的施密特位），共用。
#define HRX_PWR_STEP_MAX 21u

// 步骤表的一项。Num 是步号：上电照 [HRX-CAP-CTRL] 表的"步"列（跳过的步不占位、编号保留）；
// 恢复步骤为 1 起的顺序号。
typedef struct {
    uint32_t Kind;     // HRX_STEP_* 之一
    uint32_t Num;      // 步号（失败报告与日志用）
    uint8_t Block;     // HRX_BLOCK_*；非写步为 0
    uint16_t Offset;   // 块内偏移；VCCIO3_5_IOC 的一步用 bus_ioc 映射块内的偏移（快照表同做法）
    uint32_t Write;    // 整字写入值：高 16 位写使能、低 16 位字段值（[HRX-CAP-CTRL] 表的"写入值"列）
    uint32_t RdMask;   // 回读核对的位掩码（[HRX-CAP-CTRL] 表的"回读核对"列）
    uint32_t RdValue;  // 核对位的期望值（回读数与 RdMask 相与后比较）
    uint32_t Us;       // 延时步的微秒数（其余步为 0）
    const char *Name;  // 寄存器名（日志与单测显示，与 [HRX-CAP-CTRL] 同一称呼；非写步为 NULL）
} HRX_PWR_STEP;

// 生成的步骤表。
typedef struct {
    HRX_PWR_STEP Step[HRX_PWR_STEP_MAX];
    uint32_t Count;    // 实际步数：上电 19～21（第 16、18 步可跳过），恢复至多 19
} HRX_PWR_PLAN;

// ---- 追加步骤的小函数（供两个生成器共用） ----

static __inline void HrxStepAddWrite(HRX_PWR_PLAN *Plan, uint32_t Num, uint32_t Block, uint32_t Offset,
                                     uint32_t Write, uint32_t RdMask, uint32_t RdValue, const char *Name)
{
    HRX_PWR_STEP *s = &Plan->Step[Plan->Count];
    s->Kind = HRX_STEP_WRITE;
    s->Num = Num;
    s->Block = (uint8_t)Block;
    s->Offset = (uint16_t)Offset;
    s->Write = Write;
    s->RdMask = RdMask;
    s->RdValue = RdValue;
    s->Us = 0u;
    s->Name = Name;
    Plan->Count++;
}

static __inline void HrxStepAddDelay(HRX_PWR_PLAN *Plan, uint32_t Num, uint32_t Us)
{
    HRX_PWR_STEP *s = &Plan->Step[Plan->Count];
    s->Kind = HRX_STEP_DELAY;
    s->Num = Num;
    s->Block = 0u;
    s->Offset = 0u;
    s->Write = 0u;
    s->RdMask = 0u;
    s->RdValue = 0u;
    s->Us = Us;
    s->Name = NULL;
    Plan->Count++;
}

static __inline void HrxStepAddAccess(HRX_PWR_PLAN *Plan, uint32_t Num)
{
    HRX_PWR_STEP *s = &Plan->Step[Plan->Count];
    s->Kind = HRX_STEP_ACCESS;
    s->Num = Num;
    s->Block = 0u;
    s->Offset = 0u;
    s->Write = 0u;
    s->RdMask = 0u;
    s->RdValue = 0u;
    s->Us = 0u;
    s->Name = NULL;
    Plan->Count++;
}

// 读改写接收控制器的一个寄存器（没有写使能）：清 Mask 的位并置入 Value，回读核对 Mask 与 Value。
static __inline void HrxStepAddUpdate(HRX_PWR_PLAN *Plan, uint32_t Num, uint32_t Block, uint32_t Offset,
                                      uint32_t Mask, uint32_t Value, const char *Name)
{
    HRX_PWR_STEP *s = &Plan->Step[Plan->Count];
    s->Kind = HRX_STEP_UPDATE;
    s->Num = Num;
    s->Block = (uint8_t)Block;
    s->Offset = (uint16_t)Offset;
    s->Write = 0u;
    s->RdMask = Mask;
    s->RdValue = Value & Mask;
    s->Us = 0u;
    s->Name = Name;
    Plan->Count++;
}

// 恢复的一步：把快照中一个字段写回去（写值 = 写使能 + 快照字段值；快照未读项的值为 0），
// 回读核对同一位。
static __inline void HrxStepAddRestore(HRX_PWR_PLAN *Plan, const HRX_SNAPSHOT *Snap, uint32_t Block,
                                       uint32_t Offset, uint32_t Mask, uint32_t SnapIndex, const char *Name)
{
    uint32_t v = HrxSnapVal(Snap, SnapIndex) & Mask;
    HrxStepAddWrite(Plan, Plan->Count + 1u, Block, Offset, (Mask << 16) | v, Mask, v, Name);
}

// 生成上电步骤表（[HRX-CAP-CTRL] 的"上电步骤表"的 21 步）。第 16、18 步按快照决定是否跳过：
// PCLK_VO1GRF 已打开（CLKGATE_CON(59) bit12 = 0）时两步都跳过。CLKGATE_CON(59) 未读时按
// "门关"处理（包含两步）——"能否上电"先保证快照有效（CRU 必已读），未读的分支只在
// 绕过判定直接调用本函数时出现。
// 第 19 步核对"能否访问"（接收控制器的时钟与复位）；通过之后第 20 步才访问接收控制器自身
// 的寄存器：清 PHY_CONFIG 的 PHY_RESET 与 PHY_PDDQ。两份 Linux 驱动都在时钟与复位之后清
// 这两位，但清位相对写缺省 EDID 的先后不同：主线先清位、写入在探测时（snps_hdmirx.c 的
// hdmirx_init 与 hdmirx_load_default_edid）；厂商在 hdmirx_power_on 里先经 pm_runtime_get_sync
// 写缺省 EDID（hdmirx_runtime_resume 的 hdmirx_edid_init_config），返回后才清位。
// 上电第 7、8 步的复位把 PHY_CONFIG 复位为缺省 0x103；清位排在第 19 步之后。
// PHY 出复位与上电后，DDC 的 SCL 与 SDA 一侧才应答信号源对 EDID 的读取 [推断]（DDC 从机
// 在 PHY 复位与掉电态下不应答，候选原因待上板确认）。
// 第 21 步打开 DDC 两脚（GPIO3_D2、D3）的施密特输入（本文件"DDC 两个脚的电气配置"一节）。
// 它与第 13～15 步同是引脚配置，排在表尾是为了不改动已有步号；IOC 在常开的域里，不依赖
// 接收控制器的时钟，只要求在写 EDID 与置 HPD 之前完成。
// 5V 检测脚的复用与上下拉不在这张表里：它在启动设备时由 hrx_driver.c 的 HrxFiveVPinSetup
// 写一次（[HRX-CAP-CTRL] 的"5V 检测"），不随接收控制器上电与下电变化。
static __inline void HrxBuildPowerOnPlan(const HRX_SNAPSHOT *Snap, HRX_PWR_PLAN *Plan)
{
    int gateClosed = !HrxSnapRead(Snap, HRX_SNAP_CLKGATE_59) ||
                     ((Snap->Value[HRX_SNAP_CLKGATE_59] >> HRX_GATE_PCLK_VO1GRF_BIT) & 1u) != 0u;

    Plan->Count = 0u;
    HrxStepAddWrite(Plan, 1u, HRX_BLOCK_CRU, 0x500u, 0x1F801100u, 0x1F80u, 0x1100u, "CLKSEL_CON(128)");
    HrxStepAddWrite(Plan, 2u, HRX_BLOCK_PMU1CRU, 0x33Cu, 0x007F0000u, 0x7Fu, 0u, "PMU_CLKSEL_CON(15)");
    HrxStepAddWrite(Plan, 3u, HRX_BLOCK_CRU, 0x8ECu, 0x00020000u, 0x2u, 0u, "CLKGATE_CON(59)");
    HrxStepAddWrite(Plan, 4u, HRX_BLOCK_CRU, 0x8F4u, 0x0E000000u, 0xE00u, 0u, "CLKGATE_CON(61)");
    HrxStepAddWrite(Plan, 5u, HRX_BLOCK_CRU, 0x904u, 0x01000000u, 0x100u, 0u, "CLKGATE_CON(65)");
    HrxStepAddWrite(Plan, 6u, HRX_BLOCK_PMU1CRU, 0x810u, 0x08000000u, 0x800u, 0u, "PMU_CLKGATE_CON(4)");
    HrxStepAddWrite(Plan, 7u, HRX_BLOCK_CRU, 0xAF4u, 0x0E000E00u, 0xE00u, 0xE00u, "SOFTRST_CON(61)");
    HrxStepAddWrite(Plan, 8u, HRX_BLOCK_CRU, 0xAECu, 0x00800080u, 0x80u, 0x80u, "SOFTRST_CON(59)");
    HrxStepAddDelay(Plan, 9u, 150u);
    HrxStepAddWrite(Plan, 10u, HRX_BLOCK_CRU, 0xAF4u, 0x0E000000u, 0xE00u, 0u, "SOFTRST_CON(61)");
    HrxStepAddWrite(Plan, 11u, HRX_BLOCK_CRU, 0xAECu, 0x00800000u, 0x80u, 0u, "SOFTRST_CON(59)");
    HrxStepAddDelay(Plan, 12u, 150u);
    HrxStepAddWrite(Plan, 13u, HRX_BLOCK_BUS_IOC, 0x078u, 0xFFF05550u, 0xFFF0u, 0x5550u, "BUS_IOC 0x078");
    HrxStepAddWrite(Plan, 14u, HRX_BLOCK_BUS_IOC, 0x07Cu, 0x000F0005u, 0xFu, 0x5u, "BUS_IOC 0x07C");
    HrxStepAddWrite(Plan, 15u, HRX_BLOCK_BUS_IOC, HRX_SNAP_OFF_VCCIO35_13C, 0x03FC0000u, 0x3FCu, 0u,
                    "VCCIO3_5_IOC 0x13C");
    if (gateClosed) {
        HrxStepAddWrite(Plan, 16u, HRX_BLOCK_CRU, 0x8ECu, 0x10000000u, 0x1000u, 0u, "CLKGATE_CON(59)");
    }
    HrxStepAddWrite(Plan, 17u, HRX_BLOCK_VO1_GRF, 0x008u, 0x00060006u, 0x6u, 0x6u, "VO1_GRF 0x008");
    if (gateClosed) {
        HrxStepAddWrite(Plan, 18u, HRX_BLOCK_CRU, 0x8ECu, 0x10001000u, 0x1000u, 0x1000u, "CLKGATE_CON(59)");
    }
    HrxStepAddAccess(Plan, 19u);

    // 第 20 步：接收控制器自身的寄存器（"能否访问"已在上一步核对）。清 PHY_RESET 与
    // PHY_PDDQ；HDMI_DISABLE（bit8）不动，与两份 Linux 驱动的 init/power_on 相同。
    HrxStepAddUpdate(Plan, 20u, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG, HRX_CTRL_PHY_WAKE_MASK, 0u,
                     "PHY_CONFIG");

    // 第 21 步：DDC 两脚的施密特输入打开（写使能只含 bit2、bit3，同一寄存器的其余脚不动）。
    HrxStepAddWrite(Plan, 21u, HRX_BLOCK_BUS_IOC, HRX_DDC_PIN_SMT_OFF, HRX_DDC_SMT_ON_WRITE, HRX_DDC_SMT_MASK,
                    HRX_DDC_SMT_MASK, "VCCIO3_5_IOC 0x23C");
}

// 生成恢复步骤表（[HRX-CAP-CTRL] 的"下电步骤表"与"失败与回退"）：把上电第 1～N 步写过的字段
// 按相反顺序恢复为快照（上电前快照）中的值。下电传 21（全部字段）；上电第 N 步失败后
// 回退传失败的步号（第 19 步只是"能否访问"的核对，没有写字段，按 18 处理）。
// 第 21 步写的施密特位不在 29 项快照里：恢复为上电前的开发板实测值 0（与 PHY_CONFIG 同一
// 做法）。它在 IOC 里，恢复不依赖接收控制器能否访问，PhyAccess 为 0 时照样恢复。
// PhyAccess 为 0 时不把第 20 步的 PHY_CONFIG 放进恢复表：接收控制器不可访问时写它的寄存器
// 可能让整机停止响应，恢复范围按第 1～18 步（CRU、IOC、GRF），N 为 21 时另含第 21 步。调用方负责判定
// （HrxPhyRestoreAllowed：窗口已映射且"能否访问"通过）——上电第 20 步失败时第 19 步已通过；
// 下电与 FAILED 状态重读快照核对"能否访问"。
// 复位字段先置位（相当于第 7、8 步）、等 150 µs，再恢复为快照的值；恢复第 17 步的字段
// （VO1_GRF）时按第 16、18 步临时打开再关闭 PCLK_VO1GRF——快照中它已打开（bit12 = 0）
// 时不临时开关；只执行到第 16 步（N = 16）时门已被打开、第 17 步的字段未写，单单独一步
// 把门关回去。快照中第 17 步的字段未读（上电前门关读不到）时按 0 恢复（快照未读项的值为 0）。
// 第 20 步写的 PHY_CONFIG 不在 29 项快照里：上电前读数是 0x103（两位都为 1，controller/
// [HRX-CAP-CTRL] 的"开发板读数"），恢复时把 PHY_RESET 与 PHY_PDDQ 置回 1，HDMI_DISABLE 不动。
static __inline void HrxBuildPowerOffPlan(const HRX_SNAPSHOT *Snap, uint32_t N, int PhyAccess,
                                          HRX_PWR_PLAN *Plan)
{
    int gateClosed = !HrxSnapRead(Snap, HRX_SNAP_CLKGATE_59) ||
                     ((Snap->Value[HRX_SNAP_CLKGATE_59] >> HRX_GATE_PCLK_VO1GRF_BIT) & 1u) != 0u;
    uint32_t n = N;

    Plan->Count = 0u;
    if (N >= 21u) {
        // 第 21 步最后写、最先恢复：两脚的施密特位清 0。
        HrxStepAddWrite(Plan, Plan->Count + 1u, HRX_BLOCK_BUS_IOC, HRX_DDC_PIN_SMT_OFF, HRX_DDC_SMT_OFF_WRITE,
                        HRX_DDC_SMT_MASK, 0u, "VCCIO3_5_IOC 0x23C");
    }
    if (n > 20u) {
        n = 20u;
    }
    if (n == 19u) {
        n = 18u;
    }
    if (n >= 20u && !PhyAccess) {
        // 接收控制器不可访问：第 20 步的字段不恢复（上电早步失败的回退、或下电时门控意外
        // 关闭都是这种情况）。按第 1～18 步恢复（第 21 步的 IOC 字段照样恢复，见上）。
        n = 18u;
    }
    if (n >= 20u) {
        // 第 20 步写过的字段：PHY 回到上电前的复位与掉电态。
        HrxStepAddUpdate(Plan, Plan->Count + 1u, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
                         HRX_CTRL_PHY_WAKE_MASK, HRX_CTRL_PHY_WAKE_MASK, "PHY_CONFIG");
    }
    if (n >= 17u) {
        if (gateClosed) {
            HrxStepAddWrite(Plan, Plan->Count + 1u, HRX_BLOCK_CRU, 0x8ECu, 0x10000000u, 0x1000u, 0u,
                            "CLKGATE_CON(59)");
        }
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_VO1_GRF, 0x008u, 0x6u, HRX_SNAP_VO1_GRF_008, "VO1_GRF 0x008");
        if (gateClosed) {
            HrxStepAddWrite(Plan, Plan->Count + 1u, HRX_BLOCK_CRU, 0x8ECu, 0x10001000u, 0x1000u, 0x1000u,
                            "CLKGATE_CON(59)");
        }
    }
    if (n >= 16u && n < 17u && gateClosed) {
        // 第 16 步打开了 PCLK_VO1GRF 而第 17 步没有执行（第 17 步的字段无须恢复）：
        // 把门关回去，恢复快照值。
        HrxStepAddWrite(Plan, Plan->Count + 1u, HRX_BLOCK_CRU, 0x8ECu, 0x10001000u, 0x1000u, 0x1000u,
                        "CLKGATE_CON(59)");
    }
    if (n >= 15u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_BUS_IOC, HRX_SNAP_OFF_VCCIO35_13C, 0x3FCu,
                          HRX_SNAP_VCCIO35_13C, "VCCIO3_5_IOC 0x13C");
    }
    if (n >= 14u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_BUS_IOC, 0x07Cu, 0xFu, HRX_SNAP_BUS_IOC_07C, "BUS_IOC 0x07C");
    }
    if (n >= 13u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_BUS_IOC, 0x078u, 0xFFF0u, HRX_SNAP_BUS_IOC_078, "BUS_IOC 0x078");
    }
    if (n >= 7u) {
        // 复位字段先置位（相当于第 7、8 步），等 150 µs，再恢复为快照的值；恢复按相反顺序
        // 先第 8 步的字段（SOFTRST_CON(59) bit7）、再第 7 步的字段（SOFTRST_CON(61) bit9～11）。
        HrxStepAddWrite(Plan, Plan->Count + 1u, HRX_BLOCK_CRU, 0xAF4u, 0x0E000E00u, 0xE00u, 0xE00u,
                        "SOFTRST_CON(61)");
        if (n >= 8u) {
            HrxStepAddWrite(Plan, Plan->Count + 1u, HRX_BLOCK_CRU, 0xAECu, 0x00800080u, 0x80u, 0x80u,
                            "SOFTRST_CON(59)");
        }
        HrxStepAddDelay(Plan, Plan->Count + 1u, 150u);
        if (n >= 8u) {
            HrxStepAddRestore(Plan, Snap, HRX_BLOCK_CRU, 0xAECu, 0x80u, HRX_SNAP_SOFTRST_59, "SOFTRST_CON(59)");
        }
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_CRU, 0xAF4u, 0xE00u, HRX_SNAP_SOFTRST_61, "SOFTRST_CON(61)");
    }
    if (n >= 6u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_PMU1CRU, 0x810u, 0x800u, HRX_SNAP_PMU_CLKGATE_4,
                          "PMU_CLKGATE_CON(4)");
    }
    if (n >= 5u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_CRU, 0x904u, 0x100u, HRX_SNAP_CLKGATE_65, "CLKGATE_CON(65)");
    }
    if (n >= 4u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_CRU, 0x8F4u, 0xE00u, HRX_SNAP_CLKGATE_61, "CLKGATE_CON(61)");
    }
    if (n >= 3u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_CRU, 0x8ECu, 0x2u, HRX_SNAP_CLKGATE_59, "CLKGATE_CON(59)");
    }
    if (n >= 2u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_PMU1CRU, 0x33Cu, 0x7Fu, HRX_SNAP_PMU_CLKSEL_15,
                          "PMU_CLKSEL_CON(15)");
    }
    if (n >= 1u) {
        HrxStepAddRestore(Plan, Snap, HRX_BLOCK_CRU, 0x500u, 0x1F80u, HRX_SNAP_CLKSEL_128, "CLKSEL_CON(128)");
    }
}

// 执行器的回调：hrx_hw.c 提供 MMIO 版本，主机单测提供模拟寄存器版本。Cookie 传给每个回调。
typedef struct {
    // 读一个 32 位寄存器（块下标、块内偏移），返回读数；块未映射时返回 0（回读核对会发现）。
    uint32_t (*Read)(void *Cookie, uint32_t Block, uint32_t Offset);
    // 整字写入（含高 16 位写使能）。
    void (*Write)(void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value);
    // 延时（微秒）。驱动侧为 KeStallExecutionProcessor（忙等）。
    void (*Wait)(void *Cookie, uint32_t Us);
    // 每一步之前的通知（[HRX-CAP-CTRL]：每一步之前把日志落盘）。驱动侧为 HrxLogPersist。
    void (*BeforeStep)(void *Cookie, uint32_t Num);
} HRX_STEP_CALLBACKS;

// 执行结果（[HRX-CAP-CTRL] 的"失败与回退"：完成的步数、失败的步号、偏移、期望值与读数）。
typedef struct {
    uint32_t DoneSteps;    // 完成的步数（核对通过或已执行的步；失败步与其后未执行的步不计）
    uint32_t FailedNum;    // 第一个回读不符的步号；全部通过为 0
    uint32_t FailedOffset; // 失败步的块内偏移；第 19 步（"能否访问"）失败为 0（不对应单个寄存器）
    uint32_t Expected;     // 失败步的期望：写步与读改步为核对位的期望值；第 19 步为"能否访问"不满足的项号
    uint32_t Read;         // 失败步的读数：写步与读改步为核对位的读数；第 19 步为相关寄存器的读数
    uint32_t FailCount;    // 回读不符的步数（恢复继续执行时可能大于 1）
} HRX_STEP_RESULT;

// 运行一个步骤表。StopOnFail 非 0 时第一个回读不符后立即返回（上电："上电第 N 步回读不符
// → 停止"）；为 0 时继续执行其余步骤（恢复："恢复时某一步回读不符 → 继续恢复其余步骤"，
// 失败只记录，继续执行由本函数保证）。
static __inline void HrxRunSteps(const HRX_PWR_PLAN *Plan, const HRX_STEP_CALLBACKS *Cb, void *Cookie,
                                 int StopOnFail, HRX_STEP_RESULT *Out)
{
    // 第 19 步重读"能否访问"涉及的 9 个寄存器（都在常开的块里：PMU1、CRU、PMU1CRU），
    // 交给 HrxCheckAccessReady 判定；完整快照的重读由调用方在成功后完成。
    static const uint32_t accRegs[9] = {
        HRX_SNAP_PMU1_150, HRX_SNAP_PMU1_290, HRX_SNAP_CLKGATE_59,
        HRX_SNAP_CLKGATE_61, HRX_SNAP_CLKGATE_65, HRX_SNAP_PMU_CLKGATE_4,
        HRX_SNAP_SOFTRST_59, HRX_SNAP_SOFTRST_61, HRX_SNAP_SOFTRST_65,
    };
    uint32_t i;

    Out->DoneSteps = 0u;
    Out->FailedNum = 0u;
    Out->FailedOffset = 0u;
    Out->Expected = 0u;
    Out->Read = 0u;
    Out->FailCount = 0u;

    for (i = 0; i < Plan->Count; i++) {
        const HRX_PWR_STEP *s = &Plan->Step[i];
        HRX_SNAPSHOT snap;
        HRX_GATE_CHECK acc = { 0u, 0u, 0u, 0u };  // 仅第 19 步读取；置零满足 /W4 的初始化检查
        uint32_t got = 0u;
        uint32_t k;
        int failed = 0;
        int isAccess = 0;

        if (Cb->BeforeStep != NULL) {
            Cb->BeforeStep(Cookie, s->Num);
        }
        if (s->Kind == HRX_STEP_WRITE) {
            Cb->Write(Cookie, s->Block, s->Offset, s->Write);
            got = Cb->Read(Cookie, s->Block, s->Offset) & s->RdMask;
            failed = (got != s->RdValue);
        } else if (s->Kind == HRX_STEP_UPDATE) {
            // 接收控制器寄存器：没有写使能，读改写 Mask 的位，写后回读核对。
            uint32_t old = Cb->Read(Cookie, s->Block, s->Offset);

            Cb->Write(Cookie, s->Block, s->Offset, HrxCtrlUpdateValue(old, s->RdMask, s->RdValue));
            got = Cb->Read(Cookie, s->Block, s->Offset) & s->RdMask;
            failed = (got != s->RdValue);
        } else if (s->Kind == HRX_STEP_DELAY) {
            Cb->Wait(Cookie, s->Us);
        } else {
            // HRX_STEP_ACCESS：重读判定涉及的寄存器并核对"能否访问"。
            isAccess = 1;
            snap.Valid = 1u;
            snap.ReadMask = 0u;
            for (k = 0; k < HRX_SNAP_COUNT; k++) {
                snap.Value[k] = 0u;
            }
            for (k = 0; k < 9u; k++) {
                snap.Value[accRegs[k]] = Cb->Read(Cookie, HrxSnapRegs[accRegs[k]].Block,
                                                  HrxSnapRegs[accRegs[k]].Offset);
                snap.ReadMask |= 1u << accRegs[k];
            }
            acc = HrxCheckAccessReady(&snap);
            failed = (acc.Item != 0u);
        }

        if (failed) {
            if (Out->FailedNum == 0u) {
                Out->FailedNum = s->Num;
                if (isAccess) {
                    Out->FailedOffset = 0u;
                    Out->Expected = acc.Item;
                    Out->Read = acc.Value;
                } else {
                    Out->FailedOffset = s->Offset;
                    Out->Expected = s->RdValue;
                    Out->Read = got;
                }
            }
            Out->FailCount++;
            if (StopOnFail) {
                return;
            }
        } else {
            Out->DoneSteps++;
        }
    }
}

// =====================================================================================================================
// 写 EDID 的寄存器序列与写入后的校验（HRX-CAP-CTRL-EDID）：[HRX-CAP-CTRL] 的"写入与回读"
// 与"与 Linux 驱动的次序差别"两节。写存储的序列由纯函数生成，驱动按它逐项执行——主机单测
// 核对每一项的寄存器、掩码、写值与次序。接收控制器的寄存器没有写使能位，改部分位的项用
// 读改写（Mask 与 Value）。回读不在写序列里：写完之后的校验走下面的 HrxVerifyEdidWrite。
// =====================================================================================================================

// I2C_SLAVE_CONFIG1（接收控制器 0x0164，registers.md"控制与状态寄存器"）：DDC 从机的两个 SDA
// 保持值，[15:8] SDA 输出保持、[7:0] SDA 输入保持；其余位不动。两份 Linux 驱动在置 HPD 之前
// 都写 0x80 与 0x15（hdmirx_scdc_init）：厂商驱动在探测时与接上处理里各写一次，主线驱动在
// 接上处理里写。计数用的时钟未查到；按 clk_hdmirx_ref 的 428.571429 MHz 计，0x80 约 299 ns、
// 0x15 约 49 ns [推断]。开发板实测：上电复位后这个寄存器已是 0x00008015，与写入值相同，写不写
// 信号源经线读 EDID 都一样逐字节超时——它不是超时的原因，写它只为与两份驱动的序列一致。
#define HRX_CTRL_I2C_SLAVE_CONFIG1   0x0164u
#define HRX_CTRL_I2C_SDA_HOLD_MASK   0x0000FFFFu
#define HRX_CTRL_I2C_SDA_OUT_HOLD    0x80u
#define HRX_CTRL_I2C_SDA_IN_HOLD     0x15u
#define HRX_CTRL_I2C_SDA_HOLD_VALUE  ((HRX_CTRL_I2C_SDA_OUT_HOLD << 8) | HRX_CTRL_I2C_SDA_IN_HOLD)

// HDCP2_CONFIG（0x02F0）：bit2 HDCP2_SWITCH_OVR_VALUE、bit1 HDCP2_SWITCH_OVR_EN（另有 bit0
// HDCP2_SWITCH_LCK、bit12 HDCP2_CONNECTED，本模块不动）。两份 Linux 驱动在信号源读 EDID 之前
// 都置覆盖使能：主线在子模块初始化里写覆盖使能 1、覆盖值 0，注释写明不写会出错；厂商在
// 接上处理里、置 HPD 之前的 hdcp_start 中置覆盖使能（不实施 HDCP 2.x 时）。这一开关决定 DDC
// 上 HDCP 端口由哪个 HDCP 引擎应答，复位后的值与它对 EDID 从机的影响未查到；本模块不实施
// HDCP 2.x，按主线的值写。
#define HRX_CTRL_HDCP2_CONFIG        0x02F0u
#define HRX_CTRL_HDCP2_SWITCH_MASK   0x00000006u  // OVR_VALUE（bit2）与 OVR_EN（bit1）
#define HRX_CTRL_HDCP2_SWITCH_VALUE  0x00000002u  // 覆盖使能 1、覆盖值 0

// SCDC_REGBANK_CONFIG0（0x05C0）：[7:0] SCDC 寄存器组里的接收端版本。两份 Linux 驱动与
// I2C_SLAVE_CONFIG1 在同一个函数里写 1（hdmirx_scdc_init）。只影响 SCDC（从地址 0x54）的内容。
#define HRX_CTRL_SCDC_REGBANK_CONFIG0 0x05C0u
#define HRX_CTRL_SCDC_SINKVER_MASK    0x000000FFu
#define HRX_CTRL_SCDC_SINKVER         0x01u

// 定时器基准：GLOBAL_TIMER_REF_BASE（0x0028）写参考时钟的频率（Hz），之后 MAINUNIT_0 的
// TIMER_BASE_LOCKED（bit26）表示已锁定。两份 Linux 驱动在子模块初始化里先清 MAINUNIT_0 中断、
// 打开 bit26 的屏蔽、写 428571429，再在 20 ms（厂商 10 ms）内等它；等不到只写错误日志。
// 本模块不打开屏蔽（不用 hdmi 中断），轮询状态寄存器——屏蔽关闭时状态位是否记录事件未验证，
// 等不到时同样只写日志、继续执行。GLOBAL_TIMER_REF_BASE 两份驱动只写不读，本模块也不读回，
// 以锁定位作为写入生效的读数。中断组的清除寄存器在状态寄存器 +0x8，写之前先读状态
// （registers.md"访问规则"）。
#define HRX_CTRL_GLOBAL_TIMER_REF_BASE  0x0028u
#define HRX_CTRL_IREF_CLK_HZ            428571429u  // 两份 Linux 驱动的常数，与开发板实测 clk_hdmirx_ref 相同
#define HRX_CTRL_TIMER_BASE_LOCKED_MASK 0x04000000u  // MAINUNIT_0 bit26
#define HRX_CTRL_INT_STATUS_FROM_CLEAR  0x8u         // 状态寄存器 = 清除寄存器 - 0x8
#define HRX_EDID_TIMER_LOCK_MS          20u          // 与主线驱动相同

// 一项的类型。
#define HRX_EDID_OP_UPDATE 0u  // 读改写一个寄存器：改动 Mask 的位，置入 Value，写后回读
#define HRX_EDID_OP_BYTES  1u  // 一次 256 字节：Read = 0 写 DMA_CONFIG10，= 1 读 DMA_STATUS14；写序列只用写方向
#define HRX_EDID_OP_WRITE  2u  // 整字写 Value，不回读（两份 Linux 驱动只写不读的寄存器）
#define HRX_EDID_OP_CLEAR  3u  // 清中断：先读状态寄存器（Offset - 0x8），再把 Value 写进清除寄存器 Offset
#define HRX_EDID_OP_POLL   4u  // 每 1 ms 读一次 Offset，(读数 & Mask) == Value 即止，至多 Ms 毫秒；等不到不算失败

// 序列的容量：清 PHY 复位、HDCP2 开关覆盖、DDC 从机的 SDA 保持值、SCDC 接收端版本、定时器基准
// 三项（清锁定位、写基准、等锁定）、置写使能与从地址、写 256 字节、清两个使能位。
#define HRX_EDID_OP_MAX 10u

// 序列的一项。Name 是寄存器名（日志与单测显示，与 registers.md 同一称呼）。
typedef struct {
    uint32_t Kind;     // HRX_EDID_OP_* 之一
    uint32_t Offset;   // 接收控制器窗口内的偏移
    uint32_t Mask;     // UPDATE：改动的位；POLL：判定的位；其余为 0
    uint32_t Value;    // UPDATE：置入的位；WRITE：整字；CLEAR：写进清除寄存器的位；POLL：期望值；BYTES 为 0
    uint32_t Read;     // BYTES：0 = 写，1 = 读；其余为 0
    uint32_t Ms;       // POLL：最多等待的毫秒数；其余为 0
    const char *Name;
} HRX_EDID_OP;

// 生成的序列。
typedef struct {
    HRX_EDID_OP Op[HRX_EDID_OP_MAX];
    uint32_t Count;
} HRX_EDID_PLAN;

static __inline void HrxEdidAddUpdate(HRX_EDID_PLAN *Plan, uint32_t Offset, uint32_t Mask, uint32_t Value,
                                      const char *Name)
{
    HRX_EDID_OP *o = &Plan->Op[Plan->Count];
    o->Kind = HRX_EDID_OP_UPDATE;
    o->Offset = Offset;
    o->Mask = Mask;
    o->Value = Value & Mask;
    o->Read = 0u;
    o->Ms = 0u;
    o->Name = Name;
    Plan->Count++;
}

static __inline void HrxEdidAddBytes(HRX_EDID_PLAN *Plan, uint32_t Offset, uint32_t Read, const char *Name)
{
    HRX_EDID_OP *o = &Plan->Op[Plan->Count];
    o->Kind = HRX_EDID_OP_BYTES;
    o->Offset = Offset;
    o->Mask = 0u;
    o->Value = 0u;
    o->Read = Read;
    o->Ms = 0u;
    o->Name = Name;
    Plan->Count++;
}

// WRITE、CLEAR、POLL 三类项共用：Kind 决定 Mask、Value、Ms 的含义（见 HRX_EDID_OP 的字段注释）。
static __inline void HrxEdidAddOther(HRX_EDID_PLAN *Plan, uint32_t Kind, uint32_t Offset, uint32_t Mask,
                                     uint32_t Value, uint32_t Ms, const char *Name)
{
    HRX_EDID_OP *o = &Plan->Op[Plan->Count];
    o->Kind = Kind;
    o->Offset = Offset;
    o->Mask = Mask;
    o->Value = Value;
    o->Read = 0u;
    o->Ms = Ms;
    o->Name = Name;
    Plan->Count++;
}

// POLL 项的判定：读数的 Mask 位等于期望值。驱动侧的轮询与主机单测共用。
static __inline int HrxEdidPollDone(const HRX_EDID_OP *Op, uint32_t Read)
{
    return (Read & Op->Mask) == Op->Value;
}

// 生成写 EDID 的序列（[HRX-CAP-CTRL] 的"写入与回读"表里的十项）：
// 1. PHY_CONFIG：清 PHY_RESET 与 PHY_PDDQ（掩码 0x3）；DDC 的 SCL 与 SDA 一侧要在这两位
//    撤除之后才应答信号源对 EDID 的读取 [推断]（候选原因待上板确认）。两份 Linux 驱动都
//    清这两位，但清位相对写缺省 EDID 的先后不同：主线先清位、写入在探测时；厂商在
//    hdmirx_power_on 里先经 pm_runtime_get_sync 写缺省 EDID（hdmirx_runtime_resume 的
//    hdmirx_edid_init_config），返回后才清位。
//    上电第 7、8 步的复位把 PHY_CONFIG 复位为缺省 0x103；清位排在第 19 步之后。
//    本项是防御性的冗余：上电第 20 步已清过这两位，这里再读改写一次是幂等的，保证从任何
//    入口写 EDID 之前 PHY 都已出复位、不在掉电态。
// 2～7 是 DDC 从机一侧在置 HPD 之前要就位的设置，次序照主线驱动的子模块初始化
//    （hdmirx_submodule_init：HDCP2_CONFIG → hdmirx_scdc_init → hdmirx_controller_init 的定时器
//    基准）。厂商驱动在接上处理里、置 HPD 之前做同样几项。放在写 EDID 的序列里而不是上电
//    步骤表里：置 HPD 的前提是本序列已执行并校验一致，因此每一次置 HPD 之前它们都已写好；
//    写时 HPD 已撤销，信号源不在读。这些都是接收控制器自身的寄存器，下电恢复表里的复位
//    （相当于上电第 7、8 步）把它们复位为复位后的值，与 EDID 存储一样不需要单独的恢复步。
// 2. HDCP2_CONFIG：覆盖使能 1、覆盖值 0（掩码 0x6，见上方常量的说明）。
// 3. I2C_SLAVE_CONFIG1：SDA 输出保持 0x80、输入保持 0x15（掩码 0xFFFF，见上方常量的说明）。
// 4. SCDC_REGBANK_CONFIG0：接收端版本 1（掩码 0xFF）。
// 5. MAINUNIT_0_INT_CLEAR：清 TIMER_BASE_LOCKED（先读状态寄存器），使第 7 项看到的是本次的锁定。
//    只清 bit26，组里其余事件位不动（本模块此时不用它们）。
// 6. GLOBAL_TIMER_REF_BASE：整字写 428571429（不回读，见上方常量的说明）。
// 7. MAINUNIT_0_INT_STATUS：等 TIMER_BASE_LOCKED 置 1，至多 20 ms；等不到只写日志、继续执行，
//    与两份驱动相同。锁定位留在状态寄存器里，hrxdiag ddc 可再读到。
// 8. DMA_CONFIG11：从地址 0x50、写使能 1、读使能 0（主线与厂商驱动同一写法，registers.md
//    "EDID 与热插拔"第 1 步）。开发板实测：写入 0x600100D0 后读回 0x60010050，bit7 读回为 0，
//    而随后写进 DMA_CONFIG10 的 256 个字节都进了存储——写使能读回恒为 0，不能凭读回判断它
//    是否置起 [推断]；第 10 项照样把它写 0。
// 9. 256 个字节逐个写 DMA_CONFIG10。
// 10. DMA_CONFIG11：两个使能位清 0。写完存储之后，回读由 HrxHwEdidReadback 在
//    HrxVerifyEdidWrite 的回调里完成；该读路径从两个使能位都是 0 开始、读完再清 0。
// 掩码用 HRX_CTRL_EDID_*_MASK 而不是位号：位号是位移用的小整数，当掩码用会改到别的位
// （把两个使能位写成位号 8|7，掩码就是 0x0F，使能位根本不在其中）。
static __inline void HrxBuildEdidWritePlan(HRX_EDID_PLAN *Plan)
{
    Plan->Count = 0u;
    HrxEdidAddUpdate(Plan, HRX_CTRL_PHY_CONFIG, HRX_CTRL_PHY_WAKE_MASK, 0u, "PHY_CONFIG");
    HrxEdidAddUpdate(Plan, HRX_CTRL_HDCP2_CONFIG, HRX_CTRL_HDCP2_SWITCH_MASK, HRX_CTRL_HDCP2_SWITCH_VALUE,
                     "HDCP2_CONFIG");
    HrxEdidAddUpdate(Plan, HRX_CTRL_I2C_SLAVE_CONFIG1, HRX_CTRL_I2C_SDA_HOLD_MASK, HRX_CTRL_I2C_SDA_HOLD_VALUE,
                     "I2C_SLAVE_CONFIG1");
    HrxEdidAddUpdate(Plan, HRX_CTRL_SCDC_REGBANK_CONFIG0, HRX_CTRL_SCDC_SINKVER_MASK, HRX_CTRL_SCDC_SINKVER,
                     "SCDC_REGBANK_CONFIG0");
    HrxEdidAddOther(Plan, HRX_EDID_OP_CLEAR, HRX_CTRL_MAINUNIT_0_INT_CLEAR, 0u, HRX_CTRL_TIMER_BASE_LOCKED_MASK,
                    0u, "MAINUNIT_0_INT_CLEAR");
    HrxEdidAddOther(Plan, HRX_EDID_OP_WRITE, HRX_CTRL_GLOBAL_TIMER_REF_BASE, 0u, HRX_CTRL_IREF_CLK_HZ, 0u,
                    "GLOBAL_TIMER_REF_BASE");
    HrxEdidAddOther(Plan, HRX_EDID_OP_POLL, HRX_CTRL_MAINUNIT_0_INT_STATUS, HRX_CTRL_TIMER_BASE_LOCKED_MASK,
                    HRX_CTRL_TIMER_BASE_LOCKED_MASK, HRX_EDID_TIMER_LOCK_MS, "MAINUNIT_0_INT_STATUS");
    HrxEdidAddUpdate(Plan, HRX_CTRL_DMA_CONFIG11, HRX_CTRL_EDID_CFG_MASK,
                     HRX_CTRL_EDID_WRITE_EN_MASK | HRX_CTRL_EDID_SLAVE_ADDR, "DMA_CONFIG11");
    HrxEdidAddBytes(Plan, HRX_CTRL_DMA_CONFIG10, 0u, "DMA_CONFIG10");
    HrxEdidAddUpdate(Plan, HRX_CTRL_DMA_CONFIG11, HRX_CTRL_EDID_EN_MASK, 0u, "DMA_CONFIG11");
}

// =====================================================================================================================
// DDC 从机停在一次传输中间时的最小复位（[HRX-CAP-CTRL] 的"存储核对与线电平"）：
// 保持电源域、时钟、引脚复用与 GRF 不变，只脉冲接收控制器专用的 axi/apb/ref/biu 四根复位，
// 再恢复 DDC 应答与存储回读所需的字段。13 步不包含整段下电与上电，也不写显示输出寄存器。
// =====================================================================================================================
#define HRX_DDC_RESET_PLAN_STEPS 13u

static __inline void HrxBuildDdcResetPlan(HRX_PWR_PLAN *Plan)
{
    Plan->Count = 0u;
    HrxStepAddWrite(Plan, 1u, HRX_BLOCK_CRU, 0xAF4u, 0x0E000E00u, 0xE00u, 0xE00u,
                    "SOFTRST_CON(61)");
    HrxStepAddWrite(Plan, 2u, HRX_BLOCK_CRU, 0xAECu, 0x00800080u, 0x80u, 0x80u,
                    "SOFTRST_CON(59)");
    HrxStepAddDelay(Plan, 3u, 150u);
    HrxStepAddWrite(Plan, 4u, HRX_BLOCK_CRU, 0xAF4u, 0x0E000000u, 0xE00u, 0u,
                    "SOFTRST_CON(61)");
    HrxStepAddWrite(Plan, 5u, HRX_BLOCK_CRU, 0xAECu, 0x00800000u, 0x80u, 0u,
                    "SOFTRST_CON(59)");
    HrxStepAddDelay(Plan, 6u, 150u);
    HrxStepAddAccess(Plan, 7u);
    HrxStepAddUpdate(Plan, 8u, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG, HRX_CTRL_PHY_WAKE_MASK, 0u,
                     "PHY_CONFIG");
    HrxStepAddWrite(Plan, 9u, HRX_BLOCK_BUS_IOC, HRX_DDC_PIN_SMT_OFF, HRX_DDC_SMT_ON_WRITE,
                    HRX_DDC_SMT_MASK, HRX_DDC_SMT_MASK, "VCCIO3_5_IOC 0x23C");
    HrxStepAddUpdate(Plan, 10u, HRX_BLOCK_CONTROLLER, HRX_CTRL_HDCP2_CONFIG,
                     HRX_CTRL_HDCP2_SWITCH_MASK, HRX_CTRL_HDCP2_SWITCH_VALUE, "HDCP2_CONFIG");
    HrxStepAddUpdate(Plan, 11u, HRX_BLOCK_CONTROLLER, HRX_CTRL_I2C_SLAVE_CONFIG1,
                     HRX_CTRL_I2C_SDA_HOLD_MASK, HRX_CTRL_I2C_SDA_HOLD_VALUE, "I2C_SLAVE_CONFIG1");
    HrxStepAddUpdate(Plan, 12u, HRX_BLOCK_CONTROLLER, HRX_CTRL_SCDC_REGBANK_CONFIG0,
                     HRX_CTRL_SCDC_SINKVER_MASK, HRX_CTRL_SCDC_SINKVER, "SCDC_REGBANK_CONFIG0");
    // 两个存储访问使能在空闲时都为 0；回读函数每次短暂置 EDID_READ_EN，读完再清 0。
    HrxStepAddUpdate(Plan, 13u, HRX_BLOCK_CONTROLLER, HRX_CTRL_DMA_CONFIG11,
                     HRX_CTRL_EDID_CFG_MASK, HRX_CTRL_EDID_SLAVE_ADDR, "DMA_CONFIG11");
}

// 只有完整采样且每次都为低才判定 SDA 被持续拉住；采样失败不能据此触发复位。
static __inline int HrxDdcSdaHeldLow(const HRX_DDC_BUS *Bus)
{
    return Bus->Samples != 0u && Bus->SdaLow == Bus->Samples;
}

// =====================================================================================================================
// PHY 配置之前的 5V 判定（HRX-CAP-CTRL-PHY）：SCDC_CONFIG 的 bit0 表示信号源经插头第 18 脚
// 供 5V。两份 Linux 驱动在接上处理里（5V 去抖为有）把它置 1，拔出时清 0。本模块由
// HrxHwPhyConfigure 先按一次 5V 去抖决定是否执行：有 5V 才生成并执行含 POWERPROVIDED=1 的
// 步骤表；没有 5V 或没能采样时不写 PHY，也不在这里清 POWERPROVIDED。
// =====================================================================================================================
typedef struct {
    uint32_t Write;  // 1 = 写 POWERPROVIDED；0 = 5V 没能采样，不改
    uint32_t Value;  // 写入的位值（0 或 1）；Write 为 0 时为 0
    uint32_t Low;    // 10 个采样里的低电平个数（日志用）
} HRX_POWERPROVIDED_PLAN;

static __inline HRX_POWERPROVIDED_PLAN HrxPowerProvidedPlan(uint32_t Valid, const uint32_t *Samples)
{
    HRX_POWERPROVIDED_PLAN p;
    uint32_t i;

    p.Write = 0u;
    p.Value = 0u;
    p.Low = 0u;
    if (Valid == 0u) {
        return p;
    }
    for (i = 0u; i < HRX_FIVEV_SAMPLES; i++) {
        if (Samples[i] == 0u) {
            p.Low++;
        }
    }
    p.Write = 1u;
    p.Value = HrxFiveVDebounce(Samples) ? 1u : 0u;
    return p;
}

// =====================================================================================================================
// 写 EDID 之后的校验（HRX-CAP-CTRL-EDID）：带回调的纯函数，主机单测用模拟存储核对流程。
// =====================================================================================================================

// 每一遍读之前的等待时间。
// 开发板实测：写完之后紧接着的那一遍读从第 1 字节起，与写入的字节错开一位；再读一遍时从
// 第 0 字节起。以第一遍判定会把写对的存储判为不一致。因此，每遍读之前各等
// HRX_EDID_SETTLE_MS，以第二遍判定，第一遍只用于记录。
// 第一遍错开一位的原因未查明。候选只有两种：与上一次写的间隔过短（写序列里约 8 µs，
// hrxdiag edid read 至少 1 秒）；或此前没有经过一次读使能周期（EDID_READ_EN 0→1→0）[推断]。
#define HRX_EDID_SETTLE_MS 10u

// 一次读出的字节数，与写入的 EDID 长度相同（hrx_edid.h 的 HRX_EDID_SIZE 同为 256）。
// 本文件不依赖该头：主机单测与内核侧都单独包含本文件，校验所需的长度在这里自带。
#define HRX_EDID_VERIFY_SIZE 256u
// 每一遍记录的前导字节数（日志与单测显示）。
#define HRX_EDID_VERIFY_HEAD 8u
// 第二遍一致时 BadOffset 的取值。
#define HRX_EDID_VERIFY_BAD_NONE 0xFFFFFFFFu

// 读出的字节与期望字节的比较（写入后的校验与"存储核对"共用）：相等的个数、第一个不同的
// 偏移与两个值、读出的字节里不同取值的个数。不同取值只有 1 个，说明每次读都拿到同一个字节：
// 读位置没有前进或读数据没有更新（开发板实测：置 HPD、信号源读过之后，256 次读全是 0x71），
// 与"读位置错开"（读出的仍是 EDID 的字节，只是起点不同）、"一个字节写错"区分开。
typedef struct {
    uint32_t Equal;      // 相等的字节数
    uint32_t BadOffset;  // 第一个不同的偏移；全部相等时为 HRX_EDID_VERIFY_BAD_NONE
    uint8_t  Want;       // 该偏移的期望值（全部相等时为 0）
    uint8_t  Got;        // 该偏移的读数（全部相等时为 0）
    uint32_t Distinct;   // 读出的 Count 个字节里不同取值的个数（Count 为 0 时为 0）
} HRX_EDID_COMPARE;

// DDC 复位与前后核对的完整记录，内核硬件函数与诊断出参共用。
typedef struct {
    HRX_STEP_RESULT Reset;
    uint32_t BeforeBusStatus;
    uint32_t AfterBusStatus;
    HRX_DDC_BUS BeforeBus;
    HRX_DDC_BUS AfterBus;
    uint32_t BeforeReadStatus;
    uint32_t AfterReadStatus;
    HRX_EDID_COMPARE BeforeEdid;
    HRX_EDID_COMPARE AfterEdid;
    uint32_t PhyConfig;
    uint32_t I2cSlave;
    uint32_t DmaConfig;
    uint32_t Schmitt;
} HRX_DDC_RESET_RESULT;

// 存储核对的时刻（[HRX-CAP-CTRL] 的"存储核对与线电平"）：HPD 属性置位之前核对一次；
// 撤销之后先等 HRX_EDID_CHECK_REVOKE_EARLY_MS 核对一次，再等到 HRX_EDID_CHECK_REVOKE_LATE_MS
// 核对一次。前一次时信号源可能还在输出 TMDS，后一次时信号源已关掉输出——开发板实测：本板的
// 显示驱动看到 HPD 撤销之后约 120 ms 关掉第二个口的输出。两次的结果不同，说明读不出与信号源
// 是否在输出有关；两次一样坏，说明存储一侧停住了，与信号源当时的动作无关。
#define HRX_EDID_CHECK_REVOKE_EARLY_MS 10u
#define HRX_EDID_CHECK_REVOKE_LATE_MS  1000u

// Want 与 Got 至少 Count 个字节。
static __inline HRX_EDID_COMPARE HrxEdidCompare(const uint8_t *Want, const uint8_t *Got, uint32_t Count)
{
    HRX_EDID_COMPARE c;
    uint32_t seen[8] = { 0u };   // 256 个取值的位图
    uint32_t i;

    c.Equal = 0u;
    c.BadOffset = HRX_EDID_VERIFY_BAD_NONE;
    c.Want = 0u;
    c.Got = 0u;
    c.Distinct = 0u;
    for (i = 0u; i < Count; i++) {
        uint32_t word = (uint32_t)Got[i] >> 5;
        uint32_t bit = 1u << ((uint32_t)Got[i] & 31u);

        if ((seen[word] & bit) == 0u) {
            seen[word] |= bit;
            c.Distinct++;
        }
        if (Got[i] == Want[i]) {
            c.Equal++;
        } else if (c.BadOffset == HRX_EDID_VERIFY_BAD_NONE) {
            c.BadOffset = i;
            c.Want = Want[i];
            c.Got = Got[i];
        }
    }
    return c;
}

// 回调：等待 Ms 毫秒；读出 HRX_EDID_VERIFY_SIZE 个字节到 Out。Cookie 传给每个回调。
// 驱动侧：等待用上电步骤表已在用的延时，读出用 HrxHwEdidReadback（与 hrxdiag edid read
// 同一条读路径）。主机单测：等待只记下毫秒数，读出从模拟存储按指定起点取字节。
typedef struct {
    void (*Wait)(void *Cookie, uint32_t Ms);
    void (*Read)(void *Cookie, uint8_t *Out);
} HRX_EDID_VERIFY_CALLBACKS;

// 一遍读的记录：与写入字节相等的个数、读出的前 HRX_EDID_VERIFY_HEAD 个字节。
typedef struct {
    uint32_t Equal;
    uint8_t Head[HRX_EDID_VERIFY_HEAD];
} HRX_EDID_VERIFY_PASS;

// 校验结果：两遍各自的记录；第二遍是否全部相等；第二遍第一个不同的偏移与两个值
// （BadOffset 为 HRX_EDID_VERIFY_BAD_NONE 时 Wrote、Read 无意义）；第二遍读出的字节里不同
// 取值的个数（HrxEdidCompare 的 Distinct，不一致时写进 E 级日志）。
typedef struct {
    HRX_EDID_VERIFY_PASS Pass[2];
    uint32_t Match;
    uint32_t BadOffset;
    uint8_t Wrote;
    uint8_t Read;
    uint32_t Distinct;
} HRX_EDID_VERIFY_RESULT;

// 等待、读第一遍（只记录）、等待、读第二遍（以这一遍判定）。Expected 至少
// HRX_EDID_VERIFY_SIZE 个字节，是写入存储的那份 EDID。
static __inline void HrxVerifyEdidWrite(const uint8_t *Expected,
                                        const HRX_EDID_VERIFY_CALLBACKS *Cb, void *Cookie,
                                        HRX_EDID_VERIFY_RESULT *Out)
{
    uint8_t buf[HRX_EDID_VERIFY_SIZE] = { 0 };
    uint32_t pass;
    uint32_t i;

    Out->Match = 0u;
    Out->BadOffset = HRX_EDID_VERIFY_BAD_NONE;
    Out->Wrote = 0u;
    Out->Read = 0u;
    Out->Distinct = 0u;
    for (pass = 0u; pass < 2u; pass++) {
        HRX_EDID_COMPARE c;

        Cb->Wait(Cookie, HRX_EDID_SETTLE_MS);
        Cb->Read(Cookie, buf);
        c = HrxEdidCompare(Expected, buf, HRX_EDID_VERIFY_SIZE);
        Out->Pass[pass].Equal = c.Equal;
        for (i = 0u; i < HRX_EDID_VERIFY_HEAD; i++) {
            Out->Pass[pass].Head[i] = buf[i];
        }
        if (pass == 1u) {
            Out->Distinct = c.Distinct;
            if (c.Equal == HRX_EDID_VERIFY_SIZE) {
                Out->Match = 1u;
            } else {
                Out->BadOffset = c.BadOffset;
                Out->Wrote = c.Want;
                Out->Read = c.Got;
            }
        }
    }
}

// =====================================================================================================================
// 5V 有效后的子模块与 PHY 配置（HRX-CAP-CTRL-PHY）。步骤表由纯函数生成，执行器只经回调访问
// 寄存器与等待，主机单测用模拟寄存器运行同一份代码。正常配置是 41 步；每次上电后的第一次
// 配置在前面加 22 步中断关闭与清除，共 63 步。Linux 用 hdmi 中断报告的完成事件在这里改为
// 轮询状态位，因此不打开对应的中断屏蔽位。
// =====================================================================================================================

#define HRX_CTRL_PHY_STATUS              0x00C8u
#define HRX_CTRL_PHY_STATUS_PDDQ_ACK     0x00000001u
#define HRX_CTRL_PHY_STATUS_DISABLE_ACK  0x00000002u
#define HRX_CTRL_PHY_REFFREQ_SEL_MASK    0x00000E00u
#define HRX_CTRL_PHY_RXDATA_WIDTH        0x00008000u
#define HRX_CTRL_PHY_RESET               0x00000001u
#define HRX_CTRL_PHY_PDDQ                0x00000002u
#define HRX_CTRL_PHY_HDMI_DISABLE        0x00000100u
#define HRX_CTRL_PHY_TMDS_CLOCK_RATIO    0x00010000u
#define HRX_CTRL_PHYCREG_CONFIG0         0x00E0u
#define HRX_CTRL_PHYCREG_CONFIG1         0x00E4u
#define HRX_CTRL_PHYCREG_CONFIG2         0x00E8u
#define HRX_CTRL_PHYCREG_CONTROL         0x00F0u
#define HRX_CTRL_PHYCREG_STATUS          0x00F4u
#define HRX_CTRL_PHYCREG_READ            0x00000001u
#define HRX_CTRL_PHYCREG_WRITE           0x00000002u
#define HRX_CTRL_CMU_CONFIG0             0x0060u
#define HRX_CTRL_CMU_MARGIN_MASK         0x7FFF0E00u
#define HRX_CTRL_CMU_MARGIN_VALUE        0x00020200u
#define HRX_CTRL_DESCRAND_EN_CONTROL     0x0210u
#define HRX_CTRL_DEFRAMER_CONFIG0        0x0270u
#define HRX_CTRL_DEFRAMER_FILTER_MASK    0x00000103u
#define HRX_CTRL_CED_CONFIG              0x0760u
#define HRX_CTRL_CED_CONFIG_MASK         0x0F007FFFu
#define HRX_CTRL_CED_CONFIG_VALUE        0x0B000010u
#define HRX_CTRL_SCDC_REGBANK_STATUS1    0x058Cu
#define HRX_CTRL_SCDC_TMDS_RATIO         0x00000002u
#define HRX_CTRL_PHYCREG_WRITE_DONE      0x00000400u
#define HRX_SYS_GRF_SRAM_EXT_LD_DONE     0x00000002u
#define HRX_SYS_GRF_SRAM_INIT_DONE       0x00000400u
#define HRX_PHY_TIMER_LOCK_MS            20u
#define HRX_PHY_SRAM_INIT_MS             10u
#define HRX_PHY_REG_WRITE_MS             20u
#define HRX_PHY_PDDQ_ACK_MS              10u
#define HRX_PHY_DISABLE_ACK_MS           50u

// 步骤类型。WRITE_NR 用于两份 Linux 驱动只写不读的寄存器；PHY_WRITE 是一次完整的 PHY
// 间接写，包括清完成位、写地址与数据、启动写、轮询完成位、再清完成位。
#define HRX_PHY_OP_UPDATE       0u
#define HRX_PHY_OP_WRITE        1u
#define HRX_PHY_OP_WRITE_NR     2u
#define HRX_PHY_OP_CLEAR        3u
#define HRX_PHY_OP_DELAY_US     4u
#define HRX_PHY_OP_POLL         5u
#define HRX_PHY_OP_PHY_WRITE    6u
#define HRX_PHY_OP_TMDS_RATIO   7u

#define HRX_PHY_OP_MAX          64u
#define HRX_PHY_REGULAR_STEPS   41u
#define HRX_PHY_FIRST_STEPS     22u

typedef struct {
    uint32_t Kind;
    uint32_t Block;
    uint32_t Offset;   // PHY_WRITE 时是 PHY 地址，其余是映射块内偏移
    uint32_t Mask;     // UPDATE/WRITE 的回读核对位；POLL 的完成位
    uint32_t Value;    // 写入值或轮询期望值；DELAY_US 时是微秒数
    uint32_t WaitMs;   // POLL 与 PHY_WRITE 的最长等待时间
    const char *Name;
} HRX_PHY_OP;

typedef struct {
    HRX_PHY_OP Op[HRX_PHY_OP_MAX];
    uint32_t Count;
    uint32_t FirstCount;  // 本次表头包含的一次性中断初始化步数；未包含时为 0
} HRX_PHY_PLAN;

static __inline void HrxPhyAdd(HRX_PHY_PLAN *Plan, uint32_t Kind, uint32_t Block, uint32_t Offset,
                               uint32_t Mask, uint32_t Value, uint32_t WaitMs, const char *Name)
{
    HRX_PHY_OP *o = &Plan->Op[Plan->Count];

    o->Kind = Kind;
    o->Block = Block;
    o->Offset = Offset;
    o->Mask = Mask;
    o->Value = Value;
    o->WaitMs = WaitMs;
    o->Name = Name;
    Plan->Count++;
}

// RefHz 为 0 时使用两份 Linux 驱动的常数。First 非 0 时先写十组屏蔽并清十二组状态；
// 厂商还关闭 HDCP/HDCP_1 两组屏蔽，本模块不使用这两路中断，按主线的十组执行。
static __inline void HrxBuildPhyPlan(int First, uint32_t RefHz, HRX_PHY_PLAN *Plan)
{
    static const uint16_t masks[10] = {
        0x5014u, 0x5024u, 0x5034u, 0x5044u, 0x5054u,
        0x5084u, 0x5094u, 0x50A4u, 0x50C4u, 0x5104u,
    };
    static const uint16_t clears[12] = {
        0x5018u, 0x5028u, 0x5038u, 0x5048u, 0x5058u, 0x5088u,
        0x5098u, 0x50A8u, 0x50C8u, 0x50D8u, 0x50E8u, 0x5108u,
    };
    static const uint16_t phyAddr[15] = {
        0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu,
        0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu, 0x004Fu,
        0x20E9u, 0x20EAu, 0x20EBu, 0x20FBu, 0x20FCu,
    };
    static const uint16_t phyValue[15] = {
        2u, 3u, 2u, 2u, 3u, 2u, 0u, 1u, 0u, 0u,
        0x52DAu, 0x43CDu, 0x35B3u, 0x2799u, 0x1B65u,
    };
    uint32_t i;

    Plan->Count = 0u;
    Plan->FirstCount = 0u;
    if (First) {
        for (i = 0u; i < 10u; i++) {
            HrxPhyAdd(Plan, HRX_PHY_OP_WRITE, HRX_BLOCK_CONTROLLER, masks[i], 0xFFFFFFFFu, 0u, 0u,
                      "interrupt mask");
        }
        for (i = 0u; i < 12u; i++) {
            HrxPhyAdd(Plan, HRX_PHY_OP_CLEAR, HRX_BLOCK_CONTROLLER, clears[i], 0u, 0xFFFFFFFFu, 0u,
                      "interrupt clear");
        }
        Plan->FirstCount = Plan->Count;
    }

    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_HDCP2_CONFIG,
              HRX_CTRL_HDCP2_SWITCH_MASK, HRX_CTRL_HDCP2_SWITCH_VALUE, 0u, "HDCP2_CONFIG");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_I2C_SLAVE_CONFIG1,
              HRX_CTRL_I2C_SDA_HOLD_MASK, HRX_CTRL_I2C_SDA_HOLD_VALUE, 0u, "I2C_SLAVE_CONFIG1");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_SCDC_REGBANK_CONFIG0,
              HRX_CTRL_SCDC_SINKVER_MASK, HRX_CTRL_SCDC_SINKVER, 0u, "SCDC_REGBANK_CONFIG0");
    HrxPhyAdd(Plan, HRX_PHY_OP_CLEAR, HRX_BLOCK_CONTROLLER, HRX_CTRL_MAINUNIT_0_INT_CLEAR,
              0u, 0xFFFFFFFFu, 0u, "MAINUNIT_0_INT_CLEAR");
    HrxPhyAdd(Plan, HRX_PHY_OP_WRITE_NR, HRX_BLOCK_CONTROLLER, HRX_CTRL_GLOBAL_TIMER_REF_BASE,
              0u, (RefHz != 0u) ? RefHz : HRX_CTRL_IREF_CLK_HZ, 0u, "GLOBAL_TIMER_REF_BASE");
    HrxPhyAdd(Plan, HRX_PHY_OP_POLL, HRX_BLOCK_CONTROLLER, HRX_CTRL_MAINUNIT_0_INT_STATUS,
              HRX_CTRL_TIMER_BASE_LOCKED_MASK, HRX_CTRL_TIMER_BASE_LOCKED_MASK, HRX_PHY_TIMER_LOCK_MS,
              "TIMER_BASE_LOCKED");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_CMU_CONFIG0,
              HRX_CTRL_CMU_MARGIN_MASK, HRX_CTRL_CMU_MARGIN_VALUE, 0u, "CMU_CONFIG0");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_DESCRAND_EN_CONTROL,
              0x3u, 0x1u, 0u, "DESCRAND_EN_CONTROL");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_CED_CONFIG,
              HRX_CTRL_CED_CONFIG_MASK, HRX_CTRL_CED_CONFIG_VALUE, 0u, "CED_CONFIG");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_DEFRAMER_CONFIG0,
              HRX_CTRL_DEFRAMER_FILTER_MASK, HRX_CTRL_DEFRAMER_FILTER_MASK, 0u, "DEFRAMER_CONFIG0");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_SCDC_CONFIG,
              HRX_CTRL_POWERPROVIDED_MASK, HRX_CTRL_POWERPROVIDED_MASK, 0u, "POWERPROVIDED");

    HrxPhyAdd(Plan, HRX_PHY_OP_CLEAR, HRX_BLOCK_CONTROLLER, HRX_CTRL_SCDC_INT_CLEAR,
              0u, 0xFFFFFFFFu, 0u, "SCDC_INT_CLEAR");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_REFFREQ_SEL_MASK, 0u, 0u, "PHY_CONFIG REFFREQ_SEL");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_RXDATA_WIDTH, HRX_CTRL_PHY_RXDATA_WIDTH, 0u, "PHY_CONFIG RXDATA_WIDTH");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_RESET, HRX_CTRL_PHY_RESET, 0u, "PHY_CONFIG PHY_RESET set");
    HrxPhyAdd(Plan, HRX_PHY_OP_DELAY_US, 0u, 0u, 0u, 100u, 0u, "PHY_RESET high");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_RESET, 0u, 0u, "PHY_CONFIG PHY_RESET clear");
    HrxPhyAdd(Plan, HRX_PHY_OP_DELAY_US, 0u, 0u, 0u, 100u, 0u, "PHY_RESET low");
    HrxPhyAdd(Plan, HRX_PHY_OP_WRITE_NR, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHYCREG_CONFIG0,
              0u, 0x3u, 0u, "PHYCREG_CONFIG0");
    HrxPhyAdd(Plan, HRX_PHY_OP_POLL, HRX_BLOCK_SYS_GRF, HrxSnapRegs[HRX_SNAP_SYS_GRF_384].Offset,
              HRX_SYS_GRF_SRAM_INIT_DONE, HRX_SYS_GRF_SRAM_INIT_DONE, HRX_PHY_SRAM_INIT_MS,
              "HDMIRXPHY_SRAM_INIT_DONE");
    HrxPhyAdd(Plan, HRX_PHY_OP_WRITE, HRX_BLOCK_SYS_GRF, HrxSnapRegs[HRX_SNAP_SYS_GRF_304].Offset,
              HRX_SYS_GRF_SRAM_EXT_LD_DONE,
              (HRX_SYS_GRF_SRAM_EXT_LD_DONE << 16) | HRX_SYS_GRF_SRAM_EXT_LD_DONE, 0u,
              "SYS_GRF_SOC_CON1");
    for (i = 0u; i < 15u; i++) {
        HrxPhyAdd(Plan, HRX_PHY_OP_PHY_WRITE, HRX_BLOCK_CONTROLLER, phyAddr[i], 0u, phyValue[i],
                  HRX_PHY_REG_WRITE_MS, "PHY register write");
    }
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_PDDQ, 0u, 0u, "PHY_CONFIG PHY_PDDQ clear");
    HrxPhyAdd(Plan, HRX_PHY_OP_POLL, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_STATUS,
              HRX_CTRL_PHY_STATUS_PDDQ_ACK, 0u, HRX_PHY_PDDQ_ACK_MS, "PDDQ_ACK");
    HrxPhyAdd(Plan, HRX_PHY_OP_UPDATE, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_HDMI_DISABLE, 0u, 0u, "PHY_CONFIG HDMI_DISABLE clear");
    HrxPhyAdd(Plan, HRX_PHY_OP_POLL, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_STATUS,
              HRX_CTRL_PHY_STATUS_DISABLE_ACK, 0u, HRX_PHY_DISABLE_ACK_MS, "HDMI_DISABLE_ACK");
    HrxPhyAdd(Plan, HRX_PHY_OP_TMDS_RATIO, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG,
              HRX_CTRL_PHY_TMDS_CLOCK_RATIO, 0u, 0u, "TMDS_CLOCK_RATIO");
}

// 每一步的执行结果。Status：0 成功，1 轮询超时，2 写后回读不符。Extra 按类型保存写前
// 原值、清状态前的读数或 PHYCREG_STATUS；WaitMs 是实际等待的毫秒数。
#define HRX_PHY_STEP_OK         0u
#define HRX_PHY_STEP_TIMEOUT    1u
#define HRX_PHY_STEP_READBACK   2u

typedef struct {
    uint32_t Status;
    uint32_t Written;
    uint32_t Read;
    uint32_t Extra;
    uint32_t WaitMs;
} HRX_PHY_STEP_RESULT;

typedef struct {
    uint32_t DoneSteps;
    uint32_t FailedNum;     // 表中的顺序号，从 1 起；全部成功为 0
    uint32_t FailedOffset;
    uint32_t Expected;
    uint32_t Read;
    uint32_t FinalPhyConfig;
    uint32_t FinalSramStatus;
    uint32_t ElapsedMs;     // 执行整表的实际用时；Now100ns 为 NULL 时为 0
    HRX_PHY_STEP_RESULT Step[HRX_PHY_OP_MAX];
} HRX_PHY_RESULT;

typedef struct {
    uint32_t (*Read)(void *Cookie, uint32_t Block, uint32_t Offset);
    void (*Write)(void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value);
    void (*WaitMs)(void *Cookie, uint32_t Ms);
    void (*WaitUs)(void *Cookie, uint32_t Us);
    void (*BeforeStep)(void *Cookie, uint32_t Num);
    void (*AfterStep)(void *Cookie, uint32_t Num, const HRX_PHY_OP *Op, const HRX_PHY_STEP_RESULT *Result);
    uint64_t (*Now100ns)(void *Cookie);  // 与 GPU 日志相同的 KeQueryInterruptTimePrecise 计时
    void (*BeforeWaitMs)(void *Cookie);  // 每次 1 ms 轮询等待之前处理已到期的分时采样
} HRX_PHY_CALLBACKS;

static __inline int HrxPhyPoll(const HRX_PHY_OP *Op, const HRX_PHY_CALLBACKS *Cb, void *Cookie,
                               HRX_PHY_STEP_RESULT *Result)
{
    uint32_t ms = 0u;

    Result->Read = Cb->Read(Cookie, Op->Block, Op->Offset);
    while ((Result->Read & Op->Mask) != (Op->Value & Op->Mask) && ms < Op->WaitMs) {
        if (Cb->BeforeWaitMs != NULL) {
            Cb->BeforeWaitMs(Cookie);
        }
        Cb->WaitMs(Cookie, 1u);
        ms++;
        Result->Read = Cb->Read(Cookie, Op->Block, Op->Offset);
    }
    Result->WaitMs = ms;
    return (Result->Read & Op->Mask) == (Op->Value & Op->Mask);
}

static __inline void HrxPhyIndirectWrite(const HRX_PHY_OP *Op, const HRX_PHY_CALLBACKS *Cb, void *Cookie,
                                         HRX_PHY_STEP_RESULT *Result)
{
    HRX_PHY_OP poll;

    poll.Kind = HRX_PHY_OP_POLL;
    poll.Block = HRX_BLOCK_CONTROLLER;
    poll.Offset = HRX_CTRL_MAINUNIT_2_INT_STATUS;
    poll.Mask = HRX_CTRL_PHYCREG_WRITE_DONE;
    poll.Value = HRX_CTRL_PHYCREG_WRITE_DONE;
    poll.WaitMs = Op->WaitMs;
    poll.Name = "PHYCREG_CR_WRITE_DONE";
    Result->Extra = Cb->Read(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_MAINUNIT_2_INT_STATUS);
    Cb->Write(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_MAINUNIT_2_INT_CLEAR, 0xFFFFFFFFu);
    Cb->Write(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHYCREG_CONFIG1, Op->Offset);
    Cb->Write(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHYCREG_CONFIG2, Op->Value);
    Cb->Write(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHYCREG_CONTROL, HRX_CTRL_PHYCREG_WRITE);
    Result->Written = Op->Value;
    if (!HrxPhyPoll(&poll, Cb, Cookie, Result)) {
        Result->Status = HRX_PHY_STEP_TIMEOUT;
    }
    Cb->Write(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_MAINUNIT_2_INT_CLEAR, 0xFFFFFFFFu);
    if (Result->Status == HRX_PHY_STEP_OK) {
        Result->Extra = Cb->Read(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHYCREG_STATUS);
    }
}

static __inline void HrxRunPhyPlan(const HRX_PHY_PLAN *Plan, const HRX_PHY_CALLBACKS *Cb, void *Cookie,
                                   HRX_PHY_RESULT *Out)
{
    uint32_t i;
    uint64_t start = (Cb->Now100ns != NULL) ? Cb->Now100ns(Cookie) : 0u;

    Out->DoneSteps = 0u;
    Out->FailedNum = 0u;
    Out->FailedOffset = 0u;
    Out->Expected = 0u;
    Out->Read = 0u;
    Out->ElapsedMs = 0u;
    for (i = 0u; i < Plan->Count; i++) {
        const HRX_PHY_OP *op = &Plan->Op[i];
        HRX_PHY_STEP_RESULT *r = &Out->Step[i];
        uint32_t old = 0u;
        uint32_t expected = op->Value & op->Mask;

        r->Status = HRX_PHY_STEP_OK;
        r->Written = 0u;
        r->Read = 0u;
        r->Extra = 0u;
        r->WaitMs = 0u;
        if (Cb->BeforeStep != NULL) {
            Cb->BeforeStep(Cookie, i + 1u);
        }
        if (op->Kind == HRX_PHY_OP_UPDATE) {
            old = Cb->Read(Cookie, op->Block, op->Offset);
            r->Written = HrxCtrlUpdateValue(old, op->Mask, op->Value);
            Cb->Write(Cookie, op->Block, op->Offset, r->Written);
            r->Read = Cb->Read(Cookie, op->Block, op->Offset);
            r->Extra = old;
            if ((r->Read & op->Mask) != expected) {
                r->Status = HRX_PHY_STEP_READBACK;
            }
        } else if (op->Kind == HRX_PHY_OP_WRITE) {
            r->Written = op->Value;
            Cb->Write(Cookie, op->Block, op->Offset, op->Value);
            r->Read = Cb->Read(Cookie, op->Block, op->Offset);
            if ((r->Read & op->Mask) != expected) {
                r->Status = HRX_PHY_STEP_READBACK;
            }
        } else if (op->Kind == HRX_PHY_OP_WRITE_NR) {
            r->Written = op->Value;
            Cb->Write(Cookie, op->Block, op->Offset, op->Value);
        } else if (op->Kind == HRX_PHY_OP_CLEAR) {
            r->Extra = Cb->Read(Cookie, op->Block, op->Offset - HRX_CTRL_INT_STATUS_FROM_CLEAR);
            r->Written = op->Value;
            Cb->Write(Cookie, op->Block, op->Offset, op->Value);
            r->Read = Cb->Read(Cookie, op->Block, op->Offset - HRX_CTRL_INT_STATUS_FROM_CLEAR);
        } else if (op->Kind == HRX_PHY_OP_DELAY_US) {
            Cb->WaitUs(Cookie, op->Value);
            r->Written = op->Value;
        } else if (op->Kind == HRX_PHY_OP_POLL) {
            if (!HrxPhyPoll(op, Cb, Cookie, r)) {
                r->Status = HRX_PHY_STEP_TIMEOUT;
            }
        } else if (op->Kind == HRX_PHY_OP_PHY_WRITE) {
            HrxPhyIndirectWrite(op, Cb, Cookie, r);
            expected = HRX_CTRL_PHYCREG_WRITE_DONE;
        } else {
            uint32_t scdc = Cb->Read(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_SCDC_REGBANK_STATUS1);
            uint32_t ratio = (scdc & HRX_CTRL_SCDC_TMDS_RATIO) ? HRX_CTRL_PHY_TMDS_CLOCK_RATIO : 0u;

            old = Cb->Read(Cookie, op->Block, op->Offset);
            r->Written = HrxCtrlUpdateValue(old, op->Mask, ratio);
            Cb->Write(Cookie, op->Block, op->Offset, r->Written);
            r->Read = Cb->Read(Cookie, op->Block, op->Offset);
            r->Extra = scdc;
            expected = ratio;
            if ((r->Read & op->Mask) != expected) {
                r->Status = HRX_PHY_STEP_READBACK;
            }
        }
        if (Cb->AfterStep != NULL) {
            Cb->AfterStep(Cookie, i + 1u, op, r);
        }
        if (r->Status != HRX_PHY_STEP_OK) {
            Out->FailedNum = i + 1u;
            Out->FailedOffset = op->Offset;
            Out->Expected = expected;
            Out->Read = r->Read;
            break;
        }
        Out->DoneSteps++;
    }
    Out->FinalPhyConfig = Cb->Read(Cookie, HRX_BLOCK_CONTROLLER, HRX_CTRL_PHY_CONFIG);
    Out->FinalSramStatus = Cb->Read(Cookie, HRX_BLOCK_SYS_GRF, HrxSnapRegs[HRX_SNAP_SYS_GRF_384].Offset);
    if (Cb->Now100ns != NULL) {
        Out->ElapsedMs = (uint32_t)((Cb->Now100ns(Cookie) - start) / 10000u);
    }
}

// HPD 置位后的 DDC 分时采样时刻（毫秒）。每一项目标时刻相对同一次 HPD 置位；PHY 的每一步与
// 每次轮询等待之前检查到期项。超过目标时刻的项立即采样，日志同时写目标与实际经过的毫秒数。
#define HRX_HPD_DDC_SAMPLE_COUNT 6u
static const uint32_t HrxHpdDdcSampleMs[HRX_HPD_DDC_SAMPLE_COUNT] = {
    50u, 150u, 300u, 600u, 1200u, 2500u,
};

static __inline uint64_t HrxHpdDdcElapsedMs(uint64_t Start100ns, uint64_t Now100ns)
{
    return (Now100ns >= Start100ns) ? ((Now100ns - Start100ns) / 10000u) : 0u;
}

static __inline int HrxHpdDdcSampleDue(uint32_t Index, uint64_t ElapsedMs)
{
    return Index < HRX_HPD_DDC_SAMPLE_COUNT && ElapsedMs >= HrxHpdDdcSampleMs[Index];
}

static __inline uint32_t HrxHpdDdcRemainingMs(uint32_t TargetMs, uint32_t ElapsedMs)
{
    return (ElapsedMs < TargetMs) ? (TargetMs - ElapsedMs) : 0u;
}

// ---- 信号描述：锁定条件、时序与色彩格式（HRX-CAP-CTRL-SIG）----
// 纯函数：输入是接收控制器的一次原始读数（HRX_SIGNAL_RAW），输出是信号描述（HRX_SIGNAL）。
// 字段与判定的依据见 [HRX-CAP-CTRL-SIG] 的"信号状态机"
// 一节的"时序与色彩格式"一段；每个字段的算法依据写在各函数的注释里。

// 色彩格式（DMA_STATUS11[2:0]）：0 RGB、1 4:2:2、2 4:4:4、3 4:2:0。
#define HRX_COLOR_FMT_RGB 0u
#define HRX_COLOR_FMT_422 1u
#define HRX_COLOR_FMT_444 2u
#define HRX_COLOR_FMT_420 3u

// 量化范围：0 缺省、1 有限、2 全范围（AVI 信息帧里两个量化范围字段的取值）。
#define HRX_RANGE_DEFAULT 0u
#define HRX_RANGE_LIMITED 1u
#define HRX_RANGE_FULL    2u

// 色度标准。BT.2020 只在 YCbCr 输入、AVI 写 C = 3 且 EC 为 5 或 6 时取（见 HrxSignalDecode）；转换只有
// BT.601 与 BT.709 两套系数，YCbCr 的 BT.2020 判为不支持（HRX_UNSUPPORTED_COLORIMETRY）。
#define HRX_CHROMA_BT601  0u
#define HRX_CHROMA_BT709  1u
#define HRX_CHROMA_BT2020 2u

// EOTF（DRM 信息帧 PB1 的 [2:0]）：0 SDR 伽马、1 HDR 伽马、2 SMPTE ST 2084（PQ）、3 BT.2100 HLG
// [参考: ext-src/linux-drm-modes/hdmi.h]。没有 DRM 信息帧或 DVI 模式时取 0。
#define HRX_EOTF_SDR 0u
#define HRX_EOTF_HDR 1u
#define HRX_EOTF_PQ  2u
#define HRX_EOTF_HLG 3u

// 三种信息帧的类型码、版本与长度：版本与长度两者都符才按该信息帧解码（Linux 的三个 unpack 函数
// 要求的值）[参考: ext-src/linux-drm-modes/hdmi.h]
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1570-1573][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1677-1680]
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1863-1866]。
// AVI 版本 3、4 的字节布局要 CTA-861-G/H 第 6.4 节原文，本机未查到；这两个版本记下版本与长度，
// 字段不解码，按 AVI 缺失取缺省值。
#define HRX_AVIIF_TYPE    0x82u
#define HRX_AVIIF_VERSION 2u
#define HRX_AVIIF_LENGTH  13u
#define HRX_AUDIF_VERSION 1u
#define HRX_AUDIF_LENGTH  10u
#define HRX_DRMIF_VERSION 1u
#define HRX_DRMIF_LENGTH  26u

// 一次原始读数：三个锁定条件的寄存器、时序与色彩格式的寄存器、AVI 信息帧的包寄存器，
// SCDC 的 1/40 时钟比，以及信号源属性的只读寄存器（AVI 包体其余部分、Audio 与 DRM 信息帧、HDCP、
// 字符误码计数与解扰状态）。前 14 个字段的次序沿用最初的定义，诊断出参与调试转储按这个次序写。
// 读的次序（hrx_hw.c 的 HrxHwSignalRawRead）：每种信息帧先读 PH2_1 再读包体，包体的内容才更新
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:848-854]；
// AVI 的包体按 PB3_0、PB7_4、PB11_8……PB27_24 连续读，与主线驱动一致
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1066-1083]。
typedef struct {
    uint32_t MainUnitStatus;      // 0x0150：bit1 TMDS 数据稳定
    uint32_t DmaStatus10;         // 0x4454：bit3 DMA 一侧已锁定
    uint32_t CmuStatus;           // 0x007C：bit4 TMDS 时钟已锁定
    uint32_t CmuTmdsQpClkFreq;    // 0x0084：TMDS 时钟频率，单位 4 kHz
    uint32_t DmaStatus2;          // 0x4434：有效宽、有效高
    uint32_t DmaStatus3;          // 0x4438：行总长、场总长
    uint32_t DmaStatus4;          // 0x443C：行同步宽、场同步宽
    uint32_t DmaStatus5;          // 0x4440：行后沿、场后沿
    uint32_t DmaStatus11;         // 0x4458：扫描类型、位深、色彩格式
    uint32_t DeframerStatus;      // 0x027C：[6:4] 为 0 是 DVI 模式
    uint32_t AviPh2_1;            // 0x1200：版本、长度
    uint32_t AviPb3_0;            // 0x1204：PB0（校验和）～PB3
    uint32_t AviPb7_4;            // 0x1208：PB4（VIC）～PB7
    uint32_t ScdcRegbankStatus1;  // 0x058C：bit1 号源经 SCDC 设置的 1/40 时钟比
    uint32_t AviPb11_8;           // 0x120C：PB8～PB11
    uint32_t AviPb15_12;          // 0x1210：PB12～PB15
    uint32_t AviPb19_16;          // 0x1214：PB16～PB19
    uint32_t AviPb23_20;          // 0x1218：PB20～PB23
    uint32_t AviPb27_24;          // 0x121C：PB24～PB27
    uint32_t AudPh2_1;            // 0x1240：Audio 信息帧的版本、长度
    uint32_t AudPb3_0;            // 0x1244：PB0（校验和）～PB3
    uint32_t AudPb7_4;            // 0x1248：PB4～PB7
    uint32_t DrmPh2_1;            // 0x12A0：DRM 信息帧的版本、长度
    uint32_t DrmPb3_0;            // 0x12A4：PB0（校验和）～PB3
    uint32_t Hdcp14Status;        // 0x02B8：HDCP 1.4 认证状态机与解密
    uint32_t Hdcp2Status;         // 0x02F4：HDCP 2 的选择与解密
    uint32_t HdcpIntStatus;       // 0x50D0：HDCP 中断状态（复位以来置过的位）
    uint32_t CedDynStatus1;       // 0x0770：字符误码计数，通道 0 与通道 1
    uint32_t CedDynStatus2;       // 0x0774：字符误码计数，通道 2
    uint32_t DescrandStatus;      // 0x0218：bit4 检测到加扰、bit0 解扰器已同步
} HRX_SIGNAL_RAW;

#define HRX_SIGNAL_RAW_WORDS 30u  // HRX_SIGNAL_RAW 的字数

// 信号描述。字段按 [HRX-CAP] 的"共用的数据结构"一节里信号描述那一行：
// 是否锁定；宽、高、隔行；像素时钟、帧率（分子与分母）；色彩格式、位深、量化范围、
// 色度标准、VIC；DVI 或 HDMI；TMDS 1/40 时钟比；音频（有无、采样率）；代号；EOTF 与 AVI 的版本。
// 行与场的总长、同步宽、前沿、后沿是 [HRX-CAP-CTRL] 的"时序与色彩格式"要求描述里带的，
// 帧写入与缓冲按它们算缓冲的大小，诊断输出也要逐项打印。
// 音频的两项由输入音频模块填（本次的原始读数不含 ACR 包寄存器）；代号由信号线程在
// 每次变化时加 1。
typedef struct {
    uint32_t Locked;          // 是否锁定：三个锁定条件同时满足
    uint32_t Width;           // 有效宽
    uint32_t Height;          // 有效高（隔行时是帧高，即场高乘 2）
    uint32_t Interlaced;      // 1 = 隔行，0 = 逐行
    uint32_t HTotal;          // 行总长
    uint32_t VTotal;          // 场总长
    uint32_t HSync;           // 行同步宽
    uint32_t VSync;           // 场同步宽
    uint32_t HFrontPorch;     // 行前沿
    uint32_t VFrontPorch;     // 场前沿
    uint32_t HBackPorch;      // 行后沿
    uint32_t VBackPorch;      // 场后沿
    uint64_t PixelClock;      // 像素时钟（Hz）
    uint64_t FrameNum;        // 帧率分子
    uint64_t FrameDen;        // 帧率分母
    uint32_t ColorFormat;     // 色彩格式（HRX_COLOR_FMT_*）
    uint32_t BitDepth;        // 位深：24、30、36、48
    uint32_t QuantRange;      // 量化范围（HRX_RANGE_*）
    uint32_t ChromaStandard;  // 色度标准（HRX_CHROMA_*）
    uint32_t Vic;             // VIC
    uint32_t DviMode;         // 1 = DVI，0 = HDMI
    uint32_t TmdsRatio40;     // 1 = TMDS 1/40 时钟比，0 = 1/1
    uint32_t AudioPresent;    // 音频有无
    uint32_t AudioSampleRate; // 音频采样率（Hz）
    uint32_t Generation;      // 代号：每次变化加 1
    uint32_t Eotf;            // EOTF（HRX_EOTF_*）：DRM 信息帧缺失或 DVI 模式时为 SDR
    uint32_t AviVersion;      // AVI 信息帧的版本（PH2_1 的 [7:0]）：0 为没有收到；只有 2 时解码字段
} HRX_SIGNAL;

// 三个锁定条件的判定结果。
typedef struct {
    uint32_t TmdsValidStable; // MAINUNIT_STATUS bit1：TMDS 数据稳定
    uint32_t DmaLock;         // DMA_STATUS10 bit3：DMA 一侧已锁定
    uint32_t TmdsClockLocked; // CMU_STATUS bit4：TMDS 时钟已锁定
    uint32_t All;             // 三项同时为 1
} HRX_LOCK_CONDITION;

// 三个锁定条件的判定：MAINUNIT_STATUS bit1、DMA_STATUS10 bit3、CMU_STATUS bit4 同时为 1
// 才算锁定（registers.md"等待锁定与时序识别"第 1 条）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2154-2163]。
static __inline void HrxSignalLockCondition(const HRX_SIGNAL_RAW *Raw, HRX_LOCK_CONDITION *Out)
{
    Out->TmdsValidStable = (Raw->MainUnitStatus & HRX_CTRL_TMDSVALID_STABLE_MASK) ? 1u : 0u;
    Out->DmaLock = (Raw->DmaStatus10 & HRX_CTRL_HDMIRX_LOCK_MASK) ? 1u : 0u;
    Out->TmdsClockLocked = (Raw->CmuStatus & HRX_CTRL_TMDSQPCLK_LOCKED_MASK) ? 1u : 0u;
    Out->All = (Out->TmdsValidStable && Out->DmaLock && Out->TmdsClockLocked) ? 1u : 0u;
}

// 最大公约数：帧率的分子分母约分时用。
static __inline uint64_t HrxGcd64(uint64_t A, uint64_t B)
{
    while (B != 0ull) {
        uint64_t T = A % B;
        A = B;
        B = T;
    }
    return A;
}

// AVI 信息帧的第 N 个包体字节 PBn（N 为 0～27；PB0 是校验和）：PB3_0、PB7_4、PB11_8……PB27_24 七个字
// 按字节次序排开。N 超出范围时返回 0。
static __inline uint32_t HrxAviPb(const HRX_SIGNAL_RAW *Raw, uint32_t N)
{
    uint32_t word;

    switch (N / 4u) {
    case 0u: word = Raw->AviPb3_0; break;
    case 1u: word = Raw->AviPb7_4; break;
    case 2u: word = Raw->AviPb11_8; break;
    case 3u: word = Raw->AviPb15_12; break;
    case 4u: word = Raw->AviPb19_16; break;
    case 5u: word = Raw->AviPb23_20; break;
    case 6u: word = Raw->AviPb27_24; break;
    default: return 0u;
    }
    return (word >> (8u * (N % 4u))) & 0xFFu;
}

// AVI 信息帧的校验和：类型码 0x82、版本、长度与 PB0～PB<长度> 逐字节相加，取模 256；结果为 0 是正确
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:35-45][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1578-1579]。
// 长度超过 27 时只加到 PB27（包寄存器只有 PB0～PB27）。
static __inline uint32_t HrxAviChecksum(const HRX_SIGNAL_RAW *Raw)
{
    uint32_t len = (Raw->AviPh2_1 & HRX_CTRL_AVIIF_LENGTH_MASK) >> 8;
    uint32_t sum = HRX_AVIIF_TYPE + (Raw->AviPh2_1 & 0xFFu) + len;
    uint32_t i;

    if (len > 27u) {
        len = 27u;
    }
    for (i = 0u; i <= len; i++) {
        sum += HrxAviPb(Raw, i);
    }
    return sum & 0xFFu;
}

// AVI 信息帧能否按版本 2 解码：版本为 2、长度为 13、校验和为 0，且不是 DVI 模式（DVI 没有信息帧，包寄存器
// 里是之前的内容）。三项都对才用它的字段；校验和不对时与主线驱动一样不用这一份
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1085-1098]。
static __inline uint32_t HrxAviUsable(const HRX_SIGNAL_RAW *Raw)
{
    if ((Raw->DeframerStatus & HRX_CTRL_DEFRAMER_OPMODE_MASK) == 0u) {
        return 0u;
    }
    if ((Raw->AviPh2_1 & HRX_CTRL_AVIIF_VERSION_MASK) != HRX_AVIIF_VERSION ||
        ((Raw->AviPh2_1 & HRX_CTRL_AVIIF_LENGTH_MASK) >> 8) != HRX_AVIIF_LENGTH) {
        return 0u;
    }
    return (HrxAviChecksum(Raw) == 0u) ? 1u : 0u;
}

// 色度标准。RGB 输入按高判定（小于 720 为 BT.601，否则为 BT.709）：这时它只决定转成 YCbCr 输出时用哪套
// 系数，本项目自定的规则，见 [HRX-CAP-CTRL] 的"时序与色彩格式"一节。YCbCr 输入按 AVI 的 C 与 EC 取：
// C = 1 为 BT.601、C = 2 为 BT.709；C = 3 时看 EC：0 xvYCC601、2 sYCC601、3 opYCC601 为 BT.601，1 xvYCC709
// 为 BT.709，5 BT.2020 恒定亮度与 6 BT.2020 为 BT.2020；C = 0（无数据）、EC 为 4（opRGB，只用于 RGB）或 7
// （保留）、AVI 不能用时按高取缺省值
// [参考: ext-src/linux-drm-modes/hdmi.h]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:843-878]。
// 厂商驱动在 C = 0 时取 BT.709；本模块照普查定下的口径，C = 0 与 AVI 缺失同样按高取缺省值。
static __inline uint32_t HrxSignalChroma(uint32_t Format, uint32_t Height, uint32_t AviOk, uint32_t C, uint32_t Ec)
{
    uint32_t byHeight = (Height < 720u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;

    if (Format == HRX_COLOR_FMT_RGB || AviOk == 0u) {
        return byHeight;
    }
    switch (C) {
    case 1u: return HRX_CHROMA_BT601;
    case 2u: return HRX_CHROMA_BT709;
    case 3u:
        switch (Ec) {
        case 0u: case 2u: case 3u: return HRX_CHROMA_BT601;
        case 1u: return HRX_CHROMA_BT709;
        case 5u: case 6u: return HRX_CHROMA_BT2020;
        default: return byHeight;
        }
    default:
        return byHeight;
    }
}

// 由原始读数算信号描述。逐字段的依据：
// - 有效宽高、行与场的总长、同步宽与后沿取自 DMA_STATUS2～DMA_STATUS5；前沿 = 总长 −
//   有效 − 同步 − 后沿；4:2:0 时行总长、行同步与行后沿乘 2（原始寄存器在 4:2:0 下记的是
//   字符单位，乘 2 换回亮度样本单位；有效宽不乘 2）
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:280-303]
// - 像素时钟 = TMDS 时钟（CMU_TMDSQPCLK_FREQ × 4000 Hz）× 24 ÷ 位深；4:2:0 时再乘 2
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:458-466]
// - 帧率 = 像素时钟 ÷（行总长 × 场总长），以分子分母表示并约分；隔行时高乘 2
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:305-331]
// - 色彩格式与位深取自 DMA_STATUS11；位深编码 4、5、6、7 分别是 24、30、36、48 位，其余按 24 位
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:391-421]
// - DVI 模式由 DEFRAMER_STATUS[6:4] 为 0 判定
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:454-455]
// - 量化范围取自 AVI 信息帧：RGB 用 PB3 的 [3:2]（Q）、YCbCr 用 PB5 的 [7:6]（YQ）；
//   AVI 信息帧不能用（缺失、版本或长度不符、校验和不对，见 HrxAviUsable）或为缺省值时，RGB 按 VIC
//   决定（VIC 为 1 或 0 时全范围，其余有限范围），YCbCr 一律有限范围；DVI 模式没有 AVI 信息帧，
//   RGB 按全范围
//   [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:901-947]
// - 色度标准见 HrxSignalChroma：RGB 按高，YCbCr 按 AVI 的 C 与 EC
// - EOTF 取自 DRM 信息帧 PB1 的 [2:0]（版本 1、长度 26 时；DVI 模式或没有时为 SDR）
//   [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:745-747]
//   [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1816]
// - TMDS 1/40 时钟比取自 SCDC_REGBANK_STATUS1 bit1
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h 的 214～215 行]
// 音频的两项与代号不由本函数填（见 HRX_SIGNAL 的注释）。
// 与厂商驱动的差别：厂商的像素时钟直接取 TMDS 时钟、不除以位深，且 4:2:0 时按位深再折算
// 一次（行总长 × 2 × 8 ÷ 分母、像素时钟 × 8 ÷ 分母）
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:996-1010]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1097-1104]；
// 本模块按 registers.md 的"等待锁定与时序识别"取主线的算法（像素时钟 × 24 ÷ 位深；4:2:0 时
// 行总长、行同步与行后沿乘 2、像素时钟乘 2），厂商驱动从 VMON 读时序的那条路径本模块不用；
// 它的 DMA 路径在 4:2:0 时另按位深折算（× 8 ÷ 分母），本模块按 registers.md 取主线的固定 × 2。
// 合理性检查的行同步上限本模块取主线的 200，厂商驱动取 500，取值见 HrxSignalTimingValid
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:344-345]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1056-1058]。
static __inline void HrxSignalDecode(const HRX_SIGNAL_RAW *Raw, HRX_SIGNAL *Out)
{
    HRX_LOCK_CONDITION Lock;
    uint32_t Ha, Va, Ht, Vt, Hs, Vs, Hb, Vb, Hf, Vf, HSum, VSum;
    uint32_t DepthCode, Depth, Format, Interlaced, AviOk, RgbRange, YRange, Vic, Dvi;
    uint64_t Tmds, Pixel, Total, G;

    Ha = (Raw->DmaStatus2 >> 16) & 0xFFFFu;
    Va = Raw->DmaStatus2 & 0xFFFFu;
    Ht = (Raw->DmaStatus3 >> 16) & 0xFFFFu;
    Vt = Raw->DmaStatus3 & 0xFFFFu;
    Hs = (Raw->DmaStatus4 >> 16) & 0xFFFFu;
    Vs = Raw->DmaStatus4 & 0xFFFFu;
    Hb = (Raw->DmaStatus5 >> 16) & 0xFFFFu;
    Vb = Raw->DmaStatus5 & 0xFFFFu;
    Format = Raw->DmaStatus11 & HRX_CTRL_DMA_STATUS_FORMAT_MASK;
    DepthCode = (Raw->DmaStatus11 & HRX_CTRL_DMA_STATUS_DEPTH_MASK) >> HRX_CTRL_DMA_STATUS_DEPTH_SHIFT;
    Interlaced = (Raw->DmaStatus11 & (1u << HRX_CTRL_DMA_STATUS_INTERLACED_BIT)) ? 1u : 0u;

    switch (DepthCode) {
    case 5u: Depth = 30u; break;
    case 6u: Depth = 36u; break;
    case 7u: Depth = 48u; break;
    default: Depth = 24u; break;
    }

    // 4:2:0：行总长、行同步与行后沿乘 2，像素时钟也乘 2，帧率因此不变。
    if (Format == HRX_COLOR_FMT_420) {
        Ht *= 2u;
        Hb *= 2u;
        Hs *= 2u;
    }
    // 前沿 = 总长 − 有效 − 同步 − 后沿。总长小于三项之和时按 0 计，不按无符号减法下溢成约
    // 42.9 亿的读数：合理性检查的"前沿为 0"一条本来就判它不合格，判定结果不变；读数保持可读，
    // 日志行同时写出总长与三项，读者能看出是总长偏小。每项不超过 0x1FFFE，三项之和不会溢出
    // 32 位。主线用 u32 直接相减（会下溢），与本模块的差别只在读数。
    HSum = Ha + Hs + Hb;
    VSum = Va + Vs + Vb;
    Hf = (Ht > HSum) ? (Ht - HSum) : 0u;
    Vf = (Vt > VSum) ? (Vt - VSum) : 0u;

    Tmds = (uint64_t)Raw->CmuTmdsQpClkFreq * 4000ull;
    Pixel = Tmds * 24ull / (uint64_t)Depth;
    if (Format == HRX_COLOR_FMT_420) {
        Pixel *= 2ull;
    }

    // 帧率 = 像素时钟 ÷（行总长 × 场总长），约分后以分子分母表示。
    Total = (uint64_t)Ht * (uint64_t)Vt;
    if (Total != 0ull && Pixel != 0ull) {
        G = HrxGcd64(Pixel, Total);
        Out->FrameNum = Pixel / G;
        Out->FrameDen = Total / G;
    } else {
        Out->FrameNum = 0ull;
        Out->FrameDen = 1ull;
    }

    // AVI 信息帧：版本、长度与校验和都对才用；否则按缺失处理。
    AviOk = HrxAviUsable(Raw);
    RgbRange = (Raw->AviPb3_0 & HRX_CTRL_AVIIF_RGB_RANGE_MASK) >> HRX_CTRL_AVIIF_RGB_RANGE_SHIFT;
    YRange = (Raw->AviPb7_4 & HRX_CTRL_AVIIF_Y_RANGE_MASK) >> HRX_CTRL_AVIIF_Y_RANGE_SHIFT;
    Vic = Raw->AviPb7_4 & HRX_CTRL_AVIIF_VIC_MASK;
    Dvi = ((Raw->DeframerStatus & HRX_CTRL_DEFRAMER_OPMODE_MASK) == 0u) ? 1u : 0u;

    HrxSignalLockCondition(Raw, &Lock);

    Out->Locked = Lock.All;
    Out->Width = Ha;
    Out->Height = Interlaced ? (Va * 2u) : Va;
    Out->Interlaced = Interlaced;
    Out->HTotal = Ht;
    Out->VTotal = Vt;
    Out->HSync = Hs;
    Out->VSync = Vs;
    Out->HFrontPorch = Hf;
    Out->VFrontPorch = Vf;
    Out->HBackPorch = Hb;
    Out->VBackPorch = Vb;
    Out->PixelClock = Pixel;
    Out->ColorFormat = Format;
    Out->BitDepth = Depth;
    Out->Vic = Vic;
    Out->DviMode = Dvi;
    Out->TmdsRatio40 = (Raw->ScdcRegbankStatus1 & HRX_CTRL_SCDC_TMDS_RATIO) ? 1u : 0u;

    if (Format == HRX_COLOR_FMT_RGB) {
        if (Dvi) {
            Out->QuantRange = HRX_RANGE_FULL;
        } else if (AviOk && RgbRange == HRX_RANGE_FULL) {
            Out->QuantRange = HRX_RANGE_FULL;
        } else if (AviOk && RgbRange == HRX_RANGE_LIMITED) {
            Out->QuantRange = HRX_RANGE_LIMITED;
        } else {
            Out->QuantRange = (Vic == 1u || Vic == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
        }
    } else {
        Out->QuantRange = (AviOk && YRange == HRX_RANGE_FULL) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
    }

    Out->ChromaStandard = HrxSignalChroma(Format, Out->Height, AviOk, (HrxAviPb(Raw, 2u) >> 6) & 3u,
                                          (HrxAviPb(Raw, 3u) >> 4) & 7u);
    Out->AudioPresent = 0u;
    Out->AudioSampleRate = 0u;
    Out->Generation = 0u;
    Out->AviVersion = Raw->AviPh2_1 & HRX_CTRL_AVIIF_VERSION_MASK;
    Out->Eotf = HRX_EOTF_SDR;
    if (Dvi == 0u && (Raw->DrmPh2_1 & 0xFFu) == HRX_DRMIF_VERSION &&
        ((Raw->DrmPh2_1 >> 8) & 0xFFu) == HRX_DRMIF_LENGTH) {
        Out->Eotf = (Raw->DrmPb3_0 >> 8) & 7u;
    }
}

// 未锁定的原因。2～9 是合理性检查的各条规则（宽、高、行同步、场同步、行后沿、场后沿、
// 行前沿、场前沿），其余是状态机层面的情况（三个锁定条件没有同时满足、等待锁定超过上限、
// 去抖后没有 5V、锁定后信号变化、合理性检查不通过但查不到是哪一条、子模块初始化与 PHY 配置
// 没有完成）。HrxSignalTimingValid 只返回 0 或 1，调用方看不出是哪一条规则不通过；状态机的
// 转换函数用 HrxSignalTimingReason 取到具体的一条，线程据此写出是哪一条不合格与对应的读数。
// 14 不是合理性检查的规则码，由 HrxSignalPhyFailed 给出：这一轮没有走到等待锁定。
#define HRX_SIG_REASON_NONE           0u  // 无
#define HRX_SIG_REASON_LOCK           1u  // 三个锁定条件没有同时满足
#define HRX_SIG_REASON_WIDTH          2u  // 宽不在 100～5000
#define HRX_SIG_REASON_HEIGHT         3u  // 高不在 100～5000
#define HRX_SIG_REASON_HSYNC          4u  // 行同步为 0 或大于 200
#define HRX_SIG_REASON_VSYNC          5u  // 场同步为 0 或大于 100
#define HRX_SIG_REASON_HBACK          6u  // 行后沿为 0 或大于 3000
#define HRX_SIG_REASON_VBACK          7u  // 场后沿为 0 或大于 3000
#define HRX_SIG_REASON_HFRONT         8u  // 行前沿为 0 或大于 3000
#define HRX_SIG_REASON_VFRONT         9u  // 场前沿为 0 或大于 3000
#define HRX_SIG_REASON_TIMEOUT        10u // 等待锁定超过上限
#define HRX_SIG_REASON_NO_5V          11u // 去抖后没有 5V
#define HRX_SIG_REASON_SIGNAL_CHANGED 12u // 锁定后信号变化或锁定条件消失
#define HRX_SIG_REASON_TIMING         13u // 合理性检查不通过，但没有信号描述可查是哪一条
#define HRX_SIG_REASON_PHY            14u // 子模块初始化与 PHY 配置没有完成

// 合理性检查：宽与高在 100～5000；行同步与场同步不为 0，行同步不超过 200、场同步不超过 100；
// 行与场的前沿、后沿不为 0 且不超过 3000（registers.md"等待锁定与时序识别"末段）。
// 检查用的是解码后的值，隔行时高已是帧高。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:334-361]
static __inline uint32_t HrxSignalTimingReason(const HRX_SIGNAL *Sig)
{
    if (Sig->Width < 100u || Sig->Width > 5000u) {
        return HRX_SIG_REASON_WIDTH;
    }
    if (Sig->Height < 100u || Sig->Height > 5000u) {
        return HRX_SIG_REASON_HEIGHT;
    }
    if (Sig->HSync == 0u || Sig->HSync > 200u) {
        return HRX_SIG_REASON_HSYNC;
    }
    if (Sig->VSync == 0u || Sig->VSync > 100u) {
        return HRX_SIG_REASON_VSYNC;
    }
    if (Sig->HBackPorch == 0u || Sig->HBackPorch > 3000u) {
        return HRX_SIG_REASON_HBACK;
    }
    if (Sig->VBackPorch == 0u || Sig->VBackPorch > 3000u) {
        return HRX_SIG_REASON_VBACK;
    }
    if (Sig->HFrontPorch == 0u || Sig->HFrontPorch > 3000u) {
        return HRX_SIG_REASON_HFRONT;
    }
    if (Sig->VFrontPorch == 0u || Sig->VFrontPorch > 3000u) {
        return HRX_SIG_REASON_VFRONT;
    }
    return HRX_SIG_REASON_NONE;
}

static __inline int HrxSignalTimingValid(const HRX_SIGNAL *Sig)
{
    return (HrxSignalTimingReason(Sig) == HRX_SIG_REASON_NONE) ? 1 : 0;
}

// "不支持"的原因码：信号描述（HrxSignalUnsupported）与帧布局（HrxFrameLayoutCompute）共用这一套。
// 判定次序即下面的次序，前面的不满足时后面的不看（[HRX-CAP-CTRL] 的"时序与色彩格式"第 6 条）：
// 1～3 是采集能力（宽、高、像素时钟），4～6 是帧布局（宽高的奇偶、位深、色彩格式），7～8 是本模块
// 不做的转换（HDR 的 EOTF、YCbCr 的 BT.2020 色度）。9 只由 HrxFrameLayoutCompute 返回。
// 返回 0 表示支持，非 0 时调用方按 HrxUnsupportedName 与 HrxUnsupportedValue 写出字段与取值。
#define HRX_UNSUPPORTED_NONE         0u
#define HRX_UNSUPPORTED_WIDTH        1u  // 宽大于 4096
#define HRX_UNSUPPORTED_HEIGHT       2u  // 高大于 2160
#define HRX_UNSUPPORTED_PIXEL_CLOCK  3u  // 像素时钟不在 20～600 MHz
#define HRX_UNSUPPORTED_SIZE_PARITY  4u  // 宽或高为 0 或奇数
#define HRX_UNSUPPORTED_BIT_DEPTH    5u  // 位深不是 24（主线只按 8 位存储，EXT-HRX"能力上限"）
#define HRX_UNSUPPORTED_COLOR_FORMAT 6u  // 色彩格式不是 RGB、4:4:4、4:2:2、4:2:0 之一
#define HRX_UNSUPPORTED_HDR          7u  // EOTF 不是 SDR（本模块不做色调映射）
#define HRX_UNSUPPORTED_COLORIMETRY  8u  // YCbCr 输入的色度是 BT.2020（转换只有 BT.601、BT.709 两套系数）
#define HRX_UNSUPPORTED_NOT_LOCKED   9u  // 信号未锁定（只由 HrxFrameLayoutCompute 返回）
#define HRX_UNSUPPORTED_COUNT        10u
#define HRX_SIGNAL_MAX_WIDTH         4096u
#define HRX_SIGNAL_MAX_HEIGHT        2160u
#define HRX_SIGNAL_MIN_PIXEL_CLOCK   20000000ull
#define HRX_SIGNAL_MAX_PIXEL_CLOCK   600000000ull

// 帧布局能否算出：宽、高、宽高的奇偶、位深与色彩格式（HrxFrameLayoutCompute 的判定，不看锁定与像素时钟）。
static __inline uint32_t HrxSignalLayoutReason(const HRX_SIGNAL *Sig)
{
    if (Sig->Width > HRX_SIGNAL_MAX_WIDTH) {
        return HRX_UNSUPPORTED_WIDTH;
    }
    if (Sig->Height > HRX_SIGNAL_MAX_HEIGHT) {
        return HRX_UNSUPPORTED_HEIGHT;
    }
    if (Sig->Width == 0u || Sig->Height == 0u ||
        (Sig->Width & 1u) != 0u || (Sig->Height & 1u) != 0u) {
        return HRX_UNSUPPORTED_SIZE_PARITY;
    }
    if (Sig->BitDepth != 24u) {
        return HRX_UNSUPPORTED_BIT_DEPTH;
    }
    if (Sig->ColorFormat > HRX_COLOR_FMT_420) {
        return HRX_UNSUPPORTED_COLOR_FORMAT;
    }
    return HRX_UNSUPPORTED_NONE;
}

static __inline uint32_t HrxSignalUnsupported(const HRX_SIGNAL *Sig)
{
    uint32_t reason;

    if (Sig->Width > HRX_SIGNAL_MAX_WIDTH) {
        return HRX_UNSUPPORTED_WIDTH;
    }
    if (Sig->Height > HRX_SIGNAL_MAX_HEIGHT) {
        return HRX_UNSUPPORTED_HEIGHT;
    }
    if (Sig->PixelClock < HRX_SIGNAL_MIN_PIXEL_CLOCK || Sig->PixelClock > HRX_SIGNAL_MAX_PIXEL_CLOCK) {
        return HRX_UNSUPPORTED_PIXEL_CLOCK;
    }
    reason = HrxSignalLayoutReason(Sig);
    if (reason != HRX_UNSUPPORTED_NONE) {
        return reason;
    }
    if (Sig->Eotf != HRX_EOTF_SDR) {
        return HRX_UNSUPPORTED_HDR;
    }
    if (Sig->ColorFormat != HRX_COLOR_FMT_RGB && Sig->ChromaStandard == HRX_CHROMA_BT2020) {
        return HRX_UNSUPPORTED_COLORIMETRY;
    }
    return HRX_UNSUPPORTED_NONE;
}

// 原因码的字段名（日志与结论用，英文）。越界时返回 "unknown"。
static __inline const char *HrxUnsupportedName(uint32_t Reason)
{
    switch (Reason) {
    case HRX_UNSUPPORTED_NONE:         return "none";
    case HRX_UNSUPPORTED_WIDTH:        return "width";
    case HRX_UNSUPPORTED_HEIGHT:       return "height";
    case HRX_UNSUPPORTED_PIXEL_CLOCK:  return "pixel_clock";
    case HRX_UNSUPPORTED_SIZE_PARITY:  return "size_parity";
    case HRX_UNSUPPORTED_BIT_DEPTH:    return "bit_depth";
    case HRX_UNSUPPORTED_COLOR_FORMAT: return "color_format";
    case HRX_UNSUPPORTED_HDR:          return "eotf";
    case HRX_UNSUPPORTED_COLORIMETRY:  return "colorimetry";
    case HRX_UNSUPPORTED_NOT_LOCKED:   return "locked";
    default:                           return "unknown";
    }
}

// 原因码对应字段的取值：宽、高、像素时钟（Hz）、奇偶不对的那一边（宽为 0 或奇数时给宽，否则给高）、位深、
// 色彩格式、EOTF、色度标准；未锁定给 0。
static __inline uint64_t HrxUnsupportedValue(const HRX_SIGNAL *Sig, uint32_t Reason)
{
    switch (Reason) {
    case HRX_UNSUPPORTED_WIDTH:        return Sig->Width;
    case HRX_UNSUPPORTED_HEIGHT:       return Sig->Height;
    case HRX_UNSUPPORTED_PIXEL_CLOCK:  return Sig->PixelClock;
    case HRX_UNSUPPORTED_SIZE_PARITY:  return (Sig->Width == 0u || (Sig->Width & 1u) != 0u) ? Sig->Width : Sig->Height;
    case HRX_UNSUPPORTED_BIT_DEPTH:    return Sig->BitDepth;
    case HRX_UNSUPPORTED_COLOR_FORMAT: return Sig->ColorFormat;
    case HRX_UNSUPPORTED_HDR:          return Sig->Eotf;
    case HRX_UNSUPPORTED_COLORIMETRY:  return Sig->ChromaStandard;
    default:                           return 0u;
    }
}

// ---- 信号源属性与交叉核对（HRX-CAP-CTRL-SIG）----
// 纯函数：输入是一次原始读数，输出是三种信息帧、HDCP、字符误码与解扰状态的解码（HrxSignalSourceDecode），
// 以及这些属性与测得的时序、色彩格式、ACR 采样率之间的交叉核对（HrxSignalCrossCheck）。依据见
// [HRX-CAP-CTRL-SIG] 的"信号源属性与交叉核对"一节。

// 信息帧的状态。
#define HRX_IF_ABSENT       0u  // 没有收到（版本字节为 0）
#define HRX_IF_DECODED      1u  // 版本与长度相符（AVI 另要校验和为 0），字段已解码
#define HRX_IF_UNKNOWN      2u  // 收到了，但版本或长度不认识（AVI 版本 3、4 属于这一类）：字段不解码
#define HRX_IF_BAD_CHECKSUM 3u  // 版本与长度相符，校验和不为 0（只对 AVI 核对）：字段不用

// HDCP 1.4 的四种状态（厂商驱动的写法，见 hrx_regs.h 的 HRX_CTRL_HDCP14_STATUS）。
#define HRX_HDCP14_OFF            0u  // 认证状态机在 B0（未认证）
#define HRX_HDCP14_AUTHENTICATING 1u  // 在 B1（计算中）
#define HRX_HDCP14_AUTHENTICATED  2u  // 在 B2 或 B3，解密开着
#define HRX_HDCP14_FAILED         3u  // 在 B2 或 B3，解密没开

// Audio 信息帧的编码类型（PB1 的 [7:4]）：0 看码流、1 PCM，2 起是压缩格式（2 为 AC-3）
// [参考: ext-src/linux-drm-modes/hdmi.h]。
#define HRX_AUD_CODING_STREAM 0u
#define HRX_AUD_CODING_PCM    1u
#define HRX_AUD_CODING_AC3    2u
// EDID 的短音频描述符只声明 2 声道 LPCM（[HRX-CAP-AUD]），声道数多于它即与 EDID 不符。
#define HRX_AUD_EDID_CHANNELS 2u

typedef struct {
    uint32_t AviState;        // HRX_IF_*
    uint32_t AviVersion;      // PH2_1 的 [7:0]
    uint32_t AviLength;       // PH2_1 的 [15:8]
    uint32_t AviChecksum;     // HrxAviChecksum 的结果：0 为正确
    uint32_t AviY;            // PB1 的 [6:5]：0 RGB、1 4:2:2、2 4:4:4、3 4:2:0（与 DMA_STATUS11 的色彩格式同编码）
    uint32_t AviC;            // PB2 的 [7:6]：0 无数据、1 BT.601、2 BT.709、3 看 EC
    uint32_t AviEc;           // PB3 的 [6:4]：扩展色度
    uint32_t AviQ;            // PB3 的 [3:2]：RGB 量化范围
    uint32_t AviVic;          // PB4 的 [6:0]
    uint32_t AviYq;           // PB5 的 [7:6]：YCbCr 量化范围
    uint32_t AviCn;           // PB5 的 [5:4]：内容类型
    uint32_t AviPr;           // PB5 的 [3:0]：像素重复（0 为不重复）
    uint32_t AudState;        // HRX_IF_*（只读了 PB0～PB7，校验和不核）
    uint32_t AudVersion;      // PH2_1 的 [7:0]
    uint32_t AudCodingType;   // PB1 的 [7:4]（HRX_AUD_CODING_*）
    uint32_t AudChannels;     // 声道数：PB1 的 [2:0] 加 1；该字段为 0（看码流）时为 0
    uint32_t AudSampleRate;   // PB2 的 [4:2] 换成 Hz；该字段为 0（看码流）时为 0
    uint32_t AudSampleSize;   // PB2 的 [1:0]：0 看码流、1 16 位、2 20 位、3 24 位
    uint32_t AudAllocation;   // PB4：声道分配
    uint32_t DrmState;        // HRX_IF_*（只读了 PB0～PB3，校验和不核）
    uint32_t DrmVersion;      // PH2_1 的 [7:0]
    uint32_t DrmEotf;         // PB1 的 [2:0]（HRX_EOTF_*）
    uint32_t DrmMetadata;     // PB2 的 [2:0]：静态元数据类型
    uint32_t Hdcp14;          // HRX_HDCP14_*
    uint32_t Hdcp2Selected;   // HDCP2_STATUS bit4：1 = 选的是 HDCP 2
    uint32_t Hdcp2Decrypted;  // HDCP2_STATUS bit0
    uint32_t CedCh0;          // 字符误码计数：通道 0
    uint32_t CedCh1;          // 通道 1
    uint32_t CedCh2;          // 通道 2
    uint32_t Scrambled;       // DESCRAND_STATUS bit4：检测到加扰
    uint32_t DescramblerSync; // DESCRAND_STATUS bit0：解扰器已同步
} HRX_SIGNAL_SOURCE;

// Audio 信息帧的采样率码（PB2 的 [4:2]）换成 Hz：1～7 依次为 32、44.1、48、88.2、96、176.4、192 kHz，
// 0 为看码流 [参考: ext-src/linux-drm-modes/hdmi.h]。
static __inline uint32_t HrxAudIfRateHz(uint32_t Code)
{
    switch (Code) {
    case 1u: return 32000u;
    case 2u: return 44100u;
    case 3u: return 48000u;
    case 4u: return 88200u;
    case 5u: return 96000u;
    case 6u: return 176400u;
    case 7u: return 192000u;
    default: return 0u;
    }
}

// 由原始读数解码信号源属性。只看包寄存器与状态寄存器本身：DVI 模式（没有信息帧）由调用方按
// HRX_SIGNAL.DviMode 处理。
static __inline void HrxSignalSourceDecode(const HRX_SIGNAL_RAW *Raw, HRX_SIGNAL_SOURCE *Out)
{
    uint32_t audLen = (Raw->AudPh2_1 >> 8) & 0xFFu;
    uint32_t drmLen = (Raw->DrmPh2_1 >> 8) & 0xFFu;
    uint32_t pb1, pb2, state;

    Out->AviVersion = Raw->AviPh2_1 & 0xFFu;
    Out->AviLength = (Raw->AviPh2_1 >> 8) & 0xFFu;
    Out->AviChecksum = HrxAviChecksum(Raw);
    if (Out->AviVersion == 0u) {
        Out->AviState = HRX_IF_ABSENT;
    } else if (Out->AviVersion != HRX_AVIIF_VERSION || Out->AviLength != HRX_AVIIF_LENGTH) {
        Out->AviState = HRX_IF_UNKNOWN;
    } else {
        Out->AviState = (Out->AviChecksum == 0u) ? HRX_IF_DECODED : HRX_IF_BAD_CHECKSUM;
    }
    pb1 = HrxAviPb(Raw, 1u);
    Out->AviY = (pb1 >> 5) & 3u;
    Out->AviC = (HrxAviPb(Raw, 2u) >> 6) & 3u;
    Out->AviEc = (HrxAviPb(Raw, 3u) >> 4) & 7u;
    Out->AviQ = (HrxAviPb(Raw, 3u) >> 2) & 3u;
    Out->AviVic = HrxAviPb(Raw, 4u) & 0x7Fu;
    Out->AviYq = (HrxAviPb(Raw, 5u) >> 6) & 3u;
    Out->AviCn = (HrxAviPb(Raw, 5u) >> 4) & 3u;
    Out->AviPr = HrxAviPb(Raw, 5u) & 0xFu;
    if (Out->AviState != HRX_IF_DECODED) {
        // 版本不认识或校验和不对时字段不可信：清零，避免诊断读者误用。
        Out->AviY = Out->AviC = Out->AviEc = Out->AviQ = Out->AviVic = 0u;
        Out->AviYq = Out->AviCn = Out->AviPr = 0u;
    }

    Out->AudVersion = Raw->AudPh2_1 & 0xFFu;
    if (Out->AudVersion == 0u) {
        state = HRX_IF_ABSENT;
    } else {
        state = (Out->AudVersion == HRX_AUDIF_VERSION && audLen == HRX_AUDIF_LENGTH) ? HRX_IF_DECODED : HRX_IF_UNKNOWN;
    }
    Out->AudState = state;
    pb1 = (Raw->AudPb3_0 >> 8) & 0xFFu;
    pb2 = (Raw->AudPb3_0 >> 16) & 0xFFu;
    Out->AudCodingType = (pb1 >> 4) & 0xFu;
    Out->AudChannels = ((pb1 & 7u) != 0u) ? ((pb1 & 7u) + 1u) : 0u;
    Out->AudSampleRate = HrxAudIfRateHz((pb2 >> 2) & 7u);
    Out->AudSampleSize = pb2 & 3u;
    Out->AudAllocation = Raw->AudPb7_4 & 0xFFu;
    if (state != HRX_IF_DECODED) {
        Out->AudCodingType = Out->AudChannels = Out->AudSampleRate = Out->AudSampleSize = Out->AudAllocation = 0u;
    }

    Out->DrmVersion = Raw->DrmPh2_1 & 0xFFu;
    if (Out->DrmVersion == 0u) {
        state = HRX_IF_ABSENT;
    } else {
        state = (Out->DrmVersion == HRX_DRMIF_VERSION && drmLen == HRX_DRMIF_LENGTH) ? HRX_IF_DECODED : HRX_IF_UNKNOWN;
    }
    Out->DrmState = state;
    Out->DrmEotf = (state == HRX_IF_DECODED) ? ((Raw->DrmPb3_0 >> 8) & 7u) : 0u;
    Out->DrmMetadata = (state == HRX_IF_DECODED) ? ((Raw->DrmPb3_0 >> 16) & 7u) : 0u;

    switch (Raw->Hdcp14Status & HRX_CTRL_HDCP14_STATE_MASK) {
    case 0u: Out->Hdcp14 = HRX_HDCP14_OFF; break;
    case 1u: Out->Hdcp14 = HRX_HDCP14_AUTHENTICATING; break;
    default:
        Out->Hdcp14 = ((Raw->Hdcp14Status & HRX_CTRL_HDCP14_DECRYPT_ON) != 0u) ? HRX_HDCP14_AUTHENTICATED
                                                                              : HRX_HDCP14_FAILED;
        break;
    }
    Out->Hdcp2Selected = ((Raw->Hdcp2Status & HRX_CTRL_HDCP2_TYPE_SEL) != 0u) ? 1u : 0u;
    Out->Hdcp2Decrypted = ((Raw->Hdcp2Status & HRX_CTRL_HDCP2_DECRYPTED) != 0u) ? 1u : 0u;
    Out->CedCh0 = Raw->CedDynStatus1 & HRX_CTRL_CED_COUNT_MASK;
    Out->CedCh1 = (Raw->CedDynStatus1 >> 16) & HRX_CTRL_CED_COUNT_MASK;
    Out->CedCh2 = Raw->CedDynStatus2 & HRX_CTRL_CED_COUNT_MASK;
    Out->Scrambled = ((Raw->DescrandStatus & HRX_CTRL_DESCRAND_SCRAMBLED) != 0u) ? 1u : 0u;
    Out->DescramblerSync = ((Raw->DescrandStatus & HRX_CTRL_DESCRAND_SYNC) != 0u) ? 1u : 0u;
}

// 画面是否经 HDCP 加密：HDCP 1.4 在认证中或已认证，或 HDCP 2 已解密。
static __inline uint32_t HrxHdcpActive(const HRX_SIGNAL_SOURCE *Src)
{
    return (Src->Hdcp14 == HRX_HDCP14_AUTHENTICATING || Src->Hdcp14 == HRX_HDCP14_AUTHENTICATED ||
            Src->Hdcp2Decrypted != 0u) ? 1u : 0u;
}

// CTA-861 的 VIC 时序：有效宽高、总长、是否隔行与像素时钟（kHz）。数值取自 driver/dispout_edid.c 的
// g_RkgDispEdidVicTable（那张表逐条对照 Linux 的 edid_cea_modes_1，
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c]），由脚本按同一顺序抄出，不另行手写；
// 隔行各档的纵向是整帧值。表中没有的 VIC（像素重复的 720(1440) 宽各档、VIC 117 起）不核对。
typedef struct {
    uint8_t  Vic;
    uint8_t  Interlaced;
    uint16_t HActive;
    uint16_t HTotal;
    uint16_t VActive;
    uint16_t VTotal;
    uint32_t ClockKhz;
} HRX_VIC_TIMING;

// clang-format off
static const HRX_VIC_TIMING HrxVicTimings[] = {
    {   1, 0,  640,  800,  480,  525,  25175 },
    {   2, 0,  720,  858,  480,  525,  27000 },
    {   3, 0,  720,  858,  480,  525,  27000 },
    {   4, 0, 1280, 1650,  720,  750,  74250 },
    {   5, 1, 1920, 2200, 1080, 1125,  74250 },
    {  10, 1, 2880, 3432,  480,  525,  54000 },
    {  11, 1, 2880, 3432,  480,  525,  54000 },
    {  12, 0, 2880, 3432,  240,  262,  54000 },
    {  13, 0, 2880, 3432,  240,  262,  54000 },
    {  14, 0, 1440, 1716,  480,  525,  54000 },
    {  15, 0, 1440, 1716,  480,  525,  54000 },
    {  16, 0, 1920, 2200, 1080, 1125, 148500 },
    {  17, 0,  720,  864,  576,  625,  27000 },
    {  18, 0,  720,  864,  576,  625,  27000 },
    {  19, 0, 1280, 1980,  720,  750,  74250 },
    {  20, 1, 1920, 2640, 1080, 1125,  74250 },
    {  25, 1, 2880, 3456,  576,  625,  54000 },
    {  26, 1, 2880, 3456,  576,  625,  54000 },
    {  27, 0, 2880, 3456,  288,  312,  54000 },
    {  28, 0, 2880, 3456,  288,  312,  54000 },
    {  29, 0, 1440, 1728,  576,  625,  54000 },
    {  30, 0, 1440, 1728,  576,  625,  54000 },
    {  31, 0, 1920, 2640, 1080, 1125, 148500 },
    {  32, 0, 1920, 2750, 1080, 1125,  74250 },
    {  33, 0, 1920, 2640, 1080, 1125,  74250 },
    {  34, 0, 1920, 2200, 1080, 1125,  74250 },
    {  35, 0, 2880, 3432,  480,  525, 108000 },
    {  36, 0, 2880, 3432,  480,  525, 108000 },
    {  37, 0, 2880, 3456,  576,  625, 108000 },
    {  38, 0, 2880, 3456,  576,  625, 108000 },
    {  39, 1, 1920, 2304, 1080, 1250,  72000 },
    {  40, 1, 1920, 2640, 1080, 1125, 148500 },
    {  41, 0, 1280, 1980,  720,  750, 148500 },
    {  42, 0,  720,  864,  576,  625,  54000 },
    {  43, 0,  720,  864,  576,  625,  54000 },
    {  46, 1, 1920, 2200, 1080, 1125, 148500 },
    {  47, 0, 1280, 1650,  720,  750, 148500 },
    {  48, 0,  720,  858,  480,  525,  54000 },
    {  49, 0,  720,  858,  480,  525,  54000 },
    {  52, 0,  720,  864,  576,  625, 108000 },
    {  53, 0,  720,  864,  576,  625, 108000 },
    {  56, 0,  720,  858,  480,  525, 108000 },
    {  57, 0,  720,  858,  480,  525, 108000 },
    {  60, 0, 1280, 3300,  720,  750,  59400 },
    {  61, 0, 1280, 3960,  720,  750,  74250 },
    {  62, 0, 1280, 3300,  720,  750,  74250 },
    {  63, 0, 1920, 2200, 1080, 1125, 297000 },
    {  64, 0, 1920, 2640, 1080, 1125, 297000 },
    {  65, 0, 1280, 3300,  720,  750,  59400 },
    {  66, 0, 1280, 3960,  720,  750,  74250 },
    {  67, 0, 1280, 3300,  720,  750,  74250 },
    {  68, 0, 1280, 1980,  720,  750,  74250 },
    {  69, 0, 1280, 1650,  720,  750,  74250 },
    {  70, 0, 1280, 1980,  720,  750, 148500 },
    {  71, 0, 1280, 1650,  720,  750, 148500 },
    {  72, 0, 1920, 2750, 1080, 1125,  74250 },
    {  73, 0, 1920, 2640, 1080, 1125,  74250 },
    {  74, 0, 1920, 2200, 1080, 1125,  74250 },
    {  75, 0, 1920, 2640, 1080, 1125, 148500 },
    {  76, 0, 1920, 2200, 1080, 1125, 148500 },
    {  77, 0, 1920, 2640, 1080, 1125, 297000 },
    {  78, 0, 1920, 2200, 1080, 1125, 297000 },
    {  79, 0, 1680, 3300,  720,  750,  59400 },
    {  80, 0, 1680, 3168,  720,  750,  59400 },
    {  81, 0, 1680, 2640,  720,  750,  59400 },
    {  82, 0, 1680, 2200,  720,  750,  82500 },
    {  83, 0, 1680, 2200,  720,  750,  99000 },
    {  84, 0, 1680, 2000,  720,  825, 165000 },
    {  85, 0, 1680, 2000,  720,  825, 198000 },
    {  86, 0, 2560, 3750, 1080, 1100,  99000 },
    {  87, 0, 2560, 3200, 1080, 1125,  90000 },
    {  88, 0, 2560, 3520, 1080, 1125, 118800 },
    {  89, 0, 2560, 3300, 1080, 1125, 185625 },
    {  90, 0, 2560, 3000, 1080, 1100, 198000 },
    {  91, 0, 2560, 2970, 1080, 1250, 371250 },
    {  92, 0, 2560, 3300, 1080, 1250, 495000 },
    {  93, 0, 3840, 5500, 2160, 2250, 297000 },
    {  94, 0, 3840, 5280, 2160, 2250, 297000 },
    {  95, 0, 3840, 4400, 2160, 2250, 297000 },
    {  96, 0, 3840, 5280, 2160, 2250, 594000 },
    {  97, 0, 3840, 4400, 2160, 2250, 594000 },
    {  98, 0, 4096, 5500, 2160, 2250, 297000 },
    {  99, 0, 4096, 5280, 2160, 2250, 297000 },
    { 100, 0, 4096, 4400, 2160, 2250, 297000 },
    { 101, 0, 4096, 5280, 2160, 2250, 594000 },
    { 102, 0, 4096, 4400, 2160, 2250, 594000 },
    { 103, 0, 3840, 5500, 2160, 2250, 297000 },
    { 104, 0, 3840, 5280, 2160, 2250, 297000 },
    { 105, 0, 3840, 4400, 2160, 2250, 297000 },
    { 106, 0, 3840, 5280, 2160, 2250, 594000 },
    { 107, 0, 3840, 4400, 2160, 2250, 594000 },
    { 108, 0, 1280, 2500,  720,  750,  90000 },
    { 109, 0, 1280, 2500,  720,  750,  90000 },
    { 110, 0, 1680, 2750,  720,  750,  99000 },
    { 111, 0, 1920, 2750, 1080, 1125, 148500 },
    { 112, 0, 1920, 2750, 1080, 1125, 148500 },
    { 113, 0, 2560, 3750, 1080, 1100, 198000 },
    { 114, 0, 3840, 5500, 2160, 2250, 594000 },
    { 115, 0, 4096, 5500, 2160, 2250, 594000 },
    { 116, 0, 3840, 5500, 2160, 2250, 594000 },
};
// clang-format on
#define HRX_VIC_TIMING_COUNT (sizeof(HrxVicTimings) / sizeof(HrxVicTimings[0]))

static __inline const HRX_VIC_TIMING *HrxVicLookup(uint32_t Vic)
{
    uint32_t i;

    for (i = 0u; i < (uint32_t)HRX_VIC_TIMING_COUNT; i++) {
        if (HrxVicTimings[i].Vic == Vic) {
            return &HrxVicTimings[i];
        }
    }
    return 0;
}

// 测得的像素时钟（kHz）与一档 VIC 的距离：取标称时钟与它的 1000/1001 变体（60 Hz 与 59.94 Hz 一类）两者
// 中较近的一个。变体照 Linux 的 cea_mode_alternate_clock：场率是 6 的倍数时才有；240、480 行的档表里存的
// 是 59.94 Hz，变体乘 1001/1000，其余档乘 1000/1001，四舍五入到 kHz
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4291-4308]。只用于逐行档。
static __inline uint32_t HrxVicClockDistance(const HRX_VIC_TIMING *T, uint32_t MeasuredKhz)
{
    uint64_t total = (uint64_t)T->HTotal * (uint64_t)T->VTotal;
    uint32_t refresh = (total != 0ull) ? (uint32_t)(((uint64_t)T->ClockKhz * 1000ull + total / 2ull) / total) : 0u;
    uint32_t alt = T->ClockKhz;
    uint32_t d1, d2;

    if (refresh != 0u && refresh % 6u == 0u) {
        if (T->VActive == 240u || T->VActive == 480u) {
            alt = (uint32_t)(((uint64_t)T->ClockKhz * 1001ull + 500ull) / 1000ull);
        } else {
            alt = (uint32_t)(((uint64_t)T->ClockKhz * 1000ull + 500ull) / 1001ull);
        }
    }
    d1 = (MeasuredKhz > T->ClockKhz) ? (MeasuredKhz - T->ClockKhz) : (T->ClockKhz - MeasuredKhz);
    d2 = (MeasuredKhz > alt) ? (MeasuredKhz - alt) : (alt - MeasuredKhz);
    return (d1 < d2) ? d1 : d2;
}

// 交叉核对的各项（下标即 HRX_SIG_XCHK 的 Mask 位与 Want、Got 的下标）。Want 是参照值，Got 是被核对的值：
// AVI 与 Audio 信息帧各项以测得的读数（色彩格式、ACR 采样率）或 EDID 为参照，Got 是信息帧写的值（校验和
// 一项的 Got 是模 256 的和）；VIC 各项以 VIC 的标准时序为参照，Got 是测得的时序。
#define HRX_XCHK_AVI_CHECKSUM 0u   // avi.checksum：want 0
#define HRX_XCHK_AVI_Y        1u   // avi.y：want DMA_STATUS11 的色彩格式
#define HRX_XCHK_VIC_WIDTH    2u   // vic.width：want VIC 的有效宽，got 测得的宽（以下四项同此）
#define HRX_XCHK_VIC_HEIGHT   3u   // vic.height
#define HRX_XCHK_VIC_SCAN     4u   // vic.interlaced
#define HRX_XCHK_VIC_HTOTAL   5u   // vic.h_total
#define HRX_XCHK_VIC_VTOTAL   6u   // vic.v_total（只核逐行档）
#define HRX_XCHK_VIC_CLOCK    7u   // vic.pixel_clock_khz：want VIC 的标称时钟，got 测得的时钟（只核逐行档）
#define HRX_XCHK_AUD_RATE     8u   // audio_if.sample_rate：want ACR 求出的采样率
#define HRX_XCHK_AUD_CHANNELS 9u   // audio_if.channels：want 2（EDID 只声明 2 声道）
#define HRX_XCHK_AUD_CODING   10u  // audio_if.coding_type：want 1（PCM）
#define HRX_XCHK_COUNT        11u

// VIC 核对的结论。
#define HRX_VIC_CHECK_DONE         0u  // 核对过（不一致的项见 Mask）
#define HRX_VIC_CHECK_NOT_LOCKED   1u  // 未锁定：时序没有意义，整个交叉核对不做
#define HRX_VIC_CHECK_NO_AVI       2u  // DVI 模式，或 AVI 不能用（缺失、版本不认识、校验和不对）
#define HRX_VIC_CHECK_NO_VIC       3u  // VIC 为 0（不是 CTA 的标准时序）
#define HRX_VIC_CHECK_REPEAT       4u  // 像素重复（PR 不为 0）：测得的宽含不含重复未查到，不核
#define HRX_VIC_CHECK_NOT_IN_TABLE 5u  // VIC 不在 HrxVicTimings 里

typedef struct {
    uint32_t Mismatch;              // 不一致的项数
    uint32_t Mask;                  // bit n = 第 n 项（HRX_XCHK_*）不一致
    uint32_t VicCheck;              // HRX_VIC_CHECK_*
    uint32_t AudioNotPcm;           // 1 = Audio 信息帧的编码类型既不是 PCM 也不是"看码流"
    uint32_t Want[HRX_XCHK_COUNT];  // 各项应有的值（只有 Mask 置位的项有意义）
    uint32_t Got[HRX_XCHK_COUNT];   // 各项读到的值
} HRX_SIG_XCHK;

// 各项的对象与字段名（日志的 {obj field want got} 尾部用）。越界时返回 "unknown"。
static __inline const char *HrxXchkObj(uint32_t Item)
{
    if (Item <= HRX_XCHK_AVI_Y) {
        return "avi";
    }
    if (Item <= HRX_XCHK_VIC_CLOCK) {
        return "vic";
    }
    return (Item < HRX_XCHK_COUNT) ? "audio_if" : "unknown";
}

static __inline const char *HrxXchkField(uint32_t Item)
{
    switch (Item) {
    case HRX_XCHK_AVI_CHECKSUM: return "checksum";
    case HRX_XCHK_AVI_Y:        return "y";
    case HRX_XCHK_VIC_WIDTH:    return "width";
    case HRX_XCHK_VIC_HEIGHT:   return "height";
    case HRX_XCHK_VIC_SCAN:     return "interlaced";
    case HRX_XCHK_VIC_HTOTAL:   return "h_total";
    case HRX_XCHK_VIC_VTOTAL:   return "v_total";
    case HRX_XCHK_VIC_CLOCK:    return "pixel_clock_khz";
    case HRX_XCHK_AUD_RATE:     return "sample_rate";
    case HRX_XCHK_AUD_CHANNELS: return "channels";
    case HRX_XCHK_AUD_CODING:   return "coding_type";
    default:                    return "unknown";
    }
}

static __inline void HrxXchkAdd(HRX_SIG_XCHK *Out, uint32_t Item, uint32_t Want, uint32_t Got)
{
    Out->Mask |= 1u << Item;
    Out->Want[Item] = Want;
    Out->Got[Item] = Got;
    Out->Mismatch++;
}

// 行总长与场总长核对的容差：与标准值相差超过 1% 才算不一致。依据是开发板实测：1280x720p60 信号源（VIC 4，
// 标准行总长 1650）的 DMA_STATUS3 在 1648 与 1652 之间交替（约 0.12%），与 HrxSignalTimingDiff 的锁定后比较
// 用同一个 1%。有效宽高相同的标准时序之间行总长最小的差约 4%（1080p24 与 1080p25 的 2750 与 2640），1% 能
// 判出。Linux 的 cea_mode_alternate_timings 给 VIC 12、13 的场总长多 1 行、27、28 多 2 行
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4310-4343]，分别是 262 的 0.38% 与 312 的 0.64%，
// 也在 1% 以内。
#define HRX_XCHK_TOTAL_TOLERANCE_PCT 1u

static __inline uint32_t HrxXchkTotalOff(uint32_t Standard, uint32_t Measured)
{
    uint32_t delta = (Measured > Standard) ? (Measured - Standard) : (Standard - Measured);

    return ((uint64_t)delta * 100ull > (uint64_t)Standard * HRX_XCHK_TOTAL_TOLERANCE_PCT) ? 1u : 0u;
}

// VIC 与测得时序的核对：有效宽高与扫描方式逐档相等，行总长按上面的容差；逐行档另核场总长（同一容差）与像素
// 时钟。像素时钟不设容差：取有效宽高与总长都相同的各档，测得时钟离 AVI 的 VIC 那一档不是最近（含 1000/1001
// 变体）才算不一致，例如 1080p 的 148.5 MHz 写成 VIC 34（74.25 MHz，30 Hz）。
static __inline void HrxXchkVic(const HRX_SIGNAL *Sig, const HRX_SIGNAL_SOURCE *Src, HRX_SIG_XCHK *Out)
{
    const HRX_VIC_TIMING *t;
    uint32_t measured, best, own, i;

    if (Src->AviVic == 0u) {
        Out->VicCheck = HRX_VIC_CHECK_NO_VIC;
        return;
    }
    if (Src->AviPr != 0u) {
        Out->VicCheck = HRX_VIC_CHECK_REPEAT;
        return;
    }
    t = HrxVicLookup(Src->AviVic);
    if (t == 0) {
        Out->VicCheck = HRX_VIC_CHECK_NOT_IN_TABLE;
        return;
    }
    Out->VicCheck = HRX_VIC_CHECK_DONE;
    if (t->HActive != Sig->Width) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_WIDTH, t->HActive, Sig->Width);
    }
    if (t->VActive != Sig->Height) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_HEIGHT, t->VActive, Sig->Height);
    }
    if (t->Interlaced != Sig->Interlaced) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_SCAN, t->Interlaced, Sig->Interlaced);
    }
    if (HrxXchkTotalOff(t->HTotal, Sig->HTotal) != 0u) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_HTOTAL, t->HTotal, Sig->HTotal);
    }
    if (t->Interlaced != 0u || Sig->Interlaced != 0u) {
        // 隔行时 DMA_STATUS3 的场总长是一场还是一帧未查到，场总长与像素时钟不核。
        return;
    }
    if (HrxXchkTotalOff(t->VTotal, Sig->VTotal) != 0u) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_VTOTAL, t->VTotal, Sig->VTotal);
    }
    measured = (uint32_t)((Sig->PixelClock + 500ull) / 1000ull);
    own = HrxVicClockDistance(t, measured);
    best = own;
    for (i = 0u; i < (uint32_t)HRX_VIC_TIMING_COUNT; i++) {
        const HRX_VIC_TIMING *c = &HrxVicTimings[i];
        uint32_t d;

        if (c->Interlaced != 0u || c->HActive != t->HActive || c->VActive != t->VActive ||
            c->HTotal != t->HTotal || c->VTotal != t->VTotal) {
            continue;
        }
        d = HrxVicClockDistance(c, measured);
        if (d < best) {
            best = d;
        }
    }
    if (own > best) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_CLOCK, t->ClockKhz, measured);
    }
}

// 交叉核对（纯函数）：信号源在信息帧里写的属性与驱动测得的读数逐项比较，不一致的项写进 Mask，调用方据此
// 写一行带 {obj field want got} 的日志（同一项只写第一次）并写进就绪结论。Sig 与 Src 由同一份原始读数
// 解码（HrxSignalDecode 与 HrxSignalSourceDecode），AcrRate 是 ACR 求出的标准采样率（没有时为 0）。
// 次序：未锁定不核；DVI 没有信息帧，不核；AVI 校验和；AVI 能用时 Y 与 DMA_STATUS11 的色彩格式、VIC 与时序；
// Audio 信息帧能解码时编码类型（不是 PCM 即与 EDID 不符，并置 AudioNotPcm）、声道数（多于 EDID 的 2 声道）、
// 采样率（与 ACR 求出的不同）。信息帧里写"看码流"的字段不核。
static __inline void HrxSignalCrossCheck(const HRX_SIGNAL *Sig, const HRX_SIGNAL_SOURCE *Src, uint32_t AcrRate,
                                         HRX_SIG_XCHK *Out)
{
    uint32_t i;

    Out->Mismatch = 0u;
    Out->Mask = 0u;
    Out->AudioNotPcm = 0u;
    for (i = 0u; i < HRX_XCHK_COUNT; i++) {
        Out->Want[i] = 0u;
        Out->Got[i] = 0u;
    }
    Out->VicCheck = HRX_VIC_CHECK_NOT_LOCKED;
    if (Sig->Locked == 0u) {
        return;
    }
    Out->VicCheck = HRX_VIC_CHECK_NO_AVI;
    if (Sig->DviMode != 0u) {
        return;
    }
    if (Src->AviState == HRX_IF_BAD_CHECKSUM) {
        HrxXchkAdd(Out, HRX_XCHK_AVI_CHECKSUM, 0u, Src->AviChecksum);
    }
    if (Src->AviState == HRX_IF_DECODED) {
        if (Src->AviY != Sig->ColorFormat) {
            HrxXchkAdd(Out, HRX_XCHK_AVI_Y, Sig->ColorFormat, Src->AviY);
        }
        HrxXchkVic(Sig, Src, Out);
    }
    if (Src->AudState == HRX_IF_DECODED) {
        if (Src->AudCodingType != HRX_AUD_CODING_STREAM && Src->AudCodingType != HRX_AUD_CODING_PCM) {
            HrxXchkAdd(Out, HRX_XCHK_AUD_CODING, HRX_AUD_CODING_PCM, Src->AudCodingType);
            Out->AudioNotPcm = 1u;
        }
        if (Src->AudChannels > HRX_AUD_EDID_CHANNELS) {
            HrxXchkAdd(Out, HRX_XCHK_AUD_CHANNELS, HRX_AUD_EDID_CHANNELS, Src->AudChannels);
        }
        if (Src->AudSampleRate != 0u && AcrRate != 0u && Src->AudSampleRate != AcrRate) {
            HrxXchkAdd(Out, HRX_XCHK_AUD_RATE, AcrRate, Src->AudSampleRate);
        }
    }
}

// TMDS 时钟为 0 从何时起（毫秒计时）：读数不为 0 时为 0；为 0 而之前没有记下时记下此刻（此刻为 0 时记 1，
// 与"没有记下"区分）。代码 6、7 的结论据它写"TMDS 时钟为 0 持续多久"，区分信号源睡着与锁不上。
static __inline uint32_t HrxTmdsZeroSince(uint32_t Since, uint32_t TmdsFreq, uint32_t NowMs)
{
    if (TmdsFreq != 0u) {
        return 0u;
    }
    if (Since != 0u) {
        return Since;
    }
    return (NowMs != 0u) ? NowMs : 1u;
}

static __inline uint32_t HrxTmdsZeroMs(uint32_t Since, uint32_t NowMs)
{
    return (Since != 0u) ? (uint32_t)(NowMs - Since) : 0u;
}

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
// 与行标志都丢掉（主线同样跳过开头的全零帧，见本文件 HRX_RING_FILTER_COUNT）。逐行时第一个完成帧是第 7 或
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

// =====================================================================================================================
// 交帧率的统计窗口（HRX-CAP-AVS-PIN：[HRX-CAP-AVS] 的"交帧率"）
// =====================================================================================================================

// RUN 期间每交出一个样本记一次；窗口满 HRX_PIN_RATE_WINDOW_100NS（1 秒）时结算一次，读数存进设备
// 上下文（"最近一秒"），诊断属性 READY 随时读得到，不必为统计专门执行一段采集。按交出的样本计、不按
// 完成中断计：应用归还帧缓冲慢时交帧率低于信号的帧率，读数是应用实际收到的帧率。
#define HRX_PIN_RATE_WINDOW_100NS 10000000ull

typedef struct {
    uint64_t Start;      // 窗口起点：窗口里第一个样本的交出时刻（精确中断时间，100 ns）；0 = 还没开始
    uint64_t Samples;    // 起点之后交出的样本数（输入画面与黑帧）
    uint64_t Input;      // 其中的输入画面
    uint32_t ConvMaxUs;  // 窗口内单帧格式转换的最长用时（微秒）
    uint64_t DropBase;   // 窗口起点时引脚流统计的丢帧总数
    uint64_t FifoBase;   // 窗口起点时缓冲环的 FIFO 上溢总数
    uint64_t RunStart;   // 本次 RUN 第一个样本的交出时刻；0 = 还没有样本
    uint64_t RunSamples; // 本次 RUN 第一个样本之后交出的样本数
    uint64_t RunInput;   // 本次 RUN 交出的输入画面（含第一个样本）
    uint64_t RunLast;    // 本次 RUN 最后一个样本的交出时刻
} HRX_PIN_RATE_WINDOW;

typedef struct {
    uint64_t Samples;   // 样本数（窗口起点之后的）
    uint64_t Input;     // 其中的输入画面
    uint64_t Elapsed;   // 窗口长度（100 ns）
    uint32_t CentiFps;  // 每秒样本数 × 100，四舍五入
    uint32_t ConvMaxUs; // 窗口内单帧格式转换的最长用时（微秒）
    uint64_t Dropped;   // 窗口内引脚流统计的丢帧增量
    uint64_t FifoOverflow; // 窗口内缓冲环的 FIFO 上溢增量
} HRX_PIN_RATE_REPORT;

// 每秒样本数 × 100：样本数 × 10^9 ÷ 用时（100 ns），四舍五入；用时为 0 时为 0。样本数在一窗之内
// 远小于 1.8 × 10^10，乘积不溢出。
static __inline uint32_t HrxPinRateCentiFps(uint64_t Samples, uint64_t Elapsed100ns)
{
    uint64_t v;

    if (Elapsed100ns == 0ull) {
        return 0u;
    }
    v = (Samples * 1000000000ull + Elapsed100ns / 2ull) / Elapsed100ns;
    return (v > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)v;
}

// RUN 进入时清零（处理函数从第一个样本起计）。
static __inline void HrxPinRateReset(HRX_PIN_RATE_WINDOW *W)
{
    W->Start = 0ull;
    W->Samples = 0ull;
    W->Input = 0ull;
    W->ConvMaxUs = 0u;
    W->DropBase = 0ull;
    W->FifoBase = 0ull;
    W->RunStart = 0ull;
    W->RunSamples = 0ull;
    W->RunInput = 0ull;
    W->RunLast = 0ull;
}

// 开新窗口：以 Now 为起点，丢帧与 FIFO 上溢以当前总数为基准。
static __inline void HrxPinRateOpen(HRX_PIN_RATE_WINDOW *W, uint64_t Now, uint64_t DropTotal, uint64_t FifoTotal)
{
    W->Start = Now;
    W->Samples = 0ull;
    W->Input = 0ull;
    W->ConvMaxUs = 0u;
    W->DropBase = DropTotal;
    W->FifoBase = FifoTotal;
}

// 记一个交出的样本。Now 是交出时刻；Input 为 1 表示输入画面（不是黑帧）；ConvUs 是这一帧格式转换的
// 用时（黑帧为 0）；DropTotal 与 FifoTotal 是此刻引脚流统计的丢帧总数与缓冲环的 FIFO 上溢总数。
// 窗口里第一个样本只定起点、不计入样本数（N 个间隔对应 N + 1 个样本，率 = N ÷ 用时）。窗口满 1 秒
// 时返回 1，*Out 带出这一窗的读数，并以 Now 为下一窗的起点；否则返回 0。时间倒退（不应发生）时从
// Now 重新开窗。缓冲环在帧 DMA 重开时清零计数：FIFO 上溢总数小于基准时按从 0 起算。
static __inline uint32_t HrxPinRateRecord(HRX_PIN_RATE_WINDOW *W, uint64_t Now, uint32_t Input, uint32_t ConvUs,
                                          uint64_t DropTotal, uint64_t FifoTotal, HRX_PIN_RATE_REPORT *Out)
{
    if (W->RunStart == 0ull || Now < W->RunLast) {
        W->RunStart = Now;
        W->RunSamples = 0ull;
        W->RunInput = 0ull;
    } else {
        W->RunSamples++;
    }
    if (Input != 0u) {
        W->RunInput++;
    }
    W->RunLast = Now;
    if (W->Start == 0ull || Now < W->Start) {
        HrxPinRateOpen(W, Now, DropTotal, FifoTotal);
        return 0u;
    }
    W->Samples++;
    if (Input != 0u) {
        W->Input++;
    }
    if (ConvUs > W->ConvMaxUs) {
        W->ConvMaxUs = ConvUs;
    }
    if (Now - W->Start < HRX_PIN_RATE_WINDOW_100NS) {
        return 0u;
    }
    Out->Samples = W->Samples;
    Out->Input = W->Input;
    Out->Elapsed = Now - W->Start;
    Out->CentiFps = HrxPinRateCentiFps(W->Samples, Out->Elapsed);
    Out->ConvMaxUs = W->ConvMaxUs;
    Out->Dropped = (DropTotal >= W->DropBase) ? (DropTotal - W->DropBase) : DropTotal;
    Out->FifoOverflow = (FifoTotal >= W->FifoBase) ? (FifoTotal - W->FifoBase) : FifoTotal;
    HrxPinRateOpen(W, Now, DropTotal, FifoTotal);
    return 1u;
}

// 本次 RUN 的总读数（停止时写 pin: stop rate 一行）：第一个样本到最后一个样本之间的样本数与用时。
static __inline void HrxPinRateRunTotal(const HRX_PIN_RATE_WINDOW *W, HRX_PIN_RATE_REPORT *Out)
{
    Out->Samples = W->RunSamples;
    Out->Input = W->RunInput;
    Out->Elapsed = (W->RunStart != 0ull && W->RunLast >= W->RunStart) ? (W->RunLast - W->RunStart) : 0ull;
    Out->CentiFps = HrxPinRateCentiFps(W->RunSamples, Out->Elapsed);
    Out->ConvMaxUs = 0u;
    Out->Dropped = 0ull;
    Out->FifoOverflow = 0ull;
}

// 帧 DMA 自检时取画面的亮度：在一帧缓冲上按 HRX_FRAME_PROBE_COLS × HRX_FRAME_PROBE_ROWS 的网格取点，
// 返回取到的点数，*Max 与 *Mean 是这些点的亮度最大值与平均值（0～255）。BGR24（存储格式码 0）按
// (77 R + 150 G + 29 B) >> 8 近似亮度，其余格式只读 Y 平面的一个字节。只用来判断画面是不是一片黑，
// 不做色彩换算。Buf 为 NULL、宽高为 0 或网格点越出 Bytes 时不取该点。
#define HRX_FRAME_PROBE_COLS 16u
#define HRX_FRAME_PROBE_ROWS 9u
// 亮度最大值不超过它时判为一片黑：有限范围的黑是 16，留出噪声余量 [推断]。
#define HRX_FRAME_PROBE_BLACK_MAX 40u

static __inline uint32_t HrxFrameLumaProbe(const uint8_t *Buf, uint32_t Bytes, uint32_t StoreFormat,
                                           uint32_t Width, uint32_t Height, uint32_t YStride,
                                           uint32_t *Max, uint32_t *Mean)
{
    uint32_t r;
    uint32_t c;
    uint32_t count = 0u;
    uint32_t sum = 0u;
    uint32_t max = 0u;

    *Max = 0u;
    *Mean = 0u;
    if (Buf == 0 || Width == 0u || Height == 0u) {
        return 0u;
    }
    for (r = 0u; r < HRX_FRAME_PROBE_ROWS; r++) {
        uint32_t y = (uint32_t)(((uint64_t)(2u * r + 1u) * Height) / (2u * HRX_FRAME_PROBE_ROWS));
        for (c = 0u; c < HRX_FRAME_PROBE_COLS; c++) {
            uint32_t x = (uint32_t)(((uint64_t)(2u * c + 1u) * Width) / (2u * HRX_FRAME_PROBE_COLS));
            uint64_t off;
            uint32_t luma;

            if (StoreFormat == 0u) {
                off = (uint64_t)y * YStride + (uint64_t)x * 3u;
                if (off + 3u > Bytes) {
                    continue;
                }
                luma = (77u * Buf[off + 2u] + 150u * Buf[off + 1u] + 29u * Buf[off]) >> 8;
            } else {
                off = (uint64_t)y * YStride + x;
                if (off + 1u > Bytes) {
                    continue;
                }
                luma = Buf[off];
            }
            if (luma > max) {
                max = luma;
            }
            sum += luma;
            count++;
        }
    }
    if (count != 0u) {
        *Max = max;
        *Mean = sum / count;
    }
    return count;
}

// =====================================================================================================================
// 帧布局（HRX-CAP-FDMA-BUF：[HRX-CAP-FDMA] 的"大小"表）
// =====================================================================================================================

// 按信号描述算一块缓冲的布局：存储格式码、DMA_CONFIG6 的交换位、Y 与 UV 平面的行距与偏移、
// 缓冲字节数（按 64 KB 向上取整）与 DMA_CONFIG7 的行标志行号。规则（[HRX-CAP-FDMA] 的
// "大小"表；行距 = 一行的字节数按 64 字节向上取整）：
// - RGB 存为 BGR24（每像素 3 字节，B、G、R 顺序），没有 UV 平面（DMA_CONFIG3 写与 Y 相同的
//   地址）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1032-1064]；
// - 4:4:4、4:2:2、4:2:0 的 Y 平面行距 = ALIGN(宽, 64)；UV 平面紧跟 Y 平面（UV 起点 = 缓冲起点 +
//   Y 行距 × 高），UV 行距依次 = ALIGN(2 × 宽, 64)、ALIGN(宽, 64)、ALIGN(宽, 64)，UV 行数依次 =
//   高、高、高 ÷ 2；隔行的高是一帧（两场）的高；
// - 存储格式码（DMA_CONFIG1 [15:12]）：RGB 0、4:2:0 2、4:2:2 4、4:4:4 6
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:64-73、:1147-1170]；
// - DMA_CONFIG6 的 RB_SWAP_EN（bit9，TRM 的正式名称 uv_swap_en）：4:2:2 不置，其余置（主线
//   按 V4L2 的 NV16 判断，NV16 即 4:2:2）
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1181-1186]；
// - 行标志行号：逐行为高 ÷ 2，隔行为高 ÷ 4，与主线驱动相同
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1636-1645]；
// - 缓冲字节数按 64 KB 向上取整（主线设备树为帧缓冲预留 64 KB 对齐的连续内存）。
// 返回"不支持"的原因码（HRX_UNSUPPORTED_*，与 HrxSignalUnsupported 同一套）：0 为支持；未锁定为
// HRX_UNSUPPORTED_NOT_LOCKED；其余是 HrxSignalLayoutReason 的结果（宽、高、宽高的奇偶、位深、色彩格式）。
// 调用方按它写拒绝日志。不支持时 *Out 不填。像素时钟、EOTF 与色度不影响布局，由 HrxSignalUnsupported
// 判；它的判定包含本函数的各项，HrxSignalUnsupported 为 0 的已锁定信号，本函数一定算得出布局。
// 依据的信号描述字段：Locked、Width、Height（隔行时是帧高）、Interlaced、ColorFormat、BitDepth。

// 行距的对齐：一行的字节数按 64 字节向上取整。
#define HRX_FRAME_ALIGN 64u

// 一块缓冲的字节数按 64 KB 向上取整。最大一块 4096×2160 是 26 542 080 字节（405 × 64 KB），
// 乘法不越 uint32。
#define HRX_FRAME_BUF_ROUND 0x10000u

typedef struct {
    uint32_t StoreFormat; // DMA_CONFIG1 [15:12] 的存储格式码
    uint32_t UvSwapEn;    // DMA_CONFIG6 bit9 的取值：1 = 置位，0 = 清位
    uint32_t YStride;     // Y 平面行距（字节）
    uint32_t UvOffset;    // UV 平面起点相对缓冲起点的偏移（字节）；RGB 为 0
    uint32_t UvStride;    // UV 平面行距（字节）；RGB 为 0
    uint32_t UvRows;      // UV 平面的行数；RGB 为 0
    uint32_t BufferBytes; // 一块缓冲的字节数（按 64 KB 向上取整）
    uint32_t LineFlag;    // DMA_CONFIG7 的行标志行号
    uint32_t Width;       // 输入信号的有效宽（缓冲池分配失败的日志用）
    uint32_t Height;      // 输入信号的有效高，隔行时是帧高（同上）
    uint32_t ColorFormat; // 输入信号的色彩格式（HRX_COLOR_FMT_*，同上）
} HRX_FRAME_LAYOUT;

static __inline uint32_t HrxFrameAlign64(uint32_t Bytes)
{
    return (Bytes + (HRX_FRAME_ALIGN - 1u)) & ~(HRX_FRAME_ALIGN - 1u);
}

static __inline uint32_t HrxFrameBufRound(uint32_t Bytes)
{
    return (Bytes + (HRX_FRAME_BUF_ROUND - 1u)) & ~(HRX_FRAME_BUF_ROUND - 1u);
}

static __inline uint32_t HrxFrameLayoutCompute(const HRX_SIGNAL *Sig, HRX_FRAME_LAYOUT *Out)
{
    uint32_t store, uvSwap, yStride, uvStride, uvRows, yBytes, uvBytes, reason;

    if (Sig->Locked == 0u) {
        return HRX_UNSUPPORTED_NOT_LOCKED;
    }
    reason = HrxSignalLayoutReason(Sig);
    if (reason != HRX_UNSUPPORTED_NONE) {
        return reason;
    }

    switch (Sig->ColorFormat) {
    case HRX_COLOR_FMT_RGB:
        store = 0u;
        uvSwap = 1u;
        yStride = HrxFrameAlign64(Sig->Width * 3u);
        uvStride = 0u;
        uvRows = 0u;
        break;
    case HRX_COLOR_FMT_444:
        store = 6u;
        uvSwap = 1u;
        yStride = HrxFrameAlign64(Sig->Width);
        uvStride = HrxFrameAlign64(Sig->Width * 2u);
        uvRows = Sig->Height;
        break;
    case HRX_COLOR_FMT_422:
        store = 4u;
        uvSwap = 0u;
        yStride = HrxFrameAlign64(Sig->Width);
        uvStride = HrxFrameAlign64(Sig->Width);
        uvRows = Sig->Height;
        break;
    case HRX_COLOR_FMT_420:
        store = 2u;
        uvSwap = 1u;
        yStride = HrxFrameAlign64(Sig->Width);
        uvStride = HrxFrameAlign64(Sig->Width);
        uvRows = Sig->Height / 2u;
        break;
    default:
        return HRX_UNSUPPORTED_COLOR_FORMAT;
    }

    yBytes = yStride * Sig->Height;
    uvBytes = uvStride * uvRows;
    Out->StoreFormat = store;
    Out->UvSwapEn = uvSwap;
    Out->YStride = yStride;
    Out->UvOffset = (uvRows != 0u) ? yBytes : 0u;
    Out->UvStride = uvStride;
    Out->UvRows = uvRows;
    Out->BufferBytes = HrxFrameBufRound(yBytes + uvBytes);
    Out->LineFlag = (Sig->Interlaced != 0u) ? (Sig->Height / 4u) : (Sig->Height / 2u);
    Out->Width = Sig->Width;
    Out->Height = Sig->Height;
    Out->ColorFormat = Sig->ColorFormat;
    return HRX_UNSUPPORTED_NONE;
}

// =====================================================================================================================
// 画面判读（HRX-CAP-FDMA-FRAME：[HRX-CAP-FDMA] 的"画面由程序判"）
// =====================================================================================================================
// 自检与 FRAME 导出前的毒值覆盖、覆盖率、行相关、量化越界、网格哈希与两帧比较。都是纯函数，主机单测
// test\hosttest_hrx.c 用合成帧覆盖（正确布局、行距少 64 字节、UV 互换、末 10 行没写、毒值残留、随机噪声）。

// 毒值只写在 Y 与 UV 平面的首、中、末行。新分配或复用缓冲池时都由 HrxBufPoolEnsure 在 DMA 打开之前
// 写入毒值，写之后清缓存；导出取到块后先失效缓存再数残留，残留为 0 才说明这些行被 DMA 写满。
// 毒值是一段正常画面不会连续出现的 4 字节签名 DE AD BE EF（循环写进整行，从行首对齐）。单字节的灰色
// （例如 BGR 的 165 = 0xA5）几乎整行相同，单字节毒值会把正常画面误判成残留；按签名且连续长度达到
// HRX_FRAME_POISON_MIN_RUN 才判残留，单个或少量偶然出现的签名不算。
#define HRX_FRAME_POISON_B0        0xDEu
#define HRX_FRAME_POISON_B1        0xADu
#define HRX_FRAME_POISON_B2        0xBEu
#define HRX_FRAME_POISON_B3        0xEFu
#define HRX_FRAME_POISON_MIN_RUN   16u
#define HRX_FRAME_POISON_ROW_COUNT 3u
// 行相关比较的两个额外偏移（行起点的字节偏移）：0 与一个 64 字节对齐单位。正确布局时最小值在 0；
// 行距少 64 字节时在 64（按 64 字节平移恰好补偿）。
#define HRX_FRAME_ROW_SHIFT        64u
// 行相关与网格统计的抽样步长：行 4、列 8。开发板 1080p 帧的数值按同一步长算（见 hosttest 的注释）。
#define HRX_FRAME_ROW_STEP         4u
#define HRX_FRAME_COL_STEP         8u

// 一行 Y 平面的有效字节数（BGR24 是 3 字节/像素，其余灰度 1 字节/像素）。
static __inline uint32_t HrxFrameYRowBytes(const HRX_FRAME_LAYOUT *Layout)
{
    if (Layout == NULL || Layout->Width == 0u) {
        return 0u;
    }
    return (Layout->StoreFormat == 0u) ? (Layout->Width * 3u) : Layout->Width;
}

// 一行 UV 平面的有效字节数（Cb、Cr 交替）：4:4:4 是 2 字节/像素，4:2:2 与 4:2:0 是 1 字节/像素对。
static __inline uint32_t HrxFrameUvRowBytes(const HRX_FRAME_LAYOUT *Layout)
{
    if (Layout == NULL || Layout->UvRows == 0u || Layout->Width == 0u) {
        return 0u;
    }
    return (Layout->ColorFormat == HRX_COLOR_FMT_444) ? (Layout->Width * 2u) : Layout->Width;
}

// 一个像素的亮度：BGR24 按 (77 R + 150 G + 29 B) >> 8（与 HrxFrameLumaProbe 同一近似），其余格式取 Y。
static __inline uint32_t HrxFrameLumaAt(const uint8_t *Buf, uint64_t Off, uint32_t StoreFormat)
{
    if (StoreFormat == 0u) {
        return (77u * Buf[Off + 2u] + 150u * Buf[Off + 1u] + 29u * Buf[Off]) >> 8;
    }
    return Buf[Off];
}

// 首、中、末行的行号（按 Rows 去重，返回个数；Rows 为 0 时返回 0）。
static __inline uint32_t HrxFramePoisonRows(uint32_t Rows, uint32_t *Out)
{
    uint32_t n = 0u;
    uint32_t r;

    if (Rows == 0u) {
        return 0u;
    }
    for (r = 0u; r < HRX_FRAME_POISON_ROW_COUNT; r++) {
        uint32_t y = (r == 0u) ? 0u : ((r == 1u) ? (Rows / 2u) : (Rows - 1u));
        uint32_t k;
        uint32_t dup = 0u;

        for (k = 0u; k < n; k++) {
            if (Out[k] == y) {
                dup = 1u;
            }
        }
        if (dup == 0u) {
            Out[n++] = y;
        }
    }
    return n;
}

// 毒值签名的第 i 个字节（DE AD BE EF 循环）。
static __inline uint8_t HrxFramePoisonByteAt(uint32_t i)
{
    switch (i & 3u) {
    case 0u: return (uint8_t)HRX_FRAME_POISON_B0;
    case 1u: return (uint8_t)HRX_FRAME_POISON_B1;
    case 2u: return (uint8_t)HRX_FRAME_POISON_B2;
    default: return (uint8_t)HRX_FRAME_POISON_B3;
    }
}

// 一段字节里连续匹配毒值签名、且长度达到 HRX_FRAME_POISON_MIN_RUN 的字节数。以字节为单位滑动查找
// （写入从行首对齐），单个或少量偶然出现的签名不计。
static __inline uint32_t HrxFramePoisonRunBytes(const uint8_t *P, uint32_t Bytes)
{
    uint32_t i = 0u;
    uint32_t left = 0u;

    if (P == NULL) {
        return 0u;
    }
    while (i + 4u <= Bytes) {
        if (P[i] == (uint8_t)HRX_FRAME_POISON_B0 && P[i + 1u] == (uint8_t)HRX_FRAME_POISON_B1 &&
            P[i + 2u] == (uint8_t)HRX_FRAME_POISON_B2 && P[i + 3u] == (uint8_t)HRX_FRAME_POISON_B3) {
            uint32_t start = i;

            while (i + 4u <= Bytes &&
                   P[i] == (uint8_t)HRX_FRAME_POISON_B0 && P[i + 1u] == (uint8_t)HRX_FRAME_POISON_B1 &&
                   P[i + 2u] == (uint8_t)HRX_FRAME_POISON_B2 && P[i + 3u] == (uint8_t)HRX_FRAME_POISON_B3) {
                i += 4u;
            }
            if (i - start >= HRX_FRAME_POISON_MIN_RUN) {
                left += (i - start);
            }
        } else {
            i++;
        }
    }
    return left;
}

// 把毒值写进 Y 与 UV 平面的首、中、末行的有效字节（不写行距填充，不改可见区域以外的字节）。
// 返回写入的字节数（供调用方记一行 STAT）。
static __inline uint32_t HrxFramePoisonFill(uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t yBytes;
    uint32_t uvBytes;
    uint32_t rows[HRX_FRAME_POISON_ROW_COUNT];
    uint32_t n;
    uint32_t r;
    uint32_t i;
    uint32_t written = 0u;

    if (Buf == NULL || Layout == NULL || Bytes == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    uvBytes = HrxFrameUvRowBytes(Layout);
    n = HrxFramePoisonRows(Layout->Height, rows);
    for (r = 0u; r < n; r++) {
        uint64_t off = (uint64_t)rows[r] * Layout->YStride;

        if (off + yBytes > (uint64_t)Bytes) {
            continue;
        }
        for (i = 0u; i < yBytes; i++) {
            Buf[off + i] = HrxFramePoisonByteAt(i);
        }
        written += yBytes;
    }
    if (uvBytes != 0u) {
        n = HrxFramePoisonRows(Layout->UvRows, rows);
        for (r = 0u; r < n; r++) {
            uint64_t off = (uint64_t)Layout->UvOffset + (uint64_t)rows[r] * Layout->UvStride;

            if (off + uvBytes > (uint64_t)Bytes) {
                continue;
            }
            for (i = 0u; i < uvBytes; i++) {
                Buf[off + i] = HrxFramePoisonByteAt(i);
            }
            written += uvBytes;
        }
    }
    return written;
}

// 毒值覆盖会写进的总字节数（Y 与 UV 平面的首、中、末行，按 Rows 去重；布局不适用时 0）。
// 与 HrxFramePoisonFill 的写入范围一致，供 FRAME 出参的 PoisonBytes 使用。
static __inline uint32_t HrxFramePoisonBytes(const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t yBytes;
    uint32_t uvBytes;
    uint32_t rows[HRX_FRAME_POISON_ROW_COUNT];
    uint32_t ny;
    uint32_t nu;

    if (Layout == NULL || Layout->Width == 0u || Layout->Height == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    uvBytes = HrxFrameUvRowBytes(Layout);
    ny = HrxFramePoisonRows(Layout->Height, rows);
    nu = (uvBytes != 0u) ? HrxFramePoisonRows(Layout->UvRows, rows) : 0u;
    return yBytes * ny + uvBytes * nu;
}

// 数毒值残留：首、中、末行里仍连续成段（≥ HRX_FRAME_POISON_MIN_RUN 字节）的签名覆盖字节数。调用方先失效缓存再调用。
// 返回残留字节数；*Checked 带出检查的字节数（0 表示缓冲或布局不适用）。
static __inline uint32_t HrxFramePoisonLeft(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                            uint32_t *Checked)
{
    uint32_t yBytes;
    uint32_t uvBytes;
    uint32_t rows[HRX_FRAME_POISON_ROW_COUNT];
    uint32_t n;
    uint32_t r;
    uint32_t left = 0u;
    uint32_t checked = 0u;

    *Checked = 0u;
    if (Buf == NULL || Layout == NULL || Bytes == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    uvBytes = HrxFrameUvRowBytes(Layout);
    n = HrxFramePoisonRows(Layout->Height, rows);
    for (r = 0u; r < n; r++) {
        uint64_t off = (uint64_t)rows[r] * Layout->YStride;

        if (off + yBytes > (uint64_t)Bytes) {
            continue;
        }
        checked += yBytes;
        left += HrxFramePoisonRunBytes(Buf + off, yBytes);
    }
    if (uvBytes != 0u) {
        n = HrxFramePoisonRows(Layout->UvRows, rows);
        for (r = 0u; r < n; r++) {
            uint64_t off = (uint64_t)Layout->UvOffset + (uint64_t)rows[r] * Layout->UvStride;

            if (off + uvBytes > (uint64_t)Bytes) {
                continue;
            }
            checked += uvBytes;
            left += HrxFramePoisonRunBytes(Buf + off, uvBytes);
        }
    }
    *Checked = checked;
    return left;
}

// 指定平面（0 = Y，1 = UV）与行号的残留毒值：行越界或缓冲不适用时返回 0。驱动按首、中、末行分别
// 调用，写进 FRAME 出参的六项，工具据此定位是哪一行的哪一侧（plane=Y|UV）。
static __inline uint32_t HrxFramePoisonRowLeft(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                               uint32_t Plane, uint32_t Row)
{
    uint32_t rowBytes;
    uint64_t off;

    if (Buf == NULL || Layout == NULL || Layout->Width == 0u) {
        return 0u;
    }
    if (Plane == 0u) {
        rowBytes = HrxFrameYRowBytes(Layout);
        off = (uint64_t)Row * Layout->YStride;
    } else {
        rowBytes = HrxFrameUvRowBytes(Layout);
        if (rowBytes == 0u || Row >= Layout->UvRows) {
            return 0u;
        }
        off = (uint64_t)Layout->UvOffset + (uint64_t)Row * Layout->UvStride;
    }
    if (rowBytes == 0u) {
        return 0u;
    }
    if (Plane == 0u && Row >= Layout->Height) {
        return 0u;
    }
    if (off + rowBytes > (uint64_t)Bytes) {
        return 0u;
    }
    return HrxFramePoisonRunBytes(Buf + off, rowBytes);
}

// 行覆盖率（千分比）：Y 平面每一行的有效字节里至少有一个非零字节就算该行被写。全零帧为 0，
// 正常写出整帧为 1000（frame-a.bmp 实测 1000）。
static __inline uint32_t HrxFrameCoverage(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t yBytes;
    uint32_t rows = 0u;
    uint32_t filled = 0u;
    uint32_t y;
    uint32_t i;

    if (Buf == NULL || Layout == NULL || Layout->Height == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    if (yBytes == 0u) {
        return 0u;
    }
    for (y = 0u; y < Layout->Height; y++) {
        uint64_t off = (uint64_t)y * Layout->YStride;
        uint32_t any = 0u;

        if (off + yBytes > (uint64_t)Bytes) {
            break;
        }
        for (i = 0u; i < yBytes; i++) {
            if (Buf[off + i] != 0u) {
                any = 1u;
                break;
            }
        }
        rows++;
        filled += any;
    }
    return (rows != 0u) ? ((filled * 1000u) / rows) : 0u;
}

// 相邻行在额外字节偏移 Shift 下的平均绝对亮度差（千分比）。行步长 4、列步长 8（与开发板脚本一致）。
// 返回采样点数；*Milli 是平均值 × 1000（四舍五入的整数）。
static __inline uint32_t HrxFrameRowDiff(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                         uint32_t Shift, uint32_t *Milli)
{
    uint64_t sum = 0u;
    uint32_t n = 0u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t y;
    uint32_t x;

    *Milli = 0u;
    if (Buf == NULL || Layout == NULL || Layout->Width == 0u || Layout->Height < 2u) {
        return 0u;
    }
    for (y = 0u; y + 1u < Layout->Height; y += HRX_FRAME_ROW_STEP) {
        uint64_t off0 = (uint64_t)y * Layout->YStride;
        uint64_t off1 = (uint64_t)(y + 1u) * Layout->YStride + Shift;

        if (off0 + HrxFrameYRowBytes(Layout) > (uint64_t)Bytes) {
            break;
        }
        for (x = 0u; x + HRX_FRAME_COL_STEP <= Layout->Width; x += HRX_FRAME_COL_STEP) {
            uint64_t b0 = off0 + (uint64_t)x * px;
            uint64_t b1 = off1 + (uint64_t)x * px;
            uint32_t a;
            uint32_t b;

            if (b0 + px > (uint64_t)Bytes || b1 + px > (uint64_t)Bytes) {
                continue;
            }
            a = HrxFrameLumaAt(Buf, b0, Layout->StoreFormat);
            b = HrxFrameLumaAt(Buf, b1, Layout->StoreFormat);
            sum += (a > b) ? (a - b) : (b - a);
            n++;
        }
    }
    if (n == 0u) {
        return 0u;
    }
    *Milli = (uint32_t)((sum * 1000u + (uint64_t)n / 2u) / (uint64_t)n);
    return n;
}

// 行相关：在 0 与 64 字节两个额外偏移里取平均差较小的那个。返回该偏移（0 或 HRX_FRAME_ROW_SHIFT），
// *Milli 带出对应的平均差（千分比）。正确布局时返回 0；行距少 64 字节时返回 64。
static __inline uint32_t HrxFrameRowOffset(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                           uint32_t *Milli)
{
    uint32_t d0;
    uint32_t d64;

    (void)HrxFrameRowDiff(Buf, Bytes, Layout, 0u, &d0);
    (void)HrxFrameRowDiff(Buf, Bytes, Layout, HRX_FRAME_ROW_SHIFT, &d64);
    if (d64 < d0) {
        *Milli = d64;
        return HRX_FRAME_ROW_SHIFT;
    }
    *Milli = d0;
    return 0u;
}

// 量化越界比例（千分比）：Y 平面按行 4、列 8 抽样，亮度小于 16 或大于 235 的点占的比例。
// 只记录，不设门槛。BGR24 是全范围（0～255），不统计越界（返回 0）。
static __inline uint32_t HrxFrameRangeOut(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint64_t out = 0u;
    uint32_t n = 0u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t y;
    uint32_t x;

    if (Buf == NULL || Layout == NULL || Layout->StoreFormat == 0u || Layout->Width == 0u) {
        return 0u;
    }
    for (y = 0u; y < Layout->Height; y += HRX_FRAME_ROW_STEP) {
        uint64_t off = (uint64_t)y * Layout->YStride;

        if (off + HrxFrameYRowBytes(Layout) > (uint64_t)Bytes) {
            break;
        }
        for (x = 0u; x < Layout->Width; x += HRX_FRAME_COL_STEP) {
            uint64_t b = off + (uint64_t)x * px;
            uint32_t luma;

            if (b + px > (uint64_t)Bytes) {
                continue;
            }
            luma = HrxFrameLumaAt(Buf, b, Layout->StoreFormat);
            if (luma < 16u || luma > 235u) {
                out++;
            }
            n++;
        }
    }
    return (n != 0u) ? ((uint32_t)((out * 1000u) / (uint64_t)n)) : 0u;
}

// 16×9 网格取点亮度的 FNV-1a 32 位哈希（只记录：同一窗口里两次导出相同即画面没动）。
// 取点位置与 HrxFrameLumaProbe 相同（每格中心）。
static __inline uint32_t HrxFrameGridHash(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t h = 2166136261u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t r;
    uint32_t c;

    if (Buf == NULL || Layout == NULL || Layout->Width == 0u || Layout->Height == 0u) {
        return 0u;
    }
    for (r = 0u; r < HRX_FRAME_PROBE_ROWS; r++) {
        uint32_t y = (uint32_t)(((uint64_t)(2u * r + 1u) * Layout->Height) / (2u * HRX_FRAME_PROBE_ROWS));

        for (c = 0u; c < HRX_FRAME_PROBE_COLS; c++) {
            uint32_t x = (uint32_t)(((uint64_t)(2u * c + 1u) * Layout->Width) / (2u * HRX_FRAME_PROBE_COLS));
            uint64_t b = (uint64_t)y * Layout->YStride + (uint64_t)x * px;
            uint32_t luma;

            if (b + px > (uint64_t)Bytes) {
                continue;
            }
            luma = HrxFrameLumaAt(Buf, b, Layout->StoreFormat);
            h = (h ^ luma) * 16777619u;
        }
    }
    return h;
}

// 两帧原始块（同布局）的像素差异（千分比）：Y 平面按行 4、列 8 抽样，亮度差大于 8 的点算不同。
// 画面在动（连续两块不同）时转换对照判 SKIP 并写这个比例。
static __inline uint32_t HrxFrameCompare(const uint8_t *A, const uint8_t *B, uint32_t Bytes,
                                         const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t changed = 0u;
    uint32_t n = 0u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t y;
    uint32_t x;

    if (A == NULL || B == NULL || Layout == NULL || Layout->Width == 0u) {
        return 0u;
    }
    for (y = 0u; y < Layout->Height; y += HRX_FRAME_ROW_STEP) {
        uint64_t off = (uint64_t)y * Layout->YStride;

        if (off + HrxFrameYRowBytes(Layout) > (uint64_t)Bytes) {
            break;
        }
        for (x = 0u; x < Layout->Width; x += HRX_FRAME_COL_STEP) {
            uint64_t b = off + (uint64_t)x * px;
            uint32_t a;
            uint32_t c;
            uint32_t d;

            if (b + px > (uint64_t)Bytes) {
                continue;
            }
            a = HrxFrameLumaAt(A, b, Layout->StoreFormat);
            c = HrxFrameLumaAt(B, b, Layout->StoreFormat);
            d = (a > c) ? (a - c) : (c - a);
            if (d > 8u) {
                changed++;
            }
            n++;
        }
    }
    return (n != 0u) ? ((changed * 1000u) / n) : 0u;
}

// 两段同样长度的字节里不同的字节数；*FirstOff 是第一个不同的偏移（没有时 0xFFFFFFFF）。
static __inline uint32_t HrxFrameByteDiff(const uint8_t *A, const uint8_t *B, uint32_t Bytes, uint32_t *FirstOff)
{
    uint32_t diff = 0u;
    uint32_t i;

    *FirstOff = 0xFFFFFFFFu;
    if (A == NULL || B == NULL) {
        return 0u;
    }
    for (i = 0u; i < Bytes; i++) {
        if (A[i] != B[i]) {
            if (diff == 0u) {
                *FirstOff = i;
            }
            diff++;
        }
    }
    return diff;
}

// 连续两帧的新鲜与序号：第二帧的序号与 ISR 时刻都严格大于第一帧才返回 1（相等即不通过）。
static __inline uint32_t HrxFrameFresh(uint64_t FirstSeq, uint64_t FirstIsr, uint64_t NextSeq, uint64_t NextIsr)
{
    return (NextSeq > FirstSeq && NextIsr > FirstIsr) ? 1u : 0u;
}

// =====================================================================================================================
// 缓冲状态机（HRX-CAP-FDMA-DMA：[HRX-CAP-FDMA] 的"缓冲状态机"两张表）
// =====================================================================================================================

// DMA_STATUS1 的事件位：位同 DMA_CONFIG4（registers.md"帧 DMA 与 EDID 寄存器"表；DMA_STATUS1
// 是 dma 中断的状态寄存器，ISR 把它按位或进事件变量，DPC 取出后整字输入 HrxRingOnEvents）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:287-295]。
// DMA_STATUS10 不是中断状态，它的读数不进 HrxRingOnEvents（两份 Linux 驱动只用它的 bit3 判锁定）。
#define HRX_DMA_EVT_BUS_ERROR       0x00000001u // bit0 总线错误
#define HRX_DMA_EVT_FIFO_UNDERFLOW  0x00000002u // bit1 FIFO 下溢
#define HRX_DMA_EVT_FIFO_OVERFLOW   0x00000004u // bit2 FIFO 上溢
#define HRX_DMA_EVT_AXI_UNFINISHED  0x00000020u // bit5 末帧总线写未完成
#define HRX_DMA_EVT_LOCK_LOST       0x00000040u // bit6 锁定丢失
#define HRX_DMA_EVT_DMA_IDLE        0x00000080u // bit7 DMA 空闲
#define HRX_DMA_EVT_LINE_FLAG       0x00000100u // bit8 行标志
// 要求停止 DMA 的事件位：两位都置输出的 StopDma，DPC 关 DMA 并写一行日志。末帧总线写未完成
// 没有单独的计数（七个计数里没有它），只置这一位。
#define HRX_DMA_EVT_STOP_MASK (HRX_DMA_EVT_BUS_ERROR | HRX_DMA_EVT_AXI_UNFINISHED)
// 把完成的帧标"可能不完整"的事件位：两位各计一次，共用一个待标记标志。
#define HRX_DMA_EVT_INCOMPLETE_MASK (HRX_DMA_EVT_FIFO_OVERFLOW | HRX_DMA_EVT_FIFO_UNDERFLOW)

// 缓冲块的五种状态（[HRX-CAP-FDMA] 的"缓冲状态机"的状态表）。
#define HRX_RING_FREE     0u // 空闲：可以交给 DMA
#define HRX_RING_CURRENT  1u // 当前：地址在 DMA_CONFIG2/3 中，DMA 正在写
#define HRX_RING_NEXT     2u // 下一块：地址已写进 DMA_CONFIG2/3，下一帧开始时生效
#define HRX_RING_DONE     3u // 完成：DMA 已写满一帧，带时刻与序号，等待取走
#define HRX_RING_COPYING  4u // 复制中：引脚正在转换它

// 块数的范围：缓冲池按 4、3、2 块分配（[HRX-CAP-FDMA] 的"数量与分配时机"），状态机按
// 同一范围实现。HrxRingReset 把大于 4 的块数截到 4、把 0 当 1 处理（都不会发生，防越界）。
#define HRX_RING_MAX_BLOCKS 4u

// 硬件开始后的前几帧为全零：DMA 空闲与行标志各自计数，前 6 次不处理（主线 FILTER_FRAME_CNT
// = 6，两个处理函数都按它跳过）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:53、:2007、:2066]。
#define HRX_RING_FILTER_COUNT 6u

// 一块缓冲在状态机里的记录。序号在完成时加 1 后记入（第 1 个完成的是 1）；主线从 0 起且在
// 每次处理 DMA 空闲时加 1（没有完成块的那次也加），本项目只在真有块完成时加 1，其余的
// DMA 空闲计覆盖
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2018、:2038]。
typedef struct {
    uint32_t State;           // HRX_RING_*
    uint64_t Sequence;        // 完成时记下的序号（第几个完成的帧，从 1 起）
    uint64_t IsrTime;         // 完成时刻（ISR 在 DMA 空闲位上记下的中断时刻）
    uint32_t MaybeIncomplete; // 1 = FIFO 上溢或下溢之后完成的帧，可能不完整，取到的调用方丢弃并计丢帧
} HRX_RING_BLOCK;

// 缓冲状态机。DPC 与"取帧""归还"的调用方持 RingLock 后调用（[HRX-CAP-FDMA] 的
// "并发与加锁"：持锁期间只改状态与写两个地址寄存器）；ISR 不调用。"已中止"之后调用方
// 不再喂事件（DMA 已关、中断已清），下一次"开始"先 HrxRingReset。
typedef struct {
    uint32_t Blocks;            // 块数（2～HRX_RING_MAX_BLOCKS，分配降级后可能是 2 或 3）
    uint32_t Stopping;          // 1 = 停止中（"停止"置位，等最后一次中断；DPC 看它置完成事件）
    uint32_t Aborted;           // 1 = 已中止（HrxRingAbort 置位）
    uint32_t PendingIncomplete; // 1 = FIFO 上溢或下溢已发生，下一个完成的块要带"可能不完整"
    uint64_t CompletedFrames;   // 完成帧数；也是最新完成块的序号
    uint64_t LineFlagCount;     // 行标志事件的次数（含前 6 次不处理的）
    uint64_t DmaIdleCount;      // DMA 空闲事件的次数（同上）
    uint64_t Dropped;           // 丢帧总计数（含缓冲环回收/跳过与引脚侧丢弃）
    uint64_t DropRing;          // 缓冲环内部丢帧计数（行标志回收最旧完成块与取帧跳过旧完成块）
    uint64_t Overwrite;         // 覆盖计数
    uint64_t FifoOverflow;      // FIFO 上溢计数
    uint64_t FifoUnderflow;     // FIFO 下溢计数
    uint64_t BusError;          // 总线错误计数
    uint64_t LockLost;          // 锁定丢失计数
    HRX_RING_BLOCK Block[HRX_RING_MAX_BLOCKS];
} HRX_RING;

// HrxRingOnEvents 的输出：调用方（DPC）按它写 DMA_CONFIG2/3、关 DMA、唤醒信号线程、交付帧。
typedef struct {
    int WriteBlock;      // 要写进 DMA_CONFIG2/3 的块号；无则 -1
    int DoneBlock;       // 本次新完成的块号；无则 -1
    uint32_t StopDma;    // 1 = 要求停止 DMA（总线错误 bit0、末帧总线写未完成 bit5）
    uint32_t WakeSignal; // 1 = 唤醒信号线程（锁定丢失 bit6）
} HRX_RING_EVENTS;

// HrxRingTake 的输出：取到的帧的序号、时刻与"可能不完整"标记随块号一起交给调用方。
typedef struct {
    uint64_t Sequence;        // 取到的帧的序号
    uint64_t IsrTime;         // 取到的帧的时刻
    uint32_t MaybeIncomplete; // 1 = 可能不完整，调用方丢弃它并计丢帧
} HRX_RING_TAKEN;

// 缓冲释放与取帧的协调状态。调用方持 RingLock 修改：Closed 阻止新的 COPYING，Active 记录
// 已取未还的块数；实际等待由驱动在 PASSIVE_LEVEL 用事件完成，纯函数不接触事件或锁。
typedef struct {
    uint32_t Closed;            // 1 = 资源释放或重新开始期间，不再取新帧
    uint32_t Active;            // 已取未还的 COPYING 块数
} HRX_COPY_GATE;

// 复位：全部块空闲，块 0 为"当前"，计数与标志清零。返回要写进 DMA_CONFIG2/3 的块号 0。
static __inline uint32_t HrxRingReset(HRX_RING *Ring, uint32_t Blocks)
{
    uint32_t i;

    if (Blocks > HRX_RING_MAX_BLOCKS) {
        Blocks = HRX_RING_MAX_BLOCKS;
    }
    if (Blocks == 0u) {
        Blocks = 1u;
    }
    Ring->Blocks = Blocks;
    Ring->Stopping = 0u;
    Ring->Aborted = 0u;
    Ring->PendingIncomplete = 0u;
    Ring->CompletedFrames = 0ull;
    Ring->LineFlagCount = 0ull;
    Ring->DmaIdleCount = 0ull;
    Ring->Dropped = 0ull;
    Ring->DropRing = 0ull;
    Ring->Overwrite = 0ull;
    Ring->FifoOverflow = 0ull;
    Ring->FifoUnderflow = 0ull;
    Ring->BusError = 0ull;
    Ring->LockLost = 0ull;
    for (i = 0u; i < HRX_RING_MAX_BLOCKS; i++) {
        Ring->Block[i].State = HRX_RING_FREE;
        Ring->Block[i].Sequence = 0ull;
        Ring->Block[i].IsrTime = 0ull;
        Ring->Block[i].MaybeIncomplete = 0u;
    }
    Ring->Block[0].State = HRX_RING_CURRENT;
    return 0u;
}

// 找一块处于指定状态、下标最小的块；没有则返回 -1。只在 Ring->Blocks 的范围内找。
static __inline int HrxRingFindState(const HRX_RING *Ring, uint32_t State)
{
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == State) {
            return (int)i;
        }
    }
    return -1;
}

// 找"完成"块中序号最小（最旧）的一块；没有则返回 -1。
static __inline int HrxRingFindOldestDone(const HRX_RING *Ring)
{
    int found = -1;
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == HRX_RING_DONE &&
            (found < 0 || Ring->Block[i].Sequence < Ring->Block[found].Sequence)) {
            found = (int)i;
        }
    }
    return found;
}

// 一个事件是否到了要处理的次数：过了前 6 次，且逐行时（Interlaced 非 0）只在偶数次处理
// （第 2、4、6…次；主线按行标志计数的偶数判定，两个事件成对到达时与各自计数的结果相同）。
static __inline uint32_t HrxRingEventDue(uint64_t Count, uint32_t Interlaced)
{
    return (Count > HRX_RING_FILTER_COUNT && (!Interlaced || (Count & 1ull) == 0ull)) ? 1u : 0u;
}

// 推进缓冲状态机：Status1 是 ISR 累积的 DMA_STATUS1 事件位（HRX_DMA_EVT_*），IsrTime 是
// ISR 记下的时刻，Interlaced 非 0 为隔行信号。输出写 Out。
// 一次调用内的处理次序：
// 1. 错误与提示类事件位（只计数与置输出标志，不改各块的状态）：总线错误（bit0）计数并要求
//    停止；末帧总线写未完成（bit5）要求停止；FIFO 上溢（bit2）、下溢（bit1）各计一次，并把
//    "下一个完成的块"标为"可能不完整"——上溢发生在一帧的写入过程中，状态位要等 DMA_CONFIG5
//    清除才消失，与这一帧的 DMA 空闲同批到达时，正在完成的这一块就是"下一个完成的块"，所以
//    这两位先于 DMA 空闲处理；锁定丢失（bit6）计数并要求唤醒信号线程。
// 2. DMA 空闲（bit7）：有"下一块"时把"当前"改为"完成"（记下时刻与序号，带上"可能不完整"
//    标记并清除待标记标志）、"下一块"改为"当前"；没有"下一块"时硬件继续写当前块，计一次
//    覆盖。没有"当前"块是不变式被破坏（中止之后不应再喂事件），按覆盖处理，避免越界。
// 3. 行标志（bit8）：没有"下一块"时取一块"空闲"；没有空闲块时取序号最小（最旧）的一块
//    "完成"并计一次丢帧，把它改为"下一块"并输出要写地址的块号。既没有空闲也没有完成块时
//    无处可写（覆盖在 DMA 空闲时计数），不改状态。
// 第 2、3 步的次序与主线驱动的中断处理相同：先 DMA 空闲再行标志
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2132-2135]。
// 两个事件各自计数（含不处理的次数），过了前 6 次才处理；隔行时各自只在偶数次处理。
static __inline void HrxRingOnEvents(HRX_RING *Ring, uint32_t Status1, uint64_t IsrTime,
                                     uint32_t Interlaced, HRX_RING_EVENTS *Out)
{
    Out->WriteBlock = -1;
    Out->DoneBlock = -1;
    Out->StopDma = 0u;
    Out->WakeSignal = 0u;

    // 错误与提示类事件位。
    if (Status1 & HRX_DMA_EVT_BUS_ERROR) {
        Ring->BusError++;
        Out->StopDma = 1u;
    }
    if (Status1 & HRX_DMA_EVT_AXI_UNFINISHED) {
        Out->StopDma = 1u;
    }
    if (Status1 & HRX_DMA_EVT_INCOMPLETE_MASK) {
        if (Status1 & HRX_DMA_EVT_FIFO_OVERFLOW) {
            Ring->FifoOverflow++;
        }
        if (Status1 & HRX_DMA_EVT_FIFO_UNDERFLOW) {
            Ring->FifoUnderflow++;
        }
        Ring->PendingIncomplete = 1u;
    }
    if (Status1 & HRX_DMA_EVT_LOCK_LOST) {
        Ring->LockLost++;
        Out->WakeSignal = 1u;
    }

    // DMA 空闲：先于行标志处理（与主线相同）。
    if (Status1 & HRX_DMA_EVT_DMA_IDLE) {
        Ring->DmaIdleCount++;
        if (HrxRingEventDue(Ring->DmaIdleCount, Interlaced)) {
            int next = HrxRingFindState(Ring, HRX_RING_NEXT);
            int cur = HrxRingFindState(Ring, HRX_RING_CURRENT);

            if (next >= 0 && cur >= 0) {
                Ring->CompletedFrames++;
                Ring->Block[cur].State = HRX_RING_DONE;
                Ring->Block[cur].Sequence = Ring->CompletedFrames;
                Ring->Block[cur].IsrTime = IsrTime;
                Ring->Block[cur].MaybeIncomplete = Ring->PendingIncomplete;
                Ring->PendingIncomplete = 0u;
                Out->DoneBlock = cur;
                Ring->Block[next].State = HRX_RING_CURRENT;
            } else {
                // 没有"下一块"：硬件继续写当前块（覆盖）。没有"当前"块时同样按覆盖计。
                Ring->Overwrite++;
            }
        }
    }

    // 行标志。
    if (Status1 & HRX_DMA_EVT_LINE_FLAG) {
        Ring->LineFlagCount++;
        if (HrxRingEventDue(Ring->LineFlagCount, Interlaced)) {
            if (HrxRingFindState(Ring, HRX_RING_NEXT) < 0) {
                int block = HrxRingFindState(Ring, HRX_RING_FREE);

                if (block < 0) {
                    // 没有空闲块：取最旧的完成块当作下一块，丢帧计数加 1。
                    block = HrxRingFindOldestDone(Ring);
                    if (block >= 0) {
                        Ring->Dropped++;
                        Ring->DropRing++;
                    }
                }
                if (block >= 0) {
                    Ring->Block[block].State = HRX_RING_NEXT;
                    Ring->Block[block].MaybeIncomplete = 0u;
                    Out->WriteBlock = block;
                }
            }
        }
    }
}

// 取帧：取序号最大（最新）的一块"完成"改为"复制中"，其余"完成"块回空闲并各计一次丢帧；
// 没有完成块返回 -1。取最新的块使延迟最小（[HRX-CAP-FDMA] 的"缓冲状态机"的"取帧"）。
// 取到的块的序号、时刻与"可能不完整"标记写进 Taken（"可能不完整"的帧由调用方丢弃并计丢帧，
// 本函数不为它计丢帧）。
static __inline int HrxRingTake(HRX_RING *Ring, HRX_RING_TAKEN *Taken)
{
    int best = -1;
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == HRX_RING_DONE &&
            (best < 0 || Ring->Block[i].Sequence > Ring->Block[best].Sequence)) {
            best = (int)i;
        }
    }
    if (best < 0) {
        return -1;
    }
    for (i = 0u; i < Ring->Blocks; i++) {
        if ((int)i != best && Ring->Block[i].State == HRX_RING_DONE) {
            Ring->Block[i].State = HRX_RING_FREE;
            Ring->Block[i].MaybeIncomplete = 0u;
            Ring->Dropped++;
            Ring->DropRing++;
        }
    }
    Taken->Sequence = Ring->Block[best].Sequence;
    Taken->IsrTime = Ring->Block[best].IsrTime;
    Taken->MaybeIncomplete = Ring->Block[best].MaybeIncomplete;
    Ring->Block[best].State = HRX_RING_COPYING;
    return best;
}

// 归还："复制中"的块回空闲。"已中止"时同样回空闲（中止不改变"复制中"的块，由归还或
// 复位收尾）。块号不在范围内或不在"复制中"时不动（调用方不会这样做，防越界）。
static __inline void HrxRingReturn(HRX_RING *Ring, uint32_t Block)
{
    if (Block < Ring->Blocks && Ring->Block[Block].State == HRX_RING_COPYING) {
        Ring->Block[Block].State = HRX_RING_FREE;
        Ring->Block[Block].MaybeIncomplete = 0u;
    }
}

// 带释放协调的取帧与归还，调用方持 RingLock。取帧成功才增加活动计数；关闭后没有完成帧
// 与有待处理帧一样返回 -1，但清零 Taken，调用方仍可安全地走无帧/黑帧判定。
static __inline int HrxRingTakeTracked(HRX_RING *Ring, HRX_COPY_GATE *Gate,
                                       HRX_RING_TAKEN *Taken)
{
    int block;

    Taken->Sequence = 0ull;
    Taken->IsrTime = 0ull;
    Taken->MaybeIncomplete = 0u;
    if (Gate->Closed != 0u) {
        return -1;
    }
    block = HrxRingTake(Ring, Taken);
    if (block >= 0) {
        Gate->Active++;
    }
    return block;
}

// 返回 1 表示本次有效归还是最后一次活动复制，驱动应在锁内把完成事件置位。无效重复归还
// 或计数不变式已被破坏时不递减，避免无符号下溢让释放方永久等待。
static __inline uint32_t HrxRingReturnTracked(HRX_RING *Ring, HRX_COPY_GATE *Gate, uint32_t Block)
{
    if (Block >= Ring->Blocks || Ring->Block[Block].State != HRX_RING_COPYING || Gate->Active == 0u) {
        return 0u;
    }
    HrxRingReturn(Ring, Block);
    Gate->Active--;
    return (Gate->Active == 0u) ? 1u : 0u;
}

// 关闭与打开都在 RingLock 内执行。关闭返回仍需等待的活动复制数；已经关闭时重复调用安全。
static __inline uint32_t HrxCopyGateClose(HRX_COPY_GATE *Gate)
{
    Gate->Closed = 1u;
    return Gate->Active;
}

static __inline void HrxCopyGateOpen(HRX_COPY_GATE *Gate)
{
    Gate->Closed = 0u;
}

// 中止：除"复制中"外全部回空闲，置"已中止"。"复制中"的块由归还或复位完成。中止之后
// 不再输入事件；下一次"开始"先 HrxRingReset。
static __inline void HrxRingAbort(HRX_RING *Ring)
{
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State != HRX_RING_COPYING) {
            Ring->Block[i].State = HRX_RING_FREE;
            Ring->Block[i].MaybeIncomplete = 0u;
        }
    }
    Ring->Aborted = 1u;
}

// 进入 RUN 前丢弃预热或暂停期间留在环中未被消费的完成块（回 FREE，不计丢帧），
// 使进入 RUN 后的首帧是新到达的实时画面，不改动 CURRENT、NEXT 与 COPYING 块，也保留
// 已通过的前 6 帧过滤计数与单调序号。ResetWarmupCounters 非 0 时（首次进入 RUN，尚未交出
// 任何帧），一并清零预热期间产生的完成、丢帧与覆盖计数，避免开流前预热溢出污染统计。
static __inline uint32_t HrxRingDiscardDone(HRX_RING *Ring, uint32_t ResetWarmupCounters)
{
    uint32_t i;
    uint32_t discarded = 0u;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == HRX_RING_DONE) {
            Ring->Block[i].State = HRX_RING_FREE;
            Ring->Block[i].MaybeIncomplete = 0u;
            discarded++;
        }
    }
    if (ResetWarmupCounters != 0u) {
        Ring->CompletedFrames = 0ull;
        Ring->Dropped = 0ull;
        Ring->DropRing = 0ull;
        Ring->Overwrite = 0ull;
    }
    return discarded;
}

// ---- 可缓存帧缓冲的缓存维护协调（HRX-CAP-FDMA-CACHE）----
// ARM64 缓存行按 64 字节计：1920x1080 BGR24 单块 6,225,920 字节对应 97,280 条缓存行。
// 当 HRX0 的 _CCA 为 0 时，接收控制器 DMA 不经缓存一致互连，CPU 还可能在 DMA 写入期间投机预取
// 可缓存映射的缓存行。由于除分配时一次清零外 CPU 严格只读帧缓冲像素、绝不产生脏行，ARMv8-A
// 干净缓存行逐出不会回写 DRAM，因此只需两次定位维护即可闭合脏行回写与投机预取污染：
// 1. 分配清零后交给硬件 DMA 之前做一次整块维护（HRX_CACHE_SYNC_FOR_DEVICE），清刷初始化留下的
//    脏行并标记为已清脏；后续复用池或冷启动紧接着调 HrxDmaCachePreparePool 时跳过已清脏块，消除双刷；
// 2. DMA 完成之后、CPU 读取帧缓冲转换或导出之前做一次整块失效维护（HRX_CACHE_SYNC_FOR_CPU），
//    失效旧干净行与 DMA 期间的投机预取行；读完归还前不再重复刷写。
#define HRX_CACHE_LINE_BYTES      64u
#define HRX_CACHE_SYNC_FOR_DEVICE 0u
#define HRX_CACHE_SYNC_FOR_CPU    1u

#define HRX_CACHE_STATE_UNSYNCED  0u  // 刚分配清零，CPU 缓存可能含脏行，交给 DMA 前须清刷一次
#define HRX_CACHE_STATE_CLEAN     1u  // 已清脏，CPU 此后严格只读，不再产生脏行

typedef void (*HRX_CACHE_SYNC_FN)(void *Context, uint32_t Block, uint32_t Bytes, uint32_t Op);

typedef struct {
    uint32_t Blocks;
    uint32_t BlockBytes;
    uint32_t State[HRX_RING_MAX_BLOCKS];
} HRX_DMA_CACHE_TRACKER;

// 计算给定字节数按 64 字节缓存行向上取整的维护条数。
static __inline uint32_t HrxCacheLineCount(uint32_t Bytes)
{
    if (Bytes == 0u) {
        return 0u;
    }
    return (uint32_t)(((uint64_t)Bytes + (uint64_t)HRX_CACHE_LINE_BYTES - 1ull) /
                      (uint64_t)HRX_CACHE_LINE_BYTES);
}

static __inline void HrxDmaCacheInit(HRX_DMA_CACHE_TRACKER *Tracker, uint32_t Blocks, uint32_t BlockBytes)
{
    uint32_t i;

    if (Blocks > HRX_RING_MAX_BLOCKS) {
        Blocks = HRX_RING_MAX_BLOCKS;
    }
    Tracker->Blocks = Blocks;
    Tracker->BlockBytes = BlockBytes;
    for (i = 0u; i < HRX_RING_MAX_BLOCKS; i++) {
        Tracker->State[i] = HRX_CACHE_STATE_UNSYNCED;
    }
}

// 缓冲池分配后或 DMA 开始前：仅对尚未清脏（UNSYNCED）的块做整块维护并标记为已清脏。
// 已清脏的块在冷启动紧邻调用或池复用时直接跳过，避免整池重复清刷。
static __inline void HrxDmaCachePreparePool(HRX_DMA_CACHE_TRACKER *Tracker, HRX_CACHE_SYNC_FN SyncFn,
                                            void *Context)
{
    uint32_t i;

    for (i = 0u; i < Tracker->Blocks; i++) {
        if (Tracker->State[i] == HRX_CACHE_STATE_UNSYNCED) {
            if (SyncFn != NULL && Tracker->BlockBytes != 0u) {
                SyncFn(Context, i, Tracker->BlockBytes, HRX_CACHE_SYNC_FOR_DEVICE);
            }
            Tracker->State[i] = HRX_CACHE_STATE_CLEAN;
        }
    }
}

// DMA 帧完成并取走后、CPU 读取之前：对整块缓冲做失效维护，保证读到硬件刚写入 DRAM 的新像素。
static __inline void HrxDmaCacheBeforeCpuRead(HRX_DMA_CACHE_TRACKER *Tracker, uint32_t Block,
                                              HRX_CACHE_SYNC_FN SyncFn, void *Context)
{
    if (Block >= Tracker->Blocks) {
        return;
    }
    if (SyncFn != NULL && Tracker->BlockBytes != 0u) {
        SyncFn(Context, Block, Tracker->BlockBytes, HRX_CACHE_SYNC_FOR_CPU);
    }
    Tracker->State[Block] = HRX_CACHE_STATE_CLEAN;
}

// =====================================================================================================================
// 模式表与交集（HRX-CAP-AVS-FLT：[HRX-CAP-AVS] 的"数据范围""交集处理"两节）
// =====================================================================================================================

// 协商的子类型（数据范围与交集按它判定；与 hrx_conv.h 的 HRX_CONV_OUT_* 数值相同，
// hrx_filter.c 用 C_ASSERT 核对）。顺序即数据范围的顺序：NV12、YUY2、RGB32。
#define HRX_MODE_FMT_NV12  0u
#define HRX_MODE_FMT_YUY2  1u
#define HRX_MODE_FMT_RGB32 2u

// 模式表的模式数上限：EDID 第 1 档声明 15 个模式（第 0 档 13 个）；当前信号不与表中的
// 模式重复（宽高与档位相同时替换它，仍是 15 行），但表外的受支持信号要另插一行，因此
// 上限是第 1 档的 15 加表外一行 = 16。
#define HRX_MODE_MAX 16u

// 一个模式：一张分辨率与一个场频档。帧间隔以 100 ns 为单位（REFERENCE_TIME 同单位）。
// MinFrameInterval 与 MaxFrameInterval 覆盖该档的两个场频（60 与 59.94、30 与 29.97、
// 24 与 23.976；50 与 25 只有一个标称值），容差见 HrxModeTableBuild 的注释。
typedef struct {
    uint32_t Width;            // 宽（偶数）
    uint32_t Height;           // 高（偶数，逐行）
    uint64_t AvgTimePerFrame;  // 标称帧间隔（100 ns）；当前信号的模式是实测帧率
    uint64_t MinFrameInterval; // 应用可请求的最小帧间隔（最高帧率）
    uint64_t MaxFrameInterval; // 应用可请求的最大帧间隔（最低帧率）
} HRX_MODE;

// 模式表：数据范围的行数（每行再乘三种子类型）。Count 是填好的模式数。
typedef struct {
    uint32_t Count;
    HRX_MODE Mode[HRX_MODE_MAX];
} HRX_MODE_TABLE;

// 交集的输出（HrxModeIntersect 填，hrx_filter.c 据它写返回的 KS_DATAFORMAT_VIDEOINFOHEADER）。
typedef struct {
    uint32_t Subtype;         // HRX_MODE_FMT_*
    uint32_t Width;           // 调用方给出的宽（与模式相同）
    uint32_t Height;          // 调用方给出的高
    uint64_t AvgTimePerFrame; // 帧间隔：调用方给的值；调用方为 0（不限帧率）时是模式的标称值
    uint32_t SizeImage;       // biSizeImage（紧密排列）
} HRX_MODE_MATCH;

// HrxModeTableBuild 的返回值。
#define HRX_MODE_TABLE_OK    0u  // 表已生成
#define HRX_MODE_TABLE_SPACE 1u  // Max 放不下生成的模式数（调用方给的容量不足）

// 一个场频档的两种场频（分数表示；50 与 25 没有配对的低场频，低场频与高场频相同）。
// 60 Hz 档的低场频 60000/1001 即 59.94 Hz，其余同理（CTA-861 的像素时钟与总长决定，
// [HRX-CAP-AVS] 的"数据范围"）。
typedef struct {
    uint32_t NumHi; // 高场频的分子（标称值，AvgTimePerFrame 按它取整）
    uint32_t DenHi; // 高场频的分母
    uint32_t NumLo; // 低场频的分子（MinFrameInterval 按高场频、MaxFrameInterval 按低场频）
    uint32_t DenLo; // 低场频的分母
} HRX_MODE_RATE;

static const HRX_MODE_RATE HrxModeRate60 = { 60u, 1u, 60000u, 1001u };
static const HRX_MODE_RATE HrxModeRate50 = { 50u, 1u, 50u, 1u };
static const HRX_MODE_RATE HrxModeRate30 = { 30u, 1u, 30000u, 1001u };
static const HRX_MODE_RATE HrxModeRate25 = { 25u, 1u, 25u, 1u };
static const HRX_MODE_RATE HrxModeRate24 = { 24u, 1u, 24000u, 1001u };

// EDID 声明的模式（[HRX-CAP-AVS] 的"数据范围"：1920×1080 的 60、50、30、25、24 Hz，
// 1280×720 的 60、50 Hz，3840×2160 的 60、50、30、25、24 Hz——其中 60 与 50 仅第 1 档声明，
// 720×480 60 Hz，720×576 50 Hz，640×480 60 Hz）。第 0 档 13 个，第 1 档 15 个。
// ProfileOnly 取 0 的行两档都声明，取 1 的行只有第 1 档声明。
typedef struct {
    uint32_t Width;
    uint32_t Height;
    const HRX_MODE_RATE *Rate;
    uint32_t ProfileOnly;   // 0 = 两档都有，1 = 仅第 1 档
} HRX_MODE_SPEC;

static const HRX_MODE_SPEC HrxEdidModes[] = {
    { 1920u, 1080u, &HrxModeRate60, 0u },
    { 1920u, 1080u, &HrxModeRate50, 0u },
    { 1920u, 1080u, &HrxModeRate30, 0u },
    { 1920u, 1080u, &HrxModeRate25, 0u },
    { 1920u, 1080u, &HrxModeRate24, 0u },
    { 1280u, 720u,  &HrxModeRate60, 0u },
    { 1280u, 720u,  &HrxModeRate50, 0u },
    { 3840u, 2160u, &HrxModeRate60, 1u },
    { 3840u, 2160u, &HrxModeRate50, 1u },
    { 3840u, 2160u, &HrxModeRate30, 0u },
    { 3840u, 2160u, &HrxModeRate25, 0u },
    { 3840u, 2160u, &HrxModeRate24, 0u },
    { 720u,  480u,  &HrxModeRate60, 0u },
    { 720u,  576u,  &HrxModeRate50, 0u },
    { 640u,  480u,  &HrxModeRate60, 0u },
};

// 场频为 Num/Den Hz 时的标称帧间隔 = round(10⁷ × Den / Num)（100 ns 单位；四舍五入：
// 60 Hz 的 166 666.67 取 166 667）。
static __inline uint64_t HrxModeIntervalRound(uint64_t Num, uint64_t Den)
{
    return (Num != 0ull) ? ((10000000ull * Den * 2ull + Num) / (Num * 2ull)) : 0ull;
}

// 模式的最小帧间隔 = floor(高场频间隔 × 0.995)，最大 = ceil(低场频间隔 × 1.005)
// （[HRX-CAP-AVS] 的"数据范围"：CTA-861 允许像素时钟有偏差，实测 1080p60 的帧间隔
// 166 662 低于标称下限 166 666；容差不使相邻两档重叠——60 档上限 167 668 < 50 档下限
// 199 000）。
static __inline uint64_t HrxModeIntervalMin(const HRX_MODE_RATE *Rate)
{
    return (10000000ull * Rate->DenHi * 995ull) / ((uint64_t)Rate->NumHi * 1000ull);
}

static __inline uint64_t HrxModeIntervalMax(const HRX_MODE_RATE *Rate)
{
    uint64_t a = 10000000ull * Rate->DenLo * 1005ull;
    uint64_t b = (uint64_t)Rate->NumLo * 1000ull;

    return (a + b - 1ull) / b;
}

// 一个输出子类型的一帧的字节数（紧密排列）：NV12 为宽 × 高 × 1.5，YUY2 为 × 2，
// RGB32 为 × 4。宽高都是偶数时乘积不越 uint32（最大 3840×2160 的 RGB32 是 33 177 600）。
static __inline uint32_t HrxModeImageBytes(uint32_t Subtype, uint32_t Width, uint32_t Height)
{
    uint64_t bytes = (uint64_t)Width * (uint64_t)Height;

    switch (Subtype) {
    case HRX_MODE_FMT_NV12:  bytes *= 3ull; bytes /= 2ull; break;
    case HRX_MODE_FMT_YUY2:  bytes *= 2ull; break;
    case HRX_MODE_FMT_RGB32: bytes *= 4ull; break;
    default:                 bytes = 0ull; break;
    }
    return (uint32_t)bytes;
}

// 交集的判定与结果（纯函数）：调用方要的子类型、宽、高与帧间隔对描述的一个模式是否可接受
// （[HRX-CAP-AVS] 的"交集处理"：子类型为三者之一，宽高与模式相同，帧间隔在模式的
// 范围内）。接受时 *Out 填返回给调用方的格式：宽高原样、帧间隔与 biSizeImage——
// 调用方的帧间隔为 0 表示"不限帧率"，取模式的标称值；biSizeImage 按紧密排列。
// 返回 1 接受，0 拒绝。
static __inline int HrxModeIntersect(const HRX_MODE *Mode, uint32_t Subtype,
                                     uint32_t Width, uint32_t Height, uint64_t FrameInterval,
                                     HRX_MODE_MATCH *Out)
{
    if (Mode == NULL || Out == NULL) {
        return 0;
    }
    if (Subtype > HRX_MODE_FMT_RGB32) {
        return 0;
    }
    if (Width == 0u || Height == 0u || Width != Mode->Width || Height != Mode->Height) {
        return 0;
    }
    // 帧间隔为 0 是"应用不限帧率"，按模式的标称值返回；其余必须在容差范围内。
    if (FrameInterval != 0ull &&
        (FrameInterval < Mode->MinFrameInterval || FrameInterval > Mode->MaxFrameInterval)) {
        return 0;
    }
    Out->Subtype = Subtype;
    Out->Width = Width;
    Out->Height = Height;
    Out->AvgTimePerFrame = (FrameInterval != 0ull) ? FrameInterval : Mode->AvgTimePerFrame;
    Out->SizeImage = HrxModeImageBytes(Subtype, Width, Height);
    return 1;
}

// 生成模式表（过滤器实例创建时调用，hrx_filter.c；单测逐项核对期望）：
// 当前信号（已锁定且受支持，HrxSignalUnsupported 为 0）排第一，AvgTimePerFrame 用实测帧率
// round(10⁷ × FrameDen / FrameNum)；其后是 EDID 档位 EdidProfile 声明的模式（HrxEdidModes）。
// 当前信号已在表中（宽高相同且实测间隔落在该模式的容差范围内）时不重复：实测间隔落在哪一
// 档的 [Min, Max] 里，那一档的模式就由当前信号替换（保留该档的帧间隔范围）。信号受支持但
// 不在 EDID 模式表里时，它单独排第一，帧间隔范围按它自己的实测值加同样的 ±0.5% 容差。
// Max 是调用方能放下的模式数（驱动传 HRX_MODE_MAX）；放不下返回 HRX_MODE_TABLE_SPACE，
// *Out 不填。返回 HRX_MODE_TABLE_OK 时 Out->Count 是模式数。
static __inline uint32_t HrxModeTableBuild(const HRX_SIGNAL *Sig, uint32_t EdidProfile,
                                           HRX_MODE_TABLE *Out, uint32_t Max)
{
    HRX_MODE modes[HRX_MODE_MAX];
    uint32_t count = 0u;
    uint32_t i;

    if (Out == NULL || Max > HRX_MODE_MAX) {
        return HRX_MODE_TABLE_SPACE;
    }
    for (i = 0u; i < (uint32_t)(sizeof(HrxEdidModes) / sizeof(HrxEdidModes[0])); i++) {
        const HRX_MODE_SPEC *spec = &HrxEdidModes[i];

        if (spec->ProfileOnly != 0u && EdidProfile != 1u) {
            continue;
        }
        if (count >= HRX_MODE_MAX) {
            return HRX_MODE_TABLE_SPACE;
        }
        modes[count].Width = spec->Width;
        modes[count].Height = spec->Height;
        modes[count].AvgTimePerFrame = HrxModeIntervalRound(spec->Rate->NumHi, spec->Rate->DenHi);
        modes[count].MinFrameInterval = HrxModeIntervalMin(spec->Rate);
        modes[count].MaxFrameInterval = HrxModeIntervalMax(spec->Rate);
        count++;
    }

    // 当前信号（已锁定且受支持）排第一：实测帧率换算成帧间隔，找它所属的档（宽高相同且
    // 实测间隔落在该档的容差范围内），落在哪一档就替换哪一档、保留该档的范围；不在表里时
    // 按实测值加 ±0.5% 自成一档。实测间隔与范围都是分数比较：10⁷×Den/Num ∈ [Min, Max]
    // 等价于 Min×Num ≤ 10⁷×Den ≤ Max×Num。
    // 隔行时 FrameNum/FrameDen 是场率，一帧含两场：应用交的是帧（交帧率 = 场率 ÷ 2），帧间隔
    // 也要按交帧率算（1080i50 的场率 50 Hz 对应交帧间隔 40000 µs，不是 20000）。span 是场间隔
    // 到交帧间隔的倍数；逐行为 1，隔行为 2。
    if (Sig != NULL && Sig->Locked != 0u && HrxSignalUnsupported(Sig) == HRX_UNSUPPORTED_NONE &&
        Sig->FrameNum != 0ull) {
        uint64_t span = (Sig->Interlaced != 0u) ? 2ull : 1ull;
        uint64_t a = 10000000ull * Sig->FrameDen * span;
        uint64_t num = Sig->FrameNum;
        HRX_MODE sigMode;
        uint32_t hit = HRX_MODE_MAX;

        sigMode.Width = Sig->Width;
        sigMode.Height = Sig->Height;
        sigMode.AvgTimePerFrame = HrxModeIntervalRound(Sig->FrameNum, Sig->FrameDen * span);
        sigMode.MinFrameInterval = (a * 995ull) / (num * 1000ull);
        {
            uint64_t b = num * 1000ull;
            sigMode.MaxFrameInterval = (a * 1005ull + b - 1ull) / b;
        }
        for (i = 0u; i < count; i++) {
            if (modes[i].Width == Sig->Width && modes[i].Height == Sig->Height &&
                a >= modes[i].MinFrameInterval * num && a <= modes[i].MaxFrameInterval * num) {
                sigMode.MinFrameInterval = modes[i].MinFrameInterval;
                sigMode.MaxFrameInterval = modes[i].MaxFrameInterval;
                hit = i;
                break;
            }
        }
        // 命中时删掉被替换的那一档（其余整体前移一格），然后一律插到第一。
        // 表里放不下时返回 SPACE（只有信号不在表里、要新插一行时才会超）。
        if (hit != HRX_MODE_MAX) {
            uint32_t j;

            for (j = hit; j + 1u < count; j++) {
                modes[j] = modes[j + 1u];
            }
            count--;
        }
        if (count >= Max) {
            return HRX_MODE_TABLE_SPACE;
        }
        for (i = count; i > 0u; i--) {
            modes[i] = modes[i - 1u];
        }
        count++;
        modes[0] = sigMode;
    }

    if (count > Max) {
        return HRX_MODE_TABLE_SPACE;
    }
    Out->Count = count;
    for (i = 0u; i < count; i++) {
        Out->Mode[i] = modes[i];
    }
    return HRX_MODE_TABLE_OK;
}

// =====================================================================================================================
// 引脚处理函数的判定（HRX-CAP-AVS-PIN：[HRX-CAP-AVS] 的"引脚与帧交付"一节）
// =====================================================================================================================

// "锁定已满 1 秒"的时长（100 ns 单位，KeQueryInterruptTime 的单位）：无信号帧与输入画面之间
// 切换时，信号须连续锁定 1 秒以上才从黑色切到输入画面（[HRX-CAP-FDMA] 的"无信号帧"）。
#define HRX_PIN_LOCK_STABLE_100NS 10000000ull

// 调用方持 RingLock。整数凭据避免关闭引脚后在设备中残留指针；0 只表示没有占用。
static __inline uint32_t HrxPinOwnsDma(uint64_t Owner, uint64_t Token)
{
    return (Owner != 0ull && Owner == Token) ? 1u : 0u;
}

static __inline uint32_t HrxPinDmaClaim(uint64_t *Owner, uint64_t *Serial, uint64_t *Token)
{
    if (*Owner != 0ull) {
        return HrxPinOwnsDma(*Owner, *Token);
    }
    (*Serial)++;
    if (*Serial == 0ull) {
        (*Serial)++;
    }
    *Owner = *Serial;
    *Token = *Owner;
    return 1u;
}

// 设备资源释放期间即使旧 STOP 已清 owner，也不能让新引脚提前取得下一轮凭据。
static __inline uint32_t HrxPinDmaClaimGated(uint64_t *Owner, uint64_t *Serial, uint64_t *Token,
                                             uint32_t ResourceRelease)
{
    return (ResourceRelease == 0u) ? HrxPinDmaClaim(Owner, Serial, Token) : 0u;
}

static __inline uint32_t HrxPinDmaRegistrationValid(uint64_t Owner, uint64_t Token,
                                                    uint32_t ResourceRelease)
{
    return (ResourceRelease == 0u && HrxPinOwnsDma(Owner, Token)) ? 1u : 0u;
}

static __inline void HrxPinDmaRelease(uint64_t *Owner, uint64_t Token, uint32_t StopDone)
{
    if (StopDone != 0u && HrxPinOwnsDma(*Owner, Token)) {
        *Owner = 0ull;
    }
}

// 取帧与布局快照在同一 RingLock 内核对，不能按旧计划读取新信号的较小缓冲。
static __inline uint32_t HrxPinLayoutMatches(const HRX_FRAME_LAYOUT *Plan,
                                            const HRX_FRAME_LAYOUT *Dma, uint32_t BufferBytes)
{
    return (Plan->Width == Dma->Width && Plan->Height == Dma->Height &&
            Plan->ColorFormat == Dma->ColorFormat && Plan->YStride == Dma->YStride &&
            Plan->UvOffset == Dma->UvOffset && Plan->UvStride == Dma->UvStride &&
            Plan->UvRows == Dma->UvRows && Plan->BufferBytes == Dma->BufferBytes &&
            Plan->BufferBytes <= BufferBytes) ? 1u : 0u;
}

// 相邻交出样本的最小时间步长（100 ns）：取协商帧间隔的一半（例如 1080p60 的 166,666 或 166,667
// 均为 83,333）。当相邻样本间隔过小或倒退时，从 10000k tbn 重标度到 60 tbn 会落入同一整数刻度
// 产生重复 DTS。因此，间隔小于该步长或倒退的样本直接丢弃并计入丢帧。
static __inline uint64_t HrxPinTimestampMinStep(uint64_t AvgTimePerFrame)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame
                                                  : (HRX_PIN_LOCK_STABLE_100NS / 60ull);
    uint64_t half = interval / 2ull;

    return (half != 0ull) ? half : 1ull;
}

// 引脚单次 RUN 的流时间状态：真实帧与无信号黑帧共用同一精确中断时间源和同一流时间锚点。
typedef struct {
    int64_t  StreamAnchor;      // 建立锚点时的参考时钟流时间（100 ns）
    uint64_t InterruptAnchor;   // 建立锚点时的精确中断时间（100 ns）
    int64_t  LastPresentation;  // 最近一次实际交出样本的流时间（100 ns）
    uint32_t AnchorValid;       // 1 = 本次 RUN 已建立锚点
    uint32_t HasLast;           // 1 = 本次 RUN 已交出至少一帧
} HRX_PIN_TS_STATE;

static __inline void HrxPinTimestampReset(HRX_PIN_TS_STATE *State)
{
    State->StreamAnchor = 0;
    State->InterruptAnchor = 0ull;
    State->LastPresentation = 0;
    State->AnchorValid = 0u;
    State->HasLast = 0u;
}

// 建立本次 RUN 的流时间锚点：记录参考时钟流时间与精确中断时间的当前同步时刻对。
// 首帧完成早于流时间 0（帧龄 InterruptNow - FrameTime 大于 StreamNow）时，HrxPinTimestampNext
// 把首帧钳为 0，并把流时间锚点向后平移同样的量：第 2 帧起与首帧相差真实的采集间隔，不会因首帧
// 被钳而与之相差不到半帧、被守护丢弃。平移量不超过首帧帧龄减去 StreamNow（进入 RUN 时已丢弃
// 预热完成块，首帧帧龄约为一个帧间隔以内），即此后的样本最多超前参考时钟这么多。
static __inline void HrxPinTimestampAnchor(HRX_PIN_TS_STATE *State, int64_t StreamNow,
                                           uint64_t InterruptNow)
{
    State->StreamAnchor = StreamNow;
    State->InterruptAnchor = InterruptNow;
    State->AnchorValid = 1u;
}

// 计算并校验下一交出样本的 PresentationTime。
// 返回 1 表示通过单调与最小半帧间隔检查并更新 LastPresentation；
// 返回 0 表示样本时间倒退或与上一交出样本相差不足半个帧间隔，调用方丢弃该样本并计入时间戳守护计数。
static __inline uint32_t HrxPinTimestampNext(HRX_PIN_TS_STATE *State, uint64_t FrameTime,
                                             uint64_t AvgTimePerFrame, int64_t *OutPresentation)
{
    int64_t pts = (FrameTime >= State->InterruptAnchor)
                  ? State->StreamAnchor + (int64_t)(FrameTime - State->InterruptAnchor)
                  : State->StreamAnchor - (int64_t)(State->InterruptAnchor - FrameTime);
    int64_t minStep;

    if (State->HasLast == 0u) {
        if (pts < 0) {
            State->StreamAnchor -= pts;   // 锚点随首帧一起平移，后续样本保持真实间隔
            pts = 0;
        }
        State->LastPresentation = pts;
        State->HasLast = 1u;
        *OutPresentation = pts;
        return 1u;
    }
    minStep = (int64_t)HrxPinTimestampMinStep(AvgTimePerFrame);
    if (pts <= State->LastPresentation || (pts - State->LastPresentation) < minStep) {
        return 0u;
    }
    State->LastPresentation = pts;
    *OutPresentation = pts;
    return 1u;
}

// 调用方持 RingLock；用于累计格式转换耗时或缓存维护耗时（单位微秒）。
static __inline void HrxPinConvertAccount(uint64_t *TotalUs, uint32_t *Count,
                                          uint32_t *MaxUs, uint32_t ElapsedUs)
{
    *TotalUs += ElapsedUs;
    (*Count)++;
    if (ElapsedUs > *MaxUs) {
        *MaxUs = ElapsedUs;
    }
}

// 真实交付画面（HRX_PIN_ACT_FRAME）的分段耗时与五档直方图（单位微秒）：
// [0, 8000)、[8000, 12000)、[12000, 16000)、[16000, 24000)、>= 24000。
// ACQUIRE 开流时清零，STOP 时持 RingLock 读取快照输出汇总并保留至下次 ACQUIRE 供 hrxdiag 查询。
#define HRX_STAGE_HIST_BINS   5u
#define HRX_STAGE_BIN_8MS_US  8000u
#define HRX_STAGE_BIN_12MS_US 12000u
#define HRX_STAGE_BIN_16MS_US 16000u
#define HRX_STAGE_BIN_24MS_US 24000u

typedef struct {
    uint64_t TotalUs;
    uint32_t Count;
    uint32_t MaxUs;
    uint32_t Bins[HRX_STAGE_HIST_BINS];
} HRX_STAGE_TIMING;

static __inline uint32_t HrxElapsedUs32(uint64_t Start100ns, uint64_t End100ns)
{
    uint64_t us;

    if (End100ns <= Start100ns) {
        return 0u;
    }
    us = (End100ns - Start100ns) / 10ull;
    return (us > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)us;
}

static __inline uint32_t HrxPinStageBinIndex(uint32_t ElapsedUs)
{
    if (ElapsedUs < HRX_STAGE_BIN_8MS_US) {
        return 0u;
    }
    if (ElapsedUs < HRX_STAGE_BIN_12MS_US) {
        return 1u;
    }
    if (ElapsedUs < HRX_STAGE_BIN_16MS_US) {
        return 2u;
    }
    if (ElapsedUs < HRX_STAGE_BIN_24MS_US) {
        return 3u;
    }
    return 4u;
}

static __inline void HrxPinStageTimingReset(HRX_STAGE_TIMING *Timing)
{
    uint32_t i;

    Timing->TotalUs = 0ull;
    Timing->Count = 0u;
    Timing->MaxUs = 0u;
    for (i = 0u; i < HRX_STAGE_HIST_BINS; i++) {
        Timing->Bins[i] = 0u;
    }
}

static __inline void HrxPinStageTimingRecord(HRX_STAGE_TIMING *Timing, uint32_t ElapsedUs)
{
    Timing->TotalUs += ElapsedUs;
    Timing->Count++;
    if (ElapsedUs > Timing->MaxUs) {
        Timing->MaxUs = ElapsedUs;
    }
    Timing->Bins[HrxPinStageBinIndex(ElapsedUs)]++;
}

static __inline uint32_t HrxPinStageTimingAvgUs(const HRX_STAGE_TIMING *Timing)
{
    return (Timing->Count != 0u) ? (uint32_t)(Timing->TotalUs / Timing->Count) : 0u;
}

// 专用处理线程的处理器选择（[HRX-CAP-AVS] 的"处理线程与处理器"）：
// 格式转换是单线程 NEON 计算，耗时取决于线程落在哪一类核上。处理器组 0 内各逻辑处理器的能效
// 等级（PROCESSOR_RELATIONSHIP.EfficiencyClass，数值越大性能越高）由调用方按
// KeQueryLogicalProcessorRelationship(RelationProcessorCore) 的结果填入 Classes[0..63]，
// PresentMask 标出有读数的处理器。本函数选出等级最高的那一组作为线程的亲和性：
// - 有读数的处理器之间等级不全相同时，FastMask 为最高等级的处理器位图，FastClass 为该等级；
// - 没有读数，或所有处理器等级相同（没有大小核之分）时，FastMask 为 0，表示不限制亲和性。
#define HRX_CPU_TABLE_MAX 64u

typedef struct {
    uint64_t FastMask;   // 线程亲和性位图；0 = 不限制
    uint32_t FastClass;  // FastMask 中处理器的能效等级；FastMask 为 0 时为有读数处理器中的最高等级
    uint32_t MinClass;   // 有读数处理器中的最低等级（日志用）
    uint32_t Present;    // 有读数的处理器个数
} HRX_CPU_PICK;

static __inline void HrxCpuPickFastest(const uint8_t *Classes, uint64_t PresentMask, HRX_CPU_PICK *Out)
{
    uint32_t i;
    uint32_t maxClass = 0u;
    uint32_t minClass = 0xFFu;

    Out->FastMask = 0ull;
    Out->FastClass = 0u;
    Out->MinClass = 0u;
    Out->Present = 0u;
    for (i = 0u; i < HRX_CPU_TABLE_MAX; i++) {
        if ((PresentMask & (1ull << i)) == 0ull) {
            continue;
        }
        Out->Present++;
        if (Classes[i] > maxClass) {
            maxClass = Classes[i];
        }
        if (Classes[i] < minClass) {
            minClass = Classes[i];
        }
    }
    if (Out->Present == 0u) {
        return;
    }
    Out->FastClass = maxClass;
    Out->MinClass = minClass;
    if (maxClass == minClass) {
        return;
    }
    for (i = 0u; i < HRX_CPU_TABLE_MAX; i++) {
        if ((PresentMask & (1ull << i)) != 0ull && Classes[i] == maxClass) {
            Out->FastMask |= 1ull << i;
        }
    }
}

// 日志用的能效等级表：处理器 i（0..15）的等级占第 4i..4i+3 位，等级大于 14 时记 14，
// 没有读数的处理器记 0xF。例如处理器 0～3 为等级 0、4～7 为等级 1 的 8 核记为 0xFFFFFFFF11110000。
static __inline uint64_t HrxCpuClassMap(const uint8_t *Classes, uint64_t PresentMask)
{
    uint64_t map = 0ull;
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        uint64_t nibble = 0xFull;

        if ((PresentMask & (1ull << i)) != 0ull) {
            nibble = (Classes[i] > 14u) ? 14ull : (uint64_t)Classes[i];
        }
        map |= nibble << (4u * i);
    }
    return map;
}

// 每帧转换所在处理器的计数（持 RingLock 累计，ACQUIRE 清零，STOP 写进汇总行）：
// Fast = 转换结束时所在处理器的能效等级是最高等级；Slow = 低于最高等级，或不在处理器组 0 的
// 能效表内；Migrated = 转换开始与结束时的处理器编号不同（转换中途被换到另一个处理器）。
// 判定按处理器自身的等级，不按亲和性：没有限制亲和性时也能看出转换落在哪一类核上。
typedef struct {
    uint32_t Fast;
    uint32_t Slow;
    uint32_t Migrated;
} HRX_CONV_CPU_COUNT;

static __inline void HrxConvCpuCountReset(HRX_CONV_CPU_COUNT *Count)
{
    Count->Fast = 0u;
    Count->Slow = 0u;
    Count->Migrated = 0u;
}

// StartCpu、EndCpu 为处理器组 0 内的编号；不在组 0 时调用方传 HRX_CPU_TABLE_MAX 或更大的值。
static __inline void HrxConvCpuCountRecord(HRX_CONV_CPU_COUNT *Count, const uint8_t *Classes,
                                           uint64_t PresentMask, uint32_t FastClass,
                                           uint32_t StartCpu, uint32_t EndCpu)
{
    if (StartCpu != EndCpu) {
        Count->Migrated++;
    }
    if (EndCpu < HRX_CPU_TABLE_MAX && (PresentMask & (1ull << EndCpu)) != 0ull &&
        Classes[EndCpu] >= FastClass) {
        Count->Fast++;
    } else {
        Count->Slow++;
    }
}

// 格式转换的分带数（[HRX-CAP-FDMA] 的"性能"一节）：一帧按输出行切成若干条带，处理线程做
// 第 0 条带，其余条带交给常驻的工作线程。开关 Parameters\ConvBands 取 1～4，缺省 2；实际条带数
// 不超过能效等级最高一组核的个数——条带多于大核时，多出的条带只能落在小核上或排队，关键路径
// 反而变长。
#define HRX_CONV_BANDS_MAX     4u
#define HRX_CONV_BANDS_DEFAULT 2u

// 能效等级最高一组核的个数：FastMask 非 0（有大小核之分）时数它的位；所有处理器等级相同时
// 全部处理器同属最高一组，取有读数的处理器个数；没有读数时为 0。
static __inline uint32_t HrxCpuFastCount(const HRX_CPU_PICK *Pick)
{
    uint64_t mask = Pick->FastMask;
    uint32_t n = 0u;

    if (mask == 0ull) {
        return Pick->Present;
    }
    while (mask != 0ull) {
        mask &= mask - 1ull;
        n++;
    }
    return n;
}

// 实际条带数：Switch 是注册表读到的开关值，FastCores 是能效等级最高一组核的个数。
// 开关不在 1～HRX_CONV_BANDS_MAX 时按 HRX_CONV_BANDS_DEFAULT 计，并置 *Invalid 为 1（调用方写
// 一行原因，写出读到的值与改用的值）；否则 *Invalid 为 0。结果 = min(开关有效值, FastCores)，
// FastCores 为 0（读不到处理器等级）时按 1，结果至少为 1。
static __inline uint32_t HrxConvBandCount(uint32_t Switch, uint32_t FastCores, uint32_t *Invalid)
{
    uint32_t bands = Switch;
    uint32_t cores = (FastCores == 0u) ? 1u : FastCores;

    *Invalid = 0u;
    if (bands < 1u || bands > HRX_CONV_BANDS_MAX) {
        bands = HRX_CONV_BANDS_DEFAULT;
        *Invalid = 1u;
    }
    if (bands > cores) {
        bands = cores;
    }
    return bands;
}

// 格式转换工作线程池的派发判定（处理函数第 3 步）。WorkerCount 是可用工作线程数；GotBusy 为 1
// 表示本次以比较交换取得了派发权（ConvPoolBusy 由 0 变 1）；Ready 是 ConvPoolReady；Bands 是建池
// 时定下的条带数。返回本帧的条带数，1 表示整帧由处理线程单独转换。返回 1 而 GotBusy 为 1 时，
// 调用方立即放开派发权；返回大于 1 时，调用方等全部条带做完、读完各工作线程记录的处理器编号之后
// 才放开（放开之后下一次派发会重写这些记录）。条带数不超过 WorkerCount + 1：第 i 条带交给槽位 i - 1。
static __inline uint32_t HrxConvDispatchBands(uint32_t WorkerCount, uint32_t GotBusy, uint32_t Ready,
                                              uint32_t Bands)
{
    if (WorkerCount == 0u || GotBusy == 0u || Ready == 0u || Bands <= 1u) {
        return 1u;
    }
    return (Bands > WorkerCount + 1u) ? (WorkerCount + 1u) : Bands;
}

// 工作线程池停止请求的起算时刻（毫秒）。WasReady 为 1 表示本次停止清掉了 ConvPoolReady（第一次
// 停止），SinceMs 为 0 表示还没有记过时刻：这两种情况取 NowMs；否则沿用之前记下的时刻。等派发权
// 回收的时限从这一时刻起算。
static __inline uint32_t HrxConvStopRequestSince(uint32_t WasReady, uint32_t SinceMs, uint32_t NowMs)
{
    return (WasReady != 0u || SinceMs == 0u) ? NowMs : SinceMs;
}

#define HRX_CONV_STOP_KEEP 0u   // 派发权未回收：不置退出事件，线程与设备上下文保留
#define HRX_CONV_STOP_EXIT 1u   // 派发权已回收：退出事件已置或由调用方立即置，等线程退出

// 等派发权回收之后的判定。DrainPoll 是等派发权的 HrxPollStep 结果；ExitSet 为 1 表示退出事件已经
// 置过（之前的停止或建池失败的分支置的，SinceMs 即置位时刻）；SinceMs 是 ConvPoolExitTime 的现值。
// - DrainPoll 不是 HRX_POLL_DONE：返回 HRX_CONV_STOP_KEEP，*SetExit 为 0，*ExitSinceMs 为 SinceMs。
//   此时置退出事件，工作线程可能在工作项到达之前退出，处理线程就会一直等它的"做完"。
// - 退出事件未置：返回 HRX_CONV_STOP_EXIT，*SetExit 为 1，*ExitSinceMs 为 NowMs。等线程退出的时限
//   从退出事件置位起算；沿用停止请求的时刻会使上一次停止已经用掉的时限算在本次头上，线程来不及
//   退出就被判超时。
// - 退出事件已置：返回 HRX_CONV_STOP_EXIT，*SetExit 为 0，*ExitSinceMs 为 SinceMs（置位时刻）。
static __inline uint32_t HrxConvStopAfterDrain(uint32_t DrainPoll, uint32_t ExitSet, uint32_t SinceMs,
                                               uint32_t NowMs, uint32_t *SetExit, uint32_t *ExitSinceMs)
{
    *SetExit = 0u;
    *ExitSinceMs = SinceMs;
    if (DrainPoll != HRX_POLL_DONE) {
        return HRX_CONV_STOP_KEEP;
    }
    if (ExitSet == 0u) {
        *SetExit = 1u;
        *ExitSinceMs = NowMs;
    }
    return HRX_CONV_STOP_EXIT;
}

// 专用高优先级唤醒线程（PinKickThread）与引脚生命周期的排空同步状态机（RingLock 保护）：
// - HrxPinSetDeviceState 运行时 AVStream 已持有引脚处理互斥体（Processing Mutex），而
//   KsPinAttemptProcessing(Pin, FALSE) 内部也会获取同一把非递归处理互斥体；因此 STOP 只在
//   RingLock 内清除登记（HrxPinKickUnregister），绝不在 SetDeviceState 内阻塞等待唤醒线程。
// - KSPIN_DISPATCH.Close（HrxPinClose）在引脚已停止、仅持有外层过滤器控制互斥体（Filter Control
//   Mutex）时调用，按 AVStream 锁序 Device -> Filter Control -> Processing 有界等待 ActiveSerial
//   排空归零后再销毁引脚对象，消除死锁与释放后悬垂访问。
typedef struct {
    uint64_t RunningSerial;  // 当前处于运行登记态的引脚单调序号；0 = 无运行引脚
    uint64_t ActiveSerial;   // 专用唤醒线程正在调用 KsPinAttemptProcessing 的引脚序号；0 = 空闲
} HRX_PIN_KICK_STATE;

static __inline uint64_t HrxPinNextSerial(uint64_t *Counter)
{
    uint64_t next = ++(*Counter);

    if (next == 0ull) {
        next = ++(*Counter);
    }
    return next;
}

static __inline void HrxPinKickStateInit(HRX_PIN_KICK_STATE *State)
{
    State->RunningSerial = 0ull;
    State->ActiveSerial = 0ull;
}

static __inline void HrxPinKickRegister(HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    State->RunningSerial = Serial;
}

// Serial 为 0 表示设备级强制清除（如适配器释放），非 0 仅在当前登记仍是该引脚时清除。
static __inline void HrxPinKickUnregister(HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    if (Serial == 0ull || State->RunningSerial == Serial) {
        State->RunningSerial = 0ull;
    }
}

// 唤醒线程在 RingLock 内取当前运行引脚的一次同步调用占用；成功返回 1 并写出引脚序号。
static __inline uint32_t HrxPinKickAcquire(HRX_PIN_KICK_STATE *State, uint64_t *OutSerial)
{
    if (State->RunningSerial == 0ull || State->ActiveSerial != 0ull) {
        *OutSerial = 0ull;
        return 0u;
    }
    State->ActiveSerial = State->RunningSerial;
    *OutSerial = State->ActiveSerial;
    return 1u;
}

// 唤醒线程完成 KsPinAttemptProcessing(Pin, FALSE) 后在 RingLock 内归还占用。
static __inline uint32_t HrxPinKickRelease(HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    if (Serial != 0ull && State->ActiveSerial == Serial) {
        State->ActiveSerial = 0ull;
        return 1u;
    }
    return 0u;
}

// 引脚 Close 在 RingLock 内判定唤醒线程是否仍在对该引脚执行 KsPinAttemptProcessing。
static __inline uint32_t HrxPinKickIsActiveFor(const HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    return (Serial != 0ull && State->ActiveSerial == Serial) ? 1u : 0u;
}

// 计算信号自状态机进入锁定态以来已连续锁定的时长（100 ns）。
// 起点取信号状态机发布锁定时记录的单调时刻，不在引脚 ACQUIRE 时重置；未锁定或时刻无效时返回 0。
static __inline uint64_t HrxPinLockHeld100ns(const HRX_SIGNAL *Sig, uint64_t SignalLockedSince,
                                             uint64_t Now100ns)
{
    if (Sig == NULL || Sig->Locked == 0u || SignalLockedSince == 0ull || Now100ns <= SignalLockedSince) {
        return 0ull;
    }
    return Now100ns - SignalLockedSince;
}

// 输入画面此刻能否交出：信号已锁定、受支持（HrxSignalUnsupported 为 NONE），且从信号锁定时刻
// 起已持续 HRX_PIN_LOCK_STABLE_100NS。不满足时处理函数输出无信号帧（黑帧）。
static __inline uint32_t HrxPinInputReady(const HRX_SIGNAL *Sig, uint64_t LockHeld100ns)
{
    return (Sig != NULL && Sig->Locked != 0u &&
            HrxSignalUnsupported(Sig) == HRX_UNSUPPORTED_NONE &&
            LockHeld100ns >= HRX_PIN_LOCK_STABLE_100NS) ? 1u : 0u;
}

// 引脚单次采集流（ACQUIRE 到 STOP）的帧与丢帧细分统计。
// 锁定未满 1 秒稳定期内替换为黑帧的真实帧记入 StabilizeBlack，不计入 DropCount。
// 任一丢帧原因发生后置 Discontinuity 为 1，下一交出样本据此置 KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY。
#define HRX_DROP_REASON_INCOMPLETE 1u
#define HRX_DROP_REASON_LAYOUT     2u
#define HRX_DROP_REASON_TS_GUARD   3u

typedef struct {
    uint64_t CompletedFrames;   // 本次采集流累计的硬件完成帧数
    uint64_t PictureNumber;     // 已交出的总帧数
    uint64_t DropCount;         // 总丢帧数（DropRing + DropIncomplete + DropLayout + DropTsGuard）
    uint64_t DropRing;          // 缓冲环内部回收或跳过旧完成帧的丢帧数
    uint64_t LastEpoch;         // 最近一次同步时看到的 DMA 打开轮次号
    uint64_t LastRingCompleted; // 该轮次内已同步的硬件完成帧数
    uint64_t LastRingDrop;      // 该轮次内已同步的环内部丢帧数
    uint64_t DropIncomplete;    // FIFO 上溢或下溢标记不完整的丢帧数
    uint64_t DropLayout;        // 转换计划与 DMA 缓冲布局不符的丢帧数
    uint64_t DropTsGuard;       // 时间戳倒退或间隔不足半帧被守护丢弃的样本数
    uint64_t StabilizeBlack;    // 信号未满 1 秒稳定期内替换为黑帧的完成帧数（不计入 DropCount）
    uint64_t StallRestart;      // 同一代号内 DMA 开着却长时间不出帧、由处理函数停掉并重新"开始"的次数
    uint64_t ErrorRestart;      // 同一代号内 DMA 被帧 DMA 的 DPC 错误停止、由处理函数重新"开始"的次数
    uint32_t Discontinuity;     // 1 = 自上一交出样本以来发生过丢帧，下一交出样本置不连续标志
    uint32_t ResumePending;     // 1 = 信号代号变化或同一代号内恢复后重开了 DMA，下一张输入画面置不连续标志
} HRX_PIN_STREAM_STATS;

// 初始化本次采集流的统计基线，忽略开流前上一轮诊断或采集残留在缓冲环中的旧计数。
static __inline void HrxPinStreamStatsInit(HRX_PIN_STREAM_STATS *Stats, uint64_t Epoch,
                                           uint64_t RingCompleted, uint64_t RingDrop)
{
    Stats->CompletedFrames = 0ull;
    Stats->PictureNumber = 0ull;
    Stats->DropCount = 0ull;
    Stats->DropRing = 0ull;
    Stats->LastEpoch = Epoch;
    Stats->LastRingCompleted = RingCompleted;
    Stats->LastRingDrop = RingDrop;
    Stats->DropIncomplete = 0ull;
    Stats->DropLayout = 0ull;
    Stats->DropTsGuard = 0ull;
    Stats->StabilizeBlack = 0ull;
    Stats->StallRestart = 0ull;
    Stats->ErrorRestart = 0ull;
    Stats->Discontinuity = 0u;
    Stats->ResumePending = 0u;
}

// 进入 RUN 时将环计数基线对齐到当前环值，不改动已交出帧数、已累计丢帧数与不连续标志，
// 消除 ACQUIRE 到 PAUSE 预热或暂停期间环溢出导致的虚假 DropRing 与首帧不连续。
static __inline void HrxPinStreamStatsSyncBaseline(HRX_PIN_STREAM_STATS *Stats, uint64_t Epoch,
                                                   uint64_t RingCompleted, uint64_t RingDrop)
{
    Stats->LastEpoch = Epoch;
    Stats->LastRingCompleted = RingCompleted;
    Stats->LastRingDrop = RingDrop;
}

// 同步当前 DMA 轮次新增的完成帧数与缓冲环内部丢帧数；新轮次从 0 重新累计。
static __inline void HrxPinSyncRingCounters(HRX_PIN_STREAM_STATS *Stats, uint64_t Epoch,
                                            uint64_t RingCompleted, uint64_t RingDrop)
{
    uint64_t deltaCompleted = 0ull;
    uint64_t deltaDrop = 0ull;

    if (Epoch != Stats->LastEpoch) {
        Stats->LastEpoch = Epoch;
        Stats->LastRingCompleted = 0ull;
        Stats->LastRingDrop = 0ull;
    }
    if (RingCompleted > Stats->LastRingCompleted) {
        deltaCompleted = RingCompleted - Stats->LastRingCompleted;
        Stats->LastRingCompleted = RingCompleted;
        Stats->CompletedFrames += deltaCompleted;
    }
    if (RingDrop > Stats->LastRingDrop) {
        deltaDrop = RingDrop - Stats->LastRingDrop;
        Stats->LastRingDrop = RingDrop;
        Stats->DropRing += deltaDrop;
        Stats->DropCount += deltaDrop;
        Stats->Discontinuity = 1u;
    }
}

// 记录一次引脚侧丢帧（不完整帧、布局不符、时间戳守护），同时置不连续标志。
static __inline void HrxPinRecordDrop(HRX_PIN_STREAM_STATS *Stats, uint32_t Reason)
{
    switch (Reason) {
    case HRX_DROP_REASON_INCOMPLETE:
        Stats->DropIncomplete++;
        break;
    case HRX_DROP_REASON_LAYOUT:
        Stats->DropLayout++;
        break;
    case HRX_DROP_REASON_TS_GUARD:
        Stats->DropTsGuard++;
        break;
    default:
        break;
    }
    Stats->DropCount++;
    Stats->Discontinuity = 1u;
}

// 记录一次稳定期内替换为黑帧的完成帧（不计入 DropCount，也不置丢帧不连续标志）。
static __inline void HrxPinRecordStabilizeBlack(HRX_PIN_STREAM_STATS *Stats)
{
    Stats->StabilizeBlack++;
}

// 交出样本时取出并清除不连续标志（返回 1 表示本帧流头应置 KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY）。
static __inline uint32_t HrxPinConsumeDiscontinuity(HRX_PIN_STREAM_STATS *Stats)
{
    uint32_t disc = Stats->Discontinuity;

    Stats->Discontinuity = 0u;
    return disc;
}

// 交出一个样本时取出不连续标志：丢帧留下的标志由任何样本消费；信号代号变化后重开 DMA 留下的
// 标志只由输入画面（InputFrame 非 0）消费，使重新锁定后的第一张输入画面带
// KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY（数据在这一包之前不连续），其间的黑帧不消费它。
static __inline uint32_t HrxPinConsumeSampleDiscontinuity(HRX_PIN_STREAM_STATS *Stats, uint32_t InputFrame)
{
    uint32_t disc = HrxPinConsumeDiscontinuity(Stats);

    if (InputFrame != 0u && Stats->ResumePending != 0u) {
        Stats->ResumePending = 0u;
        disc = 1u;
    }
    return disc;
}

// 代号变化：引脚持有的代号与当前信号描述的代号不同。处理函数见到变化时按 HrxPinStreamRule
// 处置（[HRX-CAP-AVS] 的"处理函数"第 1 步）。
static __inline uint32_t HrxPinGenerationChanged(uint32_t HeldGeneration, uint32_t CurrentGeneration)
{
    return (HeldGeneration != CurrentGeneration) ? 1u : 0u;
}

// ---- 信号代号变化时流的规则（HRX-CAP-AVS-PIN，[HRX-CAP-AVS] 的"拔插与改分辨率"）----
// 协商的格式在流运行期间不变；引脚保持 RUN，流不结束。每一次代号变化（包括引脚错过中间的
// 代号，直接从第 N 代见到第 N+2 代）都只按"新信号描述"决定动作，与跳过了几代无关：
// - 无信号、未锁定、不受支持或帧布局不能算出：停 DMA，不重开；无信号节拍按协商帧率交黑帧；
// - 重新锁定且源一侧布局（宽、高、色彩格式、行距、UV 偏移、缓冲大小）与上一次计划相同：
//   停 DMA，按新信号重建计划（色彩系数可能变化），重开 DMA；
// - 重新锁定且源一侧布局不同（例如 1920x1080 改为 1280x720）：停 DMA，重建源一侧，输出一侧
//   仍为协商的宽高（不同时按最近邻缩放），重开 DMA。
// 后两种都在锁定满 1 秒之后才交输入画面（防闪烁规则，HrxPinInputReady），第一张输入画面置
// 不连续标志。
#define HRX_PIN_RULE_NONE     0u  // 代号未变：不动
#define HRX_PIN_RULE_BLACK    1u  // 无信号：停 DMA、不重开、交黑帧
#define HRX_PIN_RULE_SAME     2u  // 重新锁定，源一侧布局不变：停、重建计划、重开
#define HRX_PIN_RULE_RESOURCE 3u  // 重新锁定，源一侧布局改变：停、重建源一侧、重开

typedef struct {
    uint32_t Mode;          // HRX_PIN_RULE_*
    uint32_t StopDma;       // 1 = 先"停止"（DMA 未打开时"停止"直接成功）
    uint32_t BuildPlan;     // 1 = 按新信号重建转换计划的源一侧
    uint32_t StartDma;      // 1 = 计划建成后"开始"
    uint32_t MarkResume;    // 1 = 重开后的第一张输入画面置不连续标志
    uint32_t Scaled;        // 1 = 新信号的宽高与协商的宽高不同，按最近邻缩放
    uint32_t Unsupported;   // 锁定但不受支持时 HrxSignalUnsupported 的原因；否则 0
    uint32_t LayoutReason;  // 锁定且受支持但帧布局不能算出时 HrxFrameLayoutCompute 的原因；否则 0（两者用同一套
                            // 原因码，HrxSignalUnsupported 已包含布局的各项，这一格只在两者不一致时才不为 0）
} HRX_PIN_RULE;

// HeldGeneration：引脚持有的代号；HeldSource：上一次建成的计划的源一侧布局（Width 为 0 表示
// 还没有建成过）；Sig：当前信号描述；OutWidth、OutHeight：协商的宽高。
static __inline void HrxPinStreamRule(uint32_t HeldGeneration, const HRX_FRAME_LAYOUT *HeldSource,
                                      const HRX_SIGNAL *Sig, uint32_t OutWidth, uint32_t OutHeight,
                                      HRX_PIN_RULE *Out)
{
    HRX_FRAME_LAYOUT layout;

    Out->Mode = HRX_PIN_RULE_NONE;
    Out->StopDma = 0u;
    Out->BuildPlan = 0u;
    Out->StartDma = 0u;
    Out->MarkResume = 0u;
    Out->Scaled = 0u;
    Out->Unsupported = 0u;
    Out->LayoutReason = 0u;
    if (!HrxPinGenerationChanged(HeldGeneration, Sig->Generation)) {
        return;
    }
    Out->StopDma = 1u;
    Out->Mode = HRX_PIN_RULE_BLACK;
    if (Sig->Locked == 0u) {
        return;
    }
    Out->Unsupported = HrxSignalUnsupported(Sig);
    if (Out->Unsupported != HRX_UNSUPPORTED_NONE) {
        return;
    }
    Out->LayoutReason = HrxFrameLayoutCompute(Sig, &layout);
    if (Out->LayoutReason != HRX_UNSUPPORTED_NONE) {
        return;
    }
    Out->BuildPlan = 1u;
    Out->StartDma = 1u;
    Out->MarkResume = 1u;
    Out->Scaled = (Sig->Width != OutWidth || Sig->Height != OutHeight) ? 1u : 0u;
    Out->Mode = (HeldSource != NULL && HeldSource->Width != 0u &&
                 HrxPinLayoutMatches(HeldSource, &layout, layout.BufferBytes))
                ? HRX_PIN_RULE_SAME : HRX_PIN_RULE_RESOURCE;
}

// 无信号节拍到期时是否要让处理函数运行一次。InputReady 是 HrxPinInputReady 的结果，
// HeldGeneration 与 CurrentGeneration 是引脚持有与信号描述当前的代号，InputPathOpen 是
// "转换计划已建成且帧 DMA 已打开"。任一条件表明引脚此刻交不出输入画面，或有代号变化还没有
// 处理，都要运行处理函数：前者由它交黑帧，后者由它按 HrxPinStreamRule 停、建、开。
// DmaStall 是 HrxPinDmaStall 的结果：DMA 开着却不出帧（不为 HRX_PIN_STALL_NONE）时同样运行
// 处理函数，由它补交黑帧、到期后停 DMA 并重新"开始"。DMA 被错误停止或"开始"待重试时
// InputPathOpen 为 0，也落在上面的条件里。
// 只有输入画面正常流动（锁定满 1 秒、代号已处理、DMA 开着且按帧率出帧）时不打扰处理函数，
// 由帧 DMA 的 DPC 驱动。
static __inline uint32_t HrxPinTickWantsProcess(uint32_t InputReady, uint32_t HeldGeneration,
                                                uint32_t CurrentGeneration, uint32_t InputPathOpen,
                                                uint32_t DmaStall)
{
    return (InputReady == 0u || HeldGeneration != CurrentGeneration || InputPathOpen == 0u ||
            DmaStall != 0u) ? 1u : 0u;
}

// ---- 同一代号内帧 DMA 停了或不出帧时的恢复（[HRX-CAP-AVS] 的"同一代号内的恢复"）----
// 代号不变时 HrxPinStreamRule 不动，下面三种情形由处理函数按纯函数的结果恢复：
// 1. "开始"没有打开 DMA 而计划已建成：单飞闸 200 ms 内取不到（STATUS_DEVICE_BUSY），或"开始"
//    成功返回却按条件没有打开（取闸前后控制状态不是 IDLE、等闸期间信号变化）。处理函数每隔
//    HRX_PIN_START_RETRY_100NS 重试一次，直到 DMA 打开或代号变化。其余失败（帧布局被拒、适配器
//    或中断不可用、缓冲分配失败、访问检查失败）已由"开始"写出原因，同一信号下重试也不会成功，
//    不重试。
// 2. DMA 在引脚没有停它时被关掉（帧 DMA 的 DPC 遇总线错误时在 DPC 里关 DMA）：信号仍为同一
//    代号时按情形 1 重试"开始"。
// 3. DMA 开着、计划已建成，但距最近一次 DMA 空闲中断（与这次打开 DMA 的时刻取较晚者）超过
//    HRX_PIN_STALL_FRAMES 个帧间隔：节拍正常调处理函数，处理函数按黑帧节拍补交黑帧（时间戳
//    规则不变）；超过 HRX_PIN_STALL_RESTART_100NS 时停 DMA 并按情形 1 重新"开始"。
// 重试间隔取"开始"等单飞闸的最长时长 200 ms，使处理函数在闸长期被占时至多一半时间等闸，
// 其余时间正常交黑帧【推断】。
#define HRX_PIN_START_RETRY_100NS    2000000ull   // 200 ms【推断】
#define HRX_PIN_STALL_FRAMES         3ull         // 超过 3 个帧间隔没有 DMA 空闲中断即判为不出帧【推断】
#define HRX_PIN_STALL_RESTART_100NS  5000000ull   // 500 ms【推断】：与"停止"等最后一次中断的时长相同

#define HRX_PIN_STALL_NONE    0u  // 出帧正常，或 DMA 未开、计划未建成（由其他条件处理）
#define HRX_PIN_STALL_BLACK   1u  // 不出帧：补交黑帧
#define HRX_PIN_STALL_RESTART 2u  // 不出帧已超过 500 ms：补交黑帧，并停 DMA、重新"开始"

// "开始"返回之后要不要由处理函数再试（情形 1）。PlanReady：计划已建成；Busy：返回
// STATUS_DEVICE_BUSY；Succeeded：NT_SUCCESS；DmaOpen："开始"返回后 DMA 是否打开。
static __inline uint32_t HrxPinStartNeedsRetry(uint32_t PlanReady, uint32_t Busy, uint32_t Succeeded,
                                               uint32_t DmaOpen)
{
    return (PlanReady != 0u && DmaOpen == 0u && (Busy != 0u || Succeeded != 0u)) ? 1u : 0u;
}

// 处理函数此刻要不要重试"开始"：有待重试的"开始"、计划已建成、代号已处理（代号变化先由
// HrxPinStreamRule 处置）、DMA 没有打开，且已到重试时刻 RetryAt（精确中断时间，100 ns）。
static __inline uint32_t HrxPinStartRetryDue(uint32_t StartRetry, uint32_t PlanReady, uint32_t GenerationSame,
                                             uint32_t DmaOpen, uint64_t RetryAt, uint64_t Now)
{
    return (StartRetry != 0u && PlanReady != 0u && GenerationSame != 0u && DmaOpen == 0u &&
            Now >= RetryAt) ? 1u : 0u;
}

// DMA 在引脚没有停它时被关掉（情形 2）：引脚打开过 DMA 且没有停它（ExpectOpen），DMA 却已
// 关闭，而代号未变（代号变化时信号线程的"中止"同样关 DMA，由 HrxPinStreamRule 处置）。
static __inline uint32_t HrxPinDmaLost(uint32_t ExpectOpen, uint32_t DmaOpen, uint32_t GenerationSame)
{
    return (ExpectOpen != 0u && DmaOpen == 0u && GenerationSame != 0u) ? 1u : 0u;
}

// "开始"此刻能不能打开帧 DMA（hrx_dma.c 的 HrxDmaStart 在入口与取闸之后各判一次）。
// Fenced：设备级挡标志 DmaStartFenced，收尾路径在"停止"之前置位、启动设备与回到 D0 时清除；
// HdmiRxEnable：注册表开关；CtrlState：接收控制器的状态（HRX_CTRL_STATE_*）。挡标志排第一：
// 收尾已开始时，开关与控制状态都不再作数。
#define HRX_DMA_START_OPEN     0u  // 可以打开
#define HRX_DMA_START_FENCED   1u  // 收尾序列已开始
#define HRX_DMA_START_DISABLED 2u  // 开关 HdmiRxEnable 为 0
#define HRX_DMA_START_NOT_IDLE 3u  // 控制状态不是 IDLE
static __inline uint32_t HrxDmaStartGate(uint32_t Fenced, uint32_t HdmiRxEnable, uint32_t CtrlState)
{
    if (Fenced != 0u) {
        return HRX_DMA_START_FENCED;
    }
    if (HdmiRxEnable == 0u) {
        return HRX_DMA_START_DISABLED;
    }
    if (CtrlState != HRX_CTRL_STATE_IDLE) {
        return HRX_DMA_START_NOT_IDLE;
    }
    return HRX_DMA_START_OPEN;
}

// DMA 开着却不出帧（情形 3）。InputPathOpen：计划已建成、DMA 开着且代号已处理；LastIdle：
// 最近一次 DMA 空闲中断的时刻；OpenedAt：引脚这次打开 DMA 的时刻；Now：此刻（都是精确中断
// 时间，100 ns）。返回 HRX_PIN_STALL_*。阈值取"超过 N 个帧间隔"与"满 500 ms"的较大者，
// 帧率很低时不会把正常的帧间隔判为不出帧。
static __inline uint32_t HrxPinDmaStall(uint32_t InputPathOpen, uint64_t LastIdle, uint64_t OpenedAt,
                                        uint64_t Now, uint64_t AvgTimePerFrame)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame : (HRX_PIN_LOCK_STABLE_100NS / 60ull);
    uint64_t last = (LastIdle > OpenedAt) ? LastIdle : OpenedAt;
    uint64_t age;

    if (InputPathOpen == 0u || last == 0ull || Now <= last) {
        return HRX_PIN_STALL_NONE;
    }
    age = Now - last;
    if (age <= HRX_PIN_STALL_FRAMES * interval) {
        return HRX_PIN_STALL_NONE;
    }
    return (age >= HRX_PIN_STALL_RESTART_100NS) ? HRX_PIN_STALL_RESTART : HRX_PIN_STALL_BLACK;
}

// 进入 RUN 时是否为本次 ACQUIRE 之后的第一次（RunEntered 在 ACQUIRE 时清 0）：第一次时丢弃
// 预热完成块并清零预热阶段的环溢出计数；RUN → PAUSE → RUN 时只丢弃完成块、不清计数。
// 不以"已交出帧数为 0"判定：暂停之前一帧也没有交出时，那样会再次清零。
static __inline uint32_t HrxPinRunEnterFirst(uint32_t *RunEntered)
{
    uint32_t first = (*RunEntered == 0u) ? 1u : 0u;

    *RunEntered = 1u;
    return first;
}

// 黑帧的节拍（采集时刻按协商帧间隔排开）。定时器 DPC 的到期受系统时钟粒度限制（缺省 15.625 ms，
// 帧间隔 16.67 ms 的相对到期常在第二个时钟中断才触发，只按定时器到期交黑帧会降到约 32 帧/秒），
// 因此处理函数按 NextBlack 补交：此刻已到期的黑帧逐一交出，采集时刻取节拍上的时刻，相邻黑帧
// 的时间戳恰差一个帧间隔。落后超过 HRX_PIN_BLACK_RESYNC_FRAMES 个帧间隔（例如"停止"等了
// 500 ms）时不补交积压，从此刻重新排节拍。NextBlack 为 0 表示还没有排节拍（RUN 开始）。
// 返回 1 = 此刻应交一帧黑帧，*FrameTime 是该黑帧的采集时刻（精确中断时间，100 ns）。
#define HRX_PIN_BLACK_RESYNC_FRAMES 4ull
static __inline uint32_t HrxPinBlackDue(uint64_t *NextBlack, uint64_t Now, uint64_t AvgTimePerFrame,
                                        uint64_t *FrameTime)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame : (HRX_PIN_LOCK_STABLE_100NS / 60ull);

    if (*NextBlack == 0ull || Now >= *NextBlack + HRX_PIN_BLACK_RESYNC_FRAMES * interval) {
        *FrameTime = Now;
        *NextBlack = Now + interval;
        return 1u;
    }
    if (Now >= *NextBlack) {
        *FrameTime = *NextBlack;
        *NextBlack += interval;
        return 1u;
    }
    return 0u;
}

// 交出一个来自帧 DMA 的样本（输入画面或稳定期换黑帧，采集时刻 FrameTime）之后，把下一张黑帧
// 推到 1.5 个帧间隔之后：帧 DMA 按帧率持续出帧时黑帧节拍永不到期，不在两路之间插入黑帧；
// DMA 停止出帧时，黑帧从最后一帧之后 1.5 个帧间隔起按节拍补上。
static __inline void HrxPinBlackDefer(uint64_t *NextBlack, uint64_t FrameTime, uint64_t AvgTimePerFrame)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame : (HRX_PIN_LOCK_STABLE_100NS / 60ull);

    *NextBlack = FrameTime + interval + interval / 2ull;
}

// 映射表的本次需要量与实际分配容量分开计算。调用方只有在更大分配成功后才替换指针并
// 把新需要量记为实际容量；已按小格式分配的工作区复用于大格式时不能把需要量直接写成容量。
static __inline uint32_t HrxPinMapBytes(uint32_t Width, uint32_t Height)
{
    return (uint32_t)(sizeof(uint32_t) * (Width + Height));
}

static __inline uint32_t HrxPinMapCapacityEnough(uint32_t CapacityBytes, uint32_t NeededBytes)
{
    return (CapacityBytes >= NeededBytes) ? 1u : 0u;
}

// 本帧的输出行距（字节）：分配器帧只有协商的紧密图像大小，因此三种格式都固定使用紧密
// 行距。lSurfacePitch 为 0、正负紧密值、正负短值或更长的补齐值时都得到同一结果；负值只
// 表示下游给出的方向，不能使本驱动按重叠行写出却仍报告完整的 SizeImage。
// 子类型码不在三种之内时返回 0（调用方拒绝）。
static __inline uint32_t HrxPinStride(int32_t SurfacePitch, uint32_t Subtype, uint32_t Width)
{
    uint32_t tight;

    (void)SurfacePitch;
    switch (Subtype) {
    case HRX_MODE_FMT_NV12:  tight = Width; break;
    case HRX_MODE_FMT_YUY2:  tight = Width * 2u; break;
    case HRX_MODE_FMT_RGB32: tight = Width * 4u; break;
    default:                 return 0u;
    }
    return tight;
}

// 引脚处理函数对一个领先边沿的处置。
// TakenBlock 是 HrxDmaRingTake 的返回值（< 0 = 没有完成的帧），MaybeIncomplete 是取到的帧的
// "可能不完整"标记，InputReady 是 HrxPinInputReady、转换计划已生成与帧 DMA 已打开三者的与，
// TickDue 是黑帧节拍到期（HrxPinBlackDue 返回 1）。处置规则：
// - 取到的帧标为"可能不完整"：归还并计丢帧，继续取下一帧；
// - 取到帧但输入画面不能交出（未锁定、不受支持或锁定不足 1 秒）：归还并记入稳定期换黑帧（不计丢帧），
//   写一帧无信号黑帧交出；
// - 取到帧且输入画面可交出：转换后交出；
// - 没有完成的帧而节拍到期且输入画面不能交出：写一帧无信号黑帧交出；输入画面可交出时返回 PENDING，
//   等待帧 DMA 的下一次 KsPinAttemptProcessing（黑帧仅在无画面可交时写出，避免闪黑）；
// - 其余：返回 PENDING，等待下一次 KsPinAttemptProcessing。
#define HRX_PIN_ACT_PENDING       0u  // 没有可交出的内容：解锁领先边沿并返回 STATUS_PENDING
#define HRX_PIN_ACT_FRAME         1u  // 转换取到的帧并交出
#define HRX_PIN_ACT_BLACK         2u  // 写一帧无信号黑帧并交出
#define HRX_PIN_ACT_DROP_BLACK    3u  // 归还取到的帧并记入稳定期换黑帧（不计丢帧），写一帧无信号黑帧交出
#define HRX_PIN_ACT_DROP_CONTINUE 4u  // 归还"可能不完整"的帧并计丢帧，继续取下一帧
static __inline uint32_t HrxPinFrameAction(int TakenBlock, uint32_t MaybeIncomplete,
                                           uint32_t InputReady, uint32_t TickDue)
{
    if (TakenBlock >= 0 && MaybeIncomplete != 0u) {
        return HRX_PIN_ACT_DROP_CONTINUE;
    }
    if (TakenBlock >= 0 && InputReady == 0u) {
        return HRX_PIN_ACT_DROP_BLACK;
    }
    if (TakenBlock >= 0) {
        return HRX_PIN_ACT_FRAME;
    }
    if (TickDue != 0u && InputReady == 0u) {
        return HRX_PIN_ACT_BLACK;
    }
    return HRX_PIN_ACT_PENDING;
}

// 时间戳守护拒绝一次样本时的记账规则：
// - HRX_PIN_ACT_FRAME：真实输入帧被丢弃，计入 DropTsGuard、DropCount 并置不连续标志，返回 1；
// - HRX_PIN_ACT_DROP_BLACK：稳定期内完成帧按换黑帧处理，计入 StabilizeBlack，不计入 dropped，返回 0；
// - HRX_PIN_ACT_BLACK：纯节拍黑帧紧跟上一帧到达，跳过本次合成节拍等待下一次到期，不计入 dropped，返回 0。
static __inline uint32_t HrxPinRecordTsGuard(HRX_PIN_STREAM_STATS *Stats, uint32_t Action)
{
    if (Action == HRX_PIN_ACT_FRAME) {
        HrxPinRecordDrop(Stats, HRX_DROP_REASON_TS_GUARD);
        return 1u;
    }
    if (Action == HRX_PIN_ACT_DROP_BLACK) {
        HrxPinRecordStabilizeBlack(Stats);
    }
    return 0u;
}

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
// 目标频率 ÷ AUPLL 频率的分数（driver/ratapprox.h 的 RkgRatApprox）后放大（上方函数），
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
