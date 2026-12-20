/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_jpege_run.h：编码探针的 JPEG 设备层与单核组（-jpege）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VENC
 *
 * 设备层：VEPU121 的四个核各是一个节点，本头建"一台设备、每核一个上下文"的那一层（VPJ_APP）：适配器、
 * 设备、分页队列与命令缓冲、预留区由 vencprobe_kmt.h 的 Vpk* 建立；每个按友好名找到的 VEPU121 节点各建
 * 一个单元 6 的编码上下文与一个监视栅栏（VPJ_CORE）。提交与等待拆成两半（VpjSubmit、VpjSignal、
 * VpjWait），四个核才能同时各有一个在途作业（-jpegemc 用）；取结果仍按用户序号经 0xE0A（VpkEncResult，
 * 带本核的上下文）。节点名取共享头的 RKG_VID_NODE_NAME_STR_VEPU121_0～_3，上下文的单元号取
 * RKG_VID_SUB_UNIT_VEPU121；找不到任何一个时 Why 写各节点的序号、引擎类型与名字，调用方据此整组 SKIP。
 * 本层不建单元 3 的上下文：编码核 0 关着也能运行。写表由寄存器库 venc_jpeg.h 的 venc_jpeg_img 与
 * venc_jpeg_emit 交给本层，四个核各用自己的提交私有数据缓冲。
 *
 * -jpege 组（不进缺省组）：在第一个找到的核（优先 VEPU121-0）上运行 vencprobe_jpege.h 用例表的 98 个用例
 * （每个用例不分段，MaxParts 1），另加三项：jpege-repeat（同一用例连编两遍，两份码流逐字节相同）、
 * jpege-bufful（输出容量给 64 KiB，远小于码流，作业必须失败、护栏页完好、本步没有页错误与超时行，随后按
 * PartCap 重编通过）、jpege-log（整组的日志段里没有本进程的超时、页错误与引擎复位行）。一个用例的步骤与
 * 判定次序见 VpjRunCase：第一处不过就停，FAIL 行写出是哪一步、期望与实际；末段尾、旋转方向与 RGB 掩码
 * 的失败行按各自的情况写出"改库哪个常量"的提示。-save <目录> 时每个用例写 <名字>.jpg（拼好的码流）与
 * <名字>.src（交给硬件的输入缓冲原样）。
 *
 * -jpegemc 组（不进缺省组；找到的核少于 2 个时整组 SKIP）：分段与四核同编。三张大图（图样 B 1920x1080、
 * 图样 B 3840x2160、图样 A 8176x8176，NV12、Q90）按找到的核数分段（MaxParts = 核数，至多 4），段 k 交给
 * 第 k 个核，四段全部交出之后再依次等：每个核同时各有一个作业在途，这正是拆 VpjSignal 与 VpjWait 的目的。
 * 拼接时把第 1..n-1 段依次搬到第 0 段之后、调 venc_jpeg_trailer，标记结构按 Rst = 段数-1 与计划的 Dri 判。
 * 另三项：jpegemc-1080p-single（1920x1080 在第一个核上不分段编一次，与四段的耗时对照）、每个找到的核各编
 * 一张 1280x720（jpegemc-quad-<k>，四核同一张图、四份输出必须逐字节相同——四个核是同一 IP，任何不同都
 * 指向某个核的地址翻译或清缓存问题）、jpegemc-state（组前组后各读一次 0xE08 VIDEO_STATE，按共享头"版本
 * 不小于这一版、长度够"判，每个核的 Done 增量等于本组交给它的作业数，Fail、Timeout、Fault、Reset 增量
 * 为 0，增量按 32 位无符号相减）。-save <目录> 时每个通过项写 <名字>.jpg 与 <名字>.src。
 *
 * -jdump 组（不碰 GPU）：1920x1080 NV12 Q90 不分段与四段各一次，用固定的假地址（只为与寄存器库单测的
 * 写表期望逐项对照，不按头长与 PartCap 排）打印计划、头长与 CRC32、每段 venc_jpeg_img 的七个寄存器与
 * venc_jpeg_emit 的结果、条目数、地址条目数（jdump-single、jdump-parts4）。判据是各步返回通过、每段
 * 184 条；打印的值由读结果的人与库单测的表逐项对照，探针不写死期望值。
 *
 * 单元 6 的两段（-reject 与 -fault 的 VEPU121 部分，各自再建一次本层）：-reject 的单元 3 各项之后，第一个
 * 核上每条单元 6 校验规则一张只违反它的写表——先由库对图样 A 640x480 NV12 Q90 出一份通过的写表，再直接
 * 改 VENC_WTAB_PRIV（绕过库的本地核对，否则交不到内核），判据照单元 3 的两支（日志原文，或该核 VIDEO_STATE
 * 的 Reject 恰好加一：同一原因每个进程每个单元只写第一次），最后一项不改表编一帧证明核仍可用
 * （reject-u6-<规则>、reject-u6-valid）；-fault 的单元 3 两项之后，第二个核（只找到一个核时用它）上一张
 * 0x134 指到 0xE02 核实没有映射地址的坏帧（期望页错误与复位），重建设备之后每个找到的核各编一帧图样 A
 * 640x480 NV12 Q90（fault-u6-badaddr、fault-u6-after-<k>），组末判肇事核的 Fault、Reset 各加 1 与其它核的
 * 错误计数不变（fault-u6-state）。没有 VEPU121 节点时两段每个名字一行 SKIP。
 *
 * 约束：本文件是 vencprobe.c 的一部分（在 vencprobe_rc.h 之后、VpRunDump 之前包含），不单独编译；复用
 * vencprobe.c 的 Test、Info、Skip 与 vencprobe_jpege.h 的纯逻辑、vencprobe_wic.h 的平面解码、
 * vencprobe_kmt.h 的设备辅助。输入格式号、"末段 EOI 由硬件写"等要上板核对的推断都取寄存器库的常量，
 * 探针不写死 0x06、FF D9 的来源或旋转字段的取值。
 *
 * 输出行见 docs/video/testing/vencprobe/reference.md 的 -jpege 一节；每项的含义见同目录的 testing.md。
 */

#ifndef VENCPROBE_JPEGE_RUN_H
#define VENCPROBE_JPEGE_RUN_H

/* ---- 设备层 ------------------------------------------------------------------------------------------------------- */

#define VPJ_CORE_MAX 4u

/* -jpege 的输入与输出块按最大的用例各分一块，全部用例共用，每个用例重写：输入是 BGRA 1916x1076 的
   行距 7680 x align16(1076) 行；输出是头长上限 632 + 1916x1076（120x68 个宏块）的 PartCap 4177920 +
   一页余量（venc_jpeg_trailer 补 EOI 时只写两字节）。 */
#define VPJ_IN_MAX  8355840u
#define VPJ_OUT_MAX 4182648u

/* jpege-bufful 给输出容量用的值：远小于这一用例约 1.1 MB 的码流，硬件应因缓冲满结束作业。 */
#define VPJ_BUFFUL_CAP 65536u

/* 一个 VEPU121 核：节点、自己的编码上下文（单元 6）与监视栅栏、用户序号与提交私有数据的缓冲。 */
typedef struct {
  int                  Present;       /* 本核的节点找到了、上下文与栅栏已建 */
  UINT                 Node;          /* 节点序（KMTQAITYPE_NODEMETADATA） */
  char                 Name[64];      /* 节点的友好名（"VEPU121-0"～"VEPU121-3"） */
  D3DKMT_HANDLE        hContext;      /* 本核的编码上下文（单元 6） */
  D3DKMT_HANDLE        hFence;        /* 本核上下文上的监视栅栏 */
  volatile UINT64     *FenceCpu;      /* 栅栏值的 CPU 映射 */
  UINT64               FenceValue;    /* 已经信号到的值 */
  uint64_t             Seq;           /* 本核上一次提交的用户序号，从 1 起 */
  uint32_t             Submitted;     /* 本组成功受理的提交数（jpegemc-state 的期望值；VpjUp 清 0） */
  RKG_VID_SUB_ENC_PRIV Sub;           /* 本核自己的提交私有数据（写表加用户序号） */
} VPJ_CORE;

/* 一组 JPEG 编码的设备侧：一个 VPK_APP 管适配器、设备、分页队列、命令缓冲、预留区与日志；四个核各是
   一个 VPJ_CORE。放静态区：VPK_APP 带与日志环同量的 2 MiB 汇总缓冲。 */
typedef struct {
  VPK_APP   A;
  VPJ_CORE  Core[VPJ_CORE_MAX];
  uint32_t  CoreCount;                 /* 找到的核数 */
} VPJ_APP;

/* 四个核的节点名（窄字符的一份，用户态驱动按它比较）。 */
static const char *const k_vpjCoreName[VPJ_CORE_MAX] = {
  RKG_VID_NODE_NAME_STR_VEPU121_0, RKG_VID_NODE_NAME_STR_VEPU121_1,
  RKG_VID_NODE_NAME_STR_VEPU121_2, RKG_VID_NODE_NAME_STR_VEPU121_3
};

/* 建一个核的编码上下文：节点序取本核的节点，私有数据的单元号是单元 6（内核按上下文的单元号与写表头的
   单元号一致核对）。EngineAffinity 先 1，回 INVALID_PARAMETER 且还是 1 时换 0 再试一次（照
   VpkContextCreate 的做法）。 */
static inline NTSTATUS
VpjContextCreate (VPJ_APP *J, VPJ_CORE *C)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1u;

  memset (&Cp, 0, sizeof (Cp));
  Cp.Magic   = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit    = (uint16_t)RKG_VID_SUB_UNIT_VEPU121;
  Cp.Flags   = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset (&Cc, 0, sizeof (Cc));
    Cc.hDevice          = J->A.hDevice;
    Cc.NodeOrdinal      = C->Node;
    Cc.EngineAffinity   = Aff;
    Cc.Flags.Value      = 0;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof (Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual (&Cc);
    if ((Nt == (NTSTATUS)0xC000000DL) && (Aff == 1u)) {
      Aff = 0u;
      continue;
    }
    break;
  }
  C->hContext = Cc.hContext;
  if ((Nt != 0) || (C->hContext == 0u)) {
    Info ("kmt: D3DKMTCreateContextVirtual(node %u \"%s\", unit 6) failed: nt=%s", C->Node, C->Name,
          VpkNtStr (Nt));
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  Info ("kmt: encode context hContext=0x%X on node %u \"%s\" (unit 6, %llu-byte submission private data)",
        (unsigned)C->hContext, C->Node, C->Name, (unsigned long long)RKG_VID_SUB_ENC_PRIV_SIZE);
  return 0;
}

/* 建一个核的监视栅栏：建一次，每次提交之后信号到下一个值。 */
static inline int
VpjFenceInit (VPJ_APP *J, VPJ_CORE *C)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  NTSTATUS                            Nt;

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = J->A.hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;                      /* GPU 可访问：作业完成由视频上下文信号这条栅栏 */
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("kmt: D3DKMTCreateSynchronizationObject2(monitored fence, node %u \"%s\") failed: nt=%s "
          "hSyncObject=0x%X cpu=%p", C->Node, C->Name, VpkNtStr (Nt), (unsigned)Cf.hSyncObject,
          (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    return 0;
  }
  C->hFence     = Cf.hSyncObject;
  C->FenceCpu   = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  C->FenceValue = 0u;
  return 1;
}

/* 拆掉每个核的栅栏与上下文，再拆设备一侧（命令缓冲、分页队列与设备）。适配器由调用方关。没建到的那一步
   （设备都没建成）时各句柄为 0，逐个跳过。 */
static inline void
VpjDown (VPJ_APP *J)
{
  UINT K;

  for (K = 0u; K < VPJ_CORE_MAX; K++) {
    VPJ_CORE *C = &J->Core[K];
    D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
    D3DKMT_DESTROYCONTEXT               Dc;

    if (C->hFence != 0) {
      memset (&Ds, 0, sizeof (Ds));
      Ds.hSyncObject = C->hFence;
      (void)D3DKMTDestroySynchronizationObject (&Ds);
      C->hFence   = 0;
      C->FenceCpu = NULL;
    }
    if (C->hContext != 0) {
      memset (&Dc, 0, sizeof (Dc));
      Dc.hContext = C->hContext;
      (void)D3DKMTDestroyContext (&Dc);
      C->hContext = 0;
    }
    C->Present = 0;
  }
  VpkDown (&J->A);
}

/*
 * 一组 JPEG 编码的设备侧建立：适配器 → 按友好名找 VEPU121 节点 → 设备 → 分页队列与命令缓冲 → 预留区 →
 * 每个找到的核建上下文（单元 6）与监视栅栏。任何一步失败时拆掉已建的部分并返回 0，Why 写不为 0 的那一步
 * （调用方据此整组 SKIP）。每个节点各写一行 INFO（序号、引擎类型与名字，照 VpkNodeFind）；一个 VEPU121
 * 节点都没有时 Why 列出全部节点再给结论。调用之前 J 不必清过（本函数先清）。
 */
static inline int
VpjUp (VPJ_APP *J, const char *LuidArg, DWORD TimeoutMs, char *Why, size_t Cap)
{
  VPK_APP      *A = &J->A;
  VPK_NODE_INFO Nodes[VPK_NODE_MAX];
  char          List[560];
  UINT          Node;
  UINT          Count;
  UINT          K;

  Why[0] = '\0';
  memset (J, 0, sizeof (*J));
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX",
            (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  if (VpkAdapterOpen (A, LuidArg, Why, Cap) == 0) {
    return 0;
  }
  Count = VpkNodesQuery (A, Nodes, VPK_NODE_MAX);
  for (Node = 0u; Node < Count; Node++) {
    for (K = 0u; K < VPJ_CORE_MAX; K++) {
      if ((strcmp (Nodes[Node].Name, k_vpjCoreName[K]) == 0) && (J->CoreCount < VPJ_CORE_MAX)) {
        VPJ_CORE *C = &J->Core[J->CoreCount];

        C->Present = 1;
        C->Node    = Nodes[Node].Ordinal;
        snprintf (C->Name, sizeof (C->Name), "%s", Nodes[Node].Name);
        J->CoreCount++;
        break;
      }
    }
  }
  if (J->CoreCount == 0u) {
    VpkNodeListFormat (Nodes, Count, List, sizeof (List));
    snprintf (Why, Cap, "%u node(s): %s; no node is named VEPU121-0..%s (the four JPEG cores are not "
              "registered, or VideoJpege is off)", Count, List, k_vpjCoreName[VPJ_CORE_MAX - 1u]);
    return 0;
  }
  if (VpkDeviceCreate (A) != 0) {
    snprintf (Why, Cap, "D3DKMTCreateDevice failed on the adapter");
    return 0;
  }
  if (VpkCmdSetup (A) == 0) {
    snprintf (Why, Cap, "the paging queue or the 64 KiB command buffer could not be created");
    VpjDown (J);
    return 0;
  }
  if (VpkReservation (A) == 0) {
    snprintf (Why, Cap, "the process reservation is not readable through Escape 0xE02 (it is an "
              "admin-level code)");
    VpjDown (J);
    return 0;
  }
  for (K = 0u; K < J->CoreCount; K++) {
    if (VpjContextCreate (J, &J->Core[K]) != 0) {
      snprintf (Why, Cap, "the encode context (node %u \"%s\", unit 6) could not be created",
                J->Core[K].Node, J->Core[K].Name);
      VpjDown (J);
      return 0;
    }
    if (VpjFenceInit (J, &J->Core[K]) == 0) {
      snprintf (Why, Cap, "the monitored fence on node %u \"%s\" could not be created",
                J->Core[K].Node, J->Core[K].Name);
      VpjDown (J);
      return 0;
    }
  }
  return 1;
}

/* 把一张写表拷进本核自己的提交私有数据、填用户序号（本核从 1 起逐次加 1）、按本核的上下文提交。返回
   D3DKMTSubmitCommand 的返回值；*SeqOut 是这一次的用户序号（提交被拒时也带出，供对照）。提交返回不表示
   系统已经调用驱动；栅栏的信号在 VpjSignal。 */
static inline NTSTATUS
VpjSubmit (VPJ_APP *J, uint32_t Core, const VENC_WTAB_PRIV *Priv, uint64_t *SeqOut)
{
  VPJ_CORE            *C = &J->Core[Core];
  D3DKMT_SUBMITCOMMAND Sc;
  NTSTATUS             Nt;

  *SeqOut = 0u;
  if (Core >= J->CoreCount) {
    return (NTSTATUS)0xC000000DL;
  }
  memcpy (&C->Sub.Table, Priv, VENC_WTAB_PRIV_SIZE);
  C->Seq++;
  C->Sub.UserSeq = C->Seq;
  *SeqOut = C->Seq;
  memset (&Sc, 0, sizeof (Sc));
  Sc.Commands = J->A.CmdVa;
  Sc.CommandLength = VPK_CMD_BYTES;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = C->hContext;
  Sc.pPrivateDriverData = &C->Sub;
  Sc.PrivateDriverDataSize = (UINT)sizeof (C->Sub);
  Nt = D3DKMTSubmitCommand (&Sc);
  if (Nt != 0) {
    Info ("kmt: D3DKMTSubmitCommand(node %u \"%s\", seq %llu) failed: nt=%s", C->Node, C->Name,
          (unsigned long long)C->Seq, VpkNtStr (Nt));
    return Nt;
  }
  C->Submitted++;                        /* jpegemc-state 用：本组交给本核并被受理的作业数 */
  return Nt;
}

/* 信号的一半：在本核的上下文上把监视栅栏信号到下一个值。返回 1 = 受理；0 = 被拒（INFO 已写）。与
   VpjWait 分开：四个核各交各的、全部交完再依次等（-jpegemc），单核组按 交、信号、等 的次序走。 */
static inline int
VpjSignal (VPJ_APP *J, uint32_t Core, UINT64 *ValueOut, NTSTATUS *SignalNt)
{
  VPJ_CORE *C = &J->Core[Core];
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  UINT64   Value;
  NTSTATUS Nt;

  *ValueOut = 0u;
  *SignalNt = 0;
  if (Core >= J->CoreCount) {
    *SignalNt = (NTSTATUS)0xC000000DL;
    return 0;
  }
  Value = C->FenceValue + 1u;
  memset (&Sg, 0, sizeof (Sg));
  Sg.hContext = C->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &C->hFence;
  Sg.MonitoredFenceValueArray = &Value;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu (&Sg);
  *SignalNt = Nt;
  if (Nt != 0) {
    Info ("kmt: D3DKMTSignalSynchronizationObjectFromGpu(node %u \"%s\", fence %llu) failed: nt=%s",
          C->Node, C->Name, (unsigned long long)Value, VpkNtStr (Nt));
    return 0;
  }
  C->FenceValue = Value;
  *ValueOut = Value;
  return 1;
}

/* 等待的一半：等本核的监视栅栏到 Value（上限 A->TimeoutMs，即 -Timeout）。返回 1 = 到点；0 = 调用被拒或
   超时（两种情况都写一行 INFO）。超时那次内核的异步等待还挂着事件，不关（照 VpkFenceWait）。 */
static inline int
VpjWait (VPJ_APP *J, uint32_t Core, UINT64 Value, DWORD *Ms)
{
  VPJ_CORE *C = &J->Core[Core];
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE    Ev;
  NTSTATUS  Nt;
  ULONGLONG T0;
  DWORD     Wr;

  *Ms = 0u;
  if (Core >= J->CoreCount) {
    return 0;
  }
  Ev = CreateEventA (NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info ("kmt: CreateEvent for the completion fence of node %u \"%s\" failed: gle=%lu", C->Node, C->Name,
          GetLastError ());
    return 0;
  }
  memset (&W, 0, sizeof (W));
  W.hDevice = J->A.hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &C->hFence;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  T0 = GetTickCount64 ();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu (&W);
  if (Nt != 0) {
    Info ("kmt: D3DKMTWaitForSynchronizationObjectFromCpu(node %u \"%s\", fence %llu) failed: nt=%s",
          C->Node, C->Name, (unsigned long long)Value, VpkNtStr (Nt));
    CloseHandle (Ev);
    return 0;
  }
  Wr = WaitForSingleObject (Ev, J->A.TimeoutMs);
  *Ms = (DWORD)(GetTickCount64 () - T0);
  if (Wr == WAIT_OBJECT_0) {
    CloseHandle (Ev);
    return 1;
  }
  if (Wr != WAIT_FAILED) {
    Info ("kmt: fence %llu of node %u \"%s\" did not arrive within %u ms (now %llu); the event is left open "
          "for the pending kernel wait", (unsigned long long)Value, C->Node, C->Name,
          (unsigned)J->A.TimeoutMs, (unsigned long long)((C->FenceCpu != NULL) ? *C->FenceCpu : 0u));
  } else {
    Info ("kmt: WaitForSingleObject failed: gle=%lu", GetLastError ());
  }
  return 0;
}

/* 按用户序号取本核的结果环一项（0xE0A 必须带建作业的那个上下文）。STATUS_NOT_FOUND 时在上限之内反复取
   （结果环的一项由 DPC 在判定之后写好，与监视栅栏之间没有保证的先后）；其它状态立即判失败。返回 1 = 读到。 */
static int
VpjEncResultTake (VPJ_APP *J, uint32_t Core, uint64_t Seq, rkgpu_video_enc_result *Res, char *Why,
                  size_t Cap)
{
  VPK_APP  *A = &J->A;
  NTSTATUS  Nt;
  int32_t   St;
  uint32_t  Size;
  DWORD     Deadline = GetTickCount () + A->TimeoutMs;

  for (;;) {
    Nt   = 0;
    St   = 0;
    Size = 0u;
    memset (Res, 0, sizeof (*Res));
    if (VpkEncResult (A, J->Core[Core].hContext, Seq, Res, &Nt, &St, &Size) != 0) {
      return 1;
    }
    if ((Nt != 0) || ((St != 0) && (St != (int32_t)VPK_NT_NOT_FOUND))) {
      snprintf (Why, Cap, "Escape 0xE0A for seq %llu on node %u \"%s\" returned nt=%s status 0x%08lX size %u",
                (unsigned long long)Seq, J->Core[Core].Node, J->Core[Core].Name, VpkNtStr (Nt),
                (unsigned long)(ULONG)St, Size);
      return 0;
    }
    if ((long)(Deadline - GetTickCount ()) <= 0) {
      break;
    }
    Sleep (VPK_POLL_MS);
  }
  snprintf (Why, Cap, "no result for seq %llu on node %u \"%s\" within %u ms: the ring of context 0x%X has no "
            "item with this user sequence (status 0x%08lX)", (unsigned long long)Seq, J->Core[Core].Node,
            J->Core[Core].Name, (unsigned)A->TimeoutMs, (unsigned)J->Core[Core].hContext,
            (unsigned long)(ULONG)St);
  return 0;
}

/* ---- -jpege ------------------------------------------------------------------------------------------------------- */

static VPJ_APP   g_vpjApp;                    /* 放静态区：VPK_APP 带日志缓冲 */
static VPK_BLOCK g_vpjIn;                     /* 输入块（全部用例共用，每个用例重写） */
static VPK_BLOCK g_vpjOut;                    /* 输出块（同上） */
static size_t    g_vpjLogFrom;                /* 本组日志段在汇总里的起点（jpege-log 用） */
static size_t    g_vpjLogDropped;             /* 组起点处的丢弃累计（变了则日志段归属不成立） */

/* 参照的三个平面（编码方向）。Clockwise 为 -1 不旋转（平面就是输入方向的参照）；0 逆时针、1 顺时针
   （旋转用例先按输入方向取参照再转过去）。WantSwap 非 0 且输入是 RGB 时另建交换 R、B 的亮度参照。 */
typedef struct {
  uint8_t *Y;
  uint8_t *Cb;
  uint8_t *Cr;
  uint8_t *YSwap;                    /* 只在 RGB 输入且要求时非空；其余为 NULL */
  uint32_t W;                        /* 编码方向的宽（旋转后） */
  uint32_t H;
  uint32_t Cw;                       /* 编码方向的色度宽 ceil(W/2) */
  uint32_t Ch;
} VPJ_REFS;

static void
VpjRefsFree (VPJ_REFS *R)
{
  free (R->Y);
  free (R->Cb);
  free (R->Cr);
  free (R->YSwap);
  memset (R, 0, sizeof (*R));
}

static int
VpjRefsBuild (uint32_t Pattern, uint32_t W, uint32_t H, uint32_t Input, int Clockwise, int WantSwap,
              VPJ_REFS *R, char *Why, size_t Cap)
{
  uint32_t Rot  = (Clockwise >= 0) ? 1u : 0u;
  uint32_t EncW = Rot ? H : W;
  uint32_t EncH = Rot ? W : H;
  uint32_t Cw   = (W + 1u) / 2u;
  uint32_t Ch   = (H + 1u) / 2u;
  uint8_t *TY   = NULL;
  uint8_t *TCb  = NULL;
  uint8_t *TCr  = NULL;
  int      Ok   = 0;

  memset (R, 0, sizeof (*R));
  R->W  = EncW;
  R->H  = EncH;
  R->Cw = (EncW + 1u) / 2u;
  R->Ch = (EncH + 1u) / 2u;
  R->Y  = (uint8_t *)malloc ((size_t)EncW * EncH);
  R->Cb = (uint8_t *)malloc ((size_t)R->Cw * R->Ch);
  R->Cr = (uint8_t *)malloc ((size_t)R->Cw * R->Ch);
  if ((R->Y == NULL) || (R->Cb == NULL) || (R->Cr == NULL)) {
    snprintf (Why, Cap, "out of memory for the reference planes (%ux%u)", EncW, EncH);
    goto done;
  }
  if (Rot == 0u) {
    uint8_t *Swap = NULL;

    if (WantSwap != 0) {
      Swap = (uint8_t *)malloc ((size_t)W * H);
      if (Swap == NULL) {
        snprintf (Why, Cap, "out of memory for the swapped reference (%ux%u)", W, H);
        goto done;
      }
    }
    VpjRefPlanes (Pattern, W, H, Input, R->Y, R->Cb, R->Cr, Swap);
    R->YSwap = Swap;
    Ok = 1;
    goto done;
  }
  /* 旋转：先按输入方向取参照（交换参照不建：旋转用例是 NV12），再逐平面转到编码方向。 */
  TY  = (uint8_t *)malloc ((size_t)W * H);
  TCb = (uint8_t *)malloc ((size_t)Cw * Ch);
  TCr = (uint8_t *)malloc ((size_t)Cw * Ch);
  if ((TY == NULL) || (TCb == NULL) || (TCr == NULL)) {
    snprintf (Why, Cap, "out of memory for the unrotated reference (%ux%u)", W, H);
    goto done;
  }
  VpjRefPlanes (Pattern, W, H, Input, TY, TCb, TCr, NULL);
  VpjRotate (TY,  W,  H,  Clockwise, R->Y);
  VpjRotate (TCb, Cw, Ch, Clockwise, R->Cb);
  VpjRotate (TCr, Cw, Ch, Clockwise, R->Cr);
  Ok = 1;

done:
  free (TY);
  free (TCb);
  free (TCr);
  if (Ok == 0) {
    VpjRefsFree (R);
  }
  return Ok;
}

/* 拼一张完整的码流：头 + 段 (+ EOI 两字节，Extra 非 0 时) + venc_jpeg_trailer 的尾（缺省常量下它不写
   字节）。Stream 由调用方分配，StreamCap 是它的容量。返回总字节数。 */
static uint32_t
VpjStreamAssemble (const uint8_t *Hdr, uint32_t HdrSize, const uint8_t *Part, uint32_t PartBytes,
                   int Extra, uint8_t *Stream, uint32_t StreamCap)
{
  uint32_t Off;

  memcpy (Stream, Hdr, HdrSize);
  Off = HdrSize;
  memcpy (Stream + Off, Part, PartBytes);
  Off += PartBytes;
  if (Extra != 0) {
    Stream[Off]      = 0xFFu;
    Stream[Off + 1u] = 0xD9u;
    Off += 2u;
  }
  Off += venc_jpeg_trailer (Stream + Off, StreamCap - Off);
  return Off;
}

/* 拼好的码流的标记结构：合格之外还要求 RST 数与宽高等于期望（WantRst：-jpege 不分段为 0，-jpegemc 的
   每个非末段以段末 RST 收尾，是段数-1）。 */
static int
VpjStreamMarkers (const uint8_t *Stream, uint32_t Total, uint32_t EncW, uint32_t EncH, uint32_t WantRst,
                  VPJ_MARKERS *Mk, char *Why, size_t Cap)
{
  memset (Mk, 0, sizeof (*Mk));
  if (VpjMarkers (Stream, Total, Mk) != 1) {
    snprintf (Why, Cap, "VpjMarkers: %s", Mk->Why);
    return 0;
  }
  if ((Mk->W != EncW) || (Mk->H != EncH) || (Mk->Rst != WantRst)) {
    snprintf (Why, Cap, "VpjMarkers readings differ: expected w %u h %u rst %u, got w %u h %u rst %u",
              EncW, EncH, WantRst, Mk->W, Mk->H, Mk->Rst);
    return 0;
  }
  return 1;
}

/* 码流解成三个平面并核尺寸：亮度 W x H、色度 ceil(W/2) x ceil(H/2)（编码方向）。解码失败或尺寸不符时
   平面已释放并清零。 */
static int
VpjStreamDecode (const uint8_t *Stream, uint32_t Total, uint32_t EncW, uint32_t EncH, VPJ_PLANES *P,
                 char *Why, size_t Cap)
{
  memset (P, 0, sizeof (*P));
  if (VpjWicDecode (Stream, Total, P, Why, Cap) != 1) {
    return 0;
  }
  if ((P->W != EncW) || (P->H != EncH) || (P->CbW != (EncW + 1u) / 2u) || (P->CbH != (EncH + 1u) / 2u)) {
    snprintf (Why, Cap, "VpjWicDecode returned planes %ux%u %ux%u, expected %ux%u and two of %ux%u",
              P->W, P->H, P->CbW, P->CbH, EncW, EncH, (EncW + 1u) / 2u, (EncH + 1u) / 2u);
    VpjPlanesFree (P);
    return 0;
  }
  return 1;
}

/* 三个平面的 PSNR（色度按编码方向的尺寸）。 */
static void
VpjRefsPsnr (const VPJ_REFS *R, const VPJ_PLANES *P, double Psnr[3])
{
  Psnr[0] = VpcPsnr (R->Y,  R->W,  P->Y,  P->W,  R->W,  R->H);
  Psnr[1] = VpcPsnr (R->Cb, R->Cw, P->Cb, P->CbW, R->Cw, R->Ch);
  Psnr[2] = VpcPsnr (R->Cr, R->Cw, P->Cr, P->CbW, R->Cw, R->Ch);
}

/*
 * 拼码流并判标记、解码、参照平面与下限（VpjRunCase 的判定阶段）。ExtraEoi 非 0 时在段后补 FF D9
 * （"末段 EOI 由硬件写"的推断不成立时的复核）；WantRst 是拼好的码流应有的 RST 数（见 VpjStreamMarkers）。
 * 返回 1 = 全部过；0 = 第一处不符（Why 写出）。Psnr 与 Floor 在算出时带出、*HavePsnrOut 置 1（标记或
 * 解码就失败时不置）；Planes 在解码已到时接回（调用方 VpjPlanesFree，包括 PSNR 不过时——提示的判定还要
 * 用它）；StreamOut 非 NULL 且全部通过时接回拼好的码流与总长（调用方 free；失败时不接，本函数释放）。
 */
static int
VpjJudgeStream (const uint8_t *Hdr, uint32_t HdrSize, const uint8_t *Part, uint32_t PartBytes,
                int ExtraEoi, uint32_t WantRst, uint32_t Pattern, uint32_t W, uint32_t H, uint32_t Input,
                uint32_t Q, int Rot, int Clockwise, int Rgb, double Psnr[3], double Floor[3],
                int *HavePsnrOut, VPJ_PLANES *Planes, uint8_t **StreamOut, size_t *TotalOut,
                char *Why, size_t Cap)
{
  uint32_t    EncW = Rot ? H : W;
  uint32_t    EncH = Rot ? W : H;
  uint32_t    StreamCap = HdrSize + PartBytes + 8u + ((ExtraEoi != 0) ? 2u : 0u);
  uint8_t    *Stream = (uint8_t *)malloc (StreamCap);
  VPJ_MARKERS Mk;
  VPJ_REFS    Ref;
  uint32_t    Total;
  int         Ok = 0;

  memset (Planes, 0, sizeof (*Planes));
  memset (&Ref, 0, sizeof (Ref));
  Psnr[0] = Psnr[1] = Psnr[2] = -1.0;
  Floor[0] = Floor[1] = Floor[2] = -1.0;
  *HavePsnrOut = 0;
  if (StreamOut != NULL) {
    *StreamOut = NULL;
    *TotalOut = 0u;
  }
  if (Stream == NULL) {
    snprintf (Why, Cap, "out of memory for the %u-byte stream", StreamCap);
    return 0;
  }
  Total = VpjStreamAssemble (Hdr, HdrSize, Part, PartBytes, ExtraEoi, Stream, StreamCap);
  if (VpjStreamMarkers (Stream, Total, EncW, EncH, WantRst, &Mk, Why, Cap) == 0) {
    goto done;
  }
  if (VpjStreamDecode (Stream, Total, EncW, EncH, Planes, Why, Cap) == 0) {
    goto done;
  }
  if (VpjRefsBuild (Pattern, W, H, Input, Rot ? Clockwise : -1, Rgb, &Ref, Why, Cap) == 0) {
    goto done;
  }
  VpjRefsPsnr (&Ref, Planes, Psnr);
  *HavePsnrOut = 1;
  {
    int NoFloor = 0;

    if (VpjPsnrOk (Pattern, W, H, Q, Rgb, Psnr, Floor, &NoFloor) == 0) {
      if (NoFloor != 0) {
        snprintf (Why, Cap, "no PSNR floor for pattern %u %ux%u Q%u (readings above)", (unsigned)Pattern,
                  W, H, Q);
      } else if (Rgb != 0) {
        snprintf (Why, Cap, "psnr Y %.2f (chroma not judged) is below the %.1f floor for the RGB input "
                  "(readings above)", Psnr[0], Floor[0]);
      } else {
        snprintf (Why, Cap, "psnr Y %.2f Cb %.2f Cr %.2f is below the floor %.1f %.1f %.1f (readings above)",
                  Psnr[0], Psnr[1], Psnr[2], Floor[0], Floor[1], Floor[2]);
      }
      goto done;                       /* 平面留给调用方做提示的判定 */
    }
  }
  Ok = 1;
  if (StreamOut != NULL) {
    *StreamOut = Stream;
    *TotalOut  = Total;
    Stream = NULL;
  }

done:
  if ((Ok == 0) && (*HavePsnrOut == 0)) {
    VpjPlanesFree (Planes);
  }
  VpjRefsFree (&Ref);
  free (Stream);
  return Ok;
}

/* 一个用例到"结果环一项由库判定"为止的全部步骤：布局 → 写源图样 → venc_jpeg_plan（MaxParts 1）→ 头写进
   输出块开头 → venc_jpeg_img → venc_jpeg_emit（预留区取 0xE02 读出的值）→ VpjSubmit → VpjSignal →
   VpjWait → 取结果 → venc_jpeg_result(Last=1)。OutCapOver 非 0 时代替 PartCap[0]（jpege-bufful）。
   返回 1 = 每一步都受理且判定通过；0 = 第一处不过（Why 写出）。Res、*ResCode 与 *Bytes 在走到结果一步时
   带出（判定不过时 *Bytes 为库写的 0）。 */
static int
VpjEncode (VPJ_APP *J, uint32_t Core, const VPJ_CASE *C, uint32_t OutCapOver,
           rkgpu_video_enc_result *Res, uint32_t *ResCode, uint32_t *Bytes, uint32_t *HdrSizeOut,
           DWORD *Ms, char *Why, size_t Cap)
{
  VPK_APP        *A = &J->A;
  VPJ_CORE       *Cp = &J->Core[Core];
  VPJ_LAYOUT      Layout;
  VENC_JPEG_CFG   Cfg;
  VENC_JPEG_PLAN  Plan;
  VENC_JPEG_IMG   Img;
  VENC_WTAB_PRIV  Priv;
  VENC_WTAB_ERROR WErr;
  VENC_JPEG_ERROR PErr;
  VENC_JPEG_ERROR RErr;
  uint8_t        *InCpu = (uint8_t *)g_vpjIn.Cpu;
  uint8_t        *OutCpu = (uint8_t *)g_vpjOut.Cpu;
  uint32_t        OutCap;
  uint32_t        HdrSize;
  uint64_t        Seq = 0u;
  UINT64          Fence = 0u;
  NTSTATUS        SignalNt = 0;
  NTSTATUS        Nt;
  uint32_t        Code;

  *ResCode = 0u;
  *Bytes = 0u;
  *Ms = 0u;

  VpjCaseLayout (C->Width, C->Height, C->Input, &Layout);
  if ((Layout.Bytes == 0u) || (Layout.Bytes > VPJ_IN_MAX)) {
    snprintf (Why, Cap, "the input layout holds %u byte(s), the %u-byte input block does not fit it",
              Layout.Bytes, (unsigned)VPJ_IN_MAX);
    return 0;
  }
  VpjFillSource (C->Pattern, C->Width, C->Height, C->Input, &Layout, InCpu);

  memset (&Cfg, 0, sizeof (Cfg));
  Cfg.Width        = C->Width;
  Cfg.Height       = C->Height;
  Cfg.Input        = C->Input;
  Cfg.Stride       = Layout.Stride;
  Cfg.Plane1Offset = Layout.Plane1Offset;
  Cfg.Plane2Offset = Layout.Plane2Offset;
  Cfg.Rotation     = C->Rot;
  Cfg.Quality      = C->Q;
  Cfg.MaxParts     = 1u;
  Cfg.Flags        = 0u;
  memset (&Plan, 0, sizeof (Plan));
  if (venc_jpeg_plan (&Cfg, &Plan, &PErr) != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_plan rejected the configuration: code %u (%s) field %s value %u",
              PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
              PErr.Value);
    return 0;
  }
  HdrSize = Plan.HdrSize;
  *HdrSizeOut = HdrSize;
  OutCap = (OutCapOver != 0u) ? OutCapOver : Plan.PartCap[0];
  if (venc_jpeg_header (&Cfg, &Plan, OutCpu, HdrSize) != HdrSize) {
    snprintf (Why, Cap, "venc_jpeg_header wrote fewer bytes than the plan's HdrSize %u", HdrSize);
    return 0;
  }
  if ((uint64_t)HdrSize + OutCap > g_vpjOut.Bytes) {
    snprintf (Why, Cap, "header %u + output capacity %u does not fit the %u-byte output block", HdrSize,
              OutCap, (unsigned)g_vpjOut.Bytes);
    return 0;
  }

  memset (&Img, 0, sizeof (Img));
  memset (&PErr, 0, sizeof (PErr));
  Code = venc_jpeg_img (&Cfg, &Plan, 0u, (uint32_t)g_vpjIn.Gpu, (uint32_t)(g_vpjOut.Gpu + HdrSize),
                        OutCap, &Img, &PErr);
  if (Code != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_img rejected the image: code %u (%s) field %s value %u", Code,
              venc_jpeg_reason_name (Code), (PErr.Field != NULL) ? PErr.Field : "-", PErr.Value);
    return 0;
  }
  memset (&Priv, 0, sizeof (Priv));
  memset (&WErr, 0, sizeof (WErr));
  Code = venc_jpeg_emit (&Img, &Priv, A->ResvStart, A->ResvSize, &WErr);
  if (Code != VENC_WTAB_OK) {
    snprintf (Why, Cap, "venc_jpeg_emit refused the write table: code %u (%s) field %s value %u entry %u",
              Code, venc_wtab_reason_name (Code), (WErr.Field != NULL) ? WErr.Field : "-", WErr.Value,
              WErr.Entry);
    return 0;
  }

  Nt = VpjSubmit (J, Core, &Priv, &Seq);
  if (Nt != 0) {
    snprintf (Why, Cap, "D3DKMTSubmitCommand returned %s; the job must be accepted", VpkNtStr (Nt));
    return 0;
  }
  if (VpjSignal (J, Core, &Fence, &SignalNt) == 0) {
    snprintf (Why, Cap, "the monitored fence could not be signaled (nt=%s)", VpkNtStr (SignalNt));
    return 0;
  }
  if (VpjWait (J, Core, Fence, Ms) == 0) {
    snprintf (Why, Cap, "the completion fence %llu of node %u \"%s\" did not arrive within %u ms",
              (unsigned long long)Fence, Cp->Node, Cp->Name, (unsigned)A->TimeoutMs);
    return 0;
  }

  memset (&RErr, 0, sizeof (RErr));
  if (VpjEncResultTake (J, Core, Seq, Res, Why, Cap) == 0) {
    return 0;
  }
  *ResCode = venc_jpeg_result (Res, 1u, OutCap, Bytes, &RErr);
  if (*ResCode != VENC_JPEG_RES_OK) {
    snprintf (Why, Cap, "venc_jpeg_result rejected the job: %s field %s value 0x%X subcode %u; verdict %u "
              "status 0x%08X bs_bytes %u", venc_jpeg_result_reason_name (*ResCode),
              (RErr.Field != NULL) ? RErr.Field : "-", RErr.Value, RErr.SubCode, Res->Verdict, Res->Status,
              Res->BsBytes);
    return 0;
  }
  return 1;
}

/* 一块输出缓冲的护栏页仍全为建块时填的字节（作业只写头加熵编码段）。Out 是要核的块（-jpege 是共用的
   g_vpjOut，-jpegemc 的四核同编是每核各一块）。返回 1 = 没有变；0 = 变了（Why 写偏移与取值）。 */
static int
VpjOutGuard (const VPK_BLOCK *Out, char *Why, size_t Cap)
{
  size_t Off = 0u;

  if (VpkGuardIntact (Out, &Off) == 0) {
    snprintf (Why, Cap, "the guard page of the output block (va 0x%llX + %llu) changed at byte %llu to "
              "0x%02X: the job wrote past the allocation",
              (unsigned long long)Out->Gpu, (unsigned long long)Out->GuardOffset,
              (unsigned long long)Off, (unsigned)((const uint8_t *)Out->Cpu)[Out->GuardOffset + Off]);
    return 0;
  }
  return 1;
}

/* 段的末 8 字节的读数文本（空格分隔的十六进制两位；不足 8 字节时只写现有的）。 */
static void
VpjTailText (const uint8_t *Part, uint32_t Bytes, char *Buf, size_t Cap)
{
  uint32_t N = (Bytes < 8u) ? Bytes : 8u;
  uint32_t i;
  size_t   Pos = 0u;

  Buf[0] = '\0';
  for (i = 0; i < N; i++) {
    Pos += (size_t)snprintf (Buf + Pos, Cap - Pos, "%s%02X", (i != 0u) ? " " : "", (unsigned)Part[i]);
  }
}

/* -save 的两个文件：<名字>.jpg 是拼好的码流，<名字>.src 是交给硬件的输入缓冲原样。返回 1 = 两份都写下。 */
static int
VpjSaveCase (const char *SaveDir, const char *Name, const uint8_t *Stream, size_t StreamBytes,
             const uint8_t *In, size_t InBytes, char *Why, size_t Cap)
{
  char  Path[512];
  FILE *F;

  snprintf (Path, sizeof (Path), "%s\\%s.jpg", SaveDir, Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  if (fwrite (Stream, 1u, StreamBytes, F) != StreamBytes) {
    snprintf (Why, Cap, "cannot write %u byte(s) to %s", (unsigned)StreamBytes, Path);
    fclose (F);
    return 0;
  }
  fclose (F);
  snprintf (Path, sizeof (Path), "%s\\%s.src", SaveDir, Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  if (fwrite (In, 1u, InBytes, F) != InBytes) {
    snprintf (Why, Cap, "cannot write %u byte(s) to %s", (unsigned)InBytes, Path);
    fclose (F);
    return 0;
  }
  fclose (F);
  Info ("save: %s\\%s.jpg, %s\\%s.src (%u byte(s) of stream, %u byte(s) of input)", SaveDir, Name,
        SaveDir, Name, (unsigned)StreamBytes, (unsigned)InBytes);
  return 1;
}

/*
 * 一个用例的判定阶段（编码已由 VpjEncode 完成并通过之后的各步）：护栏页 → 段尾 → 拼码流 → 标记 →
 * WIC 解码 → 参照平面与下限 → 读数行 → -save。Out 是本用例的输出块（-jpege 是共用的 g_vpjOut，
 * -jpegemc 的四核同编是每核各一块），Src 与 SrcBytes 是交给硬件的输入缓冲（-save 的 .src 用：-jpege
 * 是共用的 g_vpjIn，-jpegemc 的四核同编是它自己的输入块），Res、Bytes、HdrSize 与 Ms 是 VpjEncode 的
 * 出参。Tag 是读数行的组名（-jpege 与 -jpegemc 共用本函数）。其余与 VpjRunCase 相同：返回 1 = 每一步
 * 都过；0 = 第一处不过，Why 写是哪一步、期望与实际；StreamOut 非 NULL 且通过时接回拼好的码流与总长
 * （调用方 free）；
 * 段尾、旋转方向与 RGB 掩码的判定失败时写出改库哪个常量的提示。
 */
static int
VpjJudgeCased (uint32_t Core, const VPJ_CASE *C, const char *Name, const char *Tag,
               const VPK_BLOCK *Out, const void *Src, uint32_t SrcBytes,
               const rkgpu_video_enc_result *Res, uint32_t Bytes, uint32_t HdrSize,
               DWORD Ms, const char *SaveDir, uint8_t **StreamOut, size_t *StreamBytesOut,
               char *Why, size_t Cap)
{
  size_t                 Total = 0u;
  uint8_t               *Stream = NULL;
  VPJ_PLANES             P;
  VPJ_REFS               Ref2;
  double                 Psnr[3];
  double                 Floor[3];
  int                    HavePsnr = 0;
  int                    Rgb = VpjInputIsRgb (C->Input);
  int                    Rot = (C->Rot != 0u);
  int                    Clockwise = (C->Rot == 90u);
  int                    Ok = 0;

  if (StreamOut != NULL) {
    *StreamOut = NULL;
    *StreamBytesOut = 0u;
  }
  memset (&P, 0, sizeof (P));
  memset (&Ref2, 0, sizeof (Ref2));

  if (VpjOutGuard (Out, Why, Cap) == 0) {
    goto done;
  }

  /* 段尾：末段按"末段 EOI 由硬件写"的当前值判（VpjPartTail 自己写"<n> byte(s) after EOI"与
     "hardware did not write EOI"两种原因） */
  {
    char           TailWhy[160];
    const uint8_t *Part = (const uint8_t *)Out->Cpu + HdrSize;

    TailWhy[0] = '\0';
    if (VpjPartTail (Part, Bytes, 0u, 1, (int)VENC_JPEG_HW_WRITES_EOI, TailWhy, sizeof (TailWhy)) == 0) {
      if (strstr (TailWhy, "after EOI") != NULL) {
        snprintf (Why, Cap, "tail (part 0): %s inside BsBytes", TailWhy);
        goto done;
      }
      if (strstr (TailWhy, "hardware did not write EOI") != NULL) {
        /* 推断不成立时的复核：补上 FF D9 再判一遍；能解出且过下限时失败行写改常量的提示。 */
        double Psnr2[3];
        double Floor2[3];
        int    Have2 = 0;
        VPJ_PLANES P2;
        char   Why2[320];

        memset (&P2, 0, sizeof (P2));
        if (VpjJudgeStream ((const uint8_t *)Out->Cpu, HdrSize, Part, Bytes, 1, 0u, C->Pattern, C->Width,
                            C->Height, C->Input, C->Q, Rot, Clockwise, Rgb, Psnr2, Floor2, &Have2, &P2,
                            NULL, NULL, Why2, sizeof (Why2)) != 0) {
          snprintf (Why, Cap, "tail (part 0): %s; appending FF D9 makes the stream decode and pass the "
                    "floors, so the hardware did not write EOI: set VENC_JPEG_HW_WRITES_EOI to 0", TailWhy);
        } else {
          snprintf (Why, Cap, "tail (part 0): %s; appending FF D9 does not make the stream pass: %s",
                    TailWhy, Why2);
        }
        VpjPlanesFree (&P2);
        goto done;
      }
      snprintf (Why, Cap, "tail (part 0): %s", TailWhy);
      goto done;
    }
  }

  /* 拼码流、标记、解码、参照平面与下限：未算到 PSNR（标记、解码或内存失败）时直接结束；已算出 PSNR 而低于
     下限时保留平面，继续输出读数行与旋转反方向、RGB 交换提示后再结束。 */
  if ((VpjJudgeStream ((const uint8_t *)Out->Cpu, HdrSize, (const uint8_t *)Out->Cpu + HdrSize,
                       Bytes, 0, 0u, C->Pattern, C->Width, C->Height, C->Input, C->Q, Rot, Clockwise,
                       Rgb, Psnr, Floor, &HavePsnr, &P, &Stream, &Total, Why, Cap) == 0) &&
      (HavePsnr == 0)) {
    goto done;
  }

  /* 读数行；旋转另写反方向的读数、RGB 另写交换 R、B 的读数（成功与失败都写，供判读） */
  {
    char      Tail[32];
    int       NoFloor = 0;
    int       PsnrPass;
    const uint8_t *Part = (const uint8_t *)Out->Cpu + HdrSize;

    VpjTailText (Part, Bytes, Tail, sizeof (Tail));
    PsnrPass = VpjPsnrOk (C->Pattern, C->Width, C->Height, C->Q, Rgb, Psnr, Floor, &NoFloor);
    Info ("%s %s: core %u bytes %u time %lu ms status 0x%08X tail %s psnr Y %.2f Cb %.2f Cr %.2f (floor "
          "%.1f %.1f %.1f)", Tag, Name, Core, Bytes, (unsigned long)Ms, Res->Status, Tail, Psnr[0],
          Psnr[1], Psnr[2], Floor[0], Floor[1], Floor[2]);
    if (Rot != 0) {
      double Psnr2[3];

      if (VpjRefsBuild (C->Pattern, C->Width, C->Height, C->Input, Clockwise ? 0 : 1, 0, &Ref2, Why,
                        Cap) == 0) {
        goto done;
      }
      VpjRefsPsnr (&Ref2, &P, Psnr2);
      VpjRefsFree (&Ref2);
      Info ("%s %s: the reference rotated the other way gives psnr Y %.2f Cb %.2f Cr %.2f", Tag, Name,
            Psnr2[0], Psnr2[1], Psnr2[2]);
      if ((PsnrPass == 0) && (NoFloor == 0)) {
        double Floor2[3];
        int    NoFloor2 = 0;

        if (VpjPsnrOk (C->Pattern, C->Width, C->Height, C->Q, 0, Psnr2, Floor2, &NoFloor2) != 0) {
          snprintf (Why, Cap, "rotation direction reversed: swap VENC_JPEG_ROT_FIELD_90 and "
                    "VENC_JPEG_ROT_FIELD_270 (the other way passes the floors, readings above)");
          goto done;
        }
      }
    }
    if (Rgb != 0) {
      uint8_t *Swap = (uint8_t *)malloc ((size_t)C->Width * C->Height);

      if (Swap == NULL) {
        snprintf (Why, Cap, "out of memory for the swapped reference (%ux%u)", C->Width, C->Height);
        goto done;
      }
      VpjRefPlanes (C->Pattern, C->Width, C->Height, C->Input, Swap, NULL, NULL, Swap);
      {
        double Psnr2  = VpcPsnr (Swap, C->Width, P.Y, P.W, C->Width, C->Height);
        double Floor2 = VpjFloor (C->Pattern, C->Width, C->Height, C->Q, 0u, 1);

        Info ("%s %s: rgb: chroma is not judged; the luma reference with R and B swapped gives psnr "
              "Y %.2f", Tag, Name, Psnr2);
        if ((PsnrPass == 0) && (NoFloor == 0) && (Floor2 >= 0.0) && (Psnr2 >= Floor2)) {
          snprintf (Why, Cap, "R and B swapped: check the 0x188 masks of BGRA/RGBA in venc_jpeg.c (the "
                    "swapped reference passes the floor, readings above)");
          free (Swap);
          goto done;
        }
      }
      free (Swap);
    }
    if (PsnrPass == 0) {
      goto done;                       /* 原因已在 Why（判定阶段的 PSNR 行或 no PSNR floor） */
    }
  }

  if (SaveDir != NULL) {
    if (VpjSaveCase (SaveDir, Name, Stream, Total, (const uint8_t *)Src, SrcBytes, Why, Cap) == 0) {
      goto done;
    }
  }
  Ok = 1;
  if (StreamOut != NULL) {
    *StreamOut      = Stream;
    *StreamBytesOut = Total;
    Stream = NULL;
  }

done:
  free (Stream);
  VpjPlanesFree (&P);
  VpjRefsFree (&Ref2);
  return Ok;
}

/*
 * 一个用例的完整判定：编码（VpjEncode，交到 Core 核）加判定阶段（VpjJudgeCased）。C 是用例（含旋转），
 * Name 是 TEST 名（-save 的文件名也用它），Tag 是读数行的组名；SaveDir 非 0 时通过后写 <名字>.jpg 与
 * <名字>.src；StreamOut 非 NULL 且通过时接回拼好的码流与总长（调用方 free）。返回 1 = 每一步都过；
 * 0 = 第一处不过，Why 写是哪一步、期望与实际（失败时不写文件）。
 */
static int
VpjRunCase (VPJ_APP *J, uint32_t Core, const VPJ_CASE *C, const char *Name, const char *Tag,
            const char *SaveDir, uint8_t **StreamOut, size_t *StreamBytesOut, char *Why, size_t Cap)
{
  rkgpu_video_enc_result Res;
  uint32_t               ResCode = 0u;
  uint32_t               Bytes = 0u;
  uint32_t               HdrSize = 0u;
  DWORD                  Ms = 0u;
  VPJ_LAYOUT             Layout;
  int                    Ok;

  if (VpjEncode (J, Core, C, 0u, &Res, &ResCode, &Bytes, &HdrSize, &Ms, Why, Cap) == 0) {
    if (StreamOut != NULL) {
      *StreamOut = NULL;
      *StreamBytesOut = 0u;
    }
    return 0;
  }
  VpjCaseLayout (C->Width, C->Height, C->Input, &Layout);
  Ok = VpjJudgeCased (Core, C, Name, Tag, &g_vpjOut, g_vpjIn.Cpu, Layout.Bytes, &Res, Bytes, HdrSize,
                      Ms, SaveDir, StreamOut, StreamBytesOut, Why, Cap);
  return Ok;
}

/*
 * jpege-bufful：图样 B、1280x720、NV12、Q90，输出容量给 VPJ_BUFFUL_CAP（远小于约 1.1 MB 的码流）。
 * 判据按次序：结果不是完成（判定码不是 RES_OK）、输出块的护栏页完好、本步的日志里没有本进程的页错误与
 * 超时行；随后同一用例按 PartCap 重编一次并按 -jpege 的全部判据通过。返回 1 = 全部过。
 */
static int
VpjRunBufful (VPJ_APP *J, uint32_t Core, char *Why, size_t Cap)
{
  VPJ_CASE               C;
  rkgpu_video_enc_result Res;
  uint32_t               ResCode = 0u;
  uint32_t               Bytes = 0u;
  uint32_t               HdrSize = 0u;
  DWORD                  Ms = 0u;
  int                    Ok0;

  C.Pattern = VPC_PATTERN_B;
  C.Width   = 1280u;
  C.Height  = 720u;
  C.Q       = 90u;
  C.Input   = VENC_JPEG_IN_NV12;
  C.Rot     = 0u;

  /* 本步的日志段：提交前记下起点，作业完成之后从那里找页错误与超时行 */
  VpkStepBegin (&J->A);
  Ok0 = VpjEncode (J, Core, &C, VPJ_BUFFUL_CAP, &Res, &ResCode, &Bytes, &HdrSize, &Ms, Why, Cap);
  (void)VpkStepRead (&J->A);
  if (Ok0 != 0) {
    snprintf (Why, Cap, "the job finished within the %u-byte output capacity (verdict %u status 0x%08X "
              "bs_bytes %u): the encoder does not stop at the capacity", (unsigned)VPJ_BUFFUL_CAP,
              Res.Verdict, Res.Status, Res.BsBytes);
    return 0;
  }
  if ((ResCode != VENC_JPEG_RES_VERDICT) && (ResCode != VENC_JPEG_RES_STATUS)) {
    return 0;                          /* 结果未走到缓冲满判定（如提交、栅栏、取结果或 ReadOk 失败）：Why 已写 */
  }
  Info ("jpege-bufful: verdict %u status 0x%08X bs_bytes %u (venc_jpeg_result: %s)", Res.Verdict,
        Res.Status, Res.BsBytes, venc_jpeg_result_reason_name (ResCode));
  if (VpjOutGuard (&g_vpjOut, Why, Cap) == 0) {
    return 0;
  }
  {
    static const char *const Heads[2] = { "timed out", "page fault" };
    UINT I;

    for (I = 0u; I < 2u; I++) {
      const char *Line = VpcLineFind (J->A.Step, Heads[I], "", J->A.PidTag, 0);

      if (Line != NULL) {
        snprintf (Why, Cap, "the step's log holds \"%s\"", VpkOneLine (Line));
        return 0;
      }
    }
  }
  /* 同一用例按 PartCap 重编：判据与 -jpege 的用例相同 */
  return VpjRunCase (J, Core, &C, "jpege-bufful", "jpege", NULL, NULL, NULL, Why, Cap);
}

/*
 * 一整组 -jpege：设备侧（四核各一个上下文与栅栏）→ 两块分配（最大的用例各一块，全部用例共用）→ 98 个
 * 用例（第一个找到的核，优先 VEPU121-0）→ jpege-repeat → jpege-bufful → jpege-log（整组的日志段里没有
 * 本进程的超时、页错误与引擎复位行）。设备侧不可用或分配建不起来时各项各写一行 SKIP / FAIL 并写原因。
 */
static void
VpRunJpege (const char *LuidArg, DWORD TimeoutMs, const char *SaveDir)
{
  VPJ_APP  *J = &g_vpjApp;
  char      Why[640] = "";
  char      Name[96];
  uint32_t  I;
  uint32_t  Core = 0u;
  UINT64    Min;
  uint32_t  ItemCount;

  ItemCount = VpjJpegeCaseCount () + 3u;
  memset (&g_vpjIn, 0, sizeof (g_vpjIn));
  memset (&g_vpjOut, 0, sizeof (g_vpjOut));
  if (VpjUp (J, LuidArg, TimeoutMs, Why, sizeof (Why)) == 0) {
    Info ("jpege: the device side is not available: %s", Why);
    for (I = 0u; I < VpjJpegeCaseCount (); I++) {
      VPJ_CASE C;

      if (VpjJpegeCase (I, &C) != 0) {
        VpjCaseName (&C, Name, sizeof (Name));
        Skip (Name, Why);
      }
    }
    Skip ("jpege-repeat", Why);
    Skip ("jpege-bufful", Why);
    Skip ("jpege-log", Why);
    VpkAdapterClose (&J->A);
    return;
  }
  /* 优先 VEPU121-0：节点按序找到，四个名字都登记时通常就是下标 0 */
  for (I = 0u; I < J->CoreCount; I++) {
    if (strcmp (J->Core[I].Name, RKG_VID_NODE_NAME_STR_VEPU121_0) == 0) {
      Core = I;
      break;
    }
  }
  Info ("jpege: %u core(s) found; the cases run on node %u \"%s\" (core %u)", J->CoreCount,
        J->Core[Core].Node, J->Core[Core].Name, Core);

  Min = (J->A.ResvSize != 0u) ? (J->A.ResvStart + J->A.ResvSize) : VPK_LOW_ADDRESS;
  if ((VpkBlockCreate (&J->A, VPJ_IN_MAX, Min, VPK_LABEL_BLOCK + 0u, &g_vpjIn, "jpege input") == 0) ||
      (VpkBlockCreate (&J->A, VPJ_OUT_MAX, Min, VPK_LABEL_BLOCK + 1u, &g_vpjOut, "jpege output") == 0)) {
    snprintf (Why, sizeof (Why), "the %u-byte input block or the %u-byte output block could not be mapped "
              "and made resident", (unsigned)VPJ_IN_MAX, (unsigned)VPJ_OUT_MAX);
    Info ("jpege: the blocks could not be created: %s", Why);
    for (I = 0u; I < ItemCount; I++) {
      if (I < VpjJpegeCaseCount ()) {
        VPJ_CASE C;

        if (VpjJpegeCase (I, &C) != 0) {
          VpjCaseName (&C, Name, sizeof (Name));
          Test (Name, 0, Why);
          continue;
        }
      }
      if (I == VpjJpegeCaseCount ()) {
        Test ("jpege-repeat", 0, Why);
      } else if (I == VpjJpegeCaseCount () + 1u) {
        Test ("jpege-bufful", 0, Why);
      } else {
        Test ("jpege-log", 0, Why);
      }
    }
    VpkBlockDestroy (&J->A, &g_vpjIn);
    VpkBlockDestroy (&J->A, &g_vpjOut);
    VpjDown (J);
    VpkAdapterClose (&J->A);
    return;
  }

  /* 本组的日志段：jpege-log 从这里往后找本进程的超时、页错误与引擎复位行 */
  (void)VpkStepRead (&J->A);
  g_vpjLogFrom    = J->A.RunLen;
  g_vpjLogDropped = J->A.RunDropped;

  for (I = 0u; I < VpjJpegeCaseCount (); I++) {
    VPJ_CASE C;

    VpjJpegeCase (I, &C);
    VpjCaseName (&C, Name, sizeof (Name));
    if (VpjRunCase (J, Core, &C, Name, "jpege", SaveDir, NULL, NULL, Why, sizeof (Why)) != 0) {
      Test (Name, 1, "");
    } else {
      Test (Name, 0, Why);
    }
  }

  /* jpege-repeat：图样 B、640x480、NV12、Q90 连编两遍，两份码流逐字节相同 */
  {
    VPJ_CASE C;
    uint8_t *S1 = NULL;
    uint8_t *S2 = NULL;
    size_t   B1 = 0u;
    size_t   B2 = 0u;
    int      Ok1;
    int      Ok2;

    C.Pattern = VPC_PATTERN_B;
    C.Width   = 640u;
    C.Height  = 480u;
    C.Q       = 90u;
    C.Input   = VENC_JPEG_IN_NV12;
    C.Rot     = 0u;
    Ok1 = VpjRunCase (J, Core, &C, "jpege-repeat", "jpege", NULL, &S1, &B1, Why, sizeof (Why));
    Ok2 = (Ok1 != 0) ? VpjRunCase (J, Core, &C, "jpege-repeat", "jpege", NULL, &S2, &B2, Why,
                                   sizeof (Why)) : 0;
    if ((Ok1 == 0) || (Ok2 == 0)) {
      Test ("jpege-repeat", 0, Why);
    } else if ((B1 != B2) || (memcmp (S1, S2, B1) != 0)) {
      size_t Off = 0u;

      while ((Off < B1) && (Off < B2) && (S1[Off] == S2[Off])) {
        Off++;
      }
      snprintf (Why, sizeof (Why), "the two streams are %llu and %llu byte(s) and differ first at byte %llu "
                "(first %02X, second %02X)", (unsigned long long)B1, (unsigned long long)B2,
                (unsigned long long)Off, (Off < B1) ? (unsigned)S1[Off] : 0u,
                (Off < B2) ? (unsigned)S2[Off] : 0u);
      Test ("jpege-repeat", 0, Why);
    } else {
      Info ("jpege-repeat: the two runs give %llu byte(s) each, byte for byte the same",
            (unsigned long long)B1);
      Test ("jpege-repeat", 1, "");
    }
    free (S1);
    free (S2);
  }

  /* jpege-bufful（丙组 C5）：小容量的作业必须失败且不留页错误，随后按 PartCap 重编通过 */
  if (VpjRunBufful (J, Core, Why, sizeof (Why)) != 0) {
    Test ("jpege-bufful", 1, "");
  } else {
    Test ("jpege-bufful", 0, Why);
  }

  /* jpege-log：整组的日志段里没有本进程的超时、页错误与引擎复位行 */
  (void)VpkStepRead (&J->A);
  if (J->A.RunDropped != g_vpjLogDropped) {
    Skip ("jpege-log", "the probe's log buffer dropped earlier lines during this group, so the group's log "
          "cannot be attributed to it");
  } else {
    static const char *const Heads[3] = { "timed out", "page fault", "engine reset (" };
    const char              *BadLine = NULL;
    UINT                     K;

    for (K = 0u; K < 3u; K++) {
      BadLine = VpcLineFind (J->A.Run + g_vpjLogFrom, Heads[K], "", J->A.PidTag, 0);
      if (BadLine != NULL) {
        break;
      }
    }
    if (BadLine != NULL) {
      snprintf (Why, sizeof (Why), "the group's log holds \"%s\"", VpkOneLine (BadLine));
      Test ("jpege-log", 0, Why);
    } else {
      Info ("jpege-log: %llu byte(s) of log since the group started, no timed out, page fault or engine "
            "reset line of this process", (unsigned long long)(J->A.RunLen - g_vpjLogFrom));
      Test ("jpege-log", 1, "");
    }
  }

  VpkBlockDestroy (&J->A, &g_vpjIn);
  VpkBlockDestroy (&J->A, &g_vpjOut);
  VpjDown (J);
  VpkAdapterClose (&J->A);
}

/* ---- -jpegemc ------------------------------------------------------------------------------------------------------ */

/* 三张大图（NV12、Q90、MaxParts = 找到的核数）：段 k 交给第 k 个核，全部交出之后再依次等。BigAlloc 标记
   输入输出块在 100 MB 与 134 MB 量级的 8176x8176：分配失败记 SKIP（机器内存不足不是被测对象的行为），
   其余两图的分配失败正常判 FAIL。 */
typedef struct {
  const char *Name;                    /* TEST 名与 -save 的文件名 */
  uint32_t    Pattern;                 /* vencprobe_core.h 的 VPC_PATTERN_* */
  uint32_t    Width;                   /* 输入方向的宽 */
  uint32_t    Height;                  /* 输入方向的高 */
  int         BigAlloc;                /* 分配失败时记 SKIP 而不是 FAIL */
} VPJ_EMC_IMG;

static const VPJ_EMC_IMG k_vpjEmcImg[3] = {
  { "jpegemc-B-1920x1080", VPC_PATTERN_B, 1920u, 1080u, 0 },
  { "jpegemc-B-3840x2160", VPC_PATTERN_B, 3840u, 2160u, 0 },
  { "jpegemc-A-8176x8176", VPC_PATTERN_A, 8176u, 8176u, 1 }
};

/* 名字（"VEPU121-<n>"）对应的核号：VIDEO_STATE 的四段按核号、不按节点序（Jpe0 恒是核 0，节点序写在
   Jpe0Node）。找不到时 -1（节点名与共享头不同，此时计数判不了）。 */
static int
VpjCoreNoOfName (const char *Name)
{
  uint32_t N;

  for (N = 0u; N < VPJ_CORE_MAX; N++) {
    if (strcmp (Name, k_vpjCoreName[N]) == 0) {
      return (int)N;
    }
  }
  return -1;
}

/* 第 Part 段交给哪个核（Core 数组的下标）：按节点名的序号找（VEPU121-<Part>），判读时段号就是核号；
   名字对不上时退回按找到的次序取第 Part 个。Part 总小于核数（段数 = MaxParts = 核数）。 */
static uint32_t
VpjCoreForPart (const VPJ_APP *J, uint32_t Part)
{
  uint32_t I;

  for (I = 0u; I < J->CoreCount; I++) {
    if (strcmp (J->Core[I].Name, k_vpjCoreName[Part]) == 0) {
      return I;
    }
  }
  return (Part < J->CoreCount) ? Part : 0u;
}

/* 单元 6 第 Core 核的五项计数（Done、Fail、Timeout、Fault、Reset）。共享头里四段的字段按核号各有一份
   名字（Jpe0Done～Jpe3Done 等），按名字取、不按偏移算；调用方先核过 VIDEO_STATE 的版本与长度。 */
static void
VpjCoreCounters (const rkgpu_video_state *St, uint32_t Core, uint32_t *Done, uint32_t *Fail,
                 uint32_t *Timeout, uint32_t *Fault, uint32_t *Reset)
{
  uint32_t D = 0u;
  uint32_t F = 0u;
  uint32_t T = 0u;
  uint32_t Fu = 0u;
  uint32_t R = 0u;

  switch (Core) {
    case 0:  D = St->Jpe0Done; F = St->Jpe0Fail; T = St->Jpe0Timeout; Fu = St->Jpe0Fault; R = St->Jpe0Reset; break;
    case 1:  D = St->Jpe1Done; F = St->Jpe1Fail; T = St->Jpe1Timeout; Fu = St->Jpe1Fault; R = St->Jpe1Reset; break;
    case 2:  D = St->Jpe2Done; F = St->Jpe2Fail; T = St->Jpe2Timeout; Fu = St->Jpe2Fault; R = St->Jpe2Reset; break;
    default: D = St->Jpe3Done; F = St->Jpe3Fail; T = St->Jpe3Timeout; Fu = St->Jpe3Fault; R = St->Jpe3Reset; break;
  }
  *Done = D;
  *Fail = F;
  *Timeout = T;
  *Fault = Fu;
  *Reset = R;
}

/*
 * 拼多段的码流：头 + 第 0 段 + 第 1..Parts-1 段依次搬来 + venc_jpeg_trailer 的尾（Extra 非 0 时先补
 * FF D9，"末段 EOI 由硬件写"不成立时的复核）。第 k 段的数据在 OutCpu + Off[k]，长 Bytes[k]。返回总长。
 */
static uint32_t
VpjStreamAssembleParts (const uint8_t *OutCpu, const uint32_t *Off, const uint32_t *Bytes, uint32_t Parts,
                        uint32_t HdrSize, int Extra, uint8_t *Stream, uint32_t StreamCap)
{
  uint32_t K;
  uint32_t Off2;

  memcpy (Stream, OutCpu, HdrSize);
  Off2 = HdrSize;
  for (K = 0u; K < Parts; K++) {
    memcpy (Stream + Off2, OutCpu + Off[K], Bytes[K]);
    Off2 += Bytes[K];
  }
  if (Extra != 0) {
    Stream[Off2]      = 0xFFu;
    Stream[Off2 + 1u] = 0xD9u;
    Off2 += 2u;
  }
  Off2 += venc_jpeg_trailer (Stream + Off2, StreamCap - Off2);
  return Off2;
}

/*
 * -jpegemc 的一张大图：输入块写源图样；输出块一块，第 0 段从头长起、第 k 段从 align(上一段起点 +
 * PartCap[k-1], 4096) 起；每段 venc_jpeg_img → venc_jpeg_emit → 交给第 k 个核（提交与信号），四段全部
 * 交出之后再按段次序 等栅栏 → 取结果环一项 → venc_jpeg_result(Last = 末段) → 段尾；随后把第 1..n-1 段
 * 依次搬到第 0 段之后、调 venc_jpeg_trailer，判标记（Rst = 段数-1、Dri = 计划的 Dri、宽高）、WIC 解码
 * 与三个平面的 PSNR。末段尾缺 EOI 时照 -jpege 的复核：补 FF D9 再判一遍，能过才写改常量的提示。
 * Submitted[核号] 由 VpjSubmit 自己累计。返回 1 = 全部过；0 = 第一处不过（Why 写出）；-1 = 该图跳过
 * （8176x8176 的块分配失败，Why 写原因）。
 */
static int
VpjRunEmcImage (VPJ_APP *J, const VPJ_EMC_IMG *Im, const char *SaveDir, char *Why, size_t Cap)
{
  VPK_APP        *A = &J->A;
  VPJ_LAYOUT      Layout;
  VENC_JPEG_CFG   Cfg;
  VENC_JPEG_PLAN  Plan;
  VENC_JPEG_IMG   Reg[VPJ_CORE_MAX];
  VENC_WTAB_PRIV  Priv;
  VENC_WTAB_ERROR WErr;
  VENC_JPEG_ERROR PErr;
  VENC_JPEG_ERROR RErr;
  VPK_BLOCK       In;
  VPK_BLOCK       Out;
  uint32_t        Off[VPJ_CORE_MAX];
  uint32_t        Bytes[VPJ_CORE_MAX];
  char            TailWhy[VPJ_CORE_MAX][160];
  int             TailOk[VPJ_CORE_MAX];
  UINT64          Fence[VPJ_CORE_MAX];
  uint64_t        Seq[VPJ_CORE_MAX];
  DWORD           Ms[VPJ_CORE_MAX];
  uint32_t        Core[VPJ_CORE_MAX];
  uint32_t        Parts;
  uint32_t        OutBytes;
  uint32_t        K;
  uint32_t        Signaled = 0u;
  uint32_t        Waited = 0u;
  ULONGLONG       T0;
  ULONGLONG       TotalMs;
  int             ExtraEoi = 0;
  int             Recheck = 0;
  int             JudgeOk = 0;
  char            Why2[320];             /* 拼接判定的原因（复核提示要引用它，先搬到自己的缓冲） */
  uint8_t        *Stream = NULL;
  VPJ_PLANES      P;
  VPJ_REFS        Ref;
  double          Psnr[3];
  double          Floor[3];
  uint32_t        Total = 0u;
  int             Ret = 0;

  memset (&In, 0, sizeof (In));
  memset (&Out, 0, sizeof (Out));
  memset (&P, 0, sizeof (P));
  memset (&Ref, 0, sizeof (Ref));
  Psnr[0] = Psnr[1] = Psnr[2] = -1.0;
  Floor[0] = Floor[1] = Floor[2] = -1.0;
  VpjCaseLayout (Im->Width, Im->Height, VENC_JPEG_IN_NV12, &Layout);
  memset (&Cfg, 0, sizeof (Cfg));
  Cfg.Width        = Im->Width;
  Cfg.Height       = Im->Height;
  Cfg.Input        = VENC_JPEG_IN_NV12;
  Cfg.Stride       = Layout.Stride;
  Cfg.Plane1Offset = Layout.Plane1Offset;
  Cfg.Plane2Offset = Layout.Plane2Offset;
  Cfg.Rotation     = 0u;
  Cfg.Quality      = 90u;
  Cfg.MaxParts     = J->CoreCount;
  Cfg.Flags        = 0u;
  memset (&Plan, 0, sizeof (Plan));
  if (venc_jpeg_plan (&Cfg, &Plan, &PErr) != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_plan rejected the configuration: code %u (%s) field %s value %u",
              PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
              PErr.Value);
    return 0;
  }
  Parts = Plan.Parts;
  Off[0] = Plan.HdrSize;
  for (K = 1u; K < Parts; K++) {
    Off[K] = VpjAlign (Off[K - 1u] + Plan.PartCap[K - 1u], 4096u);
  }
  OutBytes = Off[Parts - 1u] + Plan.PartCap[Parts - 1u] + 4096u;
  Info ("jpegemc %s: %ux%u nv12 q90: mbw %u mbh %u parts %u dri %u header %u byte(s); input block %u, "
        "output block %u byte(s)", Im->Name, Im->Width, Im->Height, Plan.MbW, Plan.MbH, Parts, Plan.Dri,
        Plan.HdrSize, Layout.Bytes, OutBytes);

  {
    UINT64 Min = (A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS;

    if ((VpkBlockCreate (A, Layout.Bytes, Min, VPK_LABEL_BLOCK + 2u, &In, "jpegemc input") == 0) ||
        (VpkBlockCreate (A, OutBytes, Min, VPK_LABEL_BLOCK + 3u, &Out, "jpegemc output") == 0)) {
      snprintf (Why, Cap, "the %u-byte input block or the %u-byte output block could not be created (the "
                "kmt: INFO line above carries the status)", Layout.Bytes, OutBytes);
      if (In.hAlloc != 0u) {
        VpkBlockDestroy (A, &In);
      }
      if (Out.hAlloc != 0u) {
        VpkBlockDestroy (A, &Out);
      }
      return (Im->BigAlloc != 0) ? -1 : 0;
    }
  }
  VpjFillSource (Im->Pattern, Im->Width, Im->Height, VENC_JPEG_IN_NV12, &Layout, (uint8_t *)In.Cpu);
  if (venc_jpeg_header (&Cfg, &Plan, (uint8_t *)Out.Cpu, Plan.HdrSize) != Plan.HdrSize) {
    snprintf (Why, Cap, "venc_jpeg_header wrote fewer bytes than the plan's HdrSize %u", Plan.HdrSize);
    goto done;
  }

  /* 每段的映像先全部生成（这一步不交作业）：读数行给出段起点、容量、行数与 0x19C */
  for (K = 0u; K < Parts; K++) {
    memset (&Reg[K], 0, sizeof (Reg[K]));
    memset (&PErr, 0, sizeof (PErr));
    if (venc_jpeg_img (&Cfg, &Plan, K, (uint32_t)In.Gpu, (uint32_t)(Out.Gpu + Off[K]),
                       Plan.PartCap[K], &Reg[K], &PErr) != VENC_JPEG_OK) {
      snprintf (Why, Cap, "part %u: venc_jpeg_img rejected the image: code %u (%s) field %s value %u", K,
                PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
                PErr.Value);
      goto done;
    }
    Info ("jpegemc %s: part %u: rows %u, first row %u, start %u, cap %u, 0x19C 0x%08X", Im->Name, K,
          Plan.Rows[K], Plan.FirstRow[K], Off[K], Plan.PartCap[K], Reg[K].R[0x19C / 4u]);
  }

  /* 全部交出之后再等（分段的目的就是四核并行；交一段等一段测不到并行，也测不到"另一核在运行时提交"） */
  T0 = GetTickCount64 ();
  for (K = 0u; K < Parts; K++) {
    NTSTATUS Nt;
    NTSTATUS SignalNt = 0;
    UINT64   FenceV = 0u;
    uint64_t SeqV = 0u;

    Core[K] = VpjCoreForPart (J, K);
    memset (&Priv, 0, sizeof (Priv));
    memset (&WErr, 0, sizeof (WErr));
    if (venc_jpeg_emit (&Reg[K], &Priv, A->ResvStart, A->ResvSize, &WErr) != VENC_WTAB_OK) {
      snprintf (Why, Cap, "part %u: venc_jpeg_emit refused the write table: code %u (%s) field %s value %u "
                "entry %u", K, WErr.Code, venc_wtab_reason_name (WErr.Code),
                (WErr.Field != NULL) ? WErr.Field : "-", WErr.Value, WErr.Entry);
      goto done;
    }
    Nt = VpjSubmit (J, Core[K], &Priv, &SeqV);
    Seq[K] = SeqV;
    if (Nt != 0) {
      snprintf (Why, Cap, "part %u: D3DKMTSubmitCommand returned %s; the job must be accepted", K,
                VpkNtStr (Nt));
      goto done;
    }
    if (VpjSignal (J, Core[K], &FenceV, &SignalNt) == 0) {
      snprintf (Why, Cap, "part %u: the monitored fence could not be signaled (nt=%s)", K,
                VpkNtStr (SignalNt));
      goto done;
    }
    Fence[K] = FenceV;
    Signaled = K + 1u;
  }

  /* 按段次序依次等、取结果、判结果；每段的读数行随即写出（后面的步骤失败时读数已在） */
  for (K = 0u; K < Parts; K++) {
    rkgpu_video_enc_result Res;
    uint32_t               ResCode;
    char                   Tail[32];

    Ms[K] = 0u;
    if (VpjWait (J, Core[K], Fence[K], &Ms[K]) == 0) {
      snprintf (Why, Cap, "part %u: the completion fence %llu of node %u \"%s\" did not arrive within %u ms",
                K, (unsigned long long)Fence[K], J->Core[Core[K]].Node, J->Core[Core[K]].Name,
                (unsigned)A->TimeoutMs);
      goto done;
    }
    Waited = K + 1u;
    memset (&Res, 0, sizeof (Res));
    if (VpjEncResultTake (J, Core[K], Seq[K], &Res, Why, Cap) == 0) {
      goto done;
    }
    Bytes[K] = 0u;
    memset (&RErr, 0, sizeof (RErr));
    ResCode = venc_jpeg_result (&Res, (K + 1u == Parts) ? 1u : 0u, Plan.PartCap[K], &Bytes[K], &RErr);
    if (ResCode != VENC_JPEG_RES_OK) {
      snprintf (Why, Cap, "part %u: venc_jpeg_result rejected the job: %s field %s value 0x%X subcode %u; "
                "verdict %u status 0x%08X bs_bytes %u", K, venc_jpeg_result_reason_name (ResCode),
                (RErr.Field != NULL) ? RErr.Field : "-", RErr.Value, RErr.SubCode, Res.Verdict, Res.Status,
                Res.BsBytes);
      goto done;
    }
    VpjTailText ((const uint8_t *)Out.Cpu + Off[K], Bytes[K], Tail, sizeof (Tail));
    Info ("jpegemc %s: part %u core %u: status 0x%08X (frame-done %u slice-done %u) bytes %u time %lu ms "
          "tail %s", Im->Name, K, Core[K], Res.Status,
          (unsigned)((Res.Status & VENC_JPEG_DONE_LAST) != 0),
          (unsigned)((Res.Status & VENC_JPEG_DONE_PART) != 0), Bytes[K], (unsigned long)Ms[K], Tail);
  }
  TotalMs = GetTickCount64 () - T0;
  Info ("jpegemc %s: total %lu ms for %u part(s) (from the first submit to the last part finished)",
        Im->Name, (unsigned long)TotalMs, Parts);

  if (VpjOutGuard (&Out, Why, Cap) == 0) {
    goto done;
  }

  /* 段尾：非末段期望 FF D0+k、末段按"末段 EOI 由硬件写"的当前值判。末段"hardware did not write EOI"
     留给拼接复核；其余失败立即判出。 */
  for (K = 0u; K < Parts; K++) {
    TailOk[K] = VpjPartTail ((const uint8_t *)Out.Cpu + Off[K], Bytes[K], K, (K + 1u == Parts) ? 1 : 0,
                             (int)VENC_JPEG_HW_WRITES_EOI, TailWhy[K], sizeof (TailWhy[K]));
  }
  for (K = 0u; K < Parts; K++) {
    if (TailOk[K] != 0) {
      continue;
    }
    if ((K + 1u == Parts) && (strstr (TailWhy[K], "hardware did not write EOI") != NULL)) {
      ExtraEoi = 1;
      Recheck = 1;
      break;
    }
    snprintf (Why, Cap, "tail (part %u): %s", K, TailWhy[K]);
    goto done;
  }

  /* 拼接（第 1..n-1 段搬到第 0 段之后）、标记、解码、参照平面与下限；复核时先补 FF D9 */
  {
    uint32_t    Sum = Plan.HdrSize;
    uint32_t    StreamCap;
    VPJ_MARKERS Mk;

    for (K = 0u; K < Parts; K++) {
      Sum += Bytes[K];
    }
    StreamCap = Sum + 8u + ((ExtraEoi != 0) ? 2u : 0u);
    Stream = (uint8_t *)malloc (StreamCap);
    if (Stream == NULL) {
      snprintf (Why, Cap, "out of memory for the %u-byte stream", StreamCap);
      goto done;
    }
    Total = VpjStreamAssembleParts ((const uint8_t *)Out.Cpu, Off, Bytes, Parts, Plan.HdrSize, ExtraEoi,
                                    Stream, StreamCap);
    if (VpjStreamMarkers (Stream, Total, Im->Width, Im->Height, Parts - 1u, &Mk, Why, Cap) != 0) {
      if (Mk.Dri == Plan.Dri) {
        if (VpjStreamDecode (Stream, Total, Im->Width, Im->Height, &P, Why, Cap) != 0) {
          if (VpjRefsBuild (Im->Pattern, Im->Width, Im->Height, VENC_JPEG_IN_NV12, -1, 0, &Ref, Why,
                            Cap) != 0) {
            VpjRefsPsnr (&Ref, &P, Psnr);
            {
              int NoFloor = 0;

              if (VpjPsnrOk (Im->Pattern, Im->Width, Im->Height, 90u, 0, Psnr, Floor, &NoFloor) != 0) {
                JudgeOk = 1;
              } else if (NoFloor != 0) {
                snprintf (Why, Cap, "no PSNR floor for pattern %u %ux%u Q90 (readings above)",
                          (unsigned)Im->Pattern, Im->Width, Im->Height);
              } else {
                snprintf (Why, Cap, "psnr Y %.2f Cb %.2f Cr %.2f is below the floor %.1f %.1f %.1f "
                          "(readings above)", Psnr[0], Psnr[1], Psnr[2], Floor[0], Floor[1], Floor[2]);
              }
            }
          }
        }
      } else {
        snprintf (Why, Cap, "VpjMarkers readings differ: expected dri %u, got %u", Plan.Dri, Mk.Dri);
      }
    }
  }
  Info ("jpegemc %s: stream %u byte(s), psnr Y %.2f Cb %.2f Cr %.2f (floor %.1f %.1f %.1f)", Im->Name,
        Total, Psnr[0], Psnr[1], Psnr[2], Floor[0], Floor[1], Floor[2]);
  if (JudgeOk == 0) {
    if (Recheck != 0) {
      snprintf (Why2, sizeof (Why2), "%s", Why);
      snprintf (Why, Cap, "tail (part %u): %s; appending FF D9 does not make the stream pass: %s",
                Parts - 1u, TailWhy[Parts - 1u], Why2);
    }
    goto done;                         /* 原因已在 Why（标记、解码、PSNR 行或 no PSNR floor） */
  }
  if (Recheck != 0) {
    snprintf (Why, Cap, "tail (part %u): %s; appending FF D9 makes the stream decode and pass the "
              "floors, so the hardware did not write EOI: set VENC_JPEG_HW_WRITES_EOI to 0",
              Parts - 1u, TailWhy[Parts - 1u]);
    goto done;
  }

  if (SaveDir != NULL) {
    if (VpjSaveCase (SaveDir, Im->Name, Stream, Total, (const uint8_t *)In.Cpu, Layout.Bytes, Why,
                     Cap) == 0) {
      goto done;
    }
  }
  Ret = 1;

done:
  /* 已交出还没等到的段等完（上限之内），不留作业给拆掉一半的设备 */
  while (Waited < Signaled) {
    DWORD MsDummy = 0u;

    (void)VpjWait (J, Core[Waited], Fence[Waited], &MsDummy);
    Waited++;
  }
  if (In.hAlloc != 0u) {
    VpkBlockDestroy (A, &In);
  }
  if (Out.hAlloc != 0u) {
    VpkBlockDestroy (A, &Out);
  }
  free (Stream);
  VpjPlanesFree (&P);
  VpjRefsFree (&Ref);
  return Ret;
}

/*
 * -jpegemc 的四核同编：图样 B 1280x720 NV12 Q90，每个找到的核各一个作业，全部交出之后再依次等（同核
 * 各自的栅栏）。每核各一块输出（各带护栏页），输入共用一块；四核是同一 IP、同一份寄存器映像，四份输出
 * 必须逐字节相同（jpegemc-quad-same），任何不同都指向某个核的地址翻译或清缓存问题。每核一项
 * jpegemc-quad-<k>（判据同 -jpege 的用例，判定阶段与 -jpege 共用 VpjJudgeCased）。-save <目录> 时每核
 * 写 <名字>.jpg 与 <名字>.src。
 */
static void
VpjRunEmcQuad (VPJ_APP *J, const char *SaveDir, char *Why, size_t Cap)
{
  VPK_APP        *A = &J->A;
  VPJ_CASE        C;
  VPJ_LAYOUT      Layout;
  VENC_JPEG_CFG   Cfg;
  VENC_JPEG_PLAN  Plan;
  VENC_JPEG_IMG   Reg;
  VENC_WTAB_PRIV  Priv;
  VENC_WTAB_ERROR WErr;
  VENC_JPEG_ERROR PErr;
  VENC_JPEG_ERROR RErr;
  VPK_BLOCK       In;
  VPK_BLOCK       Out[VPJ_CORE_MAX];
  rkgpu_video_enc_result Res[VPJ_CORE_MAX];
  uint32_t        Bytes[VPJ_CORE_MAX];
  UINT64          Fence[VPJ_CORE_MAX];
  uint64_t        Seq[VPJ_CORE_MAX];
  DWORD           Ms[VPJ_CORE_MAX];
  uint8_t        *Stream[VPJ_CORE_MAX];
  size_t          StreamBytes[VPJ_CORE_MAX];
  char            Name[48];
  char            WhyK[640];
  uint32_t        HdrSize;
  uint32_t        OutBytes;
  uint32_t        K;
  uint32_t        Signaled = 0u;
  uint32_t        Waited = 0u;
  uint32_t        FirstFail = VPJ_CORE_MAX;
  int             StepsOk = 1;
  int             SameOk = 1;

  C.Pattern = VPC_PATTERN_B;
  C.Width   = 1280u;
  C.Height  = 720u;
  C.Q       = 90u;
  C.Input   = VENC_JPEG_IN_NV12;
  C.Rot     = 0u;
  memset (Out, 0, sizeof (Out));
  for (K = 0u; K < VPJ_CORE_MAX; K++) {
    Stream[K] = NULL;
    StreamBytes[K] = 0u;
  }
  VpjCaseLayout (C.Width, C.Height, C.Input, &Layout);
  memset (&Cfg, 0, sizeof (Cfg));
  Cfg.Width        = C.Width;
  Cfg.Height       = C.Height;
  Cfg.Input        = C.Input;
  Cfg.Stride       = Layout.Stride;
  Cfg.Plane1Offset = Layout.Plane1Offset;
  Cfg.Plane2Offset = Layout.Plane2Offset;
  Cfg.Rotation     = 0u;
  Cfg.Quality      = C.Q;
  Cfg.MaxParts     = 1u;
  Cfg.Flags        = 0u;
  memset (&Plan, 0, sizeof (Plan));
  if (venc_jpeg_plan (&Cfg, &Plan, &PErr) != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_plan rejected the configuration: code %u (%s) field %s value %u",
              PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
              PErr.Value);
    StepsOk = 0;
    FirstFail = 0u;
  }
  HdrSize  = Plan.HdrSize;
  OutBytes = HdrSize + Plan.PartCap[0] + 4096u;

  if (StepsOk != 0) {
    UINT64 Min = (A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS;

    if ((VpkBlockCreate (A, Layout.Bytes, Min, VPK_LABEL_BLOCK + 4u, &In, "jpegemc quad input") == 0)) {
      snprintf (Why, Cap, "the %u-byte input block could not be created (the kmt: INFO line above carries "
                "the status)", Layout.Bytes);
      StepsOk = 0;
      FirstFail = 0u;
    } else {
      VpjFillSource (C.Pattern, C.Width, C.Height, C.Input, &Layout, (uint8_t *)In.Cpu);
      for (K = 0u; K < J->CoreCount; K++) {
        snprintf (Name, sizeof (Name), "jpegemc-quad-%u", K);
        if (VpkBlockCreate (A, OutBytes, Min, VPK_LABEL_BLOCK + 5u + K, &Out[K], Name) == 0) {
          snprintf (Why, Cap, "%s: the %u-byte output block could not be created (the kmt: INFO line above "
                    "carries the status)", Name, OutBytes);
          StepsOk = 0;
          FirstFail = K;
          break;
        }
        if (venc_jpeg_header (&Cfg, &Plan, (uint8_t *)Out[K].Cpu, HdrSize) != HdrSize) {
          snprintf (Why, Cap, "%s: venc_jpeg_header wrote fewer bytes than the plan's HdrSize %u", Name,
                    HdrSize);
          StepsOk = 0;
          FirstFail = K;
          break;
        }
      }
    }
  }

  /* 全部交出之后再依次等：四核同时各有一个作业在途 */
  if (StepsOk != 0) {
    for (K = 0u; K < J->CoreCount; K++) {
      NTSTATUS Nt;
      NTSTATUS SignalNt = 0;
      UINT64   FenceV = 0u;
      uint64_t SeqV = 0u;

      memset (&Reg, 0, sizeof (Reg));
      memset (&PErr, 0, sizeof (PErr));
      if (venc_jpeg_img (&Cfg, &Plan, 0u, (uint32_t)In.Gpu, (uint32_t)(Out[K].Gpu + HdrSize),
                         Plan.PartCap[0], &Reg, &PErr) != VENC_JPEG_OK) {
        snprintf (Why, Cap, "core %u: venc_jpeg_img rejected the image: code %u (%s) field %s value %u", K,
                  PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
                  PErr.Value);
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      memset (&Priv, 0, sizeof (Priv));
      memset (&WErr, 0, sizeof (WErr));
      if (venc_jpeg_emit (&Reg, &Priv, A->ResvStart, A->ResvSize, &WErr) != VENC_WTAB_OK) {
        snprintf (Why, Cap, "core %u: venc_jpeg_emit refused the write table: code %u (%s) field %s value %u "
                  "entry %u", K, WErr.Code, venc_wtab_reason_name (WErr.Code),
                  (WErr.Field != NULL) ? WErr.Field : "-", WErr.Value, WErr.Entry);
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      Nt = VpjSubmit (J, K, &Priv, &SeqV);
      Seq[K] = SeqV;
      if (Nt != 0) {
        snprintf (Why, Cap, "core %u: D3DKMTSubmitCommand returned %s; the job must be accepted", K,
                  VpkNtStr (Nt));
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      if (VpjSignal (J, K, &FenceV, &SignalNt) == 0) {
        snprintf (Why, Cap, "core %u: the monitored fence could not be signaled (nt=%s)", K,
                  VpkNtStr (SignalNt));
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      Fence[K] = FenceV;
      Signaled = K + 1u;
    }
  }

  /* 等与判：先取每核的结果环一项（失败的那核不再等后面的核），再逐核走 VpjJudgeCased */
  if (StepsOk != 0) {
    for (K = 0u; K < J->CoreCount; K++) {
      snprintf (Name, sizeof (Name), "jpegemc-quad-%u", K);
      Ms[K] = 0u;
      if (VpjWait (J, K, Fence[K], &Ms[K]) == 0) {
        snprintf (Why, Cap, "%s: the completion fence %llu of node %u \"%s\" did not arrive within %u ms",
                  Name, (unsigned long long)Fence[K], J->Core[K].Node, J->Core[K].Name,
                  (unsigned)A->TimeoutMs);
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      memset (&Res[K], 0, sizeof (Res[K]));
      if (VpjEncResultTake (J, K, Seq[K], &Res[K], Why, Cap) == 0) {
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      Bytes[K] = 0u;
      memset (&RErr, 0, sizeof (RErr));
      if (venc_jpeg_result (&Res[K], 1u, Plan.PartCap[0], &Bytes[K], &RErr) != VENC_JPEG_RES_OK) {
        snprintf (Why, Cap, "%s: venc_jpeg_result rejected the job: %s field %s value 0x%X subcode %u; "
                  "verdict %u status 0x%08X bs_bytes %u", Name, venc_jpeg_result_reason_name (RErr.Code),
                  (RErr.Field != NULL) ? RErr.Field : "-", RErr.Value, RErr.SubCode, Res[K].Verdict,
                  Res[K].Status, Res[K].BsBytes);
        StepsOk = 0;
        FirstFail = K;
        break;
      }
      Waited = K + 1u;
    }
  }

  /* 逐核判：走到失败那核之前的核正常判；失败那核 FAIL；其后的核没有可核对的对象，SKIP 写同一原因 */
  for (K = 0u; K < J->CoreCount; K++) {
    snprintf (Name, sizeof (Name), "jpegemc-quad-%u", K);
    if (K >= Waited) {
      if (K == FirstFail) {
        Test (Name, 0, Why);
      } else {
        Skip (Name, Why);
      }
      continue;
    }
    if (VpjJudgeCased (K, &C, Name, "jpegemc", &Out[K], In.Cpu, Layout.Bytes, &Res[K], Bytes[K],
                       HdrSize, Ms[K], SaveDir, &Stream[K], &StreamBytes[K], WhyK,
                       sizeof (WhyK)) != 0) {
      Test (Name, 1, "");
    } else {
      Test (Name, 0, WhyK);
    }
  }

  /* jpegemc-quad-same：四份输出逐字节相同。某核没有拼好的码流时（它的项已失败）写缺哪一份。 */
  for (K = 0u; K < J->CoreCount; K++) {
    if (Stream[K] == NULL) {
      snprintf (Name, sizeof (Name), "jpegemc-quad-%u", K);
      snprintf (Why, Cap, "%s has no complete stream (its judgment failed above)", Name);
      SameOk = 0;
      break;
    }
    if (K == 0u) {
      continue;
    }
    if ((StreamBytes[K] != StreamBytes[0]) || (memcmp (Stream[K], Stream[0], StreamBytes[K]) != 0)) {
      size_t Off2 = 0u;

      while ((Off2 < StreamBytes[K]) && (Off2 < StreamBytes[0]) &&
             (Stream[K][Off2] == Stream[0][Off2])) {
        Off2++;
      }
      snprintf (Why, Cap, "core %u's stream is %llu byte(s) and core 0's is %llu byte(s); they differ first "
                "at byte %llu (core %u %02X, core 0 %02X): the cores are the same IP, so a difference points "
                "at that core's address translation or the clear-cache switch", K,
                (unsigned long long)StreamBytes[K], (unsigned long long)StreamBytes[0],
                (unsigned long long)Off2, K,
                (Off2 < StreamBytes[K]) ? (unsigned)Stream[K][Off2] : 0u,
                (Off2 < StreamBytes[0]) ? (unsigned)Stream[0][Off2] : 0u);
      SameOk = 0;
      break;
    }
  }
  if (SameOk != 0) {
    Info ("jpegemc-quad-same: %u stream(s) of %llu byte(s) each, byte for byte the same", J->CoreCount,
          (unsigned long long)StreamBytes[0]);
    Test ("jpegemc-quad-same", 1, "");
  } else {
    Test ("jpegemc-quad-same", 0, Why);
  }

  while (Waited < Signaled) {
    DWORD MsDummy = 0u;

    (void)VpjWait (J, Waited, Fence[Waited], &MsDummy);
    Waited++;
  }
  if (In.hAlloc != 0u) {
    VpkBlockDestroy (A, &In);
  }
  for (K = 0u; K < J->CoreCount; K++) {
    if (Out[K].hAlloc != 0u) {
      VpkBlockDestroy (A, &Out[K]);
    }
  }
  for (K = 0u; K < VPJ_CORE_MAX; K++) {
    free (Stream[K]);
  }
}

/*
 * 一整组 -jpegemc：设备侧（找到的核少于 2 个时整组 SKIP）→ 组前读一次 VIDEO_STATE → 三张大图（段 k 交给
 * 第 k 个核）→ 1080p 在第一个核上不分段编一次 → 每核各编一张 1280x720 与 quad-same → 组后再读一次
 * VIDEO_STATE，判每核的 Done 增量等于本组交给它的作业数、四项错误计数增量为 0。设备侧不可用时各项各写
 * 一行 SKIP / FAIL 并写原因。
 */
static void
VpRunJpegemc (const char *LuidArg, DWORD TimeoutMs, const char *SaveDir)
{
  VPJ_APP           *J = &g_vpjApp;
  char               Why[640] = "";
  rkgpu_video_state  StBefore;
  rkgpu_video_state  StAfter;
  NTSTATUS           NtB;
  NTSTATUS           NtA;
  int32_t            StB;
  int32_t            StA;
  int                HaveBefore;
  int                HaveAfter;
  uint32_t           I;
  int                BlocksOk = 1;

  memset (&g_vpjIn, 0, sizeof (g_vpjIn));
  memset (&g_vpjOut, 0, sizeof (g_vpjOut));
  memset (&StBefore, 0, sizeof (StBefore));
  memset (&StAfter, 0, sizeof (StAfter));
  NtB = 0;
  NtA = 0;
  StB = 0;
  StA = 0;
  if (VpjUp (J, LuidArg, TimeoutMs, Why, sizeof (Why)) == 0) {
    Info ("jpegemc: the device side is not available: %s", Why);
    for (I = 0u; I < 3u; I++) {
      Skip (k_vpjEmcImg[I].Name, Why);
    }
    Skip ("jpegemc-1080p-single", Why);
    Skip ("jpegemc-quad-same", Why);
    Skip ("jpegemc-state", Why);
    VpkAdapterClose (&J->A);
    return;
  }
  if (J->CoreCount < 2u) {
    Info ("jpegemc: %u core(s) found; splitting a stream and the four-core run need at least 2",
          J->CoreCount);
    snprintf (Why, sizeof (Why), "only %u JPEG core(s) found; splitting a stream and the four-core run "
              "need at least 2", J->CoreCount);
    for (I = 0u; I < 3u; I++) {
      Skip (k_vpjEmcImg[I].Name, Why);
    }
    Skip ("jpegemc-1080p-single", Why);
    for (I = 0u; I < J->CoreCount; I++) {
      char Name[48];

      snprintf (Name, sizeof (Name), "jpegemc-quad-%u", I);
      Skip (Name, Why);
    }
    Skip ("jpegemc-quad-same", Why);
    Skip ("jpegemc-state", Why);
    VpjDown (J);
    VpkAdapterClose (&J->A);
    return;
  }
  Info ("jpegemc: %u core(s) found; parts go to cores in name order (VEPU121-<k>)", J->CoreCount);

  /* 组前的 VIDEO_STATE：jpegemc-state 用（组后再读一次） */
  HaveBefore = VpkVideoState (&J->A, &StBefore, &NtB, &StB);

  /* 1080p-single 走 -jpege 的用例路径（VpjEncode 用共用的两块），这里按 1920x1080 NV12 分配 */
  {
    UINT64 Min = (J->A.ResvSize != 0u) ? (J->A.ResvStart + J->A.ResvSize) : VPK_LOW_ADDRESS;

    if ((VpkBlockCreate (&J->A, VPJ_IN_MAX, Min, VPK_LABEL_BLOCK + 0u, &g_vpjIn, "jpegemc input") == 0) ||
        (VpkBlockCreate (&J->A, VPJ_OUT_MAX, Min, VPK_LABEL_BLOCK + 1u, &g_vpjOut, "jpegemc output") == 0)) {
      snprintf (Why, sizeof (Why), "the %u-byte input block or the %u-byte output block could not be "
                "mapped and made resident (the kmt: INFO line above carries the status)",
                (unsigned)VPJ_IN_MAX, (unsigned)VPJ_OUT_MAX);
      Info ("jpegemc: the shared blocks could not be created: %s", Why);
      BlocksOk = 0;
    }
  }

  /* 三张大图：段 k 交给第 k 个核，全部交出之后再依次等 */
  for (I = 0u; I < 3u; I++) {
    int Ok = VpjRunEmcImage (J, &k_vpjEmcImg[I], SaveDir, Why, sizeof (Why));

    if (Ok > 0) {
      Test (k_vpjEmcImg[I].Name, 1, "");
    } else if (Ok == 0) {
      Test (k_vpjEmcImg[I].Name, 0, Why);
    } else {
      Skip (k_vpjEmcImg[I].Name, Why);
    }
  }

  /* jpegemc-1080p-single：与四段的耗时对照（判据同 -jpege 的用例） */
  {
    VPJ_CASE C;
    char     Fail[640];
    int      Ok;

    C.Pattern = VPC_PATTERN_B;
    C.Width   = 1920u;
    C.Height  = 1080u;
    C.Q       = 90u;
    C.Input   = VENC_JPEG_IN_NV12;
    C.Rot     = 0u;
    if (BlocksOk == 0) {
      Test ("jpegemc-1080p-single", 0, Why);
    } else {
      Ok = VpjRunCase (J, VpjCoreForPart (J, 0u), &C, "jpegemc-1080p-single", "jpegemc", SaveDir, NULL,
                       NULL, Fail, sizeof (Fail));
      Test ("jpegemc-1080p-single", Ok, Fail);
    }
  }

  VpjRunEmcQuad (J, SaveDir, Why, sizeof (Why));

  /* jpegemc-state：组前组后各读一次；四段的字段按共享头这一版才有，版本或长度不够时记 SKIP */
  HaveAfter = VpkVideoState (&J->A, &StAfter, &NtA, &StA);
  if ((HaveBefore == 0) || (HaveAfter == 0)) {
    snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read %s the group: nt=%s status "
              "0x%08lX", (HaveBefore == 0) ? "before" : "after",
              VpkNtStr ((HaveBefore == 0) ? NtB : NtA),
              (unsigned long)(ULONG)((HaveBefore == 0) ? StB : StA));
    Test ("jpegemc-state", 0, Why);
  } else if ((StAfter.Version < RKGPU_VIDEO_STATE_VERSION) ||
             (StAfter.Size < RKGPU_VIDEO_STATE_SIZE_V8)) {
    snprintf (Why, sizeof (Why), "VIDEO_STATE version %u (%u bytes) is older than the shared header's "
              "version %u (%u bytes); the four VEPU121 segments are not in the output",
              StAfter.Version, StAfter.Size, (unsigned)RKGPU_VIDEO_STATE_VERSION,
              (unsigned)RKGPU_VIDEO_STATE_SIZE_V8);
    Skip ("jpegemc-state", Why);
  } else {
    int Ok = 1;

    Info ("jpegemc-state: VIDEO_STATE version %u (%u bytes), the four VEPU121 segments present",
          StAfter.Version, StAfter.Size);
    for (I = 0u; I < J->CoreCount; I++) {
      int      No = VpjCoreNoOfName (J->Core[I].Name);
      uint32_t D1, F1, T1, Fu1, R1, D2, F2, T2, Fu2, R2;
      uint32_t Dd, Fd, Td, Fud, Rd;

      if (No < 0) {
        No = (int)I;                     /* 名字对不上时按找到的次序取段（判读会失去核号对应，写出来） */
        Info ("jpegemc-state: node %u \"%s\" does not match the shared header's node names; reading "
              "segment %d for it", J->Core[I].Node, J->Core[I].Name, No);
      }
      VpjCoreCounters (&StBefore, (uint32_t)No, &D1, &F1, &T1, &Fu1, &R1);
      VpjCoreCounters (&StAfter,  (uint32_t)No, &D2, &F2, &T2, &Fu2, &R2);
      Dd  = D2  - D1;
      Fd  = F2  - F1;
      Td  = T2  - T1;
      Fud = Fu2 - Fu1;
      Rd  = R2  - R1;
      Info ("jpegemc-state: core %u \"%s\" (segment %d): %u job(s) submitted, done +%u, fail +%u, timeout "
            "+%u, fault +%u, reset +%u", I, J->Core[I].Name, No, J->Core[I].Submitted, Dd, Fd, Td, Fud,
            Rd);
      if (Dd != J->Core[I].Submitted) {
        snprintf (Why, sizeof (Why), "core %u (\"%s\"): Done +%u, want %u (the job count handed to this "
                  "core in this group)", I, J->Core[I].Name, Dd, J->Core[I].Submitted);
        Ok = 0;
        break;
      }
      if ((Fd != 0u) || (Td != 0u) || (Fud != 0u) || (Rd != 0u)) {
        snprintf (Why, sizeof (Why), "core %u (\"%s\"): the error counters moved: fail +%u, timeout +%u, "
                  "fault +%u, reset +%u, want all 0", I, J->Core[I].Name, Fd, Td, Fud, Rd);
        Ok = 0;
        break;
      }
    }
    Test ("jpegemc-state", Ok, Why);
  }

  if (g_vpjIn.hAlloc != 0u) {
    VpkBlockDestroy (&J->A, &g_vpjIn);
  }
  if (g_vpjOut.hAlloc != 0u) {
    VpkBlockDestroy (&J->A, &g_vpjOut);
  }
  memset (&g_vpjIn, 0, sizeof (g_vpjIn));
  memset (&g_vpjOut, 0, sizeof (g_vpjOut));
  VpjDown (J);
  VpkAdapterClose (&J->A);
}

/* ---- -jdump ------------------------------------------------------------------------------------------------------- */

/* -jdump 的固定假地址与容量（只为与寄存器库单测的写表期望逐项对照，不按头长与 PartCap 排；四段的段容量
   与"不分段"的容量取库单测同款的取值，0x0D4 的读数因此与那两张表相同）。 */
#define VPJ_JDUMP_IN_GPU     0x10000000u
#define VPJ_JDUMP_STRIDE     2048u
#define VPJ_JDUMP_PLANE1     (2048u * 1088u)
#define VPJ_JDUMP_OUT0       0x20000270u
#define VPJ_JDUMP_PART_BASE  0x30000000u
#define VPJ_JDUMP_PART_STEP  0x200000u
#define VPJ_JDUMP_CAP_SINGLE 0x003FFD90u
#define VPJ_JDUMP_CAP_PART0  0x001FFD90u
#define VPJ_JDUMP_CAP_PART   0x00200000u

/* 小图一种（1280x720）的行距与色度平面偏移：行距 1280 是 8 的倍数（NV12 的行距要求），平面偏移取
   1280 × 720，即行距乘 align16(高) 的下限（720 已是 16 的倍数）。 */
#define VPJ_JDUMP_STRIDE_SMALL 1280u
#define VPJ_JDUMP_PLANE1_SMALL (1280u * 720u)

/*
 * -jdump 的一种（Tag 是 "single"、"parts4" 或 "small"）：Width × Height NV12 Q90，MaxParts 1 或 4，
 * 行距、色度平面偏移与假地址按传入的取值固定。段名 jpege_<Tag>_<宽>x<高>，是写表逐条打印（Regs）时的
 * 段名，与 -dump 的段名同一写法；帧号就是段号。
 * 计划 → 头（打印头长与 CRC32）→ 每段 venc_jpeg_img（打印 0x0C0、0x0C4、0x0F0、0x134、0x19C、0x1AC、
 * 0x1B4）→ venc_jpeg_emit（打印结果、条目数、地址条目数；Regs 时接着打印条数行与逐条写表）。判据：各步
 * 返回通过、每段 184 条。打印的值由读结果的人与库单测的表逐项对照，这里不写死期望。返回 1 = 过。
 */
static int
VpjJdumpOne (const char *Tag, uint32_t Width, uint32_t Height, uint32_t Stride, uint32_t Plane1,
             uint32_t MaxParts, int Regs, char *Why, size_t Cap)
{
  VENC_JPEG_CFG   Cfg;
  VENC_JPEG_PLAN  Plan;
  VENC_JPEG_IMG   Reg;
  VENC_WTAB_PRIV  Priv;
  VENC_WTAB_ERROR WErr;
  VENC_JPEG_ERROR PErr;
  uint8_t         Hdr[1024];
  char            Name[32];
  char            SegName[48];
  char            List[96];
  size_t          Pos;
  uint32_t        HdrLen;
  uint32_t        Crc;
  uint32_t        K;
  uint32_t        OutGpu;
  uint32_t        OutCap;

  snprintf (Name, sizeof (Name), "jdump-%s", Tag);
  snprintf (SegName, sizeof (SegName), "jpege_%s_%ux%u", Tag, Width, Height);
  memset (&Cfg, 0, sizeof (Cfg));
  Cfg.Width        = Width;
  Cfg.Height       = Height;
  Cfg.Input        = VENC_JPEG_IN_NV12;
  Cfg.Stride       = Stride;
  Cfg.Plane1Offset = Plane1;
  Cfg.Rotation     = 0u;
  Cfg.Quality      = 90u;
  Cfg.MaxParts     = MaxParts;
  Cfg.Flags        = 0u;
  memset (&Plan, 0, sizeof (Plan));
  if (venc_jpeg_plan (&Cfg, &Plan, &PErr) != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_plan rejected the configuration: code %u (%s) field %s value %u",
              PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
              PErr.Value);
    Test (Name, 0, Why);
    return 0;
  }
  memset (Hdr, 0, sizeof (Hdr));
  HdrLen = venc_jpeg_header (&Cfg, &Plan, Hdr, (uint32_t)sizeof (Hdr));
  if (HdrLen != Plan.HdrSize) {
    snprintf (Why, Cap, "venc_jpeg_header wrote %u byte(s), want the plan's HdrSize %u", HdrLen,
              Plan.HdrSize);
    Test (Name, 0, Why);
    return 0;
  }
  Crc = VpCrc32 (0xFFFFFFFFu, Hdr, HdrLen) ^ 0xFFFFFFFFu;
  List[0] = '\0';
  Pos = 0u;
  for (K = 0u; K < Plan.Parts; K++) {
    Pos += (size_t)snprintf (List + Pos, sizeof (List) - Pos, "%s%u", (K != 0u) ? "/" : "",
                             Plan.Rows[K]);
  }
  Info ("jdump %s: plan: mbw %u mbh %u parts %u, rows %s", Tag, Plan.MbW, Plan.MbH,
        Plan.Parts, List);
  List[0] = '\0';
  Pos = 0u;
  for (K = 0u; K < Plan.Parts; K++) {
    Pos += (size_t)snprintf (List + Pos, sizeof (List) - Pos, "%s%u", (K != 0u) ? "/" : "",
                             Plan.FirstRow[K]);
  }
  Info ("jdump %s: plan: first row %s, dri %u, header %u byte(s), crc32 0x%08X", Tag, List, Plan.Dri,
        HdrLen, Crc);

  for (K = 0u; K < Plan.Parts; K++) {
    uint32_t AddrCount = 0u;
    uint32_t I;

    OutGpu = (K == 0u) ? VPJ_JDUMP_OUT0 : (VPJ_JDUMP_PART_BASE + (K - 1u) * VPJ_JDUMP_PART_STEP);
    OutCap = (MaxParts == 1u) ? VPJ_JDUMP_CAP_SINGLE
                              : ((K == 0u) ? VPJ_JDUMP_CAP_PART0 : VPJ_JDUMP_CAP_PART);
    memset (&Reg, 0, sizeof (Reg));
    memset (&PErr, 0, sizeof (PErr));
    if (venc_jpeg_img (&Cfg, &Plan, K, VPJ_JDUMP_IN_GPU, OutGpu, OutCap, &Reg, &PErr) != VENC_JPEG_OK) {
      snprintf (Why, Cap, "part %u: venc_jpeg_img rejected the image: code %u (%s) field %s value %u", K,
                PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
                PErr.Value);
      Test (Name, 0, Why);
      return 0;
    }
    memset (&Priv, 0, sizeof (Priv));
    memset (&WErr, 0, sizeof (WErr));
    if (venc_jpeg_emit (&Reg, &Priv, 0u, 0u, &WErr) != VENC_WTAB_OK) {
      snprintf (Why, Cap, "part %u: venc_jpeg_emit refused the write table: code %u (%s) field %s value %u "
                "entry %u", K, WErr.Code, venc_wtab_reason_name (WErr.Code),
                (WErr.Field != NULL) ? WErr.Field : "-", WErr.Value, WErr.Entry);
      Test (Name, 0, Why);
      return 0;
    }
    for (I = 0u; I < Priv.Count; I++) {
      if ((Priv.Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
        AddrCount++;
      }
    }
    Info ("jdump %s part %u: img ok, emit ok: entries %u, addresses %u; 0x0C0 0x%08X, 0x0C4 0x%08X, "
          "0x0F0 0x%08X, 0x134 0x%08X, 0x19C 0x%08X, 0x1AC 0x%08X, 0x1B4 0x%08X", Tag, K, Priv.Count,
          AddrCount, Reg.R[0x0C0 / 4u], Reg.R[0x0C4 / 4u], Reg.R[0x0F0 / 4u], Reg.R[0x134 / 4u],
          Reg.R[0x19C / 4u], Reg.R[0x1AC / 4u], Reg.R[0x1B4 / 4u]);
    /* -regs：段号就是帧号——一段硬件作业对应一帧，比较器按"段、帧、条目"读入 */
    if (Regs != 0) {
      printf ("DUMP %s frame %u: entries %u addresses %u\n", SegName, K, Priv.Count, AddrCount);
      VphDumpEntries (SegName, K, Priv.Entry, Priv.Count);
    }
    if (Priv.Count != 184u) {
      snprintf (Why, Cap, "part %u: venc_jpeg_emit gave %u entries, want 184 (one entry per register)", K,
                Priv.Count);
      Test (Name, 0, Why);
      return 0;
    }
  }
  Test (Name, 1, "");
  return 1;
}

/*
 * 一整组 -jdump：1920x1080 NV12 Q90 不分段与四段、1280x720 NV12 Q90 不分段各一次，固定假地址。三项
 * jdump-single、jdump-parts4、jdump-small。1280x720 是 MPP 在 RK3588 上仍不分段的最大一档（JPEG 的
 * HAL 把"1280 × 720 以内且一边不大于 720"的图整张编码），加这一项才比得到不分段的写法。
 * Regs 非 0 时每段另打印条数行与逐条写表。不碰 GPU：只有库调用与打印。
 */
static void
VpRunJdump (int Regs)
{
  char Why[320];

  Info ("jdump: 1920x1080 nv12 q90 at fixed fake addresses (input 0x10000000, stride 2048, plane1 "
        "offset 2228224, part 0 out 0x20000270, further parts 0x30000000 + <k-1>*0x200000); the values "
        "are for comparison with the register library's unit-test tables");
  Info ("jdump: small 1280x720 nv12 q90 at fixed fake addresses (input 0x%08X, stride %u, plane1 offset "
        "%u, out 0x%08X); 1280x720 is the largest size mpp encodes undivided on rk3588", VPJ_JDUMP_IN_GPU,
        VPJ_JDUMP_STRIDE_SMALL, VPJ_JDUMP_PLANE1_SMALL, VPJ_JDUMP_OUT0);
  (void)VpjJdumpOne ("single", 1920u, 1080u, VPJ_JDUMP_STRIDE, VPJ_JDUMP_PLANE1, 1u, Regs, Why,
                     sizeof (Why));
  (void)VpjJdumpOne ("parts4", 1920u, 1080u, VPJ_JDUMP_STRIDE, VPJ_JDUMP_PLANE1, 4u, Regs, Why,
                     sizeof (Why));
  (void)VpjJdumpOne ("small", 1280u, 720u, VPJ_JDUMP_STRIDE_SMALL, VPJ_JDUMP_PLANE1_SMALL, 1u, Regs, Why,
                     sizeof (Why));
}

/* ---- 单元 6 的 -reject 段 ------------------------------------------------------------------------------------------ */

/*
 * 每条单元 6 校验规则一张只违反它的写表（docs/video/engine/validation/reference.md），交给
 * 第一个核；改动与期望的原因出自该文件的整表核对表。原因码 3 的整表核对有十一种（头格式号之外的一种是缺条目），
 * 同一原因码每个进程每个单元只写第一次：第一源（头里的格式号）按日志原文判，其余十种按该核 VIDEO_STATE 的
 * Reject 恰好加一判（Want 为 NULL，照单元 3 VprjRunCase 的两支）。最后一项 valid 不改表：作业完成、
 * venc_jpeg_result 通过，证明前面各条之后核仍可用。
 */
enum {
  VPU6_FORMAT = 0, VPU6_UNIT, VPU6_COUNT, VPU6_RANGE, VPU6_ALIGN, VPU6_DUP, VPU6_FLAGS,
  VPU6_ENC_FORMAT, VPU6_MB_SIZE, VPU6_NO_START, VPU6_ENDIAN, VPU6_INT_TIMEOUT, VPU6_INT_OFF,
  VPU6_INT_CLEAR, VPU6_RST_ROWS, VPU6_RST_NOSLICE, VPU6_SLICE_NORST, VPU6_NOT_ADDRESS,
  VPU6_IOVA_RESV, VPU6_IOVA_HI, VPU6_VALID, VPU6_TOTAL
};

typedef struct {
  const char *Name;       /* TEST 名 */
  const char *Want;       /* 日志里应出现的原文片段；NULL = 按该核的 Reject 恰好加一判 */
  const char *Why;        /* 判据的说明，进 INFO 行 */
  int         NeedResv;   /* 1 = 这一条要本进程有内核预留区才可能被拒 */
} VPU6_CASE;

static const VPU6_CASE k_vpju6[VPU6_TOTAL] = {
  { "reject-u6-format",      "format 1024 != 0x402 (JPEG encoder)",
    "reason 3 from the header: format 0x400 is not 0x402 (JPEG encoder)", 0 },
  { "reject-u6-unit",        "unit 3 != 6 (VEPU121)",
    "reason 2: unit 3 is not this context's unit 6", 0 },
  { "reject-u6-count",       "count 385 > 384",
    "reason 4: entry count 385 over the cap 384", 0 },
  { "reject-u6-range",       "> 0x2DC",
    "reason 6: the last offset 0x2E0 is above the upper bound 0x2DC", 0 },
  { "reject-u6-align",       "not 4-byte aligned",
    "reason 5: the first offset 0x0D6 is not 4-byte aligned", 0 },
  { "reject-u6-dup",         "at entry ",
    "reason 8: entry 1 repeats entry 0's offset", 0 },
  { "reject-u6-flags",       " flags 0x2",
    "reason 9 from an entry: reserved flag bit", 0 },
  { "reject-u6-enc-format",  NULL,
    "reason 3, entry.enc_format: 0x19C = 0x04407850 has bits 5:4 = 1, want 2", 0 },
  { "reject-u6-mb-size",     NULL,
    "reason 3, entry.mb_size: the macroblock width 0x19C[16:8] is 0", 0 },
  { "reject-u6-no-start",    NULL,
    "reason 3, entry.enc_format: the 0x19C entry is missing (the driver reads value 0xFFFFFFFF)", 0 },
  { "reject-u6-endian-test", NULL,
    "reason 3, entry.data_endian.test: 0x1A4 = 0xFC000001 has bit0 of 0x03FFFFFF set, want 0", 0 },
  { "reject-u6-int-timeout", NULL,
    "reason 3, entry.int_ctrl: 0x1B4 = 0x00001000 has a bit outside 0x00011400", 0 },
  { "reject-u6-int-off",     NULL,
    "reason 3, entry.int_ctrl: 0x1B4 = 0x00001500 has bits outside 0x00011400", 0 },
  { "reject-u6-int-clear",   NULL,
    "reason 3, entry.int_ctrl: 0x1B4 = 0x00001600 has bits outside 0x00011400", 0 },
  { "reject-u6-rst-rows",    NULL,
    "reason 3, entry.rst_ctrl: 0x1AC = 0x0001FFD0 has bits 23:16 set, want 0", 0 },
  { "reject-u6-rst-noslice", NULL,
    "reason 3, entry.rst_ctrl: 0x1AC = 0x0100FFD0 has bit24 set while 0x1B4 bit16 is 0", 0 },
  { "reject-u6-slice-norst", NULL,
    "reason 3, entry.rst_ctrl: 0x1B4 = 0x00011400 has bit16 set while 0x1AC bit24 is 0", 0 },
  { "reject-u6-not-address", "is kernel-owned (not-address)",
    "reason 7 (not-address): the 0x0D4 entry carries the address flag but is not an address register", 0 },
  { "reject-u6-iova-resv",   "in reservation [",
    "reason 11: the 0x134 address is inside the process reservation", 1 },
  { "reject-u6-iova-hi",     ">= 0xFFE00000",
    "reason 10: the 0x134 address is at or above 0xFFE00000", 0 },
  { "reject-u6-valid",       NULL,
    "no rule: the unmodified table must be accepted, the job must complete and venc_jpeg_result must pass", 0 },
};

/* 拒绝段自己的设备层与两块分配（放静态区：VPK_APP 带与日志环同量的 2 MiB 汇总缓冲）。 */
static VPJ_APP   g_vpju6App;
static VPK_BLOCK g_vpju6In;
static VPK_BLOCK g_vpju6Out;

/* 把写表里某个偏移的那一条写成 Value（表按偏移升序、每个偏移一条）。返回 1 = 找到并写入。 */
static int
Vpju6EntrySet (VENC_WTAB_PRIV *Priv, uint16_t Reg, uint32_t Value)
{
  uint16_t I;

  for (I = 0u; I < Priv->Count; I++) {
    if (Priv->Entry[I].Reg == Reg) {
      Priv->Entry[I].Value = Value;
      return 1;
    }
  }
  return 0;
}

/* 给某偏移那条的标志加 Add（保留位的加法只用于 not-address 一条：地址标志已在 emit 时标对了的条目上）。 */
static int
Vpju6EntryFlagsOr (VENC_WTAB_PRIV *Priv, uint16_t Reg, uint16_t Add)
{
  uint16_t I;

  for (I = 0u; I < Priv->Count; I++) {
    if (Priv->Entry[I].Reg == Reg) {
      Priv->Entry[I].Flags |= Add;
      return 1;
    }
  }
  return 0;
}

/* 删去某偏移的一条（其后各条前移一格，Count 减一）。返回 1 = 找到并删了。 */
static int
Vpju6EntryDrop (VENC_WTAB_PRIV *Priv, uint16_t Reg)
{
  uint16_t I;
  uint16_t K;

  for (I = 0u; I < Priv->Count; I++) {
    if (Priv->Entry[I].Reg == Reg) {
      for (K = I; (K + 1u) < Priv->Count; K++) {
        Priv->Entry[K] = Priv->Entry[K + 1u];
      }
      Priv->Count--;
      memset (&Priv->Entry[Priv->Count], 0, sizeof (Priv->Entry[0]));
      return 1;
    }
  }
  return 0;
}

/* 单元 6 第 No 核的 Reject 与 Start（VIDEO_STATE 四段按核号各有一份名字，按名字取、不按偏移算；调用方先核过
   版本与长度）。返回 1 = 这个核号有对应的一段。 */
static int
Vpju6CoreRejectStart (const rkgpu_video_state *St, uint32_t No, uint32_t *Reject, uint32_t *Start)
{
  uint32_t R = 0u;
  uint32_t S = 0u;

  switch (No) {
    case 0:  R = St->Jpe0Reject; S = St->Jpe0Start; break;
    case 1:  R = St->Jpe1Reject; S = St->Jpe1Start; break;
    case 2:  R = St->Jpe2Reject; S = St->Jpe2Start; break;
    case 3:  R = St->Jpe3Reject; S = St->Jpe3Start; break;
    default: return 0;
  }
  *Reject = R;
  *Start  = S;
  return 1;
}

/*
 * 图样 A 640x480 NV12 Q90 一帧的写表（拒绝段的基底，两段的坏帧与 valid 也用它）：布局 → 输入块写源图样 →
 * 计划 → 头写进输出块开头 → venc_jpeg_img → venc_jpeg_emit（预留区取 0xE02 读出的值）。调用方先建好
 * g_vpjIn 与 g_vpjOut（拒绝段是 g_vpju6In/Out，故障段与 -jpege 共用 g_vpjIn/Out）。*PartCap 带出（改 0x0D4
 * 时用）。返回 1 = 每一步都受理。
 */
static int
Vpju6BaseTable (VPK_APP *A, VPK_BLOCK *In, VPK_BLOCK *Out, VENC_WTAB_PRIV *Priv, uint32_t *PartCap,
                char *Why, size_t Cap)
{
  VPJ_LAYOUT      Layout;
  VENC_JPEG_CFG   Cfg;
  VENC_JPEG_PLAN  Plan;
  VENC_JPEG_IMG   Img;
  VENC_WTAB_ERROR WErr;
  VENC_JPEG_ERROR PErr;

  VpjCaseLayout (640u, 480u, VENC_JPEG_IN_NV12, &Layout);
  if ((Layout.Bytes == 0u) || (Layout.Bytes > In->Bytes)) {
    snprintf (Why, Cap, "the input layout holds %u byte(s), the %u-byte input block does not fit it",
              Layout.Bytes, (unsigned)In->Bytes);
    return 0;
  }
  VpjFillSource (VPC_PATTERN_A, 640u, 480u, VENC_JPEG_IN_NV12, &Layout, (uint8_t *)In->Cpu);
  memset (&Cfg, 0, sizeof (Cfg));
  Cfg.Width        = 640u;
  Cfg.Height       = 480u;
  Cfg.Input        = VENC_JPEG_IN_NV12;
  Cfg.Stride       = Layout.Stride;
  Cfg.Plane1Offset = Layout.Plane1Offset;
  Cfg.Plane2Offset = Layout.Plane2Offset;
  Cfg.Rotation     = 0u;
  Cfg.Quality      = 90u;
  Cfg.MaxParts     = 1u;
  Cfg.Flags        = 0u;
  memset (&Plan, 0, sizeof (Plan));
  if (venc_jpeg_plan (&Cfg, &Plan, &PErr) != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_plan rejected the configuration: code %u (%s) field %s value %u",
              PErr.Code, venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-",
              PErr.Value);
    return 0;
  }
  *PartCap = Plan.PartCap[0];
  if ((uint64_t)Plan.HdrSize + Plan.PartCap[0] > Out->Bytes) {
    snprintf (Why, Cap, "header %u + output capacity %u does not fit the %u-byte output block",
              Plan.HdrSize, Plan.PartCap[0], (unsigned)Out->Bytes);
    return 0;
  }
  if (venc_jpeg_header (&Cfg, &Plan, (uint8_t *)Out->Cpu, Plan.HdrSize) != Plan.HdrSize) {
    snprintf (Why, Cap, "venc_jpeg_header wrote fewer bytes than the plan's HdrSize %u", Plan.HdrSize);
    return 0;
  }
  memset (&Img, 0, sizeof (Img));
  memset (&PErr, 0, sizeof (PErr));
  if (venc_jpeg_img (&Cfg, &Plan, 0u, (uint32_t)In->Gpu, (uint32_t)(Out->Gpu + Plan.HdrSize),
                     Plan.PartCap[0], &Img, &PErr) != VENC_JPEG_OK) {
    snprintf (Why, Cap, "venc_jpeg_img rejected the image: code %u (%s) field %s value %u", PErr.Code,
              venc_jpeg_reason_name (PErr.Code), (PErr.Field != NULL) ? PErr.Field : "-", PErr.Value);
    return 0;
  }
  memset (Priv, 0, sizeof (*Priv));
  memset (&WErr, 0, sizeof (WErr));
  if (venc_jpeg_emit (&Img, Priv, A->ResvStart, A->ResvSize, &WErr) != VENC_WTAB_OK) {
    snprintf (Why, Cap, "venc_jpeg_emit refused the write table: code %u (%s) field %s value %u entry %u",
              WErr.Code, venc_wtab_reason_name (WErr.Code), (WErr.Field != NULL) ? WErr.Field : "-",
              WErr.Value, WErr.Entry);
    return 0;
  }
  return 1;
}

/* 按规则改写表（改的是 emit 的结果，不再过库的本地核对：改完直接交内核校验）。返回 1 = 改了。 */
static int
Vpju6Modify (int Kind, uint64_t ResvVa, VENC_WTAB_PRIV *Priv)
{
  uint16_t I;

  switch (Kind) {
  case VPU6_FORMAT:                    /* 原因码 3（头来源）：0x400 不是单元 6 收的 0x402 */
    Priv->Format = 0x400u;
    return 1;
  case VPU6_UNIT:                      /* 原因码 2：单元号 3 与上下文的单元 6 不符 */
    Priv->Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
    return 1;
  case VPU6_COUNT:                     /* 原因码 4：385 超上限 384；超上限先行，条目数组不必真有 385 条 */
    Priv->Count = (uint16_t)(RKG_VID_SUB_MAX_ENTRIES_VEPU121 + 1u);
    return 1;
  case VPU6_RANGE:                     /* 原因码 6：最后一条越过上界 0x2DC（0x2E0 仍 4 字节对齐） */
    Priv->Entry[Priv->Count - 1u].Reg = 0x2E0u;
    return 1;
  case VPU6_ALIGN:                     /* 原因码 5：第一条改 0x0D6（范围内、非 4 的倍数，对齐先于可写区段） */
    Priv->Entry[0].Reg = 0x0D6u;
    return 1;
  case VPU6_DUP:                       /* 原因码 8：第 1 条与第 0 条同偏移；四个控制寄存器仍在，整表核对不受影响 */
    Priv->Entry[1].Reg = Priv->Entry[0].Reg;
    return 1;
  case VPU6_FLAGS:                     /* 原因码 9（条目来源）：标志加 bit1 */
    Priv->Entry[0].Flags |= 2u;
    return 1;
  case VPU6_ENC_FORMAT:                /* 原因码 3，entry.enc_format：0x19C[5:4] = 1，要求 2 */
    return Vpju6EntrySet (Priv, 0x19Cu, 0x04407850u);
  case VPU6_MB_SIZE:                   /* 原因码 3，entry.mb_size：宏块宽 0x19C[16:8] 清 0 */
    for (I = 0u; I < Priv->Count; I++) {
      if (Priv->Entry[I].Reg == 0x19Cu) {
        Priv->Entry[I].Value &= ~(uint32_t)(0x1FFu << 8);
        return 1;
      }
    }
    return 0;
  case VPU6_NO_START:                  /* 原因码 3，entry.enc_format：删去 0x19C，驱动按缺条目取 0xFFFFFFFF */
    return Vpju6EntryDrop (Priv, 0x19Cu);
  case VPU6_ENDIAN:                    /* 原因码 3，entry.data_endian.test：0x1A4 & 0x03FFFFFF = 1 */
    return Vpju6EntrySet (Priv, 0x1A4u, 0xFC000001u);
  case VPU6_INT_TIMEOUT:               /* 原因码 3，entry.int_ctrl：0x1000 在 0x00011400 之外 */
    return Vpju6EntrySet (Priv, 0x1B4u, 0x00001000u);
  case VPU6_INT_OFF:                   /* 原因码 3，entry.int_ctrl：0x1500 的 0x0400 在 0x00011400 之外 */
    return Vpju6EntrySet (Priv, 0x1B4u, 0x00001500u);
  case VPU6_INT_CLEAR:                 /* 原因码 3，entry.int_ctrl：0x1600 在 0x00011400 之外（bit10 仍在） */
    return Vpju6EntrySet (Priv, 0x1B4u, 0x00001600u);
  case VPU6_RST_ROWS:                  /* 原因码 3，entry.rst_ctrl：0x1AC[23:16] = 1，要求 0 */
    return Vpju6EntrySet (Priv, 0x1ACu, 0x0001FFD0u);
  case VPU6_RST_NOSLICE:               /* 原因码 3，entry.rst_ctrl：0x1AC bit24 = 1 与 0x1B4 bit16 = 0 不配 */
    return Vpju6EntrySet (Priv, 0x1ACu, 0x0100FFD0u);
  case VPU6_SLICE_NORST:               /* 原因码 3，entry.rst_ctrl：0x1B4 bit16 = 1 与 0x1AC bit24 = 0 不配 */
    return Vpju6EntrySet (Priv, 0x1B4u, 0x00011400u);
  case VPU6_NOT_ADDRESS:               /* 原因码 7（not-address）：0x0D4 不是地址寄存器，标了地址 */
    return Vpju6EntryFlagsOr (Priv, 0x0D4u, RKG_VID_REG_F_IOVA);
  case VPU6_IOVA_RESV:                 /* 原因码 11：0x134 取预留区之内的地址（起点加一页） */
    return Vpju6EntrySet (Priv, 0x134u, (uint32_t)ResvVa);
  case VPU6_IOVA_HI:                   /* 原因码 10：0x134 取 0xFFE00000（不小于上限） */
    return Vpju6EntrySet (Priv, 0x134u, 0xFFE00000u);
  default:                             /* VPU6_VALID：不改 */
    return 1;
  }
}

/*
 * 拒绝段的一条：建表（基底加改动）→ 读提交前该核的计数 → 提交 → 信号并等栅栏（被拒的提交也按序完成并
 * 信号）→ 判据。判据照单元 3 的两支，两种支都要求提交返回成功、本步没有作业开始行（启动行说明写表过了
 * 校验，编码核真的被启动了）：Want 非 NULL 时日志写出该条原因（本步或本进程早先的提交写过都算，INFO 行
 * 写明哪一种）；Want 为 NULL 时该核 VIDEO_STATE 的 Reject 恰好加一（计数可能晚于提交返回才读得到，轮询
 * 到上限）。
 */
static void
Vpju6RunCase (VPJ_APP *J, uint32_t Core, int Kind, uint64_t ResvVa, char *Why, size_t Cap)
{
  const VPU6_CASE  *C = &k_vpju6[Kind];
  VPK_APP          *A = &J->A;
  int               No = VpjCoreNoOfName (J->Core[Core].Name);
  VENC_WTAB_PRIV    Priv;
  rkgpu_video_state St;
  const char       *Hit;
  uint32_t          PartCap = 0u;
  uint32_t          Rej0 = 0u;
  uint32_t          Rej1 = 0u;
  uint32_t          StartV = 0u;
  uint32_t          Grew = 0u;
  int               Have0 = 0;
  int               Have1 = 0;
  int               Seen;
  int               Earlier = 0;
  uint64_t          Seq = 0u;
  UINT64            Fence = 0u;
  NTSTATUS          SignalNt = 0;
  NTSTATUS          Nt;
  DWORD             Deadline;
  char              Note[160];

  Why[0] = '\0';
  if (Vpju6BaseTable (A, &g_vpju6In, &g_vpju6Out, &Priv, &PartCap, Why, Cap) == 0) {
    Test (C->Name, 0, Why);
    return;
  }
  if (Vpju6Modify (Kind, ResvVa, &Priv) == 0) {
    snprintf (Why, Cap, "the write table has no entry this rule has to change");
    Test (C->Name, 0, Why);
    return;
  }
  VpkStepBegin (A);
  if ((VpkVideoState (A, &St, NULL, NULL) != 0) &&
      (Vpju6CoreRejectStart (&St, (uint32_t)No, &Rej0, &StartV) != 0)) {
    Have0 = 1;
  }
  Nt = VpjSubmit (J, Core, &Priv, &Seq);
  if (VpjSignal (J, Core, &Fence, &SignalNt) != 0) {
    DWORD Ms = 0u;

    (void)VpjWait (J, Core, Fence, &Ms);
  }
  (void)VpkStepRead (A);

  if (Nt != 0) {
    snprintf (Why, Cap, "submit returned %s; a refused submission must return STATUS_SUCCESS", VpkNtStr (Nt));
  } else if ((Hit = VpkLineFind (A, A->Step, "video: jpe", " start: pid ", 1)) != NULL) {
    snprintf (Why, Cap, "the job started (\"%s\"): the write table passed the validation", VpkOneLine (Hit));
  } else if (C->Want != NULL) {
    Deadline = GetTickCount () + A->TimeoutMs;
    for (;;) {
      Seen = VpkSawSince (A, C->Want, "", &Earlier);
      if (Seen != 0) {
        break;
      }
      if ((long)(Deadline - GetTickCount ()) <= 0) {
        break;
      }
      Sleep (VPK_POLL_MS);
      (void)VpkStepRead (A);
    }
    if (Seen == 0) {
      snprintf (Why, Cap, "no log line with \"%s\" (docs/video/engine/validation/reference.md section 2)%s",
                C->Want, VpkDroppedNote (Note, sizeof (Note), A->RunDropped, sizeof (A->Run)));
    }
  } else {
    /* 同一个原因码在单元 6 上每个进程只写第一次，这一源与早先那一例共用一行：判据是本步没有作业开始行，
       并且该核的拒绝计数恰好加一（证明这一笔到了驱动的校验）。 */
    Deadline = GetTickCount () + A->TimeoutMs;
    for (;;) {
      if ((Have0 != 0) && (VpkVideoState (A, &St, NULL, NULL) != 0) &&
          (Vpju6CoreRejectStart (&St, (uint32_t)No, &Rej1, &StartV) != 0)) {
        Have1 = 1;
        Grew = (Rej1 > Rej0) ? (Rej1 - Rej0) : 0u;
        if (Grew != 0u) {
          break;
        }
      }
      if ((long)(Deadline - GetTickCount ()) <= 0) {
        break;
      }
      Sleep (VPK_POLL_MS);
      (void)VpkStepRead (A);
    }
    if ((Have0 == 0) || (Have1 == 0)) {
      snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE or the core's Jpe%uReject field is not readable, so this "
                "step has no evidence that the submission reached the driver", (unsigned)No);
    } else if (Grew == 0u) {
      snprintf (Why, Cap, "the reject counter of core %u (VIDEO_STATE Jpe%uReject) stayed at %u: the submission "
                "was not refused (no job start line either, so it did not reach the write table)",
                (unsigned)No, (unsigned)No, Rej0);
    } else if (Grew != 1u) {
      snprintf (Why, Cap, "the reject counter of core %u (VIDEO_STATE Jpe%uReject) went %u -> %u, want exactly "
                "one more: another refused submission fell into this step", (unsigned)No, (unsigned)No, Rej0, Rej1);
    }
  }
  Test (C->Name, (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] != '\0') {
    return;
  }
  if (C->Want != NULL) {
    Info ("%s: %s; the log line was %s", C->Name, C->Why,
          (Earlier != 0) ? "written by an earlier submission of this process (one line per reason, per process and "
                          "unit)" : "written now");
  } else {
    Info ("%s: %s; no job start line and core %u's reject counter %u -> %u (this reason code is written once per "
          "process and unit)", C->Name, C->Why, (unsigned)No, Rej0, Rej1);
  }
}

/*
 * 拒绝段的最后一项：不改表，作业必须完成且 venc_jpeg_result 通过——前面各条被拒的提交一笔寄存器都不写，
 * 这一帧证明核在拒绝之后仍可用。返回 1 = 过；0 = 第一处不过（Why 写出）。
 */
static int
Vpju6RunValid (VPJ_APP *J, uint32_t Core, char *Why, size_t Cap)
{
  VENC_WTAB_PRIV        Priv;
  rkgpu_video_enc_result Res;
  VENC_JPEG_ERROR       RErr;
  uint32_t              PartCap = 0u;
  uint32_t              Bytes = 0u;
  uint32_t              Code;
  uint64_t              Seq = 0u;
  UINT64                Fence = 0u;
  NTSTATUS              SignalNt = 0;
  NTSTATUS              Nt;
  DWORD                 Ms = 0u;

  if (Vpju6BaseTable (&J->A, &g_vpju6In, &g_vpju6Out, &Priv, &PartCap, Why, Cap) == 0) {
    return 0;
  }
  Nt = VpjSubmit (J, Core, &Priv, &Seq);
  if (Nt != 0) {
    snprintf (Why, Cap, "D3DKMTSubmitCommand returned %s; the job must be accepted", VpkNtStr (Nt));
    return 0;
  }
  if (VpjSignal (J, Core, &Fence, &SignalNt) == 0) {
    snprintf (Why, Cap, "the monitored fence could not be signaled (nt=%s)", VpkNtStr (SignalNt));
    return 0;
  }
  if (VpjWait (J, Core, Fence, &Ms) == 0) {
    snprintf (Why, Cap, "the completion fence %llu of node %u \"%s\" did not arrive within %u ms",
              (unsigned long long)Fence, J->Core[Core].Node, J->Core[Core].Name, (unsigned)J->A.TimeoutMs);
    return 0;
  }
  if (VpjEncResultTake (J, Core, Seq, &Res, Why, Cap) == 0) {
    return 0;
  }
  memset (&RErr, 0, sizeof (RErr));
  Code = venc_jpeg_result (&Res, 1u, PartCap, &Bytes, &RErr);
  if (Code != VENC_JPEG_RES_OK) {
    snprintf (Why, Cap, "venc_jpeg_result rejected the job: %s field %s value 0x%X subcode %u; verdict %u "
              "status 0x%08X bs_bytes %u", venc_jpeg_result_reason_name (Code),
              (RErr.Field != NULL) ? RErr.Field : "-", RErr.Value, RErr.SubCode, Res.Verdict, Res.Status,
              Res.BsBytes);
    return 0;
  }
  Info ("reject-u6-valid: core %u bytes %u time %lu ms status 0x%08X; the core still encodes after the refusals",
        Core, Bytes, (unsigned long)Ms, Res.Status);
  return 1;
}

/* 组前或组后读该核的 Reject 与 Start（拒绝段的 INFO 读数；四段的字段按共享头这一版才有）。返回 1 = 读到。 */
static int
Vpju6RejectStartOf (VPK_APP *A, int No, rkgpu_video_state *St, uint32_t *Reject, uint32_t *Start)
{
  if ((VpkVideoState (A, St, NULL, NULL) == 0) ||
      (St->Version < RKGPU_VIDEO_STATE_VERSION) || (St->Size < RKGPU_VIDEO_STATE_SIZE_V8)) {
    return 0;
  }
  return Vpju6CoreRejectStart (St, (uint32_t)No, Reject, Start);
}

/*
 * 一组 -reject 的单元 6 段（单元 3 各项与 0xE0A 的四条路径之后调用）：设备层（四核各一个上下文与栅栏）→
 * 两块分配（只有 reject-u6-valid 用）→ 组前读一次 VIDEO_STATE → 每条规则一张只违反它的写表（20 条）→
 * valid → 组后再读一次，只写 INFO（第一个核的 Reject 增量应等于被拒的条数，Start 增量 1）。没有 VEPU121
 * 节点或设备层建不起来时每个名字一行 SKIP 并写原因。
 */
void
VpjRunRejectU6 (const char *LuidArg, DWORD TimeoutMs)
{
  VPJ_APP          *J = &g_vpju6App;
  char              Why[640] = "";
  rkgpu_video_state StB;
  rkgpu_video_state StA;
  uint32_t          RejB = 0u;
  uint32_t          StartB = 0u;
  uint32_t          RejA = 0u;
  uint32_t          StartA = 0u;
  uint32_t          I;
  uint32_t          Core = 0u;
  uint32_t          Refused = 0u;
  int               No;
  int               HaveB = 0;
  int               HaveA = 0;
  int               BlocksOk = 1;

  memset (&g_vpju6In, 0, sizeof (g_vpju6In));
  memset (&g_vpju6Out, 0, sizeof (g_vpju6Out));
  if (VpjUp (J, LuidArg, TimeoutMs, Why, sizeof (Why)) == 0) {
    Info ("reject-u6: the device side is not available: %s", Why);
    for (I = 0u; I < VPU6_TOTAL; I++) {
      Skip (k_vpju6[I].Name, Why);
    }
    VpkAdapterClose (&J->A);
    return;
  }
  /* 第一个核：优先 VEPU121-0（照 -jpege 的选法）；VIDEO_STATE 的段按节点名的序号取 */
  for (I = 0u; I < J->CoreCount; I++) {
    if (strcmp (J->Core[I].Name, RKG_VID_NODE_NAME_STR_VEPU121_0) == 0) {
      Core = I;
      break;
    }
  }
  No = VpjCoreNoOfName (J->Core[Core].Name);
  if (No < 0) {
    No = (int)Core;
    Info ("reject-u6: node %u \"%s\" does not match the shared header's node names; reading segment %d for it",
          J->Core[Core].Node, J->Core[Core].Name, No);
  }
  Info ("reject-u6: %u core(s) found; the tables go to node %u \"%s\" (core %u, VIDEO_STATE segment %d)",
        J->CoreCount, J->Core[Core].Node, J->Core[Core].Name, Core, No);

  HaveB = Vpju6RejectStartOf (&J->A, No, &StB, &RejB, &StartB);
  if (HaveB != 0) {
    Info ("reject-u6: VIDEO_STATE version %u (%u bytes), core %u before the group: start %u, reject %u",
          StB.Version, StB.Size, (unsigned)No, StartB, RejB);
  } else {
    Info ("reject-u6: VIDEO_STATE with the four VEPU121 segments is not readable; the per-core counters cannot "
          "be compared around the group");
  }

  /* 两块按 640x480 的计划各分一块（valid 用）：20 个被拒的提交一笔寄存器都不写，没有可核对的对象。块建不
     起来时其余各项照运行（照 kmt_block 的处理）。 */
  {
    VPJ_LAYOUT      Layout;
    VENC_JPEG_CFG   Cfg;
    VENC_JPEG_PLAN  Plan;
    VENC_JPEG_ERROR PErr;
    UINT64          Min = (J->A.ResvSize != 0u) ? (J->A.ResvStart + J->A.ResvSize) : VPK_LOW_ADDRESS;
    uint32_t        OutBytes;

    VpjCaseLayout (640u, 480u, VENC_JPEG_IN_NV12, &Layout);
    memset (&Cfg, 0, sizeof (Cfg));
    Cfg.Width        = 640u;
    Cfg.Height       = 480u;
    Cfg.Input        = VENC_JPEG_IN_NV12;
    Cfg.Stride       = Layout.Stride;
    Cfg.Plane1Offset = Layout.Plane1Offset;
    Cfg.Plane2Offset = Layout.Plane2Offset;
    Cfg.Rotation     = 0u;
    Cfg.Quality      = 90u;
    Cfg.MaxParts     = 1u;
    Cfg.Flags        = 0u;
    memset (&Plan, 0, sizeof (Plan));
    if (venc_jpeg_plan (&Cfg, &Plan, &PErr) != VENC_JPEG_OK) {
      snprintf (Why, sizeof (Why), "venc_jpeg_plan rejected the sizing configuration: code %u (%s)", PErr.Code,
                venc_jpeg_reason_name (PErr.Code));
      BlocksOk = 0;
    } else {
      OutBytes = Plan.HdrSize + Plan.PartCap[0] + 4096u;
      if ((VpkBlockCreate (&J->A, Layout.Bytes, Min, VPK_LABEL_BLOCK + 6u, &g_vpju6In,
                           "reject-u6 input") == 0) ||
          (VpkBlockCreate (&J->A, OutBytes, Min, VPK_LABEL_BLOCK + 7u, &g_vpju6Out,
                           "reject-u6 output") == 0)) {
        snprintf (Why, sizeof (Why), "the %u-byte input block or the %u-byte output block could not be mapped "
                  "and made resident (the kmt: INFO line above carries the status)", Layout.Bytes, OutBytes);
        BlocksOk = 0;
      }
    }
    if (BlocksOk == 0) {
      Info ("reject-u6: the blocks could not be created: %s", Why);
    }
  }

  for (I = 0u; I < VPU6_TOTAL; I++) {
    uint64_t ResvVa = J->A.ResvStart + ((J->A.ResvSize > (2u * VPK_PAGE_BYTES)) ? VPK_PAGE_BYTES : 0u);

    if ((int)I == VPU6_VALID) {
      if (BlocksOk == 0) {
        Test (k_vpju6[I].Name, 0, Why);
      } else if (Vpju6RunValid (J, Core, Why, sizeof (Why)) != 0) {
        Test (k_vpju6[I].Name, 1, "");
      } else {
        Test (k_vpju6[I].Name, 0, Why);
      }
      continue;
    }
    Refused++;
    if (k_vpju6[I].NeedResv != 0) {
      /* 取预留区之内的一个地址（起点加一页）；预留区为空或那个地址到了上限之上时，这一条无法成立。不提交：
         地址不在预留区里时这一张表会通过校验，编码核就真的被启动一次。 */
      if ((J->A.ResvSize == 0u) || (ResvVa >= VPK_TOP_ADDRESS) || (ResvVa > 0xFFFFFFFFull)) {
        snprintf (Why, sizeof (Why), "this process has no usable kernel reservation (0xE02 PT_WALK reports "
                  "start 0x%llX, size 0x%llX), so no address can fall inside it and this rule cannot be reached",
                  (unsigned long long)J->A.ResvStart, (unsigned long long)J->A.ResvSize);
        Skip (k_vpju6[I].Name, Why);
        Refused--;
        continue;
      }
    }
    Vpju6RunCase (J, Core, (int)I, ResvVa, Why, sizeof (Why));
  }

  HaveA = Vpju6RejectStartOf (&J->A, No, &StA, &RejA, &StartA);
  if ((HaveB != 0) && (HaveA != 0)) {
    Info ("reject-u6: %u refused submission(s) and one encode later, core %u: start +%u, reject +%u", Refused,
          (unsigned)No, StartA - StartB, RejA - RejB);
  } else {
    Info ("reject-u6: %u refused submission(s) and one encode; the per-core counters are not readable", Refused);
  }

  if (g_vpju6In.hAlloc != 0u) {
    VpkBlockDestroy (&J->A, &g_vpju6In);
  }
  if (g_vpju6Out.hAlloc != 0u) {
    VpkBlockDestroy (&J->A, &g_vpju6Out);
  }
  memset (&g_vpju6In, 0, sizeof (g_vpju6In));
  memset (&g_vpju6Out, 0, sizeof (g_vpju6Out));
  VpjDown (J);
  VpkAdapterClose (&J->A);
}

/* ---- 单元 6 的 -fault 段 ------------------------------------------------------------------------------------------ */

/* 故障段自己的设备层（放静态区：VPK_APP 带日志缓冲）；坏帧与恢复帧用 -jpege 的两块共用分配（g_vpjIn/Out）。 */
static VPJ_APP g_vpju6FApp;

/* 该核的页错误行：IOMMU 命中行（行里没有进程号，只有行首的核号）或看门狗收尾行（行里带进程号）。两种行都
   在本步之内；本步没有时退到本轮汇总。返回 1 = 找到。 */
static int
Vpju6FaultLine (VPJ_APP *J, int No, const char **Hit)
{
  static const char *const Tails[2] = {
    "hit an IOMMU fault (", "ended by the hardware watchdog after a page fault"
  };
  char Head[32];
  UINT  I;

  snprintf (Head, sizeof (Head), "video: jpe%d job ", No);
  for (I = 0u; I < 2u; I++) {
    *Hit = VpkLineFind (&J->A, J->A.Step, Head, Tails[I], 0);
    if (*Hit != NULL) {
      return 1;
    }
    *Hit = VpkLineFind (&J->A, J->A.Run, Head, Tails[I], 0);
    if (*Hit != NULL) {
      return 1;
    }
  }
  return 0;
}

/*
 * 一组 -fault 的单元 6 段（单元 3 的两项之后调用）：第二个核（只找到一个核时用它）上一张 0x134 指到 0xE02
 * 核实没有映射的地址、0x0D4 保持 PartCap 的坏帧，期望该核页错误并复位；之后重建设备（页错误上报会把出事的
 * 设备置为出错，同一设备上的提交会被拒绝），每个找到的核各编一帧图样 A 640x480 NV12 Q90（判据同 -jpege，
 * 与 -jpege 共用两块分配与判定阶段）；组末 fault-u6-state 判肇事核的 Fault 与 Reset 各加 1、其它核的
 * Fail、Fault、Reset 不变。没有 VEPU121 节点或设备层建不起来时每个名字一行 SKIP 并写原因。
 * 提交入口拒收是同一件事的另一种受理（原因码 12）：那一笔不执行、按失败上报，页错误行与复位都不会有，
 * fault-u6-state 改为判该核的 Reject 加 1、Fault 与 Reset 不变。
 */
void
VpjRunFaultU6 (const char *LuidArg, DWORD TimeoutMs)
{
  VPJ_APP           *J = &g_vpju6FApp;
  char               Why[640] = "";
  char               Why2[640];
  char               Names[VPJ_CORE_MAX][64];
  rkgpu_video_state  StB;
  rkgpu_video_state  StT;                       /* 判拒收时单读一次，不覆盖组后的 StA */
  rkgpu_video_state  StA;
  VENC_WTAB_PRIV     Priv;
  rkgpu_video_enc_result Res;
  UINT64             Fence = 0u;
  NTSTATUS           SignalNt = 0;
  NTSTATUS           Nt;
  uint64_t           Seq = 0u;
  uint64_t           Bad = 0u;
  uint32_t           PartCap = 0u;
  uint32_t           CoreCountOld = 0u;
  uint32_t           RejA = 0u;
  uint32_t           RejB = 0u;
  uint32_t           StartA = 0u;
  uint32_t           StartB = 0u;
  uint32_t           I;
  uint32_t           Core;
  int                No;
  int                HaveB = 0;
  int                HaveA = 0;
  int                Refused = 0;              /* 1 = 由提交入口拒收（没有页错误可等） */
  int                StateJudge = 1;     /* 0 = 坏帧没有按预期失败：fault-u6-state 写固定的一行，不按增量判 */
  const char        *Hit = NULL;
  DWORD              Ms = 0u;

  memset (&g_vpjIn, 0, sizeof (g_vpjIn));
  memset (&g_vpjOut, 0, sizeof (g_vpjOut));
  if (VpjUp (J, LuidArg, TimeoutMs, Why, sizeof (Why)) == 0) {
    Info ("fault-u6: the device side is not available: %s", Why);
    Skip ("fault-u6-badaddr", Why);
    Skip ("fault-u6-state", Why);
    VpkAdapterClose (&J->A);
    return;
  }
  /* 故障放在不是第一个的核上，同时证明核号到窗口与 IOMMU 的对应不是写死在核 0；只找到一个核时用它 */
  Core = (J->CoreCount >= 2u) ? 1u : 0u;
  No = VpjCoreNoOfName (J->Core[Core].Name);
  if (No < 0) {
    No = (int)Core;
    Info ("fault-u6: node %u \"%s\" does not match the shared header's node names; reading segment %d for it",
          J->Core[Core].Node, J->Core[Core].Name, No);
  }
  for (I = 0u; I < J->CoreCount; I++) {
    snprintf (Names[I], sizeof (Names[I]), "%s", J->Core[I].Name);
  }
  CoreCountOld = J->CoreCount;
  Info ("fault-u6: %u core(s) found; the bad frame goes to node %u \"%s\" (core %u, VIDEO_STATE segment %d)",
        J->CoreCount, J->Core[Core].Node, J->Core[Core].Name, Core, No);

  HaveB = Vpju6RejectStartOf (&J->A, No, &StB, &RejB, &StartB);
  if (HaveB != 0) {
    uint32_t D = 0u;
    uint32_t F = 0u;
    uint32_t T = 0u;
    uint32_t Fu = 0u;
    uint32_t R = 0u;

    VpjCoreCounters (&StB, (uint32_t)No, &D, &F, &T, &Fu, &R);
    Info ("fault-u6: VIDEO_STATE version %u (%u bytes), core %u before the bad frame: done %u, fail %u, "
          "timeout %u, fault %u, reset %u", StB.Version, StB.Size, (unsigned)No, D, F, T, Fu, R);
  } else {
    Info ("fault-u6: VIDEO_STATE with the four VEPU121 segments is not readable; the fault counters cannot be "
          "compared around the group");
  }

  /* 两块按 -jpege 的最大用例分（g_vpjIn/Out，与 -jpege/-jpegemc 共用：VpjRunCase 读这两块） */
  {
    UINT64 Min = (J->A.ResvSize != 0u) ? (J->A.ResvStart + J->A.ResvSize) : VPK_LOW_ADDRESS;

    if ((VpkBlockCreate (&J->A, VPJ_IN_MAX, Min, VPK_LABEL_BLOCK + 0u, &g_vpjIn, "fault-u6 input") == 0) ||
        (VpkBlockCreate (&J->A, VPJ_OUT_MAX, Min, VPK_LABEL_BLOCK + 1u, &g_vpjOut, "fault-u6 output") == 0)) {
      snprintf (Why, sizeof (Why), "the %u-byte input block or the %u-byte output block could not be mapped and "
                "made resident (the kmt: INFO line above carries the status)", (unsigned)VPJ_IN_MAX,
                (unsigned)VPJ_OUT_MAX);
      Info ("fault-u6: the blocks could not be created: %s", Why);
      Test ("fault-u6-badaddr", 0, Why);
      Test ("fault-u6-state", 0, "the bad job did not run, so no page fault can be counted");
      if (g_vpjIn.hAlloc != 0u) {
        VpkBlockDestroy (&J->A, &g_vpjIn);
      }
      memset (&g_vpjIn, 0, sizeof (g_vpjIn));
      memset (&g_vpjOut, 0, sizeof (g_vpjOut));
      VpjDown (J);
      VpkAdapterClose (&J->A);
      return;
    }
  }

  /* 1) 坏帧：0x134 指到没有映射的地址，0x0D4 保持段容量 */
  (void)VpkStepBegin (&J->A);
  if (Vpju6BaseTable (&J->A, &g_vpjIn, &g_vpjOut, &Priv, &PartCap, Why, sizeof (Why)) == 0) {
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;                    /* 坏帧没有运行：组末的 fault-u6-state 不按增量判，写固定的一行 */
    goto fault_done;
  }
  if (VphFindUnmapped (&J->A, PartCap, &Bad) == 0) {
    snprintf (Why, sizeof (Why), "no unmapped address below 0x%llX could be verified with 0xE02 PT_WALK, so the "
              "page fault cannot be provoked", (unsigned long long)VPK_TOP_ADDRESS);
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;                    /* 坏帧没有运行：组末的 fault-u6-state 不按增量判，写固定的一行 */
    goto fault_done;
  }
  (void)Vpju6EntrySet (&Priv, 0x134u, (uint32_t)Bad);
  (void)Vpju6EntrySet (&Priv, 0x0D4u, PartCap);
  Nt = VpjSubmit (J, Core, &Priv, &Seq);
  if (Nt != 0) {
    snprintf (Why, sizeof (Why), "D3DKMTSubmitCommand returned %s; the job must be accepted", VpkNtStr (Nt));
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;                    /* 坏帧没有运行：组末的 fault-u6-state 不按增量判，写固定的一行 */
    goto fault_done;
  }
  if (VpjSignal (J, Core, &Fence, &SignalNt) == 0) {
    snprintf (Why, sizeof (Why), "the monitored fence could not be signaled (nt=%s)", VpkNtStr (SignalNt));
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;                    /* 坏帧没有运行：组末的 fault-u6-state 不按增量判，写固定的一行 */
    goto fault_done;
  }
  if (VpjWait (J, Core, Fence, &Ms) == 0) {
    snprintf (Why, sizeof (Why), "the completion fence %llu of node %u \"%s\" did not arrive within %u ms: the "
              "page fault must end by the driver's per-job software budget (1.2 s) or a timeout", (unsigned long long)Fence,
              J->Core[Core].Node, J->Core[Core].Name, (unsigned)J->A.TimeoutMs);
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;                    /* 坏帧没有运行：组末的 fault-u6-state 不按增量判，写固定的一行 */
    goto fault_done;
  }
  (void)VpkStepRead (&J->A);
  if (VpjEncResultTake (J, Core, Seq, &Res, Why, sizeof (Why)) == 0) {
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;
    goto fault_done;
  }
  Info ("fault-u6-badaddr: core %u fence %llu: verdict %u, ReadOk %u, 0x1B4 0x%08X, bs_bytes %u, time %lu ms",
        Core, (unsigned long long)Fence, Res.Verdict, Res.ReadOk, Res.Status, Res.BsBytes, (unsigned long)Ms);
  if (Res.Verdict == RKGPU_VID_ENC_RD_DONE) {
    snprintf (Why, sizeof (Why), "the job was judged done (verdict %u, 0x1B4 0x%08X): the bad address did not "
              "fail", Res.Verdict, Res.Status);
  } else {
    /* 页错误行：IOMMU 命中行在故障时写出，看门狗收尾行在判定时写出；两行都没有时这一核没有页错误 */
    DWORD Deadline = GetTickCount () + J->A.TimeoutMs;

    for (;;) {
      (void)VpkStepRead (&J->A);
      if (Vpju6FaultLine (J, No, &Hit) != 0) {
        break;
      }
      if ((long)(Deadline - GetTickCount ()) <= 0) {
        break;
      }
      Sleep (VPK_POLL_MS);
    }
    if (Hit != NULL) {
      Info ("fault-u6-badaddr: the page fault line: %s", VpkOneLine (Hit));
    } else {
      /* 提交入口先核对写表里的地址：影子里没有映射的那一笔不执行、按失败上报（原因码 12），单元没有读到那一页，
         页错误行与这一核的复位都不会有。这与页错误同样成立（受理点从单元挪到提交入口），不算失败。 */
      const char *Ref = NULL;

      (void)VphWaitStep (&J->A, "refused: ", "has no mapping in the process's", 1, 1000u, &Ref);
      if ((Ref != NULL) && (VphRefusedLine (Ref, (uint32_t)Bad) != 0)) {
        Refused = 1;
        Info ("fault-u6-badaddr: the driver refused the submission at its submit check (reason 12, "
              "RKG_VID_REJ_IOVA_MAP): 0x%llX has no mapping in this process's page table, so core %u never read "
              "it and no page fault follows", (unsigned long long)Bad, Core);
      } else {
        /* 拒绝行读不到（日志环被别的进程写满时会被冲掉）：该核的 Reject 计数加了 1、这一笔又按失败上报，两样一起
           说明它没有执行。VIDEO_STATE 的四段按核号各有一份 Reject。 */
        uint32_t RejT = 0u;
        uint32_t StartT = 0u;

        if ((HaveB != 0) && (Vpju6RejectStartOf (&J->A, No, &StT, &RejT, &StartT) != 0) && (RejT > RejB)) {
          Refused = 1;
          Info ("fault-u6-badaddr: neither the refused line nor a page fault line is in this step; core %u's "
                "reject counter (VIDEO_STATE) went %u -> %u and the job was reported failed, so the submission "
                "was refused before execution (reason 12 among the counted reasons)", Core, RejB, RejT);
        } else {
          snprintf (Why, sizeof (Why), "no \"video: jpe%d job ...\" page fault line of this core appeared within "
                    "%u ms and the submission was not refused either (Reject %u -> %u, verdict %u, 0x1B4 0x%08X)",
                    No, (unsigned)J->A.TimeoutMs, RejB, RejT, Res.Verdict, Res.Status);
        }
      }
    }
  }
  /* 复位完成一行等到了再重建：之后那一帧不落在复位进行中的那一段里（照 -fault 的处理） */
  if ((Why[0] == '\0') && (Refused == 0)) {
    char RstHead[40];

    snprintf (RstHead, sizeof (RstHead), "video: jpe%d engine reset (", No);
    if (VphWaitStep (&J->A, RstHead, ") done: ", 0, 10000u, &Hit) == 0) {
      snprintf (Why, sizeof (Why), "no \"video: jpe%d engine reset (...) done\" line appeared within 10000 ms: "
                "the driver did not reset the core after the page fault", No);
    } else {
      Info ("fault-u6-badaddr: the reset line: %s", VpkOneLine (Hit));
    }
  }
  if (Why[0] != '\0') {
    Test ("fault-u6-badaddr", 0, Why);
    StateJudge = 0;
    goto fault_done;
  }
  Test ("fault-u6-badaddr", 1, "");

fault_done:
  if (g_vpjIn.hAlloc != 0u) {
    VpkBlockDestroy (&J->A, &g_vpjIn);
  }
  if (g_vpjOut.hAlloc != 0u) {
    VpkBlockDestroy (&J->A, &g_vpjOut);
  }
  memset (&g_vpjIn, 0, sizeof (g_vpjIn));
  memset (&g_vpjOut, 0, sizeof (g_vpjOut));

  /* 2) 重建设备（页错误上报之后同一设备上的提交会被拒），再每个找到的核各编一帧 */
  VpjDown (J);
  if (VpjUp (J, LuidArg, TimeoutMs, Why2, sizeof (Why2)) == 0) {
    Info ("fault-u6: the device could not be rebuilt after the page fault: %s", Why2);
    for (I = 0u; I < CoreCountOld; I++) {
      char Name[48];

      snprintf (Name, sizeof (Name), "fault-u6-after-%u", I);
      Skip (Name, Why2);
    }
  } else {
    UINT64 Min = (J->A.ResvSize != 0u) ? (J->A.ResvStart + J->A.ResvSize) : VPK_LOW_ADDRESS;
    int    BlocksOk;

    BlocksOk = (VpkBlockCreate (&J->A, VPJ_IN_MAX, Min, VPK_LABEL_BLOCK + 0u, &g_vpjIn,
                                "fault-u6 input") != 0) &&
               (VpkBlockCreate (&J->A, VPJ_OUT_MAX, Min, VPK_LABEL_BLOCK + 1u, &g_vpjOut,
                                "fault-u6 output") != 0);
    for (I = 0u; I < J->CoreCount; I++) {
      VPJ_CASE C;
      char     Name[48];

      C.Pattern = VPC_PATTERN_A;
      C.Width   = 640u;
      C.Height  = 480u;
      C.Q       = 90u;
      C.Input   = VENC_JPEG_IN_NV12;
      C.Rot     = 0u;
      snprintf (Name, sizeof (Name), "fault-u6-after-%u", I);
      if (BlocksOk == 0) {
        snprintf (Why, sizeof (Why), "the %u-byte input block or the %u-byte output block could not be mapped "
                  "and made resident (the kmt: INFO line above carries the status)", (unsigned)VPJ_IN_MAX,
                  (unsigned)VPJ_OUT_MAX);
        Test (Name, 0, Why);
      } else if (VpjRunCase (J, I, &C, Name, "fault-u6", NULL, NULL, NULL, Why, sizeof (Why)) != 0) {
        Test (Name, 1, "");
      } else {
        Test (Name, 0, Why);
      }
    }
    if (g_vpjIn.hAlloc != 0u) {
      VpkBlockDestroy (&J->A, &g_vpjIn);
    }
    if (g_vpjOut.hAlloc != 0u) {
      VpkBlockDestroy (&J->A, &g_vpjOut);
    }
    memset (&g_vpjIn, 0, sizeof (g_vpjIn));
    memset (&g_vpjOut, 0, sizeof (g_vpjOut));
  }

  /* 3) fault-u6-state：组前组后各读一次，肇事核的 Fault 与 Reset 各加 1，其它核的 Fail、Fault、Reset 不变 */
  HaveA = VpkVideoState (&J->A, &StA, NULL, NULL);
  if ((HaveA != 0) && (HaveB != 0)) {
    (void)Vpju6CoreRejectStart (&StA, (uint32_t)No, &RejA, &StartA);
  }
  if (StateJudge == 0) {
    Test ("fault-u6-state", 0, "the bad job neither failed nor was refused (see the INFO lines above), so neither "
                             "a page fault nor a submit-side refusal can be counted");
  } else if ((HaveB == 0) || (HaveA == 0) || (StB.Version < RKGPU_VIDEO_STATE_VERSION) ||
      (StA.Version < RKGPU_VIDEO_STATE_VERSION) || (StB.Size < RKGPU_VIDEO_STATE_SIZE_V8) ||
      (StA.Size < RKGPU_VIDEO_STATE_SIZE_V8)) {
    if ((HaveB == 0) || (HaveA == 0)) {
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE could not be read %s the group", (HaveB == 0)
                ? "before" : "after");
    } else {
      snprintf (Why, sizeof (Why), "VIDEO_STATE version %u/%u (%u/%u bytes) is older than the shared header's "
                "version %u (%u bytes); the four VEPU121 segments are not in the output", StB.Version,
                StA.Version, StB.Size, StA.Size, (unsigned)RKGPU_VIDEO_STATE_VERSION,
                (unsigned)RKGPU_VIDEO_STATE_SIZE_V8);
    }
    Skip ("fault-u6-state", Why);
  } else {
    int StateOk = 1;

    for (I = 0u; I < CoreCountOld; I++) {
      int      Noi = VpjCoreNoOfName (Names[I]);
      uint32_t D1, F1, T1, Fu1, R1, D2, F2, T2, Fu2, R2;
      uint32_t Rj1 = 0u, Rj2 = 0u, Sv = 0u;
      uint32_t Dd, Fd, Td, Fud, Rd, Rjd;

      if (Noi < 0) {
        Noi = (int)I;
        Info ("fault-u6-state: name \"%s\" does not match the shared header's node names; reading segment %d "
              "for it", Names[I], Noi);
      }
      VpjCoreCounters (&StB, (uint32_t)Noi, &D1, &F1, &T1, &Fu1, &R1);
      VpjCoreCounters (&StA, (uint32_t)Noi, &D2, &F2, &T2, &Fu2, &R2);
      (void)Vpju6CoreRejectStart (&StB, (uint32_t)Noi, &Rj1, &Sv);
      (void)Vpju6CoreRejectStart (&StA, (uint32_t)Noi, &Rj2, &Sv);
      Dd  = D2  - D1;
      Fd  = F2  - F1;
      Td  = T2  - T1;
      Fud = Fu2 - Fu1;
      Rd  = R2  - R1;
      Rjd = Rj2 - Rj1;
      Info ("fault-u6-state: core %u \"%s\" (segment %d): done +%u, fail +%u, timeout +%u, fault +%u, reset "
            "+%u, reject +%u", I, Names[I], Noi, Dd, Fd, Td, Fud, Rd, Rjd);
      if (I == Core) {
        if (Refused != 0) {
          /* 提交入口拒收：这一笔没有执行，该核没有故障、没有复位，拒绝计数加 1 */
          if ((Fud != 0u) || (Rd != 0u) || (Rjd != 1u)) {
            snprintf (Why, sizeof (Why), "core %u (\"%s\") was refused at the submit check: fault +%u, reset "
                      "+%u, reject +%u, want 0, 0 and 1", I, Names[I], Fud, Rd, Rjd);
            StateOk = 0;
            break;
          }
        } else if ((Fud != 1u) || (Rd != 1u)) {
          snprintf (Why, sizeof (Why), "core %u (\"%s\"): fault +%u, reset +%u, want each 1 (the page fault and "
                    "the reset that follows it)", I, Names[I], Fud, Rd);
          StateOk = 0;
          break;
        }
      } else if ((Fd != 0u) || (Fud != 0u) || (Rd != 0u) || (Rjd != 0u)) {
        snprintf (Why, sizeof (Why), "core %u (\"%s\"): the error counters moved: fail +%u, fault +%u, reset +%u, "
                  "reject +%u, want all 0", I, Names[I], Fd, Fud, Rd, Rjd);
        StateOk = 0;
        break;
      }
    }
    Test ("fault-u6-state", StateOk, Why);
  }

  VpjDown (J);
  VpkAdapterClose (&J->A);
}

#endif /* VENCPROBE_JPEGE_RUN_H */
