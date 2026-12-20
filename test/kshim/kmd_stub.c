// kmd_stub.c：test_kmd_*.exe 共用的部分。
//   1. 驱动链接到、kshim 不实现的内核函数的桩。驱动整份链接（见 run-kshim.ps1），其中注册表、日志文件、ETW、
//      PnP 通知、令牌查询、系统线程与连续物理内存这些函数，在被测的状态机里要么不会调用，要么只用于外围（日志
//      落盘、诊断计数、权限判断）。每个桩写明替代的理由与返回值：
//        * 外围、在被测路径上会调用的：按系统"做不成"的正常返回值返回（例如注册表键不存在），驱动走自己已有的
//          失败分支，被测状态不受影响；
//        * 被测路径上不应调用的：报 "KSHIM-STUB" 违例退出，免得测试在不知情时依赖桩的行为。
//   2. 内存注册表：驱动经 IoOpenDriverRegistryKey 打开的参数键与持久状态键各一张表，缺省都"打不开"，用例用
//      KmdReg* 摆放内容（kmd_test.h）。服务键本身的 ZwOpenKey/ZwCreateKey 仍回"找不到"。
//   3. DbgPrintEx 截获驱动日志（kmd_test.h 的日志查找）。
//   4. 检查函数与适配器的建与拆（kmd_test.h）。
// 驱动源文件经 rk3588gpu.h 包含 ntddk.h，ddi.c 另包含 ntifs.h；本文件同样包含两者，桩的原型与 WDK 原件逐字一致。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include <ntifs.h>
#include "kmd_test.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

BOOLEAN g_KmdKnownDefects;

// 被测路径上不应调用的函数：报违例退出，写出函数名。
static DECLSPEC_NORETURN VOID Unexpected(const char *Api)
{
  kshim_fail("STUB", "%s: not expected on the paths these tests drive (kmd_stub.c has no model of it)", Api);
}

// ---- 1. 内核函数的桩 ---------------------------------------------------------------------------------------------------

// 驱动初始化表交给 dxgkrnl：只在 DriverEntry 里调用，测试直接调各 DDI 函数，不经过它。
NTSTATUS DxgkInitialize(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath, PDRIVER_INITIALIZATION_DATA DriverInitializationData)
{
  UNREFERENCED_PARAMETER(DriverObject);
  UNREFERENCED_PARAMETER(RegistryPath);
  UNREFERENCED_PARAMETER(DriverInitializationData);
  Unexpected("DxgkInitialize");
}

// ETW：驱动自己的 provider（etw.c）。注册失败时驱动不写 ETW 事件，只留文本日志（etw.c 的失败分支）；事件内容不是被测对象。
NTSTATUS EtwRegister(LPCGUID ProviderId, PETWENABLECALLBACK EnableCallback, PVOID CallbackContext, PREGHANDLE RegHandle)
{
  UNREFERENCED_PARAMETER(ProviderId);
  UNREFERENCED_PARAMETER(EnableCallback);
  UNREFERENCED_PARAMETER(CallbackContext);
  *RegHandle = 0;
  return STATUS_NOT_SUPPORTED;
}
NTSTATUS EtwUnregister(REGHANDLE RegHandle) { UNREFERENCED_PARAMETER(RegHandle); return STATUS_SUCCESS; }
NTSTATUS EtwSetInformation(REGHANDLE RegHandle, EVENT_INFO_CLASS InformationClass, PVOID EventInformation, ULONG InformationLength)
{
  UNREFERENCED_PARAMETER(RegHandle);
  UNREFERENCED_PARAMETER(InformationClass);
  UNREFERENCED_PARAMETER(EventInformation);
  UNREFERENCED_PARAMETER(InformationLength);
  return STATUS_NOT_SUPPORTED;
}
NTSTATUS EtwWriteTransfer(REGHANDLE RegHandle, PCEVENT_DESCRIPTOR EventDescriptor, LPCGUID ActivityId, LPCGUID RelatedActivityId,
  ULONG UserDataCount, PEVENT_DATA_DESCRIPTOR UserData)
{
  UNREFERENCED_PARAMETER(RegHandle);
  UNREFERENCED_PARAMETER(EventDescriptor);
  UNREFERENCED_PARAMETER(ActivityId);
  UNREFERENCED_PARAMETER(RelatedActivityId);
  UNREFERENCED_PARAMETER(UserDataCount);
  UNREFERENCED_PARAMETER(UserData);
  return STATUS_SUCCESS;
}

// 回调对象（电源状态等系统通知的订阅）：建不成时驱动不订阅，被测状态机不依赖这些通知。
NTSTATUS ExCreateCallback(PCALLBACK_OBJECT *CallbackObject, POBJECT_ATTRIBUTES ObjectAttributes, BOOLEAN Create, BOOLEAN AllowMultipleCallbacks)
{
  UNREFERENCED_PARAMETER(ObjectAttributes);
  UNREFERENCED_PARAMETER(Create);
  UNREFERENCED_PARAMETER(AllowMultipleCallbacks);
  *CallbackObject = NULL;
  return STATUS_OBJECT_NAME_NOT_FOUND;
}
PVOID ExRegisterCallback(PCALLBACK_OBJECT CallbackObject, PCALLBACK_FUNCTION CallbackFunction, PVOID CallbackContext)
{
  UNREFERENCED_PARAMETER(CallbackObject);
  UNREFERENCED_PARAMETER(CallbackFunction);
  UNREFERENCED_PARAMETER(CallbackContext);
  Unexpected("ExRegisterCallback");
}
VOID ExUnregisterCallback(PVOID CallbackRegistration) { UNREFERENCED_PARAMETER(CallbackRegistration); Unexpected("ExUnregisterCallback"); }
VOID ExNotifyCallback(PVOID CallbackObject, PVOID Argument1, PVOID Argument2)
{
  UNREFERENCED_PARAMETER(CallbackObject);
  UNREFERENCED_PARAMETER(Argument1);
  UNREFERENCED_PARAMETER(Argument2);
  Unexpected("ExNotifyCallback");
}

// ERESOURCE 的等待者数：驱动只把它写进诊断行（hwq.c 的调度停顿行）。kshim 的等待不排队、没有等待者计数，回 0。
ULONG ExGetExclusiveWaiterCount(PERESOURCE Resource) { UNREFERENCED_PARAMETER(Resource); return 0; }
ULONG ExGetSharedWaiterCount(PERESOURCE Resource) { UNREFERENCED_PARAMETER(Resource); return 0; }

// 与别的驱动（ACPI、I2C、HDMI 输入等外设）通信：找不到对方设备时驱动按"外设不在"处理。
NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING ObjectName, ACCESS_MASK DesiredAccess, PFILE_OBJECT *FileObject, PDEVICE_OBJECT *DeviceObject)
{
  UNREFERENCED_PARAMETER(ObjectName);
  UNREFERENCED_PARAMETER(DesiredAccess);
  *FileObject = NULL;
  *DeviceObject = NULL;
  return STATUS_OBJECT_NAME_NOT_FOUND;
}
PDEVICE_OBJECT IoGetAttachedDeviceReference(PDEVICE_OBJECT DeviceObject) { UNREFERENCED_PARAMETER(DeviceObject); Unexpected("IoGetAttachedDeviceReference"); }
PIRP IoBuildSynchronousFsdRequest(ULONG MajorFunction, PDEVICE_OBJECT DeviceObject, PVOID Buffer, ULONG Length, PLARGE_INTEGER StartingOffset,
  PKEVENT Event, PIO_STATUS_BLOCK IoStatusBlock)
{
  UNREFERENCED_PARAMETER(MajorFunction);
  UNREFERENCED_PARAMETER(DeviceObject);
  UNREFERENCED_PARAMETER(Buffer);
  UNREFERENCED_PARAMETER(Length);
  UNREFERENCED_PARAMETER(StartingOffset);
  UNREFERENCED_PARAMETER(Event);
  UNREFERENCED_PARAMETER(IoStatusBlock);
  Unexpected("IoBuildSynchronousFsdRequest");
}
NTSTATUS FASTCALL IofCallDriver(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
  UNREFERENCED_PARAMETER(DeviceObject);
  UNREFERENCED_PARAMETER(Irp);
  Unexpected("IofCallDriver");
}
NTSTATUS IoRegisterPlugPlayNotification(IO_NOTIFICATION_EVENT_CATEGORY EventCategory, ULONG EventCategoryFlags, PVOID EventCategoryData,
  PDRIVER_OBJECT DriverObject, PDRIVER_NOTIFICATION_CALLBACK_ROUTINE CallbackRoutine, PVOID Context, PVOID *NotificationEntry)
{
  UNREFERENCED_PARAMETER(EventCategory);
  UNREFERENCED_PARAMETER(EventCategoryFlags);
  UNREFERENCED_PARAMETER(EventCategoryData);
  UNREFERENCED_PARAMETER(DriverObject);
  UNREFERENCED_PARAMETER(CallbackRoutine);
  UNREFERENCED_PARAMETER(Context);
  *NotificationEntry = NULL;
  return STATUS_NOT_SUPPORTED;
}
NTSTATUS IoUnregisterPlugPlayNotificationEx(PVOID NotificationEntry)
{
  UNREFERENCED_PARAMETER(NotificationEntry);
  Unexpected("IoUnregisterPlugPlayNotificationEx");
}

// 进程对象：驱动只把它交给下面的令牌与映像名查询，不解引用。返回一个固定的不透明地址。
static UCHAR g_FakeProcess[64];
PEPROCESS IoGetCurrentProcess(VOID) { return (PEPROCESS)g_FakeProcess; }

// 令牌与映像名（ddi.c：Escape 的管理员判断、按映像名给上下文定优先级）。取不到令牌时驱动按"不是管理员"处理，
// 映像名取不到时用缺省优先级；被测的状态机不经过 Escape 的权限分支。
PACCESS_TOKEN PsReferencePrimaryToken(PEPROCESS Process) { UNREFERENCED_PARAMETER(Process); return NULL; }
VOID PsDereferencePrimaryToken(PACCESS_TOKEN PrimaryToken) { UNREFERENCED_PARAMETER(PrimaryToken); }
BOOLEAN SeTokenIsAdmin(PACCESS_TOKEN Token) { UNREFERENCED_PARAMETER(Token); return FALSE; }
NTSTATUS SeQueryInformationToken(PACCESS_TOKEN Token, TOKEN_INFORMATION_CLASS TokenInformationClass, PVOID *TokenInformation)
{
  UNREFERENCED_PARAMETER(Token);
  UNREFERENCED_PARAMETER(TokenInformationClass);
  *TokenInformation = NULL;
  return STATUS_NO_TOKEN;
}
NTSTATUS SeLocateProcessImageName(PEPROCESS Process, PUNICODE_STRING *pImageFileName)
{
  UNREFERENCED_PARAMETER(Process);
  *pImageFileName = NULL;
  return STATUS_NOT_FOUND;
}
// 主体上下文（ddi.c：Escape 现场复核调用线程的有效令牌）：捕获出来的上下文没有令牌，判定按"不是管理员"。
// 被测的状态机不经过 Escape 的权限分支；布局用 WDK 的 SECURITY_SUBJECT_CONTEXT，驱动只经宏取令牌指针。
VOID SeCaptureSubjectContext(PSECURITY_SUBJECT_CONTEXT SubjectContext)
{
  SubjectContext->ClientToken = NULL;    // 没有客户端令牌（没有模拟）
  SubjectContext->PrimaryToken = NULL;   // 也没有主令牌：判定按不是管理员，不留未初始化的指针
}
VOID SeLockSubjectContext(PSECURITY_SUBJECT_CONTEXT SubjectContext) { UNREFERENCED_PARAMETER(SubjectContext); }
VOID SeUnlockSubjectContext(PSECURITY_SUBJECT_CONTEXT SubjectContext) { UNREFERENCED_PARAMETER(SubjectContext); }
VOID SeReleaseSubjectContext(PSECURITY_SUBJECT_CONTEXT SubjectContext) { UNREFERENCED_PARAMETER(SubjectContext); }
// 特权检查（诊断 Escape 的调试特权）：回 FALSE，驱动按"调用者没有特权"拒绝。
BOOLEAN SeSinglePrivilegeCheck(LUID PrivilegeValue, KPROCESSOR_MODE PreviousMode)
{
  UNREFERENCED_PARAMETER(PrivilegeValue);
  UNREFERENCED_PARAMETER(PreviousMode);
  return FALSE;
}

// 系统线程（日志落盘线程、引擎调度线程、调频线程）：建不成时驱动走自己的失败分支（日志只在风险点落盘、写原因行）。
// 测试不运行这些常驻线程；需要并发的用例用 kshim_thread_start 自己起线程。
NTSTATUS PsCreateSystemThread(PHANDLE ThreadHandle, ULONG DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes, HANDLE ProcessHandle,
  PCLIENT_ID ClientId, PKSTART_ROUTINE StartRoutine, PVOID StartContext)
{
  UNREFERENCED_PARAMETER(DesiredAccess);
  UNREFERENCED_PARAMETER(ObjectAttributes);
  UNREFERENCED_PARAMETER(ProcessHandle);
  UNREFERENCED_PARAMETER(ClientId);
  UNREFERENCED_PARAMETER(StartRoutine);
  UNREFERENCED_PARAMETER(StartContext);
  *ThreadHandle = NULL;
  return STATUS_INSUFFICIENT_RESOURCES;
}
NTSTATUS PsTerminateSystemThread(NTSTATUS ExitStatus) { UNREFERENCED_PARAMETER(ExitStatus); Unexpected("PsTerminateSystemThread"); }
POBJECT_TYPE *PsThreadType;
NTSTATUS ObReferenceObjectByHandle(HANDLE Handle, ACCESS_MASK DesiredAccess, POBJECT_TYPE ObjectType, KPROCESSOR_MODE AccessMode, PVOID *Object,
  POBJECT_HANDLE_INFORMATION HandleInformation)
{
  UNREFERENCED_PARAMETER(Handle);
  UNREFERENCED_PARAMETER(DesiredAccess);
  UNREFERENCED_PARAMETER(ObjectType);
  UNREFERENCED_PARAMETER(AccessMode);
  UNREFERENCED_PARAMETER(Object);
  UNREFERENCED_PARAMETER(HandleInformation);
  Unexpected("ObReferenceObjectByHandle");
}
LONG_PTR FASTCALL ObfDereferenceObject(PVOID Object) { UNREFERENCED_PARAMETER(Object); Unexpected("ObfDereferenceObject"); }
NTSTATUS NTAPI ZwWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout)
{
  UNREFERENCED_PARAMETER(Handle);
  UNREFERENCED_PARAMETER(Alertable);
  UNREFERENCED_PARAMETER(Timeout);
  Unexpected("ZwWaitForSingleObject");
}

// 连续物理内存（mem.c 的 GPU 内存池，StartDevice 的硬件启动里分配）：测试不运行硬件启动。
PVOID MmAllocateContiguousNodeMemory(SIZE_T NumberOfBytes, PHYSICAL_ADDRESS LowestAcceptableAddress, PHYSICAL_ADDRESS HighestAcceptableAddress,
  PHYSICAL_ADDRESS BoundaryAddressMultiple, ULONG Protect, NODE_REQUIREMENT PreferredNode)
{
  UNREFERENCED_PARAMETER(NumberOfBytes);
  UNREFERENCED_PARAMETER(LowestAcceptableAddress);
  UNREFERENCED_PARAMETER(HighestAcceptableAddress);
  UNREFERENCED_PARAMETER(BoundaryAddressMultiple);
  UNREFERENCED_PARAMETER(Protect);
  UNREFERENCED_PARAMETER(PreferredNode);
  Unexpected("MmAllocateContiguousNodeMemory");
}
VOID MmFreeContiguousMemory(PVOID BaseAddress) { UNREFERENCED_PARAMETER(BaseAddress); Unexpected("MmFreeContiguousMemory"); }

// 注册表（log.c：服务键 Parameters 与持久状态键的读写、SavedLog）。
//   驱动的两处开关位置由系统按驱动对象给出，经 IoOpenDriverRegistryKey 打开：参数键（DriverRegKeyParameters，
//   驱动包 INF 写的缺省值）与持久状态键（DriverRegKeyPersistentState，驱动运行时写回的值）。主机上没有这两处真实的
//   键，这里各建一张内存表，句柄是 KMD_REG_KEY_BASE + 类型的小整数（不是 0 或 -1）。缺省两张表都"打不开"：与以前的
//   桩一致，驱动按"值不存在"取缺省值、写回按失败处理；用例要测读写时先调 KmdRegEnable(TRUE)，再用 KmdRegSetDword
//   摆放内容。每次 KmdCaseBegin 清空两张表并回到"打不开"。
//   ZwOpenKey、ZwCreateKey 打开的是服务键本身（读 ImagePath 与 SystemStartOptions 用），主机上没有服务键，仍回
//   "找不到"。
#define KMD_REG_KEY_BASE   0x1000u
#define KMD_REG_KEY_COUNT  2u
#define KMD_REG_MAX_VALUES 16u
#define KMD_REG_NAME_MAX   64u
#define KMD_REG_DATA_MAX   0x4000u
typedef struct _KMD_REG_VALUE {
  BOOLEAN Used;
  WCHAR   Name[KMD_REG_NAME_MAX];   // 以 NUL 结尾
  ULONG   Type;
  ULONG   Bytes;
  UCHAR   Data[KMD_REG_DATA_MAX];
} KMD_REG_VALUE;
typedef struct _KMD_REG_KEY {
  KMD_REG_VALUE Values[KMD_REG_MAX_VALUES];
  ULONG         Writes;             // ZwSetValueKey 成功的次数（测试核对写回落在哪个键）
} KMD_REG_KEY;
static KMD_REG_KEY g_RegKeys[KMD_REG_KEY_COUNT];
static BOOLEAN     g_RegEnabled;
// 设备硬件键的假子键（IoOpenDeviceRegistryKey → ZwCreateKey 的易失子键）：0 = 设备键（父），1 = 子键。
// 缺省关着（同原来一律 "找不到"），KmdDevRegEnable(TRUE) 的用例才走真注册表路径；子键按 REG_OPTION_VOLATILE 由
// KmdCaseBegin 清空，行为与真机整机重启消失一致。
#define KMD_DEVREG_KEY_BASE  0x2000u
#define KMD_DEVREG_KEY_COUNT 2u
static KMD_REG_KEY g_DevRegKeys[KMD_DEVREG_KEY_COUNT];
static BOOLEAN     g_DevRegEnabled;
static BOOLEAN     g_DevRegSubkeyOpen;

// 值名按 ASCII 大小写不敏感比较（注册表的规定）；驱动用的值名都是 ASCII。
static WCHAR KmdRegUpper(WCHAR C)
{
  return (C >= L'a' && C <= L'z') ? (WCHAR)(C - L'a' + L'A') : C;
}

static KMD_REG_KEY *KmdRegKeyOf(HANDLE Handle)
{
  ULONG_PTR V = (ULONG_PTR)Handle;

  if (V >= KMD_REG_KEY_BASE && V < KMD_REG_KEY_BASE + KMD_REG_KEY_COUNT) return &g_RegKeys[V - KMD_REG_KEY_BASE];
  if (V >= KMD_DEVREG_KEY_BASE && V < KMD_DEVREG_KEY_BASE + KMD_DEVREG_KEY_COUNT) {
    return &g_DevRegKeys[V - KMD_DEVREG_KEY_BASE];
  }
  return NULL;
}

// 名字比较：Stored 以 NUL 结尾，N 按 Length 给（不一定以 NUL 结尾）。
static BOOLEAN KmdRegSameName(const WCHAR *Stored, PUNICODE_STRING N)
{
  ULONG i;
  ULONG Chars = N->Length / sizeof(WCHAR);

  for (i = 0; i < Chars; i++) {
    if (Stored[i] == L'\0' || KmdRegUpper(Stored[i]) != KmdRegUpper(N->Buffer[i])) return FALSE;
  }
  return Stored[i] == L'\0';
}

static KMD_REG_VALUE *KmdRegFind(KMD_REG_KEY *Key, PUNICODE_STRING N)
{
  ULONG i;

  for (i = 0; i < KMD_REG_MAX_VALUES; i++) {
    if (Key->Values[i].Used && KmdRegSameName(Key->Values[i].Name, N)) return &Key->Values[i];
  }
  return NULL;
}

static KMD_REG_VALUE *KmdRegFindOrAdd(KMD_REG_KEY *Key, PUNICODE_STRING N)
{
  KMD_REG_VALUE *V = KmdRegFind(Key, N);
  ULONG          i;
  ULONG          Chars = N->Length / sizeof(WCHAR);

  if (V != NULL) return V;
  if (Chars >= KMD_REG_NAME_MAX) return NULL;
  for (i = 0; i < KMD_REG_MAX_VALUES; i++) {
    if (!Key->Values[i].Used) {
      Key->Values[i].Used = TRUE;
      memcpy(Key->Values[i].Name, N->Buffer, Chars * sizeof(WCHAR));
      Key->Values[i].Name[Chars] = L'\0';
      Key->Values[i].Type = 0;
      Key->Values[i].Bytes = 0;
      return &Key->Values[i];
    }
  }
  return NULL;
}

NTSTATUS IoOpenDriverRegistryKey(PDRIVER_OBJECT DriverObject, DRIVER_REGKEY_TYPE RegKeyType, ACCESS_MASK DesiredAccess,
  ULONG Flags, PHANDLE DriverRegKey)
{
  UNREFERENCED_PARAMETER(DriverObject);
  UNREFERENCED_PARAMETER(DesiredAccess);
  UNREFERENCED_PARAMETER(Flags);
  kshim_require_irql("IoOpenDriverRegistryKey", PASSIVE_LEVEL);
  *DriverRegKey = NULL;
  if (RegKeyType != DriverRegKeyParameters && RegKeyType != DriverRegKeyPersistentState) {
    return STATUS_INVALID_PARAMETER;
  }
  if (!g_RegEnabled) return STATUS_OBJECT_NAME_NOT_FOUND;
  *DriverRegKey = (HANDLE)(ULONG_PTR)(KMD_REG_KEY_BASE + (ULONG_PTR)RegKeyType);
  return STATUS_SUCCESS;
}

NTSTATUS ZwCreateKey(PHANDLE KeyHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes, ULONG TitleIndex, PUNICODE_STRING Class,
  ULONG CreateOptions, PULONG Disposition)
{
  UNREFERENCED_PARAMETER(DesiredAccess);
  UNREFERENCED_PARAMETER(TitleIndex);
  UNREFERENCED_PARAMETER(Class);
  *KeyHandle = NULL;
  if (g_DevRegEnabled && ObjectAttributes != NULL &&
      (ULONG_PTR)ObjectAttributes->RootDirectory == KMD_DEVREG_KEY_BASE) {
    // 设备键下的易失子键（REG_OPTION_VOLATILE）：同一次用例里第一次打开才清空（模拟新的一次开机），
    // 后续打开同一子键保留已写的值（驱动先写记录、之后每帧读回或另一个上下文读回）。
    UNREFERENCED_PARAMETER(CreateOptions);
    if (!g_DevRegSubkeyOpen) {
      RtlZeroMemory(&g_DevRegKeys[1], sizeof(g_DevRegKeys[1]));
      g_DevRegSubkeyOpen = TRUE;
      if (Disposition != NULL) *Disposition = REG_CREATED_NEW_KEY;
    } else if (Disposition != NULL) {
      *Disposition = REG_OPENED_EXISTING_KEY;
    }
    *KeyHandle = (HANDLE)(ULONG_PTR)(KMD_DEVREG_KEY_BASE + 1u);
    return STATUS_SUCCESS;
  }
  return STATUS_OBJECT_NAME_NOT_FOUND;
}
NTSTATUS ZwOpenKey(PHANDLE KeyHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes)
{
  UNREFERENCED_PARAMETER(DesiredAccess);
  UNREFERENCED_PARAMETER(ObjectAttributes);
  *KeyHandle = NULL;
  return STATUS_OBJECT_NAME_NOT_FOUND;
}
NTSTATUS ZwQueryValueKey(HANDLE KeyHandle, PUNICODE_STRING ValueName, KEY_VALUE_INFORMATION_CLASS KeyValueInformationClass, PVOID KeyValueInformation,
  ULONG Length, PULONG ResultLength)
{
  KMD_REG_KEY                    *Key = KmdRegKeyOf(KeyHandle);
  PKEY_VALUE_PARTIAL_INFORMATION  Out = (PKEY_VALUE_PARTIAL_INFORMATION)KeyValueInformation;
  KMD_REG_VALUE                  *V;
  ULONG                           Need;

  *ResultLength = 0;
  if (Key == NULL) return STATUS_INVALID_HANDLE;
  if (KeyValueInformationClass != KeyValuePartialInformation) return STATUS_INVALID_PARAMETER;
  V = KmdRegFind(Key, ValueName);
  if (V == NULL) return STATUS_OBJECT_NAME_NOT_FOUND;
  Need = (ULONG)FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + V->Bytes;
  if (Length < Need) {
    *ResultLength = Need;
    return STATUS_BUFFER_OVERFLOW;
  }
  Out->TitleIndex = 0;
  Out->Type = V->Type;
  Out->DataLength = V->Bytes;
  if (V->Bytes != 0) memcpy(Out->Data, V->Data, V->Bytes);
  *ResultLength = Need;
  return STATUS_SUCCESS;
}
NTSTATUS ZwSetValueKey(HANDLE KeyHandle, PUNICODE_STRING ValueName, ULONG TitleIndex, ULONG Type, PVOID Data, ULONG DataSize)
{
  KMD_REG_KEY   *Key = KmdRegKeyOf(KeyHandle);
  KMD_REG_VALUE *V;

  UNREFERENCED_PARAMETER(TitleIndex);
  if (Key == NULL) return STATUS_INVALID_HANDLE;
  if (DataSize > KMD_REG_DATA_MAX) return STATUS_INVALID_PARAMETER;
  V = KmdRegFindOrAdd(Key, ValueName);
  if (V == NULL) return STATUS_INSUFFICIENT_RESOURCES;
  V->Type = Type;
  V->Bytes = DataSize;
  if (DataSize != 0) memcpy(V->Data, Data, DataSize);
  Key->Writes++;
  return STATUS_SUCCESS;
}
// 删值（log.c 删过期的一次性撤销值）：没有这个值时回 STATUS_OBJECT_NAME_NOT_FOUND，与内核相同。
NTSTATUS ZwDeleteValueKey(HANDLE KeyHandle, PUNICODE_STRING ValueName)
{
  KMD_REG_KEY   *Key = KmdRegKeyOf(KeyHandle);
  KMD_REG_VALUE *V;

  kshim_require_irql("ZwDeleteValueKey", PASSIVE_LEVEL);
  if (Key == NULL) return STATUS_INVALID_HANDLE;
  V = KmdRegFind(Key, ValueName);
  if (V == NULL) return STATUS_OBJECT_NAME_NOT_FOUND;
  RtlZeroMemory(V, sizeof(*V));
  return STATUS_SUCCESS;
}
// 刷盘在内存表里没有对应动作：本键交出的句柄一律算成功，其余句柄照旧回无效。
NTSTATUS ZwFlushKey(HANDLE KeyHandle)
{
  return (KmdRegKeyOf(KeyHandle) != NULL) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}
// 句柄来自 IoOpenDriverRegistryKey 时关掉即可（内存表按类型存，没有引用计数）；其余句柄照内核对无效句柄的返回。
NTSTATUS ZwClose(HANDLE Handle)
{
  return (KmdRegKeyOf(Handle) != NULL) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

// ---- 内存注册表的测试接口（kmd_test.h 声明） ----
static KMD_REG_KEY *KmdRegKeyChecked(ULONG KeyType, const char *What)
{
  if (KeyType >= KMD_REG_KEY_COUNT) {
    kshim_fail("STUB", "%s: key type %lu (want 0 = Parameters, 1 = persistent state)", What, KeyType);
  }
  return &g_RegKeys[KeyType];
}

VOID KmdRegEnable(BOOLEAN Enable)
{
  g_RegEnabled = Enable;
}

VOID KmdRegClear(VOID)
{
  RtlZeroMemory(g_RegKeys, sizeof(g_RegKeys));
  RtlZeroMemory(g_DevRegKeys, sizeof(g_DevRegKeys));
  g_DevRegSubkeyOpen = FALSE;
}

VOID KmdDevRegEnable(BOOLEAN Enable)
{
  g_DevRegEnabled = Enable;
  g_DevRegSubkeyOpen = FALSE;
  RtlZeroMemory(g_DevRegKeys, sizeof(g_DevRegKeys));
}

ULONG KmdDevRegValue(PCWSTR Name, PVOID Buf, ULONG Cap)
{
  UNICODE_STRING N;
  KMD_REG_VALUE *V;

  RtlInitUnicodeString(&N, Name);
  V = KmdRegFind(&g_DevRegKeys[1], &N);
  if (V == NULL || V->Bytes > Cap) return 0u;
  if (Buf != NULL && V->Bytes != 0) memcpy(Buf, V->Data, V->Bytes);
  return V->Bytes;
}

BOOLEAN KmdDevRegSetValue(PCWSTR Name, ULONG Type, const VOID *Data, ULONG Bytes)
{
  UNICODE_STRING N;
  KMD_REG_VALUE *V;

  if (Bytes > KMD_REG_DATA_MAX) return FALSE;
  RtlInitUnicodeString(&N, Name);
  V = KmdRegFindOrAdd(&g_DevRegKeys[1], &N);
  if (V == NULL) return FALSE;
  g_DevRegSubkeyOpen = TRUE;
  V->Type = Type;
  V->Bytes = Bytes;
  if (Bytes != 0 && Data != NULL) memcpy(V->Data, Data, Bytes);
  return TRUE;
}

VOID KmdRegSetDword(ULONG KeyType, PCWSTR Name, ULONG Value)
{
  KMD_REG_KEY   *Key = KmdRegKeyChecked(KeyType, "KmdRegSetDword");
  UNICODE_STRING N;
  KMD_REG_VALUE *V;

  RtlInitUnicodeString(&N, Name);
  V = KmdRegFindOrAdd(Key, &N);
  if (V == NULL) kshim_fail("STUB", "KmdRegSetDword: no free value in key %lu for %ws", KeyType, Name);
  V->Type = REG_DWORD;
  V->Bytes = sizeof(ULONG);
  memcpy(V->Data, &Value, sizeof(Value));
}

BOOLEAN KmdRegGetDword(ULONG KeyType, PCWSTR Name, PULONG Value)
{
  KMD_REG_KEY   *Key = KmdRegKeyChecked(KeyType, "KmdRegGetDword");
  UNICODE_STRING N;
  KMD_REG_VALUE *V;

  RtlInitUnicodeString(&N, Name);
  V = KmdRegFind(Key, &N);
  if (V == NULL || V->Type != REG_DWORD || V->Bytes != sizeof(ULONG)) return FALSE;
  memcpy(Value, V->Data, sizeof(*Value));
  return TRUE;
}

BOOLEAN KmdRegHasValue(ULONG KeyType, PCWSTR Name)
{
  KMD_REG_KEY   *Key = KmdRegKeyChecked(KeyType, "KmdRegHasValue");
  UNICODE_STRING N;

  RtlInitUnicodeString(&N, Name);
  return (KmdRegFind(Key, &N) != NULL) ? TRUE : FALSE;
}

ULONG KmdRegWrites(ULONG KeyType)
{
  return KmdRegKeyChecked(KeyType, "KmdRegWrites")->Writes;
}

ULONG KmdRegValueCount(ULONG KeyType)
{
  KMD_REG_KEY *Key = KmdRegKeyChecked(KeyType, "KmdRegValueCount");
  ULONG        i;
  ULONG        N = 0;

  for (i = 0; i < KMD_REG_MAX_VALUES; i++) {
    if (Key->Values[i].Used) N++;
  }
  return N;
}
// 设备硬件键（dispout_core.c 的交还记录持久化经它打开）：主机垫片里没有设备实例，照上面几个桩的写法回"找不到"。
//   驱动因此按"读不到存储"走——写记录只记一次计数与一行 'W'，读记录回 0、那一行关联日志退回"没有交回记录"。
//   打包、解包与选用（读到旧值、读不到退回、两份都没有）是纯函数，由 test\core 的 hosttest_core 直接喂模拟的存储内容核对。
NTSTATUS IoOpenDeviceRegistryKey(PDEVICE_OBJECT DeviceObject, ULONG DevInstKeyType, ACCESS_MASK DesiredAccess, PHANDLE DeviceRegKey)
{
  UNREFERENCED_PARAMETER(DeviceObject);
  UNREFERENCED_PARAMETER(DevInstKeyType);
  UNREFERENCED_PARAMETER(DesiredAccess);
  *DeviceRegKey = NULL;
  if (!g_DevRegEnabled) return STATUS_OBJECT_NAME_NOT_FOUND;
  *DeviceRegKey = (HANDLE)(ULONG_PTR)KMD_DEVREG_KEY_BASE;
  return STATUS_SUCCESS;
}

// 日志文件（log.c 的落盘）：打不开时驱动只保留内存里的环形日志（测试经 DbgPrintEx 截获同样的行）。
// 写穿的观察：log.c 的同步落盘（GpuLogPersist / GpuLogPersistIfOpen）每次都会试开写穿文件，主机上没有那张盘，
//   于是每次都走到这里的 ZwCreateFile；异步落盘（GpuLogPersistAsync）只置位事件、不试开。用例据此核对"持某把锁期间
//   不做同步写穿"：KmdLogWatch 记下要盯的锁并清零计数，持着它时发生的试开另计一次。这些用例里 ZwCreateFile 只来自
//   日志落盘（固件从文件加载的路径要 Parameters\FirmwarePath，测试不摆这个值）。
static const VOID *volatile g_LogWatch;
static volatile LONG g_LogCreates;
static volatile LONG g_LogCreatesHeld;

VOID KmdLogWatch(const VOID *Lock)
{
  InterlockedExchange(&g_LogCreates, 0);
  InterlockedExchange(&g_LogCreatesHeld, 0);
  InterlockedExchangePointer((PVOID volatile *)&g_LogWatch, (PVOID)Lock);
}
ULONG KmdLogCreates(VOID) { return (ULONG)InterlockedCompareExchange(&g_LogCreates, 0, 0); }
ULONG KmdLogCreatesHeld(VOID) { return (ULONG)InterlockedCompareExchange(&g_LogCreatesHeld, 0, 0); }

NTSTATUS ZwCreateFile(PHANDLE FileHandle, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes, PIO_STATUS_BLOCK IoStatusBlock,
  PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions, PVOID EaBuffer, ULONG EaLength)
{
  PVOID Watch = InterlockedCompareExchangePointer((PVOID volatile *)&g_LogWatch, NULL, NULL);

  InterlockedIncrement(&g_LogCreates);
  if (Watch != NULL && kshim_lock_held_by_current(Watch)) {
    InterlockedIncrement(&g_LogCreatesHeld);
  }
  UNREFERENCED_PARAMETER(DesiredAccess);
  UNREFERENCED_PARAMETER(ObjectAttributes);
  UNREFERENCED_PARAMETER(AllocationSize);
  UNREFERENCED_PARAMETER(FileAttributes);
  UNREFERENCED_PARAMETER(ShareAccess);
  UNREFERENCED_PARAMETER(CreateDisposition);
  UNREFERENCED_PARAMETER(CreateOptions);
  UNREFERENCED_PARAMETER(EaBuffer);
  UNREFERENCED_PARAMETER(EaLength);
  *FileHandle = NULL;
  IoStatusBlock->Status = STATUS_OBJECT_PATH_NOT_FOUND;
  IoStatusBlock->Information = 0;
  return STATUS_OBJECT_PATH_NOT_FOUND;
}
NTSTATUS ZwWriteFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext, PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer,
  ULONG Length, PLARGE_INTEGER ByteOffset, PULONG Key)
{
  UNREFERENCED_PARAMETER(FileHandle);
  UNREFERENCED_PARAMETER(Event);
  UNREFERENCED_PARAMETER(ApcRoutine);
  UNREFERENCED_PARAMETER(ApcContext);
  UNREFERENCED_PARAMETER(IoStatusBlock);
  UNREFERENCED_PARAMETER(Buffer);
  UNREFERENCED_PARAMETER(Length);
  UNREFERENCED_PARAMETER(ByteOffset);
  UNREFERENCED_PARAMETER(Key);
  Unexpected("ZwWriteFile");
}
NTSTATUS ZwReadFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext, PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer,
  ULONG Length, PLARGE_INTEGER ByteOffset, PULONG Key)
{
  UNREFERENCED_PARAMETER(FileHandle);
  UNREFERENCED_PARAMETER(Event);
  UNREFERENCED_PARAMETER(ApcRoutine);
  UNREFERENCED_PARAMETER(ApcContext);
  UNREFERENCED_PARAMETER(IoStatusBlock);
  UNREFERENCED_PARAMETER(Buffer);
  UNREFERENCED_PARAMETER(Length);
  UNREFERENCED_PARAMETER(ByteOffset);
  UNREFERENCED_PARAMETER(Key);
  Unexpected("ZwReadFile");
}
NTSTATUS ZwQueryInformationFile(HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
  FILE_INFORMATION_CLASS FileInformationClass)
{
  UNREFERENCED_PARAMETER(FileHandle);
  UNREFERENCED_PARAMETER(IoStatusBlock);
  UNREFERENCED_PARAMETER(FileInformation);
  UNREFERENCED_PARAMETER(Length);
  UNREFERENCED_PARAMETER(FileInformationClass);
  Unexpected("ZwQueryInformationFile");
}
NTSTATUS ZwSetInformationFile(HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
  FILE_INFORMATION_CLASS FileInformationClass)
{
  UNREFERENCED_PARAMETER(FileHandle);
  UNREFERENCED_PARAMETER(IoStatusBlock);
  UNREFERENCED_PARAMETER(FileInformation);
  UNREFERENCED_PARAMETER(Length);
  UNREFERENCED_PARAMETER(FileInformationClass);
  Unexpected("ZwSetInformationFile");
}
NTSTATUS ZwFlushBuffersFile(HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock)
{
  UNREFERENCED_PARAMETER(FileHandle);
  UNREFERENCED_PARAMETER(IoStatusBlock);
  Unexpected("ZwFlushBuffersFile");
}

// ---- 2. 驱动日志的截获 --------------------------------------------------------------------------------------------------
// GpuLogWrite 每写一行先调 DbgPrintEx(…, "rk3588gpu: %s", 行)。行号单调增加，环里保留最近 KMD_LOG_LINES 行；
// 多个线程同时写时各占一个行号（互锁），读只在被测操作结束之后进行。
static char g_LogRing[KMD_LOG_LINES][KMD_LOG_WIDTH];
static volatile LONG g_LogNext;      // 下一行的行号
static ULONG g_CaseLog;              // 本用例开始时的行号

ULONG DbgPrintEx(ULONG ComponentId, ULONG Level, PCSTR Format, ...)
{
  char buf[KMD_LOG_WIDTH + 32];
  va_list ap;
  UNREFERENCED_PARAMETER(ComponentId);
  UNREFERENCED_PARAMETER(Level);
  va_start(ap, Format);
  _vsnprintf_s(buf, sizeof buf, _TRUNCATE, Format, ap);
  va_end(ap);
  const char *s = strncmp(buf, "rk3588gpu: ", 11) == 0 ? buf + 11 : buf;
  size_t n = strlen(s);
  while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) n--;
  LONG line = InterlockedIncrement(&g_LogNext) - 1;
  char *dst = g_LogRing[(ULONG)line % KMD_LOG_LINES];
  if (n >= KMD_LOG_WIDTH) n = KMD_LOG_WIDTH - 1;
  memcpy(dst, s, n);
  dst[n] = '\0';
  return 0;
}

ULONG KmdLogMark(VOID) { return (ULONG)g_LogNext; }

static ULONG LogFirst(ULONG From)
{
  ULONG next = (ULONG)g_LogNext;
  if (next > KMD_LOG_LINES && From < next - KMD_LOG_LINES) From = next - KMD_LOG_LINES;   // 已被覆盖的行不再查
  return From;
}

const char *KmdLogFind(ULONG From, const char *Needle)
{
  ULONG next = (ULONG)g_LogNext;
  for (ULONG i = LogFirst(From); i < next; i++) {
    const char *l = g_LogRing[i % KMD_LOG_LINES];
    if (strstr(l, Needle)) return l;
  }
  return NULL;
}

ULONG KmdLogLine(ULONG From, const char *Needle)
{
  ULONG next = (ULONG)g_LogNext;
  for (ULONG i = LogFirst(From); i < next; i++) {
    if (strstr(g_LogRing[i % KMD_LOG_LINES], Needle)) return i;
  }
  return KMD_LOG_NOT_FOUND;
}

ULONG KmdLogCount(ULONG From, const char *Needle)
{
  ULONG next = (ULONG)g_LogNext, n = 0;
  for (ULONG i = LogFirst(From); i < next; i++) if (strstr(g_LogRing[i % KMD_LOG_LINES], Needle)) n++;
  return n;
}

VOID KmdLogDump(ULONG From, ULONG Max)
{
  ULONG next = (ULONG)g_LogNext;
  ULONG first = LogFirst(From);
  if (next - first > Max) first = next - Max;
  for (ULONG i = first; i < next; i++) printf("  log %s\n", g_LogRing[i % KMD_LOG_LINES]);
}

// ---- 3. 检查函数与适配器 ------------------------------------------------------------------------------------------------
static ULONG g_Ok, g_Bad;

BOOLEAN KmdInit(int Argc, char **Argv)
{
  setvbuf(stdout, NULL, _IONBF, 0);   // 与 ASan 写到 stderr 的报告按先后交错
  for (int i = 1; i < Argc; i++) {
    if (strcmp(Argv[i], "--known-defects") == 0) g_KmdKnownDefects = TRUE;
    else { printf("usage: %s [--known-defects]\n", Argv[0]); return FALSE; }
  }
  return TRUE;
}

VOID KmdCheck(BOOLEAN Cond, const char *Expr, const char *Fmt, ...)
{
  char what[512];
  va_list ap;
  va_start(ap, Fmt);
  _vsnprintf_s(what, sizeof what, _TRUNCATE, Fmt, ap);
  va_end(ap);
  if (Cond) { g_Ok++; printf("  ok   %s\n", what); return; }
  g_Bad++;
  printf("  FAIL %s: %s\n", what, Expr);
  KmdLogDump(g_CaseLog, 12);
}

VOID KmdSkipKnown(const char *Case, const char *What) { printf("SKIP %s: known driver defect %s\n", Case, What); }

int KmdFinish(const char *Prog)
{
  printf("%s: %lu ok, %lu FAIL\n", Prog, g_Ok, g_Bad);
  printf("RESULT: %s\n", g_Bad ? "FAIL" : "PASS");
  return g_Bad ? 1 : 0;
}

VOID KmdCaseBegin(const char *Name)
{
  kshim_case_begin(Name);
  KmdRegClear();
  g_RegEnabled = FALSE;
  g_DevRegEnabled = FALSE;
  g_CaseLog = KmdLogMark();
}

VOID KmdCaseEnd(VOID) { kshim_case_end(); }

// PDO：驱动只把它交给 IoAllocateWorkItem、IoInitializeWorkItem 一类调用（kshim 只记下指针），不解引用。
static DEVICE_OBJECT g_Pdo;

PGPU_DEVICE KmdDevAdd(VOID)
{
  PVOID ctx = NULL;
  NTSTATUS st = RkgDxgkAddDevice(&g_Pdo, &ctx);
  if (!NT_SUCCESS(st) || ctx == NULL) kshim_fail("STUB", "RkgDxgkAddDevice returned 0x%08lx, context %p", st, ctx);
  return (PGPU_DEVICE)ctx;
}

VOID KmdDevRemove(PGPU_DEVICE Dev)
{
  NTSTATUS st = RkgDxgkRemoveDevice(Dev);
  if (!NT_SUCCESS(st)) kshim_fail("STUB", "RkgDxgkRemoveDevice(%p) returned 0x%08lx", Dev, st);
}

// ---- 4. 系统回调表里中断上报的三项 ------------------------------------------------------------------------------------
// 同步执行在 DIRQL 上跑驱动给的例程（与 ISR 互斥由单线程保证）；上报中断按次序记下；排 DPC 只计数，DPC 由测试自己调。
static DXGKARGCB_NOTIFY_INTERRUPT_DATA g_Notify[KMD_NOTIFY_MAX];
static volatile LONG g_NotifyCount;
static volatile LONG g_DpcQueued;

typedef struct { PKSYNCHRONIZE_ROUTINE Fn; PVOID Ctx; BOOLEAN Ret; } KMD_SYNC;

static VOID SyncAtDirql(PVOID P)
{
  KMD_SYNC *s = (KMD_SYNC *)P;
  s->Ret = s->Fn(s->Ctx);
}

static NTSTATUS APIENTRY FakeSynchronizeExecution(HANDLE DeviceHandle, PKSYNCHRONIZE_ROUTINE Routine, PVOID Context, ULONG MessageNumber,
  PBOOLEAN ReturnValue)
{
  UNREFERENCED_PARAMETER(DeviceHandle);
  UNREFERENCED_PARAMETER(MessageNumber);
  KMD_SYNC s = { Routine, Context, FALSE };
  if (KeGetCurrentIrql() >= KSHIM_DIRQL) SyncAtDirql(&s);
  else kshim_run_at_irql(KSHIM_DIRQL, SyncAtDirql, &s);
  *ReturnValue = s.Ret;
  return STATUS_SUCCESS;
}

// 多平面通知（类型 CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2）的逐层表在驱动 DPC 的栈上：记下时连表拷一份，记录里的指针
// 改指这份拷贝，测试在 DPC 返回之后照样能读。
static DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 g_NotifyInfo2[KMD_NOTIFY_MAX][KMD_NOTIFY_PLANES];

static VOID APIENTRY CALLBACK FakeNotifyInterrupt(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARGCB_NOTIFY_INTERRUPT_DATA Data)
{
  UNREFERENCED_PARAMETER(hAdapter);
  LONG n = InterlockedIncrement(&g_NotifyCount) - 1;
  if (n >= (LONG)KMD_NOTIFY_MAX) return;
  g_Notify[n] = *Data;
  if (Data->InterruptType == DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2) {
    UINT c = Data->CrtcVsyncWithMultiPlaneOverlay2.MultiPlaneOverlayVsyncInfoCount;
    if (c > KMD_NOTIFY_PLANES) kshim_fail("STUB", "CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 with %u layer(s), more than %u", c, KMD_NOTIFY_PLANES);
    for (UINT i = 0; i < c; i++) g_NotifyInfo2[n][i] = Data->CrtcVsyncWithMultiPlaneOverlay2.pMultiPlaneOverlayVsyncInfo[i];
    g_Notify[n].CrtcVsyncWithMultiPlaneOverlay2.pMultiPlaneOverlayVsyncInfo = g_NotifyInfo2[n];
  }
}

static BOOLEAN APIENTRY FakeQueueDpc(HANDLE DeviceHandle)
{
  UNREFERENCED_PARAMETER(DeviceHandle);
  InterlockedIncrement(&g_DpcQueued);
  return TRUE;
}

VOID KmdIfaceInstall(PGPU_DEVICE Dev)
{
  Dev->DxgkDeviceHandle = (HANDLE)Dev;
  Dev->Iface.DeviceHandle = (HANDLE)Dev;
  Dev->Iface.DxgkCbSynchronizeExecution = FakeSynchronizeExecution;
  Dev->Iface.DxgkCbNotifyInterrupt = FakeNotifyInterrupt;
  Dev->Iface.DxgkCbQueueDpc = FakeQueueDpc;
  g_NotifyCount = 0;
  g_DpcQueued = 0;
}

ULONG KmdNotifyCount(VOID) { return (ULONG)g_NotifyCount; }
const DXGKARGCB_NOTIFY_INTERRUPT_DATA *KmdNotifyAt(ULONG Index) { return Index < KMD_NOTIFY_MAX && Index < (ULONG)g_NotifyCount ? &g_Notify[Index] : NULL; }
ULONG KmdDpcQueued(VOID) { return (ULONG)g_DpcQueued; }
