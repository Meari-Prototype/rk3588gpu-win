// rk3588regpeek.c：只读寄存器读取驱动的入口、根设备的建立与唯一的读请求。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HLP-DIAG
//
// 本驱动不依赖 GPU 驱动，GPU 设备停用后仍能读 CRU、PMU1 与两个 HDMI 控制器：设备是 devgen 建的根设备
// （硬件 ID Root\RK3588REGPEEK），由 INF 绑定本驱动。一个 IOCTL 只读一段 32 位寄存器：每次请求用
// MmMapIoSpaceEx(PAGE_READWRITE | PAGE_NOCACHE) 映射、READ_REGISTER_ULONG 逐字读、读完解除映射；没有写入口，
// 其余请求一律拒绝。读 HDMI 控制器窗口之前，先查整段是否覆盖 regpeek_calc.h 名单里不读的偏移，再按判定表读
// PMU1 与 CRU 的七项，整段越过 CMU_STATUS 时再读控制器的 CMU_STATUS 核对时钟；任何一步不满足都拒绝，且不读
// 请求的寄存器。读两个 I2S 控制器窗口之前，先读判定表前三项（PD_VO1 上电、VO1 不在空闲、VO1 行的时钟门），
// 再读本控制器的 HCLK 门与 HCLK 复位，全部满足才读。读 USB-DP PHY0 的 PMA 窗口之前，先读 CRU 里 PHY0 的两个
// 时钟门与两个 APB 复位，全部满足才读。
//
// 拒绝时回复里写出原因码、读到的判定寄存器与累计计数；同一原因只在调试输出（DbgPrintEx）里写第一次，
// 之后只计数（见 regpeek_ioctl.h 的 Requests、RefusedTotal）。
#include <ntddk.h>
#include <wdf.h>

#include "regpeekversion.h"   /* REGPEEK_VER_STRING：出包脚本写的单一版本源；须在 regpeek_ioctl.h 之前包含，
                              其 REGPEEK_DRIVER_VERSION 由 regpeek_ioctl.h 的 #ifndef 吸收 */
#include "regpeek_calc.h"

#define REGPEEK_POOL_TAG 'kPrR'

// 回复的布局是工具解码的依据，这里核对大小与偏移（改布局时同时改 tools/regpeek.ps1 与版本号）。
C_ASSERT(sizeof(REGPEEK_READ_IN) == 16u);
C_ASSERT(sizeof(REGPEEK_CHECK) == 20u);
C_ASSERT(sizeof(REGPEEK_REPLY) == 436u);
C_ASSERT(REGPEEK_MAX_WORDS == 64u);
C_ASSERT(REGPEEK_CHECK_COUNT == 7u);
C_ASSERT(REGPEEK_IOCTL_READ == 0x00222400u);

typedef struct _REGPEEK_DEVICE {
  WDFDEVICE Device;
  uint32_t  Requests;                          // 收到的读请求数
  uint32_t  RefusedTotal;                      // 其中被拒绝的次数
  uint32_t  ReasonCounts[REGPEEK_REFUSE_KIND_COUNT];  // 每种拒绝原因的累计次数
  uint32_t  OtherRequests;                     // 非读请求的个数（只有第一次写调试输出）
} REGPEEK_DEVICE;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(REGPEEK_DEVICE, RegpeekDeviceGet)

DRIVER_INITIALIZE DriverEntry;

// 读一个 32 位寄存器。映射失败返回 FALSE。判定表的寄存器都在 PMU1 与 CRU，两个窗口任何时候读都安全；
// HDMI 控制器的 CMU_STATUS 只在判定表七项都满足之后才经这里读。
static BOOLEAN
RegpeekReadWord (uint32_t Address, uint32_t *Value)
{
  PHYSICAL_ADDRESS Physical;
  volatile ULONG  *Mapped;

  Physical.QuadPart = (LONGLONG)Address;
  Mapped = (volatile ULONG *)MmMapIoSpaceEx(Physical, sizeof(ULONG), PAGE_READWRITE | PAGE_NOCACHE);
  if (Mapped == NULL) {
    return FALSE;
  }
  *Value = READ_REGISTER_ULONG((PULONG)Mapped);
  MmUnmapIoSpace((PVOID)Mapped, sizeof(ULONG));
  return TRUE;
}

// 读请求的一段。窗口检查已通过，Count 个 4 字节字整段在一个窗口内。
static BOOLEAN
RegpeekReadWords (uint32_t Address, uint32_t Count, uint32_t *Values)
{
  PHYSICAL_ADDRESS Physical;
  volatile ULONG  *Mapped;
  uint32_t        Index;

  Physical.QuadPart = (LONGLONG)Address;
  Mapped = (volatile ULONG *)MmMapIoSpaceEx(Physical, (SIZE_T)Count * sizeof(ULONG),
                                            PAGE_READWRITE | PAGE_NOCACHE);
  if (Mapped == NULL) {
    return FALSE;
  }
  for (Index = 0; Index < Count; Index++) {
    Values[Index] = READ_REGISTER_ULONG((PULONG)&Mapped[Index]);
  }
  MmUnmapIoSpace((PVOID)Mapped, (SIZE_T)Count * sizeof(ULONG));
  return TRUE;
}

// 记一次拒绝的累计：RefusedTotal 与按原因分开的计数都加 1。返回 1 表示这个原因是第一次出现，
// 只有这一次写调试输出；之后只计数（拒绝要写原因：原因码与判定用的寄存器）。
static int
RegpeekFirstRefusal (REGPEEK_DEVICE *Ctx, uint32_t Reason)
{
  int first = 0;

  Ctx->RefusedTotal++;
  if (Reason < REGPEEK_REFUSE_KIND_COUNT) {
    first = (Ctx->ReasonCounts[Reason] == 0u) ? 1 : 0;
    Ctx->ReasonCounts[Reason]++;
  }
  return first;
}

// 把拒绝写进回复。出参不存在（过短）时调用方不走这里，只记 RegpeekFirstRefusal 的计数。
static void
RegpeekSetRefused (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Reason)
{
  Reply->Result = REGPEEK_RESULT_REFUSED;
  Reply->Reason = Reason;
  Reply->RefusedTotal = Ctx->RefusedTotal;
}

// 记一次因某个寄存器的读数不满足而拒绝：写回复，同一原因只在第一次写调试输出，带上地址、字数、窗口与
// 那个寄存器的名字、原值、掩码与要求值。
static void
RegpeekRefuseRegister (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Reason, uint32_t Address,
                       uint32_t Count, uint32_t Window, const char *Register, uint32_t Value, uint32_t Mask,
                       uint32_t Want)
{
  int first = RegpeekFirstRefusal(Ctx, Reason);

  RegpeekSetRefused(Ctx, Reply, Reason);
  if (first == 0) {
    return;
  }
  DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
             "rk3588regpeek: refused (%s): address 0x%08X, count %u, window %s, "
             "%s=0x%08X mask 0x%08X want 0x%08X\n",
             RegpeekReasonName(Reason), Address, Count, RegpeekWindowName(Window),
             Register, Value, Mask, Want);
}

// 记一次拒绝：写回复，同一原因只在第一次写调试输出，带上地址、字数、窗口与（判定失败时）那一项的
// 寄存器名、原值、掩码与要求值。
static void
RegpeekRefuse (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Reason,
               uint32_t Address, uint32_t Count, uint32_t Window, int CheckIndex)
{
  int first;

  if (CheckIndex >= 0 && (uint32_t)CheckIndex < REGPEEK_CHECK_COUNT) {
    const REGPEEK_CHECK *check = &Reply->Checks[CheckIndex];

    RegpeekRefuseRegister(Ctx, Reply, Reason, Address, Count, Window, RegpeekChecks[CheckIndex].Name,
                          check->Value, check->Mask, check->Want);
    return;
  }
  first = RegpeekFirstRefusal(Ctx, Reason);
  RegpeekSetRefused(Ctx, Reply, Reason);
  if (first != 0) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (%s): address 0x%08X, count %u, window %s\n",
               RegpeekReasonName(Reason), Address, Count, RegpeekWindowName(Window));
  }
}

// 判定表前 Items 项的判定：HDMI 窗口七项，I2S 窗口前三项。读数按表的下标写进回复的 Checks。
// 全部满足返回 TRUE；否则把第一项不满足的原因写进回复并返回 FALSE。
static BOOLEAN
RegpeekCheckTable (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Address, uint32_t Count,
                   uint32_t Window, uint32_t Items)
{
  uint32_t Values[REGPEEK_CHECK_COUNT];
  uint32_t Index;
  int      Failed;

  if (Items > REGPEEK_CHECK_COUNT) {
    Items = REGPEEK_CHECK_COUNT;
  }
  Reply->CheckCount = 0u;
  for (Index = 0u; Index < Items; Index++) {
    const REGPEEK_CHECK_DEF *def = &RegpeekChecks[Index];
    REGPEEK_CHECK *check = &Reply->Checks[Index];
    uint32_t value = 0u;

    check->Index = Index;
    check->Address = def->Address;
    check->Mask = def->Mask;
    check->Want = def->Want;
    check->Value = 0u;
    if (!RegpeekReadWord(def->Address, &value)) {
      RegpeekRefuse(Ctx, Reply, REGPEEK_REFUSE_MAP_FAILED, Address, Count, Window, (int)Index);
      return FALSE;
    }
    check->Value = value;
    Values[Index] = value;
    Reply->CheckCount = Index + 1u;
  }

  Failed = RegpeekFirstFailedOf(Values, Items);
  if (Failed >= 0) {
    RegpeekRefuse(Ctx, Reply, RegpeekChecks[Failed].Reason, Address, Count, Window, Failed);
    return FALSE;
  }
  return TRUE;
}

// I2S 窗口：判定表前三项满足之后，再核对本控制器的 HCLK 门与 HCLK 域复位。两项的读数不进回复（回复的
// Checks 与判定表同序），不满足时写进调试输出。全部满足返回 TRUE。
static BOOLEAN
RegpeekCheckI2s (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Address, uint32_t Count, uint32_t Window)
{
  const REGPEEK_CHECK_DEF *own = RegpeekI2sOwnChecks(Window);
  uint32_t Index;

  if (!RegpeekCheckTable(Ctx, Reply, Address, Count, Window, REGPEEK_CHECK_VO1_COMMON_COUNT)) {
    return FALSE;
  }
  if (own == NULL) {
    return TRUE;
  }
  for (Index = 0u; Index < REGPEEK_I2S_OWN_CHECK_COUNT; Index++) {
    uint32_t value = 0u;

    if (!RegpeekReadWord(own[Index].Address, &value)) {
      RegpeekRefuse(Ctx, Reply, REGPEEK_REFUSE_MAP_FAILED, Address, Count, Window, -1);
      return FALSE;
    }
    if (!RegpeekCheckSatisfied(&own[Index], value)) {
      RegpeekRefuseRegister(Ctx, Reply, own[Index].Reason, Address, Count, Window, own[Index].Name, value,
                            own[Index].Mask, own[Index].Want);
      return FALSE;
    }
  }
  return TRUE;
}

// USB-DP PHY0 的 PMA 窗口：先读 CRU 里 PHY0 的两个时钟门与两个 APB 复位，全部满足返回 TRUE。四项的读数不进回复
// （回复的 Checks 与判定表同序），不满足时把第一项不满足的寄存器名、读数、掩码与要求值写进调试输出。
static BOOLEAN
RegpeekCheckUdphy (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Address, uint32_t Count, uint32_t Window)
{
  uint32_t Values[REGPEEK_UDPHY_CHECK_COUNT];
  uint32_t Index;
  int      Failed;

  for (Index = 0u; Index < REGPEEK_UDPHY_CHECK_COUNT; Index++) {
    Values[Index] = 0u;
    if (!RegpeekReadWord(RegpeekUdphyChecks[Index].Address, &Values[Index])) {
      RegpeekRefuse(Ctx, Reply, REGPEEK_REFUSE_MAP_FAILED, Address, Count, Window, -1);
      return FALSE;
    }
  }
  Failed = RegpeekUdphyFirstFailed(Values);
  if (Failed >= 0) {
    const REGPEEK_CHECK_DEF *def = &RegpeekUdphyChecks[Failed];

    RegpeekRefuseRegister(Ctx, Reply, def->Reason, Address, Count, Window, def->Name, Values[Failed], def->Mask,
                          def->Want);
    return FALSE;
  }
  return TRUE;
}

// 请求的整段覆盖 HDMI 控制器里不读的偏移时拒绝。不读任何寄存器，回复里 CheckCount 为 0。
static BOOLEAN
RegpeekCheckHdmiOffsets (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Address, uint32_t Count,
                         uint32_t Window)
{
  uint32_t offset = Address - (uint32_t)RegpeekWindows[Window].Base;
  uint32_t noRead = RegpeekHdmiNoReadOffset(offset, Count);

  if (noRead == REGPEEK_OFFSET_NONE) {
    return TRUE;
  }
  if (RegpeekFirstRefusal(Ctx, REGPEEK_REFUSE_HDMI_NO_READ) != 0) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (%s): address 0x%08X, count %u, window %s covers offset 0x%03X "
               "(reading it hangs the bus, raises a bus error or starts a soft reset)\n",
               RegpeekReasonName(REGPEEK_REFUSE_HDMI_NO_READ), Address, Count, RegpeekWindowName(Window), noRead);
  }
  RegpeekSetRefused(Ctx, Reply, REGPEEK_REFUSE_HDMI_NO_READ);
  return FALSE;
}

// 请求的整段越过 CMU_STATUS 时，判定表七项满足之后再读本控制器的 CMU_STATUS：四个 off 位全 0 才返回 TRUE。
// 读数不满足时拒绝，读数只写进调试输出（回复的 Checks 只有判定表的七项）。
static BOOLEAN
RegpeekCheckHdmiClocks (REGPEEK_DEVICE *Ctx, REGPEEK_REPLY *Reply, uint32_t Address, uint32_t Count,
                        uint32_t Window)
{
  uint32_t cmuAddress = (uint32_t)RegpeekWindows[Window].Base + REGPEEK_HDMI_CMU_STATUS_OFFSET;
  uint32_t cmu = 0u;

  if (!RegpeekReadWord(cmuAddress, &cmu)) {
    RegpeekRefuse(Ctx, Reply, REGPEEK_REFUSE_MAP_FAILED, Address, Count, Window, -1);
    return FALSE;
  }
  if (!RegpeekHdmiCmuClocksOn(cmu)) {
    RegpeekRefuseRegister(Ctx, Reply, REGPEEK_REFUSE_HDMI_CLOCKS_OFF, Address, Count, Window, "CMU_STATUS", cmu,
                          REGPEEK_HDMI_CMU_OFF_MASK, 0u);
    return FALSE;
  }
  return TRUE;
}

static void
RegpeekHandleRead (REGPEEK_DEVICE *Ctx, WDFREQUEST Request, size_t OutputBufferLength,
                   size_t InputBufferLength)
{
  REGPEEK_READ_IN *input;
  REGPEEK_REPLY   *reply;
  PVOID           buffer;
  size_t          size;
  NTSTATUS        status;
  uint64_t        physical = 0u;
  uint32_t        window = REGPEEK_WINDOW_NONE;
  uint32_t        reason;
  uint32_t        address = 0u;
  uint32_t        count = 0u;
  int             inputOk;

  Ctx->Requests++;

  // 入参先读：这个 IOCTL 是 METHOD_BUFFERED，入参与出参共用 IRP 的同一块系统缓冲
  // （AssociatedIrp.SystemBuffer）。出参清零会把 16 字节的入参盖掉，之后读到的地址与字数
  // 是回复开头的字节而不是请求的值，窗口检查就与请求无关了。所以地址与字数必须在这里
  // 取出本地保存，写回复之后不再读 input。
  status = WdfRequestRetrieveInputBuffer(Request, sizeof(REGPEEK_READ_IN), &buffer, &size);
  inputOk = NT_SUCCESS(status);
  if (inputOk) {
    input = (REGPEEK_READ_IN *)buffer;
    physical = input->PhysicalAddress;
    address = (uint32_t)physical;
    count = input->Count;
  }

  // 再取出参：拒绝时也要把原因与判定寄存器写回去。出参不够大时没有写回复的位置，只去重记一次调试输出并累计。
  status = WdfRequestRetrieveOutputBuffer(Request, sizeof(REGPEEK_REPLY), &buffer, &size);
  if (!NT_SUCCESS(status)) {
    if (RegpeekFirstRefusal(Ctx, REGPEEK_REFUSE_OUTPUT_TOO_SMALL) != 0) {
      DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
                 "rk3588regpeek: refused (output-too-small): output %Iu bytes, need %u\n",
                 OutputBufferLength, (uint32_t)sizeof(REGPEEK_REPLY));
    }
    WdfRequestComplete(Request, STATUS_BUFFER_TOO_SMALL);
    return;
  }
  reply = (REGPEEK_REPLY *)buffer;
  RtlZeroMemory(reply, sizeof(*reply));
  reply->Size = (uint32_t)sizeof(*reply);
  reply->Version = REGPEEK_REPLY_VERSION;
  reply->Result = REGPEEK_RESULT_OK;
  reply->Reason = REGPEEK_REFUSE_NONE;
  reply->Requests = Ctx->Requests;
  reply->RefusedTotal = Ctx->RefusedTotal;

  // 入参过短：回复里写出原因，按成功完成。这里没有地址与字数可写。
  if (!inputOk) {
    if (RegpeekFirstRefusal(Ctx, REGPEEK_REFUSE_INPUT_LENGTH) != 0) {
      DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
                 "rk3588regpeek: refused (input-length): input %Iu bytes, need %u\n",
                 InputBufferLength, (uint32_t)sizeof(REGPEEK_READ_IN));
    }
    RegpeekSetRefused(Ctx, reply, REGPEEK_REFUSE_INPUT_LENGTH);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }
  reply->Address = address;
  reply->Count = count;

  // MmMapIoSpaceEx 只能在 PASSIVE_LEVEL 调用。用户态的 DeviceIoControl 都在 PASSIVE，这里只是兜住异常调用方。
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    KIRQL irql = KeGetCurrentIrql();

    if (RegpeekFirstRefusal(Ctx, REGPEEK_REFUSE_IRQL) != 0) {
      DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
                 "rk3588regpeek: refused (irql-not-passive): irql %u, address 0x%08X, count %u\n",
                 (uint32_t)irql, address, count);
    }
    RegpeekSetRefused(Ctx, reply, REGPEEK_REFUSE_IRQL);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }
  // 窗口都在 4 GiB 以下：高 32 位不是 0 的地址一定在窗口外。
  if (physical > 0xFFFFFFFFull) {
    RegpeekRefuse(Ctx, reply, REGPEEK_REFUSE_OUTSIDE, address, count, window, -1);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }

  reason = RegpeekCheckRequest(physical, count, &window);
  if (reason != REGPEEK_REFUSE_NONE) {
    RegpeekRefuse(Ctx, reply, reason, address, count, window, -1);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }

  // HDMI 控制器：先查整段是否覆盖不读的偏移，再读 PMU1 与 CRU 的七项，整段越过 CMU_STATUS 时再核对控制器的
  // 时钟；任何一步不满足都不读请求的寄存器。
  if (RegpeekWindowIsHdmi(window)) {
    if (!RegpeekCheckHdmiOffsets(Ctx, reply, address, count, window) ||
        !RegpeekCheckTable(Ctx, reply, address, count, window, REGPEEK_CHECK_COUNT) ||
        (RegpeekHdmiNeedsCmu(address - (uint32_t)RegpeekWindows[window].Base, count) &&
         !RegpeekCheckHdmiClocks(Ctx, reply, address, count, window))) {
      WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
      return;
    }
  }
  // I2S 控制器：与 HDMI 控制器同属 PD_VO1。先读判定表前三项，再读本控制器的 HCLK 门与 HCLK 复位，
  // 全部满足才读；不满足时不访问控制器。
  if (RegpeekWindowIsI2s(window) && !RegpeekCheckI2s(Ctx, reply, address, count, window)) {
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }
  // USB-DP PHY0 的 PMA：先读 CRU 里 PHY0 的两个时钟门与两个 APB 复位，全部满足才读；不满足时不访问 PHY。
  if (RegpeekWindowIsUdphy(window) && !RegpeekCheckUdphy(Ctx, reply, address, count, window)) {
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }

  if (!RegpeekReadWords(address, count, reply->Values)) {
    RegpeekRefuse(Ctx, reply, REGPEEK_REFUSE_MAP_FAILED, address, count, window, -1);
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
    return;
  }
  reply->ReadCount = count;
  WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*reply));
}

static void
RegpeekEvtIoDeviceControl (WDFQUEUE Queue, WDFREQUEST Request, size_t OutputBufferLength,
                           size_t InputBufferLength, ULONG IoControlCode)
{
  REGPEEK_DEVICE *ctx = RegpeekDeviceGet(WdfIoQueueGetDevice(Queue));

  if (IoControlCode == REGPEEK_IOCTL_READ) {
    RegpeekHandleRead(ctx, Request, OutputBufferLength, InputBufferLength);
    return;
  }
  // 本驱动只有读入口。写一类请求与未知码一样拒绝，原因只在第一次写调试输出，之后只计数。
  if (ctx->OtherRequests == 0u) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (unsupported-ioctl): code 0x%08X, input %Iu bytes, output %Iu bytes "
               "(the driver has no write path)\n",
               IoControlCode, InputBufferLength, OutputBufferLength);
  }
  ctx->OtherRequests++;
  WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
}

static void
RegpeekEvtIoDefault (WDFQUEUE Queue, WDFREQUEST Request)
{
  REGPEEK_DEVICE *ctx = RegpeekDeviceGet(WdfIoQueueGetDevice(Queue));
  WDF_REQUEST_PARAMETERS parameters;

  WDF_REQUEST_PARAMETERS_INIT(&parameters);
  WdfRequestGetParameters(Request, &parameters);
  if (ctx->OtherRequests == 0u) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (unsupported-request): type %d, minor 0x%02X "
               "(the driver has no write path)\n",
               (int)parameters.Type, parameters.MinorFunction);
  }
  ctx->OtherRequests++;
  WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
}

static NTSTATUS
RegpeekEvtDeviceAdd (WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
  DECLARE_CONST_UNICODE_STRING(DeviceName, L"\\Device\\RK3588REGPEEK");
  DECLARE_CONST_UNICODE_STRING(SymbolicLink, L"\\??\\RK3588REGPEEK");
  DECLARE_CONST_UNICODE_STRING(Sddl, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)");
  WDF_IO_QUEUE_CONFIG queueConfig;
  WDF_OBJECT_ATTRIBUTES attributes;
  WDFDEVICE device;
  REGPEEK_DEVICE *ctx;
  NTSTATUS status;

  UNREFERENCED_PARAMETER(Driver);

  // 缓冲由 I/O 管理器换到系统空间，驱动只访问系统缓冲。
  WdfDeviceInitSetIoType(DeviceInit, WdfDeviceIoBuffered);
  // 设备对象只给 SYSTEM 与 Administrators：SDDL 在这里给一份，INF 的 Security 项是同一份；
  // FILE_DEVICE_SECURE_OPEN 让 I/O 管理器在每次打开时核对安全描述符。
  status = WdfDeviceInitAssignSDDLString(DeviceInit, &Sddl);
  if (!NT_SUCCESS(status)) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (sddl-assign): status 0x%08X\n", (uint32_t)status);
    return status;
  }
  WdfDeviceInitSetCharacteristics(DeviceInit, FILE_DEVICE_SECURE_OPEN, FALSE);
  status = WdfDeviceInitAssignName(DeviceInit, &DeviceName);
  if (!NT_SUCCESS(status)) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (device-name-assign): status 0x%08X\n", (uint32_t)status);
    return status;
  }

  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, REGPEEK_DEVICE);
  status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
  if (!NT_SUCCESS(status)) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (device-create): status 0x%08X\n", (uint32_t)status);
    return status;
  }

  ctx = RegpeekDeviceGet(device);
  RtlZeroMemory(ctx, sizeof(*ctx));
  ctx->Device = device;

  // 符号链接给脚本打开：\\.\RK3588REGPEEK。
  status = WdfDeviceCreateSymbolicLink(device, &SymbolicLink);
  if (!NT_SUCCESS(status)) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (symbolic-link): status 0x%08X\n", (uint32_t)status);
    return status;
  }

  // 顺序队列：一次只有一个请求在驱动里，计数与映射不用额外加锁。
  WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig, WdfIoQueueDispatchSequential);
  queueConfig.EvtIoDeviceControl = RegpeekEvtIoDeviceControl;
  queueConfig.EvtIoDefault = RegpeekEvtIoDefault;
  status = WdfIoQueueCreate(device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
  if (!NT_SUCCESS(status)) {
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "rk3588regpeek: refused (queue-create): status 0x%08X\n", (uint32_t)status);
    return status;
  }

  // 窗口表按表逐页打印，不在这里另写一份：页数或基址改了，这一行跟着表走，上板先看它核对装上的是哪一版。
  {
    uint32_t index;

    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "rk3588regpeek: %s ready (%s, %u windows)\n",
               REGPEEK_VER_STRING, REGPEEK_DEVICE_PATH, (uint32_t)REGPEEK_WINDOW_COUNT);
    for (index = 0u; index < REGPEEK_WINDOW_COUNT; index++) {
      DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
                 "rk3588regpeek: window %u %s base 0x%08X length 0x%X\n",
                 index, RegpeekWindows[index].Name,
                 (uint32_t)RegpeekWindows[index].Base, RegpeekWindows[index].Length);
    }
  }
  return STATUS_SUCCESS;
}

NTSTATUS
DriverEntry (PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
  WDF_DRIVER_CONFIG config;

  WDF_DRIVER_CONFIG_INIT(&config, RegpeekEvtDeviceAdd);
  config.DriverPoolTag = REGPEEK_POOL_TAG;
  return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
