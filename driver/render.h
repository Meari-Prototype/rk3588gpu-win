// render.h：第 1 段（panthor 核心移植）的内核对象、锁与跨模块原型。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH、KMD-MEM-VM、KMD-RCV-TDR、VID-MMU-SHAD
//
// 对象语义对应 Linux panthor（drivers/gpu/drm/panthor，SPDX GPL-2.0 or MIT，Copyright 2023 Collabora ltd. 等）里的同名对象：
// RKG_ENGINE ≈ panthor_device + panthor_scheduler，RKG_BO ≈ panthor_gem_object，
// RKG_VM ≈ panthor_vm，RKG_GROUP/RKG_QUEUE/RKG_JOB ≈ panthor_group/panthor_queue/panthor_job。本文件只有声明，不抄代码。
//
// 约定：
//  - heap.c 与 reset.c 内部用的对象在这里仅给不完整类型（RKG_HEAP_POOL），布局由 heap.h 定，
//    跨模块仅通过本文件的函数原型使用它。
//  - 纯逻辑库（vamap、jobseq）的类型在这里不出现：用 PVOID 字段，注释写明装什么，由各自的 .c 转换。
//  - 结果码：内核一律用 NTSTATUS 名字（STATUS_*），数值与 rk3588gpu_uapi.h 的 RKGPU_ST_* 相同（那里有编译期断言）。
//  - 包含顺序：rk3588gpu.h（ntddk/dispmprt/第 0 段）→ rk3588gpu_uapi.h → ureq.h → 本文件。第 1 段的 .c 仅包含本文件。
//  - 进程页表与用户 VA 归 VidMm：本文件仅记录 AS、根表的物理地址与进程的预留区，
//    GPU 内核驱动仅在预留区内建自己的叶表，不自建 VidMm 的页表。
//  - 视频上下文（节点表中的节点 1 及以上）不建组，NodeOrdinal 取系统请求的节点序。
#pragma once

#include "rk3588gpu.h"
#include "rk3588gpu_uapi.h"
#include "ureq.h"
#include "vmpolicy.h"        // 半虚拟化开关与观测日志的纯判定（device.c、qai.c、paging.c、ddi.c 用同一份）
#include "mmuwait.h"         // AS 命令的等待与 MMU 无响应标记（GPU_DEVICE.MmuWait；vm.c、paging.c 与主机单测用同一份）
#include "resvlink.h"        // 预留区可达挂起门的判定结果与原因（group.c、submit.c 共用）
#include "pfscene.h"         // 页错误转储的纯函数与类型（RKG_PFS_TARGET、RKG_PFS_READ；submit.c、vm.c 与主机单测用同一份）
#include "killplan.h"        // 杀组的原因（RkgGroupKillLocked 的入参）与杀组之后的上报判定

// =====================================================================================================================
// 1. 常量
// =====================================================================================================================

#define RKG_POOL_TAG             'GKRr'     // poolmon 显示 rRKG（第 1 段对象；第 0 段是 rGPU）

// GPU_INFO 用到、第 0 段 regs.h 没有的寄存器（照 panthor_gpu_regs.h，SPDX GPL-2.0 or MIT，Copyright 2026 ARM Limited；
// regs.h 第 1 段不动，所以放这里，名字加 RKG_ 前缀免得与 regs.h 将来的定义冲突）
#define RKG_GPU_TIMESTAMP_OFFSET       0x088u   // 64 位
#define RKG_GPU_TIMESTAMP              0x098u   // 64 位，计数器：高-低-高读法（panthor_device.h gpu_read64_counter）
#define RKG_GPU_THREAD_MAX_WORKGROUP   0x0A4u
#define RKG_GPU_THREAD_MAX_BARRIER     0x0A8u
#define RKG_GPU_THREAD_FEATURES        0x0ACu
#define RKG_GPU_TEXTURE_FEATURES(n)    (0x0B0u + (n) * 4u)

#define RKG_MAX_CSG_SLOTS        8u         // 静态槽表大小；实际用 Eng->CsgSlotCount = min(group_num, 16, 8)
#define RKG_PRIO_BAND_COUNT      4u         // = DXGK_SCHEDULING_PRIORITY_BAND_COUNT（hwq.c 有 C_ASSERT）
#define RKG_PRIO_PROCS_MAX       1024u      // Parameters\PriorityProcesses（REG_MULTI_SZ）原样字节数上限（含收尾双 NUL）
#define RKG_MAX_CS_PER_CSG       RKGPU_MAX_QUEUES_PER_GROUP     // 8
// CreateContext / CreateHwContext 的 WDDM 组准入门上限（ddi.c 与 hwq.c 共用）。
// 64 = 8 槽 × 8 倍——每组内核 BO（挂起缓冲 ×2 + 每队列接口页与 ring + syncobjs）约 ≤ 200 KiB，64 组 ≤ ~13 MiB
// 非分页/MCU 窗口放得下，且是开发板压测上限（12～16 上下文）的 4 倍余量
#define RKG_WDDM_GROUP_LIMIT     64u
#define RKG_MAX_CSG_PRIO         0xFu       // panthor_sched.c MAX_CSG_PRIO：槽数上限 = MAX_CSG_PRIO + 1
#define RKG_CSF_UNPRESERVED_REGS 4u         // panthor_fw.c CSF_UNPRESERVED_REG_COUNT
#define RKG_WATCHDOG_MS          12000u     // panthor_fw.c ping 周期
#define RKG_JOB_TIMEOUT_MS       5000u      // 缺省作业超时（注册表 Parameters\JobTimeoutMs）
#define RKG_TIME_SLICE_MS        50u        // 时间片轮转缺省 tick（注册表 Parameters\TimeSliceMs；0 = 关轮转）
#define RKG_STALL_KICK_MS        10u        // 队列停滞时写全局门铃寄存器（doorbell 0）的周期（注册表 Parameters\StallKickMs；0 = 关）
#define RKG_SCHED_IDLE_WAKE_MS   10000u     // 调度线程没有截止时刻可等时，主循环至多睡这么久再醒一次
#define RKG_ENGINE_START_MS      1000u      // 旧缺省；当前无使用者，ENGINE_CTL 的 timeout_ms 统一夹到 4000 ms（engine.c）
#define RKG_ENGINE_STOP_MS       2000u      // 同上，当前无使用者
#define RKG_ENGINE_RESET_MS      3000u      // 同上，当前无使用者

// 调度线程唤醒原因（Eng->WakeReasons，EvtLock 保护；RkgEngineWake 置位，RkgEngineTakeEvents 取走）
#define RKG_WAKE_JOB             0x00000001u   // JOB 中断：CSG 位 / GLOBAL 位在 PendingJob
#define RKG_WAKE_MMU             0x00000002u   // MMU 中断：AS 故障位在 PendingMmu
#define RKG_WAKE_WATCHDOG        0x00000004u   // 看门狗到期：该 ping 了
#define RKG_WAKE_RESET           0x00000008u   // 复位请求（Eng->ResetPending）
#define RKG_WAKE_FENCE           0x00000010u   // 退役表项全部完成：推进退役表
#define RKG_WAKE_SUBMIT          0x00000020u   // 有新作业入队
#define RKG_WAKE_RELEASE         0x00000040u   // 组释放链非空
#define RKG_WAKE_PREEMPT         0x00000100u   // PreemptCommand 记了抢占请求（Eng->PreemptReq）
#define RKG_WAKE_FOCUS           0x00000200u   // NotifyFocusPresent 置了焦点标志（Eng->FocusPresent），本轮做一次让出检查
#define RKG_WAKE_SUSPEND         0x00000400u   // SuspendContext 发了 CSG SUSPEND / ResumeContext 清了标记，调度线程处理挂起或重绑
#define RKG_WAKE_BINDWATCH       0x00000800u   // 未绑槽看护到期：有组的作业等绑槽已满 RKG_BIND_WATCH_MS

// 组状态（RKG_GROUP.State，SchedLock）
#define RKG_GROUP_CREATED        0u
#define RKG_GROUP_ACTIVE         1u
#define RKG_GROUP_TERMINATED     2u
#define RKG_GROUP_DEAD           3u         // 复位后槽已清空，等用户 GROUP_DESTROY
#define RKG_GROUP_SUSPENDED      4u         // SUSPEND ack 后离槽（Slot = -1），簿记全留；有作业时 RESUME 重进槽。内部值，非 ABI

// 内核 BO / 内核映射的 GPU 属性（取值同 uapi 的 VM_BIND_OP_MAP_*，vm.c 一套代码处理）
#define RKG_KBO_READONLY         RKGPU_PANTHOR_VM_BIND_OP_MAP_READONLY
#define RKG_KBO_NOEXEC           RKGPU_PANTHOR_VM_BIND_OP_MAP_NOEXEC
#define RKG_KBO_UNCACHED         RKGPU_PANTHOR_VM_BIND_OP_MAP_UNCACHED
// 驱动内部的属性位（不在 uapi 里，与上面三位和 OP_TYPE_MASK 都不重叠）：缓存映射的页表项改为不共享（SH = 0），
// 用于 heap context（heap.c 文件头差别 11，照 kbase 不带 BASE_MEM_COHERENT_LOCAL 的分配）
#define RKG_KBO_NONSHARE         0x100u

// =====================================================================================================================
// 2. 对象
// =====================================================================================================================

typedef struct _RKG_ENGINE    RKG_ENGINE,  *PRKG_ENGINE;
typedef struct _RKG_BO        RKG_BO;
typedef struct _RKG_VM        RKG_VM;
typedef struct _RKG_PROCESS   RKG_PROCESS, *PRKG_PROCESS;   // 进程对象（布局见下面"进程"段）
typedef struct _RKG_GROUP     RKG_GROUP;
typedef struct _RKG_QUEUE     RKG_QUEUE;
typedef struct _RKG_JOB       RKG_JOB;

// 模块私有（不完整类型；布局在 heap.h）
typedef struct _RKG_HEAP_POOL RKG_HEAP_POOL;  // heap.c：{Ctx(KBO 8 KiB = 128×64 B), Heaps[128], Lock, Ref}

// ---- 用户/内核 BO（panthor_gem_object） ----------------------------------------------------------------
struct _RKG_BO {
  volatile LONG   Ref;           // VM 映射与内核持有者各一个；归零才放页
  PRKG_ENGINE     Eng;
  ULONG64         Size;          // 4 KiB 取整后
  ULONG           CreateFlags;   // RKGPU_PANTHOR_BO_*
  BOOLEAN         Kernel;        // 内核 BO：不进句柄表、不能 mmap
  RKG_VM         *ExclVm;        // 弱：exclusive_vm_id 对应的 VM，只和 ExclVmSeq 一起比较，不解引用
  ULONG64         ExclVmSeq;     // 该 VM 的 Seq
  PMDL            Mdl;           // MmAllocatePagesForMdlEx(..., MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED)
  PVOID           KernelVa;      // 只内核 BO：WC 内核映射
  ULONG64         Bytes;         // 计入 Eng->BoBytes / 配额的字节数
};

// ---- VM 映射记录（vamap 节点载荷） -----------------------------------------------------------------------
typedef struct _RKG_MAPPING {
  ULONG64         Va;
  ULONG64         Size;
  RKG_BO         *Bo;            // 引用：解除映射且清缓存完成之后才放
  ULONG64         BoOffset;
  ULONG           Flags;         // RKG_KBO_READONLY / NOEXEC / UNCACHED
} RKG_MAPPING;

// ---- 内核 BO（ring、接口页、syncobjs、挂起缓冲、heap） ----------------------------------------------------
typedef struct _RKG_KBO {
  RKG_BO         *Bo;            // Kernel = TRUE 的 BO（引用）
  RKG_VM         *Vm;            // 映射在哪个 VM（引用）；NULL = MCU 内核窗口（AS0）。VA 来自该 VM 所属进程的预留区
  ULONG64         GpuVa;
  volatile UCHAR *Cpu;           // = Bo->KernelVa（WC；仅做对齐的 4/8 字节 volatile 访问）
  ULONG           Size;
  ULONG           Flags;         // RKG_KBO_*
  struct _RKG_KBO *ZombieLink;   // 在槽拆除的队列的 BO 挂组的 ZombieBo 链（group.c），组离槽后销毁
} RKG_KBO;

// ---- VM（panthor_vm）：进程页表与用户 VA 归 VidMm，本对象仅留 AS 簿记、根表物理地址与内核对象映射的入口。
//      内核区的 VA 分配器在所属进程（RKG_PROCESS.ResvVaAlloc，ProcessLock）。
struct _RKG_VM {
  volatile LONG   Ref;           // 所属进程一个（DestroyProcess 放）+ 每个组一个 + 每个内核 BO 一个 + 每个分配一个
                                 // （保活建分配时记下的归属进程）；归零才放叶表与 RKG_PROCESS
  PRKG_ENGINE     Eng;
  PRKG_PROCESS    Process;       // 所属进程（每进程一个 VM）；进程对象由本 VM 最后一个引用释放（paging.c RkgProcessRelease）
  ULONG           Id;            // 日志编号（= Seq 低 32 位）
  ULONG64         Seq;           // 全设备单调代号（Eng->VmSeq）：BO 的独占 VM 弱引用、RKG_ALLOC_PRIV.ExclusiveVmSeq 核对用
  ULONG64         RootPa;        // AsLock：SetRootPageTable 给的根表 PA（Address.SegmentOffset；0 = 未给出，RkgVmActive 不激活）
  ULONG           RootNumEntries;// AsLock：SetRootPageTable 的 NumEntries（期望 512，仅记日志）
  BOOLEAN         RootFromDdi;   // AsLock：RootPa 来自 SetRootPageTable（TRUE，优先）还是执行时观察到的 lvl-3 UPDATE 目标
                                 // 表（FALSE，作为最后的处理；观察值不覆盖 DDI 值）
  LONG            AsId;          // AsLock：-1 = 没有 AS；1..7
  LONG            ActiveCnt;     // AsLock：在 CSG 槽上的组数（panthor_vm_active/idle）
  LIST_ENTRY      LruLink;       // AsLock：Eng->AsLru（ActiveCnt = 0 但仍占着 AS 的 VM）
  BOOLEAN         UnhandledFault;// 有过页错误（panthor vm->unhandled_fault）
  ULONG64         PfFaultVa;     // AsLock 下写：最近一次页错误的出错地址（0 = 没有）。只供命令流转储找出错地址的来源
                                 //（submit.c 的 RkgPfdTilerLog），不参与故障处理；重新激活时不清
  BOOLEAN         Destroyed;     // 所属进程已 DestroyProcess（heap.c 据此拒建 heap 池）
  RKG_LOCK        HeapLock;      // panthor vm->heaps.lock：只护 HeapPool 指针的建/取
  RKG_HEAP_POOL  *HeapPool;      // heap.c（引用）
};

// ---- 进程（DxgkDdiCreateProcess 的 hKmdProcess = RKG_PROCESS*） ------------
// 仅做进程半：句柄命名空间根、孤儿映射链、Owner 属会话或隧道用途，没有使用者，不建。来宾进程指虚拟机内的进程，
// 工作者进程指系统交来的虚拟机工作者进程。对象由 paging.c 分配（尾部另有 vamap.h 的区内 VA 分配器，见 ResvVaAlloc），
// 由所属 VM 的最后一个引用经 RkgProcessRelease 释放（DestroyProcess 仅"摘下"：magic 失效 + 放进程持有的 VM 引用；
// 残留内核对象或记着归属的分配还持 VM 引用时，叶表与本对象推迟到它们拆完）。
// 预留区的算术：256 MiB 预留 = 128 张叶表 × 每张 512 项 × 4 KiB = 128 × 2 MiB；叶表页 128 × 4 KiB = 512 KiB/进程。
#define RKG_PROCESS_MAGIC        0x50474B52u                  // 'R','K','G','P'
// DEAD 进程的 magic 取 'RKGX'，不与任何对象重合（RKG_DEVICE_MAGIC 是 0x44474B52）：DEAD 进程因此不能通过设备句柄的
// magic 核对。RkgProcessFromHandle 仅认 RKG_PROCESS_MAGIC。
#define RKG_PROCESS_MAGIC_DEAD   0x58474B52u                  // 'R','K','G','X'：DestroyProcess 之后（分页执行按 magic 复核时跳过）
#define RKG_RESV_SIZE            (256ull << 20)               // 每进程定量预留 256 MiB
#define RKG_RESV_ALIGN           (2u << 20)                   // 叶表覆盖 = 4 级 × 9 位 × 4 KiB → 2 MiB
#define RKG_RESV_LEAF_SPAN       (2ull << 20)                 // 一张 KMD 叶表覆盖的 GPU VA（512 × 4 KiB）
#define RKG_RESV_LEAVES          128u                         // 256 MiB / 2 MiB
#define RKG_RESV_MASK_WORDS      (RKG_RESV_LEAVES / 32u)      // "已链接"位数组的 32 位字数（bit i = 第 i 张叶表）
C_ASSERT((ULONG64)RKG_RESV_LEAVES * RKG_RESV_LEAF_SPAN == RKG_RESV_SIZE);
C_ASSERT(RKG_RESV_LEAVES % 32u == 0);                         // LinkedMask 位数组按 32 位字整除
C_ASSERT(RKG_RESV_LEAVES <= 512u);                            // 一张 level-1 表（512 项 × 2 MiB = 1 GiB）装得下：仅改写 level 1

struct _RKG_PROCESS {
  ULONG                   Magic;         // RKG_PROCESS_MAGIC（hProcess/hKmdProcess 反查时核对）
  volatile LONG           Ref;           // 进程对象引用：VM 持 1 个（RkgVmRelease 放）+ 每个登记的来宾进程 1 个
                                         //（登记引用保证对象活到引用它的来宾进程全部销毁；RkgProcessGet/Put 维护，归零 RkgProcessRelease）
  DXGK_CREATEPROCESSFLAGS Flags;         // SystemProcess / GdiProcess …（系统进程 = 分页进程簿记，只建 VM、不预留）
  PGPU_DEVICE             Dev;
  LIST_ENTRY              DevProcLink;   // Dev->ProcList（DevListLock）：CreateProcess 建成后挂，DestroyProcess 在 PagingLock 内摘；
                                         // 分页执行按这张表认记录里的 hProcess（paging.c 的 RkgPgProcLive）
  HANDLE                  hDxgkProcess;  // DxgkDdiCreateProcess 的 hDxgkProcess
  HANDLE                  Pid;           // 创建时的 PsGetCurrentProcessId()（日志）
  RKG_VM                 *Vm;            // 每进程一个 AS 簿记（CreateProcess 建；本对象持一个引用，DestroyProcess 放）
  RKG_LOCK                ProcessLock;   // L4：区内 VA 分配器 + KMD 叶表 PTE 的写（vm.c 内核对象映射原语）
  // ---- 预留区簿记（①～⑥ 为建立预留区的步骤） ----
  ULONG64                 ResvStart;     // DxgkCbReserveGpuVirtualAddressRange 的 StartVirtualAddress（0 = 无）
  ULONG64                 ResvSize;      // 预留字节数（0 = 无）
  NTSTATUS                ResvStatus;    // 预留结果（失败不致命）
  ULONG                   LeafCount;     // ③ 已分配的 KMD 叶表张数：RKG_RESV_LEAVES 或 0（无预留 / 叶表分配失败 = 不可建内核对象）；CreateProcess 后只读
  volatile ULONG64       *LeafCpu[RKG_RESV_LEAVES];   // ③ 叶表 WC 内核映射（gem.c 表页缓存）；CreateProcess 后只读
  ULONG64                 LeafPa[RKG_RESV_LEAVES];    // ③ 叶表 PA（< 2^40）；CreateProcess 后只读（④ 的改写在分页执行路径不拿锁读它）
  PVOID                   ResvVaAlloc;   // ⑥ vamap.h VA_ALLOC*：区内 VA 分配器 [ResvStart, ResvStart + ResvSize)（ProcessLock）；叶表齐才建
  // 本进程自管的 level-1 表页（gem.c 表页缓存，与叶表一起在 CreateProcess 分配、RkgProcessRelease 释放）。覆盖预留区的
  // 128 项创建时预写成 KMD 叶表描述符、此后不变（叶表 PA CreateProcess 后只读）；RkgPgExecUpdate 遇 VidMm 把 level-2 表
  // 覆盖项置无效（静默释放装预留项的 level-1 表）时改写该项指向它（resv_relink_l2），预留区不再随 VidMm 的 level-1 表
  // 消失而脱链。0 = 未分到（预留区跨 1 GiB 边界或分配失败）→ Level 2 退回脱链识别。
  volatile ULONG64       *KmdL1Cpu;     // WC 内核映射（预填 128 项用；CreateProcess 后只读，RkgProcessRelease 还页）
  ULONG64                 KmdL1Pa;      // PA（< 2^40）；执行路径不拿锁读（同 LeafPa）
  // "已链接"位数组：bit i（字 i/32 的位 i%32）= 第 i 张叶表的上级项已改写为 KMD 叶表描述符（④ 置位、⑤ 与静默释放识别
  // 清位、Level 2 relink 置位；逐字原子量）。
  volatile LONG           LinkedMask[RKG_RESV_MASK_WORDS];
  // 最近一次根级（Level 3）UPDATE_PAGE_TABLE 的目标页表 MmGetPhysicalAddress(CpuVirtual)——仅记录、不改行为；
  // Vm->RootPa 为 0（普通进程没有 SetRootPageTable）时，只读走表查询改用它
  volatile ULONG64        RootPaSeen;
  // 影子页表（VID-MMU-SHAD，vmmu.c）：每进程最多两份 4 GiB 的目录——vdec0 的第 2 版与 AV1 的 VSI，映射随同一条
  //   分页执行路径同步。第 2 版在第一个视频上下文（节点 1）建立时创建（RkgVidShadCreate），VSI 在第一个节点 2 的
  //   视频上下文建立时创建（RkgVidShadCreateVsi）；两份都在 DestroyProcess 时由 RkgVidShadRelease 释放。创建与
  //   释放都在 PASSIVE；同步在分页执行路径里，由 RkgVidShadHook 对存在的每一份各做一次。指针与物理地址只在
  //   创建、释放与同步三处改。
  PVOID                   VidShad;       // 第 2 版的影子页表对象（vmmu.c 的 RKG_VID_SHAD_VM）；NULL = 没有
  ULONG64                 VidShadPa;     // 它的目录物理地址（按第 2 版编码写进两组的 DTE_ADDR）；0 = 没有
  PVOID                   VidShadVsi;    // VSI 的影子页表对象（同一外壳类型，Fmt = RKG_VID_SHAD_FMT_VSI）；NULL = 没有
  ULONG64                 VidShadVsiPta; // VSI 的 PTA 页物理地址（节点 2 的作业写进 0x38C；PTA[0] 指向目录）；0 = 没有
  volatile LONG           OsLeafNcSeen;  // 本进程第一次把 dxgkrnl 自有叶页映成 GPU NC 时置 1（仅为日志打一行）
  // 分配 DDI 成功对象数（0xE01 的 process_alloc）。建 / 毁记建分配时记下的归属进程——开发板上销毁时按当前 PID
  // 找不到发起进程，仍记到归属进程；归属进程已 DestroyProcess 时不计。开 / 关记本次 hDevice 的进程，共享分配由另一个
  // 进程打开或关闭时不记到创建者。
  volatile LONG           AllocCreated;
  volatile LONG           AllocDestroyed;
  volatile LONG           AllocOpened;
  volatile LONG           AllocClosed;
  // ---- GPU 半虚拟化的进程标志（系统仅在驱动声明了半虚拟化之后才带这些标志） -------------------------------------
  // 记下原样，不做解释：VmProcess / VmWorkerProcess 是 DXGK_CREATEPROCESSFLAGS 的两位；VmName 是系统的 pProcessName
  // 的前 RKG_PV_NAME_CHARS 个字符（0 个 = 没有名字）。后续的 CreateDevice 权限判定用这两位判"虚拟机进程"，不必再取
  // 系统结构。系统只在 VirtualMachineProcess 时填 hKmdVmWorkerProcess，它在登记时解析成下面的 VmWorker。
  ULONG                   VmProcess;           // Flags.VirtualMachineProcess（0/1）
  ULONG                   VmWorkerProcess;     // Flags.VirtualMachineWorkerProcess（0/1）
  ULONG                   VmNameChars;         // VmName 里记了几个字符（RkgPvNameCharsFrom 的结果，不含结尾 NUL）
  WCHAR                   VmName[RKG_PV_NAME_CHARS + 1];   // 进程名（强制 NUL 收尾；VmNameChars = 0 时为空串）
  // ---- 虚拟机数据（vm-data，SetVirtualMachineData 写下；只写工作者进程对象） -----------------------------------------
  // 系统经 DxgkDdiSetVirtualMachineData 交来虚拟机 GUID 与两个标志。来宾进程对象经自己的 VmWorker 读这份记录
  // （paging.c 的 RkgProcessVmRecord）。发布规则：同一工作者对象只收下第一次的记录，此后三个字段不再改；写方在
  // 本对象的 ProcessLock 内先写三个字段，再以 InterlockedExchange 把 VmRecorded 置 1（带完整屏障）；读方无锁，先以
  // ReadAcquire 读 VmRecorded，读到 1 才读其余三个字段。ARM64 上这样读到的三个字段一定是写方写完的值，不会撕裂。
  // DestroyProcess 后整个对象随引用归零释放，字段不用清。
  volatile LONG           VmRecorded;          // 0/1：SetVirtualMachineData 已收下本工作者进程
  GUID                    VmGuid;              // 虚拟机 GUID（Args->pVmGuid；VmRecorded = 1 时有效）
  ULONG                   VmSecure;            // Args->Flags.SecureVirtualMachine（0/1）
  ULONG                   VmLinux;             // Args->Flags.LinuxVirtualMachine（0/1）
  // ---- 故障归属的每虚拟机计数（fault-cleanup；只进日志，不进 RKG_DIAG——0xE01 的布局与用户态共用） ----------------
  // 只写在工作者进程对象上：vm.c 的页错误现场、submit.c 的作业超时行与 group.c 的引擎复位行经 RkgProcessVmAttr
  // 拿到本对象后自增，计数值随归属快照进对应的日志行（归属见 render.h 的 RKG_VM_ATTR）。
  volatile LONG           VmFaults;            // 这台虚拟机的页错误数（InterlockedIncrement）
  volatile LONG           VmTimeouts;          // 这台虚拟机的作业超时数（InterlockedIncrement）
  // ---- 虚拟机退出清理（fault-cleanup；以下计数只写在工作者进程对象上） ----------------------------------------------
  // 生存期按"引用归持有者"（规则见 vmpolicy.h 的 RkgPvVmLifeAction）：来宾进程 CreateProcess 时登记到工作者进程对象
  // （VmGuestList），取工作者对象的一个引用（Ref）并存不可变指针 VmWorker；这个引用只在来宾对象最终释放
  // （RkgProcessRelease）时放。工作者对象因此活到最后一个登记的来宾对象释放之后，来宾对象存活期间读 VmWorker 指向的
  // 内存恒有效。工作者进程 DestroyProcess 时只终止登记的来宾的组，不改来宾的指针与引用；来宾 DestroyProcess 时
  // 自己摘链。计数与汇总行的语义见 docs/virtualization/kmd-pv/fault-cleanup/design.md。
  LIST_ENTRY              VmGuestList;         // 登记的来宾进程（RKG_PROCESS.VmWorkerLink；本对象的 ProcessLock）
  volatile LONG           VmGuestCount;        // 仍在册的来宾进程数
  volatile LONG           VmGuestsGone;        // 已销毁的来宾进程数（来宾自己的销毁摘链时计一次）
  volatile LONG           VmGroupsTerm;        // 终止的组数：这台虚拟机的组从活状态被终止的次数（含正常销毁上下文的路径）
  volatile LONG           VmGroupsLeft;        // 剩余未终止的组数：TERMINATE 未 ack、留在槽上等复位的组（每次这样的终止计一）
  volatile LONG64         VmCleanupT0;         // 第一个销毁路径事件（来宾或工作者进程销毁，先到者）的时刻（GpuNowUs；0 = 还没有）
  volatile LONG           VmSummaryDone;       // 清理汇总行已写过（RkgProcessRelease 里只写一次）
  // 来宾进程侧的两个字段：
  struct _RKG_PROCESS    *VmWorker;            // 登记到的工作者进程对象（持它的一个引用）；登记前与登记失败时 NULL。
                                               //   只在 CreateProcess 内写一次（句柄交回系统之前），此后不变
  LIST_ENTRY              VmWorkerLink;        // 挂在工作者进程对象 VmGuestList 上（其 ProcessLock 护）；摘下后指向自己
};

// ---- 走表的只读查询结果（RkgProcessQueryPt 填；走表 Escape 用；不进共享头） ----------------------------------
#define RKG_PTQ_F_SYSTEM    0x1u     // 系统进程（分页进程簿记，无预留）
#define RKG_PTQ_F_IN_RESV   0x2u     // 查询的 Va 落在本进程预留区且叶表已分配：LeafPa/LeafPte 有效
#define RKG_PTQ_F_LINKED    0x4u     // 预留区全部上级项已链接（= RkgProcessResvLinked）
#define RKG_PTQ_F_ROOT_OBSERVED 0x8u // RootPa 不是 SetRootPageTable 给的，而是根级 UPDATE 时观察到的表 PA（RKG_PROCESS.RootPaSeen）
typedef struct _RKG_PT_QUERY {
  ULONG64         RootPa;            // SetRootPageTable 记下的根表 PA；它为 0 时用根级 UPDATE 观察值（F_ROOT_OBSERVED）；都没有 = 0。
                                     // VidMm 的表，读它要走物理地址（由走表的调用者处理）
  ULONG           RootNumEntries;
  ULONG           Flags;             // RKG_PTQ_F_*
  ULONG64         ResvStart;         // 预留区 [ResvStart, ResvStart + ResvSize)；无预留 = 0 / 0
  ULONG64         ResvSize;
  ULONG           LeafCount;         // 已分配的 KMD 叶表张数（RKG_RESV_LEAVES 或 0）
  ULONG           LinkedMask;        // "已链接"位图快照（bit i = 第 i 张叶表的上级项已改写）。仅给位数组第 0 个字（前 32 张 =
                                     // 预留区前 64 MiB；0xE02 的 linked_mask 字段 32 位，ABI 不升）；全部 128 张是否链接看 F_LINKED
  ULONG64         LeafPa;            // F_IN_RESV：该 2 MiB 段的 KMD 叶表 PA——Level 1 上级项改写后应 = MCUPT_DESC_TABLE | LeafPa
  ULONG64         LeafPte;           // F_IN_RESV：KMD 叶表里该页的描述符原值（快照）
  // 该进程 VM 的 AS 快照（无锁读）
  LONG            AsId;              // -1 = 未占 AS；1..7
  ULONG           AsActiveCnt;       // 在 CSG 槽上的组数（RKG_VM.ActiveCnt；> 0 = 已绑且在用，0 且 AsId > 0 = 在 LRU 里）
} RKG_PT_QUERY;

// ---- WDDM 设备 / 上下文簿记（最小 VidSch 环路） ----
#define RKG_DEVICE_MAGIC   0x44474B52u      // 'R','K','G','D'
#define RKG_CONTEXT_MAGIC  0x43474B52u      // 'R','K','G','C'

typedef struct _RKG_DEVICE {
  ULONG           Magic;         // RKG_DEVICE_MAGIC（DestroyDevice/CreateContext 校验句柄）
  PGPU_DEVICE     Dev;
  LIST_ENTRY      Link;          // Dev->DevList（Dev->DevListLock）
  HANDLE          hRtDevice;     // DXGKARG_CREATEDEVICE.hDevice 入参（dxgkrnl 的运行时句柄，只记日志）
  HANDLE          hKmdProcess;   // DXGKARG_CREATEDEVICE.hKmdProcess（paging.c 的进程对象，只记）
  HANDLE          Pid;           // 创建者进程 ID（CreateDevice 在创建者上下文）
  ULONG           CreateFlags;   // DXGK_CREATEDEVICEFLAGS.Value（SystemDevice/GdiDevice；系统设备标志照收）
  BOOLEAN         IsAdmin;       // 非虚拟机进程 = elevated 管理员；虚拟机进程一律为假（ddi.c 的 RkgPvAdminGranted）
  volatile LONG   Contexts;      // 本设备上的 RKG_CONTEXT 数（DestroyDevice 时应为 0，否则记日志）
  LIST_ENTRY      CtxList;       // 本设备上的 RKG_CONTEXT.DevLink（Dev->DevListLock，四种上下文都挂）；DestroyDevice 时还有上下文就代为销毁
  // ---- 本设备上的硬件上下文（hwq.h 的 RKG_HWCTX；同 CtxList 的口径，DestroyDevice 代为销毁） ----
  LIST_ENTRY      HwCtxList;     // RKG_HWCTX.DevLink（Dev->DevListLock）
  volatile LONG   HwContexts;    // 本设备上的 RKG_HWCTX 数（日志）
} RKG_DEVICE, *PRKG_DEVICE;

// 设备句柄核对有两条规则，各用于一类入口，驱动里各只有一份：
//   * 本函数给只带 hDevice、不带适配器句柄的 DDI 用（OpenAllocation、CloseAllocation、CreateContext、DestroyDevice 等）：
//     hDevice 是 CreateDevice 交回 dxgkrnl 的 RKG_DEVICE*，dxgkrnl 在这些 DDI 里原样交回，按指针直接取，做法同 ROS 的
//     RosKmDevice::Cast [参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/RosKmdDevice.h、
//     RosKmdDdi.cpp]；另核 Magic，空句柄与不是本驱动设备的对象返回 NULL。任意 IRQL。
//   * 带适配器的入口（Escape）用 RkgDeviceLookup，在本适配器的设备表里按指针比对、不解引用。Escape 的分发层只认一次，
//     结果放进 RKG_REQ.Device 交给处理函数，处理函数不再另核句柄。
static __inline PRKG_DEVICE
RkgDeviceFromHandle (_In_opt_ HANDLE hDevice)
{
  PRKG_DEVICE D = (PRKG_DEVICE)hDevice;

  return (D != NULL && D->Magic == RKG_DEVICE_MAGIC) ? D : NULL;
}

// 上下文的四种类型（RKG_CONTEXT.Kind）。构造与销毁各只有一份（ddi.c 的 RkgContextNew / RkgContextDestroy），按类型分派；
// 下面的 System、Null、Video 三个布尔量由 RkgContextNew 按类型统一赋值，供各模块按原字段判断。
#define RKG_CTX_KIND_USER    0u   // 普通上下文：一个 WDDM 组
#define RKG_CTX_KIND_NULL    1u   // 空上下文：无私有数据的 GdiContext，不建组、不上 GPU
#define RKG_CTX_KIND_VIDEO   2u   // 视频上下文（节点表中的节点 1 及以上）：不建组，提交走视频队列
#define RKG_CTX_KIND_SYSTEM  3u   // 系统上下文（Flags.SystemContext）：只有簿记，不占 CSG 槽

typedef struct _RKG_CONTEXT {
  ULONG           Magic;         // RKG_CONTEXT_MAGIC
  ULONG           Kind;          // RKG_CTX_KIND_*
  PGPU_DEVICE     Dev;
  PRKG_DEVICE     Device;        // 所属设备
  HANDLE          hRtContext;    // DXGKARG_CREATECONTEXT.hContext 入参（运行时句柄，只记日志）
  UINT            NodeOrdinal;   // 节点序：普通与系统上下文为 0（单节点），视频上下文取系统请求的节点序（VID-ENG-NODE）
  UINT            EngineAffinity;
  ULONG           CreateFlags;   // DXGK_CREATECONTEXTFLAGS.Value
  BOOLEAN         System;        // Flags.SystemContext（系统上下文：仅有簿记，不占 CSG 槽）
  // ---- 普通上下文 = 一个 WDDM 组（两段式：建簿记在 CreateContext，绑槽在调度线程） ----
  RKG_GROUP      *Group;         // 普通上下文的组（持一个组引用，DestroyContext 放）；系统上下文 NULL
  LIST_ENTRY      DevLink;       // Device->CtxList（Dev->DevListLock）；四种上下文都挂，DestroyDevice 据此代为销毁
  volatile LONG   Submits;       // 本上下文 SubmitCommandVirtual 次数（日志）
  volatile LONG   PagingNoted;   // 1 = 已记过"分页提交到了非系统上下文"（每个上下文只写一行，ddi.c 的 RkgDxgkSubmitCommandVirtual）
  BOOLEAN         Null;          // 空上下文（无私有数据的 GdiContext；不建组、不上 GPU，提交按序当场完成；挂 CtxList）
  // ---- 呈现 GPU 拷贝的登记副本（Escape 0xC41 写、DdiPresent 读；仅对普通上下文有效） ----
  KSPIN_LOCK         PBltLock;   // 叶子锁：只护下面两个字段的整块拷贝（CreateContext 里 KeInitializeSpinLock；
                                 // Escape 与 DdiPresent 都在 PASSIVE，临界区是 48 字节的复制，不在锁里输出日志）
  RKG_PRESENT_BLT_REG PBltReg;   // 登记副本（48 B，rk3588gpu_uapi.h）；PBltValid = 0 时内容无意义
  BOOLEAN            PBltValid;  // 1 = 这个上下文登记过拷贝模板；DestroyContext 清掉
  // ---- 建上下文入口建出的、可以挂硬件队列的上下文 ----
  BOOLEAN          HwQueueSupported;  // 1 = CreateContext 带了 Flags.HwQueueSupported 且硬件调度生效；只有这样的上下文接受 CreateHwQueue
                                      // （普通上下文与 GDI 空上下文都可能是 1；GDI 的队列没有组，只执行 blt/fill 记录）
  LIST_ENTRY       HwQList;           // 本上下文上的 RKG_HWQ.Link（Dev->DevListLock）；DestroyContext 先拆干净
  volatile LONG    HwQueues;          // 还挂着的硬件队列数（日志与销毁检查）
  // ---- 视频上下文（节点 1）。视频单元没有命令处理器，也没有硬件队列，
  //   所以视频上下文不建组（Group 为 NULL），提交与完成上报走视频队列（vdec.c） ----
  BOOLEAN          Video;             // 1 = 视频上下文：现有分支据此跳过组的建立与提交的 3D 路径
  PVOID            VidShadow;         // 建上下文时该进程的影子页表（RKG_PROCESS.VidShad 的副本，对象归 vmmu.c）；
                                      //   只在 RkgDxgkDestroyProcess 释放，视频上下文的销毁不释放也不清它
  ULONG64          VidFence;          // 最近一次已上报完成的提交栅栏号（只在视频队列的锁内读写）
} RKG_CONTEXT, *PRKG_CONTEXT;

// ---- 呈现 GPU 拷贝登记的拒绝原因（RKG_WSTAT.PBltReasons 的下标；字段级的原因码另见 RKG_DISP_PBLT_E_*） ----------
#define RKG_PBLT_REG_R_CTX     0u   // 没带 hContext、句柄魔数不对、或不属于这个 hDevice 的设备
#define RKG_PBLT_REG_R_SYSTEM  1u   // 系统上下文（不建组、不交帧）
#define RKG_PBLT_REG_R_NULL    2u   // 空上下文（无私有数据的 GdiContext，不交帧）
#define RKG_PBLT_REG_R_FIELDS  3u   // 载荷本身不合格（RkgDispCalcPBltRegCheck 的拒绝，明细在日志行）
#define RKG_PBLT_REG_R_COUNT   4u

// ---- TDR 两 DDI 之间的状态搬运（ResetFromTimeout 置、RestartFromTimeout 清，ddi.c） ---------------------------
// TDR 整卡复位的原因码。uapi 的 RKGPU_RESET_*（rk3588gpu_uapi.h）到 7（MANUAL）与 9（单引擎复位）为止；
// 8 仅在驱动内部用，续在这里。RkgSchedPreReset（group.c）对它尽力发 TERMINATE（只排除 ping 超时与 MCU 页错误；
// CSG ack 超时只跳过记了账的那几个槽）。reset.c 的 RkgResetReasonName 数组含 8（"TDR"），日志与 BucketingKey 都能报出名字。
#define RKGPU_RESET_TDR 8u

// ---- 故障归属快照 -------------------------------------------------------------------------------------------------
// 肇事进程是虚拟机进程时的归属信息，值拷贝（不存指针）：填好之后到日志写出来之间，进程与工作者进程都可能被
// 销毁，指针活不到那时候。分类是 vmpolicy.h 的纯函数 RkgPvFaultAttr；取数是 paging.c 的 RkgProcessVmAttr。
// 宿主进程 Attr = 0：三处日志行与加入归属之前逐字相同。GUID 与进程名的写法与 vm-data / escape-policy 的日志一致。
// GUID 写进日志的格式与 11 个参数（虚拟机 GUID、接口 GUID 等各处共用；G 是 GUID 左值）
#define RKG_GUID_FMT      "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x"
#define RKG_GUID_ARGS(G)  (ULONG)(G).Data1, (ULONG)(G).Data2, (ULONG)(G).Data3, (G).Data4[0], (G).Data4[1], (G).Data4[2], \
                          (G).Data4[3], (G).Data4[4], (G).Data4[5], (G).Data4[6], (G).Data4[7]

typedef struct _RKG_VM_ATTR {
  ULONG           Attr;          // RkgPvFaultAttr 的结果：0 = 宿主进程，1 = vm unknown，2 = 有虚拟机记录
  ULONG           Count;         // Attr = 2：这台虚拟机的计数（页错误或作业超时，自增后的第几次；恢复行不带）
  GUID            Guid;          // Attr = 2：所属虚拟机 GUID（工作者进程对象的 VmGuid）
  ULONG           NameChars;     // 来宾进程名的字符数（建进程时记的；0 = 没有名字，日志写 (none)）
  WCHAR           Name[RKG_PV_NAME_CHARS + 1];   // 来宾进程名快照（强制 NUL 收尾）
} RKG_VM_ATTR;

typedef struct _RKG_TDR {
  volatile LONG   Active;        // 1 = 从 ResetFromTimeout 入口到 RestartFromTimeout（或 RkgTdrAbandon）末尾；硬件步骤只在
                                 // ResetFromTimeout 内做，HwGate 独占也只在它里面持有
  ULONG           Stage;         // 最近走到的步骤号：1..7 = ResetFromTimeout 的 ①～⑦，8 = RestartFromTimeout 的 ⑧。某步失败后
                                 // 后面的步骤照样走（只做簿记），Stage 照样前进：Stage 不小于 4 且 Failed = 0 才表示软复位已完成
  BOOLEAN         Failed;        // ①～⑦ 有一步失败：RkgResetSteps 在失败一确定时就写；Restart 据此把引擎置 LOST
  ULONG           Reason;        // RKGPU_RESET_*（RKGPU_RESET_TDR；引擎判死引发的 TDR 为 FaultReason）
  ULONG           HardReset;     // ④ 失败后补过一次 CRU SRST_GPU 硬复位（只进日志）
  ULONG64         T0;            // ResetFromTimeout 进入时刻（GpuNowUs）
  volatile LONG   SavedState;    // ResetFromTimeout 在 HwGate 独占后读到的 Eng->State。== READY 才置 RESETTING 并做 ②～⑦；
                                 // RestartFromTimeout 据此决定做不做 ⑧，RkgTdrAbandon 据此收回成 LOST。
                                 // 非 READY（OFF/LOST）＝ 什么都没做，Restart/Abandon 原样放行
  RKG_VM_ATTR     Vm;            // RkgSchedPreReset 抓到的第一个肇事（Innocent = 0）组的归属。
                                 // ResetFromTimeout 入口清零；本 DDI 同步调 PreReset，"done" 行读的就是自己这轮抓的。
                                 // 内部复位（reset.c）也经 PreReset 写这里，但 TDR 入口已清，不会带出旧值
} RKG_TDR;

// 冷丢失上报用的厂商专用错误码（DmaPageFaulted.FaultErrorCode.DeviceSpecificCode，IsDeviceSpecificCode = 1）。
// 编号只在驱动自己的厂商码空间里有意义；用户态按这个值区分"上下文随冷重装丢失"与普通页错误。
#define RKG_FAULT_CODE_COLD_CONTEXT_LOST  1u
// 软件调度下驱动杀组（作业超时、固件进展计时器、命令流致命异常等，原因见 killplan.h）之后上报用的厂商码：
// 组的工作已被丢弃，设备要置错（killplan.h 的 RKG_KILL_REPORT_DMA_FAULT）。
#define RKG_FAULT_CODE_GROUP_KILLED       2u

// RKG_FENCE_TRACK.Fault 的取值。
#define RKG_TRACK_FAULT_NONE   0     // 普通项：只报完成
#define RKG_TRACK_FAULT_COLD   1     // 冷丢失：DMA_PAGE_FAULTED 带厂商码 RKG_FAULT_CODE_COLD_CONTEXT_LOST
#define RKG_TRACK_FAULT_PAGE   2     // 页错误：DMA_PAGE_FAULTED 带故障地址与 DXGK_GENERAL_ERROR_PAGE_FAULT
#define RKG_TRACK_FAULT_KILL   3     // 组被驱动杀掉：DMA_PAGE_FAULTED 地址 0、带厂商码 RKG_FAULT_CODE_GROUP_KILLED

// 故障跟着包走：页错误与杀组记在某个提交上，这个提交被抢占保留、换新号重提交时故障随它换号，组被判死后保留项与
// 记给下一次提交的故障都留着（submit.c 的保留、认领与 RkgPfNextTakeLocked，group.c 的终止后处理）。冷丢失另走冷路径
// 的规则（旧组不认领保留项），不算在内。
FORCEINLINE BOOLEAN
RkgTrackFaultFollows (LONG Kind)
{
  return (BOOLEAN)(Kind == RKG_TRACK_FAULT_PAGE || Kind == RKG_TRACK_FAULT_KILL);
}

// ---- 节点 0 的 fence 退役表的一项 --------------------------
// 一次 SubmitCommandVirtual = 一项，N 个 RKG_JOB（每子队列一个）全完成才算完成；分页包 / 空包登记为"已完成"的项（保持连续）。
// 退役表 = Eng->RetireList，按提交顺序（= SubmissionFenceId 单调）串，Eng->RetireLock（自旋锁，最低层）护；
// 提交 DDI、分页 DDI、调度线程都调 RkgRetireAdvance：从表头起取连续已完成的项，只报其中最大的 fence（DMA_COMPLETED，在 RetireLock 下
// 经同步例程报，保证单调）。生命周期用引用计数：表一个 + 每个作业一个（作业完成/作废时放），归零才释放——TDR 清表、抢占摘项之后
// 作业仍可安全地放它。
typedef struct _RKG_FENCE_TRACK {
  LIST_ENTRY      Link;          // Eng->RetireList（Eng->RetireLock）
  volatile LONG   Ref;           // 表 1 + 每个未完成作业 1
  volatile LONG   Remaining;     // 还没完成的作业数（作业完成/作废时原子减；0 = 该 fence 完成）
  volatile LONG   FirstError;    // NTSTATUS：第一个带错完成的作业的错误（0 = 全部正常；只进日志）
  // 故障项：这一项到达表头时先报 DMA_PAGE_FAULTED，再按序报完成（submit.c 的 RkgRetireAdvanceLocked）。冷丢失在
  // 组被冷路径终止时记，页错误在 MMU 故障归属到肇事作业时记，杀组在组的作业带错完成时记在第一个提交上；只记第一次，
  // 之后不再改写下面的载荷。
  volatile LONG   Fault;         // RKG_TRACK_FAULT_*
  HANDLE          Process;       // FaultedProcessHandle（肇事进程的 dxgk 句柄；不明 = NULL）
  ULONG64         FaultVa;       // 页错误：故障地址；冷丢失与杀组为 0
  ULONG           FaultFlags;    // 页错误：DXGK_PAGE_FAULT_FLAGS（RkgDmaFaultPlan 算好的值）；冷丢失与杀组为 0
  ULONG           FaultLevel;    // 页错误：出错的页表层级（叶 = 0）；杀组：原因（RKG_KILL_CAUSE，只进上报行）；冷丢失为 0
  volatile LONG   Started;       // SchedLock：已写环（或空流标记已进未完成表）的作业数——抢占仅摘 Started == 0 的项
  UINT            FenceId;       // DXGKARG_SUBMITCOMMANDVIRTUAL.SubmissionFenceId
  BOOLEAN         Paging;        // 分页包 / 空包（同步完成登记的项）
  // ---- 中途抢占 ----
  BOOLEAN         PagingPkt;     // 真分页包（Flags.Paging，在提交线程同步执行）；空包为 FALSE
  BOOLEAN         Held;          // SchedLock：被抢占保留，等 Resubmission 认领（不在退役表里；作业原地不动）
  ULONG           GroupHandle;   // 普通提交：组的日志编号（单调不复用），与 Group 一起认组，防地址复用
  RKG_GROUP      *Group;         // 普通提交：所属组（弱指针；SchedLock 下在 Eng->WddmGroups 里找到才解引用）；其余 NULL
  ULONG64         Sig;           // 普通提交：RKG_SUB_PRIV 各子队列执行内容的散列（认领时核对）
  // ---- 页错误换过号时的来源（只进上报行；项进退役表之前写，之后在 RetireLock 下读） ----
  UCHAR           PfSource;      // RKG_PF_SRC_*；RKG_PF_SRC_NONE = 故障一直记在这一项自己的号上
  UINT            PfFromFence;   // 故障最初所在提交的号（PfSource 不为 NONE 时有效）
} RKG_FENCE_TRACK, *PRKG_FENCE_TRACK;

// RKG_FENCE_TRACK.PfSource 的取值：上报行据此写出号的来源（submit.c 的 RkgReportTrackFaultLocked）。
#define RKG_PF_SRC_NONE   0u     // 肇事作业自己的退役项
#define RKG_PF_SRC_CLAIM  1u     // 被抢占保留的肇事项被重提交认领，换成重提交的号
#define RKG_PF_SRC_NEXT   2u     // 故障由这个上下文的下一次提交接过（RKG_GROUP.PfNext）

// ---- 新路径计数（0xE01 不升 ABI，仅进日志——调度线程 persist 点有变化时打一行汇总，StopDevice 再打一次） ----
typedef struct _RKG_WSTAT {
  volatile LONG   CtxCreated;    // 普通上下文建成（含组簿记）
  volatile LONG   CtxDestroyed;
  volatile LONG   CtxRejected;   // CreateContext 普通上下文被拒（私有数据不合格 / QueueCount ≠ 1 / 无预留 …）
  volatile LONG   Submits;       // 普通上下文的 SubmitCommandVirtual（入队成功）
  volatile LONG   SubmitRejected;// 私有数据不合格被拒
  volatile LONG   SubmitDead;    // 组不能再跑（被杀/复位后 DEAD），作业当场带错完成
  volatile LONG   NullUser;      // 普通上下文上的空包（ContextSwitch / 无 DMA 无私有数据），按空操作完成
  volatile LONG   Jobs;          // 建成的 RKG_JOB
  volatile LONG   Binds;         // 绑槽 + START 成功（预留区已链接且根表 PA 已知之后）
  volatile LONG   BindWaits;     // 有作业但不满足绑槽条件的组（每组仅计一次）
  volatile LONG   BindFails;     // 绑槽 / START 失败
  volatile LONG   Pushed;        // 写进环的作业（含空流标记）
  volatile LONG   Retired;       // 从退役表头弹出的项（含分页/空包项）
  volatile LONG   Reports;       // 退役表发出的 DMA_COMPLETED 次数
  volatile LONG   PreemptReq;    // PreemptCommand 次数
  volatile LONG   PreemptRemoved;// 抢占摘掉的项（未写环的包）
  volatile LONG   PreemptReported;// 发出的 DMA_PREEMPTED
  volatile LONG   PreemptDropped;// 代数变了被丢掉的抢占请求（取请求 / 拿锁后 / 报之前，见 submit.c 的三处检查）
  volatile LONG   PageFaults;    // 尝试上报 DMA_PAGE_FAULTED 的次数（先加计数再调通知例程，不看返回值）
  volatile LONG   ColdLost;      // 上报的冷丢失故障数（可恢复冷路径丢掉的旧组提交）
  volatile LONG   ColdSubmits;   // 冷丢失旧组上到达的提交数（不执行、仅上报故障）
  volatile LONG   TdrFlushed;    // RestartFromTimeout 清掉的退役表项
  volatile LONG   PagingWhileInflight; // 分页包/空包到达时退役表里还有未完成的普通提交（分页包同步执行会越序，仅记 'W' + 计数）
  // 空闲换出 / 重进槽（仅进日志，0xE01 不升 ABI）
  volatile LONG   Suspends;        // SUSPEND ack 且解绑成功
  volatile LONG   SuspendTimeouts; // SUSPEND ack 超时（排复位，组留槽）
  // 引擎挂起期间（仅进日志，0xE01 不升 ABI）
  volatile LONG   PsSubmits;        // 已挂起时到达的提交（入待发队列，恢复后再推）
  volatile LONG   PsDroppedFaults;  // 已挂起时空转的调度线程跳过的页错误位（AS 已解绑，不处理）
  volatile LONG   Resumes;         // RESUME ack 且组返回 ACTIVE（重进槽，可能换了槽号 / AS 号）
  volatile LONG   EvictForAs;      // 按 VM 换出成功（该 VM 在槽组全部 SUSPEND、AS 进 LRU；一次整组换出计 1）
  volatile LONG   BindAsFull;      // BindStart 找到空槽仍 BUSY（AS 满：vm.c 的 AS LRU 空）次数
  volatile LONG   StopOffslot;     // KillAll（StopDevice / D3 / ENGINE_CTL STOP）收掉的不在槽 CREATED / SUSPENDED 组数
  volatile LONG   PrioReorders;    // FW 优先级重排（排序分配改写 EP_REQ 优先级域 + ENDPOINT_CONFIG；含回现公式那次）
  volatile LONG   PrioMap;         // 映像名映射 HIGH（dwm.exe / PriorityProcesses 白名单命中，每上下文一次）
  volatile LONG   Rotates;         // 槽轮转换出（在槽活跃组 SUSPEND，允许 InFlight 非空 = 冻结）
  volatile LONG   RotateVms;       // AS 轮转换出（AS 满、无全空闲 VM 时按 VM 整组，一次整组计 1）
  volatile LONG   FrozenMax;       // 一次冻结的最大 InFlight 作业数
  // 空上下文（仅进日志，0xE01 不变）——建成 / 销毁 / 其上的提交
  volatile LONG   NullCtxCreated;
  volatile LONG   NullCtxDestroyed;
  volatile LONG   NullCtxSubmits;
  // 中途抢占（仅进日志，0xE01 不变）
  volatile LONG   MidPreempts;   // 走中途抢占路径的 PreemptCommand
  volatile LONG   MidSuspends;   // 因抢占保留未完成作业的组（每组每次保留计 1；组已不在槽的也计）
  volatile LONG   MidResumes;    // 上面的组被 RESUME 回槽
  volatile LONG   MidAbandons;   // 上面的组没等到 RESUME 就被终止（销毁 / TDR / D3）
  volatile LONG   MidResubmits;  // Resubmission 认领到保留的项（不建新作业、不重写环）
  volatile LONG   MidSkips;      // 认领时早已执行完的项（已完成的普通提交、已执行的分页包）：直接报完成，不再执行
  volatile LONG   MidDrops;      // 保留的项被丢弃（组被终止 / TDR / 重提交对不上）
  // 中途抢占的挂起等 ack 跨调度轮次（仅进日志，0xE01 不变）
  volatile LONG   SuspEscalates; // 挂起到期限仍未确认、升级为 TERMINATE 的次数
  volatile LONG   MidSuspAckMax;// 挂起确认时长最长的一次（µs；只由调度线程在 SchedLock 下写）
  // 提交落在不在槽的组上、到它重新回到槽为止（仅进日志，0xE01 不变；判读“这一笔提交先在等重新绑槽吗”的读数）
  // 时间从提交路径把 RKG_GROUP.UnboundSince 由 0 置起算，到 BindWaiting 绑上 / 恢复成功为止。硬件调度下
  // 每一笔 vkray 采样提交都要等这笔（组在两次采样之间被挂起或离槽时），软件调度下通常为 0。
  volatile LONG   OffSlotSubmits;// 提交进不在槽的组（每一段等待只计第一笔，见 RKG_GROUP.UnboundSince）
  volatile LONG   OffSlotBacks;  // 上面这些等待里真正回到槽的次数
  volatile LONG   OffSlotBackUs; // 回到槽的累计等待时长（µs；饱和到 MAXLONG）
  volatile LONG   OffSlotBackMax;// 其中最长的一次（µs）
  volatile LONG   IdleKeeps;     // 空闲换出的宽限门把刚空闲的组留在槽上、改换别的组的次数
  // 被系统抢占后回到原槽的次数与因此省掉的优先级重排次数（同上，仅进日志）
  volatile LONG   SlotKept;      // 抢占挂起时记下原槽、恢复时真的回到它的次数
  volatile LONG   ReorderSkips;  // 抢占离槽时省掉在槽组重排的次数（组马上回同一个槽，写回只会多一次往返）
  // 呈现 GPU 拷贝的登记（仅进日志，0xE01 不变；停设备的 "present blt reg counts" 行）
  volatile LONG   PBltRegs;      // 成功的登记次数（含覆盖已有副本的）
  volatile LONG   PBltOverwrites;// 其中覆盖了已有副本的次数
  volatile LONG   PBltClears;    // 清除次数（含本来就没有副本的）
  volatile LONG   PBltRejects;   // 拒绝总数
  volatile LONG   PBltReasons[RKG_PBLT_REG_R_COUNT];   // 按原因分的拒绝数（每种原因只写第一次的详情行）
} RKG_WSTAT;

// 汇总行的变化签名（submit.c 的 RkgWStatSig 与主机单测共用）：两个节点 fence 与 N 个计数都按 32 位原样零扩展，按无符号
// 64 位乘加、按 2^64 取模，只用来判断计数有没有变化。返回值不是对外可比的标识。
ULONG64 RkgWStatSigCalc(_In_reads_(N) const volatile LONG *P, ULONG N, LONG Completed, LONG Submitted);

// ---- 页错误上报的现场（vm.c 的 RkgVmFaultsTake 填，group.c 的 RkgSchedHandleMmuFaults 调；调度线程在锁外上报 DMA_PAGE_FAULTED） ----
typedef struct _RKG_FAULT_INFO {
  ULONG           As;            // 1..7（AS0 = MCU 故障整机复位，不报）
  ULONG           Status;        // AS_FAULTSTATUS
  ULONG64         Addr;          // AS_FAULTADDRESS
  ULONG           VmId;          // 日志
  HANDLE          hDxgkProcess;  // 该 VM 所属进程的 dxgk 句柄（DmaPageFaulted.FaultedProcessHandle；不明 = NULL）
  RKG_VM_ATTR     Vm;            // 肇事进程的归属快照（vm.c 在 AsLock 下填；宿主进程 Attr = 0，页错误行与起点逐字相同）
  UINT            FenceId;       // 肇事包：RkgSchedFaultCulpritLocked 选中的软件调度作业的 SubmissionFenceId（杀组之前由
                                 // RkgHwqFaultPlanFor 写；RkgGroupKillVm 只读它写日志）
  BOOLEAN         FenceValid;    // 找到了肇事包；FALSE → DXGK_PAGE_FAULT_FENCE_INVALID（仅在确实找不到时置）
  UINT64          HwqProgress;   // 肇事硬件队列作业的进度值（杀组之前取；HwqValid = 0 时无效）
  UINT64          HwqRtHandle;   // 该作业的运行时硬件队列句柄（同上）
  BOOLEAN         HwqValid;      // 肇事的是硬件队列的作业 → 上报 HWQUEUE_PAGE_FAULTED（否则原 DMA 路径）
} RKG_FAULT_INFO;

// ---- 软件调度的页错误与杀组：记给上下文下一次提交的故障（RKG_GROUP.PfNext；SchedLock） ----------------------------
// 肇事提交的号已不在系统的硬件队列里、又没有可认领的保留项时（页错误），或组被杀时没有一个带退役项的作业可记（杀组），
// 故障记在组上：这个上下文的下一次提交（重提交认领的保留项，或新建的退役项）接过它，按自己的号进退役表、到表头时报
// DMA_PAGE_FAULTED（submit.c 的 RkgPfNextTakeLocked）。只记第一条；上下文销毁、整卡复位、引擎停止与冷重装时放掉，
// 写一行不上报的原因。
typedef struct _RKG_PF_CARRY {
  BOOLEAN         Valid;         // 1 = 有一条等下一次提交接过的故障
  LONG            Kind;          // RKG_TRACK_FAULT_PAGE 或 RKG_TRACK_FAULT_KILL
  UINT            FromFence;     // 故障最初所在提交的号（不在系统的硬件队列里，仅进日志；杀组没有时为 0）
  HANDLE          Process;       // FaultedProcessHandle（肇事进程的 dxgk 句柄；不明 = NULL）
  ULONG64         Va;            // 页错误：故障地址；杀组为 0
  ULONG           Flags;         // 页错误：DXGK_PAGE_FAULT_FLAGS（hwq_calc.c 的 RkgDmaFaultPlan 算好的值）；杀组为 0
  ULONG           Level;         // 页错误：出错的页表层级（叶 = 0）；杀组：原因（RKG_KILL_CAUSE）
} RKG_PF_CARRY;

// ---- 页错误归属到上报之间按 AS 传的记号（RKG_ENGINE.PfMark[AS 号]；只由调度线程读写） ---------------------------
// group.c 的 RkgSchedHandleMmuFaults 先调 RkgHwqFaultPlanFor 归属（记下肇事项的位置），再杀组，随后调度线程调 RkgSchedReportFaults 按记号定去向。
typedef struct _RKG_PF_MARK {
  BOOLEAN         Valid;         // 1 = 本轮这个 AS 的页错误已归属到软件调度的作业
  UCHAR           Where;         // pfplan.h 的 RKG_PFP_AT_*：RETIRE、HELD（故障已记到项上）或 CLEARED（要记给下一次提交）
  ULONG           GroupHandle;   // CLEARED：肇事组的日志编号，与 Group 一起认组
  RKG_GROUP      *Group;         // CLEARED：肇事组（弱指针；SchedLock 下在 Eng->WddmGroups 里找到才解引用）
  UINT            Fence;         // CLEARED：肇事作业的号（只进日志）
} RKG_PF_MARK;

// ---- 挂起请求的两个期限 ----
// 固件确认上限（RKG_CSG_SUSPEND_TIMEOUT_US，suspack.h）只决定何时把这个 CSG 升级为 TERMINATE。向系统回报的期限另算，
// 取下面两个截止时刻的晚者（suspack.h 的 RkgSuspPreemptAnswerUs）：
//  - 请求之后 RKG_PREEMPT_ANSWER_LIMIT_US：节点 TdrDelay 没有进展时系统先发抢占、约 1 s 后 TDR（板上一轮：提交后
//    2.0 s 收到 PreemptCommand，约 1 s 后 TDR 到来）。这种超时抢占在发出 900 ms 后仍未确认就升级。开发板实测普通
//    挂起的确认 41～255 ms。
//  - 节点 0 上次进展（RkgReportCompleted / RkgReportPreempted 报出的时刻，GPU_DEVICE.Node0ProgressAt）之后
//    RKG_PREEMPT_PROGRESS_LIMIT_US：系统判超时看节点的进展标记，完成与抢占完成都算进展，标记 TdrDelay（缺省 2 s）
//    不变才进 TDR（docs/external/dxgkrnl/tdr.md 的"进展与抢占"）。多个上下文轮转时抢占紧跟在进展之后发出，
//    窗口约 2 s：开发板 cts-rtp（2026-12-11）上 900 ms 升级之后，
//    5 次里 4 次仍在请求后 2.17～2.29 s 才 ResetEngine，成功的确认最长 802 ms，深递归光追的单个工作组超过 900 ms
//    就被提前终止。取 1.7 s，给升级后的应答留 300 ms 以上。
// 两个截止时刻都过了仍未确认时把这个 CSG 升级为 TERMINATE（只丢这一个组），随后应答或交系统复位。
#define RKG_PREEMPT_ANSWER_LIMIT_US   900000u
#define RKG_PREEMPT_PROGRESS_LIMIT_US 1700000u
#define RKG_CSG_SUSP_POLL_US        2000u  // 挂起在途时调度线程两次重查之间的最长间隔（µs）；ack 也会触发 JOB 中断叫醒它
// 空闲换出的宽限（group.c 的 RkgSchedPickSuspendLocked）：一个组安静下来的时间（最近进展与连续在槽起点的晚者）
// 不到这个值时，只要还有别的候选就不换它——刚空闲 / 刚恢复的组留在槽上，下一次提交不必重新绑槽（硬件调度下
// 一次 RESUME 是两次固件往返：优先级重排 + RESUME ack，开发板实测 60～180 µs，多的时候串起来 1 ms 量级）。
// 只剩它一个候选时照换（等槽组不能被饿死），所以这个门只影响"换谁"，不影响"换不换"。
#define RKG_SWAP_IDLE_KEEP_US       2000u
// CSG 请求等确认的时长（csgs_upd_ctx_apply_locked：panthor_fw_csg_wait_acks(..., 100)）。系统挂起的截止时刻也按它算；
// 作业超时检查由截止时刻倒推系统挂起的发出时刻，所以放在 group.c 与 submit.c 都能引用的这里。
#define RKG_CSG_ACK_TIMEOUT_MS   100u
// 终止请求第一次没确认时再发一次的上限（group.c 的 RkgGroupTerminateLocked）。只在终杀组（上下文销毁、作业超时、
// 抢占升级）这一条路上用：开发板实测正常的 TERMINATE 在 0.8 ms 内确认（同槽前 3 次 CS STOP 42/17/31 us），
// 20 ms 足够重发一次，而一次终止超时要判死整个引擎、同引擎八个槽上的组全丢，代价不对等。
#define RKG_CSG_ACK_RETRY_MS     20u
#define RKG_CSG_ACK_RETRIES      1u
// 发 TERMINATE 之前把该槽状态域以外的请求位收干净的等待上限（group.c 的 RkgCsgDrainReqLocked）。这段时间只花在
// "该槽还有没被固件取走的 ENDPOINT_CONFIG / STATUS_UPDATE"上：三次上板的超时读数里这些位都已经与 ack 相等，正常路径
// 一次都不进等待（零开销）。按参考实现补齐的前置步骤，不是已证实的根因（见 engreset.h 的注释）。
#define RKG_CSG_DRAIN_TIMEOUT_MS  20u
// 测试注入 Parameters\TermAckDrop 的开机后静默期（ms）：设备启动之后这段时间里一次都不丢确认（group.c 的
// RkgTermAckDropHit）。设备重新启动自己会拆掉上一次留在引擎上的上下文，那些上下文在 StartDevice 之后 1 s 上下才发
// TERMINATE——一次性注入（只丢第一次的那一档）会被这一笔吃掉，切片等到自己的步骤跑起来时开关已经用完。开发板实测
// （切片 x-t501-s5-mid）：开关 0x00010100 在 282.442 s 被读到，283.538 s 就命中了一笔
// `CSG 0 terminate confirmed on retry #1`，而步骤的第一次终止要到 306 s 才发生。值取得比那一段长、比步骤开始短。
#define RKG_TERMACK_ARM_DELAY_MS   5000u

// ---- 组 / 队列 / 作业（panthor_group/panthor_queue/panthor_job） --------------------------------------------
struct _RKG_QUEUE {
  RKG_GROUP      *Group;         // 所属组（不持引用：队列随组释放）
  ULONG           Index;
  UCHAR           Prio;          // 0..15
  ULONG           RingSize;      // 4 KiB..64 KiB，2 的幂
  RKG_KBO        *Ring;          // 用户 VM 内核区，NOEXEC|UNCACHED
  RKG_KBO        *Iface;         // MCU 窗口 8 KiB：ringbuf input @0、output @4 KiB（panthor_fw.c:490）
  ULONG           Doorbell;      // = 槽号 + 1；0 = 这个 CS 没有在槽上编程，不推环
  BOOLEAN         Dead;          // SchedLock：硬件队列已拆、号不在末位而废弃；不编程、不推环，环与接口页随组释放
  ULONG64         Seqno;         // 最后分配的 seqno（每队列单调）
  ULONG64         EnqueuedSeqno; // SchedLock：RkgWddmSubmit 已挂进 Pending 的非空作业累计序号（不含空流，与写环时的 Seqno 同序）
  // SchedLock：本队列第一个写环的非空作业（seqno 1）的用户流。CS 致命错误的命令流转储把它当"初始化流"一并读出
  // （用户态驱动在队列的第一次提交里初始化子队列上下文）；0 = 还没有写过环
  ULONG64         InitStreamAddr;
  ULONG           InitStreamSize;
  LIST_ENTRY      Pending;       // SchedLock：待发 FIFO（RKG_JOB.Link）
  LIST_ENTRY      InFlight;      // SchedLock：已写环未完成，按 seqno
  ULONG64         Insert;        // 环 insert（字节，单调；写环时取模）
  ULONG64         LastExtract;   // 上次看到的 output.extract
  ULONG64         LastProgress;  // GpuNow100ns
  ULONG64         Deadline;      // GpuNow100ns；0 = 没有未完成作业
  // ---- 作业超时与离槽的簿记。组离槽（RkgCsSlotResetLocked）保存剩余超时并开始记账，回槽
  //（RkgCsSlotProgLocked）按剩余时间重设截止时间；离槽的时长不计入作业超时。进展（extract / 完成 / 推入）把超时
  // 时钟重置：LastProgress 移到进展时刻、SuspSlept / SuspCount 清零；离槽中的进展把记账起点移到进展时刻、
  // SuspRemain 刷新为整份超时（回槽的截止时间 = 回槽时刻 + 整份）。
  ULONG64         SuspRemain;    // 离槽时保存的剩余超时（100 ns）；只在离槽期间有意义，回槽即用掉
  ULONG64         SuspSince;     // 本次离槽的开始时刻（GpuNow100ns）；0 = 在槽上
  ULONG64         SuspSlept;     // 自 LastProgress 以来累计离槽时长（100 ns）；杀组原因行的在槽等待 = 期间 − 它
  ULONG           SuspCount;     // 自 LastProgress 以来离槽（调度抢占挂起等）的次数；杀组原因行写出
  // ---- 挂起请求在途时长的簿记（自 LastProgress 以来；进展时清零）。在槽时间分成两段：组能运行的时间，与
  // CSG SUSPEND 已发出、固件还没有确认的时间。后一段里固件正在停这个组，命令流不再前进，但组仍在槽上；
  // 这一段不计入作业超时（离槽时加回剩余超时，累计加回量有上限），其余各项只进作业超时的诊断行。
  ULONG64         SuspAckWait;   // 各次离槽之前"发出 SUSPEND 到确认"的累计时长（100 ns）
  ULONG64         SuspCredited;  // 其中已经加回剩余超时的累计时长（100 ns）；上限是一份作业超时（jobtimeout.h 的 RkgJobTimeoutAckCredit）
  ULONG64         CmdPtrLast;    // 最近一次离槽时固件报告的命令流指令地址（CS_STATUS_CMD_PTR）；0 = 还没有记过
  ULONG           CmdPtrMoves;   // 相邻两次离槽之间指令地址变了的次数：命令流在环的同一个作业里仍在前进
  ULONG           CmdPtrStays;   // 相邻两次离槽之间指令地址没变的次数：这一段在槽时间里命令流没有前进
  // 硬件调度下作业超时到期没有判死的次数（自 LastProgress 以来；进展时清零，只进诊断行；规则见 jobtimeout.h 的
  // "硬件调度下作业超时到期时怎么判"）。两者都不移动 LastProgress。
  ULONG           JtRenews;      // SYNC_WAIT 阻塞、同组还有能运行的队列，续了一份超时
  ULONG           JtResRenews;   // 队列在等引擎资源、另一个在槽组占着端点并且有进展，续了一份超时（上限 6 次，jobtimeout.h）
  ULONG           JtProbes;      // 抢占探测确认（组能被抢占、没有挂死），截止时间按整份超时重算
  // 硬件调度下这条队列上最后一笔完成并写进度栅栏的进度值（作业回收时只增不减地抬）。系统判引擎挂住时，与栅栏内存里
  // 的值、系统最后提交的值一起写出；停滞判定不读它（RkgHwqHangPlan 只读被拒提交与被持作业数）。
  volatile LONG64 HwqLastDone;
  // 驱动手里这条队列还没释放的硬件队列作业数：收下提交时加一（先于抬 RKG_HWQ.LastSubmittedValue），作业释放时减一
  // （晚于回收路径抬 HwqLastDone）。按这个先后，读到 0 时收下过的每一笔都已经释放，经回收路径（RkgJobRetire）释放的
  // 都已经抬过 HwqLastDone；读的一方不需要 SchedLock。
  volatile LONG   HwqHeld;
  // ---- 最近一次 TILER_OOM 回复（SchedLock；group.c 的 RkgGroupProcessTilerOom 写，挂起暂缓 RkgCsgOomWaitLocked 读，规则见
  // suspack.h 的"tiler OOM 回复前后的挂起暂缓"）
  ULONG64         OomReplyAt;    // 回复的时刻（GpuNow100ns）；0 = 这条队列没有回复过
  ULONG64         OomReplyExtract;// 回复时环的取出点；之后取出点变了说明环里的作业完成过
  BOOLEAN         OomReplyNull;  // 回复的是 0 块（堆不再增长，固件转去等片元作业或调增量渲染的异常处理程序）
  // ---- 挂起在途时不回复的 TILER_OOM 之后的去向（SchedLock；状态与事件见 suspack.h 的 RkgOomDropStep）。OFF 状态还决定
  // 回槽取哪个槽（suspack.h 的 RkgOomDropPickSlot，group.c 的 RkgGroupBindStartLocked）；其余字段只用于诊断行
  ULONG64         OomDropAt;     // 不回复的时刻（GpuNow100ns）
  ULONG64         OomDropBackAt; // 之后第一次回槽的时刻
  ULONG           OomDropReq;    // 不回复时这个 CS 的 CS_REQ 与 CS_ACK
  ULONG           OomDropAck;
  LONG            OomDropSlot;   // 不回复时组所在的 CSG 槽：OFF 状态下组回槽时取它
  LONG            OomDropBack;   // 之后第一次回到的 CSG 槽；-1 = 还没回槽
  ULONG           OomDropState;  // RKG_OOM_DROP_*；0 = 没有记下
};

struct _RKG_GROUP {
  volatile LONG   Ref;           // 创建者（WDDM 上下文）一个 + 每个作业一个；归零进 Eng->GroupRelease，调度线程不持 SchedLock 时释放内核 BO
  PRKG_ENGINE     Eng;
  ULONG           Handle;        // 0x1000 + 序号，只作日志编号（组没有用户可见的句柄）
  RKG_VM         *Vm;            // 引用
  LONG            Slot;          // SchedLock：CSG 槽号，-1 = 不在槽
  LONG            KeepSlot;      // SchedLock：被系统抢占挂起前的 CSG 槽（-1 = 没有）；恢复时优先回这个槽，
                                 // 它的固件优先级与门铃号不变，因此不会再发一次优先级重排（省一次固件往返）。
                                 // 只在抢占确认离槽时置；系统挂起、按 VM 换出、终止、绑上之后一律清回 -1
  ULONG           KeepSlotGen;   // SchedLock：记 KeepSlot 时那个槽的世代号（Eng->CsgSlotGen）——槽被别的组
                                 // 编程过世代号就变，回来时槽号相同也是整页重编，不算"回到原槽"
  ULONG64         SlotStart;     // 本轮连续在槽起点（GpuNow100ns；绑槽 / RESUME 时重置——时间片仅算连续在槽时间）
  ULONG64         WaitSince;     // SchedLock：等槽组首次遇到"空闲换出无解"的时刻（0 = 未武装；不在等槽时 BindWaiting 清 0）
  UCHAR           Prio;          // RKGPU_PANTHOR_GROUP_PRIORITY_LOW/MEDIUM/HIGH（REALTIME 建组时拒）
  UCHAR           FwPrio;        // (MEDIUM 或 HIGH 且未重排 ? 8 : 0) + (7 − 槽号)
  // ---- 优先级带与调度属性（SetContextSchedulingProperties 写；SchedLock） ----
  UCHAR           Band;          // DXGK_SCHEDULING_PRIORITY_BAND_*（0..3）；0xFF = 系统没设过，Prio 沿用私有数据
  UCHAR           RtLevel;       // REALTIME 档内的相对优先级 0..31（其它带恒 0）
  SCHAR           InProcPrio;    // 同一进程内的相对优先级 -7..+7
  BOOLEAN         RtFront;       // 1 = REALTIME：与 HIGH 同档，但排在同档最前（取槽次序与固件优先级）
  ULONG           BandSliceMs;   // 这个上下文的时间片（0 = 用引擎的 TimeSliceMs）
  ULONG           BandGraceMs;   // 轮转前的最短连续在槽时间（宽限期；0 = 没有）
  UCHAR           MaxCompute;
  UCHAR           MaxFragment;
  UCHAR           MaxTiler;
  ULONG64         ComputeMask;
  ULONG64         FragmentMask;
  ULONG64         TilerMask;
  ULONG           QueueCount;
  RKG_QUEUE      *Queues[RKG_MAX_CS_PER_CSG];
  RKG_KBO        *SuspendBuf;    // MCU，0x6400（第一版只分配写进 CSG input）
  RKG_KBO        *ProtmSuspendBuf;
  RKG_KBO        *Syncobjs;      // 用户 VM 内核区，每队列 16 B（seqno u64 + status u32 + pad，panthor_syncobj_64b）
  RKG_KBO        *ZombieBo;      // SchedLock：在槽拆除的硬件队列的环与接口页挂这里（固件的 CSG 接口页还
                                 // 引用，立即释放固件会写已释放的映射）；组离槽由调度线程摘链销毁，组销毁走 RkgGroupFree
  ULONG           State;         // RKG_GROUP_*
  BOOLEAN         ColdLost;      // 可恢复冷路径终止的旧组；之后的提交不执行，仅报冷丢失故障
  BOOLEAN         Timedout;
  BOOLEAN         Fatal;
  BOOLEAN         Innocent;
  BOOLEAN         Destroyed;
  ULONG           FatalQueues;   // GROUP_GET_STATE.fatal_queues
  LIST_ENTRY      ReleaseLink;   // Eng->GroupRelease（EvtLock）
  // ---- WDDM 组建簿记后不绑槽，调度线程在绑槽条件满足时 RkgGroupBindStartLocked ----
  BOOLEAN         Wddm;          // 普通上下文的组
  BOOLEAN         BindWaitLogged;// SchedLock：绑槽条件不满足的 'W' 已打过（每组一次）
  ULONG64         UnboundSince;  // SchedLock：本组有作业、不在槽上、等绑槽的起点（GpuNow100ns；0 = 不在等）。提交进不在槽的组时
                                 // 记，BindWaiting 发现它已在槽、没活或不该绑（被系统挂起、被抢占扣着）时清；未绑槽看护按它判
  LIST_ENTRY      WddmLink;      // Eng->WddmGroups（SchedLock）：CreateContext 挂、DestroyContext 摘
  // ---- 中途抢占保留的提交（SchedLock） ----
  LIST_ENTRY      HeldList;      // 保留的退役表项（RKG_FENCE_TRACK.Link，按原提交顺序；持表项自身的"表"引用）
  ULONG           HeldCount;     // HeldList 项数
  BOOLEAN         MidHeld;       // 已计 mid_suspend（未完成作业被扣在挂起缓冲里），RESUME 时计 mid_resume、被终止时计 mid_abandon
  RKG_PF_CARRY    PfNext;        // 记给这个上下文下一次提交的页错误（见 RKG_PF_CARRY）；HeldList 上只有真正保留的包
  // ---- 系统挂起单个上下文（SuspendContext / ResumeContext；SchedLock） ----
  // 在途与否看槽上的挂起请求记录（RKG_CSG_SLOT.Susp 的 RKG_SUSP_OS 位）；这里只放系统给的请求内容与挂起后的标记。
  BOOLEAN         SuspOsSuspended;// 1 = 已被系统挂起：调度线程不绑它，直到 ResumeContext
  BOOLEAN         SuspOsResume;   // 1 = 挂起还没 ack 或仍在推迟就来了 ResumeContext：完成时不置 SuspOsSuspended
  HANDLE          SuspOsCtx;      // 系统给的上下文句柄（完成中断原样带回）
  ULONG64         SuspOsFence;    // 系统给的挂起栅栏（完成中断原样带回）
  // ---- 引擎复位（ResetHwEngine 对受影响的组调 DxgkCbInvalidateHwContext） ----
  // 系统给这个组所属上下文的运行时句柄，DxgkCbInvalidateHwContext 的 hHwContext 用它：CreateHwContext 建组时记入参
  // hHwContext；CreateContext（带 HwQueueSupported）建的上下文在建第一条组队列时记入参 hContext（hwq.c 的
  // RkgHwqRecordInvalidateHandle）。SchedLock 下写。NULL = 还没有组队列、运行时句柄没取到，或旧式上下文：复位时不调回调。
  HANDLE          hHwContext;
  // ---- 杀组之后的"待作废"标记（SchedLock 写与清） ----
  // 1 = 硬件调度下组已被驱动杀掉（作业超时、挂起超时、固件进展计时器、命令流致命异常等，原因见 killplan.h）、硬件
  // 上下文系统还没作废：杀组函数按 RkgKillReportPlan 的 RKG_KILL_REPORT_INVALIDATE 置（submit.c 的
  // RkgSchedKillReportLocked），ResetHwEngine 把带它的组补进受害组快照、当主因组作废（杀掉的组已 TERMINATED、没有
  // 未完成作业，进不了复位核心自己的快照），作废成功后清 0；到作废为止到达的提交照旧带错退役，进度栅栏与杀组时
  // 带错退役的作业一样暂扣到作废结果出来（HwqHoldArm），作废行按 RkgHwqCancelClass 单独一类。带它的组不报
  // SUSPEND_CONTEXT_COMPLETED：被作废的上下文由系统了结在途挂起。
  BOOLEAN         PendInvalidate;
  // 1 = 软件调度下组被驱动杀掉、要把第一个带错完成的提交按 DMA_PAGE_FAULTED 报（RKG_KILL_REPORT_DMA_FAULT）：杀组
  // 函数在终止之前置，作业带错完成时记到第一个带退役项的作业上并清 0（RkgQueueFailJobsLocked）；终止后处理结束时
  // 仍为 1（没有可记的作业）就改记给下一次提交（PfNext）并清 0。只在 SchedLock 下、杀组的一次调用之内为 1。
  BOOLEAN         KillFault;
  UCHAR           KillCause;     // KillFault 为 1 时：杀组原因（RKG_KILL_CAUSE），只进上报行
  // 非 0 = 正在收尾一个随后要作废硬件上下文的组，取值是暂扣的来源（hwq_calc.h 的 RKG_HWQ_HOLD_SRC_*）：其间带错退役的
  // 作业不写进度栅栏，记进 hwq.c 的暂扣表（RkgHwqHoldJob），等 ResetHwEngine 拿到作废结果再丢弃或补写。只在 SchedLock
  // 下、一段收尾的前后置与恢复：group.c 的 RkgSchedTerminateVictimsLocked（RESET，复位核心的受害组）与
  // RkgGroupKillExLocked（KILL，杀组并报 GPU_ENGINE_TIMEOUT），hwq_exec.c 的 RkgHwqDrainSubmitLocked（WAITCTX，待作废组的提交）。
  UCHAR           HwqHoldArm;
  // ---- 调度日志（SchedLock） ----
  HANDLE          SchedLogContext;// 条目里的 hKmdContext：CreateContext 回的 RKG_CONTEXT* 或 CreateHwContext 回的 RKG_HWCTX*
  UCHAR           SchedLogState;  // 最近写入的 DXGK_SCHEDULING_LOG_CONTEXT_STATE_*；0xFF = 这个缓冲还没写过
  // 固件上一次刷新各 CS 状态（挂起或终止的确认、STATUS_UPDATE 的确认）时记下的队列位（panthor 的 idle_queues /
  // blocked_queues，[参考: ref/linux/panthor/panthor_sched.c:1270-1340]）。IdleQueues：UNBLOCKED 且环已取空、scoreboard 0；
  // BlockedQueues：SYNC_WAIT 且 scoreboard 0。作业超时据此判"阻塞且整组空闲"（submit.c）。SchedLock。
  ULONG           IdleQueues;
  ULONG           BlockedQueues;
  // 同一次刷新里在执行的 CS（CSG 分到了端点、CS 有 scoreboard、阻塞原因是 UNBLOCKED 或 SB_WAIT；jobtimeout.h 的
  // RkgJobTimeoutCsExecuting），与刷新的时刻（GpuNow100ns；0 = 还没刷新过）。硬件调度下作业超时到期时据此判要不要发抢占
  // 探测，刷新早于这一次上槽（SlotStart）时不用（接口页可能是槽上一个组留下的）。
  ULONG           ExecQueues;
  ULONG64         StatusSyncAt;
  ULONG64         StatusUpdateSentAt; // 异步 STATUS_UPDATE 的发出时刻（GpuNow100ns；0 = 没有在途的请求）
  // 最近一次给本组任一队列续作业超时的时刻（GpuNow100ns；0 = 还没续过）。等资源的一组据此判另一个在槽组是否还在动：
  // 它在最近一份超时之内续过期说明它的队列还有能运行的工作（jobtimeout.h 的 RKG_JT_EXP_RENEW_RES）。SchedLock。
  ULONG64         JtRenewAt;
};

struct _RKG_JOB {
  volatile LONG   Ref;
  RKG_GROUP      *Group;         // 引用
  RKG_QUEUE      *Queue;
  LIST_ENTRY      Link;          // Queue->Pending / Queue->InFlight（SchedLock）
  ULONG64         StreamAddr;
  ULONG           StreamSize;    // 0 = 空流同步点（Empty）
  ULONG           LatestFlush;
  ULONG64         Seqno;
  ULONG64         RingStart;     // 写环的 [Start, End)（字节，单调）
  ULONG64         RingEnd;
  BOOLEAN         Empty;
  // ---- WDDM 作业的提交 fence ----
  UINT            SubmissionFenceId; // WDDM 作业：所属提交的 fence（日志）；第 1 段作业 0
  RKG_FENCE_TRACK *Track;        // WDDM 作业：退役表项（持一个引用，作业完成/作废时 RkgTrackJobDone 放）；第 1 段作业 NULL
  ULONG64         OrderSince;    // SchedLock：跨组按提交号写环（Parameters\CrossGroupOrder）第一次把它留在待发链上的时刻
                                 //   （GpuNow100ns；0 = 没被留过或已放行）
  ULONG64         WaitFragSeqno; // 序言 FLUSH_CACHE2 之前等同组片元子队列（CS 1）到达的内核同步对象序号（0 = 不等；RkgWddmSubmit 填）
  BOOLEAN         WaitFragForceFlush; // WaitFragSeqno 非 0 时把序言刷新号置 0，免得 CS 1 的 0x033 先抬 LATEST_FLUSH 跳过本队列的 0x233
  // ---- 作业归属（SchedLock；挂 / 摘硬件队列待发表时是 RKG_HWQ.SubLock） ----
  UCHAR           Owner;         // RKG_JOB_OWNER_*：作业现在挂在哪条链表上，决定哪条路径可以回收它
};

// 作业归属。一个作业同一时刻仅挂在一条链表上，归属决定哪条路径可以把它摘下来并回收：
//   NONE  不在任何链表上：从未挂链的作业，或已经回收的作业。回收只对已经离开链表的作业做一次，之后停在这里。
//   QUEUE 组的待发链 / 未完成链（Queue->Pending / Queue->InFlight），由调度线程在 SchedLock 下摘。
//   HWQ   硬件队列的待发表（RKG_HWQ.Subs），提交路径在 SubLock 下挂、调度线程的排空在 SubLock 下摘。
//   BATCH 排空 / 拆除路径已经从链表摘到自己的本地批；回收不再摘链。
// 整卡复位第一阶段只回收已经进了组的待发链 / 未完成链的作业；还留在 RKG_HWQ.Subs 上的作业归复位后的调度线程排空。
// 两边的作业集合不相交，因此同一个作业只经过一条回收路径。
#define RKG_JOB_OWNER_NONE   ((UCHAR)0u)
#define RKG_JOB_OWNER_QUEUE  ((UCHAR)1u)
#define RKG_JOB_OWNER_HWQ    ((UCHAR)2u)
#define RKG_JOB_OWNER_BATCH  ((UCHAR)3u)

// ---- CSG 槽、AS 槽 ---------------------------------------------------------------------------------------------------
// 挂起请求记录（规则见 suspack.h）。槽上的组离槽或复位清槽时整份清零。SchedLock。
typedef struct _RKG_CSG_SUSP {
  ULONG           Origin;        // RKG_SUSP_* 位：要这个组离槽的发起方；0 = 没有请求
  ULONG64         SentAt;        // 写 SUSPEND 的时刻（GpuNow100ns）；0 = 没有发（系统挂起在预留区不可达时推迟，或 tiler OOM 暂缓）
  ULONG           PreemptReq;    // 并入这笔请求的最近一个抢占请求号（只进日志）
  ULONG64         HeldAt;        // 这笔请求第一次因 tiler OOM 暂缓的时刻（GpuNow100ns）；0 = 没有暂缓过。发出后保留到清记录，
                                 // 带中途抢占位时确认期限扣掉暂缓的时长（suspack.h 的 RkgSuspPreemptLimitAfterHold）
  ULONG           HeldQueue;     // 第一次暂缓时要求暂缓的队列号（只进发出时的日志行）
} RKG_CSG_SUSP;

typedef struct _RKG_CSG_SLOT {
  RKG_GROUP                *Group;          // SchedLock：NULL = 空槽
  RKG_CSG_SUSP              Susp;           // SchedLock：挂起请求记录
  volatile CSF_CSG_INPUT   *In;             // 共享段里的 CSG input/output（ENGINE START 时由控制区算出，RkgEngineMapIfaces）
  volatile CSF_CSG_OUTPUT  *Out;
  volatile CSF_CS_INPUT    *CsIn[RKG_MAX_CS_PER_CSG];
  volatile CSF_CS_OUTPUT   *CsOut[RKG_MAX_CS_PER_CSG];
} RKG_CSG_SLOT;

typedef struct _RKG_AS_SLOT {
  RKG_VM         *Vm;            // AsLock：占用它的 VM（不持引用：VM 释放前先放 AS）；AS0 恒 NULL（MCU）
} RKG_AS_SLOT;

// ---- GPU 半虚拟化的观测计数（仅进日志，不进 0xE01） -----------------------------------------------------------
// 系统的诊断计数结构 RKG_DIAG 在 rk3588gpu.h，与用户态共用 0xE01 的布局（加字段要升 ABI），所以三处观测的计数放这里。
// 三处都只看系统给的标志：标志非 0 才计数；"已记过"的位由 InterlockedOr 置位，vmpolicy.h 的 RkgPvFirstLog 判定是不是第一次。
// GpuPv 关时这些字段恒 0（系统不把本适配器当可半虚拟化的，不会带这些标志来）。
typedef struct _RKG_PV_OBS {
  volatile LONG   QaiSeen[RKG_PV_SEEN_WORDS(RKG_PV_QAI_COUNT)];  // 位图：第 i 位 = 查询槽 i 已记过一行
  volatile LONG   QaiCount[RKG_PV_QAI_COUNT];                    // 查询槽 i 带虚拟化标志的次数（含记过的那一次）
  volatile LONG   ProcSeen;                                      // 位图：第 c 位 = 进程标志分类 c 已记过一行
  volatile LONG   ProcCount[RKG_PV_PROC_CLASSES];                // 分类 c 的虚拟机进程个数（含记过的那一个）
  volatile LONG   SubmitSeen;                                    // 0/1：已记过一行虚拟机提交
  volatile LONG   SubmitCount;                                   // 带 VirtualMachineData 的提交次数
} RKG_PV_OBS;

// ---- 引擎（引擎上下文不挂 WDFDEVICE，是 adapter 的成员 GPU_DEVICE.Eng；RkgEng() 直接取成员） ----------
// 引擎状态"已挂起"取 4，接在 rk3588gpu_uapi.h 的 RKGPU_ENGINE_*（0～3）之后；该头与用户态共用，所以定义在本文件，
// RKG_PS_ENG_SUSPENDED（pwrsave.h）与它同值，engine.c 有编译期断言。DEVICE_INFO 的 engine_state 返回 4。
#define RKGPU_ENGINE_SUSPENDED  4u

// CS 致命错误的命令流转储请求（RKG_ENGINE.PfDump；SchedLock 下填与取）。CS_FATAL 处理（持 SchedLock）只拷值、取 VM 引用，
// 调度线程放掉全部锁之后在 PASSIVE 读内存、写 pfdump 行（submit.c 的 RkgSchedPfDumpRun）。每次设备启动只转储前
// RKG_PF_DUMP_MAX 次（Parameters\PfFirst 非 0 时取它的值）；请求占一个空格，RKG_PF_DUMP_MAX 也是同时挂着的请求数上限。
#define RKG_PF_DUMP_MAX  4u
// 同组的顶点与分块（CS 0）、片元（CS 1）子队列在出错时的未完成作业：报 CS_FATAL 的常是另一条子队列（开发板实测是计算
// 子队列 CS 2），出错的片元作业与它的平铺器上下文要从这两条子队列的流里找（submit.c 的 RkgPfdTilerLog）。
// 只拷值，读内存在调度线程放锁之后。报 CS_FATAL 的 CS 本身不进这张表。
#define RKG_PF_DUMP_PEERS  2u
typedef struct _RKG_PF_DUMP_PEER {
  ULONG           Cs;            // 同组的 CS 号（角色是顶点与分块或片元的队列，见 pfscene.h 的 RkgPfsCsRole）
  BOOLEAN         Covered;       // 未完成表里有作业覆盖 Extract；FALSE 时只写一行现场，不读流
  ULONG           InFlight;      // 这条队列的未完成作业数
  ULONG64         Extract;       // 环的取出点（没有接口时为 0）
  ULONG64         Insert;
  ULONG64         Fence;         // 覆盖作业的提交 fence（硬件队列的作业是进度值）
  ULONG64         Seqno;
  ULONG64         StreamAddr;
  ULONG           StreamSize;
} RKG_PF_DUMP_PEER;
typedef struct _RKG_PF_DUMP_REQ {
  RKG_VM         *Vm;            // 引用（RkgVmGet）：VM 保活所属进程对象，转储时页表根仍可取；NULL = 空格
  ULONG           Nth;           // pfdump #n（本次设备启动以来的第几次 CS 致命错误）
  ULONG           Group;         // 组的日志编号
  ULONG           Slot;          // CSG 槽
  ULONG           Cs;
  ULONG           QueueIndex;    // RKG_QUEUE.Index：与提交前快照（RKG_PF_PRE）对号
  BOOLEAN         Covered;       // 未完成表里有作业覆盖 Extract；FALSE 时只转储初始化流
  ULONG64         Fence;         // 覆盖作业的提交 fence（硬件队列的作业是进度值）
  ULONG64         Seqno;
  ULONG64         StreamAddr;
  ULONG           StreamSize;
  ULONG64         InitAddr;      // RKG_QUEUE.InitStreamAddr / InitStreamSize
  ULONG           InitSize;
  ULONG64         Extract;
  ULONG64         Insert;
  ULONG           Exception;     // CS fatal 的异常码
  ULONG64         Info;          // CS fatal_info
  ULONG64         FaultVa;       // 请求时 VM 记下的最近一次页错误的出错地址（RKG_VM.PfFaultVa）；0 = 这个 VM 没有页错误
  ULONG           QueueCount;    // 组的队列数（G->QueueCount）：与 PfHeapAll 一起定各 CS 的角色（pfscene.h 的 RkgPfsCsRole）
  ULONG           PfHeapAll;     // 请求时的 Eng->PfHeapAll：非 0 时认带硬件队列的组的 CS 3/4，并写 Polygon List 所在块的头尾
  ULONG           PeerCount;     // Peer[] 的有效项数
  RKG_PF_DUMP_PEER Peer[RKG_PF_DUMP_PEERS];
} RKG_PF_DUMP_REQ;

// 提交前快照（诊断开关 Parameters\PfPreRead，缺省关）：普通提交在入队之前读出用户流里每个 MOVE48 目标所在的 64 字节行
// 与后一行，命令流转储时与出错时同一行的内容逐字对照。键是（组的日志编号、队列号），每个队列只留最近一次提交。
// 表放在引擎里、按格轮换，不放进 RKG_QUEUE：每个队列一份要给每个组多占数十 KiB，而开关缺省是关的。格满时覆盖最久
// 没写的一格。整张表由 PfPreLock 保护（只保护这张表；持锁时只拷内存，不取别的锁、不写日志）。
#define RKG_PF_PRE_SLOTS  8u
#define RKG_PF_PRE_LINES  64u            // = pfscene.h 的 RKG_PFS_PRE_LINES_MAX（32 个目标 × 2 行）
typedef struct _RKG_PF_PRE {
  ULONG           Group;         // 组的日志编号；0 = 空格
  ULONG           QueueIndex;
  ULONG64         Fence;         // 这次提交的 SubmissionFenceId
  ULONG64         Seq;           // 写入次序（RKG_ENGINE.PfPreSeq），选覆盖哪一格
  ULONG           Lines;         // Va[0..Lines) 有效
  ULONG64         ReadMask;      // 位 i = 1：第 i 行读到了；0：没有映射
  ULONG64         Va[RKG_PF_PRE_LINES];
  ULONG64         W[RKG_PF_PRE_LINES][8];
} RKG_PF_PRE;

struct _RKG_ENGINE {
  PGPU_DEVICE     Dev;
  volatile LONG   State;         // RKGPU_ENGINE_*；只在持 CtlLock 时改（复位流程也持 CtlLock）
  ULONG           Generation;    // 每次 START 加 1，0 表示引擎从未启动（只进日志）
  EX_RUNDOWN_REF  Rundown;       // ENGINE 属性 IOCTL 持有；STOP 时等它
  // ---- 缓存（START 时读，DEV_QUERY 用） ----
  struct rkgpu_panthor_gpu_info  GpuInfo;
  struct rkgpu_panthor_csif_info Csif;
  ULONG           CsgSlotCount;  // = Csif.csg_slot_count（≤ RKG_MAX_CSG_SLOTS）
  ULONG           CsgSlotGen[RKG_MAX_CSG_SLOTS];   // 每次把这个槽编程给一个组就加一：用来判"槽这一段时间没被别组用过"
  ULONG           CsSlotCount;   // = min(Csif.cs_slot_count, RKG_MAX_CS_PER_CSG)
  ULONG           SavedMask[RK3588GPU_IRQ_COUNT];   // START 前第 0 段的三组 INT_MASK，STOP 时还原
  // 挂起前那一刻的三组 INT_MASK（含 vm.c 打开的用户 AS 故障位），恢复时按它还原；PsMasksSaved 置位才用
  ULONG           PsMask[RK3588GPU_IRQ_COUNT];
  BOOLEAN         PsMasksSaved;
  volatile LONG   PsSuspendedGroups;                // 最近一次挂起保留的组数（只进日志）
  volatile LONG   PsUnboundVms;                     // 最近一次挂起解绑的 AS 槽数（只进日志）
  // 1 = 这一次挂起由整个 GPU 的运行时电源发起（组件 0 进 F1），回到 F0 之后清；D3 与电源循环测试的挂起为 0。
  //   device.c 的 GpuRtpmPowerOffLocked / GpuRtpmPowerOnLocked 写（持 CtlLock），引擎挂起与恢复和入口放行读
  volatile LONG   RtpmOff;
  // ---- 硬件资源 ----
  RKG_CSG_SLOT    Slots[RKG_MAX_CSG_SLOTS];         // SchedLock
  RKG_AS_SLOT     As[GPU_AS_COUNT];                 // AsLock；As[0] = MCU
  ULONG           AsAllocMask;   // AsLock：bit0 恒 1
  LIST_ENTRY      AsLru;         // AsLock：RKG_VM.LruLink
  // AS 命令的等待状态（mmuwait.h）在 GPU_DEVICE.MmuWait：AS0 与用户 AS 共用一份，用户 AS 的命令在 AsLock 下改它；
  // 复位⑤、引擎停止、引擎恢复收回全部 AS 时清标记（vm.c RkgVmReleaseAllAs / RkgVmResumeAllAs）
  // AsLock：TLB 没有失效、暂不能放页的内核映射（vm.c 的 RKG_KMAP 单链，KmapDeferredCount 条）。RkgVmReleaseAllAs 收回
  // 全部 AS 之后统一放；引擎对象清零分配，空链 = NULL
  PVOID           KmapDeferred;
  ULONG           KmapDeferredCount;
  // ---- 锁（层次全序见 wddmif.h 第 10 节，只写那一份；下面各字段注释里的 Ln 是那里的层号。WaitLock 一律是 RKG_LOCK（KMUTEX），
  //      没有 IrqLock：单入口 ISR 下的同步由 DxgkCbSynchronizeExecution 完成）
  ERESOURCE       HwGate;        // L2：共享 = IOCTL 线程访问 GPU 寄存器；独占 = 复位、引擎停止（RkgHwGate* 内联函数）
  RKG_LOCK        McuWinLock;    // L4：MCU 内核窗口 VA 分配器与 AS0 页表改动
  RKG_LOCK        SchedLock;     // L5：槽表、组状态、队列 FIFO/未完成表、环、CSG/CS 接口区
  RKG_LOCK        AsLock;        // L6：AS 槽、LRU、AS 寄存器、Vm->AsId/ActiveCnt
  // L7 的 FlushLock（GPU_CMD 清缓存与软复位）在 GPU_DEVICE：没有引擎上下文的阶段（bringup、拆除）同样要用
  KSPIN_LOCK      EvtLock;       // L8：PendingJob/PendingMmu/WakeReasons/GroupRelease
  // ---- 调度线程与事件 ----
  PKTHREAD        SchedThread;   // ObReferenceObjectByHandle 得到的引用；NULL = 没有线程
  KEVENT          SchedWake;     // 同步事件
  KEVENT          StopEvent;     // 通知事件：调度线程退出
  ULONG           PendingJob;    // EvtLock：DPC 交来的 JOB_INT 位（CSG 位 + GLOBAL）
  ULONG           PendingMmu;    // EvtLock：DPC 交来的 MMU 故障位（bit0..15）
  ULONG           WakeReasons;   // EvtLock：RKG_WAKE_*
  LIST_ENTRY      GroupRelease;  // EvtLock：引用归零的组（RKG_GROUP.ReleaseLink）
  volatile LONG   ResetPending;  // 0→1 才排复位（reset.c；仅 MANUAL 走这条）
  ULONG           ResetReason;   // RKGPU_RESET_*
  // 内部复位触发（原因 1..6）在 WDDM 下不自己复位——置 Faulted = 引擎判死，
  // 调度线程不推作业 / 不报 DMA_COMPLETED / 不读写寄存器，VidSch 看不到进展 → TDR 接手；QueryEngineStatus 返回 0。
  // 清 0：RestartFromTimeout ⑧、RkgTdrAbandon、引擎停止（group.c RkgSchedKillAll）、MANUAL 慢复位（RkgResetRun 末尾）
  volatile LONG   Faulted;       // 1 = 引擎判死（等 VidSch TDR）；Interlocked 维护，任意 IRQL 可读
  ULONG           FaultReason;   // 置 Faulted 的原因（RKGPU_RESET_* 1..6）；先写它再置 Faulted，TDR ②③ 拿它当
                                 // RkgSchedPreReset 的原因（PING 超时与 MCU 页错误 → 全部槽都不发 TERMINATE；CSG 应答超时
                                 // 只跳到 CsgAckTimeoutMask 记了位的槽）
  // CSG 请求没应答的槽号位图（group.c 的 RkgSchedNoteCsgAckTimeout 在排 RKGPU_RESET_CSG_ACK_TIMEOUT 之前记）：复位②③
  // 只跳过这些槽，其余槽照常发 TERMINATE、按固件确认收尾。0 = 没有按槽的账（固件回了坏状态之类）→ 按整个固件无响应对待。
  // SchedLock；RkgSchedPreReset 用过一次即清。
  ULONG           CsgAckTimeoutMask;
  KTIMER          Watchdog;      // reset.c：12 s ping
  KDPC            WatchdogDpc;   // RkgWatchdogDpc（reset.c），只置位 + 唤醒
  // ---- 内存 ----
  PVOID           McuWinAlloc;   // McuWinLock：vamap.h 区间分配器，MCU 窗口 [0x04200000, 0x08000000)
  PVOID           TablePages;    // gem.c 私有：表页缓存（64 KiB 一块、按页发放）
  ULONG64         BoQuotaBytes;  // 缺省物理内存 3/4，注册表 Parameters\BoQuotaMB
  ULONG64         VmSeq;         // RKG_VM.Seq 的来源（InterlockedIncrement64）
  // ---- 计数（DEVICE_INFO；各模块用 Interlocked* 维护） ----
  volatile LONG   CsgSlotsUsed;  // group.c
  volatile LONG   UserAsUsed;    // vm.c
  volatile LONG   Groups;        // group.c
  volatile LONG   Vms;           // vm.c
  volatile LONG64 BoCount;       // gem.c（用户 + 内核）
  volatile LONG64 BoBytes;       // gem.c
  volatile LONG64 KernelBoBytes; // gem.c
  volatile LONG64 JobsSubmitted; // submit.c
  volatile LONG64 JobsCompleted; // submit.c
  volatile LONG64 ResetCount;    // reset.c
  volatile LONG64 EngineResetCount; // 单引擎复位返回成功并终止了受害组的次数（DEVICE_INFO 的 engine_reset_count）；整卡 ResetCount 不变
  ULONG           LastResetReason; // reset.c
  ULONG           WatchdogMs;    // 恒为 RKG_WATCHDOG_MS（没有注册表读取路径；DEVICE_INFO 输出，reset.c 的看门狗定时器也用它）
  ULONG           JobTimeoutMs;  // 缺省 RKG_JOB_TIMEOUT_MS，注册表 Parameters\JobTimeoutMs
  RKG_TDR         Tdr;           // TDR 两 DDI 之间的中间状态（ResetFromTimeout → RestartFromTimeout）
  // ---- WDDM 组链、退役表与计数 ----
  LIST_ENTRY      WddmGroups;    // SchedLock：全部 WDDM 组（RKG_GROUP.WddmLink；调度线程据此找"未绑槽且就绪"的组，抢占据此摘包）
  volatile LONG   WddmGroupSeq;  // WDDM 组的日志编号来源（RKG_GROUP.Handle = 0x1000 + 序号）
  KSPIN_LOCK      RetireLock;    // 最低层自旋锁：退役表 + DMA_COMPLETED/PREEMPTED/PAGE_FAULTED 上报
                                 // （上报在锁内经同步例程做，fence 单调）；持任何别的锁时都可以拿，持它时不拿任何别的锁
  LIST_ENTRY      RetireList;    // RetireLock：节点 0 的 fence 退役表（RKG_FENCE_TRACK.Link，按提交顺序）
  ULONG           RetireCount;   // RetireLock：表里的项数（日志）
  RKG_PF_MARK     PfMark[GPU_AS_COUNT]; // 调度线程：本轮页错误归属的记号，下标是 AS 号（RkgHwqFaultPlanFor 写，RkgSchedReportFaults 取走）
  // 抢占请求一侧的三项（PreemptReq、PreemptFenceId、PreemptReqGen）在 RetireLock 下成组写、成组取走：请求的号与
  // 代数不会和另一次请求的拼在一起。别处只把 PreemptReq 当提示读（不持锁）。
  volatile LONG   PreemptReq;   // RetireLock：PreemptCommand 置 1、调度线程取走时清 0
  volatile LONG   PreemptFenceId;// RetireLock：还没取走的那次 PreemptCommand 的 PreemptionFenceId
  BOOLEAN         SuspendResetPending;       // RetireLock：挂起超时留下的节点 0 栅栏等系统复位，暂停完成类上报
  BOOLEAN         SuspendResetUntrackedPaging; // RetireLock：等待期间分页包的退役表项分配失败，只能整卡复位
  BOOLEAN         PreemptWaiting;// RetireLock：已切下未完成的包，等被切下包的组都离槽后报 DMA_PREEMPTED
  UINT            PreemptWaitFenceId;// RetireLock：置 PreemptWaiting 的那次请求的号，DMA_PREEMPTED 报它。与
                                 // PreemptFenceId 分开：等组离槽期间到达的新请求只改请求一侧，不改已在等的应答
  volatile LONG   PreemptSuspWaits;// 带 RKG_SUSP_PREEMPT 位、组还没离槽的挂起请求数（SchedLock 下增减，RetireLock 下读）
  // ---- 抢占请求带代数（单引擎复位与 TDR 重启清表时加一，见 RkgRetireEngineReset、RkgRetireTdrRestart） ----
  volatile LONG   PreemptGen;    // 抢占代数：单引擎复位清表与 TDR 重启清表时加一；请求与等待中的抢占都带它，变了就丢掉
  volatile LONG   PreemptReqGen; // RetireLock：还没取走的抢占请求带的代数（RkgSchedPreemptRequest 写，RkgSchedPreemptTake 取）
  volatile LONG   PreemptWaitGen;// RetireLock：置 PreemptWaiting 的请求代数，报 DMA_PREEMPTED 之前核对
  RKG_WSTAT       WStat;         // 新路径计数（只进日志）
  ULONG           FwPrioReorder; // Parameters\FwPrioReorder（DWORD，缺省 1）：0 = 不重排、HIGH 组按 MEDIUM 档算 FwPrio
  ULONG           PrioProcsBytes;// Parameters\PriorityProcesses（REG_MULTI_SZ）字节数（含收尾双 NUL；0 = 仅有内建 dwm.exe）
  WCHAR           PrioProcs[RKG_PRIO_PROCS_MAX / sizeof(WCHAR)]; // 原样 REG_MULTI_SZ（映像文件名，比较不分大小写）
  ULONG           TimeSliceMs;   // Parameters\TimeSliceMs（DWORD，缺省 RKG_TIME_SLICE_MS = 50；0 = 关轮转，回到不轮转的行为）
  ULONG64         RotateDue;     // SchedLock：上次换出时刻 + 时间片（GpuNow100ns）；一次换出后至少隔这么久才换下一个
  ULONG           StallKickMs;   // Parameters\StallKickMs（DWORD，缺省 RKG_STALL_KICK_MS = 10；0 = 关）
  ULONG64         StallNextKick; // SchedLock：下次允许写全局门铃寄存器（doorbell 0）的时刻（GpuNow100ns）
  // Parameters\OomSuspendTestUs（DWORD，缺省 0 = 关；1～RKG_OOM_TEST_US_MAX；StartDevice 读一次，超出按 0）：诊断注入开关，
  // 每次返回 0 块之后忙等这么多 µs 再对这个组发一次挂起（发起方 RKG_SUSP_TEST，照样经过 suspack.h 的 tiler OOM 暂缓），
  // 复现回复之后很快到来的系统抢占
  ULONG           OomSuspendTestUs;
  ULONG           EngineReset;   // Parameters\EngineReset（DWORD，缺省 1）；没有或非 0 = 超时恢复走单引擎复位，写 0 = 整卡复位
  ULONG           HwSch;         // Parameters\HwSch 归一后的取值（0 = 不询问系统、不声明；1 = 询问并声明；2 = 仅询问）
  ULONG           GpuPv;         // Parameters\GpuPv 归一后的取值（0 = 不置半虚拟化能力位；1 = 置）。StartDevice 读一次
  RKG_PV_OBS      Pv;            // 半虚拟化的三处观测计数（仅进日志；GpuPv 关时恒 0）
  ULONG           HwSchOsAllows; // DxgkCbIsFeatureEnabled(DXGK_FEATURE_HWSCH) 返回的 Enabled（系统是否允许驱动打开）
  ULONG           HwSchActive;   // 1 = 已声明支持硬件调度（GetNodeMetadata 报 ContextSchedulingSupported）；CreateContext 拒绝时写进原因
  /* 优先级带与调度属性。四个带的参数由 SetupPriorityBands 存下，上下文调度属性从这里取带的缺省值；
     下标 = DXGK_SCHEDULING_PRIORITY_BAND_*，长度与 DXGK_SCHEDULING_PRIORITY_BAND_COUNT 一致（hwq.c 有 C_ASSERT）。 */
  ULONG64         BandGrace100ns[RKG_PRIO_BAND_COUNT];      // gracePeriodForBand：某带抢占其它带时的宽限期（100 ns；IDLE 的不用）
  ULONG64         BandQuantum100ns[RKG_PRIO_BAND_COUNT];    // processQuantumForBand：带内跨进程的缺省量子（100 ns）
  ULONG64         BandProcGrace100ns[RKG_PRIO_BAND_COUNT];  // processGracePeriodForBand：带内进程互抢的宽限期（100 ns）
  ULONG           BandTargetNormalPct;    // targetNormalBandPercentage（0..50，缺省 10；仅记录并输出日志）
  volatile LONG   BandsValid;             // 1 = 系统调过 SetupPriorityBands（Interlocked 维护，任意 IRQL 可读）
  volatile LONG   FocusPresent;           // NotifyFocusPresent：1 = 焦点出现，调度线程本轮做一次让出检查（SchedLock 下清）
  BOOLEAN         FocusYield;             // SchedLock：让出检查允许本轮轮转不看时间片的等待（只放行一次）
  volatile LONG   FocusChecks;            // 让出检查做了几次（日志）
  volatile LONG   FocusSkipped;           // 让出检查时没有等槽的高档组（只计数）
  /* 系统的调度日志环形缓冲。SetSchedulingLogBuffer 与全部条目写者都在 SchedLock 下访问；
     条目由 CPU 写，GPU VA 只按 DDI 入原样记下。 */
  DXGK_SCHEDULING_LOG_BUFFER *SchedLog;
  D3DGPU_VIRTUAL_ADDRESS SchedLogGpuVa;
  ULONG           SchedLogEntries;        // NumberOfEntries；0 = 没有缓冲
  ULONG           SchedLogInterruptEntry; // 写到这个索引时报 SCHEDULING_LOG_INTERRUPT
  volatile LONG   SchedLogWrites;         // 已发布的条目数（日志）
  volatile LONG   SchedLogInterrupts;     // 指定索引的中断上报次数（日志）
  volatile LONG   DbgInfoBusy;   // CollectDbgInfo 正在用 Dev->DbgInfoStage（1 = 忙）。零级 DDI 可并发进入，之后的调用跳过拷贝
  LIST_ENTRY      HeldPaging;    // RetireLock：抢占切点之后已同步执行过的分页包表项（原序），等带 Resubmission 的重提交认领
  ULONG           HeldPagingCount;
  // 等 CSG 请求确认时两次查看之间的 1 ms 间隔用高分辨率定时器（RkgCsgWaitAcks）：KeDelayExecutionThread 的到期时刻
  // 按系统时钟节拍取整，开发板实测每次等待因此多出 0～15 ms。AckTimer 为 NULL（分配失败）时退回 KeDelayExecutionThread。
  // 两者只在 SchedLock 下使用。
  PEX_TIMER       AckTimer;
  KEVENT          AckTick;       // 定时器到期时置位（RkgAckTimerFire）
  LONG            StallKicks;    // SchedLock：累计写了几次全局门铃寄存器（日志第 1 次与每第 64 次打 'I'）
                                 // （0 = 从没换过）。轮转只由"有组等槽"驱动（BindWaiting → MakeRoom），不做独立 tick
                                 // 另要求等槽组已武装满一个时间片（RKG_GROUP.WaitSince）、受害者连续在槽满一个时间片
  // ---- 未绑槽作业的看护（槽调度）：作业进了不在槽上的组时布置一次性定时器，到期的 DPC 不拿锁，只看下面的发布值；
  // 仍有组等绑槽且等满 RKG_BIND_WATCH_MS 就写一行、叫醒调度线程，并再布置一次（判定见 hwq_calc.c 的 RkgBindWatchPlan）。
  // 这样绑槽不依赖下一次提交或中断；调度线程本身停住时，这一行写出它停在哪一步、停了多久。
  KTIMER          BindWatch;
  KDPC            BindWatchDpc;      // RkgBindWatchDpc（submit.c）
  volatile LONG   BindWatchArmed;    // 0 = 没布置，1 = 已布置，2 = 已停用（RkgEngineCleanup；之后不再布置）
  volatile LONG   BindWatchGroup;    // 等得最久的未绑槽组的日志编号（0 = 没有）
  volatile LONG64 BindWatchSince;    // 它开始等绑槽的时刻（GpuNow100ns；0 = 没有组在等）。只在 SchedLock 下写
  volatile LONG64 BindWatchLogged;   // 已经写过行的那一次等待的起点（同一次等待只写一行）
  volatile LONG64 SchedWokeAt;       // 调度线程最近一次从等待返回的时刻（GpuNow100ns）
  volatile LONG   SchedWokeWhy;      // 那一次取到的唤醒原因位（RKG_WAKE_*；0 = 等待超时醒来）
  volatile LONG   SchedPhase;        // 调度线程正在做的步骤（RKG_SCHED_PHASE_*，只进日志）
  volatile LONG64 SchedPhaseAt;      // 进入这一步的时刻（GpuNow100ns）
  RKG_PF_DUMP_REQ PfDump[RKG_PF_DUMP_MAX];   // SchedLock：挂着的命令流转储请求（见 RKG_PF_DUMP_REQ）
  // ---- 提交前快照（见 RKG_PF_PRE） ----
  ULONG           PfPreRead;     // Parameters\PfPreRead（DWORD，缺省 0 = 关；非 0 = 开）。StartDevice 读一次
  KSPIN_LOCK      PfPreLock;     // 只保护 PfPreSeq 与 PfPre；与引擎的其它锁一起在 engine.c 初始化
  ULONG64         PfPreSeq;      // PfPreLock：写入次序
  RKG_PF_PRE      PfPre[RKG_PF_PRE_SLOTS];   // PfPreLock
  // ---- 新映射页的 CPU 缓存清理（诊断开关，paging.c 的 RkgPgCohFlush） ----
  ULONG           CohFlushOnMap; // Parameters\CohFlushOnMap（DWORD，缺省 0 = 关；非 0 = 开）。StartDevice 读一次
  // ---- 页错误的现场扫描、诊断的次数上限与内核缓冲的初始化方式（都在 StartDevice 读一次，改后要重启 GPU 设备） ----
  ULONG           FlushIdMode;   // Parameters\FlushIdMode（DWORD，缺省 JS_FLUSH_ID_SUBMIT）：用户态给的刷新号是 0 时怎样取号，
                                 //   JS_FLUSH_ID_*（jobseq.h）；见 submit.c 的 RkgFlushIdSampleLocked
  ULONG           JobFlushOp;    // Parameters\JobFlushOp（DWORD，缺省 JS_FLUSH_OP_FULL）：作业序言里 FLUSH_CACHE2 的做法，
                                 //   JS_FLUSH_OP_*；非缺省值只供上板实验
  ULONG           JobFlushStress; // Parameters\JobFlushStress（DWORD，缺省 0 = 关；1..JS_FLUSH_REPEAT_MAX）：上板实验，同组的
                                 //   子队列 0 有未完成作业时，其它子队列的作业序言连发这么多次无条件刷新（submit.c 的 RkgQueuePushLocked）
  volatile LONG   JobFlushStressHits;   // 上一项生效的作业数（日志的序号）
  ULONG           CrossGroupOrder; // Parameters\CrossGroupOrder（DWORD，缺省 0 = 关；非 0 归一为 1）：上板诊断，WDDM 作业等退役表里
                                 //   提交号更小、属于别的组的项都完成之后才写环（hwq.h 的 RkgOrderGateStep，submit.c 的
                                 //   RkgOrderGateHoldsLocked）
  volatile LONG   OrderHolds;    // 上一项留下过的作业数（每个作业只计第一次）
  volatile LONG   OrderReleases; // 其中已放行写环的作业数
  volatile LONG64 OrderWait100ns;   // 放行的作业累计等了多久（100 ns）
  volatile LONG64 OrderWaitMax100ns; // 单个作业等得最久的一次（100 ns；SchedLock 下写）
  ULONG           JobFlushCleanMask; // Parameters\JobFlushCleanMask（DWORD，缺省 JS_FLUSH_CLEAN_MASK_DEFAULT = 0x50002）：低位第 n 位为 1 时
                                 //   子队列 n 的作业序言不失效其它缓存（JobFlushOp 为 FULL 时改用 JS_FLUSH_OP_NO_OTHER，L2 与 LSC
                                 //   照样清理并失效，jobseq.h 的 JsFlushOpForQueue）；高位 [23:16] 位 16 + n 为 1 时按 FULL 失效其它缓存的
                                 //   非片元子队列 n 先等此前入队的 CS 1 片元作业完成（JsFlushWaitFragForQueue）；0 = 各子队列都照 JobFlushOp
  volatile LONG   FlushIdReserved;      // 读到的 LATEST_FLUSH 带 JS_FLUSH_ID_RESERVED_MASK 的位、没有当刷新号用的次数
  ULONG           PfSceneSeq;    // Parameters\PfSceneSeq（DWORD，缺省 0 = 关）：上板取证，子队列 1 的第 PfSceneSeq 个作业写环之前
                                 //   写一组与页错误现场同形的行（group.c 的 RkgGroupSceneAtPushLocked）
  volatile LONG   PfSceneSeqDone;       // 上一项已经写过的组数
  ULONG           PfScan;        // Parameters\PfScan（DWORD，缺省 0 = 关；非 0 = 开）：页错误时写 pfscan 行（vm.c）
  ULONG           PfFirst;       // Parameters\PfFirst（DWORD，缺省 0）：0 = 每次设备启动归属行写前 RKG_PF_HIST_FIRST 次、
                                 //   命令流转储与现场扫描各做前 RKG_PF_DUMP_MAX 次、PfScan 关时的堆行写前
                                 //   RKG_PF_HEAP_FIRST 次；非 0 = 四项都取这个值（至多 RKG_PF_FIRST_MAX）
  ULONG           KboInit;       // Parameters\KboInit（DWORD，缺省 RKG_KBO_INIT_FLUSH）：内核缓冲建成后的初始化方式（gem.c、heap.c）
  ULONG           HeapCtxShare;  // Parameters\HeapCtxShare（DWORD，缺省 RKG_HEAP_CTX_SHARE_NONE）：heap context 页表项的共享属性（heap.c）
  // ---- 增量渲染页错误的探针（StartDevice 读一次，读不到或 0 是 0，其余归一为 1；只供上板取证） ----
  ULONG           PfHeapAll;     // Parameters\PfHeapAll（DWORD，缺省 0 = 关）：页错误的堆行每个堆写到 RKG_HEAP_PF_CHUNKS_ALL 块、
                                 //   pfdump 写 Polygon List 所在块的头尾各 256 字节、带硬件队列的组按 CS 3/4 认角色（pfscene.h）
  ULONG           PushTrace;     // Parameters\PushTrace（DWORD，缺省 0 = 关）：每个写环的作业记进 PushRing，页错误时写 pushtrace 行，
                                 //   vm fault 行尾加 GPU 时间戳（submit.c 的 RkgPushTraceNote / RkgPushTraceLog，vm.c）
  RKG_PFS_PUSH_RING PushRing;    // SchedLock：推入记录环（PushTrace = 0 时一条都不写）
  volatile LONG   PushTraceLogged; // 已写过 pushtrace 的页错误次数（每次设备启动至多 RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX)）
};

// Parameters\HeapCtxShare 的取值。表外的值按缺省处理。建 heap 池时读，已建的池不变。
#define RKG_HEAP_CTX_SHARE_NONE   0u   // 缺省：不共享，照 kbase（heap context 的分配不带 BASE_MEM_COHERENT_LOCAL）
#define RKG_HEAP_CTX_SHARE_INNER  1u   // 上板对照：内部共享，照 panthor（与 chunk 和其余缓存映射相同）

// Parameters\KboInit 的取值。表外的值按缺省处理。
#define RKG_KBO_INIT_NONE     0u   // 只靠系统在分配时的清零，之后不做 CPU 缓存维护；分块堆的块头不另写零
#define RKG_KBO_INIT_FLUSH    1u   // 缺省：系统清零之后对后备页做一次 CPU 缓存维护；分块堆的块头显式写零
#define RKG_KBO_INIT_POISON   2u   // 上板实验：同 1，另把分块堆每个新块的块头之后填成哨兵值（pfscene.h 的 RkgPfsHeapPoison）

// 页错误诊断的次数上限（每次设备启动计一轮）。
#define RKG_PF_HIST_FIRST     16u     // 归属行（vm.c 的 RkgVmFaultHistLog）缺省写前这么多次
#define RKG_PF_HEAP_FIRST     4u      // PfScan 关时的堆行（vm.c 的 RkgVmPfHeapLog）缺省写前这么多次，取值的理由见 vm.c
#define RKG_PF_FIRST_MAX      1024u   // Parameters\PfFirst 的上限

// 四项诊断各自的次数上限：Dflt 是 Parameters\PfFirst 为 0 时的取值。
FORCEINLINE ULONG
RkgPfFirstLimit (_In_ PRKG_ENGINE Eng, _In_ ULONG Dflt)
{
  return (Eng->PfFirst == 0) ? Dflt : ((Eng->PfFirst > RKG_PF_FIRST_MAX) ? RKG_PF_FIRST_MAX : Eng->PfFirst);
}

// 调度线程的步骤（RKG_ENGINE.SchedPhase），未绑槽看护的日志行写出线程停在哪一步。
#define RKG_SCHED_PHASE_WAIT      0u   // 等唤醒或超时
#define RKG_SCHED_PHASE_ROUND     1u   // 取事件、页错误与抢占摘包
#define RKG_SCHED_PHASE_LOCKED    2u   // 等 HwGate / SchedLock，或持锁处理事件、绑槽与推入
#define RKG_SCHED_PHASE_SYSTEM    3u   // 无组队列的提交与退役上报
#define RKG_SCHED_PHASE_HOUSEKEEP 4u   // tiler OOM、组释放、看门狗、孤儿检查与计数行
#define RKG_SCHED_PHASE_LOG       5u   // 轮末的日志落盘

// 引擎上下文是 adapter 的成员（GPU_DEVICE.Eng）；RkgEng 只取这个成员
FORCEINLINE PRKG_ENGINE
RkgEng (PGPU_DEVICE Dev)
{
  return Dev->Eng;
}

// 64 位计数器（GPU_TIMESTAMP 一类）：先读高、再读低、再读高，两次高位不等就重来 [参考: panthor_device.h gpu_read64_counter()]。
// engine.c（DEVICE_INFO 的时间戳、CalibrateGpuClock）、submit.c 的推入记录与 vm.c 的 vm fault 行共用；调用者保证硬件可用。
FORCEINLINE ULONG64
RkgReadCounter64 (PGPU_DEVICE Dev, ULONG Off)
{
  ULONG Lo, Hi1, Hi2;

  do {
    Hi1 = GpuRd(Dev, Off + 4);
    Lo = GpuRd(Dev, Off);
    Hi2 = GpuRd(Dev, Off + 4);
  } while (Hi1 != Hi2);
  return Lo | ((ULONG64)Hi2 << 32);
}

// L2 HwGate（ERESOURCE 要求临界区）
FORCEINLINE VOID
RkgHwGateShared (PRKG_ENGINE Eng)
{
  KeEnterCriticalRegion();
  (VOID)ExAcquireResourceSharedLite(&Eng->HwGate, TRUE);
}

FORCEINLINE VOID
RkgHwGateExclusive (PRKG_ENGINE Eng)
{
  KeEnterCriticalRegion();
  (VOID)ExAcquireResourceExclusiveLite(&Eng->HwGate, TRUE);
}

FORCEINLINE VOID
RkgHwGateRelease (PRKG_ENGINE Eng)
{
  ExReleaseResourceLite(&Eng->HwGate);
  KeLeaveCriticalRegion();
}

// HwGate 的持锁断言（写法同 rk3588gpu.h 的 RkgLockAssertHeld）：Held = 共享或独占都算，Exclusive = 必须独占
#ifdef GPUWIN_HOST_KSHIM
#define RkgHwGateAssertHeld(E)       kshim_lock_assert_held(&(E)->HwGate, FALSE, __FUNCTION__, "&" #E "->HwGate")
#define RkgHwGateAssertExclusive(E)  kshim_lock_assert_held(&(E)->HwGate, TRUE, __FUNCTION__, "&" #E "->HwGate")
#else
#define RkgHwGateAssertHeld(E)       NT_ASSERT(ExIsResourceAcquiredSharedLite(&(E)->HwGate) != 0)
#define RkgHwGateAssertExclusive(E)  NT_ASSERT(ExIsResourceAcquiredExclusiveLite(&(E)->HwGate))
#endif

// ---- 一个第 1 段请求（escape.c 建在栈上，交给处理函数；带 Escape 上下文） ----------------
typedef struct _RKG_REQ {
  PGPU_DEVICE     Dev;
  PRKG_ENGINE     Eng;
  ULONG           Code;         // 旧 IOCTL 码（= Escape 码数值；留作诊断对账）
  ULONG           Flags;         // 码表属性 RKGPU_ESCF_*（rk3588gpu_wddm.h）
  UREQ            U;             // 信封与嵌套数据（ureq.h）
  ULONG           EscapeCode;    // Escape 码（rkgpu_esc_hdr.code）
  PRKG_DEVICE     Device;        // 分发层用 RkgDeviceLookup 认出的设备（没带 hDevice 或认不出为 NULL；渲染级与管理级码
                                 // 到处理函数时一定非 NULL）。qai.c 的调用不填
  D3DDDI_ESCAPEFLAGS EscFlags;   // DXGKARG_ESCAPE.Flags 原值（0xE03 按其中的 NoAdapterSynchronization 判能不能读寄存器）
  BOOLEAN         IsAdmin;       // 创建设备的进程的管理员位（CreateDevice 缓存）；管理级码的现场复核已在分发层做过
  BOOLEAN         CallerIsVm;    // 调用方是不是虚拟机进程（分发层按 RkgPvEscCallerIsVm 算一次交进来，处理函数不再另判）
  PVOID           Buffer;        // Escape 缓冲（dxgkrnl 复制好的内核块，in/out 同一块）
  ULONG           Size;          // 缓冲字节数（= PrivateDriverDataSize）
  const VOID     *In;            // 非 INPLACE 码：分发层拷到栈上的入参副本（不与出参重叠）；INPLACE 码与无入参的码为 NULL
  ULONG           InSize;        // 入参副本的字节数（= 码表的入参字节数）
  BOOLEAN         Refused;       // 处理函数已经写过拒绝原因（escape.c 的 RkgEscReqRefuse 置位）：分发层不再补写原因行
} RKG_REQ, *PRKG_REQ;

// =====================================================================================================================
// 3. 第 1 段的四个处理函数（都在 engine.c）：PANTHOR_DEV_QUERY、VERSION、DEVICE_INFO、ENGINE_CTL。Args 指向请求里的
//    顶层参数结构（就地读写），返回值写进信封 status（RKGPU_ST_* 对应的 STATUS_*）。调用方：escape.c 的 Escape 码表
//    （RKGPU_ESC_PANTHOR_DEV_QUERY、VERSION、DEVICE_INFO、ENGINE_CTL）与 qai.c 的 UMDRIVERPRIVATE（只调 VERSION、DEVICE_INFO，Req 只填 Dev、Eng）。经 escape.c 调用之前，
//    分发层已按码表核过信封与尺寸、调用者权限；码表带 ENGINE 属性的码另持 Eng->Rundown 且引擎 READY。全部 PASSIVE、
//    调用者线程。ENGINE 属性的处理函数不得拿 Dev->CtlLock（引擎停止持 CtlLock 等 Eng->Rundown 归零）。
// =====================================================================================================================

_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgIo_PANTHOR_DEV_QUERY(_Inout_ PRKG_REQ Req, _Inout_ struct rkgpu_panthor_dev_query *Args);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgIo_VERSION(_Inout_ PRKG_REQ Req, _Inout_ struct rkgpu_version *Args);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgIo_DEVICE_INFO(_Inout_ PRKG_REQ Req, _Inout_ struct rkgpu_device_info *Args);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgIo_ENGINE_CTL(_Inout_ PRKG_REQ Req, _Inout_ struct rkgpu_engine_ctl *Args);

// =====================================================================================================================
// 4. 跨模块原型（"实现"列出的步骤之前只有桩或没有函数体；没有函数体的原型不能被调用）
// =====================================================================================================================

// ---- escape.c（第 1 段分发逻辑的继承者，文件生命周期归 Create/DestroyDevice） -------------------------------------------

// ---- engine.c（第 1 段实现；不依赖 WDF） -----------------------------------------------------------------------------
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgEngineInit(_In_ PGPU_DEVICE Dev);          // AddDevice：分配 Dev->Eng、锁、事件、参数缺省值
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgEngineCleanup(_In_ PGPU_DEVICE Dev);           // RemoveDevice：最后处理停线程/定时器、放 ERESOURCE、释放 Dev->Eng
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgEngineApplyParams(_In_ PRKG_ENGINE Eng, _In_opt_ HANDLE ParamsKey); // StartDevice
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgEngineStart(_In_ PGPU_DEVICE Dev);         // 持 CtlLock：ENGINE START（StartDevice/D0 bringup 末步）
// QAI UMDRIVERPRIVATE 的 DEV_QUERY：Out == NULL 仅返回 *Size；否则拷 min(OutSize, 结构大小)。引擎须 READY（持 Rundown）
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgEngineQueryInfo(_In_ PRKG_ENGINE Eng, _In_ ULONG QueryType,
                                                           _Out_writes_bytes_opt_(OutSize) PVOID Out, _In_ ULONG OutSize,
                                                           _Out_ PULONG Size);
// CalibrateGpuClock（≤ DISPATCH）：持 Dev->HwRundown（第 0 段 DPC 同款）读 GPU_TIMESTAMP；GPU 不可访问 → STATUS_DEVICE_NOT_READY
_IRQL_requires_max_(DISPATCH_LEVEL) NTSTATUS RkgEngineReadTimestamp(_In_ PRKG_ENGINE Eng, _Out_ PULONG64 GpuTicks);
// ColdLost = 1 表示这次强停是可恢复的冷路径（电源循环测试的冷分支），旧组全部置冷丢失标志，之后的提交仅报冷丢失故障；
// 0 表示 D3 / 关机 / 停设备 / 移除设备，不置冷丢失标志。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgEngineForceStop(_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why, _In_ BOOLEAN ColdLost);  // 持 CtlLock：拆除前强停（非 OFF 时）
BOOLEAN RkgEngineIsOff(_In_ PGPU_DEVICE Dev);                                       // 持 CtlLock 读：escape.c 拦截第 0 段操作用
// 状态是 READY 但 rundown 已收掉时的拒绝原因（三个入口共用一行日志，仅写第一次）
VOID RkgEngineRundownRefused(_In_ PRKG_ENGINE Eng, _In_z_ PCSTR Who);
_IRQL_requires_max_(PASSIVE_LEVEL) NTSTATUS RkgEngineMapIfaces(_In_ PRKG_ENGINE Eng); // 由共享段控制区算 Slots[].In/Out/CsIn/CsOut（START、复位⑥）
_IRQL_requires_max_(DISPATCH_LEVEL) BOOLEAN RkgEngineOnIrq(_In_ PGPU_DEVICE Dev, _In_ ULONG Index, _In_ ULONG Bits); // DPC 转发钩子
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgEngineWake(_In_ PRKG_ENGINE Eng, _In_ ULONG Reasons);
_IRQL_requires_max_(DISPATCH_LEVEL) ULONG RkgEngineTakeEvents(_In_ PRKG_ENGINE Eng, _Out_ PULONG JobBits, _Out_ PULONG MmuBits);

// ---- gem.c（表页缓存与内核 BO） --------------------------------------------------------------------------------------
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGemEngineCleanup(_In_ PRKG_ENGINE Eng);        // 设备删除：表页缓存、MCU 窗口分配器
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgBoCreate(_In_ PRKG_ENGINE Eng, _In_ ULONG64 Size, _In_ ULONG Flags, _In_ BOOLEAN Kernel,
                                                    _Outptr_ RKG_BO **Out);
VOID RkgBoGet(_In_ RKG_BO *Bo);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgBoPut(_In_ RKG_BO *Bo);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgKboCreate(_In_ PRKG_ENGINE Eng, _In_opt_ RKG_VM *Vm, _In_ ULONG Size, _In_ ULONG Flags,
                                                     _Outptr_ RKG_KBO **Out);       // Vm = NULL → MCU 内核窗口
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgKboDestroy(_In_ RKG_KBO *Kbo);
// 表页缓存的取还页入口（RkgTablePageAlloc、RkgTablePageFree、RkgTablePageAllocBelow4G）在宿主窄头里，视频文件只包含它
#include "host_tblpage.h"

// ---- vm.c（AS 的激活与回收、内核对象映射、页错误与 TLB 失效） ----------
VOID RkgVmGet(_In_ RKG_VM *Vm);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmPut(_In_ RKG_VM *Vm);
// panthor_vm_active：组上槽时，分配或复用 AS（无 → EBUSY）。用 Vm->RootPa 写 TRANSTAB，RootPa == 0 → STATUS_DEVICE_NOT_READY 不激活。
// Vm->RootPa 为 0（SetRootPageTable 从未被调用）时改用所属进程 lvl-3 UPDATE 观察到的 RootPaSeen；两者都 0 才返回 NOT_READY
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgVmActive(_In_ RKG_VM *Vm);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmIdle(_In_ RKG_VM *Vm);                        // panthor_vm_idle：组下槽时，进 LRU
// 这个 VM 现在能不能拿到 AS（ActiveCnt > 0 / 还占着 AS / LRU 里有可回收 / 有空 AS）——调度线程腾槽前过门用，只读
// 软件簿记、不读写寄存器（内部持 AsLock，可在 SchedLock 之内调，锁序不变）
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgVmAsAvailable(_In_ RKG_VM *Vm);
// VM_GET_STATE 的 WDDM Escape 入口——Vm 由调用方（escape.c）按 hDevice → hKmdProcess 取好并在调用
// 期间持引用
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgVmEscGetState(_In_ RKG_VM *Vm,
                                                          _Inout_ struct rkgpu_panthor_vm_get_state *Args);
// VA 从 Vm 所属进程的预留区分、PTE 写进 KMD 叶表；Vm = NULL → MCU 内核窗口（AS0，原样）
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgVmMapKernel(_In_ PRKG_ENGINE Eng, _In_opt_ RKG_VM *Vm, _In_ RKG_BO *Bo, _In_ ULONG Flags,
                                                       _Out_ PULONG64 GpuVa);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmUnmapKernel(_In_ PRKG_ENGINE Eng, _In_opt_ RKG_VM *Vm, _In_ ULONG64 GpuVa, _In_ ULONG64 Size);
// paging.c 调：CreateProcess 建本进程 VM（Ref = 1 归进程）
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgVmCreateForProcess(_In_ PRKG_ENGINE Eng, _In_ PRKG_PROCESS Process, _Outptr_ RKG_VM **Out);
// ddi.c 的 RkgDxgkDestroyProcess 调：置 Destroyed → 放 AS（无组在槽时）→ heap 池 → 放进程持有的引用（可能是最后一个）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmProcessDestroy(_In_ RKG_VM *Vm);
// paging.c 的 SetRootPageTable 调：持 AsLock 记 RootPa/RootNumEntries；该 VM 已占 AS → HwGate 共享 +
// AsLock 下 RkgAsEnable（TRANSTAB + UPDATE）。*AsUpdated = 是否发了 UPDATE
// FromDdi = TRUE（SetRootPageTable）记下并置 RootFromDdi；FALSE（paging.c 执行 lvl-3 UPDATE 时观察到的根表）
// 仅在还没有 DDI 值时记录（不覆盖 DDI 值，不一致记 'W'）。两种来源在已占 AS 时都走 TRANSTAB + UPDATE
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmSetRoot(_In_ RKG_VM *Vm, _In_ ULONG64 RootPa, _In_ ULONG NumEntries, _In_ BOOLEAN FromDdi,
                                                 _Out_ PBOOLEAN AsUpdated);
// paging.c 调：写完页表后让该 VM 的 TLB 失效。Vm 占着硬件上活的 AS 且可写硬件 → LOCK/UNLOCK（含清缓存），*Flushed = TRUE、
// 返回 AS 命令结果；不占 AS，或 GPU 已停（复位已清 AS 寄存器）→ *Flushed = FALSE、返回 SUCCESS；GPU 可能仍在运行而不能写硬件 →
// *Flushed = TRUE、返回 RKG_ST_VM_TLB_STALE。*Flushed 为真而不成功 = TLB 没有失效，分页包要压到复位之后。
// 调用者可持 PagingLock（L1.5），不得持 HwGate 之后的锁。
#define RKG_ST_VM_TLB_STALE  STATUS_DEVICE_NOT_READY
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgVmFlushRange(_In_ RKG_VM *Vm, _In_ ULONG64 Va, _In_ ULONG64 Size, _Out_ PBOOLEAN Flushed);
// paging.c 调：叶级 UPDATE_PAGE_TABLE 执行之后在该 VM 的映射变更表（pfscene.h 的 RKG_PFS_HIST，256 条环形）记一条：
// [Va, Va + Size)、Map（第一项有效）、分配序号，时刻与节点 0 最后完成的 fence 在这里取。只持该表的自旋锁，不取别的锁；
// 调用方可持 PagingLock。不写日志（表只在页错误时读出）。≤ DISPATCH。
VOID RkgVmMapHistNote(_In_ RKG_VM *Vm, _In_ ULONG64 Va, _In_ ULONG64 Size, _In_ BOOLEAN Map, _In_ ULONG AllocSeq);
// panthor_mmu_as_enable：开该 AS 故障中断位 → TRANSTAB/MEMATTR/TRANSCFG → UPDATE。持 AsLock、
// 调用者持 HwGate 且硬件可用
NTSTATUS RkgAsEnable(_In_ PRKG_ENGINE Eng, _In_ ULONG As, _In_ ULONG64 Transtab);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgFlushCaches(_In_ PRKG_ENGINE Eng);          // FlushLock：L2/LSC clean+inv、其他 inv，100 ms
// TRUE = 引擎停止（关 AS）；FALSE = 复位⑤（只改账）。收回之后放延迟链上的内核映射（硬件没有确认停下时留到下一次；
// 引擎停止时 AS0 仍启用，MCU 窗口的项留到复位或引擎对象释放）。调用者持 HwGate 独占
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmReleaseAllAs(_In_ PRKG_ENGINE Eng, _In_ BOOLEAN TouchHw);
// 引擎对象释放前放延迟链上剩下的映射（固件已停、AS0 已关时；BROKEN 不放）。不持锁调
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmKmapDrainIdle(_In_ PRKG_ENGINE Eng);
// 引擎挂起时（panthor_mmu_suspend / panthor_mmu_resume）关掉并解绑全部用户 AS 槽，
// VM 对象、根表与 BO 全部保留（Vm->AsId 置 -1，RkgVmActive 在已挂起状态下拒）。恢复时只清 AS 槽分配的软件账。
// 两者都持 AsLock；挂起访问 AS 寄存器，调用者持 HwGate 独占、硬件可用。挂起回解绑的槽数。
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgVmSuspendAllAs(_In_ PRKG_ENGINE Eng);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmResumeAllAs(_In_ PRKG_ENGINE Eng);
// 只读走 GPU 页表（与 Escape 0xE02 PT_WALK 共用：escape.c 的 RkgEscPtWalk 与 vid_reset.c 的视频页错误读回都调它）：从 RootPa 起
//   按物理地址逐级读 Va 的 8 字节描述符，四级（根、1 GiB、2 MiB、叶）。表描述符继续往下，无效或块描述符停；叶有效时置
//   MAPPED、OutPa 是叶描述符的物理地址加页内偏移。某一级的地址不在 Windows 管的物理内存里或读失败时置 READ_FAIL 并停。
//   Ram 是 MmGetPhysicalMemoryRanges 的表，为 NULL 时自己取并释放。只读、不改任何表。PASSIVE。视频页错误的读回诊断用它
//   取同一地址在 GPU 页表里的物理地址。
#define RKG_GPU_WALK_LEVELS     4u
#define RKG_GPU_WALK_MAPPED     0x1u   // 走到叶并且叶有效
#define RKG_GPU_WALK_READ_FAIL  0x2u   // 有一级没有读到（物理内存表取不到、地址不在内存里或复制失败）
typedef struct _RKG_GPU_WALK {
  ULONG64 TablePa[RKG_GPU_WALK_LEVELS];   // 每一级读的那张表的物理地址
  ULONG64 Desc[RKG_GPU_WALK_LEVELS];      // 每一级读到的描述符（没有走到的级为 0）
  ULONG64 OutPa;                          // MAPPED 时的物理地址
  ULONG   Levels;                         // 读到的级数（0～4）
  ULONG   Flags;                          // RKG_GPU_WALK_*
} RKG_GPU_WALK;
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgVmWalkGpuVa(_In_opt_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 RootPa, _In_ ULONG64 Va,
                                                   _Out_ RKG_GPU_WALK *W);

// ---- paging.c（RKG_PROCESS 的释放与只读查询；DDI 本体的原型在 wddmif.h） --------------------
// vm.c 的 VM 最后一个引用调：放 RKG_RESV_LEAVES（128）张 KMD 叶表（表页缓存）、区内 VA 分配器与 RKG_PROCESS 本体（后两步）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgProcessRelease(_In_ PRKG_PROCESS Process);
// hKmdProcess（= RKG_DEVICE.hKmdProcess）的预留区上级项是否已全部改写为 KMD 叶表描述符（④ 置、⑤ 清）。
// 不认识的句柄 / 无预留 / 叶表缺 → FALSE。绑槽前查（否则固件首次取环可能页错误）。无锁（原子量快照），任意 IRQL
BOOLEAN RkgProcessResvLinked(_In_opt_ HANDLE hKmdProcess);
// hKmdProcess 的根表（没有 SetRootPageTable 时用根级 UPDATE 观察值，
// RKG_PTQ_F_ROOT_OBSERVED）、AS 快照与预留区快照；Va 落在预留区时另给该段 KMD 叶表 PA 与叶描述符原值。只读、不拿锁、
// 不访问 VidMm 的表（根表及以下各级要按物理地址读，归调用者）。不认识的句柄 → STATUS_INVALID_HANDLE。
// 调用者保证进程在调用期间不被 DestroyProcess（Escape 在持有 hDevice 的进程上下文里，满足）。PASSIVE
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgProcessQueryPt(_In_opt_ HANDLE hKmdProcess, _In_ ULONG64 Va, _Out_ RKG_PT_QUERY *Out);
// ddi.c：设备句柄 → 本适配器的 RKG_DEVICE。hDevice 是 CreateDevice 交回 dxgkrnl 的驱动句柄，dxgkrnl 在 DDI 入参里原样
// 交回；只在 Dev->DevList 里按指针比对，不解引用调用方给的值，认不出返回 NULL。不加引用：调用者在以这个 hDevice 发来
// 的 DDI 里用，dxgkrnl 在设备的 DDI 进行期间不调 DestroyDevice [推断]。≤ DISPATCH（取 DevListLock）。
// Escape 的管理员位直接读认出的设备上缓存的 RKG_DEVICE.IsAdmin；管理级码另在现场复核调用线程的有效令牌
// （RkgCallerThreadIsElevatedAdmin），判定次序见 escape_calc.h 的 RkgEscAdmit。
PRKG_DEVICE RkgDeviceLookup(_In_opt_ PGPU_DEVICE Dev, _In_opt_ HANDLE hDevice);
// hKmdProcess / hProcess（= RKG_DEVICE.hKmdProcess，本驱动 CreateProcess 交回的 RKG_PROCESS*）→ 进程对象；不是本驱动的
// 对象，或已 DestroyProcess（magic 不是 RKG_PROCESS_MAGIC）→ NULL。只核 magic，不加引用：调用者在持有该进程设备的 DDI
// 里用（CreateContext），要长期持有的拿 P->Vm 的引用（RkgVmGet）。任意 IRQL。
// 定义放在头里：paging.c 以外有 6 个驱动文件调它，其中 cpuev.c、vdec.c 调 paging.c 只为这一个函数；定义放在 paging.c
// 会让只查句柄的文件依赖分页引擎，把 cpuev.c 拉进调用大环。只读 Magic，不要在这里调任何 .c 里的函数。
static __inline PRKG_PROCESS
RkgProcessFromHandle (_In_opt_ HANDLE hKmdProcess)
{
  PRKG_PROCESS P = (PRKG_PROCESS)hKmdProcess;

  return (P != NULL && P->Magic == RKG_PROCESS_MAGIC) ? P : NULL;
}
// 虚拟机数据（vm-data）：由来宾进程对象取所属虚拟机的记录。经 P->VmWorker 读工作者进程对象（来宾对象持它的引用，
// 内存恒有效）：不是来宾进程、没有登记到工作者对象、工作者对象没有记录都返回 FALSE（判不出）。工作者进程已销毁时
// 记录仍可读（记录收下之后不变）。GUID 与安全位写 *Guid / *Secure。判定组合见 vmpolicy.h 的 RkgPvVmResolve。
// 调用者保证 Process 在调用期间不被释放（持有它所属设备的 DDI，或持它 VM 的引用）。任意 IRQL（只读内存）。
BOOLEAN RkgProcessVmRecord(_In_opt_ PRKG_PROCESS Process, _Out_ GUID *Guid, _Out_ ULONG *Secure);
// 虚拟机数据（vm-data）：工作者进程读自己对象上的记录（RkgProcessVmRecord 只认来宾，工作者对象它判不出）。
// 本对象没有 SetVirtualMachineData 写下的记录时返回 FALSE。调用期间 Process 有效的约定与上一个函数相同。任意 IRQL。
BOOLEAN RkgProcessVmOwnRecord(_In_opt_ PRKG_PROCESS Process, _Out_ GUID *Guid, _Out_ ULONG *Secure);
// 故障归属：肇事进程对象 → 归属快照（render.h 的 RKG_VM_ATTR，值拷贝）。宿主进程
// Attr = 0；虚拟机进程经 RkgProcessVmRecord 判：判出 Attr = 2 并拷 GUID 与来宾进程名，判不出 Attr = 1（vm unknown）。
// Worker 非 NULL 时回工作者进程对象（调用方只给它的 VmFaults / VmTimeouts 自增；指针由肇事来宾对象的登记引用保活，
// 调用方持肇事进程 VM 的引用期间有效，不得另存）。
// 分类纯函数是 vmpolicy.h 的 RkgPvFaultAttr。只读内存、不拿锁，PASSIVE_LEVEL（调用处都在 KMUTEX 锁内或锁外线程）。
VOID RkgProcessVmAttr(_In_opt_ PRKG_PROCESS Process, _Out_ RKG_VM_ATTR *Attr, _Out_opt_ PRKG_PROCESS *Worker);
// 归属快照 → 日志行的归属后缀（vmpolicy.h 的 RkgPvAttrText 生成）：宿主进程空串，判不出 ", vm unknown"，有记录
// ", vm <GUID> (<名字>)"，CountWord 非 NULL 时再接 " <CountWord> <Attr->Count>"。Buf 给 RKG_PV_ATTR_TEXT_MAX 字节，
// 返回 Buf，调用方以一个 %s 写进日志行。任意 IRQL。
PCSTR RkgProcessVmAttrFormat(_In_ const RKG_VM_ATTR *Attr, _In_opt_ PCSTR CountWord, _Out_writes_z_(Cb) PCHAR Buf, _In_ ULONG Cb);
// 进程对象里的进程名 → 日志的 %wZ（没有进程对象或没名字时 "(none)"）。UNICODE_STRING 指进进程对象，调用方持有该
// 进程期间有效。日志的 %wZ 要求 PASSIVE_LEVEL。
VOID RkgProcessVmName(_In_opt_ PRKG_PROCESS P, _Out_ PUNICODE_STRING Name);
// 虚拟机退出清理（fault-cleanup）。Get/Put：进程对象引用（Ref），归零 RkgProcessRelease——VM 持一个，每个登记的来宾
// 进程对象持一个（只在来宾对象最终释放时放，工作者对象因此活到最后一个来宾对象释放之后）。
VOID RkgProcessGet(_In_ PRKG_PROCESS Process);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgProcessPut(_In_ PRKG_PROCESS Process);
// 按进程页表读 GPU 内存（CS 致命错误的命令流转储用）：Open 建走查上下文（失败返回 NULL 与英文原因）；Read 从 Va 起逐页换算
// 物理地址、MmCopyMemory 读，返回读到的字节数（第一页读不到就停，Va 与 Bytes 要 8 字节对齐）；Close 放上下文。不建 CPU 映射。
// 调用者在 Open 到 Close 之间持该进程 VM 的引用。只 PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) PVOID RkgPagingGpuReadOpen(_In_ PRKG_PROCESS Process, _Out_ PCSTR *Why);
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgPagingGpuRead(_In_ PVOID Walk, _In_ ULONG64 Va, _Out_writes_bytes_(Bytes) PVOID Buf,
                                                      _In_ ULONG Bytes);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgPagingGpuReadClose(_In_opt_ PVOID Walk);
// 遍历进程页表的全部有效叶项，把每一页（512 个字）按 GPU VA 递增的次序读出来交给 Cb；至多 MaxPages 页，到上限时置
// *Truncated。返回读过的页数。页错误的现场扫描用（Parameters\PfScan）。Walk 来自 RkgPagingGpuReadOpen。只 PASSIVE。
typedef VOID (*RKG_PG_SCAN_CB)(_In_opt_ PVOID Arg, _In_ ULONG64 Va, _In_reads_(512) const ULONG64 *Words);
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgPagingGpuScan(_In_ PVOID Walk, _In_ ULONG MaxPages, _In_ RKG_PG_SCAN_CB Cb, _In_opt_ PVOID Arg,
                                                      _Out_ PBOOLEAN Truncated);
// 组终止计入所属虚拟机的清理计数（group.c 的杀组路径调，持 SchedLock）。Guest = 组所属进程对象（组持 VM 引用、VM 持
// 进程引用，调用期间有效）；State0 = 组进入终止时的状态；LeftOnSlot = 终止后仍在槽上。分类是 vmpolicy.h 的
// RkgPvVmGroupTermKind；组属于登记过的来宾时按分类给工作者对象的 VmGroupsTerm / VmGroupsLeft 加一。返回分类
// （RKG_PV_GROUP_TERM_*）。只做 Interlocked 加，不取锁；任意 IRQL。
ULONG RkgProcessVmNoteGroupTerm(_In_opt_ PRKG_PROCESS Guest, _In_ ULONG State0, _In_ BOOLEAN LeftOnSlot);

// ---- group.c（组的引用与终止、页错误归属、复位前后的处理） --------------------------------------------------------------------------------------------
// GROUP_GET_STATE 的 WDDM Escape 入口——G 由调用方（escape.c）按 hContext → RKG_CONTEXT.Group 取好并在
// 调用期间持引用
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgGroupEscGetState(_In_ RKG_GROUP *G,
                                                            _Inout_ struct rkgpu_panthor_group_get_state *Args);
VOID RkgGroupGet(_In_ RKG_GROUP *Group);
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgGroupPut(_In_ RKG_GROUP *Group);           // 归零 → Eng->GroupRelease + RKG_WAKE_RELEASE
// ColdLost = 1 时给全部旧组置冷丢失标志（判据见 pwrsave_calc.c 的 RkgPsColdLostMark），释放 SchedLock 后立即推进退役表。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedKillAll(_In_ PRKG_ENGINE Eng, _In_ BOOLEAN ColdLost);   // 引擎停止：所有组 TERMINATE（尽力）、fence 带错完成、槽清空
// 页错误：该 VM 上在槽组 FATAL_FAULT（调用者不持锁）。肇事作业已由 RkgHwqFaultPlanFor 在杀组之前选定并写进 F
// （FenceId、FenceValid），这里只杀组、按 F 写日志。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupKillVm(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm, _In_ const RKG_FAULT_INFO *F);
// 页错误的现场扫描（Parameters\PfScan）：出错的 VM 在槽上的每个组、每条队列的现场各写一行 pfscan #<Nth> cs<k>。只读。
// 调用者持 HwGate 共享且引擎在运行，不持 SchedLock 与 AsLock（本函数取 SchedLock）。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupPfSceneLog(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm, _In_ ULONG Nth, _In_ ULONG As,
                                                       _In_ ULONG64 FaultVa);
// 没有页错误时的对照现场（Parameters\PfSceneSeq）：组 G 在槽上时，对它的每条队列写一行 pfscene ctl #<Nth> cs<k> state，
// 字段与 pfscan #<n> cs<k> state 行相同。只读。调用者持 HwGate 与 SchedLock，硬件可用（RkgSchedHwOk）。
VOID RkgGroupSceneAtPushLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *G, _In_ ULONG Nth, _In_ ULONG Cs, _In_ ULONG64 Seqno);
// 页错误归属之前收一个槽的 CS 事件（group.c）：CS_FAULT 给覆盖取出点的作业标错，CS_FATAL 记 FatalQueues。调用者持
// HwGate（共享）与 SchedLock，硬件可用（RkgSchedHwOk）。与 panthor 在 VM 有未处理故障时先调 sched_process_csg_irq_locked
// 相同 [参考: ref/linux/panthor/panthor_sched.c:2135-2144]。
VOID RkgCsgFaultEventsLocked(_In_ PRKG_ENGINE Eng, _In_ ULONG Slot);
// 页错误的肇事作业（submit.c，SchedLock）：VmId 上在槽 ACTIVE 组的每个队列取一个候选，挑法见 hwq.h 的 RKG_FAULT_CAND。
// HwOk = TRUE 表示调用者持 HwGate 且硬件可用：先收这些槽的 CS 事件（RkgCsgFaultEventsLocked），并读各 CS 的取出点；
// FALSE 时只看已有的 CS_FAULT 标记与未完成表头。Job 只在 SchedLock 下有效。
typedef struct _RKG_FAULT_CULPRIT {
  RKG_JOB        *Job;           // 肇事作业；NULL = 这些组的未完成表都是空的
  RKG_GROUP      *Group;         // Job 所在的组
  ULONG           Rank;          // RKG_FAULT_RANK_*（hwq.h）
  ULONG           Matched;       // 匹配到的组数（槽上、该 VM、ACTIVE）
  ULONG           Cands;         // 候选数（有未完成作业的队列数）
  ULONG64         HwContext;     // 第一个匹配组的运行时硬件上下文句柄（0 = 没有）
} RKG_FAULT_CULPRIT;
VOID RkgSchedFaultCulpritLocked(_In_ PRKG_ENGINE Eng, _In_ ULONG VmId, _In_ BOOLEAN HwOk, _Out_ RKG_FAULT_CULPRIT *Out);
// 预留区脱链（paging.c 的驱逐钩子；调用者不持锁或只持 PagingLock）：该 VM 在槽、没有未完成作业的组挂起离槽，不判出错；
// 有未完成作业的组留在槽上，GPU 真访问预留区时由页错误路径（RkgGroupKillVm）判出错。已发、未确认的 SUSPEND 先等原 ack，
// 上限 100 ms，只等不收。调用方必须在把通向预留区的上级项写成无效之前调用：挂起时固件把 CS 现场写回预留区。
// 三个计数：挂起离槽、因有未完成作业留槽、因其它原因留槽或挂起没有完成
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupVmUnlinked(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm, _Out_ PULONG Suspended,
                                                       _Out_ PULONG KeptBusy, _Out_ PULONG KeptOther);
// 虚拟机退出清理：把该 VM 的全部 WDDM 组终止（在槽与否、有无在途作业都收，不等 GPU 自己
// 做完）。在槽 ACTIVE 组发 TERMINATE 并等 ack（RkgCsgWaitAcks 内约 100 ms 上限），ack 不了留槽等复位；不在槽的
// CREATED/SUSPENDED 组直接终止，待发与未完成作业带错完成。调用者不持锁；终止计数经 RkgGroupKillLocked 落在所属
// 虚拟机的工作者进程对象上。PASSIVE
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupsOfVmTerminate(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedPreReset(_In_ PRKG_ENGINE Eng, _In_ ULONG Reason);   // 复位②③（panthor_sched_pre_reset）
// 测试注入 Parameters\TermAckDrop 的两个文件级量（被丢确认的槽号、已写的注入行数）回到初始值：每次设备启动由 device.c 的
// GpuReadTermAckDropSwitch 调一次，跨适配器与跨开机都不带上一次的状态。正式包里开关缺省 0，没有注入时是空操作。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedResetTermAckDrop(VOID);
// ENGINE_CTL op 5（DEFER_FATAL）的设定入口：推迟调度线程读到的下一个 CS 致命错误，最多 Ms 毫秒，一次性、盖掉旧设定。
// 推迟状态与调度线程的事件收尾同在 group.c，SchedLock 下改（本函数自己取）。engine.c 的 RkgIo_ENGINE_CTL 核过入参范围
// （1..500）与引擎状态后调；返回 STATUS_SUCCESS。PASSIVE。
NTSTATUS RkgSchedDeferFatalArm(_In_ PRKG_ENGINE Eng, _In_ ULONG Ms);
#ifdef GPUWIN_HOST_KSHIM
// 主机单测用：关掉注入的开机后静默期（RKG_TERMACK_ARM_DELAY_MS；0 = 不设静默期，别的值当起点）。生产内核不编入。
VOID RkgHostTermAckDropArmAt(ULONG64 At100ns);
// 主机单测用：崩溃现场定位探针的行数预算按设备启动重来（板上由 RkgSchedResetTermAckDrop 在 StartDevice 时清）。
VOID RkgHostT501SnapReset(VOID);
// 主机单测用（submit.c 的主机导出，test/kshim/test_kmd_sched.c 调）：不启动调度线程，直接走作业超时到期的改判
// （RkgSchedTimeoutExpiryLocked）、端点持有者查找（RkgSchedTimeoutEndpointOwnerLocked）与整趟作业超时检查
// （RkgSchedCheckTimeoutsLocked）。调用条件同这三个 static 函数：SchedLock，硬件可用。
uint32_t RkgHostSchedTimeoutExpiry(PRKG_ENGINE Eng, ULONG Slot, ULONG q, ULONG64 Now, ULONG64 Tmo);
uint32_t RkgHostSchedEndpointOwner(PRKG_ENGINE Eng, ULONG Slot, ULONG64 Now, ULONG64 Tmo, ULONG *Group, ULONG *EpCur,
                                   ULONG *EpHeld);
VOID RkgHostSchedCheckTimeouts(PRKG_ENGINE Eng);
#endif
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedPostReset(_In_ PRKG_ENGINE Eng, _In_ BOOLEAN Failed); // 复位⑦（panthor_sched_post_reset）
// ---- 单引擎复位的受害组快照（engreset.c 的核心填；ResetHwEngine 按它作废硬件上下文） --------------------------------
// Innocent = 1 = 不是主因的受害组（用复位前已置的 Timedout 认主因），作废时置连带位；hHwContext = 建组时系统给的硬件上下文句柄
// （NULL = 旧式上下文，不调回调）。
#define RKG_ER_VICTIM_OUT_CAP 16u   // = engreset.h 的 RKG_ER_MAX_VICTIMS
typedef struct _RKG_ER_VICTIM_OUT {
  ULONG           Group;         // 组的日志编号
  ULONG           Innocent;      // 1 = 旁观者（连带位）
  HANDLE          hHwContext;    // 硬件上下文句柄（NULL = 没有）
} RKG_ER_VICTIM_OUT;

// 单引擎复位的受害组终止。仅对 Victims 表里的组动作：在槽 ACTIVE 的一次全发 TERMINATE、逐槽等 ack，
// 之后逐组收尾（残留事件、CS 槽复位、解绑、带错完成、丢保留项）；不在槽的受害组只置 DEAD 并收尾。
// 调用者持 HwGate 独占与 SchedLock。返回收尾的组数；*AckFailSlot = 不 ack 的槽号（-1 = 全部 ack，非 -1 时调用者返回失败）。
// Vic 非空时把每个收尾的组记进去（ResetHwEngine 事后按它调 DxgkCbInvalidateHwContext），最多 VicCap 个。
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgSchedTerminateVictimsLocked(_In_ PRKG_ENGINE Eng,
                                                                  _In_reads_(VictimCount) const ULONG *Victims,
                                                                  _In_ ULONG VictimCount, _Out_ PLONG AckFailSlot,
                                                                  _Out_writes_opt_(VicCap) RKG_ER_VICTIM_OUT *Vic,
                                                                  _In_ ULONG VicCap);

// ---- 单引擎复位的核心（engreset.c；ResetEngine 与 ResetHwEngine 共用） -----------------------------------------
// engreset.c：单引擎复位的全部步骤（1～11 步），只做节点 0；视频节点在 ddi.c 的 RkgDxgkResetEngine 分走。PASSIVE；自己拿
// HwGate 独占 → SchedLock → RetireLock。开关 EngineReset 关闭、引擎不在 READY、判死、整卡 TDR、PING 超时、受害组
// TERMINATE 不应答、有分页包等情形返回 STATUS_UNSUCCESSFUL（系统改走整卡复位）；不设两次复位之间的最小间隔。LastAborted
// 可空（ResetHwEngine 的入参没有这个出参）；Vic 非空时记下本次收尾的组，*VicCount 是实际数（Vic 为空时也写）。
NTSTATUS RkgEngineResetRun(_In_ PGPU_DEVICE Dev, _In_ ULONG Node, _In_ ULONG Engine, _Out_opt_ PULONG LastAborted,
                           _Out_writes_opt_(VicCap) RKG_ER_VICTIM_OUT *Vic, _In_ ULONG VicCap, _Out_opt_ PULONG VicCount);
// "没有未完成包"的连续计数（见 engreset.h 的 RKG_ER_NOTHING_STREAK_MAX）。收到新作业时清 0：连续计数只统计
// "这期间没有任何新提交、也没有终止过组"的应答。任意 IRQL，只做一次原子交换。
_IRQL_requires_max_(HIGH_LEVEL) VOID RkgErNothingStreakReset(VOID);

// ---- submit.c（调度主循环、抢占请求、退役表的复位清表） ------------------------------------------------------------
KSTART_ROUTINE RkgSchedThreadMain;                       // 上下文 = PRKG_ENGINE；调度主循环
// 抢占请求带代数。DDI 调它替代直接写 PreemptReq 的三步：先记当前 PreemptGen，再记 fence 与请求位。
// 单引擎复位清表会让 PreemptGen 加一，调度线程在取请求、拿锁后、报 DMA_PREEMPTED 前各核对一次。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgSchedPreemptRequest(_In_ PRKG_ENGINE Eng, _In_ UINT FenceId);
// 单引擎复位的清表。RetireLock 下清退役表、把最后完成置为 LastAborted、
// 撤掉等待中与未取走的抢占并让 PreemptGen 加一。不补报 DMA_COMPLETED，不动 HeldPaging（调用者已确认没有分页包）。
// 调用者持 HwGate 独占与 SchedLock；持有 RetireLock 时不得调用。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgRetireEngineReset(_In_ PGPU_DEVICE Dev, _In_ UINT LastAborted);

// ---- heap.c（tiler heap 池的创建、增长与归还；对象布局在 heap.h） -------------------------------------------------------------------------------
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHeapPoolDestroy(_Inout_ RKG_VM *Vm);           // 幂等：Vm->HeapPool 置 NULL（VM_DESTROY、文件清理④）
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgVmGetHeapPool(_In_ RKG_VM *Vm, _In_ BOOLEAN Create, _Outptr_ RKG_HEAP_POOL **Out); // panthor_vm_get_heap_pool
// TILER_HEAP_CREATE/DESTROY 的 WDDM Escape 入口——Vm 由调用方（escape.c）按 hDevice → hKmdProcess 取好
// 并在调用期间持引用
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgHeapEscCreate(_In_ RKG_VM *Vm,
                                                         _Inout_ struct rkgpu_panthor_tiler_heap_create *Args);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgHeapEscDestroy(_In_ RKG_VM *Vm,
                                                          _Inout_ struct rkgpu_panthor_tiler_heap_destroy *Args);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHeapPoolPut(_In_ RKG_HEAP_POOL *Pool);
// 页错误时的堆现场（vm.c 调；调用者持 VM 引用，不持 HwGate、SchedLock、AsLock 与进程锁）。
// RkgHeapPfFind：Va 落在该 VM 某个分块堆的块里时返回 TRUE，并给出堆号、块序号与块的起点（现场扫描用）。
// RkgHeapPfLog：每个堆写一行堆上下文（64 字节）与每个块的块头（64 字节，从旧到新）；每个堆至多写 RKG_HEAP_PF_CHUNKS_MAX
// 个块。Tag 是行首（现场扫描时 "pfscan"，缺省的前几次 "pfheap"），Nth 是行首之后的 #<n>。
#define RKG_HEAP_PF_CHUNKS_MAX  16u
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgHeapPfFind(_In_ RKG_VM *Vm, _In_ ULONG64 Va, _Out_ PULONG HeapId, _Out_ PULONG ChunkSeq,
                                                     _Out_ PULONG64 ChunkVa);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgHeapPfLog(_In_ RKG_VM *Vm, _In_z_ PCSTR Tag, _In_ ULONG Nth, _In_ ULONG64 FaultVa);
// Parameters\PfHeapAll 开时（Vm->Eng->PfHeapAll 非 0）RkgHeapPfLog 每个堆至多写 RKG_HEAP_PF_CHUNKS_ALL 块（关时仍是
// RKG_HEAP_PF_CHUNKS_MAX，行逐字节不变）。
#define RKG_HEAP_PF_CHUNKS_ALL  64u
// RkgHeapPfChunkEdges：Va 落在某个堆的块里时，写这一块头尾各 RKG_HEAP_PF_EDGE_BYTES 字节（每行 8 个字，各 4 行），行形
// "pfdump #<Nth> cs<Cs> polygon list <Va> chunk <块地址> head|tail +<偏移>: <8 个字>"；不在任何块里时写一行 not in a tiler heap chunk。
// 经内核映射读，锁同 RkgHeapPfLog。返回写的行数。调用方是 submit.c 的命令流转储（PfHeapAll 开时）。
#define RKG_HEAP_PF_EDGE_BYTES  256u
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgHeapPfChunkEdges(_In_ RKG_VM *Vm, _In_ ULONG64 Va, _In_ ULONG Nth, _In_ ULONG Cs);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgHeapGrow(_In_ RKG_HEAP_POOL *Pool, _In_ ULONG64 HeapGpuVa, _In_ ULONG RenderpassesInFlight,
                                                    _In_ ULONG PendingFragCount, _Out_ PULONG64 NewChunkGpuVa);   // panthor_heap_grow
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgHeapReturnChunk(_In_ RKG_HEAP_POOL *Pool, _In_ ULONG64 HeapGpuVa, _In_ ULONG64 ChunkGpuVa);

// ---- reset.c（看门狗、复位请求与复位步骤） --------------------------------------------------------------------------------------------
KDEFERRED_ROUTINE RkgWatchdogDpc;                        // 上下文 = PRKG_ENGINE；只 RkgEngineWake(RKG_WAKE_WATCHDOG)
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgWatchdogStart(_In_ PRKG_ENGINE Eng);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgWatchdogStop(_In_ PRKG_ENGINE Eng);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgWatchdogRun(_In_ PRKG_ENGINE Eng);              // 调度线程：ping（超时 → RkgResetRequest）
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgResetRequest(_In_ PRKG_ENGINE Eng, _In_ ULONG Reason);   // ResetPending 0→1 才排
// RkgResetRun 拿 CtlLock 必须带超时循环、每轮查 Eng->StopEvent（引擎停止持 CtlLock 等调度线程退出，否则互等）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgResetRun(_In_ PRKG_ENGINE Eng);                 // 调度线程：复位步骤 ①～⑧
// 复位的硬件步骤 ②～⑦（慢复位与整卡 TDR 共用）：调用者持 HwGate 独占、引擎已 RESETTING、JOB/MMU 已屏蔽。
// Failed = TRUE 时不访问固件（只做簿记步骤）；HardRetry = TRUE 时软复位失败先补一次 CRU 硬复位再重试，*HardReset 置 1。
// *Stage 写最近走到的步骤号（2..7），*FailedOut 在失败一确定时就写 TRUE；三个出参可以为 NULL。返回 TRUE = 失败（引擎应进 LOST）。
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgResetSteps(_In_ PRKG_ENGINE Eng, _In_ ULONG Reason, _In_ BOOLEAN Failed,
                                                     _In_ BOOLEAN HardRetry, _Out_opt_ PULONG Stage,
                                                     _Out_opt_ PULONG HardReset, _Out_opt_ PBOOLEAN FailedOut);
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgResetManual(_In_ PRKG_ENGINE Eng, _In_ ULONG TimeoutMs);  // ENGINE_CTL RESET（不持 CtlLock 调）
// TDR 软复位失败注入（Dev->TdrSoftResetFail，device.c 在 StartDevice 读 Parameters\TdrSoftResetFail；0 = 关，缺省）。
// 返 TRUE 时 RkgResetSteps 的 HardRetry 把已完成软复位判为超时，走已有的 CRU 硬复位与电源域一段；生效条件另加
// Eng->Tdr.Active != 0（只对整卡 TDR 生效，硬件调度的 ResetHwEngine 不受影响）。停设备路径也可以调用它造复现。
// 缺省不变：软复位超时不自动硬复位（这条路径不经过 HardRetry）。
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgTdrSoftResetFailArmed(_In_ PGPU_DEVICE Dev);

// =====================================================================================================================
// 5. group.c ↔ submit.c 之间的调度内部接口（仅给调度器的 group.c、submit.c、hwq_exec.c 与 engreset.c 用；别的模块继续仅用
//    跨模块原型）。
//    "Locked" = 调用者持 SchedLock；原型另写明 HwGate 的还要持 HwGate（共享或独占）；会访问 CSG/CS 接口区或写门铃寄存器的
//    都要求持 HwGate 且硬件可用（RkgSchedHwOk）。原型在头里的 *Locked 函数入口用 RkgLockAssertHeld、RkgHwGateAssert* 核前两条。
// =====================================================================================================================

// ---- group.c ----
BOOLEAN RkgSchedHwOk(_In_ PRKG_ENGINE Eng);                 // 第 0 段没判死硬件、共享段接口可用（持 HwGate 时读）
BOOLEAN RkgGroupCanRun(_In_ RKG_GROUP *Group);              // SchedLock：panthor group_can_run
// 挂起门：SUSPEND 会写回 CS 现场，只有预留区可达才返回 RKG_RG_SUSPEND。Slot 与 Cause 用于分原因计数和日志。SchedLock。
RKG_RESV_GROUP_ACT RkgGroupSuspendGateLocked(_In_ RKG_GROUP *Group, _In_ ULONG Slot, _In_ ULONG Cause);
BOOLEAN RkgGroupCanAccept(_In_ RKG_GROUP *Group);           // SchedLock：能收作业（CREATED 等绑槽 / ACTIVE / SUSPENDED），没被销毁或判死
// Locked：TERMINATE → 残留事件 → 解绑 → 作业带错完成。所有杀组点经它并给出原因（killplan.h）：终止之前按原因与现场
// 做上报准备（RkgSchedKillReportLocked），杀组点自己不置待作废标记、不上报。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupKillLocked(_In_ RKG_GROUP *Group, _In_ RKG_KILL_CAUSE Cause);
// Locked：CSG_STATUS_UPDATE 异步收发（Want 时发出、不等；确认后同步阻塞与空闲位；超过 100 ms 未确认返回 STATUS_IO_TIMEOUT）
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgCsgStatusUpdateAsyncLocked(_In_ PRKG_ENGINE Eng, _In_ ULONG Slot, _In_ BOOLEAN Want,
                                                                      _Inout_ PULONG SendMask);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgCsgStatusUpdateRingLocked(_In_ PRKG_ENGINE Eng, _In_ ULONG SendMask);
EXT_CALLBACK RkgAckTimerFire;                               // 上下文 = PRKG_ENGINE；只置 AckTick（group.c）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedProcessEventsLocked(_In_ PRKG_ENGINE Eng);   // Locked：全部在槽 CSG/CS 事件，再杀不能跑的组
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedTilerOom(_In_ PRKG_ENGINE Eng);      // 调度线程，不持锁
// 挂起在途时不回复的 TILER_OOM 之后的去向（诊断，group.c；事件见 suspack.h 的 RkgOomDropStep）：调度线程查作业超时时对槽 Slot
// 上组 G 的第 Cs 条队列调，Progressed = 这一轮环的取出点前进了或未完成作业已全部完成。队列没记下过不回复时立即返回。
// 调用者持 HwGate 与 SchedLock，硬件可用。
VOID RkgQueueOomDropPollLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *G, _In_ ULONG Slot, _In_ ULONG Cs, _In_ BOOLEAN Progressed,
                               _In_ ULONG64 Now);
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupReleaseDrain(_In_ PRKG_ENGINE Eng);  // 不持锁：组释放链（释放内核 BO、放 VM）
// Locked、调度线程在 RkgSchedPushAllLocked 前调。Eng->WddmGroups 里"未绑槽（CREATED，含 SUSPENDED）、有待发作业
//（含轮转冻结中：SUSPENDED 且 InFlight 非空，RESUME 后继续执行）"的组：该进程预留区上级项已全部链接（RkgProcessResvLinked）
// 且根表 PA 已有（SetRootPageTable 的 RootPa 或 lvl-3 UPDATE 观察到的 RootPaSeen）→ RkgGroupBindStartLocked（SUSPENDED 走
// RESUME）；不满足就留在 Pending、每组记一次 'W'。槽满（BUSY）且能过 AS 门时先 SUSPEND 换出一个腾槽（每轮 ≤ 1 个）、
// 时按 VM 整组换出腾 AS（分流与门都在 RkgSchedMakeRoomLocked），同轮重试一次。
// 返回 TRUE = 还有组在等（调度线程缩短等待时间轮询）
// 空闲换出的换出对象（group.c；调用者持 SchedLock）：Busy = FALSE 时先按宽限门扫一趟（刚空闲的组不换）、
// 没有安静够的候选时放行全部（不饿死等槽组）。主机单测直接调这个函数核两趟扫描。
_IRQL_requires_(PASSIVE_LEVEL) RKG_GROUP *RkgSchedPickSuspendLocked(_In_ PRKG_ENGINE Eng, _In_ BOOLEAN Busy,
                                                                  _In_ ULONG MaxTier);
// 提交落在不在槽的组上时起算这一段等待（group.c；两条提交路径都调，不持 SchedLock）。
// 返回 TRUE = 这一笔起了新的一段（起点由 0 变成 Now；同一组连着的几笔只算第一笔），调用者据此加
// WStat.OffSlotSubmits，所以 offslot 与 resume（回到槽的次数）一一对应。
_IRQL_requires_max_(DISPATCH_LEVEL) BOOLEAN RkgGroupOffSlotWaitStart(_In_ RKG_GROUP *G, _In_ ULONG64 Now);
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgSchedBindWaitingLocked(_In_ PRKG_ENGINE Eng);
// 提交等重新绑槽的读数（group.c；SchedLock）：一笔提交落在不在槽的组上之后，BindWaiting 成功绑上 / 恢复时调一次，
// 把这段等待计入 WStat 的 offslot 计数与最大时长，并返回这段时长（µs，0 = 这一段没有提交在等）。
// 主机单测按同样的口径核这段簿记（test/kshim/test_kmd_sched.c 的"提交等回槽"用例）。
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgSchedNoteOffSlotBackLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *G, _In_ ULONG64 Now);
// submit.c：未绑槽作业的看护（见 RKG_ENGINE.BindWatch）。RkgBindWatchPublish 在 SchedLock 下调：Since = 等得最久的
// 未绑槽组开始等的时刻（0 = 没有组在等），有组在等时布置定时器。DPC 只读发布值、写日志、叫醒调度线程与再布置。
_IRQL_requires_max_(DISPATCH_LEVEL) VOID RkgBindWatchPublish(_In_ PRKG_ENGINE Eng, _In_ ULONG Group, _In_ ULONG64 Since);
KDEFERRED_ROUTINE RkgBindWatchDpc;                       // 上下文 = PRKG_ENGINE
// SetContextSchedulingProperties 把带与调度属性写到组上（SchedLock）。Tier 是 RKG_CTX_PRIO_*，FrontMost = 1 时
// 该组与 HIGH 同档但排在最前（取槽次序与固件优先级都按它）。返回 TRUE = 组在槽：档位与固件优先级在下次绑槽 / 重排时生效。
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgGroupSetScheduling(_In_ PRKG_ENGINE Eng, _Inout_ RKG_GROUP *Group, _In_ ULONG Band,
                                                             _In_ ULONG Tier, _In_ ULONG FrontMost, _In_ ULONG RtLevel,
                                                             _In_ LONG InProcPriority, _In_ ULONG SliceMs, _In_ ULONG GraceMs);
// SuspendContext（PASSIVE）。按 RkgHwqSuspendPlan 判定：离槽 / 已挂起 → STATUS_SUCCESS 并置标记；在槽时
// 在挂起请求记录上置 RKG_SUSP_OS：预留区可达就发 SUSPEND（已在途时并入），不可达就只置位、不发。在槽时返回 STATUS_PENDING。
// 等确认、推迟重试、解绑与上报都在调度线程（RkgSchedSuspendPollLocked）。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgGroupSuspendContext(_In_ PRKG_ENGINE Eng, _Inout_ RKG_GROUP *Group,
                                                              _In_ HANDLE hContext, _In_ ULONG64 Fence);
// ResumeContext（PASSIVE）。清"已挂起"标记，叫醒调度线程（有作业的组下一轮 RESUME 回槽）。
// 系统挂起还没完成时只记"已恢复"意图，完成时由调度线程仍然解绑、报完成，再重绑。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgGroupResumeContext(_In_ PRKG_ENGINE Eng, _Inout_ RKG_GROUP *Group);
// 槽上的组有没有挂起请求（发起方位图非 0，含推迟未发的系统挂起）。SchedLock。
BOOLEAN RkgGroupSuspRequested(_In_ RKG_GROUP *Group);
// RkgGroupCreateWddm 带映像名映射参数的版本（wddmif.h 仅留说明）。MappedHigh = 白名单命中：Gp.Prio 提为 HIGH 且不过特权门（GPU 内核驱动自己定的）。
struct _RKG_CTX_PRIV;                        // 共享头 typedef；render.h 先于 wddmif.h 被包含，前置声明
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS RkgGroupCreateWddmEx(_In_ PRKG_ENGINE Eng, _In_ RKG_VM *Vm, _In_ const struct _RKG_CTX_PRIV *Priv,
                                                             _In_ BOOLEAN MappedHigh, _Outptr_ RKG_GROUP **Out);
// 时间片轮转：有组等槽 / AS 且空闲换出无解时每 tick（Parameters\TimeSliceMs，缺省 50 ms，
// 0 = 关）轮换一个在槽活跃组出去（允许冻结 InFlight）。实现全在 group.c（RkgSchedRotateLocked，static）；没有等槽组时没有固件流量。

// ---- 硬件队列（hwq.c 的 CreateHwQueue / DestroyHwQueue 调） ----------------
// 组里新增一个 CS 队列号：锁外建环（进程预留区）与接口页（MCU 窗口）两个内核 BO，HwGate 共享 + SchedLock 下占号
// （G->QueueCount 加一）、初始化 RKG_QUEUE、挂上组。组在槽且 ACTIVE 时当场编程这个 CS 槽并写门铃寄存器；否则等下一次绑槽。
// Prio 0..15、RingSize 4 KiB..64 KiB（调用方按 hwq_calc.c 的判定先核过）。失败时无残留。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgGroupAddHwQueue(_In_ PRKG_ENGINE Eng, _Inout_ RKG_GROUP *G, _In_ UCHAR Prio, _In_ ULONG RingSize,
                            _Outptr_ RKG_QUEUE **Out);
// 拆掉一个硬件队列占的 CS 号。返回前这条队列的作业全部了结（不会失败）：
//  0. 组的 SUSPEND 在途：放锁轮询等挂起收尾（固件在挂起完成前不确认同一 CSG 的其它请求），组离槽就按不在槽了结；
//  1. 组在槽且 ACTIVE、硬件可用：按 kbase halt_stream_sync 停这个 CS（CS_REQ 是 START 而 CS_ACK 还不是时先等 START；
//     CS_REQ 置 STOP、翻该 CS 的 doorbell_req、写 CSG 门铃寄存器、等 CS_ACK 为 STOP）。每次等待的上限是 kbase 的固件超时
//     （hwq.h 的 RkgHwqFwTimeoutMs），等待中每 1 ms 放锁一次；组在放锁期间离槽时按不在槽了结；
//  2. 停下（或组不在槽上）：这条队列的待发与未完成作业带错退役，按序写进度栅栏；
//  3. STOP 不确认：终止所在组，全部作业带错退役；TERMINATE 也不确认时组留在槽上等复位。
// 末位的号缩返回 QueueCount（连同它前面连续的废弃号），中间的号标为废弃（Dead）。固件可能还引用环与接口页时（STOP 与 TERMINATE 都没确认）两个 BO
// 挂组的 ZombieBo 链，等组离槽销毁。HwGate 共享 + SchedLock，BO 在锁外释放。PASSIVE，调用方不持锁。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgGroupRemoveHwQueue(_In_ PRKG_ENGINE Eng, _Inout_ RKG_GROUP *G, _In_ ULONG CsIndex);
// 摘下离槽组的 ZombieBo 链（在槽拆除的队列的环与接口页，组离槽后固件不再引用它们），交调用方锁外
// RkgKboFreeChain 销毁；没有就返回 NULL。WDDM 组至多 64 个，每组链上的 BO 对数是组在槽期间拆号时留下的数目，一遍扫过。SchedLock。
_IRQL_requires_(PASSIVE_LEVEL) RKG_KBO *RkgGroupZombieTakeLocked(_In_ PRKG_ENGINE Eng);
// 锁外逐个销毁链上的内核 BO（RkgKboDestroy 自带解映射；内核 BO 不持 SchedLock 释放）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgKboFreeChain(_In_opt_ RKG_KBO *Bo);

// ---- submit.c ----
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgQueueCheckCompletionLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_QUEUE *Queue); // SchedLock：有进展返回 TRUE
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgQueueFaultLocked(_In_ RKG_QUEUE *Queue, _In_ ULONG64 Extract, _In_ NTSTATUS Error);  // SchedLock：CS_FAULT
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgQueueFailJobsLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_QUEUE *Queue, _In_ NTSTATUS Error); // SchedLock：终止后处理
// 挂起超时终止组之前，检查该组的软件调度提交是否还在系统的硬件队列中。
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgRetireSuspendTimeoutLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *Group, _In_ BOOLEAN Preempt);
// 杀组之后的上报准备，只由 group.c 的杀组函数在终止之前调（判定是 killplan.h 的 RkgKillReportPlan）：硬件调度下组带
// 硬件上下文时置待作废标记，GPU_ENGINE_TIMEOUT 由调度线程放锁后补报；软件调度下置 RKG_GROUP.KillFault，作业带错完成
// 时记到第一个提交上，到退役表头时报 DMA_PAGE_FAULTED。WaitForTdr = 软件调度的挂起超时已扣住上报等 TDR。回判定结果
// （RKG_KILL_REPORT_*，杀组行写出）。SchedLock
_IRQL_requires_(PASSIVE_LEVEL) uint32_t RkgSchedKillReportLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *Group,
                                                                 _In_ RKG_KILL_CAUSE Cause, _In_ BOOLEAN WaitForTdr);
// 终止后处理结束时 RKG_GROUP.KillFault 仍为 1（组没有一个带退役项的作业可记）：改记给这个上下文的下一次提交
// （RKG_GROUP.PfNext），已有一条时不覆盖；清 KillFault。SchedLock
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupKillFaultToNextLocked(_In_ RKG_GROUP *Group);
// 上面置的标记在锁外补报一次 GPU_ENGINE_TIMEOUT；没有待报时不动作。调度主循环放锁之后调；杀组发生在放锁之后（分块堆
// 扩展失败）或别的线程（拆硬件队列）时，杀组函数叫醒调度线程，下一轮补报。不持 SchedLock 与 HwGate
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedTimeoutReportFlush(_In_ PRKG_ENGINE Eng);
// 放弃组里保留的全部项（作业正常运行完或随组终止带错完成；项不在退役表里，fence 不报）。Level/Why 进日志。SchedLock（释放时不持锁也可）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupHeldDropLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *Group, _In_ CHAR Level, _In_z_ PCSTR Why);
// 放掉组上记给下一次提交的故障（RKG_GROUP.PfNext），没有就不动作；有时写一行不上报的原因 Why。SchedLock（释放时不持锁也可）
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGroupPfNextDropLocked(_In_ RKG_GROUP *Group, _In_z_ PCSTR Why);
// CS 致命错误的命令流转储（无参考，规则见 docs/kmd/recovery/page-faults/design.md 的"CS 致命错误的命令流转储"）。
// RkgPfDumpRequestLocked：group.c 的 CS_FATAL 一支调（持 SchedLock，不等待、不读 GPU 内存）。按 Extract 在 Queue 的未完成表里找
// 覆盖作业，把现场拷进 Eng->PfDump 并取组 VM 的引用；每次设备启动前 RKG_PF_DUMP_MAX 次（Parameters\PfFirst 非 0 时
// 取它的值）之后只计数（写 'I' 行）。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgPfDumpRequestLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *Group, _In_ ULONG Slot, _In_ ULONG Cs,
                                                          _In_opt_ RKG_QUEUE *Queue, _In_ ULONG64 Extract, _In_ ULONG64 Insert,
                                                          _In_ ULONG Exception, _In_ ULONG64 Info);
// 调度线程在放掉 HwGate 与 SchedLock 之后调（PASSIVE，不持锁）：取走挂着的请求，清一次 GPU 缓存，按进程页表读内存并写
// pfdump 行，放 VM 引用。Drop = TRUE（线程退出）时不读内存，只写放弃行并放引用。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgSchedPfDumpRun(_In_ PRKG_ENGINE Eng, _In_ BOOLEAN Drop);
// 一条流里本遍的平铺器上下文（取证读法见 pfscene.h）：Cs 是 RKG_PFS_CS_VT 时跟流里 MOVE48 r40 的目标，是 RKG_PFS_CS_FRAG
// 时先读 MOVE48 r40 指向的帧缓冲描述符、取其中的平铺器上下文地址；每个上下文（同一流里去重，至多 RKG_PFS_TILER_MAX 个）
// 写一行字 0～13 的字段，再读 Polygon List 之下 RKG_PFS_PLIST_BELOW_LINES 行与它指向的 RKG_PFS_PLIST_LINES 行、把多边形
// 列表区逐字分类，并在本遍的块与当前块里找出错地址 FaultVa 的来源（FaultVa 为 0 时不找）。读不到的写 not mapped。
// Words[0..NWords) 是流的内容；Read/Arg 是读 GPU 内存的函数（内核里按进程页表读物理内存，单测里是一张内存表）。Frag 不为
// NULL 时把片元流（Cs 为 RKG_PFS_CS_FRAG）找到的平铺器上下文地址加进去（RkgPfdPlistSnapLog 按它挑槽）。返回写的行数。
// PASSIVE，不持锁。
// Role 是这条流的角色（pfscene.h 的 RkgPfsCsRole：RKG_PFS_CS_VT、RKG_PFS_CS_FRAG 或 RKG_PFS_ROLE_NONE），寄存器号与是否先读
// 帧缓冲描述符都按它判，行里的 cs<k> 写 Cs。Vm 不为 NULL 时（Parameters\PfHeapAll 开）每个解出的 Polygon List 另写它所在块的
// 头尾各 256 字节（heap.c 的 RkgHeapPfChunkEdges）；NULL 时不写，与开关关时逐字节相同。
ULONG RkgPfdTilerLog(_In_ ULONG Nth, _In_ ULONG Cs, _In_ ULONG Role, _In_reads_(NWords) const ULONG64 *Words, _In_ ULONG NWords,
                     _In_ ULONG64 FaultVa, _In_ RKG_PFS_READ Read, _In_opt_ void *Arg, _Inout_opt_ RKG_PFS_CTX_SET *Frag,
                     _In_opt_ RKG_VM *Vm);
// 推入记录（Parameters\PushTrace，缺省关；增量渲染页错误的一次性探针）：RkgQueuePushLocked 写环之后无条件调 submit.c 的
// static RkgPushTraceNote（持 SchedLock；PushTrace 为 0 时直接返回，开时往 Eng->PushRing 记一条）。
// RkgPushTraceLog：group.c 的 RkgSchedHandleMmuFaults 在归属行之后、杀组之前调（不持锁）。PushTrace 为 0 或本次设备启动已写满
// RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX) 次时不写；否则按 HwGate 共享 → SchedLock 取环的快照，放锁后写一个头行与从旧到新各条。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgPushTraceLog(_In_ PRKG_ENGINE Eng, _In_ const RKG_FAULT_INFO *F);
// PanVK 片元作业开始时的快照环（判别实验 frag_plist_snap，取证读法见 pfscene.h）：Syncobjs 是子队列上下文的第一个字。
// 头一行读不到写 not mapped，magic、槽数或槽大小对不上写一行 off；对得上时写头一行，每个写过的槽一行（快照里平铺器
// 上下文的字段，ctx 与 table 各 16 个字与此刻内存逐字比的结果），再对 Frag 里的每个平铺器上下文取 tiler ctx 相同、
// 序号最大的槽，写出快照的 ctx 与 table 原文各两行，与此刻不同的一段另写此刻的两行；没有这样的槽写 no slot。
// Syncobjs 不像地址时不写。返回写的行数。只读，PASSIVE，不持锁。
ULONG RkgPfdPlistSnapLog(_In_ ULONG Nth, _In_ ULONG64 Syncobjs, _In_opt_ const RKG_PFS_CTX_SET *Frag, _In_ RKG_PFS_READ Read,
                         _In_opt_ void *Arg);
// ---- group.c（中途抢占）----
// 组的未完成作业里有没有属于被抢占保留、还没有认领的提交的。SchedLock
BOOLEAN RkgGroupHeldInFlight(_In_ RKG_GROUP *Group);
// 组已离槽、未完成作业属于被抢占保留的提交时记一次 mid_suspend（每次保留只记一次）。SchedLock
VOID RkgGroupNoteMidHeldLocked(_In_ PRKG_ENGINE Eng, _In_ RKG_GROUP *Group);
// 在槽 Slot 的挂起请求记录上置发起方 Origin；Send 时 SUSPEND 还没发出就发出、不等确认（规则见 suspack.h）。tiler OOM 暂缓
// 期间只置位、不发，由调度线程逐轮重判。返回 TRUE = 这一次写了 SUSPEND。Locked，硬件可用
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgCsgSuspendRequestLocked(_In_ PRKG_ENGINE Eng, _In_ ULONG Slot, _In_ ULONG Origin,
                                                                 _In_ BOOLEAN Send);
// 调度线程每轮（也供预留区脱链的等待调）：按各槽的挂起请求记录收尾——确认则离槽并按发起方收尾，
// 有 CS 故障则只终止这个 CSG，到固件上限则升级为 TERMINATE，TERMINATE 也到上限才判引擎无响应；推迟的系统挂起
// 在预留区重新可达时发出。回还有请求的槽数；*Next（可空）回最近一个需要再查的时刻。Locked
_IRQL_requires_(PASSIVE_LEVEL) ULONG RkgSchedSuspendPollLocked(_In_ PRKG_ENGINE Eng, _Out_opt_ ULONG64 *Next);
