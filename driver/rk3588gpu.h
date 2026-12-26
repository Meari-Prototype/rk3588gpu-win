// rk3588gpu.h：rk3588gpu.sys 内部声明——设备上下文 GPU_DEVICE、各 .c 的函数原型、寄存器访问与日志宏。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-START、KMD-DIAG-FINJ、KMD-DIAG-KLOG
//
// 包含顺序：ntddk.h → dispmprt.h（WDDM 微端口头，内部带 d3dkmddi.h → SDK shared）→ acpiioct.h → ntstrsafe.h →
// rk3588gpu_ioctl.h → csffw.h/mcupt.h → regs.h → 本文件。各 .c 只包含本文件即可。
// WDDM 类型（DXGKRNL_INTERFACE 等）经 dispmprt.h 引入；中断由 dxgkrnl 连接，本文件声明 GpuIrqInitLines 与 GpuIrqRecordResource。
#pragma once

#include <ntddk.h>
#include <dispmprt.h>
#include <acpiioct.h>
#include <ntstrsafe.h>

#include "rk3588gpu_ioctl.h"
#include "csffw.h"
#include "mcupt.h"
#include "regs.h"
#include "gpuload.h"          // 负载统计的忙 / 闲累计（GPU_LOAD；纯逻辑，由主机单测覆盖）
#include "diagrep.h"          // 诊断报告：支持表与 Control 的受理判定（RKG_DIAG_REP；主机单测 KMD-DIAG-DREP）
struct _GPU_VIDEO;            // 视频单元状态（video.h 的 GPU_VIDEO）：GPU_DEVICE 只持指针，本头不包含 video.h
struct _RKG_VID_NODE_TABLE;   // RkgRtpmHubBuild 的入参（video_calc.h 的 RKG_VID_NODE_TABLE）
#include "gpu_rtpm_calc.h"    // 整个 GPU 的运行时电源：状态结构 RKG_GPU_RTPM 与判定（纯逻辑，由主机单测覆盖）
#include "vid_ids.h"          // 视频主引擎数 RKG_VID_ENGINE_MASTER_COUNT：RKG_REPORT_NODES 按它定长
#include "rk_seg.h"           // 段号 RKG_SEG_*、RKG_PAGE_SIZE 与 RkgSegSetHasSeg：核心的显存段概念
#include "mmuwait.h"          // AS 命令的等待与 MMU 无响应标记（GPU_DEVICE.MmuWait）
#include "cpuev.h"            // 内核态 CPU 事件的适配器级状态（RKG_CPUEV_DEV 进 GPU_DEVICE 尾部）
#include "bstor.h"            // 共享后备存储的适配器级状态（RKG_BSTOR_DEV 进 GPU_DEVICE 尾部）

// ---- 版本：GPU_DRIVER_VERSION 在 gpuversion.h（取自 MSBuild 属性 Rk3588GpuVersion） -------------------------------
// 本头文件被全部源文件包含，所以不含版本号：只有报告版本的源文件自己再包含 gpuversion.h，版本号变化不触发
// 其余源文件重编。

#define GPU_POOL_TAG         'UPGr'                  // poolmon 显示 rGPU
#define GPU_POOL_SIZE        (4u * 1024 * 1024)      // 2 MiB 够用，留 4 MiB
#define GPU_POOL_SIZE_MIN    (2u * 1024 * 1024)      // 4 MiB 分不到时再试 2 MiB
#define GPU_POOL_MAX_PA      0xFFFFFFFFull           // 物理地址 < 4 GiB
#define GPU_FW_PATH_MAX      260u                    // Parameters\FirmwarePath 的 WCHAR 上限

// 上电走的路径（POWER_OFF 和拆除按它反着做）
#define GPU_PWR_NONE         0u                      // 驱动没给 GPU 上电
#define GPU_PWR_DRIVER       1u                      // 驱动侧 P1～P4（缺省）
#define GPU_PWR_ACPI         2u                      // SSDT 的 CKDV/CLKE/PWON（RK3588GPU_F_USE_ACPI）
#define GPU_PWR_MANUAL       3u                      // RK3588GPU_F_SKIP_ACPI：人手动上的电，驱动不负责下电

// ---- RKG_LOCK（KMUTEX 封装；一种类型） ----------------------------------------------------------------------------------
// KeWaitForSingleObject + KeReleaseMutex：PASSIVE 专用、天然带超时、只关普通内核 APC（与 WdfWaitLock 语义最接近，
// 仍可调用 DxgkCb 与文件 I/O）；KeInitializeMutex 无对象创建与删除。
typedef KMUTEX RKG_LOCK, *PRKG_LOCK;

FORCEINLINE VOID
RkgLockInit (_Inout_ PRKG_LOCK L)
{
  KeInitializeMutex(L, 0);
}

FORCEINLINE VOID
RkgLockAcquire (_Inout_ PRKG_LOCK L)
{
  (VOID)KeWaitForSingleObject(L, Executive, KernelMode, FALSE, NULL);   // PASSIVE
}

FORCEINLINE VOID
RkgLockRelease (_Inout_ PRKG_LOCK L)
{
  KeReleaseMutex(L, FALSE);
}

// ---- 持锁断言：名字以 Locked 结尾、原型在头里的函数入口各一行，核"调用方持着这把锁"（锁序全表在 wddmif.h 第 10 节）----
// 正式包（非 DBG）不生成代码；DBG 构建核 KMUTEX 的属主线程；主机 kshim 下查当前线程的持锁栈，没持就报
// "KSHIM-VERIFIER: lock not held" 并退出（test/kshim/kshim_sync.c 的 kshim_lock_assert_held）。L 写取地址表达式，
// 不要为它另设局部变量（非 DBG 下没人读，C4189）。Unless：Exempt 为真时不核，只给原型写明了例外的函数用。
#ifdef GPUWIN_HOST_KSHIM
#define RkgLockAssertHeld(L)                kshim_lock_assert_held((L), TRUE, __FUNCTION__, #L)
#define RkgLockAssertHeldUnless(Exempt, L)  ((Exempt) ? (VOID)0 : kshim_lock_assert_held((L), TRUE, __FUNCTION__, #L))
#else
#define RkgLockAssertHeld(L)                NT_ASSERT((L)->OwnerThread == KeGetCurrentThread())
#define RkgLockAssertHeldUnless(Exempt, L)  NT_ASSERT((Exempt) || (L)->OwnerThread == KeGetCurrentThread())
#endif

// 带超时获取：返回 BOOLEAN——只有 STATUS_SUCCESS 视为取得（STATUS_TIMEOUT 的 NT_SUCCESS() 为真，
// 按 NT_SUCCESS 判会把超时视为取得、随后 KeReleaseMutex 未持有的 mutex → bugcheck）
FORCEINLINE BOOLEAN
RkgLockAcquireTimeout (_Inout_ PRKG_LOCK L, _In_opt_ PLARGE_INTEGER Timeout)
{
  return KeWaitForSingleObject(L, Executive, KernelMode, FALSE, Timeout) == STATUS_SUCCESS;
}

// ---- 诊断计数存储（Escape 0xE01 的数据源） -----------------------------------------------------------------------------
// 计数经 wddmif.h 的 RkgDiagCountQai/RkgDiagCountDdi 内联累加（Interlocked，任意 IRQL）；ISR/DPC 的计数点与 0xE01 的读取
// 都指向这里。QAI/DDI 表容量各 64。
#define RKG_DIAG_QAI_SLOTS    64      // DXGKQAITYPE_*（0..63）各被问次数
#define RKG_DIAG_DDI_SLOTS    64      // RKG_DDI_*（wddmif.h 枚举）各被调次数
// 2.9、3.0 与 3.2 新增的十个 DDI 槽位各一个计数（下标 = ddilevel.h 的 RKG_DDI_NEWSLOT）。单独一组，不并进
// Ddi[]：那张表的下标与长度是 0xE01 的对用户态接口（RKGPU_DIAG_DDI_SLOTS = 64），加项会改 ABI。
#define RKG_DIAG_NEWDDI_SLOTS 10
// 硬件调度一族的 DDI 各一个计数（下标 = hwq.h 的 RKG_HWDDI_*；hwq.c 有与 RKG_HWDDI_COUNT 的 C_ASSERT）。
// 同 NewDdi 的理由：不进 0xE01，只进 StopDevice 的 "ddi counts" 日志行。现为 14 槽：四个建毁 DDI、提交、优先级带设置、
// 焦点通知、上下文调度设置、挂起与恢复、引擎复位与恢复、被监视栅栏的上报与调度日志的设定各一个；新增 DDI 时同时扩大
// RKG_DIAG_HWDDI_SLOTS（hwq.c 的 C_ASSERT 锁住两者）。
#define RKG_DIAG_HWDDI_SLOTS  14
#define RKG_DIAG_UNKNOWN_QAI  8       // 未知 QAI 类型表槽数（类型值 >= 64 或不认识）
// 分页计数并入 RKG_DIAG。PG_OPS = 共享头 RKGPU_DIAG_PAGING_OPS（wddmif.h 的 C_ASSERT 核对）；
// PG_SLOTS = 分页标量计数槽数（下标 = wddmif.h 的 RKG_PGC_*，留有余量，C_ASSERT(RKG_PGC_COUNT <= RKG_DIAG_PG_SLOTS)）
#define RKG_DIAG_PG_OPS       32      // DXGK_BUILDPAGINGBUFFER_OPERATION 值（0..31）各被调次数
#define RKG_DIAG_PG_SLOTS     48      // 分页标量计数（RKG_PGC_*）

typedef struct _RKG_DIAG_UNKNOWN_SLOT {
  volatile LONG       Type;           // DXGKQAITYPE_* 的原始值；0xFFFFFFFF = 空槽
  volatile LONG       Count;          // 该类型被问次数
} RKG_DIAG_UNKNOWN_SLOT;

typedef struct _RKG_DIAG {
  volatile LONG       Qai[RKG_DIAG_QAI_SLOTS];            // 每个 DXGKQAITYPE_* 被问次数
  volatile LONG       Ddi[RKG_DIAG_DDI_SLOTS];            // 每个 DDI 入口被调次数
  volatile LONG       NewDdi[RKG_DIAG_NEWDDI_SLOTS];      // 2.9、3.0、3.2 新槽位的记录桩计数（只进日志）
  volatile LONG       IsrClaimed[RK3588GPU_IRQ_COUNT];    // 3 路中断：ISR 认领（清了 INT_STAT）
  volatile LONG       IsrNotOurs[RK3588GPU_IRQ_COUNT];    // 3 路中断：STAT==0 不认领
  volatile LONG       IsrWhileOff[RK3588GPU_IRQ_COUNT];   // 3 路中断：HwOn=0 时进 ISR
  volatile LONG       Dpc;                                 // DPC 次数
  volatile LONG       NotifyInterrupt;                     // DxgkCbNotifyInterrupt 次数
  volatile LONG       EscapeBySeg[3];                      // Escape 按段计数：0x800 / 0xC00 / 0xE00
  volatile LONG       UnknownQaiTotal;                     // 未知 QAI 类型合计（表放不下也累计）
  RKG_DIAG_UNKNOWN_SLOT UnknownQai[RKG_DIAG_UNKNOWN_QAI];  // 未知 QAI 类型表（Type+次数）
  // ---- 分页与分配计数（只追加，上面字段顺序不变）------------------------------------------------------------------------
  // 分页计数：paging.c 的 RkgPgOp[] 与 14 个标量（RkgPgUpdateSeq 是日志序号，不并入）。写入口在 wddmif.h
  // （RkgDiagCountPgOp / RkgDiagCountPg / RkgDiagAddPg）；0xE01 的 paging 块由 escape.c 从这里逐项填，0xE01 布局不变。
  volatile LONG       PgOp[RKG_DIAG_PG_OPS];               // BuildPagingBuffer 按 Operation 值计数（调用次数口径，含 multipass 重调）
  volatile LONG       Pg[RKG_DIAG_PG_SLOTS];               // 分页标量计数，下标 = RKG_PGC_*：前 14 项（0xE01 前缀项）进 0xE01，其余只进日志
  // 系统上下文空包按空操作完成的次数（由 ddi.c 的 RkgNullSubmits 维护）。不进 0xE01，进日志
  volatile LONG       NullSubmits;
  // 适配器全局分配计数（只进 RKG_DIAG 与日志）。alloc.c 写；平衡判据：
  // Created = Destroyed = Freed、Opened = Closed（进程正常退出后）；本进程四项另存 RKG_PROCESS
  volatile LONG       AllocCreated;                        // CreateAllocation 建成的 RKG_ALLOC 个数
  volatile LONG       AllocDestroyed;                      // DestroyAllocation 列表里认得的句柄个数（放创建引用）
  volatile LONG       AllocFreed;                          // 引用归零、真正释放的 RKG_ALLOC 个数
  volatile LONG       AllocOpened;                         // OpenAllocation 建的设备侧引用个数
  volatile LONG       AllocClosed;                         // CloseAllocation 放掉的设备侧引用个数
  volatile LONG       AllocRejected;                       // CreateAllocation 私有数据不合格（INVALID_PARAMETER）的分配个数
  volatile LONG       AllocBadHandle;                      // Destroy/Open/Close 遇到不认识的句柄（记 'W'）
  volatile LONG       AllocResidentOn;                     // NOTIFY_RESIDENCY Resident = 1（本驱动分配）
  volatile LONG       AllocResidentOff;                    // NOTIFY_RESIDENCY Resident = 0（本驱动分配）
  volatile LONG       AllocResidencyForeign;               // NOTIFY_RESIDENCY 的 hAllocation 不是本驱动分配
  // ---- 硬件调度 DDI 计数（只追加，上面字段顺序不变；同 NullSubmits 只进日志，不进 0xE01）----------------------------------
  // 硬件调度一族的 DDI 各一个计数（下标 = hwq.h 的 RKG_HWDDI_*，名字在 hwq_calc.c）。单独一组，不并进
  // Ddi[]（那张表是 0xE01 的接口）也不并进 NewDdi[]（那里锁的是 2.9/3.0/3.2 的记录桩）；加在结构尾部，
  // 0xE01 逐项拷不受影响（escape.c 的口径：追加字段不改共享头布局）。
  volatile LONG       HwDdi[RKG_DIAG_HWDDI_SLOTS];
} RKG_DIAG;

// ---- 显示诊断接口的计数（DXGK_DISPLAY_DIAGNOSTICS_INTERFACE；实现在 dispout_diag.c）----------------------------------
// 接口交出后系统在启动适配器时查询一次；两个读法由系统在检查显示状态时调用。调用次数与拒绝、逐项失败的原因计数
// 存在这里，不进 Diag.Ddi[]：那张表是 0xE01 对用户态的接口，已满 64 项。停止设备时另起一行 "display diagnostics
// counts"（RkgDiagLogCounters）。这里只放计数，读法与接口的实现见 driver/dispout_diag.c。
typedef enum _RKG_DISP_DIAG_CAUSE {
  RKG_DISP_DIAG_C_QI_NODISPLAY = 0,   // QueryInterface：没有显示上下文（仅渲染档或 MCDM 档）
  RKG_DISP_DIAG_C_QI_VERSION,         // QueryInterface：版本不是 1
  RKG_DISP_DIAG_C_QI_BUFFER,          // QueryInterface：接口缓冲为空或小于 48 字节
  RKG_DISP_DIAG_C_ARGS,               // 读法：Context 或 pArgs 为空
  RKG_DISP_DIAG_C_SIZE,               // 读法：元素大小与 28（侵入 264）不符
  RKG_DISP_DIAG_C_POWER,              // 读法：适配器不在 D0
  RKG_DISP_DIAG_C_READ_NODISPLAY,     // 读法：没有显示上下文（接口不交出时系统不会调）
  RKG_DISP_DIAG_C_ITEM_NULL,          // 读法：某个元素指针为空，跳过该项
  RKG_DISP_DIAG_C_ITEM_FAIL,          // 读法：取快照失败，跳过该项
  RKG_DISP_DIAG_C_COUNT
} RKG_DISP_DIAG_CAUSE;

typedef struct _RKG_DISP_DIAG_DEV {
  volatile LONG QueryCalls;                         // 本 GUID 的 QueryInterface 被调次数
  volatile LONG Refs;                               // InterfaceReference 加、InterfaceDereference 减；只供诊断
  volatile LONG NonIntrCalls;                       // DxgkDdiGetDisplayStateNonIntrusive 被调次数
  volatile LONG IntrCalls;                          // DxgkDdiGetDisplayStateIntrusive 被调次数
  volatile LONG CauseSeen[RKG_DISP_DIAG_C_COUNT];   // 非 0 = 该原因已写过详情行
  volatile LONG CauseCount[RKG_DISP_DIAG_C_COUNT];  // 各原因的累计次数（含写详情的那一次）
} RKG_DISP_DIAG_DEV;

// ---- 设备上下文 --------------------------------------------------------------------------------------------------------

typedef struct _GPU_IRQ {
  ULONG               Base;          // JOB_INT_BASE 0x1000 / MMU_INT_BASE 0x2000 / GPU_INT_BASE 0x20
  ULONG               Pending;       // ISR 清掉、DPC 尚未取走的 INT_STAT 位（Interlocked）
  ULONG               Seen;          // 给等待者的粘滞位；等待者触发硬件前先清自己的位（Interlocked）
  RK3588GPU_IRQ_INFO  Info;          // GET_STATE 用的计数（ISR 写）
} GPU_IRQ;

typedef struct _GPU_POOL {
  PUCHAR              Va;            // MmAllocateContiguousNodeMemory，CPU 侧 WC 或 NOCACHE
  ULONG64             Pa;            // 连续：第 i 页 = Pa + i * 4096
  ULONG               Size;
  ULONG               Used;          // 顺序分页（bump），GpuPoolReset 整体归零
  BOOLEAN             WriteCombine;  // TRUE = PAGE_WRITECOMBINE，FALSE = PAGE_NOCACHE
} GPU_POOL;

typedef struct _GPU_FW {
  BOOLEAN             Loaded;        // 段已在池里、页表已建
  BOOLEAN             Ran;           // MCU 自上次 FW_LOAD 以来跑过（再启动前要清缓存并重拷各段）
  BOOLEAN             IfaceReady;    // GlbIn/GlbOut 可用（ReqLock 保护；DPC 看它决定访问不访问共享段）
  PUCHAR              Image;         // FW_LOAD 时拷进来的镜像副本（NonPagedPoolNx），重拷段用
  ULONG               ImageSize;
  CSF_FW_INFO         Info;          // csffw.c 解析结果
  PUCHAR              SecCpu[CSF_FW_MAX_SECTIONS];
  ULONG64             SecPa[CSF_FW_MAX_SECTIONS];
  volatile ULONG     *Shared;        // 共享段（MCU VA 0x04000000）的 CPU 指针
  ULONG               SharedSize;
  ULONG64             SharedPa;
  volatile CSF_GLB_INPUT  *GlbIn;    // 全局 input（主机写）
  volatile CSF_GLB_OUTPUT *GlbOut;   // 全局 output（固件写）
  CSF_GLB_SUMMARY     Glb;           // 控制区校验结果
  // ---- Mali 硬件性能计数器（只在 Parameters\HwCounters 为 1 时有值；环形缓冲在池里，随池与 AS0 页表一起回收） ----
  volatile ULONG     *HwcRing;       // 环形缓冲的 CPU 指针；NULL = 没有分配或没有映射进 AS0
  ULONG64             HwcRingPa;
  ULONG               HwcRingBytes;
  ULONG               HwcRingCount;  // 最近一次打开计数器时配置的样本数（2 的幂）
  ULONG               HwcSampleBytes;
  ULONG               HwcL2Slices;
  ULONG               HwcEnableMask; // 写进 perfcnt_*_enable 的物理掩码
  BOOLEAN             HwcActive;     // 最近一次全局初始化已打开计数器（ReqLock 下写；DPC 据此应答两个计数器事件）
} GPU_FW;

typedef struct _GPU_MMU {
  MCUPT               Pt;            // mcupt.c 的页表（表页来自池）
  BOOLEAN             Built;
  BOOLEAN             As0Enabled;    // AS0 已按 TRANSTAB/MEMATTR/TRANSCFG 启用
} GPU_MMU;

// GpuClockSetRuntime 拒绝调档的五个原因，同时是 GPU_DEVICE.GpuClockSkipCount 的下标。
// 每个原因单独计数，各写各自的第一次 'W'，一个原因先出现不会压掉另一个原因的第一行。
#define GPU_CLK_SKIP_BAD_MHZ   0u   // 目标不在 gpuclk.h 的档位表内
#define GPU_CLK_SKIP_NO_CRU    1u   // CRU 窗口未映射
#define GPU_CLK_SKIP_HW_STATE  2u   // HwState 不是 ON / FW_LOADED / FW_RUNNING
#define GPU_CLK_SKIP_RESET     3u   // 整卡 TDR 未收尾（Tdr.Active）或引擎正在复位（RESETTING）
#define GPU_CLK_SKIP_HWGATE    4u   // HwGate 被独占（复位、停引擎、挂起）：等待 0 取不到共享
#define GPU_CLK_SKIP_REASONS   5u   // 上面五个原因各一个计数

// 有中断上报器的节点数：节点 0（3D）与每个视频主引擎一个节点（节点 1～RKG_VID_NODE_MAX，按节点表对应在运行的单元）。
//   跟随主引擎数（vid_ids.h 的 RKG_VID_ENGINE_MASTER_COUNT）：第二引擎（vdec1 与编码核 1）不产生自己的节点，
//   完成上报按节点序走主引擎的引擎；它是数组长度与上限，报给系统的节点数是节点表的 Count
#define RKG_REPORT_NODES  (1u + RKG_VID_ENGINE_MASTER_COUNT)

// 硬件翻转队列的协商与声明结果（DSP-SCAN-HWFQ-CAP）。StartDevice 问系统一次，DRIVERCAPS 问一次系统要不要
// 排队的翻页；两处都写这里，显示一侧（入口、ISR、DPC）只读 Declared。三项每次 StartDevice 从 0 重算：
// 设备重启后不沿用上一轮。开关 Parameters\HwFlipQueue 没有或为 0 时三项恒 0，显示一侧按"没有声明"行事。
typedef struct _RKG_HWFQ_DEV {
  ULONG               OsAllows;      // 系统允许 DXGK_FEATURE_HWFLIPQUEUE（1 = 允许）；没查询时为 0
  ULONG               Declared;      // 报给系统的 MaxHwQueuedFlips：已声明为每层队列深度，未声明为 0
  ULONG               Reason;        // 声明判定的原因码 RKG_HWFQ_DECLARE_*（日志与诊断用）
} RKG_HWFQ_DEV;

// 整个 GPU 运行时电源的内核对象（gpu_rtpm.c）。状态与计数在 gpu_rtpm_calc.h 的 RKG_GPU_RTPM（GPU_DEVICE 的 GpuRtpm），
//   这里只放主机单测编译不了的类型。Lock 与 OnF0 在第一次用到时初始化一次（LockInit），之后在设备的生命期内一直有效。
typedef struct _RKG_GPU_RTPM_K {
  KSPIN_LOCK          Lock;          // 护 GpuRtpm 的请求字段、Refs 与 OnF0 的清除（"核对、置请求、排工作项"同一段临界区）
  volatile LONG       LockInit;      // 1 = Lock 与 OnF0 已初始化
  PIO_WORKITEM        Work;          // 组件 0 的切换工作项（模式不为 0 时启动设备分配，停止设备释放）
  KEVENT              OnF0;          // 通知事件：置位 = 组件在 F0。断电开始时清、上电完成时置（模式 2 取引用时等它）
  PKTHREAD            WorkThread;    // 正在执行切换工作项的线程（持 CtlLock 期间）；活跃引用据此拒绝在工作项里调用
  PCSTR               RefWhy;        // 最近一次要打开的活跃引用的来由（指向调用方的常量串，只进切换行）
  KTIMER              IdleTimer;     // 驱动自管（模式 2）的空闲计时器：到期 DPC 置"要关闭"并排切换工作项
  KDPC                IdleDpc;       // 空闲计时器的 DPC（不取 CtlLock、不访问硬件）
  volatile LONG       IdleInited;    // 1 = IdleTimer 与 IdleDpc 已初始化（只在第一次启动设备时，此后复用）
  volatile LONG       SwitchTo;      // 正在进行的切换的目标 F 状态（整卡复位等待超时的日志用）
  CHAR                SwitchSrc[48]; // 正在进行的切换的来源（同上；切换工作项写，整卡复位一侧只在写日志时读）
} RKG_GPU_RTPM_K;

// ---- 运行时电源三类组件的汇总与分派（rtpm_hub.c，GPU_DEVICE 的 RtpmHub） -----------------------------------------------
// 两个运行时电源 DDI 的计数槽（RtpmHub.Ddi）。对用户态的 0xE01 里 ddi[] 是 64 项、原有 63 项，只剩一个空位，两个 DDI
//   放不下；第一个占最后一个空位，第二个的计数放在这里，只进 StopDevice 的 "ddi counts" 日志行。
#define RKG_RTPM_DDI_SLOTS      2u
// 不支持的控制请求 GUID 的去重表容量（RtpmHub.CtlShown）：同一 GUID 只在第一次写 W 行，表满之后只计数
#define RKG_RTPM_CTL_SHOWN_MAX  8u
// "切换中"的两个域（RtpmHub.Quiet 的下标）：组件 0（gpu_rtpm.c 的 GpuRtpm.Switching）与视频节点（video_rtpm.c 的
//   Vid.RtpmSwitching）。显示组件的切换只开关 VOP2 内部的电源域，不碰 GPU 与视频单元，整卡复位不等它
#define RKG_RTPM_DOM_GPU        0u
#define RKG_RTPM_DOM_VID        1u
#define RKG_RTPM_DOM_COUNT      2u

// 三个域的执行端登记表：rtpm_hub.c 只经它分派，不点名调用三个域的函数（hub 因此不进驱动的调用大环）。device.c 的
//   AddDevice 登记一份静态常量表，设备生命期内不变。字段按用途命名，指向的函数在各字段的注释里
typedef struct _RKG_RTPM_SINKS {
  // 组件 0 的 F 状态请求（模式 1，入参已核对）：gpu_rtpm.c 的 RkgGpuRtpmSysRequest。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*GpuFState)(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG FState);
  // 整卡复位的组件 0 一段（截止时刻由调用者给，GpuNowUs 口径）：gpu_rtpm.c 的 RkgGpuRtpmTdrWait。PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) VOID (*GpuTdrWait)(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG64 DeadlineUs);
  // 视频组件 K 的 F 状态请求（入参已核对）：video_rtpm.c 的 RkgVidRtpmSysRequest。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*VidFState)(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG K, _In_ ULONG FState);
  // 整卡复位的视频一段：video_rtpm.c 的 RkgVidRtpmTdrWait。PASSIVE
  _IRQL_requires_(PASSIVE_LEVEL) VOID (*VidTdrWait)(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG64 DeadlineUs);
  // 显示组件的 F 状态请求（入参已核对）：dispout_pwr.c 的 RkgDispPwrFState。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*DispFState)(_In_opt_ struct _GPU_DEVICE *Dev, _In_ ULONG FState);
  // 控制请求的 STARTED / STOPPED（RKG_RTPM_CTL_*）：dispout_pwr.c 的 RkgDispPwrControl。不高于 DISPATCH
  _IRQL_requires_max_(DISPATCH_LEVEL) VOID (*DispControl)(_In_opt_ struct _GPU_DEVICE *Dev, _In_ ULONG State);
} RKG_RTPM_SINKS;

// 运行时电源的汇总（rtpm_hub.c）：组件表、两个 DDI 的判定与计数、控制请求记下的状态、两种查询的拒绝计数，以及整卡
//   复位等"切换中"用的两个静默事件。AddDevice 经 RkgRtpmHubInit 初始化（池已清零），之后在设备的生命期内一直有效。
//   计数与状态都用互锁操作；只有不支持的 GUID 的去重表在 Lock 下读写。执行在三个域：组件 0 → gpu_rtpm.c，显示组件 →
//   dispout_pwr.c，视频组件 → video_rtpm.c，经 Sinks 分派，调任何 sink 都不持锁
typedef struct _RKG_RTPM_HUB {
  const RKG_RTPM_SINKS *Sinks;           // AddDevice 登记，设备生命期内不变
  KSPIN_LOCK      Lock;                  // 叶级自旋锁：只护 CtlShown / CtlShownCount
  RKG_RTPM_TAB    Tab;                   // 组件表（RkgRtpmHubBuild 在发布节点数之前写；停止设备先清 Reported）
  ULONG           DispComp;              // 显示组件序；RKG_RTPM_INDEX_NONE = 没有报（建表时写，显示上下文销毁时清）
  volatile LONG   PmState;               // 控制请求记下的电源管理状态（0 未收到、1 准备启动、2 已启动、3 已停止）
  volatile LONG   CtlCount;              // 控制请求的调用次数
  volatile LONG   CtlKnown;              // 三个 dxgkrnl GUID 的次数（前 8 次写 I 行）
  volatile LONG   CtlUnknown;            // 其它 GUID 的次数
  volatile LONG   CtlInvalid;            // 空 GUID 的拒绝次数
  volatile LONG   CtlShownCount;         // 下面的去重表里已写过 W 行的 GUID 数
  uint8_t         CtlShown[RKG_RTPM_CTL_SHOWN_MAX][16];   // 已经写过 W 行的 GUID（内存布局）；表满只计数
  volatile LONG   DdiBadComp;            // F 状态请求的组件序不小于报告的组件数的拒绝次数
  volatile LONG   DdiBadF;               // F 状态不小于该组件状态数的拒绝次数（组件 0 在模式 1 时计在 GpuRtpm.DdiBadF）
  volatile LONG   Ddi[RKG_RTPM_DDI_SLOTS];   // 超出 RKG_DIAG_DDI_SLOTS 的两个运行时电源 DDI 的调用次数（wddmif.h 的 RKG_DDI_*）
  volatile LONG   PcRefused;             // POWERCOMPONENTINFO 的入参拒绝次数
  volatile LONG   PcShown;               // 入参拒绝的原因位图（1 = 长度不足、2 = 组件序越界），置过的位不再写行
  KEVENT          Quiet[RKG_RTPM_DOM_COUNT]; // 通知事件：有信号 = 该域没有切换在进行（RkgRtpmSwitchingSet 维护）
} RKG_RTPM_HUB;

// 乙类入口（RkgGpuRtpmHwEnter 的 B）：每个入口的两种拒绝原因各占一位去重
#define RKG_GPU_RTPM_B_QAI_TIMESTAMP  0u   // QueryAdapterInfo 的 DEV_QUERY TIMESTAMP_INFO
#define RKG_GPU_RTPM_B_ESC_TIMESTAMP  1u   // 0xC00 Escape 的 DEV_QUERY TIMESTAMP_INFO（用户态驱动建设备必查）
#define RKG_GPU_RTPM_B_ENGINE_CTL     2u   // Escape ENGINE_CTL
#define RKG_GPU_RTPM_B_COUNT          3u

// 断电期间按拒绝返回的入口（RkgGpuRtpmEntryRefuse 的 Entry，各自一位去重：同一入口的原因行只写第一次）
#define RKG_GPU_RTPM_ENTRY_CALIBRATE  0u   // DxgkDdiCalibrateGpuClock（不高于 DISPATCH）
// 乙类入口 B 取活跃引用失败（等 F0 超时或调用方不合规）、取到引用之后在 CtlLock 下复核硬件仍不在
#define RKG_GPU_RTPM_ENTRY_REF(B)     (1u + 2u * (B))
#define RKG_GPU_RTPM_ENTRY_RECHECK(B) (2u + 2u * (B))
#define RKG_GPU_RTPM_ENTRY_COUNT      (1u + 2u * RKG_GPU_RTPM_B_COUNT)

typedef struct _GPU_DEVICE {
  PDEVICE_OBJECT      Pdo;           // DxgkDdiAddDevice 给的物理设备对象（设备对象本身由 dxgkrnl 建）
  struct _RKG_ENGINE *Eng;           // 引擎上下文（AddDevice 分配；render.h 的 RkgEng() 取，嵌在适配器上下文内）
  DXGKRNL_INTERFACE   Iface;         // StartDevice 存的 dxgkrnl 回调表（DxgkCb* 全经它）
  HANDLE              DxgkDeviceHandle; // StartDevice 存的 DeviceHandle（DxgkCbEvalAcpiMethod/SynchronizeExecution 用）
  volatile UCHAR     *Regs;          // GPU MMIO（MmMapIoSpaceEx NOCACHE；映射本身不访问硬件）
  PHYSICAL_ADDRESS    RegsPhys;
  ULONG               RegsLen;
  volatile ULONG     *Pmu;           // PMU1 0xFD8D8000（常开域）
  volatile ULONG     *Cru;           // CRU 0xFD7C0000（常开域）
  ULONG               HwState;       // RK3588GPU_HW_*（CtlLock）
  volatile BOOLEAN    HwOn;          // GPU 寄存器可访问；ISR 读它
  BOOLEAN             IrqConnected;  // 中断可用：StartDevice bringup 成功后置 TRUE（之后经 DxgkCbSynchronizeExecution 与 ISR 互斥），StopDevice 清
  EX_RUNDOWN_REF      HwRundown;     // READ_REG/WRITE_REG/AS_DUMP/DPC 访问寄存器时持有
  ULONG               PowerPath;     // GPU_PWR_*
  ULONG               WarmPower;     // Parameters\WarmPower（非 0 = D3 温断电），StartDevice 读一次
  ULONG               PowerCycleTest; // Parameters\PowerCycleTest（1 = 接受 Escape 0x813），缺省 0，StartDevice 读一次
  ULONG               StartLeftoverHardReset; // StartLeftoverHardReset（先持久状态键、再参数键），缺省 1：残留状态软复位清不掉
                                     // 时补一次 CRU 硬复位、通过后电源域循环一次；0 = 即 BROKEN。StartDevice 读一次
  ULONG               TdrSoftResetFail; // Parameters\TdrSoftResetFail（0 或没有 = 关，缺省；1、2 = 只供测试的注入）：TDR 的软复位
                                     // 判失败，走已有的 CRU 硬复位与电源域一段；2 另让一次 CSG 挂起确认丢失（group.c 的
                                     // RkgSuspAckDropArmed），到上限升级成终止；本次开机的第一次 StartDevice 读到残留值
                                     // 时不注入（GpuReadTdrSoftResetFailSwitch）。StartDevice 读一次
  BOOLEAN             TdrSoftResetFailUsed; // 值 2 的那一次挂起确认丢失已经用掉（本次设备启动只丢一次），StartDevice 清
  ULONG               TermAckDrop; // Parameters\TermAckDrop 的原值（0 或没有 = 关，缺省；非 0 = 只供测试的注入），按位解释见
                                     // group.c 的 RkgTermAckDropDecode：[7:0] 槽掩码（0 = 自动选一槽）、[11:8] 丢该槽第几
                                     // 次同类请求（0 = 每一次）、bit16/17/18 = 丢 TERMINATE / SUSPEND / START 的确认。命中的
                                     // 确认当没到（group.c 的 RkgTermAckDropHit），复位②③ 据此只跳过记了账的槽；本次开机
                                     // 的第一次 StartDevice 读到残留值时不注入（GpuReadTermAckDropSwitch）。StartDevice 读一次
  BOOLEAN             TermAckDropUsed; // 那一次注入已经用掉（复位②③ 用过即置），StartDevice 清
  ULONG               DiagPhysAccess; // Parameters\DiagPhysAccess 的判定（escape_calc.h 的 RKG_ESC_PHYS_*）：0x811、0x812
                                     // 只在读到 REG_DWORD 1 时受理。StartDevice 的初始值；此后每笔 0x811、0x812 由
                                     // GpuDiagPhysAccessRefresh 在判定之前重读一次（运行中改值不必重启 GPU 设备）
  ULONG               DiagPhysValue;  // 上面那个值读到的最新数值（开关不是 ON 时进拒绝行，其余情况为 0）
  BOOLEAN             AcpiOn;        // PWON 返回 0 且之后没跑过 PWOF
  BOOLEAN             Leaked;        // 拆除失败：池故意不释放
  RKG_LOCK            CtlLock;       // 操作类、SetPowerState(D3)、StopDevice：一次一个（KMUTEX）
  KSPIN_LOCK          ReqLock;       // 全局接口 req 的读改写（DPC 应答 GLB_IDLE；PING；HALT）
  KSPIN_LOCK          GpuLoadLock;   // GpuLoad：调度线程记忙、GLB_IDLE 事件记闲，两处共用这一把
  GPU_LOAD            GpuLoad;       // 负载统计的忙 / 闲累计（gpuload.h；字段在 GpuLoadLock 下读写）
  GPU_IRQ             Irq[RK3588GPU_IRQ_COUNT];
  const struct _RKG_IRQ_SINKS *IrqSinks;   // hw.c 回调上层的表：AddDevice 登记（irq_sink.h），设备生命期内不变
  const struct _RKG_PG_HOOKS *PgHooks;     // vm.c / paging.c 调上层的表：AddDevice 登记（pg_hooks.h），设备生命期内不变
  const struct _RKG_CORE_HOOKS *CoreHooks; // 核心文件调显示、视频与 L4 的表：AddDevice 登记（core_hooks.h），设备生命期内不变
  ULONG               IrqCreated;    // StartDevice 在翻译后资源表里登记到的中断资源数
  KEVENT              IrqEvent;      // 同步事件：DPC 合并 Seen 后置位
  GPU_POOL            Pool;
  GPU_FW              Fw;
  GPU_MMU             Mmu;
  // AS 命令（vm.c）与清缓存（hw.c）的唯一一份实现，AS0 与用户 AS 共用。MmuWait：AS 命令的等待状态与"MMU 无响应"标记
  // （mmuwait.h），用户 AS 的命令在 Eng->AsLock 下改它。AS0 的命令有两路：MCU 窗口映射（vm.c 的 RkgMcuUpdate）在
  // 引擎运行时发 LOCK / UNLOCK，同样持 Eng->AsLock；AS0 的启用、停用与 UPDATE 只在没有用户 AS 命令能并发的阶段执行
  //（引擎停止、bringup、拆除持 CtlLock，整卡复位持 HwGate 独占）。FlushLock：GPU_CMD 清缓存与软复位共用 CLEAN_CACHES_COMPLETED /
  // RESET_COMPLETED 的等待位，二者在它下面串行。
  RKG_MMU_WAIT        MmuWait;
  RKG_LOCK            FlushLock;
  // 系统特性接口（3.2 档 DxgkCbQueryServices(DxgkServicesFeature) 交回的 DXGK_FEATURE_INTERFACE，feature.c 按它的类型读写；
  // 2.7～3.1 档不用）。StartDevice 取，StopDevice 清。存储按最大的接口结构留，feature.c 用 C_ASSERT 核对。
  ULONG64             FeatureIfaceStore[8];
  BOOLEAN             FeatureIfaceOk;
  RKG_DIAG            Diag;         // 诊断计数存储（Escape 0xE01 数据源；wddmif.h 的 RkgDiagCount* 内联访问）
  ULONG               GpuId;         // 最近一次 POWER_ON 读到的 GPU_ID
  ULONG64             ShaderPresent; // 全局初始化写 core_en_mask 用
  ULONG               McuStatus;     // 最近一次读到的 MCU_STATUS（0xFFFFFFFF = 没读过）
  BOOLEAN             McuStopFailed; // 最近一次 GpuFwPreReset 停 MCU 时 HALT 或 DISABLE 超时；GpuQuiesce 据此改做软复位
  BOOLEAN             LeftoverOn;    // 本次 StartDevice 上电前 GPU 电源域已开着（上一个适配器上下文没有断电）：上电后先停 MCU、
                                     // 软复位并核对（device.c GpuHwUpLocked）；每次 GpuHwUpLocked 开头清零
  BOOLEAN             LeftoverRecovered; // 上面的核对结论为 CLEAN；本次启动此后失败时 bringup 失败行带上说明
  BOOLEAN             LeftoverHardReset; // 残留状态恢复补过一次 CRU 硬复位（软复位超时或核对不过之后，只在
                                         // StartLeftoverHardReset 为 1 时）；同上清零
  BOOLEAN             LeftoverCycled;    // 残留状态恢复里电源域断过一次再上电（GpuHardResetPowerCycle 成功，只在
                                         // StartLeftoverHardReset 为 1 时）；同上清零
  BOOLEAN             HardCycled;        // GpuHardResetPowerCycle 成功之后还没有启动过固件：GpuOpFwStart 失败时据此写判读行，
                                         // 启动结束（成功或失败）清零
  ULONG               HardCycleAckPolls; // 上面那次电源域循环里 GPU 总线空闲应答等了几次轮询
  ULONG               GlbVersion;
  LONG                LastStatus;
  ULONG               LastIoctl;
  ULONG64             GpuCntFrq;     // GPU 一侧的时基（Hz）：GPU_TIMESTAMP 计数器与固件定时器按它换算，StartDevice 取 CNTFRQ_EL0
                                     // （CsfTimebasePick）。它不是 QPC 的频率：虚拟机监控程序下两者不等，QPC 计数不能按它换算
  // ---- 设备启动与电源簿记 ----
  LUID                AdapterLuid;   // StartDevice：DXGK_START_INFO.AdapterLuid（日志与诊断）
  BOOLEAN             Started;       // StartDevice 成功、StopDevice 清：qai.c 判"依赖硬件的类型"能否应答
  DEVICE_POWER_STATE  PowerState;    // SetPowerState 最近一次的目标（D0/D3）
  KSPIN_LOCK          DevListLock;   // DevList（CreateDevice/DestroyDevice/RkgDeviceLookup）、ProcList 与 SysHwQList；持有时只再取 RKG_HWQ.SubLock
  LIST_ENTRY          DevList;       // RKG_DEVICE.Link（render.h）
  LIST_ENTRY          ProcList;      // RKG_PROCESS.DevProcLink（render.h）：活进程表，CreateProcess 挂、DestroyProcess 摘；分页执行按它认
                                     // 记录里的 hProcess（paging.c 的 RkgPgProcLive），不解引用可能已释放的进程对象
  RKG_LOCK            PagingLock;    // 分页包在提交线程同步执行与上报的串行化（节点 0 的 fence 单调）
  // ---- 排队分页记录锁住的页表页（paging.c 第 2 节的旁表） ----
  // 记录里只带 64 位令牌：私有数据会被系统复制或重提交，字节里放指针会在副本上重复解锁。锁、MDL 与映射都在这张表里。
  KSPIN_LOCK          PgPtLock;      // 旁表与下面三个计数；持有时只碰表本身（不解锁、不建映射）
  LIST_ENTRY          PgPtList;      // RKG_PG_PTLOCK.Link（paging.c 的私有类型，按 Token 查）
  volatile LONG64     PgPtNextToken; // 令牌发放：单调递增、永不复用（0 = 没锁上）
  volatile LONG64     PgPtLocked;    // 已锁（测试直接读）
  volatile LONG64     PgPtUnlocked;  // 已解锁（测试直接读）
  volatile LONG64     PgPtInFlight;  // 在途 = 已锁 − 已解锁（设备停止时核对归零；测试直接读）
  // 批次：一份分页缓冲里的记录属于同一批。系统每换一份缓冲（含写不下之后换缓冲续写）批次号 +1；锁记下自己所属的批次。
  // 用途只有一个：设备停止时把"系统建了这份缓冲、从没提交"的记录与正在生成的这一份分开，前者一定不会再执行
  // （见 RkgPagingPtLocksDrain）。PgPtBufEnd 是上一次生成调用交回时的私有数据游标：下一次进来接着这个位置就是同一份缓冲。
  volatile LONG64     PgPtBatch;     // 当前正被生成的那一份分页缓冲的批次号（0 = 还没建过；每换一份 +1）
  volatile LONG64     PgPtBufEnd;    // 上一次生成调用交回时的私有数据游标（0 = 还没有缓冲）
  volatile LONG64     PgPtEndedBuffer;   // 生成端结束的锁数：系统建了这些分页缓冲、没有提交（每次停止累加）
  // ---- 驱动自留内存区（paging.c 第 2.9 节的 RkgPgOwn*） ----
  // 驱动自己分配的页与它的一份系统映射：页由 MmAllocatePagesForMdlEx 给出（已锁），映射只建一次、活到设备停止。
  // 呈现的目的页落在这块里时按块内映射写（不建 MDL、不借 MDL_PAGES_LOCKED），CohFlushOnMap 也在这块页上做缓存清理。
  // NULL = 没建或建失败（建立那次过的 PgOwnTried 为 1，不再重试）；调用方一律走回退。
  struct _RKG_PG_OWN *PgOwn;
  volatile LONG       PgOwnTried;    // 建立试过一次（成功与否都置 1；任意 IRQL 可读）
  // ---- 系统上下文上的硬件队列（没有任务组，提交由 CPU 执行分页命令表） ----
  LIST_ENTRY          SysHwQList;    // RKG_HWQ.SysLink（DevListLock）；调度线程据此执行延后的提交，队列随所属上下文拆除时摘链
  RKG_LOCK            SysRunLock;    // 串行化系统上下文队列的执行与拆除（KMUTEX，PASSIVE；内联提交与调度线程共用）
  volatile LONG       LastSubmittedFenceId;  // 节点 0 最近提交的 SubmissionFenceId（TDR 补报用）
  volatile LONG       LastCompletedFenceId;  // 节点 0 最近上报 DMA_COMPLETED 的 SubmissionFenceId
  volatile LONG64     Node0ProgressAt;  // 节点 0 最近一次报出 DMA_COMPLETED 或 DMA_PREEMPTED 的时刻（GpuNow100ns）；0 = 没报过。
                                        // 系统判超时看的进展标记在驱动一侧的对应，抢占的回报期限据此算（render.h）
  // 每节点的中断上报器（ddi.c 的 RkgReportCompleted / RkgReportPreempted / RkgReportPageFaulted），下标是节点序：
  //   一把最低层自旋锁护该节点"读最后上报值 → 判单调 → 上报 → 写回"四步。AddDevice 逐个 KeInitializeSpinLock。
  KSPIN_LOCK          ReportLock[RKG_REPORT_NODES];
  volatile LONG       ReportFaultRaised[RKG_REPORT_NODES];  // 页错误上报的肇事 fence 低于最后上报值、改报的次数
  UNICODE_STRING      FwPath;        // 固件 NT 路径（缺省 \SystemRoot\...\mali_csffw.bin 或 Parameters\FirmwarePath）
  WCHAR               FwPathBuf[GPU_FW_PATH_MAX];  // FirmwarePath 注册表值的副本（FwPath 指向它或缺省常量）
  PCHAR               DbgInfoStage;    // CollectDbgInfo 的 16 KiB 非分页暂存区（StartDevice 分配，Stop/RemoveDevice 释放；NULL = 不拷日志）
  // ---- GPU 时钟（StartDevice 按 Parameters\GpuClockMHz 选定；每次上电 P1 按它写 CLKSEL_CON158，见 gpuclk.h） ----
  ULONG               GpuClockMhz;     // 所选频率（gpuclk.h 表内的值；0 = 尚未选，P1 按 198 MHz 写）。750 档 CPLL 核对不过时 P1 按 594 写
  ULONG               GpuClockReq;     // 注册表原值（日志用；GpuClockHave = FALSE 时无意义）
  BOOLEAN             GpuClockHave;    // 注册表有 GpuClockMHz（类型不对也算有，按表外的值处理）
  // ---- 运行中切换频率（hw.c GpuClockSetRuntime；判定在 gpuclk.h） ----
  BOOLEAN             GpuClockStopped; // TRUE = 上一次切换读回不一致、已写回原值：本次加载不再调档
  BOOLEAN             GpuClockCpllBad; // TRUE = 最近一次 750 档核对不过（同一原因只写一行 'W'）
  ULONG               GpuClockBusy;    // CtlLock 等待 0 没取到而跳过的次数
  // 五类拒绝按原因各一个计数（下标见 GPU_CLK_SKIP_*）。每个原因第一次写 'W'，此后该原因每 1000 次写一行 'D'；
  // 本次加载已停止调档（GpuClockStopped）不并入，发现读回不一致时已写 'E'。
  volatile LONG       GpuClockSkipCount[GPU_CLK_SKIP_REASONS];
  // ---- 按负载选档（gpudvfs.h 的纯函数；device.c 的选档线程每 50 ms 一次） ----
  ULONG               GpuClockLimitMhz;    // 上限档（注册表 GpuClockMHz 选出的档）：GpuDvfs 为 1 时选档不超过它，为 0 时固定在此档
  ULONG               GpuDvfs;             // Parameters\GpuDvfs：1 = 按负载选档，0 = 固定档（缺省 1；StartDevice 读一次，
                                           // 选档线程每 1 s 重读一次，见 GpuThermalSwitchesRefresh）
  BOOLEAN             StablePower;         // SetStablePowerState 的 Enabled：TRUE = 固定为 GpuClockLimitMhz，不按负载调档
  volatile LONG       GpuClockToolMhz;     // 工具经 0xE06 设定的档（devfreq 的用户 min = max）；0 = 没有设定。选档线程按它夹取
  ULONG               GpuClockSwitch100ns; // 运行中换档的最大实测耗时（100 ns；NODEPERFDATA 的 MaxTransitionLatency，只增不减）
  PKTHREAD            DvfsThread;          // 选档线程（NULL = 没有线程；StartDevice 建、StopDevice 停）
  KEVENT              DvfsStopEvent;       // 通知选档线程退出
  KEVENT              DvfsPauseEvent;      // 置位 = 不取样、不调档（D3 期间；D0 时清零）
  ULONG64             DvfsLogDue;          // 下一行 60 s 负载汇总的时刻（100 ns）
  ULONG64             DvfsSumBusy100ns;    // 60 s 汇总窗口内各次 50 ms 取样的忙时间之和（选档线程写）
  ULONG64             DvfsSumTotal100ns;   // 同上，总时间之和
  ULONG64             DvfsSumChanges;      // 同上，忙 / 闲变化次数之和
  // ---- 温控降频（gputhermal.h 的纯函数；device.c 的选档线程每 50 ms 读温、每 1 s 调温度上限档） --------------
  volatile ULONG     *Tsadc;            // TSADC 0xFEC00000 的只读映射（StartDevice 映射、GpuUnmapAll 解映射；NULL = 没映射）
  BOOLEAN             ThermalReady;     // TRUE = 映射成功且 AUTO_CON bit0 / AUTO_SRC_CON bit5 都成立
  ULONG               ThermalTripC;     // 降频温度（注册表 GpuThermalTripC，50～85，缺省 85；StartDevice 读一次，
                                       // 选档线程每 1 s 重读一次，见 GpuThermalSwitchesRefresh）
  volatile LONG       ThermalTempDeciC; // 最近一次读数的温度（0.1 °C）；0 = 没有有效读数（qai.c 报告 0）
  volatile LONG       ThermalCapMhz;    // 温度上限档（GpuDvfsPick 的 ThermalMhz；选档线程写，qai.c 只读）
  BOOLEAN             ThermalForced;    // TRUE = 固定档的当前档是温控降下来的：恢复时逐档升回上限档，回到后清零
  ULONG64             ThermalDue;       // 下一次调温度上限档的时刻（100 ns；选档线程写）
  LONG                ThermalInvalid;   // 码值越界的读数次数（第一次写 'W'，此后每 1000 次写一行 'D'）
  volatile LONG       ThermalOsPercent; // Windows 性能百分比：AddDevice 置 100，PassiveCooling 原子写，选档线程读
  LONG                ThermalOsCapMhz;  // 上次 Windows 上限档：起线程时初始化，随后仅选档线程读写
  LONG                ThermalOsLastPercent; // 上次处理的百分比：AddDevice 置 100，随后仅选档线程读写
  volatile LONG       ThermalOsActiveCalls; // ActiveCooling 原子递增；第一次写 W，之后仅计数
  volatile LONG       ThermalOsClamped; // PassiveCooling 收到越界百分比的次数，原子递增；第一次写 W
  volatile LONG       ThermalQiVersion; // 接口版本不符次数，交出函数原子递增；第一次写 W
  volatile LONG       ThermalQiBuffer;  // 接口缓冲不够次数，交出函数原子递增；第一次写 W
  // ---- StartDevice 故障注入（Parameters\StartFailAt，缺省 0 = 关；device.c GpuReadStartFailAt） ----
  ULONG               StartFailAt;     // 低 8 位 = 注入点 1..10，bit 8 = 撤销时再模拟一次拆除超时；0 = 关
  BOOLEAN             StartFailHit;    // 本次 StartDevice 已在注入点按失败处理（只有它为 TRUE 时 bit 8 才生效）
  BOOLEAN             SimTeardownTimeout; // 撤销期间置位：GpuQuiesce 把一次 L2 下电成功报成超时（模拟，用后清零）
  // ---- 停机交回的失败注入（Parameters\HandbackFailAt，缺省 0 = 关；device.c GpuReadHandbackFailAt） ----
  ULONG               HandbackFailAt; // 0 = 关；1、2 = 停机交回的写回一步按没读回确认处理（取值见 dispout_calc.h 的 RKG_DISP_HBFAIL_*）
  // ---- 显示输出上下文（dispout.h 的 RKG_DISP）。GpuDisplay 与 Vop2Irq 都为 0 时为 NULL，显示挂钩直接返回 ----
  struct _RKG_DISP   *Disp;          // StopDevice/RemoveDevice 释放
  // ---- Mali 硬件性能计数器的实验开关（Parameters\HwCounters，StartDevice 读一次）。不是 1 时不分配、不写全局接口 ----
  ULONG               HwCounters;    // 1 = 装载固件时分配环形缓冲，全局初始化后打开计数器；其它值都按关处理
  volatile LONG       HwcRefusals[8]; // Escape 0x815 各失败原因的次数（下标 RKGPU_HWC_R_*）；同一原因只在第一次写日志
  // ---- 视频单元状态（video.h 的 GPU_VIDEO）：视频窗口的映射与视频状态。AddDevice 紧接 GPU_DEVICE 分配（NonPagedNx、
  //      清零），RemoveDevice 释放 GPU_DEVICE 之前释放；其间不为 NULL、不改指向，各路径直接解引用、不判空 ----
  struct _GPU_VIDEO  *Vid;
  // ---- 整个 GPU（组件 0）的运行时电源（gpu_rtpm.c；开关 Parameters\GpuRtpm 在 RkgVidNodesSet 里读一次） ----
  RKG_GPU_RTPM        GpuRtpm;       // 模式、F 状态、请求字段与计数（gpu_rtpm_calc.h）
  RKG_GPU_RTPM_K      GpuRtpmK;      // 锁、工作项与"在 F0"事件
  // ---- 运行时电源三类组件（整个 GPU、视频节点、显示控制器）的汇总与分派（rtpm_hub.c） ----
  RKG_RTPM_HUB        RtpmHub;       // 组件表、两个 DDI 的判定与计数、控制请求的状态、整卡复位的两个静默事件
  // 退役连续块之后的 0xE03 测试分配簿记：最近一次 F_SCANOUT_TEST 驻留的段内地址与段号（段号 0 = 没有测试分配）。
  // alloc.c 在 NOTIFY_RESIDENCY 写：先写 64 位地址、后写段号；escape.c 原子读。
  volatile LONG64     TestAllocAddr;
  volatile LONG       TestAllocSeg;
  // ---- 诊断报告（WDDM 2.4 的两个 DDI）：两个类别已打开的集合、调用次数与拒绝原因的首次标记与计数 ------------
  // 本驱动不报任何类型，两个 DDI 仍挂着（见 docs/kmd/diagnostics/diag-report/）。计数不进 Diag.Ddi[]：
  // 那张表是 0xE01 对用户态的接口，已满 64 项。
  RKG_DIAG_REP        DiagRep;
  // ---- 显示诊断接口：引用计数、两个读法的调用次数与各原因的计数（见 docs/kmd/diagnostics/display-diag/） --------
  RKG_DISP_DIAG_DEV   DispDiag;
  // ---- 3.0 起两个特性（KMD_SIGNAL_CPU_EVENT、SHARE_BACKING_STORE_WITH_KMD）的协商结果 ----
  // StartDevice 问系统允不允许打开，结果存在这里；rk3588gpu_uapi.h 的两个能力位按它置。2.7 档不问，两项恒 0。
  RKG_CPUEV_DEV       CpuEv;
  RKG_BSTOR_DEV       Bstor;
  // ---- 硬件翻转队列的协商与声明（DSP-SCAN-HWFQ-CAP）：feature.c 与 qai.c 写，显示一侧只读 ----
  RKG_HWFQ_DEV        Hwfq;
} GPU_DEVICE, *PGPU_DEVICE;

// ---- 寄存器访问（只用 READ/WRITE_REGISTER_ULONG；64 位寄存器先低后高） ---------------------------
FORCEINLINE ULONG
GpuRd (PGPU_DEVICE Dev, ULONG Off)
{
  return READ_REGISTER_ULONG((volatile ULONG *)(Dev->Regs + Off));
}

FORCEINLINE VOID
GpuWr (PGPU_DEVICE Dev, ULONG Off, ULONG Val)
{
  WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Regs + Off), Val);
}

FORCEINLINE ULONG64
GpuRd64 (PGPU_DEVICE Dev, ULONG Off)
{
  ULONG64 Lo = GpuRd(Dev, Off);
  return Lo | ((ULONG64)GpuRd(Dev, Off + 4) << 32);          // panthor_device.h gpu_read64()
}

FORCEINLINE VOID
GpuWr64 (PGPU_DEVICE Dev, ULONG Off, ULONG64 Val)
{
  GpuWr(Dev, Off, (ULONG)Val);                               // panthor_device.h gpu_write64()：先低后高
  GpuWr(Dev, Off + 4, (ULONG)(Val >> 32));
}

FORCEINLINE ULONG
GpuPmuRd (PGPU_DEVICE Dev, ULONG Off)
{
  return READ_REGISTER_ULONG(&Dev->Pmu[Off / 4]);
}

FORCEINLINE VOID
GpuPmuWr (PGPU_DEVICE Dev, ULONG Off, ULONG Val)
{
  WRITE_REGISTER_ULONG(&Dev->Pmu[Off / 4], Val);
}

FORCEINLINE ULONG
GpuCruRd (PGPU_DEVICE Dev, ULONG Off)
{
  return READ_REGISTER_ULONG(&Dev->Cru[Off / 4]);
}

FORCEINLINE VOID
GpuCruWr (PGPU_DEVICE Dev, ULONG Off, ULONG Val)
{
  WRITE_REGISTER_ULONG(&Dev->Cru[Off / 4], Val);
}

// 写完页表与段数据、写完全局 input 之后，写 AS_COMMAND / 全局门铃寄存器之前；读寄存器之后读共享内存之前
#if defined(_ARM64_)
#define GpuBarrier()  _DataSynchronizationBarrier()
#else
#define GpuBarrier()  KeMemoryBarrier()
#endif

// 计时：KeQueryInterruptTimePrecise（100 ns，任意 IRQL）
FORCEINLINE ULONG64
GpuNow100ns (VOID)
{
  ULONG64 Qpc;
  return KeQueryInterruptTimePrecise(&Qpc);
}

FORCEINLINE ULONG64
GpuNowUs (VOID)
{
  return GpuNow100ns() / 10;
}

// 负载统计的两个入口。忙由调度线程在写队列的门铃寄存器处记，闲由 GLB_IDLE 事件处理记（DPC 或轮询）。
// 两处都在 GpuLoadLock 下改 GPU_LOAD 的字段（纯逻辑在 gpuload.h），因此线程与 DPC 不会把同一段时间记两遍；
// 这里不写日志，GLB_IDLE 可能从 DISPATCH 上的 DPC 进来。PASSIVE～DISPATCH。
FORCEINLINE VOID
GpuLoadSet (PGPU_DEVICE Dev, BOOLEAN Busy)
{
  KIRQL Irql;

  KeAcquireSpinLock(&Dev->GpuLoadLock, &Irql);
  (VOID)GpuLoadMark(&Dev->GpuLoad, Busy ? 1 : 0, GpuNow100ns());
  KeReleaseSpinLock(&Dev->GpuLoadLock, Irql);
}

// ---- log.c -------------------------------------------------------------------------------------------------------
// 行格式 "[sssss.uuuuuu] L message\n"（L = E/W/I/D），ASCII；≤ DISPATCH_LEVEL 可调，ISR 里不调。
VOID GpuLogWrite(_In_ CHAR Level, _In_z_ _Printf_format_string_ PCSTR Fmt, ...);
#define GpuLog(Level, ...)  GpuLogWrite((Level), __VA_ARGS__)
// 按提交、围栏、中断频率出现的 D 行的限频（KMD-DIAG-KLOG；规则与清单见 docs/kmd/diagnostics/kernel-log/reference.md
// "限频的行"）。Nth 是这一类事件的累计次数（InterlockedIncrement 的返回值，从 1 起）：前 First 次都写，之后每
// GPU_LOG_EVERY 次写一行，行里带出 Nth，省掉的只计数。按 ULONG 比较，LONG 回绕成负数之后仍每 1024 次一行。
// 反常情形（拒绝、失败、TLB 失效没做成等）不经它，照常每次写。宏把 Nth 求值两次：实参只写已经取好的局部变量，
// 不要把 InterlockedIncrement(...) 直接写进实参。
#define GPU_LOG_EVERY 1024u
#define GpuLogSampled(Nth, First) ((ULONG)(Nth) <= (ULONG)(First) || ((ULONG)(Nth) % GPU_LOG_EVERY) == 0u)
// DriverEntry 调；记下驱动对象，存 RegistryPath 副本（服务键），读 Parameters\LiveLog 与文件轮转的两个值
// （LogFileMaxMB、LogFilesKeep）。驱动对象用于 IoOpenDriverRegistryKey 取参数键与持久状态键的位置。PASSIVE。
VOID GpuLogInit(_In_ PDRIVER_OBJECT DriverObject, _In_ PCUNICODE_STRING RegistryPath);
// 服务键 Parameters 的读写助手（替代 WdfDriverOpenParametersRegistryKey/WdfRegistry*），键的位置由
// IoOpenDriverRegistryKey 按驱动对象给出。PASSIVE；返回的句柄由调用者 ZwClose。
//   Parameters：驱动包 INF 写入的只读缺省值。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegOpenParameters(_In_ ACCESS_MASK Access, _Out_ PHANDLE Key);
//   持久状态键：驱动运行时写回的值（一次性开关写回的 0、SavedLog）。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegOpenPersistentState(_In_ ACCESS_MASK Access, _Out_ PHANDLE Key);
// 读一个允许运行时覆盖的 REG_DWORD 开关：持久状态键里的同名值（一次性开关写回的撤销值）只在参数键仍是 2 时优先，
// 参数键已不是 2 时它已过期，删掉它、读参数键（规则在 log.c）。Ex 另返回值从哪里来（*Src，可为 NULL）。
#define GPU_REG_SRC_NONE    0u   // 两处都没有，或读不出来
#define GPU_REG_SRC_PARAMS  1u   // 参数键
#define GPU_REG_SRC_STATE   2u   // 持久状态键（参数键仍是 2，或参数键判不出）
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegQueryULongSwitch(_In_z_ PCWSTR Name, _Out_ PULONG Value);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegQueryULongSwitchEx(_In_z_ PCWSTR Name, _Out_ PULONG Value,
                                                                _Out_opt_ PULONG Src);
// 把一个 REG_DWORD 写进持久状态键并刷盘；三步的结果分开返回给调用者，写值成功即返回 TRUE。
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN GpuRegWriteStateULong(_In_z_ PCWSTR Name, _In_ ULONG Value,
                                                            _Out_ NTSTATUS *OpenSt, _Out_ NTSTATUS *SetSt,
                                                            _Out_ NTSTATUS *FlushSt);
// 把一段 REG_BINARY 写进持久状态键，不刷盘（SavedLog）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegWriteStateBinary(_In_z_ PCWSTR Name,
                                                               _In_reads_bytes_(Bytes) const VOID *Data, _In_ ULONG Bytes);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegQueryULong(_In_ HANDLE Key, _In_z_ PCWSTR Name, _Out_ PULONG Value);
// REG_SZ/REG_EXPAND_SZ 原样取出（不展开环境变量），写进 Buf 并让 Out 指向它；Buf 放不下 → STATUS_BUFFER_OVERFLOW
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegQueryString(_In_ HANDLE Key, _In_z_ PCWSTR Name,
                                                          _Out_writes_bytes_(BufBytes) PWCHAR Buf, _In_ ULONG BufBytes,
                                                          _Out_ PUNICODE_STRING Out);
// 服务键自己的字符串值（不是 Parameters 子键），驱动库里 rk3588gpu.sys 的全路径在 ImagePath 里。
// 取值规则同 GpuRegQueryString；键路径没存成或不在 PASSIVE 时返回 STATUS_OBJECT_NAME_NOT_FOUND。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRegQueryServiceString(_In_z_ PCWSTR Name,
                                                                _Out_writes_bytes_(BufBytes) PWCHAR Buf, _In_ ULONG BufBytes,
                                                                _Out_ PUNICODE_STRING Out);
VOID GpuLogPersist(VOID);                                    // PASSIVE：把新内容追加进写穿文件（必要时打开）
VOID GpuLogPersistIfOpen(VOID);                              // 同上，但文件没开就不开（关机/拆除路径用）
_IRQL_requires_max_(DISPATCH_LEVEL) BOOLEAN GpuLogPersistAsync(VOID); // 只叫醒落盘线程、不等文件；FALSE = 落盘线程不在
// 风险步骤之前的落盘：上一次启动把 GPU 电源域留在开着的状态（StartDevice 的残留状态恢复读到它）时照 GpuLogPersist 同步
// 写穿，否则只叫醒落盘线程（GpuLogPersistAsync）。落盘线程不在时不写，那一次真有卡死就由下一次开机带着残留标记把这一段
// 逐步写全（set 只在 device.c 的 GpuHwUpLocked 里调）。
VOID GpuLogSetStepPersist(_In_ BOOLEAN On);
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuLogPersistStep(VOID);
// 本线程推迟同步落盘（整卡运行时电源切换在温断电、温重启前后进出，gpu_rtpm.c 的 gpuRtpmDo）：期内本线程的 GpuLogPersist /
// GpuLogPersistIfOpen 不拿文件锁、只叫醒落盘线程（逐步落盘打开时照常同步写穿）；Leave 只清本线程置的那一次，失败分支先
// 调它再照常同步写穿。任意 IRQL。
_IRQL_requires_max_(DISPATCH_LEVEL) VOID GpuLogDeferSyncEnter(VOID);
_IRQL_requires_max_(DISPATCH_LEVEL) VOID GpuLogDeferSyncLeave(VOID);
// 停落盘线程并关文件。Unload = FALSE（RemoveDevice）时等线程有上限，超时保留线程引用与文件句柄；TRUE（卸载、
// DriverEntry 失败）时等到线程退出。PASSIVE。
VOID GpuLogClose(_In_ BOOLEAN Unload);
VOID GpuLogReopen(VOID);                                     // AddDevice：清掉 RemoveDevice 置的关闭标志（驱动映像没卸载时）。PASSIVE
VOID GpuLogSaveToRegistry(VOID);                             // PASSIVE：环尾 16 KB → 持久状态键的 SavedLog
ULONG64 GpuLogTotal(VOID);
BOOLEAN GpuLogFileOpen(VOID);
ULONG64 GpuLogScanNew(_In_ ULONG64 From, _Out_ BOOLEAN *WarnOrError); // [From, 结尾) 有没有 W/E 行，返回结尾（调度线程限速落盘用）
VOID GpuLogRead(_Inout_ ULONG64 *From, _Out_writes_bytes_to_(OutLen, *Copied) PCHAR Out, _In_ ULONG OutLen,
                _Out_ ULONG *Copied, _Out_ ULONG64 *Dropped);

// ---- mem.c -------------------------------------------------------------------------------------------------------
NTSTATUS GpuPoolAlloc(_In_ PGPU_DEVICE Dev);
VOID GpuPoolFree(_In_ PGPU_DEVICE Dev);
VOID GpuPoolReset(_In_ PGPU_DEVICE Dev);
NTSTATUS GpuPoolAllocPages(_In_ PGPU_DEVICE Dev, _In_ ULONG Pages, _In_z_ PCSTR Name, _In_ ULONG GpuVa,
                           _Out_ PUCHAR *Va, _Out_ ULONG64 *Pa);
PUCHAR GpuPoolPaToVa(_In_ PGPU_DEVICE Dev, _In_ ULONG64 Pa, _In_ ULONG Len);

// ---- hw.c --------------------------------------------------------------------------------------------------------
NTSTATUS GpuMapAlwaysOn(_In_ PGPU_DEVICE Dev);
VOID GpuUnmapAll(_In_ PGPU_DEVICE Dev);
// 温控——TSADC 的只读映射与启动核对（AUTO_CON bit0、AUTO_SRC_CON bit5），以及 DATA(5) 的读数。PASSIVE。
NTSTATUS GpuThermalProbe(_In_ PGPU_DEVICE Dev);
ULONG GpuThermalReadCode(_In_ PGPU_DEVICE Dev);
// 温控门限 GpuThermalTripC 与固定档开关 GpuDvfs 在运行时生效：选档线程每 1 s 重读这两个值（device.c）。PASSIVE。
VOID GpuThermalSwitchesRefresh(_In_ PGPU_DEVICE Dev);
// 诊断开关 Parameters\DiagPhysAccess 在每笔 0x811、0x812 的判定之前重读，*State/*Value 交回这一次的结果（device.c）。
VOID GpuDiagPhysAccessRefresh(_In_ PGPU_DEVICE Dev, _Out_ PULONG State, _Out_ PULONG Value);
// 散热接口的交出函数不访问硬件；适配器上下文从 AddDevice 起有效。
NTSTATUS GpuThermalProvideInterface(_In_opt_ PGPU_DEVICE Dev, _In_ PQUERY_INTERFACE QueryInterface);
VOID GpuLogSnapshot(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR When);           // P0：PMU/CRU 只读快照
BOOLEAN GpuPrecheck(_In_ PGPU_DEVICE Dev);                              // 上电序列之后、读 GPU 寄存器之前核对 PMU/CRU 的状态
NTSTATUS GpuPowerSeqOn(_In_ PGPU_DEVICE Dev);                            // P1～P4 上电序列
NTSTATUS GpuPowerSeqOff(_In_ PGPU_DEVICE Dev);                           // 下电序列
VOID GpuClockSelect(_In_ PGPU_DEVICE Dev, _In_ NTSTATUS QuerySt, _In_ ULONG Req);  // StartDevice 读完 GpuClockMHz 后选频
VOID GpuClockLogActual(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR When);         // 按 CRU 读返回值打一行实际频率
// 运行中切换频率（不关门控；CtlLock 等待 0；HwState 必须是 ON/FW_LOADED/FW_RUNNING）。PASSIVE。
NTSTATUS GpuClockSetRuntime(_In_ PGPU_DEVICE Dev, _In_ ULONG Mhz, _Out_opt_ PULONG AppliedMhz, _Out_opt_ PULONG SelAfter,
                            _Out_opt_ PULONG DivFirst);
// WDDM 下中断由 dxgkrnl 连接，只有一个 ISR 入口；GpuIrqCreate（WdfInterruptCreate）不再使用。
struct _RKG_IRQ_SINKS;
VOID GpuIrqInitLines(_In_ PGPU_DEVICE Dev, _In_ const struct _RKG_IRQ_SINKS *Sinks);   // AddDevice：三路 Base（job/mmu/gpu）与回调上层的表
VOID GpuIrqRecordResource(_In_ PGPU_DEVICE Dev, _In_ ULONG Index, _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans); // StartDevice
VOID GpuSetHwOn(_In_ PGPU_DEVICE Dev, _In_ BOOLEAN On);
VOID GpuSetMasks(_In_ PGPU_DEVICE Dev, _In_ ULONG GpuMask, _In_ ULONG MmuMask, _In_ ULONG JobMask);
VOID GpuSetMask(_In_ PGPU_DEVICE Dev, _In_ ULONG Index, _In_ ULONG Mask);
VOID GpuArmWait(_In_ PGPU_DEVICE Dev, _In_ ULONG Index, _In_ ULONG Bits);
ULONG GpuSeen(_In_ PGPU_DEVICE Dev, _In_ ULONG Index);
NTSTATUS GpuWaitIrq(_In_ PGPU_DEVICE Dev, _In_ ULONG Index, _In_ ULONG Bits, _In_ ULONG TimeoutMs, _Out_ PULONG ByIrq);
NTSTATUS GpuPoll32(_In_ PGPU_DEVICE Dev, _In_ ULONG Off, _In_ ULONG Mask, _In_ ULONG Want, _In_ ULONG TimeoutUs,
                   _Out_ PULONG Last);
NTSTATUS GpuPollReg(_In_ volatile ULONG *Reg, _In_ ULONG Mask, _In_ ULONG Want, _In_ ULONG TimeoutUs, _In_ BOOLEAN Sleep,
                    _Out_ PULONG Last, _Out_ PULONG Polls);
VOID GpuSleepMs(_In_ ULONG Ms);
// 等一个互锁标志归 0，按截止时刻计（PASSIVE）：每轮以互锁操作读一次 *Flag，读到 0 回 TRUE；没读到 0 且 GpuNowUs() 已到
//   DeadlineUs 回 FALSE；否则 GpuSleepMs(1) 再读。上限按时间判、不按轮数：GpuSleepMs 按时钟中断取整（缺省 15.625 ms，
//   见 dispout_wb.c），按"轮数 × 1 ms"计的上限实际会放大到约 15.6 倍。最后一次睡眠可能越过截止时刻至多一个时钟节拍；
//   截止时刻已过时只读一次标志就返回。停止与挂起等"已排队"归 0 的四处用它（gpu_rtpm.c、video_rtpm.c）；整卡复位等
//   "切换中"按事件等（下面的 GpuWaitZeroEventUntil）
FORCEINLINE BOOLEAN
GpuWaitZeroUntil (_In_ volatile LONG *Flag, _In_ ULONG64 DeadlineUs)
{
  for (;;) {
    if (InterlockedCompareExchange(Flag, 0, 0) == 0) {
      return TRUE;
    }
    if (GpuNowUs() >= DeadlineUs) {
      return FALSE;
    }
    GpuSleepMs(1);
  }
}
// 写一个域的"切换中"并维护它的静默事件 RtpmHub.Quiet[Dom]（有信号 = 该域没有切换在进行；不高于 DISPATCH）。置 1：先清
//   事件、再互锁写 1（写 1 仍是完全屏障，之后读 Tdr.Active 的握手不变）；置 0：先互锁写 0、再置事件。两域的"切换中"
//   一律经它写（gpu_rtpm.c 的 GpuRtpm.Switching、video_rtpm.c 的 Vid.RtpmSwitching）
_IRQL_requires_max_(DISPATCH_LEVEL)
FORCEINLINE VOID
RkgRtpmSwitchingSet (_In_ PGPU_DEVICE Dev, _In_ ULONG Dom, _Inout_ volatile LONG *Flag, _In_ LONG V)
{
  if (V != 0) {
    KeClearEvent(&Dev->RtpmHub.Quiet[Dom]);
    InterlockedExchange(Flag, 1);
  } else {
    InterlockedExchange(Flag, 0);
    (VOID)KeSetEvent(&Dev->RtpmHub.Quiet[Dom], IO_NO_INCREMENT, FALSE);
  }
}
// 等"切换中"归 0，按截止时刻计（PASSIVE）：读到 0 回 TRUE；到截止时刻（GpuNowUs 口径）回 FALSE；否则带剩余时长等
//   静默事件 Ev（RkgRtpmSwitchingSet 维护），按事件醒，不按睡眠轮询。醒来时标志仍为 1（置 0 与置 1 交错，事件被晚到的
//   置位留成有信号）就清掉事件再等，不空转；清后回到循环头重读标志，不会丢掉在清之前已经写下的 0
_IRQL_requires_(PASSIVE_LEVEL)
FORCEINLINE BOOLEAN
GpuWaitZeroEventUntil (_In_ volatile LONG *Flag, _In_ PKEVENT Ev, _In_ ULONG64 DeadlineUs)
{
  for (;;) {
    ULONG64       Now;
    LARGE_INTEGER To;

    if (InterlockedCompareExchange(Flag, 0, 0) == 0) {
      return TRUE;
    }
    Now = GpuNowUs();
    if (Now >= DeadlineUs) {
      return FALSE;
    }
    To.QuadPart = -(LONGLONG)((DeadlineUs - Now) * 10u);
    (VOID)KeWaitForSingleObject(Ev, Executive, KernelMode, FALSE, &To);
    if (InterlockedCompareExchange(Flag, 0, 0) != 0) {
      KeClearEvent(Ev);
    }
  }
}
NTSTATUS GpuGpuReset(_In_ PGPU_DEVICE Dev, _In_ ULONG Cmd, _In_ ULONG TimeoutMs, _In_ BOOLEAN Poll, _Out_ PULONG ByIrq);
NTSTATUS GpuCruHardReset(_In_ PGPU_DEVICE Dev);                            // CRU SRST_GPU 硬复位与簿记修复（TDR）
// CRU SRST_GPU 复位线脉冲本身：HwState 不动，日志行写 "HwState <当前> -> <Next>"（TDR 与启动时的残留状态恢复共用）
NTSTATUS GpuCruPulse(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Next);
// 硬复位的电源域一段：GPU 核停下之后，GPU 总线空闲握手为闸门，电源域断一次再上电、软复位、L2 上电（hw.c）。
// 非驱动侧电源路径返回 STATUS_NOT_SUPPORTED（调用者照旧继续）；其它失败由调用者进 BROKEN，固件不启动。
NTSTATUS GpuHardResetPowerCycle(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
// 清缓存（L2/LSC clean+inv、其他 inv，100 ms）：hw.c 的同一份实现（GpuDevFlushCaches），持 FlushLock；成功写一行 'I'，超时写 'E'。
// 超时不请求复位，由调用者决定失败后的处理。PASSIVE。
NTSTATUS GpuFlushCaches(_In_ PGPU_DEVICE Dev);
// hw.c：清缓存的设备级实现（引擎不存在或不在运行时也可用）。GpuDevFlushCaches 超时只写 'E' 行。
NTSTATUS GpuDevFlushCaches(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Who);
// 同一份清缓存序列，由调用者持 Dev->FlushLock，不写日志（IRQ_TEST 的 GPU 路要在同一次持锁里改、恢复中断屏蔽）
NTSTATUS GpuDevFlushCachesLocked(_In_ PGPU_DEVICE Dev);
// vm.c：AS 命令的设备级实现（引擎不存在或不在运行时也可用）。GpuDevAsSendCmd 超时标记 MMU 无响应并经 RkgResetRequest
// 请求一次复位（引擎不在运行时该请求不起作用）。
NTSTATUS GpuDevAsSendCmd(_In_ PGPU_DEVICE Dev, _In_ ULONG As, _In_ ULONG Cmd);
NTSTATUS GpuDevAsProgram(_In_ PGPU_DEVICE Dev, _In_ ULONG As, _In_ ULONG64 Transtab, _In_ ULONG64 Memattr, _In_ ULONG64 Transcfg);
NTSTATUS GpuL2Power(_In_ PGPU_DEVICE Dev, _In_ BOOLEAN On, _In_ ULONG TimeoutUs);
VOID GpuDumpState(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);               // 失败现场：MCU/GPU/中断/故障寄存器
VOID GpuReprogramMasks(_In_ PGPU_DEVICE Dev);
VOID GpuOpL2Power(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_L2_IN *In, _Out_ RK3588GPU_L2_OUT *Out);
VOID GpuOpIrqTest(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_IRQ_TEST_IN *In, _Out_ RK3588GPU_IRQ_TEST_OUT *Out);

// ---- acpi.c ------------------------------------------------------------------------------------------------------
NTSTATUS GpuAcpiEval(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Name, _In_ ULONG ArgCount, _In_reads_opt_(ArgCount) const ULONG64 *Args,
                     _Out_ RK3588GPU_ACPI_EVAL_OUT *Out);
NTSTATUS GpuPowerDown(_In_ PGPU_DEVICE Dev, _In_ ULONG Path, _Out_writes_(4) ULONG64 *AcpiResult, _Out_ PULONG Step);
VOID GpuOpPowerOn(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_POWER_IN *In, _Out_ RK3588GPU_POWER_OUT *Out);
VOID GpuOpAcpiEval(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_ACPI_EVAL_IN *In, _Out_ RK3588GPU_ACPI_EVAL_OUT *Out);

// ---- device.c（拆装逻辑在 RkgDxgk* DDI 中）------------------------------------------------------------------------
DRIVER_INITIALIZE DriverEntry;   // 定义在 ddi.c（DxgkInitialize 骨架）
NTSTATUS GpuQuiesce(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Reason, _In_ ULONG PowerPath,
                    _Out_writes_opt_(4) ULONG64 *AcpiResult, _Out_ PULONG Step);
VOID GpuEnterBroken(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
// StartDevice 残留状态恢复的软复位之后（device.c）：开关 StartLeftoverHardReset 为 0 时核对不过即 BROKEN；为 1（缺省）时
// 核对不过先补一次 CRU 硬复位再核对，通过后电源域循环一次，仍不过或循环失败进 BROKEN。调用者持 CtlLock、HwState ON。PASSIVE。
NTSTATUS GpuLeftoverCheckLocked(_In_ PGPU_DEVICE Dev, _In_ NTSTATUS ResetSt);
// 读开关 StartLeftoverHardReset 到 Dev（先持久状态键、再参数键；没有 = 1）。StartDevice 的 GpuReadStartParams 调。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuReadStartLeftoverSwitch(_In_ PGPU_DEVICE Dev);
// DriverEntry 把本驱动的驱动对象登记给 device.c（RkgSetDriverObject）：设备接口通知（IoRegisterPlugPlayNotification）与延迟
// 工作项（IoInitializeWorkItem）以它作 IoObject 绑定本驱动映像引用；ACPI 的物理设备对象的驱动对象不对。PASSIVE，只调一次。
VOID RkgSetDriverObject(_In_opt_ PDRIVER_OBJECT DriverObject);
// 取 DriverEntry 登记的本驱动对象，供设备接口通知与延迟工作项绑定本驱动映像引用。任意 IRQL，只读。
PDRIVER_OBJECT RkgDriverObject(VOID);
// 读测试注入开关 Parameters\TdrSoftResetFail 到 Dev（0、没有或读不出 = 关；1、2 = 注入，2 保持 2，其余非 0 归一为 2）。
// 本次开机的第一次 StartDevice 读到不为 0 时按 0 处理（上一次开机留下的值不注入，写一行 W），并把本次开机记进持久状态键
// TdrSoftResetFailBoot：值只对「设定之后的那一次设备启动」生效。StartDevice 的 GpuReadStartParams 调，每次设备启动一次。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuReadTdrSoftResetFailSwitch(_In_ PGPU_DEVICE Dev);
// 读测试注入开关 Parameters\TermAckDrop 到 Dev（0、没有或读不出 = 关；非 0 = 注入，缺省 0）。本次开机的第一次 StartDevice
// 读到不为 0 时按 0 处理（上一次开机留下的值不注入，写一行 W），并把本次开机记进持久状态键 TermAckDropBoot：值只对
// 「设定之后的那一次设备启动」生效。StartDevice 的 GpuReadStartParams 调，每次设备启动一次。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuReadTermAckDropSwitch(_In_ PGPU_DEVICE Dev);
// 读启动失败注入 Parameters\StartFailAt 到 Dev，并处理上一次开机留下的值（见 device.c 的说明）。StartDevice 开头调，
// 早于其余参数；主机单测也调它。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuReadStartFailAt(_In_ PGPU_DEVICE Dev);
#ifdef GPUWIN_HOST_KSHIM
// 主机单测用：清掉“本次开机已处理”的进程内缓存，模拟 /restart-device 重跑 DriverEntry。
VOID GpuHostResetStartFailAtBootCache(VOID);
VOID GpuHostResetTdrSoftResetFailBootCache(VOID);
VOID GpuHostResetTermAckDropBootCache(VOID);
#endif
// 读停机交回的失败注入 Parameters\HandbackFailAt 到 Dev，并处理上一次开机留下的值（依据与 GpuReadStartFailAt 相同，见
// device.c 的说明）。StartDevice 开头紧跟着 GpuReadStartFailAt 调。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuReadHandbackFailAt(_In_ PGPU_DEVICE Dev);
// 读开关 Parameters\GpuPv 到 Eng->GpuPv（没有或读不出 = 1，写 0 关闭，非 0 打开）。StartDevice 的 GpuReadStartParams 调。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuReadGpuPvSwitch(_In_ PGPU_DEVICE Dev);

// ---- ddi.c：硬件翻转队列的开关（Parameters\HwFlipQueue，DriverEntry 读一次）-----------------------------------------
// DDI 表与特性表都在 DriverEntry 定，所以开关必须在 DxgkInitialize 之前读；改开关要重载驱动。读取时归一成 0 或 1，
// 其它数值按 0 处理并写一行原因。缺省不设或 0 时本模块一句日志都不记，行为与没有这个模块时相同。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHwfqReadSwitch(_In_ PCUNICODE_STRING RegistryPath);
// DriverEntry 记下的开关：Present = 有这个名字的注册表值，Value = 归一后的 0 或 1。两个出参都可空。
VOID RkgHwfqLoadValue(_Out_opt_ BOOLEAN *Present, _Out_opt_ ULONG *Value);
// ---- ddi.c：可变刷新率与周期帧通知的开关（Parameters\Vrr、Parameters\PeriodicFrame，DriverEntry 读一次） ----------
// 缺省 1（未设或读不出时取 1）；写 0 关闭；其它数值按 0 处理并写一行 W。只计算变体不读注册表，取值恒 0。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVrrReadSwitch(_In_ PCUNICODE_STRING RegistryPath);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgPfnReadSwitch(_In_ PCUNICODE_STRING RegistryPath);
// DriverEntry 记下的 Parameters\PeriodicFrame 归一取值（0 或 1；只计算变体恒 0）。
ULONG RkgDispPfnSwitchValue(VOID);
// ---- dispout_pwr.c：显示控制器电源组件的对外入口（运行时电源的 DDI（rtpm_hub.c）经登记表调它们） ----------------------------
// 系统请求显示组件进某个 F 状态：记下目标状态并排工作项，由工作项按步骤表关开窗口电源域，放锁之后调完成回调（组件标志
// DriverCompletesFStateTransition 置位，每一条请求恰好完成一次）。不能排时同步完成并写原因，不写寄存器。不持任何驱动锁；
// 不高于 DISPATCH。实现见 dispout_pwr.c。
VOID RkgDispPwrFState(_In_opt_ PGPU_DEVICE Dev, _In_ ULONG FState);
// 电源管理的 STARTED（RKG_RTPM_CTL_STARTED）与 STOPPED（RKG_RTPM_CTL_STOPPED）：STARTED 时取一次活跃引用并在全部输出都关
// 时立刻放掉；STOPPED 时当场配对，此后不再调任何运行时电源回调。不高于 DISPATCH。PASSIVE 上取引用与配对都在 PwrLock 里，
// 高于 PASSIVE 时只记状态（见 dispout_pwr.c）。
VOID RkgDispPwrControl(_In_opt_ PGPU_DEVICE Dev, _In_ ULONG Which);

// ---- fw.c --------------------------------------------------------------------------------------------------------
// StartDevice 自读固件（D0 从内存重装）（NT 路径，PASSIVE 只读，大小与 magic 校验同 FW_LOAD）后走 GpuOpFwLoad
_IRQL_requires_(PASSIVE_LEVEL) VOID GpuFwLoadFromFile(_In_ PGPU_DEVICE Dev, _In_ PCUNICODE_STRING Path,
                                                      _Out_ RK3588GPU_FW_LOAD_OUT *Out);
// 从主机侧镜像副本 Dev->Fw.Image 装载（借用副本，失败也不释放它）。HwState ON、调用者持 CtlLock。
VOID GpuOpFwLoad(_In_ PGPU_DEVICE Dev, _Out_ RK3588GPU_FW_LOAD_OUT *Out);
VOID GpuOpFwStart(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_FW_START_IN *In, _Out_ RK3588GPU_FW_START_OUT *Out);
VOID GpuOpReset(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_RESET_IN *In, _Out_ RK3588GPU_RESET_OUT *Out);
NTSTATUS GpuMcuHaltAndDisable(_In_ PGPU_DEVICE Dev, _In_ ULONG DisableTimeoutMs, _Out_ PULONG McuStatus);
// ---- 设备启停层（panthor 的 fw_pre_reset → mmu_suspend → gpu_suspend；拆除、D3 温断电与整卡复位都由这三个组合） ----
// 固件：OnHang = FALSE 时 GLB_HALT 并等 HALT，然后 JOB 屏蔽 0、MCU_CONTROL = DISABLE 并等 DISABLED；HwState FW_RUNNING →
// FW_LOADED。超时只记日志、记 Dev->McuStopFailed，返回第一个超时（panthor_fw_pre_reset 不返回失败）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuFwPreReset(_In_ PGPU_DEVICE Dev, _In_ BOOLEAN OnHang, _Out_ PULONG McuStatus);
// MMU（mmu.c）：AS0 启用着或段在用（FW_LOADED）时 GpuAs0Disable（先置 UNMAPPED，再清缓存），然后 MMU 屏蔽 0。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuMmuSuspend(_In_ PGPU_DEVICE Dev);
// GPU（hw.c）：Fast = TRUE 时 L2 下电，FALSE 时软复位；然后三组屏蔽 0、INT_CLEAR，成功时关 HwOn。失败时 HwOn 保持，
// 由调用者决定退回软复位或进 BROKEN。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuGpuSuspend(_In_ PGPU_DEVICE Dev, _In_ BOOLEAN Fast);
// 电源循环测试入口（Escape 0x813）。持 CtlLock 调与 SetPowerState 相同的 D3 与 D0 编排（Mode 0 温路径、Mode 1 冷路径），
// 中间停留 OffMs；期间提交仍然入队。开关与入参先由纯函数 RkgPsPowerCycleCheck 判，拒绝写原因。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgPowerCycleTest(_In_ PGPU_DEVICE Dev, _In_ ULONG OffMs, _In_ ULONG Mode, _Out_ RK3588GPU_POWER_CYCLE_OUT *Out);
VOID GpuFwRelease(_In_ PGPU_DEVICE Dev);
VOID GpuFwFreeImage(_In_ PGPU_DEVICE Dev);                          // 设备释放时放主机侧镜像副本（唯一的释放点）

// ---- mmu.c -------------------------------------------------------------------------------------------------------
NTSTATUS GpuMmuInit(_In_ PGPU_DEVICE Dev);
NTSTATUS GpuMmuMap(_In_ PGPU_DEVICE Dev, _In_ ULONG Va, _In_ ULONG64 Pa, _In_ ULONG Size, _In_ ULONG64 Attr);
NTSTATUS GpuAs0Enable(_In_ PGPU_DEVICE Dev);
// AS0 停用：置 UNMAPPED 并等 UPDATE，成功后再清缓存，返回第一个失败。Unmapped（可为 NULL）在 UPDATE(UNMAPPED) 成功时
// 置 TRUE，调用者据此区分"AS0 状态未知"与"AS0 已停用、缓存没有确认写回"两种失败。PASSIVE。
NTSTATUS GpuAs0Disable(_In_ PGPU_DEVICE Dev, _Out_opt_ PBOOLEAN Unmapped);
NTSTATUS GpuMcuVaToCpu(_In_ PGPU_DEVICE Dev, _In_ ULONG64 McuVa, _In_ ULONG Len, _Out_ volatile ULONG **Cpu);
NTSTATUS GpuQueryAsDump(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_AS_DUMP_IN *In, _Out_ RK3588GPU_AS_DUMP_OUT *Out);
NTSTATUS GpuQueryMcuRead(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_MCU_READ_IN *In, _Out_writes_bytes_(In->Length) PUCHAR Out);

// ---- iface.c -----------------------------------------------------------------------------------------------------
NTSTATUS GpuIfaceInit(_In_ PGPU_DEVICE Dev, _Out_ RK3588GPU_FW_START_OUT *Out);
NTSTATUS GpuIfaceGlobalInit(_In_ PGPU_DEVICE Dev, _In_ BOOLEAN Poll);
VOID GpuIfaceGlbEvents(_In_ PGPU_DEVICE Dev);
VOID GpuIfaceRequestHalt(_In_ PGPU_DEVICE Dev);
VOID GpuIfaceStop(_In_ PGPU_DEVICE Dev);
VOID GpuRingDoorbell(_In_ PGPU_DEVICE Dev, _In_ ULONG Id);
VOID GpuOpPing(_In_ PGPU_DEVICE Dev, _In_ const RK3588GPU_PING_IN *In, _Out_ RK3588GPU_PING_OUT *Out);

// ---- GpuStateName：定义在 escape.c ---
PCSTR GpuStateName(_In_ ULONG HwState);

// ---- iface.c：Mali 硬件性能计数器。只在 Dev->HwCounters 为 1 时调用；出参结构在 rk3588gpu_wddm.h --------------
struct rkgpu_esc_hwc_out;
// 固件装载时（AS0 启用之前，持 CtlLock）从池里分环形缓冲并映射进 AS0。失败只写日志，计数器保持关闭。
NTSTATUS GpuHwcMapRing(_In_ PGPU_DEVICE Dev);
// 全局初始化的 CFG 应答之后调用（PASSIVE，持 CtlLock 或 HwGate 独占）：配置并打开计数器，等应答 100 ms。
VOID GpuHwcEnable(_In_ PGPU_DEVICE Dev);
// 填 0x815 的失败结果并计数；Value 是写进日志的取值（flags、锁超时毫秒等）。同一原因只在第一次写日志。
VOID GpuHwcRefuse(_In_ PGPU_DEVICE Dev, _In_ ULONG Reason, _In_ NTSTATUS St, _In_ ULONG Value,
                  _Inout_ struct rkgpu_esc_hwc_out *Out);
// 0x815 的执行体（PASSIVE，持 CtlLock 与 HwGate 共享）：采一个样本，复制样本到 Samples，返回写出的字节数。
ULONG GpuHwcSample(_In_ PGPU_DEVICE Dev, _In_ ULONG TimeoutMs, _Inout_ struct rkgpu_esc_hwc_out *Out,
                   _Out_writes_bytes_(Cap) PUCHAR Samples, _In_ ULONG Cap);

// ---- device.c：整个 GPU 的运行时下电与上电（调用者持 CtlLock、PASSIVE；docs/kmd/power/runtime-pm/design.md） ----------
// 下电：选档线程停止换档 → 温断电。失败按设计第 4 条处理，返回时组件不是 F1 就是回到了 F0（GpuRtpm.Cur 记结果）。
// 上电：温重启 → 选档线程继续；温重启失败时收回保留的内存再冷 bringup。Source 只进切换行（system、idle、submit、ref、stop）。
// gpu_rtpm.c 经 RKG_CORE_HOOKS 的 GpuPowerOff / GpuPowerOn 调（core_hooks.h，AddDevice 登记）。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRtpmPowerOffLocked(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Source);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS GpuRtpmPowerOnLocked(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Source);

// ---- gpu_rtpm.c：整个 GPU 的运行时电源（组件 0） ------------------------------------------------------------------
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmSwitchRead(_In_ PGPU_DEVICE Dev);   // RkgVidNodesSet 里读开关一次
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmInit(_In_ PGPU_DEVICE Dev);         // 启动设备建好组件表之后
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmSuspend(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Entry);   // D3、停止设备、电源循环测试取锁之前；Entry 写进入口行
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmResume(_In_ PGPU_DEVICE Dev);       // D0 成功之后与两处"没有断电"
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmStopComplete(_In_ PGPU_DEVICE Dev); // 停止设备：补调完成回调
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmFree(_In_ PGPU_DEVICE Dev);         // 拆除时释放工作项
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmKick(_In_opt_ PGPU_DEVICE Dev); // 有留着的请求时再排一次工作项
// 系统对组件 0 的 F 状态请求（模式 1，入参已核对）：记请求、排工作项，不取 CtlLock、不访问硬件、不等待
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmSysRequest(_In_ PGPU_DEVICE Dev, _In_ ULONG FState);
// 活跃引用：只在 PASSIVE、不持任何驱动锁时调用；取引用在取锁之前，放引用在放锁之后。模式 0 什么都不做；模式 1 调
//   DxgkCbSetPowerComponentActive / Idle；模式 2 计数并在组件在 F1 时唤醒、最多等 126 ms。返回 STATUS_SUCCESS 时调用方
//   可以访问硬件，此后必须配一次 RkgGpuRtpmHwUnref；返回失败时不访问硬件、不配 Unref。Why 是常量串，只进日志
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgGpuRtpmHwRef(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmHwUnref(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
// 乙类入口（PASSIVE、允许等待、不持任何驱动锁）的取放：取活跃引用，再在 CtlLock 下复核 Eng->RtpmOff 为 0 且 HwState
//   不是 OFF_KEPT；任一步不成立时放掉引用、写一行 W（同一原因只写第一次）并返回失败，调用方不访问硬件、不配 Leave。
//   模式 0 什么都不做，返回 STATUS_SUCCESS。B 是 RKG_GPU_RTPM_B_*：两种拒绝原因按入口分开去重，每个入口各写第一次
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgGpuRtpmHwEnter(_In_ PGPU_DEVICE Dev, _In_ ULONG B, _In_z_ PCSTR Why);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmHwLeave(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why);
// 驱动自管的空闲边沿（退役推进之后，不高于 DISPATCH，调用者不持 RetireLock 与 DevListLock）：模式 2、在 F0、不忙、
//   没有活跃引用、不在停止中，且计时器没有布置着时，布置空闲计时器（RKG_GPU_RTPM_IDLE_MS）。已布置时不推后到期时间
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmIdleEdge(_In_opt_ PGPU_DEVICE Dev);
// 提交入队时（不高于 DISPATCH）：取消空闲计时器、清"要关闭"。模式不为 2 时什么都不做
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmIdleCancel(_In_opt_ PGPU_DEVICE Dev);
// 报 GPU_ENGINE_TIMEOUT 之前置"等系统复位"（判定按忙拒绝 F1）；ResumeHwEngine 成功、RestartFromTimeout 末尾清
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmHwResetAwait(_In_opt_ PGPU_DEVICE Dev);
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmHwResetDone(_In_opt_ PGPU_DEVICE Dev);
// 置"要打开"并排切换工作项（不高于 DISPATCH，不等待）。Why 为 NULL 表示提交，非 NULL 是要硬件的入口（常量串）
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmWantOn(_In_opt_ PGPU_DEVICE Dev, _In_opt_z_ PCSTR Why);
// F1 期间（Eng->RtpmOff 为 1）受理了一次提交（不高于 DISPATCH）：计 ArrivedInF1，第一次写一行，再 RkgGpuRtpmWantOn
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmSubmitInF1(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Path);
// 断电期间入口按拒绝返回时写原因（对象、HwState、模式与 F 状态），同一入口只写第一次，之后计数。任何不高于 DISPATCH
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGpuRtpmEntryRefuse(_In_ PGPU_DEVICE Dev, _In_ ULONG Entry, _In_z_ PCSTR What,
                                                               _In_ NTSTATUS St);
// 整卡复位的组件 0 一段（rtpm_hub.c 的 RkgRtpmHubTdrQuiesce 经登记表调用；已置 Tdr.Active、取 HwGate 独占之前，
//   PASSIVE）：截止时刻 DeadlineUs 由调用者给（GpuNowUs 口径，两段共用），模式 0 或不在切换中时直接返回；否则按
//   RtpmHub.Quiet[RKG_RTPM_DOM_GPU] 事件等"切换中"归 0。等到过写一行 W，到截止时刻仍不归零写一行 E 并继续
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmTdrWait(_In_ PGPU_DEVICE Dev, _In_ ULONG64 DeadlineUs);
// 整卡复位落在 F1 期间（ResetFromTimeout 持 HwGate 独占、引擎 SUSPENDED 且 RtpmOff 为 1，PASSIVE）：不读写寄存器，
//   挂起保留的组不终止；硬件队列待发表里的作业先摘到各队列的待发链（RkgHwqDrainSubmitLocked），F1 期间到达的作业再按
//   整卡复位对作业的同一处置带错退役（RkgQueueFailJobsLocked），写一行 W
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuRtpmTdrInF1(_In_ PGPU_DEVICE Dev);

// ---- rtpm_hub.c：运行时电源三类组件的汇总与分派 ------------------------------------------------------------------
// 两个运行时电源 DDI（RkgDxgkSetPowerComponentFState、RkgDxgkPowerRuntimeControlRequest）声明在 wddmif.h。
// AddDevice 调一次（池已清零）：登记三个域的执行端表 Sinks，初始化去重表的自旋锁与两个静默事件（有信号），显示组件序
//   置 RKG_RTPM_INDEX_NONE
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgRtpmHubInit(_In_ PGPU_DEVICE Dev, _In_ const RKG_RTPM_SINKS *Sinks);
// 启动设备建好节点表之后、发布节点数之前（qai.c 的 RkgVidNodesSet）：按视频开关、DisplayMode（显示开关的原值，Disp 为空
//   或 GpuDisplay 为 0 时调用者按 RKG_RTPM_DISPLAY_OFF 传入）与 GpuRtpm 建组件表，写显示组件序与三行启动日志（显示
//   开关取值不合法时另写一行 W）。返回显示组件序（RKG_RTPM_INDEX_NONE = 没有报）；显示上下文的 PwrComp 由调用者写
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgRtpmHubBuild(_In_ PGPU_DEVICE Dev, _In_ const struct _RKG_VID_NODE_TABLE *Tab,
                                                     _In_ uint32_t DispMode);
// 整卡复位等运行时电源的切换（ResetFromTimeout 已置 Tdr.Active、取 HwGate 独占之前）：组件 0 与视频两段按同一个截止
//   时刻 DeadlineUs（GpuNowUs 口径）先后等本域的静默事件，各自写自己的 W / E 行
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgRtpmHubTdrQuiesce(_In_ PGPU_DEVICE Dev, _In_ ULONG64 DeadlineUs);

// ---- engine.c：运行时电源断电完成之后重开引擎入口的 rundown（持 CtlLock、PASSIVE） ---------------------------------
// 引擎 SUSPENDED 且 RtpmOff 为 1 时，rundown 若已收掉就重开（只读缓存或只改内存的入口在断电期间放行）；其余情形不动
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgEngineRtpmRundownOpen(_In_ PGPU_DEVICE Dev);
