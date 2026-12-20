// vamap.c：区间树、区间分配器的实现——纯逻辑，驱动与主机自测（test/hosttest_core.c）共用。
// 文档：KMD-MEM-VM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 自己写（AVL 树、首次适配），没有复制 Linux 代码。
#include "vamap.h"

// ---- AVL 树 ---------------------------------------------------------------------------------------------------------
static CSF_U32
VaHeight (const VA_NODE *N)
{
  return (N != CSF_NULL) ? N->Height : 0;
}

static void
VaUpdate (VA_NODE *N)
{
  CSF_U32 L = VaHeight(N->Left);
  CSF_U32 R = VaHeight(N->Right);

  N->Height = 1 + ((L > R) ? L : R);
}

// 把 Old 在父节点（或根）上的位置换成 New
static void
VaReplaceChild (VA_TREE *T, VA_NODE *Old, VA_NODE *New)
{
  VA_NODE *P = Old->Parent;

  if (P == CSF_NULL) {
    T->Root = New;
  } else if (P->Left == Old) {
    P->Left = New;
  } else {
    P->Right = New;
  }
  if (New != CSF_NULL) {
    New->Parent = P;
  }
}

static VA_NODE *
VaRotateLeft (VA_TREE *T, VA_NODE *X)
{
  VA_NODE *Y = X->Right;

  X->Right = Y->Left;
  if (Y->Left != CSF_NULL) {
    Y->Left->Parent = X;
  }
  VaReplaceChild(T, X, Y);
  Y->Left = X;
  X->Parent = Y;
  VaUpdate(X);
  VaUpdate(Y);
  return Y;
}

static VA_NODE *
VaRotateRight (VA_TREE *T, VA_NODE *X)
{
  VA_NODE *Y = X->Left;

  X->Left = Y->Right;
  if (Y->Right != CSF_NULL) {
    Y->Right->Parent = X;
  }
  VaReplaceChild(T, X, Y);
  Y->Right = X;
  X->Parent = Y;
  VaUpdate(X);
  VaUpdate(Y);
  return Y;
}

// 从 N 往上更新高度并旋转恢复平衡
static void
VaRebalance (VA_TREE *T, VA_NODE *N)
{
  while (N != CSF_NULL) {
    CSF_U32 L;
    CSF_U32 R;

    VaUpdate(N);
    L = VaHeight(N->Left);
    R = VaHeight(N->Right);
    if (L > R + 1) {
      if (VaHeight(N->Left->Left) < VaHeight(N->Left->Right)) {
        VaRotateLeft(T, N->Left);
      }
      N = VaRotateRight(T, N);
    } else if (R > L + 1) {
      if (VaHeight(N->Right->Right) < VaHeight(N->Right->Left)) {
        VaRotateRight(T, N->Right);
      }
      N = VaRotateLeft(T, N);
    }
    N = N->Parent;
  }
}

void
VaTreeInit (VA_TREE *T)
{
  T->Root  = CSF_NULL;
  T->Count = 0;
}

int
VaTreeInsert (VA_TREE *T, VA_NODE *N)
{
  VA_NODE  *P = CSF_NULL;
  VA_NODE  *C = T->Root;
  CSF_U64   End = N->Start + N->Size;

  if (N->Size == 0 || End < N->Start) {
    return VA_E_INVAL;
  }
  // 互不重叠：与新区间重叠的只可能是它的中序前驱/后继，两者都在下降路径上
  while (C != CSF_NULL) {
    P = C;
    if (N->Start < C->Start) {
      if (End > C->Start) {
        return VA_E_BUSY;
      }
      C = C->Left;
    } else {
      if (N->Start < C->Start + C->Size) {
        return VA_E_BUSY;
      }
      C = C->Right;
    }
  }
  N->Left   = CSF_NULL;
  N->Right  = CSF_NULL;
  N->Parent = P;
  N->Height = 1;
  N->InTree = 1;
  if (P == CSF_NULL) {
    T->Root = N;
  } else if (N->Start < P->Start) {
    P->Left = N;
  } else {
    P->Right = N;
  }
  T->Count++;
  VaRebalance(T, P);
  return VA_OK;
}

void
VaTreeRemove (VA_TREE *T, VA_NODE *N)
{
  VA_NODE *Fix;

  if (N->Left != CSF_NULL && N->Right != CSF_NULL) {
    // 用中序后继 S（右子树最左，没有左孩子）顶替 N 的位置
    VA_NODE *S = N->Right;

    while (S->Left != CSF_NULL) {
      S = S->Left;
    }
    if (S->Parent == N) {
      Fix = S;
    } else {
      Fix = S->Parent;
      Fix->Left = S->Right;
      if (S->Right != CSF_NULL) {
        S->Right->Parent = Fix;
      }
      S->Right = N->Right;
      N->Right->Parent = S;
    }
    S->Left = N->Left;
    N->Left->Parent = S;
    VaReplaceChild(T, N, S);
    S->Height = N->Height;
  } else {
    VA_NODE *C = (N->Left != CSF_NULL) ? N->Left : N->Right;

    Fix = N->Parent;
    VaReplaceChild(T, N, C);
  }
  N->Left   = CSF_NULL;
  N->Right  = CSF_NULL;
  N->Parent = CSF_NULL;
  N->Height = 0;
  N->InTree = 0;
  T->Count--;
  VaRebalance(T, Fix);
}

VA_NODE *
VaTreeFirst (const VA_TREE *T)
{
  VA_NODE *N = T->Root;

  if (N == CSF_NULL) {
    return CSF_NULL;
  }
  while (N->Left != CSF_NULL) {
    N = N->Left;
  }
  return N;
}

VA_NODE *
VaTreeNext (const VA_NODE *N)
{
  const VA_NODE *P;

  if (N->Right != CSF_NULL) {
    N = N->Right;
    while (N->Left != CSF_NULL) {
      N = N->Left;
    }
    return (VA_NODE *)N;
  }
  P = N->Parent;
  while (P != CSF_NULL && N == P->Right) {
    N = P;
    P = P->Parent;
  }
  return (VA_NODE *)P;
}

// Start ≤ Addr 的区间里 Start 最大的那个
static VA_NODE *
VaTreeFindLe (const VA_TREE *T, CSF_U64 Addr)
{
  VA_NODE *C = T->Root;
  VA_NODE *Best = CSF_NULL;

  while (C != CSF_NULL) {
    if (C->Start <= Addr) {
      Best = C;
      C = C->Right;
    } else {
      C = C->Left;
    }
  }
  return Best;
}

VA_NODE *
VaTreeLookup (const VA_TREE *T, CSF_U64 Addr)
{
  VA_NODE *N = VaTreeFindLe(T, Addr);

  return (N != CSF_NULL && Addr - N->Start < N->Size) ? N : CSF_NULL;
}

// ---- 区间分配器 -----------------------------------------------------------------------------------------------------
// 向上对齐到 Align（2 的幂）；溢出返回 0 并清 *Ok
static CSF_U64
VaAlignUp (CSF_U64 X, CSF_U64 Align, int *Ok)
{
  if (X > ~0ull - (Align - 1)) {
    *Ok = 0;
    return 0;
  }
  return (X + Align - 1) & ~(Align - 1);
}

void
VaAllocInit (VA_ALLOC *A, CSF_U64 Base, CSF_U64 Limit)
{
  VaTreeInit(&A->Used);
  A->Base  = Base;
  A->Limit = Limit;
}

int
VaAllocTake (VA_ALLOC *A, VA_NODE *N, CSF_U64 Size, CSF_U64 Align)
{
  int       Ok = 1;
  CSF_U64   Cur;
  VA_NODE  *U;

  if (Size == 0 || Align == 0 || (Align & (Align - 1)) != 0 || A->Limit <= A->Base) {
    return VA_E_INVAL;
  }
  Cur = VaAlignUp(A->Base, Align, &Ok);
  for (U = VaTreeFirst(&A->Used); Ok && U != CSF_NULL; U = VaTreeNext(U)) {
    CSF_U64 E;

    if (Cur <= A->Limit && Size <= A->Limit - Cur && Cur + Size <= U->Start) {
      break;                                         // U 前面的空隙放得下
    }
    E = U->Start + U->Size;
    if (E > Cur) {
      Cur = VaAlignUp(E, Align, &Ok);
    }
  }
  if (!Ok || Cur > A->Limit || Size > A->Limit - Cur) {
    return VA_E_NOSPACE;
  }
  N->Start = Cur;
  N->Size  = Size;
  return VaTreeInsert(&A->Used, N);
}

void
VaAllocRelease (VA_ALLOC *A, VA_NODE *N)
{
  if (N->InTree) {
    VaTreeRemove(&A->Used, N);
  }
}
