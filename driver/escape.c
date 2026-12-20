// escape.c：DxgkDdiEscape——Escape 信封校验、码表分发、权限（管理员位/Level 2）、第 0 段诊断操作、渲染段存活码、
//   回环载荷与诊断计数快照。
// 文档：KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 码表、入出参规则、结构定义全在共享头 rk3588gpu_wddm.h，本文件只做执行。
// 限制：Level 0 的 Escape 不加等事件、等 GPU 的代码——RkgKboCreate 内部的 HwGate 共享与 AS 刷新都是有界的驱动内部锁。
// 例外是 DEV_QUERY：读时间戳的 TIMESTAMP_INFO 在 GPU 运行时电源断电期间取活跃引用、等返回 F0（见 RkgGpuRtpmHwEnter：
// 驱动自管时等 F0 至多 126 ms，复核取 CtlLock 至多 2 s）；运行时电源切换进行中被拒时取一次 CtlLock（至多 2 s）等切换
// 结束再判一次（见 RkgEscEngineEnter）。
#include "gpuversion.h"                              // GPU_DRIVER_VERSION：驱动版本串（取自 MSBuild 属性 Rk3588GpuVersion，见 gpuversion.h），本文件报告它
#include "wddmif.h"
#include "dispout.h"                                 // 显示状态查询读显示上下文的中断计数与扫描地址
#include "vopmmu.h"                                  // 显示状态查询的光圈规划、MAP/UNMAP 计数与页错误计数
#include "dispout_hdmiqp.h"                          // 显示状态查询的 wire 块内容类型编号 RKG_DISP_CONTENT_*
#include "pwrsave.h"                                 // RkgPsEntryGate——引擎入口放行判定（与 engine.c 同一份）
#include "escape_calc.h"                             // 显示状态查询的追加块容量判定、HDCP 查询的端口号（与主机单测同一份）

// =====================================================================================================================
// 0. 编译期核对：共享头的码表大小与诊断计数存储（布局不同 → 编译失败，不会静默错位）。
//    第 0 段结构 RK3588GPU_* 是共享头 rkgpu_esc_* 的别名（rk3588gpu_ioctl.h），不另核对。
// =====================================================================================================================

// 码表里渲染段码写的是数值大小（共享头不 include uapi.h）：逐个核对 == 第 1 段结构
C_ASSERT(sizeof(struct rkgpu_panthor_dev_query) == 16);
C_ASSERT(sizeof(struct rkgpu_panthor_vm_get_state) == 8);
C_ASSERT(sizeof(struct rkgpu_panthor_group_get_state) == 16);
C_ASSERT(sizeof(struct rkgpu_panthor_tiler_heap_create) == 40);
C_ASSERT(sizeof(struct rkgpu_panthor_tiler_heap_destroy) == 8);
C_ASSERT(sizeof(struct rkgpu_version) == 152);
C_ASSERT(sizeof(struct rkgpu_device_info) == 176);
C_ASSERT(sizeof(struct rkgpu_engine_ctl) == 32);
// PRESENT_BLT_REG 的码表行写的是数值 48（共享头 rk3588gpu_wddm.h 不 include rk3588gpu_uapi.h），与结构大小在编译期对上
C_ASSERT(sizeof(RKG_PRESENT_BLT_REG) == 48);
// PRESENT_DURATION_QUERY 同理：码表行的 24 字节入/出与查询载荷的大小在编译期对上
C_ASSERT(sizeof(RKG_PRESENT_DURATION_QUERY) == 24);
// 诊断计数快照：计数块容量 = RKG_DIAG（rk3588gpu.h）；DDI 下标 = wddmif.h 的 RKG_DDI_*（逐项核对顺序，现为 63 项）
C_ASSERT(RKGPU_DIAG_QAI_SLOTS == RKG_DIAG_QAI_SLOTS);
C_ASSERT(RKGPU_DIAG_DDI_SLOTS == RKG_DIAG_DDI_SLOTS);
C_ASSERT(RKGPU_DIAG_IRQ_LINES == RK3588GPU_IRQ_COUNT);
C_ASSERT(RKGPU_DIAG_UNKNOWN_QAI == RKG_DIAG_UNKNOWN_QAI);
C_ASSERT((ULONG)RKGPU_DIAG_DDI_COUNT == (ULONG)RKG_DDI_COUNT);
// GET_STATE 的 GpuRtpmMode 原样搬 GpuRtpm.Mode：共享头的三个取值与 gpu_rtpm_calc.h 的模式编号相同
C_ASSERT(RKGPU_ESC_GPU_RTPM_OFF == RKG_GPU_RTPM_MODE_OFF);
C_ASSERT(RKGPU_ESC_GPU_RTPM_WDDM == RKG_GPU_RTPM_MODE_WDDM);
C_ASSERT(RKGPU_ESC_GPU_RTPM_DRIVER == RKG_GPU_RTPM_MODE_DRIVER);
#define RKG_ESC_CHK_DDI(name)  C_ASSERT((ULONG)RKGPU_DIAG_DDI_##name == (ULONG)RKG_DDI_##name);
RKGPU_DIAG_DDI_LIST(RKG_ESC_CHK_DDI)
#undef RKG_ESC_CHK_DDI

// =====================================================================================================================
// 1. 跨文件接口（本 TU 外定义）
// =====================================================================================================================

// 两个跨 TU 函数用共享原型，本 TU 不自声明——
//   设备查找 RkgDeviceLookup（ddi.c 的 CreateDevice 簿记）：render.h；
//   计数快照的 paging 块：由本文件从 Dev->Diag.PgOp[]/Pg[] 逐项填
//   （RkgEscFillPaging）。

// =====================================================================================================================
// 2. 码表（共享头 RKGPU_ESC_ATTR_LIST 生成；号/属性/大小与 Mesa 的 Windows kmod 后端（下称 kmod 后端）的 kmtprobe 打包表同源）
// =====================================================================================================================

typedef struct _RKG_ESC_INFO {
  ULONG   Code;
  ULONG   Flags;          // RKGPU_ESCF_*
  ULONG   InSize;         // 入参字节数（args_size 必须相等；EOPNOTSUPP 码不核对）
  ULONG   OutMin;         // 最小出参字节数（出参容量 = total_size − 32 必须 >= 它）
  PCSTR   Name;
} RKG_ESC_INFO;

#define RKG_ESC_ROW(name, code, flags, in_size, out_min)  { (code), (flags), (ULONG)(in_size), (ULONG)(out_min), #name },
static const RKG_ESC_INFO RkgEscTable[] = {
  RKGPU_ESC_ATTR_LIST(RKG_ESC_ROW)
};
#undef RKG_ESC_ROW
C_ASSERT(ARRAYSIZE(RkgEscTable) == RKGPU_ESC_COUNT);

// 线性查表（52 行，RKGPU_ESC_COUNT；Escape 不在热路径）
static const RKG_ESC_INFO *
RkgEscFind (ULONG Code)
{
  ULONG i;

  for (i = 0; i < ARRAYSIZE(RkgEscTable); i++) {
    if (RkgEscTable[i].Code == Code) {
      return &RkgEscTable[i];
    }
  }
  return NULL;
}

// ---- 拒绝记录：分发层与各处理函数的每个拒绝出口都经 RkgEscRefuse ------------------------------------------------------
// 去重的键是（步骤，码表下标）：码表外的码与信封还没读出码的拒绝共用最后一格。每一格第一次写一行 'W'（码、码名、步骤、
// 设备、进程与调用处给的字段取值），之后只计数（Interlocked，任意线程）。这样一个非管理员进程循环发管理级码只写一行，
// 不会刷满日志环；同一个码在不同关口被拒各写一次。处理函数内部的拒绝用 HANDLER 起的四个步骤，按原因分开。
#define RKG_ESC_STEP_SIZE      0u   // 缓冲长度、对齐或上限不对
#define RKG_ESC_STEP_MAGIC     1u   // 信封 magic 不对
#define RKG_ESC_STEP_ABI       2u   // ABI 版本不认识
#define RKG_ESC_STEP_HDR       3u   // total_size 与缓冲长度不等，或入 status 不是 0
#define RKG_ESC_STEP_UNKNOWN   4u   // 码表里没有这个码
#define RKG_ESC_STEP_ARGS      5u   // args_size、出参容量或回环载荷与码表不符
#define RKG_ESC_STEP_NODEVICE  6u   // 渲染级或管理级码没有带 hDevice，或 hDevice 不是本适配器的设备
#define RKG_ESC_STEP_ADMIN     7u   // 管理级码而设备不是 elevated 管理员进程创建的
#define RKG_ESC_STEP_LEVEL2    8u   // Level 2 码而 Flags.HardwareAccess 没有置位
#define RKG_ESC_STEP_ENGINE    9u   // 需要引擎的码而引擎上下文不存在
#define RKG_ESC_STEP_VMGUEST  10u   // 虚拟机进程发了不带 RKGPU_ESCF_GUEST 的码
#define RKG_ESC_STEP_VMSECURE 11u   // 安全虚拟机发了不带 DriverKnownEscape 的码
#define RKG_ESC_STEP_NOSYNC   12u   // Level 2 码而 Flags.NoAdapterSynchronization 置位（见分发层的说明）
#define RKG_ESC_STEP_ADMINTHR 13u   // 管理级码而调用线程的有效令牌不是 elevated 管理员
#define RKG_ESC_STEP_ADMINVM  14u   // 管理级码来自虚拟机进程（管理员设备上的来宾调用）
#define RKG_ESC_STEP_PHYS     15u   // 0x811、0x812 而开关 Parameters\DiagPhysAccess 不是 REG_DWORD 1
#define RKG_ESC_STEP_HANDLER  16u   // 处理函数内部的拒绝，原因 0～5 各占一格（RKG_ESC_STEP_HANDLER + 原因）
#define RKG_ESC_STEPS         22u
#define RKG_ESC_SLOTS         (RKGPU_ESC_COUNT + 1u)

static volatile LONG RkgEscRefusals[RKG_ESC_STEPS][RKG_ESC_SLOTS];

// 0xE0D DISP_RESET：开关 PowerCycleTest 不是 1 时的拒绝次数（第一行写全原因，之后只计数）
static volatile LONG RkgEscDispResetRefusals;

static PCSTR
RkgEscStepName (_In_ ULONG Step)
{
  static const PCSTR Names[RKG_ESC_STEPS] = {
    "buffer size", "magic", "abi", "header total_size/status", "code table", "args/out size", "no hDevice",
    "admin rights", "Level 2", "no engine", "VM guest", "secure VM", "no adapter synchronization",
    "admin rights (calling thread)", "admin rights (VM process)", "diag phys access",
    "handler", "handler", "handler", "handler", "handler", "handler"
  };
  return (Step < RKG_ESC_STEPS) ? Names[Step] : "?";
}

static ULONG
RkgEscSlot (_In_ ULONG Code)
{
  ULONG i;

  for (i = 0; i < ARRAYSIZE(RkgEscTable); i++) {
    if (RkgEscTable[i].Code == Code) {
      return i;
    }
  }
  return RKGPU_ESC_COUNT;
}

// 处理函数内部拒绝的六个原因格（RKG_ESC_STEP_HANDLER + 原因）。同一个码同一格只写第一次：一个码有几类拒绝，就按类
//   分格，不同类别的原因各自写得出来。
#define RKG_ESC_R_BUSY         0u   // 暂时做不了：锁在 2 秒内取不到、GPU 没由驱动上电、显示上下文不在
#define RKG_ESC_R_ENGINE       1u   // 渲染引擎的状态不允许（不是 READY，或要求先停引擎）
#define RKG_ESC_R_ARG          2u   // 入参的字段越界或不合法
#define RKG_ESC_R_OTHER        3u   // 处理函数返回失败而没有写过原因：分发层最后补写的一行
#define RKG_ESC_R_RTPM_WAKE    4u   // 要读寄存器而 GPU 在运行时电源断电期间，取活跃引用没有等返回 F0
#define RKG_ESC_R_RTPM_SWITCH  5u   // 只读缓存的查询等运行时电源切换结束、再判一次之后仍不放行
#define RKG_ESC_R_COUNT        6u
C_ASSERT(RKG_ESC_STEP_HANDLER + RKG_ESC_R_COUNT == RKG_ESC_STEPS);

// 记一次拒绝（va_list 版本）。Code 是信封里的码（还没读出时传 0）；Fmt 起写出对象的字段与取值（英文，经 ssh 传回）。
//   返回这一格的累计次数。
static LONG
RkgEscRefuseV (_In_ ULONG Step, _In_ ULONG Code, _In_opt_ HANDLE hDevice, _In_z_ _Printf_format_string_ PCSTR Fmt,
               _In_ va_list Args)
{
  const RKG_ESC_INFO *Info = RkgEscFind(Code);
  ULONG               Slot = RkgEscSlot(Code);
  LONG                N;
  CHAR                Detail[256];

  if (Step >= RKG_ESC_STEPS) {
    Step = RKG_ESC_STEP_HANDLER;
  }
  N = InterlockedIncrement(&RkgEscRefusals[Step][Slot]);
  if (N != 1) {
    return N;
  }
  Detail[0] = '\0';
  (VOID)RtlStringCbVPrintfA(Detail, sizeof(Detail), Fmt, Args);
  GpuLog('W', "escape %s (0x%x) refused at %s: %s; device %p, pid %p; later refusals of this code at this step are only "
         "counted", (Info != NULL) ? Info->Name : "?", Code, RkgEscStepName(Step), Detail, hDevice, PsGetCurrentProcessId());
  return N;
}

static LONG
RkgEscRefuse (_In_ ULONG Step, _In_ ULONG Code, _In_opt_ HANDLE hDevice, _In_z_ _Printf_format_string_ PCSTR Fmt, ...)
{
  LONG    N;
  va_list Args;

  va_start(Args, Fmt);
  N = RkgEscRefuseV(Step, Code, hDevice, Fmt, Args);
  va_end(Args);
  return N;
}

// 处理函数内部的拒绝：按原因格（RKG_ESC_R_*）记一次，并把请求标成"已写过原因"，分发层看到失败时不再补写原因行。
static VOID
RkgEscReqRefuse (_Inout_ PRKG_REQ Req, _In_ ULONG Reason, _In_z_ _Printf_format_string_ PCSTR Fmt, ...)
{
  va_list Args;

  Req->Refused = TRUE;
  va_start(Args, Fmt);
  (VOID)RkgEscRefuseV(RKG_ESC_STEP_HANDLER + ((Reason < RKG_ESC_R_COUNT) ? Reason : RKG_ESC_R_OTHER), Req->EscapeCode,
                      (HANDLE)Req->Device, Fmt, Args);
  va_end(Args);
}

// 入参长度合法而仅出参容量不足时 DxgkDdiEscape 的返回码（escape.c 内部属性，不放入共享头）：
//   0xE0A、0xE0B 与 0xE0C 约定返返回 STATUS_BUFFER_TOO_SMALL，其余码返返回 STATUS_INVALID_PARAMETER。
static NTSTATUS
RkgEscOutShortStatus (_In_ ULONG Code)
{
  return ((Code == RKGPU_ESC_VIDEO_ENC_RESULT) || (Code == RKGPU_ESC_VIDEO_DEC_RESULT) ||
          (Code == RKGPU_ESC_VIDEO_IEP_RESULT))
             ? STATUS_BUFFER_TOO_SMALL : STATUS_INVALID_PARAMETER;
}

// 需要引擎上下文的码（escape.c 自己的属性表，不进共享头）：分发层统一判 Req.Eng，处理函数不再各自判空。
static BOOLEAN
RkgEscNeedsEngine (_In_ ULONG Code)
{
  switch (Code) {
  case RKGPU_ESC_HWC_SAMPLE:
  case RKGPU_ESC_PANTHOR_DEV_QUERY:
  case RKGPU_ESC_GROUP_GET_STATE:
  case RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE:
  case RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY:
  case RKGPU_ESC_DEVICE_INFO:
  case RKGPU_ESC_ENGINE_CTL:
    return TRUE;
  default:
    return FALSE;
  }
}

// 第 0 段风格（非 INPLACE）的码，入参与出参都从偏移 32 起：分发层先把入参拷进栈上的定长副本 Req->In，处理函数一律从副本
// 读入参、只向缓冲写出参，不必各自"先拷再清"。上限按码表里最大的入参定，每个码由下面的断言核对。
#define RKG_ESC_IN_COPY_MAX   256u
#define RKG_ESC_IN_MEMBER(name, code, flags, in_size, out_min)  char name[(in_size) + 1];
typedef union _RKG_ESC_IN_SIZES {
  RKGPU_ESC_ATTR_LIST(RKG_ESC_IN_MEMBER)
} RKG_ESC_IN_SIZES;                                  // 最大的成员 = 码表里最大的入参 + 1
#undef RKG_ESC_IN_MEMBER
C_ASSERT(sizeof(RKG_ESC_IN_SIZES) <= RKG_ESC_IN_COPY_MAX + 1u);

// 按段计数（0x800 / 0xC00 / 0xE00 → Diag.EscapeBySeg 下标；其它码记进 0xE00 格）
FORCEINLINE ULONG
RkgEscSegIndex (_In_ ULONG Code)
{
  if ((Code & 0xFF00u) == RKGPU_ESC_SEG_DIAG_BASE) {
    return 0;
  }
  if ((Code & 0xFF00u) == RKGPU_ESC_SEG_RENDER_BASE) {
    return 1;
  }
  return 2;
}

// 有界等待钳位——0 或超过上限都按上限
FORCEINLINE VOID
RkgEscClampMs (_Inout_ uint32_t *Ms, _In_ ULONG Max)
{
  if (*Ms == 0 || *Ms > Max) {
    *Ms = Max;
  }
}

// =====================================================================================================================
// 3. 第 0 段诊断操作
// =====================================================================================================================

#define GPU_QUERY_LOCK_TIMEOUT_MS  2000              // AS_DUMP / MCU_READ 等操作锁的上限

// 状态名
_Use_decl_annotations_
PCSTR
GpuStateName (ULONG HwState)
{
  static const PCSTR Names[] = { "OFF", "ON", "FW_LOADED", "FW_RUNNING", "BROKEN", "OFF_KEPT" };
  return (HwState < ARRAYSIZE(Names)) ? Names[HwState] : "?";
}

// 输入"必须等于"——码表层已核对 args_size == 入参大小，这里只取分发层拷好的入参副本（Req->In，不与出参重叠）
static NTSTATUS
GpuGetIn (PRKG_REQ Req, size_t Want, PVOID *Buf)
{
  *Buf = NULL;
  if (Want == 0) {
    return STATUS_SUCCESS;
  }
  if (Req->In == NULL || Want > Req->InSize) {
    return STATUS_INVALID_BUFFER_SIZE;
  }
  *Buf = (PVOID)Req->In;
  return STATUS_SUCCESS;
}

// 输出"至少"——出参从偏移 32 写起，容量 = Size − 32（变长出参按内容在这里再核一次）
static NTSTATUS
GpuGetOut (PRKG_REQ Req, size_t Min, PVOID *Buf)
{
  *Buf = NULL;
  if (Req->Size < RKGPU_ESC_ARGS_OFFSET || (size_t)(Req->Size - RKGPU_ESC_ARGS_OFFSET) < Min) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  *Buf = (PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET;
  return STATUS_SUCCESS;
}

// ---- 操作类的开头和结尾：拿锁、记日志、落盘、计时、更新 LastStatus/LastIoctl ----------------------

typedef struct {
  PCSTR    Name;
  ULONG64  Start;
} GPU_OP;

// 操作类诊断码的公共前置：取 CtlLock 最多等 GPU_QUERY_LOCK_TIMEOUT_MS（与 0x80E、0x80F 相同）。同一适配器的 Level 2
// Escape 由 dxgkrnl 串行，一个无限等锁的操作会挡住其后全部 Level 2 Escape。取不到时不执行、不放锁，返回 FALSE，
// Result 返返回 STATUS_DEVICE_BUSY 与 STEP_STATE，原因写一次（之后只计数）。
static BOOLEAN
GpuOpBegin (PGPU_DEVICE Dev, GPU_OP *Op, PCSTR Name, ULONG Code, ULONG In0, RK3588GPU_RESULT *Result)
{
  LARGE_INTEGER Timeout;

  Timeout.QuadPart = -10000LL * GPU_QUERY_LOCK_TIMEOUT_MS;
  if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout)) {
    Result->Status = STATUS_DEVICE_BUSY;
    Result->Step = RK3588GPU_STEP_STATE;
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, Code, NULL, "op %s: CtlLock busy for %u ms (an operation is stuck), not run; "
                       "HwState %s", Name, GPU_QUERY_LOCK_TIMEOUT_MS, GpuStateName(Dev->HwState));
    return FALSE;
  }
  Op->Name = Name;
  Op->Start = GpuNowUs();
  GpuLog('I', "op %s begin (in[0] 0x%x, HwState %s)", Name, In0, GpuStateName(Dev->HwState));
  GpuLogPersist();
  return TRUE;
}

// LastIoctl = Escape 码（第 0 段是 IOCTL 码 >> 2 & 0xFFF，同值）
static VOID
GpuOpEnd (PGPU_DEVICE Dev, GPU_OP *Op, ULONG Code, RK3588GPU_RESULT *Result)
{
  Result->ElapsedUs = GpuNowUs() - Op->Start;
  Dev->LastStatus = Result->Status;
  Dev->LastIoctl = Code & 0xFFF;                     // 功能号 0x808...
  GpuLog(NT_SUCCESS(Result->Status) ? 'I' : 'E', "op %s -> status 0x%08x step %u (%llu us), HwState %s", Op->Name,
         Result->Status, Result->Step, Result->ElapsedUs, GpuStateName(Dev->HwState));
  GpuLogPersist();
  RkgLockRelease(&Dev->CtlLock);
}

// ---- 查询 ---------------------------------------------------------------------------------------------------------------

typedef struct {
  PGPU_DEVICE         Dev;
  RK3588GPU_IRQ_INFO *Out;
} GPU_IRQ_COPY_CTX;

// 同步例程：DIRQL 下只拷数，ISR 写 Info 的计数
static BOOLEAN
GpuCopyIrqInfoSync (_In_ PVOID Ctx)
{
  GPU_IRQ_COPY_CTX *C = (GPU_IRQ_COPY_CTX *)Ctx;
  ULONG             i;

  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    C->Out[i] = C->Dev->Irq[i].Info;
  }
  return TRUE;
}

// 中断同步走 RkgDxgkSynchronize（DxgkCbSynchronizeExecution）。中断没连上时直接拷（同第 0 段：没有中断对象就不拿锁）。
static VOID
GpuCopyIrqInfo (PGPU_DEVICE Dev, RK3588GPU_IRQ_INFO *Out)
{
  GPU_IRQ_COPY_CTX C;

  C.Dev = Dev;
  C.Out = Out;
  if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, GpuCopyIrqInfoSync, &C)) {
    (VOID)GpuCopyIrqInfoSync(&C);
  }
}

// 状态查询
static NTSTATUS
GpuQueryState (PGPU_DEVICE Dev, RK3588GPU_STATE *S)
{
  RtlZeroMemory(S, sizeof(*S));
  S->Size = sizeof(*S);
  S->AbiVersion = RK3588GPU_ABI_VERSION;
  (VOID)RtlStringCbCopyA(S->DriverVersion, sizeof(S->DriverVersion), GPU_DRIVER_VERSION);
  S->HwState = Dev->HwState;
  S->Flags = (Dev->Pool.Va ? RK3588GPU_STATE_F_POOL : 0) | (GpuLogFileOpen() ? RK3588GPU_STATE_F_LIVELOG : 0) |
             (Dev->AcpiOn ? RK3588GPU_STATE_F_ACPI_ON : 0) | (Dev->Leaked ? RK3588GPU_STATE_F_LEAKED : 0) |
             ((Dev->Pool.Va && Dev->Pool.WriteCombine) ? RK3588GPU_STATE_F_POOL_WC : 0) |
             ((Dev->PowerPath == GPU_PWR_DRIVER) ? RK3588GPU_STATE_F_PWR_DRIVER : 0);
  S->MmioPhys = (ULONG64)Dev->RegsPhys.QuadPart;
  S->MmioLength = Dev->RegsLen;
  S->GpuId = Dev->GpuId;
  if (Dev->Pmu != NULL) {                            // 常开域：任何时候可读
    S->PmuRepair  = GpuPmuRd(Dev, PMU_BISR_STATUS4);
    S->PmuIdle    = GpuPmuRd(Dev, PMU_BUS_IDLE_ST0);
    S->PmuIdleAck = GpuPmuRd(Dev, PMU_BUS_IDLE_ACK0);
    S->PmuPwrGate = GpuPmuRd(Dev, PMU_PWR_GATE_SFTCON0);
  }
  GpuCopyIrqInfo(Dev, S->Irq);
  // 池的内核虚拟地址不交给用户态（恒 0）：它会暴露内核地址空间的布局，而用户态用不到这个值。内核日志里
  // 有同一个地址（池分配与撤销的日志行），对照转储时从日志取。
  S->PoolCpuVa  = 0;
  S->PoolPhys   = Dev->Pool.Pa;
  S->PoolSize   = Dev->Pool.Size;
  S->PoolUsed   = Dev->Pool.Used;
  S->PtRootPhys = Dev->Mmu.Built ? Dev->Mmu.Pt.RootPa : 0;
  S->SharedPhys = Dev->Fw.SharedPa;
  S->FwSize     = Dev->Fw.Loaded ? Dev->Fw.ImageSize : 0;
  S->FwVersionHash = Dev->Fw.Loaded ? Dev->Fw.Info.VersionHash : 0;
  S->McuStatus  = Dev->McuStatus;
  S->GlbVersion = Dev->GlbVersion;
  S->LastStatus = Dev->LastStatus;
  S->LastIoctl  = Dev->LastIoctl;
  S->LogTotal   = GpuLogTotal();
  // 模式在启动设备时写一次、此后只读：直接读字段，不取锁，也不唤醒 GPU
  S->GpuRtpmMode = Dev->GpuRtpm.Mode;
  return STATUS_SUCCESS;
}

// READ_PHYS / WRITE_PHYS 的窗口（区间比较不回绕）
static volatile ULONG *
GpuPhysWindow (PGPU_DEVICE Dev, ULONG64 Phys, ULONG Bytes)
{
  if ((Phys & 3) != 0 || Bytes == 0) {
    return NULL;
  }
  if (Dev->Pmu != NULL && Phys >= PMU1_PHYS && Bytes <= PMU1_WINDOW && Phys - PMU1_PHYS <= PMU1_WINDOW - Bytes) {
    return &Dev->Pmu[(Phys - PMU1_PHYS) / 4];
  }
  if (Dev->Cru != NULL && Phys >= CRU_PHYS && Bytes <= CRU_WINDOW && Phys - CRU_PHYS <= CRU_WINDOW - Bytes) {
    return &Dev->Cru[(Phys - CRU_PHYS) / 4];
  }
  return NULL;
}

// 读寄存器
static NTSTATUS
GpuQueryReadReg (PGPU_DEVICE Dev, const RK3588GPU_REG_READ_IN *In, PULONG Out)
{
  ULONG i;

  if ((In->Offset & 3) != 0 || In->Count == 0 || In->Count > RK3588GPU_REG_READ_MAX ||
      (ULONG64)In->Offset + 4ull * In->Count > Dev->RegsLen) {
    return STATUS_INVALID_PARAMETER;
  }
  if (!ExAcquireRundownProtection(&Dev->HwRundown)) {
    return STATUS_DEVICE_NOT_READY;                  // GPU 没由驱动上电：绝不读
  }
  for (i = 0; i < In->Count; i++) {
    Out[i] = GpuRd(Dev, In->Offset + 4 * i);
  }
  ExReleaseRundownProtection(&Dev->HwRundown);
  return STATUS_SUCCESS;
}

// 写寄存器
static NTSTATUS
GpuQueryWriteReg (PGPU_DEVICE Dev, const RK3588GPU_REG_WRITE_IN *In, RK3588GPU_REG_WRITE_OUT *Out)
{
  BOOLEAN NoRead = (In->Flags & RK3588GPU_WRITE_F_NO_READ) ? TRUE : FALSE;

  if ((In->Offset & 3) != 0 || In->Offset >= Dev->RegsLen || (In->Flags & ~RK3588GPU_WRITE_F_NO_READ) != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (!ExAcquireRundownProtection(&Dev->HwRundown)) {
    return STATUS_DEVICE_NOT_READY;
  }
  Out->Before = NoRead ? 0 : GpuRd(Dev, In->Offset);
  GpuWr(Dev, In->Offset, In->Value);
  Out->After = NoRead ? 0 : GpuRd(Dev, In->Offset);
  ExReleaseRundownProtection(&Dev->HwRundown);
  GpuLog('I', "write_reg %05x <- %08x (before %08x after %08x%s)", In->Offset, In->Value, Out->Before, Out->After,
         NoRead ? ", no read" : "");
  return STATUS_SUCCESS;
}

// READ_PHYS 的第三个只读窗口——VOP2 主窗前 RK3588GPU_PHYS_VOP2_BYTES 字节。显示上下文已经映射好 VOP2 时
// 经它读，不另映射；显示上下文不在或映射不到这一段时回
// STATUS_DEVICE_NOT_READY 并写原因。基址取板上 _CRS 的实际映射：日志里的 "VOP2 mapped at 00000000fdd90000
// (16896 bytes, ACPI resource list)" 与 RKG_DISP_VOP2_PHYS 相同。只读，不访问 GPU 电源，所以不拿 HwRundown。
// 取 Dev->Disp 不加锁，与 0xE03 相同：显示 DDI 与 StopDevice 由 dxgkrnl 串行。
// 0x812 不走这里：VOP2 的写由显示模块自己的路径做。

static NTSTATUS
GpuQueryReadPhysVop2 (PGPU_DEVICE Dev, const RK3588GPU_PHYS_READ_IN *In, PULONG Out, PBOOLEAN Handled)
{
  const ULONG64 Base = RK3588GPU_PHYS_VOP2_BASE;
  ULONG         Len = In->Count * 4;
  PRKG_DISP     Disp;
  ULONG         Off;
  ULONG         i;

  *Handled = FALSE;
  if ((In->Phys & 3) != 0 || Len > RK3588GPU_PHYS_VOP2_BYTES || In->Phys < Base ||
      In->Phys - Base > RK3588GPU_PHYS_VOP2_BYTES - Len) {
    return STATUS_ACCESS_DENIED;                     // 不在窗口内：交回原路径（对齐错误仍按原口径报 INVALID_PARAMETER）
  }
  *Handled = TRUE;
  Disp = Dev->Disp;
  if (Dev->PowerState != PowerDeviceD0) {
    // 与 0xE03、0xE04 同一判据：适配器不在 D0 时不读 VOP2（Level 2 码带 NoAdapterSynchronization 已在分发层拒绝）
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, RKGPU_ESC_READ_PHYS, NULL, "phys %016llx (%lu words): adapter power D%d, the "
                       "VOP2 window is read only in D0", In->Phys, In->Count, (int)Dev->PowerState - 1);
    return STATUS_DEVICE_NOT_READY;
  }
  if (Disp == NULL || Disp->Vop2 == NULL || Disp->Vop2Len < RK3588GPU_PHYS_VOP2_BYTES) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, RKGPU_ESC_READ_PHYS, NULL, "phys %016llx (%lu words): display context %s, Vop2Len "
                       "0x%lx (need 0x%x) for the VOP2 window at %016llx", In->Phys, In->Count,
                       (Disp == NULL) ? "absent" : ((Disp->Vop2 == NULL) ? "present, Vop2 unmapped" : "present"),
                       (Disp != NULL) ? Disp->Vop2Len : 0UL, RK3588GPU_PHYS_VOP2_BYTES, Base);
    return STATUS_DEVICE_NOT_READY;
  }
  Off = (ULONG)(In->Phys - Base);
  for (i = 0; i < In->Count; i++) {
    Out[i] = READ_REGISTER_ULONG(&Disp->Vop2[(Off / 4) + i]);
  }
  return STATUS_SUCCESS;
}

// READ_PHYS 的第四个只读窗口——两个 HDMI 控制器各一页（RkgDispPortHw[Port].HdmiPa 起 RKG_DISP_HDMIQP_HDMI_LEN
// 字节），只许读 14 个信息帧寄存器（RkgDispCalcHdmiDiagWindow 的许可表）。映射、时钟守卫与读在 dispout_hdmiqp.c 的
// RkgDispHdmiQpPktRead：本笔映射本口控制器窗、读完即解，不建常驻映射。这里只判适配器 D0、本口归属与整段是否跨出
// 控制器窗口；适配器不在 D0、显示上下文不在、端口没点亮或时钟守卫不过都返返回 STATUS_DEVICE_NOT_READY，许可表之外的
// 偏移与跨段返返回 STATUS_ACCESS_DENIED，每次返回 NTSTATUS 之前都已被 RkgDispHdmiQpPktRead 解映射。
// 理由写全：码在 RkgEscRefuse 的行里，正文写物理地址、字数、端口、控制器基址、读到的 CMU_STATUS 与哪一条不满足。
// 0x812 不走这里：这两个窗口不开放写。
static NTSTATUS
GpuQueryReadPhysHdmi (PGPU_DEVICE Dev, const RK3588GPU_PHYS_READ_IN *In, PULONG Out, PBOOLEAN Handled)
{
  RKG_DISP_HDMI_PKT_RESULT Result;
  ULONG                    Port;
  ULONG64                  Base = 0;
  ULONG                    Len = In->Count * 4;
  BOOLEAN                  Ok;

  *Handled = FALSE;
  if ((In->Phys & 3) != 0) {
    return STATUS_ACCESS_DENIED;                     // 未 4 对齐：交回原路径按 INVALID_PARAMETER 报（不认领窗口）
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    Base = RkgDispPortHw[Port].HdmiPa;
    if (Base != 0 && In->Phys >= Base && In->Phys - Base < RKG_DISP_HDMIQP_HDMI_LEN) {
      *Handled = TRUE;
      break;
    }
  }
  if (!*Handled) {
    return STATUS_ACCESS_DENIED;                     // 不在两个控制器窗口内：交回原路径
  }
  if (Dev->PowerState != PowerDeviceD0) {
    // 与 VOP2 窗口同一判据：适配器不在 D0 时不访问控制器（Level 2 码带 NoAdapterSynchronization 已在分发层拒绝）
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, RKGPU_ESC_READ_PHYS, NULL, "phys %016llx (%lu words): adapter power D%d, port "
                       "%lu controller %016llx is read only in D0", In->Phys, In->Count, (int)Dev->PowerState - 1, Port, Base);
    return STATUS_DEVICE_NOT_READY;
  }
  if (Len > RKG_DISP_HDMIQP_HDMI_LEN || In->Phys - Base > RKG_DISP_HDMIQP_HDMI_LEN - Len) {
    // 整段跨出这一页：按"许可表之外"拒绝，不映射、不读
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, RKGPU_ESC_READ_PHYS, NULL, "phys %016llx (%lu words): the request crosses the "
                       "controller window of port %lu (%016llx + 0x%x); 0x811 reads only the 14 packet words "
                       "0xaa8, 0xbe0-0xbf0 and 0xc60-0xc7c", In->Phys, In->Count, Port, Base,
                       RKG_DISP_HDMIQP_HDMI_LEN);
    return STATUS_ACCESS_DENIED;
  }
  Ok = RkgDispHdmiQpPktRead(Dev->Disp, Port, (ULONG)(In->Phys - Base), In->Count, Out, &Result);
  if (Ok) {
    return STATUS_SUCCESS;
  }
  if (Result.CmuValid != 0u) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, RKGPU_ESC_READ_PHYS, NULL, "phys %016llx (%lu words): port %lu controller "
                       "%016llx offset 0x%lx: %s (cmu_status 0x%08lx, clocks off 0x%02lx)", In->Phys, In->Count, Port, Base,
                       (ULONG)(In->Phys - Base), RkgDispHdmiQpPktReasonName(Result.Reason), Result.Cmu, Result.ClkOff);
  } else {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, RKGPU_ESC_READ_PHYS, NULL, "phys %016llx (%lu words): port %lu controller "
                       "%016llx offset 0x%lx: %s (display context %s, PortPowerOff %lu, Port0AppliedValid %lu)", In->Phys,
                       In->Count, Port, Base, (ULONG)(In->Phys - Base), RkgDispHdmiQpPktReasonName(Result.Reason),
                       (Dev->Disp == NULL) ? "absent" : "present", (Dev->Disp != NULL) ? Dev->Disp->PortPowerOff[Port] : 0UL,
                       (Dev->Disp != NULL) ? Dev->Disp->Port0AppliedValid : 0UL);
  }
  // 端口没点亮、显示器关着、映射失败、时钟守卫不过与显示上下文不在都按"设备还没就绪"；许可表之外与跨段按拒绝访问
  switch (Result.Reason) {
    case RKG_DISP_HDMIQP_PKT_NO_DISP:
    case RKG_DISP_HDMIQP_PKT_NO_BASE:
    case RKG_DISP_HDMIQP_PKT_NOT_LIT:
    case RKG_DISP_HDMIQP_PKT_POWER_OFF:
    case RKG_DISP_HDMIQP_PKT_MAP:
    case RKG_DISP_HDMIQP_PKT_CLOCKS:
      return STATUS_DEVICE_NOT_READY;
    default:
      return STATUS_ACCESS_DENIED;
  }
}

// 读物理内存（先试 PMU/CRU 窗口，再试 VOP2 只读窗口，最后试两个 HDMI 控制器的只读窗口）
static NTSTATUS
GpuQueryReadPhys (PGPU_DEVICE Dev, const RK3588GPU_PHYS_READ_IN *In, PULONG Out, PBOOLEAN ReasonWritten)
{
  volatile ULONG *R;
  ULONG           i;
  NTSTATUS        Status;
  BOOLEAN         Handled = FALSE;

  *ReasonWritten = FALSE;
  if (In->Count == 0 || In->Count > RK3588GPU_REG_READ_MAX) {
    return STATUS_INVALID_PARAMETER;
  }
  R = GpuPhysWindow(Dev, In->Phys, In->Count * 4);
  if (R == NULL) {                                   // 先试 PMU/CRU 窗口，再试 VOP2 与 HDMI 只读窗口（写物理内存的码不经过这里）
    Status = GpuQueryReadPhysVop2(Dev, In, Out, &Handled);
    if (Handled) {
      *ReasonWritten = TRUE;
      return Status;
    }
    Status = GpuQueryReadPhysHdmi(Dev, In, Out, &Handled);
    if (Handled) {
      *ReasonWritten = TRUE;
      return Status;
    }
  }
  if (R == NULL) {
    return ((In->Phys & 3) != 0) ? STATUS_INVALID_PARAMETER : STATUS_ACCESS_DENIED;
  }
  for (i = 0; i < In->Count; i++) {
    Out[i] = READ_REGISTER_ULONG(&R[i]);
  }
  return STATUS_SUCCESS;
}

// 写物理内存
static NTSTATUS
GpuQueryWritePhys (PGPU_DEVICE Dev, const RK3588GPU_PHYS_WRITE_IN *In, RK3588GPU_REG_WRITE_OUT *Out)
{
  volatile ULONG *R;
  BOOLEAN         NoRead = (In->Flags & RK3588GPU_WRITE_F_NO_READ) ? TRUE : FALSE;

  if ((In->Flags & ~RK3588GPU_WRITE_F_NO_READ) != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  R = GpuPhysWindow(Dev, In->Phys, 4);
  if (R == NULL) {
    return ((In->Phys & 3) != 0) ? STATUS_INVALID_PARAMETER : STATUS_ACCESS_DENIED;
  }
  Out->Before = NoRead ? 0 : READ_REGISTER_ULONG(R);
  GpuLog('I', "write_phys %016llx <- %08x (before %08x)", In->Phys, In->Value, Out->Before);
  GpuLogPersist();                                   // PMU/CRU 写可能让 GPU 侧出事：先落盘
  WRITE_REGISTER_ULONG(R, In->Value);                // Rockchip hiword 寄存器：Value 原样写（高 16 位是写使能）
  Out->After = NoRead ? 0 : READ_REGISTER_ULONG(R);
  GpuLog('I', "write_phys %016llx after %08x", In->Phys, Out->After);
  return STATUS_SUCCESS;
}

// ---- "引擎运行时拦"（WDDM 下引擎在 StartDevice 后常在 READY，这几类码在 ENGINE_CTL STOP 之前都会被拒）

// 引擎运行时不执行的操作（持 CtlLock 调；Guard = FALSE 的操作不拦）。拒绝经 RkgEscRefuse 写一次原因。
static BOOLEAN
GpuStage0Blocked (PGPU_DEVICE Dev, ULONG Code, BOOLEAN Guard, RK3588GPU_RESULT *Result)
{
  if (!Guard || RkgEngineIsOff(Dev)) {
    return FALSE;
  }
  Result->Status = STATUS_INVALID_DEVICE_STATE;
  Result->Step = RK3588GPU_STEP_STATE;
  (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER + 1u, Code, NULL, "render engine state %ld is not OFF (ENGINE_CTL STOP first)",
                     RkgEng(Dev)->State);
  return TRUE;
}

// 引擎运行时不许直接写 GPU 寄存器或 PMU/CRU（可关掉 GPU 电源域与时钟）。
static BOOLEAN
GpuStage0WriteBlocked (PRKG_REQ Req, PCSTR What)
{
  if (RkgEngineIsOff(Req->Dev)) {
    return FALSE;
  }
  RkgEscReqRefuse(Req, RKG_ESC_R_ENGINE, "%s while the render engine state is %ld (ENGINE_CTL STOP first)", What,
                  RkgEng(Req->Dev)->State);
  return TRUE;
}

// 操作类诊断码的公共流程：取入参副本（码表已核对大小）→ Prep（有界等待的钳位）→ 取出参 → 清出参 → 拿锁（有上限，
// 取不到时 Result 返回 DEVICE_BUSY、不执行）→ 执行（Guard = TRUE：引擎不在 OFF 时不执行）→ 打包。执行与否信封 status
// 都是 0，操作本身的成败在 Result（第 0 段"操作类"）。
#define GPU_OPERATION(InType, OutType, OpName, Fn, Guard, Prep)                                                    \
  {                                                                                                                \
    InType   In;                                                                                                   \
    OutType *Out = NULL;                                                                                           \
    GPU_OP   Op;                                                                                                   \
    Status = GpuGetIn(Req, sizeof(InType), &InBuf);                                                                \
    if (!NT_SUCCESS(Status)) {                                                                                     \
      break;                                                                                                       \
    }                                                                                                              \
    In = *(const InType *)InBuf;                                                                                   \
    Prep;                                                                                                          \
    Status = GpuGetOut(Req, sizeof(OutType), (PVOID *)&Out);                                                       \
    if (!NT_SUCCESS(Status)) {                                                                                     \
      break;                                                                                                       \
    }                                                                                                              \
    RtlZeroMemory(Out, sizeof(OutType));                                                                           \
    if (GpuOpBegin(Dev, &Op, OpName, Code, *(const ULONG *)&In, &Out->Result)) {                                   \
      if (!GpuStage0Blocked(Dev, Code, (Guard), &Out->Result)) {                                                         \
        Fn(Dev, &In, Out);                                                                                         \
      }                                                                                                            \
      GpuOpEnd(Dev, &Op, Code, &Out->Result);                                                                      \
    }                                                                                                              \
    Info = sizeof(OutType);                                                                                        \
    Status = STATUS_SUCCESS;                                                                                       \
  }

// 0x816 BSTOR_PEEK：按 Label 找一块共享分配的后备存储，读 16 字节（Flags 的 bit0 置位时先写 16 字节）。管理级 + Level 2、
// 入参 32 字节 rkgpu_esc_bstor_in、出参 24 字节 rkgpu_esc_bstor_out。取用走 bstor.c 的 RkgBstorAcquire / RkgBstorRelease
// （PASSIVE 进入，取用期间持分配引用与共享后备存储的锁），视图只在本次调用内用完；按 Label 找不到时 Found = 0、
// 信封 status 仍为成功。视图已被系统解除（读不到）或锁不住页时返回失败码并写拒绝行，出参全 0。写一步先核对读，锁住页之后
// 只经锁住的页的映射写，写完解锁。
// 调用方在调用期间保持这块分配的 Lock2 映射：含 CPU 映射的分配让出被系统拒绝，视图因而不会在调用中途被解除。视图早已
// 解除、同一段地址被别的映射占用的一种，锁页也认不出（见 design.md 的访问规则），仍靠这条规则。
// 归属进程：分发层已把 hDevice 认成 Req->Device，有设备时 Owner = RkgProcessFromHandle(Device->hKmdProcess)，与 alloc.c
// 的 RkgAllocCallerProcess 同一口径（分配归属就是它）；没有 hDevice 时 Owner = NULL，只按 Label 找（本码是管理级，分发层
// 已要求 hDevice，后一路只是防御并写入日志）。
static volatile LONG RkgEscBstorGone;   // 0x816 匹配到但分配已销毁（取引用失败）的第一次日志（之后只计数）
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscBstorPeek (_Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  const rkgpu_esc_bstor_in *In = (const rkgpu_esc_bstor_in *)Req->In;   // 分发层拷好的入参副本
  rkgpu_esc_bstor_out      *Out;
  RKG_BSTOR_VIEW            View;
  PRKG_PROCESS              Owner;
  ULONG64                   Size;
  PVOID                     Addr;
  SIZE_T                    Done = 0;
  PCSTR                     Step = "read via MmCopyMemory";
  BOOLEAN                   Wrote = FALSE;
  NTSTATUS                  St;

  *OutBytes = 0;
  Out = (rkgpu_esc_bstor_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);   // 出参容量已由分发层按码表核对
  RtlZeroMemory(Out, sizeof(*Out));
  if ((In->Flags & ~(uint32_t)RKGPU_ESC_BSTOR_F_WRITE) != 0u) {
    // 写原值：其他位非 0 一律拒绝，便于核对是哪一份参数被拒
    (VOID)RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "rkgpu_esc_bstor_in.Flags 0x%lx (only bit 0 = write 16 bytes then read; "
                          "label 0x%llx offset 0x%lx)", (ULONG)In->Flags, (ULONG64)In->Label, (ULONG)In->Offset);
    return STATUS_INVALID_PARAMETER;
  }
  Owner = (Req->Device != NULL) ? RkgProcessFromHandle(Req->Device->hKmdProcess) : NULL;
  St = RkgBstorAcquire(Req->Dev, Owner, In->Label, &View);
  if (!NT_SUCCESS(St)) {
    // 没有这个 Label（以及匹配到但分配已销毁，RkgAllocRefByHandle 返回 INVALID_HANDLE）：Found = 0、信封 status 成功
    if (St == STATUS_NOT_FOUND) {
      GpuLog('I', "escape BSTOR_PEEK: label 0x%llx not found (owner %p%s), found=0", (ULONG64)In->Label, Owner,
             (Req->Device == NULL) ? ", no hDevice, matched by label only" : "");
    } else {
      if (InterlockedIncrement(&RkgEscBstorGone) == 1) {
        GpuLog('W', "escape BSTOR_PEEK: label 0x%llx acquire -> 0x%08x (owner %p%s), reported found=0; later matching labels "
               "whose allocation is gone are only counted", (ULONG64)In->Label, St, Owner,
               (Req->Device == NULL) ? ", no hDevice, matched by label only" : "");
      }
    }
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  // 取用成功时持着共享后备存储的锁（APC_LEVEL）：销毁分配与换地址要等这一段结束。锁是叶子锁，这一段只做有界的拷贝：
  // 读一次 16 字节，写一次 16 字节（写这一步另加锁页与一份映射，用完当场解锁、解除映射）。日志与拒绝行都在
  // RkgBstorRelease 之后写。入参与出参都在分发层的内核缓冲里，不会缺页到用户地址。
  // 系统让出并丢弃提交时会解除视图而不通知驱动，地址可能已经失效：读经 MmCopyMemory（不蓝屏）；写先核对读，再锁住这几页
  // 经锁住的映射写——核对读与写入之间系统解除视图时，写入落在仍锁住的页上，不缺页。读不到或锁不住时一个字节也不写、
  // Read 不填，拒绝行按步骤区分。
  Size = View.Size;
  if ((ULONG64)In->Offset + (ULONG64)sizeof(In->Write) > Size) {
    RkgBstorRelease(&View);
    (VOID)RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "Offset 0x%lx + 16 exceeds allocation size 0x%llx (label 0x%llx, owner %p)",
                          (ULONG)In->Offset, Size, (ULONG64)In->Label, Owner);
    return STATUS_INVALID_PARAMETER;
  }
  Addr = View.Addr;
  St = STATUS_SUCCESS;
  if ((In->Flags & RKGPU_ESC_BSTOR_F_WRITE) != 0u) {
    St = RkgBstorViewWrite(&View, In->Offset, In->Write, (ULONG)sizeof(In->Write), &Done);     // 先写
    Step = "write (check read via MmCopyMemory, then MmProbeAndLockPages)";
    Wrote = NT_SUCCESS(St);
  }
  if (NT_SUCCESS(St)) {
    St = RkgBstorViewRead(&View, In->Offset, Out->Read, (ULONG)sizeof(Out->Read), &Done);    // 再读
    Step = "read via MmCopyMemory";
  }
  RkgBstorRelease(&View);
  if (!NT_SUCCESS(St)) {
    RtlZeroMemory(Out, sizeof(*Out));
    (VOID)RkgEscReqRefuse(Req, RKG_ESC_R_OTHER, "backing store view %p (label 0x%llx owner %p size 0x%llx offset 0x%lx): %s "
                          "-> 0x%08x, %Iu/16 bytes: unmapped (offered and discarded), unreadable or not lockable; %s",
                          Addr, (ULONG64)In->Label, Owner, Size, (ULONG)In->Offset, Step, St, Done,
                          Wrote ? "the 16 bytes were written before the read failed" : "nothing written");
    return St;
  }
  Out->Found = 1u;
  Out->Size = (Size > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Size;
  GpuLog('I', "escape BSTOR_PEEK: label 0x%llx owner %p found, size 0x%llx offset 0x%lx flags 0x%lx", (ULONG64)In->Label,
         Owner, Size, (ULONG)In->Offset, (ULONG)In->Flags);
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// 0x817 CPUEV_FIRE：对调用者的设备置位一次调试用的 CPU 事件（管理级 + Level 2、入参 8 字节 rkgpu_esc_cpuev_fire_in、
// 出参 4 字节 rkgpu_esc_cpuev_fire_out）。入参只接受 RKG_CPUEV_KIND_DEBUG，Reserved 必须为 0；调用者没有 hDevice（分发层
// 认不出设备的防御路径）时拒绝。置位只进待报环（RkgCpuEvPost），工作项随后在 PASSIVE 置位，所以 Matched 恒写 0——
// 调用方以自己等的事件是否被置位为准（见 docs/kmd/uapi/cpu-event/reference.md）。
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscCpuEvFire (_Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  const rkgpu_esc_cpuev_fire_in *In  = (const rkgpu_esc_cpuev_fire_in *)Req->In;
  rkgpu_esc_cpuev_fire_out      *Out;

  *OutBytes = 0;
  Out = (rkgpu_esc_cpuev_fire_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);   // 出参容量已由分发层按码表核对
  RtlZeroMemory(Out, sizeof(*Out));
  if (In == NULL || Req->Device == NULL) {
    // 入参副本总在（InSize = 8）；没有 hDevice 是分发层的管理级判定之后的防御，两种都写出字段与取值。
    (VOID)RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "hDevice %p (a device of this adapter is required), kind %lu", Req->Device,
                          (In != NULL) ? In->Kind : 0ul);
    return STATUS_INVALID_PARAMETER;
  }
  if (In->Kind != RKG_CPUEV_KIND_DEBUG) {
    (VOID)RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "rkgpu_esc_cpuev_fire_in.Kind 0x%lx (only 0x%x = DEBUG is accepted), "
                          "Reserved 0x%lx, hDevice %p", (ULONG)In->Kind, (ULONG)RKG_CPUEV_KIND_DEBUG, (ULONG)In->Reserved,
                          Req->Device);
    return STATUS_INVALID_PARAMETER;
  }
  if (In->Reserved != 0u) {
    (VOID)RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "rkgpu_esc_cpuev_fire_in.Reserved 0x%lx (must be 0), Kind 0x%lx, hDevice %p",
                          (ULONG)In->Reserved, (ULONG)In->Kind, Req->Device);
    return STATUS_INVALID_PARAMETER;
  }
  RkgCpuEvPost(Req->Dev, Req->Device, RKG_CPUEV_KIND_DEBUG, 0);
  Out->Matched = 0;
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// 诊断段 16 个存活码。返回 = 信封 status；*OutBytes = 写出的
// 出参字节数（第 0 段 IOCTL 的 Information）。8 个 EOPNOTSUPP 码（POWER_*/RESET/L2/FW_*）在码表层已拦掉，到不了这里。
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscDiag (_Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  PGPU_DEVICE Dev = Req->Dev;
  ULONG       Code = Req->EscapeCode;
  NTSTATUS    Status = STATUS_INVALID_DEVICE_REQUEST;
  ULONG       Info = 0;
  PVOID       InBuf = NULL;
  PVOID       OutBuf = NULL;

  switch (Code) {
  case RKGPU_ESC_GET_STATE:
    Status = GpuGetOut(Req, sizeof(RK3588GPU_STATE), &OutBuf);
    if (NT_SUCCESS(Status)) {
      Status = GpuQueryState(Dev, (RK3588GPU_STATE *)OutBuf);
      Info = sizeof(RK3588GPU_STATE);
    }
    break;

  case RKGPU_ESC_GET_LOG: {
    ULONG64  From;
    ULONG64  Dropped;
    ULONG    Copied;
    ULONG    TextMax;

    Status = GpuGetIn(Req, sizeof(RK3588GPU_LOG_IN), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    From = ((const RK3588GPU_LOG_IN *)InBuf)->From;  // 先拷输入
    Status = GpuGetOut(Req, sizeof(RK3588GPU_LOG_OUT) + 1, &OutBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    TextMax = (ULONG)min(Req->Size - RKGPU_ESC_ARGS_OFFSET - sizeof(RK3588GPU_LOG_OUT), (size_t)0x100000);
    GpuLogRead(&From, (PCHAR)OutBuf + sizeof(RK3588GPU_LOG_OUT), TextMax, &Copied, &Dropped);
    ((RK3588GPU_LOG_OUT *)OutBuf)->Next = From;
    ((RK3588GPU_LOG_OUT *)OutBuf)->Dropped = Dropped;
    Info = sizeof(RK3588GPU_LOG_OUT) + Copied;
    break;
  }

  case RKGPU_ESC_READ_REG: {
    RK3588GPU_REG_READ_IN In;

    Status = GpuGetIn(Req, sizeof(In), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    In = *(const RK3588GPU_REG_READ_IN *)InBuf;
    if (In.Count == 0 || In.Count > RK3588GPU_REG_READ_MAX) {
      RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "Count %lu (1..%u), Offset 0x%lx", In.Count, RK3588GPU_REG_READ_MAX, In.Offset);
      Status = STATUS_INVALID_PARAMETER;
      break;
    }
    Status = GpuGetOut(Req, (size_t)In.Count * 4, &OutBuf);
    if (NT_SUCCESS(Status)) {
      Status = GpuQueryReadReg(Dev, &In, (PULONG)OutBuf);
      Info = NT_SUCCESS(Status) ? In.Count * 4 : 0;
      if (!NT_SUCCESS(Status)) {
        RkgEscReqRefuse(Req, (Status == STATUS_DEVICE_NOT_READY) ? RKG_ESC_R_BUSY : RKG_ESC_R_ARG,
                        "Offset 0x%lx Count %lu (4-byte aligned, end <= RegsLen 0x%lx), HwState %s -> 0x%08x", In.Offset,
                        In.Count, Dev->RegsLen, GpuStateName(Dev->HwState), Status);
      }
    }
    break;
  }

  case RKGPU_ESC_WRITE_REG: {
    RK3588GPU_REG_WRITE_IN In;

    Status = GpuGetIn(Req, sizeof(In), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    In = *(const RK3588GPU_REG_WRITE_IN *)InBuf;
    Status = GpuGetOut(Req, sizeof(RK3588GPU_REG_WRITE_OUT), &OutBuf);
    if (NT_SUCCESS(Status) && GpuStage0WriteBlocked(Req, "write_reg")) {
      Status = STATUS_INVALID_DEVICE_STATE;            // 引擎运行时不许直接写 GPU 寄存器
    } else if (NT_SUCCESS(Status)) {
      Status = GpuQueryWriteReg(Dev, &In, (RK3588GPU_REG_WRITE_OUT *)OutBuf);
      Info = NT_SUCCESS(Status) ? sizeof(RK3588GPU_REG_WRITE_OUT) : 0;
      if (!NT_SUCCESS(Status)) {
        RkgEscReqRefuse(Req, (Status == STATUS_DEVICE_NOT_READY) ? RKG_ESC_R_BUSY : RKG_ESC_R_ARG,
                        "Offset 0x%lx Flags 0x%lx (4-byte aligned, below RegsLen 0x%lx, flags only 0x%x), HwState %s -> "
                        "0x%08x", In.Offset, In.Flags, Dev->RegsLen, RK3588GPU_WRITE_F_NO_READ, GpuStateName(Dev->HwState),
                        Status);
      }
    }
    break;
  }

  case RKGPU_ESC_AS_DUMP:
  case RKGPU_ESC_MCU_READ: {
    LARGE_INTEGER Timeout;
    BOOLEAN       Dump = (Code == RKGPU_ESC_AS_DUMP);
    RK3588GPU_AS_DUMP_IN  DumpIn = { 0 };
    RK3588GPU_MCU_READ_IN ReadIn = { 0 };

    Status = GpuGetIn(Req, Dump ? sizeof(DumpIn) : sizeof(ReadIn), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    if (Dump) {
      DumpIn = *(const RK3588GPU_AS_DUMP_IN *)InBuf;
      Status = GpuGetOut(Req, sizeof(RK3588GPU_AS_DUMP_OUT), &OutBuf);
    } else {
      ReadIn = *(const RK3588GPU_MCU_READ_IN *)InBuf;
      if (ReadIn.Length == 0 || ReadIn.Length > RKGPU_ESC_MCU_READ_MAX) {
        RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "Length %lu (1..%u), McuVa 0x%llx", ReadIn.Length, RKGPU_ESC_MCU_READ_MAX,
                        (ULONG64)ReadIn.McuVa);
        Status = STATUS_INVALID_PARAMETER;
      } else {
        Status = GpuGetOut(Req, ReadIn.Length, &OutBuf);
      }
    }
    if (!NT_SUCCESS(Status)) {
      break;
    }
    // 页表和段内存可能正被并发释放：拿操作锁（最多等 2 s；超时 = 未持有 → DEVICE_BUSY）
    Timeout.QuadPart = -10000LL * GPU_QUERY_LOCK_TIMEOUT_MS;
    if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout)) {
      RkgEscReqRefuse(Req, RKG_ESC_R_BUSY, "CtlLock busy for %u ms (a reset or an engine operation holds it), HwState %s",
                      GPU_QUERY_LOCK_TIMEOUT_MS, GpuStateName(Dev->HwState));
      Status = STATUS_DEVICE_BUSY;
      break;
    }
    if (Dump) {
      Status = GpuQueryAsDump(Dev, &DumpIn, (RK3588GPU_AS_DUMP_OUT *)OutBuf);
      Info = NT_SUCCESS(Status) ? sizeof(RK3588GPU_AS_DUMP_OUT) : 0;
    } else {
      Status = GpuQueryMcuRead(Dev, &ReadIn, (PUCHAR)OutBuf);
      Info = NT_SUCCESS(Status) ? ReadIn.Length : 0;
    }
    RkgLockRelease(&Dev->CtlLock);
    if (!NT_SUCCESS(Status) && Dump) {
      RkgEscReqRefuse(Req, (Status == STATUS_DEVICE_NOT_READY) ? RKG_ESC_R_BUSY : RKG_ESC_R_ARG,
                      "As %lu (0..%u) Flags 0x%lx (only 0x%x), HwState %s -> 0x%08x", DumpIn.As, GPU_AS_COUNT - 1u,
                      DumpIn.Flags, RK3588GPU_AS_F_WALK, GpuStateName(Dev->HwState), Status);
    } else if (!NT_SUCCESS(Status)) {
      RkgEscReqRefuse(Req, (Status == STATUS_DEVICE_NOT_READY) ? RKG_ESC_R_BUSY : RKG_ESC_R_ARG,
                      "McuVa 0x%llx Length %lu (4-byte aligned, 4..65536, below 4 GiB, mapped), HwState %s (needs "
                      "FW_LOADED or FW_RUNNING) -> 0x%08x", (ULONG64)ReadIn.McuVa, ReadIn.Length,
                      GpuStateName(Dev->HwState), Status);
    }
    break;
  }

  case RKGPU_ESC_READ_PHYS: {
    RK3588GPU_PHYS_READ_IN In;
    BOOLEAN                ReasonWritten = FALSE;

    Status = GpuGetIn(Req, sizeof(In), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    In = *(const RK3588GPU_PHYS_READ_IN *)InBuf;
    if (In.Count == 0 || In.Count > RK3588GPU_REG_READ_MAX) {
      RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "Count %lu (1..%u), Phys %016llx", In.Count, RK3588GPU_REG_READ_MAX,
                      (ULONG64)In.Phys);
      Status = STATUS_INVALID_PARAMETER;
      break;
    }
    Status = GpuGetOut(Req, (size_t)In.Count * 4, &OutBuf);
    if (NT_SUCCESS(Status)) {
      Status = GpuQueryReadPhys(Dev, &In, (PULONG)OutBuf, &ReasonWritten);
      Info = NT_SUCCESS(Status) ? In.Count * 4 : 0;
      if (!NT_SUCCESS(Status)) {
        if (ReasonWritten) {
          Req->Refused = TRUE;                         // VOP2 与 HDMI 窗口的原因已由各自入口写出
        } else {
          RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "Phys %016llx Count %lu: %s -> 0x%08x", (ULONG64)In.Phys, In.Count,
                          ((In.Phys & 3) != 0) ? "not 4-byte aligned" :
                          "not inside the PMU1, CRU, VOP2 or HDMI read window", Status);
        }
      }
    }
    break;
  }

  case RKGPU_ESC_WRITE_PHYS: {
    RK3588GPU_PHYS_WRITE_IN In;

    Status = GpuGetIn(Req, sizeof(In), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    In = *(const RK3588GPU_PHYS_WRITE_IN *)InBuf;
    Status = GpuGetOut(Req, sizeof(RK3588GPU_REG_WRITE_OUT), &OutBuf);
    if (NT_SUCCESS(Status) && GpuStage0WriteBlocked(Req, "write_phys")) {
      Status = STATUS_INVALID_DEVICE_STATE;            // 引擎运行时不许写 PMU/CRU（可关掉 GPU 电源域/时钟）
    } else if (NT_SUCCESS(Status)) {
      Status = GpuQueryWritePhys(Dev, &In, (RK3588GPU_REG_WRITE_OUT *)OutBuf);
      Info = NT_SUCCESS(Status) ? sizeof(RK3588GPU_REG_WRITE_OUT) : 0;
      if (!NT_SUCCESS(Status)) {
        RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "Phys %016llx Flags 0x%lx: %s -> 0x%08x", (ULONG64)In.Phys, In.Flags,
                        ((In.Flags & ~RK3588GPU_WRITE_F_NO_READ) != 0) ? "flags other than NO_READ" :
                        (((In.Phys & 3) != 0) ? "not 4-byte aligned" : "not inside the PMU1 or CRU write window"), Status);
      }
    }
    break;
  }

  case RKGPU_ESC_POWER_CYCLE: {
    RK3588GPU_POWER_CYCLE_IN In;

    Status = GpuGetIn(Req, sizeof(In), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    In = *(const RK3588GPU_POWER_CYCLE_IN *)InBuf;
    Status = GpuGetOut(Req, sizeof(RK3588GPU_POWER_CYCLE_OUT), &OutBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    // 操作类：信封 status 恒为成功，循环本身的成败在 Result.Status 与 Result.Step（同 GPU_OPERATION 的写法）。
    // 开关、OffMs、Mode 与状态的判定在执行体里持 CtlLock 做，拒绝原因写日志。
    (VOID)RkgPowerCycleTest(Dev, In.OffMs, In.Mode, (RK3588GPU_POWER_CYCLE_OUT *)OutBuf);
    Status = STATUS_SUCCESS;
    Info = sizeof(RK3588GPU_POWER_CYCLE_OUT);
    break;
  }

  case RKGPU_ESC_DISP_RESUME: {
    Status = GpuGetOut(Req, sizeof(RK3588GPU_DISP_RESUME_OUT), &OutBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    // 操作类：信封 status 恒为成功，模拟本身的成败在 Result.Status 与 Result.Step。
    // 开关、显示上下文与接管记录的判定在执行体里做（dispout_resume.c），拒绝原因写日志、同一原因只写第一次。
    RkgDispResumeSim(Dev, (RK3588GPU_DISP_RESUME_OUT *)OutBuf);
    Status = STATUS_SUCCESS;
    Info = sizeof(RK3588GPU_DISP_RESUME_OUT);
    break;
  }

  case RKGPU_ESC_IRQ_TEST:
    // 不设"引擎运行即拒"闸门（Guard = FALSE）；判据 = 该路 IsrCount 增量（工具前后各读一次诊断计数）。
    // 有界等待 ≤ 500 ms（GpuOpIrqTest 自身允许到 10 s，这里先钳）。引擎运行时可用由 hw.c 保证。
    GPU_OPERATION(RK3588GPU_IRQ_TEST_IN, RK3588GPU_IRQ_TEST_OUT, "irq-test", GpuOpIrqTest, FALSE,
                  RkgEscClampMs((uint32_t *)&In.TimeoutMs, RKGPU_ESC_IRQ_TEST_MAX_MS))
    break;
  case RKGPU_ESC_PING:
    // 闸门保留（Guard = TRUE；GpuOpPing 会改 JOB 屏蔽，与运行中的引擎/看门狗冲突）；≤ 100 ms
    GPU_OPERATION(RK3588GPU_PING_IN, RK3588GPU_PING_OUT, "ping", GpuOpPing, TRUE,
                  RkgEscClampMs((uint32_t *)&In.TimeoutMs, RKGPU_ESC_PING_MAX_MS))
    break;
  case RKGPU_ESC_ACPI_EVAL:
    // ACPI 方法里有 PWOF（断电）、CLKD 等，引擎运行时一律拦（STEP_STATE）；无等待参数
    GPU_OPERATION(RK3588GPU_ACPI_EVAL_IN, RK3588GPU_ACPI_EVAL_OUT, "acpi-eval", GpuOpAcpiEval, TRUE, (VOID)0)
    break;

  case RKGPU_ESC_HWC_SAMPLE: {
    // Mali 硬件性能计数器取一次样本（结构见共享头 rk3588gpu_wddm.h）。操作类：信封 status 恒为成功，采样的成败在出参 result 与 reason。
    // 引擎运行时仍然受理：采样只翻 GLB_REQ 的一位，不改中断屏蔽，不停引擎。
    rkgpu_esc_hwc_in   In;
    rkgpu_esc_hwc_out *Out;
    LARGE_INTEGER      Timeout;
    ULONG              Bytes = 0;

    Status = GpuGetIn(Req, sizeof(In), &InBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    In = *(const rkgpu_esc_hwc_in *)InBuf;
    RkgEscClampMs(&In.timeout_ms, RKGPU_ESC_HWC_MAX_MS);
    Status = GpuGetOut(Req, sizeof(*Out), &OutBuf);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    Out = (rkgpu_esc_hwc_out *)OutBuf;
    RtlZeroMemory(Out, sizeof(*Out));
    Timeout.QuadPart = -10000LL * GPU_QUERY_LOCK_TIMEOUT_MS;
    if (In.flags != 0) {
      GpuHwcRefuse(Dev, RKGPU_HWC_R_BAD_ARGS, STATUS_INVALID_PARAMETER, In.flags, Out);
    } else if (Dev->HwCounters != 1u) {
      GpuHwcRefuse(Dev, RKGPU_HWC_R_SWITCH_OFF, STATUS_NOT_SUPPORTED, Dev->HwCounters, Out);
    } else if (!RkgLockAcquireTimeout(&Dev->CtlLock, &Timeout)) {
      GpuHwcRefuse(Dev, RKGPU_HWC_R_BUSY, STATUS_DEVICE_BUSY, GPU_QUERY_LOCK_TIMEOUT_MS, Out);
    } else {
      RkgHwGateShared(Req->Eng);                     // TDR 的复位不持 CtlLock，持 HwGate 独占：两把锁都拿才与全部复位路径互斥
      Bytes = GpuHwcSample(Dev, In.timeout_ms, Out, (PUCHAR)(Out + 1),
                           (ULONG)(Req->Size - RKGPU_ESC_ARGS_OFFSET - sizeof(*Out)));
      RkgHwGateRelease(Req->Eng);
      RkgLockRelease(&Dev->CtlLock);
    }
    Info = (ULONG)sizeof(*Out) + Bytes;
    Status = STATUS_SUCCESS;
    break;
  }

  case RKGPU_ESC_BSTOR_PEEK:
    // 共享后备存储的 16 字节读写（KMD-MEM-BSTOR 的测试入口）；按 Label 找不到时 Found = 0、信封 status 成功。
    Status = RkgEscBstorPeek(Req, &Info);
    break;

  case RKGPU_ESC_CPUEV_FIRE:
    // 对调用者的设备置位一次调试用的 CPU 事件（KMD-UAPI-CPUEV 的测试入口）；Matched 恒 0，结果看事件本身。
    Status = RkgEscCpuEvFire(Req, &Info);
    break;

  default:
    Status = STATUS_INVALID_DEVICE_REQUEST;          // 码表与 switch 同源，走不到
    break;
  }

  *OutBytes = NT_SUCCESS(Status) ? Info : 0;
  return Status;
}

// =====================================================================================================================
// 4. 渲染段存活码（engine.c 的 RkgIo_*，签名 (PRKG_REQ, Args*)）
// =====================================================================================================================

// ENGINE 属性的码要求引擎 READY 并持 Eng->Rundown；复位中不等（Level 0 Escape 不许等）。
// 状态、rundown 与运行时电源断电交给纯函数 RkgGpuRtpmEntryGate 判：断电完成后（引擎 SUSPENDED、RtpmOff 为 1、rundown
// 已重开）放行。经这里的码（DEV_QUERY、TILER_HEAP_CREATE/DESTROY）只读缓存或只改内存；DEV_QUERY 的 TIMESTAMP_INFO
// 要读寄存器，调用者在进这里之前已取活跃引用（GPU 已返回 F0），这里看到的是 READY。
// WaitSwitch 为 TRUE（DEV_QUERY）时，运行时电源切换进行中（引擎 SUSPENDED、RtpmOff 为 1、rundown 已收掉，约 20～31 ms）
//   的拒绝先等这次切换结束再判一次：切换工作项持 CtlLock 做完整个下电或上电，这里按 2 s 上限取一次 CtlLock 立即放掉，
//   取到即说明切换已结束。调用者不持任何驱动锁（分发层的设备查找已放 DevListLock）；不唤醒 GPU
static NTSTATUS
RkgEscEngineEnter (_Inout_ PRKG_REQ Req, _In_ BOOLEAN WaitSwitch)
{
  PRKG_ENGINE   Eng = Req->Eng;
  LONG          State;
  ULONG         Gate;
  ULONG         Held;
  ULONG         Off;
  ULONG         WaitedMs = 0;
  BOOLEAN       Waited = FALSE;
  BOOLEAN       Locked = FALSE;
  ULONGLONG     T0;
  LARGE_INTEGER Timeout;

  if (Eng == NULL) {
    RkgEscReqRefuse(Req, RKG_ESC_R_ENGINE, "engine context is NULL (adapter %p)", Req->Dev);   // 分发层已核非空，防御
    return STATUS_INVALID_DEVICE_STATE;
  }
  Held = ExAcquireRundownProtection(&Eng->Rundown) ? 1u : 0u;
  State = Eng->State;
  Off = (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u;
  if (WaitSwitch && RkgGpuRtpmEntryWaitSwitch((uint32_t)State, (Held != 0u) ? 0u : 1u, Off) != 0u) {
    T0 = KeQueryInterruptTime();
    Timeout.QuadPart = -10000LL * GPU_QUERY_LOCK_TIMEOUT_MS;
    Locked = RkgLockAcquireTimeout(&Req->Dev->CtlLock, &Timeout);
    if (Locked) {
      RkgLockRelease(&Req->Dev->CtlLock);
    }
    WaitedMs = (ULONG)((KeQueryInterruptTime() - T0) / 10000u);
    Waited = TRUE;
    Held = ExAcquireRundownProtection(&Eng->Rundown) ? 1u : 0u;   // 第一次判定时没有取到，这里不用先放
    State = Eng->State;
    Off = (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u;
  }
  Gate = RkgGpuRtpmEntryGate((uint32_t)State, (Held != 0u) ? 0u : 1u, Off);
  if (Gate != RKG_PS_GATE_OK && Gate != RKG_PS_GATE_OK_RTPM_OFF) {
    // 拒绝要写原因：对象是渲染引擎，字段是状态（0 OFF、1 READY、2 RESETTING、3 LOST、
    // 4 SUSPENDED）或 rundown 的状态。状态不对的四种按码只写第一次；rundown 已收掉的一行三个入口共用；
    // 等过切换仍不放行的单用一格
    if (Waited) {
      RkgEscReqRefuse(Req, RKG_ESC_R_RTPM_SWITCH, "waited %lu ms for the runtime power switch (CtlLock %s within %u ms), "
                      "then: render engine state %ld (1 READY, 4 SUSPENDED), RtpmOff %lu, rundown %s", WaitedMs,
                      Locked ? "taken" : "not taken", GPU_QUERY_LOCK_TIMEOUT_MS, State, Off,
                      (Held != 0u) ? "open" : "closed");
    } else if (Gate == RKG_PS_GATE_REF_STATE) {
      RkgEscReqRefuse(Req, RKG_ESC_R_ENGINE, "render engine state %ld (0 OFF, 2 RESETTING, 3 LOST, 4 SUSPENDED; this code "
                      "needs 1 READY%s)", State, (State == RKGPU_ENGINE_SUSPENDED) ? ", only a resume makes it usable" : "");
    } else {
      Req->Refused = TRUE;
      RkgEngineRundownRefused(Eng, "escape");
    }
    if (Held != 0u) {
      ExReleaseRundownProtection(&Eng->Rundown);
    }
    return STATUS_INVALID_DEVICE_STATE;              // SUSPENDED / RESETTING / LOST / rundown 已收掉
  }
  return STATUS_SUCCESS;
}

// 放引擎的 rundown 引用（Eng->Rundown），与 RkgEscEngineEnter 成对
static VOID
RkgEscEngineLeave (_In_ PRKG_ENGINE Eng)
{
  ExReleaseRundownProtection(&Eng->Rundown);
}

// 呈现 BLT 登记的拒绝原因名（下标 = render.h 的 RKG_PBLT_REG_R_*）。字段级的原因另有 RkgDispCalcPBltReasonName。
static const PCSTR RkgEscPBltReasonName[RKG_PBLT_REG_R_COUNT] = {
  "context",          // RKG_PBLT_REG_R_CTX
  "system-context",   // RKG_PBLT_REG_R_SYSTEM
  "null-context",     // RKG_PBLT_REG_R_NULL
  "fields",           // RKG_PBLT_REG_R_FIELDS
};

// 登记载荷的原值（登记、覆盖、拒绝三种行都打一遍：这些值是用户态给的，核对时要看出拒的是哪一份）
#define RKG_ESC_PBLT_REGFMT "magic 0x%08x version %u flags 0x%x src fmt %u group %u queue %u template %llx/%u swap %llx/%u reserved %u"
#define RKG_ESC_PBLT_REGARG(R)  (R)->Magic, (ULONG)(R)->Version, (R)->Flags, (ULONG)(R)->SrcFormat, (R)->GroupSize, \
                                (R)->QueueIndex, (R)->TemplateVa, (R)->TemplateSize, (R)->SwapVa, (R)->SwapSize, (R)->Reserved

/* 登记 / 覆盖 / 清除一份呈现 BLT 的拷贝模板。
   登记对象是交帧用的那个上下文，句柄走 pEscape->hContext（DXGKARG_ESCAPE 的驱动上下文句柄，与 GROUP_GET_STATE 同一套语义、
   由 dxgkrnl 换算）。两段模板长度都为 0 = 清除；其余先过 RkgDispCalcPBltRegCheck
   （魔数、版本、Flags、队列号、工作组尺寸、两段模板流的地址与长度、源格式）。只有普通上下文能登记：
   系统上下文与空上下文都返返回 STATUS_INVALID_PARAMETER。PASSIVE（分发层在 PASSIVE）；副本在 RKG_CONTEXT.PBltLock 下
   整块拷贝，日志一律在锁外。发现日志：登记、覆盖、清除各一行 'I'；拒绝每种原因只写第一次的详情 'W'，之后只计数。 */
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscPresentBltReg (_In_ PGPU_DEVICE Dev, _In_ PRKG_DEVICE D, _In_ const DXGKARG_ESCAPE *pEscape,
                     _In_ RKG_PRESENT_BLT_REG *Reg)
{
  PRKG_CONTEXT C = (PRKG_CONTEXT)pEscape->hContext;
  RKG_WSTAT   *W;
  ULONG        Why = RKG_PBLT_REG_R_FIELDS;
  ULONG        Chk = RKG_DISP_PBLT_OK;
  BOOLEAN      Clear;
  BOOLEAN      Had;
  KIRQL        Irql;
  LONG         Nth;

  if (Dev->Eng == NULL) {
    return STATUS_INVALID_DEVICE_STATE;              // 引擎对象已收起（停设备途中），与 DEVICE_INFO 同口径
  }
  W = &Dev->Eng->WStat;
  if (C == NULL || C->Magic != RKG_CONTEXT_MAGIC || C->Device != D) {
    Why = RKG_PBLT_REG_R_CTX;                        // 没带 hContext / 伪造句柄 / 别的设备的上下文
    goto Reject;
  }
  if (C->System) {
    Why = RKG_PBLT_REG_R_SYSTEM;                     // 系统上下文不交帧，没有可登记的对象
    goto Reject;
  }
  if (C->Null) {
    Why = RKG_PBLT_REG_R_NULL;                       // 空上下文（无私有数据的 GdiContext）不交帧
    goto Reject;
  }

  Clear = (Reg->TemplateSize == 0u && Reg->SwapSize == 0u) ? TRUE : FALSE;
  if (Clear) {
    // 清除仍核魔数与版本：一块没填的缓冲不该把别的上下文的登记清掉
    if (Reg->Magic != RKG_PRESENT_BLT_REG_MAGIC) {
      Chk = RKG_DISP_PBLT_E_MAGIC;
      goto Reject;
    }
    if (Reg->Version != RKG_PRESENT_BLT_REG_VERSION) {
      Chk = RKG_DISP_PBLT_E_VERSION;
      goto Reject;
    }
  } else {
    // 队列号按交帧上下文里队列的条数核（组的队列数，CreateContext 时就定了）
    Chk = RkgDispCalcPBltRegCheck(Reg, (C->Group != NULL) ? C->Group->QueueCount : 0u);
    if (Chk != RKG_DISP_PBLT_OK) {
      goto Reject;
    }
  }

  KeAcquireSpinLock(&C->PBltLock, &Irql);
  Had = C->PBltValid;
  if (Clear) {
    RtlZeroMemory(&C->PBltReg, sizeof(C->PBltReg));
    C->PBltValid = FALSE;
  } else {
    C->PBltReg = *Reg;
    C->PBltValid = TRUE;
  }
  KeReleaseSpinLock(&C->PBltLock, Irql);

  if (Clear) {
    InterlockedIncrement(&W->PBltClears);
    GpuLog('I', "escape PRESENT_BLT_REG: context %p cleared (%s), device %p", C,
           Had ? "dropped the previous registration" : "nothing was registered", D);
  } else if (Had) {
    InterlockedIncrement(&W->PBltRegs);
    InterlockedIncrement(&W->PBltOverwrites);
    GpuLog('I', "escape PRESENT_BLT_REG: context %p overwrote the previous registration: " RKG_ESC_PBLT_REGFMT " (device %p)", C,
           RKG_ESC_PBLT_REGARG(Reg), D);
  } else {
    InterlockedIncrement(&W->PBltRegs);
    GpuLog('I', "escape PRESENT_BLT_REG: context %p registered: " RKG_ESC_PBLT_REGFMT " (device %p)", C,
           RKG_ESC_PBLT_REGARG(Reg), D);
  }
  return STATUS_SUCCESS;

Reject:
  InterlockedIncrement(&W->PBltRejects);
  Nth = InterlockedIncrement(&W->PBltReasons[Why]);
  if (Nth == 1) {                                    // 同一个原因只写第一次的详情，之后只计数
    if (Chk != RKG_DISP_PBLT_OK) {
      GpuLog('W', "escape PRESENT_BLT_REG refused: reason %s: %s, field %s; " RKG_ESC_PBLT_REGFMT ", context %p device %p -> 0x%08x",
             RkgEscPBltReasonName[Why], RkgDispCalcPBltReasonName(Chk), RkgDispCalcPBltRegField(Chk), RKG_ESC_PBLT_REGARG(Reg), C, D,
             (ULONG)STATUS_INVALID_PARAMETER);
    } else {
      GpuLog('W', "escape PRESENT_BLT_REG refused: reason %s; " RKG_ESC_PBLT_REGFMT ", context %p device %p -> 0x%08x",
             RkgEscPBltReasonName[Why], RKG_ESC_PBLT_REGARG(Reg), C, D, (ULONG)STATUS_INVALID_PARAMETER);
    }
  }
  return STATUS_INVALID_PARAMETER;
}

// 呈现时长查询的行限频：每个源前 3 次、之后每 256 次写一行。三个用户态驱动每次交帧都会问，不限频会灌满日志。
#define RKG_ESC_PDUR_LOG_FIRST  3L
#define RKG_ESC_PDUR_LOG_EVERY  256L

static volatile LONG RkgEscPdurCalls[RKG_DISP_SRC_COUNT];
static volatile LONG RkgEscPdurRejectVersion;   // 版本不对的次数（第一次写详情）
static volatile LONG RkgEscPdurRejectSource;    // 源号越界的次数（第一次写详情）
static volatile LONG RkgEscPdurRejectNoDisp;    // 没有显示上下文的次数（第一次写详情）

/* 呈现时长的查询：用户态驱动给出源号与想要的一帧时长，内核回两个最接近的可达时长与原因码。
   版本不是 1 或源号大于 2 时按信封的参数错误拒绝（每种原因写一次对象与取值）；
   其余一律成功返回，不支持时两个回答都是 0 并填原因码（0 = 支持，按名义帧长时也是 0/0）。
   行每源前 3 次、之后每 256 次写一行。PASSIVE（分发层在 PASSIVE）；读时序与能力由 RkgDispVrrQueryDuration 做。 */
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscPresentDurationQuery (_Inout_ PRKG_REQ Req, _Inout_ RKG_PRESENT_DURATION_QUERY *Q)
{
  PRKG_DISP Disp;
  uint32_t  Smaller = 0u;
  uint32_t  Larger = 0u;
  uint32_t  Reason = RKG_PDUR_REASON_NO_TIMING;
  LONG      Nth;

  Disp = (Req->Dev != NULL) ? Req->Dev->Disp : NULL;
  if (Q->Version != RKG_PRESENT_DURATION_QUERY_VERSION) {
    if (InterlockedIncrement(&RkgEscPdurRejectVersion) == 1) {
      GpuLog('W', "escape PRESENT_DURATION_QUERY refused: version %lu (only %u), source %lu desired %lu, device %p",
             (ULONG)Q->Version, RKG_PRESENT_DURATION_QUERY_VERSION, (ULONG)Q->VidPnSourceId,
             (ULONG)Q->DesiredPresentDuration, Req->Dev);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Q->VidPnSourceId >= RKG_DISP_SRC_COUNT) {
    if (InterlockedIncrement(&RkgEscPdurRejectSource) == 1) {
      GpuLog('W', "escape PRESENT_DURATION_QUERY refused: source %lu (0..%u), desired %lu, version %lu, device %p",
             (ULONG)Q->VidPnSourceId, RKG_DISP_SRC_COUNT - 1u, (ULONG)Q->DesiredPresentDuration, (ULONG)Q->Version,
             Req->Dev);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Disp == NULL) {
    if (InterlockedIncrement(&RkgEscPdurRejectNoDisp) == 1) {
      GpuLog('W', "escape PRESENT_DURATION_QUERY refused: no display context (Dev->Disp is NULL), source %lu desired %lu",
             (ULONG)Q->VidPnSourceId, (ULONG)Q->DesiredPresentDuration);
    }
    return STATUS_INVALID_DEVICE_STATE;
  }
  (VOID)RkgDispVrrQueryDuration(Disp, (uint32_t)Q->VidPnSourceId, (uint32_t)Q->DesiredPresentDuration, &Smaller, &Larger,
                                &Reason);
  Q->ClosestSmallerDuration = Smaller;
  Q->ClosestLargerDuration = Larger;
  Q->Reason = Reason;
  Nth = InterlockedIncrement(&RkgEscPdurCalls[Q->VidPnSourceId]);
  if (Nth <= RKG_ESC_PDUR_LOG_FIRST || ((Nth - RKG_ESC_PDUR_LOG_FIRST) % RKG_ESC_PDUR_LOG_EVERY) == 0) {
    GpuLog('I', "esc: present duration query source %lu desired %lu -> smaller %lu larger %lu (%s)",
           (ULONG)Q->VidPnSourceId, (ULONG)Q->DesiredPresentDuration, (ULONG)Smaller, (ULONG)Larger,
           RkgVrrCalcPdurReasonName(Reason));
  }
  return STATUS_SUCCESS;
}

// 渲染段分发。Args 指向偏移 32 的参数结构（就地读写），嵌套数据经 Req->U（ureq.h 助手）访问。
// pEscape 给 TILER_HEAP_CREATE/DESTROY 用——进程由 hDevice → RKG_DEVICE.hKmdProcess 定位。
// 同一定位链也用于 VM_GET_STATE（按 hDevice）与 GROUP_GET_STATE（按 hContext）。
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscRender (_Inout_ PRKG_REQ Req, _In_ const DXGKARG_ESCAPE *pEscape)
{
  PVOID    Args = (PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET;
  NTSTATUS St;

  switch (Req->EscapeCode) {
  case RKGPU_ESC_PANTHOR_DEV_QUERY: {
    // TIMESTAMP_INFO 读 GPU 时间戳寄存器，用户态驱动建设备时必查（四项任一失败即判适配器不可用）：归乙类。分发层到这里
    // 不持驱动锁、rundown 与自旋锁：先取活跃引用（GPU 在 F1 时唤醒并等返回 F0，再在 CtlLock 下复核硬件在），再进引擎
    // 入口，返回前放（panthor 的 panthor_query_timestamp_info 同样先唤醒）。pointer 为 0 只问尺寸、不读时间戳（panthor 的
    // panthor_ioctl_dev_query 同样先回尺寸），与其余三类一样只读缓存，不唤醒
    const struct rkgpu_panthor_dev_query *Q = (const struct rkgpu_panthor_dev_query *)Args;
    BOOLEAN Ts = (Q->type == RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO && Q->pointer != 0u) ? TRUE : FALSE;

    if (Ts) {
      St = RkgGpuRtpmHwEnter(Req->Dev, RKG_GPU_RTPM_B_ESC_TIMESTAMP, "escape DEV_QUERY TIMESTAMP_INFO");
      if (!NT_SUCCESS(St)) {
        RkgEscReqRefuse(Req, RKG_ESC_R_RTPM_WAKE, "DEV_QUERY TIMESTAMP_INFO: the GPU is powered off by the runtime power "
                        "and did not come back to F0 (status 0x%08x, HwState %s)", St, GpuStateName(Req->Dev->HwState));
        return St;
      }
    }
    St = RkgEscEngineEnter(Req, TRUE);
    if (NT_SUCCESS(St)) {
      St = RkgIo_PANTHOR_DEV_QUERY(Req, (struct rkgpu_panthor_dev_query *)Args);
      RkgEscEngineLeave(Req->Eng);
    }
    if (Ts) {
      RkgGpuRtpmHwLeave(Req->Dev, "escape DEV_QUERY TIMESTAMP_INFO");
    }
    return St;
  }
  case RKGPU_ESC_VM_GET_STATE: {
    // VM 由 hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS.Vm 定位（同 TILER_HEAP 块）。只读簿记、
    // 不访问引擎：不 EngineEnter（本函数只读 Vm 的簿记；VM 上没有可写的故障标记，状态恒为 USABLE）；
    // 进程定位与 TILER_HEAP 块同一不加引用口径。
    PRKG_PROCESS P = RkgProcessFromHandle(Req->Device->hKmdProcess);   // 不加引用：本进程持有 hDevice，DestroyProcess 抽不走
    RKG_VM      *Vm = (P != NULL) ? P->Vm : NULL;

    if (Vm == NULL) {
      RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "device %p hKmdProcess %p: %s", Req->Device, Req->Device->hKmdProcess,
                      (P == NULL) ? "no process object (destroyed or not a process of this adapter)" : "the process has no VM");
      return STATUS_INVALID_PARAMETER;                 // EINVAL
    }
    RkgVmGet(Vm);                                      // 调用期间持引用（与 heap 路径相同；RkgVmPut 是 PASSIVE）
    St = RkgVmEscGetState(Vm, (struct rkgpu_panthor_vm_get_state *)Args);
    RkgVmPut(Vm);
    return St;
  }
  case RKGPU_ESC_GROUP_GET_STATE: {
    // 组由 hContext 定位——DXGKARG_ESCAPE.hContext 是 "driver context handle"（d3dkmddi.h），
    // 即 CreateContext 返回给 dxgkrnl 的本驱动 RKG_CONTEXT*（render.h 的 RKG_CONTEXT：Magic/Device/Group），与 hDevice
    // 同一套语义（用户态填的运行时句柄由 dxgkrnl 换算；不填 → 驱动收到 NULL）。核 Magic 与
    // Device == 分发层认出的设备（Req->Device）。上下文持一个组引用（DestroyContext 放），调用期间组不会被拆——调用人持
    // hContext，与上面的 RkgProcessFromHandle 不加引用同口径；RkgGroupGet/Put 成对，再包一层（不另起锁）。
    PRKG_CONTEXT C = (PRKG_CONTEXT)pEscape->hContext;
    RKG_GROUP   *G;

    if (C == NULL || C->Magic != RKG_CONTEXT_MAGIC || C->Device != Req->Device) {
      // 没带 hContext / 伪造句柄 / 别的设备的上下文。魔数与设备只在句柄非空时读（与上面的判定同一次解引用）
      RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "hContext %p: %s (magic %08lx want %08x, device %p want %p)", C,
                      (C == NULL) ? "missing" : ((C->Magic != RKG_CONTEXT_MAGIC) ? "bad magic" : "another device"),
                      (C != NULL) ? C->Magic : 0ul, RKG_CONTEXT_MAGIC, (C != NULL) ? C->Device : NULL, Req->Device);
      return STATUS_INVALID_PARAMETER;
    }
    G = C->Group;
    if (G == NULL) {
      RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "context %p has no group (a system, null or video context)", C);
      return STATUS_INVALID_PARAMETER;                 // 系统上下文没有组（不占 CSG 槽、不建簿记）
    }
    RkgGroupGet(G);
    St = RkgGroupEscGetState(G, (struct rkgpu_panthor_group_get_state *)Args);
    RkgGroupPut(G);
    RkgGroupReleaseDrain(Req->Eng);                    // 放引用后排空释放链（Put 正常不归零——上下文还持一个）
    return St;
  }
  case RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE:
  case RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY: {
    // 进程由分发层认出的设备（Req->Device）→ RKG_DEVICE.hKmdProcess → RKG_PROCESS.Vm 定位。
    // 取不到进程或 VM → EINVAL。heap 池的内存（RkgKboCreate）走该 VM 所属进程的预留区；池的销毁归 VM 释放 /
    // 进程销毁（vm.c）。
    PRKG_PROCESS P;
    RKG_VM      *Vm;

    // 引擎须 READY（heap 池/chunk 是内核 BO，要访问引擎）；运行时电源 F0 -> F1 下电切换窗口内等 CtlLock 重试
    //（调用点 PASSIVE、未持 CtlLock，与本函数 DEV_QUERY 分支同款）
    St = RkgEscEngineEnter(Req, TRUE);
    if (!NT_SUCCESS(St)) {
      return St;
    }
    P = RkgProcessFromHandle(Req->Device->hKmdProcess);   // 不加引用：本进程持有 hDevice，DestroyProcess 抽不走
    Vm = (P != NULL) ? P->Vm : NULL;
    if (Vm == NULL) {
      RkgEscEngineLeave(Req->Eng);
      RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "device %p hKmdProcess %p: %s", Req->Device, Req->Device->hKmdProcess,
                      (P == NULL) ? "no process object (destroyed or not a process of this adapter)" : "the process has no VM");
      return STATUS_INVALID_PARAMETER;
    }
    RkgVmGet(Vm);                                      // 调用期间持引用（与 heap.c 里的调用相同；RkgVmPut 是 PASSIVE）
    if (Req->EscapeCode == RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE) {
      St = RkgHeapEscCreate(Vm, (struct rkgpu_panthor_tiler_heap_create *)Args);
    } else {
      St = RkgHeapEscDestroy(Vm, (struct rkgpu_panthor_tiler_heap_destroy *)Args);
    }
    RkgVmPut(Vm);
    RkgEscEngineLeave(Req->Eng);
    return St;
  }
  case RKGPU_ESC_VERSION:
    return RkgIo_VERSION(Req, (struct rkgpu_version *)Args);
  case RKGPU_ESC_PRESENT_BLT_REG:
    return RkgEscPresentBltReg(Req->Dev, Req->Device, pEscape, (RKG_PRESENT_BLT_REG *)Args);   // 呈现 BLT 模板登记
  case RKGPU_ESC_PRESENT_DURATION_QUERY:
    return RkgEscPresentDurationQuery(Req, (RKG_PRESENT_DURATION_QUERY *)Args);   // 呈现时长的两个最接近时长
  case RKGPU_ESC_DEVICE_INFO:
    return RkgIo_DEVICE_INFO(Req, (struct rkgpu_device_info *)Args);   // 引擎上下文由分发层判过
  case RKGPU_ESC_ENGINE_CTL:
    // 五个子操作的参数校验、引擎状态判定、超时钳位与出参回写都在 engine.c 的 RkgIo_ENGINE_CTL。这个码是 Level 2（允许
    // 等待），各子操作都要硬件：先取活跃引用（GPU 在 F1 时唤醒并等返回 F0），取不到按拒绝返回；分发层到这里不持驱动锁
    St = RkgGpuRtpmHwEnter(Req->Dev, RKG_GPU_RTPM_B_ENGINE_CTL, "engine_ctl");
    if (!NT_SUCCESS(St)) {
      RkgEscReqRefuse(Req, RKG_ESC_R_RTPM_WAKE, "the GPU is powered off by the runtime power and did not come back to F0 "
                      "(status 0x%08x, HwState %s)", St, GpuStateName(Req->Dev->HwState));
      return St;
    }
    St = RkgIo_ENGINE_CTL(Req, (struct rkgpu_engine_ctl *)Args);
    RkgGpuRtpmHwLeave(Req->Dev, "engine_ctl");
    return St;
  default:
    return STATUS_INVALID_DEVICE_REQUEST;            // 码表与 switch 同源，走不到
  }
}

// =====================================================================================================================
// 4e. 可缓存分配的按地址缓存维护（0xE12 BO_CPU_SYNC，共享头 rk3588gpu_uapi.h 的 7.2 节）
//     用户在映射边界请内核按地址做一次缓存维护：光圈段上按 RKG_ALLOC_PRIV_F_CPU_CACHED 建的分配报
//     DXGK_ALLOCATIONINFOFLAGS.Cached，Lock2 给的 CPU 映射是可缓存（WB）内存，这块内存与 GPU 不一致
//     （qai.c 报 CacheCoherentMemorySupported = 0）。WDK 只写缓存分配在非一致段上由 VidMm 在"适当的时候"清
//     处理器缓存，常驻的光圈段映射没有那个时机（开发板上视频解码首帧就读到旧内容），
//     所以由用户态在映射边界请内核做：入参是它自己映射里的一段用户态地址与长度，位置与 Linux 上 panthor 把
//     DRM_IOCTL_PANTHOR_BO_SYNC 交给内核同一处。
//     做法：先按 RkgEscBoSyncPlan 核入参并取整到页，再 MmProbeAndLockPages 按写访问锁住（调用者的地址可能无效或
//     已换出，用 try/except 兜住），最后对锁住的页经系统映射调一次 KeInvalidateRangeAllCaches——文档写明它在
//     返回前把每个处理器上这一段都清完并置无效，正好是两个方向都要的那一步（CPU 写的脏行写回内存、GPU 写的
//     内容从读侧缓存里失效）。按 VA 的维护不看内存类型，对同一物理位置的全部别名可见（Arm ARM D7.5.9.14、
//     D8.18.1），所以经哪一份映射做都一样。
//     PASSIVE（Escape 的入口），不进引擎、不碰 GPU 寄存器；来宾不发（码表不带 RKGPU_ESCF_GUEST：载荷是
//     调用者进程的用户态地址，只有宿主进程的地址能在本机内核里核对）。
// =====================================================================================================================

// 页锁定失败（调用者给的地址无效、越界或换不进来）的计数：同一个码只写第一行全原因，之后只计数
static volatile LONG RkgEscBoSyncLockFailures;

// 成功次数的序号：前 RKG_ESC_BOSYNC_LOG_FIRST 次 'I' 写全字段；之后每 RKG_ESC_BOSYNC_LOG_EVERY 次一条 'I'（其间仍 'D'，
// 计数不停，板上要能看趋势）。原来前 8 条之后全部 'D'，同步密集时看不到任何趋势。
#define RKG_ESC_BOSYNC_LOG_FIRST 8
#define RKG_ESC_BOSYNC_LOG_EVERY 1024
static volatile LONG RkgEscBoSyncOkSeq;

static PCSTR
RkgEscBoSyncReasonName (_In_ uint32_t Reason)
{
  switch (Reason) {
  case RKG_BO_SYNC_OK:        return "ok";
  case RKG_BO_SYNC_BAD_OP:    return "op is not 0 or 1";
  case RKG_BO_SYNC_BAD_BYTES: return "bytes is 0 or above the per-call limit";
  case RKG_BO_SYNC_BAD_RANGE: return "the range is not inside the caller's user address space";
  default:                    return "unknown";
  }
}

static NTSTATUS
RkgEscBoCpuSync (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  /* 第 1 段风格（INPLACE）：入参在信封之后的那 16 字节，分发层不另给 Req->In 副本 */
  const RKG_BO_CPU_SYNC *In = (const RKG_BO_CPU_SYNC *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RKG_BO_SYNC_PLAN       Plan;
  PMDL                   Mdl = NULL;
  PVOID                  Sys = NULL;
  NTSTATUS               St = STATUS_SUCCESS;
  uint32_t               Reason;
  LONG                   Nth;

  (VOID)Dev;
  *OutBytes = 0;
  Reason = RkgEscBoSyncPlan(In->Va, In->Bytes, In->Op, (uint64_t)MmUserProbeAddress, (uint32_t)RKG_PAGE_SIZE, &Plan);
  if (Reason != RKG_BO_SYNC_OK) {
    RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "bad input (reason %s): Va 0x%llx Bytes 0x%lx Op 0x%lx, user limit 0x%llx, "
                    "max bytes 0x%lx", RkgEscBoSyncReasonName(Reason), (unsigned long long)In->Va, (unsigned long)In->Bytes,
                    (unsigned long)In->Op, (unsigned long long)(uint64_t)MmUserProbeAddress,
                    (unsigned long)RKGPU_BO_CPU_SYNC_MAX_BYTES);
    return STATUS_INVALID_PARAMETER;
  }

  Mdl = IoAllocateMdl((PVOID)(ULONG_PTR)Plan.Start, Plan.Bytes, FALSE, FALSE, NULL);
  if (Mdl == NULL) {
    RkgEscReqRefuse(Req, RKG_ESC_R_BUSY, "IoAllocateMdl failed for %u page(s) at 0x%llx (op %u)",
                    (unsigned)Plan.Pages, (unsigned long long)Plan.Start, (unsigned)Plan.Op);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  /* 按写访问锁，不按读：Windows ARM64 的用户态不能执行 DC CIVAC，这条 Escape 是用户态唯一的按地址清缓存入口。按读
   * 锁时任何可读页都能清，包括各进程共享的映像页（DLL 的代码与只读数据），等于给开了本设备的进程一个跨进程的
   * Flush+Reload 原语。按写锁时只读页直接拒、写时复制页先复制成本进程的私有页再清，共享的物理页碰不到；PanVK 的
   * Lock2 映射恒为读写（D3DKMT_LOCK2.Flags 全 0），正常用法不受影响。锁完解锁时页会标脏，光圈段的后备页无所谓。 */
  __try {
    MmProbeAndLockPages(Mdl, UserMode, IoWriteAccess);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    St = GetExceptionCode();      // STATUS_ACCESS_VIOLATION 一类：地址无效、只读、不是本进程的映射或换不进来
  }
  if (!NT_SUCCESS(St)) {
    IoFreeMdl(Mdl);
    Nth = InterlockedIncrement(&RkgEscBoSyncLockFailures);
    if (Nth == 1) {
      (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER + RKG_ESC_R_BUSY, Req->EscapeCode, (HANDLE)Req->Device,
                         "MmProbeAndLockPages failed for %u page(s) at 0x%llx (op %u, status 0x%08x): the range is not "
                         "a usable mapping of this process; later failures are only counted (n=)",
                         (unsigned)Plan.Pages, (unsigned long long)Plan.Start, (unsigned)Plan.Op, St);
    }
    return St;
  }

  Sys = MmGetSystemAddressForMdlSafe(Mdl, NormalPagePriority | MdlMappingNoExecute);
  if (Sys == NULL) {
    MmUnlockPages(Mdl);
    IoFreeMdl(Mdl);
    RkgEscReqRefuse(Req, RKG_ESC_R_BUSY, "MmGetSystemAddressForMdlSafe failed for %u page(s) at 0x%llx (op %u)",
                    (unsigned)Plan.Pages, (unsigned long long)Plan.Start, (unsigned)Plan.Op);
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  /* 清 + 置无效：文档写明返回前每个处理器的这一段都已清完。两个操作码走同一处：clean 之后置无效多写的只是
   * 已经干净的行的失效，CPU 写的脏行在两个操作码下都已写回内存。 */
  KeInvalidateRangeAllCaches(Sys, Plan.Bytes);

  Nth = InterlockedIncrement(&RkgEscBoSyncOkSeq);
  GpuLog((Nth <= RKG_ESC_BOSYNC_LOG_FIRST || (Nth % RKG_ESC_BOSYNC_LOG_EVERY) == 0) ? 'I' : 'D',
          "escape 0xE12 bo_cpu_sync #%ld: va 0x%llx bytes 0x%lx op %u -> %u page(s) cleaned and invalidated",
          (long)Nth, (unsigned long long)Plan.Start, (unsigned long)Plan.Bytes, (unsigned)Plan.Op, (unsigned)Plan.Pages);

  MmUnlockPages(Mdl);
  IoFreeMdl(Mdl);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5. 诊断计数快照 + 本次 Escape 的执行上下文
// =====================================================================================================================

// 计数快照的 paging 块取自 RKG_DIAG——PgOp[] → op[]，
// Pg[RKG_PGC_*] → 同名 14 个标量（对应表在 wddmif.h）；reserved[2] 恒 0。布局不变（新增的分页计数
// 不进 0xE01，只进日志）。快照语义（逐项读、无锁）。
static VOID
RkgEscFillPaging (_In_ const RKG_DIAG *D, _Out_ rkgpu_diag_paging *P)
{
  ULONG i;

  RtlZeroMemory(P, sizeof(*P));
  for (i = 0; i < RKGPU_DIAG_PAGING_OPS; i++) {
    P->op[i] = (uint32_t)D->PgOp[i];
  }
  P->immediate = (uint32_t)D->Pg[RKG_PGC_IMMEDIATE];
  P->records = (uint32_t)D->Pg[RKG_PGC_RECORDS];
  P->executed = (uint32_t)D->Pg[RKG_PGC_EXECUTED];
  P->insufficient = (uint32_t)D->Pg[RKG_PGC_INSUFFICIENT];
  P->pte_written = (uint32_t)D->Pg[RKG_PGC_PTE_WRITTEN];
  P->bad = (uint32_t)D->Pg[RKG_PGC_BAD];
  P->reserved_hits = (uint32_t)D->Pg[RKG_PGC_RESERVED_HITS];
  P->evict_notify = (uint32_t)D->Pg[RKG_PGC_EVICT_NOTIFY];
  P->process_created = (uint32_t)D->Pg[RKG_PGC_PROCESS_CREATED];
  P->process_destroyed = (uint32_t)D->Pg[RKG_PGC_PROCESS_DESTROYED];
  P->resv_ok = (uint32_t)D->Pg[RKG_PGC_RESV_OK];
  P->resv_fail = (uint32_t)D->Pg[RKG_PGC_RESV_FAIL];
  P->set_root = (uint32_t)D->Pg[RKG_PGC_SET_ROOT];
  P->dc_clean = (uint32_t)D->Pg[RKG_PGC_DC_CLEAN];
}

// RKG_PGC_RESV_REWRITE..RKG_PGC_KOBJ_FAIL 进 0xE01 的 paging_ext（共享头 rk3588gpu_wddm.h，逐项同名），
// resv_relink_l2 用 paging_ext 原有的 reserved[0]（偏移/大小不变）；reserved[2] 恒 0。
// RKG_PGC_* 以后再追加时这里的 C_ASSERT 会拦下，提醒同步共享头（先用 reserved，用完再升 ABI）。快照语义。
C_ASSERT(RKG_PGC_COUNT - RKG_PGC_E01_COUNT == 18);
C_ASSERT(RKG_PGC_KOBJ_FAIL == RKG_PGC_COUNT - 2);    // 尾部追加 RKG_PGC_RESV_RELINK_L2（paging_ext.resv_relink_l2）
static VOID
RkgEscFillPagingExt (_In_ const RKG_DIAG *D, _Out_ rkgpu_diag_paging_ext *E)
{
  RtlZeroMemory(E, sizeof(*E));
  E->resv_rewrite = (uint32_t)D->Pg[RKG_PGC_RESV_REWRITE];
  E->resv_unlink = (uint32_t)D->Pg[RKG_PGC_RESV_UNLINK];
  E->resv_leaf_write = (uint32_t)D->Pg[RKG_PGC_RESV_LEAF_WRITE];
  E->leaf_alloc = (uint32_t)D->Pg[RKG_PGC_LEAF_ALLOC];
  E->leaf_free = (uint32_t)D->Pg[RKG_PGC_LEAF_FREE];
  E->leaf_fail = (uint32_t)D->Pg[RKG_PGC_LEAF_FAIL];
  E->excl_mismatch = (uint32_t)D->Pg[RKG_PGC_EXCL_MISMATCH];
  E->halloc_ours = (uint32_t)D->Pg[RKG_PGC_HALLOC_OURS];
  E->halloc_foreign = (uint32_t)D->Pg[RKG_PGC_HALLOC_FOREIGN];
  E->halloc_null = (uint32_t)D->Pg[RKG_PGC_HALLOC_NULL];
  E->as_flush = (uint32_t)D->Pg[RKG_PGC_AS_FLUSH];
  E->as_flush_fail = (uint32_t)D->Pg[RKG_PGC_AS_FLUSH_FAIL];
  E->root_as_update = (uint32_t)D->Pg[RKG_PGC_ROOT_AS_UPDATE];
  E->proc_gone = (uint32_t)D->Pg[RKG_PGC_PROC_GONE];
  E->kobj_map = (uint32_t)D->Pg[RKG_PGC_KOBJ_MAP];
  E->kobj_unmap = (uint32_t)D->Pg[RKG_PGC_KOBJ_UNMAP];
  E->kobj_fail = (uint32_t)D->Pg[RKG_PGC_KOBJ_FAIL];
  E->resv_relink_l2 = (uint32_t)D->Pg[RKG_PGC_RESV_RELINK_L2];   // ABI 4
}

// RKG_DIAG.Alloc* + NullSubmits → 计数快照的 alloc 块（键名同 ddi.c RkgDiagLogCounters 的 'alloc counts' 行）。
static VOID
RkgEscFillAlloc (_In_ const RKG_DIAG *D, _Out_ rkgpu_diag_alloc *A)
{
  RtlZeroMemory(A, sizeof(*A));
  A->created = (uint32_t)D->AllocCreated;
  A->destroyed = (uint32_t)D->AllocDestroyed;
  A->freed = (uint32_t)D->AllocFreed;
  A->opened = (uint32_t)D->AllocOpened;
  A->closed = (uint32_t)D->AllocClosed;
  A->rejected = (uint32_t)D->AllocRejected;
  A->bad_handle = (uint32_t)D->AllocBadHandle;
  A->resident_on = (uint32_t)D->AllocResidentOn;
  A->resident_off = (uint32_t)D->AllocResidentOff;
  A->residency_foreign = (uint32_t)D->AllocResidencyForeign;
  A->null_submits = (uint32_t)D->NullSubmits;
}

// RKG_DIAG（RkgDiagSnapshot）逐项拷进 rkgpu_diag_counters；分页块经 RkgEscFillPaging 也来自 RKG_DIAG；
// 尾部 esc_* = 本次调用形态，process_alloc 取自 hKmdProcessHandle 指向的调用进程。
// 逐项拷而不是整块 memcpy：RKG_DIAG 尾部追加字段因此不影响本结构（共享头布局已定）。
// 出参长度只按调用方版本（共享头 rk3588gpu_wddm.h）——ABI 4 清零后返回 1048 字节旧版面，当前版（5）才填 process_alloc。
static NTSTATUS
RkgEscDiagCounters (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _In_ BOOLEAN IsAdmin,
                    _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_diag_counters *C;
  const RKG_DIAG      *D;
  rkgpu_esc_hdr       *H;
  ULONG                OutSize;
  ULONG                Size = 0;
  ULONG                i;

  *OutBytes = 0;
  H = (rkgpu_esc_hdr *)Req->Buffer;
  OutSize = RkgpuEscDiagCountersOutSize(H->abi);
  if (Req->Size - RKGPU_ESC_ARGS_OFFSET < OutSize) {
    return STATUS_BUFFER_TOO_SMALL;                  // 码表层已核对，防御
  }
  C = (rkgpu_diag_counters *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  D = (const RKG_DIAG *)RkgDiagSnapshot(Dev, &Size);
  if (D == NULL || Size < sizeof(RKG_DIAG)) {
    return STATUS_INTERNAL_ERROR;
  }
  RtlZeroMemory(C, OutSize);
  C->magic = RKGPU_DIAG_MAGIC;
  C->abi = H->abi;
  C->size = OutSize;
  C->qai_slots = RKGPU_DIAG_QAI_SLOTS;
  C->ddi_slots = RKGPU_DIAG_DDI_SLOTS;
  C->ddi_count = RKG_DDI_COUNT;
  C->irq_lines = RKGPU_DIAG_IRQ_LINES;
  for (i = 0; i < RKGPU_DIAG_QAI_SLOTS; i++) {
    C->qai[i] = (uint32_t)D->Qai[i];
  }
  for (i = 0; i < RKGPU_DIAG_DDI_SLOTS; i++) {
    C->ddi[i] = (uint32_t)D->Ddi[i];
  }
  for (i = 0; i < RKGPU_DIAG_IRQ_LINES; i++) {
    C->isr_claimed[i] = (uint32_t)D->IsrClaimed[i];
    C->isr_not_ours[i] = (uint32_t)D->IsrNotOurs[i];
    C->isr_while_off[i] = (uint32_t)D->IsrWhileOff[i];
  }
  C->dpc = (uint32_t)D->Dpc;
  C->notify_interrupt = (uint32_t)D->NotifyInterrupt;
  for (i = 0; i < 3; i++) {
    C->escape_by_seg[i] = (uint32_t)D->EscapeBySeg[i];
  }
  C->unknown_qai_total = (uint32_t)D->UnknownQaiTotal;
  C->unknown_qai_slots = RKGPU_DIAG_UNKNOWN_QAI;
  for (i = 0; i < RKGPU_DIAG_UNKNOWN_QAI; i++) {
    C->unknown_qai[i].type = (uint32_t)D->UnknownQai[i].Type;
    C->unknown_qai[i].count = (uint32_t)D->UnknownQai[i].Count;
  }
  RkgEscFillPaging(D, &C->paging);                   // 数据源 = RKG_DIAG
  RkgEscFillPagingExt(D, &C->paging_ext);            // ABI 3：新增的分页计数
  RkgEscFillAlloc(D, &C->alloc);                     // ABI 3：分配对象与空包计数
  // reserved[] 保持 RtlZeroMemory 的 0：显示侧的诊断（多平面计数、Gamma）在 0xE03 的追加块里
  // escctx：Escape 的进程/线程上下文与 IRQL——核对 Escape 是否在调用者进程上下文的实测数据
  C->esc_process_id = (uint64_t)(ULONG_PTR)PsGetCurrentProcessId();
  C->esc_thread_id = (uint64_t)(ULONG_PTR)PsGetCurrentThreadId();
  C->esc_irql = (uint32_t)KeGetCurrentIrql();
  C->esc_flags = (pEscape->Flags.HardwareAccess ? RKGPU_ESCCTX_F_HW_ACCESS : 0) |
                 (pEscape->hDevice != NULL ? RKGPU_ESCCTX_F_HDEVICE : 0) |
                 (pEscape->hContext != NULL ? RKGPU_ESCCTX_F_HCONTEXT : 0) |
                 (pEscape->hKmdProcessHandle != NULL ? RKGPU_ESCCTX_F_HKMDPROCESS : 0) |
                 (IsAdmin ? RKGPU_ESCCTX_F_ADMIN : 0);
  if (OutSize == sizeof(*C)) {
    PRKG_PROCESS P = RkgProcessFromHandle(pEscape->hKmdProcessHandle);

    if (P != NULL) {
      C->process_alloc.created = (uint32_t)P->AllocCreated;
      C->process_alloc.destroyed = (uint32_t)P->AllocDestroyed;
      C->process_alloc.opened = (uint32_t)P->AllocOpened;
      C->process_alloc.closed = (uint32_t)P->AllocClosed;
    }
  }
  *OutBytes = OutSize;
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5b. 页表遍历（PT_WALK）：走一个 GPU VA 的进程页表（共享头 rk3588gpu_wddm.h）
//     进程事实（根表 PA、预留区、KMD 叶表 PA、地址空间绑定状态）来自 RkgProcessQueryPt（render.h 的声明，只读快照）；
//     VidMm 的各级表只有物理地址，按 PA 用 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL) 逐级读 8 字节。只读、不改任何表。
// =====================================================================================================================

#define RKG_ESC_VA_LIMIT   (1ull << 48)                // 4 级 × 9 位 × 4 KiB = 48 位 VA

// [Pa, Pa+Bytes) 是否整段落在 Windows 管的物理内存里（MmGetPhysicalMemoryRanges 的表，以全 0 项结尾）。
// 不在 → 不读：PTE 地址单位判错时表描述符里的 PA 是错的，可能落在 MMIO 或固件保留区（读安全区会外部中止）——这恰是走表
// 要查的情形，所以每一级先核对再读【推断：UEFI 保留区不进 Windows 物理内存表】。PASSIVE。
static BOOLEAN
RkgEscPaIsRam (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _In_ ULONG Bytes)
{
  for (; Ram->BaseAddress.QuadPart != 0 || Ram->NumberOfBytes.QuadPart != 0; Ram++) {
    ULONG64 Base = (ULONG64)Ram->BaseAddress.QuadPart;
    ULONG64 Len = (ULONG64)Ram->NumberOfBytes.QuadPart;

    if (Pa >= Base && Pa - Base < Len && Bytes <= Len - (Pa - Base)) {
      return TRUE;
    }
  }
  return FALSE;
}

// 按物理地址读一个 8 字节描述符（8 对齐、< 2^40、在物理内存表里才读）。PASSIVE（MmCopyMemory ≤ APC）。
static NTSTATUS
RkgEscReadPhys64 (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _Out_ ULONG64 *Val)
{
  MM_COPY_ADDRESS Src;
  SIZE_T          Got = 0;
  NTSTATUS        St;

  *Val = 0;
  if ((Pa & 7u) != 0 || Pa >= MCUPT_OA_LIMIT || !RkgEscPaIsRam(Ram, Pa, sizeof(*Val))) {
    return STATUS_INVALID_ADDRESS;
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  St = MmCopyMemory(Val, Src, sizeof(*Val), MM_COPY_MEMORY_PHYSICAL, &Got);
  if (NT_SUCCESS(St) && Got != sizeof(*Val)) {
    St = STATUS_PARTIAL_COPY;
  }
  return St;
}

// 只读走表的内部入口（声明与 RKG_GPU_WALK 在 video.h）：从 RootPa 起逐级读 Va 的描述符；表描述符（低 2 位 = 3）继续往下，
//   无效或块描述符停，第 4 级（叶）有效时置 MAPPED 并给出物理地址。0xE02 与视频页错误的读回诊断共用这一段。Ram 为 NULL
//   时自己取物理内存表并释放。只读、不改任何表。PASSIVE（MmGetPhysicalMemoryRanges 与 MmCopyMemory 的要求）。
_IRQL_requires_(PASSIVE_LEVEL)
VOID
RkgEscWalkGpuVa (_In_opt_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 RootPa, _In_ ULONG64 Va, _Out_ RKG_GPU_WALK *W)
{
  PPHYSICAL_MEMORY_RANGE Own = NULL;
  ULONG64                Pa;
  ULONG64                Desc;
  ULONG                  Lvl;

  RtlZeroMemory(W, sizeof(*W));
  if (Ram == NULL) {
    Own = MmGetPhysicalMemoryRanges();
    if (Own == NULL) {
      W->Flags |= RKG_GPU_WALK_READ_FAIL;
      return;
    }
    Ram = Own;
  }
  Pa = RootPa & MCUPT_PA_MASK;
  for (Lvl = 0; Lvl < RKG_GPU_WALK_LEVELS; Lvl++) {
    ULONG Idx = (ULONG)((Va >> (39u - 9u * Lvl)) & 0x1FFu);   // LPAE 级 Lvl（0 = 根 = WDDM Level 3）的下标

    W->TablePa[Lvl] = Pa;
    if (!NT_SUCCESS(RkgEscReadPhys64(Ram, Pa + (ULONG64)Idx * 8u, &Desc))) {
      W->Flags |= RKG_GPU_WALK_READ_FAIL;
      break;
    }
    W->Desc[Lvl] = Desc;
    W->Levels = Lvl + 1;
    if ((Desc & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      break;                                         // 无效项或块描述符（GPUMMUCAPS 不报大页）：停
    }
    if (Lvl == RKG_GPU_WALK_LEVELS - 1) {
      W->Flags |= RKG_GPU_WALK_MAPPED;               // 叶表里的页描述符
      W->OutPa = (Desc & MCUPT_PA_MASK) | (Va & 0xFFFull);
      break;
    }
    Pa = Desc & MCUPT_PA_MASK;                       // 下一级表（本驱动写的表描述符 = MCUPT_DESC_TABLE | 字节地址）
  }
  if (Own != NULL) {
    ExFreePool(Own);
  }
}

// 页表遍历入口。hDevice 已由分发层按管理级核过（Req->Device 在 DevList 里且 elevated）。
// 走"创建该 hDevice 的进程"（RKG_DEVICE.hKmdProcess）的页表：根表 PA 起逐级读描述符；表描述符（低 2 位 = 3）继续往下，
// 无效/块描述符停；第 4 级（叶）有效 → out_pa。va 在预留区时，对照 Level 1（desc[2]）指向的表是否 = 本进程该段 KMD 叶表
// （改写生效 → F_KMD_LEAF）。va 在预留区时另返回 KMD 叶表里该页描述符的快照 kmd_leaf_pte（直接读自己的叶表）。
// 根表 PA 两个来源都没有（RootPa = 0）→ 只回进程事实、levels = 0。出参写在偏移 32（覆盖入参，入参先拷走）。
// 只用已有字段、保留字段与新标志位，出参 144 字节不变：
//   RKG_PT_QUERY.AsId（−1 = 不占）→ as_id（−1 → RKGPU_PT_WALK_AS_NONE）+ F_AS_BOUND；AsActiveCnt → as_active_cnt（原 reserved）；
//   RKG_PTQ_F_ROOT_OBSERVED（RootPa 是根级 UPDATE 的观察值，没有 SetRootPageTable 时作为最后的取值）→ F_ROOT_OBSERVED。
//   AS 两项在组绑地址空间之前恒为 NONE / 0。
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscPtWalk (_In_ const DXGKARG_ESCAPE *pEscape, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_pt_walk_in       In;
  rkgpu_pt_walk_out     *Out;
  RKG_PT_QUERY           Q;
  PRKG_DEVICE            D = Req->Device;
  RKG_GPU_WALK           W;
  ULONG                  Lvl;
  NTSTATUS               St;

  *OutBytes = 0;
  In = *(const rkgpu_pt_walk_in *)Req->In;           // 分发层拷好的入参副本；出参容量已由分发层按码表核对
  if (In.flags != 0 || In.reserved != 0 || In.va >= RKG_ESC_VA_LIMIT) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, Req->EscapeCode, pEscape->hDevice, "flags 0x%x reserved 0x%x (both must be 0), va "
                       "%016llx (limit %016llx)", In.flags, In.reserved, In.va, RKG_ESC_VA_LIMIT);
    return STATUS_INVALID_PARAMETER;                 // EINVAL
  }
  St = RkgProcessQueryPt(D->hKmdProcess, In.va, &Q);
  if (!NT_SUCCESS(St)) {
    GpuLog('D', "escape pt_walk: device %p kmd process %p: query failed 0x%08x", D, D->hKmdProcess, St);
    return St;
  }

  Out = (rkgpu_pt_walk_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RtlZeroMemory(Out, sizeof(*Out));
  Out->va = In.va;
  Out->root_pa = Q.RootPa;
  Out->root_entries = Q.RootNumEntries;
  Out->resv_start = Q.ResvStart;
  Out->resv_size = Q.ResvSize;
  Out->as_id = (Q.AsId >= 0) ? (uint32_t)Q.AsId : RKGPU_PT_WALK_AS_NONE;   // AsId −1 = 不占
  Out->as_active_cnt = (uint32_t)Q.AsActiveCnt;                              // 原 reserved 字段
  Out->flags = (Q.RootPa != 0 ? RKGPU_PT_WALK_F_ROOT : 0) | ((Q.Flags & RKG_PTQ_F_IN_RESV) ? RKGPU_PT_WALK_F_IN_RESV : 0) |
               ((Q.Flags & RKG_PTQ_F_LINKED) ? RKGPU_PT_WALK_F_LINKED : 0) |
               ((Q.AsId >= 0) ? RKGPU_PT_WALK_F_AS_BOUND : 0) |
               ((Q.RootPa != 0 && (Q.Flags & RKG_PTQ_F_ROOT_OBSERVED)) ? RKGPU_PT_WALK_F_ROOT_OBSERVED : 0);
  Out->kmd_leaf_pa = (Q.Flags & RKG_PTQ_F_IN_RESV) ? Q.LeafPa : 0;
  Out->kmd_leaf_pte = (Q.Flags & RKG_PTQ_F_IN_RESV) ? Q.LeafPte : 0;   // KMD 叶表快照（根表未知也有值）
  Out->linked_mask = Q.LinkedMask;

  C_ASSERT(RKG_GPU_WALK_LEVELS == RKGPU_PT_WALK_LEVELS);
  if (Q.RootPa != 0) {
    RkgEscWalkGpuVa(NULL, Q.RootPa, In.va, &W);
    for (Lvl = 0; Lvl < RKGPU_PT_WALK_LEVELS; Lvl++) {
      Out->table_pa[Lvl] = W.TablePa[Lvl];
      Out->desc[Lvl] = W.Desc[Lvl];
    }
    Out->levels = W.Levels;
    Out->out_pa = W.OutPa;
    Out->flags |= ((W.Flags & RKG_GPU_WALK_READ_FAIL) ? RKGPU_PT_WALK_F_READ_FAIL : 0) |
                  ((W.Flags & RKG_GPU_WALK_MAPPED) ? RKGPU_PT_WALK_F_MAPPED : 0);
    // Level 1（LPAE 第 3 步，desc[2]）的项指向本进程该段 KMD 叶表 → 改写生效
    if ((Q.Flags & RKG_PTQ_F_IN_RESV) && Out->levels >= 3 && (Out->desc[2] & MCUPT_DESC_TYPE_MASK) == MCUPT_DESC_TABLE &&
        (Out->desc[2] & MCUPT_PA_MASK) == (Q.LeafPa & MCUPT_PA_MASK)) {
      Out->flags |= RKGPU_PT_WALK_F_KMD_LEAF;
    }
    // Level 2（LPAE 第 2 步，desc[1]）的项指向本进程自管的 KMD level-1 表 → 预留区经它链接
    // （VidMm 释放自己的 level-1 表后 relink 的产物；KmdL1Pa 从 RKG_PROCESS 直读——RKG_PT_QUERY 是定稿结构，本单只在
    // RKG_PROCESS 加字段）。RkgProcessFromHandle 无引用，与上面 RkgProcessQueryPt 同一假设：Escape 持 hDevice 期间进程不拆
    if ((Q.Flags & RKG_PTQ_F_IN_RESV) && Out->levels >= 2 && (Out->desc[1] & MCUPT_DESC_TYPE_MASK) == MCUPT_DESC_TABLE) {
      PRKG_PROCESS P = RkgProcessFromHandle(D->hKmdProcess);

      if (P != NULL && P->KmdL1Pa != 0 && (Out->desc[1] & MCUPT_PA_MASK) == (P->KmdL1Pa & MCUPT_PA_MASK)) {
        Out->flags |= RKGPU_PT_WALK_F_KMD_L1;
      }
    }
  }
  GpuLog('D', "escape pt_walk: device %p va %llx root %llx%s levels %u flags %x%s desc %llx %llx %llx %llx kmd leaf %llx pte %llx "
         "linked %x as %ld (active %u)", D, In.va, Q.RootPa, (Q.Flags & RKG_PTQ_F_ROOT_OBSERVED) ? " (observed)" : "",
         Out->levels, Out->flags, (Out->flags & RKGPU_PT_WALK_F_KMD_L1) ? " [kmd-l1]" : "", Out->desc[0], Out->desc[1],
         Out->desc[2], Out->desc[3], Out->kmd_leaf_pa, Out->kmd_leaf_pte,
         Out->linked_mask, Q.AsId, Q.AsActiveCnt);
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5c. 显示状态查询（DISP_STATE）：第 2 段与测试分配的状态（共享头 rk3588gpu_wddm.h）
//     公开级、只读：码表属性 0，入参 0 字节、出参 sizeof(rkgpu_disp_state)。显示侧字段（口掩码、连接、VidPn、中断）
//     全部填写，没有值的字段一律写 0。PASSIVE。
//     连接掩码与序号由 RkgDispHpdQueryConn 给出：每次查询读一次端口 0 的 HPD 与 HpdForceMask，所以
//     这个码要读硬件（只读 SYS_GRF 一个寄存器，判据同下面的 RkgEscDispHwReadable）。
//     出参按调用方分两级（RkgEscDispState 开头判一次）：管理员得到全部字段与追加块；其余调用方得到固定头，其中
//     两个扫描地址写 0，不写追加块，也就不读 VOP2 寄存器。
// =====================================================================================================================

// ---- 0xE03 出参末尾的追加块 -------------------------------------------------------------------------------------------
// 每块一个填充函数：Disp 为空（两个显示开关都为 0）时整块清 0，只写 Size、Version（另有说明的除外）。PASSIVE。
// 结构都在 dispout.h 末尾，不进共享头；字段表见 docs/kmd/diagnostics/diag-escapes/reference.md 的 0xE03 一节。
// Regs 是本次查询能不能读 VOP2 寄存器（RkgEscDispRegsReadable，整次查询只判一次）：为 FALSE 时各块不读寄存器，
// 寄存器来的字段留 0。
typedef VOID RKG_ESC_DISP_FILL(_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block);

// 0xE03、0xE04 能不能读显示寄存器的唯一判据分两层。适配器一层（RkgEscDispHwReadable）：适配器在 D0，且这次 Escape
// 没有带 Flags.NoAdapterSynchronization；0xE03 读 SYS_GRF 的 HPD 只看这一层。VOP2 一层（RkgEscDispRegsReadable）再要求
// 有显示上下文、VOP2 窗口已映射（0xE04 另有 GRF、PHY、CRU，同用这一层）。VOP2 在适配器 D3 时可能已断电或断时钟，读它
// 的结果没有定义；GRF 在 D3 时能不能读同样没有出处，按同一条处理。
// Dev->PowerState 不加锁读，前提是 Escape 不与 DxgkDdiSetPowerState 并发：SetPowerState 在第三级同步下调用，执行期间
// 驱动里只有调用它的这一个线程（例外只有 DxgkDdiQueryAdapterInfo）[参考: ext-src/windows-driver-docs/
// windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-15、32、40]，于是 Escape 看到的
// PowerState 只能是 SetPowerState 开始之前或返回之后的值：D3 一路在返回前写 D3，D0 一路在 GPU 与显示恢复之后才写 D0。
// 这一前提对带 NoAdapterSynchronization 的 Escape 没有出处：文档只写它用来不把设备从 D3 唤醒 [参考: ext-src/
// windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:72]，没写它与 SetPowerState 是否
// 互斥 [SDK: shared/d3dukmdt.h]；本驱动的用户态程序都不置这一位。所以带这一位时按不能读处理（Level 2 码在分发层
// 直接拒绝）。dxgkrnl 10.0.26100.9444 的 DxgkEscape：驱动私有 Escape 不带 HardwareAccess 时取 COREADAPTERACCESS 的共享
// 访问；带 NoAdapterSynchronization（且适配器报的 DDI 版本不低于 WDDM 2.0）时跳过它，只取 DXGADAPTERSTOPRESETLOCKSHARED，再核适配器
// 状态。停止复位锁与 SetPowerState 的关系没有核到，互斥仍未查清。电源循环测试（0x813）只给 GPU 断电，不改
// PowerState，也不访问显示。
static BOOLEAN
RkgEscDispHwReadable (_In_ PGPU_DEVICE Dev, _In_ const RKG_REQ *Req)
{
  return (Dev->PowerState == PowerDeviceD0 && !Req->EscFlags.NoAdapterSynchronization) ? TRUE : FALSE;
}

static BOOLEAN
RkgEscDispRegsReadable (_In_ PGPU_DEVICE Dev, _In_ const RKG_REQ *Req, _In_opt_ PRKG_DISP Disp)
{
  return (Disp != NULL && Disp->Vop2 != NULL && RkgEscDispHwReadable(Dev, Req)) ? TRUE : FALSE;
}

static volatile LONG RkgEscDispNoSyncSkipped;   // 0xE03 因带 NoAdapterSynchronization 而不读寄存器的次数（第一次写一行）
static volatile LONG RkgEscDispReducedSeen;     // 0xE03 给了放得下追加块的缓冲、却因调用方不是管理员而只回固定头的次数（第一次写一行）

static VOID
RkgEscDispFillMpo (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  UNREFERENCED_PARAMETER(Dev);
  RkgDispMpoStateFill(Disp, Regs, (RKG_DISP_MPO_STATE *)Block);
}

static VOID
RkgEscDispFillDesk (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);                      // 只搬记录，不读寄存器
  RkgDispDeskStateFill(Disp, (RKG_DISP_DESK_STATE *)Block);
}

static VOID
RkgEscDispFillMpoDdi (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);                      // 只搬计数，不读寄存器
  RkgDispMpoDdiStateFill(Disp, (RKG_DISP_MPO_DDI_STATE *)Block);
}

// 每口的线路编码、位深、色彩空间与内容类型。没有显示上下文时色彩空间写"未定"、内容类型写"没有请求"。
static VOID
RkgEscDispFillWire (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  PRKG_DISP_WIRE_STATE W = (PRKG_DISP_WIRE_STATE)Block;
  ULONG                i;

  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);                      // 只搬记录，不读寄存器
  RtlZeroMemory(W, sizeof(*W));
  W->Size = sizeof(*W);
  W->Version = RKG_DISP_WIRE_STATE_VERSION;
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    W->Port[i].ColorSpace = RKG_DISP_WIRE_CS_NOT_SET;
    W->Port[i].ContentType = RKG_DISP_CONTENT_NONE;
  }
  if (Disp == NULL) {
    return;
  }
  W->SetTimings = RkgDispVidpnSetTimings(Disp);
  W->FirstPortModeset = Disp->FirstPortModeset;
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    W->Port[i].Valid = Disp->Wire.Port[i].Valid;
    W->Port[i].Encoding = Disp->Wire.Port[i].Encoding;
    W->Port[i].Bits = Disp->Wire.Port[i].Bits;
    // SetTimings = 0 或这条路径没被收下时，目标记录里的 0 与 G22_P709 同值，所以写"未定"。
    if (W->SetTimings != 0u && Disp->Tgt[i].SetTimingValid != 0u) {
      W->Port[i].ColorSpace = Disp->Tgt[i].SetTimingColorSpace;
    }
    if (Disp->Tgt[i].ContentValid != 0u) {
      W->Port[i].ContentType = Disp->Tgt[i].ContentType;
    }
    W->Port[i].ContentItc = Disp->Wire.Port[i].ContentItc;
    W->Port[i].ContentCn = Disp->Wire.Port[i].ContentCn;
  }
}

// Present 计数：ddi.c 在 Disp 非空时累加，这里原子读
static VOID
RkgEscDispFillPresent (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  RKG_DISP_PRESENT_STATE *P = (RKG_DISP_PRESENT_STATE *)Block;
  ULONG                   i;

  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);                      // 只搬计数，不读寄存器
  RtlZeroMemory(P, sizeof(*P));
  P->Size = sizeof(*P);
  P->Version = RKG_DISP_PRESENT_STATE_VERSION;
  if (Disp == NULL) {
    return;
  }
  P->Calls = (ULONG64)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PresentCalls, 0, 0);
  P->Reject = (ULONG64)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PresentReject, 0, 0);
  for (i = 0; i < RKG_DISP_PRESENT_KINDS; i++) {
    P->Kinds[i] = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PresentKinds[i], 0, 0);
  }
}

// 两版多平面翻页 DDI 的计数。第 3 版的 Reject 就是源 1 每帧翻页被拒的次数；gpudiag disp 打这一组。
static VOID
RkgEscDispFillMpoCount (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  RKG_DISP_MPO_COUNT_STATE *M = (RKG_DISP_MPO_COUNT_STATE *)Block;

  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);                      // 只搬计数，不读寄存器
  RtlZeroMemory(M, sizeof(*M));
  M->Size = sizeof(*M);
  M->Version = RKG_DISP_MPO_COUNT_STATE_VERSION;
  if (Disp == NULL) {
    return;
  }
  M->V1Count = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->MpoCount, 0, 0);
  M->V1Off = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->MpoOff, 0, 0);
  M->V1Reject = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->MpoReject, 0, 0);
  M->V3Count = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Mpo3Count, 0, 0);
  M->V3Off = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Mpo3Off, 0, 0);
  M->V3Reject = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Mpo3Reject, 0, 0);
}

// 驱动加载以来 Gamma 块因不能读 VOP2 而没读寄存器的次数（第一次写一行 W，之后只计数，计数报在块里）
static volatile LONG RkgEscGammaRegsSkipped;

// Gamma 查找表：每口的结果码、是否装表、装表次数取装表层的记录；LUT_PORT_SEL 与每口 DSP_CTRL 的两位现场读 VOP2。
// 只在 Regs 为 TRUE（RkgEscDispRegsReadable）时读，否则 RegsValid 为 0、寄存器字段留 0，并写原因；同一次查询的
// 多平面叠加块也按这个 Regs 决定读不读寄存器，RegsValid 因此同样说明那一块的寄存器字段读没读。装表状态不加锁：
// 写侧持 Disp->Lock，这里是一份非原子快照，两次装表之间可能读到混合值，只用于诊断。
static VOID
RkgEscDispFillGamma (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  RKG_DISP_GAMMA_DIAG *G = (RKG_DISP_GAMMA_DIAG *)Block;
  ULONG                 Port;

  RtlZeroMemory(G, sizeof(*G));
  G->Size = sizeof(*G);
  G->Version = RKG_DISP_GAMMA_DIAG_VERSION;
  if (Disp == NULL) {
    return;
  }
  G->Valid = 1u;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    G->Port[Port].Last = Disp->GammaPortLast[Port];
    G->Port[Port].On = Disp->GammaPortOn[Port] ? 1u : 0u;
    G->Port[Port].Count = Disp->GammaPortCount[Port];
  }
  if (!Regs) {
    LONG Nth = InterlockedIncrement(&RkgEscGammaRegsSkipped);

    if (Nth == 1) {
      GpuLog('W', "escape 0xE03: gamma block: VOP2 registers not read (adapter power D%d, VOP2 window %s); "
             "LUT_PORT_SEL and DSP_CTRL are reported as not read, later queries only count",
             (int)Dev->PowerState - 1, (Disp->Vop2 != NULL) ? "mapped" : "not mapped");
    }
  } else {
    G->RegsValid = 1u;
    if (RKG_DISP_VOP2_LUT_PORT_SEL + sizeof(ULONG) <= Disp->Vop2Len) {
      G->LutPortSel = (READ_REGISTER_ULONG(&Disp->Vop2[RKG_DISP_VOP2_LUT_PORT_SEL / sizeof(ULONG)]) >>
                       RKG_DISP_VOP2_LUT_PORT_SEL_SHIFT) & 3u;
    }
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      ULONG Off = RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp);
      ULONG Ctrl;

      if (Off + sizeof(ULONG) > Disp->Vop2Len) {
        continue;
      }
      Ctrl = READ_REGISTER_ULONG(&Disp->Vop2[Off / sizeof(ULONG)]);
      G->Port[Port].LutEn = (Ctrl & RKG_DISP_VOP2_VP_DSP_LUT_EN) ? 1u : 0u;
      G->Port[Port].GammaUpdate = (Ctrl & RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE) ? 1u : 0u;
    }
  }
  G->RegsSkipped = (ULONG)InterlockedCompareExchange(&RkgEscGammaRegsSkipped, 0, 0);
}

// VOP2 系统中断块：两组 BUS_ERRPR 的次数（每次设备启动以来）与最近一次非 0 的 INT_STATUS，由 dispout_irq.c 的
// RkgDispIrqStateFill 搬 ISR 记下的值，不读寄存器，因此不看 Regs
static VOID
RkgEscDispFillIrq (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);
  RkgDispIrqStateFill(Disp, (RKG_DISP_IRQ_STATE *)Block);
}

// 目标 2（DP）的状态块：从 RKG_DP、RKG_DPCONN、Tgt[2] 与 DpStats 搬记录，不读寄存器、不发 AUX，因此不看 Regs。
// 连接器快照、接上与断开的次数、训练与 AUX 的计数、最近一次失败由热插拔处置记进 DpStats；没有显示上下文、或热插拔
// 线程还没有取过快照时，那几个快照字段写 RKG_DISP_DP_UNREAD：这是"读不到"，与读到的 0 分开。RKG_DP 与 DpStats 的
// 字段在别的线程改动，这里不持锁，只用于诊断，可能读到半更新的一份（与本文件其他块的口径相同）。
static VOID
RkgEscDispFillDp (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ PVOID Block)
{
  RKG_DISP_DP_STATE *S = (RKG_DISP_DP_STATE *)Block;

  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Regs);                      // 只搬记录，不读寄存器
  RtlZeroMemory(S, sizeof(*S));
  S->Size = sizeof(*S);
  S->Version = RKG_DISP_DP_STATE_VERSION;
  if (Disp == NULL) {
    // 没有显示上下文：快照与两个连接计数由热插拔线程记，一个都没有；其余字段是 0 或"没有记录失败"。
    S->Available = RKG_DISP_DP_UNREAD;
    S->DpConfigured = RKG_DISP_DP_UNREAD;
    S->PinAssignment = RKG_DISP_DP_UNREAD;
    S->DpLanes = RKG_DISP_DP_UNREAD;
    S->HpdHigh = RKG_DISP_DP_UNREAD;
    S->HpdSeq = RKG_DISP_DP_UNREAD;
    S->IrqHpdSeq = RKG_DISP_DP_UNREAD;
    S->PhyFailed = RKG_DISP_DP_UNREAD;
    S->Connects = RKG_DISP_DP_UNREAD;
    S->Disconnects = RKG_DISP_DP_UNREAD;
    return;
  }
  S->Valid = 1u;
  S->DpPort = Disp->DpPort;
  S->Mapped = (Disp->Dp.Regs != NULL) ? 1u : 0u;
  S->Bound = (Disp->DpConn.Bound != 0) ? 1u : 0u;
  S->Binds = Disp->DpConn.Binds;
  if (Disp->DpStats.SnapValid != 0u) {
    S->Available = Disp->DpStats.Available;
    S->DpConfigured = Disp->DpStats.DpConfigured;
    S->PinAssignment = Disp->DpStats.PinAssignment;
    S->DpLanes = Disp->DpStats.DpLanes;
    S->HpdHigh = Disp->DpStats.HpdHigh;
    S->HpdSeq = Disp->DpStats.HpdSeq;
    S->IrqHpdSeq = Disp->DpStats.IrqHpdSeq;
    S->PhyFailed = Disp->DpStats.PhyFailed;
  } else {
    // 热插拔线程没有起来（PortMask 不含 bit2、或者线程没建起来）：连接器快照一次都没查过。
    S->Available = RKG_DISP_DP_UNREAD;
    S->DpConfigured = RKG_DISP_DP_UNREAD;
    S->PinAssignment = RKG_DISP_DP_UNREAD;
    S->DpLanes = RKG_DISP_DP_UNREAD;
    S->HpdHigh = RKG_DISP_DP_UNREAD;
    S->HpdSeq = RKG_DISP_DP_UNREAD;
    S->IrqHpdSeq = RKG_DISP_DP_UNREAD;
    S->PhyFailed = RKG_DISP_DP_UNREAD;
  }
  S->Powered = Disp->Dp.Powered ? 1u : 0u;
  S->DpcdRevision = Disp->Dp.Dpcd[0];
  S->MaxRate = Disp->Dp.MaxRate;
  S->MaxLanes = Disp->Dp.MaxLanes;
  S->Rate = Disp->Dp.Rate;
  S->Lanes = Disp->Dp.Lanes;
  S->Trained = Disp->Dp.Trained ? 1u : 0u;
  S->StreamOn = Disp->Dp.StreamOn ? 1u : 0u;
  S->EdidLen = Disp->Dp.EdidLen;
  S->Connected = Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  S->ModeW = Disp->Dp.Timing.HActive;
  S->ModeH = Disp->Dp.Timing.VActive;
  S->ModeKhz = Disp->Dp.Timing.ClockKhz;
  S->Connects = (ULONG)Disp->DpStats.Connects;
  S->Disconnects = (ULONG)Disp->DpStats.Disconnects;
  S->TrainOk = (ULONG)Disp->DpStats.TrainOk;
  S->TrainFail = (ULONG)Disp->DpStats.TrainFail;
  S->Retrain = (ULONG)Disp->DpStats.Retrains;
  S->AuxFail = (ULONG)Disp->DpStats.AuxFails;
  S->FailStage = Disp->DpStats.FailStage;
  S->FailRead = Disp->DpStats.FailRead;
  S->AuxLastAddress = Disp->Dp.AuxLastAddress;
  S->AuxLastStatus = Disp->Dp.AuxLastStatus;
  S->AuxLastResult = Disp->Dp.AuxLastResult;
}

// 追加块表：顺序就是出参里的顺序，只能在末尾加行
static const struct {
  ULONG              Size;
  RKG_ESC_DISP_FILL *Fill;
} RkgEscDispTail[] = {
  { sizeof(RKG_DISP_MPO_STATE),       RkgEscDispFillMpo },        // 200：多平面叠加状态
  { sizeof(RKG_DISP_DESK_STATE),      RkgEscDispFillDesk },       // 440：桌面窗口
  { sizeof(RKG_DISP_MPO_DDI_STATE),   RkgEscDispFillMpoDdi },     // 536：两个多平面 DDI 的计数
  { sizeof(RKG_DISP_WIRE_STATE),      RkgEscDispFillWire },       // 888：线路编码与内容类型
  { sizeof(RKG_DISP_PRESENT_STATE),   RkgEscDispFillPresent },    // 952：Present 计数
  { sizeof(RKG_DISP_MPO_COUNT_STATE), RkgEscDispFillMpoCount },   // 1000：两版多平面翻页计数
  { sizeof(RKG_DISP_GAMMA_DIAG),     RkgEscDispFillGamma },      // 1032：Gamma 查找表
  { sizeof(RKG_DISP_IRQ_STATE),      RkgEscDispFillIrq },        // 1096：VOP2 系统中断（总线错误计数）
  { sizeof(RKG_DISP_DP_STATE),       RkgEscDispFillDp },         // 1120：目标 2（DP）的状态；整份 1276
};
// 每一块的起点。主机单测核到 1120 字节（8 块），第 9 块（DP）由 test-tools.ps1 的 disp 用例核对
C_ASSERT(sizeof(rkgpu_disp_state) == 200);
C_ASSERT(200 + sizeof(RKG_DISP_MPO_STATE) == 440);
C_ASSERT(440 + sizeof(RKG_DISP_DESK_STATE) == 536);
C_ASSERT(536 + sizeof(RKG_DISP_MPO_DDI_STATE) == 888);
C_ASSERT(888 + sizeof(RKG_DISP_WIRE_STATE) == 952);
C_ASSERT(952 + sizeof(RKG_DISP_PRESENT_STATE) == 1000);
C_ASSERT(1000 + sizeof(RKG_DISP_MPO_COUNT_STATE) == 1032);
C_ASSERT(1032 + sizeof(RKG_DISP_GAMMA_DIAG) == 1096);
C_ASSERT(1096 + sizeof(RKG_DISP_IRQ_STATE) == 1120);
C_ASSERT(1120 + sizeof(RKG_DISP_DP_STATE) == 1276);

static NTSTATUS
RkgEscDispState (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_disp_state *Out;
  PRKG_DISP         Disp;
  ULONG             i;
  BOOLEAN           Full;

  *OutBytes = 0;
  if (Req->Size - RKGPU_ESC_ARGS_OFFSET < sizeof(*Out)) {
    return STATUS_BUFFER_TOO_SMALL;                  // 码表层已核对，防御
  }
  // 调用方分两级。管理员得到全部字段与追加块；其余调用方得到固定头，其中两个扫描地址写 0，不写追加块。
  // 扫描地址在开机接管与停机交回期间是固件帧缓冲的物理地址，追加块要读 VOP2 寄存器：两者都只给管理员。
  // 虚拟显示器驱动只读连接掩码与序号，两级读到的相同。
  // 这个码不要求带设备，诊断工具与虚拟显示器驱动都不带，只看设备上的管理员位（Req->IsAdmin）会把它们都判成
  // 非管理员。Escape 在调用者进程的上下文、PASSIVE 执行，没有带管理员设备时在这里查调用进程的主令牌。
  // 虚拟机进程发这个码在分发层已被拒绝，到不了这里。
  Full = (Req->IsAdmin || RkgCallerIsElevatedAdmin()) ? TRUE : FALSE;
  Out = (rkgpu_disp_state *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  Disp = Dev->Disp;                                  // 没有显示上下文时下面的字段仍写 0
  Out->Size = sizeof(*Out);
  Out->Version = RKGPU_DISP_STATE_VERSION;
  Out->GpuDisplay = (Disp != NULL) ? Disp->GpuDisplay : 0;   // 开关缓存
  Out->PortMask = (Disp != NULL) ? Disp->PortMask : 0;       // bit0 第一个口、bit1 第二个口、bit2 目标 2（DP）
  // 有没有接显示器（端口 0 查询时读 HPD，端口 1 取热插拔线程的连接态，套 HpdForceMask）与变化序号。
  // 没有显示上下文时两个都是 0。
  {
    ULONG ConnMask = 0;
    ULONG ConnSeq = 0;

    RkgDispHpdQueryConn(Disp, RkgEscDispHwReadable(Dev, Req), &ConnMask, &ConnSeq);
    Out->ConnectedMask = ConnMask;
    Out->ConnectedSeq = ConnSeq;
  }
  {
    RKG_VOPMMU_PLAN   Plan;
    RKG_VOPMMU_AP_STATS Stats;

    RtlZeroMemory(&Plan, sizeof(Plan));
    RtlZeroMemory(&Stats, sizeof(Stats));
    if (RkgVopMmuTablePlan(&Plan) != 0u) {
      Out->ApertureBase = Plan.ApertureBase;
      Out->ApertureSize = (uint64_t)Plan.ApertureSize;
    } else {
      Out->ApertureBase = 0;
      Out->ApertureSize = 0;
    }
    RkgVopMmuApStats(&Stats);
    Out->MapCount = Stats.MapOps;
    Out->UnmapCount = Stats.UnmapOps;
    Out->MappedBytes = (Stats.MapPages > Stats.UnmapPages)
                       ? (Stats.MapPages - Stats.UnmapPages) * RKG_VOPMMU_PAGE_SIZE : 0;
    Out->FaultCount = RkgVopMmuFaultCount();
  }
  // 写侧（alloc.c）先写 64 位地址、后写段号，读侧反过来先读段号再读地址：
  // 看到段号非 0 时地址已经就绪；两个量都按原子读，避免半更新。
  Out->TestAllocSeg = (uint32_t)InterlockedCompareExchange((volatile LONG *)&Dev->TestAllocSeg, 0, 0);
  Out->TestAllocAddr = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Dev->TestAllocAddr, 0, 0);
  Out->AddrForm = 0;                                 // SetVidPnSourceAddress 的地址口径
  if (Disp != NULL) {
    // DIRQL 侧用 Interlocked* 写这些量，PASSIVE 侧也只能原子读，避免读到半更新的 64 位值。
    Out->AddrForm = (uint32_t)InterlockedCompareExchange((volatile LONG *)&Disp->Src[0].AddrForm, 0, 0);
    Out->ScanPa[0] = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0);
    Out->ScanPa[1] = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[1].ScanPa, 0, 0);
    Out->VsyncCount = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->VsyncCount, 0, 0);
    Out->IsrCount = (uint64_t)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->IsrCount, 0, 0);
    Out->FlipCount = (uint64_t)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->FlipCount, 0, 0);
    Out->FlipReject = (uint64_t)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->FlipReject, 0, 0);
  } else {
    Out->ScanPa[0] = 0;                              // 没有显示上下文时全部写 0
    Out->ScanPa[1] = 0;
    Out->VsyncCount = 0;
    Out->IsrCount = 0;
    Out->FlipCount = 0;
    Out->FlipReject = 0;
  }
  if (!Full) {
    Out->ScanPa[0] = 0;                              // 非管理员调用方：扫描地址不给
    Out->ScanPa[1] = 0;
  }
  for (i = 0; i < 2; i++) {
    RtlZeroMemory(Out->Mode[i], sizeof(Out->Mode[i]));   // 宽、高、行距、DXGI_FORMAT
  }
  RtlZeroMemory(Out->Reserved, sizeof(Out->Reserved));   // 保留，0（Present 计数在追加块里）
  *OutBytes = sizeof(*Out);
  // 出参只在末尾按块追加（块表 RkgEscDispTail，顺序即出参里的顺序）：写几块由 RkgEscTailPlan 判（缓冲容得下一整块
  // 才写这一块，容不下就停）。前面的块一个字节不动，给短缓冲的老调用方读到的与块表变长之前逐字节相同。
  // 非管理员调用方按块表为空来判：缓冲多大都只回固定头，填充函数一个都不调。
  {
    uint32_t Sizes[RTL_NUMBER_OF(RkgEscDispTail)];
    uint32_t Blocks;
    uint32_t TailCount = Full ? (uint32_t)RTL_NUMBER_OF(RkgEscDispTail) : 0u;
    ULONG    Off = (ULONG)sizeof(*Out);
    BOOLEAN  Regs = RkgEscDispRegsReadable(Dev, Req, Disp);

    if (!Full && Req->Size - RKGPU_ESC_ARGS_OFFSET >= sizeof(*Out) + RkgEscDispTail[0].Size &&
        InterlockedIncrement(&RkgEscDispReducedSeen) == 1) {
      GpuLog('W', "escape 0xE03: the caller (pid %p) passed no device created by an elevated administrator and its process "
             "token is not an elevated administrator: the reply is the %u-byte head only (the %u-byte buffer could hold "
             "appended blocks; none is written) and both scan addresses are 0; later such queries are only counted",
             PsGetCurrentProcessId(), (ULONG)sizeof(*Out), (ULONG)(Req->Size - RKGPU_ESC_ARGS_OFFSET));
    }

    if (Req->EscFlags.NoAdapterSynchronization && InterlockedIncrement(&RkgEscDispNoSyncSkipped) == 1) {
      GpuLog('W', "escape 0xE03: D3DKMT_ESCAPE.Flags 0x%x has NoAdapterSynchronization 1: such an escape is not known to be "
             "serialized with SetPowerState, so neither the SYS_GRF hpd level nor the VOP2 registers are read (the connected "
             "mask stays as last computed unless the hotplug thread polls port 0); later queries with this flag are only "
             "counted", Req->EscFlags.Value);
    }

    for (i = 0; i < RTL_NUMBER_OF(RkgEscDispTail); i++) {
      Sizes[i] = RkgEscDispTail[i].Size;
    }
    *OutBytes = RkgEscTailPlan(Req->Size - RKGPU_ESC_ARGS_OFFSET, (uint32_t)sizeof(*Out), Sizes, TailCount, &Blocks);
    for (i = 0; i < Blocks; i++) {
      RkgEscDispTail[i].Fill(Dev, Disp, Regs, (PUCHAR)Out + Off);
      Off += RkgEscDispTail[i].Size;
    }
  }
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5c.1 每口的就绪结论与硬件翻转队列的合计（DISP_PORTS）：共享头的 DISP_PORTS 布局。
//     公开级、只读（码表属性 0，同 0xE03）：入参 0 字节、出参 sizeof(rkgpu_disp_ports_out)。字段全部取自驱动的
//     记录与计数，不读寄存器，因此设备在任何电源状态下都可以查询；没有显示上下文时只回块头（口记录为空、
//     合计为 0）。判定口径见 docs/display/monitors/hotplug/reference.md 的"结论行"与
//     docs/display/scanout/hw-flip-queue/reference.md 的"计数器"。PASSIVE。
// =====================================================================================================================

static NTSTATUS
RkgEscDispPorts (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_disp_ports_out *Out;

  *OutBytes = 0;
  // 分发层已按码表的最小出参（sizeof(*Out) = 304）核对过出参容量，短缓冲在到本函数之前就以
  // STATUS_INVALID_PARAMETER 返回（RkgEscOutShortStatus：只有 0xE0A、0xE0B、0xE0C 返回
  // STATUS_BUFFER_TOO_SMALL）。本分支不可达，保留作防御，返回与分发层一致的码。
  if (Req->Size - RKGPU_ESC_ARGS_OFFSET < sizeof(*Out)) {
    return STATUS_INVALID_PARAMETER;
  }
  Out = (rkgpu_disp_ports_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RkgDispPortsStateFill(Dev->Disp, Out);
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5c.3 每个视频单元的上电结论与电源状态（VIDEO_UNITS）：共享头的 VIDEO_UNITS 布局。
//     公开级、只读（码表属性 0，同 0xE03/0xE0E）：入参 0 字节、出参 sizeof(rkgpu_video_units_out)。字段全部取自驱动的
//     记录（GPU_VIDEO 的 Ready[]、单元状态与运行时电源的组件表），不读写视频寄存器，因此设备在任何电源状态下都可以
//     查询；启动设备还没跑到建表时只回块头（单元数为 0、每个单元 flags 为 0）。判定口径见
//     docs\video\platform\power-clock\design.md 的"按需上电"与"结论行"。PASSIVE。
// =====================================================================================================================

#define RKG_ESC_VID_UNITS_TRIES 2u

static NTSTATUS
RkgEscVideoUnits (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_video_units_out *Out;
  ULONG64                Now;
  ULONG                  Unit;

  *OutBytes = 0;
  // 分发层已按码表核对过出参容量；短缓冲在到本函数之前就以 STATUS_INVALID_PARAMETER 返回，这一句是防御
  if (Req->Size - RKGPU_ESC_ARGS_OFFSET < sizeof(*Out)) {
    return STATUS_INVALID_PARAMETER;
  }
  Out = (rkgpu_video_units_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RtlZeroMemory(Out, sizeof(*Out));
  Out->size = sizeof(*Out);
  Out->version = RKGPU_VIDEO_UNITS_VERSION;
  Now = KeQueryInterruptTime();                       // 100 ns 计数
  Out->query_ms = (uint32_t)(Now / 10000ull);
  Out->unit_count = RKGPU_VIDEO_UNITS_COUNT;
  Out->nodes = RkgVidNodes(Dev);                      // 与 DRIVERCAPS、0xE08 同一个来源
  Out->components = Dev->Vid.Rtpm.Count;
  Out->reported = Dev->Vid.Rtpm.Reported;
  Out->rtpm_mode = Dev->Vid.Rtpm.Mode;
  Out->switching = (uint32_t)InterlockedCompareExchange(&Dev->Vid.RtpmSwitching, 0, 0);
  for (Unit = 0; Unit < RKGPU_VIDEO_UNITS_COUNT && Unit < (ULONG)RKG_VID_UNIT_COUNT; Unit++) {
    RKG_VID_UNIT_READY             *Rec = &Dev->Vid.Ready[Unit];
    RKG_VID_UNIT_ST                *St  = &Dev->Vid.Unit[Unit];
    rkgpu_video_units_unit         *P   = &Out->Unit[Unit];
    RKG_VID_UNIT_READY              Snap;
    ULONG                           Tries;
    BOOLEAN                         Valid = FALSE;

    P->step = RKGPU_VIDEO_UNIT_STEP_NONE;
    P->age_ms = RKGPU_VIDEO_UNITS_AGE_NONE;
    RtlZeroMemory(&Snap, sizeof(Snap));
    /* 结论记录由持 CtlLock 的上电与下电链写、这里不持锁读：写者前后各加一次 Seq，读到两次相同的偶数就说明这一份是
       完整的一行（与 0xE0E 每口的记录同一写法） */
    for (Tries = 0; Tries < RKG_ESC_VID_UNITS_TRIES; Tries++) {
      LONG Before = InterlockedCompareExchange(&Rec->Seq, 0, 0);
      LONG After;

      if ((Before & 1) != 0) {
        break;                                       // 正在写：这一次按"没有结论"回，问一次就有
      }
      Snap = *Rec;
      After = InterlockedCompareExchange(&Rec->Seq, 0, 0);
      if (Before == After) {
        Valid = TRUE;
        break;
      }
    }
    /* 开关与状态是单元的常读字段（写者持 CtlLock），放锁读到的是某一时刻的值 */
    if (St->Enable != 0u) {
      P->flags |= RKGPU_VIDEO_UNITS_FLAG_SWITCH;
    }
    if (St->State == RKG_VID_ST_BROKEN) {
      P->flags |= RKGPU_VIDEO_UNITS_FLAG_BROKEN;
    }
    P->state = St->State;
    P->up_count = St->UpCount;
    P->down_count = St->DownCount;
    (VOID)RtlStringCchCopyA(P->name, ARRAYSIZE(P->name), RkgVidCalcUnitName(Unit));
    if (Valid != FALSE && Snap.Have != 0) {
      P->flags |= RKGPU_VIDEO_UNITS_FLAG_HAVE;
      P->flags |= (Snap.Ready != 0) ? RKGPU_VIDEO_UNITS_FLAG_READY : 0u;
      P->flags |= (Snap.Powered != 0) ? RKGPU_VIDEO_UNITS_FLAG_POWERED : 0u;
      P->step = (uint32_t)Snap.Step;
      P->chain_step = (uint32_t)Snap.ChainStep;
      P->elapsed_ms = (uint32_t)Snap.ElapsedMs;
      P->hwid = (uint32_t)Snap.Hwid;
      P->last_value = (uint32_t)Snap.LastValue;
      P->last_read = (uint32_t)Snap.LastRead;
      P->age_ms = 0u;                                // 结论行没有时刻字段，见下
      (VOID)RtlStringCchCopyA(P->line, ARRAYSIZE(P->line), Snap.Line);
      if (P->line[0] == 0) {                         // 记录里还没有组装好的行：按读数重写一次（判据只读这一行）
        (VOID)RkgVidCalcUnitLine(Unit, RkgVidCalcUnitName(Unit), (Snap.Ready != 0) ? 1u : 0u,
                                 (uint32_t)Snap.ElapsedMs, (uint32_t)Snap.Hwid, (uint32_t)Snap.Step, Snap.Reason,
                                 (uint32_t)Snap.ChainStep, St->Enable, St->State, St->UpCount, St->DownCount,
                                 P->line, (uint32_t)ARRAYSIZE(P->line));
      }
      if (Snap.Powered != 0) {
        Out->powered++;
      }
      if (Snap.Ready != 0) {
        Out->ready++;
      }
    }
  }
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5c.2 拒绝注入开关的写入（DISP_FLIP_REJECT，0xE0F）：共享头的 DISP_FLIP_REJECT 布局。
//     管理级（码表属性 RKGPU_ESCF_DIAG0，与 0x800 同一套；不置 Level 2，因为只写显示上下文里的内存标志、不读寄存器）。
//     入参 8 字节 rkgpu_esc_disp_flip_reject_in（Value、Reserved），出参 16 字节 rkgpu_esc_disp_flip_reject_out。
//     翻页路径在任意 IRQL 运行、不能读注册表，热插拔线程每 1 s 才把注册表里的新值带进上下文；这条 Escape 直接把值
//     写进显示上下文（与"已命中一次"的记录同一个 32 位字一次换掉），下一笔翻页立即按新值，不必等下一次 1 s 重读、
//     也不必重启 GPU 设备。取值与注册表相同：0 = 关掉注入，1/2/3 = 各注入一次；命中一次之后要再注入必须重新设定。
//     没有显示上下文、Reserved 非 0 两类拒绝都写对象、字段与取值（前者按暂时做不了、后者按入参不合法），之后只计数。PASSIVE。
// =====================================================================================================================

static NTSTATUS
RkgEscDispFlipReject (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_esc_disp_flip_reject_in   In = *(const rkgpu_esc_disp_flip_reject_in *)Req->In;   // 分发层拷好的入参副本
  rkgpu_esc_disp_flip_reject_out *Out;
  ULONG                           Applied;
  ULONG                           Packed;

  *OutBytes = 0;
  Out = (rkgpu_esc_disp_flip_reject_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RtlZeroMemory(Out, sizeof(*Out));
  if (In.Reserved != 0) {
    RkgEscReqRefuse(Req, RKG_ESC_R_ARG, "input Reserved 0x%lx (must be 0), Value 0x%lx",
                    (unsigned long)In.Reserved, (unsigned long)In.Value);
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Disp == NULL) {
    RkgEscReqRefuse(Req, RKG_ESC_R_BUSY, "no display context (Dev->Disp is NULL): FlipRejectOnce 0x%lx cannot be set",
                    (unsigned long)In.Value);
    return STATUS_DEVICE_NOT_READY;
  }
  Applied = RkgDispFlipRejectOnceSet(Dev->Disp, In.Value);
  Packed = (ULONG)InterlockedCompareExchange(&Dev->Disp->FlipRejectOnce, 0, 0);
  Out->size = sizeof(*Out);
  Out->version = RKGPU_DISP_FLIP_REJECT_VERSION;
  Out->applied = Applied;
  Out->done = (RKG_DISP_FLIP_REJECT_ISDONE(Packed) != 0u) ? 1u : 0u;
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5d. 链路状态查询（DISP_LINK）：每口 HDMI 2.0 链路状态（共享头 rk3588gpu_wddm.h）
//     管理级 + Level 2、只读：码表属性 DIAG2，入参 0 字节、出参最小 272 字节 sizeof(rkgpu_disp_link)。权限与 0x814
//     同一套（分发层已核 hDevice / 管理员位 / HardwareAccess）。查询体在 dispout_mode.c 的 RkgDispLinkQuery：读
//     Disp->Link[]/Tgt[] 与 VP 现成状态，不改变链路状态；在放掉 Disp->Lock 之后只持 DDC 锁发
//     一笔 SCDC 读事务，现场读第二个口显示器的 0x50～0x55 三条通道字符错误计数（门判与预算见查询体注释；
//     那一段会走 SCDC 入口自身的 I2CM 初始化与收尾，与守护、读 EDID 同一口径）。
//     出参容量不小于 392 字节时回第 2 版：第 1 版整块在前（块头改写为 Size 392、Version 2），其后三个目标各一段
//     40 字节的显示诊断段，由 RkgDispLinkQuery2 填；容量 272～391 字节时回第 1 版，逐字节与加入第 2 版之前相同。
//     PASSIVE，本文件不访问 DDC 与任何锁。
//     出参长度不够或没有显示上下文按现有 Escape 口径回错或写原因（同一原因只写第一次）。
//     查询体回来之后，本文件填尾部的位深诊断 DeepPack[2] 与 DeepTmdsKhz[2]（见 RkgEscDispLinkFillDeep）：
//     GRF、PHY 与 VOP2 三处只读，GRF 与 PHY 页按需映射、用完即解，与查询体里点时钟源那一次只读映射同一做法。
// =====================================================================================================================

// 同一个原因（出参太小 / 没有显示上下文）的拒绝只写第一次（位图去重，口径同 dispout 各拒绝行）。

// 只读映射一个页、读一个偏移、解映射。失败返回 FALSE、*Val 不动（与 dispout_mode.c 查询体里的只读映射同一做法）。
static BOOLEAN
RkgEscDispLinkReadPage (ULONG64 Phys, ULONG Len, ULONG Off, PULONG Val)
{
  PHYSICAL_ADDRESS Pa;
  volatile ULONG  *Page;

  if (Off + sizeof(ULONG) > Len) {
    return FALSE;
  }
  Pa.QuadPart = (LONGLONG)Phys;
  Page = (volatile ULONG *)MmMapIoSpaceEx(Pa, Len, PAGE_READONLY | PAGE_NOCACHE);
  if (Page == NULL) {
    return FALSE;
  }
  *Val = READ_REGISTER_ULONG(&Page[Off / sizeof(ULONG)]);
  MmUnmapIoSpace((PVOID)Page, Len);
  return TRUE;
}

// 链路状态查询出参尾部的位深诊断（位段见共享头 rk3588gpu_wddm.h 的 RKGPU_DISP_LINK_DEEP_*）：
//   DeepPack[端口]：VO1 GRF 颜色字段 [7:0]、PHY 0x218 [7:0]、DSP_CTRL 的抖动位、线路 10 位标志，三处都读到时置
//           VALID（gpudiag 据此区分"读到的全 0"与"没读到"）。
//   DeepTmdsKhz[端口]：PHY 码率 kHz，按 GRF 读回的位深折算（8 位 = 像素时钟 ×10、10 位 = ×12.5）。
//           查询体的 TmdsRateKhz 按固定 8 位口径现算，10 位线路的真实码率只在这里有；位深没读到或
//           像素时钟为 0 时返回 RKGPU_DISP_LINK_DEEP_UNREAD_KHZ。三处都是只读；GRF 与 PHY 页按需映射、用完即解。
static VOID
RkgEscDispLinkFillDeep (_In_ PRKG_DISP Disp, _Inout_ rkgpu_disp_link *Out, _In_ BOOLEAN Regs)
{
  static const ULONG VoConOff[RKG_DISP_PORT_COUNT] = { 0x0Cu, 0x18u };   // VO1 GRF CON3/CON6（dispout_hdmiqp.h 的每口表）
  #define RKG_ESC_DL_PHY_CMN_0086_OFF 0x218u   // PLL_PCG_CLK_SEL 所在的 CMN 寄存器（dispout_hdptx.h 的写表用同一偏移）
  ULONG Port;

  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    Out->DeepPack[Port] = 0;
    Out->DeepTmdsKhz[Port] = RKGPU_DISP_LINK_DEEP_UNREAD_KHZ;
  }
  if (Disp == NULL || !Regs) {
    return;                                    // 硬件不能读：两口都不置 VALID、码率报没有读
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    ULONG   Grf = 0;
    ULONG   Cmn = 0;
    ULONG   Dsp = 0;
    BOOLEAN Ok;

    Ok = RkgEscDispLinkReadPage(RKG_DISP_VO1_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, VoConOff[Port], &Grf);
    Ok = RkgEscDispLinkReadPage(RkgDispPortHw[Port].PhyPa, RKG_DISP_PHY_WIN_LEN,
                                RKG_ESC_DL_PHY_CMN_0086_OFF, &Cmn) && Ok;
    if (Disp->Vop2 != NULL &&
        RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp) + sizeof(ULONG) <= Disp->Vop2Len) {
      Dsp = READ_REGISTER_ULONG(&Disp->Vop2[RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp) / sizeof(ULONG)]);
    } else {
      Ok = FALSE;
    }
    if (Ok) {
      uint32_t Bits = (((Grf >> 4) & 0xFu) == 6u) ? 10u : 8u;
      uint64_t Rate = Out->PixelKhz[Port];

      Rate = (Bits == 10u) ? (Rate * 25ull / 2ull) : (Rate * 10ull);
      Out->DeepPack[Port] = ((uint32_t)Grf & RKGPU_DISP_LINK_DEEP_GRF_MASK) |
                            (((uint32_t)Cmn << RKGPU_DISP_LINK_DEEP_PHY_SHIFT) & RKGPU_DISP_LINK_DEEP_PHY_MASK) |
                            ((uint32_t)Dsp & RKGPU_DISP_LINK_DEEP_DITHER_MASK) |
                            ((Bits == 10u) ? RKGPU_DISP_LINK_DEEP_10BIT : 0u) |
                            RKGPU_DISP_LINK_DEEP_VALID;
      Out->DeepTmdsKhz[Port] = (Rate == 0u || Rate > 0xFFFFFFFEull) ? RKGPU_DISP_LINK_DEEP_UNREAD_KHZ : (uint32_t)Rate;
    }
  }
  #undef RKG_ESC_DL_PHY_CMN_0086_OFF
}

static volatile LONG RkgEscDispLinkNoRegs;   // 0xE04 因硬件不能读而只报软件记录的次数（第一次写一行）

static NTSTATUS
RkgEscDispLink (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  ULONG            Cap;
  PUCHAR           Body;
  BOOLEAN          Regs;

  *OutBytes = 0;
  Cap = (ULONG)(Req->Size - RKGPU_ESC_ARGS_OFFSET);        // 出参容量：分发层已核不小于码表的 272
  Body = (PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET;
  if (Dev->Disp == NULL) {
    // 没有显示上下文：只报读到的对象与取值，不断言它是哪一条来源（GpuDisplay 与 Vop2Irq 都是 0、RkgDispCreate 分配不到
    // 上下文、VOP2 窗映射不上三条路径都会让 Dev->Disp 是 NULL，后两条各有自己的 W 行）。两口字段留 0，块头按原样写。
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, Req->EscapeCode, NULL, "no display context (Dev->Disp is NULL), reporting "
                       "zeroed ports");
  }
  // 能不能读硬件与 0xE03 同一个判据（有上下文、VOP2 已映射、适配器在 D0）：不能读时 VOP2、GRF、PHY、CRU 一个都不读，
  // 也不发 SCDC 读事务，只报软件记录。同一原因只写第一次。
  Regs = RkgEscDispRegsReadable(Dev, Req, Dev->Disp);
  if (Dev->Disp != NULL && !Regs && InterlockedIncrement(&RkgEscDispLinkNoRegs) == 1) {
    GpuLog('I', "escape 0xE04: registers not read and no scdc transaction (power state D%lu, vop2 %s): vop2 timing, "
           "clock source and deep pack fields are 0 (deep pack not valid), deep tmds and scdc error counters are "
           "unread; later queries with this reason are only counted", (ULONG)(Dev->PowerState - PowerDeviceD0),
           (Dev->Disp->Vop2 != NULL) ? "mapped" : "not mapped");
  }
  // 容量够第 2 版就回第 2 版：第 1 版整块照旧算，块头写 392 / 2，再接三个目标的诊断段（这一路不发 AUX）。
  if (Cap >= sizeof(rkgpu_disp_link2)) {
    rkgpu_disp_link2 *Out2 = (rkgpu_disp_link2 *)Body;

    RkgDispLinkQuery2(Dev->Disp, Out2, Regs);
    RkgEscDispLinkFillDeep(Dev->Disp, &Out2->Link, Regs);
    *OutBytes = sizeof(*Out2);
    return STATUS_SUCCESS;
  }
  {
    rkgpu_disp_link *Out = (rkgpu_disp_link *)Body;

    RkgDispLinkQuery(Dev->Disp, Out, Regs);
    RkgEscDispLinkFillDeep(Dev->Disp, Out, Regs);
    *OutBytes = sizeof(*Out);
  }
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5e. HDCP 端口查询（DISP_HDCP）：按需只读显示器的 HDCP 端口（共享头 rk3588gpu_wddm.h）
//     管理级 + Level 2、只读：码表属性 DIAG2，入参 8 字节 rkgpu_esc_hdcp_in（端口号、保留），出参 64 字节
//     rkgpu_disp_hdcp。查询体在 dispout_ddc.c 的 RkgDispHdcpQuery：调 RkgDispDdcHdcpRead 读一趟
//     （只读从机 0x3A 的 0x40 / 0x00～0x04 / 0x50，全程无 I2CM 写；结果 I 行由读入口写），解码用 dispout_calc.c
//     的纯函数。端口号不是 0 或 1 返返回 STATUS_INVALID_PARAMETER（查询体写原因，只写 E 行、不写结果 I 行）；
//     其余一律返返回 STATUS_SUCCESS，读不成在 result 里。Bksv 原值不进日志、不进出参、不保存。
//     PASSIVE，本文件不访问 DDC 与任何锁。
// =====================================================================================================================


static NTSTATUS
RkgEscDispHdcp (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  const rkgpu_esc_hdcp_in *In = (const rkgpu_esc_hdcp_in *)Req->In;   // 分发层拷好的入参副本
  rkgpu_disp_hdcp         *Out;
  ULONG                    Why;

  *OutBytes = 0;
  Out = (rkgpu_disp_hdcp *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);   // 出参容量已由分发层按码表核对
  if (RkgEscHdcpPortOk(In->port, RKG_DISP_PORT_COUNT) == 0u) {
    // 端口号先于显示上下文判：没有显示上下文时端口号同样要合法
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER + 1u, Req->EscapeCode, NULL, "port %u is not 0 or 1", In->port);
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Disp == NULL) {
    // 没有显示上下文：没有可探测的对象，Escape 仍成功、结果记 not-ready，端口号回显入参值。不断言是哪一条来源（同 0xE04）。
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, Req->EscapeCode, NULL, "no display context (Dev->Disp is NULL), port %u reported "
                       "not-ready", In->port);
    RtlZeroMemory(Out, sizeof(*Out));
    Out->port = In->port;
    Out->result = RKG_DISP_HDCP_NOT_READY;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  Why = RkgDispHdcpQuery(Dev->Disp, In->port, Out);
  *OutBytes = NT_SUCCESS(Why) ? sizeof(*Out) : 0;
  return Why;
}

// 运行中把 GPU 频率切到指定档（开发板上的轮换测试用）。操作类：信封 status 恒为成功，
// 切换本身的成败在 Result.Status 与 Result.Step 里。这里不走 GpuOpBegin（它取 CtlLock 不设超时），锁与 HwState 的
// 判定由 GpuClockSetRuntime 自己做（等待 0，取不到就跳过）。拒绝的原因由
// GpuClockSetRuntime 写日志；出参另带 AppliedMhz / SelAfter / DivFirst 供工具核对。

static NTSTATUS
RkgEscGpuClock (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_esc_gpu_clock_in         In = *(const rkgpu_esc_gpu_clock_in *)Req->In;   // 分发层拷好的入参副本
  rkgpu_esc_gpu_clock_out       *Out;
  NTSTATUS                       St;
  ULONG64                        Start;
  ULONG                          Applied = 0;
  ULONG                          Sel = 0;
  ULONG                          DivFirst = 0;

  *OutBytes = 0;
  Out = (rkgpu_esc_gpu_clock_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RtlZeroMemory(Out, sizeof(*Out));
  Start = GpuNowUs();
  if (In.Reserved == 0 && In.Mhz == 0) {
    // Mhz 0：清除工具设定（devfreq 的用户 min/max 回到不限），选档线程恢复按负载选档；不换档
    InterlockedExchange(&Dev->GpuClockToolMhz, 0);
    GpuLog('I', "escape gpu_clock: tool setting cleared, the governor picks by load again (now %lu MHz)", Dev->GpuClockMhz);
    Out->AppliedMhz = Dev->GpuClockMhz;
    Out->Result.Status = (int32_t)STATUS_SUCCESS;
    Out->Result.Step = RKGPU_ESC_STEP_DONE;
    Out->Result.ElapsedUs = GpuNowUs() - Start;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  if (In.Reserved != 0) {
    // 保留字段非 0：参数不在本接口的约定内，写出对象与取值
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, Req->EscapeCode, NULL, "input Reserved %08x (must be 0), Mhz %lu",
                       (unsigned)In.Reserved, (unsigned long)In.Mhz);
    Out->Result.Status = (int32_t)STATUS_INVALID_PARAMETER;
    Out->Result.Step = RKGPU_ESC_STEP_STATE;
    Out->Result.ElapsedUs = GpuNowUs() - Start;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  St = GpuClockSetRuntime(Dev, In.Mhz, &Applied, &Sel, &DivFirst);
  if (NT_SUCCESS(St)) {
    // 切换成功即记为工具设定（min = max = 这一档）：按负载选档开启时选档线程不再把它改回，温控上限仍优先
    InterlockedExchange(&Dev->GpuClockToolMhz, (LONG)Applied);
  }
  Out->AppliedMhz = Applied;
  Out->SelAfter = Sel;
  Out->DivFirst = DivFirst;
  Out->Result.Status = (int32_t)St;
  Out->Result.Step = NT_SUCCESS(St) ? RKGPU_ESC_STEP_DONE : RKGPU_ESC_STEP_STATE;
  Out->Result.ElapsedUs = GpuNowUs() - Start;
  Dev->LastStatus = (LONG)St;
  Dev->LastIoctl = Req->EscapeCode & 0xFFF;
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5e2. 视频单元探测（VIDEO_PROBE）：按需为一个视频单元上电／下电的探测入口（共享头 rk3588gpu_wddm.h）
//     管理级 + Level 2（DIAG2）。校验与探测的全程在 video_hw.c 的 RkgVidProbe：一个入口，按单元描述分发（单元 0
//     vdec0、1 vdec1、2 AV1、3 与 4 编码核 0 与 1、5 VDPU121、6 rkjpegd），本层不按单元号分流。单元与模式不合法回
//     STATUS_INVALID_PARAMETER（拒绝原因同一原因只写第一次、之后计数）；其余一律返返回 STATUS_SUCCESS，探测已运行（成败
//     都在出参 Result 里，出参按已执行到的步骤填写）。各单元的流程、拒绝与出参版本（单元 0、2 写 2，单元 3、4 写 3，
//     单元 1 写 4，单元 5 写 5，单元 6 写 6）见 docs/video/platform/diagnostics/reference.md；出参长度 1196 字节，
//     各单元只用到自己那一段：前 564 字节的布局不变，vdec1 快照到 848 字节、VDPU121 段到 1024 字节，其后是 rkjpegd 段。
//     VIDEO_PROBE 是第 0 段风格的码：入参在偏移 32 起，出参覆盖同一位置。In 指向分发层拷好的入参副本，与 Out 不重叠。
//     探测在 PASSIVE_LEVEL、持 CtlLock 下运行，落盘点见 docs/video/platform/diagnostics/reference.md 的日志行表。
// =====================================================================================================================

static NTSTATUS
RkgEscVideoProbe (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  const rkgpu_esc_video_probe_in *In;
  rkgpu_esc_video_probe_out      *Out;
  NTSTATUS                        St;

  *OutBytes = 0;
  In = (const rkgpu_esc_video_probe_in *)Req->In;    // 分发层拷好的入参副本；出参容量已由分发层按码表核对
  Out = (rkgpu_esc_video_probe_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  // 全部单元交给 video_hw.c 的 RkgVidProbe：它在清出参之前把 8 字节入参拷到栈上，再按单元描述分发
  St = RkgVidProbe(Dev, In, Out);
  *OutBytes = NT_SUCCESS(St) ? sizeof(*Out) : 0;
  return St;
}

// =====================================================================================================================
// 5e3. 视频计数（VIDEO_STATE）：节点数与作业计数（共享头 rk3588gpu_wddm.h）
//      公开级、只读：码表属性 RKGPU_ESCF_GUEST，入参 0 字节、最小出参是版本 3 的长度。只读 GPU_VIDEO 里已经记着的数，
//      不读写任何视频寄存器，视频关闭、窗口没有映射时也可以调用。计数不清零。PASSIVE。
//      版本 2 在末尾追加 AV1 段（引擎 1）：计数与最近一次判过的 swreg1 读数都取自 Eng[RKG_VID_ENGINE_AV1]；已有字段
//      的偏移不变。Av1Last 不取 ISR 的读数：ISR 对每一路 GPU 中断都会读 swreg1，读到的可能是清源之后的 0 或作业
//      判定之后迟到的完成位，会盖掉作业判定所依据的读数。
//      版本 3 再在末尾追加编码段（引擎 2 / 编码核 0）：换算是纯函数 RkgpuVidStateEncFill 的事（主机单测
//      按同一份走），本函数只负责取值。编码单元曾上电（UpCount != 0）、节点表已发布编码节点（按需上电下尚未上电时
//      节点已存在）或已有提交/拒收计数时置 Seen = 1，使未上电期间的拒收当场可见；三者皆无时整段写 0，与其它引擎口径一致。
//      EncReject 按 64 位求和再饱和（按原因的计数合计可能超过 32 位）。
//      版本 4 再在末尾追加在途作业段：每个引擎的节点序（节点表）与在途作业数的最大值（VidInflightMax，启动设备时
//      清零）。写几字节、报哪个版本由 RkgpuVidStateOutBytes 按出参容量定：容量只够版本 3、4 时只写
//      144、168 字节的前缀，不写到调用方缓冲之外。
//      版本 5 再在末尾追加 VDPU121 段与 rkjpegd 段（各 12 个字段），两段都按各自引擎的计数填写，口径与 vdec0、
//      AV1 与编码段相同。引擎没有运行过时计数与在途最大值本来就是 0、节点表里也没有它的节点，整段仍为 0；
//      上电而没有作业时只有 LegNode 或 JpgNode 非 0（gpudiag 据此打印 vdpu121、rkjpegd 一项）。
//      版本 6 再在末尾追加 vdec1 段与编码核 1 段（各 12 个字段）与节点 1、编码节点的四项两核调度计数。第二引擎的
//      一段只在它出现在主引擎那一节点的引擎集合里（启动设备建表时它在运行）时填写，否则整段保持 0；节点段只在节点是
//      两引擎节点（集合有两位）时填写。节点计数取自 video.h 的 RKG_VID_MC_NODE.Cnt：那四个数是诊断计数，由提交与
//      完成路径在节点的上报表锁内改；本函数在 PASSIVE 读同一块内存（32 位对齐的单字读写是原子的），不取上报表锁。
//      版本 8 再在末尾追加 VEPU121（JPEG 编码）四个核的四段（各 12 个字段），填法与版本 5 的 VDPU121、rkjpegd 两段
//      相同：十项计数取本核引擎的现有计数，Node 取节点表按本核引擎号取的节点序，InflightMax 取 VidInflightMax。
//      段号按核号（Jpe0～Jpe3 对应核 0～3），不按节点序：判读时段号就是核号，节点序写在 Jpe<n>Node 里。某核没有
//      运行过时它的计数与在途最大值本来就是 0、节点表里也没有它的节点，整段为 0；上电而没有作业时只有 Jpe<n>Node
//      非 0。容量只够版本 7 的调用方收 1048 字节的版本 7 前缀（运行时电源段照给），只够版本 8 时才写这四段。
//      版本 9 再在末尾追加 RGA3 两核的两段（各 12 个字段）与 "RGA3" 节点的两核调度段（4 个字段）。Rg0 段照版本 8
//      的填法：段号按核号（Rg0、Rg1 对应核 0、1），十项计数取本核引擎的现有计数，Node 取节点表按本核引擎号取的
//      节点序，InflightMax 取 VidInflightMax；核 0 没有运行过时整段为 0，上电而没有作业时只有 Rg0Node 非 0。
//      Rg1 段照版本 6 的 vdec1 段（第二引擎段）的填法：核 1 只在 "RGA3" 节点的引擎集合里（启动设备建表时它在运行）
//      时填写，否则整段保持 0；字段的口径与 Rg0 段相同，Rg1Node 与主引擎（核 0）的节点序相同。RgMc 段照版本 6 的
//      DecMc、EncMc 两段（节点段）的填法："RGA3" 节点是两引擎节点（引擎集合有两位）时才写，四项取节点的诊断计数
//      （McNode[节点序].Cnt），单引擎节点没有上报表，四项保持 0。容量只够版本 8 的调用方收 1240 字节的版本 8 前缀
//      （VEPU121 四段照给），只够版本 9 时才写这三段。
//      版本 10 再在末尾追加 IEP2 段（12 个字段），填法与版本 5 的 VDPU121、rkjpegd 两段相同：十项计数取引擎
//      RKG_VID_ENGINE_IEP2 的现有计数，校验拒绝与页错误按 64 位求和再饱和，Node 取节点表按该引擎号取的节点序，
//      InflightMax 取 VidInflightMax。IEP2 没有运行过时计数与在途最大值本来就是 0、节点表里也没有它的节点，整段
//      为 0；上电而没有作业时只有 IepNode 非 0（gpudiag 据此打印 iep2 一项）。容量只够版本 9 的调用方收 1352 字节的
//      版本 9 前缀（RGA3 三段照给），容量够版本 10 时才写这一段。
// =====================================================================================================================

// 0xE08 交给来宾的次数：第一次由 RkgEscVideoState 写一行 I（码、字节数与调用方进程），之后只计数
static volatile LONG RkgEscVidStateGuestCalls;

static uint32_t
RkgEscVidU32 (_In_ volatile LONG *P)
{
  return (uint32_t)InterlockedCompareExchange(P, 0, 0);
}

// 节点引擎集合里主引擎之外的那一个引擎号：位掩码 Set 里除 Master 之外第一个置起的位；没有时回
//   RKG_VID_ENGINE_COUNT。每个节点现在至多两位（主引擎与一个第二引擎），编码节点在编码核 1 接入后是编码核 0
//   与编码核 1 两位，按下标（引擎号）的次序找。版本 6 取编码节点的第二引擎号用它，不必先有编码核 1 的引擎号常量。
static uint32_t
RkgEscVidSecondEngine (uint32_t Set, uint32_t Master)
{
  uint32_t E;

  for (E = 0u; E < RKG_VID_ENGINE_COUNT; E++) {
    if ((E != Master) && ((Set & (1u << E)) != 0u)) {
      return E;
    }
  }
  return RKG_VID_ENGINE_COUNT;
}

static NTSTATUS
RkgEscVideoState (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_video_state *Out;
  RKG_VID_STATE_ENC_CNT Enc;
  const RKG_VID_NODE_TABLE *Tab;
  uint32_t           Bytes;
  uint32_t           Version = 0;
  uint32_t           Reject = 0;
  uint32_t           NoStart = 0;
  uint32_t           Av1Reject = 0;
  uint64_t           EncReject = 0;
  uint32_t           I;
  uint32_t           N;
  uint32_t           EngIx;
  uint32_t           Vd1Node;
  uint32_t           Ve1Node;
  uint32_t           Ve1Eng;
  uint32_t           EncNode;
  uint32_t           RgNode;
  uint32_t           NodeSet;
  uint32_t          *Seg;
  uint64_t           Sum;
  const RKG_VID_MC_NODE *M;
  RKG_VID_RTPM_SNAP  Snap;

  *OutBytes = 0;
  Out = (rkgpu_video_state *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);   // 出参容量已由分发层按码表核对
  Bytes = RkgpuVidStateOutBytes((uint32_t)(Req->Size - RKGPU_ESC_ARGS_OFFSET), &Version);
  if (Bytes == 0u) {
    return STATUS_INVALID_PARAMETER;                 // 分发层已按版本 3 的长度核过，走不到；分发层补写原因行
  }
  RtlZeroMemory(Out, Bytes);
  Tab = RkgVidNodeTableGet(Dev);
  Out->Size = Bytes;
  Out->Version = Version;
  Out->Nodes = RkgVidNodes(Dev);                     // 与 DRIVERCAPS、PHYSICALADAPTERCAPS 同一个来源
  Out->VideoEnable = Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable;                // 生效值：1 = 这一次要上电
  // Running 报 vdec0 能否接作业（开关开、未失效且节点表有 vdec0 节点；按需上电下当前未上电也为 1）；真实的上电状态由
  //   0xE11 VIDEO_UNITS（gpudiag video units）读，不改结构体布局与版本
  Out->Running = RkgVidVdec0AcceptsJobs(Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable,
                                        (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State == RKG_VID_ST_BROKEN) ? 1u : 0u,
                                        RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC0));
  Out->Submit = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidSubmit);
  Out->Ok = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidSubmitOk);
  Out->Start = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidJobStart);
  Out->Done = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidJobDone);
  Out->Fail = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidJobFail);
  Out->Timeout = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidTimeout);
  for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
    Reject += RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidReject[I]);
  }
  for (I = 0; I < RKG_VID_JOB_GO_TOTAL; I++) {
    NoStart += RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRefused[I]);
  }
  Out->Reject = Reject;
  Out->Nostart = NoStart;
  Out->Queued = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth);
  Out->Preempt = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidPreemptDone);
  Out->Last = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidLastStatus);
  // AV1 段（版本 2）：引擎 1 的计数与最近一次 swreg1 读数
  Out->Av1Submit = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidSubmit);
  Out->Av1Ok = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidSubmitOk);
  Out->Av1Start = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidJobStart);
  Out->Av1Done = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidJobDone);
  Out->Av1Fail = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidJobFail);
  Out->Av1Timeout = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidTimeout);
  Out->Av1Reset = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidRecover);
  for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
    Av1Reject += RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidReject[I]);
  }
  Out->Av1Reject = Av1Reject;
  Out->Av1Fault = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidPfReported);
  Out->Av1Last = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidLastStatus);
  // 编码段（版本 3）：引擎 2 的计数与最近一次 0x02C 读数；按需上电下未上电时提交被拒也须当场可见，Seen 判据
  //   包含节点已发布与已有提交/拒收（不再只看 UpCount），换算与饱和在 RkgpuVidStateEncFill 里
  Enc.Submit = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidSubmit);
  Enc.Ok = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidSubmitOk);
  Enc.Start = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidJobStart);
  Enc.Done = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidJobDone);
  Enc.Fail = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidJobFail);
  Enc.Timeout = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidTimeout);
  Enc.Reset = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidRecover);
  for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
    EncReject += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidReject[I]);
  }
  Enc.Reject = EncReject;
  Enc.Fault = (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidPfReported);
  Enc.Last = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidLastStatus);
  Enc.Seen = ((Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount != 0ul) ||
              (RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC0) != RKG_VID_NODE_3D) ||
              (Enc.Submit != 0u) || (EncReject != 0ull)) ? 1u : 0u;
  RkgpuVidStateEncFill(Out, &Enc);
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V4) {
    // 在途作业段（版本 4）：节点序取启动设备时算好的节点表，0 = 这次没有为该引擎报节点
    Tab = RkgVidNodeTableGet(Dev);
    Out->VdecNode = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC0);
    Out->VdecInflightMax = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidInflightMax);
    Out->Av1Node = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_AV1);
    Out->Av1InflightMax = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidInflightMax);
    Out->EncNode = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC0);
    Out->EncInflightMax = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidInflightMax);
  }
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V5) {
    // VDPU121 段（版本 5）：引擎 5 的计数，口径与 vdec0、AV1 与编码段相同——十项计数原样搬，校验拒绝与页错误按
    //   64 位求和再饱和到 32 位（与编码段同一换算），节点序与在途最大值照在途作业段。VDPU121 没有运行过时计数
    //   与在途最大值本来就是 0，节点表里也没有它的节点（RkgVidJobNodeOfEngine 返回 0），整段仍是 0；上电而没有
    //   作业时只有 LegNode 非 0（gpudiag 据此打印 vdpu121 一项）
    Tab = RkgVidNodeTableGet(Dev);
    Out->LegSubmit = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidSubmit);
    Out->LegOk = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidSubmitOk);
    Out->LegStart = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidJobStart);
    Out->LegDone = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidJobDone);
    Out->LegFail = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidJobFail);
    Out->LegTimeout = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidTimeout);
    Out->LegReset = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidRecover);
    Sum = 0u;
    for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
      Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidReject[I]);
    }
    Out->LegReject = RkgpuVidStateSat32(Sum);
    Out->LegFault = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidPfReported));
    Out->LegLast = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidLastStatus);
    Out->LegNode = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDPU121);
    Out->LegInflightMax = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidInflightMax);
    // rkjpegd 段（版本 5）：引擎 6 的计数，口径与 VDPU121 段相同。没有运行过时整段仍是 0；上电而没有作业时
    //   只有 JpgNode 非 0（gpudiag 据此打印 rkjpegd 一项）
    Out->JpgSubmit = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidSubmit);
    Out->JpgOk = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidSubmitOk);
    Out->JpgStart = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidJobStart);
    Out->JpgDone = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidJobDone);
    Out->JpgFail = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidJobFail);
    Out->JpgTimeout = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidTimeout);
    Out->JpgReset = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidRecover);
    Sum = 0u;
    for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
      Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidReject[I]);
    }
    Out->JpgReject = RkgpuVidStateSat32(Sum);
    Out->JpgFault = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidPfReported));
    Out->JpgLast = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidLastStatus);
    Out->JpgNode = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGD);
    Out->JpgInflightMax = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidInflightMax);
  }
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V6) {
    // 两个第二引擎段与两个节点段（版本 6）：第二引擎是节点的一个引擎，不是节点；节点表建表时在运行的引擎才在
    //   引擎集合里，第二引擎不在集合里时整段保持 RtlZeroMemory 后的 0
    Tab = RkgVidNodeTableGet(Dev);
    Vd1Node = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC1);
    if ((Vd1Node != RKG_VID_NODE_3D) &&
        ((RkgVidNodeEngines(Tab, Vd1Node) & (1u << RKG_VID_ENGINE_VDEC1)) != 0u)) {
      Out->Vd1Submit = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidSubmit);
      Out->Vd1Ok = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidSubmitOk);
      Out->Vd1Start = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidJobStart);
      Out->Vd1Done = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidJobDone);
      Out->Vd1Fail = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidJobFail);
      Out->Vd1Timeout = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidTimeout);
      Out->Vd1Reset = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidRecover);
      Sum = 0u;
      for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
        Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidReject[I]);
      }
      Out->Vd1Reject = RkgpuVidStateSat32(Sum);
      Out->Vd1Fault = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidPfReported));
      Out->Vd1Last = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidLastStatus);
      Out->Vd1Node = Vd1Node;                        // 与主引擎 vdec0 的节点序相同
      Out->Vd1InflightMax = RkgEscVidU32(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidInflightMax);
    }
    // 编码核 1 段的第二引擎号从编码节点的引擎集合里找：编码核 1 接入之前的包里集合只有编码核 0 一位，找到的是
    //   RKG_VID_ENGINE_COUNT，整段保持 0
    EncNode = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC0);
    Ve1Eng = RKG_VID_ENGINE_COUNT;
    Ve1Node = RKG_VID_NODE_3D;
    if (EncNode != RKG_VID_NODE_3D) {
      Ve1Node = EncNode;
      Ve1Eng = RkgEscVidSecondEngine(RkgVidNodeEngines(Tab, EncNode), RKG_VID_ENGINE_VENC0);
    }
    if (Ve1Eng < RKG_VID_ENGINE_COUNT) {
      Out->Ve1Submit = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidSubmit);
      Out->Ve1Ok = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidSubmitOk);
      Out->Ve1Start = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidJobStart);
      Out->Ve1Done = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidJobDone);
      Out->Ve1Fail = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidJobFail);
      Out->Ve1Timeout = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidTimeout);
      Out->Ve1Reset = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidRecover);
      Sum = 0u;
      for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
        Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidReject[I]);
      }
      Out->Ve1Reject = RkgpuVidStateSat32(Sum);
      Out->Ve1Fault = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidPfReported));
      Out->Ve1Last = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidLastStatus);
      Out->Ve1Node = Ve1Node;                        // 与主引擎（编码核 0）的节点序相同
      Out->Ve1InflightMax = RkgEscVidU32(&Dev->Vid.Eng[Ve1Eng].VidInflightMax);
    }
    // 节点 1 的两核调度计数：节点 1 是两引擎节点（引擎集合有两位）时才写；单引擎节点没有上报表，四项保持 0
    if (Vd1Node != RKG_VID_NODE_3D) {
      NodeSet = RkgVidNodeEngines(Tab, Vd1Node);
      if ((NodeSet & (NodeSet - 1u)) != 0u) {
        M = &Dev->Vid.McNode[Vd1Node];
        Out->DecMcNodeInflightMax = M->Cnt.NodeInflightMax;
        Out->DecMcPairStart = M->Cnt.PairStart;
        Out->DecMcOrderHeld = M->Cnt.OrderHeld;
        Out->DecMcOrderHeldMax = M->Cnt.OrderHeldMax;
      }
    }
    // 编码节点的两核调度计数：判据与节点 1 相同，编码核 1 接入之前四项保持 0
    if (EncNode != RKG_VID_NODE_3D) {
      NodeSet = RkgVidNodeEngines(Tab, EncNode);
      if ((NodeSet & (NodeSet - 1u)) != 0u) {
        M = &Dev->Vid.McNode[EncNode];
        Out->EncMcNodeInflightMax = M->Cnt.NodeInflightMax;
        Out->EncMcPairStart = M->Cnt.PairStart;
        Out->EncMcOrderHeld = M->Cnt.OrderHeld;
        Out->EncMcOrderHeldMax = M->Cnt.OrderHeldMax;
      }
    }
  }
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V7) {
    // 运行时电源段（版本 7）：开关、组件数、电源管理状态与空闲时长，其后每个组件一段。取数在 video_rtpm.c 的
    //   RkgVidRtpmStateFill 里于运行时电源的自旋锁下拷贝（本函数只搬运，不再读 GPU_VIDEO 的字段）；没有的组件
    //   整段为 0。视频开关 VideoRtpm 为 0 时四项为 0；段 0 在开关 GpuRtpm 不为 0 时取整个 GPU 运行时电源的读数
    //   （不取锁），其余段为 0
    RkgVidRtpmStateFill(Dev, &Snap);
    Out->RtpmMode = Snap.Mode;
    Out->RtpmComps = Snap.Comps;
    Out->RtpmPmState = Snap.PmState;
    Out->RtpmIdleMs = Snap.IdleMs;
    for (I = 0; I < (uint32_t)RKGPU_VIDEO_STATE_RTPM_COMPS; I++) {
      Out->RtpmSeg[I].Node = Snap.Seg[I].Node;
      Out->RtpmSeg[I].FState = Snap.Seg[I].FState;
      Out->RtpmSeg[I].ToF1 = Snap.Seg[I].ToF1;
      Out->RtpmSeg[I].ToF0 = Snap.Seg[I].ToF0;
      Out->RtpmSeg[I].Refused = Snap.Seg[I].Refused;
      Out->RtpmSeg[I].ArrivedInF1 = Snap.Seg[I].ArrivedInF1;
      Out->RtpmSeg[I].Fail = Snap.Seg[I].Fail;
      Out->RtpmSeg[I].LastDownUs = Snap.Seg[I].LastDownUs;
      Out->RtpmSeg[I].LastUpUs = Snap.Seg[I].LastUpUs;
      Out->RtpmSeg[I].MaxUpUs = Snap.Seg[I].MaxUpUs;
    }
  }
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V8) {
    // VEPU121 四核的四段（版本 8）：段号按核号，核 n 的引擎号是 RKG_VID_ENGINE_JPEGE0 + n（连续编号，共享头的
    //   静态断言核过）；每段 12 个 uint32 平铺，四段从 Jpe0Submit 起（偏移有静态断言）。填法与 VDPU121、rkjpegd
    //   两段相同：十项计数原样搬，校验拒绝与页错误按 64 位求和再饱和到 32 位，节点序取节点表（没有为它报节点
    //   时 0），在途最大值原样搬。核没有运行过时计数与在途最大值本来就是 0、节点表里也没有它的节点，整段仍是 0；
    //   上电而没有作业时只有 Jpe<n>Node 非 0（gpudiag 据此打印 vepu121-<n> 一项）
    Tab = RkgVidNodeTableGet(Dev);
    for (N = 0u; N < 4u; N++) {
      EngIx = RKG_VID_ENGINE_JPEGE0 + N;
      Seg = &Out->Jpe0Submit + 12u * N;            // 段内下标：0～5 Submit..Timeout、6 Reset、7 Reject、8 Fault、
                                                   //   9 Last、10 Node、11 InflightMax（共享头 rk3588gpu_wddm.h 的字段序）
      Seg[0] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmit);
      Seg[1] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmitOk);
      Seg[2] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobStart);
      Seg[3] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobDone);
      Seg[4] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobFail);
      Seg[5] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidTimeout);
      Seg[6] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidRecover);
      Sum = 0u;
      for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
        Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidReject[I]);
      }
      Seg[7] = RkgpuVidStateSat32(Sum);
      Seg[8] = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidPfReported));
      Seg[9] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidLastStatus);
      Seg[10] = RkgVidJobNodeOfEngine(Tab, EngIx);
      Seg[11] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidInflightMax);
    }
  }
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V9) {
    // RGA3 两核的两段与节点段（版本 9）：段号按核号，核 n 的引擎号是 RKG_VID_ENGINE_RGA3_0 + n（连续编号）。
    //   Rg0 段照 VEPU121 四段（版本 8）的填法：每段 12 个 uint32 平铺（段内下标 0～5 Submit..Timeout、6 Reset、
    //   7 Reject、8 Fault、9 Last、10 Node、11 InflightMax，共享头 rk3588gpu_wddm.h 的字段序），十项计数原样搬，校验拒绝与页
    //   错误按 64 位求和再饱和到 32 位，节点序取节点表（没有为它报节点时 0），在途最大值原样搬。核 0 没有运行过时
    //   计数与在途最大值本来就是 0、节点表里也没有它的节点，整段仍是 0；上电而没有作业时只有 Rg0Node 非 0
    Tab = RkgVidNodeTableGet(Dev);
    RgNode = RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0);
    EngIx = RKG_VID_ENGINE_RGA3_0;
    Seg = &Out->Rg0Submit;
    Seg[0] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmit);
    Seg[1] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmitOk);
    Seg[2] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobStart);
    Seg[3] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobDone);
    Seg[4] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobFail);
    Seg[5] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidTimeout);
    Seg[6] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidRecover);
    Sum = 0u;
    for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
      Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidReject[I]);
    }
    Seg[7] = RkgpuVidStateSat32(Sum);
    Seg[8] = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidPfReported));
    Seg[9] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidLastStatus);
    Seg[10] = RgNode;
    Seg[11] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidInflightMax);
    // Rg1 段与 RgMc 段：判据与版本 6 的 vdec1 段、节点 1 段相同——主引擎（核 0）有节点且引擎集合里有核 1 的位
    //   （启动设备建表时核 1 在运行）时才写；核 1 不在集合里时 Rg1 段整段保持 0、Rg1Node 解出 0，RgMc 段四项保持 0
    if ((RgNode != RKG_VID_NODE_3D) &&
        ((RkgVidNodeEngines(Tab, RgNode) & (1u << RKG_VID_ENGINE_RGA3_1)) != 0u)) {
      EngIx = RKG_VID_ENGINE_RGA3_1;
      Seg = &Out->Rg1Submit;
      Seg[0] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmit);
      Seg[1] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmitOk);
      Seg[2] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobStart);
      Seg[3] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobDone);
      Seg[4] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobFail);
      Seg[5] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidTimeout);
      Seg[6] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidRecover);
      Sum = 0u;
      for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
        Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidReject[I]);
      }
      Seg[7] = RkgpuVidStateSat32(Sum);
      Seg[8] = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidPfReported));
      Seg[9] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidLastStatus);
      Seg[10] = RgNode;                            // 与主引擎（核 0）的节点序相同
      Seg[11] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidInflightMax);
    }
    if (RgNode != RKG_VID_NODE_3D) {
      NodeSet = RkgVidNodeEngines(Tab, RgNode);
      if ((NodeSet & (NodeSet - 1u)) != 0u) {
        M = &Dev->Vid.McNode[RgNode];
        Out->RgMcNodeInflightMax = M->Cnt.NodeInflightMax;
        Out->RgMcPairStart = M->Cnt.PairStart;
        Out->RgMcOrderHeld = M->Cnt.OrderHeld;
        Out->RgMcOrderHeldMax = M->Cnt.OrderHeldMax;
      }
    }
  }
  if (Bytes >= RKGPU_VIDEO_STATE_SIZE_V10) {
    // IEP2 段（版本 10）：填法与 VDPU121、rkjpegd 两段（版本 5）相同——十项计数原样搬，校验拒绝与页错误按 64 位
    //   求和再饱和到 32 位，节点序取节点表（没有为它报节点时 0），在途最大值原样搬。IEP2 没有运行过时计数与在途
    //   最大值本来就是 0、节点表里也没有它的节点，整段仍是 0；上电而没有作业时只有 IepNode 非 0（gpudiag 据此
    //   打印 iep2 一项）
    Tab = RkgVidNodeTableGet(Dev);
    EngIx = RKG_VID_ENGINE_IEP2;
    Seg = &Out->IepSubmit;
    Seg[0] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmit);
    Seg[1] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidSubmitOk);
    Seg[2] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobStart);
    Seg[3] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobDone);
    Seg[4] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidJobFail);
    Seg[5] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidTimeout);
    Seg[6] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidRecover);
    Sum = 0u;
    for (I = 0; I < RKG_VID_REJ_TOTAL; I++) {
      Sum += (uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidReject[I]);
    }
    Seg[7] = RkgpuVidStateSat32(Sum);
    Seg[8] = RkgpuVidStateSat32((uint64_t)RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidPfReported));
    Seg[9] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidLastStatus);
    Seg[10] = RkgVidJobNodeOfEngine(Tab, EngIx);
    Seg[11] = RkgEscVidU32(&Dev->Vid.Eng[EngIx].VidInflightMax);
  }
  // 来宾分级（共享头的 0xE08 来宾段）：调用方是虚拟机进程时只交头五项（Size、Version、Nodes、VideoEnable、Running），其余字段
  //   清 0——宿主各引擎的作业计数与节点序对来宾是信息外泄，来宾的能力查询也只读这五项。第一次遇到时写一行 I，
  //   之后只在 RkgEscVidStateGuestCalls 里累加，不再写（同一个原因只写第一次）。来宾位由分发层写进 Req
  //   （RkgEscVmAllowed 的出参），这里不自己再判。
  if (Req->CallerIsVm) {
    if (InterlockedIncrement(&RkgEscVidStateGuestCalls) == 1) {
      // 限制：Bytes 不大于头五项时 RkgpuVidStateGuestScrub 什么都不清，这一行改按“没有清零”写。两者用同一个条件，
      //   免得 Bytes - 20 下溢，把上溢出来的字节数写进日志
      if (Bytes > RKGPU_VIDEO_STATE_GUEST_KEEP) {
        GpuLog('I', "escape VIDEO_STATE (0x%x) from a VM process: the five head fields only (size %u, version %u); "
               "%u bytes zeroed from offset %u; process %p, pid %p", Req->EscapeCode, Bytes, Version,
               Bytes - RKGPU_VIDEO_STATE_GUEST_KEEP, RKGPU_VIDEO_STATE_GUEST_KEEP, PsGetCurrentProcess(),
               PsGetCurrentProcessId());
      } else {
        GpuLog('I', "escape VIDEO_STATE (0x%x) from a VM process: the five head fields only (size %u, version %u); "
               "nothing zeroed, the head fields are the whole output; process %p, pid %p", Req->EscapeCode, Bytes,
               Version, PsGetCurrentProcess(), PsGetCurrentProcessId());
      }
    }
    RkgpuVidStateGuestScrub(Out, Bytes);
  }
  *OutBytes = Bytes;
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5e4. WDDM 段 0xE0A VIDEO_ENC_RESULT、0xE0B VIDEO_DEC_RESULT 与 0xE0C VIDEO_IEP_RESULT：按用户序号查询编码、解码或 IEP2
//      上下文的一项结果（共享头 rk3588gpu_wddm.h）
//      公开级（码表属性 RKGPU_ESCF_GUEST）、必须传入 hContext；纯内存环形缓冲查找，不读写任何视频寄存器。PASSIVE_LEVEL。
//      三条入口共用定位链纯函数 RkgpuVidResultEscWhy 与定位辅助函数 RkgEscVideoResLocate：核对可选 hDevice 归属、
//      hContext 魔数与设备归属、视频上下文标志、单元类别（编码为单元 3/6，解码为单元 1/2/4/5，IEP2 为单元 8）与非 0
//      用户序号。
// =====================================================================================================================

#define RKG_VID_ENC_RES_R_DEV      (RKGPU_VENC_ESC_COUNT + 0u)   // 传入了 hDevice，但不是本适配器的设备
#define RKG_VID_ENC_RES_R_COUNT    (RKGPU_VENC_ESC_COUNT + 1u)

static volatile LONG mgVidEncResReasons[RKG_VID_ENC_RES_R_COUNT];  // 0xE0A 按原因的拒绝次数
static volatile LONG mgVidEncResMiss;                              // 0xE0A 环中未找到的次数
static volatile LONG mgVidDecResReasons[RKG_VID_ENC_RES_R_COUNT];  // 0xE0B 按原因的拒绝次数
static volatile LONG mgVidDecResMiss;                              // 0xE0B 环中未找到的次数
static volatile LONG mgVidIepResReasons[RKG_VID_ENC_RES_R_COUNT];  // 0xE0C 按原因的拒绝次数
static volatile LONG mgVidIepResMiss;                              // 0xE0C 环中未找到的次数

// 返回结果读返返回 Escape 拒绝原因的说明文本（PASSIVE_LEVEL）。Kind 是 RKG_VID_RES_KIND_*：拒绝行写出被拒的是哪一类上下文
static PCSTR
RkgEscVidResReasonText (_In_ ULONG Why, _In_ uint32_t Kind)
{
  switch (Why) {
  case RKGPU_VENC_ESC_CTX:   return "no hContext, bad handle, or the context belongs to another device";
  case RKGPU_VENC_ESC_VIDEO: return "not a video context";
  case RKGPU_VENC_ESC_UNIT:
    return (Kind == RKG_VID_RES_KIND_DEC) ? "not a decode (unit 1/2/4/5) context"
         : ((Kind == RKG_VID_RES_KIND_IEP2) ? "not an IEP2 (unit 8) context" : "not an encode (unit 3/6) context");
  case RKGPU_VENC_ESC_SEQ:   return "user sequence 0";
  case RKG_VID_ENC_RES_R_DEV:return "hDevice is not a device of this adapter";
  default:                   return "invalid parameter";
  }
}

// 公共定位与入参校验（PASSIVE_LEVEL）：通过时返返回 STATUS_SUCCESS 并输出 CtxOut、UnitOut、NodeOut；
//   拒绝时记录计数、在首次出现时输出日志、置 Req->Refused 并返返回 STATUS_INVALID_PARAMETER。
//   Kind 是 RKG_VID_RES_KIND_*：定位链按它选单元类别（编码、解码、IEP2），拒绝行也按它写。
static NTSTATUS
RkgEscVideoResLocate (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _Inout_ PRKG_REQ Req,
                      _In_ ULONG64 Seq, _In_ uint32_t Kind, _In_ PCSTR EscName, _In_ ULONG Code,
                      _Inout_updates_(RKG_VID_ENC_RES_R_COUNT) volatile LONG *Reasons,
                      _Outptr_result_maybenull_ PRKG_CONTEXT *CtxOut, _Out_ uint32_t *UnitOut, _Out_ uint32_t *NodeOut)
{
  PRKG_DEVICE  D = Req->Device;
  PRKG_CONTEXT C = (PRKG_CONTEXT)pEscape->hContext;
  uint32_t     Unit = 0u;
  uint32_t     Node = 0u;
  uint32_t     CtxOk;
  ULONG        Why;
  LONG         Nth;

  *CtxOut = NULL;
  *UnitOut = 0u;
  *NodeOut = 0u;
  if ((pEscape->hDevice != NULL) && (D == NULL)) {
    Req->Refused = TRUE;
    Nth = InterlockedIncrement(&Reasons[RKG_VID_ENC_RES_R_DEV]);
    if (Nth == 1) {
      GpuLog('W', "escape %s (0x%03x) refused: reason %s; device %p on adapter %p, hContext %p, seq %llu "
             "-> 0x%08x", EscName, Code, RkgEscVidResReasonText(RKG_VID_ENC_RES_R_DEV, Kind), pEscape->hDevice,
             Dev, pEscape->hContext, Seq, (ULONG)STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  CtxOk = ((C != NULL) && (C->Magic == RKG_CONTEXT_MAGIC) && (C->Dev == Dev) &&
           ((D == NULL) || (C->Device == D))) ? 1u : 0u;
  if (CtxOk == 0u) {
    Why = RKGPU_VENC_ESC_CTX;
    goto Reject;
  }
  Node = C->NodeOrdinal;
  Unit = (uint32_t)RkgVidNodeUnit(RkgVidNodeTableGet(Dev), C->NodeOrdinal);
  Why = (Kind == RKG_VID_RES_KIND_DEC)
            ? RkgpuVdecResultEscWhy(CtxOk, (C->Video != FALSE) ? 1u : 0u, Unit, (uint64_t)Seq)
            : ((Kind == RKG_VID_RES_KIND_IEP2)
                   ? RkgpuViepResultEscWhy(CtxOk, (C->Video != FALSE) ? 1u : 0u, Unit, (uint64_t)Seq)
                   : RkgpuVencResultEscWhy(CtxOk, (C->Video != FALSE) ? 1u : 0u, Unit, (uint64_t)Seq));
  if (Why != RKGPU_VENC_ESC_OK) {
    goto Reject;
  }
  *CtxOut = C;
  *UnitOut = Unit;
  *NodeOut = Node;
  return STATUS_SUCCESS;

Reject:
  Req->Refused = TRUE;
  Nth = InterlockedIncrement(&Reasons[Why]);
  if (Nth == 1) {
    GpuLog('W', "escape %s (0x%03x) refused: reason %s; context %p device %p, hContext %p, seq %llu, "
           "node %u, unit %u -> 0x%08x", EscName, Code, RkgEscVidResReasonText(Why, Kind), C, D,
           pEscape->hContext, Seq, Node, Unit, (ULONG)STATUS_INVALID_PARAMETER);
  }
  return STATUS_INVALID_PARAMETER;
}

static NTSTATUS
RkgEscVideoEncResult (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _Inout_ PRKG_REQ Req,
                      _Out_ PULONG OutBytes)
{
  const rkgpu_esc_video_enc_result_in *In = (const rkgpu_esc_video_enc_result_in *)Req->In;
  PUCHAR                               Out = (PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET;
  uint32_t                             Cap = Req->Size - RKGPU_ESC_ARGS_OFFSET;   // 出参容量：分发层已核过 >= 64
  PRKG_CONTEXT                         C = NULL;
  ULONG64                              Seq = (ULONG64)In->seq;
  uint32_t                             Unit = 0u;
  uint32_t                             Node = 0u;
  NTSTATUS                             St;
  LONG                                 Nth;

  *OutBytes = 0;
  St = RkgEscVideoResLocate(Dev, pEscape, Req, Seq, RKG_VID_RES_KIND_ENC, "video_enc_result",
                            RKGPU_ESC_VIDEO_ENC_RESULT, mgVidEncResReasons, &C, &Unit, &Node);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  /* 先取到栈上：环里的项是版本 3 的 96 字节，而调用方的出参可能只有 64 字节（按版本 2 取结果的旧调用方），
     不能直接写进 Req->Buffer */
  {
    rkgpu_video_enc_result Item;

    RtlZeroMemory(&Item, sizeof(Item));
    if (RkgVidEncResGet(Dev, C, Seq, &Item) == 0u) {
      Req->Refused = TRUE;
      Nth = InterlockedIncrement(&mgVidEncResMiss);
      if (Nth == 1) {
        GpuLog('W', "escape video_enc_result (0xe0a): seq %llu is not in the result ring of context %p (unit %u, node %u): "
               "the ring holds only the last %u encoded jobs of that context -> 0x%08x; the same reason is only counted "
               "after this", Seq, C, Unit, Node, (ULONG)RKGPU_VENC_RESULT_RING, (ULONG)STATUS_NOT_FOUND);
      }
      return STATUS_NOT_FOUND;
    }
    *OutBytes = RkgpuVencResultEscOut(Out, Cap, &Item);
  }
  return STATUS_SUCCESS;
}

static NTSTATUS
RkgEscVideoDecResult (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _Inout_ PRKG_REQ Req,
                      _Out_ PULONG OutBytes)
{
  const rkgpu_esc_video_dec_result_in *In = (const rkgpu_esc_video_dec_result_in *)Req->In;
  rkgpu_video_dec_result              *Out = (rkgpu_video_dec_result *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  PRKG_CONTEXT                         C = NULL;
  ULONG64                              Seq = (ULONG64)In->seq;
  uint32_t                             Unit = 0u;
  uint32_t                             Node = 0u;
  NTSTATUS                             St;
  LONG                                 Nth;

  *OutBytes = 0;
  St = RkgEscVideoResLocate(Dev, pEscape, Req, Seq, RKG_VID_RES_KIND_DEC, "video_dec_result",
                            RKGPU_ESC_VIDEO_DEC_RESULT, mgVidDecResReasons, &C, &Unit, &Node);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Size = (uint32_t)sizeof(*Out);
  Out->Version = RKGPU_VIDEO_DEC_RESULT_VERSION;
  Out->UserSeq = (uint64_t)Seq;
  if (RkgVidDecResGet(Dev, C, Seq, Out) == 0u) {
    Req->Refused = TRUE;
    Nth = InterlockedIncrement(&mgVidDecResMiss);
    if (Nth == 1) {
      GpuLog('W', "escape video_dec_result (0xe0b): seq %llu is not in the result ring of context %p (unit %u, node %u): "
             "the ring holds only the last %u decoded jobs with user sequences of that context -> 0x%08x; the same "
             "reason is only counted after this", Seq, C, Unit, Node, (ULONG)RKGPU_VDEC_RESULT_RING,
             (ULONG)STATUS_NOT_FOUND);
    }
    return STATUS_NOT_FOUND;
  }
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// IEP2 结果查询（VIDEO_IEP_RESULT）：按 IEP2 上下文与用户序号取一项检测结果（共享头 rk3588gpu_wddm.h）。入参复用编码结果查询的 16 字节结构
//   （用户序号与保留字），出参 264 字节 rkgpu_video_iep_result。定位链与拒绝写法同 0xE0A，单元类别是单元 8：
//   其它单元的上下文按 RKGPU_VENC_ESC_UNIT 拒绝并写原因。环里没有该序号时返返回 STATUS_NOT_FOUND 并写一次原因。
static NTSTATUS
RkgEscVideoIepResult (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _Inout_ PRKG_REQ Req,
                      _Out_ PULONG OutBytes)
{
  const rkgpu_esc_video_enc_result_in *In = (const rkgpu_esc_video_enc_result_in *)Req->In;
  rkgpu_video_iep_result              *Out = (rkgpu_video_iep_result *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  PRKG_CONTEXT                         C = NULL;
  ULONG64                              Seq = (ULONG64)In->seq;
  uint32_t                             Unit = 0u;
  uint32_t                             Node = 0u;
  NTSTATUS                             St;
  LONG                                 Nth;

  *OutBytes = 0;
  St = RkgEscVideoResLocate(Dev, pEscape, Req, Seq, RKG_VID_RES_KIND_IEP2, "video_iep_result",
                            RKGPU_ESC_VIDEO_IEP_RESULT, mgVidIepResReasons, &C, &Unit, &Node);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (RkgVidIepResGet(Dev, C, Seq, Out) == 0u) {
    Req->Refused = TRUE;
    Nth = InterlockedIncrement(&mgVidIepResMiss);
    if (Nth == 1) {
      GpuLog('W', "escape video_iep_result (0xe0c): seq %llu is not in the result ring of context %p (unit %u, node %u): "
             "the ring holds only the last %u IEP2 jobs with user sequences of that context -> 0x%08x; the same reason "
             "is only counted after this", Seq, C, Unit, Node, (ULONG)RKGPU_VIEP_RESULT_RING, (ULONG)STATUS_NOT_FOUND);
    }
    return STATUS_NOT_FOUND;
  }
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 0xE0D DISP_RESET：做一次显示引擎复位。本体在 dispout_resume.c 的 RkgDispEngineReset，判定次序与步骤表在 dispout_calc.c
// 的纯函数 RkgDispCalcEngineResetPlan。入参无；出参 rkgpu_esc_disp_reset_out。操作类：信封 status 恒为成功，复位的成败在
// Result.Status 与 Result.Step。开关 PowerCycleTest 与 0x814 同一个判定：不是 1 时不访问硬件，原因写日志（同一原因只写
// 第一次，之后计数）。Result.ElapsedUs 量的是从进这个处理函数到写完出参的时间，两个出口都写。
// =====================================================================================================================

_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgEscDispReset (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_esc_disp_reset_out *Out;
  RKG_DISP_RST_RESULT       Res;
  uint64_t                  T0 = GpuNowUs();
  uint32_t                  I;
  NTSTATUS                  St;

  *OutBytes = 0;
  St = GpuGetOut(Req, sizeof(*Out), (PVOID *)&Out);
  if (!NT_SUCCESS(St)) {
    return St;                          // 缓冲不够：一个字节都不写，信封 status 回这个错误
  }
  RtlZeroMemory(Out, sizeof(*Out));
  RtlZeroMemory(&Res, sizeof(Res));
  Out->Version = RKGPU_ESC_DISP_RESET_VERSION;
  if (RkgDispCalcResumeTestAccept(Dev->PowerCycleTest) == 0u) {
    if (InterlockedIncrement(&RkgEscDispResetRefusals) == 1) {
      GpuLog('W', "escape DISP_RESET refused: PowerCycleTest %lu (service key Parameters\\PowerCycleTest; 1 = accept "
             "escape 0xE0D, 0 = refuse it); this reason is logged once, later refusals are counted", Dev->PowerCycleTest);
    }
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RKGPU_ESC_DISP_RESET_STEP_REFUSED;
    Out->Code = RKGPU_ESC_DISP_RESET_CODE_NONE;     // 没有走判定（开关拒绝）
    Out->Result.ElapsedUs = GpuNowUs() - T0;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  (VOID)RkgDispEngineReset(Dev, RKG_DISP_RST_SRC_TEST, 0u, &Res);
  Out->Result.Status = (int32_t)Res.Status;
  Out->Result.Step = (Res.Status == RKG_DISP_RST_STATUS_OK) ? RKGPU_ESC_DISP_RESET_STEP_DONE
                     : ((Res.StepsRun == 0u) ? RKGPU_ESC_DISP_RESET_STEP_REFUSED : RKGPU_ESC_DISP_RESET_STEP_FAILED);
  Out->Seq = Res.Seq;
  Out->Code = Res.Code;
  Out->StepsRun = Res.StepsRun;
  Out->FailedStep = Res.FailedStep;
  Out->LitBefore = Res.LitBefore;
  Out->LitAfter = Res.LitAfter;
  Out->RegChangedMask = Res.RegChangedMask;
  for (I = 0u; I < 5u; I++) {
    Out->RegBefore[I] = Res.RegBefore[I];
    Out->RegAfter[I] = Res.RegAfter[I];
  }
  for (I = 0u; I < 9u; I++) {
    Out->StepUs[I] = Res.StepUs[I];
  }
  Out->Result.ElapsedUs = GpuNowUs() - T0;
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5e5. WDDM 段 0xE09 DISP_CTM：按预设造 3×4 结构，经类型 4 的按目标入口装表并读回。
//      管理级 + Level 2（同 0x814 的 DIAG2）；ColorTransform 为 1 时才受理，否则返返回 STATUS_NOT_SUPPORTED 并写原因。
//      入参 8 字节 rkgpu_esc_disp_ctm_in（目标号、预设号）；出参 rkgpu_esc_disp_ctm_out。
//      预设 0 = 恒等并关表，1 = 通道轮换，2 = 全通道 × 0.5，三个都是恒等 1D 表；预设 3 = 通道轮换 + 1D 表 R、G 恒等、
//      B 恒为 0，专给"3D 表与 1D Gamma 表谁先作用"（A15.2）的判据用：两者不可交换，青色底在两种次序下一红一黄。PASSIVE。
// =====================================================================================================================

// 预设 3 的两个小件：Q16 → IEEE 754 单精度位型（与 driver/dispout_calc.c 的 RkgDispCalcQ16ToFloatBits 同一算法，
// 那边是 static），以及"通道轮换 + 1D 表 R、G 恒等、B 恒为 0"的类型 4 结构。Q16 的小数部分最多 16 位，小于 1 的值在
// 单精度的 24 位有效数里可以精确表示。
// 预设 3 为什么只在本文件：它是 A15.2 的判据预设（3D 表与 1D Gamma 表谁先作用），要的两张表在数学上不可交换——
// 整屏青色 0x00FFFF 在 1D 表在前时得大红 FF 00 00、3D 表在前时得明黄 FF FF 00，表值只取 0 与 1，不受网格插值与 1D 表
// 量化影响，在场的人一眼能分开。构造留在这里而不并进 RkgDispCalcCtmPreset：那个纯函数的契约与单测（hosttest_ctm 的
// ctm preset 组）只认 0～2、其余返回 0。
static uint32_t
RkgEscCtmBits (
  _In_ uint32_t Q16)
{
  uint32_t E = 0u;
  uint32_t Sig;

  if (Q16 == 0u) {
    return 0u;
  }
  while ((Q16 >> (E + 1u)) != 0u) {
    E++;
  }
  Sig = Q16 << (23u - E);
  return ((E + 111u) << 23) | (Sig & 0x7FFFFFu);
}

// 写一份预设 3 的类型 4 结构（49 204 字节）：ColorMatrix3x4 取 R←G、G←B、B←R，ScalarMultiplier = 1.0，
// LookupTable1D 的第 I 项 R、G 两项取 x（x = I / 4095，Q16 四舍五入），B 项取 0。写成别的返回 0、不写。
static uint32_t
RkgEscCtmPresetOrder (
  _Out_ void *Data)
{
  uint32_t *Words = (uint32_t *)Data;
  uint32_t  I;

  if (Data == NULL) {
    return 0u;
  }
  RtlZeroMemory(Data, RKG_DISP_CTM_SIZE_3X4);
  Words[1] = 0x3F800000u;                            // R ← G
  Words[6] = 0x3F800000u;                            // G ← B
  Words[8] = 0x3F800000u;                            // B ← R
  Words[RKG_DISP_CTM_SCALAR_WORD] = 0x3F800000u;     // ScalarMultiplier = 1.0
  for (I = 0u; I < RKG_DISP_CTM_LUT1D_IN; I++) {
    uint32_t Bits = RkgEscCtmBits((uint32_t)(((uint64_t)I * 65536u + 2047u) / 4095u));

    Words[RKG_DISP_CTM_LUT1D_WORD + I * 3u + 0u] = Bits;
    Words[RKG_DISP_CTM_LUT1D_WORD + I * 3u + 1u] = Bits;
    Words[RKG_DISP_CTM_LUT1D_WORD + I * 3u + 2u] = 0u;    // B 恒为 0
  }
  return 1u;
}

// 两类拒绝（开关不是 1、目标号或预设号越界）经 RkgEscRefuse 各写一次原因，之后只计数。
// 拒绝时不出参：Out 一个字节都不写，*OutBytes 保持 0。

static NTSTATUS
RkgEscDispCtm (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_esc_disp_ctm_in   In = *(const rkgpu_esc_disp_ctm_in *)Req->In;   // 分发层拷好的入参副本
  rkgpu_esc_disp_ctm_out *Out;
  PRKG_DISP               Disp;
  void                   *Buf;
  NTSTATUS                St;
  uint32_t                CtmRc = RKG_DISP_CTM_BAD_ARG;
  uint32_t                Ctrl = 0u;
  uint32_t                On = 0u;
  uint32_t                Want;
  uint32_t                Built;

  *OutBytes = 0;
  Out = (rkgpu_esc_disp_ctm_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  Disp = Dev->Disp;
  if (Disp == NULL) {
    RtlZeroMemory(Out, sizeof(*Out));
    Out->size = sizeof(*Out);
    Out->target = In.target;
    Out->preset = In.preset;
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER + 2u, Req->EscapeCode, NULL, "no display context (Dev->Disp is NULL), target %lu "
                       "preset %lu reported not-ready", In.target, In.preset);
    Out->status = (int32_t)STATUS_DEVICE_NOT_READY;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  if (Disp->Ctm.Enable != 1u) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER, Req->EscapeCode, NULL, "ColorTransform is %lu, not 1; target %lu preset %lu, "
                       "nothing written", Disp->Ctm.Enable, In.target, In.preset);
    return STATUS_NOT_SUPPORTED;
  }
  if (RkgDispCalcTgtIsHdmiPort((uint32_t)In.target) == 0u || In.preset > 3u) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER + 1u, Req->EscapeCode, NULL, "target %lu (0..%u) preset %lu (0..3), nothing written",
                       In.target, RKG_DISP_PORT_COUNT - 1u, In.preset);
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->size = sizeof(*Out);
  Out->target = In.target;
  Out->preset = In.preset;
  Buf = ExAllocatePool2(POOL_FLAG_NON_PAGED, RKG_DISP_CTM_SIZE_3X4, RKG_DISP_POOL_TAG);
  if (Buf == NULL) {
    GpuLog('W', "escape disp_ctm: no pool for the %u-byte 3x4 structure, target %lu preset %lu",
           RKG_DISP_CTM_SIZE_3X4, In.target, In.preset);
    Out->status = (int32_t)STATUS_INSUFFICIENT_RESOURCES;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  Built = (In.preset == 3u) ? RkgEscCtmPresetOrder(Buf) : RkgDispCalcCtmPreset(In.preset, Buf);
  if (Built == 0u) {
    ExFreePoolWithTag(Buf, RKG_DISP_POOL_TAG);
    GpuLog('W', "escape disp_ctm: preset %lu could not be built, target %lu", In.preset, In.target);
    Out->status = (int32_t)STATUS_INVALID_PARAMETER;
    *OutBytes = sizeof(*Out);
    return STATUS_SUCCESS;
  }
  St = RkgDispTargetGamma(Disp, In.target, RKG_DISP_RAMP_TYPE_MATRIX_3X4, RKG_DISP_CTM_SIZE_3X4, Buf);
  ExFreePoolWithTag(Buf, RKG_DISP_POOL_TAG);
  Out->status = (int32_t)St;
  Out->port = In.target;
  Out->vp = RkgDispPortHw[In.target].Vp;
  RkgDispColorCtmReadback(Disp, In.target, &CtmRc, &Ctrl, &On);
  Out->ctm_result = CtmRc;
  Out->ctrl = Ctrl;
  Out->table_on = On;
  Want = (In.preset == 0u) ? 0u : 1u;
  Out->readback = (On == Want) ? 1u : 0u;
  *OutBytes = sizeof(*Out);
  return STATUS_SUCCESS;
}

// 5f. 虚拟机进程的 Escape 放行（escape-policy）
//     调用方是虚拟机进程（hDevice 所属进程或 hKmdProcessHandle 所属进程带虚拟机进程标志，或 Flags.VirtualMachineData
//     置位——判定在 vmpolicy.h 的 RkgPvEscCallerIsVm）时，只放行码表里带 RKGPU_ESCF_GUEST 的码（用户态驱动实际会发的
//     七个，码表见 rk3588gpu_wddm.h），其余拒绝：DDI 返回成功、信封 status = STATUS_ACCESS_DENIED，与现有管理级拒绝
//     同回法。拒绝原因经 RkgEscRefuse 写（同一步骤与码只写第一次，之后只计数）。三处不经这里：管理级码已被上面的
//     管理员位拒绝（虚拟机进程的管理员位恒 0，ddi.c 的 RkgPvAdminGranted）；EOPNOTSUPP 号段在码表层对所有人回
//     STATUS_NOT_SUPPORTED；码表外的码在查表层返返回 STATUS_INVALID_DEVICE_REQUEST。非虚拟机进程不进这一段。
// =====================================================================================================================

// 调用方的两个进程对象（5f 与 5g 的 RkgEscSecureKnownEscape 同用）：P = hDevice 所属的进程对象（hDevice 不是本适配器的
// 设备时 NULL——KMT 路径 D3DKMTEscape 直发就取不到），Q = hKmdProcessHandle 所属的进程对象。设备经 ddi.c 的
// RkgDeviceLookup 认（只在 DevList 里比对指针），进程经 magic 复核；都不加引用：调用人持 hDevice、系统持进程，
// DestroyProcess 抽不走。
static VOID
RkgEscVmProcs (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _Out_ PRKG_PROCESS *P, _Out_ PRKG_PROCESS *Q)
{
  PRKG_DEVICE D = RkgDeviceLookup(Dev, pEscape->hDevice);

  *P = (D != NULL) ? RkgProcessFromHandle(D->hKmdProcess) : NULL;
  *Q = (pEscape->hKmdProcessHandle != NULL) ? RkgProcessFromHandle(pEscape->hKmdProcessHandle) : NULL;
}

// 调用方是否属于安全虚拟机：安全位来自 SetVirtualMachineData 写下的虚拟机记录。来宾进程经共用入口
// RkgProcessVmRecord（经来宾的 VmWorker 读工作者对象的记录）；工作者进程自己的记录经 RkgProcessVmOwnRecord 读
// 本对象。依次看 P 与 Q，任何一处判出安全位 1 就返回 TRUE 并给出 GUID；都判不出或安全位 0 返回 FALSE，按非安全虚拟机处理。
static BOOLEAN
RkgEscCallerSecure (_In_opt_ PRKG_PROCESS P, _In_opt_ PRKG_PROCESS Q, _Out_ GUID *Guid)
{
  ULONG Secure;

  if (RkgProcessVmRecord(P, Guid, &Secure) && Secure != 0) {
    return TRUE;
  }
  if (RkgProcessVmOwnRecord(P, Guid, &Secure) && Secure != 0) {
    return TRUE;
  }
  if (RkgProcessVmRecord(Q, Guid, &Secure) && Secure != 0) {
    return TRUE;
  }
  return RkgProcessVmOwnRecord(Q, Guid, &Secure) && Secure != 0;
}

// 调用方是不是虚拟机进程（5f 与管理员复核共用，只算不写日志）：hDevice 所属进程或 hKmdProcessHandle 所属进程带虚拟机
// 进程标志，或 Flags.VirtualMachineData 置位（判定在 vmpolicy.h 的 RkgPvEscCallerIsVm）。分发层在权限一节算一次，
// 写进 Req->CallerIsVm 交给处理函数（0xE08 按它只交头五项），管理级码的复核也用它。PASSIVE。
static BOOLEAN
RkgEscCallerIsVm (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape)
{
  PRKG_PROCESS P;
  PRKG_PROCESS Q;
  uint32_t     DevVm;
  uint32_t     KmdVm;

  RkgEscVmProcs(Dev, pEscape, &P, &Q);
  DevVm = (P != NULL && RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess) != 0u) ? 1u : 0u;
  KmdVm = (Q != NULL && RkgPvProcessClass(Q->VmProcess, Q->VmWorkerProcess) != 0u) ? 1u : 0u;
  return (RkgPvEscCallerIsVm(DevVm, KmdVm, pEscape->Flags.Value) != 0) ? TRUE : FALSE;
}

// 返回 TRUE = 放行（非虚拟机进程原样走，或码带 RKGPU_ESCF_GUEST）；返回 FALSE = 虚拟机进程发了不允许的码，调用方按
// 管理级拒绝的回法收尾。拒绝行写码、码名、进程对象、进程名、所属虚拟机 GUID（取不到写 vm unknown）与 Flags.Value，
// RkgEscRefuse 另加设备与 PID。PASSIVE。
// CallerIsVm 是分发层用 RkgEscCallerIsVm 算过的来宾位，这里不重算（重算要重取两个进程对象，还可能得出不同的结论）。
static BOOLEAN
RkgEscVmAllowed (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape, _In_ const RKG_ESC_INFO *Info,
                 _In_ BOOLEAN CallerIsVm)
{
  PRKG_PROCESS   P;
  PRKG_PROCESS   Q;
  UNICODE_STRING N;
  GUID           G;
  ULONG          Secure;

  if (!CallerIsVm) {
    return TRUE;
  }
  RkgEscVmProcs(Dev, pEscape, &P, &Q);
  // hDevice 无效时（KMT 路径 D3DKMTEscape 直发）退回 hKmdProcessHandle 所属的进程对象记日志：Q 只参与上面的判定，
  // 日志从此跟着 P。两个都取不到时仍是 NULL，写 (none) 与 vm unknown。
  if (P == NULL) {
    P = Q;
  }

  // 安全虚拟机：调用方属于安全虚拟机时，不带 DriverKnownEscape 的码一律拒绝。带 DriverKnownEscape 的私有数据不是本驱动
  // 的信封，已在 RkgDxgkEscape 的信封校验之前被 RkgEscSecureKnownEscape 收走，到不了这里。
  if (RkgPvEscSecureAction(RkgEscCallerSecure(P, Q, &G) ? 1u : 0u,
                           (pEscape->Flags.DriverKnownEscape != 0) ? 1u : 0u) == 1u) {
    RkgProcessVmName(P, &N);
    (VOID)RkgEscRefuse(RKG_ESC_STEP_VMSECURE, Info->Code, pEscape->hDevice, "secure VM may only send DriverKnownEscape "
                       "escapes (process %p, name %wZ, vm " RKG_GUID_FMT ", flags 0x%x)", P, &N, RKG_GUID_ARGS(G),
                       pEscape->Flags.Value);
    return FALSE;
  }

  if (RkgPvEscGuestAllowed(Info->Flags) != 0) {
    return TRUE;
  }
  RkgProcessVmName(P, &N);
  if (P != NULL && RkgProcessVmRecord(P, &G, &Secure)) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_VMGUEST, Info->Code, pEscape->hDevice, "VM process may only send codes marked for guests "
                       "(code flags 0x%x; process %p, name %wZ, vm " RKG_GUID_FMT ", flags 0x%x)", Info->Flags, P, &N,
                       RKG_GUID_ARGS(G), pEscape->Flags.Value);
  } else {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_VMGUEST, Info->Code, pEscape->hDevice, "VM process may only send codes marked for guests "
                       "(code flags 0x%x; process %p, name %wZ, vm unknown, flags 0x%x)", Info->Flags, P, &N,
                       pEscape->Flags.Value);
  }
  return FALSE;
}

// =====================================================================================================================
// 5g. 安全虚拟机带 DriverKnownEscape 的 Escape
//     系统要求安全虚拟机的驱动只放行带 DriverKnownEscape 的 Escape；这类 Escape 的私有数据是系统定义的结构，
//     开头是 D3DDDI_DRIVERESCAPETYPE（四种），不是本驱动的 rkgpu_esc_hdr 信封，所以必须在 RkgDxgkEscape 的信封
//     校验之前拦下分类。本项目的用户态驱动不发这类 Escape：mesa 的 gpu-win 分支搜不到
//     DriverKnownEscape 与 D3DDDI_DRIVERESCAPETYPE，kmod 与交帧登记发 Escape 时 Flags 都整块清零。
//     微软也只要求"只允许"，不要求实现其中某一种 [SDK: shared/d3dukmdt.h]。
//     结论：四种类型都返返回 STATUS_NOT_SUPPORTED，日志写类型与长度；非安全虚拟机与宿主返回 FALSE，照旧走信封校验。
//     安全虚拟机在本板搭不出来，这一段只有单元测试，未上板验证。
// =====================================================================================================================

// "同一个原因只写第一次"：这类 Escape 不进码表、没有码，原因只有一种（DriverKnownEscape 本驱动不实现），
// 一位一计数。计数只进日志，不进 RKG_DIAG（同 5f 的口径）。
static volatile LONG RkgVmKeEscSeen;
static volatile LONG RkgVmKeEscTimes;

// 安全虚拟机带 DriverKnownEscape 的 Escape 怎么收尾。返回 TRUE = 已收走（调用方直接返返回 STATUS_NOT_SUPPORTED）；
// 返回 FALSE = 调用方不属于安全虚拟机，照旧走信封校验。类型 2（CPUEVENTUSAGE）不经过本函数：它由调用方在更前面分给
// RkgCpuEvUsageEscape（安全虚拟机发来的类型 2 也一样）。PASSIVE。
static BOOLEAN
RkgEscSecureKnownEscape (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_ESCAPE *pEscape)
{
  PRKG_PROCESS   P;
  PRKG_PROCESS   Q;
  UNICODE_STRING N;
  GUID           G;
  ULONG          Size;
  ULONG          Type = 0;
  ULONG          Old;
  LONG           Nth;
  BOOLEAN        HaveType;

  RkgEscVmProcs(Dev, pEscape, &P, &Q);
  if (RkgPvEscSecureAction(RkgEscCallerSecure(P, Q, &G) ? 1u : 0u,
                           (pEscape->Flags.DriverKnownEscape != 0) ? 1u : 0u) != 2u) {
    return FALSE;
  }

  // 分类：私有数据开头是 D3DDDI_DRIVERESCAPETYPE。四种与越界值同返返回 STATUS_NOT_SUPPORTED（本驱动一种都不
  // 实现）；私有数据比类型字段还短时写 type short，不猜类型。类型字段按字节拷，不假设对齐。
  Size = pEscape->PrivateDriverDataSize;
  HaveType = (RkgPvKnownEscHaveType(Size) != 0) ? TRUE : FALSE;
  if (HaveType) {
    RtlCopyMemory(&Type, pEscape->pPrivateDriverData, sizeof(Type));
  }
  Nth = InterlockedIncrement(&RkgVmKeEscTimes);
  Old = (ULONG)InterlockedOr(&RkgVmKeEscSeen, (LONG)RkgPvSeenBit(0));
  if (RkgPvFirstLog((int32_t)Old, 0u)) {
    RkgProcessVmName((P != NULL) ? P : Q, &N);
    if (HaveType && RkgPvKnownEscTypeKnown(Type) != 0) {
      GpuLog('W', "escape: DriverKnownEscape type %lu size %lu refused: secure VM may only send known escapes and "
             "this driver implements none (process %p, name %wZ, vm " RKG_GUID_FMT ", "
             "flags 0x%x); later refusals of this reason are only counted #%ld",
             Type, Size, (P != NULL) ? P : Q, &N, RKG_GUID_ARGS(G), pEscape->Flags.Value, Nth);
    } else {
      GpuLog('W', "escape: DriverKnownEscape %s %lu size %lu refused: secure VM may only send known escapes and "
             "this driver implements none (process %p, name %wZ, vm " RKG_GUID_FMT ", "
             "flags 0x%x); later refusals of this reason are only counted #%ld",
             HaveType ? "type out-of-range" : "type short", Type, Size, (P != NULL) ? P : Q, &N, RKG_GUID_ARGS(G),
             pEscape->Flags.Value, Nth);
    }
  }
  return TRUE;
}

// =====================================================================================================================
// 5h. 已知 Escape CPUEVENTUSAGE（类型 2）的分路
//     私有数据开头是 D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE，用法（用途码、长度、对象匹配与回码）见
//     docs/kmd/uapi/cpu-event/reference.md。它在信封校验与 5g 的安全虚拟机分类之前分流：系统说明页写这类 Escape 用来
//     告诉 KMD 这个 CPU 事件对象的预期用途，并写"已知 Escape 从安全虚拟机发来也交给宿主驱动"（原文见
//     docs/kmd/uapi/cpu-event/platform.md 的"说明页原文"）。类型 0、1、3 仍走 5g 或信封校验。
// =====================================================================================================================

// 私有数据是不是 CPUEVENTUSAGE：够读出开头类型字段且类型为 2。判断在 cpuev_calc.c（纯函数，主机单测同一份）。
static BOOLEAN
RkgEscIsCpuEvUsage (_In_ const DXGKARG_ESCAPE *pEscape)
{
  ULONG Type = 0;

  if (RkgPvKnownEscHaveType(pEscape->PrivateDriverDataSize) == 0) {
    return FALSE;
  }
  RtlCopyMemory(&Type, pEscape->pPrivateDriverData, sizeof(Type));
  return (RkgCpuEvUsageTypeIs(pEscape->PrivateDriverDataSize, Type) != 0) ? TRUE : FALSE;
}

// =====================================================================================================================
// 6. DDI 入口
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_ESCAPE（PASSIVE；pPrivateDriverData 是 dxgkrnl 复制好的内核缓冲，in/out 同一块）。
 * 分发层按码表做全部公共的事：信封 → 查码表 → EOPNOTSUPP 号段 → 入出参大小 → 权限（hDevice、管理员位与调用线程的
 * 有效令牌、虚拟机进程、0x811/0x812 的开关，见 escape_calc.h 的 RkgEscAdmit）→ Level 2 → 虚拟机放行 → 引擎上下文 →
 * 入参副本 → 分发 → status/args_size 回写。每个拒绝出口都经 RkgEscRefuse 写原因（同一步骤与码只写第一次）。
 * 信封合法一律返返回 STATUS_SUCCESS，结果在 status。 */
NTSTATUS APIENTRY RkgDxgkEscape(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_ESCAPE pEscape)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
  rkgpu_esc_hdr       *Hdr;
  const RKG_ESC_INFO  *Info;
  RKG_REQ              Req;
  ULONG64              InCopy[RKG_ESC_IN_COPY_MAX / sizeof(ULONG64)];
  ULONG                Size;
  ULONG                OutMin;
  ULONG                OutBytes = 0;
  PRKG_DEVICE          Device;
  BOOLEAN              IsAdmin;
  BOOLEAN              ThreadIsAdmin = FALSE;        // 调用线程的有效令牌是 elevated 管理员（只在管理级码上取）
  BOOLEAN              CallerIsVm = FALSE;           // 5f 算出的来宾位，写进 Req 交给处理函数
  RKG_ESC_ADMIT_IN     Admit;                        // 权限判定（escape_calc.h 的 RkgEscAdmit）
  ULONG                PhysState;                    // 0x811、0x812 这一次读到的 DiagPhysAccess 判定
  ULONG                PhysValue;                    // 同上，读到的数值（拒绝行按它写）
  BOOLEAN              Inplace;
  NTSTATUS             St;

  if (Dev == NULL || pEscape == NULL || pEscape->pPrivateDriverData == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_ESCAPE);

  // ---- 已知 Escape 的分路（私有数据是系统定义的结构，不是本驱动的信封，必须在信封校验之前）----
  // 类型 2（CPUEVENTUSAGE）走 CPU 事件的收口；安全虚拟机与非安全虚拟机都走这里（见 5h 一节）。
  if (pEscape->Flags.DriverKnownEscape && RkgEscIsCpuEvUsage(pEscape)) {
    return RkgCpuEvUsageEscape(Dev, RkgDeviceLookup(Dev, pEscape->hDevice), pEscape);
  }
  // 其余已知 Escape：安全虚拟机发来的返返回 STATUS_NOT_SUPPORTED（5g 一节）；非安全虚拟机与宿主返回 FALSE，照旧走信封校验。
  if (pEscape->Flags.DriverKnownEscape && RkgEscSecureKnownEscape(Dev, pEscape)) {
    return STATUS_NOT_SUPPORTED;
  }

  // ---- 信封硬校验：长度、对齐、上限、magic、abi、total_size、入 status ----
  Size = pEscape->PrivateDriverDataSize;
  if (Size < sizeof(rkgpu_esc_hdr) || Size > RKGPU_ESC_MAX_SIZE || (Size & 7u) != 0) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_SIZE, 0, pEscape->hDevice, "PrivateDriverDataSize %lu (need %u..%u, multiple of 8)", Size,
                       (ULONG)sizeof(rkgpu_esc_hdr), RKGPU_ESC_MAX_SIZE);
    return STATUS_INVALID_PARAMETER;
  }
  Hdr = (rkgpu_esc_hdr *)pEscape->pPrivateDriverData;
  if (Hdr->magic != RKGPU_ESC_MAGIC) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_MAGIC, 0, pEscape->hDevice, "magic %08x (want %08x), size %lu", Hdr->magic, RKGPU_ESC_MAGIC,
                       Size);
    return STATUS_INVALID_PARAMETER;
  }
  // 当前版（5）与上一版（4）都受理：ABI 5 只在 0xE01 尾部加了字段，其它码的版面一个没动。更老或未知的版本拒。
  if (RkgpuEscAbiVerdict(Hdr->abi) == RKGPU_ESC_ABI_UNKNOWN) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_ABI, Hdr->code, pEscape->hDevice, "abi %lu (accepted %u and %u)", Hdr->abi,
                       RKGPU_WDDM_ABI_VERSION, RKGPU_WDDM_ABI_VERSION - 1u);
    return STATUS_REVISION_MISMATCH;
  }
  if (Hdr->total_size != Size || Hdr->status != 0) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HDR, Hdr->code, pEscape->hDevice, "hdr total_size %lu (escape size %lu), hdr status %ld "
                       "(must be 0)", Hdr->total_size, Size, (LONG)Hdr->status);
    return STATUS_INVALID_PARAMETER;
  }
  InterlockedIncrement(&Dev->Diag.EscapeBySeg[RkgEscSegIndex(Hdr->code)]);

  // ---- 查码表：表里没有 = INVALID_DEVICE_REQUEST；有但 EOPNOTSUPP = DDI 成功 + 信封 status ----
  Info = RkgEscFind(Hdr->code);
  if (Info == NULL) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_UNKNOWN, Hdr->code, pEscape->hDevice, "code 0x%x is not in the code table", Hdr->code);
    return STATUS_INVALID_DEVICE_REQUEST;
  }
  if (Info->Flags & RKGPU_ESCF_EOPNOTSUPP) {
    Hdr->status = (int32_t)STATUS_NOT_SUPPORTED;     // 电源与固件生命周期只由 StartDevice/SetPowerState 驱动
    return STATUS_SUCCESS;
  }

  // ---- 入出参大小（不符 = 信封坏；0xE01 的最小出参按调用方版本：ABI 4 = 1048、ABI 5 = 1064）----
  Inplace = (Info->Flags & RKGPU_ESCF_INPLACE) ? TRUE : FALSE;
  OutMin = RkgpuEscOutMin(Hdr->code, Hdr->abi, Info->OutMin);
  if (Hdr->args_size != Info->InSize || (ULONG64)RKGPU_ESC_ARGS_OFFSET + Info->InSize > Size ||
      Size - RKGPU_ESC_ARGS_OFFSET < OutMin) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_ARGS, Hdr->code, pEscape->hDevice, "hdr args_size %lu (code table in-size %lu), buffer "
                       "body %lu (out minimum %lu after the 32-byte header; a reused buffer keeps the previous call's out "
                       "args_size)", Hdr->args_size, Info->InSize, (ULONG)(Size - RKGPU_ESC_ARGS_OFFSET), OutMin);
    return (Hdr->args_size == Info->InSize && Size - RKGPU_ESC_ARGS_OFFSET < OutMin) ? RkgEscOutShortStatus(Hdr->code) :
           STATUS_INVALID_PARAMETER;
  }
  if (Hdr->code == RKGPU_ESC_LOOPBACK) {
    const rkgpu_esc_loopback *Lb = (const rkgpu_esc_loopback *)((PUCHAR)Hdr + RKGPU_ESC_ARGS_OFFSET);
    if ((ULONG64)RKGPU_ESC_LOOPBACK_DATA_OFFSET + Lb->size > Size) {
      (VOID)RkgEscRefuse(RKG_ESC_STEP_ARGS, Hdr->code, pEscape->hDevice, "loopback payload size %lu beyond the buffer (%lu "
                         "bytes, payload at %u)", Lb->size, Size, RKGPU_ESC_LOOPBACK_DATA_OFFSET);
      return STATUS_INVALID_PARAMETER;
    }
  }

  // ---- 权限：hDevice 在本适配器的设备表里认一次（RkgDeviceLookup），结果交给处理函数（Req.Device），处理函数不再
  // 另核句柄。管理级码逐项复核：码要带的设备、建设备的进程是 elevated 管理员、调用线程的有效令牌是 elevated 管理员、
  // 不是虚拟机进程，0x811 与 0x812 另要开关 Parameters\DiagPhysAccess 为 REG_DWORD 1。判定在 escape_calc.h 的
  // RkgEscAdmit（与主机单测同一份），这里只取现场的事实、按判定写原因；每一格的码第一次写一行，之后只计数。 ----
  // 诊断开关在运行时生效：0x811、0x812 在判定之前重读一次（读一次注册表在诊断路径上可以接受），不必重启 GPU 设备；
  // 读到的结果放在本函数的局部量里，这一笔的放行与拒绝行都用它，不受并发 Escape 的影响。
  PhysState = Dev->DiagPhysAccess;
  PhysValue = Dev->DiagPhysValue;
  if (Hdr->code == RKGPU_ESC_READ_PHYS || Hdr->code == RKGPU_ESC_WRITE_PHYS) {
    GpuDiagPhysAccessRefresh(Dev, &PhysState, &PhysValue);
  }
  Device = RkgDeviceLookup(Dev, pEscape->hDevice);
  IsAdmin = (Device != NULL) ? Device->IsAdmin : FALSE;
  // 来宾判定只算一次：管理员复核与 5f 的放行用同一个结论（算的时候不写日志，拒绝原因仍分别在两处写）。
  CallerIsVm = RkgEscCallerIsVm(Dev, pEscape);
  // 现场令牌只在管理级码、且设备是 elevated 管理员建的设备时才取：其余情况的判定用不到它。
  if ((Info->Flags & RKGPU_ESCF_ADMIN) != 0 && IsAdmin) {
    ThreadIsAdmin = RkgCallerThreadIsElevatedAdmin();
  }
  RtlZeroMemory(&Admit, sizeof(Admit));
  Admit.Code = Hdr->code;
  Admit.Flags = Info->Flags;
  Admit.HasDevice = (Device != NULL) ? 1u : 0u;
  Admit.DeviceAdmin = IsAdmin ? 1u : 0u;
  Admit.ThreadAdmin = ThreadIsAdmin ? 1u : 0u;
  Admit.CallerVm = CallerIsVm ? 1u : 0u;
  Admit.PhysState = PhysState;
  switch (RkgEscAdmit(&Admit)) {
  case RKG_ESC_ADMIT_OK:
    break;
  case RKG_ESC_ADMIT_NO_DEVICE:
    (VOID)RkgEscRefuse(RKG_ESC_STEP_NODEVICE, Hdr->code, pEscape->hDevice, "%s code %s (flags 0x%x)",
                       (Info->Flags & RKGPU_ESCF_ADMIN) ? "admin-level" : "render-level",
                       (pEscape->hDevice == NULL) ? "without hDevice" :
                                                   "with an hDevice that is not a device of this adapter",
                       Info->Flags);
    Hdr->status = (int32_t)STATUS_ACCESS_DENIED;     // EACCES：渲染级/管理级码必须带本适配器的设备
    return STATUS_SUCCESS;
  case RKG_ESC_ADMIT_DEVICE_NOT_ADMIN:
    (VOID)RkgEscRefuse(RKG_ESC_STEP_ADMIN, Hdr->code, pEscape->hDevice, "device %p was not created by an elevated "
                       "administrator", pEscape->hDevice);
    Hdr->status = (int32_t)STATUS_ACCESS_DENIED;     // EACCES
    return STATUS_SUCCESS;
  case RKG_ESC_ADMIT_THREAD_NOT_ADMIN:
    (VOID)RkgEscRefuse(RKG_ESC_STEP_ADMINTHR, Hdr->code, pEscape->hDevice, "device %p was created by an elevated "
                       "administrator, but the calling thread's effective token (an impersonation token when one is "
                       "set) is not an elevated administrator", pEscape->hDevice);
    Hdr->status = (int32_t)STATUS_ACCESS_DENIED;     // EACCES：现场复核
    return STATUS_SUCCESS;
  case RKG_ESC_ADMIT_VM:
    (VOID)RkgEscRefuse(RKG_ESC_STEP_ADMINVM, Hdr->code, pEscape->hDevice, "device %p was created by an elevated "
                       "administrator, but the caller is a VM process (VM processes get no admin rights)",
                       pEscape->hDevice);
    Hdr->status = (int32_t)STATUS_ACCESS_DENIED;     // EACCES
    return STATUS_SUCCESS;
  case RKG_ESC_ADMIT_PHYS_OFF:
    if (PhysState == RKG_ESC_PHYS_NOT_ONE) {
      (VOID)RkgEscRefuse(RKG_ESC_STEP_PHYS, Hdr->code, pEscape->hDevice, "Parameters\\DiagPhysAccess 0x%lx (want "
                         "REG_DWORD 1, read again for this escape)", PhysValue);
    } else if (PhysState == RKG_ESC_PHYS_WRONG_TYPE) {
      (VOID)RkgEscRefuse(RKG_ESC_STEP_PHYS, Hdr->code, pEscape->hDevice, "Parameters\\DiagPhysAccess is not a "
                         "REG_DWORD (want 1, read again for this escape)");
    } else {
      (VOID)RkgEscRefuse(RKG_ESC_STEP_PHYS, Hdr->code, pEscape->hDevice, "Parameters\\DiagPhysAccess is absent "
                         "(want REG_DWORD 1, read again for this escape)");
    }
    Hdr->status = (int32_t)STATUS_ACCESS_DENIED;     // EACCES：物理地址读写开关关着
    return STATUS_SUCCESS;
  default:
    break;                                           // 判定只回上面几个值，防御
  }
  if ((Info->Flags & RKGPU_ESCF_LEVEL2) && !pEscape->Flags.HardwareAccess) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_LEVEL2, Hdr->code, pEscape->hDevice, "D3DKMT_ESCAPE.Flags 0x%x has HardwareAccess 0",
                       pEscape->Flags.Value);
    Hdr->status = (int32_t)STATUS_INVALID_PARAMETER; // EINVAL：调用方没按 Level 2 发
    return STATUS_SUCCESS;
  }
  // Level 2 码都访问硬件。带 NoAdapterSynchronization 的 Escape 是否与 SetPowerState 互斥没有出处（见 0xE03 一节
  // RkgEscDispRegsReadable 的说明），这时适配器可能不在 D0：拒绝，不进处理函数。
  if ((Info->Flags & RKGPU_ESCF_LEVEL2) && pEscape->Flags.NoAdapterSynchronization) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_NOSYNC, Hdr->code, pEscape->hDevice, "D3DKMT_ESCAPE.Flags 0x%x has "
                       "NoAdapterSynchronization 1 on a code that accesses hardware (not known to be serialized with "
                       "SetPowerState)", pEscape->Flags.Value);
    Hdr->status = (int32_t)STATUS_INVALID_PARAMETER; // EINVAL：访问硬件的码不能不经适配器同步
    return STATUS_SUCCESS;
  }

  // ---- 虚拟机进程的放行：只放行用户态驱动发的码，其余拒绝（见 5f 一节；拒绝原因在那里按原因与码写第一次）。
  // 来宾位在上面算过，这里用它，不重算 ----
  if (!RkgEscVmAllowed(Dev, pEscape, Info, CallerIsVm)) {
    Hdr->status = (int32_t)STATUS_ACCESS_DENIED;     // EACCES：与管理级拒绝同回法
    return STATUS_SUCCESS;
  }

  // ---- 引擎上下文：需要引擎的码统一在这里判（引擎上下文只在 RemoveDevice 置空） ----
  if (RkgEscNeedsEngine(Hdr->code) && Dev->Eng == NULL) {
    (VOID)RkgEscRefuse(RKG_ESC_STEP_ENGINE, Hdr->code, pEscape->hDevice, "engine context is NULL (adapter %p)", Dev);
    Hdr->status = (int32_t)STATUS_INVALID_DEVICE_STATE;
    return STATUS_SUCCESS;
  }

  // ---- 请求上下文。非 INPLACE 码先把入参拷进栈上的定长副本（入参与出参都从偏移 32 起，处理函数一律读副本） ----
  RtlZeroMemory(&Req, sizeof(Req));
  Req.Dev = Dev;
  Req.Eng = RkgEng(Dev);
  Req.Code = Hdr->code;
  Req.Flags = Info->Flags;
  UreqInit(&Req.U, Hdr, Size, Hdr->args_size);       // 嵌套数据助手的视图（信封已由上面校验）
  Req.EscapeCode = Hdr->code;
  Req.Device = Device;
  Req.EscFlags = pEscape->Flags;
  Req.IsAdmin = IsAdmin;
  Req.CallerIsVm = CallerIsVm;                       // 5f 判出的来宾位，处理函数按它分级（0xE08 只交头五项）
  Req.Buffer = Hdr;
  Req.Size = Size;
  if (!Inplace && Info->InSize != 0) {
    RtlCopyMemory(InCopy, (PUCHAR)Hdr + RKGPU_ESC_ARGS_OFFSET, Info->InSize);
    Req.In = InCopy;
    Req.InSize = Info->InSize;
  }

  // ---- 分发 ----
  switch (Hdr->code & 0xFF00u) {
  case RKGPU_ESC_SEG_DIAG_BASE:
    St = RkgEscDiag(&Req, &OutBytes);
    break;
  case RKGPU_ESC_SEG_RENDER_BASE:
    St = RkgEscRender(&Req, pEscape);
    break;
  default:
    switch (Hdr->code) {
    case RKGPU_ESC_LOOPBACK:
      St = STATUS_SUCCESS;                           // 载荷在同一块缓冲里原样回（通路与上限探针）
      break;
    case RKGPU_ESC_DIAG_COUNTERS:
      St = RkgEscDiagCounters(Dev, pEscape, IsAdmin, &Req, &OutBytes);
      break;
    case RKGPU_ESC_PT_WALK:
      St = RkgEscPtWalk(pEscape, &Req, &OutBytes);   // 管理级，分发前已核 hDevice/管理员位
      break;
    case RKGPU_ESC_DISP_STATE:
      St = RkgEscDispState(Dev, &Req, &OutBytes);         // 第 2 段与测试分配（公开级、只读；扫描地址与追加块只给管理员）
      break;
    case RKGPU_ESC_DISP_PORTS:
      St = RkgEscDispPorts(Dev, &Req, &OutBytes);         // 每口结论与硬件翻转队列合计（公开级、只读，不读寄存器）
      break;
    case RKGPU_ESC_VIDEO_UNITS:
      St = RkgEscVideoUnits(Dev, &Req, &OutBytes);        // 每个单元的上电结论与电源状态（公开级、只读，不读寄存器）
      break;
    case RKGPU_ESC_DISP_FLIP_REJECT:
      St = RkgEscDispFlipReject(Dev, &Req, &OutBytes);    // 运行中设定拒绝注入开关（管理级，只写内存标志）
      break;
    case RKGPU_ESC_DISP_LINK:
      St = RkgEscDispLink(Dev, &Req, &OutBytes);          // 每口 HDMI 2.0 链路状态（管理级 + Level 2、只读）
      break;
    case RKGPU_ESC_DISP_HDCP:
      St = RkgEscDispHdcp(Dev, &Req, &OutBytes);          // 按需读显示器的 HDCP 端口（管理级 + Level 2、只读）
      break;
    case RKGPU_ESC_GPU_CLOCK:
      St = RkgEscGpuClock(Dev, &Req, &OutBytes);          // 运行中切换 GPU 频率（管理级 + Level 2）
      break;
    case RKGPU_ESC_VIDEO_PROBE:
      St = RkgEscVideoProbe(Dev, &Req, &OutBytes);        // 按需为 vdec0 上电／下电（管理级 + Level 2）
      break;
    case RKGPU_ESC_VIDEO_STATE:
      St = RkgEscVideoState(Dev, &Req, &OutBytes);        // 节点数与作业计数（公开级、只读，不访问视频寄存器）
      break;
    case RKGPU_ESC_DISP_CTM:
      St = RkgEscDispCtm(Dev, &Req, &OutBytes);           // 按预设装 3×4 矩阵并读回（管理级 + Level 2）
      break;
    case RKGPU_ESC_VIDEO_ENC_RESULT:
      St = RkgEscVideoEncResult(Dev, pEscape, &Req, &OutBytes);   // 按用户序号取编码作业的一项结果（公开级 + hContext）
      break;
    case RKGPU_ESC_VIDEO_DEC_RESULT:
      St = RkgEscVideoDecResult(Dev, pEscape, &Req, &OutBytes);   // 按用户序号取解码作业的一项结果（公开级 + hContext）
      break;
    case RKGPU_ESC_VIDEO_IEP_RESULT:
      St = RkgEscVideoIepResult(Dev, pEscape, &Req, &OutBytes);   // 按用户序号取 IEP2 作业的检测结果（公开级 + hContext）
      break;
    case RKGPU_ESC_DISP_RESET:
      St = RkgEscDispReset(Dev, &Req, &OutBytes);          // 做一次显示引擎复位（管理级 + Level 2，同 0x814 的 DIAG2）
      break;
    case RKGPU_ESC_DISP_WB:
      St = RkgEscDispWb(Dev, &Req, &OutBytes);             // VOP2 写回通道的校准、取帧、读出与释放（管理级 + Level 2）
      break;
    case RKGPU_ESC_BO_CPU_SYNC:
      St = RkgEscBoCpuSync(Dev, &Req, &OutBytes);          // 可缓存分配的按地址缓存维护（渲染级，用户在映射边界发）
      break;
    default:
      St = STATUS_INVALID_DEVICE_REQUEST;            // 码表与 switch 同源，走不到
      break;
    }
    break;
  }

  Hdr->status = (int32_t)St;
  if (!Inplace) {
    Hdr->args_size = OutBytes;                       // 第 0 段风格：出 args_size = 写出字节数（失败 = 0）
  }
  if (!NT_SUCCESS(St) && St != STATUS_NOT_SUPPORTED && !Req.Refused) {
    // 最后补写：处理函数返回失败而没有写过原因（RkgEscReqRefuse）时，至少留下码与状态
    (VOID)RkgEscRefuse(RKG_ESC_STEP_HANDLER + RKG_ESC_R_OTHER, Hdr->code, pEscape->hDevice, "handler returned 0x%08x "
                       "without a reason line", St);
  }
  return STATUS_SUCCESS;
}
