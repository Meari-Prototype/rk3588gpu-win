// ureq.c：渲染类 Escape 的扁平化嵌套数据解析（纯逻辑，驱动与 test\hosttest1.c 共用）。规则见 ureq.h 文件头。
// 文档：KMD-UAPI-RESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 来源：元素尺寸与输出规则对照 Linux panthor_drv.c（SPDX GPL-2.0 or MIT，
// Copyright 2019 Collabora ltd. 等）panthor_get_uobj_array()/panthor_set_uobj() 与 copy_struct_from_user() 的判断顺序和返返回值。
// 只用 memcpy/memset（内核态是编译器内建函数），不调任何 NT/WDF 接口。
#include <string.h>

#include "ureq.h"

int32_t
UreqRange (const UREQ *R, uint64_t Offset, uint64_t Bytes, void **Out)
{
  *Out = NULL;
  // 不做 Offset + Bytes（用户给的 64 位值相加会回绕）：先比 Offset，再比剩余长度
  if (Offset < R->DataStart || (Offset & 7) != 0 || Offset > R->Size || Bytes > (uint64_t)R->Size - Offset) {
    return UREQ_ST(RKGPU_ST_EFAULT);
  }
  *Out = R->Buf + (uint32_t)Offset;
  return 0;
}

// [From, To) 全 0？
static int
UreqAllZero (const uint8_t *P, uint32_t From, uint32_t To)
{
  uint32_t i;

  for (i = From; i < To; i++) {
    if (P[i] != 0) {
      return 0;
    }
  }
  return 1;
}

int32_t
UreqGetObj (const UREQ *R, uint64_t Offset, uint32_t UsrSize, void *Obj, uint32_t ObjSize)
{
  void    *Src;
  uint32_t N = (UsrSize < ObjSize) ? UsrSize : ObjSize;
  int32_t  St;

  St = UreqRange(R, Offset, UsrSize, &Src);
  if (St != 0) {
    return St;
  }
  if (UsrSize > ObjSize && !UreqAllZero((const uint8_t *)Src, ObjSize, UsrSize)) {
    return UREQ_ST(RKGPU_ST_E2BIG);
  }
  memcpy(Obj, Src, N);
  if (N < ObjSize) {
    memset((uint8_t *)Obj + N, 0, ObjSize - N);
  }
  return 0;
}

int32_t
UreqSetObj (const UREQ *R, uint64_t Offset, uint32_t UsrSize, uint32_t MinSize, const void *Obj, uint32_t ObjSize)
{
  void    *Dst;
  uint32_t N = (UsrSize < ObjSize) ? UsrSize : ObjSize;
  int32_t  St;

  if (UsrSize < MinSize) {                           // panthor_set_uobj："User size shouldn't be smaller than the minimal object size"
    return UREQ_ST(RKGPU_ST_EINVAL);
  }
  St = UreqRange(R, Offset, UsrSize, &Dst);
  if (St != 0) {
    return St;
  }
  memcpy(Dst, Obj, N);
  if (UsrSize > ObjSize) {                           // "When the kernel object is smaller than the user object, we fill the gap with zeros"
    memset((uint8_t *)Dst + ObjSize, 0, UsrSize - ObjSize);
  }
  return 0;
}
