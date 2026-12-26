// pfscene.h：页错误与 CS 致命错误现场诊断的纯函数——进程 VM 的映射变更表、命令流里 MOVE48 立即数的目标、
// PanVK 子队列上下文的时间戳链与节点邻近的缓存行。
// 文档：KMD-RCV-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 pfplan.h：不引用 ntddk.h 与 render.h，内核（vm.c、submit.c）与主机单测（test/hosttest_sched.c）编同一份；
// 定宽整数取 rk3588gpu_wddm.h 的双模式定义。这里只做记录与判定：不访问锁、不读写寄存器、不分配内存、不读 GPU 内存。
// 锁与 IRQL 由调用方负责（vm.c 的映射变更表在一把只保护该表的自旋锁下调用这里的函数）。
// 用途与行格式见 docs/kmd/recovery/page-faults/design.md 与 reference.md。
#pragma once

#include "rk3588gpu_wddm.h"

// ---- 映射变更表（每个进程 VM 一份环形表） --------------------------------------------------------------------------
// 叶级 UPDATE_PAGE_TABLE 执行时记一条：GPU VA 区间、映射还是解除、分配序号、时刻与当时节点 0 最后完成的 fence。
// 表满时覆盖最旧的一条。页错误时按出错地址查"覆盖它的最新一条"与"覆盖它的最近一次解除"。
#define RKG_PFS_HIST_LEN   256u

typedef struct _RKG_PFS_HIST_REC {
  uint64_t Va;          // 区间起点（FirstPteVirtualAddress）
  uint64_t End;         // 区间终点（右开：Va + 项数 × 4 KiB）
  uint64_t Time100ns;   // 执行时刻（GpuNow100ns，与日志行首的时刻同一个钟）
  uint32_t AllocSeq;    // 分配序号（RKG_ALLOC.Seq）；没有分配或不是本驱动的分配为 0
  uint32_t Fence;       // 执行时节点 0 最后上报完成的 fence（GPU_DEVICE.LastCompletedFenceId）
  uint32_t Unmap;       // 0 = 映射（第一项 Valid = 1），1 = 解除（第一项 Valid = 0）
  uint32_t Reserved;
} RKG_PFS_HIST_REC;

typedef struct _RKG_PFS_HIST {
  uint32_t         Next;                      // 下一条写入的下标
  uint32_t         Count;                     // 表中有效条数（到 RKG_PFS_HIST_LEN 后不再增加）
  uint64_t         Total;                     // 累计写入条数（含已被覆盖的）
  RKG_PFS_HIST_REC Rec[RKG_PFS_HIST_LEN];
} RKG_PFS_HIST;

// 写一条，返回它的下标。表满时覆盖最旧的一条。
uint32_t RkgPfsHistPush(RKG_PFS_HIST *H, const RKG_PFS_HIST_REC *R);

// 最新一条的下标；表空时 -1。
int32_t  RkgPfsHistNewest(const RKG_PFS_HIST *H);

// 最旧一条的下标；表空时 -1。
int32_t  RkgPfsHistOldest(const RKG_PFS_HIST *H);

// 从最新一条往前找区间覆盖 Va（Va ≤ 地址 < End）的记录：*Latest = 覆盖它的最新一条，*LastUnmap = 覆盖它的最近一次解除；
// 没有时为 -1。
void     RkgPfsHistFind(const RKG_PFS_HIST *H, uint64_t Va, int32_t *Latest, int32_t *LastUnmap);

// ---- 解除映射表（每个进程 VM 一份环形表，只收解除） ------------------------------------------------------------------
// 映射变更表每次叶级更新都记一条，增删频繁的进程里 256 条只覆盖几百毫秒。12-26 文明 6 的页错误：出错地址在 0.75 s 前
// 已解除，期间该进程有 682 次叶级解除、399 次映射，256 条只覆盖 184 ms，归属行因此写成"从没解除过"。这张表只收解除
// （与映射变更表同一条记录、同一把锁），1024 条在那次的解除频度（约 900 次/秒）下约覆盖 1.1 s。页错误时按出错地址查
// 覆盖它的最近一次解除；Total 不超过表长时表里是 VM 建立以来的全部解除。
#define RKG_PFS_UNMAP_LEN  1024u

typedef struct _RKG_PFS_UNMAPS {
  uint32_t         Next;                      // 下一条写入的下标
  uint32_t         Count;                     // 表中有效条数（到 RKG_PFS_UNMAP_LEN 后不再增加）
  uint64_t         Total;                     // 累计写入条数（含已被覆盖的）
  RKG_PFS_HIST_REC Rec[RKG_PFS_UNMAP_LEN];
} RKG_PFS_UNMAPS;

// 写一条解除，返回它的下标；R->Unmap 不是 1 时不写，返回 RKG_PFS_UNMAP_LEN。表满时覆盖最旧的一条。
uint32_t RkgPfsUnmapPush(RKG_PFS_UNMAPS *U, const RKG_PFS_HIST_REC *R);

// 最旧一条的下标；表空时 -1。
int32_t  RkgPfsUnmapOldest(const RKG_PFS_UNMAPS *U);

// 从最新一条往前找区间覆盖 Va（Va ≤ 地址 < End）的解除，返回下标；没有时 -1。
int32_t  RkgPfsUnmapFind(const RKG_PFS_UNMAPS *U, uint64_t Va);

// ---- 命令流里 MOVE48 的目标 ---------------------------------------------------------------------------------------
// MOVE48 的编码：操作码在位 [63:56]（= 1），目的寄存器在位 [55:48]，立即数在位 [47:0]
// [参考: mesa/src/panfrost/genxml/v10.xml:511, 561-565]；driver/jobseq.c 的 JsPrepare 用同一编码。
// 立即数小于 RKG_PFS_MOV48_MIN 的（计数、标志一类的小常数）不视为地址。
#define RKG_PFS_MOV48_OP     1u
#define RKG_PFS_MOV48_MIN    0x1000ull
#define RKG_PFS_TARGETS_MAX  32u

#define RKG_PFS_SRC_STREAM   0u   // 出错作业的用户流
#define RKG_PFS_SRC_INIT     1u   // 同一队列的初始化流

typedef struct _RKG_PFS_TARGET {
  uint64_t Va;          // 立即数
  uint32_t Reg;         // 目的寄存器
  uint32_t Word;        // 首次出现的字下标（从所在流的起点算，字节偏移 = Word × 8）
  uint32_t Src;         // RKG_PFS_SRC_*
  uint32_t Reserved;
} RKG_PFS_TARGET;

// 扫 Words[0..N)，把立即数不小于 RKG_PFS_MOV48_MIN 的 MOVE48 按首次出现的次序追加到 Out[Have..Max)，与 Out[0..Have)
// 已有的去重（只按立即数比较）。返回追加之后的个数（不超过 Max）。两段流分两次调用，第二次的 Have 取第一次的返回值。
uint32_t RkgPfsMov48Targets(const uint64_t *Words, uint32_t N, uint32_t Src, RKG_PFS_TARGET *Out, uint32_t Have,
                            uint32_t Max);

// ---- PanVK 子队列上下文与时间戳查询节点链（取证读法） -----------------------------------------------------------
// 这是对 PanVK 当前结构的取证读法，驱动不依赖它工作；PanVK 的结构变了，这里的常量要同步改。
// 来处（mesa 树 src/panfrost/vulkan/csf/panvk_cmd_buffer.h）：
//   - 子队列上下文的地址在寄存器 PANVK_CS_REG_SUBQUEUE_CTX_START（cs_subqueue_ctx_reg）。PAN_ARCH < 12 时是 90，
//     PAN_ARCH ≥ 12 时是 122；本板 Mali-G610 是 v10，取 90。队列的第一次提交用 MOVE48 r90 装入上下文地址。
//   - struct panvk_cs_subqueue_context：syncobjs（+0x00）、iter_sb 与 last_error（+0x08）、reg_dump_addr（+0x10）、
//     render.desc_ringbuf（+0x18，24 字节）、tiler_heap（+0x30）、geom_buf（+0x38）、oq_chain（+0x40）、
//     stats_chain（+0x50）、ts_chain（+0x60）、ts_done_chain（+0x70）。每条链是 struct cs_single_link_list
//     {head, tail}（src/panfrost/genxml/cs_builder.h）。stats_chain 是本树加的一条，上游没有，上游的 ts_chain 在 +0x50。
//   - struct panvk_cs_timestamp_query：node.next（+0x00）、reports（+0x08）、avail（+0x10），共 24 字节。
#define RKG_PFS_CTX_REG        90u     // 装子队列上下文地址的寄存器号（v10）
#define RKG_PFS_CTX_BYTES      128u    // 上下文读 128 字节，覆盖两条时间戳链
#define RKG_PFS_CTX_TS         0x60u   // render.ts_chain {head, tail}
#define RKG_PFS_CTX_TS_DONE    0x70u   // render.ts_done_chain {head, tail}
#define RKG_PFS_NODE_WORDS     3u      // 时间戳查询节点：next、reports、avail
#define RKG_PFS_NODE_BYTES     (RKG_PFS_NODE_WORDS * 8u)
#define RKG_PFS_CHAIN_MAX      4u      // 每条链最多顺读的节点数
#define RKG_PFS_LINE_BYTES     64u     // 缓存行
#define RKG_PFS_LINE_WORDS     (RKG_PFS_LINE_BYTES / 8u)
#define RKG_PFS_DUMP_LINES_MAX 16u     // 出错时每次转储最多读的节点邻近行
#define RKG_PFS_PRE_LINES_MAX  (RKG_PFS_TARGETS_MAX * 2u)   // 提交前快照：每个目标两行

// 目标是不是子队列上下文：来自初始化流、目的寄存器是 RKG_PFS_CTX_REG。是返回 1。
int      RkgPfsIsCtxTarget(const RKG_PFS_TARGET *T);

// T[0..N) 里第一个子队列上下文目标的下标；没有时 -1。
int32_t  RkgPfsFindCtx(const RKG_PFS_TARGET *T, uint32_t N);

typedef struct _RKG_PFS_CHAIN {
  uint64_t Head;
  uint64_t Tail;
} RKG_PFS_CHAIN;

// 从 128 字节的上下文（16 个小端字）取两条链的 head 与 tail。
void     RkgPfsCtxChains(const uint64_t *Ctx, RKG_PFS_CHAIN *Ts, RKG_PFS_CHAIN *TsDone);

// 顺链读节点用的读函数：从 Va 读 Words 个字到 W，返回读到的字数（读不到的页之后不算）。内核里是按进程页表读物理内存，
// 单测里是一张内存表；本文件的函数自己不读内存。
typedef uint32_t (*RKG_PFS_READ)(void *Arg, uint64_t Va, uint64_t *W, uint32_t Words);

typedef struct _RKG_PFS_NODE {
  uint64_t Va;
  uint64_t W[RKG_PFS_NODE_WORDS];   // next、reports、avail
} RKG_PFS_NODE;

#define RKG_PFS_WALK_END       0u   // 读到 next = 0
#define RKG_PFS_WALK_LOOP      1u   // next 指向已读过的节点（防环）
#define RKG_PFS_WALK_UNMAPPED  2u   // 节点读不到（没有映射，或地址不按 8 字节对齐）
#define RKG_PFS_WALK_LIMIT     3u   // 读满 Max 个，next 仍不为 0

// 从 Head 起顺 next 读最多 Max 个节点到 Out，返回读到的个数。*Stop 是停下的原因（RKG_PFS_WALK_*），*StopVa 是停下时
// 要读的那个地址（END 时为 0）。Head 为 0 时返回 0、*Stop = END。
uint32_t RkgPfsChainWalk(uint64_t Head, RKG_PFS_READ Read, void *Arg, RKG_PFS_NODE *Out, uint32_t Max, uint32_t *Stop,
                         uint64_t *StopVa);

// 出错时节点邻近的行：从"节点首字节所在行的前一行"到"节点末字节（Va + Bytes − 1）所在行"，含两端，按 64 字节对齐；
// 追加到 Lines[Have..Max)，与已有的去重。首字节在第 0 行时没有前一行，从第 0 行起。返回追加之后的行数。
uint32_t RkgPfsNodeLines(uint64_t Va, uint32_t Bytes, uint64_t *Lines, uint32_t Have, uint32_t Max);

// 提交前快照的行：每个目标所在的 64 字节行与后一行，按目标次序追加、去重，最多 Max 行。返回行数。
uint32_t RkgPfsTargetLines(const RKG_PFS_TARGET *T, uint32_t N, uint64_t *Lines, uint32_t Max);

// ---- PanVK 片元一侧的诊断记录 frag_diag（取证读法） ------------------------------------------------------------
// Vulkan 驱动的判别实验 frag_sync_log 打开时由 GPU 写入，关时全是 0。来处（PanVK 实验分支的
// src/panfrost/vulkan/csf/panvk_frag_diag.h；基线 mesa 树不含该文件）：
//   - 位置：队列的用户态同步对象数组之后的一行，syncobjs + 0x40（PANVK_FRAG_DIAG_OFFSET）。同步对象数组的地址是
//     子队列上下文的第一个字，三条子队列（顶点与分块、片元、计算）的上下文里是同一个值，所以不论转储的是哪一条
//     子队列，都从它的上下文第一个字找到同一行。CS 致命错误的转储只含报错的那一条子队列：片元作业出错时报 CS 致命
//     错误的可以是计算子队列（开发板实测：上下文 0x1fffda500 是计算子队列的，片元与顶点分块子队列的上下文不在转储里），
//     所以这一行不放在某一条子队列的上下文里。
//   - 数组里三个同步对象各 16 字节（seqno、status），只占 0x00～0x2f；这一行单独占 0x40～0x7f，在数组已有的
//     192 字节分配之内。
//   - 字段：vt_passes（+0x0，32 位，顶点与分块流进入结束分块的遍数，在这一遍的信号发出之前加一）、frag_passes
//     （+0x4，32 位，片元流通过等待的遍数，含只清屏的渲染通道）、vt_sync_point（+0x8，片元流最近一次等分块完成的
//     门限）、vt_seqno（+0x10，最近一次等完之后读到的顶点与分块同步对象序号）、frag_tiled_passes（+0x18，32 位，
//     片元流通过等待的遍数，只数有分块的渲染通道），其后是保留区。门限正确时 frag_tiled_passes 不大于 vt_passes。
#define RKG_PFS_SYNC_OBJ_BYTES   16u     // 一个用户态同步对象（struct panvk_cs_sync64）
#define RKG_PFS_SYNC_COUNT       3u      // 顶点与分块、片元、计算
#define RKG_PFS_SYNC_ALLOC       192u    // 数组的分配：每个同步对象按 64 字节对齐
#define RKG_PFS_SYNC_FRAG_DIAG   0x40u   // frag_diag 那一行，从数组起点算

RKGPU_W_STATIC_ASSERT(RKG_PFS_SYNC_COUNT * RKG_PFS_SYNC_OBJ_BYTES <= RKG_PFS_SYNC_FRAG_DIAG,
                      "the user sync objects must end before the frag_diag line");
RKGPU_W_STATIC_ASSERT(RKG_PFS_SYNC_FRAG_DIAG % RKG_PFS_LINE_BYTES == 0u, "frag_diag must start on a 64-byte line");
RKGPU_W_STATIC_ASSERT(RKG_PFS_SYNC_FRAG_DIAG + RKG_PFS_LINE_BYTES <= RKG_PFS_SYNC_ALLOC,
                      "frag_diag must stay inside the sync object allocation");

typedef struct _RKG_PFS_FRAG_DIAG {
  uint32_t VtPasses;          // vt_passes
  uint32_t FragPasses;        // frag_passes
  uint64_t WaitPoint;         // vt_sync_point
  uint64_t VtSeqno;           // vt_seqno
  uint32_t FragTiledPasses;   // frag_tiled_passes
  uint32_t Reserved;
} RKG_PFS_FRAG_DIAG;

// 由子队列上下文的第一个字（同步对象数组的地址）求 frag_diag 那一行的地址。第一个字不像地址（不按 8 字节对齐，或
// 小于 RKG_PFS_MOV48_MIN）时返回 0，调用方按读不到处理。
uint64_t RkgPfsFragDiagVa(uint64_t Syncobjs);

// 从这一行（8 个小端字）取五个字段。
void     RkgPfsFragDiagDecode(const uint64_t *Line, RKG_PFS_FRAG_DIAG *D);

// ---- PanVK 片元作业开始时的快照环 plist_snap（取证读法） -------------------------------------------------------------
// Vulkan 驱动的判别实验 frag_plist_snap 打开时由 GPU 写入（PanVK 实验分支的 src/panfrost/vulkan/csf/panvk_frag_diag.h 的
// panvk_frag_plist_snap_hdr / _slot）：片元流等完分块之后、发出片元作业之前，把这一遍的平铺器上下文（128 字节）与它的
// 分块指针表开头 128 字节抄进一个槽，按写入次序在 8 个槽里轮换。片元流发出片元作业之后不等它做完就往下走（只在换
// 迭代槽时同步等下一个槽，共 5 个），出错时前面最多约 5 遍还在跑，8 个槽够留住出错那一遍。
//   - 位置：同步对象数组同一块分配里 frag_diag 之后。syncobjs + 0x80 是头（一行），syncobjs + 0xc0 起 8 个槽，每槽
//     0x140 字节，止于 +0xac0。标志关时数组的分配只有 192 字节：+0x80 那一行在分配之内但 magic 对不上，各槽不读。
//   - 头：magic（+0x0，0x4e534c50 "PLSN"）、count（+0x4，片元流做过的快照次数）、next（+0x8，下一次写的槽号）、
//     slots（+0xc，8）、slot_bytes（+0x10，0x140），其余为 0。三项对得上才认。
//   - 槽：seq（+0x0，写这一槽时的 count，从 1 起；0 = 没写过）、state（+0x4，RKG_PFS_PSNAP_*）、tiler_ctx（+0x8）、
//     ctx（+0x40，平铺器上下文 16 个字）、table（+0xc0，分块指针表开头 16 个字，state 为 READ 时才有）。
//   - 读表条件：Polygon List 低 32 位不为 0、高 32 位正好是 0x00080000（命令流没有与运算，读不了带标志的 64 位地址），
//     表地址是 Polygon List 的低 32 位。
//   - 读法：出错的片元流平铺器上下文（cs1 tiler ctx 行）对应 tiler_ctx 相同、seq 最大的槽；它的 table 与出错时
//     Polygon List 处的内存逐字相同说明片元作业开始时表就已是这样，不同说明开始之后被改写或分块器之后才写到。
#define RKG_PFS_SYNC_PSNAP        0x80u         // 头，从数组起点算
#define RKG_PFS_PSNAP_SLOT0       0xC0u         // 第 0 槽，从数组起点算
#define RKG_PFS_PSNAP_MAGIC       0x4E534C50u
#define RKG_PFS_PSNAP_SLOTS       8u
#define RKG_PFS_PSNAP_SLOT_BYTES  0x140u
#define RKG_PFS_PSNAP_SLOT_WORDS  (RKG_PFS_PSNAP_SLOT_BYTES / 8u)
#define RKG_PFS_PSNAP_SPAN_WORDS  16u           // ctx 与 table 各 128 字节
#define RKG_PFS_PSNAP_CTX_WORD    8u            // 槽里 ctx 的起点（64 位字下标，+0x40）
#define RKG_PFS_PSNAP_TABLE_WORD  24u           // 槽里 table 的起点（+0xc0）
#define RKG_PFS_PSNAP_PRIV_WORD   12u           // 平铺器上下文的 64 位字 12：Private state 的 32 位字 24～25
#define RKG_PFS_PSNAP_PLIST_HI    0x00080000u   // 读表时 Polygon List 高 32 位的值
#define RKG_PFS_PSNAP_NO_LIST     0u            // Polygon List 低 32 位为 0，没有读表
#define RKG_PFS_PSNAP_READ        1u            // 读了表头 128 字节
#define RKG_PFS_PSNAP_SKIPPED     2u            // 高 32 位不是 0x00080000，没有读表
#define RKG_PFS_PSNAP_WRITING     3u            // 正在写：序号已记，内容未写完（出错时片元流停在快照中途）
#define RKG_PFS_PSNAP_CTX_MAX     12u           // 报错的流与同组另两条流，各至多 RKG_PFS_TILER_MAX 个

RKGPU_W_STATIC_ASSERT(RKG_PFS_SYNC_FRAG_DIAG + RKG_PFS_LINE_BYTES <= RKG_PFS_SYNC_PSNAP,
                      "the plist_snap header must start after the frag_diag line");
RKGPU_W_STATIC_ASSERT(RKG_PFS_PSNAP_SLOT0 == RKG_PFS_SYNC_PSNAP + RKG_PFS_LINE_BYTES,
                      "the plist_snap slots must follow the 64-byte header line");
RKGPU_W_STATIC_ASSERT(RKG_PFS_PSNAP_TABLE_WORD * 8u + RKG_PFS_PSNAP_SPAN_WORDS * 8u == RKG_PFS_PSNAP_SLOT_BYTES &&
                        RKG_PFS_PSNAP_CTX_WORD * 8u == 0x40u,
                      "the plist_snap slot layout must match panvk_frag_plist_snap_slot");
RKGPU_W_STATIC_ASSERT(RKG_PFS_PSNAP_SLOT0 + RKG_PFS_PSNAP_SLOTS * RKG_PFS_PSNAP_SLOT_BYTES == 0xAC0u,
                      "the plist_snap slots must end at +0xac0 (PANVK_FRAG_SYNCOBJS_ALLOC)");

typedef struct _RKG_PFS_PSNAP_HDR {
  uint32_t Magic;
  uint32_t Count;
  uint32_t Next;
  uint32_t Slots;
  uint32_t SlotBytes;
} RKG_PFS_PSNAP_HDR;

typedef struct _RKG_PFS_PSNAP_SLOT {
  uint32_t Seq;           // 0 = 没写过
  uint32_t State;         // RKG_PFS_PSNAP_*
  uint64_t TilerCtx;
  uint64_t PolygonList;   // 快照里平铺器上下文的字 0～1（原文）
  uint64_t TableVa;       // State 为 READ 时是 Polygon List 的低 32 位（快照读表的地址），否则 0
} RKG_PFS_PSNAP_SLOT;

// 出错时转储里各条流的片元平铺器上下文地址（去重，至多 RKG_PFS_PSNAP_CTX_MAX 个），快照环按它挑槽。
typedef struct _RKG_PFS_CTX_SET {
  uint32_t N;
  uint64_t Va[RKG_PFS_PSNAP_CTX_MAX];
} RKG_PFS_CTX_SET;

// 由子队列上下文的第一个字（同步对象数组的地址）求快照头的地址；不像地址时返回 0（同 RkgPfsFragDiagVa）。
uint64_t RkgPfsPsnapVa(uint64_t Syncobjs);
// 第 Slot 槽的地址；Syncobjs 不像地址或 Slot 不小于 RKG_PFS_PSNAP_SLOTS 时返回 0。
uint64_t RkgPfsPsnapSlotVa(uint64_t Syncobjs, uint32_t Slot);
// 头一行（8 个小端字）解成 *H；magic、槽数与槽大小都对得上返回 1，否则返回 0（标志关或不是这份记录）。
uint32_t RkgPfsPsnapHdrDecode(const uint64_t *Line, RKG_PFS_PSNAP_HDR *H);
// 一个槽（RKG_PFS_PSNAP_SLOT_WORDS 个小端字）解成 *S。
void     RkgPfsPsnapSlotDecode(const uint64_t *W, RKG_PFS_PSNAP_SLOT *S);
// state 的名字：no list、read、skipped、writing；别的值返回 "?"。
const char *RkgPfsPsnapStateName(uint32_t State);
// A[0..N) 与 B[0..N) 逐字比较，第 i 个字不同则置位 i（N 至多 32）。
uint32_t RkgPfsWordsDiffMask(const uint64_t *A, const uint64_t *B, uint32_t N);
// 置位的个数。
uint32_t RkgPfsBitCount(uint32_t M);
// S[0..N) 里 TilerCtx 等于 Ctx 且写过（Seq 不为 0）的槽中 Seq 最大的槽号；*Matches 是这样的槽数。没有时返回 N。
uint32_t RkgPfsPsnapPick(const RKG_PFS_PSNAP_SLOT *S, uint32_t N, uint64_t Ctx, uint32_t *Matches);
// 把 Va 加进 *Set：0 与已有的不加，满了不加。返回加完之后的个数。
uint32_t RkgPfsCtxSetAdd(RKG_PFS_CTX_SET *Set, uint64_t Va);

// ---- 一遍渲染的平铺器上下文（取证读法） ---------------------------------------------------------------------------
// 片元作业经帧缓冲描述符找到平铺器上下文，再按其中的 Polygon List 读分块指针表与多边形列表；页错误的请求者是读多边形
// 列表的 plr 时，要看的就是这一份上下文。来处（mesa 树 src/panfrost/genxml/v10.xml 与 src/panfrost/vulkan/csf/）：
//   - 子队列与 CS 号：PanVK 建组时按 PANVK_SUBQUEUE_VERTEX_TILER（0）、FRAGMENT（1）、COMPUTE（2）的次序给出队列，
//     内核按同一次序建 CS，所以 CS 0 是顶点与分块流，CS 1 是片元流。
//   - 顶点与分块流：寄存器 r40 是 IDVS 的 TILER_CTX（enum "IDVS SR"）。命令缓冲不带 SIMULTANEOUS_USE 时，
//     panvk_vX_cmd_draw.c 的 get_tiler_desc 用 MOVE48 把本遍的平铺器上下文地址装进它（带时从描述符环装入，不是 MOVE48，
//     这里读不到）。
//   - 片元流：寄存器 r40 是 FRAGMENT 的 FBD_POINTER（enum "FRAGMENT SR"）。issue_fragment_jobs 不复制描述符时用 MOVE48
//     装入"帧缓冲描述符地址 | 标志"；struct "Framebuffer pointer" 的 Pointer 从位 6 起，低 6 位是标志。帧缓冲描述符
//     （struct "Framebuffer Parameters"）的 32 位字 14～15 是平铺器上下文地址（field "Tiler"），即第一行的第 8 个 64 位字。
//   - 平铺器上下文（struct "Tiler Context"，128 字节，64 字节对齐）第一行的 32 位字 0～13：Polygon List（字 0～1）、
//     Hierarchy Mask（字 2 位 0～12）、Sample Pattern（字 2 位 13～15）、FB Width / FB Height（字 3，各存"值 − 1"）、
//     Layer count（字 4 位 0～7，存"值 − 1"）、Layer offset（字 4 位 8～16，有符号）、Heap（字 6～7，堆描述符地址）、
//     Geometry buffer size（字 8 位 0～11，以 4 KiB 为单位）、Geometry buffer（字 8～9 位 12 起，4 KiB 对齐的地址）、
//     Completed top（字 10～11）、Completed bottom（字 12～13）。字 5 是 PanVK 从模板拷来的不透明字，只随原文写出。
#define RKG_PFS_CS_VT           0u      // 顶点与分块子队列的 CS 号
#define RKG_PFS_CS_FRAG         1u      // 片元子队列的 CS 号
#define RKG_PFS_TILER_CTX_REG   40u     // 顶点与分块流：IDVS SR TILER_CTX
#define RKG_PFS_FBD_PTR_REG     40u     // 片元流：FRAGMENT SR FBD_POINTER
#define RKG_PFS_FBD_FLAG_BITS   0x3Full // 帧缓冲描述符指针的低 6 位标志
#define RKG_PFS_FBD_TILER_WORD  7u      // 帧缓冲描述符第一行里平铺器上下文地址的 64 位字下标（32 位字 14～15）
#define RKG_PFS_TILER_MAX       4u      // 每条流最多跟的平铺器上下文个数（一次提交里的渲染通道一般只有一两个）
RKGPU_W_STATIC_ASSERT(RKG_PFS_PSNAP_CTX_MAX >= 3u * RKG_PFS_TILER_MAX,
                      "the plist_snap context set must hold the tiler contexts of three streams");
#define RKG_PFS_PLIST_LINES     2u      // Polygon List 指向处读几行（64 字节一行），够看分块指针表的开头
// Polygon List 之下再读几行（-80、-40 两行）。依据是开发板两次现场（D、P）：按分块指针区开头
// 那串 16 字节记录的步长往回推，出错地址正好是往回第 5 条记录（Polygon List 之下 0x50 字节）第一个字的低 48 位
// 向下取整到 128 字节 [推断]。这两行读出来就能核对这一格。
#define RKG_PFS_PLIST_BELOW_LINES 2u
// GPU 虚拟地址 48 位（qai.c 的 VirtualAddressBitCount）。分块器写进 Polygon List 的值高 16 位不是地址：开发板两次
// 页错误现场原文 00080000009f5480、00080000007e4680，高 16 位都是 0008，低 48 位都落在本遍 completed_top 那一块里
// （0x800000、0x600000 各 2 MiB）。高位的含义没有参考（genxml v10 把这个字段记作 64 位地址），只照原文写出。
#define RKG_PFS_VA_MASK         0x0000FFFFFFFFFFFFull
// 多边形列表区的逐字分类：从 Polygon List 的地址读到它所在块的块尾（块取自 completed_top / completed_bottom），
// 至多这么多字节。开发板实测 2 MiB 块里到块尾的距离是 0xab80、0x1b980 字节，256 KiB 都盖得住；读的是物理内存、不清缓存。
#define RKG_PFS_PLIST_SCAN_MAX  (256u * 1024u)
#define RKG_PFS_PLIST_OTHER_MAX 4u      // 分类为"其它"的字最多记前几个的偏移与原文
#define RKG_PFS_PLIST_END_TOP   0u      // 扫到 completed_top 那一块的块尾
#define RKG_PFS_PLIST_END_BOTTOM 1u     // 扫到 completed_bottom 那一块的块尾
#define RKG_PFS_PLIST_END_CAP   2u      // 两块都不含它，或块尾超出上限：扫 RKG_PFS_PLIST_SCAN_MAX 字节

typedef struct _RKG_PFS_TILER_CTX {
  uint64_t PolygonList;     // 原文（字 0～1）
  uint64_t PolygonListVa;   // 低 48 位：读多边形列表用这个地址
  uint64_t Heap;
  uint64_t GeomBuf;
  uint64_t CompletedTop;
  uint64_t CompletedBottom;
  uint32_t GeomBufSize;     // 字节
  uint32_t HierMask;
  uint32_t SamplePattern;
  uint32_t FbWidth;         // 已加 1
  uint32_t FbHeight;        // 已加 1
  uint32_t LayerCount;      // 已加 1
  int32_t  LayerOffset;
  uint32_t PolygonListHigh; // Polygon List 的高 16 位（位 63:48）
} RKG_PFS_TILER_CTX;

// 堆描述符（genxml v10 struct "Tiler Heap"，32 字节）：字 1 Size，字 2～3 Base，字 4～5 Bottom，字 6～7 Top。PanVK 的
// init_tiler 写 base = 首块、bottom = base + 64、top = base + size。
typedef struct _RKG_PFS_HEAP_DESC {
  uint64_t Base;
  uint64_t Bottom;
  uint64_t Top;
  uint32_t Size;
  uint32_t Reserved;
} RKG_PFS_HEAP_DESC;

// 多边形列表区的逐字分类结果。InPass：低 48 位落在 completed_top 或 completed_bottom 解出的块里（块头链与本遍块内
// 的指针）；InCurrent：落在堆描述符的当前块（base 起 size 字节）里，本遍的数据也可能在这一块（开发板该包
// D 段：completed 是 0x800000 → 0x400000，当前块 0x600000 已用 1.2 MiB），上一版把它们算进了"其它"；Other：不是 0、
// 也不在这三块里（别的块、用户内存、不是指针的数据，或不是地址的值）。
typedef struct _RKG_PFS_PLIST_SCAN {
  uint32_t Zero;
  uint32_t InPass;
  uint32_t InCurrent;
  uint32_t Other;
  uint32_t Shown;                                     // OtherOff / OtherVal 里记了几个
  uint32_t OtherOff[RKG_PFS_PLIST_OTHER_MAX];         // 相对 Polygon List 地址的字节偏移
  uint64_t OtherVal[RKG_PFS_PLIST_OTHER_MAX];         // 原文
} RKG_PFS_PLIST_SCAN;

// 子队列 Cs 的流里装平铺器上下文（CS 0）或帧缓冲描述符指针（CS 1）的寄存器号；别的子队列没有，返回 0。
uint32_t RkgPfsTilerSrcReg(uint32_t Cs);
// 扫 Words[0..N)，把目的寄存器是 Reg、立即数不小于 RKG_PFS_MOV48_MIN 的 MOVE48 按首次出现的次序去重写进 Out[0..Max)
// （Src 记 RKG_PFS_SRC_STREAM）。*Dropped 是 Out 写满之后又遇到的、与 Out 里各值都不同的这类 MOVE48 条数（它们之间
// 不去重）。返回写进的个数。与 RkgPfsMov48Targets 分开：后者不分寄存器、最多 32 个，长的顶点与分块流里要找的那一个
// 可能排不进去。
uint32_t RkgPfsMov48RegTargets(const uint64_t *Words, uint32_t N, uint32_t Reg, RKG_PFS_TARGET *Out, uint32_t Max,
                               uint32_t *Dropped);
// 帧缓冲描述符指针（带标志）去掉低 6 位，得到描述符地址。
uint64_t RkgPfsFbdVa(uint64_t Ptr);
// 从平铺器上下文的第一行（8 个小端字）取字 0～13 的字段。
void     RkgPfsTilerCtxDecode(const uint64_t *Line, RKG_PFS_TILER_CTX *D);
// 堆描述符的前 4 个小端字解成 Size、Base、Bottom、Top。
void     RkgPfsHeapDescDecode(const uint64_t *W, RKG_PFS_HEAP_DESC *H);
// 块指针（块地址 | 块大小 >> 12，与 jobseq.h 的 JsHeapChunkEncode 相同；completed_top/bottom 与块头的 next 都是这种
// 编码）解成块地址与字节数。Enc 为 0 或大小为 0 时 *Base、*Size 都是 0、返回 0；否则返回 1。
uint32_t RkgPfsChunkSpan(uint64_t Enc, uint64_t *Base, uint64_t *Size);
// 多边形列表区的扫描终点：Polygon List 地址落在 completed_top（先）或 completed_bottom 解出的块里，且到块尾不超过
// RKG_PFS_PLIST_SCAN_MAX 时，终点是块尾；否则是地址加 RKG_PFS_PLIST_SCAN_MAX。*How 是 RKG_PFS_PLIST_END_*，*ChunkBase
// 是所在块的地址（END_CAP 时为 0）。返回终点。Polygon List 地址为 0 时返回 0。
uint64_t RkgPfsPlistScanEnd(const RKG_PFS_TILER_CTX *D, uint32_t *How, uint64_t *ChunkBase);
// 把从 Polygon List 地址起字节偏移 Off 处读到的 W[0..N) 逐字分类，累加进 *S（调用方先清零 *S）。H 是堆描述符，
// 读不到时传 NULL（不分出 InCurrent）。
void     RkgPfsPlistScanAdd(RKG_PFS_PLIST_SCAN *S, const RKG_PFS_TILER_CTX *D, const RKG_PFS_HEAP_DESC *H, const uint64_t *W,
                            uint32_t N, uint32_t Off);

// ---- 出错地址的来源：哪个字被 PLR 当成了指针 ------------------------------------------------------------------------
// 开发板两次现场（D、P）的分块指针区开头是同一种 16 字节
// 记录，例如 D 的 e40001d898041c86 3f00010463800000、e40001da98041daa 3f40010463800000……：第一个字逐条加 0x2_0000_0124，
// 第二个字位 57:54 是 4 位循环计数、进位到位 22 起。此前各包的两族出错地址都能由这种记录的字按下面的掩码得到：
//   - 低 32 位 0x9802xxxx～0x9804xxxx 的一族：第一个字的低 48 位向下取整到 128 字节。D 往回推第 5 条记录是
//     e40001ce980416d2，取出来正是出错地址 0x1ce98041680；P 按第二份现场推出 e40001ce98034b4a，正是 0x1ce98034b00；
//   - 0x1046xxxxxxx 的一族（4 MiB 对齐）：第二个字的低 48 位，例如 3f00010463800000 → 0x10463800000。
// 所以高 16 位与低 7 位不是地址，按这个掩码比 [推断，无参考；记录是什么数据没有查明]。现场扫描（PfScan）此前按 64
// 位原值比，这种字带着高位，永远不会命中，"hits 0" 不说明出错地址不在内存里。
#define RKG_PFS_PLR_PTR_MASK      0x0000FFFFFFFFFF80ull
#define RKG_PFS_PLIST_SRC_MAX     4u            // 来源命中最多记前几处
#define RKG_PFS_PLIST_CHUNKS      8u            // 本遍的块链与当前块最多列几块
#define RKG_PFS_PLIST_SRC_BYTES_MAX (8u * 1024u * 1024u)   // 来源搜索一共最多读这么多字节（开发板一次是 3 块 × 2 MiB）

typedef struct _RKG_PFS_PLIST_SRC {
  uint32_t Hits;                                // 命中总数
  uint32_t Shown;                               // HitVa / HitVal 里记了几处
  uint64_t HitVa[RKG_PFS_PLIST_SRC_MAX];
  uint64_t HitVal[RKG_PFS_PLIST_SRC_MAX];
  uint64_t NearVa;                              // 低 48 位离出错地址最近的非零字的地址；0 = 还没有
  uint64_t NearVal;
  uint64_t NearDist;                            // |低 48 位 − 出错地址的低 48 位|
} RKG_PFS_PLIST_SRC;

// Word 的低 48 位与 FaultVa 按 RKG_PFS_PLR_PTR_MASK 相同时返回 1；Word 或 FaultVa 按掩码为 0 时返回 0。
int      RkgPfsPlrPtrMatch(uint64_t Word, uint64_t FaultVa);
// 把从地址 Va 起读到的 W[0..N) 逐字比对 FaultVa，累加进 *S（调用方先清零 *S）：命中的记前 RKG_PFS_PLIST_SRC_MAX 处，
// 另记低 48 位离出错地址最近的非零字（距离相同时取先读到的）。
void     RkgPfsPlistSrcAdd(RKG_PFS_PLIST_SRC *S, uint64_t FaultVa, const uint64_t *W, uint32_t N, uint64_t Va);
// 本遍用过的块与当前块：从 completed_top 起顺块头的 next（块头第一个字，编码同 RkgPfsChunkSpan）走到 completed_bottom
// （含），块头读不到、next 为 0 或回到已列过的块时停；链没走到 completed_bottom 时把它补上；最后加堆描述符的当前块
// （H 为 NULL 或 base、size 为 0 时不加）。去重，至多 Max 块，按上面的次序写进 Base[]、Size[]，返回块数。
uint32_t RkgPfsPassChunks(const RKG_PFS_TILER_CTX *D, const RKG_PFS_HEAP_DESC *H, RKG_PFS_READ Read, void *Arg,
                          uint64_t *Base, uint64_t *Size, uint32_t Max);

// ---- 页错误状态字（AS_FAULTSTATUS）的解码 ---------------------------------------------------------------------------
// 字段位置：[7:0] 异常类型，[9:8] 访问类型，[31:16] 来源编号（panthor_mmu.c 的 panthor_mmu_irq_handler）。
// 来源编号的细分取自厂商内核驱动，本板 Mali-G610 的架构主版本是 10、产品型号小于 14：
//   - 核编号 = 来源编号 [15:9]，微 TLB 位 = 来源编号 [8]
//     [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_faults_decoder.h]；
//   - 内部请求者 = 来源编号 [7:4]（型号小于 14 的一支）
//     [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_faults_decoder.c:37-44]；
//   - 核编号的类别（0～31 着色器核，33～47 的奇数 L2，48 存储系统，51 分块器，55 MMU，62 命令流前端）与着色器核、
//     分块器的读写请求者名
//     [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_faults_decoder_luts.c:208-222, 364-370, 394-397, 409-414, 430-433]；
//   - 微 TLB 位为 1 时不查表：着色器核是装载与存储缓存，分块器是多边形列表写入器
//     [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_faults_decoder.c:68-88]。
//     请求者名是厂商表里的缩写，原样写进日志；厂商源码没有给出展开。
typedef struct _RKG_PFS_FAULT_SRC {
  uint32_t Exception;   // 异常类型（状态字 [7:0]）
  uint32_t Access;      // 访问类型（状态字 [9:8]）：0 ATOMIC，1 EXECUTE，2 READ，3 WRITE
  uint32_t Level;       // 异常类型是转换错误（0xC0～0xC4）时的级别 0～4；不是转换错误时为 RKG_PFS_NO_LEVEL
  uint32_t SourceId;    // 来源编号（状态字 [31:16]）
  uint32_t Core;        // 核编号（来源编号 [15:9]）
  uint32_t Utlb;        // 微 TLB 位（来源编号 [8]）
  uint32_t Requester;   // 内部请求者（来源编号 [7:4]）
} RKG_PFS_FAULT_SRC;

#define RKG_PFS_NO_LEVEL  0xFFu

void        RkgPfsFaultDecode(uint32_t Status, RKG_PFS_FAULT_SRC *Out);
// 访问类型的名字（"ATOMIC"、"EXECUTE"、"READ"、"WRITE"）。
const char *RkgPfsAccessName(uint32_t Access);
// 核编号的类别："shader"、"l2c"、"memsys"、"tiler"、"mmu"、"csf"；表里没有的编号为 "unknown"。
const char *RkgPfsCoreTypeName(uint32_t Core);
// 内部请求者的名字。着色器核与分块器按读、写两张表查（访问类型是 READ 查读表，其余查写表，与厂商驱动相同）；
// 微 TLB 位为 1 时着色器核是 "load-store-cache"，分块器是 "polygon-list-writer"；其余类别的核与表里没有的编号为 "-"。
const char *RkgPfsRequesterName(const RKG_PFS_FAULT_SRC *S);

// ---- 在进程映射里搜索等于出错地址的字（Parameters\PfScan） -----------------------------------------------------
// GPU 把一个 64 位字视为指针解引用时，出错地址等于该字加上被访问字段的偏移。字的低 48 位落在
// [FaultVa − RKG_PFS_SCAN_NEAR, FaultVa + RKG_PFS_SCAN_NEAR)（FaultVa 也取低 48 位）时算命中（区间在 0 处截断）。
// 按低 48 位比：PLR 用的字高 16 位带着别的位（见上面 RKG_PFS_PLR_PTR_MASK 一段的开发板读数），按 64 位原值比永远不中。
// 低 48 位小于 RKG_PFS_MOV48_MIN 的字（0 与小常数）不算：出错地址很小时，它们会把命中表占满。
#define RKG_PFS_SCAN_NEAR      0x80ull
#define RKG_PFS_SCAN_HITS_MAX  16u      // 每次页错误最多写出的命中处数（总数仍然计）

// 是命中返回 1。
int      RkgPfsScanMatch(uint64_t Word, uint64_t FaultVa);
// 扫 W[0..N)：命中的字下标按次序写进 Idx[0..Max)，写满之后只计数。返回这一段的命中总数。
uint32_t RkgPfsScanWords(const uint64_t *W, uint32_t N, uint64_t FaultVa, uint32_t *Idx, uint32_t Max);

// ---- 哨兵值（上板实验：未初始化的 GPU 可见内存被视为指针时，出错地址本身就指明来处） ------------------------------
// 两类哨兵都落在进程从不映射的地址区间（开发板实测：用户映射在 0x1E3000000～0x1FFFFF000，内核对象预留区从 0x200000 起）。
//   - 分块堆的块（Parameters\KboInit = 2，heap.c）：0x00007D00_00000000 + (块序号 << 24) + 块内字节偏移。
//     块序号是该进程的堆池分出的第几个块（从 1 起，取低 16 位）；块最大 8 MiB，偏移占 24 位。块头 64 字节不填，保持 0。
//   - PanVK 的命令缓冲内存池（环境变量 PAN_WDDM_COHERENCY_DIAG=pool_poison，mesa 树
//     src/panfrost/vulkan/panvk_mempool.h）：0x00007E00_00000000 + (池号 << 28) + 块内字节偏移。池号 8 位，偏移 28 位。
//     内核只解码，不写这一类。
#define RKG_PFS_POISON_HEAP_BASE   0x00007D0000000000ull
#define RKG_PFS_POISON_POOL_BASE   0x00007E0000000000ull
#define RKG_PFS_POISON_TAG_SHIFT   40u          // 位 [63:40] 是类别标记
#define RKG_PFS_POISON_NONE        0u
#define RKG_PFS_POISON_HEAP        1u
#define RKG_PFS_POISON_POOL        2u

// 分块堆的块在字节偏移 Off 处的哨兵值。
uint64_t RkgPfsHeapPoison(uint32_t ChunkSeq, uint32_t Off);
// 把一个块的 W[0..Words) 填成哨兵：块头（前 RKG_PFS_HEAP_HDR_WORDS 个字，即 jobseq.h 的 JS_HEAP_CHUNK_HDR_SIZE = 64 字节）
// 写 0，其余第 i 个字写 RkgPfsHeapPoison(ChunkSeq, i × 8)。W 是块的写合并映射，只做对齐的 8 字节写。
#define RKG_PFS_HEAP_HDR_WORDS     8u
void     RkgPfsHeapPoisonFill(volatile uint64_t *W, uint32_t Words, uint32_t ChunkSeq);
// 判一个值（出错地址或内存里的字）是不是哨兵。返回 RKG_PFS_POISON_*；是哨兵时 *Id 为块序号或池号，*Off 为块内偏移
// （出错地址是"哨兵 + 被访问字段的偏移"，偏移相应偏大）。
uint32_t RkgPfsPoisonDecode(uint64_t V, uint32_t *Id, uint32_t *Off);

// ---- 增量渲染页错误的探针（Parameters\PfHeapAll 与 Parameters\PushTrace，缺省 0） ---------------------------------
// 两个注册表开关的归一：读不到（Found 为 0）或值为 0 时是 0，其余是 1。
uint32_t RkgPfsSwitchOn(int Found, uint32_t Raw);

// pfdump 认子队列的角色。PanVK 建组时按顶点与分块（0）、片元（1）、计算（2）的次序给出队列，没有硬件队列的组里 CS 号
// 就是子队列号（上面"子队列与 CS 号"一条）。带硬件队列的组（D3D12 与硬件调度下的 Vulkan）建组时先有三条普通队列
// CS 0/1/2，再由用户态按子队列 0/1/2 的次序追加三条硬件队列，占 CS 3/4/5（mesa 树 src/panfrost/lib/kmod/
// pan_wddm_kmod_submit.c 的 group_create_hw_queues；内核 group.c 建队列时 Index = QueueCount − 1）。
// PfHeapAll 非 0 且组的队列数不少于 RKG_PFS_HWQ_QUEUES_MIN 时按后一种认：CS 3 是顶点与分块、CS 4 是片元，CS 5 与建组时
// 的 CS 0/1/2 都不认（后者现场空闲，认了会占掉同组队列的名额）。其余情形与 RkgPfsTilerSrcReg 的判法相同。
#define RKG_PFS_ROLE_NONE        0xFFu  // 不是顶点与分块，也不是片元（计算子队列或不认的队列）
#define RKG_PFS_HWQ_QUEUES_MIN   6u     // 带硬件队列的组至少有这么多条队列（3 条普通 + 3 条硬件）
#define RKG_PFS_HWQ_CS_BASE      3u     // 硬件队列的第一个 CS 号（子队列 0）
// 返回 RKG_PFS_CS_VT、RKG_PFS_CS_FRAG 或 RKG_PFS_ROLE_NONE。调用方按角色取寄存器号（RkgPfsTilerSrcReg(角色)，
// RKG_PFS_ROLE_NONE 得 0）、按角色决定先读帧缓冲描述符；日志里仍写真实的 CS 号。
uint32_t RkgPfsCsRole(uint32_t Cs, uint32_t QueueCount, uint32_t PfHeapAll);

// 推入记录环（Parameters\PushTrace = 1 时 submit.c 的 RkgQueuePushLocked 每写一个作业记一条，SchedLock 保护；页错误时
// submit.c 的 RkgPushTraceLog 从旧到新拷出写 pushtrace 行）。满了覆盖最旧的一条。
#define RKG_PFS_PUSH_LEN         32u
#define RKG_PFS_FLUSH2_OP        36u            // FLUSH_CACHE2 的操作码（位 [63:56]，driver/jobseq.c 的 JsPrepare）
#define RKG_PFS_PREAMBLE_NONE    0xFFFFFFFFu    // 序言里没有 FLUSH_CACHE2（JobFlushOp = NONE）

typedef struct _RKG_PFS_PUSH_REC {
  uint64_t Time100ns;   // GpuNow100ns（与日志行首同一个钟）
  uint64_t GpuTs;       // GPU TIMESTAMP 原值；读不到时 0
  uint64_t Fence;       // WDDM 作业是提交 fence，硬件队列作业是进度值，其余 0
  uint64_t Seqno;       // 本队列的作业序号
  uint32_t Group;       // 组的日志编号
  uint32_t Cs;          // RKG_QUEUE.Index
  uint32_t Preamble;    // 序言里 FLUSH_CACHE2 的低 12 位，或 RKG_PFS_PREAMBLE_NONE
  uint32_t FlushId;     // 序言用的刷新号（JS_PARAMS.LatestFlush）
  uint32_t WaitFrag;    // 1 = 序言先等片元子队列（JS_PARAMS.WaitSyncSeqno 不为 0）
  uint32_t Hwq;         // 1 = 硬件队列的作业
} RKG_PFS_PUSH_REC;

typedef struct _RKG_PFS_PUSH_RING {
  uint32_t         Next;                      // 下一条写入的下标
  uint32_t         Count;                     // 有效条数（到 RKG_PFS_PUSH_LEN 后不再增加）
  uint64_t         Total;                     // 累计写入条数（含已被覆盖的）
  RKG_PFS_PUSH_REC Rec[RKG_PFS_PUSH_LEN];
} RKG_PFS_PUSH_RING;

// 写一条。满了覆盖最旧的一条。
void     RkgPfsPushAdd(RKG_PFS_PUSH_RING *R, const RKG_PFS_PUSH_REC *Rec);
// 从旧到新拷出至多 Max 条到 Out，返回条数。
uint32_t RkgPfsPushSnapshot(const RKG_PFS_PUSH_RING *R, RKG_PFS_PUSH_REC *Out, uint32_t Max);
// 序言 Instrs[0..N) 里第一条 FLUSH_CACHE2（操作码 RKG_PFS_FLUSH2_OP）的低 12 位；没有时 RKG_PFS_PREAMBLE_NONE。
uint32_t RkgPfsPreambleFlushBits(const uint64_t *Instrs, uint32_t N);
