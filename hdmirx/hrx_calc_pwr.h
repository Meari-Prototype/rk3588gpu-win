// hrx_calc_pwr.h：快照与两项判定、快照解码、5V 去抖与检测脚、DDC 两个脚的电气配置与电平采样、上电与下电的步骤表与执行器。
// 文档：HRX-CAP-CTRL-REG（快照与判定）、HRX-CAP-CTRL-HPD（5V）、HRX-CAP-CTRL-PWR（步骤表与执行器）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。只依赖 hrx_regs.h，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"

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
