// jobseq.h：作业写进队列环的指令序列、环的回绕写入与空间判断、tiler heap 的 chunk 指针编码与增长判定——纯逻辑。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-RING-JSEQ
//
// 来源（GPL-2.0 or MIT，按 MIT 使用；保留版权行）：
//   * panthor_sched.c（Copyright 2023 Collabora ltd.）：prepare_job_instrs() 的指令编码（只取总是发的 11 条，
//     不开 profiling）、copy_instrs_to_ringbuf() 的回绕、get_job_cs_params() 的寄存器/等待掩码、CS_FAULT 时按 extract
//     找作业（cs_slot_process_fault_event_locked）、group_process_tiler_oom() 的 in_flight/pending 与合法性判断、
//     group_create_queue() 的环大小校验。
//   * panthor_heap.c（Copyright 2023 Collabora ltd.）：chunk 头的 next 编码、heap context 步长、heap_grow 的判定、
//     heap_create 的参数校验。
//   * panthor_fw.h（Copyright 2023 Collabora ltd.）：CS_FEATURES_* 的解码。
// 设计：开发板上的取值 addr_reg 92、val_reg 94、8 个 scoreboard。
//
// 不依赖 WDF、不碰硬件、不分配内存。线程：无共享状态，可在任何 IRQL 调用（环写入要求环映射常驻）。
#pragma once

#include "csffw.h"     // CSF_U32/CSF_U64、CSF_NULL

#define JS_INSTRS_PER_JOB       16u          // 11 条有效 + 补齐到 64 B 缓存行的整数倍（panthor MAX_INSTRS_PER_JOB 去掉 profiling 后）
#define JS_INSTRS_USED          11u
#define JS_JOB_BYTES            (JS_INSTRS_PER_JOB * 8u)      // 128 B = 一个作业占用的环空间（calc_job_credits × 8）
#define JS_INSTRS_PER_LINE      8u           // NUM_INSTRS_PER_CACHE_LINE = 64 / sizeof(u64)

#define JS_RING_MIN_SIZE        0x1000u      // group_create_queue：4 KiB ≤ ringbuf_size ≤ 64 KiB 且是 2 的幂
#define JS_RING_MAX_SIZE        0x10000u

#define JS_SYNCOBJ_STRIDE       16u          // struct panthor_syncobj_64b {u64 seqno; u32 status; u32 pad;}

// MOV48 的立即数是指令的低 48 位，[55:48] 是目标寄存器、[63:56] 是操作码；GPU 虚拟地址也是 48 位。
#define JS_VA_MASK              0xFFFFFFFFFFFFull

// CS 指令操作码（instr >> 56）
#define JS_OP_MOV48             1u
#define JS_OP_MOV32             2u
#define JS_OP_WAIT              3u
#define JS_OP_CALL              32u
#define JS_OP_FLUSH_CACHE2      36u
#define JS_OP_STORE_MULTIPLE    21u
#define JS_OP_ERROR_BARRIER     47u
#define JS_OP_SYNC_ADD64        51u
#define JS_OP_SYNC_WAIT64       53u          // genxml v10.xml:549, 848-854

// GPU 在命令流里写一个 64 位值（JsFenceStore）：12 条指令，96 字节
#define JS_FENCE_INSTRS         12u
#define JS_FENCE_BYTES          (JS_FENCE_INSTRS * 8u)

// tiler heap（panthor_heap.c）
#define JS_HEAP_CONTEXT_SIZE    32u          // HEAP_CONTEXT_SIZE
#define JS_HEAP_MAX_PER_POOL    128u         // MAX_HEAPS_PER_POOL
#define JS_HEAP_CHUNK_MIN       0x20000u     // SZ_128K
#define JS_HEAP_CHUNK_MAX       0x800000u    // SZ_8M
#define JS_HEAP_CHUNK_HDR_SIZE  64u          // struct panthor_heap_chunk_header {u64 next; u32 unknown[14];}

// 返回码
#define JS_OK                   0
#define JS_E_INVAL              1            // 参数不合法（-EINVAL）
#define JS_E_NOMEM              2            // heap 不再增长（-ENOMEM：让固件等片元作业或调用户的异常处理器）

// 一个作业的指令参数（get_job_cs_params 去掉 profiling 部分）
typedef struct _JS_PARAMS {
  CSF_U64  AddrReg;        // = cs_reg_count ? unpreserved_cs_reg_count（开发板 92）
  CSF_U64  ValReg;         // = AddrReg + 2（开发板 94）
  CSF_U64  SyncAddr;       // 组 syncobjs 内核 BO 的 GPU VA + 队列号 × 16
  CSF_U64  CsStart;        // queue_submit.stream_addr
  CSF_U64  CsSize;         // queue_submit.stream_size（≠ 0；空流不生成指令）
  CSF_U32  LatestFlush;    // queue_submit.latest_flush
  CSF_U32  WaitAllMask;    // GENMASK(scoreboard 数 − 1, 0)（开发板 0xFF）
  CSF_U32  FlushOp;        // JS_FLUSH_OP_*：序言里 FLUSH_CACHE2 的做法。JsParamsFromCsif 置 JS_FLUSH_OP_FULL
  CSF_U32  FlushRepeat;    // 0 = 按 LatestFlush 与 FlushOp 发一次；1..JS_FLUSH_REPEAT_MAX = 改发这么多次无条件的
                           //   清理并失效（刷新号 0，不看 LatestFlush 与 FlushOp）。带等片元序言时上限减 JS_WAIT_SYNC_INSTRS。JsParamsFromCsif 置 0
  CSF_U64  WaitSyncAddr;   // 序言 FLUSH_CACHE2 之前先等同步对象达到 WaitSyncSeqno 的 GPU VA（0 = 不等）。JsParamsFromCsif 置 0
  CSF_U64  WaitSyncSeqno;  // 要等到的同步对象序号（0 = 不等；条件 *WaitSyncAddr > WaitSyncSeqno − 1，即 ≥ WaitSyncSeqno；
                           //   合法范围 1..JS_VA_MASK + 1，超出按 0 不等）。JsParamsFromCsif 置 0
} JS_PARAMS;

// 序言里 FLUSH_CACHE2 的做法。FULL 是 panthor 的做法；另三个只供上板实验
#define JS_FLUSH_OP_FULL        0u           // L2 与 LSC 清理并失效、其它缓存失效（低 12 位 0x233）
#define JS_FLUSH_OP_NONE        1u           // 不发 FLUSH_CACHE2（其余指令不变，WAIT(0) 等一个空的记分板槽）
#define JS_FLUSH_OP_CLEAN       2u           // L2 与 LSC 只清理、不失效，其它缓存不动（低 12 位 0x011）
#define JS_FLUSH_OP_NO_OTHER    3u           // L2 与 LSC 清理并失效，其它缓存不动（低 12 位 0x033）：与 FULL 只差"失效其它缓存"
#define JS_FLUSH_OP_COUNT       4u
// 按子队列选序言的做法（Parameters\JobFlushCleanMask，缺省 JS_FLUSH_CLEAN_MASK_DEFAULT）：
// 低位（第 n 位为 1 时，n < 32）：该子队列作业序言的 FLUSH_CACHE2 不失效其它缓存，Op 是 JS_FLUSH_OP_FULL 时改为
// JS_FLUSH_OP_NO_OTHER（L2 与 LSC 照样清理并失效），其余的 Op 本来就不失效其它缓存，照 Op；子队列号不小于 32 时按位为 0。
// 高位 [23:16]（位 16 + n 为 1，n < 8 且 n ≠ JS_FRAG_QUEUE_INDEX）：子队列 n 按 FULL 失效其它缓存时，在 FLUSH_CACHE2 之前
// 先用 SYNC_WAIT64 等同组片元子队列（CS 1）的内核同步对象到达此前已入队的最新片元作业序号，避免失效只读 L1 缓存与在途片元作业重叠。
// 缺省 0x50002 = 低位 0x2（PanVK 片元子队列 CS 1）+ 高位位 16 与位 18（CS 0 与 CS 2）[参考: mesa 的 enum panvk_subqueue_id]：
//   * 低位 0x2（CS 1 改为 0x033）：片元与顶点分块两条队列的序言都按 FULL 刷新时，Zink 片元作业偶发 PLR 读页错误（开发板实测，
//     机理是推断，见页错误的排障）；片元队列的序言同时不能不失效 L2，否则片元流开头会从 L2 读到 CPU 刚改写、此前别的子队列
//     执行过的旧命令流缓冲导致读写越界（开发板实测 D3D12 视频 10 位转换只清理时 12/80 出错，清理并失效 L2 与 LSC 后 0/220，
//     0x50002 下 60 轮循环 0/120）。
//   * 高位位 16 与位 18（CS 0 与 CS 2 失效其它缓存前等 CS 1）：仅用低位 0x2 时，CS 0 序言的全局其它缓存失效仍与上一遍在途的
//     CS 1 片元作业重叠，Zink 填充（glbench -s fill）偶发读回为 0（多轮实测 10/940、5/300、1/300）并偶发 PLR 读页错误。
//     同包同开机开发板实测：Zink 填充 0x2 下 1/300 读回为 0（494 s），0x50002 下 0/300（493 s，用时相同）；0x50002 下 Vulkan
//     光追用例两架构各 40/40、D3D12 视频 10 位转换循环 0/120，CS 0 与 CS 2 均有 wait-frag 命中。
//   * 不取 0x7（三条子队列都不失效其它缓存）：同一条管线原地改写参数再派发时，计算、片元与光追作业读到上一次派发的旧参数
//     （开发板实测 Vulkan 光追用例 0x7 下 25/40，掩码 0x1、0x2、0x3、0x4、0x6 与 0x50002 都是 40/40）。
//   * 不取只等 CS 0 的 0x10002：同包同开机 Zink 填充下 0x10002 同样 0/300（489 s），与 0x50002 用时相同、没有吞吐优势；但独立
//     计算提交紧接在途片元作业时，CS 2 的 0x233 同样会全局失效其它缓存并与在途 CS 1 重叠（0x50002 实测 CS 2 确有 wait-frag 命中），
//     故一并打开位 18 让 CS 2 也等 CS 1。
#define JS_FLUSH_CLEAN_MASK_DEFAULT 0x50002u
// JobFlushCleanMask 高位移位扩展（位 [23:16]，对应子队列 0..7；一个 CSG 最多 8 条队列，与低 8 位不重叠）：
//   * 缺省 0x50002 已打开位 16 与位 18（CS 0 与 CS 2 失效其它缓存前都等 CS 1）；0x10002 = 仅 CS 0 等 CS 1；0x2 = 不加等待。
#define JS_FRAG_QUEUE_INDEX         1u       // PanVK 片元子队列号（PANVK_SUBQUEUE_FRAGMENT）
#define JS_WAIT_FRAG_MAX_QUEUES     8u       // 单组最多 8 条 CS（RKG_MAX_CS_PER_CSG）
#define JS_FLUSH_WAIT_FRAG_SHIFT    16u
#define JS_FLUSH_WAIT_FRAG_MASK     0x00FF0000u
#define JS_WAIT_SYNC_INSTRS         3u       // MOV48 addr + MOV48 (seqno - 1) + SYNC_WAIT64.gt
CSF_U32 JsFlushOpForQueue(CSF_U32 Op, CSF_U32 CleanMask, CSF_U32 QueueIndex);
// 子队列 QueueIndex 在本配置下是否需要在序言 FLUSH_CACHE2 之前先等片元子队列（CS 1）完成。
// 仅当 QueueIndex < JS_WAIT_FRAG_MAX_QUEUES、QueueIndex ≠ JS_FRAG_QUEUE_INDEX、CleanMask 位 (16 + QueueIndex) 为 1，
// 且 JsFlushOpForQueue(Op, CleanMask, QueueIndex) == JS_FLUSH_OP_FULL 时返回 1，其余返回 0。
int     JsFlushWaitFragForQueue(CSF_U32 Op, CSF_U32 CleanMask, CSF_U32 QueueIndex);
// 按一次提交的队列流顺序（波次按 QueueIndex 严格递增切分，匹配 PanVK 每次命令缓冲按 0/1/2 升序发流的布局）为各条流算
// 等片元同步点，并累加片元子队列的非空入队序号 *FragEnqueuedSeqno：
//   * 同一波次内的各子队列不互相等待（避免同一命令缓冲内 CS 1 与 CS 0/2 双向依赖死锁），只等此前波次或更早提交的 CS 1；
//   * 空流（NonEmpty == 0）既不等待也不抬 *FragEnqueuedSeqno（空流不写环、不抬 Q->Seqno）；
//   * ForceFlush：需要等待的 CS 0，以及同波次里没有需要等待的 CS 0 时的其它等待子队列（如纯计算 CS 2），置 1（把序言刷新号
//     改为 0，免得 CS 1 的 0x033 抢先执行抬高 LATEST_FLUSH 后跳过本波次的 0x233）；同波次已有等待的 CS 0 时，CS 2 保持 0，
//     让 CS 0 的 0x233 抬高 LATEST_FLUSH 后硬件消去 CS 2 重复的刷新。
typedef struct _JS_SUBMIT_WAIT_ITEM {
  CSF_U64  WaitFragSeqno;  // 0 = 不等
  CSF_U32  ForceFlush;     // 1 = 序言刷新号置 0（仅 WaitFragSeqno ≠ 0 时有效）
  CSF_U32  Reserved;
} JS_SUBMIT_WAIT_ITEM;
void    JsPlanSubmitFragWait(const CSF_U32 *QueueIdx, const CSF_U32 *NonEmpty, CSF_U32 Count, CSF_U32 Op, CSF_U32 CleanMask,
                             CSF_U64 *FragEnqueuedSeqno, JS_SUBMIT_WAIT_ITEM *Out);
// 一个作业固定占 JS_INSTRS_PER_JOB 条：序言之外的 9 条加一条装刷新号的 MOV32，余下 6 条可放 FLUSH_CACHE2
#define JS_FLUSH_REPEAT_MAX     6u

// 提交时取的刷新号（JsFlushIdPick 的 Mode）
#define JS_FLUSH_ID_SUBMIT      0u           // 缺省：用户态给 0 时用提交时读到的 LATEST_FLUSH
#define JS_FLUSH_ID_EVERY_JOB   1u           // 用户态给 0 时保持 0：每个作业无条件清理并失效
#define JS_FLUSH_ID_AT_PUSH     2u           // 提交时保持 0，写环时再取（调用者在写环处用 JS_FLUSH_ID_SUBMIT 调一次）
#define JS_FLUSH_ID_MODE_COUNT  3u
// 刷新号里不能出现的位：panthor 的提交核对拒绝这些位不为 0 的刷新号（panthor_sched.c 的 panthor_job_create：
// latest_flush & GENMASK(30, 24)），本驱动的提交核对相同。
#define JS_FLUSH_ID_RESERVED_MASK 0x7F000000u

// ---- 寄存器与掩码（get_job_cs_params、panthor_fw.h CS_FEATURES_*） ---------------------------------------------------
// 由 CSIF 的 cs_reg_count / unpreserved_cs_reg_count / scoreboard 数填 AddrReg、ValReg、WaitAllMask；
// 不合法（寄存器数 ≤ unpreserved、AddrReg + 2 超出、scoreboard 0 或 > 16）→ JS_E_INVAL
int     JsParamsFromCsif(JS_PARAMS *P, CSF_U32 CsRegCount, CSF_U32 UnpreservedRegCount, CSF_U32 ScoreboardCount);
CSF_U32 JsCsFeaturesWorkRegs(CSF_U32 Features);       // CS_FEATURES_WORK_REGS = (features & 0xFF) + 1
CSF_U32 JsCsFeaturesScoreboards(CSF_U32 Features);    // CS_FEATURES_SCOREBOARDS = (features >> 8) & 0xFF

// ---- 指令序列与环 ---------------------------------------------------------------------------------------------------
// prepare_job_instrs（profile_mask = 0）：写 Instrs[0..15]（没有用到的补 0），返回条数 16。
// FlushOp = JS_FLUSH_OP_FULL、FlushRepeat = 0 时与 panthor 逐条相同（11 条有效）。FlushOp 取表外的值按 FULL；
// FlushRepeat 大于 JS_FLUSH_REPEAT_MAX 按 JS_FLUSH_REPEAT_MAX。
// CsStart 与 SyncAddr 只取低 48 位、CsSize 只取低 32 位：立即数之外的位是寄存器号与操作码，不让入参改到它们。
CSF_U32 JsPrepare(const JS_PARAMS *P, CSF_U64 Instrs[JS_INSTRS_PER_JOB]);
// 提交的命令流范围 [Addr, Addr + Size) 是否整个落在 48 位 GPU 地址空间里（Size 可为 0）。提交核对用它拒绝高 16 位
// 不为 0 的 stream_addr：JsPrepare 把地址放进 MOV48 的立即数，高位会落到寄存器号与操作码上。panthor 的提交核对只查
// 对齐（panthor_sched.c 的 panthor_job_create），这一条是本驱动加的。
int     JsStreamRangeOk(CSF_U64 Addr, CSF_U64 Size);
// 一个作业的刷新号。FLUSH_CACHE2 带刷新号 X 时，只有 LATEST_FLUSH 仍等于 X（取号之后还没有发生过刷新）才真的刷新；
// X = 0 无条件刷新。上游的做法是用户态在提交前读 LATEST_FLUSH 寄存器页，一次提交的各个作业用同一个值，panthor 原样
// 放进序言（panthor_sched.c 的 prepare_job_instrs；mesa 的 panthor_kmod_get_flush_id）。本驱动的用户态读不到寄存器页，
// 由内核在收下提交时读一次，等价的前提是取号晚于用户态写完这次提交的数据、早于作业执行。
//   UserId ≠ 0                      → UserId（用户态自己取的号，原样用）
//   Mode = JS_FLUSH_ID_EVERY_JOB、JS_FLUSH_ID_AT_PUSH → 0
//   HwOn = 0（GPU 断电，寄存器不可读）→ 0
//   RegInWindow = 0（寄存器窗口不含 LATEST_FLUSH，GPU 在运行）→ 0
//   RegValue & JS_FLUSH_ID_RESERVED_MASK ≠ 0 → 0（这样的值不当刷新号用）
//   其余                            → RegValue（寄存器读到 0 时就是 0）
// 读不到寄存器的情形一律取 0（无条件刷新），不用 panthor 给用户态的替身页值 1（panthor_device.c 的
// dummy_latest_flush）：取 1 的作业在上电后几乎不会刷新，它正确的前提是"断电到上电之间 GPU 缓存一定被清空过"；
// 取 0 只多刷新一次，不依赖这个前提。窗口不含寄存器时 GPU 在运行，取 1 等于几乎永不刷新，只能取 0。
// Mode 取表外的值按 JS_FLUSH_ID_SUBMIT。
CSF_U32 JsFlushIdPick(CSF_U32 Mode, CSF_U32 UserId, int HwOn, int RegInWindow, CSF_U32 RegValue);
// 在命令流里由 GPU 把 Value 写到 GpuVa（8 字节，不多写）：等此前的任务完成 → 清 L2 与 LSC（拷贝结果先到内存）→
// 存 64 位值 → 等写存完成 → 再清一次（写进的值到内存）。用 P 的 AddrReg（rX:rX+1 放地址）、ValReg（rX+2:rX+3 放值
// 与刷新号）与 WaitAllMask。写 Instrs[0..11]，回条数 12；GpuVa 为 0、不 8 字节对齐或越过 48 位时回 0、不写。
// 不用 SYNC_SET64：同步对象的布局是 64 位值后接 32 位错误状态，SYNC_SET64 还会写 GpuVa + 8，而 monitored fence
// 只有 8 字节。写法与 mesa panvk 写主机可见的 64 位值相同（cs_store64 → 等写存 → cs_flush_caches CLEAN → 等刷新）。
CSF_U32 JsFenceStore(const JS_PARAMS *P, CSF_U64 GpuVa, CSF_U64 Value, CSF_U64 Instrs[JS_FENCE_INSTRS]);
// 环大小合法：4 KiB..64 KiB 且 2 的幂
int     JsRingSizeValid(CSF_U64 RingSize);
// 按取出点本身计的剩余字节数：RingSize − (Insert − Extract)（Insert/Extract 是单调递增的字节偏移，不回绕）；
// Extract > Insert 或已用 > RingSize（不应发生）返回 0。
// 写环判定不用这个值：固件把取出点所在的整个作业计入占用，而且不接受占用等于环长，"剩余不小于作业长度"会放行
// 让固件报 CS_CONFIG_FAULT 的写入。驱动的写环判定是 hwq.h 的 RkgHwqRingPlan。
CSF_U64 JsRingSpace(CSF_U64 RingSize, CSF_U64 Insert, CSF_U64 Extract);
// copy_instrs_to_ringbuf：把 Count 条（8 的倍数）写到环位置 Insert & (RingSize − 1)，到环尾就绕回 0；
// 一律 8 字节对齐的 64 位 volatile 写。返回新的 Insert（= Insert + Count × 8）。写完、更新 input.insert 前的 dsb 由调用者做。
CSF_U64 JsRingWrite(volatile CSF_U64 *Ring, CSF_U64 RingSize, CSF_U64 Insert, const CSF_U64 *Instrs, CSF_U32 Count);
// CS_FAULT：作业 [RingStart, RingEnd) 是否覆盖当前 extract（RingStart ≤ Extract < RingEnd）
int     JsJobCoversExtract(CSF_U64 RingStart, CSF_U64 RingEnd, CSF_U64 Extract);

// ---- 同步对象槽（struct panthor_syncobj_64b，每个队列号一个，JS_SYNCOBJ_STRIDE 字节） -------------------------------
// queue_check_job_completion 的判定：同步对象的 seqno 不小于作业的序号，作业即已完成。每个作业末尾的 SYNC_ADD64 给
// seqno 加 1；队列的软件序号从 1 起，所以一条新队列开始时，它的槽必须是 0。
int     JsJobDone(CSF_U64 SyncSeqno, CSF_U64 JobSeqno);
// 把同步对象页里第 Index 个槽写零（seqno 与 status）。panthor 在建组时把全部槽清零（panthor_sched.c 的
// group_create：memset(group->syncobjs->kmap, 0, …)），此后队列号不换主；本驱动的硬件队列可以在组建成之后拆掉再建，
// 队列号换主时对这一个槽做同样的清零。只做对齐的 8 字节 volatile 写（页是写合并映射）；写后的屏障由调用者做。
void    JsSyncobjSlotReset(volatile CSF_U64 *Page, CSF_U32 Index);

// ---- tiler heap -----------------------------------------------------------------------------------------------------
// chunk 指针编码：(va & ~0xFFF) | (chunk_size >> 12)（chunk 头 next、heap_grow 返回的新 chunk 地址）
CSF_U64 JsHeapChunkEncode(CSF_U64 ChunkVa, CSF_U32 ChunkSize);
// heap context 步长 = ALIGN(32, L2 行大小)，行大小 = 1 << (L2_FEATURES & 0xFF)（开发板 64）
CSF_U32 JsHeapCtxStride(CSF_U32 L2Features);
// TILER_HEAP_CREATE 校验：1 ≤ initial ≤ max_chunks，chunk_size 4 KiB 对齐且 128 KiB..8 MiB
int     JsHeapCheckCreate(CSF_U32 InitialChunks, CSF_U32 ChunkSize, CSF_U32 MaxChunks);
// 由 heap context 地址反算 heap id（panthor_heap_grow 开头）：offset > U32_MAX 或 id ≥ 128 → JS_E_INVAL
int     JsHeapIdFromCtx(CSF_U64 CtxVa, CSF_U64 PoolVa, CSF_U32 Stride, CSF_U32 *HeapId);
// tiler OOM 时读 CS output 的 vt_start/vt_end/frag_end：in_flight = vt_start − frag_end，pending = vt_end − frag_end。
// frag_end > vt_end 或 vt_end ≥ vt_start 是固件给的统计不合理：照 kbase 的 handle_oom_event 取 in_flight = pending = 1、
// 返回 JS_E_INVAL；调用者写出原因后照常按这两个值申请新块，不判队列出错（panthor 在这里判 -EINVAL，两者不同时照 kbase）
int     JsHeapOomEval(CSF_U32 VtStart, CSF_U32 VtEnd, CSF_U32 FragEnd, CSF_U32 *InFlight, CSF_U32 *Pending);
// 能否再分一个 chunk：in_flight > target_in_flight 或 chunk_count ≥ max_chunks → JS_E_NOMEM（回复地址 0）
int     JsHeapGrowAllowed(CSF_U32 InFlight, CSF_U32 TargetInFlight, CSF_U32 ChunkCount, CSF_U32 MaxChunks);
// 不再分 chunk 的原因，按位合并；JS_HEAP_REFUSE_NONE 表示可以分。与 JsHeapGrowAllowed 同一判据，供回复 0 时写日志
#define JS_HEAP_REFUSE_NONE      0u
#define JS_HEAP_REFUSE_MAX       1u  // chunk 数到了 max_chunks：固件转 tiler OOM 异常处理程序（增量渲染）
#define JS_HEAP_REFUSE_INFLIGHT  2u  // 在飞 render pass 超过 target_in_flight：固件先等片元作业放回 chunk
CSF_U32 JsHeapGrowRefusal(CSF_U32 InFlight, CSF_U32 TargetInFlight, CSF_U32 ChunkCount, CSF_U32 MaxChunks);
// 被拒原因是否第一次出现：*Logged 记该 heap 已写过日志的原因位。Reason 含未写过的位时返回 1 并置位，否则返回 0
int     JsHeapRefusalFirst(CSF_U32 *Logged, CSF_U32 Reason);
