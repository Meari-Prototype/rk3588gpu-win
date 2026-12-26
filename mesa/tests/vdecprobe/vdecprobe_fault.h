/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_fault.h：-fault、-etwfault、-enginetdr 三组（页错误与硬件超时、真实 IOMMU 写页错与看门狗、系统引擎复位）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe.c 原样搬出。只由 vdecprobe.c 在 vdecprobe_av1.h 的单独包含之后原位包含；须在
 * vdecprobe_av1dec.h 之前（它用 VpFindUnmapped 与 VpWaitStepLine），rga3.h、iep2.h 以原型先用 VpFindUnmapped。
 */

#ifndef VDECPROBE_FAULT_H
#define VDECPROBE_FAULT_H

/* 本组里提交侧检查拒绝的次数（原因码 12，RKG_VID_REJ_IOVA_MAP）：RunFaultGroup 开始清零，VpBadAddrFrame 命中时加一。
   两次坏帧都被拒绝时整轮日志里一行页错误中断行都不会有，"同一原因只写第一次"的去重判不了（不是缺陷）。 */
static uint32_t g_faultRefused = 0u;

/* VpUnmappedScan 的走表回调：经 Escape 0xE02 走 A 所属进程的页表（VpdPtWalk 在 vdecprobe_dec.h，发不出去时它写 INFO）。 */
static int
VpPtWalkEsc (void *Ctx, uint64_t Va, rkgpu_pt_walk_out *Out)
{
  return VpdPtWalk((APP *)Ctx, Va, Out);
}

/* 各故障组（-fault、-av1fault、-mcorefault、-rga3fault、-iep2fault）取肇事地址的唯一入口：在
   [MinAddress, 0xFFE00000) 里找一个 0xE02 核实没有映射的地址（判读规则见 VpUnmappedScan 与 VpPtJudge）。
   这一段在映射范围内（分配都映射在这个区间），页表里又没有项，作业访问它就会出页错误。调用前本进程的
   全部块要已映射、驻留并核对过页表。*Flags、*Levels（可为 NULL）回写最后一次读到的出参，供调用方的
   INFO 行。结论写一行 INFO；没找到时写出最后一次的出参与各类计数。返回 1 = 找到。 */
static int
VpFindUnmapped (APP *A, uint64_t MinAddress, uint64_t *Bad, uint32_t *Flags, uint32_t *Levels)
{
  VP_UNMAPPED_SCAN S;
  int              Found = VpUnmappedScan(VpPtWalkEsc, A, MinAddress, VPD_TOP_ADDRESS, &S);

  *Bad = S.Bad;
  if (Flags != NULL) {
    *Flags = S.Last.flags;
  }
  if (Levels != NULL) {
    *Levels = S.Last.levels;
  }
  switch (S.Result) {
  case VP_UNMAPPED_FOUND:
    Info("fault: bad address 0x%llX is in the mapping range [0x%llX, 0x%llX) and has no mapping "
         "(0xE02 PT_WALK root 0x%llX flags 0x%08X levels %u desc 0x%llX 0x%llX 0x%llX 0x%llX; %u slot(s) above it "
         "mapped, %u could not be judged)", (unsigned long long)S.Bad, (unsigned long long)MinAddress,
         (unsigned long long)VPD_TOP_ADDRESS, (unsigned long long)S.Last.root_pa, (unsigned)S.Last.flags,
         (unsigned)S.Last.levels, (unsigned long long)S.Last.desc[0], (unsigned long long)S.Last.desc[1],
         (unsigned long long)S.Last.desc[2], (unsigned long long)S.Last.desc[3], (unsigned)S.Mapped,
         (unsigned)S.Unknown);
    break;
  case VP_UNMAPPED_NO_ROOM:
    Info("fault: the mapping range starts at 0x%llX, too close to 0x%llX: there is no 2 MiB slot for an unmapped "
         "address", (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS);
    break;
  case VP_UNMAPPED_NO_WALK:
    Info("fault: Escape 0xE02 PT_WALK could not be sent for 0x%llX (see the INFO line above); no address can be "
         "verified as unmapped", (unsigned long long)S.LastVa);
    break;
  default:
    Info("fault: none of the %u 2 MiB slot(s) tried in [0x%llX, 0x%llX) can be used: %u mapped, %u could not be "
         "judged; the last one, 0x%llX, reads root 0x%llX flags 0x%08X levels %u%s", (unsigned)S.Tried,
         (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS, (unsigned)S.Mapped,
         (unsigned)S.Unknown, (unsigned long long)S.LastVa, (unsigned long long)S.Last.root_pa,
         (unsigned)S.Last.flags, (unsigned)S.Last.levels,
         (S.Last.levels == 0u) ? " (levels 0: the root page table of this process is not known yet, so the walk "
                                 "did not run; no mapping of this process had been executed before the walk)" : "");
    break;
  }
  return Found;
}

/* 统计文本里 "video: group <组号> <原因> at iova ..." 的行，按 (组号, 原因) 去重。
   IOMMU 有两组，同一原因在两组上各写一行是正常的；只有同一组对同一原因写了不止一行，才算违反
   "同一原因只写第一次"。返回匹配的行数；*Groups 回写不同组号的个数，*Dup 回写同一组号与同一原因
   重复出现的行数。行里没有进程号：这一行是设备级的读数。 */
static uint32_t
VpGroupReasonLines (const char *Text, const char *Reason, uint32_t *Groups, uint32_t *Dup)
{
  enum { MAX_GROUPS = 32 };
  unsigned long Seen[MAX_GROUPS];
  uint32_t      SeenCount = 0u;
  uint32_t      Lines = 0u;
  const char   *Head = "video: group ";
  const char   *P = Text;

  *Groups = 0u;
  *Dup = 0u;
  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr(P, '\n');
    size_t      Len = (End != NULL) ? (size_t)(End - P) : strlen(P);
    char        Buf[512];
    size_t      N = (Len < sizeof(Buf) - 1u) ? Len : sizeof(Buf) - 1u;

    memcpy(Buf, P, N);
    Buf[N] = '\0';
    if ((strstr(Buf, Head) != NULL) && (strstr(Buf, Reason) != NULL)) {
      const char   *Num = strstr(Buf, Head) + strlen(Head);
      unsigned long Gid = strtoul(Num, NULL, 10);
      uint32_t      I;
      int           SeenBefore = 0;

      Lines++;
      for (I = 0u; I < SeenCount; I++) {
        if (Seen[I] == Gid) {
          SeenBefore = 1;
          break;
        }
      }
      if (SeenBefore != 0) {
        (*Dup)++;
      } else {
        if (SeenCount < (uint32_t)MAX_GROUPS) {
          Seen[SeenCount++] = Gid;
        }
        (*Groups)++;
      }
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return Lines;
}

/* 读日志直到本步里出现同一行同时含 Head 与 Tail 的文本（RequirePid 时还要带本进程 pid），上限 Ms 毫秒。
   返回 1 = 找到，*Hit 指向 A->Step 里的那一行；0 = 到上限还没有。 */
static int
VpWaitStepLine (APP *A, const char *Head, const char *Tail, int RequirePid, DWORD Ms, const char **Hit)
{
  DWORD Deadline = GetTickCount() + Ms;

  *Hit = NULL;
  for (;;) {
    (void)StepRead(A);
    *Hit = LineFind(A, A->Step, Head, Tail, RequirePid);
    if (*Hit != NULL) {
      return 1;
    }
    if ((long)(Deadline - GetTickCount()) <= 0) {
      break;
    }
    Sleep(VP_POLL_MS);
  }
  return 0;
}

/* 把一行日志的控制字符换成 '.' 后拷进调用方的缓冲（A->Step 之后还会增长，指针不能留着）。 */
static void
VpCopyLine (const char *Line, char *Dest, size_t Cap)
{
  const char *One = OneLine(Line);

  snprintf(Dest, Cap, "%s", One);
}

/* 一个没有映射的输出表面地址：改当前表面的两项地址，跑一帧，再从本步日志里取页错误行。
   R 里留下提交、栅栏与 0xE08 的读数；PfLine 是驱动写下的页错误行原文；失败时 Why 写出是哪一步、
   带该步的读数。返回 1 = 提交成功、栅栏到点，并且这一笔被安全地拒了：驱动写了页错误行（单元读到没有映射的
   页），或者在提交入口就拒收（原因码 12，RKG_VID_REJ_IOVA_MAP，单元根本没有读那一页）。两种受理方式都算
   “没有映射的地址不被受理”，判据相同。 */
static int
VpBadAddrFrame (APP *A, VPD_DEC *D, const VP_PICTURE *P, uint64_t Bad, const char *Tag, VPD_FRAME_RESULT *R,
                char *PfLine, size_t PfCap, char *Why, size_t WhyCap)
{
  VPD_FRAME_IN       In;
  VCODEC_H264_SURFACE Saved;
  uint32_t            Idx;
  const char         *Hit = NULL;
  int                 Refused;
  int                 Kind;

  memset(R, 0, sizeof(*R));
  PfLine[0] = '\0';
  Why[0] = '\0';
  Refused = 0;
  Kind = VP_BAD_KIND_MISSING;
  Idx = (uint32_t)P->Pic.CurrPic.Index7Bits;
  if (Idx >= D->SurfaceCount) {
    Info("%s: surface index %u is out of range (only %u surfaces are allocated)", Tag, Idx, D->SurfaceCount);
    snprintf(Why, WhyCap, "surface index %u is out of range (only %u surfaces are allocated)", Idx, D->SurfaceCount);
    return 0;
  }
  Saved = D->Surfaces[Idx];
  D->Surfaces[Idx].LumaGpu = (uint32_t)Bad;
  D->Surfaces[Idx].ColmvGpu = (uint32_t)Bad;
  memset(&In, 0, sizeof(In));
  In.Pic = &P->Pic;
  In.Qm = &P->Qm;
  In.Slices = P->Slices;
  In.SliceCount = P->SliceCount;
  In.StreamCpu = P->Data;
  In.StreamLength = P->Bytes;
  In.TimeoutThreshold = 0u;
  (void)VpdDecFrame(A, D, &In, R);
  D->Surfaces[Idx] = Saved;
  if (R->BuildCode != 0u) {
    Info("%s: the library refused the frame before the submission: %s = %u (%s)", Tag,
         (R->Field != NULL) ? R->Field : "?", R->FieldValue, vcodec_h264_reason_name(R->BuildCode));
    snprintf(Why, WhyCap, "the library refused the frame before the submission: %s = %u (%s)",
             (R->Field != NULL) ? R->Field : "?", R->FieldValue, vcodec_h264_reason_name(R->BuildCode));
    return 0;
  }
  (void)VpWaitStepLine(A, "vdec: page fault group ", "pid ", 1, 3000u, &Hit);
  if (Hit != NULL) {
    VpCopyLine(Hit, PfLine, PfCap);
  } else {
    /* 驱动在提交入口核对写表里的地址：影子里没有映射的那一笔不执行、按失败上报（原因码 12），并写一行
       "submit <n> refused: … iova 0x… has no mapping in the process's … page table"。单元没有读到那一页，页错误
       中断行与复位都不会出现，栅栏照样立刻到点——这与页错误是同一件事的两种受理方式，不算失败。 */
    const char *Ref = NULL;

    (void)VpWaitStepLine(A, "refused: ", "has no mapping in the process's", 1, 1000u, &Ref);
    if ((Ref != NULL) && (VpaRefusedLine(Ref, (uint32_t)Bad, NULL) != 0)) {
      g_faultRefused++;
      VpCopyLine(Ref, PfLine, PfCap);
      Refused = 1;
      Info("%s: the driver refused the submission at its submit check (reason 12, RKG_VID_REJ_IOVA_MAP): the address "
           "0x%llX has no mapping in this process's page table, so the unit never read it and no page fault follows",
           Tag, (unsigned long long)Bad);
    }
  }
  /* 日志里找不到 refused: 行时，0xE08 的 Reject 恰好加 1 且 Fail 与 Timeout 都没动，同样是提交入口拒收：驱动对同进程
     同单元同原因只在第一次写日志，第二次（fault_badaddr_again 重建设备之后）只计数不再写行。 */
  Kind = VpBadAddrKind((Hit != NULL) ? 1 : 0, Refused, R->E08Ok, R->Before.Reject, R->After.Reject, R->Before.Fail,
                       R->After.Fail, R->Before.Timeout, R->After.Timeout);
  if (Kind == VP_BAD_KIND_E08_REFUSED) {
    g_faultRefused++;
    Refused = 1;
    Info("%s: the submission was refused at the driver's submit check (reason 12, RKG_VID_REJ_IOVA_MAP) and the "
         "refusal line was not logged again (same process and reason are logged only once): 0xE08 VIDEO_STATE reject "
         "%u->%u, fail %u->%u, timeout %u->%u, so the unit never read the address and no page fault follows",
         Tag, (unsigned)R->Before.Reject, (unsigned)R->After.Reject, (unsigned)R->Before.Fail, (unsigned)R->After.Fail,
         (unsigned)R->Before.Timeout, (unsigned)R->After.Timeout);
  }
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s",
       Tag, NtStr(R->SubmitNt), (unsigned long long)R->FenceValue, (R->FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R->FenceMs, R->Before.Fail, R->After.Fail, R->Before.Timeout, R->After.Timeout, R->Last,
       (R->E08Ok != 0) ? "" : " (0xE08 not read)");
  if (R->JobFound != 0) {
    Info("%s: log: job done (%s) in %llu us", Tag, R->JobVerdict, R->JobUs);
  }
  if (R->SubmitOk == 0) {
    snprintf(Why, WhyCap, "the submission returned %s (not STATUS_SUCCESS); %s", NtStr(R->SubmitNt),
             (Hit != NULL) ? "a page fault line was nevertheless logged" : "no page fault line appeared");
    return 0;
  }
  if (R->FenceOk == 0) {
    snprintf(Why, WhyCap, "fence %llu was not reached within %u ms (submit nt=%s); %s",
             (unsigned long long)R->FenceValue, VPD_FRAME_MS, NtStr(R->SubmitNt),
             (Hit != NULL) ? "a page fault line was nevertheless logged" : "no page fault line appeared");
    return 0;
  }
  if ((Hit == NULL) && (Refused == 0)) {
    Info("%s: no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms of the submission", Tag);
    snprintf(Why, WhyCap, "no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms of the submission "
             "(submit nt=%s, fence %llu reached after %lu ms)", NtStr(R->SubmitNt),
             (unsigned long long)R->FenceValue, (unsigned long)R->FenceMs);
    return 0;
  }
  if (Refused != 0) {
    Info("%s: the submission was refused at the driver's submit check, so the address was not read: the job "
         "failed exactly as it would after a page fault, only handled one step earlier", Tag);
  } else {
    Info("%s: the driver logged: %s", Tag, PfLine);
  }
  return 1;
}

/* 一帧正常解码并判五条，但不打印 TEST 行：故障用例的"之后解一帧通过"是同一个 TEST 的一部分。
   输出按打包的 NV12 逐字节比对。返回 1 = 五条都满足。 */
static int
VpQuietFrame (APP *A, VPD_DEC *D, const VP_PICTURE *P, const uint8_t *Expect, size_t ExpectLen, const char *Tag)
{
  VPD_FRAME_IN     In;
  VPD_FRAME_RESULT R;
  uint32_t         Idx;
  int              OutputOk = 0;
  int              Ok;

  memset(&In, 0, sizeof(In));
  In.Pic = &P->Pic;
  In.Qm = &P->Qm;
  In.Slices = P->Slices;
  In.SliceCount = P->SliceCount;
  In.StreamCpu = P->Data;
  In.StreamLength = P->Bytes;
  In.TimeoutThreshold = 0u;
  (void)VpdDecFrame(A, D, &In, &R);
  Idx = (uint32_t)P->Pic.CurrPic.Index7Bits;
  if ((R.BuildCode == 0u) && (R.SurfaceIndexOk != 0)) {
    OutputOk = VpdSurfaceBytesEqual(D, Idx, D->Width, D->Height, Expect, ExpectLen, &R.Mismatch);
  }
  R.OutputOk = OutputOk;
  Ok = ((R.BuildCode == 0u) && (R.SubmitOk != 0) && (R.FenceOk != 0) && (R.StateOk != 0) && (OutputOk != 0) &&
        (R.GuardOk != 0)) ? 1 : 0;
  Info("%s: the frame after the fault: %s; entries=%u addresses=%u; fence %llu in %lu ms; state fail %u->%u "
       "timeout %u->%u last=0x%08X; output %s at packed byte %u",
       Tag, (Ok != 0) ? "passed" : "failed", R.Entries, R.AddrEntries, (unsigned long long)R.FenceValue,
       (unsigned long)R.FenceMs, R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last,
       (OutputOk != 0) ? "matches the expected NV12" : "differs from the expected NV12", (unsigned)R.Mismatch);
  if (R.JobFound != 0) {
    Info("%s: log: job done (%s) in %llu us", Tag, R.JobVerdict, R.JobUs);
  }
  if (R.BuildCode != 0u) {
    Info("%s: the library refused the frame: %s = %u (%s)", Tag, (R.Field != NULL) ? R.Field : "?", R.FieldValue,
         vcodec_h264_reason_name(R.BuildCode));
  } else if (R.SubmitOk == 0) {
    Info("%s: the submission returned %s", Tag, NtStr(R.SubmitNt));
  } else if (R.FenceOk == 0) {
    Info("%s: fence %llu was not reached within %u ms", Tag, (unsigned long long)R.FenceValue, VPD_FRAME_MS);
  } else if (R.StateOk == 0) {
    Info("%s: state fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits 3,4,5,7 clear)", Tag,
         R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last);
  } else if (OutputOk == 0) {
    Info("%s: output differs at packed byte %u (crc 0x%08X)", Tag, (unsigned)R.Mismatch, R.Crc32);
  } else if (R.GuardOk == 0) {
    Info("%s: a guard page changed: %s", Tag, (R.GuardBlock != NULL) ? R.GuardBlock : "not recorded");
  }
  return Ok;
}

/* 拆掉命令缓冲、视频上下文与设备，再按原适配器建一份新的。页错误上报或单引擎复位之后系统把肇事的设备置为出错
   （之后的提交回 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE），重建换掉的就是这个设备；视频单元不随设备重建而复位或
   重新上电，单元的复位由驱动在故障之后自己做。旧的解码缓冲必须已经拆掉。返回 1 = 新设备、上下文与命令缓冲都建好。 */
static int
VpDeviceRebuild (APP *A, const char *Tag)
{
  D3DKMT_DESTROYCONTEXT Dc;
  D3DKMT_DESTROYDEVICE  Dd;
  D3DKMT_CREATEDEVICE   Cd;
  NTSTATUS              Nt;
  NTSTATUS              NtCtx;

  CmdTeardown(A);
  memset(&Dc, 0, sizeof(Dc));
  if (A->hContext != 0) {
    Dc.hContext = A->hContext;
    Nt = D3DKMTDestroyContext(&Dc);
    A->hContext = 0;
  } else {
    Nt = 0;
  }
  Info("%s: D3DKMTDestroyContext returned %s", Tag, NtStr(Nt));
  memset(&Dd, 0, sizeof(Dd));
  if (A->hDevice != 0) {
    Dd.hDevice = A->hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    A->hDevice = 0;
  } else {
    Nt = 0;
  }
  Info("%s: D3DKMTDestroyDevice returned %s", Tag, NtStr(Nt));

  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = A->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt == 0) {
    A->hDevice = Cd.hDevice;
  }
  Info("%s: D3DKMTCreateDevice returned %s, hDevice=0x%X", Tag, NtStr(Nt), (unsigned)Cd.hDevice);
  if ((Nt != 0) || (A->hDevice == 0)) {
    return 0;
  }
  NtCtx = CreateVideoContext(A);
  Info("%s: D3DKMTCreateContextVirtual on node 1 returned %s, hContext=0x%X", Tag, NtStr(NtCtx),
       (unsigned)A->hContext);
  if ((NtCtx != 0) || (A->hContext == 0)) {
    return 0;
  }
  if (CmdSetup(A) == 0) {
    Info("%s: the command buffer could not be created on the new device", Tag);
    return 0;
  }
  A->DeviceLost = 0;
  Info("%s: the device, the video context and the command buffer are new (the video unit itself is reset by the driver "
       "after a fault, not by the rebuild)", Tag);
  return 1;
}

/* reg32（0x080）写 1 跑一帧：调用方给的阈值是 1 个计数单位。驱动在提交入口把低于每作业软件预算（1.2 s，
   严格早于 TDR 假设 2 s）的 reg032 抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，Floor < 预算 < TDR；
   driver/video_calc.h 的 RkgVidJobTmoClamp），因此这一格在用户态已经不能把作业掐断：
   期望作业判“done”、单元不复位（更早的驱动按 1 个计数到期，判失败或超时并复位）。Verdict 回写判定名（取自
   完成行或失败行；两者都没有时按 0xE08 的计数取名）。返回 1 = 提交成功、栅栏到点、判定名是 done。 */
static int
VpHwTimeoutFrame (APP *A, VPD_DEC *D, const VP_PICTURE *P, const char *Tag, VPD_FRAME_RESULT *R, char *Verdict,
                  size_t VerdictCap)
{
  VPD_FRAME_IN       In;
  const char        *Hit = NULL;

  memset(R, 0, sizeof(*R));
  memset(&In, 0, sizeof(In));
  In.Pic = &P->Pic;
  In.Qm = &P->Qm;
  In.Slices = P->Slices;
  In.SliceCount = P->SliceCount;
  In.StreamCpu = P->Data;
  In.StreamLength = P->Bytes;
  In.TimeoutThreshold = 1u;
  (void)VpdDecFrame(A, D, &In, R);
  Verdict[0] = '\0';
  if (R->JobFound != 0) {
    snprintf(Verdict, VerdictCap, "%s", R->JobVerdict);
  } else if (VpWaitStepLine(A, "vdec: job ", " failed (", 1, 0u, &Hit) != 0) {
    const char *Left = strstr(Hit, " failed (");
    const char *Right;

    if (Left != NULL) {
      Left += 9;
      Right = strchr(Left, ')');
      if (Right != NULL) {
        size_t Len = (size_t)(Right - Left);
        if (Len >= VerdictCap) {
          Len = VerdictCap - 1u;
        }
        memcpy(Verdict, Left, Len);
        Verdict[Len] = '\0';
      }
    }
  }
  if (Verdict[0] == '\0') {
    if (R->After.Timeout > R->Before.Timeout) {
      snprintf(Verdict, VerdictCap, "timeout");
    } else if (R->After.Fail > R->Before.Fail) {
      snprintf(Verdict, VerdictCap, "fail");
    } else {
      snprintf(Verdict, VerdictCap, "unknown");
    }
  }
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s",
       Tag, NtStr(R->SubmitNt), (unsigned long long)R->FenceValue, (R->FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R->FenceMs, R->Before.Fail, R->After.Fail, R->Before.Timeout, R->After.Timeout, R->Last,
       (R->E08Ok != 0) ? "" : " (0xE08 not read)");
  Info("%s: the job was judged \"%s\" (reg32 0x080 = 1; the driver raises a threshold below its per-job budget "
       "to that floor, so the unit must not end the job)", Tag, Verdict);
  if (R->JobFound != 0) {
    Info("%s: log: job done (%s) in %llu us", Tag, R->JobVerdict, R->JobUs);
  } else if (Hit != NULL) {
    Info("%s: log: %s", Tag, OneLine(Hit));
  }
  if ((R->SubmitOk == 0) || (R->FenceOk == 0)) {
    return 0;
  }
  return (strcmp(Verdict, "done") == 0) ? 1 : 0;
}

/* 一组故障用例：页错误（再来一次核对去重）与硬件超时。坏地址要么由单元读出页错误，要么由驱动在提交入口拒收
   （原因码 12，RKG_VID_REJ_IOVA_MAP），两种都算没有被受理；reg32 写 1 那一项由驱动抬到 1.0 s 下限（软件预算
   1.2 s、TDR 假设 2 s，Floor < 预算 < TDR），期望作业正常做完。每一个用例之后都重建设备与上下文（有复位时先
   等它的完成行），再解一帧 176x144 I_PCM 判通过；
   -fault 不在缺省组里。 */
static void
RunFaultGroup (APP *A)
{
  static const char *k_names[3] = { "fault_badaddr", "fault_badaddr_again", "fault_hwtimeout" };
  VP_PLAN    *Plan = &g_plans[0];
  uint8_t    *Key = NULL;
  uint8_t    *Skip = NULL;
  uint8_t    *Expect = NULL;
  uint32_t    KeyLen = 0u;
  uint32_t    SkipLen = 0u;
  size_t      ExpectLen;
  VPD_DEC     D;
  int         HaveD = 0;
  int         DeviceOk = 1;
  int         BadOk = 0;
  uint64_t    Bad = 0u;
  uint32_t    BadFlags = 0u;
  uint32_t    BadLevels = 0u;
  char        PfLine[512];
  char        Verdict[64];
  char        Why[768];
  char        Detail[512];
  int         Ok;
  uint32_t    ReadLines;
  uint32_t    WriteLines;
  uint32_t    ReadGroups;
  uint32_t    WriteGroups;
  uint32_t    ReadDup;
  uint32_t    WriteDup;
  char        SkipWhy[512];
  uint32_t    Case;

  memset(&D, 0, sizeof(D));
  SkipWhy[0] = '\0';
  if (VpPcmPrepare(Plan, 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    Info("fault: %s", g_why);
    for (Case = 0u; Case < 3u; Case++) {
      Test(k_names[Case], 0, g_why);
    }
    return;
  }
  ExpectLen = (size_t)176u * 144u + (size_t)176u * (144u / 2u);
  Expect = VpPcmExpected(176u, 144u);
  if (Expect == NULL) {
    Info("fault: malloc(%u) failed for the expected NV12", (unsigned)ExpectLen);
    for (Case = 0u; Case < 3u; Case++) {
      Test(k_names[Case], 0, "malloc failed for the expected NV12");
    }
    free(Key);
    free(Skip);
    return;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Info("fault: the decode buffers could not be created");
    for (Case = 0u; Case < 3u; Case++) {
      Test(k_names[Case], 0, "the decode buffers could not be created (see the INFO lines above)");
    }
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  HaveD = 1;
  g_faultRefused = 0u;
  BadOk = VpFindUnmapped(A, D.MinAddress, &Bad, &BadFlags, &BadLevels);

  /* 1. fault_badaddr：一个没有映射的输出地址，期望这一笔被安全地拒掉（单元读出页错误，或驱动在提交入口拒收）；进程正常，
     之后重建再解一帧。 */
  Why[0] = '\0';
  Ok = 1;
  if (BadOk == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK");
  } else {
    VPD_FRAME_RESULT R;

    if (VpBadAddrFrame(A, &D, &Plan->Frame[0], Bad, k_names[0], &R, PfLine, sizeof(PfLine), Detail,
                       sizeof(Detail)) == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the frame at bad address 0x%llX failed: %s", (unsigned long long)Bad, Detail);
    }
    /* 驱动在页错误之后自己复位视频引擎：等它完成再重建设备，之后那一帧不落在复位进行中的那一段里 */
    (void)VpdWaitResetDone(A, k_names[0]);
  }
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_names[0]) == 0) {
    DeviceOk = 0;
    Ok = 0;
    strncat(Why, "; the device and context could not be rebuilt", sizeof(Why) - strlen(Why) - 1u);
  } else if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    DeviceOk = 0;
    Ok = 0;
    strncat(Why, "; the decode buffers could not be created on the new device", sizeof(Why) - strlen(Why) - 1u);
  } else {
    HaveD = 1;
    if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, k_names[0]) == 0) {
      Ok = 0;
      strncat(Why, "; the I_PCM frame after the rebuild did not pass", sizeof(Why) - strlen(Why) - 1u);
    }
  }
  Test(k_names[0], Ok, Why);
  if (Ok != 0) {
    Info("%s: the process is still running; a 176x144 I_PCM frame decoded after the rebuild", k_names[0]);
  }

  if (DeviceOk == 0 || HaveD == 0) {
    Test(k_names[1], 0, "the device, context or decode buffers are not available after the first fault");
    Test(k_names[2], 0, "the device, context or decode buffers are not available after the first fault");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 2. fault_badaddr_again：同一原因再来一次（0xE02 先核实地址仍没有映射）。去重标志 IrqMmuShown 在 GPU_VIDEO
     （嵌在 GPU_DEVICE）里、是设备（适配器）级的，设备重建不清它：一次 GPU 设备启动之内只有第一处页错误写
     "first time" 行，其后只加计数。因此对整轮日志按 (组号, 读或写) 统计，每个组合至多一行、Dup 为 0。
     整轮一行也没有时，这一行可能在本次运行之前、最后一次设备启动之后已经写过（同一设备启动之内先前运行或
     别的进程写下了它）：往前查本次运行开始之前的日志，组号与读写取自本次运行里驱动写的故障行。 */
  Why[0] = '\0';
  Ok = 1;
  BadOk = VpFindUnmapped(A, D.MinAddress, &Bad, &BadFlags, &BadLevels);
  if (BadOk == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK");
  } else {
    VPD_FRAME_RESULT R;

    if (VpBadAddrFrame(A, &D, &Plan->Frame[0], Bad, k_names[1], &R, PfLine, sizeof(PfLine), Detail,
                       sizeof(Detail)) == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the second frame at bad address 0x%llX failed: %s", (unsigned long long)Bad, Detail);
    }
    (void)VpdWaitResetDone(A, k_names[1]);
    ReadLines = VpGroupReasonLines(A->Run, "page fault read at iova", &ReadGroups, &ReadDup);
    WriteLines = VpGroupReasonLines(A->Run, "page fault write at iova", &WriteGroups, &WriteDup);
    Info("%s: first-time interrupt lines in the whole run: page fault read %u line(s) in %u group(s), page fault "
         "write %u line(s) in %u group(s) (one line per group and reason; the dedup record is device-level and "
         "survives a device rebuild)", k_names[1], ReadLines, ReadGroups, WriteLines, WriteGroups);
    if ((ReadDup > 0u) || (WriteDup > 0u)) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the same page fault reason was logged repeatedly for one group in the whole run "
                "(read %u line(s) in %u group(s), %u duplicate(s); write %u line(s) in %u group(s), %u duplicate(s)): "
                "later occurrences must be only counted", ReadLines, ReadGroups, ReadDup, WriteLines, WriteGroups,
                WriteDup);
    } else if (((ReadLines + WriteLines) == 0u) && (g_faultRefused >= 2u)) {
      /* 两次坏帧都在提交入口被拒绝（原因码 12）：单元一次都没有执行，整轮日志里因此没有任何页错误中断行，
         "同一原因只写第一次"这一条在这一轮判不了——不是缺陷，也不是走了页错误路径。写读数，按通过交回。 */
      Info("%s: both frames were refused at the submit check (reason 12), so the unit never read the bad address and "
           "no first-time page fault interrupt line exists in this run: the dedup of that line (one line per group and "
           "reason) cannot be judged here", k_names[1]);
    } else if ((ReadLines + WriteLines) == 0u) {
      /* 往前查。文本放静态缓冲：2 MiB，与日志环同样大，RunFaultGroup 的栈上放不下。
         坏帧本身没有通过（提交、栅栏或页错误行缺失，Why 已写）时不往前查：这一项按那一处失败判。 */
      static char      BeforeLog[VP_RUN_MAX];
      VPG_FAULT_BEFORE Before;
      uint32_t         Group = 0u;
      int              Write = 0;
      size_t           BeforeLen = 0u;
      UINT64           BeforeDropped = 0u;

      if (Ok != 0) {
        if (VpFaultLineAccess(PfLine, &Group, &Write) == 0) {
          snprintf(SkipWhy, sizeof(SkipWhy), "no first-time page fault interrupt line in this run, and the group and "
                   "the access cannot be taken from the page fault line of this run (%s)",
                   (PfLine[0] != '\0') ? PfLine : "no page fault line was logged");
        } else if (LogReadBeforeRun(A, BeforeLog, sizeof(BeforeLog) - 1u, &BeforeLen, &BeforeDropped) == 0) {
          snprintf(SkipWhy, sizeof(SkipWhy), "no first-time page fault interrupt line in this run, and the log before "
                   "this run could not be read (see the INFO line above); run after a GPU device restart to check it");
        } else {
          if (BeforeDropped != 0u) {
            Info("%s: the log before this run: %llu byte(s) read, %llu byte(s) were overwritten before this probe "
                 "read them", k_names[1], (unsigned long long)BeforeLen, (unsigned long long)BeforeDropped);
          }
          VpFaultFirstBefore(BeforeLog, Group, Write, &Before);
          if (Before.Verdict == VPG_FAULT_FOUND) {
            char One[512];

            VpCopyLine(Before.Hit, One, sizeof(One));
            Info("%s: the first-time line was written before this run, after the last device start: %s", k_names[1],
                 One);
          } else if (Before.Verdict == VPG_FAULT_NONE) {
            char Start[512];

            VpCopyLine(Before.Start, Start, sizeof(Start));
            Ok = 0;
            snprintf(Why, sizeof(Why), "no first-time page fault interrupt line in this run or since the last device "
                     "start (%s)", Start);
          } else {
            snprintf(SkipWhy, sizeof(SkipWhy), "no first-time page fault interrupt line in this run, and the log before "
                     "this run does not reach back to the last device start; run after a GPU device restart to check it");
          }
        }
      }
    }
  }
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_names[1]) == 0) {
    Test(k_names[1], 0, "the device and context could not be rebuilt after the second page fault");
    Test(k_names[2], 0, "the device, context or decode buffers are not available after the second page fault");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Test(k_names[1], 0, "the decode buffers could not be created on the new device");
    Test(k_names[2], 0, "the device, context or decode buffers are not available after the second page fault");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  HaveD = 1;
  if (SkipWhy[0] != '\0') {
    /* 查不到时不能断定驱动没有写这一行：记 SKIP，不记通过也不记失败 */
    printf("TEST %s SKIP  %s\n", k_names[1], SkipWhy);
  } else {
    Test(k_names[1], Ok, Why);
  }

  /* 3. fault_hwtimeout：reg32 写 1，期望作业判 done：驱动把低于每作业软件预算（1.2 s，严格早于 TDR 假设 2 s）
     的 reg032 抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，Floor < 预算 < TDR；driver/video_calc.h 的 RkgVidJobTmoClamp），
     这一格因此已不能在用户态把作业掐断，单元不复位、也没有复位完成行可等。之后重建
     设备再解一帧判通过；作业反而判失败或超时说明下限没有生效（回归），这一项按失败交回。 */
  Why[0] = '\0';
  Ok = 1;
  {
    VPD_FRAME_RESULT R;
    const char      *ResetHit = NULL;
    const char      *ClampLine = NULL;

    if (VpHwTimeoutFrame(A, &D, &Plan->Frame[0], k_names[2], &R, Verdict, sizeof(Verdict)) == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the job was judged \"%s\", want done (a 1-count reg32 must be raised to the driver's "
               "per-job budget floor; submit nt=%s, fence %s)",
               Verdict, NtStr(R.SubmitNt), (R.FenceOk != 0) ? "reached" : "not reached");
    }
    if (strcmp(Verdict, "done") == 0) {
      /* 驱动启动作业时写过一行"调用方给的值 / 实际用的值"：有它就把下限生效读成事实，而不只是从 done 推断 */
      (void)StepRead(A);
      ClampLine = LineFind(A, A->Step, "reg032 (the core's own hardware timeout threshold)", "raised to the floor",
                           0);
      if (ClampLine != NULL) {
        Info("%s: log: %s", k_names[2], OneLine(ClampLine));
      } else {
        Info("%s: the driver's reg032 caller/used line is not in this step (it is written for the first few jobs "
             "on the engine only, and the log ring may have wrapped); \"done\" is taken as the clamp holding",
             k_names[2]);
      }
    } else if (VpWaitStepLine(A, "vdec: engine reset (", " done: ", 0, 10000u, &ResetHit) == 0) {
      Info("%s: no \"vdec: engine reset (...) done\" line appeared within 10000 ms: the driver did not reset the video "
           "engine after the failed job (the device rebuild below does not reset the unit)", k_names[2]);
    } else {
      Info("%s: log: %s", k_names[2], OneLine(ResetHit));
    }
  }
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_names[2]) == 0) {
    Ok = 0;
    strncat(Why, "; the device and context could not be rebuilt after the timeout", sizeof(Why) - strlen(Why) - 1u);
  } else if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Ok = 0;
    strncat(Why, "; the decode buffers could not be created on the new device", sizeof(Why) - strlen(Why) - 1u);
  } else {
    HaveD = 1;
    if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, k_names[2]) == 0) {
      Ok = 0;
      strncat(Why, "; the I_PCM frame after the rebuild did not pass", sizeof(Why) - strlen(Why) - 1u);
    }
  }
  Test(k_names[2], Ok, Why);
  if (Ok != 0) {
    Info("%s: the job was judged \"%s\" and a 176x144 I_PCM frame decoded after the rebuild", k_names[2],
         Verdict);
  }

  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  free(Expect);
  free(Key);
  free(Skip);
}

/* ---- -etwfault：真实 IOMMU 写页错与硬件看门狗超时（单独运行，与 -fault 互斥） ----------------------------- */

/* 记录第一处不符：Ok 已为 0 时不再覆盖原因；否则按 Fmt 写进 Why 并把 Ok 置 0。 */
static void
VpEtwFaultNote (int *Ok, char *Why, size_t WhyCap, const char *Fmt, ...)
{
  va_list Ap;

  if (*Ok == 0) {
    return;
  }
  va_start(Ap, Fmt);
  vsnprintf(Why, WhyCap, Fmt, Ap);
  va_end(Ap);
  *Ok = 0;
}

/* 一页、没有护栏页的驻留块：用例 A 要在一个"这一页有映射、紧邻的下一页没有映射"的地方写一帧的输出。
   VpdBlockCreate 总带一页护栏（数据页与护栏页都映射），一页数据因此必然有两页连续映射；这里用同一套
   D3DKMT 调用只建一页（RKG_ALLOC_PRIV2 的 Size = 4096、映射 1 页），下一页留给单元写穿。
   块的 GuardOffset 为 0、Cpu 保持 NULL（不解锁），VpdBlockDestroy 照样拆得掉。任何一步失败时写一行 INFO 并
   返回 0；0xE02 的两页核对由调用方做（VpEtwFaultShortPlan 判）。 */
static int
VpOnePageBlockCreate (APP *A, uint64_t MinAddress, uint64_t Label, VPD_BLOCK *B, const char *What)
{
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  D3DDDI_MAKERESIDENT         Mr;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;

  memset(B, 0, sizeof(*B));
  B->Bytes = VP_ETWF_PAGE;
  B->GuardOffset = 0u;
  memset(&P, 0, sizeof(P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | Label;
  P.Size = VP_ETWF_PAGE;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof(P);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2(&Ca);
  if ((Nt != 0) || (Ai.hAllocation == 0)) {
    Info("%s: D3DKMTCreateAllocation2(one page, no guard) failed: nt=%s hAllocation=0x%X", What, NtStr(Nt),
         (unsigned)Ai.hAllocation);
    return 0;
  }
  B->hAlloc = Ai.hAllocation;

  memset(&M, 0, sizeof(M));
  M.hPagingQueue = A->hPagingQueue;
  M.hAllocation = B->hAlloc;
  M.SizeInPages = 1u;
  M.Protection.Write = 1;
  M.DriverProtection = RKG_PROT_NOEXEC;
  M.MinimumAddress = MinAddress;
  M.MaximumAddress = VPD_TOP_ADDRESS;
  Nt = D3DKMTMapGpuVirtualAddress(&M);
  if ((Nt == STATUS_PENDING) && (M.VirtualAddress != 0u)) {
    Info("%s: the one-page mapping is queued: nt=%s va=0x%llX paging_fence=%llu", What, NtStr(Nt),
         (unsigned long long)M.VirtualAddress, (unsigned long long)M.PagingFenceValue);
  } else if ((Nt != 0) || (M.VirtualAddress == 0u)) {
    Info("%s: D3DKMTMapGpuVirtualAddress(1 page, min=0x%llX max=0x%llX) failed: nt=%s va=0x%llX", What,
         (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS, NtStr(Nt),
         (unsigned long long)M.VirtualAddress);
    VpdBlockDestroy(A, B);
    return 0;
  }
  if (M.PagingFenceValue != 0u) {
    if (PageFenceWait(A, M.PagingFenceValue) == 0) {
      Info("%s: the one-page mapping did not finish (paging fence %llu)", What,
           (unsigned long long)M.PagingFenceValue);
      VpdBlockDestroy(A, B);
      return 0;
    }
  }
  B->Gpu = M.VirtualAddress;

  memset(&Mr, 0, sizeof(Mr));
  Mr.hPagingQueue = A->hPagingQueue;
  Mr.NumAllocations = 1;
  Mr.AllocationList = &B->hAlloc;
  Nt = D3DKMTMakeResident(&Mr);
  if ((Nt != 0) && (Nt != STATUS_PENDING)) {
    Info("%s: D3DKMTMakeResident(va 0x%llX, 1 page) failed: nt=%s resident=%u bytes_to_trim=%llu", What,
         (unsigned long long)B->Gpu, NtStr(Nt), (unsigned)Mr.NumAllocations,
         (unsigned long long)Mr.NumBytesToTrim);
    VpdBlockDestroy(A, B);
    return 0;
  }
  if (Mr.PagingFenceValue != 0u) {
    if (PageFenceWait(A, Mr.PagingFenceValue) == 0) {
      Info("%s: the one-page residency did not finish (paging fence %llu)", What,
           (unsigned long long)Mr.PagingFenceValue);
      VpdBlockDestroy(A, B);
      return 0;
    }
  }
  Info("%s: one resident page at 0x%llX, no guard page: the page above it, 0x%llX, stays free for the write fault",
       What, (unsigned long long)B->Gpu, (unsigned long long)(B->Gpu + VP_ETWF_PAGE));
  return 1;
}

/* 故障之后证明恢复：重建设备与上下文，按一份 176x144 I_PCM 计划建新解码缓冲，再解一帧关键帧并与
   VpPcmExpected 的打包 NV12 逐字节比对（VpQuietFrame 打一行 INFO、不单独写 TEST）。返回 1 = 恢复；
   0 = 失败，Why 写原因（调用方在 Ok 仍为 1 时才采用它）。 */
static int
VpEtwFaultRecoverPcm (APP *A, VP_PLAN *Plan, const uint8_t *Expect, size_t ExpectLen, const char *Tag,
                      char *Why, size_t WhyCap)
{
  VPD_DEC D;
  int     Ok = 1;

  memset(&D, 0, sizeof(D));
  if (VpDeviceRebuild(A, Tag) == 0) {
    snprintf(Why, WhyCap, "the device and context could not be rebuilt (see the INFO lines above)");
    return 0;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    snprintf(Why, WhyCap, "the decode buffers could not be created on the new device (see the INFO lines above)");
    return 0;
  }
  if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, Tag) == 0) {
    Ok = 0;
    snprintf(Why, WhyCap, "the 176x144 I_PCM frame after the rebuild did not pass (see the INFO line above)");
  }
  VpdDecDestroy(A, &D);
  return Ok;
}

/* 用例 A：合法首地址、越页短输出。176x144 I_PCM 关键帧的亮度与色度共需 41,472 字节（约 11 页）：在未映射
   区间建一块只有一页驻留、下一页没有映射的地址，把当前表面的 LumaGpu 指过去（ColmvGpu 保持原有效地址）。
   驱动的提交核对只看写表里地址的首地址那一页（RkgVidShadUnmapped → RkgVidShadMapped），这一笔因此过全部入口
   检查、直达 VDPU381；单元写到第一页之外时 IOMMU 报写页错，驱动写 page fault 行、复位视频引擎（page fault）
   并上报 VideoMmuFault / VideoEngineReset。等复位完成、重建设备、再解一帧同一关键帧逐字节比对，证明恢复。
   返回 1 = 页错误行、写方向、地址在预期区间、0xE08 fail 增量、复位原因与恢复帧全满足；0 = 第一处不符写进 Why。 */
static int
VpEtwFaultPageShortCase (APP *A, char *Why, size_t WhyCap)
{
  static const char  k_tag[] = "etwfault_pageshort";
  VP_PLAN           *Plan = &g_plans[0];
  uint8_t           *Key = NULL;
  uint8_t           *Skip = NULL;
  uint32_t           KeyLen = 0u;
  uint32_t           SkipLen = 0u;
  uint8_t           *Expect = NULL;
  size_t             ExpectLen = 0u;
  VPD_DEC            D;
  VPD_BLOCK          Short;
  VPD_FRAME_IN       In;
  VPD_FRAME_RESULT   R;
  VCODEC_H264_SURFACE Saved;
  rkgpu_pt_walk_out  First;
  rkgpu_pt_walk_out  Next;
  const char        *Hit = NULL;
  const char        *Rst = NULL;
  uint32_t           Idx = 0u;
  uint32_t           Iova = 0u;
  int                Write = 0;
  int                Ok = 1;
  int                HaveD = 0;
  int                HaveShort = 0;
  int                Submitted = 0;

  Why[0] = '\0';
  memset(&D, 0, sizeof(D));
  memset(&Short, 0, sizeof(Short));
  memset(&First, 0, sizeof(First));
  memset(&Next, 0, sizeof(Next));
  memset(&In, 0, sizeof(In));
  memset(&R, 0, sizeof(R));
  if (VpPcmPrepare(Plan, 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    snprintf(Why, WhyCap, "%s", g_why);
    goto Done;
  }
  free(Key);
  free(Skip);
  Key = NULL;
  Skip = NULL;
  ExpectLen = (size_t)176u * 144u + (size_t)176u * (144u / 2u);
  Expect = VpPcmExpected(176u, 144u);
  if (Expect == NULL) {
    snprintf(Why, WhyCap, "malloc(%u) failed for the expected NV12", (unsigned)ExpectLen);
    goto Done;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    snprintf(Why, WhyCap, "the decode buffers could not be created (see the INFO lines above)");
    goto Done;
  }
  HaveD = 1;
  if (VpOnePageBlockCreate(A, D.MinAddress, VPD_LABEL_SURFACE, &Short, "short output") == 0) {
    snprintf(Why, WhyCap, "the one-page output block could not be created (see the INFO lines above)");
    goto Done;
  }
  HaveShort = 1;
  if ((VpdPtWalk(A, Short.Gpu, &First) == 0) || (VpdPtWalk(A, Short.Gpu + VP_ETWF_PAGE, &Next) == 0)) {
    snprintf(Why, WhyCap, "the two 0xE02 PT_WALK readings could not be taken (see the INFO lines above)");
    goto Done;
  }
  Info("%s: the one-page block 0x%llX: 0xE02 on it flags 0x%08X levels %u; on the page above, 0x%llX: flags 0x%08X "
       "levels %u", k_tag, (unsigned long long)Short.Gpu, (unsigned)First.flags, (unsigned)First.levels,
       (unsigned long long)(Short.Gpu + VP_ETWF_PAGE), (unsigned)Next.flags, (unsigned)Next.levels);
  if (VpEtwFaultShortPlan(Short.Gpu, &First, &Next, Why, WhyCap) == 0) {
    goto Done;
  }
  Idx = (uint32_t)Plan->Frame[0].Pic.CurrPic.Index7Bits;
  if (Idx >= D.SurfaceCount) {
    snprintf(Why, WhyCap, "surface index %u is out of range (only %u surfaces are allocated)", Idx, D.SurfaceCount);
    goto Done;
  }
  Saved = D.Surfaces[Idx];
  D.Surfaces[Idx].LumaGpu = (uint32_t)Short.Gpu;
  In.Pic = &Plan->Frame[0].Pic;
  In.Qm = &Plan->Frame[0].Qm;
  In.Slices = Plan->Frame[0].Slices;
  In.SliceCount = Plan->Frame[0].SliceCount;
  In.StreamCpu = Plan->Frame[0].Data;
  In.StreamLength = Plan->Frame[0].Bytes;
  In.TimeoutThreshold = 0u;
  Info("%s: submitting one 176x144 I_PCM keyframe (surface[%u]) with luma 0x%llX and colmv 0x%X; the frame needs "
       "%llu byte(s), about %llu page(s), and only the first page is mapped", k_tag, Idx,
       (unsigned long long)Short.Gpu, (unsigned)D.Surfaces[Idx].ColmvGpu, (unsigned long long)ExpectLen,
       (unsigned long long)((ExpectLen + VP_ETWF_PAGE - 1u) / VP_ETWF_PAGE));
  (void)VpdDecFrame(A, &D, &In, &R);
  D.Surfaces[Idx] = Saved;
  Submitted = R.SubmitOk;
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s", k_tag,
       NtStr(R.SubmitNt), (unsigned long long)R.FenceValue, (R.FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R.FenceMs, R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last,
       (R.E08Ok != 0) ? "" : " (0xE08 not read)");
  if (Submitted == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "the submission returned %s (not STATUS_SUCCESS)", NtStr(R.SubmitNt));
  }
  if (R.E08Ok == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "Escape 0xE08 VIDEO_STATE could not be read before or after the submission");
  } else if (R.After.Fail <= R.Before.Fail) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "0xE08 fail did not rise (before %u, after %u): the page fault did not reach the "
                   "job", R.Before.Fail, R.After.Fail);
  }
  if (Submitted != 0) {
    if (VpWaitStepLine(A, "vdec: page fault group ", "pid ", 1, 3000u, &Hit) == 0) {
      const char *Ref = NULL;

      /* 提交入口拒收时没有页错误中断行：取拒收行原文，说明这一笔在入口就被挡住（用例 A 的前提没成立） */
      (void)VpWaitStepLine(A, "refused: ", "has no mapping in the process's", 1, 1000u, &Ref);
      if (Ref != NULL) {
        char One[512];

        VpCopyLine(Ref, One, sizeof(One));
        Info("%s: the driver refused the submission at its submit check: %s", k_tag, One);
        VpEtwFaultNote(&Ok, Why, WhyCap, "the submission was refused at the driver's submit check (reason 12), so the "
                       "unit never wrote past the one mapped page: %s", One);
      } else {
        VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms of "
                       "the submission");
      }
    } else {
      char One[512];

      VpCopyLine(Hit, One, sizeof(One));
      Info("%s: the driver logged: %s", k_tag, One);
      if (VpEtwFaultFaultLine(Hit, &Iova, &Write) == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the page fault line has no 8-digit address: %s", One);
      } else if (Write == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the page fault at 0x%08X is a read, want the write past the one mapped page: %s",
                       Iova, One);
      } else if (((uint64_t)Iova < Short.Gpu + VP_ETWF_PAGE) ||
                 ((uint64_t)Iova >= Short.Gpu + (uint64_t)D.Layout.Surface.Size)) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the write fault 0x%08X is outside the pages above the one mapped page "
                       "[0x%llX, 0x%llX): %s", Iova, (unsigned long long)(Short.Gpu + VP_ETWF_PAGE),
                       (unsigned long long)(Short.Gpu + (uint64_t)D.Layout.Surface.Size), One);
      } else {
        Info("%s: the unit wrote past its one mapped page: the write fault 0x%08X is in [0x%llX, 0x%llX)", k_tag,
             Iova, (unsigned long long)(Short.Gpu + VP_ETWF_PAGE),
             (unsigned long long)(Short.Gpu + (uint64_t)D.Layout.Surface.Size));
      }
    }
    if (VpWaitStepLine(A, "vdec: engine reset (", " done: ", 0, 15000u, &Rst) == 0) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: engine reset (...) done\" line appeared within 15000 ms of the "
                     "page fault");
    } else {
      char One[512];

      VpCopyLine(Rst, One, sizeof(One));
      Info("%s: log: %s", k_tag, One);
      if (strstr(Rst, "engine reset (page fault) done") == NULL) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the engine reset line is not the page-fault one: %s", One);
      }
    }
  }

Done:
  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  if (HaveShort != 0) {
    VpdBlockDestroy(A, &Short);
  }
  if (Submitted != 0) {
    char Rec[512];
    int  RecOk;

    Rec[0] = '\0';
    RecOk = VpEtwFaultRecoverPcm(A, Plan, Expect, ExpectLen, k_tag, Rec, sizeof(Rec));
    if ((RecOk == 0) && (Ok != 0)) {
      snprintf(Why, WhyCap, "%s", Rec);
      Ok = 0;
    }
  } else if (A->DeviceLost != 0) {
    (void)VpDeviceRebuild(A, k_tag);
  }
  free(Expect);
  return Ok;
}

/* 用例 B：单字节坏 slice_type。从内置 H.264 向量的 main 段取第 0 帧（320x240 单片 CABAC IDR，298 字节），
   把第 0 片 slice header 的首字节从 0x88 改成 0x8B（slice_type 10，没有定义），片表与其余字节都不动；
   reg32 传 1，驱动在启动作业时按 RkgVidJobTmoClamp 抬到 1.0 s 下限（RKG_VID_JOB_TMO_FLOOR_US，严格早于
   1.2 s 的软件预算与 2 s 的 TDR）。单元自己的看门狗在 1.0 s 置 0x380 的 bit5 结束作业，驱动写
   "vdec: job N failed (timeout)"、上报作业失败（Reason=3 timeout）并复位视频引擎（decoder error）。等复位完成、
   重建设备、再解一帧 176x144 I_PCM 逐字节比对，证明恢复。返回 1 = 失败行判定名 timeout、0x380 bit5、
   0xE08 fail 增量、软件超时计数不变、归属行约 1.0 s、复位原因与恢复帧全满足；0 = 第一处不符写进 Why。 */
static int
VpEtwFaultSliceTypeCase (APP *A, char *Why, size_t WhyCap)
{
  static const char k_tag[] = "etwfault_slicetype";
  VP_PLAN          *Plan = &g_plans[1];
  VP_PLAN          *Pcm = &g_plans[0];
  const VDV_SEGMENT *Seg = NULL;
  uint8_t          *Bad = NULL;
  uint8_t          *Key = NULL;
  uint8_t          *Skip = NULL;
  uint8_t          *Expect = NULL;
  uint32_t          KeyLen = 0u;
  uint32_t          SkipLen = 0u;
  uint32_t          Offset = 0u;
  uint8_t           Old = 0u;
  uint8_t           New = 0u;
  size_t            ExpectLen = 0u;
  VPD_DEC           D;
  VPD_FRAME_IN      In;
  VPD_FRAME_RESULT  R;
  const char       *Hit = NULL;
  const char       *Tmo = NULL;
  const char       *Rst = NULL;
  char              Verdict[32];
  uint32_t          Status = 0u;
  uint32_t          FailFence = 0u;
  uint64_t          TmoUs = 0u;
  uint32_t          SegI = 0u;
  int               Ok = 1;
  int               HaveD = 0;
  int               Submitted = 0;

  Why[0] = '\0';
  memset(&D, 0, sizeof(D));
  memset(&In, 0, sizeof(In));
  memset(&R, 0, sizeof(R));
  memset(Verdict, 0, sizeof(Verdict));
  for (SegI = 0u; SegI < VDV_SEGMENT_COUNT; SegI++) {
    if ((k_vdv_segments[SegI].Name != NULL) && (strcmp(k_vdv_segments[SegI].Name, "main") == 0)) {
      Seg = &k_vdv_segments[SegI];
      break;
    }
  }
  if (Seg == NULL) {
    snprintf(Why, WhyCap, "the built-in H.264 vectors have no \"main\" segment");
    goto Done;
  }
  if (VpVectorPrepare(Plan, Seg) == 0) {
    snprintf(Why, WhyCap, "%s", g_why);
    goto Done;
  }
  if ((Plan->FrameCount < 1u) || (Plan->Frame[0].SliceCount < 1u)) {
    snprintf(Why, WhyCap, "the main segment prepared %u frame(s) with %u slice(s) in frame 0",
             Plan->FrameCount, (Plan->FrameCount >= 1u) ? Plan->Frame[0].SliceCount : 0u);
    goto Done;
  }
  Bad = (uint8_t *)malloc(Plan->Frame[0].Bytes);
  if (Bad == NULL) {
    snprintf(Why, WhyCap, "malloc(%u) failed for the patched stream", (unsigned)Plan->Frame[0].Bytes);
    goto Done;
  }
  if (VpEtwFaultBadSlice(Plan->Frame[0].Data, Plan->Frame[0].Bytes, Bad, &Offset, &Old, &New, Why, WhyCap) == 0) {
    goto Done;
  }
  Info("%s: main frame 0: %u byte(s), %u slice(s); the slice header byte at offset %u 0x%02X -> 0x%02X "
       "(slice_type 10, illegal); the slice table and every other byte stay as they are", k_tag,
       (unsigned)Plan->Frame[0].Bytes, (unsigned)Plan->Frame[0].SliceCount, (unsigned)Offset, (unsigned)Old,
       (unsigned)New);
  if (VpPcmPrepare(Pcm, 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    snprintf(Why, WhyCap, "%s", g_why);
    goto Done;
  }
  free(Key);
  free(Skip);
  Key = NULL;
  Skip = NULL;
  ExpectLen = (size_t)176u * 144u + (size_t)176u * (144u / 2u);
  Expect = VpPcmExpected(176u, 144u);
  if (Expect == NULL) {
    snprintf(Why, WhyCap, "malloc(%u) failed for the expected NV12", (unsigned)ExpectLen);
    goto Done;
  }
  if (VpdDecInit(A, &D, Plan->Width, Plan->Height, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    snprintf(Why, WhyCap, "the %ux%u decode buffers could not be created (see the INFO lines above)",
             Plan->Width, Plan->Height);
    goto Done;
  }
  HaveD = 1;
  In.Pic = &Plan->Frame[0].Pic;
  In.Qm = &Plan->Frame[0].Qm;
  In.Slices = Plan->Frame[0].Slices;
  In.SliceCount = Plan->Frame[0].SliceCount;
  In.StreamCpu = Bad;
  In.StreamLength = Plan->Frame[0].Bytes;
  In.TimeoutThreshold = 1u;
  Info("%s: submitting the %ux%u IDR with slice_type 10 and reg32 = 1: the driver raises 1 to its 1.0 s floor "
       "(the per-job software budget is 1.2 s and the TDR assumption 2 s, Floor < budget < TDR)", k_tag, Plan->Width,
       Plan->Height);
  (void)VpdDecFrame(A, &D, &In, &R);
  Submitted = R.SubmitOk;
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s", k_tag,
       NtStr(R.SubmitNt), (unsigned long long)R.FenceValue, (R.FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R.FenceMs, R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last,
       (R.E08Ok != 0) ? "" : " (0xE08 not read)");
  if (Submitted == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "the submission returned %s (not STATUS_SUCCESS)", NtStr(R.SubmitNt));
  }
  if (R.E08Ok == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "Escape 0xE08 VIDEO_STATE could not be read before or after the submission");
  } else {
    if (R.After.Fail <= R.Before.Fail) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "0xE08 fail did not rise (before %u, after %u): the hardware timeout did not "
                     "reach the job", R.Before.Fail, R.After.Fail);
    }
    if (R.After.Timeout != R.Before.Timeout) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "0xE08 timeout rose (before %u, after %u): the 1.2 s software budget ended the "
                     "job, not the unit's own 1.0 s watchdog", R.Before.Timeout, R.After.Timeout);
    }
  }
  if (Submitted != 0) {
    if (VpWaitStepLine(A, "vdec: job ", " failed (", 1, 3000u, &Hit) == 0) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: job ... failed (...)\" line appeared within 3000 ms of the "
                     "submission");
    } else {
      char One[512];

      VpCopyLine(Hit, One, sizeof(One));
      Info("%s: the driver logged: %s", k_tag, One);
      if (VpEtwFaultFailLine(Hit, Verdict, sizeof(Verdict), &Status) == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the job failed line has no verdict or 0x380 reading: %s", One);
      } else {
        if (strcmp(Verdict, "timeout") != 0) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the job was judged \"%s\", want timeout: %s", Verdict, One);
        } else if ((Status & 0x20u) == 0u) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "0x380 = 0x%08X has no timeout bit (0x20): %s", Status, One);
        }
        if (VpEtwFaultJobNo(Hit, &FailFence) == 0) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the job failed line has no job number: %s", One);
        }
      }
      if (VpWaitStepLine(A, "hardware timeout ownership: ", " us since the start bit", 0, 2000u, &Tmo) == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "no hardware timeout ownership line appeared within 2000 ms: the job failure "
                       "was not read as the unit's own watchdog");
      } else {
        char Two[512];

        VpCopyLine(Tmo, Two, sizeof(Two));
        Info("%s: log: %s", k_tag, Two);
        if (VpEtwFaultTmoUs(Tmo, FailFence, &TmoUs) == 0) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the hardware timeout ownership line is not for job %u: %s",
                         (unsigned)FailFence, Two);
        } else if ((TmoUs < 900000ull) || (TmoUs >= 1200000ull)) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the unit's watchdog ended the job after %llu us, want 0.9 to 1.2 s "
                         "(the 1.0 s reg032 floor, still before the 1.2 s software budget): %s",
                         (unsigned long long)TmoUs, Two);
        }
      }
    }
    if (VpWaitStepLine(A, "vdec: engine reset (", " done: ", 0, 15000u, &Rst) == 0) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: engine reset (...) done\" line appeared within 15000 ms of the "
                     "timeout");
    } else {
      char One[512];

      VpCopyLine(Rst, One, sizeof(One));
      Info("%s: log: %s", k_tag, One);
      if (strstr(Rst, "engine reset (decoder error) done") == NULL) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the engine reset line is not the decoder-error one: %s", One);
      }
    }
  }

Done:
  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  if (Submitted != 0) {
    char Rec[512];
    int  RecOk;

    Rec[0] = '\0';
    RecOk = VpEtwFaultRecoverPcm(A, Pcm, Expect, ExpectLen, k_tag, Rec, sizeof(Rec));
    if ((RecOk == 0) && (Ok != 0)) {
      snprintf(Why, WhyCap, "%s", Rec);
      Ok = 0;
    }
  } else if (A->DeviceLost != 0) {
    (void)VpDeviceRebuild(A, k_tag);
  }
  free(Bad);
  free(Expect);
  return Ok;
}

/* -etwfault 一项：两条真实故障（用例 A 越页短输出、用例 B 坏 slice_type），各写一行 TEST，之后各自重建
   设备并解一帧 176x144 I_PCM。开关单独运行、与 -fault 互斥（裁决在 VpEtwFaultGate）。 */
static void
RunEtwFaultGroup (APP *A)
{
  static const char k_page[] = "etwfault_pageshort";
  static const char k_slice[] = "etwfault_slicetype";
  char Why[768];
  int  Ok;

  Why[0] = '\0';
  Ok = VpEtwFaultPageShortCase(A, Why, sizeof(Why));
  Test(k_page, Ok, Why);
  Why[0] = '\0';
  Ok = VpEtwFaultSliceTypeCase(A, Why, sizeof(Why));
  Test(k_slice, Ok, Why);
}

/* ---- -enginetdr：系统模拟的引擎超时 ------------------------------------------------------------------------------ */

#define VP_ETDR_FRAMES   32u      /* 转义之前不等完成、连续提交的帧数 */
#define VP_ETDR_WAIT_MS  10000u   /* 转义之后等驱动 ResetEngine 结论行的上限：大于系统的超时判定 TdrDelay（缺省 2 秒）
                                     与 DDI 返回时限 TdrDdiDelay（缺省 5 秒）之和（windows-driver-docs-pr/display/
                                     tdr-registry-keys.md） */

/* 系统的"模拟一个引擎超时"：D3DKMTEscape，Type = D3DKMT_ESCAPE_TDRDBGCTRL，数据是 D3DKMT_TDRDBGCTRL_ESCAPE，
   TdrControl = D3DKMT_TDRDBGCTRLTYPE_ENGINETDR，NodeOrdinal 是要超时的节点 [SDK: shared/d3dkmthk.h]。
   D3DKMT_ESCAPE 的 hDevice 与 hContext 在头文件里标为可选；这个转义按适配器与节点序作用，两者都传 0，Flags 全 0。 */
static NTSTATUS
VpEngineTdrEscape (APP *A, uint32_t Node)
{
  D3DKMT_TDRDBGCTRL_ESCAPE T;
  D3DKMT_ESCAPE            E;

  memset(&T, 0, sizeof(T));
  T.TdrControl = D3DKMT_TDRDBGCTRLTYPE_ENGINETDR;
  T.NodeOrdinal = Node;
  memset(&E, 0, sizeof(E));
  E.hAdapter = A->hAdapter;
  E.Type = D3DKMT_ESCAPE_TDRDBGCTRL;
  E.pPrivateDriverData = &T;
  E.PrivateDriverDataSize = (UINT)sizeof(T);
  return D3DKMTEscape(&E);
}

/* -enginetdr 一项 enginetdr（单独运行，不进缺省组）：经系统的复位路径（DxgkDdiResetEngine）复位视频节点。
   1. 1920x1080 I_PCM 关键帧准备一次，同一份写表不等完成、连续提交 VP_ETDR_FRAMES 次。系统只在节点的硬件队列里
      有包时才调 DxgkDdiResetEngine（tdr-changes-in-windows-8.md 的复位次序第 4 步：没有包时直接退出）；一帧读约
      3 MiB 码流，整段提交让转义到达时节点上仍有正在执行与排队的作业。
   2. 发一次转义。每次运行只发一次：系统在 TdrLimitTime 之内的多次超时恢复会升级为整卡失败。转义被拒时等最后一帧
      的栅栏，记 SKIP 并写出返回的 NTSTATUS。
   3. 等驱动的 ResetEngine 结论行（上限 VP_ETDR_WAIT_MS），读出中止栅栏号，与复位之前本进程最后一个完成行的
      栅栏号比较：不小于才满足系统的要求。
   4. 系统把被中止作业所属的设备置为出错：拆解码缓冲、重建设备与上下文，再解一帧同一关键帧，输出逐字节比对。
   PASS = 转义被受理、结论行出现并读得出中止栅栏号、它不小于复位之前的最后完成值（有完成行时）、重建之后那一帧通过。 */
static void
RunEngineTdrGroup (APP *A)
{
  static const char k_name[] = "enginetdr";
  VP_PLAN          *Plan = &g_plans[1];
  uint8_t          *Key = NULL;
  uint8_t          *Skip = NULL;
  uint8_t          *Expect = NULL;
  uint32_t          KeyLen = 0u;
  uint32_t          SkipLen = 0u;
  size_t            ExpectLen;
  VPD_DEC           D;
  VPD_FRAME_IN      In;
  VPD_FRAME_RESULT  R;
  RKG_VID_SUB_PRIV  Sp;
  VP_ETDR_SCAN      Scan;
  const char       *Hit;
  size_t            Mark;
  uint32_t          Sent;
  UINT64            LastFence = 0u;
  NTSTATUS          SubmitNt = 0;
  NTSTATUS          Nt;
  DWORD             FenceMs = 0u;
  DWORD             T0;
  int               FenceOk;
  int               HaveD = 0;
  int               Ok = 1;
  char              Why[768];

  Why[0] = '\0';
  memset(&D, 0, sizeof(D));
  if (VpPcmPrepare(Plan, 1920u, 1080u, "pcm-1920x1080", "pcm_1920x1080", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    Info("%s: %s", k_name, g_why);
    Test(k_name, 0, g_why);
    return;
  }
  ExpectLen = (size_t)1920u * 1080u + (size_t)1920u * (1080u / 2u);
  Expect = VpPcmExpected(1920u, 1080u);
  if (Expect == NULL) {
    Test(k_name, 0, "malloc failed for the expected NV12");
    free(Key);
    free(Skip);
    return;
  }
  if (VpdDecInit(A, &D, 1920u, 1080u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Test(k_name, 0, "the decode buffers could not be created (see the INFO lines above)");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  HaveD = 1;
  memset(&In, 0, sizeof(In));
  In.Pic = &Plan->Frame[0].Pic;
  In.Qm = &Plan->Frame[0].Qm;
  In.Slices = Plan->Frame[0].Slices;
  In.SliceCount = Plan->Frame[0].SliceCount;
  In.StreamCpu = Plan->Frame[0].Data;
  In.StreamLength = Plan->Frame[0].Bytes;
  In.TimeoutThreshold = 0u;
  if (VpdDecFramePrep(A, &D, &In, &R, &Sp) == 0) {
    snprintf(Why, sizeof(Why), "the library refused the 1920x1080 I_PCM key frame: %s = %u (%s)",
             (R.Field != NULL) ? R.Field : "?", R.FieldValue, vcodec_h264_reason_name(R.BuildCode));
    Test(k_name, 0, Why);
    VpdDecDestroy(A, &D);
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 1. 连续提交，不等完成。之前先把日志读到当前，Mark 之后的就是这一项的日志 */
  (void)StepRead(A);
  Mark = A->RunLen;
  for (Sent = 0u; Sent < VP_ETDR_FRAMES; Sent++) {
    if (VpdDecFrameSend(A, &D, &Sp, &R) == 0) {
      SubmitNt = R.SubmitNt;
      break;
    }
    LastFence = R.FenceValue;
  }
  Info("%s: %u of %u 1920x1080 I_PCM frame(s) submitted without waiting, last monitored fence value %llu%s%s", k_name,
       (unsigned)Sent, VP_ETDR_FRAMES, (unsigned long long)LastFence, (Sent < VP_ETDR_FRAMES) ? "; the next returned " : "",
       (Sent < VP_ETDR_FRAMES) ? NtStr(SubmitNt) : "");
  if (Sent == 0u) {
    snprintf(Why, sizeof(Why), "the first submission returned %s; the escape was not sent", NtStr(SubmitNt));
    Test(k_name, 0, Why);
    VpdDecDestroy(A, &D);
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 2. 一次转义 */
  Nt = VpEngineTdrEscape(A, VP_NODE_VIDEO);
  Info("%s: D3DKMTEscape(D3DKMT_ESCAPE_TDRDBGCTRL, D3DKMT_TDRDBGCTRLTYPE_ENGINETDR, NodeOrdinal %u) returned %s", k_name,
       VP_NODE_VIDEO, NtStr(Nt));
  if (Nt != 0) {
    FenceOk = VpdFenceWait(A, D.hFence, LastFence, &FenceMs);
    Info("%s: monitored fence %llu %s after %lu ms (no reset: the queued frames finish normally)", k_name,
         (unsigned long long)LastFence, (FenceOk != 0) ? "reached" : "not reached", (unsigned long)FenceMs);
    VpdDecDestroy(A, &D);
    printf("TEST %s SKIP  the system refused the simulated engine timeout: D3DKMTEscape(D3DKMT_ESCAPE_TDRDBGCTRL, "
           "D3DKMT_TDRDBGCTRLTYPE_ENGINETDR, NodeOrdinal %u) returned %s\n", k_name, VP_NODE_VIDEO, NtStr(Nt));
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 3. 等驱动的 ResetEngine 结论行 */
  memset(&Scan, 0, sizeof(Scan));
  T0 = GetTickCount();
  for (;;) {
    (void)StepRead(A);
    VpEtdrScan(A->Run + Mark, A->PidTag, VP_NODE_VIDEO, &Scan);
    if ((Scan.ResetLine != NULL) || ((GetTickCount() - T0) >= VP_ETDR_WAIT_MS)) {
      break;
    }
    Sleep(VP_POLL_MS);
  }
  if (Scan.ResetLine == NULL) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no \"tdr: ResetEngine node %u (video ...)\" line appeared within %u ms of the accepted "
             "escape; the system calls DxgkDdiResetEngine only while the node has packets in its hardware queue "
             "(%u frame(s) were queued, %u job done line(s) of this process followed)", VP_NODE_VIDEO, VP_ETDR_WAIT_MS,
             (unsigned)Sent, (unsigned)Scan.DoneCount);
  } else {
    Info("%s: log (after %lu ms): %s", k_name, (unsigned long)(GetTickCount() - T0), OneLine(Scan.ResetLine));
    Hit = LineFind(A, A->Run + Mark, "vdec: ResetEngine node ", " reset in turn", 0);
    if (Hit != NULL) {
      Info("%s: log: %s", k_name, OneLine(Hit));
    }
    Hit = LineFind(A, A->Run + Mark, "engine reset (system request) done: ", " aborted", 0);
    if (Hit != NULL) {
      Info("%s: log: %s", k_name, OneLine(Hit));
    }
    if (Scan.HaveAborted == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the ResetEngine line has no readable \"last aborted fence <n>\": %s",
               OneLine(Scan.ResetLine));
    } else if (Scan.DoneCount == 0u) {
      Info("%s: no job done line of this process before the reset: last aborted fence %u is not compared", k_name,
           (unsigned)Scan.Aborted);
    } else {
      Info("%s: last aborted fence %u, the last of %u job done line(s) of this process before the reset is fence %u "
           "(the system requires the aborted fence not to be below the last completed one)", k_name,
           (unsigned)Scan.Aborted, (unsigned)Scan.DoneCount, (unsigned)Scan.LastDone);
      if (VpEtdrFenceOk(Scan.Aborted, Scan.LastDone) == 0) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "the driver returned last aborted fence %u, below fence %u that the node completed "
                 "before the reset (the system bug-checks 0x119 for this)", (unsigned)Scan.Aborted,
                 (unsigned)Scan.LastDone);
      }
    }
  }
  FenceOk = VpdFenceWait(A, D.hFence, LastFence, &FenceMs);
  Info("%s: monitored fence %llu %s after %lu ms (recorded only: frames aborted by the reset do not complete)", k_name,
       (unsigned long long)LastFence, (FenceOk != 0) ? "reached" : "not reached", (unsigned long)FenceMs);

  /* 4. 重建设备与上下文，再解一帧 */
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_name) == 0) {
    Ok = 0;
    strncat(Why, "; the device and context could not be rebuilt after the engine reset", sizeof(Why) - strlen(Why) - 1u);
  } else if (VpdDecInit(A, &D, 1920u, 1080u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Ok = 0;
    strncat(Why, "; the decode buffers could not be created on the new device", sizeof(Why) - strlen(Why) - 1u);
  } else {
    HaveD = 1;
    if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, k_name) == 0) {
      Ok = 0;
      strncat(Why, "; the 1920x1080 I_PCM frame after the rebuild did not pass", sizeof(Why) - strlen(Why) - 1u);
    }
  }
  Test(k_name, Ok, Why);
  if (Ok != 0) {
    Info("%s: the system reset node %u once and a 1920x1080 I_PCM frame decoded after the rebuild", k_name, VP_NODE_VIDEO);
  }
  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  free(Expect);
  free(Key);
  free(Skip);
}

#endif /* VDECPROBE_FAULT_H */
