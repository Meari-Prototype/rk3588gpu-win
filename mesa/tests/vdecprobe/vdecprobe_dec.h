/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_dec.h：解码探针的分配、提交与读回。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件把一帧 H.264 的解码串起来：读本进程的预留区，在建视频上下文之后建分配、映射 GPU
 * 虚拟地址并驻留，等分页栅栏，用 0xE02 PT_WALK 核实页表里有这段地址，锁住并写码流，调寄存器库
 * 出一张写表，提交到节点 1，在视频上下文上把监视栅栏信号到下一个值并等 CPU 读到，再读 Escape
 * 0xE08 的作业计数，读回输出表面与护栏页比对。判据就是这五条：提交返回成功、5 秒内等到栅栏、
 * 作业计数与 0x380 的读数符合完成、输出与期望相同、护栏页不变。每帧打印一行 TEST 与一行 INFO。
 * 一帧在设备上失败时等驱动的复位完成一行再返回，下一帧不会落在复位进行中的那一段里。
 * 每帧提交之前当前输出面整块填 VPD_FILL_BYTE；作业完成而输出比对失败时另写 diag 诊断行（各平面的 CRC32、
 * 仍是填充值的行数、MF 向量与源图样逐宏块的差异、与参考面的差异、前几行的字节），只用于判读，不参与判据。
 *
 * 本文件不是纯逻辑，它调用 vdecprobe.c（含原位包含的 vdecprobe_kmt.h）里的公用函数与常量（EscSend、PageFenceWait、
 * VidSubmit、VideoState、StepRead、Info、Test、LineFind、VP_PAGE_BYTES 等），因此只能由
 * vdecprobe.c 在那些定义之后包含。参数解析与测试组的分派不在本文件里；0xE02 PT_WALK 的走表函数
 * VpdPtWalk 在本文件里，vdecprobe_fault.h 里各故障组共用的找未映射地址（VpFindUnmapped）也经它走表。
 *
 * 地址与分配的约定见 docs/video/testing/vdecprobe/design.md：用 0xE02 PT_WALK 读预留区，
 * MinimumAddress 取预留区末端（没有预留区时取 0x100000），MaximumAddress 取 0xFFE00000，
 * 全部在建视频上下文之后映射。码流、私有表、行缓冲各一块，每个表面一块；每块数据区之后
 * 多一页填 0xA5 作护栏，作业读越界时这一页会变。私有的分配数据用 RKG_ALLOC_PRIV2。
 * 每块映射之后都要 D3DKMTMakeResident：只映射不驻留时 VidMm 不写页表项，视频单元一访问就是页错误。
 *
 * 作业完成之前私有表与表面不能被硬件外的写者改动：本文件在每帧等到栅栏之后才读回。
 */

#ifndef VDECPROBE_DEC_H
#define VDECPROBE_DEC_H

#include <windows.h>
#include <d3dkmthk.h>
#include <dxva.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "rk3588gpu_wddm.h"
#include "vcodec_h264.h"
#include "vcodec_layout.h"
#include "vdecprobe_gen.h"   /* MF 向量的源图样，比对失败时按宏块找解错的位置 */

#define VPD_TOP_ADDRESS     0xFFE00000ull   /* 地址寄存器的上限：最上面 2 MiB 留给 SRAM 行缓冲 */
#define VPD_LOW_ADDRESS     0x100000ull     /* 没有预留区时映射的下界 */
#define VPD_FRAME_MS        5000u           /* 一帧等监视栅栏的上限 */
#define VPD_PAGE_BYTES      4096u           /* 映射按 4 KiB 页计，护栏占一页 */
#define VPD_GUARD_BYTE      0xA5u           /* 护栏页的填充值；作业读越界时这一页会变 */
#define VPD_MAX_SURFACES    16u             /* 实际分配的表面上限，与 H.264 的 DPB 上限相同；库的表面表另有 128 项 */
#define VPD_SURFACE_ALIGN   128u            /* 表面数据区之后 colmv 的起点按 128 字节对齐 */
#define VPD_RESET_WAIT_MS   3000u           /* 一帧在设备上失败之后等"vdec: engine reset (...) done"一行的上限 */
#define VPD_FILL_BYTE       0xCDu           /* 每帧提交前当前输出面的填充值；诊断按它数没有被单元写过的行 */
#define VPD_DIAG_ROWS       4u              /* 比对失败时每个平面打印的行数 */
#define VPD_DIAG_BYTES      32u             /* 每行打印的字节数 */
#define VPD_DIAG_REFS       4u              /* 比对失败时最多与几个参考面比较 */

/* STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE（ntstatus.h）："GPU exception is detected on the given device. The device is
   not able to be scheduled."。系统在单引擎复位（含它自己的超时检测）或页错误上报之后把肇事的设备置为出错，这个设备
   之后的每次提交都回这个码、到不了驱动；用户态只能销毁设备重建。用户态头文件不带 ntstatus.h，这里按值定义 */
#define VPD_NT_GPU_EXCEPTION ((NTSTATUS)0xC01E0200L)

/* 分配私有数据的标签：高 32 位是进程号，低 32 位有 'VD' 与块的用途，只作诊断。 */
#define VPD_LABEL_STREAM    0x56530001ull
#define VPD_LABEL_PRIV      0x56530002ull
#define VPD_LABEL_RCB       0x56530003ull
#define VPD_LABEL_SURFACE   0x56530004ull
#define VPD_LABEL_FENCE     0x56530005ull

/* 一块分配。Gpu 是映射到的 GPU 虚拟地址，Cpu 是锁住期间的 CPU 映射；Bytes 是数据区字节数，
   GuardOffset 是数据区按页向上对齐后的偏移，护栏页在它之后。 */
typedef struct {
  D3DKMT_HANDLE hAlloc;
  UINT64        Gpu;
  void         *Cpu;
  uint64_t      Bytes;
  uint64_t      GuardOffset;
} VPD_BLOCK;

/* 一份解码缓冲：码流、私有表、行缓冲各一块，每个输出表面一块（表面数据区之后是 colmv）。
   Layout 是按宽、高、行距算出的布局；Surfaces 是库要的表面表（每项带亮度与 colmv 地址）。 */
typedef struct {
  VPD_BLOCK            Stream;
  VPD_BLOCK            Priv;
  VPD_BLOCK            Rcb;
  VPD_BLOCK            Surf[VPD_MAX_SURFACES];
  VCODEC_H264_SURFACE  Surfaces[VCODEC_H264_SURFACE_COUNT];   /* 库按 Index7Bits 0～127 取；未用的项保持 0 */
  uint32_t             SurfaceCount;
  VCODEC_LAYOUT        Layout;
  uint32_t             Width;
  uint32_t             Height;
  uint32_t             BitDepth;        /* 8 或 10：10 位按 RK 紧凑 10 位核行距，输出也按它读 */
  uint32_t             ChromaFormatIdc; /* 0 = 单色 4:0:0（单元只写亮度），1 = 4:2:0 */
  uint32_t             LayoutCode;      /* 非 0 = vcodec_layout 拒绝了宽、高或行距（本文件不归类） */
  const char          *LayoutField;
  uint32_t             LayoutValue;
  uint64_t             ResvStart;
  uint64_t             ResvSize;
  UINT64               MinAddress;
  D3DKMT_HANDLE        hFence;          /* 视频上下文上的监视栅栏，每帧信号到下一个值 */
  volatile UINT64     *FenceCpu;
  UINT64               FenceValue;
} VPD_DEC;

/* 一帧的输入。码流由调用方给出 CPU 指针与长度，本文件把它拷进自己那块码流分配；私有表、
   行缓冲与表面表取自 VPD_DEC。TimeoutThreshold 为 0 时库按像素数分档。
   FieldCoded 写进表面表里当前表面那一项：为 1 表示这一块表面按场编码（场图写进去之后它才
   参与参考，库按这一位填参考信息段）。帧编码的图写 0，与建缓冲时的初值相同。
   KeepSurface 为 1 时提交之前不清当前表面：场对的第二场写进第一场那块表面，第一场写下的行
   必须留着。 */
typedef struct {
  const DXVA_PicParams_H264   *Pic;
  const DXVA_Qmatrix_H264     *Qm;
  const DXVA_Slice_H264_Short *Slices;
  uint32_t                     SliceCount;
  const uint8_t               *StreamCpu;
  uint32_t                     StreamLength;
  uint32_t                     TimeoutThreshold;
  int                          HavePattern;    /* 1 = 这一帧由 MF 向量的源图样编出，比对失败时按宏块与图样比 */
  uint32_t                     PatternFrame;   /* 源图样的帧号（显示顺序），HavePattern 为 1 时有效 */
  uint32_t                     FieldCoded;     /* 写进表面表当前表面那一项的按场编码位 */
  int                          KeepSurface;    /* 1 = 不清当前表面（场对的第二场） */
} VPD_FRAME_IN;

/* 一帧的结果与读数。判据的五条分别写在 SubmitOk、FenceOk、StateOk、OutputOk、GuardOk 里；
   其余字段是 INFO 行要打印的读数。BuildCode 非 0 时连写表都没有生成，字段名在 Field 里。 */
typedef struct {
  uint32_t       BuildCode;
  const char    *Field;
  uint32_t       FieldValue;
  int            SubmitOk;
  int            FenceOk;
  int            StateOk;
  int            OutputOk;
  int            GuardOk;
  const char    *GuardBlock;
  uint32_t       GuardIndex;     /* GuardBlock 是 surface 时的序号，其余块为 0xFFFFFFFF */
  uint32_t       GuardByte;
  uint32_t       GuardValue;
  UINT64         GuardGpu;
  int            E08Ok;          /* 0 = 至少一次 0xE08 VIDEO_STATE 没读到 */
  const char    *E08Stage;       /* 第一次读不到发生在提交之前还是之后 */
  NTSTATUS       E08Nt;
  int32_t        E08Status;
  uint32_t       Entries;
  uint32_t       AddrEntries;
  NTSTATUS       SubmitNt;
  NTSTATUS       SignalNt;
  UINT64         FenceValue;
  DWORD          FenceMs;
  rkgpu_video_state Before;
  rkgpu_video_state After;
  uint32_t       Last;
  uint32_t       SurfaceIndex;
  int            SurfaceIndexOk;  /* CurrPic.Index7Bits 落在已分配的表面表里 */
  uint32_t       Crc32;
  int            HaveExpectedCrc;
  uint32_t       ExpectedCrc;
  size_t         Mismatch;      /* 逐字节比对时第一个不同的字节（按打包的 NV12 计） */
  int            HaveCrcCheck;
  int            JobFound;
  int            JobSearched;    /* 本帧读过内核日志、找过完成行（VpdJobLine 置 1）：只为 0 时读数行不写"没有完成行" */
  int            JobNotExecuted; /* 完成行带 ", not executed"：驱动没有执行这一帧（复位期间登记的延迟完成、拒绝） */
  char           JobVerdict[32];
  unsigned long long JobUs;
  char           JobDecoder[240];  /* 完成行末尾 "; decoder 0x384-0x39C = …" 的那一段（解码核的出错状态字）；没有时为空 */
} VPD_FRAME_RESULT;

/* 提交返回码的说明：认识的码给一句英文说明（写进 FAIL 行），其余返回空串 */
static inline const char *
VpdNtMeaning (NTSTATUS Nt)
{
  if (Nt == VPD_NT_GPU_EXCEPTION) {
    return " (STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE: the system put this device in error after an engine reset or a "
           "reported page fault; no later submission on this device reaches the driver, the probe rebuilds the device "
           "before the next segment)";
  }
  return "";
}

/* 0xE02 PT_WALK 走一个 GPU VA。返回 1 = 读到（Out 已填）；0 = 调用失败或出参太短（INFO 已写）。 */
static inline int
VpdPtWalk (APP *A, uint64_t Va, rkgpu_pt_walk_out *Out)
{
  rkgpu_pt_walk_in In;
  uint32_t          OutSize = 0u;
  int32_t           St = 0;
  NTSTATUS          Nt;

  memset (Out, 0, sizeof (*Out));
  memset (&In, 0, sizeof (In));
  In.va = Va;
  Nt = EscSend (A, RKGPU_ESC_PT_WALK, &In, (uint32_t)sizeof (In), Out, (uint32_t)sizeof (*Out), &OutSize, &St);
  if ((Nt != 0) || (St != 0) || (OutSize < (uint32_t)sizeof (*Out))) {
    Info ("dec: Escape 0xE02 PT_WALK(0x%llX) is not readable: nt=%s status=0x%08lX out_size=%u (it is an admin-level "
          "code)", (unsigned long long)Va, NtStr (Nt), (unsigned long)(ULONG)St, OutSize);
    return 0;
  }
  return 1;
}

/* 一块分配的第一页与护栏页（最后一页）在 GPU 页表里都有映射时返回 1，否则写一行 INFO（地址、0xE02 的标志、级数）并
   返回 0。视频单元按影子页表访存，影子页表从 GPU 页表同步：这里有映射是影子页表有映射的前提，作业的页错误地址落在
   核实过的块里时，问题在影子页表的同步，不在探针。 */
static inline int
VpdBlockMapped (APP *A, const VPD_BLOCK *B, const char *What)
{
  rkgpu_pt_walk_out First;
  rkgpu_pt_walk_out Last;
  uint64_t          LastVa = B->Gpu + B->GuardOffset;
  int               Ok;

  if ((VpdPtWalk (A, B->Gpu, &First) == 0) || (VpdPtWalk (A, LastVa, &Last) == 0)) {
    return 0;
  }
  Ok = (((First.flags & RKGPU_PT_WALK_F_MAPPED) != 0u) && ((Last.flags & RKGPU_PT_WALK_F_MAPPED) != 0u)) ? 1 : 0;
  if (Ok == 0) {
    Info ("dec: %s: not mapped in the GPU page table after MakeResident and the paging fence: 0xE02 PT_WALK first page "
          "va 0x%llX flags 0x%08X levels %u, guard page va 0x%llX flags 0x%08X levels %u (flag 0x40 = leaf descriptor "
          "valid)", What, (unsigned long long)B->Gpu, (unsigned)First.flags, (unsigned)First.levels,
          (unsigned long long)LastVa, (unsigned)Last.flags, (unsigned)Last.levels);
  }
  return Ok;
}

/* 屏障页的填充：每块分配在锁住之后把最后一页写成 0xA5。 */
static inline void
VpdGuardFill (VPD_BLOCK *B)
{
  memset ((uint8_t *)B->Cpu + (size_t)B->GuardOffset, VPD_GUARD_BYTE, VPD_PAGE_BYTES);
}

/* 护栏页没变时返回 1。变了时把块名、序号、第几个字节与读到的值记进 R（只记第一块），打印一行
   INFO，返回 0。序号用于区分表面块，其余块传 0xFFFFFFFF。 */
static inline int
VpdGuardCheck (VPD_BLOCK *B, const char *What, uint32_t Index, VPD_FRAME_RESULT *R)
{
  const uint8_t *P = (const uint8_t *)B->Cpu + (size_t)B->GuardOffset;
  uint32_t       I;

  for (I = 0u; I < VPD_PAGE_BYTES; I++) {
    if (P[I] != VPD_GUARD_BYTE) {
      if (R->GuardBlock == NULL) {
        R->GuardBlock = What;
        R->GuardIndex = Index;
        R->GuardByte = I;
        R->GuardValue = (uint32_t)P[I];
        R->GuardGpu = B->Gpu + B->GuardOffset;
      }
      if (Index != 0xFFFFFFFFu) {
        Info ("dec: the guard page of %s %u changed at byte %u: 0x%02X (want 0xA5); GPU address 0x%llX",
              What, Index, I, (unsigned)P[I], (unsigned long long)(B->Gpu + B->GuardOffset));
      } else {
        Info ("dec: the guard page of %s changed at byte %u: 0x%02X (want 0xA5); GPU address 0x%llX",
              What, I, (unsigned)P[I], (unsigned long long)(B->Gpu + B->GuardOffset));
      }
      return 0;
    }
  }
  return 1;
}

/* 用 0xE02 PT_WALK 读本进程的预留区。没有预留区时 Size 为 0。返回 1 = 读到。
   走一个固定的低地址即可：出参里的 resv_start 与 resv_size 与本进程的地址空间无关。 */
static inline int
VpdReservation (APP *A, uint64_t *Start, uint64_t *Size)
{
  rkgpu_pt_walk_in  In;
  rkgpu_pt_walk_out Out;
  uint32_t          OutSize = 0u;
  int32_t           St = 0;
  NTSTATUS          Nt;

  *Start = 0u;
  *Size = 0u;
  memset (&In, 0, sizeof (In));
  memset (&Out, 0, sizeof (Out));
  In.va = VPD_LOW_ADDRESS;
  Nt = EscSend (A, RKGPU_ESC_PT_WALK, &In, (uint32_t)sizeof (In), &Out, (uint32_t)sizeof (Out), &OutSize, &St);
  if ((Nt != 0) || (St != 0) || (OutSize < (uint32_t)sizeof (Out))) {
    Info ("dec: Escape 0xE02 PT_WALK is not readable: nt=%s status=0x%08lX out_size=%u (it is an admin-level code, run this "
          "probe elevated); the reservation cannot be read", NtStr (Nt), (unsigned long)(ULONG)St, OutSize);
    return 0;
  }
  *Start = Out.resv_start;
  *Size = Out.resv_size;
  return 1;
}

static inline void
VpdBlockDestroy (APP *A, VPD_BLOCK *B)
{
  D3DKMT_UNLOCK2            U;
  D3DKMT_DESTROYALLOCATION2 Da;
  D3DKMT_HANDLE             hAlloc;

  if (B->hAlloc == 0) {
    return;
  }
  if (B->Cpu != NULL) {
    memset (&U, 0, sizeof (U));
    U.hDevice = A->hDevice;
    U.hAllocation = B->hAlloc;
    (void)D3DKMTUnlock2 (&U);
    B->Cpu = NULL;
  }
  hAlloc = B->hAlloc;
  memset (&Da, 0, sizeof (Da));
  Da.hDevice = A->hDevice;
  Da.phAllocationList = &hAlloc;
  Da.AllocationCount = 1;
  (void)D3DKMTDestroyAllocation2 (&Da);
  B->hAlloc = 0;
}

/* 建一块分配：建分配（数据区加一页护栏）→ 在 [MinAddress, 0xFFE00000) 里映射 → 等分页栅栏 → 驻留并等它的分页
   栅栏 → 0xE02 核实第一页与护栏页有映射 → Lock2 → 用 0xA5 填护栏页。任何一步失败写一行 INFO 并返回 0，调用方放弃
   这一帧。
   驻留不能省：MapGpuVirtualAddress 只让 VidMm 记下这段地址，分配驻留之前 VidMm 不写页表项（视频单元按影子页表访存，
   影子页表从这些页表项同步）；Lock2 给出的 CPU 映射也不代表驻留。开发板实测：只映射、锁住而不驻留时，第一个作业在
   码流块的第一页 0x10200000 上读页错误，内核日志里没有一条为这段地址写叶级页表项的 UPDATE_PAGE_TABLE。 */
static inline int
VpdBlockCreate (APP *A, uint64_t Bytes, UINT64 MinAddress, uint64_t Label, VPD_BLOCK *B, const char *What)
{
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  D3DDDI_MAKERESIDENT         Mr;
  D3DKMT_LOCK2                L;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;
  UINT64                      Total;
  UINT                        Pages;

  memset (B, 0, sizeof (*B));
  B->Bytes = Bytes;
  B->GuardOffset = (Bytes + VPD_PAGE_BYTES - 1u) / VPD_PAGE_BYTES * VPD_PAGE_BYTES;
  Total = B->GuardOffset + VPD_PAGE_BYTES;
  Pages = (UINT)(Total / VPD_PAGE_BYTES);
  if ((Pages == 0u) || ((uint64_t)Pages * VPD_PAGE_BYTES != Total)) {
    Info ("dec: %s: size %llu bytes does not make a whole number of pages", What, (unsigned long long)Total);
    return 0;
  }

  memset (&P, 0, sizeof (P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId () << 32) | Label;
  P.Size = Total;
  memset (&Ai, 0, sizeof (Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof (P);
  memset (&Ca, 0, sizeof (Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2 (&Ca);
  if ((Nt != 0) || (Ai.hAllocation == 0)) {
    Info ("dec: %s: D3DKMTCreateAllocation2(%llu bytes incl. one guard page) failed: nt=%s hAllocation=0x%X", What,
          (unsigned long long)Total, NtStr (Nt), (unsigned)Ai.hAllocation);
    return 0;
  }
  B->hAlloc = Ai.hAllocation;

  memset (&M, 0, sizeof (M));
  M.hPagingQueue = A->hPagingQueue;
  M.hAllocation = B->hAlloc;
  M.SizeInPages = Pages;
  M.Protection.Write = 1;
  M.DriverProtection = RKG_PROT_NOEXEC;
  M.MinimumAddress = MinAddress;
  M.MaximumAddress = VPD_TOP_ADDRESS;
  Nt = D3DKMTMapGpuVirtualAddress (&M);
  if ((Nt == STATUS_PENDING) && (M.VirtualAddress != 0u)) {
    Info ("dec: %s: mapping is queued: nt=%s va=0x%llX pages=%u paging_fence=%llu", What, NtStr (Nt),
          (unsigned long long)M.VirtualAddress, (unsigned)Pages, (unsigned long long)M.PagingFenceValue);
  } else if ((Nt != 0) || (M.VirtualAddress == 0u)) {
    Info ("dec: %s: D3DKMTMapGpuVirtualAddress(%u pages, min=0x%llX max=0x%llX) failed: nt=%s va=0x%llX", What, (unsigned)Pages,
          (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS, NtStr (Nt),
          (unsigned long long)M.VirtualAddress);
    VpdBlockDestroy (A, B);
    return 0;
  }
  if (M.PagingFenceValue != 0u) {
    if (PageFenceWait (A, M.PagingFenceValue) == 0) {
      Info ("dec: %s: the mapping did not finish (paging fence %llu)", What, (unsigned long long)M.PagingFenceValue);
      VpdBlockDestroy (A, B);
      return 0;
    }
  }
  B->Gpu = M.VirtualAddress;

  /* 驻留：0 与 STATUS_PENDING 都是成功，后者要等 PagingFenceValue（与 tools/kmtsmoke.c 的 ShareResident 同法） */
  memset (&Mr, 0, sizeof (Mr));
  Mr.hPagingQueue = A->hPagingQueue;
  Mr.NumAllocations = 1;
  Mr.AllocationList = &B->hAlloc;
  Nt = D3DKMTMakeResident (&Mr);
  if ((Nt != 0) && (Nt != STATUS_PENDING)) {
    Info ("dec: %s: D3DKMTMakeResident(va 0x%llX, %u pages) failed: nt=%s resident=%u bytes_to_trim=%llu", What,
          (unsigned long long)B->Gpu, (unsigned)Pages, NtStr (Nt), (unsigned)Mr.NumAllocations,
          (unsigned long long)Mr.NumBytesToTrim);
    VpdBlockDestroy (A, B);
    return 0;
  }
  if (Mr.PagingFenceValue != 0u) {
    if (PageFenceWait (A, Mr.PagingFenceValue) == 0) {
      Info ("dec: %s: the residency did not finish (paging fence %llu)", What, (unsigned long long)Mr.PagingFenceValue);
      VpdBlockDestroy (A, B);
      return 0;
    }
  }
  if (VpdBlockMapped (A, B, What) == 0) {
    VpdBlockDestroy (A, B);
    return 0;
  }

  memset (&L, 0, sizeof (L));
  L.hDevice = A->hDevice;
  L.hAllocation = B->hAlloc;
  Nt = D3DKMTLock2 (&L);
  if ((Nt != 0) || (L.pData == NULL)) {
    Info ("dec: %s: D3DKMTLock2 failed: nt=%s pData=%p", What, NtStr (Nt), L.pData);
    VpdBlockDestroy (A, B);
    return 0;
  }
  B->Cpu = L.pData;
  VpdGuardFill (B);
  return 1;
}

static inline void VpdDecDestroy (APP *A, VPD_DEC *D);

/* 建一份解码缓冲。BitDepth 是 8 或 10，ChromaFormatIdc 是 0（单色 4:0:0）或 1（4:2:0）；
   表面的一行字节数按位深算（10 位是 RK 紧凑 10 位，4 个样本占 5 字节，与 MPP 的
   MPP_FMT_YUV420SP_10BIT 同一口径），再按 64 对齐：行距以 16 字节为单位写进寄存器，MPP 与库都按
   64 对齐取。单色的色度平面照样按 4:2:0 建（库的 vcodec_layout 只给 4:2:0 的布局，单元不写它），
   行距与 4:2:0 的 8 位相同。
   SurfaceCount 是输出表面的块数（至少 1）。任何一步失败时把已建的分配拆掉并返回 0。 */
static inline int
VpdDecInit (APP *A, VPD_DEC *D, uint32_t Width, uint32_t Height, uint32_t FrameMbsOnly, uint32_t BitDepth,
            uint32_t ChromaFormatIdc, uint32_t StreamLength, uint32_t SurfaceCount)
{
  VCODEC_LAYOUT_ERROR  Le;
  VCODEC_H264_ERROR    He;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  NTSTATUS             Nt;
  uint64_t             ByteWidth;
  uint64_t             Stride;
  uint64_t             ColmvOffset;
  uint64_t             ColmvSize;
  uint32_t             I;

  memset (D, 0, sizeof (*D));
  D->Width = Width;
  D->Height = Height;
  D->BitDepth = BitDepth;
  D->ChromaFormatIdc = ChromaFormatIdc;
  ByteWidth = (BitDepth == 10u) ? (((uint64_t)Width * 10u + 7u) / 8u) : Width;
  Stride = ((ByteWidth + 63u) / 64u) * 64u;
  if (vcodec_layout (Width, Height, (uint32_t)Stride, FrameMbsOnly, StreamLength, &D->Layout, &Le) != VCODEC_LAYOUT_OK) {
    D->LayoutCode  = Le.Code;
    D->LayoutField = Le.Field;
    D->LayoutValue = Le.Value;
    Info ("dec: the buffer layout refused %s = %u (%s)", (Le.Field != NULL) ? Le.Field : "?", Le.Value,
          vcodec_layout_reason_name (Le.Code));
    return 0;
  }
  if (SurfaceCount == 0u) {
    SurfaceCount = 1u;
  }
  if (SurfaceCount > VPD_MAX_SURFACES) {
    Info ("dec: %u surfaces requested, the probe holds at most %u", SurfaceCount, VPD_MAX_SURFACES);
    return 0;
  }
  D->SurfaceCount = SurfaceCount;
  /* 库按 Index7Bits 0～127 取表面表；只填前 SurfaceCount 项，其余保持 0。 */
  memset (D->Surfaces, 0, sizeof (D->Surfaces));

  if (VpdReservation (A, &D->ResvStart, &D->ResvSize) == 0) {
    return 0;
  }
  D->MinAddress = (D->ResvSize != 0u) ? (D->ResvStart + D->ResvSize) : VPD_LOW_ADDRESS;
  if (D->MinAddress < VPD_LOW_ADDRESS) {
    D->MinAddress = VPD_LOW_ADDRESS;
  }
  Info ("dec: reservation [0x%llX,+0x%llX); allocations map in [0x%llX, 0x%llX) after the video context",
        (unsigned long long)D->ResvStart, (unsigned long long)D->ResvSize, (unsigned long long)D->MinAddress,
        (unsigned long long)VPD_TOP_ADDRESS);

  if (VpdBlockCreate (A, D->Layout.StreamSize, D->MinAddress, VPD_LABEL_STREAM, &D->Stream, "stream") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.Priv.Size, D->MinAddress, VPD_LABEL_PRIV, &D->Priv, "private table") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.RcbSize, D->MinAddress, VPD_LABEL_RCB, &D->Rcb, "row buffer") == 0) {
    goto Fail;
  }

  ColmvOffset = ((uint64_t)D->Layout.Surface.Size + VPD_SURFACE_ALIGN - 1u) / VPD_SURFACE_ALIGN * VPD_SURFACE_ALIGN;
  ColmvSize = D->Layout.ColmvSize;
  for (I = 0u; I < SurfaceCount; I++) {
    if (VpdBlockCreate (A, ColmvOffset + ColmvSize, D->MinAddress, VPD_LABEL_SURFACE, &D->Surf[I], "surface") == 0) {
      goto Fail;
    }
    D->Surfaces[I].LumaGpu = (uint32_t)D->Surf[I].Gpu;
    D->Surfaces[I].ColmvGpu = (uint32_t)(D->Surf[I].Gpu + ColmvOffset);
    D->Surfaces[I].FieldCoded = 0u;
    D->Surfaces[I].ColmvValid = 1u;
  }

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;                      /* GPU 可访问：作业完成由视频上下文信号这条栅栏 */
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("dec: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p", NtStr (Nt),
          (unsigned)Cf.hSyncObject, (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    goto Fail;
  }
  D->hFence = Cf.hSyncObject;
  D->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;

  if (vcodec_h264_priv_init (D->Priv.Cpu, D->Layout.Priv.Size, &He) != VCODEC_H264_OK) {
    Info ("dec: vcodec_h264_priv_init refused %s = %u (%s)", (He.Field != NULL) ? He.Field : "?", He.Value,
          vcodec_h264_reason_name (He.Code));
    goto Fail;
  }

  Info ("dec: stream va=0x%llX size=%llu; private table va=0x%llX size=%llu; row buffer va=0x%llX size=%llu",
        (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Priv.Gpu, (unsigned long long)D->Priv.Bytes, (unsigned long long)D->Rcb.Gpu,
        (unsigned long long)D->Rcb.Bytes);
  for (I = 0u; I < SurfaceCount; I++) {
    Info ("dec: surface[%u] luma va=0x%llX colmv va=0x%llX; data size %llu, colmv offset %llu, colmv size %llu",
          I, (unsigned long long)D->Surf[I].Gpu, (unsigned long long)D->Surfaces[I].ColmvGpu,
          (unsigned long long)D->Layout.Surface.Size, (unsigned long long)ColmvOffset,
          (unsigned long long)ColmvSize);
  }
  Info ("dec: each data area is followed by one 0xA5 guard page; every block is resident (D3DKMTMakeResident) and its "
        "first and guard page are mapped in the GPU page table (0xE02 PT_WALK)");
  return 1;

Fail:
  VpdDecDestroy (A, D);
  return 0;
}

static inline void
VpdDecDestroy (APP *A, VPD_DEC *D)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  uint32_t I;

  if (D->hFence != 0) {
    memset (&Ds, 0, sizeof (Ds));
    Ds.hSyncObject = D->hFence;
    (void)D3DKMTDestroySynchronizationObject (&Ds);
    D->hFence = 0;
    D->FenceCpu = NULL;
  }
  for (I = 0u; I < VPD_MAX_SURFACES; I++) {
    VpdBlockDestroy (A, &D->Surf[I]);
  }
  VpdBlockDestroy (A, &D->Rcb);
  VpdBlockDestroy (A, &D->Priv);
  VpdBlockDestroy (A, &D->Stream);
}

/* CRC32（多项式 0xEDB88320），与生成向量时对裁剪后的 Y 与 UV 平面算的同一个算法。 */
static inline uint32_t
VpdCrcUpdate (uint32_t Crc, const uint8_t *Data, size_t Bytes)
{
  size_t I;
  unsigned Bit;

  for (I = 0u; I < Bytes; I++) {
    Crc ^= Data[I];
    for (Bit = 0u; Bit < 8u; Bit++) {
      Crc = ((Crc & 1u) != 0u) ? ((Crc >> 1) ^ 0xEDB88320u) : (Crc >> 1);
    }
  }
  return Crc;
}

/* 从一块表面的 CPU 映射里按裁剪后的尺寸算 CRC：先亮度平面的每一行，再色度平面的每一行。
   行距是布局给出的 Stride，色度从 ChromaOffset 起。 */
static inline uint32_t
VpdSurfaceCrc (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Width, uint32_t Height)
{
  const uint8_t *Base;
  uint32_t       Crc = 0xFFFFFFFFu;
  uint32_t       Row;

  Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu;
  for (Row = 0u; Row < Height; Row++) {
    Crc = VpdCrcUpdate (Crc, Base + (size_t)Row * D->Layout.Surface.Stride, Width);
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    Crc = VpdCrcUpdate (Crc, Base + (size_t)D->Layout.Surface.ChromaOffset +
                       (size_t)Row * D->Layout.Surface.Stride, Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 按打包的 NV12（行距等于宽度）逐字节比对裁剪后的输出。返回 1 = 相同；不同时把打包缓冲里
   的字节偏移写进 Mismatch。调用方保证 ExpectLen 是 Width*Height + Width*(Height/2)。 */
static inline int
VpdSurfaceBytesEqual (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Width, uint32_t Height,
                      const uint8_t *Expect, size_t ExpectLen, size_t *Mismatch)
{
  const uint8_t *Base;
  size_t         Pos = 0u;
  uint32_t       Row;

  *Mismatch = 0u;
  if ((Width == 0u) || (Height == 0u) || (ExpectLen != (size_t)Width * Height + (size_t)Width * (Height / 2u))) {
    return 0;
  }
  Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu;
  for (Row = 0u; Row < Height; Row++) {
    const uint8_t *Src = Base + (size_t)Row * D->Layout.Surface.Stride;
    size_t         Col;
    for (Col = 0u; Col < Width; Col++) {
      if (Src[Col] != Expect[Pos + Col]) {
        *Mismatch = Pos + Col;
        return 0;
      }
    }
    Pos += Width;
  }
  for (Row = 0u; Row < (Height / 2u); Row++) {
    const uint8_t *Src = Base + (size_t)D->Layout.Surface.ChromaOffset +
                         (size_t)Row * D->Layout.Surface.Stride;
    size_t         Col;
    for (Col = 0u; Col < Width; Col++) {
      if (Src[Col] != Expect[Pos + Col]) {
        *Mismatch = Pos + Col;
        return 0;
      }
    }
    Pos += Width;
  }
  return 1;
}

/* 把一块表面的裁剪后 NV12 原样写成文件：先亮度平面的每一行，再色度平面的每一行。起点取
   (Left, Top)，宽高取裁剪之后的尺寸：亮度从第 Top 行、第 Left 字节起，色度从第 Top / 2 行、
   第 Left 字节起（U、V 交错，一个色度样本 2 字节）。路径由目录与一个名字拼成，名字里的 '-'
   与 '_' 原样保留。返回 1 = 写成；0 = 打不开或写失败，调用方写一行 INFO。这个文件只在比对
   失败时写，供拉回电脑查看。 */
static inline int
VpdSaveSurfaceRect (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Left, uint32_t Top, uint32_t Width,
                    uint32_t Height, const char *Dir, const char *Name)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[SurfaceIndex].Cpu;
  char           Path[520];
  FILE          *F;
  uint32_t       Row;
  int            Ok = 1;

  (void)snprintf (Path, sizeof (Path), "%s\\%s.nv12", Dir, Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    Info ("dec: cannot open %s for the failed frame", Path);
    return 0;
  }
  for (Row = 0u; Row < Height; Row++) {
    const uint8_t *P = Base + (size_t)(Top + Row) * D->Layout.Surface.Stride + Left;

    if (fwrite (P, 1u, Width, F) != Width) {
      Ok = 0;
      break;
    }
  }
  for (Row = 0u; (Ok != 0) && (Row < (Height / 2u)); Row++) {
    const uint8_t *P = Base + (size_t)D->Layout.Surface.ChromaOffset +
                       (size_t)((Top / 2u) + Row) * D->Layout.Surface.Stride + Left;

    if (fwrite (P, 1u, Width, F) != Width) {
      Ok = 0;
    }
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  if (Ok != 0) {
    Info ("dec: the failed frame was saved as NV12 in %s", Path);
  } else {
    Info ("dec: writing the failed frame to %s failed", Path);
  }
  return Ok;
}

/* 从表面起点写出整块可见区（起点为 (0, 0)）：没有裁剪偏移的组用这一条。 */
static inline int
VpdSaveSurface (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Width, uint32_t Height, const char *Dir,
                const char *Name)
{
  return VpdSaveSurfaceRect (D, SurfaceIndex, 0u, 0u, Width, Height, Dir, Name);
}

/* ---- 比对失败时的诊断 ---------------------------------------------------------------------------------------------- */

/* 平面 Plane（0 = 亮度，1 = NV12 交错的色度）第 Row 行的起点。 */
static inline const uint8_t *
VpdPlaneRow (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Plane, uint32_t Row)
{
  size_t Off = (Plane == 0u) ? 0u : (size_t)D->Layout.Surface.ChromaOffset;

  return (const uint8_t *)D->Surf[SurfaceIndex].Cpu + Off + (size_t)Row * D->Layout.Surface.Stride;
}

/* 平面裁剪后的行数：亮度为图像高度，色度为一半。 */
static inline uint32_t
VpdPlaneRows (const VPD_DEC *D, uint32_t Plane)
{
  return (Plane == 0u) ? D->Height : (D->Height / 2u);
}

/* 一个平面裁剪后的 CRC32。算法与 VpdSurfaceCrc 相同，只是每个平面各自从初值算起。 */
static inline uint32_t
VpdPlaneCrc (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Plane)
{
  uint32_t Crc = 0xFFFFFFFFu;
  uint32_t Row;

  for (Row = 0u; Row < VpdPlaneRows (D, Plane); Row++) {
    Crc = VpdCrcUpdate (Crc, VpdPlaneRow (D, SurfaceIndex, Plane, Row), D->Width);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 一个平面里整行都还是 VPD_FILL_BYTE 的行数：这些行在这一帧里没有被单元写过。 */
static inline uint32_t
VpdFillRows (VPD_DEC *D, uint32_t SurfaceIndex, uint32_t Plane)
{
  uint32_t Count = 0u;
  uint32_t Row;
  uint32_t Col;

  for (Row = 0u; Row < VpdPlaneRows (D, Plane); Row++) {
    const uint8_t *P = VpdPlaneRow (D, SurfaceIndex, Plane, Row);
    for (Col = 0u; (Col < D->Width) && (P[Col] == VPD_FILL_BYTE); Col++) {
    }
    if (Col == D->Width) {
      Count++;
    }
  }
  return Count;
}

/* 两份图像同一平面的差异：不同的字节数与有差异的首末行（没有差异时首行为 0xFFFFFFFF）。 */
typedef struct {
  uint32_t Bytes;
  uint32_t FirstRow;
  uint32_t LastRow;
} VPD_DIFF;

/* 表面 SurfaceA 的平面 Plane 与另一份比：Packed 非空时与打包 NV12（行距等于宽度）的同一平面比，否则与表面
   SurfaceB 比。 */
static inline void
VpdPlaneDiff (VPD_DEC *D, uint32_t SurfaceA, uint32_t Plane, uint32_t SurfaceB, const uint8_t *Packed, VPD_DIFF *Out)
{
  size_t   PlaneStart = (Plane == 0u) ? 0u : (size_t)D->Width * D->Height;
  uint32_t Row;
  uint32_t Col;

  Out->Bytes = 0u;
  Out->FirstRow = 0xFFFFFFFFu;
  Out->LastRow = 0u;
  for (Row = 0u; Row < VpdPlaneRows (D, Plane); Row++) {
    const uint8_t *Ra = VpdPlaneRow (D, SurfaceA, Plane, Row);
    const uint8_t *Rb = (Packed != NULL) ? (Packed + PlaneStart + (size_t)Row * D->Width) :
                                           VpdPlaneRow (D, SurfaceB, Plane, Row);
    uint32_t       Before = Out->Bytes;

    for (Col = 0u; Col < D->Width; Col++) {
      if (Ra[Col] != Rb[Col]) {
        Out->Bytes++;
      }
    }
    if (Out->Bytes != Before) {
      if (Out->FirstRow == 0xFFFFFFFFu) {
        Out->FirstRow = Row;
      }
      Out->LastRow = Row;
    }
  }
}

/* 差异的一段文字："N byte(s) differ in rows a-b"，没有差异时 "identical"。 */
static inline const char *
VpdDiffText (const VPD_DIFF *Df, char *Buf, size_t Cap)
{
  if (Df->Bytes == 0u) {
    snprintf (Buf, Cap, "identical");
  } else {
    snprintf (Buf, Cap, "%u byte(s) differ in rows %u-%u", Df->Bytes, Df->FirstRow, Df->LastRow);
  }
  return Buf;
}

/* 打印一行的前 VPD_DIAG_BYTES 个字节（十六进制）。 */
static inline void
VpdDiagRow (const char *Name, const char *What, uint32_t Plane, uint32_t Row, const uint8_t *P, uint32_t Count)
{
  char     Hex[VPD_DIAG_BYTES * 3u + 1u];
  size_t   Pos = 0u;
  uint32_t I;

  Hex[0] = '\0';
  for (I = 0u; (I < Count) && (I < VPD_DIAG_BYTES); I++) {
    Pos += (size_t)snprintf (Hex + Pos, sizeof (Hex) - Pos, (I == 0u) ? "%02X" : " %02X", (unsigned)P[I]);
  }
  Info ("%s: diag: %s %s row %u: %s", Name, What, (Plane == 0u) ? "y" : "uv", Row, Hex);
}

/*
 * 输出比对失败、作业已完成时的诊断，只写 INFO，不改判据。依次写出：
 *   - 这一帧提交的码流长度与片数；输出面两个平面各自的 CRC32，以及整行仍是填充值的行数（这些行没有被写过）；
 *   - 有逐字节期望时（I_PCM），两个平面各自与期望的差异；
 *   - 这一帧由 MF 向量的源图样编出时（In->HavePattern），亮度与源图样逐宏块比：平均绝对差超过
 *     VPG_VEC_MB_LIMIT 的宏块数、第一个与最后一个这样的宏块（宏块号与 x、y），以及最大的平均差。正常解码
 *     每个宏块不超过 2，第一个超限的宏块就是解码单元开始解错的位置（误差会沿预测向右、向下扩散）；
 *   - 参考表里每个有效参考面（最多 VPD_DIAG_REFS 个）两个平面各自的 CRC32 与对输出的差异；
 *   - 输出面与第一个参考面每个平面前 VPD_DIAG_ROWS 行的前 VPD_DIAG_BYTES 个字节。
 * 用途：分辨"输出没有被写""只差某一平面""只差某一区域""输出与参考面相同"。
 */
static inline void
VpdOutputDiag (VPD_DEC *D, const VPD_FRAME_IN *In, const char *Name, uint32_t OutIndex, const uint8_t *ExpectBytes,
               size_t ExpectBytesLen)
{
  uint32_t Refs[VPD_DIAG_REFS];
  uint32_t Slots[VPD_DIAG_REFS];
  uint32_t RefCount = 0u;
  uint32_t Cols = (D->Width < VPD_DIAG_BYTES) ? D->Width : VPD_DIAG_BYTES;
  uint32_t Plane;
  uint32_t Row;
  uint32_t I;
  VPD_DIFF Dy;
  VPD_DIFF Duv;
  char     Ty[64];
  char     Tuv[64];

  Info ("%s: diag: stream %u byte(s) in %u slice(s), slice[0] at %u; output surface[%u] crc y=0x%08X uv=0x%08X; rows "
        "still at the fill byte 0x%02X: y %u/%u, uv %u/%u", Name, In->StreamLength, In->SliceCount,
        (In->Slices != NULL) ? (unsigned)In->Slices[0].BSNALunitDataLocation : 0u, OutIndex,
        VpdPlaneCrc (D, OutIndex, 0u), VpdPlaneCrc (D, OutIndex, 1u), VPD_FILL_BYTE,
        VpdFillRows (D, OutIndex, 0u), VpdPlaneRows (D, 0u), VpdFillRows (D, OutIndex, 1u), VpdPlaneRows (D, 1u));
  if ((ExpectBytes != NULL) &&
      (ExpectBytesLen == (size_t)D->Width * D->Height + (size_t)D->Width * (D->Height / 2u))) {
    VpdPlaneDiff (D, OutIndex, 0u, 0u, ExpectBytes, &Dy);
    VpdPlaneDiff (D, OutIndex, 1u, 0u, ExpectBytes, &Duv);
    Info ("%s: diag: against the expected NV12: y %s; uv %s", Name, VpdDiffText (&Dy, Ty, sizeof (Ty)),
          VpdDiffText (&Duv, Tuv, sizeof (Tuv)));
  }
  if (In->HavePattern != 0) {
    VPG_VEC_DIFF Pd;
    uint32_t     MbW = D->Width / 16u;

    VpgVecLumaDiff (VpdPlaneRow (D, OutIndex, 0u, 0u), D->Layout.Surface.Stride, D->Width, D->Height,
                    In->PatternFrame, VPG_VEC_MB_LIMIT, &Pd);
    if (Pd.MbCount == 0u) {
      Info ("%s: diag: against the source pattern: %ux%u is not a multiple of 16, not compared", Name, D->Width,
            D->Height);
    } else if (Pd.Bad == 0u) {
      Info ("%s: diag: against the source pattern (frame %u): every macroblock is within %u on average (worst %u at "
            "macroblock %u)", Name, In->PatternFrame, VPG_VEC_MB_LIMIT, Pd.Worst, Pd.WorstMb);
    } else {
      Info ("%s: diag: against the source pattern (frame %u): %u of %u macroblock(s) differ by more than %u on "
            "average; first macroblock %u (x %u, y %u), last %u (x %u, y %u), worst %u at macroblock %u", Name,
            In->PatternFrame, Pd.Bad, Pd.MbCount, VPG_VEC_MB_LIMIT, Pd.FirstBad, Pd.FirstBad % MbW,
            Pd.FirstBad / MbW, Pd.LastBad, Pd.LastBad % MbW, Pd.LastBad / MbW, Pd.Worst, Pd.WorstMb);
    }
  }
  for (I = 0u; (In->Pic != NULL) && (I < 16u) && (RefCount < VPD_DIAG_REFS); I++) {
    uint32_t Index = In->Pic->RefFrameList[I].Index7Bits;

    if ((In->Pic->RefFrameList[I].bPicEntry != 0xFFu) && (Index < D->SurfaceCount) && (Index != OutIndex)) {
      Refs[RefCount] = Index;
      Slots[RefCount] = I;
      RefCount++;
    }
  }
  if (RefCount == 0u) {
    Info ("%s: diag: RefFrameList has no reference surface; only the output rows are printed", Name);
  }
  for (I = 0u; I < RefCount; I++) {
    VpdPlaneDiff (D, OutIndex, 0u, Refs[I], NULL, &Dy);
    VpdPlaneDiff (D, OutIndex, 1u, Refs[I], NULL, &Duv);
    Info ("%s: diag: ref[%u] surface[%u] crc y=0x%08X uv=0x%08X; against the output: y %s; uv %s%s", Name, Slots[I],
          Refs[I], VpdPlaneCrc (D, Refs[I], 0u), VpdPlaneCrc (D, Refs[I], 1u), VpdDiffText (&Dy, Ty, sizeof (Ty)),
          VpdDiffText (&Duv, Tuv, sizeof (Tuv)),
          ((Dy.Bytes == 0u) && (Duv.Bytes == 0u)) ? "; the output equals this reference" : "");
  }
  for (Plane = 0u; Plane < 2u; Plane++) {
    for (Row = 0u; (Row < VPD_DIAG_ROWS) && (Row < VpdPlaneRows (D, Plane)); Row++) {
      char What[48];

      snprintf (What, sizeof (What), "output surface[%u]", OutIndex);
      VpdDiagRow (Name, What, Plane, Row, VpdPlaneRow (D, OutIndex, Plane, Row), Cols);
      if (RefCount != 0u) {
        snprintf (What, sizeof (What), "ref[%u] surface[%u]", Slots[0], Refs[0]);
        VpdDiagRow (Name, What, Plane, Row, VpdPlaneRow (D, Refs[0], Plane, Row), Cols);
      }
    }
  }
}

/* 5 秒内等一个栅栏值。返回 1 = 到点；0 = 调用被拒或超时。超时那次内核的异步等待还挂着事件，
   不关它（与 vdecprobe_kmt.h 的 PageFenceWait 同法）。 */
static inline int
VpdFenceWait (APP *A, D3DKMT_HANDLE hFence, UINT64 Value, DWORD *Ms)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE   Ev;
  NTSTATUS Nt;
  ULONGLONG T0;
  DWORD    Wr;

  *Ms = 0u;
  Ev = CreateEventA (NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info ("dec: CreateEvent failed: gle=%lu", GetLastError ());
    return 0;
  }
  memset (&W, 0, sizeof (W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &hFence;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  T0 = GetTickCount64 ();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu (&W);
  if (Nt != 0) {
    Info ("dec: D3DKMTWaitForSynchronizationObjectFromCpu(fence %llu) failed: nt=%s", (unsigned long long)Value, NtStr (Nt));
    CloseHandle (Ev);
    return 0;
  }
  Wr = WaitForSingleObject (Ev, VPD_FRAME_MS);
  *Ms = (DWORD)(GetTickCount64 () - T0);
  if (Wr == WAIT_OBJECT_0) {
    CloseHandle (Ev);
    return 1;
  }
  if (Wr != WAIT_FAILED) {
    Info ("dec: the frame did not finish within %u ms (fence %llu, now %llu)", VPD_FRAME_MS, (unsigned long long)Value,
          (unsigned long long)*A->FenceCpu);
  } else {
    Info ("dec: WaitForSingleObject failed: gle=%lu", GetLastError ());
  }
  return 0;
}

/* 从本步的日志里找作业完成行，取出判定名与微秒数放进结果。日志行是
   "vdec: job %u done (<判定名>): pid <进程>, <条数> us..."，只认带本进程 pid 的行。
   调用者负责先读日志（StepRead）：本函数只查 A->Step，不等待。 */
static inline void
VpdJobLine (APP *A, VPD_FRAME_RESULT *R)
{
  const char *Hit;

  R->JobFound = 0;
  R->JobSearched = 1;
  R->JobNotExecuted = 0;
  R->JobVerdict[0] = '\0';
  R->JobUs = 0u;
  R->JobDecoder[0] = '\0';
  Hit = LineFind (A, A->Step, "vdec: job ", " done (", 1);
  if (Hit == NULL) {
    return;
  }
  {
    const char *Left = strstr (Hit, " done (");
    const char *Eol = strchr (Hit, '\n');
    const char *Ne = strstr (Hit, ", not executed");
    const char *Dec = strstr (Hit, "; decoder ");
    const char *Right;
    size_t      Len;

    /* 完成行末尾的 ", not executed"：驱动没有执行这一帧（复位期间登记的延迟完成或拒绝），只在本行之内认 */
    if ((Ne != NULL) && ((Eol == NULL) || (Ne < Eol))) {
      R->JobNotExecuted = 1;
    }
    /* 完成行末尾的解码核出错状态字（驱动在 DPC 判定之后读 0x384～0x39C），同样只在本行之内认，去掉行尾的回车 */
    if ((Dec != NULL) && ((Eol == NULL) || (Dec < Eol))) {
      size_t DecLen = (Eol != NULL) ? (size_t)(Eol - Dec) : strlen (Dec);

      while ((DecLen > 0u) && ((Dec[DecLen - 1u] == '\r') || (Dec[DecLen - 1u] == '\n'))) {
        DecLen--;
      }
      if (DecLen >= sizeof (R->JobDecoder)) {
        DecLen = sizeof (R->JobDecoder) - 1u;
      }
      memcpy (R->JobDecoder, Dec, DecLen);
      R->JobDecoder[DecLen] = '\0';
    }

    if (Left == NULL) {
      return;
    }
    Left += 7;
    Right = strchr (Left, ')');
    if (Right == NULL) {
      return;
    }
    Len = (size_t)(Right - Left);
    if (Len >= sizeof (R->JobVerdict)) {
      Len = sizeof (R->JobVerdict) - 1u;
    }
    memcpy (R->JobVerdict, Left, Len);
    R->JobVerdict[Len] = '\0';
    Left = strstr (Right, " us");
    if ((Left != NULL) && (Left > Right)) {
      const char *P;
      const char *Q;
      for (P = Left; (P > Right) && ((P[-1] >= '0') && (P[-1] <= '9')); P--) {
      }
      Q = P;
      R->JobUs = 0u;
      while ((Q < Left) && (*Q >= '0') && (*Q <= '9')) {
        R->JobUs = R->JobUs * 10u + (unsigned)(*Q - '0');
        Q++;
      }
    }
    R->JobFound = 1;
  }
}

/* 判据的第三条：0xE08 两次都读到了，作业计数没有增加失败与超时，且 0x380 的最近读数有完成位、没有错误位。 */
static inline int
VpdStateOk (const VPD_FRAME_RESULT *R)
{
  if (R->E08Ok == 0) {
    return 0;
  }
  if ((R->After.Fail != R->Before.Fail) || (R->After.Timeout != R->Before.Timeout)) {
    return 0;
  }
  if ((R->Last & 0x004u) == 0u) {
    return 0;
  }
  if ((R->Last & (0x008u | 0x010u | 0x020u | 0x080u)) != 0u) {
    return 0;
  }
  return 1;
}

/* 一帧的准备一半：拷码流 → 填当前输出面 → 库出写表。写表经 Sp 交给调用方保存：两核组准备完
   两个上下文的全部帧之后连续提交，先手的每一遍重复提交同一份写表。本一半不提交、不信号栅栏，
   也不读 0xE08。A 只是为了让准备与提交的调用形状相同，本一半不用它。
   返回 1 = 写好了，可以交给 VpdDecFrameSend；0 = 这一帧没有准备（码流越界或库拒绝），读数留在 R 里，
   VpdDecFrameSend 与 VpdDecFrameComplete 都不再调用。 */
static inline int
VpdDecFramePrep (APP *A, VPD_DEC *D, const VPD_FRAME_IN *In, VPD_FRAME_RESULT *R, RKG_VID_SUB_PRIV *Sp)
{
  VCODEC_H264_BUILD_IN Bi;
  VCODEC_H264_ERROR    He;
  uint32_t             I;

  (void)A;
  memset (R, 0, sizeof (*R));
  R->GuardOk = 1;
  R->E08Ok = 1;
  if ((In->StreamLength == 0u) || (In->StreamLength > D->Stream.Bytes)) {
    R->BuildCode = VCODEC_H264_REJ_STREAM_RANGE;
    R->Field = "StreamLength";
    R->FieldValue = In->StreamLength;
    return 0;
  }
  memset (D->Stream.Cpu, 0, (size_t)D->Stream.Bytes);
  memcpy (D->Stream.Cpu, In->StreamCpu, In->StreamLength);
  VpdGuardFill (&D->Stream);
  /* 当前输出面先填 VPD_FILL_BYTE，比对失败时诊断据此数出没有被写过的行；参考面不动。
     场对的第二场写进第一场那块表面，第一场写下的行要留着，KeepSurface 时不清。表面表里当前
     表面那一项的"按场编码"位按调用方给的场标志写：这一块表面之后参与参考时库用它填参考信息段 */
  if ((In->Pic != NULL) && ((uint32_t)In->Pic->CurrPic.Index7Bits < D->SurfaceCount)) {
    uint32_t Cur = (uint32_t)In->Pic->CurrPic.Index7Bits;

    D->Surfaces[Cur].FieldCoded = (uint8_t)((In->FieldCoded != 0u) ? 1u : 0u);
    if (In->KeepSurface == 0) {
      memset (D->Surf[Cur].Cpu, VPD_FILL_BYTE, (size_t)D->Layout.Surface.Size);
    }
  }

  memset (&Bi, 0, sizeof (Bi));
  Bi.Pic = In->Pic;
  Bi.Qm = In->Qm;
  Bi.Slices = In->Slices;
  Bi.SliceCount = In->SliceCount;
  Bi.StreamGpu = (uint32_t)D->Stream.Gpu;
  Bi.StreamCpu = (const uint8_t *)D->Stream.Cpu;
  Bi.StreamLength = In->StreamLength;
  Bi.StreamCapacity = (uint32_t)D->Stream.Bytes;  /* 码流块按 16 字节对齐，上面已整块清 0 */
  Bi.Surfaces = D->Surfaces;
  Bi.OutputStride = D->Layout.Surface.Stride;
  Bi.OutputHeight = D->Layout.Surface.Height;
  Bi.PrivGpu = (uint32_t)D->Priv.Gpu;
  Bi.PrivCpu = (uint8_t *)D->Priv.Cpu;
  Bi.RcbGpu = (uint32_t)D->Rcb.Gpu;
  Bi.ResvStart = D->ResvStart;
  Bi.ResvSize = D->ResvSize;
  Bi.TimeoutThreshold = In->TimeoutThreshold;
  /* 本探针不给灰色表面（上面把 Bi 整块清 0），没有可用参考时错误参考是当前帧，写表与三参数
     接口时相同；Out 报出的错误参考类别本探针不用，传 NULL */
  if (vcodec_h264_build (&Bi, Sp, NULL, &He) != VCODEC_H264_OK) {
    R->BuildCode = He.Code;
    R->Field = He.Field;
    R->FieldValue = He.Value;
    Info ("dec: vcodec_h264_build refused %s = %u (%s)", (He.Field != NULL) ? He.Field : "?", He.Value,
          vcodec_h264_reason_name (He.Code));
    return 0;
  }
  R->Entries = Sp->Count;
  R->AddrEntries = 0u;
  for (I = 0u; I < Sp->Count; I++) {
    if ((Sp->Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      R->AddrEntries++;
    }
  }
  return 1;
}

/* 一帧的提交一半：提交准备好的写表 → 把监视栅栏信号到下一个值。
   返回 1 = 提交成功、栅栏已排入；0 = 提交失败（读数留在 R 里；系统已把设备置为出错时置 A->DeviceLost）。
   VpdDecFrameComplete 在返回 0 时不再做任何事。 */
static inline int
VpdDecFrameSend (APP *A, VPD_DEC *D, const RKG_VID_SUB_PRIV *Sp, VPD_FRAME_RESULT *R)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  NTSTATUS                   Nt;
  NTSTATUS                   SigNt;
  UINT                       PrivSize = 0u;

  Nt = VidSubmit (A, Sp, VP_CMD_BYTES, &PrivSize);
  R->SubmitNt = Nt;
  R->SubmitOk = (Nt == 0) ? 1 : 0;
  if (R->SubmitOk == 0) {
    Info ("dec: the submission returned %s%s; the write table has %u entries and %u of them are addresses", NtStr (Nt),
          VpdNtMeaning (Nt), R->Entries, R->AddrEntries);
    if (Nt == VPD_NT_GPU_EXCEPTION) {
      A->DeviceLost = 1;                 /* 测试组在下一段开始之前重建设备 */
    }
    return 0;
  }

  D->FenceValue++;
  R->FenceValue = D->FenceValue;
  memset (&Sg, 0, sizeof (Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &D->hFence;
  Sg.MonitoredFenceValueArray = &R->FenceValue;
  SigNt = D3DKMTSignalSynchronizationObjectFromGpu (&Sg);
  R->SignalNt = SigNt;
  if (SigNt != 0) {
    Info ("dec: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s", (unsigned long long)R->FenceValue,
          NtStr (SigNt));
  }
  return 1;
}

/* 一帧的提交一半：准备（拷码流、出写表）→ 按帧读 0xE08 → 提交 → 信号栅栏。
   PerFrameCounters 为 1 时照现有的各组与 -fault 组在提交之前读一次 0xE08 并把本步的日志段清零；
   为 0 时这两件都不做（两核组）。两核组里两个上下文的作业交错，按帧的计数、Last 与完成行不能
   归到某一帧，改由每次运行前后两次读数判（vdecprobe_mcore.h 的 VpmRunVerdict）。
   返回 1 = 提交成功、栅栏已排入；0 = 这一帧没有提交（码流越界、库拒绝或提交失败），读数留在 R 里。
   VpdDecFrameComplete 在返回 0 时不再做任何事。 */
static inline int
VpdDecFrameBegin (APP *A, VPD_DEC *D, const VPD_FRAME_IN *In, VPD_FRAME_RESULT *R, int PerFrameCounters)
{
  RKG_VID_SUB_PRIV Sp;
  NTSTATUS         E08Nt = 0;
  int32_t          E08Status = 0;

  if (VpdDecFramePrep (A, D, In, R, &Sp) == 0) {
    return 0;
  }

  if (PerFrameCounters != 0) {
    if (VideoState (A, &R->Before, &E08Nt, &E08Status) == 0) {
      R->E08Ok = 0;
      R->E08Stage = "before the submission";
      R->E08Nt = E08Nt;
      R->E08Status = E08Status;
      Info ("dec: Escape 0xE08 VIDEO_STATE is not readable before the submission: nt=%s status=0x%08lX; the job "
            "counters cannot be compared", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
    }
    A->StepLen = 0u;
    A->Step[0] = '\0';
  }
  return VpdDecFrameSend (A, D, &Sp, R);
}

/* 一帧的完成一半：等 CPU 上的栅栏 → 读日志、读 0xE08 → 找完成行 → 判作业计数 → 查护栏 → 读回并算 CRC。
   PerFrameCounters 为 0 时（两核组）0xE08、完成行与 VpdStateOk 三件都不做，R->StateOk 置 1，
   只判栅栏、护栏与输出（输出由调用方按期望比）。
   返回 1 = 栅栏到点、护栏未变，且按帧时作业计数与 0x380 的读数符合；0 = 至少一条不满足，或提交
   一半没有提交成功。 */
static inline int
VpdDecFrameComplete (APP *A, VPD_DEC *D, const VPD_FRAME_IN *In, VPD_FRAME_RESULT *R, int PerFrameCounters)
{
  NTSTATUS E08Nt = 0;
  int32_t  E08Status = 0;
  uint32_t I;
  int      OkCore;

  if (R->SubmitOk == 0) {
    return 0;
  }
  R->FenceOk = VpdFenceWait (A, D->hFence, R->FenceValue, &R->FenceMs);
  if (PerFrameCounters != 0) {
    (void)StepRead (A);
    if (VideoState (A, &R->After, &E08Nt, &E08Status) == 0) {
      R->E08Ok = 0;
      if (R->E08Stage == NULL) {
        R->E08Stage = "after the submission";
        R->E08Nt = E08Nt;
        R->E08Status = E08Status;
      }
      Info ("dec: Escape 0xE08 VIDEO_STATE is not readable after the submission: nt=%s status=0x%08lX; the job "
            "counters cannot be judged", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
    }
    R->Last = R->After.Last;
    VpdJobLine (A, R);
    R->StateOk = VpdStateOk (R);
  } else {
    R->StateOk = 1;
  }

  R->GuardOk = VpdGuardCheck (&D->Stream, "stream", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Priv, "private table", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Rcb, "row buffer", 0xFFFFFFFFu, R);
  for (I = 0u; I < D->SurfaceCount; I++) {
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->Surf[I], "surface", I, R);
  }

  R->SurfaceIndex = (In->Pic != NULL) ? (uint32_t)In->Pic->CurrPic.Index7Bits : 0u;
  R->SurfaceIndexOk = ((In->Pic != NULL) && (R->SurfaceIndex < D->SurfaceCount)) ? 1 : 0;
  if (R->SurfaceIndexOk != 0) {
    R->Crc32 = VpdSurfaceCrc (D, R->SurfaceIndex, D->Width, D->Height);
  } else {
    R->Crc32 = 0u;
  }

  /* 输出比对由 VpdFrameTest 按期望做；这里只把与设备有关的三条合起来。 */
  OkCore = R->FenceOk && R->StateOk && R->GuardOk;
  return OkCore;
}

/* 一帧：两半依次调用、按帧判计数。单次解码的调用点（vdecprobe_fault.h 的 VpBadAddrFrame、VpQuietFrame、
   VpHwTimeoutFrame 等）用这一份；两核组用上面两半，标志为 0。 */
static inline int
VpdDecFrame (APP *A, VPD_DEC *D, const VPD_FRAME_IN *In, VPD_FRAME_RESULT *R)
{
  (void)VpdDecFrameBegin (A, D, In, R, 1);
  return VpdDecFrameComplete (A, D, In, R, 1);
}

/* 等驱动在本步（这一帧的提交之后）写出复位完成一行：驱动对错误位、硬件超时与页错误都会自己复位视频引擎，复位期间
   到达的提交只登记延迟完成、不执行，下一帧落在这一段里就没有被执行。上限 VPD_RESET_WAIT_MS；等到时打出复位开始与
   完成两行（各带复位前后两组 IOMMU 的读数），等不到时写一行说明。返回 1 = 等到。 */
static inline int
VpdWaitResetDone (APP *A, const char *Name)
{
  DWORD       T0 = GetTickCount ();
  const char *Hit;
  const char *Begin;

  for (;;) {
    (void)StepRead (A);
    Hit = LineFind (A, A->Step, "vdec: engine reset (", " done: ", 0);
    if ((Hit != NULL) || ((GetTickCount () - T0) >= VPD_RESET_WAIT_MS)) {
      break;
    }
    Sleep (VP_POLL_MS);
  }
  if (Hit == NULL) {
    Info ("%s: no \"vdec: engine reset (...) done\" line within %u ms after the failed frame: the next frame may be "
          "submitted while the engine is still being reset (it is then completed without being executed)", Name,
          VPD_RESET_WAIT_MS);
    return 0;
  }
  Begin = LineFind (A, A->Step, "vdec: engine reset (", " step(s), ", 0);
  if (Begin != NULL) {
    Info ("%s: log: %s", Name, OneLine (Begin));
  }
  Info ("%s: log: %s (waited %lu ms)", Name, OneLine (Hit), (unsigned long)(GetTickCount () - T0));
  return 1;
}

/* 一帧在设备上失败（栅栏没到，或作业计数与 0x380 的读数不符合完成）之后调用：先把驱动为本进程写下的失败行原文打出来
   （作业失败一行带 0x380 与两组 IOMMU 的读数，页错误一行带地址与读写），再等复位完成（VpdWaitResetDone）。 */
static inline void
VpdAfterDeviceFailure (APP *A, const char *Name)
{
  const char *Hit;

  Hit = LineFind (A, A->Step, "vdec: job ", " failed (", 1);
  if (Hit != NULL) {
    Info ("%s: log: %s", Name, OneLine (Hit));
  }
  Hit = LineFind (A, A->Step, "vdec: page fault group ", "pid ", 1);
  if (Hit != NULL) {
    Info ("%s: log: %s", Name, OneLine (Hit));
  }
  (void)VpdWaitResetDone (A, Name);
}

/* 一帧在 -file 路径上的结果类别（与 HEVC 文件解码的 VPDH_FILE_* 同值；本文件不依赖建段的头）。
   LibCode 出参是库的拒绝码，由调用方按能力之外的分类表定性。 */
#define VPD_FILE_PASS     0u  /* 四条判据全过 */
#define VPD_FILE_EARLY    1u  /* 进库之前就放弃（码流装不下、表面号越界） */
#define VPD_FILE_LIB      2u  /* 库拒绝了这一帧 */
#define VPD_FILE_CRITERIA 3u  /* 提交、栅栏、作业计数或护栏页不符 */

/*
 * 一帧并判（-file）：提交这一张图像，判四条判据（库的写表、提交返回、栅栏与作业计数、护栏页）
 * 并写一行 TEST 与读数行。文件建的段按输出次序在撞出（输出次序轮到时）比对 MD5，因此这里不比
 * 输出、不算期望。当前表面落点由 Surface、SurfaceOk 回给调用方，输出次序轮到时按它读回。
 * 返回 VPD_FILE_*。四条判据的不符只记在调用方的结论里（这一段余下的帧照常提交），进库之前放弃
 * 与库拒绝由调用方决定停段。
 */
static inline uint32_t
VpdFileFrameTest (APP *A, VPD_DEC *D, const VPD_FRAME_IN *In, const char *Name, uint32_t *LibCode,
                  char *Why, size_t Cap, uint32_t *Surface, int *SurfaceOk)
{
  VPD_FRAME_RESULT R;
  VPD_FRAME_RESULT R2;
  uint32_t         Rc;

  Why[0] = '\0';
  *LibCode = 0u;
  *Surface = 0u;
  *SurfaceOk = 0;
  memset (&R, 0, sizeof (R));
  (void)VpdDecFrameBegin (A, D, In, &R, 1);
  (void)VpdDecFrameComplete (A, D, In, &R, 1);
  R2 = R;

  if (R.BuildCode != 0u) {
    snprintf (Why, Cap, "library refused %s = %u (%s)", (R.Field != NULL) ? R.Field : "?", R.FieldValue,
              vcodec_h264_reason_name (R.BuildCode));
    *LibCode = R.BuildCode;
    Rc = VPD_FILE_LIB;
  } else if (R.SubmitOk == 0) {
    snprintf (Why, Cap, "submit returned %s (entries %u, addresses %u)%s", NtStr (R.SubmitNt), R2.Entries,
              R2.AddrEntries, VpdNtMeaning (R.SubmitNt));
    Rc = VPD_FILE_CRITERIA;
  } else if (R.FenceOk == 0) {
    snprintf (Why, Cap, "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R2.FenceValue, VPD_FRAME_MS, NtStr (R2.SignalNt), (unsigned long)R2.FenceMs);
    Rc = VPD_FILE_CRITERIA;
  } else if (R.StateOk == 0) {
    if (R2.E08Ok == 0) {
      snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX; the job "
                "counters cannot be judged", (R2.E08Stage != NULL) ? R2.E08Stage : "", NtStr (R2.E08Nt),
                (unsigned long)(ULONG)R2.E08Status);
    } else {
      snprintf (Why, Cap, "state: fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits "
                "3,4,5,7 clear)%s", R2.Before.Fail, R2.After.Fail, R2.Before.Timeout, R2.After.Timeout, R2.Last,
                (R2.JobNotExecuted != 0) ? "; the driver did not execute this frame (its completion line says "
                "\"not executed\": it was submitted while the video engine was being reset)" : "");
    }
    Rc = VPD_FILE_CRITERIA;
  } else if (R.GuardOk == 0) {
    if (R2.GuardBlock != NULL) {
      if (R2.GuardIndex != 0xFFFFFFFFu) {
        snprintf (Why, Cap, "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardIndex, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      } else {
        snprintf (Why, Cap, "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      }
    } else {
      snprintf (Why, Cap, "a guard page changed, but the failing block was not recorded");
    }
    Rc = VPD_FILE_CRITERIA;
  } else {
    Rc = VPD_FILE_PASS;
  }
  Test (Name, (Rc == VPD_FILE_PASS) ? 1 : 0, Why);
  if ((R.BuildCode == 0u) && (In->Pic != NULL)) {
    Info ("%s: entries=%u addresses=%u; surface[%u]%s; stride %u aligned height %u; field_pic_flag=%u "
          "field_coded=%u", Name, R2.Entries, R2.AddrEntries, R2.SurfaceIndex,
          (In->KeepSurface != 0) ? " (second field of a pair: the surface was not cleared)" : "",
          D->Layout.Surface.Stride, D->Layout.Surface.Height,
          (uint32_t)((In->Pic->field_pic_flag != 0) ? 1u : 0u), (unsigned)In->FieldCoded);
  }
  Info ("%s: fence %llu in %lu ms; state fail %u->%u timeout %u->%u last=0x%08X%s%s", Name,
        (unsigned long long)R2.FenceValue, (unsigned long)R2.FenceMs, R2.Before.Fail, R2.After.Fail,
        R2.Before.Timeout, R2.After.Timeout, R2.Last, (R2.E08Ok != 0) ? "" : " (0xE08 not read)",
        VpJobNote (R2.JobFound, R2.JobSearched));
  if (R2.JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s%s", Name, R2.JobVerdict, R2.JobUs,
          (R2.JobNotExecuted != 0) ? ", not executed" : "", R2.JobDecoder);
  }
  /* 进了库就记下表面落点，不论作业是否完整：输出次序轮到时照样按表面当时的内容算 MD5，
     判据的不符已经由上面那行记过一次。 */
  if ((R.BuildCode == 0u) && (R.SubmitOk != 0) && (R.SurfaceIndexOk != 0)) {
    *Surface = R.SurfaceIndex;
    *SurfaceOk = 1;
  }
  if ((R.BuildCode == 0u) && (R.SubmitOk != 0) && ((R.FenceOk == 0) || (R.StateOk == 0))) {
    VpdAfterDeviceFailure (A, Name);
  }
  return Rc;
}

/* 一帧并判：调两半，按期望比对输出，打印一行 TEST 与一行 INFO。ExpectBytes 是打包的
   NV12（行距等于宽度，亮度在前、色度在后）；ExpectCrc 与 HaveExpectedCrc 用于 MF 向量。两者都
   给时先逐字节比对，不同再按 CRC 说明。Name 是按组不同的 TEST 名。 */
static inline void
VpdFrameTest (APP *A, VPD_DEC *D, const VPD_FRAME_IN *In, const char *Name, const uint8_t *ExpectBytes,
              size_t ExpectBytesLen, uint32_t ExpectCrc, int HaveExpectedCrc)
{
  VPD_FRAME_RESULT R;
  VPD_FRAME_RESULT R2;
  char             Why[512];
  int              Ok;
  uint32_t         SurfaceIndex;

  memset (&R, 0, sizeof (R));
  (void)VpdDecFrameBegin (A, D, In, &R, 1);
  (void)VpdDecFrameComplete (A, D, In, &R, 1);
  R.HaveExpectedCrc = HaveExpectedCrc;
  R.ExpectedCrc = ExpectCrc;
  R.HaveCrcCheck = (ExpectBytes != NULL) || (HaveExpectedCrc != 0);
  if ((R.BuildCode == 0u) && (In->Pic != NULL)) {
    SurfaceIndex = In->Pic->CurrPic.Index7Bits;
    if (R.SurfaceIndexOk == 0) {
      R.OutputOk = 0;
    } else if (ExpectBytes != NULL) {
      R.OutputOk = VpdSurfaceBytesEqual (D, SurfaceIndex, D->Width, D->Height, ExpectBytes, ExpectBytesLen, &R.Mismatch);
    } else if (HaveExpectedCrc != 0) {
      R.OutputOk = (R.Crc32 == ExpectCrc) ? 1 : 0;
    } else {
      R.OutputOk = 1;
    }
  }
  R2 = R;
  Ok = ((R.BuildCode == 0u) && R.SubmitOk && R.FenceOk && R.StateOk && R.OutputOk && R.GuardOk) ? 1 : 0;
  if ((R.OutputOk == 0) && (R.SurfaceIndexOk != 0) && (A->SaveDir[0] != '\0')) {
    (void)VpdSaveSurface (D, R.SurfaceIndex, D->Width, D->Height, A->SaveDir, Name);
  }
  Why[0] = '\0';
  if (R.BuildCode != 0u) {
    snprintf (Why, sizeof (Why), "library refused %s = %u (%s)", (R.Field != NULL) ? R.Field : "?", R.FieldValue,
              vcodec_h264_reason_name (R.BuildCode));
  } else if (R.SubmitOk == 0) {
    snprintf (Why, sizeof (Why), "submit returned %s (entries %u, addresses %u)%s", NtStr (R.SubmitNt), R2.Entries,
              R2.AddrEntries, VpdNtMeaning (R.SubmitNt));
  } else if (R.FenceOk == 0) {
    snprintf (Why, sizeof (Why), "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R2.FenceValue, VPD_FRAME_MS, NtStr (R2.SignalNt), (unsigned long)R2.FenceMs);
  } else if (R.StateOk == 0) {
    if (R2.E08Ok == 0) {
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX; the job counters "
                "cannot be judged", (R2.E08Stage != NULL) ? R2.E08Stage : "", NtStr (R2.E08Nt),
                (unsigned long)(ULONG)R2.E08Status);
    } else {
      snprintf (Why, sizeof (Why), "state: fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits 3,4,5,7 clear)%s",
                R2.Before.Fail, R2.After.Fail, R2.Before.Timeout, R2.After.Timeout, R2.Last,
                (R2.JobNotExecuted != 0) ? "; the driver did not execute this frame (its completion line says "
                "\"not executed\": it was submitted while the video engine was being reset)" : "");
    }
  } else if (R.OutputOk == 0) {
    if (R2.SurfaceIndexOk == 0) {
      snprintf (Why, sizeof (Why), "surface index %u out of range (only %u surfaces are allocated)", R2.SurfaceIndex,
                D->SurfaceCount);
    } else if (ExpectBytes != NULL) {
      snprintf (Why, sizeof (Why), "output differs from the expected NV12 at packed byte %u (stride %u, crc 0x%08X)",
                (unsigned)R2.Mismatch, D->Layout.Surface.Stride, R2.Crc32);
    } else {
      snprintf (Why, sizeof (Why), "output crc 0x%08X differs from the expected 0x%08X (stride %u)", R2.Crc32,
                R2.ExpectedCrc, D->Layout.Surface.Stride);
    }
  } else if (R.GuardOk == 0) {
    if (R2.GuardBlock != NULL) {
      if (R2.GuardIndex != 0xFFFFFFFFu) {
        snprintf (Why, sizeof (Why), "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU address "
                  "0x%llX)", R2.GuardBlock, R2.GuardIndex, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      } else {
        snprintf (Why, sizeof (Why), "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU address "
                  "0x%llX)", R2.GuardBlock, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      }
    } else {
      snprintf (Why, sizeof (Why), "a guard page changed, but the failing block was not recorded");
    }
  }
  Test (Name, Ok, Why);
  Info ("%s: entries=%u addresses=%u; stream va=0x%llX size=%llu; private table va=0x%llX size=%llu; row buffer "
        "va=0x%llX size=%llu; surface count %u", Name, R2.Entries, R2.AddrEntries,
        (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Priv.Gpu, (unsigned long long)D->Priv.Bytes,
        (unsigned long long)D->Rcb.Gpu, (unsigned long long)D->Rcb.Bytes, D->SurfaceCount);
  {
    uint32_t Si;
    for (Si = 0u; Si < D->SurfaceCount; Si++) {
      Info ("%s: surface[%u] luma va=0x%llX colmv va=0x%llX size=%llu", Name, Si,
            (unsigned long long)D->Surf[Si].Gpu, (unsigned long long)D->Surfaces[Si].ColmvGpu,
            (unsigned long long)D->Surf[Si].Bytes);
    }
  }
  Info ("%s: fence %llu in %lu ms; state fail %u->%u timeout %u->%u last=0x%08X; crc 0x%08X%s%s",
        Name, (unsigned long long)R2.FenceValue, (unsigned long)R2.FenceMs, R2.Before.Fail,
        R2.After.Fail, R2.Before.Timeout, R2.After.Timeout, R2.Last, R2.Crc32,
        (R2.E08Ok != 0) ? "" : " (0xE08 not read)",
        VpJobNote (R2.JobFound, R2.JobSearched));
  if (R2.JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s%s", Name, R2.JobVerdict, R2.JobUs,
          (R2.JobNotExecuted != 0) ? ", not executed" : "", R2.JobDecoder);
  }
  if ((R2.BuildCode == 0u) && (R2.SubmitOk != 0) && (R2.FenceOk != 0) && (R2.SurfaceIndexOk != 0) &&
      (R2.OutputOk == 0)) {
    VpdOutputDiag (D, In, Name, R2.SurfaceIndex, ExpectBytes, ExpectBytesLen);
  }
  if ((R2.BuildCode == 0u) && (R2.SubmitOk != 0) && ((R2.FenceOk == 0) || (R2.StateOk == 0))) {
    VpdAfterDeviceFailure (A, Name);
  }
}

#endif /* VDECPROBE_DEC_H */
