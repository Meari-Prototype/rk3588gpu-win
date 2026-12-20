// vmpolicy.h：GPU 半虚拟化（GPU-PV）的纯判定。判定分两部分：把 Parameters\GpuPv 归一成 0/1（能力位用）并回答
// 三处观测日志"该不该记这一行"（计数结构在 render.h 的 RKG_PV_OBS）；建设备时是否给管理员位，以及建上下文时
// 是否跳过按映像名的优先级映射——虚拟机进程两样都不给。
// 文档：VRT-KPV-CAPS、VRT-KPV-PROC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 logring.h / hwq.h：纯判定部分不引用 ntddk.h / rk3588gpu.h，内核（device.c、qai.c、paging.c、ddi.c）
// 与主机单测（test/hosttest_core.c 的 VRT-KPV-CAPS、VRT-KPV-PROC 组）编同一份；定宽整数取 rk3588gpu_wddm.h 的双模式定义。
// 判定只读入参：不访问注册表、不访问锁、不调回调。"已记过"的位图由调用方用 InterlockedOr 置位（先取旧值再交给
// RkgPvFirstLog），本文件的函数只回答"这一位原先是不是 0"。
// 开关的取值、日志行的原文与计数器位置见 docs/virtualization/kmd-pv/caps/reference.md；虚拟机进程的权限与优先级
// 见 docs/virtualization/kmd-pv/vm-process/README.md。
#pragma once

#include "rk3588gpu_wddm.h"

// ---- 开关 -------------------------------------------------------------------------------------------------------------
// 服务键 Parameters 下的 DWORD。没有这个值、类型不是 REG_DWORD、键打不开都按缺省开处理；写 0 关，非 0 开。
#define RKG_PV_REG_NAME  L"GpuPv"

// 归一化后的取值。日志与单测都按这两个数读写。
#define RKG_PV_OFF       0u    // 不置能力位，三处观测不记（系统也不会带虚拟化标志来）
#define RKG_PV_ON        1u    // 置 MemoryManagementCaps.ParavirtualizationSupported

// ---- 观测日志的槽位 ----------------------------------------------------------------------------------------------------
// 适配器查询：每种 DXGKQAITYPE_*（0..63）一个槽；类型号 >= 64 的共用最后一个槽（与 RKG_DIAG 的未知类型表同口径）。
#define RKG_PV_QAI_SLOTS    64u
#define RKG_PV_QAI_OTHER    RKG_PV_QAI_SLOTS                          // 类型号 >= 64 的槽号
#define RKG_PV_QAI_COUNT    (RKG_PV_QAI_SLOTS + 1u)                   // 槽数（含"其他"）

// 进程标志的分类个数：0 = 不是虚拟机进程，1/2/3 见 RkgPvProcessClass。
#define RKG_PV_PROC_CLASSES 4u

// 进程名最多记几个字符（DXGKARG_CREATEPROCESS.pProcessName 是 WCHAR*，ProcessNameLength 是字符数）。
#define RKG_PV_NAME_CHARS   64u

// 位图的字数：把槽数按 32 位一字摊开（RKG_PV_QAI_COUNT = 65 → 3 个字）。
#define RKG_PV_SEEN_WORDS(N) ((N + 31u) / 32u)

// ---- 开关 -------------------------------------------------------------------------------------------------------------

// 开关归一。QueryOk = 注册表查询是否成功（0 = 没有这个值、类型不对或键打不开），Value = 原值。
// 查询不成功按缺省开（RKG_PV_ON）处理；查询成功时 0 为关，非 0 为开。返返回值只有 RKG_PV_OFF 与 RKG_PV_ON。
static __inline uint32_t
RkgPvParseSwitch (uint32_t QueryOk, uint32_t Value)
{
  if (QueryOk == 0u) {
    return RKG_PV_ON;
  }
  return (Value != 0u) ? RKG_PV_ON : RKG_PV_OFF;
}

// ---- 进程标志 ---------------------------------------------------------------------------------------------------------

// 进程标志分类：0 = 不是虚拟机进程，1 = 只有 VirtualMachineProcess，2 = 只有 VirtualMachineWorkerProcess，
// 3 = 两个都有。日志、计数与后续的权限判定都用这四个数，同类只记第一次。
static __inline uint32_t
RkgPvProcessClass (uint32_t VmProcess, uint32_t VmWorkerProcess)
{
  return ((VmProcess != 0u) ? 1u : 0u) | ((VmWorkerProcess != 0u) ? 2u : 0u);
}

// 进程名记几个字符：pProcessName 可以为 NULL（DXGKARG_CREATEPROCESS 的注释写 "Maybe NULL"）。HasName = 0 时返回 0；
// 否则按 ProcessNameLength 截到 RKG_PV_NAME_CHARS 个字符。
static __inline uint32_t
RkgPvNameChars (uint32_t HasName, uint32_t NameLength)
{
  if (HasName == 0u) {
    return 0u;
  }
  return (NameLength > RKG_PV_NAME_CHARS) ? RKG_PV_NAME_CHARS : NameLength;
}

// 从系统给的进程名缓冲区量要存几个字符。系统送的 ProcessNameLength 含结尾 NUL（开发板实测，见
// docs/virtualization/kmd-pv/fault-cleanup/reference.md）；也有不含 NUL 的口径。先按 RKG_PV_NAME_CHARS 截断，
// 再看截断后的最后一个字符是不是 NUL：是就去掉，不是就保留。名字正好 64 个字符（长度 64，或 64 个字符加 NUL
// 的长度 65）仍记 64。结尾 NUL 不能进 UNICODE_STRING.Length：%wZ 会把它写进日志行，GpuLog 的
// RtlStringCbLengthA 量到 NUL 就停，名字后面的字段全部丢失。Name 是系统的 WCHAR 缓冲区，至少 NameLength 个
// 字符可读（pProcessName 为 NULL 时传 NULL）。
static __inline uint32_t
RkgPvNameCharsFrom (uint32_t HasName, uint32_t NameLength, const uint16_t *Name)
{
  uint32_t Chars = RkgPvNameChars(HasName, NameLength);

  if (Chars != 0u && Name != NULL && Name[Chars - 1u] == 0u) {
    Chars--;
  }
  return Chars;
}

// ---- 三处观测"该不该记" -----------------------------------------------------------------------------------------------

// 适配器查询：VirtualMachineData 或 SecureVirtualMachine 非 0 才算虚拟机发来的查询。
static __inline int
RkgPvQueryIsVirtual (uint32_t VmData, uint32_t SecureVm)
{
  return ((VmData != 0u) || (SecureVm != 0u)) ? 1 : 0;
}

// 查询类型的槽号：0..63 原样，>= 64 的进"其他"槽。
static __inline uint32_t
RkgPvQaiSlot (uint32_t Type)
{
  return (Type < RKG_PV_QAI_SLOTS) ? Type : RKG_PV_QAI_OTHER;
}

// 槽号 -> "已记过"位图的字下标与字内掩码。调用方持字指针、用 InterlockedOr 置位。
static __inline uint32_t
RkgPvSeenWord (uint32_t Slot)
{
  return Slot >> 5;
}

static __inline uint32_t
RkgPvSeenBit (uint32_t Slot)
{
  return 1u << (Slot & 31u);
}

// 该不该记这一行：Seen 是 InterlockedOr 置位之前该字的旧值，Slot 是槽号。该位原先是 0 就记（第一次），
// 已经是 1 就只计数。同一个槽只写第一次，使每一笔虚拟机调用不再重复写一行。
static __inline int
RkgPvFirstLog (int32_t Seen, uint32_t Slot)
{
  return (((uint32_t)Seen & RkgPvSeenBit(Slot)) == 0u) ? 1 : 0;
}

// ---- 虚拟机进程的权限与优先级 ---------------------------------------------------------------------------------
// ProcClass = RkgPvProcessClass 的结果（0 = 不是虚拟机进程，1/2/3 = 三种虚拟机进程）。
// 取不到进程对象（RkgProcessFromHandle 返回 NULL）时按 0 传：无法确认时按非虚拟机进程处理，行为与未加这一限制时相同。

// 建设备时给不给管理员位（RKG_DEVICE.IsAdmin，诊断 Escape 据此放行）。TokenAdmin = RkgCallerIsElevatedAdmin 的结果。
// 虚拟机进程一律不给：来宾进程的调用在宿主的 vmmem 上下文里执行，主令牌是宿主的，令牌判定会把来宾进程当成管理员。
// 非虚拟机进程原样返回令牌判定——本限制只收紧，不放宽。返返回值只有 0 与 1。
static __inline int
RkgPvAdminGranted (uint32_t ProcClass, uint32_t TokenAdmin)
{
  if (ProcClass != 0u) {
    return 0;
  }
  return (TokenAdmin != 0u) ? 1 : 0;
}

// 建上下文时跳不跳过按映像名的优先级映射（RkgImagePrioMap）。虚拟机进程跳过：来宾里的 dwm 在宿主看是 vmmem，
// 映像名对不上内建项与 Parameters\PriorityProcesses，映射本来就不会命中，跳过省一次映像名查询。
static __inline int
RkgPvSkipImagePrioMap (uint32_t ProcClass)
{
  return (ProcClass != 0u) ? 1 : 0;
}

// ---- 虚拟机数据（vm-data，SetVirtualMachineData） -----------------------------------------------------------------------
// 收下虚拟机工作者进程时的判定。输入都是调用方取好的标量，本文件不解引用内核对象；内核侧的取数在 ddi.c 的
// RkgDxgkSetVirtualMachineData（写入）与 paging.c 的 RkgProcessVmRecord（读出），规则见 docs/virtualization/kmd-pv/vm-data/。

// SetVirtualMachineData 的拒绝分类：0 = 收下，1..4 = 拒绝原因。判定顺序即编号顺序：先核句柄，再核 GUID。
//   HaveWorker  = Args->hKmdVmWorkerProcess 非 NULL
//   WorkerKnown = 句柄经 magic 复核是本驱动建的进程对象（RkgProcessFromHandle 非 NULL）
//   WorkerClass = 该进程对象的 RkgPvProcessClass；带 VirtualMachineWorkerProcess（2 或 3）才算工作者进程，
//                 3 = 两个标志都置，与建进程观测的口径一致，同样收下
//   HaveGuid    = Args->pVmGuid 非 NULL
static __inline uint32_t
RkgPvSvmdReject (uint32_t HaveWorker, uint32_t WorkerKnown, uint32_t WorkerClass, uint32_t HaveGuid)
{
  if (HaveWorker == 0u) {
    return 1u;                                   // hKmdVmWorkerProcess 为 NULL
  }
  if (WorkerKnown == 0u) {
    return 2u;                                   // 句柄不是本驱动建的进程对象（不认识或已销毁）
  }
  if ((WorkerClass & 2u) == 0u) {
    return 3u;                                   // 进程对象不是虚拟机工作者进程
  }
  if (HaveGuid == 0u) {
    return 4u;                                   // pVmGuid 为 NULL
  }
  return 0u;
}

// 由进程对象取所属虚拟机记录的判定（Escape 限制、故障归属、退出清理共用的这一个入口）。返回 0 = 记录可用，
// 1 = 判不出。判不出的四种情形落在同一个返返回值：不是虚拟机进程、来宾对象没有登记到工作者进程对象、登记到的
// 对象不是工作者进程、工作者进程没有 SetVirtualMachineData 写下的记录。工作者进程已销毁不在其中：来宾对象持
// 工作者对象的引用，记录收下之后不变，销毁之后照样可读（生存期规则见 RkgPvVmLifeAction）。
//   GuestIsVm      = 进程对象的 VmProcess 非 0
//   HaveWorker     = 进程对象的 VmWorker 非 NULL（登记成功）
//   WorkerValid    = 工作者进程对象带 VirtualMachineWorkerProcess
//   WorkerRecorded = 工作者进程对象有记录（ReadAcquire 读到 VmRecorded 非 0）
static __inline uint32_t
RkgPvVmResolve (uint32_t GuestIsVm, uint32_t HaveWorker, uint32_t WorkerValid, uint32_t WorkerRecorded)
{
  return (GuestIsVm != 0u && HaveWorker != 0u && WorkerValid != 0u && WorkerRecorded != 0u) ? 0u : 1u;
}

// ---- 虚拟机进程的 Escape 放行（escape-policy） --------------------------------------------------------------------------
// 虚拟机进程只能发用户态驱动实际会发的 Escape，其余一律拒绝。"能不能发"是码表的逐码属性 RKGPU_ESCF_GUEST
// （rk3588gpu_wddm.h 定义，七个码与统计口径写在那里），不另存名单。

// D3DDDI_ESCAPEFLAGS.VirtualMachineData（位 5，0x20）：用户态置不了这一位，系统在虚拟机路径上替它置
// [SDK: shared/d3dukmdt.h]。本文件不引用 d3dukmdt.h，按位值判。
#define RKG_PV_ESC_FLAG_VMDATA  0x20u

// 调用方算不算虚拟机进程：hDevice 所属进程或 hKmdProcessHandle 所属进程是虚拟机进程（RkgPvProcessClass 非 0，
// 两个输入先归一成 0/1），或 Flags 的 VirtualMachineData 置位。三者都没有时按非虚拟机进程处理，Escape 走原路径，
// 结果与未加这一限制时逐码相同。
static __inline int
RkgPvEscCallerIsVm (uint32_t DevProcVm, uint32_t KmdProcVm, uint32_t EscFlags)
{
  if (EscFlags & RKG_PV_ESC_FLAG_VMDATA) {
    return 1;
  }
  return ((DevProcVm != 0u) || (KmdProcVm != 0u)) ? 1 : 0;
}

// 码的属性位（RKG_ESC_INFO.Flags，即码表的 RKGPU_ESCF_*）允不允许虚拟机进程发。调用方先判过"是虚拟机进程"，
// 非虚拟机进程不经过这一问。
static __inline int
RkgPvEscGuestAllowed (uint32_t CodeFlags)
{
  return ((CodeFlags & RKGPU_ESCF_GUEST) != 0u) ? 1 : 0;
}

// ---- 安全虚拟机的 Escape（vm-data / escape-policy） ----------------------------------------------------------------------
// 系统要求：安全虚拟机的驱动只放行带 DriverKnownEscape 的 Escape [SDK: shared/d3dukmdt.h]。安全位来自
// SetVirtualMachineData 写下的虚拟机记录（虚拟机数据的入口 paging.c 的 RkgProcessVmRecord；工作者进程自己的记录在
// 本对象上），取数在 escape.c，本文件只做判定。

// D3DDDI_ESCAPEFLAGS.DriverKnownEscape = 位 6（0x40）[SDK: shared/d3dukmdt.h]。本文件不引用 d3dukmdt.h，按位值判。
#define RKG_PV_ESC_FLAG_KNOWNESC  0x40u

// 安全虚拟机发来的 Escape 怎么处理。CallerSecure = 调用方属于安全虚拟机（0/1，escape.c 取好）；
// KnownEsc = Flags 的 DriverKnownEscape 置位（0/1）。返回 0 = 非安全虚拟机（宿主与非安全虚拟机照旧，
// 结果与未加这一限制时逐码相同）；1 = 安全虚拟机不带 DriverKnownEscape，一律拒绝（做法：DDI 成功、
// 信封 status = STATUS_ACCESS_DENIED）；2 = 安全虚拟机带 DriverKnownEscape，按私有数据开头的
// D3DDDI_DRIVERESCAPETYPE 分类（escape.c 的 RkgEscSecureKnownEscape）。
static __inline uint32_t
RkgPvEscSecureAction (uint32_t CallerSecure, uint32_t KnownEsc)
{
  if (CallerSecure == 0u) {
    return 0u;
  }
  return (KnownEsc != 0u) ? 2u : 1u;
}

// D3DDDI_DRIVERESCAPETYPE 的四种取值 [SDK: shared/d3dukmdt.h]。枚举 WDDM 2.5 起定义 0、1，
// WDDM 3.0 加 2、WDDM 3.2 加 3；本驱动的 DDI 缺省级别 30（WDDM 3.0），按位值定义四种并注释全名。
// 类型 2 已实现（cpuev.c 的 RkgCpuEvUsageEscape），其余三种按已知 Escape 的表处理。
#define RKG_PV_KNOWNESC_TRANSLATE_ALLOCATION  0u   // D3DDDI_DRIVERESCAPETYPE_TRANSLATEALLOCATIONHANDLE
#define RKG_PV_KNOWNESC_TRANSLATE_RESOURCE    1u   // D3DDDI_DRIVERESCAPETYPE_TRANSLATERESOURCEHANDLE
#define RKG_PV_KNOWNESC_CPUEVENT_USAGE        2u   // D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE（WDDM 3.0 起）
#define RKG_PV_KNOWNESC_BUILDTEST_CMDBUF      3u   // D3DDDI_DRIVERESCAPETYPE_BUILDTESTCOMMANDBUFFER（WDDM 3.2 起）
#define RKG_PV_KNOWNESC_COUNT                 4u

// DriverKnownEscape 私有数据开头的类型字段在不在四种之内。四种与越界值都返返回 STATUS_NOT_SUPPORTED，
// 这个判定只区分日志写法：越界值在日志里点明，便于核对系统将来新增的类型。
static __inline int
RkgPvKnownEscTypeKnown (uint32_t Type)
{
  return (Type < RKG_PV_KNOWNESC_COUNT) ? 1 : 0;
}

// DriverKnownEscape 的私有数据够不够读出类型字段（开头一个 32 位值）。不够时同样返返回 STATUS_NOT_SUPPORTED，
// 日志写 type short 与长度，不猜类型。
static __inline int
RkgPvKnownEscHaveType (uint32_t DataSize)
{
  return (DataSize >= 4u) ? 1 : 0;
}

// ---- 故障归属（fault-cleanup） ------------------------------------------------------------------------------------------
// 肇事进程的归属分类：页错误、作业超时作废组、整机超时恢复三处共用。取数在 paging.c 的 RkgProcessVmAttr（值拷贝
// 快照），本文件只回答"归不归虚拟机、归哪一类"。
//   ProcClass = RkgPvProcessClass 的结果。判"是不是虚拟机进程"只看 VirtualMachineProcess（分类 1 或 3）；
//               工作者进程自己（分类 2）不是来宾进程，按宿主处理
//   RecordOk  = 虚拟机数据的入口 RkgProcessVmRecord 取到了所属虚拟机的记录
// 返回 0 = 肇事进程不是虚拟机进程：三处的日志行与加入归属之前逐字相同，也不计数（只收紧，不放宽）。
// 返回 1 = 虚拟机进程但所属虚拟机判不出（没有登记到工作者进程、没有记录等）：日志写 vm unknown。不计数——每虚拟机的
//        计数在工作者进程对象上（RKG_PROCESS.VmFaults / VmTimeouts），判不出就没有落点。
// 返回 2 = 判出记录：日志加虚拟机 GUID 与来宾进程名，计数自增。
static __inline uint32_t
RkgPvFaultAttr (uint32_t ProcClass, uint32_t RecordOk)
{
  if ((ProcClass & 1u) == 0u) {
    return 0u;
  }
  return (RecordOk != 0u) ? 2u : 1u;
}

// 引擎复位判出肇事组的那一行（group.c 的 RkgSchedTerminateVictimsLocked）加不加归属后缀。
//   Innocent = 1 是被连带的无辜组（日志写 aborted），不是肇事者：返回 0，行与加入归属之前逐字相同，不计数。
//   Innocent = 0 是判出的肇事组（日志写 culprit）：三种形态沿用 RkgPvFaultAttr——0 = 宿主进程（行不变），
//   1 = vm unknown（不计数，计数在工作者进程对象上，判不出就没有落点），2 = 有记录（带 GUID 与计数）。
static __inline uint32_t
RkgPvErCulpritAttr (uint32_t Innocent, uint32_t ProcClass, uint32_t RecordOk)
{
  if (Innocent != 0u) {
    return 0u;
  }
  return RkgPvFaultAttr(ProcClass, RecordOk);
}

// 归属后缀的文字（五处日志行共用：作业超时、页错误、整机超时恢复、引擎复位的在槽与离槽两行）。调用方把它作为
// 一个 %s 拼在行里固定的位置，宿主进程的行因此与不加归属时逐字相同。三种形态：
//   Attr = 0（宿主进程）：空串；
//   Attr = 1（判不出所属虚拟机）：", vm unknown"；
//   Attr = 2：", vm <GUID> (<来宾进程名>)"，CountWord 非 NULL 时再接 " <CountWord> <Count>"（例如 " faults 3"）。
//   GUID 按 %08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x 写小写十六进制；进程名按字符逐个写（ASCII 可打印字符
//   原样，其余写 '?'，与日志的单字节编码一致），NameChars = 0 时写 "(none)"，超过 RKG_PV_NAME_CHARS 的部分不写。
// Guid 是 16 字节的 GUID 原样（Data1、Data2、Data3 按小端，Data4 八个字节），本文件不引用 GUID 类型。
// Out 至少 RKG_PV_ATTR_TEXT_MAX 字节时一定写得下。缓冲不够时写空串并返回 0；写下时返回 1。不分配内存、不加锁。
#define RKG_PV_ATTR_TEXT_MAX  136u   // ", vm " 5 + GUID 36 + " (" 2 + 名字 64 + ")" 1 + " timeouts " 10 + 10 位计数 + NUL，取整

typedef struct _RKG_PV_TEXT {
  char     *Out;
  uint32_t  Cb;
  uint32_t  Pos;
  uint32_t  Short;   // 1 = 缓冲已经不够
} RKG_PV_TEXT;

static __inline void
RkgPvTextChar (RKG_PV_TEXT *T, char C)
{
  if (T->Pos + 1u >= T->Cb) {
    T->Short = 1u;
    return;
  }
  T->Out[T->Pos++] = C;
}

static __inline void
RkgPvTextStr (RKG_PV_TEXT *T, const char *S)
{
  while (*S != '\0') {
    RkgPvTextChar(T, *S++);
  }
}

static __inline void
RkgPvTextHex (RKG_PV_TEXT *T, uint32_t V, uint32_t Digits)
{
  static const char kHex[] = "0123456789abcdef";
  uint32_t          I;

  for (I = Digits; I != 0u; I--) {
    RkgPvTextChar(T, kHex[(V >> ((I - 1u) * 4u)) & 0xFu]);
  }
}

static __inline void
RkgPvTextDec (RKG_PV_TEXT *T, uint32_t V)
{
  char     D[10];
  uint32_t N = 0u;

  do {
    D[N++] = (char)('0' + (V % 10u));
    V /= 10u;
  } while (V != 0u);
  while (N != 0u) {
    RkgPvTextChar(T, D[--N]);
  }
}

static __inline uint32_t
RkgPvAttrText (char *Out, uint32_t Cb, uint32_t Attr, const uint8_t *Guid, const uint16_t *Name, uint32_t NameChars,
               const char *CountWord, uint32_t Count)
{
  RKG_PV_TEXT T;
  uint32_t    I;

  if (Out == NULL || Cb == 0u) {
    return 0u;
  }
  T.Out = Out;
  T.Cb = Cb;
  T.Pos = 0u;
  T.Short = 0u;
  if (Attr == 1u) {
    RkgPvTextStr(&T, ", vm unknown");
  } else if (Attr == 2u) {
    RkgPvTextStr(&T, ", vm ");
    RkgPvTextHex(&T, (uint32_t)Guid[0] | ((uint32_t)Guid[1] << 8) | ((uint32_t)Guid[2] << 16) | ((uint32_t)Guid[3] << 24), 8u);
    RkgPvTextChar(&T, '-');
    RkgPvTextHex(&T, (uint32_t)Guid[4] | ((uint32_t)Guid[5] << 8), 4u);
    RkgPvTextChar(&T, '-');
    RkgPvTextHex(&T, (uint32_t)Guid[6] | ((uint32_t)Guid[7] << 8), 4u);
    RkgPvTextChar(&T, '-');
    for (I = 8u; I < 16u; I++) {
      if (I == 10u) {
        RkgPvTextChar(&T, '-');
      }
      RkgPvTextHex(&T, Guid[I], 2u);
    }
    RkgPvTextStr(&T, " (");
    if (NameChars == 0u || Name == NULL) {
      RkgPvTextStr(&T, "(none)");
    } else {
      for (I = 0u; I < NameChars && I < RKG_PV_NAME_CHARS; I++) {
        RkgPvTextChar(&T, (Name[I] >= 0x20u && Name[I] < 0x7Fu) ? (char)Name[I] : '?');
      }
    }
    RkgPvTextChar(&T, ')');
    if (CountWord != NULL) {
      RkgPvTextChar(&T, ' ');
      RkgPvTextStr(&T, CountWord);
      RkgPvTextChar(&T, ' ');
      RkgPvTextDec(&T, Count);
    }
  }
  if (T.Short != 0u) {
    Out[0] = '\0';
    return 0u;
  }
  Out[T.Pos] = '\0';
  return 1u;
}

// ---- 虚拟机退出清理（fault-cleanup） --------------------------------------------------------------------------------------
// 虚拟机强制关闭时整组清理的判定。取数与动作在 paging.c（RkgPvVmGuestTeardown / RkgPvVmWorkerCleanup）与
// group.c（RkgGroupsOfVmTerminate），本文件只回答"收不收、写不写"。

// 整组清理扫到一组时收不收。组状态取 render.h 的 RKG_GROUP_*（0 = CREATED，1 = ACTIVE，2 = TERMINATED，
// 3 = DEAD，4 = SUSPENDED；本文件不引用内核头，按值判）。
//   Destroyed = 1 的组已经终止过，跳过；TERMINATED / DEAD 不再重复收（第一次终止时收场已做）。
//   CREATED / ACTIVE / SUSPENDED 是活状态，一律终止。在槽（OnSlot）与有无在途作业（InFlight）都不改变结论：
//   在槽组发 TERMINATE 等 ack（有界，RkgCsgWaitAcks 约 100 ms 上限），不在槽组直接终止，在途作业带错完成——
//   清理不等 GPU 自己做完。返回 0 = 跳过，1 = 终止。
static __inline uint32_t
RkgPvVmGroupAction (uint32_t Destroyed, uint32_t State, uint32_t OnSlot, uint32_t InFlight)
{
  (void)OnSlot;                                      // 在槽与否不改变结论（见上）
  (void)InFlight;                                    // 有无在途作业也不改变结论（未完成作业带错完成）
  if (Destroyed != 0u) {
    return 0u;
  }
  return (State == 0u || State == 1u || State == 4u) ? 1u : 0u;
}

// 清理汇总行该不该写：只在虚拟机工作者进程对象释放（VM 与全部登记来宾的引用归零）时写一次。
//   WorkerProcess = 对象带 VirtualMachineWorkerProcess（0/1）；Recorded = SetVirtualMachineData 收下过（0/1）；
//   Done = 汇总行已写过（0/1）。宿主进程对象、没收下的工作者进程不写。返回 0 = 不写，1 = 写。
static __inline uint32_t
RkgPvVmCleanupSummaryEmit (uint32_t WorkerProcess, uint32_t Recorded, uint32_t Done)
{
  return (WorkerProcess != 0u && Recorded != 0u && Done == 0u) ? 1u : 0u;
}

// 组终止计入哪一个清理计数。State0 = 组进入终止时的状态（RKG_GROUP_* 的值，同 RkgPvVmGroupAction）；LeftOnSlot =
// 终止之后组仍在槽上（TERMINATE 没有确认，留给复位）。只算从活状态（CREATED / ACTIVE / SUSPENDED）收掉的组，
// 重复收场不计。返回 0 = 不计，1 = 计入"终止的组"，2 = 计入"留在槽上的组"。group.c 的杀组路径按它给工作者进程
// 对象计数，整组清理的那一行按它数本地的两个数，两处的口径因此相同。
#define RKG_PV_GROUP_TERM_NONE  0u
#define RKG_PV_GROUP_TERM_DONE  1u
#define RKG_PV_GROUP_TERM_LEFT  2u

static __inline uint32_t
RkgPvVmGroupTermKind (uint32_t State0, uint32_t LeftOnSlot)
{
  if (RkgPvVmGroupAction(0u, State0, 0u, 0u) == 0u) {
    return RKG_PV_GROUP_TERM_NONE;
  }
  return (LeftOnSlot != 0u) ? RKG_PV_GROUP_TERM_LEFT : RKG_PV_GROUP_TERM_DONE;
}

// ---- 来宾与工作者进程对象的生存期（fault-cleanup） --------------------------------------------------------------------
// 引用归持有者：来宾进程对象在登记时取工作者进程对象的一个引用，存不可变指针 RKG_PROCESS.VmWorker，这个引用只在
// 来宾对象自己最终释放时放。工作者对象因此活到最后一个登记的来宾对象释放之后；来宾对象存活期间，经 VmWorker
// 读工作者对象的内存恒有效，"工作者进程是否已销毁"只看它的 Magic。工作者进程销毁时只终止仍登记的来宾的组，
// 不改来宾里的指针，也不放来宾的引用；来宾进程销毁时自己在工作者对象的 ProcessLock 内摘链。
// 无外部参考：dxgkrnl 不规定驱动内部进程对象的生存期（docs/virtualization/kmd-pv/fault-cleanup/design.md），
// 写法按 Windows 内核对象引用计数的常规做法（谁取的引用由谁放）。
// 本函数回答四种事件各做哪些动作（RKG_PV_LIFE_A_* 位图）。paging.c 的四处按返返回值动作，主机单测按三种销毁次序
// 模拟引用计数。
//   GUEST_REGISTER：来宾 CreateProcess。WorkerLive = 工作者对象的 Magic 仍是活值（在它的 ProcessLock 内读）。
//   WORKER_CLEANUP：工作者 DestroyProcess 扫到一个仍登记的来宾。GuestLive = 来宾的 Magic 仍是活值（来宾还没进入
//                   自己的销毁；已进入的由它自己的销毁终止组）。
//   GUEST_DESTROY：来宾 DestroyProcess。Registered = 来宾持有工作者指针（登记时成功）。
//   GUEST_RELEASE：来宾对象最终释放（最后一个引用归零）。Registered 同上。
#define RKG_PV_LIFE_GUEST_REGISTER  0u
#define RKG_PV_LIFE_WORKER_CLEANUP  1u
#define RKG_PV_LIFE_GUEST_DESTROY   2u
#define RKG_PV_LIFE_GUEST_RELEASE   3u

#define RKG_PV_LIFE_A_LINK          0x01u   // 挂到工作者对象的 VmGuestList，存 VmWorker 指针
#define RKG_PV_LIFE_A_WORKER_GET    0x02u   // 取工作者对象的一个引用（登记引用）
#define RKG_PV_LIFE_A_UNLINK        0x04u   // 从 VmGuestList 摘下（销毁的来宾数加一）
#define RKG_PV_LIFE_A_TERM_GROUPS   0x08u   // 终止来宾的全部组
#define RKG_PV_LIFE_A_GUEST_VM_TEMP 0x10u   // 取来宾 VM 的一个临时引用，终止组之后放掉
#define RKG_PV_LIFE_A_WORKER_PUT    0x20u   // 放登记引用

static __inline uint32_t
RkgPvVmLifeAction (uint32_t Event, uint32_t Registered, uint32_t GuestLive, uint32_t WorkerLive)
{
  switch (Event) {
  case RKG_PV_LIFE_GUEST_REGISTER:
    return (WorkerLive != 0u) ? (RKG_PV_LIFE_A_LINK | RKG_PV_LIFE_A_WORKER_GET) : 0u;
  case RKG_PV_LIFE_WORKER_CLEANUP:
    return (GuestLive != 0u) ? (RKG_PV_LIFE_A_TERM_GROUPS | RKG_PV_LIFE_A_GUEST_VM_TEMP) : 0u;
  case RKG_PV_LIFE_GUEST_DESTROY:
    return (Registered != 0u) ? (RKG_PV_LIFE_A_UNLINK | RKG_PV_LIFE_A_TERM_GROUPS) : RKG_PV_LIFE_A_TERM_GROUPS;
  case RKG_PV_LIFE_GUEST_RELEASE:
    return (Registered != 0u) ? RKG_PV_LIFE_A_WORKER_PUT : 0u;
  default:
    return 0u;
  }
}

// ---- 提交与建分配的私有数据（submit-private） ----------------------------------------------------------------------------

// DXGK_SUBMITCOMMANDFLAGS.VirtualMachineData = 位 8（0x100）：系统标明这次提交来自半虚拟化适配器
// [SDK: shared/d3dkmddi.h]。开发板实测提交 flags 为 0x100。
#define RKG_PV_SUBMIT_FLAG_VMDATA  0x100u

// 提交是不是虚拟机的：整个 Flags.Value 的形式，只看 VirtualMachineData 这一位。单测能把板上的整个 flags 值原样输入。
static __inline int
RkgPvSubmitFlagsVirtual (uint32_t FlagsValue)
{
  return ((FlagsValue & RKG_PV_SUBMIT_FLAG_VMDATA) != 0u) ? 1 : 0;
}

// 建分配按 PID 认调用方进程（alloc.c 的 RkgAllocCallerProcess）：逐个传入同一 PID 下各设备的进程对象句柄 Proc（非 0）。
// *Pick 初值 0：第一个句柄记进 *Pick，返回 0；之后同一个句柄返回 0（宿主进程的多个设备属同一进程对象）；遇到不同的句柄返回 1
// （认不出调用方：虚拟机的全部进程共用 vmmem 的 PID），调用方不再往下找，按"没记到归属"处理。
static __inline uint32_t
RkgPvPidPickStep (uint64_t *Pick, uint64_t Proc)
{
  if (*Pick == 0u) {
    *Pick = Proc;
    return 0u;
  }
  return (*Pick != Proc) ? 1u : 0u;
}

// 一条 VMBus 消息的私有数据上限：128 KB（微软 GPU 半虚拟化对驱动的三条要求之一）。
#define RKG_PV_VMBUS_MSG_MAX  (128u * 1024u)

// 一条消息按某个结构的尺寸最多装几个（向下取整；StructBytes = 0 没有意义，返回 0）。给来宾侧打包上限的换算用
//（来宾侧取建分配的数目）。这个上限由系统在来宾一侧强制，宿主收不到超限的消息 [推断]，内核不为它加拒绝。
static __inline uint32_t
RkgPvPrivMsgMaxCount (uint32_t MsgBytes, uint32_t StructBytes)
{
  return (StructBytes == 0u) ? 0u : (MsgBytes / StructBytes);
}

// 虚拟机进程建分配的观测分类：RKG_ALLOC_PRIV 里两个进程相关的值各记一次观测行。回位图：
//   bit0 = Label——UMD 侧标签指针值（用户地址），内核驱动只进日志、一律不解引用。
//         微软要求虚拟机的私有数据不得含进程相关的指针与句柄；布局在共享头（不改布局），来宾用户态驱动照发。
//         内核驱动不解引用，来宾送这个值不会出错，只记日志不拒绝。
//   bit1 = F_EXCLUSIVE（0x0002）——ExclusiveVmSeq 是调用进程 GPU 地址空间 VM 的代号，来源闭环（用户态经放行的
//         0xC04 查得）；分页映入时核对独占分配的归属，不符只记 'E' 日志并按原样写。
// 非虚拟机进程返回 0：宿主的建分配行为与未加这一限制时逐字相同。两个都不拒绝——拒绝会拒掉来宾用户态驱动的正常建
// 分配（来宾的 D3D11 探针正常建分配，不能因收紧限制而失败）。
static __inline uint32_t
RkgPvAllocPrivNote (uint32_t CallerVm, uint32_t PrivFlags, uint32_t LabelNonZero)
{
  uint32_t Note = 0u;

  if (CallerVm == 0u) {
    return 0u;
  }
  if (LabelNonZero != 0u) {
    Note |= 1u;
  }
  if ((PrivFlags & RKG_ALLOC_PRIV_F_EXCLUSIVE) != 0u) {
    Note |= 2u;
  }
  return Note;
}
