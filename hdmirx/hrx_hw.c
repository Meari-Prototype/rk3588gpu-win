// hrx_hw.c：接收控制器的硬件访问——只读快照（HRX-CAP-CTRL-REG）、上电与下电
// （HRX-CAP-CTRL-PWR）、只读探测与 EDID 的写入回读、HPD、5V 采样（HRX-CAP-AVS-PROP 的
// 属性请求的硬件部分）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 访问规则（[HRX-CAP-CTRL] 的"快照"与 [HRX-CAP-CTRL] 的"电源域、时钟、复位与引脚
// 寄存器"两表）：PMU1、CRU、PMU1CRU、SYS_GRF、IOC（bus_ioc 一块映射覆盖两块 IOC）在
// 常开的域里，直接读；VO1_GRF 仅在 PD_VO1 已上电且 CLKGATE_CON(59) bit12（PCLK_VO1GRF）
// 为 0 时读；GPIO2 仅在 CLKGATE_CON(17) bit0（PCLK_GPIO2）为 0 时读——条件不满足时该项
// 标为"未读"，不访问。原因：时钟关闭时读外设寄存器，总线不应答，整机停止响应。
// 快照只读：不为读 VO1_GRF 而打开 PCLK_VO1GRF（开发板实测它平时是关闭的，见 [HRX-CAP-CTRL]
// "快照"一节）。上电序列在打开 PCLK_VO1GRF 的两步之间写 VO1_GRF（上电步骤表第 16～18 步）。
// 步骤表与执行器是 hrx_calc.h 的纯函数，本文件提供 MMIO 回调与两个入口；只读探测按
// [HRX-CAP-CTRL] 的 11 个偏移只读接收控制器；EDID 的写入按 [HRX-CAP-CTRL] 的"写入与回读"的十项写
// PHY_CONFIG、HDCP2_CONFIG、I2C_SLAVE_CONFIG1、SCDC_REGBANK_CONFIG0、定时器基准与 MAINUNIT_0 的
// 锁定位、DMA_CONFIG11、DMA_CONFIG10，写完之后的校验由 hrx_calc.h 的 HrxVerifyEdidWrite
// 经 HrxHwEdidReadback 读两遍；HPD 只写 SCDC_CONFIG 的 HPDLOW 与 CORE_CONFIG，置位成功后由
// HrxHwPhyConfigure 在 5V 有效时写 POWERPROVIDED 并执行子模块与 PHY 配置；hrxdiag ddc 只读 DDC
// 两脚的 IOC 寄存器、SYS_GRF 0x384 与接收控制器的 10 个寄存器（hrx_diag.h 的偏移表）。
// 存储核对（HrxHwEdidStoreCheck）经同一条回读路径读出 256 字节，与档位的 EDID 比较并写一行日志；DDC 两根线与 HPD 脚的电平从 GPIO3 的 EXT_PORT 采样，
// GPIO3 只在采样时临时映射一页（不在自映射块表里）。接收控制器的访问都在"能否访问"通过之后，
// 写之前先把日志落盘；GPIO2 与 GPIO3 只读 EXT_PORT。

#include "hrx.h"
#include <ntstrsafe.h>
// 只读探测的偏移表（HrxProbeOffsets）在 hrx_diag.h：本编译单元需要它时自己包含
//（hrx.h 不含 hrx_diag.h，GUID 的定义次序见 hrx.h 的文件头）。
#include "hrx_diag.h"

// 读一个 32 位寄存器：块未映射时返回 FALSE，不访问。偏移在块长度之内（快照表固定，
// 最大 0x213C < bus_ioc 的 0x3000），无需再查。
static BOOLEAN HrxHwReadReg32(PHRX_DEVICE Ctx, uint8_t Block, uint32_t Offset, uint32_t *Value)
{
    const HRX_REG_BLOCK *b = &Ctx->Blocks[Block];

    if (b->Virtual == NULL) {
        return FALSE;
    }
    *Value = *(volatile uint32_t *)((PUCHAR)b->Virtual + Offset);
    return TRUE;
}

// 读快照（[HRX-CAP-CTRL] 的"快照"一节）。顺序：先按快照表顺序读常开域的五类块
// （PMU、CRU、PMU1CRU、SYS_GRF、IOC），再按门控条件读 VO1_GRF 与 GPIO2。
// 某块没有映射时该块的项标为"未读"，快照的"有效"位为 0。
VOID HrxHwSnapshot(PHRX_DEVICE Ctx, HRX_SNAPSHOT *Out)
{
    BOOLEAN unmapped = FALSE;   // 快照涉及的块是否有未映射的（决定"有效"位）
    BOOLEAN canReadVo1;         // VO1_GRF 的读条件
    BOOLEAN canReadGpio2;       // GPIO2 的读条件
    uint32_t i;

    PAGED_CODE();
    RtlZeroMemory(Out, sizeof(*Out));

    // 快照涉及的 7 个块（接收控制器窗口不在快照里）：先查映射，未映射的块记为无效。
    {
        static const uint8_t snapBlocks[7] = {
            HRX_BLOCK_PMU1, HRX_BLOCK_CRU, HRX_BLOCK_PMU1CRU, HRX_BLOCK_SYS_GRF,
            HRX_BLOCK_VO1_GRF, HRX_BLOCK_BUS_IOC, HRX_BLOCK_GPIO2,
        };
        for (i = 0; i < 7u; i++) {
            if (Ctx->Blocks[snapBlocks[i]].Virtual == NULL) {
                unmapped = TRUE;
            }
        }
    }

    // 第一遍：常开域的块（VO1_GRF 与 GPIO2 的项留到第二遍），按快照表顺序。
    for (i = 0; i < HRX_SNAP_COUNT; i++) {
        uint32_t v;
        if (HrxSnapRegs[i].Block == HRX_BLOCK_VO1_GRF || HrxSnapRegs[i].Block == HRX_BLOCK_GPIO2) {
            continue;
        }
        if (HrxHwReadReg32(Ctx, HrxSnapRegs[i].Block, HrxSnapRegs[i].Offset, &v)) {
            Out->Value[i] = v;
            Out->ReadMask |= 1u << i;
        }
    }

    // 第二遍：先查门控再读。VO1_GRF 的条件用已读出的 PMU 与 CLKGATE_CON(59) 判定；
    // 依据读数缺失（PMU1 或 CRU 未读，例如块未映射）时条件不成立，不访问。
    canReadVo1 = HrxSnapRead(Out, HRX_SNAP_PMU1_150) && HrxSnapRead(Out, HRX_SNAP_PMU1_290) &&
                 HrxSnapRead(Out, HRX_SNAP_CLKGATE_59) &&
                 ((Out->Value[HRX_SNAP_PMU1_150] >> HRX_PMU1_PD_VO1_REQ_BIT) & 1u) == 0u &&
                 ((Out->Value[HRX_SNAP_PMU1_290] >> HRX_PMU1_PD_VO1_DONE_BIT) & 1u) != 0u &&
                 ((Out->Value[HRX_SNAP_CLKGATE_59] >> HRX_GATE_PCLK_VO1GRF_BIT) & 1u) == 0u;
    if (canReadVo1) {
        for (i = HRX_SNAP_VO1_GRF_004; i <= HRX_SNAP_VO1_GRF_008; i++) {
            uint32_t v;
            if (HrxHwReadReg32(Ctx, HrxSnapRegs[i].Block, HrxSnapRegs[i].Offset, &v)) {
                Out->Value[i] = v;
                Out->ReadMask |= 1u << i;
            }
        }
    }
    canReadGpio2 = HrxSnapRead(Out, HRX_SNAP_CLKGATE_17) &&
                   ((Out->Value[HRX_SNAP_CLKGATE_17] >> HRX_GATE_PCLK_GPIO2_BIT) & 1u) == 0u;
    if (canReadGpio2) {
        uint32_t v;
        if (HrxHwReadReg32(Ctx, HrxSnapRegs[HRX_SNAP_GPIO2_070].Block,
                           HrxSnapRegs[HRX_SNAP_GPIO2_070].Offset, &v)) {
            Out->Value[HRX_SNAP_GPIO2_070] = v;
            Out->ReadMask |= 1u << HRX_SNAP_GPIO2_070;
        }
    }

    Out->Valid = unmapped ? 0u : 1u;
}

// 把快照写两行 I 级日志（[HRX-CAP-CTRL] "快照"：启动设备成功之后读一次，写两行）：
// 一行汇总（有效位、已读数与掩码），一行按快照表顺序的 29 个读数（未读的项写 --------）。
VOID HrxHwLogSnapshot(const HRX_SNAPSHOT *Snap)
{
    CHAR line[512];  // 与 hrx_log.c 的单行上限一致
    SIZE_T used = 0;
    ULONG read = 0;
    ULONG i;
    NTSTATUS status;

    for (i = 0; i < HRX_SNAP_COUNT; i++) {
        if ((Snap->ReadMask >> i) & 1u) {
            read++;
        }
    }
    HrxLogLine(HRX_LOG_INFO, "snapshot: valid %u, %lu of %u read (mask 0x%08X)",
               Snap->Valid, read, (ULONG)HRX_SNAP_COUNT, Snap->ReadMask);

    // 第二行：29 个读数，每项 9 字符（未读的项写 --------），共 261 字符，行上限之内。
    status = RtlStringCbPrintfA(line, sizeof(line), "snapshot regs:");
    if (!NT_SUCCESS(status)) {
        return;
    }
    used = 14;  // "snapshot regs:" 的长度（与上面的格式串一致）
    for (i = 0; i < HRX_SNAP_COUNT; i++) {
        if ((Snap->ReadMask >> i) & 1u) {
            status = RtlStringCbPrintfA(line + used, sizeof(line) - used, " %08X", Snap->Value[i]);
        } else {
            status = RtlStringCbPrintfA(line + used, sizeof(line) - used, " --------");
        }
        if (!NT_SUCCESS(status)) {
            return;
        }
        used += 9;
    }
    HrxLogLine(HRX_LOG_INFO, "%s", line);
}

// =====================================================================================================================
// 上电与下电（HRX-CAP-CTRL-PWR）：[HRX-CAP-CTRL] 的"上电步骤表""下电步骤表"
// "失败与回退"三节。步骤表与执行器在 hrx_calc.h，这里提供 MMIO 回调与两个入口；
// 诊断属性 POWER、PROBE 与信号线程的 HrxSignalBringUp 都经这两个入口。
// =====================================================================================================================

// ---- 执行器的 MMIO 回调（Cookie 为设备上下文） ----

// 读：块未映射时返回 0。"能否上电"已保证涉及的块已映射；未映射时回读核对会发现，
// 按"失败与回退"走恢复。
static uint32_t HrxHwStepRead(void *Cookie, uint32_t Block, uint32_t Offset)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Cookie;

    if (ctx->Blocks[Block].Virtual == NULL) {
        return 0u;
    }
    return *(volatile uint32_t *)((PUCHAR)ctx->Blocks[Block].Virtual + Offset);
}

// 写：块未映射时不写；回读核对会发现并走恢复。
static void HrxHwStepWrite(void *Cookie, uint32_t Block, uint32_t Offset, uint32_t Value)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Cookie;

    if (ctx->Blocks[Block].Virtual == NULL) {
        return;
    }
    *(volatile uint32_t *)((PUCHAR)ctx->Blocks[Block].Virtual + Offset) = Value;
}

// 延时：忙等（上电与恢复各两处 150 µs）。任意 IRQL 可用。
static void HrxHwStepWait(void *Cookie, uint32_t Us)
{
    UNREFERENCED_PARAMETER(Cookie);
    KeStallExecutionProcessor(Us);
}

// 每一步之前的通知：把日志落盘（[HRX-CAP-CTRL] 的"上电步骤表"：每一步之前把日志落盘）。
static void HrxHwStepBefore(void *Cookie, uint32_t Num)
{
    UNREFERENCED_PARAMETER(Cookie);
    UNREFERENCED_PARAMETER(Num);
    HrxLogPersist();
}

// 找步骤表里一个写步或读改步（按步号）——失败日志里写寄存器名用。
static const HRX_PWR_STEP *HrxHwFindStep(const HRX_PWR_PLAN *Plan, uint32_t Num)
{
    uint32_t i;

    for (i = 0; i < Plan->Count; i++) {
        if (Plan->Step[i].Num == Num &&
            (Plan->Step[i].Kind == HRX_STEP_WRITE || Plan->Step[i].Kind == HRX_STEP_UPDATE)) {
            return &Plan->Step[i];
        }
    }
    return NULL;
}

// 恢复失败的一行 E 级日志（步号、寄存器、偏移、期望值与读数；失败步数）。
static VOID HrxHwLogRecoveryFail(const char *What, const HRX_PWR_PLAN *Plan, const HRX_STEP_RESULT *Res)
{
    const HRX_PWR_STEP *s = HrxHwFindStep(Plan, Res->FailedNum);

    if (s != NULL) {
        HrxLogLine(HRX_LOG_ERROR,
                   "%s: recovery step %u (%s+0x%X) readback mismatch: want 0x%X got 0x%X (%u mismatch step(s))"
                   " -> STATUS_INVALID_DEVICE_STATE, state FAILED",
                   What, Res->FailedNum, HrxBlockDesc[s->Block].Name, Res->FailedOffset,
                   Res->Expected, Res->Read, Res->FailCount);
    } else {
        HrxLogLine(HRX_LOG_ERROR,
                   "%s: recovery step %u readback mismatch: want 0x%X got 0x%X (%u mismatch step(s))"
                   " -> STATUS_INVALID_DEVICE_STATE, state FAILED",
                   What, Res->FailedNum, Res->Expected, Res->Read, Res->FailCount);
    }
}

// "能否上电"不通过的一行原因（Reg 是快照表下标的分支）：寄存器名与位、读数；寄存器未读
// （Bit 为 HRX_SNAP_BIT_NONE）时写 unread，不打位号 0xFFFFFFFF。同一键下的两种写法
// 共用"只写第一次"的计数。
static VOID HrxHwLogNotReady(PCSTR Key, const HRX_GATE_CHECK *Chk)
{
    if (Chk->Bit == HRX_SNAP_BIT_NONE) {
        HrxLogRejectOnce(HRX_LOG_ERROR, Key,
                         "power on: not ready, item %u (%s unread) -> STATUS_DEVICE_NOT_READY",
                         Chk->Item, HrxSnapRegs[Chk->Reg].Name);
    } else {
        HrxLogRejectOnce(HRX_LOG_ERROR, Key,
                         "power on: not ready, item %u (%s bit %u reads 0x%08X) -> STATUS_DEVICE_NOT_READY",
                         Chk->Item, HrxSnapRegs[Chk->Reg].Name, Chk->Bit, Chk->Value);
    }
}

// 失败步写进出参（FailInfo 为 NULL 时不写）。
static VOID HrxHwFillFailInfo(HRX_STEP_RESULT *FailInfo, const HRX_STEP_RESULT *Res)
{
    if (FailInfo != NULL) {
        *FailInfo = *Res;
    }
}

// 成功路径的清零出参。
static VOID HrxHwClearFailInfo(HRX_STEP_RESULT *FailInfo)
{
    HRX_STEP_RESULT none;

    none.DoneSteps = 0u;
    none.FailedNum = 0u;
    none.FailedOffset = 0u;
    none.Expected = 0u;
    none.Read = 0u;
    none.FailCount = 0u;
    HrxHwFillFailInfo(FailInfo, &none);
}

// 下电或回退时跳过第 20 步（PHY_CONFIG）恢复的一行原因：恢复的对象、窗口或寄存器、判定的
// 项与读数（同一原因只写第一次，其后计数）。恢复范围仍是第 1～18 步与第 21 步（CRU、IOC、GRF）。
static VOID HrxHwLogPhySkip(int WindowMapped, const HRX_GATE_CHECK *Chk)
{
    if (!WindowMapped) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "power off: controller window",
                         "power off: PHY_CONFIG restore skipped: controller window mapped 0 (PHY_CONFIG+0x%X), access item %u value 0x%08X -> restoring steps 1..18 and 21 (CRU/IOC/GRF)",
                         HRX_CTRL_PHY_CONFIG, Chk->Item, Chk->Value);
    } else if (Chk->Reg >= HRX_SNAP_COUNT) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "power off: phy restore",
                         "power off: PHY_CONFIG restore skipped (access check item %u) -> restoring steps 1..18 and 21 (CRU/IOC/GRF)",
                         Chk->Item);
    } else if (Chk->Bit == HRX_SNAP_BIT_NONE) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "power off: phy restore",
                         "power off: PHY_CONFIG restore skipped, item %u (%s unread) -> restoring steps 1..18 and 21 (CRU/IOC/GRF)",
                         Chk->Item, HrxSnapRegs[Chk->Reg].Name);
    } else {
        HrxLogRejectOnce(HRX_LOG_WARNING, "power off: phy restore",
                         "power off: PHY_CONFIG restore skipped, item %u (%s bit %u reads 0x%08X) -> restoring steps 1..18 and 21 (CRU/IOC/GRF)",
                         Chk->Item, HrxSnapRegs[Chk->Reg].Name, Chk->Bit, Chk->Value);
    }
}

// 写入控制器状态 CtrlState：持 CtlLock 只做这一次赋值（hrx.h 设备上下文的锁约定：Snapshot
// 与 CtrlState 的写入和读取持 CtlLock）。写方已由诊断路径单飞闸或 PnP 串行化，锁只让诊断属性
// STATE 一次拷出的状态与快照前后一致。
static VOID HrxHwCtrlStateSet(PHRX_DEVICE Ctx, uint32_t State)
{
    KIRQL irql;

    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    Ctx->CtrlState = State;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
}

// 上电：判定、执行 21 步、失败回退。契约（串行化、IRQL、返回值）见 hrx.h 的原型注释。
NTSTATUS HrxPowerOn(PHRX_DEVICE Ctx, HRX_STEP_RESULT *FailInfo)
{
    const HRX_STEP_CALLBACKS cb = { HrxHwStepRead, HrxHwStepWrite, HrxHwStepWait, HrxHwStepBefore };
    HRX_SNAPSHOT snap;
    HRX_PWR_PLAN plan;
    HRX_STEP_RESULT res;
    HRX_GATE_CHECK chk;
    KIRQL irql;

    PAGED_CODE();
    // 已上电（IDLE）时上电是幂等请求：直接成功。不再次运行步骤表，也不用当前这份
    // "已上电态"快照覆盖 PowerSnap——PowerSnap 是回退与下电的恢复基准（上电前快照），
    // 覆盖后 HrxPowerOff 会把寄存器恢复为已上电值而不是上电前值，下电就失去意义。
    if (Ctx->CtrlState == HRX_CTRL_STATE_IDLE) {
        HrxLogLine(HRX_LOG_INFO, "power on: already idle, nothing to do");
        HrxHwClearFailInfo(FailInfo);
        return STATUS_SUCCESS;
    }
    snap = Ctx->Snapshot;
    chk = HrxCheckPowerReady(&snap, Ctx->CtrlState);
    if (chk.Item != 0u) {
        // "能否上电"不通过：不写寄存器，写一行原因（寄存器名与读数；[HRX-CAP-CTRL] 的"失败与回退"）。
        // 同一原因只在第一次写行，其后计数（键按判定的项区分）。
        if (chk.Item == HRX_PWR_ITEM_STATE) {
            HrxLogRejectOnce(HRX_LOG_ERROR, "power ready: state failed",
                             "power on: not ready, item %u (state %u) -> STATUS_DEVICE_NOT_READY",
                             chk.Item, chk.Value);
        } else if (chk.Reg < HRX_SNAP_COUNT) {
            HrxHwLogNotReady(chk.Item == HRX_PWR_ITEM_PD_VO1 ? "power ready: pd vo1" : "power ready: parents",
                             &chk);
        } else {
            HrxLogRejectOnce(HRX_LOG_ERROR, "power ready: snapshot",
                             "power on: not ready, item %u (snapshot invalid) -> STATUS_DEVICE_NOT_READY", chk.Item);
        }
        HrxHwClearFailInfo(FailInfo);
        return STATUS_DEVICE_NOT_READY;
    }

    Ctx->PowerSnap = snap;                  // 回退与下电的恢复基准（上电前快照）
    Ctx->PhyInterruptsClosed = 0u;          // 每次上电后的第一次 PHY 配置重新关闭并清中断
    HrxLogLine(HRX_LOG_INFO, "power on: start");
    HrxBuildPowerOnPlan(&snap, &plan);
    HrxRunSteps(&plan, &cb, Ctx, 1, &res);
    if (res.FailedNum != 0u) {
        // 第 N 步回读不符（N <= 18 与第 21 步的写步、第 20 步的读改步）或第 19 步"能否访问"
        // 不通过：停止，按"下电步骤表"恢复。出参记上电序列的失败步（步号是上电步骤表的步号）；
        // 恢复自身的失败只写日志。
        const HRX_PWR_STEP *fs = (res.FailedNum <= 21u) ? HrxHwFindStep(&plan, res.FailedNum) : NULL;
        HRX_STEP_RESULT fail = res;
        HRX_GATE_CHECK ok = HrxGateCheckOk();   // 第 19 步"能否访问"已通过
        int windowMapped = (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual != NULL) ? 1 : 0;
        int phyAccess;

        if (fs != NULL) {
            HrxLogLine(HRX_LOG_ERROR,
                       "power on: step %u readback mismatch at %s+0x%X: want 0x%X got 0x%X, recovering steps 1..%u",
                       res.FailedNum, HrxBlockDesc[fs->Block].Name, res.FailedOffset,
                       res.Expected, res.Read, res.FailedNum);
        } else {
            HrxLogLine(HRX_LOG_ERROR,
                       "power on: access check failed (item %u, value 0x%08X), recovering all steps",
                       res.Expected, res.Read);
        }
        // 第 20 或 21 步失败时第 19 步"能否访问"已通过、第 20 步写过该寄存器，恢复表含 PHY_CONFIG
        // 的恢复步；失败步小于 20 时恢复表本来就不含它（第 19 步按 18 处理）。判定与下电共用
        // HrxPhyRestoreAllowed（窗口已映射且"能否访问"通过）。
        phyAccess = (res.FailedNum >= 20u) ? HrxPhyRestoreAllowed(windowMapped, &ok) : 0;
        if (res.FailedNum >= 20u && !phyAccess) {
            // 当前判定下不可达：窗口未映射时第 20 步的读改写读到 0、写 0，回读核对 0 = 0 通过，
            // 不会在第 20 步失败。判定条件日后改动时这一行留下跳过的原因。
            HrxLogRejectOnce(HRX_LOG_WARNING, "power on: phy restore",
                             "power on: PHY_CONFIG restore skipped: controller window mapped 0 (PHY_CONFIG+0x%X) -> recovering steps 1..18",
                             HRX_CTRL_PHY_CONFIG);
        }
        HrxBuildPowerOffPlan(&Ctx->PowerSnap, res.FailedNum, phyAccess, &plan);
        HrxRunSteps(&plan, &cb, Ctx, 0, &res);
        if (res.FailedNum != 0u) {
            HrxHwCtrlStateSet(Ctx, HRX_CTRL_STATE_FAILED);
            HrxHwLogRecoveryFail("power on", &plan, &res);
            HrxHwFillFailInfo(FailInfo, &fail);
            return STATUS_INVALID_DEVICE_STATE;
        }
        HrxLogLine(HRX_LOG_ERROR, "power on: recovered to pre-power state -> STATUS_IO_DEVICE_ERROR");
        HrxHwFillFailInfo(FailInfo, &fail);
        return STATUS_IO_DEVICE_ERROR;
    }

    // 全部 21 步已通过：第 19 步核对"能否访问"，第 20 步清 PHY_RESET 与 PHY_PDDQ，第 21 步打开
    // DDC 两脚的施密特输入（执行器核对判定涉及的 9 个寄存器、PHY_CONFIG 的两位与施密特的两位）。重读一次完整快照存入
    // Snapshot，写两行 hdmirx: snapshot 日志（[HRX-CAP-CTRL] 的"失败与回退"：完整快照的重读与
    // 落日志由 HrxPowerOn 做；上电后 PCLK_VO1GRF 关着，VO1_GRF 两项多半仍是"未读"），
    // 供诊断属性 STATE 与下一次"能否上电"使用。快照在锁外读出；存入 Snapshot 与状态置 IDLE
    // 在本函数末尾同一个 CtlLock 临界区内完成（STATE 持同一把锁一次拷出两者，不会读到半份
    // 快照或"新状态配旧快照"的组合）。
    HrxHwSnapshot(Ctx, &snap);
    HrxHwLogSnapshot(&snap);
    // 第 20 步的两位是线上应答 EDID 读取的条件：另写一行读数，供上板核对（两位应为 0）。
    // 另一行记 DDC 从机的 SDA 保持值（复位后的值，写 EDID 时写 0x80 与 0x15）和 DDC 两个脚的
    // 施密特输入（第 21 步写入值与此处的读回，两位应为 1）与驱动强度（本模块不写），解码见
    // hrx_calc.h 的 HrxDecodeDdcPins，供上板核对经线读 EDID 的条件。I2C_SLAVE_CONFIG1 是两份
    // Linux 驱动在上电之后同一阶段读改写的偏移；VCCIO3_5_IOC 在常开的域里，与快照读的 0x124、
    // 0x13C 是同一块映射。
    if (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual != NULL) {
        uint32_t phy = *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual +
                                              HRX_CTRL_PHY_CONFIG);
        uint32_t i2c = *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual +
                                              HRX_CTRL_I2C_SLAVE_CONFIG1);

        HrxLogLine(HRX_LOG_INFO, "power on: PHY_CONFIG 0x%08X (PHY_RESET %u, PHY_PDDQ %u)",
                   phy, (phy >> HRX_CTRL_PHY_RESET_BIT) & 1u, (phy >> HRX_CTRL_PHY_PDDQ_BIT) & 1u);
        // "能否上电"要求 IOC 已读，bus_ioc 在这里必已映射；未映射的分支只写原因、不访问。
        if (Ctx->Blocks[HRX_BLOCK_BUS_IOC].Virtual != NULL) {
            uint32_t drv = *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_BUS_IOC].Virtual +
                                                  HRX_DDC_PIN_DRV_OFF);
            uint32_t smt = *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_BUS_IOC].Virtual +
                                                  HRX_DDC_PIN_SMT_OFF);
            HRX_DDC_PINS pins = HrxDecodeDdcPins(drv, smt);

            HrxLogLine(HRX_LOG_INFO,
                       "power on: ddc slave I2C_SLAVE_CONFIG1 0x%08X (sda out hold 0x%02X, in hold 0x%02X; "
                       "edid write sets 0x%02X/0x%02X); pins schmitt scl %u sda %u (VCCIO3_5_IOC 0x23C "
                       "step 21 wrote 0x%08X read 0x%08X), drive scl 0x%X sda 0x%X (VCCIO3_5_IOC 0x078 0x%08X, not written)",
                       i2c, (i2c >> 8) & 0xFFu, i2c & 0xFFu, HRX_CTRL_I2C_SDA_OUT_HOLD, HRX_CTRL_I2C_SDA_IN_HOLD,
                       pins.SclSchmitt, pins.SdaSchmitt, HRX_DDC_SMT_ON_WRITE, smt, pins.SclDrive, pins.SdaDrive,
                       drv);
        } else {
            HrxLogLine(HRX_LOG_INFO,
                       "power on: ddc slave I2C_SLAVE_CONFIG1 0x%08X (sda out hold 0x%02X, in hold 0x%02X; "
                       "edid write sets 0x%02X/0x%02X); pins not read (bus_ioc window not mapped)",
                       i2c, (i2c >> 8) & 0xFFu, i2c & 0xFFu, HRX_CTRL_I2C_SDA_OUT_HOLD, HRX_CTRL_I2C_SDA_IN_HOLD);
        }
    }
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    Ctx->Snapshot = snap;
    Ctx->CtrlState = HRX_CTRL_STATE_IDLE;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    HrxLogLine(HRX_LOG_INFO, "power on: done (state idle)");
    HrxHwClearFailInfo(FailInfo);
    return STATUS_SUCCESS;
}

// 置位或撤销 HPD（本文件尾部的 EDID 与 HPD 一节）：下电序列先撤销 HPD 用到，原型在此。
NTSTATUS HrxHwHpdSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Level);

// 下电：把上电写过的全部字段恢复为上电前快照的值。契约见 hrx.h 的原型注释。
NTSTATUS HrxPowerOff(PHRX_DEVICE Ctx, HRX_STEP_RESULT *FailInfo)
{
    const HRX_STEP_CALLBACKS cb = { HrxHwStepRead, HrxHwStepWrite, HrxHwStepWait, HrxHwStepBefore };
    HRX_SNAPSHOT snap;
    HRX_PWR_PLAN plan;
    HRX_STEP_RESULT res;
    HRX_GATE_CHECK acc;
    NTSTATUS status;
    int windowMapped;
    int phyAccess;

    PAGED_CODE();
    if (Ctx->CtrlState == HRX_CTRL_STATE_OFF) {
        HrxHwClearFailInfo(FailInfo);       // 未上电：上电序列没有写过任何字段
        return STATUS_SUCCESS;
    }
    HrxLogLine(HRX_LOG_INFO, "power off: start");
    // 下电前重读一次快照，按它核对"能否访问"：撤销 HPD 与恢复第 20 步的 PHY_CONFIG 都要写
    // 接收控制器，只有确认可访问才写（时钟关闭时读写它的寄存器可能让整机停止响应）。用一份
    // 新快照而不是 Ctx->Snapshot：后者是上电成功时的读数，门控此后意外关闭时仍显示可访问。
    // 只用常开的块（PMU、CRU、PMU1CRU、GRF、IOC），不写接收控制器。
    HrxHwSnapshot(Ctx, &snap);
    acc = HrxCheckAccessReady(&snap);
    // 窗口映射缺失时也跳过 PHY 的恢复步：该步的 UPDATE 读到 0、写 0，回读核对（期望 0x3）
    // 必然失败，恢复会被误报为 FAILED。映射由 HrxMapBlocks 在启动设备时允许缺失。
    windowMapped = (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual != NULL) ? 1 : 0;
    phyAccess = HrxPhyRestoreAllowed(windowMapped, &acc);
    if (Ctx->CtrlState == HRX_CTRL_STATE_IDLE) {
        // "下电步骤表"首条：先撤销 HPD（写 SCDC_CONFIG 与 CORE_CONFIG），再执行恢复步骤表。
        // "能否访问"不通过时不写接收控制器（写原因，继续恢复——恢复的是 CRU、IOC、GRF，
        // 不依赖接收控制器的门控）；HPD 保持撤销与否不影响状态机的恢复与判定。
        status = HrxHwHpdSet(Ctx, &snap, 0u);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_WARNING, "power off: hpd revoke skipped (status 0x%08X), restoring clocks anyway", status);
        }
    }
    if (!phyAccess) {
        // 控制器不可访问或窗口未映射（上电早步失败后的 FAILED、下电时门控意外关闭一类）：
        // PHY_CONFIG 的恢复步不进恢复表，写一行原因，只恢复第 1～18 步与第 21 步（CRU、IOC、GRF）。
        HrxHwLogPhySkip(windowMapped, &acc);
    }
    HrxBuildPowerOffPlan(&Ctx->PowerSnap, 21u, phyAccess, &plan);
    HrxRunSteps(&plan, &cb, Ctx, 0, &res);
    HrxHwFillFailInfo(FailInfo, &res);      // 失败步是恢复步骤表的顺序号
    if (res.FailedNum != 0u) {
        HrxHwCtrlStateSet(Ctx, HRX_CTRL_STATE_FAILED);
        HrxHwLogRecoveryFail("power off", &plan, &res);
        return STATUS_INVALID_DEVICE_STATE;
    }
    HrxHwCtrlStateSet(Ctx, HRX_CTRL_STATE_OFF);
    HrxLogLine(HRX_LOG_INFO, "power off: done (state off)");
    return STATUS_SUCCESS;
}

// ---- 只读探测（HRX-CAP-AVS-PROP 的 PROBE 的硬件部分） ----

// 只读探测：按 [HRX-CAP-CTRL] 的"只读探测的 11 个偏移"表的顺序读接收控制器的
// 11 个寄存器，只读，不写接收控制器的任何寄存器。调用前的守卫都在本函数：
// 接收控制器窗口已映射，"能否访问"（按调用方刚读出的快照 AccessSnap 判定）通过——
// 不满足时不读，写一行原因（同一原因只写第一次，其后计数），返回
// STATUS_DEVICE_NOT_READY。通过后先把日志落盘（验收要求：第一次读接收控制器之前落盘），
// 再按表的顺序读。PASSIVE_LEVEL 调用；串行化由调用方保证（与上电下电共用单飞闸）。
NTSTATUS HrxHwProbeRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t *Out)
{
    HRX_GATE_CHECK acc;
    uint32_t i;

    PAGED_CODE();
    if (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "probe: controller window",
                         "probe: controller window not mapped -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    acc = HrxCheckAccessReady(AccessSnap);
    if (acc.Item != 0u) {
        // "能否访问"不通过：不读，写一行原因（项、寄存器、位或 unread、读数）。
        if (acc.Reg >= HRX_SNAP_COUNT) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "probe: access check",
                             "probe: access check failed, item %u -> STATUS_DEVICE_NOT_READY", acc.Item);
        } else if (acc.Bit == HRX_SNAP_BIT_NONE) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "probe: access check",
                             "probe: access check failed, item %u (%s unread) -> STATUS_DEVICE_NOT_READY",
                             acc.Item, HrxSnapRegs[acc.Reg].Name);
        } else {
            HrxLogRejectOnce(HRX_LOG_WARNING, "probe: access check",
                             "probe: access check failed, item %u (%s bit %u reads 0x%08X) -> STATUS_DEVICE_NOT_READY",
                             acc.Item, HrxSnapRegs[acc.Reg].Name, acc.Bit, acc.Value);
        }
        return STATUS_DEVICE_NOT_READY;
    }
    HrxLogPersist();
    for (i = 0; i < HRX_PROBE_COUNT; i++) {
        Out[i] = *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + HrxProbeOffsets[i]);
    }
    HrxLogLine(HRX_LOG_INFO, "probe: read %u controller registers (0x%04X..0x%04X)",
               (ULONG)HRX_PROBE_COUNT, HrxProbeOffsets[0], HrxProbeOffsets[HRX_PROBE_COUNT - 1]);
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// EDID 的写入与回读（HRX-CAP-CTRL-EDID）、HPD（HRX-CAP-CTRL-HPD）与 5V 采样。
// 共同的守卫（与 HrxHwProbeRead 相同）：接收控制器窗口已映射、"能否访问"按调用方刚读出的
// 快照判定通过——不满足时不写，写一行原因（同一原因只写第一次，其后计数），返回
// STATUS_DEVICE_NOT_READY。通过后先把日志落盘（写接收控制器之前落盘），再按
// hrx_calc.h 的十项序列写存储，之后由 HrxVerifyEdidWrite 经 HrxHwEdidReadback 读两遍校验。
// PASSIVE_LEVEL；串行化由调用方保证（与上电下电共用单飞闸）。
// =====================================================================================================================

// 回读日志行记下的 DMA_STATUS14 整字个数（读位置是否前进看前几个就够）。
#define HRX_EDID_RAW_WORDS 4u
// DDC 线电平一段文字的长度上限（嵌进核对与 ddc 的日志行；日志单行上限见 hrx_log.c 的 HRX_LOG_LINE_MAX）。
#define HRX_HW_BUS_TEXT_MAX 160u

// EDID 与 HPD 的守卫（窗口已映射加"能否访问"），三个入口共用。通过时返回 STATUS_SUCCESS。
static NTSTATUS HrxHwEdidHpdGuard(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, PCSTR What)
{
    HRX_GATE_CHECK acc;

    if (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, What,
                         "%s: controller window not mapped -> STATUS_DEVICE_NOT_READY", What);
        return STATUS_DEVICE_NOT_READY;
    }
    acc = HrxCheckAccessReady(AccessSnap);
    if (acc.Item != 0u) {
        // "能否访问"不通过：不写，写一行原因（项、寄存器、位或 unread、读数）。
        if (acc.Reg >= HRX_SNAP_COUNT) {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u -> STATUS_DEVICE_NOT_READY", What, acc.Item);
        } else if (acc.Bit == HRX_SNAP_BIT_NONE) {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u (%s unread) -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item, HrxSnapRegs[acc.Reg].Name);
        } else {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u (%s bit %u reads 0x%08X) -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item, HrxSnapRegs[acc.Reg].Name, acc.Bit, acc.Value);
        }
        return STATUS_DEVICE_NOT_READY;
    }
    HrxLogPersist();
    return STATUS_SUCCESS;
}

// 接收控制器窗口寄存器的三个基础访问函数（HrxHwCtrlRead / HrxHwCtrlWrite / HrxHwCtrlUpdateBits）
// 定义在 hrx.h，与 hrx_dma.c 共用同一份内联实现。

// 写 EDID 的十项寄存器序列由 hrx_calc.h 的纯函数 HrxBuildEdidWritePlan 生成（清 PHY 复位、
// DDC 从机一侧置 HPD 之前要就位的六项、置写使能与从地址、256 字节、清两个使能位），本文件
// 按它逐项执行。每一项的写入值与读回值都写进日志（[HRX-CAP-CTRL] 的"写入与回读"）；
// 两份 Linux 驱动只写不读的 GLOBAL_TIMER_REF_BASE 不回读，以下一项的锁定位作为读数。写完
// 之后的校验见 HrxHwEdidWrite。

// 执行序列中的一项 UPDATE：读改写一个寄存器，写后回读并写一行日志（写入值、读回值与写之前
// 的原值——复位后第一次写时原值就是复位值，上板据此判断这一项改动了什么）。
static VOID HrxHwEdidUpdate(PHRX_DEVICE Ctx, const HRX_EDID_OP *Op, uint32_t Num)
{
    uint32_t old = HrxHwCtrlRead(Ctx, Op->Offset);
    uint32_t v = HrxCtrlUpdateValue(old, Op->Mask, Op->Value);
    uint32_t got;

    HrxHwCtrlWrite(Ctx, Op->Offset, v);
    got = HrxHwCtrlRead(Ctx, Op->Offset);
    HrxLogLine(HRX_LOG_INFO, "edid: step %u %s wrote 0x%08X (mask 0x%08X, bits 0x%08X) read 0x%08X (was 0x%08X)",
               Num, Op->Name, v, Op->Mask, Op->Value, got, old);
}

// 执行序列中的一项写字节：把 EDID 的 256 个字节逐个整字写 DMA_CONFIG10（数据字段是 [7:0]），
// 写一行日志。
static VOID HrxHwEdidWriteBytes(PHRX_DEVICE Ctx, const HRX_EDID_OP *Op, uint32_t Num, const uint8_t *Edid)
{
    uint32_t i;

    for (i = 0u; i < HRX_EDID_SIZE; i++) {
        HrxHwCtrlWrite(Ctx, Op->Offset, Edid[i]);
    }
    HrxLogLine(HRX_LOG_INFO, "edid: step %u %s wrote %u bytes", Num, Op->Name, (ULONG)HRX_EDID_SIZE);
}

// 执行序列中的一项 WRITE：整字写，不回读（GLOBAL_TIMER_REF_BASE：两份 Linux 驱动只写不读；
// 接收控制器的部分偏移读起来会让整机停止响应，没有读过的偏移不读，见 registers.md"访问规则"
// 的警告）。写入是否生效看下一项 POLL 的锁定位。
static VOID HrxHwEdidWriteWord(PHRX_DEVICE Ctx, const HRX_EDID_OP *Op, uint32_t Num)
{
    HrxHwCtrlWrite(Ctx, Op->Offset, Op->Value);
    HrxLogLine(HRX_LOG_INFO, "edid: step %u %s wrote 0x%08X (%u), not read back (write-only in both Linux drivers;"
               " the lock bit in the next step shows the effect)", Num, Op->Name, Op->Value, Op->Value);
}

// 执行序列中的一项 CLEAR：先读状态寄存器（清除寄存器 - 0x8，registers.md"访问规则"：写清除
// 寄存器之前先读一次状态），再写清除寄存器，最后重读状态，三个值写一行日志。清除寄存器本身
// 两份驱动都不读，这里也不读。
static VOID HrxHwEdidClear(PHRX_DEVICE Ctx, const HRX_EDID_OP *Op, uint32_t Num)
{
    uint32_t statusOff = Op->Offset - HRX_CTRL_INT_STATUS_FROM_CLEAR;
    uint32_t before = HrxHwCtrlRead(Ctx, statusOff);
    uint32_t after;

    HrxHwCtrlWrite(Ctx, Op->Offset, Op->Value);
    after = HrxHwCtrlRead(Ctx, statusOff);
    HrxLogLine(HRX_LOG_INFO, "edid: step %u %s wrote 0x%08X (status +0x%04X before 0x%08X, after 0x%08X)",
               Num, Op->Name, Op->Value, statusOff, before, after);
}

// 执行序列中的一项 POLL：每 1 ms 读一次，判定位符合即止，至多 Op->Ms 毫秒。等到时写一行 I 级
// 日志（用时与读数）；等不到时写一行 W 级日志（读数与 MAINUNIT_0_INT_MASK_N 的读数：本模块不
// 打开屏蔽位，屏蔽关闭时状态位是否记录事件未验证），序列继续——两份 Linux 驱动同样只写错误
// 日志。PASSIVE_LEVEL（HrxHwEdidWrite 的契约）。
static VOID HrxHwEdidPoll(PHRX_DEVICE Ctx, const HRX_EDID_OP *Op, uint32_t Num)
{
    uint32_t v = HrxHwCtrlRead(Ctx, Op->Offset);
    uint32_t ms = 0u;

    while (!HrxEdidPollDone(Op, v) && ms < Op->Ms) {
        LARGE_INTEGER wait;

        wait.QuadPart = -10000;   // 1 ms（100 ns 单位，负值为相对间隔）
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
        ms++;
        v = HrxHwCtrlRead(Ctx, Op->Offset);
    }
    if (HrxEdidPollDone(Op, v)) {
        HrxLogLine(HRX_LOG_INFO, "edid: step %u %s bits 0x%08X set after %u ms (read 0x%08X)",
                   Num, Op->Name, Op->Mask, ms, v);
    } else {
        HrxLogLine(HRX_LOG_WARNING,
                   "edid: step %u %s bits 0x%08X not set within %u ms (read 0x%08X, MAINUNIT_0_INT_MASK_N 0x%08X:"
                   " the mask is left closed, whether the status latches while masked is not verified) -> continuing",
                   Num, Op->Name, Op->Mask, Op->Ms, v, HrxHwCtrlRead(Ctx, HRX_CTRL_MAINUNIT_0_INT_MASK_N));
    }
}

// 写入之后校验的回调上下文：Cookie 带设备上下文与守卫用的快照。
typedef struct {
    PHRX_DEVICE Ctx;
    const HRX_SNAPSHOT *AccessSnap;
} HRX_HW_EDID_VERIFY_CTX;

// 等待回调：用上电步骤表已在用的延时（HrxHwStepWait 的忙等，单位微秒）。
// 校验纯函数按毫秒给出等待时间，这里换算成微秒。
static void HrxHwEdidVerifyWait(void *Cookie, uint32_t Ms)
{
    HrxHwStepWait(Cookie, Ms * 1000u);
}

// 读出 256 字节回调：走 HrxHwEdidReadback，与 hrxdiag edid read 是同一条读路径。
// 守卫在写入函数开头已通过，这里重复同一守卫；读路径从两个使能位都是 0 开始、读完再清 0。
static void HrxHwEdidVerifyRead(void *Cookie, uint8_t *Out)
{
    HRX_HW_EDID_VERIFY_CTX *v = (HRX_HW_EDID_VERIFY_CTX *)Cookie;

    (VOID)HrxHwEdidReadback(v->Ctx, v->AccessSnap, Out);
}

// 写 EDID 镜像（[HRX-CAP-CTRL] 的"写入与回读"）。契约见 hrx.h 的原型注释。
// 十项序列先清 PHY_CONFIG 的 PHY_RESET 与 PHY_PDDQ、写 DDC 从机一侧置 HPD 之前要就位的六项
// （HDCP2 开关覆盖、SDA 保持值、SCDC 接收端版本、定时器基准与它的锁定），再把 256 字节
// 写进存储并把两个使能位清 0；之后由 HrxVerifyEdidWrite 等 10 ms、
// 读第一遍（只记录）、等 10 ms、读第二遍（以这一遍判定）。两遍读都经 HrxHwEdidReadback，
// 每次读完两个使能位都是 0，因此判定之后两个使能位都是 0，无论成败。
// 校验里的等待在 PASSIVE_LEVEL 进行：写寄存器、等待与回读期间不持 CtlLock（自旋锁会把
// IRQL 抬到 DISPATCH_LEVEL；撤销 HPD 时 HrxHwHpdSet 只在字段赋值时短暂持锁），诊断路径的
// 单飞闸只保证互斥、不抬 IRQL，等 10 ms 与回读都可用。
// Kind 与 Image 只用于日志：档位写 "profile N"，诊断 replug 的变体写 "variant N"（两者
// 走同一份写入、两遍回读与校验）。
static NTSTATUS HrxHwEdidWriteImage(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap,
                                    const uint8_t *Edid, uint32_t Image, PCSTR Kind,
                                    uint32_t *BadOffset)
{
    HRX_EDID_PLAN plan;
    HRX_EDID_VERIFY_RESULT verify;
    HRX_EDID_VERIFY_CALLBACKS cb;
    HRX_HW_EDID_VERIFY_CTX vctx;
    uint32_t i;
    NTSTATUS status;

    PAGED_CODE();
    *BadOffset = HRX_DIAG_EDID_BAD_NONE;
    status = HrxHwEdidHpdGuard(Ctx, AccessSnap, "edid");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    // 撤销 HPD 并记下时刻；"能否访问"刚在守卫里通过，HrxHwHpdSet 的守卫重复同两项检查。
    // 撤销失败（门控意外关闭一类）时不写 EDID。
    status = HrxHwHpdSet(Ctx, AccessSnap, 0u);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // 按十项序列写存储；每一项的写入值与读回值已在执行时写进日志。
    HrxBuildEdidWritePlan(&plan);
    for (i = 0u; i < plan.Count; i++) {
        const HRX_EDID_OP *op = &plan.Op[i];

        switch (op->Kind) {
        case HRX_EDID_OP_UPDATE:
            HrxHwEdidUpdate(Ctx, op, i + 1u);
            break;
        case HRX_EDID_OP_BYTES:
            HrxHwEdidWriteBytes(Ctx, op, i + 1u, Edid);
            break;
        case HRX_EDID_OP_WRITE:
            HrxHwEdidWriteWord(Ctx, op, i + 1u);
            break;
        case HRX_EDID_OP_CLEAR:
            HrxHwEdidClear(Ctx, op, i + 1u);
            break;
        default:
            HrxHwEdidPoll(Ctx, op, i + 1u);
            break;
        }
    }

    // 十项写完之后调用校验纯函数：读出走 HrxHwEdidReadback，等待走 HrxHwStepWait。
    vctx.Ctx = Ctx;
    vctx.AccessSnap = AccessSnap;
    cb.Wait = HrxHwEdidVerifyWait;
    cb.Read = HrxHwEdidVerifyRead;
    HrxVerifyEdidWrite(Edid, &cb, &vctx, &verify);

    // 两遍读各写一行 I 级日志：相等字节数与前 8 字节。
    HrxLogLine(HRX_LOG_INFO,
               "edid: readback pass 1: %u of %u bytes equal, first 8 bytes %02X %02X %02X %02X %02X %02X %02X %02X",
               verify.Pass[0].Equal, (ULONG)HRX_EDID_SIZE,
               verify.Pass[0].Head[0], verify.Pass[0].Head[1], verify.Pass[0].Head[2], verify.Pass[0].Head[3],
               verify.Pass[0].Head[4], verify.Pass[0].Head[5], verify.Pass[0].Head[6], verify.Pass[0].Head[7]);
    HrxLogLine(HRX_LOG_INFO,
               "edid: readback pass 2: %u of %u bytes equal, first 8 bytes %02X %02X %02X %02X %02X %02X %02X %02X",
               verify.Pass[1].Equal, (ULONG)HRX_EDID_SIZE,
               verify.Pass[1].Head[0], verify.Pass[1].Head[1], verify.Pass[1].Head[2], verify.Pass[1].Head[3],
               verify.Pass[1].Head[4], verify.Pass[1].Head[5], verify.Pass[1].Head[6], verify.Pass[1].Head[7]);

    if (verify.Match) {
        status = STATUS_SUCCESS;
    } else {
        // 以第二遍判定：不一致时 HPD 保持撤销，不保存"已写入"标记（调用方按返回状态处理）。
        // 不同取值的个数区分"读位置错开或个别字节写错"（多个取值）与"每次读到同一个字节"（1 个）。
        HrxLogLine(HRX_LOG_ERROR,
                   "edid: readback mismatch at byte %u: wrote 0x%02X read 0x%02X (pass 2: %u of %u bytes equal,"
                   " %u distinct values) -> STATUS_DEVICE_DATA_ERROR",
                   verify.BadOffset, verify.Wrote, verify.Read, verify.Pass[1].Equal, (ULONG)HRX_EDID_SIZE,
                   verify.Distinct);
        *BadOffset = verify.BadOffset;
        status = STATUS_DEVICE_DATA_ERROR;
    }
    if (NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_INFO, "edid: %s %u written, 256 bytes verified", Kind, Image);
    }
    return status;
}

// 写 EDID（档位）：按 Profile 生成后走 HrxHwEdidWriteImage。契约见 hrx.h 的原型注释。
NTSTATUS HrxHwEdidWrite(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Profile,
                        uint32_t *BadOffset)
{
    uint8_t edid[HRX_EDID_SIZE];

    PAGED_CODE();
    *BadOffset = HRX_DIAG_EDID_BAD_NONE;
    if (HrxBuildEdid(Profile, edid) != 0) {
        // 档位越界：入参不合法，由属性处理函数先挡；这里再挡一次（写出档位）。
        HrxLogLine(HRX_LOG_WARNING, "edid: profile %u out of range -> STATUS_INVALID_PARAMETER", Profile);
        return STATUS_INVALID_PARAMETER;
    }
    return HrxHwEdidWriteImage(Ctx, AccessSnap, edid, Profile, "profile", BadOffset);
}

// 写 EDID 变体（诊断 replug）：按 Variant 生成后走同一条写入、两遍回读与校验。
// 契约见 hrx.h 的原型注释。
NTSTATUS HrxHwEdidWriteVariant(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Variant,
                               uint32_t *BadOffset)
{
    uint8_t edid[HRX_EDID_SIZE];

    PAGED_CODE();
    *BadOffset = HRX_DIAG_EDID_BAD_NONE;
    if (HrxBuildEdidVariant(Variant, edid) != 0) {
        HrxLogLine(HRX_LOG_WARNING, "edid: variant %u out of range -> STATUS_INVALID_PARAMETER", Variant);
        return STATUS_INVALID_PARAMETER;
    }
    return HrxHwEdidWriteImage(Ctx, AccessSnap, edid, Variant, "variant", BadOffset);
}

// 回读 EDID：守卫与落盘同上；置读使能、读 256 字节、清使能位。hrxdiag edid read、
// HrxHwEdidWrite 写入之后的校验与 HrxHwEdidStoreCheck 都经这条路径：从两个使能位都是 0 开始、
// 读完再清 0。契约见 hrx.h 的原型注释。
// 掩码用 HRX_CTRL_EDID_EN_MASK（两个使能位的掩码），不用位号——位号 8|7 是 0x0F，
// 当掩码用会改到从地址的低 4 位而不动两个使能位。
// 日志行另记读使能之前与清使能之后的 DMA_CONFIG11、DMA_STATUS14 头 4 次读出的整字（高 24 位
// 的含义未查到，整字记下供上板判断读位置是否前进）与 HPD 电平。读使能为 1 期间不读别的寄存器：
// 两份 Linux 驱动的注释写明读写使能不清 0 会影响其他寄存器的读写，读使能期间读 DMA_CONFIG11
// 可能占掉一个字节 [推断]。
NTSTATUS HrxHwEdidReadback(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint8_t *Out)
{
    uint32_t words[HRX_EDID_RAW_WORDS] = { 0u };
    uint32_t before;
    uint32_t after;
    uint32_t i;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwEdidHpdGuard(Ctx, AccessSnap, "edid");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    before = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG11);
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_DMA_CONFIG11, HRX_CTRL_EDID_EN_MASK, HRX_CTRL_EDID_READ_EN_MASK);
    for (i = 0u; i < HRX_EDID_SIZE; i++) {
        uint32_t w = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS14);

        if (i < HRX_EDID_RAW_WORDS) {
            words[i] = w;
        }
        Out[i] = (uint8_t)(w & 0xFFu);
    }
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_DMA_CONFIG11, HRX_CTRL_EDID_EN_MASK, 0u);
    after = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG11);
    HrxLogLine(HRX_LOG_INFO,
               "edid: read 256 bytes back (hpd %u; DMA_CONFIG11 before 0x%08X after 0x%08X;"
               " DMA_STATUS14 first words 0x%08X 0x%08X 0x%08X 0x%08X)",
               Ctx->HpdLevel, before, after, words[0], words[1], words[2], words[3]);
    return STATUS_SUCCESS;
}

// DDC 两根线与 HPD 脚的电平采样，结果写成一段文字（hrx_calc.h 的"DDC 两根线与 HPD 脚的电平
// 采样"）。读之前查 PCLK_GPIO3（CRU 在常开的域里）；GPIO3 临时映射一页、读完解除，只读 EXT_PORT。
// 不能采样时文字写出原因（对象与读数）。PASSIVE_LEVEL（MmMapIoSpaceEx）。
static NTSTATUS HrxHwDdcBusSampleText(PHRX_DEVICE Ctx, HRX_DDC_BUS *Out, PCHAR Buf, size_t Len)
{
    uint32_t v[HRX_DDC_BUS_SAMPLES];
    uint32_t gate;
    uint32_t i;
    PHYSICAL_ADDRESS phys;
    PVOID map;

    PAGED_CODE();
    RtlZeroMemory(Out, sizeof(*Out));
    if (!HrxHwReadReg32(Ctx, HRX_BLOCK_CRU, HrxSnapRegs[HRX_SNAP_CLKGATE_17].Offset, &gate)) {
        if (Buf != NULL) {
            (VOID)RtlStringCbCopyA(Buf, Len, "ddc lines not sampled (cru window not mapped, PCLK_GPIO3 not checked)");
        }
        return STATUS_DEVICE_NOT_READY;
    }
    if (!HrxGpio3Readable(gate)) {
        if (Buf != NULL) {
            (VOID)RtlStringCbPrintfA(Buf, Len,
                                     "ddc lines not sampled (PCLK_GPIO3 gated off: CLKGATE_CON(17) reads 0x%08X)",
                                     gate);
        }
        return STATUS_DEVICE_NOT_READY;
    }
    phys.QuadPart = (LONGLONG)HRX_GPIO3_PHYS;
    map = MmMapIoSpaceEx(phys, HRX_GPIO3_MAP_LEN, PAGE_READWRITE | PAGE_NOCACHE);
    if (map == NULL) {
        if (Buf != NULL) {
            (VOID)RtlStringCbPrintfA(Buf, Len, "ddc lines not sampled (gpio3 at 0x%I64X+0x%X could not be mapped)",
                                     HRX_GPIO3_PHYS, HRX_GPIO3_MAP_LEN);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0u; i < HRX_DDC_BUS_SAMPLES; i++) {
        v[i] = *(volatile uint32_t *)((PUCHAR)map + HRX_GPIO_EXT_PORT_OFF);
        if (i + 1u < HRX_DDC_BUS_SAMPLES) {
            KeStallExecutionProcessor(HRX_DDC_BUS_STEP_US);
        }
    }
    MmUnmapIoSpace(map, HRX_GPIO3_MAP_LEN);
    *Out = HrxDdcBusCount(v, HRX_DDC_BUS_SAMPLES);
    if (Buf != NULL) {
        (VOID)RtlStringCbPrintfA(Buf, Len,
                                 "ddc lines low in %u samples: scl %u sda %u, hpd pin %u (gpio3 EXT_PORT first 0x%08X)",
                                 Out->Samples, Out->SclLow, Out->SdaLow, Out->HpdLow, Out->First);
    }
    return STATUS_SUCCESS;
}

NTSTATUS HrxHwDdcBusSample(PHRX_DEVICE Ctx, HRX_DDC_BUS *Out)
{
    return HrxHwDdcBusSampleText(Ctx, Out, NULL, 0u);
}

static VOID HrxHwDdcBusText(PHRX_DEVICE Ctx, PCHAR Buf, size_t Len)
{
    HRX_DDC_BUS bus;

    (VOID)HrxHwDdcBusSampleText(Ctx, &bus, Buf, Len);
}

// DDC 两根线的电平采样写一行日志（hrxdiag ddc 用）。契约见 hrx.h 的原型注释。
VOID HrxHwDdcBusLogTag(PHRX_DEVICE Ctx, PCSTR Tag)
{
    CHAR text[HRX_HW_BUS_TEXT_MAX];

    PAGED_CODE();
    HrxHwDdcBusText(Ctx, text, sizeof(text));
    HrxLogLine(HRX_LOG_INFO, "ddc: %s: %s", Tag, text);
}

VOID HrxHwDdcBusLog(PHRX_DEVICE Ctx)
{
    CHAR text[HRX_HW_BUS_TEXT_MAX];

    PAGED_CODE();
    HrxHwDdcBusText(Ctx, text, sizeof(text));
    HrxLogLine(HRX_LOG_INFO, "ddc: hpd %u, %s", Ctx->HpdLevel, text);
}

// HPD 置位后的分时采样。PHY 的每一步与每次 1 ms 轮询等待之前以 WaitAll = 0 调用，
// 到期项立即采样；配置结束后以 WaitAll = 1 补足余下目标时刻。起点是寄存器置位完成时
// 记下的 HpdAssertTime，不是配置开始或上一次采样的时刻。
VOID HrxHwHpdDdcSamplesRun(PHRX_DEVICE Ctx, int WaitAll)
{
    PAGED_CODE();
    while (Ctx->HpdDdcScheduleActive != 0u && Ctx->HpdDdcNextSample < HRX_HPD_DDC_SAMPLE_COUNT) {
        uint32_t index = Ctx->HpdDdcNextSample;
        uint32_t target = HrxHpdDdcSampleMs[index];
        uint64_t now;
        uint64_t elapsed;
        uint32_t waitMs;
        ULONGLONG qpc;
        CHAR tag[96];

        now = KeQueryInterruptTimePrecise(&qpc);
        elapsed = HrxHpdDdcElapsedMs(Ctx->HpdAssertTime, now);
        waitMs = HrxHpdDdcRemainingMs(target, (elapsed > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)elapsed);
        if (waitMs != 0u && !WaitAll) {
            return;
        }
        if (waitMs != 0u) {
            LARGE_INTEGER wait;
            wait.QuadPart = -10000LL * (LONGLONG)waitMs;
            (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
            now = KeQueryInterruptTimePrecise(&qpc);
            elapsed = HrxHpdDdcElapsedMs(Ctx->HpdAssertTime, now);
        }
        (VOID)RtlStringCbPrintfA(tag, sizeof(tag), "%u ms after hpd on (actual %llu ms)",
                                 target, (ULONG64)elapsed);
        HrxHwDdcBusLogTag(Ctx, tag);
        Ctx->HpdDdcNextSample = index + 1u;
    }
}

// 把读出的 256 字节与档位 Profile 的 EDID 比较，写一行日志。契约见 hrx.h 的原型注释。
VOID HrxHwEdidCheckLog(PHRX_DEVICE Ctx, PCSTR Tag, uint32_t Profile, const uint8_t *Got)
{
    uint8_t want[HRX_EDID_SIZE];
    HRX_EDID_COMPARE c;
    CHAR lines[HRX_HW_BUS_TEXT_MAX];
    CHAR shape[48];

    PAGED_CODE();
    if (HrxBuildEdid(Profile, want) != 0) {
        HrxLogLine(HRX_LOG_WARNING, "edid: check %s: profile %u out of range (want 0 or 1), not compared", Tag, Profile);
        return;
    }
    c = HrxEdidCompare(want, Got, HRX_EDID_SIZE);
    HrxHwDdcBusText(Ctx, lines, sizeof(lines));
    if (c.Equal == HRX_EDID_SIZE) {
        HrxLogLine(HRX_LOG_INFO, "edid: check %s (hpd %u): 256 of 256 bytes equal profile %u; %s",
                   Tag, Ctx->HpdLevel, Profile, lines);
        return;
    }
    if (c.Distinct == 1u) {
        (VOID)RtlStringCbPrintfA(shape, sizeof(shape), "all 256 bytes read 0x%02X", Got[0]);
    } else {
        (VOID)RtlStringCbPrintfA(shape, sizeof(shape), "%u distinct values", c.Distinct);
    }
    HrxLogLine(HRX_LOG_WARNING,
               "edid: check %s (hpd %u): profile %u mismatch, %u of 256 bytes equal, first at byte %u:"
               " want 0x%02X read 0x%02X; %s; %s",
               Tag, Ctx->HpdLevel, Profile, c.Equal, c.BadOffset, c.Want, c.Got, shape, lines);
}

// 读回存储并与档位 Profile 的 EDID 比较。契约见 hrx.h 的原型注释。
NTSTATUS HrxHwEdidStoreCheck(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Profile, PCSTR Tag)
{
    uint8_t got[HRX_EDID_SIZE];
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwEdidReadback(Ctx, AccessSnap, got);
    if (!NT_SUCCESS(status)) {
        // 守卫已写过原因（同一原因只写第一次）；这里补一行说明本次核对没有做。
        HrxLogLine(HRX_LOG_WARNING, "edid: check %s: not read back (status 0x%08X), not compared", Tag, status);
        return status;
    }
    HrxHwEdidCheckLog(Ctx, Tag, Profile, got);
    return STATUS_SUCCESS;
}

// 置位或撤销 HPD（[HRX-CAP-CTRL] 的"HPD"表）。契约见 hrx.h 的原型注释。
// SCDC_CONFIG 的 HPDLOW 读改写（寄存器还有 POWERPROVIDED 位，不能整字覆盖），
// CORE_CONFIG 的 HPD 电平整字写 0 或 1（主线驱动的写法）；先 SCDC_CONFIG、后 CORE_CONFIG。
// POWERPROVIDED 不在本函数写：置位成功后由 HrxHwPhyConfigure 在 5V 去抖为有时置 1，
// 接着执行子模块与 PHY 配置；撤销与下电不改动它。
NTSTATUS HrxHwHpdSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Level)
{
    NTSTATUS status;
    ULONGLONG now;
    KIRQL irql;

    PAGED_CODE();
    status = HrxHwEdidHpdGuard(Ctx, AccessSnap, "hpd");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    // 寄存器写与时刻读取在锁外；电平与时刻两个字段的更新持 CtlLock（hrx.h 设备上下文的锁约定），
    // 诊断属性持同一把锁拷出时两者前后一致。HPD 的置位与撤销计数另持 SigLock（计数的锁），两把锁
    // 不嵌套；计数按电平变化计，重复置位或撤销不计。
    if (Level != 0u) {
        ULONGLONG qpc;

        HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_SCDC_CONFIG, HRX_CTRL_HPDLOW_MASK, 0u);
        HrxHwCtrlWrite(Ctx, HRX_CTRL_CORE_CONFIG, 1u);
        now = KeQueryInterruptTimePrecise(&qpc);
        KeAcquireSpinLock(&Ctx->CtlLock, &irql);
        Ctx->HpdLevel = 1u;
        Ctx->HpdAssertTime = now;
        KeReleaseSpinLock(&Ctx->CtlLock, irql);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        HrxSignalCountHpd(&Ctx->SigCount, 1u);
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        HrxLogLine(HRX_LOG_INFO,
                   "hpd: asserted (CORE_CONFIG 1, HPDLOW 0; interrupt time [%llu.%06llu])",
                   (ULONG64)(now / 10000000u),
                   (ULONG64)((now % 10000000u) / 10u));
    } else {
        HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_SCDC_CONFIG, HRX_CTRL_HPDLOW_MASK, HRX_CTRL_HPDLOW_MASK);
        HrxHwCtrlWrite(Ctx, HRX_CTRL_CORE_CONFIG, 0u);
        now = KeQueryInterruptTime();   // 置位前按它补足 143 ms
        KeAcquireSpinLock(&Ctx->CtlLock, &irql);
        Ctx->HpdLevel = 0u;
        Ctx->HpdRevokeTime = now;
        KeReleaseSpinLock(&Ctx->CtlLock, irql);
        KeAcquireSpinLock(&Ctx->SigLock, &irql);
        HrxSignalCountHpd(&Ctx->SigCount, 0u);
        KeReleaseSpinLock(&Ctx->SigLock, irql);
        HrxLogLine(HRX_LOG_INFO, "hpd: revoked (CORE_CONFIG 0, HPDLOW 1)");
    }
    return STATUS_SUCCESS;
}

// 采样 5V 电平（[HRX-CAP-CTRL] "5V 检测"）。契约见 hrx.h 的原型注释。
NTSTATUS HrxHwFiveVSample(PHRX_DEVICE Ctx, uint32_t *Samples, uint32_t *Valid)
{
    const HRX_REG_BLOCK *gpio2 = &Ctx->Blocks[HRX_BLOCK_GPIO2];
    uint32_t gate;
    uint32_t i;

    PAGED_CODE();
    *Valid = 0u;
    if (gpio2->Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "fivev: gpio2 window",
                         "fivev: gpio2 window not mapped -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    // 读之前查 PCLK_GPIO2（CLKGATE_CON(17) bit0）：CRU 在常开的域里，读门控本身安全。
    if (!HrxHwReadReg32(Ctx, HRX_BLOCK_CRU, HrxSnapRegs[HRX_SNAP_CLKGATE_17].Offset, &gate)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "fivev: cru window",
                         "fivev: cru window not mapped, cannot check PCLK_GPIO2 -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    if ((gate >> HRX_GATE_PCLK_GPIO2_BIT) & 1u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "fivev: pclk_gpio2",
                         "fivev: PCLK_GPIO2 gated off (CLKGATE_CON(17) reads 0x%08X) -> STATUS_DEVICE_NOT_READY",
                         gate);
        return STATUS_DEVICE_NOT_READY;
    }
    // 检测脚的复用与上下拉在启动设备时写过一次（hrx_driver.c 的 HrxFiveVPinSetup）；这里
    // 只读核对。内部下拉与开发板上 100 kΩ 的外部上拉分压后脚一直读低，这时采样值没有意义，
    // 写一行原因（同一原因只写第一次），采样正常返回。
    {
        const HRX_REG_BLOCK *ioc = &Ctx->Blocks[HRX_BLOCK_BUS_IOC];

        if (ioc->Virtual != NULL) {
            uint32_t mux = *(volatile uint32_t *)((PUCHAR)ioc->Virtual + 0x04Cu);
            uint32_t pull = *(volatile uint32_t *)((PUCHAR)ioc->Virtual + HRX_SNAP_OFF_VCCIO35_124);

            if (!HrxFiveVPinConfigured(mux, pull)) {
                HrxLogRejectOnce(HRX_LOG_WARNING, "fivev: pin not configured",
                                 "fivev: 5V pin not configured for detection"
                                 " (BUS_IOC 0x04C 0x%08X, VCCIO3_5_IOC 0x124 0x%08X;"
                                 " want mux %u pull %u), the samples may read low either way",
                                 mux, pull, HRX_MUX_GPIO, HRX_PULL_NONE);
            }
        }
    }
    // 间隔 1 ms 采样 10 次（[HRX-CAP-CTRL] 的"5V 检测"；每次之间等 1 ms，最后一次后不等）。
    for (i = 0u; i < HRX_FIVEV_SAMPLES; i++) {
        LARGE_INTEGER wait;

        Samples[i] = (*(volatile uint32_t *)((PUCHAR)gpio2->Virtual + HrxSnapRegs[HRX_SNAP_GPIO2_070].Offset)
                      >> HRX_GPIO2_B7_BIT) & 1u;
        if (i + 1u < HRX_FIVEV_SAMPLES) {
            wait.QuadPart = -10000;   // 1 ms（100 ns 单位，负值为相对间隔）
            (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
        }
    }
    *Valid = 1u;
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// hrxdiag ddc 的读出（HRX-CAP-AVS-PROP 的 DDC）：DDC 两脚的引脚配置与 DDC 从机相关的接收控制器
// 寄存器，只读。偏移表在 hrx_diag.h（HrxDiagDdcPinOffsets、HrxDiagDdcCtrlOffsets）。
// =====================================================================================================================

// DDC 两脚的 4 个 IOC 寄存器。契约见 hrx.h 的原型注释。
NTSTATUS HrxHwDdcPinRead(PHRX_DEVICE Ctx, uint32_t *Out)
{
    const HRX_REG_BLOCK *ioc = &Ctx->Blocks[HRX_BLOCK_BUS_IOC];
    uint32_t i;

    PAGED_CODE();
    if (ioc->Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "ddc: ioc window",
                         "ddc: bus_ioc window not mapped, pins not read -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    for (i = 0u; i < HRX_DIAG_DDC_PIN_COUNT; i++) {
        Out[i] = *(volatile uint32_t *)((PUCHAR)ioc->Virtual + HrxDiagDdcPinOffsets[i]);
    }
    return STATUS_SUCCESS;
}

// DDC 从机相关的 10 个接收控制器寄存器。契约见 hrx.h 的原型注释。读完写一行 I 级日志，把读数
// 留在驱动日志里（上板时日志与 hrxdiag 的输出可以单独对照）。
NTSTATUS HrxHwDdcCtrlRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t *Out)
{
    NTSTATUS status;
    uint32_t i;

    PAGED_CODE();
    status = HrxHwEdidHpdGuard(Ctx, AccessSnap, "ddc");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    for (i = 0u; i < HRX_DIAG_DDC_CTRL_COUNT; i++) {
        Out[i] = HrxHwCtrlRead(Ctx, HrxDiagDdcCtrlOffsets[i]);
    }
    HrxLogLine(HRX_LOG_INFO,
               "ddc: GLOBAL_SWENABLE 0x%08X PHY_CONFIG 0x%08X I2C_SLAVE_CONFIG1 0x%08X HDCP2_CONFIG 0x%08X"
               " SCDC_CONFIG 0x%08X SCDC_REGBANK_CONFIG0 0x%08X DMA_CONFIG11 0x%08X MAINUNIT_0_INT_STATUS 0x%08X"
               " MAINUNIT_0_INT_MASK_N 0x%08X SCDC_INT_STATUS 0x%08X",
               Out[0], Out[1], Out[2], Out[3], Out[4], Out[5], Out[6], Out[7], Out[8], Out[9]);
    return STATUS_SUCCESS;
}

// 接收控制器专用的最小复位。整段下电里与本故障有关的是四根复位及随后的 DDC 字段恢复；
// 时钟、PD_VO1、引脚复用与 GRF 保持不变。调用方持诊断单飞闸，Profile 必须已经写入过。
NTSTATUS HrxHwDdcReset(PHRX_DEVICE Ctx, uint32_t Profile, HRX_DDC_RESET_RESULT *Result)
{
    const HRX_STEP_CALLBACKS cb = { HrxHwStepRead, HrxHwStepWrite, HrxHwStepWait, HrxHwStepBefore };
    HRX_SNAPSHOT snap;
    HRX_PWR_PLAN plan;
    uint8_t before[HRX_EDID_SIZE];
    uint8_t after[HRX_EDID_SIZE];
    uint8_t expected[HRX_EDID_SIZE];
    NTSTATUS status;
    uint32_t pins[HRX_DIAG_DDC_PIN_COUNT] = { 0u };
    KIRQL irql;

    PAGED_CODE();
    RtlZeroMemory(Result, sizeof(*Result));
    Result->BeforeEdid.BadOffset = HRX_EDID_VERIFY_BAD_NONE;
    Result->AfterEdid.BadOffset = HRX_EDID_VERIFY_BAD_NONE;
    if (HrxBuildEdid(Profile, expected) != 0) {
        HrxLogLine(HRX_LOG_WARNING, "ddc reset: profile %u out of range (want 0 or 1), reset not run", Profile);
        return STATUS_INVALID_PARAMETER;
    }
    HrxHwSnapshot(Ctx, &snap);
    Result->BeforeBusStatus = (uint32_t)HrxHwDdcBusSample(Ctx, &Result->BeforeBus);
    status = HrxHwEdidReadback(Ctx, &snap, before);
    Result->BeforeReadStatus = (uint32_t)status;
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_WARNING,
                   "ddc reset: not run, before EDID read status 0x%08X, before bus status 0x%08X",
                   status, Result->BeforeBusStatus);
        return status;
    }
    Result->BeforeEdid = HrxEdidCompare(expected, before, HRX_EDID_SIZE);
    if (Ctx->HpdLevel != 0u) {
        status = HrxHwHpdSet(Ctx, &snap, 0u);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_WARNING, "ddc reset: not run, HPD revoke status 0x%08X", status);
            return status;
        }
    }

    HrxBuildDdcResetPlan(&plan);
    HrxRunSteps(&plan, &cb, Ctx, 1, &Result->Reset);
    // 四根复位使 CORE_CONFIG 回到撤销态，也使已关闭的中断组回到复位值。HpdLevel 与 Snapshot
    // 的更新持 CtlLock（hrx.h 设备上下文的锁约定）；快照在锁外读出。
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    Ctx->HpdLevel = 0u;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    Ctx->HpdDdcScheduleActive = 0u;
    Ctx->HpdDdcNextSample = 0u;
    Ctx->PhyInterruptsClosed = 0u;
    HrxHwSnapshot(Ctx, &snap);
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    Ctx->Snapshot = snap;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    Result->AfterBusStatus = (uint32_t)HrxHwDdcBusSample(Ctx, &Result->AfterBus);
    if (Result->Reset.FailedNum != 0u) {
        Result->AfterReadStatus = (uint32_t)STATUS_DEVICE_NOT_READY;
        status = STATUS_IO_DEVICE_ERROR;
    } else {
        status = HrxHwEdidReadback(Ctx, &snap, after);
        Result->AfterReadStatus = (uint32_t)status;
        if (NT_SUCCESS(status)) {
            Result->AfterEdid = HrxEdidCompare(expected, after, HRX_EDID_SIZE);
            if (Result->AfterEdid.Equal != HRX_EDID_SIZE) {
                status = STATUS_DEVICE_DATA_ERROR;
            } else if (NT_SUCCESS((NTSTATUS)Result->AfterBusStatus) && HrxDdcSdaHeldLow(&Result->AfterBus)) {
                status = STATUS_DEVICE_DATA_ERROR;
            }
        }
    }
    if (NT_SUCCESS(HrxHwEdidHpdGuard(Ctx, &snap, "ddc reset"))) {
        Result->PhyConfig = HrxHwCtrlRead(Ctx, HRX_CTRL_PHY_CONFIG);
        Result->I2cSlave = HrxHwCtrlRead(Ctx, HRX_CTRL_I2C_SLAVE_CONFIG1);
        Result->DmaConfig = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG11);
    }
    if (NT_SUCCESS(HrxHwDdcPinRead(Ctx, pins))) {
        Result->Schmitt = pins[3];
    }
    HrxLogLine(NT_SUCCESS(status) ? HRX_LOG_INFO : HRX_LOG_WARNING,
               "ddc reset: %u of %u steps done, first failed step %u; before bus status 0x%08X scl %u sda %u,"
               " after bus status 0x%08X scl %u sda %u; before EDID %u/256 read 0x%08X,"
               " after EDID %u/256 read 0x%08X; PHY_CONFIG 0x%08X I2C_SLAVE_CONFIG1 0x%08X"
               " DMA_CONFIG11 0x%08X schmitt 0x%08X -> status 0x%08X",
               Result->Reset.DoneSteps, plan.Count, Result->Reset.FailedNum,
               Result->BeforeBusStatus, Result->BeforeBus.SclLow, Result->BeforeBus.SdaLow,
               Result->AfterBusStatus, Result->AfterBus.SclLow, Result->AfterBus.SdaLow,
               Result->BeforeEdid.Equal, Result->BeforeReadStatus,
               Result->AfterEdid.Equal, Result->AfterReadStatus,
               Result->PhyConfig, Result->I2cSlave, Result->DmaConfig, Result->Schmitt, status);
    return status;
}

// =====================================================================================================================
// 子模块与 PHY 配置（HRX-CAP-CTRL-PHY）。计划与执行器在 hrx_calc.h；这里提供 MMIO、等待与
// 每步日志。5V 无效时不写寄存器，任一超时或回读不符即停止，按本次未锁定返回。
// =====================================================================================================================

static void HrxHwPhyWaitMs(void *Cookie, uint32_t Ms)
{
    LARGE_INTEGER wait;

    UNREFERENCED_PARAMETER(Cookie);
    wait.QuadPart = -10000LL * (LONGLONG)Ms;
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
}

static void HrxHwPhyBefore(void *Cookie, uint32_t Num)
{
    UNREFERENCED_PARAMETER(Num);
    HrxHwHpdDdcSamplesRun((PHRX_DEVICE)Cookie, 0);
}

static void HrxHwPhyBeforeWait(void *Cookie)
{
    HrxHwHpdDdcSamplesRun((PHRX_DEVICE)Cookie, 0);
}

static void HrxHwPhyWaitUs(void *Cookie, uint32_t Us)
{
    HrxHwHpdDdcSamplesRun((PHRX_DEVICE)Cookie, 0);
    HrxHwStepWait(Cookie, Us);
}

static uint64_t HrxHwPhyNow100ns(void *Cookie)
{
    ULONGLONG qpc;

    UNREFERENCED_PARAMETER(Cookie);
    return KeQueryInterruptTimePrecise(&qpc);
}

NTSTATUS HrxHwPhyConfigure(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap,
                           HRX_PHY_PLAN *Plan, HRX_PHY_RESULT *Result)
{
    const HRX_PHY_CALLBACKS cb = {
        HrxHwStepRead, HrxHwStepWrite, HrxHwPhyWaitMs, HrxHwPhyWaitUs,
        HrxHwPhyBefore, NULL, HrxHwPhyNow100ns, HrxHwPhyBeforeWait
    };
    uint32_t samples[HRX_FIVEV_SAMPLES] = { 0u };
    uint32_t valid = 0u;
    HRX_POWERPROVIDED_PLAN pp;
    HRX_SNAP_DECODE decode;
    NTSTATUS status;
    uint32_t refHz;

    PAGED_CODE();
    status = HrxHwEdidHpdGuard(Ctx, AccessSnap, "phy");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = HrxHwFiveVSample(Ctx, samples, &valid);
    pp = HrxPowerProvidedPlan(NT_SUCCESS(status) ? valid : 0u, samples);
    if (!pp.Write || !pp.Value) {
        HrxLogLine(HRX_LOG_WARNING,
                   "phy: not configured: 5V debounce is not present (status 0x%08X, valid %u, %u of %u samples low)"
                   " -> STATUS_DEVICE_NOT_READY",
                   status, valid, pp.Low, (ULONG)HRX_FIVEV_SAMPLES);
        return STATUS_DEVICE_NOT_READY;
    }
    HrxLogLine(HRX_LOG_INFO, "phy: 5V present (%u of %u samples low), configuring", pp.Low,
               (ULONG)HRX_FIVEV_SAMPLES);
    HrxHwDdcBusLogTag(Ctx, "before phy");
    HrxDecodeSnapshot(AccessSnap, &decode);
    refHz = decode.Hdcp1RootHz;
    if (refHz == 0u) {
        refHz = HRX_CTRL_IREF_CLK_HZ;
        HrxLogLine(HRX_LOG_WARNING, "phy: clk_hdmirx_ref could not be calculated from the snapshot;"
                   " GLOBAL_TIMER_REF_BASE uses the Linux constant %u", refHz);
    }
    HrxBuildPhyPlan(Ctx->PhyInterruptsClosed == 0u, refHz, Plan);
    HrxRunPhyPlan(Plan, &cb, Ctx, Result);
    if (Plan->FirstCount != 0u && Result->DoneSteps >= Plan->FirstCount) {
        Ctx->PhyInterruptsClosed = 1u;
    }
    HrxHwDdcBusLogTag(Ctx, "after phy");
    HrxLogLine((Result->FailedNum != 0u) ? HRX_LOG_WARNING : HRX_LOG_INFO,
               "phy: %u of %u steps done in %u ms, PHY_CONFIG 0x%08X, SYS_GRF 0x384 0x%08X,"
               " first failed step %u (offset 0x%X, want 0x%08X, read 0x%08X)",
               Result->DoneSteps, Plan->Count, Result->ElapsedMs, Result->FinalPhyConfig,
               Result->FinalSramStatus, Result->FailedNum, Result->FailedOffset,
               Result->Expected, Result->Read);
    if (Result->FailedNum != 0u) {
        return STATUS_IO_DEVICE_ERROR;
    }
    return STATUS_SUCCESS;
}

NTSTATUS HrxHwSramStatusRead(PHRX_DEVICE Ctx, uint32_t *Out)
{
    PAGED_CODE();
    if (!HrxHwReadReg32(Ctx, HRX_BLOCK_SYS_GRF, HrxSnapRegs[HRX_SNAP_SYS_GRF_384].Offset, Out)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "ddc: sys_grf window",
                         "ddc: sys_grf window not mapped, SRAM status not read -> STATUS_DEVICE_NOT_READY");
        return STATUS_DEVICE_NOT_READY;
    }
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// 信号状态机的硬件访问（HRX-CAP-CTRL-SIG）：原始读数、信号变化的状态位、AVI 信息帧的状态位、
// 数据通路的复位、POWERPROVIDED、TMDS 时钟比、拔出处理、同步极性的翻转与 axi 的复位。
// 守卫与 EDID、HPD 的相同：接收控制器窗口已映射、"能否访问"按调用方刚读出的快照判定通过；
// 写之前先把日志落盘。只读的入口不落盘——信号线程每 10 ms 读一次，线程的第一次读之前与
// 每次写之前各落盘一次（hrx_log.c 的 HrxLogPersist）。
// =====================================================================================================================

// 信号线程的守卫：窗口已映射加"能否访问"通过。Persist 为 1 时在通过后落盘（写之前）。
static NTSTATUS HrxHwSignalGuard(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, PCSTR What,
                                  int Persist)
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
                             "%s: access check failed, item %u -> STATUS_DEVICE_NOT_READY", What, acc.Item);
        } else if (acc.Bit == HRX_SNAP_BIT_NONE) {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u (%s unread) -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item, HrxSnapRegs[acc.Reg].Name);
        } else {
            HrxLogRejectOnce(HRX_LOG_WARNING, What,
                             "%s: access check failed, item %u (%s bit %u reads 0x%08X) -> STATUS_DEVICE_NOT_READY",
                             What, acc.Item, HrxSnapRegs[acc.Reg].Name, acc.Bit, acc.Value);
        }
        return STATUS_DEVICE_NOT_READY;
    }
    if (Persist != 0) {
        HrxLogPersist();
    }
    return STATUS_SUCCESS;
}

// 一次原始读数（hrx_calc.h 的 HRX_SIGNAL_RAW）：三个锁定条件的寄存器、时序与色彩格式的
// 寄存器、AVI 信息帧的包寄存器、SCDC 的 1/40 时钟比，以及信号源属性的只读寄存器（Audio 与 DRM
// 信息帧、HDCP、字符误码计数与解扰状态）。只读，不写接收控制器的任何寄存器。
// 每种信息帧先读 PH2_1 再按偏移递增读包体：先读 PH2_1，包体的内容才更新
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:848-854]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1066-1083]。
NTSTATUS HrxHwSignalRawRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, HRX_SIGNAL_RAW *Out)
{
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "signal raw read", 0);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    Out->MainUnitStatus = HrxHwCtrlRead(Ctx, HRX_CTRL_MAINUNIT_STATUS);
    Out->DmaStatus10 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS10);
    Out->CmuStatus = HrxHwCtrlRead(Ctx, HRX_CTRL_CMU_STATUS);
    Out->CmuTmdsQpClkFreq = HrxHwCtrlRead(Ctx, HRX_CTRL_CMU_TMDSQPCLK_FREQ);
    Out->DmaStatus2 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS2);
    Out->DmaStatus3 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS3);
    Out->DmaStatus4 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS4);
    Out->DmaStatus5 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS5);
    Out->DmaStatus11 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_STATUS11);
    Out->DeframerStatus = HrxHwCtrlRead(Ctx, HRX_CTRL_DEFRAMER_STATUS);
    Out->AviPh2_1 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PH2_1);
    Out->AviPb3_0 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB3_0);
    Out->AviPb7_4 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB7_4);
    Out->AviPb11_8 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB11_8);
    Out->AviPb15_12 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB15_12);
    Out->AviPb19_16 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB19_16);
    Out->AviPb23_20 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB23_20);
    Out->AviPb27_24 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVIIF_PB27_24);
    Out->ScdcRegbankStatus1 = HrxHwCtrlRead(Ctx, HRX_CTRL_SCDC_REGBANK_STATUS1);
    Out->AudPh2_1 = HrxHwCtrlRead(Ctx, HRX_CTRL_AUDIF_PH2_1);
    Out->AudPb3_0 = HrxHwCtrlRead(Ctx, HRX_CTRL_AUDIF_PB3_0);
    Out->AudPb7_4 = HrxHwCtrlRead(Ctx, HRX_CTRL_AUDIF_PB7_4);
    Out->DrmPh2_1 = HrxHwCtrlRead(Ctx, HRX_CTRL_DRMIF_PH2_1);
    Out->DrmPb3_0 = HrxHwCtrlRead(Ctx, HRX_CTRL_DRMIF_PB3_0);
    Out->Hdcp14Status = HrxHwCtrlRead(Ctx, HRX_CTRL_HDCP14_STATUS);
    Out->Hdcp2Status = HrxHwCtrlRead(Ctx, HRX_CTRL_HDCP2_STATUS);
    Out->HdcpIntStatus = HrxHwCtrlRead(Ctx, HRX_CTRL_HDCP_INT_STATUS);
    Out->CedDynStatus1 = HrxHwCtrlRead(Ctx, HRX_CTRL_CED_DYN_STATUS1);
    Out->CedDynStatus2 = HrxHwCtrlRead(Ctx, HRX_CTRL_CED_DYN_STATUS2);
    Out->DescrandStatus = HrxHwCtrlRead(Ctx, HRX_CTRL_DESCRAND_STATUS);
    return STATUS_SUCCESS;
}

// 信号变化的状态位（hrx_regs.h 的 HRX_SIG_CHG_*）与 SCDC 的时钟比变化：读四个状态寄存器，
// 读后写对应的清除寄存器（只清读到的那些位）。Changed 是六个状态位的合并掩码，
// ScdcChanged 是 SCDC_INT_STATUS 的 bit2（TMDS 配置变化）。
// 这些状态位在屏蔽时是否仍然记录事件未验证，因此线程每 20 ms 另比较一次锁定时的读数。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:337,350,359,361,367,369,397,399]
NTSTATUS HrxHwSignalStatusRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap,
                                uint32_t *Changed, uint32_t *ScdcChanged)
{
    uint32_t mu0, mu2, avp0, scdc;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "signal status read", 0);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    mu0 = HrxHwCtrlRead(Ctx, HRX_CTRL_MAINUNIT_0_INT_STATUS);
    mu2 = HrxHwCtrlRead(Ctx, HRX_CTRL_MAINUNIT_2_INT_STATUS);
    avp0 = HrxHwCtrlRead(Ctx, HRX_CTRL_AVPUNIT_0_INT_STATUS);
    scdc = HrxHwCtrlRead(Ctx, HRX_CTRL_SCDC_INT_STATUS);

    *Changed = 0u;
    if (mu0 & HRX_CTRL_MU0_TMDSCLK_LOCKED_CHG) {
        *Changed |= HRX_SIG_CHG_TMDSCLK_LOCKED;
    }
    if (mu0 & HRX_CTRL_MU0_TMDSCLK_OFF_CHG) {
        *Changed |= HRX_SIG_CHG_TMDSCLK_OFF;
    }
    if (mu2 & HRX_CTRL_MU2_TMDSVALID_CHG) {
        *Changed |= HRX_SIG_CHG_TMDSVALID;
    }
    if (avp0 & HRX_CTRL_AVP0_CED_CNT0) {
        *Changed |= HRX_SIG_CHG_CED_CNT0;
    }
    if (avp0 & HRX_CTRL_AVP0_CED_CNT1) {
        *Changed |= HRX_SIG_CHG_CED_CNT1;
    }
    if (avp0 & HRX_CTRL_AVP0_CED_CNT2) {
        *Changed |= HRX_SIG_CHG_CED_CNT2;
    }
    *ScdcChanged = (scdc & HRX_CTRL_SCDC_TMDS_CONFIG_CHG) ? 1u : 0u;

    // 读后写清除寄存器：只写读到的那些位，写之前落盘。
    if (mu0 != 0u) {
        HrxLogPersist();
        HrxHwCtrlWrite(Ctx, HRX_CTRL_MAINUNIT_0_INT_CLEAR, mu0);
    }
    if (mu2 != 0u) {
        HrxLogPersist();
        HrxHwCtrlWrite(Ctx, HRX_CTRL_MAINUNIT_2_INT_CLEAR, mu2);
    }
    if (avp0 != 0u) {
        HrxLogPersist();
        HrxHwCtrlWrite(Ctx, HRX_CTRL_AVPUNIT_0_INT_CLEAR, avp0);
    }
    if (scdc != 0u) {
        HrxLogPersist();
        HrxHwCtrlWrite(Ctx, HRX_CTRL_SCDC_INT_CLEAR, scdc);
    }
    return STATUS_SUCCESS;
}

// AVI 信息帧：读 PKT_2 的状态寄存器的 bit11（收到 AVI 信息帧），读到后写清除寄存器。
// 固件收不到接收控制器的 hdmi 中断（[HRX-CAP-CTRL] 的"设计选择"），这里查状态位；
// 上限 300 ms 由调用方掌握（registers.md"等待锁定与时序识别"）。
NTSTATUS HrxHwAviInfoFrameStatus(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t *Received)
{
    uint32_t statusReg;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "avi info frame read", 0);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    statusReg = HrxHwCtrlRead(Ctx, HRX_CTRL_PKT_2_INT_STATUS);
    *Received = (statusReg & HRX_CTRL_PKT2_AVIIF) ? 1u : 0u;
    if (*Received != 0u) {
        HrxLogPersist();
        HrxHwCtrlWrite(Ctx, HRX_CTRL_PKT_2_INT_CLEAR, HRX_CTRL_PKT2_AVIIF);
    }
    return STATUS_SUCCESS;
}

// 写 DATAPATH_SWRESETREQ：锁定后复位数据通路（GLOBAL_SWRESET_REQUEST 的 bit12）。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:75-76]
NTSTATUS HrxHwDatapathReset(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap)
{
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "datapath reset", 1);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    HrxHwCtrlWrite(Ctx, HRX_CTRL_GLOBAL_SWRESET_REQUEST, HRX_CTRL_DATAPATH_SWRESETREQ);
    return STATUS_SUCCESS;
}

// 置或清 POWERPROVIDED（SCDC_CONFIG 的 bit0）：读改写，不动 HPDLOW。
// 置 1 是两份驱动在接上处理里做的事，清 0 是拔出时做的事。
NTSTATUS HrxHwPowerProvidedSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Value)
{
    uint32_t bit;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "power provided", 1);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    bit = (Value != 0u) ? HRX_CTRL_POWERPROVIDED_MASK : 0u;
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_SCDC_CONFIG, HRX_CTRL_POWERPROVIDED_MASK, bit);
    return STATUS_SUCCESS;
}

// 按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO：读该寄存器的 bit1，写进 PHY_CONFIG 的
// bit16。与 PHY 步骤表第 41 步同一处写法（[HRX-CAP-CTRL] 的"PHY 与子模块"）。
NTSTATUS HrxHwTmdsRatioSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap)
{
    uint32_t scdc;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "tmds clock ratio", 1);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    scdc = HrxHwCtrlRead(Ctx, HRX_CTRL_SCDC_REGBANK_STATUS1);
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_PHY_CONFIG, HRX_CTRL_PHY_TMDS_CLOCK_RATIO,
                         (scdc & HRX_CTRL_SCDC_TMDS_RATIO) ? HRX_CTRL_PHY_TMDS_CLOCK_RATIO : 0u);
    return STATUS_SUCCESS;
}

// 拔出处理：POWERPROVIDED 清 0，PHY 进入关闭（PHY_CONFIG 置 HDMI_DISABLE、清 PHY_RESET 与
// PHY_PDDQ，PHYCREG_CONFIG0 写 0）。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:659-690]
// 主线驱动在同一处还清帧 DMA 的使能与两组中断掩码；本模块不开帧 DMA（归帧写入与缓冲），
// 那两项不做。
NTSTATUS HrxHwUnplugHandle(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap)
{
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "unplug", 1);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_SCDC_CONFIG, HRX_CTRL_POWERPROVIDED_MASK, 0u);
    HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_PHY_CONFIG,
                         HRX_CTRL_PHY_HDMI_DISABLE | HRX_CTRL_PHY_RESET | HRX_CTRL_PHY_PDDQ,
                         HRX_CTRL_PHY_HDMI_DISABLE);
    HrxHwCtrlWrite(Ctx, HRX_CTRL_PHYCREG_CONFIG0, 0u);
    return STATUS_SUCCESS;
}

// 翻转同步极性的覆盖：DMA_CONFIG6 的行同步与场同步翻转使能、VIDEO_CONFIG2 的行同步与场同步
// 极性覆盖的使能，两处一起置或一起清；覆盖值两位不动。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:363-389]
NTSTATUS HrxHwSyncPolarityToggle(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap)
{
    uint32_t dma6;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxHwSignalGuard(Ctx, AccessSnap, "sync polarity", 1);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    dma6 = HrxHwCtrlRead(Ctx, HRX_CTRL_DMA_CONFIG6);
    if ((dma6 & HRX_CTRL_SYNC_TOGGLE_MASK) == 0u) {
        HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_DMA_CONFIG6, HRX_CTRL_SYNC_TOGGLE_MASK,
                             HRX_CTRL_SYNC_TOGGLE_MASK);
        HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_VIDEO_CONFIG2, HRX_CTRL_VPROC_POL_OVR_EN_MASK,
                             HRX_CTRL_VPROC_POL_OVR_EN_MASK);
    } else {
        HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_DMA_CONFIG6, HRX_CTRL_SYNC_TOGGLE_MASK, 0u);
        HrxHwCtrlUpdateBits(Ctx, HRX_CTRL_VIDEO_CONFIG2, HRX_CTRL_VPROC_POL_OVR_EN_MASK, 0u);
    }
    return STATUS_SUCCESS;
}

// 复位 axi：脉冲 CRU 的 SOFTRST_CON(61) 的 bit9，150 µs 后撤销。主线驱动的
// reset_control_reset(resets[0]) 是同一根复位线。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:201-206]
// CRU 的写是高 16 位为写使能、低 16 位为写入值（[HRX-CAP-CTRL] 的"写使能"），
// 因此置位写 0x02000200、撤销写 0x02000000。CRU 在常开的域里，不经"能否访问"的判定；
// 写之前落盘。
VOID HrxHwAxiReset(PHRX_DEVICE Ctx)
{
    volatile uint32_t *reg;

    PAGED_CODE();
    if (Ctx->Blocks[HRX_BLOCK_CRU].Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "axi reset: cru window",
                         "axi reset: cru window not mapped, axi not reset");
        return;
    }
    HrxLogPersist();
    reg = (volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CRU].Virtual + HRX_CRU_SOFTRST_61);
    *reg = (HRX_CRU_RST_AXI_MASK << 16) | HRX_CRU_RST_AXI_MASK;
    KeStallExecutionProcessor(150);
    *reg = (HRX_CRU_RST_AXI_MASK << 16);
}
