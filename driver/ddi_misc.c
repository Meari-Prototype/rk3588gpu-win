// ddi_misc.c：其余可选 DDI（原 ddi.c 第 7 节从节点元数据起的后段）：节点元数据、子设备查询、调频校准、历史缓冲、稳定电源
//   状态、虚拟机数据、QueryInterface、I2C、取消命令与 ACPI 事件；文件末尾是进程销毁的编排（RkgDxgkDestroyProcess，原在
//   ddi.c 第 8 节的 RkgLog* 包装之间，前半在 paging.c）。挂表与 RkgLog* 包装在 ddi.c。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-DIAG、VID-ENG-NODE、KMD-MEM-VM
//
// 主要函数：
//   RkgDxgkGetNodeMetadata          节点元数据按 HwSch 的判定报调度属性
//   RkgDxgkCalibrateGpuClock        GPU 时钟与 CPU 时钟的对照
//   RkgDxgkDestroyProcess           进程销毁的编排（paging.c 的前半、视频作业清队列、影子页表归还、vm.c 的 VM 释放）
#include "ddi_priv.h"         // 本组几份共用的内部声明（句柄 → 上下文、观察日志限频、互调的原型）
#include "video.h"            // GPU_VIDEO 的定义与视频域入口（RkgVidEncResDetach 等提交、复位、上下文的视频一半；
                              //   DestroyProcess 清视频作业的 RkgVidJobPurge）
#include "vmmu.h"             // RkgVidShadRelease：DestroyProcess 的编排里还影子页表（VID-MMU-SHAD，vmmu.c）
#include "pgproc.h"           // RkgPgDestroyBegin / RkgPgProcLiveRemove：DestroyProcess 在 paging.c 的前半与摘出活进程表
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "etw.h"              // 自己的 ETW provider（注册注销、复位与 MMU 故障事件）
#include "hwq.h"              // 硬件调度开关 HwSch 的取值归一、特性握手判定与节点元数据的三个位
#include "feature.h"          // 3.2 特性接口（读 FeatureProbe、回答 GUID_WDDM_INTERFACE_FEATURE，实体在 feature.c）
#include "histbuf.h"          // 历史缓冲头的镜像结构与格式化拷贝的纯函数（与主机单测同一份）
#include "dispout_ddcci.h"    // I2C 接口的两个 DDI 转到 DDC/CI 传输（实体在 dispout_ddcci.c）

// 虚拟机数据（vm-data）：SetVirtualMachineData 的拒绝分类（vmpolicy.h 的 RkgPvSvmdReject，1..4）各记第一次，
// 之后只计数。计数只进日志，不进 RKG_DIAG——0xE01 的布局与用户态共用，加字段要升 ABI。槽号 = 原因号（1..4），
// 位图与计数都用 RkgPvSeenBit / RkgPvFirstLog 的口径。
static volatile LONG RkgSvmdRejSeen;                   // 位 1..4：该原因已记过一行
static volatile LONG RkgSvmdRejCount[5];               // [1..4]：各原因的拒绝次数（含记过的那一次）
static volatile LONG RkgSvmdDiffTimes;                 // 已有记录的工作者进程再收到不同记录的次数（只写第一次）

/* 查询指定节点的引擎类型、显示名与调度属性（d3dkmddi.h 的 DXGKDDI_GETNODEMETADATA）；PASSIVE_LEVEL、无锁；
   成功返回 STATUS_SUCCESS，入参为空、物理适配器序非 0 或节点序不在已报告节点内时返回 STATUS_INVALID_PARAMETER。
   FriendlyName 对节点 0 与所有视频节点统一由 RkgVidNodeFriendlyNameWrite 按节点表填充，与启动日志共用同一份名字表；
   视频节点的三个调度标志位固定报告 0，避免系统为无硬件队列的视频节点创建硬件队列。 */
NTSTATUS APIENTRY RkgDxgkGetNodeMetadata(IN_CONST_HANDLE hAdapter, UINT NodeOrdinalAndAdapterIndex, OUT_PDXGKARG_GETNODEMETADATA pGetNodeMetadata)
{
    PGPU_DEVICE              Dev = (PGPU_DEVICE)hAdapter;
    const RKG_VID_NODE_TABLE *T;
    RKG_VID_NODE_META        M;
    ULONG                    NodeOrdinal;
    ULONG                    Nodes;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_GETNODEMETADATA);
    if (pGetNodeMetadata == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    NodeOrdinal = NodeOrdinalAndAdapterIndex & 0xFFFFu;
    if ((NodeOrdinalAndAdapterIndex >> 16) != 0) {
        return STATUS_INVALID_PARAMETER;
    }
    /* 节点序不在已报告的节点内时经同一处拒绝：首次出现写出对象、字段与取值，此后仅计数 */
    Nodes = RkgVidNodes(Dev);
    if (RkgVidNodeExists(NodeOrdinal, Nodes) == 0u) {
        return RkgVidNodeRefuse(Dev, Nodes, (UINT)NodeOrdinal, "GetNodeMetadata");
    }
    RtlZeroMemory(pGetNodeMetadata, sizeof(*pGetNodeMetadata));
    T = RkgVidNodeTableGet(Dev);
    (VOID)RkgVidNodeFriendlyNameWrite(T, (uint32_t)NodeOrdinal, pGetNodeMetadata->FriendlyName,
                                      (uint32_t)ARRAYSIZE(pGetNodeMetadata->FriendlyName));
    if (RkgVidNodeMetaVideo(T, (uint32_t)NodeOrdinal, &M) != 0u) {
        /* 引擎类型按节点表的三种类型常量映射（SDK 的 DXGK_ENGINE_TYPE 枚举（d3dkmdt.h：VIDEO_DECODE 2、
           VIDEO_ENCODE 3、VIDEO_PROCESSING 4）。PROC 是 RGA3 的视频处理节点，映射只在元数据这一处 */
        pGetNodeMetadata->EngineType = (M.Type == RKG_VID_NODE_TYPE_ENCODE) ? DXGK_ENGINE_TYPE_VIDEO_ENCODE
                                      : ((M.Type == RKG_VID_NODE_TYPE_PROC) ? DXGK_ENGINE_TYPE_VIDEO_PROCESSING
                                                                            : DXGK_ENGINE_TYPE_VIDEO_DECODE);
        /* GpuMmuSupported 报告 TRUE：视频单元访问本进程的 GPU 虚拟地址，由瑞芯微或 VSI IOMMU 按驱动维护的影子页表翻译。
           IoMmuSupported 报告 FALSE：不使用系统提供的 IOMMU 域，与节点 0 相同。 */
        pGetNodeMetadata->GpuMmuSupported = (M.GpuMmu != 0u) ? TRUE : FALSE;
        pGetNodeMetadata->IoMmuSupported = (M.IoMmu != 0u) ? TRUE : FALSE;
        pGetNodeMetadata->Flags.ContextSchedulingSupported =
            ((M.SchedFlags & RKG_VID_NODE_META_SCHED_CONTEXT) != 0u) ? 1 : 0;
        pGetNodeMetadata->Flags.RingBufferFenceRelease =
            ((M.SchedFlags & RKG_VID_NODE_META_SCHED_RING) != 0u) ? 1 : 0;
        pGetNodeMetadata->Flags.MaxInFlightHwQueueBuffers =
            ((M.SchedFlags & RKG_VID_NODE_META_SCHED_INFLIGHT) != 0u) ? 1 : 0;
        return STATUS_SUCCESS;
    }
#if defined(RKG_MCDM) && RKG_MCDM
    pGetNodeMetadata->EngineType = DXGK_ENGINE_TYPE_OTHER;
#else
    pGetNodeMetadata->EngineType = DXGK_ENGINE_TYPE_3D;
#endif
    pGetNodeMetadata->GpuMmuSupported = TRUE;
    pGetNodeMetadata->IoMmuSupported = FALSE;
    /* 当开关启用且系统允许时声明硬件调度；三个标志位由纯函数 RkgHwSchNodeFlags 给出，未启用时全为 0 */
    {
        RKG_HWSCH_NODE Node;
        PRKG_ENGINE    Eng = RkgEng(Dev);

        RkgHwSchNodeFlags((Eng != NULL && Eng->HwSchActive != 0) ? 1u : 0u, &Node);
        pGetNodeMetadata->Flags.ContextSchedulingSupported = Node.ContextSchedulingSupported;
        pGetNodeMetadata->Flags.RingBufferFenceRelease     = Node.RingBufferFenceRelease;
        pGetNodeMetadata->Flags.MaxInFlightHwQueueBuffers  = Node.MaxInFlightHwQueueBuffers;
    }
    return STATUS_SUCCESS;
}

/* ---- 子设备查询、调频校准、历史缓冲、稳定电源状态、虚拟机数据、QueryInterface、I2C 与取消命令 ---- */

/* dispmprt.h 的 DXGKDDI_QUERY_CHILD_RELATIONS */
NTSTATUS RkgDxgkQueryChildRelations(IN_CONST_PVOID MiniportDeviceContext,
                                    _Inout_updates_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
                                    _In_ ULONG ChildRelationsSize)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(ChildRelations);
    UNREFERENCED_PARAMETER(ChildRelationsSize);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_QUERY_CHILD_RELATIONS);
    }
    return STATUS_SUCCESS;           /* 0 子设备，不写条目（StartDevice 返回 NumberOfChildren = 0） */
}

/* dispmprt.h 的 DXGKDDI_QUERY_CHILD_STATUS */
NTSTATUS RkgDxgkQueryChildStatus(IN_CONST_PVOID MiniportDeviceContext, INOUT_PDXGK_CHILD_STATUS ChildStatus,
                                 IN_BOOLEAN NonDestructiveOnly)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(ChildStatus);
    UNREFERENCED_PARAMETER(NonDestructiveOnly);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_QUERY_CHILD_STATUS);
    }
    return STATUS_INVALID_PARAMETER; /* 无子设备 */
}

/* dispmprt.h 的 DXGKDDI_QUERY_DEVICE_DESCRIPTOR */
NTSTATUS RkgDxgkQueryDeviceDescriptor(IN_CONST_PVOID MiniportDeviceContext, IN_ULONG ChildUid,
                                      INOUT_PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(ChildUid);
    UNREFERENCED_PARAMETER(DeviceDescriptor);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_QUERY_DEVICE_DESCRIPTOR);
    }
    return STATUS_INVALID_PARAMETER; /* 无子设备 */
}

/* d3dkmddi.h 的 DXGKDDI_GETSTANDARDALLOCATIONDRIVERDATA：本体在 alloc.c 实做 */

/* 读取 GPU 时钟与 CPU 时钟的标定读数（d3dkmddi.h DXGKDDI_CALIBRATEGPUCLOCK）。
   调用条件：IRQL 不高于 DISPATCH_LEVEL，不等待互斥锁，经 Dev->HwRundown 与 HwOn 保护寄存器读取。
   节点 0 与所有已报告的视频节点在 EngineOrdinal 为 0 时均返回节点 0 的 GPU_TIMESTAMP 计数、GPU 一侧的时基（GpuCntFrq）与 QPC 计数，
   成功返回 STATUS_SUCCESS；
   入参无效返回 STATUS_INVALID_PARAMETER，GPU 未就绪返回 STATUS_DEVICE_NOT_READY。 */
NTSTATUS APIENTRY RkgDxgkCalibrateGpuClock(IN_CONST_HANDLE hAdapter, IN UINT32 NodeOrdinal, IN UINT32 EngineOrdinal,
                                           OUT_PDXGKARG_CALIBRATEGPUCLOCK pClockCalibration)
{
    static volatile LONG RkgCalNullAdapter;
    static volatile LONG RkgCalNullOut;
    static volatile LONG RkgCalNotReady;
    PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
    ULONG64              Gpu = 0;
    ULONGLONG            Cpu;
    ULONG                Nodes = 0;
    uint32_t             Reason = RKG_VID_CAL_R_OK;
    NTSTATUS             St;
    LONG                 Nth;

    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_CALIBRATEGPUCLOCK);
        Nodes = RkgVidNodes(Dev);
    }
    if (RkgVidCalibrateSupported((Dev != NULL) ? 1u : 0u, (pClockCalibration != NULL) ? 1u : 0u,
                                 NodeOrdinal, Nodes, EngineOrdinal, &Reason) == 0u) {
        switch (Reason) {
        case RKG_VID_CAL_R_ADAPTER:
            Nth = InterlockedIncrement(&RkgCalNullAdapter);
            if (Nth == 1) {
                GpuLog('W', "ddi: CalibrateGpuClock: hAdapter is NULL (node %u, engine %u, out %p) -> 0x%08x "
                       "(STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                       NodeOrdinal, EngineOrdinal, pClockCalibration, STATUS_INVALID_PARAMETER, Nth);
            }
            return STATUS_INVALID_PARAMETER;
        case RKG_VID_CAL_R_OUT:
            Nth = InterlockedIncrement(&RkgCalNullOut);
            if (Nth == 1) {
                GpuLog('W', "ddi: CalibrateGpuClock on device %p: pClockCalibration is NULL (node %u, engine %u) -> "
                       "0x%08x (STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                       Dev, NodeOrdinal, EngineOrdinal, STATUS_INVALID_PARAMETER, Nth);
            }
            return STATUS_INVALID_PARAMETER;
        case RKG_VID_CAL_R_NODE:
            return RkgVidNodeRefuse(Dev, Nodes, NodeOrdinal, "CalibrateGpuClock");
        default:
            Nth = InterlockedIncrement(&Dev->Vid->ClockRefused);
            if (Nth == 1) {
                GpuLog('W', "ddi: CalibrateGpuClock on device %p: node %u engine %u refused: each node reports only "
                       "engine 0 (non-LDA adapter, %lu node(s)) -> 0x%08x (STATUS_INVALID_PARAMETER); the same "
                       "reason is only counted after this (n=%ld)", Dev, NodeOrdinal, EngineOrdinal, Nodes,
                       STATUS_INVALID_PARAMETER, Nth);
            }
            return STATUS_INVALID_PARAMETER;
        }
    }
    St = (Dev->Eng != NULL) ? RkgEngineReadTimestamp(RkgEng(Dev), &Gpu) : STATUS_DEVICE_NOT_READY;
    Cpu = (ULONGLONG)KeQueryPerformanceCounter(NULL).QuadPart;
    if (!NT_SUCCESS(St) && Dev->Eng != NULL && InterlockedCompareExchange(&RkgEng(Dev)->RtpmOff, 0, 0) != 0) {
        /* 运行时电源断电期间：GPU 时间戳计数器不可读（HwOn 为 0，RkgEngineReadTimestamp 已按 HwRundown 拒绝）。本 DDI
           不高于 DISPATCH、不能等上电：置一次"要打开"，按同一返回值拒绝并写原因（同一原因只写第一次） */
        RkgGpuRtpmWantOn(Dev, "CalibrateGpuClock");
        RkgGpuRtpmEntryRefuse(Dev, RKG_GPU_RTPM_ENTRY_CALIBRATE, "CalibrateGpuClock", St);
        return St;
    }
    if (!NT_SUCCESS(St)) {
        Nth = InterlockedIncrement(&RkgCalNotReady);
        if (Nth == 1) {
            GpuLog('W', "ddi: CalibrateGpuClock on device %p: node %u engine %u -> 0x%08x: GPU timestamp counter "
                   "not readable (Eng %p, HwOn %u, HwState %s); the same reason is only counted after this (n=%ld)",
                   Dev, NodeOrdinal, EngineOrdinal, St, Dev->Eng, (ULONG)Dev->HwOn, GpuStateName(Dev->HwState), Nth);
        }
        return St;
    }
    RtlZeroMemory(pClockCalibration, sizeof(*pClockCalibration));
    // 两侧的时基不同：GPU 一侧是 GPU_TIMESTAMP 计数，按 GpuCntFrq（系统计数器的频率）折算；CPU 一侧是 QPC 计数，
    // 由系统按 QPC 频率折算。两者不要求同频：虚拟机监控程序下 QPC 是 10 MHz、GPU 时间戳计数器是 24 MHz（开发板实测）。
    pClockCalibration->GpuFrequency = Dev->GpuCntFrq;
    pClockCalibration->GpuClockCounter = Gpu;
    pClockCalibration->CpuClockCounter = Cpu;
    return STATUS_SUCCESS;
}

/* d3dkmddi.h（头注 DISPATCH_LEVEL）。系统只在有节点报精度 0、且 ETW 会话打开 DxgKrnl 的 HistoryBuffer
   关键字时才调本 DDI；报 64 之后只作最后处理。头镜像与系统结构逐字段对齐，histbuf.h 不引 WDK 头。 */
C_ASSERT(sizeof(RKG_HIST_HEADER) == sizeof(DXGK_HISTORY_BUFFER_HEADER));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, RenderCbSequence) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, RenderCbSequence));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, NumTimestamps) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, NumTimestamps));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, PrivateDataSize) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, PrivateDataSize));
C_ASSERT(FIELD_OFFSET(RKG_HIST_HEADER, Reserved) == FIELD_OFFSET(DXGK_HISTORY_BUFFER_HEADER, Reserved));
C_ASSERT(RKG_HIST_HEADER_BYTES == 16 && RKG_HIST_TS_BYTES == 8 && RKG_HIST_PRECISION_BITS == 64);

// 拒绝只写第一次，之后只计数：两个入参各一个计数，纯函数的五种原因按回码分槽。
static volatile LONG RkgHistNullContext;
static volatile LONG RkgHistNullArgs;
static volatile LONG RkgHistRefused[6];

NTSTATUS APIENTRY RkgDxgkFormatHistoryBuffer(IN_CONST_HANDLE hContext, IN DXGKARG_FORMATHISTORYBUFFER* pFormatData)
{
    PRKG_CONTEXT C = RkgContextFromHandle(hContext);
    uint32_t     Priv = 0u;
    uint32_t     Num = 0u;
    uint32_t     NumWritten = 0u;
    uint32_t     OutOffset = 0u;
    uint32_t     Why;
    const VOID  *HistBuf = NULL;
    const VOID  *FmtBuf = NULL;
    uint32_t     HistSize = 0u;
    uint32_t     OutSize = 0u;
    uint32_t     FmtOffset = 0u;
    LONG         Nth;

    if (C != NULL) {
        RkgDiagCountDdi(C->Dev, RKG_DDI_FORMATHISTORYBUFFER);
    }
    if (C == NULL) {
        Nth = InterlockedIncrement(&RkgHistNullContext);
        if (Nth == 1) {
            GpuLog('W', "ddi: FormatHistoryBuffer: hContext %p is not a context of this driver -> 0x%08x "
                   "(STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                   hContext, STATUS_INVALID_PARAMETER, Nth);
        }
        return STATUS_INVALID_PARAMETER;
    }
    if (pFormatData == NULL) {
        Nth = InterlockedIncrement(&RkgHistNullArgs);
        if (Nth == 1) {
            GpuLog('W', "ddi: FormatHistoryBuffer on device %p: pFormatData is NULL -> 0x%08x "
                   "(STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                   C->Dev, STATUS_INVALID_PARAMETER, Nth);
        }
        return STATUS_INVALID_PARAMETER;
    }
    // 拒绝行里要写的两个头字段：缓冲与长度都够时读出来（读取的分配由系统持有，本 DDI 不改它的头）
    if (pFormatData->pHistoryBuffer != NULL && pFormatData->HistoryBufferSize >= RKG_HIST_HEADER_BYTES) {
        Priv = pFormatData->pHistoryBuffer->Header.PrivateDataSize;
        Num = pFormatData->pHistoryBuffer->Header.NumTimestamps;
    }
    Why = RkgHistFormat(pFormatData->pHistoryBuffer, pFormatData->HistoryBufferSize,
                        pFormatData->pFormattedBuffer, pFormatData->FormattedBufferSize,
                        pFormatData->Offset, &NumWritten, &OutOffset);
    if (Why != RKG_HIST_OK) {
        // 拒绝行要能看出是哪一个指针为空：两个缓冲的地址各写一个，两个缓冲长度与头的两个字段一并给出。
        // pFormatData 已在上面核过非空，取值仍用条件表达式给出 0，避免调整判定次序后解引用空指针
        HistBuf = (pFormatData != NULL) ? (const VOID *)pFormatData->pHistoryBuffer : NULL;
        FmtBuf = (pFormatData != NULL) ? (const VOID *)pFormatData->pFormattedBuffer : NULL;
        HistSize = (pFormatData != NULL) ? pFormatData->HistoryBufferSize : 0u;
        OutSize = (pFormatData != NULL) ? pFormatData->FormattedBufferSize : 0u;
        FmtOffset = (pFormatData != NULL) ? pFormatData->Offset : 0u;
        Nth = InterlockedIncrement(&RkgHistRefused[Why]);
        if (Nth == 1) {
            GpuLog('W', "ddi: FormatHistoryBuffer on device %p: refused: %s (pHistoryBuffer %p, pFormattedBuffer %p, "
                   "HistoryBufferSize %u, FormattedBufferSize %u, PrivateDataSize %u, NumTimestamps %u, Offset %u) "
                   "-> 0x%08x (STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=%ld)",
                   C->Dev, RkgHistReason(Why), HistBuf, FmtBuf, HistSize, OutSize, Priv, Num, FmtOffset,
                   STATUS_INVALID_PARAMETER, Nth);
        }
        return STATUS_INVALID_PARAMETER;
    }
    // 写回本次拷出的个数、精度与下一次的偏移：偏移为 0 时系统不再调，非 0 时从那里接着拷
    pFormatData->NumTimestamps = NumWritten;
    pFormatData->Precision.PrecisionBits = RKG_HIST_PRECISION_BITS;
    pFormatData->Offset = OutOffset;
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_SETSTABLEPOWERSTATE（VOID 返回）。IRQL PASSIVE。
 * Enabled 非 0 时把 GPU 时钟固定在注册表 GpuClockMHz 指定的档（上限档），不按负载调档；温控上限档仍然
 * 生效（温控接入后由选档纯函数一并夹取）。选档线程每 50 ms 读这个标志，因此不需要在这里等它。Enabled = 0 时回到
 * 按负载选档。日志只写状态变化，同一状态重复设置不写。 */
VOID APIENTRY RkgDxgkSetStablePowerState(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETSTABLEPOWERSTATE pArgs)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

    if (Dev == NULL) {
        return;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_SETSTABLEPOWERSTATE);
    if (pArgs == NULL) {
        GpuLog('W', "ddi: SetStablePowerState: pArgs is NULL, ignored (Enabled unknown)");
        return;
    }
    if ((Dev->StablePower ? 1u : 0u) != (pArgs->Enabled ? 1u : 0u)) {
        Dev->StablePower = (pArgs->Enabled != 0) ? TRUE : FALSE;
        GpuLog('I', "ddi: SetStablePowerState: %s (fixed at %lu MHz, GpuDvfs %lu)", Dev->StablePower ? "enabled" : "disabled",
               Dev->GpuClockLimitMhz, Dev->GpuDvfs);
    }
}

/* d3dkmddi.h 的 DXGKDDI_SETVIRTUALMACHINEDATA（PASSIVE）
 * 虚拟机数据（vm-data）：收下虚拟机。按 hKmdVmWorkerProcess 找到工作者进程对象（本驱动建的、带
 * VirtualMachineWorkerProcess 的进程，句柄就是建进程时交回的 hKmdProcess），把虚拟机 GUID 与安全、Linux 两个
 * 标志记进对象，返回 STATUS_SUCCESS。参数不合格（vmpolicy.h 的 RkgPvSvmdReject，原因 1..4）返回
 * STATUS_INVALID_PARAMETER，每个原因记第一次、带对象与取值，之后只计数。
 * 同一工作者进程只收下第一次的记录：头文件与微软文档都没写重设的语义 [SDK: shared/d3dkmddi.h 的 DXGKARG_SETVIRTUALMACHINEDATA]，"只收紧"
 * 的原则下保留首次记录，读方无锁读到的三个字段因此不会被改写一半。再设一次且记录相同时不写日志；记录不同时写一行
 * 原因（对象、旧值与新值的 GUID 与两个标志），保留首次记录，仍返回 STATUS_SUCCESS（系统据返回值决定虚拟机能否
 * 启动，拒绝的代价大于保留首次记录）。发布：在工作者对象的 ProcessLock 内写三个字段，再以 InterlockedExchange
 * 置 VmRecorded（render.h RKG_PROCESS 段的发布规则）。记录供 Escape 限制、故障归属与退出清理经 paging.c 的
 * RkgProcessVmRecord 读取。 */
NTSTATUS APIENTRY RkgDxgkSetVirtualMachineData(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETVIRTUALMACHINEDATA Args)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_PROCESS W;
  uint32_t     HaveWorker;
  uint32_t     WorkerKnown;
  uint32_t     WorkerClass;
  uint32_t     HaveGuid;
  uint32_t     Reason;
  ULONG        Slot;
  ULONG        Old;
  LONG         Nth;
  BOOLEAN      First;
  BOOLEAN      Differs;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SETVIRTUALMACHINEDATA);
  }
  if (Args == NULL) {
    GpuLog('W', "ddi: SetVirtualMachineData: args NULL -> STATUS_INVALID_PARAMETER");
    return STATUS_INVALID_PARAMETER;
  }

  // 取数与判定：句柄就是建进程时交回的进程对象指针，RkgProcessFromHandle 核 magic（已销毁的返回 NULL）
  HaveWorker = (Args->hKmdVmWorkerProcess != NULL) ? 1u : 0u;
  W = (Args->hKmdVmWorkerProcess != NULL) ? RkgProcessFromHandle(Args->hKmdVmWorkerProcess) : NULL;
  WorkerKnown = (W != NULL) ? 1u : 0u;
  WorkerClass = (W != NULL) ? RkgPvProcessClass(W->VmProcess, W->VmWorkerProcess) : 0u;
  HaveGuid = (Args->pVmGuid != NULL) ? 1u : 0u;
  Reason = RkgPvSvmdReject(HaveWorker, WorkerKnown, WorkerClass, HaveGuid);
  if (Reason != 0u) {
    static const char *const kWhat[5] = {
      NULL,
      "hKmdVmWorkerProcess NULL",
      "hKmdVmWorkerProcess not a process of this driver",
      "process is not a VM worker process",
      "pVmGuid NULL",
    };
    Slot = Reason;
    Nth = InterlockedIncrement(&RkgSvmdRejCount[Slot]);
    Old = (ULONG)InterlockedOr(&RkgSvmdRejSeen, (LONG)RkgPvSeenBit(Slot));
    if (RkgPvFirstLog((int32_t)Old, Slot)) {
      GpuLog('W', "ddi: SetVirtualMachineData: reject %u/4: %s (args %p, worker %p, class %u, guid %p); "
             "later rejections of this reason are only counted #%ld", Reason, kWhat[Reason], Args,
             Args->hKmdVmWorkerProcess, WorkerClass, Args->pVmGuid, Nth);
    }
    return STATUS_INVALID_PARAMETER;
  }

  // 收下：第一次在锁内写三个字段再发布；已有记录时只比对，不改写（每台虚拟机一行 'I'，记录不同时一行 'W'）
  RkgLockAcquire(&W->ProcessLock);
  First = (BOOLEAN)(W->VmRecorded == 0);
  if (First) {
    W->VmGuid = *Args->pVmGuid;
    W->VmSecure = Args->Flags.SecureVirtualMachine;
    W->VmLinux = Args->Flags.LinuxVirtualMachine;
    (VOID)InterlockedExchange(&W->VmRecorded, 1);
    Differs = FALSE;
  } else {
    Differs = (BOOLEAN)(RtlCompareMemory(&W->VmGuid, Args->pVmGuid, sizeof(GUID)) != sizeof(GUID) ||
                        W->VmSecure != (ULONG)Args->Flags.SecureVirtualMachine ||
                        W->VmLinux != (ULONG)Args->Flags.LinuxVirtualMachine);
  }
  RkgLockRelease(&W->ProcessLock);
  if (First) {
    GUID *G = Args->pVmGuid;

    GpuLog('I', "ddi: SetVirtualMachineData worker %p: vm " RKG_GUID_FMT " "
           "secure %u linux %u (flags 0x%x)", W, RKG_GUID_ARGS(*G),
           W->VmSecure, W->VmLinux, Args->Flags.Value);
  } else if (Differs && InterlockedIncrement(&RkgSvmdDiffTimes) == 1) {
    GUID *G = Args->pVmGuid;
    GUID *O = &W->VmGuid;

    GpuLog('W', "ddi: SetVirtualMachineData worker %p: a different record is ignored, the first one is kept "
           "(kept vm " RKG_GUID_FMT " secure %u linux %u; new vm " RKG_GUID_FMT " secure %u linux %u, flags 0x%x); "
           "later different records are only counted", W, RKG_GUID_ARGS(*O), W->VmSecure, W->VmLinux, RKG_GUID_ARGS(*G),
           (ULONG)Args->Flags.SecureVirtualMachine,
           (ULONG)Args->Flags.LinuxVirtualMachine, Args->Flags.Value);
  }
  return STATUS_SUCCESS;
}

/* dispmprt.h 的 DXGKDDI_DISPATCH_IO_REQUEST */
NTSTATUS RkgDxgkDispatchIoRequest(IN_CONST_PVOID MiniportDeviceContext, IN_ULONG VidPnSourceId,
                                  IN_PVIDEO_REQUEST_PACKET VideoRequestPacket)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(VideoRequestPacket);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_DISPATCH_IO_REQUEST);
    }
    return STATUS_NOT_SUPPORTED;     /* 无 VidPn 源，IOCTL_VIDEO_* 不会来 */
}

/* dispmprt.h 的 DXGKDDI_CONTROL_ETW_LOGGING（VOID 返回） */
VOID RkgDxgkControlEtwLogging(IN_BOOLEAN Enable, IN_ULONG Flags, IN_UCHAR Level)
{
    /* 按驱动调、没有适配器上下文、PASSIVE，只在 DxgKrnl 的 DriverEvents（0x400）翻转时来。三步都在
       etw.c 的 RkgEtwControlLogging 里：存 Enable/Level、写一行日志、打自己的事件。Flags 对本驱动恒为 0，
       只抄进日志与事件，不参与判断。 */
    RkgEtwControlLogging(Enable, Flags, Level);
}

/* I2C 接口第 1 版的 GUID。dispmprt.h 的 DEFINE_GUID 只给 extern 声明，定义在别的编译单元；
   这里按 dispmprt.h 的 GUID_DEVINTERFACE_I2C 的原值放一份（同 qiname.h 的 OPM 第 1 版写法），
   不为它打开 INITGUID。不提供第 2 版，仅在 qiname.h 的名表中登记名字与原因。 */
static const GUID RkgI2cGuidV1 = { 0x2564AA4Fu, 0xDDDBu, 0x4495u,
                                   { 0xB4, 0x97, 0x6A, 0xD4, 0xA8, 0x41, 0x63, 0xD7 } };
// 本地常量避免依赖 GUID 定义单元，取值与名表相同 [SDK: wdmguid.h 的 GUID_THERMAL_COOLING_INTERFACE]。
const GUID RkgThermalCoolingGuid = { 0xECBE47A8u, 0xC498u, 0x4BB9u,
                                          { 0xBD, 0x70, 0xE8, 0x67, 0xE0, 0x94, 0x0D, 0x22 } };
// 显示诊断接口（GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE）：版本 1、结构 48 字节 [SDK: km/dispmprt.h]。
static const GUID RkgDispDiagGuid = { 0x962639F3u, 0xE9DCu, 0x42ABu,
                                     { 0x94, 0xEB, 0x06, 0x51, 0x6D, 0xEC, 0xA1, 0x26 } };

/* I2C 接口的版本不符与缓冲不够各只写第一次 W 行，之后仅计数（同特性接口）。
   只计算变体不提供这个接口，只用 [0]：记拒绝的次数，第一次写一行 W。 */
static LONG RkgI2cQuerySeen[2];   /* [0] = 版本不符，[1] = 缓冲不够 */

/* GUID_DXGK_DP_INTERFACE [SDK: km/dispmprt.h 的 DEFINE_GUID]。dispmprt.h 只给 extern 声明，这里按头文件的
   原值放一份（同 I2C 两个 GUID 的写法）。五个 DDI 在 driver/dispout_dpaux.c，入参核对、连接与上电判定都在那一层。
   只在 WDDM 2.7 及以上的接口版本里有这个接口 [网页:
   ext-src/windows-driver-docs-ddi-dispmprt/wdk-ddi-src/content/dispmprt/ns-dispmprt-dxgk_dp_interface.md 的 Remarks]。 */
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_7)
static const GUID RkgDpInterfaceGuid = { 0x2D09818Eu, 0xDFEBu, 0x4173u,
                                         { 0xB5, 0xE9, 0xAE, 0xFD, 0x66, 0xB2, 0x02, 0xF3 } };
/* [0] = 版本不符，[1] = 缓冲不够，[2] = 没有显示上下文，[3] = 开关没把 DP 目标报出来；各只写第一次 W 行。 */
static LONG RkgDpQuerySeen[4];

/* 引用与解除引用都是空操作：接口本身是驱动里的静态函数表，没有要分配或释放的东西（同 I2C 接口）。 */
static VOID
RkgDpInterfaceReference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID
RkgDpInterfaceDereference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}
#endif

#if !(defined(RKG_MCDM) && RKG_MCDM)
/* I2C 接口的两个 DDI。目标号就是本驱动的端口号（0 = 第一个口、1 = 第二个口），原样转到 DDC/CI 的
   传输入口 RkgDispDdcciTransmit 与 RkgDispDdcciReceive（driver/dispout_ddcci.c）；目标号越界、
   目标未接显示器、地址不是 MCCS 的 0x6E、0x6F、0x37 之一等拒绝由那一层按
   docs/display/monitors/ddc-ci/design.md 的错误码表处理。
   适配器上下文由 RkgDxgkQueryInterface 填成 MiniportDeviceContext，所以这里直接取 Dev->Disp。
   只计算变体没有显示输出，不提供这个接口，这四个函数不编入。 */
static NTSTATUS
RkgI2cTransmitDataToDisplay (PVOID MiniportDeviceContext, D3DDDI_VIDEO_PRESENT_TARGET_ID VidPnTargetId,
                             ULONG SevenBitI2CAddress, ULONG DataLength, CONST VOID *Data)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    if (Dev == NULL || Dev->Disp == NULL) {
        GpuLog('E', "ddi: I2C transmit: adapter %p display %p, target %u, address 0x%02x, length %u -> 0x%08x",
               Dev, (Dev != NULL) ? Dev->Disp : NULL, (ULONG)VidPnTargetId, SevenBitI2CAddress, DataLength,
               STATUS_GRAPHICS_I2C_NOT_SUPPORTED);
        return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
    }
    return RkgDispDdcciTransmit(Dev->Disp, (ULONG)VidPnTargetId, SevenBitI2CAddress, DataLength, (const UCHAR *)Data);
}

static NTSTATUS
RkgI2cReceiveDataFromDisplay (PVOID MiniportDeviceContext, D3DDDI_VIDEO_PRESENT_TARGET_ID VidPnTargetId,
                              ULONG SevenBitI2CAddress, ULONG Flags, ULONG DataLength, PVOID Data)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    if (Dev == NULL || Dev->Disp == NULL) {
        GpuLog('E', "ddi: I2C receive: adapter %p display %p, target %u, address 0x%02x, flags 0x%x, length %u -> 0x%08x",
               Dev, (Dev != NULL) ? Dev->Disp : NULL, (ULONG)VidPnTargetId, SevenBitI2CAddress, Flags, DataLength,
               STATUS_GRAPHICS_I2C_NOT_SUPPORTED);
        return STATUS_GRAPHICS_I2C_NOT_SUPPORTED;
    }
    return RkgDispDdcciReceive(Dev->Disp, (ULONG)VidPnTargetId, SevenBitI2CAddress, Flags, DataLength, (UCHAR *)Data);
}

/* 引用与解除引用都是空操作：接口本身是驱动里的静态函数表，没有要分配或释放的东西（同特性接口）。 */
static VOID
RkgI2cInterfaceReference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID
RkgI2cInterfaceDereference (PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}
#endif /* !RKG_MCDM */

/* dispmprt.h 的 DXGKDDI_QUERY_INTERFACE */
NTSTATUS RkgDxgkQueryInterface(IN_CONST_PVOID MiniportDeviceContext, IN_PQUERY_INTERFACE QueryInterface)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    if (Dev == NULL) {
        /* 下面的接口分支都按非空用适配器：特性表取 MiniportDeviceContext，I2C、DP、热控与显示诊断取 Dev。
           系统不会交 NULL，这里按参数无效拒绝，不往下走到解引用。 */
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERY_INTERFACE);
#if RKG_DDI_LEVEL >= 32
    /* 3.2 起系统经这个 GUID 取特性接口，而且在 StartDevice 之前就来要。上下文是 AddDevice 交出的适配器，
       那时已经有效；只读 DriverEntry 记下的开关，不访问引擎。其它 GUID 与 2.7～3.1 档返回不支持。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &GUID_WDDM_INTERFACE_FEATURE)) {
        return RkgFeatureProvideInterface(MiniportDeviceContext, QueryInterface);
    }
#endif
    /* 仅提供 I2C 接口第 1 版（GUID_DEVINTERFACE_I2C）[SDK: km/dispmprt.h 的 DXGK_I2C_INTERFACE]。核对 Size 与 Version 后
       提供接口：Context 取适配器，引用与解除引用是空操作，两个收发 DDI 转到 DDC/CI 传输。
       第 2 版（GUID_DEVINTERFACE_I2C_VERSION_2）不在此处理，按不支持返回：系统收到失败后改为查询第 1 版；而返回成功时
       三个 DDI 都不能为空，合并收发 DDI 留空会让 DpiAddDevice 以 0xC000000D 结束、设备停在问题码 31
       （docs/display/monitors/ddc-ci/platform.md 的"系统取哪一版接口"）。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgI2cGuidV1)) {
#if defined(RKG_MCDM) && RKG_MCDM
        /* 只计算变体没有显示输出（显示开关恒为 0，不建显示上下文），不提供显示器的 I2C 接口。接口名表（qiname.h）
           把这一项记成已提供，日志包装不替它们写原因，这里写第一次，之后仅计数。 */
        const GUID *G = QueryInterface->InterfaceType;

        if (InterlockedIncrement(&RkgI2cQuerySeen[0]) == 1) {
            GpuLog('W', "ddi: QueryInterface I2C {" RKG_GUID_FMT "}: version %u size %u requested, the compute-only "
                   "variant has no display output and does not provide this interface -> 0x%08x; further queries "
                   "are only counted", RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                   STATUS_NOT_SUPPORTED);
        }
        return STATUS_NOT_SUPPORTED;
#else
        const GUID *G = QueryInterface->InterfaceType;
        USHORT  WantVersion = (USHORT)DXGK_I2C_INTERFACE_VERSION_1;
        USHORT  WantSize = (USHORT)sizeof(DXGK_I2C_INTERFACE);
        PDXGK_I2C_INTERFACE F;

        if (QueryInterface->Version != WantVersion) {
            if (InterlockedIncrement(&RkgI2cQuerySeen[0]) == 1) {
                GpuLog('W', "ddi: QueryInterface I2C {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes) -> 0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (QueryInterface->Interface == NULL || QueryInterface->Size < WantSize) {
            if (InterlockedIncrement(&RkgI2cQuerySeen[1]) == 1) {
                GpuLog('W', "ddi: QueryInterface I2C {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes); buffer %p is null or smaller than %u -> "
                       "0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, QueryInterface->Interface, (ULONG)WantSize,
                       STATUS_BUFFER_TOO_SMALL);
            }
            return STATUS_BUFFER_TOO_SMALL;
        }
        F = (PDXGK_I2C_INTERFACE)QueryInterface->Interface;
        RtlZeroMemory(F, sizeof(*F));
        F->Size = (USHORT)sizeof(*F);
        F->Version = (USHORT)DXGK_I2C_INTERFACE_VERSION_1;
        F->Context = MiniportDeviceContext;
        F->InterfaceReference = RkgI2cInterfaceReference;
        F->InterfaceDereference = RkgI2cInterfaceDereference;
        F->DxgkDdiI2CTransmitDataToDisplay = RkgI2cTransmitDataToDisplay;
        F->DxgkDdiI2CReceiveDataFromDisplay = RkgI2cReceiveDataFromDisplay;
        return STATUS_SUCCESS;
#endif
    }
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_7)
    /* GUID_DXGK_DP_INTERFACE（一个 DP 根端口 = DP0）。写法同 I2C 一支：核对版本、大小与空指针后
       填表，引用与解除引用是空操作。开关没把目标 2 报出来（PortMask 不含 bit2）时不提供：DpPort = 0 时没有 DP
       目标，报 0 个根端口比提供一张空表更清楚。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgDpInterfaceGuid)) {
        const GUID *G = QueryInterface->InterfaceType;
        USHORT   WantVersion = (USHORT)DXGK_DP_INTERFACE_VERSION_1;
        USHORT   WantSize = (USHORT)sizeof(DXGK_DP_INTERFACE);
        PDXGK_DP_INTERFACE F;

        if (Dev == NULL || Dev->Disp == NULL) {
            if (InterlockedIncrement(&RkgDpQuerySeen[2]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: adapter %p display %p, the interface "
                       "is not provided -> 0x%08x; further queries of this reason are only counted", RKG_GUID_ARGS(*G),
                       Dev, (Dev != NULL) ? Dev->Disp : NULL, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if ((Dev->Disp->PortMask & RKG_DISP_TGT_BIT_DP) == 0) {
            if (InterlockedIncrement(&RkgDpQuerySeen[3]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: the dp target is not reported "
                       "(port mask 0x%x) -> 0x%08x; further queries of this reason are only counted", RKG_GUID_ARGS(*G),
                       Dev->Disp->PortMask, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (QueryInterface->Version != WantVersion) {
            if (InterlockedIncrement(&RkgDpQuerySeen[0]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes) -> 0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, STATUS_NOT_SUPPORTED);
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (QueryInterface->Interface == NULL || QueryInterface->Size < WantSize) {
            if (InterlockedIncrement(&RkgDpQuerySeen[1]) == 1) {
                GpuLog('W', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: version %u size %u "
                       "requested, this driver answers version %u (%u bytes); buffer %p is null or smaller than %u -> "
                       "0x%08x",
                       RKG_GUID_ARGS(*G), (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size,
                       (ULONG)WantVersion, (ULONG)WantSize, QueryInterface->Interface, (ULONG)WantSize,
                       STATUS_BUFFER_TOO_SMALL);
            }
            return STATUS_BUFFER_TOO_SMALL;
        }
        F = (PDXGK_DP_INTERFACE)QueryInterface->Interface;
        RtlZeroMemory(F, sizeof(*F));
        F->Size = (USHORT)sizeof(*F);
        F->Version = (USHORT)DXGK_DP_INTERFACE_VERSION_1;
        F->Context = MiniportDeviceContext;
        F->InterfaceReference = RkgDpInterfaceReference;
        F->InterfaceDereference = RkgDpInterfaceDereference;
        F->DxgkDdiQueryDPCaps = RkgDpAuxiQueryDPCaps;
        F->DxgkDdiGetDPAddress = RkgDpAuxiGetDPAddress;
        F->DxgkDdiDPAuxIoTransmission = RkgDpAuxiAuxIoTransmission;
        F->DxgkDdiDPI2CIoTransmission = RkgDpAuxiI2cIoTransmission;
        F->DxgkDdiDPSBMTransmission = RkgDpAuxiSbmTransmission;
        GpuLog('I', "ddi: QueryInterface DisplayPort {" RKG_GUID_FMT "}: version %u (%u bytes) handed out, one root "
               "port (dp0)", RKG_GUID_ARGS(*G), (ULONG)F->Version, (ULONG)F->Size);
        return STATUS_SUCCESS;
    }
#endif
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgThermalCoolingGuid)) {
        return GpuThermalProvideInterface(Dev, QueryInterface);
    }
    /* 显示诊断接口 [SDK: km/dispmprt.h]：2.7～3.1 档与 32 档都交，32 档排在特性接口的判断之后。
       版本与大小的判定、拒绝时写的原因、两个读法的实现都在 RkgDispDiagProvideInterface（driver/dispout_diag.c）。 */
    if (QueryInterface != NULL && QueryInterface->InterfaceType != NULL &&
        IsEqualGUID(QueryInterface->InterfaceType, &RkgDispDiagGuid)) {
        return RkgDispDiagProvideInterface(Dev, QueryInterface);
    }
    /* 微软规定：显示微型端口驱动不支持 OPM 接口时，DxgkDdiQueryInterface 必须返回 STATUS_NOT_SUPPORTED。
       返回值不改；依据与"为什么不改"的完整说明在 docs/display/protected/opm/README.md。 */
    return STATUS_NOT_SUPPORTED;     /* OPM 等接口一律不提供（日志包装在 I 行写接口名与原因） */
}

/* d3dkmddi.h 的 DXGKDDI_CANCELCOMMAND（头注 PASSIVE_LEVEL） */
NTSTATUS APIENTRY RkgDxgkCancelCommand(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_CANCELCOMMAND pCancelCommand)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

    UNREFERENCED_PARAMETER(pCancelCommand);
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_CANCELCOMMAND);
    }
    return STATUS_NOT_SUPPORTED;     /* CancelCommandAware=0 */
}

/* dispmprt.h 的 DXGKDDI_NOTIFY_ACPI_EVENT */
NTSTATUS RkgDxgkNotifyAcpiEvent(IN_CONST_PVOID MiniportDeviceContext, IN_DXGK_EVENT_TYPE EventType,
                                IN_ULONG Event, IN_PVOID Argument, OUT_PULONG AcpiFlags)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;

    UNREFERENCED_PARAMETER(Argument);
    if (AcpiFlags != NULL) {
        *AcpiFlags = 0;                              /* 不要求 dxgkrnl 做任何后续动作 */
    }
    if (Dev != NULL) {
        RkgDiagCountDdi(Dev, RKG_DDI_NOTIFY_ACPI_EVENT);
        GpuLog('I', "ddi: ACPI event type %d event 0x%x (ignored)", (int)EventType, Event);
    }
    return STATUS_SUCCESS;           /* 无 ACPI 事件需要 */
}

/* d3dkmddi.h（PASSIVE）
 * DestroyProcess 的编排在本文件（前半在 paging.c，两段的原型在 pgproc.h）：paging.c 的 RkgPgDestroyBegin 摘下进程（查句柄、
 * magic 失效、虚拟机进程的退出清理、链接位清零）→ 持 PagingLock：摘出活进程表（paging.c 的 RkgPgProcLiveRemove）→ 清本进程的
 * 视频作业（vid_reset.c 的 RkgVidJobPurge）→ 还影子页表（vmmu.c 的 RkgVidShadRelease）→ 放锁 → vm.c 的
 * RkgVmProcessDestroy：释放 VM 的 AS（若占）→ heap 池 → 报告残留内核对象 → 释放进程持有的 VM 引用；VM 最后一个引用 →
 * RkgProcessPut 释放 128 张叶表 → RKG_PROCESS（虚拟机工作者进程对象在释放时写清理汇总行）。
 * 残留内核对象（其上下文没先销毁）还持 VM 引用时，叶表与进程对象推迟到它们拆完（不在它们底下放页，见 render.h 的
 * RKG_PROCESS 段）。预留区本身随进程由 VidMm 回收。编排放在本文件（L4）：向下调 vid_reset.c、vmmu.c、vm.c、paging.c
 * 不成环，paging.c 因此不点名调视频。 */
NTSTATUS APIENTRY RkgDxgkDestroyProcess(IN_CONST_HANDLE hAdapter, IN_CONST_HANDLE hKmdProcess)
{
  PRKG_PROCESS P = RkgPgDestroyBegin((PGPU_DEVICE)hAdapter, (HANDLE)hKmdProcess);

  if (P == NULL) {
    return STATUS_SUCCESS;
  }
  // VID-MMU-SHAD：归还影子页表。持 PagingLock 与两条分页执行路径串行化——已经进了钩子的记录先执行完，之后不会再有
  //   记录往已还给表页缓存的页里写（那张页可能已分给别的进程的自管叶表）。
  //   锁序 PagingLock → HwGate → AsLock，本处只取最外层；RkgPgEvictHook 在 PagingLock 之下杀组不反过来等这里。
  // 归还之前先把本进程的作业从视频队列里清掉。作业里存着影子目录的物理地址，目录
  //   归还表页缓存之后那张页可能已分给别的进程的自管叶表，单元按 DTE_ADDR 访存就写到别人的页表上。清队列在
  //   PagingLock 之内、RkgVidShadRelease 之前，与两条分页执行路径串行；它自己只取 VidJobLock，不反序取本锁。
  //   上下文是否都销毁了不作为前提：这里按本进程 VM 的 RKG_VM.Seq 清（全设备单调、不复用），不看上下文，也不按进程号——
  //   虚拟机的全部进程在宿主上共用 vmmem 的进程号，按进程号清会把同一台虚拟机里别的来宾的作业一并清掉。
  if (P->Dev != NULL) {
    RkgLockAcquire(&P->Dev->PagingLock);
    RkgPgProcLiveRemove(P);
    // 先清这个进程的作业。清掉的若是某个引擎正在执行的队首，单元可能还在按那一份影子访存，清队列按引擎登记扣留；
    //   复位路径清掉本进程队首的那一次也在摘下队首的同一段锁里登记，因此这里清完队列之后链上的扣留是全的。
    //   RkgVidShadRelease 对两份影子各自判断：被用它访存的引擎扣留的（看 vdec0 与编码核 0，VSI 看 AV1）交给
    //   全部这样的扣留项（不还页，这些引擎都复位或下电关闭分页之后由最后一个还），没被扣留的仍然还。系统不保证
    //   DestroyProcess 到达时节点已经空闲（docs\external\dxgkrnl\other.md 的"进程、上下文与销毁"一节）
    RkgVidJobPurge(P->Dev, P->Vm->Seq, FALSE, "process destroyed");
    RkgVidShadRelease(P);
    RkgLockRelease(&P->Dev->PagingLock);
  }
  RkgVmProcessDestroy(P->Vm);                        // 之后不再访问 P（可能已释放）
  return STATUS_SUCCESS;
}
