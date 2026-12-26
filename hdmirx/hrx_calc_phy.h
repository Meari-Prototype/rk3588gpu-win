// hrx_calc_phy.h：写 EDID 的寄存器序列与写入后的校验、DDC 从机复位、5V 有效后的子模块与 PHY 配置。
// 文档：HRX-CAP-CTRL-EDID、HRX-CAP-CTRL-PHY
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。先包含 hrx_regs.h 与所依赖的子头，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"
#include "hrx_calc_pwr.h"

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
