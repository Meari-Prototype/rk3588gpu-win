// kshim.h：本机内核垫片 kshim 的测试接口。kshim 在主机 x64 用户态（MSVC /fsanitize=address）提供内核原语的实现，
// 让 driver\*.c 原样编译、链接、运行，并在运行中检查内核规则：
//   kshim_mem.c   池与页分配托管到 ASan 堆（释放即毒化），用例结束断言 0 泄漏，可注入分配失败。
//   kshim_sync.c  每线程 IRQL 与持锁栈、锁序有向图（AB-BA 环路）、非递归锁重入、IRQL 上限、DISPATCH 下访问分页池。
//   kshim_mmio.c  虚拟 MMIO 窗口（数组或回调），记录全部寄存器读写，提供次序断言。
//   kshim_sched.c 虚拟单调时钟、定时器与 DPC、确定性工作项队列，按测试给定的步进触发。
//   kshim_os.c    线程与让出 CPU（只有这一个文件包含 windows.h：它与 wdm.h 不能在同一编译单元）。
// 发现违例时写一行 "KSHIM-<类别>: <规则>: <对象、字段与取值>"，随后打印调用栈（ASan 版），以 KSHIM_EXIT_VIOLATION 退出。
// 编译选项见 kshim_wdk.h 开头与 test\run-kshim.ps1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#pragma once

#include "kshim_wdk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KSHIM_EXIT_VIOLATION 70          // 违例退出码；ASan 报错退出码为 1，两者可区分
#define KSHIM_DIRQL          ((KIRQL)5)  // 模拟中断服务例程所在的设备 IRQL（高于 DISPATCH_LEVEL 即可）
#define KSHIM_CLOCK_START    10000000ull // 每个用例开始时的虚拟中断时间：1 秒（100 ns 单位），避开以 0 作"未设置"的判断

// ---- 用例与违例 ----
// case_begin 复位全部状态（时钟、队列、MMIO 窗口与轨迹、锁序图、分配失败注入）；case_end 断言：当前线程回到
// PASSIVE_LEVEL，各线程不持锁、不在临界区，工作线程都已汇合，无排队的 DPC 与工作项、无仍在计时的定时器，
// ERESOURCE 都已删除，池、页、MDL 映射与 MMIO 映射 0 泄漏。不满足时报违例退出。
VOID kshim_case_begin(const char *Name);
VOID kshim_case_end(VOID);
// 报违例并退出。Category 取 "VERIFIER"、"LEAK"、"MMIO"、"SCHED"；生产驱动的状态机测试另用 "STUB"：kmd_stub.c 的桩与
// 辅助函数遇到它们不处理的情形（例如被测路径上不应调用的桩被调用、建或拆适配器失败）。
DECLSPEC_NORETURN VOID kshim_fail(const char *Category, const char *Fmt, ...);

// ---- 内存（kshim_mem.c） ----
VOID kshim_fail_alloc_at(ULONG N);       // 从调用时起第 N 次分配（池、MDL、页、映射、工作项；1 起算）失败；0 取消
ULONG kshim_alloc_failures(VOID);        // 本用例已注入的失败次数
ULONG kshim_mem_outstanding(VOID);       // 未释放的池块与页块数
ULONG kshim_mem_mdls(VOID);              // 本用例建过的 MDL 数（断言某条路径"一个 MDL 都没建"）
// 缓存维护与映射属性的观测（kshim 不模拟缓存，只记驱动做了什么；本用例内计数）
ULONG kshim_mem_dc_clean_calls(VOID);                       // KeInvalidateRangeAllCaches 的调用次数
ULONG64 kshim_mem_dc_clean_last(PVOID *Va, PULONG Bytes);   // 最近一次的 VA 与长度；返回那时 VA 换算到的假物理地址（非 kshim 内存为 0）
ULONG kshim_mem_cache_mismatch(VOID);                       // 映射页块时请求的缓存类型与页分配时的类型不同的次数
ULONG kshim_mem_flush_calls(VOID);                          // KeFlushIoBuffers 的调用次数（驱动自己的页做缓存写回）
VOID kshim_paged_guard(BOOLEAN Enable);  // 缺省开：单线程时 IRQL >= DISPATCH_LEVEL 期间毒化分页池，访问即 ASan 报错

// ---- 同步（kshim_sync.c） ----
VOID kshim_lock_name(const VOID *Lock, const char *Name);   // 违例信息中锁的名字（缺省只写类型与地址）
BOOLEAN kshim_lock_order_known(const VOID *First, const VOID *Then);  // 锁序图里已有 First -> Then 的路径
// 当前线程持有这把锁（独占、共享或多层都算）：给"持某把锁期间做过什么"的断言用。
BOOLEAN kshim_lock_held_by_current(const VOID *Lock);
// 在指定 IRQL 下调用 Fn（模拟 ISR 等）；返回后核对 IRQL 未被改动、持锁数不变。
VOID kshim_run_at_irql(KIRQL Irql, VOID (*Fn)(PVOID), PVOID Ctx);
// 工作线程：Fn 在新线程里运行；线程存活期间 kshim 的等待改为真实等待（不推进虚拟时钟），分页池毒化暂停。
PVOID kshim_thread_start(VOID (*Fn)(PVOID), PVOID Ctx);
VOID kshim_thread_join(PVOID Thread);
VOID kshim_set_process_id(HANDLE Pid);   // 当前线程的 PsGetCurrentProcessId 取值，缺省 (HANDLE)4

// ---- 虚拟 MMIO（kshim_mmio.c） ----
// 读回调：Stored 是窗口数组中的当前值，返回值作为读出值。写回调：返回 TRUE 时把 Value 存入数组。
typedef ULONG64 KSHIM_MMIO_READ_FN(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored);
typedef BOOLEAN KSHIM_MMIO_WRITE_FN(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value);
typedef struct _KSHIM_MMIO_EVENT {
  ULONG64 Pa;       // 物理地址（窗口基址 + 偏移），测试按寄存器的物理地址断言
  ULONG64 Value;    // 写入值或读出值
  ULONG64 Time;     // 访问时的虚拟中断时间（100 ns）
  UCHAR Width;      // 1、2、4、8
  BOOLEAN Write;
} KSHIM_MMIO_EVENT;
// 登记一段 MMIO 窗口：返回宿主上的映射地址（页对齐、清零），MmMapIoSpaceEx 对落在窗口内的物理地址返回其中的地址。
// Rd、Wr 可为 NULL（只用数组）。窗口在 case_end 时撤销。
volatile UCHAR *kshim_mmio_add(const char *Name, ULONG64 Pa, SIZE_T Size, KSHIM_MMIO_READ_FN *Rd, KSHIM_MMIO_WRITE_FN *Wr, PVOID Ctx);
VOID kshim_mmio_poke32(ULONG64 Pa, ULONG Value);   // 直接改数组，不经回调、不记轨迹（测试摆放寄存器初值）
ULONG kshim_mmio_peek32(ULONG64 Pa);
ULONG kshim_mmio_trace_count(VOID);
ULONG kshim_mmio_map_count(VOID);                  // 本用例里 MmMapIoSpaceEx 成功映射的累计次数（case 结束清零）
const KSHIM_MMIO_EVENT *kshim_mmio_trace_at(ULONG Index);
VOID kshim_mmio_trace_clear(VOID);
// 从 From 起第一次写 Pa 且 (值 & Mask) != 0 的轨迹序号（Mask 为 0 时任何写都算）；没有时返回 -1。
LONG kshim_mmio_find_write(ULONG64 Pa, ULONG64 Mask, ULONG From);
// 次序：第一次写 PaA（按 MaskA）先于第一次写 PaB（按 MaskB）。check 只返回结论；assert 不满足时报 KSHIM-MMIO 违例退出。
BOOLEAN kshim_mmio_check_order(ULONG64 PaA, ULONG64 MaskA, ULONG64 PaB, ULONG64 MaskB);
VOID kshim_mmio_assert_order(ULONG64 PaA, ULONG64 MaskA, ULONG64 PaB, ULONG64 MaskB);

// ---- 虚拟时钟与调度（kshim_sched.c） ----
ULONG64 kshim_clock_now(VOID);           // 虚拟中断时间，100 ns 单位，与 KeQueryInterruptTime() 相同
// 推进时钟 Us 微秒：到期的定时器按到期时刻先后（同一时刻按设置先后）逐个触发，触发时时钟恰为其到期时刻，DPC 在
// DISPATCH_LEVEL 运行；随后执行排队的 DPC。工作项不自动执行，由下面的函数步进。
VOID kshim_clock_advance_us(ULONG64 Us);
ULONG kshim_dpc_run_all(VOID);           // 执行全部排队的 DPC，返回个数
ULONG kshim_work_pending(VOID);          // 排队未执行的工作项数
BOOLEAN kshim_work_run(ULONG Index);     // 执行队列中第 Index 项（0 为最早排队的一项），没有该项时返回 FALSE
ULONG kshim_work_run_all(VOID);          // 按排队先后执行到队列为空（含执行中新排队的），返回个数
// 驱动每次调 KeDelayExecutionThread、时钟推进之后调用的钩子（NULL 为没有），在调用驱动的那条线程上运行，不持 kshim
// 的锁。测试用它让轮询的一方停在第 N 次轮询上，等测试一侧做完再放行，先后不靠真实的线程调度。每个用例结束时清空。
extern VOID (*volatile kshim_delay_hook)(VOID);

// ---- kshim 各 .c 之间的内部接口（测试不调用） ----
typedef struct _KSHIM_THREAD KSHIM_THREAD;
KSHIM_THREAD *kshim_self(VOID);
ULONG kshim_thread_index(const KSHIM_THREAD *T);
ULONG kshim_live_threads(VOID);
VOID kshim_big_lock(VOID);               // kshim 自己的全局锁：同一线程可重入；持有期间不调用测试与驱动的回调
VOID kshim_big_unlock(VOID);
VOID kshim_require_irql(const char *Api, KIRQL Max);  // 当前 IRQL 高于 Max 时报违例
// 在 Irql 下调用 Fn（DPC、工作项、kshim_run_at_irql）；返回后核对 IRQL、持锁数与临界区层数未变，What 写进违例信息。
VOID kshim_call_at_irql(KIRQL Irql, VOID (*Fn)(PVOID), PVOID Ctx, const char *What);
VOID kshim_sync_reset(VOID);
VOID kshim_sync_case_end(VOID);
VOID kshim_sync_on_free(const VOID *Va, SIZE_T Size, const char *Api);  // 释放的内存里有持有的锁或未删除的 ERESOURCE 时报违例
const char *kshim_case_name(VOID);
BOOLEAN kshim_alloc_should_fail(VOID);
PVOID kshim_mem_alloc_tracked(SIZE_T Size, ULONG Tag, const char *Api);  // 内部对象（工作项）按池块记账，计入泄漏
VOID kshim_mem_free_tracked(PVOID P, const char *Api);
VOID kshim_mem_set_paged_poison(BOOLEAN Poison);
VOID kshim_mem_reset(VOID);
VOID kshim_mem_case_end(VOID);
ULONG64 kshim_mmio_pa_of(const VOID *Va, BOOLEAN *Found);
VOID kshim_mmio_reset(VOID);
VOID kshim_mmio_case_end(VOID);
VOID kshim_sched_reset(VOID);
VOID kshim_sched_case_end(VOID);
VOID kshim_sched_on_free(const VOID *Va, SIZE_T Size, const char *Api);
// 推进到 Target（不早于当前时刻）；FireTimers 为 FALSE 时只改时钟（KeStallExecutionProcessor）。
VOID kshim_sched_advance_to(ULONG64 Target, BOOLEAN FireTimers);
BOOLEAN kshim_sched_next_due(ULONG64 *Due);   // 最早到期的定时器时刻；没有在计时的定时器时返回 FALSE
// kshim_os.c：只用基本类型，windows.h 不必与内核头同处一个编译单元。
void *kshim_os_thread_start(unsigned(__stdcall *Fn)(void *), void *Ctx);
void kshim_os_thread_join(void *Handle);
void kshim_os_yield(void);
unsigned long long kshim_os_ms(void);
void kshim_os_raise(unsigned long Code);

#ifdef __cplusplus
}
#endif
