// ddi_tdr.c：超时检测与恢复的两个 DDI（原 ddi.c 第 6 节）与第 7 节的前段：调试信息、引擎状态查询、单引擎复位的入口与
//   视频节点分派。显示一段是 dispout_core.c 的 RkgDispTdrReset / RkgDispTdrRestart，节点 0 的复位体在 engreset.c。
//   挂表与 RkgLog* 包装在 ddi.c。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-RCV-TDR、KMD-RCV-ENG、KMD-RCV-DIAG
//
// 主要函数：
//   RkgDxgkResetFromTimeout/RestartFromTimeout  Reset 在本 DDI 内持 HwGate 独占做完 ①～⑦（reset.c 的 RkgResetSteps），
//                                    Restart 只做 ⑧（屏蔽恢复、READY、看门狗）与补报；失败只置 Tdr.Failed 走 LOST，
//                                    仍返回 SUCCESS（返回失败 = 蓝屏）；显示一段是 RkgDispTdrReset / RkgDispTdrRestart
//   RkgTdrAbandon                   TDR 未 Restart 就 Stop/Remove 时把 RESETTING 收回成 LOST、清 Tdr.Active
//   RkgDxgkResetEngine              按节点分派：视频节点 RkgErResetVideoNode（vid_reset.c 的 RkgVidRecoverEngine），其余交
//                                    engreset.c 的 RkgEngineResetRun（开关关时返回失败并记日志）
//   RkgDxgkCollectDbgInfo           环形日志尾 + BucketingKey
//   RkgDxgkQueryDependentEngineGroup / QueryEngineStatus  节点元数据按 HwSch 的判定报调度属性（GetNodeMetadata 在 ddi_misc.c）
#include "ddi_priv.h"         // 本组几份共用的内部声明（句柄 → 上下文、观察日志限频、互调的原型）
#include "video.h"            // GPU_VIDEO 的定义与视频域入口（RkgVidEncResDetach 等提交、复位、上下文的视频一半；
                              //   DestroyProcess 清视频作业的 RkgVidJobPurge）
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "etw.h"              // 自己的 ETW provider（注册注销、复位与 MMU 故障事件）
#include "hwq.h"              // 硬件调度开关 HwSch 的取值归一、特性握手判定与节点元数据的三个位
#include "hwq_calc.h"         // RkgHwqWinAbandonAll / RkgHwqTdrRoundSummary：TDR 与启停时收回复位窗口、写本轮汇总（实体在 hwq.c）

// =====================================================================================================================
// 6. TDR：两个 DDI 按 WDK 的分工 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38]
//    ResetFromTimeout 复位 GPU，返回之后驱动的大部分函数可以再被调用、系统开始清理（驱动在清理期间尽量不访问 GPU）；
//    清理结束之后系统才调 RestartFromTimeout，通知驱动恢复渲染。硬件步骤照 panthor 在一个工作项里做完复位前、固件
//    复位与复位后三步 [参考: ref/linux/panthor/panthor_device.c:125-147]，步骤本身在 reset.c 的 RkgResetSteps。
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_RESETFROMTIMEOUT（APIENTRY CALLBACK；PASSIVE，与其它 DDI 互斥）。做完全部硬件工作：
   ① 落盘、停看门狗、HwGate 独占（只在本 DDI 内持有，返回前放）、RESETTING、JOB/MMU 屏蔽 0；
   ②～⑦ RkgResetSteps：组尽力 TERMINATE 并带错完成作业、MCU 停 + 软复位（失败补一次 CRU 硬复位）、用户 AS 收回、
   固件重载与接口重映射、槽最后处理清空。返回时引擎已复位、State 仍是 RESETTING：调度线程不调度 GPU 作业，系统清理期
   送来的分页记录仍然在 CPU 上执行。中断屏蔽、READY 与看门狗留给 RestartFromTimeout。
   SavedState ≠ READY（引擎已 OFF/LOST）时 ②～⑦ 整段跳过，Restart/Abandon 看 SavedState 也不做 ⑧。
   一律返回 STATUS_SUCCESS（返回失败 = 蓝屏）；硬件步骤失败只记 Tdr.Failed，Restart 走 LOST。
   耗时：TERMINATE 一批 ack 上限 100 ms + 软复位约 400 ms + MCU 启动上限 1 s，在 TdrDdiDelay 5 s 之内。 */
NTSTATUS APIENTRY CALLBACK RkgDxgkResetFromTimeout(IN_CONST_HANDLE hAdapter)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE Eng;
    BOOLEAN     Failed = FALSE;

    if (Dev == NULL) {
        return STATUS_SUCCESS;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_RESETFROMTIMEOUT);
    if (Dev->Eng == NULL) {
        return STATUS_SUCCESS;                       /* 返回失败 = 蓝屏 */
    }
    Eng = RkgEng(Dev);
    GpuLog('E', "tdr: ResetFromTimeout: engine %ld, HwState %s, fence submitted %ld completed %ld", Eng->State,
           GpuStateName(Dev->HwState), Dev->LastSubmittedFenceId, Dev->LastCompletedFenceId);
    GpuLogPersist();                                 /* ① 现场先落盘 */
    if (InterlockedCompareExchange(&Eng->Tdr.Active, 1, 0) != 0) {
        GpuLog('W', "tdr: ResetFromTimeout while a TDR is already active (stage %u): nothing more done", Eng->Tdr.Stage);
        return STATUS_SUCCESS;
    }
    /* 显示一段：次序与持锁见 dispout_core.c 的 RkgDispTdrReset */
    RkgDispTdrReset(Dev);
    Eng->Tdr.Stage = 0;
    Eng->Tdr.Failed = FALSE;
    Eng->Tdr.HardReset = 0;
    RtlZeroMemory(&Eng->Tdr.Vm, sizeof(Eng->Tdr.Vm));   /* 上一轮（或内部复位）抓的肇事归属不带进这一轮 */
    /* 引擎 Faulted 时 ②③ 用 FaultReason 当原因——group.c RkgSchedPreReset 据此对 PING 超时与 MCU 页错误把全部槽跳过
       TERMINATE（固件无响应，发了也白等 100 ms），对 CSG ack 超时只跳过记了账的那几个槽；没有判死过的 TDR（纯 VidSch
       超时）用 RKGPU_RESET_TDR（尽力 TERMINATE） */
    Eng->Tdr.Reason = (Eng->Faulted != 0) ? Eng->FaultReason : RKGPU_RESET_TDR;
    Eng->Tdr.T0 = GpuNowUs();
    /* 从这里起算的事件（Begin = 1，Stage 0、耗时 0）。重复进入（上面已有 TDR 在跑）不打事件。 */
    RkgEtwResetFromTimeout(0, TRUE, STATUS_SUCCESS, 0);
    /* 运行时电源的切换（rtpm_hub.c 的 RkgRtpmHubTdrQuiesce）：上面已以互锁操作置 Tdr.Active，这里在取 HwGate 独占之前
       一处等两段——组件 0 与视频节点正在进行的切换做完，两段按本次整卡复位从 Tdr.T0 起算的同一个截止时刻
       （RKG_TDR_RTPM_QUIESCE_MS，取 TdrDdiDelay 减去复位自身步骤的余量，gpu_rtpm_calc.h），各按本域的静默事件醒。切换
       一侧先写"切换中"、后读 Tdr.Active，因此此后开始的切换都会被拒掉，这里只等已经开始的那一次。组件 0 的温断电第
       2～4 步与温重启不持 HwGate、视频的切换链不取 HwGate，不等的话复位会与它们同时访问硬件。等满写 'E' 并继续：
       下面取 HwGate 独占时与切换中持 HwGate 独占的步骤串行，引擎不是 READY 时不访问硬件 */
    RkgRtpmHubTdrQuiesce(Dev, Eng->Tdr.T0 + (ULONG64)RKG_TDR_RTPM_QUIESCE_MS * 1000u);
    if (Eng->State != RKGPU_ENGINE_OFF) {
        RkgWatchdogStop(Eng);                        /* ① 停看门狗 */
    }
    /* ① HwGate 独占：调度线程的内部复位、看门狗、页错误与提交路径的共享获取都在这里排队，本 DDI 返回前放 */
    RkgHwGateExclusive(Eng);
    Eng->Tdr.Stage = 1;
    /* ①' 独占到手时调度线程的内部复位（RkgResetRun）若在途，必然已走完 ⑧：State 是它的终态 */
    Eng->Tdr.SavedState = InterlockedCompareExchange(&Eng->State, RKGPU_ENGINE_RESETTING, RKGPU_ENGINE_READY);
    if (Eng->Tdr.SavedState == RKGPU_ENGINE_READY) {
        if (Dev->HwOn && Dev->HwState == RK3588GPU_HW_FW_RUNNING) {
            GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
            GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
        } else {
            Failed = TRUE;                           /* 不该发生：不访问硬件，只做簿记步骤，Restart ⑧ 走 LOST */
            GpuLog('W', "tdr: engine READY but HwState %s: interrupt masks left alone, reset will take the LOST path",
                   GpuStateName(Dev->HwState));
        }
        Eng->Tdr.Stage = 2;
        /* ②～⑦：硬件步骤一次做完（reset.c，与内部慢复位同一份）；软复位失败补一次 CRU 硬复位再重试 */
        Failed = RkgResetSteps(Eng, Eng->Tdr.Reason, Failed, TRUE, &Eng->Tdr.Stage, &Eng->Tdr.HardReset, &Eng->Tdr.Failed);
        /* 肇事进程是虚拟机进程时，本行加所属虚拟机的 GUID 与来宾进程名（PreReset 抓的第一个肇事组；判不出写
           vm unknown）。宿主进程的行不带后缀。 */
        {
            CHAR VmText[RKG_PV_ATTR_TEXT_MAX];

            GpuLog('W', "tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight "
                   "work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout%s",
                   GpuNowUs() - Eng->Tdr.T0, Eng->Tdr.Stage, Eng->Tdr.Failed, Eng->Tdr.HardReset,
                   RkgProcessVmAttrFormat(&Eng->Tdr.Vm, NULL, VmText, sizeof(VmText)));
        }
    } else if (Eng->Tdr.SavedState == RKGPU_ENGINE_SUSPENDED && InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
        /* 落在运行时电源 F1 期间（GPU 已断电、HwOn 为 0）：同样不访问硬件；挂起保留的组不终止，F1 期间到达的作业（组的
           待发链与硬件队列的待发表）带错退役（F0 之后不得再执行）。组件仍在 F1，下一次需要硬件时仍然温重启 */
        RkgGpuRtpmTdrInF1(Dev);
    } else {
        GpuLog('W', "tdr: ResetFromTimeout: engine %ld (not READY): nothing to reset, hardware steps skipped", Eng->Tdr.SavedState);
    }
    /* VID-ENG-RST：整卡复位的第一条入口（按引擎复位；视频节点的运行时电源切换已在上面取 HwGate 独占之前等过）。放在
       硬件步骤之外：引擎停在 OFF/LOST 时上面整段都不做，但视频队列里的作业已经没有可能完成，计时器也必须停——否则
       RestartFromTimeout 推队列时节点 1 永久卡住。函数自己判"视频是否在运行"。不取 CtlLock：HwGate 独占在本函数手里，
       取 CtlLock 会与慢复位的次序反序。 */
    RkgVidTdrReset(Dev);
    RkgHwGateRelease(Eng);
    /* 硬件调度：ResetHwEngine 成功返回之后系统若不调 ResumeHwEngine、改走整卡复位，节点的复位窗口还开着，完成类上报会
       一直被压住，清理期的分页栅栏中断送不出去，系统等不到它就不调 RestartFromTimeout。返回之前关掉全部窗口，压住的
       上报丢弃（RestartFromTimeout 补报各节点的最后提交值；栅栏的内存值已写），每个开着的窗口写一行（hwq.c 的
       RkgHwqWinAbandonAll）。放在返回之前而不在入口：本 DDI 执行期间系统对节点复位状态的处理没有文档，窗口照旧压住。
       硬件调度关时不会开窗口，不调。 */
    if (Eng->HwSchActive != 0) {
        RkgHwqWinAbandonAll(Dev, "ResetFromTimeout");
        /* 等作废结果的暂扣进度栅栏（hwq.c）全表丢弃：系统调本 DDI 之前已了结全部硬件上下文、替已交出的包写了进度栅栏
           （docs/external/dxgkrnl/tdr.md 的"升级前系统了结在途工作"），之后再补写只会多报一次完成。放掉 HwGate 之后取
           SchedLock。 */
        RkgHwqHoldAbandonAll(Eng, "ResetFromTimeout");
    }
    /* 叫醒调度线程：引擎判死期间它不执行无组队列（系统 / GDI 上下文）上暂存的提交，每轮按 RKG_SCHED_IDLE_WAKE_MS 睡；
       判死期间到达的提交留在待发表上，它们各自的唤醒已经用掉。清理期（Tdr.Active 为 1）这些提交仍然执行或按
       RkgHwqSysStalePlan 丢弃，系统在清理期等它们的进度栅栏。不叫醒时要等到下一笔提交到达或睡满才处理。
       放在窗口关掉之后：这些提交执行完的栅栏上报不被已作废的窗口压住。 */
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
    GpuLogPersist();
    /* 出 DDI（Begin = 0）。Stage 是停在哪一步（2～7 是 ②～⑦，引擎不是 READY 时停在 1）；耗时从 Tdr.T0 算。 */
    RkgEtwResetFromTimeout(Eng->Tdr.Stage, FALSE, STATUS_SUCCESS, GpuNowUs() - Eng->Tdr.T0);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_RESTARTFROMTIMEOUT（APIENTRY CALLBACK）。系统清理结束、恢复使用适配器渲染时调。只恢复调度：
   ⑧ 成功 = 屏蔽恢复（GPU 0x20103、MMU 只开 AS0、JOB 全开）+ ResetCount++ + READY + 看门狗；失败 = JOB/MMU 屏蔽 0 + LOST。
   State 只从 RESETTING 换出（CAS）——清理期间被 gpudiag engine stop 置成 OFF 的保持 OFF。SavedState ≠ READY 时
   ResetFromTimeout 没访问硬件，这里不做 ⑧。末尾补报节点 0 的 last completed 到 last submitted、清退役表（RkgRetireTdrRestart），
   与硬件是否复位无关，无条件做。 */
NTSTATUS APIENTRY CALLBACK RkgDxgkRestartFromTimeout(IN_CONST_HANDLE hAdapter)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE Eng;
    LONG        Submitted;
    BOOLEAN     Failed;
    BOOLEAN     TdrActive;

    if (Dev == NULL) {
        return STATUS_SUCCESS;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_RESTARTFROMTIMEOUT);
    if (Dev->Eng == NULL) {
        return STATUS_SUCCESS;                       /* 返回失败 = 蓝屏 */
    }
    Eng = RkgEng(Dev);
    /* 整轮从 ResetFromTimeout 的 T0 起算；没有 TDR 在跑时 T0 是上一轮的，耗时按 0 报。 */
    RkgErNothingStreakReset();                       // 整卡复位完成、设备重新起来：连续计数不再沿用（规则见 engreset.h）
    TdrActive = (Eng->Tdr.Active != 0);
    RkgEtwRestartFromTimeout(Eng->Tdr.Stage, TRUE, Eng->Tdr.Failed, STATUS_SUCCESS, 0);
    if (!TdrActive) {
        GpuLog('W', "tdr: RestartFromTimeout without an active ResetFromTimeout");
    } else {
        Failed = Eng->Tdr.Failed;
        GpuLog('W', "tdr: RestartFromTimeout: stage %u, failed %u, hard reset %u, HwState %s", Eng->Tdr.Stage, Eng->Tdr.Failed,
               Eng->Tdr.HardReset, GpuStateName(Dev->HwState));
        /* 显示一段：次序与持锁见 dispout_core.c 的 RkgDispTdrRestart */
        RkgDispTdrRestart(Dev);
        if (Eng->Tdr.SavedState == RKGPU_ENGINE_READY) {
            if (!Failed) {
                GpuSetMasks(Dev, GPU_INTERRUPTS_MASK, 0x1u, JOB_INT_ALL);
                InterlockedIncrement64(&Eng->ResetCount);
            } else if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
                GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
                GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
            }
            /* 下一次 TDR 的分桶（CollectDbgInfo 的 BucketingKey）：判死引发的 TDR 用 FaultReason，否则 RKGPU_RESET_TDR */
            Eng->LastResetReason = Eng->Tdr.Reason;
            if (InterlockedCompareExchange(&Eng->State, Failed ? RKGPU_ENGINE_LOST : RKGPU_ENGINE_READY,
                                           RKGPU_ENGINE_RESETTING) == RKGPU_ENGINE_RESETTING) {
                if (!Failed) {
                    RkgWatchdogStart(Eng);           /* ⑧ */
                }
            } else {
                GpuLog('W', "tdr: engine state became %ld during the TDR cleanup: left as-is (no watchdog restart)", Eng->State);
            }
        } else {
            GpuLog('W', "tdr: RestartFromTimeout: ResetFromTimeout skipped the hardware steps (entry state %ld): nothing to "
                   "restart", Eng->Tdr.SavedState);
        }
        Eng->Tdr.Stage = 8;
        /* TDR 已消费掉判死状态（成功 = 引擎全新；失败 = LOST，调度线程按 State 跳过加锁段）——两条分支都在这里清 */
        if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
            GpuLog('I', "tdr: engine fault flag cleared by RestartFromTimeout");
        }
        /* 清理期（本 DDI 之前那一段 Tdr.Active 为 1）的系统上下文提交与上报的合计：一行是判据 A（本轮一笔都没交到驱动
           → 系统那条清段命令根本没来），有提交而没送出去那一档是判据 B（原因在上面每笔的行里）。放在清 Tdr.Active 之前：
           合计按 Tdr.T0 认轮次。 */
        RkgHwqTdrRoundSummary(Dev, "RestartFromTimeout");
        InterlockedExchange(&Eng->Tdr.Active, 0);
    }
    /* 补报：节点 0 的 last completed 推进到 last submitted（各节点补报 DMA_COMPLETED）。在 RetireLock 下补报并清空
       退役表、撤掉等待中的抢占（submit.c RkgRetireTdrRestart）；没完成的作业之后再完成也不会再报 */
    Submitted = Dev->LastSubmittedFenceId;
    RkgRetireTdrRestart(Dev);
    /* VID-ENG-RST：整卡复位的第二条入口。窗口期间登记的延迟完成按序报掉并推队列；不再复位一次（ResetFromTimeout
       已经复位过视频单元），也不重新上电。整卡复位失败（引擎 LOST）时把视频标为失效。不取 CtlLock。 */
    RkgVidTdrRestart(Dev, (BOOLEAN)(Eng->Tdr.Failed));
    /* 整个 GPU 的运行时电源：复位做完，清"等系统复位"（GPU_ENGINE_TIMEOUT 之后单引擎复位失败、改走整卡复位的情形）；
       复位期间推迟的 F0（系统请求或"要打开"）在 Tdr.Active 清掉之后再排一次工作项 */
    RkgGpuRtpmHwResetDone(Dev);
    RkgGpuRtpmKick(Dev);
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);             /* 调度线程回到常态：绑槽、推入 */
    GpuLog('W', "tdr: RestartFromTimeout done (%llu us since reset): fence submitted %ld completed %ld", GpuNowUs() - Eng->Tdr.T0,
           Submitted, Dev->LastCompletedFenceId);
    GpuLogPersist();
    /* 出 DDI（Begin = 0）。Failed = 1 表示引擎已走 LOST 分支。 */
    RkgEtwRestartFromTimeout(Eng->Tdr.Stage, FALSE, Eng->Tdr.Failed, STATUS_SUCCESS,
                             TdrActive ? (GpuNowUs() - Eng->Tdr.T0) : 0);
    return STATUS_SUCCESS;
}

// ResetFromTimeout 成功后 dxgkrnl 不调 RestartFromTimeout、直接停用适配器（StopDevice / RemoveDevice；关机 D3 共用
// StopDevice 的拆除入口）时，TDR 状态在这里收回：引擎还停在 RESETTING（中断屏蔽着、没有看门狗），换成 LOST，让随后的
// 拆除按 LOST 收；只从 RESETTING 换（清理期间被 gpudiag stop 置成 OFF 的保持 OFF）。Faulted 一并清，Active 清 0、记 'W'。
// Active 为 0 什么都不做（幂等，Stop 与 Remove 都调）。dxgkrnl 不与 TDR 两 DDI 并发调 Stop/Remove。HwGate 只在
// ResetFromTimeout 内持有，这里不访问它。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
VOID
RkgTdrAbandon (_In_ PGPU_DEVICE Dev, _In_ PCSTR Why)
{
    PRKG_ENGINE Eng;

    if (Dev == NULL || Dev->Eng == NULL) {
        return;
    }
    Eng = RkgEng(Dev);
    if (Eng->Tdr.Active == 0) {
        return;
    }
    if (Eng->Tdr.SavedState == RKGPU_ENGINE_READY) {
        if (InterlockedCompareExchange(&Eng->State, RKGPU_ENGINE_LOST, RKGPU_ENGINE_RESETTING) == RKGPU_ENGINE_RESETTING) {
            Eng->LastResetReason = Eng->Tdr.Reason;    /* 判死引发的 TDR 用 FaultReason，同 RestartFromTimeout ⑧ */
            GpuLog('W', "tdr: engine marked LOST (was reset by ResetFromTimeout, never restarted)");
        }
    }
    /* 与 RestartFromTimeout 同口径——TDR 状态收回时一并清判死（引擎已 LOST / 被 Stop 收走） */
    if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
        GpuLog('I', "tdr: engine fault flag cleared by RkgTdrAbandon (%s)", Why);
    }
    /* 清理期没有等到 RestartFromTimeout 也要把这一轮的系统上下文提交与上报收口：0 笔那一档说明系统那条命令没交到驱动，
       有提交而没送出去那一档说明完成被压住了。放清 Tdr.Active 之前（合计按 Tdr.T0 认轮次）。 */
    RkgHwqTdrRoundSummary(Dev, Why);
    InterlockedExchange(&Eng->Tdr.Active, 0);
    /* TDR 没有 RestartFromTimeout，退役表里的项（含 TDR 期间扣住的分页包）不会由 Restart 的 RkgRetireTdrRestart
       清掉；系统在停用/拆除时已把全部 fence 当成完成，这里不补报、只释放（submit.c RkgRetireTdrAbandon）。 */
    RkgRetireTdrAbandon(Dev);
    GpuLog('W', "tdr: %s while a TDR is still active (stage %u, %llu us since ResetFromTimeout, no RestartFromTimeout): "
           "engine %ld, TDR state cleared before teardown", Why, Eng->Tdr.Stage, GpuNowUs() - Eng->Tdr.T0, Eng->State);
    GpuLogPersistIfOpen();
}

// =====================================================================================================================
// 7. 其余 DDI 的前段：调试信息、引擎状态、单引擎复位（节点元数据、子设备查询、调频校准、历史缓冲、稳定电源状态、
//    虚拟机数据、QueryInterface、I2C 与取消命令在 ddi_misc.c）
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_COLLECTDBGINFO。环形日志尾 min(BufferSize, 16 KiB) + BucketingKey；不分配。
   本 DDI 可能在 DISPATCH 调用（一次蓝屏的现象如此判断，两次开发板实测都在 PASSIVE，未证实）。因此按最坏情况处理：
   pBuffer 是分页内存，日志环读要拿自旋锁（log.c mLock，IRQL 提到 DISPATCH），锁下写分页 pBuffer 就是 0xD1。
   只有 PASSIVE 才拷日志：锁下先拷进非分页暂存区 Dev->DbgInfoStage（16 KiB，device.c StartDevice 分配），
   放锁后 RtlCopyMemory 到 pBuffer；> PASSIVE 只填扩展、不访问 pBuffer，打一条 'I'。
   暂存区加忙标志（Eng->DbgInfoBusy）——零级 DDI 可并发进入，忙的那一次跳过拷贝。
   本体在 RkgCollectDbgInfoBody，两版入口（第一版与 3.2 的第二版）共用；第二版另读 TDR 载荷记日志。 */
static NTSTATUS
RkgCollectDbgInfoBody (PGPU_DEVICE Dev, DXGKARG_COLLECTDBGINFO_EXT *Ext, VOID *Buf, SIZE_T BufSize)
{
    ULONG64     Total;
    ULONG64     From;
    ULONG64     Dropped;
    ULONG       Want;
    ULONG       Copied = 0;
    KIRQL       Irql;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Ext != NULL) {
        Ext->BucketingKey = (Dev->Eng != NULL) ? RkgEng(Dev)->LastResetReason : 0;
        Ext->CurrentDmaBufferOffset = 0;              /* 无线性 DMA 缓冲执行概念 */
    }
    Irql = KeGetCurrentIrql();
    if (Irql > PASSIVE_LEVEL) {
        GpuLog('I', "ddi: CollectDbgInfo at irql %u: log not copied (paged pBuffer)", (ULONG)Irql);
        return STATUS_SUCCESS;
    }
    if (Buf == NULL || BufSize == 0 || Dev->DbgInfoStage == NULL) {
        return STATUS_SUCCESS;
    }
    /* 报了 SupportPerEngineTDR 就要支持零级同步，本 DDI 可与其他零级调用同时进入。暂存区只有一份，忙时不拷——
       两次拷贝交错会让系统拿到半新半旧的日志。忙标志用 Interlocked 维护：不拿锁、不分配、任意 IRQL 都安全。 */
    if (Dev->Eng != NULL && InterlockedCompareExchange(&Dev->Eng->DbgInfoBusy, 1, 0) != 0) {
        GpuLog('I', "ddi: CollectDbgInfo re-entered: staging buffer busy, log not copied");
        return STATUS_SUCCESS;
    }
    Want = (ULONG)min(BufSize, (SIZE_T)(16u * 1024));
    Total = GpuLogTotal();
    From = (Total > Want) ? Total - Want : 0;
    GpuLogRead(&From, Dev->DbgInfoStage, Want, &Copied, &Dropped);       /* 锁下只写非分页暂存区 */
    RtlCopyMemory(Buf, Dev->DbgInfoStage, Copied);                       /* 已回到 PASSIVE：写分页 pBuffer 合法 */
    if (Dev->Eng != NULL) {
        InterlockedExchange(&Dev->Eng->DbgInfoBusy, 0);
    }
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_COLLECTDBGINFO（PASSIVE）。第一版入口：计数后交给 RkgCollectDbgInfoBody。 */
NTSTATUS APIENTRY RkgDxgkCollectDbgInfo(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_COLLECTDBGINFO pCollectDbgInfo)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_COLLECTDBGINFO);                 /* 每个入口先计数 */
    if (pCollectDbgInfo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo->pExtension, pCollectDbgInfo->pBuffer, pCollectDbgInfo->BufferSize);
}

#if RKG_DDI_LEVEL >= 32
/* 3.2 的第二版入口 [SDK: shared/d3dkmddi.h 的 DXGKARG_COLLECTDBGINFO2 与 DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT；
   槽位见 km/dispmprt.h 的 DRIVER_INITIALIZATION_DATA]。载荷里的 NodeOrdinal、
   EngineOrdinal、两个 fence 与两个计数都是 [in]：系统填，驱动只读；只有 hContext 是 [out]。本入口按 TdrPayloadSize 校验后
   读出系统给的值记日志，不写这些 [in] 字段；hContext 置 NULL（硬件调度下由系统按进度栅栏判哪个上下文超时，驱动不能可靠判断）。
   2.9 与 3.0 级别没有这一版入口与载荷，也不会有这条日志。 */
NTSTATUS APIENTRY RkgDxgkCollectDbgInfo2(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_COLLECTDBGINFO2 pCollectDbgInfo2)
{
    PGPU_DEVICE                       Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE                       Eng;
    RKG_HWQ_TDR_PLAN                  Plan;
    DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT  *P;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_COLLECTDBGINFO);                 /* 与第一版同一个计数（同一族 DDI 的两版入口） */
    if (pCollectDbgInfo2 == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Eng = RkgEng(Dev);
    /* 只在引擎声明了硬件调度、TDR 类型是引擎超时、系统给了载荷时读；其余情形与第一版相同，不访问载荷。 */
    if (Eng == NULL || Eng->HwSchActive == 0 || pCollectDbgInfo2->TdrType != DXGK_TDR_TYPE_ENGINE_TIMEOUT ||
        pCollectDbgInfo2->TdrPayload == NULL) {
        return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo2->pExtension, pCollectDbgInfo2->pBuffer, pCollectDbgInfo2->BufferSize);
    }
    if (pCollectDbgInfo2->TdrPayloadSize < (UINT)sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT)) {
        GpuLog('W', "ddi: CollectDbgInfo2 TDR payload: size %u < %u, not read (TdrType %u)",
               pCollectDbgInfo2->TdrPayloadSize, (UINT)sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT),
               (UINT)pCollectDbgInfo2->TdrType);
        return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo2->pExtension, pCollectDbgInfo2->pBuffer, pCollectDbgInfo2->BufferSize);
    }
    P = (DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT *)pCollectDbgInfo2->TdrPayload;
    RtlZeroMemory(&Plan, sizeof(Plan));
    (VOID)RkgHwqTdrPlan(1u, (uint32_t)pCollectDbgInfo2->TdrType, pCollectDbgInfo2->TdrPayloadSize,
                        (uint32_t)sizeof(DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT), P->NumberOfPendingSuspendRequests,
                        P->NumberOfReadyInteractiveHwQueues, &Plan);
    if (Plan.Action == RKG_HWQ_TDR_FILL) {
        P->hContext = NULL;                            /* [out] 唯一由驱动写的字段：判不出是哪个上下文 */
        GpuLog('I', "ddi: CollectDbgInfo2 TDR payload: OS reported %u pending suspend request(s), %u ready interactive hw "
               "queue(s), node %u engine %u, completed fence %llu, submitted fence %llu; hContext left NULL (%s)",
               Plan.PendingSuspends, Plan.ReadyQueues, P->NodeOrdinal, P->EngineOrdinal,
               P->LastHwCompletedFenceId, P->LastHwSubmittedFenceId,
               (P->NodeOrdinal == 0u) ? "hardware scheduling"
                                      : "software-scheduled video node under mixed scheduling");
    }
    return RkgCollectDbgInfoBody(Dev, pCollectDbgInfo2->pExtension, pCollectDbgInfo2->pBuffer, pCollectDbgInfo2->BufferSize);
}
#endif

/* d3dkmddi.h 的 DXGKDDI_QUERYDEPENDENTENGINEGROUP。一行；单节点，复位节点 0 只影响自己。
   掩码按节点序回答——节点 0 为 0x1、节点 n 为 1 << n（video_calc.h 的 RkgVidDepGroupMask）。
   节点各成一组，一个视频节点的复位不牵动 3D 与别的视频节点，见 docs/video/engine/engine-reset/design.md */
NTSTATUS APIENTRY RkgDxgkQueryDependentEngineGroup(IN_CONST_HANDLE hAdapter, INOUT_DXGKARG_QUERYDEPENDENTENGINEGROUP pQueryDependentEngineGroup)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    ULONG       Nodes;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERYDEPENDENTENGINEGROUP);                 /* 每个入口先计数 */
    if (pQueryDependentEngineGroup == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Nodes = RkgVidNodes(Dev);
    if (RkgVidNodeExists(pQueryDependentEngineGroup->NodeOrdinal, Nodes) == 0u) {
        return RkgVidNodeRefuse(Dev, Nodes, pQueryDependentEngineGroup->NodeOrdinal, "QueryDependentEngineGroup");
    }
    pQueryDependentEngineGroup->DependentNodeOrdinalMask =
        RkgVidDepGroupMask(RkgVidNodeTableGet(Dev), pQueryDependentEngineGroup->NodeOrdinal);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_QUERYENGINESTATUS。引擎不在跑或没有未完成作业时恒返回 Responsive = 1；
   在槽队列有未完成作业、最老的进展距今超过 JobTimeoutMs 时返回 0（'W'），依据 RKG_QUEUE.LastProgress。
   引擎 Faulted（内部触发已判死）时恒返回 0——VidSch 拿到"无进展"才会把 TDR 走到底。
   视频节点（解码与编码）的回答见 RkgVidEngineStatus（不查 GPU 固件）。单元的"在运行"标志、引擎号与
   复位状态都按节点表取：节点序 2 可能是 AV1，也可能是编码核 */
NTSTATUS APIENTRY RkgDxgkQueryEngineStatus(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_QUERYENGINESTATUS pQueryEngineStatus)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    BOOLEAN     Responsive = TRUE;
    ULONG       StallMs = 0;
    ULONG       Nodes;
    RKG_VID_ENG Vid;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERYENGINESTATUS);                 /* 每个入口先计数 */
    if (pQueryEngineStatus == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Nodes = RkgVidNodes(Dev);
    if (RkgVidNodeExists(pQueryEngineStatus->NodeOrdinal, Nodes) == 0u) {
        return RkgVidNodeRefuse(Dev, Nodes, pQueryEngineStatus->NodeOrdinal, "QueryEngineStatus");
    }
    {
        const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
        UINT                      Unit = (UINT)RkgVidNodeUnit(T, pQueryEngineStatus->NodeOrdinal);
        UINT                      EngIx = (UINT)RkgVidJobEngineOfNode(T, pQueryEngineStatus->NodeOrdinal);
        const RKG_VID_ENG_SYS    *Sys = RkgVidEngSysOr(RkgVidEngSys((ULONG)EngIx));

        if (Unit != RKG_VID_NODE_UNIT_NONE) {
            /* 视频节点：视频单元没有运行固件，无法 ping，因此不按 ping 判，按两件事判（docs\video\engine\engine-reset\
               reference.md 第 3 节）：复位进行中报不响应（只在复位的这一小段时间里成立），其余时候报响应——长期报不响应
               会让系统做整卡恢复，而视频是可选功能。StallMs 只在"该引擎在运行且队首有作业在执行"时非 0，取那个作业
               已执行的毫秒数。编码节点取它的队首作业已执行的毫秒数。
               两引擎节点的回答按节点（系统只看节点的一个引擎序 0）：节点的任一引擎复位进行中时报不响应，StallMs 取
               两个引擎执行中作业的较大者；单引擎节点与起点同一取值（RkgVidMcNodeQuery，video_calc.h） */
            BOOLEAN  Running = FALSE;
            uint32_t Stall = 0u;
            uint32_t Active;
            uint32_t Eng[2];
            uint32_t EngN = 0u;
            uint32_t R[2] = { 0u, 0u };
            uint32_t S[2] = { 0u, 0u };
            uint32_t I;
            uint32_t Reset;

            if (EngIx < (UINT)RKG_VID_ENGINE_COUNT) {
                EngN = RkgVidMcNodeResetEngines(RkgVidNodeEngines(T, pQueryEngineStatus->NodeOrdinal),
                                                (uint32_t)EngIx, Eng);
                for (I = 0u; I < EngN; I++) {
                    if (Eng[I] < (uint32_t)RKG_VID_ENGINE_COUNT) {
                        S[I] = (uint32_t)RkgVidJobElapsedMsOf(Dev, (ULONG)Eng[I]);
                        R[I] = RkgVidResettingOf(Dev, (ULONG)Eng[I]) ? 1u : 0u;
                    }
                }
            }
            Reset = RkgVidMcNodeQuery(R, S, &Stall);
            Active = (Stall != 0u) ? 1u : 0u;
            /* "在运行"取本引擎单元的标志，行里的编解码字样与单元段取引擎描述（vdec.c），不按单元号分支。节点由运行时
               电源关着（RtpmOff）时节点仍受理提交、作业排队等 F0：状态按"在运行"回答，StallMs 不会非 0（作业没有启动） */
            Running = (RkgVidEngRunning(Dev, (ULONG)EngIx) != FALSE ||
                       (EngIx < (UINT)RKG_VID_ENGINE_COUNT &&
                        InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].RtpmOff, 0, 0) != 0)) ? TRUE : FALSE;
            (VOID)RkgVidEngineStatus((Running != FALSE) ? 1u : 0u, Active, Stall, Reset, &Vid);
            pQueryEngineStatus->EngineStatus.Value = 0;
            pQueryEngineStatus->EngineStatus.Responsive = (UINT)Vid.Responsive;
            GpuLog('I', "ddi: QueryEngineStatus node %u engine %u (video %s, node %u%s%s): responsive %u, stall %u ms; "
                   "the video unit runs no firmware (no ping), the job queue reports the running job",
                   pQueryEngineStatus->NodeOrdinal, pQueryEngineStatus->EngineOrdinal, Sys->Kind,
                   pQueryEngineStatus->NodeOrdinal, RkgVidEngStatusUnitSep(Sys), RkgVidEngStatusUnitText(Sys, Unit),
                   Vid.Responsive, Vid.StallMs);
            return STATUS_SUCCESS;
        }
    }
    if (Dev->Eng != NULL && Dev->Eng->State != RKGPU_ENGINE_OFF) {
        Responsive = RkgSchedEngineResponsive(Dev->Eng, &StallMs);
        if (Dev->Eng->Faulted != 0) {
            Responsive = FALSE;                       /* 判死的引擎不响应（StallMs 保持启发式的值，只进日志） */
        }
    }
    pQueryEngineStatus->EngineStatus.Value = 0;
    pQueryEngineStatus->EngineStatus.Responsive = Responsive ? 1 : 0;
    GpuLog(Responsive ? 'I' : 'W', "ddi: QueryEngineStatus node %u engine %u: responsive %u (oldest in-flight queue idle %lu ms, job "
           "timeout %u ms%s)", pQueryEngineStatus->NodeOrdinal, pQueryEngineStatus->EngineOrdinal, (ULONG)Responsive, StallMs,
           (Dev->Eng != NULL) ? Dev->Eng->JobTimeoutMs : 0,
           (Dev->Eng != NULL && Dev->Eng->Faulted != 0) ? ", engine faulted" : "");
    return STATUS_SUCCESS;
}

/* 视频节点（节点表里有单元的节点）的系统复位按节点表取主引擎，走 vid_reset.c 的
   RkgVidRecoverEngine——单引擎节点只清这个引擎的队列、复位这个单元；两引擎节点（vdec1 在运行）复位节点的全部
   引擎（引擎号小的先，不在运行的那个只清队列），3D 节点与别的视频节点的作业、组、状态与排队不受影响。
   恒返回 STATUS_SUCCESS（返回失败会让系统做整卡恢复），复位失败时它把那个单元标为失效。LastAbortedFenceId 取各引擎
   最后中止的栅栏号与节点最后上报完成值的最大（不小于最后完成值、不大于最后提交值，避免 0x119）。 */
static NTSTATUS
RkgErResetVideoNode (_In_ PGPU_DEVICE Dev, _In_ ULONG Node, _Out_opt_ PULONG LastAborted)
{
    const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
    ULONG    VidAborted = 0;
    uint32_t VidEng = RkgVidJobEngineOfNode(T, (uint32_t)Node);
    uint32_t VidUnit = RkgVidNodeUnit(T, (UINT32)Node);
    uint32_t Engs[2];
    uint32_t N;
    uint32_t I;
    LONG     JobsAborted = 0;
    LONG     Resets = 0;

    (VOID)RkgVidRecoverEngine(Dev, (ULONG)VidEng, RKG_VID_RST_WHY_SYSTEM, &VidAborted);
    if (LastAborted != NULL) {
        *LastAborted = VidAborted;
    }
    /* 两引擎节点的这两次复位对节点的每个引擎各做一次：计数按节点表里的引擎集合求和，与这次实际动的引擎一致
       （RkgVidMcNodeResetEngines 给出按引擎号排序的集合，单引擎节点只有主引擎） */
    N = RkgVidMcNodeResetEngines(RkgVidNodeEngines(T, (uint32_t)Node), VidEng, Engs);
    for (I = 0; I < N; I++) {
        if (Engs[I] < RKG_VID_ENGINE_COUNT) {
            JobsAborted += InterlockedCompareExchange(&Dev->Vid->Eng[Engs[I]].VidJobAborted, 0, 0);
            Resets += InterlockedCompareExchange(&Dev->Vid->Eng[Engs[I]].VidRecover, 0, 0);
        }
    }
    GpuLog('W', "tdr: ResetEngine node %u (video %s, %s): last aborted fence %u, %ld job(s) aborted so far, "
           "%ld video engine reset(s)", Node, RkgVidEngSysOr(RkgVidEngSys((ULONG)VidEng))->Kind,
           RkgVidJobUnitName(VidUnit), VidAborted, JobsAborted, Resets);
    RkgEtwResetEngine(Node, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_RESETENGINE（PASSIVE）。单引擎复位的 DDI 入口：计数后按节点分派——节点表里有单元的视频节点交
   RkgErResetVideoNode（vid_reset.c 的 RkgVidRecoverEngine），其余交 engreset.c 的 RkgEngineResetRun；硬件上下文与硬件队列
   在 HwSch = 1 时另由 hwq.c 的 ResetHwEngine 走 RkgEngineResetRun 同一段（恒为节点 0）。分派留在这里：视频节点要查
   qai.c 的节点表，L2 的 engreset.c 不调 L4 文件。 */
NTSTATUS APIENTRY RkgDxgkResetEngine(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESETENGINE pResetEngine)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    ULONG       LastAborted;
    ULONG       Node;
    ULONG       Engine;
    NTSTATUS    St;

    if (Dev == NULL) {
        return STATUS_UNSUCCESSFUL;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_RESETENGINE);
    LastAborted = (pResetEngine != NULL) ? (ULONG)pResetEngine->LastAbortedFenceId : 0u;
    Node = (pResetEngine != NULL) ? pResetEngine->NodeOrdinal : 0;
    Engine = (pResetEngine != NULL) ? pResetEngine->EngineOrdinal : 0;
    if (RkgVidNodeUnit(RkgVidNodeTableGet(Dev), (UINT32)Node) != RKG_VID_NODE_UNIT_NONE) {
        St = RkgErResetVideoNode(Dev, Node, &LastAborted);
    } else {
        St = RkgEngineResetRun(Dev, Node, Engine, &LastAborted, NULL, 0, NULL);
    }
    if (NT_SUCCESS(St) && pResetEngine != NULL) {
        pResetEngine->LastAbortedFenceId = (UINT)LastAborted;
    }
    return St;
}
