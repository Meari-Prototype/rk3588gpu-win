// dispout_dpconn.c：GPU 内核驱动一侧与连接器驱动 rk3588usbc.sys 的绑定——登记设备接口的到达通知，接口到达后
// 打开连接器设备并用 IRP_MN_QUERY_INTERFACE 取接口表，登记事件回调与目标设备的移除通知。
// 文档：DPA-OUT-TGT-HPD、DPA-TC-CONN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件对应 docs/usbc-dp/output/target/design.md 的"事件的接收"与
// docs/usbc-dp/typec/connector/design.md 的"发现与绑定"。接口的契约在 usbc/usbc_dpif.h。
// 两个驱动的启动先后不定，连接器驱动也可能被单独停止或更新，因此绑定靠通知驱动：
//   设备接口到达            → 绑定（打开设备后先登记目标设备的移除通知，再取接口表、登记事件回调）。
//   目标设备请求移除        → 解绑（撤销进行中的绑定；已发布时注销事件回调、释放接口、关闭设备），使移除可以进行。
//   目标设备的移除被取消    → 注销旧移除通知，按记下的符号链接名重新绑定并登记新通知（Microsoft 的取消移除流程）。
//   目标设备移除完成        → 解绑并注销移除通知。
// 连接器驱动没有安装或没有启动时一直不绑定，DP 目标报告断开。
// 事件回调由连接器驱动在它自己的锁内调用，只置内核事件唤醒热插拔线程，不调接口表里的函数。
//
// 并发与生命周期：
//   * Conn->Lock 只保护绑定状态与接口表副本；发 IRP、调接口表、注销通知与等待 rundown 都在锁外。绝不在持
//     Conn->Lock 时等 rundown、注销事件或释放文件对象。
//   * Rundown 保护的是"接口表提供方"：调用包装先 ExAcquireRundownProtection，再在 Conn->Lock 内抄本代的
//     Bound 与接口表，锁外调用，结束后 ExReleaseRundownProtection。解绑先在锁内清 Bound/File/Device，放锁后才
//     ExWaitForRundownProtectionRelease，因此未完成调用要么没拿到 Bound、要么把这次调用做完；不存在用已释放接口。
//   * rundown 只管接口表内存，不管 DP 状态机。解绑在清 Bound 之后、清 Dp->Conn、Dp->PhyOps 与链路状态之前，先取得一次
//     Dp->OpLock：已在进行的连接/训练/断开/系统 AUX 操作整次做完，新的慢操作被挡在状态切换之后。等待时
//     Conn->Lock 已放开；持 OpLock 只再取 Dp->Lock，锁序仍是 DpOpLock → … → Conn->Lock 的方向，没有反向嵌套。
//   * Start 初始化 rundown 后立刻把它等到关闭态；每次绑定发布之前才 ExReInitializeRundownProtection。上一次
//     解绑还没完全结束时 Unbinding 为 1，新绑定按 BUSY 处理，不会提前重建同一个 rundown。
//   * Binding 与 BindSeq 盖住绑定尝试的锁外窗口：开始尝试时 Binding=1、BindSeq 前进并取本次代数；QUERY_REMOVE、
//     REMOVE_COMPLETE 与 Stop 即使看到 Bound=0 也让 BindSeq 再前进。发布前在同一把锁里按 Started/Bound/代数
//     判定，代数不同就不发布并按相反顺序收尾。取消移除期间 Stop 到来时，重绑也不会在 Stop 之后发布。
//   * REMOVE_CANCELLED 按 Microsoft 的目标设备通知流程先注销旧登记再重绑。若上一次绑定尝试还没收尾，本次只
//     记 BindRetry，由那次尝试的末尾重试，避免"旧登记已注销、新登记没建上"的静默窗口。
// IRQL：通知回调与启停都在 PASSIVE_LEVEL。Lock 是 FAST_MUTEX，但持它的时间只有字段读写（发布时另取一次
// Dp->Lock 公布 Conn 指针；Conn->Lock 是叶子锁，不在它下面取别的锁）。
#include "rk3588gpu.h"
#include <initguid.h>
#include <wdmguid.h>
#include "dispout_dp.h"

#define RKG_DPCONN_LOG "disp.dpconn:"

// 设备接口类与接口类型共用的 GUID，数值与 usbc/usbc_dpif.h 的 RK3588USBC_DP_INTERFACE_GUID_TEXT 相同。
static const GUID RkgDpConnInterfaceGuid = RK3588USBC_DP_INTERFACE_GUID_INIT;

static DRIVER_NOTIFICATION_CALLBACK_ROUTINE RkgDpConnInterfaceChange;
static DRIVER_NOTIFICATION_CALLBACK_ROUTINE RkgDpConnTargetChange;

// 连接器驱动的事件回调：DP 状态有变化。只置事件。
static VOID
RkgDpConnEvent (_In_opt_ PVOID CallbackContext)
{
  RKG_DPCONN *conn = (RKG_DPCONN *)CallbackContext;

  if (conn != NULL && conn->WakeEvent != NULL) {
    (VOID)InterlockedIncrement((volatile LONG *)&conn->Events);
    KeSetEvent(conn->WakeEvent, IO_NO_INCREMENT, FALSE);
  }
}

// 向连接器设备栈发 IRP_MN_QUERY_INTERFACE，取接口表。成功时提供方已替调用方加过一次引用。
static NTSTATUS
RkgDpConnQueryInterface (_In_ PDEVICE_OBJECT Device, _Out_ RK3588USBC_DP_INTERFACE *Interface)
{
  KEVENT done;
  IO_STATUS_BLOCK ioStatus;
  PIO_STACK_LOCATION stack;
  PDEVICE_OBJECT top;
  PIRP irp;
  NTSTATUS status;

  RtlZeroMemory(Interface, sizeof(*Interface));
  KeInitializeEvent(&done, NotificationEvent, FALSE);
  top = IoGetAttachedDeviceReference(Device);
  irp = IoBuildSynchronousFsdRequest(IRP_MJ_PNP, top, NULL, 0, NULL, &done, &ioStatus);
  if (irp == NULL) {
    ObDereferenceObject(top);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // PnP 的 IRP 要以 STATUS_NOT_SUPPORTED 为初值：没有驱动处理时这个值原样返回。
  irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
  irp->IoStatus.Information = 0;
  stack = IoGetNextIrpStackLocation(irp);
  stack->MinorFunction = IRP_MN_QUERY_INTERFACE;
  stack->Parameters.QueryInterface.InterfaceType = &RkgDpConnInterfaceGuid;
  stack->Parameters.QueryInterface.Size = (USHORT)sizeof(*Interface);
  stack->Parameters.QueryInterface.Version = (USHORT)RK3588USBC_DP_INTERFACE_VERSION;
  stack->Parameters.QueryInterface.Interface = (PINTERFACE)Interface;
  stack->Parameters.QueryInterface.InterfaceSpecificData = NULL;

  status = IoCallDriver(top, irp);
  if (status == STATUS_PENDING) {
    (VOID)KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = ioStatus.Status;
  }
  ObDereferenceObject(top);
  return status;
}

// 接口表是否完整：大小、版本与每个函数指针都要在。连接器驱动的版本与本驱动不配套时在这里拒绝。
static BOOLEAN
RkgDpConnInterfaceUsable (_In_ const RK3588USBC_DP_INTERFACE *Interface)
{
  return (BOOLEAN)(Interface->Header.Size >= sizeof(*Interface) &&
                   Interface->Header.Version == RK3588USBC_DP_INTERFACE_VERSION &&
                   Interface->Header.InterfaceDereference != NULL && Interface->RegisterEvent != NULL &&
                   Interface->UnregisterEvent != NULL && Interface->QueryState != NULL &&
                   Interface->DpPhyPowerOn != NULL && Interface->DpPhyPowerOff != NULL &&
                   Interface->DpPhySetRate != NULL && Interface->DpPhySetVoltages != NULL);
}

// 在锁内撤销进行中的绑定尝试。即使还没有 Bound，也要让 BindSeq 前进：目标设备的 QUERY_REMOVE 可能在绑定
// 锁外窗口里到来，撤销若只看 Bound 会漏掉这次尝试，随后绑定会把接口发布到正在移除的设备上。
static VOID
RkgDpConnRevokeBindingLocked (_Inout_ RKG_DPCONN *Conn)
{
  if (Conn->Binding != FALSE) {
    Conn->BindAbort = TRUE;
  }
  Conn->BindSeq++;
}

// 解绑。分两种情形：
//   * 已发布：先在 Conn->Lock 内清 Bound/File/Device 并抄出接口表，放锁后清 DP 控制器手里的 Conn 指针、等
//     rundown 里的调用离开，再注销事件、释放接口、关闭文件。等待与三个释放都不持 Conn->Lock。
//   * 未发布但绑定在进行：只在锁内撤销代数；打开设备/登记回调的收尾由绑定尝试自己做（它持本地副本）。
// 移除通知的句柄不在这里注销（见文件头的四种通知）。
static VOID
RkgDpConnUnbind (_Inout_ RKG_DPCONN *Conn)
{
  RK3588USBC_DP_INTERFACE dpInterface;
  PFILE_OBJECT file;
  BOOLEAN bound;

  RtlZeroMemory(&dpInterface, sizeof(dpInterface));
  ExAcquireFastMutex(&Conn->Lock);
  RkgDpConnRevokeBindingLocked(Conn);
  bound = Conn->Bound;
  if (bound != FALSE) {
    dpInterface = Conn->Interface;
    file = Conn->File;
    Conn->Bound = FALSE;
    Conn->File = NULL;
    Conn->Device = NULL;
    Conn->Unbinding = TRUE;
    KeClearEvent(&Conn->UnbindDone);
    RtlZeroMemory(&Conn->Interface, sizeof(Conn->Interface));
  } else {
    file = NULL;
  }
  ExReleaseFastMutex(&Conn->Lock);

  if (!bound) {
    return;
  }
  // 清控制器手里的 Conn 指针之前先排空一次目标 2 慢操作：训练、接上/断开与系统 AUX 都在 OpLock 里整次
  // 做完，Powered/PhyOn/Trained/StreamOn/CapsValid/EdidLen 的失效不会与这些操作并发。等待时 Conn->Lock
  // 已放开；持 OpLock 只再经 RkgDpSetConnector 取 Dp->Lock，不在它下面取 Conn->Lock。
  if (Conn->Dp != NULL) {
    RkgLockAcquire(&Conn->Dp->OpLock);
    RkgDpSetConnector(Conn->Dp, NULL, NULL);
    RkgLockRelease(&Conn->Dp->OpLock);
  }
  // 再让已经进入接口调用的线程离开；从此 ExAcquireRundownProtection 不再放行新调用。等待不持 Conn->Lock。
  ExWaitForRundownProtectionRelease(&Conn->Rundown);
  dpInterface.UnregisterEvent(dpInterface.Header.Context, Conn);
  dpInterface.Header.InterfaceDereference(dpInterface.Header.Context);
  if (file != NULL) {
    ObDereferenceObject(file);
  }
  ExAcquireFastMutex(&Conn->Lock);
  Conn->Unbinding = FALSE;
  ExReleaseFastMutex(&Conn->Lock);
  KeSetEvent(&Conn->UnbindDone, IO_NO_INCREMENT, FALSE);
  Conn->Unbinds++;
  GpuLog('I', RKG_DPCONN_LOG " unbound from the connector driver");
  // 连接器不可用也是一次状态变化：唤醒热插拔线程，让它把 DP 目标报告为断开。
  if (Conn->WakeEvent != NULL) {
    KeSetEvent(Conn->WakeEvent, IO_NO_INCREMENT, FALSE);
  }
}

// 绑定失败或发布被撤销时的收尾：按打开设备 → 登记目标通知 → 取接口 → 登记事件的反序释放。各指针为空表示
// 对应一步没有成功。这里用的都是本地副本；Conn 字段还没有发布，解绑只负责撤销代数，不会重复释放。
static VOID
RkgDpConnBindCleanup (_In_ RK3588USBC_DP_INTERFACE *Interface, _In_ BOOLEAN InterfaceHeld, _In_ BOOLEAN EventHeld,
                      _In_opt_ PVOID CallbackContext, _In_opt_ PVOID TargetNotify, _In_opt_ PFILE_OBJECT File)
{
  if (EventHeld != FALSE) {
    Interface->UnregisterEvent(Interface->Header.Context, CallbackContext);
  }
  if (InterfaceHeld != FALSE) {
    Interface->Header.InterfaceDereference(Interface->Header.Context);
  }
  if (TargetNotify != NULL) {
    (VOID)IoUnregisterPlugPlayNotificationEx(TargetNotify);
  }
  if (File != NULL) {
    ObDereferenceObject(File);
  }
}

// 交给 DP 控制器的 PHY 接口表：绑定时与连接器对象成对登记（RkgDpSetConnector），控制器只经它调下面三个包装。
static const RKG_DP_PHY_OPS RkgDpConnPhyOps = { RkgDpConnPhyPower, RkgDpConnPhySetRate, RkgDpConnPhySetVoltages };

// 绑定：按符号链接名打开连接器设备，取接口表，登记事件回调；没有活着的目标移除通知时同时登记。
// 真正的硬件动作全部在锁外做；发布只在 Started=1、仍无 Bound 且 BindSeq 未变时发生。Busy 的并发取消移除
// 会留下 BindRetry，本函数收尾后自己再试一次。返回 STATUS_SUCCESS 也包含" already bound / busy / stopped "
// 三类无需重试的到达通知；真正的失败返回对应状态码。
static NTSTATUS
RkgDpConnBind (_Inout_ RKG_DPCONN *Conn, _In_ PUNICODE_STRING LinkName)
{
  NTSTATUS finalStatus = STATUS_SUCCESS;

  for (;;) {
    RK3588USBC_DP_INTERFACE dpInterface;
    PFILE_OBJECT file = NULL;
    PDEVICE_OBJECT device = NULL;
    PVOID targetNotify = NULL;
    ULONG attemptSeq;
    BOOLEAN needTarget;
    BOOLEAN eventHeld = FALSE;
    BOOLEAN rundownOpened = FALSE;
    BOOLEAN publish;
    BOOLEAN retry;
    NTSTATUS status;
    uint32_t action;

    RtlZeroMemory(&dpInterface, sizeof(dpInterface));
    // 上一代解绑还在等 rundown 或释放文件时不能重建同一个 rundown，也不能开始新一次绑定。Unbinding 很短，
    // 绑定入口在 PASSIVE 的完成事件上等它收尾；不等待时新设备接口的到达通知会只留一个无人消费的 BindRetry。
    for (;;) {
      ExAcquireFastMutex(&Conn->Lock);
      if (Conn->Unbinding == FALSE) {
        ExReleaseFastMutex(&Conn->Lock);
        break;
      }
      ExReleaseFastMutex(&Conn->Lock);
      (VOID)KeWaitForSingleObject(&Conn->UnbindDone, Executive, KernelMode, FALSE, NULL);
    }
    ExAcquireFastMutex(&Conn->Lock);
    action = RkgDpCalcConnBindAction((Conn->Bound != FALSE) ? 1u : 0u,
                                     (Conn->Binding != FALSE || Conn->Unbinding != FALSE) ? 1u : 0u,
                                     (Conn->Started != FALSE) ? 1u : 0u);
    if (action != RKG_DPCONN_BIND_BEGIN) {
      if (action == RKG_DPCONN_BIND_BUSY) {
        Conn->BindRetry = TRUE;
      }
      ExReleaseFastMutex(&Conn->Lock);
      return STATUS_SUCCESS;
    }
    Conn->Binding = TRUE;
    Conn->BindAbort = FALSE;
    Conn->BindRetry = FALSE;
    Conn->BindSeq++;
    attemptSeq = Conn->BindSeq;
    needTarget = (Conn->TargetNotify == NULL) ? TRUE : FALSE;
    // 目标移除通知登记在接口发布之前。登记时刻起 QUERY/CANCEL/COMPLETE 都可能引用这一代；链路名必须在
    // 打开设备前就记入 Conn，否则登记后、发布前到达的 REMOVE_CANCELLED 会拿着空链路名，无法排入重绑。
    Conn->LinkName.Buffer = Conn->LinkBuffer;
    Conn->LinkName.MaximumLength = (USHORT)sizeof(Conn->LinkBuffer);
    Conn->LinkName.Length = 0;
    RtlCopyUnicodeString(&Conn->LinkName, LinkName);
    ExReleaseFastMutex(&Conn->Lock);

    status = IoGetDeviceObjectPointer(LinkName, FILE_READ_DATA | FILE_WRITE_DATA, &file, &device);
    if (!NT_SUCCESS(status)) {
      GpuLog('E', RKG_DPCONN_LOG " bind failed: open connector device (status 0x%08lx)", status);
    }
    // 先登记目标设备移除通知，再做查询接口与事件登记这两步慢操作。QUERY_REMOVE 到达时 BindAbort 立即使
    // 进行中的一代不发布；若只在收尾前一刻才登记，这个锁外窗口里的 QUERY/意外移除会对绑定不可见，可能把
    // 接口与文件发布到一个已经走远的设备上。
    if (NT_SUCCESS(status) && needTarget) {
      status = IoRegisterPlugPlayNotification(EventCategoryTargetDeviceChange, 0, file, Conn->DriverObject,
                                              RkgDpConnTargetChange, Conn, &targetNotify);
      if (!NT_SUCCESS(status)) {
        GpuLog('E', RKG_DPCONN_LOG " bind failed: register target notification (status 0x%08lx)", status);
      }
    }
    if (NT_SUCCESS(status)) {
      status = RkgDpConnQueryInterface(device, &dpInterface);
      if (NT_SUCCESS(status) && !RkgDpConnInterfaceUsable(&dpInterface)) {
        GpuLog('E', RKG_DPCONN_LOG " bind failed: interface table not usable (size %u, version %u, want %u and %u)",
               dpInterface.Header.Size, dpInterface.Header.Version, (ULONG)sizeof(dpInterface),
               RK3588USBC_DP_INTERFACE_VERSION);
        if (dpInterface.Header.InterfaceDereference != NULL) {
          dpInterface.Header.InterfaceDereference(dpInterface.Header.Context);
          RtlZeroMemory(&dpInterface, sizeof(dpInterface));
        }
        status = STATUS_REVISION_MISMATCH;
      } else if (!NT_SUCCESS(status)) {
        GpuLog('E', RKG_DPCONN_LOG " bind failed: query interface (status 0x%08lx)", status);
        RtlZeroMemory(&dpInterface, sizeof(dpInterface));   // 失败时不按半填的表释放
      }
    }
    if (NT_SUCCESS(status)) {
      status = dpInterface.RegisterEvent(dpInterface.Header.Context, RkgDpConnEvent, Conn);
      if (!NT_SUCCESS(status)) {
        GpuLog('E', RKG_DPCONN_LOG " bind failed: register event (status 0x%08lx)", status);
      } else {
        eventHeld = TRUE;
      }
    }

    // 发布判定。先重建 rundown（此刻 Unbinding=0：上一代接口调用的等待已经结束），再进 Conn->Lock 核代数。
    //  连接器对象指针在放锁之后交给 DP 控制器：它只是找到包装入口的优化，接口寿命不由它保护，因此 Conn->Lock
    // 保持叶子锁，不嵌进 Dp->Lock。
    if (NT_SUCCESS(status)) {
      ExReInitializeRundownProtection(&Conn->Rundown);
      rundownOpened = TRUE;
      ExAcquireFastMutex(&Conn->Lock);
      publish = (RkgDpCalcConnBindPublish((Conn->Started != FALSE) ? 1u : 0u, (Conn->Bound != FALSE) ? 1u : 0u,
                                          Conn->BindSeq, attemptSeq) != 0u)
                    ? TRUE
                    : FALSE;
      Conn->Binding = FALSE;
      if (publish != FALSE) {
        Conn->Interface = dpInterface;
        Conn->File = file;
        Conn->Device = device;
        if (targetNotify != NULL) {
          Conn->TargetNotify = targetNotify;
        }
        Conn->Bound = TRUE;
        Conn->BindAbort = FALSE;
        // 符号链接名已在打开设备前记入 Conn：登记后、发布前到达的取消移除也要能按它重绑。
      } else {
        Conn->BindAbort = FALSE;
      }
      retry = Conn->BindRetry;
      ExReleaseFastMutex(&Conn->Lock);
    } else {
      ExAcquireFastMutex(&Conn->Lock);
      Conn->Binding = FALSE;
      Conn->BindAbort = FALSE;
      retry = Conn->BindRetry;
      ExReleaseFastMutex(&Conn->Lock);
      publish = FALSE;
    }

    if (publish == FALSE) {
      // 发布被撤销时 rundown 已在上面重建： Bound 从未置 1，但可能未完成的查询已按未绑定很快离开；把它重新
      // 等回关闭态，下一代绑定才能再次重建。
      if (rundownOpened != FALSE) {
        ExWaitForRundownProtectionRelease(&Conn->Rundown);
      }
      // 本地副本收尾。QueryInterface 之后 dpInterface 非空即持有接口引用；RegisterEvent 成功才注销事件。
      RkgDpConnBindCleanup(&dpInterface, (dpInterface.Header.InterfaceDereference != NULL) ? TRUE : FALSE,
                           eventHeld, Conn, targetNotify, file);
      finalStatus = status;
    } else {
      // Conn 指针（与成对登记的 PhyOps）只是控制器找到包装入口的优化：接口是否真的可用由 Bound+rundown 在每次调用时复核。
      // 因此它不必与 Bound 的发布同一把锁写出；即使与紧随其后的解绑交错，旧指针也只能调到包装后得到
      // STATUS_DEVICE_NOT_READY，不会访问到已释放的接口表。Conn->Lock 保持叶子锁，不再反向嵌进 Dp->Lock。
      if (Conn->Dp != NULL) {
        RkgDpSetConnector(Conn->Dp, Conn, &RkgDpConnPhyOps);
      }
      Conn->Binds++;
      finalStatus = STATUS_SUCCESS;
      GpuLog('I', RKG_DPCONN_LOG " bound to the connector driver (interface version %u)",
             (ULONG)dpInterface.Header.Version);
      // 绑定之前发生的变化没有事件：唤醒热插拔线程，让它取一次状态。
      if (Conn->WakeEvent != NULL) {
        KeSetEvent(Conn->WakeEvent, IO_NO_INCREMENT, FALSE);
      }
    }

    if (retry == FALSE) {
      return finalStatus;
    }
    // 取消移除到达时上一次尝试还没收尾：那一类的调用方只留下了 BindRetry。现在本次已经收尾，立即按同一名称
    // 重试；重试的第一步仍会重新核 Started/Bound/Binding/Unbinding，Stop 或已绑定时不会再发布。
  }
}

// 注销目标设备的移除通知。
static VOID
RkgDpConnDropTargetNotify (_Inout_ RKG_DPCONN *Conn)
{
  PVOID notify;

  ExAcquireFastMutex(&Conn->Lock);
  notify = Conn->TargetNotify;
  Conn->TargetNotify = NULL;
  ExReleaseFastMutex(&Conn->Lock);
  if (notify != NULL) {
    (VOID)IoUnregisterPlugPlayNotificationEx(notify);
  }
}

// 设备接口的到达与离开。离开不在这里处理：解绑由目标设备的移除通知驱动，它先于接口离开到来。
static NTSTATUS
RkgDpConnInterfaceChange (_In_ PVOID NotificationStructure, _Inout_opt_ PVOID Context)
{
  PDEVICE_INTERFACE_CHANGE_NOTIFICATION change = (PDEVICE_INTERFACE_CHANGE_NOTIFICATION)NotificationStructure;
  RKG_DPCONN *conn = (RKG_DPCONN *)Context;

  if (conn != NULL && IsEqualGUID(&change->Event, &GUID_DEVICE_INTERFACE_ARRIVAL)) {
    (VOID)RkgDpConnBind(conn, change->SymbolicLinkName);
  }
  return STATUS_SUCCESS;
}

// 目标设备（连接器设备）的移除通知。
static NTSTATUS
RkgDpConnTargetChange (_In_ PVOID NotificationStructure, _Inout_opt_ PVOID Context)
{
  PTARGET_DEVICE_REMOVAL_NOTIFICATION change = (PTARGET_DEVICE_REMOVAL_NOTIFICATION)NotificationStructure;
  RKG_DPCONN *conn = (RKG_DPCONN *)Context;
  UNICODE_STRING linkName;
  WCHAR linkBuffer[260];

  if (conn == NULL) {
    return STATUS_SUCCESS;
  }
  if (IsEqualGUID(&change->Event, &GUID_TARGET_DEVICE_QUERY_REMOVE)) {
    // 放开设备，移除才能进行。通知句柄留着：还要收"取消"或"完成"。
    RkgDpConnUnbind(conn);
  } else if (IsEqualGUID(&change->Event, &GUID_TARGET_DEVICE_REMOVE_CANCELLED)) {
    // 按 Microsoft 的取消移除流程注销旧登记并重绑；重绑里会按新打开的文件对象登记新的通知。若另一次绑定
    // 正在收尾，Bind 只留 BindRetry，由那一次绑定的末尾补上这次重绑。
    RkgDpConnDropTargetNotify(conn);
    // 复制一份本地链路名再重绑：Bind 的开头会把 Conn->LinkBuffer 当目的缓冲重写，若直接传 Conn->LinkName
    // 就是让 RtlCopyUnicodeString 的源与目的重叠。
    RtlZeroMemory(&linkName, sizeof(linkName));
    ExAcquireFastMutex(&conn->Lock);
    linkName.Buffer = linkBuffer;
    linkName.MaximumLength = (USHORT)sizeof(linkBuffer);
    linkName.Length = 0;
    RtlCopyUnicodeString(&linkName, &conn->LinkName);
    ExReleaseFastMutex(&conn->Lock);
    if (linkName.Length != 0) {
      (VOID)RkgDpConnBind(conn, &linkName);
    }
  } else if (IsEqualGUID(&change->Event, &GUID_TARGET_DEVICE_REMOVE_COMPLETE)) {
    // 意外移除时没有"请求移除"，这里才是第一次得知：同样要解绑。
    RkgDpConnUnbind(conn);
    RkgDpConnDropTargetNotify(conn);
  }
  return STATUS_SUCCESS;
}

// 启动设备时调用：登记设备接口的到达通知，已经存在的接口立即收到一次到达。
// WakeEvent 是热插拔线程等待的事件；Dp 不为 NULL 时，绑定与解绑把连接对象交给 DP 控制器模块。
_Use_decl_annotations_
NTSTATUS
RkgDpConnStart (RKG_DPCONN *Conn, PDRIVER_OBJECT DriverObject, PKEVENT WakeEvent, RKG_DP *Dp)
{
  NTSTATUS status;

  RtlZeroMemory(Conn, sizeof(*Conn));
  ExInitializeFastMutex(&Conn->Lock);
  ExInitializeRundownProtection(&Conn->Rundown);
  // 初始即关闭：绑定还没发布前任何接口调用都不得进入；第一次成功发布时重建。
  ExWaitForRundownProtectionRelease(&Conn->Rundown);
  KeInitializeEvent(&Conn->UnbindDone, NotificationEvent, TRUE);
  Conn->DriverObject = DriverObject;
  Conn->WakeEvent = WakeEvent;
  Conn->Dp = Dp;
  Conn->Started = TRUE;
  status = IoRegisterPlugPlayNotification(EventCategoryDeviceInterfaceChange,
                                          PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
                                          (PVOID)&RkgDpConnInterfaceGuid, DriverObject, RkgDpConnInterfaceChange,
                                          Conn, &Conn->InterfaceNotify);
  if (!NT_SUCCESS(status)) {
    Conn->InterfaceNotify = NULL;
    Conn->Started = FALSE;
    GpuLog('E', RKG_DPCONN_LOG " start failed: register interface notification (status 0x%08lx)", status);
    return status;
  }
  GpuLog('I', RKG_DPCONN_LOG " waiting for the connector interface %s", RK3588USBC_DP_INTERFACE_GUID_TEXT);
  return STATUS_SUCCESS;
}

// 停止设备或移除时调用：先让 Started=0 并撤销进行中的绑定，再注销两个通知（Ex 版返回后不再有回调进来），
// 最后解绑。注销与解绑都不持 Conn->Lock；未完成绑定即使穿过了注销前的窗口，也会在发布判定里被代数或 Started 挡住。
_Use_decl_annotations_
VOID
RkgDpConnStop (RKG_DPCONN *Conn)
{
  PVOID notify;

  ExAcquireFastMutex(&Conn->Lock);
  Conn->Started = FALSE;
  Conn->BindRetry = FALSE;
  RkgDpConnRevokeBindingLocked(Conn);
  notify = Conn->InterfaceNotify;
  Conn->InterfaceNotify = NULL;
  ExReleaseFastMutex(&Conn->Lock);
  if (notify != NULL) {
    (VOID)IoUnregisterPlugPlayNotificationEx(notify);
  }
  RkgDpConnDropTargetNotify(Conn);
  RkgDpConnUnbind(Conn);
}

// 取本代接口表的快照：先拿 rundown，再在 Conn->Lock 内确认 Bound 并复制接口表。调用方在锁外用副本调接口，
// 结束后放 rundown。返回 TRUE 时调用方负责 ExReleaseRundownProtection。
static BOOLEAN
RkgDpConnAcquireInterface (_Inout_ RKG_DPCONN *Conn, _Out_ RK3588USBC_DP_INTERFACE *Interface)
{
  BOOLEAN bound = FALSE;

  if (Conn == NULL || Interface == NULL) {
    return FALSE;
  }
  if (!ExAcquireRundownProtection(&Conn->Rundown)) {
    return FALSE;
  }
  ExAcquireFastMutex(&Conn->Lock);
  bound = Conn->Bound;
  if (bound != FALSE) {
    *Interface = Conn->Interface;
  }
  ExReleaseFastMutex(&Conn->Lock);
  if (!bound) {
    ExReleaseRundownProtection(&Conn->Rundown);
    return FALSE;
  }
  return TRUE;
}

// 取连接器的状态快照。没有绑定或正在拆除时返回全 0 的快照（Available 为 0），调用方按连接器不可用处理。
_Use_decl_annotations_
VOID
RkgDpConnQueryState (RKG_DPCONN *Conn, RK3588USBC_DP_STATE *State)
{
  RK3588USBC_DP_INTERFACE dpInterface;

  RtlZeroMemory(State, sizeof(*State));
  State->Size = (uint32_t)sizeof(*State);
  State->Version = RK3588USBC_DP_STATE_VERSION;
  if (!RkgDpConnAcquireInterface(Conn, &dpInterface)) {
    return;
  }
  if (!NT_SUCCESS(dpInterface.QueryState(dpInterface.Header.Context, State))) {
    RtlZeroMemory(State, sizeof(*State));
    State->Size = (uint32_t)sizeof(*State);
    State->Version = RK3588USBC_DP_STATE_VERSION;
  }
  ExReleaseRundownProtection(&Conn->Rundown);
}

// 组合 PHY 上/下电。接口调用在锁外做；调用期间 rundown 阻止解绑释放接口表。
_Use_decl_annotations_
NTSTATUS
RkgDpConnPhyPower (RKG_DPCONN *Conn, BOOLEAN On)
{
  RK3588USBC_DP_INTERFACE dpInterface;
  NTSTATUS status;

  if (!RkgDpConnAcquireInterface(Conn, &dpInterface)) {
    return STATUS_DEVICE_NOT_READY;
  }
  status = (On != FALSE) ? dpInterface.DpPhyPowerOn(dpInterface.Header.Context)
                         : dpInterface.DpPhyPowerOff(dpInterface.Header.Context);
  ExReleaseRundownProtection(&Conn->Rundown);
  return status;
}

// 组合 PHY 设链路速率。RateMbps 的单位与接口契约相同（162000 kHz 传 1620）。
_Use_decl_annotations_
NTSTATUS
RkgDpConnPhySetRate (RKG_DPCONN *Conn, ULONG RateMbps, ULONG Lanes, ULONG Ssc)
{
  RK3588USBC_DP_INTERFACE dpInterface;
  NTSTATUS status;

  if (!RkgDpConnAcquireInterface(Conn, &dpInterface)) {
    return STATUS_DEVICE_NOT_READY;
  }
  status = dpInterface.DpPhySetRate(dpInterface.Header.Context, RateMbps, Lanes, Ssc);
  ExReleaseRundownProtection(&Conn->Rundown);
  return status;
}

// 组合 PHY 设摆幅与预加重。
_Use_decl_annotations_
NTSTATUS
RkgDpConnPhySetVoltages (RKG_DPCONN *Conn, ULONG Lanes, const UCHAR *Swing, const UCHAR *PreEmphasis)
{
  RK3588USBC_DP_INTERFACE dpInterface;
  NTSTATUS status;

  if (!RkgDpConnAcquireInterface(Conn, &dpInterface)) {
    return STATUS_DEVICE_NOT_READY;
  }
  status = dpInterface.DpPhySetVoltages(dpInterface.Header.Context, Lanes, Swing, PreEmphasis);
  ExReleaseRundownProtection(&Conn->Rundown);
  return status;
}
