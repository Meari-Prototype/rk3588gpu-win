// mem.c：连续物理内存池（< 4 GiB，先 WRITECOMBINE 后 NOCACHE）的分配/释放、按 4 KiB 页顺序分配、地址三元组日志。
// 文档：KMD-FW-AS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 一块连续池，MmAllocateContiguousNodeMemory，HighestAcceptableAddress = 0xFFFFFFFF，
// 先试 PAGE_READWRITE | PAGE_WRITECOMBINE，返返回 NULL 再试 PAGE_READWRITE | PAGE_NOCACHE；用了哪种记进 GET_STATE 和日志。
// 池上的清零/拷贝一律用 csffw.c 的 CsfNcZero/CsfNcCopy（对齐的 4/8 字节 volatile 写），不用 memset/memcpy，
// 也不在池上用原子指令（Device 属性内存上 DC ZVA 和非对齐访问会对齐异常）。
#include "rk3588gpu.h"

_Use_decl_annotations_
NTSTATUS
GpuPoolAlloc (PGPU_DEVICE Dev)
{
  static const ULONG Sizes[2] = { GPU_POOL_SIZE, GPU_POOL_SIZE_MIN };
  static const ULONG Prot[2]  = { PAGE_READWRITE | PAGE_WRITECOMBINE, PAGE_READWRITE | PAGE_NOCACHE };
  PHYSICAL_ADDRESS   Low;
  PHYSICAL_ADDRESS   High;
  PHYSICAL_ADDRESS   Boundary;
  ULONG              s;
  ULONG              p;

  if (Dev->Pool.Va != NULL) {
    return STATUS_SUCCESS;
  }
  if (Dev->Leaked) {
    GpuLog('W', "mem: the previous pool was leaked after a failed teardown; not allocating another one (reboot)");
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  Low.QuadPart = 0;
  High.QuadPart = (LONGLONG)GPU_POOL_MAX_PA;
  Boundary.QuadPart = 0;
  for (s = 0; s < ARRAYSIZE(Sizes); s++) {
    for (p = 0; p < ARRAYSIZE(Prot); p++) {
      PVOID   Va = MmAllocateContiguousNodeMemory(Sizes[s], Low, High, Boundary, Prot[p], MM_ANY_NODE_OK);
      ULONG64 Pa;

      if (Va == NULL) {
        GpuLog('W', "mem: MmAllocateContiguousNodeMemory(%u KB, < 4 GiB, %s) returned NULL", Sizes[s] / 1024,
               (Prot[p] & PAGE_WRITECOMBINE) ? "WRITECOMBINE" : "NOCACHE");
        continue;
      }
      Pa = (ULONG64)MmGetPhysicalAddress(Va).QuadPart;
      if ((Pa & (PAGE_SIZE - 1)) != 0 || Pa + Sizes[s] - 1 > GPU_POOL_MAX_PA) {
        GpuLog('E', "mem: pool pa=%016llx size=%x violates the 4 KiB / < 4 GiB contract; freed", Pa, Sizes[s]);
        MmFreeContiguousMemory(Va);
        continue;
      }
      Dev->Pool.Va = (PUCHAR)Va;
      Dev->Pool.Pa = Pa;
      Dev->Pool.Size = Sizes[s];
      Dev->Pool.Used = 0;
      Dev->Pool.WriteCombine = (Prot[p] & PAGE_WRITECOMBINE) ? TRUE : FALSE;
      GpuLog('I', "mem: pool cpu=%p pa=%016llx size=%08x attr=%s (contiguous, < 4 GiB)", Va, Pa, Sizes[s],
             Dev->Pool.WriteCombine ? "PAGE_WRITECOMBINE" : "PAGE_NOCACHE");
      return STATUS_SUCCESS;
    }
  }
  GpuLog('E', "mem: no contiguous pool below 4 GiB (tried 4 MB and 2 MB, WC and NOCACHE)");
  return STATUS_INSUFFICIENT_RESOURCES;
}

_Use_decl_annotations_
VOID
GpuPoolFree (PGPU_DEVICE Dev)
{
  if (Dev->Pool.Va == NULL) {
    return;
  }
  if (Dev->Leaked) {
    GpuLog('W', "mem: pool cpu=%p pa=%016llx deliberately NOT freed (teardown failed; the GPU may still write it)",
           Dev->Pool.Va, Dev->Pool.Pa);
    return;
  }
  GpuLog('I', "mem: free pool cpu=%p pa=%016llx", Dev->Pool.Va, Dev->Pool.Pa);
  MmFreeContiguousMemory(Dev->Pool.Va);
  RtlZeroMemory(&Dev->Pool, sizeof(Dev->Pool));
}

_Use_decl_annotations_
VOID
GpuPoolReset (PGPU_DEVICE Dev)
{
  // 整体归零重来（FW_UNLOAD、复位、拆除成功后）；页内容在下次分配时再清零
  if (Dev->Pool.Used != 0) {
    GpuLog('D', "mem: pool reset (0x%x bytes were in use)", Dev->Pool.Used);
  }
  Dev->Pool.Used = 0;
}

_Use_decl_annotations_
NTSTATUS
GpuPoolAllocPages (PGPU_DEVICE Dev, ULONG Pages, PCSTR Name, ULONG GpuVa, PUCHAR *Va, ULONG64 *Pa)
{
  ULONG Bytes = Pages * PAGE_SIZE;

  *Va = NULL;
  *Pa = 0;
  if (Dev->Pool.Va == NULL || Pages == 0 || Pages > Dev->Pool.Size / PAGE_SIZE ||
      Bytes > Dev->Pool.Size - Dev->Pool.Used) {
    GpuLog('E', "mem: %s: no room for %u pages (pool used 0x%x of 0x%x)", Name, Pages, Dev->Pool.Used, Dev->Pool.Size);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  *Va = Dev->Pool.Va + Dev->Pool.Used;
  *Pa = Dev->Pool.Pa + Dev->Pool.Used;
  Dev->Pool.Used += Bytes;
  CsfNcZero((volatile CSF_U32 *)*Va, Bytes);       // 对齐的 8/4 字节 volatile 写

  // 地址三元组：cpu = 内核 VA，pa = 物理地址，gva = MCU VA（页表页没有）
  if (GpuVa != MAXULONG) {
    GpuLog('I', "mem: %-8s cpu=%p pa=%016llx gva=%08x size=%08x", Name, *Va, *Pa, GpuVa, Bytes);
  } else {
    GpuLog('I', "mem: %-8s cpu=%p pa=%016llx gva=-        size=%08x", Name, *Va, *Pa, Bytes);
  }
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
PUCHAR
GpuPoolPaToVa (PGPU_DEVICE Dev, ULONG64 Pa, ULONG Len)
{
  if (Dev->Pool.Va == NULL || Pa < Dev->Pool.Pa || Len > Dev->Pool.Used ||
      Pa - Dev->Pool.Pa > (ULONG64)(Dev->Pool.Used - Len)) {
    return NULL;
  }
  return Dev->Pool.Va + (Pa - Dev->Pool.Pa);
}
