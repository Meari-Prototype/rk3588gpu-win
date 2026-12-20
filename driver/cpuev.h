// cpuev.h：内核态 CPU 事件（DXGK_FEATURE_KMD_SIGNAL_CPU_EVENT）的建对象判定、用途判定、适配器级状态与对象结构。
// 文档：KMD-UAPI-CPUEV
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两段：
//   * 纯判定（原因码、RkgCpuevCreateVerdict、RkgCpuEvUsageVerdict、RkgCpuEvUsageSizeVerdict、RkgCpuEvUsageTypeIs、
//     待报环的合并 RkgCpuEvRingMerge 与匹配 RkgCpuEvMatch、RkgCpuevReasonName 与 Escape 的版面）：内核与主机单测
//     （test/hosttest_core.c 的 KMD-UAPI-CPUEV 组）编同一份。实现只在 cpuev_calc.c，本段只用定宽整数，不引用 ntddk.h
//     与 rk3588gpu.h。
//   * 内核侧（状态结构、对象结构、两个 DDI 与 Escape 收口的声明、置位一侧的三个入口）：只在 _NTDDK_ 下可见。
//     RKG_CPUEV_DEV 进 GPU_DEVICE 的尾部（rk3588gpu.h 在 ntddk.h 之后包含本头，此时 LIST_ENTRY、KGUARDED_MUTEX、
//     KSPIN_LOCK、KEVENT 已可用）。
//
// 系统只在驱动报支持之后才可能调 CreateCpuEvent，所以 StartDevice 先向系统查询一次允不允许打开这个特性，结果存
// RKG_CPUEV_DEV.OsEnabled（2.7 档不查询，恒 0）。CreateCpuEvent 建一个 RKG_CPUEV 挂到适配器的链上，把对象指针
// 写回 hKmdCpuEvent；系统在销毁同步对象、进程退出、设备销毁与适配器停止时调 DestroyCpuEvent，用这个指针摘链并释放。
// 置位一侧：事件源只调 RkgCpuEvPost 把事件并进 32 项的待报环，预分配的工作项在 PASSIVE 持链的互斥量逐对象调
// DxgkCbSignalEvent。规则与依据见 docs/kmd/uapi/cpu-event/design.md。
#pragma once

#include "rk3588gpu_wddm.h"
#include "ddilevel.h"   // RKG_DDI_LEVEL：3.0 的槽位与入参类型只在 30 档及以上编译

// ---- 建对象判定的结果与拒绝原因（CreateCpuEvent、DestroyCpuEvent 与 CPUEVENTUSAGE 的 Escape 共用；每个拒绝原因一个
//      计数，日志同一原因只写第一次） ----
#define RKG_CPUEV_CREATE_OK   0u    // 参数全部合格：建对象、挂链、写回 hKmdCpuEvent
#define RKG_CPUEV_R_OS_OFF    1u    // 系统没有打开 KMD_SIGNAL_CPU_EVENT（StartDevice 查询为关）
#define RKG_CPUEV_R_ARGS      2u    // CreateCpuEvent 的入参为空
#define RKG_CPUEV_R_FLAGS     3u    // Flags.Value 不为 0：头文件里这个结构只有保留位
#define RKG_CPUEV_R_DEVICE    4u    // hKmdDevice 不是本驱动认得的设备句柄，或不属于本适配器
#define RKG_CPUEV_R_DXG_EVENT 5u    // hDxgCpuEvent 为空
#define RKG_CPUEV_R_HANDLE    6u    // hKmdCpuEvent 不是本适配器链上的对象（为空、已销毁或属于别的适配器）
#define RKG_CPUEV_R_NO_MEMORY 7u    // 对象分配失败
#define RKG_CPUEV_R_USAGE_SIZE     8u   // CPUEVENTUSAGE：PrivateDriverDataSize 不是 sizeof(结构)
#define RKG_CPUEV_R_USAGE_DEVICE   9u   // CPUEVENTUSAGE：hDevice 不是本适配器的设备
#define RKG_CPUEV_R_USAGE_HANDLE  10u   // CPUEVENTUSAGE：hKmdCpuEvent 不在链上，或对象的设备与 hDevice 不同
#define RKG_CPUEV_R_USAGE_RESERVED 11u  // CPUEVENTUSAGE：Usage[0] 含保留位
#define RKG_CPUEV_R_USAGE_TAIL    12u   // CPUEVENTUSAGE：Usage[2]～Usage[7] 不全为 0
#define RKG_CPUEV_R_COUNT         13u   // 原因码的个数（计数数组的长度）

// Usage[0] 的用途判定结果。0 = 接受（其中的种类位都是定义过的，0 表示停用这个对象）。
#define RKG_CPUEV_USAGE_OK        0u    // 与 RKG_CPUEV_CREATE_OK 同值：两个判定都用 0 表示通过

// CreateCpuEvent 的参数判定。次序固定（design.md 的 KMD-UAPI-CPUEV-CREATE 一节）：入参为空 → Flags 不为 0 → 设备认不得或不属于本适配器 →
// hDxgCpuEvent 为空。ArgsNull、DxgEventNull 为 1 表示对应字段为空，DeviceOk 为 1 表示 hKmdDevice 认得且属于本适配器。
// 返回 RKG_CPUEV_CREATE_OK 或 RKG_CPUEV_R_ARGS / R_FLAGS / R_DEVICE / R_DXG_EVENT 之一。纯函数，任意 IRQL 可调。
uint32_t RkgCpuevCreateVerdict(uint32_t ArgsNull, uint32_t FlagsValue, uint32_t DeviceOk, uint32_t DxgEventNull);
// 判定结果 / 拒绝原因的英文名（日志用；不认识的值回 "?"）。纯函数。
const char *RkgCpuevReasonName(uint32_t Reason);

// 已知 Escape D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE 的版面（48 字节，来源见 design.md 的"用途码"一节）。EscapeType 必须是
// RKG_PV_KNOWNESC_CPUEVENT_USAGE（2）；hSyncObject 由用户态填、驱动不看；hKmdCpuEvent 由系统填入建对象时驱动写回的指针。
// 本头自己定义而不是直接用 SDK 的结构：SDK 只从 WDDM 3.0 起定义这个结构，驱动要在 2.7、2.9 档也能编译。cpuev.c 在
// 3.0 起的档上用编译期断言与 SDK 的结构逐个偏移核对。
typedef struct _RKG_CPUEV_USAGE_ESCAPE {
  uint32_t EscapeType;      // D3DDDI_DRIVERESCAPETYPE，必须是 2
  uint32_t hSyncObject;     // 本进程里带 SignalByKmd 的 D3DDDI_CPU_NOTIFICATION 同步对象（用户态填，驱动不看）
  uint64_t hKmdCpuEvent;    // CreateCpuEvent 写回的 RKG_CPUEV 指针（系统填）
  uint32_t Usage[8];        // [0] 种类位集，[1] 组过滤（0 = 不过滤），[2]～[7] 保留、必须为 0
} RKG_CPUEV_USAGE_ESCAPE;

RKGPU_W_STATIC_ASSERT(sizeof(RKG_CPUEV_USAGE_ESCAPE) == 48u,
                      "D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE is 48 bytes in both 32- and 64-bit callers");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_CPUEV_USAGE_ESCAPE, hKmdCpuEvent) == 8u,
                      "D3DKMT_ALIGN64 puts hKmdCpuEvent at offset 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_CPUEV_USAGE_ESCAPE, Usage) == 16u, "Usage starts at offset 16");

// CPUEVENTUSAGE 的用途判定（design.md 的 KMD-UAPI-CPUEV-USAGE 一节）：Usage[0] 含保留位 → RKG_CPUEV_R_USAGE_RESERVED；
// Usage[2]～Usage[7] 不全为 0 → RKG_CPUEV_R_USAGE_TAIL；其余（含 Usage[0] 为 0）→ RKG_CPUEV_USAGE_OK。
// Usage0 是 Usage[0]，Tail 指向 Usage[2]、TailCount 是其后元素的个数（本结构是 6）。纯函数，任意 IRQL 可调。
uint32_t RkgCpuEvUsageVerdict(uint32_t Usage0, const uint32_t *Tail, uint32_t TailCount);
// 已知 Escape CPUEVENTUSAGE 的长度判定：只有等于 sizeof(RKG_CPUEV_USAGE_ESCAPE) 才接受（系统只核下限，驱动按设计取相等）。
// 返回 RKG_CPUEV_USAGE_OK 或 RKG_CPUEV_R_USAGE_SIZE。纯函数。
uint32_t RkgCpuEvUsageSizeVerdict(uint32_t Size);
// 已知 Escape 的私有数据是不是 CPUEVENTUSAGE：长度够读出类型字段（开头 4 字节）且 Type 为 2 才返回 1。
// 返回 0 时调用方按其余已知 Escape 处理（安全虚拟机的分类与信封校验照旧）。纯函数。
uint32_t RkgCpuEvUsageTypeIs(uint32_t DataSize, uint32_t Type);

// ---- 待报环：事件源（组故障、页错误、引擎复位、CPUEV_FIRE）不访问对象链，只把 (种类, 目标, 组号) 并进这个小环，
//      再由工作项在 PASSIVE 逐项与链上的对象匹配。环由自旋锁保护（事件源可在 DISPATCH 调），合并在纯函数里。 ----
#define RKG_CPUEV_RING_CAP     32u      // 环的项数（满了合并为一项，见 RkgCpuEvRingMerge）
#define RKG_CPUEV_TARGET_ALL   0ull     // Item.Target = 0 = 全部目标（引擎复位用；其余种类写设备或进程指针）
#define RKG_CPUEV_GROUP_ANY    0xFFFFFFFFu   // Item.Group = 任意组：只出现在环满收缩成的那一项，组过滤一律放过。组号是
                                             // 0x1000 加递增序号，取到这个值要先建四十多亿个组

// 环里的一项。Target 的意义按 Kind：GROUP_FAULT、PAGE_FAULT 是 RKG_PROCESS 指针，DEBUG 是 RKG_DEVICE 指针，
// RESET 与 DISPLAY_CHANGE 恒 0（全部）。Group 只有 GROUP_FAULT 用（组的日志编号），其余种类写 0。环满收缩成的那一项例外：Kind 是
// 环里全部种类位的并集，Target 是全部，Group 是任意组。
typedef struct _RKG_CPUEV_RING_ITEM {
  uint32_t Kind;        // RKG_CPUEV_KIND_* 的一位（收缩项：几位的并集）
  uint32_t Group;       // 组号（GROUP_FAULT）；其余种类 0；收缩项 RKG_CPUEV_GROUP_ANY
  uint64_t Target;      // 进程或设备指针；RKG_CPUEV_TARGET_ALL = 全部
} RKG_CPUEV_RING_ITEM;

RKGPU_W_STATIC_ASSERT(sizeof(RKG_CPUEV_RING_ITEM) == 16u, "the pending ring item is 16 bytes");

// 把 New 并进 Ring（Count 项，容量 RKG_CPUEV_RING_CAP），回新的项数。次序：
//   1. 环里已有一项覆盖 New（种类位含 New 的种类、目标相同或是全部、组号相同或是任意组）→ 不入环，项数不变：
//      工作项按那一项置位时，New 会置位的对象一个不少。同一进程的页错误风暴因此只占一格。
//   2. 未满 → 追加。
//   3. 满了 → 整个环收缩为一项：全部项与 New 的种类位的并集、全部目标、任意组。环里的项还没有交给工作项（工作项
//      一次取空整个环），收缩只能多报（别的进程、别的组也被叫醒），不丢任何一种已经到达的事件。
// 纯函数，任意 IRQL 可调。
uint32_t RkgCpuEvRingMerge(RKG_CPUEV_RING_ITEM *Ring, uint32_t Count, const RKG_CPUEV_RING_ITEM *New);

// 环里的一项要不要置位这个对象（design.md 的 KMD-UAPI-CPUEV-USAGE 一节的匹配规则，次序固定）：
//   1. Kinds 与 Kind 没有共同的位（含 Kinds 为 0 = 停用）→ 不置位。
//   2. 目标：All = 1（全部）→ 匹配；否则 TargetSame 为 1（事件的目标指针与对象的相同）才匹配。
//   3. 组号：GroupFilter 为 0（不过滤）或 Group 为 RKG_CPUEV_GROUP_ANY → 匹配；否则 Group 必须等于 GroupFilter。
// 返回 1 = 置位这个对象。纯函数，任意 IRQL 可调。
uint32_t RkgCpuEvMatch(uint32_t Kinds, uint32_t GroupFilter, uint32_t Kind, uint32_t TargetSame, uint32_t All, uint32_t Group);

// 把环里的一项与一个对象的两个指针比一遍，再交给 RkgCpuEvMatch。事件的目标按种类解释：GROUP_FAULT（组故障）与
// PAGE_FAULT（页错误）是进程指针，DEBUG（CPUEV_FIRE）是设备指针，RESET 与 DISPLAY_CHANGE（显示口变化）
// 不看目标（全部对象）。Device、Process 是对象
// 上的两个指针的值（只比较），Target 是环里那一项的 Target。返回 1 = 置位这个对象。纯函数，任意 IRQL 可调。
uint32_t RkgCpuEvObjectMatch(uint32_t Kinds, uint32_t GroupFilter, uint32_t Kind, uint64_t Device, uint64_t Process,
                             uint64_t Target, uint32_t Group);

// 内核侧的判据是"这个编译单元有完整的内核头"（照 bstor.h 的 _NTDDK_ 用法）：驱动源文件经 rk3588gpu.h 包含 ntddk.h，
// 此时 _NTDDK_ 已定义；纯函数文件 cpuev_calc.c（内核与主机两处都编）与主机单测没有 ntddk.h，这一整段跳过。
#if defined(_NTDDK_)

// rk3588gpu.h 稍后定义的 GPU_DEVICE 与 render.h 稍后定义的两个簿记对象：本头被 rk3588gpu.h 先包含，只能前向声明。
struct _GPU_DEVICE;
struct _RKG_DEVICE;
struct _RKG_PROCESS;

#define RKG_CPUEV_MAGIC 0x45474B52u   // 'R','K','G','E'（RKG_CPUEV.Magic；与 RKG_DEVICE_MAGIC、RKG_CONTEXT_MAGIC 都不同）

// 一个系统 CPU 事件对象对应一个 RKG_CPUEV。挂在 RKG_CPUEV_DEV.List 上，DestroyCpuEvent 摘链后释放。
// 不加设备引用：对象可能比设备活得久（系统保证在适配器停止时代为销毁），Device 与 Process 只用来匹配事件源给的
// 指针，不解引用。Kinds、GroupFilter 由已知 Escape CPUEVENTUSAGE 写（RkgCpuEvUsageEscape），Signals 由工作项递增。
// Process 是建对象时那个设备的进程（只比较，不解引用、不加引用）。
typedef struct _RKG_CPUEV {
  LIST_ENTRY            Link;          // Dev->CpuEv.List
  uint32_t              Magic;         // RKG_CPUEV_MAGIC
  HANDLE                hDxgCpuEvent;  // 系统在 CreateCpuEvent 里给的对象（DxgkCbSignalEvent 的 hEvent）
  struct _RKG_DEVICE   *Device;        // CreateCpuEvent 的 hKmdDevice（只比较、不解引用，不加设备引用）
  struct _RKG_PROCESS  *Process;       // 该设备的进程（PAGE_FAULT 的匹配目标；只比较、不解引用）
  volatile LONG         Kinds;         // RKG_CPUEV_KIND_* 位（Usage[0]；0 = 还没收到用途，不置位）
  uint32_t              GroupFilter;   // Usage[1] 的组过滤器（0 = 不过滤）
  volatile LONG64       Signals;       // 累计置位次数（DestroyCpuEvent 的日志行）
} RKG_CPUEV;

// 置位失败的原因码去重表（工作项是唯一的写者：同一时刻至多一个在跑）。
#define RKG_CPUEV_SIGNAL_FAIL_SLOTS  8u

typedef struct _RKG_CPUEV_DEV {
  ULONG          OsEnabled;                  // 1 = 系统允许驱动打开这个特性（StartDevice 查询一次；2.7 档不查询，恒 0）
  volatile LONG  Refused[RKG_CPUEV_R_COUNT]; // 各拒绝原因的累计次数（RkgCpuevNoteRefusal）；日志同一原因只写第一次
  LIST_ENTRY     List;                       // RKG_CPUEV 链；StartDevice 清空
  KGUARDED_MUTEX Lock;                       // 护 List 与各对象的字段（StartDevice 初始化；只在 PASSIVE 取，叶子锁）
  // ---- 待报环与工作项（RkgCpuEvPost 可在 DISPATCH 调，只用 RingLock 这把自旋锁） ----
  KSPIN_LOCK     RingLock;                   // 护下面四项与 Stopping（任意 IRQL；叶子锁，持它时不写日志、不取别的锁）
  RKG_CPUEV_RING_ITEM Ring[RKG_CPUEV_RING_CAP];   // 待报项（RkgCpuEvRingMerge 合并）
  ULONG          RingCount;                  // 环里的项数
  LONG           Queued;                     // 1 = 工作项在排队或正在执行（同一时刻至多一个）
  LONG           StopPosts;                  // 停止中之后到达的 Post 次数（只计数，不排队）
  ULONG          NoWorkCount;                // 没有工作项时到达的 Post 次数（只计数，StopDevice 的计数行写出）
  KEVENT         Idle;                       // 置位 = 没有工作项在排队或执行（StopDevice 不设超时地等它）
  PIO_WORKITEM   WorkItem;                   // 预分配的工作项；NULL = 没有（分配失败或已停止）
  volatile LONG  Stopping;                   // 1 = StopDevice 已经开始：RkgCpuEvPost 不再排队
  LONG           Started;                    // 1 = RkgCpuevStartDev 已做过（StopDevice 据此判要不要等）
  LONG           FailStatus[RKG_CPUEV_SIGNAL_FAIL_SLOTS];   // 置位失败的状态码（工作项写）
  LONG           FailCount[RKG_CPUEV_SIGNAL_FAIL_SLOTS];    // 各状态码的次数
  LONG           FailSlots;                  // FailStatus/FailCount 用了几格
  LONG           FailOther;                  // 表格满了之后的新状态码次数（只计数）
} RKG_CPUEV_DEV;

// ---- 入口（cpuev.c 实现） ----------------------------------------------------------------------------------------
// 3.0 起恒挂在初始化表上：系统没有打开特性时写原因返返回 STATUS_NOT_SUPPORTED，参数不合格写原因回
// STATUS_INVALID_PARAMETER，成功建对象、挂链、写回 hKmdCpuEvent 并写一行 'I'。PASSIVE。
#if RKG_DDI_LEVEL >= 30
NTSTATUS APIENTRY RkgDxgkCreateCpuEvent(_In_ HANDLE hAdapter, INOUT_PDXGKARG_CREATECPUEVENT pArgs);
NTSTATUS APIENTRY RkgDxgkDestroyCpuEvent(_In_ HANDLE hAdapter, _In_ HANDLE hKmdCpuEvent);
#endif
// 已知 Escape D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE（类型 2）的收口，由 RkgDxgkEscape 在信封校验之前调用（安全虚拟机
// 发来的类型 2 也走这里）。Device 是分发层用 RkgDeviceLookup 认出的 hDevice，认不出为 NULL。PASSIVE；检视链时持
// Dev->CpuEv.Lock。返返回 STATUS_SUCCESS（收下用途）或 STATUS_INVALID_PARAMETER（长度、设备、对象或用途不合格）。
NTSTATUS RkgCpuEvUsageEscape(_In_ struct _GPU_DEVICE *Dev, _In_ struct _RKG_DEVICE *Device,
                             _In_ const DXGKARG_ESCAPE *pEscape);
// 记一次拒绝（InterlockedIncrement），回这个原因累计的次数（1 = 第一次，调用方写全行）。Reason 越界返回 0。
LONG RkgCpuevNoteRefusal(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG Reason);
// 链上还挂着几个对象（持互斥量数一遍）。StopDevice 用它的返返回值决定写不写"还有对象没销毁"那一行。PASSIVE。
ULONG RkgCpuevCount(_In_ struct _GPU_DEVICE *Dev);

// ---- 置位一侧（cpuev.c；对象链只在工作项里访问） ------------------------------------------------------------------
// 事件源调用的唯一入口：把 (Kind, 目标, 组号) 并进待报环，环非空且没有工作项在排队时排一个。不取对象链的互斥量、
// 不分配内存、不写日志（没有工作项时只计数）。可在 DISPATCH 及以下调、可持别的锁调。停止中（Stopping = 1）
// 时只计 StopPosts、不排队。Target 的意义按 Kind：GROUP_FAULT、PAGE_FAULT 是 PRKG_PROCESS，DEBUG 是 PRKG_DEVICE，
// DISPLAY_CHANGE 是 NULL（全部对象），
// RESET 不看（传 NULL，匹配全部对象）。
VOID RkgCpuEvPost(_In_ struct _GPU_DEVICE *Dev, _In_opt_ VOID *Target, _In_ ULONG Kind, _In_ ULONG Group);
// 设备启动：初始化链、互斥量、待报环、空闲事件与失败去重表，分配并初始化工作项。PASSIVE（StartDevice 调）。
VOID RkgCpuevStartDev(_In_ struct _GPU_DEVICE *Dev);
// 设备停止：置停止中、不设超时地等在跑或排队的工作项返回，再反初始化并释放工作项；剩下的待报项丢弃并计数。PASSIVE，
// 不持 Dev->CpuEv.Lock（StopDevice 与 RemoveDevice 的最后处理都调，重复调用是空操作）。
VOID RkgCpuevStopDev(_In_ struct _GPU_DEVICE *Dev);

#endif // _NTDDK_
