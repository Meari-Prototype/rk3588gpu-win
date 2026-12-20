// vamap.h：区间树（互不重叠的地址区间，AVL）、区间分配器（进程预留区与 MCU 窗口的内核 VA）。纯逻辑。
// 文档：KMD-MEM-VM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 来源：自己写（AVL 树、首次适配分配）。
//
// 不依赖 WDF、不访问硬件。区间树与分配器不分配内存：节点由调用者事先分配（嵌在自己的对象里），所以在锁内调用不会因
// 内存失败而半途而废。
// 线程：本模块不加锁，由调用者串行化（进程预留区的分配器：ProcessLock；MCU 窗口：McuWinLock）。
#pragma once

#include "csffw.h"     // CSF_U32/CSF_U64、CSF_NULL

// 错误码（0 = 成功）
#define VA_OK             0
#define VA_E_INVAL        1      // 参数不合法（长度 0、溢出、对齐不是 2 的幂等）
#define VA_E_BUSY         2      // 插入的区间与已有区间重叠
#define VA_E_NOSPACE      4      // 分配器里找不到够大的空隙
#define VA_E_NOMEM        6      // 内存不足（调用者自己的分配失败时用同一个码）

// ---- 区间树：互不重叠的 [Start, Start+Size)，按 Start 排序的 AVL 树（侵入式） ---------------------------------------
typedef struct _VA_NODE {
  struct _VA_NODE  *Left;
  struct _VA_NODE  *Right;
  struct _VA_NODE  *Parent;
  CSF_U64           Start;
  CSF_U64           Size;
  CSF_U32           Height;      // AVL 高度（叶 = 1）
  CSF_U32           InTree;      // 1 = 在树里
} VA_NODE;

typedef struct _VA_TREE {
  VA_NODE  *Root;
  CSF_U64   Count;
} VA_TREE;

void     VaTreeInit(VA_TREE *T);
// 插入（Size > 0、Start+Size 不溢出、与已有区间不重叠），否则 VA_E_INVAL / VA_E_BUSY
int      VaTreeInsert(VA_TREE *T, VA_NODE *N);
void     VaTreeRemove(VA_TREE *T, VA_NODE *N);
VA_NODE *VaTreeFirst(const VA_TREE *T);
VA_NODE *VaTreeNext(const VA_NODE *N);
// 包含 Addr 的区间（没有返返回 CSF_NULL）
VA_NODE *VaTreeLookup(const VA_TREE *T, CSF_U64 Addr);

// ---- 区间分配器：在 [Base, Limit) 里首次适配分配对齐的区间（节点由调用者提供，嵌在内核映射记录里） --------------------
typedef struct _VA_ALLOC {
  VA_TREE   Used;
  CSF_U64   Base;
  CSF_U64   Limit;
} VA_ALLOC;

void VaAllocInit(VA_ALLOC *A, CSF_U64 Base, CSF_U64 Limit);
// 找地址最低的、Align 对齐（2 的幂，≥ 1）、长 Size（> 0）的空隙，填 N->Start/Size 并记入；找不到 VA_E_NOSPACE
int  VaAllocTake(VA_ALLOC *A, VA_NODE *N, CSF_U64 Size, CSF_U64 Align);
void VaAllocRelease(VA_ALLOC *A, VA_NODE *N);
