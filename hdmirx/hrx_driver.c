// hrx_driver.c：采集驱动 rk3588hdmirx.sys 的入口、设备分派与过滤器工厂。
// 文档：HRX-CAP-AVS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// AVStream 小端口驱动（WDM，不用 KMDF）：KsInitializeDriver 接管驱动分派表；
// 设备描述只含设备分派表，过滤器工厂在 Start 中以引用串 GLOBAL 动态创建
// （[HRX-CAP-AVS] 的"生命周期"）。骨架结构参照 windows-driver-samples 的 avshws 样例
// （MS-PL），代码另写。
//
// 约束：过滤器有一个输出引脚（hrx_filter.c 的描述：引脚可以建立与协商格式，并进入运行），
// 类别是私有类别 HRX_CAP_CATEGORY_PRIVATE（hrx_diag.h）加相机三个标准类别（hrx_filter.c 的
// 类别表）；自动化表挂私有诊断属性集（hrx_diag.c 的 HrxFilterAutomation），引脚处理函数见
// HrxPinDispatch（设计"过滤器"一节）。
// 映射的块在 Start 成功后经 hrx_hw.c 读一次只读快照（PMU、CRU、PMU1CRU、SYS_GRF、IOC
// 直接读，VO1_GRF 与 GPIO2 先查门控，[HRX-CAP-CTRL] 的"快照"一节）；接收控制器的
// 寄存器在"能否访问"判定通过后才读写（设计"资源与映射"一节）。
// Start 把第二个中断资源（5V 的 GPIO 中断）连接到本文件的 ISR：ISR 仅计数并排 DPC，
// 不访问接收控制器，不取锁；中断不存在或连接失败时写原因，5V 改为轮询
// （[HRX-CAP-CTRL] 的"5V 检测"）。
// Start 还把第一个中断资源（dma 中断）连接到 hrx_dma.c 的 ISR（HrxDmaConnect，写法与 5V 相同）：
// ISR 有"已武装"守卫——接收控制器可能未上电，未武装时不读它的寄存器；连接失败写原因，
// 设备正常启动，此后帧 DMA 的"开始"返回 STATUS_DEVICE_NOT_READY（[HRX-CAP-FDMA] 的
// "中断与 DPC"）。停止与移除在解除映射之前断开它并等排队的 DPC 执行完。
// Start 还从注册表读开关（[HRX-CAP] 的"开关"）：HdmiRxEnable 缺省为 1，为 1 时
// 启动设备只建信号线程，线程先上电、写 EDID 再运行状态机；停止设备、移除与进入 D3 时走同一条
// 收尾序列：停信号线程、撤销 HPD、下电（[HRX-CAP-CTRL] 的"调用者"）。

#include "hrx.h"
// initguid.h 在内核头之后：它使 hrx_diag.h 的 DEFINE_GUID 在本文件里得到 GUID 的定义；
// 其余编译单元得到 extern 声明。照 driver/feature.c 的次序。
#include <initguid.h>
#include "hrx_diag.h"

#define HRX_POOL_TAG 'HRMX'  // 设备上下文的内存池标签

// 摊平资源表的最大描述符数（HRX0 的 _CRS 只有 3 个描述符；截断后按缺失的描述符解析，可能失败或退为 5V 轮询）。
#define HRX_RESOURCE_MAX 32

// hrx_calc.h 不包含内核头，资源常量是自定的：这里与 wdm.h 的内核常量核对。
C_ASSERT(CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT == HRX_RES_FLAG_SECONDARY);
C_ASSERT(CmResourceTypeInterrupt == HRX_RES_TYPE_INTERRUPT);
C_ASSERT(CmResourceTypeMemory == HRX_RES_TYPE_MEMORY);

// 设备回调的原型：分派表在定义之前引用它们。
static VOID HrxFiveVDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2);
static NTSTATUS HrxAddDevice(PKSDEVICE Device);
static NTSTATUS HrxStartDevice(PKSDEVICE Device, PIRP Irp,
                               PCM_RESOURCE_LIST TranslatedResourceList,
                               PCM_RESOURCE_LIST UntranslatedResourceList);
static NTSTATUS HrxQueryStopDevice(PKSDEVICE Device, PIRP Irp);
static VOID HrxCancelStopDevice(PKSDEVICE Device, PIRP Irp);
static VOID HrxStopDevice(PKSDEVICE Device, PIRP Irp);
static NTSTATUS HrxQueryRemoveDevice(PKSDEVICE Device, PIRP Irp);
static VOID HrxCancelRemoveDevice(PKSDEVICE Device, PIRP Irp);
static VOID HrxRemoveDevice(PKSDEVICE Device, PIRP Irp);
static VOID HrxSurpriseRemoval(PKSDEVICE Device, PIRP Irp);
static DRIVER_DISPATCH HrxDispatchShutdown;
static VOID HrxSetPowerDevice(PKSDEVICE Device, PIRP Irp, DEVICE_POWER_STATE To, DEVICE_POWER_STATE From);
// 开关为 1 时的上电与收尾（定义在本文件的"注册表开关"一节里）。
static VOID HrxSignalPathStart(PHRX_DEVICE Ctx);
static VOID HrxSignalPathStop(PHRX_DEVICE Ctx, uint32_t Path, HRX_TEARDOWN_PLAN *Plan);
static VOID HrxSignalPathFinish(PHRX_DEVICE Ctx, uint32_t Path, uint32_t ThreadGone, HRX_TEARDOWN_PLAN *Plan);

// 过滤器描述（hrx_filter.c 定义，hrx.h 声明）：一个输出引脚、类别仅私有类别；数据范围
// 与交集处理也在 hrx_filter.c——每个过滤器实例创建时按当前信号与 EDID 档位生成
// （[HRX-CAP-AVS] 的"过滤器""数据范围"两节）。本文件只把它交给 KsCreateFilterFactory。

// 设备分派表。Start 解析资源并建过滤器工厂；Stop、Remove 做对应的拆除；
// 各回调写一行日志，失败时写出步骤名与 NTSTATUS（设计"生命周期"一节）。
// 查询停止与查询移除一律同意并各写一行：禁用设备时日志里能看出 PnP 的请求是否到了本驱动；
// 取消停止与取消移除各写一行（设备正常工作，不重做启动）。意外移除走与停止相同的收尾序列。
static const KSDEVICE_DISPATCH HrxDeviceDispatch = {
    HrxAddDevice,       // Add：分配设备上下文
    HrxStartDevice,     // Start：解析资源、映射、建过滤器工厂
    NULL,               // PostStart
    HrxQueryStopDevice,     // QueryStop：同意并写一行
    HrxCancelStopDevice,    // CancelStop：写一行
    HrxStopDevice,          // Stop：拆除映射与硬件连接
    HrxQueryRemoveDevice,   // QueryRemove：同意并写一行
    HrxCancelRemoveDevice,  // CancelRemove：写一行
    HrxRemoveDevice,        // Remove：释放设备上下文
    NULL,                   // QueryCapabilities
    HrxSurpriseRemoval,     // SurpriseRemoval：收尾序列
    NULL,               // QueryPower
    HrxSetPowerDevice,  // SetPower：电源状态切换
    NULL                // QueryInterface：设备描述版本 0 不使用本字段
};

// 设备描述：只含分派表，不含静态过滤器表；过滤器工厂动态创建（设计"生命周期"一节）。
static const KSDEVICE_DESCRIPTOR HrxDeviceDescriptor = {
    &HrxDeviceDispatch,  // Dispatch
    0,                   // FilterDescriptorsCount
    NULL                 // FilterDescriptors
};

// 写一行日志（HrxLogLine）在 hrx_log.c：进 256 KB 内存环、由工作项落盘，同时送内核调试输出。

// Add：分配设备上下文并挂到 KSDEVICE 的 Context 上，再建日志的落盘工作项（设计"生命周期"一节）。
// PnP 在 PASSIVE_LEVEL 调用；返回非成功状态时设备启动失败。
static NTSTATUS HrxAddDevice(PKSDEVICE Device)
{
    PHRX_DEVICE ctx;
    NTSTATUS status;

    PAGED_CODE();
    HrxLogLine(HRX_LOG_INFO, "add device");
    ctx = (PHRX_DEVICE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_DEVICE), HRX_POOL_TAG);
    if (!ctx) {
        HrxLogLine(HRX_LOG_ERROR, "add device: context allocation failed (%u bytes)", (ULONG)sizeof(HRX_DEVICE));
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(ctx, sizeof(HRX_DEVICE));
    ctx->DeviceObject = Device->FunctionalDeviceObject;
    KeInitializeSpinLock(&ctx->CtlLock);
    KeInitializeSpinLock(&ctx->SigLock);        // 信号描述的锁
    // 信号线程的三个事件：5V 变化、诊断请求、退出。5V 的 DPC 在中断连接后就会置 5V 变化
    // 事件，因此事件在 Add 里建好，不等信号线程启动。5V 变化与诊断请求必须是自动复位的
    // （SynchronizationEvent）：线程的一次等待满足即复位。若是手动复位的，置位一次之后一直有效，
    // 每次等待都立即返回它——开发板上见过：退出请求之后线程在主循环里空转，停止设备一直等不到
    // 线程结束。退出事件是手动复位的，置位后一直有效。
    KeInitializeEvent(&ctx->SigFiveVEvent, SynchronizationEvent, FALSE);
    KeInitializeEvent(&ctx->SigRequestEvent, SynchronizationEvent, FALSE);
    KeInitializeEvent(&ctx->SigExitEvent, NotificationEvent, FALSE);
    // 诊断 replug 的完成事件：自动复位（同步事件）。信号线程在就绪或执行失败时置位，诊断
    // handler 等它或退出事件；下一次请求登记之前由 handler 清掉。
    KeInitializeEvent(&ctx->ReplugDoneEvent, SynchronizationEvent, FALSE);
    KeInitializeDpc(&ctx->FiveVDpc, HrxFiveVDpc, ctx);   // 5V 变化通知的 DPC（ISR 排队）
    KeInitializeMutex(&ctx->PathMutex, 0);              // 启动与收尾序列互斥（hrx.h）
    // 帧 DMA 自检的空闲事件：通知事件、初始置位（没有自检在运行）；引脚 ACQUIRE 等它（hrx.h）。
    KeInitializeEvent(&ctx->DmaProbeIdle, NotificationEvent, TRUE);
    // 帧 DMA 的一组（HRX-CAP-FDMA-DMA）：缓冲环的锁、DMA 的 DPC 与两个事件。帧就绪事件在
    // 中断连接后就会由 DPC 置位，因此与信号线程的事件一样在 Add 里建好；两个事件都是自动
    // 复位的：一次等待满足即复位（停止完成的置位不留给下一次"停止"）。
    KeInitializeSpinLock(&ctx->RingLock);
    KeInitializeDpc(&ctx->DmaDpc, HrxDmaDpcRoutine, ctx);              // DMA 的 DPC（ISR 排队）
    KeInitializeDpc(&ctx->PinNotifyDpc, HrxPinNotifyDpc, ctx);         // 代号变化通知引脚的 DPC（信号线程排队）
    KeInitializeEvent(&ctx->DmaFrameReady, SynchronizationEvent, FALSE);
    KeInitializeEvent(&ctx->DmaStopDone, SynchronizationEvent, FALSE);
    HrxPinKickStateInit(&ctx->KickState);
    KeInitializeEvent(&ctx->PinKickEvent, SynchronizationEvent, FALSE);
    KeInitializeEvent(&ctx->PinKickExitEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&ctx->PinKickDoneEvent, NotificationEvent, TRUE);
    // 格式转换的工作线程池（hrx_pin.c）：退出事件一次建好；每个工作线程的两个事件在建立该
    // 线程之前初始化。线程建立之前按单线程转换。
    KeInitializeEvent(&ctx->ConvExitEvent, NotificationEvent, FALSE);
    ctx->ConvBands = 1u;
    ctx->ConvBandsSwitch = HRX_CONV_BANDS_DEFAULT;
    // 设备接口缓存更新的锁、定时器、DPC 与工作项（hrx_filter.c）：设备上下文一建立就初始化，
    // 释放上下文时（HrxDeviceRelease）总能停定时器、等工作项。
    HrxFilterCacheInit(ctx);
    Device->Context = ctx;
    status = HrxLogAttachDevice(Device->FunctionalDeviceObject);
    if (!NT_SUCCESS(status)) {
        // Add 返回失败时 AVStream 的 AddDevice 随之失败（ext-src/windows-driver-docs-ddi/wdk-ddi-src/
        // content/ks/nc-ks-pfnksdevicecreate.md 的返回值一节），之后不会再调本驱动的移除回调，
        // 设备上下文与缓存更新的工作项在这里收回：此时还没有过滤器实例，检查定时器没有开、
        // 工作项没有排队，HrxFilterCacheRelease 不等待即释放工作项并返回 1（返回 0 时按它的
        // 约定保留上下文）。
        HrxLogLine(HRX_LOG_ERROR, "add device: log work item -> 0x%08X; the device context %p is released",
                   status, (PVOID)ctx);
        Device->Context = NULL;
        if (HrxFilterCacheRelease(ctx) != 0) {
            ExFreePoolWithTag(ctx, HRX_POOL_TAG);
        }
        return status;
    }
    HrxLogLine(HRX_LOG_INFO, "add device done");
    return STATUS_SUCCESS;
}

// 把转换后资源表摊平成纯函数的输入数组（hrx_calc.h 的 HRX_RESOURCE_DESC），保持原顺序。
// 内存描述符取起点与长度，中断描述符取向量与标志，其余只带类型（解析按未知忽略）。
// 描述符数超过 OutMax 时截断返回；截断后按缺失的描述符解析，可能失败或退为 5V 轮询，不会越界。
static ULONG HrxGatherResources(PCM_RESOURCE_LIST List, HRX_RESOURCE_DESC *Out, ULONG OutMax)
{
    ULONG full;
    ULONG k;
    ULONG count = 0;

    if (List == NULL) {
        return 0;
    }
    for (full = 0; full < List->Count; full++) {
        PCM_FULL_RESOURCE_DESCRIPTOR f = &List->List[full];
        for (k = 0; k < f->PartialResourceList.Count; k++) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &f->PartialResourceList.PartialDescriptors[k];
            if (count >= OutMax) {
                return count;
            }
            Out[count].Type = d->Type;
            Out[count].Start = 0;
            Out[count].Length = 0;
            Out[count].Vector = 0;
            Out[count].Flags = 0;
            if (d->Type == CmResourceTypeMemory) {
                Out[count].Start = d->u.Memory.Start.QuadPart;
                Out[count].Length = d->u.Memory.Length;
            } else if (d->Type == CmResourceTypeInterrupt) {
                Out[count].Vector = d->u.Interrupt.Vector;
                Out[count].Flags = d->Flags;
            }
            count++;
        }
    }
    return count;
}

// 资源解析状态的一句英文说明（日志用；与 hrx_calc.h 的 HRX_RES_* 一一对应）。
static PCSTR HrxResourceStatusText(uint32_t Status)
{
    switch (Status) {
    case HRX_RES_OK:
        return "ok";
    case HRX_RES_NO_SECOND_INTERRUPT:
        return "no second interrupt, 5V by polling";
    case HRX_RES_SECOND_INTERRUPT_NOT_SECONDARY:
        return "second interrupt without CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT, 5V by polling";
    case HRX_RES_MEMORY_NOT_ONE:
        return "memory descriptor count is not 1";
    case HRX_RES_MEMORY_BAD_BASE:
        return "memory start is not 0xFDEE0000";
    case HRX_RES_MEMORY_BAD_LENGTH:
        return "memory length is below 0x6000";
    case HRX_RES_NO_INTERRUPT:
        return "no interrupt";
    default:
        return "unknown status";
    }
}

// 映射 8 块（设计"资源与映射"的自映射块表）：只建立地址，不访问。
// 接收控制器的基址与长度取自资源解析，其余七块基址固定（hrx_calc.h 的 HrxBlockDesc）。
// 某块映射失败时写 W 行（块名、物理地址、长度）并继续，设备仍启动；
// 该块在映射表中 Virtual 保持 NULL，依赖它的功能之后返回 STATUS_DEVICE_NOT_READY。
// PASSIVE_LEVEL 调用（Start）。
static VOID HrxMapBlocks(PHRX_DEVICE Ctx, const HRX_RESOURCE_PARSE *Parse)
{
    ULONG i;
    ULONG ok = 0;

    PAGED_CODE();
    for (i = 0; i < HRX_BLOCK_COUNT; i++) {
        const HRX_BLOCK_DESC *desc = &HrxBlockDesc[i];
        uint64_t base = desc->Base;
        uint32_t length = desc->Length;
        PHYSICAL_ADDRESS physical;
        PVOID mapped;

        if (i == HRX_BLOCK_CONTROLLER) {
            base = Parse->WindowBase;      // 接收控制器：基址与长度取自资源解析
            length = Parse->WindowLength;
        }
        Ctx->Blocks[i].Name = desc->Name;
        Ctx->Blocks[i].PhysicalBase = base;
        Ctx->Blocks[i].Length = length;
        if (Ctx->Blocks[i].Virtual != NULL) {
            ok++;                          // 已映射：资源重评估的再次启动不重复映射
            continue;
        }
        physical.QuadPart = (LONGLONG)base;
        mapped = MmMapIoSpaceEx(physical, length, PAGE_READWRITE | PAGE_NOCACHE);
        Ctx->Blocks[i].Virtual = mapped;
        if (mapped == NULL) {
            HrxLogLine(HRX_LOG_WARNING, "map: %s at 0x%I64X+0x%X failed", desc->Name, base, length);
        } else {
            ok++;
        }
    }
    HrxLogLine(HRX_LOG_INFO, "map: %u of %u blocks mapped", ok, (ULONG)HRX_BLOCK_COUNT);
}

// 解除全部块映射（Stop 与 Remove 共用；重复调用安全）。
// PASSIVE_LEVEL 调用；MmUnmapIoSpace 允许到 DISPATCH_LEVEL，这里只在更低级别调用。
static VOID HrxUnmapBlocks(PHRX_DEVICE Ctx)
{
    ULONG i;
    ULONG unmapped = 0;

    PAGED_CODE();
    for (i = 0; i < HRX_BLOCK_COUNT; i++) {
        if (Ctx->Blocks[i].Virtual != NULL) {
            MmUnmapIoSpace(Ctx->Blocks[i].Virtual, Ctx->Blocks[i].Length);
            Ctx->Blocks[i].Virtual = NULL;
            unmapped++;
        }
    }
    HrxLogLine(HRX_LOG_INFO, "unmap: %u of %u blocks released", unmapped, (ULONG)HRX_BLOCK_COUNT);
}

// ---- 5V 的 GPIO 中断（[HRX-CAP-CTRL] 的"5V 检测"：变化通知） ----

// 5V 检测脚的配置：复用为 GPIO、上下拉改为不上拉不下拉（[HRX-CAP-CTRL] 的"5V 检测"）。
// 开发板上检测电路经 100 kΩ 把脚上拉到 1.8 V，没有 5V 时靠这个上拉保持高电平；SoC 复位缺省是
// 下拉（原理图第 13 页的脚名 `GPIO2_B7_d`），内部下拉与外部上拉分压后脚一直读低，插拔也
// 不产生中断。主线设备树为这个脚设的是 `RK_FUNC_GPIO` 与 `pcfg_pull_none`，由 pinctrl 在
// 驱动探测时生效；Windows 下没有 pinctrl，`rk3xgpio` 也不实现引脚配置，所以由本驱动在
// 启动设备时写。IOC 在常开的域里，不依赖接收控制器上电，这两笔写在"能否上电"之前是安全的
// （它们不改动 CRU 与接收控制器）。写后回读核对；不符或窗口未映射时写一行原因，5V 的电平与
// 中断可能因此不可用，设备正常启动。PASSIVE_LEVEL 调用，可重复调用（写入值固定）。
static VOID HrxFiveVPinSetup(PHRX_DEVICE Ctx)
{
    const HRX_REG_BLOCK *ioc = &Ctx->Blocks[HRX_BLOCK_BUS_IOC];
    HRX_FIVEV_PIN_PLAN plan;
    uint32_t i;

    PAGED_CODE();
    if (ioc->Virtual == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "fivev: pin ioc window",
                         "fivev: ioc window not mapped, 5V detection pin left as the firmware set it"
                         " (BUS_IOC 0x04C and VCCIO3_5_IOC 0x124 not written)");
        return;
    }
    HrxBuildFiveVPinPlan(&plan);
    for (i = 0; i < plan.Count; i++) {
        const HRX_FIVEV_PIN_OP *op = &plan.Op[i];
        volatile uint32_t *reg = (volatile uint32_t *)((PUCHAR)ioc->Virtual + op->Offset);
        uint32_t before = *reg;
        uint32_t after;
        uint32_t field;

        *reg = op->Write;
        after = *reg;
        field = after & op->Mask;
        HrxLogLine(HRX_LOG_INFO, "fivev: pin setup: %s 0x%08X -> 0x%08X (bits 0x%X want 0x%X)",
                   op->Name, before, after, field, op->Value);
        if (field != op->Value) {
            HrxLogLine(HRX_LOG_ERROR,
                       "fivev: pin setup readback mismatch at %s: want bits 0x%X, read 0x%X"
                       " (register 0x%08X); 5V level and the GPIO interrupt may not work",
                       op->Name, op->Value, field, after);
        }
    }
}

// ISR：仅计数一次变化并排 DPC。不访问接收控制器，不取锁（设计"并发与加锁"）；中断的
// 应答由提供中断的 GPIO 控制器驱动完成。
static BOOLEAN HrxFiveVIsr(PKINTERRUPT Interrupt, PVOID ServiceContext)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)ServiceContext;

    UNREFERENCED_PARAMETER(Interrupt);
    InterlockedIncrement(&ctx->FiveVIrqCount);
    KeInsertQueueDpc(&ctx->FiveVDpc, NULL, NULL);
    return TRUE;
}

// DPC：计数、置 5V 变化事件（信号线程醒来去抖），并在第一次写一行日志——同一事件只写
// 第一次（第一次变化即证明连接可用），其后只计数。
static VOID HrxFiveVDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)DeferredContext;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);
    if (InterlockedIncrement(&ctx->FiveVChangeCount) == 1 && !ctx->FiveVDpcLogged) {
        ctx->FiveVDpcLogged = 1;
        HrxLogLine(HRX_LOG_INFO, "fivev: gpio change interrupt works (count 1)");
    }
    // 唤醒信号线程：事件是自动复位的，线程醒来后 10 ms 再去抖（[HRX-CAP-CTRL] 的"5V 检测"）。
    KeSetEvent(&ctx->SigFiveVEvent, IO_NO_INCREMENT, FALSE);
}

// 按摊平后的下标取中断描述符的连接参数（与 HrxGatherResources 的摊平顺序一致）：
// 向量、IRQL 与处理器掩码（翻译后的值）、触发模式（标志的 LATCHED 位）与共享Disposition。
static BOOLEAN HrxFiveVGetParams(PCM_RESOURCE_LIST List, ULONG Index, ULONG *Vector, KIRQL *Irql,
                                 KAFFINITY *Affinity, KINTERRUPT_MODE *Mode, BOOLEAN *Shared)
{
    ULONG flat = 0;
    ULONG full;
    ULONG k;

    if (List == NULL) {
        return FALSE;
    }
    for (full = 0; full < List->Count; full++) {
        PCM_FULL_RESOURCE_DESCRIPTOR f = &List->List[full];
        for (k = 0; k < f->PartialResourceList.Count; k++, flat++) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &f->PartialResourceList.PartialDescriptors[k];
            if (flat == Index) {
                if (d->Type != CmResourceTypeInterrupt) {
                    return FALSE;
                }
                *Vector = d->u.Interrupt.Vector;
                *Irql = (KIRQL)d->u.Interrupt.Level;   // 翻译后的 Level 是 ULONG，KIRQL 同宽
                *Affinity = d->u.Interrupt.Affinity;
                *Mode = (d->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive;
                *Shared = (d->ShareDisposition == CmResourceShareShared) ? TRUE : FALSE;
                return TRUE;
            }
        }
    }
    return FALSE;
}

// 连接 5V 的 GPIO 中断（Start 调用；重复启动时已连接则跳过）。有第二个中断资源但连接
// 失败时写原因（NTSTATUS），5V 改为轮询，设备仍启动（[HRX-CAP-CTRL] "5V 检测"）。
// PASSIVE_LEVEL 调用。
static VOID HrxFiveVConnect(PHRX_DEVICE Ctx, PKSDEVICE Device, PCM_RESOURCE_LIST Translated)
{
    ULONG vector;
    KIRQL irql;
    KAFFINITY affinity;
    KINTERRUPT_MODE mode;
    BOOLEAN shared;
    IO_CONNECT_INTERRUPT_PARAMETERS p;
    NTSTATUS status;

    PAGED_CODE();
    if (Ctx->Resource.FiveVIndex < 0 || Ctx->FiveVConnected) {
        return;   // 没有第二个中断（资源解析时已写说明），或资源重评估的再次启动已连接
    }
    if (!HrxFiveVGetParams(Translated, (ULONG)Ctx->Resource.FiveVIndex, &vector, &irql,
                           &affinity, &mode, &shared)) {
        HrxLogLine(HRX_LOG_WARNING,
                   "fivev: interrupt descriptor %d not found in the translated list, 5V by polling",
                   Ctx->Resource.FiveVIndex);
        return;
    }
    // CONNECT_FULLY_SPECIFIED：内核在连接成功前持设备中断锁，无需再同步（PnP 在 PASSIVE
    // 调 Start）。Rk3588 的 8 个核都在组 0，翻译后的处理器掩码直接可用。
    RtlZeroMemory(&p, sizeof(p));
    p.Version = CONNECT_FULLY_SPECIFIED;
    p.FullySpecified.PhysicalDeviceObject = Device->PhysicalDeviceObject;
    p.FullySpecified.InterruptObject = &Ctx->FiveVInterrupt;
    p.FullySpecified.ServiceRoutine = HrxFiveVIsr;
    p.FullySpecified.ServiceContext = Ctx;
    p.FullySpecified.SpinLock = NULL;
    p.FullySpecified.SynchronizeIrql = irql;
    p.FullySpecified.FloatingSave = FALSE;
    p.FullySpecified.ShareVector = shared;
    p.FullySpecified.Vector = vector;
    p.FullySpecified.Irql = irql;
    p.FullySpecified.InterruptMode = mode;
    p.FullySpecified.ProcessorEnableMask = affinity;
    p.FullySpecified.Group = 0;
    status = IoConnectInterruptEx(&p);
    if (NT_SUCCESS(status)) {
        Ctx->FiveVConnected = 1;
        HrxLogLine(HRX_LOG_INFO, "fivev: gpio change interrupt connected (vector %u, irql %u, mode %s)",
                   vector, (ULONG)irql, (mode == Latched) ? "edge" : "level");
    } else {
        Ctx->FiveVInterrupt = NULL;
        HrxLogLine(HRX_LOG_WARNING,
                   "fivev: IoConnectInterruptEx failed (status 0x%08X, vector %u), 5V by polling",
                   status, vector);
    }
}

// 断开 5V 的 GPIO 中断（Stop 与 Remove 调用，先于解除映射；重复调用安全）。PASSIVE_LEVEL。
static VOID HrxFiveVDisconnect(PHRX_DEVICE Ctx)
{
    PAGED_CODE();
    if (Ctx->FiveVConnected) {
        IoDisconnectInterrupt(Ctx->FiveVInterrupt);
        // 断开之前 ISR 排进队列的 DPC 可能还未执行完，它用设备上下文：等它执行完再往下走
        // （移除设备随后释放上下文）。
        KeFlushQueuedDpcs();
        Ctx->FiveVInterrupt = NULL;
        Ctx->FiveVConnected = 0;
        HrxLogLine(HRX_LOG_INFO, "fivev: gpio change interrupt disconnected");
    }
}

// 连接 dma 中断（Start 调用；重复启动时已连接则跳过）。写法照 HrxFiveVConnect，取第一个中断
// 资源（Ctx->Resource.DmaIndex，资源解析给出）。连接失败写原因，设备正常启动，此后帧 DMA 的
// "开始"返回 STATUS_DEVICE_NOT_READY（[HRX-CAP-FDMA] 的"中断与 DPC"）。ISR（hrx_dma.c 的
// HrxDmaIsr）有"已武装"守卫：连接之后、打开 DMA_CONFIG4 之前不读接收控制器的寄存器。
// PASSIVE_LEVEL 调用。
static VOID HrxDmaConnect(PHRX_DEVICE Ctx, PKSDEVICE Device, PCM_RESOURCE_LIST Translated)
{
    ULONG vector;
    KIRQL irql;
    KAFFINITY affinity;
    KINTERRUPT_MODE mode;
    BOOLEAN shared;
    IO_CONNECT_INTERRUPT_PARAMETERS p;
    NTSTATUS status;

    PAGED_CODE();
    if (Ctx->Resource.DmaIndex < 0 || Ctx->DmaConnected) {
        return;   // 没有第一个中断资源（资源解析已失败，Start 不会走到这里），或再次启动已连接
    }
    if (!HrxFiveVGetParams(Translated, (ULONG)Ctx->Resource.DmaIndex, &vector, &irql,
                           &affinity, &mode, &shared)) {
        HrxLogLine(HRX_LOG_WARNING,
                   "dma: interrupt descriptor %d not found in the translated list, frame DMA stays unavailable",
                   Ctx->Resource.DmaIndex);
        return;
    }
    // CONNECT_FULLY_SPECIFIED：内核在连接成功前持设备中断锁，无需再同步（PnP 在 PASSIVE
    // 调 Start）。与 5V 的中断同一写法（电平、高有效、独占，SynchronizeIrql 取翻译后的值）。
    RtlZeroMemory(&p, sizeof(p));
    p.Version = CONNECT_FULLY_SPECIFIED;
    p.FullySpecified.PhysicalDeviceObject = Device->PhysicalDeviceObject;
    p.FullySpecified.InterruptObject = &Ctx->DmaInterrupt;
    p.FullySpecified.ServiceRoutine = HrxDmaIsr;
    p.FullySpecified.ServiceContext = Ctx;
    p.FullySpecified.SpinLock = NULL;
    p.FullySpecified.SynchronizeIrql = irql;
    p.FullySpecified.FloatingSave = FALSE;
    p.FullySpecified.ShareVector = shared;
    p.FullySpecified.Vector = vector;
    p.FullySpecified.Irql = irql;
    p.FullySpecified.InterruptMode = mode;
    p.FullySpecified.ProcessorEnableMask = affinity;
    p.FullySpecified.Group = 0;
    status = IoConnectInterruptEx(&p);
    if (NT_SUCCESS(status)) {
        Ctx->DmaConnected = 1;
        HrxLogLine(HRX_LOG_INFO, "dma: interrupt connected (vector %u, irql %u, mode %s)",
                   vector, (ULONG)irql, (mode == Latched) ? "edge" : "level");
    } else {
        Ctx->DmaInterrupt = NULL;
        HrxLogLine(HRX_LOG_WARNING,
                   "dma: IoConnectInterruptEx failed (status 0x%08X, vector %u), frame DMA stays unavailable",
                   status, vector);
    }
}

// 断开 dma 中断（Stop 与 Remove 调用，先于释放缓冲与解除映射；D3 保留映射，不断开；
// 重复调用安全）。PASSIVE_LEVEL。
static VOID HrxDmaDisconnect(PHRX_DEVICE Ctx)
{
    PAGED_CODE();
    if (Ctx->DmaConnected) {
        if (Ctx->DmaArmed != 0) {
            // HrxDmaStop 取不到闸时 DMA 还开着（正常流程到不了这里）。控制器仍上电（CtrlState
            // 为 IDLE）时在中断同步下强制关一次（HrxDmaForceClose，同 DPC 错误停止的寄存器写；
            // 不持单飞闸——闸正被别的请求占着，这正是 DMA 没能正常关闭的原因），之后缓冲可以
            // 释放。控制器已下电或状态未知（OFF/FAILED，收尾的下电已执行）时不能写它的寄存器
            // （整机停止响应）：硬件随断电停止写缓冲，寄存器不写，缓冲与适配器随设备上下文
            // 保留（DmaOpen 保持 1，HrxDmaAdapterRelease 跳过），HrxDeviceRelease 补释放。
            if (Ctx->CtrlState == HRX_CTRL_STATE_IDLE) {
                HrxDmaForceClose(Ctx);
                HrxLogLine(HRX_LOG_WARNING,
                           "dma: disconnect with the DMA still armed (the gate was busy at stop);"
                           " dma force closed under interrupt sync, buffers can be released");
            } else {
                HrxLogLine(HRX_LOG_ERROR,
                           "dma: disconnect with the DMA still armed after power off (control state %u);"
                           " registers not written, the buffers and adapter are kept with the device context",
                           Ctx->CtrlState);
            }
        }
        IoDisconnectInterrupt(Ctx->DmaInterrupt);
        // 断开之前 ISR 排进队列的 DPC 可能还未执行完，它用设备上下文与缓冲：等它执行完再往下走。
        KeFlushQueuedDpcs();
        Ctx->DmaInterrupt = NULL;
        Ctx->DmaConnected = 0;
        HrxLogLine(HRX_LOG_INFO, "dma: interrupt disconnected");
    }
}

// =====================================================================================================================
// 注册表开关（[HRX-CAP] 的"开关"）与开关为 1 时的上电与收尾
// （[HRX-CAP-CTRL] 的"HRX-CAP-CTRL-PWR 上电与下电"的"调用者"一节）
// =====================================================================================================================

// 参数键：服务键下的 Parameters 子键，按驱动包隔离的规定用 IoOpenDriverRegistryKey 的
// DriverRegKeyParameters 打开 [参考: ext-src/ms-wdd-dch/develop_driver-isolation.md:95-125]
// [SDK: km/wdm.h 的 IoOpenDriverRegistryKey]；驱动对象取自功能设备对象。没有隔离的驱动包里这就是
// HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters。路径只写进日志。
#define HRX_REG_PARAMETERS_PATH L"Services\\rk3588hdmirx\\Parameters"
#define HRX_SWITCH_ENABLE  L"HdmiRxEnable"
#define HRX_SWITCH_PROFILE L"EdidProfile"
#define HRX_SWITCH_BANDS   L"ConvBands"

// 收尾时等单飞闸空闲的上限（毫秒）：另一个诊断请求正在运行时等它结束。
#define HRX_GATE_WAIT_MS 2000u

// 关机通知里等 PathMutex 的上限（毫秒）。等信号线程退出与收尾时等单飞闸的上限在 hrx_calc.h
// （HRX_TEARDOWN_THREAD_WAIT_MS、HRX_TEARDOWN_GATE_WAIT_MS），五条收尾路径共用。
#define HRX_SHUTDOWN_WAIT_MS 2000u

// 打开参数键（只读）。失败时返回状态，由调用方写一行原因（对象与状态码）。
// PASSIVE_LEVEL 调用（IoOpenDriverRegistryKey 的要求）。
static NTSTATUS HrxOpenParameters(PHRX_DEVICE Ctx, HANDLE *Key)
{
    return IoOpenDriverRegistryKey(Ctx->DeviceObject->DriverObject, DriverRegKeyParameters,
                                   KEY_QUERY_VALUE, 0, Key);
}

// 读一个 REG_DWORD 开关。返回 1 = 读出（*Value 是它的值），0 = 读不到或类型不对
// （*Value 保持调用方的缺省值 Default）。两种情况都写一行原因（开关名与状态码，或类型与长度），
// 只有 Optional 为 1 且值不存在（STATUS_OBJECT_NAME_NOT_FOUND）时不写：可选开关不设是常态。
static int HrxReadSwitchDword(HANDLE Key, PCWSTR Name, uint32_t Default, int Optional, uint32_t *Value)
{
    UCHAR buf[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    UNICODE_STRING name;
    ULONG len = 0;
    NTSTATUS status;

    RtlInitUnicodeString(&name, Name);
    status = ZwQueryValueKey(Key, &name, KeyValuePartialInformation, info, sizeof(buf), &len);
    if (!NT_SUCCESS(status)) {
        if (Optional == 0 || status != STATUS_OBJECT_NAME_NOT_FOUND) {
            HrxLogLine(HRX_LOG_WARNING, "switches: %S not read (status 0x%08X), use %u",
                       Name, status, Default);
        }
        return 0;
    }
    if (info->Type != REG_DWORD || info->DataLength != sizeof(ULONG)) {
        HrxLogLine(HRX_LOG_WARNING, "switches: %S is not a REG_DWORD (type %u, %u bytes), use %u",
                   Name, (ULONG)info->Type, (ULONG)info->DataLength, Default);
        return 0;
    }
    RtlCopyMemory(Value, info->Data, sizeof(ULONG));
    return 1;
}

// 读三个开关（[HRX-CAP] 的"开关"；ConvBands 见 [HRX-CAP-AVS] 的"开关"）：
// 启动设备时读一次（停用再启用设备即重新读，不必重启整板），结果存进设备上下文，诊断属性 STATE
// 回填前两个。HdmiRxEnable 缺省 1：值没设、参数键打不开或类型不对时开启，读到 0 才关闭，其余取值
// 按 1（hrx_calc.h 的 HrxSwitchEnableValue）。EdidProfile 缺省 0、取值不在 0、1 时按 0；ConvBands
// 缺省 2、取值不在 1～4 时按 2。没设是常态，不写原因；打不开、类型不对与取值无效都写出开关名、
// 读到的值或状态码与改用的值。
static VOID HrxReadSwitches(PHRX_DEVICE Ctx)
{
    HANDLE key = NULL;
    NTSTATUS status;
    uint32_t enable = HRX_SWITCH_ENABLE_DEFAULT;
    uint32_t profile = 0u;
    uint32_t bands = HRX_CONV_BANDS_DEFAULT;
    uint32_t bandsInvalid = 0u;
    uint32_t enableInvalid = 0u;
    int readEnable;
    int readProfile;
    int readBands;

    status = HrxOpenParameters(Ctx, &key);
    if (!NT_SUCCESS(status)) {
        // 服务键下没有 Parameters 子键时打开失败（STATUS_OBJECT_NAME_NOT_FOUND）：这也是没设开关的常态。
        if (status != STATUS_OBJECT_NAME_NOT_FOUND) {
            HrxLogLine(HRX_LOG_WARNING,
                       "switches: %S not opened (status 0x%08X), HdmiRxEnable = %u, EdidProfile = 0"
                       " and ConvBands = %u", HRX_REG_PARAMETERS_PATH, status, HRX_SWITCH_ENABLE_DEFAULT,
                       HRX_CONV_BANDS_DEFAULT);
        }
        Ctx->SwitchesRead = 0u;
        Ctx->HdmiRxEnable = HRX_SWITCH_ENABLE_DEFAULT;
        Ctx->EdidProfile = 0u;
        Ctx->ConvBandsSwitch = HRX_CONV_BANDS_DEFAULT;
        HrxLogLine(HRX_LOG_INFO, "switches: HdmiRxEnable = %u (default), EdidProfile = 0, ConvBands = %u"
                   " (no %S key)", Ctx->HdmiRxEnable, Ctx->ConvBandsSwitch, HRX_REG_PARAMETERS_PATH);
        return;
    }
    readEnable = HrxReadSwitchDword(key, HRX_SWITCH_ENABLE, HRX_SWITCH_ENABLE_DEFAULT, 1, &enable);
    readProfile = HrxReadSwitchDword(key, HRX_SWITCH_PROFILE, 0u, 1, &profile);
    readBands = HrxReadSwitchDword(key, HRX_SWITCH_BANDS, HRX_CONV_BANDS_DEFAULT, 1, &bands);
    ZwClose(key);
    // 只校验取值范围（大核个数在建立工作线程时才计入），因此大核个数按上限传入。
    Ctx->ConvBandsSwitch = HrxConvBandCount(bands, HRX_CONV_BANDS_MAX, &bandsInvalid);
    if (readBands != 0 && bandsInvalid != 0u) {
        HrxLogLine(HRX_LOG_WARNING, "switches: %S = %u, want 1..%u, use %u",
                   HRX_SWITCH_BANDS, bands, HRX_CONV_BANDS_MAX, Ctx->ConvBandsSwitch);
    }
    Ctx->HdmiRxEnable = HrxSwitchEnableValue((readEnable != 0) ? 1u : 0u, enable, &enableInvalid);
    if (enableInvalid != 0u) {
        HrxLogLine(HRX_LOG_WARNING, "switches: %S = %u, want 0 (off) or 1 (on), use %u",
                   HRX_SWITCH_ENABLE, enable, Ctx->HdmiRxEnable);
    }
    if (readProfile != 0 && profile > 1u) {
        HrxLogLine(HRX_LOG_WARNING, "switches: %S = %u, want 0 or 1, use 0", HRX_SWITCH_PROFILE, profile);
    }
    Ctx->SwitchesRead = 1u;
    Ctx->EdidProfile = HrxSwitchValue(profile);
    HrxLogLine(HRX_LOG_INFO, "switches: HdmiRxEnable = %u%s, EdidProfile = %u, ConvBands = %u%s",
               Ctx->HdmiRxEnable, (readEnable != 0) ? "" : " (default)", Ctx->EdidProfile,
               Ctx->ConvBandsSwitch, (readBands != 0) ? "" : " (not set)");
}

// 每次 bring-up（启动设备与回到 D0）重读 EdidProfile：Start 里的 HrxReadSwitches 只读一次，
// 之后停用再启用才刷新；写 EDID 用的是这次 bring-up 的值，因此回到 D0 时按注册表当前值重读。
// 只刷新 EdidProfile，不改 HdmiRxEnable（开关决定有没有信号线程，运行中不能变）。
// 参数键打不开时保留上次的值；读到 0、1 以外的值按 0 并写一行。PASSIVE_LEVEL（IoOpenDriverRegistryKey）。
static VOID HrxRefreshEdidProfile(PHRX_DEVICE Ctx)
{
    HANDLE key = NULL;
    NTSTATUS status;
    uint32_t profile = 0u;
    uint32_t old;
    uint32_t now;
    int read;
    KIRQL irql;

    PAGED_CODE();
    status = HrxOpenParameters(Ctx, &key);
    if (!NT_SUCCESS(status)) {
        return;
    }
    read = HrxReadSwitchDword(key, HRX_SWITCH_PROFILE, 0u, 1, &profile);
    ZwClose(key);
    if (read != 0 && profile > 1u) {
        HrxLogLine(HRX_LOG_WARNING,
                   "switches: %S = %u re-read at bring-up, want 0 or 1, use 0", HRX_SWITCH_PROFILE, profile);
        profile = 0u;
    }
    KeAcquireSpinLock(&Ctx->CtlLock, &irql);
    old = Ctx->EdidProfile;
    now = (read != 0) ? HrxSwitchValue(profile) : old;
    Ctx->EdidProfile = now;
    KeReleaseSpinLock(&Ctx->CtlLock, irql);
    if (read != 0 && now != old) {
        HrxLogLine(HRX_LOG_INFO, "switches: EdidProfile re-read at bring-up = %u (was %u)", now, old);
    }
}

// 取单飞闸：闸被占时等它空闲，最多等 WaitMs 毫秒（按中断时间算，不受延时粒度影响）。
// 返回 1 = 取到，0 = 超时。持闸期间的硬件访问与等待不持 CtlLock，锁只用于共享字段的赋值
// 与拷出（见 hrx.h 的 HrxPowerOn 注释）。
static int HrxTakeGate(ULONG WaitMs)
{
    ULONGLONG deadline = KeQueryInterruptTime() + (ULONGLONG)WaitMs * 10000ull;
    LARGE_INTEGER wait;

    wait.QuadPart = -10000LL;                              // 1 ms
    while (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
        if (KeQueryInterruptTime() >= deadline) {
            return 0;
        }
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
    }
    return 1;
}

// 上电与写 EDID（[HRX-CAP-CTRL] 的"调用者"与"启动到就绪"）：信号线程在进入主循环之前调用。
// 启动设备与回到 D0 的派遣只建线程（HrxSignalPathStartLocked），这两段寄存器序列（上电 21 步、
// 写 EDID 十项，每步之前同步落盘）在本线程上做，PnP 的派遣不等它们。
// 单飞闸：与诊断操作互斥（hrx.h 的 HrxDiagPowerInFlight）。闸被占时每 1 ms 再试，最多
// HRX_GATE_WAIT_MS，等待期间收到退出请求就放弃。上电失败按恢复表下电回到 OFF；写 EDID 失败同样
// 下电；上电之后、写 EDID 之前收到退出请求时不再写，控制器留给收尾序列下电（收尾等线程退出之后
// 按 CtrlState 决定）。返回 1 = 已上电并写好 EDID。
int HrxSignalBringUp(PHRX_DEVICE Ctx)
{
    HRX_SNAPSHOT snap;
    HRX_STEP_RESULT fail;
    uint32_t badOffset = 0u;
    ULONGLONG t0 = KeQueryInterruptTime();
    ULONGLONG tPower;
    ULONGLONG deadline;
    LARGE_INTEGER wait;
    KIRQL oldIrql;
    NTSTATUS status;
    int ok = 0;

    PAGED_CODE();
    // EdidProfile 运行时生效：每次 bring-up 重读注册表，本函数随后写的 EDID 用这一次读到的值；
    // HrxModeTableBuild 在过滤器实例创建时读 Ctx->EdidProfile 的当前值。
    HrxRefreshEdidProfile(Ctx);
    deadline = t0 + (ULONGLONG)HRX_GATE_WAIT_MS * 10000ull;
    wait.QuadPart = -10000LL;                              // 1 ms
    while (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
        if (InterlockedCompareExchange(&Ctx->SignalExitRequested, 0, 0) != 0) {
            HrxLogLine(HRX_LOG_INFO, "signal: bring-up: exit requested while waiting for the single-flight gate;"
                       " the controller stays off");
            goto Out;
        }
        if (KeQueryInterruptTime() >= deadline) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "signal path: start in flight",
                             "signal: bring-up: another power/probe request still holds the single-flight gate"
                             " after %u ms; the controller stays off and the state machine does not run",
                             HRX_GATE_WAIT_MS);
            goto Out;
        }
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
    }

    status = HrxPowerOn(Ctx, &fail);
    tPower = KeQueryInterruptTime();
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_ERROR,
                   "signal: bring-up: power on failed (status 0x%08X, failed step %u), returning to OFF",
                   status, fail.FailedNum);
        // 回到 OFF：上电的恢复干净时状态已是 OFF；恢复失败时状态是 FAILED，再恢复一次。
        // 下电本身失败时写一行：状态停在 FAILED，不会回到 OFF（句式同收尾侧）。
        status = HrxPowerOff(Ctx, &fail);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_ERROR, "signal: bring-up: power off failed (status 0x%08X, failed step %u)",
                       status, fail.FailedNum);
        }
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
        goto Out;
    }
    if (InterlockedCompareExchange(&Ctx->SignalExitRequested, 0, 0) != 0) {
        // 收尾已开始：不再写 EDID。控制器已上电，收尾序列在线程退出之后按 CtrlState 撤销 HPD 并下电。
        HrxLogLine(HRX_LOG_INFO, "signal: bring-up: exit requested after power on; the EDID is not written,"
                   " the stop sequence powers the controller off");
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
        goto Out;
    }
    HrxHwSnapshot(Ctx, &snap);                     // 守卫（含"能否访问"）在 HrxHwEdidWrite 内
    status = HrxHwEdidWrite(Ctx, &snap, Ctx->EdidProfile, &badOffset);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_ERROR,
                   "signal: bring-up: EDID write failed (profile %u, status 0x%08X, first bad offset %u),"
                   " powering off",
                   Ctx->EdidProfile, status, badOffset);
        status = HrxPowerOff(Ctx, &fail);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_ERROR, "signal: bring-up: power off failed (status 0x%08X, failed step %u)",
                       status, fail.FailedNum);
        }
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
        goto Out;
    }
    // EDID 已写入并核对一致：记下"已写入"与档位（"HPD"的表：置位的前提是已写入并核对过）。
    KeAcquireSpinLock(&Ctx->CtlLock, &oldIrql);
    Ctx->EdidWritten = 1u;
    Ctx->EdidActiveProfile = Ctx->EdidProfile;
    Ctx->EdidActiveVariant = HRX_EDID_VARIANT_DEFAULT;   // 设备重启回到 EdidProfile
    KeReleaseSpinLock(&Ctx->CtlLock, oldIrql);
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
    Ctx->BringUpDoneTime = KeQueryInterruptTime();
    HrxLogLine(HRX_LOG_INFO,
               "signal: bring-up done %llu ms after the start sequence began (power on %llu ms, EDID %llu ms)",
               (ULONG64)((Ctx->BringUpDoneTime - Ctx->PathStartTime) / 10000ull),
               (ULONG64)((tPower - t0) / 10000ull), (ULONG64)((Ctx->BringUpDoneTime - tPower) / 10000ull));
    ok = 1;
Out:
    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    Ctx->BringUpState = (ok != 0) ? HRX_BRINGUP_DONE : HRX_BRINGUP_FAILED;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
    HrxReadyUpdate(Ctx);
    return ok;
}

// 启动序列：启动设备成功之后与回到 D0 时各做一次（[HRX-CAP-CTRL] 的"调用者"）。只做判定与
// 建线程，不访问接收控制器：上电与写 EDID 由线程在进入主循环之前做（HrxSignalBringUp），启动设备
// 与回到 D0 的派遣因此不做长等待。线程建不起来时写原因，控制器保持 OFF，设备正常启动。
static VOID HrxSignalPathStartLocked(PHRX_DEVICE Ctx)
{
    KIRQL oldIrql;
    NTSTATUS status;

    Ctx->PathStartTime = KeQueryInterruptTime();
    Ctx->BringUpDoneTime = 0ull;
    Ctx->FirstLockPending = 1u;
    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    Ctx->BringUpState = HRX_BRINGUP_PENDING;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
    if (Ctx->ShuttingDown != 0u) {
        HrxLogLine(HRX_LOG_INFO,
                   "signal path: the system is shutting down, the controller stays off"
                   " and no signal thread is started");
        return;
    }
    if (Ctx->SigThread != NULL) {
        if (InterlockedCompareExchange(&Ctx->SignalExitRequested, 0, 0) == 0) {
            HrxLogLine(HRX_LOG_INFO, "signal path: the signal thread is already running, nothing to do");
            return;
        }
        // 上一次收尾时线程没有在时限内退出：再查一次。已结束就放掉为挡它留着的闸，正常启动；
        // 还在就不启动（它可能还会访问寄存器，两个线程不能同时管控制器）。
        if (!NT_SUCCESS(HrxSignalStop(Ctx))) {
            HrxLogLine(HRX_LOG_ERROR,
                       "signal path: the previous signal thread has not exited; the controller is left"
                       " as it is and no signal thread is started");
            return;
        }
    }
    if (Ctx->SigFenced != 0u) {
        Ctx->SigFenced = 0u;
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
    }
    if (Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual == NULL) {
        HrxLogLine(HRX_LOG_ERROR,
                   "signal path: the controller window is not mapped, the controller stays off"
                   " and no signal thread is started");
        return;
    }
    // 线程建起来之后先上电、写 EDID（HrxSignalBringUp），再进入状态机；这里不取单飞闸、不访问寄存器。
    status = HrxSignalStart(Ctx);
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_ERROR,
                   "signal path: the signal thread was not started (status 0x%08X); the controller stays off",
                   status);
        KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
        Ctx->BringUpState = HRX_BRINGUP_FAILED;
        KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
        HrxReadyUpdate(Ctx);
        return;
    }
    HrxLogLine(HRX_LOG_INFO, "signal path: start sequence done in %llu ms (the signal thread powers on and"
               " writes the EDID)", (ULONG64)((KeQueryInterruptTime() - Ctx->PathStartTime) / 10000ull));
}

// 收尾序列在停信号线程（HrxSignalStop，有时限）之后的部分：按 hrx_calc.h 的 HrxTeardownPlan
// 撤销 HPD、下电并处置单飞闸（[HRX-CAP-CTRL] 的"调用者"）。ThreadGone 为 1 表示线程已
// 结束或本来没有。
// - 线程已结束：控制器为 OFF 时不取闸、不撤销 HPD、不下电（上电序列没有写过任何字段）；否则
//   取闸（最多 HRX_TEARDOWN_GATE_WAIT_MS），撤销 HPD、下电，做完放闸。
// - 线程还没结束：同样取闸。线程只在持闸时访问寄存器，每次等待之后重新取闸、取不到就结束
//   这一轮，因此闸在收尾方手里时线程不会与撤销 HPD、下电同时访问寄存器；闸此后一直不放
//   （SigFenced），线程结束后由下一次收尾、启动或释放设备上下文时放。闸取不到时（线程或诊断
//   请求卡在一次访问里）不访问硬件，HPD 与电源保持原样。
// Plan 带回计划：调用方据 Unmap 与 FreeContext 处置映射与设备上下文。调用方持 PathMutex。
static VOID HrxSignalPathFinish(PHRX_DEVICE Ctx, uint32_t Path, uint32_t ThreadGone, HRX_TEARDOWN_PLAN *Plan)
{
    HRX_SNAPSHOT snap;
    HRX_STEP_RESULT fail;
    uint32_t gateHeld = Ctx->SigFenced;
    uint32_t ctrlOff;
    NTSTATUS status;

    ctrlOff = (Ctx->CtrlState == HRX_CTRL_STATE_OFF) ? 1u : 0u;
    if (gateHeld == 0u && HrxTeardownNeedGate(ThreadGone, ctrlOff) != 0u) {
        gateHeld = (HrxTakeGate(HRX_TEARDOWN_GATE_WAIT_MS) != 0) ? 1u : 0u;
    }
    // 拿到闸后再看一次状态：等闸期间可能有一个诊断请求上电过。
    ctrlOff = (Ctx->CtrlState == HRX_CTRL_STATE_OFF) ? 1u : 0u;
    HrxTeardownPlan(Path, ThreadGone, gateHeld, ctrlOff, Plan);
    if (ThreadGone == 0u) {
        HrxLogLine(HRX_LOG_ERROR,
                   "signal path: the signal thread has not exited; single-flight gate %s (wait limit %u ms),"
                   " control state %u, HPD revoke and power off %s",
                   (gateHeld != 0u) ? "held and kept until the thread exits" : "still busy",
                   HRX_TEARDOWN_GATE_WAIT_MS, Ctx->CtrlState, (Plan->PowerOff != 0u) ? "go ahead" : "skipped");
    } else if (gateHeld == 0u && ctrlOff == 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "signal path: stop in flight",
                         "signal path: another power/probe request is running, the controller is not powered off");
    }
    if (Plan->PowerOff != 0u) {
        HrxHwSnapshot(Ctx, &snap);                 // 守卫（含"能否访问"）在 HrxHwHpdSet 内
        // 下电之前关音频并置音频无效（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"的时机表末行）；
        // 守卫按这一份快照，不通过时只写一行原因、不写寄存器。
        HrxAudioTeardown(Ctx, &snap);
        status = HrxHwHpdSet(Ctx, &snap, 0u);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_WARNING,
                       "signal path: HPD revoke failed (status 0x%08X), powering off anyway", status);
        }
        status = HrxPowerOff(Ctx, &fail);
        if (!NT_SUCCESS(status)) {
            HrxLogLine(HRX_LOG_ERROR,
                       "signal path: power off failed (status 0x%08X, failed step %u)",
                       status, fail.FailedNum);
        }
    }
    if (Plan->KeepGate != 0u) {
        Ctx->SigFenced = 1u;
    }
    if (Plan->ReleaseGate != 0u) {
        Ctx->SigFenced = 0u;
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
    }
}

// 取 PathMutex（hrx.h）：持有者只有启动序列、收尾序列与关机通知，其中每一处等待都有上限
// （hrx_calc.h 的 HRX_PATH_MUTEX_NOTE_MS 一段），这里不放弃：放弃就会在另一条序列还在运行时
// 上电、下电或释放设备上下文。等了 HRX_PATH_MUTEX_NOTE_MS 还没取到时写一行原因并同步落盘
// （调用方与已等的毫秒数；最后一行停在这里说明持有者卡住），然后接着等，取到时再写一行。
// PASSIVE_LEVEL 调用；KMUTEX 允许同一线程重复获取（启动序列失败时调用收尾序列）。
static VOID HrxPathMutexAcquire(PHRX_DEVICE Ctx, PCSTR Who)
{
    ULONGLONG start = KeQueryInterruptTime();
    LARGE_INTEGER timeout;

    timeout.QuadPart = -(LONGLONG)HRX_PATH_MUTEX_NOTE_MS * 10000LL;
    if (KeWaitForSingleObject(&Ctx->PathMutex, Executive, KernelMode, FALSE, &timeout) != STATUS_TIMEOUT) {
        return;
    }
    HrxLogLine(HRX_LOG_WARNING,
               "%s: the start/stop sequence mutex is still held after %u ms (another start, stop or"
               " shutdown sequence still runs); waiting on", Who, HRX_PATH_MUTEX_NOTE_MS);
    HrxLogPersist();
    (VOID)KeWaitForSingleObject(&Ctx->PathMutex, Executive, KernelMode, FALSE, NULL);
    HrxLogLine(HRX_LOG_WARNING, "%s: the start/stop sequence mutex acquired after %llu ms",
               Who, (ULONG64)((KeQueryInterruptTime() - start) / 10000ull));
}

// 启动与收尾序列的入口：持 PathMutex 执行，PnP、电源回调与关机通知不会同时进入
// （hrx.h 的 PathMutex；取法见 HrxPathMutexAcquire）。PASSIVE_LEVEL 调用。
static VOID HrxSignalPathStart(PHRX_DEVICE Ctx)
{
    HrxPathMutexAcquire(Ctx, "signal path start");
    HrxSignalPathStartLocked(Ctx);
    KeReleaseMutex(&Ctx->PathMutex, FALSE);
}

// 收尾序列：停信号线程（有时限）→ 撤销 HPD → 下电。停止设备、意外移除、移除与进入 D3 走它，
// Path 是 hrx_calc.h 的 HRX_TEARDOWN_*，Plan 带回计划。
static VOID HrxSignalPathStop(PHRX_DEVICE Ctx, uint32_t Path, HRX_TEARDOWN_PLAN *Plan)
{
    uint32_t threadGone;

    HrxPathMutexAcquire(Ctx, "signal path stop");
    threadGone = NT_SUCCESS(HrxSignalStop(Ctx)) ? 1u : 0u;
    HrxSignalPathFinish(Ctx, Path, threadGone, Plan);
    KeReleaseMutex(&Ctx->PathMutex, FALSE);
    // 就绪结论随之改为"信号线程没有运行"（收尾中）；移除时上下文可能已交给线程，只在线程已结束时更新。
    if (threadGone != 0u) {
        HrxReadyUpdate(Ctx);
    }
}

// Start：解析资源、映射寄存器块，然后建过滤器工厂并读一次只读快照
// （设计"生命周期"与"资源与映射"两节、[HRX-CAP-CTRL] 的"快照"一节）。
// 资源不合格时本回调返回 STATUS_DEVICE_CONFIGURATION_ERROR，设备启动失败；
// 某块映射失败只写 W 行并继续，快照把未映射块的项标为"未读"。
// 开关为 1 时只建信号线程（[HRX-CAP-CTRL] 的"调用者"）；上电与写 EDID 由线程入口
// HrxSignalBringUp 做，本回调不等。
// PnP 在 PASSIVE_LEVEL 调用；重复启动（资源重评估）时工厂已在，快照重读一次。
static NTSTATUS HrxStartDevice(PKSDEVICE Device, PIRP Irp,
                               PCM_RESOURCE_LIST TranslatedResourceList,
                               PCM_RESOURCE_LIST UntranslatedResourceList)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Device->Context;
    HRX_RESOURCE_DESC descs[HRX_RESOURCE_MAX];
    ULONG count;
    HRX_RESOURCE_PARSE parse;
    HRX_SNAPSHOT snapshot;
    KIRQL oldIrql;
    NTSTATUS status;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    UNREFERENCED_PARAMETER(UntranslatedResourceList);
    HrxLogLine(HRX_LOG_INFO, "start device");
    HrxDmaFenceClear(ctx, "start device");   // 停止设备之后再启动："开始"重新可以打开 DMA

    // 资源解析（设计"资源与映射"）：摊平转换后资源表，交给 hrx_calc.h 的纯函数。
    // 失败时日志写出第一个不合格描述符的序号、类型、起点、长度，设备启动失败。
    count = HrxGatherResources(TranslatedResourceList, descs, HRX_RESOURCE_MAX);
    parse = HrxParseResources(descs, count);
    ctx->Resource = parse;
    if (HrxResourceFailed(parse.Status)) {
        if (parse.BadIndex >= 0) {
            const HRX_RESOURCE_DESC *bad = &descs[parse.BadIndex];
            HrxLogLine(HRX_LOG_ERROR, "start device: resource %s (status %u, descriptor %d: type %u, start 0x%I64X, length 0x%X) -> STATUS_DEVICE_CONFIGURATION_ERROR",
                       HrxResourceStatusText(parse.Status), parse.Status, parse.BadIndex,
                       bad->Type, bad->Start, bad->Length);
        } else {
            HrxLogLine(HRX_LOG_ERROR, "start device: resource %s (status %u) -> STATUS_DEVICE_CONFIGURATION_ERROR",
                       HrxResourceStatusText(parse.Status), parse.Status);
        }
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    // 可继续的结果：窗口与两个中断的下标；5V 缺失或标志不符时说明改为轮询（状态文本）。
    HrxLogLine(HRX_LOG_INFO, "resource: window 0x%I64X+0x%X, dma descriptor %d, 5V descriptor %d (%s)",
               parse.WindowBase, parse.WindowLength, parse.DmaIndex, parse.FiveVIndex,
               HrxResourceStatusText(parse.Status));
    if (parse.IgnoredCount != 0) {
        HrxLogLine(HRX_LOG_WARNING, "resource: %u descriptor(s) ignored (first: descriptor %d, type %u)",
                   parse.IgnoredCount, parse.IgnoredIndex, descs[parse.IgnoredIndex].Type);
    }

    // 寄存器块映射：接收控制器窗口与固定基址的七块，只映射不访问（设计"资源与映射"）。
    HrxMapBlocks(ctx, &parse);

    // DMA 适配器（HRX-CAP-FDMA-BUF）：映射之后取得，缓冲池等"开始"时再按信号分配
    // （HrxBufPoolEnsure，由 HrxDmaStart 调用）。失败只写原因，设备正常启动；
    // 此后"开始"返回 STATUS_DEVICE_NOT_READY。缓冲在本回调不分配。
    HrxDmaAdapterInit(ctx, Device->PhysicalDeviceObject);

    // 5V 检测脚的复用与上下拉：启动设备时写一次，之后不随接收控制器上电与下电变化
    // （[HRX-CAP-CTRL] 的"5V 检测"）。要在连接 GPIO 中断之前，中断才可能在电平
    // 变化时触发；IOC 在常开的域里，这一笔不依赖接收控制器上电。
    HrxFiveVPinSetup(ctx);

    // 连接 5V 的 GPIO 中断（设计"5V 检测"的变化通知）：有第二个中断资源时连接，ISR 计数
    // 并排 DPC；连接失败写原因，5V 改为轮询，设备仍启动。
    HrxFiveVConnect(ctx, Device, TranslatedResourceList);

    // 连接 dma 中断（HRX-CAP-FDMA-DMA）：映射之后、接收控制器上电之前连接；ISR 的"已武装"
    // 守卫保证未武装时不读寄存器。连接失败写原因，设备正常启动，此后"开始"返回
    // STATUS_DEVICE_NOT_READY。
    HrxDmaConnect(ctx, Device, TranslatedResourceList);

    // 启动专用高优先级（LOW_REALTIME_PRIORITY = 16）引脚处理唤醒线程：DPC 经 PinKickEvent 唤醒它，
    // 在 PASSIVE_LEVEL 同步调用 KsPinAttemptProcessing(Pin, FALSE)，避免普通优先级系统工作项被抢占。
    (VOID)HrxPinKickStart(ctx);

    if (ctx->FilterFactory) {
        HrxLogLine(HRX_LOG_INFO, "start device done (filter factory kept)");
    } else {
        // KsCreateFilterFactory 要持有设备锁（ks.sys 的设备锁，参照 avshws 样例 PnpStart 的做法）。
        // 创建项标志取 0：工厂与创建项在设备停止后保留，资源重评估引起的再次启动无需重建。
        KsAcquireDevice(Device);
        status = KsCreateFilterFactory(Device->FunctionalDeviceObject, &HrxFilterDescriptor,
                                       L"GLOBAL", NULL, 0, NULL, NULL, &ctx->FilterFactory);
        KsReleaseDevice(Device);
        if (!NT_SUCCESS(status)) {
            ctx->FilterFactory = NULL;
            HrxLogLine(HRX_LOG_ERROR, "start device: KsCreateFilterFactory failed (status 0x%08X)", status);
            return status;
        }
        HrxLogLine(HRX_LOG_INFO, "start device done (filter factory GLOBAL, private category only)");
    }

    // 关机通知：系统关机或重启时，在文件系统关闭与各设备进入 D3 之前收到 IRP_MJ_SHUTDOWN，
    // 由 HrxDispatchShutdown 停信号线程、撤销 HPD、下电（[HRX-CAP-CTRL] 的"调用者"）。
    // 登记一次，移除设备时撤销。登记失败只写原因，设备正常启动，关机时仍由进入 D3 收尾。
    if (ctx->ShutdownRegistered == 0u) {
        status = IoRegisterShutdownNotification(Device->FunctionalDeviceObject);
        if (NT_SUCCESS(status)) {
            ctx->ShutdownRegistered = 1u;
        } else {
            HrxLogLine(HRX_LOG_WARNING,
                       "start device: IoRegisterShutdownNotification failed (status 0x%08X),"
                       " shutdown relies on the D3 request", status);
        }
    }

    // Start 成功后读一次只读快照并写两行 hdmirx: snapshot 日志（[HRX-CAP-CTRL]
    // 的"快照"一节）。快照不访问接收控制器窗口；VO1_GRF 与 GPIO2 由 hrx_hw.c 先查门控。
    // 只映射不访问的块在此仍不改动；未映射的块按"未读"记入快照，设备正常启动。
    // HrxHwSnapshot 是分页代码（PAGED_CODE），不能在自旋锁（DISPATCH_LEVEL）里调用：
    // 先在锁外把快照读到局部变量并写日志，再持 CtlLock 写入 ctx->Snapshot（STATE 的
    // 读取持同一把锁，[HRX-CAP-CTRL] 的"并发与加锁"），与之后的快照改写共用这一模式。
    HrxHwSnapshot(ctx, &snapshot);
    HrxHwLogSnapshot(&snapshot);
    KeAcquireSpinLock(&ctx->CtlLock, &oldIrql);
    ctx->Snapshot = snapshot;
    KeReleaseSpinLock(&ctx->CtlLock, oldIrql);

    // 注册表开关（[HRX-CAP] 的"开关"）：启动设备时读一次，读不到时按缺省 0。
    HrxReadSwitches(ctx);

    // 格式转换的工作线程池（[HRX-CAP-AVS] 的"处理线程与处理器"）：要用开关 ConvBands 与
    // 专用处理线程启动时读到的处理器等级，因此在两者之后建立；与专用处理线程一起由
    // HrxPinKickStop 停止。建不起来时单线程转换，设备正常启动。
    HrxConvPoolStart(ctx);

    // 驱动间接口（HRX-CAP-AUD-IF）：分配工作项、登记回调并强制发一次当前的音频状态——输入
    // 音频驱动可能在本驱动登记之前就发过"请求状态"，那次没有答复，由这一次更正。先于信号
    // 线程的启动：回调与快照就绪之后才有音频状态变化。
    HrxAudioIfStart(ctx);

    // 开关为 1 时：建信号线程，线程先上电、写 EDID 再运行状态机（[HRX-CAP-CTRL] 的"调用者"）。
    // 本回调不等这两段寄存器序列；线程建不起来时写原因，控制器保持 OFF，设备正常启动。
    // 开关为 0 时只更新就绪结论（写明是开关关着）。
    if (ctx->HdmiRxEnable != 0u) {
        HrxSignalPathStart(ctx);
    } else {
        HrxReadyUpdate(ctx);
    }
    return STATUS_SUCCESS;
}

// QueryStop：同意停止并写一行。停止之前不改硬件：PnP 随后发停止或取消停止。
// PnP 在 PASSIVE_LEVEL 调用。
static NTSTATUS HrxQueryStopDevice(PKSDEVICE Device, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "query stop device: allowed");
    return STATUS_SUCCESS;
}

// CancelStop：查询停止之后 PnP 取消了停止，设备正常工作。PnP 在 PASSIVE_LEVEL 调用。
static VOID HrxCancelStopDevice(PKSDEVICE Device, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "cancel stop device: the device keeps running");
}

// QueryRemove：同意移除并写一行（禁用设备先发这一请求）。本驱动没有拒绝移除的条件：
// 移除时的收尾序列在 Remove 里做。PnP 在 PASSIVE_LEVEL 调用。
static NTSTATUS HrxQueryRemoveDevice(PKSDEVICE Device, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "query remove device: allowed");
    return STATUS_SUCCESS;
}

// CancelRemove：查询移除之后 PnP 取消了移除（栈里另一层或某个应用拒绝），设备正常工作。
// PnP 在 PASSIVE_LEVEL 调用。
static VOID HrxCancelRemoveDevice(PKSDEVICE Device, PIRP Irp)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "cancel remove device: the removal was vetoed elsewhere, the device keeps running");
}

// SurpriseRemoval：设备意外消失。先停帧 DMA，再走收尾序列（停信号线程、撤销 HPD、下电），
// 映射留给随后的 Remove 解除。停帧 DMA 在收尾序列之前，与停止设备、移除、进入 D3 同一次序：
// 下电关闭接收控制器的时钟并置复位，DMA 开着时控制器仍在向内存写帧（[HRX-CAP-FDMA] 的
// "停止"）；取闸也要在收尾取闸之前。PnP 在 PASSIVE_LEVEL 调用。
static VOID HrxSurpriseRemoval(PKSDEVICE Device, PIRP Irp)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Device->Context;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "surprise removal");
    if (ctx) {
        HRX_TEARDOWN_PLAN plan;

        HrxDmaFenceStart(ctx, "surprise removal");   // 收尾开始：此后"开始"不再打开 DMA
        HrxDmaStop(ctx);          // 没有打开过 DMA 时直接返回；取不到闸返回 BUSY（写原因），走完收尾
        HrxSignalPathStop(ctx, HRX_TEARDOWN_KEEP, &plan);
    }
}

// Stop：广播音频无效并注销驱动间回调（HRX-CAP-AUD-IF，不访问寄存器）、停帧 DMA
// （HRX-CAP-FDMA-DMA）、停信号线程、撤销 HPD、下电（开关为 1 时），再断开 5V 与 dma 两个中断
// 并解除寄存器块映射（设计"生命周期"一节、[HRX-CAP-CTRL] 的"调用者"）。
// 帧 DMA 的"停止"在收尾序列之前：取闸在先（收尾序列会取闸挡线程，取走之后"停止"就取不到了），
// DMA 关闭、排队的 DPC 执行完之后才释放缓冲与断开中断（[HRX-CAP-FDMA] 的"停止"）。
// 收尾序列必须在解除映射之前：信号线程与下电都要访问接收控制器。信号线程没有在时限内退出、
// 闸又取不到时（还有执行体可能访问寄存器）映射保留，移除时随设备上下文一起释放。
// 禁用设备时 ks.sys 在移除请求里先调本回调、再调 Remove。PnP 在 PASSIVE_LEVEL 调用；无返回值。
static VOID HrxStopDevice(PKSDEVICE Device, PIRP Irp)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Device->Context;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "stop device");
    if (ctx) {
        HRX_TEARDOWN_PLAN plan;

        // 驱动间接口（HRX-CAP-AUD-IF）：先广播 Valid = 0 并注销回调，放在收尾序列最前（照
        // dispout_audio.c 的设备停止）：这一份只发本模块的快照与当前的音频代号，不访问寄存器；
        // 注销之后收尾序列的音频状态变化不再广播。可重复调用。
        HrxAudioIfShutdown(ctx);
        HrxDmaFenceStart(ctx, "stop device");   // 收尾开始：此后"开始"不再打开 DMA
        HrxDmaStop(ctx);          // 没有打开过 DMA 时直接返回；取不到闸返回 BUSY（写原因），走完收尾
        HrxSignalPathStop(ctx, HRX_TEARDOWN_STOP, &plan);
        HrxFiveVDisconnect(ctx);
        HrxDmaDisconnect(ctx);    // 解除映射之前断开 dma 中断并等排队的 DPC（与 5V 中断同一写法）
        // 缓冲池与 DMA 适配器（HRX-CAP-FDMA-BUF）：停止设备时释放，下次启动重新取得
        // （[HRX-CAP-FDMA] 的"数量与分配时机"：设备停止时全部释放）。DMA 还开着（收尾
        // 取不到闸）时它自己跳过：缓冲与适配器随设备上下文保留，HrxDeviceRelease 补释放。
        HrxDmaAdapterRelease(ctx);
        (VOID)HrxPinKickStop(ctx);
        if (plan.Unmap != 0u) {
            HrxUnmapBlocks(ctx);
        } else {
            HrxLogLine(HRX_LOG_WARNING,
                       "stop device: mappings kept, the signal thread or another request may still access"
                       " the registers; they are released with the device context");
        }
    }
}

// Remove：先广播音频无效并注销驱动间回调（同 Stop），再停帧 DMA（同 Stop：取闸在收尾取闸
// 之前），再走收尾序列（停信号线程、撤销 HPD、下电），然后撤销关机通知、断开 5V 与 dma 两个
// 中断，落盘并释放日志的工作项，最后释放设备上下文与尚未解除的映射（Start 失败后设备可能
// 不经 Stop 直接移除）。过滤器工厂与它的创建项挂在设备对象上，随 ks.sys 拆除设备释放。
// 信号线程没有在时限内退出时，上下文（连同映射与为挡住线程留着的闸）交给线程，线程退出时
// 释放（HrxSignalHandOver）；即插即用正常走完移除。
// PnP 在 PASSIVE_LEVEL 调用；无返回值。
static VOID HrxRemoveDevice(PKSDEVICE Device, PIRP Irp)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Device->Context;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "remove device");
    if (ctx) {
        HRX_TEARDOWN_PLAN plan;

        // 驱动间接口（HRX-CAP-AUD-IF）：先广播 Valid = 0 并注销回调，放在收尾序列最前（与
        // 停止设备同一次序；本回调可重复调用，停止设备已注销时这里直接返回）。必须在释放
        // 设备上下文之前：注销之后上下文才交出或释放。
        HrxAudioIfShutdown(ctx);
        HrxDmaFenceStart(ctx, "remove device");   // 收尾开始：此后"开始"不再打开 DMA
        HrxDmaStop(ctx);          // 没有打开过 DMA 时直接返回；取不到闸返回 BUSY（写原因），走完收尾
        HrxSignalPathStop(ctx, HRX_TEARDOWN_REMOVE, &plan);
        if (ctx->ShutdownRegistered != 0u) {
            IoUnregisterShutdownNotification(Device->FunctionalDeviceObject);
            ctx->ShutdownRegistered = 0u;
        }
        HrxFiveVDisconnect(ctx);
        HrxDmaDisconnect(ctx);    // 解除映射与释放上下文之前断开 dma 中断并等排队的 DPC
        // 缓冲池与 DMA 适配器（HRX-CAP-FDMA-BUF）：随设备移除释放（[HRX-CAP-FDMA] 的
        // "数量与分配时机"）。DMA 还开着（收尾取不到闸）时它自己跳过：缓冲与适配器随设备
        // 上下文保留，HrxDeviceRelease 补释放。
        HrxDmaAdapterRelease(ctx);
        if (plan.FreeContext != 0u) {
            HrxDeviceRelease(ctx);                // 线程已结束：解除映射，释放上下文
            ctx = NULL;
        } else {
            HrxLogLine(HRX_LOG_ERROR,
                       "remove device: the signal thread has not exited; the device context%s is left"
                       " to the thread, which frees it when it exits",
                       (ctx->SigFenced != 0u) ? " and the single-flight gate" : "");
        }
        HrxLogDetachDevice();
        Device->Context = NULL;
        if (ctx != NULL && HrxSignalHandOver(ctx) == 0) {
            HrxDeviceRelease(ctx);                // 线程恰在交出之前结束：仍由这里释放
        }
    }
}

// 释放设备上下文（hrx.h）：补释放收尾时没能释放的缓冲与适配器（HrxDmaAdapterRelease 在
// DmaOpen 为 1 时跳过并保留它们——控制器已下电或状态未知，那里不写寄存器；到这里上下文
// 即将释放，"已武装"已清时才直接清掉 DmaOpen 强制释放，FreeCommonBuffer 与 PutDmaAdapter
// 不改动接收控制器），解除尚未解除的映射，放开为挡住信号线程留着的单飞闸，释放上下文。
// "已武装"仍为 1（下电序列中途失败，电源与时钟半途生效，DMA 引擎可能仍在写）时不释放：
// FreeCommonBuffer 会把页交还系统而硬件可能还在写——有意泄漏，缓冲与适配器随上下文留在
// 即将释放的内存里，安全优先。
// 最先收设备接口缓存的更新（HrxFilterCacheRelease）：它的工作项到时限仍在运行时，上下文本身
// 不释放（有意泄漏，原因行由该函数写出），其余资源正常释放。
// PASSIVE_LEVEL。
VOID HrxDeviceRelease(PHRX_DEVICE Ctx)
{
    ULONG i;
    ULONG mapped = 0;
    int cacheReleased;
    int kickReleased;

    PAGED_CODE();
    // 设备接口缓存的更新与专用高优先级引脚唤醒线程先收：各自有界等待退出（最多
    // HRX_CACHE_WORKER_WAIT_MS 与 HRX_PIN_KICK_WAIT_MS）。任一执行体到时限仍在运行时（退出前还会
    // 访问设备上下文）其余资源正常释放，只有上下文本身保留不释放。
    cacheReleased = HrxFilterCacheRelease(Ctx);
    if (Ctx->DmaArmed != 0) {
        HrxLogLine(HRX_LOG_ERROR,
                   "release: the frame DMA is still armed; the buffers and adapter are leaked with the context");
    } else {
        InterlockedExchange(&Ctx->DmaOpen, 0);
        HrxDmaAdapterRelease(Ctx);
    }
    kickReleased = HrxPinKickStop(Ctx);
    for (i = 0; i < HRX_BLOCK_COUNT; i++) {
        if (Ctx->Blocks[i].Virtual != NULL) {
            mapped++;
        }
    }
    if (mapped != 0) {
        HrxUnmapBlocks(Ctx);
    }
    if (Ctx->SigFenced != 0u) {
        Ctx->SigFenced = 0u;
        InterlockedExchange(&HrxDiagPowerInFlight, 0);
        HrxLogLine(HRX_LOG_INFO, "release: the single-flight gate kept against the signal thread is released");
    }
    // 信号线程最后一轮可能刚排入代号变化的通知 DPC（PinNotifyDpc，它持 RingLock 读设备上下文）：
    // 释放上下文之前等它执行完。
    KeFlushQueuedDpcs();
    if (cacheReleased != 0 && kickReleased != 0) {
        ExFreePoolWithTag(Ctx, HRX_POOL_TAG);
    }
}

// 电源请求是不是系统关机或重启的一部分：目标系统状态为 S5（SYSTEM_POWER_STATE_CONTEXT 的
// TargetSystemState，设备电源请求也带这一项），或关机类型是关机、重启、断电之一。
static BOOLEAN HrxSetPowerIsShutdown(PIRP Irp)
{
    PIO_STACK_LOCATION sp;
    POWER_ACTION action;

    if (Irp == NULL) {
        return FALSE;
    }
    sp = IoGetCurrentIrpStackLocation(Irp);
    if (sp->MajorFunction != IRP_MJ_POWER || sp->MinorFunction != IRP_MN_SET_POWER) {
        return FALSE;
    }
    action = sp->Parameters.Power.ShutdownType;
    return (BOOLEAN)(sp->Parameters.Power.SystemPowerStateContext.TargetSystemState == PowerSystemShutdown ||
                     action == PowerActionShutdown || action == PowerActionShutdownReset ||
                     action == PowerActionShutdownOff);
}

// SetPower：电源状态切换。进入 D3 走收尾序列（停信号线程、撤销 HPD、下电，保留映射）；
// 回到 D0 重做启动设备时的三步（上电、写 EDID、启动信号线程），开关为 0 时两处都不做
// （设计"生命周期"一节、[HRX-CAP-CTRL] 的"调用者"）。
// ks.h 的 PFNKSDEVICESETPOWER 注明 PASSIVE_LEVEL，因此可以分页、也可以在里面等线程退出。
static VOID HrxSetPowerDevice(PKSDEVICE Device, PIRP Irp, DEVICE_POWER_STATE To, DEVICE_POWER_STATE From)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Device->Context;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    HrxLogLine(HRX_LOG_INFO, "set power D%d -> D%d", (ULONG)From, (ULONG)To);
    if (ctx == NULL) {
        return;
    }
    if (To == PowerDeviceD0) {
        // 收到关机通知之后回到 D0 不再启动信号线程，也不清挡标志（此后"开始"保持不打开）。
        if (ctx->ShuttingDown == 0u) {
            HrxDmaFenceClear(ctx, "D0 entry");   // 回到 D0："开始"重新可以打开 DMA
            if (ctx->HdmiRxEnable != 0u) {
                HrxSignalPathStart(ctx);
            }
        }
    } else {
        // 系统关机或重启时的进入 D3 在文件系统关闭之后到达 [推断]：没收到过关机通知（登记失败）
        // 时，收尾序列里每一步之前的同步落盘会对已关闭的文件系统发起写入。此时先停文件 I/O，
        // 收尾序列的日志只进内存环。
        if (ctx->ShuttingDown == 0u && HrxSetPowerIsShutdown(Irp)) {
            HrxLogLine(HRX_LOG_WARNING,
                       "set power: D3 for a system shutdown without the shutdown notification;"
                       " the log file is no longer written");
            HrxLogStopFile(0);
            ctx->ShuttingDown = 1u;
        }
        {
            HRX_TEARDOWN_PLAN plan;

            HrxDmaFenceStart(ctx, "D3");   // 离开 D0：此后"开始"不再打开 DMA，回到 D0 时清除
            HrxDmaStop(ctx);      // 进入 D3 先停帧 DMA（[HRX-CAP-FDMA] 的"停止"；映射保留，不断开中断）
            HrxSignalPathStop(ctx, HRX_TEARDOWN_KEEP, &plan);
        }
    }
}

// 关机通知（IRP_MJ_SHUTDOWN，关机线程上 PASSIVE_LEVEL）：Start 登记过的设备对象才收到。
// 系统关机或重启时，I/O 管理器在文件系统关闭与各设备进入 D3 之前发出它：此时停信号线程、
// 撤销 HPD、下电，并同步落盘，使日志在文件系统关闭之前写进文件；此后回到 D0 不再启动
// 信号线程（[HRX-CAP-CTRL] 的"调用者"）。请求本身总是成功完成。
//
// 关机路径不等外部事件：PathMutex、信号线程与单飞闸各最多等 2 秒（HRX_SHUTDOWN_WAIT_MS、
// HRX_TEARDOWN_THREAD_WAIT_MS、HRX_TEARDOWN_GATE_WAIT_MS），停帧 DMA 的取闸与等最后一次中断
// 各有自己的时限（[HRX-CAP-FDMA] 的"停止"）。次序：停帧 DMA → 停信号线程 → 断开 5V 中断 →
// 撤销 HPD → 下电 → 最后落盘并关日志文件。停帧 DMA 在前，与停止设备、移除、进入 D3 同一次序
// （下电关闭接收控制器的时钟并置复位，DMA 开着时控制器仍在向内存写帧）。线程没有在时限内退出时，撤销 HPD 与下电按
// HrxSignalPathFinish 的规则：取到单飞闸就照做（线程此后取不到闸、不访问寄存器），取不到不访问
// 硬件。第 2、3 步之前写一行并同步落盘：日志文件跨开机追加，下一次开机后文件里上一次开机的
// 最后一行就是停住之前做到的那一步。第 1 步只等线程、不访问硬件，它之前不落盘：等线程的时限
// 自退出请求起算，同步落盘的耗时不落在这一步里。
static NTSTATUS HrxDispatchShutdown(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PKSDEVICE device = KsGetDeviceForDeviceObject(DeviceObject);
    PHRX_DEVICE ctx = (device != NULL) ? (PHRX_DEVICE)device->Context : NULL;
    ULONGLONG start = KeQueryInterruptTime();
    LARGE_INTEGER timeout;
    HRX_TEARDOWN_PLAN plan;
    uint32_t threadGone;

    PAGED_CODE();
    HrxLogLine(HRX_LOG_INFO, "shutdown notification");
    if (ctx != NULL) {
        ctx->ShuttingDown = 1u;
        HrxLogLine(HRX_LOG_INFO,
                   "shutdown: start (control state %u, signal thread %s, 5V interrupt %s)",
                   ctx->CtrlState, (ctx->SigThread != NULL) ? "running" : "none",
                   ctx->FiveVConnected ? "connected" : "not connected");
        HrxLogPersist();
        // 驱动间接口（HRX-CAP-AUD-IF）：先广播 Valid = 0 并注销回调，放在启动/收尾序列互斥体
        // 之前（互斥体等不到时回调也已收尾；这一份只发本模块的快照与当前的音频代号，不访问
        // 寄存器，也不依赖信号线程退出）。本回调可重复调用。
        HrxAudioIfShutdown(ctx);
        // 停帧 DMA：与停止设备同样放在收尾序列与 PathMutex 之前（取闸在收尾取闸之前）。没有
        // 打开过 DMA 时直接返回；取不到闸返回 BUSY（写原因），收尾照样继续。
        HrxLogLine(HRX_LOG_INFO, "shutdown: stop the frame DMA first (open %ld)",
                   InterlockedCompareExchange(&ctx->DmaOpen, 0, 0));
        HrxDmaFenceStart(ctx, "shutdown");   // 关机：此后"开始"不再打开 DMA，回到 D0 不清
        HrxDmaStop(ctx);
        timeout.QuadPart = -(LONGLONG)HRX_SHUTDOWN_WAIT_MS * 10000LL;
        if (KeWaitForSingleObject(&ctx->PathMutex, Executive, KernelMode, FALSE, &timeout) != STATUS_SUCCESS) {
            HrxLogLine(HRX_LOG_ERROR,
                       "shutdown: a start or stop sequence still runs after %u ms;"
                       " the thread, HPD and power are left as they are", HRX_SHUTDOWN_WAIT_MS);
        } else {
            HrxLogLine(HRX_LOG_INFO, "shutdown: step 1 of 3: stop the signal thread");
            threadGone = NT_SUCCESS(HrxSignalStop(ctx)) ? 1u : 0u;
            if (threadGone == 0u) {
                HrxLogLine(HRX_LOG_ERROR,
                           "shutdown: the signal thread still runs %u ms after the exit request;"
                           " HPD revoke and power off need the single-flight gate", HRX_TEARDOWN_THREAD_WAIT_MS);
            }
            HrxLogLine(HRX_LOG_INFO, "shutdown: step 2 of 3: disconnect the 5V interrupt");
            HrxLogPersist();
            HrxFiveVDisconnect(ctx);
            HrxLogLine(HRX_LOG_INFO, "shutdown: step 3 of 3: revoke HPD and power off (control state %u)",
                       ctx->CtrlState);
            HrxLogPersist();
            HrxSignalPathFinish(ctx, HRX_TEARDOWN_KEEP, threadGone, &plan);
            KeReleaseMutex(&ctx->PathMutex, FALSE);
        }
        // 整个通知的用时：减去第 1 步写出的等线程的毫秒数，余下的是落盘、撤销 HPD 与下电。
        HrxLogLine(HRX_LOG_INFO, "shutdown notification done (control state %u, %llu ms in total)",
                   ctx->CtrlState, (ULONG64)((KeQueryInterruptTime() - start) / 10000ull));
    }
    HrxLogLine(HRX_LOG_INFO, "shutdown: log file closed; later lines stay in the memory ring");
    HrxLogStopFile(1);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

// ks.sys 的 IRP_MJ_PNP 分派函数：KsInitializeDriver 填入。本驱动只截取查询设备状态一项，
// 其余照原样交给它（启动、停止与移除一类在交给它的前后各写一行，HrxDispatchPnpTraced）。
static PDRIVER_DISPATCH HrxKsDispatchPnp;

// 同步下发的完成例程：置事件，把 IRP 留给下发者继续处理。
static NTSTATUS HrxPnpSyncComplete(PDEVICE_OBJECT DeviceObject, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);
    KeSetEvent((PKEVENT)Context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

// 启动、停止与移除一类的 PnP 请求在分派层的名字（日志用）；其余请求返回 NULL，不写行。
// 查询设备关系只记移除关系（RemovalRelations）：停用设备时 PnP 先发它，再发查询移除。
static PCSTR HrxPnpTraceName(PIO_STACK_LOCATION Sp)
{
    switch (Sp->MinorFunction) {
    case IRP_MN_START_DEVICE:          return "IRP_MN_START_DEVICE";
    case IRP_MN_QUERY_REMOVE_DEVICE:   return "IRP_MN_QUERY_REMOVE_DEVICE";
    case IRP_MN_REMOVE_DEVICE:         return "IRP_MN_REMOVE_DEVICE";
    case IRP_MN_CANCEL_REMOVE_DEVICE:  return "IRP_MN_CANCEL_REMOVE_DEVICE";
    case IRP_MN_STOP_DEVICE:           return "IRP_MN_STOP_DEVICE";
    case IRP_MN_QUERY_STOP_DEVICE:     return "IRP_MN_QUERY_STOP_DEVICE";
    case IRP_MN_CANCEL_STOP_DEVICE:    return "IRP_MN_CANCEL_STOP_DEVICE";
    case IRP_MN_SURPRISE_REMOVAL:      return "IRP_MN_SURPRISE_REMOVAL";
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        return (Sp->Parameters.QueryDeviceRelations.Type == RemovalRelations) ?
               "IRP_MN_QUERY_DEVICE_RELATIONS(RemovalRelations)" : NULL;
    default:
        return NULL;
    }
}

// 交给 ks.sys 的 PnP 分派，启动、停止与移除一类的请求在分派层前后各写一行：收到时写名字（查询
// 移除、移除、意外移除、查询停止与停止另同步落盘），ks.sys 返回后写状态与用时。ks.sys 先取
// AVStream 的设备互斥体再调本驱动的查询移除、查询停止与启动回调
// [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/device-mutex-in-avstream.md:19-35]：
// 停用卡住时，有"received"而没有回调的那一行（例如 query remove device: allowed）说明 ks.sys 在等
// 设备互斥体；连"received"都没有说明 PnP 还没把请求发到本驱动（在通知用户态与内核态的登记者，或
// 排在别的设备的 PnP 事件之后）。ks.sys 返回之后 IRP 已完成、移除时设备对象可能已删除，只用局部量。
static NTSTATUS HrxDispatchPnpTraced(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    PCSTR name = HrxPnpTraceName(sp);
    UCHAR minor = sp->MinorFunction;
    ULONGLONG start;
    NTSTATUS status;

    if (name == NULL) {
        return HrxKsDispatchPnp(DeviceObject, Irp);
    }
    start = KeQueryInterruptTime();
    HrxLogLine(HRX_LOG_INFO, "pnp: %s received, passing it to ks.sys", name);
    if (minor == IRP_MN_QUERY_REMOVE_DEVICE || minor == IRP_MN_REMOVE_DEVICE ||
        minor == IRP_MN_SURPRISE_REMOVAL || minor == IRP_MN_QUERY_STOP_DEVICE ||
        minor == IRP_MN_STOP_DEVICE) {
        HrxLogPersist();
    }
    status = HrxKsDispatchPnp(DeviceObject, Irp);
    HrxLogLine(HRX_LOG_INFO, "pnp: %s returned 0x%08X after %llu ms", name, status,
               (ULONG64)((KeQueryInterruptTime() - start) / 10000ull));
    return status;
}

// 查询设备状态（IRP_MN_QUERY_PNP_DEVICE_STATE，PASSIVE_LEVEL）：先交下层（ACPI 的 PDO）处理，
// 回来后清 PNP_DEVICE_NOT_DISABLEABLE，其余位不动。设备节点没有可禁用位时，PnP 在发查询移除
// 之前就拒绝禁用（"Cannot disable critical system device"）；本驱动的停止与移除都走收尾序列，
// 设备可以禁用。WDK 的 IRP_MN_QUERY_PNP_DEVICE_STATE 页写明栈里的驱动可以置位或清位，
// 只改位、不覆盖整个掩码。每次写一行下层返回的状态与掩码，上板能看出这一位是谁置的。
// ks.sys 对这一请求没有回调（KSDEVICE_DISPATCH 不含它），本驱动在这里直接下发给下层设备。
static NTSTATUS HrxDispatchPnp(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    PKSDEVICE device;
    KEVENT done;
    NTSTATUS status;
    ULONG_PTR lowerFlags;

    if (sp->MinorFunction != IRP_MN_QUERY_PNP_DEVICE_STATE) {
        return HrxDispatchPnpTraced(DeviceObject, Irp);
    }
    device = KsGetDeviceForDeviceObject(DeviceObject);
    if (device == NULL || device->NextDeviceObject == NULL) {
        return HrxKsDispatchPnp(DeviceObject, Irp);
    }

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, HrxPnpSyncComplete, &done, TRUE, TRUE, TRUE);
    status = IoCallDriver(device->NextDeviceObject, Irp);
    if (status == STATUS_PENDING) {
        (VOID)KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    }
    status = Irp->IoStatus.Status;
    lowerFlags = NT_SUCCESS(status) ? Irp->IoStatus.Information : 0;
    if (NT_SUCCESS(status)) {
        Irp->IoStatus.Information = lowerFlags & ~(ULONG_PTR)PNP_DEVICE_NOT_DISABLEABLE;
    }
    HrxLogLine(HRX_LOG_INFO,
               "query pnp device state: lower driver status 0x%08X, flags 0x%llX -> 0x%llX"
               " (PNP_DEVICE_NOT_DISABLEABLE 0x%X cleared: stop and remove are supported)",
               status, (ULONG64)lowerFlags, (ULONG64)(NT_SUCCESS(status) ? Irp->IoStatus.Information : 0),
               (ULONG)PNP_DEVICE_NOT_DISABLEABLE);
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

// KsInitializeDriver 填入的卸载例程（可能为 NULL）：本驱动的卸载例程做完自己的事之后调用它。
static PDRIVER_UNLOAD HrxKsDriverUnload;

// 卸载（PASSIVE_LEVEL）：驱动更新（pnputil /add-driver … /install 之后重启设备）与停用后卸载映像时
// 调用，此时设备都已移除、线程与工作项都已结束（移除回调与 HrxDeviceRelease 有界等过它们）。
// 写一行并把剩余的行落盘、关日志文件，再交给 ks.sys 的卸载例程。运行中要能替换的驱动必须有卸载
// 例程 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/writing-an-unload-routine.md:15]
// [SDK: km/wdm.h 的 DRIVER_OBJECT.DriverUnload]；本驱动显式登记一个，并保留 KsInitializeDriver 填入的那个（它是否填入
// 未查到出处 [推断]）。
static VOID HrxDriverUnload(PDRIVER_OBJECT DriverObject)
{
    HrxLogLine(HRX_LOG_INFO, "driver unload: version %s, the image unloads without a reboot",
               HrxDiagDriverVersion());
    HrxLogStopFile(1);
    if (HrxKsDriverUnload != NULL) {
        HrxKsDriverUnload(DriverObject);
    }
}

// 入口：初始化日志（设计"生命周期"的 DriverEntry 行），把设备描述交给 KsInitializeDriver，
// 此后 ks.sys 接管其余分派；关机通知、PnP 查询设备状态的分派与卸载例程由本驱动接管，在
// KsInitializeDriver 填完分派表之后再设。PASSIVE_LEVEL 调用；返回 KsInitializeDriver 的状态。
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    NTSTATUS status;

    HrxLogInit();
    HrxAudioIfDriverEntry(DriverObject);   // 驱动间接口：状态通知的工作项以本驱动对象为 IoObject
    HrxLogLine(HRX_LOG_INFO, "driver entry: version %s", HrxDiagDriverVersion());
    status = KsInitializeDriver(DriverObject, RegistryPath, &HrxDeviceDescriptor);
    if (NT_SUCCESS(status)) {
        DriverObject->MajorFunction[IRP_MJ_SHUTDOWN] = HrxDispatchShutdown;
        HrxKsDispatchPnp = DriverObject->MajorFunction[IRP_MJ_PNP];
        DriverObject->MajorFunction[IRP_MJ_PNP] = HrxDispatchPnp;
        HrxKsDriverUnload = DriverObject->DriverUnload;
        DriverObject->DriverUnload = HrxDriverUnload;
    }
    return status;
}
