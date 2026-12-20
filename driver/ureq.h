// ureq.h：渲染类 Escape 的扁平化嵌套数据解析（纯逻辑：不引用 NT 类型，驱动与 test\hosttest1.c 共用同一份）。
// 文档：KMD-UAPI-RESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 来源：
//   * 偏移规则：driver/rk3588gpu_uapi.h 文件头（本项目新定）；信封 rkgpu_esc_hdr 由 escape.c 的分发层校验。
//   * 元素尺寸规则照 Linux drivers/gpu/drm/panthor/panthor_drv.c（SPDX GPL-2.0 or MIT，按 MIT 用；
//     Copyright 2018 Marty E. Plummer、2019 Linaro Ltd. Rob Herring、2019 Collabora ltd.）的
//     panthor_get_uobj_array()（:94）、panthor_set_uobj()（:61），以及它们调用的 copy_struct_from_user() 的语义：
//       - 数组 stride < 最小尺寸 → EINVAL；stride > 内核结构 → 多出的字节必须全 0，否则 E2BIG；stride < 内核结构 → 补 0；
//       - 输出：用户尺寸 < 最小尺寸 → EINVAL；写 min(用户, 内核) 字节，用户尺寸更大时其余清 0。
//     这里不复制代码（Linux 拷的是用户指针，这里是 dxgkrnl 复制好的内核缓冲里的偏移），只是同一组判断与同一组返返回值。
//
// 结果：全部返回 int32_t 的 NTSTATUS 数值（RKGPU_ST_*），写进信封 status。
#pragma once

#include "rk3588gpu_uapi.h"
#include "rk3588gpu_wddm.h"     // rkgpu_esc_hdr、RKGPU_ESC_ARGS_OFFSET

#if defined(__cplusplus)
extern "C" {
#endif

#define UREQ_ST(x)   ((int32_t)(x))      // RKGPU_ST_* 是无符号字面量，转成 int32_t 再比较/返回（/W4 C4245）

// 一个已通过信封校验的请求（指向 Escape 缓冲，就地解析、就地回写）
typedef struct _UREQ {
  uint8_t  *Buf;          // 缓冲起点 = rkgpu_esc_hdr
  uint32_t  Size;         // total_size（= PrivateDriverDataSize）
  uint32_t  DataStart;    // RKGPU_ESC_ARGS_OFFSET + args_size：嵌套数组/字符串只能落在 [DataStart, Size)
} UREQ;

// 用已校验过的信封建视图（escape.c 的分发层先核过长度、magic、abi、total_size 与 args_size）。
static __inline void
UreqInit (UREQ *R, void *Buf, uint32_t Size, uint32_t ArgsSize)
{
  R->Buf = (uint8_t *)Buf;
  R->Size = Size;
  R->DataStart = RKGPU_ESC_ARGS_OFFSET + ArgsSize;   // 各参数结构尺寸都是 8 的倍数，起点天然 8 字节对齐
}

// [Offset, Offset + Bytes) 必须整个落在嵌套数据区里，Offset 8 字节对齐；否则 RKGPU_ST_EFAULT。
int32_t UreqRange(const UREQ *R, uint64_t Offset, uint64_t Bytes, void **Out);

// 输入对象（copy_struct_from_user 规则，TIMESTAMP_INFO 用）：越界 → EFAULT；UsrSize > ObjSize 且多出部分非 0 → E2BIG；
// 拷 min(UsrSize, ObjSize)，其余补 0。
int32_t UreqGetObj(const UREQ *R, uint64_t Offset, uint32_t UsrSize, void *Obj, uint32_t ObjSize);

// 输出对象（panthor_set_uobj 规则，DEV_QUERY 用）：UsrSize < MinSize → EINVAL；越界 → EFAULT；
// 写 min(UsrSize, ObjSize)，UsrSize 更大时其余清 0。
int32_t UreqSetObj(const UREQ *R, uint64_t Offset, uint32_t UsrSize, uint32_t MinSize, const void *Obj, uint32_t ObjSize);

#if defined(__cplusplus)
}
#endif
